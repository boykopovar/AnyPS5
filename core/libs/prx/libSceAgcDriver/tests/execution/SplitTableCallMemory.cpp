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
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Groups = 5;
constexpr std::uint32_t SliceGroups = 2;
constexpr std::uint32_t MaxThreads = 128;
constexpr std::uint32_t Vectors = 56;
constexpr std::uint32_t UserData = 14;
constexpr std::uint32_t TableEntries = 16;
constexpr std::uint32_t TableOffset = 0x270;
constexpr std::uint32_t ScratchDwords = 16;
constexpr std::uint64_t PartAddress = 0x740000u;

alignas(256) std::array<std::uint32_t, MaxThreads * Groups> Input{};
alignas(256) std::array<std::uint32_t, MaxThreads * Groups> Output{};
alignas(256) std::array<std::uint32_t, TableEntries * 4> Table{};
alignas(256) std::array<std::uint32_t, TableOffset / 4 + 4> Block{};
alignas(256) std::array<std::uint32_t, 4> Arguments{Groups, 1, 1, 0};

const std::vector<ShaderRecompiler::TableCallee>& Callees() {
    static const std::vector<ShaderRecompiler::TableCallee> callees{
        {0x10000u, {0xbf068000u, 0x4a020285u, 0xbe80200eu}},
        {0x20000u, {0x4a0202c0u, 0xbe80200eu}},
        {0x30000u, {0x7e140280u, 0xdc704008u, 0x007d010au, 0xbf8c0000u, 0xdc304008u, 0x017d000au, 0xbf8c0000u, 0x34020281u, 0xbe80200eu}},
    };
    return callees;
}

std::uint32_t Served(std::uint32_t value, std::uint32_t callee) {
    switch (callee % 3u) {
        case 0: return value + 5u;
        case 1: return value + 64u;
        default: return value << 1u;
    }
}

std::vector<std::uint32_t> Caller(std::uint32_t wave) {
    const auto threads = wave * 2u;
    const auto waveShift = wave == 64u ? 6u : 5u;
    const auto wide = wave == 64u ? 0x100u : 0u;
    std::vector<std::uint32_t> code{
        0x8f15000eu | ((129u + waveShift) << 8u), 0xbe97030eu, 0x4a060015u, 0x34040682u, 0xe0301000u, 0x80000102u, 0xbf8c3f70u, 0xbeaa037eu + wide, 0xbe960380u,
        0x36080087u, 0x36080817u, 0x4a080881u, 0x2c0a0080u | waveShift, 0x4a080905u, 0x34160082u, 0x341e0083u, 0x7e180280u, 0x7e240280u, 0x7e260280u, 0xbefc03c1u,
    };
    const auto loop = static_cast<std::int32_t>(code.size());
    code.insert(code.end(), {
        0xbf068016u, 0xbf840006u, 0xd8340000u, 0x0000010bu, 0xd9340000u | threads * 4u, 0x0000120fu, 0xdc704004u, 0x007d030cu,
        0x7e300505u, 0x80141816u, 0x8f148414u, 0xf4080406u, 0xfa000270u, 0xbf8cc07fu, 0xf4280208u, 0x28000000u, 0xbf8cc07fu, 0xbe8e0308u, 0xbe8f0309u, 0xbe8e210eu,
        0xd8000000u, 0x0000010bu, 0x7e200301u, 0x7e220301u, 0xd9000000u | threads * 4u, 0x0000100fu,
        0xdc304004u, 0x0d7d000cu, 0xbf8c0000u, 0x4a1a1b01u, 0xdc704004u, 0x007d0d0cu,
        0x80168116u, 0x7da20816u,
    });
    code.push_back(0xbf890000u | (static_cast<std::uint32_t>(loop - static_cast<std::int32_t>(code.size() + 1u)) & 0xffffu));
    code.insert(code.end(), {
        0xbefe032au + wide, 0xd8d80000u, 0x0e00000bu, 0xd9d80000u | threads * 4u, 0x1400000fu, 0xdc304004u, 0x0d7d000cu, 0xbf8c0000u,
        0x3a02030eu, 0x4a02030du, 0x3a020314u, 0x4a020315u, 0xe0701000u, 0x80010102u, 0xbf810000u,
    });
    return code;
}

std::uint32_t Expected(std::uint32_t index, std::uint32_t wave) {
    const auto threads = wave * 2u;
    const auto group = index / threads;
    const auto thread = index % threads;
    const auto rounds = (thread & 7u & group) + thread / wave + 1u;
    auto value = Input[index];
    auto shared = value;
    auto scratch = index;
    std::uint64_t wide = 0;
    for (std::uint32_t round = 0; round < rounds; ++round) {
        value = Served(value, round + thread / wave);
        shared += value;
        scratch += value;
        wide += static_cast<std::uint64_t>(value) << 32u | value;
    }
    return (((value ^ shared) + scratch) ^ static_cast<std::uint32_t>(wide)) + static_cast<std::uint32_t>(wide >> 32u);
}

void Prepare(std::uint32_t threads) {
    for (std::uint32_t index = 0; index < threads * Groups; ++index) Input[index] = 0x9e3779b9u * (index + 1u);
    for (std::uint32_t entry = 0; entry < TableEntries; ++entry) Table[entry * 4u] = static_cast<std::uint32_t>(Callees()[entry % 3u].target);
    const auto table = BufferDescriptor(Table.data(), static_cast<std::uint32_t>(sizeof(Table)));
    std::copy(table.begin(), table.end(), Block.begin() + TableOffset / 4u);
    Output.fill(0xdeadbeefu);
}

