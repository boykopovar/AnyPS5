#include "Optimization/NanPayloadEliminator.hpp"
#include "IntermediateRepresentation/IrBuilder.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ShaderRecompiler {

namespace {

constexpr std::size_t ExplorationBudget = std::size_t{1} << 24u;
constexpr std::size_t TieLimit = 256u;
constexpr std::uint32_t LowestNanMagnitudeF32 = 0x7f800001u;
constexpr std::uint32_t HighestNanMagnitudeF32 = 0x7fffffffu;
constexpr std::uint32_t LowestNanMagnitudeF16 = 0x7c01u;
constexpr std::uint32_t HighestNanMagnitudeF16 = 0x7fffu;
constexpr std::size_t ConditionDepth = 16u;
constexpr int AlwaysNanDepth = 24;

enum class Difference : std::uint8_t {
    Equal,
    NanPayloadF32,
    NanPayloadF16Low,
    NanPayloadF16High,
    NanPayloadF16Both,
    Arbitrary,
};

enum class NanKind : std::uint8_t {
    F32 = 0u,
    F16Low = 1u,
    F16High = 2u,
};

struct NanCause {
    const IrValue* value = nullptr;
    NanKind kind = NanKind::F32;

    [[nodiscard]] bool operator==(const NanCause&) const = default;
};

[[nodiscard]] bool isNanPayloadF16(Difference difference) {
    return difference == Difference::NanPayloadF16Low || difference == Difference::NanPayloadF16High || difference == Difference::NanPayloadF16Both;
}

[[nodiscard]] bool hasLowF16(Difference difference) {
    return difference == Difference::NanPayloadF16Low || difference == Difference::NanPayloadF16Both;
}

[[nodiscard]] bool hasHighF16(Difference difference) {
    return difference == Difference::NanPayloadF16High || difference == Difference::NanPayloadF16Both;
}

[[nodiscard]] Difference joinHalf(bool low, bool high) {
    if (low && high) return Difference::NanPayloadF16Both;
    if (low) return Difference::NanPayloadF16Low;
    if (high) return Difference::NanPayloadF16High;
    return Difference::Equal;
}

[[nodiscard]] Difference join(Difference a, Difference b) {
    if (a == Difference::Equal) return b;
    if (b == Difference::Equal) return a;
    if (a == b) return a;
    if (isNanPayloadF16(a) && isNanPayloadF16(b)) return Difference::NanPayloadF16Both;
    return Difference::Arbitrary;
}

bool isImmediate(const IrValue* value, std::uint32_t bits) {
    return value->HasImmediate() && value->ImmediateU32() == bits;
}

const IrValue* otherImmediate(const IrValue& value, std::size_t operand) {
    if (value.ArgumentCount() != 2u || operand > 1u) return nullptr;
    const IrValue* other = value.Argument(1u - operand)->Resolve();
    return other->HasImmediate() ? other : nullptr;
}

bool otherOperandIs(const IrValue& value, std::size_t operand, std::uint32_t bits) {
    const IrValue* other = otherImmediate(value, operand);
    return other != nullptr && other->ImmediateU32() == bits;
}

std::optional<std::uint32_t> anyImmediate(const IrValue& value) {
    if (value.ArgumentCount() != 2u) return std::nullopt;
    for (std::size_t index = 0; index < 2u; ++index) {
        const IrValue* argument = value.Argument(index)->Resolve();
        if (argument->HasImmediate()) return argument->ImmediateU32();
    }
    return std::nullopt;
}

bool isBitCast32(const IrValue* value) {
    return (value->Opcode() == IrOpcode::BitCastU32F32 || value->Opcode() == IrOpcode::BitCastF32U32) && value->ArgumentCount() == 1u;
}

const IrValue* withoutBitCasts32(const IrValue* value) {
    value = value->Resolve();
    while (isBitCast32(value)) value = value->Argument(0)->Resolve();
    return value;
}

const IrValue* maskedOperand(const IrValue* value, IrOpcode opcode, std::uint32_t bits) {
    if (value->Opcode() != opcode || value->ArgumentCount() != 2u) return nullptr;
    const IrValue* lhs = value->Argument(0)->Resolve();
    const IrValue* rhs = value->Argument(1)->Resolve();
    if (isImmediate(rhs, bits)) return lhs;
    if (isImmediate(lhs, bits)) return rhs;
    return nullptr;
}

const IrValue* nanTested32(const IrValue* condition) {
    condition = condition->Resolve();
    if (condition->Opcode() == IrOpcode::FPIsNan32 && condition->ArgumentCount() == 1u) return withoutBitCasts32(condition->Argument(0));
    if (condition->Opcode() != IrOpcode::UGreaterThan32 || condition->ArgumentCount() != 2u || !isImmediate(condition->Argument(1)->Resolve(), 0x7f800000u)) return nullptr;
    const IrValue* magnitude = maskedOperand(condition->Argument(0)->Resolve(), IrOpcode::BitwiseAnd32, 0x7fffffffu);
    return magnitude != nullptr ? withoutBitCasts32(magnitude) : nullptr;
}

const IrValue* shiftedNanMagnitude32(const IrValue* value, std::uint32_t& shiftOut) {
    value = value->Resolve();
    if (value->Opcode() != IrOpcode::ISub32 || value->ArgumentCount() != 2u) return nullptr;
    const IrValue* shift = value->Argument(1)->Resolve();
    if (!shift->HasImmediate() || shift->ImmediateU32() > LowestNanMagnitudeF32) return nullptr;
    const IrValue* arg0 = value->Argument(0)->Resolve();
    if (maskedOperand(arg0, IrOpcode::BitwiseAnd32, 0x7fffffffu) == nullptr) return nullptr;
    shiftOut = shift->ImmediateU32();
    return arg0;
}

const IrValue* withoutLow16Mask(const IrValue* value) {
    value = value->Resolve();
    while (true) {
        if (value->Opcode() == IrOpcode::Identity && value->ArgumentCount() == 1u) {
            value = value->Argument(0)->Resolve();
            continue;
        }
        if (const IrValue* masked = maskedOperand(value, IrOpcode::BitwiseAnd32, 0xffffu)) {
            value = masked->Resolve();
            continue;
        }
        if (value->Opcode() == IrOpcode::BitFieldUExtract && value->ArgumentCount() == 3u &&
            isImmediate(value->Argument(1)->Resolve(), 0u) && isImmediate(value->Argument(2)->Resolve(), 16u)) {
            value = value->Argument(0)->Resolve();
            continue;
        }
        return value;
    }
}

const IrValue* nanTested16(const IrValue* condition, int depth = 0) {
    if (depth > 4) return nullptr;
    condition = condition->Resolve();
    if (condition->Opcode() == IrOpcode::LogicalAnd && condition->ArgumentCount() == 2u) {
        if (const IrValue* left = nanTested16(condition->Argument(0), depth + 1); left != nullptr) return left;
        return nanTested16(condition->Argument(1), depth + 1);
    }
    if (condition->Opcode() != IrOpcode::UGreaterThan32 || condition->ArgumentCount() != 2u || !isImmediate(condition->Argument(1)->Resolve(), 0x7c00u)) return nullptr;
    const IrValue* magnitude = maskedOperand(condition->Argument(0)->Resolve(), IrOpcode::BitwiseAnd32, 0x7fffu);
    return magnitude != nullptr ? magnitude->Resolve() : nullptr;
}

bool isSelect(const IrValue& value) {
    return (value.Opcode() == IrOpcode::SelectU32 || value.Opcode() == IrOpcode::SelectF32) && value.ArgumentCount() == 3u;
}

bool isLogical(IrOpcode opcode) {
    return opcode == IrOpcode::LogicalOr || opcode == IrOpcode::LogicalAnd || opcode == IrOpcode::LogicalNot;
}

bool isNanImmediate32(const IrValue* value) {
    return value->HasImmediate() && (value->Type() == IrType::U32 || value->Type() == IrType::F32) && (value->ImmediateU32() & 0x7fffffffu) > 0x7f800000u;
}

bool isNanImmediate16(const IrValue* value) {
    return value->HasImmediate() && value->Type() == IrType::U32 && (value->ImmediateU32() & 0xffff0000u) == 0u && (value->ImmediateU32() & 0x7fffu) > 0x7c00u;
}

bool neverNanF16Low(const IrValue* value) {
    value = value->Resolve();
    if (value->HasImmediate() && value->Type() == IrType::U32) return (value->ImmediateU32() & 0x7fffu) <= 0x7c00u;
    if (maskedOperand(value, IrOpcode::BitwiseAnd32, 0x8000u) != nullptr) return true;
    if (value->Opcode() == IrOpcode::BitwiseOr32 && value->ArgumentCount() == 2u) {
        for (std::size_t index = 0; index < 2u; ++index) {
            const IrValue* other = otherImmediate(*value, index);
            if (other != nullptr && (other->ImmediateU32() & 0x7fffu) <= 0x7c00u && maskedOperand(value->Argument(index)->Resolve(), IrOpcode::BitwiseAnd32, 0x8000u) != nullptr) return true;
        }
    }
    return false;
}

bool zeroUpper16(const IrValue* value, int depth = 0) {
    if (depth > 16) return false;
    value = value->Resolve();
    if (value->HasImmediate()) return value->Type() == IrType::U32 && (value->ImmediateU32() & 0xffff0000u) == 0u;
    switch (value->Opcode()) {
        case IrOpcode::ConvertU32U16:
        case IrOpcode::ConvertU32U8:
            return true;
        case IrOpcode::Identity:
            return value->ArgumentCount() == 1u && zeroUpper16(value->Argument(0), depth + 1);
        case IrOpcode::BitFieldUExtract: {
            if (value->ArgumentCount() != 3u) return false;
            const IrValue* offset = value->Argument(1)->Resolve();
            const IrValue* width = value->Argument(2)->Resolve();
            if (!offset->HasImmediate() || !width->HasImmediate()) return false;
            const std::uint32_t offsetBits = offset->ImmediateU32();
            const std::uint32_t widthBits = width->ImmediateU32();
            return offsetBits <= 32u && widthBits <= 16u && widthBits <= 32u - offsetBits;
        }
        case IrOpcode::ShiftRightLogical32: {
            if (value->ArgumentCount() != 2u || !value->Argument(1)->Resolve()->HasImmediate()) return false;
            const std::uint32_t shift = value->Argument(1)->Resolve()->ImmediateU32();
            return shift >= 16u && shift < 32u;
        }
        case IrOpcode::BitwiseAnd32: {
            if (value->ArgumentCount() != 2u) return false;
            const auto imm = anyImmediate(*value);
            if (imm.has_value() && (*imm & 0xffff0000u) == 0u) return true;
            return zeroUpper16(value->Argument(0), depth + 1) || zeroUpper16(value->Argument(1), depth + 1);
        }
        case IrOpcode::BitwiseOr32:
        case IrOpcode::BitwiseXor32:
            return value->ArgumentCount() == 2u && zeroUpper16(value->Argument(0), depth + 1) && zeroUpper16(value->Argument(1), depth + 1);
        case IrOpcode::SelectU32:
            return value->ArgumentCount() == 3u && zeroUpper16(value->Argument(1), depth + 1) && zeroUpper16(value->Argument(2), depth + 1);
        case IrOpcode::FPAdd16x2:
        case IrOpcode::FPMul16x2:
            return value->ArgumentCount() == 2u && zeroUpper16(value->Argument(0), depth + 1) && zeroUpper16(value->Argument(1), depth + 1);
        case IrOpcode::FPFma16x2:
            return value->ArgumentCount() == 3u && zeroUpper16(value->Argument(0), depth + 1) && zeroUpper16(value->Argument(1), depth + 1) && zeroUpper16(value->Argument(2), depth + 1);
        default:
            return false;
    }
}

bool sameUpper16(const IrValue* a, const IrValue* b) {
    a = a->Resolve();
    b = b->Resolve();
    if (a == b) return true;
    if (zeroUpper16(a) && zeroUpper16(b)) return true;
    if (maskedOperand(a, IrOpcode::BitwiseOr32, 0x0200u) == b) return true;
    if (maskedOperand(b, IrOpcode::BitwiseOr32, 0x0200u) == a) return true;
    return false;
}

bool isMinMax32(IrOpcode opcode) {
    switch (opcode) {
        case IrOpcode::FPMin32: case IrOpcode::FPMax32: case IrOpcode::FPMinTri32: case IrOpcode::FPMaxTri32: case IrOpcode::FPMedTri32:
            return true;
        default:
            return false;
    }
}

bool hasNumberImmediate32(const IrValue& value) {
    for (std::size_t index = 0; index < value.ArgumentCount(); ++index) {
        const IrValue* argument = value.Argument(index)->Resolve();
        if (argument->HasImmediate() && argument->Type() == IrType::F32 && !isNanImmediate32(argument)) return true;
    }
    return false;
}

bool isOrderedCompare(IrOpcode opcode) {
    switch (opcode) {
        case IrOpcode::FPOrdEqual32: case IrOpcode::FPOrdNotEqual32: case IrOpcode::FPOrdLessThan32:
        case IrOpcode::FPOrdGreaterThan32: case IrOpcode::FPOrdLessThanEqual32: case IrOpcode::FPOrdGreaterThanEqual32:
            return true;
        default:
            return false;
    }
}

bool isUnorderedCompare(IrOpcode opcode) {
    switch (opcode) {
        case IrOpcode::FPUnordEqual32: case IrOpcode::FPUnordNotEqual32: case IrOpcode::FPUnordLessThan32:
        case IrOpcode::FPUnordGreaterThan32: case IrOpcode::FPUnordLessThanEqual32: case IrOpcode::FPUnordGreaterThanEqual32:
            return true;
        default:
            return false;
    }
}

bool isUnsignedCompare(IrOpcode opcode) {
    switch (opcode) {
        case IrOpcode::ULessThan32: case IrOpcode::ULessThanEqual32: case IrOpcode::UGreaterThan32:
        case IrOpcode::UGreaterThanEqual32: case IrOpcode::IEqual32: case IrOpcode::INotEqual32:
            return true;
        default:
            return false;
    }
}

bool compareAt(IrOpcode opcode, std::uint32_t lhs, std::uint32_t rhs) {
    switch (opcode) {
        case IrOpcode::ULessThan32: return lhs < rhs;
        case IrOpcode::ULessThanEqual32: return lhs <= rhs;
        case IrOpcode::UGreaterThan32: return lhs > rhs;
        case IrOpcode::UGreaterThanEqual32: return lhs >= rhs;
        case IrOpcode::IEqual32: return lhs == rhs;
        case IrOpcode::INotEqual32: return lhs != rhs;
        default: return false;
    }
}

std::optional<bool> compareOverNanMagnitudes(IrOpcode opcode, std::size_t operand, std::uint32_t constant, std::uint32_t lowest, std::uint32_t highest) {
    const auto at = [&](std::uint32_t magnitude) { return operand == 0u ? compareAt(opcode, magnitude, constant) : compareAt(opcode, constant, magnitude); };
    if (opcode == IrOpcode::IEqual32 || opcode == IrOpcode::INotEqual32) {
        if (constant >= lowest && constant <= highest) return std::nullopt;
        return at(lowest);
    }
    if (at(lowest) != at(highest)) return std::nullopt;
    return at(lowest);
}

std::uint8_t nanBit(NanKind kind) {
    return static_cast<std::uint8_t>(1u << static_cast<unsigned>(kind));
}

std::uint8_t propagatesNanMask(const IrValue& user, std::size_t operand, NanKind kind) {
    const IrOpcode opcode = user.Opcode();
    if (kind == NanKind::F32) {
        switch (opcode) {
            case IrOpcode::NanPropagateF32:
                return operand == 0u ? nanBit(NanKind::F32) : 0u;
            case IrOpcode::ConvertF16F32:
                return nanBit(NanKind::F16Low);
            case IrOpcode::Identity:
            case IrOpcode::BitCastU32F32:
            case IrOpcode::BitCastF32U32:
            case IrOpcode::FPAbs32:
            case IrOpcode::FPNeg32:
            case IrOpcode::FPAdd32:
            case IrOpcode::FPSub32:
            case IrOpcode::FPMul32:
            case IrOpcode::FPFma32:
            case IrOpcode::FPMad32:
            case IrOpcode::FPFract32:
            case IrOpcode::FPFloor32:
            case IrOpcode::FPCeil32:
            case IrOpcode::FPTrunc32:
            case IrOpcode::FPRoundEven32:
            case IrOpcode::FPSqrt:
            case IrOpcode::FPExp2:
            case IrOpcode::FPLog2:
            case IrOpcode::FPSin:
            case IrOpcode::FPCos:
            case IrOpcode::FPRecip32:
            case IrOpcode::FPRecipIFlag32:
            case IrOpcode::FPRecipSqrt32:
                return nanBit(NanKind::F32);
            case IrOpcode::BitwiseAnd32:
                return otherOperandIs(user, operand, 0x7fffffffu) ? nanBit(NanKind::F32) : 0u;
            case IrOpcode::BitwiseXor32:
                return otherOperandIs(user, operand, 0x80000000u) ? nanBit(NanKind::F32) : 0u;
            case IrOpcode::BitwiseOr32:
                return (otherOperandIs(user, operand, 0x00400000u) || otherOperandIs(user, operand, 0x80000000u)) ? nanBit(NanKind::F32) : 0u;
            case IrOpcode::UMax32: {
                const IrValue* other = otherImmediate(user, operand);
                return other != nullptr && other->ImmediateU32() <= 0x7f800000u ? nanBit(NanKind::F32) : 0u;
            }
            default:
                return 0u;
        }
    }
    if (kind == NanKind::F16Low) {
        switch (opcode) {
            case IrOpcode::Identity:
            case IrOpcode::BitCastU16F16:
            case IrOpcode::BitCastF16U16:
            case IrOpcode::ConvertU32U16:
            case IrOpcode::ConvertU16U32:
            case IrOpcode::FPAdd16x2:
            case IrOpcode::FPMul16x2:
            case IrOpcode::FPFma16x2:
            case IrOpcode::BitwiseOr32:
                return nanBit(NanKind::F16Low);
            case IrOpcode::ConvertF32F16:
                return nanBit(NanKind::F32);
            case IrOpcode::SplatLowU16x2:
                return static_cast<std::uint8_t>(nanBit(NanKind::F16Low) | nanBit(NanKind::F16High));
            case IrOpcode::BitwiseAnd32:
                if (otherOperandIs(user, operand, 0xffffu) || otherOperandIs(user, operand, 0x7fffu) || otherOperandIs(user, operand, 0x7fff7fffu)) return nanBit(NanKind::F16Low);
                return 0u;
            case IrOpcode::BitwiseXor32:
                if (otherOperandIs(user, operand, 0x8000u) || otherOperandIs(user, operand, 0x80008000u)) return nanBit(NanKind::F16Low);
                return 0u;
            case IrOpcode::ShiftLeftLogical32:
                return operand == 0u && user.ArgumentCount() == 2u && isImmediate(user.Argument(1)->Resolve(), 16u) ? nanBit(NanKind::F16High) : 0u;
            case IrOpcode::BitFieldUExtract:
                return operand == 0u && user.ArgumentCount() == 3u && isImmediate(user.Argument(1)->Resolve(), 0u) && isImmediate(user.Argument(2)->Resolve(), 16u) ? nanBit(NanKind::F16Low) : 0u;
            case IrOpcode::BitFieldInsert:
                if (user.ArgumentCount() != 4u || !isImmediate(user.Argument(3)->Resolve(), 16u)) return 0u;
                if (operand == 0u && isImmediate(user.Argument(2)->Resolve(), 16u)) return nanBit(NanKind::F16Low);
                if (operand == 1u && isImmediate(user.Argument(2)->Resolve(), 0u)) return nanBit(NanKind::F16Low);
                if (operand == 1u && isImmediate(user.Argument(2)->Resolve(), 16u)) return nanBit(NanKind::F16High);
                return 0u;
            default:
                return 0u;
        }
    }
    switch (opcode) {
        case IrOpcode::Identity:
        case IrOpcode::FPAdd16x2:
        case IrOpcode::FPMul16x2:
        case IrOpcode::FPFma16x2:
        case IrOpcode::BitwiseOr32:
            return nanBit(NanKind::F16High);
        case IrOpcode::BitwiseAnd32:
            if (otherOperandIs(user, operand, 0xffff0000u) || otherOperandIs(user, operand, 0x7fff0000u) || otherOperandIs(user, operand, 0x7fff7fffu)) return nanBit(NanKind::F16High);
            return 0u;
        case IrOpcode::BitwiseXor32:
            if (otherOperandIs(user, operand, 0x80000000u) || otherOperandIs(user, operand, 0x80008000u)) return nanBit(NanKind::F16High);
            return 0u;
        case IrOpcode::ShiftRightLogical32:
            return operand == 0u && user.ArgumentCount() == 2u && isImmediate(user.Argument(1)->Resolve(), 16u) ? nanBit(NanKind::F16Low) : 0u;
        case IrOpcode::BitFieldUExtract:
            return operand == 0u && user.ArgumentCount() == 3u && isImmediate(user.Argument(1)->Resolve(), 16u) && isImmediate(user.Argument(2)->Resolve(), 16u) ? nanBit(NanKind::F16Low) : 0u;
        case IrOpcode::BitFieldInsert:
            if (user.ArgumentCount() == 4u && operand == 0u && isImmediate(user.Argument(2)->Resolve(), 0u) && isImmediate(user.Argument(3)->Resolve(), 16u)) return nanBit(NanKind::F16High);
            return 0u;
        default:
            return 0u;
    }
}

bool preservesF32CauseThroughTies(const IrValue& user) {
    switch (user.Opcode()) {
        case IrOpcode::Identity:
        case IrOpcode::BitCastU32F32:
        case IrOpcode::BitCastF32U32:
        case IrOpcode::FPAbs32:
        case IrOpcode::FPNeg32:
        case IrOpcode::FPFract32:
        case IrOpcode::FPFloor32:
        case IrOpcode::FPCeil32:
        case IrOpcode::FPTrunc32:
        case IrOpcode::FPRoundEven32:
        case IrOpcode::FPSqrt:
        case IrOpcode::FPExp2:
        case IrOpcode::FPLog2:
        case IrOpcode::FPSin:
        case IrOpcode::FPCos:
        case IrOpcode::FPRecip32:
        case IrOpcode::FPRecipIFlag32:
        case IrOpcode::FPRecipSqrt32:
            return true;
        case IrOpcode::BitwiseAnd32:
            return anyImmediate(user) == 0x7fffffffu;
        case IrOpcode::BitwiseXor32:
            return anyImmediate(user) == 0x80000000u;
        case IrOpcode::BitwiseOr32: {
            const auto imm = anyImmediate(user);
            return imm == 0x80000000u || imm == 0x00400000u;
        }
        case IrOpcode::UMax32: {
            const auto imm = anyImmediate(user);
            return imm.has_value() && *imm <= 0x7f800000u;
        }
        default:
            return false;
    }
}

bool keepsNanPayloadDifferenceF32(IrOpcode opcode) {
    switch (opcode) {
        case IrOpcode::NanPropagateF32:
        case IrOpcode::Identity: case IrOpcode::Phi: case IrOpcode::BitCastU32F32: case IrOpcode::BitCastF32U32:
        case IrOpcode::FPAbs32: case IrOpcode::FPNeg32: case IrOpcode::FPAdd32: case IrOpcode::FPSub32: case IrOpcode::FPMul32:
        case IrOpcode::FPFma32: case IrOpcode::FPMad32:
        case IrOpcode::FPMin32: case IrOpcode::FPMax32: case IrOpcode::FPMinTri32: case IrOpcode::FPMaxTri32: case IrOpcode::FPMedTri32:
        case IrOpcode::FPFract32: case IrOpcode::FPFloor32: case IrOpcode::FPCeil32: case IrOpcode::FPTrunc32: case IrOpcode::FPRoundEven32:
        case IrOpcode::FPRecip32: case IrOpcode::FPRecipIFlag32: case IrOpcode::FPRecipSqrt32:
        case IrOpcode::FPSqrt: case IrOpcode::FPSin: case IrOpcode::FPCos: case IrOpcode::FPExp2: case IrOpcode::FPLog2:
        case IrOpcode::CompositeConstructU32x2: case IrOpcode::CompositeConstructU32x3: case IrOpcode::CompositeConstructU32x4: case IrOpcode::CompositeConstructF32x2:
            return true;
        default:
            return false;
    }
}

bool pureOperation(IrOpcode opcode) {
    switch (opcode) {
        case IrOpcode::NanPropagateF32:
        case IrOpcode::Identity: case IrOpcode::Phi: case IrOpcode::Select: case IrOpcode::SelectU1: case IrOpcode::SelectU32: case IrOpcode::SelectF32:
        case IrOpcode::BitCastU32F32: case IrOpcode::BitCastF32U32: case IrOpcode::BitCastU16F16: case IrOpcode::BitCastF16U16:
        case IrOpcode::IAdd32: case IrOpcode::ISub32: case IrOpcode::IMul32: case IrOpcode::INegate32: case IrOpcode::IAbs32:
        case IrOpcode::IAdd64: case IrOpcode::IAddCarry32: case IrOpcode::ISub64: case IrOpcode::IMul64:
        case IrOpcode::ShiftLeftLogical32: case IrOpcode::ShiftLeftLogical64: case IrOpcode::ShiftRightLogical32: case IrOpcode::ShiftRightLogical64:
        case IrOpcode::ShiftRightArithmetic32: case IrOpcode::ShiftRightArithmetic64:
        case IrOpcode::BitwiseAnd32: case IrOpcode::BitwiseAnd64: case IrOpcode::BitwiseOr32: case IrOpcode::BitwiseXor32: case IrOpcode::BitwiseNot32:
        case IrOpcode::BitReverse32: case IrOpcode::BitCount32: case IrOpcode::BitCount64: case IrOpcode::FindUMsb32: case IrOpcode::FindUMsb64: case IrOpcode::FindILsb32:
        case IrOpcode::BitFieldInsert: case IrOpcode::BitFieldUExtract: case IrOpcode::BitFieldSExtract:
        case IrOpcode::SMin32: case IrOpcode::UMin32: case IrOpcode::SMax32: case IrOpcode::UMax32:
        case IrOpcode::SMinTri32: case IrOpcode::UMinTri32: case IrOpcode::SMaxTri32: case IrOpcode::UMaxTri32:
        case IrOpcode::SMedTri32: case IrOpcode::UMedTri32:
        case IrOpcode::SLessThan32: case IrOpcode::SLessThan64: case IrOpcode::ULessThan32: case IrOpcode::ULessThan64: case IrOpcode::IEqual32: case IrOpcode::IEqual64:
        case IrOpcode::SLessThanEqual32: case IrOpcode::ULessThanEqual32: case IrOpcode::SGreaterThan32: case IrOpcode::UGreaterThan32: case IrOpcode::UGreaterThan64:
        case IrOpcode::INotEqual32: case IrOpcode::INotEqual64: case IrOpcode::SGreaterThanEqual32: case IrOpcode::UGreaterThanEqual32:
        case IrOpcode::LogicalOr: case IrOpcode::LogicalAnd: case IrOpcode::LogicalXor: case IrOpcode::LogicalNot:
        case IrOpcode::ConvertFToI32: case IrOpcode::ConvertIToF32: case IrOpcode::ConvertFToU32: case IrOpcode::ConvertUToF32:
        case IrOpcode::ConvertU16U32: case IrOpcode::ConvertU32U16: case IrOpcode::ConvertU8U32: case IrOpcode::ConvertU32U8:
        case IrOpcode::ConvertF32F16: case IrOpcode::ConvertF16F32: case IrOpcode::ConvertS32F32: case IrOpcode::ConvertU32F32: case IrOpcode::ConvertF32S32: case IrOpcode::ConvertF32U32:
        case IrOpcode::CompositeConstructU64: case IrOpcode::CompositeConstructU32x2: case IrOpcode::CompositeConstructU32x3: case IrOpcode::CompositeConstructF32x2: case IrOpcode::CompositeConstructU32x4:
        case IrOpcode::CompositeExtractU64: case IrOpcode::CompositeExtractU32x2: case IrOpcode::CompositeExtractU32x3: case IrOpcode::CompositeExtractU32x4:
        case IrOpcode::PackHalf2x16: case IrOpcode::PackFloat2x16Rtz:
        case IrOpcode::FPAdd16x2: case IrOpcode::FPMul16x2: case IrOpcode::FPFma16x2: case IrOpcode::SplatLowU16x2:
        case IrOpcode::FPAbs32: case IrOpcode::FPNeg32: case IrOpcode::FPSaturate32:
        case IrOpcode::FPOrdEqual32: case IrOpcode::FPUnordEqual32: case IrOpcode::FPOrdNotEqual32: case IrOpcode::FPUnordNotEqual32:
        case IrOpcode::FPOrdLessThan32: case IrOpcode::FPUnordLessThan32: case IrOpcode::FPOrdGreaterThan32: case IrOpcode::FPUnordGreaterThan32:
        case IrOpcode::FPOrdLessThanEqual32: case IrOpcode::FPUnordLessThanEqual32: case IrOpcode::FPOrdGreaterThanEqual32: case IrOpcode::FPUnordGreaterThanEqual32:
        case IrOpcode::FPIsNan32: case IrOpcode::FPCmpClass32:
        case IrOpcode::FPAdd32: case IrOpcode::FPSub32: case IrOpcode::FPFma32: case IrOpcode::FPMad32: case IrOpcode::FPMul32:
        case IrOpcode::FPMin32: case IrOpcode::FPMax32: case IrOpcode::FPMinTri32: case IrOpcode::FPMaxTri32: case IrOpcode::FPMedTri32:
        case IrOpcode::FPRecip32: case IrOpcode::FPRecipIFlag32: case IrOpcode::FPRecipSqrt32: case IrOpcode::FPSqrt: case IrOpcode::FPSin: case IrOpcode::FPCos:
        case IrOpcode::FPExp2: case IrOpcode::FPLog2: case IrOpcode::FPRoundEven32: case IrOpcode::FPFloor32: case IrOpcode::FPCeil32: case IrOpcode::FPTrunc32: case IrOpcode::FPFract32:
            return true;
        default:
            return false;
    }
}

using MemberList = std::vector<const IrValue*>;
using TieSet = std::array<MemberList, 3u>;

[[nodiscard]] std::size_t stampSlot(const IrValue* value, NanKind kind) {
    return static_cast<std::size_t>(value->Id()) * 3u + static_cast<std::size_t>(kind);
}

struct Candidate {
    IrValue* value = nullptr;
    std::uint8_t flag = 0u;
};

struct NoTieMembers {
    [[nodiscard]] bool operator()(const IrValue*, NanKind) const { return false; }
};

struct SortedTieMembers {
    const TieSet* sets;
    [[nodiscard]] bool operator()(const IrValue* value, NanKind kind) const {
        const MemberList& list = (*sets)[static_cast<std::size_t>(kind)];
        return std::binary_search(list.begin(), list.end(), value, std::less<const IrValue*>{});
    }
};

struct StampTieMembers {
    const std::vector<std::uint32_t>* stamps;
    std::uint32_t generation;
    [[nodiscard]] bool operator()(const IrValue* value, NanKind kind) const { return stamps->at(stampSlot(value, kind)) == generation; }
};

template<typename Member>
[[nodiscard]] bool contains(const Member& member, const IrValue* value, NanKind kind) {
    if (member(value->Resolve(), kind)) return true;
    return kind == NanKind::F32 && member(withoutBitCasts32(value), NanKind::F32);
}

class PayloadAnalysis {
public:
    explicit PayloadAnalysis(std::size_t valueBound)
        : alwaysNan32(valueBound, AlwaysUnknown), alwaysNan16(valueBound, AlwaysUnknown), stamps(valueBound * 3u, 0u), tieIndex(valueBound * 3u, NoTies), conditionIndex(valueBound, NoTies), conditionResultIndex(valueBound, NoTies),
          states(valueBound, Difference::Equal), causes(valueBound, NanCause{}), sourceFlags(valueBound, 0u), seenFlags(valueBound, 0u), probeStates(valueBound, Difference::Equal), probeCauses(valueBound, NanCause{}) {}

