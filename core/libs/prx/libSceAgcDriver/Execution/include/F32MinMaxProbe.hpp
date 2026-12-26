#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_F32MINMAXPROBE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_F32MINMAXPROBE_HPP

#include "Recompiler.hpp"

#include <cstdint>

namespace AgcDriver {

class VulkanDevice;

inline constexpr std::uint32_t F32MinMaxProbeThreads = 256;

struct F32MinMaxProbeResult {
    std::uint32_t mismatches = 0;
    std::uint32_t compared = 0;
};

F32MinMaxProbeResult ProbeF32MinMax(VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target);

}

#endif
