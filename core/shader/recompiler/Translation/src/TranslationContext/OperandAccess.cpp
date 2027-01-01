#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "Translation/TranslationContext.hpp"
#include "Recompiler.hpp"
#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>

namespace ShaderRecompiler {

namespace {

DppMoveFlags dppFlags(const RdnaOperand& operand) {
    const auto control = operand.dpp8 ? DppMoveFlags::Lanes8 | operand.dppCtrl : operand.dppCtrl;
    return {control, static_cast<std::uint8_t>(operand.dppRowMask), static_cast<std::uint8_t>(operand.dppBankMask), operand.dppFetchInactive, operand.dppBoundCtrl};
}

const IrValue* constantF32Bits(const IrValue& value) {
    if (value.Opcode() != IrOpcode::BitCastF32U32) return nullptr;
    const IrValue* bits = value.Argument(0);
    return bits->HasImmediate() ? bits : nullptr;
}

bool keepsProductOutOfTinyRange(const IrValue& factor) {
    const IrValue* bits = constantF32Bits(factor);
    if (bits == nullptr) return false;
    const std::uint32_t exponent = (bits->ImmediateU32() >> 23u) & 0xffu;
    return exponent == 0u || exponent >= 127u;
}

bool hasUnitSignificand(const IrValue& factor) {
    const IrValue* bits = constantF32Bits(factor);
    return bits != nullptr && (bits->ImmediateU32() & 0x007fffffu) == 0u;
}

}

const RdnaOperand& TranslationContext::sourceAt(const RdnaInstruction& inst, std::uint32_t index) {
    switch (index) {
        case 0u: return inst.source0;
        case 1u: return inst.source1;
        case 2u: return inst.source2;
        case 3u: return inst.source3;
        default: throw std::runtime_error("TranslationContext::sourceAt decoded source operand index is out of range");
    }
}

RdnaOperand TranslationContext::destinationOperand(const RdnaInstruction& inst) {
    RdnaOperand destination = inst.destination;
    if (destination.kind != RdnaOperandKind::VectorRegister) {
        return destination;
    }
    for (std::uint32_t index = 0u; index < std::min(inst.sourceCount, 3u); index++) {
        const RdnaOperand& source = sourceAt(inst, index);
        if (!source.dpp) {
            continue;
        }
        destination.dpp = true;
        destination.dpp8 = source.dpp8;
        destination.dppCtrl = source.dppCtrl;
        destination.dppRowMask = source.dppRowMask;
        destination.dppBankMask = source.dppBankMask;
        destination.dppFetchInactive = source.dppFetchInactive;
        destination.dppBoundCtrl = source.dppBoundCtrl;
        break;
    }
    return destination;
}

RdnaOperand TranslationContext::accumulatorOperand(const RdnaInstruction& inst) {
    RdnaOperand accumulator = inst.destination;
    accumulator.dpp = false;
    accumulator.absolute = inst.source2.absolute;
    accumulator.negate = inst.source2.negate;
    return accumulator;
}

RdnaOperand TranslationContext::offsetOperand(const RdnaOperand& operand, std::uint32_t offset) {
    if (offset == 0u) {
        return operand;
    }
    RdnaOperand result = plainOperand(operand);
    switch (result.kind) {
        case RdnaOperandKind::ScalarRegister:
        case RdnaOperandKind::VectorRegister: result.reg += offset; break;
        case RdnaOperandKind::VccLo:
            if (offset != 1u) {
                throw std::runtime_error("TranslationContext::offsetOperand special-register operand offset is out of range");
            }
            result.kind = RdnaOperandKind::VccHi;
            break;
        case RdnaOperandKind::ExecLo:
            if (offset != 1u) {
                throw std::runtime_error("TranslationContext::offsetOperand special-register operand offset is out of range");
            }
            result.kind = RdnaOperandKind::ExecHi;
            break;
        case RdnaOperandKind::VccHi:
        case RdnaOperandKind::ExecHi: throw std::runtime_error("TranslationContext::offsetOperand special-register operand offset is out of range");
        default: return operand;
    }
    return result;
}

RdnaOperand TranslationContext::scalarDestinationOperand(const RdnaOperand& operand, std::uint32_t offset) {
    if (operand.kind == RdnaOperandKind::Null) {
        return operand;
    }
    std::uint32_t code = 0u;
    switch (operand.kind) {
        case RdnaOperandKind::ScalarRegister: code = operand.reg; break;
        case RdnaOperandKind::VccLo: code = 106u; break;
        case RdnaOperandKind::VccHi: code = 107u; break;
        default: throw std::runtime_error("TranslationContext::scalarDestinationOperand invalid scalar-memory destination");
    }
    code += offset;
    RdnaOperand result{};
    if (code < NumScalarRegs) {
        result.kind = RdnaOperandKind::ScalarRegister;
        result.reg = code;
    } else {
        switch (code) {
            case 106u: result.kind = RdnaOperandKind::VccLo; break;
            case 107u: result.kind = RdnaOperandKind::VccHi; break;
            default: throw std::runtime_error("TranslationContext::scalarDestinationOperand scalar-memory destination crosses an invalid register");
        }
    }
    return result;
}

RdnaOperand TranslationContext::plainOperand(const RdnaOperand& operand) {
    RdnaOperand result = operand;
    result.sdwaSel = 6u;
    result.sdwaDstUnused = 2u;
    result.omod = 0u;
    result.sdwaSext = false;
    result.opSel = false;
    result.opSelHi = false;
    result.negate = false;
    result.negateHi = false;
    result.absolute = false;
    result.clamp = false;
    result.dppCtrl = 0u;
    result.dppRowMask = 0xfu;
    result.dppBankMask = 0xfu;
    result.explicitSdwaDst = false;
    result.dppFetchInactive = false;
    result.dppBoundCtrl = false;
    result.dpp = false;
    result.dpp8 = false;
    return result;
}

IrU32 TranslationContext::flushF32Denormal(IrU32 bits, std::uint32_t flushBit) {
    if ((f32DenormalFlush & flushBit) == 0u) return bits;
    if (bits.Value().HasImmediate()) {
        const std::uint32_t value = bits.Value().ImmediateU32();
        return (value & 0x7f800000u) == 0u ? IrU32(ir.Constant(value & 0x80000000u)) : bits;
    }
    const IrU1 denormal(ir.IEqual(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7f800000u)), ir.Constant(0u)));
    return IrU32(ir.Select(denormal.Value(), ir.BitwiseAnd(bits.Value(), ir.Constant(0x80000000u)), bits.Value()));
}