    [[nodiscard]] bool AlwaysNan32(const IrValue* value, int depth = 0) {
        value = value->Resolve();
        if (value->HasImmediate()) return isNanImmediate32(value);
        if (depth > AlwaysNanDepth) return false;
        const std::uint8_t known = alwaysNan32.at(value->Id());
        if (known != AlwaysUnknown) return known == AlwaysTrue;
        alwaysNan32.at(value->Id()) = AlwaysFalse;
        bool result = false;
        if (isBitCast32(value) || value->Opcode() == IrOpcode::Identity) {
            result = AlwaysNan32(value->Argument(0), depth + 1);
        } else if (value->Opcode() == IrOpcode::BitwiseOr32 && value->ArgumentCount() == 2u) {
            const IrValue* quieted = maskedOperand(value, IrOpcode::BitwiseOr32, 0x00400000u);
            const IrValue* negated = maskedOperand(value, IrOpcode::BitwiseOr32, 0x80000000u);
            const IrValue* source = quieted != nullptr ? quieted : negated;
            result = source != nullptr && AlwaysNan32(source, depth + 1);
        } else if (value->Opcode() == IrOpcode::NanPropagateF32) {
            result = AlwaysNan32(value->Argument(0), depth + 1);
        } else if (isSelect(*value)) {
            const IrValue* tested = nanTested32(value->Argument(0));
            result = TakenIsNan32(value->Argument(1), tested, NoTieMembers{}, depth + 1) && AlwaysNan32(value->Argument(2), depth + 1);
        }
        alwaysNan32.at(value->Id()) = result ? AlwaysTrue : AlwaysFalse;
        return result;
    }

