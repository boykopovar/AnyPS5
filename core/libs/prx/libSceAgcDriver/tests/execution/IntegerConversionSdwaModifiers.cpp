#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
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

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Inputs = 4;
constexpr std::uint32_t Results = 16;
constexpr std::uint32_t Rows = 16;
constexpr std::uint32_t Cases = 16;
constexpr std::uint32_t Preset = 0xa5a5a5a5u;
alignas(256) std::array<std::uint32_t, Threads * Inputs> Input{};
alignas(256) std::array<std::uint32_t, Threads * Results> Output{};

alignas(256) constexpr std::array<std::uint32_t, 47> Code{
    0x34020084u, 0x34060086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u, 0x7e14c4f9u, 0x00066604u, 0x7e16c4f9u, 0x0009c604u,
    0x7e18c4f9u, 0x00050604u, 0x7e1ac4f9u, 0x000c2604u, 0x7e1cc4f9u, 0x00038604u, 0x7e1e0307u, 0x7e1ec4f9u, 0x00063504u,
    0x7e201af9u, 0x00066604u, 0x7e2218f9u, 0x0006c604u, 0x7e2410f9u, 0x00068604u, 0x7e260ef9u, 0x0006e604u, 0x7e28a6f9u,
    0x00054604u, 0x7e2aa4f9u, 0x0006e604u, 0x7e2cc6f9u, 0x0005a604u, 0x7e2ec8f9u, 0x00062604u, 0x7e30b4f9u, 0x00056604u,
    0x7e327ef9u, 0x0006e604u, 0xe0781000u, 0x80010a03u, 0xe0781010u, 0x80010e03u, 0xe0781020u, 0x80011203u, 0xe0781030u,
    0x80011603u, 0xbf810000u,
};

