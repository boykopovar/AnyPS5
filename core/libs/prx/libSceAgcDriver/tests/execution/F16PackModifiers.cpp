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

constexpr std::uint32_t ValueCount = 16;
constexpr std::uint32_t Threads = ValueCount * ValueCount;
constexpr std::uint32_t Inputs = 4;
constexpr std::uint32_t Results = 8;
constexpr std::uint32_t Sentinel = 0x5a5aa5a5u;
alignas(256) std::array<std::uint32_t, Threads * Inputs> Input{};
alignas(256) std::array<std::uint32_t, Threads * Results> Output{};

alignas(256) constexpr std::array<std::uint32_t, 30> Code{
    0x34020084u, 0x34040085u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u, 0xd711800au, 0x00020b04u, 0x7e160306u,
    0xd711400bu, 0x00020b04u, 0x7e180306u, 0xd712400cu, 0x00020b04u, 0x7e1a0306u, 0xd713400du, 0x00020b04u,
    0x7e1c0306u, 0xd711d80eu, 0x00020b04u, 0xd711820fu, 0x20020b04u, 0x7e200306u, 0xd712d810u, 0x00020b04u,
    0x7e220280u, 0xe0781000u, 0x80010a02u, 0xe0781010u, 0x80010e02u, 0xbf810000u,
};

constexpr std::uint32_t Halves[ValueCount] = {
    0x0000u, 0x8000u, 0x0001u, 0x8001u, 0x03ffu, 0x83ffu, 0x0200u, 0x0400u,
    0x3555u, 0x3c00u, 0xbc00u, 0x7bffu, 0x7c00u, 0xfc00u, 0x7e00u, 0x7d00u,
};

constexpr std::uint32_t SignedNorm[2][ValueCount] = {
    {0x0000u, 0x0000u, 0x0000u, 0x0000u, 0x0000u, 0x0000u, 0x0000u, 0x0002u, 0x2aa8u, 0x7fffu, 0x8001u, 0x7fffu, 0x7fffu, 0x8001u, 0x0000u, 0x0000u},
    {0x0000u, 0x0000u, 0x0000u, 0x0000u, 0x0002u, 0xfffeu, 0x0001u, 0x0002u, 0x2aa8u, 0x7fffu, 0x8001u, 0x7fffu, 0x7fffu, 0x8001u, 0x0000u, 0x0000u},
};

constexpr std::uint32_t UnsignedNorm[2][ValueCount] = {
    {0x0000u, 0x0000u, 0x0000u, 0x0000u, 0x0000u, 0x0000u, 0x0000u, 0x0004u, 0x5550u, 0xffffu, 0x0000u, 0xffffu, 0xffffu, 0x0000u, 0x0000u, 0x0000u},
    {0x0000u, 0x0000u, 0x0000u, 0x0000u, 0x0004u, 0x0000u, 0x0002u, 0x0004u, 0x5550u, 0xffffu, 0x0000u, 0xffffu, 0xffffu, 0x0000u, 0x0000u, 0x0000u},
};

constexpr const char* Names[Results] = {
    "v_pack_b32_f16 clamp",
    "v_pack_b32_f16 op_sel:[0,0,1]",
    "v_cvt_pknorm_i16_f16 op_sel:[0,0,1]",
    "v_cvt_pknorm_u16_f16 op_sel:[0,0,1]",
    "v_pack_b32_f16 op_sel:[1,1,1] clamp",
    "v_pack_b32_f16 -src0, |src1| clamp",
    "v_cvt_pknorm_i16_f16 op_sel:[1,1,1] clamp",
    "v_mov_b32 0",
};

struct Mode {
    std::string name;
    std::optional<ShaderRecompiler::ShaderFloatMode> value;
};

void Fill() {
    for (std::uint32_t pair = 0; pair < Threads; ++pair) {
        const std::uint32_t lhs = Halves[pair / ValueCount];
        const std::uint32_t rhs = Halves[pair % ValueCount];
        Input[pair * Inputs] = lhs | (rhs << 16u);
        Input[pair * Inputs + 1u] = rhs | (lhs << 16u);
        Input[pair * Inputs + 2u] = Sentinel;
        Input[pair * Inputs + 3u] = 0u;
    }
}

void Run(AgcDriver::VulkanDevice& device, const Mode& mode) {
    Output.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(8, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const std::span<const std::uint32_t> code(Code);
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
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void Check(const Mode& mode) {
    const std::uint32_t field = mode.value.has_value() ? mode.value->floatMode >> 6u : 3u;
    const bool flush = (field & 1u) == 0u;
    const bool ieee = mode.value.has_value() && mode.value->ieeeMode;
    const bool dx10 = !mode.value.has_value() || mode.value->dx10Clamp;
    const auto half = [&](std::uint32_t bits) {
        if (flush && (bits & 0x7fffu) < 0x0400u) bits &= 0x8000u;
        return ieee && (bits & 0x7fffu) > 0x7c00u ? bits | 0x0200u : bits;
    };
    const auto clamp = [&](std::uint32_t bits) {
        if ((bits & 0x7fffu) > 0x7c00u) return dx10 ? 0u : bits;
        if ((bits & 0x8000u) != 0u) return 0u;
        return std::min(bits, 0x3c00u);
    };
    for (std::uint32_t pair = 0; pair < Threads; ++pair) {
        const std::uint32_t lhs = pair / ValueCount;
        const std::uint32_t rhs = pair % ValueCount;
        const std::uint32_t a = Halves[lhs];
        const std::uint32_t b = Halves[rhs];
        const std::array<std::uint32_t, Results> expected{
            clamp(half(a)) | (clamp(half(b)) << 16u),
            half(a) << 16u,
            SignedNorm[flush ? 0u : 1u][lhs] << 16u,
            UnsignedNorm[flush ? 0u : 1u][lhs] << 16u,
            clamp(half(b)) << 16u,
            clamp(half(a ^ 0x8000u)) | (clamp(half(b & 0x7fffu)) << 16u),
            SignedNorm[flush ? 0u : 1u][rhs] << 16u,
            0u,
        };
        for (std::uint32_t slot = 0; slot < Results; ++slot) {
            const std::uint32_t actual = Output[pair * Results + slot];
            Require(actual == expected[slot], std::string(Names[slot]) + " " + mode.name + " of " + Hex(a) + " and " + Hex(b) + " is " + Hex(actual) + ", expected " + Hex(expected[slot]));
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Fill();
        std::vector<Mode> modes{{"without a known float mode", std::nullopt}};
        for (std::uint32_t field = 0; field < 4u; ++field) {
            for (const bool ieee : {false, true}) {
                for (const bool dx10 : {false, true}) {
                    modes.push_back({"in f16 denormal mode " + std::to_string(field) + ", IEEE mode " + (ieee ? "on" : "off") + ", DX10_CLAMP " + (dx10 ? "on" : "off"),
                        ShaderRecompiler::ShaderFloatMode{0x30u | (field << 6u), dx10, ieee, false}});
                }
            }
        }
        for (const Mode& mode : modes) {
            Run(*device, mode);
            Check(mode);
        }
        std::printf("f16 pack modifier tests passed (%zu modes)\n", modes.size());
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
