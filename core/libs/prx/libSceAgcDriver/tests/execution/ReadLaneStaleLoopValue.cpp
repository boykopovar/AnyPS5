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

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 64;
constexpr std::uint32_t Stride = 4;
constexpr std::uint32_t Base = 0x11111111u;
constexpr std::uint32_t Iterations = 3;
alignas(256) std::array<std::uint32_t, Threads * Stride> Output{};

alignas(256) constexpr std::array<std::uint32_t, 16> Code{
    0x34020082, 0xbe8c0380,
    0x800e0c09, 0xbf0d0c08, 0xbf840002, 0xd7610005, 0x0001000e, 0xd760000f, 0x00010105,
    0x800c810c, 0xbf0a0a0c, 0xbf85fff6,
    0x7e08020f, 0xe0702000, 0x80010401, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 30> DescriptorCode{
    0x34020082, 0xbe8c0380,
    0xf4080400, 0xfa000000, 0x8f0d0c81, 0x870d080d, 0xbf840008,
    0xd7610005, 0x00010010, 0xd7610005, 0x00010211, 0xd7610005, 0x00010412, 0xd7610005, 0x00010613,
    0xd7600014, 0x00010105, 0xd7600015, 0x00010305, 0xd7600016, 0x00010505, 0xd7600017, 0x00010705,
    0x800c810c, 0xbf0a0a0c, 0xbf85ffe8,
    0x7e080209, 0xe0702000, 0x80050401, 0xbf810000,
};

void CheckDescriptor(AgcDriver::VulkanDevice& device) {
    Output.fill(0xdeadbeefu);
    const auto address = reinterpret_cast<std::uintptr_t>(Output.data());
    alignas(16) const std::array<std::uint32_t, 4> table{
        static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (4u << 16u), static_cast<std::uint32_t>(Output.size()), 0x01016facu,
    };
    const auto tableAddress = reinterpret_cast<std::uintptr_t>(table.data());
    const std::array<std::uint32_t, 11> userData{
        static_cast<std::uint32_t>(tableAddress), static_cast<std::uint32_t>(tableAddress >> 32u), 0u, 0u, 0u, 0u, 0u, 0u,
        1u, Base, Iterations,
    };
    const std::span<const std::uint32_t> code(DescriptorCode);
    const std::array<ShaderRecompiler::MemoryRegion, 2> memory{{
        {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
        {tableAddress, std::as_bytes(std::span(table))},
    }};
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
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        Require(Output[tid * Stride] == Base, "a buffer descriptor loaded and spilled in a loop, thread " + std::to_string(tid) + " is " + std::to_string(Output[tid * Stride]) + ", expected " + std::to_string(Base));
    }
}

void Check(AgcDriver::VulkanDevice& device, std::uint32_t writes) {
    Output.fill(0xdeadbeefu);
    const auto address = reinterpret_cast<std::uintptr_t>(Output.data());
    const std::array<std::uint32_t, 11> userData{
        0u, 0u, 0u, 0u,
        static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (4u << 16u), static_cast<std::uint32_t>(Output.size()), 0x01016facu,
        writes, Base, Iterations,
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
    const auto expected = Base + static_cast<std::uint32_t>(std::bit_width(writes)) - 1u;
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto actual = Output[tid * Stride];
        Require(actual == expected, "lane written in the iterations of mask " + std::to_string(writes) + ", thread " + std::to_string(tid) + " is " + std::to_string(actual) + ", expected " + std::to_string(expected));
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        for (const std::uint32_t writes : {1u, 3u, 5u, 7u}) Check(*device, writes);
        CheckDescriptor(*device);
        std::puts("readlane stale loop value tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