    template<typename Member>
    [[nodiscard]] bool TakenIsNan32(const IrValue* arm, const IrValue* tested, const Member& member, int depth = 0) {
        if (contains(member, arm, NanKind::F32)) return true;
        if (tested != nullptr) {
            const IrValue* bits = withoutBitCasts32(arm);
            if (bits == tested) return true;
            const IrValue* quieted = maskedOperand(bits, IrOpcode::BitwiseOr32, 0x00400000u);
            if (quieted != nullptr && withoutBitCasts32(quieted) == tested) return true;
        }
        return AlwaysNan32(arm, depth);
    }

    [[nodiscard]] bool AlwaysNan16(const IrValue* value, int depth = 0) {
        value = value->Resolve();
        if (value->HasImmediate()) return isNanImmediate16(value);
        if (depth > AlwaysNanDepth) return false;
        const std::uint8_t known = alwaysNan16.at(value->Id());
        if (known != AlwaysUnknown) return known == AlwaysTrue;
        alwaysNan16.at(value->Id()) = AlwaysFalse;
        bool result = false;
        if (value->Opcode() == IrOpcode::Identity && value->ArgumentCount() == 1u) {
            result = AlwaysNan16(value->Argument(0), depth + 1);
        } else if (value->Opcode() == IrOpcode::BitwiseOr32 && value->ArgumentCount() == 2u) {
            const IrValue* quieted = maskedOperand(value, IrOpcode::BitwiseOr32, 0x0200u);
            const IrValue* negated = maskedOperand(value, IrOpcode::BitwiseOr32, 0x8000u);
            const IrValue* source = quieted != nullptr ? quieted : negated;
            result = source != nullptr && AlwaysNan16(source, depth + 1);
        } else if (const IrValue* flipped = maskedOperand(value, IrOpcode::BitwiseXor32, 0x8000u)) {
            result = AlwaysNan16(flipped, depth + 1);
        } else if (value->Opcode() == IrOpcode::SelectU32 && value->ArgumentCount() == 3u) {
            const IrValue* tested = nanTested16(value->Argument(0));
            result = TakenIsNan16(value->Argument(1), tested, NoTieMembers{}, depth + 1) && AlwaysNan16(value->Argument(2), depth + 1);
        }
        alwaysNan16.at(value->Id()) = result ? AlwaysTrue : AlwaysFalse;
        return result;
    }

    template<typename Member>
    [[nodiscard]] bool TakenIsNan16(const IrValue* arm, const IrValue* tested, const Member& member, int depth = 0) {
        if (contains(member, arm, NanKind::F16Low)) return true;
        if (tested != nullptr) {
            const IrValue* target = withoutLow16Mask(tested);
            const IrValue* bits = withoutLow16Mask(arm);
            if (bits == target) return true;
            const IrValue* quieted = maskedOperand(arm->Resolve(), IrOpcode::BitwiseOr32, 0x0200u);
            if (quieted != nullptr && withoutLow16Mask(quieted) == target) return true;
        }
        return AlwaysNan16(arm, depth);
    }

    [[nodiscard]] const TieSet& TiesOf(NanCause cause) {
        const IrValue* key = cause.kind == NanKind::F32 ? withoutBitCasts32(cause.value) : cause.value->Resolve();
        const std::size_t slotKey = stampSlot(key, cause.kind);
        const std::uint32_t slot = tieIndex.at(slotKey);
        if (slot != NoTies) return tieSets[slot];
        tieSets.push_back(ties({key, cause.kind}));
        tieIndex.at(slotKey) = static_cast<std::uint32_t>(tieSets.size() - 1u);
        return tieSets.back();
    }

