#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_MESHWORKGROUPLIMITS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_MESHWORKGROUPLIMITS_HPP

#include <algorithm>
#include <vulkan/vulkan.h>

namespace AgcDriver {

inline void ApplyMeshWorkGroupLimits(VkPhysicalDeviceMeshShaderPropertiesEXT& limits, VkDriverId driver) {
    if (driver == VK_DRIVER_ID_AMD_PROPRIETARY || driver == VK_DRIVER_ID_AMD_OPEN_SOURCE) {
        limits.maxMeshWorkGroupCount[0] = std::min(limits.maxMeshWorkGroupCount[0], 65535u);
    }
}

}

#endif