IrF32 TranslationContext::flushTinyProduct(IrValue* lhs, IrValue* rhs, IrValue* product, IrValue* addend, bool afterRounding) {
    if ((f32DenormalFlush & 2u) == 0u || ((f32DenormalFlush & 1u) != 0u && (keepsProductOutOfTinyRange(*lhs) || keepsProductOutOfTinyRange(*rhs)))) return IrF32(*product);
    IrValue& lhsBits = ir.BitCastU32(*lhs);
    IrValue& rhsBits = ir.BitCastU32(*rhs);
    const std::uint32_t roundMode = floatMode.has_value() ? floatMode->floatMode & 3u : 0u;
    const auto zeroAddend = [&](IrValue* tiny) -> IrValue* {
        if (addend == nullptr) return tiny;
        return &ir.LogicalAnd(*tiny, ir.IEqual(ir.BitwiseAnd(ir.BitCastU32(*addend), ir.Constant(0x7fffffffu)), ir.Constant(0u)));
    };
    if (afterRounding && roundMode == 0u) {
        IrValue& scaledLhs = ir.Emit(IrOpcode::FPMul32, IrType::F32, {lhs, &ir.ConstantF32(0x1p64f)});
        IrValue& scaled = ir.BitwiseAnd(ir.BitCastU32(ir.Emit(IrOpcode::FPMul32, IrType::F32, {&scaledLhs, rhs})), ir.Constant(0x7fffffffu));
        IrValue* tiny = zeroAddend(&ir.ULessThan(ir.ISub(scaled, ir.Constant(1u)), ir.Constant(0x207fffffu)));
        IrValue& sign = ir.BitwiseAnd(ir.BitwiseXor(lhsBits, rhsBits), ir.Constant(0x80000000u));
        IrValue* boundaryBits = &ir.BitwiseOr(sign, ir.Constant(0x00800000u));
        IrValue* boundary = &ir.IEqual(scaled, ir.Constant(0x20800000u));
        if (addend != nullptr) {
            IrValue& scaledSum = ir.BitCastU32(ir.Emit(IrOpcode::FPFma32, IrType::F32, {&scaledLhs, rhs, &ir.Emit(IrOpcode::FPMul32, IrType::F32, {addend, &ir.ConstantF32(0x1p64f)})}));
            boundaryBits = &ir.BitwiseOr(ir.BitwiseAnd(scaledSum, ir.Constant(0x80000000u)), ir.Constant(0x00800000u));
            boundary = &ir.IEqual(ir.BitwiseAnd(scaledSum, ir.Constant(0x7fffffffu)), ir.Constant(0x20800000u));
        }
        IrValue& flushed = ir.Emit(IrOpcode::SelectF32, IrType::F32, {tiny, &ir.BitCastF32(sign), product});
        return IrF32(ir.Emit(IrOpcode::SelectF32, IrType::F32, {boundary, &ir.BitCastF32(*boundaryBits), &flushed}));
    }
    const bool keepsInputs = (f32DenormalFlush & 1u) == 0u;
    const auto subnormalShift = [&](IrValue& bits) -> IrValue& {
        return ir.ISub(ir.Constant(23u), ir.Emit(IrOpcode::FindUMsb32, IrType::U32, {&ir.BitwiseAnd(bits, ir.Constant(0x007fffffu))}));
    };
    const auto exponent = [&](IrValue& bits) -> IrValue& {
        IrValue& biased = ir.Emit(IrOpcode::BitFieldUExtract, IrType::U32, {&bits, &ir.Constant(23u), &ir.Constant(8u)});
        if (!keepsInputs) return biased;
        return ir.Select(ir.IEqual(biased, ir.Constant(0u)), ir.ISub(ir.Constant(1u), subnormalShift(bits)), biased);
    };
    const auto significand = [&](IrValue& bits) -> IrValue& {
        IrValue& fraction = ir.BitwiseAnd(bits, ir.Constant(0x007fffffu));
        IrValue& normal = ir.BitwiseOr(fraction, ir.Constant(0x00800000u));
        if (!keepsInputs) return normal;
        return ir.Select(ir.IEqual(ir.BitwiseAnd(bits, ir.Constant(0x7f800000u)), ir.Constant(0u)), ir.ShiftLeftLogical(fraction, subnormalShift(bits)), normal);
    };
    IrValue& lhsExponent = exponent(lhsBits);
    IrValue& rhsExponent = exponent(rhsBits);
    const auto finiteNonZeroOf = [&](IrValue& bits, IrValue& value) -> IrValue& {
        if (!keepsInputs) return ir.LogicalAnd(ir.INotEqual(value, ir.Constant(0u)), ir.INotEqual(value, ir.Constant(0xffu)));
        IrValue& magnitude = ir.BitwiseAnd(bits, ir.Constant(0x7fffffffu));
        return ir.LogicalAnd(ir.INotEqual(magnitude, ir.Constant(0u)), ir.ULessThan(magnitude, ir.Constant(0x7f800000u)));
    };
    IrValue* carry = &ir.Constant(0u);
    IrValue* roundsUp = nullptr;
    if (!hasUnitSignificand(*lhs) && !hasUnitSignificand(*rhs)) {
        IrValue& lhsSignificand = significand(lhsBits);
        IrValue& rhsSignificand = significand(rhsBits);
        IrValue& high = ir.Emit(IrOpcode::UMulHi, IrType::U32, {&lhsSignificand, &rhsSignificand});
        carry = &ir.Select(ir.UGreaterThan(high, ir.Constant(0x7fffu)), ir.Constant(1u), ir.Constant(0u));
        if (afterRounding && roundMode != 3u) roundsUp = &ir.LogicalAnd(ir.IEqual(high, ir.Constant(0x7fffu)), ir.UGreaterThan(ir.IMul(lhsSignificand, rhsSignificand), ir.Constant(0xff800000u)));
    }
    IrValue& exponentSum = ir.IAdd(ir.IAdd(lhsExponent, rhsExponent), *carry);
    IrValue& belowNormal = keepsInputs ? ir.Emit(IrOpcode::SLessThan32, IrType::U1, {&exponentSum, &ir.Constant(128u)}) : ir.ULessThan(exponentSum, ir.Constant(128u));
    IrValue* tiny = zeroAddend(&ir.LogicalAnd(ir.LogicalAnd(finiteNonZeroOf(lhsBits, lhsExponent), finiteNonZeroOf(rhsBits, rhsExponent)), belowNormal));
    IrValue& sign = ir.BitwiseAnd(ir.BitwiseXor(lhsBits, rhsBits), ir.Constant(0x80000000u));
    IrValue* rounded = &sign;
    if (roundsUp != nullptr) {
        roundsUp = &ir.LogicalAnd(ir.IEqual(exponentSum, ir.Constant(127u)), *roundsUp);
        roundsUp = &ir.LogicalAnd(*roundsUp, ir.IEqual(sign, ir.Constant(roundMode == 1u ? 0u : 0x80000000u)));
        rounded = &ir.Select(*roundsUp, ir.BitwiseOr(sign, ir.Constant(0x00800000u)), sign);
    }
    return IrF32(ir.Emit(IrOpcode::SelectF32, IrType::F32, {tiny, &ir.BitCastF32(*rounded), product}));
}

