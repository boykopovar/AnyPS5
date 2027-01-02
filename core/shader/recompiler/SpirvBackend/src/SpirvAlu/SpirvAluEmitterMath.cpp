#include "SpirvBackend/SpirvEmitterInstructions.hpp"
#include "SpirvBackend/SpirvAnalysis.hpp"
#include "PipelineSpecialization.hpp"
#include "SpirvBackend/SpirvMemory/SpirvBufferAccess.hpp"
#include "SpirvBackend/SpirvMemory/SpirvSubgroup.hpp"
#include "IntermediateRepresentation/IrBlock.hpp"
#include "IntermediateRepresentation/IrValue.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include <spirv/unified1/GLSL.std.450.h>
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <initializer_list>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ShaderRecompiler {
namespace {

struct Pair {
    std::uint32_t low = 0;
    std::uint32_t high = 0;
};

std::uint32_t Exact(SpirvEmitterState& state, std::uint32_t result) {
    state.module.AddAnnotation(spv::OpDecorate, result, spv::DecorationNoContraction);
    return result;
}

Pair ExtractPair(SpirvEmitterState& state, std::uint32_t value) {
    Pair result{state.module.AllocateId(), state.module.AllocateId()};
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), result.low, value, 0u);
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), result.high, value, 1u);
    return result;
}

std::uint32_t MakePair(SpirvEmitterState& state, std::uint32_t low, std::uint32_t high) {
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeU64(state), result, low, high);
    return result;
}

std::uint32_t CompareEqual64(SpirvEmitterState& state, std::uint32_t lhsValue, std::uint32_t rhsValue, bool notEqual) {
    const auto compare = Binary(state, notEqual ? spv::OpINotEqual : spv::OpIEqual, TypeBoolVector(state, 2), lhsValue, rhsValue);
    return Unary(state, notEqual ? spv::OpAny : spv::OpAll, TypeBool(state), compare);
}

std::uint32_t CompareOrdered64(SpirvEmitterState& state, std::uint32_t lhsValue, std::uint32_t rhsValue, spv::Op highCompare, spv::Op lowCompare) {
    const auto lhs = ExtractPair(state, lhsValue);
    const auto rhs = ExtractPair(state, rhsValue);
    const auto highEqual = Binary(state, spv::OpIEqual, TypeBool(state), lhs.high, rhs.high);
    const auto highResult = Binary(state, highCompare, TypeBool(state), lhs.high, rhs.high);
    const auto lowResult = Binary(state, lowCompare, TypeBool(state), lhs.low, rhs.low);
    const auto lowPath = Binary(state, spv::OpLogicalAnd, TypeBool(state), highEqual, lowResult);
    return Binary(state, spv::OpLogicalOr, TypeBool(state), highResult, lowPath);
}

std::uint32_t EmitMulHigh(SpirvEmitterState& state, std::uint32_t lhs, std::uint32_t rhs, bool signedValue) {
    const auto pairType = TypeU32Pair(state);
    const auto extended = state.module.AllocateId();
    state.module.AddFunction(spv::OpUMulExtended, pairType, extended, lhs, rhs);
    const auto high = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), high, extended, 1u);
    if (!signedValue) return high;
    const auto aNeg = Binary(state, spv::OpSLessThan, TypeBool(state), lhs, ConstantU32(state, 0u));
    const auto bNeg = Binary(state, spv::OpSLessThan, TypeBool(state), rhs, ConstantU32(state, 0u));
    const auto corrA = Select(state, TypeU32(state), aNeg, rhs, ConstantU32(state, 0u));
    const auto corrB = Select(state, TypeU32(state), bNeg, lhs, ConstantU32(state, 0u));
    return Binary(state, spv::OpISub, TypeU32(state), high, Binary(state, spv::OpIAdd, TypeU32(state), corrA, corrB));
}

std::uint32_t EmitShift64(SpirvEmitterState& state, spv::Op opcode, std::uint32_t value, std::uint32_t shift) {
    const auto pair = ExtractPair(state, value);
    const auto amount = EmitAndConstant(state, shift, 63u);
    const auto wordShift = EmitAndConstant(state, amount, 31u);
    const auto atLeast32 = Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), amount, ConstantU32(state, 32u));
    const auto nonzero = Binary(state, spv::OpINotEqual, TypeBool(state), amount, ConstantU32(state, 0u));
    const auto carryCount = EmitAndConstant(state, Binary(state, spv::OpISub, TypeU32(state), ConstantU32(state, 32u), wordShift), 31u);
    if (opcode == spv::OpShiftLeftLogical) {
        const auto low = Binary(state, opcode, TypeU32(state), pair.low, wordShift);
        const auto carry = Select(state, TypeU32(state), nonzero, Binary(state, spv::OpShiftRightLogical, TypeU32(state), pair.low, carryCount), ConstantU32(state, 0u));
        const auto high = Binary(state, spv::OpBitwiseOr, TypeU32(state), Binary(state, opcode, TypeU32(state), pair.high, wordShift), carry);
        return MakePair(state, Select(state, TypeU32(state), atLeast32, ConstantU32(state, 0u), low), Select(state, TypeU32(state), atLeast32, low, high));
    }
    const auto high = Binary(state, opcode, TypeU32(state), pair.high, wordShift);
    const auto carry = Select(state, TypeU32(state), nonzero, Binary(state, spv::OpShiftLeftLogical, TypeU32(state), pair.high, carryCount), ConstantU32(state, 0u));
    const auto low = Binary(state, spv::OpBitwiseOr, TypeU32(state), Binary(state, spv::OpShiftRightLogical, TypeU32(state), pair.low, wordShift), carry);
    const auto fill = opcode == spv::OpShiftRightArithmetic ? Binary(state, opcode, TypeU32(state), pair.high, ConstantU32(state, 31u)) : ConstantU32(state, 0u);
    return MakePair(state, Select(state, TypeU32(state), atLeast32, high, low), Select(state, TypeU32(state), atLeast32, fill, high));
}

std::uint32_t EmitConstantShift64(SpirvEmitterState& state, spv::Op opcode, std::uint32_t value, std::uint32_t shift) {
    shift &= 63u;
    if (shift == 0u) {
        return value;
    }
    const auto pair = ExtractPair(state, value);
    if (opcode == spv::OpShiftLeftLogical) {
        if (shift < 32u) {
            const auto low = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), pair.low, ConstantU32(state, shift));
            const auto highShifted = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), pair.high, ConstantU32(state, shift));
            const auto lowCarry = Binary(state, spv::OpShiftRightLogical, TypeU32(state), pair.low, ConstantU32(state, 32u - shift));
            return MakePair(state, low, Binary(state, spv::OpBitwiseOr, TypeU32(state), highShifted, lowCarry));
        }
        const auto high = shift == 32u ? pair.low : Binary(state, spv::OpShiftLeftLogical, TypeU32(state), pair.low, ConstantU32(state, shift - 32u));
        return MakePair(state, ConstantU32(state, 0u), high);
    }
    if (shift < 32u) {
        const auto lowShifted = Binary(state, spv::OpShiftRightLogical, TypeU32(state), pair.low, ConstantU32(state, shift));
        const auto highCarry = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), pair.high, ConstantU32(state, 32u - shift));
        const auto low = Binary(state, spv::OpBitwiseOr, TypeU32(state), lowShifted, highCarry);
        return MakePair(state, low, Binary(state, opcode, TypeU32(state), pair.high, ConstantU32(state, shift)));
    }
    const auto high = opcode == spv::OpShiftRightArithmetic ? Binary(state, spv::OpShiftRightArithmetic, TypeU32(state), pair.high, ConstantU32(state, 31u)) : ConstantU32(state, 0u);
    const auto low = shift == 32u ? pair.high : Binary(state, opcode, TypeU32(state), pair.high, ConstantU32(state, shift - 32u));
    return MakePair(state, low, high);
}

std::uint32_t EmitMinMax3(SpirvEmitterState& state, std::uint32_t a, std::uint32_t b, std::uint32_t c, bool signedValue, bool maxValue) {
    const auto ab = signedValue ? EmitMinMaxI32Value(state, a, b, maxValue) : EmitMinMaxU32Value(state, a, b, maxValue);
    return signedValue ? EmitMinMaxI32Value(state, ab, c, maxValue) : EmitMinMaxU32Value(state, ab, c, maxValue);
}

std::uint32_t EmitMed3(SpirvEmitterState& state, std::uint32_t a, std::uint32_t b, std::uint32_t c, bool signedValue) {
    const auto minimum = EmitMinMax3(state, a, b, c, signedValue, false);
    const auto maximum = EmitMinMax3(state, a, b, c, signedValue, true);
    const auto ab = Binary(state, spv::OpIAdd, TypeU32(state), a, b);
    const auto abc = Binary(state, spv::OpIAdd, TypeU32(state), ab, c);
    return Binary(state, spv::OpISub, TypeU32(state), Binary(state, spv::OpISub, TypeU32(state), abc, minimum), maximum);
}

std::uint32_t EmitFMinMax3(SpirvEmitterState& state, std::uint32_t a, std::uint32_t b, std::uint32_t c, bool maxValue) {
    return EmitMinMaxF32Value(state, EmitMinMaxF32Value(state, a, b, maxValue), c, maxValue);
}

std::uint32_t EmitExt(SpirvEmitterState& state, std::uint32_t type, std::uint32_t opcode, std::initializer_list<std::uint32_t> args) {
    const auto result = state.module.AllocateId();
    std::vector<std::uint32_t> words{spv::OpExtInst, type, result, GlslStd450(state), opcode};
    words.insert(words.end(), args.begin(), args.end());
    state.module.AddFunction(words);
    return result;
}

namespace {

std::uint32_t ExactMul(SpirvEmitterState& state, std::uint32_t lhs, std::uint32_t rhs) {
    if (state.fusedExactArithmetic) return Exact(state, EmitExt(state, TypeF32(state), GLSLstd450Fma, {lhs, rhs, ConstantF32(state, 0x80000000u)}));
    return Exact(state, Binary(state, spv::OpFMul, TypeF32(state), lhs, rhs));
}

std::uint32_t ExactSub(SpirvEmitterState& state, std::uint32_t lhs, std::uint32_t rhs) {
    if (state.fusedExactArithmetic) return Exact(state, EmitExt(state, TypeF32(state), GLSLstd450Fma, {ConstantF32(state, 0xbf800000u), rhs, lhs}));
    return Exact(state, Binary(state, spv::OpFSub, TypeF32(state), lhs, rhs));
}

}

std::uint32_t EmitDppWriteCondition(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    const auto flags = inst.Flags<DppMoveFlags>();
    const auto lane = EmitSubgroupLocalInvocationId(state);
    const auto bankShift = state.module.AllocateId();
    const auto rowShift = state.module.AllocateId();
    const auto bank = state.module.AllocateId();
    const auto row = state.module.AllocateId();
    const auto bankBit = state.module.AllocateId();
    const auto rowBit = state.module.AllocateId();
    const auto bankHit = state.module.AllocateId();
    const auto rowHit = state.module.AllocateId();
    const auto bankOk = state.module.AllocateId();
    const auto rowOk = state.module.AllocateId();
    const auto masksOk = state.module.AllocateId();
    state.module.AddFunction(spv::OpShiftRightLogical, TypeU32(state), bankShift, lane, ConstantU32(state, 2u));
    state.module.AddFunction(spv::OpShiftRightLogical, TypeU32(state), rowShift, lane, ConstantU32(state, 4u));
    state.module.AddFunction(spv::OpBitwiseAnd, TypeU32(state), bank, bankShift, ConstantU32(state, 3u));
    state.module.AddFunction(spv::OpBitwiseAnd, TypeU32(state), row, rowShift, ConstantU32(state, 3u));
    state.module.AddFunction(spv::OpShiftLeftLogical, TypeU32(state), bankBit, ConstantU32(state, 1u), bank);
    state.module.AddFunction(spv::OpShiftLeftLogical, TypeU32(state), rowBit, ConstantU32(state, 1u), row);
    state.module.AddFunction(spv::OpBitwiseAnd, TypeU32(state), bankHit, ConstantU32(state, flags.bankMask), bankBit);
    state.module.AddFunction(spv::OpBitwiseAnd, TypeU32(state), rowHit, ConstantU32(state, flags.rowMask), rowBit);
    state.module.AddFunction(spv::OpINotEqual, TypeBool(state), bankOk, bankHit, ConstantU32(state, 0u));
    state.module.AddFunction(spv::OpINotEqual, TypeBool(state), rowOk, rowHit, ConstantU32(state, 0u));
    state.module.AddFunction(spv::OpLogicalAnd, TypeBool(state), masksOk, bankOk, rowOk);
    auto writable = masksOk;
    if (!flags.boundControl) {
        const auto target = EmitDppTargetLane(state, flags.control);
        const auto bounded = state.module.AllocateId();
        state.module.AddFunction(spv::OpLogicalAnd, TypeBool(state), bounded, writable, target.valid);
        writable = bounded;
        if (!flags.fetchInactive && (flags.control & DppMoveFlags::Lanes8) == 0u) {
            const auto sourceActive = DppQuadRead(state, flags.control) ? EmitDppQuadRead(state, TypeBool(state), ctx.Arg(inst, 2), flags.control) : EmitBallotLaneActiveBool(state, ctx.Ballot(inst.Argument(2)), target.lane);
            writable = Binary(state, spv::OpLogicalAnd, TypeBool(state), writable, sourceActive);
        }
    }
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpLogicalAnd, TypeBool(state), result, ctx.Arg(inst, 2), writable);
    return result;
}

std::uint32_t EmitDsMaskedLaneRead(SpirvEmitterState& state, std::uint32_t source, std::uint32_t target, std::uint32_t exec) {
    auto lane = target;
    if (state.laneCount == 2) {
        lane = Binary(state, spv::OpBitwiseAnd, TypeU32(state), lane, ConstantU32(state, 31u));
    }
    const auto shuffled = state.module.AllocateId();
    EmitSubgroupShuffleInHalf(state, TypeU32(state), shuffled, source, lane);
    const auto sourceExec = state.module.AllocateId();
    EmitSubgroupShuffleInHalf(state, TypeBool(state), sourceExec, exec, lane);
    const auto sourceActive = Binary(state, spv::OpLogicalAnd, TypeBool(state), sourceExec, EmitSubgroupLaneActiveBool(state, lane));
    return Select(state, TypeU32(state), sourceActive, shuffled, ConstantU32(state, 0u));
}

bool HostSubgroupNarrowerThanWave(const SpirvEmitterState& state) {
    return state.program.Resources().stage != IrShaderStage::Compute && !state.narrowWaveExchange && state.laneCount == 1u && state.hostSubgroupSize < state.program.WaveSize();
}

[[noreturn]] void FailOutsideHostSubgroup(const SpirvValueEmitContext& ctx, const IrValue& inst, const std::string& access) {
    const auto& state = ctx.state;
    ctx.Fail(inst, (access + " is outside the " + std::to_string(state.hostSubgroupSize) + "-lane host subgroup that runs this wave" + std::to_string(state.program.WaveSize()) + " program at one lane per invocation").c_str());
}

bool OneLaneWave(const SpirvEmitterState& state) {
    return HostSubgroupNarrowerThanWave(state) && HostSubgroupSingleLane(state);
}

struct WaveReduction {
    IrOpcode opcode;
    std::uint32_t identity;
    spv::Op reduce;
    bool floating = false;
};

constexpr std::array<WaveReduction, 9> WaveReductions{{
    {IrOpcode::UMin32, 0xffffffffu, spv::OpGroupNonUniformUMin},
    {IrOpcode::UMax32, 0u, spv::OpGroupNonUniformUMax},
    {IrOpcode::SMin32, 0x7fffffffu, spv::OpGroupNonUniformSMin},
    {IrOpcode::SMax32, 0x80000000u, spv::OpGroupNonUniformSMax},
    {IrOpcode::IAdd32, 0u, spv::OpGroupNonUniformIAdd},
    {IrOpcode::BitwiseAnd32, 0xffffffffu, spv::OpGroupNonUniformBitwiseAnd},
    {IrOpcode::BitwiseOr32, 0u, spv::OpGroupNonUniformBitwiseOr},
    {IrOpcode::FPMin32, 0x7f800000u, spv::OpNop, true},
    {IrOpcode::FPMax32, 0xff800000u, spv::OpNop, true},
}};

struct HalfWaveScan {
    const WaveReduction* reduction = nullptr;
    const IrValue* source = nullptr;
    bool helperKeys = false;
};

const IrValue* StoredWindowValue(const IrValue* load) {
    const auto* slot = load->Argument(0)->Resolve();
    const auto* block = load->Parent();
    if (slot == nullptr || !slot->HasImmediate() || block == nullptr) return nullptr;
    const auto& instructions = block->Instructions();
    auto at = std::find(instructions.begin(), instructions.end(), load);
    if (at == instructions.end()) return nullptr;
    while (at != instructions.begin()) {
        const auto* previous = *--at;
        if (previous->HasImmediate() || previous->Opcode() != IrOpcode::StoreVectorWindow) continue;
        const auto* stored = previous->Argument(0)->Resolve();
        if (stored == nullptr || !stored->HasImmediate()) return nullptr;
        if (stored->ImmediateU32() == slot->ImmediateU32()) return previous->Argument(1)->Resolve();
    }
    return nullptr;
}

const IrValue* Resolved(const IrValue* value) {
    value = value != nullptr ? value->Resolve() : nullptr;
    while (value != nullptr && !value->HasImmediate() && value->Opcode() == IrOpcode::LoadVectorWindow) {
        const auto* stored = StoredWindowValue(value);
        if (stored == nullptr) break;
        value = stored;
    }
    return value;
}

bool Is(const IrValue* value, IrOpcode opcode) {
    return value != nullptr && !value->HasImmediate() && value->Opcode() == opcode;
}

bool IsU32(const IrValue* value, std::uint32_t expected) {
    const auto* resolved = Resolved(value);
    return resolved != nullptr && resolved->HasImmediate() && resolved->Type() == IrType::U32 && resolved->ImmediateU32() == expected;
}

template<typename TMatch>
bool EitherOrder(const IrValue* value, TMatch&& match) {
    return match(Resolved(value->Argument(0)), Resolved(value->Argument(1))) || match(Resolved(value->Argument(1)), Resolved(value->Argument(0)));
}

template<typename TMatch>
bool EitherOrder(const std::array<const IrValue*, 2>& operands, TMatch&& match) {
    return match(operands[0], operands[1]) || match(operands[1], operands[0]);
}

std::optional<std::array<const IrValue*, 2>> LaneBitWords(const IrValue* bit) {
    const IrValue* masked = nullptr;
    const IrValue* shifted = nullptr;
    if (!Is(bit, IrOpcode::INotEqual32) || !EitherOrder(bit, [&](const IrValue* value, const IrValue* zero) { masked = value; return IsU32(zero, 0u) && Is(value, IrOpcode::BitwiseAnd32); })) return std::nullopt;
    if (!EitherOrder(masked, [&](const IrValue* value, const IrValue* one) { shifted = value; return IsU32(one, 1u) && Is(value, IrOpcode::ShiftRightLogical32); })) return std::nullopt;
    const auto* index = Resolved(shifted->Argument(1));
    if (!Is(index, IrOpcode::BitwiseAnd32) || !EitherOrder(index, [](const IrValue* lane, const IrValue* mask) { return Is(lane, IrOpcode::LaneId) && IsU32(mask, 31u); })) return std::nullopt;
    const auto* word = Resolved(shifted->Argument(0));
    if (!Is(word, IrOpcode::SelectU32)) return std::array<const IrValue*, 2>{word, word};
    const auto* low = Resolved(word->Argument(0));
    if (!Is(low, IrOpcode::ULessThan32) || !Is(Resolved(low->Argument(0)), IrOpcode::LaneId) || !IsU32(low->Argument(1), 32u)) return std::nullopt;
    return std::array<const IrValue*, 2>{Resolved(word->Argument(1)), Resolved(word->Argument(2))};
}

bool AllOnesWord(const IrValue* word) {
    if (IsU32(word, 0xffffffffu)) return true;
    return Is(word, IrOpcode::BitwiseOr32) && EitherOrder(word, [](const IrValue* inverted, const IrValue* other) {
        return AllOnesWord(inverted) || (Is(inverted, IrOpcode::BitwiseNot32) && Resolved(inverted->Argument(0)) == other);
    });
}

bool AllLanesBit(const IrValue* bit) {
    bit = Resolved(bit);
    if (Is(bit, IrOpcode::LogicalOr) && EitherOrder(bit, [](const IrValue* inverted, const IrValue* other) { return Is(inverted, IrOpcode::LogicalNot) && Resolved(inverted->Argument(0)) == other; })) return true;
    const auto words = LaneBitWords(bit);
    return words && AllOnesWord((*words)[0]) && AllOnesWord((*words)[1]);
}

bool HelperTest(const IrValue* predicate) {
    return Is(predicate, IrOpcode::IEqual32) && EitherOrder(predicate, [](const IrValue* builtin, const IrValue* zero) { return IsU32(zero, 0u) && Is(builtin, IrOpcode::GetBuiltin) && IsU32(builtin->Argument(0), static_cast<std::uint32_t>(StageInputKind::HelperInvocation)) && IsU32(builtin->Argument(1), 0u); });
}

