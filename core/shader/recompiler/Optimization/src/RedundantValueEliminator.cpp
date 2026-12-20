#include "Optimization/RedundantValueEliminator.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ShaderRecompiler {

namespace {

bool Recomputable(IrOpcode opcode) {
    switch (opcode) {
        case IrOpcode::BitCastU16F16:
        case IrOpcode::BitCastF16U16:
        case IrOpcode::BitCastU32F32:
        case IrOpcode::BitCastF32U32:
        case IrOpcode::ConvertU16U32:
        case IrOpcode::ConvertU32U16:
        case IrOpcode::ConvertU8U32:
        case IrOpcode::ConvertU32U8:
        case IrOpcode::ConvertF32F16:
        case IrOpcode::ConvertF16F32:
        case IrOpcode::ConvertS32F32:
        case IrOpcode::ConvertU32F32:
        case IrOpcode::ConvertF32S32:
        case IrOpcode::ConvertF32U32:
        case IrOpcode::CompositeConstructU64:
        case IrOpcode::CompositeConstructU32x2:
        case IrOpcode::CompositeConstructU32x3:
        case IrOpcode::CompositeConstructF32x2:
        case IrOpcode::CompositeConstructU32x4:
        case IrOpcode::CompositeExtractU64:
        case IrOpcode::CompositeExtractU32x2:
        case IrOpcode::CompositeExtractU32x3:
        case IrOpcode::CompositeExtractU32x4:
        case IrOpcode::FPAbs32:
        case IrOpcode::FPNeg32:
        case IrOpcode::FPSaturate32:
        case IrOpcode::SplatLowU16x2:
        case IrOpcode::IAdd16x2:
        case IrOpcode::ISub16x2:
        case IrOpcode::IMul16x2:
        case IrOpcode::ShiftLeftLogical16x2:
        case IrOpcode::ShiftRightLogical16x2:
        case IrOpcode::ShiftRightArithmetic16x2:
        case IrOpcode::SMin16x2:
        case IrOpcode::SMax16x2:
        case IrOpcode::UMin16x2:
        case IrOpcode::UMax16x2:
        case IrOpcode::BitFieldInsert:
        case IrOpcode::BitFieldUExtract:
        case IrOpcode::BitFieldSExtract:
        case IrOpcode::SelectU1:
        case IrOpcode::SelectF32:
        case IrOpcode::SelectU32:
        case IrOpcode::IAdd32:
        case IrOpcode::ISub32:
        case IrOpcode::IMul32:
        case IrOpcode::IAdd64:
        case IrOpcode::ISub64:
        case IrOpcode::IMul64:
        case IrOpcode::SMulHi:
        case IrOpcode::UMulHi:
        case IrOpcode::IAbs32:
        case IrOpcode::ShiftLeftLogical32:
        case IrOpcode::ShiftLeftLogical64:
        case IrOpcode::ShiftRightLogical32:
        case IrOpcode::ShiftRightLogical64:
        case IrOpcode::ShiftRightArithmetic32:
        case IrOpcode::ShiftRightArithmetic64:
        case IrOpcode::BitwiseAnd32:
        case IrOpcode::BitwiseAnd64:
        case IrOpcode::BitwiseOr32:
        case IrOpcode::BitwiseXor32:
        case IrOpcode::BitwiseNot32:
        case IrOpcode::BitReverse32:
        case IrOpcode::BitCount32:
        case IrOpcode::BitCount64:
        case IrOpcode::FindUMsb32:
        case IrOpcode::FindUMsb64:
        case IrOpcode::FindILsb32:
        case IrOpcode::SMin32:
        case IrOpcode::UMin32:
        case IrOpcode::SMax32:
        case IrOpcode::UMax32:
        case IrOpcode::SLessThan32:
        case IrOpcode::SLessThan64:
        case IrOpcode::ULessThan32:
        case IrOpcode::ULessThan64:
        case IrOpcode::IEqual32:
        case IrOpcode::IEqual64:
        case IrOpcode::SLessThanEqual32:
        case IrOpcode::ULessThanEqual32:
        case IrOpcode::SGreaterThan32:
        case IrOpcode::UGreaterThan32:
        case IrOpcode::UGreaterThan64:
        case IrOpcode::INotEqual32:
        case IrOpcode::INotEqual64:
        case IrOpcode::SGreaterThanEqual32:
        case IrOpcode::UGreaterThanEqual32:
        case IrOpcode::LogicalOr:
        case IrOpcode::LogicalAnd:
        case IrOpcode::LogicalXor:
        case IrOpcode::LogicalNot:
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
        case IrOpcode::FPAdd32:
        case IrOpcode::FPSub32:
        case IrOpcode::FPFma32:
        case IrOpcode::FPMad32:
        case IrOpcode::FPMul32:
        case IrOpcode::FPMin32:
        case IrOpcode::FPMax32:
        case IrOpcode::FPFloor32:
        case IrOpcode::FPCeil32:
        case IrOpcode::FPTrunc32:
        case IrOpcode::FPFract32:
        case IrOpcode::FPRoundEven32:
        case IrOpcode::GetSrtResource:
        case IrOpcode::ReadConst:
            return true;
        default:
            return false;
    }
}

bool ClobbersReadConst(IrOpcode opcode) {
    const auto buffer = BufferAccessOf(opcode);
    if (buffer == BufferAccess::Write || buffer == BufferAccess::Atomic) return true;
    const auto address = AddressOpcodeInfoOf(opcode).access;
    return address == AddressAccess::Write || address == AddressAccess::Atomic || opcode == IrOpcode::Barrier;
}

struct NanFormat {
    std::uint32_t magnitudeMask;
    std::uint32_t infinityBits;
    std::uint32_t quietBit;
    bool half;
};

constexpr NanFormat F32NanFormat{0x7fffffffu, 0x7f800000u, 0x00400000u, false};
constexpr NanFormat F16NanFormat{0x7fffu, 0x7c00u, 0x0200u, true};

bool ImmediateU32(const IrValue* value, std::uint32_t& bits) {
    if (!value->HasImmediate() || value->Type() != IrType::U32) return false;
    bits = value->ImmediateU32();
    return true;
}

bool Immediate(const IrValue* value, std::uint32_t bits) {
    std::uint32_t actual = 0u;
    return ImmediateU32(value, actual) && actual == bits;
}

IrValue* MaskedOperand(IrValue* value, IrOpcode opcode, std::uint32_t bits) {
    if (value->Opcode() != opcode || value->ArgumentCount() != 2u || value->Flags<std::uint64_t>() != 0u) return nullptr;
    IrValue* lhs = value->Argument(0)->Resolve();
    IrValue* rhs = value->Argument(1)->Resolve();
    if (Immediate(rhs, bits)) return lhs;
    if (Immediate(lhs, bits)) return rhs;
    return nullptr;
}

IrValue* BitsOf(IrValue* value) {
    value = value->Resolve();
    while ((value->Opcode() == IrOpcode::BitCastU32F32 || value->Opcode() == IrOpcode::BitCastF32U32) && value->ArgumentCount() == 1u && value->Flags<std::uint64_t>() == 0u) value = value->Argument(0)->Resolve();
    return value;
}

bool ZeroLow15Bits(const IrValue* value) {
    value = value->Resolve();
    std::uint32_t bits = 0u;
    if (ImmediateU32(value, bits)) return (bits & 0x7fffu) == 0u;
    if (value->Flags<std::uint64_t>() != 0u || value->Type() != IrType::U32 || value->ArgumentCount() != 2u) return false;
    if (value->Opcode() == IrOpcode::ShiftLeftLogical32) {
        std::uint32_t shift = 0u;
        return ImmediateU32(value->Argument(1)->Resolve(), shift) && shift >= 15u && shift < 32u;
    }
    if (value->Opcode() == IrOpcode::BitwiseAnd32) {
        return (ImmediateU32(value->Argument(0)->Resolve(), bits) && (bits & 0x7fffu) == 0u) ||
            (ImmediateU32(value->Argument(1)->Resolve(), bits) && (bits & 0x7fffu) == 0u);
    }
    return false;
}

IrValue* UnwrapHalfStep(IrValue* value) {
    if (value->Flags<std::uint64_t>() != 0u || value->Type() != IrType::U32) return nullptr;
    if (value->Opcode() == IrOpcode::BitwiseAnd32 && value->ArgumentCount() == 2u) {
        std::uint32_t mask = 0u;
        if (ImmediateU32(value->Argument(1)->Resolve(), mask) && (mask & 0x7fffu) == 0x7fffu) return value->Argument(0);
        if (ImmediateU32(value->Argument(0)->Resolve(), mask) && (mask & 0x7fffu) == 0x7fffu) return value->Argument(1);
    }
    if (value->Opcode() == IrOpcode::BitwiseXor32 && value->ArgumentCount() == 2u) {
        std::uint32_t flip = 0u;
        if (ImmediateU32(value->Argument(1)->Resolve(), flip) && (flip & 0x7fffu) == 0u) return value->Argument(0);
        if (ImmediateU32(value->Argument(0)->Resolve(), flip) && (flip & 0x7fffu) == 0u) return value->Argument(1);
    }
    if (value->Opcode() == IrOpcode::BitwiseOr32 && value->ArgumentCount() == 2u) {
        IrValue* lhs = value->Argument(0);
        IrValue* rhs = value->Argument(1);
        if (ZeroLow15Bits(rhs)) return lhs;
        if (ZeroLow15Bits(lhs)) return rhs;
    }
    if (value->Opcode() == IrOpcode::BitFieldUExtract && value->ArgumentCount() == 3u) {
        std::uint32_t offset = 0u;
        std::uint32_t width = 0u;
        if (ImmediateU32(value->Argument(1)->Resolve(), offset) && offset == 0u &&
            ImmediateU32(value->Argument(2)->Resolve(), width) && width >= 15u && width <= 32u) {
            return value->Argument(0);
        }
    }
    return nullptr;
}

IrValue* HalfBitsOf(IrValue* value) {
    value = value->Resolve();
    for (unsigned step = 0u; step < 64u; ++step) {
        IrValue* inner = UnwrapHalfStep(value);
        if (inner == nullptr) break;
        value = inner->Resolve();
    }
    return value;
}

IrValue* NanBitsOf(IrValue* value, const NanFormat& format) {
    return format.half ? HalfBitsOf(value) : BitsOf(value);
}

IrValue* NanSource(IrValue* query, const NanFormat& format) {
    query = query->Resolve();
    if (query->Opcode() != IrOpcode::UGreaterThan32 || query->ArgumentCount() != 2u || query->Flags<std::uint64_t>() != 0u || !Immediate(query->Argument(1)->Resolve(), format.infinityBits)) return nullptr;
    IrValue* source = MaskedOperand(query->Argument(0)->Resolve(), IrOpcode::BitwiseAnd32, format.magnitudeMask);
    return source != nullptr ? NanBitsOf(source, format) : nullptr;
}

bool ImpliesNan(IrValue* predicate, const IrValue* target, const NanFormat& format, unsigned depth = 0u) {
    if (depth >= 8u) return false;
    predicate = predicate->Resolve();
    if (NanSource(predicate, format) == target) return true;
    if (predicate->Opcode() != IrOpcode::LogicalAnd || predicate->ArgumentCount() != 2u || predicate->Flags<std::uint64_t>() != 0u) return false;
    return ImpliesNan(predicate->Argument(0), target, format, depth + 1u) || ImpliesNan(predicate->Argument(1), target, format, depth + 1u);
}

bool AlwaysNanBits(IrValue* value, const NanFormat& format) {
    value = NanBitsOf(value, format);
    for (unsigned step = 0u; step < 64u; ++step) {
        if (value->Opcode() != IrOpcode::SelectU32 || value->ArgumentCount() != 3u || value->Flags<std::uint64_t>() != 0u) break;
        IrValue* selected = NanBitsOf(value->Argument(1), format);
        if (IrValue* quieted = MaskedOperand(selected, IrOpcode::BitwiseOr32, format.quietBit)) selected = NanBitsOf(quieted, format);
        if (!ImpliesNan(value->Argument(0), selected, format)) return false;
        value = NanBitsOf(value->Argument(2), format);
    }
    return value->HasImmediate() && value->Type() == IrType::U32 && (value->ImmediateU32() & format.magnitudeMask) > format.infinityBits;
}

bool ZeroHigh15Bits(const IrValue* value) {
    value = value->Resolve();
    std::uint32_t bits = 0u;
    if (ImmediateU32(value, bits)) return (bits & 0x7fff0000u) == 0u;
    if (value->Flags<std::uint64_t>() != 0u || value->Type() != IrType::U32) return false;
    if (value->Opcode() == IrOpcode::BitwiseAnd32 && value->ArgumentCount() == 2u) {
        return (ImmediateU32(value->Argument(0)->Resolve(), bits) && (bits & 0x7fff0000u) == 0u) ||
            (ImmediateU32(value->Argument(1)->Resolve(), bits) && (bits & 0x7fff0000u) == 0u);
    }
    if (value->Opcode() == IrOpcode::BitFieldUExtract && value->ArgumentCount() == 3u) {
        std::uint32_t width = 0u;
        return ImmediateU32(value->Argument(2)->Resolve(), width) && width <= 16u;
    }
    if (value->Opcode() == IrOpcode::ShiftRightLogical32 && value->ArgumentCount() == 2u) {
        std::uint32_t shift = 0u;
        return ImmediateU32(value->Argument(1)->Resolve(), shift) && shift >= 16u && shift < 32u;
    }
    return value->Opcode() == IrOpcode::ConvertU32U16 || value->Opcode() == IrOpcode::ConvertU32U8;
}

IrValue* HighHalfExtract(IrValue* value) {
    value = value->Resolve();
    if (value->Flags<std::uint64_t>() != 0u || value->Type() != IrType::U32) return nullptr;
    if (value->Opcode() == IrOpcode::ShiftRightLogical32 && value->ArgumentCount() == 2u) {
        return Immediate(value->Argument(1)->Resolve(), 16u) ? value->Argument(0)->Resolve() : nullptr;
    }
    if (value->Opcode() == IrOpcode::BitFieldUExtract && value->ArgumentCount() == 3u) {
        return Immediate(value->Argument(1)->Resolve(), 16u) && Immediate(value->Argument(2)->Resolve(), 16u) ? value->Argument(0)->Resolve() : nullptr;
    }
    return nullptr;
}

IrValue* ShiftedHighHalfSource(IrValue* value) {
    value = value->Resolve();
    if (value->Flags<std::uint64_t>() != 0u || value->Type() != IrType::U32) return nullptr;
    if (value->Opcode() == IrOpcode::ShiftLeftLogical32 && value->ArgumentCount() == 2u) {
        return Immediate(value->Argument(1)->Resolve(), 16u) ? HalfBitsOf(value->Argument(0)) : nullptr;
    }
    if (value->Opcode() == IrOpcode::BitwiseOr32 && value->ArgumentCount() == 2u) {
        IrValue* lhs = value->Argument(0)->Resolve();
        IrValue* rhs = value->Argument(1)->Resolve();
        if (ZeroHigh15Bits(lhs) && rhs->Opcode() == IrOpcode::ShiftLeftLogical32 && rhs->Flags<std::uint64_t>() == 0u &&
            rhs->Type() == IrType::U32 && rhs->ArgumentCount() == 2u && Immediate(rhs->Argument(1)->Resolve(), 16u)) {
            return HalfBitsOf(rhs->Argument(0));
        }
        if (ZeroHigh15Bits(rhs) && lhs->Opcode() == IrOpcode::ShiftLeftLogical32 && lhs->Flags<std::uint64_t>() == 0u &&
            lhs->Type() == IrType::U32 && lhs->ArgumentCount() == 2u && Immediate(lhs->Argument(1)->Resolve(), 16u)) {
            return HalfBitsOf(lhs->Argument(0));
        }
    }
    return nullptr;
}

IrValue* NormalProductNanPredicate16(IrValue* query) {
    IrValue* repaired = NanSource(query, F16NanFormat);
    if (repaired == nullptr || repaired->Opcode() != IrOpcode::SelectU32 || repaired->ArgumentCount() != 3u || repaired->Flags<std::uint64_t>() != 0u) return nullptr;
    IrValue* predicate = repaired->Argument(0)->Resolve();
    IrValue* source = NanSource(predicate, F16NanFormat);
    if (source == nullptr) return nullptr;
    IrValue* selected = HalfBitsOf(repaired->Argument(1));
    if (IrValue* quieted = MaskedOperand(selected, IrOpcode::BitwiseOr32, F16NanFormat.quietBit)) selected = HalfBitsOf(quieted);
    if (selected != source) return nullptr;
    IrValue* inner = HalfBitsOf(repaired->Argument(2));
    if (inner->Opcode() == IrOpcode::SelectU32 && inner->ArgumentCount() == 3u && inner->Flags<std::uint64_t>() == 0u) {
        IrValue* innerPredicate = inner->Argument(0)->Resolve();
        IrValue* innerBase = HalfBitsOf(inner->Argument(2));
        if (NanSource(innerPredicate, F16NanFormat) == innerBase && AlwaysNanBits(inner->Argument(1), F16NanFormat)) {
            inner = innerBase;
        }
    }
    IrValue* extracted = HighHalfExtract(inner);
    const bool highLane = extracted != nullptr;
    IrValue* product = highLane ? extracted : inner;
    if (product->Opcode() != IrOpcode::FPMul16x2 || product->ArgumentCount() != 2u || product->Flags<std::uint64_t>() != 0u) return nullptr;
    for (std::size_t index = 0u; index < 2u; ++index) {
        IrValue* factor = product->Argument(index)->Resolve();
        std::uint32_t bits = 0u;
        if (!ImmediateU32(factor, bits)) continue;
        const std::uint32_t lane = highLane ? bits >> 16u : bits & 0xffffu;
        const std::uint32_t exponent = lane & 0x7c00u;
        if (exponent == 0u || exponent == 0x7c00u) continue;
        IrValue* other = product->Argument(1u - index)->Resolve();
        if (!highLane) {
            if (HalfBitsOf(other) == source) return predicate;
            continue;
        }
        if (HighHalfExtract(source) == other) return predicate;
        if (IrValue* shifted = ShiftedHighHalfSource(other)) {
            if (shifted == source) return predicate;
            IrValue* shiftedBase = HighHalfExtract(shifted);
            if (shiftedBase != nullptr && shiftedBase == HighHalfExtract(source)) return predicate;
        }
    }
    return nullptr;
}

bool EquivalentPredicate(IrValue* a, IrValue* b, const NanFormat& format) {
    a = a->Resolve();
    b = b->Resolve();
    if (a == b) return true;
    IrValue* srcA = NanSource(a, format);
    return srcA != nullptr && srcA == NanSource(b, format);
}

bool DeadSingleUse(const IrValue* value) {
    return value != nullptr && !value->HasImmediate() && value->Parent() != nullptr && !value->MayHaveSideEffects() && value->UseCount() == 1u;
}

IrValue* FollowSingleUseIdentity(IrValue* value) {
    for (unsigned step = 0u; step < 64u && value != nullptr && value->IsIdentity(); ++step) {
        if (value->UseCount() != 1u || value->ArgumentCount() == 0u) return nullptr;
        value = value->Argument(0);
    }
    return value != nullptr && !value->IsIdentity() ? value : nullptr;
}

std::size_t DeadHalfArmOps(IrValue* rawArm, const NanFormat& format) {
    std::size_t count = 0u;
    IrValue* node = FollowSingleUseIdentity(rawArm);
    for (unsigned step = 0u; step < 64u && DeadSingleUse(node); ++step) {
        if (IrValue* inner = UnwrapHalfStep(node)) {
            ++count;
            node = FollowSingleUseIdentity(inner);
            continue;
        }
        if (node->Opcode() == IrOpcode::BitwiseOr32 && node->ArgumentCount() == 2u && node->Flags<std::uint64_t>() == 0u &&
            (Immediate(node->Argument(1)->Resolve(), format.quietBit) || Immediate(node->Argument(0)->Resolve(), format.quietBit))) {
            ++count;
            break;
        }
        if (node->Opcode() == IrOpcode::SelectU32 && node->ArgumentCount() == 3u && node->Flags<std::uint64_t>() == 0u) {
            ++count;
            IrValue* quiet = FollowSingleUseIdentity(node->Argument(1));
            if (DeadSingleUse(quiet) && quiet->Opcode() == IrOpcode::BitwiseOr32 && quiet->ArgumentCount() == 2u && quiet->Flags<std::uint64_t>() == 0u &&
                (Immediate(quiet->Argument(1)->Resolve(), format.quietBit) || Immediate(quiet->Argument(0)->Resolve(), format.quietBit))) {
                ++count;
            }
            node = FollowSingleUseIdentity(node->Argument(2));
            continue;
        }
        break;
    }
    return count;
}

std::size_t DeadRepairOpCount(IrValue* query, std::span<IrValue* const> repairChain, const NanFormat& format) {
    std::size_t removedOps = 1u;
    IrValue* queryMask = FollowSingleUseIdentity(query->Argument(0));
    if (!DeadSingleUse(queryMask)) return removedOps;
    ++removedOps;
    IrValue* rawOperand = Immediate(queryMask->Argument(1)->Resolve(), format.magnitudeMask) ? queryMask->Argument(0) : queryMask->Argument(1);
    IrValue* node = FollowSingleUseIdentity(rawOperand);
    for (IrValue* select : repairChain) {
        for (unsigned step = 0u; step < 64u && node != nullptr && node != select; ++step) {
            if (!DeadSingleUse(node)) return removedOps;
            IrValue* inner = UnwrapHalfStep(node);
            if (inner == nullptr) return removedOps;
            ++removedOps;
            node = FollowSingleUseIdentity(inner);
        }
        if (node != select || !DeadSingleUse(select)) return removedOps;
        ++removedOps;
        removedOps += DeadHalfArmOps(select->Argument(1), format);
        node = FollowSingleUseIdentity(select->Argument(2));
    }
    return removedOps;
}

IrValue* LiftNanPredicateForFormat(IrProgram& program, IrBlock& block, IrInstructionList::iterator position, IrValue* query, const NanFormat& format) {
    IrValue* repaired = NanSource(query, format);
    if (repaired == nullptr) return nullptr;
    std::vector<IrValue*> predicates;
    std::vector<IrValue*> repairChain;
    for (unsigned step = 0u; step < 64u && repaired != nullptr && repaired->Opcode() == IrOpcode::SelectU32 && repaired->ArgumentCount() == 3u && repaired->Flags<std::uint64_t>() == 0u; ++step) {
        repairChain.push_back(repaired);
        IrValue* predicate = repaired->Argument(0)->Resolve();
        IrValue* source = NanSource(predicate, format);
        if (source != nullptr && source == NanBitsOf(repaired->Argument(2), format) && AlwaysNanBits(repaired->Argument(1), format)) {
            IrValue* result = predicate;
            std::vector<IrValue*> extra;
            for (IrValue* condition : predicates) {
                condition = condition->Resolve();
                if (EquivalentPredicate(result, condition, format)) continue;
                if (std::ranges::any_of(extra, [&](IrValue* existing) { return EquivalentPredicate(existing, condition, format); })) continue;
                extra.push_back(condition);
            }
            if (format.half && extra.size() > 1u && extra.size() > DeadRepairOpCount(query, repairChain, format)) return nullptr;
            for (IrValue* condition : extra) {
                IrValue& combined = program.CreateValue(IrOpcode::LogicalOr, IrType::Bool);
                combined.AddArgument(result);
                combined.AddArgument(condition);
                block.Instructions().insert(position, &combined);
                combined.SetParent(&block);
                result = &combined;
            }
            return result;
        }
        IrValue* selected = NanBitsOf(repaired->Argument(1), format);
        if (IrValue* quieted = MaskedOperand(selected, IrOpcode::BitwiseOr32, format.quietBit)) selected = NanBitsOf(quieted, format);
        if (!ImpliesNan(predicate, selected, format)) return nullptr;
        predicates.push_back(predicate);
        repaired = NanBitsOf(repaired->Argument(2), format);
    }
    return nullptr;
}

IrValue* LiftNanPredicate(IrProgram& program, IrBlock& block, IrInstructionList::iterator position, IrValue* query) {
    if (NanSource(query, F32NanFormat) != nullptr) return LiftNanPredicateForFormat(program, block, position, query, F32NanFormat);
    if (IrValue* product = NormalProductNanPredicate16(query)) return product;
    return LiftNanPredicateForFormat(program, block, position, query, F16NanFormat);
}

IrValue* NormalProductNanPredicate(IrValue* query) {
    IrValue* repaired = NanSource(query, F32NanFormat);
    if (repaired == nullptr || repaired->Opcode() != IrOpcode::SelectU32 || repaired->ArgumentCount() != 3u || repaired->Flags<std::uint64_t>() != 0u) return nullptr;
    IrValue* predicate = repaired->Argument(0)->Resolve();
    IrValue* source = NanSource(predicate, F32NanFormat);
    if (source == nullptr) return nullptr;
    IrValue* selected = BitsOf(repaired->Argument(1));
    if (IrValue* quieted = MaskedOperand(selected, IrOpcode::BitwiseOr32, 0x00400000u)) selected = BitsOf(quieted);
    if (selected != source) return nullptr;
    IrValue* product = BitsOf(repaired->Argument(2));
    if (product->Opcode() != IrOpcode::FPMul32 || product->ArgumentCount() != 2u || product->Flags<std::uint64_t>() != 0u) return nullptr;
    for (std::size_t index = 0u; index < 2u; ++index) {
        IrValue* factor = product->Argument(index)->Resolve();
        if (factor->Type() != IrType::F32 || !factor->HasImmediate() || BitsOf(product->Argument(1u - index)) != source) continue;
        const std::uint32_t exponent = factor->ImmediateU32() & 0x7f800000u;
        if (exponent != 0u && exponent != 0x7f800000u) return predicate;
    }
    return nullptr;
}

struct Operand {
    const IrValue* value;
    IrType type;
    std::uint64_t immediate;

