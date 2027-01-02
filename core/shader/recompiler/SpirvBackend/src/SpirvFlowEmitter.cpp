#include "SpirvBackend/SpirvImageEmitter.hpp"
#include "SpirvBackend/SpirvFlowEmitter.hpp"
#include "PipelineSpecialization.hpp"
#include "SpirvBackend/SpirvBda.hpp"
#include "SpirvBackend/SpirvEmitterHelpers.hpp"
#include "SpirvBackend/SpirvEmitterInstructions.hpp"
#include "SpirvBackend/SpirvRuntimeBuffer.hpp"
#include "SpirvBackend/SpirvMemory/SpirvSubgroup.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <spirv/unified1/spirv.hpp>
#include <cstdint>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <algorithm>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <bit>
#include <optional>
#include <span>

namespace ShaderRecompiler {
namespace {

void EmitKillIfBoolFalse(SpirvEmitterState& state, std::uint32_t active) {
    const auto killLabel = state.module.AllocateId();
    const auto mergeLabel = state.module.AllocateId();
    const auto inactive = state.module.AllocateId();
    state.module.AddFunction(spv::OpLogicalNot, TypeBool(state), inactive, active);
    state.module.AddFunction(spv::OpSelectionMerge, mergeLabel, spv::SelectionControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, inactive, killLabel, mergeLabel);
    EmitLabel(state, killLabel);
    state.module.AddFunction(spv::OpKill);
    EmitLabel(state, mergeLabel);
}

void EmitKillIfPixelValidMaskInactive(SpirvEmitterState& state) {
    if (state.pixelValidMaskVariable == 0) {
        return;
    }
    const auto maskValue = state.module.AllocateId();
    const auto active = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, TypeU32(state), maskValue, state.pixelValidMaskVariable);
    state.module.AddFunction(spv::OpINotEqual, TypeBool(state), active, maskValue, ConstantU32(state, 0u));
    auto keep = active;
    if (const auto helperVariable = InputVariableForKind(state, StageInputKind::HelperInvocation); helperVariable != 0u) {
        const auto helper = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, TypeBool(state), helper, helperVariable);
        keep = Binary(state, spv::OpLogicalOr, TypeBool(state), active, helper);
    }
    EmitKillIfBoolFalse(state, keep);
}

// Block metadata is paired with BlockOrder by position (as IrProgram validation does); terminator
// targets name control-flow ids, which are not IR block ids.
const IrBlock* TargetBlock(const IrProgram& program, std::uint32_t id) {
    const auto& blocks = program.BlockOrder();
    const auto& blockInfo = program.Metadata().blockInfo;
    if (blocks.size() != blockInfo.size()) {
        throw std::runtime_error("SPIR-V control flow block metadata is inconsistent");
    }
    for (std::size_t index = 0; index < blockInfo.size(); index++) {
        if (blockInfo[index].id == id) {
            if (blocks[index] == nullptr) {
                throw std::runtime_error("SPIR-V control flow target block is null");
            }
            return blocks[index];
        }
    }
    throw std::runtime_error("SPIR-V control flow target block is missing");
}

const BlockInfo* BlockInfoFor(const IrProgram& program, const IrBlock* block) {
    const auto& blocks = program.BlockOrder();
    const auto& blockInfo = program.Metadata().blockInfo;
    if (blocks.size() != blockInfo.size()) {
        throw std::runtime_error("SPIR-V control flow block metadata is inconsistent");
    }
    if (block == nullptr) {
        throw std::runtime_error("SPIR-V control flow block is null");
    }
    for (std::size_t index = 0; index < blocks.size(); index++) {
        if (blocks[index] == block) {
            return &blockInfo[index];
        }
    }
    throw std::runtime_error("SPIR-V control flow block has no metadata");
}

void EmitReturnTerminator(SpirvValueEmitContext& ctx) {
    auto& state = ctx.state;
    if (state.loopGuardLimit != 0 && state.faultBufferVariable != 0) {
        const auto pc = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, TypeU32(state), pc, state.loopGuardPc);
        EmitIfCondition(state, Binary(state, spv::OpINotEqual, TypeBool(state), pc, ConstantU32(state, 0u)), [&] {
            const auto hash = state.program.Resources().shaderHash;
            RecordBdaFaultWords(state, ConstantU32(state, static_cast<std::uint32_t>(hash)), ConstantU32(state, static_cast<std::uint32_t>(hash >> 32u)), ConstantU32(state, state.loopGuardLimit), EmitBinaryU32(state, spv::OpISub, pc, ConstantU32(state, 1u)), BdaAbi::FaultReason::LoopLimit);
        });
    }
    FlushColorTargetMerge(state);
    if (OrderedPixelShader(state)) {
        state.module.AddFunction(spv::OpEndInvocationInterlockEXT);
    }
    EmitKillIfPixelValidMaskInactive(state);
    if (state.quadPixelUncovered != 0u) EmitKillIfBoolFalse(state, Unary(state, spv::OpLogicalNot, TypeBool(state), state.quadPixelUncovered));
    if (state.stencilReplay) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, TypeI32(state), value, state.stencilRefVariable);
        const auto reference = Unary(state, spv::OpBitcast, TypeU32(state), value);
        const auto offset = state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::StencilReferenceOffset, state.program.Metadata().bindings.stencilReferenceDword);
        const auto pointer = state.module.AllocateId();
        state.module.AddFunction(spv::OpAccessChain, TypePushConstantElementPointer(state), pointer, state.pushConstantVariable, ConstantU32(state, 0u), offset);
        const auto expected = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, TypeU32(state), expected, pointer);
        if (state.stencilReplayLateStore) {
            EmitIfCondition(state, Binary(state, spv::OpUGreaterThan, TypeBool(state), expected, ConstantU32(state, 0xffffu)), [&] {
                const auto address = state.module.AllocateId();
                state.module.AddFunction(spv::OpConvertUToPtr, TypePhysicalU32Pointer(state), address, Unary(state, spv::OpUConvert, TypeScalarU64(state), ConstantU32(state, 0u)));
                state.module.AddFunction(spv::OpStore, address, ConstantU32(state, 0u), spv::MemoryAccessAlignedMask, 4u);
            });
        }
        const auto ignored = Binary(state, spv::OpShiftRightLogical, TypeU32(state), expected, ConstantU32(state, 8u));
        const auto checked = Binary(state, spv::OpBitwiseAnd, TypeU32(state), Unary(state, spv::OpNot, TypeU32(state), ignored), ConstantU32(state, 0xffu));
        const auto differs = Binary(state, spv::OpBitwiseAnd, TypeU32(state), Binary(state, spv::OpBitwiseXor, TypeU32(state), reference, expected), checked);
        EmitKillIfBoolFalse(state, Binary(state, spv::OpIEqual, TypeBool(state), differs, ConstantU32(state, 0u)));
    }
    EmitSurvivingSampleCount(state);
    EmitReturnReleasingScratch(state);
}

// The loop guard (see SpirvEmitterState::loopGuardLimit) at a branch that may leave a loop: counts the
// evaluation and, past the limit, takes the exit and remembers the block's PC (plus one, 0 = none).
std::uint32_t GuardLoopExit(SpirvEmitterState& state, const BlockInfo& info, std::uint32_t condition, bool exitWhenTrue) {
    const auto visits = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, TypeU32(state), visits, state.loopGuardVisits);
    const auto next = EmitBinaryU32(state, spv::OpIAdd, visits, ConstantU32(state, 1u));
    state.module.AddFunction(spv::OpStore, state.loopGuardVisits, next);
    const auto tripped = Binary(state, spv::OpUGreaterThan, TypeBool(state), next, ConstantU32(state, state.loopGuardLimit));
    const auto previous = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, TypeU32(state), previous, state.loopGuardPc);
    const auto first = Binary(state, spv::OpLogicalAnd, TypeBool(state), tripped, Binary(state, spv::OpIEqual, TypeBool(state), previous, ConstantU32(state, 0u)));
    const auto pc = state.module.AllocateId();
    state.module.AddFunction(spv::OpSelect, TypeU32(state), pc, first, ConstantU32(state, info.startPc + 1u), previous);
    state.module.AddFunction(spv::OpStore, state.loopGuardPc, pc);
    if (exitWhenTrue) return Binary(state, spv::OpLogicalOr, TypeBool(state), condition, tripped);
    const auto stay = state.module.AllocateId();
    state.module.AddFunction(spv::OpLogicalNot, TypeBool(state), stay, tripped);
    return Binary(state, spv::OpLogicalAnd, TypeBool(state), condition, stay);
}

bool IsLoopMerge(const IrProgram& program, std::uint32_t block) {
    for (const auto& info : program.Metadata().blockInfo) {
        if (info.terminator.loopHeader && info.terminator.mergeBlock == block) return true;
    }
    return false;
}

bool IsContinueTarget(const IrProgram& program, std::uint32_t block) {
    for (const auto& info : program.Metadata().blockInfo) {
        if (info.terminator.loopHeader && info.terminator.continueBlock == block) return true;
    }
    return false;
}

std::uint32_t EmitWaveAny(SpirvEmitterState& state, std::uint32_t predicate) {
    const auto ballot = state.module.AllocateId();
    EmitSubgroupBallot(state, ballot, predicate);
    const auto wave = EmitWaveBallot(state, ballot);
    const auto low = state.module.AllocateId();
    const auto high = state.module.AllocateId();
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), low, wave, 0u);
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), high, wave, 1u);
    state.module.AddFunction(spv::OpINotEqual, TypeBool(state), result, EmitBinaryU32(state, spv::OpBitwiseOr, low, high), ConstantU32(state, 0u));
    return result;
}

std::uint32_t EmitWaveMaskBranchCondition(SpirvValueEmitContext& ctx, const BlockInfo& info) {
    auto& state = ctx.state;
    const auto kind = info.terminator.condition;
    if (kind == BranchCondition::ExecNonZero || kind == BranchCondition::VccNonZero) {
        return EmitWaveAny(state, ctx.Def(info.condition));
    }
    const auto clear = state.module.AllocateId();
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpLogicalNot, TypeBool(state), clear, ctx.Def(info.condition));
    state.module.AddFunction(spv::OpLogicalNot, TypeBool(state), result, EmitWaveAny(state, clear));
    return result;
}

std::uint32_t EmitSpannedUniformBool(SpirvEmitterState& state, std::uint32_t predicate) {
    const auto ballot = state.module.AllocateId();
    EmitSubgroupBallot(state, ballot, predicate);
    const auto wave = EmitWaveBallot(state, ballot);
    const auto low = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), low, wave, 0u);
    return Binary(state, spv::OpINotEqual, TypeBool(state), EmitBinaryU32(state, spv::OpBitwiseAnd, low, ConstantU32(state, 1u)), ConstantU32(state, 0u));
}

bool SpannedConditionNeedsBroadcast(const IrValue* value, int depth = 0) {
    if (value == nullptr || depth > 16) return true;
    value = value->Resolve();
    if (value->HasImmediate()) return false;
    const auto op = value->Opcode();
    if (op == IrOpcode::Phi || op == IrOpcode::ReadConst || op == IrOpcode::LoadVectorWindow || op == IrOpcode::LoadSplitState || op == IrOpcode::GetUserData ||
        BufferAccessOf(op) != BufferAccess::None || SharedAccessOf(op) != SharedAccess::None ||
        AddressOpcodeInfoOf(op).access != AddressAccess::None || ImageOpcodeInfoOf(op).access != ImageAccess::None) {
        return true;
    }
    for (std::size_t index = 0; index < value->ArgumentCount(); ++index) {
        if (SpannedConditionNeedsBroadcast(value->Argument(index), depth + 1)) return true;
    }
    return false;
}

bool EmitsSpannedBarrierInstruction(const SpirvEmitterState& state, const IrValue& inst) {
    const auto op = inst.Opcode();
    if (op == IrOpcode::Barrier || op == IrOpcode::Ballot || op == IrOpcode::ReadFirstLane || op == IrOpcode::ReadLane ||
        op == IrOpcode::WriteLane || op == IrOpcode::Permlane16U32 || op == IrOpcode::BpermuteU32 || op == IrOpcode::PermuteU32 ||
        op == IrOpcode::SwizzleU32 || op == IrOpcode::DppMoveU32 || op == IrOpcode::DppUpdateU32 || op == IrOpcode::WqmU64 ||
        op == IrOpcode::ResolveWave32VccLane || op == IrOpcode::ResolveWave32VccZero) {
        return true;
    }
    if (SharedAccessOf(op) != SharedAccess::None) return true;
    if (state.waveStoreBarriers && op == IrOpcode::Waitcnt && inst.Flags<WaitcntFlags>().stores) return true;
    if (state.waveLdsScope == spv::ScopeWorkgroup && AddressOpcodeInfoOf(op).access != AddressAccess::None) return true;
    return false;
}

std::uint32_t EmitBranchCondition(SpirvValueEmitContext& ctx, const BlockInfo& info) {
    const auto condition = info.terminator.condition;
    if (ctx.otherHalf == nullptr && IsWaveMaskBranch(condition)) {
        return EmitWaveMaskBranchCondition(ctx, info);
    }
    if (ctx.otherHalf == nullptr || condition == BranchCondition::ScalarInstruction || condition == BranchCondition::GotoVariable || condition == BranchCondition::IndirectTarget) {
        auto result = ctx.Def(info.condition);
        if (ctx.otherHalf == nullptr && ctx.state.spannedBroadcastBlocks.contains(info.id)) {
            result = EmitSpannedUniformBool(ctx.state, result);
        }
        return result;
    }
    auto& state = ctx.state;
    const auto own = ctx.Def(info.condition);
    const auto other = ctx.otherHalf->Def(info.condition);
    if (condition == BranchCondition::ExecZero || condition == BranchCondition::VccZero || condition == BranchCondition::SccZero) {
        const auto clear = Binary(state, spv::OpLogicalOr, TypeBool(state), Unary(state, spv::OpLogicalNot, TypeBool(state), own), Unary(state, spv::OpLogicalNot, TypeBool(state), other));
        return Unary(state, spv::OpLogicalNot, TypeBool(state), EmitWaveAny(state, clear));
    }
    return EmitWaveAny(state, Binary(state, spv::OpLogicalOr, TypeBool(state), own, other));
}

bool WritesGuestState(IrOpcode opcode);

bool EndsProgram(const IrProgram& program, std::uint32_t id) {
    const IrBlock* block = TargetBlock(program, id);
    if (BlockInfoFor(program, block)->terminator.kind != TerminatorKind::Return) return false;
    for (const IrValue* instruction : block->Instructions()) {
        if (instruction->Opcode() == IrOpcode::Barrier || WritesGuestState(instruction->Opcode())) return false;
    }
    return true;
}

bool LeavesAvoiding(const IrProgram& program, std::uint32_t start, std::uint32_t stop, std::uint32_t avoid) {
    std::vector<std::uint32_t> pending{start};
    std::unordered_set<std::uint32_t> visited;
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        if (id == avoid || !visited.insert(id).second) continue;
        if (id == stop || id == InvalidControlFlowId) return true;
        const Terminator& term = BlockInfoFor(program, TargetBlock(program, id))->terminator;
        if (term.kind != TerminatorKind::Branch && term.kind != TerminatorKind::ConditionalBranch && term.indirectTargets.empty()) return true;
        if (term.kind == TerminatorKind::Branch || term.kind == TerminatorKind::ConditionalBranch) pending.push_back(term.trueBlock);
        if (term.kind == TerminatorKind::ConditionalBranch) pending.push_back(term.falseBlock);
        pending.insert(pending.end(), term.indirectTargets.begin(), term.indirectTargets.end());
    }
    return false;
}

bool EveryPathMeetsBarriersBefore(const IrProgram& program, std::uint32_t start, std::uint32_t stop) {
    std::vector<std::uint32_t> pending{start};
    std::unordered_set<std::uint32_t> visited;
    std::vector<std::uint32_t> barriers;
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        if (id == stop || id == InvalidControlFlowId || !visited.insert(id).second) continue;
        const IrBlock* block = TargetBlock(program, id);
        const Terminator& term = BlockInfoFor(program, block)->terminator;
        if (term.loopHeader) return false;
        for (const IrValue* instruction : block->Instructions()) {
            if (instruction->Opcode() == IrOpcode::Barrier) {
                barriers.push_back(id);
                break;
            }
        }
        if (term.kind == TerminatorKind::Branch || term.kind == TerminatorKind::ConditionalBranch) pending.push_back(term.trueBlock);
        if (term.kind == TerminatorKind::ConditionalBranch) pending.push_back(term.falseBlock);
        pending.insert(pending.end(), term.indirectTargets.begin(), term.indirectTargets.end());
    }
    if (barriers.empty()) return false;
    return std::none_of(barriers.begin(), barriers.end(), [&](std::uint32_t barrier) { return LeavesAvoiding(program, start, stop, barrier); });
}