bool HelperOrFalseConjunct(const IrValue* bit) {
    bit = Resolved(bit);
    if (bit == nullptr) return false;
    if (bit->HasImmediate()) return bit->Type() == IrType::Bool && !bit->ImmediateBool();
    if (Is(bit, IrOpcode::LogicalAnd)) return HelperOrFalseConjunct(bit->Argument(0)) || HelperOrFalseConjunct(bit->Argument(1));
    return HelperTest(bit);
}

bool EveryInvocationEnters(IrShaderStage stage) {
    return stage == IrShaderStage::Vertex || stage == IrShaderStage::Local || stage == IrShaderStage::TessellationControl || stage == IrShaderStage::TessellationEvaluation;
}

class EntryLaneWalk {
public:
    explicit EntryLaneWalk(IrShaderStage stage) : everyInvocationEnters(EveryInvocationEnters(stage)) {}

    bool ZeroBit(const IrValue* bit) {
        return Prove(bit, Proof::ZeroBit, [this](const IrValue* value) {
            if (value->HasImmediate()) return value->Type() == IrType::Bool && !value->ImmediateBool();
            if (Is(value, IrOpcode::LogicalAnd)) return HelperOrFalseConjunct(value) || ZeroBit(value->Argument(0)) || ZeroBit(value->Argument(1));
            if (Is(value, IrOpcode::SelectU1)) {
                const auto before = dependency;
                const auto mark = created;
                if (ZeroBit(value->Argument(1)) && ZeroBit(value->Argument(2))) return true;
                dependency = before;
                std::erase_if(assumed, [mark](const auto& entry) { return entry.second.order >= mark; });
                return ZeroBitOnEveryEdge(value);
            }
            if (Is(value, IrOpcode::Phi)) return Incoming(value, [this](const IrValue* incoming) { return ZeroBit(incoming); });
            if (Is(value, IrOpcode::IEqual32)) return HelperTest(value);
            const auto words = LaneBitWords(value);
            return words && Word((*words)[0], 0u) && Word((*words)[1], 1u);
        });
    }

private:
    enum class Proof : std::uint8_t { ZeroBit, NotHelper, LowWord, HighWord, LowWord64, HighWord64 };
    using Key = std::pair<const IrValue*, Proof>;
    struct Assumption {
        std::size_t depth;
        std::uint64_t order;
    };
    static constexpr std::size_t Unbounded = static_cast<std::size_t>(-1);

    bool Spend() {
        if (budget == 0u) return false;
        --budget;
        return true;
    }

    static const IrValue* EdgeFlag(const IrValue* value) {
        const auto* flag = Resolved(value);
        if (!Is(flag, IrOpcode::Phi) || flag->Parent() == nullptr || flag->ArgumentCount() == 0u || flag->PhiBlockCount() != flag->ArgumentCount()) return nullptr;
        for (std::size_t index = 0; index < flag->ArgumentCount(); ++index) {
            const auto* arm = Resolved(flag->Argument(index));
            if (arm == nullptr || !arm->HasImmediate() || arm->Type() != IrType::Bool) return nullptr;
        }
        return flag;
    }

    static const IrValue* ArmFrom(const IrValue* phi, const IrBlock* edge) {
        if (phi->PhiBlockCount() != phi->ArgumentCount()) return nullptr;
        for (std::size_t index = 0; index < phi->ArgumentCount(); ++index) {
            if (phi->PhiBlock(index) == edge) return phi->Argument(index);
        }
        return nullptr;
    }

    bool ZeroBitOnEveryEdge(const IrValue* select) {
        const auto* flag = EdgeFlag(select->Argument(0));
        if (flag == nullptr) return false;
        for (std::size_t index = 0; index < flag->ArgumentCount(); ++index) {
            if (!ZeroBitOnEdge(select, flag->Parent(), flag->PhiBlock(index))) return false;
        }
        return true;
    }

    bool ZeroBitOnEdge(const IrValue* value, const IrBlock* junction, const IrBlock* edge) {
        value = Resolved(value);
        if (value == nullptr || !Spend()) return false;
        if (value->HasImmediate()) return value->Type() == IrType::Bool && !value->ImmediateBool();
        if (Is(value, IrOpcode::Phi) && value->Parent() == junction) {
            const auto* arm = ArmFrom(value, edge);
            return arm != nullptr && ZeroBit(arm);
        }
        if (Is(value, IrOpcode::LogicalAnd)) return HelperOrFalseConjunct(value) || ZeroBitOnEdge(value->Argument(0), junction, edge) || ZeroBitOnEdge(value->Argument(1), junction, edge);
        if (Is(value, IrOpcode::SelectU1)) {
            const auto* flag = Resolved(value->Argument(0));
            if (Is(flag, IrOpcode::Phi) && flag->Parent() == junction) {
                const auto* taken = ArmFrom(flag, edge);
                taken = Resolved(taken);
                if (taken == nullptr || !taken->HasImmediate() || taken->Type() != IrType::Bool) return false;
                return ZeroBitOnEdge(value->Argument(taken->ImmediateBool() ? 1 : 2), junction, edge);
            }
            return ZeroBitOnEdge(value->Argument(1), junction, edge) && ZeroBitOnEdge(value->Argument(2), junction, edge);
        }
        if (const auto words = LaneBitWords(value)) return WordOnEdge((*words)[0], 0u, junction, edge) && WordOnEdge((*words)[1], 1u, junction, edge);
        return ZeroBit(value);
    }

    bool WordOnEdge(const IrValue* word, std::uint32_t half, const IrBlock* junction, const IrBlock* edge) {
        word = Resolved(word);
        if (word == nullptr || !Spend()) return false;
        if (Is(word, IrOpcode::Phi) && word->Parent() == junction) {
            const auto* arm = ArmFrom(word, edge);
            return arm != nullptr && Word(arm, half);
        }
        if (Is(word, IrOpcode::BitwiseAnd32)) return WordOnEdge(word->Argument(0), half, junction, edge) || WordOnEdge(word->Argument(1), half, junction, edge);
        if (Is(word, IrOpcode::BitwiseOr32)) return WordOnEdge(word->Argument(0), half, junction, edge) && WordOnEdge(word->Argument(1), half, junction, edge);
        if (Is(word, IrOpcode::CompositeExtractU64)) return IsU32(word->Argument(1), half) && Word64OnEdge(word->Argument(0), half, junction, edge);
        return Word(word, half);
    }

    bool Word64OnEdge(const IrValue* mask, std::uint32_t half, const IrBlock* junction, const IrBlock* edge) {
        mask = Resolved(mask);
        if (mask == nullptr || !Spend()) return false;
        if (Is(mask, IrOpcode::Phi) && mask->Parent() == junction) {
            const auto* arm = ArmFrom(mask, edge);
            return arm != nullptr && Word64(arm, half);
        }
        if (Is(mask, IrOpcode::CompositeConstructU64)) return WordOnEdge(mask->Argument(half), half, junction, edge);
        return Word64(mask, half);
    }

    template<typename TCheck>
    bool Prove(const IrValue* value, Proof proof, TCheck&& check) {
        value = Resolved(value);
        if (value == nullptr) return false;
        const Key key{value, proof};
        if (const auto found = settled.find(key); found != settled.end()) return found->second;
        if (const auto found = active.find(key); found != active.end()) return Assume(found->second);
        if (const auto found = assumed.find(key); found != assumed.end()) return Assume(found->second.depth);
        if (!Spend()) return false;
        const auto outer = dependency;
        const auto depth = active.size();
        const auto mark = created;
        dependency = Unbounded;
        active.emplace(key, depth);
        const bool result = check(value);
        active.erase(key);
        const auto inner = dependency;
        const bool holds = result && inner >= depth;
        for (auto entry = assumed.begin(); entry != assumed.end();) {
            if (entry->second.order < mark) {
                ++entry;
                continue;
            }
            if (result && !holds) {
                entry->second.depth = std::min(entry->second.depth, inner);
                ++entry;
                continue;
            }
            if (holds) settled.emplace(entry->first, true);
            entry = assumed.erase(entry);
        }
        if (result && !holds) assumed.emplace(key, Assumption{inner, created++});
        else settled.emplace(key, result);
        dependency = result && !holds ? std::min(outer, inner) : outer;
        return result;
    }

    bool Assume(std::size_t depth) {
        dependency = std::min(dependency, depth);
        return true;
    }

    bool NotHelper(const IrValue* predicate) {
        return Prove(predicate, Proof::NotHelper, [this](const IrValue* value) {
            if (value->HasImmediate()) return everyInvocationEnters && value->Type() == IrType::Bool && value->ImmediateBool();
            switch (value->Opcode()) {
                case IrOpcode::LogicalAnd: return NotHelper(value->Argument(0)) || NotHelper(value->Argument(1));
                case IrOpcode::IEqual32: return HelperTest(value);
                default: return ZeroBit(value);
            }
        });
    }

    bool Word(const IrValue* word, std::uint32_t half) {
        return Prove(word, half == 0u ? Proof::LowWord : Proof::HighWord, [this, half](const IrValue* value) {
            if (value->HasImmediate()) return IsU32(value, 0u);
            switch (value->Opcode()) {
                case IrOpcode::CompositeExtractU32x4: {
                    const auto* ballot = Resolved(value->Argument(0));
                    return IsU32(value->Argument(1), half) && Is(ballot, IrOpcode::Ballot) && NotHelper(ballot->Argument(0));
                }
                case IrOpcode::CompositeExtractU64: return IsU32(value->Argument(1), half) && Word64(value->Argument(0), half);
                case IrOpcode::BitwiseAnd32: return Word(value->Argument(0), half) || Word(value->Argument(1), half);
                case IrOpcode::BitwiseOr32: return Word(value->Argument(0), half) && Word(value->Argument(1), half);
                case IrOpcode::Phi: return Incoming(value, [this, half](const IrValue* incoming) { return Word(incoming, half); });
                default: return false;
            }
        });
    }

    bool Word64(const IrValue* mask, std::uint32_t half) {
        return Prove(mask, half == 0u ? Proof::LowWord64 : Proof::HighWord64, [this, half](const IrValue* value) {
            if (value->HasImmediate()) return value->Type() == IrType::U64 && static_cast<std::uint32_t>(value->ImmediateU64() >> (32u * half)) == 0u;
            switch (value->Opcode()) {
                case IrOpcode::CompositeConstructU64: return Word(value->Argument(half), half);
                case IrOpcode::Phi: return Incoming(value, [this, half](const IrValue* incoming) { return Word64(incoming, half); });
                default: return false;
            }
        });
    }

    template<typename TCheck>
    static bool Incoming(const IrValue* phi, TCheck&& check) {
        bool result = phi->ArgumentCount() != 0u;
        for (std::size_t index = 0; result && index < phi->ArgumentCount(); ++index) result = check(phi->Argument(index));
        return result;
    }

    bool everyInvocationEnters;
    std::map<Key, std::size_t> active;
    std::map<Key, Assumption> assumed;
    std::map<Key, bool> settled;
    std::size_t dependency = Unbounded;
    std::uint64_t created = 0u;
    std::uint32_t budget = 2048u;
};

bool EveryLaneBit(const IrValue* bit, bool constantTrue) {
    const auto* resolved = Resolved(bit);
    if (constantTrue && resolved != nullptr && resolved->HasImmediate()) return resolved->Type() == IrType::Bool && resolved->ImmediateBool();
    return AllLanesBit(resolved);
}

bool WritesEveryLane(const IrValue& update) {
    const auto flags = update.Flags<DppMoveFlags>();
    return flags.boundControl && flags.rowMask == 0xfu && flags.bankMask == 0xfu && EveryLaneBit(update.Argument(2), true);
}

bool KeepsNoOldValue(const IrValue& permlane) {
    const auto flags = permlane.Flags<PermlaneFlags>();
    return flags.fetchInactive || flags.boundControl || EveryLaneBit(permlane.Argument(3), true);
}

bool UpperLaneTest(const IrValue* bit) {
    const auto* compare = Resolved(bit);
    return Is(compare, IrOpcode::UGreaterThanEqual32) && Is(Resolved(compare->Argument(0)), IrOpcode::LaneId) && IsU32(compare->Argument(1), 32u);
}

class UpperLaneWalk {
public:
    explicit UpperLaneWalk(IrShaderStage stage) : enters(EveryInvocationEnters(stage)), laneIndexed(enters && stage != IrShaderStage::TessellationControl) {}

    bool ZeroValue(const IrValue* value) {
        value = Resolved(value);
        if (!enters || value == nullptr || !spend()) return false;
        if (value->HasImmediate()) return IsU32(value, 0u);
        if (zeroValues.contains(value)) return true;
        bool zero = false;
        switch (value->Opcode()) {
            case IrOpcode::SelectU32: zero = ZeroValue(value->Argument(2)) && (zeroBit(value->Argument(0)) || ZeroValue(value->Argument(1))); break;
            case IrOpcode::BitwiseOr32: zero = ZeroValue(value->Argument(0)) && ZeroValue(value->Argument(1)); break;
            case IrOpcode::DppMoveU32: zero = ZeroValue(value->Argument(0)); break;
            case IrOpcode::DppUpdateU32: zero = ZeroValue(value->Argument(0)) && (WritesEveryLane(*value) || ZeroValue(value->Argument(1))); break;
            case IrOpcode::Permlane16U32: zero = ZeroValue(value->Argument(0)) && (KeepsNoOldValue(*value) || ZeroValue(value->Argument(4))); break;
            case IrOpcode::Phi: zero = incoming(value, [this](const IrValue* source) { return ZeroValue(source); }); break;
            default: break;
        }
        if (zero && phis.empty()) zeroValues.insert(value);
        return zero;
    }

private:
    bool spend() {
        if (budget == 0u) return false;
        --budget;
        return true;
    }

    bool zeroBit(const IrValue* bit) {
        bit = Resolved(bit);
        if (bit == nullptr || !spend()) return false;
        if (bit->HasImmediate()) return bit->Type() == IrType::Bool && !bit->ImmediateBool();
        switch (bit->Opcode()) {
            case IrOpcode::LogicalAnd: return zeroBit(bit->Argument(0)) || zeroBit(bit->Argument(1));
            case IrOpcode::SelectU1: return zeroBit(bit->Argument(2)) && (zeroBit(bit->Argument(0)) || zeroBit(bit->Argument(1)));
            case IrOpcode::Phi: return incoming(bit, [this](const IrValue* source) { return zeroBit(source); });
            case IrOpcode::INotEqual32: return EitherOrder(bit, [this](const IrValue* value, const IrValue* zero) { return IsU32(zero, 0u) && ZeroValue(value); });
            case IrOpcode::ULessThan32: return belowUpperLanes(bit->Argument(0), bit->Argument(1));
            case IrOpcode::UGreaterThan32: return belowUpperLanes(bit->Argument(1), bit->Argument(0));
            default: return false;
        }
    }

    bool belowUpperLanes(const IrValue* index, const IrValue* bound) {
        const auto* limit = Resolved(bound);
        return limit != nullptr && limit->HasImmediate() && limit->Type() == IrType::U32 && limit->ImmediateU32() <= 32u && upperLaneIndex(index);
    }

    bool upperLaneIndex(const IrValue* index) {
        index = Resolved(index);
        if (!laneIndexed || index == nullptr || !spend()) return false;
        if (Is(index, IrOpcode::LaneId)) return true;
        if (Is(index, IrOpcode::BitCount32)) {
            const auto* mask = Resolved(index->Argument(0));
            return Is(mask, IrOpcode::SelectU32) && IsU32(mask->Argument(1), 0xffffffffu) && UpperLaneTest(mask->Argument(0));
        }
        return Is(index, IrOpcode::IAdd32) && EitherOrder(index, [this](const IrValue* counted, const IrValue* added) { return Is(added, IrOpcode::BitCount32) && upperLaneIndex(counted); });
    }

    template<typename TCheck>
    bool incoming(const IrValue* phi, TCheck&& check) {
        if (!phis.insert(phi).second) return true;
        bool result = phi->ArgumentCount() != 0u;
        for (std::size_t index = 0; result && index < phi->ArgumentCount(); ++index) result = check(phi->Argument(index));
        phis.erase(phi);
        return result;
    }

    bool enters;
    bool laneIndexed;
    std::unordered_set<const IrValue*> zeroValues;
    std::unordered_set<const IrValue*> phis;
    std::uint32_t budget = 1024u;
};

class OwnLaneSelectorWalk {
public:
    explicit OwnLaneSelectorWalk(const IrProgram& program) : program(program) {}

    bool Selector(const IrValue* value, const IrBlock* reader) {
        value = Resolved(value);
        if (Is(value, IrOpcode::FindILsb32)) return ownMask(value->Argument(0), reader);
        if (!Is(value, IrOpcode::SelectU32)) return false;
        const auto* first = Resolved(value->Argument(1));
        const auto* test = Resolved(value->Argument(0));
        if (!Is(first, IrOpcode::FindILsb32) || !Is(test, IrOpcode::INotEqual32)) return false;
        const auto* mask = Resolved(first->Argument(0));
        return EitherOrder(test, [mask](const IrValue* word, const IrValue* zero) { return word == mask && IsU32(zero, 0u); }) && ownMask(mask, reader);
    }

    bool Address(const IrValue* value) {
        value = Resolved(value);
        return Is(value, IrOpcode::ShiftLeftLogical32) && IsU32(value->Argument(1), 2u) && walk(value->Argument(0), LaneKind);
    }

private:
    static constexpr std::uint32_t LowKind = 0u;
    static constexpr std::uint32_t HighKind = 1u;
    static constexpr std::uint32_t OwnBitKind = 2u;
    static constexpr std::uint32_t NonEmptyKind = 3u;
    static constexpr std::uint32_t LaneKind = 4u;

    bool ownMask(const IrValue* mask, const IrBlock* reader) {
        return walk(mask, LowKind) && nonEmpty(mask, reader, nullptr);
    }

    bool walk(const IrValue* value, std::uint32_t kind) {
        value = Resolved(value);
        if (value == nullptr || !spend()) return false;
        const std::pair<const IrValue*, std::uint32_t> key{value, kind};
        if (const auto found = known.find(key); found != known.end()) return found->second;
        bool result = false;
        if (Is(value, IrOpcode::Phi)) {
            if (!assumed.insert(key).second) return true;
            result = value->ArgumentCount() != 0u;
            for (std::size_t index = 0; result && index < value->ArgumentCount(); ++index) {
                result = kind == NonEmptyKind ? nonEmpty(value->Argument(index), value->PhiBlock(index), value->Parent()) : walk(value->Argument(index), kind);
            }
            assumed.erase(key);
        } else if (kind == OwnBitKind) {
            result = holdsOwnBit(value);
        } else if (kind == LaneKind) {
            result = lane(value);
        } else if (kind != NonEmptyKind) {
            result = ownWord(value, kind);
        }
        if (!result || assumed.empty()) known.emplace(key, result);
        return result;
    }

    bool nonEmpty(const IrValue* word, const IrBlock* block, const IrBlock* entered) {
        word = Resolved(word);
        if (word == nullptr) return false;
        if (walk(word, OwnBitKind)) return true;
        for (const IrBlock* at = block; at != nullptr && spend(); entered = at, at = at->Predecessors().front()) {
            if (entered != nullptr && tested(at, entered, word)) return true;
            if (at == word->Parent() || at->Predecessors().size() != 1u) break;
        }
        return walk(word, NonEmptyKind);
    }

    bool tested(const IrBlock* from, const IrBlock* to, const IrValue* word) {
        const auto& blocks = program.BlockOrder();
        const auto& infos = program.Metadata().blockInfo;
        if (blocks.size() != infos.size()) return false;
        const auto at = std::ranges::find(blocks, from);
        if (at == blocks.end()) return false;
        const auto& info = infos[static_cast<std::size_t>(at - blocks.begin())];
        if (info.terminator.kind != TerminatorKind::ConditionalBranch || info.condition == nullptr) return false;
        const auto target = [&](std::uint32_t id) -> const IrBlock* {
            const auto found = std::ranges::find(infos, id, &BlockInfo::id);
            return found == infos.end() ? nullptr : blocks[static_cast<std::size_t>(found - infos.begin())];
        };
        const auto* taken = target(info.terminator.trueBlock);
        const auto* skipped = target(info.terminator.falseBlock);
        if (taken == skipped || (to != taken && to != skipped)) return false;
        return implies(info.condition, to == taken, word);
    }

    bool implies(const IrValue* condition, bool holds, const IrValue* word) {
        condition = Resolved(condition);
        if (condition == nullptr || !spend()) return false;
        if (Is(condition, IrOpcode::LogicalNot)) return implies(condition->Argument(0), !holds, word);
        if (Is(condition, holds ? IrOpcode::LogicalAnd : IrOpcode::LogicalOr)) return implies(condition->Argument(0), holds, word) || implies(condition->Argument(1), holds, word);
        const bool nonZero = holds ? Is(condition, IrOpcode::INotEqual32) || Is(condition, IrOpcode::INotEqual64) : Is(condition, IrOpcode::IEqual32) || Is(condition, IrOpcode::IEqual64);
        return nonZero && EitherOrder(condition, [&](const IrValue* value, const IrValue* zero) { return ZeroImmediate(zero) && holdsWord(value, word); });
    }

    bool holdsWord(const IrValue* value, const IrValue* word) {
        if (value == word) return true;
        if (Is(value, IrOpcode::CompositeConstructU64)) return Resolved(value->Argument(0)) == word && walk(value->Argument(1), HighKind);
        return Is(value, IrOpcode::BitwiseOr32) && EitherOrder(value, [&](const IrValue* low, const IrValue* high) { return low == word && walk(high, HighKind); });
    }

