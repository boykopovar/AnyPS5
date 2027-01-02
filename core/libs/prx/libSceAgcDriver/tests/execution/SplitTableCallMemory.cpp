#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "ControlFlow/GraphBuilder.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "Recompiler.hpp"
#include "SplitStateAbi.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#include "tests/TemporaryFile.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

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
constexpr std::uint32_t TextureOffset = 0x280;
constexpr std::uint32_t ScratchDwords = 16;
constexpr std::uint32_t Regions = 9;
constexpr std::uint32_t RegionDwords = MaxThreads * Groups;
constexpr std::uint32_t ScalarStored = 64;
constexpr std::uint64_t PartAddress = 0x740000u;

alignas(256) std::array<std::uint32_t, MaxThreads * Groups> Input{};
alignas(256) std::array<std::uint32_t, RegionDwords * Regions> Output{};
alignas(4096) std::array<std::uint32_t, MaxThreads * 8> Texels{};
alignas(256) std::array<std::uint32_t, TableEntries * 4> Table{};
alignas(256) std::array<std::uint32_t, TextureOffset / 4 + 8> Block{};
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

enum class Program { Plain, Once, SameLoad, ChangedLoad, ChangedEnd, ChangedVector, ChangedLane };

std::vector<std::uint32_t> Caller(std::uint32_t wave, Program program) {
    const auto threads = wave * 2u;
    const auto waveShift = wave == 64u ? 6u : 5u;
    const auto wide = wave == 64u ? 0x100u : 0u;
    std::vector<std::uint32_t> code{
        0x8f15000eu | ((129u + waveShift) << 8u), 0xbe97030eu, 0x4a060015u, 0x34040682u, 0xe0301000u, 0x80000102u, 0xbf8c3f70u, 0xbeaa037eu + wide, 0xbe960380u,
        0x36080087u, 0x36080817u, 0x4a080881u, 0x2c0a0080u | waveShift, 0x4a080905u, 0x34160082u, 0x341e0083u, 0x7e180280u, 0x7e240280u, 0x7e260280u, 0xbefc03c1u,
    };
    const bool stores = program == Program::ChangedVector || program == Program::ChangedLane;
    if (stores) code.insert(code.end(), {0xe0301000u | RegionDwords * 4u, 0x80013202u, 0xbf8c3f70u, 0x7e640532u});
    const auto loop = static_cast<std::int32_t>(code.size());
    code.insert(code.end(), {
        0xbf068016u, 0xbf840006u, 0xd8340000u, 0x0000010bu, 0xd9340000u | threads * 4u, 0x0000120fu, 0xdc704004u, 0x007d030cu,
        0x7e300505u, 0x80141816u, 0x8f148414u, 0xf4080406u, 0xfa000270u, 0xbf8cc07fu, 0xf4280208u, 0x28000000u, 0xbf8cc07fu, 0xbe8e0308u, 0xbe8f0309u, 0xbe8e210eu,
        0xd8000000u, 0x0000010bu, 0x7e200301u, 0x7e220301u, 0xd9000000u | threads * 4u, 0x0000100fu,
        0xdc304004u, 0x0d7d000cu, 0xbf8c0000u, 0x4a1a1b01u, 0xdc704004u, 0x007d0d0cu,
    });
    if (stores) code.insert(code.end(), {0xe0701000u | RegionDwords * 4u, 0x80010102u});
    code.insert(code.end(), {0x80168116u, 0x7da20816u});
    code.push_back(0xbf890000u | (static_cast<std::uint32_t>(loop - static_cast<std::int32_t>(code.size() + 1u)) & 0xffffu));
    code.insert(code.end(), {
        0xbefe032au + wide, 0xd8d80000u, 0x0e00000bu, 0xd9d80000u | threads * 4u, 0x1400000fu, 0xdc304004u, 0x0d7d000cu, 0xbf8c0000u,
        0x3a02030eu, 0x4a02030du, 0x3a020314u, 0x4a020315u,
    });
    if (stores) code.push_back(program == Program::ChangedVector ? 0x4a020332u : 0x4a020232u);
    code.insert(code.end(), {0xe0701000u, 0x80010102u, 0xbf810000u});
    return code;
}