bool KeepsEndedWave(const IrProgram& program, const Terminator& term) {
    if (term.kind != TerminatorKind::ConditionalBranch || term.loopHeader || term.mergeBlock == InvalidControlFlowId || term.trueBlock == term.falseBlock) return false;
    const bool trueEnds = term.trueBlock == term.mergeBlock;
    if (trueEnds == (term.falseBlock == term.mergeBlock) || !EndsProgram(program, term.mergeBlock)) return false;
    return EveryPathMeetsBarriersBefore(program, trueEnds ? term.falseBlock : term.trueBlock, term.mergeBlock);
}

void EmitStructuredTerminator(SpirvValueEmitContext& ctx, const IrProgram& program, const BlockInfo& info) {
    auto& state = ctx.state;
    const Terminator& term = info.terminator;
    const auto emitMerge = [&]() {
        if (term.loopHeader) {
            const IrBlock* merge = TargetBlock(program, term.mergeBlock);
            const IrBlock* cont = TargetBlock(program, term.continueBlock);
            if (merge != nullptr && cont != nullptr) {
                state.module.AddFunction(spv::OpLoopMerge, ctx.Label(merge), ctx.Label(cont), spv::LoopControlMaskNone);
            }
        } else if (term.kind == TerminatorKind::ConditionalBranch && term.mergeBlock != InvalidControlFlowId) {
            if (const IrBlock* merge = TargetBlock(program, term.mergeBlock); merge != nullptr) {
                state.module.AddFunction(spv::OpSelectionMerge, ctx.Label(merge), spv::SelectionControlMaskNone);
            }
        }
    };
    switch (term.kind) {
        case TerminatorKind::Branch: {
            const IrBlock* target = TargetBlock(program, term.trueBlock);
            if (target == nullptr) {
                EmitReturnTerminator(ctx);
                return;
            }
            emitMerge();
            state.module.AddFunction(spv::OpBranch, ctx.Label(target));
            return;
        }
        case TerminatorKind::ConditionalBranch: {
            const IrBlock* trueBlock = TargetBlock(program, term.trueBlock);
            const IrBlock* falseBlock = TargetBlock(program, term.falseBlock);
            if (trueBlock == nullptr || falseBlock == nullptr || info.condition == nullptr) {
                EmitReturnTerminator(ctx);
                return;
            }
            if (const IrValue* resolved = info.condition->Resolve(); !resolved->HasImmediate() && !ctx.definitions.Contains(resolved)) {
                const std::string where = resolved->Parent() == nullptr ? std::string("no block") : "block " + std::to_string(resolved->Parent()->Id());
                const std::string message = "branch condition " + std::string(IrOpcodeName(resolved->Opcode())) + " of block " + std::to_string(info.id) + " (defined in " + where + ") was not emitted before the branch";
                ctx.Fail(message.c_str());
            }
            if (ctx.Label(trueBlock) == ctx.Label(falseBlock)) {
                if (term.loopHeader) emitMerge();
                state.module.AddFunction(spv::OpBranch, ctx.Label(trueBlock));
                return;
            }
            auto condition = EmitBranchCondition(ctx, info);
            if (state.loopGuardLimit != 0 && term.trueBlock != term.falseBlock) {
                if (IsLoopMerge(program, term.trueBlock)) condition = GuardLoopExit(state, info, condition, true);
                else if (IsLoopMerge(program, term.falseBlock)) condition = GuardLoopExit(state, info, condition, false);
            }
            static const bool debug = std::getenv("APS5_SRT_DEBUG") != nullptr;
            if (debug) std::fprintf(stderr, "[spirv] block %u branches on %%%u = %s (kind %d)\n", static_cast<unsigned>(info.id), condition, std::string(IrOpcodeName(info.condition->Resolve()->Opcode())).c_str(), static_cast<int>(info.terminator.condition));
            if (state.endedWavesStay && KeepsEndedWave(program, term)) {
                const bool trueEnds = term.trueBlock == term.mergeBlock;
                const auto leaves = trueEnds ? condition : Unary(state, spv::OpLogicalNot, TypeBool(state), condition);
                const auto ended = state.module.AllocateId();
                state.module.AddFunction(spv::OpLoad, TypeBool(state), ended, state.endedWaveVariable);
                state.module.AddFunction(spv::OpStore, state.endedWaveVariable, Binary(state, spv::OpLogicalOr, TypeBool(state), ended, leaves));
                emitMerge();
                state.module.AddFunction(spv::OpBranchConditional, ConstantBool(state, true), ctx.Label(trueEnds ? falseBlock : trueBlock), ctx.Label(trueEnds ? trueBlock : falseBlock));
                return;
            }
            emitMerge();
            state.module.AddFunction(spv::OpBranchConditional, condition, ctx.Label(trueBlock), ctx.Label(falseBlock));
            return;
        }
        default:
            EmitReturnTerminator(ctx);
            return;
    }
}

template<typename TArgument>
decltype(auto) DispatchArgument(SpirvValueEmitContext& ctx, const IrValue& inst, std::size_t index) {
    if constexpr (std::is_same_v<TArgument, const IrValue&>) {
        return inst;
    } else if constexpr (std::is_same_v<TArgument, const IrValue*>) {
        return static_cast<const IrValue*>(inst.Argument(index));
    } else if constexpr (std::is_same_v<TArgument, ScalarReg>) {
        return static_cast<ScalarReg>(inst.Argument(index)->Register().index);
    } else {
        static_assert(std::is_same_v<TArgument, std::uint32_t>);
        return ctx.Def(inst.Argument(index));
    }
}

template<typename TContext, typename TReturn, typename... TArguments>
void Invoke(TReturn (*emit)(TContext&, TArguments...), SpirvValueEmitContext& ctx, const IrValue& inst) {
    static_assert(std::is_same_v<TContext, SpirvValueEmitContext> || std::is_same_v<TContext, SpirvEmitterState>);
    auto& context = [&]() -> TContext& {
        if constexpr (std::is_same_v<TContext, SpirvEmitterState>) {
            return ctx.state;
        } else {
            return ctx;
        }
    }();
    constexpr bool hasInst = (std::is_same_v<TArguments, const IrValue&> || ...);
    [&]<std::size_t... TIndices>(std::index_sequence<TIndices...>) {
        static_assert(((!std::is_same_v<TArguments, const IrValue&> || TIndices == 0) && ...));
        const auto call = [&] {
            return emit(context, DispatchArgument<TArguments>(ctx, inst, TIndices - (hasInst && TIndices != 0 ? 1u : 0u))...);
        };
        if constexpr (std::is_void_v<TReturn>) {
            call();
        } else {
            static_assert(std::is_same_v<TReturn, std::uint32_t>);
            ctx.Define(inst, call());
        }
    }(std::index_sequence_for<TArguments...>{});
}

void InvokeSharedAtomic(std::uint32_t (*emit)(SpirvValueEmitContext&, const IrValue&), SpirvValueEmitContext& ctx, const IrValue& inst) {
    ctx.Define(inst, EmitLaneOrderedSharedAtomic(ctx, inst, emit));
}

std::uint32_t EmitDirectSelectU32(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t condition, std::uint32_t yes, std::uint32_t no) {
    auto& state = ctx.state;
    const auto* fallback = inst.Argument(2)->Resolve();
    if (state.f32NanSourceLabel == state.currentLabel && fallback->HasImmediate() && fallback->ImmediateU32() == 0xffc00000u) {
        const auto source = state.f32NanSources.find(yes);
        if (source != state.f32NanSources.end() && source->second.nan == condition) {
            return EmitF32NanDefaultPayload(state, source->second);
        }
    }
    return EmitSelectU32(state, condition, yes, no);
}

