#include "Translation/TranslationContext.hpp"
#include "Recompiler.hpp"
#include <array>
#include <cstdint>
#include <stdexcept>

namespace ShaderRecompiler {

bool TranslationContext::packedFloat16(const RdnaInstruction& inst, IrOpcode opcode, bool accumulator, bool quietSnan) {
    if (opcode != IrOpcode::FPAdd32 && opcode != IrOpcode::FPMul32 && opcode != IrOpcode::FPFma32 && opcode != IrOpcode::FPMin32 && opcode != IrOpcode::FPMax32 && floatMode.has_value() && (floatMode->floatMode & 0x0cu) != 0u) {
        throw std::runtime_error("packed f16 at pc " + std::to_string(inst.programCounter) + " in FLOAT_MODE " + std::to_string(floatMode->floatMode) + " (f16 rounding not to nearest even) is not implemented");
    }
    const std::uint32_t rounding = floatMode.has_value() ? (floatMode->floatMode >> 2u) & 3u : 0u;
    const bool directedAdd = opcode == IrOpcode::FPAdd32 && rounding != 0u;
    const bool directedMul = opcode == IrOpcode::FPMul32 && rounding != 0u;
    const bool directedFma = opcode == IrOpcode::FPFma32 && rounding != 0u;
    const bool flushResults = floatMode.has_value() && (floatMode->floatMode & 0x80u) == 0u;
    const auto flushTinyResult = [&](IrF32 value) {
        if (!flushResults) return value;
        const IrU32 bits(ir.BitCastU32(value.Value()));
        const IrU1 tiny(ir.ULessThan(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffffffu)), ir.Constant(opcode == IrOpcode::FPAdd32 ? 0x38800000u : 0x387ff000u)));
        return IrF32(ir.BitCastF32(ir.Select(tiny.Value(), ir.BitwiseAnd(bits.Value(), ir.Constant(0x80000000u)), bits.Value())));
    };
    const auto readLane = [&](const RdnaOperand& operand, bool high) { return flushF16InputValue(readF16LaneAsF32(operand, high, true, true)); };
    const auto translateLane = [&](bool high) -> IrF32 {
        const IrF32 lhs = readLane(sourceAt(inst, 0u), high);
        const IrF32 rhs = readLane(sourceAt(inst, 1u), high);
        const auto ternary = [&](const IrF32& third) -> IrF32 {
            if (directedFma) return directedF16Result(IrOpcode::FPFma32, lhs, rhs, &third);
            if (opcode == IrOpcode::FPFma32) return flushTinyResult(fmaF16RoundedToOdd(lhs, rhs, third));
            return IrF32(ir.Emit(opcode, IrType::F32, {&lhs.Value(), &rhs.Value(), &third.Value()}));
        };
        if (accumulator) {
            const IrF32 acc = readLane(accumulatorOperand(inst), high);
            return applyF32ResultModifiers(inst.destination, clampF16Overflow(ternary(acc), {&lhs.Value(), &rhs.Value(), &acc.Value()}));
        }
        if (inst.sourceCount == 3u) {
            const IrF32 third = readLane(sourceAt(inst, 2u), high);
            return applyF32ResultModifiers(inst.destination, clampF16Overflow(ternary(third), {&lhs.Value(), &rhs.Value(), &third.Value()}));
        }
        if (directedAdd || directedMul) {
            return applyF32ResultModifiers(inst.destination, clampF16Overflow(directedF16Result(opcode, lhs, rhs, nullptr), {&lhs.Value(), &rhs.Value()}));
        }
        return applyF32ResultModifiers(inst.destination, clampF16Overflow(flushTinyResult(IrF32(ir.Emit(opcode, IrType::F32, {&lhs.Value(), &rhs.Value()}))), {&lhs.Value(), &rhs.Value()}));
    };
    const auto laneBits = [&](const RdnaOperand& operand, bool high) {
        const IrU32 source = readF16SourceBits(operand);
        const bool selectHigh = high ? operand.opSelHi : operand.opSel;
        IrU32 bits(ir.Emit(IrOpcode::BitFieldUExtract, IrType::U32, {&source.Value(), &ir.Constant(selectHigh ? 16u : 0u), &ir.Constant(16u)}));
        if (operand.absolute) bits = IrU32(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffu)));
        if (high ? operand.negateHi : operand.negate) bits = IrU32(ir.BitwiseXor(bits.Value(), ir.Constant(0x8000u)));
        return flushF16Input(bits);
    };
    if (quietSnan) {
        const auto lane = [&](bool high) {
            const IrU32 value = minMaxF16Pair(opcode == IrOpcode::FPMax32, laneBits(sourceAt(inst, 0u), high), laneBits(sourceAt(inst, 1u), high));
            return inst.destination.clamp ? clampF16Bits(inst.destination, value) : value;
        };
        writeRawU32(inst.destination, packU16Lanes(lane(false), lane(true)));
        return true;
    }
    std::array<std::array<IrU32, 2>, 3> sourceBits{};
    std::array<std::array<bool, 2>, 3> sourceBitsReady{};
    const auto sourceLaneBits = [&](std::uint32_t index, bool high) {
        const std::size_t lane = high ? 1u : 0u;
        if (!sourceBitsReady[index][lane]) {
            const RdnaOperand& operand = accumulator && index == 2u ? accumulatorOperand(inst) : sourceAt(inst, index);
            sourceBits[index][lane] = laneBits(operand, high);
            sourceBitsReady[index][lane] = true;
        }
        return sourceBits[index][lane];
    };
    const bool native = nativeFloat16 && !directedAdd && !directedMul && !directedFma && !flushResults && inst.destination.omod == 0u && (opcode == IrOpcode::FPAdd32 || opcode == IrOpcode::FPMul32 || (nativeFloat16Fma && opcode == IrOpcode::FPFma32));
    const bool hostNans = native && hostFloat16Nans(inst, accumulator ? 3u : inst.sourceCount, accumulator);
    const auto nativeSecond = [&](bool high) {
        const IrU32 first = sourceLaneBits(0u, high);
        const IrU32 second = sourceLaneBits(1u, high);
        if (!hostNans) return second;
        return IrU32(ir.Select(ir.UGreaterThan(ir.BitwiseAnd(first.Value(), ir.Constant(0x7fffu)), ir.Constant(0x7c00u)), first.Value(), second.Value()));
    };
    const auto nativeResult = [&]() {
        const IrU32 lhs = packU16Lanes(sourceLaneBits(0u, false), sourceLaneBits(0u, true));
        const IrU32 rhs = packU16Lanes(nativeSecond(false), nativeSecond(true));
        if (opcode == IrOpcode::FPFma32) {
            const IrU32 addend = packU16Lanes(sourceLaneBits(2u, false), sourceLaneBits(2u, true));
            return IrU32(ir.Emit(IrOpcode::FPFma16x2, IrType::U32, {&lhs.Value(), &rhs.Value(), &addend.Value()}));
        }
        return IrU32(ir.Emit(opcode == IrOpcode::FPAdd32 ? IrOpcode::FPAdd16x2 : IrOpcode::FPMul16x2, IrType::U32, {&lhs.Value(), &rhs.Value()}));
    };
    IrU32 result = native ? nativeResult() : packHalf2x16(translateLane(false), translateLane(true), true);
    if (nanFast) noteNan(anyHalfNan(result).Value(), result.Value(), NanCheckLowHalf | NanCheckHighHalf);
    if (native || !inst.destination.clamp || !dx10Clamp()) {
        const auto isNan = [&](const IrU32& bits) {
            return IrU1(ir.UGreaterThan(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffu)), ir.Constant(0x7c00u)));
        };
        const auto quiet = [&](const IrU32& bits) { return ieeeMode ? IrU32(ir.BitwiseOr(bits.Value(), ir.Constant(0x0200u))) : bits; };
        const auto magnitude = [&](const IrU32& bits) { return IrU32(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffu))); };
        const auto invalidProduct = [&](const IrU32& lhs, const IrU32& rhs) {
            const auto infZero = [&](const IrU32& inf, const IrU32& zero) {
                return IrU1(ir.LogicalAnd(ir.IEqual(magnitude(inf).Value(), ir.Constant(0x7c00u)), ir.IEqual(magnitude(zero).Value(), ir.Constant(0u))));
            };
            return IrU1(ir.LogicalOr(infZero(lhs, rhs).Value(), infZero(rhs, lhs).Value()));
        };
        const auto nanLane = [&](bool high) {
            const std::uint32_t count = accumulator ? 3u : inst.sourceCount;
            std::array<IrU32, 3> bits{};
            for (std::uint32_t index = 0u; index < count; ++index) {
                bits[index] = sourceLaneBits(index, high);
            }
            IrU32 lane(high ? ir.ShiftRightLogical(result.Value(), ir.Constant(16u)) : ir.BitwiseAnd(result.Value(), ir.Constant(0xffffu)));
            if (native && inst.destination.clamp && dx10Clamp()) return lane;
            if (native && fp16Overflow()) {
                IrU1 overflow(ir.IEqual(magnitude(lane).Value(), ir.Constant(0x7c00u)));
                for (std::uint32_t index = 0u; index < count; ++index) {
                    overflow = IrU1(ir.LogicalAnd(overflow.Value(), ir.INotEqual(magnitude(bits[index]).Value(), ir.Constant(0x7c00u))));
                }
                lane = IrU32(ir.Select(overflow.Value(), ir.BitwiseOr(ir.BitwiseAnd(lane.Value(), ir.Constant(0x8000u)), ir.Constant(0x7bffu)), lane.Value()));
            }
            if (hostNans) return lane;
            if (nanFast) return lane;
            lane = IrU32(ir.Select(isNan(lane).Value(), ir.Constant(0xfe00u), lane.Value()));
            for (std::uint32_t index = count; index-- > 0u;) {
                IrU1 selected = isNan(bits[index]);
                if (index == 2u) selected = IrU1(ir.LogicalAnd(selected.Value(), ir.LogicalNot(invalidProduct(bits[0], bits[1]).Value())));
                lane = IrU32(ir.Select(selected.Value(), quiet(bits[index]).Value(), lane.Value()));
            }
            return lane;
        };
        const auto clampedLane = [&](bool high) { return inst.destination.clamp ? clampF16Bits(inst.destination, nanLane(high)) : nanLane(high); };
        result = packU16Lanes(clampedLane(false), clampedLane(true));
    }
    writeRawU32(inst.destination, result);
    return true;
}

bool TranslationContext::float16Unary(const RdnaInstruction& inst, IrOpcode opcode) {
    const RdnaOperand& operand = sourceAt(inst, 0u);
    const IrF32 argument = flushF16InputValue(readF16AsF32(operand, true));
    const auto [result, invalid] = unaryFloatSpecials(opcode, argument, IrF32(ir.Emit(opcode, IrType::F32, {&argument.Value()})));
    const IrF16 rounded(ir.Emit(IrOpcode::ConvertF16F32, IrType::F16, {&clampF16Overflow(result, {&argument.Value()}).Value()}));
    IrU32 bits(ir.Emit(IrOpcode::ConvertU32U16, IrType::U32, {&ir.Emit(IrOpcode::BitCastU16F16, IrType::U16, {&rounded.Value()})}));
    if (opcode == IrOpcode::FPFract32) {
        if (directedF16Rounding()) bits = convertF32ToF16Bits(result, {&argument.Value()});
        bits = IrU32(ir.Select(ir.IEqual(bits.Value(), ir.Constant(0x3c00u)), ir.Constant(0x3bffu), bits.Value()));
    }
    bits = flushF16Result(bits);
    const IrU32 half = readF16Bits(operand);
    const IrU1 nan(ir.UGreaterThan(ir.BitwiseAnd(half.Value(), ir.Constant(0x7fffu)), ir.Constant(0x7c00u)));
    const IrU32 special(ir.Select(nan.Value(), quietNan16(half).Value(), ir.Constant(0xfe00u)));
    const IrU32 value(ir.Select(ir.LogicalOr(nan.Value(), invalid.Value()), special.Value(), bits.Value()));
    const bool transcendental = opcode == IrOpcode::FPRecip32 || opcode == IrOpcode::FPRecipSqrt32 || opcode == IrOpcode::FPSqrt || opcode == IrOpcode::FPLog2 || opcode == IrOpcode::FPExp2 || opcode == IrOpcode::FPSin || opcode == IrOpcode::FPCos;
    write16Bits(inst.destination, clampF16Bits(inst.destination, value, !transcendental));
    return true;
}

std::pair<IrF32, IrU1> TranslationContext::unaryFloatSpecials(IrOpcode opcode, IrF32 argument, IrF32 result) {
    const IrU32 bits(ir.BitCastU32(argument.Value()));
    const IrU32 magnitude(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffffffu)));
    const IrU32 sign(ir.BitwiseAnd(bits.Value(), ir.Constant(0x80000000u)));
    const bool flushes = opcode == IrOpcode::FPRecip32 || opcode == IrOpcode::FPRecipIFlag32 || opcode == IrOpcode::FPRecipSqrt32 || opcode == IrOpcode::FPSqrt || opcode == IrOpcode::FPLog2 || opcode == IrOpcode::FPExp2;
    const IrU1 zero(flushes ? ir.ULessThan(magnitude.Value(), ir.Constant(0x00800000u)) : ir.IEqual(magnitude.Value(), ir.Constant(0u)));
    const IrU1 infinite(ir.IEqual(magnitude.Value(), ir.Constant(0x7f800000u)));
    const IrU1 negative(ir.LogicalAnd(ir.INotEqual(sign.Value(), ir.Constant(0u)), ir.LogicalNot(zero.Value())));
    const IrU32 signedInfinity(ir.BitwiseOr(sign.Value(), ir.Constant(0x7f800000u)));
    const auto pick = [&](IrU1 condition, IrValue& value, IrU32 current) { return IrU32(ir.Select(condition.Value(), value, current.Value())); };
    IrU32 value(ir.BitCastU32(result.Value()));
    IrU1 invalid(ir.ConstantBool(false));
    switch (opcode) {
    case IrOpcode::FPRecip32:
    case IrOpcode::FPRecipIFlag32:
        value = pick(IrU1(ir.ULessThan(ir.BitwiseAnd(value.Value(), ir.Constant(0x7fffffffu)), ir.Constant(0x00800000u))), sign.Value(), value);
        value = pick(infinite, sign.Value(), value);
        value = pick(zero, signedInfinity.Value(), value);
        break;
    case IrOpcode::FPRecipSqrt32:
        value = pick(infinite, ir.Constant(0u), value);
        value = pick(zero, signedInfinity.Value(), value);
        invalid = negative;
        break;
    case IrOpcode::FPSqrt:
        value = pick(infinite, bits.Value(), value);
        value = pick(zero, sign.Value(), value);
        invalid = negative;
        break;
    case IrOpcode::FPLog2:
        value = pick(infinite, bits.Value(), value);
        value = pick(IrU1(ir.IEqual(bits.Value(), ir.Constant(0x3f800000u))), ir.Constant(0u), value);
        value = pick(zero, ir.Constant(0xff800000u), value);
        invalid = negative;
        break;
    case IrOpcode::FPExp2: {
        const IrU1 overflow(ir.LogicalAnd(ir.IEqual(sign.Value(), ir.Constant(0u)), ir.UGreaterThan(magnitude.Value(), ir.Constant(0x42ffffffu))));
        const IrU1 underflow(ir.LogicalAnd(negative.Value(), ir.UGreaterThan(magnitude.Value(), ir.Constant(0x42fc0000u))));
        value = pick(overflow, ir.Constant(0x7f800000u), value);
        value = IrU32(ir.Emit(IrOpcode::UMax32, IrType::U32, {&value.Value(), &ir.Constant(0x00800000u)}));
        value = pick(underflow, ir.Constant(0u), value);
        value = pick(zero, ir.Constant(0x3f800000u), value);
        break;
    }
    case IrOpcode::FPFract32: {
        const IrU32 unsignedValue(ir.BitwiseAnd(value.Value(), ir.Constant(0x7fffffffu)));
        value = pick(IrU1(ir.UGreaterThan(unsignedValue.Value(), ir.Constant(0x3f7fffffu))), ir.Constant(0x3f7fffffu), unsignedValue);
        invalid = infinite;
        break;
    }
    case IrOpcode::FPSin:
    case IrOpcode::FPCos: {
        if (opcode == IrOpcode::FPSin) value = pick(zero, bits.Value(), value);
        invalid = infinite;
        break;
    }
    default:
        break;
    }
    return {IrF32(ir.BitCastF32(value.Value())), invalid};
}