    bool operator==(const Operand& other) const = default;
};

Operand OperandOf(const IrValue* resolved) {
    if (resolved->Parent() == nullptr && resolved->HasImmediate()) return {nullptr, resolved->Type(), resolved->ImmediateU64()};
    return {resolved, resolved->Type(), 0u};
}

struct ValueKey {
    IrOpcode opcode;
    IrType type;
    std::uint64_t flags;
    std::uint64_t memoryEpoch = 0;
    std::array<const IrValue*, 4> operands{};
    std::size_t operandCount = 0;

    bool operator==(const ValueKey& other) const {
        if (opcode != other.opcode || type != other.type || flags != other.flags || memoryEpoch != other.memoryEpoch || operandCount != other.operandCount) return false;
        for (std::size_t index = 0; index < operandCount; ++index) {
            if (operands[index] != other.operands[index] && OperandOf(operands[index]) != OperandOf(other.operands[index])) return false;
        }
        return true;
    }
};

struct ValueKeyHash {
    std::size_t operator()(const ValueKey& key) const {
        std::size_t hash = static_cast<std::size_t>(key.opcode) * 0x9e3779b97f4a7c15ull ^ static_cast<std::size_t>(key.type) ^ std::hash<std::uint64_t>{}(key.flags) * 31u ^ std::hash<std::uint64_t>{}(key.memoryEpoch) * 131u;
        for (const auto* argument : std::span(key.operands).first(key.operandCount)) {
            const auto operand = OperandOf(argument);
            hash = hash * 1099511628211ull ^ std::hash<const void*>{}(operand.value) ^ std::hash<std::uint64_t>{}(operand.immediate) * 7u ^ static_cast<std::size_t>(operand.type);
        }
        return hash;
    }
};

class AvailableValues {
public:
    [[nodiscard]] std::pair<IrValue*, bool> TryEmplace(const ValueKey& key, IrValue* value) {
        const std::size_t hash = ValueKeyHash{}(key);
        if (!slots.empty()) {
            for (std::size_t slot = hash & mask;; slot = (slot + 1u) & mask) {
                const std::uint32_t at = slots[slot];
                if (at == 0u) break;
                const Entry& entry = entries[at - 1u];
                if (entry.hash == hash && entry.key == key) return {entry.value, false};
            }
        }
        if ((entries.size() + 1u) * 2u > slots.size()) Grow();
        entries.push_back(Entry{key, value, hash});
        Place(entries.size() - 1u);
        return {value, true};
    }