void EmitDirectInstruction(SpirvValueEmitContext& ctx, const IrValue& inst) {
    switch (inst.Opcode()) {
        case IrOpcode::Identity: return Invoke(EmitIdentity, ctx, inst);
        case IrOpcode::Phi: return Invoke(EmitPhi, ctx, inst);
        case IrOpcode::IAdd32: return Invoke(EmitIAdd32, ctx, inst);
        case IrOpcode::ISub32: return Invoke(EmitISub32, ctx, inst);
        case IrOpcode::IMul32: return Invoke(EmitIMul32, ctx, inst);
        case IrOpcode::Unreachable: return Invoke(EmitUnreachable, ctx, inst);
        case IrOpcode::Barrier: return Invoke(EmitBarrier, ctx, inst);
        case IrOpcode::ReadFirstLane: return Invoke(EmitReadFirstLane, ctx, inst);
        case IrOpcode::ReadLane: return Invoke(EmitReadLane, ctx, inst);
        case IrOpcode::Ballot: return Invoke(EmitBallot, ctx, inst);
        case IrOpcode::Void: return Invoke(EmitVoid, ctx, inst);
        case IrOpcode::Reference: return Invoke(EmitReference, ctx, inst);
        case IrOpcode::ReferenceU32: return Invoke(EmitReferenceU32, ctx, inst);
        case IrOpcode::UnlinkedCall: return Invoke(EmitUnlinkedCall, ctx, inst);
        case IrOpcode::WindowLaneGuard: return Invoke(EmitWindowLaneGuard, ctx, inst);
        case IrOpcode::DescriptorFault: return Invoke(EmitDescriptorFault, ctx, inst);
        case IrOpcode::SplitStateGuard: return Invoke(EmitSplitStateGuard, ctx, inst);
        case IrOpcode::GetUserData: return Invoke(EmitGetUserData, ctx, inst);
        case IrOpcode::GetShaderBase: return Invoke(EmitGetShaderBase, ctx, inst);
        case IrOpcode::ShaderClock: return Invoke(EmitShaderClock, ctx, inst);
        case IrOpcode::RealtimeClock: return Invoke(EmitRealtimeClock, ctx, inst);
        case IrOpcode::MeshDrawParameter: return Invoke(EmitMeshDrawParameter, ctx, inst);
        case IrOpcode::MeshArgument: return Invoke(EmitMeshArgument, ctx, inst);
        case IrOpcode::MeshRestartWord: return Invoke(EmitMeshRestartWord, ctx, inst);
        case IrOpcode::MeshCapturedWord: return Invoke(EmitMeshCapturedWord, ctx, inst);
        case IrOpcode::MeshAllocate: return Invoke(EmitMeshAllocate, ctx, inst);
        case IrOpcode::TessellationBase: return Invoke(EmitTessellationBase, ctx, inst);
        case IrOpcode::GetTessellationAttribute: return Invoke(EmitGetTessellationAttribute, ctx, inst);
        case IrOpcode::SetTessellationAttribute: return Invoke(EmitSetTessellationAttribute, ctx, inst);
        case IrOpcode::GetBuiltin: return Invoke(EmitGetBuiltin, ctx, inst);
        case IrOpcode::GetThreadBitScalarRegister: return Invoke(EmitGetThreadBitScalarRegister, ctx, inst);
        case IrOpcode::SetThreadBitScalarRegister: return Invoke(EmitSetThreadBitScalarRegister, ctx, inst);
        case IrOpcode::GetScalarMaskTag: return Invoke(EmitGetScalarMaskTag, ctx, inst);
        case IrOpcode::SetScalarMaskTag: return Invoke(EmitSetScalarMaskTag, ctx, inst);
        case IrOpcode::GetScalarRegister: return Invoke(EmitGetScalarRegister, ctx, inst);
        case IrOpcode::SetScalarRegister: return Invoke(EmitSetScalarRegister, ctx, inst);
        case IrOpcode::GetVectorRegister: return Invoke(EmitGetVectorRegister, ctx, inst);
        case IrOpcode::SetVectorRegister: return Invoke(EmitSetVectorRegister, ctx, inst);
        case IrOpcode::LoadVectorWindow: return Invoke(EmitLoadVectorWindow, ctx, inst);
        case IrOpcode::StoreVectorWindow: return Invoke(EmitStoreVectorWindow, ctx, inst);
        case IrOpcode::LoadSplitState: return Invoke(EmitLoadSplitState, ctx, inst);
        case IrOpcode::StoreSplitState: return Invoke(EmitStoreSplitState, ctx, inst);
        case IrOpcode::GetGotoVariable: return Invoke(EmitGetGotoVariable, ctx, inst);
        case IrOpcode::SetGotoVariable: return Invoke(EmitSetGotoVariable, ctx, inst);
        case IrOpcode::GetScc: return Invoke(EmitGetScc, ctx, inst);
        case IrOpcode::SetScc: return Invoke(EmitSetScc, ctx, inst);
        case IrOpcode::GetExec: return Invoke(EmitGetExec, ctx, inst);
        case IrOpcode::SetExec: return Invoke(EmitSetExec, ctx, inst);
        case IrOpcode::GetExecLo: return Invoke(EmitGetExecLo, ctx, inst);
        case IrOpcode::SetExecLo: return Invoke(EmitSetExecLo, ctx, inst);
        case IrOpcode::GetExecHi: return Invoke(EmitGetExecHi, ctx, inst);
        case IrOpcode::SetExecHi: return Invoke(EmitSetExecHi, ctx, inst);
        case IrOpcode::GetVcc: return Invoke(EmitGetVcc, ctx, inst);
        case IrOpcode::SetVcc: return Invoke(EmitSetVcc, ctx, inst);
        case IrOpcode::GetVccLo: return Invoke(EmitGetVccLo, ctx, inst);
        case IrOpcode::SetVccLo: return Invoke(EmitSetVccLo, ctx, inst);
        case IrOpcode::GetVccHi: return Invoke(EmitGetVccHi, ctx, inst);
        case IrOpcode::SetVccHi: return Invoke(EmitSetVccHi, ctx, inst);
        case IrOpcode::GetM0: return Invoke(EmitGetM0, ctx, inst);
        case IrOpcode::SetM0: return Invoke(EmitSetM0, ctx, inst);
        case IrOpcode::UndefU1: return Invoke(EmitUndefU1, ctx, inst);
        case IrOpcode::UndefU8: return Invoke(EmitUndefU8, ctx, inst);
        case IrOpcode::UndefU16: return Invoke(EmitUndefU16, ctx, inst);
        case IrOpcode::UndefU32: return Invoke(EmitUndefU32, ctx, inst);
        case IrOpcode::UndefU64: return Invoke(EmitUndefU64, ctx, inst);
        case IrOpcode::BitCastU16F16:
        case IrOpcode::BitCastF16U16:
        case IrOpcode::ConvertU32U16:
        case IrOpcode::ConvertU32U8:
            ctx.Define(inst, ctx.Arg(inst, 0));
            return;
        case IrOpcode::BitCastU32F32: return Invoke(EmitBitCastU32F32, ctx, inst);
        case IrOpcode::BitCastF32U32: return Invoke(EmitBitCastF32U32, ctx, inst);
        case IrOpcode::ConvertU16U32: {
            const IrValue* src = inst.Argument(0)->Resolve();
            if (src->Opcode() == IrOpcode::BitFieldUExtract && src->ArgumentCount() >= 3u && src->Argument(2)->Resolve()->HasImmediate() && src->Argument(2)->Resolve()->ImmediateU32() <= 16u) {
                ctx.Define(inst, ctx.Arg(inst, 0));
                return;
            }
            return Invoke(EmitConvertU16U32, ctx, inst);
        }
        case IrOpcode::ConvertU8U32: {
            const IrValue* src = inst.Argument(0)->Resolve();
            if (src->Opcode() == IrOpcode::BitFieldUExtract && src->ArgumentCount() >= 3u && src->Argument(2)->Resolve()->HasImmediate() && src->Argument(2)->Resolve()->ImmediateU32() <= 8u) {
                ctx.Define(inst, ctx.Arg(inst, 0));
                return;
            }
            return Invoke(EmitConvertU8U32, ctx, inst);
        }
        case IrOpcode::ConvertF32F16: return Invoke(EmitConvertF32F16, ctx, inst);
        case IrOpcode::ConvertF16F32: return Invoke(EmitConvertF16F32, ctx, inst);
        case IrOpcode::ConvertS32F32: return Invoke(EmitConvertS32F32, ctx, inst);
        case IrOpcode::ConvertU32F32: return Invoke(EmitConvertU32F32, ctx, inst);
        case IrOpcode::ConvertF32S32: return Invoke(EmitConvertF32S32, ctx, inst);
        case IrOpcode::ConvertF32U32: return Invoke(EmitConvertF32U32, ctx, inst);
        case IrOpcode::CompositeConstructU64: return Invoke(EmitCompositeConstructU64, ctx, inst);
        case IrOpcode::CompositeConstructU32x2: return Invoke(EmitCompositeConstructU32x2, ctx, inst);
        case IrOpcode::CompositeConstructU32x3: return Invoke(EmitCompositeConstructU32x3, ctx, inst);
        case IrOpcode::CompositeConstructF32x2: return Invoke(EmitCompositeConstructF32x2, ctx, inst);
        case IrOpcode::CompositeConstructU32x4: return Invoke(EmitCompositeConstructU32x4, ctx, inst);
        case IrOpcode::CompositeExtractU64: return Invoke(EmitCompositeExtractU64, ctx, inst);
        case IrOpcode::CompositeExtractU32x2: return Invoke(EmitCompositeExtractU32x2, ctx, inst);
        case IrOpcode::CompositeExtractU32x3: return Invoke(EmitCompositeExtractU32x3, ctx, inst);
        case IrOpcode::CompositeExtractU32x4: return Invoke(EmitCompositeExtractU32x4, ctx, inst);
        case IrOpcode::PackHalf2x16: return Invoke(EmitPackHalf2x16Value, ctx, inst);
        case IrOpcode::PackFloat2x16Rtz: return Invoke(EmitPackFloat2x16Rtz, ctx, inst);
        case IrOpcode::FPAdd16x2: return Invoke(EmitFPAdd16x2, ctx, inst);
        case IrOpcode::FPMul16x2: return Invoke(EmitFPMul16x2, ctx, inst);
        case IrOpcode::FPFma16x2: return Invoke(EmitFPFma16x2, ctx, inst);
        case IrOpcode::SplatLowU16x2: return Invoke(EmitSplatLowU16x2, ctx, inst);
        case IrOpcode::IAdd16x2: return Invoke(EmitIAdd16x2, ctx, inst);
        case IrOpcode::ISub16x2: return Invoke(EmitISub16x2, ctx, inst);
        case IrOpcode::IMul16x2: return Invoke(EmitIMul16x2, ctx, inst);
        case IrOpcode::ShiftLeftLogical16x2: return Invoke(EmitShiftLeftLogical16x2, ctx, inst);
        case IrOpcode::ShiftRightLogical16x2: return Invoke(EmitShiftRightLogical16x2, ctx, inst);
        case IrOpcode::ShiftRightArithmetic16x2: return Invoke(EmitShiftRightArithmetic16x2, ctx, inst);
        case IrOpcode::SMin16x2: return Invoke(EmitSMin16x2, ctx, inst);
        case IrOpcode::SMax16x2: return Invoke(EmitSMax16x2, ctx, inst);
        case IrOpcode::UMin16x2: return Invoke(EmitUMin16x2, ctx, inst);
        case IrOpcode::UMax16x2: return Invoke(EmitUMax16x2, ctx, inst);
        case IrOpcode::FPAbs32: return Invoke(EmitFPAbs32, ctx, inst);
        case IrOpcode::FPNeg32: return Invoke(EmitFPNeg32, ctx, inst);
        case IrOpcode::FPSaturate32: return Invoke(EmitFPSaturate32, ctx, inst);
        case IrOpcode::BitFieldInsert: return Invoke(EmitBitFieldInsert, ctx, inst);
        case IrOpcode::BitFieldUExtract: return Invoke(EmitBitFieldUExtract, ctx, inst);
        case IrOpcode::BitFieldSExtract: return Invoke(EmitBitFieldSExtract, ctx, inst);
        case IrOpcode::DppMoveU32: return Invoke(EmitDppMoveU32, ctx, inst);
        case IrOpcode::DppUpdateU32: return Invoke(EmitDppUpdateU32, ctx, inst);
        case IrOpcode::WqmU64: return Invoke(EmitWqmU64, ctx, inst);
        case IrOpcode::SelectU1: return Invoke(EmitSelectU1, ctx, inst);
        case IrOpcode::SelectF32: return Invoke(EmitSelectF32, ctx, inst);
        case IrOpcode::IAdd64: return Invoke(EmitIAdd64, ctx, inst);
        case IrOpcode::IAddCarry32: return Invoke(EmitIAddCarry32, ctx, inst);
        case IrOpcode::ISub64: return Invoke(EmitISub64, ctx, inst);
        case IrOpcode::IMul64: return Invoke(EmitIMul64, ctx, inst);
        case IrOpcode::UDiv32: return Invoke(EmitUDiv32, ctx, inst);
        case IrOpcode::SMulHi: return Invoke(EmitSMulHi, ctx, inst);
        case IrOpcode::UMulHi: return Invoke(EmitUMulHi, ctx, inst);
        case IrOpcode::IAbs32: return Invoke(EmitIAbs32, ctx, inst);
        case IrOpcode::ShiftLeftLogical32: return Invoke(EmitShiftLeftLogical32, ctx, inst);
        case IrOpcode::ShiftLeftLogical64: return Invoke(EmitShiftLeftLogical64, ctx, inst);
        case IrOpcode::ShiftRightLogical32: return Invoke(EmitShiftRightLogical32, ctx, inst);
        case IrOpcode::ShiftRightLogical64: return Invoke(EmitShiftRightLogical64, ctx, inst);
        case IrOpcode::ShiftRightArithmetic32: return Invoke(EmitShiftRightArithmetic32, ctx, inst);
        case IrOpcode::ShiftRightArithmetic64: return Invoke(EmitShiftRightArithmetic64, ctx, inst);
        case IrOpcode::BitwiseAnd32: return Invoke(EmitBitwiseAnd32, ctx, inst);
        case IrOpcode::BitwiseAnd64: return Invoke(EmitBitwiseAnd64, ctx, inst);
        case IrOpcode::BitwiseOr32: return Invoke(EmitBitwiseOr32, ctx, inst);
        case IrOpcode::BitwiseXor32: return Invoke(EmitBitwiseXor32, ctx, inst);
        case IrOpcode::BitwiseNot32: return Invoke(EmitBitwiseNot32, ctx, inst);
        case IrOpcode::BitReverse32: return Invoke(EmitBitReverse32, ctx, inst);
        case IrOpcode::BitCount32: return Invoke(EmitBitCount32, ctx, inst);
        case IrOpcode::BitCount64: return Invoke(EmitBitCount64, ctx, inst);
        case IrOpcode::FindUMsb32: return Invoke(EmitFindUMsb32, ctx, inst);
        case IrOpcode::FindUMsb64: return Invoke(EmitFindUMsb64, ctx, inst);
        case IrOpcode::FindILsb32: return Invoke(EmitFindILsb32, ctx, inst);
        case IrOpcode::SMin32: return Invoke(EmitSMin32, ctx, inst);
        case IrOpcode::UMin32: return Invoke(EmitUMin32, ctx, inst);
        case IrOpcode::SMax32: return Invoke(EmitSMax32, ctx, inst);
        case IrOpcode::UMax32: return Invoke(EmitUMax32, ctx, inst);
        case IrOpcode::SMinTri32: return Invoke(EmitSMinTri32, ctx, inst);
        case IrOpcode::UMinTri32: return Invoke(EmitUMinTri32, ctx, inst);
        case IrOpcode::SMaxTri32: return Invoke(EmitSMaxTri32, ctx, inst);
        case IrOpcode::UMaxTri32: return Invoke(EmitUMaxTri32, ctx, inst);
        case IrOpcode::SMedTri32: return Invoke(EmitSMedTri32, ctx, inst);
        case IrOpcode::UMedTri32: return Invoke(EmitUMedTri32, ctx, inst);
        case IrOpcode::SLessThan32: return Invoke(EmitSLessThan32, ctx, inst);
        case IrOpcode::SLessThan64: return Invoke(EmitSLessThan64, ctx, inst);
        case IrOpcode::ULessThan32: return Invoke(EmitULessThan32, ctx, inst);
        case IrOpcode::ULessThan64: return Invoke(EmitULessThan64, ctx, inst);
        case IrOpcode::IEqual32: return Invoke(EmitIEqual32, ctx, inst);
        case IrOpcode::IEqual64: return Invoke(EmitIEqual64, ctx, inst);
        case IrOpcode::SLessThanEqual32: return Invoke(EmitSLessThanEqual32, ctx, inst);
        case IrOpcode::ULessThanEqual32: return Invoke(EmitULessThanEqual32, ctx, inst);
        case IrOpcode::SGreaterThan32: return Invoke(EmitSGreaterThan32, ctx, inst);
        case IrOpcode::UGreaterThan32: return Invoke(EmitSampleNanQuery, ctx, inst);
        case IrOpcode::UGreaterThan64: return Invoke(EmitUGreaterThan64, ctx, inst);
        case IrOpcode::INotEqual32: return Invoke(EmitINotEqual32, ctx, inst);
        case IrOpcode::INotEqual64: return Invoke(EmitINotEqual64, ctx, inst);
        case IrOpcode::SGreaterThanEqual32: return Invoke(EmitSGreaterThanEqual32, ctx, inst);
        case IrOpcode::UGreaterThanEqual32: return Invoke(EmitUGreaterThanEqual32, ctx, inst);
        case IrOpcode::LogicalOr: return Invoke(EmitLogicalOr, ctx, inst);
        case IrOpcode::LogicalAnd: return Invoke(EmitLogicalAnd, ctx, inst);
        case IrOpcode::LogicalXor: return Invoke(EmitLogicalXor, ctx, inst);
        case IrOpcode::LogicalNot: return Invoke(EmitLogicalNot, ctx, inst);
        case IrOpcode::FPOrdEqual32: return Invoke(EmitFPOrdEqual32, ctx, inst);
        case IrOpcode::FPUnordEqual32: return Invoke(EmitFPUnordEqual32, ctx, inst);
        case IrOpcode::FPOrdNotEqual32: return Invoke(EmitFPOrdNotEqual32, ctx, inst);
        case IrOpcode::FPUnordNotEqual32: return Invoke(EmitFPUnordNotEqual32, ctx, inst);
        case IrOpcode::FPOrdLessThan32: return Invoke(EmitFPOrdLessThan32, ctx, inst);
        case IrOpcode::FPUnordLessThan32: return Invoke(EmitFPUnordLessThan32, ctx, inst);
        case IrOpcode::FPOrdGreaterThan32: return Invoke(EmitFPOrdGreaterThan32, ctx, inst);
        case IrOpcode::FPUnordGreaterThan32: return Invoke(EmitFPUnordGreaterThan32, ctx, inst);
        case IrOpcode::FPOrdLessThanEqual32: return Invoke(EmitFPOrdLessThanEqual32, ctx, inst);
        case IrOpcode::FPUnordLessThanEqual32: return Invoke(EmitFPUnordLessThanEqual32, ctx, inst);
        case IrOpcode::FPOrdGreaterThanEqual32: return Invoke(EmitFPOrdGreaterThanEqual32, ctx, inst);
        case IrOpcode::FPUnordGreaterThanEqual32: return Invoke(EmitFPUnordGreaterThanEqual32, ctx, inst);
        case IrOpcode::FPIsNan32: return Invoke(EmitSampleNanQuery, ctx, inst);
        case IrOpcode::FPCmpClass32: return Invoke(EmitFPCmpClass32, ctx, inst);
        case IrOpcode::FPAdd32: return Invoke(EmitFPAdd32, ctx, inst);
        case IrOpcode::FPSub32: return Invoke(EmitFPSub32, ctx, inst);
        case IrOpcode::FPFma32: return Invoke(EmitFPFma32, ctx, inst);
        case IrOpcode::FPMad32: return Invoke(EmitFPMad32, ctx, inst);
        case IrOpcode::FPMul32: return Invoke(EmitFPMul32, ctx, inst);
        case IrOpcode::FPMin32: return Invoke(EmitFPMin32, ctx, inst);
        case IrOpcode::FPMax32: return Invoke(EmitFPMax32, ctx, inst);
        case IrOpcode::FPMinTri32: return Invoke(EmitFPMinTri32, ctx, inst);
        case IrOpcode::FPMaxTri32: return Invoke(EmitFPMaxTri32, ctx, inst);
        case IrOpcode::FPMedTri32: return Invoke(EmitFPMedTri32, ctx, inst);
        case IrOpcode::FPRecip32: return Invoke(EmitFPRecip32, ctx, inst);
        case IrOpcode::FPRecipIFlag32: return Invoke(EmitFPRecipIFlag32, ctx, inst);
        case IrOpcode::FPRecipSqrt32: return Invoke(EmitFPRecipSqrt32, ctx, inst);
        case IrOpcode::FPSqrt: return Invoke(EmitFPSqrt, ctx, inst);
        case IrOpcode::FPSin: return Invoke(EmitFPSin, ctx, inst);
        case IrOpcode::FPCos: return Invoke(EmitFPCos, ctx, inst);
        case IrOpcode::FPExp2: return Invoke(EmitFPExp2, ctx, inst);
        case IrOpcode::FPLog2: return Invoke(EmitFPLog2, ctx, inst);
        case IrOpcode::FPRoundEven32: return Invoke(EmitFPRoundEven32, ctx, inst);
        case IrOpcode::FPFloor32: return Invoke(EmitFPFloor32, ctx, inst);
        case IrOpcode::FPCeil32: return Invoke(EmitFPCeil32, ctx, inst);
        case IrOpcode::FPTrunc32: return Invoke(EmitFPTrunc32, ctx, inst);
        case IrOpcode::FPFract32: return Invoke(EmitFPFract32, ctx, inst);
        case IrOpcode::FPAdd64: return Invoke(EmitFPAdd64, ctx, inst);
        case IrOpcode::FPMul64: return Invoke(EmitFPMul64, ctx, inst);
        case IrOpcode::FPAddRound64: return Invoke(EmitFPAddRound64, ctx, inst);
        case IrOpcode::FPMulRound64: return Invoke(EmitFPMulRound64, ctx, inst);
        case IrOpcode::FPFma64: return Invoke(EmitFPFma64, ctx, inst);
        case IrOpcode::FPFmaRound64: return Invoke(EmitFPFmaRound64, ctx, inst);
        case IrOpcode::FPFmaScaleRound64: return Invoke(EmitFPFmaScaleRound64, ctx, inst);
        case IrOpcode::FPFmaScale64: return Invoke(EmitFPFmaScale64, ctx, inst);
        case IrOpcode::FPFmaScale32: return Invoke(EmitFPFmaScale32, ctx, inst);
        case IrOpcode::FPMin64: return Invoke(EmitFPMin64, ctx, inst);
        case IrOpcode::FPMax64: return Invoke(EmitFPMax64, ctx, inst);
        case IrOpcode::FPSaturate64: return Invoke(EmitFPSaturate64, ctx, inst);
        case IrOpcode::FPLdexp64: return Invoke(EmitFPLdexp64, ctx, inst);
        case IrOpcode::FPRoundEven64: return Invoke(EmitFPRoundEven64, ctx, inst);
        case IrOpcode::FPFloor64: return Invoke(EmitFPFloor64, ctx, inst);
        case IrOpcode::FPCeil64: return Invoke(EmitFPCeil64, ctx, inst);
        case IrOpcode::FPTrunc64: return Invoke(EmitFPTrunc64, ctx, inst);
        case IrOpcode::FPFract64: return Invoke(EmitFPFract64, ctx, inst);
        case IrOpcode::FPFrexpMant64: return Invoke(EmitFPFrexpMant64, ctx, inst);
        case IrOpcode::FPFrexpExp64: return Invoke(EmitFPFrexpExp64, ctx, inst);
        case IrOpcode::FPRcp64: return Invoke(EmitFPRcp64, ctx, inst);
        case IrOpcode::FPRsq64: return Invoke(EmitFPRsq64, ctx, inst);
        case IrOpcode::FPSqrt64: return Invoke(EmitFPSqrt64, ctx, inst);
        case IrOpcode::FPTrigPreop64: return Invoke(EmitFPTrigPreop64, ctx, inst);
        case IrOpcode::FPDot2F32F16: return Invoke(EmitFPDot2F32F16, ctx, inst);
        case IrOpcode::FPInterpolateF32: return Invoke(EmitFPInterpolateF32, ctx, inst);
        case IrOpcode::FPInterpolateF16: return Invoke(EmitFPInterpolateF16, ctx, inst);
        case IrOpcode::ConvertF32F64: return Invoke(EmitConvertF32F64, ctx, inst);
        case IrOpcode::ConvertF64F32: return Invoke(EmitConvertF64F32, ctx, inst);
        case IrOpcode::ConvertF64S32: return Invoke(EmitConvertF64S32, ctx, inst);
        case IrOpcode::ConvertF64U32: return Invoke(EmitConvertF64U32, ctx, inst);
        case IrOpcode::ConvertS32F64: return Invoke(EmitConvertS32F64, ctx, inst);
        case IrOpcode::ConvertU32F64: return Invoke(EmitConvertU32F64, ctx, inst);
        case IrOpcode::LaneId: return Invoke(EmitLaneId, ctx, inst);
        case IrOpcode::WriteLane: return Invoke(EmitWriteLane, ctx, inst);
        case IrOpcode::Permlane16U32: return Invoke(EmitPermlane16U32, ctx, inst);
        case IrOpcode::BpermuteU32: return Invoke(EmitBpermuteU32, ctx, inst);
        case IrOpcode::PermuteU32: return Invoke(EmitPermuteU32, ctx, inst);
        case IrOpcode::HalfSwapU32: return Invoke(EmitHalfSwapU32, ctx, inst);
        case IrOpcode::GetSrtResource: return Invoke(EmitGetSrtResource, ctx, inst);
        case IrOpcode::GetBufferResource: return Invoke(EmitGetBufferResource, ctx, inst);
        case IrOpcode::GetAddressResource: return Invoke(EmitGetAddressResource, ctx, inst);
        case IrOpcode::GetScratchResource: return Invoke(EmitGetScratchResource, ctx, inst);
        case IrOpcode::GetImageResource: return Invoke(EmitGetImageResource, ctx, inst);
        case IrOpcode::GetSamplerResource: return Invoke(EmitGetSamplerResource, ctx, inst);
        case IrOpcode::MakeImageAddress: return Invoke(EmitMakeImageAddress, ctx, inst);
        case IrOpcode::ReadConst: return Invoke(EmitReadConst, ctx, inst);
        case IrOpcode::ReadConstBuffer: return Invoke(EmitReadConstBuffer, ctx, inst);
        case IrOpcode::LoadAddressU8: return Invoke(EmitLoadAddressU8, ctx, inst);
        case IrOpcode::LoadAddressU16: return Invoke(EmitLoadAddressU16, ctx, inst);
        case IrOpcode::LoadAddressU32: return Invoke(EmitLoadAddressU32, ctx, inst);
        case IrOpcode::LoadAddressU32x2: return Invoke(EmitLoadAddressU32x2, ctx, inst);
        case IrOpcode::LoadAddressU32x3: return Invoke(EmitLoadAddressU32x3, ctx, inst);
        case IrOpcode::LoadAddressU32x4: return Invoke(EmitLoadAddressU32x4, ctx, inst);
        case IrOpcode::StoreAddressU8: return Invoke(EmitStoreAddressU8, ctx, inst);
        case IrOpcode::StoreAddressU16: return Invoke(EmitStoreAddressU16, ctx, inst);
        case IrOpcode::StoreAddressU32: return Invoke(EmitStoreAddressU32, ctx, inst);
        case IrOpcode::StoreAddressU32x2: return Invoke(EmitStoreAddressU32x2, ctx, inst);
        case IrOpcode::StoreAddressU32x3: return Invoke(EmitStoreAddressU32x3, ctx, inst);
        case IrOpcode::StoreAddressU32x4: return Invoke(EmitStoreAddressU32x4, ctx, inst);
        case IrOpcode::AddressAtomicSwap32: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicCmpSwap32: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicIAdd32: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicISub32: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicSMin32: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicUMin32: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicSMax32: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicUMax32: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicAnd32: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicOr32: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicXor32: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicInc32: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicDec32: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicUSubSat32: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicSwap64: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicCmpSwap64: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicIAdd64: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicISub64: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicSMin64: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicUMin64: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicSMax64: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicUMax64: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicAnd64: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicOr64: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicXor64: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicFCmpSwap32: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicFMin32: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicFMax32: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicFCmpSwap64: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicFMin64: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicFMax64: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicInc64: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::AddressAtomicDec64: return Invoke(EmitAddressAtomic, ctx, inst);
        case IrOpcode::LoadBufferU8: return Invoke(EmitLoadBufferU8, ctx, inst);
        case IrOpcode::LoadBufferU16: return Invoke(EmitLoadBufferU16, ctx, inst);
        case IrOpcode::LoadBufferU32: return Invoke(EmitLoadBufferU32, ctx, inst);
        case IrOpcode::LoadBufferU32x2: return Invoke(EmitLoadBufferU32x2, ctx, inst);
        case IrOpcode::LoadBufferU32x3: return Invoke(EmitLoadBufferU32x3, ctx, inst);
        case IrOpcode::LoadBufferU32x4: return Invoke(EmitLoadBufferU32x4, ctx, inst);
        case IrOpcode::StoreBufferU8: return Invoke(EmitStoreBufferU8, ctx, inst);
        case IrOpcode::StoreBufferU16: return Invoke(EmitStoreBufferU16, ctx, inst);
        case IrOpcode::StoreBufferU32: return Invoke(EmitStoreBufferU32, ctx, inst);
        case IrOpcode::StoreBufferU32x2: return Invoke(EmitStoreBufferU32x2, ctx, inst);
        case IrOpcode::StoreBufferU32x3: return Invoke(EmitStoreBufferU32x3, ctx, inst);
        case IrOpcode::StoreBufferU32x4: return Invoke(EmitStoreBufferU32x4, ctx, inst);
        case IrOpcode::BufferAtomicSwap32: return Invoke(EmitBufferAtomicSwap32, ctx, inst);
        case IrOpcode::BufferAtomicCmpSwap32: return Invoke(EmitBufferAtomicCmpSwap32, ctx, inst);
        case IrOpcode::BufferAtomicSwap64: return Invoke(EmitBufferAtomicSwap64, ctx, inst);
        case IrOpcode::BufferAtomicIAdd32: return Invoke(EmitBufferAtomicIAdd32, ctx, inst);
        case IrOpcode::BufferAtomicISub32: return Invoke(EmitBufferAtomicISub32, ctx, inst);
        case IrOpcode::BufferAtomicSMin32: return Invoke(EmitBufferAtomicSMin32, ctx, inst);
        case IrOpcode::BufferAtomicUMin32: return Invoke(EmitBufferAtomicUMin32, ctx, inst);
        case IrOpcode::BufferAtomicSMax32: return Invoke(EmitBufferAtomicSMax32, ctx, inst);
        case IrOpcode::BufferAtomicUMax32: return Invoke(EmitBufferAtomicUMax32, ctx, inst);
        case IrOpcode::BufferAtomicAnd32: return Invoke(EmitBufferAtomicAnd32, ctx, inst);
        case IrOpcode::BufferAtomicOr32: return Invoke(EmitBufferAtomicOr32, ctx, inst);
        case IrOpcode::BufferAtomicOr64: return Invoke(EmitBufferAtomicOr64, ctx, inst);
        case IrOpcode::BufferAtomicInc32: return Invoke(EmitBufferAtomicInc32, ctx, inst);
        case IrOpcode::BufferAtomicDec32: return Invoke(EmitBufferAtomicDec32, ctx, inst);
        case IrOpcode::BufferAtomicUSubSat32: return Invoke(EmitBufferAtomicUSubSat32, ctx, inst);
        case IrOpcode::BufferAtomicIAdd64: return Invoke(EmitBufferAtomicIAdd64, ctx, inst);
        case IrOpcode::BufferAtomicISub64: return Invoke(EmitBufferAtomicISub64, ctx, inst);
        case IrOpcode::BufferAtomicSMin64: return Invoke(EmitBufferAtomicSMin64, ctx, inst);
        case IrOpcode::BufferAtomicUMin64: return Invoke(EmitBufferAtomicUMin64, ctx, inst);
        case IrOpcode::BufferAtomicSMax64: return Invoke(EmitBufferAtomicSMax64, ctx, inst);
        case IrOpcode::BufferAtomicUMax64: return Invoke(EmitBufferAtomicUMax64, ctx, inst);
        case IrOpcode::BufferAtomicAnd64: return Invoke(EmitBufferAtomicAnd64, ctx, inst);
        case IrOpcode::BufferAtomicXor64: return Invoke(EmitBufferAtomicXor64, ctx, inst);
        case IrOpcode::BufferAtomicCmpSwap64: return Invoke(EmitBufferAtomicCmpSwap64, ctx, inst);
        case IrOpcode::BufferAtomicFCmpSwap32: return Invoke(EmitBufferAtomicFCmpSwap32, ctx, inst);
        case IrOpcode::BufferAtomicFCmpSwap64: return Invoke(EmitBufferAtomicFCmpSwap64, ctx, inst);
        case IrOpcode::BufferAtomicFMin64: return Invoke(EmitBufferAtomicFMin64, ctx, inst);
        case IrOpcode::BufferAtomicFMax64: return Invoke(EmitBufferAtomicFMax64, ctx, inst);
        case IrOpcode::BufferAtomicInc64: return Invoke(EmitBufferAtomicInc64, ctx, inst);
        case IrOpcode::BufferAtomicDec64: return Invoke(EmitBufferAtomicDec64, ctx, inst);
        case IrOpcode::BufferAtomicXor32: return Invoke(EmitBufferAtomicXor32, ctx, inst);
        case IrOpcode::BufferAtomicFMin32: return Invoke(EmitBufferAtomicFMin32, ctx, inst);
        case IrOpcode::BufferAtomicFMax32: return Invoke(EmitBufferAtomicFMax32, ctx, inst);
        case IrOpcode::LoadSharedU8: return Invoke(EmitLoadSharedU8, ctx, inst);
        case IrOpcode::LoadSharedU16: return Invoke(EmitLoadSharedU16, ctx, inst);
        case IrOpcode::LoadSharedU32: return Invoke(EmitLoadSharedU32, ctx, inst);
        case IrOpcode::LoadSharedU32x2: return Invoke(EmitLoadSharedU32x2, ctx, inst);
        case IrOpcode::LoadSharedU32x3: return Invoke(EmitLoadSharedU32x3, ctx, inst);
        case IrOpcode::LoadSharedU32x4: return Invoke(EmitLoadSharedU32x4, ctx, inst);
        case IrOpcode::WriteSharedU8: return Invoke(EmitWriteSharedU8, ctx, inst);
        case IrOpcode::WriteSharedU16: return Invoke(EmitWriteSharedU16, ctx, inst);
        case IrOpcode::WriteSharedU32: return Invoke(EmitWriteSharedU32, ctx, inst);
        case IrOpcode::WriteSharedU32x2: return Invoke(EmitWriteSharedU32x2, ctx, inst);
        case IrOpcode::WriteSharedU32x3: return Invoke(EmitWriteSharedU32x3, ctx, inst);
        case IrOpcode::WriteSharedU32x4: return Invoke(EmitWriteSharedU32x4, ctx, inst);
        case IrOpcode::SharedAtomicFMin32: return InvokeSharedAtomic(EmitSharedAtomicFMin32, ctx, inst);
        case IrOpcode::SharedAtomicFMax32: return InvokeSharedAtomic(EmitSharedAtomicFMax32, ctx, inst);
        case IrOpcode::SharedAtomicSwap32: return InvokeSharedAtomic(EmitSharedAtomicSwap32, ctx, inst);
        case IrOpcode::SharedAtomicIAdd32: return InvokeSharedAtomic(EmitSharedAtomicIAdd32, ctx, inst);
        case IrOpcode::SharedAtomicISub32: return InvokeSharedAtomic(EmitSharedAtomicISub32, ctx, inst);
        case IrOpcode::SharedAtomicInc32: return InvokeSharedAtomic(EmitSharedAtomicInc32, ctx, inst);
        case IrOpcode::SharedAtomicDec32: return InvokeSharedAtomic(EmitSharedAtomicDec32, ctx, inst);
        case IrOpcode::SharedAtomicSMin32: return InvokeSharedAtomic(EmitSharedAtomicSMin32, ctx, inst);
        case IrOpcode::SharedAtomicUMin32: return InvokeSharedAtomic(EmitSharedAtomicUMin32, ctx, inst);
        case IrOpcode::SharedAtomicSMax32: return InvokeSharedAtomic(EmitSharedAtomicSMax32, ctx, inst);
        case IrOpcode::SharedAtomicUMax32: return InvokeSharedAtomic(EmitSharedAtomicUMax32, ctx, inst);
        case IrOpcode::SharedAtomicAnd32: return InvokeSharedAtomic(EmitSharedAtomicAnd32, ctx, inst);
        case IrOpcode::SharedAtomicOr32: return InvokeSharedAtomic(EmitSharedAtomicOr32, ctx, inst);
        case IrOpcode::SharedAtomicXor32: return InvokeSharedAtomic(EmitSharedAtomicXor32, ctx, inst);
        case IrOpcode::SharedAtomicRsub32: return InvokeSharedAtomic(EmitSharedAtomicRsub32, ctx, inst);
        case IrOpcode::SharedAtomicFAdd32: return InvokeSharedAtomic(EmitSharedAtomicFAdd32, ctx, inst);
        case IrOpcode::SharedAtomicCmpst32: return InvokeSharedAtomic(EmitSharedAtomicCmpst32, ctx, inst);
        case IrOpcode::SharedAtomicCmpstF32: return InvokeSharedAtomic(EmitSharedAtomicCmpstF32, ctx, inst);
        case IrOpcode::SharedAtomicMskor32: return InvokeSharedAtomic(EmitSharedAtomicMskor32, ctx, inst);
        case IrOpcode::SharedAtomicWrap32: return InvokeSharedAtomic(EmitSharedAtomicWrap32, ctx, inst);
        case IrOpcode::SharedAtomicSwap64: return InvokeSharedAtomic(EmitSharedAtomicSwap64, ctx, inst);
        case IrOpcode::SharedAtomicIAdd64: return InvokeSharedAtomic(EmitSharedAtomicIAdd64, ctx, inst);
        case IrOpcode::SharedAtomicISub64: return InvokeSharedAtomic(EmitSharedAtomicISub64, ctx, inst);
        case IrOpcode::SharedAtomicRsub64: return InvokeSharedAtomic(EmitSharedAtomicRsub64, ctx, inst);
        case IrOpcode::SharedAtomicInc64: return InvokeSharedAtomic(EmitSharedAtomicInc64, ctx, inst);
        case IrOpcode::SharedAtomicDec64: return InvokeSharedAtomic(EmitSharedAtomicDec64, ctx, inst);
        case IrOpcode::SharedAtomicSMin64: return InvokeSharedAtomic(EmitSharedAtomicSMin64, ctx, inst);
        case IrOpcode::SharedAtomicUMin64: return InvokeSharedAtomic(EmitSharedAtomicUMin64, ctx, inst);
        case IrOpcode::SharedAtomicSMax64: return InvokeSharedAtomic(EmitSharedAtomicSMax64, ctx, inst);
        case IrOpcode::SharedAtomicUMax64: return InvokeSharedAtomic(EmitSharedAtomicUMax64, ctx, inst);
        case IrOpcode::SharedAtomicAnd64: return InvokeSharedAtomic(EmitSharedAtomicAnd64, ctx, inst);
        case IrOpcode::SharedAtomicOr64: return InvokeSharedAtomic(EmitSharedAtomicOr64, ctx, inst);
        case IrOpcode::SharedAtomicXor64: return InvokeSharedAtomic(EmitSharedAtomicXor64, ctx, inst);
        case IrOpcode::SharedAtomicFMin64: return InvokeSharedAtomic(EmitSharedAtomicFMin64, ctx, inst);
        case IrOpcode::SharedAtomicFMax64: return InvokeSharedAtomic(EmitSharedAtomicFMax64, ctx, inst);
        case IrOpcode::SharedAtomicCmpst64: return InvokeSharedAtomic(EmitSharedAtomicCmpst64, ctx, inst);
        case IrOpcode::SharedAtomicCmpstF64: return InvokeSharedAtomic(EmitSharedAtomicCmpstF64, ctx, inst);
        case IrOpcode::SharedAtomicMskor64: return InvokeSharedAtomic(EmitSharedAtomicMskor64, ctx, inst);
        case IrOpcode::DataAppend: return Invoke(EmitDataAppend, ctx, inst);
        case IrOpcode::DataConsume: return Invoke(EmitDataConsume, ctx, inst);
        case IrOpcode::DataOrderedCount: return Invoke(EmitDataOrderedCount, ctx, inst);
        case IrOpcode::DataOrderedSwap: return Invoke(EmitDataOrderedSwap, ctx, inst);
        case IrOpcode::SwizzleU32: return Invoke(EmitSwizzleU32, ctx, inst);
        case IrOpcode::ImageQueryDimensions: return Invoke(EmitImageQueryDimensions, ctx, inst);
        case IrOpcode::ImageQueryLod: return Invoke(EmitImageQueryLod, ctx, inst);
        case IrOpcode::ImageRead: return Invoke(EmitImageRead, ctx, inst);
        case IrOpcode::ImageBvhIntersectRay: return Invoke(EmitImageBvhIntersectRay, ctx, inst);
        case IrOpcode::NanPropagateF32: return Invoke(EmitNanPropagateF32, ctx, inst);
        case IrOpcode::ImageWrite: return Invoke(EmitImageWrite, ctx, inst);
        case IrOpcode::ImageSampleRaw: return Invoke(EmitImageSampleRaw, ctx, inst);
        case IrOpcode::ImageGatherRaw: return Invoke(EmitImageGatherRaw, ctx, inst);
        case IrOpcode::ImageAtomicSwap32: return Invoke(EmitImageAtomicSwap32, ctx, inst);
        case IrOpcode::ImageAtomicIAdd32: return Invoke(EmitImageAtomicIAdd32, ctx, inst);
        case IrOpcode::ImageAtomicUMin32: return Invoke(EmitImageAtomicUMin32, ctx, inst);
        case IrOpcode::ImageAtomicUMax32: return Invoke(EmitImageAtomicUMax32, ctx, inst);
        case IrOpcode::ImageAtomicAnd32: return Invoke(EmitImageAtomicAnd32, ctx, inst);
        case IrOpcode::ImageAtomicOr32: return Invoke(EmitImageAtomicOr32, ctx, inst);
        case IrOpcode::ImageAtomicXor32: return Invoke(EmitImageAtomicXor32, ctx, inst);
        case IrOpcode::ImageAtomicCmpSwap32: return Invoke(EmitImageAtomicCmpSwap32, ctx, inst);
        case IrOpcode::ImageAtomicISub32: return Invoke(EmitImageAtomicISub32, ctx, inst);
        case IrOpcode::ImageAtomicSMin32: return Invoke(EmitImageAtomicSMin32, ctx, inst);
        case IrOpcode::ImageAtomicSMax32: return Invoke(EmitImageAtomicSMax32, ctx, inst);
        case IrOpcode::ImageAtomicInc32: return Invoke(EmitImageAtomicInc32, ctx, inst);
        case IrOpcode::ImageAtomicDec32: return Invoke(EmitImageAtomicDec32, ctx, inst);
        case IrOpcode::ImageAtomicFCmpSwap32: return Invoke(EmitImageAtomicFCmpSwap32, ctx, inst);
        case IrOpcode::ImageAtomicFMin32: return Invoke(EmitImageAtomicFMin32, ctx, inst);
        case IrOpcode::ImageAtomicFMax32: return Invoke(EmitImageAtomicFMax32, ctx, inst);
        case IrOpcode::ImageAtomicSwap64: return Invoke(EmitImageAtomicSwap64, ctx, inst);
        case IrOpcode::ImageAtomicIAdd64: return Invoke(EmitImageAtomicIAdd64, ctx, inst);
        case IrOpcode::ImageAtomicISub64: return Invoke(EmitImageAtomicISub64, ctx, inst);
        case IrOpcode::ImageAtomicUMin64: return Invoke(EmitImageAtomicUMin64, ctx, inst);
        case IrOpcode::ImageAtomicUMax64: return Invoke(EmitImageAtomicUMax64, ctx, inst);
        case IrOpcode::ImageAtomicSMin64: return Invoke(EmitImageAtomicSMin64, ctx, inst);
        case IrOpcode::ImageAtomicSMax64: return Invoke(EmitImageAtomicSMax64, ctx, inst);
        case IrOpcode::ImageAtomicAnd64: return Invoke(EmitImageAtomicAnd64, ctx, inst);
        case IrOpcode::ImageAtomicOr64: return Invoke(EmitImageAtomicOr64, ctx, inst);
        case IrOpcode::ImageAtomicXor64: return Invoke(EmitImageAtomicXor64, ctx, inst);
        case IrOpcode::ImageAtomicInc64: return Invoke(EmitImageAtomicInc64, ctx, inst);
        case IrOpcode::ImageAtomicDec64: return Invoke(EmitImageAtomicDec64, ctx, inst);
        case IrOpcode::ImageAtomicCmpSwap64: return Invoke(EmitImageAtomicCmpSwap64, ctx, inst);
        case IrOpcode::GetAttribute: return Invoke(EmitGetAttribute, ctx, inst);
        case IrOpcode::GetInterpolationParameter: return Invoke(EmitGetInterpolationParameter, ctx, inst);
        case IrOpcode::GetInterpolationParameterF16: return Invoke(EmitGetInterpolationParameterF16, ctx, inst);
        case IrOpcode::SetAttribute: return Invoke(EmitSetAttribute, ctx, inst);
        case IrOpcode::ControlNop: return Invoke(EmitControlNop, ctx, inst);
        case IrOpcode::Waitcnt: return Invoke(EmitWaitcnt, ctx, inst);
        case IrOpcode::Sendmsg: return Invoke(EmitSendmsg, ctx, inst);
        case IrOpcode::TtraceData: return Invoke(EmitTtraceData, ctx, inst);
        case IrOpcode::InstPrefetch: return Invoke(EmitInstPrefetch, ctx, inst);
        case IrOpcode::SelectU32: return Invoke(EmitDirectSelectU32, ctx, inst);
        default: ctx.Fail(inst, "has no direct SPIR-V emitter");
    }
}

