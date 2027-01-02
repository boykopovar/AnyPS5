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

alignas(256) constexpr std::array<std::uint32_t, 57> LdexpCode{
    0x34020084u, 0x34060086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u, 0x7e140307u, 0xd53b000au, 0x00020b06u, 0x7e160307u,
    0xd53b000bu, 0x40020b06u, 0x7e180307u, 0xd53b020cu, 0x00020b06u, 0x7e1a0307u, 0xd53b020du, 0x40020b06u, 0x7e1c0307u,
    0xd53b000eu, 0x60020b06u, 0x7e1e0307u, 0xd53b030fu, 0x00020b06u, 0x7e200307u, 0xd53b0010u, 0x40010306u, 0x7e220307u,
    0xd53b0211u, 0x00018306u, 0x7e240307u, 0xd53b0012u, 0x40018306u, 0x7e260307u, 0xd53b0013u, 0x4001e506u, 0x7e280307u,
    0xd53b0214u, 0x0001e706u, 0xd7620015u, 0x00020af2u, 0xd7620016u, 0x40020af2u, 0xd7620217u, 0x00020af2u, 0xd7620218u,
    0x40020af2u, 0xd7620019u, 0x400182f2u, 0xe0781000u, 0x80010a03u, 0xe0781010u, 0x80010e03u, 0xe0781020u, 0x80011203u,
    0xe0781030u, 0x80011603u, 0xbf810000u,
};

constexpr std::uint32_t LdexpExpected[Rows][Cases] = {
    {0xa5a54000u, 0xa5a50000u, 0xa5a54000u, 0xa5a50000u, 0xa5a58000u, 0xa5a54000u, 0xa5a50000u, 0xa5a57c00u,
     0xa5a57c00u, 0xa5a50000u, 0xa5a57c00u, 0x40000000u, 0x00000000u, 0x40000000u, 0x00000000u, 0x7f800000u},
    {0xa5a54100u, 0xa5a57c00u, 0xa5a57c00u, 0xa5a54100u, 0xa5a5fc00u, 0xa5a57c00u, 0xa5a50000u, 0xa5a57c00u,
     0xa5a57c00u, 0xa5a50000u, 0xa5a57c00u, 0x7f800000u, 0x00000000u, 0x7f800000u, 0x00000000u, 0x7f800000u},
    {0xa5a58000u, 0xa5a5c000u, 0xa5a5c000u, 0xa5a58000u, 0xa5a54000u, 0xa5a54000u, 0xa5a58000u, 0xa5a5fc00u,
     0xa5a5fc00u, 0xa5a58000u, 0xa5a5fc00u, 0x7f800000u, 0x00000000u, 0x7f800000u, 0x00000000u, 0x7f800000u},
    {0xa5a57c00u, 0xa5a53155u, 0xa5a57c00u, 0xa5a53155u, 0xa5a5b155u, 0xa5a57c00u, 0xa5a50000u, 0xa5a57c00u,
     0xa5a57c00u, 0xa5a50000u, 0xa5a57c00u, 0x7f800000u, 0x00000000u, 0x7f800000u, 0x00000000u, 0x7f800000u},
    {0xa5a51000u, 0xa5a50000u, 0xa5a51000u, 0xa5a50000u, 0xa5a58000u, 0xa5a51000u, 0xa5a50000u, 0xa5a57c00u,
     0xa5a57c00u, 0xa5a50000u, 0xa5a57c00u, 0x41000000u, 0x00000000u, 0x41000000u, 0x00000000u, 0x7f800000u},
    {0xa5a573ffu, 0xa5a57c00u, 0xa5a57c00u, 0xa5a573ffu, 0xa5a5fc00u, 0xa5a57c00u, 0xa5a50000u, 0xa5a57c00u,
     0xa5a57c00u, 0xa5a50000u, 0xa5a57c00u, 0x7f800000u, 0x00000000u, 0x7f800000u, 0x00000000u, 0x7f800000u},
    {0xa5a50004u, 0xa5a50000u, 0xa5a50004u, 0xa5a50000u, 0xa5a58000u, 0xa5a50004u, 0xa5a50000u, 0xa5a57c00u,
     0xa5a57c00u, 0xa5a50000u, 0xa5a57c00u, 0x00000000u, 0x40800000u, 0x40800000u, 0x00000000u, 0x7f800000u},
    {0xa5a58000u, 0xa5a5c000u, 0xa5a5c000u, 0xa5a58000u, 0xa5a54000u, 0xa5a54000u, 0xa5a58000u, 0xa5a5fc00u,
     0xa5a5fc00u, 0xa5a58000u, 0xa5a5fc00u, 0x7f800000u, 0x00000000u, 0x7f800000u, 0x00000000u, 0x7f800000u},
    {0xa5a54001u, 0xa5a50000u, 0xa5a54001u, 0xa5a50000u, 0xa5a58000u, 0xa5a54001u, 0xa5a50000u, 0xa5a57c00u,
     0xa5a57c00u, 0xa5a50000u, 0xa5a57c00u, 0x00000000u, 0x7f800000u, 0x7f800000u, 0x00000000u, 0x7f800000u},
    {0xa5a55640u, 0xa5a50000u, 0xa5a55640u, 0xa5a50000u, 0xa5a58000u, 0xa5a55640u, 0xa5a50000u, 0xa5a57c00u,
     0xa5a57c00u, 0xa5a50000u, 0xa5a57c00u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x7f800000u},
    {0xa5a58000u, 0xa5a58400u, 0xa5a58400u, 0xa5a58000u, 0xa5a50400u, 0xa5a50400u, 0xa5a58000u, 0xa5a5fc00u,
     0xa5a5fc00u, 0xa5a58000u, 0xa5a5fc00u, 0x7f800000u, 0x00000000u, 0x7f800000u, 0x00000000u, 0x7f800000u},
    {0xa5a52400u, 0xa5a50000u, 0xa5a52400u, 0xa5a50000u, 0xa5a58000u, 0xa5a52400u, 0xa5a50000u, 0xa5a57c00u,
     0xa5a57c00u, 0xa5a50000u, 0xa5a57c00u, 0x7f800000u, 0x00000000u, 0x7f800000u, 0x00000000u, 0x7f800000u},
    {0xa5a50000u, 0xa5a57c00u, 0xa5a57c00u, 0xa5a50000u, 0xa5a5fc00u, 0xa5a57c00u, 0xa5a50000u, 0xa5a57c00u,
     0xa5a57c00u, 0xa5a50000u, 0xa5a57c00u, 0x7f800000u, 0x00000000u, 0x7f800000u, 0x00000000u, 0x7f800000u},
    {0xa5a5fc00u, 0xa5a58000u, 0xa5a5fc00u, 0xa5a58000u, 0xa5a50000u, 0xa5a57c00u, 0xa5a58000u, 0xa5a5fc00u,
     0xa5a5fc00u, 0xa5a58000u, 0xa5a5fc00u, 0x7f800000u, 0x00000000u, 0x7f800000u, 0x00000000u, 0x7f800000u},
    {0xa5a50000u, 0xa5a57c00u, 0xa5a57c00u, 0xa5a50000u, 0xa5a5fc00u, 0xa5a57c00u, 0xa5a50000u, 0xa5a57c00u,
     0xa5a57c00u, 0xa5a50000u, 0xa5a57c00u, 0x7f800000u, 0x00000000u, 0x7f800000u, 0x00000000u, 0x7f800000u},
    {0xa5a50000u, 0xa5a50c00u, 0xa5a50c00u, 0xa5a50000u, 0xa5a58c00u, 0xa5a50c00u, 0xa5a50000u, 0xa5a57c00u,
     0xa5a57c00u, 0xa5a50000u, 0xa5a57c00u, 0x00000000u, 0x7f800000u, 0x7f800000u, 0x00000000u, 0x7f800000u},
};

