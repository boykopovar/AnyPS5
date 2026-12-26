#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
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

constexpr std::uint32_t Threads = 64;
constexpr std::uint32_t Stride = 4;
constexpr std::uint32_t Kept = 0x11111111u;
constexpr std::uint32_t Written = 0x22222222u;
alignas(256) std::array<std::uint32_t, Threads * Stride> Output{};

alignas(256) constexpr std::array<std::uint32_t, 19> Code{
    0xd7610005, 0x00010008, 0xd7600008, 0x00010105,
    0x34020082, 0xbe8c0309, 0xbe8d0309, 0xbf0d8008, 0xbf840001, 0xbe8c030a, 0xbf0d8108, 0xbf840001,
    0xbe8d030a, 0xbf0d8208, 0x850e0d0c, 0x7e08020e, 0xe0702000, 0x80010401, 0xbf810000,
};

void Check(AgcDriver::VulkanDevice& device, std::uint32_t selector) {
    Output.fill(0xdeadbeefu);
    const auto address = reinterpret_cast<std::uintptr_t>(Output.data());
    const std::array<std::uint32_t, 11> userData{
        0u, 0u, 0u, 0u,
        static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (4u << 16u), static_cast<std::uint32_t>(Output.size()), 0x01016facu,
        selector, Kept, Written,
    };
    const std::span<const std::uint32_t> code(Code);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0, {false, false, false}, false, 1};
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
    const auto first = (selector & 1u) != 0u ? Written : Kept;
    const auto second = (selector & 2u) != 0u ? Written : Kept;
    const auto expected = (selector & 4u) != 0u ? first : second;
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto actual = Output[tid * Stride];
        Require(actual == expected, "select distinct definitions: selector " + std::to_string(selector) + ", thread " + std::to_string(tid) + " is " + std::to_string(actual) + ", expected " + std::to_string(expected));
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        for (std::uint32_t selector = 0; selector < 8u; ++selector) Check(*device, selector);
        std::puts("select distinct definitions tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
