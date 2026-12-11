#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_MULTISAMPLESTENCILDEPTHCOPY_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_MULTISAMPLESTENCILDEPTHCOPY_HPP

#include <cstdint>
#include <vulkan/vulkan.h>

namespace AgcDriver {

inline bool MultisampleStencilDepthCopyUsable(VkDriverId driver, std::uint32_t driverVersion) {
    return driver != VK_DRIVER_ID_MESA_LLVMPIPE || driverVersion >= VK_MAKE_API_VERSION(0, 26, 2, 6);
}

}

#endif
