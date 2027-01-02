#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_MEMORYBUDGET_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_MEMORYBUDGET_HPP

#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>
#include <cstdint>

namespace AgcDriver::Graphics {

struct DeviceLocalBudgetCap {
    std::uint64_t bytes = 0;
    bool invalid = false;
};

DeviceLocalBudgetCap ParseDeviceLocalBudgetCap(const char* text);
std::uint64_t DeviceLocalBudgetCapBytes();
void CapDeviceLocalBudget(const VkPhysicalDeviceMemoryProperties& memory, VkPhysicalDeviceMemoryBudgetPropertiesEXT& reported, std::uint64_t cap);
VkPhysicalDeviceMemoryProperties CappedDeviceLocalHeaps(const VkPhysicalDeviceMemoryProperties& memory, std::uint64_t cap = DeviceLocalBudgetCapBytes());
VkPhysicalDeviceMemoryBudgetPropertiesEXT ReadMemoryBudget(PFN_vkGetPhysicalDeviceMemoryProperties2 query, VkPhysicalDevice physical, const VkPhysicalDeviceMemoryProperties& memory, std::uint64_t cap = DeviceLocalBudgetCapBytes());

}

#endif