IrValue* TranslationContext::readOperand(const RdnaOperand& operand, IrType type) {
    if (type == IrType::U16) {
        return &ir.Emit(IrOpcode::ConvertU16U32, IrType::U16, {&applyBitSourceModifiers(operand, readRawU32(operand)).Value()});
    }
    if (type == IrType::F16) {
        const IrU16 bits(ir.Emit(IrOpcode::ConvertU16U32, IrType::U16, {&readF16SourceBits(operand).Value()}));
        return &ir.Emit(IrOpcode::BitCastF16U16, IrType::F16, {&bits.Value()});
    }
    if (type == IrType::U1) {
        switch (operand.kind) {
            case RdnaOperandKind::Scc: return &ir.GetScc();
            case RdnaOperandKind::ExecLo:
            case RdnaOperandKind::ExecHi: return &ir.GetExec();
            case RdnaOperandKind::VccLo:
            case RdnaOperandKind::VccHi: return &ir.GetVcc();
            case RdnaOperandKind::VccZ: return &ir.LogicalNot(ir.GetVcc());
            case RdnaOperandKind::ExecZ: return &ir.LogicalNot(ir.GetExec());
            default: break;
        }
        return &ir.INotEqual(readRawU32(operand).Value(), ir.Constant(0u));
    }
    if (type == IrType::U64) {
        const std::array<IrU32, 2> pair = readU32Pair(operand);
        return &ir.ConstructU64(pair[0].Value(), pair[1].Value());
    }
    if (type == IrType::U32x2) {
        const std::array<IrU32, 2> pair = readU32Pair(operand);
        return &ir.Emit(IrOpcode::CompositeConstructU32x2, IrType::U32x2, {&pair[0].Value(), &pair[1].Value()});
    }
    if (type == IrType::U32x3) {
        return &ir.Emit(IrOpcode::CompositeConstructU32x3, IrType::U32x3, {&readU32(operand).Value(), &readU32(offsetOperand(operand, 1u)).Value(), &readU32(offsetOperand(operand, 2u)).Value()});
    }
    if (type == IrType::U32x4) {
        return &ir.Emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&readU32(operand).Value(), &readU32(offsetOperand(operand, 1u)).Value(), &readU32(offsetOperand(operand, 2u)).Value(), &readU32(offsetOperand(operand, 3u)).Value()});
    }
    IrU32 bits = applyBitSourceModifiers(operand, readRawU32(operand));
    if (bits.Value().HasImmediate()) {
        const std::uint32_t value = bits.Value().ImmediateU32();
        const std::uint32_t magnitude = operand.absolute ? value & 0x7fffffffu : value;
        bits = IrU32(ir.Constant(operand.negate ? magnitude ^ 0x80000000u : magnitude));
    } else {
        if (operand.absolute) {
            bits = IrU32(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffffffu)));
        }
        if (operand.negate) {
            bits = IrU32(ir.BitwiseXor(bits.Value(), ir.Constant(0x80000000u)));
        }
    }
    if (TypesOverlap(type, IrType::F32) && !TypesOverlap(type, IrType::U32)) {
        return &ir.BitCastF32(flushF32Denormal(bits).Value());
    }
    if (!TypesOverlap(type, IrType::U32)) {
        throw std::runtime_error("TranslationContext::readOperand requested unsupported operand type");
    }
    return &bits.Value();
}

void TranslationContext::writeOperand(const RdnaOperand& operand, IrValue* value) {
    if (operand.kind == RdnaOperandKind::Null) {
        return;
    }
    IrType type = value->Type();
    if (type == IrType::Void) {
        return;
    }
    if (type == IrType::F32) {
        if ((f32DenormalFlush & 2u) != 0u) value = &ir.BitCastF32(flushF32Denormal(IrU32(ir.BitCastU32(*value)), 2u).Value());
        value = &applyF32ResultModifiers(operand, IrF32(*value)).Value();
        type = IrType::F32;
    }
    if (type == IrType::Opaque) {
        throw std::runtime_error("TranslationContext::writeOperand opcode produced an untyped value");
    }
    if (type == IrType::U1) {
        switch (operand.kind) {
            case RdnaOperandKind::Scc: ir.SetScc(*value); return;
            case RdnaOperandKind::ExecLo:
            case RdnaOperandKind::ExecHi: {
                const std::array<IrU32, 2> mask = ballotMask(IrU1(*value));
                ir.SetExec(*value);
                ir.SetExecLo(mask[0].Value());
                ir.SetExecHi(mask[1].Value());
                return;
            }
            case RdnaOperandKind::VccLo:
            case RdnaOperandKind::VccHi: {
                const std::array<IrU32, 2> mask = ballotMask(IrU1(*value));
                ir.SetVcc(*value);
                ir.SetVccLo(mask[0].Value());
                ir.SetVccHi(mask[1].Value());
                return;
            }
            default:
                writeRawU32(operand, IrU32(ir.Select(*value, ir.Constant(1u), ir.Constant(0u))));
                return;
        }
    }
    if (type == IrType::U16) {
        write16Bits(operand, IrU32(ir.Emit(IrOpcode::ConvertU32U16, IrType::U32, {value})));
        return;
    }
    if (type == IrType::F16) {
        const IrU16 bits(ir.Emit(IrOpcode::BitCastU16F16, IrType::U16, {value}));
        write16Bits(operand, IrU32(ir.Emit(IrOpcode::ConvertU32U16, IrType::U32, {&bits.Value()})));
        return;
    }
    if (type == IrType::U64 || type == IrType::U32x2) {
        writeU32Pair(operand, {IrU32(ir.CompositeExtract(*value, 0u)), IrU32(ir.CompositeExtract(*value, 1u))});
        return;
    }
    if (type == IrType::F32) {
        writeRawU32(operand, IrU32(ir.BitCastU32(*value)));
        return;
    }
    if (type == IrType::U32x3) {
        writeRawU32(operand, IrU32(ir.CompositeExtract(*value, 0u)));
        writeRawU32(offsetOperand(operand, 1u), IrU32(ir.CompositeExtract(*value, 1u)));
        writeRawU32(offsetOperand(operand, 2u), IrU32(ir.CompositeExtract(*value, 2u)));
        return;
    }
    if (type == IrType::U32x4) {
        writeRawU32(operand, IrU32(ir.CompositeExtract(*value, 0u)));
        writeRawU32(offsetOperand(operand, 1u), IrU32(ir.CompositeExtract(*value, 1u)));
        writeRawU32(offsetOperand(operand, 2u), IrU32(ir.CompositeExtract(*value, 2u)));
        writeRawU32(offsetOperand(operand, 3u), IrU32(ir.CompositeExtract(*value, 3u)));
        return;
    }
    if (type != IrType::U32) {
        throw std::runtime_error("TranslationContext::writeOperand unsupported result type");
    }
    writeRawU32(operand, IrU32(*value));
}

