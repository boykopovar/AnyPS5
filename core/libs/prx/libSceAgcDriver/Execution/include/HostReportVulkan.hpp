#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_HOSTREPORTVULKAN_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_HOSTREPORTVULKAN_HPP

#include "prx/libSceAgcDriver/Execution/include/HostReport.hpp"
#include <vulkan/vulkan.h>
#include <span>
#include <string>
#include <vector>

namespace AgcDriver {

struct HostGpuQuery {
    PFN_vkGetInstanceProcAddr instanceProc = nullptr;
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    bool presentation = false;
    std::uint32_t subgroupSize = 0;
    std::span<const VkExtensionProperties> extensions;
    std::vector<std::string> candidates;
    const char* requestedPresentMode = nullptr;
    bool hostImportsAllowed = true;
};

inline bool DmaBufImportUsable(VkDriverId driver, bool fdExtension, bool dmaBufExtension) {
#ifdef _WIN32
    static_cast<void>(driver);
    static_cast<void>(fdExtension);
    static_cast<void>(dmaBufExtension);
    return false;
#else
    return driver != VK_DRIVER_ID_NVIDIA_PROPRIETARY && fdExtension && dmaBufExtension;
#endif
}

HostGpuFacts CollectHostGpuFacts(const HostGpuQuery& query);

}

#endif