void EmitStructuredInstruction(SpirvValueEmitContext& ctx, StructuredFunctionState& functionState, const IrValue& inst) {
    if (inst.Opcode() == IrOpcode::Phi) {
        const auto type = TypeId(ctx.state, inst.Type());
        if (type == 0 || inst.ArgumentCount() == 0) {
            ctx.Fail(inst, "has no native SPIR-V representation");
        }
        for (std::size_t index = 0; index < inst.ArgumentCount(); index++) {
            const IrBlock* predecessor = inst.PhiBlock(index);
            if (predecessor == nullptr || !ctx.state.labels.contains(predecessor)) {
                ctx.Fail(inst, "has a predecessor outside the structured function");
            }
        }
        functionState.deferredPhis.push_back({ctx.state.module.AddDeferredPhi(type, ctx.Result(inst), inst.ArgumentCount()), &inst, ctx.half});
        return;
    }
    EmitDirectInstruction(ctx, inst);
}

bool WritesGuestState(IrOpcode opcode) {
    if (opcode == IrOpcode::SetAttribute || opcode == IrOpcode::SetTessellationAttribute || opcode == IrOpcode::EmitVertex) return true;
    const auto shared = SharedAccessOf(opcode);
    const auto buffer = BufferAccessOf(opcode);
    const auto address = AddressOpcodeInfoOf(opcode).access;
    const auto image = ImageOpcodeInfoOf(opcode).access;
    return (shared != SharedAccess::None && shared != SharedAccess::Read) || buffer == BufferAccess::Write || buffer == BufferAccess::Atomic || address == AddressAccess::Write || address == AddressAccess::Atomic || image == ImageAccess::Write || image == ImageAccess::Atomic;
}

