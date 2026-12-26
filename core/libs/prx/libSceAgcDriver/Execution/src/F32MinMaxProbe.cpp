#include "prx/libSceAgcDriver/Execution/include/F32MinMaxProbe.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <span>
#include <vector>

namespace AgcDriver {
namespace {

using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = F32MinMaxProbeThreads;
constexpr std::uint32_t Inputs = 4;
constexpr std::uint32_t Results = 16;
constexpr std::uint32_t Combinations = 4096;
alignas(256) std::array<std::uint32_t, Threads * Inputs> Input{};
alignas(256) std::array<std::uint32_t, Threads * Results> Output{};

alignas(256) constexpr std::array<std::uint32_t, 38> Code{
    0x34020084u, 0x34060086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u,
    0x1e140b04u,
    0x20160b04u,
    0xd551000cu, 0x041a0b04u,
    0xd554000du, 0x041a0b04u,
    0xd557000eu, 0x041a0b04u,
    0x201e0d0au,
    0x1e200d0bu,
    0x1e2208f2u,
    0x20242280u,
    0x20260880u,
    0x1e2826f2u,
    0x1e2a0affu, 0x80000000u,
    0x202c0affu, 0x80000000u,
    0x1e2e0cffu, 0x7fc12345u,
    0x20300cffu, 0xff812345u,
    0xd50f0219u, 0x22020b04u,
    0xe0781000u, 0x80010a03u, 0xe0781010u, 0x80010e03u, 0xe0781020u, 0x80011203u, 0xe0781030u, 0x80011603u, 0xbf810000u,
};

constexpr std::array<std::uint32_t, 16> Values{
    0x00000000u, 0x80000000u, 0x3f800000u, 0xbf800000u, 0x7f800000u, 0xff800000u, 0x7fc12345u, 0xffd54321u,
    0x7f800001u, 0xff812345u, 0x00000001u, 0x807fffffu, 0x00800000u, 0x80800000u, 0xc0400000u, 0x3f000000u,
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

ShaderRecompiler::RecompileResult Compile(ShaderRecompiler::SpirvTarget target, bool native, const ShaderRecompiler::ShaderFloatMode& floatMode) {
    std::vector<std::uint32_t> userData(8, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const std::span<const std::uint32_t> code(Code);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    target.nativeMinMaxF32 = native;
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    request.gcnGuestShaders = false;
    request.context.floatMode = floatMode;
    return ShaderRecompiler::Recompile(request);
}

std::vector<std::uint32_t> Run(VulkanDevice& device, const ShaderRecompiler::RecompileResult& result, std::uint32_t first) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        for (std::uint32_t operand = 0; operand < 3u; ++operand) Input[tid * Inputs + operand] = Values[((first + tid) >> (operand * 4u)) & 15u];
    }
    Output.fill(0xdeadbeefu);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Code.data()));
    device.WaitIdle();
    return {Output.begin(), Output.end()};
}

}

F32MinMaxProbeResult ProbeF32MinMax(VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target) {
    F32MinMaxProbeResult result;
    if (target.maxWorkgroupSize[0] < Threads || target.maxWorkgroupInvocations < Threads) return result;
    const std::array<ShaderRecompiler::ShaderFloatMode, 2> modes{ShaderRecompiler::ShaderFloatMode{0xc0u, true, true, false}, ShaderRecompiler::ShaderFloatMode{0xf0u, true, false, false}};
    for (const auto& mode : modes) {
        const auto emulated = Compile(target, false, mode);
        const auto native = Compile(target, true, mode);
        for (std::uint32_t first = 0; first < Combinations; first += Threads) {
            const auto expected = Run(device, emulated, first);
            const auto actual = Run(device, native, first);
            for (std::size_t index = 0; index < expected.size(); ++index) {
                ++result.compared;
                if (expected[index] != actual[index]) ++result.mismatches;
            }
            if (result.mismatches != 0u) return result;
        }
    }
    return result;
}

}
