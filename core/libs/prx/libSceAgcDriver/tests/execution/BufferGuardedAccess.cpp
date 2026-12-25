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

constexpr std::uint32_t Lanes = 64u;
constexpr std::uint32_t ActiveLanes = 37u;
constexpr std::uint32_t TargetRecords = 30u * 4u;
constexpr std::uint32_t ContendedInitial = 0x30000000u;
constexpr std::uint32_t StoreRecords = 20u * 16u + 8u;
alignas(256) std::array<std::uint32_t, Lanes> Target{};
alignas(256) std::array<std::uint32_t, Lanes * 2u> Returned{};
alignas(256) std::array<std::uint32_t, Lanes * 4u> Stored{};
alignas(256) std::array<std::uint32_t, 4> Contended{};

alignas(256) constexpr std::array<std::uint32_t, 29> Code{
    0x34020082u, 0x36040083u, 0x7e0a0281u, 0x340c0084u, 0x34100082u, 0x4a121081u, 0x4a141082u, 0x4a161083u,
    0x7da800ffu, 0x00000025u, 0xe0c85000u, 0x80000201u, 0xe0c81000u, 0x80000901u, 0xe0c80004u, 0x80030500u,
    0xe0c84000u, 0x80030500u, 0xe0781000u, 0x80020806u, 0xbf8c3f70u, 0xbefe04c1u, 0xe0701000u, 0x80010201u,
    0xe0701100u, 0x80010501u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};

std::uint32_t Initial(std::uint32_t dword) {
    return 0x10000000u + dword * 0x01010101u;
}

void Run(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target) {
    for (std::uint32_t dword = 0; dword < Lanes; ++dword) Target[dword] = Initial(dword);
    Returned.fill(0xdeadbeefu);
    Stored.fill(0xdeadbeefu);
    Contended = {ContendedInitial, 0u, 0u, 0u};
    std::vector<std::uint32_t> userData(16, 0u);
    const auto targetBuffer = BufferDescriptor(Target.data(), TargetRecords);
    const auto returned = BufferDescriptor(Returned.data(), static_cast<std::uint32_t>(sizeof(Returned)));
    const auto stored = BufferDescriptor(Stored.data(), StoreRecords);
    std::copy(targetBuffer.begin(), targetBuffer.end(), userData.begin());
    std::copy(returned.begin(), returned.end(), userData.begin() + 4);
    std::copy(stored.begin(), stored.end(), userData.begin() + 8);
    const auto contended = BufferDescriptor(Contended.data(), static_cast<std::uint32_t>(sizeof(Contended)));
    std::copy(contended.begin(), contended.end(), userData.begin() + 12);
    const std::span<const std::uint32_t> code(Code);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {Lanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void Check(const std::string& run) {
    const auto inTarget = [](std::uint32_t dword) { return dword * 4u + 4u <= TargetRecords; };
    std::vector<std::uint32_t> contended;
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        const bool active = lane < ActiveLanes;
        const auto operand = lane & 3u;
        const auto first = active ? (inTarget(lane) ? Initial(lane) : 0u) : operand;
        Require(Returned[lane] == first, "buffer guarded access " + run + ": lane " + std::to_string(lane) + " buffer_atomic_add returned " + Hex(Returned[lane]) + ", expected " + Hex(first));
        if (active) contended.push_back(Returned[Lanes + lane]);
        else Require(Returned[Lanes + lane] == 1u, "buffer guarded access " + run + ": inactive lane " + std::to_string(lane) + " contended buffer_atomic_add register is " + Hex(Returned[Lanes + lane]) + ", expected its prior 0x00000001");
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const bool written = active && lane * 16u + component * 4u + 4u <= StoreRecords;
            const auto expected = written ? lane * 4u + component : 0xdeadbeefu;
            const auto actual = Stored[lane * 4u + component];
            Require(actual == expected, "buffer guarded access " + run + ": lane " + std::to_string(lane) + " buffer_store_dwordx4 dword " + std::to_string(component) + " is " + Hex(actual) + ", expected " + Hex(expected));
        }
    }
    std::sort(contended.begin(), contended.end());
    for (std::uint32_t index = 0; index < contended.size(); ++index) {
        const auto expected = ContendedInitial + index;
        Require(contended[index] == expected, "buffer guarded access " + run + ": contended buffer_atomic_add returned values are not the " + std::to_string(ActiveLanes) + " consecutive values from " + Hex(ContendedInitial) + " (sorted value " + std::to_string(index) + " is " + Hex(contended[index]) + ")");
    }
    Require(Contended[0] == ContendedInitial + ActiveLanes, "buffer guarded access " + run + ": contended dword is " + Hex(Contended[0]) + ", expected " + Hex(ContendedInitial + ActiveLanes));
    Require(Contended[1] == ActiveLanes, "buffer guarded access " + run + ": dword 1 after a buffer_atomic_add of 1 with no returned result from every lane is " + Hex(Contended[1]) + ", expected " + Hex(ActiveLanes));
    for (std::uint32_t dword = 0; dword < Lanes; ++dword) {
        auto expected = Initial(dword);
        if (dword < ActiveLanes && inTarget(dword)) expected += (dword & 3u) + dword * 4u + 1u;
        Require(Target[dword] == expected, "buffer guarded access " + run + ": target dword " + std::to_string(dword) + " is " + Hex(Target[dword]) + ", expected " + Hex(expected));
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        for (const auto& [name, base] : {std::pair<const char*, ShaderRecompiler::SpirvTarget>{"wave64", device->Target()}, {"wave64 split", device->ComputeTarget(32)}}) {
            auto target = base;
            Run(*device, target);
            Check(std::string(name) + (target.robustBufferAccess2 ? " robust" : ""));
            if (target.robustBufferAccess2) {
                target.robustBufferAccess2 = false;
                target.exactRobustLoads = false;
                Run(*device, target);
                Check(std::string(name) + " without robustBufferAccess2 in the shader");
            }
        }
        std::puts("buffer guarded access tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