std::uint32_t TranslationContext::floatRoundMode(std::uint32_t roundShift) const {
    return floatMode.has_value() ? (floatMode->floatMode >> roundShift) & 3u : 0u;
}

bool TranslationContext::keepsDenormalResults(std::uint32_t keepBit) const {
    return floatMode.has_value() && (floatMode->floatMode & keepBit) != 0u;
}

IrValue& TranslationContext::roundedLimit(std::uint32_t rounding, IrU32 sign, IrValue& away, IrValue& towardZero) {
    if (rounding != 1u && rounding != 2u) return towardZero;
    IrValue& negative = ir.INotEqual(sign.Value(), ir.Constant(0u));
    return rounding == 1u ? ir.Select(negative, towardZero, away) : ir.Select(negative, away, towardZero);
}

bool TranslationContext::vDivFixupF16(const RdnaInstruction& inst) {
    std::array<IrU32, 3> bits{};
    std::array<IrU32, 3> magnitude{};
    for (std::uint32_t index = 0u; index < bits.size(); ++index) {
        const RdnaOperand& operand = sourceAt(inst, index);
        const IrU32 source = readF16SourceBits(operand);
        bits[index] = IrU32(ir.Emit(IrOpcode::BitFieldUExtract, IrType::U32, {&source.Value(), &ir.Constant(operand.opSel ? 16u : 0u), &ir.Constant(16u)}));
        if (operand.absolute) {
            bits[index] = IrU32(ir.BitwiseAnd(bits[index].Value(), ir.Constant(0x7fffu)));
        }
        if (operand.negate) {
            bits[index] = IrU32(ir.BitwiseXor(bits[index].Value(), ir.Constant(0x8000u)));
        }
        if (index != 0u) {
            bits[index] = flushF16Input(bits[index]);
        }
        magnitude[index] = IrU32(ir.BitwiseAnd(bits[index].Value(), ir.Constant(0x7fffu)));
    }
    const auto isNan = [&](std::uint32_t index) { return IrU1(ir.UGreaterThan(magnitude[index].Value(), ir.Constant(0x7c00u))); };
    const auto isInf = [&](std::uint32_t index) { return IrU1(ir.IEqual(magnitude[index].Value(), ir.Constant(0x7c00u))); };
    const auto isZero = [&](std::uint32_t index) { return IrU1(ir.IEqual(magnitude[index].Value(), ir.Constant(0u))); };
    const IrU32 sign(ir.BitwiseAnd(ir.BitwiseXor(bits[1].Value(), bits[2].Value()), ir.Constant(0x8000u)));
    const IrU32 infinity(ir.BitwiseOr(sign.Value(), ir.Constant(0x7c00u)));
    const std::uint32_t rounding = floatRoundMode(2u);
    IrU32 overflow = infinity;
    if (fp16Overflow() || rounding != 0u) {
        overflow = IrU32(ir.BitwiseOr(sign.Value(), fp16Overflow() ? ir.Constant(0x7bffu) : roundedLimit(rounding, sign, ir.Constant(0x7c00u), ir.Constant(0x7bffu))));
    }
    const IrU1 notFinite(ir.IEqual(ir.BitwiseAnd(magnitude[0].Value(), ir.Constant(0x7c00u)), ir.Constant(0x7c00u)));
    IrU32 result(ir.Select(notFinite.Value(), overflow.Value(), ir.BitwiseOr(sign.Value(), magnitude[0].Value())));
    result = IrU32(ir.Select(ir.LogicalOr(isInf(1u).Value(), isZero(2u).Value()), sign.Value(), result.Value()));
    result = IrU32(ir.Select(ir.LogicalOr(isZero(1u).Value(), isInf(2u).Value()), infinity.Value(), result.Value()));
    const IrU1 bothZero(ir.LogicalAnd(isZero(1u).Value(), isZero(2u).Value()));
    const IrU1 bothInf(ir.LogicalAnd(isInf(1u).Value(), isInf(2u).Value()));
    result = IrU32(ir.Select(ir.LogicalOr(bothZero.Value(), bothInf.Value()), ir.Constant(0xfe00u), result.Value()));
    result = IrU32(ir.Select(isNan(1u).Value(), quietNan16(bits[1]).Value(), result.Value()));
    result = IrU32(ir.Select(isNan(2u).Value(), quietNan16(bits[2]).Value(), result.Value()));
    write16Bits(inst.destination, clampF16Bits(inst.destination, result));
    return true;
}

IrF32 TranslationContext::directedF16Result(IrOpcode opcode, const IrF32& lhs, const IrF32& rhs, const IrF32* addend) {
    const std::uint32_t rounding = (floatMode->floatMode >> 2u) & 3u;
    const bool flushResults = (floatMode->floatMode & 0x80u) == 0u;
    IrValue& mode = ir.Constant(rounding << InterpolationRound16Shift);
    const IrF32 one(ir.ConstantF32(1.0f));
    if (opcode == IrOpcode::FPFma32) {
        const IrF32 rounded(ir.Emit(IrOpcode::FPInterpolateF16, IrType::F32, {&lhs.Value(), &rhs.Value(), &addend->Value(), &mode}));
        if (!flushResults) return rounded;
        const IrF32 two(ir.ConstantF32(2.0f));
        const IrF32 doubledRhs(ir.Emit(IrOpcode::FPMul32, IrType::F32, {&rhs.Value(), &two.Value()}));
        const IrF32 doubledAddend(ir.Emit(IrOpcode::FPMul32, IrType::F32, {&addend->Value(), &two.Value()}));
        const IrF32 doubled(ir.Emit(IrOpcode::FPInterpolateF16, IrType::F32, {&lhs.Value(), &doubledRhs.Value(), &doubledAddend.Value(), &mode}));
        const IrU32 bits(ir.BitCastU32(rounded.Value()));
        const IrU1 tiny(ir.ULessThan(ir.BitwiseAnd(ir.BitCastU32(doubled.Value()), ir.Constant(0x7fffffffu)), ir.Constant(0x39000000u)));
        return IrF32(ir.BitCastF32(ir.Select(tiny.Value(), ir.BitwiseAnd(bits.Value(), ir.Constant(0x80000000u)), bits.Value())));
    }
    if (opcode == IrOpcode::FPAdd32) {
        const IrF32 sum(ir.Emit(IrOpcode::FPInterpolateF16, IrType::F32, {&lhs.Value(), &one.Value(), &rhs.Value(), &mode}));
        return flushResults ? flushTinyF16Value(sum, 0x38800000u) : sum;
    }
    const IrF32 product(ir.Emit(IrOpcode::FPMul32, IrType::F32, {&lhs.Value(), &rhs.Value()}));
    const IrU32 bits(ir.BitCastU32(product.Value()));
    const IrU32 sign(ir.BitwiseAnd(bits.Value(), ir.Constant(0x80000000u)));
    const IrF32 zero(ir.BitCastF32(sign.Value()));
    IrF32 rounded(ir.Emit(IrOpcode::FPInterpolateF16, IrType::F32, {&product.Value(), &one.Value(), &zero.Value(), &mode}));
    if (flushResults) {
        const IrU1 away(ir.IEqual(sign.Value(), ir.Constant(rounding == 1u ? 0u : 0x80000000u)));
        const IrU32 threshold(ir.Select(away.Value(), ir.Constant(rounding == 3u ? 0x38800000u : 0x387fe001u), ir.Constant(0x38800000u)));
        const IrU1 tiny(ir.ULessThan(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffffffu)), threshold.Value()));
        rounded = IrF32(ir.Select(tiny.Value(), zero.Value(), rounded.Value()));
    }
    return rounded;
}

bool TranslationContext::float16Binary(const RdnaInstruction& inst, IrOpcode opcode, bool reverse) {
    if (nativeFloat16Mode()) return float16Native(inst, opcode, sourceAt(inst, reverse ? 1u : 0u), sourceAt(inst, reverse ? 0u : 1u));
    const bool measured = floatMode.has_value();
    const auto read = [&](const RdnaOperand& operand) {
        const IrF32 value = readF16AsF32(operand);
        return measured ? flushF16InputValue(value) : value;
    };
    const IrF32 lhs = read(sourceAt(inst, reverse ? 1u : 0u));
    const IrF32 rhs = read(sourceAt(inst, reverse ? 0u : 1u));
    if (directedF16Rounding()) {
        const auto directedResult = [&]() {
            if (opcode != IrOpcode::FPSub32) return directedF16Result(opcode, lhs, rhs, nullptr);
            const IrF32 negated(ir.Emit(IrOpcode::FPNeg32, IrType::F32, {&rhs.Value()}));
            return reverse ? directedF16Result(IrOpcode::FPAdd32, negated, lhs, nullptr) : directedF16Result(IrOpcode::FPAdd32, lhs, negated, nullptr);
        };
        const IrF32 directed = directedResult();
        write16Bits(inst.destination, clampF16Bits(inst.destination, float16BinaryNan(inst, opcode, reverse, f16ResultBits(directed, {&lhs.Value(), &rhs.Value()}))));
        return true;
    }
    IrF32 result(ir.Emit(opcode, IrType::F32, {&lhs.Value(), &rhs.Value()}));
    if (measured && (floatMode->floatMode & 0x80u) == 0u) result = flushTinyF16Value(result, opcode == IrOpcode::FPMul32 ? 0x387ff000u : 0x38800000u);
    write16Bits(inst.destination, clampF16Bits(inst.destination, float16BinaryNan(inst, opcode, reverse, f16ResultBits(result, {&lhs.Value(), &rhs.Value()}))));
    return true;
}

IrU32 TranslationContext::float16BinaryNan(const RdnaInstruction& inst, IrOpcode opcode, bool reverse, IrU32 result) {
    std::array<IrU32, 2> sources{readF16Bits(sourceAt(inst, 0u)), readF16Bits(sourceAt(inst, 1u))};
    if (opcode == IrOpcode::FPSub32) {
        IrU32& subtracted = sources[reverse ? 0u : 1u];
        subtracted = IrU32(ir.BitwiseXor(subtracted.Value(), ir.Constant(0x8000u)));
    }
    return nanResultF16(result, {sources[0], sources[1]});
}

bool TranslationContext::float16Ternary(const RdnaInstruction& inst, IrOpcode opcode, bool accumulator, bool mix) {
    if (opcode == IrOpcode::FPFma32 && !mix && nativeFloat16Fma && nativeFloat16Mode()) return float16NativeFma(inst, accumulator);
    const bool measured = opcode == IrOpcode::FPFma32 && !mix && floatMode.has_value();
    std::array<IrValue*, 3> args{};
    for (std::uint32_t index = 0u; index < args.size(); ++index) {
        const RdnaOperand& operand = accumulator && index == 2u ? accumulatorOperand(inst) : sourceAt(inst, index);
        if (mix) {
            args[index] = &readMixF32(operand).Value();
            continue;
        }
        const IrF32 value = readF16AsF32(operand);
        args[index] = measured ? &flushF16InputValue(value).Value() : &value.Value();
    }
    if (opcode == IrOpcode::FPFma32 && !mix) {
        const IrF32 addend(*args[2]);
        IrF32 result = directedF16Rounding() ? directedF16Result(IrOpcode::FPFma32, IrF32(*args[0]), IrF32(*args[1]), &addend) : fmaF16RoundedToOdd(IrF32(*args[0]), IrF32(*args[1]), addend);
        if (!directedF16Rounding() && measured && (floatMode->floatMode & 0x80u) == 0u) result = flushTinyF16Value(result, 0x387ff000u);
        std::array<IrU32, 3> bits{};
        for (std::uint32_t index = 0u; index < bits.size(); ++index) {
            bits[index] = readF16Bits(accumulator && index == 2u ? accumulatorOperand(inst) : sourceAt(inst, index));
        }
        const IrF16 half(ir.Emit(IrOpcode::ConvertF16F32, IrType::F16, {&clampF16Overflow(result, {args[0], args[1], args[2]}).Value()}));
        const IrU16 halfBits(ir.Emit(IrOpcode::BitCastU16F16, IrType::U16, {&half.Value()}));
        const IrU32 word(ir.Emit(IrOpcode::ConvertU32U16, IrType::U32, {&halfBits.Value()}));
        const IrU1 nan(ir.UGreaterThan(ir.BitwiseAnd(ir.BitCastU32(result.Value()), ir.Constant(0x7fffffffu)), ir.Constant(0x7f800000u)));
        write16Bits(inst.destination, clampF16Bits(inst.destination, IrU32(ir.Select(nan.Value(), fmaF16NanBits(bits, measured).Value(), word.Value()))));
        return true;
    }
    if (mix) {
        const std::uint32_t rounding = floatMode.has_value() ? ((floatMode->floatMode >> 2u) & 3u) << InterpolationRound16Shift : 0u;
        IrF32 result(ir.Emit(IrOpcode::FPInterpolateF16, IrType::F32, {args[0], args[1], args[2], &ir.Constant(rounding)}));
        if (floatMode.has_value() && (floatMode->floatMode & 0x80u) == 0u) {
            const auto magnitude = [&](IrValue& value) -> IrValue& { return ir.BitwiseAnd(ir.BitCastU32(value), ir.Constant(0x7fffffffu)); };
            const auto doubled = [&](IrValue& value) -> IrValue& {
                IrValue& bits = ir.BitCastU32(value);
                IrValue& denormal = ir.IEqual(ir.BitwiseAnd(bits, ir.Constant(0x7f800000u)), ir.Constant(0u));
                IrValue& shifted = ir.BitwiseOr(ir.BitwiseAnd(bits, ir.Constant(0x80000000u)), ir.ShiftLeftLogical(ir.BitwiseAnd(bits, ir.Constant(0x7fffffffu)), ir.Constant(1u)));
                return ir.BitCastF32(ir.Select(denormal, shifted, ir.IAdd(bits, ir.Constant(0x00800000u))));
            };
            IrValue& doubleLhs = ir.ULessThan(magnitude(*args[0]), magnitude(*args[1]));
            IrValue& lhs = ir.Emit(IrOpcode::SelectF32, IrType::F32, {&doubleLhs, &doubled(*args[0]), args[0]});
            IrValue& rhs = ir.Emit(IrOpcode::SelectF32, IrType::F32, {&doubleLhs, args[1], &doubled(*args[1])});
            IrValue& twice = ir.Emit(IrOpcode::FPInterpolateF16, IrType::F32, {&lhs, &rhs, &doubled(*args[2]), &ir.Constant(rounding)});
            IrValue& bits = ir.BitCastU32(result.Value());
            IrValue& resultMagnitude = ir.BitwiseAnd(bits, ir.Constant(0x7fffffffu));
            IrValue& boundary = ir.LogicalAnd(ir.IEqual(resultMagnitude, ir.Constant(0x38800000u)), ir.ULessThan(magnitude(twice), ir.Constant(0x39000000u)));
            IrValue& tiny = ir.LogicalOr(ir.ULessThan(resultMagnitude, ir.Constant(0x38800000u)), boundary);
            result = IrF32(ir.BitCastF32(ir.Select(tiny, ir.BitwiseAnd(bits, ir.Constant(0x80000000u)), bits)));
        }
        IrU32 bits = f16ResultBits(result, {args[0], args[1], args[2]});
        const auto nan = [&](IrValue& value) -> IrValue& { return ir.UGreaterThan(ir.BitwiseAnd(ir.BitCastU32(value), ir.Constant(0x7fffffffu)), ir.Constant(0x7f800000u)); };
        if (nanFast) {
            noteNan(ir.UGreaterThan(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffu)), ir.Constant(0x7c00u)), bits.Value(), NanCheckLowHalf);
        } else {
            IrValue* nanBits = nullptr;
            IrValue* nanSource = &ir.ConstantBool(false);
            for (std::uint32_t index = args.size(); index-- > 0u;) {
                IrValue& source = mixNanSourceF32(sourceAt(inst, index), IrF32(*args[index])).Value();
                IrValue& sourceBits = ir.BitCastU32(source);
                IrValue& sign = ir.BitwiseAnd(ir.ShiftRightLogical(sourceBits, ir.Constant(16u)), ir.Constant(0x8000u));
                IrValue& narrowed = ir.BitwiseOr(sign, ir.BitwiseOr(ir.Constant(0x7e00u), ir.BitwiseAnd(ir.ShiftRightLogical(sourceBits, ir.Constant(13u)), ir.Constant(0x3ffu))));
                nanBits = nanBits == nullptr ? &narrowed : &ir.Select(nan(source), narrowed, *nanBits);
                nanSource = &ir.LogicalOr(*nanSource, nan(source));
            }
            IrValue& chosen = ir.LogicalAnd(*nanSource, ir.LogicalNot(invalidProductF32(args[0], args[1])));
            IrValue& nanResult = ir.UGreaterThan(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffu)), ir.Constant(0x7c00u));
            bits = IrU32(ir.Select(chosen, *nanBits, ir.Select(nanResult, ir.Constant(0xfe00u), bits.Value())));
        }
        write16Bits(inst.destination, clampF16Bits(inst.destination, bits));
        return true;
    }
    writeF16(inst.destination, IrF32(ir.Emit(opcode, IrType::F32, {args[0], args[1], args[2]})), {args[0], args[1], args[2]});
    return true;
}