ShaderRecompiler::RecompileResult Compile(const ShaderRecompiler::SplitTableCallProgram& part, std::uint64_t address, std::uint32_t wave, const ShaderRecompiler::SpirvTarget& target) {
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
    const ShaderRecompiler::ShaderComputeStageInfo compute{{wave * 2u, 1, 1}, wave * 6u, {true, false, false}, false, 1, {}, ScratchDwords};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, address, code, 0, {}},
        {wave, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128u}
    };
    request.context.splitState = part.plan;
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void Run(AgcDriver::VulkanDevice& device, std::uint32_t wave, bool indirect) {
    const auto threads = wave * 2u;
    const auto name = "wave" + std::to_string(wave) + (indirect ? " indirect" : " direct");
    Prepare(threads);
    const auto code = Caller(wave);
    const auto program = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(code);
    const auto calls = ShaderRecompiler::FindTableCalls(program, ShaderRecompiler::SwappcInfo{false, 0u, UserData, wave});
    Require(calls.size() == 1u, name + ": the caller holds " + std::to_string(calls.size()) + " table calls");
    std::string refusal;
    const auto continuation = ShaderRecompiler::ContinueTableCall(program, calls[0], Callees(), Vectors, refusal);
    Require(continuation.has_value(), name + ": the table call does not continue: " + refusal);
    const auto programs = ShaderRecompiler::BuildTableCallContinuation(program, calls[0], Callees(), *continuation);
    std::vector<const ShaderRecompiler::SplitTableCallProgram*> parts{&programs.entry};
    for (const auto& callee : programs.callees) parts.push_back(callee.get());
    parts.push_back(&programs.resume);
    std::vector<ShaderRecompiler::RecompileResult> results;
    for (std::size_t part = 0; part < parts.size(); ++part) results.push_back(Compile(*parts[part], PartAddress + part * 0x1000u, wave, device.ComputeTarget(wave)));
    const auto lanes = results.front().splitStateLanes;
    const auto memoryDwords = results.front().splitMemoryDwords;
    Require(lanes == threads && memoryDwords >= threads * (3u + ScratchDwords), name + ": the parts keep " + std::to_string(memoryDwords) + " dwords of LDS and scratch for " + std::to_string(lanes) + " lanes");
    for (const auto& result : results) Require(result.splitMemoryDwords == memoryDwords && result.workgroupMemoryDwords == 0u && result.scratchPoolSlotDwords == 0u, name + ": a part keeps its LDS or scratch outside the split state");
    const auto slots = ShaderRecompiler::SplitStateAbi::TotalSlots(programs.stateVectors) + ShaderRecompiler::SplitStateAbi::MemorySlots(memoryDwords, lanes);
    const auto capacity = SliceGroups * lanes;
    std::uint32_t mostRounds = 0;
    for (std::uint32_t slice = 0; slice * SliceGroups < Groups; ++slice) {
        const auto run = [&](std::size_t part, bool readTargets) {
            device.SetSplitSlice(AgcDriver::VulkanDevice::SplitSlice{capacity, slice * SliceGroups, SliceGroups, slots, readTargets, ShaderRecompiler::SplitStateAbi::TargetSlot(programs.stateVectors)});
            if (indirect) device.DispatchIndirect(results[part], reinterpret_cast<std::uintptr_t>(Arguments.data()), {}, PartAddress + part * 0x1000u);
            else device.Dispatch(results[part], Groups, 1, 1, {}, PartAddress + part * 0x1000u);
            device.SetSplitSlice(std::nullopt);
            std::vector<std::size_t> called;
            if (!readTargets) return called;
            device.WaitIdle();
            const auto words = device.SplitTargets();
            for (std::uint32_t lane = 0; lane < std::min(capacity, (Groups - slice * SliceGroups) * lanes); ++lane) {
                const auto target = words[ShaderRecompiler::SplitStateAbi::HeaderDwords + lane];
                if (target == 0u) continue;
                const auto found = std::ranges::find_if(Callees(), [&](const auto& callee) { return callee.target == target; });
                Require(found != Callees().end(), name + ": a lane calls an address outside its table");
                const auto part = static_cast<std::size_t>(found - Callees().begin()) + 1u;
                if (std::ranges::find(called, part) == called.end()) called.push_back(part);
            }
            return called;
        };
        auto called = run(0, true);
        std::uint32_t rounds = 0;
        for (; !called.empty(); ++rounds) {
            Require(rounds < 8u, name + ": lanes still call after 8 rounds");
            for (const auto part : called) static_cast<void>(run(part, false));
            called = run(parts.size() - 1u, true);
        }
        mostRounds = std::max(mostRounds, rounds);
    }
    device.WaitIdle();
    Require(mostRounds > 2u, name + ": the groups took " + std::to_string(mostRounds) + " rounds");
    for (std::uint32_t index = 0; index < threads * Groups; ++index) {
        const auto expected = Expected(index, wave);
        if (Output[index] == expected) continue;
        char text[192];
        std::snprintf(text, sizeof(text), "%s: invocation %u holds 0x%08x, expected 0x%08x", name.c_str(), index, Output[index], expected);
        throw std::runtime_error(text);
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        for (const std::uint32_t wave : {32u, 64u}) {
            for (const bool indirect : {false, true}) Run(*device, wave, indirect);
        }
        std::puts("split table call memory test passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "split table call memory: " << error.what() << '\n';
        return 1;
    }
}
