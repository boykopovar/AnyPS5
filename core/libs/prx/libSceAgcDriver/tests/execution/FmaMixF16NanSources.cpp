#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 16;
constexpr std::uint32_t Inputs = 4;
constexpr std::uint32_t Results = 8;
alignas(256) std::array<std::uint32_t, Threads * Inputs> Input{};
alignas(256) std::array<std::uint32_t, Threads * Results> Output{};
bool FusedExactArithmetic = false;

alignas(256) constexpr std::array<std::uint32_t, 34> Code{
    0x34020084u, 0x34040085u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u, 0x7e140280u, 0x7e160280u, 0x7e180280u,
    0x7e1a0280u, 0x7e1c0280u, 0x7e1e0280u, 0x7e200280u, 0x7e220280u, 0xcc21400au, 0x1c1a0b04u, 0xcc21400bu,
    0xfc1a0b04u, 0xcc217b0cu, 0x5c1a0b04u, 0xcc21440du, 0xb41a0b04u, 0xcc22400eu, 0xfc1a0b04u, 0xcc226d0fu,
    0x3c1a0b04u, 0xcc224010u, 0xcc1a0b04u, 0xcc210011u, 0x641a0b04u, 0xe0781000u, 0x80010a02u, 0xe0781010u,
    0x80010e02u, 0xbf810000u,
};

constexpr std::uint32_t Rows[Threads][3] = {
    {0x3c007c01u, 0x3c003c00u, 0x3c003c00u},
    {0x3c003c00u, 0x3c007d55u, 0x3c003c00u},
    {0x3c003c00u, 0x3c003c00u, 0x3c00fc05u},
    {0x7e2a3c00u, 0xfd553c00u, 0x3c003c00u},
    {0x3c007c00u, 0x3c000000u, 0x3c007c01u},
    {0x3c00fc05u, 0x3c007c00u, 0x3c000000u},
    {0x7d553c00u, 0x3c003c00u, 0xfe113c00u},
    {0x3c003c00u, 0x3c003c00u, 0x7f800001u},
    {0xff812345u, 0x3c003c00u, 0x3c003c00u},
    {0x3c003c00u, 0x7fc00003u, 0x3c003c00u},
    {0x3c00fc05u, 0x3c00fd00u, 0x3c003c00u},
    {0xfc00fe02u, 0x7c00fc00u, 0x3c00fe11u},
    {0x3c004000u, 0x3c004200u, 0x3c003c00u},
    {0x7f800000u, 0x007fffffu, 0x7fa00000u},
    {0x7c000000u, 0xfc007c00u, 0x7e2a3c00u},
    {0x3c007c01u, 0x3c00fc05u, 0x3c007d55u}
};

constexpr const char* Names[Results] = {
    "v_fma_mixlo_f16 v4, v5, v6 op_sel_hi:[1,1,1]",
    "v_fma_mixlo_f16 -v4, -v5, -v6 op_sel_hi:[1,1,1]",
    "v_fma_mixlo_f16 |v4|, -|v5|, v6 op_sel:[1,1,1] op_sel_hi:[1,1,1]",
    "v_fma_mixlo_f16 -v4, v5, -|v6| op_sel_hi:[0,1,1]",
    "v_fma_mixhi_f16 -v4, -v5, -v6 op_sel_hi:[1,1,1]",
    "v_fma_mixhi_f16 -|v4|, v5, |v6| op_sel:[1,0,1] op_sel_hi:[1,1,1]",
    "v_fma_mixhi_f16 v4, -v5, -v6 op_sel_hi:[1,0,1]",
    "v_fma_mixlo_f16 -v4, -v5, v6"
};

