#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BdaResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "ControlFlow/GraphBuilder.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "Recompiler.hpp"
#include "SplitStateAbi.hpp"
#include "VulkanTestDevice.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <iterator>
#include <new>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t MaxLanes = 64;
std::uint32_t Lanes = 32;
constexpr std::uint32_t Groups = 7;
constexpr std::uint32_t SliceGroups = 3;
constexpr std::uint32_t Vectors = 56;
constexpr std::uint32_t UserData = 14;
constexpr std::uint32_t TableOffset = 0x270;
constexpr std::uint32_t ReadCopies = 2;

constexpr std::uint32_t TexelWidth = 64;

struct GuestBlock {
    alignas(256) std::array<std::uint32_t, MaxLanes * Groups> input{};
    alignas(256) std::array<std::uint32_t, MaxLanes * Groups> output{};
    alignas(256) std::array<std::uint32_t, MaxLanes * 4> table{};
    alignas(256) std::array<std::uint32_t, TableOffset / 4 + 4> block{};
    alignas(256) std::array<std::uint32_t, 4> arguments{Groups, 1, 1, 0};
    alignas(256) std::array<std::uint32_t, 4> threadArguments{};
    alignas(256) std::array<std::array<std::uint32_t, TexelWidth * 4>, 2> texels{};
    alignas(256) std::array<std::array<std::uint32_t, 8>, 2> images{};
};

constexpr std::size_t GuestBytes = 65536;
static_assert(sizeof(GuestBlock) <= GuestBytes);
GuestBlock* const Guest = ::new (::operator new(GuestBytes, std::align_val_t{GuestBytes})) GuestBlock;
auto& Input = Guest->input;
auto& Output = Guest->output;
auto& Table = Guest->table;
auto& Block = Guest->block;
auto& Arguments = Guest->arguments;
auto& ThreadArguments = Guest->threadArguments;
auto& Texels = Guest->texels;
auto& Images = Guest->images;

const std::vector<ShaderRecompiler::TableCallee>& Callees() {
    static const std::vector<ShaderRecompiler::TableCallee> callees{
        {0x10000u, {0xbf068000u, 0x4a020285u, 0xbe80200eu}},
        {0x20000u, {0x4a0202c0u, 0xbe80200eu}},
        {0x30000u, {0x34020281u, 0xbe80200eu}},
    };
    return callees;
}

const std::vector<ShaderRecompiler::TableCallee>& StuckCallees() {
    static const std::vector<ShaderRecompiler::TableCallee> callees{
        Callees()[0],
        Callees()[1],
        {0x30000u, {0x7e600281u, 0xbe80200eu}},
    };
    return callees;
}

const std::vector<ShaderRecompiler::TableCallee>& RepeatCallees() {
    static const std::vector<ShaderRecompiler::TableCallee> callees{
        Callees()[0],
        Callees()[1],
        {0x30000u, {0x4a020281u, 0x36600281u, 0xbe80200eu}},
    };
    return callees;
}

const std::vector<ShaderRecompiler::TableCallee>& SiblingRepeatCallees() {
    static const std::vector<ShaderRecompiler::TableCallee> callees{
        Callees()[0],
        Callees()[1],
        {0x30000u, {0x4a020281u, 0x36500281u, 0xbe80200eu}},
    };
    return callees;
}

std::vector<ShaderRecompiler::TableCallee> ReadCallees(std::uint32_t copies) {
    auto callees = Callees();
    std::vector<std::uint32_t> code{0xf4080606u, 0xfa000010u, 0xbf8cc07fu};
    const auto load = [&](std::uint32_t opcode, std::uint32_t resource, std::uint32_t destination) {
        code.insert(code.end(), {0xe0001000u | (opcode << 18u), 0x80000002u | (resource << 16u) | (destination << 8u)});
    };
    const auto previous = [&](std::uint32_t destination, std::uint32_t added) { code.push_back(0x4a000280u | added | (destination << 17u)); };
    for (std::uint32_t copy = 0; copy < copies; ++copy) {
        for (const std::uint32_t opcode : {0u, 0xcu, 0xdu}) {
            load(opcode, 0u, 30u);
            previous(28u, 7u + opcode);
            previous(29u, 9u + opcode);
            load(opcode, 6u, 28u);
            code.push_back(0xbf8c3f70u);
            for (std::uint32_t word = opcode == 0xdu ? 2u : 1u; word-- > 0u;) code.insert(code.end(), {0x4a02031eu + word, 0x4a02031cu + word});
        }
    }
    code.push_back(0xbe80200eu);
    callees[1].code = std::move(code);
    return callees;
}

std::vector<std::uint32_t> Caller(std::uint32_t marker = 48u, std::uint32_t pick = 0u, const std::vector<std::uint32_t>& narrowed = {}, const std::vector<std::uint32_t>& tail = {}) {
    std::vector<std::uint32_t> code{Lanes == 64u ? 0x8f15860eu : 0x8f15850eu, 0x4a060015u, 0x34040682u, 0xe0301000u, 0x80000102u, 0xbf8c3f70u, 0xbeaa047eu, 0x7e000281u | (marker << 17u)};
    if (pick != 0u) code.push_back(0x7e000300u | (pick << 17u));
    const auto loop = static_cast<std::int32_t>(code.size());
    code.insert(code.end(), {0x7e280500u | pick, 0xbea8047eu, 0x7da40014u | (pick << 9u), 0x7e000280u | (marker << 17u)});
    code.insert(code.end(), narrowed.begin(), narrowed.end());
    code.insert(code.end(), {0x8f148414u, 0xf4080406u, 0xfa000270u, 0xbf8cc07fu, 0xf4280208u, 0x28000000u, 0xbf8cc07fu, 0xbe8e0308u, 0xbe8f0309u, 0xbe8e210eu});
    code.insert(code.end(), {0xbefe0428u, 0x7daa0080u | (marker << 9u)});
    code.insert(code.end(), tail.begin(), tail.end());
    code.push_back(0xbf890000u | (static_cast<std::uint32_t>(loop - static_cast<std::int32_t>(code.size() + 1u)) & 0xffffu));
    code.insert(code.end(), {0xbefe042au, 0xe0701000u, 0x80010102u, 0xbf810000u});
    return code;
}

