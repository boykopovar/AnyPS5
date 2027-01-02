#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <span>
#include <spirv/unified1/spirv.hpp>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 64;
constexpr std::uint32_t Workgroups = 256;
constexpr std::uint32_t Rounds = 200;
constexpr std::uint32_t Leaves = Threads * Workgroups;
constexpr std::size_t CounterBase = 0x200000;
constexpr std::size_t UsedBytes = CounterBase + Leaves * 4u;
constexpr std::size_t BlockBytes = 0x220000;

alignas(256) constexpr std::array<std::uint32_t, 32> Code{
    0x34020088u, 0x4a020204u, 0x4a0202ffu, 0x00004000u, 0x7e040281u, 0x34060286u, 0xe0701000u, 0x80000203u,
    0xbbfd0000u, 0x2c080281u, 0x340a0882u, 0x4a0a0affu, 0x00200000u, 0x7e0c0281u, 0xe0c85000u, 0x80000605u,
    0xbf8c3f70u, 0x7daa0c80u, 0xbf88000cu, 0x3a0e0281u, 0x340e0e86u, 0xe030d000u, 0x80000807u, 0xbf8c3f70u,
    0x4a041102u, 0x7e020304u, 0x34060286u, 0xe0705000u, 0x80000203u, 0x7daa0281u, 0xbf89ffe9u, 0xbf810000u,
};

std::uint32_t Word(const std::uint8_t* data, std::size_t offset) {
    std::uint32_t value = 0;
    std::memcpy(&value, data + offset, sizeof(value));
    return value;
}

std::uint32_t Value(const std::uint8_t* data, std::uint32_t node) {
    return Word(data, std::size_t{node} * 64u);
}

std::uint32_t FencesBeforeAtomic(std::span<const std::uint32_t> words, std::uint32_t semantics) {
    std::unordered_map<std::uint32_t, std::uint32_t> constants;
    std::uint32_t fences = 0;
    for (std::size_t at = 5; at < words.size() && (words[at] >> 16u) != 0; at += words[at] >> 16u) {
        const auto op = words[at] & 0xffffu;
        if (op == spv::OpConstant) constants[words[at + 2]] = words[at + 3];
        if (op == spv::OpMemoryBarrier) fences += constants.at(words[at + 1]) == spv::ScopeDevice && constants.at(words[at + 2]) == semantics;
        if (op == spv::OpAtomicIAdd) return fences;
    }
    throw std::runtime_error("store before atomic: the program has no atomic add");
}

ShaderRecompiler::RecompileResult Compile(const AgcDriver::VulkanDevice& device, const std::uint8_t* data, bool spanned) {
    const auto buffer = reinterpret_cast<std::uintptr_t>(data);
    const std::vector<std::uint32_t> userData{static_cast<std::uint32_t>(buffer), static_cast<std::uint32_t>((buffer >> 32u) & 0xffffu), static_cast<std::uint32_t>(UsedBytes), 0x31016facu};
    const auto address = reinterpret_cast<std::uintptr_t>(Code.data());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{address, std::as_bytes(std::span(Code))}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0, {true, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, address, Code, 0, {}},
        {64, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    if (!spanned) request.target.spannedWaves = false;
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void Run(AgcDriver::VulkanDevice& device, std::uint8_t* data, bool spanned) {
    const auto result = Compile(device, data, spanned);
    const std::string mode = result.fullSubgroups ? "spanned" : "two-lane";
    std::uint32_t stale = 0;
    for (std::uint32_t round = 0; round < Rounds; ++round) {
        std::memset(data, 0, BlockBytes);
        device.Dispatch(result, Workgroups, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Code.data()));
        device.WaitIdle();
        for (std::uint32_t leaf = Leaves; leaf < 2u * Leaves; ++leaf) Require(Value(data, leaf) == 1u, mode + ": leaf " + std::to_string(leaf) + " was not stored");
        for (std::uint32_t node = 1; node < Leaves; ++node) {
            const auto seen = Word(data, CounterBase + std::size_t{node} * 4u);
            Require(seen == 2u, mode + ": node " + std::to_string(node) + " was reached by " + std::to_string(seen) + " children, expected 2");
            stale += Value(data, node) != Value(data, 2u * node) + Value(data, 2u * node + 1u);
        }
    }
    std::printf("%s: %u stale sibling loads in %u rounds\n", mode.c_str(), stale, Rounds);
    Require(stale == 0, mode + ": " + std::to_string(stale) + " lanes saw their sibling's count and then loaded the value from before its store");
    const std::uint32_t memory = device.Target().deviceAtomicWorkgroupMemoryBarriers ? spv::MemorySemanticsWorkgroupMemoryMask : spv::MemorySemanticsUniformMemoryMask | spv::MemorySemanticsImageMemoryMask;
    if (result.fullSubgroups) return;
    const auto fences = FencesBeforeAtomic(result.spirv.Words(), spv::MemorySemanticsAcquireReleaseMask | memory);
    Require(device.Target().deviceAtomicWorkgroupMemoryBarriers || fences <= 1, mode + ": " + std::to_string(fences) + " release barriers at one s_waitcnt_vscnt");
    Require(fences != 0, mode + ": no device-scope release barrier for buffers and images at s_waitcnt_vscnt before the atomic");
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
#ifdef _WIN32
        auto* data = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        auto* data = static_cast<std::uint8_t*>(std::aligned_alloc(65536, BlockBytes));
#endif
        Require(data != nullptr, "store before atomic: cannot allocate the guest block");
        Run(*device, data, false);
        if (device->ComputeFullSubgroups()) Run(*device, data, true);
        std::puts("store before atomic tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
