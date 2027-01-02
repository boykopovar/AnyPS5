#include "Translation/TranslationContext.hpp"
#include <array>
#include <cstdint>

namespace ShaderRecompiler {

IrU64 TranslationContext::readF64(const RdnaOperand& operand) {
    const std::array<IrU32, 2> bits = readF64Bits(operand);
    return IrU64(ir.ConstructU64(bits[0].Value(), bits[1].Value()));
}

bool TranslationContext::float64Operation(const RdnaInstruction& inst, IrOpcode opcode) {
    const bool arithmetic = opcode == IrOpcode::FPAdd64 || opcode == IrOpcode::FPMul64 || opcode == IrOpcode::FPFma64;
    const std::size_t count = IrOpcodeOperandCount(opcode);
    std::array<IrValue*, 3> args{};
    std::array<IrU32, 2> source{};
    for (std::uint32_t index = 0u; index < count; ++index) {
        const RdnaOperand& operand = sourceAt(inst, index);
        switch (IrOpcodeArgumentType(opcode, index)) {
            case IrType::U64: {
                const std::array<IrU32, 2> bits = opcode == IrOpcode::FPFrexpExp64 || arithmetic ? flushF64Bits(readF64Bits(operand), 0x40u) : readF64Bits(operand);
                if (index == 0u) source = bits;
                args[index] = &ir.ConstructU64(bits[0].Value(), bits[1].Value());
                break;
            }
            case IrType::F32: args[index] = readOperand(operand, IrType::F32); break;
            default: args[index] = &readU32(operand).Value(); break;
        }
    }
    const IrType type = IrOpcodeType(opcode);
    const std::uint32_t rounding64 = floatMode.has_value() && arithmetic ? (floatMode->floatMode >> 2u) & 3u : 0u;
    const bool roundedFma = rounding64 != 0u && opcode == IrOpcode::FPFma64;
    IrValue* result = roundedFma ? &ir.Emit(IrOpcode::FPFmaRound64, type, {args[0], args[1], args[2], &ir.Constant(rounding64 | ((floatMode->floatMode & 0x80u) == 0u ? 4u : 0u))})
        : rounding64 != 0u ? &ir.Emit(opcode == IrOpcode::FPAdd64 ? IrOpcode::FPAddRound64 : IrOpcode::FPMulRound64, type, {args[0], args[1], &ir.Constant(rounding64)})
        : count == 1u ? &ir.Emit(opcode, type, {args[0]}) : count == 2u ? &ir.Emit(opcode, type, {args[0], args[1]}) : &ir.Emit(opcode, type, {args[0], args[1], args[2]});
    if (arithmetic) result = &nanResultF64(*args[0], *args[1], args[2], roundedFma ? *result : flushTinyF64Result(opcode, *args[0], *args[1], args[2], *result, rounding64));
    if (opcode == IrOpcode::FPTrigPreop64) result = &flushTinyF64Result(opcode, *args[0], *args[1], nullptr, *result, 0u);
    if (type == IrType::U64) {
        writeF64Result(inst.destination, *result);
        return true;
    }
    RdnaOperand destination = inst.destination;
    if (!floatMode.has_value()) destination.omod = 0u;
    const std::uint32_t rounding = floatMode.has_value() ? floatMode->floatMode & 3u : 0u;
    if (opcode == IrOpcode::ConvertF32F64 && rounding != 0u) {
        IrValue& high = ir.BitwiseAnd(source[1].Value(), ir.Constant(0x7fffffffu));
        IrValue& sign = ir.BitwiseAnd(source[1].Value(), ir.Constant(0x80000000u));
        IrValue& exponent = ir.ShiftRightLogical(high, ir.Constant(20u));
        IrValue& fraction = ir.BitwiseAnd(high, ir.Constant(0x000fffffu));
        IrValue& mantissa = ir.BitwiseOr(ir.ShiftLeftLogical(fraction, ir.Constant(3u)), ir.ShiftRightLogical(source[0].Value(), ir.Constant(29u)));
        IrValue& significand = ir.BitwiseOr(mantissa, ir.Constant(0x00800000u));
        IrValue& distance = ir.ISub(ir.Constant(897u), exponent);
        IrValue& shift = ir.Select(ir.UGreaterThan(distance, ir.Constant(31u)), ir.Constant(31u), distance);
        IrValue& lost = ir.INotEqual(ir.BitwiseAnd(significand, ir.ISub(ir.ShiftLeftLogical(ir.Constant(1u), shift), ir.Constant(1u))), ir.Constant(0u));
        IrValue& rest = ir.INotEqual(ir.BitwiseAnd(source[0].Value(), ir.Constant(0x1fffffffu)), ir.Constant(0u));
        IrValue& normal = ir.UGreaterThan(exponent, ir.Constant(896u));
        IrValue& overflow = ir.UGreaterThan(exponent, ir.Constant(1150u));
        IrValue& zeroExponent = ir.IEqual(exponent, ir.Constant(0u));
        IrValue& inRange = ir.IAdd(ir.ShiftLeftLogical(ir.ISub(exponent, ir.Constant(896u)), ir.Constant(23u)), mantissa);
        IrValue* truncated = &ir.Select(normal, inRange, ir.ShiftRightLogical(significand, shift));
        truncated = &ir.Select(overflow, ir.Constant(0x7f7fffffu), *truncated);
        truncated = &ir.Select(zeroExponent, ir.Constant(0u), *truncated);
        IrValue* inexact = &ir.LogicalAnd(ir.LogicalNot(zeroExponent), ir.LogicalOr(overflow, ir.LogicalOr(rest, ir.LogicalAnd(ir.LogicalNot(normal), lost))));
        if ((floatMode->floatMode & 0x40u) != 0u) {
            inexact = &ir.LogicalOr(*inexact, ir.LogicalAnd(zeroExponent, ir.INotEqual(ir.BitwiseOr(fraction, source[0].Value()), ir.Constant(0u))));
        }
        IrValue* bits = truncated;
        if (rounding != 3u) {
            IrValue& negative = ir.INotEqual(sign, ir.Constant(0u));
            IrValue& away = rounding == 1u ? ir.LogicalNot(negative) : negative;
            bits = &ir.Select(ir.LogicalAnd(*inexact, away), ir.IAdd(*truncated, ir.Constant(1u)), *truncated);
        }
        IrValue& finite = ir.ULessThan(high, ir.Constant(0x7ff00000u));
        result = &ir.Emit(IrOpcode::SelectF32, IrType::F32, {&finite, &ir.BitCastF32(ir.BitwiseOr(sign, *bits)), result});
    }
    if (opcode == IrOpcode::ConvertF32F64 && floatMode.has_value() && ((floatMode->floatMode >> 4u) & 2u) == 0u) {
        IrValue& high = ir.BitwiseAnd(source[1].Value(), ir.Constant(0x7fffffffu));
        IrValue& sign = ir.BitwiseAnd(source[1].Value(), ir.Constant(0x80000000u));
        const auto below = [&](std::uint64_t limit) -> IrValue& {
            IrValue& limitHigh = ir.Constant(static_cast<std::uint32_t>(limit >> 32u));
            return ir.LogicalOr(ir.ULessThan(high, limitHigh), ir.LogicalAnd(ir.IEqual(high, limitHigh), ir.ULessThan(source[0].Value(), ir.Constant(static_cast<std::uint32_t>(limit)))));
        };
        IrValue* tiny = &below(rounding == 0u ? 0x380ffffff0000000ull : 0x3810000000000000ull);
        if (rounding == 1u || rounding == 2u) {
            IrValue& negative = ir.INotEqual(sign, ir.Constant(0u));
            IrValue& away = rounding == 1u ? ir.LogicalNot(negative) : negative;
            tiny = &ir.LogicalOr(ir.LogicalAnd(away, below(0x380fffffe0000001ull)), ir.LogicalAnd(ir.LogicalNot(away), *tiny));
        }
        result = &ir.Emit(IrOpcode::SelectF32, IrType::F32, {tiny, &ir.BitCastF32(sign), result});
    }
    writeOperand(destination, result);
    return true;
}

IrValue& TranslationContext::flushTinyF64Result(IrOpcode opcode, IrValue& lhs, IrValue& rhs, IrValue* addend, IrValue& result, std::uint32_t rounding) {
    if (!floatMode.has_value() || (floatMode->floatMode & 0x80u) != 0u) return result;
    const bool product = opcode == IrOpcode::FPMul64;
    const bool fused = opcode == IrOpcode::FPFma64;
    IrValue& tested = fused
        ? ir.Emit(IrOpcode::FPFmaScale64, IrType::U64, {&lhs, &rhs, addend, &ir.Constant(64u)})
        : product && rounding != 0u ? ir.Emit(IrOpcode::FPMulRound64, IrType::U64, {&ir.Emit(IrOpcode::FPMulRound64, IrType::U64, {&lhs, &ir.ConstantU64(0x43f0000000000000ull), &ir.Constant(rounding)}), &rhs, &ir.Constant(rounding)})
        : product ? ir.Emit(IrOpcode::FPMul64, IrType::U64, {&ir.Emit(IrOpcode::FPMul64, IrType::U64, {&lhs, &ir.ConstantU64(0x43f0000000000000ull)}), &rhs}) : result;
    IrValue& magnitude = ir.Emit(IrOpcode::BitwiseAnd64, IrType::U64, {&tested, &ir.ConstantU64(0x7fffffffffffffffull)});
    IrValue& below = ir.Emit(IrOpcode::ISub64, IrType::U64, {&magnitude, &ir.ConstantU64(1u)});
    IrValue& tiny = ir.Emit(IrOpcode::ULessThan64, IrType::U1, {&below, &ir.ConstantU64(product || fused ? 0x040fffffffffffffull : 0x000fffffffffffffull)});
    IrValue& sign = ir.BitwiseAnd(ir.CompositeExtract(result, 1u), ir.Constant(0x80000000u));
    return ir.ConstructU64(ir.Select(tiny, ir.Constant(0u), ir.CompositeExtract(result, 0u)), ir.Select(tiny, sign, ir.CompositeExtract(result, 1u)));
}

IrValue& TranslationContext::nanResultF64(IrValue& lhs, IrValue& rhs, IrValue* addend, IrValue& result) {
    if (ieeeMode) return result;
    const auto words = [&](IrValue& value) { return std::array<IrValue*, 2>{&ir.CompositeExtract(value, 0u), &ir.CompositeExtract(value, 1u)}; };
    const auto magnitude = [&](const std::array<IrValue*, 2>& value) -> IrValue& { return ir.BitwiseAnd(*value[1], ir.Constant(0x7fffffffu)); };
    const auto isNan = [&](const std::array<IrValue*, 2>& value) -> IrValue& {
        IrValue& high = magnitude(value);
        return ir.LogicalOr(ir.UGreaterThan(high, ir.Constant(0x7ff00000u)), ir.LogicalAnd(ir.IEqual(high, ir.Constant(0x7ff00000u)), ir.INotEqual(*value[0], ir.Constant(0u))));
    };
    const auto isInf = [&](const std::array<IrValue*, 2>& value) -> IrValue& {
        return ir.LogicalAnd(ir.IEqual(magnitude(value), ir.Constant(0x7ff00000u)), ir.IEqual(*value[0], ir.Constant(0u)));
    };
    const auto isZero = [&](const std::array<IrValue*, 2>& value) -> IrValue& { return ir.IEqual(ir.BitwiseOr(magnitude(value), *value[0]), ir.Constant(0u)); };
    std::array<IrValue*, 2> bits = words(result);
    const auto choose = [&](IrValue& condition, const std::array<IrValue*, 2>& value) {
        bits = {&ir.Select(condition, *value[0], *bits[0]), &ir.Select(condition, *value[1], *bits[1])};
    };
    const auto a = words(lhs);
    const auto b = words(rhs);
    if (addend != nullptr) {
        const auto c = words(*addend);
        IrValue& invalidProduct = ir.LogicalOr(ir.LogicalAnd(isInf(a), isZero(b)), ir.LogicalAnd(isZero(a), isInf(b)));
        choose(ir.LogicalAnd(isNan(c), ir.LogicalNot(invalidProduct)), c);
    }
    choose(isNan(b), b);
    choose(isNan(a), a);
    return ir.ConstructU64(*bits[0], *bits[1]);
}

bool TranslationContext::minMaxF64(const RdnaInstruction& inst, IrOpcode opcode) {
    std::array<std::array<IrU32, 2>, 2> bits{readF64Bits(sourceAt(inst, 0u)), readF64Bits(sourceAt(inst, 1u))};
    if (floatMode.has_value() && (floatMode->floatMode & 0x40u) == 0u) {
        for (auto& value : bits) {
            const IrU1 zeroExponent(ir.IEqual(ir.BitwiseAnd(value[1].Value(), ir.Constant(0x7ff00000u)), ir.Constant(0u)));
            value[0] = IrU32(ir.Select(zeroExponent.Value(), ir.Constant(0u), value[0].Value()));
            value[1] = IrU32(ir.Select(zeroExponent.Value(), ir.BitwiseAnd(value[1].Value(), ir.Constant(0x80000000u)), value[1].Value()));
        }
    }
    const auto isNan = [&](const std::array<IrU32, 2>& value) {
        IrValue& magnitude = ir.BitwiseAnd(value[1].Value(), ir.Constant(0x7fffffffu));
        return &ir.LogicalOr(ir.UGreaterThan(magnitude, ir.Constant(0x7ff00000u)), ir.LogicalAnd(ir.IEqual(magnitude, ir.Constant(0x7ff00000u)), ir.INotEqual(value[0].Value(), ir.Constant(0u))));
    };
    IrValue& plain = ir.Emit(opcode, IrType::U64, {&ir.ConstructU64(bits[0][0].Value(), bits[0][1].Value()), &ir.ConstructU64(bits[1][0].Value(), bits[1][1].Value())});
    if (ieeeMode) {
        writeF64Result(inst.destination, plain);
        return true;
    }
    IrValue* lhsNan = isNan(bits[0]);
    IrValue* rhsNan = isNan(bits[1]);
    std::array<IrValue*, 2> words{};
    for (std::uint32_t index = 0u; index < 2u; ++index) {
        IrValue& lhsChecked = ir.Select(*lhsNan, bits[1][index].Value(), ir.CompositeExtract(plain, index));
        words[index] = &ir.Select(*rhsNan, bits[0][index].Value(), lhsChecked);
    }
    writeF64Result(inst.destination, ir.ConstructU64(*words[0], *words[1]));
    return true;
}

IrValue& TranslationContext::ldexpF64(const std::array<IrU32, 2>& argument, IrValue& exponent) {
    const std::uint32_t rounding = floatRoundMode(2u);
    if (rounding == 0u) return ir.Emit(IrOpcode::FPLdexp64, IrType::U64, {&ir.ConstructU64(argument[0].Value(), argument[1].Value()), &exponent});
    IrValue& sign = ir.BitwiseAnd(argument[1].Value(), ir.Constant(0x80000000u));
    IrValue& high = ir.BitwiseAnd(argument[1].Value(), ir.Constant(0x7fffffffu));
    IrValue& biased = ir.ShiftRightLogical(high, ir.Constant(20u));
    IrValue& normal = ir.INotEqual(biased, ir.Constant(0u));
    IrValue& significand = ir.ConstructU64(argument[0].Value(), ir.BitwiseOr(ir.BitwiseAnd(high, ir.Constant(0x000fffffu)), ir.Select(normal, ir.Constant(0x00100000u), ir.Constant(0u))));
    IrValue& msb = ir.Emit(IrOpcode::FindUMsb64, IrType::U32, {&significand});
    IrValue& aligned = ir.Emit(IrOpcode::ShiftLeftLogical64, IrType::U64, {&significand, &ir.ISub(ir.Constant(52u), msb)});
    IrValue& limited = ir.Emit(IrOpcode::SMax32, IrType::U32, {&ir.Emit(IrOpcode::SMin32, IrType::U32, {&exponent, &ir.Constant(2200u)}), &ir.Constant(static_cast<std::uint32_t>(-2200))});
    IrValue& target = ir.IAdd(ir.IAdd(ir.Select(normal, biased, ir.Constant(1u)), limited), ir.ISub(msb, ir.Constant(52u)));
    IrValue& shift = ir.Emit(IrOpcode::SMin32, IrType::U32, {&ir.ISub(ir.Constant(1u), target), &ir.Constant(63u)});
    IrValue& kept = ir.Emit(IrOpcode::ShiftRightLogical64, IrType::U64, {&aligned, &shift});
    IrValue& inexact = ir.Emit(IrOpcode::INotEqual64, IrType::U1, {&ir.Emit(IrOpcode::ShiftLeftLogical64, IrType::U64, {&kept, &shift}), &aligned});
    IrValue& away = rounding == 3u ? ir.ConstantBool(false) : rounding == 1u ? ir.IEqual(sign, ir.Constant(0u)) : ir.INotEqual(sign, ir.Constant(0u));
    IrValue& subnormal = ir.Emit(IrOpcode::IAdd64, IrType::U64, {&kept, &ir.Select(ir.LogicalAnd(inexact, away), ir.ConstantU64(1u), ir.ConstantU64(0u))});
    IrValue& finite = ir.ConstructU64(ir.CompositeExtract(aligned, 0u), ir.BitwiseOr(ir.ShiftLeftLogical(target, ir.Constant(20u)), ir.BitwiseAnd(ir.CompositeExtract(aligned, 1u), ir.Constant(0x000fffffu))));
    IrValue& overflow = ir.Select(away, ir.ConstantU64(0x7ff0000000000000ull), ir.ConstantU64(0x7fefffffffffffffull));
    IrValue& tiny = ir.Emit(IrOpcode::SLessThan32, IrType::U1, {&target, &ir.Constant(1u)});
    IrValue& huge = ir.Emit(IrOpcode::SGreaterThan32, IrType::U1, {&target, &ir.Constant(0x7feu)});
    IrValue& magnitude = ir.Select(tiny, subnormal, ir.Select(huge, overflow, finite));
    IrValue& passthrough = ir.LogicalOr(ir.IEqual(biased, ir.Constant(0x7ffu)), ir.IEqual(ir.BitwiseOr(high, argument[0].Value()), ir.Constant(0u)));
    return ir.ConstructU64(ir.Select(passthrough, argument[0].Value(), ir.CompositeExtract(magnitude, 0u)), ir.Select(passthrough, argument[1].Value(), ir.BitwiseOr(ir.CompositeExtract(magnitude, 1u), sign)));
}

std::array<IrU32, 2> TranslationContext::flushTinyLdexpF64(const std::array<IrU32, 2>& argument, IrValue& exponent, std::array<IrU32, 2> result) {
    if (!floatMode.has_value() || (floatMode->floatMode & 0x80u) != 0u) return result;
    IrValue& field = ir.ShiftRightLogical(argument[1].Value(), ir.Constant(20u));
    IrValue& biased = ir.BitwiseAnd(field, ir.Constant(0x7ffu));
    IrValue& mantissaHigh = ir.BitwiseAnd(argument[1].Value(), ir.Constant(0x000fffffu));
    IrValue& finite = ir.ULessThan(biased, ir.Constant(0x7ffu));
    IrValue& nonzero = ir.INotEqual(ir.BitwiseOr(biased, ir.BitwiseOr(mantissaHigh, argument[0].Value())), ir.Constant(0u));
    IrValue& denormal = ir.IEqual(biased, ir.Constant(0u));
    IrValue& highMsb = ir.Emit(IrOpcode::FindUMsb32, IrType::U32, {&mantissaHigh});
    IrValue& lowMsb = ir.Emit(IrOpcode::FindUMsb32, IrType::U32, {&argument[0].Value()});
    IrValue& msb = ir.Select(ir.INotEqual(mantissaHigh, ir.Constant(0u)), ir.IAdd(highMsb, ir.Constant(32u)), lowMsb);
    IrValue& trueExponent = ir.Select(denormal, ir.ISub(msb, ir.Constant(1074u)), ir.ISub(biased, ir.Constant(1023u)));
    IrValue& clampLow = ir.Select(ir.Emit(IrOpcode::SLessThan32, IrType::U1, {&exponent, &ir.Constant(static_cast<std::uint32_t>(-2200))}), ir.Constant(static_cast<std::uint32_t>(-2200)), exponent);
    IrValue& clamped = ir.Select(ir.Emit(IrOpcode::SGreaterThan32, IrType::U1, {&clampLow, &ir.Constant(2200u)}), ir.Constant(2200u), clampLow);
    IrValue& sum = ir.IAdd(trueExponent, clamped);
    IrValue& belowMin = ir.Emit(IrOpcode::SLessThan32, IrType::U1, {&sum, &ir.Constant(static_cast<std::uint32_t>(-1022))});
    IrValue& tiny = ir.LogicalAnd(finite, ir.LogicalAnd(nonzero, belowMin));
    IrValue& sign = ir.BitwiseAnd(argument[1].Value(), ir.Constant(0x80000000u));
    return {IrU32(ir.Select(tiny, ir.Constant(0u), result[0].Value())), IrU32(ir.Select(tiny, sign, result[1].Value()))};
}

bool TranslationContext::float64Unary(const RdnaInstruction& inst, IrOpcode opcode, bool clampInfinity) {
    const bool ldexp = opcode == IrOpcode::FPLdexp64;
    const bool transcendental = opcode == IrOpcode::FPRcp64 || opcode == IrOpcode::FPRsq64 || opcode == IrOpcode::FPSqrt64;
    const bool flushesInput = ldexp || transcendental || opcode == IrOpcode::FPFloor64 || opcode == IrOpcode::FPCeil64 || opcode == IrOpcode::FPFract64 || opcode == IrOpcode::FPFrexpMant64;
    const auto bits = flushesInput ? flushF64Bits(readF64Bits(sourceAt(inst, 0u)), 0x40u) : readF64Bits(sourceAt(inst, 0u));
    IrValue* exponent = ldexp ? &readU32(sourceAt(inst, 1u)).Value() : nullptr;
    IrValue& result = ldexp ? ldexpF64(bits, *exponent) : ir.Emit(opcode, IrType::U64, {&ir.ConstructU64(bits[0].Value(), bits[1].Value())});
    std::array<IrU32, 2> words{IrU32(ir.CompositeExtract(result, 0u)), IrU32(ir.CompositeExtract(result, 1u))};
    if (opcode == IrOpcode::FPFract64 || transcendental) words = flushF64Bits(words, 0x80u);
    if (ldexp) words = flushTinyLdexpF64(bits, *exponent, words);
    if (opcode == IrOpcode::FPFract64 && floatRoundMode(2u) != 0u) words = roundFractF64(bits, words, floatRoundMode(2u));
    if (clampInfinity) {
        const IrU1 infinite(ir.LogicalAnd(ir.IEqual(ir.BitwiseAnd(words[1].Value(), ir.Constant(0x7fffffffu)), ir.Constant(0x7ff00000u)), ir.IEqual(words[0].Value(), ir.Constant(0u))));
        const IrU32 largest(ir.BitwiseOr(ir.BitwiseAnd(words[1].Value(), ir.Constant(0x80000000u)), ir.Constant(0x7fefffffu)));
        words = {IrU32(ir.Select(infinite.Value(), ir.Constant(0xffffffffu), words[0].Value())), IrU32(ir.Select(infinite.Value(), largest.Value(), words[1].Value()))};
    }
    const IrU32 magnitude(ir.BitwiseAnd(bits[1].Value(), ir.Constant(0x7fffffffu)));
    const IrU1 nan(ir.LogicalOr(ir.UGreaterThan(magnitude.Value(), ir.Constant(0x7ff00000u)),
        ir.LogicalAnd(ir.IEqual(magnitude.Value(), ir.Constant(0x7ff00000u)), ir.INotEqual(bits[0].Value(), ir.Constant(0u)))));
    const auto quiet = quietNan64(bits);
    writeF64Result(inst.destination, ir.ConstructU64(ir.Select(nan.Value(), quiet[0].Value(), words[0].Value()), ir.Select(nan.Value(), quiet[1].Value(), words[1].Value())));
    return true;
}

std::array<IrU32, 2> TranslationContext::roundFractF64(const std::array<IrU32, 2>& argument, std::array<IrU32, 2> result, std::uint32_t rounding) {
    IrValue& magnitude = ir.ConstructU64(argument[0].Value(), ir.BitwiseAnd(argument[1].Value(), ir.Constant(0x7fffffffu)));
    IrValue& fraction = ir.Emit(IrOpcode::FPFract64, IrType::U64, {&magnitude});
    IrValue& negated = ir.ConstructU64(result[0].Value(), ir.BitwiseXor(result[1].Value(), ir.Constant(0x80000000u)));
    IrValue& complement = ir.Emit(IrOpcode::FPAdd64, IrType::U64, {&ir.ConstructU64(ir.Constant(0u), ir.Constant(0x3ff00000u)), &negated});
    const std::array<IrU32, 2> part{IrU32(ir.CompositeExtract(fraction, 0u)), IrU32(ir.CompositeExtract(fraction, 1u))};
    const std::array<IrU32, 2> rest{IrU32(ir.CompositeExtract(complement, 0u)), IrU32(ir.CompositeExtract(complement, 1u))};
    const auto less = [&](const std::array<IrU32, 2>& lhs, const std::array<IrU32, 2>& rhs) {
        return IrU1(ir.LogicalOr(ir.ULessThan(lhs[1].Value(), rhs[1].Value()), ir.LogicalAnd(ir.IEqual(lhs[1].Value(), rhs[1].Value()), ir.ULessThan(lhs[0].Value(), rhs[0].Value()))));
    };
    const IrU1 negative(ir.INotEqual(ir.BitwiseAnd(argument[1].Value(), ir.Constant(0x80000000u)), ir.Constant(0u)));
    const IrU1 finite(ir.ULessThan(ir.BitwiseAnd(argument[1].Value(), ir.Constant(0x7fffffffu)), ir.Constant(0x7ff00000u)));
    const IrU1 inexact(ir.LogicalAnd(ir.LogicalAnd(negative.Value(), finite.Value()), ir.INotEqual(ir.BitwiseOr(part[0].Value(), part[1].Value()), ir.Constant(0u))));
    const IrU1 step(ir.LogicalAnd(inexact.Value(), (rounding == 1u ? less(part, rest) : less(rest, part)).Value()));
    const IrU32 low(rounding == 1u ? ir.IAdd(result[0].Value(), ir.Constant(1u)) : ir.ISub(result[0].Value(), ir.Constant(1u)));
    const IrU1 carry(ir.IEqual(result[0].Value(), ir.Constant(rounding == 1u ? 0xffffffffu : 0u)));
    const IrU32 high(ir.Select(carry.Value(), rounding == 1u ? ir.IAdd(result[1].Value(), ir.Constant(1u)) : ir.ISub(result[1].Value(), ir.Constant(1u)), result[1].Value()));
    result = {IrU32(ir.Select(step.Value(), low.Value(), result[0].Value())), IrU32(ir.Select(step.Value(), high.Value(), result[1].Value()))};
    const IrU1 one(ir.IEqual(result[1].Value(), ir.Constant(0x3ff00000u)));
    return {IrU32(ir.Select(one.Value(), ir.Constant(0xffffffffu), result[0].Value())), IrU32(ir.Select(one.Value(), ir.Constant(0x3fefffffu), result[1].Value()))};
}

bool TranslationContext::vCvtF64F32(const RdnaInstruction& inst) {
    IrValue* value = readOperand(sourceAt(inst, 0u), IrType::F32);
    IrValue& result = ir.Emit(IrOpcode::ConvertF64F32, IrType::U64, {value});
    const IrU32 bits(ir.BitCastU32(*value));
    const IrU1 nan(ir.UGreaterThan(ir.BitwiseAnd(bits.Value(), ir.Constant(0x7fffffffu)), ir.Constant(0x7f800000u)));
    const IrU32 mantissa(ir.BitwiseAnd(bits.Value(), ir.Constant(0x007fffffu)));
    const IrU32 high(ir.BitwiseOr(ir.BitwiseOr(ir.BitwiseAnd(bits.Value(), ir.Constant(0x80000000u)), ir.Constant(0x7ff00000u)), ir.ShiftRightLogical(mantissa.Value(), ir.Constant(3u))));
    const auto quiet = quietNan64({IrU32(ir.ShiftLeftLogical(mantissa.Value(), ir.Constant(29u))), high});
    writeF64Result(inst.destination, ir.ConstructU64(ir.Select(nan.Value(), quiet[0].Value(), ir.CompositeExtract(result, 0u)), ir.Select(nan.Value(), quiet[1].Value(), ir.CompositeExtract(result, 1u))));
    return true;
}

IrValue& TranslationContext::scaleF64Result(std::uint32_t omod, IrValue& value) {
    IrValue& low = ir.CompositeExtract(value, 0u);
    IrValue& high = ir.CompositeExtract(value, 1u);
    IrValue& magnitude = ir.BitwiseAnd(high, ir.Constant(0x7fffffffu));
    IrValue& sign = ir.BitwiseAnd(high, ir.Constant(0x80000000u));
    IrValue* scaledHigh = nullptr;
    IrValue* scaledLow = nullptr;
    if (omod == 3u) {
        IrValue& underflow = ir.ULessThan(magnitude, ir.Constant(0x00200000u));
        scaledHigh = &ir.Select(underflow, sign, ir.ISub(high, ir.Constant(0x00100000u)));
        scaledLow = &ir.Select(underflow, ir.Constant(0u), low);
    } else {
        const std::uint32_t exponentStep = omod == 1u ? 0x00100000u : 0x00200000u;
        const std::uint32_t rounding = floatMode.has_value() ? (floatMode->floatMode >> 2u) & 3u : 0u;
        IrValue& inRange = ir.ULessThan(magnitude, ir.Constant(0x7ff00000u - exponentStep));
        IrValue& negative = ir.INotEqual(sign, ir.Constant(0u));
        IrValue& finite = rounding == 3u ? ir.ConstantBool(true) : rounding == 1u ? negative : rounding == 2u ? ir.LogicalNot(negative) : ir.ConstantBool(false);
        IrValue& overflowHigh = ir.BitwiseOr(sign, ir.Select(finite, ir.Constant(0x7fefffffu), ir.Constant(0x7ff00000u)));
        scaledHigh = &ir.Select(inRange, ir.IAdd(high, ir.Constant(exponentStep)), overflowHigh);
        scaledLow = &ir.Select(inRange, low, ir.Select(finite, ir.Constant(0xffffffffu), ir.Constant(0u)));
    }
    IrValue& denormal = ir.ULessThan(magnitude, ir.Constant(0x00100000u));
    scaledHigh = &ir.Select(denormal, ir.Constant(0u), *scaledHigh);
    scaledLow = &ir.Select(denormal, ir.Constant(0u), *scaledLow);
    IrValue& special = ir.UGreaterThan(magnitude, ir.Constant(0x7fefffffu));
    scaledHigh = &ir.Select(special, high, *scaledHigh);
    scaledLow = &ir.Select(special, low, *scaledLow);
    return ir.ConstructU64(*scaledLow, *scaledHigh);
}

void TranslationContext::writeF64Result(const RdnaOperand& operand, IrValue& value) {
    IrValue* result = &value;
    if (operand.omod != 0u && outputModifierApplies(6u)) {
        result = &scaleF64Result(operand.omod, *result);
    }
    RdnaOperand destination = operand;
    destination.omod = 0u;
    if (destination.clamp) {
        result = &ir.Emit(IrOpcode::FPSaturate64, IrType::U64, {result});
        if (!dx10Clamp()) {
            IrValue& low = ir.CompositeExtract(value, 0u);
            IrValue& high = ir.CompositeExtract(value, 1u);
            IrValue& magnitude = ir.BitwiseAnd(high, ir.Constant(0x7fffffffu));
            IrValue& nan = ir.LogicalOr(ir.UGreaterThan(magnitude, ir.Constant(0x7ff00000u)), ir.LogicalAnd(ir.IEqual(magnitude, ir.Constant(0x7ff00000u)), ir.INotEqual(low, ir.Constant(0u))));
            result = &ir.ConstructU64(ir.Select(nan, low, ir.CompositeExtract(*result, 0u)), ir.Select(nan, high, ir.CompositeExtract(*result, 1u)));
        }
    }
    writeOperand(destination, result);
}

bool TranslationContext::vDivScaleF64(const RdnaInstruction& inst) {
    const auto value = flushF64Bits(readF64Bits(sourceAt(inst, 0u)), 0x40u);
    const auto denominator = flushF64Bits(readF64Bits(sourceAt(inst, 1u)), 0x40u);
    const auto numerator = flushF64Bits(readF64Bits(sourceAt(inst, 2u)), 0x40u);
    const auto exponent = [&](IrU32 high) {
        return IrU32(ir.Emit(IrOpcode::BitFieldUExtract, IrType::U32, {&high.Value(), &ir.Constant(20u), &ir.Constant(11u)}));
    };
    const IrU32 denominatorExponent = exponent(denominator[1]);
    const IrU32 numeratorExponent = exponent(numerator[1]);
    const IrU32 difference(ir.ISub(numeratorExponent.Value(), denominatorExponent.Value()));
    const IrU1 nearMax(ir.Emit(IrOpcode::SGreaterThanEqual32, IrType::U1, {&difference.Value(), &ir.Constant(768u)}));
    const IrU1 nearMin(ir.Emit(IrOpcode::SLessThanEqual32, IrType::U1, {&difference.Value(), &ir.Constant(static_cast<std::uint32_t>(-768))}));
    const IrU1 denominatorDenormal(ir.IEqual(denominatorExponent.Value(), ir.Constant(0u)));
    const IrU1 denominatorHuge(ir.Emit(IrOpcode::UGreaterThanEqual32, IrType::U1, {&denominatorExponent.Value(), &ir.Constant(2045u)}));
    const IrU1 numeratorTiny(ir.Emit(IrOpcode::ULessThanEqual32, IrType::U1, {&numeratorExponent.Value(), &ir.Constant(53u)}));
    const IrU1 isDenominator(ir.LogicalAnd(ir.IEqual(value[0].Value(), denominator[0].Value()), ir.IEqual(value[1].Value(), denominator[1].Value())));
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
    IrValue& power = ir.Select(scaleUp.Value(), ir.Constant(128u), ir.Constant(static_cast<std::uint32_t>(-128)));
    IrValue& scaled = ldexpF64(value, power);
    const auto magnitude = [&](IrU32 high) { return IrU32(ir.BitwiseAnd(high.Value(), ir.Constant(0x7fffffffu))); };
    const std::uint32_t rounding = floatRoundMode(2u);
    IrValue& valueSign = ir.BitwiseAnd(value[1].Value(), ir.Constant(0x80000000u));
    IrValue& away = rounding == 0u ? ir.ConstantBool(true) : rounding == 3u ? ir.ConstantBool(false) : rounding == 1u ? ir.IEqual(valueSign, ir.Constant(0u)) : ir.INotEqual(valueSign, ir.Constant(0u));
    const IrU1 valueNonzero(ir.INotEqual(ir.BitwiseOr(magnitude(value[1]).Value(), value[0].Value()), ir.Constant(0u)));
    const IrU1 overflows(ir.LogicalAnd(scaleDown.Value(), ir.LogicalAnd(valueNonzero.Value(), ir.ULessThan(exponent(value[1]).Value(), ir.Constant(117u)))));
    const IrU1 valueNan(ir.LogicalOr(ir.UGreaterThan(magnitude(value[1]).Value(), ir.Constant(0x7ff00000u)),
        ir.LogicalAnd(ir.IEqual(magnitude(value[1]).Value(), ir.Constant(0x7ff00000u)), ir.INotEqual(value[0].Value(), ir.Constant(0u)))));
    const IrU1 rescale(ir.LogicalAnd(ir.LogicalOr(scaleUp.Value(), scaleDown.Value()), ir.LogicalNot(valueNan.Value())));
    const auto isZero = [&](const std::array<IrU32, 2>& word) {
        return IrU1(ir.IEqual(ir.BitwiseOr(magnitude(word[1]).Value(), word[0].Value()), ir.Constant(0u)));
    };
    const IrU1 zero(ir.LogicalOr(isZero(denominator).Value(), isZero(numerator).Value()));
    std::array<IrU32, 2> result = flushTinyLdexpF64(value, power, {IrU32(ir.CompositeExtract(scaled, 0u)), IrU32(ir.CompositeExtract(scaled, 1u))});
    result[0] = IrU32(ir.Select(overflows.Value(), ir.Select(away, ir.Constant(0u), ir.Constant(0xffffffffu)), result[0].Value()));
    result[1] = IrU32(ir.Select(overflows.Value(), ir.BitwiseOr(valueSign, ir.Select(away, ir.Constant(0x7ff00000u), ir.Constant(0x7fefffffu))), result[1].Value()));
    result[0] = IrU32(ir.Select(rescale.Value(), result[0].Value(), value[0].Value()));
    result[1] = IrU32(ir.Select(rescale.Value(), result[1].Value(), value[1].Value()));
    result[0] = IrU32(ir.Select(zero.Value(), ir.Constant(0u), result[0].Value()));
    result[1] = IrU32(ir.Select(zero.Value(), ir.Constant(0xfff80000u), result[1].Value()));
    result = flushF64Bits(result, 0x80u);
    writeF64Result(inst.destination, ir.ConstructU64(result[0].Value(), result[1].Value()));
    writeCompareResult(inst.destination2, IrU1(ir.LogicalOr(nearMax.Value(), ir.LogicalAnd(notDenormal.Value(), nearMin.Value()))));
    return true;
}

bool TranslationContext::vDivFmasF64(const RdnaInstruction& inst) {
    RdnaOperand vcc{};
    vcc.kind = RdnaOperandKind::VccLo;
    const IrU1 scale = readMask(vcc);
    const auto addend = readF64Bits(sourceAt(inst, 2u));
    IrValue& addendExponent = ir.Emit(IrOpcode::BitFieldUExtract, IrType::U32, {&addend[1].Value(), &ir.Constant(20u), &ir.Constant(11u)});
    const IrU1 up(ir.Emit(IrOpcode::UGreaterThanEqual32, IrType::U1, {&addendExponent, &ir.Constant(1024u)}));
    IrValue& power = ir.Select(scale.Value(), ir.Select(up.Value(), ir.Constant(128u), ir.Constant(static_cast<std::uint32_t>(-128))), ir.Constant(0u));
    IrValue& a = readF64(sourceAt(inst, 0u)).Value();
    IrValue& b = readF64(sourceAt(inst, 1u)).Value();
    IrValue& c = ir.ConstructU64(addend[0].Value(), addend[1].Value());
    const std::uint32_t rounding = floatRoundMode(2u);
    if (rounding != 0u) {
        const bool flush = floatMode.has_value() && (floatMode->floatMode & 0x80u) == 0u;
        writeF64Result(inst.destination, nanResultF64(a, b, &c, ir.Emit(IrOpcode::FPFmaScaleRound64, IrType::U64, {&a, &b, &c, &power, &ir.Constant(rounding | (flush ? 4u : 0u))})));
        return true;
    }
    IrValue& result = nanResultF64(a, b, &c, ir.Emit(IrOpcode::FPFmaScale64, IrType::U64, {&a, &b, &c, &power}));
    if (floatMode.has_value() && (floatMode->floatMode & 0x80u) == 0u) {
        IrValue& probe = ir.Emit(IrOpcode::FPFmaScale64, IrType::U64, {&a, &b, &c, &ir.IAdd(power, ir.Constant(64u))});
        IrValue& magnitude = ir.Emit(IrOpcode::BitwiseAnd64, IrType::U64, {&probe, &ir.ConstantU64(0x7fffffffffffffffull)});
        IrValue& below = ir.Emit(IrOpcode::ISub64, IrType::U64, {&magnitude, &ir.ConstantU64(1u)});
        const IrU1 tiny(ir.Emit(IrOpcode::ULessThan64, IrType::U1, {&below, &ir.ConstantU64(0x040fffffffffffffull)}));
        IrValue& high = ir.CompositeExtract(result, 1u);
        IrValue& sign = ir.BitwiseAnd(high, ir.Constant(0x80000000u));
        writeF64Result(inst.destination, ir.ConstructU64(ir.Select(tiny.Value(), ir.Constant(0u), ir.CompositeExtract(result, 0u)), ir.Select(tiny.Value(), sign, high)));
        return true;
    }
    writeF64Result(inst.destination, result);
    return true;
}

bool TranslationContext::vDivFixupF64(const RdnaInstruction& inst) {
    const auto flush = [&](const std::array<IrU32, 2>& word) {
        if (!floatMode.has_value() || (floatMode->floatMode & 0x40u) != 0u) return word;
        const IrU1 tiny(ir.IEqual(ir.BitwiseAnd(word[1].Value(), ir.Constant(0x7ff00000u)), ir.Constant(0u)));
        return std::array<IrU32, 2>{IrU32(ir.Select(tiny.Value(), ir.Constant(0u), word[0].Value())), IrU32(ir.Select(tiny.Value(), ir.BitwiseAnd(word[1].Value(), ir.Constant(0x80000000u)), word[1].Value()))};
    };
    const auto quotient = readF64Bits(sourceAt(inst, 0u));
    const auto denominator = flush(readF64Bits(sourceAt(inst, 1u)));
    const auto numerator = flush(readF64Bits(sourceAt(inst, 2u)));
    const auto magnitude = [&](IrU32 high) { return IrU32(ir.BitwiseAnd(high.Value(), ir.Constant(0x7fffffffu))); };
    const auto lowNonzero = [&](const std::array<IrU32, 2>& word) { return IrU1(ir.INotEqual(word[0].Value(), ir.Constant(0u))); };
    const auto isNan = [&](const std::array<IrU32, 2>& word) {
        return IrU1(ir.LogicalOr(ir.UGreaterThan(magnitude(word[1]).Value(), ir.Constant(0x7ff00000u)),
            ir.LogicalAnd(ir.IEqual(magnitude(word[1]).Value(), ir.Constant(0x7ff00000u)), lowNonzero(word).Value())));
    };
    const auto isInf = [&](const std::array<IrU32, 2>& word) {
        return IrU1(ir.LogicalAnd(ir.IEqual(magnitude(word[1]).Value(), ir.Constant(0x7ff00000u)), ir.LogicalNot(lowNonzero(word).Value())));
    };
    const auto isZero = [&](const std::array<IrU32, 2>& word) {
        return IrU1(ir.IEqual(ir.BitwiseOr(magnitude(word[1]).Value(), word[0].Value()), ir.Constant(0u)));
    };
    const auto exponent = [&](IrU32 high) {
        return IrU32(ir.Emit(IrOpcode::BitFieldUExtract, IrType::U32, {&high.Value(), &ir.Constant(20u), &ir.Constant(11u)}));
    };
    const IrU32 sign(ir.BitwiseAnd(ir.BitwiseXor(denominator[1].Value(), numerator[1].Value()), ir.Constant(0x80000000u)));
    const std::array<IrU32, 2> zero{IrU32(ir.Constant(0u)), sign};
    const std::array<IrU32, 2> infinity{IrU32(ir.Constant(0u)), IrU32(ir.BitwiseOr(sign.Value(), ir.Constant(0x7ff00000u)))};
    const std::uint32_t rounding = floatRoundMode(2u);
    std::array<IrU32, 2> overflow = infinity;
    if (rounding != 0u) {
        overflow = {IrU32(roundedLimit(rounding, sign, ir.Constant(0u), ir.Constant(0xffffffffu))),
            IrU32(ir.BitwiseOr(sign.Value(), roundedLimit(rounding, sign, ir.Constant(0x7ff00000u), ir.Constant(0x7fefffffu))))};
    }
    std::array<IrU32, 2> tiny = zero;
    if (keepsDenormalResults(0x80u) && (rounding == 1u || rounding == 2u)) tiny = {IrU32(roundedLimit(rounding, sign, ir.Constant(1u), ir.Constant(0u))), sign};
    const std::array<IrU32, 2> defaultNan{IrU32(ir.Constant(0u)), IrU32(ir.Constant(0xfff80000u))};
    const IrU32 difference(ir.ISub(exponent(numerator[1]).Value(), exponent(denominator[1]).Value()));
    const IrU1 underflow(ir.Emit(IrOpcode::SLessThan32, IrType::U1, {&difference.Value(), &ir.Constant(static_cast<std::uint32_t>(-1075))}));
    std::array<IrU32, 2> result{quotient[0], IrU32(ir.BitwiseOr(sign.Value(), magnitude(quotient[1]).Value()))};
    const auto choose = [&](IrU1 condition, const std::array<IrU32, 2>& word) {
        result = {IrU32(ir.Select(condition.Value(), word[0].Value(), result[0].Value())), IrU32(ir.Select(condition.Value(), word[1].Value(), result[1].Value()))};
    };
    choose(IrU1(ir.IEqual(ir.BitwiseAnd(quotient[1].Value(), ir.Constant(0x7ff00000u)), ir.Constant(0x7ff00000u))), overflow);
    choose(underflow, tiny);
    choose(IrU1(ir.LogicalOr(isInf(denominator).Value(), isZero(numerator).Value())), zero);
    choose(IrU1(ir.LogicalOr(isZero(denominator).Value(), isInf(numerator).Value())), infinity);
    choose(IrU1(ir.LogicalOr(ir.LogicalAnd(isZero(denominator).Value(), isZero(numerator).Value()), ir.LogicalAnd(isInf(denominator).Value(), isInf(numerator).Value()))), defaultNan);
    choose(isNan(denominator), quietNan64(denominator));
    choose(isNan(numerator), quietNan64(numerator));
    writeF64Result(inst.destination, ir.ConstructU64(result[0].Value(), result[1].Value()));
    return true;
}

}
