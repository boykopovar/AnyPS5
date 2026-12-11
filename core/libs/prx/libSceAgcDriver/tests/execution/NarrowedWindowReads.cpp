#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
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

alignas(256) std::array<std::uint32_t, 4> Input{};
alignas(256) std::array<std::uint32_t, 8> Output{};
alignas(256) constexpr std::array<std::uint32_t, 37> Code{
    0xe0300000u, 0x80010100u, 0xbf8c3f70u, 0x7e100501u, 0x87098308u, 0x938aff08u, 0x00020002u, 0x890b8109u,
    0x808c0985u, 0x848d8209u, 0xbf068008u, 0x850e8681u, 0x7e280281u, 0x7e2a0282u, 0x7e2c0283u, 0x7e2e0284u,
    0x7e300285u, 0x7e320286u, 0x7e340287u, 0x7e360288u, 0xbefc0309u, 0x7e3c8714u, 0xbefc030au, 0x7e3e8714u,
    0xbefc030bu, 0x7e408714u, 0xbefc030cu, 0x7e428714u, 0xbefc030du, 0x7e448714u, 0xbefc030eu, 0x7e468714u,
    0xe0780000u, 0x80001e00u, 0xe0740010u, 0x80002200u, 0xbf810000u
};
constexpr std::array<const char*, 6> Indices{
    "s_and_b32 of the selector and 3", "s_bfe_u32 of the selector's bits 2 and 3", "s_xor_b32 of the AND and 1",
    "s_sub_u32 of the AND from 5", "s_max_u32 of the AND and 2", "s_cselect_b32 of 1 and 6 on selector == 0"
};

std::array<std::uint32_t, 6> expectedFor(std::uint32_t selector) {
    const std::uint32_t low = selector & 3u;
    const std::array<std::uint32_t, 6> slots{low, (selector >> 2u) & 3u, low ^ 1u, 5u - low, std::max(low, 2u), selector == 0u ? 1u : 6u};
    std::array<std::uint32_t, 6> values{};
    for (std::size_t index = 0; index < slots.size(); ++index) values[index] = slots[index] + 1u;
    return values;
}

void run(AgcDriver::VulkanDevice& device, std::uint32_t waveSize) {
    std::vector<std::uint32_t> userData(8, 0u);
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
    std::copy(output.begin(), output.end(), userData.begin());
    std::copy(input.begin(), input.end(), userData.begin() + 4);
    const std::span<const std::uint32_t> code(Code);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{waveSize, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0u, {}},
        {waveSize, 0u, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0u, 0u, 0u, 128u}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    for (std::uint32_t selector = 0u; selector < 16u; ++selector) {
        Input.fill(selector);
        Output.fill(0xdeadbeefu);
        device.Dispatch(result, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device.WaitIdle();
        const auto expected = expectedFor(selector);
        for (std::size_t index = 0; index < expected.size(); ++index) {
            Require(Output[index] == expected[index], "wave" + std::to_string(waveSize) + " selector " + std::to_string(selector) + ": v_movrels_b32 through m0 = " +
                Indices[index] + " read " + std::to_string(Output[index]) + ", expected " + std::to_string(expected[index]));
        }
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
        run(*device, 32u);
        run(*device, 64u);
        std::puts("relative reads through bounded m0 values picked the indexed register for 16 selectors in wave32 and wave64");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