    [[nodiscard]] std::vector<IrValue*> Removable(const IrProgram& program, const std::vector<Candidate>& candidates, bool& exhausted, const ShaderPixelInputInfo* pixel = nullptr, bool allowMrtBypass = false, std::vector<std::pair<IrValue*, std::uint8_t>>* guardedMasks = nullptr) {
        std::size_t remaining = 0;
        for (const Candidate& candidate : candidates) {
            if (sourceFlags.at(candidate.value->Id()) == 0u) ++remaining;
            sourceFlags.at(candidate.value->Id()) = candidate.flag;
        }
        const auto isFloatSampleAddress = [&](const IrValue& address, std::size_t operand) {
            if (!address.HasUses()) return false;
            for (const IrUse& addrUse : address.OperandUses()) {
                const IrValue* img = addrUse.user;
                const IrOpcode iop = img->Opcode();
                if (iop != IrOpcode::ImageSampleRaw && iop != IrOpcode::ImageGatherRaw && iop != IrOpcode::ImageQueryLod) return false;
                const auto& mem = program.Resources().memoryInfo.at(img->Flags<MemoryFlags>().index);
                if ((mem.imageSampleFlags & (RdnaImageSampleFlagA16 | RdnaImageSampleFlagG16)) != 0u) return false;
                if ((mem.imageSampleFlags & RdnaImageSampleFlagOffset) != 0u && operand == 0u) return false;
            }
            return true;
        };
        const auto isLaneTransfer = [](const IrValue& user, std::size_t operand) {
            switch (user.Opcode()) {
                case IrOpcode::ReadFirstLane:
                case IrOpcode::ReadLane:
                case IrOpcode::DppMoveU32:
                case IrOpcode::BpermuteU32:
                    return operand == 0u;
                case IrOpcode::DppUpdateU32:
                    return operand == 0u || operand == 1u;
                case IrOpcode::Permlane16U32:
                    return operand == 0u || operand == 4u;
                default:
                    return false;
            }
        };
        const auto classifySetAttribute = [&](const IrValue& user, std::size_t operand, std::uint8_t* mrtBit) -> std::uint8_t {
            if (user.Opcode() != IrOpcode::SetAttribute || operand != 0u) return 0u;
            const auto& exports = program.Metadata().exportInfo;
            const auto exportIndex = user.Flags<ExportFlags>().index;
            if (exportIndex >= exports.size()) return 0u;
            const auto& exp = exports[exportIndex];
            if (exp.kind == ExportTargetKind::Null || exp.en == 0u) return 1u;
            if (pixel != nullptr && exp.kind == ExportTargetKind::Mrt && exp.index < 8u) {
                const auto mode = pixel->targetOutputMode[exp.index];
                if (mode == 0u) return 1u;
                if (allowMrtBypass && !(pixel->psAlphaToCoverage && exp.index == 0u)) {
                    const bool floatMode = (exp.compr && mode == 4u) || (!exp.compr && (mode == 1u || mode == 2u || mode == 3u || mode == 9u));
                    if (floatMode) {
                        const Difference st = stateOf(user.Argument(0));
                        const bool nanOnly = exp.compr ? isNanPayloadF16(st) : st == Difference::NanPayloadF32;
                        if (nanOnly) {
                            if (mrtBit != nullptr) *mrtBit = static_cast<std::uint8_t>(1u << exp.index);
                            return 1u;
                        }
                        if (st == Difference::Arbitrary) return 2u;
                    }
                }
            }
            return 0u;
        };
        std::size_t steps = 0;
        std::vector<std::uint32_t> touched;
        std::vector<std::pair<const IrValue*, std::uint8_t>> observed;
        std::vector<const IrValue*> pending;
        std::unordered_map<const IrValue*, std::uint8_t> bypassedMrtBits;
        while (remaining != 0u) {
            for (const std::uint32_t id : touched) {
                states[id] = Difference::Equal;
                causes[id] = {};
            }
            touched.clear();
            observed.clear();
            bypassedMrtBits.clear();
            for (const Candidate& candidate : candidates) {
                const std::uint8_t flag = sourceFlags.at(candidate.value->Id());
                if (flag == 0u) continue;
                const NanKind kind = flag == 2u ? NanKind::F16Low : NanKind::F32;
                states.at(candidate.value->Id()) = flag == 2u ? Difference::NanPayloadF16Low : Difference::NanPayloadF32;
                causes.at(candidate.value->Id()) = {candidate.value, kind};
                touched.push_back(candidate.value->Id());
                pending.push_back(candidate.value);
            }
            while (!pending.empty()) {
                const IrValue* current = pending.back();
                pending.pop_back();
                for (const IrUse& use : current->OperandUses()) {
                    if (++steps > ExplorationBudget) {
                        exhausted = true;
                        return {};
                    }
                    const IrValue* user = use.user;
                    if (user->Opcode() == IrOpcode::MakeImageAddress) {
                        const auto argSt = stateOf(user->Argument(use.operand));
                        if (isFloatSampleAddress(*user, use.operand)) {
                            if (argSt == Difference::NanPayloadF32) continue;
                            if (argSt != Difference::Equal) observed.emplace_back(user->Argument(use.operand)->Resolve(), static_cast<std::uint8_t>(EveryDifference & ~PayloadF32));
                            continue;
                        }
                        if (argSt != Difference::Equal) observed.emplace_back(user->Argument(use.operand)->Resolve(), EveryDifference);
                        continue;
                    }
                    std::uint8_t mrtBit = 0u;
                    const std::uint8_t saClass = classifySetAttribute(*user, use.operand, &mrtBit);
                    if (saClass == 1u) {
                        if (mrtBit != 0u) bypassedMrtBits[user] |= mrtBit;
                        continue;
                    }
                    if (saClass == 2u) {
                        observed.emplace_back(user->Argument(0)->Resolve(), AnyBits);
                        continue;
                    }
                    const bool laneOp = isLaneTransfer(*user, use.operand);
                    if (!laneOp && (user->Type() == IrType::Void || user->MayHaveSideEffects() || !pureOperation(user->Opcode()))) {
                        if (stateOf(user->Argument(use.operand)) != Difference::Equal) observed.emplace_back(user->Argument(use.operand)->Resolve(), EveryDifference);
                        continue;
                    }
                    const Difference old = states.at(user->Id());
                    if (old == Difference::Arbitrary && causes.at(user->Id()).value == nullptr) {
                        if (user->Opcode() == IrOpcode::CompositeConstructF32x2) pending.push_back(user);
                        continue;
                    }
                    auto [state, cause] = laneOp ? std::pair<Difference, NanCause>{stateOf(user->Argument(use.operand)), {}} : (sourceFlags.at(user->Id()) != 0u ? sourceTransfer(*user) : transfer(*user));
                    const Difference merged = join(old, state);
                    bool changed = merged != old;
                    NanCause nextCause = merged == state ? cause : NanCause{};
                    if (!changed && merged != Difference::Equal) {
                        const NanCause stored = causes.at(user->Id());
                        if (stored.value != nullptr && stored != nextCause) {
                            nextCause = {};
                            changed = true;
                        }
                    }
                    if (!changed) {
                        if (user->Opcode() == IrOpcode::CompositeConstructF32x2) pending.push_back(user);
                        continue;
                    }
                    if (old == Difference::Equal) touched.push_back(user->Id());
                    states.at(user->Id()) = merged;
                    causes.at(user->Id()) = nextCause;
                    pending.push_back(user);
                }
            }
            if (observed.empty()) {
                std::vector<IrValue*> result;
                for (const Candidate& candidate : candidates) {
                    if (sourceFlags.at(candidate.value->Id()) != 0u) result.push_back(candidate.value);
                }
                if (allowMrtBypass && guardedMasks != nullptr) {
                    std::vector<std::uint8_t> downstreamMask(states.size(), 0u);
                    std::vector<const IrValue*> backWork;
                    for (const auto& [sink, bit] : bypassedMrtBits) {
                        if (bit == 0u || sink->ArgumentCount() == 0u) continue;
                        const IrValue* root = sink->Argument(0)->Resolve();
                        if (root->HasImmediate() || root->Type() == IrType::Void || stateOf(root) == Difference::Equal) continue;
                        std::uint8_t& slot = downstreamMask.at(root->Id());
                        if ((slot & bit) != bit) {
                            slot |= bit;
                            backWork.push_back(root);
                        }
                    }
                    while (!backWork.empty()) {
                        const IrValue* cur = backWork.back();
                        backWork.pop_back();
                        const std::uint8_t m = downstreamMask.at(cur->Id());
                        for (std::size_t a = 0u; a < cur->ArgumentCount(); ++a) {
                            if (++steps > ExplorationBudget) {
                                exhausted = true;
                                return {};
                            }
                            const IrValue* arg = cur->Argument(a)->Resolve();
                            if (arg->HasImmediate() || arg->Type() == IrType::Void || stateOf(arg) == Difference::Equal) continue;
                            std::uint8_t& slot = downstreamMask.at(arg->Id());
                            if ((slot & m) != m) {
                                slot |= m;
                                backWork.push_back(arg);
                            }
                        }
                    }
                    for (IrValue* cand : result) {
                        guardedMasks->emplace_back(cand, downstreamMask.at(cand->Id()));
                    }
                }
                return result;
            }
            std::size_t blamed = blameCertain(observed);
            if (blamed == 0u) blamed = blame(observed);
            if (blamed == 0u) return {};
            remaining -= blamed;
        }
        return {};
    }

    [[nodiscard]] std::uint64_t ConditionSteps() const { return conditionSteps; }

private:
    struct ConditionResult {
        std::uint64_t query = 0;
        std::optional<bool> known;
    };

    static constexpr std::uint8_t AlwaysUnknown = 0u;
    static constexpr std::uint8_t AlwaysFalse = 1u;
    static constexpr std::uint8_t AlwaysTrue = 2u;
    static constexpr std::uint32_t NoTies = 0xffffffffu;
    static constexpr std::uint8_t PayloadF32 = 1u;
    static constexpr std::uint8_t PayloadF16Low = 2u;
    static constexpr std::uint8_t PayloadF16High = 4u;
    static constexpr std::uint8_t AnyBits = 8u;
    static constexpr std::uint8_t EveryDifference = PayloadF32 | PayloadF16Low | PayloadF16High | AnyBits;

    template<typename Member>
    [[nodiscard]] std::optional<bool> conditionWhenNan(const IrValue* condition, const Member& tied) {
        ++conditionQuery;
        return conditionWhenNan(condition, tied, 0u);
    }

