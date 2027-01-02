#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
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
constexpr std::uint32_t Iterations = 2;
constexpr std::uint32_t Stride = Iterations * 2;
constexpr std::uint32_t Quiet = 0x00400000u;
alignas(256) std::array<std::uint32_t, Threads * Stride> Input{};
alignas(256) std::array<std::uint32_t, Threads * Stride> Output{};

alignas(256) constexpr std::array<std::uint32_t, 23> Code{
    0x34020084u, 0xbe8c0380u, 0x7e060280u, 0x7e140280u, 0x7e160280u,
    0xe0341000u, 0x80000401u, 0xbf8c3f70u,
    0x060c0b04u, 0x060e0905u,
    0x7c100d06u, 0x0210070au, 0x7c100f07u, 0x0212070bu,
    0x4a140c81u, 0x4a160e81u,
    0xe0741000u, 0x80010801u,
    0x4a020288u, 0x800c810cu, 0xbf0a080cu, 0xbf85ffefu,
    0xbf810000u,
};

void Check(AgcDriver::VulkanDevice& device) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        std::uint32_t* row = &Input[tid * Stride];
        row[0] = 0x7fc01000u + tid;
        row[1] = 0xffc02000u + tid;
        row[2] = 0x3f800000u;
        row[3] = 0x40000000u;
    }
    Output.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(9, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(sizeof(Input)));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    userData[8] = Iterations;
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
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const std::uint32_t* row = &Input[tid * Stride];
        const std::array<std::uint32_t, Stride> expected{0u, 0u, (row[0] | Quiet) + 1u, (row[1] | Quiet) + 1u};
        for (std::uint32_t index = 0; index < Stride; ++index) {
            const auto actual = Output[tid * Stride + index];
            Require(actual == expected[index], "NaN sum carried to iteration " + std::to_string(index / 2u) + ", order " + std::to_string(index % 2u) + ", thread " + std::to_string(tid) + " is " + std::to_string(actual) + ", expected " + std::to_string(expected[index]));
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Check(*device);
        std::puts("NaN payload stale loop cause tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