std::array<std::uint32_t, 2> Buffer(std::uint32_t opcode, std::uint32_t data, std::uint32_t resource, std::uint32_t offsetRegister) {
    return {0xe0001000u | opcode << 18u, offsetRegister << 24u | resource << 16u | data << 8u | 2u};
}

std::vector<std::uint32_t> OnceCaller(std::uint32_t wave) {
    constexpr std::uint32_t Load = 0x0cu, Store = 0x1cu, AtomicAdd = 0x32u, Zero = 0x80u;
    const auto waveShift = wave == 64u ? 6u : 5u;
    const auto wide = wave == 64u ? 0x100u : 0u;
    std::vector<std::uint32_t> code{0x8f15000eu | ((129u + waveShift) << 8u), 0x4a060015u, 0x34040682u};
    const auto add = [&](auto words) { code.insert(code.end(), words.begin(), words.end()); };
    const auto words = [&](std::initializer_list<std::uint32_t> list) { code.insert(code.end(), list); };
    for (std::uint32_t region = 1; region < Regions; ++region) code.push_back(0xb0000000u | (23u + region) << 16u | region * RegionDwords * 4u);
    add(Buffer(Load, 1u, 0u, Zero));
    words({0xbf8c3f70u, 0xbeaa037eu + wide, 0xbe960380u, 0x36080083u, 0x2c0a0080u | waveShift, 0x4a080905u, 0x4a080881u, 0x34160082u, 0xbefc03c1u, 0x7e180280u, 0x7e1e0281u, 0x7e100300u, 0x7e12020eu, 0xf40c0c06u, 0xfa000000u | TextureOffset, 0xbf8cc07fu});
    words({0x7e640281u});
    auto returning = Buffer(AtomicAdd, 50u, 1u, 24u);
    returning[0] |= 1u << 14u;
    add(returning);
    words({0xbf8c3f70u, 0x7e64cb00u});
    add(Buffer(Store, 1u, 1u, 25u));
    words({0xd8340000u, 0x0e00010bu, 0xdc704004u, 0x007d010cu, 0xf0200108u, 0x000c0108u});
    words({0x7e420502u, 0x8022211cu, 0x8023211du, 0xbea40381u, 0xf5090902u, 34u << 25u, 0xbf8cc07fu, 0xbea50300u | (128u + ScalarStored), 0xf4600942u, 35u << 25u, 0xbea60381u});
    const auto loop = static_cast<std::int32_t>(code.size());
    add(Buffer(AtomicAdd, 15u, 1u, 25u));
    words({0xd8000000u, 0x0e000f0bu, 0xdc304004u, 0x0d7d000cu, 0xbf8c0000u, 0x4a1a1f0du, 0xdc704004u, 0x007d0d0cu, 0xf0440108u, 0x000c0f08u, 0xf5080982u, 35u << 25u});
    words({0x8f148416u, 0xf4080406u, 0xfa000270u, 0xbf8cc07fu, 0xf4280208u, 0x28000000u, 0xbf8cc07fu, 0xbe8e0308u, 0xbe8f0309u, 0xbe8e210eu, 0x80168116u, 0x7da20816u});
    code.push_back(0xbf890000u | (static_cast<std::uint32_t>(loop - static_cast<std::int32_t>(code.size() + 1u)) & 0xffffu));
    words({0xbefe032au + wide, 0xd8d80000u, 0x0e00000bu, 0xdc304004u, 0x0d7d000cu, 0xf0000108u, 0x000c2908u, 0xbf8c0000u, 0x4a020215u, 0x4a6c0024u});
    add(Buffer(Store, 1u, 1u, Zero));
    add(Buffer(Store, 14u, 1u, 26u));
    add(Buffer(Store, 13u, 1u, 27u));
    add(Buffer(Store, 41u, 1u, 30u));
    add(Buffer(Store, 54u, 1u, 31u));
    code.push_back(0xbf810000u);
    return code;
}

