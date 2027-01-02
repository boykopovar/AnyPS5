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

void CheckSplitPrograms() {
    const auto caller = WaterfallCaller();
    const auto program = RdnaInstructionDecoder{}.Decode(caller);
    const SwappcInfo swappc{false, 0u, 16u};
    const auto calls = FindTableCalls(program, swappc);
    Check(calls.size() == 1u, "the waterfall caller holds no table call");
    const std::vector<TableCallee> callees{{0x1000u, {0xbf068000u, 0x4a020285u, 0xbe80200eu}}, {0x2000u, {0x4a0202c0u, 0xbf068001u, 0xbe80200eu}}};
    std::string refusal;
    const auto split = SplitTableCall(program, calls[0], callees, 32u, refusal);
    Check(split.has_value(), "the waterfall caller cannot split: " + refusal);
    const auto programs = BuildSplitTableCallPrograms(program, calls[0], callees, *split, 4u);
    const std::array<std::uint32_t, 16> userData{};
    CheckSplitModule(RecompileSplit(programs.entry, userData, 0x710000u), "entry");
    for (std::size_t callee = 0; callee < programs.callees.size(); ++callee) CheckSplitModule(RecompileSplit(*programs.callees[callee], userData, 0x720000u + callee * 0x1000u), "callee " + std::to_string(callee));
    CheckSplitModule(RecompileSplit(programs.resume, userData, 0x730000u), "resume");
}