bool TranslationContext::float16Native(const RdnaInstruction& inst, IrOpcode opcode, const RdnaOperand& lhsOperand, const RdnaOperand& rhsOperand) {
    const IrU32 lhs = readF16Bits(lhsOperand);
    const IrU32 rhs = readF16Bits(rhsOperand);
    const IrU32 second = opcode == IrOpcode::FPSub32 ? IrU32(ir.BitwiseXor(rhs.Value(), ir.Constant(0x8000u))) : rhs;
    const auto isNan = [&](const IrU32& value) { return IrU1(ir.UGreaterThan(ir.BitwiseAnd(value.Value(), ir.Constant(0x7fffu)), ir.Constant(0x7c00u))); };
    const bool hostNans = hostFloat16Nans(inst, 2u, false);
    const bool reverse = inst.op == RdnaOpcode::VSubrevF16;
    const IrU32& first = reverse ? second : lhs;
    const IrU32& last = reverse ? lhs : second;
    const IrU32 left = hostNans ? IrU32(ir.Select(isNan(first).Value(), first.Value(), lhs.Value())) : lhs;
    const IrU32 right = hostNans ? IrU32(ir.Select(isNan(first).Value(), first.Value(), second.Value())) : second;
    IrU32 result(ir.Emit(opcode == IrOpcode::FPMul32 ? IrOpcode::FPMul16x2 : IrOpcode::FPAdd16x2, IrType::U32, {&left.Value(), &right.Value()}));
    if (!hostNans) {
        result = IrU32(ir.Select(isNan(result).Value(), ir.Constant(0xfe00u), result.Value()));
        result = IrU32(ir.Select(isNan(last).Value(), quietNan16(last).Value(), result.Value()));
        result = IrU32(ir.Select(isNan(first).Value(), quietNan16(first).Value(), result.Value()));
    }
    if (fp16Overflow()) {
        const auto infinite = [&](const IrU32& value) { return IrU1(ir.IEqual(ir.BitwiseAnd(value.Value(), ir.Constant(0x7fffu)), ir.Constant(0x7c00u))); };
        const IrU1 overflow(ir.LogicalAnd(infinite(result).Value(), ir.LogicalNot(ir.LogicalOr(infinite(lhs).Value(), infinite(rhs).Value()))));
        result = IrU32(ir.Select(overflow.Value(), ir.BitwiseOr(ir.BitwiseAnd(result.Value(), ir.Constant(0x8000u)), ir.Constant(0x7bffu)), result.Value()));
    }
    if (ieeeMode) result = IrU32(ir.Select(ir.UGreaterThan(ir.BitwiseAnd(result.Value(), ir.Constant(0x7fffu)), ir.Constant(0x7c00u)), quietNan16(result).Value(), result.Value()));
    write16Bits(inst.destination, clampF16Bits(inst.destination, result));
    return true;
}

bool TranslationContext::hostFloat16Nans(const RdnaInstruction& inst, std::uint32_t count, bool accumulator) {
    if (!float16HostNans || ieeeMode) return false;
    const auto nan = [](std::uint32_t half) { return (half & 0x7fffu) > 0x7c00u; };
    for (std::uint32_t index = 0u; index < count; ++index) {
        const RdnaOperand& operand = accumulator && index == 2u ? accumulatorOperand(inst) : sourceAt(inst, index);
        if (operand.kind == RdnaOperandKind::LiteralConstant && (nan(operand.value & 0xffffu) || nan(operand.value >> 16u))) return false;
    }
    return true;
}

bool TranslationContext::float16NativeFma(const RdnaInstruction& inst, bool accumulator) {
    std::array<IrU32, 3> sources{};
    for (std::uint32_t index = 0u; index < sources.size(); ++index) {
        sources[index] = readF16Bits(accumulator && index == 2u ? accumulatorOperand(inst) : sourceAt(inst, index));
    }
    const auto magnitude = [&](const IrU32& value) { return IrU32(ir.BitwiseAnd(value.Value(), ir.Constant(0x7fffu))); };
    const auto infinite = [&](const IrU32& value) { return IrU1(ir.IEqual(magnitude(value).Value(), ir.Constant(0x7c00u))); };
    const auto nan = [&](const IrU32& value) { return IrU1(ir.UGreaterThan(magnitude(value).Value(), ir.Constant(0x7c00u))); };
    const bool hostNans = hostFloat16Nans(inst, 3u, accumulator);
    const IrU32 second = hostNans ? IrU32(ir.Select(nan(sources[0]).Value(), sources[0].Value(), sources[1].Value())) : sources[1];
    IrU32 result(ir.BitwiseAnd(ir.Emit(IrOpcode::FPFma16x2, IrType::U32, {&sources[0].Value(), &second.Value(), &sources[2].Value()}), ir.Constant(0xffffu)));
    if (fp16Overflow()) {
        const IrU1 infiniteSource(ir.LogicalOr(ir.LogicalOr(infinite(sources[0]).Value(), infinite(sources[1]).Value()), infinite(sources[2]).Value()));
        const IrU1 overflow(ir.LogicalAnd(infinite(result).Value(), ir.LogicalNot(infiniteSource.Value())));
        result = IrU32(ir.Select(overflow.Value(), ir.BitwiseOr(ir.BitwiseAnd(result.Value(), ir.Constant(0x8000u)), ir.Constant(0x7bffu)), result.Value()));
    }
    if (!hostNans) {
        if (nanFast) noteNan(nan(result).Value(), result.Value(), NanCheckLowHalf);
        else result = IrU32(ir.Select(nan(result).Value(), fmaF16NanBits(sources, false).Value(), result.Value()));
    }
    write16Bits(inst.destination, clampF16Bits(inst.destination, result));
    return true;
}

IrU32 TranslationContext::fmaF16NanBits(const std::array<IrU32, 3>& sources, bool flushInputs) {
    const auto effective = [&](const IrU32& value) { return flushInputs ? flushF16Input(value) : value; };
    const auto magnitude = [&](const IrU32& value) { return IrU32(ir.BitwiseAnd(value.Value(), ir.Constant(0x7fffu))); };
    const auto nan = [&](const IrU32& value) { return IrU1(ir.UGreaterThan(magnitude(value).Value(), ir.Constant(0x7c00u))); };
    const auto infZero = [&](const IrU32& inf, const IrU32& zero) {
        return IrU1(ir.LogicalAnd(ir.IEqual(magnitude(inf).Value(), ir.Constant(0x7c00u)), ir.IEqual(magnitude(zero).Value(), ir.Constant(0u))));
    };
    const IrU32 lhs = effective(sources[0]);
    const IrU32 rhs = effective(sources[1]);
    const IrU1 invalidProduct(ir.LogicalOr(infZero(lhs, rhs).Value(), infZero(rhs, lhs).Value()));
    IrU32 result(ir.Constant(0xfe00u));
    result = IrU32(ir.Select(ir.LogicalAnd(nan(sources[2]).Value(), ir.LogicalNot(invalidProduct.Value())), quietNan16(sources[2]).Value(), result.Value()));
    result = IrU32(ir.Select(nan(sources[1]).Value(), quietNan16(sources[1]).Value(), result.Value()));
    return IrU32(ir.Select(nan(sources[0]).Value(), quietNan16(sources[0]).Value(), result.Value()));
}

IrF32 TranslationContext::fmaF16RoundedToOdd(IrF32 lhs, IrF32 rhs, IrF32 addend) {
    IrValue& product = ir.Emit(IrOpcode::FPMul32, IrType::F32, {&lhs.Value(), &rhs.Value()});
    IrValue& sum = ir.Emit(IrOpcode::FPAdd32, IrType::F32, {&product, &addend.Value()});
    IrValue& addendPart = ir.Emit(IrOpcode::FPSub32, IrType::F32, {&sum, &product});
    IrValue& productPart = ir.Emit(IrOpcode::FPSub32, IrType::F32, {&sum, &addendPart});
    IrValue& productError = ir.Emit(IrOpcode::FPSub32, IrType::F32, {&product, &productPart});
    IrValue& addendError = ir.Emit(IrOpcode::FPSub32, IrType::F32, {&addend.Value(), &addendPart});
    IrValue& error = ir.Emit(IrOpcode::FPAdd32, IrType::F32, {&productError, &addendError});
    IrValue& inexact = ir.Emit(IrOpcode::FPOrdNotEqual32, IrType::U1, {&error, &ir.ConstantF32(0.0f)});
    IrValue& sumBits = ir.BitCastU32(sum);
    IrValue& sameSign = ir.IEqual(ir.BitwiseAnd(ir.BitwiseXor(sumBits, ir.BitCastU32(error)), ir.Constant(0x80000000u)), ir.Constant(0u));
    IrValue& towardZero = ir.Select(sameSign, sumBits, ir.ISub(sumBits, ir.Constant(1u)));
    IrValue& fused = ir.BitCastU32(ir.Emit(IrOpcode::FPFma32, IrType::F32, {&lhs.Value(), &rhs.Value(), &addend.Value()}));
    return IrF32(ir.BitCastF32(ir.Select(inexact, ir.BitwiseOr(towardZero, ir.Constant(1u)), fused)));
}

IrU32 TranslationContext::readF16Bits(const RdnaOperand& operand) {
    const IrU32 source = readF16SourceBits(operand);
    IrU32 bits(ir.BitwiseAnd((operand.opSel ? ir.ShiftRightLogical(source.Value(), ir.Constant(16u)) : source.Value()), ir.Constant(0xffffu)));
    if (operand.absolute) bits = IrU32(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffu)));
    if (operand.negate) bits = IrU32(ir.BitwiseXor(bits.Value(), ir.Constant(0x8000u)));
    return bits;
}

IrU32 TranslationContext::normF16(IrU32 bits, bool signedValue) {
    const IrU32 magnitude(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffu)));
    const IrU1 negative(ir.INotEqual(ir.BitwiseAnd(bits.Value(), ir.Constant(0x8000u)), ir.Constant(0u)));
    const IrU1 nan(ir.UGreaterThan(magnitude.Value(), ir.Constant(0x7c00u)));
    const IrU1 saturated(ir.Emit(IrOpcode::UGreaterThanEqual32, IrType::U1, {&magnitude.Value(), &ir.Constant(0x3c00u)}));
    const std::uint32_t scale = signedValue ? 32767u : 65535u;
    const IrU32 exponent(ir.ShiftRightLogical(magnitude.Value(), ir.Constant(10u)));
    const IrU1 normal(ir.INotEqual(exponent.Value(), ir.Constant(0u)));
    const IrU32 mantissa(ir.BitwiseOr(ir.BitwiseAnd(magnitude.Value(), ir.Constant(0x3ffu)), ir.Select(normal.Value(), ir.Constant(0x400u), ir.Constant(0u))));
    const IrU32 shift(ir.ISub(ir.Constant(25u), ir.Select(normal.Value(), exponent.Value(), ir.Constant(1u))));
    const IrU32 product(ir.IMul(mantissa.Value(), ir.Constant(scale)));
    const IrU32 truncated(ir.ShiftRightLogical(product.Value(), shift.Value()));
    const IrU32 remainder(ir.BitwiseAnd(product.Value(), ir.ISub(ir.ShiftLeftLogical(ir.Constant(1u), shift.Value()), ir.Constant(1u))));
    const IrU32 half(ir.ShiftLeftLogical(ir.Constant(1u), ir.ISub(shift.Value(), ir.Constant(1u))));
    const IrU1 roundUp(ir.LogicalOr(ir.UGreaterThan(remainder.Value(), half.Value()),
        ir.LogicalAnd(ir.IEqual(remainder.Value(), half.Value()), ir.INotEqual(ir.BitwiseAnd(truncated.Value(), ir.Constant(1u)), ir.Constant(0u)))));
    IrU32 value(ir.Select(saturated.Value(), ir.Constant(scale), ir.IAdd(truncated.Value(), ir.Select(roundUp.Value(), ir.Constant(1u), ir.Constant(0u)))));
    if (signedValue) {
        value = IrU32(ir.Select(negative.Value(), ir.ISub(ir.Constant(0u), value.Value()), value.Value()));
    } else {
        value = IrU32(ir.Select(negative.Value(), ir.Constant(0u), value.Value()));
    }
    return IrU32(ir.BitwiseAnd(ir.Select(nan.Value(), ir.Constant(0u), value.Value()), ir.Constant(0xffffu)));
}

