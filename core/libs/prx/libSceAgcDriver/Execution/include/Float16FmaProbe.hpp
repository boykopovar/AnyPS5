#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_FLOAT16FMAPROBE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_FLOAT16FMAPROBE_HPP

#include "Recompiler.hpp"

#include <array>
#include <cstdint>

namespace AgcDriver {

class VulkanDevice;

inline constexpr std::uint32_t Float16FmaProbeThreads = 512;

struct Float16FmaProbeResult {
    std::uint32_t mismatches = 0;
    std::uint32_t compared = 0;
};

constexpr std::uint32_t Float16FmaTieTriples = 4096;
std::array<std::uint32_t, 3> Float16FmaTieTriple(std::uint32_t index);
Float16FmaProbeResult ProbeFloat16FusedFma(VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target);

}

#endif