    template<typename Member>
    [[nodiscard]] std::optional<bool> conditionWhenNan(const IrValue* condition, const Member& tied, std::size_t depth) {
        condition = condition->Resolve();
        if (depth > ConditionDepth) return std::nullopt;
        ++conditionSteps;
        const IrOpcode opcode = condition->Opcode();
        if (opcode == IrOpcode::LogicalNot && condition->ArgumentCount() == 1u) {
            const auto inner = conditionWhenNan(condition->Argument(0), tied, depth + 1);
            return inner.has_value() ? std::optional<bool>(!*inner) : std::nullopt;
        }
        if ((opcode == IrOpcode::LogicalAnd || opcode == IrOpcode::LogicalOr) && condition->ArgumentCount() == 2u) {
            std::uint32_t& first = conditionResultIndex.at(condition->Id());
            if (first == NoTies) {
                first = static_cast<std::uint32_t>(conditionResults.size());
                conditionResults.resize(conditionResults.size() + ConditionDepth + 1u);
            }
            const std::size_t slot = first + depth;
            if (conditionResults[slot].query == conditionQuery) return conditionResults[slot].known;
            const auto left = conditionWhenNan(condition->Argument(0), tied, depth + 1);
            const auto right = conditionWhenNan(condition->Argument(1), tied, depth + 1);
            const bool deciding = opcode == IrOpcode::LogicalOr;
            std::optional<bool> known;
            if (left == deciding || right == deciding) known = deciding;
            else if (left.has_value() && right.has_value()) known = !deciding;
            conditionResults[slot] = {conditionQuery, known};
            return known;
        }
        if (opcode == IrOpcode::FPIsNan32 && condition->ArgumentCount() == 1u) {
            return contains(tied, condition->Argument(0), NanKind::F32) ? std::optional<bool>(true) : std::nullopt;
        }
        if (isOrderedCompare(opcode) || isUnorderedCompare(opcode)) {
            for (std::size_t index = 0; index < condition->ArgumentCount(); ++index) {
                if (contains(tied, condition->Argument(index), NanKind::F32)) return isUnorderedCompare(opcode);
            }
            return std::nullopt;
        }
        if (isUnsignedCompare(opcode) && condition->ArgumentCount() == 2u) {
            for (std::size_t operand = 0; operand < 2u; ++operand) {
                const IrValue* other = otherImmediate(*condition, operand);
                if (other == nullptr) continue;
                const IrValue* side = condition->Argument(operand)->Resolve();
                const IrValue* magnitude32 = maskedOperand(side, IrOpcode::BitwiseAnd32, 0x7fffffffu);
                if (magnitude32 != nullptr && contains(tied, magnitude32, NanKind::F32)) {
                    const auto fixed = compareOverNanMagnitudes(opcode, operand, other->ImmediateU32(), LowestNanMagnitudeF32, HighestNanMagnitudeF32);
                    if (fixed.has_value()) return fixed;
                }
                std::uint32_t shift32 = 0u;
                if (const IrValue* shiftedMag = shiftedNanMagnitude32(side, shift32)) {
                    if (contains(tied, maskedOperand(shiftedMag, IrOpcode::BitwiseAnd32, 0x7fffffffu), NanKind::F32)) {
                        const auto fixed = compareOverNanMagnitudes(opcode, operand, other->ImmediateU32(), LowestNanMagnitudeF32 - shift32, HighestNanMagnitudeF32 - shift32);
                        if (fixed.has_value()) return fixed;
                    }
                }
                const IrValue* exponent32 = maskedOperand(side, IrOpcode::BitwiseAnd32, 0x7f800000u);
                if (exponent32 != nullptr && contains(tied, exponent32, NanKind::F32) && (opcode == IrOpcode::IEqual32 || opcode == IrOpcode::INotEqual32)) {
                    return (other->ImmediateU32() == 0x7f800000u) == (opcode == IrOpcode::IEqual32);
                }
                if (side->Opcode() == IrOpcode::BitFieldUExtract && side->ArgumentCount() == 3u && (opcode == IrOpcode::IEqual32 || opcode == IrOpcode::INotEqual32)) {
                    const IrValue* off = side->Argument(1)->Resolve();
                    const IrValue* width = side->Argument(2)->Resolve();
                    if (isImmediate(off, 23u) && isImmediate(width, 8u) && contains(tied, side->Argument(0), NanKind::F32)) {
                        return (other->ImmediateU32() == 0xffu) == (opcode == IrOpcode::IEqual32);
                    }
                    if (isImmediate(off, 10u) && isImmediate(width, 5u) && contains(tied, side->Argument(0), NanKind::F16Low)) {
                        return (other->ImmediateU32() == 0x1fu) == (opcode == IrOpcode::IEqual32);
                    }
                }
                const IrValue* magnitude16 = maskedOperand(side, IrOpcode::BitwiseAnd32, 0x7fffu);
                if (magnitude16 != nullptr && contains(tied, magnitude16, NanKind::F16Low)) {
                    const auto fixed = compareOverNanMagnitudes(opcode, operand, other->ImmediateU32(), LowestNanMagnitudeF16, HighestNanMagnitudeF16);
                    if (fixed.has_value()) return fixed;
                }
                const IrValue* exponent16 = maskedOperand(side, IrOpcode::BitwiseAnd32, 0x7c00u);
                if (exponent16 != nullptr && contains(tied, exponent16, NanKind::F16Low) && (opcode == IrOpcode::IEqual32 || opcode == IrOpcode::INotEqual32)) {
                    return (other->ImmediateU32() == 0x7c00u) == (opcode == IrOpcode::IEqual32);
                }
            }
        }
        return std::nullopt;
    }

    void nextGeneration() {
        if (++generation == 0u) {
            std::fill(stamps.begin(), stamps.end(), 0u);
            generation = 1u;
        }
    }

    [[nodiscard]] TieSet ties(NanCause start) {
        nextGeneration();
        const StampTieMembers member{&stamps, generation};
        for (MemberList& list : tieMembers) list.clear();
        std::vector<NanCause>& pending = tiePending;
        std::vector<const IrValue*>& selects = tieSelects;
        pending.clear();
        std::size_t total = 0;
        const auto add = [&](const IrValue* value, NanKind kind) {
            value = value->Resolve();
            const std::size_t slot = stampSlot(value, kind);
            if (stamps.at(slot) == generation || total >= TieLimit) return;
            stamps.at(slot) = generation;
            tieMembers[static_cast<std::size_t>(kind)].push_back(value);
            pending.push_back({value, kind});
            ++total;
        };
        add(start.value, start.kind);
        if (start.kind == NanKind::F16Low) {
            std::vector<NanCause> backward{{start.value->Resolve(), NanKind::F16Low}};
            for (std::size_t cursor = 0; cursor < backward.size() && total < TieLimit && backward.size() < 64u; ++cursor) {
                const auto [cur, curKind] = backward[cursor];
                if (curKind != NanKind::F16Low) continue;
                const auto seed = [&](const IrValue* parent, NanKind parentKind) {
                    parent = parent->Resolve();
                    if (stamps.at(stampSlot(parent, parentKind)) == generation) return;
                    add(parent, parentKind);
                    backward.push_back({parent, parentKind});
                };
                switch (cur->Opcode()) {
                    case IrOpcode::Identity:
                    case IrOpcode::ConvertU32U16:
                    case IrOpcode::ConvertU16U32:
                    case IrOpcode::BitCastU16F16:
                    case IrOpcode::BitCastF16U16:
                        if (cur->ArgumentCount() == 1u) seed(cur->Argument(0), NanKind::F16Low);
                        break;
                    case IrOpcode::BitwiseAnd32:
                        if (const IrValue* inner = maskedOperand(cur, IrOpcode::BitwiseAnd32, 0xffffu)) seed(inner, NanKind::F16Low);
                        else if (const IrValue* mag = maskedOperand(cur, IrOpcode::BitwiseAnd32, 0x7fffu)) seed(mag, NanKind::F16Low);
                        break;
                    case IrOpcode::BitwiseXor32:
                        if (const IrValue* inner = maskedOperand(cur, IrOpcode::BitwiseXor32, 0x8000u)) seed(inner, NanKind::F16Low);
                        break;
                    case IrOpcode::ShiftRightLogical32:
                        if (cur->ArgumentCount() == 2u && isImmediate(cur->Argument(1)->Resolve(), 16u)) seed(cur->Argument(0), NanKind::F16High);
                        break;
                    case IrOpcode::BitFieldUExtract:
                        if (cur->ArgumentCount() == 3u && isImmediate(cur->Argument(2)->Resolve(), 16u)) {
                            if (isImmediate(cur->Argument(1)->Resolve(), 0u)) seed(cur->Argument(0), NanKind::F16Low);
                            else if (isImmediate(cur->Argument(1)->Resolve(), 16u)) seed(cur->Argument(0), NanKind::F16High);
                        }
                        break;
                    case IrOpcode::SelectU32:
                        if (cur->ArgumentCount() == 3u) {
                            if (neverNanF16Low(cur->Argument(1))) seed(cur->Argument(2), NanKind::F16Low);
                            else if (neverNanF16Low(cur->Argument(2))) seed(cur->Argument(1), NanKind::F16Low);
                        }
                        break;
                    default:
                        break;
                }
            }
        }
        while (!pending.empty() && total < TieLimit) {
            const auto [current, currentKind] = pending.back();
            pending.pop_back();
            selects.clear();
            for (const IrUse& use : current->OperandUses()) {
                const IrValue* user = use.user;
                if (isSelect(*user)) {
                    if (use.operand != 0u) selects.push_back(user);
                    continue;
                }
                if (currentKind == NanKind::F32 && user->Opcode() == IrOpcode::CompositeConstructF32x2 && use.operand < 2u) {
                    const NanKind laneKind = use.operand == 0u ? NanKind::F16Low : NanKind::F16High;
                    for (const IrUse& pairUse : user->OperandUses()) {
                        if (pairUse.user->Opcode() == IrOpcode::PackHalf2x16 && pairUse.operand == 0u) add(pairUse.user, laneKind);
                    }
                    continue;
                }
                const std::uint8_t mask = propagatesNanMask(*user, use.operand, currentKind);
                if (mask == 0u) continue;
                for (NanKind nextKind : {NanKind::F32, NanKind::F16Low, NanKind::F16High}) {
                    if ((mask & nanBit(nextKind)) != 0u) add(user, nextKind);
                }
            }
            const MemberList& guarded = conditionSelectsOf(current);
            selects.insert(selects.end(), guarded.begin(), guarded.end());
            for (const IrValue* select : selects) {
                const std::uint8_t mask = selectJoinsMask(*select, member);
                if (mask == 0u) continue;
                for (NanKind nextKind : {NanKind::F32, NanKind::F16Low, NanKind::F16High}) {
                    if ((mask & nanBit(nextKind)) != 0u) add(select, nextKind);
                }
            }
        }
        for (MemberList& list : tieMembers) std::sort(list.begin(), list.end(), std::less<const IrValue*>{});
        return tieMembers;
    }

    template<typename Member>
    [[nodiscard]] std::uint8_t selectJoinsMask(const IrValue& select, const Member& tied) {
        std::uint8_t mask = 0u;
        const auto known = conditionWhenNan(select.Argument(0), tied);
        const IrValue* tested32 = nanTested32(select.Argument(0));
        const auto falseNan32 = [&] { return contains(tied, select.Argument(2), NanKind::F32) || AlwaysNan32(select.Argument(2)); };
        const bool join32 = known.has_value()
            ? (*known ? TakenIsNan32(select.Argument(1), tested32, tied) : falseNan32())
            : (TakenIsNan32(select.Argument(1), tested32, tied) && falseNan32());
        if (join32) mask |= nanBit(NanKind::F32);
        if (select.Opcode() == IrOpcode::SelectU32) {
            const IrValue* tested16 = nanTested16(select.Argument(0));
            const auto falseNan16 = [&] { return contains(tied, select.Argument(2), NanKind::F16Low) || AlwaysNan16(select.Argument(2)); };
            const bool join16Low = known.has_value()
                ? (*known ? TakenIsNan16(select.Argument(1), tested16, tied) : falseNan16())
                : (TakenIsNan16(select.Argument(1), tested16, tied) && falseNan16());
            if (join16Low) mask |= nanBit(NanKind::F16Low);
            const auto trueNan16Hi = [&] { return contains(tied, select.Argument(1), NanKind::F16High); };
            const auto falseNan16Hi = [&] { return contains(tied, select.Argument(2), NanKind::F16High); };
            const bool join16High = known.has_value()
                ? (*known ? trueNan16Hi() : falseNan16Hi())
                : (trueNan16Hi() && falseNan16Hi());
            if (join16High) mask |= nanBit(NanKind::F16High);
        }
        return mask;
    }

    [[nodiscard]] const MemberList& conditionSelectsOf(const IrValue* value) {
        const std::uint32_t slot = conditionIndex.at(value->Id());
        if (slot != NoTies) return conditionLists[slot];
        MemberList found;
        conditionSelects(value, found, 0);
        conditionLists.push_back(std::move(found));
        conditionIndex.at(value->Id()) = static_cast<std::uint32_t>(conditionLists.size() - 1u);
        return conditionLists.back();
    }

    void conditionSelects(const IrValue* value, std::vector<const IrValue*>& selects, int depth) const {
        if (depth > 6) return;
        for (const IrUse& use : value->OperandUses()) {
            const IrValue* user = use.user;
            if (isSelect(*user) && use.operand == 0u) selects.push_back(user);
            else if (user->Type() == IrType::Bool || user->Opcode() == IrOpcode::BitwiseAnd32) conditionSelects(user, selects, depth + 1);
        }
    }

    [[nodiscard]] Difference stateOf(const IrValue* value) const {
        return states.at(value->Resolve()->Id());
    }