    static bool ZeroImmediate(const IrValue* value) {
        return value != nullptr && value->HasImmediate() && ((value->Type() == IrType::U32 && value->ImmediateU32() == 0u) || (value->Type() == IrType::U64 && value->ImmediateU64() == 0u));
    }

    bool holdsOwnBit(const IrValue* word) {
        if (word->HasImmediate()) return word->Type() == IrType::U32 && (word->ImmediateU32() & 1u) != 0u;
        switch (word->Opcode()) {
            case IrOpcode::CompositeExtractU32x4: {
                const auto* ballot = Resolved(word->Argument(0));
                const auto* active = Is(ballot, IrOpcode::Ballot) ? Resolved(ballot->Argument(0)) : nullptr;
                return active != nullptr && active->HasImmediate() && active->Type() == IrType::Bool && active->ImmediateBool() && IsU32(word->Argument(1), 0u);
            }
            case IrOpcode::BitwiseAnd32: return walk(word->Argument(0), OwnBitKind) && walk(word->Argument(1), OwnBitKind);
            case IrOpcode::BitwiseOr32: return walk(word->Argument(0), OwnBitKind) || walk(word->Argument(1), OwnBitKind);
            case IrOpcode::SelectU32: return walk(word->Argument(1), OwnBitKind) && walk(word->Argument(2), OwnBitKind);
            default: return false;
        }
    }

    bool lane(const IrValue* value) {
        if (Is(value, IrOpcode::LaneId)) return true;
        if (Is(value, IrOpcode::BitwiseAnd32)) return walk(value->Argument(0), LaneKind) || walk(value->Argument(1), LaneKind);
        return Is(value, IrOpcode::SelectU32) && firstActive(value);
    }

    bool firstActive(const IrValue* select) {
        const auto* test = Resolved(select->Argument(0));
        const IrValue* mask = nullptr;
        if (!Is(test, IrOpcode::INotEqual32) || !EitherOrder(test, [&](const IrValue* word, const IrValue* zero) { mask = word; return IsU32(zero, 0u); }) || !walk(mask, LowKind) || !walk(select->Argument(2), LaneKind)) return false;
        const auto first = [mask](const IrValue* value) { return Is(value, IrOpcode::FindILsb32) && Resolved(value->Argument(0)) == mask; };
        const auto* taken = Resolved(select->Argument(1));
        return first(taken) || (Is(taken, IrOpcode::IAdd32) && EitherOrder(taken, [&](const IrValue* base, const IrValue* found) { return first(found) && walk(base, LaneKind); }));
    }

    bool ownWord(const IrValue* word, std::uint32_t half) {
        if (word->HasImmediate()) return word->Type() == IrType::U32 && (word->ImmediateU32() & (half == LowKind ? ~1u : ~0u)) == 0u;
        switch (word->Opcode()) {
            case IrOpcode::CompositeExtractU32x4: {
                const auto* index = Resolved(word->Argument(1));
                return Is(Resolved(word->Argument(0)), IrOpcode::Ballot) && index != nullptr && index->HasImmediate() && (half == LowKind || index->ImmediateU32() != 0u);
            }
            case IrOpcode::BitwiseAnd32: return walk(word->Argument(0), half) || walk(word->Argument(1), half);
            case IrOpcode::BitwiseOr32:
            case IrOpcode::BitwiseXor32: return walk(word->Argument(0), half) && walk(word->Argument(1), half);
            case IrOpcode::SelectU32: return walk(word->Argument(1), half) && walk(word->Argument(2), half);
            case IrOpcode::ShiftRightLogical32: return walk(word->Argument(0), half);
            default: return false;
        }
    }

    bool spend() {
        if (budget == 0u) return false;
        --budget;
        return true;
    }

    const IrProgram& program;
    std::map<std::pair<const IrValue*, std::uint32_t>, bool> known;
    std::set<std::pair<const IrValue*, std::uint32_t>> assumed;
    std::uint32_t budget = 4096u;
};

std::optional<std::uint32_t> DppFirstLaneSource(std::uint32_t control) {
    if ((control & DppMoveFlags::Lanes8) != 0u) return control & 7u;
    if (control <= 0xffu) return control & 3u;
    if (control >= 0x101u && control <= 0x10fu) return control & 0xfu;
    if (control >= 0x121u && control <= 0x12fu) return 16u - (control & 0xfu);
    if (control == 0x140u) return 15u;
    if (control == 0x141u) return 7u;
    if (control >= 0x150u && control <= 0x16fu) return control & 0xfu;
    return std::nullopt;
}

std::uint32_t DsSwizzleFirstLaneSource(std::uint32_t control) {
    if ((control & 0xe000u) == 0xe000u) return 0u;
    if ((control & 0xc000u) == 0xc000u) {
        const std::uint32_t rotate = (control >> 5u) & 0x1fu;
        return ((control & 0x400u) != 0u ? 32u - rotate : rotate) & ~control & 0x1fu;
    }
    if ((control & 0x8000u) != 0u) return control & 3u;
    return ((control >> 5u) ^ (control >> 10u)) & 0x1fu;
}

bool RowShiftFlags(const IrValue* value, std::uint32_t control, bool zeroFill) {
    const auto flags = value->Flags<DppMoveFlags>();
    return flags.control == control && flags.rowMask == 0xfu && flags.bankMask == 0xfu && (!flags.boundControl || zeroFill) && !flags.fetchInactive;
}

const IrValue* Unflushed(const IrValue* value) {
    if (!Is(value, IrOpcode::SelectU32)) return value;
    const auto* kept = Resolved(value->Argument(2));
    const auto masked = [kept](const IrValue* candidate, std::uint32_t mask) {
        return Is(candidate, IrOpcode::BitwiseAnd32) && EitherOrder(candidate, [&](const IrValue* source, const IrValue* constant) { return source == kept && IsU32(constant, mask); });
    };
    const auto* condition = Resolved(value->Argument(0));
    const bool exponentZero = Is(condition, IrOpcode::IEqual32) && EitherOrder(condition, [&](const IrValue* exponent, const IrValue* zero) { return IsU32(zero, 0u) && masked(exponent, 0x7f800000u); });
    return exponentZero && masked(Resolved(value->Argument(1)), 0x80000000u) ? kept : value;
}

std::optional<std::array<const IrValue*, 2>> ReductionOperands(const IrValue* combined, const WaveReduction& reduction) {
    if (reduction.floating) {
        combined = Unflushed(combined);
        if (!Is(combined, IrOpcode::BitCastU32F32)) return std::nullopt;
        combined = Resolved(combined->Argument(0));
    }
    if (!Is(combined, reduction.opcode)) return std::nullopt;
    std::array<const IrValue*, 2> operands{Resolved(combined->Argument(0)), Resolved(combined->Argument(1))};
    if (!reduction.floating) return operands;
    for (auto& operand : operands) {
        if (!Is(operand, IrOpcode::BitCastF32U32)) return std::nullopt;
        operand = Unflushed(Resolved(operand->Argument(0)));
    }
    return operands;
}

const IrValue* RowScanStepInput(const IrValue* step, const WaveReduction& reduction, std::uint32_t control, bool narrow) {
    const bool zeroFill = narrow && reduction.identity == 0u && !reduction.floating;
    if (!Is(step, IrOpcode::DppUpdateU32) || !RowShiftFlags(step, control, zeroFill) || !EveryLaneBit(step->Argument(2), narrow)) return nullptr;
    const auto* previous = zeroFill && WritesEveryLane(*step) ? nullptr : Resolved(step->Argument(1));
    const IrValue* input = nullptr;
    const auto operands = ReductionOperands(Resolved(step->Argument(0)), reduction);
    const bool matched = operands && EitherOrder(*operands, [&](const IrValue* moved, const IrValue* own) {
        input = own;
        return (previous == nullptr || own == previous) && Is(moved, IrOpcode::DppMoveU32) && RowShiftFlags(moved, control, zeroFill) && Resolved(moved->Argument(0)) == own && EveryLaneBit(moved->Argument(1), narrow);
    });
    return matched ? input : nullptr;
}

const IrValue* Unmasked(const IrValue* value, bool narrow) {
    while (Is(value, IrOpcode::SelectU32) && EveryLaneBit(value->Argument(0), narrow)) value = Resolved(value->Argument(1));
    return value;
}

bool CrossesRowsOf(const IrValue* value, const IrValue* scan, bool narrow) {
    const auto* permlane = Unmasked(value, narrow);
    if (!Is(permlane, IrOpcode::Permlane16U32)) return false;
    const auto flags = permlane->Flags<PermlaneFlags>();
    return flags.x16 && !flags.fetchInactive && Resolved(permlane->Argument(0)) == scan && IsU32(permlane->Argument(1), 0xffffffffu) && IsU32(permlane->Argument(2), 0xffffffffu) && EveryLaneBit(permlane->Argument(3), narrow);
}

std::optional<HalfWaveScan> MatchHalfWaveScan(const IrValue* value, IrShaderStage stage, bool narrow, bool anyKeys = false, bool quadCombined = false) {
    const auto* combined = Unmasked(Resolved(value), narrow);
    std::optional<std::array<const IrValue*, 2>> operands;
    const auto reduction = std::find_if(WaveReductions.begin(), WaveReductions.end(), [&](const WaveReduction& candidate) { return (operands = ReductionOperands(combined, candidate)).has_value(); });
    const IrValue* scan = nullptr;
    if (reduction == WaveReductions.end() || !EitherOrder(*operands, [&](const IrValue* own, const IrValue* crossed) { scan = own; return CrossesRowsOf(crossed, own, narrow); })) return std::nullopt;
    for (const auto control : {0x118u, 0x114u, 0x112u, 0x111u}) {
        scan = RowScanStepInput(scan, *reduction, control, narrow);
        if (scan == nullptr) return std::nullopt;
    }
    const auto* source = Unmasked(scan, narrow);
    const bool entryKeys = Is(source, IrOpcode::SelectU32) && IsU32(source->Argument(2), reduction->identity) && EntryLaneWalk{stage}.ZeroBit(source->Argument(0));
    const bool upperKeys = narrow && reduction->identity == 0u && !reduction->floating && UpperLaneWalk{stage}.ZeroValue(source);
    const bool selectedKeys = anyKeys && Is(source, IrOpcode::SelectU32) && IsU32(source->Argument(2), reduction->identity);
    const bool helperKeys = !entryKeys && !upperKeys && !selectedKeys && quadCombined && Is(source, IrOpcode::SelectU32) && IsU32(source->Argument(2), reduction->identity);
    if (!entryKeys && !upperKeys && !selectedKeys && !helperKeys) return std::nullopt;
    return HalfWaveScan{&*reduction, source, helperKeys};
}

std::optional<std::array<const IrValue*, 2>> ExecWords(const IrValue* bit, std::uint32_t depth = 0u) {
    bit = Resolved(bit);
    if (const auto words = LaneBitWords(bit)) return words;
    if (bit == nullptr || depth > 8u || !bit->IsPhi() || bit->Type() != IrType::Bool || bit->Parent() == nullptr) return std::nullopt;
    std::vector<std::array<const IrValue*, 2>> incoming;
    for (std::size_t index = 0; index < bit->ArgumentCount(); ++index) {
        const auto words = ExecWords(bit->Argument(index), depth + 1u);
        if (!words) return std::nullopt;
        incoming.push_back(*words);
    }
    std::array<const IrValue*, 2> result{};
    for (std::size_t half = 0; half < 2u; ++half) {
        for (const auto* candidate : bit->Parent()->Instructions()) {
            if (!candidate->IsPhi() || candidate->Type() != IrType::U32 || candidate->ArgumentCount() != bit->ArgumentCount()) continue;
            const bool matches = std::ranges::all_of(std::views::iota(std::size_t{0}, bit->ArgumentCount()), [&](std::size_t index) {
                for (std::size_t other = 0; other < candidate->ArgumentCount(); ++other) {
                    if (candidate->PhiBlock(other) == bit->PhiBlock(index)) return Resolved(candidate->Argument(other)) == incoming[index][half];
                }
                return false;
            });
            if (matches) {
                result[half] = candidate;
                break;
            }
        }
        if (result[half] == nullptr) return std::nullopt;
    }
    return result;
}

std::optional<std::uint32_t> ActiveBallotWord(const IrValue* word) {
    if (!Is(word, IrOpcode::CompositeExtractU32x4)) return std::nullopt;
    const auto* ballot = Resolved(word->Argument(0));
    const auto* active = Is(ballot, IrOpcode::Ballot) ? Resolved(ballot->Argument(0)) : nullptr;
    const auto* index = Resolved(word->Argument(1));
    if (active == nullptr || !active->HasImmediate() || active->Type() != IrType::Bool || !active->ImmediateBool() || index == nullptr || !index->HasImmediate()) return std::nullopt;
    return index->ImmediateU32();
}

bool WordImplies(const IrValue* stronger, const IrValue* weaker, std::uint32_t depth = 0u) {
    stronger = Resolved(stronger);
    weaker = Resolved(weaker);
    if (stronger == nullptr || weaker == nullptr || depth > 8u) return false;
    if (stronger == weaker) return true;
    const auto ballot = ActiveBallotWord(weaker);
    if (ballot && ActiveBallotWord(stronger) == ballot) return true;
    if (Is(weaker, IrOpcode::BitwiseAnd32) && WordImplies(stronger, weaker->Argument(0), depth + 1u) && WordImplies(stronger, weaker->Argument(1), depth + 1u)) return true;
    return Is(stronger, IrOpcode::BitwiseAnd32) && (WordImplies(stronger->Argument(0), weaker, depth + 1u) || WordImplies(stronger->Argument(1), weaker, depth + 1u));
}

bool LaneBitImplies(const IrValue* stronger, const IrValue* weaker) {
    stronger = Resolved(stronger);
    weaker = Resolved(weaker);
    if (stronger == weaker) return true;
    const auto strong = ExecWords(stronger);
    const auto weak = ExecWords(weaker);
    return strong && weak && WordImplies((*strong)[0], (*weak)[0]) && WordImplies((*strong)[1], (*weak)[1]);
}

bool NonNegativeKeys(const IrValue* key, const IrValue* active, const IrProgram& program) {
    std::unordered_map<const IrBlock*, std::size_t> position;
    for (std::size_t index = 0; index < program.BlockOrder().size(); ++index) position.emplace(program.BlockOrder()[index], index);
    const auto backEdge = [&](const IrValue* phi, std::size_t index) {
        const auto from = position.find(phi->PhiBlock(index));
        const auto to = position.find(phi->Parent());
        return from == position.end() || to == position.end() || from->second >= to->second;
    };
    using Node = std::pair<const IrValue*, bool>;
    const auto hash = [](const Node& node) { return std::hash<const IrValue*>{}(node.first) ^ static_cast<std::size_t>(node.second); };
    std::vector<Node> nodes;
    std::unordered_map<Node, bool, decltype(hash)> holds(0, hash);
    std::unordered_set<Node, decltype(hash)> implied(0, hash);
    std::vector<Node> pending{{Resolved(key), false}};
    while (!pending.empty()) {
        const auto node = pending.back();
        pending.pop_back();
        const auto* value = node.first;
        if (value == nullptr || holds.contains(node)) continue;
        if (nodes.size() >= 4096u) return false;
        holds.emplace(node, true);
        nodes.push_back(node);
        if (value->HasImmediate()) continue;
        const auto push = [&](std::size_t index, bool carried) { pending.push_back({Resolved(value->Argument(index)), carried}); };
        switch (value->Opcode()) {
            case IrOpcode::BitCastU32F32:
            case IrOpcode::BitCastF32U32: push(0, node.second); break;
            case IrOpcode::FPMax32:
            case IrOpcode::BitwiseAnd32: push(0, node.second); push(1, node.second); break;
            case IrOpcode::SelectU32:
            case IrOpcode::SelectF32:
                push(1, node.second);
                if (!node.second && LaneBitImplies(active, value->Argument(0))) implied.insert(node);
                else push(2, node.second);
                break;
            case IrOpcode::Phi:
                for (std::size_t index = 0; index < value->ArgumentCount(); ++index) push(index, node.second || backEdge(value, index));
                break;
            default: break;
        }
    }
    const auto immediate = [](const IrValue* value) {
        if (value->Type() == IrType::U32) return (value->ImmediateU32() & 0x80000000u) == 0u && value->ImmediateU32() <= 0x7f800000u;
        if (value->Type() == IrType::F32) return std::bit_cast<std::uint32_t>(value->ImmediateF32()) <= 0x7f800000u;
        return false;
    };
    const auto evaluate = [&](const Node& node) {
        const auto* value = node.first;
        const auto at = [&](std::size_t index, bool carried) { const auto found = holds.find({Resolved(value->Argument(index)), carried}); return found != holds.end() && found->second; };
        if (value->HasImmediate()) return immediate(value);
        switch (value->Opcode()) {
            case IrOpcode::BitCastU32F32:
            case IrOpcode::BitCastF32U32: return at(0, node.second);
            case IrOpcode::FPSaturate32: return true;
            case IrOpcode::FPMax32: return at(0, node.second) || at(1, node.second);
            case IrOpcode::BitwiseAnd32: return (IsU32(value->Argument(1), 0x80000000u) && at(0, node.second)) || (IsU32(value->Argument(0), 0x80000000u) && at(1, node.second));
            case IrOpcode::SelectU32:
            case IrOpcode::SelectF32: return at(1, node.second) && (implied.contains(node) || at(2, node.second));
            case IrOpcode::Phi: return std::ranges::all_of(std::views::iota(std::size_t{0}, value->ArgumentCount()), [&](std::size_t index) { return at(index, node.second || backEdge(value, index)); });
            default: return false;
        }
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto& node : nodes) {
            auto& current = holds[node];
            if (current && !evaluate(node)) {
                current = false;
                changed = true;
            }
        }
    }
    return holds[Node{Resolved(key), false}];
}

template<typename TSink>
bool ReachesOnlyThroughBitOps(const IrValue* value, TSink&& sink) {
    std::vector<const IrValue*> pending{value};
    std::unordered_set<const IrValue*> seen;
    while (!pending.empty()) {
        const auto* current = pending.back();
        pending.pop_back();
        for (const auto* user : current->Uses()) {
            if (!seen.insert(user).second || sink(user)) continue;
            if (!Is(user, IrOpcode::BitwiseAnd32) && !Is(user, IrOpcode::IEqual32) && !Is(user, IrOpcode::SelectU32) && !Is(user, IrOpcode::BitCastF32U32)) return false;
            pending.push_back(user);
        }
    }
    return true;
}

const IrValue* ElectedAtomicMax(const IrValue* read, const HalfWaveScan& scan, const IrProgram& program) {
    if (scan.reduction->opcode != IrOpcode::FPMax32 || read == nullptr) return nullptr;
    const auto* active = Resolved(scan.source->Argument(0));
    const auto* key = Resolved(scan.source->Argument(1));
    std::array<const IrValue*, 2> lanes{};
    for (const auto* user : read->Uses()) {
        if (!Is(user, IrOpcode::ReadLane) || Resolved(user->Argument(0)) != read) return nullptr;
        const auto* selector = Resolved(user->Argument(1));
        if (selector == nullptr || !selector->HasImmediate() || ((selector->ImmediateU32() & 63u) != 31u && (selector->ImmediateU32() & 63u) != 63u)) return nullptr;
        auto& slot = lanes[(selector->ImmediateU32() & 63u) == 63u ? 1u : 0u];
        if (slot != nullptr) return nullptr;
        slot = user;
    }
    if (lanes[0] == nullptr || lanes[1] == nullptr) return nullptr;
    const IrValue* combined = nullptr;
    const auto combine = [&](const IrValue* user) {
        if (!Is(user, IrOpcode::FPMax32)) return false;
        if (combined == nullptr) combined = user;
        return user == combined;
    };
    if (!ReachesOnlyThroughBitOps(lanes[0], combine) || !ReachesOnlyThroughBitOps(lanes[1], combine) || combined == nullptr || combined->UseCount() != 1u) return nullptr;
    const auto* bits = *combined->Uses().begin();
    const auto operands = Is(bits, IrOpcode::BitCastU32F32) ? ReductionOperands(bits, *scan.reduction) : std::nullopt;
    if (!operands || !EitherOrder(*operands, [&](const IrValue* low, const IrValue* high) { return low == lanes[0] && high == lanes[1]; })) return nullptr;
    if (bits->UseCount() != 1u) return nullptr;
    const auto* data = *bits->Uses().begin();
    if (!Is(data, IrOpcode::SelectU32) || Resolved(data->Argument(1)) != bits) return nullptr;
    const auto* written = Resolved(data->Argument(0));
    if (!LaneBitImplies(written, active) || !LaneBitImplies(active, written)) return nullptr;
    const IrValue* atomic = nullptr;
    const IrValue* equal = nullptr;
    const auto sink = [&](const IrValue* user) {
        if ((Is(user, IrOpcode::BufferAtomicUMax32) || Is(user, IrOpcode::BufferAtomicSMax32)) && Resolved(user->Argument(4)) == data && atomic == nullptr) {
            atomic = user;
            return true;
        }
        if (Is(user, IrOpcode::FPOrdEqual32) && (equal == nullptr || equal == user)) {
            equal = user;
            return true;
        }
        return false;
    };
    if (!ReachesOnlyThroughBitOps(data, sink) || atomic == nullptr || equal == nullptr || atomic->HasUses()) return nullptr;
    const auto compared = [](const IrValue* operand) {
        operand = Resolved(operand);
        return Is(operand, IrOpcode::BitCastF32U32) ? Unflushed(Resolved(operand->Argument(0))) : nullptr;
    };
    if (!EitherOrder(equal, [&](const IrValue* own, const IrValue* other) { return compared(own) == data && compared(other) == key; }) || equal->UseCount() != 1u) return nullptr;
    const auto* elected = *equal->Uses().begin();
    if (!Is(elected, IrOpcode::LogicalAnd) || !EitherOrder(elected, [&](const IrValue* lane, const IrValue* test) { return lane == written && test == equal; })) return nullptr;
    if (Resolved(atomic->Argument(5)) != elected) return nullptr;
    for (const auto* user : elected->Uses()) {
        if (user == atomic) continue;
        if (Is(user, IrOpcode::LogicalNot) && std::ranges::all_of(user->Uses(), [](const IrValue* branch) { return Is(branch, IrOpcode::Reference); })) continue;
        if (Is(user, IrOpcode::SelectU32) && Resolved(user->Argument(0)) == elected && std::ranges::all_of(user->Uses(), [&](const IrValue* consumer) { return consumer == atomic; })) continue;
        return nullptr;
    }
    if (!NonNegativeKeys(key, active, program)) return nullptr;
    const auto uniform = WaveUniformValues(program);
    const auto steady = [&](std::size_t index) {
        const auto* operand = Resolved(atomic->Argument(index));
        if (Is(operand, IrOpcode::SelectU32) && Resolved(operand->Argument(0)) == elected) operand = Resolved(operand->Argument(1));
        return operand != nullptr && (operand->HasImmediate() || uniform.contains(operand));
    };
    return steady(0u) && steady(1u) && steady(2u) && steady(3u) ? atomic : nullptr;
}