std::vector<std::uint32_t> FullExecCaller() {
    auto code = Caller();
    code.insert(code.begin(), Lanes == 64u ? 0xbefe04c1u : 0xbefe03c1u);
    return code;
}

std::vector<std::uint32_t> HeapCaller() {
    auto code = Caller();
    code.insert(code.end() - 3, {
        0xf4080606u, 0xfa000000u, 0x7e380503u, Lanes == 64u ? 0x901c861cu : 0x901c851cu, 0x871c811cu, 0x8f1c851cu, 0xbf8cc07fu,
        0xf42c080cu, 0x38000000u, 0xbf8cc07fu, 0x7e080280u, 0x7e0a0280u, 0xf0000108u, 0x00080604u, 0xbf8c3f70u, 0x4a020306u,
    });
    return code;
}

std::vector<std::uint32_t> LoopCaller() {
    std::vector<std::uint32_t> code{Lanes == 64u ? 0x8f15860eu : 0x8f15850eu, 0x4a060015u, 0x34040682u, 0xe0301000u, 0x80000102u, 0xbf8c3f70u, 0xbeaa047eu, 0xbe960380u, 0x36080083u, 0x4a080881u};
    const auto loop = static_cast<std::int32_t>(code.size());
    code.insert(code.end(), {0x8f148416u, 0xf4080406u, 0xfa000270u, 0xbf8cc07fu, 0xf4280208u, 0x28000000u, 0xbf8cc07fu, 0xbe8e0308u, 0xbe8f0309u, 0xbe8e210eu, 0x80168116u, 0x7da20816u});
    code.push_back(0xbf890000u | (static_cast<std::uint32_t>(loop - static_cast<std::int32_t>(code.size() + 1u)) & 0xffffu));
    code.insert(code.end(), {0xbefe042au, 0xe0701000u, 0x80010102u, 0xbf810000u});
    return code;
}

std::vector<std::uint32_t> SpillCaller() {
    auto code = LoopCaller();
    const auto loop = std::ranges::find(code, 0x8f148416u);
    const std::vector<std::uint32_t> spill{
        0xbf078016u, 0xbf850006u, 0xf40005c6u, 0xfa000270u, 0xbf8cc07fu, 0x80171617u, 0xd7610014u, 0x00010417u,
        0xd7600018u, 0x00010514u, 0xf4000646u, 0xfa000270u, 0xbf8cc07fu, 0x80981918u, 0x4a020218u,
        0xbf078016u, 0xbf850001u, 0xbf800000u,
    };
    code.insert(loop, spill.begin(), spill.end());
    const auto back = std::ranges::find_if(code, [](std::uint32_t word) { return (word & 0xffff0000u) == 0xbf890000u; });
    *back -= static_cast<std::uint32_t>(spill.size());
    return code;
}

std::uint32_t Served(std::uint32_t value, std::uint32_t callee) {
    switch (callee % 3u) {
        case 0: return value + 5u;
        case 1: return value + 64u;
        default: return value << 1u;
    }
}

std::uint32_t Expected(std::uint32_t index) {
    return Served(Input[index], index % Lanes);
}

std::uint32_t ExpectedHeap(std::uint32_t index) {
    return Expected(index) + Texels[(index / Lanes) & 1u][0];
}

std::uint32_t ExpectedLoop(std::uint32_t index) {
    auto value = Input[index];
    const auto calls = (index % Lanes & 3u) + 1u;
    for (std::uint32_t call = 0; call < calls; ++call) value = Served(value, call);
    return value;
}

std::uint32_t ExpectedRepeat(std::uint32_t index) {
    if (index % Lanes % 3u != 2u) return Expected(index);
    const auto once = Input[index] + 1u;
    return (once & 1u) != 0u ? once + 1u : once;
}

std::uint32_t ExpectedOnce(std::uint32_t index) {
    return index % Lanes % 3u == 2u ? Input[index] + 1u : Expected(index);
}

