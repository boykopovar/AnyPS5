#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_READTRAPSOVERHOSTPOINTERIMPORTS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_READTRAPSOVERHOSTPOINTERIMPORTS_HPP

#include <vulkan/vulkan.h>

namespace AgcDriver {

inline bool ReadTrapsOverHostPointerImportsUsable(VkDriverId driver) {
#ifdef _WIN32
    return driver == VK_DRIVER_ID_NVIDIA_PROPRIETARY || driver == VK_DRIVER_ID_AMD_PROPRIETARY;
#else
    return driver == VK_DRIVER_ID_NVIDIA_PROPRIETARY;
#endif
}

}

#endif