void EmitUnlessInvocationFaulted(SpirvValueEmitContext& ctx, StructuredFunctionState& functionState, const IrValue& inst) {
    auto& state = ctx.state;
    const bool returnsValue = inst.Type() != IrType::Void;
    const auto result = returnsValue ? ctx.Result(inst) : 0u;
    ctx.definitions.Erase(&inst);
    auto faulted = state.bdaFaultMasksWrites ? BdaInvocationFaulted(state) : 0u;
    if (state.endedWavesStay) {
        const auto ended = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, TypeBool(state), ended, state.endedWaveVariable);
        faulted = faulted == 0u ? ended : Binary(state, spv::OpLogicalOr, TypeBool(state), faulted, ended);
    }
    const auto body = state.module.AllocateId();
    const auto skip = state.module.AllocateId();
    const auto merge = state.module.AllocateId();
    state.module.AddFunction(spv::OpSelectionMerge, merge, spv::SelectionControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, faulted, skip, body);
    EmitLabel(state, body);
    {
        const NestedRegionGuard nested(state);
        EmitStructuredInstruction(ctx, functionState, inst);
    }
    const auto value = returnsValue ? ctx.Def(&inst) : 0u;
    const auto exit = state.currentLabel;
    state.module.AddFunction(spv::OpBranch, merge);
    EmitLabel(state, skip);
    state.module.AddFunction(spv::OpBranch, merge);
    EmitLabel(state, merge);
    if (!returnsValue) return;
    ctx.definitions.Erase(&inst);
    const auto type = TypeId(state, inst.Type());
    state.module.AddFunction(spv::OpPhi, type, result, value, exit, state.module.Constant(spv::OpConstantNull, type), skip);
    ctx.definitions.Emplace(&inst, result);
}

const IrValue* NanTestSource(const IrValue* test) {
    if (test->Flags<std::uint64_t>() != 0u || test->Opcode() != IrOpcode::UGreaterThan32) return nullptr;
    const auto* limit = test->Argument(1)->Resolve();
    if (!limit->HasImmediate() || limit->ImmediateU32() != 0x7f800000u) return nullptr;
    const auto* magnitude = test->Argument(0)->Resolve();
    if (magnitude->Opcode() != IrOpcode::BitwiseAnd32 || magnitude->Flags<std::uint64_t>() != 0u) return nullptr;
    for (std::size_t index = 0u; index < 2u; ++index) {
        const auto* mask = magnitude->Argument(index)->Resolve();
        if (mask->HasImmediate() && mask->ImmediateU32() == 0x7fffffffu) return magnitude->Argument(1u - index)->Resolve();
    }
    return nullptr;
}

const IrValue* RegionNanCondition(const IrValue* test) {
    test = test->Resolve();
    if (test->Opcode() != IrOpcode::LogicalAnd) return NanTestSource(test);
    std::vector<const IrValue*> pending{test};
    std::unordered_set<const IrValue*> visited;
    while (!pending.empty()) {
        test = pending.back()->Resolve();
        pending.pop_back();
        if (!visited.insert(test).second) continue;
        if (test->Opcode() == IrOpcode::LogicalAnd && test->Flags<std::uint64_t>() == 0u) {
            for (std::size_t index = test->ArgumentCount(); index > 0u; --index) pending.push_back(test->Argument(index - 1u));
            continue;
        }
        if (const auto* source = NanTestSource(test)) return source;
    }
    return nullptr;
}

const IrValue* RegionNanSource(const IrValue* select) {
    if (select->Opcode() != IrOpcode::SelectU32 && select->Opcode() != IrOpcode::SelectF32) return nullptr;
    return select->Flags<std::uint64_t>() == 0u ? RegionNanCondition(select->Argument(0)) : nullptr;
}

bool RegionArithmetic(const IrValue* inst) {
    if (inst->Flags<std::uint64_t>() != 0u) return false;
    switch (inst->Opcode()) {
        case IrOpcode::BitCastU32F32:
        case IrOpcode::BitCastF32U32:
        case IrOpcode::BitwiseAnd32:
        case IrOpcode::BitwiseOr32:
        case IrOpcode::BitwiseXor32:
        case IrOpcode::IEqual32:
        case IrOpcode::INotEqual32:
        case IrOpcode::ULessThan32:
        case IrOpcode::UGreaterThan32:
        case IrOpcode::LogicalNot:
        case IrOpcode::LogicalAnd:
        case IrOpcode::LogicalOr:
        case IrOpcode::SelectU32:
        case IrOpcode::SelectF32:
        case IrOpcode::SelectU1:
        case IrOpcode::IAdd32:
        case IrOpcode::ISub32:
        case IrOpcode::FPMul32:
        case IrOpcode::FPAdd32:
        case IrOpcode::FPSub32:
        case IrOpcode::FPFma32:
        case IrOpcode::FPMad32:
        case IrOpcode::FPAbs32:
        case IrOpcode::FPNeg32:
        case IrOpcode::FPOrdLessThan32:
        case IrOpcode::FPOrdLessThanEqual32:
        case IrOpcode::FPOrdGreaterThan32:
        case IrOpcode::FPOrdGreaterThanEqual32:
        case IrOpcode::FPSin:
        case IrOpcode::FPCos:
        case IrOpcode::FPFract32:
        case IrOpcode::FPFloor32:
        case IrOpcode::FPRoundEven32:
        case IrOpcode::FPSaturate32:
            return true;
        default: return false;
    }
}

class RegionEntryBounds {
public:
    RegionEntryBounds(const std::unordered_set<const IrValue*>& members, int exponent) : members(members), inputExponent(exponent) {}

    std::optional<int> Bound(const IrValue* value) {
        value = value->Resolve();
        if (const auto found = known.find(value); found != known.end()) return found->second;
        known.emplace(value, std::nullopt);
        const auto result = Compute(value);
        known[value] = result;
        return result;
    }

    bool KnownFalse(const IrValue* value) {
        return False(value, [&](const IrValue* source) {
            const auto found = known.find(source->Resolve());
            return found != known.end() && found->second.has_value();
        });
    }

    std::vector<const IrValue*> inputs;

private:
    std::optional<int> Join(std::optional<int> first, std::optional<int> second, bool product, bool add) {
        if (!first || !second) return std::nullopt;
        const int exponent = (product ? *first + *second : std::max(*first, *second) + (add ? 1 : 0)) + (product || add ? 1 : 0);
        return exponent <= 126 ? std::optional(std::max(exponent, -149)) : std::nullopt;
    }

    template<typename TFinite>
    bool False(const IrValue* value, const TFinite& finite) {
        value = value->Resolve();
        if (value->Flags<std::uint64_t>() != 0u) return false;
        if (value->Opcode() == IrOpcode::LogicalAnd) return False(value->Argument(0), finite) || False(value->Argument(1), finite);
        if (value->Opcode() == IrOpcode::LogicalOr) return False(value->Argument(0), finite) && False(value->Argument(1), finite);
        if (const auto* source = RegionNanCondition(value)) return finite(source);
        if (value->Opcode() != IrOpcode::IEqual32) return false;
        for (unsigned index = 0u; index < 2u; ++index) {
            const auto* constant = value->Argument(index)->Resolve();
            const auto* magnitude = value->Argument(1u-index)->Resolve();
            if (!constant->HasImmediate() || constant->ImmediateU32() != 0x7f800000u || magnitude->Opcode() != IrOpcode::BitwiseAnd32 || magnitude->Flags<std::uint64_t>() != 0u) continue;
            for (unsigned part = 0u; part < 2u; ++part) {
                const auto* mask = magnitude->Argument(part)->Resolve();
                if (mask->HasImmediate() && mask->ImmediateU32() == 0x7fffffffu) return finite(magnitude->Argument(1u-part));
            }
        }
        return false;
    }

