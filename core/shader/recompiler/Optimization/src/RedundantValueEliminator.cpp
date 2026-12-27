#include "Optimization/RedundantValueEliminator.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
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

IrValue* LiftNanPredicateForFormat(IrProgram& program, IrBlock& block, IrInstructionList::iterator position, IrValue* query, IrValue* repaired,
                                    const NanFormat& format, std::vector<IrValue*>& predicates, std::vector<IrValue*>& repairChain,
                                    std::vector<IrValue*>& extra) {
    predicates.clear();
    repairChain.clear();
    for (unsigned step = 0u; step < 64u && repaired != nullptr && repaired->Opcode() == IrOpcode::SelectU32 && repaired->ArgumentCount() == 3u && repaired->Flags<std::uint64_t>() == 0u; ++step) {
        repairChain.push_back(repaired);
        IrValue* predicate = repaired->Argument(0)->Resolve();
        IrValue* source = NanSource(predicate, format);
        if (source != nullptr && source == NanBitsOf(repaired->Argument(2), format) && AlwaysNanBits(repaired->Argument(1), format)) {
            IrValue* result = predicate;
            extra.clear();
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

IrValue* LiftNanPredicate(IrProgram& program, IrBlock& block, IrInstructionList::iterator position, IrValue* query,
                          std::vector<IrValue*>& predicates, std::vector<IrValue*>& repairChain, std::vector<IrValue*>& extra) {
    if (IrValue* repaired32 = NanSource(query, F32NanFormat)) {
        return LiftNanPredicateForFormat(program, block, position, query, repaired32, F32NanFormat, predicates, repairChain, extra);
    }
    if (IrValue* product = NormalProductNanPredicate16(query)) return product;
    if (IrValue* repaired16 = NanSource(query, F16NanFormat)) {
        return LiftNanPredicateForFormat(program, block, position, query, repaired16, F16NanFormat, predicates, repairChain, extra);
    }
    return nullptr;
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

constexpr std::uint32_t DenseIdLimit = 8192u;
constexpr std::uint32_t None = static_cast<std::uint32_t>(-1);

struct ValueKey {
    IrOpcode opcode;
    IrType type;
    std::uint8_t immMask;
    std::uint8_t operandCount;
    std::uint64_t flags;
    std::uint64_t memoryEpoch;
    std::array<std::uint64_t, 4> opData;
    std::array<std::uint32_t, 4> opTypes;

    bool operator==(const ValueKey& other) const noexcept {
        if (opcode != other.opcode || type != other.type || immMask != other.immMask || operandCount != other.operandCount ||
            flags != other.flags || memoryEpoch != other.memoryEpoch) {
            return false;
        }
        for (std::size_t index = 0; index < operandCount; ++index) {
            if (opData[index] != other.opData[index] || opTypes[index] != other.opTypes[index]) return false;
        }
        return true;
    }
};

std::uint64_t MixHash(std::uint64_t h, std::uint64_t x) noexcept {
    h ^= x;
    h *= 1099511628211ull;
    return h;
}

std::size_t HashValueKey(const ValueKey& key) noexcept {
    std::uint64_t hash = 14695981039346656037ull;
    hash = MixHash(hash, (static_cast<std::uint64_t>(key.opcode) << 32u) | static_cast<std::uint32_t>(key.type));
    hash = MixHash(hash, key.flags);
    hash = MixHash(hash, key.memoryEpoch);
    hash = MixHash(hash, (static_cast<std::uint64_t>(key.immMask) << 8u) | key.operandCount);
    for (std::size_t index = 0; index < key.operandCount; ++index) {
        hash = MixHash(hash, key.opData[index]);
        hash = MixHash(hash, key.opTypes[index]);
    }
    hash ^= hash >> 33u;
    hash *= 0xff51afd7ed558ccdull;
    hash ^= hash >> 33u;
    return static_cast<std::size_t>(hash);
}

class AvailableValues {
public:
    [[nodiscard]] std::pair<IrValue*, bool> TryEmplace(const ValueKey& key, IrValue* value) {
        const std::size_t hash = HashValueKey(key);
        if (!slots.empty()) {
            for (std::size_t slot = hash & mask;; slot = (slot + 1u) & mask) {
                const std::uint32_t at = slots[slot];
                if (at == 0u) break;
                const Entry& entry = entries[at - 1u];
                if (entry.hash == hash && entry.key == key) return {entry.value, false};
            }
        }
        if ((entries.size() + 1u) * 2u > slots.size()) Grow();
        entries.push_back(Entry{key, value, hash, 0u});
        Place(entries.size() - 1u);
        return {value, true};
    }

    [[nodiscard]] std::size_t Size() const noexcept {
        return entries.size();
    }

    void Truncate(std::size_t size) noexcept {
        while (entries.size() > size) {
            slots[entries.back().slot] = 0u;
            entries.pop_back();
        }
    }

private:
    struct Entry {
        ValueKey key;
        IrValue* value;
        std::size_t hash;
        std::uint32_t slot;
    };

    void Place(std::size_t index) noexcept {
        std::size_t slot = entries[index].hash & mask;
        while (slots[slot] != 0u) slot = (slot + 1u) & mask;
        slots[slot] = static_cast<std::uint32_t>(index + 1u);
        entries[index].slot = static_cast<std::uint32_t>(slot);
    }

    void Grow() {
        const std::size_t nextSlots = std::max<std::size_t>(256u, slots.size() * 2u);
        if (entries.capacity() < nextSlots / 2u) entries.reserve(nextSlots / 2u);
        slots.assign(nextSlots, 0u);
        mask = slots.size() - 1u;
        for (std::size_t index = 0; index < entries.size(); ++index) Place(index);
    }

    std::vector<Entry> entries;
    std::vector<std::uint32_t> slots;
    std::size_t mask = 0;
};

struct BlockNode {
    IrBlock* block = nullptr;
    std::uint32_t dominator = None;
    std::uint32_t predBegin = 0;
    std::uint32_t predEnd = 0;
    std::uint64_t firstClobber = 0;
    std::uint64_t lastClobber = 0;
    std::uint64_t entryEpoch = 0;
    std::uint32_t childHead = None;
    std::uint32_t childNext = None;
};

class ReplacementMap {
public:
    void Emplace(const IrValue* key, IrValue* value) {
        if ((count + 1u) * 2u > slots.size()) Grow();
        for (std::size_t idx = HashPtr(key) & mask;; idx = (idx + 1u) & mask) {
            if (slots[idx].key == nullptr) {
                slots[idx] = Slot{key, value};
                ++count;
                return;
            }
            if (slots[idx].key == key) return;
        }
    }

    [[nodiscard]] IrValue* Find(const IrValue* key) const noexcept {
        if (slots.empty()) return nullptr;
        for (std::size_t idx = HashPtr(key) & mask;; idx = (idx + 1u) & mask) {
            const Slot& slot = slots[idx];
            if (slot.key == nullptr) return nullptr;
            if (slot.key == key) return slot.val;
        }
    }

private:
    struct Slot {
        const IrValue* key = nullptr;
        IrValue* val = nullptr;
    };

    static std::size_t HashPtr(const IrValue* key) noexcept {
        std::uintptr_t v = reinterpret_cast<std::uintptr_t>(key);
        v ^= v >> 33u;
        v *= 0xff51afd7ed558ccdull;
        return static_cast<std::size_t>(v ^ (v >> 33u));
    }

    void Grow() {
        const std::size_t next = std::max<std::size_t>(64u, slots.size() * 2u);
        std::vector<Slot> old = std::move(slots);
        slots.assign(next, Slot{});
        mask = next - 1u;
        for (const auto& s : old) {
            if (s.key == nullptr) continue;
            std::size_t idx = HashPtr(s.key) & mask;
            while (slots[idx].key != nullptr) idx = (idx + 1u) & mask;
            slots[idx] = s;
        }
    }

    std::vector<Slot> slots;
    std::size_t mask = 0;
    std::size_t count = 0;
};

}

RedundantValueEliminationStats RedundantValueEliminator::Eliminate(IrProgram& program) const {
    RedundantValueEliminationStats stats;
    const auto& blockOrder = program.BlockOrder();
    if (blockOrder.empty()) return stats;

    ReplacementMap replacements;
    bool hasMetadataRefs = !program.Metadata().dynamicReads.empty();
    if (!hasMetadataRefs) {
        for (const auto& info : program.Metadata().blockInfo) {
            if (info.condition != nullptr || info.indirectTarget != nullptr) {
                hasMetadataRefs = true;
                break;
            }
        }
    }
    if (!hasMetadataRefs) {
        for (const auto& descriptor : program.Resources().descriptorSources) {
            for (const auto* dword : descriptor.dwords) {
                if (dword != nullptr) {
                    hasMetadataRefs = true;
                    break;
                }
            }
            if (hasMetadataRefs) break;
        }
    }

    std::vector<std::pair<IrValue*, IrValue*>> lifted;
    std::vector<IrValue*> nanPredicates;
    std::vector<IrValue*> nanRepairChain;
    std::vector<IrValue*> nanExtra;
    bool hasReadConst = false;
    bool hasRecomputable = false;
    for (const auto& block : program.Blocks()) {
        auto& instructions = block->Instructions();
        for (auto it = instructions.begin(); it != instructions.end(); ++it) {
            IrValue* inst = *it;
            if (!inst->HasUses()) continue;
            const auto op = inst->Opcode();
            if (op == IrOpcode::ReadConst) hasReadConst = true;
            if (Recomputable(op) && !inst->HasImmediate()) hasRecomputable = true;
            if (op != IrOpcode::UGreaterThan32 && !(op == IrOpcode::Identity && inst->Resolve()->Opcode() == IrOpcode::UGreaterThan32)) continue;
            if (IrValue* predicate = LiftNanPredicate(program, *block, it, inst, nanPredicates, nanRepairChain, nanExtra)) {
                lifted.emplace_back(inst, predicate);
            }
        }
    }
    if (!lifted.empty()) {
        const auto resolveReplacement = [&](IrValue* inst, IrValue* target) {
            target = target->Resolve();
            std::array<const IrValue*, 8> smallSeen{};
            std::size_t smallCount = 0u;
            std::unordered_set<const IrValue*> seen;
            while (target != inst) {
                bool isNew = true;
                if (seen.empty()) {
                    for (std::size_t i = 0; i < smallCount; ++i) {
                        if (smallSeen[i] == target) {
                            isNew = false;
                            break;
                        }
                    }
                    if (isNew) {
                        if (smallCount < smallSeen.size()) {
                            smallSeen[smallCount++] = target;
                        } else {
                            seen.insert(smallSeen.begin(), smallSeen.end());
                            seen.insert(target);
                        }
                    }
                } else {
                    isNew = seen.insert(target).second;
                }
                if (!isNew) break;
                IrValue* next = replacements.Find(target);
                if (next == nullptr) break;
                target = next->Resolve();
            }
            return target;
        };
        const bool trackLiftReplacements = hasMetadataRefs || lifted.size() > 1u;
        for (const auto& [inst, predicate] : lifted) {
            IrValue* target = resolveReplacement(inst, predicate);
            inst->ReplaceAllUsesWith(target);
            if (trackLiftReplacements) replacements.Emplace(inst, target);
            ++stats.replacedValues;
        }
    }

    std::uint32_t maxBlockId = 0u;
    bool hasDenseBlock = false;
    for (const IrBlock* block : blockOrder) {
        const auto bid = block->Id();
        if (bid < DenseIdLimit) {
            hasDenseBlock = true;
            if (bid > maxBlockId) maxBlockId = bid;
        }
    }
    const std::size_t initialCap = hasDenseBlock ? static_cast<std::size_t>(maxBlockId) + 1u : 0u;
    std::vector<IrBlock*> postOrder;
    postOrder.reserve(std::max<std::size_t>(blockOrder.size(), 16u));
    std::vector<const IrBlock*> visitedDense(initialCap, nullptr);
    std::unordered_set<const IrBlock*> visitedOverflow;
    const auto markVisited = [&](const IrBlock* b) -> bool {
        const auto bid = b->Id();
        if (bid < DenseIdLimit) {
            if (bid >= visitedDense.size()) visitedDense.resize(static_cast<std::size_t>(bid) + 1u, nullptr);
            if (visitedDense[bid] == nullptr) {
                visitedDense[bid] = b;
                return true;
            }
            if (visitedDense[bid] == b) return false;
        }
        return visitedOverflow.insert(b).second;
    };
    std::vector<std::pair<IrBlock*, std::size_t>> dfsStack;
    dfsStack.reserve(std::max<std::size_t>(blockOrder.size(), 16u));
    IrBlock* entry = blockOrder.front();
    dfsStack.emplace_back(entry, 0u);
    markVisited(entry);
    while (!dfsStack.empty()) {
        auto& [block, next] = dfsStack.back();
        const auto& succs = block->Successors();
        if (next < succs.size()) {
            IrBlock* successor = succs[next++];
            if (markVisited(successor)) dfsStack.emplace_back(successor, 0u);
            continue;
        }
        postOrder.push_back(block);
        dfsStack.pop_back();
    }

    const std::size_t n = postOrder.size();
    std::vector<BlockNode> nodes(n);
    std::uint32_t maxReachableId = 0u;
    bool anyDense = false;
    for (std::size_t pos = 0; pos < n; ++pos) {
        IrBlock* b = postOrder[n - 1u - pos];
        nodes[pos].block = b;
        const auto bid = b->Id();
        if (bid < DenseIdLimit) {
            anyDense = true;
            if (bid > maxReachableId) maxReachableId = bid;
        }
    }
    std::vector<const IrBlock*> indexBlocks(anyDense ? static_cast<std::size_t>(maxReachableId) + 1u : 0u, nullptr);
    std::vector<std::uint32_t> indexDense(indexBlocks.size(), None);
    std::unordered_map<const IrBlock*, std::uint32_t> indexOverflow;
    for (std::size_t pos = 0; pos < n; ++pos) {
        const IrBlock* b = nodes[pos].block;
        const auto bid = b->Id();
        if (bid < indexBlocks.size() && indexBlocks[bid] == nullptr) {
            indexBlocks[bid] = b;
            indexDense[bid] = static_cast<std::uint32_t>(pos);
        } else {
            indexOverflow.emplace(b, static_cast<std::uint32_t>(pos));
        }
    }
    const auto indexOf = [&](const IrBlock* b) -> std::uint32_t {
        const auto bid = b->Id();
        if (bid < indexBlocks.size() && indexBlocks[bid] == b) return indexDense[bid];
        const auto found = indexOverflow.find(b);
        return found != indexOverflow.end() ? found->second : None;
    };
    for (const auto* block : blockOrder) {
        if (indexOf(block) == None) {
            throw std::runtime_error("redundant value elimination: block " + std::to_string(block->Id()) + " is unreachable from the entry block");
        }
    }

    std::size_t totalPreds = 0;
    for (std::size_t pos = 0; pos < n; ++pos) totalPreds += nodes[pos].block->Predecessors().size();
    std::vector<std::uint32_t> preds;
    preds.reserve(totalPreds);
    for (std::size_t pos = 0; pos < n; ++pos) {
        nodes[pos].predBegin = static_cast<std::uint32_t>(preds.size());
        for (const IrBlock* predecessor : nodes[pos].block->Predecessors()) {
            const std::uint32_t idx = indexOf(predecessor);
            if (idx != None) preds.push_back(idx);
        }
        nodes[pos].predEnd = static_cast<std::uint32_t>(preds.size());
    }

    nodes[0].dominator = 0u;
    const auto intersect = [&](std::uint32_t left, std::uint32_t right) {
        while (left != right) {
            while (left > right) left = nodes[left].dominator;
            while (right > left) right = nodes[right].dominator;
        }
        return left;
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t position = 1; position < n; ++position) {
            std::uint32_t candidate = None;
            const std::uint32_t end = nodes[position].predEnd;
            for (std::uint32_t e = nodes[position].predBegin; e < end; ++e) {
                const std::uint32_t predIdx = preds[e];
                if (nodes[predIdx].dominator == None) continue;
                candidate = candidate == None ? predIdx : intersect(candidate, predIdx);
            }
            if (candidate != nodes[position].dominator) {
                nodes[position].dominator = candidate;
                changed = true;
            }
        }
    }
    for (std::size_t position = n; position-- > 1u;) {
        const std::uint32_t dom = nodes[position].dominator;
        if (dom != None) {
            nodes[position].childNext = nodes[dom].childHead;
            nodes[dom].childHead = static_cast<std::uint32_t>(position);
        }
    }

    bool hasClobber = false;
    if (!hasReadConst) {
        for (std::size_t position = 0; position < n; ++position) nodes[position].entryEpoch = 1u;
    } else {
        std::uint64_t nextClobberEpoch = static_cast<std::uint64_t>(n) + 2u;
        for (std::size_t position = 0; position < n; ++position) {
            nodes[position].firstClobber = nextClobberEpoch;
            for (const auto* inst : nodes[position].block->Instructions()) {
                if (ClobbersReadConst(inst->Opcode())) {
                    nodes[position].lastClobber = nextClobberEpoch++;
                    hasClobber = true;
                }
            }
        }
        if (!hasClobber) {
            for (std::size_t position = 0; position < n; ++position) nodes[position].entryEpoch = 1u;
        } else {
            const auto exitEpoch = [&](std::uint32_t position) -> std::uint64_t {
                const std::uint64_t entryEp = nodes[position].entryEpoch;
                if (entryEp == 0u) return 0u;
                return nodes[position].lastClobber != 0u ? nodes[position].lastClobber : entryEp;
            };
            for (bool changed = true; changed;) {
                changed = false;
                for (std::size_t position = 0; position < n; ++position) {
                    std::uint64_t candidate = position == 0u ? 1u : 0u;
                    const std::uint32_t end = nodes[position].predEnd;
                    for (std::uint32_t e = nodes[position].predBegin; e < end; ++e) {
                        const std::uint64_t incoming = exitEpoch(preds[e]);
                        if (incoming == 0u) continue;
                        if (candidate == 0u) {
                            candidate = incoming;
                        } else if (candidate != incoming) {
                            candidate = static_cast<std::uint64_t>(position) + 2u;
                        }
                    }
                    if (candidate != nodes[position].entryEpoch) {
                        nodes[position].entryEpoch = candidate;
                        changed = true;
                    }
                }
            }
        }
    }

    if (hasRecomputable) {
        AvailableValues available;
        const auto visit = [&](std::uint32_t position) {
            std::uint64_t epoch = nodes[position].entryEpoch;
            std::uint64_t nextClobber = nodes[position].firstClobber;
            for (auto* inst : nodes[position].block->Instructions()) {
                const auto op = inst->Opcode();
                if (hasClobber && ClobbersReadConst(op)) {
                    epoch = nextClobber++;
                    continue;
                }
                if (!Recomputable(op) || inst->HasImmediate() || !inst->HasUses()) continue;
                if (op == IrOpcode::UGreaterThan32) {
                    if (IrValue* predicate = NormalProductNanPredicate(inst)) {
                        inst->ReplaceAllUsesWith(predicate);
                        if (hasMetadataRefs) replacements.Emplace(inst, predicate);
                        ++stats.replacedValues;
                        continue;
                    }
                }
                const std::size_t argCount = inst->ArgumentCount();
                if (argCount > 4u) continue;
                ValueKey key{};
                key.opcode = op;
                key.type = inst->Type();
                key.immMask = 0u;
                key.operandCount = static_cast<std::uint8_t>(argCount);
                key.flags = inst->Flags<std::uint64_t>();
                key.memoryEpoch = op == IrOpcode::ReadConst ? epoch : 0u;
                for (std::size_t index = 0; index < argCount; ++index) {
                    const IrValue* resolved = inst->Argument(index)->Resolve();
                    key.opTypes[index] = static_cast<std::uint32_t>(resolved->Type());
                    if (resolved->Parent() == nullptr && resolved->HasImmediate()) {
                        key.immMask |= static_cast<std::uint8_t>(1u << index);
                        key.opData[index] = resolved->ImmediateU64();
                    } else {
                        key.opData[index] = reinterpret_cast<std::uintptr_t>(resolved);
                    }
                }
                const auto [existing, inserted] = available.TryEmplace(key, inst);
                if (inserted) continue;
                inst->ReplaceAllUsesWith(existing);
                if (hasMetadataRefs) replacements.Emplace(inst, existing);
                ++stats.replacedValues;
            }
        };

        std::vector<std::pair<std::uint32_t, std::uint32_t>> stack;
        stack.reserve(n);
        std::vector<std::size_t> scopes;
        scopes.reserve(n);
        scopes.push_back(available.Size());
        visit(0u);
        stack.emplace_back(0u, nodes[0].childHead);
        while (!stack.empty()) {
            auto& [position, nextChild] = stack.back();
            if (nextChild != None) {
                const std::uint32_t child = nextChild;
                nextChild = nodes[child].childNext;
                scopes.push_back(available.Size());
                visit(child);
                stack.emplace_back(child, nodes[child].childHead);
                continue;
            }
            available.Truncate(scopes.back());
            scopes.pop_back();
            stack.pop_back();
        }
    }

    if (hasMetadataRefs && stats.replacedValues != 0u) {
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
    }
    return stats;
}

}