using Table = std::array<std::array<std::uint32_t, Results>, Threads>;
constexpr std::array<Table, 2> Expected{{
    {{
        {0x00007e01u, 0x0000fe01u, 0x00000000u, 0x0000bc08u, 0xfe010000u, 0x00000000u, 0x7e010000u, 0x0000200au},
        {0x00007f55u, 0x0000ff55u, 0x00000000u, 0x00007f55u, 0xff550000u, 0x7f550000u, 0xbc080000u, 0x0000200au},
        {0x0000fe05u, 0x00007e05u, 0x00000000u, 0x0000fe05u, 0x7e050000u, 0x00000000u, 0x7e050000u, 0x00002010u},
        {0x00004000u, 0x00000000u, 0x00007e2au, 0x0000fc00u, 0x00000000u, 0xfe2a0000u, 0x7c000000u, 0x0000fc00u},
        {0x0000fe00u, 0x0000fe00u, 0x00000000u, 0x0000fe01u, 0xfe000000u, 0x3c000000u, 0xfe010000u, 0x0000200cu},
        {0x0000fe05u, 0x00007e05u, 0x00000000u, 0x0000fc00u, 0x7e050000u, 0xfc000000u, 0xfe050000u, 0x00002008u},
        {0x00004000u, 0x00000000u, 0x00007f55u, 0x0000fc00u, 0x00000000u, 0xff550000u, 0xbc080000u, 0x0000fc00u},
        {0x00003c00u, 0x00003c00u, 0x00007f80u, 0x0000a002u, 0x3c000000u, 0x7f800000u, 0xa0020000u, 0x00007e00u},
        {0x00003c0fu, 0x0000bbe3u, 0x00007f81u, 0x00007e09u, 0xbbe30000u, 0xff810000u, 0xbc000000u, 0x00007e09u},
        {0x00003c00u, 0x0000bc00u, 0x0000ffc0u, 0x0000bc00u, 0xbc000000u, 0x3c000000u, 0xfe000000u, 0x0000fe00u},
        {0x0000fe05u, 0x00007e05u, 0x00000000u, 0x0000ff00u, 0x7e050000u, 0xff000000u, 0xfe050000u, 0x0000200au},
        {0x0000fe02u, 0x00007e02u, 0x0000fc00u, 0x0000fe11u, 0x7e020000u, 0x7c000000u, 0xfe020000u, 0x0000fc00u},
        {0x00004700u, 0x00004500u, 0x00000000u, 0x0000bc18u, 0x45000000u, 0xc0000000u, 0xbc100000u, 0x0000200au},
        {0x0000ffffu, 0x00007fffu, 0x00007f80u, 0x0000ffffu, 0x7fff0000u, 0xff800000u, 0x80000000u, 0x0000fe00u},
        {0x0000fe00u, 0x0000fe00u, 0x00007e2au, 0x0000fc00u, 0xfe000000u, 0x7e2a0000u, 0xbc000000u, 0x0000fc00u},
        {0x00007e01u, 0x0000fe01u, 0x00000000u, 0x0000fe05u, 0xfe010000u, 0xfe050000u, 0x7e010000u, 0x0000200cu}
    }},
    {{
        {0x00007e01u, 0x0000fe01u, 0x00000000u, 0x0000bc08u, 0xfe010000u, 0x00000000u, 0x7e010000u, 0x0000200au},
        {0x00007f55u, 0x0000ff55u, 0x00000000u, 0x00007f55u, 0xff550000u, 0x7f550000u, 0xbc080000u, 0x0000200au},
        {0x0000fe05u, 0x00007e05u, 0x00000000u, 0x0000fe05u, 0x7e050000u, 0x00000000u, 0x7e050000u, 0x00002010u},
        {0x00004000u, 0x00000000u, 0x00007e2au, 0x0000fc00u, 0x00000000u, 0xfe2a0000u, 0x7c000000u, 0x0000fc00u},
        {0x0000fe00u, 0x0000fe00u, 0x00000000u, 0x0000fe01u, 0xfe000000u, 0x3c000000u, 0xfe010000u, 0x0000200cu},
        {0x0000fe05u, 0x00007e05u, 0x00000000u, 0x0000fc00u, 0x7e050000u, 0xfc000000u, 0xfe050000u, 0x00002008u},
        {0x00004000u, 0x00000000u, 0x00007f55u, 0x0000fc00u, 0x00000000u, 0xff550000u, 0xbc080000u, 0x0000fc00u},
        {0x00003c00u, 0x00003c00u, 0x00007f80u, 0x0000a002u, 0x3c000000u, 0x7f800000u, 0xa0020000u, 0x00007e00u},
        {0x00003c0fu, 0x0000bbe3u, 0x00007f81u, 0x00007e09u, 0xbbe30000u, 0xff810000u, 0xbc000000u, 0x00007e09u},
        {0x00003c00u, 0x0000bc00u, 0x0000ffc0u, 0x0000bc00u, 0xbc000000u, 0x3c000000u, 0xfe000000u, 0x0000fe00u},
        {0x0000fe05u, 0x00007e05u, 0x00000000u, 0x0000ff00u, 0x7e050000u, 0xff000000u, 0xfe050000u, 0x0000200au},
        {0x0000fe02u, 0x00007e02u, 0x0000fc00u, 0x0000fe11u, 0x7e020000u, 0x7c000000u, 0xfe020000u, 0x0000fc00u},
        {0x00004700u, 0x00004500u, 0x00000000u, 0x0000bc18u, 0x45000000u, 0xc0000000u, 0xbc100000u, 0x0000200au},
        {0x0000ffffu, 0x00007fffu, 0x00007f80u, 0x0000ffffu, 0x7fff0000u, 0xff800000u, 0x80000000u, 0x00007f00u},
        {0x0000fe00u, 0x0000fe00u, 0x00007e2au, 0x0000fc00u, 0xfe000000u, 0x7e2a0000u, 0xbc000000u, 0x0000fc00u},
        {0x00007e01u, 0x0000fe01u, 0x00000000u, 0x0000fe05u, 0xfe010000u, 0xfe050000u, 0x7e010000u, 0x0000200cu}
    }}
}};