    std::optional<int> Compute(const IrValue* value) {
        if (value->HasImmediate()) {
            if (value->Type() != IrType::U32 && value->Type() != IrType::F32) return std::nullopt;
            const auto bits = value->ImmediateU32() & 0x7fffffffu;
            if (bits >= 0x7f800000u) return std::nullopt;
            const int exponent = bits == 0u ? -149 : bits < 0x00800000u ? static_cast<int>(std::bit_width(bits)) - 150 + (std::has_single_bit(bits) ? 0 : 1) : static_cast<int>(bits >> 23u) - 127 + ((bits & 0x007fffffu) != 0u ? 1 : 0);
            return exponent <= 126 ? std::optional(exponent) : std::nullopt;
        }
        if (value->Flags<std::uint64_t>() == 0u) {
            switch (value->Opcode()) {
                case IrOpcode::BitCastU32F32:
                case IrOpcode::BitCastF32U32: return Bound(value->Argument(0));
                case IrOpcode::FPSaturate32: return 0;
                case IrOpcode::BitwiseAnd32:
                case IrOpcode::BitwiseXor32:
                    for (unsigned part = 0u; part < 2u; ++part) {
                        const auto* mask = value->Argument(part)->Resolve();
                        if (!mask->HasImmediate()) continue;
                        if (value->Opcode() == IrOpcode::BitwiseAnd32 && mask->ImmediateU32() == 0x80000000u) return -149;
                        const auto accepted = value->Opcode() == IrOpcode::BitwiseAnd32 ? 0x7fffffffu : 0x80000000u;
                        if (mask->ImmediateU32() == accepted) return Bound(value->Argument(1u-part));
                    }
                    break;
                default: break;
            }
        }
        if (!members.contains(value)) {
            if (value->Type() != IrType::U32 && value->Type() != IrType::F32) return std::nullopt;
            if (uniqueInputs.insert(value).second) inputs.push_back(value);
            return inputExponent;
        }
        if (value->Flags<std::uint64_t>() != 0u) return std::nullopt;
        switch (value->Opcode()) {
            case IrOpcode::FPAbs32:
            case IrOpcode::FPNeg32: return Bound(value->Argument(0));
            case IrOpcode::FPMul32: return Join(Bound(value->Argument(0)), Bound(value->Argument(1)), true, false);
            case IrOpcode::FPAdd32:
            case IrOpcode::FPSub32: return Join(Bound(value->Argument(0)), Bound(value->Argument(1)), false, true);
            case IrOpcode::FPFma32:
            case IrOpcode::FPMad32: return Join(Join(Bound(value->Argument(0)), Bound(value->Argument(1)), true, false), Bound(value->Argument(2)), false, true);
            case IrOpcode::SelectU32:
            case IrOpcode::SelectF32:
                if (RegionNanSource(value) != nullptr || False(value->Argument(0), [&](const IrValue* source) { return Bound(source).has_value(); })) return Bound(value->Argument(2));
                return Join(Bound(value->Argument(1)), Bound(value->Argument(2)), false, false);
            case IrOpcode::FPSin:
            case IrOpcode::FPCos:
            case IrOpcode::FPFract32:
                return Bound(value->Argument(0)) ? std::optional(2) : std::nullopt;
            case IrOpcode::FPFloor32:
            case IrOpcode::FPRoundEven32: {
                const auto source = Bound(value->Argument(0));
                if (!source) return std::nullopt;
                const int exponent = std::max(*source, 0) + 1;
                return exponent <= 126 ? std::optional(exponent) : std::nullopt;
            }
            default: return std::nullopt;
        }
    }

    const std::unordered_set<const IrValue*>& members;
    int inputExponent;
    std::unordered_map<const IrValue*, std::optional<int>> known;
    std::unordered_set<const IrValue*> uniqueInputs;
};

bool EmitNanRegion(SpirvValueEmitContext& ctx, const std::vector<const IrValue*>& region) {
    if (ctx.state.nanRegionBudget == 0u) return false;
    std::unordered_set<const IrValue*> members(region.begin(), region.end());
    std::unordered_set<const IrValue*> uniqueSources;
    std::vector<const IrValue*> sources;
    std::unordered_set<const IrValue*> bypassed;
    for (const auto* value : region) {
        if (const auto* source = RegionNanSource(value)) {
            bypassed.insert(value);
            if (uniqueSources.insert(source).second) sources.push_back(source);
        }
    }
    if (bypassed.size() < 2u) return false;
    int low = -149, high = 126, accepted = -150;
    std::vector<const IrValue*> entryInputs;
    while (low <= high) {
        const int exponent = low + (high - low) / 2;
        RegionEntryBounds proof(members, exponent);
        bool valid = true;
        for (const auto* source : sources) if (!proof.Bound(source)) { valid = false; break; }
        if (valid) {
            accepted = exponent;
            entryInputs = std::move(proof.inputs);
            low = exponent + 1;
        } else high = exponent - 1;
    }
    const bool entryGuard = accepted >= -149 && entryInputs.size() < sources.size();
    if (entryGuard) {
        RegionEntryBounds certificate(members, accepted);
        for (const auto* source : sources) certificate.Bound(source);
        for (const auto* value : region) {
            if ((value->Opcode() == IrOpcode::SelectU32 || value->Opcode() == IrOpcode::SelectF32 || value->Opcode() == IrOpcode::SelectU1) && certificate.KnownFalse(value->Argument(0))) bypassed.insert(value);
        }
    }

    std::size_t first = 0u;
    while (!bypassed.contains(region[first])) {
        EmitDirectInstruction(ctx, *region[first]);
        members.erase(region[first++]);
    }
    const auto suffix = std::span(region).subspan(first);
    std::vector<const IrValue*> fastDefined;
    ctx.definitions.RecordAdded(&fastDefined);
    auto& state = ctx.state;
    const auto exceptional = state.module.AllocateId();
    const auto merge = state.module.AllocateId();
    auto magnitude = ConstantU32(state, 0u);
    const auto accumulate = [&](const IrValue* value) {
        const auto native = ctx.Def(value);
        const auto bits = EmitF32NanSource(state, native, value->Type() == IrType::F32).magnitude;
        magnitude = EmitMinMaxU32Value(state, magnitude, bits, true);
    };
    if (entryGuard) {
        for (const auto* input : entryInputs) accumulate(input);
        const std::uint32_t limit = accepted >= -126 ? static_cast<std::uint32_t>(accepted + 127) << 23u : 1u << static_cast<unsigned>(accepted + 149);
        const auto special = Binary(state, spv::OpUGreaterThan, TypeBool(state), magnitude, ConstantU32(state, limit));
        const auto fast = state.module.AllocateId();
        state.module.AddFunction(spv::OpSelectionMerge, merge, spv::SelectionControlDontFlattenMask);
        state.module.AddFunction(spv::OpBranchConditional, special, exceptional, fast);
        EmitLabel(state, fast);
    } else for (const auto* value : sources) if (!members.contains(value)) accumulate(value);
    for (const auto* value : suffix) {
        if (bypassed.contains(value)) ctx.Define(*value, ctx.Def(value->Argument(2)));
        else EmitDirectInstruction(ctx, *value);
        if (!entryGuard && uniqueSources.contains(value)) accumulate(value);
    }
    const auto fastLabel = state.currentLabel;
    if (entryGuard) state.module.AddFunction(spv::OpBranch, merge);
    else {
        const auto special = Binary(state, spv::OpUGreaterThan, TypeBool(state), magnitude, ConstantU32(state, 0x7f800000u));
        state.module.AddFunction(spv::OpSelectionMerge, merge, spv::SelectionControlDontFlattenMask);
        state.module.AddFunction(spv::OpBranchConditional, special, exceptional, merge);
    }
    EmitLabel(state, exceptional);
    ctx.definitions.RecordAdded(nullptr);
    std::vector<std::pair<const IrValue*, std::uint32_t>> fastIds;
    fastIds.reserve(fastDefined.size());
    for (const auto* value : fastDefined) {
        fastIds.emplace_back(value, *ctx.definitions.Find(value));
        ctx.definitions.Erase(value);
    }
    std::vector<const IrValue*> exactDefined;
    ctx.definitions.RecordAdded(&exactDefined);
    for (const auto* value : suffix) EmitDirectInstruction(ctx, *value);
    std::vector<std::uint32_t> exactIds;
    exactIds.reserve(suffix.size());
    for (const auto* output : suffix) exactIds.push_back(ctx.Def(output));
    ctx.definitions.RecordAdded(nullptr);
    for (const auto* value : exactDefined) ctx.definitions.Erase(value);
    for (const auto& [value, id] : fastIds) ctx.definitions.Emplace(value, id);
    const auto exactLabel = state.currentLabel;
    state.module.AddFunction(spv::OpBranch, merge);
    EmitLabel(state, merge);
    for (std::size_t index = 0; index < suffix.size(); ++index) {
        const auto* output = suffix[index];
        const auto result = state.module.AllocateId();
        state.module.AddFunction(spv::OpPhi, TypeId(state, output->Type()), result, ctx.Def(output), fastLabel, exactIds[index], exactLabel);
        ctx.definitions.Erase(output);
        ctx.definitions.Emplace(output, result);
    }
    --state.nanRegionBudget;
    return true;
}

bool SelectArmArithmetic(IrOpcode opcode) {
    switch (opcode) {
    case IrOpcode::BitCastF32U32: case IrOpcode::BitCastU32F32:
    case IrOpcode::BitwiseAnd32: case IrOpcode::BitwiseOr32: case IrOpcode::BitwiseXor32:
    case IrOpcode::IAdd32: case IrOpcode::ISub32: case IrOpcode::IMul32:
    case IrOpcode::IEqual32: case IrOpcode::INotEqual32:
    case IrOpcode::UGreaterThan32: case IrOpcode::ULessThan32:
    case IrOpcode::LogicalAnd: case IrOpcode::LogicalOr: case IrOpcode::LogicalNot:
    case IrOpcode::FPIsNan32: case IrOpcode::FPOrdLessThan32: case IrOpcode::FPUnordGreaterThanEqual32:
    case IrOpcode::SelectU32: case IrOpcode::SelectF32: case IrOpcode::NanPropagateF32:
    case IrOpcode::FPMul32: case IrOpcode::FPMad32: case IrOpcode::FPFma32:
    case IrOpcode::FPAdd32: case IrOpcode::FPSub32: case IrOpcode::FPMin32: case IrOpcode::FPMinTri32:
    case IrOpcode::FPFract32: case IrOpcode::FPFloor32: case IrOpcode::FPSaturate32:
    case IrOpcode::FPSin: case IrOpcode::FPCos: case IrOpcode::FPSqrt:
    case IrOpcode::CompositeExtractU32x4:
        return true;
    default: return false;
    }
}

bool SelectConditionOperation(IrOpcode opcode) {
    switch (opcode) {
    case IrOpcode::GetUserData: case IrOpcode::GetShaderBase: case IrOpcode::GetSrtResource:
    case IrOpcode::GetBufferResource: case IrOpcode::ReadConst: case IrOpcode::ReadConstBuffer:
    case IrOpcode::BitCastF32U32: case IrOpcode::BitCastU32F32:
    case IrOpcode::BitwiseAnd32: case IrOpcode::BitwiseOr32: case IrOpcode::BitwiseXor32:
    case IrOpcode::IEqual32: case IrOpcode::INotEqual32:
    case IrOpcode::UGreaterThan32: case IrOpcode::ULessThan32:
    case IrOpcode::LogicalAnd: case IrOpcode::LogicalOr: case IrOpcode::LogicalNot:
    case IrOpcode::FPIsNan32: case IrOpcode::FPOrdLessThan32: case IrOpcode::FPUnordGreaterThanEqual32:
        return true;
    default: return false;
    }
}

bool SelectEntryOperation(SpirvValueEmitContext& ctx, const IrValue& inst) {
    if (SelectArmArithmetic(inst.Opcode()) || SelectConditionOperation(inst.Opcode())) return true;
    switch (inst.Opcode()) {
    case IrOpcode::InstPrefetch: case IrOpcode::Waitcnt:
    case IrOpcode::GetInterpolationParameter:
    case IrOpcode::GetAttribute: case IrOpcode::GetBuiltin: case IrOpcode::GetAddressResource:
    case IrOpcode::GetImageResource: case IrOpcode::GetSamplerResource: case IrOpcode::MakeImageAddress:
    case IrOpcode::ImageSampleRaw:
        return true;
    case IrOpcode::LoadAddressU32:
        return ctx.Memory(inst).planningOnly;
    default: return false;
    }
}

struct UniformSelectRegion {
    const IrValue* condition = nullptr;
    std::size_t arm = 1u;
    std::vector<const IrValue*> outputs;
    std::vector<const IrValue*> body;
    std::unordered_set<const IrValue*> deferred;
};

UniformSelectRegion FindUniformSelectRegion(SpirvValueEmitContext& ctx, const IrBlock* block) {
    auto& state = ctx.state;
    UniformSelectRegion best;
    if (state.laneCount != 1u || !state.requirements.readOnlyStorage || state.requirements.coherentBuffers || state.faultBufferVariable != 0u) return best;
    const auto& info = state.program.Info();
    if (std::ranges::any_of(info.images, [](const ImageResource& image) { return image.table != NoTable; }) ||
        std::ranges::any_of(info.samplers, [](const SamplerResource& sampler) { return sampler.table != NoTable; })) return best;
    std::vector<const IrBlock*> prefix;
    for (auto* at = block;;) {
        prefix.push_back(at);
        if (at == state.program.BlockOrder().front()) {
            if (!at->Predecessors().empty()) return best;
            break;
        }
        if (at->Predecessors().size() != 1u || at->Predecessors().front()->Successors().size() != 1u || std::ranges::find(prefix, at->Predecessors().front()) != prefix.end()) return best;
        at = at->Predecessors().front();
    }
    std::ranges::reverse(prefix);
    std::unordered_set<const IrValue*> uniform;
    std::map<std::uint32_t, std::vector<const IrValue*>> groups;
    std::unordered_map<const IrValue*, std::size_t> positions;
    std::vector<const IrValue*> order;
    for (const auto* prior : prefix) {
        for (const auto* inst : prior->Instructions()) {
            if (!SelectEntryOperation(ctx, *inst)) {
                if (prior != block) return best;
                break;
            }
            if (inst->Opcode() == IrOpcode::GetUserData || (SelectConditionOperation(inst->Opcode()) && std::ranges::all_of(inst->Arguments(), [&](const IrValue* value) { value = value->Resolve(); return value->HasImmediate() || uniform.contains(value); }))) uniform.insert(inst);
            if (prior != block) continue;
            positions.emplace(inst, order.size());
            order.push_back(inst);
            if (inst->Opcode() == IrOpcode::SelectU32 && uniform.contains(inst->Argument(0)->Resolve())) groups[inst->Argument(0)->Resolve()->Id()].push_back(inst);
        }
    }
    for (const auto& [id, outputs] : groups) {
        const auto* condition = outputs.front()->Argument(0)->Resolve();
        const auto insertion = positions.at(outputs.front());
        for (const auto arm : {1u, 2u}) {
            std::unordered_set<const IrValue*> members;
            std::vector<const IrValue*> pending;
            for (const auto* output : outputs) pending.push_back(output->Argument(arm)->Resolve());
            while (!pending.empty()) {
                const auto* value = pending.back();
                pending.pop_back();
                if (value->HasImmediate() || !positions.contains(value) || members.contains(value)) continue;
                if (!SelectArmArithmetic(value->Opcode()) && value->Opcode() != IrOpcode::ImageSampleRaw && value->Opcode() != IrOpcode::MakeImageAddress) continue;
                members.insert(value);
                for (const auto* argument : value->Arguments()) pending.push_back(argument->Resolve());
            }
            for (const auto* output : outputs) members.erase(output);
            for (bool changed = true; changed;) {
                changed = false;
                for (auto it = members.begin(); it != members.end();) {
                    const auto* value = *it;
                    const bool escapes = std::ranges::any_of(value->Uses(), [&](const IrValue* user) {
                        if (members.contains(user)) return false;
                        return std::ranges::find(outputs, user) == outputs.end() || user->Argument(0)->Resolve() == value || user->Argument(3u - arm)->Resolve() == value;
                    }) || std::ranges::any_of(state.program.Metadata().blockInfo, [&](const BlockInfo& blockInfo) { return blockInfo.condition != nullptr && blockInfo.condition->Resolve() == value; });
                    if (escapes) { it = members.erase(it); changed = true; }
                    else ++it;
                }
            }
            if (members.size() <= best.body.size() || std::ranges::none_of(members, [](const IrValue* value) { return value->Opcode() == IrOpcode::ImageSampleRaw; })) continue;
            const auto available = [&](const IrValue* value) { value = value->Resolve(); return value->HasImmediate() || members.contains(value) || value->Parent() != block || (positions.contains(value) && positions.at(value) < insertion); };
            if (std::ranges::any_of(members, [&](const IrValue* value) { return !std::ranges::all_of(value->Arguments(), available); }) ||
                std::ranges::any_of(outputs, [&](const IrValue* value) { return !std::ranges::all_of(value->Arguments(), available); })) continue;
            best = {condition, arm, outputs, {}, std::move(members)};
            for (const auto* value : order) if (best.deferred.contains(value)) best.body.push_back(value);
        }
    }
    return best;
}

void EmitUniformSelectRegion(SpirvValueEmitContext& ctx, const UniformSelectRegion& region) {
    auto& state = ctx.state;
    const auto outside = state.currentLabel;
    const auto body = state.module.AllocateId();
    const auto merge = state.module.AllocateId();
    state.module.AddFunction(spv::OpSelectionMerge, merge, spv::SelectionControlDontFlattenMask);
    state.module.AddFunction(spv::OpBranchConditional, ctx.Def(region.condition), region.arm == 1u ? body : merge, region.arm == 1u ? merge : body);
    EmitLabel(state, body);
    for (const auto* value : region.body) EmitDirectInstruction(ctx, *value);
    const auto inside = state.currentLabel;
    state.module.AddFunction(spv::OpBranch, merge);
    EmitLabel(state, merge);
    for (const auto* output : region.outputs) {
        const auto result = state.module.AllocateId();
        state.module.AddFunction(spv::OpPhi, TypeU32(state), result, ctx.Def(output->Argument(region.arm)), inside, ctx.Def(output->Argument(3u - region.arm)), outside);
        ctx.Define(*output, result);
    }
}

