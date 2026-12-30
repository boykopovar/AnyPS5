#include "prx/libSceAgcDriver/Graphics/include/BufferPool.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <limits>

namespace AgcDriver::Graphics {

void TextureDetiler::BeginBatch() {
    GuestMemory::AssertGpuLockHeld("TextureDetiler::BeginBatch");
    if (standaloneBatches.load(std::memory_order_acquire) != 0) return;
    if (const auto* recorder = Recorder::Active(); recorder != nullptr && !recorder->Idle()) return;
    resetRing(descriptorSets, "vkResetDescriptorPool texture detiler");
    resetRing(cmaskDescriptorSets, "vkResetDescriptorPool CMASK clear");
    resetRing(imageDescriptorSets, "vkResetDescriptorPool texture detiler");
    resetRing(readbackDescriptorSets, "vkResetDescriptorPool multisample readback");
    resetRing(depthConvertDescriptorSets, "vkResetDescriptorPool depth convert");
}

void TextureDetiler::BeginStandaloneBatch() {
    standaloneBatches.fetch_add(1, std::memory_order_acq_rel);
}

void TextureDetiler::EndStandaloneBatch() {
    const auto previous = standaloneBatches.fetch_sub(1, std::memory_order_acq_rel);
    Require(previous != 0, "a standalone texture-detiler batch was ended without a begin");
}

void TextureDetiler::resetRing(DescriptorRing& ring, const char* resetWhat) {
    for (const auto pool : ring.pools) Check(context.Function<PFN_vkResetDescriptorPool>("vkResetDescriptorPool")(context.device, pool, 0), resetWhat);
    std::fill(ring.serials.begin(), ring.serials.end(), std::uint64_t{0});
    std::fill(ring.standaloneUsers.begin(), ring.standaloneUsers.end(), false);
    ring.current = 0;
    ring.used = 0;
}

bool TextureDetiler::releaseMemory(const char* what) const {
    const auto wanted = BufferPool::ReclaimTarget(0);
    VkDeviceSize released = context.retainedImageReclaim != nullptr ? context.retainedImageReclaim(context, wanted) : 0;
    if (released < wanted && context.cacheReclaim != nullptr) {
        released += context.cacheReclaim(wanted - released, false);
        if (context.retainedImageReclaim != nullptr) released += context.retainedImageReclaim(context, wanted);
    }
    static std::atomic<std::uint64_t> failures{0};
    const auto count = failures.fetch_add(1, std::memory_order_relaxed) + 1;
    if (count <= 5 || (count & (count - 1)) == 0) std::fprintf(stderr, "[gpu] %s: out of memory, released %llu MiB of cached images; %llu such failures\n", what, static_cast<unsigned long long>(released >> 20u), static_cast<unsigned long long>(count));
    return released != 0;
}

VkDescriptorSet TextureDetiler::allocateFrom(DescriptorRing& ring, VkDescriptorSetLayout layout, const std::vector<VkDescriptorPoolSize>& sizes, const char* createWhat, const char* allocateWhat, const char* resetWhat) {
    constexpr std::uint32_t setsPerPool = 64;
    constexpr std::size_t maxPools = 64;
    auto* recorder = Recorder::Active();
    const bool standalone = recorder == nullptr || standaloneBatches.load(std::memory_order_acquire) != 0;
    std::size_t poolLimit = maxPools;
    const char* what = allocateWhat;
    const auto advance = [&] {
        const auto completed = recorder != nullptr ? recorder->CompletedThrough() : 0;
        const bool standaloneInFlight = standaloneBatches.load(std::memory_order_acquire) != 0;
        auto next = ring.pools.size();
        if (standalone) {
            const auto idle = ring.current + 1;
            if (idle < ring.pools.size() && ring.serials[idle] == 0 && !ring.standaloneUsers[idle]) next = idle;
        } else {
            for (std::size_t step = 1; step <= ring.pools.size(); ++step) {
                const auto index = (ring.current + step) % ring.pools.size();
                if (ring.serials[index] <= completed && !(ring.standaloneUsers[index] && standaloneInFlight)) {
                    next = index;
                    break;
                }
            }
            if (next == ring.pools.size() && ring.pools.size() >= poolLimit) {
                const auto openSerial = recorder->OpenSerial();
                std::size_t oldest = ring.pools.size();
                std::uint64_t oldestSerial = std::numeric_limits<std::uint64_t>::max();
                for (std::size_t index = 0; index < ring.pools.size(); ++index) {
                    if (ring.standaloneUsers[index] && standaloneInFlight) continue;
                    if (ring.serials[index] >= openSerial) continue;
                    if (ring.serials[index] < oldestSerial) {
                        oldestSerial = ring.serials[index];
                        oldest = index;
                    }
                }
                if (oldest < ring.pools.size()) {
                    recorder->FinishUpTo(oldestSerial);
                    next = oldest;
                }
            }
        }
        if (next < ring.pools.size()) {
            if (!standalone) {
                Check(context.Function<PFN_vkResetDescriptorPool>("vkResetDescriptorPool")(context.device, ring.pools[next], 0), resetWhat);
                ring.standaloneUsers[next] = false;
            }
        } else {
            VkDescriptorPoolCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            info.maxSets = setsPerPool;
            info.poolSizeCount = static_cast<std::uint32_t>(sizes.size());
            info.pPoolSizes = sizes.data();
            ring.pools.reserve(ring.pools.size() + 1);
            ring.serials.reserve(ring.serials.size() + 1);
            ring.standaloneUsers.reserve(ring.standaloneUsers.size() + 1);
            VkDescriptorPool pool = VK_NULL_HANDLE;
            const auto created = context.Function<PFN_vkCreateDescriptorPool>("vkCreateDescriptorPool")(context.device, &info, nullptr, &pool);
            if (created != VK_SUCCESS) {
                what = createWhat;
                return created;
            }
            ring.pools.push_back(pool);
            ring.serials.push_back(0);
            ring.standaloneUsers.push_back(false);
        }
        ring.current = next;
        ring.used = 0;
        return VK_SUCCESS;
    };
    VkDescriptorSet set = VK_NULL_HANDLE;
    const auto allocate = [&] {
        if (ring.pools.empty() || ring.used == setsPerPool) {
            if (const auto advanced = advance(); advanced != VK_SUCCESS) return advanced;
        }
        VkDescriptorSetAllocateInfo allocation{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        allocation.descriptorPool = ring.pools[ring.current];
        allocation.descriptorSetCount = 1;
        allocation.pSetLayouts = &layout;
        what = allocateWhat;
        return context.Resolved(&DeviceFunctions::allocateDescriptorSets, "vkAllocateDescriptorSets")(context.device, &allocation, &set);
    };
    const auto failed = [&](VkResult result) { return result != VK_SUCCESS && VulkanCallError(result, what).AllocationFailed(); };
    auto result = allocate();
    if (failed(result) && releaseMemory(what)) result = allocate();
    if (failed(result) && !standalone) {
        if (!ring.pools.empty() && ring.used == 0) ring.serials[ring.current] = std::max(ring.serials[ring.current], recorder->OpenSerial());
        ring.used = setsPerPool;
        poolLimit = 0;
        result = allocate();
    }
    Check(result, what);
    ++ring.used;
    if (standalone) ring.standaloneUsers[ring.current] = true;
    if (recorder != nullptr) {
        ring.serials[ring.current] = std::max(ring.serials[ring.current], recorder->OpenSerial());
        if (std::none_of(recorders.begin(), recorders.end(), [&](const auto& used) { return used.first == recorder && used.second == recorder->Id(); })) recorders.emplace_back(recorder, recorder->Id());
    }
    return set;
}

VkDescriptorSet TextureDetiler::allocateSet(bool image) {
    if (image) return allocateFrom(imageDescriptorSets, imageDescriptorLayout, {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 64}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 64}}, "vkCreateDescriptorPool texture detiler", "vkAllocateDescriptorSets texture detiler", "vkResetDescriptorPool texture detiler");
    return allocateFrom(descriptorSets, descriptorLayout, {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 64 * 2}}, "vkCreateDescriptorPool texture detiler", "vkAllocateDescriptorSets texture detiler", "vkResetDescriptorPool texture detiler");
}

}