std::optional<HalfWaveScan> MatchElectedMaxScan(const IrValue* read, const IrProgram& program) {
    read = Resolved(read);
    const auto scan = MatchHalfWaveScan(read, program.Resources().stage, false, true);
    if (!scan || ElectedAtomicMax(read, *scan, program) == nullptr) return std::nullopt;
    return scan;
}

bool CrossesElectedMaxScan(const IrValue& permlane, const IrProgram& program) {
    std::vector<const IrValue*> pending{&permlane};
    std::unordered_set<const IrValue*> seen;
    std::vector<const IrValue*> reads;
    std::vector<const IrValue*> masked;
    while (!pending.empty()) {
        const auto* current = pending.back();
        pending.pop_back();
        for (const auto* user : current->Uses()) {
            if (!seen.insert(user).second) continue;
            if (Is(user, IrOpcode::ReadLane)) {
                reads.push_back(Resolved(user->Argument(0)));
                continue;
            }
            if (Is(user, IrOpcode::SelectU32) && Resolved(user->Argument(2)) == current && Resolved(user->Argument(1)) != current && user->UseCount() == 1u) {
                const auto* atomic = *user->Uses().begin();
                if ((Is(atomic, IrOpcode::BufferAtomicUMax32) || Is(atomic, IrOpcode::BufferAtomicSMax32)) && Resolved(atomic->Argument(5)) == Resolved(user->Argument(0)) && Resolved(atomic->Argument(4)) != user) {
                    masked.push_back(atomic);
                    continue;
                }
            }
            if (!Is(user, IrOpcode::BitwiseAnd32) && !Is(user, IrOpcode::IEqual32) && !Is(user, IrOpcode::SelectU32) && !Is(user, IrOpcode::BitCastF32U32) && !Is(user, IrOpcode::BitCastU32F32) && !Is(user, IrOpcode::FPMax32)) return false;
            pending.push_back(user);
        }
    }
    std::vector<const IrValue*> elected;
    const bool crossed = !reads.empty() && std::ranges::all_of(reads, [&](const IrValue* read) {
        const auto* combined = Unmasked(read, false);
        const auto operands = combined != nullptr ? ReductionOperands(combined, *std::ranges::find(WaveReductions, IrOpcode::FPMax32, &WaveReduction::opcode)) : std::nullopt;
        const auto scan = MatchHalfWaveScan(read, program.Resources().stage, false, true);
        const auto* atomic = scan ? ElectedAtomicMax(read, *scan, program) : nullptr;
        if (atomic != nullptr) elected.push_back(atomic);
        return operands && std::ranges::any_of(*operands, [&](const IrValue* operand) { return Unmasked(operand, false) == &permlane; }) && atomic != nullptr;
    });
    return crossed && std::ranges::all_of(masked, [&](const IrValue* atomic) { return std::ranges::find(elected, atomic) != elected.end(); });
}

bool QuadCombinedHalfWave(const SpirvEmitterState& state) {
    const auto& capabilities = state.supportedCapabilities;
    const auto supports = [&](spv::Capability capability) { return std::ranges::find(capabilities, static_cast<std::uint32_t>(capability)) != capabilities.end(); };
    return state.program.Resources().stage == IrShaderStage::Pixel && HostSubgroupNarrowerThanWave(state) && state.hostSubgroupSize == 32u && !HostSubgroupSingleLane(state) && supports(spv::CapabilityGroupNonUniformQuad) && supports(spv::CapabilityGroupNonUniformArithmetic);
}

std::uint32_t CombineReduction(SpirvEmitterState& state, const WaveReduction& reduction, std::uint32_t lhs, std::uint32_t rhs) {
    switch (reduction.opcode) {
        case IrOpcode::UMin32: return EmitExt(state, TypeU32(state), GLSLstd450UMin, {lhs, rhs});
        case IrOpcode::UMax32: return EmitExt(state, TypeU32(state), GLSLstd450UMax, {lhs, rhs});
        case IrOpcode::SMin32: return EmitExt(state, TypeU32(state), GLSLstd450SMin, {lhs, rhs});
        case IrOpcode::SMax32: return EmitExt(state, TypeU32(state), GLSLstd450SMax, {lhs, rhs});
        case IrOpcode::BitwiseAnd32: return Binary(state, spv::OpBitwiseAnd, TypeU32(state), lhs, rhs);
        case IrOpcode::BitwiseOr32: return Binary(state, spv::OpBitwiseOr, TypeU32(state), lhs, rhs);
        case IrOpcode::IAdd32: return EmitAddU32(state, lhs, rhs);
        default: FailEmit("a quad-combined half-wave reduction needs an integer reduction");
    }
}

std::uint32_t HelperInvocationValue(SpirvEmitterState& state) {
    auto variable = InputVariableForKind(state, StageInputKind::HelperInvocation);
    if (variable == 0u) {
        variable = state.lockHelperVariable;
        if (variable == 0u) {
            variable = DefineInterfaceVariable(state, TypeBool(state), spv::StorageClassInput, "gl_HelperInvocation");
            state.module.AddAnnotation(spv::OpDecorate, variable, spv::DecorationBuiltIn, spv::BuiltInHelperInvocation);
            state.lockHelperVariable = variable;
        }
    }
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, TypeBool(state), value, variable);
    if (state.quadPixelUncovered != 0u) return Binary(state, spv::OpLogicalOr, TypeBool(state), value, state.quadPixelUncovered);
    return value;
}

std::uint32_t EmitQuadCombinedReduction(SpirvEmitterState& state, const WaveReduction& reduction, std::uint32_t keys) {
    state.module.EmitCapability(spv::CapabilityGroupNonUniformQuad);
    state.module.EmitCapability(spv::CapabilityGroupNonUniformArithmetic);
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    std::array<std::uint32_t, 4> lanes{};
    for (std::uint32_t lane = 0; lane < 4u; ++lane) {
        lanes[lane] = state.module.AllocateId();
        state.module.AddFunction(spv::OpGroupNonUniformQuadBroadcast, u32, lanes[lane], ConstantU32(state, spv::ScopeSubgroup), keys, ConstantU32(state, lane));
    }
    const auto quad = CombineReduction(state, reduction, CombineReduction(state, reduction, lanes[0], lanes[1]), CombineReduction(state, reduction, lanes[2], lanes[3]));
    auto contribution = quad;
    if (reduction.opcode == IrOpcode::IAdd32) {
        const auto keep = Unary(state, spv::OpLogicalNot, boolean, HelperInvocationValue(state));
        auto owner = ConstantU32(state, 4u);
        for (const auto lane : {3u, 2u, 1u, 0u}) {
            const auto keeper = state.module.AllocateId();
            state.module.AddFunction(spv::OpGroupNonUniformQuadBroadcast, boolean, keeper, ConstantU32(state, spv::ScopeSubgroup), keep, ConstantU32(state, lane));
            owner = Select(state, u32, keeper, ConstantU32(state, lane), owner);
        }
        const auto quadLane = Binary(state, spv::OpBitwiseAnd, u32, EmitSubgroupLocalInvocationId(state), ConstantU32(state, 3u));
        contribution = Select(state, u32, Binary(state, spv::OpIEqual, boolean, quadLane, owner), quad, ConstantU32(state, 0u));
    }
    const auto result = state.module.AllocateId();
    state.module.AddFunction(reduction.reduce, u32, result, ConstantU32(state, spv::ScopeSubgroup), static_cast<std::uint32_t>(spv::GroupOperationReduce), contribution);
    return result;
}

std::optional<std::uint32_t> EmitHalfWaveReduction(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t lane) {
    auto& state = ctx.state;
    if (state.program.WaveSize() != 64u || (lane & 31u) != 31u || state.spannedWave) return std::nullopt;
    const auto stage = state.program.Resources().stage;
    if (HostSubgroupSingleLane(state)) {
        if (const auto elected = MatchElectedMaxScan(inst.Argument(0), state.program)) return lane >= 32u ? ConstantU32(state, elected->reduction->identity) : ctx.Def(elected->source);
    }
    auto scan = MatchHalfWaveScan(inst.Argument(0), stage, false);
    const bool narrow = !scan && HostSubgroupNarrowerThanWave(state) && state.hostSubgroupSize == 32u;
    if (narrow) scan = MatchHalfWaveScan(inst.Argument(0), stage, true);
    if (!scan && QuadCombinedHalfWave(state)) {
        scan = MatchHalfWaveScan(inst.Argument(0), stage, false, false, true);
        if (scan && scan->reduction->floating) scan.reset();
    }
    if (!scan) return std::nullopt;
    if (scan->helperKeys) return lane >= 32u ? ConstantU32(state, scan->reduction->identity) : EmitQuadCombinedReduction(state, *scan->reduction, ctx.Def(scan->source));
    if (scan->reduction->floating) {
        if (lane < 32u || state.hostSubgroupSize > 32u) return std::nullopt;
        return ConstantU32(state, scan->reduction->identity);
    }
    if (HostSubgroupSingleLane(state)) return lane >= 32u ? ConstantU32(state, scan->reduction->identity) : ctx.Def(scan->source);
    const auto read = "v_readlane_b32 of lane " + std::to_string(lane) + " of a wave64 half-wave reduction scan";
    const auto& capabilities = state.supportedCapabilities;
    if (std::find(capabilities.begin(), capabilities.end(), static_cast<std::uint32_t>(spv::CapabilityGroupNonUniformArithmetic)) == capabilities.end()) {
        if (narrow) return lane >= 32u ? std::optional<std::uint32_t>(ConstantU32(state, scan->reduction->identity)) : std::nullopt;
        ctx.Fail(inst, (read + " needs subgroup arithmetic, which the device lacks").c_str());
    }
    if (state.hostSubgroupSize > 64u) ctx.Fail(inst, (read + " on a " + std::to_string(state.hostSubgroupSize) + "-lane host subgroup, which is wider than the wave").c_str());
    const auto identity = ConstantU32(state, scan->reduction->identity);
    if (lane >= 32u && state.hostSubgroupSize <= 32u) return identity;
    auto keys = ctx.Def(scan->source);
    if (state.hostSubgroupSize > 32u) {
        const auto upper = Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), EmitSubgroupLocalInvocationId(state), ConstantU32(state, 32u));
        keys = lane >= 32u ? Select(state, TypeU32(state), upper, keys, identity) : Select(state, TypeU32(state), upper, identity, keys);
    }
    state.module.EmitCapability(spv::CapabilityGroupNonUniformArithmetic);
    const auto result = state.module.AllocateId();
    state.module.AddFunction(scan->reduction->reduce, TypeU32(state), result, ConstantU32(state, spv::ScopeSubgroup), static_cast<std::uint32_t>(spv::GroupOperationReduce), keys);
    return result;
}

bool ActiveMaskedWord(const IrValue* word, std::uint32_t depth = 0u) {
    word = Resolved(word);
    if (word == nullptr || depth > 8u) return false;
    if (Is(word, IrOpcode::CompositeExtractU32x4)) {
        const auto* ballot = Resolved(word->Argument(0));
        const auto* active = ballot != nullptr && Is(ballot, IrOpcode::Ballot) ? Resolved(ballot->Argument(0)) : nullptr;
        return active != nullptr && active->HasImmediate() && active->Type() == IrType::Bool && active->ImmediateBool() && IsU32(word->Argument(1), 0u);
    }
    return Is(word, IrOpcode::BitwiseAnd32) && (ActiveMaskedWord(word->Argument(0), depth + 1u) || ActiveMaskedWord(word->Argument(1), depth + 1u));
}

bool ActiveMaskedBit(const IrValue* bit) {
    const auto words = LaneBitWords(Resolved(bit));
    return words && ActiveMaskedWord((*words)[0]) && ActiveMaskedWord((*words)[1]);
}

std::optional<HalfWaveScan> MatchRowScan(const IrValue* value, IrShaderStage stage, bool narrow) {
    const auto* top = Unmasked(Resolved(value), narrow);
    for (const auto& reduction : WaveReductions) {
        if (reduction.floating) continue;
        const IrValue* scan = top;
        for (const auto control : {0x118u, 0x114u, 0x112u, 0x111u}) {
            scan = RowScanStepInput(scan, reduction, control, narrow);
            if (scan == nullptr) break;
        }
        if (scan == nullptr) continue;
        const auto* source = Unmasked(scan, narrow);
        if (Is(source, IrOpcode::SelectU32) && IsU32(source->Argument(2), reduction.identity) && (ActiveMaskedBit(source->Argument(0)) || EntryLaneWalk{stage}.ZeroBit(source->Argument(0)))) return HalfWaveScan{&reduction, source};
    }
    return std::nullopt;
}

std::optional<std::uint32_t> EmitRowReduction(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t lane) {
    auto& state = ctx.state;
    const bool split = state.splitSubgroup && state.hostSubgroupSize == 64u && state.program.WaveSize() == 32u;
    if ((lane & 15u) != 15u || state.laneCount != 1u || HostSubgroupSingleLane(state) || (!split && (state.splitSubgroup || state.hostSubgroupSize != state.program.WaveSize()))) return std::nullopt;
    const auto stage = state.program.Resources().stage;
    auto scan = MatchRowScan(inst.Argument(0), stage, false);
    if (!scan) scan = MatchRowScan(inst.Argument(0), stage, true);
    if (!scan) return std::nullopt;
    const auto& capabilities = state.supportedCapabilities;
    if (std::find(capabilities.begin(), capabilities.end(), static_cast<std::uint32_t>(spv::CapabilityGroupNonUniformArithmetic)) == capabilities.end()) return std::nullopt;
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto identity = ConstantU32(state, scan->reduction->identity);
    const auto row = Binary(state, spv::OpShiftRightLogical, u32, EmitSubgroupLocalInvocationId(state), ConstantU32(state, 4u));
    const auto inRow = Binary(state, spv::OpIEqual, boolean, row, ConstantU32(state, lane >> 4u));
    const auto source = ctx.Def(scan->source);
    state.module.EmitCapability(spv::CapabilityGroupNonUniformArithmetic);
    const auto reduce = [&](std::uint32_t include) {
        const auto keys = Select(state, u32, include, source, identity);
        const auto result = state.module.AllocateId();
        state.module.AddFunction(scan->reduction->reduce, u32, result, ConstantU32(state, spv::ScopeSubgroup), static_cast<std::uint32_t>(spv::GroupOperationReduce), keys);
        return result;
    };
    if (!split) return reduce(inRow);
    const auto upper = Binary(state, spv::OpUGreaterThanEqual, boolean, EmitHostSubgroupLane(state, ConstantU32(state, 0u)), ConstantU32(state, 32u));
    const auto lower = Unary(state, spv::OpLogicalNot, boolean, upper);
    const auto lowerTotal = reduce(Binary(state, spv::OpLogicalAnd, boolean, inRow, lower));
    const auto upperTotal = reduce(Binary(state, spv::OpLogicalAnd, boolean, inRow, upper));
    return Select(state, u32, upper, upperTotal, lowerTotal);
}

}

std::uint32_t EmitConvertU16U32(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitNative<spv::OpBitwiseAnd, IrType::U16>(state, arg0, ConstantU32(state, 0xffffu));
}

std::uint32_t EmitConvertU8U32(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitNative<spv::OpBitwiseAnd, IrType::U8>(state, arg0, ConstantU32(state, 0xffu));
}

std::uint32_t EmitConvertF16F32(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitF32ToF16BitsRte(state, arg0);
}

std::uint32_t EmitConvertS32F32(SpirvEmitterState& state, std::uint32_t arg0) {
    const auto converted = Unary(state, spv::OpConvertFToS, TypeI32(state), arg0);
    return Unary(state, spv::OpBitcast, TypeU32(state), converted);
}

std::uint32_t EmitConvertU32F32(SpirvEmitterState& state, std::uint32_t arg0) {
    return Unary(state, spv::OpConvertFToU, TypeU32(state), arg0);
}

std::uint32_t EmitConvertF32S32(SpirvEmitterState& state, std::uint32_t arg0) {
    const auto signedValue = Unary(state, spv::OpBitcast, TypeI32(state), arg0);
    return EmitNative<spv::OpConvertSToF, IrType::F32>(state, signedValue);
}

std::uint32_t EmitCompositeExtractU64(SpirvEmitterState& state, std::uint32_t arg0, const IrValue* arg1) {
    return EmitNative<spv::OpCompositeExtract, IrType::U32>(state, arg0, arg1->ImmediateU32());
}

static bool NativeF16Rte(const SpirvEmitterState& state);

static std::uint32_t EmitF32ToF16BitsTowardZero(SpirvEmitterState& state, std::uint32_t value) {
    if (!state.float16NarrowNans || !NativeF16Rte(state)) return EmitF32ToF16RtzBits(state, value);
    const auto u32 = TypeU32(state);
    const auto nearest = EmitF32ToF16BitsRte(state, value);
    const auto magnitude = Binary(state, spv::OpBitwiseAnd, u32, nearest, ConstantU32(state, 0x7fffu));
    const auto normal = Binary(state, spv::OpShiftLeftLogical, u32, Binary(state, spv::OpIAdd, u32, magnitude, ConstantU32(state, 0x1c000u)), ConstantU32(state, 13u));
    const auto denormal = Unary(state, spv::OpBitcast, u32, Exact(state, Binary(state, spv::OpFMul, TypeF32(state), Unary(state, spv::OpConvertUToF, TypeF32(state), magnitude), ConstantF32(state, 0x33800000u))));
    const auto finite = Select(state, u32, Binary(state, spv::OpIEqual, TypeBool(state), magnitude, ConstantU32(state, 0x7c00u)), ConstantU32(state, 0x7f800000u), normal);
    const auto widened = Select(state, u32, Binary(state, spv::OpULessThan, TypeBool(state), magnitude, ConstantU32(state, 0x400u)), denormal, finite);
    const auto source = Binary(state, spv::OpBitwiseAnd, u32, Unary(state, spv::OpBitcast, u32, value), ConstantU32(state, 0x7fffffffu));
    const auto away = Binary(state, spv::OpUGreaterThan, TypeBool(state), widened, source);
    return Select(state, u32, away, Binary(state, spv::OpISub, u32, nearest, ConstantU32(state, 1u)), nearest);
}

std::uint32_t EmitPackFloat2x16Rtz(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    const auto low = EmitF32ToF16BitsTowardZero(state, arg0);
    const auto high = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), EmitF32ToF16BitsTowardZero(state, arg1), ConstantU32(state, 16u));
    return Binary(state, spv::OpBitwiseOr, TypeU32(state), low, high);
}

