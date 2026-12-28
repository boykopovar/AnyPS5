#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "ControlFlow/GraphBuilder.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "Recompiler.hpp"
#include "SplitStateAbi.hpp"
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

constexpr std::uint32_t Lanes = 32;
constexpr std::uint32_t Groups = 3;
constexpr std::uint32_t Invocations = Lanes * Groups;
constexpr std::uint32_t Vectors = 56;
constexpr std::uint32_t UserData = 14;
constexpr std::uint32_t TableOffset = 0x270;
constexpr std::uint32_t LdsThreads = 64;
constexpr std::uint32_t LdsMarker = 64;
constexpr std::uint32_t StateGranuleBytes = 1u << 20u;
constexpr std::uint64_t PartAddress = 0x710000u;
constexpr std::uint64_t LdsAddress = 0x700000u;

alignas(256) std::array<std::uint32_t, Invocations> Input{};
alignas(256) std::array<std::uint32_t, Invocations> Output{};
alignas(256) std::array<std::uint32_t, Lanes * 4> Table{};
alignas(256) std::array<std::uint32_t, TableOffset / 4 + 4> Block{};
alignas(256) std::array<std::uint32_t, LdsThreads> LdsOutput{};

constexpr std::array<std::uint32_t, 29> Caller{
    0x8f15850eu, 0x4a060015u, 0x34040682u, 0xe0301000u, 0x80000102u, 0xbf8c3f70u, 0xbeaa047eu, 0x7e600281u,
    0x7e280500u, 0xbea8047eu, 0x7da40014u, 0x7e600280u, 0x8f148414u, 0xf4080406u, 0xfa000270u, 0xbf8cc07fu,
    0xf4280208u, 0x28000000u, 0xbf8cc07fu, 0xbe8e0308u, 0xbe8f0309u, 0xbe8e210eu, 0xbefe0428u, 0x7daa6080u,
    0xbf89ffefu, 0xbefe042au, 0xe0701000u, 0x80010102u, 0xbf810000u,
};

const std::vector<ShaderRecompiler::TableCallee>& Callees() {
    static const std::vector<ShaderRecompiler::TableCallee> callees{
        {0x10000u, {0xbf068000u, 0x4a020285u, 0xbe80200eu}},
        {0x20000u, {0x4a0202c0u, 0xbe80200eu}},
        {0x30000u, {0x34020281u, 0xbe80200eu}},
    };
    return callees;
}

std::uint32_t Expected(std::uint32_t index) {
    switch (index % Lanes % 3u) {
        case 0: return Input[index] + 5u;
        case 1: return Input[index] + 64u;
        default: return Input[index] << 1u;
    }
}

void Prepare() {
    for (std::uint32_t index = 0; index < Invocations; ++index) Input[index] = 0x9e3779b9u * (index + 1u);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) Table[lane * 4u] = static_cast<std::uint32_t>(Callees()[lane % 3u].target);
    const auto table = BufferDescriptor(Table.data(), static_cast<std::uint32_t>(sizeof(Table)));
    std::copy(table.begin(), table.end(), Block.begin() + TableOffset / 4u);
    Output.fill(0xdeadbeefu);
    LdsOutput.fill(0xdeadbeefu);
}