constexpr std::uint32_t Expected[Rows][Cases] = {
    {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x0000a5a5u, 0x00000000u, 0x00000000u,
     0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
    {0x0000ff00u, 0x00000000u, 0x000000ffu, 0x00000000u, 0x0000003fu, 0xff00a5a5u, 0x00000001u, 0x00000001u,
     0x00000001u, 0x00000001u, 0x00000001u, 0x00000000u, 0x00007fffu, 0x00000000u, 0x00000001u, 0x00000001u},
    {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x000000bfu, 0x0000a5a5u, 0xfffffffeu, 0xffffffffu,
     0xffffffffu, 0x00000000u, 0x0000ffffu, 0x00000000u, 0x00008001u, 0x00000000u, 0x00000001u, 0x00000001u},
    {0x0000ff00u, 0x00000000u, 0x000000ffu, 0x00000000u, 0x0000004fu, 0xff00a5a5u, 0x7fffffffu, 0x7fffffffu,
     0x7fffffffu, 0xffffffffu, 0x0000001eu, 0x00000000u, 0x00007fffu, 0x00000000u, 0x00000005u, 0x00000021u},
    {0x00000001u, 0x00000000u, 0x00000000u, 0x00000001u, 0x000000cfu, 0x0001a5a5u, 0x80000000u, 0x80000000u,
     0x80000000u, 0x00000000u, 0x0000ffe4u, 0x00000000u, 0x00008001u, 0x00000000u, 0x00000005u, 0x00000020u},
    {0x0000ff00u, 0x00000000u, 0x000000ffu, 0x00000000u, 0x0000007fu, 0xff00a5a5u, 0x7fffffffu, 0x7fffffffu,
     0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
    {0x0000ff00u, 0x00000000u, 0x000000ffu, 0x00000000u, 0x0000007fu, 0xff00a5a5u, 0x7fffffffu, 0x7fffffffu,
     0x7fffffffu, 0xffffffffu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
    {0x0000ff00u, 0x00000000u, 0x000000ffu, 0x00000000u, 0x0000003cu, 0xff00a5a5u, 0x00000000u, 0x00000000u,
     0x00000000u, 0x00000000u, 0x00000001u, 0x00000000u, 0x00007fffu, 0x00000000u, 0x00000001u, 0xfffffffau},
    {0x0000ff00u, 0x00000000u, 0x000000ffu, 0x00000000u, 0x0000007cu, 0xff00a5a5u, 0x7fffffffu, 0x7fffffffu,
     0x7fffffffu, 0xffffffffu, 0x00007fffu, 0x00000000u, 0x00007fffu, 0x00000000u, 0x00000000u, 0x0000007au},
    {0x0000ff01u, 0x00000000u, 0x000000ffu, 0x00000001u, 0x0000007eu, 0xff01a5a5u, 0x7fffffffu, 0x7fffffffu,
     0x7fffffffu, 0xffffffffu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x0000007eu},
    {0x000000ffu, 0x0000007fu, 0x00000000u, 0x000000ffu, 0x00000080u, 0x00ffa5a5u, 0xffffffffu, 0x00000000u,
     0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x0000fff0u, 0xffffff83u},
    {0x000000ffu, 0x0000007fu, 0x00000000u, 0x000000ffu, 0x000000ffu, 0x00ffa5a5u, 0x80000000u, 0x80000000u,
     0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
    {0x000080ffu, 0x0000003cu, 0x00000080u, 0x000000ffu, 0x00000000u, 0x80ffa5a5u, 0x00000000u, 0x00000000u,
     0x00000000u, 0x00000000u, 0x00000000u, 0x00000001u, 0x00000000u, 0x0000ffffu, 0x0000fff0u, 0xffffff83u},
    {0x0000ffffu, 0x00000038u, 0x000000ffu, 0x000000ffu, 0x0000003eu, 0xffffa5a5u, 0x00000000u, 0x00000000u,
     0x00000000u, 0x00000000u, 0x00000001u, 0x00000000u, 0x00007fffu, 0x00008000u, 0x00000001u, 0xffffffffu},
    {0x0000ffffu, 0x0000004au, 0x000000ffu, 0x000000ffu, 0x0000004bu, 0xffffa5a5u, 0x00804a00u, 0x00804a00u,
     0x00804a00u, 0x00804a00u, 0x0000000eu, 0x0000000cu, 0x00007fffu, 0x0000ffffu, 0x00000004u, 0x00000018u},
    {0x0000ffffu, 0x00000057u, 0x000000ffu, 0x000000ffu, 0x00000056u, 0xffffa5a5u, 0x7fffffffu, 0x7fffffffu,
     0x7fffffffu, 0xffffffffu, 0x00000064u, 0x00000077u, 0x00007fffu, 0x0000ffffu, 0x00000007u, 0x0000002eu},
};

constexpr const char* Names[Cases] = {
    "v_sat_pk_u8_i16 clamp mul:2", "v_sat_pk_u8_i16 div:2 sext(BYTE_1)", "v_sat_pk_u8_i16 WORD_1",
    "v_sat_pk_u8_i16 clamp sext(WORD_0)", "v_sat_pk_u8_i16 mul:4 BYTE_3", "v_sat_pk_u8_i16 clamp dst WORD_1 preserve",
    "v_cvt_flr_i32_f32 clamp mul:2", "v_cvt_rpi_i32_f32 div:2", "v_cvt_i32_f32 mul:4",
    "v_cvt_u32_f32 clamp div:2", "v_cvt_i16_f16 mul:2 WORD_1", "v_cvt_u16_f16 clamp div:2",
    "v_cvt_norm_i16_f16 clamp mul:4 WORD_1", "v_cvt_norm_u16_f16 clamp", "v_frexp_exp_i16_f16 clamp mul:2 WORD_1",
    "v_frexp_exp_i32_f32 clamp div:2",
};

constexpr std::uint32_t Sources[Rows] = {
    0x00000000u, 0x3f800000u, 0xbfc00000u, 0x4f800000u, 0xcf000001u, 0x7fc00000u, 0x7f800000u, 0x3c00bc00u,
    0x7c00fc00u, 0x7e000001u, 0x80ff7fffu, 0xff807f80u, 0x00803c00u, 0x3eff3800u, 0x4b004a00u, 0x5640577fu,
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

void Run(AgcDriver::VulkanDevice& device) {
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
    request.context.floatMode = ShaderRecompiler::ShaderFloatMode{0xc0u, true, false, false};
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void Check(AgcDriver::VulkanDevice& device) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        Input[tid * Inputs] = Sources[tid % Rows];
        Input[tid * Inputs + 1u] = 0u;
        Input[tid * Inputs + 2u] = 0u;
        Input[tid * Inputs + 3u] = Preset;
    }
    Run(device);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const std::uint32_t row = tid % Rows;
        for (std::uint32_t column = 0; column < Cases; ++column) {
            const std::uint32_t actual = Output[tid * Results + column];
            Require(actual == Expected[row][column], std::string("integer conversion sdwa modifiers: lane ") + std::to_string(tid) + " " + Names[column] + " of " +
                Hex(Sources[row]) + " is " + Hex(actual) + ", expected " + Hex(Expected[row][column]));
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Check(*device);
        std::puts("integer conversion sdwa modifier tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
