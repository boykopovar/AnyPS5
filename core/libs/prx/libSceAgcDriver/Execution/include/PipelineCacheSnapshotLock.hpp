#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PIPELINECACHESNAPSHOTLOCK_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PIPELINECACHESNAPSHOTLOCK_HPP

#include <vulkan/vulkan.h>

namespace AgcDriver {

inline bool PipelineCacheSnapshotsExcludeCreation(VkDriverId driver) {
    return driver == VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS;
}

}

#endif