    [[nodiscard]] NanCause causeOf(const IrValue* value) const {
        value = value->Resolve();
        const Difference state = stateOf(value);
        switch (state) {
            case Difference::Equal:
            case Difference::NanPayloadF16Both:
                return {};
            case Difference::NanPayloadF32: {
                const IrValue* base = withoutBitCasts32(value);
                const NanCause stored = causes.at(base->Id());
                if (stored.value != nullptr && stored.kind == NanKind::F32) return stored;
                return {base, NanKind::F32};
            }
            case Difference::NanPayloadF16Low:
                return {value, NanKind::F16Low};
            case Difference::NanPayloadF16High:
                return {value, NanKind::F16High};
            case Difference::Arbitrary:
                return causes.at(value->Id());
        }
        return {};
    }

    [[nodiscard]] std::pair<Difference, NanCause> sourceTransfer(const IrValue& select) {
        const std::uint8_t flag = sourceFlags.at(select.Id());
        if (flag == 2u) {
            const IrValue* tested = nanTested16(select.Argument(0));
            if (tested == nullptr || stateOf(select.Argument(0)) != Difference::Equal) return {Difference::Arbitrary, {}};
            const Difference testedState = stateOf(tested);
            if (testedState == Difference::Arbitrary || testedState == Difference::NanPayloadF32) return {Difference::Arbitrary, {}};
            const Difference falseState = stateOf(select.Argument(2));
            if (falseState == Difference::Equal || falseState == Difference::NanPayloadF16Low) return {Difference::NanPayloadF16Low, {&select, NanKind::F16Low}};
            if (falseState == Difference::NanPayloadF16High || falseState == Difference::NanPayloadF16Both) return {Difference::NanPayloadF16Both, {}};
            return {Difference::Arbitrary, {}};
        }
        if (select.Opcode() == IrOpcode::NanPropagateF32) {
            for (std::size_t index = 0; index < select.ArgumentCount(); ++index) {
                const Difference s = stateOf(select.Argument(index));
                if (s != Difference::Equal && s != Difference::NanPayloadF32) return {Difference::Arbitrary, {}};
            }
            return {Difference::NanPayloadF32, {&select, NanKind::F32}};
        }
        const IrValue* tested = nanTested32(select.Argument(0));
        if (tested == nullptr || stateOf(select.Argument(0)) != Difference::Equal) return {Difference::Arbitrary, {}};
        const Difference testedState = stateOf(tested);
        if (testedState != Difference::Equal && testedState != Difference::NanPayloadF32) return {Difference::Arbitrary, {}};
        const Difference falseState = stateOf(select.Argument(2));
        if (falseState != Difference::Equal && falseState != Difference::NanPayloadF32) {
            const NanCause cause = causeOf(select.Argument(2));
            if (cause.value == nullptr || !contains(SortedTieMembers{&TiesOf(cause)}, tested, NanKind::F32)) return {Difference::Arbitrary, {}};
        }
        return {Difference::NanPayloadF32, {&select, NanKind::F32}};
    }

    [[nodiscard]] std::pair<Difference, NanCause> transfer(const IrValue& user) {
        Difference worst = Difference::Equal;
        NanCause cause{};
        bool singleCause = true;
        for (std::size_t index = 0; index < user.ArgumentCount(); ++index) {
            const Difference state = stateOf(user.Argument(index));
            if (state == Difference::Equal) continue;
            worst = join(worst, state);
            const NanCause operandCause = causeOf(user.Argument(index));
            if (operandCause.value == nullptr || (cause.value != nullptr && cause != operandCause)) singleCause = false;
            cause = operandCause;
        }
        if (worst == Difference::Equal) return {Difference::Equal, {}};
        const NanCause single = singleCause ? cause : NanCause{};
        const IrOpcode opcode = user.Opcode();
        const auto armHiddenWhenNan = [&](const IrValue* cond, const IrValue* arm, bool armIsTrue) {
            const NanCause armCause = causeOf(arm);
            if (armCause.value != nullptr) {
                const auto known = conditionWhenNan(cond, SortedTieMembers{&TiesOf(armCause)});
                if (known.has_value() && *known != armIsTrue) return true;
            }
            const IrValue* cur = arm->Resolve();
            for (int depth = 0; depth < 4; ++depth) {
                if (isBitCast32(cur) || cur->Opcode() == IrOpcode::Identity) {
                    cur = cur->Argument(0)->Resolve();
                    continue;
                }
                if ((cur->Opcode() == IrOpcode::BitwiseAnd32 || cur->Opcode() == IrOpcode::BitwiseOr32) && cur->ArgumentCount() == 2u) {
                    if (cur->Argument(1)->Resolve()->HasImmediate()) {
                        cur = cur->Argument(0)->Resolve();
                        continue;
                    }
                    if (cur->Argument(0)->Resolve()->HasImmediate()) {
                        cur = cur->Argument(1)->Resolve();
                        continue;
                    }
                }
                break;
            }
            if (cur->Opcode() == IrOpcode::BitwiseXor32 && cur->ArgumentCount() == 2u) {
                const IrValue* lhs = cur->Argument(0)->Resolve();
                const IrValue* rhs = cur->Argument(1)->Resolve();
                if (stateOf(lhs) != Difference::Equal && stateOf(rhs) != Difference::Equal) {
                    const NanCause lhsCause = causeOf(lhs);
                    const NanCause rhsCause = causeOf(rhs);
                    if (lhsCause.value != nullptr && rhsCause.value != nullptr) {
                        const auto lhsKnown = conditionWhenNan(cond, SortedTieMembers{&TiesOf(lhsCause)});
                        const auto rhsKnown = conditionWhenNan(cond, SortedTieMembers{&TiesOf(rhsCause)});
                        if (lhsKnown.has_value() && *lhsKnown != armIsTrue && rhsKnown.has_value() && *rhsKnown != armIsTrue) return true;
                    }
                }
            }
            return false;
        };
        if (isSelect(user)) {
            if (stateOf(user.Argument(0)) != Difference::Equal) return {Difference::Arbitrary, single};
            Difference result = Difference::Equal;
            NanCause resultCause{};
            bool resultSingle = true;
            for (std::size_t arm = 1u; arm <= 2u; ++arm) {
                const Difference armState = stateOf(user.Argument(arm));
                if (armState == Difference::Equal) continue;
                if (armHiddenWhenNan(user.Argument(0), user.Argument(arm), arm == 1u)) continue;
                const NanCause armCause = causeOf(user.Argument(arm));
                result = join(result, armState);
                if (armCause.value == nullptr || (resultCause.value != nullptr && resultCause != armCause)) resultSingle = false;
                resultCause = armCause;
            }
            return {result, result == Difference::Equal || result == Difference::NanPayloadF32 || result == Difference::NanPayloadF16Both || !resultSingle ? NanCause{} : resultCause};
        }
        if (opcode == IrOpcode::Phi) return {worst, {}};
        if (opcode == IrOpcode::Identity) return {worst, worst == Difference::NanPayloadF16Both ? NanCause{} : single};
        if (isLogical(opcode)) {
            if (single.value != nullptr && conditionWhenNan(&user, SortedTieMembers{&TiesOf(single)}).has_value()) return {Difference::Equal, {}};
            return {Difference::Arbitrary, single};
        }
        if (opcode == IrOpcode::FPIsNan32 || opcode == IrOpcode::FPSaturate32 || isOrderedCompare(opcode) || isUnorderedCompare(opcode)) {
            if (worst == Difference::NanPayloadF32) return {Difference::Equal, {}};
            return {Difference::Arbitrary, single};
        }
        if (isUnsignedCompare(opcode) && user.ArgumentCount() == 2u) {
            for (std::size_t operand = 0; operand < 2u; ++operand) {
                const IrValue* other = otherImmediate(user, operand);
                if (other == nullptr) continue;
                std::uint32_t shift32 = 0u;
                if (const IrValue* magNode = shiftedNanMagnitude32(user.Argument(operand)->Resolve(), shift32)) {
                    if (stateOf(magNode) == Difference::NanPayloadF32 &&
                        compareOverNanMagnitudes(opcode, operand, other->ImmediateU32(), LowestNanMagnitudeF32 - shift32, HighestNanMagnitudeF32 - shift32).has_value()) {
                        return {Difference::Equal, {}};
                    }
                }
            }
        }
        if (worst == Difference::Arbitrary) return {Difference::Arbitrary, single};
        if (isUnsignedCompare(opcode) && user.ArgumentCount() == 2u) {
            for (std::size_t operand = 0; operand < 2u; ++operand) {
                const IrValue* other = otherImmediate(user, operand);
                const IrValue* side = user.Argument(operand)->Resolve();
                if (other == nullptr) continue;
                const Difference sideState = stateOf(side);
                if (sideState == Difference::NanPayloadF32 && (opcode == IrOpcode::IEqual32 || opcode == IrOpcode::INotEqual32) && !isNanImmediate32(other)) return {Difference::Equal, {}};
                if (sideState == Difference::NanPayloadF32 && maskedOperand(side, IrOpcode::BitwiseAnd32, 0x7fffffffu) != nullptr) {
                    if (compareOverNanMagnitudes(opcode, operand, other->ImmediateU32(), LowestNanMagnitudeF32, HighestNanMagnitudeF32).has_value()) return {Difference::Equal, {}};
                }
                if (sideState == Difference::NanPayloadF16Low && maskedOperand(side, IrOpcode::BitwiseAnd32, 0x7fffu) != nullptr) {
                    if (compareOverNanMagnitudes(opcode, operand, other->ImmediateU32(), LowestNanMagnitudeF16, HighestNanMagnitudeF16).has_value()) return {Difference::Equal, {}};
                }
            }
            return {Difference::Arbitrary, single};
        }
        if (opcode == IrOpcode::ConvertU16U32 && user.ArgumentCount() == 1u) {
            const Difference arg = stateOf(user.Argument(0));
            if (arg == Difference::NanPayloadF16High) return {Difference::Equal, {}};
            if (hasLowF16(arg)) return {Difference::NanPayloadF16Low, single};
            return {Difference::Arbitrary, single};
        }
        if ((opcode == IrOpcode::ConvertU32U16 || opcode == IrOpcode::BitCastF16U16 || opcode == IrOpcode::BitCastU16F16) && user.ArgumentCount() == 1u) {
            const Difference arg = stateOf(user.Argument(0));
            if (arg == Difference::NanPayloadF16Low) return {Difference::NanPayloadF16Low, single};
            return {Difference::Arbitrary, single};
        }
        const NanCause f32Cause = (preservesF32CauseThroughTies(user) && single.kind == NanKind::F32) ? single : NanCause{};
        if (opcode == IrOpcode::ConvertF32F16 && user.ArgumentCount() == 1u) {
            return stateOf(user.Argument(0)) == Difference::NanPayloadF16Low ? std::pair<Difference, NanCause>{Difference::NanPayloadF32, {}} : std::pair<Difference, NanCause>{Difference::Arbitrary, single};
        }
        if (opcode == IrOpcode::ConvertF16F32 && user.ArgumentCount() == 1u) {
            return stateOf(user.Argument(0)) == Difference::NanPayloadF32 ? std::pair<Difference, NanCause>{Difference::NanPayloadF16Low, single} : std::pair<Difference, NanCause>{Difference::Arbitrary, single};
        }
        if (opcode == IrOpcode::CompositeConstructU32x4) {
            if (worst == Difference::NanPayloadF32 || isNanPayloadF16(worst)) return {worst, {}};
            return {Difference::Arbitrary, single};
        }
        if (opcode == IrOpcode::PackHalf2x16 && user.ArgumentCount() == 1u) {
            const IrValue* arg = user.Argument(0)->Resolve();
            if (arg->Opcode() == IrOpcode::CompositeConstructF32x2 && arg->ArgumentCount() == 2u) {
                const Difference lo = stateOf(arg->Argument(0));
                const Difference hi = stateOf(arg->Argument(1));
                const bool loValid = lo == Difference::Equal || lo == Difference::NanPayloadF32;
                const bool hiValid = hi == Difference::Equal || hi == Difference::NanPayloadF32;
                if (loValid && hiValid) {
                    const Difference packed = joinHalf(lo == Difference::NanPayloadF32, hi == Difference::NanPayloadF32);
                    return {packed, packed == Difference::NanPayloadF16Both ? NanCause{} : single};
                }
                return {Difference::Arbitrary, single};
            }
            if (stateOf(arg) == Difference::NanPayloadF32) return {Difference::NanPayloadF16Both, {}};
            return {Difference::Arbitrary, single};
        }
        if (worst == Difference::NanPayloadF32 && opcode == IrOpcode::PackFloat2x16Rtz && user.ArgumentCount() == 2u) {
            const Difference packed = joinHalf(stateOf(user.Argument(0)) != Difference::Equal, stateOf(user.Argument(1)) != Difference::Equal);
            return {packed, packed == Difference::NanPayloadF16Both ? NanCause{} : single};
        }
        if (worst == Difference::NanPayloadF32 && isMinMax32(opcode) && hasNumberImmediate32(user)) return {Difference::Equal, {}};
        if (opcode == IrOpcode::FPAdd16x2 || opcode == IrOpcode::FPMul16x2 || opcode == IrOpcode::FPFma16x2) {
            if (isNanPayloadF16(worst)) return {worst, worst == Difference::NanPayloadF16Both ? NanCause{} : single};
            return {Difference::Arbitrary, single};
        }
        if (opcode == IrOpcode::SplatLowU16x2 && user.ArgumentCount() == 1u) {
            const Difference arg = stateOf(user.Argument(0));
            if (arg == Difference::NanPayloadF16High) return {Difference::Equal, {}};
            if (hasLowF16(arg)) return {Difference::NanPayloadF16Both, {}};
            return {Difference::Arbitrary, single};
        }
        if ((opcode == IrOpcode::ShiftRightLogical32 || opcode == IrOpcode::ShiftLeftLogical32) && user.ArgumentCount() == 2u) {
            if (stateOf(user.Argument(1)) == Difference::Equal && isImmediate(user.Argument(1)->Resolve(), 16u)) {
                const Difference arg = stateOf(user.Argument(0));
                if (isNanPayloadF16(arg)) {
                    if (opcode == IrOpcode::ShiftRightLogical32) {
                        return hasHighF16(arg) ? std::pair<Difference, NanCause>{Difference::NanPayloadF16Low, single} : std::pair<Difference, NanCause>{Difference::Equal, {}};
                    }
                    return hasLowF16(arg) ? std::pair<Difference, NanCause>{Difference::NanPayloadF16High, single} : std::pair<Difference, NanCause>{Difference::Equal, {}};
                }
            }
            return {Difference::Arbitrary, single};
        }
        if (opcode == IrOpcode::BitFieldUExtract && user.ArgumentCount() == 3u) {
            const IrValue* off = user.Argument(1)->Resolve();
            const IrValue* width = user.Argument(2)->Resolve();
            if (stateOf(off) == Difference::Equal && stateOf(width) == Difference::Equal) {
                const Difference arg = stateOf(user.Argument(0));
                if (isImmediate(off, 23u) && isImmediate(width, 8u) && arg == Difference::NanPayloadF32) {
                    return {Difference::Equal, {}};
                }
                if (isImmediate(off, 10u) && isImmediate(width, 5u) && hasLowF16(arg)) {
                    return {Difference::Equal, {}};
                }
                if (isImmediate(width, 16u) && isNanPayloadF16(arg)) {
                    if (isImmediate(off, 0u)) {
                        return hasLowF16(arg) ? std::pair<Difference, NanCause>{Difference::NanPayloadF16Low, single} : std::pair<Difference, NanCause>{Difference::Equal, {}};
                    }
                    if (isImmediate(off, 16u)) {
                        return hasHighF16(arg) ? std::pair<Difference, NanCause>{Difference::NanPayloadF16Low, single} : std::pair<Difference, NanCause>{Difference::Equal, {}};
                    }
                }
            }
            return {Difference::Arbitrary, single};
        }
        if (opcode == IrOpcode::BitFieldInsert && user.ArgumentCount() == 4u) {
            const IrValue* off = user.Argument(2)->Resolve();
            const IrValue* width = user.Argument(3)->Resolve();
            const Difference base = stateOf(user.Argument(0));
            const Difference ins = stateOf(user.Argument(1));
            const bool baseValid = base == Difference::Equal || isNanPayloadF16(base);
            const bool insValid = ins == Difference::Equal || isNanPayloadF16(ins);
            if (baseValid && insValid && stateOf(off) == Difference::Equal && stateOf(width) == Difference::Equal && isImmediate(width, 16u)) {
                if (isImmediate(off, 0u)) {
                    const Difference res = joinHalf(hasLowF16(ins), hasHighF16(base));
                    return {res, res == Difference::NanPayloadF16Both ? NanCause{} : single};
                }
                if (isImmediate(off, 16u)) {
                    const Difference res = joinHalf(hasLowF16(base), hasLowF16(ins));
                    return {res, res == Difference::NanPayloadF16Both ? NanCause{} : single};
                }
            }
            return {Difference::Arbitrary, single};
        }
        if (worst == Difference::NanPayloadF32 && (opcode == IrOpcode::UMax32 || opcode == IrOpcode::UMin32) && user.ArgumentCount() == 2u) {
            const auto imm = anyImmediate(user);
            if (imm.has_value() && *imm <= 0x7f800000u) {
                return opcode == IrOpcode::UMax32 ? std::pair<Difference, NanCause>{Difference::NanPayloadF32, f32Cause} : std::pair<Difference, NanCause>{Difference::Equal, {}};
            }
            return {Difference::Arbitrary, single};
        }
        if (opcode == IrOpcode::BitwiseAnd32) {
            const auto mask = anyImmediate(user);
            if (!mask.has_value()) return {Difference::Arbitrary, single};
            if (worst == Difference::NanPayloadF32) {
                if (*mask == 0x7f800000u) return {Difference::Equal, {}};
                if (*mask == 0x7fffffffu) return {Difference::NanPayloadF32, f32Cause};
                return {Difference::Arbitrary, single};
            }
            if (isNanPayloadF16(worst)) {
                if (*mask == 0x7c00u || *mask == 0x7c000000u || *mask == 0x7c007c00u) return {Difference::Equal, {}};
                if (*mask == 0xffffu || *mask == 0x7fffu) {
                    return hasLowF16(worst) ? std::pair<Difference, NanCause>{Difference::NanPayloadF16Low, single} : std::pair<Difference, NanCause>{Difference::Equal, {}};
                }
                if (*mask == 0xffff0000u || *mask == 0x7fff0000u) {
                    return hasHighF16(worst) ? std::pair<Difference, NanCause>{Difference::NanPayloadF16High, single} : std::pair<Difference, NanCause>{Difference::Equal, {}};
                }
                if (*mask == 0x7fff7fffu) return {worst, worst == Difference::NanPayloadF16Both ? NanCause{} : single};
            }
            return {Difference::Arbitrary, single};
        }
        if (opcode == IrOpcode::BitwiseOr32) {
            if (worst == Difference::NanPayloadF32) {
                const auto mask = anyImmediate(user);
                if (mask == 0x80000000u || mask == 0x00400000u) return {Difference::NanPayloadF32, f32Cause};
                return {Difference::Arbitrary, single};
            }
            if (isNanPayloadF16(worst)) return {worst, worst == Difference::NanPayloadF16Both ? NanCause{} : single};
            return {Difference::Arbitrary, single};
        }
        if (opcode == IrOpcode::BitwiseXor32) {
            const auto mask = anyImmediate(user);
            if (worst == Difference::NanPayloadF32) {
                if (mask == 0x80000000u) return {Difference::NanPayloadF32, f32Cause};
                return {Difference::Arbitrary, single};
            }
            if (isNanPayloadF16(worst) && mask.has_value()) {
                if (*mask == 0x8000u || *mask == 0x80000000u || *mask == 0x80008000u) return {worst, worst == Difference::NanPayloadF16Both ? NanCause{} : single};
            }
            return {Difference::Arbitrary, single};
        }
        if (worst == Difference::NanPayloadF32 && (opcode == IrOpcode::CompositeExtractU32x2 || opcode == IrOpcode::CompositeExtractU32x3 || opcode == IrOpcode::CompositeExtractU32x4)) {
            return {Difference::NanPayloadF32, {}};
        }
        if (worst == Difference::NanPayloadF32 && keepsNanPayloadDifferenceF32(opcode)) return {Difference::NanPayloadF32, f32Cause};
        return {Difference::Arbitrary, single};
    }

