#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Results = 8;
alignas(256) std::array<std::uint32_t, Threads * Results> Output{};

alignas(256) constexpr std::array<std::uint32_t, 34> Code{
    0x7e020280, 0x7e040280, 0x7e0a0280, 0x34120085, 0xbefe03f4, 0x7e020281, 0xbefe03c1, 0xbe943cf2,
    0x7e040281, 0xbefe03c1, 0xbeea03f0, 0xd5010003, 0x01a90280, 0xbe950381, 0x886af715, 0xd5010004,
    0x01a90280, 0x8a7ef27e, 0x7e0a0281, 0xbefe03c1, 0xbeea03f8, 0xd5010006, 0x01a90280, 0x896af17e,
    0xd5010007, 0x01a90280, 0xbe9603f6, 0xd5010008, 0x00590280, 0xe0781000, 0x80000109, 0xe0781010,
    0x80000509, 0xbf810000,
};

struct Case {
    const char* name;
    std::uint32_t mask;
};

constexpr std::array<Case, Results> Cases{{
    {"s_mov_b32 exec_lo, 2.0", std::bit_cast<std::uint32_t>(2.0f)},
    {"s_and_saveexec_b32 s20, 1.0", std::bit_cast<std::uint32_t>(1.0f)},
    {"s_mov_b32 vcc_lo, 0.5", std::bit_cast<std::uint32_t>(0.5f)},
    {"s_or_b32 vcc_lo, s21, -4.0", std::bit_cast<std::uint32_t>(-4.0f) | 1u},
    {"s_andn2_b32 exec_lo, exec_lo, 1.0", ~std::bit_cast<std::uint32_t>(1.0f)},
    {"s_mov_b32 vcc_lo, 0.15915494", 0x3e22f983u},
    {"s_xor_b32 vcc_lo, exec_lo, -0.5", ~std::bit_cast<std::uint32_t>(-0.5f)},
    {"s_mov_b32 s22, 4.0", std::bit_cast<std::uint32_t>(4.0f)},
}};

void Run(AgcDriver::VulkanDevice& device) {
    Output.fill(0xdeadbeefu);
    const auto address = reinterpret_cast<std::uintptr_t>(Output.data());
    const std::vector<std::uint32_t> userData{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), static_cast<std::uint32_t>(sizeof(Output)), 0x31016facu};
    const std::span<const std::uint32_t> code(Code);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void Check() {
    for (std::uint32_t index = 0; index < Results; ++index) {
        std::uint32_t lanes = 0;
        for (std::uint32_t lane = 0; lane < Threads; ++lane) {
            const auto value = Output[lane * Results + index];
            Require(value <= 1u, std::string(Cases[index].name) + " left lane " + std::to_string(lane) + " unwritten");
            lanes |= value << lane;
        }
        char text[64];
        std::snprintf(text, sizeof(text), " selected the lanes 0x%08x, expected 0x%08x", lanes, Cases[index].mask);
        Require(lanes == Cases[index].mask, Cases[index].name + std::string(text));
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Run(*device);
        Check();
        std::puts("wave32 float constant mask tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
