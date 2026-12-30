#include "prx/libSceAgcDriver/Graphics/include/BufferPool.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MemoryAccounting.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "AllocationFailure.hpp"
#include "SlabReturn.hpp"
#include <array>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <cstdio>
#include <deque>
#include <initializer_list>
#include <map>
#include <limits>
#include <list>
#include <memory>
#include <mutex>
#include <new>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <string_view>
#include <thread>
#include <vector>

namespace AgcDriver::Graphics {

struct BufferPoolTestAccess {
    static void AgeHeapReport(BufferPool& pool) {
        std::lock_guard lock(pool.mutex);
        if (pool.heapRead != std::chrono::steady_clock::time_point{}) pool.heapRead -= std::chrono::milliseconds(150);
    }

    static void AgeDeviceBuffers(BufferPool& pool) {
        std::lock_guard lock(pool.mutex);
        for (auto& [key, slots] : pool.deviceTier.free) {
            for (auto& slot : slots) slot.released -= std::chrono::milliseconds(300);
        }
    }
};

}

using namespace AgcDriver::Graphics;
using AgcDriver::Tests::SetAllocationFailureCountdown;

namespace {

thread_local int failAfterMap = -1;

int failures = 0;

void Expect(bool condition, const std::string& what) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    ++failures;
}

constexpr std::size_t MiB = std::size_t{1} << 20u;
constexpr VkMemoryPropertyFlags HostVisible = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

struct MockDevice {
    std::uint64_t next = 1;
    std::map<VkBuffer, VkDeviceSize> sizes;
    std::map<VkBuffer, VkBufferUsageFlags> usages;
    std::map<VkDeviceMemory, std::vector<std::byte>> hostMemory;
    std::uint64_t allocations = 0;
    std::uint64_t frees = 0;
    std::uint64_t destroyedBuffers = 0;
    VkDeviceSize liveBytes = 0;
    std::map<VkDeviceMemory, VkDeviceSize> memoryBytes;
    std::map<VkDeviceMemory, std::uint32_t> memoryTypes;
    std::map<VkBuffer, std::pair<VkDeviceMemory, VkDeviceSize>> bound;
    std::set<VkBuffer> liveBuffers;
    std::map<VkImage, VkDeviceSize> imageBytes;
    std::deque<VkResult> results;
    VkDeviceSize limit = 0;
    VkResult pressureResult = VK_ERROR_OUT_OF_DEVICE_MEMORY;
    std::uint64_t attempts = 0;
    bool traceAttempts = false;
    std::vector<std::uint32_t> attemptedTypes;
    VkResult mapResult = VK_SUCCESS;
    VkResult bindResult = VK_SUCCESS;
    unsigned binds = 0;
    unsigned maps = 0;
    unsigned unmaps = 0;
    std::uint32_t typeBits = 3;
    std::uint64_t lookups = 0;
    bool anyName = false;
    std::function<void()> freeing;
};

MockDevice mock;

