#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <iostream>
#include <span>

namespace {

constexpr std::uint32_t WaveSize = 64;
constexpr std::uint32_t LaneStride = 8;
constexpr std::uint32_t Unwritten = 0xdeadbeefu;
constexpr std::array<std::uint32_t, 2> PointerWithUpperBits{0x5a3c8100u, 0xbeef0012u};
constexpr std::array<std::uint32_t, 2> TaggedPointer{0x000000fcu, 0x00000034u};
constexpr std::array<const char*, 7> Names{"pointer_low", "pointer_high", "untagged_low", "untagged_high", "untagged_scc", "lane_mask", "complement_scc"};
alignas(256) std::array<std::uint32_t, WaveSize * LaneStride> Output{};
alignas(256) constexpr std::array<std::uint32_t, 37> Code{
    0x99088005u,
    0xbe890380u,
    0xbe8a0304u,
    0xbe8b0380u,
    0x8feaa008u,
    0x888a6a0au,
    0xbeeb03c1u,
    0xb06aff03u,
    0x87ea6a06u,
    0x850d8081u,
    0xbe8e036au,
    0xbe8f036bu,
    0xd4c40012u, 0x00020085u,
    0x7d820082u,
    0x87926a12u,
    0xd5010007u, 0x00490280u,
    0x7d8c00bfu,
    0xbeea086au,
    0x850c8081u,
    0x7e10020cu,
    0x7e02020au,
    0x7e04020bu,
    0x7e06020eu,
    0x7e08020fu,
    0x7e0a020du,
    0x340c0085u,
    0xe0781000u, 0x80000106u,
    0xe0701010u, 0x80000506u,
    0xe0701014u, 0x80000706u,
    0xe0701018u, 0x80000806u,
    0xbf810000u,
};

std::array<std::uint32_t, 4> BufferDescriptor(std::span<std::uint32_t> values) {
    const auto address = reinterpret_cast<std::uintptr_t>(values.data());
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), static_cast<std::uint32_t>(values.size_bytes()), 0x31016facu};
}

bool Run(AgcDriver::VulkanDevice& device, std::uint32_t threads) {
    Output.fill(Unwritten);
    std::array<std::uint32_t, 8> userData{};
    const auto descriptor = BufferDescriptor(Output);
    std::copy(descriptor.begin(), descriptor.end(), userData.begin());
    std::copy(PointerWithUpperBits.begin(), PointerWithUpperBits.end(), userData.begin() + 4);
    std::copy(TaggedPointer.begin(), TaggedPointer.end(), userData.begin() + 6);
    const std::span<const std::uint32_t> code(Code);
    const auto codeAddress = reinterpret_cast<std::uintptr_t>(code.data());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{codeAddress, std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, codeAddress, code, 0, {}},
        {WaveSize, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128},
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, codeAddress);
    device.WaitIdle();

    bool passed = true;
    for (std::uint32_t lane = 0; lane < threads; ++lane) {
        const std::array<std::uint32_t, 7> expected{
            PointerWithUpperBits[0], PointerWithUpperBits[1] & 0xffffu, TaggedPointer[0] & 0xffffff03u, TaggedPointer[1], 1u, lane > 2u && lane < 5u ? 1u : 0u, 0u,
        };
        for (std::size_t index = 0; index < (threads == WaveSize ? expected.size() : expected.size() - 1); ++index) {
            const auto actual = Output[lane * LaneStride + index];
            if (actual == expected[index]) continue;
            passed = false;
            std::printf("threads=%u lane=%u %s expected=0x%08x actual=0x%08x\n", threads, lane, Names[index], expected[index], actual);
        }
    }
    std::printf("threads=%u %s\n", threads, passed ? "passed" : "failed");
    return passed;
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const bool oneLane = Run(*device, 1);
        const bool partialWave = Run(*device, 5);
        const bool fullWave = Run(*device, WaveSize);
        return oneLane && partialWave && fullWave ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
