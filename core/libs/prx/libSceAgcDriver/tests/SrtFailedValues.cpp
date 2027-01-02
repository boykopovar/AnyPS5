#include "IntermediateRepresentation/IrProgram.hpp"
#include "Optimization/SrtWalker/SrtDescriptorEvaluation.hpp"
#include "Optimization/SrtWalker/SrtEvaluator.hpp"

#include <cstdint>
#include <cstdio>
#include <exception>
#include <stdexcept>
#include <string>
#include <vector>

using namespace ShaderRecompiler;

namespace {

constexpr std::uint32_t CountedSteps = 16;
constexpr std::uint32_t LaneSteps = 64;
constexpr std::uint64_t PointerAddress = 0x10000;
constexpr std::uint32_t PointerWord = 7;
constexpr std::uint32_t ReadPc = 0x24;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

struct Guest {
    std::uint32_t refusals = 0;
    std::uint32_t reads = 0;
    std::uint32_t probes = 0;
    bool mapped = true;
};

bool ReadWord(void* context, std::uint64_t address, std::uint32_t* value) {
    auto& guest = *static_cast<Guest*>(context);
    ++guest.reads;
    if (guest.refusals != 0u) {
        --guest.refusals;
        return false;
    }
    *value = address == PointerAddress ? PointerWord : 0u;
    return true;
}

bool Accessible(void* context, std::uint64_t, std::uint64_t) {
    auto& guest = *static_cast<Guest*>(context);
    ++guest.probes;
    return guest.mapped;
}

struct Plan {
    IrResourcePlan plan;

    Plan() {
        plan.valueStorage.Reserve(512);
        plan.memoryInfo.resize(1);
        plan.memoryInfo[0].kind = ResourceKind::ScalarAddress;
        plan.denseValueIds = true;
    }

    IrValue* Emit(IrOpcode opcode, IrType type, std::vector<IrValue*> arguments = {}) {
        auto* value = plan.valueStorage.Create(opcode, type, static_cast<std::uint32_t>(plan.valueStorage.Size()));
        for (auto* argument : arguments) value->AddArgument(argument);
        return value;
    }

    IrValue* Word(std::uint32_t word) {
        auto* value = Emit(IrOpcode::Void, IrType::U32);
        value->SetImmediateU32(word);
        return value;
    }

    IrValue* LanePositive() { return Emit(IrOpcode::UGreaterThan32, IrType::Bool, {Emit(IrOpcode::LaneId, IrType::U32), Word(0u)}); }

    IrValue* Read(IrValue* low) {
        auto* handle = Emit(IrOpcode::GetAddressResource, IrType::U64, {low, Word(0u)});
        auto* read = Emit(IrOpcode::LoadAddressU32, IrType::U32, {handle, Word(0u)});
        read->SetFlags(MemoryFlags{0u, ReadPc});
        return read;
    }