IrU32 TranslationContext::applyBitSourceModifiers(const RdnaOperand& operand, IrU32 value) {
    if (operand.dpp) {
        const auto flags = dppFlags(operand);
        value = IrU32(ir.Emit(IrOpcode::DppMoveU32, IrType::U32, {&value.Value(), &ir.GetExec()}, flags));
    }
    if (operand.sdwaSel != 6u) {
        std::uint32_t offset = 0u;
        std::uint32_t width = 0u;
        if (operand.sdwaSel <= 3u) {
            offset = operand.sdwaSel * 8u;
            width = 8u;
        } else if (operand.sdwaSel == 4u || operand.sdwaSel == 5u) {
            offset = operand.sdwaSel == 5u ? 16u : 0u;
            width = 16u;
        } else {
            throw std::runtime_error("TranslationContext::applyBitSourceModifiers invalid SDWA source selector");
        }
        const IrOpcode opcode = operand.sdwaSext ? IrOpcode::BitFieldSExtract : IrOpcode::BitFieldUExtract;
        value = IrU32(ir.Emit(opcode, IrType::U32, {&value.Value(), &ir.Constant(offset), &ir.Constant(width)}));
    }
    return value;
}

bool TranslationContext::outputModifierApplies(std::uint32_t denormalShift) const {
    if (((rounding.unknown >> denormalShift) & 2u) != 0u) {
        throw std::runtime_error("output modifier on a result whose MODE denormal bits differ between the paths reaching it or were written from an SGPR: not implemented");
    }
    const std::uint32_t mode = floatMode.has_value() ? floatMode->floatMode : 0xc0u;
    return !ieeeMode && ((mode >> denormalShift) & 2u) == 0u;
}

IrU32 TranslationContext::quietNan32(IrU32 bits) {
    return ieeeMode ? IrU32(ir.BitwiseOr(bits.Value(), ir.Constant(0x00400000u))) : bits;
}

IrValue* TranslationContext::nanResultF32(std::initializer_list<IrValue*> sources, IrValue* result, IrValue* invalidProduct, bool multiplication) {
    if (!ExactF32Arithmetic()) return result;
    if (nanFast) {
        noteNan(ir.Emit(IrOpcode::FPIsNan32, IrType::U1, {result}), *result, NanCheckWord);
        return result;
    }
    ++program.Metadata().nanSpeculationRepairedOps;
    const bool normalFactor = multiplication && std::any_of(sources.begin(), sources.end(), [](const IrValue* source) {
        const IrValue* constant = constantF32Bits(*source);
        if (constant == nullptr) return false;
        const std::uint32_t exponent = (constant->ImmediateU32() >> 23u) & 0xffu;
        return exponent != 0u && exponent != 0xffu;
    });
    if (!normalFactor) {
        std::array<IrValue*, 3> operands{};
        std::uint32_t count = 0u;
        for (IrValue* source : sources) operands.at(count++) = source;
        for (auto index = count; index < operands.size(); ++index) operands[index] = operands[0];
        const std::uint32_t flags = (ieeeMode ? 1u : 0u) | (count << 1u);
        IrValue& invalid = invalidProduct != nullptr && count == 3u ? *invalidProduct : ir.ConstantBool(false);
        return &ir.Emit(IrOpcode::NanPropagateF32, IrType::F32, {result, &ir.Constant(flags), &invalid, operands[0], operands[1], operands[2]});
    }
    if (!inlineNanRepairs) {
        const auto isNan = [&](IrValue& value) -> IrValue& { return ir.Emit(IrOpcode::FPIsNan32, IrType::U1, {&value}); };
        IrValue* candidate = nullptr;
        for (auto source = sources.end(); source != sources.begin();) {
            --source;
            IrValue& sourceBits = ir.BitCastU32(**source);
            if (candidate == nullptr) {
                candidate = invalidProduct != nullptr && sources.size() == 3u ? &ir.Select(*invalidProduct, ir.Constant(0u), sourceBits) : &sourceBits;
                continue;
            }
            candidate = &ir.Select(isNan(**source), sourceBits, *candidate);
        }
        IrValue& fallback = ir.BitCastU32(*result);
        return &ir.BitCastF32(ir.Select(isNan(ir.BitCastF32(*candidate)), quietNan32(IrU32(*candidate)).Value(), fallback));
    }
    std::array<IrValue*, 3> operands{};
    std::uint32_t count = 0u;
    for (IrValue* source : sources) {
        const IrValue* constant = constantF32Bits(*source);
        if (constant != nullptr && (constant->ImmediateU32() & 0x7fffffffu) <= 0x7f800000u) continue;
        operands.at(count++) = source;
    }
    if (count == 0u) return result;
    for (auto index = count; index < operands.size(); ++index) operands[index] = operands[0];
    const std::uint32_t flags = (ieeeMode ? 1u : 0u) | (count << 1u) | 0x8u;
    return &ir.Emit(IrOpcode::NanPropagateF32, IrType::F32, {result, &ir.Constant(flags), &ir.ConstantBool(false), operands[0], operands[1], operands[2]});
}

