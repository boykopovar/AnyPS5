#include "BatchHold.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "VulkanTestDevice.hpp"
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

namespace Graphics {

struct TextureDetilerTestAccess {
    static std::size_t DescriptorPoolCount(const TextureDetiler& detiler) { return detiler.descriptorSets.pools.size(); }
};

}

}

namespace {

using namespace AgcDriver::Graphics;

constexpr std::uint32_t SetsPerPool = 64;

struct Hooks {
    static inline PFN_vkGetDeviceProcAddr original = nullptr;
    static inline PFN_vkCreateDescriptorPool createPool = nullptr;
    static inline PFN_vkAllocateDescriptorSets allocateSets = nullptr;
    static inline VkResult failure = VK_ERROR_OUT_OF_DEVICE_MEMORY;
    static inline std::uint32_t failingPools = 0;
    static inline std::uint32_t failingSets = 0;
    static inline VkDescriptorPool workingPool = VK_NULL_HANDLE;
    static inline VkDescriptorPool lastPool = VK_NULL_HANDLE;
    static inline VkDeviceSize releasable = 0;
    static inline std::uint32_t reclaims = 0;

    static VKAPI_ATTR VkResult VKAPI_CALL CreatePool(VkDevice device, const VkDescriptorPoolCreateInfo* info, const VkAllocationCallbacks* callbacks, VkDescriptorPool* pool) {
        if (failingPools != 0) {
            --failingPools;
            return failure;
        }
        return createPool(device, info, callbacks, pool);
    }

    static VKAPI_ATTR VkResult VKAPI_CALL AllocateSets(VkDevice device, const VkDescriptorSetAllocateInfo* info, VkDescriptorSet* sets) {
        if (failingSets != 0) {
            --failingSets;
            *sets = VK_NULL_HANDLE;
            return failure;
        }
        if (workingPool != VK_NULL_HANDLE && info->descriptorPool != workingPool) {
            *sets = VK_NULL_HANDLE;
            return failure;
        }
        lastPool = info->descriptorPool;
        return allocateSets(device, info, sets);
    }

    static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL Resolve(VkDevice device, const char* name) {
        const std::string_view wanted(name);
        if (wanted == "vkCreateDescriptorPool") return reinterpret_cast<PFN_vkVoidFunction>(&CreatePool);
        if (wanted == "vkAllocateDescriptorSets") return reinterpret_cast<PFN_vkVoidFunction>(&AllocateSets);
        return original(device, name);
    }

    static VkDeviceSize Reclaim(VkDeviceSize, bool) {
        ++reclaims;
        return releasable;
    }