    IrValue* IsPointerWord(IrValue* value) { return Emit(IrOpcode::IEqual32, IrType::Bool, {value, Word(PointerWord)}); }
};

SrtRuntime RuntimeOf(Guest& guest) {
    SrtRuntime runtime;
    runtime.userContext = &guest;
    runtime.readMemory = &ReadWord;
    runtime.accessible = &Accessible;
    return runtime;
}

IrValue* SharedMask(Plan& program, IrValue* mask, std::uint32_t steps) {
    for (std::uint32_t step = 0; step < steps; ++step) {
        auto* narrowed = program.Emit(IrOpcode::LogicalAnd, IrType::Bool, {mask, program.LanePositive()});
        mask = program.Emit(IrOpcode::LogicalOr, IrType::Bool, {narrowed, mask});
    }
    return mask;
}

void LaneMasksAreWalkedOnce() {
    Plan program;
    auto* mask = SharedMask(program, program.LanePositive(), LaneSteps);
    auto* decided = program.Emit(IrOpcode::LogicalOr, IrType::Bool, {mask, program.IsPointerWord(program.Read(program.Word(PointerAddress)))});
    Guest guest;
    const auto runtime = RuntimeOf(guest);
    Detail::Evaluator evaluator(program.plan, runtime);
    std::uint32_t result = 0;
    Require(!evaluator.Evaluate(Detail::IrNode(mask), result), "a mask of lane values was evaluated");
    Require(evaluator.Evaluate(Detail::IrNode(decided), result) && result == 1u, "a true operand did not decide an or with a mask of lane values");
}

void InaccessibleReadIsProbedOnce() {
    Plan program;
    auto* pointer = program.Read(program.Word(PointerAddress));
    auto* mask = SharedMask(program, program.IsPointerWord(program.Read(pointer)), CountedSteps);
    Guest guest;
    const auto runtime = RuntimeOf(guest);
    Detail::Evaluator evaluator(program.plan, runtime);
    std::uint32_t result = 0;
    Require(evaluator.Evaluate(Detail::IrNode(pointer), result) && result == PointerWord, "the pointer was not read");
    Detail::InaccessibleRead report;
    evaluator.ReportInaccessibleReads(&report);
    guest.mapped = false;
    for (std::uint32_t walk = 0; walk < 2u; ++walk) {
        report = {};
        Require(!evaluator.Evaluate(Detail::IrNode(mask), result), "a mask over an inaccessible read was evaluated");
        Require(report.active && report.pc == ReadPc && report.address == (PointerWord & ~3u), "walk " + std::to_string(walk) + " did not report its inaccessible read");
    }
    Require(guest.probes == 1u, "an inaccessible read below a shared mask was probed " + std::to_string(guest.probes) + " times");
}

void RefusedReadIsTriedOncePerWalk() {
    Plan program;
    auto* mask = SharedMask(program, program.IsPointerWord(program.Read(program.Word(PointerAddress))), CountedSteps);
    Guest guest;
    guest.refusals = 1u;
    const auto runtime = RuntimeOf(guest);
    Detail::Evaluator evaluator(program.plan, runtime);
    std::uint32_t result = 0;
    Require(!evaluator.Evaluate(Detail::IrNode(mask), result), "a mask over a refused read was evaluated");
    Require(guest.reads == 1u, "a refused read below a shared mask was tried " + std::to_string(guest.reads) + " times in one walk");
    Require(evaluator.Evaluate(Detail::IrNode(mask), result) && result == 1u, "a refused read was not tried again by the next walk");
}

void NullRootIsCountedWhereItFails() {
    Plan program;
    auto* laneMask = program.LanePositive();
    auto* nullWord = program.Emit(IrOpcode::ReadFirstLane, IrType::U32, {program.Read(program.Word(0u)), program.LanePositive()});
    auto* value = program.Emit(IrOpcode::LogicalAnd, IrType::Bool, {laneMask, program.Emit(IrOpcode::INotEqual32, IrType::Bool, {nullWord, program.Word(PointerWord)})});
    Guest guest;
    const auto runtime = RuntimeOf(guest);
    Detail::Evaluator evaluator(program.plan, runtime);
    std::uint32_t nullRoots = 0;
    evaluator.ReportNullRootReads(&nullRoots);
    std::uint32_t result = 0;
    for (std::uint32_t attempt = 0; attempt < 3u; ++attempt) {
        Require(!evaluator.Evaluate(Detail::IrNode(value), result), "a lane mask was evaluated");
        Require(nullRoots == 1u, "expected 1 null root read, counted " + std::to_string(nullRoots));
    }
}

void SkippedReadIsNotMissed() {
    for (const bool taken : {false, true}) {
        for (const bool recorded : {false, true}) {
            Plan program;
            auto& plan = program.plan;
            auto* read = program.Read(program.Read(program.Word(PointerAddress)));
            plan.srtReads = {{read, 0u}};
            plan.srtPlanComplete = true;
            plan.descriptorSources.resize(1);
            plan.descriptorSources[0].dwordCount = 1u;
            plan.descriptorSources[0].dwords[0] = recorded ? read : program.Read(program.Read(program.Word(PointerAddress + 4u)));
            plan.controlFlow.resize(3);
            plan.controlFlow[0].condition = program.Emit(IrOpcode::IEqual32, IrType::Bool, {program.Word(taken ? 1u : 0u), program.Word(1u)});
            plan.controlFlow[0].successors = {1u, 2u};
            plan.controlFlow[1].flatSlots = {0u};
            plan.controlFlow[1].successors = {2u};
            plan.controlFlow[2].sources = {0u};
            Guest guest;
            guest.mapped = false;
            auto runtime = RuntimeOf(guest);
            runtime.readSpecializationMemory = &ReadWord;
            const std::vector<std::uint32_t> sources {0u};
            std::vector<DescriptorValue> results;
            std::vector<std::uint32_t> flat;
            std::vector<std::uint8_t> active;
            std::vector<SrtReadPoison> poison;
            const bool evaluated = Detail::EvaluateRuntimeSourcesImpl(plan, sources, runtime, results, flat, true, {}, active, &poison);
            const auto which = std::string(taken ? "a taken" : "a skipped") + " block's read, " + (recorded ? "recorded" : "not recorded") + " by the descriptor's slot";
            Require(evaluated == recorded, which + ": " + (evaluated ? "the capture was accepted" : Detail::RuntimeSourceFailureReason()));
            if (!evaluated) {
                Require(Detail::RuntimeSourceFailureReason().ends_with("which no flat SRT slot records"), which + ": " + Detail::RuntimeSourceFailureReason());
                continue;
            }
            Require(results.size() == 1u && results[0].dwords[0] == 0u && flat.size() == 1u && flat[0] == 0u, which + ": the words are not zero");
            Require(poison == (taken ? std::vector<SrtReadPoison>{{0u, ReadPc, PointerWord & ~3u}} : std::vector<SrtReadPoison>{}), which + ": " + std::to_string(poison.size()) + " faults");
        }
    }
}

}

int main() {
    try {
        InaccessibleReadIsProbedOnce();
        RefusedReadIsTriedOncePerWalk();
        NullRootIsCountedWhereItFails();
        LaneMasksAreWalkedOnce();
        SkippedReadIsNotMissed();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    std::puts("failed SRT values are walked once, and refused reads are tried again by the next walk");
    return 0;
}