IrU32 TranslationContext::normF32(IrU32 bits, bool signedValue) {
    const IrU32 magnitude(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffffffu)));
    const IrU1 negative(ir.INotEqual(ir.BitwiseAnd(bits.Value(), ir.Constant(0x80000000u)), ir.Constant(0u)));
    const IrU1 nan(ir.UGreaterThan(magnitude.Value(), ir.Constant(0x7f800000u)));
    const IrU1 saturated(ir.Emit(IrOpcode::UGreaterThanEqual32, IrType::U1, {&magnitude.Value(), &ir.Constant(0x3f800000u)}));
    const std::uint32_t scale = signedValue ? 32767u : 65535u;
    IrValue& absolute = ir.BitCastF32(ir.Select(ir.LogicalOr(saturated.Value(), nan.Value()), ir.Constant(0u), magnitude.Value()));
    IrValue& scaled = ir.Emit(IrOpcode::FPMul32, IrType::F32, {&absolute, &ir.ConstantF32(static_cast<float>(scale + 1u))});
    IrValue& product = ir.Emit(IrOpcode::FPSub32, IrType::F32, {&scaled, &absolute});
    IrValue& error = ir.Emit(IrOpcode::FPSub32, IrType::F32, {&ir.Emit(IrOpcode::FPSub32, IrType::F32, {&scaled, &product}), &absolute});
    IrValue& floored = ir.Emit(IrOpcode::FPFloor32, IrType::F32, {&product});
    IrValue& tie = ir.Emit(IrOpcode::FPOrdEqual32, IrType::U1, {&ir.Emit(IrOpcode::FPSub32, IrType::F32, {&product, &floored}), &ir.ConstantF32(0.5f)});
    IrValue& zero = ir.ConstantF32(0.0f);
    IrValue& tieDown = ir.LogicalAnd(tie, ir.Emit(IrOpcode::FPOrdLessThan32, IrType::U1, {&error, &zero}));
    IrValue& tieUp = ir.LogicalAnd(tie, ir.Emit(IrOpcode::FPOrdGreaterThan32, IrType::U1, {&error, &zero}));
    IrValue& nearest = ir.Emit(IrOpcode::FPRoundEven32, IrType::F32, {&product});
    IrValue& roundedDown = ir.Emit(IrOpcode::SelectF32, IrType::F32, {&tieDown, &floored, &nearest});
    IrValue& rounded = ir.Emit(IrOpcode::SelectF32, IrType::F32, {&tieUp, &ir.Emit(IrOpcode::FPAdd32, IrType::F32, {&floored, &ir.ConstantF32(1.0f)}), &roundedDown});
    IrU32 value(ir.Select(saturated.Value(), ir.Constant(scale), ir.Emit(IrOpcode::ConvertU32F32, IrType::U32, {&rounded})));
    if (signedValue) {
        value = IrU32(ir.Select(negative.Value(), ir.ISub(ir.Constant(0u), value.Value()), value.Value()));
    } else {
        value = IrU32(ir.Select(negative.Value(), ir.Constant(0u), value.Value()));
    }
    return IrU32(ir.BitwiseAnd(ir.Select(nan.Value(), ir.Constant(0u), value.Value()), ir.Constant(0xffffu)));
}

bool TranslationContext::vLdexpF16(const RdnaInstruction& inst) {
    const IrU32 source = readF16Bits(sourceAt(inst, 0u));
    const IrU32 bits = flushF16Input(source);
    const IrF16 half(ir.Emit(IrOpcode::BitCastF16U16, IrType::F16, {&ir.Emit(IrOpcode::ConvertU16U32, IrType::U16, {&bits.Value()})}));
    const IrF32 value(ir.Emit(IrOpcode::ConvertF32F16, IrType::F32, {&half.Value()}));
    const RdnaOperand& exponentSource = sourceAt(inst, 1u);
    const IrU32 exponentBits = inst.family == RdnaInstructionFamily::VOP3 ? readF16Bits(exponentSource) : readU16AsU32(exponentSource, false);
    const IrU32 exponent(ir.Emit(IrOpcode::BitFieldSExtract, IrType::U32, {&exponentBits.Value(), &ir.Constant(0u), &ir.Constant(16u)}));
    const IrU32 clamped(ir.Emit(IrOpcode::SMax32, IrType::U32, {&ir.Emit(IrOpcode::SMin32, IrType::U32, {&exponent.Value(), &ir.Constant(64u)}), &ir.Constant(static_cast<std::uint32_t>(-64))}));
    IrValue& power = ir.BitCastF32(ir.ShiftLeftLogical(ir.IAdd(clamped.Value(), ir.Constant(127u)), ir.Constant(23u)));
    const IrF32 product(ir.Emit(IrOpcode::FPMul32, IrType::F32, {&value.Value(), &power}));
    IrU32 result = convertF32ToF16Bits(product, {&value.Value()});
    if (floatMode.has_value() && (floatMode->floatMode & 0x80u) == 0u) {
        const IrU1 tiny(ir.ULessThan(ir.BitwiseAnd(ir.BitCastU32(product.Value()), ir.Constant(0x7fffffffu)), ir.Constant(0x38800000u)));
        result = IrU32(ir.Select(tiny.Value(), ir.BitwiseAnd(bits.Value(), ir.Constant(0x8000u)), result.Value()));
    }
    const IrU1 nan(ir.UGreaterThan(ir.BitwiseAnd(source.Value(), ir.Constant(0x7fffu)), ir.Constant(0x7c00u)));
    write16Bits(inst.destination, clampF16Bits(inst.destination, IrU32(ir.Select(nan.Value(), quietNan16(source).Value(), result.Value()))));
    return true;
}

bool TranslationContext::vFrexpF16(const RdnaInstruction& inst, bool exponent) {
    const IrU32 bits = flushF16Input(readF16Bits(sourceAt(inst, 0u)));
    const IrF32 value = flushF16InputValue(readF16AsF32(sourceAt(inst, 0u)));
    const IrU32 word(ir.BitCastU32(value.Value()));
    const IrU1 special(ir.LogicalOr(ir.IEqual(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffu)), ir.Constant(0u)),
        ir.Emit(IrOpcode::UGreaterThanEqual32, IrType::U1, {&ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffu)), &ir.Constant(0x7c00u)})));
    if (exponent) {
        const IrU32 unbiased(ir.ISub(ir.Emit(IrOpcode::BitFieldUExtract, IrType::U32, {&word.Value(), &ir.Constant(23u), &ir.Constant(8u)}), ir.Constant(126u)));
        write16Bits(inst.destination, IrU32(ir.BitwiseAnd(ir.Select(special.Value(), ir.Constant(0u), unbiased.Value()), ir.Constant(0xffffu))));
        return true;
    }
    const IrU32 mantissa(ir.BitwiseOr(ir.BitwiseAnd(word.Value(), ir.Constant(0x807fffffu)), ir.Constant(126u << 23u)));
    const IrF16 half(ir.Emit(IrOpcode::ConvertF16F32, IrType::F16, {&ir.BitCastF32(mantissa.Value())}));
    const IrU32 converted(ir.Emit(IrOpcode::ConvertU32U16, IrType::U32, {&ir.Emit(IrOpcode::BitCastU16F16, IrType::U16, {&half.Value()})}));
    const IrU1 nan(ir.UGreaterThan(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffu)), ir.Constant(0x7c00u)));
    const IrU32 kept(ir.Select(nan.Value(), quietNan16(bits).Value(), bits.Value()));
    write16Bits(inst.destination, clampF16Bits(inst.destination, IrU32(ir.Select(special.Value(), kept.Value(), converted.Value()))));
    return true;
}

bool TranslationContext::vCvtNormF16(const RdnaInstruction& inst, bool signedValue) {
    write16Bits(inst.destination, normF16(flushF16Input(readF16Bits(sourceAt(inst, 0u))), signedValue));
    return true;
}

bool TranslationContext::vCvtPknormF16(const RdnaInstruction& inst, bool signedValue) {
    const IrU32 low = normF16(flushF16Input(readF16Bits(sourceAt(inst, 0u))), signedValue);
    const IrU32 high = normF16(flushF16Input(readF16Bits(sourceAt(inst, 1u))), signedValue);
    const IrU32 result(ir.BitwiseOr(low.Value(), ir.ShiftLeftLogical(high.Value(), ir.Constant(16u))));
    writeOperand(inst.destination, &result.Value());
    return true;
}

bool TranslationContext::vSatPkU8I16(const RdnaInstruction& inst) {
    const IrU32 source = readU32(sourceAt(inst, 0u));
    const auto saturate = [&](std::uint32_t offset) {
        IrValue& value = ir.Emit(IrOpcode::BitFieldSExtract, IrType::U32, {&source.Value(), &ir.Constant(offset), &ir.Constant(16u)});
        return IrU32(ir.Emit(IrOpcode::SMin32, IrType::U32, {&ir.Emit(IrOpcode::SMax32, IrType::U32, {&value, &ir.Constant(0u)}), &ir.Constant(255u)}));
    };
    const IrU32 result(ir.BitwiseOr(saturate(0u).Value(), ir.ShiftLeftLogical(saturate(16u).Value(), ir.Constant(8u))));
    writeOperand(inst.destination, &result.Value());
    return true;
}

bool TranslationContext::vMulLegacyF32(const RdnaInstruction& inst) {
    IrValue* lhs = readOperand(sourceAt(inst, 0u), IrType::F32);
    IrValue* rhs = readOperand(sourceAt(inst, 1u), IrType::F32);
    const auto isZero = [&](IrValue* value) {
        IrValue& magnitude = ir.BitwiseAnd(ir.BitCastU32(*value), ir.Constant(0x7fffffffu));
        return IrU1((f32DenormalFlush & 4u) != 0u ? ir.ULessThan(magnitude, ir.Constant(0x00800000u)) : ir.IEqual(magnitude, ir.Constant(0u)));
    };
    const IrU1 zero(ir.LogicalOr(isZero(lhs).Value(), isZero(rhs).Value()));
    writeOperand(inst.destination, &ir.Emit(IrOpcode::SelectF32, IrType::F32, {&zero.Value(), &ir.ConstantF32(0.0f), nanResultF32({lhs, rhs}, &flushTinyProduct(lhs, rhs, &mulF32(*lhs, *rhs)).Value())}));
    return true;
}

bool TranslationContext::vMullitF32(const RdnaInstruction& inst) {
    const IrU32 lhs = flushF32Denormal(readU32(sourceAt(inst, 0u)));
    const IrU32 rhs = flushF32Denormal(readU32(sourceAt(inst, 1u)));
    const IrU32 limit = flushF32Denormal(readU32(sourceAt(inst, 2u)));
    const auto magnitude = [&](const IrU32& bits) { return IrU32(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffffffu))); };
    const auto isNan = [&](const IrU32& bits) { return IrU1(ir.UGreaterThan(magnitude(bits).Value(), ir.Constant(0x7f800000u))); };
    const auto isZero = [&](const IrU32& bits) { return IrU1(ir.IEqual(magnitude(bits).Value(), ir.Constant(0u))); };
    const IrU1 limitNotPositive(ir.LogicalOr(isZero(limit).Value(), ir.INotEqual(ir.BitwiseAnd(limit.Value(), ir.Constant(0x80000000u)), ir.Constant(0u))));
    const IrU1 rhsNegativeMax(ir.UGreaterThan(rhs.Value(), ir.Constant(0xff7ffffeu)));
    IrU1 lowest(ir.LogicalOr(rhsNegativeMax.Value(), ir.LogicalOr(isNan(limit).Value(), limitNotPositive.Value())));
    lowest = IrU1(ir.LogicalOr(lowest.Value(), isNan(rhs).Value()));
    IrValue& lhsF32 = ir.BitCastF32(lhs.Value());
    IrValue& rhsF32 = ir.BitCastF32(rhs.Value());
    const IrU32 product(ir.BitCastU32(flushTinyProduct(&lhsF32, &rhsF32, &mulF32(lhsF32, rhsF32)).Value()));
    IrU32 result(ir.Select(isNan(lhs).Value(), quietNan32(lhs).Value(), product.Value()));
    result = IrU32(ir.Select(ir.LogicalOr(isZero(lhs).Value(), isZero(rhs).Value()), ir.Constant(0u), result.Value()));
    result = IrU32(ir.Select(lowest.Value(), ir.Constant(0xff7fffffu), result.Value()));
    writeOperand(inst.destination, &ir.BitCastF32(result.Value()));
    return true;
}

void TranslationContext::emitFloat16ClassCompare(const RdnaInstruction& inst, bool cmpx) {
    const IrU32 bits = readF16Bits(sourceAt(inst, 0u));
    const IrU32 mask = readU32(sourceAt(inst, 1u));
    const IrU32 magnitude(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffu)));
    const IrU1 negative(ir.INotEqual(ir.BitwiseAnd(bits.Value(), ir.Constant(0x8000u)), ir.Constant(0u)));
    const auto pick = [&](std::uint32_t negativeClass, std::uint32_t positiveClass) {
        return IrU32(ir.Select(negative.Value(), ir.Constant(negativeClass), ir.Constant(positiveClass)));
    };
    IrU32 kind = pick(3u, 8u);
    kind = IrU32(ir.Select(ir.ULessThan(magnitude.Value(), ir.Constant(0x400u)), pick(4u, 7u).Value(), kind.Value()));
    kind = IrU32(ir.Select(ir.IEqual(magnitude.Value(), ir.Constant(0u)), pick(5u, 6u).Value(), kind.Value()));
    kind = IrU32(ir.Select(ir.IEqual(magnitude.Value(), ir.Constant(0x7c00u)), pick(2u, 9u).Value(), kind.Value()));
    const IrU1 nan(ir.UGreaterThan(magnitude.Value(), ir.Constant(0x7c00u)));
    const IrU32 nanKind(ir.Select(ir.INotEqual(ir.BitwiseAnd(magnitude.Value(), ir.Constant(0x200u)), ir.Constant(0u)), ir.Constant(1u), ir.Constant(0u)));
    kind = IrU32(ir.Select(nan.Value(), nanKind.Value(), kind.Value()));
    const IrU1 hit(ir.INotEqual(ir.BitwiseAnd(ir.ShiftRightLogical(mask.Value(), kind.Value()), ir.Constant(1u)), ir.Constant(0u)));
    emitCompareResult(inst, hit, false, cmpx);
}

