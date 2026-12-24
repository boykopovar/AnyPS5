#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <limits>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Results = 5;
constexpr std::uint32_t GroupDwords = 0x200;
constexpr std::array<std::uint32_t, 3> Groups{3, 2, 1};
constexpr std::uint32_t RowThreads = 8;
alignas(256) std::array<std::uint32_t, GroupDwords * Groups[0] * Groups[1]> Output{};
std::vector<std::string> Mismatches;

alignas(256) constexpr std::array<std::uint32_t, 65> ReductionWave32{
    0x34060283u, 0x4a060103u, 0x4c0a06ffu, 0x00000064u, 0x7e0a0d05u, 0xbe943dc1u, 0x7e0c02ffu, 0x7f800000u,
    0xd7650008u, 0x000100c1u, 0xbefe0314u, 0x7e0c0305u, 0xbefe03c1u, 0x7e0e02fau, 0xff016106u, 0x1e0c0f06u,
    0x7e0e02fau, 0xff016206u, 0x1e0c0f06u, 0x7e0e02fau, 0xff016406u, 0x1e0c0f06u, 0x7e0e02fau, 0xff016806u,
    0x1e0c0f06u, 0xd7780007u, 0x02010106u, 0x1e0c0f06u, 0xd7780009u, 0x02010108u, 0xd7600016u, 0x00010106u,
    0xd7600017u, 0x00012106u, 0xd7600018u, 0x00013f08u, 0xbefe0314u, 0x7e0e0217u, 0x1e140e16u, 0x7e160218u,
    0x7e180309u, 0x93198311u, 0x81191019u, 0x931aff19u, 0x00000800u, 0x341a0290u, 0x381a010du, 0x8f199819u,
    0x381a1a19u, 0x361c069fu, 0x4c1c1d08u, 0x4a1c070eu, 0x16081c94u, 0x4a08081au, 0xe0701000u, 0x80000a04u,
    0xe0701004u, 0x80000b04u, 0xe0701008u, 0x80000c04u, 0xe070100cu, 0x80000d04u, 0xe0701010u, 0x80000804u,
    0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 67> ReductionWave64{
    0x34060283u, 0x4a060103u, 0x4c0a06ffu, 0x00000064u, 0x7e0a0d05u, 0xbe9425c1u, 0x7e0c02ffu, 0x7f800000u,
    0xd7650008u, 0x000100c1u, 0xd7660008u, 0x000210c1u, 0xbefe0414u, 0x7e0c0305u, 0xbefe04c1u, 0x7e0e02fau,
    0xff016106u, 0x1e0c0f06u, 0x7e0e02fau, 0xff016206u, 0x1e0c0f06u, 0x7e0e02fau, 0xff016406u, 0x1e0c0f06u,
    0x7e0e02fau, 0xff016806u, 0x1e0c0f06u, 0xd7780007u, 0x02010106u, 0x1e0c0f06u, 0xd7780009u, 0x02010108u,
    0xd7600016u, 0x00010106u, 0xd7600017u, 0x00014106u, 0xd7600018u, 0x00017f08u, 0xbefe0414u, 0x7e0e0217u,
    0x1e140e16u, 0x7e160218u, 0x7e180309u, 0x93198311u, 0x81191019u, 0x931aff19u, 0x00000800u, 0x341a0290u,
    0x381a010du, 0x8f199819u, 0x381a1a19u, 0x361c06bfu, 0x4c1c1d08u, 0x4a1c070eu, 0x16081c94u, 0x4a08081au,
    0xe0701000u, 0x80000a04u, 0xe0701004u, 0x80000b04u, 0xe0701008u, 0x80000c04u, 0xe070100cu, 0x80000d04u,
    0xe0701010u, 0x80000804u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 42> DataShareWave32{
    0x34060283u, 0x4a060103u, 0xbe943dc1u, 0xd7650008u, 0x000100c1u, 0x4a0a10ffu, 0x00000064u, 0xd8d47c1fu,
    0x0a000005u, 0x3a0c1090u, 0x340c0c82u, 0xdacc0000u, 0x0b000506u, 0x3a0e1088u, 0x340e0e82u, 0xdac80000u,
    0x0c000507u, 0xbefe0314u, 0x93198311u, 0x81191019u, 0x931aff19u, 0x00000800u, 0x341a0290u, 0x381a010du,
    0x8f199819u, 0x381a1a19u, 0x361c069fu, 0x4c1c1d08u, 0x4a1c070eu, 0x16081c94u, 0x4a08081au, 0xe0701000u,
    0x80000a04u, 0xe0701004u, 0x80000b04u, 0xe0701008u, 0x80000c04u, 0xe070100cu, 0x80000d04u, 0xe0701010u,
    0x80000804u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 44> DataShareWave64{
    0x34060283u, 0x4a060103u, 0xbe9425c1u, 0xd7650008u, 0x000100c1u, 0xd7660008u, 0x000210c1u, 0x4a0a10ffu,
    0x00000064u, 0xd8d47c1fu, 0x0a000005u, 0x3a0c1090u, 0x340c0c82u, 0xdacc0000u, 0x0b000506u, 0x3a0e1088u,
    0x340e0e82u, 0xdac80000u, 0x0c000507u, 0xbefe0414u, 0x93198311u, 0x81191019u, 0x931aff19u, 0x00000800u,
    0x341a0290u, 0x381a010du, 0x8f199819u, 0x381a1a19u, 0x361c06bfu, 0x4c1c1d08u, 0x4a1c070eu, 0x16081c94u,
    0x4a08081au, 0xe0701000u, 0x80000a04u, 0xe0701004u, 0x80000b04u, 0xe0701008u, 0x80000c04u, 0xe070100cu,
    0x80000d04u, 0xe0701010u, 0x80000804u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 40> ReversedWave32{
    0x34060283u, 0x4a060103u, 0xbe943dc1u, 0xd7650008u, 0x000100c1u, 0x4a0a10ffu, 0x00000064u, 0x7e0c02ffu,
    0x80000000u, 0x34140afau, 0xff016f08u, 0x30160cfau, 0xff016f08u, 0x4e180afau, 0xff016f08u, 0xbefe0314u,
    0x93198311u, 0x81191019u, 0x931aff19u, 0x00000800u, 0x341a0290u, 0x381a010du, 0x8f199819u, 0x381a1a19u,
    0x361c069fu, 0x4c1c1d08u, 0x4a1c070eu, 0x16081c94u, 0x4a08081au, 0xe0701000u, 0x80000a04u, 0xe0701004u,
    0x80000b04u, 0xe0701008u, 0x80000c04u, 0xe070100cu, 0x80000d04u, 0xe0701010u, 0x80000804u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 42> ReversedWave64{
    0x34060283u, 0x4a060103u, 0xbe9425c1u, 0xd7650008u, 0x000100c1u, 0xd7660008u, 0x000210c1u, 0x4a0a10ffu,
    0x00000064u, 0x7e0c02ffu, 0x80000000u, 0x34140afau, 0xff016f08u, 0x30160cfau, 0xff016f08u, 0x4e180afau,
    0xff016f08u, 0xbefe0414u, 0x93198311u, 0x81191019u, 0x931aff19u, 0x00000800u, 0x341a0290u, 0x381a010du,
    0x8f199819u, 0x381a1a19u, 0x361c06bfu, 0x4c1c1d08u, 0x4a1c070eu, 0x16081c94u, 0x4a08081au, 0xe0701000u,
    0x80000a04u, 0xe0701004u, 0x80000b04u, 0xe0701008u, 0x80000c04u, 0xe070100cu, 0x80000d04u, 0xe0701010u,
    0x80000804u, 0xbf810000u,
};

using Names = std::array<const char*, Results>;
constexpr Names ReductionNames{"minimum over the wave", "v_readlane_b32 of the last lane", "v_permlanex16_b32", "group and thread id", "lane"};
constexpr Names DataShareNames{"ds_swizzle_b32", "ds_bpermute_b32", "ds_permute_b32", "group and thread id", "lane"};
constexpr Names ReversedNames{"v_lshlrev_b32 with DPP", "v_ashrrev_i32 with DPP", "v_subrev_nc_u32 with DPP", "group and thread id", "lane"};

enum class Program { Reduction, DataShare, Reversed };

struct ProgramInfo {
    const char* label;
    const Names& names;
    std::span<const std::uint32_t> wave32;
    std::span<const std::uint32_t> wave64;
};

const ProgramInfo& Info(Program program) {
    static const std::array<ProgramInfo, 3> programs{{
        {"reduction", ReductionNames, ReductionWave32, ReductionWave64},
        {"data share", DataShareNames, DataShareWave32, DataShareWave64},
        {"reversed operands", ReversedNames, ReversedWave32, ReversedWave64},
    }};
    return programs.at(static_cast<std::size_t>(program));
}

struct Case {
    Program program;
    std::uint32_t waveSize;
    std::uint32_t rows;
};

constexpr std::array<std::array<std::uint32_t, 2>, 7> Shapes{{{32, 1}, {32, 2}, {32, 3}, {32, 5}, {64, 4}, {64, 6}, {64, 12}}};

std::vector<Case> Cases() {
    std::vector<Case> cases;
    for (const auto program : {Program::Reduction, Program::DataShare, Program::Reversed}) {
        for (const auto& [waveSize, rows] : Shapes) cases.push_back({program, waveSize, rows});
    }
    return cases;
}

std::array<std::uint32_t, Results> Expected(const Case& test, std::uint32_t group, std::uint32_t thread) {
    const auto threads = test.rows * RowThreads;
    const auto lane = thread % test.waveSize;
    const auto last = std::min(threads, thread - lane + test.waveSize) - 1u;
    const auto id = (group << 24u) | ((thread / RowThreads) << 16u) | (thread % RowThreads);
    if (test.program == Program::DataShare) return {100u + (lane ^ 31u), 100u + (lane ^ 16u), 100u + (lane ^ 8u), id, lane};
    if (test.program == Program::Reversed) {
        const auto other = lane ^ 15u;
        return {(100u + other) << (lane & 31u), static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::min() >> (lane & 31u)), 100u + other - lane, id, lane};
    }
    return {std::bit_cast<std::uint32_t>(100.0f - static_cast<float>(last)), test.waveSize - 1u, (lane & ~15u) ^ 16u, id, lane};
}

std::span<const std::uint32_t> Code(const Case& test) {
    const auto& info = Info(test.program);
    return test.waveSize == 32u ? info.wave32 : info.wave64;
}

ShaderRecompiler::RecompileResult Translate(const Case& test, const ShaderRecompiler::SpirvTarget& target) {
    const auto code = Code(test);
    std::vector<std::uint32_t> userData(16, 0u);
    const auto outputAddress = reinterpret_cast<std::uintptr_t>(Output.data());
    const std::array<std::uint32_t, 4> output{static_cast<std::uint32_t>(outputAddress), static_cast<std::uint32_t>((outputAddress >> 32u) & 0xffffu), static_cast<std::uint32_t>(sizeof(Output)), 0x31016facu};
    std::copy(output.begin(), output.end(), userData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{RowThreads, test.rows, 1}, 0u, {true, true, false}, false, 2};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {test.waveSize, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

std::string Label(const Case& test, std::uint32_t hostLanes) {
    return std::string(Info(test.program).label) + " in wave" + std::to_string(test.waveSize) + " with " + std::to_string(test.rows * RowThreads) + " threads on " + std::to_string(hostLanes) + " host lanes";
}

void CheckGroupSize(const Case& test, std::uint32_t hostLanes) {
    static constexpr std::array<std::uint32_t, 5> capabilities{spv::CapabilityShader, spv::CapabilityInt64, spv::CapabilityGroupNonUniform, spv::CapabilityGroupNonUniformBallot, spv::CapabilityGroupNonUniformShuffle};
    ShaderRecompiler::SpirvTarget target{};
    target.vulkanVersion = VK_API_VERSION_1_1;
    target.spirvVersion = 0x00010300u;
    target.subgroupSize = hostLanes;
    target.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
    target.supportedCapabilities = capabilities;
    target.maxWorkgroupSize = {1024, 1024, 64};
    target.maxWorkgroupInvocations = 1024;
    target.maxWorkgroupSharedMemoryBytes = 32768;
    const auto result = Translate(test, target);
    const auto words = result.spirv.Words();
    std::uint32_t invocations = 0;
    for (std::size_t offset = 5; offset < words.size(); offset += words[offset] >> 16u) {
        if ((words[offset] & 0xffffu) == spv::OpExecutionMode && words[offset + 2] == spv::ExecutionModeLocalSize) invocations = words[offset + 3] * words[offset + 4] * words[offset + 5];
    }
    const auto waves = (test.rows * RowThreads + test.waveSize - 1u) / test.waveSize;
    const auto lanes = test.waveSize > hostLanes ? 2u : 1u;
    if (invocations != waves * test.waveSize / lanes) Mismatches.push_back(Label(test, hostLanes) + ": the group has " + std::to_string(invocations) + " invocations, not whole waves");
}

void Run(AgcDriver::VulkanDevice& device, const Case& test, const ShaderRecompiler::SpirvTarget& target) {
    Output.fill(0u);
    device.Dispatch(Translate(test, target), Groups[0], Groups[1], Groups[2], {}, reinterpret_cast<std::uintptr_t>(Code(test).data()));
    device.WaitIdle();
    const auto& names = Info(test.program).names;
    for (std::uint32_t group = 0; group < Groups[0] * Groups[1]; ++group) {
        for (std::uint32_t thread = 0; thread < test.rows * RowThreads; ++thread) {
            const auto expected = Expected(test, group, thread);
            for (std::uint32_t index = 0; index < Results; ++index) {
                const auto actual = Output[group * GroupDwords + thread * Results + index];
                if (actual == expected[index]) continue;
                std::array<char, 64> values{};
                std::snprintf(values.data(), values.size(), " is 0x%08x, expected 0x%08x", actual, expected[index]);
                Mismatches.push_back(Label(test, target.subgroupSize) + ", group " + std::to_string(group) + " thread " + std::to_string(thread) + ": " + names[index] + values.data());
            }
        }
        const auto rest = std::span{Output}.subspan(group * GroupDwords, GroupDwords).subspan(test.rows * RowThreads * Results);
        if (std::ranges::any_of(rest, [](std::uint32_t word) { return word != 0u; })) Mismatches.push_back(Label(test, target.subgroupSize) + ", group " + std::to_string(group) + ": a lane without a thread wrote its results");
    }
}

}

int main() {
    try {
        for (const auto& test : Cases()) {
            CheckGroupSize(test, 32);
            CheckGroupSize(test, 64);
        }
        const auto device = OpenVulkanTestDevice();
        const auto hostLanes = device ? device->Target().subgroupSize : 0u;
        for (const auto& test : Cases()) {
            if (hostLanes < 4u || (hostLanes < 32u && test.rows * RowThreads > test.waveSize)) continue;
            Run(*device, test, device->Target());
            if (test.waveSize == 64u && hostLanes >= 32u) Run(*device, test, device->ComputeTarget(32));
        }
        for (const auto& mismatch : Mismatches) std::cerr << mismatch << '\n';
        Require(Mismatches.empty(), std::to_string(Mismatches.size()) + " partial wave mismatches");
        if (hostLanes < 4u) {
            if (device) std::printf("skipped, %u-lane subgroups hold no DPP quad\n", hostLanes);
            return VulkanTestSkipped;
        }
        std::puts("partial wave lane read tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