struct Mode {
    const char* name;
    std::optional<ShaderRecompiler::ShaderFloatMode> value;
    std::uint32_t expected;
};

constexpr Mode Modes[] = {
    {"without a known float mode", std::nullopt, 0u},
    {"f32 denormals flushed, IEEE=0", ShaderRecompiler::ShaderFloatMode{0xc0u, true, false, false}, 0u},
    {"f32 denormals flushed, IEEE=1", ShaderRecompiler::ShaderFloatMode{0xc0u, true, true, false}, 0u},
    {"denormals kept, IEEE=0", ShaderRecompiler::ShaderFloatMode{0xf0u, true, false, false}, 1u},
    {"denormals kept, IEEE=1", ShaderRecompiler::ShaderFloatMode{0xf0u, true, true, false}, 1u}
};

void Run(AgcDriver::VulkanDevice& device, const Mode& mode) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        std::copy(std::begin(Rows[tid]), std::end(Rows[tid]), &Input[tid * Inputs]);
        Input[tid * Inputs + 3u] = 0u;
    }
    Output.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(8, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const std::span<const std::uint32_t> code = Code;
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    request.context.floatMode = mode.value;
    request.target.fusedExactArithmetic = FusedExactArithmetic;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void Check(const Mode& mode) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        for (std::uint32_t form = 0; form < Results; ++form) {
            const std::uint32_t actual = Output[tid * Results + form];
            const std::uint32_t expected = Expected[mode.expected][tid][form];
            Require(actual == expected, std::string(Names[form]) + (FusedExactArithmetic ? ", fused, " : ", ") + mode.name + ", of " + Hex(Rows[tid][0]) + ", " + Hex(Rows[tid][1]) + ", " + Hex(Rows[tid][2]) + " is " + Hex(actual) + ", expected " + Hex(expected));
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        for (const bool fused : {false, true}) {
            if (!fused && device->Target().fusedExactArithmetic) continue;
            FusedExactArithmetic = fused;
            for (const Mode& mode : Modes) {
                Run(*device, mode);
                Check(mode);
            }
        }
        std::puts("v_fma_mixlo_f16 and v_fma_mixhi_f16 NaN source tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