std::uint32_t Initial(std::uint32_t region, std::uint32_t index) {
    return region << 16u | index;
}

void CheckOnce(std::uint32_t wave, const std::string& name) {
    static constexpr std::array<const char*, Regions> names{"a callee's result and a scalar computed from the call's own target registers", "the buffer atomic", "the buffer store", "the LDS write", "the scratch store", "the scalar atomic", "the scalar store", "the image store", "the results of the two atomics"};
    const auto threads = wave * 2u;
    const auto calls = [&](std::uint32_t index) { return (index % threads & 3u) + index % threads / wave + 1u; };
    for (std::uint32_t region = 0; region < Regions; ++region) {
        for (std::uint32_t index = 0; index < threads * Groups; ++index) {
            const auto first = index - index % wave;
            auto expected = Input[index] + calls(index);
            if (region == 0u) {
                expected = Input[index];
                for (std::uint32_t round = 0; round < calls(index); ++round) expected = Served(expected, round);
                expected += index / threads * threads;
            } else if (region == 1u) expected = Initial(1u, index) + 1u;
            else if (region == 5u) expected = Initial(5u, index) + (index == first ? 1u : 0u);
            else if (region == 6u) expected = index == first ? ScalarStored + calls(first + 3u) : Initial(6u, index);
            else if (region == 8u) expected = Initial(1u, index) + Initial(5u, first);
            const auto value = Output[region * RegionDwords + index];
            if (value == expected) continue;
            char text[256];
            std::snprintf(text, sizeof(text), "%s: %s before the loop: invocation %u holds 0x%08x, expected 0x%08x", name.c_str(), names[region], index, value, expected);
            throw std::runtime_error(text);
        }
    }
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
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Texels.data()));
    const std::array<std::uint32_t, 8> texture{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (20u << 20u) | (((MaxThreads - 1u) & 3u) << 30u), ((MaxThreads - 1u) >> 2u) | (7u << 14u), 0xfacu | (9u << 28u), 0u, 0u, 0u, 0u};
    std::copy(texture.begin(), texture.end(), Block.begin() + TextureOffset / 4u);
    Texels.fill(0xdeadbeefu);
    for (std::uint32_t region = 0; region < Regions; ++region) {
        for (std::uint32_t index = 0; index < RegionDwords; ++index) Output[region * RegionDwords + index] = Initial(region, index);
    }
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

std::vector<std::uint32_t> Code(std::uint32_t wave, Program program) {
    if (program == Program::Once) return OnceCaller(wave);
    auto code = Caller(wave, program);
    if (program == Program::Plain || program == Program::ChangedVector || program == Program::ChangedLane) return code;
    constexpr std::uint32_t Offset = 0xfa000000u | RegionDwords * 4u;
    std::vector<std::uint32_t> before{0xf4200c82u, Offset, 0xbf8cc07fu};
    if (program == Program::ChangedEnd) before.insert(before.end(), {0xbf0aff32u, Initial(1u, 0u) + SliceGroups * 2u, 0xbf850001u, 0xbf810000u, 0xbf068080u, 0xbf850001u, 0xbf810000u});
    before.insert(before.end(), {program == Program::SameLoad ? 0xbeb30380u : 0xbeb30381u, 0xf5080cc2u, Offset, 0xbf8cc07fu});
    code.insert(code.begin() + 1, before.begin(), before.end());
    return code;
}