std::uint32_t ExpectedReads(std::uint32_t index) {
    if (index % Lanes % 3u != 1u) return Expected(index);
    const auto read = Input[index];
    const auto next = index + 1u < Lanes * Groups ? Input[index + 1u] : 0u;
    auto value = read;
    for (std::uint32_t copy = 0; copy < ReadCopies; ++copy) {
        value += read + value + 7u;
        value += read + value + 19u;
        value += read + value + 20u + next + value + 22u;
    }
    return value;
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::vector<std::uint32_t> UserDataWords() {
    std::vector<std::uint32_t> words(UserData, 0u);
    const auto input = BufferDescriptor(Input.data(), Lanes * Groups * 4u);
    const auto output = BufferDescriptor(Output.data(), Lanes * Groups * 4u);
    std::copy(input.begin(), input.end(), words.begin());
    std::copy(output.begin(), output.end(), words.begin() + 4);
    const auto block = reinterpret_cast<std::uintptr_t>(Block.data());
    words[12] = static_cast<std::uint32_t>(block);
    words[13] = static_cast<std::uint32_t>(block >> 32u);
    return words;
}

void Prepare() {
    for (std::uint32_t index = 0; index < Lanes * Groups; ++index) Input[index] = 0x9e3779b9u * (index + 1u);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        const auto target = Callees()[lane % 3u].target;
        Table[lane * 4u] = static_cast<std::uint32_t>(target);
        Table[lane * 4u + 1u] = static_cast<std::uint32_t>(target >> 32u);
    }
    const auto table = BufferDescriptor(Table.data(), static_cast<std::uint32_t>(Table.size() * 4u));
    std::copy(table.begin(), table.end(), Block.begin() + TableOffset / 4u);
    Output.fill(0xdeadbeefu);
    for (std::uint32_t image = 0; image < Images.size(); ++image) {
        Texels[image].fill(0x1000u * (image + 1u));
        const auto address = reinterpret_cast<std::uintptr_t>(Texels[image].data());
        Images[image] = {static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (20u << 20u) | (((TexelWidth - 1u) & 3u) << 30u),
            ((TexelWidth - 1u) >> 2u) | (3u << 14u), 0xfacu | (9u << 28u), 0u, 0u, 0u, 0u};
    }
    auto discarded = BufferDescriptor(Input.data(), Lanes * Groups * 4u);
    discarded[3] = (2u << 30u) | (discarded[3] & 0x3fffffffu);
    std::copy(discarded.begin(), discarded.end(), Block.begin() + 4u);
    const auto images = BufferDescriptor(Images.data(), static_cast<std::uint32_t>(sizeof(Images)));
    std::copy(images.begin(), images.end(), Block.begin());
}

ShaderRecompiler::RecompileResult Compile(std::span<const std::uint32_t> code, std::span<const std::uint32_t> fallbacks, std::span<const std::uint32_t> plan, std::uint64_t address, const ShaderRecompiler::SpirvTarget& target, bool threadDimensions = false) {
    const auto userData = UserDataWords();
    const std::array<ShaderRecompiler::MemoryRegion, 4> memory{{
        {address, std::as_bytes(code)},
        {reinterpret_cast<std::uintptr_t>(Block.data()), std::as_bytes(std::span(Block))},
        {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
        {reinterpret_cast<std::uintptr_t>(Images.data()), std::as_bytes(std::span(Images))},
    }};
    ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {true, false, false}, false, 1};
    if (threadDimensions) compute.partialThreads = {~0u, ~0u, ~0u};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, address, code, 0, {}},
        {Lanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, threadDimensions ? 0u : 128u}
    };
    request.context.linkedCallFallbacks = fallbacks;
    request.context.splitState = plan;
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void Check(const char* name, std::uint32_t (*expectedOf)(std::uint32_t) = Expected) {
    for (std::uint32_t index = 0; index < Lanes * Groups; ++index) {
        const auto actual = Output[index];
        const auto expected = expectedOf(index);
        if (actual != expected) {
            char text[160];
            std::snprintf(text, sizeof(text), "%s: invocation %u holds 0x%08x, expected 0x%08x", name, index, actual, expected);
            throw std::runtime_error(text);
        }
    }
}

void RunLinked(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, const ShaderRecompiler::RdnaProgram& program, const ShaderRecompiler::TableCall& call, std::uint32_t (*expectedOf)(std::uint32_t) = Expected) {
    Prepare();
    const std::vector<ShaderRecompiler::TableCall> calls{call};
    const std::vector<std::vector<ShaderRecompiler::TableCallee>> callees{Callees()};
    const auto linked = ShaderRecompiler::LinkCalls(program, {}, {}, calls, callees);
    const auto result = Compile(linked.code, linked.fallbacks, {}, 0x700000u, target);
    device.Dispatch(result, Groups, 1, 1, {}, 0x700000u);
    device.WaitIdle();
    Check("linked", expectedOf);
}

