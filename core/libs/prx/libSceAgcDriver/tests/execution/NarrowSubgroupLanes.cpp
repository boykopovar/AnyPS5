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
#include <cstdlib>
#include <iostream>
#include <span>
#include <spirv/unified1/spirv.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Waves = 2;
constexpr std::uint32_t Slots = 8;
alignas(256) std::array<std::uint32_t, 64 * Waves * Slots> Output{};

alignas(256) constexpr std::array<std::uint32_t, 33> Wave32Code{
    0x34020085u, 0x7e040280u, 0xe0701000u, 0x80010201u, 0xbefe03ffu, 0x80010003u, 0x7e040281u, 0xe0701000u,
    0x80010201u, 0xbefe03c1u, 0xd7650004u, 0x000100c1u, 0xe0701004u, 0x80010401u, 0x7e060280u, 0xbe880387u,
    0xd7610003u, 0x00011a08u, 0xe0701008u, 0x80010301u, 0x7e0a0280u, 0x7e0a02fau, 0x1d00b104u, 0xe070100cu,
    0x80010501u, 0x7d880894u, 0x876aff6au, 0x0000ff0fu, 0xd5010006u, 0x01a90280u, 0xe0701010u, 0x80010601u,
    0xbf810000u
};

alignas(256) constexpr std::array<std::uint32_t, 40> Wave64Code{
    0x34020085u, 0x7e040280u, 0xe0701000u, 0x80010201u, 0xbefe03ffu, 0x80010003u, 0xbeff03ffu, 0x00000101u,
    0x7e040281u, 0xe0701000u, 0x80010201u, 0xbefe04c1u, 0xd7650004u, 0x000100c1u, 0xd7660004u, 0x000208c1u,
    0xe0701004u, 0x80010401u, 0x7e060280u, 0xbe880387u, 0xd7610003u, 0x00015a08u, 0xe0701008u, 0x80010301u,
    0x7e0a0280u, 0x7e0a02fau, 0x5d00b104u, 0xe070100cu, 0x80010501u, 0x7d8808acu, 0xbe8a03ffu, 0x0000ff0fu,
    0xbe8b03ffu, 0x0000ff0fu, 0x87ea0a6au, 0xd5010006u, 0x01a90280u, 0xe0701010u, 0x80010601u, 0xbf810000u
};

alignas(256) constexpr std::array<std::uint32_t, 10> MaskedStoreCode{
    0x34020085u, 0x7e040280u, 0xe0701000u, 0x80010201u, 0xbefe03ffu, 0x80010003u, 0x7e040281u, 0xe0701000u,
    0x80010201u, 0xbf810000u
};

alignas(256) constexpr std::array<std::uint32_t, 12> MaskedStoreWave64Code{
    0x34020085u, 0x7e040280u, 0xe0701000u, 0x80010201u, 0xbefe03ffu, 0x80010003u, 0xbeff03ffu, 0x00000101u,
    0x7e040281u, 0xe0701000u, 0x80010201u, 0xbf810000u
};

constexpr std::array<const char*, 5> Names{"store under s_mov_b32 exec", "v_mbcnt of all lanes", "v_writelane_b32", "v_mov_b32_dpp with row and bank masks", "v_cndmask_b32 of v_cmp vcc and a literal"};

std::array<std::uint32_t, 5> Expected(std::uint32_t lane, std::uint32_t waveSize) {
    const bool wide = waveSize == 64u;
    const bool stored = lane == 0u || lane == 1u || lane == 16u || lane == 31u || (wide && (lane == 32u || lane == 40u));
    const std::uint32_t rows = wide ? 0x5u : 0x1u;
    const bool dppWritten = ((rows >> (lane >> 4u)) & 1u) != 0u && ((0xdu >> ((lane >> 2u) & 3u)) & 1u) != 0u;
    const std::uint32_t low = lane & 31u;
    const bool vcc = lane < (wide ? 44u : 20u) && (low < 4u || (low >= 8u && low < 16u));
    return {stored ? 1u : 0u, lane, lane == (wide ? 45u : 13u) ? 7u : 0u, dppWritten ? lane ^ 1u : 0u, vcc ? 1u : 0u};
}

bool ReadsSubgroupLane(std::span<const std::uint32_t> spirv) {
    for (std::size_t cursor = 5; cursor < spirv.size() && (spirv[cursor] >> 16u) != 0u; cursor += spirv[cursor] >> 16u) {
        if ((spirv[cursor] & 0xffffu) == spv::OpDecorate && spirv[cursor + 2u] == spv::DecorationBuiltIn && spirv[cursor + 3u] == spv::BuiltInSubgroupLocalInvocationId) return true;
    }
    return false;
}

bool HasSubgroupOperation(std::span<const std::uint32_t> spirv) {
    for (std::size_t cursor = 5; cursor < spirv.size() && (spirv[cursor] >> 16u) != 0u; cursor += spirv[cursor] >> 16u) {
        const auto op = spirv[cursor] & 0xffffu;
        if (op >= spv::OpGroupNonUniformElect && op <= spv::OpGroupNonUniformQuadSwap) return true;
    }
    return false;
}

void Run(AgcDriver::VulkanDevice& device, std::uint32_t waveSize, std::span<const std::uint32_t> code, bool sampled = false, std::size_t slots = Names.size()) {
    constexpr std::uint32_t SampleSlot = 5;
    const std::uint32_t threads = waveSize * Waves;
    Output.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(8, 0u);
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    if (sampled) {
        AddImplicitSampleUserData(userData);
        code = WithImplicitSample(code, SampleSlot * 4u);
    }
    const std::string name = "narrow subgroup lanes wave" + std::to_string(waveSize) + (sampled ? " with an implicit sample" : "");
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {waveSize, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    Require(!ReadsSubgroupLane(result.spirv.Copy()) || HasSubgroupOperation(result.spirv.Copy()), "narrow subgroup lanes wave" + std::to_string(waveSize) + " reads its lane from a subgroup that no subgroup operation keeps whole");
    const char* singleLane = std::getenv("APS5_SINGLE_LANE");
    const bool oneLane = waveSize == 64u && singleLane != nullptr && std::string_view(singleLane) == "all";
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    for (std::uint32_t tid = 0; tid < threads; ++tid) {
        const auto lane = tid % waveSize;
        const auto expected = Expected(lane, waveSize);
        for (std::size_t slot = 0; slot < slots; ++slot) {
            const auto actual = Output[tid * Slots + slot];
            Require(actual == expected[slot], name + " thread " + std::to_string(tid) + " (lane " + std::to_string(lane) + ") " + Names[slot] + " is " + Hex(actual) + ", expected " + Hex(expected[slot]));
        }
        if (sampled) Require(Output[tid * Slots + SampleSlot] == ExpectedImplicitSample(device.Target()), name + " thread " + std::to_string(tid) + " image_sample is " + Hex(Output[tid * Slots + SampleSlot]) + ", expected " + Hex(ExpectedImplicitSample(device.Target())));
    }
    std::printf("%s: %u threads in %u waves%s on %u-lane host subgroups passed\n", name.c_str(), threads, Waves, oneLane ? " at one lane per invocation" : "", device.Target().subgroupSize);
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
        Run(*device, 32u, MaskedStoreCode, false, 1u);
        Run(*device, 64u, MaskedStoreWave64Code, false, 1u);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