    [[nodiscard]] static std::uint8_t payloadBits(Difference difference) {
        switch (difference) {
            case Difference::Equal: return 0u;
            case Difference::NanPayloadF32: return PayloadF32;
            case Difference::NanPayloadF16Low: return PayloadF16Low;
            case Difference::NanPayloadF16High: return PayloadF16High;
            case Difference::NanPayloadF16Both: return PayloadF16Low | PayloadF16High;
            case Difference::Arbitrary: return AnyBits;
        }
        return 0u;
    }

    [[nodiscard]] std::size_t blameCertain(const std::vector<std::pair<const IrValue*, std::uint8_t>>& observed) {
        constexpr std::array Probes{Difference::NanPayloadF32, Difference::NanPayloadF16Low, Difference::NanPayloadF16High, Difference::Arbitrary};
        std::vector<const IrValue*> pending;
        std::vector<std::uint32_t> seen;
        std::size_t blamed = 0;
        const auto mark = [&](const IrValue* value, std::uint8_t bits) {
            std::uint8_t& known = seenFlags.at(value->Id());
            if ((known | bits) == known) return;
            if (known == 0u) seen.push_back(value->Id());
            known = static_cast<std::uint8_t>(known | bits);
            std::uint8_t& flag = sourceFlags.at(value->Id());
            if ((flag == 1u && (known & PayloadF32) != 0u) || (flag == 2u && (known & PayloadF16Low) != 0u)) {
                flag = 0u;
                ++blamed;
            }
            pending.push_back(value);
        };
        for (const auto& [root, badBits] : observed) mark(root, badBits);
        states.swap(probeStates);
        causes.swap(probeCauses);
        const auto probe = [&](const IrValue& user, const IrValue* operand) {
            operand = operand->Resolve();
            const bool mayBeHidden = isSelect(user) ? user.Argument(0)->Resolve() != operand : isLogical(user.Opcode());
            const std::uint8_t possible = probeStates.at(operand->Id()) == Difference::Arbitrary ? EveryDifference : payloadBits(probeStates.at(operand->Id()));
            for (const Difference difference : Probes) {
                const std::uint8_t bits = payloadBits(difference);
                if ((possible & bits) == 0u || (seenFlags.at(operand->Id()) & bits) != 0u || (bits == AnyBits && mayBeHidden)) continue;
                states.at(operand->Id()) = difference;
                if ((payloadBits(transfer(user).first) & seenFlags.at(user.Id())) != 0u) mark(operand, bits);
            }
            states.at(operand->Id()) = Difference::Equal;
        };
        while (!pending.empty()) {
            const IrValue* user = pending.back();
            pending.pop_back();
            if (sourceFlags.at(user->Id()) != 0u) continue;
            for (std::size_t index = 0; index < user->ArgumentCount(); ++index) probe(*user, user->Argument(index));
        }
        states.swap(probeStates);
        causes.swap(probeCauses);
        for (const std::uint32_t id : seen) seenFlags[id] = 0u;
        return blamed;
    }