bool TranslationContext::vDivScaleF32(const RdnaInstruction& inst) {
    const IrF32 value(*readOperand(sourceAt(inst, 0u), IrType::F32));
    const IrU32 bits(ir.BitCastU32(value.Value()));
    const IrU32 denominator(ir.BitCastU32(*readOperand(sourceAt(inst, 1u), IrType::F32)));
    const IrU32 numerator(ir.BitCastU32(*readOperand(sourceAt(inst, 2u), IrType::F32)));
    const auto exponent = [&](IrU32 word) {
        return IrU32(ir.Emit(IrOpcode::BitFieldUExtract, IrType::U32, {&word.Value(), &ir.Constant(23u), &ir.Constant(8u)}));
    };
    const IrU32 denominatorExponent = exponent(denominator);
    const IrU32 numeratorExponent = exponent(numerator);
    const IrU32 difference(ir.ISub(numeratorExponent.Value(), denominatorExponent.Value()));
    const IrU1 nearMax(ir.Emit(IrOpcode::SGreaterThanEqual32, IrType::U1, {&difference.Value(), &ir.Constant(96u)}));
    const IrU1 nearMin(ir.Emit(IrOpcode::SLessThanEqual32, IrType::U1, {&difference.Value(), &ir.Constant(static_cast<std::uint32_t>(-96))}));
    const IrU1 denominatorDenormal(ir.IEqual(denominatorExponent.Value(), ir.Constant(0u)));
    const IrU1 denominatorHuge(ir.Emit(IrOpcode::UGreaterThanEqual32, IrType::U1, {&denominatorExponent.Value(), &ir.Constant(253u)}));
    const IrU1 numeratorTiny(ir.Emit(IrOpcode::ULessThanEqual32, IrType::U1, {&numeratorExponent.Value(), &ir.Constant(24u)}));
    const IrU1 isDenominator(ir.IEqual(bits.Value(), denominator.Value()));
    const IrU1 notNearMax(ir.LogicalNot(nearMax.Value()));
    const IrU1 notDenormal(ir.LogicalNot(denominatorDenormal.Value()));
    const IrU1 normalRange(ir.LogicalAnd(notNearMax.Value(), notDenormal.Value()));
    const IrU1 belowHuge(ir.LogicalAnd(normalRange.Value(), ir.LogicalNot(denominatorHuge.Value())));
    const IrU1 scaleUp(ir.LogicalOr(
        ir.LogicalOr(ir.LogicalAnd(nearMax.Value(), isDenominator.Value()), ir.LogicalAnd(notNearMax.Value(), denominatorDenormal.Value())),
        ir.LogicalAnd(belowHuge.Value(), ir.LogicalOr(ir.LogicalAnd(nearMin.Value(), ir.LogicalNot(isDenominator.Value())),
            ir.LogicalAnd(ir.LogicalNot(nearMin.Value()), numeratorTiny.Value())))));
    const IrU1 scaleDown(ir.LogicalAnd(ir.LogicalAnd(normalRange.Value(), denominatorHuge.Value()),
        ir.LogicalOr(ir.LogicalNot(nearMin.Value()), isDenominator.Value())));
    const IrU32 magnitude(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffffffu)));
    const IrU32 sign(ir.BitwiseAnd(bits.Value(), ir.Constant(0x80000000u)));
    const IrU1 valueFinite(ir.ULessThan(magnitude.Value(), ir.Constant(0x7f800000u)));
    const IrU1 valueNonZero(ir.INotEqual(magnitude.Value(), ir.Constant(0u)));
    const IrU32 overflowBits(f32OverflowBits(sign.Value()));
    const IrU1 upOverflow(ir.LogicalAnd(valueFinite.Value(), ir.Emit(IrOpcode::UGreaterThanEqual32, IrType::U1, {&magnitude.Value(), &ir.Constant(0x5f800000u)})));
    const IrF32 upMul(ir.Emit(IrOpcode::FPMul32, IrType::F32, {&value.Value(), &ir.ConstantF32(18446744073709551616.0f)}));
    const IrU32 up(ir.Select(upOverflow.Value(), overflowBits.Value(), ir.BitCastU32(upMul.Value())));
    const IrU1 downOverflow(ir.LogicalAnd(ir.LogicalAnd(valueFinite.Value(), valueNonZero.Value()), ir.ULessThan(magnitude.Value(), ir.Constant(0x20000000u))));
    const IrU1 downSubnormal(ir.LogicalAnd(ir.Emit(IrOpcode::UGreaterThanEqual32, IrType::U1, {&magnitude.Value(), &ir.Constant(0x20000000u)}), ir.ULessThan(magnitude.Value(), ir.Constant(0x20800000u))));
    const bool flushDownSubnormal = (f32DenormalFlush & 2u) != 0u || (floatMode.has_value() && ((floatMode->floatMode >> 4u) & 2u) == 0u);
    const IrU32 shiftedSubnormal(ir.BitwiseOr(sign.Value(), ir.ShiftRightLogical(ir.BitwiseOr(ir.Constant(0x00800000u), ir.BitwiseAnd(bits.Value(), ir.Constant(0x007fffffu))), ir.Constant(1u))));
    const IrU32 downSubnormalBits(flushDownSubnormal ? sign.Value() : shiftedSubnormal.Value());
    const IrF32 downMul(ir.Emit(IrOpcode::FPMul32, IrType::F32, {&value.Value(), &ir.ConstantF32(5.42101086242752217e-20f)}));
    const IrU32 down(ir.Select(downOverflow.Value(), overflowBits.Value(), ir.Select(downSubnormal.Value(), downSubnormalBits.Value(), ir.BitCastU32(downMul.Value()))));
    const IrU1 valueNan(ir.UGreaterThan(magnitude.Value(), ir.Constant(0x7f800000u)));
    const IrU1 scaleUpNumber(ir.LogicalAnd(scaleUp.Value(), ir.LogicalNot(valueNan.Value())));
    const IrU1 scaleDownNumber(ir.LogicalAnd(scaleDown.Value(), ir.LogicalNot(valueNan.Value())));
    const IrU32 scaled(ir.Select(scaleUpNumber.Value(), up.Value(), ir.Select(scaleDownNumber.Value(), down.Value(), bits.Value())));
    const auto isZero = [&](IrU32 word) { return IrU1(ir.IEqual(ir.BitwiseAnd(word.Value(), ir.Constant(0x7fffffffu)), ir.Constant(0u))); };
    const IrU1 zero(ir.LogicalOr(isZero(denominator).Value(), isZero(numerator).Value()));
    const IrU32 result(ir.Select(zero.Value(), ir.Constant(0xffc00000u), scaled.Value()));
    writeOperand(inst.destination, &ir.BitCastF32(result.Value()));
    writeCompareResult(inst.destination2, IrU1(ir.LogicalOr(nearMax.Value(), ir.LogicalAnd(notDenormal.Value(), nearMin.Value()))));
    return true;
}

bool TranslationContext::vDivFmasF32(const RdnaInstruction& inst) {
    RdnaOperand vcc{};
    vcc.kind = RdnaOperandKind::VccLo;
    const IrU1 scale = readMask(vcc);
    IrValue* lhs = readOperand(sourceAt(inst, 0u), IrType::F32);
    IrValue* rhs = readOperand(sourceAt(inst, 1u), IrType::F32);
    IrValue* addend = readOperand(sourceAt(inst, 2u), IrType::F32);
    const auto exponent = [&](IrValue& value) {
        return IrU32(ir.Emit(IrOpcode::BitFieldUExtract, IrType::U32, {&ir.BitCastU32(value), &ir.Constant(23u), &ir.Constant(8u)}));
    };
    const IrU1 up(ir.Emit(IrOpcode::UGreaterThanEqual32, IrType::U1, {&exponent(*addend).Value(), &ir.Constant(128u)}));
    const std::uint32_t rounding = floatRoundMode(0u);
    if (float64) {
        IrValue& power = ir.Select(scale.Value(), ir.Select(up.Value(), ir.Constant(64u), ir.Constant(static_cast<std::uint32_t>(-64))), ir.Constant(0u));
        writeOperand(inst.destination, nanResultF32({lhs, rhs, addend}, &ir.Emit(IrOpcode::FPFmaScale32, IrType::F32, {lhs, rhs, addend, &power, &ir.Constant(rounding), &ir.Constant((f32DenormalFlush & 2u) != 0u ? 1u : 0u)}), &invalidProductF32(lhs, rhs)));
        return true;
    }
    if (rounding != 0u) {
        throw std::runtime_error("v_div_fmas_f32 at pc " + std::to_string(inst.programCounter) + " needs shaderFloat64 to round in a directed f32 round mode");
    }
    IrValue& power = ir.Emit(IrOpcode::SelectF32, IrType::F32, {&up.Value(), &ir.ConstantF32(18446744073709551616.0f), &ir.ConstantF32(5.42101086242752217e-20f)});
    IrValue& plain = ir.Emit(IrOpcode::FPFma32, IrType::F32, {lhs, rhs, addend});
    const IrU1 plainInfinite(ir.IEqual(ir.BitwiseAnd(ir.BitCastU32(plain), ir.Constant(0x7fffffffu)), ir.Constant(0x7f800000u)));
    const IrU1 rescale(ir.LogicalAnd(ir.LogicalNot(up.Value()), plainInfinite.Value()));
    IrValue& lhsMagnitude = ir.BitwiseAnd(ir.BitCastU32(*lhs), ir.Constant(0x7fffffffu));
    IrValue& rhsMagnitude = ir.BitwiseAnd(ir.BitCastU32(*rhs), ir.Constant(0x7fffffffu));
    const IrU1 lhsLarger(ir.UGreaterThan(lhsMagnitude, rhsMagnitude));
    IrValue& scaled = ir.Emit(IrOpcode::SelectF32, IrType::F32, {&lhsLarger.Value(), lhs, rhs});
    IrValue& other = ir.Emit(IrOpcode::SelectF32, IrType::F32, {&lhsLarger.Value(), rhs, lhs});
    IrValue& rescaled = ir.Emit(IrOpcode::FPFma32, IrType::F32, {&ir.Emit(IrOpcode::FPMul32, IrType::F32, {&scaled, &power}), &other,
        &ir.Emit(IrOpcode::FPMul32, IrType::F32, {addend, &power})});
    IrValue& afterwards = ir.Emit(IrOpcode::FPMul32, IrType::F32, {&plain, &power});
    IrValue& scaledResult = ir.Emit(IrOpcode::SelectF32, IrType::F32, {&rescale.Value(), &rescaled, &afterwards});
    IrValue& computed = ir.Emit(IrOpcode::SelectF32, IrType::F32, {&scale.Value(), &scaledResult, &plain});
    writeOperand(inst.destination, nanResultF32({lhs, rhs, addend}, &computed, &invalidProductF32(lhs, rhs)));
    return true;
}

bool TranslationContext::vDivFixupF32(const RdnaInstruction& inst) {
    const IrU32 quotient = readU32(sourceAt(inst, 0u));
    const IrU32 denominator = flushF32Denormal(readU32(sourceAt(inst, 1u)));
    const IrU32 numerator = flushF32Denormal(readU32(sourceAt(inst, 2u)));
    const auto magnitude = [&](IrU32 word) { return IrU32(ir.BitwiseAnd(word.Value(), ir.Constant(0x7fffffffu))); };
    const auto isNan = [&](IrU32 word) { return IrU1(ir.UGreaterThan(magnitude(word).Value(), ir.Constant(0x7f800000u))); };
    const auto isInf = [&](IrU32 word) { return IrU1(ir.IEqual(magnitude(word).Value(), ir.Constant(0x7f800000u))); };
    const auto isZero = [&](IrU32 word) { return IrU1(ir.IEqual(magnitude(word).Value(), ir.Constant(0u))); };
    const auto exponent = [&](IrU32 word) {
        return IrU32(ir.Emit(IrOpcode::BitFieldUExtract, IrType::U32, {&word.Value(), &ir.Constant(23u), &ir.Constant(8u)}));
    };
    const IrU32 sign(ir.BitwiseAnd(ir.BitwiseXor(denominator.Value(), numerator.Value()), ir.Constant(0x80000000u)));
    const IrU32 infinity(ir.BitwiseOr(sign.Value(), ir.Constant(0x7f800000u)));
    const std::uint32_t rounding = floatRoundMode(0u);
    IrU32 overflow = infinity;
    if (rounding != 0u) overflow = IrU32(ir.BitwiseOr(sign.Value(), roundedLimit(rounding, sign, ir.Constant(0x7f800000u), ir.Constant(0x7f7fffffu))));
    IrU32 tiny = sign;
    if (keepsDenormalResults(0x20u) && (rounding == 1u || rounding == 2u)) tiny = IrU32(ir.BitwiseOr(sign.Value(), roundedLimit(rounding, sign, ir.Constant(1u), ir.Constant(0u))));
    const IrU32 difference(ir.ISub(exponent(numerator).Value(), exponent(denominator).Value()));
    const IrU1 underflow(ir.Emit(IrOpcode::SLessThan32, IrType::U1, {&difference.Value(), &ir.Constant(static_cast<std::uint32_t>(-150))}));
    const IrU1 notFinite(ir.IEqual(ir.BitwiseAnd(quotient.Value(), ir.Constant(0x7f800000u)), ir.Constant(0x7f800000u)));
    IrU32 result(ir.BitwiseOr(sign.Value(), magnitude(quotient).Value()));
    result = IrU32(ir.Select(notFinite.Value(), overflow.Value(), result.Value()));
    result = IrU32(ir.Select(underflow.Value(), tiny.Value(), result.Value()));
    result = IrU32(ir.Select(ir.LogicalOr(isInf(denominator).Value(), isZero(numerator).Value()), sign.Value(), result.Value()));
    result = IrU32(ir.Select(ir.LogicalOr(isZero(denominator).Value(), isInf(numerator).Value()), infinity.Value(), result.Value()));
    const IrU1 invalid(ir.LogicalOr(ir.LogicalAnd(isZero(denominator).Value(), isZero(numerator).Value()), ir.LogicalAnd(isInf(denominator).Value(), isInf(numerator).Value())));
    result = IrU32(ir.Select(invalid.Value(), ir.Constant(0xffc00000u), result.Value()));
    result = IrU32(ir.Select(isNan(denominator).Value(), quietNan32(denominator).Value(), result.Value()));
    result = IrU32(ir.Select(isNan(numerator).Value(), quietNan32(numerator).Value(), result.Value()));
    writeOperand(inst.destination, &ir.BitCastF32(result.Value()));
    return true;
}

namespace {

std::uint32_t nativeUnaryF32Function(IrOpcode opcode) {
    switch (opcode) {
    case IrOpcode::FPRecip32:
    case IrOpcode::FPRecipIFlag32: return NativeUnaryF32::Rcp;
    case IrOpcode::FPRecipSqrt32: return NativeUnaryF32::Rsq;
    case IrOpcode::FPSqrt: return NativeUnaryF32::Sqrt;
    case IrOpcode::FPExp2: return NativeUnaryF32::Exp2;
    case IrOpcode::FPLog2: return NativeUnaryF32::Log2;
    default: return 0u;
    }
}

}

