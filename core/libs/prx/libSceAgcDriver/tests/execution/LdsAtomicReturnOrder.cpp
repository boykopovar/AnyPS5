#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Groups = 128;
constexpr std::uint32_t MaxThreads = 256;
constexpr std::uint32_t Lanes = 64;
constexpr std::uint32_t Rounds = 4;

alignas(256) std::array<std::uint32_t, Groups * MaxThreads> Output{};

struct Operation {
    const char* name;
    std::uint32_t instruction;
    std::uint32_t loadOperand;
};

constexpr std::array<Operation, 3> Operations{{
    {"ds_add_rtn_u32", 0xd8800000u, 0x7e040281u},
    {"ds_inc_rtn_u32", 0xd88c0000u, 0x7e0402c1u},
    {"ds_add_rtn_u64", 0xd9800000u, 0x7e040281u},
}};

constexpr std::array<std::uint32_t, 21> RankCode(const Operation& operation) {
    return {
        0x2c020086u, 0x34020283u, operation.loadOperand, 0x7e060280u, 0xbe850380u,
        0xd8380100u, 0x00030301u, 0xbf8cc07fu, 0xbf8a0000u,
        operation.instruction, 0x04000201u, 0xbf8cc07fu, 0x80058105u, 0xbf0a8405u, 0xbf85fffau,
        0x8f048a04u, 0x340c0082u, 0x4a0c0c04u,
        0xe0701000u, 0x80000406u, 0xbf810000u,
    };
}

struct alignas(256) Program {
    std::array<std::uint32_t, 21> words{};
};

constexpr std::array<Program, Operations.size()> Programs{{{RankCode(Operations[0])}, {RankCode(Operations[1])}, {RankCode(Operations[2])}}};

void Check(AgcDriver::VulkanDevice& device, std::size_t index, std::uint32_t threads) {
    const std::string name = Operations[index].name;
    Output.fill(0xdeadbeefu);
    const auto output = reinterpret_cast<std::uintptr_t>(Output.data());
    const std::array<std::uint32_t, 4> userData{static_cast<std::uint32_t>(output), static_cast<std::uint32_t>((output >> 32u) & 0xffffu), static_cast<std::uint32_t>(sizeof(Output)), 0x31016facu};
    const std::span<const std::uint32_t> code(Programs[index].words);
    const auto address = reinterpret_cast<std::uintptr_t>(code.data());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{address, std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{threads, 1, 1}, 2u * MaxThreads / Lanes, {true, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, address, code, 0, {}},
        {Lanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.ComputeTarget(Lanes),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, Groups, 1, 1, {}, address);
    device.WaitIdle();
    std::uint32_t wrong = 0;
    std::string first;
    for (std::uint32_t group = 0; group < Groups; ++group) {
        for (std::uint32_t thread = 0; thread < threads; ++thread) {
            const auto expected = (Rounds - 1u) * Lanes + thread % Lanes;
            const auto actual = Output[group * MaxThreads + thread];
            if (actual == expected) continue;
            if (wrong++ == 0) first = "group " + std::to_string(group) + " thread " + std::to_string(thread) + " got " + std::to_string(actual) + ", expected " + std::to_string(expected);
        }
    }
    std::printf("%s, %u threads: %u of %u lanes ranked out of lane order\n", name.c_str(), threads, wrong, Groups * threads);
    Require(wrong == 0, "wave64 " + name + " ranks in a group of " + std::to_string(threads) + " threads are out of lane order: " + first);
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (device->DriverId() != VK_DRIVER_ID_NVIDIA_PROPRIETARY) {
            std::puts("skipped, only NVIDIA's driver is known to apply the LDS atomics of one subgroup in lane order");
            return VulkanTestSkipped;
        }
        for (std::size_t index = 0; index < Operations.size(); ++index) {
            for (const std::uint32_t threads : {64u, 128u, 256u}) Check(*device, index, threads);
        }
        std::puts("LDS atomic return order tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