    [[nodiscard]] std::size_t Size() const {
        return entries.size();
    }

    void Truncate(std::size_t size) {
        while (entries.size() > size) {
            std::size_t slot = entries.back().hash & mask;
            while (slots[slot] != entries.size()) slot = (slot + 1u) & mask;
            slots[slot] = 0u;
            entries.pop_back();
        }
    }

private:
    struct Entry {
        ValueKey key;
        IrValue* value;
        std::size_t hash;
    };

    void Place(std::size_t index) {
        std::size_t slot = entries[index].hash & mask;
        while (slots[slot] != 0u) slot = (slot + 1u) & mask;
        slots[slot] = static_cast<std::uint32_t>(index + 1u);
    }

    void Grow() {
        slots.assign(std::max<std::size_t>(64u, slots.size() * 2u), 0u);
        mask = slots.size() - 1u;
        for (std::size_t index = 0; index < entries.size(); ++index) Place(index);
    }

    std::vector<Entry> entries;
    std::vector<std::uint32_t> slots;
    std::size_t mask = 0;
};

class ReplacementMap {
public:
    [[nodiscard]] bool Empty() const {
        return entries.empty();
    }

    [[nodiscard]] IrValue* Find(const IrValue* key) const {
        if (slots.empty()) return nullptr;
        for (std::size_t slot = Hash(key) & mask;; slot = (slot + 1u) & mask) {
            const std::uint32_t at = slots[slot];
            if (at == 0u) return nullptr;
            const Entry& entry = entries[at - 1u];
            if (entry.key == key) return entry.value;
        }
    }