IrF32 TranslationContext::floatUnaryValue(const RdnaInstruction& inst, IrOpcode opcode) {
    const IrU32 bits = flushF32Denormal(readU32(sourceAt(inst, 0u)));
    const IrF32 argument(ir.BitCastF32(bits.Value()));
    const IrF32 device(ir.Emit(opcode, IrType::F32, {&argument.Value()}));
    const std::uint32_t function = nativeUnaryF32Function(opcode);
    if ((nativeUnaryF32 & function) != 0u && !bits.Value().HasImmediate() && !keepsDenormalResults(0x30u)) {
        if ((nativeUnaryF32 & (function << (ieeeMode ? NativeUnaryF32::QuietNanShift : NativeUnaryF32::KeptNanShift))) != 0u) return device;
        const IrU1 nan(ir.UGreaterThan(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffffffu)), ir.Constant(0x7f800000u)));
        return IrF32(ir.Select(nan.Value(), ir.BitCastF32(quietNan32(bits).Value()), device.Value()));
    }
    const auto [result, invalid] = unaryFloatSpecials(opcode, argument, device);
    const bool directedFract = opcode == IrOpcode::FPFract32 && floatRoundMode(0u) != 0u;
    const IrF32 value = directedFract ? IrF32(ir.BitCastF32(roundFractF32(bits, IrU32(ir.BitCastU32(result.Value())), floatRoundMode(0u)).Value())) : result;
    const IrU1 nan(ir.UGreaterThan(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffffffu)), ir.Constant(0x7f800000u)));
    const IrU32 special(ir.Select(nan.Value(), quietNan32(bits).Value(), ir.Constant(0xffc00000u)));
    return IrF32(ir.Select(ir.LogicalOr(nan.Value(), invalid.Value()), ir.BitCastF32(special.Value()), value.Value()));
}

IrU32 TranslationContext::roundFractF32(IrU32 argument, IrU32 result, std::uint32_t rounding) {
    const IrF32 magnitude(ir.Emit(IrOpcode::FPAbs32, IrType::F32, {&ir.BitCastF32(argument.Value())}));
    const IrU32 fraction(ir.BitCastU32(ir.Emit(IrOpcode::FPFract32, IrType::F32, {&magnitude.Value()})));
    const IrU32 complement(ir.BitCastU32(ir.Emit(IrOpcode::FPSub32, IrType::F32, {&ir.BitCastF32(ir.Constant(0x3f800000u)), &ir.BitCastF32(result.Value())})));
    const IrU1 negative(ir.INotEqual(ir.BitwiseAnd(argument.Value(), ir.Constant(0x80000000u)), ir.Constant(0u)));
    const IrU1 inexact(ir.LogicalAnd(negative.Value(), ir.INotEqual(fraction.Value(), ir.Constant(0u))));
    const IrU1 step(rounding == 1u ? ir.UGreaterThan(complement.Value(), fraction.Value()) : ir.ULessThan(complement.Value(), fraction.Value()));
    const IrU32 stepped(rounding == 1u ? ir.IAdd(result.Value(), ir.Constant(1u)) : ir.ISub(result.Value(), ir.Constant(1u)));
    const IrU32 rounded(ir.Select(ir.LogicalAnd(inexact.Value(), step.Value()), stepped.Value(), result.Value()));
    return IrU32(ir.Emit(IrOpcode::UMin32, IrType::U32, {&rounded.Value(), &ir.Constant(0x3f7fffffu)}));
}

bool TranslationContext::floatUnary(const RdnaInstruction& inst, IrOpcode opcode) {
    IrF32 value = floatUnaryValue(inst, opcode);
    RdnaOperand destination = inst.destination;
    const bool transcendental = opcode == IrOpcode::FPRecip32 || opcode == IrOpcode::FPRecipIFlag32 || opcode == IrOpcode::FPRecipSqrt32 || opcode == IrOpcode::FPSqrt || opcode == IrOpcode::FPLog2 || opcode == IrOpcode::FPExp2 || opcode == IrOpcode::FPCos;
    if (transcendental && destination.omod != 0u && !ieeeMode) {
        value = scaleF32Result(destination.omod, value, false);
        destination.omod = 0u;
    }
    writeOperand(destination, &value.Value());
    return true;
}

bool TranslationContext::floatUnaryClampInfinity(const RdnaInstruction& inst, IrOpcode opcode) {
    const IrU32 value(ir.BitCastU32(floatUnaryValue(inst, opcode).Value()));
    const IrU32 compared(opcode == IrOpcode::FPLog2 ? value : IrU32(ir.BitwiseOr(value.Value(), ir.Constant(0x80000000u))));
    const IrU1 infinite(ir.IEqual(compared.Value(), ir.Constant(0xff800000u)));
    const IrU32 clamped(ir.BitwiseOr(ir.BitwiseAnd(value.Value(), ir.Constant(0x80000000u)), ir.Constant(0x7f7fffffu)));
    writeOperand(inst.destination, &ir.BitCastF32(ir.Select(infinite.Value(), clamped.Value(), value.Value())));
    return true;
}

bool TranslationContext::floatUnaryZeroInfinity(const RdnaInstruction& inst, IrOpcode opcode) {
    const IrU32 value(ir.BitCastU32(floatUnaryValue(inst, opcode).Value()));
    const IrU1 infinite(ir.IEqual(ir.BitwiseAnd(value.Value(), ir.Constant(0x7fffffffu)), ir.Constant(0x7f800000u)));
    writeOperand(inst.destination, &ir.BitCastF32(ir.Select(infinite.Value(), ir.Constant(0u), value.Value())));
    return true;
}

bool TranslationContext::legacyMinMaxF32(const RdnaInstruction& inst, IrOpcode compare) {
    IrValue* lhs = readOperand(sourceAt(inst, 0u), IrType::F32);
    IrValue* rhs = readOperand(sourceAt(inst, 1u), IrType::F32);
    IrValue& takeLhs = ir.Emit(compare, IrType::U1, {lhs, rhs});
    writeOperand(inst.destination, &ir.BitCastF32(ir.Select(takeLhs, ir.BitCastU32(*lhs), ir.BitCastU32(*rhs))));
    return true;
}

IrValue* TranslationContext::directedF32(IrValue& delta, IrValue& coordinate, IrValue& base, bool productZeroSign) {
    const std::uint32_t rounding = floatMode.has_value() ? floatMode->floatMode & 3u : 0u;
    const std::uint32_t flushResult = (f32DenormalFlush & 2u) != 0u ? InterpolationFlushResult32 : 0u;
    const std::uint32_t mode = (ieeeMode ? InterpolationQuiet : 0u) | (rounding << InterpolationRound32Shift) | flushResult;
    IrValue* result = &ir.Emit(IrOpcode::FPInterpolateF32, IrType::F32, {&delta, &coordinate, &base, &ir.Constant(mode)});
    if (productZeroSign) {
        const IrU32 magnitude(ir.BitwiseAnd(ir.BitCastU32(*result), ir.Constant(0x7fffffffu)));
        const IrU32 sign(ir.BitwiseXor(ir.BitwiseAnd(ir.BitCastU32(delta), ir.Constant(0x80000000u)), ir.BitwiseAnd(ir.BitCastU32(coordinate), ir.Constant(0x80000000u))));
        const IrU32 resultSign(ir.BitwiseAnd(ir.BitCastU32(*result), ir.Constant(0x80000000u)));
        result = &ir.BitCastF32(ir.BitwiseOr(magnitude.Value(), ir.Select(ir.IEqual(magnitude.Value(), ir.Constant(0u)), sign.Value(), resultSign.Value())));
    }
    return result;
}

IrValue& TranslationContext::mulF32(IrValue& lhs, IrValue& rhs) {
    const std::uint32_t rounding = floatMode.has_value() ? floatMode->floatMode & 3u : 0u;
    return rounding != 0u ? *directedF32(lhs, rhs, ir.ConstantF32(0.0f), true) : ir.Emit(IrOpcode::FPMul32, IrType::F32, {&lhs, &rhs});
}

bool TranslationContext::floatBinary(const RdnaInstruction& inst, IrOpcode opcode, bool reverse) {
    std::array<IrValue*, 2> args{};
    for (std::uint32_t index = 0u; index < args.size(); ++index) {
        const RdnaOperand& operand = sourceAt(inst, reverse ? 1u - index : index);
        args[index] = readOperand(operand, IrOpcodeArgumentType(opcode, index));
    }
    const std::uint32_t rounding = floatMode.has_value() ? floatMode->floatMode & 3u : 0u;
    IrValue* result = nullptr;
    if (opcode == IrOpcode::FPMul32) {
        result = &mulF32(*args[0], *args[1]);
    } else if (rounding != 0u) {
        const IrF32 one(ir.ConstantF32(1.0f));
        if (opcode == IrOpcode::FPAdd32) result = directedF32(*args[0], one.Value(), *args[1]);
        if (opcode == IrOpcode::FPSub32) {
            IrValue* negated = &ir.BitCastF32(ir.BitwiseXor(ir.BitCastU32(*args[1]), ir.Constant(0x80000000u)));
            result = directedF32(*args[0], one.Value(), *negated);
        }
    }
    if (result == nullptr) result = &ir.Emit(opcode, IrOpcodeType(opcode), {args[0], args[1]});
    if (opcode == IrOpcode::FPMul32) result = &flushTinyProduct(args[0], args[1], result).Value();
    if (opcode == IrOpcode::FPAdd32) result = propagatedNanResultF32({args[0], args[1]}, result);
    if (opcode == IrOpcode::FPMul32) result = nanResultF32({args[0], args[1]}, result, nullptr, true);
    if (opcode == IrOpcode::FPSub32) {
        IrValue* negated = &ir.BitCastF32(ir.BitwiseXor(ir.BitCastU32(*args[1]), ir.Constant(0x80000000u)));
        result = reverse ? propagatedNanResultF32({negated, args[0]}, result) : propagatedNanResultF32({args[0], negated}, result);
    }
    writeOperand(inst.destination, result);
    return true;
}

bool TranslationContext::floatTernary(const RdnaInstruction& inst, IrOpcode opcode, bool accumulator, bool mix) {
    std::array<IrValue*, 3> args{};
    const bool skipMixNanPayload = opcode == IrOpcode::FPFma32 && (nanFast || ExactF32Arithmetic());
    for (std::uint32_t index = 0u; index < args.size(); ++index) {
        const RdnaOperand& operand = accumulator && index == 2u ? accumulatorOperand(inst) : sourceAt(inst, index);
        const IrType type = IrOpcodeArgumentType(opcode, index);
        args[index] = type == IrType::F32 && mix ? &readMixF32(operand, skipMixNanPayload).Value() : readOperand(operand, type);
    }
    const bool flushSeparateMad = opcode == IrOpcode::FPMad32 && (f32DenormalFlush & 2u) != 0u;
    const bool f32Sources = !mix || !(sourceAt(inst, 0u).opSelHi || sourceAt(inst, 1u).opSelHi || (!accumulator && sourceAt(inst, 2u).opSelHi));
    const std::uint32_t rounding = floatMode.has_value() ? floatMode->floatMode & 3u : 0u;
    const bool directed = rounding != 0u && (opcode == IrOpcode::FPFma32 || opcode == IrOpcode::FPMad32);
    IrValue* result = nullptr;
    if (directed) {
        if (opcode == IrOpcode::FPFma32) {
            result = directedF32(*args[0], *args[1], *args[2]);
        } else {
            const IrF32 one(ir.ConstantF32(1.0f));
            IrValue* product = &mulF32(*args[0], *args[1]);
            if (flushSeparateMad) product = &flushTinyProduct(args[0], args[1], product).Value();
            result = directedF32(*product, one.Value(), *args[2]);
        }
    }
    if (result == nullptr && flushSeparateMad) {
        IrValue* product = &flushTinyProduct(args[0], args[1], &ir.Emit(IrOpcode::FPMul32, IrType::F32, {args[0], args[1]})).Value();
        result = &ir.Emit(IrOpcode::FPAdd32, IrType::F32, {product, args[2]});
    }
    if (result == nullptr) result = &ir.Emit(opcode, IrOpcodeType(opcode), {args[0], args[1], args[2]});
    if (opcode == IrOpcode::FPFma32) result = &flushTinyProduct(args[0], args[1], result, args[2]).Value();
    const auto mayBeNanF32 = [](const IrValue* value) {
        const IrValue* resolved = value->Resolve();
        if (resolved->HasImmediate()) return (resolved->ImmediateU32() & 0x7fffffffu) > 0x7f800000u;
        if (resolved->Opcode() == IrOpcode::BitCastF32U32 && resolved->Argument(0)->Resolve()->HasImmediate()) {
            return (resolved->Argument(0)->Resolve()->ImmediateU32() & 0x7fffffffu) > 0x7f800000u;
        }
        return true;
    };
    if (opcode == IrOpcode::FPFma32 && !f32Sources && nanFast) {
        noteNan(ir.Emit(IrOpcode::FPIsNan32, IrType::U1, {result}), *result, NanCheckWord);
    } else if (opcode == IrOpcode::FPFma32 && !f32Sources && !ExactF32Arithmetic()) {
        IrValue& bits = ir.BitCastU32(*result);
        IrValue& nan = ir.UGreaterThan(ir.BitwiseAnd(bits, ir.Constant(0x7fffffffu)), ir.Constant(0x7f800000u));
        IrValue& invalid = invalidOperationF32({args[0], args[1], args[2]}, invalidProductF32(args[0], args[1]));
        result = &ir.BitCastF32(ir.Select(ir.LogicalAnd(nan, invalid), ir.Constant(0xffc00000u), bits));
    } else if (opcode == IrOpcode::FPMad32 && accumulator && (accumulatorOperand(inst).absolute || accumulatorOperand(inst).negate)) {
        IrValue* invalid = ExactF32Arithmetic() && !nanFast && mayBeNanF32(args[2]) && args[2] != args[0] && args[2] != args[1] ? &invalidProductF32(args[0], args[1], true) : nullptr;
        result = nanResultF32({args[0], args[1], args[2]}, result, invalid);
    } else if (opcode == IrOpcode::FPFma32 || flushSeparateMad) {
        std::array<IrValue*, 3> sources = args;
        if (ExactF32Arithmetic() && !nanFast) {
            for (std::uint32_t index = 0u; opcode == IrOpcode::FPFma32 && mix && index < (accumulator ? 2u : 3u); ++index) {
                sources[index] = &mixNanSourceF32(sourceAt(inst, index), IrF32(*args[index])).Value();
            }
        }
        IrValue* invalid = ExactF32Arithmetic() && !nanFast && mayBeNanF32(sources[2]) && sources[2] != sources[0] && sources[2] != sources[1] ? &invalidProductF32(args[0], args[1]) : nullptr;
        result = nanResultF32({sources[0], sources[1], sources[2]}, result, invalid);
    }
    RdnaOperand destination = inst.destination;
    if (opcode == IrOpcode::FPMad32 && destination.omod != 0u && !ieeeMode) {
        result = &scaleF32Result(destination.omod, IrF32(*result), true).Value();
        destination.omod = 0u;
    }
    writeOperand(destination, result);
    return true;
}

