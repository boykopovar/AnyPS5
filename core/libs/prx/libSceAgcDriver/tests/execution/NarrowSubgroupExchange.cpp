#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#include "ImplicitSampleFixture.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Slots = 16;
constexpr std::uint32_t SampleSlot = 13;
alignas(256) std::array<std::uint32_t, 64 * Slots> Output{};

alignas(256) constexpr std::array<std::uint32_t, 84> Wave32Code{
    0x34020086u, 0xd543001eu, 0x02150700u, 0xb008001du, 0x7d840008u, 0x7e14026au, 0x7e160280u, 0xbe890f7eu,
    0x7e180209u, 0xd7600009u, 0x0001371eu, 0x7e1a0209u, 0xbefe03ffu, 0xfff00000u, 0x7e12051eu, 0xbefe03c1u,
    0x7e1c0209u, 0x7e1e0280u, 0x7e1e02fau, 0xff01111eu, 0x4a3e008du, 0x363e3e9fu, 0x343e3e82u, 0xdacc0000u,
    0x10001e1fu, 0xd8d4201fu, 0x1100001eu, 0xbe8a03ffu, 0x76543210u, 0xbe8b03ffu, 0xfedcba98u, 0x7e240280u,
    0xd7780012u, 0x002c151eu, 0x4a400085u, 0x3640409fu, 0x34404082u, 0xdac80000u, 0x14001e20u, 0xbf8cc07fu,
    0x7e260280u, 0xb008001eu, 0x7d840008u, 0xbf860001u, 0x7e260281u, 0x2c420083u, 0xbe8c0380u, 0xbe8e037eu,
    0x7e1a0521u, 0x7d84420du, 0xbe903c6au, 0x800c810cu, 0x7e2a020cu, 0x897e7e10u, 0xbf89fff9u, 0xbefe030eu,
    0x7e2c020cu, 0xe0701000u, 0x80010a01u, 0xe0701004u, 0x80010b01u, 0xe0701008u, 0x80010c01u, 0xe070100cu,
    0x80010d01u, 0xe0701010u, 0x80010e01u, 0xe0701014u, 0x80010f01u, 0xe0701018u, 0x80011001u, 0xe070101cu,
    0x80011101u, 0xe0701020u, 0x80011201u, 0xe0701024u, 0x80011301u, 0xe0701028u, 0x80011401u, 0xe070102cu,
    0x80011501u, 0xe0701030u, 0x80011601u, 0xbf810000u
};

alignas(256) constexpr std::array<std::uint32_t, 84> Wave64Code{
    0x34020086u, 0xd543001eu, 0x02150700u, 0xb008003du, 0x7d840008u, 0x7e14026au, 0x7e16026bu, 0xbe89107eu,
    0x7e180209u, 0xd7600009u, 0x0001771eu, 0x7e1a0209u, 0xbefe03ffu, 0xfff00000u, 0x7e12051eu, 0xbefe03c1u,
    0x7e1c0209u, 0x7e1e0280u, 0x7e1e02fau, 0xff01111eu, 0x4a3e008du, 0x363e3e9fu, 0x343e3e82u, 0xdacc0000u,
    0x10001e1fu, 0xd8d4201fu, 0x1100001eu, 0xbe8a03ffu, 0x76543210u, 0xbe8b03ffu, 0xfedcba98u, 0x7e240280u,
    0xd7780012u, 0x002c151eu, 0x4a400085u, 0x3640409fu, 0x34404082u, 0xdac80000u, 0x14001e20u, 0xbf8cc07fu,
    0x7e260280u, 0xb008003eu, 0x7d840008u, 0xbf860001u, 0x7e260281u, 0x2c420083u, 0xbe8c0380u, 0xbe8e047eu,
    0x7e1a0521u, 0x7d84420du, 0xbe90246au, 0x800c810cu, 0x7e2a020cu, 0x89fe7e10u, 0xbf89fff9u, 0xbefe040eu,
    0x7e2c020cu, 0xe0701000u, 0x80010a01u, 0xe0701004u, 0x80010b01u, 0xe0701008u, 0x80010c01u, 0xe070100cu,
    0x80010d01u, 0xe0701010u, 0x80010e01u, 0xe0701014u, 0x80010f01u, 0xe0701018u, 0x80011001u, 0xe070101cu,
    0x80011101u, 0xe0701020u, 0x80011201u, 0xe0701024u, 0x80011301u, 0xe0701028u, 0x80011401u, 0xe070102cu,
    0x80011501u, 0xe0701030u, 0x80011601u, 0xbf810000u
};

