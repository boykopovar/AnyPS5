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

ShaderRecompiler::RecompileResult Compile(const AgcDriver::VulkanDevice& device, bool spanned, std::uint32_t threads, std::array<std::uint32_t, 3> partialThreads) {
    const auto buffer = reinterpret_cast<std::uintptr_t>(Slots.data());
    const std::vector<std::uint32_t> userData{static_cast<std::uint32_t>(buffer), static_cast<std::uint32_t>((buffer >> 32u) & 0xffffu), static_cast<std::uint32_t>(sizeof(Slots)), 0x31016facu};
    const auto address = reinterpret_cast<std::uintptr_t>(Code.data());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{address, std::as_bytes(std::span(Code))}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{threads, 1, 1}, 0, {false, false, false}, false, 1, partialThreads};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, address, Code, 0, {}},
        {Lanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    if (device.ComputeFullSubgroups()) request.target.subgroupSize = HostLanes;
    request.target.spannedWaves = spanned;
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

std::uint32_t ControlBarriers(std::span<const std::uint32_t> words) {
    std::uint32_t barriers = 0;
    for (std::size_t at = 5; at < words.size() && (words[at] >> 16u) != 0; at += words[at] >> 16u) {
        if ((words[at] & 0xffffu) == spv::OpControlBarrier) ++barriers;
    }
    return barriers;
}

void CheckBarriers(const AgcDriver::VulkanDevice& device) {
    const auto single = Compile(device, true, Lanes, {});
    Require(single.fullSubgroups && ControlBarriers(single.spirv.Words()) == 1u, "a workgroup of one wave did not get one barrier for its s_waitcnt_vscnt");
    const auto split = Compile(device, true, Lanes * 2u, {});
    Require(split.fullSubgroups && ControlBarriers(split.spirv.Words()) == 1u, "a workgroup split into its waves did not get one barrier for its s_waitcnt_vscnt");
    const auto several = Compile(device, true, Lanes * 2u, {Lanes * 3u, 1, 1});
    Require(several.fullSubgroups && ControlBarriers(several.spirv.Words()) == 0u, "a workgroup that keeps two waves got a barrier for the s_waitcnt_vscnt of one");
}

void Run(AgcDriver::VulkanDevice& device, bool spanned) {
    Slots.fill(0xdeadbeefu);
    const auto result = Compile(device, spanned, Lanes, {});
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
        CheckBarriers(*device);
        std::puts("wave store and load tests passed (two-lane and spanned)");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