IrValue* TranslationContext::propagatedNanResultF32(std::initializer_list<IrValue*> sources, IrValue* result) {
    if (!ExactF32Arithmetic()) return result;
    if (nanFast) {
        noteNan(ir.Emit(IrOpcode::FPIsNan32, IrType::U1, {result}), *result, NanCheckWord);
        return result;
    }
    ++program.Metadata().nanSpeculationRepairedOps;
    if (!inlineNanRepairs) {
        const auto isNan = [&](IrValue& bits) -> IrValue& { return ir.UGreaterThan(ir.BitwiseAnd(bits, ir.Constant(0x7fffffffu)), ir.Constant(0x7f800000u)); };
        IrValue* nan = &ir.Constant(0xffc00000u);
        for (auto source = sources.end(); source != sources.begin();) {
            --source;
            IrValue& sourceBits = ir.BitCastU32(**source);
            nan = &ir.Select(isNan(sourceBits), quietNan32(IrU32(sourceBits)).Value(), *nan);
        }
        IrValue& bits = ir.BitCastU32(*result);
        return &ir.BitCastF32(ir.Select(isNan(bits), *nan, bits));
    }
    bool anyFinite = false;
    std::array<IrValue*, 3> kept{};
    std::uint32_t count = 0u;
    for (IrValue* source : sources) {
        const IrValue* constant = constantF32Bits(*source);
        const bool isConst = constant != nullptr;
        const bool isFinite = isConst && (constant->ImmediateU32() & 0x7f800000u) != 0x7f800000u;
        const bool isNan = isConst && (constant->ImmediateU32() & 0x7fffffffu) > 0x7f800000u;
        if (isFinite) anyFinite = true;
        if (!isConst || isNan) kept.at(count++) = source;
    }
    if (anyFinite) {
        if (count == 0u) return result;
        for (auto index = count; index < kept.size(); ++index) kept[index] = kept[0];
        const std::uint32_t flags = (ieeeMode ? 1u : 0u) | (count << 1u) | 0x8u;
        return &ir.Emit(IrOpcode::NanPropagateF32, IrType::F32, {result, &ir.Constant(flags), &ir.ConstantBool(false), kept[0], kept[1], kept[2]});
    }
    std::array<IrValue*, 3> operands{};
    std::uint32_t total = 0u;
    for (IrValue* source : sources) operands.at(total++) = source;
    for (auto index = total; index < operands.size(); ++index) operands[index] = operands[0];
    const std::uint32_t flags = (ieeeMode ? 1u : 0u) | (total << 1u);
    return &ir.Emit(IrOpcode::NanPropagateF32, IrType::F32, {result, &ir.Constant(flags), &ir.ConstantBool(false), operands[0], operands[1], operands[2]});
}

IrValue& TranslationContext::invalidProductF32(IrValue* lhs, IrValue* rhs, bool flushInputs) {
    IrValue& lhsMagnitude = ir.BitwiseAnd(ir.BitCastU32(*lhs), ir.Constant(0x7fffffffu));
    IrValue& rhsMagnitude = ir.BitwiseAnd(ir.BitCastU32(*rhs), ir.Constant(0x7fffffffu));
    const auto zero = [&](IrValue& magnitude) -> IrValue& { return flushInputs || (f32DenormalFlush & 4u) != 0u ? ir.ULessThan(magnitude, ir.Constant(0x00800000u)) : ir.IEqual(magnitude, ir.Constant(0u)); };
    const auto infZero = [&](IrValue& inf, IrValue& factor) -> IrValue& { return ir.LogicalAnd(ir.IEqual(inf, ir.Constant(0x7f800000u)), zero(factor)); };
    return ir.LogicalOr(infZero(lhsMagnitude, rhsMagnitude), infZero(rhsMagnitude, lhsMagnitude));
}

IrValue& TranslationContext::invalidOperationF32(std::initializer_list<IrValue*> sources, IrValue& invalidProduct) {
    IrValue* noNan = &ir.ConstantBool(true);
    for (IrValue* source : sources) {
        IrValue& nan = ir.UGreaterThan(ir.BitwiseAnd(ir.BitCastU32(*source), ir.Constant(0x7fffffffu)), ir.Constant(0x7f800000u));
        noNan = &ir.LogicalAnd(*noNan, ir.LogicalNot(nan));
    }
    return ir.LogicalOr(invalidProduct, *noNan);
}

void TranslationContext::noteNan(IrValue& condition, IrValue& value, std::uint8_t lanes) {
    ++program.Metadata().nanSpeculationFastOps;
    IrValue& active = ir.LogicalAnd(ir.GetExec(), condition);
    nanSeen = nanSeen == nullptr ? &active : &ir.LogicalOr(*nanSeen, active);
    program.Metadata().nanSpeculationChecks.push_back({&condition, &value, lanes, nanRegion, program.Metadata().execWrites});
}

IrU1 TranslationContext::anyHalfNan(IrU32 word) {
    IrValue& carried = ir.IAdd(ir.BitwiseAnd(word.Value(), ir.Constant(0x7fff7fffu)), ir.Constant(0x03ff03ffu));
    return IrU1(ir.INotEqual(ir.BitwiseAnd(carried, ir.Constant(0x80008000u)), ir.Constant(0u)));
}

IrValue& TranslationContext::WaveAny(IrValue& flag) {
    const auto mask = ballotMask(IrU1(flag));
    return ir.INotEqual(ir.BitwiseOr(mask[0].Value(), mask[1].Value()), ir.Constant(0u));
}

IrU32 TranslationContext::quietNan16(IrU32 bits) {
    return ieeeMode ? IrU32(ir.BitwiseOr(bits.Value(), ir.Constant(0x0200u))) : bits;
}

IrU32 TranslationContext::nanResultF16(IrU32 result, std::initializer_list<IrU32> sources) {
    const auto isNan = [&](const IrU32& bits) { return IrU1(ir.UGreaterThan(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffu)), ir.Constant(0x7c00u))); };
    if (nanFast) {
        noteNan(isNan(result).Value(), result.Value(), NanCheckLowHalf);
        return result;
    }
    ++program.Metadata().nanSpeculationRepairedOps;
    IrU32 nan(ir.Constant(0xfe00u));
    for (auto index = sources.size(); index-- > 0u;) {
        const IrU32& source = sources.begin()[index];
        nan = IrU32(ir.Select(isNan(source).Value(), quietNan16(source).Value(), nan.Value()));
    }
    return IrU32(ir.Select(isNan(result).Value(), nan.Value(), result.Value()));
}

std::array<IrU32, 2> TranslationContext::quietNan64(const std::array<IrU32, 2>& bits) {
    return ieeeMode ? std::array<IrU32, 2>{bits[0], IrU32(ir.BitwiseOr(bits[1].Value(), ir.Constant(0x00080000u)))} : bits;
}

