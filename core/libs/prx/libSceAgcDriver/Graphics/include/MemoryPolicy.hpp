#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_MEMORYPOLICY_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_MEMORYPOLICY_HPP

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <optional>
#include <system_error>
#include <vulkan/vulkan.h>

namespace AgcDriver::Graphics {

enum class MemoryDeviceClass : std::uint8_t {
    Integrated,
    DiscreteResizableBar,
    Discrete,
    NvidiaWindows,
    Other,
};

struct MemoryDevice {
    VkDriverId driver{};
    VkPhysicalDeviceType type = VK_PHYSICAL_DEVICE_TYPE_OTHER;
    bool windows = false;
    bool hostPointerImport = false;
    bool dmaBufImport = false;
    VkPhysicalDeviceMemoryProperties memory{};
};

struct MemoryPolicy {
    MemoryDeviceClass deviceClass = MemoryDeviceClass::Other;
    bool drawInputsInPlace = true;
    std::size_t drawInputsInPlaceBelow = 0;
    bool readTrapsOverHostPointerImports = false;
    std::uint64_t writtenShadowMin = std::uint64_t{16} << 10u;
    std::uint64_t writtenShadowMax = std::uint64_t{2} << 20u;
    std::uint64_t sweptShadowMax = std::uint64_t{16} << 20u;
    std::uint64_t residentBudget = std::uint64_t{256} << 20u;
    bool stridedWritesSwept = false;
    bool residentOnlyStaging = false;
    bool stagingPoolInSystemMemory = false;
    bool importableGds = false;
};

using EnvironmentLookup = const char* (*)(const char*);

inline const char* ProcessEnvironment(const char* name) {
    return std::getenv(name);
}

inline const char* Name(MemoryDeviceClass deviceClass) {
    switch (deviceClass) {
        case MemoryDeviceClass::Integrated: return "integrated";
        case MemoryDeviceClass::DiscreteResizableBar: return "discrete with resizable BAR";
        case MemoryDeviceClass::Discrete: return "discrete";
        case MemoryDeviceClass::NvidiaWindows: return "NVIDIA on Windows";
        case MemoryDeviceClass::Other: return "other";
    }
    return "other";
}

inline bool Discrete(MemoryDeviceClass deviceClass) {
    return deviceClass == MemoryDeviceClass::DiscreteResizableBar || deviceClass == MemoryDeviceClass::Discrete || deviceClass == MemoryDeviceClass::NvidiaWindows;
}

inline bool HostVisibleDeviceLocalHeapIsLargest(const VkPhysicalDeviceMemoryProperties& memory) {
    std::optional<std::uint32_t> largest;
    for (std::uint32_t heap = 0; heap < std::min<std::uint32_t>(memory.memoryHeapCount, VK_MAX_MEMORY_HEAPS); ++heap) {
        if ((memory.memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0 && (!largest || memory.memoryHeaps[heap].size > memory.memoryHeaps[*largest].size)) largest = heap;
    }
    if (!largest) return false;
    constexpr VkMemoryPropertyFlags mapped = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    for (std::uint32_t type = 0; type < std::min<std::uint32_t>(memory.memoryTypeCount, VK_MAX_MEMORY_TYPES); ++type) {
        if (memory.memoryTypes[type].heapIndex == *largest && (memory.memoryTypes[type].propertyFlags & mapped) == mapped) return true;
    }
    return false;
}

inline MemoryDeviceClass ClassifyMemoryDevice(const MemoryDevice& device) {
    if (device.type == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) return MemoryDeviceClass::Integrated;
    if (device.type != VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) return MemoryDeviceClass::Other;
    if (device.windows && device.driver == VK_DRIVER_ID_NVIDIA_PROPRIETARY) return MemoryDeviceClass::NvidiaWindows;
    return HostVisibleDeviceLocalHeapIsLargest(device.memory) ? MemoryDeviceClass::DiscreteResizableBar : MemoryDeviceClass::Discrete;
}

inline bool DrawInputsCopiedByDriver(const MemoryDevice& device) {
    if (device.driver == VK_DRIVER_ID_NVIDIA_PROPRIETARY) return true;
    return device.windows && device.driver == VK_DRIVER_ID_AMD_PROPRIETARY && device.type == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
}

inline bool ReadTrapsOverHostPointerImportsUsable(const MemoryDevice& device) {
    if (device.driver == VK_DRIVER_ID_NVIDIA_PROPRIETARY) return true;
    return device.windows && device.driver == VK_DRIVER_ID_AMD_PROPRIETARY;
}

inline std::optional<std::uint64_t> ResidentBudgetSetting(const char* text) {
    if (text == nullptr) return std::nullopt;
    const auto* end = text + std::strlen(text);
    std::uint64_t mebibytes = 0;
    const auto [last, error] = std::from_chars(text, end, mebibytes);
    if (error != std::errc{} || last != end || mebibytes == 0 || mebibytes > (std::numeric_limits<std::uint64_t>::max() >> 20u)) return std::nullopt;
    return mebibytes << 20u;
}

inline MemoryPolicy ChooseMemoryPolicy(const MemoryDevice& device, EnvironmentLookup getenv = ProcessEnvironment) {
    MemoryPolicy policy;
    policy.deviceClass = ClassifyMemoryDevice(device);
    const bool integrated = policy.deviceClass == MemoryDeviceClass::Integrated;
    const bool discrete = Discrete(policy.deviceClass);
    if (device.hostPointerImport || device.dmaBufImport) {
        const bool copied = DrawInputsCopiedByDriver(device);
        const bool noneInPlace = getenv("APS5_NO_DRAW_INPUTS_IN_PLACE") != nullptr;
        const char* below = getenv("APS5_DRAW_INPUTS_IN_PLACE_BELOW");
        policy.drawInputsInPlace = !noneInPlace && (getenv("APS5_DRAW_INPUTS_IN_PLACE") != nullptr || !copied);
        policy.drawInputsInPlaceBelow = noneInPlace ? 0 : below != nullptr ? static_cast<std::size_t>(std::strtoull(below, nullptr, 10)) : copied ? 1024 : 0;
        policy.readTrapsOverHostPointerImports = ReadTrapsOverHostPointerImportsUsable(device);
    }
    const char* writtenMinKib = getenv("APS5_WRITTEN_SHADOW_MIN_KIB");
    policy.writtenShadowMin = writtenMinKib != nullptr ? std::uint64_t{std::strtoull(writtenMinKib, nullptr, 10)} << 10u : discrete ? std::uint64_t{1} << 10u : std::uint64_t{16} << 10u;
    const char* writtenKib = getenv("APS5_WRITTEN_SHADOW_MAX_KIB");
    const std::uint64_t writtenSetting = writtenKib != nullptr ? std::strtoull(writtenKib, nullptr, 10) << 10u : 0;
    policy.writtenShadowMax = writtenSetting != 0 ? writtenSetting : discrete ? std::uint64_t{8} << 20u : std::uint64_t{2} << 20u;
    policy.sweptShadowMax = std::max(policy.writtenShadowMax, discrete ? std::uint64_t{256} << 20u : std::uint64_t{16} << 20u);
    policy.residentBudget = ResidentBudgetSetting(getenv("APS5_RESIDENT_BUDGET_MIB")).value_or(policy.residentBudget);
    policy.stridedWritesSwept = discrete;
    policy.residentOnlyStaging = discrete;
    policy.stagingPoolInSystemMemory = integrated;
    policy.importableGds = device.hostPointerImport && integrated;
    return policy;
}

}

#endif
