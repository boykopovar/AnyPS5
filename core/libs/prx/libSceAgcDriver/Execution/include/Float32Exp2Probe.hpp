#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_FLOAT32EXP2PROBE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_FLOAT32EXP2PROBE_HPP

#include "Recompiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include <cstdint>

namespace AgcDriver {

class VulkanDevice;

inline constexpr std::uint64_t Float32Exp2ProbeTimeoutNanos = 10'000'000'000;

struct Float32Exp2ProbeResult {
    std::uint32_t mismatches = 0;
    std::uint32_t compared = 0;
    bool timedOut = false;
};

Float32Exp2ProbeResult ProbeFloat32HostExp2(VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, bool host, std::uint64_t timeoutNanos = Float32Exp2ProbeTimeoutNanos);
bool WaitForFloat32Exp2Probe(const Graphics::Context& context, VkFence fence, std::uint64_t timeoutNanos);

}

#endif
