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

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Results = 8;
alignas(256) std::array<std::uint32_t, Threads * Results> Output{};

alignas(256) constexpr std::array<std::uint32_t, 40> Code{
    0xbefc03c1, 0x34020085, 0x4a0400ff, 0x00000100, 0x4a0600ff, 0x00000200, 0x4a0800ff, 0x00000300,
    0x4a0a00ff, 0x00000400, 0xd8380202, 0x00030201, 0xd8d80008, 0x06000001, 0xbf8c0000, 0xd83c1010,
    0x00020301, 0xd8d81000, 0x07000001, 0xbf8c0000, 0xd9380202, 0x00040201, 0xd9d80010, 0x08000001,
    0xbf8c0000, 0xd93c0404, 0x00020401, 0xd9d80800, 0x0a000001, 0xbf8c0000, 0xd8380706, 0x00050401,
    0xd9d80018, 0x0c000001, 0xbf8c0000, 0xe0781000, 0x80000601, 0xe0781010, 0x80000a01, 0xbf810000,
};

struct Case {
    const char* name;
    std::uint32_t base;
};

constexpr std::array<Case, Results> Cases{{
    {"ds_write2_b32 to one address", 0x200u},
    {"ds_write2st64_b32 to one address", 0x100u},
    {"ds_write2_b64 to one address, low word", 0x300u},
    {"ds_write2_b64 to one address, high word", 0x400u},
    {"ds_write2st64_b64 to one address, low word", 0x100u},
    {"ds_write2st64_b64 to one address, high word", 0x200u},
    {"ds_write2_b32 to two addresses, first", 0x300u},
    {"ds_write2_b32 to two addresses, second", 0x400u},
}};

void Run(AgcDriver::VulkanDevice& device) {
    Output.fill(0xdeadbeefu);
    const auto address = reinterpret_cast<std::uintptr_t>(Output.data());
    const std::vector<std::uint32_t> userData{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), static_cast<std::uint32_t>(sizeof(Output)), 0x31016facu};
    const std::span<const std::uint32_t> code(Code);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 2048u, {false, false, false}, false, 1};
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
    for (std::uint32_t lane = 0; lane < Threads; ++lane) {
        for (std::uint32_t index = 0; index < Results; ++index) {
            const auto value = Output[lane * Results + index];
            const auto expected = Cases[index].base + lane;
            char text[96];
            std::snprintf(text, sizeof(text), " left 0x%08x in lane %u, expected 0x%08x", value, lane, expected);
            Require(value == expected, Cases[index].name + std::string(text));
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Run(*device);
        Check();
        std::puts("lds write2 same address tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