void RunContinued(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, const ShaderRecompiler::SplitTableCallPrograms& programs, bool gpuRounds = false) {
    Prepare();
    Require(programs.continuation, "the loop caller's programs do not continue across dispatches");
    std::vector<const ShaderRecompiler::SplitTableCallProgram*> parts{&programs.entry};
    for (const auto& callee : programs.callees) parts.push_back(callee.get());
    parts.push_back(&programs.resume);
    std::vector<ShaderRecompiler::RecompileResult> results;
    for (std::size_t part = 0; part < parts.size(); ++part) {
        results.push_back(Compile(parts[part]->code, {}, parts[part]->plan, 0x740000u + part * 0x1000u, target));
        Require(results.back().splitStateLanes == Lanes, "continued part " + std::to_string(part) + " reports " + std::to_string(results.back().splitStateLanes) + " lanes per workgroup");
    }
    const auto capacity = SliceGroups * Lanes;
    for (std::uint32_t slice = 0; slice * SliceGroups < Groups; ++slice) {
        const auto run = [&](std::size_t part, bool readTargets, std::int32_t listed = -1, const std::vector<std::uint64_t>* select = nullptr, bool selectBegin = false) {
            AgcDriver::VulkanDevice::SplitSlice current{capacity, slice * SliceGroups, SliceGroups, ShaderRecompiler::SplitStateAbi::TotalSlots(programs.stateVectors), readTargets, ShaderRecompiler::SplitStateAbi::TargetSlot(programs.stateVectors)};
            if (gpuRounds) {
                current.listTargets = AgcDriver::VulkanDevice::SplitSelectMaxTargets;
                current.lanesPerGroup = Lanes;
                current.listed = listed;
                if (select != nullptr) current.selectTargets = *select;
                current.selectBegin = selectBegin;
            }
            device.SetSplitSlice(current);
            device.Dispatch(results[part], Groups, 1, 1, {}, 0x740000u + part * 0x1000u);
            device.SetSplitSlice(std::nullopt);
            std::vector<std::size_t> called;
            if (!readTargets) return called;
            device.WaitIdle();
            const auto words = device.SplitTargets();
            const auto lanes = std::min(capacity, (Groups - slice * SliceGroups) * Lanes);
            for (std::uint32_t lane = 0; lane < lanes; ++lane) {
                const auto address = static_cast<std::uint64_t>(words[ShaderRecompiler::SplitStateAbi::HeaderDwords + lane]) | static_cast<std::uint64_t>(words[ShaderRecompiler::SplitStateAbi::HeaderDwords + capacity + lane]) << 32u;
                if (address == 0) continue;
                const auto found = std::ranges::find_if(Callees(), [&](const auto& callee) { return callee.target == address; });
                Require(found != Callees().end(), "a continued lane calls an address outside its call table");
                const auto part = static_cast<std::size_t>(found - Callees().begin()) + 1u;
                if (std::ranges::find(called, part) == called.end()) called.push_back(part);
            }
            return called;
        };
        auto called = run(0, true);
        for (std::uint32_t round = 0; !called.empty(); ++round) {
            Require(round < 8u, "continued lanes still call after 8 rounds");
            if (!gpuRounds || round == 0u) {
                for (const auto part : called) static_cast<void>(run(part, false));
                called = run(parts.size() - 1u, true);
                continue;
            }
            std::vector<std::uint64_t> selected;
            for (const auto part : called) selected.push_back(Callees()[part - 1u].target);
            constexpr std::uint32_t Batch = 4u;
            for (std::uint32_t gpuRound = 0; gpuRound < Batch; ++gpuRound) {
                for (std::size_t index = 0; index < called.size(); ++index) static_cast<void>(run(called[index], false, static_cast<std::int32_t>(index), index == 0u ? &selected : nullptr, index == 0u && gpuRound == 0u));
                const auto read = run(parts.size() - 1u, gpuRound + 1u == Batch, static_cast<std::int32_t>(called.size()));
                if (gpuRound + 1u == Batch) {
                    Require(device.SplitTargets()[ShaderRecompiler::SplitStateAbi::RoundDword] != 0u, "a GPU-selected batch of continued rounds ran no round");
                    called = read;
                }
            }
        }
    }
    device.WaitIdle();
    Check("continued", ExpectedLoop);
}

bool SharesCallees(const std::vector<std::uint32_t>& code, const std::vector<ShaderRecompiler::TableCallee>& callees, const std::string& name) {
    const auto program = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(code);
    const auto calls = ShaderRecompiler::FindTableCalls(program, ShaderRecompiler::SwappcInfo{false, 0u, UserData, Lanes});
    Require(calls.size() == 1u, name + " holds " + std::to_string(calls.size()) + " table calls");
    std::string refusal;
    const auto split = ShaderRecompiler::SplitTableCall(program, calls[0], callees, Lanes, refusal);
    Require(split.has_value(), name + " cannot split: " + refusal);
    const auto programs = ShaderRecompiler::BuildSplitTableCallPrograms(program, calls[0], callees, *split, Vectors);
    bool shares = false;
    for (const auto& part : programs.callees) shares = shares || std::ranges::find(part->code, code[3]) == part->code.end();
    return shares;
}

