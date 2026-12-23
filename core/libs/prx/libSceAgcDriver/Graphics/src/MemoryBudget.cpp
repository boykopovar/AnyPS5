#include "prx/libSceAgcDriver/Graphics/include/MemoryBudget.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <optional>

namespace AgcDriver::Graphics {

DeviceLocalBudgetCap ParseDeviceLocalBudgetCap(const char* text) {
    if (text == nullptr || *text == '\0') return {};
    constexpr auto Largest = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t mebibytes = 0;
    bool saturated = false;
    for (const char* digit = text; *digit != '\0'; ++digit) {
        if (*digit < '0' || *digit > '9') return {0, true};
        const auto value = static_cast<std::uint64_t>(*digit - '0');
        if (mebibytes > (Largest - value) / 10u) {
            saturated = true;
        } else {
            mebibytes = mebibytes * 10u + value;
        }
    }
    if (saturated || mebibytes > Largest >> 20u) return {Largest, false};
    return {mebibytes << 20u, false};
}

std::uint64_t DeviceLocalBudgetCapBytes() {
    static const std::uint64_t bytes = [] {
        const char* text = std::getenv("APS5_DEVICE_LOCAL_BUDGET_MIB");
        const auto cap = ParseDeviceLocalBudgetCap(text);
        if (cap.invalid) std::fprintf(stderr, "[gpu] APS5_DEVICE_LOCAL_BUDGET_MIB=%s is not a whole number of MiB; the device-local budget is not capped\n", text);
        return cap.bytes;
    }();
    return bytes;
}

void CapDeviceLocalBudget(const VkPhysicalDeviceMemoryProperties& memory, VkPhysicalDeviceMemoryBudgetPropertiesEXT& reported, std::uint64_t cap) {
    if (cap == 0) return;
    for (std::uint32_t heap = 0; heap < std::min<std::uint32_t>(memory.memoryHeapCount, VK_MAX_MEMORY_HEAPS); ++heap) {
        if ((memory.memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) == 0) continue;
        if (reported.heapBudget[heap] != 0) {
            reported.heapBudget[heap] = std::min<VkDeviceSize>(reported.heapBudget[heap], cap);
        } else if (memory.memoryHeaps[heap].size > cap) {
            reported.heapBudget[heap] = cap;
        }
    }
}

VkPhysicalDeviceMemoryProperties CappedDeviceLocalHeaps(const VkPhysicalDeviceMemoryProperties& memory, std::uint64_t cap) {
    auto capped = memory;
    if (cap == 0) return capped;
    const auto count = std::min<std::uint32_t>(capped.memoryHeapCount, VK_MAX_MEMORY_HEAPS);
    const auto deviceLocal = [&](std::uint32_t heap) { return (memory.memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0; };
    std::optional<std::uint32_t> largest;
    for (std::uint32_t heap = 0; heap < count; ++heap) {
        if (deviceLocal(heap) && (!largest || memory.memoryHeaps[heap].size > memory.memoryHeaps[*largest].size)) largest = heap;
    }
    for (std::uint32_t heap = 0; heap < count; ++heap) {
        if (deviceLocal(heap)) capped.memoryHeaps[heap].size = std::min<VkDeviceSize>(capped.memoryHeaps[heap].size, cap);
    }
    if (largest) {
        const auto top = capped.memoryHeaps[*largest].size;
        for (std::uint32_t heap = 0; heap < *largest; ++heap) {
            if (deviceLocal(heap) && top != 0 && capped.memoryHeaps[heap].size >= top) capped.memoryHeaps[heap].size = top - 1u;
        }
    }
    return capped;
}

VkPhysicalDeviceMemoryBudgetPropertiesEXT ReadMemoryBudget(PFN_vkGetPhysicalDeviceMemoryProperties2 query, VkPhysicalDevice physical, const VkPhysicalDeviceMemoryProperties& memory, std::uint64_t cap) {
    VkPhysicalDeviceMemoryBudgetPropertiesEXT reported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, &reported};
    query(physical, &properties);
    CapDeviceLocalBudget(memory, reported, cap);
    return reported;
}

}