constexpr const char* Names[Cases] = {
    "v_ldexp_f16_e64 v6, v5",
    "v_ldexp_f16_e64 v6, -v5",
    "v_ldexp_f16_e64 v6, |v5|",
    "v_ldexp_f16_e64 v6, -|v5|",
    "v_ldexp_f16_e64 -v6, -v5",
    "v_ldexp_f16_e64 |v6|, |v5|",
    "v_ldexp_f16_e64 v6, neg(1)",
    "v_ldexp_f16_e64 v6, abs(-1)",
    "v_ldexp_f16_e64 v6, neg(-1)",
    "v_ldexp_f16_e64 v6, neg(1.0)",
    "v_ldexp_f16_e64 v6, abs(-1.0)",
    "v_ldexp_f32 1.0, v5",
    "v_ldexp_f32 1.0, -v5",
    "v_ldexp_f32 1.0, |v5|",
    "v_ldexp_f32 1.0, -|v5|",
    "v_ldexp_f32 1.0, neg(-1)",
};

constexpr std::uint32_t Sources[Rows][3] = {
    {0x00000000u, 0x00000001u, 0x00003c00u},
    {0x00000001u, 0x0000ffffu, 0x00004500u},
    {0x00007fffu, 0x00008001u, 0x0000bc00u},
    {0x00008000u, 0x00007fffu, 0xdead3555u},
    {0x0000ffffu, 0x00000003u, 0x00000400u},
    {0x00008001u, 0x0000fffeu, 0x00007bffu},
    {0xabcd0000u, 0x80000002u, 0x00000001u},
    {0x12340001u, 0x12348000u, 0x1234c000u},
    {0xdead7fffu, 0xffff0001u, 0x00003c01u},
    {0x55558000u, 0x00000000u, 0x00005640u},
    {0x00000080u, 0x00008000u, 0x00008400u},
    {0x0000ff80u, 0x7fff0005u, 0x00001000u},
    {0x80017ffeu, 0x0000c000u, 0xffff6000u},
    {0x1234c000u, 0x00000080u, 0x0000b800u},
    {0x7fff8001u, 0x0001ff00u, 0x00002e66u},
    {0x000000ffu, 0xffff8003u, 0x00000200u},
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
    const std::span<const std::uint32_t> code = LdexpCode;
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
        Input[tid * Inputs] = Sources[tid % Rows][0];
        Input[tid * Inputs + 1u] = Sources[tid % Rows][1];
        Input[tid * Inputs + 2u] = Sources[tid % Rows][2];
        Input[tid * Inputs + 3u] = Preset;
    }
    Run(device);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const std::uint32_t row = tid % Rows;
        for (std::uint32_t column = 0; column < Cases; ++column) {
            const std::uint32_t actual = Output[tid * Results + column];
            Require(actual == LdexpExpected[row][column], std::string("VOP3 ldexp exponent modifiers: lane ") + std::to_string(tid) + " " + Names[column] + " of " +
                Hex(Sources[row][1]) + ", " + Hex(Sources[row][2]) + " is " + Hex(actual) + ", expected " + Hex(LdexpExpected[row][column]));
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Check(*device);
        std::puts("VOP3 ldexp exponent modifier tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
