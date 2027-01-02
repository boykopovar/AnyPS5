#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t InputWords = 16;
constexpr std::uint32_t Results = 16;
constexpr std::uint32_t Pattern = 0x10000000u;
alignas(256) std::array<std::uint32_t, InputWords> Input{};
alignas(256) std::array<std::uint32_t, Threads * Results> Output{};

alignas(256) constexpr std::array<std::uint32_t, 29> Code{
    0x34060086, 0xbe8e0383, 0xf4200500, 0x1c000001, 0xbe8e0387, 0xf4240580, 0x1c000005, 0xf4200540,
    0xfa000006, 0x4a020083, 0x7e1e0501, 0xf4200600, 0x1e000001, 0xf4240680, 0x1e00000d, 0xbf8cc07f,
    0x7e140214, 0x7e160215, 0x7e180216, 0x7e1a0217, 0x7e1c0218, 0x7e1e021a, 0x7e20021b, 0x7e220280,
    0xe0781000, 0x80010a03, 0xe0781010, 0x80010e03, 0xbf810000,
};

constexpr std::array<std::uint32_t, 7> Words{0, 1, 2, 3, 0, 3, 4};
constexpr std::array<const char*, 7> Names{
    "s_buffer_load_dword with soffset 3 and offset 1",
    "s_buffer_load_dword with offset 6",
    "s_buffer_load_dwordx2 with soffset 7 and offset 5, first dword",
    "s_buffer_load_dwordx2 with soffset 7 and offset 5, second dword",
    "s_buffer_load_dword with lane soffset 3 and offset 1",
    "s_buffer_load_dwordx2 with lane soffset 3 and offset 13, first dword",
    "s_buffer_load_dwordx2 with lane soffset 3 and offset 13, second dword",
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

void Run(AgcDriver::VulkanDevice& device) {
    for (std::uint32_t word = 0; word < InputWords; ++word) Input[word] = Pattern + word;
    Output.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(8, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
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
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        for (std::uint32_t i = 0; i < Words.size(); ++i) {
            const auto actual = Output[tid * Results + i];
            Require(actual == Pattern + Words[i], "lane " + std::to_string(tid) + " " + Names[i] + " is " + Hex(actual) + ", expected " + Hex(Pattern + Words[i]));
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
        std::puts("scalar buffer offset alignment tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