std::vector<std::uint32_t> ContinuedCaller() {
    std::vector<std::uint32_t> code{0x8f15850eu, 0x4a060015u, 0x34040682u, 0xe0301000u, 0x80000102u, 0xbf8c3f70u, 0xbeaa047eu, 0xbe960380u, 0x36080087u, 0x4a080881u};
    const auto loop = static_cast<std::int32_t>(code.size());
    code.insert(code.end(), {0x8f148416u, 0xf4080406u, 0xfa000270u, 0xbf8cc07fu, 0xf4280208u, 0x28000000u, 0xbf8cc07fu, 0xbe8e0308u, 0xbe8f0309u, 0xbe8e210eu, 0x80168116u, 0x7da20816u});
    code.push_back(0xbf890000u | (static_cast<std::uint32_t>(loop - static_cast<std::int32_t>(code.size() + 1u)) & 0xffffu));
    code.insert(code.end(), {0xbefe042au, 0xe0701000u, 0x80010102u, 0xbf810000u});
    return code;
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
    const auto sameMerge = [](const std::optional<MergedTableCalls>& left, const std::optional<MergedTableCalls>& right) { return left && right && left->code == right->code; };
    Check(sameMerge(MergeTableCalls(openProgram, openCalls, callees, false, refusal), MergeTableCalls(openProgram, openCalls, callees, false, refusal)), "merging the same table calls again gives another program");
    const auto both = MergeTableCalls(program, calls, callees, false, refusal);
    Check(MergeTableCalls(program, calls, std::span(callees).first(1), false, refusal).has_value(), "the first callee alone does not merge: " + refusal);
    Check(sameMerge(both, MergeTableCalls(program, calls, callees, false, refusal)), "callees that leave the table and come back give another program");
    for (int again = 0; again < 2; ++again) Check(!MergeTableCalls(openProgram, openCalls, sccCallees, false, refusal).has_value() && refusal.find("a callee reads SCC on entry") != std::string::npos, "a callee read again at the same address kept the registers of its former code: " + refusal);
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

void CheckKeptMemory() {
    const std::vector<TableCallee> callees{{0x10000u, {0x4a020285u, 0xbe80200eu}}, {0x20000u, {0x4a0202c0u, 0xbe80200eu}}};
    const auto caller = [](std::vector<std::uint32_t> before, std::vector<std::uint32_t> inside) {
        std::vector<std::uint32_t> code{0xbe960380u, 0xbe97030eu};
        code.insert(code.end(), before.begin(), before.end());
        const auto loop = static_cast<std::int32_t>(code.size());
        code.insert(code.end(), {0x8f148416u, 0xf4080406u, 0xfa000270u, 0xbf8cc07fu, 0xf4280208u, 0x28000000u, 0xbf8cc07fu, 0xbe8e0308u, 0xbe8f0309u, 0xbe8e210eu});
        code.insert(code.end(), inside.begin(), inside.end());
        code.insert(code.end(), {0x80168116u, 0x7da20816u});
        code.push_back(0xbf890000u | (static_cast<std::uint32_t>(loop - static_cast<std::int32_t>(code.size() + 1u)) & 0xffffu));
        code.insert(code.end(), {0xbeac0381u, 0xbf810000u});
        return code;
    };
    const auto continues = [&](const std::vector<std::uint32_t>& code, std::string& refusal) -> std::optional<TableCallContinuation> {
        const auto program = RdnaInstructionDecoder{}.Decode(code);
        const auto calls = FindTableCalls(program, SwappcInfo{false, 0u, 14u, 64u});
        Check(calls.size() == 1u, "the kept memory caller does not hold one table call");
        return ContinueTableCall(program, calls[0], callees, 4u, refusal);
    };
    const auto runsOnce = [&](const std::vector<std::uint32_t>& code, const TableCallContinuation& continuation, std::uint32_t word) {
        const auto program = RdnaInstructionDecoder{}.Decode(code);
        const auto programs = BuildTableCallContinuation(program, FindTableCalls(program, SwappcInfo{false, 0u, 14u, 64u})[0], callees, continuation);
        const auto holds = [&](const SplitTableCallProgram& part) { return std::ranges::find(part.code, word) != part.code.end(); };
        return holds(programs.entry) && !holds(programs.resume) && std::ranges::none_of(programs.callees, [&](const auto& callee) { return holds(*callee); });
    };
    const auto saves = [](const TableCallContinuation& continuation, std::uint32_t reg) { return std::ranges::find(continuation.registers, reg) != continuation.registers.end(); };
    const auto guards = [](const TableCallContinuation& continuation, std::uint32_t reg) { return std::ranges::find(continuation.guarded, reg) != continuation.guarded.end(); };
    constexpr auto scalar = SplitStateAbi::ScalarBase;
    const std::vector<std::uint32_t> ldsWrite{0xd8340000u, 0x0000010bu};
    const std::vector<std::uint32_t> scratchStore{0xdc704004u, 0x007d010cu};
    const std::vector<std::uint32_t> bufferStore{0xe0701000u, 0x80010102u};
    const std::vector<std::uint32_t> bufferLoadToLds{0xe0310000u, 0x80010000u};
    const auto stored = [&](std::vector<std::uint32_t> after) {
        after.insert(after.begin(), bufferStore.begin(), bufferStore.end());
        return caller(after, {});
    };
    std::string refusal;
    const auto plain = continues(caller({}, {}), refusal);
    Check(plain.has_value() && !plain->keepsMemory && plain->skipped.empty() && plain->guarded.empty(), "a caller without LDS, scratch or stores keeps memory, skips instructions or does not continue: " + refusal);
    for (const auto& access : {ldsWrite, scratchStore, bufferLoadToLds}) {
        const auto inside = continues(caller({}, access), refusal);
        Check(inside.has_value() && inside->keepsMemory && inside->skipped.empty(), "a caller that accesses LDS or scratch in its loop does not keep it: " + refusal);
        const auto before = continues(caller(access, {}), refusal);
        Check(before.has_value() && before->keepsMemory && runsOnce(caller(access, {}), *before, access[0]), "an LDS or scratch access before the loop runs in more than the first round: " + refusal);
    }
    const auto store = continues(stored({}), refusal);
    Check(store.has_value() && !store->keepsMemory && store->skipped == std::vector<std::uint32_t>{8u} && runsOnce(stored({}), *store, bufferStore[0]), "a store before the loop runs in more than the first round: " + refusal);
    Check(!saves(*store, scalar + 44u), "a scalar written only after the loop is restored");
    struct ScalarAccess {
        std::string_view name;
        std::vector<std::uint32_t> code;
        std::uint32_t returned;
    };
    const std::vector<ScalarAccess> scalarAccesses{
        {"s_store_dword s40, s[12:13]", {0xf4400a06u, 0xfa000000u}, 0u},
        {"s_buffer_store_dword s40, s[4:7]", {0xf4600a02u, 0xfa000000u}, 0u},
        {"s_buffer_store_dwordx2 s[40:41], s[4:7]", {0xf4640a02u, 0xfa000000u}, 0u},
        {"s_atomic_add s40, s[12:13]", {0xf6080a06u, 0xfa000000u}, 0u},
        {"s_atomic_add s40, s[12:13] glc", {0xf6090a06u, 0xfa000000u}, 1u},
        {"s_buffer_atomic_add s40, s[4:7]", {0xf5080a02u, 0xfa000000u}, 0u},
        {"s_buffer_atomic_add s40, s[4:7] glc", {0xf5090a02u, 0xfa000000u}, 1u},
    };
    for (const auto& access : scalarAccesses) {
        const auto code = caller(access.code, {});
        const auto once = continues(code, refusal);
        Check(once.has_value() && runsOnce(code, *once, access.code[0]), std::string(access.name) + " before the loop runs in more than the first round: " + refusal);
        Check(saves(*once, scalar + 40u) == (access.returned != 0u), std::string(access.name) + " before the loop: its result is not restored exactly when it returns one");
    }
    struct VectorWrite {
        std::string_view name;
        std::vector<std::uint32_t> code;
        std::uint32_t reg;
    };
    const std::vector<VectorWrite> vectorWrites{
        {"v_swap_b32 v3, v0", {0x7e06cb00u}, 0u},
        {"v_swaprel_b32 v3, v0", {0x7e06d100u}, 0u},
        {"v_mqsad_u32_u8 v[0:3], v[4:5], v6, v[8:11]", {0xd5750000u, 0x04220d04u}, 3u},
    };
    for (const auto& write : vectorWrites) {
        auto before = ldsWrite;
        before.insert(before.end(), write.code.begin(), write.code.end());
        const auto restored = continues(caller(before, {}), refusal);
        Check(restored.has_value() && saves(*restored, write.reg), std::string(write.name) + " before the loop: v" + std::to_string(write.reg) + " is not restored: " + refusal);
    }
    const auto execZero = continues(stored({0xbea803fcu}), refusal);
    Check(execZero.has_value() && saves(*execZero, scalar + 40u), "a scalar read from src_execz is not restored: " + refusal);
    const auto waits = continues(caller({0xe0c45000u, 0x80010102u, 0x7d8a0501u, 0xbf87fffcu, 0xbeaa0381u}, {}), refusal);
    Check(!waits.has_value() && refusal.find("can depend on the result") != std::string::npos, "a loop that waits for a skipped atomic continues: " + refusal);
    const auto nested = continues(caller({0x7d8a0501u, 0xbf87fffeu, 0xd8d80000u, 0x0300000bu, 0xbf85fffbu, 0xbeaa0381u}, {}), refusal);
    Check(!nested.has_value() && refusal.find("can depend on the result") != std::string::npos, "an inner loop before an LDS read of its outer loop continues: " + refusal);
    Check(continues(stored({0x7d8a0501u, 0xbf87fffeu, 0xbeaa0381u}), refusal).has_value(), "a loop after a store that returns nothing does not continue: " + refusal);
    const std::vector<std::uint32_t> vectorLoad{0xe0301000u, 0x80010102u};
    const std::vector<std::uint32_t> waitsForLoad{0x7d8a0501u, 0xbf87fffeu, 0xbeaa0381u};
    const auto joined = [](std::initializer_list<std::vector<std::uint32_t>> pieces) {
        std::vector<std::uint32_t> code;
        for (const auto& piece : pieces) code.insert(code.end(), piece.begin(), piece.end());
        return code;
    };
    const auto reread = continues(caller(joined({vectorLoad, bufferStore, waitsForLoad}), {}), refusal);
    Check(!reread.has_value() && refusal.find("read again after a store or atomic") != std::string::npos, "a loop that waits for a load which a skipped store can change continues: " + refusal);
    const auto loadedLast = continues(caller(joined({bufferStore, vectorLoad, waitsForLoad}), {}), refusal);
    Check(loadedLast.has_value(), "a loop that waits for a load after the last store does not continue: " + refusal);
    const std::vector<std::uint32_t> scalarLoad{0xf4200c82u, 0xfa000000u};
    const auto witnesses = [&](const std::optional<TableCallContinuation>& continuation, std::uint32_t programCounter) {
        return continuation.has_value() && continuation->witnessed == std::vector<std::uint32_t>{programCounter} && guards(*continuation, scalar + continuation->witnessRegister) && !saves(*continuation, scalar + 50u);
    };
    const auto changed = continues(caller(joined({scalarLoad, bufferStore}), {}), refusal);
    Check(witnesses(changed, 8u), "a scalar load that a store before the loop can change is not checked in later rounds: " + refusal);
    const auto changedInside = continues(caller(scalarLoad, bufferStore), refusal);
    Check(witnesses(changedInside, 8u), "a scalar load that a store in the loop can change is not checked in later rounds: " + refusal);
    const auto unchanged = continues(caller(scalarLoad, {}), refusal);
    Check(unchanged.has_value() && unchanged->witnessed.empty() && unchanged->witnessRegister == SplitStateAbi::NoWitness && unchanged->guarded.empty(), "a scalar load that nothing can change is checked in later rounds: " + refusal);
    const std::vector<std::uint32_t> loadLate{0xe0301000u, 0x80010002u};
    const std::vector<std::uint32_t> loadOther{0xe0301000u, 0x80010302u};
    const std::vector<std::uint32_t> storeLate{bufferStore[0], bufferStore[1], 0x7e0e0300u};
    const auto reloaded = continues(caller(loadLate, storeLate), refusal);
    Check(reloaded.has_value() && saves(*reloaded, 0u), "a vector load that a store in the loop can change is not restored: " + refusal);
    const auto reloadedKept = continues(caller(loadLate, joined({storeLate, ldsWrite})), refusal);
    Check(reloadedKept.has_value() && reloadedKept->keepsMemory && saves(*reloadedKept, 0u), "a vector load that a store in a loop with LDS can change is not restored: " + refusal);
    const auto unused = continues(caller(loadLate, bufferStore), refusal);
    Check(unused.has_value() && !saves(*unused, 0u), "a vector load that nothing uses after the code before the loop is restored: " + refusal);
    const auto steady = continues(caller(loadLate, {0x7e0e0300u}), refusal);
    Check(steady.has_value() && !saves(*steady, 0u), "a vector load that nothing can change is restored: " + refusal);
    const auto computed = continues(caller({0x7e000281u}, storeLate), refusal);
    Check(computed.has_value() && !saves(*computed, 0u), "a vector that no load reaches is restored because the loop stores: " + refusal);
    const auto derived = continues(caller(joined({loadOther, {0x4a000681u}}), storeLate), refusal);
    Check(derived.has_value() && saves(*derived, 0u), "a vector computed from a load that a store in the loop can change is not restored: " + refusal);
    const std::vector<std::uint32_t> readsScalar{0xbeab0328u};
    const auto picked = continues(caller(joined({loadLate, {0x7e500500u, 0x81298128u}}), joined({storeLate, readsScalar})), refusal);
    Check(picked.has_value() && guards(*picked, scalar + 40u) && !saves(*picked, scalar + 41u), "a scalar read from a vector load that a store in the loop can change is not compared: " + refusal);
    const auto pickedLater = continues(caller(joined({loadLate, {0x7e520500u, 0x81288129u}}), joined({storeLate, readsScalar})), refusal);
    Check(pickedLater.has_value() && guards(*pickedLater, scalar + 40u), "a scalar computed from a lane of a vector load that a store in the loop can change is not compared: " + refusal);
    const auto masked = continues(caller(joined({loadLate, {0xd4c20028u, 0x00010100u}}), joined({storeLate, readsScalar})), refusal);
    Check(masked.has_value() && saves(*masked, scalar + 40u) && !guards(*masked, scalar + 40u), "a lane mask computed from a vector load that a store in the loop can change is not restored: " + refusal);
    const auto underMask = continues(caller(joined({loadOther, {0x7da40680u, 0x7e000281u}}), storeLate), refusal);
    Check(underMask.has_value() && saves(*underMask, 0u), "a vector written under an execution mask from a vector load that a store in the loop can change is not restored: " + refusal);
    const auto waitsInside = continues(caller(joined({vectorLoad, waitsForLoad}), joined({bufferStore, ldsWrite})), refusal);
    Check(!waitsInside.has_value() && refusal.find("read again after a store or atomic") != std::string::npos, "a loop that waits for a load which a store in the loop around the call can change continues with LDS: " + refusal);
    const auto waitsElsewhere = continues(caller(joined({loadOther, waitsForLoad}), joined({bufferStore, ldsWrite})), refusal);
    Check(waitsElsewhere.has_value(), "a loop that does not depend on a load which a store can change does not continue: " + refusal);
    Check(continues(caller(joined({vectorLoad, waitsForLoad}), bufferStore), refusal).has_value(), "a caller without LDS or scratch is refused for an earlier loop that waits for a load: " + refusal);
    {
        const auto code = caller(loadLate, {});
        const auto program = RdnaInstructionDecoder{}.Decode(code);
        const auto call = FindTableCalls(program, SwappcInfo{false, 0u, 14u, 64u})[0];
        const std::vector<TableCallee> storing{{0x10000u, {storeLate[0], storeLate[1], storeLate[2], 0xbe80200eu}}, {0x20000u, {0x4a0202c0u, 0xbe80200eu}}};
        const auto inCallee = ContinueTableCall(program, call, storing, 4u, refusal);
        Check(inCallee.has_value() && saves(*inCallee, 0u), "a vector load that a store in a callee can change is not restored: " + refusal);
        Check(ContinueTableCall(program, call, storing, 4u, refusal, 64u, 8u).has_value(), "a caller without LDS or scratch does not continue on narrow subgroups when a callee stores: " + refusal);
    }
    const auto ended = continues(caller(joined({scalarLoad, {0xbf068032u, 0xbf840001u, 0xbf810000u, 0xbf068080u, 0xbf850001u, 0xbf810000u}, bufferStore}), {}), refusal);
    Check(ended.has_value() && ended->ended == std::vector<std::uint32_t>{24u}, "an end of the program before the loop does not stop a later round that reaches it: " + refusal);
    {
        const auto code = caller(scalarLoad, {});
        const auto program = RdnaInstructionDecoder{}.Decode(code);
        const auto call = FindTableCalls(program, SwappcInfo{false, 0u, 14u, 64u})[0];
        const std::vector<TableCallee> storing{{0x10000u, {bufferStore[0], bufferStore[1], 0xbe80200eu}}, {0x20000u, {0x4a0202c0u, 0xbe80200eu}}};
        Check(witnesses(ContinueTableCall(program, call, storing, 4u, refusal), 8u), "a scalar load that a store in a callee can change is not checked in later rounds: " + refusal);
        Check(ContinueTableCall(program, call, callees, 4u, refusal, 64u, 8u).has_value(), "a caller without LDS, scratch or stores does not continue on narrow subgroups: " + refusal);
    }
    for (const auto& access : {ldsWrite, scratchStore, bufferStore}) {
        const auto code = caller(access, {});
        const auto program = RdnaInstructionDecoder{}.Decode(code);
        const auto call = FindTableCalls(program, SwappcInfo{false, 0u, 14u, 64u})[0];
        Check(!ContinueTableCall(program, call, callees, 4u, refusal, 64u, 16u).has_value() && refusal.find("host subgroup of 16") != std::string::npos, "a caller that keeps memory or skips a store continues on narrow subgroups: " + refusal);
    }
    const auto lane = continues(stored({0x7e500501u, 0xbea90328u, 0xbeaa0381u}), refusal);
    Check(lane.has_value() && saves(*lane, scalar + 40u) && saves(*lane, scalar + 41u) && !saves(*lane, scalar + 42u) && lane->guarded.empty(), "the scalars a lane's value reaches are not the ones restored: " + refusal);
    const auto spills = continues(caller({0xe0701000u, 0x80010102u, 0xd7610003u, 0x00010004u}, {0xd7610003u, 0x00010416u}), refusal);
    Check(spills.has_value() && spills->lanes.size() == 1u && spills->lanes[0].reg == 3u && spills->lanes[0].lanes == 4u, "the lanes restored of a spill register are not the ones its loop writes: " + refusal);
    const auto kept = continues(caller({0xe0701000u, 0x80010102u, 0xd7610003u, 0x00010004u}, {}), refusal);
    Check(kept.has_value() && kept->lanes.empty() && !saves(*kept, 3u), "a spill register written only before the loop is restored: " + refusal);
    const auto branched = continues(stored({0xbf880001u, 0xbeaa0381u, 0xbeab0381u}), refusal);
    Check(branched.has_value() && guards(*branched, scalar + 42u) && !saves(*branched, scalar + 43u), "a scalar written under a branch on the execution mask is not guarded: " + refusal);
    const auto rewritten = continues(stored({0x7e500501u, 0xbea80381u}), refusal);
    Check(rewritten.has_value() && !saves(*rewritten, scalar + 40u), "a scalar written again after a lane's value is restored: " + refusal);
    Check(!continues(stored({0xbf880001u, 0xbf810000u, 0xbeaa0381u, 0xbf850001u, 0xbf810000u}), refusal).has_value() && refusal.find("depends on vector data") != std::string::npos, "a repeated round can end before its loop: " + refusal);
    Check(!continues(caller({}, {0xd8020000u, 0x0000010bu}), refusal).has_value() && refusal.find("GDS") != std::string::npos, "a caller that accesses GDS continues: " + refusal);
    Check(!continues(caller({}, {0xbf8a0000u}), refusal).has_value() && refusal.find("s_barrier") != std::string::npos, "a caller with an s_barrier continues: " + refusal);
    auto calleeLds = callees;
    calleeLds[0].code.insert(calleeLds[0].code.begin(), ldsWrite.begin(), ldsWrite.end());
    const auto words = caller({}, {});
    const auto program = RdnaInstructionDecoder{}.Decode(words);
    const auto calls = FindTableCalls(program, SwappcInfo{false, 0u, 14u, 64u});
    Check(!ContinueTableCall(program, calls[0], calleeLds, 4u, refusal).has_value() && refusal.find("accesses LDS") != std::string::npos, "a callee that accesses LDS continues: " + refusal);
    auto calleeScratch = callees;
    calleeScratch[0].code.insert(calleeScratch[0].code.begin(), scratchStore.begin(), scratchStore.end());
    const auto keeps = ContinueTableCall(program, calls[0], calleeScratch, 4u, refusal);
    Check(keeps.has_value() && keeps->keepsMemory, "a callee's scratch is not kept: " + refusal);
}
}

int main() {
    try {
        CheckBufferLdsLoadAfterCallReadsM0();
        CheckSplitPrograms();
        CheckInterpolationAfterCallReadsM0();
        CheckLazyContinuationMatches();
        CheckMergedTableCalls();
        CheckKeptMemory();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "split table call: %s\n", error.what());
        return 1;
    }
    std::puts("split table call tests passed");
    return 0;
}
