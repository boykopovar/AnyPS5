#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <cstdio>
#include <iostream>
#include <span>
#include <spirv/unified1/spirv.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Lanes = 64;
constexpr std::uint32_t HostLanes = 32;
constexpr std::uint32_t Passes = 512;
constexpr std::uint32_t Rounds = 8;
alignas(256) std::array<std::uint32_t, Lanes * Passes> Slots{};

alignas(256) constexpr std::array<std::uint32_t, 20> Code{
    0x7e020300, 0x3a0400a0, 0x34060082, 0x34080482, 0xbe840380, 0xbe850380, 0xe0701000, 0x05000103,
    0xbbfd0000, 0xe0301000, 0x05000104, 0xbf8c3f70, 0x4a020281, 0x8005ff05, 0x00000100, 0x80048104,
    0xbf0aff04, 0x00000200, 0xbf85fff3, 0xbf810000,
};

ShaderRecompiler::RecompileResult Compile(const AgcDriver::VulkanDevice& device, bool spanned, std::uint32_t threads, bool split) {
    const auto buffer = reinterpret_cast<std::uintptr_t>(Slots.data());
    const std::vector<std::uint32_t> userData{static_cast<std::uint32_t>(buffer), static_cast<std::uint32_t>((buffer >> 32u) & 0xffffu), static_cast<std::uint32_t>(sizeof(Slots)), 0x31016facu};
    const auto address = reinterpret_cast<std::uintptr_t>(Code.data());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{address, std::as_bytes(std::span(Code))}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{threads, 1, 1}, 0, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, address, Code, 0, {}},
        {Lanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    if (device.ComputeFullSubgroups()) request.target.subgroupSize = HostLanes;
    request.target.spannedWaves = spanned;
    request.target.splitWaveGroups = split;
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

struct BarrierCount {
    std::uint32_t all = 0;
    std::uint32_t buffers = 0;
};

BarrierCount ControlBarriers(std::span<const std::uint32_t> words) {
    BarrierCount count;
    std::unordered_map<std::uint32_t, std::uint32_t> constants;
    for (std::size_t at = 5; at < words.size() && (words[at] >> 16u) != 0; at += words[at] >> 16u) {
        const auto op = words[at] & 0xffffu;
        if (op == spv::OpConstant) constants[words[at + 2]] = words[at + 3];
        if (op != spv::OpControlBarrier) continue;
        ++count.all;
        if ((constants.at(words[at + 3]) & spv::MemorySemanticsUniformMemoryMask) != 0) ++count.buffers;
    }
    return count;
}

void CheckBarriers(const AgcDriver::VulkanDevice& device, const char* name, std::uint32_t threads, bool split, std::uint32_t expected) {
    const auto result = Compile(device, true, threads, split);
    const auto count = ControlBarriers(result.spirv.Words());
    const auto found = std::string(name) + ": spanned " + std::to_string(result.fullSubgroups) + ", " + std::to_string(count.buffers) + " of " + std::to_string(count.all) + " control barriers cover buffer memory, expected " + std::to_string(expected);
    std::puts(found.c_str());
    Require(result.fullSubgroups && count.buffers == expected, found);
}

void Run(AgcDriver::VulkanDevice& device, bool spanned) {
    Slots.fill(0xdeadbeefu);
    const auto result = Compile(device, spanned, Lanes, false);
    Require(result.fullSubgroups == spanned, spanned ? "the program did not span two host subgroups" : "the program spans two host subgroups without being asked to");
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Code.data()));
    device.WaitIdle();
}

void Check(bool spanned) {
    std::uint32_t wrong = 0;
    std::string first;
    for (std::uint32_t pass = 0; pass < Passes; ++pass) {
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            const auto expected = ((pass & 1u) != 0u ? lane ^ 32u : lane) + pass;
            const auto actual = Slots[pass * Lanes + lane];
            if (actual == expected) continue;
            if (wrong++ == 0) first = "pass " + std::to_string(pass) + " lane " + std::to_string(lane) + " stored " + std::to_string(actual) + ", expected " + std::to_string(expected);
        }
    }
    Require(wrong == 0, std::string(spanned ? "spanned" : "two-lane") + ": a load after s_waitcnt_vscnt missed the store of another lane of its wave, " + std::to_string(wrong) + " wrong slots, first " + first);
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (device->Target().subgroupSize < 32) {
            std::printf("skipped, subgroup size %u cannot hold a wave32\n", device->Target().subgroupSize);
            return VulkanTestSkipped;
        }
        const bool spannable = device->ComputeFullSubgroups();
        for (const bool spanned : {false, true}) {
            if (spanned && !spannable) continue;
            for (std::uint32_t round = 0; round < Rounds; ++round) {
                Run(*device, spanned);
                Check(spanned);
            }
        }
        if (!spannable) {
            std::puts("skipped, spanned mode did not run: the device has no full 32-lane compute subgroups");
            return VulkanTestSkipped;
        }
        CheckBarriers(*device, "one wave", Lanes, false, 1);
        CheckBarriers(*device, "two waves split into two groups", Lanes * 2u, true, 1);
        CheckBarriers(*device, "two waves kept in one group", Lanes * 2u, false, 0);
        std::puts("wave store and load tests passed (two-lane and spanned)");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
