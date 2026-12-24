#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <cstdio>
#include <iostream>
#include <span>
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

void Run(AgcDriver::VulkanDevice& device, bool spanned) {
    Slots.fill(0xdeadbeefu);
    const auto buffer = reinterpret_cast<std::uintptr_t>(Slots.data());
    const std::vector<std::uint32_t> userData{static_cast<std::uint32_t>(buffer), static_cast<std::uint32_t>((buffer >> 32u) & 0xffffu), static_cast<std::uint32_t>(sizeof(Slots)), 0x31016facu};
    const auto address = reinterpret_cast<std::uintptr_t>(Code.data());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{address, std::as_bytes(std::span(Code))}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, address, Code, 0, {}},
        {Lanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    if (device.ComputeFullSubgroups()) request.target.subgroupSize = HostLanes;
    request.target.spannedWaves = spanned;
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    Require(result.fullSubgroups == spanned, spanned ? "the program did not span two host subgroups" : "the program spans two host subgroups without being asked to");
    device.Dispatch(result, 1, 1, 1, {}, address);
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
        if (!spannable) std::puts("spanned mode skipped: the device has no full 32-lane compute subgroups");
        for (const bool spanned : {false, true}) {
            if (spanned && !spannable) continue;
            for (std::uint32_t round = 0; round < Rounds; ++round) {
                Run(*device, spanned);
                Check(spanned);
            }
        }
        std::printf("wave store and load tests passed (two-lane%s)\n", spannable ? " and spanned" : "");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