bool TranslationContext::ieeeMinMaxF32(const RdnaInstruction& inst, IrOpcode opcode) {
    const bool ternary = opcode == IrOpcode::FPMinTri32 || opcode == IrOpcode::FPMaxTri32 || opcode == IrOpcode::FPMedTri32;
    std::array<IrValue*, 3> args{};
    for (std::uint32_t index = 0u; index < (ternary ? 3u : 2u); ++index) args[index] = readOperand(sourceAt(inst, index), IrType::F32);
    const auto signaling = [&](IrValue* value) {
        IrValue& bits = ir.BitCastU32(*value);
        return &ir.LogicalAnd(ir.IEqual(ir.BitwiseAnd(bits, ir.Constant(0x7fc00000u)), ir.Constant(0x7f800000u)), ir.INotEqual(ir.BitwiseAnd(bits, ir.Constant(0x003fffffu)), ir.Constant(0u)));
    };
    const auto quiet = [&](IrValue* value) { return &ir.BitCastF32(ir.BitwiseOr(ir.BitCastU32(*value), ir.Constant(0x00400000u))); };
    const auto pair = [&](IrOpcode pairOpcode, IrValue* lhs, IrValue* rhs) {
        IrValue& plain = ir.Emit(pairOpcode, IrType::F32, {lhs, rhs});
        IrValue& rhsChecked = ir.Emit(IrOpcode::SelectF32, IrType::F32, {signaling(rhs), quiet(rhs), &plain});
        return &ir.Emit(IrOpcode::SelectF32, IrType::F32, {signaling(lhs), quiet(lhs), &rhsChecked});
    };
    IrValue* result = nullptr;
    if (opcode == IrOpcode::FPMin32 || opcode == IrOpcode::FPMax32) {
        result = pair(opcode, args[0], args[1]);
    } else if (opcode == IrOpcode::FPMinTri32 || opcode == IrOpcode::FPMaxTri32) {
        const auto pairOpcode = opcode == IrOpcode::FPMinTri32 ? IrOpcode::FPMin32 : IrOpcode::FPMax32;
        result = pair(pairOpcode, pair(pairOpcode, args[0], args[1]), args[2]);
    } else {
        const auto isNan = [&](IrValue* value) { return &ir.Emit(IrOpcode::FPIsNan32, IrType::U1, {value}); };
        IrValue& anyNan = ir.LogicalOr(ir.LogicalOr(*isNan(args[0]), *isNan(args[1])), *isNan(args[2]));
        IrValue* minimum = pair(IrOpcode::FPMin32, pair(IrOpcode::FPMin32, args[0], args[1]), args[2]);
        IrValue& median = ir.Emit(IrOpcode::FPMedTri32, IrType::F32, {args[0], args[1], args[2]});
        result = &ir.Emit(IrOpcode::SelectF32, IrType::F32, {&anyNan, minimum, &median});
    }
    writeOperand(inst.destination, result);
    return true;
}

IrU32 TranslationContext::orderF16Bits(const IrU32& bits) {
    IrValue& nonnegative = ir.ULessThan(bits.Value(), ir.Constant(0x8000u));
    IrValue& reflected = ir.ISub(ir.Constant(0x7fffu), bits.Value());
    return IrU32(ir.Select(nonnegative, bits.Value(), reflected));
}

IrU32 TranslationContext::minKeyF16Bits(const IrU32& bits) {
    IrValue& shifted = ir.ISub(bits.Value(), ir.Constant(0x8000u));
    IrValue& negNonNan = ir.Emit(IrOpcode::ULessThanEqual32, IrType::U1, {&shifted, &ir.Constant(0x7c00u)});
    return IrU32(ir.Select(negNonNan, ir.BitwiseNot(shifted), bits.Value()));
}

IrU32 TranslationContext::maxKeyF16Bits(const IrU32& bits) {
    IrValue& magnitude = ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffu));
    IrValue& posNonNan = ir.Emit(IrOpcode::ULessThanEqual32, IrType::U1, {&bits.Value(), &ir.Constant(0x7c00u)});
    return IrU32(ir.Select(posNonNan, bits.Value(), ir.BitwiseNot(magnitude)));
}

IrU32 TranslationContext::minMaxF16Pair(bool maxValue, const IrU32& lhs, const IrU32& rhs) {
    const IrU32 lhsKey = maxValue ? maxKeyF16Bits(lhs) : minKeyF16Bits(lhs);
    const IrU32 rhsKey = maxValue ? maxKeyF16Bits(rhs) : minKeyF16Bits(rhs);
    const IrOpcode nanCompare = maxValue ? IrOpcode::SLessThan32 : IrOpcode::SGreaterThan32;
    IrValue& nanLimit = ir.Constant(maxValue ? 0xffff83ffu : 0x7c00u);
    const IrU1 rhsNan(ir.Emit(nanCompare, IrType::U1, {&rhsKey.Value(), &nanLimit}));
    const IrU1 ordered(ir.Emit(maxValue ? IrOpcode::SGreaterThanEqual32 : IrOpcode::SLessThan32, IrType::U1, {&lhsKey.Value(), &rhsKey.Value()}));
    IrU32 result(ir.Select(ir.LogicalOr(ordered.Value(), rhsNan.Value()), lhs.Value(), rhs.Value()));
    if (ieeeMode) {
        const IrU1 lhsNan(ir.Emit(nanCompare, IrType::U1, {&lhsKey.Value(), &nanLimit}));
        const auto isSnan = [&](const IrU1& nan, const IrU32& bits) {
            return IrU1(ir.LogicalAnd(nan.Value(), ir.IEqual(ir.BitwiseAnd(bits.Value(), ir.Constant(0x0200u)), ir.Constant(0u))));
        };
        result = IrU32(ir.Select(isSnan(rhsNan, rhs).Value(), quietNan16(rhs).Value(), result.Value()));
        result = IrU32(ir.Select(isSnan(lhsNan, lhs).Value(), quietNan16(lhs).Value(), result.Value()));
    }
    return result;
}

bool TranslationContext::minMaxF16(const RdnaInstruction& inst, IrOpcode opcode) {
    const bool ternary = opcode == IrOpcode::FPMinTri32 || opcode == IrOpcode::FPMaxTri32 || opcode == IrOpcode::FPMedTri32;
    std::array<IrU32, 3> args{};
    for (std::uint32_t index = 0u; index < (ternary ? 3u : 2u); ++index) {
        args[index] = readF16Bits(sourceAt(inst, index));
        if (floatMode.has_value() && (floatMode->floatMode & 0x40u) == 0u) {
            const IrU1 tiny(ir.ULessThan(ir.BitwiseAnd(args[index].Value(), ir.Constant(0x7fffu)), ir.Constant(0x0400u)));
            args[index] = IrU32(ir.Select(tiny.Value(), ir.BitwiseAnd(args[index].Value(), ir.Constant(0x8000u)), args[index].Value()));
        }
    }
    IrU32 result;
    if (!ternary) {
        result = minMaxF16Pair(opcode == IrOpcode::FPMax32, args[0], args[1]);
    } else {
        const bool maxTri = opcode == IrOpcode::FPMaxTri32;
        const auto keyOp = [&](IrOpcode keyOpcode, const IrU32& lhs, const IrU32& rhs) {
            return IrU32(ir.Emit(keyOpcode, IrType::U32, {&lhs.Value(), &rhs.Value()}));
        };
        std::array<IrU32, 3> keys{};
        for (std::uint32_t index = 0u; index < 3u; ++index) {
            keys[index] = maxTri ? maxKeyF16Bits(args[index]) : minKeyF16Bits(args[index]);
        }
        const IrOpcode nanCompare = maxTri ? IrOpcode::SLessThan32 : IrOpcode::SGreaterThan32;
        IrValue& nanLimit = ir.Constant(maxTri ? 0xffff83ffu : 0x7c00u);
        IrU32 chosenKey;
        if (opcode == IrOpcode::FPMedTri32) {
            const IrU32 lo01 = keyOp(IrOpcode::SMin32, keys[0], keys[1]);
            const IrU32 hi01 = keyOp(IrOpcode::SMax32, keys[0], keys[1]);
            const IrU32 minKey = keyOp(IrOpcode::SMin32, lo01, keys[2]);
            const IrU32 maxKey = keyOp(IrOpcode::SMax32, hi01, keys[2]);
            IrValue& sum = ir.IAdd(ir.IAdd(keys[0].Value(), keys[1].Value()), keys[2].Value());
            IrValue& extremes = ir.IAdd(minKey.Value(), maxKey.Value());
            IrValue& medKey = ir.ISub(sum, extremes);
            const IrU1 anyNan(ir.Emit(IrOpcode::SGreaterThan32, IrType::U1, {&maxKey.Value(), &nanLimit}));
            chosenKey = IrU32(ir.Select(anyNan.Value(), minKey.Value(), medKey));
        } else {
            const IrOpcode pickOp = maxTri ? IrOpcode::SMax32 : IrOpcode::SMin32;
            chosenKey = keyOp(pickOp, keyOp(pickOp, keys[0], keys[1]), keys[2]);
        }
        const IrU1 allNan(ir.Emit(nanCompare, IrType::U1, {&chosenKey.Value(), &nanLimit}));
        result = IrU32(ir.Select(allNan.Value(), args[0].Value(), orderF16Bits(chosenKey).Value()));
        if (ieeeMode) {
            std::array<IrU1, 3> nans{};
            std::array<IrU1, 3> snans{};
            for (std::uint32_t index = 0u; index < 3u; ++index) {
                nans[index] = IrU1(ir.Emit(nanCompare, IrType::U1, {&keys[index].Value(), &nanLimit}));
                snans[index] = IrU1(ir.LogicalAnd(nans[index].Value(), ir.IEqual(ir.BitwiseAnd(args[index].Value(), ir.Constant(0x0200u)), ir.Constant(0u))));
            }
            const IrU1 abSnan(ir.LogicalOr(snans[0].Value(), snans[1].Value()));
            IrValue& abQuiet = ir.Select(snans[0].Value(), quietNan16(args[0]).Value(), quietNan16(args[1]).Value());
            IrValue& abResolved = ir.Select(nans[2].Value(), abQuiet, args[2].Value());
            result = IrU32(ir.Select(abSnan.Value(), abResolved, result.Value()));
            result = IrU32(ir.Select(snans[2].Value(), quietNan16(args[2]).Value(), result.Value()));
        }
    }
    write16Bits(inst.destination, clampF16Bits(inst.destination, result));
    return true;
}

bool TranslationContext::vFmaLegacyF32(const RdnaInstruction& inst, bool accumulate) {
    IrValue* lhs = readOperand(sourceAt(inst, 0u), IrType::F32);
    IrValue* rhs = readOperand(sourceAt(inst, 1u), IrType::F32);
    IrValue* addend = readOperand(accumulate ? accumulatorOperand(inst) : sourceAt(inst, 2u), IrType::F32);
    const auto isZero = [&](IrValue* value) { return IrU1(ir.IEqual(ir.BitwiseAnd(ir.BitCastU32(*value), ir.Constant(0x7fffffffu)), ir.Constant(0u))); };
    const IrU1 zero(ir.LogicalOr(isZero(lhs).Value(), isZero(rhs).Value()));
    const auto factor = [&](IrValue* value) { return &ir.Emit(IrOpcode::SelectF32, IrType::F32, {&zero.Value(), &ir.ConstantF32(0.0f), value}); };
    IrValue* lhsFactor = factor(lhs);
    IrValue* rhsFactor = factor(rhs);
    const std::uint32_t rounding = floatRoundMode(0u);
    const IrF32 none(ir.ConstantF32(0.0f));
    const IrF32 unit(ir.ConstantF32(1.0f));
    IrValue* rounded = rounding != 0u ? directedF32(*lhsFactor, *rhsFactor, none.Value(), true) : &ir.Emit(IrOpcode::FPMul32, IrType::F32, {lhsFactor, rhsFactor});
    IrValue* product = &flushTinyProduct(lhsFactor, rhsFactor, rounded).Value();
    const IrU1 zeroSum(ir.LogicalAnd(isZero(product).Value(), isZero(addend).Value()));
    IrValue& signs = rounding == 2u ? ir.BitwiseOr(ir.BitCastU32(*product), ir.BitCastU32(*addend)) : ir.BitwiseAnd(ir.BitCastU32(*product), ir.BitCastU32(*addend));
    IrValue& zeroSumBits = ir.BitwiseAnd(signs, ir.Constant(0x80000000u));
    IrValue* added = rounding != 0u ? directedF32(*product, unit.Value(), *addend) : &ir.Emit(IrOpcode::FPAdd32, IrType::F32, {product, addend});
    IrValue* sum = &ir.Emit(IrOpcode::SelectF32, IrType::F32, {&zeroSum.Value(), &ir.BitCastF32(zeroSumBits), added});
    IrValue* value = nanResultF32({lhsFactor, rhsFactor, addend}, sum, &invalidProductF32(lhsFactor, rhsFactor));
    RdnaOperand destination = inst.destination;
    if (destination.omod != 0u && !ieeeMode) {
        value = &scaleF32Result(destination.omod, IrF32(*value), true).Value();
    }
    destination.omod = 0u;
    writeOperand(destination, value);
    return true;
}

bool TranslationContext::vFrexpMantF32(const RdnaInstruction& inst) {
    const IrU32 bits = flushF32Denormal(readU32(sourceAt(inst, 0u)));
    const IrU32 exponent(ir.Emit(IrOpcode::BitFieldUExtract, IrType::U32, {&bits.Value(), &ir.Constant(23u), &ir.Constant(8u)}));
    const IrU32 mantissa(ir.BitwiseAnd(bits.Value(), ir.Constant(0x007fffffu)));
    const IrU32 sign(ir.BitwiseAnd(bits.Value(), ir.Constant(0x80000000u)));
    const IrU32 base(ir.BitwiseOr(sign.Value(), ir.Constant(0x3f000000u)));
    const IrU32 normal(ir.BitwiseOr(base.Value(), mantissa.Value()));
    const IrU32 msb(ir.Emit(IrOpcode::FindUMsb32, IrType::U32, {&mantissa.Value()}));
    const IrU32 shift(ir.ISub(ir.Constant(23u), msb.Value()));
    const IrU32 fraction(ir.BitwiseAnd(ir.ShiftLeftLogical(mantissa.Value(), shift.Value()), ir.Constant(0x007fffffu)));
    const IrU32 subnormal(ir.BitwiseOr(base.Value(), fraction.Value()));
    const IrU1 zero(ir.IEqual(mantissa.Value(), ir.Constant(0u)));
    const IrU1 exponentNonZero(ir.INotEqual(exponent.Value(), ir.Constant(0u)));
    const IrU32 zeroOrSubnormal(ir.Select(zero.Value(), bits.Value(), subnormal.Value()));
    const IrU32 finite(ir.Select(exponentNonZero.Value(), normal.Value(), zeroOrSubnormal.Value()));
    const IrU1 exponentAllOnes(ir.IEqual(exponent.Value(), ir.Constant(0xffu)));
    const IrU32 special(ir.Select(zero.Value(), bits.Value(), quietNan32(bits).Value()));
    const IrU32 result(ir.Select(exponentAllOnes.Value(), special.Value(), finite.Value()));
    writeOperand(inst.destination, &ir.BitCastF32(result.Value()));
    return true;
}

