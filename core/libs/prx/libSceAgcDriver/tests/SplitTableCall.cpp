#include "BdaAbi.hpp"
#include "ControlFlow/GraphBuilder.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "Recompiler.hpp"
#include "SpirvBackend/SpirvAnalysis.hpp"
#include "SplitStateAbi.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <exception>
#include <span>
#include <spirv/unified1/spirv.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#if ANYPS5_ENABLE_SPIRV_TOOLS
#include <spirv-tools/libspirv.hpp>
#endif

namespace {

using namespace ShaderRecompiler;

void Check(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::vector<std::uint32_t> WaterfallCaller() {
    std::vector<std::uint32_t> code{0xbeaa047eu, 0x7e600281u, 0x7e280500u, 0xbea8047eu, 0x7da40014u, 0x7e600280u};
    code.insert(code.end(), {0x8f148414u, 0xf4080406u, 0xfa000270u, 0xbf8cc07fu, 0xf4280208u, 0x28000000u, 0xbf8cc07fu, 0xbe8e0308u, 0xbe8f0309u, 0xbe8e210eu});
    code.insert(code.end(), {0xbefe0428u, 0x7daa6080u});
    const auto offset = 2 - static_cast<std::int32_t>(code.size() + 1u);
    code.push_back(0xbf890000u | (static_cast<std::uint32_t>(offset) & 0xffffu));
    code.insert(code.end(), {0xbefe042au, 0xbf810000u});
    return code;
}

void CheckSplitModule(const RecompileResult& result, std::string_view name) {
    const auto& words = result.spirv.Words();
    Check(words.size() >= 5 && words[0] == spv::MagicNumber, std::string(name) + ": missing SPIR-V module");
    Check(result.splitStateLanes == 64u, std::string(name) + ": does not report its split state buffer");
    bool splitSet = false;
    for (std::size_t offset = 5; offset < words.size();) {
        const auto count = words[offset] >> spv::WordCountShift;
        const auto opcode = words[offset] & spv::OpCodeMask;
        Check(count != 0 && count <= words.size() - offset, std::string(name) + ": malformed SPIR-V instruction");
        if (opcode == spv::OpDecorate && count == 4 && words[offset + 2] == spv::DecorationDescriptorSet && words[offset + 3] == SplitStateDescriptorSet) splitSet = true;
        offset += count;
    }
    Check(splitSet, std::string(name) + ": has no split state descriptor set");
#if ANYPS5_ENABLE_SPIRV_TOOLS
    std::string diagnostics;
    spvtools::SpirvTools validator(SPV_ENV_VULKAN_1_1);
    validator.SetMessageConsumer([&](spv_message_level_t, const char*, const spv_position_t&, const char* message) {
        if (message != nullptr) diagnostics += std::string(message) + '\n';
    });
    Check(validator.Validate(words.data(), words.size()), std::string(name) + ": emitted invalid SPIR-V:\n" + diagnostics);
#endif
}

SpirvTarget SplitTarget() {
    static constexpr std::array<std::uint32_t, 4> capabilities{spv::CapabilityInt64, spv::CapabilityPhysicalStorageBufferAddresses, spv::CapabilityStorageBuffer8BitAccess, spv::CapabilityGroupNonUniformBallot};
    static constexpr std::array<std::string_view, 3> extensions{"SPV_KHR_8bit_storage", "SPV_KHR_float_controls", "SPV_KHR_physical_storage_buffer"};
    return {0x00401000u, 0x00010300u, 32, BdaAbi::Version, capabilities, extensions, false, {1024, 1024, 64}, 1024, 32768, {}, {}};
}

RecompileResult RecompileSplit(const SplitTableCallProgram& part, std::span<const std::uint32_t> userData, std::uint64_t address) {
    const std::span<const std::uint32_t> words(part.code);
    RecompileRequest request{};
    request.shader = {ShaderStage::Compute, address, words, 0, {}};
    request.target = SplitTarget();
    request.layout = {0, 0, 0, 128};
    request.context.waveSize = 32;
    request.context.userData = userData;
    request.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 0u, {true, false, false}, false, 1u};
    request.context.splitState = part.plan;
    request.context.linkedTableLiterals = part.tableLiterals;
    request.useCache = false;
    return Recompile(request);
}

void CheckBufferLdsLoadAfterCallReadsM0() {
    const std::vector<TableCallee> callees{{0x1000u, {0xbefc0380u, 0xbe80200eu}}};
    auto caller = WaterfallCaller();
    const std::array<std::uint32_t, 2> load{0xe0310000u, 0x80010000u};
    caller.insert(caller.end() - 1, load.begin(), load.end());
    const auto program = RdnaInstructionDecoder{}.Decode(caller);
    const auto calls = FindTableCalls(program, SwappcInfo{false, 0u, 16u});
    Check(calls.size() == 1u, "buffer_load_dword lds: the waterfall caller holds no table call");
    std::string refusal;
    const auto split = SplitTableCall(program, calls[0], callees, 32u, refusal);
    Check(!split.has_value(), "buffer_load_dword off, s[4:7], 0 lds after the table call reads the m0 a callee writes, but the caller split");
    Check(refusal.find("a callee writes m0") != std::string::npos, "buffer_load_dword lds: refused for another reason: " + refusal);
}

void CheckTableLiterals(const std::vector<std::uint32_t>& literals, std::uint32_t entryOffset, const std::string& name) {
    Check(literals.size() >= TableLiteralWords * 4u && literals.size() % TableLiteralWords == 0u, name + ": runtime table literal metadata was dropped");
    std::size_t low = 0;
    std::size_t high = 0;
    for (std::size_t index = 0; index < literals.size(); index += TableLiteralWords) {
        const auto offset = literals[index + 7u];
        if (offset == entryOffset) ++low;
        else if (offset == entryOffset + 4u) ++high;
        else Check(false, name + ": runtime table entry offsets were not preserved");
    }
    Check(low == high && low >= 2u, name + ": runtime table entry offsets were not preserved");
}

void CheckSplitPrograms() {
    const auto caller = WaterfallCaller();
    const auto program = RdnaInstructionDecoder{}.Decode(caller);
    const SwappcInfo swappc{false, 0u, 16u};
    const auto calls = FindTableCalls(program, swappc);
    Check(calls.size() == 1u, "the waterfall caller holds no table call");
    auto table = calls[0];
    table.userDataRegister = 0u;
    table.descriptorOffset = 0u;
    table.constantPointer.reset();
    table.descriptorInUserData = false;
    table.nestedDescriptorOffset.reset();
    const std::vector<TableCallee> callees{
        {0x1000u, {0xbf068000u, 0x4a020285u, 0xbe80200eu}, std::nullopt, 0x20u},
        {0x2000u, {0x4a0202c0u, 0xbf068001u, 0xbe80200eu}, std::nullopt, 0x24u},
    };
    std::string refusal;
    const auto split = SplitTableCall(program, table, callees, 32u, refusal);
    Check(split.has_value(), "the waterfall caller cannot split: " + refusal);
    const auto programs = BuildSplitTableCallPrograms(program, table, callees, *split, 4u);
    const std::array<std::uint32_t, 16> userData{};
    CheckSplitModule(RecompileSplit(programs.entry, userData, 0x710000u), "entry");
    for (std::size_t callee = 0; callee < programs.callees.size(); ++callee) {
        CheckTableLiterals(programs.callees[callee]->tableLiterals, *callees[callee].entryOffset, "callee " + std::to_string(callee));
        CheckSplitModule(RecompileSplit(*programs.callees[callee], userData, 0x720000u + callee * 0x1000u), "callee " + std::to_string(callee));
    }
    CheckSplitModule(RecompileSplit(programs.resume, userData, 0x730000u), "resume");

    TableCallContinuation continuation{};
    continuation.headerProgramCounter = program.instructions[2].programCounter;
    continuation.replayProgramCounter = program.instructions[2].programCounter;
    continuation.callProgramCounter = table.programCounter;
    const auto continued = BuildTableCallContinuation(program, table, callees, continuation);
    for (std::size_t callee = 0; callee < continued.callees.size(); ++callee) {
        CheckTableLiterals(continued.callees[callee]->tableLiterals, *callees[callee].entryOffset, "continued callee " + std::to_string(callee));
        CheckSplitModule(RecompileSplit(*continued.callees[callee], userData, 0x740000u + callee * 0x1000u),
            "continued callee " + std::to_string(callee));
    }
}

std::vector<std::uint32_t> ContinuedCaller() {
    std::vector<std::uint32_t> code{0x8f15850eu, 0x4a060015u, 0x34040682u, 0xe0301000u, 0x80000102u, 0xbf8c3f70u, 0xbeaa047eu, 0xbe960380u, 0x36080087u, 0x4a080881u};
    const auto loop = static_cast<std::int32_t>(code.size());
    code.insert(code.end(), {0x8f148416u, 0xf4080406u, 0xfa000270u, 0xbf8cc07fu, 0xf4280208u, 0x28000000u, 0xbf8cc07fu, 0xbe8e0308u, 0xbe8f0309u, 0xbe8e210eu, 0x80168116u, 0x7da20816u});
    code.push_back(0xbf890000u | (static_cast<std::uint32_t>(loop - static_cast<std::int32_t>(code.size() + 1u)) & 0xffffu));
    code.insert(code.end(), {0xbefe042au, 0xe0701000u, 0x80010102u, 0xbf810000u});
    return code;
}

void CheckMovedCalleesKeepTheModule() {
    const auto caller = WaterfallCaller();
    const auto program = RdnaInstructionDecoder{}.Decode(caller);
    const auto calls = FindTableCalls(program, SwappcInfo{false, 0u, 16u});
    Check(calls.size() == 1u, "the waterfall caller holds no table call");
    auto table = calls[0];
    table.userDataRegister = 0u;
    table.descriptorOffset = 0u;
    table.constantPointer.reset();
    table.descriptorInUserData = false;
    table.nestedDescriptorOffset.reset();
    const std::vector<TableCallee> boot{
        {0x1000u, {0xbf068000u, 0x4a020285u, 0xbe80200eu}, std::nullopt, 0x20u},
        {0x2000u, {0x4a0202c0u, 0xbf068001u, 0xbe80200eu}, std::nullopt, 0x24u},
    };
    const std::vector<TableCallee> moved{
        {0x7f001000u, boot[0].code, std::nullopt, 0x20u},
        {0x7f002000u, boot[1].code, std::nullopt, 0x24u},
    };
    std::string refusal;
    const auto bootSplit = SplitTableCall(program, table, boot, 32u, refusal);
    const auto movedSplit = SplitTableCall(program, table, moved, 32u, refusal);
    Check(bootSplit.has_value() && movedSplit.has_value(), "the waterfall caller cannot split: " + refusal);
    const auto bootPrograms = BuildSplitTableCallPrograms(program, table, boot, *bootSplit, 4u);
    const auto movedPrograms = BuildSplitTableCallPrograms(program, table, moved, *movedSplit, 4u);
    Check(bootPrograms.callees.size() == movedPrograms.callees.size(), "moved callees changed the number of parts");
    const std::array<std::uint32_t, 16> userData{};
    for (std::size_t callee = 0; callee < bootPrograms.callees.size(); ++callee) {
        const auto name = "callee " + std::to_string(callee);
        Check(bootPrograms.callees[callee]->code == movedPrograms.callees[callee]->code, name + ": the code of a split part depends on the callee address");
        Check(bootPrograms.callees[callee]->tableLiterals == movedPrograms.callees[callee]->tableLiterals, name + ": the table literals depend on the callee address");
        const auto bootModule = RecompileSplit(*bootPrograms.callees[callee], userData, 0x760000u + callee * 0x1000u);
        const auto movedModule = RecompileSplit(*movedPrograms.callees[callee], userData, 0x760000u + callee * 0x1000u);
        Check(std::ranges::equal(bootModule.spirv.Words(), movedModule.spirv.Words()), name + ": moved callees give another SPIR-V module");
        const auto flatWords = [](const auto& module) {
            std::vector<std::uint32_t> words;
            for (const auto& binding : module.bindings) {
                if (binding.role == DescriptorRole::FlattenedSrt) words.insert(words.end(), binding.guestDescriptor.begin(), binding.guestDescriptor.end());
            }
            return words;
        };
        Check(flatWords(bootModule).size() >= 12u, name + ": the compares against the table entries are not read from the flat words the CPU supplies");
    }
}

void CheckSamePart(const SplitTableCallProgram& lazy, const SplitTableCallProgram& eager, const std::string& name) {
    Check(lazy.code == eager.code, name + ": the lazily built code differs from the eager build");
    Check(lazy.plan == eager.plan, name + ": the lazily built state plan differs from the eager build");
}

void CheckLazyContinuationMatches() {
    std::vector<TableCallee> callees{{0x10000u, {0xbf068000u, 0x4a020285u, 0xbe80200eu}}, {0x20000u, {0x4a0202c0u, 0xbe80200eu}}, {0x30000u, {0x34020281u, 0xbe80200eu}}, {0x40000u, {0xbe8c0380u, 0xbe80200eu}}};
    for (std::uint64_t target = 0x50000u; target < 0x50000u + 64u * 0x10u; target += 0x10u) callees.push_back({target, {0xbe80200eu}});
    const auto caller = ContinuedCaller();
    const auto program = RdnaInstructionDecoder{}.Decode(caller);
    const auto calls = FindTableCalls(program, SwappcInfo{false, 0u, 14u, 32u});
    Check(calls.size() == 1u, "the continued caller holds no table call");
    std::string refusal;
    const auto continuation = ContinueTableCall(program, calls[0], callees, 56u, refusal);
    Check(continuation.has_value(), "the continued caller cannot continue: " + refusal);
    const auto eager = BuildTableCallContinuation(program, calls[0], callees, *continuation);
    Check(eager.callees.size() == callees.size(), "the eager build holds " + std::to_string(eager.callees.size()) + " callee parts for " + std::to_string(callees.size()) + " callees");
    TableCallContinuationFrame frame;
    {
        auto ownCaller = ContinuedCaller();
        const auto ownProgram = RdnaInstructionDecoder{}.Decode(ownCaller);
        const auto ownCalls = FindTableCalls(ownProgram, SwappcInfo{false, 0u, 14u, 32u});
        Check(ownCalls.size() == 1u, "the continued caller copy holds no table call");
        std::string ownRefusal;
        const auto ownContinuation = ContinueTableCall(ownProgram, ownCalls[0], callees, 56u, ownRefusal);
        Check(ownContinuation.has_value(), "the continued caller copy cannot continue: " + ownRefusal);
        frame = PrepareTableCallContinuation(ownProgram, ownCalls[0], *ownContinuation);
        std::ranges::fill(ownCaller, 0u);
    }
    TableCallContinuationFrame moved(std::move(frame));
    TableCallContinuationFrame assigned;
    assigned = std::move(moved);
    Check(assigned.slots == eager.stateVectors, "the continuation frame holds " + std::to_string(assigned.slots) + " state slots, the eager build " + std::to_string(eager.stateVectors));
    CheckSamePart(assigned.entry, eager.entry, "entry");
    CheckSamePart(assigned.resume, eager.resume, "resume");
    const std::array<std::uint32_t, 16> userData{};
    for (std::size_t index = 0; index < callees.size(); ++index) {
        const auto name = "callee " + std::to_string(index);
        const auto lazy = BuildTableCallContinuationCallee(assigned, callees[index]);
        CheckSamePart(lazy, *eager.callees[index], name);
        if (index < 5u) CheckSplitModule(RecompileSplit(lazy, userData, 0x720000u + index * 0x1000u), name);
    }
    CheckSplitModule(RecompileSplit(assigned.entry, userData, 0x710000u), "continued entry");
    CheckSplitModule(RecompileSplit(assigned.resume, userData, 0x730000u), "continued resume");
}

struct Interpolation {
    std::string_view name;
    std::vector<std::uint32_t> code;
};

void CheckInterpolationAfterCallReadsM0() {
    const std::vector<TableCallee> callees{{0x1000u, {0xbefc0380u, 0xbe80200eu}}};
    const std::vector<Interpolation> interpolations{
        {"v_interp_mov_f32 v1, p20, attr0.x", {0xc8060001u}},
        {"v_interp_mov_f32_e64 v1, p20, attr0.x", {0xd6020001u, 0x02000200u}},
        {"v_interp_p1ll_f16 v1, v0, attr0.x", {0xd7420001u, 0x00020000u}},
    };
    for (const auto& interpolation : interpolations) {
        auto caller = WaterfallCaller();
        caller.insert(caller.end() - 1, interpolation.code.begin(), interpolation.code.end());
        const auto program = RdnaInstructionDecoder{}.Decode(caller);
        const auto calls = FindTableCalls(program, SwappcInfo{false, 0u, 16u});
        Check(calls.size() == 1u, std::string(interpolation.name) + ": the waterfall caller holds no table call");
        std::string refusal;
        const auto split = SplitTableCall(program, calls[0], callees, 32u, refusal);
        Check(!split.has_value(), std::string(interpolation.name) + " after the table call reads the m0 a callee writes, but the caller split");
        Check(refusal.find("a callee writes m0") != std::string::npos, std::string(interpolation.name) + ": refused for another reason: " + refusal);
    }
}

void CheckMergedTableCalls() {
    auto caller = WaterfallCaller();
    caller.pop_back();
    const auto loop = caller;
    caller.insert(caller.end(), loop.begin(), loop.end());
    caller.push_back(0xbf810000u);
    const auto program = RdnaInstructionDecoder{}.Decode(caller);
    const auto calls = FindTableCalls(program, SwappcInfo{false, 0u, 16u});
    Check(calls.size() == 2u, "the two-loop caller holds " + std::to_string(calls.size()) + " table calls, not 2");
    const std::vector<TableCallee> callees{{0x1000u, {0xbf068000u, 0x4a020285u, 0xbe80200eu}}, {0x2000u, {0x4a0202c0u, 0xbf068001u, 0xbe80200eu}}};
    std::string refusal;
    Check(!MergeTableCalls(program, std::span(calls).first(1), callees, false, refusal).has_value(), "one table call merged");
    auto other = calls;
    other[1].entryStride += 8u;
    Check(!MergeTableCalls(program, other, callees, false, refusal).has_value() && refusal.find("different tables") != std::string::npos, "table calls on different tables merged: " + refusal);
    Check(!TableCallSitesMergeable(program, other, refusal) && refusal.find("different tables") != std::string::npos, "table calls on different tables pass the site check, which runs before any table is read: " + refusal);
    Check(TableCallSitesMergeable(program, calls, refusal), "the two table calls fail the site check: " + refusal);
    for (const bool written : {false, true}) {
        auto sccCaller = loop;
        if (written) sccCaller.push_back(0xbf060000u);
        sccCaller.push_back(0xbf850000u);
        sccCaller.insert(sccCaller.end(), loop.begin(), loop.end());
        sccCaller.push_back(0xbf810000u);
        const auto sccProgram = RdnaInstructionDecoder{}.Decode(sccCaller);
        const auto sccCalls = FindTableCalls(sccProgram, SwappcInfo{false, 0u, 16u});
        Check(sccCalls.size() == 2u, "the two-loop caller with an SCC branch holds " + std::to_string(sccCalls.size()) + " table calls, not 2");
        const auto sccMerged = MergeTableCalls(sccProgram, sccCalls, callees, false, refusal);
        if (written) Check(sccMerged.has_value(), "table calls whose SCC is written before the s_cbranch_scc1 do not merge: " + refusal);
        else Check(!sccMerged.has_value() && refusal.find("SCC is read after the table call") != std::string::npos, "table calls followed by an SCC read merged: " + refusal);
    }
    const std::vector<TableCallee> sccCallees{{0x1000u, {0x85000201u, 0x4a020285u, 0xbe80200eu}}, callees[1]};
    auto openLoop = loop;
    std::replace(openLoop.begin(), openLoop.end(), 0x8f148414u, 0xbf800000u);
    std::replace(openLoop.begin(), openLoop.end(), 0x28000000u, 0xfa000000u);
    auto open = openLoop;
    open.insert(open.end(), openLoop.begin(), openLoop.end());
    open.push_back(0xbf810000u);
    const auto openProgram = RdnaInstructionDecoder{}.Decode(open);
    const auto openCalls = FindTableCalls(openProgram, SwappcInfo{false, 0u, 16u});
    Check(openCalls.size() == 2u, "the caller whose loops read a fixed table entry holds " + std::to_string(openCalls.size()) + " table calls, not 2");
    Check(MergeTableCalls(program, calls, sccCallees, false, refusal).has_value(), "a callee reading SCC on entry blocks the merge although each loop writes SCC before its call: " + refusal);
    Check(!MergeTableCalls(openProgram, openCalls, sccCallees, false, refusal).has_value() && refusal.find("a callee reads SCC on entry") != std::string::npos, "a callee reading SCC on entry merged although SCC reaches a call unwritten: " + refusal);
    Check(MergeTableCalls(openProgram, openCalls, callees, false, refusal).has_value(), "callees that write SCC before reading it do not merge: " + refusal);
    auto far = loop;
    far.insert(far.end(), 0x8000u, 0xbf800000u);
    far.insert(far.end(), loop.begin(), loop.end());
    far.push_back(0xbf810000u);
    const auto farProgram = RdnaInstructionDecoder{}.Decode(far);
    const auto farCalls = FindTableCalls(farProgram, SwappcInfo{false, 0u, 16u});
    Check(farCalls.size() == 2u, "the padded two-loop caller holds " + std::to_string(farCalls.size()) + " table calls, not 2");
    for (const bool wholeFar : {false, true}) Check(!MergeTableCalls(farProgram, farCalls, callees, wholeFar, refusal).has_value() && refusal.find("lands out of the 16-bit branch range") != std::string::npos, "table calls whose stubs are out of branch range merged: " + refusal);
    const auto merged = MergeTableCalls(program, calls, callees, false, refusal);
    Check(merged.has_value(), "the two table calls do not merge: " + refusal);
    const auto end = static_cast<std::uint32_t>(caller.size());
    const auto selector = merged->selector;
    Check(selector < SplitStateAbi::ScalarRegisters, "the selector is no scalar state register");
    for (const auto& instruction : program.instructions) {
        for (std::uint32_t word = 0; word < instruction.wordCount; ++word) Check(caller[instruction.programCounter / 4u + word] == merged->code[instruction.programCounter / 4u + word] || instruction.programCounter == calls[0].programCounter || instruction.programCounter == calls[1].programCounter, "the merge changed a caller word away from the call sites");
    }
    const auto branchTo = [](std::uint32_t word, std::uint32_t from) { return from + 1u + static_cast<std::uint32_t>(static_cast<std::int16_t>(word & 0xffffu)); };
    const auto trampoline = merged->call.programCounter / 4u;
    for (std::uint32_t site = 0; site < 2u; ++site) {
        const auto at = calls[site].programCounter / 4u;
        Check((merged->code[at] & 0xffff0000u) == 0xbf820000u && branchTo(merged->code[at], at) == end + 2u * site, "call site " + std::to_string(site) + " does not branch to its stub");
        Check(merged->code[end + 2u * site] == (0xbe800380u | (selector << 16u) | (128u + site)), "stub " + std::to_string(site) + " does not set the selector");
        Check(branchTo(merged->code[end + 2u * site + 1u], end + 2u * site + 1u) == trampoline, "stub " + std::to_string(site) + " does not reach the trampoline");
    }
    Check(trampoline == end + 4u && merged->code[trampoline] == caller[calls[0].programCounter / 4u], "the trampoline does not hold the s_swappc");
    Check(merged->code[trampoline + 1u] == (0xbf068000u | selector | (128u << 8u)) && (merged->code[trampoline + 2u] & 0xffff0000u) == 0xbf850000u && branchTo(merged->code[trampoline + 2u], trampoline + 2u) == calls[0].programCounter / 4u + 1u, "selector 0 does not return after site 0");
    Check(merged->code[trampoline + 3u] == (0xbf820000u | static_cast<std::uint16_t>(calls[1].programCounter / 4u + 1u - (trampoline + 4u))), "the last site's return is wrong");
    Check(merged->code.back() == 0xbf810000u && merged->code.size() == trampoline + 5u, "the merged program does not end with s_endpgm");
    const auto whole = MergeTableCalls(program, calls, callees, true, refusal);
    Check(whole.has_value() && whole->code.size() == merged->code.size() + 1u && branchTo(whole->code[whole->code.size() - 2u], static_cast<std::uint32_t>(whole->code.size() - 2u)) == program.instructions[2].programCounter / 4u, "the whole program guard does not reach the third instruction");
    const auto wholeProgram = RdnaInstructionDecoder{}.Decode(whole->code);
    const auto continuation = ContinueTableCall(wholeProgram, whole->call, callees, 4u, refusal);
    Check(continuation.has_value(), "the merged calls do not continue across dispatches: " + refusal);
    const auto programs = BuildTableCallContinuation(wholeProgram, whole->call, callees, *continuation);
    Check(programs.continuation, "the merged calls built no continuation");
    const std::array<std::uint32_t, 16> userData{};
    CheckSplitModule(RecompileSplit(programs.entry, userData, 0x740000u), "merged entry");
    for (std::size_t callee = 0; callee < programs.callees.size(); ++callee) CheckSplitModule(RecompileSplit(*programs.callees[callee], userData, 0x750000u + callee * 0x1000u), "merged callee " + std::to_string(callee));
    CheckSplitModule(RecompileSplit(programs.resume, userData, 0x770000u), "merged resume");
}
}

int main() {
    try {
        CheckBufferLdsLoadAfterCallReadsM0();
        CheckSplitPrograms();
        CheckMovedCalleesKeepTheModule();
        CheckInterpolationAfterCallReadsM0();
        CheckLazyContinuationMatches();
        CheckMergedTableCalls();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "split table call: %s\n", error.what());
        return 1;
    }
    std::puts("split table call tests passed");
    return 0;
}