    void Emplace(const IrValue* key, IrValue* value) {
        const std::size_t hash = Hash(key);
        if (!slots.empty()) {
            for (std::size_t slot = hash & mask;; slot = (slot + 1u) & mask) {
                const std::uint32_t at = slots[slot];
                if (at == 0u) break;
                if (entries[at - 1u].key == key) return;
            }
        }
        if ((entries.size() + 1u) * 2u > slots.size()) Grow();
        entries.push_back(Entry{key, value, hash});
        Place(entries.size() - 1u);
    }

private:
    struct Entry {
        const IrValue* key;
        IrValue* value;
        std::size_t hash;
    };

    static std::size_t Hash(const IrValue* key) {
        auto x = reinterpret_cast<std::uintptr_t>(key);
        x ^= x >> 33;
        x *= 0xff51afd7ed558ccdull;
        x ^= x >> 33;
        x *= 0xc4ceb9fe1a85ec53ull;
        x ^= x >> 33;
        return static_cast<std::size_t>(x);
    }

    void Place(std::size_t index) {
        std::size_t slot = entries[index].hash & mask;
        while (slots[slot] != 0u) slot = (slot + 1u) & mask;
        slots[slot] = static_cast<std::uint32_t>(index + 1u);
    }

    void Grow() {
        slots.assign(std::max<std::size_t>(64u, slots.size() * 2u), 0u);
        mask = slots.size() - 1u;
        for (std::size_t index = 0; index < entries.size(); ++index) Place(index);
    }