std::uint32_t EmitFPSaturate32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    const auto uncast = [](const IrValue* value) {
        value = value->Resolve();
        while (value->Flags<std::uint64_t>() == 0u && (value->Opcode() == IrOpcode::BitCastU32F32 || value->Opcode() == IrOpcode::BitCastF32U32)) value = value->Argument(0)->Resolve();
        return value;
    };
    const auto* source = uncast(inst.Argument(0));
    if (inst.Flags<std::uint64_t>() == 0u && source->Flags<std::uint64_t>() == 0u && source->Opcode() == IrOpcode::FPMax32) {
        for (std::uint32_t index = 0u; index < 2u; ++index) {
            const auto* zero = source->Argument(index)->Resolve();
            if (zero->HasImmediate() && zero->Type() == IrType::F32 && std::bit_cast<std::uint32_t>(zero->ImmediateF32()) == 0u) {
                source = uncast(source->Argument(1u - index));
                break;
            }
        }
    }
    if (inst.Flags<std::uint64_t>() == 0u && source->Flags<std::uint64_t>() == 0u && source->Opcode() == IrOpcode::SelectU32) {
        const auto* test = source->Argument(0)->Resolve();
        const auto* sign = source->Argument(1)->Resolve();
        const auto* original = source->Argument(2)->Resolve();
        const auto masked = [&](const IrValue* value, std::uint32_t mask) {
            return value->Flags<std::uint64_t>() == 0u && value->Opcode() == IrOpcode::BitwiseAnd32 &&
                ((uncast(value->Argument(0)) == uncast(original) && IsU32(value->Argument(1), mask)) || (uncast(value->Argument(1)) == uncast(original) && IsU32(value->Argument(0), mask)));
        };
        if (test->Flags<std::uint64_t>() == 0u && test->Opcode() == IrOpcode::IEqual32 && masked(sign, 0x80000000u) &&
            ((IsU32(test->Argument(0), 0u) && masked(test->Argument(1)->Resolve(), 0x7f800000u)) || (IsU32(test->Argument(1), 0u) && masked(test->Argument(0)->Resolve(), 0x7f800000u)))) {
            const auto bits = ctx.Def(original);
            const auto range = Binary(state, spv::OpISub, TypeU32(state), bits, ConstantU32(state, 0x00800000u));
            const auto positive = Binary(state, spv::OpULessThanEqual, TypeBool(state), range, ConstantU32(state, 0x7f000000u));
            const auto upper = EmitExt(state, TypeU32(state), GLSLstd450UMin, {bits, ConstantU32(state, 0x3f800000u)});
            return Unary(state, spv::OpBitcast, TypeF32(state), Select(state, TypeU32(state), positive, upper, ConstantU32(state, 0u)));
        }
    }
    const auto bits = Unary(state, spv::OpBitcast, TypeU32(state), ctx.Arg(inst, 0));
    const auto positive = Binary(state, spv::OpULessThan, TypeBool(state), Binary(state, spv::OpISub, TypeU32(state), bits, ConstantU32(state, 1u)), ConstantU32(state, 0x7f800000u));
    const auto upper = EmitExt(state, TypeU32(state), GLSLstd450UMin, {bits, ConstantU32(state, 0x3f800000u)});
    return Unary(state, spv::OpBitcast, TypeF32(state), Select(state, TypeU32(state), positive, upper, ConstantU32(state, 0u)));
}

std::uint32_t EmitIAdd64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    const auto lhs = ExtractPair(state, arg0);
    const auto rhs = ExtractPair(state, arg1);
    const auto lowPair = state.module.AllocateId();
    const auto low = state.module.AllocateId();
    const auto carry = state.module.AllocateId();
    state.module.AddFunction(spv::OpIAddCarry, TypeU32Pair(state), lowPair, lhs.low, rhs.low);
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), low, lowPair, 0u);
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), carry, lowPair, 1u);
    const auto high0 = Binary(state, spv::OpIAdd, TypeU32(state), lhs.high, rhs.high);
    return MakePair(state, low, Binary(state, spv::OpIAdd, TypeU32(state), high0, carry));
}

std::uint32_t EmitISub64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    const auto lhs = ExtractPair(state, arg0);
    const auto rhs = ExtractPair(state, arg1);
    const auto low = Binary(state, spv::OpISub, TypeU32(state), lhs.low, rhs.low);
    const auto borrow = Binary(state, spv::OpULessThan, TypeBool(state), lhs.low, rhs.low);
    const auto borrowValue = Select(state, TypeU32(state), borrow, ConstantU32(state, 1u), ConstantU32(state, 0u));
    const auto high0 = Binary(state, spv::OpISub, TypeU32(state), lhs.high, rhs.high);
    return MakePair(state, low, Binary(state, spv::OpISub, TypeU32(state), high0, borrowValue));
}

std::uint32_t EmitIMul64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    const auto lhs = ExtractPair(state, arg0);
    const auto rhs = ExtractPair(state, arg1);
    const auto low = Binary(state, spv::OpIMul, TypeU32(state), lhs.low, rhs.low);
    const auto high0 = EmitMulHigh(state, lhs.low, rhs.low, false);
    const auto high1 = Binary(state, spv::OpIMul, TypeU32(state), lhs.low, rhs.high);
    const auto high2 = Binary(state, spv::OpIMul, TypeU32(state), lhs.high, rhs.low);
    const auto high = Binary(state, spv::OpIAdd, TypeU32(state), Binary(state, spv::OpIAdd, TypeU32(state), high0, high1), high2);
    return MakePair(state, low, high);
}

std::uint32_t EmitSMulHi(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitMulHigh(state, arg0, arg1, true);
}

std::uint32_t EmitUMulHi(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitMulHigh(state, arg0, arg1, false);
}

std::uint32_t EmitIAbs32(SpirvEmitterState& state, std::uint32_t arg0) {
    const auto negated = Unary(state, spv::OpSNegate, TypeU32(state), arg0);
    const auto negative = Binary(state, spv::OpSLessThan, TypeBool(state), arg0, ConstantU32(state, 0u));
    return Select(state, TypeU32(state), negative, negated, arg0);
}

std::uint32_t EmitShiftLeftLogical64(SpirvValueEmitContext& ctx, std::uint32_t arg0, const IrValue* arg1) {
    const IrValue* resolved = arg1->Resolve();
    return resolved->HasImmediate() ? EmitConstantShift64(ctx.state, spv::OpShiftLeftLogical, arg0, resolved->ImmediateU32()) : EmitShift64(ctx.state, spv::OpShiftLeftLogical, arg0, ctx.Def(arg1));
}

std::uint32_t EmitShiftRightLogical64(SpirvValueEmitContext& ctx, std::uint32_t arg0, const IrValue* arg1) {
    const IrValue* resolved = arg1->Resolve();
    return resolved->HasImmediate() ? EmitConstantShift64(ctx.state, spv::OpShiftRightLogical, arg0, resolved->ImmediateU32()) : EmitShift64(ctx.state, spv::OpShiftRightLogical, arg0, ctx.Def(arg1));
}

std::uint32_t EmitShiftRightArithmetic64(SpirvValueEmitContext& ctx, std::uint32_t arg0, const IrValue* arg1) {
    const IrValue* resolved = arg1->Resolve();
    return resolved->HasImmediate() ? EmitConstantShift64(ctx.state, spv::OpShiftRightArithmetic, arg0, resolved->ImmediateU32()) : EmitShift64(ctx.state, spv::OpShiftRightArithmetic, arg0, ctx.Def(arg1));
}

std::uint32_t EmitBitwiseAnd64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return Binary(state, spv::OpBitwiseAnd, TypeU64(state), arg0, arg1);
}

std::uint32_t EmitBitCount64(SpirvEmitterState& state, std::uint32_t arg0) {
    const auto pair = ExtractPair(state, Unary(state, spv::OpBitCount, TypeU64(state), arg0));
    return Binary(state, spv::OpIAdd, TypeU32(state), pair.low, pair.high);
}

std::uint32_t EmitFindILsb32(SpirvEmitterState& state, std::uint32_t arg0) {
    const auto value = EmitExt(state, TypeI32(state), GLSLstd450FindILsb, {arg0});
    return Unary(state, spv::OpBitcast, TypeU32(state), value);
}

std::uint32_t EmitFindUMsb32(SpirvEmitterState& state, std::uint32_t arg0) {
    const auto value = EmitExt(state, TypeI32(state), GLSLstd450FindUMsb, {arg0});
    return Unary(state, spv::OpBitcast, TypeU32(state), value);
}

std::uint32_t EmitFindUMsb64(SpirvEmitterState& state, std::uint32_t arg0) {
    const auto pair = ExtractPair(state, arg0);
    const auto high = Unary(state, spv::OpBitcast, TypeU32(state), EmitExt(state, TypeI32(state), GLSLstd450FindUMsb, {pair.high}));
    const auto low = Unary(state, spv::OpBitcast, TypeU32(state), EmitExt(state, TypeI32(state), GLSLstd450FindUMsb, {pair.low}));
    const auto highNonzero = Binary(state, spv::OpINotEqual, TypeBool(state), pair.high, ConstantU32(state, 0u));
    return Select(state, TypeU32(state), highNonzero, Binary(state, spv::OpIAdd, TypeU32(state), high, ConstantU32(state, 32u)), low);
}

std::uint32_t EmitSMin32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitMinMaxI32Value(state, arg0, arg1, false);
}

std::uint32_t EmitSMax32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitMinMaxI32Value(state, arg0, arg1, true);
}

std::uint32_t EmitUMin32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitMinMaxU32Value(state, arg0, arg1, false);
}

std::uint32_t EmitUMax32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitMinMaxU32Value(state, arg0, arg1, true);
}

std::uint32_t EmitSMinTri32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    return EmitMinMax3(state, arg0, arg1, arg2, true, false);
}

std::uint32_t EmitSMaxTri32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    return EmitMinMax3(state, arg0, arg1, arg2, true, true);
}

std::uint32_t EmitUMinTri32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    return EmitMinMax3(state, arg0, arg1, arg2, false, false);
}

std::uint32_t EmitUMaxTri32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    return EmitMinMax3(state, arg0, arg1, arg2, false, true);
}

std::uint32_t EmitSMedTri32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    return EmitMed3(state, arg0, arg1, arg2, true);
}

std::uint32_t EmitUMedTri32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    return EmitMed3(state, arg0, arg1, arg2, false);
}

std::uint32_t EmitIEqual64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return CompareEqual64(state, arg0, arg1, false);
}

std::uint32_t EmitINotEqual64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return CompareEqual64(state, arg0, arg1, true);
}

std::uint32_t EmitULessThan64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return CompareOrdered64(state, arg0, arg1, spv::OpULessThan, spv::OpULessThan);
}

std::uint32_t EmitSLessThan64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return CompareOrdered64(state, arg0, arg1, spv::OpSLessThan, spv::OpULessThan);
}

std::uint32_t EmitUGreaterThan64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return CompareOrdered64(state, arg0, arg1, spv::OpUGreaterThan, spv::OpUGreaterThan);
}

std::uint32_t EmitFPIsNan32(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitNative<spv::OpFUnordNotEqual, IrType::U1>(state, arg0, arg0);
}

std::uint32_t EmitFPMin32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitMinMaxF32Value(state, arg0, arg1, false);
}

std::uint32_t EmitFPMax32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitMinMaxF32Value(state, arg0, arg1, true);
}

std::uint32_t EmitFPMinTri32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    return EmitFMinMax3(state, arg0, arg1, arg2, false);
}

std::uint32_t EmitFPMaxTri32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    return EmitFMinMax3(state, arg0, arg1, arg2, true);
}

std::uint32_t EmitFPMedTri32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto bits = [&](std::uint32_t value) { return Unary(state, spv::OpBitcast, u32, value); };
    const auto value = [&](std::uint32_t valueBits) { return Unary(state, spv::OpBitcast, TypeF32(state), valueBits); };
    const auto isNan = [&](std::uint32_t valueBits) { return EmitCompareU32Constant(state, spv::OpUGreaterThan, EmitAndConstant(state, valueBits, 0x7fffffffu), 0x7f800000u); };
    const auto numeric = [&](std::uint32_t lhs, std::uint32_t rhs, bool maxValue) {
        const auto either = Binary(state, spv::OpBitwiseOr, u32, lhs, rhs);
        const auto bothZero = EmitCompareU32Constant(state, spv::OpIEqual, EmitAndConstant(state, either, 0x7fffffffu), 0u);
        const auto zeroBits = maxValue ? Binary(state, spv::OpBitwiseAnd, u32, lhs, rhs) : either;
        const auto ordered = Select(state, u32, Binary(state, maxValue ? spv::OpFOrdGreaterThanEqual : spv::OpFOrdLessThan, boolean, value(lhs), value(rhs)), lhs, rhs);
        return Select(state, u32, bothZero, zeroBits, ordered);
    };
    const auto a = bits(arg0);
    const auto b = bits(arg1);
    const auto c = bits(arg2);
    const auto nanA = isNan(a);
    const auto nanB = isNan(b);
    const auto nanC = isNan(c);
    const auto minAb = Select(state, u32, nanB, a, numeric(a, b, false));
    const auto min3 = Select(state, u32, nanC, minAb, numeric(minAb, c, false));
    const auto median = numeric(minAb, numeric(numeric(a, b, true), c, false), true);
    const auto anyNan = Binary(state, spv::OpLogicalOr, boolean, Binary(state, spv::OpLogicalOr, boolean, nanA, nanB), nanC);
    return value(Select(state, u32, anyNan, min3, median));
}

std::uint32_t EmitFPRecipSqrt32(SpirvEmitterState& state, std::uint32_t arg0) {
    const auto device = KeepNativeUnaryF32(state, NativeUnaryF32::Rsq, EmitExt(state, TypeF32(state), GLSLstd450InverseSqrt, {arg0}));
    return ExactReciprocal() ? HardwareRootReciprocal32(state, arg0, device) : device;
}

std::uint32_t SeparateRootFromReciprocal(SpirvEmitterState& state, std::uint32_t root) {
    constexpr std::uint32_t BelowEveryNormalRoot = 0x1f800000u;
    if ((state.nativeUnaryF32 & (NativeUnaryF32::Rcp | NativeUnaryF32::Sqrt)) != NativeUnaryF32::Rcp) return root;
    const auto bits = EmitExt(state, TypeU32(state), GLSLstd450UMax, {Unary(state, spv::OpBitcast, TypeU32(state), root), ConstantU32(state, BelowEveryNormalRoot)});
    return Unary(state, spv::OpBitcast, TypeF32(state), bits);
}

std::uint32_t EmitFPSqrt(SpirvEmitterState& state, std::uint32_t arg0) {
    const auto device = SeparateRootFromReciprocal(state, KeepNativeUnaryF32(state, NativeUnaryF32::Sqrt, EmitExt(state, TypeF32(state), GLSLstd450Sqrt, {arg0})));
    return ExactReciprocal() ? HardwareRoot32(state, arg0, device) : device;
}

std::uint32_t Exp2SeriesNearZero(SpirvEmitterState& state, std::uint32_t value) {
    const auto scaled = ExactMul(state, value, ConstantF32(state, 0x3f317218u));
    auto polynomial = ConstantF32(state, 0x3ab60b61u);
    for (const std::uint32_t coefficient : {0x3c088889u, 0x3d2aaaabu, 0x3e2aaaabu, 0x3f000000u, 0x3f800000u}) {
        polynomial = Exact(state, EmitExt(state, TypeF32(state), GLSLstd450Fma, {polynomial, scaled, ConstantF32(state, coefficient)}));
    }
    return Exact(state, EmitExt(state, TypeF32(state), GLSLstd450Fma, {scaled, polynomial, ConstantF32(state, 0x3f800000u)}));
}

std::uint32_t EmitFPExp2(SpirvEmitterState& state, std::uint32_t arg0) {
    if (ExactReciprocal()) return HardwareTranscendental32(state, IrOpcode::FPExp2, arg0);
    const auto value = KeepNativeUnaryF32(state, NativeUnaryF32::Exp2, EmitExt(state, TypeF32(state), GLSLstd450Exp2, {arg0}));
    const auto near = Binary(state, spv::OpFOrdLessThanEqual, TypeBool(state), EmitExt(state, TypeF32(state), GLSLstd450FAbs, {arg0}), ConstantF32(state, 0x3e000000u));
    return EmitValueOrDefaultIfCondition(state, near, TypeF32(state), value, [&] {
        return Exp2SeriesNearZero(state, arg0);
    });
}

std::uint32_t Log2SeriesNearOne(SpirvEmitterState& state, std::uint32_t difference) {
    auto polynomial = ConstantF32(state, 0xbe000000u);
    for (const std::uint32_t coefficient : {0x3e124925u, 0xbe2aaaabu, 0x3e4ccccdu, 0xbe800000u, 0x3eaaaaabu, 0xbf000000u, 0x3f800000u}) {
        polynomial = Exact(state, EmitExt(state, TypeF32(state), GLSLstd450Fma, {polynomial, difference, ConstantF32(state, coefficient)}));
    }
    const auto product = ExactMul(state, difference, polynomial);
    return ExactMul(state, product, ConstantF32(state, 0x3fb8aa3bu));
}

std::uint32_t EmitFPLog2(SpirvEmitterState& state, std::uint32_t arg0) {
    if (ExactReciprocal()) return HardwareTranscendental32(state, IrOpcode::FPLog2, arg0);
    const auto value = KeepNativeUnaryF32(state, NativeUnaryF32::Log2, EmitExt(state, TypeF32(state), GLSLstd450Log2, {arg0}));
    const auto difference = ExactSub(state, arg0, ConstantF32(state, 0x3f800000u));
    const auto near = Binary(state, spv::OpFOrdLessThanEqual, TypeBool(state), EmitExt(state, TypeF32(state), GLSLstd450FAbs, {difference}), ConstantF32(state, 0x3e000000u));
    return EmitValueOrDefaultIfCondition(state, near, TypeF32(state), value, [&] {
        const auto series = Log2SeriesNearOne(state, difference);
        const auto valueBits = Unary(state, spv::OpBitcast, TypeU32(state), value);
        const auto seriesBits = Unary(state, spv::OpBitcast, TypeU32(state), series);
        const auto biasedDifference = Binary(state, spv::OpIAdd, TypeU32(state), Binary(state, spv::OpISub, TypeU32(state), valueBits, seriesBits), ConstantU32(state, 4u));
        const auto far = Binary(state, spv::OpUGreaterThan, TypeBool(state), biasedDifference, ConstantU32(state, 8u));
        return Select(state, TypeF32(state), far, series, value);
    });
}

std::uint32_t SinTurnSeries(SpirvEmitterState& state, std::uint32_t turns) {
    const auto square = ExactMul(state, turns, turns);
    auto polynomial = ConstantF32(state, 0xc17183a8u);
    for (const std::uint32_t coefficient : {0x42283c1au, 0xc2996966u, 0x42a335e3u, 0xc2255de7u, 0x40c90fdbu}) {
        polynomial = Exact(state, EmitExt(state, TypeF32(state), GLSLstd450Fma, {polynomial, square, ConstantF32(state, coefficient)}));
    }
    return ExactMul(state, turns, polynomial);
}

std::uint32_t CosTurnSeries(SpirvEmitterState& state, std::uint32_t turns) {
    const auto square = ExactMul(state, turns, turns);
    auto polynomial = ConstantF32(state, 0x40fce9c5u);
    for (const std::uint32_t coefficient : {0xc1d368f9u, 0x4270fa83u, 0xc2aae9e4u, 0x4281e0f8u, 0xc19de9e6u, 0x3f800000u}) {
        polynomial = Exact(state, EmitExt(state, TypeF32(state), GLSLstd450Fma, {polynomial, square, ConstantF32(state, coefficient)}));
    }
    return polynomial;
}

std::uint32_t SeriesWhenFar(SpirvEmitterState& state, std::uint32_t value, std::uint32_t series) {
    const auto valueBits = Unary(state, spv::OpBitcast, TypeU32(state), value);
    const auto seriesBits = Unary(state, spv::OpBitcast, TypeU32(state), series);
    const auto biasedDifference = Binary(state, spv::OpIAdd, TypeU32(state), Binary(state, spv::OpISub, TypeU32(state), valueBits, seriesBits), ConstantU32(state, 4u));
    return Select(state, TypeF32(state), Binary(state, spv::OpUGreaterThan, TypeBool(state), biasedDifference, ConstantU32(state, 8u)), series, value);
}

std::uint32_t TrigLinearNearZero(SpirvEmitterState& state, std::uint32_t value, std::uint32_t distance, std::uint32_t linearConstant, std::uint32_t limit) {
    const auto linear = Binary(state, spv::OpFMul, TypeF32(state), distance, linearConstant);
    const auto magnitude = Binary(state, spv::OpBitwiseAnd, TypeU32(state), Unary(state, spv::OpBitcast, TypeU32(state), distance), ConstantU32(state, 0x7fffffffu));
    const auto near = Binary(state, spv::OpULessThan, TypeBool(state), magnitude, limit);
    return Select(state, TypeF32(state), near, linear, value);
}