VKAPI_ATTR VkResult VKAPI_CALL mockCreateBuffer(VkDevice, const VkBufferCreateInfo* info, const VkAllocationCallbacks*, VkBuffer* buffer) {
    *buffer = reinterpret_cast<VkBuffer>(static_cast<std::uintptr_t>(mock.next++));
    mock.sizes[*buffer] = info->size;
    mock.usages[*buffer] = info->usage;
    mock.liveBuffers.insert(*buffer);
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockGetBufferMemoryRequirements(VkDevice, VkBuffer buffer, VkMemoryRequirements* requirements) {
    *requirements = {mock.sizes.at(buffer), 256, mock.typeBits};
}

VKAPI_ATTR VkResult VKAPI_CALL mockAllocateMemory(VkDevice, const VkMemoryAllocateInfo* info, const VkAllocationCallbacks*, VkDeviceMemory* memory) {
    ++mock.attempts;
    if (mock.traceAttempts) mock.attemptedTypes.push_back(info->memoryTypeIndex);
    auto result = VK_SUCCESS;
    if (!mock.results.empty()) {
        result = mock.results.front();
        mock.results.pop_front();
    }
    if (result == VK_SUCCESS && mock.limit != 0 && mock.liveBytes + info->allocationSize > mock.limit) result = mock.pressureResult;
    if (result != VK_SUCCESS) {
        *memory = reinterpret_cast<VkDeviceMemory>(std::uintptr_t{0xdeadbeef});
        return result;
    }
    *memory = reinterpret_cast<VkDeviceMemory>(static_cast<std::uintptr_t>(mock.next++));
    if (info->memoryTypeIndex == 1 || info->memoryTypeIndex == 2) mock.hostMemory[*memory].resize(info->allocationSize);
    mock.memoryBytes[*memory] = info->allocationSize;
    mock.memoryTypes[*memory] = info->memoryTypeIndex;
    mock.liveBytes += info->allocationSize;
    ++mock.allocations;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockBindBufferMemory(VkDevice, VkBuffer buffer, VkDeviceMemory memory, VkDeviceSize offset) {
    ++mock.binds;
    if (mock.bindResult != VK_SUCCESS) return mock.bindResult;
    if (offset + mock.sizes.at(buffer) > mock.memoryBytes.at(memory)) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    mock.bound[buffer] = {memory, offset};
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockMapMemory(VkDevice, VkDeviceMemory memory, VkDeviceSize, VkDeviceSize, VkMemoryMapFlags, void** data) {
    if (mock.mapResult != VK_SUCCESS) return mock.mapResult;
    *data = mock.hostMemory.at(memory).data();
    ++mock.maps;
    SetAllocationFailureCountdown(failAfterMap);
    failAfterMap = -1;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockUnmapMemory(VkDevice, VkDeviceMemory) { ++mock.unmaps; }

VKAPI_ATTR void VKAPI_CALL mockDestroyBuffer(VkDevice, VkBuffer buffer, const VkAllocationCallbacks*) {
    if (mock.liveBuffers.erase(buffer) != 1) Expect(false, "an unknown buffer was destroyed");
    ++mock.destroyedBuffers;
}

VKAPI_ATTR void VKAPI_CALL mockFreeMemory(VkDevice, VkDeviceMemory memory, const VkAllocationCallbacks*) {
    if (!mock.memoryBytes.contains(memory)) {
        Expect(false, "an undefined failed allocation output was freed");
        return;
    }
    mock.liveBytes -= mock.memoryBytes.at(memory);
    mock.memoryBytes.erase(memory);
    mock.hostMemory.erase(memory);
    ++mock.frees;
    if (const auto hook = std::exchange(mock.freeing, nullptr)) hook();
}

VKAPI_ATTR VkDeviceAddress VKAPI_CALL mockGetBufferDeviceAddress(VkDevice, const VkBufferDeviceAddressInfo* info) {
    return 0x100000000000ULL + reinterpret_cast<std::uintptr_t>(info->buffer) * 0x10000;
}

VKAPI_ATTR VkResult VKAPI_CALL mockCreateImage(VkDevice, const VkImageCreateInfo* info, const VkAllocationCallbacks*, VkImage* image) {
    *image = reinterpret_cast<VkImage>(static_cast<std::uintptr_t>(mock.next++));
    mock.imageBytes[*image] = VkDeviceSize{info->extent.width} * info->extent.height * 4;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockGetImageMemoryRequirements(VkDevice, VkImage image, VkMemoryRequirements* requirements) {
    *requirements = {mock.imageBytes.at(image), 4096, 1};
}

VKAPI_ATTR VkResult VKAPI_CALL mockBindImageMemory(VkDevice, VkImage image, VkDeviceMemory memory, VkDeviceSize offset) {
    return offset + mock.imageBytes.at(image) <= mock.memoryBytes.at(memory) ? VK_SUCCESS : VK_ERROR_OUT_OF_DEVICE_MEMORY;
}

VKAPI_ATTR VkResult VKAPI_CALL mockCreateImageView(VkDevice, const VkImageViewCreateInfo*, const VkAllocationCallbacks*, VkImageView* view) {
    *view = reinterpret_cast<VkImageView>(static_cast<std::uintptr_t>(mock.next++));
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockDestroyImageView(VkDevice, VkImageView, const VkAllocationCallbacks*) {}

VKAPI_ATTR void VKAPI_CALL mockDestroyImage(VkDevice, VkImage image, const VkAllocationCallbacks*) {
    Expect(mock.imageBytes.erase(image) == 1, "an unknown image was destroyed");
}

VKAPI_ATTR void VKAPI_CALL mockFormatProperties(VkPhysicalDevice, VkFormat, VkFormatProperties* properties) {
    *properties = {};
    properties->optimalTilingFeatures = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
}

VKAPI_ATTR VkResult VKAPI_CALL mockImageFormatProperties(VkPhysicalDevice, VkFormat, VkImageType, VkImageTiling, VkImageUsageFlags, VkImageCreateFlags, VkImageFormatProperties* properties) {
    *properties = {{16384, 16384, 1}, 1, 1, VK_SAMPLE_COUNT_1_BIT, VkDeviceSize{1} << 32u};
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockUnnamed() {}

PFN_vkVoidFunction VKAPI_CALL mockProc(VkDevice, const char* name) {
    ++mock.lookups;
    static const std::map<std::string_view, PFN_vkVoidFunction> table{
        {"vkCreateBuffer", reinterpret_cast<PFN_vkVoidFunction>(mockCreateBuffer)},
        {"vkGetBufferMemoryRequirements", reinterpret_cast<PFN_vkVoidFunction>(mockGetBufferMemoryRequirements)},
        {"vkAllocateMemory", reinterpret_cast<PFN_vkVoidFunction>(mockAllocateMemory)},
        {"vkBindBufferMemory", reinterpret_cast<PFN_vkVoidFunction>(mockBindBufferMemory)},
        {"vkMapMemory", reinterpret_cast<PFN_vkVoidFunction>(mockMapMemory)},
        {"vkUnmapMemory", reinterpret_cast<PFN_vkVoidFunction>(mockUnmapMemory)},
        {"vkDestroyBuffer", reinterpret_cast<PFN_vkVoidFunction>(mockDestroyBuffer)},
        {"vkFreeMemory", reinterpret_cast<PFN_vkVoidFunction>(mockFreeMemory)},
        {"vkGetBufferDeviceAddressKHR", reinterpret_cast<PFN_vkVoidFunction>(mockGetBufferDeviceAddress)},
        {"vkCreateImage", reinterpret_cast<PFN_vkVoidFunction>(mockCreateImage)},
        {"vkGetImageMemoryRequirements", reinterpret_cast<PFN_vkVoidFunction>(mockGetImageMemoryRequirements)},
        {"vkBindImageMemory", reinterpret_cast<PFN_vkVoidFunction>(mockBindImageMemory)},
        {"vkCreateImageView", reinterpret_cast<PFN_vkVoidFunction>(mockCreateImageView)},
        {"vkDestroyImageView", reinterpret_cast<PFN_vkVoidFunction>(mockDestroyImageView)},
        {"vkDestroyImage", reinterpret_cast<PFN_vkVoidFunction>(mockDestroyImage)},
    };
    const auto it = table.find(name);
    if (it == table.end()) return mock.anyName ? reinterpret_cast<PFN_vkVoidFunction>(mockUnnamed) : nullptr;
    return it->second;
}

VkDeviceMemory MemoryOf(VkBuffer buffer) {
    return mock.bound.at(buffer).first;
}

VkDeviceSize ClassOf(VkBuffer buffer) {
    return mock.memoryBytes.at(MemoryOf(buffer));
}

Context mockContext() {
    Context context{};
    context.deviceProc = mockProc;
    context.memory.memoryTypeCount = 2;
    context.memory.memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    context.memory.memoryTypes[1].propertyFlags = HostVisible | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    context.limits.maxMemoryAllocationCount = 1u << 20u;
    context.bufferDeviceAddress = true;
    return context;
}

VkDeviceSize reportedBudget = 0;
VkDeviceSize reportedUsage = 0;
VkDeviceSize reportedHostBudget = 8000 * MiB;
VkDeviceSize reportedHostUsage = 2000 * MiB;
VkDeviceSize reportedSecondBudget = 0;
VkDeviceSize reportedSecondUsage = 0;

VKAPI_ATTR void VKAPI_CALL mockMemoryProperties2(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties2* properties) {
    auto* reported = static_cast<VkPhysicalDeviceMemoryBudgetPropertiesEXT*>(properties->pNext);
    reported->heapBudget[0] = reportedBudget;
    reported->heapUsage[0] = reportedUsage;
    reported->heapBudget[1] = reportedHostBudget;
    reported->heapUsage[1] = reportedHostUsage;
    reported->heapBudget[2] = reportedSecondBudget;
    reported->heapUsage[2] = reportedSecondUsage;
}

std::uint64_t diagnosticBudgetQueries = 0;

VKAPI_ATTR void VKAPI_CALL mockDiagnosticMemoryProperties2(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties2* properties) {
    ++diagnosticBudgetQueries;
    auto* reported = static_cast<VkPhysicalDeviceMemoryBudgetPropertiesEXT*>(properties->pNext);
    reported->heapUsage[0] = 1500 * MiB;
    reported->heapBudget[0] = 2000 * MiB;
    reported->heapUsage[1] = 2500 * MiB;
    reported->heapBudget[1] = 3000 * MiB;
}

Context budgetContext() {
    auto context = mockContext();
    context.physical = reinterpret_cast<VkPhysicalDevice>(std::uintptr_t{1});
    context.memoryProperties2 = mockMemoryProperties2;
    context.memory.memoryHeapCount = 2;
    context.memory.memoryHeaps[0] = {2048 * MiB, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    context.memory.memoryHeaps[1] = {16384 * MiB, 0};
    context.memory.memoryTypes[0].heapIndex = 0;
    context.memory.memoryTypes[1].heapIndex = 1;
    return context;
}

void HostPlacement() {
    mock = MockDevice{};
    auto context = budgetContext();
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    reportedBudget = 1620 * MiB;
    reportedUsage = 1600 * MiB;
    VkDeviceMemory placed = VK_NULL_HANDLE;
    {
        DeviceBuffer large(context, 176 * MiB, usage);
        placed = MemoryOf(large.Handle());
        Expect(mock.memoryTypes.at(placed) == 1, "a device buffer over the device-local budget was not placed in the host memory type");
    }
    Expect(mock.memoryBytes.contains(placed), "a device buffer placed in host memory was not kept in the pool after its release");
    {
        DeviceBuffer again(context, 176 * MiB, usage);
        Expect(MemoryOf(again.Handle()) == placed, "a device buffer over the device-local budget did not reuse the retained host-placed buffer");
    }
    reportedUsage = 200 * MiB;
    VkDeviceMemory device = VK_NULL_HANDLE;
    {
        DeviceBuffer large(context, 176 * MiB, usage);
        device = MemoryOf(large.Handle());
        Expect(mock.memoryTypes.at(device) == 0 && device != placed, "a device buffer within the device-local budget reused host memory instead of device-local memory");
    }
    Expect(mock.memoryBytes.contains(device), "a device-local buffer was not kept in the device pool after its release");
    DeviceBuffer again(context, 176 * MiB, usage);
    Expect(MemoryOf(again.Handle()) == device, "a retained device-local buffer was not reused");
}

std::uint64_t cacheReleases = 0;

VkDeviceSize ReleaseEverything(VkDeviceSize bytes, bool) {
    ++cacheReleases;
    return bytes;
}

void HostSlotBeforeCacheRelease() {
    mock = MockDevice{};
    auto context = budgetContext();
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    reportedBudget = 1620 * MiB;
    reportedUsage = 1600 * MiB;
    VkDeviceMemory placed = VK_NULL_HANDLE;
    {
        DeviceBuffer large(context, 176 * MiB, usage);
        placed = MemoryOf(large.Handle());
        Expect(mock.memoryTypes.at(placed) == 1, "a device buffer over the device-local budget was not placed in the host memory type");
    }
    context.cacheReclaim = ReleaseEverything;
    cacheReleases = 0;
    {
        DeviceBuffer again(context, 176 * MiB, usage);
        Expect(MemoryOf(again.Handle()) == placed, "a retained host-placed buffer was passed over for a texture-cache release");
        Expect(cacheReleases == 0, "taking a retained host-placed buffer asked the texture caches to release memory");
    }
    DeviceBuffer fresh(context, 64 * MiB, usage);
    Expect(mock.memoryTypes.at(MemoryOf(fresh.Handle())) == 0 && cacheReleases == 1, "a new device buffer over the device-local budget did not get device-local memory after the texture caches released room");
}

void RefusedDevicePlacement() {
    mock = MockDevice{};
    auto context = budgetContext();
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    reportedBudget = 1620 * MiB;
    reportedUsage = 200 * MiB;
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
    VkDeviceMemory placed = VK_NULL_HANDLE;
    {
        DeviceBuffer refused(context, 9 * MiB, usage);
        placed = MemoryOf(refused.Handle());
        Expect(mock.memoryTypes.at(placed) == 1, "a device buffer whose device-local allocation ran out of device memory within the reported budget was not placed in the host memory type");
    }
    {
        DeviceBuffer within(context, 4 * MiB, usage);
        Expect(MemoryOf(within.Handle()) != placed && mock.memoryTypes.at(MemoryOf(within.Handle())) == 0, "a device buffer within the device-local budget reused a host-placed buffer");
    }
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY};
    context.memory.memoryHeaps[1].flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
    const auto live = mock.liveBuffers.size();
    bool threw = false;
    try {
        DeviceBuffer refused(context, 9 * MiB, usage);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Expect(threw, "a refused device-local allocation without a host memory type did not fail");
    Expect(mock.liveBuffers.size() <= live, "a failed device buffer left its VkBuffer alive");
}

void SpillStaysInAcceptedTypes() {
    const auto setSpill = [](bool enabled) {
#ifdef _WIN32
        _putenv_s("APS5_SPILL_ALL_HOST", enabled ? "1" : "");
#else
        if (enabled) setenv("APS5_SPILL_ALL_HOST", "1", 1);
        else unsetenv("APS5_SPILL_ALL_HOST");
#endif
    };
    mock = MockDevice{};
    auto context = budgetContext();
    context.memory.memoryTypeCount = 3;
    context.memory.memoryTypes[2] = context.memory.memoryTypes[1];
    const auto pool = GetBufferPool(context);
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.allocationSize = MiB;
    allocation.memoryTypeIndex = 0;
    setSpill(true);
    mock.traceAttempts = true;
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
    std::uint32_t type = 0;
    const auto memory = pool->AllocateMemory(allocation, "vkAllocateMemory test spill", std::nullopt, &type, false, 0b101u);
    Expect(type == 2 && mock.attemptedTypes == std::vector<std::uint32_t>{0, 2}, "the spill used a memory type the resource does not accept");
    mockFreeMemory(VK_NULL_HANDLE, memory, nullptr);
    mock.attemptedTypes.clear();
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
    bool threw = false;
    try {
        static_cast<void>(pool->AllocateMemory(allocation, "vkAllocateMemory test spill", std::nullopt, nullptr, false, 0b001u));
    } catch (const std::runtime_error&) {
        threw = true;
    }
    setSpill(false);
    Expect(threw && mock.attemptedTypes == std::vector<std::uint32_t>{0}, "an allocation with no accepted host type was spilled");
}

void SpilledBufferReportsItsActualMemoryType() {
    const auto setSpill = [](bool enabled) {
#ifdef _WIN32
        _putenv_s("APS5_SPILL_ALL_HOST", enabled ? "1" : "");
#else
        if (enabled) setenv("APS5_SPILL_ALL_HOST", "1", 1);
        else unsetenv("APS5_SPILL_ALL_HOST");
#endif
    };
    mock = MockDevice{};
    auto context = budgetContext();
    context.memory.memoryTypeCount = 3;
    context.memory.memoryTypes[1].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    context.memory.memoryTypes[2] = context.memory.memoryTypes[1];
    context.memory.memoryTypes[2].propertyFlags = HostVisible | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    const auto pool = GetBufferPool(context);
    setSpill(true);
    mock.typeBits = 0b101u;
    mock.traceAttempts = true;
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
    auto headroom = Buffer::WithinDeviceLocalHeadroom(context, MiB, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    Expect(headroom != nullptr && mock.attemptedTypes == std::vector<std::uint32_t>{0, 2}, "a headroom buffer was not spilled to an accepted host memory type");
    Expect(mock.memoryTypes.at(MemoryOf(headroom->Handle())) == 2 && headroom->HostCached(), "a spilled headroom buffer kept the requested device memory type instead of its actual host type");
    headroom.reset();
    setSpill(false);
}

void SpilledSlabsShareOneBlock() {
    const auto setSpill = [](bool enabled) {
#ifdef _WIN32
        _putenv_s("APS5_SPILL_ALL_HOST", enabled ? "1" : "");
#else
        if (enabled) setenv("APS5_SPILL_ALL_HOST", "1", 1);
        else unsetenv("APS5_SPILL_ALL_HOST");
#endif
    };
    mock = MockDevice{};
    auto context = budgetContext();
    context.memory.memoryTypeCount = 3;
    context.memory.memoryTypes[1].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    context.memory.memoryTypes[2] = context.memory.memoryTypes[1];
    context.memory.memoryTypes[2].propertyFlags = HostVisible | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    const auto pool = GetBufferPool(context);
    setSpill(true);
    mock.typeBits = 0b101u;
    mock.traceAttempts = true;
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
    const auto first = pool->TakeSlot(context, 0, 64, false, 0b101u);
    Expect(mock.attemptedTypes == std::vector<std::uint32_t>{0, 2} && first.memoryType == 2 && mock.memoryTypes.at(first.memory) == 2,
           "the first spilled slab slot did not use the accepted host memory type");
    const auto attempts = mock.attempts;
    std::vector<SlabSlot> slots{first};
    for (std::size_t index = 0; index < 7; ++index) slots.push_back(pool->TakeSlot(context, 0, 64, false, 0b101u));
    Expect(pool->SlabBlocks() == 1 && mock.attempts == attempts, "spilled slab slots did not share one block");
    for (const auto& slot : slots) {
        Expect(slot.memory == first.memory && slot.memoryType == 2, "a spilled slab slot lost its shared host block or memory type");
    }
    setSpill(false);
}

void SpilledSlabHeapTrimSelectsActualType() {
    const auto setSpill = [](bool enabled) {
#ifdef _WIN32
        _putenv_s("APS5_SPILL_ALL_HOST", enabled ? "1" : "");
#else
        if (enabled) setenv("APS5_SPILL_ALL_HOST", "1", 1);
        else unsetenv("APS5_SPILL_ALL_HOST");
#endif
    };
    setSpill(true);
    reportedBudget = 0;
    reportedUsage = 0;
    const auto spilledSlab = [](Context& context, VkDeviceMemory* memory) {
        mock = MockDevice{};
        context.memory.memoryTypeCount = 3;
        context.memory.memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        context.memory.memoryTypes[1].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        context.memory.memoryTypes[2].propertyFlags = HostVisible | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        context.memory.memoryTypes[2].heapIndex = 1;
        const auto pool = GetBufferPool(context);
        mock.typeBits = 0b101u;
        mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
        std::vector<SlabSlot> slots;
        slots.push_back(pool->TakeSlot(context, 0, 64, false, 0b101u));
        for (std::size_t index = 0; index < 7; ++index) slots.push_back(pool->TakeSlot(context, 0, 64, false, 0b101u));
        Expect(pool->SlabBlocks() == 1 && slots.front().memoryType == 2 && mock.memoryTypes.at(slots.front().memory) == 2,
               "a spilled slab did not use the accepted host memory type");
        for (const auto& slot : slots) {
            Expect(slot.memory == slots.front().memory && slot.memoryType == 2, "a spilled slab slot did not share the host block");
            pool->PutSlot(slot.memory, slot.offset);
        }
        *memory = slots.front().memory;
        Expect(pool->SlabBlocks() == 1 && mock.memoryBytes.contains(*memory), "returning all spilled slab slots did not leave an empty host block");
        return pool;
    };
    {
        auto context = budgetContext();
        VkDeviceMemory spilled = VK_NULL_HANDLE;
        const auto pool = spilledSlab(context, &spilled);
        mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
        VkMemoryAllocateInfo host{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        host.allocationSize = 8 * MiB;
        host.memoryTypeIndex = 1;
        VkDeviceMemory retry = VK_NULL_HANDLE;
        try {
            retry = pool->AllocateMemory(host, "host heap trim check", std::nullopt, nullptr, false, 0b101u);
        } catch (const std::exception& error) {
            Expect(false, std::string("host heap trim did not reclaim the empty spilled slab: ") + error.what());
        }
        Expect(retry != VK_NULL_HANDLE && mock.memoryTypes.at(retry) == 1 && pool->SlabBlocks() == 0 && !mock.memoryBytes.contains(spilled),
               "trim of the host heap kept the empty spilled slab block");
        if (retry != VK_NULL_HANDLE) mockFreeMemory(VK_NULL_HANDLE, retry, nullptr);
    }
    Expect(mock.liveBytes == 0, "host heap spilled slab trim leaked memory");
    {
        auto context = budgetContext();
        VkDeviceMemory spilled = VK_NULL_HANDLE;
        const auto pool = spilledSlab(context, &spilled);
        mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
        VkMemoryAllocateInfo device{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        device.allocationSize = 8 * MiB;
        device.memoryTypeIndex = 0;
        std::uint32_t type = 0;
        VkDeviceMemory placed = VK_NULL_HANDLE;
        try {
            placed = pool->AllocateMemory(device, "device heap trim check", std::nullopt, &type, false, 0b101u);
            Expect(type == 0 && mock.memoryTypes.at(placed) == 0 && pool->SlabBlocks() == 1 && mock.memoryBytes.contains(spilled),
                   "trim of the device heap freed the empty host spilled slab block");
        } catch (const std::exception& error) {
            Expect(false, std::string("device heap trim check failed: ") + error.what());
        }
        if (placed != VK_NULL_HANDLE) mockFreeMemory(VK_NULL_HANDLE, placed, nullptr);
        mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
        VkMemoryAllocateInfo host{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        host.allocationSize = 8 * MiB;
        host.memoryTypeIndex = 1;
        VkDeviceMemory retry = VK_NULL_HANDLE;
        try {
            retry = pool->AllocateMemory(host, "host heap trim after device check", std::nullopt, nullptr, false, 0b101u);
            Expect(retry != VK_NULL_HANDLE && mock.memoryTypes.at(retry) == 1 && pool->SlabBlocks() == 0 && !mock.memoryBytes.contains(spilled),
                   "a host heap trim after the device heap trim did not reclaim the kept spilled slab block");
        } catch (const std::exception& error) {
            Expect(false, std::string("host heap trim after device check failed: ") + error.what());
        }
        if (retry != VK_NULL_HANDLE) mockFreeMemory(VK_NULL_HANDLE, retry, nullptr);
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "spilled slab heap trim leaked a resource");
    setSpill(false);
}

void SpillDestinationReclaimsEmptyHostSlab() {
    const auto setSpill = [](bool enabled) {
#ifdef _WIN32
        _putenv_s("APS5_SPILL_ALL_HOST", enabled ? "1" : "");
#else
        if (enabled) setenv("APS5_SPILL_ALL_HOST", "1", 1);
        else unsetenv("APS5_SPILL_ALL_HOST");
#endif
    };
    mock = MockDevice{};
    auto context = budgetContext();
    context.memory.memoryTypeCount = 3;
    context.memory.memoryTypes[1].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    context.memory.memoryTypes[2] = context.memory.memoryTypes[1];
    context.memory.memoryTypes[2].propertyFlags = HostVisible | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    const auto pool = GetBufferPool(context);
    setSpill(true);
    reportedBudget = 0;
    reportedUsage = 0;
    mock.typeBits = 0b101u;
    mock.traceAttempts = true;
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
    const auto first = pool->TakeSlot(context, 0, 64, false, 0b101u);
    Expect(first.memoryType == 2 && mock.memoryTypes.at(first.memory) == 2 && pool->SlabBlocks() == 1,
           "the slab did not spill to the host memory type");
    pool->PutSlot(first.memory, first.offset);
    const auto spilled = first.memory;
    Expect(pool->SlabBlocks() == 1 && mock.memoryBytes.contains(spilled), "returning the spilled slot did not leave an empty host slab");
    VkMemoryAllocateInfo device{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    device.allocationSize = 8 * MiB;
    device.memoryTypeIndex = 0;
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
    mock.limit = 8 * MiB;
    try {
        static_cast<void>(pool->AllocateMemory(device, "device allocation before spill reclaim", std::nullopt, nullptr, false, 0u));
        Expect(false, "a device allocation that the device heap refused did not fail");
    } catch (const std::exception&) {
    }
    Expect(pool->SlabBlocks() == 1 && mock.memoryBytes.contains(spilled), "the device-heap trim freed the empty host slab");
    mock.results.clear();
    const auto before = mock.attempts;
    mock.attemptedTypes.clear();
    std::uint32_t type = 0;
    VkDeviceMemory placed = VK_NULL_HANDLE;
    std::string failure;
    try {
        placed = pool->AllocateMemory(device, "spill destination reclaim check", std::nullopt, &type, false, 0b101u);
    } catch (const std::exception& error) {
        failure = error.what();
    }
    Expect(failure.empty(), "a spill destination refused for lack of room held by an empty slab on its own heap: " + failure);
    Expect(placed != VK_NULL_HANDLE && type == 2 && mock.memoryTypes.at(placed) == 2 && mock.attemptedTypes == std::vector<std::uint32_t>{0, 0, 2, 2},
           "the spilled allocation did not reclaim its destination heap and retry that heap once");
    Expect(mock.attempts == before + 4, "the refused spill destination did not make exactly one reclaim retry");
    Expect(pool->SlabBlocks() == 0 && !mock.memoryBytes.contains(spilled), "the refused spill destination kept the empty slab on its own heap");
    if (placed != VK_NULL_HANDLE) mockFreeMemory(VK_NULL_HANDLE, placed, nullptr);
    mock.limit = 0;
    Expect(mock.liveBytes == 0, "the spill destination reclaim test leaked memory");
    setSpill(false);
}

void DeviceRefusalKeepsHostSlots() {
    mock = MockDevice{};
    auto context = budgetContext();
    context.limits.nonCoherentAtomSize = 64;
    reportedBudget = 1620 * MiB;
    reportedUsage = 200 * MiB;
    VkDeviceMemory host = VK_NULL_HANDLE;
    VkDeviceMemory device = VK_NULL_HANDLE;
    std::pair<VkDeviceMemory, VkDeviceSize> slot{};
    {
        Buffer staging(context, 2 * MiB, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, HostVisible);
        host = MemoryOf(staging.Handle());
        Buffer small(context, 300, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, HostVisible);
        slot = mock.bound.at(small.Handle());
    }
    {
        DeviceBuffer idle(context, 2 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        device = MemoryOf(idle.Handle());
    }
    Expect(mock.memoryTypes.at(host) == 1 && mock.memoryTypes.at(device) == 0, "the pooled buffers were not placed in the host and device-local memory types");
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
    {
        DeviceBuffer refused(context, 8 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        Expect(mock.memoryTypes.at(MemoryOf(refused.Handle())) == 0, "a device buffer refused once was not allocated in device-local memory after the trim");
    }
    Expect(!mock.memoryBytes.contains(device), "the trim after a device-local refusal kept the pooled device-local buffer");
    const auto made = mock.allocations;
    Buffer again(context, 2 * MiB, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, HostVisible);
    Expect(MemoryOf(again.Handle()) == host && mock.allocations == made, "a host buffer released before a device-local refusal was not reused after its trim");
    Buffer smallAgain(context, 300, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, HostVisible);
    Expect(mock.bound.at(smallAgain.Handle()) == slot && mock.allocations == made, "a host slab buffer released before a device-local refusal was not reused after its trim");
}

void DeviceRefusalRetriesAfterKeepingHostSlots() {
    mock = MockDevice{};
    auto context = budgetContext();
    reportedBudget = 1620 * MiB;
    reportedUsage = 200 * MiB;
    VkDeviceMemory host = VK_NULL_HANDLE;
    {
        Buffer staging(context, 2 * MiB, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, HostVisible);
        host = MemoryOf(staging.Handle());
    }
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
    {
        DeviceBuffer retried(context, 8 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        Expect(mock.memoryTypes.at(MemoryOf(retried.Handle())) == 0, "a device buffer refused once was not retried in device-local memory after a trim that kept only the host heap's pooled memory");
    }
    const auto made = mock.allocations;
    Buffer again(context, 2 * MiB, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, HostVisible);
    Expect(MemoryOf(again.Handle()) == host && mock.allocations == made, "a host buffer kept by the trim after a device-local refusal was not reused");
}

void DeviceRefusalKeepsHostSlabBlock() {
    mock = MockDevice{};
    {
        auto context = budgetContext();
        reportedBudget = 1620 * MiB;
        reportedUsage = 200 * MiB;
        const auto pool = GetBufferPool(context);
        constexpr std::size_t slot = 512 * 1024;
        const auto taken = pool->TakeSlot(context, 1, slot, false);
        pool->PutSlot(taken.memory, taken.offset);
        Expect(pool->SlabBlocks() == 1 && mock.memoryTypes.at(taken.memory) == 1, "an emptied host slab block was not kept as a spare");
        mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
        {
            DeviceBuffer refused(context, 8 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            Expect(mock.memoryTypes.at(MemoryOf(refused.Handle())) == 0, "a device buffer refused once was not allocated in device-local memory after the trim");
        }
        Expect(pool->SlabBlocks() == 1 && mock.memoryBytes.contains(taken.memory), "the trim after a device-local refusal freed the empty host slab block");
        reportedBudget = 0;
        reportedUsage = 0;
    }
    Expect(mock.liveBytes == 0, "slab blocks the pool kept leaked when the pool was destroyed");
}

void DeviceRefusalKeepsHostImageMemory() {
    mock = MockDevice{};
    {
        auto context = budgetContext();
        reportedBudget = 1620 * MiB;
        reportedUsage = 200 * MiB;
        VkMemoryAllocateInfo host{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        host.allocationSize = 8 * MiB;
        host.memoryTypeIndex = 1;
        const auto hostMemory = AllocateImageMemory(context, host, 3, "vkAllocateMemory storage texture");
        VkMemoryAllocateInfo device = host;
        device.memoryTypeIndex = 0;
        const auto deviceMemory = AllocateImageMemory(context, device, 3, "vkAllocateMemory storage texture");
        ReleaseImageMemory(context, hostMemory, host.allocationSize, 1);
        ReleaseImageMemory(context, deviceMemory, device.allocationSize, 0);
        Expect(mock.memoryBytes.contains(hostMemory) && mock.memoryBytes.contains(deviceMemory), "released host and device-local image memory was not kept for reuse");
        mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
        {
            DeviceBuffer refused(context, 16 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            Expect(mock.memoryTypes.at(MemoryOf(refused.Handle())) == 0, "a device buffer refused once was not allocated in device-local memory after the trim");
        }
        Expect(!mock.memoryBytes.contains(deviceMemory), "the trim after a device-local refusal kept the pooled device-local image memory");
        const auto attempts = mock.attempts;
        const auto again = AllocateImageMemory(context, host, 3, "vkAllocateMemory storage texture");
        Expect(again == hostMemory && mock.attempts == attempts, "host image memory released before a device-local refusal was not reused after its trim");
        ReleaseImageMemory(context, again, host.allocationSize, 1);
        reportedBudget = 0;
        reportedUsage = 0;
    }
    Expect(mock.liveBytes == 0, "image memory the pool kept leaked when the pool was destroyed");
}
void BufferDevicePlacement() {
    mock = MockDevice{};
    {
        auto context = budgetContext();
        constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        reportedBudget = 1620 * MiB;
        reportedUsage = 200 * MiB;
        {
            Buffer dummy(context, 4 * MiB, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        }
        mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY};
        VkDeviceMemory placed = VK_NULL_HANDLE;
        {
            Buffer refused(context, 9 * MiB, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            placed = MemoryOf(refused.Handle());
            Expect(mock.memoryTypes.at(placed) == 1, "a device-local Buffer whose device allocation failed within budget did not fall back to the host memory type");
            Expect(refused.DeviceAddress() != 0, "a host-fallback addressable Buffer lost its device address");
        }
        reportedUsage = 1615 * MiB;
        const auto allocations = mock.allocations;
        {
            Buffer reused(context, 9 * MiB, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            Expect(MemoryOf(reused.Handle()) == placed && mock.allocations == allocations, "a device-local Buffer over budget did not reuse the retained host-placed Buffer");
        }
        {
            const auto shrunk = 8 * MiB + 512 * 1024;
            Buffer rebound(context, shrunk, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            Expect(MemoryOf(rebound.Handle()) == placed && mock.allocations == allocations, "a smaller device-local Buffer over budget did not reuse the retained 9 MiB host-placed Buffer");
            Expect(mock.sizes.at(rebound.Handle()) == shrunk && rebound.DeviceAddress() != 0, "a rebound host-placed Buffer kept the old size or lost its device address");
        }
        reportedUsage = 200 * MiB;
        {
            Buffer within(context, 9 * MiB, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            Expect(MemoryOf(within.Handle()) != placed && mock.memoryTypes.at(MemoryOf(within.Handle())) == 0, "a device-local Buffer within budget reused a host-placed Buffer");
            const auto shadow = Buffer::WithinDeviceLocalHeadroom(context, 9 * MiB, usage);
            Expect(shadow != nullptr && MemoryOf(shadow->Handle()) != placed && mock.memoryTypes.at(MemoryOf(shadow->Handle())) == 0, "a headroom Buffer reused a host-placed Buffer");
        }
        auto& pool = *context.bufferPool;
        const auto start = std::chrono::steady_clock::time_point{std::chrono::seconds(1)};
        Expect(pool.ReclaimIdleDevice(32 * MiB, start) == 0, "first pressure observation reclaimed a Buffer");
        Expect(pool.ReclaimIdleDevice(32 * MiB, start + std::chrono::seconds(1)) == 18 * MiB, "idle device reclaim counted a host-placed Buffer as device memory");
        Expect(mock.memoryBytes.contains(placed), "idle device reclaim freed a host-placed Buffer");
    }
    mock = MockDevice{};
    {
        auto context = budgetContext();
        constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        reportedBudget = 1620 * MiB;
        reportedUsage = 200 * MiB;
        {
            Buffer dummy(context, 4 * MiB, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        }
        mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY};
        VkDeviceMemory placed = VK_NULL_HANDLE;
        {
            Buffer refused(context, 9 * MiB, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            placed = MemoryOf(refused.Handle());
            Expect(mock.memoryTypes.at(placed) == 1, "a device-local Buffer whose device allocation failed within budget did not fall back to the host memory type");
        }
        {
            Buffer device(context, 9 * MiB, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            Expect(mock.memoryTypes.at(MemoryOf(device.Handle())) == 0, "a device-local Buffer within budget was not allocated in device-local memory");
        }
        mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
        {
            DeviceBuffer trimCheck(context, 16 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            Expect(mock.memoryTypes.at(MemoryOf(trimCheck.Handle())) == 0, "a device buffer refused once was not allocated in device-local memory after the trim");
        }
        Expect(mock.memoryBytes.contains(placed), "device-refusal trim freed a host-placed Buffer");
    }
    mock = MockDevice{};
    {
        auto context = budgetContext();
        constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        reportedBudget = 1620 * MiB;
        reportedUsage = 1600 * MiB;
        Buffer overBudget(context, 176 * MiB, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        Expect(mock.memoryTypes.at(MemoryOf(overBudget.Handle())) == 1, "a fresh device-local Buffer over budget was not placed in host memory without a Vulkan failure");
    }
    mock = MockDevice{};
    {
        auto context = budgetContext();
        constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        reportedBudget = 1620 * MiB;
        reportedUsage = 200 * MiB;
        mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
        bool headroomThrew = false;
        try {
            (void)Buffer::WithinDeviceLocalHeadroom(context, 10 * MiB, usage);
        } catch (const std::runtime_error&) {
            headroomThrew = true;
        }
        Expect(headroomThrew && mock.attempts == 1, "a headroom Buffer fell back to host memory instead of failing on device OOM");
    }
    mock = MockDevice{};
    {
        auto context = budgetContext();
        context.memory.memoryTypes[0].propertyFlags = HostVisible | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        context.memory.memoryTypes[1].propertyFlags = 0;
        reportedBudget = 1620 * MiB;
        reportedUsage = 200 * MiB;
        mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
        bool hostVisibleThrew = false;
        try {
            Buffer mapped(context, 9 * MiB, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, HostVisible | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        } catch (const std::runtime_error&) {
            hostVisibleThrew = true;
        }
        Expect(hostVisibleThrew, "a host-visible Buffer fell back to a non-host-visible memory type");
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "Buffer device placement tests leaked resources");
}

void HeadroomSpillKeepsReserve() {
    const auto setSpill = [](bool enabled) {
#ifdef _WIN32
        _putenv_s("APS5_SPILL_ALL_HOST", enabled ? "1" : "");
#else
        if (enabled) setenv("APS5_SPILL_ALL_HOST", "1", 1);
        else unsetenv("APS5_SPILL_ALL_HOST");
#endif
    };
    constexpr auto usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    const auto budget = reportedBudget;
    const auto used = reportedUsage;
    const auto spill = [&](VkDeviceSize deviceUsage) {
        mock = MockDevice{};
        mock.typeBits = 0b111u;
        auto context = budgetContext();
        context.memory.memoryTypeCount = 3;
        context.memory.memoryTypes[1].propertyFlags = HostVisible;
        context.memory.memoryTypes[2] = {HostVisible | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0};
        reportedBudget = 2048 * MiB;
        reportedUsage = deviceUsage;
        mock.traceAttempts = true;
        mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
        setSpill(true);
        try {
            static_cast<void>(Buffer::WithinDeviceLocalHeadroom(context, 40 * MiB, usage, HostVisible));
        } catch (const std::exception&) {
        }
        setSpill(false);
        Expect(!mock.attemptedTypes.empty() && mock.attemptedTypes.front() == 1, "a host-visible buffer checked for headroom was not first tried in the host heap");
        return std::find(mock.attemptedTypes.begin(), mock.attemptedTypes.end(), 2u) != mock.attemptedTypes.end();
    };
    Expect(!spill(1900 * MiB), "a host-visible buffer checked for headroom spilled into a device-local heap within the last eighth of that heap's budget");
    Expect(spill(1000 * MiB), "a host-visible buffer checked for headroom did not try to spill into a device-local heap with room in its budget");
    mock = MockDevice{};
    {
        mock.typeBits = 0b111u;
        auto context = budgetContext();
        context.memory.memoryHeapCount = 3;
        context.memory.memoryHeaps[2] = {16384 * MiB, 0};
        context.memory.memoryTypeCount = 3;
        context.memory.memoryTypes[1].propertyFlags = HostVisible;
        context.memory.memoryTypes[2] = {VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, 2};
        reportedBudget = 2048 * MiB;
        reportedUsage = 1000 * MiB;
        reportedSecondBudget = 8000 * MiB;
        reportedSecondUsage = 0;
        mock.traceAttempts = true;
        mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
        setSpill(true);
        try {
            static_cast<void>(Buffer::WithinDeviceLocalHeadroom(context, 40 * MiB, usage, HostVisible));
        } catch (const std::exception&) {
        }
        setSpill(false);
        reportedSecondBudget = 0;
        Expect(!mock.attemptedTypes.empty() && mock.attemptedTypes.front() == 1, "a coherent host-visible buffer checked for headroom was not first tried in its coherent host type");
        Expect(std::find(mock.attemptedTypes.begin(), mock.attemptedTypes.end(), 2u) == mock.attemptedTypes.end(), "a coherent host-visible buffer checked for headroom spilled into a memory type that is not host-coherent");
    }
    reportedBudget = budget;
    reportedUsage = used;
}

void StagingHeadroom() {
    mock = MockDevice{};
    {
        auto context = budgetContext();
        constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        reportedBudget = 2048 * MiB;
        reportedUsage = 1000 * MiB;
        VkDeviceMemory retained = VK_NULL_HANDLE;
        {
            const auto shadow = Buffer::WithinDeviceLocalHeadroom(context, 24 * MiB, usage);
            Expect(shadow != nullptr && mock.memoryTypes.at(MemoryOf(shadow->Handle())) == 0, "a staging buffer with room in its heap's budget was not made device-local");
            if (shadow) retained = MemoryOf(shadow->Handle());
        }
        Expect(mock.memoryBytes.contains(retained), "a released staging buffer was not retained by the pool");
        reportedUsage = 1900 * MiB;
        const auto made = mock.allocations;
        const auto buffers = mock.liveBuffers.size();
        {
            const auto reused = Buffer::WithinDeviceLocalHeadroom(context, 24 * MiB, usage);
            Expect(reused != nullptr && MemoryOf(reused->Handle()) == retained && mock.allocations == made, "a retained staging buffer was refused within the last eighth of the budget, although reusing it allocates nothing");
        }
        const auto refused = Buffer::WithinDeviceLocalHeadroom(context, 40 * MiB, usage);
        Expect(refused == nullptr && mock.allocations == made, "a staging buffer that needs a new allocation within the last eighth of its heap's budget was not refused");
        Expect(mock.liveBuffers.size() == buffers, "a refused staging buffer left its VkBuffer alive");
    }
    mock = MockDevice{};
    {
        auto context = budgetContext();
        context.memory.memoryHeapCount = 3;
        context.memory.memoryHeaps[2] = {2048 * MiB, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
        context.memory.memoryTypeCount = 3;
        context.memory.memoryTypes[2] = {VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 2};
        constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        reportedBudget = 2048 * MiB;
        reportedSecondBudget = 2048 * MiB;
        mock.typeBits = 6;
        const auto make = [&](const char* what, VkDeviceSize firstUsage, VkDeviceSize secondUsage, std::size_t bytes, bool expected) {
            reportedUsage = firstUsage;
            reportedSecondUsage = secondUsage;
            const auto made = mock.allocations;
            const auto shadow = Buffer::WithinDeviceLocalHeadroom(context, bytes, usage);
            Expect((shadow != nullptr) == expected, std::string(what) + (expected ? ": refused" : ": made"));
            if (shadow) Expect(mock.memoryTypes.at(MemoryOf(shadow->Handle())) == 2, std::string(what) + ": not allocated from the second device-local type");
            else Expect(mock.allocations == made, std::string(what) + ": allocated although refused");
        };
        make("the first device-local heap is full, the buffer's mask allows only the second", 1900 * MiB, 1000 * MiB, 24 * MiB + 4096, true);
        make("the second device-local heap is full, the buffer's mask allows only the second", 1000 * MiB, 1900 * MiB, 40 * MiB, false);
    }
    reportedSecondBudget = 0;
    reportedSecondUsage = 0;
    mock = MockDevice{};
    {
        auto context = budgetContext();
        context.memory.memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        context.memory.memoryTypes[1] = {HostVisible | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0};
        constexpr auto usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        reportedBudget = 2048 * MiB;
        reportedUsage = 1900 * MiB;
        const auto made = mock.allocations;
        Expect(Buffer::WithinDeviceLocalHeadroom(context, 40 * MiB, usage, HostVisible) == nullptr && mock.allocations == made, "a host-visible buffer whose only memory type is in a device-local heap was made within the last eighth of that heap's budget");
        reportedUsage = 1000 * MiB;
        const auto room = Buffer::WithinDeviceLocalHeadroom(context, 40 * MiB, usage, HostVisible);
        Expect(room != nullptr && mock.memoryTypes.at(MemoryOf(room->Handle())) == 1, "a host-visible buffer in a device-local heap with room in its budget was not made");
    }
    mock = MockDevice{};
    {
        auto context = budgetContext();
        context.memory.memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        context.memory.memoryTypes[1].propertyFlags = HostVisible;
        constexpr auto usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        reportedBudget = 2048 * MiB;
        reportedUsage = 1900 * MiB;
        const auto host = Buffer::WithinDeviceLocalHeadroom(context, 40 * MiB, usage, HostVisible);
        Expect(host != nullptr && mock.memoryTypes.at(MemoryOf(host->Handle())) == 1, "a host-visible buffer in a host heap was refused for the device-local heap's headroom");
    }
    mock = MockDevice{};
    {
        auto context = budgetContext();
        context.memory.memoryTypes[0] = {HostVisible | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0};
        context.memory.memoryTypes[1] = {HostVisible, 1};
        constexpr auto usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        reportedBudget = 2048 * MiB;
        reportedUsage = 1900 * MiB;
        const auto host = Buffer::WithinDeviceLocalHeadroom(context, 40 * MiB, usage, HostVisible);
        Expect(host != nullptr && mock.memoryTypes.at(MemoryOf(host->Handle())) == 1, "a host-visible buffer whose first memory type is in a device-local heap within the last eighth of its budget was not made in a host heap with room");
    }
}

void BothHeapsOverBudget() {
    mock = MockDevice{};
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    reportedBudget = 1620 * MiB;
    reportedUsage = 1600 * MiB;
    reportedHostUsage = reportedHostBudget - 32 * MiB;
    {
        auto context = budgetContext();
        DeviceBuffer kept(context, 176 * MiB, usage);
        Expect(mock.memoryTypes.at(MemoryOf(kept.Handle())) == 0, "with both heaps over their budgets, a device buffer was placed in a host heap without room instead of device-local memory");
    }
    {
        mock = MockDevice{};
        mock.traceAttempts = true;
        auto context = budgetContext();
        mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
        DeviceBuffer refused(context, 176 * MiB, usage);
        Expect(mock.memoryTypes.at(MemoryOf(refused.Handle())) == 1, "with both heaps over their budgets, a device buffer refused device-local memory was not placed in the host memory type");
        Expect(mock.attemptedTypes == std::vector<std::uint32_t>{0, 1}, "with both heaps over their budgets, a device buffer did not try device-local memory before host memory");
    }
    {
        mock = MockDevice{};
        mock.traceAttempts = true;
        auto context = budgetContext();
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = 64 * MiB;
        allocation.memoryTypeIndex = context.DeviceMemoryType(3, allocation.allocationSize, "test image");
        const auto kept = AllocateImageMemory(context, allocation, 3, "vkAllocateMemory test image");
        Expect(mock.memoryTypes.at(kept) == 0 && mock.attemptedTypes == std::vector<std::uint32_t>{0}, "with both heaps over their budgets, an image was placed in host memory before the driver refused device-local memory");
        mockFreeMemory(VK_NULL_HANDLE, kept, nullptr);
        mock.attemptedTypes.clear();
        mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
        const auto refused = AllocateImageMemory(context, allocation, 3, "vkAllocateMemory test image");
        Expect(mock.memoryTypes.at(refused) == 1 && mock.attemptedTypes == std::vector<std::uint32_t>{0, 1}, "with both heaps over their budgets, a refused image did not try device-local memory before host memory");
        mockFreeMemory(VK_NULL_HANDLE, refused, nullptr);
    }
    reportedHostUsage = 2000 * MiB;
}

void AttachmentReclaim() {
    mock = MockDevice{};
    auto context = budgetContext();
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    reportedBudget = 1620 * MiB;
    reportedUsage = 200 * MiB;
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.allocationSize = 8 * MiB;
    allocation.memoryTypeIndex = 0;
    const auto refuse = [&](std::initializer_list<VkResult> results) {
        { DeviceBuffer idle(context, 4 * MiB, usage); }
        Expect(mock.memoryBytes.size() == 1, "a released device buffer was not kept in the device pool");
        const auto pooled = mock.memoryBytes.begin()->first;
        mock.results = results;
        const auto memory = AllocateImageMemory(context, allocation, 3, "vkAllocateMemory attachment");
        Expect(!mock.memoryBytes.contains(pooled), "an attachment refused device memory did not reclaim the pool before retrying");
        const auto type = mock.memoryTypes.at(memory);
        mockFreeMemory(VK_NULL_HANDLE, memory, nullptr);
        return type;
    };
    Expect(refuse({VK_ERROR_OUT_OF_DEVICE_MEMORY}) == 0, "an attachment was placed in host memory although reclaiming the pool made room in device memory");
    Expect(refuse({VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY}) == 1, "an attachment still refused device memory after reclaiming the pool was not placed in host memory");
    Expect(mock.liveBytes == 0, "an attachment allocation leaked memory");
}

void HostImageReuse() {
    mock = MockDevice{};
    {
        auto context = budgetContext();
        reportedBudget = 100 * MiB;
        reportedUsage = 200 * MiB;
        VkMemoryAllocateInfo host{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        host.allocationSize = 8 * MiB;
        host.memoryTypeIndex = 1;
        const auto first = AllocateImageMemory(context, host, 3, "vkAllocateMemory storage texture");
        ReleaseImageMemory(context, first, host.allocationSize, 1);
        Expect(mock.memoryBytes.contains(first), "released host-type image memory was freed instead of kept for reuse");
        VkMemoryAllocateInfo device = host;
        device.memoryTypeIndex = 0;
        const auto deviceMemory = AllocateImageMemory(context, device, 3, "vkAllocateMemory storage texture");
        ReleaseImageMemory(context, deviceMemory, device.allocationSize, 0);
        Expect(mock.memoryBytes.contains(first), "a release while the device-local heap was over its budget flushed the host-type image memory");
        const auto attempts = mock.attempts;
        const auto again = AllocateImageMemory(context, host, 3, "vkAllocateMemory storage texture");
        Expect(again == first && mock.attempts == attempts, "host-type image memory of the same size and type was allocated again instead of reused");
        host.allocationSize = 4 * MiB;
        const auto other = AllocateImageMemory(context, host, 3, "vkAllocateMemory storage texture");
        Expect(other != first && mock.memoryBytes.at(other) == 4 * MiB, "host-type image memory of another size was handed out for a 4 MiB request");
        ReleaseImageMemory(context, other, 4 * MiB, 1);
        ReleaseImageMemory(context, again, 8 * MiB, 1);
        reportedBudget = 0;
        reportedUsage = 0;
    }
    Expect(mock.liveBytes == 0, "host-type image memory the pool kept leaked when the pool was destroyed");
}

void HostImageBudget() {
    mock = MockDevice{};
    {
        auto context = mockContext();
        VkMemoryAllocateInfo host{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        host.memoryTypeIndex = 1;
        host.allocationSize = 12 * MiB;
        const auto older = AllocateImageMemory(context, host, 3, "vkAllocateMemory storage texture");
        host.allocationSize = 8 * MiB;
        const auto newer = AllocateImageMemory(context, host, 3, "vkAllocateMemory storage texture");
        ReleaseImageMemory(context, older, 12 * MiB, 1);
        ReleaseImageMemory(context, newer, 8 * MiB, 1);
        Expect(!mock.memoryBytes.contains(older) && mock.memoryBytes.contains(newer), "the host image pool kept more than its 16 MiB budget or evicted the newer allocation");
        host.allocationSize = 20 * MiB;
        const auto large = AllocateImageMemory(context, host, 3, "vkAllocateMemory storage texture");
        ReleaseImageMemory(context, large, 20 * MiB, 1);
        Expect(!mock.memoryBytes.contains(large), "host-type image memory larger than the pool's budget was kept");
    }
    Expect(mock.liveBytes == 0, "the host image pool leaked memory");
}

void HostImageWithoutStaging() {
    mock = MockDevice{};
    {
        auto context = budgetContext();
        context.memory.memoryTypeCount = 3;
        context.memory.memoryTypes[2] = {VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | HostVisible, 0};
        VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        info.allocationSize = 8 * MiB;
        info.memoryTypeIndex = 0;
        const auto device = AllocateImageMemory(context, info, 7, "vkAllocateMemory storage texture");
        ReleaseImageMemory(context, device, info.allocationSize, 0);
        Expect(!mock.memoryBytes.contains(device), "released device-local image memory was kept by the host image pool with the staging pool off");
        info.memoryTypeIndex = 2;
        const auto visible = AllocateImageMemory(context, info, 7, "vkAllocateMemory storage texture");
        ReleaseImageMemory(context, visible, info.allocationSize, 2);
        Expect(!mock.memoryBytes.contains(visible), "released host-visible device-local image memory was kept by the host image pool");
        info.memoryTypeIndex = 1;
        const auto host = AllocateImageMemory(context, info, 7, "vkAllocateMemory storage texture");
        ReleaseImageMemory(context, host, info.allocationSize, 1);
        Expect(mock.memoryBytes.contains(host), "released host-type image memory was freed with the staging pool off");
    }
    Expect(mock.liveBytes == 0, "the host image pool leaked memory with the staging pool off");
}

void SizeClassesAndDirections() {
    mock = MockDevice{};
    auto context = mockContext();
    VkDeviceMemory first = VK_NULL_HANDLE;
    {
        DeviceBuffer upload(context, 10 * MiB + 4096, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        first = MemoryOf(upload.Handle());
        Expect(mock.sizes.at(upload.Handle()) == 10 * MiB + 4096, "a 10 MiB + 4 KiB device buffer was created with " + std::to_string(mock.sizes.at(upload.Handle())) + " bytes, not the requested size");
        Expect(ClassOf(upload.Handle()) == 11 * MiB, "a 10 MiB + 4 KiB device buffer has " + std::to_string(ClassOf(upload.Handle())) + " bytes of memory, not its 11 MiB class");
        constexpr VkBufferUsageFlags all = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        Expect((mock.usages.at(upload.Handle()) & all) == all, "a device buffer was created without storage and both transfer directions");
        Expect(upload.Size() == 10 * MiB + 4096, "a device buffer reports its class instead of the requested size");
    }
    const auto made = mock.allocations;
    DeviceBuffer writeBack(context, 10 * MiB + 512 * 1024, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    Expect(MemoryOf(writeBack.Handle()) == first && mock.allocations == made, "a retained 11 MiB device buffer did not serve a write-back of another size and direction in its class");
    Expect(writeBack.Size() == 10 * MiB + 512 * 1024, "a reused device buffer reports the retained size");
    Expect(mock.sizes.at(writeBack.Handle()) == 10 * MiB + 512 * 1024, "a reused device buffer kept the VkBuffer of the earlier size");
}

void SmallDeviceRetention() {
    mock = MockDevice{};
    {
        auto context = mockContext();
        constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        const auto deviceBudget = BufferPool::DeviceBudget(context.memory);
        const auto bytes = static_cast<std::size_t>((deviceBudget != 0 ? deviceBudget : 512 * MiB) / 2) + MiB;
        VkDeviceMemory small = VK_NULL_HANDLE;
        {
            DeviceBuffer buffer(context, 256, usage);
            small = MemoryOf(buffer.Handle());
        }
        std::vector<std::unique_ptr<DeviceBuffer>> large;
        for (int i = 0; i < 2; ++i) large.push_back(std::make_unique<DeviceBuffer>(context, bytes, usage));
        large.clear();
        Expect(mock.frees != 0, "large device buffers did not exercise pool budget eviction");
        const auto made = mock.allocations;
        const bool isolated = std::getenv("APS5_BUFFER_POOL_SHARED") == nullptr;
        DeviceBuffer again(context, 256, usage);
        Expect((MemoryOf(again.Handle()) == small) == isolated, "small device buffer retention did not follow the separate or shared pool budget");
        Expect(mock.allocations == made + (isolated ? 0 : 1), "large device buffer churn changed small buffer allocation reuse");
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "device pool tier retention leaked Vulkan objects");
}

void SmallDeviceOwnTier() {
    mock = MockDevice{};
    {
        auto context = mockContext();
        constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VkDeviceMemory small = VK_NULL_HANDLE;
        {
            DeviceBuffer buffer(context, 256 * 1024, usage);
            small = MemoryOf(buffer.Handle());
        }
        std::vector<std::unique_ptr<Buffer>> host;
        for (int i = 0; i < 160; ++i) host.push_back(std::make_unique<Buffer>(context, 512 * 1024, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, HostVisible));
        host.clear();
        const auto made = mock.allocations;
        DeviceBuffer again(context, 256 * 1024, usage);
        Expect(MemoryOf(again.Handle()) == small && mock.allocations == made, "small host buffer churn evicted a retained small device buffer");
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "the small device tier leaked Vulkan objects");
}

void LargerClass() {
    mock = MockDevice{};
    auto context = mockContext();
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkDeviceMemory twelve = VK_NULL_HANDLE;
    {
        DeviceBuffer large(context, 12 * MiB, usage);
        twelve = MemoryOf(large.Handle());
    }
    {
        DeviceBuffer smaller(context, 7 * MiB, usage);
        Expect(MemoryOf(smaller.Handle()) == twelve, "a 7 MiB request did not take the retained 12 MiB buffer");
    }
    const auto made = mock.allocations;
    {
        DeviceBuffer tooSmall(context, 5 * MiB, usage);
        Expect(MemoryOf(tooSmall.Handle()) != twelve && mock.allocations == made + 1, "a 5 MiB request took a retained buffer of more than twice its size");
        Expect(mock.sizes.at(tooSmall.Handle()) == 5 * MiB, "a 5 MiB device buffer was not created at its own class");
    }
    DeviceBuffer again(context, 12 * MiB, usage);
    Expect(MemoryOf(again.Handle()) == twelve, "a buffer served to a smaller request did not return to its own 12 MiB class");
    DeviceBuffer best(context, 4 * MiB + 1, usage);
    Expect(MemoryOf(best.Handle()) != twelve && ClassOf(best.Handle()) == 5 * MiB, "a 4 MiB + 1 request did not take the smallest retained class that fits (5 MiB)");
}

void ExactSizeReuse() {
    mock = MockDevice{};
    {
        auto context = mockContext();
        VkBuffer first = VK_NULL_HANDLE;
        VkBuffer second = VK_NULL_HANDLE;
        {
            auto a = std::make_unique<Buffer>(context, 3000, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, HostVisible);
            auto b = std::make_unique<Buffer>(context, 4000, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, HostVisible);
            first = a->Handle();
            second = b->Handle();
            a.reset();
            b.reset();
        }
        const auto destroyed = mock.destroyedBuffers;
        {
            Buffer again(context, 3000, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, HostVisible);
            Expect(again.Handle() == first && mock.destroyedBuffers == destroyed, "a pooled buffer of the requested exact size was passed over for a newer one that had to be rebuilt");
            Expect(mock.sizes.at(again.Handle()) == 3000 && again.Bytes().size() == 3000, "a reused buffer does not have the requested size");
        }
        Buffer other(context, 4000, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, HostVisible);
        Expect(other.Handle() == second && mock.sizes.at(other.Handle()) == 4000, "the other exact size was not kept for its own request");
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "exact-size reuse leaked Vulkan objects");
}

void AddressedBuffersEndOnWords() {
    mock = MockDevice{};
    {
        auto context = mockContext();
        constexpr auto addressed = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        const auto check = [&](std::size_t bytes, VkBufferUsageFlags usage, VkDeviceSize created, const std::string& what) {
            Buffer buffer(context, bytes, usage, HostVisible);
            Expect(mock.sizes.at(buffer.Handle()) == created, what + " of " + std::to_string(bytes) + " bytes was created with " + std::to_string(mock.sizes.at(buffer.Handle())) + " bytes instead of " + std::to_string(created));
            Expect(buffer.Bytes().size() == bytes, what + " of " + std::to_string(bytes) + " bytes does not report the requested size");
        };
        check(5, addressed, 8, "a new addressable buffer");
        const auto allocations = mock.allocations;
        for (const std::size_t bytes : {6, 7, 8, 5}) check(bytes, addressed, 8, "a pooled addressable buffer");
        check(9, addressed, 12, "a pooled addressable buffer");
        Expect(mock.allocations == allocations, "the addressable buffers did not reuse the pooled memory");
        check(5, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, 5, "a buffer without a device address");
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "the addressable buffers leaked Vulkan objects");
}

void KeptUntilFence() {
    mock = MockDevice{};
    auto context = mockContext();
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    std::vector<std::shared_ptr<DeviceBuffer>> batch;
    for (int i = 0; i < 3; ++i) batch.push_back(std::make_shared<DeviceBuffer>(context, 6 * MiB + static_cast<std::size_t>(i + 1) * 4096, usage));
    for (std::size_t i = 0; i < batch.size(); ++i) {
        for (std::size_t j = i + 1; j < batch.size(); ++j) Expect(batch[i]->Handle() != batch[j]->Handle(), "two buffers of one unfinished batch share a VkBuffer");
    }
    const auto kept = batch.front()->Handle();
    const auto made = mock.allocations;
    {
        DeviceBuffer during(context, 6 * MiB, usage);
        Expect(during.Handle() != kept && mock.allocations == made + 1, "a buffer kept by an unfinished batch was handed out again");
    }
    batch.clear();
    std::vector<std::unique_ptr<DeviceBuffer>> after;
    for (int i = 0; i < 3; ++i) after.push_back(std::make_unique<DeviceBuffer>(context, 6 * MiB + 100, usage));
    after.push_back(std::make_unique<DeviceBuffer>(context, 6 * MiB, usage));
    Expect(mock.allocations == made + 1, "the buffers released after the batch fence were not reused (" + std::to_string(mock.allocations - made - 1) + " new allocations)");
}

void Budget() {
    mock = MockDevice{};
    auto context = mockContext();
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    std::vector<std::unique_ptr<DeviceBuffer>> live;
    for (int i = 0; i < 12; ++i) live.push_back(std::make_unique<DeviceBuffer>(context, (48 + static_cast<std::size_t>(i) * 3) * MiB, usage));
    const auto first = MemoryOf(live.front()->Handle());
    VkDeviceSize madeBytes = 0;
    for (const auto& buffer : live) madeBytes += ClassOf(buffer->Handle());
    Expect(madeBytes > 512 * MiB, "the budget case does not exceed the budget");
    for (auto& buffer : live) buffer.reset();
    Expect(mock.frees != 0 && mock.liveBytes <= 512 * MiB, "the device tier retains " + std::to_string(mock.liveBytes / MiB) + " MiB after " + std::to_string(mock.frees) + " evictions, over its 512 MiB budget");
    DeviceBuffer probe(context, 48 * MiB, usage);
    Expect(MemoryOf(probe.Handle()) != first, "the least recently used device buffer survived the eviction");
}

void AddressAndHostClasses() {
    mock = MockDevice{};
    auto context = mockContext();
    VkDeviceMemory scratch = VK_NULL_HANDLE;
    {
        DeviceBuffer buffer(context, 2 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        scratch = MemoryOf(buffer.Handle());
    }
    Buffer addressed(context, 2 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    Expect(MemoryOf(addressed.Handle()) != scratch && addressed.DeviceAddress() != 0, "an addressable device-local buffer took a scratch buffer without a device address");
    Buffer shadow(context, 2 * MiB - 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    Expect(MemoryOf(shadow.Handle()) == scratch, "a device-local staging buffer did not share the scratch buffers' class");
    VkDeviceMemory host = VK_NULL_HANDLE;
    {
        Buffer copy(context, 10 * MiB + 4096, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, HostVisible);
        host = MemoryOf(copy.Handle());
        Expect(mock.sizes.at(copy.Handle()) == 10 * MiB + 4096, "a 10 MiB + 4 KiB host buffer was created with " + std::to_string(mock.sizes.at(copy.Handle())) + " bytes, not the requested size");
        Expect(ClassOf(copy.Handle()) == 11 * MiB, "a 10 MiB + 4 KiB host buffer has " + std::to_string(ClassOf(copy.Handle())) + " bytes of memory, not its 11 MiB class");
        Expect(mock.usages.at(copy.Handle()) == VK_BUFFER_USAGE_TRANSFER_SRC_BIT, "a host buffer was created with more usages than asked");
        Expect(copy.Bytes().size() == 10 * MiB + 4096, "a host buffer maps its class instead of the requested size");
    }
    const auto made = mock.allocations;
    const auto destroyed = mock.destroyedBuffers;
    {
        Buffer other(context, 10 * MiB + 8192, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, HostVisible);
        Expect(MemoryOf(other.Handle()) == host && mock.allocations == made, "a retained 11 MiB host buffer did not serve another size in its class");
        Expect(mock.destroyedBuffers == destroyed + 1 && mock.sizes.at(other.Handle()) == 10 * MiB + 8192 && other.Bytes().size() == 10 * MiB + 8192, "a growing transfer-only host buffer kept an undersized VkBuffer or mapped its class instead of the requested size");
    }
    {
        Buffer smaller(context, 10 * MiB + 4096, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, HostVisible);
        Expect(MemoryOf(smaller.Handle()) == host && mock.allocations == made && mock.sizes.at(smaller.Handle()) == 10 * MiB + 8192 && smaller.Bytes().size() == 10 * MiB + 4096, "a shrinking transfer-only host buffer did not reuse the larger class VkBuffer or mapped its class instead of the requested size");
    }
    Buffer larger(context, 11 * MiB + 4096, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, HostVisible);
    Expect(MemoryOf(larger.Handle()) != host && mock.allocations == made + 1, "a host buffer was served by a retained buffer of a smaller class");
}

void SmallDeviceClasses() {
    mock = MockDevice{};
    auto context = mockContext();
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkDeviceMemory mebibyte = VK_NULL_HANDLE;
    VkDeviceMemory half = VK_NULL_HANDLE;
    {
        DeviceBuffer one(context, MiB, usage);
        mebibyte = MemoryOf(one.Handle());
    }
    {
        DeviceBuffer smaller(context, 300 * 1024, usage);
        Expect(MemoryOf(smaller.Handle()) != mebibyte && ClassOf(smaller.Handle()) == 512 * 1024, "a 300 KiB request took a 1 MiB buffer or skipped its power-of-two class");
        half = MemoryOf(smaller.Handle());
    }
    DeviceBuffer again(context, 260 * 1024, usage);
    Expect(MemoryOf(again.Handle()) == half, "a 260 KiB request did not take the retained 512 KiB buffer");
    constexpr auto indirect = VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer tiny = VK_NULL_HANDLE;
    {
        DeviceBuffer args(context, 20, indirect);
        tiny = args.Handle();
    }
    const auto made = mock.allocations;
    DeviceBuffer nextArgs(context, 20, indirect);
    Expect(nextArgs.Handle() == tiny && mock.allocations == made, "a 20-byte device request did not reuse the retained 256-byte buffer of its class");
}

void SlabMetadataFailure() {
    unsigned rejected = 0;
    for (int point = 0; point < 16; ++point) {
        mock = MockDevice{};
        bool failed = false;
        {
            const auto context = mockContext();
            BufferPool pool(context);
            SlabSlot slot{};
            failAfterMap = point;
            try {
                slot = pool.TakeSlot(context, 1, 512, false);
            } catch (const std::bad_alloc&) {
                failed = true;
                ++rejected;
            }
            SetAllocationFailureCountdown(-1);
            failAfterMap = -1;
            if (failed) {
                Expect(mock.allocations == 1, "metadata failure did not follow a successful Vulkan allocation");
                Expect(mock.frees == 1 && mock.liveBytes == 0, "metadata failure leaked the slab's device memory at allocation " + std::to_string(point));
                Expect(mock.maps == 1 && mock.unmaps == 1, "metadata failure did not unmap its slab");
                Expect(pool.SlabBlocks() == 0, "metadata failure published an unusable slab");
                slot = pool.TakeSlot(context, 1, 512, false);
            }
            Expect(slot.mapping != nullptr, "slab retry did not return mapped memory");
            pool.PutSlot(slot.memory, slot.offset);
        }
        Expect(mock.liveBytes == 0 && mock.allocations == mock.frees, "metadata failure retained device memory after pool destruction");
        if (!failed) {
            Expect(rejected != 0, "slab metadata allocation failures were not exercised");
            std::printf("slab metadata failures checked: %u\n", rejected);
            return;
        }
    }
    Expect(false, "slab allocation never reached the success control");
}

void SlabMapFailure() {
    mock = MockDevice{};
    {
        const auto context = mockContext();
        BufferPool pool(context);
        mock.mapResult = VK_ERROR_MEMORY_MAP_FAILED;
        bool failed = false;
        try {
            static_cast<void>(pool.TakeSlot(context, 1, 512, false));
        } catch (const std::runtime_error& error) {
            failed = std::strstr(error.what(), "vkMapMemory buffer slab") != nullptr;
        }
        Expect(failed, "the slab mapping failure was not reported");
        Expect(mock.allocations == 1 && mock.frees == 1 && mock.liveBytes == 0, "a failed slab mapping did not release exactly its allocation");
        Expect(mock.maps == 0 && mock.unmaps == 0 && pool.SlabBlocks() == 0, "a failed mapping published a slab or unmapped invalid memory");
        mock.mapResult = VK_SUCCESS;
        const auto slot = pool.TakeSlot(context, 1, 512, false);
        pool.PutSlot(slot.memory, slot.offset);
    }
    Expect(mock.liveBytes == 0 && mock.allocations == mock.frees && mock.maps == mock.unmaps, "a failed mapping made a later slab leak");
}

void Slabs() {
    Expect(BufferPool::SlabEligible(512, 256, 512, 64), "a size class with a smaller alignment and atom was refused a slab");
    Expect(!BufferPool::SlabEligible(512, 1024, 512, 64), "a size class below its alignment was given a slab");
    Expect(!BufferPool::SlabEligible(512, 256, 640, 64), "a buffer needing more than its class was given a slab");
    Expect(!BufferPool::SlabEligible(512, 256, 512, 1024), "a size class below the non-coherent atom was given a slab");
    Expect(!BufferPool::SlabEligible(MiB, 256, MiB, 64), "an exact-size buffer was given a slab");
    mock = MockDevice{};
    {
        auto context = mockContext();
        context.limits.nonCoherentAtomSize = 64;
        constexpr VkBufferUsageFlags storage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        {
            Buffer a(context, 300, storage);
            Buffer b(context, 300, storage);
            Buffer c(context, 260, storage);
            Expect(mock.allocations == 1, "buffers of one size class did not share one memory block");
            const auto block = mock.bound.at(a.Handle()).first;
            std::set<VkDeviceSize> offsets;
            for (auto* buffer : {&a, &b, &c}) {
                const auto [memory, offset] = mock.bound.at(buffer->Handle());
                Expect(memory == block, "buffers of one size class were bound to different blocks");
                Expect(offset % 512 == 0, "a slab slot is not aligned to its size class");
                Expect(offsets.insert(offset).second, "two live buffers share a slab slot");
                Expect(buffer->Bytes().data() == mock.hostMemory.at(memory).data() + offset, "a slab buffer's mapping is not its slot");
            }
            std::memset(a.Bytes().data(), 0x11, a.Bytes().size());
            std::memset(b.Bytes().data(), 0x22, b.Bytes().size());
            std::memset(c.Bytes().data(), 0x33, c.Bytes().size());
            Expect(std::all_of(a.Bytes().begin(), a.Bytes().end(), [](std::byte value) { return value == std::byte{0x11}; }), "a neighbouring slab buffer overwrote another");
            Expect(std::all_of(b.Bytes().begin(), b.Bytes().end(), [](std::byte value) { return value == std::byte{0x22}; }), "a neighbouring slab buffer overwrote another");
            Buffer larger(context, 600, storage);
            Expect(mock.allocations == 2 && mock.bound.at(larger.Handle()).first != block, "another size class did not get a block of its own");
        }
        Expect(mock.frees == 0, "releasing slab buffers freed device memory");
        Buffer again(context, 300, storage);
        Expect(mock.allocations == 2, "a released slab buffer was not reused");
    }
    Expect(mock.liveBytes == 0, "slab blocks outlived their pool");
    mock = MockDevice{};
    {
        auto context = mockContext();
        BufferPool pool(context);
        constexpr std::size_t slot = 512 * 1024;
        const auto perBlock = static_cast<std::size_t>(BufferPool::SlabBlockBytes(slot) / slot);
        std::vector<SlabSlot> slots;
        for (std::size_t i = 0; i <= perBlock; ++i) slots.push_back(pool.TakeSlot(context, 1, slot, false));
        Expect(mock.allocations == 2 && pool.SlabBlocks() == 2, "a full block did not open a second one");
        std::set<std::pair<VkDeviceMemory, VkDeviceSize>> distinct;
        for (const auto& taken : slots) distinct.insert({taken.memory, taken.offset});
        Expect(distinct.size() == slots.size(), "a slab handed out one slot twice");
        for (const auto& taken : slots) pool.PutSlot(taken.memory, taken.offset);
        Expect(mock.frees == 1 && pool.SlabBlocks() == 1, "emptied blocks were not freed down to one spare");
        const auto reused = pool.TakeSlot(context, 1, slot, false);
        Expect(mock.allocations == 2, "the spare block was not reused");
        pool.PutSlot(reused.memory, reused.offset);
    }
    Expect(mock.liveBytes == 0, "slab blocks outlived their pool");
}

void AllocationRecovery(VkResult pressureResult, bool host) {
    mock = MockDevice{};
    {
        auto context = mockContext();
        const auto make = [&](std::size_t bytes) -> std::shared_ptr<void> {
            if (host) return std::make_shared<Buffer>(context, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
            return std::make_shared<DeviceBuffer>(context, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        };
        auto active = make(2 * MiB);
        const auto activeBuffer = *mock.liveBuffers.begin();
        const auto activeMemory = mock.memoryBytes.begin()->first;
        { auto idle = make(2 * MiB); }
        mock.limit = 6 * MiB;
        mock.pressureResult = pressureResult;
        const auto before = mock.attempts;
        try {
            auto recovered = make(4 * MiB);
            Expect(mock.attempts == before + 2, "pool pressure did not trigger exactly one allocation retry");
            Expect(mock.frees == 1 && mock.liveBytes == 6 * MiB, "recovery did not release the idle allocation");
            Expect(mock.liveBuffers.contains(activeBuffer) && mock.memoryBytes.contains(activeMemory), "recovery destroyed an active allocation");
        } catch (const std::exception& error) {
            Expect(false, std::string("idle memory did not permit recovery: ") + error.what());
        }
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "recovery leaked a resource");
}

void SlabAllocationRecovery() {
    mock = MockDevice{};
    {
        auto context = mockContext();
        Buffer active(context, 300, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        const auto activeMemory = mock.bound.at(active.Handle()).first;
        { DeviceBuffer idle(context, 2 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT); }
        mock.limit = 4 * MiB;
        const auto before = mock.attempts;
        try {
            Buffer recovered(context, 600, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            Expect(mock.attempts == before + 2 && mock.frees == 1, "a new slab block did not retry after reclaiming an idle allocation");
            Expect(context.bufferPool->SlabBlocks() == 2 && mock.memoryBytes.contains(activeMemory), "slab allocation recovery discarded its live block");
        } catch (const std::exception& error) {
            Expect(false, std::string("slab allocation did not recover: ") + error.what());
        }
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "slab recovery leaked a resource");
}

void ReclaimSlabs() {
    mock = MockDevice{};
    {
        auto context = mockContext();
        Buffer active(context, 300, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        const auto activeMemory = mock.bound.at(active.Handle()).first;
        std::memset(active.Bytes().data(), 0x5a, active.Bytes().size());
        {
            Buffer sameBlock(context, 260, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            Buffer otherBlock(context, 600, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        }
        mock.limit = 6 * MiB;
        const auto before = mock.attempts;
        try {
            Buffer recovered(context, 4 * MiB, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
            Expect(mock.attempts == before + 2 && mock.frees == 1, "reclaim did not free the unused slab block");
            Expect(context.bufferPool->SlabBlocks() == 1 && mock.memoryBytes.contains(activeMemory), "reclaim freed a slab with a live slot");
            Expect(std::all_of(active.Bytes().begin(), active.Bytes().end(), [](std::byte value) { return value == std::byte{0x5a}; }), "reclaim changed a live slab buffer");
        } catch (const std::exception& error) {
            Expect(false, std::string("empty slab did not permit recovery: ") + error.what());
        }
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "slab reclaim leaked a resource");
    mock = MockDevice{};
    {
        auto context = mockContext();
        BufferPool pool(context);
        const auto idle = pool.TakeSlot(context, 1, 512 * 1024, false);
        pool.PutSlot(idle.memory, idle.offset);
        mock.limit = 4 * MiB;
        const auto before = mock.attempts;
        try {
            const auto recovered = pool.TakeSlot(context, 1, 256 * 1024, false);
            Expect(mock.attempts == before + 2 && mock.frees == 1 && pool.SlabBlocks() == 1, "a spare slab without cached buffers was not reclaimed");
            pool.PutSlot(recovered.memory, recovered.offset);
        } catch (const std::exception& error) {
            Expect(false, std::string("spare slab did not permit recovery: ") + error.what());
        }
    }
    Expect(mock.liveBytes == 0, "spare slab recovery leaked device memory");
}

void AllocationFailure(VkResult initial, VkResult final, bool cached) {
    mock = MockDevice{};
    {
        auto context = mockContext();
        if (cached) { DeviceBuffer idle(context, 2 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT); }
        mock.results = {initial, final};
        const auto before = mock.attempts;
        std::string failure;
        try {
            DeviceBuffer buffer(context, 4 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        } catch (const std::exception& error) {
            failure = error.what();
        }
        const bool reclaimed = cached && (initial == VK_ERROR_OUT_OF_DEVICE_MEMORY || initial == VK_ERROR_OUT_OF_HOST_MEMORY);
        Expect(mock.attempts == before + (reclaimed ? 2 : 1), "allocation retries were not bounded or a non-memory failure was retried");
        Expect(failure.find("Vulkan result " + std::to_string(reclaimed ? final : initial)) != std::string::npos, "allocation failure lost its final Vulkan result");
        Expect(mock.liveBuffers.size() == (cached && !reclaimed ? 1u : 0u), "a failed allocation retained its buffer");
        Expect(mock.liveBytes == (cached && !reclaimed ? 2 * MiB : 0), "a failed allocation mishandled cached memory");
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "failure cleanup leaked a resource");
}

struct ReclaimMock {
    VkDeviceMemory external = VK_NULL_HANDLE;
    VkDeviceSize externalBytes = 0;
    std::uint64_t requests = 0;
    VkDeviceSize asked = 0;
    bool newImage = false;
};

ReclaimMock reclaimMock;

VkDeviceMemory ExternalAllocation(VkDeviceSize bytes) {
    VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    info.allocationSize = bytes;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    Expect(mockAllocateMemory(VK_NULL_HANDLE, &info, nullptr, &memory) == VK_SUCCESS, "the external allocation of the reclaim test failed");
    reclaimMock.external = memory;
    reclaimMock.externalBytes = bytes;
    return memory;
}

VkDeviceSize mockCacheReclaim(VkDeviceSize bytes, bool newImage) {
    Expect(newImage == reclaimMock.newImage, "an allocation used the wrong image-creation cache access");
    ++reclaimMock.requests;
    reclaimMock.asked = bytes;
    if (reclaimMock.external == VK_NULL_HANDLE) return 0;
    mockFreeMemory(VK_NULL_HANDLE, reclaimMock.external, nullptr);
    reclaimMock.external = VK_NULL_HANDLE;
    return reclaimMock.externalBytes;
}

void CacheReclaimRecovery() {
    Expect(BufferPool::ReclaimTarget(4 * MiB) == 260 * MiB, "a 4 MiB request does not ask the caches for 256 MiB on top of itself");
    Expect(BufferPool::ReclaimTarget(512 * MiB) == 1024 * MiB, "a 512 MiB request does not ask the caches for twice its size");
    const auto limit = std::numeric_limits<VkDeviceSize>::max();
    Expect(BufferPool::ReclaimTarget(limit / 2u) == limit - 1u, "the largest doubled request without overflow lost its reserve");
    Expect(BufferPool::ReclaimTarget(limit / 2u + 1u) == limit, "a reclaim target wrapped when twice the request overflowed");
    Expect(BufferPool::ReclaimTarget(limit) == limit, "the largest reclaim request wrapped to a smaller target");
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    mock = MockDevice{};
    reclaimMock = ReclaimMock{};
    {
        auto context = mockContext();
        context.cacheReclaim = mockCacheReclaim;
        { DeviceBuffer idle(context, 2 * MiB, usage); }
        ExternalAllocation(10 * MiB);
        mock.limit = 12 * MiB;
        const auto before = mock.attempts;
        try {
            DeviceBuffer recovered(context, 4 * MiB, usage);
            Expect(mock.attempts == before + 3, "an allocation the pool's own slots could not satisfy did not retry once after the trim and once after the cache release");
            Expect(reclaimMock.requests == 1 && reclaimMock.asked == 260 * MiB, "the caches were not asked once for the request plus its reserve");
            Expect(mock.frees == 2 && mock.liveBytes == 4 * MiB, "the trim or the cache release did not free its memory");
        } catch (const std::exception& error) {
            Expect(false, std::string("the cache release did not permit recovery: ") + error.what());
        }
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "cache release recovery leaked a resource");
    mock = MockDevice{};
    reclaimMock = ReclaimMock{};
    {
        auto context = mockContext();
        context.cacheReclaim = mockCacheReclaim;
        ExternalAllocation(10 * MiB);
        mock.limit = 12 * MiB;
        const auto before = mock.attempts;
        try {
            DeviceBuffer recovered(context, 4 * MiB, usage);
            Expect(mock.attempts == before + 2 && reclaimMock.requests == 1, "an empty pool did not go straight to the cache release and retry once");
        } catch (const std::exception& error) {
            Expect(false, std::string("the cache release alone did not permit recovery: ") + error.what());
        }
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "cache release recovery with an empty pool leaked a resource");
    mock = MockDevice{};
    reclaimMock = ReclaimMock{};
    {
        auto context = mockContext();
        context.cacheReclaim = mockCacheReclaim;
        mock.limit = 2 * MiB;
        const auto before = mock.attempts;
        std::string failure;
        try {
            DeviceBuffer buffer(context, 4 * MiB, usage);
        } catch (const std::exception& error) {
            failure = error.what();
        }
        Expect(reclaimMock.requests == 1 && mock.attempts == before + 1, "a cache release that freed nothing was retried after");
        Expect(failure.find("Vulkan result -2") != std::string::npos && failure.find("released=0") != std::string::npos, "the failure after an empty cache release lost its result or the released bytes");
        mock.results = {VK_ERROR_DEVICE_LOST};
        mock.limit = 0;
        failure.clear();
        try {
            DeviceBuffer buffer(context, 4 * MiB, usage);
        } catch (const std::exception& error) {
            failure = error.what();
        }
        Expect(reclaimMock.requests == 1 && failure.find("Vulkan result -4") != std::string::npos, "a device loss asked the caches for memory");
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "the failed cache release leaked a resource");
}

void HostRefusalAfterDeviceRefusal() {
    mock = MockDevice{};
    auto context = budgetContext();
    reportedBudget = 1620 * MiB;
    reportedUsage = 200 * MiB;
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VkDeviceMemory host = VK_NULL_HANDLE;
    {
        Buffer staging(context, 2 * MiB, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, HostVisible);
        host = MemoryOf(staging.Handle());
    }
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_HOST_MEMORY};
    try {
        DeviceBuffer placed(context, 8 * MiB, usage);
        Expect(mock.memoryTypes.at(MemoryOf(placed.Handle())) == 1, "a device buffer whose host fallback was refused once was not placed in host memory after the host heap's trim");
    } catch (const std::exception& error) {
        Expect(false, std::string("a host fallback refused once after a device-local refusal was not retried after the host heap's trim: ") + error.what());
    }
    Expect(!mock.memoryBytes.contains(host), "the host heap's pooled buffer was kept after the host fallback was refused");
    reclaimMock = ReclaimMock{};
    auto released = budgetContext();
    released.cacheReclaim = mockCacheReclaim;
    VkDeviceMemory secondHost = VK_NULL_HANDLE;
    {
        Buffer staging(released, 2 * MiB, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, HostVisible);
        secondHost = MemoryOf(staging.Handle());
        DeviceBuffer idle(released, 2 * MiB, usage);
    }
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_HOST_MEMORY};
    try {
        DeviceBuffer retried(released, 16 * MiB, usage);
        Expect(mock.memoryTypes.at(MemoryOf(retried.Handle())) == 0, "a device buffer whose retry ran out of host memory was not allocated in device-local memory after every heap was trimmed");
        Expect(reclaimMock.requests == 0, "a retry that ran out of host memory asked the texture caches to release before every heap was trimmed");
    } catch (const std::exception& error) {
        Expect(false, std::string("a retry that ran out of host memory after the device heap's trim was not retried after trimming every heap: ") + error.what());
    }
    Expect(!mock.memoryBytes.contains(secondHost), "a retry that ran out of host memory kept the host heap's pooled buffer");
}

void HostRefusalAfterCacheRelease() {
    mock = MockDevice{};
    reclaimMock = ReclaimMock{};
    auto context = budgetContext();
    context.cacheReclaim = mockCacheReclaim;
    reportedBudget = 1620 * MiB;
    reportedUsage = 200 * MiB;
    VkDeviceMemory host = VK_NULL_HANDLE;
    {
        Buffer staging(context, 2 * MiB, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, HostVisible);
        host = MemoryOf(staging.Handle());
    }
    ExternalAllocation(4 * MiB);
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_HOST_MEMORY};
    try {
        DeviceBuffer retried(context, 8 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        Expect(mock.memoryTypes.at(MemoryOf(retried.Handle())) == 0 && reclaimMock.requests == 1, "a device buffer whose retry after the cache release ran out of host memory was not allocated in device-local memory after every heap was trimmed");
    } catch (const std::exception& error) {
        Expect(false, std::string("a retry after the cache release that ran out of host memory was not retried after trimming every heap: ") + error.what());
    }
    Expect(!mock.memoryBytes.contains(host), "a retry after the cache release that ran out of host memory kept the host heap's pooled buffer");
}

std::unique_ptr<Buffer> cachedHostBuffer;

VkDeviceSize poolingCacheReclaim(VkDeviceSize, bool) {
    ++reclaimMock.requests;
    if (cachedHostBuffer == nullptr) return 0;
    const auto bytes = static_cast<VkDeviceSize>(cachedHostBuffer->Size());
    cachedHostBuffer.reset();
    return bytes;
}

void HostRefusalAfterPooledCacheRelease() {
    mock = MockDevice{};
    reclaimMock = ReclaimMock{};
    auto context = budgetContext();
    context.cacheReclaim = poolingCacheReclaim;
    reportedBudget = 1620 * MiB;
    reportedUsage = 200 * MiB;
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    {
        DeviceBuffer idle(context, 2 * MiB, usage);
    }
    cachedHostBuffer = std::make_unique<Buffer>(context, 2 * MiB, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, HostVisible);
    const auto host = MemoryOf(cachedHostBuffer->Handle());
    mock.results = {VK_ERROR_OUT_OF_HOST_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_HOST_MEMORY};
    try {
        DeviceBuffer placed(context, 8 * MiB, usage);
        Expect(mock.memoryTypes.at(MemoryOf(placed.Handle())) == 1 && reclaimMock.requests == 1, "a device buffer whose host fallback was refused after the cache release pooled host memory was not placed in host memory after every heap was trimmed");
    } catch (const std::exception& error) {
        Expect(false, std::string("a host fallback refused after the cache release pooled host memory was not retried after trimming every heap: ") + error.what());
    }
    Expect(!mock.memoryBytes.contains(host), "a host fallback refused after the cache release kept the host memory the release pooled");
    cachedHostBuffer.reset();
}

void AllocationLimitReleasesOldestIdle() {
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    constexpr std::uint32_t limit = 32;
    mock = MockDevice{};
    reclaimMock = ReclaimMock{};
    {
        auto context = mockContext();
        MemoryAccounting::ForgetDevice(context.device);
        context.limits.maxMemoryAllocationCount = limit;
        context.cacheReclaim = mockCacheReclaim;
        std::list<DeviceBuffer> held;
        for (std::uint32_t index = 0; index + 3u < limit; ++index) held.emplace_back(context, 2 * MiB, usage);
        {
            DeviceBuffer newest(context, 8 * MiB, usage);
            DeviceBuffer middle(context, 12 * MiB, usage);
            DeviceBuffer oldest(context, 16 * MiB, usage);
        }
        Expect(mock.allocations == limit && mock.frees == 0, "the pool did not reach the allocation limit with three idle buffers");
        const auto before = mock.liveBytes;
        DeviceBuffer made(context, 24 * MiB, usage);
        Expect(mock.frees == 1 && mock.liveBytes == before - 16 * MiB + 24 * MiB, "an allocation at the limit did not release only the oldest idle buffer");
        Expect(reclaimMock.requests == 0, "the texture caches were asked for a slot although the pool had idle buffers");
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "releasing at the allocation limit leaked a resource");
}

void RecoveryPauseAfterRefusal() {
    mock = MockDevice{};
    reclaimMock = ReclaimMock{};
    auto context = budgetContext();
    context.cacheReclaim = mockCacheReclaim;
    reportedBudget = 1620 * MiB;
    reportedUsage = 200 * MiB;
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
    DeviceBuffer first(context, 4 * MiB, usage);
    Expect(mock.memoryTypes.at(MemoryOf(first.Handle())) == 1 && reclaimMock.requests == 1, "a device buffer refused after a trim and a cache release that freed nothing was not placed in host memory");
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
    const auto attempts = mock.attempts;
    DeviceBuffer second(context, 8 * MiB, usage);
    Expect(mock.memoryTypes.at(MemoryOf(second.Handle())) == 1, "a device buffer refused right after a recovery that freed nothing was not placed in host memory");
    Expect(reclaimMock.requests == 1 && mock.attempts - attempts == 2, "a device buffer refused right after a recovery that freed nothing asked the caches again instead of one device attempt and its host placement");
    const char* pause = std::getenv("APS5_DEVICE_RECOVERY_PAUSE_MS");
    std::this_thread::sleep_for(std::chrono::milliseconds(pause != nullptr ? std::strtoll(pause, nullptr, 10) : 100) + std::chrono::milliseconds(50));
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
    DeviceBuffer third(context, 16 * MiB, usage);
    Expect(reclaimMock.requests == 2, "a device buffer refused after the recovery pause did not ask the caches again");
    mock.results.clear();
    DeviceBuffer fits(context, 32 * MiB, usage);
    Expect(mock.memoryTypes.at(MemoryOf(fits.Handle())) == 0, "a device buffer that fits was not placed in device-local memory after a refusal");
}

void HostRefusalDuringRecoveryPause() {
    mock = MockDevice{};
    reclaimMock = ReclaimMock{};
    auto context = budgetContext();
    context.cacheReclaim = mockCacheReclaim;
    reportedBudget = 1620 * MiB;
    reportedUsage = 200 * MiB;
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
    DeviceBuffer first(context, 4 * MiB, usage);
    VkDeviceMemory host = VK_NULL_HANDLE;
    {
        Buffer staging(context, 2 * MiB, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, HostVisible);
        host = MemoryOf(staging.Handle());
    }
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_HOST_MEMORY};
    try {
        DeviceBuffer second(context, 8 * MiB, usage);
        Expect(mock.memoryTypes.at(MemoryOf(second.Handle())) == 1 && reclaimMock.requests == 1, "a device buffer whose host fallback was refused during the recovery pause was not placed in host memory after every heap was trimmed");
    } catch (const std::exception& error) {
        Expect(false, std::string("a host fallback refused during the recovery pause was not retried after trimming every heap: ") + error.what());
    }
    Expect(!mock.memoryBytes.contains(host), "a host fallback refused during the recovery pause kept the pooled host buffer");
}

void HostSideFailureDuringRecoveryPause() {
    mock = MockDevice{};
    reclaimMock = ReclaimMock{};
    auto context = budgetContext();
    context.cacheReclaim = mockCacheReclaim;
    reportedBudget = 1620 * MiB;
    reportedUsage = 200 * MiB;
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
    DeviceBuffer first(context, 4 * MiB, usage);
    { Buffer staging(context, 2 * MiB, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, HostVisible); }
    ExternalAllocation(4 * MiB);
    mock.results = {VK_ERROR_OUT_OF_HOST_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY};
    try {
        DeviceBuffer second(context, 8 * MiB, usage);
        Expect(mock.memoryTypes.at(MemoryOf(second.Handle())) == 0 && reclaimMock.requests == 2, "a device buffer that ran out of host memory during the recovery pause was not allocated in device-local memory after the texture caches released memory");
    } catch (const std::exception& error) {
        Expect(false, std::string("a device buffer that ran out of host memory during the recovery pause did not ask the texture caches to release memory: ") + error.what());
    }
}

void CacheReclaimAfterHostRefusalDuringRecoveryPause() {
    mock = MockDevice{};
    reclaimMock = ReclaimMock{};
    auto context = budgetContext();
    context.cacheReclaim = mockCacheReclaim;
    reportedBudget = 1620 * MiB;
    reportedUsage = 200 * MiB;
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
    DeviceBuffer first(context, 4 * MiB, usage);
    Expect(reclaimMock.requests == 1, "the first refusal did not establish a recovery pause");

    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_HOST_MEMORY};
    auto attempts = mock.attempts;
    std::string failure;
    try {
        DeviceBuffer refused(context, 8 * MiB, usage);
    } catch (const std::exception& error) {
        failure = error.what();
    }
    Expect(failure.find("Vulkan result " + std::to_string(VK_ERROR_OUT_OF_HOST_MEMORY)) != std::string::npos &&
               reclaimMock.requests == 2 && mock.attempts == attempts + 2,
           "a failed host fallback that reclaimed nothing did not preserve the failure and stop retrying");

    ExternalAllocation(4 * MiB);
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_HOST_MEMORY};
    mock.limit = 12 * MiB;
    attempts = mock.attempts;
    std::optional<DeviceBuffer> deviceRecovery;
    try {
        deviceRecovery.emplace(context, 8 * MiB, usage);
        Expect(mock.memoryTypes.at(MemoryOf(deviceRecovery->Handle())) == 0 &&
                   reclaimMock.requests == 3 && mock.attempts == attempts + 3,
               "a failed host fallback did not reclaim the cache and retry device-local memory once");
    } catch (const std::exception& error) {
        Expect(false, std::string("a failed host fallback did not recover after freeing cache memory: ") + error.what());
    }
    mock.limit = 0;
    ExternalAllocation(4 * MiB);
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_HOST_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY};
    attempts = mock.attempts;
    try {
        DeviceBuffer recovered(context, 16 * MiB, usage);
        Expect(mock.memoryTypes.at(MemoryOf(recovered.Handle())) == 1 &&
                   reclaimMock.requests == 4 && mock.attempts == attempts + 4,
               "cache recovery followed by another device-local refusal did not retry host memory once");
    } catch (const std::exception& error) {
        Expect(false, std::string("a host fallback did not recover after the cache release: ") + error.what());
    }
}

void NoHostTypeDuringRecoveryPause() {
    mock = MockDevice{};
    reclaimMock = ReclaimMock{};
    auto context = budgetContext();
    context.cacheReclaim = mockCacheReclaim;
    reportedBudget = 1620 * MiB;
    reportedUsage = 200 * MiB;
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
    DeviceBuffer first(context, 4 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    ExternalAllocation(4 * MiB);
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.allocationSize = 8 * MiB;
    allocation.memoryTypeIndex = 0;
    mock.results = {VK_ERROR_OUT_OF_DEVICE_MEMORY};
    try {
        const auto memory = AllocateImageMemory(context, allocation, 1, "vkAllocateMemory texture");
        Expect(mock.memoryTypes.at(memory) == 0 && reclaimMock.requests == 2, "device-local memory without a host memory type refused during the recovery pause was not allocated after the texture caches released memory");
        ReleaseImageMemory(context, memory, allocation.allocationSize, 0);
    } catch (const std::exception& error) {
        Expect(false, std::string("device-local memory without a host memory type refused during the recovery pause did not ask the texture caches to release memory: ") + error.what());
    }
}

void ImageCacheReclaim() {
    mock = MockDevice{};
    reclaimMock = ReclaimMock{};
    auto context = budgetContext();
    context.cacheReclaim = mockCacheReclaim;
    reportedBudget = 1620 * MiB;
    reportedUsage = 200 * MiB;
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.allocationSize = 8 * MiB;
    allocation.memoryTypeIndex = 0;
    const auto refuse = [&](std::initializer_list<VkResult> results, bool newImage = false) {
        ExternalAllocation(4 * MiB);
        reclaimMock.newImage = newImage;
        mock.results = results;
        const auto requests = reclaimMock.requests;
        const auto before = mock.attempts;
        const auto memory = AllocateImageMemory(context, allocation, 3, "vkAllocateMemory texture", nullptr, newImage);
        Expect(reclaimMock.requests == requests + 1 && reclaimMock.external == VK_NULL_HANDLE, "a texture refused device memory did not release the texture caches before retrying");
        Expect(mock.attempts == before + results.size() + 1, "image recovery or host fallback exceeded its bounded attempts");
        const auto type = mock.memoryTypes.at(memory);
        mockFreeMemory(VK_NULL_HANDLE, memory, nullptr);
        return type;
    };
    Expect(refuse({VK_ERROR_OUT_OF_DEVICE_MEMORY}) == 0, "a texture was placed in host memory although releasing the texture caches made room in device memory");
    Expect(refuse({VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY}) == 1, "a texture still refused device memory after releasing the texture caches was not placed in host memory");
    Expect(refuse({VK_ERROR_OUT_OF_DEVICE_MEMORY}, true) == 0, "a new image was placed in host memory before retrying after cache release");
    Expect(refuse({VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY}, true) == 1, "a new image refused device memory after cache release lost its host fallback");
    Expect(mock.liveBytes == 0, "a texture allocation leaked memory");
}

void AllocationFailureReportsHeapBudgets() {
    mock = MockDevice{};
    diagnosticBudgetQueries = 0;
    std::string failure;
    std::uint64_t allocationPathBudgetQueries = 0;
    {
        auto context = mockContext();
        context.physical = reinterpret_cast<VkPhysicalDevice>(std::uintptr_t{1});
        context.memoryProperties2 = mockDiagnosticMemoryProperties2;
        context.memory.memoryHeapCount = 2;
        context.bufferPool = std::make_shared<BufferPool>(context);
        const auto beforeAllocation = diagnosticBudgetQueries;
        mock.results = {VK_ERROR_DEVICE_LOST};
        try {
            DeviceBuffer buffer(context, 4 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        } catch (const std::exception& error) {
            failure = error.what();
        }
        allocationPathBudgetQueries = diagnosticBudgetQueries - beforeAllocation;
    }
    Expect(failure.find("heap 0 1500/2000 MiB") != std::string::npos, "allocation failure omitted the first heap's memory budget");
    Expect(failure.find("heap 1 2500/3000 MiB") != std::string::npos, "allocation failure omitted a later heap's memory budget");
    Expect(allocationPathBudgetQueries == 2, "allocation failure did not query the memory budget for both type selection and its diagnostic");

    mock = MockDevice{};
    diagnosticBudgetQueries = 0;
    failure.clear();
    {
        auto context = mockContext();
        context.physical = reinterpret_cast<VkPhysicalDevice>(std::uintptr_t{1});
        context.memory.memoryHeapCount = 2;
        mock.results = {VK_ERROR_DEVICE_LOST};
        try {
            DeviceBuffer buffer(context, 4 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        } catch (const std::exception& error) {
            failure = error.what();
        }
    }
    Expect(failure.find("heap 0") == std::string::npos && failure.find("heap 1") == std::string::npos, "allocation failure emitted heap data when VK_EXT_memory_budget was unavailable");
    Expect(diagnosticBudgetQueries == 0, "missing-extension fallback attempted a memory budget query");
}

Context reclaimContext() {
    auto context = mockContext();
    context.memory.memoryHeapCount = 2;
    context.memory.memoryHeaps[0] = {4096 * MiB, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    context.memory.memoryHeaps[1] = {8192 * MiB, 0};
    context.memory.memoryTypes[1].heapIndex = 1;
    return context;
}

void IdleDeviceReclaim() {
    mock = MockDevice{};
    {
        auto context = reclaimContext();
        VkBuffer cold;
        VkBuffer nextCold;
        VkBuffer hot;
        VkBuffer host;
        VkBuffer small;
        { DeviceBuffer buffer(context, 2 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT); cold = buffer.Handle(); }
        { DeviceBuffer buffer(context, 3 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT); nextCold = buffer.Handle(); }
        { DeviceBuffer buffer(context, 4 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT); hot = buffer.Handle(); }
        { Buffer buffer(context, 8 * MiB, VK_BUFFER_USAGE_TRANSFER_SRC_BIT); host = buffer.Handle(); }
        { Buffer buffer(context, 1024, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT); small = buffer.Handle(); }
        DeviceBuffer active(context, 16 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        auto& pool = *context.bufferPool;
        const auto start = std::chrono::steady_clock::time_point{std::chrono::seconds(1)};
        Expect(pool.ReclaimIdleDevice(MiB, start) == 0, "the first pressure observation reclaimed a buffer without an idle interval");
        Expect(pool.ReclaimIdleDevice(MiB, start + std::chrono::milliseconds(999)) == 0, "a partial idle interval reclaimed a buffer");
        {
            DeviceBuffer reused(context, 4 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            Expect(reused.Handle() == hot, "the warm device buffer was not reused");
        }
        const auto next = start + std::chrono::seconds(1);
        SetAllocationFailureCountdown(0);
        const auto released = pool.ReclaimIdleDevice(MiB, next);
        SetAllocationFailureCountdown(-1);
        Expect(released == 2 * MiB, "reclaim did not release exactly the oldest complete idle allocation without allocating");
        Expect(!mock.liveBuffers.contains(cold) && mock.liveBuffers.contains(nextCold), "bounded reclaim released the wrong allocation or exceeded its request");
        Expect(pool.ReclaimIdleDevice(0, next) == 0, "zero pressure released a buffer");
        Expect(pool.ReclaimIdleDevice(32 * MiB, next) == 3 * MiB, "reclaim counted a hot, live, host or slab allocation as idle device memory");
        for (const auto buffer : {hot, host, small, active.Handle()}) Expect(mock.liveBuffers.contains(buffer), "reclaim destroyed a protected buffer");
        SetAllocationFailureCountdown(0);
        const auto empty = pool.ReclaimIdleDevice(32 * MiB, next);
        SetAllocationFailureCountdown(-1);
        Expect(empty == 0, "an unchanged empty eligible set did not stay empty");
        Expect(pool.ReclaimIdleDevice(32 * MiB, start) == 0, "a backwards time observation reclaimed a buffer");
        Expect(pool.ReclaimIdleDevice(32 * MiB, next + std::chrono::seconds(1)) == 4 * MiB, "a device buffer did not become reclaimable after a complete idle interval");
        Expect(mock.liveBuffers.contains(active.Handle()), "reclaim touched an allocation still in use");
        Expect(pool.ReclaimIdleDevice(32 * MiB, next + std::chrono::seconds(2)) == 0, "an empty device tier reported reclaimed memory");
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "idle device reclaim leaked an allocation");
}

void IdleReclaimSkipsHostPlaced() {
    mock = MockDevice{};
    {
        auto context = budgetContext();
        constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        reportedBudget = 1620 * MiB;
        reportedUsage = 1600 * MiB;
        VkDeviceMemory placed = VK_NULL_HANDLE;
        {
            DeviceBuffer large(context, 176 * MiB, usage);
            placed = MemoryOf(large.Handle());
            Expect(mock.memoryTypes.at(placed) == 1, "the older device buffer was not placed in host memory");
        }
        reportedUsage = 200 * MiB;
        VkDeviceMemory device = VK_NULL_HANDLE;
        {
            DeviceBuffer small(context, 4 * MiB, usage);
            device = MemoryOf(small.Handle());
            Expect(mock.memoryTypes.at(device) == 0, "the younger device buffer was not placed in device-local memory");
        }
        auto& pool = *context.bufferPool;
        const auto start = std::chrono::steady_clock::time_point{std::chrono::seconds(1)};
        Expect(pool.ReclaimIdleDevice(MiB, start) == 0, "the first pressure observation reclaimed a buffer");
        Expect(pool.ReclaimIdleDevice(MiB, start + std::chrono::seconds(1)) == 4 * MiB, "idle device reclaim counted a host-placed buffer as device memory");
        Expect(mock.memoryBytes.contains(placed) && !mock.memoryBytes.contains(device), "idle device reclaim freed the host-placed buffer instead of the idle device-local one");
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "host-placed reclaim test leaked an allocation");
}

void IdleReclaimPreservesWorkingSet() {
    mock = MockDevice{};
    {
        auto context = reclaimContext();
        const auto useWorkingSet = [&] {
            std::vector<std::unique_ptr<DeviceBuffer>> buffers;
            for (unsigned i = 0; i < 4; ++i) buffers.push_back(std::make_unique<DeviceBuffer>(context, 96 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
        };
        useWorkingSet();
        const auto allocations = mock.allocations;
        const auto start = std::chrono::steady_clock::time_point{std::chrono::seconds(1)};
        auto& pool = *context.bufferPool;
        Expect(pool.ReclaimIdleDevice(1024 * MiB, start) == 0, "initial pressure discarded the working set");
        for (unsigned second = 1; second <= 4; ++second) {
            useWorkingSet();
            Expect(pool.ReclaimIdleDevice(1024 * MiB, start + std::chrono::seconds(second)) == 0, "pressure discarded buffers reused during the observation interval");
            Expect(mock.allocations == allocations && mock.liveBytes == 384 * MiB, "a reusable working set larger than 128 MiB was recreated or shrunk");
        }
        Expect(pool.ReclaimIdleDevice(1024 * MiB, start + std::chrono::seconds(5)) == 384 * MiB, "the former working set remained retained after becoming idle");
        Expect(mock.liveBytes == 0, "reclaim did not return the idle working set to the device");
    }
    Expect(mock.liveBuffers.empty(), "working-set reclaim leaked a buffer");
    for (const auto heaps : {0u, 2u}) {
        mock = MockDevice{};
        {
            auto context = reclaimContext();
            context.memory.memoryHeapCount = heaps;
            context.memory.memoryHeaps[1].flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
            { DeviceBuffer buffer(context, 2 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT); }
            auto& pool = *context.bufferPool;
            const auto start = std::chrono::steady_clock::time_point{std::chrono::seconds(1)};
            Expect(pool.ReclaimIdleDevice(4 * MiB, start) == 0 && pool.ReclaimIdleDevice(4 * MiB, start + std::chrono::seconds(1)) == 0, "reclaim assumed a device heap without unambiguous ownership");
            Expect(mock.liveBytes == 2 * MiB, "reclaim released memory from an unknown or different local heap");
        }
        Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "unsupported-heap reclaim leaked an allocation");
    }
}

void IdleReclaimSelectsHeap() {
    mock = MockDevice{};
    auto context = reclaimContext();
    context.memory.memoryHeaps[1].flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
    context.memory.memoryTypes[1].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    auto& pool = *GetBufferPool(context);
    auto other = context;
    other.memory.memoryTypes[0].propertyFlags = 0;
    VkBuffer offHeap;
    VkBuffer onHeap;
    auto retained = std::make_unique<DeviceBuffer>(other, 2 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    offHeap = retained->Handle();
    {
        DeviceBuffer selected(context, 2 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        onHeap = selected.Handle();
        Expect(mock.memoryTypes.at(MemoryOf(onHeap)) == 0, "the selected heap fixture allocated on the other heap");
        Expect(mock.memoryTypes.at(MemoryOf(offHeap)) == 1, "the other heap fixture allocated on the selected heap");
        retained.reset();
    }
    const auto start = std::chrono::steady_clock::time_point{std::chrono::seconds(1)};
    Expect(pool.ReclaimIdleDeviceOnHeap(0, 0, start) == 0, "observing idle slots reclaimed a device buffer");
    const auto next = start + std::chrono::seconds(1);
    Expect(pool.ReclaimIdleDeviceOnHeap(0, 4 * MiB, next) == 2 * MiB, "selected-heap reclaim released the wrong number of bytes");
    Expect(!mock.liveBuffers.contains(onHeap) && mock.liveBuffers.contains(offHeap), "reclaim removed a buffer on another heap");
    Expect(pool.ReclaimIdleDeviceOnHeap(1, 4 * MiB, next) == 2 * MiB, "the other heap was not eligible for its own reclaim");
}

void IdleReclaimRetriesLargerTarget() {
    mock = MockDevice{};
    auto context = reclaimContext();
    VkBuffer oversized;
    { DeviceBuffer buffer(context, 96 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT); oversized = buffer.Handle(); }
    auto& pool = *context.bufferPool;
    const auto start = std::chrono::steady_clock::time_point{std::chrono::seconds(1)};
    Expect(pool.ReclaimIdleDeviceOnHeap(0, 0, start) == 0, "observing idle slots reclaimed a device buffer");
    const auto next = start + std::chrono::seconds(1);
    Expect(pool.ReclaimIdleDeviceOnHeap(0, 8 * MiB, next) == 0 && mock.liveBuffers.contains(oversized), "a small request reclaimed an oversized idle buffer");
    Expect(pool.ReclaimIdleDeviceOnHeap(0, 32 * MiB, next) == 96 * MiB && !mock.liveBuffers.contains(oversized), "the previous byte cap masked a viable larger request");
}

void SuccessfulAllocationKeepsPool() {
    mock = MockDevice{};
    {
        auto context = mockContext();
        { DeviceBuffer idle(context, 2 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT); }
        DeviceBuffer buffer(context, 4 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        Expect(mock.attempts == 2 && mock.frees == 0 && mock.liveBytes == 6 * MiB, "a successful first allocation reclaimed its cache");
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "normal allocation leaked a resource");
}

void PartialSlabDoesNotRetry() {
    mock = MockDevice{};
    {
        auto context = mockContext();
        Buffer active(context, 300, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        { Buffer idle(context, 260, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT); }
        mock.limit = 2 * MiB;
        const auto before = mock.attempts;
        std::string failure;
        try {
            Buffer buffer(context, 2 * MiB, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        } catch (const std::exception& error) {
            failure = error.what();
        }
        Expect(failure.find("Vulkan result -2") != std::string::npos, "a live slab's memory was treated as reclaimable");
        Expect(mock.attempts == before + 1 && mock.frees == 0, "an allocation retried without freeing device memory");
        Expect(mock.liveBuffers.size() == 1 && mock.liveBuffers.contains(active.Handle()) && context.bufferPool->SlabBlocks() == 1, "reclaim changed a live slab allocation");
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "partial slab failure leaked a resource");
}

void DeviceBindingFailures() {
    constexpr auto bytes = 3 * MiB;
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    for (const auto result : {VK_ERROR_OUT_OF_HOST_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY}) {
        mock = MockDevice{};
        {
            auto context = mockContext();
            mock.bindResult = result;
            bool threw = false;
            try {
                DeviceBuffer failed(context, bytes, usage);
            } catch (const std::runtime_error& error) {
                threw = std::string(error.what()).find("Vulkan result " + std::to_string(result)) != std::string::npos;
            }
            const auto retained = mock.liveBytes;
            Expect(threw && mock.binds == 1, "a failed device buffer bind lost its error");
            Expect(retained == 0 && mock.liveBuffers.empty(), "a failed device buffer was retained for reuse");
            mock.bindResult = VK_SUCCESS;
            unsigned invalid = 0;
            for (unsigned retry = 0; retry < 3; ++retry) {
                DeviceBuffer recovered(context, bytes, usage);
                if (!mock.bound.contains(recovered.Handle())) ++invalid;
            }
            Expect(invalid == 0, "a retry reused an unbound device buffer");
            Expect(mock.binds == 2 && mock.allocations == 2, "successfully bound device buffers stopped being reused");
            std::printf("device bind result=%d retained=%llu invalid retries=%u binds=%u\n", static_cast<int>(result), static_cast<unsigned long long>(retained), invalid, mock.binds);
        }
        Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "device bind recovery leaked a resource");
    }
}

}

VkDeviceMemory reclaimImage = VK_NULL_HANDLE;
const Context* reclaimImageContext = nullptr;

VkDeviceSize mockImageReclaim(VkDeviceSize, bool) {
    if (reclaimImage == VK_NULL_HANDLE) return 0;
    ReleaseImageMemory(*reclaimImageContext, reclaimImage, 10 * MiB, 0);
    reclaimImage = VK_NULL_HANDLE;
    return 10 * MiB;
}

void ImageMemoryReclaim() {
    mock = MockDevice{};
    auto context = mockContext();
    context.cacheReclaim = mockImageReclaim;
    reclaimImageContext = &context;
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.allocationSize = 10 * MiB;
    allocation.memoryTypeIndex = 0;
    std::uint32_t type = 0;
    reclaimImage = AllocateImageMemory(context, allocation, 1u, "test image", &type);
    mock.limit = 12 * MiB;
    auto request = allocation;
    request.allocationSize = 4 * MiB;
    const auto before = mock.attempts;
    try {
        const auto recovered = AllocateImageMemory(context, request, 1u, "test image", &type);
        Expect(recovered != VK_NULL_HANDLE && mock.attempts == before + 2 && mock.liveBytes == 4 * MiB && context.bufferPool->RetainedImages() == 0, "the image memory a cache release returns to the pool is freed before the retry");
        ReleaseImageMemory(context, recovered, 4 * MiB, 0);
    } catch (const std::exception& error) {
        Expect(false, std::string("the cache release of an image did not permit recovery: ") + error.what());
    }
    reclaimImageContext = nullptr;
}

void RenderTargetMemoryReuse() {
    mock = MockDevice{};
    auto context = mockContext();
    context.formatProperties = mockFormatProperties;
    context.imageFormatProperties = mockImageFormatProperties;
    context.limits.maxFramebufferWidth = 16384;
    context.limits.maxFramebufferHeight = 16384;
    GetBufferPool(context);
    ColorTarget color{};
    color.extent = {3072, 2048};
    color.format = VK_FORMAT_R8G8B8A8_UNORM;
    color.bytes = 3072 * 2048 * 4;
    { RenderTarget first(context, color, true); }
    Expect(mock.frees == 0 && context.bufferPool->RetainedImages() == 1, "a released render target freed its image memory instead of returning it to the image pool");
    { RenderTarget second(context, color, true); }
    Expect(mock.allocations == 1, "a second render target of the same size allocated new image memory instead of the pooled one");
    Expect(mock.imageBytes.empty(), "a render target leaked its image");
}

void ImageMemoryOverBudget() {
    mock = MockDevice{};
    auto context = budgetContext();
    reportedBudget = 1000 * MiB;
    reportedUsage = 500 * MiB;
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.allocationSize = 4 * MiB;
    allocation.memoryTypeIndex = 0;
    std::uint32_t type = 0;
    const auto first = AllocateImageMemory(context, allocation, 1u, "test image", &type);
    ReleaseImageMemory(context, first, 4 * MiB, 0);
    Expect(mock.frees == 0 && context.bufferPool->RetainedImages() == 1, "image memory is retained while the heap is under its reported budget");
    reportedUsage = 1100 * MiB;
    BufferPoolTestAccess::AgeHeapReport(*GetBufferPool(context));
    const auto second = AllocateImageMemory(context, allocation, 1u, "test image", &type);
    Expect(second == first && mock.allocations == 1, "a retained allocation is still handed out over the budget");
    ReleaseImageMemory(context, second, 4 * MiB, 0);
    Expect(mock.frees == 1 && context.bufferPool->RetainedImages() == 0, "image memory released while the heap is over its reported budget is freed");
    const auto third = AllocateImageMemory(context, allocation, 1u, "test image", &type);
    ReleaseImageMemory(context, third, 4 * MiB, 0);
    reportedUsage = 500 * MiB;
    BufferPoolTestAccess::AgeHeapReport(*GetBufferPool(context));
    const auto fourth = AllocateImageMemory(context, allocation, 1u, "test image", &type);
    ReleaseImageMemory(context, fourth, 4 * MiB, 0);
    Expect(mock.frees == 2 && context.bufferPool->RetainedImages() == 1, "the pool retains image memory again once the heap is under its budget");
}

std::size_t cacheReclaimCalls = 0;

VkDeviceSize CountingCacheReclaim(VkDeviceSize, bool) {
    ++cacheReclaimCalls;
    return 0;
}

void RetainedImagesReleasedBeforeHostPlacement() {
    mock = MockDevice{};
    auto context = budgetContext();
    reportedBudget = 1000 * MiB;
    reportedUsage = 500 * MiB;
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.allocationSize = 4 * MiB;
    allocation.memoryTypeIndex = 0;
    std::uint32_t type = 0;
    const auto first = AllocateImageMemory(context, allocation, 1u, "test image", &type);
    const auto second = AllocateImageMemory(context, allocation, 1u, "test image", &type);
    const auto third = AllocateImageMemory(context, allocation, 1u, "test image", &type);
    ReleaseImageMemory(context, first, 4 * MiB, 0);
    ReleaseImageMemory(context, second, 4 * MiB, 0);
    ReleaseImageMemory(context, third, 4 * MiB, 0);
    Expect(mock.frees == 0 && context.bufferPool->RetainedImages() == 3, "three released images under the budget were not all retained");
    Expect(context.bufferPool->ReleaseRetainedImages(0) == 0 && mock.frees == 0, "a zero request released retained image memory");
    Expect(context.bufferPool->ReleaseRetainedImages(5 * MiB) == 8 * MiB && mock.frees == 2 && context.bufferPool->RetainedImages() == 1, "a 5 MiB request did not free exactly the two oldest retained images");
    context.retainedImageReclaim = ReleaseRetainedImageMemory;
    reportedUsage = 999 * MiB;
    const auto placed = context.DeviceMemoryType(0b11u, 16 * MiB, "test buffer");
    Expect(mock.frees == 3 && context.bufferPool->RetainedImages() == 0, "an allocation over the device-local budget was placed in host memory while retained image memory was kept");
    Expect(placed == 1u, "an allocation that still does not fit after the release was not placed in the host memory type");
    const auto fourth = AllocateImageMemory(context, allocation, 1u, "test image", &type);
    const auto fifth = AllocateImageMemory(context, allocation, 1u, "test image", &type);
    reportedUsage = 500 * MiB;
    BufferPoolTestAccess::AgeHeapReport(*GetBufferPool(context));
    ReleaseImageMemory(context, fourth, 4 * MiB, 0);
    ReleaseImageMemory(context, fifth, 4 * MiB, 0);
    Expect(context.bufferPool->RetainedImages() == 2, "two released images under the budget were not retained");
    reportedUsage = 1000 * MiB;
    context.cacheReclaim = CountingCacheReclaim;
    cacheReclaimCalls = 0;
    const auto device = context.DeviceMemoryType(0b11u, 6 * MiB, "test buffer");
    Expect(device == 0u && mock.frees == 5 && context.bufferPool->RetainedImages() == 0, "an allocation covered by released retained image memory was placed in host memory while the reported usage had not caught up");
    Expect(cacheReclaimCalls == 0, "the texture caches were asked to release memory although released retained image memory covered the allocation");
    const auto uncovered = context.DeviceMemoryType(0b11u, 6 * MiB, "test buffer");
    Expect(uncovered == 1u && cacheReclaimCalls == 1, "with no retained image memory left, the texture caches were not asked before host placement");
}

void ImageMemoryReuse() {
    mock = MockDevice{};
    auto context = mockContext();
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.allocationSize = 4 * MiB;
    allocation.memoryTypeIndex = 0;
    std::uint32_t type = 99;
    const auto first = AllocateImageMemory(context, allocation, 1u, "test image", &type);
    Expect(type == 0 && mock.allocations == 1, "the first image allocates device memory of its type");
    ReleaseImageMemory(context, first, 4 * MiB, 0);
    Expect(mock.frees == 0 && context.bufferPool->RetainedImages() == 1, "a released device-local image allocation is retained");
    const auto again = AllocateImageMemory(context, allocation, 1u, "test image", &type);
    Expect(again == first && type == 0 && mock.allocations == 1 && context.bufferPool->RetainedImages() == 0, "the next image of the same type and size takes the retained allocation");
    auto smaller = allocation;
    smaller.allocationSize = 2 * MiB;
    const auto other = AllocateImageMemory(context, smaller, 1u, "test image", &type);
    Expect(other != again && mock.allocations == 2, "an image of another size allocates");
    ReleaseImageMemory(context, other, 2 * MiB, 0);
    ReleaseImageMemory(context, again, 4 * MiB, 0);
    auto host = allocation;
    host.memoryTypeIndex = 1;
    const auto placed = AllocateImageMemory(context, host, 2u, "test image", &type);
    Expect(type == 1 && mock.allocations == 3, "a host-visible image allocation is made");
    ReleaseImageMemory(context, placed, 4 * MiB, 1);
    Expect(mock.frees == 0 && context.bufferPool->RetainedImages() == 2 && mock.memoryBytes.contains(placed), "a host-visible image allocation is kept in its own tier when released");
    const auto unsized = AllocateImageMemory(context, smaller, 1u, "test image", &type);
    Expect(unsized == other && mock.allocations == 3 && context.bufferPool->RetainedImages() == 1, "an image of a retained size takes that allocation");
    ReleaseImageMemory(context, unsized, 0, 0);
    Expect(mock.frees == 1 && context.bufferPool->RetainedImages() == 1, "an allocation of unknown size is freed");
    std::vector<VkDeviceMemory> many;
    for (int i = 0; i < 33; ++i) many.push_back(AllocateImageMemory(context, allocation, 1u, "test image", &type));
    Expect(many.front() == again && mock.allocations == 35, "a burst takes the retained allocation first and allocates the rest");
    for (const auto memory : many) ReleaseImageMemory(context, memory, 4 * MiB, 0);
    Expect(context.bufferPool->RetainedImages() == 32 && mock.frees == 2 && !mock.memoryBytes.contains(many.front()) && mock.memoryBytes.contains(many.back()), "retained image memory is evicted least recently used under its budget");
    mock.results.push_back(VK_ERROR_OUT_OF_DEVICE_MEMORY);
    auto third = allocation;
    third.allocationSize = 3 * MiB;
    const auto recovered = AllocateImageMemory(context, third, 1u, "test image", &type);
    Expect(recovered != VK_NULL_HANDLE && mock.allocations == 36 && mock.frees == 35 && context.bufferPool->RetainedImages() == 0, "an allocation failure frees the retained image memory");
    ReleaseImageMemory(context, recovered, 3 * MiB, 0);
    Expect(mock.frees == 35 && context.bufferPool->RetainedImages() == 1, "the pool retains image memory again after a trim");
}

void RetainedImageRelease() {
    mock = MockDevice{};
    auto context = mockContext();
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.allocationSize = 4 * MiB;
    allocation.memoryTypeIndex = 0;
    std::uint32_t type = 0;
    std::vector<VkDeviceMemory> held;
    for (int i = 0; i < 3; ++i) held.push_back(AllocateImageMemory(context, allocation, 1u, "test image", &type));
    for (const auto memory : held) ReleaseImageMemory(context, memory, 4 * MiB, 0);
    Expect(mock.frees == 0 && context.bufferPool->RetainedImages() == 3, "three released image allocations are not all retained");
    Expect(context.bufferPool->ReleaseRetainedImages(6 * MiB) == 8 * MiB && mock.frees == 2 && context.bufferPool->RetainedImages() == 1 && !mock.memoryBytes.contains(held[0]) && !mock.memoryBytes.contains(held[1]) && mock.memoryBytes.contains(held[2]), "a release of 6 MiB of retained image memory did not free the two oldest 4 MiB allocations");
    Expect(context.bufferPool->ReleaseRetainedImages(64 * MiB) == 4 * MiB && mock.frees == 3 && context.bufferPool->RetainedImages() == 0, "a release larger than the retained image memory did not free all of it");
    Expect(context.bufferPool->ReleaseRetainedImages(4 * MiB) == 0 && mock.frees == 3, "a release from an empty image pool freed memory");
}

void IdleReclaimPreservesImages() {
    mock = MockDevice{};
    {
        auto context = reclaimContext();
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = 4 * MiB;
        allocation.memoryTypeIndex = 0;
        std::uint32_t type = 99;
        const auto image = AllocateImageMemory(context, allocation, 1u, "test idle image", &type);
        ReleaseImageMemory(context, image, 4 * MiB, type);
        VkBuffer buffer;
        { DeviceBuffer idle(context, 2 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT); buffer = idle.Handle(); }
        auto& pool = *context.bufferPool;
        const auto start = std::chrono::steady_clock::time_point{std::chrono::seconds(1)};
        Expect(pool.RetainedImages() == 1 && mock.liveBytes == 6 * MiB, "the mixed pool fixture was not retained");
        Expect(pool.ReclaimIdleDevice(MiB, start) == 0, "initial pressure reclaimed mixed pool memory");
        const auto next = start + std::chrono::seconds(1);
        const auto released = pool.ReclaimIdleDevice(MiB, next);
        Expect(released == 2 * MiB, "idle buffer reclaim selected image memory instead of the oldest buffer");
        if (released != 2 * MiB) return;
        Expect(!mock.liveBuffers.contains(buffer) && mock.liveBytes == 4 * MiB && pool.RetainedImages() == 1, "buffer reclaim changed image ownership or accounting");
        Expect(pool.ReclaimIdleDevice(32 * MiB, next) == 0, "an image-only pool was reclaimed as idle buffers");
        SetAllocationFailureCountdown(0);
        const auto empty = pool.ReclaimIdleDevice(32 * MiB, next);
        SetAllocationFailureCountdown(-1);
        Expect(empty == 0, "a repeated image-only scan allocated or reclaimed memory");
        const auto allocations = mock.allocations;
        const auto reused = AllocateImageMemory(context, allocation, 1u, "test idle image", &type);
        Expect(reused == image && mock.allocations == allocations && pool.RetainedImages() == 0, "the retained image was not reusable after buffer reclaim");
        ReleaseImageMemory(context, reused, 4 * MiB, type);
        Expect(pool.RetainedImages() == 1 && mock.liveBytes == 4 * MiB, "the reused image was not retained exactly once");
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty() && mock.frees == 2, "mixed pool cleanup leaked or freed an allocation twice");
}


void MemoryAccountingChecks() {
    Expect(MemoryAccounting::Enabled(), "memory accounting is not enabled");
    mock = MockDevice{};
    auto context = budgetContext();
    context.device = reinterpret_cast<VkDevice>(std::uintptr_t{101});
    const auto find = [&](VkDeviceMemory memory) {
        const auto snapshot = MemoryAccounting::Read(context.device);
        Expect(snapshot.complete, "memory accounting became incomplete");
        const auto found = std::find_if(snapshot.allocations.begin(), snapshot.allocations.end(), [&](const auto& entry) { return entry.memory == memory; });
        if (found == snapshot.allocations.end()) throw std::runtime_error("live allocation is missing from memory accounting");
        return *found;
    };
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.allocationSize = 4 * MiB;
    allocation.memoryTypeIndex = 0;
    const auto image = AllocateImageMemory(context, allocation, 3, "first image");
    const auto initial = find(image);
    Expect(initial.bytes == 4 * MiB && initial.retained == 0 && initial.heap == 0 && initial.category == "first image", "a live image is not charged to its actual heap and category");
    ReleaseImageMemory(context, image, 4 * MiB, 0);
    Expect(find(image).retained == 4 * MiB, "released image memory is not reported as retained");
    const auto reused = AllocateImageMemory(context, allocation, 3, "second image");
    const auto active = find(reused);
    Expect(reused == image && mock.allocations == 1 && active.retained == 0 && active.category == "second image", "image reuse double-counts memory or preserves its former category");
    mock.results.push_back(VK_ERROR_OUT_OF_DEVICE_MEMORY);
    const auto host = AllocateImageMemory(context, allocation, 3, "fallback image");
    Expect(find(host).heap == 1 && find(host).bytes == 4 * MiB, "host fallback was charged to the refused device heap");
    const auto count = MemoryAccounting::Read(context.device).allocations.size();
    mock.results.push_back(VK_ERROR_DEVICE_LOST);
    bool failed = false;
    try {
        AllocateImageMemory(context, allocation, 3, "failed image");
    } catch (const std::runtime_error&) {
        failed = true;
    }
    Expect(failed && MemoryAccounting::Read(context.device).allocations.size() == count, "a failed Vulkan allocation changed the live allocation count");
    ReleaseImageMemory(context, host, 4 * MiB, 1);
    Expect(MemoryAccounting::Read(context.device).allocations.size() == 2 && find(host).retained == 4 * MiB, "released host fallback memory kept for reuse was not counted as retained");
    ReleaseImageMemory(context, reused, 4 * MiB, 0);
    context.bufferPool.reset();
    Expect(MemoryAccounting::Read(context.device).allocations.empty() && mock.liveBytes == 0, "image pool destruction left accounted memory");
    {
        auto first = std::make_unique<Buffer>(context, 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        auto second = std::make_unique<Buffer>(context, 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        auto snapshot = MemoryAccounting::Read(context.device);
        Expect(snapshot.allocations.size() == 1, "slab slots were counted as independent Vulkan allocations");
        const auto slab = snapshot.allocations.front().memory;
        const auto bytes = BufferPool::SlabBlockBytes(256);
        Expect(find(slab).bytes == bytes && find(slab).retained == bytes - 512, "slab free slots were not separated from active slots");
        first.reset();
        Expect(find(slab).retained == bytes - 256, "a pooled slab buffer was not counted as retained");
        second.reset();
        Expect(find(slab).retained == bytes, "a fully retained slab still reports active bytes");
        first = std::make_unique<Buffer>(context, 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        Expect(find(slab).retained == bytes - 256 && find(slab).category == "vkAllocateMemory buffer slab", "taking a pooled slab buffer changed its block category or retained charge");
    }
    context.bufferPool.reset();
    Expect(MemoryAccounting::Read(context.device).allocations.empty() && mock.liveBytes == 0, "slab destruction left accounted memory");
    auto other = context;
    other.device = reinterpret_cast<VkDevice>(std::uintptr_t{102});
    const auto first = AllocateImageMemory(context, allocation, 3, "device one");
    const auto second = AllocateImageMemory(other, allocation, 3, "device two");
    Expect(MemoryAccounting::Read(context.device).allocations.size() == 1 && MemoryAccounting::Read(other.device).allocations.size() == 1, "device allocation ledgers were mixed");
    VkPhysicalDeviceMemoryBudgetPropertiesEXT reported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    reported.heapUsage[0] = 1500 * MiB;
    reported.heapBudget[0] = 2000 * MiB;
    reported.heapUsage[1] = 32 * MiB;
    reported.heapBudget[1] = 16000 * MiB;
    MemoryAccounting::Report(context, reported, CalculateStorageTextureBudget(context.memory, &reported, 100 * MiB, 200 * MiB));
    ReleaseImageMemory(context, first, 4 * MiB, 0);
    ReleaseImageMemory(other, second, 4 * MiB, 0);
    context.bufferPool.reset();
    other.bufferPool.reset();
    Expect(MemoryAccounting::Read(context.device).allocations.empty() && MemoryAccounting::Read(other.device).allocations.empty(), "one device's cleanup left allocations counted");
}

void MemoryAccountingBufferReuse() {
    mock = MockDevice{};
    auto context = budgetContext();
    context.device = reinterpret_cast<VkDevice>(std::uintptr_t{105});
    context.memoryProperties2 = nullptr;
    const auto find = [&](VkDeviceMemory memory) {
        const auto snapshot = MemoryAccounting::Read(context.device);
        Expect(snapshot.complete && snapshot.allocations.size() == 1, "buffer reuse changed the allocation count or made accounting incomplete");
        const auto found = std::find_if(snapshot.allocations.begin(), snapshot.allocations.end(), [&](const auto& entry) { return entry.memory == memory; });
        if (found == snapshot.allocations.end()) throw std::runtime_error("a reused buffer is missing from memory accounting");
        return *found;
    };
    for (const auto bytes : {2 * MiB, MiB + MiB / 4}) {
        const auto allocations = mock.allocations;
        VkDeviceMemory memory;
        {
            DeviceBuffer first(context, 2 * MiB, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
            memory = MemoryOf(first.Handle());
            const auto entry = find(memory);
            Expect(entry.bytes == 2 * MiB && entry.heap == 0 && entry.retained == 0 && entry.category == "vkAllocateMemory device buffer", "a new device buffer has the wrong memory charge");
        }
        Expect(find(memory).retained == 2 * MiB, "a released device buffer is not fully retained");
        {
            Buffer reused(context, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            const auto entry = find(memory);
            Expect(MemoryOf(reused.Handle()) == memory && mock.allocations == allocations + 1, "Buffer did not reuse DeviceBuffer's allocation");
            Expect(entry.bytes == 2 * MiB && entry.heap == 0 && entry.retained == 0 && entry.category == "vkAllocateMemory buffer", "Buffer reuse preserved DeviceBuffer's category or changed its memory charge");
        }
        Expect(find(memory).retained == 2 * MiB && find(memory).category == "vkAllocateMemory buffer", "a retained Buffer has the wrong category or charge");
        {
            DeviceBuffer reused(context, 2 * MiB, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
            const auto entry = find(memory);
            Expect(MemoryOf(reused.Handle()) == memory && mock.allocations == allocations + 1, "DeviceBuffer did not reuse Buffer's allocation");
            Expect(entry.bytes == 2 * MiB && entry.heap == 0 && entry.retained == 0 && entry.category == "vkAllocateMemory device buffer", "DeviceBuffer reuse preserved Buffer's category or changed its memory charge");
        }
        Expect(find(memory).retained == 2 * MiB && find(memory).category == "vkAllocateMemory device buffer", "a retained DeviceBuffer has the wrong category or charge");
        context.bufferPool.reset();
        Expect(MemoryAccounting::Read(context.device).allocations.empty() && mock.liveBytes == 0 && mock.liveBuffers.empty(), "buffer reuse cleanup left a Vulkan or ledger allocation");
    }
    if (failures == 0) std::puts("pooled buffer category changes and exact-size rebinding passed");
}

void MemoryAccountingIdleReclaim() {
    mock = MockDevice{};
    auto context = reclaimContext();
    context.device = reinterpret_cast<VkDevice>(std::uintptr_t{103});
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.allocationSize = 4 * MiB;
    allocation.memoryTypeIndex = 0;
    std::uint32_t type = 99;
    const auto image = AllocateImageMemory(context, allocation, 1u, "retained reclaim image", &type);
    ReleaseImageMemory(context, image, allocation.allocationSize, type);
    VkDeviceMemory cold;
    {
        DeviceBuffer buffer(context, 2 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        cold = MemoryOf(buffer.Handle());
    }
    {
        DeviceBuffer active(context, 8 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        const auto memory = MemoryOf(active.Handle());
        const auto before = MemoryAccounting::Read(context.device);
        const auto retained = std::find_if(before.allocations.begin(), before.allocations.end(), [&](const auto& entry) { return entry.memory == cold; });
        Expect(before.complete && before.allocations.size() == 3 && retained != before.allocations.end() && retained->bytes == 2 * MiB && retained->retained == retained->bytes, "idle device memory was not counted as retained before reclaim");
        auto& pool = *context.bufferPool;
        const auto start = std::chrono::steady_clock::time_point{std::chrono::seconds(1)};
        Expect(pool.ReclaimIdleDevice(MiB, start) == 0, "accounting reclaim skipped the idle observation interval");
        Expect(pool.ReclaimIdleDevice(MiB, start + std::chrono::seconds(1)) == 2 * MiB, "accounting reclaim did not release the idle buffer");
        const auto after = MemoryAccounting::Read(context.device);
        Expect(after.complete && after.allocations.size() == 2 && std::none_of(after.allocations.begin(), after.allocations.end(), [&](const auto& entry) { return entry.memory == cold; }), "idle reclaim left freed memory in the ledger");
        const auto keptImage = std::find_if(after.allocations.begin(), after.allocations.end(), [&](const auto& entry) { return entry.memory == image; });
        Expect(keptImage != after.allocations.end() && keptImage->bytes == 4 * MiB && keptImage->retained == keptImage->bytes, "idle reclaim changed retained image accounting");
        const auto keptBuffer = std::find_if(after.allocations.begin(), after.allocations.end(), [&](const auto& entry) { return entry.memory == memory; });
        Expect(keptBuffer != after.allocations.end() && keptBuffer->bytes == 8 * MiB && keptBuffer->retained == 0, "idle reclaim changed active buffer accounting");
        Expect(!mock.memoryBytes.contains(cold) && mock.liveBytes == 12 * MiB && pool.RetainedImages() == 1, "the reclaim ledger differs from the live Vulkan allocations");
    }
    context.bufferPool.reset();
    Expect(MemoryAccounting::Read(context.device).allocations.empty() && mock.liveBytes == 0, "reclaim fixture cleanup left accounted memory");
    if (failures == 0) std::puts("idle device reclaim allocation accounting passed");
}

void MemoryAccountingBudgetCap(bool floor = false) {
    Expect(MemoryAccounting::Enabled(), "memory accounting is not enabled");
    auto context = budgetContext();
    context.device = reinterpret_cast<VkDevice>(std::uintptr_t{floor ? 106u : 104u});
    if (floor) context.memory.memoryHeaps[0].size = 256 * MiB;
    VkPhysicalDeviceMemoryBudgetPropertiesEXT reported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    reported.heapBudget[0] = (floor ? 256 : 2048) * MiB;
    const auto snapshot = CalculateStorageTextureBudget(context.memory, &reported, 0, 0);
    Expect(snapshot.selectedBudget == (floor ? 512 : 1024) * MiB, "an unpressured storage budget did not select its ceiling");
    MemoryAccounting::Report(context, reported, snapshot);
}

void MemoryAccountingBudgetSnapshot() {
    Expect(MemoryAccounting::Enabled(), "memory accounting is not enabled");
    constexpr std::uint64_t GiB = 1ull << 30u;
    auto context = budgetContext();
    context.device = reinterpret_cast<VkDevice>(std::uintptr_t{107});
    context.memory.memoryHeapCount = 3;
    context.memory.memoryHeaps[0] = {256 * MiB, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    context.memory.memoryHeaps[1] = {32 * GiB, 0};
    context.memory.memoryHeaps[2] = {16 * GiB, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    VkPhysicalDeviceMemoryBudgetPropertiesEXT reported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    reported.heapBudget[0] = GiB;
    reported.heapBudget[1] = 32 * GiB;
    reported.heapBudget[2] = 10 * GiB;
    reported.heapUsage[2] = 8 * GiB + 512 * MiB;
    const auto snapshot = CalculateStorageTextureBudget(context.memory, &reported, GiB, 2 * GiB);
    Expect(snapshot.heap && *snapshot.heap == 2, "the budget snapshot selected a host heap or a smaller device heap");
    Expect(snapshot.sampledBytes == GiB && snapshot.storageBytes == 2 * GiB, "the budget snapshot lost its sampled or cached memory input");
    Expect(snapshot.reserved == 7936 * MiB && snapshot.available == 2304 * MiB && snapshot.ceiling == 5 * GiB && snapshot.selectedBudget == 2304 * MiB, "the budget snapshot lost the non-cache reservation, headroom or pressured selection");
    Expect(snapshot.selectedBudget == StorageTextureBudget(context.memory, &reported, GiB, 2 * GiB) && snapshot.ceiling == StorageTextureCeiling(context.memory, &reported), "scalar budget queries disagree with their diagnostic snapshot");
    MemoryAccounting::Report(context, reported, snapshot);
    const auto unavailable = CalculateStorageTextureBudget(context.memory, nullptr, GiB, 2 * GiB);
    Expect(!unavailable.heap && unavailable.ceiling == 4 * GiB && unavailable.selectedBudget == 4 * GiB && unavailable.reserved == 0 && unavailable.available == 0, "an unavailable Vulkan budget did not preserve the fallback without reported pressure terms");
    Expect(unavailable.sampledBytes == GiB && unavailable.storageBytes == 2 * GiB, "a fallback snapshot lost its cache inputs");
    reported.heapBudget[2] = 0;
    const auto zeroBudget = CalculateStorageTextureBudget(context.memory, &reported, 0, 0);
    Expect(!zeroBudget.heap && zeroBudget.selectedBudget == 4 * GiB && zeroBudget.ceiling == 4 * GiB && zeroBudget.reserved == 0 && zeroBudget.available == 0, "a zero budget for the largest heap did not use the fallback");
    auto small = context.memory;
    small.memoryHeapCount = 1;
    reported.heapBudget[0] = 256 * MiB;
    reported.heapUsage[0] = 300 * MiB;
    const auto floor = CalculateStorageTextureBudget(small, &reported, 0, 0);
    Expect(floor.heap && *floor.heap == 0 && floor.reserved == 332 * MiB && floor.available == 0 && floor.ceiling == 512 * MiB && floor.selectedBudget == 512 * MiB, "a heap over its budget lost saturating availability or the shared ceiling and selection floor");
    if (failures == 0) std::puts("storage budget snapshots preserve pressure, fallbacks and the floor");
}

void TableFill() {
    mock = MockDevice{};
    mock.anyName = true;
    const auto context = mockContext();
    DeviceFunctions filled{};
    FillDeviceFunctions(context, filled);
    mock.anyName = false;
    const std::array<std::pair<bool, const char*>, 8> entries{{
        {filled.createBuffer == mockCreateBuffer, "vkCreateBuffer"},
        {filled.destroyBuffer == mockDestroyBuffer, "vkDestroyBuffer"},
        {filled.getBufferMemoryRequirements == mockGetBufferMemoryRequirements, "vkGetBufferMemoryRequirements"},
        {filled.bindBufferMemory == mockBindBufferMemory, "vkBindBufferMemory"},
        {filled.allocateMemory == mockAllocateMemory, "vkAllocateMemory"},
        {filled.freeMemory == mockFreeMemory, "vkFreeMemory"},
        {filled.mapMemory == mockMapMemory, "vkMapMemory"},
        {filled.unmapMemory == mockUnmapMemory, "vkUnmapMemory"},
    }};
    for (const auto& [same, name] : entries) Expect(same, std::string("the device function table's member for ") + name + " was not filled from that name");
}

void TableLookups() {
    mock = MockDevice{};
    auto context = mockContext();
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    std::size_t round = 0;
    const auto cycle = [&](const Context& owner) {
        ++round;
        for (const std::size_t size : {std::size_t{200}, std::size_t{300}}) {
            Buffer host(owner, size + round * 8, usage);
            DeviceBuffer device(owner, (size + round * 8) * 1024, usage);
        }
    };
    cycle(context);
    const auto untabled = mock.lookups;
    cycle(context);
    Expect(mock.lookups > untabled, "a buffer cycle of new sizes without a device function table looked nothing up by name, so the tabled count proves nothing");
    DeviceFunctions table{};
    table.createBuffer = mockCreateBuffer;
    table.destroyBuffer = mockDestroyBuffer;
    table.getBufferMemoryRequirements = mockGetBufferMemoryRequirements;
    table.bindBufferMemory = mockBindBufferMemory;
    table.allocateMemory = mockAllocateMemory;
    table.freeMemory = mockFreeMemory;
    table.mapMemory = mockMapMemory;
    table.unmapMemory = mockUnmapMemory;
    auto tabled = context;
    tabled.functions = &table;
    cycle(tabled);
    const auto before = mock.lookups;
    cycle(tabled);
    Expect(mock.lookups == before, "a host and a device buffer cycle of new sizes looked up " + std::to_string(mock.lookups - before) + " Vulkan functions by name while the device's function table holds them");
}

VkDeviceSize FloorFromEnvironment() {
    const char* value = std::getenv("APS5_POOL_RETAINED_FLOOR_MIB");
    return static_cast<VkDeviceSize>(value != nullptr ? std::clamp<long long>(std::strtoll(value, nullptr, 10), 0, 1LL << 30) : 128) * MiB;
}

VkDeviceSize KeptAboveFloor(VkDeviceSize floor, VkDeviceSize slot, VkDeviceSize total) {
    return std::min(total, (floor + slot - 1) / slot * slot);
}

void RetainedFloorReclaim() {
    mock = MockDevice{};
    const auto floor = FloorFromEnvironment();
    {
        auto context = reclaimContext();
        std::vector<std::unique_ptr<DeviceBuffer>> live;
        for (int i = 0; i < 6; ++i) live.push_back(std::make_unique<DeviceBuffer>(context, 2 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
        std::vector<VkBuffer> idle;
        for (auto& buffer : live) {
            idle.push_back(buffer->Handle());
            buffer.reset();
        }
        auto& pool = *context.bufferPool;
        const auto start = std::chrono::steady_clock::time_point{std::chrono::seconds(1)};
        Expect(pool.ReclaimIdleDevice(64 * MiB, start) == 0, "the first pressure observation reclaimed a buffer");
        const auto kept = KeptAboveFloor(floor, 2 * MiB, 12 * MiB);
        const auto released = pool.ReclaimIdleDevice(64 * MiB, start + std::chrono::seconds(1));
        Expect(released == 12 * MiB - kept, "pressure released " + std::to_string(released / MiB) + " MiB of 12 MiB idle device buffers with a floor of " + std::to_string(floor / MiB) + " MiB");
        Expect(mock.liveBytes == kept, "the device tier kept " + std::to_string(mock.liveBytes / MiB) + " MiB instead of " + std::to_string(kept / MiB) + " MiB");
        const auto freed = static_cast<std::size_t>((12 * MiB - kept) / (2 * MiB));
        for (std::size_t index = 0; index < idle.size(); ++index) Expect(mock.liveBuffers.contains(idle[index]) == (index >= freed), "pressure released a newer buffer before an older one");
        Expect(pool.ReclaimIdleDevice(64 * MiB, start + std::chrono::seconds(2)) == 0, "a later pressure release went below the floor");
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "the floor case leaked an allocation");
}

void RetainedFloorCheckoutDuringReclaim() {
    mock = MockDevice{};
    const auto floor = FloorFromEnvironment();
    {
        auto context = reclaimContext();
        std::vector<std::unique_ptr<DeviceBuffer>> live;
        for (int i = 0; i < 6; ++i) live.push_back(std::make_unique<DeviceBuffer>(context, 2 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
        for (auto& buffer : live) buffer.reset();
        std::unique_ptr<DeviceBuffer> taken;
        mock.freeing = [&] { taken = std::make_unique<DeviceBuffer>(context, 2 * MiB, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT); };
        auto& pool = *context.bufferPool;
        const auto start = std::chrono::steady_clock::time_point{std::chrono::seconds(1)};
        pool.ReclaimIdleDevice(64 * MiB, start);
        pool.ReclaimIdleDevice(64 * MiB, start + std::chrono::seconds(1));
        const auto idle = mock.liveBytes - (taken ? 2 * MiB : 0);
        const auto kept = KeptAboveFloor(floor, 2 * MiB, taken ? 8 * MiB : 12 * MiB);
        Expect(idle == kept, "a checkout during pressure reclaim left " + std::to_string(idle / MiB) + " MiB idle instead of " + std::to_string(kept / MiB) + " MiB");
        mock.freeing = nullptr;
    }
    Expect(mock.liveBytes == 0 && mock.liveBuffers.empty(), "the checkout case leaked an allocation");
}

void RetainedFloorOverBudget() {
    mock = MockDevice{};
    const auto floor = FloorFromEnvironment();
    auto context = budgetContext();
    reportedBudget = 1000 * MiB;
    reportedUsage = 500 * MiB;
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.allocationSize = 4 * MiB;
    allocation.memoryTypeIndex = 0;
    std::uint32_t type = 0;
    std::vector<VkDeviceMemory> held;
    for (int i = 0; i < 3; ++i) held.push_back(AllocateImageMemory(context, allocation, 1u, "test image", &type));
    for (const auto memory : held) ReleaseImageMemory(context, memory, 4 * MiB, 0);
    Expect(context.bufferPool->RetainedImages() == 3, "image memory is retained while the heap is under its reported budget");
    reportedUsage = 1100 * MiB;
    BufferPoolTestAccess::AgeHeapReport(*GetBufferPool(context));
    const auto reused = AllocateImageMemory(context, allocation, 1u, "test image", &type);
    ReleaseImageMemory(context, reused, 4 * MiB, 0);
    const auto kept = KeptAboveFloor(floor, 4 * MiB, 8 * MiB);
    Expect(context.bufferPool->RetainedImages() == kept / (4 * MiB) && mock.frees == 3 - kept / (4 * MiB), "over its heap budget the pool kept " + std::to_string(context.bufferPool->RetainedImages()) + " retained images with a floor of " + std::to_string(floor / MiB) + " MiB");
    reportedUsage = 500 * MiB;
}

void ReleaseHysteresisReuse() {
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    mock = MockDevice{};
    {
        auto context = mockContext();
        std::vector<std::unique_ptr<DeviceBuffer>> live;
        for (int i = 0; i < 4; ++i) live.push_back(std::make_unique<DeviceBuffer>(context, 24 * MiB, usage));
        for (auto& buffer : live) buffer.reset();
        Expect(mock.frees == 0 && mock.liveBytes == 96 * MiB, "device buffers released within the hysteresis were freed over the 64 MiB tier budget (" + std::to_string(mock.frees) + " frees)");
        const auto allocations = mock.allocations;
        for (auto& buffer : live) buffer = std::make_unique<DeviceBuffer>(context, 24 * MiB, usage);
        Expect(mock.allocations == allocations, "a request within the hysteresis allocated instead of reusing a released buffer");
        live.push_back(std::make_unique<DeviceBuffer>(context, 24 * MiB, usage));
        live.push_back(std::make_unique<DeviceBuffer>(context, 24 * MiB, usage));
        for (auto& buffer : live) buffer.reset();
        Expect(mock.frees != 0 && mock.liveBytes <= 128 * MiB, "the hysteresis kept " + std::to_string(mock.liveBytes / MiB) + " MiB, over twice the 64 MiB tier budget");
    }
    mock = MockDevice{};
    {
        auto context = budgetContext();
        reportedBudget = 1000 * MiB;
        reportedUsage = 500 * MiB;
        std::vector<std::unique_ptr<DeviceBuffer>> live;
        for (int i = 0; i < 4; ++i) live.push_back(std::make_unique<DeviceBuffer>(context, 24 * MiB, usage));
        reportedUsage = 1100 * MiB;
        BufferPoolTestAccess::AgeHeapReport(*GetBufferPool(context));
        for (auto& buffer : live) buffer.reset();
        Expect(mock.frees != 0 && mock.liveBytes <= 64 * MiB, "the hysteresis kept device buffers over the tier budget while the heap is over its reported budget");
        reportedUsage = 500 * MiB;
    }
    mock = MockDevice{};
    {
        auto context = budgetContext();
        reportedBudget = 1620 * MiB;
        reportedUsage = 500 * MiB;
        std::vector<std::unique_ptr<DeviceBuffer>> live;
        for (int i = 0; i < 2; ++i) live.push_back(std::make_unique<DeviceBuffer>(context, 24 * MiB, usage));
        reportedUsage = 1600 * MiB;
        BufferPoolTestAccess::AgeHeapReport(*GetBufferPool(context));
        live.push_back(std::make_unique<DeviceBuffer>(context, 24 * MiB, usage));
        Expect(mock.memoryTypes.at(MemoryOf(live.back()->Handle())) == 1, "the buffer over the device heap headroom was not host placed");
        reportedUsage = 1700 * MiB;
        BufferPoolTestAccess::AgeHeapReport(*GetBufferPool(context));
        for (auto& buffer : live) buffer.reset();
        Expect(mock.frees == 1 && mock.liveBytes == 48 * MiB, "returning a host placed buffer kept device buffers over the tier budget while their heap is over its reported budget");
        reportedUsage = 500 * MiB;
    }
}

void ReleaseHysteresisExpiry() {
    constexpr auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    mock = MockDevice{};
    auto context = mockContext();
    std::vector<std::unique_ptr<DeviceBuffer>> live;
    for (int i = 0; i < 4; ++i) live.push_back(std::make_unique<DeviceBuffer>(context, 24 * MiB, usage));
    for (auto& buffer : live) buffer.reset();
    Expect(mock.frees == 0 && mock.liveBytes == 96 * MiB, "device buffers released within the hysteresis were freed over the tier budget");
    BufferPoolTestAccess::AgeDeviceBuffers(*GetBufferPool(context));
    { DeviceBuffer larger(context, 48 * MiB, usage); }
    Expect(mock.frees == 4 && mock.liveBytes == 48 * MiB, "buffers idle past the hysteresis stayed over the tier budget (" + std::to_string(mock.liveBytes / MiB) + " MiB retained)");
}

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--memory-accounting") {
            MemoryAccountingChecks();
            MemoryAccountingBufferReuse();
            MemoryAccountingIdleReclaim();
            return failures == 0 ? 0 : 1;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--memory-accounting-budget-cap") {
            MemoryAccountingBudgetCap();
            return failures == 0 ? 0 : 1;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--memory-accounting-budget-floor") {
            MemoryAccountingBudgetCap(true);
            return failures == 0 ? 0 : 1;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--memory-accounting-budget-snapshot") {
            MemoryAccountingBudgetSnapshot();
            return failures == 0 ? 0 : 1;
        }
                if (argc == 2 && std::string_view(argv[1]) == "--retained-floor") {
            RetainedFloorReclaim();
            RetainedFloorCheckoutDuringReclaim();
            RetainedFloorOverBudget();
            return failures == 0 ? 0 : 1;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--release-hysteresis") {
            ReleaseHysteresisReuse();
            return failures == 0 ? 0 : 1;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--release-hysteresis-expiry") {
            ReleaseHysteresisExpiry();
            return failures == 0 ? 0 : 1;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--host-image-budget") {
            HostImageBudget();
            return failures == 0 ? 0 : 1;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--host-image-no-staging") {
            HostImageWithoutStaging();
            return failures == 0 ? 0 : 1;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--small-device-retention") {
            SmallDeviceRetention();
            if (std::getenv("APS5_STAGING_POOL_MIB") == nullptr) {
                IdleDeviceReclaim();
                IdleReclaimPreservesWorkingSet();
            }
            return failures == 0 ? 0 : 1;
        }
        if (argc == 2) {
            const bool host = std::strcmp(argv[1], "--slab-return-host") == 0;
            Expect(host || std::strcmp(argv[1], "--slab-return-device") == 0, "unknown slab return test mode");
            AgcDriver::Tests::SlabReturnWithoutAllocation(mockContext(), host ? 1u : 0u);
            Expect(mock.liveBytes == 0, "slab return test leaked memory");
            return failures == 0 ? 0 : 1;
        }
        AgcDriver::Tests::SlabReturnWithoutAllocation(mockContext(), 0);
        AgcDriver::Tests::SlabReturnWithoutAllocation(mockContext(), 1);
        Expect(mock.liveBytes == 0, "slab return test leaked memory");
        SizeClassesAndDirections();
        LargerClass();
        ExactSizeReuse();
        AddressedBuffersEndOnWords();
        HostImageReuse();
        TableFill();
        TableLookups();
        KeptUntilFence();
        SmallDeviceRetention();
        SmallDeviceOwnTier();
        Budget();
        AddressAndHostClasses();
        SmallDeviceClasses();
        SlabMetadataFailure();
        SlabMapFailure();
        DeviceBindingFailures();
        Slabs();
        for (const auto result : {VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_OUT_OF_HOST_MEMORY}) {
            AllocationRecovery(result, false);
            AllocationRecovery(result, true);
            AllocationFailure(result, result, true);
            AllocationFailure(result, result, false);
        }
        SlabAllocationRecovery();
        ReclaimSlabs();
        AllocationFailure(VK_ERROR_DEVICE_LOST, VK_ERROR_DEVICE_LOST, true);
        AllocationFailure(VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_DEVICE_LOST, true);
        AllocationFailureReportsHeapBudgets();
        SuccessfulAllocationKeepsPool();
        IdleDeviceReclaim();
        IdleReclaimPreservesWorkingSet();
        IdleReclaimSelectsHeap();
        IdleReclaimRetriesLargerTarget();
        IdleReclaimPreservesImages();
        PartialSlabDoesNotRetry();
        CacheReclaimRecovery();
        AllocationLimitReleasesOldestIdle();
        RecoveryPauseAfterRefusal();
        HostRefusalDuringRecoveryPause();
        HostSideFailureDuringRecoveryPause();
        CacheReclaimAfterHostRefusalDuringRecoveryPause();
        NoHostTypeDuringRecoveryPause();
        ImageCacheReclaim();
        ImageMemoryReuse();
        RetainedImageRelease();
        ImageMemoryReclaim();
        RenderTargetMemoryReuse();
        ImageMemoryOverBudget();
        RetainedImagesReleasedBeforeHostPlacement();
        HostPlacement();
        HostSlotBeforeCacheRelease();
        RefusedDevicePlacement();
        SpillStaysInAcceptedTypes();
        SpilledBufferReportsItsActualMemoryType();
        SpilledSlabsShareOneBlock();
        SpilledSlabHeapTrimSelectsActualType();
        SpillDestinationReclaimsEmptyHostSlab();
        DeviceRefusalKeepsHostSlots();
        DeviceRefusalRetriesAfterKeepingHostSlots();
        DeviceRefusalKeepsHostSlabBlock();
        DeviceRefusalKeepsHostImageMemory();
        HostRefusalAfterDeviceRefusal();
        HostRefusalAfterCacheRelease();
        HostRefusalAfterPooledCacheRelease();
        BufferDevicePlacement();
        IdleReclaimSkipsHostPlaced();
        StagingHeadroom();
        HeadroomSpillKeepsReserve();
        BothHeapsOverBudget();
        AttachmentReclaim();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAIL: %s\n", error.what());
        return 1;
    }
    if (failures != 0) return 1;
    std::puts("buffer pool tests passed");
    return 0;
}