    std::vector<Entry> entries;
    std::vector<std::uint32_t> slots;
    std::size_t mask = 0;
};

constexpr std::size_t NoBlockIndex = static_cast<std::size_t>(-1);

std::vector<IrBlock*> ReversePostOrder(IrBlock& entry) {
    std::vector<IrBlock*> order;
    std::vector<std::uint8_t> visited(static_cast<std::size_t>(entry.Id()) + 1u, 0u);
    const auto markVisited = [&](const IrBlock* block) {
        const auto id = static_cast<std::size_t>(block->Id());
        if (id >= visited.size()) visited.resize(id + 1u, 0u);
        if (visited[id] != 0u) return false;
        visited[id] = 1u;
        return true;
    };
    std::vector<std::pair<IrBlock*, std::size_t>> stack{{&entry, 0u}};
    markVisited(&entry);
    while (!stack.empty()) {
        auto& [block, next] = stack.back();
        if (next < block->Successors().size()) {
            IrBlock* successor = block->Successors()[next++];
            if (markVisited(successor)) stack.emplace_back(successor, 0u);
            continue;
        }
        order.push_back(block);
        stack.pop_back();
    }
    return {order.rbegin(), order.rend()};
}

std::vector<std::vector<IrBlock*>> DominatorChildren(const std::vector<IrBlock*>& order, std::vector<std::size_t>& index) {
    std::uint32_t maxBlockId = 0;
    for (const IrBlock* block : order) maxBlockId = std::max(maxBlockId, block->Id());
    index.assign(static_cast<std::size_t>(maxBlockId) + 1u, NoBlockIndex);
    for (std::size_t position = 0; position < order.size(); ++position) index[order[position]->Id()] = position;
    std::vector<std::size_t> dominator(order.size(), NoBlockIndex);
    dominator[0] = 0;
    const auto intersect = [&](std::size_t left, std::size_t right) {
        while (left != right) {
            while (left > right) left = dominator[left];
            while (right > left) right = dominator[right];
        }
        return left;
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t position = 1; position < order.size(); ++position) {
            std::size_t candidate = NoBlockIndex;
            for (const IrBlock* predecessor : order[position]->Predecessors()) {
                const auto id = static_cast<std::size_t>(predecessor->Id());
                if (id >= index.size()) continue;
                const std::size_t predIndex = index[id];
                if (predIndex == NoBlockIndex || dominator[predIndex] == NoBlockIndex) continue;
                candidate = candidate == NoBlockIndex ? predIndex : intersect(candidate, predIndex);
            }
            if (candidate != dominator[position]) {
                dominator[position] = candidate;
                changed = true;
            }
        }
    }
    std::vector<std::vector<IrBlock*>> children(order.size());
    for (std::size_t position = 1; position < order.size(); ++position) children[dominator[position]].push_back(order[position]);
    return children;
}

}

