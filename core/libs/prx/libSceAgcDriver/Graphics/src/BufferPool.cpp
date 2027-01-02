#include "prx/libSceAgcDriver/Graphics/include/MemoryAccounting.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileSettings.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DeferredDestruction.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BufferPool.hpp"
#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>
#include <new>
#include <utility>

namespace AgcDriver::Graphics {

namespace {

thread_local std::uint64_t imageMemoryReleasedBytes = 0;
thread_local bool allocationSlotWanted = false;
constexpr unsigned allocationLimitRounds = 16;
std::atomic<std::uint64_t> imageQuarantineOverflows{0};
std::atomic<std::uint64_t> imageQuarantineReleases{0};

class MemoryAllocationError : public VulkanCallError {
public:
    MemoryAllocationError(VkResult result, const char* details) : VulkanCallError(result, details), result(result) {}
    VkResult result;
};

// APS5_BUFFER_POOL_SHARED=1: one tier for every size, as before the split.
bool sharedTiers() {
    static const bool shared = std::getenv("APS5_BUFFER_POOL_SHARED") != nullptr;
    return shared;
}

std::chrono::milliseconds recoveryPause() {
    static const auto pause = [] {
        const char* text = std::getenv("APS5_DEVICE_RECOVERY_PAUSE_MS");
        return std::chrono::milliseconds(text != nullptr ? std::clamp<long long>(std::strtoll(text, nullptr, 10), 0, 60000) : 100);
    }();
    return pause;
}

bool exactSizes() {
    static const bool exact = std::getenv("APS5_NO_BUFFER_CLASSES") != nullptr;
    return exact;
}

bool systemMemoryHeap(const VkPhysicalDeviceMemoryProperties& memory, std::uint32_t heap) {
    bool typed = false;
    for (std::uint32_t type = 0; type < std::min<std::uint32_t>(memory.memoryTypeCount, VK_MAX_MEMORY_TYPES); ++type) {
        if (memory.memoryTypes[type].heapIndex != heap) continue;
        if ((memory.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) == 0) return false;
        typed = true;
    }
    return typed;
}

std::atomic<void (*)(const BufferPool*) noexcept> hostMemoryRelease{nullptr};

constexpr VkBufferUsageFlags deviceUsage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;

}

BufferPool::BufferPool(const Context& context) : maxSlots(std::max<std::size_t>(1, std::min<std::size_t>(MaxSlots(), context.limits.maxMemoryAllocationCount / 8u))), cacheReclaim(context.cacheReclaim), device(context.device), unmap(context.Resolved(&DeviceFunctions::unmapMemory, "vkUnmapMemory")), destroyBuffer(context.Resolved(&DeviceFunctions::destroyBuffer, "vkDestroyBuffer")), freeMemory(context.Resolved(&DeviceFunctions::freeMemory, "vkFreeMemory")), allocateMemory(context.Resolved(&DeviceFunctions::allocateMemory, "vkAllocateMemory")), mapMemory(context.Resolved(&DeviceFunctions::mapMemory, "vkMapMemory")), physical(context.physical), memoryProperties(context.memory), memoryProperties2(context.memoryProperties2) {
    allocationLimit = context.limits.maxMemoryAllocationCount;
    smallTier.budget = smallBudget;
    largeTier.budget = budget;
    deviceTier.budget = deviceBudget(context);
    smallDeviceTier.budget = std::max<VkDeviceSize>(smallBudget, deviceTier.budget / 8u);
    memoryProperties = context.memory;
    physical = context.physical;
    memoryProperties2 = context.memoryProperties2;
    imageBudget = ImageBudget(deviceTier.budget);
    hostImageTier.budget = HostImageBudget();
}

BufferPool::~BufferPool() {
    for (auto* tier : {&smallTier, &largeTier, &deviceTier, &smallDeviceTier, &hostImageTier}) {
        for (const auto& [key, slots] : tier->free) {
            for (const auto& slot : slots) destroy(slot.allocation, true);
        }
    }
    for (auto& [memory, block] : slabBlocks) freeBlock(*block);
    for (const auto& [memory, block] : imageBlocks) MemoryAccounting::Free(freeMemory, device, memory);
}

void BufferPool::ReleaseHostMemoryWith(void (*release)(const BufferPool* refused) noexcept) {
    hostMemoryRelease.store(release, std::memory_order_release);
}

VkDeviceMemory BufferPool::AllocateMemory(const VkMemoryAllocateInfo& allocation, const char* operation, std::optional<std::uint32_t> hostType, std::uint32_t* allocatedType, bool newImage, std::uint32_t spillTypes) {
    return allocateMemoryWithReuse(allocation, operation, hostType, allocatedType, newImage, {}, spillTypes);
}

VkDeviceMemory BufferPool::allocateMemoryWithReuse(const VkMemoryAllocateInfo& allocation, const char* operation, std::optional<std::uint32_t> hostType, std::uint32_t* allocatedType, bool newImage, const std::function<bool(std::uint32_t)>& reuse, std::uint32_t spillTypes) {
    if (allocatedType != nullptr) *allocatedType = allocation.memoryTypeIndex;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    auto limit = allocationLimitPaused() ? 0u : allocationLimit;
    bool limited = false;
    const auto allocate = [&](const VkMemoryAllocateInfo& info) {
        return MemoryAccounting::Allocate(allocateMemory, device, limit, info, &memory, &limited);
    };
    auto result = allocate(allocation);
    if (limited) {
        if (reuse && reuse(allocation.memoryTypeIndex)) return VK_NULL_HANDLE;
        for (unsigned round = 0; round < allocationLimitRounds && limited && !allocationLimitPaused(); ++round) {
            if (releaseIdleAllocation() == 0) {
                if (releaseCachedImage() == 0) break;
                if (reuse && reuse(allocation.memoryTypeIndex)) return VK_NULL_HANDLE;
                releaseIdleAllocation();
            }
            memory = VK_NULL_HANDLE;
            result = allocate(allocation);
        }
        if (limited) {
            if (!allocationLimitPaused()) allocationLimitPausedUntil.store((std::chrono::steady_clock::now() + recoveryPause()).time_since_epoch().count(), std::memory_order_relaxed);
            limit = 0;
            memory = VK_NULL_HANDLE;
            result = allocate(allocation);
            static std::atomic<std::uint64_t> passes{0};
            const auto count = passes.fetch_add(1, std::memory_order_relaxed) + 1;
            if (count <= 5 || (count & (count - 1)) == 0) std::fprintf(stderr, "[bufferpool] %s: a release did not bring the live device allocations under the limit of %u; asked the driver for one past it: result %d, %llu such requests\n", operation, allocationLimit, static_cast<int>(result), static_cast<unsigned long long>(count));
        }
    }
    limit = 0;
    const auto initialResult = result;
    unsigned attempts = 1;
    VkDeviceSize reclaimed = 0;
    VkDeviceSize released = 0;
    bool heldReleased = false;
    const auto exhausted = [](VkResult value) { return value == VK_ERROR_OUT_OF_DEVICE_MEMORY || value == VK_ERROR_OUT_OF_HOST_MEMORY || value == VK_ERROR_TOO_MANY_OBJECTS; };
    const auto hostVisible = [&](std::uint32_t type) { return type < memoryProperties.memoryTypeCount && (memoryProperties.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0; };
    const auto failedHeap = [&](VkResult value) { return value == VK_ERROR_OUT_OF_DEVICE_MEMORY && allocation.memoryTypeIndex < memoryProperties.memoryTypeCount ? std::optional<std::uint32_t>(memoryProperties.memoryTypes[allocation.memoryTypeIndex].heapIndex) : std::nullopt; };
    const auto releaseHostMemory = [&] {
        if (const auto release = hostMemoryRelease.load(std::memory_order_acquire); release != nullptr) release(this);
    };
    const bool tracked = allocation.memoryTypeIndex < recoveryPausedUntil.size();
    const bool fallback = hostType.has_value() && *hostType != allocation.memoryTypeIndex;
    const bool paused = fallback && tracked && std::chrono::steady_clock::now().time_since_epoch().count() < recoveryPausedUntil[allocation.memoryTypeIndex].load(std::memory_order_relaxed);
    const bool deferredRecovery = paused && initialResult == VK_ERROR_OUT_OF_DEVICE_MEMORY;
    bool otherHeapsKept = paused;
    const auto heapBytes = [&](std::uint32_t type) { return type < memoryProperties.memoryTypeCount ? memoryProperties.memoryHeaps[memoryProperties.memoryTypes[type].heapIndex].size : VkDeviceSize{0}; };
    auto largestHeap = heapBytes(allocation.memoryTypeIndex);
    if (fallback) largestHeap = std::max(largestHeap, heapBytes(*hostType));
    if (exhausted(result) && reuse && reuse(allocation.memoryTypeIndex)) return VK_NULL_HANDLE;
    if (exhausted(result) && !deferredRecovery) {
        if (hostVisible(allocation.memoryTypeIndex) || (hostType.has_value() && hostVisible(*hostType))) releaseHostMemory();
        const auto heap = failedHeap(result);
        bool kept = false;
        reclaimed = trim(heap, &kept);
        otherHeapsKept = heap.has_value();
        if (reuse && reuse(allocation.memoryTypeIndex)) return VK_NULL_HANDLE;
        if (reclaimed != 0 || kept) {
            memory = VK_NULL_HANDLE;
            result = allocate(allocation);
            ++attempts;
        }
    }
    const auto trimKept = [&] {
        otherHeapsKept = false;
        const auto trimmed = trim(std::nullopt);
        reclaimed += trimmed;
        return trimmed;
    };
    const auto widen = [&] {
        if (!exhausted(result) || result == VK_ERROR_OUT_OF_DEVICE_MEMORY || !otherHeapsKept) return false;
        const auto trimmed = trimKept();
        if (reuse && reuse(allocation.memoryTypeIndex)) return true;
        if (trimmed != 0) {
            memory = VK_NULL_HANDLE;
            result = allocate(allocation);
            ++attempts;
        }
        return false;
    };
    const auto reclaimCache = [&] {
        if (cacheReclaim != nullptr) released = cacheReclaim(ReclaimTarget(allocation.allocationSize), newImage);
        if (reuse && reuse(allocation.memoryTypeIndex)) return true;
        if (released != 0) {
            const auto heap = failedHeap(result);
            reclaimed += trim(heap);
            otherHeapsKept = otherHeapsKept || heap.has_value();
            memory = VK_NULL_HANDLE;
            result = allocate(allocation);
            ++attempts;
        }
        if (exhausted(result) && releaseHeldImageRanges()) {
            heldReleased = true;
            if (reuse && reuse(allocation.memoryTypeIndex)) return true;
            const auto heap = failedHeap(result);
            reclaimed += trim(heap);
            otherHeapsKept = otherHeapsKept || heap.has_value();
            memory = VK_NULL_HANDLE;
            result = allocate(allocation);
            ++attempts;
        }
        return false;
    };
    if (widen()) return VK_NULL_HANDLE;
    if (exhausted(result) && !deferredRecovery && reclaimCache()) return VK_NULL_HANDLE;
    if (widen()) return VK_NULL_HANDLE;
    if (!paused && tracked && result == VK_ERROR_OUT_OF_DEVICE_MEMORY && reclaimed == 0 && released == 0 && !heldReleased) recoveryPausedUntil[allocation.memoryTypeIndex].store((std::chrono::steady_clock::now() + recoveryPause()).time_since_epoch().count(), std::memory_order_relaxed);
    for (bool recoverAfterHostRefusal = deferredRecovery; result == VK_ERROR_OUT_OF_DEVICE_MEMORY && fallback; recoverAfterHostRefusal = false) {
        if (reuse && reuse(*hostType)) return VK_NULL_HANDLE;
        auto host = allocation;
        host.memoryTypeIndex = *hostType;
        memory = VK_NULL_HANDLE;
        result = allocate(host);
        ++attempts;
        if (exhausted(result) && otherHeapsKept) {
            if (hostVisible(*hostType)) releaseHostMemory();
            const auto trimmed = trimKept();
            if (reuse && reuse(*hostType)) return VK_NULL_HANDLE;
            if (trimmed != 0) {
                memory = VK_NULL_HANDLE;
                result = allocate(host);
                ++attempts;
            }
        }
        if (result == VK_SUCCESS) {
            if (allocatedType != nullptr) *allocatedType = *hostType;
            MemoryAccounting::Record(device, memory, host, memoryProperties, operation);
            static std::atomic<std::uint64_t> placements{0}, placedBytes{0};
            const auto count = placements.fetch_add(1, std::memory_order_relaxed) + 1;
            const auto total = placedBytes.fetch_add(allocation.allocationSize, std::memory_order_relaxed) + allocation.allocationSize;
            if (count <= 5 || (count & (count - 1)) == 0) std::fprintf(stderr, "[bufferpool] %s: memory type %u is out of device memory for %llu bytes after reclaiming %llu and releasing %llu; placed in host memory type %u until it is released; %llu such allocations, %llu MiB\n", operation, allocation.memoryTypeIndex, static_cast<unsigned long long>(allocation.allocationSize), static_cast<unsigned long long>(reclaimed), static_cast<unsigned long long>(released), *hostType, static_cast<unsigned long long>(count), static_cast<unsigned long long>(total >> 20u));
            return memory;
        }
        if (!recoverAfterHostRefusal || !exhausted(result)) break;
        const auto hostFailure = result;
        result = initialResult;
        if (reclaimCache()) return VK_NULL_HANDLE;
        if (released == 0 && !heldReleased) {
            result = hostFailure;
            break;
        }
        if (widen()) return VK_NULL_HANDLE;
    }
    // APS5_SPILL_ALL_HOST: last-resort spill for allocations whose caller gave no host-visible fallback (the buffer
    // path died with a 1 MiB buffer when the device heap was full). When the device heap is exhausted, try the host
    // visible memory types the resource accepts (spillTypes) and bind it there; the driver pages it over the bus. Slow, but the title
    // keeps running instead of aborting. Opt-in. A caller that passes no spillTypes gets no spill.
    if (result == VK_ERROR_OUT_OF_DEVICE_MEMORY && std::getenv("APS5_SPILL_ALL_HOST") != nullptr && (!hostType.has_value() || *hostType == allocation.memoryTypeIndex)) {
        const auto typeCount = std::min<std::uint32_t>(memoryProperties.memoryTypeCount, VK_MAX_MEMORY_TYPES);
        for (std::uint32_t type = 0; type < typeCount; ++type) {
            if (type == allocation.memoryTypeIndex || (spillTypes & (1u << type)) == 0) continue;
            if ((memoryProperties.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) == 0) continue;
            largestHeap = std::max(largestHeap, heapBytes(type));
            auto spill = allocation;
            spill.memoryTypeIndex = type;
            memory = VK_NULL_HANDLE;
            result = allocate(spill);
            ++attempts;
            if (exhausted(result)) {
                const auto freed = trim(memoryProperties.memoryTypes[type].heapIndex);
                reclaimed += freed;
                if (freed != 0) {
                    memory = VK_NULL_HANDLE;
                    result = allocate(spill);
                    ++attempts;
                }
            }
            if (result == VK_SUCCESS) {
                if (allocatedType != nullptr) *allocatedType = type;
                MemoryAccounting::Record(device, memory, spill, memoryProperties, operation);
                static std::atomic<std::uint64_t> spills{0};
                if (spills.fetch_add(1, std::memory_order_relaxed) < 8) std::fprintf(stderr, "[bufferpool] %s: spilled %llu bytes from memory type %u to host memory type %u\n", operation, static_cast<unsigned long long>(allocation.allocationSize), allocation.memoryTypeIndex, type);
                return memory;
            }
        }
    }
    if (result == VK_SUCCESS) {
        MemoryAccounting::Record(device, memory, allocation, memoryProperties, operation);
        if (attempts > 1) std::fprintf(stderr, "[bufferpool] %s recovered: allocation=%llu reclaimed=%llu released=%llu initialResult=%d attempts=%u\n", operation, static_cast<unsigned long long>(allocation.allocationSize), static_cast<unsigned long long>(reclaimed), static_cast<unsigned long long>(released), static_cast<int>(initialResult), attempts);
        return memory;
    }
    char details[1536];
    std::snprintf(details, sizeof(details), "%s: allocation=%llu memoryType=%u reclaimed=%llu released=%llu initialResult=%d attempts=%u", operation, static_cast<unsigned long long>(allocation.allocationSize), allocation.memoryTypeIndex, static_cast<unsigned long long>(reclaimed), static_cast<unsigned long long>(released), static_cast<int>(initialResult), attempts);
    if (memoryProperties2 != nullptr && physical != VK_NULL_HANDLE) {
        const auto budget = ReadMemoryBudget(memoryProperties2, physical, memoryProperties, 0);
        auto used = std::strlen(details);
        for (std::uint32_t heap = 0; heap < memoryProperties.memoryHeapCount && heap < VK_MAX_MEMORY_HEAPS; ++heap) {
            const auto remaining = sizeof(details) - used;
            const auto appended = std::snprintf(details + used, remaining, "; heap %u %llu/%llu MiB", heap, static_cast<unsigned long long>(budget.heapUsage[heap] >> 20u), static_cast<unsigned long long>(budget.heapBudget[heap] >> 20u));
            if (appended < 0 || static_cast<std::size_t>(appended) >= remaining) break;
            used += static_cast<std::size_t>(appended);
        }
    }
    if (result == VK_ERROR_DEVICE_LOST) ReportDeviceLost();
    const MemoryAllocationError error(result, details);
    if (largestHeap != 0 && allocation.allocationSize > largestHeap) throw std::runtime_error(error.what());
    throw error;
}

VkDeviceSize BufferPool::ImageBudget(VkDeviceSize deviceBudget) {
    static const char* value = std::getenv("APS5_IMAGE_POOL_MIB");
    if (value != nullptr) return static_cast<VkDeviceSize>(std::strtoull(value, nullptr, 10)) << 20u;
    return deviceBudget / 4u;
}

VkDeviceSize BufferPool::HostImageBudget() {
    static const VkDeviceSize value = [] {
        const char* text = std::getenv("APS5_HOST_IMAGE_POOL_MIB");
        return (text != nullptr ? static_cast<VkDeviceSize>(std::strtoull(text, nullptr, 10)) : VkDeviceSize{1024}) << 20u;
    }();
    return value;
}

bool BufferPool::hostImagePooled(VkDeviceSize bytes, std::uint32_t memoryType) const {
    return hostImageTier.budget != 0 && bytes != 0 && bytes <= hostImageTier.budget && memoryType < memoryProperties.memoryTypeCount && (memoryProperties.memoryTypes[memoryType].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) == 0 && (memoryProperties.memoryHeaps[memoryProperties.memoryTypes[memoryType].heapIndex].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) == 0;
}

bool BufferPool::imagePooled(VkDeviceSize bytes, std::uint32_t memoryType) const {
    return imageBudget != 0 && bytes != 0 && bytes <= imageBudget && bytes <= deviceTier.budget && memoryType < memoryProperties.memoryTypeCount && DeviceTiered(memoryProperties.memoryTypes[memoryType].propertyFlags);
}

bool BufferPool::heapOverBudget(std::uint32_t memoryType) {
    if (memoryProperties2 == nullptr || physical == VK_NULL_HANDLE || memoryType >= memoryProperties.memoryTypeCount) return false;
    const auto heapBit = 1u << memoryProperties.memoryTypes[memoryType].heapIndex;
    const auto now = std::chrono::steady_clock::now();
    if (heapRead != std::chrono::steady_clock::time_point{} && now - heapRead < std::chrono::milliseconds(100)) return (heapOver & heapBit) != 0;
    const auto reported = ReadMemoryBudget(memoryProperties2, physical, memoryProperties);
    heapRead = now;
    heapOver = 0;
    for (std::uint32_t heap = 0; heap < memoryProperties.memoryHeapCount && heap < VK_MAX_MEMORY_HEAPS; ++heap) {
        if ((memoryProperties.memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0 && reported.heapBudget[heap] != 0 && reported.heapUsage[heap] > reported.heapBudget[heap]) heapOver |= 1u << heap;
    }
    return (heapOver & heapBit) != 0;
}

VkDeviceMemory BufferPool::TakeImageMemory(const VkMemoryAllocateInfo& allocation, const char* operation, std::optional<std::uint32_t> hostType, std::uint32_t* allocatedType, bool newImage, std::uint32_t spillTypes) {
    const auto type = allocation.memoryTypeIndex;
    if (imagePooled(allocation.allocationSize, type)) {
        std::lock_guard lock(mutex);
        ++clock;
        const auto found = deviceTier.free.find({static_cast<std::size_t>(allocation.allocationSize), 0, memoryProperties.memoryTypes[type].propertyFlags, type});
        if (found != deviceTier.free.end() && !found->second.empty()) {
            auto& slots = found->second;
            const auto memory = slots.back().allocation.memory;
            imageOrder.erase(slots.back().order);
            slots.pop_back();
            if (slots.empty()) deviceTier.free.erase(found);
            --deviceTier.slots;
            deviceTier.retainedBytes -= allocation.allocationSize;
            --imageSlots;
            imageBytes -= allocation.allocationSize;
            ++imageHits;
            MemoryAccounting::Use(device, memory, operation);
            if (allocatedType != nullptr) *allocatedType = type;
            return memory;
        }
        ++imageMisses;
    } else if (hostImagePooled(allocation.allocationSize, type)) {
        std::lock_guard lock(mutex);
        const auto found = hostImageTier.free.find({static_cast<std::size_t>(allocation.allocationSize), 0, memoryProperties.memoryTypes[type].propertyFlags, type});
        if (found != hostImageTier.free.end() && !found->second.empty()) {
            auto& slots = found->second;
            const auto memory = slots.back().allocation.memory;
            hostImageOrder.erase(slots.back().order);
            slots.pop_back();
            if (slots.empty()) hostImageTier.free.erase(found);
            --hostImageTier.slots;
            hostImageTier.retainedBytes -= allocation.allocationSize;
            ++hostImageTier.hits;
            MemoryAccounting::Use(device, memory, operation);
            if (allocatedType != nullptr) *allocatedType = type;
            return memory;
        }
        ++hostImageTier.misses;
    }
    return AllocateMemory(allocation, operation, hostType, allocatedType, newImage, spillTypes);
}

void BufferPool::PutImageMemory(VkDeviceMemory memory, VkDeviceSize bytes, std::uint32_t memoryType) noexcept {
    if (memory == VK_NULL_HANDLE) return;
    imageMemoryReleasedBytes += bytes;
    if (!imagePooled(bytes, memoryType)) {
        if (!hostImagePooled(bytes, memoryType)) {
            MemoryAccounting::Free(freeMemory, device, memory);
            return;
        }
        BufferAllocation retained{VK_NULL_HANDLE, memory, nullptr, 0, bytes, static_cast<std::size_t>(bytes), 0, memoryProperties.memoryTypes[memoryType].propertyFlags};
        retained.memoryType = memoryType;
        std::vector<BufferAllocation> evicted;
        try {
            std::lock_guard lock(mutex);
            while (!hostImageOrder.empty() && hostImageTier.retainedBytes + bytes > hostImageTier.budget) {
                const Slot* oldest = hostImageOrder.front();
                const SlotKey key{oldest->allocation.bytes, 0, oldest->allocation.properties, oldest->allocation.memoryType};
                const auto found = hostImageTier.free.find(key);
                evicted.push_back(oldest->allocation);
                hostImageOrder.pop_front();
                hostImageTier.retainedBytes -= oldest->allocation.allocationBytes;
                found->second.pop_front();
                if (found->second.empty()) hostImageTier.free.erase(found);
                --hostImageTier.slots;
                ++hostImageTier.evictions;
            }
            const SlotKey key{retained.bytes, 0, retained.properties, memoryType};
            auto& slots = hostImageTier.free[key];
            slots.push_back({retained, ++clock, {}});
            try {
                slots.back().order = hostImageOrder.insert(hostImageOrder.end(), &slots.back());
            } catch (...) {
                slots.pop_back();
                if (slots.empty()) hostImageTier.free.erase(key);
                throw;
            }
            ++hostImageTier.slots;
            hostImageTier.retainedBytes += bytes;
            MemoryAccounting::Retain(device, memory, bytes);
        } catch (...) {
            destroy(retained);
        }
        for (const auto& gone : evicted) destroy(gone, true);
        return;
    }
    BufferAllocation allocation{VK_NULL_HANDLE, memory, nullptr, 0, bytes, static_cast<std::size_t>(bytes), 0, memoryProperties.memoryTypes[memoryType].propertyFlags};
    allocation.memoryType = memoryType;
    std::vector<BufferAllocation> evicted;
    try {
        std::lock_guard lock(mutex);
        const bool exceedsPool = bytes > imageBudget - std::min(imageBudget, retainedImageSlabBytes.load(std::memory_order_relaxed));
        if (heapOverBudget(memoryType) || exceedsPool) {
            const auto heap = memoryProperties.memoryTypes[memoryType].heapIndex;
            const auto floor = exceedsPool ? 0 : RetainedFloor();
            VkDeviceSize kept = 0;
            for (const auto* slot : imageOrder) {
                if (floor != 0 && memoryProperties.memoryTypes[slot->allocation.memoryType].heapIndex == heap) kept += slot->allocation.allocationBytes;
            }
            for (auto next = imageOrder.begin(); next != imageOrder.end();) {
                const auto order = next++;
                const auto type = (*order)->allocation.memoryType;
                if (!exceedsPool && memoryProperties.memoryTypes[type].heapIndex != heap) continue;
                if (floor != 0 && kept < floor + (*order)->allocation.allocationBytes) break;
                kept -= std::min(kept, (*order)->allocation.allocationBytes);
                evictImageSlot(order, evicted);
            }
            evicted.push_back(allocation);
        } else {
            while (imageSlots != 0 && imageBytes + bytes + retainedImageSlabBytes.load(std::memory_order_relaxed) > imageBudget && evictOldestImage(evicted)) {
            }
            while (deviceTier.slots != 0 && (deviceTier.retainedBytes + bytes > deviceTier.budget || deviceTier.slots >= maxSlots)) evictOldest(deviceTier, evicted);
            const SlotKey imageKey{allocation.bytes, 0, allocation.properties, memoryType};
            auto& slots = deviceTier.free[imageKey];
            slots.push_back({allocation, ++clock, {}});
            try {
                slots.back().order = imageOrder.insert(imageOrder.end(), &slots.back());
            } catch (...) {
                slots.pop_back();
                if (slots.empty()) deviceTier.free.erase(imageKey);
                throw;
            }
            ++deviceTier.slots;
            deviceTier.retainedBytes += bytes;
            ++imageSlots;
            imageBytes += bytes;
            MemoryAccounting::Retain(device, memory, bytes);
        }
    } catch (...) {
        destroy(allocation);
    }
    for (const auto& gone : evicted) destroy(gone, true);
}

std::size_t BufferPool::RetainedImages() {
    std::lock_guard lock(mutex);
    return imageSlots;
}

VkDeviceSize BufferPool::ReleaseRetainedImages(VkDeviceSize bytes) {
    std::vector<BufferAllocation> evicted;
    {
        std::lock_guard lock(mutex);
        evicted.reserve(imageOrder.size());
        for (VkDeviceSize taken = 0; taken < bytes && !imageOrder.empty();) {
            taken += imageOrder.front()->allocation.allocationBytes;
            evictImageSlot(imageOrder.begin(), evicted);
        }
    }
    VkDeviceSize released = 0;
    for (const auto& gone : evicted) released += destroy(gone, true);
    return released;
}

VkDeviceSize BufferPool::ReclaimTarget(VkDeviceSize bytes) {
    const auto reserve = std::max<VkDeviceSize>(bytes, VkDeviceSize{256} << 20u);
    const auto limit = std::numeric_limits<VkDeviceSize>::max();
    return bytes > limit - reserve ? limit : bytes + reserve;
}

bool BufferPool::SlabEligible(std::size_t capacity, VkDeviceSize alignment, VkDeviceSize size, VkDeviceSize atom) {
    if (capacity >= classLimit || size > capacity || !std::has_single_bit(capacity)) return false;
    const auto alignmentOk = alignment == 0 || (std::has_single_bit(alignment) && alignment <= capacity);
    const auto atomOk = atom <= 1 || (std::has_single_bit(atom) && atom <= capacity);
    return alignmentOk && atomOk;
}

VkDeviceSize BufferPool::SlabBlockBytes(std::size_t capacity) {
    return std::max<VkDeviceSize>(VkDeviceSize{2} << 20u, static_cast<VkDeviceSize>(capacity) * 8u);
}

std::uint64_t BufferPool::SlabKey(std::uint32_t memoryType, std::size_t capacity, bool addressable) {
    return (static_cast<std::uint64_t>(memoryType) << 40u) | (static_cast<std::uint64_t>(addressable ? 1u : 0u) << 39u) | static_cast<std::uint64_t>(capacity);
}

SlabSlot BufferPool::TakeSlot(const Context& context, std::uint32_t memoryType, std::size_t capacity, bool addressable, std::uint32_t spillTypes) {
    const auto key = SlabKey(memoryType, capacity, addressable);
    const auto takeFrom = [&](SlabBlock& block, Slab& slab) {
        const auto index = block.free.back();
        block.free.pop_back();
        if (block.used++ == 0) --slab.emptyBlocks;
        if (block.free.empty()) slab.available.erase(std::find(slab.available.begin(), slab.available.end(), &block));
        const auto offset = static_cast<VkDeviceSize>(index) * block.slotBytes;
        MemoryAccounting::RetainPart(device, block.memory, block.slotBytes, false);
        return SlabSlot{block.memory, offset, block.mapping != nullptr ? block.mapping + offset : nullptr, block.memoryType};
    };
    {
        std::lock_guard lock(slabMutex);
        auto& slab = slabs[key];
        if (!slab.available.empty()) return takeFrom(*slab.available.back(), slab);
    }
    const auto blockBytes = SlabBlockBytes(capacity);
    const auto release = [this](SlabBlock* block) noexcept {
        if (block->memory != VK_NULL_HANDLE) freeBlock(*block);
        delete block;
    };
    std::unique_ptr<SlabBlock, decltype(release)> block(new SlabBlock, release);
    block->slotBytes = capacity;
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    const VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, nullptr, VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT, 0};
    if (addressable) allocation.pNext = &flags;
    allocation.allocationSize = blockBytes;
    allocation.memoryTypeIndex = memoryType;
    std::uint32_t allocatedType = memoryType;
    block->memory = AllocateMemory(allocation, "vkAllocateMemory buffer slab", std::nullopt, &allocatedType, false, spillTypes);
    block->slab = key;
    block->memoryType = allocatedType;
    PerformanceTrace::Allocated(AllocationPool::BufferPool, blockBytes);
    if ((context.memory.memoryTypes[allocatedType].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0) {
        void* mapping = nullptr;
        const auto mapped = mapMemory(device, block->memory, 0, VK_WHOLE_SIZE, 0, &mapping);
        Check(mapped, "vkMapMemory buffer slab");
        block->mapping = static_cast<std::byte*>(mapping);
    }
    const auto slots = static_cast<std::uint32_t>(blockBytes / capacity);
    block->free.reserve(slots);
    for (std::uint32_t index = slots; index-- != 0;) block->free.push_back(index);
    MemoryAccounting::Retain(device, block->memory, blockBytes);
    std::lock_guard lock(slabMutex);
    auto& slab = slabs[key];
    if (slab.blocks == slab.available.capacity()) slab.available.reserve(std::max<std::size_t>(1, slab.available.capacity() * 2));
    auto& inserted = *block;
    const auto owner = slabBlocks.try_emplace(inserted.memory).first;
    owner->second.reset(block.release());
    slab.available.push_back(&inserted);
    ++slab.blocks;
    ++slab.emptyBlocks;
    return takeFrom(*slab.available.back(), slab);
}

void BufferPool::freeBlock(SlabBlock& block) noexcept {
    if (block.mapping != nullptr) unmap(device, block.memory);
    MemoryAccounting::Free(freeMemory, device, block.memory);
    PerformanceTrace::Freed(AllocationPool::BufferPool, SlabBlockBytes(block.slotBytes));
}

VkDeviceSize BufferPool::PutSlot(VkDeviceMemory memory, VkDeviceSize offset) noexcept {
    std::unique_ptr<SlabBlock> released;
    {
        std::lock_guard lock(slabMutex);
        const auto found = slabBlocks.find(memory);
        if (found == slabBlocks.end()) return 0;
        auto& block = *found->second;
        auto& slab = slabs[block.slab];
        if (block.free.empty()) slab.available.push_back(&block);
        block.free.push_back(static_cast<std::uint32_t>(offset / block.slotBytes));
        MemoryAccounting::RetainPart(device, memory, block.slotBytes, true);
        if (--block.used != 0) return 0;
        if (slab.emptyBlocks == 0) {
            ++slab.emptyBlocks;
            return 0;
        }
        slab.available.erase(std::find(slab.available.begin(), slab.available.end(), &block));
        --slab.blocks;
        released = std::move(found->second);
        slabBlocks.erase(found);
    }
    freeBlock(*released);
    return SlabBlockBytes(released->slotBytes);
}

std::size_t BufferPool::SlabBlocks() {
    std::lock_guard lock(slabMutex);
    return slabBlocks.size();
}

bool BufferPool::DeviceTierEnabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("APS5_STAGING_POOL_MIB");
        return value == nullptr || std::strtoull(value, nullptr, 10) != 0;
    }();
    return enabled;
}

VkDeviceSize BufferPool::DeviceBudget(const VkPhysicalDeviceMemoryProperties& memory, const VkPhysicalDeviceMemoryBudgetPropertiesEXT* reported, bool integratedGpu) {
    static const char* value = std::getenv("APS5_STAGING_POOL_MIB");
    if (value != nullptr) return static_cast<VkDeviceSize>(std::strtoull(value, nullptr, 10)) << 20u;
    std::optional<std::uint32_t> largest;
    for (std::uint32_t heap = 0; heap < memory.memoryHeapCount && heap < VK_MAX_MEMORY_HEAPS; ++heap) {
        if ((memory.memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0 && (!largest || memory.memoryHeaps[heap].size > memory.memoryHeaps[*largest].size)) largest = heap;
    }
    VkDeviceSize size = largest ? memory.memoryHeaps[*largest].size : 0;
    if (largest && reported != nullptr && reported->heapBudget[*largest] != 0) size = std::min(size, reported->heapBudget[*largest]);
    if (largest && (integratedGpu || systemMemoryHeap(memory, *largest))) return std::max<VkDeviceSize>(VkDeviceSize{128} << 20u, size / 64u);
    return std::max<VkDeviceSize>(VkDeviceSize{512} << 20u, size / 8u);
}

VkDeviceSize BufferPool::deviceBudget(const Context& context) {
    if (!DeviceTierEnabled()) return 0;
    if (context.memoryProperties2 == nullptr || context.physical == VK_NULL_HANDLE) return DeviceBudget(context.BudgetMemory(), nullptr, context.memoryPolicy.stagingPoolInSystemMemory);
    const auto reported = context.ReportedBudget();
    return DeviceBudget(context.BudgetMemory(), &reported, context.memoryPolicy.stagingPoolInSystemMemory);
}

VkDeviceSize BufferPool::destroy(const BufferAllocation& allocation, bool retained) noexcept {
    if (allocation.slab) {
        if (retained) MemoryAccounting::RetainPart(device, allocation.memory, allocation.allocationBytes, false);
        destroyBuffer(device, allocation.buffer, nullptr);
        return PutSlot(allocation.memory, allocation.offset);
    }
    // Device-local allocations (see DeviceBuffer) are never mapped.
    if (allocation.mapping != nullptr) unmap(device, allocation.memory);
    if (allocation.buffer != VK_NULL_HANDLE) destroyBuffer(device, allocation.buffer, nullptr);
    MemoryAccounting::Free(freeMemory, device, allocation.memory);
    if (allocation.buffer != VK_NULL_HANDLE) PerformanceTrace::Freed(AllocationPool::BufferPool, allocation.allocationBytes);
    return allocation.allocationBytes;
}

bool BufferPool::DeviceTiered(VkMemoryPropertyFlags properties) {
    return (properties & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) != 0 && (properties & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) == 0 && DeviceTierEnabled();
}

std::size_t BufferPool::Capacity(std::size_t bytes) {
    constexpr std::size_t smallest = 256;
    if (exactSizes()) return bytes;
    if (bytes < classLimit) return std::max(smallest, std::bit_ceil(bytes));
    const auto step = std::bit_floor(bytes) >> deviceClassBits;
    return (bytes + step - 1) / step * step;
}

std::size_t BufferPool::NextCapacity(std::size_t capacity) {
    return capacity < classLimit ? capacity * 2 : capacity + (std::bit_floor(capacity) >> deviceClassBits);
}

VkBufferUsageFlags BufferPool::Usage(VkBufferUsageFlags usage, VkMemoryPropertyFlags properties) {
    return DeviceTiered(properties) ? usage | deviceUsage : usage;
}

BufferPool::Tier& BufferPool::tierFor(std::size_t capacity, VkMemoryPropertyFlags properties) {
    if (DeviceTiered(properties)) return sharedTiers() || capacity >= classLimit ? deviceTier : smallDeviceTier;
    return !sharedTiers() && capacity < classLimit ? smallTier : largeTier;
}

std::optional<BufferAllocation> BufferPool::Take(std::size_t bytes, VkBufferUsageFlags usage, VkMemoryPropertyFlags properties, const char* category, bool hostPlaced) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    const auto capacity = Capacity(bytes);
    std::lock_guard lock(mutex);
    ++clock;
    if (profile) {
        static auto lastReport = std::chrono::steady_clock::now();
        const auto now = std::chrono::steady_clock::now();
        if (now - lastReport > std::chrono::seconds(10)) {
            lastReport = now;
            AgcDriver::ProfilePrint_nid_no_patch("[bufferpool] small: %llu hits, %llu misses, %llu evictions, %zu retained (%.0f MiB); large: %llu hits, %llu misses, %llu evictions, %zu retained (%.0f MiB)%s; device: %llu hits, %llu misses, %llu evictions, %zu retained (%.0f MiB of %llu); small device: %llu hits, %llu misses, %llu evictions, %zu retained (%.0f MiB of %llu); images: %llu hits, %llu misses, %llu evictions, %zu retained (%.0f MiB of %llu)\n", static_cast<unsigned long long>(smallTier.hits), static_cast<unsigned long long>(smallTier.misses), static_cast<unsigned long long>(smallTier.evictions), smallTier.slots, smallTier.retainedBytes / 1048576.0, static_cast<unsigned long long>(largeTier.hits), static_cast<unsigned long long>(largeTier.misses), static_cast<unsigned long long>(largeTier.evictions), largeTier.slots, largeTier.retainedBytes / 1048576.0, sharedTiers() ? " (shared)" : "", static_cast<unsigned long long>(deviceTier.hits), static_cast<unsigned long long>(deviceTier.misses), static_cast<unsigned long long>(deviceTier.evictions), deviceTier.slots, deviceTier.retainedBytes / 1048576.0, static_cast<unsigned long long>(deviceTier.budget >> 20u), static_cast<unsigned long long>(smallDeviceTier.hits), static_cast<unsigned long long>(smallDeviceTier.misses), static_cast<unsigned long long>(smallDeviceTier.evictions), smallDeviceTier.slots, smallDeviceTier.retainedBytes / 1048576.0, static_cast<unsigned long long>(smallDeviceTier.budget >> 20u), static_cast<unsigned long long>(imageHits), static_cast<unsigned long long>(imageMisses), static_cast<unsigned long long>(imageEvictions), imageSlots, imageBytes / 1048576.0, static_cast<unsigned long long>(imageBudget >> 20u));
        }
    }
    auto& tier = tierFor(capacity, properties);
    const auto largest = (&tier == &deviceTier || &tier == &smallDeviceTier) && !exactSizes() && bytes <= std::numeric_limits<std::size_t>::max() / 2 ? std::max(capacity, bytes * 2) : capacity;
    auto found = tier.free.end();
    for (auto size = capacity; size <= largest && found == tier.free.end(); size = NextCapacity(size)) found = tier.free.find({size, usage, properties, 0, hostPlaced});
    if (found == tier.free.end() || found->second.empty()) {
        if (!hostPlaced) ++tier.misses;
        return std::nullopt;
    }
    auto& slots = found->second;
    const auto newest = std::prev(slots.end());
    auto chosen = newest;
    for (std::size_t scanned = 1; chosen->allocation.bufferBytes != bytes && scanned < exactSizeScan && chosen != slots.begin(); ++scanned) --chosen;
    if (chosen->allocation.bufferBytes != bytes) chosen = newest;
    auto result = chosen->allocation;
    slots.erase(chosen);
    if (slots.empty()) tier.free.erase(found);
    --tier.slots;
    tier.retainedBytes -= result.allocationBytes;
    ++tier.hits;
    if (result.slab) MemoryAccounting::RetainPart(device, result.memory, result.allocationBytes, false);
    else MemoryAccounting::Use(device, result.memory, category);
    return result;
}

void BufferPool::evictOldest(Tier& tier, std::vector<BufferAllocation>& evicted) {
    const auto oldest = std::min_element(tier.free.begin(), tier.free.end(), [](const auto& left, const auto& right) { return left.second.front().lastUse < right.second.front().lastUse; });
    evictFront(tier, oldest, evicted);
}

void BufferPool::evictFront(Tier& tier, decltype(Tier::free)::iterator slots, std::vector<BufferAllocation>& evicted) {
    // First: a throw here leaves the slot retained and counted.
    evicted.push_back(slots->second.front().allocation);
    tier.retainedBytes -= slots->second.front().allocation.allocationBytes;
    if (&tier == &hostImageTier) {
        hostImageOrder.erase(slots->second.front().order);
    } else if (slots->second.front().allocation.buffer == VK_NULL_HANDLE) {
        imageOrder.erase(slots->second.front().order);
        imageBytes -= slots->second.front().allocation.allocationBytes;
        --imageSlots;
        ++imageEvictions;
    }
    slots->second.pop_front();
    if (slots->second.empty()) tier.free.erase(slots);
    --tier.slots;
    ++tier.evictions;
}

bool BufferPool::allocationLimitPaused() const {
    return std::chrono::steady_clock::now().time_since_epoch().count() < allocationLimitPausedUntil.load(std::memory_order_relaxed);
}

VkDeviceSize BufferPool::releaseIdleAllocation() {
    std::vector<BufferAllocation> evicted;
    {
        std::lock_guard lock(mutex);
        Tier* selected = nullptr;
        decltype(Tier::free)::iterator oldest;
        for (auto* tier : {&smallTier, &largeTier, &deviceTier, &smallDeviceTier, &hostImageTier}) {
            for (auto slots = tier->free.begin(); slots != tier->free.end(); ++slots) {
                const auto& slot = slots->second.front();
                if (slot.allocation.slab || (selected != nullptr && slot.lastUse >= oldest->second.front().lastUse)) continue;
                selected = tier;
                oldest = slots;
            }
        }
        if (selected != nullptr) evictFront(*selected, oldest, evicted);
    }
    if (!evicted.empty()) return destroy(evicted.front(), true);
    if (const auto released = releaseEmptySlabBlock(std::nullopt, nullptr); released != 0) return released;
    return trimImageBlocks();
}

VkDeviceSize BufferPool::releaseCachedImage() {
    if (cacheReclaim == nullptr) return 0;
    struct Wanted {
        bool previous = std::exchange(allocationSlotWanted, true);
        ~Wanted() { allocationSlotWanted = previous; }
    } wanted;
    return cacheReclaim(1, true);
}

void BufferPool::evictImageSlot(std::list<Slot*>::iterator order, std::vector<BufferAllocation>& evicted) {
    const Slot* oldest = *order;
    const SlotKey key{oldest->allocation.bytes, 0, oldest->allocation.properties, oldest->allocation.memoryType};
    const auto found = deviceTier.free.find(key);
    evicted.push_back(oldest->allocation);
    imageOrder.erase(order);
    const auto bytes = oldest->allocation.allocationBytes;
    deviceTier.retainedBytes -= bytes;
    imageBytes -= bytes;
    found->second.pop_front();
    if (found->second.empty()) deviceTier.free.erase(found);
    --deviceTier.slots;
    --imageSlots;
    ++deviceTier.evictions;
    ++imageEvictions;
}

bool BufferPool::evictOldestImage(std::vector<BufferAllocation>& evicted) {
    if (imageOrder.empty()) return false;
    evictImageSlot(imageOrder.begin(), evicted);
    return true;
}

VkDeviceSize ReleaseRetainedImageMemory(const Context& context, VkDeviceSize bytes) {
    return context.bufferPool != nullptr ? context.bufferPool->ReleaseRetainedImages(bytes) : 0;
}

VkDeviceSize BufferPool::RetainedFloor() {
#ifdef _WIN32
    static const VkDeviceSize floor = [] {
        const char* value = std::getenv("APS5_POOL_RETAINED_FLOOR_MIB");
        const auto mib = value != nullptr ? std::clamp<long long>(std::strtoll(value, nullptr, 10), 0, 1LL << 30) : 128;
        return static_cast<VkDeviceSize>(mib) << 20u;
    }();
    return floor;
#else
    return 0;
#endif
}

std::chrono::milliseconds BufferPool::ReleaseHysteresis() {
#ifdef _WIN32
    static const std::chrono::milliseconds hysteresis = [] {
        const char* value = std::getenv("APS5_POOL_RELEASE_HYSTERESIS_MS");
        return std::chrono::milliseconds(value != nullptr ? std::clamp<long long>(std::strtoll(value, nullptr, 10), 0, 600000) : 2000);
    }();
    return hysteresis;
#else
    return std::chrono::milliseconds(0);
#endif
}

bool BufferPool::holdOverBudget(Tier& tier, VkDeviceSize bytes, std::uint32_t memoryType, std::chrono::steady_clock::time_point now) {
    const auto hysteresis = ReleaseHysteresis();
    if (hysteresis.count() == 0 || (&tier != &deviceTier && &tier != &smallDeviceTier) || tier.free.empty()) return false;
    const auto limit = tier.budget > std::numeric_limits<VkDeviceSize>::max() / 2 ? std::numeric_limits<VkDeviceSize>::max() : tier.budget * 2;
    if (tier.retainedBytes + bytes > limit) return false;
    const auto oldest = std::min_element(tier.free.begin(), tier.free.end(), [](const auto& left, const auto& right) { return left.second.front().lastUse < right.second.front().lastUse; });
    if (now - oldest->second.front().released >= hysteresis) return false;
    return !heapOverBudget(memoryType) && heapOver == 0;
}

VkDeviceSize BufferPool::ReclaimIdleDevice(VkDeviceSize bytes, std::chrono::steady_clock::time_point now) {
    if (bytes == 0) return 0;
    std::optional<std::uint32_t> heap;
    for (std::uint32_t index = 0; index < std::min<std::uint32_t>(memoryProperties.memoryHeapCount, VK_MAX_MEMORY_HEAPS); ++index) {
        if ((memoryProperties.memoryHeaps[index].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) == 0) continue;
        if (heap) return 0;
        heap = index;
    }
    return heap ? reclaimIdleDevice(*heap, bytes, now, false) : 0;
}

bool BufferPool::CanReclaimIdleDeviceOnHeap(std::uint32_t heap) const {
    return heap < std::min<std::uint32_t>(memoryProperties.memoryHeapCount, VK_MAX_MEMORY_HEAPS) &&
        (memoryProperties.memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0 &&
        !systemMemoryHeap(memoryProperties, heap) && !IsDeferredMemoryFree(freeMemory);
}

bool BufferPool::idleDeviceAllocationOnHeap(const BufferAllocation& allocation, std::uint32_t heap) const {
    return allocation.buffer != VK_NULL_HANDLE && !allocation.slab && !allocation.hostPlaced &&
        allocation.memoryType < std::min<std::uint32_t>(memoryProperties.memoryTypeCount, VK_MAX_MEMORY_TYPES) &&
        memoryProperties.memoryTypes[allocation.memoryType].heapIndex == heap;
}

VkDeviceSize BufferPool::IdleDeviceRetentionHeadroom(std::uint32_t heap) {
    std::lock_guard lock(mutex);
    VkDeviceSize headroom = 0;
    for (const auto* tier : {&deviceTier, &smallDeviceTier}) {
        auto remaining = tier->budget;
        for (const auto& entry : tier->free) {
            for (const auto& slot : entry.second) {
                if (idleDeviceAllocationOnHeap(slot.allocation, heap)) remaining -= std::min(remaining, slot.allocation.allocationBytes);
            }
        }
        headroom += std::min(remaining, std::numeric_limits<VkDeviceSize>::max() - headroom);
    }
    return headroom;
}

VkDeviceSize BufferPool::ReclaimIdleDeviceOnHeap(std::uint32_t heap, VkDeviceSize bytes, std::chrono::steady_clock::time_point now) {
    return CanReclaimIdleDeviceOnHeap(heap) ? reclaimIdleDevice(heap, bytes, now, true) : 0;
}

VkDeviceSize BufferPool::reclaimIdleDevice(std::uint32_t heap, VkDeviceSize bytes, std::chrono::steady_clock::time_point now, bool includeSmall) {
    std::unique_lock lock(mutex);
    if (!idleRead) {
        idleRead = now;
        idleClock = clock;
        return 0;
    }
    if (now < *idleRead) return 0;
    if (now - *idleRead >= std::chrono::seconds(1)) {
        reclaimBefore = idleClock;
        idleClock = clock;
        idleRead = now;
    }
    const auto cutoff = reclaimBefore;
    auto& scanned = includeSmall ? scannedIdleClocks[heap] : scannedStorageIdleClock;
    if (cutoff <= scanned) return 0;
    const std::array tiers{&deviceTier, &smallDeviceTier};
    VkDeviceSize released = 0;
    constexpr VkDeviceSize maxOvershoot = 64ull << 20u;
    const auto byteLimit = includeSmall ? bytes + std::min(maxOvershoot, std::numeric_limits<VkDeviceSize>::max() - bytes) : std::numeric_limits<VkDeviceSize>::max();
    const auto releaseLimit = includeSmall ? std::size_t{64} : maxSlots;
    const auto floor = RetainedFloor();
    for (std::size_t releases = 0; releases < releaseLimit && released < bytes; ++releases) {
        std::array<VkDeviceSize, 2> idle{};
        for (std::size_t index = 0; floor != 0 && index < tiers.size(); ++index) {
            for (const auto& entry : tiers[index]->free) {
                for (const auto& slot : entry.second) {
                    if (idleDeviceAllocationOnHeap(slot.allocation, heap)) idle[index] += slot.allocation.allocationBytes;
                }
            }
        }
        Tier* selectedTier = nullptr;
        bool skippedOversized = false;
        decltype(deviceTier.free)::iterator selectedList;
        std::deque<Slot>::iterator selectedSlot;
        for (auto* tier : std::span(tiers).first(includeSmall ? tiers.size() : 1u)) {
            for (auto list = tier->free.begin(); list != tier->free.end(); ++list) {
                for (auto slot = list->second.begin(); slot != list->second.end() && slot->lastUse <= cutoff; ++slot) {
                    if (selectedTier != nullptr && slot->lastUse >= selectedSlot->lastUse) break;
                    const auto& allocation = slot->allocation;
                    if (allocation.buffer == VK_NULL_HANDLE || allocation.slab || allocation.hostPlaced) break;
                    if (!idleDeviceAllocationOnHeap(allocation, heap)) continue;
                    if (floor != 0 && idle[tier == &deviceTier ? 0 : 1] < floor + allocation.allocationBytes) continue;
                    if (allocation.allocationBytes > byteLimit - released) {
                        skippedOversized = true;
                        continue;
                    }
                    selectedTier = tier;
                    selectedList = list;
                    selectedSlot = slot;
                    break;
                }
            }
        }
        if (selectedTier == nullptr) {
            if (!skippedOversized) scanned = std::max(scanned, cutoff);
            break;
        }
        const auto allocation = selectedSlot->allocation;
        selectedTier->retainedBytes -= allocation.allocationBytes;
        selectedList->second.erase(selectedSlot);
        if (selectedList->second.empty()) selectedTier->free.erase(selectedList);
        --selectedTier->slots;
        ++selectedTier->evictions;
        lock.unlock();
        const auto freed = destroy(allocation);
        released += std::min(freed, std::numeric_limits<VkDeviceSize>::max() - released);
        lock.lock();
    }
    lock.unlock();
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (profile && released != 0) AgcDriver::ProfilePrint_nid_no_patch("[bufferpool] idle device reclaim: %llu bytes released from heap %u for %llu bytes of cache pressure\n", static_cast<unsigned long long>(released), heap, static_cast<unsigned long long>(bytes));
    return released;
}

std::size_t BufferPool::MaxSlots() {
    // APS5_BUFFER_POOL_SLOTS=<n> bounds the retained allocations; 64 is the capacity the pool had
    // before least-recently-used retention, for A/B runs.
    static const std::size_t slots = [] {
        const char* value = std::getenv("APS5_BUFFER_POOL_SLOTS");
        const auto parsed = value != nullptr ? std::strtoull(value, nullptr, 10) : 0;
        return parsed != 0 ? static_cast<std::size_t>(parsed) : defaultSlots;
    }();
    return slots;
}

VkDeviceSize BufferPool::trim(std::optional<std::uint32_t> heap, bool* kept) {
    Tier retiredSmall;
    Tier retiredLarge;
    Tier retiredDevice;
    Tier retiredSmallDevice;
    Tier retiredHostImage;
    {
        std::lock_guard lock(mutex);
        for (const auto& [tier, retired] : {std::pair{&smallTier, &retiredSmall}, std::pair{&largeTier, &retiredLarge}, std::pair{&deviceTier, &retiredDevice}, std::pair{&smallDeviceTier, &retiredSmallDevice}, std::pair{&hostImageTier, &retiredHostImage}}) {
            if (!heap.has_value()) {
                tier->free.swap(retired->free);
                tier->evictions += tier->slots;
                tier->retainedBytes = 0;
                tier->slots = 0;
                continue;
            }
            try {
                retired->free.reserve(tier->free.size());
            } catch (const std::bad_alloc&) {
                tier->free.swap(retired->free);
                tier->evictions += tier->slots;
                tier->retainedBytes = 0;
                tier->slots = 0;
                if (tier == &hostImageTier) hostImageOrder.clear();
                if (tier == &deviceTier) {
                    imageEvictions += imageSlots;
                    imageBytes = 0;
                    imageSlots = 0;
                    imageOrder.clear();
                }
                continue;
            }
            const auto onHeap = [&](const Slot& slot) { return slot.allocation.memoryType >= memoryProperties.memoryTypeCount || memoryProperties.memoryTypes[slot.allocation.memoryType].heapIndex == *heap; };
            for (auto entry = tier->free.begin(); entry != tier->free.end();) {
                if (std::none_of(entry->second.begin(), entry->second.end(), onHeap)) {
                    if (kept != nullptr) *kept = true;
                    ++entry;
                    continue;
                }
                auto node = tier->free.extract(entry++);
                for (const auto& slot : node.mapped()) {
                    if (tier == &hostImageTier) hostImageOrder.erase(slot.order);
                    else if (tier == &deviceTier && slot.allocation.buffer == VK_NULL_HANDLE) {
                        imageOrder.erase(slot.order);
                        imageBytes -= slot.allocation.allocationBytes;
                        --imageSlots;
                        ++imageEvictions;
                    }
                    tier->retainedBytes -= slot.allocation.allocationBytes;
                    --tier->slots;
                    ++tier->evictions;
                }
                retired->free.insert(std::move(node));
            }
        }
        if (!heap.has_value()) {
            imageEvictions += imageSlots;
            imageBytes = 0;
            imageSlots = 0;
            imageOrder.clear();
            hostImageOrder.clear();
        }
    }
    VkDeviceSize bytes = 0;
    for (const auto* tier : {&retiredSmall, &retiredLarge, &retiredDevice, &retiredSmallDevice, &retiredHostImage}) {
        for (const auto& [key, slots] : tier->free) {
            for (const auto& slot : slots) bytes += destroy(slot.allocation, true);
        }
    }
    while (const auto released = releaseEmptySlabBlock(heap, kept)) bytes += released;
    return bytes + trimImageBlocks(heap, kept);
}

VkDeviceSize BufferPool::releaseEmptySlabBlock(std::optional<std::uint32_t> heap, bool* kept) {
    const auto typeOnHeap = [&](std::uint32_t type) { return !heap.has_value() || type >= memoryProperties.memoryTypeCount || memoryProperties.memoryTypes[type].heapIndex == *heap; };
    std::unique_ptr<SlabBlock> released;
    {
        std::lock_guard lock(slabMutex);
        const auto empty = [](const auto& entry) { return entry.second->used == 0; };
        const auto onHeap = [&](const auto& entry) { return typeOnHeap(entry.second->memoryType); };
        const auto found = std::find_if(slabBlocks.begin(), slabBlocks.end(), [&](const auto& entry) { return empty(entry) && onHeap(entry); });
        if (found == slabBlocks.end()) {
            if (kept != nullptr && std::any_of(slabBlocks.begin(), slabBlocks.end(), [&](const auto& entry) { return empty(entry) && !onHeap(entry); })) *kept = true;
            return 0;
        }
        auto& slab = slabs.at(found->second->slab);
        slab.available.erase(std::find(slab.available.begin(), slab.available.end(), found->second.get()));
        --slab.blocks;
        --slab.emptyBlocks;
        released = std::move(found->second);
        slabBlocks.erase(found);
    }
    freeBlock(*released);
    return SlabBlockBytes(released->slotBytes);
}

void BufferPool::Put(const BufferAllocation& allocation) noexcept {
    // Evicted allocations are destroyed after the mutex is released (see evictOldest). The vector
    // may throw on growth; a Put that cannot retain simply destroys, as noexcept requires.
    std::vector<BufferAllocation> evicted;
    try {
        std::lock_guard lock(mutex);
        auto& tier = tierFor(allocation.bytes, allocation.properties);
        const auto now = std::chrono::steady_clock::now();
        if (allocation.allocationBytes > tier.budget) {
            evicted.push_back(allocation);
        } else {
            while (tier.slots != 0 && (tier.retainedBytes + allocation.allocationBytes > tier.budget || tier.slots >= maxSlots)) {
                if (tier.slots < maxSlots && holdOverBudget(tier, allocation.allocationBytes, allocation.memoryType, now)) break;
                evictOldest(tier, evicted);
            }
            tier.free[{allocation.bytes, allocation.usage, allocation.properties, 0, allocation.hostPlaced}].push_back({allocation, ++clock, {}, now});
            ++tier.slots;
            tier.retainedBytes += allocation.allocationBytes;
            if (allocation.slab) MemoryAccounting::RetainPart(device, allocation.memory, allocation.allocationBytes, true);
            else MemoryAccounting::Retain(device, allocation.memory, allocation.allocationBytes);
        }
    } catch (...) {
        destroy(allocation);
    }
    for (const auto& gone : evicted) destroy(gone, true);
}

ImageAllocation::~ImageAllocation() {
    Reset();
}

ImageAllocation::ImageAllocation(ImageAllocation&& other) noexcept {
    *this = std::move(other);
}

ImageAllocation& ImageAllocation::operator=(ImageAllocation&& other) noexcept {
    if (this == &other) return *this;
    Reset();
    owner = std::move(other.owner);
    memory = std::exchange(other.memory, VK_NULL_HANDLE);
    offset = std::exchange(other.offset, 0);
    bytes = std::exchange(other.bytes, 0);
    memoryType = std::exchange(other.memoryType, 0);
    slab = std::exchange(other.slab, false);
    dedicated = std::exchange(other.dedicated, false);
    return *this;
}

VkDeviceSize ImageAllocation::Footprint() const noexcept {
    return slab ? (bytes + BufferPool::imageUnitBytes - 1u) / BufferPool::imageUnitBytes * BufferPool::imageUnitBytes : bytes;
}

void ImageAllocation::Reset() noexcept {
    auto pool = std::move(owner);
    if (memory != VK_NULL_HANDLE) pool->releaseImageAllocation(*this);
    memory = VK_NULL_HANDLE;
    offset = 0;
    bytes = 0;
    memoryType = 0;
    slab = false;
    dedicated = false;
}

std::optional<std::uint32_t> BufferPool::imageRange(const ImageBlock& block, std::uint32_t units, std::uint32_t alignment) {
    if (block.freeUnits < units) return std::nullopt;
    const auto search = [&](std::uint32_t first, std::uint32_t stop) -> std::optional<std::uint32_t> {
        auto start = (first + alignment - 1u) & ~(alignment - 1u);
        while (start < stop && start <= imageBlockUnits - units) {
            const auto end = start + units;
            auto position = start;
            while (position < end) {
                const auto word = position / 64u;
                const auto bit = position % 64u;
                const auto count = std::min(64u - bit, end - position);
                const auto mask = (~std::uint64_t{0} >> (64u - count)) << bit;
                const auto occupied = block.occupied[word] & mask;
                if (occupied != 0) {
                    const auto after = word * 64u + 64u - static_cast<std::uint32_t>(std::countl_zero(occupied));
                    start = (after + alignment - 1u) & ~(alignment - 1u);
                    break;
                }
                position += count;
            }
            if (position == end) return start;
        }
        return std::nullopt;
    };
    if (const auto found = search(block.hint, imageBlockUnits)) return found;
    return search(0, block.hint);
}

void BufferPool::markImageRange(ImageBlock& block, std::uint32_t first, std::uint32_t units, bool occupied) noexcept {
    const auto end = first + units;
    for (auto position = first; position < end;) {
        const auto word = position / 64u;
        const auto bit = position % 64u;
        const auto count = std::min(64u - bit, end - position);
        const auto mask = (~std::uint64_t{0} >> (64u - count)) << bit;
        if (occupied) block.occupied[word] |= mask;
        else block.occupied[word] &= ~mask;
        position += count;
    }
}

void BufferPool::linkImageBlock(ImageBlock& block) noexcept {
    auto& first = imageAvailable[block.memoryType];
    block.previous = nullptr;
    block.next = first;
    if (first != nullptr) first->previous = &block;
    first = &block;
}

void BufferPool::unlinkImageBlock(ImageBlock& block) noexcept {
    if (block.previous != nullptr) block.previous->next = block.next;
    else imageAvailable[block.memoryType] = block.next;
    if (block.next != nullptr) block.next->previous = block.previous;
    block.previous = nullptr;
    block.next = nullptr;
}

ImageAllocation BufferPool::takeImageRange(const std::shared_ptr<BufferPool>& pool, std::uint32_t memoryType, VkDeviceSize bytes, VkDeviceSize alignment) {
    const auto units = static_cast<std::uint32_t>((bytes + imageUnitBytes - 1u) / imageUnitBytes);
    const auto aligned = static_cast<std::uint32_t>(std::max(alignment, imageUnitBytes) / imageUnitBytes);
    std::lock_guard lock(imageMutex);
    for (auto* block = imageAvailable[memoryType]; block != nullptr; block = block->next) {
        const auto first = imageRange(*block, units, aligned);
        if (!first) continue;
        if (block->retained) {
            block->retained = false;
            retainedImageSlabBytes.fetch_sub(imageBlockBytes, std::memory_order_relaxed);
        }
        markImageRange(*block, *first, units, true);
        block->freeUnits -= units;
        ++block->allocations;
        block->drained = false;
        block->hint = *first + units;
        MemoryAccounting::RetainPart(device, block->memory, static_cast<VkDeviceSize>(units) * imageUnitBytes, false);
        if (block->freeUnits == 0) unlinkImageBlock(*block);
        ImageAllocation allocation;
        allocation.owner = pool;
        allocation.memory = block->memory;
        allocation.offset = static_cast<VkDeviceSize>(*first) * imageUnitBytes;
        allocation.bytes = bytes;
        allocation.memoryType = memoryType;
        allocation.slab = true;
        return allocation;
    }
    return {};
}

ImageAllocation BufferPool::AllocateImage(const Context& context, VkImage image, const VkImageCreateInfo& imageInfo, const char* operation, bool newImage, bool budgeted) {
    Require(image != VK_NULL_HANDLE, "an image allocation requires an image");
    collectImageQuarantine();
    constexpr auto unsupported = VK_IMAGE_CREATE_SPARSE_BINDING_BIT | VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT | VK_IMAGE_CREATE_SPARSE_ALIASED_BIT | VK_IMAGE_CREATE_DISJOINT_BIT | VK_IMAGE_CREATE_PROTECTED_BIT;
    Require((imageInfo.flags & unsupported) == 0, "sparse, disjoint and protected images require separate image memory binding");
    for (auto* next = static_cast<const VkBaseInStructure*>(imageInfo.pNext); next != nullptr; next = next->pNext) {
        Require(next->sType != VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO && next->sType != VK_STRUCTURE_TYPE_IMAGE_SWAPCHAIN_CREATE_INFO_KHR, "external and swapchain images require separate image memory binding");
    }
    VkMemoryDedicatedRequirements dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS};
    VkMemoryRequirements2 requirements{VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2, &dedicated};
    VkImageMemoryRequirementsInfo2 imageRequirements{VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2};
    imageRequirements.image = image;
    context.Function<PFN_vkGetImageMemoryRequirements2>("vkGetImageMemoryRequirements2")(device, &imageRequirements, &requirements);
    const auto& needed = requirements.memoryRequirements;
    Require(needed.size != 0 && std::has_single_bit(needed.alignment), "invalid image memory requirements");
    auto pool = GetBufferPool(context);
    Require(pool.get() == this, "an image allocation must use its context's buffer pool");
    const bool separate = dedicated.requiresDedicatedAllocation != VK_FALSE || dedicated.prefersDedicatedAllocation != VK_FALSE;
    static const bool disabled = [] {
        const char* requested = ProfileOr("APS5_IMAGE_SLABS", std::getenv("APS5_IMAGE_SLABS"));
        return requested == nullptr || *requested == '\0' || std::strcmp(requested, "0") == 0 || std::getenv("APS5_NO_IMAGE_SLABS") != nullptr;
    }();
    const bool eligible = !disabled && !separate && imageInfo.tiling == VK_IMAGE_TILING_OPTIMAL && imageInfo.pNext == nullptr && needed.size <= (VkDeviceSize{1} << 20u) && needed.alignment < imageBlockBytes;
    const auto preferredType = context.MemoryType(needed.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (eligible) {
        if (auto existing = takeImageRange(pool, preferredType, needed.size, needed.alignment)) return existing;
        for (std::uint32_t type = 0; type < memoryProperties.memoryTypeCount; ++type) {
            if (type == preferredType || (needed.memoryTypeBits & (1u << type)) == 0 || (memoryProperties.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) == 0) continue;
            if (auto existing = takeImageRange(pool, type, needed.size, needed.alignment)) return existing;
        }
    }
    const auto memoryType = budgeted ? context.DeviceMemoryType(needed.memoryTypeBits, needed.size, operation) : preferredType;
    const auto standalone = [&] {
        ImageAllocation result;
        result.owner = pool;
        result.bytes = needed.size;
        result.memoryType = memoryType;
        result.dedicated = separate;
        VkMemoryDedicatedAllocateInfo imageAllocation{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
        imageAllocation.image = image;
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.pNext = separate ? &imageAllocation : nullptr;
        allocation.allocationSize = needed.size;
        allocation.memoryTypeIndex = memoryType;
        const auto fallback = context.RefusedDeviceMemoryFallback(needed.memoryTypeBits, memoryType);
        result.memory = separate ? AllocateMemory(allocation, operation, fallback, &result.memoryType, newImage, needed.memoryTypeBits) : TakeImageMemory(allocation, operation, fallback, &result.memoryType, newImage, needed.memoryTypeBits);
        return result;
    };
    if (!eligible) return standalone();
    if (auto existing = takeImageRange(pool, memoryType, needed.size, needed.alignment)) return existing;
    if (context.memoryProperties2 != nullptr && context.physical != VK_NULL_HANDLE) {
        const auto reported = context.ReportedBudget();
        const auto heap = memoryProperties.memoryTypes[memoryType].heapIndex;
        const auto budget = reported.heapBudget[heap];
        const auto usage = reported.heapUsage[heap];
        if (budget != 0 && (usage >= budget || imageBlockBytes > budget - usage)) return standalone();
    }
    const auto dispose = [this](ImageBlock* block) noexcept {
        if (block->memory != VK_NULL_HANDLE) MemoryAccounting::Free(freeMemory, device, block->memory);
        delete block;
    };
    std::unique_ptr<ImageBlock, decltype(dispose)> block(new ImageBlock, dispose);
    block->memoryType = memoryType;
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.allocationSize = imageBlockBytes;
    allocation.memoryTypeIndex = memoryType;
    ImageAllocation reused;
    const auto reuse = [&](std::uint32_t type) {
        reused = takeImageRange(pool, type, needed.size, needed.alignment);
        return static_cast<bool>(reused);
    };
    try {
        block->memory = allocateMemoryWithReuse(allocation, operation, std::nullopt, &block->memoryType, newImage, reuse, needed.memoryTypeBits);
    } catch (const MemoryAllocationError& error) {
        if (error.result != VK_ERROR_OUT_OF_DEVICE_MEMORY && error.result != VK_ERROR_OUT_OF_HOST_MEMORY && error.result != VK_ERROR_TOO_MANY_OBJECTS) throw;
        return standalone();
    }
    if (reused) return reused;
    if (auto existing = takeImageRange(pool, block->memoryType, needed.size, needed.alignment)) return existing;
    const auto units = static_cast<std::uint32_t>((needed.size + imageUnitBytes - 1u) / imageUnitBytes);
    markImageRange(*block, 0, units, true);
    block->freeUnits -= units;
    block->allocations = 1;
    block->hint = units;
    MemoryAccounting::Retain(device, block->memory, imageBlockBytes - static_cast<VkDeviceSize>(units) * imageUnitBytes);
    ImageAllocation result;
    {
        std::lock_guard lock(imageMutex);
        auto* created = block.get();
        const auto entry = imageBlocks.try_emplace(created->memory).first;
        entry->second.reset(block.release());
        linkImageBlock(*created);
        result.owner = pool;
        result.memory = created->memory;
        result.memoryType = created->memoryType;
        result.bytes = needed.size;
        result.slab = true;
    }
    return result;
}

void BufferPool::releaseImageAllocation(const ImageAllocation& allocation) noexcept {
    if (!allocation.slab) {
        if (allocation.dedicated) {
            MemoryAccounting::Free(freeMemory, device, allocation.memory);
            imageMemoryReleasedBytes += allocation.bytes;
        }
        else PutImageMemory(allocation.memory, allocation.bytes, allocation.memoryType);
        return;
    }
    QuarantinedRange range{allocation.memory, static_cast<std::uint32_t>(allocation.offset / imageUnitBytes), static_cast<std::uint32_t>((allocation.bytes + imageUnitBytes - 1u) / imageUnitBytes), 0};
    ImageBlock* freed = nullptr;
    {
        std::lock_guard budgetLock(mutex);
        std::lock_guard lock(imageMutex);
        bool quarantined = false;
        if (attachedRecorder.load(std::memory_order_acquire) != 0) {
            collectImageQuarantine(finishedSerial.load(std::memory_order_acquire), freed);
            range.serial = submittedSerial.load(std::memory_order_acquire) + 1u;
            try {
                imageQuarantine.push_back(range);
                quarantined = true;
            } catch (...) {
            }
        }
        if (quarantined) {
            quarantinedImageBytes += static_cast<VkDeviceSize>(range.units) * imageUnitBytes;
            if (const auto found = imageBlocks.find(range.memory); found != imageBlocks.end()) {
                ++found->second->held;
                noteDrained(*found->second);
            }
            while (quarantinedImageBytes > ImageQuarantineBytes) {
                const auto oldest = imageQuarantine.front();
                imageQuarantine.pop_front();
                quarantinedImageBytes -= static_cast<VkDeviceSize>(oldest.units) * imageUnitBytes;
                if (auto* block = releaseImageRange(oldest, true)) {
                    block->next = freed;
                    freed = block;
                }
                if (imageQuarantineOverflows.fetch_add(1, std::memory_order_relaxed) == 0) std::fprintf(stderr, "[bufferpool] released image slab ranges are held until the GPU work submitted before their release completed; %llu MiB are held, so the oldest are reused before that\n", static_cast<unsigned long long>(ImageQuarantineBytes >> 20u));
            }
        } else if (auto* block = releaseImageRange(range, false)) {
            block->next = freed;
            freed = block;
        }
        quarantinedImageRanges.store(imageQuarantine.size(), std::memory_order_relaxed);
    }
    freeImageBlocks(freed);
}

BufferPool::ImageBlock* BufferPool::releaseImageRange(const QuarantinedRange& range, bool held) noexcept {
    const auto found = imageBlocks.find(range.memory);
    if (found == imageBlocks.end()) std::terminate();
    auto& block = *found->second;
    if (held) --block.held;
    if (block.freeUnits == 0) linkImageBlock(block);
    markImageRange(block, range.first, range.units, false);
    block.freeUnits += range.units;
    block.hint = std::min(block.hint, range.first);
    MemoryAccounting::RetainPart(device, block.memory, static_cast<VkDeviceSize>(range.units) * imageUnitBytes, true);
    --block.allocations;
    noteDrained(block);
    if (block.allocations != 0) return nullptr;
    if (retainedImageSlabBytes.load(std::memory_order_relaxed) == 0 && imageBudget >= imageBlockBytes && imageBytes <= imageBudget - imageBlockBytes && !heapOverBudget(block.memoryType)) {
        block.retained = true;
        retainedImageSlabBytes.store(imageBlockBytes, std::memory_order_relaxed);
        return nullptr;
    }
    unlinkImageBlock(block);
    auto* released = found->second.release();
    imageBlocks.erase(found);
    return released;
}

void BufferPool::noteDrained(ImageBlock& block) noexcept {
    if (block.drained || block.held != block.allocations) return;
    block.drained = true;
    imageMemoryReleasedBytes += imageBlockBytes;
}

void BufferPool::collectImageQuarantine(std::uint64_t finished, ImageBlock*& freed) noexcept {
    while (!imageQuarantine.empty() && imageQuarantine.front().serial <= finished) {
        const auto range = imageQuarantine.front();
        imageQuarantine.pop_front();
        quarantinedImageBytes -= static_cast<VkDeviceSize>(range.units) * imageUnitBytes;
        if (auto* block = releaseImageRange(range, true)) {
            block->next = freed;
            freed = block;
        }
    }
    quarantinedImageRanges.store(imageQuarantine.size(), std::memory_order_relaxed);
}

VkDeviceSize BufferPool::collectImageQuarantine() noexcept {
    if (quarantinedImageRanges.load(std::memory_order_relaxed) == 0) return 0;
    ImageBlock* freed = nullptr;
    {
        std::lock_guard budgetLock(mutex);
        std::lock_guard lock(imageMutex);
        const auto finished = attachedRecorder.load(std::memory_order_acquire) != 0 ? finishedSerial.load(std::memory_order_acquire) : std::numeric_limits<std::uint64_t>::max();
        collectImageQuarantine(finished, freed);
    }
    return freeImageBlocks(freed);
}

bool BufferPool::releaseHeldImageRanges() noexcept {
    if (quarantinedImageRanges.load(std::memory_order_relaxed) == 0) return false;
    ImageBlock* freed = nullptr;
    bool released = false;
    {
        std::lock_guard budgetLock(mutex);
        std::lock_guard lock(imageMutex);
        released = !imageQuarantine.empty();
        collectImageQuarantine(std::numeric_limits<std::uint64_t>::max(), freed);
    }
    if (released && imageQuarantineReleases.fetch_add(1, std::memory_order_relaxed) == 0) std::fprintf(stderr, "[bufferpool] device memory is exhausted, so released image slab ranges held until the GPU work submitted before their release completed are reused before that\n");
    freeImageBlocks(freed);
    return released;
}

VkDeviceSize BufferPool::freeImageBlocks(ImageBlock* freed) noexcept {
    VkDeviceSize bytes = 0;
    while (freed != nullptr) {
        std::unique_ptr<ImageBlock> block(freed);
        freed = block->next;
        MemoryAccounting::Free(freeMemory, device, block->memory);
        bytes += imageBlockBytes;
    }
    return bytes;
}

void BufferPool::AttachRecorder(std::uint64_t recorder) noexcept {
    std::lock_guard budgetLock(mutex);
    std::lock_guard lock(imageMutex);
    if (attachedRecorder.load(std::memory_order_relaxed) != 0) return;
    submittedSerial.store(0, std::memory_order_relaxed);
    finishedSerial.store(0, std::memory_order_relaxed);
    attachedRecorder.store(recorder, std::memory_order_release);
}

void BufferPool::DetachRecorder(std::uint64_t recorder) noexcept {
    ImageBlock* freed = nullptr;
    {
        std::lock_guard budgetLock(mutex);
        std::lock_guard lock(imageMutex);
        if (attachedRecorder.load(std::memory_order_relaxed) != recorder) return;
        attachedRecorder.store(0, std::memory_order_release);
        collectImageQuarantine(std::numeric_limits<std::uint64_t>::max(), freed);
    }
    freeImageBlocks(freed);
}

void BufferPool::NoteSubmitted(std::uint64_t recorder, std::uint64_t serial) noexcept {
    if (attachedRecorder.load(std::memory_order_acquire) != recorder) return;
    auto current = submittedSerial.load(std::memory_order_relaxed);
    while (current < serial && !submittedSerial.compare_exchange_weak(current, serial, std::memory_order_acq_rel)) {
    }
}

void BufferPool::NoteFinished(std::uint64_t recorder, std::uint64_t serial) noexcept {
    if (attachedRecorder.load(std::memory_order_acquire) != recorder) return;
    auto current = finishedSerial.load(std::memory_order_relaxed);
    while (current < serial && !finishedSerial.compare_exchange_weak(current, serial, std::memory_order_acq_rel)) {
    }
}

std::size_t BufferPool::QuarantinedImageRanges() {
    std::lock_guard lock(imageMutex);
    return imageQuarantine.size();
}

std::uint64_t BufferPool::ImageQuarantineOverflows() noexcept {
    return imageQuarantineOverflows.load(std::memory_order_relaxed);
}

VkDeviceSize BufferPool::trimImageBlocks(std::optional<std::uint32_t> heap, bool* kept) {
    VkDeviceSize bytes = collectImageQuarantine();
    const auto onHeap = [&](const auto& entry) { return !heap.has_value() || entry.second->memoryType >= memoryProperties.memoryTypeCount || memoryProperties.memoryTypes[entry.second->memoryType].heapIndex == *heap; };
    for (;;) {
        std::unique_ptr<ImageBlock> released;
        {
            std::lock_guard lock(imageMutex);
            const auto found = std::find_if(imageBlocks.begin(), imageBlocks.end(), [&](const auto& entry) { return entry.second->allocations == 0 && onHeap(entry); });
            if (found == imageBlocks.end()) {
                if (kept != nullptr && std::any_of(imageBlocks.begin(), imageBlocks.end(), [&](const auto& entry) { return entry.second->allocations == 0 && !onHeap(entry); })) *kept = true;
                break;
            }
            auto& block = *found->second;
            unlinkImageBlock(block);
            if (block.retained) retainedImageSlabBytes.fetch_sub(imageBlockBytes, std::memory_order_relaxed);
            released = std::move(found->second);
            imageBlocks.erase(found);
        }
        MemoryAccounting::Free(freeMemory, device, released->memory);
        bytes += imageBlockBytes;
    }
    return bytes;
}

std::size_t BufferPool::ImageSlabBlocks() {
    std::lock_guard lock(imageMutex);
    return imageBlocks.size();
}

ImageAllocation AllocateImageMemory(const Context& context, VkImage image, const VkImageCreateInfo& imageInfo, const char* operation, bool newImage, bool budgeted) {
    return GetBufferPool(context)->AllocateImage(context, image, imageInfo, operation, newImage, budgeted);
}

std::uint64_t ImageMemoryReleasedBytes() noexcept {
    return imageMemoryReleasedBytes;
}

bool AllocationSlotWanted() noexcept {
    return allocationSlotWanted;
}

std::shared_ptr<BufferPool> GetBufferPool(const Context& context) {
    if (!context.bufferPool) context.bufferPool = std::make_shared<BufferPool>(context);
    return context.bufferPool;
}

VkDeviceMemory AllocateImageMemory(const Context& context, const VkMemoryAllocateInfo& allocation, std::uint32_t mask, const char* operation, std::uint32_t* allocatedType, bool newImage) {
    return GetBufferPool(context)->TakeImageMemory(allocation, operation, context.RefusedDeviceMemoryFallback(mask, allocation.memoryTypeIndex), allocatedType, newImage, mask);
}

void ReleaseImageMemory(const Context& context, VkDeviceMemory memory, VkDeviceSize bytes, std::uint32_t memoryType) noexcept {
    if (memory == VK_NULL_HANDLE) return;
    if (context.bufferPool) {
        context.bufferPool->PutImageMemory(memory, bytes, memoryType);
        return;
    }
    MemoryAccounting::Free(context, memory);
    imageMemoryReleasedBytes += bytes;
}

}