IrValue& TranslationContext::f32OverflowBits(IrValue& sign) {
    if ((rounding.unknown & ModeRound32Bits) != 0u) {
        throw std::runtime_error("f32 overflow with unknown MODE rounding bits is not implemented");
    }
    const auto roundMode = rounding.value & ModeRound32Bits;
    if (roundMode == 1u) return ir.Select(ir.IEqual(sign, ir.Constant(0u)), ir.Constant(0x7f800000u), ir.Constant(0xff7fffffu));
    if (roundMode == 2u) return ir.Select(ir.IEqual(sign, ir.Constant(0u)), ir.Constant(0x7f7fffffu), ir.Constant(0xff800000u));
    return ir.BitwiseOr(sign, ir.Constant(roundMode == 3u ? 0x7f7fffffu : 0x7f800000u));
}

IrF32 TranslationContext::scaleF32Result(std::uint32_t omod, IrF32 value, bool followsRoundMode) {
    IrValue& bits = ir.BitCastU32(value.Value());
    IrValue& magnitude = ir.BitwiseAnd(bits, ir.Constant(0x7fffffffu));
    IrValue& sign = ir.BitwiseAnd(bits, ir.Constant(0x80000000u));
    IrValue* result = nullptr;
    if (omod == 3u) {
        result = &ir.Select(ir.ULessThan(magnitude, ir.Constant(0x01000000u)), sign, ir.ISub(bits, ir.Constant(0x00800000u)));
    } else {
        const std::uint32_t exponentStep = omod == 1u ? 0x00800000u : 0x01000000u;
        result = &ir.Select(ir.ULessThan(magnitude, ir.Constant(0x7f800000u - exponentStep)), ir.IAdd(bits, ir.Constant(exponentStep)), followsRoundMode ? f32OverflowBits(sign) : ir.BitwiseOr(sign, ir.Constant(0x7f800000u)));
    }
    result = &ir.Select(ir.ULessThan(magnitude, ir.Constant(0x00800000u)), ir.Constant(0u), *result);
    result = &ir.Select(ir.UGreaterThan(magnitude, ir.Constant(0x7f7fffffu)), bits, *result);
    return IrF32(ir.BitCastF32(*result));
}

IrF32 TranslationContext::applyF32ResultModifiers(const RdnaOperand& operand, IrF32 value) {
    if (operand.omod != 0u && outputModifierApplies(4u)) {
        value = scaleF32Result(operand.omod, value, true);
    }
    if (operand.clamp) {
        const IrF32 saturated(ir.Emit(IrOpcode::FPSaturate32, IrType::F32, {&value.Value()}));
        value = dx10Clamp() ? saturated : selectF32(IrU1(ir.Emit(IrOpcode::FPIsNan32, IrType::U1, {&value.Value()})), value, saturated);
    }
    return value;
}

IrU32 TranslationContext::scaleF16Bits(std::uint32_t omod, IrU32 bits, bool followsRoundMode) {
    IrValue& raw = bits.Value();
    IrValue& magnitude = ir.BitwiseAnd(raw, ir.Constant(0x7fffu));
    IrValue& sign = ir.BitwiseAnd(raw, ir.Constant(0x8000u));
    IrValue* result = nullptr;
    if (omod == 3u) {
        result = &ir.Select(ir.ULessThan(magnitude, ir.Constant(0x0800u)), sign, ir.ISub(raw, ir.Constant(0x0400u)));
    } else {
        const std::uint32_t exponentStep = omod == 1u ? 0x0400u : 0x0800u;
        const std::uint32_t rounding = followsRoundMode && floatMode.has_value() ? (floatMode->floatMode >> 2u) & 3u : 0u;
        IrValue* overflow = &ir.Constant(fp16Overflow() || rounding == 3u ? 0x7bffu : 0x7c00u);
        if (!fp16Overflow() && (rounding == 1u || rounding == 2u)) overflow = &ir.Select(ir.IEqual(sign, ir.Constant(rounding == 1u ? 0u : 0x8000u)), ir.Constant(0x7c00u), ir.Constant(0x7bffu));
        result = &ir.Select(ir.ULessThan(magnitude, ir.Constant(0x7c00u - exponentStep)), ir.IAdd(raw, ir.Constant(exponentStep)), ir.BitwiseOr(sign, *overflow));
    }
    result = &ir.Select(ir.ULessThan(magnitude, ir.Constant(0x0400u)), ir.Constant(0u), *result);
    result = &ir.Select(ir.UGreaterThan(magnitude, ir.Constant(0x7bffu)), raw, *result);
    return IrU32(*result);
}

IrF32 TranslationContext::clampF16Overflow(IrF32 value, std::initializer_list<IrValue*> sources) {
    if (!fp16Overflow()) {
        return value;
    }
    const IrU32 bits(ir.BitCastU32(value.Value()));
    const IrU32 magnitude(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffffffu)));
    IrU1 overflow(ir.LogicalAnd(ir.LogicalNot(ir.ULessThan(magnitude.Value(), ir.Constant(0x477ff000u))), ir.ULessThan(magnitude.Value(), ir.Constant(0x7f800001u))));
    for (IrValue* source : sources) {
        const IrU1 infinite(ir.IEqual(ir.BitwiseAnd(ir.BitCastU32(*source), ir.Constant(0x7fffffffu)), ir.Constant(0x7f800000u)));
        overflow = IrU1(ir.LogicalAnd(overflow.Value(), ir.LogicalNot(infinite.Value())));
    }
    const IrU32 largest(ir.BitwiseOr(ir.BitwiseAnd(bits.Value(), ir.Constant(0x80000000u)), ir.Constant(0x477fe000u)));
    return IrF32(ir.BitCastF32(ir.Select(overflow.Value(), largest.Value(), bits.Value())));
}

IrU32 TranslationContext::clampF16Bits(const RdnaOperand& operand, IrU32 bits, bool followsRoundMode) {
    if (operand.omod != 0u && outputModifierApplies(6u)) {
        bits = scaleF16Bits(operand.omod, bits, followsRoundMode);
    }
    if (!operand.clamp) {
        return bits;
    }
    const IrU32 magnitude(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffu)));
    const IrU1 zero(ir.LogicalOr(ir.UGreaterThan(bits.Value(), ir.Constant(0x7fffu)), ir.UGreaterThan(magnitude.Value(), ir.Constant(0x7c00u))));
    const IrU32 limited(ir.Select(ir.UGreaterThan(magnitude.Value(), ir.Constant(0x3c00u)), ir.Constant(0x3c00u), bits.Value()));
    const IrU32 clamped(ir.Select(zero.Value(), ir.Constant(0u), limited.Value()));
    return dx10Clamp() ? clamped : IrU32(ir.Select(ir.UGreaterThan(magnitude.Value(), ir.Constant(0x7c00u)), bits.Value(), clamped.Value()));
}