std::uint32_t EmitFPSin(SpirvEmitterState& state, std::uint32_t arg0) {
    if (ExactReciprocal()) return HardwareTranscendental32(state, IrOpcode::FPSin, arg0);
    const auto cycle = EmitTrigCycleF32(state, arg0, true);
    const auto absolute = EmitExt(state, TypeF32(state), GLSLstd450FAbs, {cycle});
    const auto signBits = Binary(state, spv::OpBitwiseAnd, TypeU32(state), Unary(state, spv::OpBitcast, TypeU32(state), cycle), ConstantU32(state, 0x80000000u));
    const auto nearHalf = Binary(state, spv::OpFOrdGreaterThan, TypeBool(state), absolute, ConstantF32(state, 0x3e800000u));
    const auto distance = Select(state, TypeF32(state), nearHalf, ExactSub(state, ConstantF32(state, 0x3f000000u), absolute), absolute);
    const auto pastEighth = Binary(state, spv::OpFOrdGreaterThan, TypeBool(state), distance, ConstantF32(state, 0x3e000000u));
    const auto cosineLabel = state.module.AllocateId();
    const auto sineLabel = state.module.AllocateId();
    const auto mergeLabel = state.module.AllocateId();
    state.module.AddFunction(spv::OpSelectionMerge, mergeLabel, spv::SelectionControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, pastEighth, cosineLabel, sineLabel);
    EmitLabel(state, cosineLabel);
    const auto cosine = CosTurnSeries(state, ExactSub(state, ConstantF32(state, 0x3e800000u), distance));
    state.module.AddFunction(spv::OpBranch, mergeLabel);
    EmitLabel(state, sineLabel);
    const auto sine = SinTurnSeries(state, distance);
    state.module.AddFunction(spv::OpBranch, mergeLabel);
    EmitLabel(state, mergeLabel);
    const auto series = state.module.AllocateId();
    state.module.AddFunction(spv::OpPhi, TypeF32(state), series, cosine, cosineLabel, sine, sineLabel);
    const auto value = SeriesWhenFar(state, EmitExt(state, TypeF32(state), GLSLstd450Sin, {Binary(state, spv::OpFMul, TypeF32(state), absolute, ConstantF32(state, 0x40c90fdbu))}), series);
    const auto linearConstant = Select(state, TypeF32(state), nearHalf, ConstantF32(state, 0x40c90fdbu), ConstantF32(state, 0x40c90fd5u));
    const auto linearLimit = Select(state, TypeU32(state), nearHalf, ConstantU32(state, 0x39800000u), ConstantU32(state, 0x39c00000u));
    const auto result = TrigLinearNearZero(state, value, distance, linearConstant, linearLimit);
    const auto signedResult = Unary(state, spv::OpBitcast, TypeF32(state), Binary(state, spv::OpBitwiseOr, TypeU32(state), Unary(state, spv::OpBitcast, TypeU32(state), result), signBits));
    const auto halfCycle = Binary(state, spv::OpFOrdEqual, TypeBool(state), absolute, ConstantF32(state, 0x3f000000u));
    return Select(state, TypeF32(state), halfCycle, ConstantF32(state, 0u), signedResult);
}

std::uint32_t EmitFPCos(SpirvEmitterState& state, std::uint32_t arg0) {
    if (ExactReciprocal()) return HardwareTranscendental32(state, IrOpcode::FPCos, arg0);
    const auto cycle = EmitTrigCycleF32(state, arg0, false);
    const auto absolute = EmitExt(state, TypeF32(state), GLSLstd450FAbs, {cycle});
    const auto distance = ExactSub(state, ConstantF32(state, 0x3e800000u), absolute);
    const auto pastEighth = Binary(state, spv::OpFOrdGreaterThan, TypeBool(state), absolute, ConstantF32(state, 0x3e000000u));
    const auto pastThreeEighths = Binary(state, spv::OpFOrdGreaterThan, TypeBool(state), absolute, ConstantF32(state, 0x3ec00000u));
    const auto middleRange = Binary(state, spv::OpLogicalAnd, TypeBool(state), pastEighth, Unary(state, spv::OpLogicalNot, TypeBool(state), pastThreeEighths));
    const auto sineLabel = state.module.AllocateId();
    const auto cosineLabel = state.module.AllocateId();
    const auto mergeLabel = state.module.AllocateId();
    state.module.AddFunction(spv::OpSelectionMerge, mergeLabel, spv::SelectionControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, middleRange, sineLabel, cosineLabel);
    EmitLabel(state, sineLabel);
    const auto middle = SinTurnSeries(state, distance);
    state.module.AddFunction(spv::OpBranch, mergeLabel);
    EmitLabel(state, cosineLabel);
    const auto turns = Select(state, TypeF32(state), pastThreeEighths, ExactSub(state, ConstantF32(state, 0x3f000000u), absolute), absolute);
    const auto low = CosTurnSeries(state, turns);
    const auto high = Unary(state, spv::OpFNegate, TypeF32(state), low);
    const auto cosine = Select(state, TypeF32(state), pastThreeEighths, high, low);
    state.module.AddFunction(spv::OpBranch, mergeLabel);
    EmitLabel(state, mergeLabel);
    const auto series = state.module.AllocateId();
    state.module.AddFunction(spv::OpPhi, TypeF32(state), series, middle, sineLabel, cosine, cosineLabel);
    const auto value = SeriesWhenFar(state, EmitExt(state, TypeF32(state), GLSLstd450Cos, {Binary(state, spv::OpFMul, TypeF32(state), absolute, ConstantF32(state, 0x40c90fdbu))}), series);
    return TrigLinearNearZero(state, value, distance, ConstantF32(state, 0x40c90fdbu), ConstantU32(state, 0x39800000u));
}

namespace {

bool ImmediateBits(const IrValue* value, std::uint32_t bits) {
    value = value->Resolve();
    return value->HasImmediate() && value->ImmediateU32() == bits;
}

const IrValue* MaskedValue(const IrValue* value, std::uint32_t mask) {
    value = value->Resolve();
    if (value->Opcode() != IrOpcode::BitwiseAnd32) return nullptr;
    if (ImmediateBits(value->Argument(1), mask)) return value->Argument(0)->Resolve();
    if (ImmediateBits(value->Argument(0), mask)) return value->Argument(1)->Resolve();
    return nullptr;
}

const IrValue* NanQuerySource(const IrValue* value) {
    value = value->Resolve();
    if (value->Opcode() == IrOpcode::FPIsNan32) return value->Argument(0)->Resolve();
    if (value->Opcode() != IrOpcode::UGreaterThan32 || !ImmediateBits(value->Argument(1), 0x7f800000u)) return nullptr;
    return MaskedValue(value->Argument(0), 0x7fffffffu);
}

class NormalizedSampleValues {
public:
    explicit NormalizedSampleValues(SpirvEmitterState& state) : program(state.program), known(state.normalizedSampleImages) {}

    std::optional<std::vector<std::uint32_t>> Images(const IrValue* value) {
        value = value->Resolve();
        if (const auto found = known.find(value); found != known.end()) return found->second;
        known.emplace(value, std::nullopt);
        const auto result = compute(value);
        known[value] = result;
        return result;
    }

private:
    std::optional<std::vector<std::uint32_t>> merge(const IrValue* lhs, const IrValue* rhs) {
        auto first = Images(lhs);
        const auto second = Images(rhs);
        if (!first || !second) return std::nullopt;
        first->insert(first->end(), second->begin(), second->end());
        std::ranges::sort(*first);
        first->erase(std::unique(first->begin(), first->end()), first->end());
        return first;
    }

    std::optional<std::vector<std::uint32_t>> compute(const IrValue* value) {
        if (value->HasImmediate()) return (value->ImmediateU32() & 0x7fffffffu) <= 0x3f800000u ? std::optional(std::vector<std::uint32_t>{}) : std::nullopt;
        if (value->Flags<std::uint64_t>() != 0u) return std::nullopt;
        switch (value->Opcode()) {
            case IrOpcode::BitCastU32F32:
            case IrOpcode::BitCastF32U32:
            case IrOpcode::FPAbs32:
            case IrOpcode::FPNeg32:
                return Images(value->Argument(0));
            case IrOpcode::BitwiseAnd32:
                if (const auto source = MaskedValue(value, 0x7fffffffu)) return Images(source);
                return std::nullopt;
            case IrOpcode::BitwiseXor32:
                if (ImmediateBits(value->Argument(1), 0x80000000u)) return Images(value->Argument(0));
                if (ImmediateBits(value->Argument(0), 0x80000000u)) return Images(value->Argument(1));
                return std::nullopt;
            case IrOpcode::FPMul32:
                return merge(value->Argument(0), value->Argument(1));
            case IrOpcode::SelectU32:
            case IrOpcode::SelectF32:
                if (const auto source = NanQuerySource(value->Argument(0)); source != nullptr && Images(source)) return merge(source, value->Argument(2));
                return merge(value->Argument(1), value->Argument(2));
            case IrOpcode::CompositeExtractU32x4: {
                const auto vector = value->Argument(0)->Resolve();
                const auto component = value->Argument(1)->Resolve();
                if (!component->HasImmediate() || component->ImmediateU32() >= 4u) return std::nullopt;
                if (vector->Opcode() == IrOpcode::CompositeConstructU32x4) return Images(vector->Argument(component->ImmediateU32()));
                if (vector->Opcode() != IrOpcode::ImageSampleRaw) return std::nullopt;
                const auto& memory = program.Resources().memoryInfo.at(vector->Flags<MemoryFlags>().index);
                const auto& image = program.Info().images.at(memory.resource);
                if (memory.dataBits != 32u || (memory.imageSampleFlags & RdnaImageSampleFlagCompare) != 0u || image.table != NoTable || image.numericClass != IrTextureNumericClass::Float || image.depthBits || image.packed) return std::nullopt;
                return std::vector<std::uint32_t>{memory.resource};
            }
            default:
                return std::nullopt;
        }
    }

    const IrProgram& program;
    std::unordered_map<const IrValue*, std::optional<std::vector<std::uint32_t>>>& known;
};

std::uint32_t SampleNanQuery(SpirvValueEmitContext& ctx, const IrValue* source, std::uint32_t fallback) {
    if (ctx.state.program.Resources().stage == IrShaderStage::Compute) return fallback;
    NormalizedSampleValues values(ctx.state);
    const auto images = values.Images(source);
    if (!images || images->empty()) return fallback;
    auto normalized = ConstantBool(ctx.state, true);
    for (const auto image : *images) {
        const auto flags = ctx.state.module.SpecializationConstant(TypeU32(ctx.state), PipelineSpecialization::NormalizedImageBase + image, 0u);
        const auto bounded = Binary(ctx.state, spv::OpINotEqual, TypeBool(ctx.state), flags, ConstantU32(ctx.state, 0u));
        normalized = Binary(ctx.state, spv::OpLogicalAnd, TypeBool(ctx.state), normalized, bounded);
    }
    return Select(ctx.state, TypeBool(ctx.state), normalized, ConstantBool(ctx.state, false), fallback);
}

}

std::uint32_t EmitSampleNanQuery(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    const auto* source = NanQuerySource(&inst);
    if (inst.Opcode() == IrOpcode::FPIsNan32) return SampleNanQuery(ctx, source, EmitFPIsNan32(state, ctx.Arg(inst, 0)));
    if (source == nullptr) return EmitUGreaterThan32(state, ctx.Arg(inst, 0), ctx.Arg(inst, 1));
    if (state.inlineNanRepairs && source->Opcode() == IrOpcode::BitCastU32F32) return SampleNanQuery(ctx, source, EmitFPIsNan32(state, ctx.Def(source->Argument(0))));
    auto& raw = EmitF32NanSource(state, ctx.Def(source), false);
    return SampleNanQuery(ctx, source, EmitF32NanPredicate(state, raw));
}

std::uint32_t EmitIdentity(SpirvValueEmitContext&, std::uint32_t value) {
    return value;
}

std::uint32_t EmitUndefU1(SpirvEmitterState& state, const IrValue& inst) {
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpUndef, TypeId(state, inst.Type()), result);
    return result;
}

std::uint32_t EmitDppMoveU32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    const auto flags = inst.Flags<DppMoveFlags>();
    if (DppQuadRead(state, flags.control)) {
        const auto read = EmitDppQuadRead(state, TypeU32(state), ctx.Arg(inst, 0), flags.control);
        if (flags.fetchInactive) return read;
        return EmitNative<spv::OpSelect, IrType::U32>(state, EmitDppQuadRead(state, TypeBool(state), ctx.Arg(inst, 1), flags.control), read, ConstantU32(state, 0u));
    }
    const auto target = EmitDppTargetLane(state, flags.control);
    if (const auto lane = DppFirstLaneSource(flags.control); OneLaneWave(state) && lane.value_or(0u) != 0u) FailOutsideHostSubgroup(ctx, inst, "DPP read of lane " + std::to_string(*lane));
    const auto shuffled = ctx.ShuffleInHalf(inst, 0, target.lane);
    if (flags.fetchInactive) {
        return EmitNative<spv::OpSelect, IrType::U32>(state, target.valid, shuffled, ConstantU32(state, 0u));
    }
    const auto ballot = ctx.Ballot(inst.Argument(1));
    const auto sourceActive = EmitBallotLaneActiveBool(state, ballot, target.lane);
    const auto canFetch = state.module.AllocateId();
    state.module.AddFunction(spv::OpLogicalAnd, TypeBool(state), canFetch, target.valid, sourceActive);
    return EmitNative<spv::OpSelect, IrType::U32>(state, canFetch, shuffled, ConstantU32(state, 0u));
}

std::uint32_t EmitDppUpdateU32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    const auto write = EmitDppWriteCondition(ctx, inst);
    return EmitNative<spv::OpSelect, IrType::U32>(ctx.state, write, ctx.Arg(inst, 0), ctx.Arg(inst, 1));
}

std::uint32_t EmitWqmU64(SpirvEmitterState& state, std::uint32_t value) {
    const auto shiftedOne = state.module.AllocateId();
    const auto mergedOne = state.module.AllocateId();
    const auto shiftedTwo = state.module.AllocateId();
    const auto mergedTwo = state.module.AllocateId();
    const auto quadBits = state.module.AllocateId();
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpShiftRightLogical, TypeU64(state), shiftedOne, value, ConstantU64(state, 0x0000000100000001ull));
    state.module.AddFunction(spv::OpBitwiseOr, TypeU64(state), mergedOne, value, shiftedOne);
    state.module.AddFunction(spv::OpShiftRightLogical, TypeU64(state), shiftedTwo, mergedOne, ConstantU64(state, 0x0000000200000002ull));
    state.module.AddFunction(spv::OpBitwiseOr, TypeU64(state), mergedTwo, mergedOne, shiftedTwo);
    state.module.AddFunction(spv::OpBitwiseAnd, TypeU64(state), quadBits, mergedTwo, ConstantU64(state, 0x1111111111111111ull));
    state.module.AddFunction(spv::OpIMul, TypeU64(state), result, quadBits, ConstantU64(state, 0x0000000f0000000full));
    return result;
}

std::uint32_t EmitLaneId(SpirvEmitterState& state) {
    if (state.program.Resources().stage != IrShaderStage::TessellationControl) return EmitSubgroupLocalInvocationId(state);
    const auto variable = InputVariableForKind(state, StageInputKind::InvocationId);
    if (variable == 0) FailEmit("stage input InvocationId was not declared");
    const auto value = state.module.AllocateId();
    const auto bits = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, TypeI32(state), value, variable);
    state.module.AddFunction(spv::OpBitcast, TypeU32(state), bits, value);
    return bits;
}

std::uint32_t EmitBallot(SpirvValueEmitContext& ctx, const IrValue* predicate) {
    return ctx.Ballot(predicate);
}

std::uint32_t NarrowReadFirstLaneSlot(SpirvEmitterState& state, std::uint32_t index, std::uint32_t slots) {
    if (state.narrowReadFirstLaneVariable == 0u) {
        state.narrowReadFirstLaneVariable = DefineWorkgroupU32Array(state, state.program.WaveSize() == 32u ? "wave32_readfirstlane_exchange" : "wave64_readfirstlane_exchange", slots);
    }
    return EmitWorkgroupU32ElementPointer(state, state.narrowReadFirstLaneVariable, index);
}

void NarrowReadFirstLaneBarrier(SpirvEmitterState& state) {
    state.module.AddFunction(spv::OpControlBarrier, ConstantU32(state, spv::ScopeWorkgroup), ConstantU32(state, spv::ScopeWorkgroup),
        ConstantU32(state, spv::MemorySemanticsAcquireReleaseMask | spv::MemorySemanticsWorkgroupMemoryMask));
}

std::uint32_t EmitNarrowReadFirstLane(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    const auto* workgroup = ShaderWorkgroupInput(state);
    const auto size = WorkgroupLocalSize(state, *workgroup);
    const auto threads = size[0] * size[1] * size[2];
    const auto waveSize = state.program.WaveSize();
    const auto waves = (threads + waveSize - 1u) / waveSize;
    const auto slots = threads + waves;
    const auto local = EmitLocalInvocationIndex(state);
    const auto lane = Binary(state, spv::OpBitwiseAnd, TypeU32(state), local, ConstantU32(state, waveSize - 1u));
    const auto wave = Binary(state, spv::OpUDiv, TypeU32(state), local, ConstantU32(state, waveSize));
    const auto base = Binary(state, spv::OpIMul, TypeU32(state), wave, ConstantU32(state, waveSize));
    const auto firstPointer = NarrowReadFirstLaneSlot(state, EmitAddU32(state, ConstantU32(state, threads), wave), slots);
    const auto scope = ConstantU32(state, spv::ScopeWorkgroup);
    const auto relaxed = ConstantU32(state, spv::MemorySemanticsMaskNone);
    state.module.AddFunction(spv::OpAtomicStore, firstPointer, scope, relaxed, ConstantU32(state, 0xffffffffu));
    NarrowReadFirstLaneBarrier(state);
    state.module.AddFunction(spv::OpStore, NarrowReadFirstLaneSlot(state, local, slots), ctx.Arg(inst, 0));
    const auto candidate = Select(state, TypeU32(state), ctx.Arg(inst, 1), lane, ConstantU32(state, 0xffffffffu));
    const auto ignored = state.module.AllocateId();
    state.module.AddFunction(spv::OpAtomicUMin, TypeU32(state), ignored, firstPointer, scope, relaxed, candidate);
    NarrowReadFirstLaneBarrier(state);
    const auto first = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, TypeU32(state), first, firstPointer);
    const auto any = Binary(state, spv::OpINotEqual, TypeBool(state), first, ConstantU32(state, 0xffffffffu));
    const auto safeFirst = Select(state, TypeU32(state), any, first, ConstantU32(state, 0u));
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, TypeU32(state), value, NarrowReadFirstLaneSlot(state, EmitAddU32(state, base, safeFirst), slots));
    NarrowReadFirstLaneBarrier(state);
    state.usedNarrowReadFirstLaneExchange = true;
    return value;
}

std::uint32_t EmitReadFirstLane(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    if (state.narrowReadFirstLaneExchange) return EmitNarrowReadFirstLane(ctx, inst);
    const auto ballot = ctx.Ballot(inst.Argument(1));
    const auto low = state.module.AllocateId();
    const auto high = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), low, ballot, 0u);
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), high, ballot, 1u);
    const auto any = Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseOr, TypeU32(state), low, high), ConstantU32(state, 0u));
    const auto lane = Select(state, TypeU32(state), any, ctx.FirstLane(ballot), ConstantU32(state, 0u));
    if (ctx.otherHalf == nullptr && state.requirements.subgroupLocalInvocationId && WaveSumUsable(state)) {
        const auto own = Binary(state, spv::OpIEqual, TypeBool(state), EmitSubgroupLocalInvocationId(state), lane);
        const auto result = state.module.AllocateId();
        if (EmitWaveSum(state, result, Select(state, TypeU32(state), own, ctx.Arg(inst, 0), ConstantU32(state, 0u)))) return result;
    }
    if (ctx.otherHalf != nullptr && state.requirements.subgroupLocalInvocationId && WaveSumUsable(state)) {
        const auto physical = Binary(state, spv::OpBitwiseAnd, TypeU32(state), lane, ConstantU32(state, 31u));
        const auto host = Binary(state, spv::OpBitwiseAnd, TypeU32(state), EmitSubgroupLocalInvocationId(state), ConstantU32(state, 31u));
        const auto own = Binary(state, spv::OpIEqual, TypeBool(state), host, physical);
        const auto inHigh = Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), lane, ConstantU32(state, 32u)), ConstantU32(state, 0u));
        const auto value = Select(state, TypeU32(state), inHigh, ctx.HalfArg(inst, 0, 1u), ctx.HalfArg(inst, 0, 0u));
        const auto result = state.module.AllocateId();
        if (EmitWaveSum(state, result, Select(state, TypeU32(state), own, value, ConstantU32(state, 0u)))) return result;
    }
    return ctx.Shuffle(inst, 0, lane);
}

std::uint32_t EmitReadLane(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    const IrValue* selector = inst.Argument(1)->Resolve();
    if (selector != nullptr && selector->HasImmediate() && state.program.Resources().stage != IrShaderStage::Compute && !state.narrowWaveExchange && state.laneCount == 1u) {
        const auto index = selector->ImmediateU32() & (state.program.WaveSize() - 1u);
        if (const auto reduced = EmitHalfWaveReduction(ctx, inst, index)) return *reduced;
        if (const auto reduced = EmitRowReduction(ctx, inst, index)) return *reduced;
        if (HostSubgroupNarrowerThanWave(state) && index >= state.hostSubgroupSize) {
            if (index >= 32u && UpperLaneWalk{state.program.Resources().stage}.ZeroValue(inst.Argument(0))) return ConstantU32(state, 0u);
            FailOutsideHostSubgroup(ctx, inst, "v_readlane_b32 of lane " + std::to_string(index));
        }
    } else if (HostSubgroupNarrowerThanWave(state) && HostSubgroupSingleLane(state) && !OwnLaneSelectorWalk{state.program}.Selector(selector, inst.Parent())) {
        FailOutsideHostSubgroup(ctx, inst, "v_readlane_b32 of a register-selected lane");
    }
    const auto lane = Binary(state, spv::OpBitwiseAnd, TypeU32(state), ctx.Arg(inst, 1), ConstantU32(state, state.program.WaveSize() - 1u));
    return ctx.Shuffle(inst, 0, lane);
}

