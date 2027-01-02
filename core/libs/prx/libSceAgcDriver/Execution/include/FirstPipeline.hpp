#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_FIRSTPIPELINE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_FIRSTPIPELINE_HPP

#include <cstdint>
#include <vulkan/vulkan.h>

namespace AgcDriver {

VkResult BuildFirstPipelineAlone(VkDevice device, PFN_vkGetDeviceProcAddr deviceProc, std::uint64_t unique) noexcept;

}

#endif