struct NestedRegion {
    explicit NestedRegion(SpirvEmitterState& state) : state(state) { ++state.nestedRegionDepth; }
    ~NestedRegion() { --state.nestedRegionDepth; }
    NestedRegion(const NestedRegion&) = delete;
    NestedRegion& operator=(const NestedRegion&) = delete;
    SpirvEmitterState& state;
};

void EmitStructuredBlock(SpirvValueEmitContext& ctx, StructuredFunctionState& functionState, const IrBlock* block) {
    auto& state = ctx.state;
    state.currentBlock = block;
    EmitLabel(state, ctx.Label(block));
    const auto selected = FindUniformSelectRegion(ctx, block);
    std::unordered_map<const IrValue*, std::vector<const IrValue*>> regions;
    std::unordered_set<const IrValue*> grouped;
    const auto* info = BlockInfoFor(state.program, block);
    if (state.laneCount == 1u && !state.inlineNanRepairs && !state.continueTarget && info != nullptr && !info->terminator.loopHeader) {
        std::vector<const IrValue*> region;
        const auto finish = [&] {
            if (region.size() > 1u) {
                std::size_t queries = 0u;
                for (const auto* value : region) queries += RegionNanSource(value) != nullptr;
                if (queries > 1u) {
                    regions.emplace(region.front(), region);
                    grouped.insert(region.begin(), region.end());
                }
            }
            region.clear();
        };
        for (const auto* value : block->Instructions()) {
            if (selected.deferred.contains(value) || std::ranges::find(selected.outputs, value) != selected.outputs.end()) finish();
            else if (RegionArithmetic(value)) region.push_back(value);
            else finish();
        }
        finish();
    }
    bool emittedNonPhi = false;
    // Wave LDS ordering (see WaveLdsScope): a barrier separates an LDS write from the next LDS access
    // and a read from the next write. The block may be entered right after a write.
    bool ldsWritten = true;
    bool ldsRead = false;
    const auto& instructions = block->Instructions();
    for (auto iter = instructions.begin(); iter != instructions.end(); ++iter) {
        const IrValue* inst = *iter;
        if (selected.deferred.contains(inst)) continue;
        if (!selected.outputs.empty() && inst == selected.outputs.front()) {
            const NestedRegion nested(state);
            EmitUniformSelectRegion(ctx, selected);
        }
        if (std::ranges::find(selected.outputs, inst) != selected.outputs.end()) continue;
        if (const auto found = regions.find(inst); found != regions.end()) {
            bool emitted = false;
            {
                const NestedRegion nested(state);
                emitted = EmitNanRegion(ctx, found->second);
            }
            if (!emitted) for (const auto* value : found->second) EmitDirectInstruction(ctx, *value);
        }
        if (grouped.contains(inst)) { emittedNonPhi = true; continue; }
        if (inst->Opcode() == IrOpcode::Phi) {
            if (emittedNonPhi) {
                ctx.Fail(*inst, "appears after a non-Phi instruction");
            }
        } else {
            emittedNonPhi = true;
        }
        if (state.waveLdsScope != 0) {
            auto access = SharedAccessOf(inst->Opcode());
            if (access == SharedAccess::None) {
                const auto address = AddressOpcodeInfoOf(inst->Opcode()).access;
                const auto index = inst->Flags<MemoryFlags>().index;
                const auto& memory = state.program.Resources().memoryInfo;
                if (address != AddressAccess::None && index < memory.size() && RoutesApertures(state, memory[index])) access = address == AddressAccess::Read ? SharedAccess::Read : address == AddressAccess::Write ? SharedAccess::Write : SharedAccess::Atomic;
            }
            if (inst->Opcode() == IrOpcode::Barrier) {
                ldsWritten = false;
                ldsRead = false;
            } else if (access != SharedAccess::None) {
                const bool writes = access != SharedAccess::Read;
                if (ldsWritten || (writes && ldsRead)) {
                    const auto semantics = ConstantU32(state, spv::MemorySemanticsAcquireReleaseMask | LdsMemorySemantics(state));
                    if (state.waveLdsScope == spv::ScopeSubgroup && (state.waveLdsMemoryBarriers || state.program.WaveSize() < state.hostSubgroupSize)) state.module.AddFunction(spv::OpMemoryBarrier, ConstantU32(state, spv::ScopeSubgroup), semantics);
                    else state.module.AddFunction(spv::OpControlBarrier, ConstantU32(state, state.waveLdsScope), ConstantU32(state, spv::ScopeWorkgroup), semantics);
                    ldsWritten = false;
                    ldsRead = false;
                }
                ldsWritten |= writes;
                ldsRead |= access != SharedAccess::Write;
            }
        }
        if (auto nextIter = std::next(iter); nextIter != instructions.end()) {
            const IrValue* nextInst = *nextIter;
            if (!selected.deferred.contains(nextInst) && !grouped.contains(nextInst) && !regions.contains(nextInst) && IsOrderedWriteExchangePair(state, *inst, *nextInst)) {
                EmitOrderedWriteExchangePair(ctx, *inst, *nextInst);
                ldsWritten = true;
                ldsRead = true;
                state.bindlessBlockProbes.clear();
                iter = nextIter;
                continue;
            }
        }
        const bool shared = state.laneCount == 2u && inst->Type() != IrType::Void && !IrOpcodeHasSideEffects(inst->Opcode()) && state.sharedLaneValues.contains(inst);
        for (std::uint32_t half = 0; half < state.laneCount; half++) {
            if (half != 0 && ctx.otherHalf == nullptr) {
                ctx.Fail(*inst, "requires a second lane context");
            }
            if (half != 0 && shared) {
                if (const auto* found = ctx.definitions.Find(inst)) {
                    ctx.otherHalf->Define(*inst, *found);
                    continue;
                }
            }
            SpirvValueEmitContext& lane = half == 0 ? ctx : *ctx.otherHalf;
            state.laneHalf = half;
            state.laneValueShared = shared;
            if (half == 0 || (inst->Opcode() != IrOpcode::Barrier && inst->Opcode() != IrOpcode::MeshAllocate)) {
                const bool appendCollective = inst->Opcode() == IrOpcode::DataAppend || inst->Opcode() == IrOpcode::DataConsume || inst->Opcode() == IrOpcode::DataOrderedCount || inst->Opcode() == IrOpcode::DataOrderedSwap;
                if (!IsOrderedConditionalExchange(state, *inst) && (state.bdaFaultMasksWrites || state.endedWavesStay) && WritesGuestState(inst->Opcode()) && !appendCollective && LdsAtomicLaneOrder(state, *inst) == LaneOrder::Host) EmitUnlessInvocationFaulted(lane, functionState, *inst);
                else EmitStructuredInstruction(lane, functionState, *inst);
            }
        }
        state.laneHalf = 0;
        state.laneValueShared = false;
        if (WritesGuestState(inst->Opcode()) || inst->Opcode() == IrOpcode::Barrier) state.bindlessBlockProbes.clear();
    }
    EmitBindlessEntryProbes(ctx);
}

void PatchStructuredPhis(SpirvValueEmitContext& ctx, StructuredFunctionState& functionState) {
    for (const SpirvDeferredPhiPatch& deferred : functionState.deferredPhis) {
        SpirvValueEmitContext& lane = deferred.half == 0 ? ctx : *ctx.otherHalf;
        for (std::size_t index = 0; index < deferred.instruction->ArgumentCount(); index++) {
            const IrBlock* predecessor = deferred.instruction->PhiBlock(index);
            const auto found = functionState.blockExitLabels.find(predecessor);
            if (found == functionState.blockExitLabels.end()) {
                ctx.Fail(*deferred.instruction, "has a predecessor that was not emitted");
            }
            ctx.state.module.PatchDeferredPhi(deferred.phi, index, lane.Def(deferred.instruction->Argument(index)), found->second);
        }
    }
}

bool CommunicatesThroughMemory(IrOpcode opcode) {
    const auto buffer = BufferAccessOf(opcode);
    const auto address = AddressOpcodeInfoOf(opcode).access;
    const auto image = ImageOpcodeInfoOf(opcode).access;
    return SharedAccessOf(opcode) != SharedAccess::None || buffer == BufferAccess::Write || buffer == BufferAccess::Atomic || address == AddressAccess::Write || address == AddressAccess::Atomic || image == ImageAccess::Write || image == ImageAccess::Atomic;
}

bool AccessesMemory(IrOpcode opcode) {
    return opcode == IrOpcode::ReadConst || opcode == IrOpcode::ReadConstBuffer || SharedAccessOf(opcode) != SharedAccess::None || BufferAccessOf(opcode) != BufferAccess::None || AddressOpcodeInfoOf(opcode).access != AddressAccess::None || ImageOpcodeInfoOf(opcode).access != ImageAccess::None;
}

bool PrecedesEveryMemoryAccess(const IrProgram& program, const IrValue& barrier) {
    const auto& blocks = program.BlockOrder();
    const IrBlock* block = blocks.empty() ? nullptr : blocks.front();
    for (std::size_t steps = 0; block != nullptr && steps < blocks.size(); ++steps) {
        for (const auto* instruction : block->Instructions()) {
            if (instruction == &barrier) return true;
            if (AccessesMemory(instruction->Opcode())) return false;
        }
        if (block->Successors().size() != 1u) return false;
        block = block->Successors().front();
        if (block->Predecessors().size() != 1u) return false;
    }
    return false;
}

}

bool EndedWavesMayStay(const IrProgram& program) {
    for (const BlockInfo& info : program.Metadata().blockInfo) {
        if (KeepsEndedWave(program, info.terminator)) return true;
    }
    return false;
}

void EmitControlFlow(SpirvValueEmitContext& context, StructuredFunctionState& functionState, const IrProgram& program) {
    auto& state = context.state;
    const std::vector<IrBlock*>& blocks = program.BlockOrder();
    if (blocks.empty() || blocks.front() == nullptr) {
        context.Fail("structured control flow requires at least one block");
    }
    if (state.loopGuardLimit != 0) {
        const auto pointer = TypePointer(state, spv::StorageClassPrivate, TypeU32(state));
        if (state.loopGuardVisits == 0) state.loopGuardVisits = state.module.DefineGlobalVariable(pointer, spv::StorageClassPrivate);
        if (state.loopGuardPc == 0) state.loopGuardPc = state.module.DefineGlobalVariable(pointer, spv::StorageClassPrivate);
        state.module.AddFunction(spv::OpStore, state.loopGuardVisits, ConstantU32(state, 0u));
        state.module.AddFunction(spv::OpStore, state.loopGuardPc, ConstantU32(state, 0u));
    }
    state.bufferLengths.clear();
    state.flattenedSrtLoads.clear();
    PlanFaultCheckDominators(state, program);
    state.module.AddFunction(spv::OpBranch, context.Label(blocks.front()));
    static const bool debug = std::getenv("APS5_SRT_DEBUG") != nullptr;
    if (debug) {
        const auto& infos = program.Metadata().blockInfo;
        for (std::size_t index = 0; index < blocks.size(); ++index) {
            const auto* byId = BlockInfoFor(program, blocks[index]);
            std::fprintf(stderr, "[spirv] order %zu: IR block %u, positional info id %u, id-matched info %s (kind %d true %u false %u)\n", index, blocks[index]->Id(),
                         index < infos.size() ? infos[index].id : 0xffffffffu, byId ? std::to_string(byId->id).c_str() : "none",
                         byId ? static_cast<int>(byId->terminator.kind) : -1, byId ? byId->terminator.trueBlock : 0u, byId ? byId->terminator.falseBlock : 0u);
        }
    }
    for (const IrBlock* block : blocks) {
        if (block == nullptr) {
            context.Fail("structured control flow contains a null block");
        }
        std::erase_if(state.bufferLengths, [](const auto& entry) { return !entry.topLevel; });
        const BlockInfo* info = BlockInfoFor(program, block);
        if (info == nullptr) {
            context.Fail("structured control flow block has no terminator metadata");
        }
        const bool stops = state.bdaStopsInvocations;
        state.continueTarget = IsContinueTarget(program, info->id);
        state.bdaStopsInvocations = stops && !state.continueTarget;
        EmitStructuredBlock(context, functionState, block);
        functionState.blockExitLabels.emplace(block, state.currentLabel);
        EmitStructuredTerminator(context, program, *info);
        state.bdaStopsInvocations = stops;
        state.continueTarget = false;
    }
    PatchStructuredPhis(context, functionState);
}

void EmitVoid(SpirvValueEmitContext&) {
}

void EmitBarrier(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    if (state.program.Resources().stage == IrShaderStage::Vertex) {
        if (PrecedesEveryMemoryAccess(state.program, inst)) return;
        for (const auto* block : state.program.BlockOrder()) {
            for (const auto* instruction : block->Instructions()) {
                if (CommunicatesThroughMemory(instruction->Opcode())) ctx.Fail(inst, "s_barrier in a vertex program that accesses LDS or GDS or writes memory is not implemented");
            }
        }
        return;
    }
    const bool tessellation = state.program.Resources().stage == IrShaderStage::TessellationControl;
    const auto memoryScope = tessellation ? spv::ScopeInvocation : spv::ScopeWorkgroup;
    const std::uint32_t semantics = tessellation ? static_cast<std::uint32_t>(spv::MemorySemanticsMaskNone) : spv::MemorySemanticsAcquireReleaseMask | LdsMemorySemantics(state);
    state.module.AddFunction(spv::OpControlBarrier, ConstantU32(state, spv::ScopeWorkgroup), ConstantU32(state, memoryScope), ConstantU32(state, semantics));
}

void EmitUnreachable(SpirvValueEmitContext& ctx, const IrValue& inst) {
    ctx.Fail(inst, "must be lowered before SPIR-V emission");
}

void EmitReference(SpirvValueEmitContext& context) {
    EmitVoid(context);
}

void EmitReferenceU32(SpirvValueEmitContext& context) {
    EmitVoid(context);
}

void EmitUnlinkedCall(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t low, std::uint32_t high, std::uint32_t programCounter) {
    auto& state = ctx.state;
    if (state.faultBufferVariable == 0) ctx.Fail(inst, "calls an unlinked target without a fault buffer");
    RecordBdaFaultWords(state, low, high, ConstantU32(state, 0u), programCounter, BdaAbi::FaultReason::UnlinkedCall);
    StopBdaInvocationIf(state, ConstantBool(state, true));
}

void EmitWindowLaneGuard(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t index, std::uint32_t value, std::uint32_t current, std::uint32_t slot, std::uint32_t lane) {
    auto& state = ctx.state;
    if (state.faultBufferVariable == 0) ctx.Fail(inst, "checks a spilled lane without a fault buffer");
    const auto boolean = TypeBool(state);
    const auto ownLane = Binary(state, spv::OpIEqual, boolean, EmitSubgroupLocalInvocationId(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), lane, ConstantU32(state, state.program.WaveSize() - 1u)));
    const auto overwritten = Binary(state, spv::OpLogicalAnd, boolean, Binary(state, spv::OpIEqual, boolean, index, slot), Binary(state, spv::OpINotEqual, boolean, value, current));
    EmitIfCondition(state, Binary(state, spv::OpLogicalAnd, boolean, ownLane, overwritten), [&] { RecordBdaFaultWords(state, slot, lane, value, ConstantU32(state, 0u), BdaAbi::FaultReason::WindowLaneSpill); });
}