void Run(AgcDriver::VulkanDevice& device, std::uint32_t wave, bool indirect, Program kind) {
    const bool once = kind == Program::Once;
    const auto threads = wave * 2u;
    const auto name = "wave" + std::to_string(wave) + (indirect ? " indirect" : " direct") + (once ? " once" : "");
    Prepare(threads);
    const auto code = Code(wave, kind);
    const auto program = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(code);
    const auto calls = ShaderRecompiler::FindTableCalls(program, ShaderRecompiler::SwappcInfo{false, 0u, UserData, wave});
    Require(calls.size() == 1u, name + ": the caller holds " + std::to_string(calls.size()) + " table calls");
    std::string refusal;
    const auto continuation = ShaderRecompiler::ContinueTableCall(program, calls[0], Callees(), Vectors, refusal, wave);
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
    if (once) {
        CheckOnce(wave, name);
        return;
    }
    for (std::uint32_t index = 0; index < threads * Groups; ++index) {
        const auto expected = Expected(index, wave) + (kind == Program::ChangedVector ? Initial(1u, index) : 0u);
        if (Output[index] == expected) continue;
        char text[192];
        std::snprintf(text, sizeof(text), "%s: invocation %u holds 0x%08x, expected 0x%08x", name.c_str(), index, Output[index], expected);
        throw std::runtime_error(text);
    }
}

class StderrCapture {
public:
    StderrCapture() {
        std::fflush(stderr);
        file = TemporaryFile::Open();
        Require(file != nullptr, "cannot open a temporary file for stderr");
#ifdef _WIN32
        saved = _dup(_fileno(stderr));
        _dup2(_fileno(file), _fileno(stderr));
#else
        saved = dup(fileno(stderr));
        dup2(fileno(file), fileno(stderr));
#endif
    }
    std::string Finish() {
        std::fflush(stderr);
#ifdef _WIN32
        _dup2(saved, _fileno(stderr));
        _close(saved);
#else
        dup2(saved, fileno(stderr));
        close(saved);
#endif
        std::rewind(file);
        std::string text;
        char buffer[4096];
        for (std::size_t read = 0; (read = std::fread(buffer, 1, sizeof(buffer), file)) != 0;) text.append(buffer, read);
        std::fclose(file);
        std::fwrite(text.data(), 1, text.size(), stderr);
        return text;
    }

private:
    std::FILE* file = nullptr;
    int saved = -1;
};

void RequireFault(AgcDriver::VulkanDevice& device, std::uint32_t wave, Program program, std::string_view expected) {
    std::string fault;
    StderrCapture log;
    try {
        Run(device, wave, false, program);
        device.WaitIdle();
    } catch (const std::exception& error) {
        fault = error.what();
    }
    fault += log.Finish();
    Require(fault.find(expected) != std::string::npos, "wave" + std::to_string(wave) + ": expected the fault '" + std::string(expected) + "', got '" + fault + "'");
}

}

int main(int argc, char** argv) {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (const auto lanes = std::min(device->ComputeTarget(32u).subgroupSize, device->ComputeTarget(64u).subgroupSize); lanes < 32u) {
            std::printf("skipped, a continued call that skips stores or keeps LDS needs subgroup size 32 or more, device reports %u\n", lanes);
            return VulkanTestSkipped;
        }
        if (argc == 3) {
            const std::string_view kind(argv[1]);
            const std::uint32_t wave = std::string_view(argv[2]) == "32" ? 32u : 64u;
            if (kind == "--changed-load") RequireFault(*device, wave, Program::ChangedLoad, "loaded other scalars before the loop");
            else if (kind == "--changed-end") RequireFault(*device, wave, Program::ChangedEnd, "left the program at program counter 0x1c before the loop");
            else if (kind == "--changed-lane") RequireFault(*device, wave, Program::ChangedLane, "resumed a lane whose s50 holds");
            else if (kind == "--changed-vector") {
                for (const bool indirect : {false, true}) Run(*device, wave, indirect, Program::ChangedVector);
            } else throw std::runtime_error("usage: [--changed-load | --changed-end | --changed-lane | --changed-vector] [32 | 64]");
            std::puts("split table call changed memory test passed");
            return 0;
        }
        for (const std::uint32_t wave : {32u, 64u}) {
            for (const bool indirect : {false, true}) {
                for (const auto program : {Program::Plain, Program::Once, Program::SameLoad}) Run(*device, wave, indirect, program);
            }
        }
        std::puts("split table call memory test passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "split table call memory: " << error.what() << '\n';
        return 1;
    }
}