void RunSplit(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, const ShaderRecompiler::SplitTableCallPrograms& programs, bool indirect, bool stuck = false, std::uint32_t (*expectedOf)(std::uint32_t) = Expected, bool gpuRounds = false, std::uint32_t threads = 0, bool fullExec = false, bool heap = false) {
    Prepare();
    std::vector<const ShaderRecompiler::SplitTableCallProgram*> parts{&programs.entry};
    for (const auto& callee : programs.callees) parts.push_back(callee.get());
    const bool repeats = !programs.repeat.code.empty();
    if (repeats) parts.push_back(&programs.repeat);
    parts.push_back(&programs.resume);
    std::vector<ShaderRecompiler::RecompileResult> results;
    for (std::size_t part = 0; part < parts.size(); ++part) {
        results.push_back(Compile(parts[part]->code, {}, parts[part]->plan, 0x710000u + part * 0x1000u, target, threads != 0));
        Require(results.back().splitStateLanes == Lanes, "split part " + std::to_string(part) + " reports " + std::to_string(results.back().splitStateLanes) + " lanes per workgroup");
    }
    Require(!heap || results.back().bindlessHeap, "the split resume program does not read the bindless heap");
    const auto slices = indirect ? (Groups + SliceGroups - 1u) / SliceGroups + 1u : (Groups + SliceGroups - 1u) / SliceGroups;
    const auto capacity = SliceGroups * Lanes;
    bool stayed = false;
    for (std::uint32_t slice = 0; slice < slices; ++slice) {
        std::vector<std::uint64_t> called;
        const auto run = [&](std::size_t part, bool readTargets, std::int32_t listed = -1, const std::vector<std::uint64_t>* select = nullptr, bool selectBegin = false) {
            AgcDriver::VulkanDevice::SplitSlice current{capacity, slice * SliceGroups, SliceGroups, ShaderRecompiler::SplitStateAbi::TotalSlots(programs.stateVectors), readTargets, ShaderRecompiler::SplitStateAbi::TargetSlot(programs.stateVectors)};
            if (gpuRounds) {
                current.listTargets = AgcDriver::VulkanDevice::SplitSelectMaxTargets;
                current.lanesPerGroup = Lanes;
                current.listed = listed;
                if (select != nullptr) current.selectTargets = *select;
                current.selectBegin = selectBegin;
            }
            device.SetSplitSlice(current);
            if (threads != 0) device.DispatchIndirect(results[part], reinterpret_cast<std::uintptr_t>(ThreadArguments.data()), {}, 0x710000u + part * 0x1000u, nullptr, nullptr, {Lanes, 1, 1});
            else if (indirect) device.DispatchIndirect(results[part], reinterpret_cast<std::uintptr_t>(Arguments.data()), {}, 0x710000u + part * 0x1000u);
            else device.Dispatch(results[part], Groups, 1, 1, {}, 0x710000u + part * 0x1000u);
            device.SetSplitSlice(std::nullopt);
            if (!readTargets) return false;
            device.WaitIdle();
            const auto words = device.SplitTargets();
            const auto lanes = slice * SliceGroups >= Groups ? 0u : std::min(capacity, (Groups - slice * SliceGroups) * Lanes);
            called.clear();
            for (std::uint32_t lane = 0; lane < lanes; ++lane) {
                const auto low = words[ShaderRecompiler::SplitStateAbi::HeaderDwords + lane];
                const auto high = words[ShaderRecompiler::SplitStateAbi::HeaderDwords + capacity + lane];
                if ((low | high) == 0u) continue;
                const auto address = static_cast<std::uint64_t>(low) | static_cast<std::uint64_t>(high) << 32u;
                if (std::ranges::find(called, address) == called.end()) called.push_back(address);
            }
            return !called.empty();
        };
        const auto calleePart = [&](std::uint64_t address) {
            for (std::size_t index = 0; index < programs.callees.size(); ++index) {
                const auto& plan = programs.callees[index]->plan;
                if (plan.size() >= 4u && (static_cast<std::uint64_t>(plan[2]) | static_cast<std::uint64_t>(plan[3]) << 32u) == address) return index + 1u;
            }
            Require(false, "a split lane calls a callee no part serves");
            return std::size_t{0};
        };
        static_cast<void>(run(0, false));
        for (std::uint32_t round = 0;; ++round) {
            for (std::size_t part = 1; part <= programs.callees.size(); ++part) static_cast<void>(run(part, false));
            if (!repeats || !run(parts.size() - 2u, true)) break;
            if (gpuRounds && round < 8u) {
                const auto selected = called;
                constexpr std::uint32_t rounds = 4u;
                for (std::uint32_t gpuRound = 0; gpuRound < rounds; ++gpuRound) {
                    for (std::size_t index = 0; index < selected.size(); ++index) static_cast<void>(run(calleePart(selected[index]), false, static_cast<std::int32_t>(index), index == 0u ? &selected : nullptr, index == 0u && gpuRound == 0u));
                    static_cast<void>(run(parts.size() - 2u, gpuRound + 1u == rounds, static_cast<std::int32_t>(selected.size())));
                }
                const auto ran = device.SplitTargets()[ShaderRecompiler::SplitStateAbi::RoundDword];
                Require(ran <= rounds && (stuck || ran != 0u || called.empty()), "GPU-selected split rounds ran " + std::to_string(ran) + " of " + std::to_string(rounds) + " rounds");
                if (called.empty()) break;
            }
            if (round == 8u) {
                Require(stuck, "split lanes still repeat their callee after 8 rounds");
                stayed = true;
                break;
            }
        }
        static_cast<void>(run(parts.size() - 1u, false));
    }
    device.WaitIdle();
    if (stuck) {
        Require(stayed || AgcDriver::Graphics::LoopGuardTripped(), "a split callee that keeps its lanes in the waterfall neither tripped the loop guard nor kept its lanes calling");
        return;
    }
    if (threads == 0) {
        Check(indirect ? "split indirect" : "split", heap ? ExpectedHeap : expectedOf);
        return;
    }
    for (std::uint32_t index = 0; index < Lanes * Groups; ++index) {
        const auto expected = index < threads || fullExec ? expectedOf(index) : 0xdeadbeefu;
        if (Output[index] != expected) throw std::runtime_error("split thread-dimension indirect: invocation " + std::to_string(index) + " holds " + std::to_string(Output[index]) + ", expected " + std::to_string(expected));
    }
}

std::size_t FunctionCalls(std::span<const std::uint32_t> spirv) {
    std::size_t calls = 0;
    for (std::size_t at = 5; at < spirv.size() && (spirv[at] >> 16u) != 0u; at += spirv[at] >> 16u) calls += (spirv[at] & 0xffffu) == 57u;
    return calls;
}

void RunReads(AgcDriver::VulkanDevice& device, ShaderRecompiler::SpirvTarget target, const ShaderRecompiler::RdnaProgram& program, const ShaderRecompiler::TableCall& call) {
    target.runtimeBufferDescriptors = true;
    const auto build = [&](std::uint32_t copies) {
        const auto callees = ReadCallees(copies);
        std::string refusal;
        const auto split = ShaderRecompiler::SplitTableCall(program, call, callees, Lanes, refusal);
        Require(split.has_value(), "the waterfall caller cannot split with a callee that reads buffers: " + refusal);
        return ShaderRecompiler::BuildSplitTableCallPrograms(program, call, callees, *split, Vectors);
    };
    const auto programs = build(ReadCopies);
    GuestAllocations::Mutation().Add(Guest, GuestBytes, true, true, true, true);
    RunSplit(device, target, programs, false, false, ExpectedReads);
    GuestAllocations::Mutation().Remove(Guest);
    Prepare();
    const auto calls = [&](const ShaderRecompiler::SplitTableCallPrograms& built) {
        const auto part = Compile(built.callees[1]->code, {}, built.callees[1]->plan, 0x720000u, target);
        return FunctionCalls(part.spirv.Words());
    };
    const auto once = calls(build(1u));
    const auto repeated = calls(programs);
    std::printf("wave%u split callee function calls: %zu for %u loads, %zu for %u loads\n", Lanes, once, 6u, repeated, 6u * ReadCopies);
    Require(Lanes != target.subgroupSize || repeated == once, "neighbouring loads of a split callee each make their own read call");
}