bool TranslationContext::vLdexpF32(const RdnaInstruction& inst) {
    const IrU32 bits = readU32(sourceAt(inst, 0u));
    const IrU32 offset = readU32(sourceAt(inst, 1u));
    const IrU32 sign(ir.BitwiseAnd(bits.Value(), ir.Constant(0x80000000u)));
    const IrU32 exponent(ir.Emit(IrOpcode::BitFieldUExtract, IrType::U32, {&bits.Value(), &ir.Constant(23u), &ir.Constant(8u)}));
    const IrU32 clamped(ir.Emit(IrOpcode::SMax32, IrType::U32, {&ir.Emit(IrOpcode::SMin32, IrType::U32, {&offset.Value(), &ir.Constant(512u)}), &ir.Constant(static_cast<std::uint32_t>(-512))}));
    IrValue& overflow = f32OverflowBits(sign.Value());
    const std::uint32_t denorm32 = floatMode.has_value() ? (floatMode->floatMode >> 4u) & 3u : 0u;
    const std::uint32_t roundMode = floatMode.has_value() ? floatMode->floatMode & 3u : 0u;
    if (denorm32 != 0u) {
        const IrU32 mantissa(ir.BitwiseAnd(bits.Value(), ir.Constant(0x007fffffu)));
        const IrU1 isSubnormal(ir.IEqual(exponent.Value(), ir.Constant(0u)));
        const IrU32 sig(ir.Select(isSubnormal.Value(), mantissa.Value(), ir.BitwiseOr(mantissa.Value(), ir.Constant(0x00800000u))));
        const IrU32 msb(ir.Emit(IrOpcode::FindUMsb32, IrType::U32, {&sig.Value()}));
        const IrU32 normShift(ir.ISub(ir.Constant(23u), msb.Value()));
        const IrU32 sigNorm(ir.ShiftLeftLogical(sig.Value(), normShift.Value()));
        const IrU32 effExp(ir.Select(isSubnormal.Value(), ir.Constant(1u), exponent.Value()));
        const IrU32 expNorm(ir.ISub(ir.IAdd(effExp.Value(), clamped.Value()), normShift.Value()));
        const IrU32 normResult(ir.BitwiseOr(sign.Value(), ir.BitwiseOr(ir.ShiftLeftLogical(expNorm.Value(), ir.Constant(23u)), ir.BitwiseAnd(sigNorm.Value(), ir.Constant(0x007fffffu)))));
        const IrU32 underShiftRaw(ir.ISub(ir.Constant(1u), expNorm.Value()));
        const IrU32 underShift(ir.Emit(IrOpcode::SMin32, IrType::U32, {&ir.Emit(IrOpcode::SMax32, IrType::U32, {&underShiftRaw.Value(), &ir.Constant(1u)}), &ir.Constant(25u)}));
        const IrU32 unrounded(ir.ShiftRightLogical(sigNorm.Value(), underShift.Value()));
        const IrU32 half(ir.ShiftLeftLogical(ir.Constant(1u), ir.ISub(underShift.Value(), ir.Constant(1u))));
        const IrU32 remMask(ir.BitwiseOr(ir.ISub(half.Value(), ir.Constant(1u)), half.Value()));
        const IrU32 rem(ir.BitwiseAnd(sigNorm.Value(), remMask.Value()));
        const IrU1 remGreater(ir.UGreaterThan(rem.Value(), half.Value()));
        const IrU1 remEqual(ir.IEqual(rem.Value(), half.Value()));
        const IrU1 lsbOdd(ir.INotEqual(ir.BitwiseAnd(unrounded.Value(), ir.Constant(1u)), ir.Constant(0u)));
        IrValue* roundUp = &ir.LogicalOr(remGreater.Value(), ir.LogicalAnd(remEqual.Value(), lsbOdd.Value()));
        if (roundMode == 1u) roundUp = &ir.LogicalAnd(ir.INotEqual(rem.Value(), ir.Constant(0u)), ir.IEqual(sign.Value(), ir.Constant(0u)));
        else if (roundMode == 2u) roundUp = &ir.LogicalAnd(ir.INotEqual(rem.Value(), ir.Constant(0u)), ir.INotEqual(sign.Value(), ir.Constant(0u)));
        const IrU32 magnitude(roundMode == 3u ? unrounded : IrU32(ir.Select(*roundUp, ir.IAdd(unrounded.Value(), ir.Constant(1u)), unrounded.Value())));
        const IrU32 subResult(ir.BitwiseOr(sign.Value(), magnitude.Value()));
        IrU32 result(ir.Select(ir.Emit(IrOpcode::SGreaterThanEqual32, IrType::U1, {&expNorm.Value(), &ir.Constant(255u)}), overflow, normResult.Value()));
        result = IrU32(ir.Select(ir.Emit(IrOpcode::SLessThanEqual32, IrType::U1, {&expNorm.Value(), &ir.Constant(0u)}), (denorm32 & 2u) != 0u ? subResult.Value() : sign.Value(), result.Value()));
        const IrU1 zero((denorm32 & 1u) != 0u ? ir.IEqual(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffffffu)), ir.Constant(0u)) : ir.IEqual(exponent.Value(), ir.Constant(0u)));
        result = IrU32(ir.Select(zero.Value(), sign.Value(), result.Value()));
        const IrU1 nan(ir.UGreaterThan(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffffffu)), ir.Constant(0x7f800000u)));
        result = IrU32(ir.Select(ir.IEqual(exponent.Value(), ir.Constant(0xffu)), ir.Select(nan.Value(), quietNan32(bits).Value(), bits.Value()), result.Value()));
        writeOperand(inst.destination, &ir.BitCastF32(result.Value()));
        return true;
    }
    const IrU32 scaled(ir.IAdd(exponent.Value(), clamped.Value()));
    const IrU32 normal(ir.BitwiseOr(ir.BitwiseAnd(bits.Value(), ir.Constant(0x807fffffu)), ir.ShiftLeftLogical(scaled.Value(), ir.Constant(23u))));
    IrU32 result(ir.Select(ir.Emit(IrOpcode::SGreaterThanEqual32, IrType::U1, {&scaled.Value(), &ir.Constant(255u)}), overflow, normal.Value()));
    result = IrU32(ir.Select(ir.Emit(IrOpcode::SLessThanEqual32, IrType::U1, {&scaled.Value(), &ir.Constant(0u)}), sign.Value(), result.Value()));
    const IrU1 nan(ir.UGreaterThan(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffffffu)), ir.Constant(0x7f800000u)));
    result = IrU32(ir.Select(ir.IEqual(exponent.Value(), ir.Constant(0xffu)), ir.Select(nan.Value(), quietNan32(bits).Value(), bits.Value()), result.Value()));
    result = IrU32(ir.Select(ir.IEqual(exponent.Value(), ir.Constant(0u)), sign.Value(), result.Value()));
    writeOperand(inst.destination, &ir.BitCastF32(result.Value()));
    return true;
}

bool TranslationContext::vDot2cF32F16(const RdnaInstruction& inst) {
    RdnaOperand lhs = sourceAt(inst, 0u);
    lhs.opSel = false;
    lhs.opSelHi = true;
    RdnaOperand rhs = sourceAt(inst, 1u);
    rhs.opSel = false;
    rhs.opSelHi = true;
    return float16Dot2(inst, lhs, rhs, readU32(accumulatorOperand(inst)));
}

bool TranslationContext::vDot2F32F16(const RdnaInstruction& inst) {
    return float16Dot2(inst, sourceAt(inst, 0u), sourceAt(inst, 1u), readU32(sourceAt(inst, 2u)));
}

bool TranslationContext::float16Dot2(const RdnaInstruction& inst, const RdnaOperand& lhs, const RdnaOperand& rhs, IrU32 accumulator) {
    const auto packed = [&](const RdnaOperand& operand) {
        const IrU32 source = readF16SourceBits(operand);
        const auto half = [&](bool highLane) {
            const bool selectHigh = highLane ? operand.opSelHi : operand.opSel;
            IrU32 bits(selectHigh ? ir.ShiftRightLogical(source.Value(), ir.Constant(16u)) : ir.BitwiseAnd(source.Value(), ir.Constant(0xffffu)));
            if (highLane ? operand.negateHi : operand.negate) {
                bits = IrU32(ir.BitwiseXor(bits.Value(), ir.Constant(0x8000u)));
            }
            return bits;
        };
        return IrU32(ir.BitwiseOr(half(false).Value(), ir.ShiftLeftLogical(half(true).Value(), ir.Constant(16u))));
    };
    const IrU32 a = packed(lhs);
    const IrU32 b = packed(rhs);
    const IrU32 result(ir.Emit(IrOpcode::FPDot2F32F16, IrType::U32, {&a.Value(), &b.Value(), &accumulator.Value()}));
    RdnaOperand destination = inst.destination;
    destination.clamp = false;
    writeOperand(destination, &ir.BitCastF32(result.Value()));
    return true;
}

bool TranslationContext::vCubeidF32(const RdnaInstruction& inst) {
    return floatCube(inst, 0u);
}

bool TranslationContext::vCubescF32(const RdnaInstruction& inst) {
    return floatCube(inst, 1u);
}

bool TranslationContext::vCubetcF32(const RdnaInstruction& inst) {
    return floatCube(inst, 2u);
}

bool TranslationContext::vCubemaF32(const RdnaInstruction& inst) {
    return floatCube(inst, 3u);
}

bool TranslationContext::floatCube(const RdnaInstruction& inst, std::uint32_t resultKind) {
    const IrF32 x(ir.BitCastF32(readU32(sourceAt(inst, 0u)).Value()));
    const IrF32 y(ir.BitCastF32(readU32(sourceAt(inst, 1u)).Value()));
    const IrF32 z(ir.BitCastF32(readU32(sourceAt(inst, 2u)).Value()));
    const IrF32 nx(ir.BitCastF32(ir.BitwiseXor(ir.BitCastU32(x.Value()), ir.Constant(0x80000000u))));
    const IrF32 ny(ir.BitCastF32(ir.BitwiseXor(ir.BitCastU32(y.Value()), ir.Constant(0x80000000u))));
    const IrF32 nz(ir.BitCastF32(ir.BitwiseXor(ir.BitCastU32(z.Value()), ir.Constant(0x80000000u))));
    const auto exponentZero = [&](IrF32 value) {
        return IrU1(ir.IEqual(ir.BitwiseAnd(ir.BitCastU32(value.Value()), ir.Constant(0x7f800000u)), ir.Constant(0u)));
    };
    const auto flushed = [&](IrF32 value) {
        return IrF32(ir.BitCastF32(ir.Select(exponentZero(value).Value(), ir.Constant(0u), ir.BitCastU32(value.Value()))));
    };
    const auto magnitude = [&](IrF32 value) {
        return IrF32(ir.BitCastF32(ir.BitwiseAnd(ir.BitCastU32(value.Value()), ir.Constant(0x7fffffffu))));
    };
    const IrF32 fx = flushed(x);
    const IrF32 fy = flushed(y);
    const IrF32 fz = flushed(z);
    const IrF32 ax = magnitude(fx);
    const IrF32 ay = magnitude(fy);
    const IrF32 az = magnitude(fz);
    const IrU1 zDominatesX(ir.Emit(IrOpcode::FPOrdGreaterThanEqual32, IrType::U1, {&az.Value(), &ax.Value()}));
    const IrU1 zDominatesY(ir.Emit(IrOpcode::FPOrdGreaterThanEqual32, IrType::U1, {&az.Value(), &ay.Value()}));
    const IrU1 zFace(ir.LogicalAnd(zDominatesX.Value(), zDominatesY.Value()));
    const IrU1 yFace(ir.Emit(IrOpcode::FPOrdGreaterThanEqual32, IrType::U1, {&ay.Value(), &ax.Value()}));
    const IrU1 xNegative(ir.Emit(IrOpcode::FPOrdLessThan32, IrType::U1, {&fx.Value(), &ir.ConstantF32(0.0f)}));
    const IrU1 yNegative(ir.Emit(IrOpcode::FPOrdLessThan32, IrType::U1, {&fy.Value(), &ir.ConstantF32(0.0f)}));
    const IrU1 zNegative(ir.Emit(IrOpcode::FPOrdLessThan32, IrType::U1, {&fz.Value(), &ir.ConstantF32(0.0f)}));
    const auto selectFace = [&](IrF32 xValue, IrF32 yValue, IrF32 zValue) {
        return selectF32(zFace, zValue, selectF32(yFace, yValue, xValue));
    };
    IrF32 result(ir.ConstantF32(0.0f));
    switch (resultKind) {
        case 0u: {
            const IrF32 xResult = selectF32(xNegative, IrF32(ir.ConstantF32(1.0f)), IrF32(ir.ConstantF32(0.0f)));
            const IrF32 yResult = selectF32(yNegative, IrF32(ir.ConstantF32(3.0f)), IrF32(ir.ConstantF32(2.0f)));
            const IrF32 zResult = selectF32(zNegative, IrF32(ir.ConstantF32(5.0f)), IrF32(ir.ConstantF32(4.0f)));
            result = selectFace(xResult, yResult, zResult);
            break;
        }
        case 1u: {
            const IrF32 xResult = selectF32(xNegative, z, nz);
            const IrF32 zResult = selectF32(zNegative, nx, x);
            result = selectFace(xResult, x, zResult);
            break;
        }
        case 2u:
            result = selectFace(ny, selectF32(yNegative, nz, z), ny);
            break;
        case 3u: {
            const IrF32 major = selectFace(x, y, z);
            const IrF32 twice(ir.Emit(IrOpcode::FPMul32, IrType::F32, {&major.Value(), &ir.ConstantF32(2.0f)}));
            const IrU1 nan(ir.UGreaterThan(ir.BitCastU32(magnitude(major).Value()), ir.Constant(0x7f800000u)));
            const std::uint32_t rounding = floatRoundMode(0u);
            const IrU32 sign(ir.BitwiseAnd(ir.BitCastU32(major.Value()), ir.Constant(0x80000000u)));
            const IrF32 zero(rounding == 2u ? IrF32(ir.BitCastF32(sign.Value())) : IrF32(ir.ConstantF32(0.0f)));
            IrF32 scaled = twice;
            if (rounding != 0u) {
                const IrU1 overflow(ir.LogicalAnd(ir.ULessThan(ir.BitCastU32(magnitude(major).Value()), ir.Constant(0x7f800000u)), ir.IEqual(ir.BitCastU32(magnitude(twice).Value()), ir.Constant(0x7f800000u))));
                const IrF32 limit(ir.BitCastF32(ir.BitwiseOr(sign.Value(), roundedLimit(rounding, sign, ir.Constant(0x7f800000u), ir.Constant(0x7f7fffffu)))));
                scaled = selectF32(overflow, limit, twice);
            }
            result = selectF32(nan, major, selectF32(exponentZero(major), zero, scaled));
            break;
        }
        default:
            throw std::runtime_error("invalid cube result kind");
    }
    const IrU32 bits(ir.BitCastU32(result.Value()));
    const IrU1 nan(ir.UGreaterThan(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffffffu)), ir.Constant(0x7f800000u)));
    result = IrF32(ir.BitCastF32(ir.Select(nan.Value(), quietNan32(bits).Value(), bits.Value())));
    RdnaOperand destination = inst.destination;
    if (destination.omod != 0u && !ieeeMode) {
        result = scaleF32Result(destination.omod, result, true);
    }
    destination.omod = 0u;
    writeOperand(destination, &result.Value());
    return true;
}

}