IrU32 TranslationContext::readScalarCode(std::uint32_t code) {
    if (code < NumScalarRegs) {
        return IrU32(ir.GetScalarReg(static_cast<ScalarReg>(code)));
    }
    switch (code) {
        case 106u: return IrU32(ir.GetVccLo());
        case 107u: return IrU32(ir.GetVccHi());
        case 124u: return IrU32(ir.GetM0());
        case 126u:
        case 127u: {
            const std::array<IrU32, 2> mask = ballotMask(IrU1(ir.GetExec()));
            return mask[code - 126u];
        }
        case 235u:
        case 236u:
        case 237u:
        case 238u: return readRawU32(DecodeRdnaScalarSource(code, 0u));
        default: return IrU32(ir.Constant(0u));
    }
}

IrU32 TranslationContext::readRawU32(const RdnaOperand& operand) {
    switch (operand.kind) {
        case RdnaOperandKind::LiteralConstant:
        case RdnaOperandKind::IntegerInlineConstant:
        case RdnaOperandKind::FloatInlineConstant: return IrU32(ir.Constant(operand.value));
        case RdnaOperandKind::Null:
        case RdnaOperandKind::PopsExitingWaveId: return IrU32(ir.Constant(0u));
        case RdnaOperandKind::ScalarRegister: return IrU32(ir.GetScalarReg(static_cast<ScalarReg>(operand.reg)));
        case RdnaOperandKind::VectorRegister:
            vectorsRead.set(operand.reg & 0xffu);
            return IrU32(ir.GetVectorReg(static_cast<VectorReg>(operand.reg)));
        case RdnaOperandKind::VccLo: return IrU32(ir.GetVccLo());
        case RdnaOperandKind::VccHi: return IrU32(ir.GetVccHi());
        case RdnaOperandKind::M0: return IrU32(ir.GetM0());
        case RdnaOperandKind::ExecLo: return hostExecWord(0u);
        case RdnaOperandKind::ExecHi: return hostExecWord(1u);
        case RdnaOperandKind::Scc: return IrU32(ir.Select(ir.GetScc(), ir.Constant(1u), ir.Constant(0u)));
        case RdnaOperandKind::VccZ:
        case RdnaOperandKind::ExecZ: {
            const bool vcc = operand.kind == RdnaOperandKind::VccZ;
            IrU32 mask(vcc ? IrU32(ir.GetVccLo()) : hostExecWord(0u));
            if (program.WaveSize() == 64u) {
                mask = IrU32(ir.BitwiseOr(mask.Value(), vcc ? ir.GetVccHi() : hostExecWord(1u).Value()));
            }
            const IrU32 zero(ir.Constant(0u));
            return IrU32(ir.Select(ir.IEqual(mask.Value(), zero.Value()), ir.Constant(1u), zero.Value()));
        }
        case RdnaOperandKind::SrcSharedBase:
        case RdnaOperandKind::SrcSharedLimit:
        case RdnaOperandKind::SrcPrivateBase:
        case RdnaOperandKind::SrcPrivateLimit: return IrU32(ir.Constant(static_cast<std::uint32_t>(RdnaApertureSourceValue(operand))));
        default: throw std::runtime_error("TranslationContext::readRawU32 invalid decoded operand used as a raw U32 source");
    }
}

IrU32 TranslationContext::shareVectorWrite(const RdnaOperand& operand, IrU32 merged, IrU32 written, bool readByInstruction) {
    const auto at = " at pc " + std::to_string(currentProgramCounter);
    const auto name = "wave-shared VGPR v" + std::to_string(operand.reg);
    if (currentInstruction == nullptr) throw std::runtime_error("a write to " + name + " outside an instruction is not modeled");
    switch (currentInstruction->family) {
        case RdnaInstructionFamily::VOP1:
        case RdnaInstructionFamily::VOP2:
        case RdnaInstructionFamily::VOP3:
        case RdnaInstructionFamily::VOP3P:
            if (readByInstruction || relativeVectorRead) throw std::runtime_error("a VALU instruction that reads and writes " + name + at + " is not modeled");
            break;
        default:
            if (!execLowInactive && !execHighInactive) throw std::runtime_error("a non-VALU write to " + name + at + " while both halves of EXEC may be active is not modeled");
            break;
    }
    IrValue& partnerValue = ir.Emit(IrOpcode::HalfSwapU32, IrType::U32, {&merged.Value()});
    IrValue& partnerWritten = ir.Emit(IrOpcode::HalfSwapU32, IrType::U32, {&written.Value()});
    IrValue& low = ir.ULessThan(ir.Emit(IrOpcode::LaneId, IrType::U32, {}), ir.Constant(32u));
    IrValue& ownWritten = ir.INotEqual(written.Value(), ir.Constant(0u));
    IrValue& partnerWrote = ir.INotEqual(partnerWritten, ir.Constant(0u));
    IrValue& takePartner = ir.LogicalAnd(partnerWrote, ir.LogicalOr(low, ir.LogicalNot(ownWritten)));
    return IrU32(ir.Select(takePartner, partnerValue, merged.Value()));
}