    [[nodiscard]] std::size_t blame(const std::vector<std::pair<const IrValue*, std::uint8_t>>& observed) {
        const auto run = [&](bool useArbOnly) -> std::size_t {
            std::size_t blamed = 0;
            constexpr std::uint8_t LowMask = 1u;
            constexpr std::uint8_t HighMask = 2u;
            constexpr std::uint8_t FullMask = 3u;
            constexpr std::uint8_t ArbOnlyFlag = 4u;
            struct BlameItem {
                const IrValue* value;
                std::uint8_t mask;
                bool arbOnly;
            };
            std::vector<BlameItem> pending;
            std::vector<const IrValue*> delayed;
            std::vector<std::uint32_t> seen;
            pending.reserve(observed.size());
            const auto enqueue = [&](const IrValue* argument, std::uint8_t mask, bool arbOnly = false) {
                argument = argument->Resolve();
                const Difference state = stateOf(argument);
                if (state == Difference::Equal || mask == 0u) return;
                if (arbOnly) {
                    const std::uint8_t prev = seenFlags.at(argument->Id());
                    if ((prev & ArbOnlyFlag) != 0u) return;
                    if (prev == 0u) seen.push_back(argument->Id());
                    seenFlags.at(argument->Id()) = static_cast<std::uint8_t>(prev | ArbOnlyFlag);
                    pending.push_back({argument, mask, true});
                    return;
                }
                if (state == Difference::NanPayloadF16Low && (mask & LowMask) == 0u) return;
                if (state == Difference::NanPayloadF16High && (mask & HighMask) == 0u) return;
                const std::uint8_t prev = seenFlags.at(argument->Id());
                if ((prev & mask) == mask) return;
                if (prev == 0u) seen.push_back(argument->Id());
                seenFlags.at(argument->Id()) = static_cast<std::uint8_t>(prev | mask);
                pending.push_back({argument, mask, false});
            };
            for (const auto& [root, badBits] : observed) enqueue(root, FullMask, useArbOnly && badBits == AnyBits);
            while (!pending.empty()) {
                const auto [value, mask, arbOnly] = pending.back();
                pending.pop_back();
                if (arbOnly && stateOf(value) == Difference::Arbitrary) {
                    bool anyArbArg = false;
                    for (std::size_t index = 0; index < value->ArgumentCount(); ++index) {
                        if (stateOf(value->Argument(index)) == Difference::Arbitrary) {
                            enqueue(value->Argument(index), FullMask, true);
                            anyArbArg = true;
                        }
                    }
                    if (anyArbArg) continue;
                }
                const std::uint8_t candidateFlag = sourceFlags.at(value->Id());
                if (candidateFlag != 0u) {
                    bool upstreamArbitrary = false;
                    for (std::size_t index = 0; index < value->ArgumentCount(); ++index) {
                        if (stateOf(value->Argument(index)) == Difference::Arbitrary) {
                            upstreamArbitrary = true;
                            break;
                        }
                    }
                    const bool relevant = candidateFlag == 1u || (mask & LowMask) != 0u;
                    if (relevant && !upstreamArbitrary) {
                        sourceFlags.at(value->Id()) = 0u;
                        ++blamed;
                    } else if (relevant) {
                        delayed.push_back(value);
                    }
                }
                const IrOpcode opcode = value->Opcode();
                if (opcode == IrOpcode::ShiftRightLogical32 && value->ArgumentCount() == 2u && isImmediate(value->Argument(1)->Resolve(), 16u)) {
                    if ((mask & LowMask) != 0u) enqueue(value->Argument(0), HighMask);
                    continue;
                }
                if (opcode == IrOpcode::ShiftLeftLogical32 && value->ArgumentCount() == 2u && isImmediate(value->Argument(1)->Resolve(), 16u)) {
                    if ((mask & HighMask) != 0u) enqueue(value->Argument(0), LowMask);
                    continue;
                }
                if (opcode == IrOpcode::BitFieldUExtract && value->ArgumentCount() == 3u && isImmediate(value->Argument(2)->Resolve(), 16u)) {
                    if (isImmediate(value->Argument(1)->Resolve(), 0u)) {
                        if ((mask & LowMask) != 0u) enqueue(value->Argument(0), LowMask);
                        continue;
                    }
                    if (isImmediate(value->Argument(1)->Resolve(), 16u)) {
                        if ((mask & LowMask) != 0u) enqueue(value->Argument(0), HighMask);
                        continue;
                    }
                }
                if (opcode == IrOpcode::BitFieldInsert && value->ArgumentCount() == 4u && isImmediate(value->Argument(3)->Resolve(), 16u)) {
                    if (isImmediate(value->Argument(2)->Resolve(), 0u)) {
                        enqueue(value->Argument(0), static_cast<std::uint8_t>(mask & HighMask));
                        enqueue(value->Argument(1), (mask & LowMask) != 0u ? LowMask : 0u);
                        enqueue(value->Argument(2), FullMask);
                        enqueue(value->Argument(3), FullMask);
                        continue;
                    }
                    if (isImmediate(value->Argument(2)->Resolve(), 16u)) {
                        enqueue(value->Argument(0), static_cast<std::uint8_t>(mask & LowMask));
                        enqueue(value->Argument(1), (mask & HighMask) != 0u ? LowMask : 0u);
                        enqueue(value->Argument(2), FullMask);
                        enqueue(value->Argument(3), FullMask);
                        continue;
                    }
                }
                if ((opcode == IrOpcode::ConvertU16U32 || opcode == IrOpcode::SplatLowU16x2) && value->ArgumentCount() == 1u) {
                    enqueue(value->Argument(0), LowMask);
                    continue;
                }
                if (opcode == IrOpcode::PackHalf2x16 && value->ArgumentCount() == 1u) {
                    const IrValue* pair = value->Argument(0)->Resolve();
                    if (pair->Opcode() == IrOpcode::CompositeConstructF32x2 && pair->ArgumentCount() == 2u) {
                        if ((mask & LowMask) != 0u) enqueue(pair->Argument(0), FullMask);
                        if ((mask & HighMask) != 0u) enqueue(pair->Argument(1), FullMask);
                        continue;
                    }
                }
                if (opcode == IrOpcode::PackFloat2x16Rtz && value->ArgumentCount() == 2u) {
                    if ((mask & LowMask) != 0u) enqueue(value->Argument(0), FullMask);
                    if ((mask & HighMask) != 0u) enqueue(value->Argument(1), FullMask);
                    continue;
                }
                if (opcode == IrOpcode::BitwiseAnd32 && value->ArgumentCount() == 2u) {
                    if (const auto imm = anyImmediate(*value)) {
                        std::uint8_t nextMask = mask;
                        if ((*imm & 0xffff0000u) == 0u) nextMask = static_cast<std::uint8_t>(nextMask & LowMask);
                        if ((*imm & 0x0000ffffu) == 0u) nextMask = static_cast<std::uint8_t>(nextMask & HighMask);
                        for (std::size_t index = 0; index < 2u; ++index) enqueue(value->Argument(index), nextMask);
                        continue;
                    }
                }
                if ((opcode == IrOpcode::BitwiseOr32 || opcode == IrOpcode::BitwiseXor32 || opcode == IrOpcode::Identity || opcode == IrOpcode::Phi ||
                     opcode == IrOpcode::FPAdd16x2 || opcode == IrOpcode::FPMul16x2 || opcode == IrOpcode::FPFma16x2) && value->ArgumentCount() >= 1u) {
                    for (std::size_t index = 0; index < value->ArgumentCount(); ++index) enqueue(value->Argument(index), mask);
                    continue;
                }
                if (isSelect(*value)) {
                    enqueue(value->Argument(0), FullMask);
                    enqueue(value->Argument(1), mask);
                    enqueue(value->Argument(2), mask);
                    continue;
                }
                for (std::size_t index = 0; index < value->ArgumentCount(); ++index) enqueue(value->Argument(index), FullMask);
            }
            if (blamed == 0u) {
                for (const IrValue* value : delayed) {
                    if (sourceFlags.at(value->Id()) != 0u) {
                        sourceFlags.at(value->Id()) = 0u;
                        ++blamed;
                    }
                }
            }
            for (const std::uint32_t id : seen) seenFlags[id] = 0u;
            return blamed;
        };
        const std::size_t blamed = run(true);
        return blamed != 0u ? blamed : run(false);
    }

    std::vector<std::uint8_t> alwaysNan32;
    std::vector<std::uint8_t> alwaysNan16;
    std::vector<std::uint32_t> stamps;
    std::uint32_t generation = 0;
    std::vector<std::uint32_t> tieIndex;
    std::deque<TieSet> tieSets;
    TieSet tieMembers;
    std::vector<NanCause> tiePending;
    std::vector<const IrValue*> tieSelects;
    std::vector<std::uint32_t> conditionIndex;
    std::vector<std::uint32_t> conditionResultIndex;
    std::vector<ConditionResult> conditionResults;
    std::uint64_t conditionQuery = 0;
    std::uint64_t conditionSteps = 0;
    std::deque<MemberList> conditionLists;
    std::vector<Difference> states;
    std::vector<NanCause> causes;
    std::vector<std::uint8_t> sourceFlags;
    std::vector<std::uint8_t> seenFlags;
    std::vector<Difference> probeStates;
    std::vector<NanCause> probeCauses;
};

std::size_t valueBound(IrProgram& program) {
    std::size_t bound = 0;
    const auto include = [&](const IrValue* value) {
        bound = std::max<std::size_t>(bound, std::size_t{value->Id()} + 1u);
        bound = std::max<std::size_t>(bound, std::size_t{value->Resolve()->Id()} + 1u);
    };
    for (auto* block : program.BlockOrder()) {
        for (auto* inst : block->Instructions()) {
            include(inst);
            for (std::size_t index = 0; index < inst->ArgumentCount(); ++index) include(inst->Argument(index));
        }
    }
    return bound;
}

}

NanPayloadEliminationStats NanPayloadEliminator::Eliminate(IrProgram& program, const ShaderPixelInputInfo* pixel) const {
    NanPayloadEliminationStats stats;
    std::vector<IrValue*> removable;
    try {
        PayloadAnalysis analysis(valueBound(program));
        std::vector<Candidate> candidates;
        for (auto* block : program.BlockOrder()) {
            for (auto* inst : block->Instructions()) {
                if (!inst->HasUses()) continue;
                if (inst->Opcode() == IrOpcode::NanPropagateF32) {
                    const IrValue* flags = inst->Argument(1)->Resolve();
                    if (!flags->HasImmediate() || (flags->ImmediateU32() & 0xff00u) != 0u) continue;
                    ++stats.candidates;
                    candidates.push_back({inst, 1u});
                    continue;
                }
                if (!isSelect(*inst)) continue;
                if (const IrValue* tested32 = nanTested32(inst->Argument(0)); tested32 != nullptr) {
                    ++stats.candidates;
                    const SortedTieMembers tied{&analysis.TiesOf({tested32, NanKind::F32})};
                    const IrValue* falseArm = inst->Argument(2);
                    const bool falseNan = contains(tied, falseArm, NanKind::F32) || analysis.AlwaysNan32(falseArm);
                    if (falseNan && analysis.TakenIsNan32(inst->Argument(1), tested32, tied)) candidates.push_back({inst, 1u});
                    continue;
                }
                if (inst->Opcode() == IrOpcode::SelectU32) {
                    if (const IrValue* tested16 = nanTested16(inst->Argument(0)); tested16 != nullptr) {
                        ++stats.candidates;
                        if (!sameUpper16(inst->Argument(1), inst->Argument(2))) continue;
                        const SortedTieMembers tied{&analysis.TiesOf({tested16, NanKind::F16Low})};
                        const IrValue* falseArm = inst->Argument(2);
                        const bool falseNan = contains(tied, falseArm, NanKind::F16Low) || analysis.AlwaysNan16(falseArm);
                        if (falseNan && analysis.TakenIsNan16(inst->Argument(1), tested16, tied)) candidates.push_back({inst, 2u});
                    }
                }
            }
        }
        bool exhausted = false;
        removable = analysis.Removable(program, candidates, exhausted, pixel, false);
        stats.conditionSteps = analysis.ConditionSteps();
        if (exhausted) ++stats.budgetExhausted;
    } catch (const std::out_of_range&) {
        ++stats.budgetExhausted;
        return stats;
    }
    for (IrValue* select : removable) {
        select->ReplaceAllUsesWith(select->Argument(select->Opcode() == IrOpcode::NanPropagateF32 ? 0u : 2u)->Resolve());
        ++stats.removedSelects;
    }
    if (pixel != nullptr && stats.budgetExhausted == 0u) {
        try {
            std::vector<Candidate> remaining;
            for (auto* block : program.BlockOrder()) {
                for (auto* inst : block->Instructions()) {
                    if (!inst->HasUses() || inst->Opcode() != IrOpcode::NanPropagateF32) continue;
                    const IrValue* flags = inst->Argument(1)->Resolve();
                    if (!flags->HasImmediate() || (flags->ImmediateU32() & 0xff00u) != 0u) continue;
                    remaining.push_back({inst, 1u});
                }
            }
            if (!remaining.empty()) {
                PayloadAnalysis pass2(valueBound(program));
                std::vector<std::pair<IrValue*, std::uint8_t>> guarded;
                bool exhausted = false;
                static_cast<void>(pass2.Removable(program, remaining, exhausted, pixel, true, &guarded));
                stats.conditionSteps += pass2.ConditionSteps();
                if (exhausted) ++stats.budgetExhausted;
                IrBuilder builder(program);
                for (const auto& [inst, mrtMask] : guarded) {
                    if (mrtMask == 0u) {
                        inst->ReplaceAllUsesWith(inst->Argument(0u)->Resolve());
                        ++stats.removedSelects;
                        continue;
                    }
                    const std::uint32_t oldFlags = inst->Argument(1u)->Resolve()->ImmediateU32();
                    const std::uint32_t tagged = oldFlags | (static_cast<std::uint32_t>(mrtMask) << 8u);
                    inst->ReplaceArgument(1u, &builder.Constant(tagged));
                    ++stats.guardedPropagations;
                }
            }
        } catch (const std::out_of_range&) {
            ++stats.budgetExhausted;
        }
    }
    return stats;
}

}