void RequireChainBeforeCallee(const std::vector<std::uint32_t>& code) {
    const auto program = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(code);
    const auto call = std::ranges::find_if(program.instructions, [](const ShaderRecompiler::RdnaInstruction& instruction) { return instruction.op == ShaderRecompiler::RdnaOpcode::SCallB64; });
    Require(call != program.instructions.end(), "a continued callee part has no call");
    auto chain = call;
    while (chain != program.instructions.begin() && std::prev(chain)->op != ShaderRecompiler::RdnaOpcode::SEndpgm) --chain;
    Require(chain != program.instructions.begin(), "a continued callee part has no exit before its callee");
    const auto exit = std::prev(chain)->programCounter;
    bool leaves = false;
    for (auto at = chain; at != call; ++at) {
        if (!ShaderRecompiler::IsConditionalBranchOpcode(at->op)) continue;
        const bool inChain = at->branchTarget >= chain->programCounter && at->branchTarget < call->programCounter;
        Require(inChain || at->branchTarget == exit, "a continued callee part jumps past its callee, or away from its exit, when its target does not match");
        leaves = leaves || at->branchTarget == exit;
    }
    Require(leaves, "a continued callee part has no branch to its exit when its target does not match");
}

int RunBindless(AgcDriver::VulkanDevice& device) {
    if (device.BindlessService() == nullptr) {
        const auto& reason = device.BindlessUnsupportedReason();
        Require(!reason.empty(), "--bindless requires APS5_BINDLESS_IMAGES=1 and an initialized texture service");
        std::printf("split table call bindless run skipped, the device lacks %s\n", reason.c_str());
        return VulkanTestSkipped;
    }
    std::uint32_t executed = 0;
    for (const auto [lanes, hostWave] : {std::pair{32u, 32u}, std::pair{64u, 32u}, std::pair{64u, 64u}}) {
        Lanes = lanes;
        Prepare();
        const auto target = device.ComputeTarget(hostWave);
        if (target.subgroupSize != hostWave) {
            std::printf("split table call: skipped guest wave %u on host subgroup %u\n", lanes, hostWave);
            continue;
        }
        const auto caller = HeapCaller();
        const auto program = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(caller);
        const auto calls = ShaderRecompiler::FindTableCalls(program, ShaderRecompiler::SwappcInfo{false, 0u, UserData, Lanes});
        Require(calls.size() == 1u, "the heap caller holds " + std::to_string(calls.size()) + " table calls");
        std::string refusal;
        const auto split = ShaderRecompiler::SplitTableCall(program, calls[0], Callees(), Lanes, refusal);
        Require(split.has_value(), "the heap caller cannot split: " + refusal);
        const auto programs = ShaderRecompiler::BuildSplitTableCallPrograms(program, calls[0], Callees(), *split, Vectors);
        RunSplit(device, target, programs, false, false, Expected, false, 0, false, true);
        RunSplit(device, target, programs, true, false, Expected, false, 0, false, true);
        std::printf("bindless wave%u on host subgroup %u passed\n", lanes, target.subgroupSize);
        ++executed;
    }
    if (executed == 0u) {
        std::printf("split table call bindless run skipped, the device runs neither a 32- nor a 64-lane host subgroup\n");
        return VulkanTestSkipped;
    }
    std::printf("split table call bindless run tests passed, %u of 3 rows ran\n", executed);
    return 0;
}

}