RedundantValueEliminationStats RedundantValueEliminator::Eliminate(IrProgram& program) const {
    RedundantValueEliminationStats stats;
    if (program.BlockOrder().empty()) return stats;
    ReplacementMap replacements;
    std::vector<std::pair<IrValue*, IrValue*>> lifted;
    for (const auto& block : program.Blocks()) {
        auto& instructions = block->Instructions();
        for (auto it = instructions.begin(); it != instructions.end(); ++it) {
            IrValue* inst = *it;
            if (!inst->HasUses()) continue;
            if (IrValue* predicate = LiftNanPredicate(program, *block, it, inst)) {
                lifted.emplace_back(inst, predicate);
            }
        }
    }
    std::vector<const IrValue*> seen;
    const auto resolveReplacement = [&](IrValue* inst, IrValue* target) {
        target = target->Resolve();
        seen.clear();
        while (target != inst) {
            if (std::find(seen.begin(), seen.end(), target) != seen.end()) break;
            seen.push_back(target);
            IrValue* next = replacements.Find(target);
            if (next == nullptr) break;
            target = next->Resolve();
        }
        return target;
    };
    for (const auto& [inst, predicate] : lifted) {
        IrValue* target = resolveReplacement(inst, predicate);
        inst->ReplaceAllUsesWith(target);
        replacements.Emplace(inst, target);
        ++stats.replacedValues;
    }

    const auto order = ReversePostOrder(*program.BlockOrder().front());
    std::vector<std::size_t> index;
    const auto children = DominatorChildren(order, index);
    for (const auto* block : program.BlockOrder()) {
        const auto id = static_cast<std::size_t>(block->Id());
        if (id >= index.size() || index[id] == NoBlockIndex) throw std::runtime_error("redundant value elimination: block " + std::to_string(block->Id()) + " is unreachable from the entry block");
    }
    std::uint64_t nextClobberEpoch = order.size() + 2u;
    std::vector<std::uint64_t> firstClobber(order.size(), 0u);
    std::vector<std::uint64_t> lastClobber(order.size(), 0u);
    bool hasClobber = false;
    for (std::size_t position = 0; position < order.size(); ++position) {
        firstClobber[position] = nextClobberEpoch;
        for (const auto* inst : order[position]->Instructions()) {
            if (ClobbersReadConst(inst->Opcode())) {
                lastClobber[position] = nextClobberEpoch++;
                hasClobber = true;
            }
        }
    }
    std::vector<std::uint64_t> entryEpoch(order.size(), hasClobber ? 0u : 1u);
    const auto exitEpoch = [&](std::size_t position) -> std::uint64_t {
        if (entryEpoch[position] == 0u) return 0u;
        return lastClobber[position] != 0u ? lastClobber[position] : entryEpoch[position];
    };
    for (bool changed = hasClobber; changed;) {
        changed = false;
        for (std::size_t position = 0; position < order.size(); ++position) {
            std::uint64_t candidate = position == 0u ? 1u : 0u;
            for (const IrBlock* predecessor : order[position]->Predecessors()) {
                const auto id = static_cast<std::size_t>(predecessor->Id());
                if (id >= index.size() || index[id] == NoBlockIndex) continue;
                const auto incoming = exitEpoch(index[id]);
                if (incoming == 0u) continue;
                if (candidate == 0u) {
                    candidate = incoming;
                } else if (candidate != incoming) {
                    candidate = position + 2u;
                }
            }
            if (candidate != entryEpoch[position]) {
                entryEpoch[position] = candidate;
                changed = true;
            }
        }
    }
    AvailableValues available;
    const auto visit = [&](std::size_t position) {
        std::uint64_t epoch = entryEpoch[position];
        std::uint64_t nextClobber = firstClobber[position];
        for (auto* inst : order[position]->Instructions()) {
            if (ClobbersReadConst(inst->Opcode())) {
                epoch = nextClobber++;
                continue;
            }
            if (!Recomputable(inst->Opcode()) || inst->HasImmediate() || !inst->HasUses()) continue;
            if (IrValue* predicate = NormalProductNanPredicate(inst)) {
                inst->ReplaceAllUsesWith(predicate);
                replacements.Emplace(inst, predicate);
                ++stats.replacedValues;
                continue;
            }
            ValueKey key{inst->Opcode(), inst->Type(), inst->Flags<std::uint64_t>(), inst->Opcode() == IrOpcode::ReadConst ? epoch : 0u};
            key.operandCount = inst->ArgumentCount();
            if (key.operandCount > key.operands.size()) continue;
            for (std::size_t index = 0; index < key.operandCount; ++index) key.operands[index] = inst->Argument(index)->Resolve();
            const auto [existing, inserted] = available.TryEmplace(key, inst);
            if (inserted) continue;
            inst->ReplaceAllUsesWith(existing);
            replacements.Emplace(inst, existing);
            ++stats.replacedValues;
        }
    };
    std::vector<std::pair<std::size_t, std::size_t>> stack{{0u, 0u}};
    std::vector<std::size_t> scopes{available.Size()};
    visit(0u);
    while (!stack.empty()) {
        auto& [position, next] = stack.back();
        if (next < children[position].size()) {
            const auto child = index[children[position][next++]->Id()];
            scopes.push_back(available.Size());
            visit(child);
            stack.emplace_back(child, 0u);
            continue;
        }
        available.Truncate(scopes.back());
        scopes.pop_back();
        stack.pop_back();
    }
    if (replacements.Empty()) return stats;
    const auto replaced = [&](IrValue*& value) {
        if (value == nullptr) return;
        for (IrValue* next = replacements.Find(value->Resolve()); next != nullptr; next = replacements.Find(value->Resolve())) {
            value = next;
        }
    };
    for (auto& info : program.Metadata().blockInfo) {
        replaced(info.condition);
        replaced(info.indirectTarget);
    }
    for (auto*& read : program.Metadata().dynamicReads) replaced(read);
    for (auto& descriptor : program.Resources().descriptorSources) {
        for (auto*& dword : descriptor.dwords) replaced(dword);
    }
    return stats;
}

}