alignas(256) constexpr std::array<std::uint32_t, 15> FallbackCode{
    0x34020086u, 0xf4200202u, 0xfa00003cu, 0x7e3e0287u, 0x7e140280u, 0xbf8cc07fu, 0xbf06ff08u, 0xdeadbeefu,
    0xbf840003u, 0xd7600009u, 0x0001011fu, 0x7e140209u, 0xe0701000u, 0x80010a01u, 0xbf810000u
};

constexpr std::array<const char*, 13> Names{
    "VCC_LO of v_cmp_eq_u32 read as a value", "VCC_HI of v_cmp_eq_u32 read as a value", "s_bcnt1 of EXEC", "v_readlane_b32 of lane wave size - 5",
    "v_readfirstlane_b32 under EXEC from lane 20", "v_mov_b32_dpp row_shr:1", "ds_bpermute_b32 of lane + 13", "ds_swizzle_b32 swap 8",
    "v_permlanex16_b32", "s_cbranch_vccz on one lane", "ds_permute_b32 to lane + 5", "waterfall iteration of the lane", "waterfall iterations"
};

std::uint32_t Value(std::uint32_t lane) {
    return lane * 3u + 5u;
}

std::array<std::uint32_t, 13> Expected(std::uint32_t lane, std::uint32_t waveSize) {
    const auto ballotLane = waveSize - 3u;
    const auto half = lane & 32u;
    return {
        ballotLane < 32u ? 1u << ballotLane : 0u,
        ballotLane >= 32u ? 1u << (ballotLane - 32u) : 0u,
        waveSize,
        Value(waveSize - 5u),
        Value(20u),
        lane % 16u != 0u ? Value(lane - 1u) : 0u,
        Value(half | ((lane + 13u) & 31u)),
        Value(lane ^ 8u),
        Value(lane ^ 16u),
        1u,
        Value(half | ((lane - 5u) & 31u)),
        (lane >> 3u) + 1u,
        waveSize / 8u
    };
}

void Dispatch(AgcDriver::VulkanDevice& device, std::uint32_t waveSize, std::span<const std::uint32_t> code, bool sampled = false) {
    Output.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(8, 0u);
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    if (sampled) {
        AddImplicitSampleUserData(userData);
        code = WithImplicitSample(code, SampleSlot * 4u);
    }
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{waveSize, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {waveSize, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void Run(AgcDriver::VulkanDevice& device, std::uint32_t waveSize, std::span<const std::uint32_t> code, bool sampled = false) {
    Dispatch(device, waveSize, code, sampled);
    const std::string name = "narrow subgroup exchange wave" + std::to_string(waveSize) + (sampled ? " with an implicit sample" : "");
    for (std::uint32_t lane = 0; lane < waveSize; ++lane) {
        const auto expected = Expected(lane, waveSize);
        for (std::size_t slot = 0; slot < expected.size(); ++slot) {
            const auto actual = Output[lane * Slots + slot];
            Require(actual == expected[slot], name + " lane " + std::to_string(lane) + " " + Names[slot] + " is " + Hex(actual) + ", expected " + Hex(expected[slot]));
        }
        if (sampled) Require(Output[lane * Slots + SampleSlot] == ExpectedImplicitSample(device.Target()), name + " lane " + std::to_string(lane) + " image_sample is " + Hex(Output[lane * Slots + SampleSlot]) + ", expected " + Hex(ExpectedImplicitSample(device.Target())));
    }
    std::printf("%s: one wave on %u-lane host subgroups passed\n", name.c_str(), device.Target().subgroupSize);
}

void RunFallback(AgcDriver::VulkanDevice& device, std::uint32_t waveSize) {
    Dispatch(device, waveSize, FallbackCode);
    for (std::uint32_t lane = 0; lane < waveSize; ++lane) {
        const auto actual = Output[lane * Slots];
        Require(actual == 7u, "narrow subgroup exchange fallback wave" + std::to_string(waveSize) + " lane " + std::to_string(lane) + " v_readlane_b32 under a branch on a written buffer is " + Hex(actual) + ", expected 0x00000007");
    }
    std::printf("narrow subgroup exchange fallback wave%u passed\n", waveSize);
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (device->Target().subgroupSize < 4u) {
            std::printf("skipped, %u-lane subgroups hold no DPP quad\n", device->Target().subgroupSize);
            return VulkanTestSkipped;
        }
        Run(*device, 32u, Wave32Code);
        Run(*device, 64u, Wave64Code);
        Run(*device, 32u, Wave32Code, true);
        Run(*device, 64u, Wave64Code, true);
        RunFallback(*device, 32u);
        RunFallback(*device, 64u);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