    static void Reset(VkDeviceSize bytes) {
        failure = VK_ERROR_OUT_OF_DEVICE_MEMORY;
        failingPools = failingSets = reclaims = 0;
        workingPool = VK_NULL_HANDLE;
        releasable = bytes;
    }
};

void Expect(const char* what, std::size_t actual, std::size_t expected) {
    Require(actual == expected, std::string("detiler memory full: ") + what + ": " + std::to_string(actual) + " instead of " + std::to_string(expected));
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        auto* recorder = Recorder::Active();
        Require(recorder != nullptr, "detiler memory full: no active recorder");
        Hooks::original = context.deviceProc;
        Hooks::createPool = context.Function<PFN_vkCreateDescriptorPool>("vkCreateDescriptorPool");
        Hooks::allocateSets = context.Function<PFN_vkAllocateDescriptorSets>("vkAllocateDescriptorSets");
        DeviceFunctions functions{};
        if (context.functions != nullptr) functions = *context.functions;
        functions.allocateDescriptorSets = Hooks::AllocateSets;
        context.functions = &functions;
        context.deviceProc = Hooks::Resolve;
        context.retainedImageReclaim = nullptr;
        context.cacheReclaim = Hooks::Reclaim;

        const auto mip = ComputeGcnMipLayout(TextureTileMode::kGcnThin1D, 1u, 32u, 8u, 32u, false, 1u).front();
        Buffer tiled(context, static_cast<std::size_t>(mip.tiledSize), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        Buffer reference(context, static_cast<std::size_t>(mip.linearSize), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        Buffer linear(context, static_cast<std::size_t>(mip.linearSize), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        Buffer recovered(context, static_cast<std::size_t>(mip.linearSize), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        for (std::size_t index = 0; index < tiled.Bytes().size(); ++index) tiled.Bytes()[index] = static_cast<std::byte>(index * 7u + index / 251u + 1u);
        std::memset(reference.Bytes().data(), 0, reference.Bytes().size());

        const auto dispatch = [&](TextureDetiler& detiler, Buffer& output) {
            auto commands = recorder->Commands();
            detiler.Dispatch(commands, TextureTileMode::kGcnThin1D, 1u, tiled.Handle(), 0, output.Handle(), 0, mip);
            VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_HOST_READ_BIT;
            context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
        };
        const auto run = [&](TextureDetiler& detiler, Buffer& output) {
            {
                std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
                detiler.BeginBatch();
                dispatch(detiler, output);
                recorder->Submit();
            }
            device->WaitIdle();
        };
        const auto runRecovered = [&](TextureDetiler& detiler, const std::string& what) {
            std::memset(linear.Bytes().data(), 0, linear.Bytes().size());
            run(detiler, linear);
            Require(std::memcmp(linear.Bytes().data(), reference.Bytes().data(), reference.Bytes().size()) == 0, "detiler memory full: wrong texels after " + what);
        };

        Hooks::Reset(0);
        {
            TextureDetiler detiler(context);
            run(detiler, reference);
        }
        {
            TextureDetiler detiler(context);
            Hooks::Reset(1u << 20u);
            Hooks::failingSets = 1;
            runRecovered(detiler, "a refused set and a release");
            Expect("releases after a refused set", Hooks::reclaims, 1);
            Expect("pools after a refused set", TextureDetilerTestAccess::DescriptorPoolCount(detiler), 1);
        }
        {
            TextureDetiler detiler(context);
            Hooks::Reset(1u << 20u);
            Hooks::failingPools = 1;
            runRecovered(detiler, "a refused pool and a release");
            Expect("releases after a refused pool", Hooks::reclaims, 1);
            Expect("pools after a refused pool", TextureDetilerTestAccess::DescriptorPoolCount(detiler), 1);
        }
        {
            TextureDetiler detiler(context);
            Hooks::Reset(0);
            Hooks::failingPools = 1;
            runRecovered(detiler, "a refused first pool with nothing to release");
            Expect("releases after a refused first pool", Hooks::reclaims, 1);
            Expect("pools after a refused first pool", TextureDetilerTestAccess::DescriptorPoolCount(detiler), 1);
        }
        enum class Refused { Pool, NewPoolSets, PartlyUsedPoolSet };
        for (const auto refused : {Refused::Pool, Refused::NewPoolSets, Refused::PartlyUsedPoolSet}) {
            const std::string what = refused == Refused::Pool ? "a refused pool with an older batch in flight" : refused == Refused::NewPoolSets ? "refused sets of a new pool with an older batch in flight" : "a refused set of a pool that only an older batch in flight uses";
            TextureDetiler detiler(context);
            Hooks::Reset(0);
            std::memset(recovered.Bytes().data(), 0, recovered.Bytes().size());
            BatchHold hold(recorder->Device());
            std::unique_lock gpuLock(AgcDriver::GuestMemory::GpuMutex());
            hold.Arm(*recorder);
            detiler.BeginBatch();
            for (std::uint32_t set = 0; set < (refused == Refused::PartlyUsedPoolSet ? 1u : SetsPerPool); ++set) dispatch(detiler, linear);
            recorder->Submit();
            const auto first = Hooks::lastPool;
            const auto completedBefore = recorder->CompletedThrough();
            if (refused != Refused::NewPoolSets) Hooks::failingPools = 1;
            else Hooks::workingPool = first;
            if (refused == Refused::PartlyUsedPoolSet) Hooks::failingSets = 1;
            std::thread releaser([&] {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                static_cast<void>(hold.Release());
            });
            std::string error;
            try {
                detiler.BeginBatch();
                dispatch(detiler, recovered);
            } catch (const std::exception& failure) {
                error = failure.what();
            }
            releaser.join();
            Require(error.empty(), "detiler memory full: " + what + ": " + error);
            Require(Hooks::lastPool == first, "detiler memory full: " + what + ": the set did not come from the older batch's pool");
            Require(recorder->CompletedThrough() > completedBefore, "detiler memory full: " + what + ": the older batch's pool was reused before the batch had ended");
            Expect("pools in the ring", TextureDetilerTestAccess::DescriptorPoolCount(detiler), refused == Refused::NewPoolSets ? 2 : 1);
            recorder->Submit();
            gpuLock.unlock();
            device->WaitIdle();
            Require(std::memcmp(recovered.Bytes().data(), reference.Bytes().data(), reference.Bytes().size()) == 0, "detiler memory full: wrong texels from the dispatch after " + what);
            Hooks::Reset(0);
            runRecovered(detiler, what);
        }
        for (const auto result : {VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_FRAGMENTED_POOL}) {
            TextureDetiler detiler(context);
            Hooks::Reset(0);
            Hooks::failure = result;
            Hooks::failingSets = SetsPerPool;
            std::string error;
            {
                std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
                detiler.BeginBatch();
                try {
                    dispatch(detiler, linear);
                } catch (const std::exception& failure) {
                    error = failure.what();
                }
                recorder->Submit();
            }
            device->WaitIdle();
            Require(error == "AGC graphics: vkAllocateDescriptorSets texture detiler: Vulkan result " + std::to_string(result), "detiler memory full: a failure that nothing cures was reported as '" + error + "'");
            Expect("releases for a result that is no lack of memory", Hooks::reclaims, result == VK_ERROR_OUT_OF_DEVICE_MEMORY ? 1 : 0);
            Hooks::Reset(0);
            runRecovered(detiler, "a failure that was reported");
        }
        std::puts("detiler memory full: passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
