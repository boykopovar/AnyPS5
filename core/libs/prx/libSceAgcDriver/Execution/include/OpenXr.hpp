#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_OPENXR_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_OPENXR_HPP

#include <vulkan/vulkan.h>
#include "prx/libSceAgcDriver/Execution/include/OpenXrSession.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace AgcDriver::OpenXr {

struct SessionVulkan {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    std::uint32_t queueFamily = 0;
    std::uint32_t queueIndex = 0;
    PFN_vkGetInstanceProcAddr instanceProc = nullptr;
};

bool Requested();

bool Prepare();
bool Prepared();
void Disable(const char* reason);
bool SessionActive();

std::uint32_t MinimumVulkanVersion();
std::vector<std::string> InstanceExtensions();
std::vector<std::string> DeviceExtensions();
VkPhysicalDevice PreferredPhysicalDevice(VkInstance instance);

bool StartSession(const SessionVulkan& vulkan);
void EndSession(VkDevice device);
void Shutdown();

}

#endif
