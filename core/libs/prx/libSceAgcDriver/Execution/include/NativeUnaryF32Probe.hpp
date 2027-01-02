#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_NATIVEUNARYF32PROBE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_NATIVEUNARYF32PROBE_HPP

#include "Recompiler.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace AgcDriver {

class VulkanDevice;

struct NativeUnaryF32Samples {
    bool ieeeMode = false;
    bool uniform = false;
    std::vector<std::uint32_t> inputs;
    std::vector<std::uint32_t> functions;
    std::vector<std::uint32_t> blamedFirst;
    std::vector<std::uint32_t> emulated;
    std::vector<std::uint32_t> native;
};

struct NativeUnaryF32ProbeResult {
    std::uint32_t native = 0;
    std::uint32_t mismatches = 0;
    std::uint32_t compared = 0;
};

NativeUnaryF32ProbeResult JudgeNativeUnaryF32(const std::vector<NativeUnaryF32Samples>& runs, std::uint32_t native);
std::vector<NativeUnaryF32Samples> SampleEmulatedUnaryF32(VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target);
void SampleNativeUnaryF32(VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, std::uint32_t native, std::vector<NativeUnaryF32Samples>& runs);
NativeUnaryF32ProbeResult ChooseNativeUnaryF32(std::vector<NativeUnaryF32Samples>& runs, const std::function<void(std::uint32_t)>& sample);
NativeUnaryF32ProbeResult ProbeNativeUnaryF32(VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target);
std::string DescribeNativeUnaryF32(std::uint32_t native);

}

#endif