std::uint32_t EmitWriteLane(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    const auto lane = Binary(state, spv::OpBitwiseAnd, TypeU32(state), ctx.Arg(inst, 1), ConstantU32(state, state.program.WaveSize() - 1u));
    const auto hit = state.module.AllocateId();
    state.module.AddFunction(spv::OpIEqual, TypeBool(state), hit, EmitSubgroupLocalInvocationId(state), lane);
    return EmitNative<spv::OpSelect, IrType::U32>(state, hit, ctx.Arg(inst, 0), ctx.Arg(inst, 2));
}

std::uint32_t EmitPermlane16U32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    const auto flags = inst.Flags<PermlaneFlags>();
    if (flags.x16 && state.hostSubgroupSize <= 16u && HostSubgroupNarrowerThanWave(state)) {
        if (HostSubgroupSingleLane(state) && CrossesElectedMaxScan(inst, state.program)) return ctx.Arg(inst, 0);
        FailOutsideHostSubgroup(ctx, inst, "v_permlanex16_b32 from lanes 16-31");
    }
    if (!flags.x16 && OneLaneWave(state)) {
        const auto* select = Resolved(inst.Argument(1));
        if (select == nullptr || !select->HasImmediate()) FailOutsideHostSubgroup(ctx, inst, "v_permlane16_b32 of a register-selected lane");
        if (const auto lane = select->ImmediateU32() & 15u; lane != 0u) FailOutsideHostSubgroup(ctx, inst, "v_permlane16_b32 of lane " + std::to_string(lane));
    }
    const auto subid = EmitSubgroupLocalInvocationId(state);
    const auto row = state.module.AllocateId();
    const auto rowValue = state.module.AllocateId();
    const auto lane = state.module.AllocateId();
    const auto lane8 = state.module.AllocateId();
    const auto shift = state.module.AllocateId();
    const auto upper = state.module.AllocateId();
    const auto selected = state.module.AllocateId();
    const auto shifted = state.module.AllocateId();
    const auto index = state.module.AllocateId();
    const auto target = state.module.AllocateId();
    state.module.AddFunction(spv::OpBitwiseAnd, TypeU32(state), row, subid, ConstantU32(state, 0xfffffff0u));
    if (flags.x16) {
        state.module.AddFunction(spv::OpBitwiseXor, TypeU32(state), rowValue, row, ConstantU32(state, 16u));
    } else {
        state.module.AddFunction(spv::OpCopyObject, TypeU32(state), rowValue, row);
    }
    state.module.AddFunction(spv::OpBitwiseAnd, TypeU32(state), lane, subid, ConstantU32(state, 15u));
    state.module.AddFunction(spv::OpBitwiseAnd, TypeU32(state), lane8, lane, ConstantU32(state, 7u));
    state.module.AddFunction(spv::OpShiftLeftLogical, TypeU32(state), shift, lane8, ConstantU32(state, 2u));
    state.module.AddFunction(spv::OpUGreaterThanEqual, TypeBool(state), upper, lane, ConstantU32(state, 8u));
    state.module.AddFunction(spv::OpSelect, TypeU32(state), selected, upper, ctx.Arg(inst, 2), ctx.Arg(inst, 1));
    state.module.AddFunction(spv::OpShiftRightLogical, TypeU32(state), shifted, selected, shift);
    state.module.AddFunction(spv::OpBitwiseAnd, TypeU32(state), index, shifted, ConstantU32(state, 15u));
    state.module.AddFunction(spv::OpBitwiseOr, TypeU32(state), target, rowValue, index);
    const auto shuffled = ctx.ShuffleInHalf(inst, 0, target);
    if (flags.fetchInactive) {
        return shuffled;
    }
    const auto sourceActive = EmitBallotLaneActiveBool(state, ctx.Ballot(inst.Argument(3)), target);
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpSelect, TypeU32(state), result, sourceActive, shuffled, flags.boundControl ? ConstantU32(state, 0u) : ctx.Arg(inst, 4));
    return result;
}

std::uint32_t EmitBpermuteU32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    if (OneLaneWave(state)) {
        const auto* address = Resolved(inst.Argument(1));
        if (address != nullptr && address->HasImmediate()) {
            if (const auto lane = (address->ImmediateU32() >> 2u) & 31u; lane != 0u) FailOutsideHostSubgroup(ctx, inst, "ds_bpermute_b32 of lane " + std::to_string(lane));
        } else if (!OwnLaneSelectorWalk{state.program}.Address(address)) {
            FailOutsideHostSubgroup(ctx, inst, "ds_bpermute_b32 of a register-selected lane");
        }
    }
    const auto source = ctx.Arg(inst, 0);
    const auto shifted = Binary(state, spv::OpShiftRightLogical, TypeU32(state), ctx.Arg(inst, 1), ConstantU32(state, 2u));
    const auto index = Binary(state, spv::OpBitwiseAnd, TypeU32(state), shifted, ConstantU32(state, 31u));
    const auto base = Binary(state, spv::OpBitwiseAnd, TypeU32(state), EmitSubgroupLocalInvocationId(state), ConstantU32(state, ~31u));
    const auto target = Binary(state, spv::OpBitwiseOr, TypeU32(state), base, index);
    return EmitDsMaskedLaneRead(state, source, target, ctx.Arg(inst, 2));
}

std::uint32_t EmitPermuteU32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    const auto lane = EmitSubgroupLocalInvocationId(state);
    const auto base = Binary(state, spv::OpBitwiseAnd, TypeU32(state), lane, ConstantU32(state, ~31u));
    const auto own = Binary(state, spv::OpBitwiseAnd, TypeU32(state), lane, ConstantU32(state, 31u));
    auto result = ConstantU32(state, 0u);
    for (std::uint32_t source = 0; source < 32u; ++source) {
        const auto from = Binary(state, spv::OpBitwiseOr, TypeU32(state), base, ConstantU32(state, source));
        const auto value = ctx.ShuffleInHalf(inst, 0, from);
        const auto address = ctx.ShuffleInHalf(inst, 1, from);
        const auto active = ctx.ShuffleInHalf(inst, 2, from);
        const auto target = Binary(state, spv::OpBitwiseAnd, TypeU32(state), Binary(state, spv::OpShiftRightLogical, TypeU32(state), address, ConstantU32(state, 2u)), ConstantU32(state, 31u));
        const auto activeMask = Select(state, TypeU32(state), active, ConstantU32(state, ~0u), ConstantU32(state, 0u));
        const auto targetMask = Select(state, TypeU32(state), Binary(state, spv::OpIEqual, TypeBool(state), target, own), ConstantU32(state, ~0u), ConstantU32(state, 0u));
        const auto hit = Binary(state, spv::OpBitwiseAnd, TypeU32(state), activeMask, targetMask);
        result = Binary(state, spv::OpBitwiseOr, TypeU32(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), value, hit), Binary(state, spv::OpBitwiseAnd, TypeU32(state), result, Unary(state, spv::OpNot, TypeU32(state), hit)));
    }
    return result;
}

std::uint32_t EmitHalfSwapU32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    if (state.program.WaveSize() != 64u) ctx.Fail(inst, "a half-wave exchange outside a wave64 program");
    if (ctx.otherHalf != nullptr) return ctx.HalfArg(inst, 0, ctx.half ^ 1u);
    if (!state.spannedWave && !state.narrowWaveExchange && (HostSubgroupSingleLane(state) || state.hostSubgroupSize < 64u)) ctx.Fail(inst, "a half-wave exchange without a 64-lane host subgroup");
    return ctx.Shuffle(inst, 0, Binary(state, spv::OpBitwiseXor, TypeU32(state), EmitLaneId(state), ConstantU32(state, 32u)));
}

std::uint32_t EmitSwizzleU32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    state.module.AddFunction(spv::OpStore, ctx.scratchU32Variable, ctx.Arg(inst, 0));
    const auto source = EmitNative<spv::OpLoad, IrType::U32>(state, ctx.scratchU32Variable);
    const IrValue* control = inst.Argument(1);
    const auto pattern = control->HasImmediate() ? control->ImmediateU32() : 0u;
    if (const auto lane = DsSwizzleFirstLaneSource(pattern); OneLaneWave(state) && lane != 0u) FailOutsideHostSubgroup(ctx, inst, "ds_swizzle_b32 of lane " + std::to_string(lane));
    const auto target = EmitDsSwizzleTargetLane(state, EmitSubgroupLocalInvocationId(state), pattern);
    return EmitDsMaskedLaneRead(state, source, target, ctx.Arg(inst, 2));
}

std::uint32_t EmitBitCastU16F16(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitNative<spv::OpBitcast, IrType::U32>(state, arg0);
}

std::uint32_t EmitBitCastF32U32(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitNative<spv::OpBitcast, IrType::F32>(state, arg0);
}

bool SignExtendedU32(const IrValue& root) {
    std::vector<const IrValue*> work{&root};
    std::unordered_set<const IrValue*> visited;
    while (!work.empty()) {
        const IrValue* value = Resolved(work.back());
        work.pop_back();
        if (value == nullptr || value->HasImmediate() || !visited.insert(value).second) continue;
        switch (value->Opcode()) {
            case IrOpcode::BitFieldSExtract:
            case IrOpcode::ShiftRightArithmetic32:
                return true;
            case IrOpcode::Phi:
                for (std::size_t index = 0; index < value->ArgumentCount(); ++index) work.push_back(value->Argument(index));
                break;
            case IrOpcode::Select:
            case IrOpcode::SelectU32:
                if (value->ArgumentCount() >= 3u) {
                    work.push_back(value->Argument(1u));
                    work.push_back(value->Argument(2u));
                }
                break;
            case IrOpcode::WriteLane:
                if (value->ArgumentCount() >= 3u) {
                    work.push_back(value->Argument(0u));
                    work.push_back(value->Argument(2u));
                }
                break;
            case IrOpcode::DppUpdateU32:
                if (value->ArgumentCount() >= 2u) {
                    work.push_back(value->Argument(0u));
                    work.push_back(value->Argument(1u));
                }
                break;
            case IrOpcode::Permlane16U32: {
                const auto flags = value->Flags<PermlaneFlags>();
                if (value->ArgumentCount() >= 1u) work.push_back(value->Argument(0u));
                if (!flags.fetchInactive && !flags.boundControl && value->ArgumentCount() > 4u) work.push_back(value->Argument(4u));
                break;
            }
            case IrOpcode::ReadFirstLane:
            case IrOpcode::ReadLane:
            case IrOpcode::DppMoveU32:
            case IrOpcode::BpermuteU32:
            case IrOpcode::PermuteU32:
            case IrOpcode::HalfSwapU32:
            case IrOpcode::SwizzleU32:
            case IrOpcode::BitCastU32F32:
            case IrOpcode::ConvertU32U16:
            case IrOpcode::ConvertU32U8:
                if (value->ArgumentCount() >= 1u) work.push_back(value->Argument(0u));
                break;
            default:
                break;
        }
    }
    return false;
}

std::uint32_t EmitConvertF32U32(SpirvEmitterState& state, const IrValue& inst, std::uint32_t arg0) {
    if (!SignExtendedU32(*inst.Argument(0))) return EmitNative<spv::OpConvertUToF, IrType::F32>(state, arg0);
    const auto u32 = TypeU32(state);
    const auto f32 = TypeF32(state);
    const auto negative = Binary(state, spv::OpSLessThan, TypeBool(state), Unary(state, spv::OpBitcast, TypeI32(state), arg0), ConstantI32(state, 0));
    const auto half = Binary(state, spv::OpBitwiseOr, u32, Binary(state, spv::OpShiftRightLogical, u32, arg0, ConstantU32(state, 1u)), Binary(state, spv::OpBitwiseAnd, u32, arg0, ConstantU32(state, 1u)));
    const auto magnitude = Unary(state, spv::OpConvertSToF, f32, Unary(state, spv::OpBitcast, TypeI32(state), Select(state, u32, negative, half, arg0)));
    return Select(state, f32, negative, ExactMul(state, magnitude, ConstantF32(state, 0x40000000u)), magnitude);
}

std::uint32_t EmitCompositeConstructU64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpCompositeConstruct, IrType::U64>(state, arg0, arg1);
}

std::uint32_t EmitCompositeConstructU32x2(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpCompositeConstruct, IrType::U32x2>(state, arg0, arg1);
}

std::uint32_t EmitCompositeConstructU32x3(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    return EmitNative<spv::OpCompositeConstruct, IrType::U32x3>(state, arg0, arg1, arg2);
}

std::uint32_t EmitCompositeConstructF32x2(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpCompositeConstruct, IrType::F32x2>(state, arg0, arg1);
}

std::uint32_t EmitCompositeConstructU32x4(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2, std::uint32_t arg3) {
    return EmitNative<spv::OpCompositeConstruct, IrType::U32x4>(state, arg0, arg1, arg2, arg3);
}

std::uint32_t EmitBitFieldInsert(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2, std::uint32_t arg3) {
    return EmitNative<spv::OpBitFieldInsert, IrType::U32>(state, arg0, arg1, arg2, arg3);
}

std::uint32_t EmitBitFieldUExtract(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    return EmitNative<spv::OpBitFieldUExtract, IrType::U32>(state, arg0, arg1, arg2);
}

std::uint32_t EmitBitFieldSExtract(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    return EmitNative<spv::OpBitFieldSExtract, IrType::U32>(state, arg0, arg1, arg2);
}

std::uint32_t EmitSelectU1(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    return EmitNative<spv::OpSelect, IrType::U1>(state, arg0, arg1, arg2);
}

std::uint32_t EmitSelectU32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    return EmitNative<spv::OpSelect, IrType::U32>(state, arg0, arg1, arg2);
}

std::uint32_t EmitSelectF32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    return EmitNative<spv::OpSelect, IrType::F32>(state, arg0, arg1, arg2);
}

std::uint32_t EmitIAdd32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpIAdd, IrType::U32>(state, arg0, arg1);
}

std::uint32_t EmitISub32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpISub, IrType::U32>(state, arg0, arg1);
}

std::uint32_t EmitIMul32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpIMul, IrType::U32>(state, arg0, arg1);
}

std::uint32_t EmitUDiv32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpUDiv, IrType::U32>(state, arg0, arg1);
}

std::uint32_t EmitIAddCarry32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpIAddCarry, IrType::U32x2>(state, arg0, arg1);
}

std::uint32_t EmitShiftLeftLogical32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpShiftLeftLogical, IrType::U32>(state, arg0, arg1);
}

std::uint32_t EmitShiftRightLogical32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpShiftRightLogical, IrType::U32>(state, arg0, arg1);
}

std::uint32_t EmitShiftRightArithmetic32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpShiftRightArithmetic, IrType::U32>(state, arg0, arg1);
}

std::uint32_t EmitBitwiseAnd32(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t arg0, std::uint32_t arg1) {
    auto& state = ctx.state;
    if (ImmediateBits(inst.Argument(1), 0x7fffffffu)) return EmitF32NanSource(state, arg0, false).magnitude;
    if (ImmediateBits(inst.Argument(0), 0x7fffffffu)) return EmitF32NanSource(state, arg1, false).magnitude;
    return EmitNative<spv::OpBitwiseAnd, IrType::U32>(state, arg0, arg1);
}

std::uint32_t EmitBitwiseOr32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpBitwiseOr, IrType::U32>(state, arg0, arg1);
}

std::uint32_t EmitBitwiseXor32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpBitwiseXor, IrType::U32>(state, arg0, arg1);
}

std::uint32_t EmitBitwiseNot32(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitNative<spv::OpNot, IrType::U32>(state, arg0);
}

std::uint32_t EmitBitReverse32(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitNative<spv::OpBitReverse, IrType::U32>(state, arg0);
}

std::uint32_t EmitBitCount32(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitNative<spv::OpBitCount, IrType::U32>(state, arg0);
}

std::uint32_t EmitSLessThan32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpSLessThan, IrType::U1>(state, arg0, arg1);
}

std::uint32_t EmitULessThan32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpULessThan, IrType::U1>(state, arg0, arg1);
}

std::uint32_t EmitIEqual32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpIEqual, IrType::U1>(state, arg0, arg1);
}

std::uint32_t EmitSLessThanEqual32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpSLessThanEqual, IrType::U1>(state, arg0, arg1);
}

std::uint32_t EmitULessThanEqual32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpULessThanEqual, IrType::U1>(state, arg0, arg1);
}

std::uint32_t EmitSGreaterThan32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpSGreaterThan, IrType::U1>(state, arg0, arg1);
}

std::uint32_t EmitUGreaterThan32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpUGreaterThan, IrType::U1>(state, arg0, arg1);
}

std::uint32_t EmitINotEqual32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpINotEqual, IrType::U1>(state, arg0, arg1);
}

std::uint32_t EmitSGreaterThanEqual32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpSGreaterThanEqual, IrType::U1>(state, arg0, arg1);
}

std::uint32_t EmitUGreaterThanEqual32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpUGreaterThanEqual, IrType::U1>(state, arg0, arg1);
}

std::uint32_t EmitLogicalOr(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpLogicalOr, IrType::U1>(state, arg0, arg1);
}

std::uint32_t EmitLogicalAnd(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpLogicalAnd, IrType::U1>(state, arg0, arg1);
}

std::uint32_t EmitLogicalXor(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpLogicalNotEqual, IrType::U1>(state, arg0, arg1);
}

std::uint32_t EmitLogicalNot(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitNative<spv::OpLogicalNot, IrType::U1>(state, arg0);
}

std::uint32_t EmitFPOrdEqual32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpFOrdEqual, IrType::U1>(state, arg0, arg1);
}

std::uint32_t EmitFPUnordEqual32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpFUnordEqual, IrType::U1>(state, arg0, arg1);
}

static std::uint32_t BothOrderedBits32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    const auto ordered = [&](std::uint32_t value) {
        const auto magnitude = EmitNative<spv::OpBitwiseAnd, IrType::U32>(state, EmitNative<spv::OpBitcast, IrType::U32>(state, value), ConstantU32(state, 0x7fffffffu));
        return EmitNative<spv::OpULessThanEqual, IrType::U1>(state, magnitude, ConstantU32(state, 0x7f800000u));
    };
    return EmitNative<spv::OpLogicalAnd, IrType::U1>(state, ordered(arg0), ordered(arg1));
}

std::uint32_t EmitFPOrdNotEqual32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpLogicalAnd, IrType::U1>(state, EmitNative<spv::OpFUnordNotEqual, IrType::U1>(state, arg0, arg1), BothOrderedBits32(state, arg0, arg1));
}

std::uint32_t EmitFPUnordNotEqual32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpFUnordNotEqual, IrType::U1>(state, arg0, arg1);
}

std::uint32_t EmitFPOrdLessThan32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpLogicalAnd, IrType::U1>(state, EmitNative<spv::OpFOrdLessThan, IrType::U1>(state, arg0, arg1), BothOrderedBits32(state, arg0, arg1));
}

std::uint32_t EmitFPUnordLessThan32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpLogicalNot, IrType::U1>(state, EmitNative<spv::OpFOrdGreaterThanEqual, IrType::U1>(state, arg0, arg1));
}

std::uint32_t EmitFPOrdGreaterThan32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpLogicalAnd, IrType::U1>(state, EmitNative<spv::OpFOrdGreaterThan, IrType::U1>(state, arg0, arg1), BothOrderedBits32(state, arg0, arg1));
}

std::uint32_t EmitFPUnordGreaterThan32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpLogicalNot, IrType::U1>(state, EmitNative<spv::OpFOrdLessThanEqual, IrType::U1>(state, arg0, arg1));
}

std::uint32_t EmitFPOrdLessThanEqual32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpFOrdLessThanEqual, IrType::U1>(state, arg0, arg1);
}

std::uint32_t EmitFPUnordLessThanEqual32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpLogicalNot, IrType::U1>(state, EmitNative<spv::OpFOrdGreaterThan, IrType::U1>(state, arg0, arg1));
}

std::uint32_t EmitFPOrdGreaterThanEqual32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpFOrdGreaterThanEqual, IrType::U1>(state, arg0, arg1);
}

std::uint32_t EmitFPUnordGreaterThanEqual32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpLogicalNot, IrType::U1>(state, EmitNative<spv::OpFOrdLessThan, IrType::U1>(state, arg0, arg1));
}

std::uint32_t EmitFPAdd32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    if (state.fusedExactArithmetic) return Exact(state, EmitGlsl<GLSLstd450Fma, IrType::F32>(state, ConstantF32(state, 0x3f800000u), arg0, arg1));
    return Exact(state, EmitNative<spv::OpFAdd, IrType::F32>(state, arg0, arg1));
}

std::uint32_t EmitFPSub32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    if (state.fusedExactArithmetic) return Exact(state, EmitGlsl<GLSLstd450Fma, IrType::F32>(state, ConstantF32(state, 0xbf800000u), arg1, arg0));
    return Exact(state, EmitNative<spv::OpFSub, IrType::F32>(state, arg0, arg1));
}

std::uint32_t EmitFPMul32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    if (state.fusedExactArithmetic) return Exact(state, EmitGlsl<GLSLstd450Fma, IrType::F32>(state, arg0, arg1, ConstantF32(state, 0x80000000u)));
    return Exact(state, EmitNative<spv::OpFMul, IrType::F32>(state, arg0, arg1));
}

std::uint32_t EmitAddU32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpIAdd, IrType::U32>(state, arg0, arg1);
}

std::uint32_t EmitTBufferSelectF32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    return EmitNative<spv::OpSelect, IrType::F32>(state, arg0, arg1, arg2);
}