std::uint32_t EmitNanPropagateF32(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t result, std::uint32_t, std::uint32_t invalid, std::uint32_t source0, std::uint32_t source1, std::uint32_t source2) {
    auto& state = ctx.state;
    const auto flags = inst.Argument(1)->Resolve()->ImmediateU32();
    const bool quiet = (flags & 1u) != 0u;
    const auto count = (flags >> 1u) & 3u;
    const bool noDefaultNan = (flags & 8u) != 0u;
    const auto mrtMask = (flags >> 8u) & 0xffu;
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto isNan = [&](std::uint32_t bits) { return Binary(state, spv::OpUGreaterThan, boolean, Binary(state, spv::OpBitwiseAnd, u32, bits, ConstantU32(state, 0x7fffffffu)), ConstantU32(state, 0x7f800000u)); };
    const std::array<std::uint32_t, 3> sources{source0, source1, source2};
    const auto mayBeNan = [&](std::uint32_t index) {
        const IrValue* source = inst.Argument(3u + index)->Resolve();
        return !source->HasImmediate() || (source->ImmediateU32() & 0x7fffffffu) > 0x7f800000u;
    };
    bool anySource = false;
    for (std::uint32_t index = 0; index < count; ++index) anySource = anySource || mayBeNan(index);
    const auto bits = Unary(state, spv::OpBitcast, u32, result);
    const auto defaultNan = ConstantU32(state, 0xffc00000u);
    std::uint32_t fixed = result;
    if (!anySource) {
        if (noDefaultNan) return result;
        const auto resultNan = state.inlineNanRepairs ? EmitFPIsNan32(state, result) : isNan(bits);
        fixed = Unary(state, spv::OpBitcast, TypeF32(state), Select(state, u32, resultNan, defaultNan, bits));
    } else {
        const auto classifySource = [&](std::uint32_t index) -> F32NanSource& {
            const auto* source = inst.Argument(3u + index)->Resolve();
            if (source->HasImmediate()) return EmitF32NanSource(state, ConstantU32(state, source->ImmediateU32()), false);
            const bool hasBits = source->Opcode() == IrOpcode::BitCastF32U32;
            const auto value = hasBits ? ctx.Def(source->Argument(0)) : sources[index];
            return EmitF32NanSource(state, value, !hasBits);
        };
        const bool guardedAddend = count == 3u && !(inst.Argument(2)->Resolve()->HasImmediate() && !inst.Argument(2)->Resolve()->ImmediateBool());
        const auto repeatsEarlier = [&](std::uint32_t index) {
            for (std::uint32_t earlier = 0; earlier < index; ++earlier) {
                if (sources[earlier] == sources[index]) return true;
            }
            return false;
        };
        if (noDefaultNan) {
            auto candidate = bits;
            for (auto index = count; index-- > 0u;) {
                if (!mayBeNan(index) || repeatsEarlier(index)) continue;
                auto& source = classifySource(index);
                if (state.inlineNanRepairs && source.nan == 0u && !inst.Argument(3u + index)->Resolve()->HasImmediate()) source.nan = EmitFPIsNan32(state, sources[index]);
                const auto selected = EmitF32NanPredicate(state, source);
                const auto chosen = quiet ? Binary(state, spv::OpBitwiseOr, u32, source.bits, ConstantU32(state, 0x00400000u)) : source.bits;
                candidate = Select(state, u32, selected, chosen, candidate);
            }
            fixed = Unary(state, spv::OpBitcast, TypeF32(state), candidate);
        } else {
            const auto resultNan = state.inlineNanRepairs ? EmitFPIsNan32(state, result) : isNan(bits);
            auto propagated = defaultNan;
            for (auto index = count; index-- > 0u;) {
                if (!mayBeNan(index) || repeatsEarlier(index)) continue;
                auto& source = classifySource(index);
                if (state.inlineNanRepairs && source.nan == 0u && !inst.Argument(3u + index)->Resolve()->HasImmediate()) source.nan = EmitFPIsNan32(state, sources[index]);
                auto selected = EmitF32NanPredicate(state, source);
                if (guardedAddend && index == 2u) selected = Binary(state, spv::OpLogicalAnd, boolean, selected, Unary(state, spv::OpLogicalNot, boolean, invalid));
                propagated = selected == source.nan && propagated == defaultNan ? EmitF32NanDefaultPayload(state, source)
                                                                                 : Select(state, u32, selected, source.bits, propagated);
            }
            if (quiet) propagated = Binary(state, spv::OpBitwiseOr, u32, propagated, ConstantU32(state, 0x00400000u));
            fixed = Unary(state, spv::OpBitcast, TypeF32(state), Select(state, u32, resultNan, propagated, bits));
        }
    }
    if (mrtMask == 0u) return fixed;
    const auto payloadMask = state.module.SpecializationConstant(u32, PipelineSpecialization::ExportNanPayloadMask, 0xffu);
    const auto needPayload = Binary(state, spv::OpINotEqual, boolean,
                                    Binary(state, spv::OpBitwiseAnd, u32, payloadMask, ConstantU32(state, mrtMask)),
                                    ConstantU32(state, 0u));
    return Select(state, TypeF32(state), needPayload, fixed, result);
}

void EmitDescriptorFault(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t condition, std::uint32_t low, std::uint32_t high, std::uint32_t programCounter) {
    auto& state = ctx.state;
    if (state.faultBufferVariable == 0) ctx.Fail(inst, "reports an invalid descriptor without a fault buffer");
    EmitIfCondition(state, condition, [&] { RecordBdaFaultWords(state, low, high, ConstantU32(state, 0u), programCounter, BdaAbi::FaultReason::InvalidDescriptor); });
}

void EmitSplitStateGuard(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t condition, std::uint32_t saved, std::uint32_t current, std::uint32_t reg) {
    auto& state = ctx.state;
    if (state.faultBufferVariable == 0) ctx.Fail(inst, "checks an assumed split state register without a fault buffer");
    EmitIfCondition(state, condition, [&] { RecordBdaFaultWords(state, saved, current, reg, ConstantU32(state, 0u), BdaAbi::FaultReason::SplitState); });
}

void EmitControlNop(SpirvValueEmitContext& context) {
    EmitVoid(context);
}

void EmitWaitcnt(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    if (!state.waveStoreBarriers || !inst.Flags<WaitcntFlags>().stores) return;
    const auto semantics = spv::MemorySemanticsAcquireReleaseMask | spv::MemorySemanticsUniformMemoryMask | spv::MemorySemanticsImageMemoryMask;
    state.module.AddFunction(spv::OpControlBarrier, ConstantU32(state, spv::ScopeWorkgroup), ConstantU32(state, spv::ScopeWorkgroup), ConstantU32(state, semantics));
}

void EmitSendmsg(SpirvValueEmitContext& context) {
    EmitVoid(context);
}

void EmitTtraceData(SpirvValueEmitContext& context) {
    EmitVoid(context);
}

void EmitInstPrefetch(SpirvValueEmitContext& context) {
    EmitVoid(context);
}

void EmitPhi(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void PlanSpannedUniformBranches(SpirvEmitterState& state) {
    state.spannedBroadcastBlocks.clear();
    if (!state.spannedWave || !state.spannedUniformScalarBranches) return;
    const auto& blocks = state.program.BlockOrder();
    const auto& blockInfo = state.program.Metadata().blockInfo;
    const std::size_t count = blocks.size();
    if (count == 0u || blockInfo.size() != count) return;

    std::unordered_map<std::uint32_t, std::size_t> idToIndex;
    std::unordered_map<const IrBlock*, std::size_t> blockToIndex;
    idToIndex.reserve(count);
    blockToIndex.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        idToIndex.emplace(blockInfo[index].id, index);
        blockToIndex.emplace(blocks[index], index);
    }

    constexpr std::size_t InvalidIdx = static_cast<std::size_t>(-1);
    const auto indexOfId = [&](std::uint32_t id) -> std::size_t {
        if (id == InvalidControlFlowId) return InvalidIdx;
        const auto found = idToIndex.find(id);
        return found == idToIndex.end() ? InvalidIdx : found->second;
    };

    std::vector<std::vector<std::size_t>> successors(count);
    std::vector<std::vector<std::size_t>> predecessors(count);
    std::vector<std::uint8_t> hasBarrier(count, 0u);
    std::vector<std::uint8_t> needsUniformMerge(count, 0u);
    std::vector<std::uint8_t> canBroadcast(count, 0u);
    std::vector<std::uint8_t> needsBroadcast(count, 0u);
    std::vector<std::size_t> windowStoreBlocks;
    std::vector<std::size_t> splitStateStoreBlocks;

    for (std::size_t index = 0; index < count; ++index) {
        const auto& info = blockInfo[index];
        const auto& term = info.terminator;
        const auto addSucc = [&](std::uint32_t id) {
            const auto target = indexOfId(id);
            if (target != InvalidIdx) {
                successors[index].push_back(target);
                predecessors[target].push_back(index);
            }
        };
        if (term.kind == TerminatorKind::Branch) {
            addSucc(term.trueBlock);
        } else if (term.kind == TerminatorKind::ConditionalBranch) {
            addSucc(term.trueBlock);
            if (term.falseBlock != term.trueBlock) addSucc(term.falseBlock);
            if (IsWaveMaskBranch(term.condition)) {
                hasBarrier[index] = 1u;
            } else if (info.condition != nullptr && term.trueBlock != term.falseBlock && SpannedConditionNeedsBroadcast(info.condition)) {
                canBroadcast[index] = 1u;
            }
        } else if (term.kind == TerminatorKind::IndirectBranch) {
            for (const auto target : term.indirectTargets) addSucc(target);
        }
        for (const IrValue* inst : blocks[index]->Instructions()) {
            if (EmitsSpannedBarrierInstruction(state, *inst)) hasBarrier[index] = 1u;
            if (inst->Opcode() == IrOpcode::StoreVectorWindow) windowStoreBlocks.push_back(index);
            if (inst->Opcode() == IrOpcode::StoreSplitState) splitStateStoreBlocks.push_back(index);
        }
    }

    std::vector<std::size_t> order;
    order.reserve(count);
    std::vector<std::uint8_t> seen(count, 0u);
    std::vector<std::pair<std::size_t, std::size_t>> dfsStack{{0u, 0u}};
    seen[0u] = 1u;
    while (!dfsStack.empty()) {
        auto& [node, next] = dfsStack.back();
        if (next == successors[node].size()) {
            order.push_back(node);
            dfsStack.pop_back();
            continue;
        }
        const auto succ = successors[node][next++];
        if (!seen[succ]) {
            seen[succ] = 1u;
            dfsStack.emplace_back(succ, 0u);
        }
    }
    std::reverse(order.begin(), order.end());
    std::vector<std::size_t> rpoPos(count, InvalidIdx);
    for (std::size_t pos = 0; pos < order.size(); ++pos) rpoPos[order[pos]] = pos;

    std::vector<std::size_t> idom(count, InvalidIdx);
    idom[order.front()] = order.front();
    const auto intersect = [&](std::size_t left, std::size_t right) {
        while (left != right) {
            while (rpoPos[left] > rpoPos[right]) left = idom[left];
            while (rpoPos[right] > rpoPos[left]) right = idom[right];
        }
        return left;
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t pos = 1u; pos < order.size(); ++pos) {
            const auto node = order[pos];
            std::size_t dom = InvalidIdx;
            for (const auto pred : predecessors[node]) {
                if (idom[pred] == InvalidIdx) continue;
                dom = dom == InvalidIdx ? pred : intersect(pred, dom);
            }
            if (dom != InvalidIdx && idom[node] != dom) {
                idom[node] = dom;
                changed = true;
            }
        }
    }
    std::vector<std::vector<std::size_t>> domChildren(count);
    for (const auto node : order) {
        if (node != order.front() && idom[node] != InvalidIdx) domChildren[idom[node]].push_back(node);
    }

    const auto collectConstruct = [&](std::size_t header, std::size_t merge, std::vector<std::size_t>& out) {
        out.clear();
        std::vector<std::size_t> pending = domChildren[header];
        while (!pending.empty()) {
            const auto node = pending.back();
            pending.pop_back();
            if (node == merge) continue;
            out.push_back(node);
            pending.insert(pending.end(), domChildren[node].begin(), domChildren[node].end());
        }
    };

    std::vector<std::uint32_t> reachStamp(count, 0u);
    std::uint32_t stamp = 0u;
    const auto reachableHasBarrier = [&](std::size_t start) {
        if (start == InvalidIdx) return false;
        ++stamp;
        std::vector<std::size_t> pending{start};
        reachStamp[start] = stamp;
        while (!pending.empty()) {
            const auto node = pending.back();
            pending.pop_back();
            if (hasBarrier[node]) return true;
            for (const auto succ : successors[node]) {
                if (reachStamp[succ] != stamp) {
                    reachStamp[succ] = stamp;
                    pending.push_back(succ);
                }
            }
        }
        return false;
    };

    const auto domSubtreeHasBarrier = [&](std::size_t root) {
        if (root == InvalidIdx) return false;
        std::vector<std::size_t> pending{root};
        while (!pending.empty()) {
            const auto node = pending.back();
            pending.pop_back();
            if (hasBarrier[node]) return true;
            pending.insert(pending.end(), domChildren[node].begin(), domChildren[node].end());
        }
        return false;
    };

    std::unordered_set<const IrValue*> tracedValues;
    bool tracedWindow = false;
    bool tracedSplitState = false;
    std::vector<std::size_t> construct;
    std::vector<std::uint32_t> insideStamp(count, 0u);
    std::uint32_t insideGen = 0u;

    const auto markBroadcast = [&](std::size_t idx, bool& changed) {
        if (!canBroadcast[idx] || needsBroadcast[idx]) return;
        needsBroadcast[idx] = 1u;
        hasBarrier[idx] = 1u;
        changed = true;
        std::vector<const IrValue*> stack{blockInfo[idx].condition};
        while (!stack.empty()) {
            const IrValue* value = stack.back();
            stack.pop_back();
            if (value == nullptr) continue;
            value = value->Resolve();
            if (value->HasImmediate() || !tracedValues.insert(value).second) continue;
            const auto op = value->Opcode();
            if (op == IrOpcode::Phi) {
                if (const auto found = blockToIndex.find(value->Parent()); found != blockToIndex.end()) {
                    if (!hasBarrier[found->second] || !needsUniformMerge[found->second]) {
                        hasBarrier[found->second] = 1u;
                        needsUniformMerge[found->second] = 1u;
                        changed = true;
                    }
                }
            } else if (op == IrOpcode::LoadVectorWindow && !tracedWindow) {
                tracedWindow = true;
                for (const auto b : windowStoreBlocks) {
                    if (!hasBarrier[b]) {
                        hasBarrier[b] = 1u;
                        changed = true;
                    }
                }
            } else if (op == IrOpcode::LoadSplitState && !tracedSplitState) {
                tracedSplitState = true;
                for (const auto b : splitStateStoreBlocks) {
                    if (!hasBarrier[b]) {
                        hasBarrier[b] = 1u;
                        changed = true;
                    }
                }
            }
            for (std::size_t arg = 0; arg < value->ArgumentCount(); ++arg) stack.push_back(value->Argument(arg));
        }
    };

    for (bool changed = true; changed;) {
        changed = false;
        for (auto pos = order.size(); pos-- > 0u;) {
            const auto header = order[pos];
            const auto& term = blockInfo[header].terminator;
            if (!term.loopHeader && term.kind != TerminatorKind::ConditionalBranch) continue;
            const auto merge = indexOfId(term.mergeBlock);
            if (merge == InvalidIdx) continue;
            collectConstruct(header, merge, construct);
            ++insideGen;
            bool affectsBarrier = needsUniformMerge[merge] != 0u || (term.loopHeader && hasBarrier[header] != 0u);
            bool exits = false;
            for (const auto node : construct) {
                insideStamp[node] = insideGen;
                if (hasBarrier[node]) affectsBarrier = true;
                if (blockInfo[node].terminator.kind == TerminatorKind::Return) exits = true;
            }
            if (!affectsBarrier && exits && reachableHasBarrier(merge)) affectsBarrier = true;
            if (!affectsBarrier) {
                bool escapes = false;
                for (const auto node : construct) {
                    for (const auto succ : successors[node]) {
                        if (succ != merge && succ != header && insideStamp[succ] != insideGen) {
                            escapes = true;
                            break;
                        }
                    }
                    if (escapes) break;
                }
                if (escapes && domSubtreeHasBarrier(merge)) affectsBarrier = true;
            }
            if (!affectsBarrier) continue;
            markBroadcast(header, changed);
            const auto cont = term.loopHeader ? indexOfId(term.continueBlock) : InvalidIdx;
            for (const auto node : construct) {
                if (!canBroadcast[node] || needsBroadcast[node]) continue;
                for (const auto succ : successors[node]) {
                    if (succ == merge || (cont != InvalidIdx && succ == cont)) {
                        markBroadcast(node, changed);
                        break;
                    }
                }
            }
        }
    }

    for (std::size_t index = 0; index < count; ++index) {
        if (needsBroadcast[index]) state.spannedBroadcastBlocks.insert(blockInfo[index].id);
    }
}

}