void TranslationContext::trackInactiveExecHalves(const RdnaInstruction& inst) {
    const auto keep = [&] {
        switch (inst.family) {
            case RdnaInstructionFamily::VOP1:
            case RdnaInstructionFamily::VOP2:
            case RdnaInstructionFamily::VOP3:
            case RdnaInstructionFamily::VOP3P:
                return inst.destination.kind == RdnaOperandKind::VectorRegister;
            case RdnaInstructionFamily::DS:
            case RdnaInstructionFamily::MUBUF:
            case RdnaInstructionFamily::MTBUF:
            case RdnaInstructionFamily::FLAT:
            case RdnaInstructionFamily::SMEM:
                return true;
            case RdnaInstructionFamily::SOPP:
                return inst.op == RdnaOpcode::SWaitcnt || inst.op == RdnaOpcode::SNop || inst.op == RdnaOpcode::SClause || inst.op == RdnaOpcode::SWaitcntDepctr;
            default:
                return false;
        }
    };
    if (keep()) return;
    const bool execLow = inst.destination.kind == RdnaOperandKind::ExecLo;
    const bool execHigh = inst.destination.kind == RdnaOperandKind::ExecHi;
    const auto integer = [](const RdnaOperand& operand) { return operand.kind == RdnaOperandKind::IntegerInlineConstant || operand.kind == RdnaOperandKind::LiteralConstant; };
    if (inst.op == RdnaOpcode::SMovB32 && (execLow || execHigh) && integer(inst.source0)) {
        (execLow ? execLowInactive : execHighInactive) = inst.source0.value == 0u;
        return;
    }
    if (inst.op == RdnaOpcode::SMovB64 && execLow && inst.source0.kind == RdnaOperandKind::IntegerInlineConstant) {
        execLowInactive = inst.source0.value == 0u;
        execHighInactive = static_cast<std::int32_t>(inst.source0.value) >= 0;
        return;
    }
    if (inst.op == RdnaOpcode::SBfmB64 && execLow && integer(inst.source0) && integer(inst.source1)) {
        const std::uint32_t size = inst.source0.value & 0x3fu;
        const std::uint32_t start = inst.source1.value & 0x3fu;
        const std::uint64_t mask = (size == 0u ? 0ull : (~0ull >> (64u - size))) << start;
        execLowInactive = static_cast<std::uint32_t>(mask) == 0u;
        execHighInactive = static_cast<std::uint32_t>(mask >> 32u) == 0u;
        return;
    }
    execLowInactive = false;
    execHighInactive = false;
}

void TranslationContext::writeRawU32(const RdnaOperand& operand, IrU32 value) {
    const bool readByInstruction = operand.kind == RdnaOperandKind::VectorRegister && vectorsRead.test(operand.reg & 0xffu);
    if (operand.kind == RdnaOperandKind::Null) {
        return;
    }
    if (operand.sdwaSel != 6u) {
        std::uint32_t offset = 0u;
        std::uint32_t width = 0u;
        if (operand.sdwaSel <= 3u) {
            offset = operand.sdwaSel * 8u;
            width = 8u;
        } else if (operand.sdwaSel == 4u || operand.sdwaSel == 5u) {
            offset = operand.sdwaSel == 5u ? 16u : 0u;
            width = 16u;
        } else {
            throw std::runtime_error("TranslationContext::writeRawU32 invalid SDWA destination selector");
        }
        switch (operand.sdwaDstUnused) {
            case 0u:
                value = IrU32(ir.Emit(IrOpcode::BitFieldInsert, IrType::U32, {&ir.Constant(0u), &value.Value(), &ir.Constant(offset), &ir.Constant(width)}));
                break;
            case 1u: {
                const IrU32 extended(ir.Emit(IrOpcode::BitFieldSExtract, IrType::U32, {&value.Value(), &ir.Constant(0u), &ir.Constant(width)}));
                value = IrU32(ir.ShiftLeftLogical(extended.Value(), ir.Constant(offset)));
                break;
            }
            case 2u: {
                const std::uint32_t fieldMask = width == 32u ? 0xffffffffu : (1u << width) - 1u;
                const IrU32 inserted(ir.ShiftLeftLogical(ir.BitwiseAnd(value.Value(), ir.Constant(fieldMask)), ir.Constant(offset)));
                const IrU32 cleared(ir.BitwiseAnd(readRawU32(plainOperand(operand)).Value(), ir.Constant(~(fieldMask << offset))));
                value = IrU32(ir.BitwiseOr(cleared.Value(), inserted.Value()));
                break;
            }
            default: throw std::runtime_error("TranslationContext::writeRawU32 reserved SDWA DST_U mode");
        }
    }
    switch (operand.kind) {
        case RdnaOperandKind::ScalarRegister: {
            const ScalarReg reg = static_cast<ScalarReg>(operand.reg);
            ir.SetScalarReg(reg, value.Value());
            ir.SetScalarMaskTag(reg, ir.ConstantBool(false));
            if (RegIndex(reg) > 0u) {
                ir.SetScalarMaskTag(static_cast<ScalarReg>(RegIndex(reg) - 1u), ir.ConstantBool(false));
            }
            break;
        }
        case RdnaOperandKind::VectorRegister: {
            const VectorReg reg = static_cast<VectorReg>(operand.reg);
            IrValue& old = ir.GetVectorReg(reg);
            const bool shared = sharedVectorRegister(operand.reg);
            IrU32 written(ir.Constant(0u));
            if (operand.dpp) {
                const auto flags = dppFlags(operand);
                value = IrU32(ir.Emit(IrOpcode::DppUpdateU32, IrType::U32, {&value.Value(), &old, &ir.GetExec()}, flags));
                if (shared) written = IrU32(ir.Emit(IrOpcode::DppUpdateU32, IrType::U32, {&ir.Constant(1u), &ir.Constant(0u), &ir.GetExec()}, flags));
            } else {
                value = IrU32(ir.Select(ir.GetExec(), value.Value(), old));
                if (nanFast) program.Metadata().nanSpeculationLaneWrites.push_back(&value.Value());
                if (shared) written = IrU32(ir.Select(ir.GetExec(), ir.Constant(1u), ir.Constant(0u)));
            }
            if (shared) value = shareVectorWrite(operand, value, written, readByInstruction);
            ir.SetVectorReg(reg, value.Value());
            break;
        }
        case RdnaOperandKind::VccLo:
            ir.SetVccLo(value.Value());
            ir.SetVcc(threadBit({value, IrU32(ir.GetVccHi())}).Value());
            break;
        case RdnaOperandKind::VccHi:
            ir.SetVccHi(value.Value());
            ir.SetVcc(threadBit({IrU32(ir.GetVccLo()), value}).Value());
            break;
        case RdnaOperandKind::M0: ir.SetM0(value.Value()); break;
        case RdnaOperandKind::ExecLo:
            ir.SetExecLo(value.Value());
            ir.SetExec(threadBit({value, IrU32(ir.GetExecHi())}).Value());
            break;
        case RdnaOperandKind::ExecHi:
            ir.SetExecHi(value.Value());
            ir.SetExec(threadBit({IrU32(ir.GetExecLo()), value}).Value());
            break;
        case RdnaOperandKind::Scc:
            ir.SetScc(ir.INotEqual(value.Value(), ir.Constant(0u)));
            break;
        default: throw std::runtime_error("TranslationContext::writeRawU32 invalid decoded operand used as a destination");
    }
}

}