std::uint32_t EmitSelectValueU32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    return EmitNative<spv::OpSelect, IrType::U32>(state, arg0, arg1, arg2);
}

std::uint32_t EmitOrU32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpBitwiseOr, IrType::U32>(state, arg0, arg1);
}

std::uint32_t EmitBitcastF32ToU32(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitNative<spv::OpBitcast, IrType::U32>(state, arg0);
}

std::uint32_t EmitBitcastU32ToF32(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitNative<spv::OpBitcast, IrType::F32>(state, arg0);
}

std::uint32_t EmitAndU32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpBitwiseAnd, IrType::U32>(state, arg0, arg1);
}

std::uint32_t EmitLogicalAndBool(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpLogicalAnd, IrType::U1>(state, arg0, arg1);
}

std::uint32_t EmitLogicalOrBool(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitNative<spv::OpLogicalOr, IrType::U1>(state, arg0, arg1);
}

std::uint32_t EmitLogicalNotBool(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitNative<spv::OpLogicalNot, IrType::U1>(state, arg0);
}

std::uint32_t EmitFNegateValue(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitNative<spv::OpFNegate, IrType::F32>(state, arg0);
}

std::uint32_t EmitFAbsValue(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitGlsl<GLSLstd450FAbs, IrType::F32>(state, arg0);
}

static bool NativeF16Rte(const SpirvEmitterState& state) {
    const auto supported = [&](spv::Capability capability) {
        return std::find(state.supportedCapabilities.begin(), state.supportedCapabilities.end(), static_cast<std::uint32_t>(capability)) != state.supportedCapabilities.end();
    };
    return supported(spv::CapabilityFloat16) && supported(spv::CapabilityRoundingModeRTE) && supported(spv::CapabilityDenormPreserve);
}

static void EmitNativeF16Modes(SpirvEmitterState& state) {
    state.module.EmitCapability(spv::CapabilityFloat16);
    state.module.EmitCapability(spv::CapabilityRoundingModeRTE);
    state.module.EmitCapability(spv::CapabilityDenormPreserve);
    if (!state.nativeF16ModesEmitted) {
        state.module.AddExecutionMode(state.mainFunc, spv::ExecutionModeRoundingModeRTE, 16u);
        EmitF16DenormPreserve(state);
        state.module.AddExecutionMode(state.mainFunc, spv::ExecutionModeSignedZeroInfNanPreserve, 16u);
        state.nativeF16ModesEmitted = true;
    }
}

static std::uint32_t EmitNativeF32ToF16BitsRte(SpirvEmitterState& state, std::uint32_t value, bool nanPayloadUnused = false) {
    EmitNativeF16Modes(state);
    const auto u32 = TypeU32(state);
    const auto f16 = state.module.Type(spv::OpTypeFloat, 16u);
    const auto half = Unary(state, spv::OpFConvert, f16, value);
    const auto pair = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, state.module.Type(spv::OpTypeVector, f16, 2u), pair, half, state.module.Constant(spv::OpConstant, f16, 0u));
    const auto bits = Unary(state, spv::OpBitcast, u32, pair);
    const auto source = Unary(state, spv::OpBitcast, u32, value);
    const auto sign = Binary(state, spv::OpBitwiseAnd, u32, Binary(state, spv::OpShiftRightLogical, u32, source, ConstantU32(state, 16u)), ConstantU32(state, 0x8000u));
    if (state.float16NarrowNans) return Binary(state, spv::OpBitwiseOr, u32, sign, Binary(state, spv::OpBitwiseAnd, u32, bits, ConstantU32(state, 0x7fffu)));
    const auto magnitude = Binary(state, spv::OpBitwiseAnd, u32, source, ConstantU32(state, 0x7fffffffu));
    if (nanPayloadUnused) return Select(state, u32, Binary(state, spv::OpUGreaterThan, TypeBool(state), magnitude, ConstantU32(state, 0x7f800000u)), ConstantU32(state, 0x7e00u), bits);
    const auto payload = Binary(state, spv::OpShiftRightLogical, u32, Binary(state, spv::OpBitwiseAnd, u32, magnitude, ConstantU32(state, 0x7fffffu)), ConstantU32(state, 13u));
    const auto nan = Binary(state, spv::OpBitwiseOr, u32, ConstantU32(state, 0x7e00u), payload);
    const auto result = Select(state, u32, Binary(state, spv::OpUGreaterThan, TypeBool(state), magnitude, ConstantU32(state, 0x7f800000u)), nan, Binary(state, spv::OpBitwiseAnd, u32, bits, ConstantU32(state, 0x7fffu)));
    return Binary(state, spv::OpBitwiseOr, u32, sign, result);
}

static std::uint32_t TypeF16x2(SpirvEmitterState& state) {
    if (!NativeF16Rte(state)) FailEmit("packed f16 math needs Float16, RoundingModeRTE and DenormPreserve");
    EmitNativeF16Modes(state);
    return state.module.Type(spv::OpTypeVector, state.module.Type(spv::OpTypeFloat, 16u), 2u);
}

std::uint32_t EmitFPAdd16x2(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    const auto f16x2 = TypeF16x2(state);
    const auto sum = Binary(state, spv::OpFAdd, f16x2, Unary(state, spv::OpBitcast, f16x2, arg0), Unary(state, spv::OpBitcast, f16x2, arg1));
    return Unary(state, spv::OpBitcast, TypeU32(state), Exact(state, sum));
}

std::uint32_t EmitFPMul16x2(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    const auto f16x2 = TypeF16x2(state);
    const auto product = Binary(state, spv::OpFMul, f16x2, Unary(state, spv::OpBitcast, f16x2, arg0), Unary(state, spv::OpBitcast, f16x2, arg1));
    return Unary(state, spv::OpBitcast, TypeU32(state), Exact(state, product));
}

std::uint32_t EmitFPFma16x2(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    const auto f16x2 = TypeF16x2(state);
    if (!state.fmaFloat16 || std::find(state.supportedCapabilities.begin(), state.supportedCapabilities.end(), static_cast<std::uint32_t>(spv::CapabilityFMAKHR)) == state.supportedCapabilities.end()) {
        if (!state.float16FusedFma) FailEmit("packed f16 fma needs FMAKHR with the f16 fma feature or a device whose f16 Fma is fused");
        const auto fused = EmitExt(state, f16x2, GLSLstd450Fma, {Unary(state, spv::OpBitcast, f16x2, arg0), Unary(state, spv::OpBitcast, f16x2, arg1), Unary(state, spv::OpBitcast, f16x2, arg2)});
        return Unary(state, spv::OpBitcast, TypeU32(state), Exact(state, fused));
    }
    state.module.EmitCapability(spv::CapabilityFMAKHR);
    state.module.EmitExtension("SPV_KHR_fma");
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpFmaKHR, f16x2, result, Unary(state, spv::OpBitcast, f16x2, arg0), Unary(state, spv::OpBitcast, f16x2, arg1), Unary(state, spv::OpBitcast, f16x2, arg2));
    return Unary(state, spv::OpBitcast, TypeU32(state), Exact(state, result));
}

static std::uint32_t TypeU16x2(SpirvEmitterState& state) {
    if (std::find(state.supportedCapabilities.begin(), state.supportedCapabilities.end(), static_cast<std::uint32_t>(spv::CapabilityInt16)) == state.supportedCapabilities.end()) FailEmit("packed 16-bit integer math needs Int16");
    state.module.EmitCapability(spv::CapabilityInt16);
    return state.module.Type(spv::OpTypeVector, state.module.Type(spv::OpTypeInt, 16u, 0u), 2u);
}

std::uint32_t EmitSplatLowU16x2(SpirvEmitterState& state, std::uint32_t value) {
    const auto type = TypeU16x2(state);
    const auto lanes = Unary(state, spv::OpBitcast, type, value);
    const auto splat = state.module.AllocateId();
    state.module.AddFunction(spv::OpVectorShuffle, type, splat, lanes, lanes, 0u, 0u);
    return Unary(state, spv::OpBitcast, TypeU32(state), splat);
}

static std::uint32_t EmitInteger16x2(SpirvEmitterState& state, std::uint32_t opcode, std::uint32_t arg0, std::uint32_t arg1) {
    const auto u16x2 = TypeU16x2(state);
    const auto result = Binary(state, opcode, u16x2, Unary(state, spv::OpBitcast, u16x2, arg0), Unary(state, spv::OpBitcast, u16x2, arg1));
    return Unary(state, spv::OpBitcast, TypeU32(state), result);
}

static std::uint32_t EmitShift16x2(SpirvEmitterState& state, std::uint32_t opcode, std::uint32_t value, std::uint32_t count) {
    const auto u16x2 = TypeU16x2(state);
    const auto u16 = state.module.Type(spv::OpTypeInt, 16u, 0u);
    const auto fifteen = state.module.Constant(spv::OpConstant, u16, 15u);
    const auto mask = state.module.Constant(spv::OpConstantComposite, u16x2, fifteen, fifteen);
    const auto amount = Binary(state, spv::OpBitwiseAnd, u16x2, Unary(state, spv::OpBitcast, u16x2, count), mask);
    const auto result = Binary(state, opcode, u16x2, Unary(state, spv::OpBitcast, u16x2, value), amount);
    return Unary(state, spv::OpBitcast, TypeU32(state), result);
}

static std::uint32_t EmitMinMax16x2(SpirvEmitterState& state, std::uint32_t opcode, std::uint32_t arg0, std::uint32_t arg1) {
    const auto u16x2 = TypeU16x2(state);
    const auto result = EmitExt(state, u16x2, opcode, {Unary(state, spv::OpBitcast, u16x2, arg0), Unary(state, spv::OpBitcast, u16x2, arg1)});
    return Unary(state, spv::OpBitcast, TypeU32(state), result);
}

std::uint32_t EmitIAdd16x2(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitInteger16x2(state, spv::OpIAdd, arg0, arg1);
}

std::uint32_t EmitISub16x2(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitInteger16x2(state, spv::OpISub, arg0, arg1);
}

std::uint32_t EmitIMul16x2(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitInteger16x2(state, spv::OpIMul, arg0, arg1);
}

std::uint32_t EmitShiftLeftLogical16x2(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitShift16x2(state, spv::OpShiftLeftLogical, arg0, arg1);
}

std::uint32_t EmitShiftRightLogical16x2(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitShift16x2(state, spv::OpShiftRightLogical, arg0, arg1);
}

std::uint32_t EmitShiftRightArithmetic16x2(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitShift16x2(state, spv::OpShiftRightArithmetic, arg0, arg1);
}

std::uint32_t EmitSMin16x2(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitMinMax16x2(state, GLSLstd450SMin, arg0, arg1);
}

std::uint32_t EmitSMax16x2(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitMinMax16x2(state, GLSLstd450SMax, arg0, arg1);
}

std::uint32_t EmitUMin16x2(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitMinMax16x2(state, GLSLstd450UMin, arg0, arg1);
}

std::uint32_t EmitUMax16x2(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return EmitMinMax16x2(state, GLSLstd450UMax, arg0, arg1);
}

std::uint32_t EmitF32ToF16BitsRte(SpirvEmitterState& state, std::uint32_t value) {
    if (NativeF16Rte(state)) return EmitNativeF32ToF16BitsRte(state, value);
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto constant = [&](std::uint32_t bits) { return ConstantU32(state, bits); };
    const auto op = [&](spv::Op opcode, std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, opcode, u32, lhs, rhs); };
    const auto test = [&](spv::Op opcode, std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, opcode, boolean, lhs, rhs); };
    const auto pick = [&](std::uint32_t condition, std::uint32_t yes, std::uint32_t no) { return Select(state, u32, condition, yes, no); };
    const auto roundEven = [&](std::uint32_t mantissa, std::uint32_t shift) {
        const auto truncated = op(spv::OpShiftRightLogical, mantissa, shift);
        const auto remainder = op(spv::OpBitwiseAnd, mantissa, op(spv::OpISub, op(spv::OpShiftLeftLogical, constant(1u), shift), constant(1u)));
        const auto half = op(spv::OpShiftLeftLogical, constant(1u), op(spv::OpISub, shift, constant(1u)));
        const auto above = test(spv::OpUGreaterThan, remainder, half);
        const auto tie = Binary(state, spv::OpLogicalAnd, boolean, test(spv::OpIEqual, remainder, half), test(spv::OpINotEqual, op(spv::OpBitwiseAnd, truncated, constant(1u)), constant(0u)));
        return op(spv::OpIAdd, truncated, pick(Binary(state, spv::OpLogicalOr, boolean, above, tie), constant(1u), constant(0u)));
    };
    const auto bits = Unary(state, spv::OpBitcast, u32, value);
    const auto sign = op(spv::OpBitwiseAnd, op(spv::OpShiftRightLogical, bits, constant(16u)), constant(0x8000u));
    const auto magnitude = op(spv::OpBitwiseAnd, bits, constant(0x7fffffffu));
    const auto exponent = op(spv::OpShiftRightLogical, magnitude, constant(23u));
    const auto normal = op(spv::OpISub, roundEven(magnitude, constant(13u)), constant(112u << 10u));
    const auto mantissa = op(spv::OpBitwiseOr, op(spv::OpBitwiseAnd, magnitude, constant(0x7fffffu)), constant(0x800000u));
    const auto shift = Select(state, u32, test(spv::OpULessThan, exponent, constant(102u)), constant(31u), op(spv::OpISub, constant(126u), exponent));
    const auto subnormal = pick(test(spv::OpULessThan, exponent, constant(102u)), constant(0u), roundEven(mantissa, shift));
    auto result = pick(test(spv::OpULessThan, magnitude, constant(0x38800000u)), subnormal, normal);
    result = pick(test(spv::OpUGreaterThanEqual, magnitude, constant(0x477ff000u)), constant(0x7c00u), result);
    const auto nan = op(spv::OpBitwiseOr, constant(0x7e00u), op(spv::OpShiftRightLogical, op(spv::OpBitwiseAnd, magnitude, constant(0x7fffffu)), constant(13u)));
    result = pick(test(spv::OpUGreaterThan, magnitude, constant(0x7f800000u)), nan, result);
    return op(spv::OpBitwiseOr, sign, result);
}

static std::uint32_t PackHalf2x16(SpirvEmitterState& state, std::uint32_t arg0, bool nanPayloadUnused) {
    const auto component = [&](std::uint32_t index) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, TypeF32(state), value, arg0, index);
        return nanPayloadUnused && NativeF16Rte(state) ? EmitNativeF32ToF16BitsRte(state, value, true) : EmitF32ToF16BitsRte(state, value);
    };
    const auto high = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), component(1u), ConstantU32(state, 16u));
    return Binary(state, spv::OpBitwiseOr, TypeU32(state), component(0u), high);
}

std::uint32_t EmitPackHalf2x16(SpirvEmitterState& state, std::uint32_t arg0) {
    return PackHalf2x16(state, arg0, false);
}

std::uint32_t EmitPackHalf2x16Value(SpirvEmitterState& state, const IrValue& inst, std::uint32_t arg0) {
    return PackHalf2x16(state, arg0, inst.Flags<FloatConvertFlags>().nanPayloadUnused);
}

std::uint32_t EmitFPFma32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    if (state.fmaFloat32) {
        state.module.EmitCapability(spv::CapabilityFMAKHR);
        state.module.EmitExtension("SPV_KHR_fma");
        const auto result = state.module.AllocateId();
        state.module.AddFunction(spv::OpFmaKHR, TypeF32(state), result, arg0, arg1, arg2);
        return Exact(state, result);
    }
    return Exact(state, EmitGlsl<GLSLstd450Fma, IrType::F32>(state, arg0, arg1, arg2));
}

std::uint32_t EmitFPMad32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    return EmitFPAdd32(state, EmitFPMul32(state, arg0, arg1), arg2);
}

std::uint32_t EmitFPRoundEven32(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitGlsl<GLSLstd450RoundEven, IrType::F32>(state, arg0);
}

std::uint32_t EmitFPFloor32(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitGlsl<GLSLstd450Floor, IrType::F32>(state, arg0);
}

std::uint32_t EmitFPCeil32(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitGlsl<GLSLstd450Ceil, IrType::F32>(state, arg0);
}

std::uint32_t EmitFPTrunc32(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitGlsl<GLSLstd450Trunc, IrType::F32>(state, arg0);
}

std::uint32_t EmitFPFract32(SpirvEmitterState& state, std::uint32_t arg0) {
    const auto magnitude = EmitGlsl<GLSLstd450FAbs, IrType::F32>(state, arg0);
    const auto fraction = EmitGlsl<GLSLstd450Fract, IrType::F32>(state, magnitude);
    const auto complement = EmitFPSub32(state, ConstantF32(state, 0x3f800000u), fraction);
    const auto negative = Binary(state, spv::OpFOrdLessThan, TypeBool(state), arg0, ConstantF32(state, 0u));
    const auto partial = Binary(state, spv::OpFOrdNotEqual, TypeBool(state), fraction, ConstantF32(state, 0u));
    const auto below = Binary(state, spv::OpLogicalAnd, TypeBool(state), negative, partial);
    return Select(state, TypeF32(state), below, complement, fraction);
}

std::uint32_t EmitBitCastF16U16(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitBitCastU16F16(state, arg0);
}

std::uint32_t EmitConvertU32U16(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitBitCastU16F16(state, arg0);
}

std::uint32_t EmitConvertU32U8(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitBitCastU16F16(state, arg0);
}

std::uint32_t EmitBitCastU32F32(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitBitCastU16F16(state, arg0);
}

static bool NarrowF16Field(const IrValue& half) {
    const IrValue* value = half.Resolve();
    while (value->Opcode() == IrOpcode::BitCastF16U16 || value->Opcode() == IrOpcode::ConvertU16U32) value = value->Argument(0)->Resolve();
    if (value->Opcode() != IrOpcode::BitFieldUExtract && value->Opcode() != IrOpcode::BitFieldSExtract) return false;
    const IrValue* count = value->Argument(2)->Resolve();
    return !count->HasImmediate() || count->ImmediateU32() < 16u;
}

static bool OnlyCompared(const IrValue& value) {
    return std::ranges::all_of(value.Uses(), [](const IrValue* user) {
        switch (user->Opcode()) {
            case IrOpcode::FPOrdEqual32:
            case IrOpcode::FPUnordEqual32:
            case IrOpcode::FPOrdNotEqual32:
            case IrOpcode::FPUnordNotEqual32:
            case IrOpcode::FPOrdLessThan32:
            case IrOpcode::FPUnordLessThan32:
            case IrOpcode::FPOrdGreaterThan32:
            case IrOpcode::FPUnordGreaterThan32:
            case IrOpcode::FPOrdLessThanEqual32:
            case IrOpcode::FPUnordLessThanEqual32:
            case IrOpcode::FPOrdGreaterThanEqual32:
            case IrOpcode::FPUnordGreaterThanEqual32:
            case IrOpcode::FPIsNan32:
                return true;
            case IrOpcode::FPAbs32:
            case IrOpcode::FPNeg32:
            case IrOpcode::Identity:
                return OnlyCompared(*user);
            default:
                return false;
        }
    });
}

std::uint32_t EmitConvertF32F16(SpirvEmitterState& state, const IrValue& inst, std::uint32_t bits) {
    if (NarrowF16Field(*inst.Argument(0))) return EmitF16BitsToF32Decoded(state, bits);
    if (!inst.Flags<FloatConvertFlags>().nanPayloadUnused && !OnlyCompared(inst)) return EmitF16BitsToF32(state, bits);
    const IrValue* half = inst.Argument(0)->Resolve();
    const bool constantNan = half->HasImmediate() && (half->ImmediateF16Bits() & 0x7fffu) > 0x7c00u;
    return constantNan ? EmitF16BitsToF32Decoded(state, bits) : EmitF16BitsToF32AnyNan(state, bits);
}

std::uint32_t EmitCompositeExtractU32x2(SpirvEmitterState& state, std::uint32_t arg0, const IrValue* arg1) {
    return EmitCompositeExtractU64(state, arg0, arg1);
}

std::uint32_t EmitCompositeExtractU32x3(SpirvEmitterState& state, std::uint32_t arg0, const IrValue* arg1) {
    return EmitCompositeExtractU64(state, arg0, arg1);
}

std::uint32_t EmitCompositeExtractU32x4(SpirvEmitterState& state, std::uint32_t arg0, const IrValue* arg1) {
    return EmitCompositeExtractU64(state, arg0, arg1);
}

std::uint32_t EmitFPAbs32(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitFAbsValue(state, arg0);
}

std::uint32_t EmitFPNeg32(SpirvEmitterState& state, std::uint32_t arg0) {
    return EmitFNegateValue(state, arg0);
}

std::uint32_t EmitFPCmpClass32(SpirvEmitterState& state, std::uint32_t value, std::uint32_t mask) {
    return EmitClassMaskF32(state, value, mask);
}

std::uint32_t EmitUndefU8(SpirvEmitterState& state, const IrValue& inst) {
    return EmitUndefU1(state, inst);
}

std::uint32_t EmitUndefU16(SpirvEmitterState& state, const IrValue& inst) {
    return EmitUndefU1(state, inst);
}

std::uint32_t EmitUndefU32(SpirvEmitterState& state, const IrValue& inst) {
    return EmitUndefU1(state, inst);
}

std::uint32_t EmitUndefU64(SpirvEmitterState& state, const IrValue& inst) {
    return EmitUndefU1(state, inst);
}

}