int main(int argc, char** argv) {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (argc == 2 && std::strcmp(argv[1], "--bindless") == 0) return RunBindless(*device);
        for (const auto [lanes, hostWave] : {std::pair{32u, 32u}, std::pair{64u, 32u}, std::pair{64u, 64u}}) {
            Lanes = lanes;
            const auto target = device->ComputeTarget(hostWave);
            const auto caller = Caller();
            const auto program = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(caller);
            const ShaderRecompiler::SwappcInfo swappc{false, 0u, UserData, Lanes};
            const auto calls = ShaderRecompiler::FindTableCalls(program, swappc);
            Require(calls.size() == 1u, "the waterfall caller holds " + std::to_string(calls.size()) + " table calls");
            std::string refusal;
            const auto split = ShaderRecompiler::SplitTableCall(program, calls[0], Callees(), Lanes, refusal);
            Require(split.has_value(), "the waterfall caller cannot split: " + refusal);
            RunLinked(*device, target, program, calls[0]);
            const auto programs = ShaderRecompiler::BuildSplitTableCallPrograms(program, calls[0], Callees(), *split, Vectors);
            RunSplit(*device, target, programs, false);
            RunSplit(*device, target, programs, true);
            RunReads(*device, target, program, calls[0]);
            for (const auto& part : programs.callees) Require(std::ranges::find(part->code, caller[3]) == part->code.end(), "a split callee part replays the caller before its waterfall loop");
            const auto sibling = Caller(40u);
            const auto siblingProgram = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(sibling);
            const auto siblingCalls = ShaderRecompiler::FindTableCalls(siblingProgram, swappc);
            Require(siblingCalls.size() == 1u, "the sibling caller holds " + std::to_string(siblingCalls.size()) + " table calls");
            std::string siblingRefusal;
            const auto siblingSplit = ShaderRecompiler::SplitTableCall(siblingProgram, siblingCalls[0], Callees(), Lanes, siblingRefusal);
            Require(siblingSplit.has_value(), "the sibling caller cannot split: " + siblingRefusal);
            const auto siblingPrograms = ShaderRecompiler::BuildSplitTableCallPrograms(siblingProgram, siblingCalls[0], Callees(), *siblingSplit, Vectors);
            Require(siblingPrograms.callees.size() == programs.callees.size(), "the sibling caller builds a different number of split callee parts");
            for (std::size_t part = 0; part < programs.callees.size(); ++part) Require(siblingPrograms.callees[part]->code == programs.callees[part]->code && siblingPrograms.callees[part]->plan == programs.callees[part]->plan, "callers that differ outside the callee's registers build different split callee parts");
            RunSplit(*device, target, siblingPrograms, false);
            const auto picker = Caller(40u, 5u);
            const auto pickerProgram = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(picker);
            const auto pickerCalls = ShaderRecompiler::FindTableCalls(pickerProgram, swappc);
            Require(pickerCalls.size() == 1u, "the caller that picks from v5 holds " + std::to_string(pickerCalls.size()) + " table calls");
            const auto pickerSplit = ShaderRecompiler::SplitTableCall(pickerProgram, pickerCalls[0], Callees(), Lanes, siblingRefusal);
            Require(pickerSplit.has_value(), "the caller that picks from v5 cannot split: " + siblingRefusal);
            const auto pickerPrograms = ShaderRecompiler::BuildSplitTableCallPrograms(pickerProgram, pickerCalls[0], Callees(), *pickerSplit, Vectors);
            for (std::size_t part = 0; part < programs.callees.size(); ++part) Require(pickerPrograms.callees[part]->code == programs.callees[part]->code && pickerPrograms.callees[part]->plan == programs.callees[part]->plan, "callers that pick from different registers build different split callee parts");
            RunSplit(*device, target, pickerPrograms, false);
            RunSplit(*device, target, pickerPrograms, true);
            ThreadArguments = {Lanes * Groups - 5u, 1, 1, 0};
            RunSplit(*device, target, programs, true, false, Expected, false, ThreadArguments[0]);
            const auto fullExecCaller = FullExecCaller();
            const auto fullExecProgram = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(fullExecCaller);
            const auto fullExecCalls = ShaderRecompiler::FindTableCalls(fullExecProgram, swappc);
            Require(fullExecCalls.size() == 1u, "the full exec caller holds " + std::to_string(fullExecCalls.size()) + " table calls");
            std::string fullExecRefusal;
            const auto fullExecSplit = ShaderRecompiler::SplitTableCall(fullExecProgram, fullExecCalls[0], Callees(), Lanes, fullExecRefusal);
            Require(fullExecSplit.has_value(), "the full exec caller cannot split: " + fullExecRefusal);
            RunLinked(*device, target, fullExecProgram, fullExecCalls[0]);
            RunSplit(*device, target, ShaderRecompiler::BuildSplitTableCallPrograms(fullExecProgram, fullExecCalls[0], Callees(), *fullExecSplit, Vectors), true, false, Expected, false, ThreadArguments[0], true);
            std::string stuckRefusal;
            const auto stuck = ShaderRecompiler::SplitTableCall(program, calls[0], StuckCallees(), Lanes, stuckRefusal);
            Require(stuck.has_value(), "the waterfall caller cannot split with a stuck callee: " + stuckRefusal);
            const auto stuckPrograms = ShaderRecompiler::BuildSplitTableCallPrograms(program, calls[0], StuckCallees(), *stuck, Vectors);
            Require(!stuckPrograms.repeat.code.empty(), "a shared callee that writes the waterfall marker builds no repeat part");
            RunSplit(*device, target, stuckPrograms, false, true);
            std::string repeatRefusal;
            const auto repeat = ShaderRecompiler::SplitTableCall(program, calls[0], RepeatCallees(), Lanes, repeatRefusal);
            Require(repeat.has_value(), "the waterfall caller cannot split with a repeating callee: " + repeatRefusal);
            const auto repeatPrograms = ShaderRecompiler::BuildSplitTableCallPrograms(program, calls[0], RepeatCallees(), *repeat, Vectors);
            Require(!repeatPrograms.repeat.code.empty(), "a callee that writes the waterfall marker builds no repeat part");
            Require(std::ranges::find(repeatPrograms.callees[2]->code, caller[3]) == repeatPrograms.callees[2]->code.end(), "a callee that writes the waterfall marker replays the caller");
            RunSplit(*device, target, repeatPrograms, false, false, ExpectedRepeat);
            RunSplit(*device, target, repeatPrograms, true, false, ExpectedRepeat);
            RunSplit(*device, target, repeatPrograms, false, false, ExpectedRepeat, true);
            RunSplit(*device, target, repeatPrograms, true, false, ExpectedRepeat, true);
            const auto siblingRepeat = ShaderRecompiler::SplitTableCall(siblingProgram, siblingCalls[0], RepeatCallees(), Lanes, repeatRefusal);
            Require(siblingRepeat.has_value(), "the sibling caller cannot split with a repeating callee: " + repeatRefusal);
            const auto siblingRepeatPrograms = ShaderRecompiler::BuildSplitTableCallPrograms(siblingProgram, siblingCalls[0], RepeatCallees(), *siblingRepeat, Vectors);
            Require(siblingRepeatPrograms.repeat.code.empty(), "a caller whose marker the callee leaves alone builds a repeat part");
            Require(siblingRepeatPrograms.callees[2]->code == repeatPrograms.callees[2]->code && siblingRepeatPrograms.callees[2]->plan == repeatPrograms.callees[2]->plan, "callers whose markers differ build different split callee parts");
            for (std::size_t part = 0; part < 2u; ++part) Require(std::ranges::find(repeatPrograms.callees[part]->code, caller[3]) != repeatPrograms.callees[part]->code.end() && std::ranges::find(siblingRepeatPrograms.callees[part]->code, caller[3]) == siblingRepeatPrograms.callees[part]->code.end(), "a marker-free callee shares a part in a table whose callees write the marker");
            const auto siblingMarker = ShaderRecompiler::SplitTableCall(siblingProgram, siblingCalls[0], SiblingRepeatCallees(), Lanes, repeatRefusal);
            Require(siblingMarker.has_value(), "the sibling caller cannot split with a callee that repeats on its marker: " + repeatRefusal);
            const auto siblingMarkerPrograms = ShaderRecompiler::BuildSplitTableCallPrograms(siblingProgram, siblingCalls[0], SiblingRepeatCallees(), *siblingMarker, Vectors);
            Require(siblingMarkerPrograms.repeat.code == repeatPrograms.repeat.code && siblingMarkerPrograms.repeat.plan == repeatPrograms.repeat.plan && siblingMarkerPrograms.repeat.shared, "callers whose markers differ build different repeat parts");
            RunSplit(*device, target, siblingMarkerPrograms, false, false, ExpectedRepeat);
            RunSplit(*device, target, siblingMarkerPrograms, true, false, ExpectedRepeat);
            const auto narrowPrograms = ShaderRecompiler::BuildSplitTableCallPrograms(siblingProgram, siblingCalls[0], RepeatCallees(), *siblingRepeat, 44u);
            Require(narrowPrograms.callees[2]->code == repeatPrograms.callees[2]->code && narrowPrograms.callees[2]->plan == repeatPrograms.callees[2]->plan, "a callee that touches VGPRs above the caller's allocation builds a part of its own");
            RunSplit(*device, target, narrowPrograms, false, false, ExpectedOnce);
            Require(SharesCallees(Caller(), Callees(), "the waterfall caller"), "the waterfall caller shares no split callee part");
            Require(!SharesCallees(Caller(48u, 0u, {0x7e000289u}), Callees(), "a caller that rewrites its pick register"), "a caller that rewrites its pick register after the pick shares a split callee part");
            Require(!SharesCallees(Caller(48u, 0u, {}, {0x7daa6081u}), RepeatCallees(), "a caller that tests its marker against 1"), "a caller whose waterfall tail tests its marker for more than nonzero shares a split callee part");
            Require(!SharesCallees(Caller(48u, 0u, {}, {0x7daa6480u}), Callees(), "a caller that filters on v50"), "a caller whose waterfall tail filters on a register it does not clear shares a split callee part");
            const auto reads = [](std::uint32_t scalar) { return std::vector<ShaderRecompiler::TableCallee>{{0x10000u, {0x4a020200u | scalar, 0xbe80200eu}}}; };
            Require(SharesCallees(Caller(), reads(12u), "a callee that reads user data"), "a callee that reads user data shares no split callee part");
            Require(!SharesCallees(Caller(), reads(21u), "a callee that reads a value derived from the call target registers"), "a callee whose input the caller derives from the launch value of the call target registers shares a split callee part");
            Require(!SharesCallees(Caller(), reads(40u), "a callee that reads the saved EXEC"), "a callee that reads the EXEC the caller saved for the waterfall shares a split callee part");
            Require(!SharesCallees(Caller(48u, 0u, {0x7e500280u}, {0x7daa5080u}), {RepeatCallees()[2]}, "a caller that also drops lanes on v40"), "a caller whose waterfall tail tests a second cleared register shares a split callee part that repeats on its marker");
            Require(!SharesCallees(Caller(48u, 0u, {0x7e500280u}, {0x7daa5080u}), {RepeatCallees()[2], SiblingRepeatCallees()[2]}, "a caller whose callees repeat on different markers"), "callees that repeat on different markers share split callee parts");
            const auto loopCaller = LoopCaller();
            const auto loopProgram = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(loopCaller);
            const auto loopCalls = ShaderRecompiler::FindTableCalls(loopProgram, swappc);
            Require(loopCalls.size() == 1u, "the loop caller holds " + std::to_string(loopCalls.size()) + " table calls");
            RunLinked(*device, target, loopProgram, loopCalls[0], ExpectedLoop);
            std::string loopRefusal;
            const auto continuation = ShaderRecompiler::ContinueTableCall(loopProgram, loopCalls[0], Callees(), Vectors, loopRefusal);
            Require(continuation.has_value(), "the loop caller cannot continue: " + loopRefusal);
            const auto continued = ShaderRecompiler::BuildTableCallContinuation(loopProgram, loopCalls[0], Callees(), *continuation);
            for (const auto& part : continued.callees) RequireChainBeforeCallee(part->code);
            RunContinued(*device, target, continued);
            RunContinued(*device, target, continued, true);
            const auto spillCaller = SpillCaller();
            const auto spillProgram = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(spillCaller);
            const auto spillCalls = ShaderRecompiler::FindTableCalls(spillProgram, swappc);
            Require(spillCalls.size() == 1u, "the caller that spills to a lane holds " + std::to_string(spillCalls.size()) + " table calls");
            RunLinked(*device, target, spillProgram, spillCalls[0], ExpectedLoop);
            const auto spillContinuation = ShaderRecompiler::ContinueTableCall(spillProgram, spillCalls[0], Callees(), Vectors, loopRefusal);
            Require(spillContinuation.has_value(), "the caller that spills to a lane cannot continue: " + loopRefusal);
            if (target.subgroupSize >= 32u) RunContinued(*device, target, ShaderRecompiler::BuildTableCallContinuation(spillProgram, spillCalls[0], Callees(), *spillContinuation));
            else std::printf("skipped, a lane read back in a continued part needs subgroup size 32 or more, device reports %u\n", target.subgroupSize);
            std::printf("wave%u on host subgroup %u passed\n", lanes, target.subgroupSize);
        }
        std::puts("split table call run tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
