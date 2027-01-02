#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <span>
#include <string>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

alignas(256) std::array<std::uint32_t, 8> Output{};
alignas(256) constexpr std::array<std::uint32_t, 32> Code{
    0xbeea0380u, 0xbeeb0380u, 0xbe8803fbu, 0xbeea0385u, 0xbe8903fbu, 0xbeea0380u, 0xbeeb0381u, 0xbe8a03fbu,
    0xbf060909u, 0xbe8b03fdu, 0xbf070909u, 0xbe8c03fdu, 0xbe8d03fcu, 0xbe94037eu, 0xbefe0380u, 0xbe8e03fcu,
    0xbefe0314u, 0xbe8f0387u, 0xbe8f037du, 0x7e020208u, 0x7e040209u, 0x7e06020au, 0x7e08020bu, 0x7e0a020cu,
    0x7e0c020du, 0x7e0e020eu, 0x7e10020fu, 0xe0780000u, 0x80000100u, 0xe0780010u, 0x80000500u, 0xbf810000u
};
constexpr std::array<const char*, 8> Cases{
    "src_vccz with VCC clear", "src_vccz with VCC_LO set", "src_vccz with only VCC_HI set", "src_scc after an equal compare",
    "src_scc after an unequal compare", "src_execz with every lane on", "src_execz with EXEC_LO clear", "the null source"
};

void run(AgcDriver::VulkanDevice& device, std::uint32_t waveSize, const std::array<std::uint32_t, 8>& expected) {
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    const std::span<const std::uint32_t> code(Code);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{waveSize, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0u, {}},
        {waveSize, 0u, output, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0u, 0u, 0u, 128u}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    Output.fill(0xdeadbeefu);
    device.Dispatch(result, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    for (std::size_t index = 0; index < Output.size(); ++index) {
        Require(Output[index] == expected[index], "wave" + std::to_string(waveSize) + " " + Cases[index] + " read " +
            std::to_string(Output[index]) + ", expected " + std::to_string(expected[index]));
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (device->Target().subgroupSize < 32u) {
            std::printf("skipped, subgroup size %u cannot hold a wave32\n", device->Target().subgroupSize);
            return VulkanTestSkipped;
        }
        run(*device, 32u, {1u, 0u, 1u, 1u, 0u, 0u, 1u, 0u});
        run(*device, 64u, {1u, 0u, 0u, 1u, 0u, 0u, 0u, 0u});
        std::puts("src_vccz, src_scc, src_execz and null read their wave32 and wave64 values");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
