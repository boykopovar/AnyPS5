#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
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

constexpr std::uint32_t WaveLanes = 64;
constexpr std::uint32_t MaxThreads = 2u * WaveLanes;
constexpr std::uint32_t NarrowestWaveSubgroup = 32u;
constexpr std::uint32_t FirstLaneBase = 0x200u;
alignas(256) std::array<std::uint32_t, MaxThreads> Output{};

alignas(256) constexpr std::array<std::uint32_t, 32> Code{
    0xbefc03c1, 0x7e020280, 0x4a0400ff, 0x00000100, 0x4a0600ff, 0x00000200, 0x7d8800c0, 0xbefe046a,
    0xd8340000, 0x00000201, 0x87fe816a, 0xd8340000, 0x00000301, 0xbefe046a, 0xd8d80000, 0x04000001,
    0xbeea086a, 0xbefe046a, 0xd8340004, 0x00000201, 0x87fe816a, 0xd8340004, 0x00000301, 0xbefe046a,
    0xd8d80004, 0x04000001, 0xbefe04c1, 0xbf8c0000, 0x340a0082, 0xe0701000, 0x80000405, 0xbf810000,
};

void Run(AgcDriver::VulkanDevice& device, std::uint32_t threads) {
    Output.fill(0xdeadbeefu);
    const auto address = reinterpret_cast<std::uintptr_t>(Output.data());
    const std::vector<std::uint32_t> userData{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), static_cast<std::uint32_t>(sizeof(Output)), 0x31016facu};
    const std::span<const std::uint32_t> code(Code);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{threads, 1, 1}, 2048u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {WaveLanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void Check(std::uint32_t threads) {
    for (std::uint32_t lane = 0; lane < threads; ++lane) {
        const auto wave = lane / WaveLanes;
        const auto expected = FirstLaneBase + wave * WaveLanes;
        char text[160];
        std::snprintf(text, sizeof(text), "LDS wave order: in a workgroup of %u threads, lane %u of wave %u read 0x%08x, expected 0x%08x, which the wave's first lane stored last", threads, lane % WaveLanes, wave, Output[lane], expected);
        Require(Output[lane] == expected, text);
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Run(*device, WaveLanes);
        Check(WaveLanes);
        if (device->Target().subgroupSize < NarrowestWaveSubgroup) {
            std::printf("two waves in one workgroup skipped, the device's subgroups are narrower than a wave (%u lanes)\n", device->Target().subgroupSize);
            return 0;
        }
        Run(*device, MaxThreads);
        Check(MaxThreads);
        std::puts("LDS wave order tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