ShaderRecompiler::RecompileResult CompilePart(const ShaderRecompiler::SplitTableCallProgram& part, std::uint64_t address, const ShaderRecompiler::SpirvTarget& target) {
    std::vector<std::uint32_t> userData(UserData, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(sizeof(Input)));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const auto block = reinterpret_cast<std::uintptr_t>(Block.data());
    userData[12] = static_cast<std::uint32_t>(block);
    userData[13] = static_cast<std::uint32_t>(block >> 32u);
    const std::span<const std::uint32_t> code(part.code);
    const std::array<ShaderRecompiler::MemoryRegion, 3> memory{{
        {address, std::as_bytes(code)},
        {block, std::as_bytes(std::span(Block))},
        {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
    }};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {true, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, address, code, 0, {}},
        {Lanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.context.splitState = part.plan;
    request.context.splitTargetLiterals = part.targetLiterals;
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

std::vector<std::uint32_t> LdsFill(std::uint32_t dwords) {
    std::vector<std::uint32_t> code{0x34020082u, 0x7e0402c0u};
    for (std::uint32_t first = 0; first < dwords; first += LdsThreads) code.insert(code.end(), {0xd8340000u | first * 4u, 0x00000201u});
    code.insert(code.end(), {0xbf8c0000u, 0xbf8a0000u, 0xd8d80000u, 0x03000001u, 0xbf8c0000u, 0xe0701000u, 0x80000301u, 0xbf810000u});
    return code;
}

ShaderRecompiler::RecompileResult CompileLds(std::span<const std::uint32_t> code, std::uint32_t ldsBytes, const ShaderRecompiler::SpirvTarget& target) {
    const auto userData = BufferDescriptor(LdsOutput.data(), static_cast<std::uint32_t>(sizeof(LdsOutput)));
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{LdsAddress, std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{LdsThreads, 1, 1}, ldsBytes / 4u, {true, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, LdsAddress, code, 0, {}},
        {Lanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void Run(AgcDriver::VulkanDevice& device) {
    const auto target = device.ComputeTarget(Lanes);
    const auto program = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(Caller);
    const auto calls = ShaderRecompiler::FindTableCalls(program, ShaderRecompiler::SwappcInfo{false, 0u, UserData, Lanes});
    Require(calls.size() == 1u, "split state lds alias: the caller holds " + std::to_string(calls.size()) + " table calls");
    std::string refusal;
    const auto split = ShaderRecompiler::SplitTableCall(program, calls[0], Callees(), Lanes, refusal);
    Require(split.has_value(), "split state lds alias: the caller cannot split: " + refusal);
    const auto programs = ShaderRecompiler::BuildSplitTableCallPrograms(program, calls[0], Callees(), *split, Vectors);

    Prepare();
    std::vector<ShaderRecompiler::RecompileResult> parts{CompilePart(programs.entry, PartAddress, target)};
    for (const auto& callee : programs.callees) parts.push_back(CompilePart(*callee, PartAddress + parts.size() * 0x1000u, target));
    parts.push_back(CompilePart(programs.resume, PartAddress + parts.size() * 0x1000u, target));
    std::vector<std::uint64_t> targets(parts.size(), 0u);
    for (std::size_t callee = 0; callee < Callees().size(); ++callee) targets[callee + 1u] = Callees()[callee].target;

    const auto slots = ShaderRecompiler::SplitStateAbi::TotalSlots(programs.stateVectors);
    const auto stateDwords = ShaderRecompiler::SplitStateAbi::HeaderDwords + slots * Invocations;
    const auto limit = target.maxWorkgroupSharedMemoryBytes;
    const auto ldsBytes = limit + 4096u;
    const auto fill = LdsFill(stateDwords);
    const auto lds = CompileLds(fill, ldsBytes, target);
    Require(lds.workgroupMemoryDwords == ldsBytes / 4u + 2u, "split state lds alias: LDS above the device limit gave " + std::to_string(lds.workgroupMemoryDwords) + " device memory dwords per workgroup");
    Require(stateDwords + LdsThreads <= limit / 4u, "split state lds alias: the split state does not fit in one workgroup's LDS");
    Require(lds.workgroupMemoryDwords * 4ull <= StateGranuleBytes, "split state lds alias: one workgroup's LDS is larger than the split state buffer");

    const auto runPart = [&](std::size_t part) {
        AgcDriver::VulkanDevice::SplitSlice slice{Invocations, 0u, Groups, slots};
        slice.selectedTarget = targets[part];
        device.SetSplitSlice(slice);
        device.Dispatch(parts[part], Groups, 1, 1, {}, PartAddress + part * 0x1000u);
        device.SetSplitSlice(std::nullopt);
        device.WaitIdle();
    };
    runPart(0);
    device.Dispatch(lds, 1, 1, 1, {}, LdsAddress);
    device.WaitIdle();
    for (std::size_t part = 1; part < parts.size(); ++part) runPart(part);

    for (std::uint32_t thread = 0; thread < LdsThreads; ++thread) Require(LdsOutput[thread] == LdsMarker, "split state lds alias: LDS thread " + std::to_string(thread) + " read " + Hex(LdsOutput[thread]) + ", expected " + Hex(LdsMarker));
    for (std::uint32_t index = 0; index < Invocations; ++index) Require(Output[index] == Expected(index), "split state lds alias: invocation " + std::to_string(index) + " holds " + Hex(Output[index]) + ", expected " + Hex(Expected(index)));
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Run(*device);
        std::puts("split state lds alias tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
