#include "SpirvBackend/SpirvEmitterInstructions.hpp"
#include <spirv/unified1/GLSL.std.450.h>
#include <spirv/unified1/spirv.hpp>
#include <array>
#include <initializer_list>
#include <iterator>
#include <span>
#include <tuple>
#include <string>
#include <utility>

namespace ShaderRecompiler {
namespace {

struct F64Bits {
    std::uint32_t low = 0;
    std::uint32_t high = 0;
};

std::uint32_t TypeF64(SpirvEmitterState& state) {
    if (state.integerFloat64) FailEmit("a 64-bit float operation in a shader that computes its f64 values with integers");
    return state.module.Type(spv::OpTypeFloat, 64u);
}

std::uint32_t ConstantF64(SpirvEmitterState& state, std::uint64_t bits) {
    return state.module.Constant(spv::OpConstant, TypeF64(state), static_cast<std::uint32_t>(bits), static_cast<std::uint32_t>(bits >> 32u));
}

std::uint32_t ToF64(SpirvEmitterState& state, std::uint32_t bits) {
    return Unary(state, spv::OpBitcast, TypeF64(state), bits);
}

std::uint32_t FromF64(SpirvEmitterState& state, std::uint32_t value) {
    return Unary(state, spv::OpBitcast, TypeU64(state), value);
}

F64Bits Split(SpirvEmitterState& state, std::uint32_t bits) {
    F64Bits result{state.module.AllocateId(), state.module.AllocateId()};
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), result.low, bits, 0u);
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), result.high, bits, 1u);
    return result;
}

std::uint32_t Join(SpirvEmitterState& state, F64Bits bits) {
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, TypeU64(state), result, bits.low, bits.high);
    return result;
}

F64Bits SelectBits(SpirvEmitterState& state, std::uint32_t condition, F64Bits trueValue, F64Bits falseValue) {
    return {Select(state, TypeU32(state), condition, trueValue.low, falseValue.low), Select(state, TypeU32(state), condition, trueValue.high, falseValue.high)};
}

std::uint32_t Exact(SpirvEmitterState& state, std::uint32_t opcode, std::uint32_t lhs, std::uint32_t rhs) {
    const auto result = Binary(state, opcode, TypeF64(state), lhs, rhs);
    state.module.AddAnnotation(spv::OpDecorate, result, spv::DecorationNoContraction);
    return result;
}

template<typename... TArguments>
std::uint32_t Glsl(SpirvEmitterState& state, std::uint32_t type, std::uint32_t opcode, TArguments... arguments) {
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, type, result, GlslStd450(state), opcode, arguments...);
    return result;
}

struct F64Class {
    F64Bits bits;
    std::uint32_t nan = 0;
    std::uint32_t signalingNan = 0;
    std::uint32_t zero = 0;
    std::uint32_t negative = 0;
    std::uint32_t infinite = 0;
};

F64Class Classify(SpirvEmitterState& state, std::uint32_t value) {
    F64Class cls;
    cls.bits = Split(state, value);
    const auto absHigh = Binary(state, spv::OpBitwiseAnd, TypeU32(state), cls.bits.high, ConstantU32(state, 0x7fffffffu));
    const auto aboveInf = Binary(state, spv::OpUGreaterThan, TypeBool(state), absHigh, ConstantU32(state, 0x7ff00000u));
    const auto infHigh = Binary(state, spv::OpIEqual, TypeBool(state), absHigh, ConstantU32(state, 0x7ff00000u));
    const auto lowNonzero = Binary(state, spv::OpINotEqual, TypeBool(state), cls.bits.low, ConstantU32(state, 0u));
    cls.nan = Binary(state, spv::OpLogicalOr, TypeBool(state), aboveInf, Binary(state, spv::OpLogicalAnd, TypeBool(state), infHigh, lowNonzero));
    const auto quietBit = Binary(state, spv::OpBitwiseAnd, TypeU32(state), cls.bits.high, ConstantU32(state, 0x00080000u));
    const auto signaling = Binary(state, spv::OpIEqual, TypeBool(state), quietBit, ConstantU32(state, 0u));
    cls.signalingNan = Binary(state, spv::OpLogicalAnd, TypeBool(state), cls.nan, signaling);
    cls.infinite = Binary(state, spv::OpLogicalAnd, TypeBool(state), infHigh, Unary(state, spv::OpLogicalNot, TypeBool(state), lowNonzero));
    const auto magnitude = Binary(state, spv::OpBitwiseOr, TypeU32(state), absHigh, cls.bits.low);
    cls.zero = Binary(state, spv::OpIEqual, TypeBool(state), magnitude, ConstantU32(state, 0u));
    cls.negative = Binary(state, spv::OpINotEqual, TypeBool(state), absHigh, cls.bits.high);
    return cls;
}

F64Bits Quiet(SpirvEmitterState& state, F64Bits bits) {
    return {bits.low, Binary(state, spv::OpBitwiseOr, TypeU32(state), bits.high, ConstantU32(state, 0x00080000u))};
}

std::uint32_t NanResultBits(SpirvEmitterState& state, std::uint32_t bits, std::initializer_list<std::uint32_t> inputs) {
    const auto cls = Classify(state, bits);
    auto result = SelectBits(state, cls.nan, {ConstantU32(state, 0u), ConstantU32(state, 0xfff80000u)}, cls.bits);
    for (auto it = std::rbegin(inputs); it != std::rend(inputs); ++it) {
        const auto input = Classify(state, *it);
        result = SelectBits(state, input.nan, Quiet(state, input.bits), result);
    }
    return Join(state, result);
}

std::uint32_t NanResult(SpirvEmitterState& state, std::uint32_t value, std::initializer_list<std::uint32_t> inputs) {
    return NanResultBits(state, FromF64(state, value), inputs);
}

std::uint32_t MinMax(SpirvEmitterState& state, std::uint32_t lhs, std::uint32_t rhs, bool maxValue) {
    const auto a = Classify(state, lhs);
    const auto b = Classify(state, rhs);
    const auto ordered = Binary(state, maxValue ? spv::OpFOrdGreaterThan : spv::OpFOrdLessThan, TypeBool(state), ToF64(state, lhs), ToF64(state, rhs));
    auto result = SelectBits(state, ordered, a.bits, b.bits);
    const auto bothZero = Binary(state, spv::OpLogicalAnd, TypeBool(state), a.zero, b.zero);
    const auto zero = maxValue ? SelectBits(state, a.negative, b.bits, a.bits) : SelectBits(state, a.negative, a.bits, b.bits);
    result = SelectBits(state, bothZero, zero, result);
    result = SelectBits(state, a.nan, b.bits, result);
    result = SelectBits(state, b.nan, a.bits, result);
    result = SelectBits(state, b.signalingNan, Quiet(state, b.bits), result);
    result = SelectBits(state, a.signalingNan, Quiet(state, a.bits), result);
    return Join(state, result);
}

std::uint32_t Trunc(SpirvEmitterState& state, std::uint32_t value) {
    const auto cls = Classify(state, value);
    const auto exponent = Binary(state, spv::OpBitwiseAnd, TypeU32(state), Binary(state, spv::OpShiftRightLogical, TypeU32(state), cls.bits.high, ConstantU32(state, 20u)), ConstantU32(state, 0x7ffu));
    const auto fractionBits = Binary(state, spv::OpISub, TypeU32(state), ConstantU32(state, 1075u), exponent);
    const auto highShift = Binary(state, spv::OpISub, TypeU32(state), Glsl(state, TypeU32(state), GLSLstd450UMax, fractionBits, ConstantU32(state, 32u)), ConstantU32(state, 32u));
    const auto lowShift = Glsl(state, TypeU32(state), GLSLstd450UMin, fractionBits, ConstantU32(state, 31u));
    const auto wideFraction = Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), fractionBits, ConstantU32(state, 32u));
    const auto lowMask = Select(state, TypeU32(state), wideFraction, ConstantU32(state, 0u), Binary(state, spv::OpShiftLeftLogical, TypeU32(state), ConstantU32(state, 0xffffffffu), lowShift));
    const auto highMask = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), ConstantU32(state, 0xffffffffu), highShift);
    const F64Bits masked{Binary(state, spv::OpBitwiseAnd, TypeU32(state), cls.bits.low, lowMask), Binary(state, spv::OpBitwiseAnd, TypeU32(state), cls.bits.high, highMask)};
    const F64Bits signedZero{ConstantU32(state, 0u), Binary(state, spv::OpBitwiseAnd, TypeU32(state), cls.bits.high, ConstantU32(state, 0x80000000u))};
    const auto belowOne = Binary(state, spv::OpULessThan, TypeBool(state), exponent, ConstantU32(state, 1023u));
    const auto integral = Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), exponent, ConstantU32(state, 1075u));
    auto result = SelectBits(state, belowOne, signedZero, masked);
    result = SelectBits(state, integral, cls.bits, result);
    return ToF64(state, Join(state, SelectBits(state, cls.nan, Quiet(state, cls.bits), result)));
}

std::uint32_t Floor(SpirvEmitterState& state, std::uint32_t bits) {
    const auto truncated = Trunc(state, bits);
    const auto below = Binary(state, spv::OpFOrdLessThan, TypeBool(state), ToF64(state, bits), truncated);
    return Select(state, TypeF64(state), below, Exact(state, spv::OpFSub, truncated, ConstantF64(state, 0x3ff0000000000000ull)), truncated);
}

std::uint32_t ExponentField(SpirvEmitterState& state, std::uint32_t high) {
    return Binary(state, spv::OpBitwiseAnd, TypeU32(state), Binary(state, spv::OpShiftRightLogical, TypeU32(state), high, ConstantU32(state, 20u)), ConstantU32(state, 0x7ffu));
}

F64Bits WithExponent(SpirvEmitterState& state, F64Bits bits, std::uint32_t biased) {
    const auto mantissa = Binary(state, spv::OpBitwiseAnd, TypeU32(state), bits.high, ConstantU32(state, 0x800fffffu));
    return {bits.low, Binary(state, spv::OpBitwiseOr, TypeU32(state), mantissa, Binary(state, spv::OpShiftLeftLogical, TypeU32(state), biased, ConstantU32(state, 20u)))};
}

struct F64Frexp {
    F64Bits mantissa;
    std::uint32_t exponent = 0;
    std::uint32_t passthrough = 0;
};

F64Frexp FrexpFields(SpirvEmitterState& state, const F64Class& cls) {
    const auto u32 = TypeU32(state);
    const auto constant = [&](std::uint32_t value) { return ConstantU32(state, value); };
    const auto field = ExponentField(state, cls.bits.high);
    const auto fractionHigh = Binary(state, spv::OpBitwiseAnd, u32, cls.bits.high, constant(0x000fffffu));
    const auto highSet = Binary(state, spv::OpINotEqual, TypeBool(state), fractionHigh, constant(0u));
    const auto highMsb = Binary(state, spv::OpIAdd, u32, Glsl(state, u32, GLSLstd450FindUMsb, fractionHigh), constant(32u));
    const auto msb = Select(state, u32, highSet, highMsb, Glsl(state, u32, GLSLstd450FindUMsb, cls.bits.low));
    const auto shift = Glsl(state, u32, GLSLstd450UMin, Binary(state, spv::OpISub, u32, constant(52u), msb), constant(52u));
    const auto lowShift = Glsl(state, u32, GLSLstd450UMin, shift, constant(31u));
    const auto highShift = Binary(state, spv::OpISub, u32, Glsl(state, u32, GLSLstd450UMax, shift, constant(32u)), constant(32u));
    const auto carried = Binary(state, spv::OpShiftRightLogical, u32, cls.bits.low, Binary(state, spv::OpISub, u32, constant(32u), lowShift));
    const auto narrowHigh = Binary(state, spv::OpBitwiseOr, u32, Binary(state, spv::OpShiftLeftLogical, u32, fractionHigh, lowShift), carried);
    const auto wide = Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), shift, constant(32u));
    const auto normalizedHigh = Select(state, u32, wide, Binary(state, spv::OpShiftLeftLogical, u32, cls.bits.low, highShift), narrowHigh);
    const auto normalizedLow = Select(state, u32, wide, constant(0u), Binary(state, spv::OpShiftLeftLogical, u32, cls.bits.low, lowShift));
    const auto sign = Binary(state, spv::OpBitwiseAnd, u32, cls.bits.high, constant(0x80000000u));
    const auto denormalHigh = Binary(state, spv::OpBitwiseOr, u32, Binary(state, spv::OpBitwiseOr, u32, sign, constant(0x3fe00000u)), Binary(state, spv::OpBitwiseAnd, u32, normalizedHigh, constant(0x000fffffu)));
    const auto denormal = Binary(state, spv::OpIEqual, TypeBool(state), field, constant(0u));
    const auto mantissa = SelectBits(state, denormal, {normalizedLow, denormalHigh}, WithExponent(state, cls.bits, constant(1022u)));
    const auto exponent = Select(state, u32, denormal, Binary(state, spv::OpISub, u32, msb, constant(1073u)), Binary(state, spv::OpISub, u32, field, constant(1022u)));
    const auto special = Binary(state, spv::OpIEqual, TypeBool(state), field, constant(0x7ffu));
    return {mantissa, exponent, Binary(state, spv::OpLogicalOr, TypeBool(state), special, cls.zero)};
}

std::uint32_t PowerOfTwo(SpirvEmitterState& state, std::uint32_t exponent) {
    const auto biased = Unary(state, spv::OpBitcast, TypeU32(state), Binary(state, spv::OpIAdd, TypeI32(state), exponent, ConstantI32(state, 1023)));
    return ToF64(state, Join(state, {ConstantU32(state, 0u), Binary(state, spv::OpShiftLeftLogical, TypeU32(state), biased, ConstantU32(state, 20u))}));
}

struct F64Pair {
    std::uint32_t high = 0;
    std::uint32_t low = 0;
};

F64Pair TwoSum(SpirvEmitterState& state, std::uint32_t lhs, std::uint32_t rhs) {
    const auto sum = Exact(state, spv::OpFAdd, lhs, rhs);
    const auto rhsPart = Exact(state, spv::OpFSub, sum, lhs);
    const auto lhsPart = Exact(state, spv::OpFSub, sum, rhsPart);
    return {sum, Exact(state, spv::OpFAdd, Exact(state, spv::OpFSub, lhs, lhsPart), Exact(state, spv::OpFSub, rhs, rhsPart))};
}

std::uint32_t SplitHigh(SpirvEmitterState& state, std::uint32_t value) {
    const auto spread = Exact(state, spv::OpFMul, value, ConstantF64(state, 0x41a0000002000000ull));
    return Exact(state, spv::OpFSub, spread, Exact(state, spv::OpFSub, spread, value));
}

F64Pair TwoProduct(SpirvEmitterState& state, std::uint32_t lhs, std::uint32_t rhs) {
    const auto product = Exact(state, spv::OpFMul, lhs, rhs);
    const auto lhsHigh = SplitHigh(state, lhs);
    const auto rhsHigh = SplitHigh(state, rhs);
    const auto lhsLow = Exact(state, spv::OpFSub, lhs, lhsHigh);
    const auto rhsLow = Exact(state, spv::OpFSub, rhs, rhsHigh);
    auto error = Exact(state, spv::OpFSub, Exact(state, spv::OpFMul, lhsHigh, rhsHigh), product);
    error = Exact(state, spv::OpFAdd, error, Exact(state, spv::OpFMul, lhsHigh, rhsLow));
    error = Exact(state, spv::OpFAdd, error, Exact(state, spv::OpFMul, lhsLow, rhsHigh));
    return {product, Exact(state, spv::OpFAdd, error, Exact(state, spv::OpFMul, lhsLow, rhsLow))};
}

std::uint32_t AddRoundToOdd(SpirvEmitterState& state, std::uint32_t lhs, std::uint32_t rhs) {
    const auto sum = TwoSum(state, lhs, rhs);
    const auto rounded = Split(state, FromF64(state, sum.high));
    const auto error = Split(state, FromF64(state, sum.low));
    const auto inexact = Binary(state, spv::OpFUnordNotEqual, TypeBool(state), sum.low, ConstantF64(state, 0u));
    const auto signs = Binary(state, spv::OpBitwiseAnd, TypeU32(state), Binary(state, spv::OpBitwiseXor, TypeU32(state), rounded.high, error.high), ConstantU32(state, 0x80000000u));
    const auto awayFromZero = Binary(state, spv::OpINotEqual, TypeBool(state), signs, ConstantU32(state, 0u));
    const auto borrow = Select(state, TypeU32(state), Binary(state, spv::OpIEqual, TypeBool(state), rounded.low, ConstantU32(state, 0u)), ConstantU32(state, 1u), ConstantU32(state, 0u));
    const F64Bits decremented{Binary(state, spv::OpISub, TypeU32(state), rounded.low, ConstantU32(state, 1u)), Binary(state, spv::OpISub, TypeU32(state), rounded.high, borrow)};
    const auto truncated = SelectBits(state, awayFromZero, decremented, rounded);
    const F64Bits odd{Binary(state, spv::OpBitwiseOr, TypeU32(state), truncated.low, ConstantU32(state, 1u)), truncated.high};
    return ToF64(state, Join(state, SelectBits(state, inexact, odd, rounded)));
}

std::uint32_t FromF32Exact(SpirvEmitterState& state, std::uint32_t value) {
    const auto u32 = TypeU32(state);
    const auto bits = Unary(state, spv::OpBitcast, u32, value);
    const auto sign = Binary(state, spv::OpBitwiseAnd, u32, bits, ConstantU32(state, 0x80000000u));
    const auto magnitude = Binary(state, spv::OpBitwiseAnd, u32, bits, ConstantU32(state, 0x7fffffffu));
    const auto subnormal = Binary(state, spv::OpULessThan, TypeBool(state), magnitude, ConstantU32(state, 0x00800000u));
    const auto scaled = Exact(state, spv::OpFMul, Unary(state, spv::OpConvertUToF, TypeF64(state), magnitude), ConstantF64(state, 0x36a0000000000000ull));
    const F64Bits normal{Binary(state, spv::OpShiftLeftLogical, u32, magnitude, ConstantU32(state, 29u)), Binary(state, spv::OpIAdd, u32, Binary(state, spv::OpShiftRightLogical, u32, magnitude, ConstantU32(state, 3u)), ConstantU32(state, 896u << 20u))};
    const F64Bits special{normal.low, Binary(state, spv::OpBitwiseOr, u32, Binary(state, spv::OpShiftRightLogical, u32, Binary(state, spv::OpBitwiseAnd, u32, magnitude, ConstantU32(state, 0x007fffffu)), ConstantU32(state, 3u)), ConstantU32(state, 0x7ff00000u))};
    const auto nonFinite = Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), magnitude, ConstantU32(state, 0x7f800000u));
    const auto unsignedBits = SelectBits(state, nonFinite, special, Split(state, FromF64(state, Select(state, TypeF64(state), subnormal, scaled, ToF64(state, Join(state, normal))))));
    return ToF64(state, Join(state, {unsignedBits.low, Binary(state, spv::OpBitwiseOr, u32, unsignedBits.high, sign)}));
}

std::uint32_t RoundToPrecision(SpirvEmitterState& state, std::uint32_t value, std::uint32_t fractionBits, std::uint32_t smallestStep) {
    const auto u32 = TypeU32(state);
    const auto bits = Split(state, FromF64(state, value));
    const auto exponent = Unary(state, spv::OpBitcast, TypeI32(state), ExponentField(state, bits.high));
    const auto step = Glsl(state, TypeI32(state), GLSLstd450SMax, Binary(state, spv::OpISub, TypeI32(state), exponent, ConstantI32(state, static_cast<std::int32_t>(fractionBits))), ConstantI32(state, static_cast<std::int32_t>(smallestStep)));
    const auto sign = Binary(state, spv::OpBitwiseAnd, u32, bits.high, ConstantU32(state, 0x80000000u));
    const auto magicExponent = Binary(state, spv::OpShiftLeftLogical, u32, Unary(state, spv::OpBitcast, u32, Binary(state, spv::OpIAdd, TypeI32(state), step, ConstantI32(state, 52))), ConstantU32(state, 20u));
    const auto magic = ToF64(state, Join(state, {ConstantU32(state, 0u), Binary(state, spv::OpBitwiseOr, u32, sign, magicExponent)}));
    const auto rounded = Split(state, FromF64(state, Exact(state, spv::OpFSub, Exact(state, spv::OpFAdd, value, magic), magic)));
    return ToF64(state, Join(state, {rounded.low, Binary(state, spv::OpBitwiseOr, u32, Binary(state, spv::OpBitwiseAnd, u32, rounded.high, ConstantU32(state, 0x7fffffffu)), sign)}));
}

std::uint32_t RoundToPrecisionDirected(SpirvEmitterState& state, std::uint32_t value, std::uint32_t fractionBits, std::uint32_t smallestStep, std::uint32_t rounding) {
    const auto bits = Split(state, FromF64(state, value));
    const auto exponent = Unary(state, spv::OpBitcast, TypeI32(state), ExponentField(state, bits.high));
    const auto step = Glsl(state, TypeI32(state), GLSLstd450SMax, Binary(state, spv::OpISub, TypeI32(state), exponent, ConstantI32(state, static_cast<std::int32_t>(fractionBits))), ConstantI32(state, static_cast<std::int32_t>(smallestStep)));
    const auto unbiased = Binary(state, spv::OpISub, TypeI32(state), step, ConstantI32(state, 1023));
    const auto scaled = Exact(state, spv::OpFMul, value, PowerOfTwo(state, Unary(state, spv::OpSNegate, TypeI32(state), unbiased)));
    std::uint32_t integral = 0;
    if (rounding == 3u) {
        integral = Trunc(state, FromF64(state, scaled));
    } else if (rounding == 2u) {
        integral = Floor(state, FromF64(state, scaled));
    } else {
        integral = Unary(state, spv::OpFNegate, TypeF64(state), Floor(state, FromF64(state, Unary(state, spv::OpFNegate, TypeF64(state), scaled))));
    }
    return Exact(state, spv::OpFMul, integral, PowerOfTwo(state, unbiased));
}

std::uint32_t F32BitsOfRounded(SpirvEmitterState& state, std::uint32_t value) {
    const auto u32 = TypeU32(state);
    const auto bits = Split(state, FromF64(state, value));
    const auto sign = Binary(state, spv::OpBitwiseAnd, u32, bits.high, ConstantU32(state, 0x80000000u));
    const auto exponent = ExponentField(state, bits.high);
    const auto fraction = Binary(state, spv::OpBitwiseOr, u32, Binary(state, spv::OpShiftLeftLogical, u32, Binary(state, spv::OpBitwiseAnd, u32, bits.high, ConstantU32(state, 0x000fffffu)), ConstantU32(state, 3u)), Binary(state, spv::OpShiftRightLogical, u32, bits.low, ConstantU32(state, 29u)));
    const auto normal = Binary(state, spv::OpBitwiseOr, u32, Binary(state, spv::OpShiftLeftLogical, u32, Binary(state, spv::OpISub, u32, exponent, ConstantU32(state, 896u)), ConstantU32(state, 23u)), fraction);
    const auto magnitude = ToF64(state, Join(state, {bits.low, Binary(state, spv::OpBitwiseAnd, u32, bits.high, ConstantU32(state, 0x7fffffffu))}));
    const auto subnormal = Unary(state, spv::OpConvertFToU, u32, Exact(state, spv::OpFMul, magnitude, ConstantF64(state, 0x4940000000000000ull)));
    auto result = Select(state, u32, Binary(state, spv::OpULessThan, TypeBool(state), exponent, ConstantU32(state, 897u)), subnormal, normal);
    result = Select(state, u32, Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), exponent, ConstantU32(state, 1151u)), ConstantU32(state, 0x7f800000u), result);
    return Binary(state, spv::OpBitwiseOr, u32, result, sign);
}

std::uint32_t NonFinite32(SpirvEmitterState& state, std::uint32_t bits) {
    const auto exponent = Binary(state, spv::OpBitwiseAnd, TypeU32(state), bits, ConstantU32(state, 0x7f800000u));
    return Binary(state, spv::OpIEqual, TypeBool(state), exponent, ConstantU32(state, 0x7f800000u));
}

std::uint32_t Nan32(SpirvEmitterState& state, std::uint32_t bits) {
    return Binary(state, spv::OpUGreaterThan, TypeBool(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), bits, ConstantU32(state, 0x7fffffffu)), ConstantU32(state, 0x7f800000u));
}

std::uint32_t DirectedF32Limits(SpirvEmitterState& state, std::uint32_t rounded, std::uint32_t exact, std::uint32_t product, std::uint32_t addend, std::uint32_t rounding) {
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto bits = Split(state, FromF64(state, rounded));
    const auto sign = Binary(state, spv::OpBitwiseAnd, u32, bits.high, ConstantU32(state, 0x80000000u));
    const auto magnitude = Binary(state, spv::OpBitwiseAnd, u32, bits.high, ConstantU32(state, 0x7fffffffu));
    const auto exactMagnitude = Binary(state, spv::OpBitwiseAnd, u32, Split(state, FromF64(state, exact)).high, ConstantU32(state, 0x7fffffffu));
    const auto exactFinite = Binary(state, spv::OpULessThan, boolean, exactMagnitude, ConstantU32(state, 0x7ff00000u));
    const auto overflow = Binary(state, spv::OpLogicalAnd, boolean, Binary(state, spv::OpUGreaterThanEqual, boolean, magnitude, ConstantU32(state, 0x47f00000u)), exactFinite);
    const auto negative = Binary(state, spv::OpINotEqual, boolean, sign, ConstantU32(state, 0u));
    std::uint32_t limit = ConstantU32(state, 0x47efffffu);
    if (rounding == 1u) limit = Select(state, u32, negative, ConstantU32(state, 0x47efffffu), ConstantU32(state, 0x47f00000u));
    if (rounding == 2u) limit = Select(state, u32, negative, ConstantU32(state, 0x47f00000u), ConstantU32(state, 0x47efffffu));
    const auto limitLow = Select(state, u32, Binary(state, spv::OpIEqual, boolean, limit, ConstantU32(state, 0x47f00000u)), ConstantU32(state, 0u), ConstantU32(state, 0xe0000000u));
    auto result = SelectBits(state, overflow, {limitLow, Binary(state, spv::OpBitwiseOr, u32, sign, limit)}, bits);
    if (rounding == 2u) {
        const auto zeroBits = [&](F64Bits value, std::uint32_t highMask) {
            return Binary(state, spv::OpLogicalAnd, boolean, Binary(state, spv::OpIEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, value.high, ConstantU32(state, highMask)), ConstantU32(state, 0u)), Binary(state, spv::OpIEqual, boolean, value.low, ConstantU32(state, 0u)));
        };
        const auto positiveZeros = Binary(state, spv::OpLogicalAnd, boolean, zeroBits(Split(state, FromF64(state, product)), 0xffffffffu), zeroBits(Split(state, FromF64(state, addend)), 0xffffffffu));
        const auto negativeZero = Binary(state, spv::OpLogicalAnd, boolean, zeroBits(Split(state, FromF64(state, exact)), 0x7fffffffu), Unary(state, spv::OpLogicalNot, boolean, positiveZeros));
        result = SelectBits(state, negativeZero, {ConstantU32(state, 0u), ConstantU32(state, 0x80000000u)}, result);
    }
    return ToF64(state, Join(state, result));
}

std::uint32_t FmaScaleF32(SpirvEmitterState& state, std::uint32_t lhs, std::uint32_t rhs, std::uint32_t addend, std::uint32_t scale, std::uint32_t rounding, bool flushTiny) {
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto product = Exact(state, spv::OpFMul, FromF32Exact(state, lhs), FromF32Exact(state, rhs));
    const auto wideAddend = FromF32Exact(state, addend);
    const auto sum = AddRoundToOdd(state, product, wideAddend);
    const auto scaled = Exact(state, spv::OpFMul, sum, PowerOfTwo(state, scale));
    const auto rounded = rounding == 0u ? RoundToPrecision(state, scaled, 23u, 874u) : DirectedF32Limits(state, RoundToPrecisionDirected(state, scaled, 23u, 874u, rounding), sum, product, wideAddend, rounding);
    auto finite = F32BitsOfRounded(state, rounded);
    if (flushTiny) {
        const auto unboundedRounded = rounding == 0u ? RoundToPrecision(state, scaled, 23u, 1u) : RoundToPrecisionDirected(state, scaled, 23u, 1u, rounding);
        const auto unboundedMagnitude = Binary(state, spv::OpBitwiseAnd, u32, Split(state, FromF64(state, unboundedRounded)).high, ConstantU32(state, 0x7fffffffu));
        const auto tiny = Binary(state, spv::OpULessThan, boolean, unboundedMagnitude, ConstantU32(state, 0x38100000u));
        finite = Select(state, u32, tiny, Binary(state, spv::OpBitwiseAnd, u32, finite, ConstantU32(state, 0x80000000u)), finite);
    }
    const auto inputs = std::array{Unary(state, spv::OpBitcast, u32, lhs), Unary(state, spv::OpBitcast, u32, rhs), Unary(state, spv::OpBitcast, u32, addend)};
    const auto unbounded = Split(state, FromF64(state, Exact(state, spv::OpFAdd, product, wideAddend)));
    auto special = Select(state, u32, Classify(state, Join(state, unbounded)).nan, ConstantU32(state, 0xffc00000u), Binary(state, spv::OpBitwiseOr, u32, Binary(state, spv::OpBitwiseAnd, u32, unbounded.high, ConstantU32(state, 0x80000000u)), ConstantU32(state, 0x7f800000u)));
    auto nonFinite = NonFinite32(state, inputs[0]);
    for (const auto input : {inputs[1], inputs[2]}) nonFinite = Binary(state, spv::OpLogicalOr, boolean, nonFinite, NonFinite32(state, input));
    const auto zero = [&](std::uint32_t bits) { return Binary(state, spv::OpIEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, bits, ConstantU32(state, 0x7fffffffu)), ConstantU32(state, 0u)); };
    const auto infinite = [&](std::uint32_t bits) { return Binary(state, spv::OpIEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, bits, ConstantU32(state, 0x7fffffffu)), ConstantU32(state, 0x7f800000u)); };
    const auto invalidProduct = Binary(state, spv::OpLogicalOr, boolean, Binary(state, spv::OpLogicalAnd, boolean, infinite(inputs[0]), zero(inputs[1])), Binary(state, spv::OpLogicalAnd, boolean, zero(inputs[0]), infinite(inputs[1])));
    const auto quiet = [&](std::uint32_t bits) { return Binary(state, spv::OpBitwiseOr, u32, bits, ConstantU32(state, 0x00400000u)); };
    special = Select(state, u32, Binary(state, spv::OpLogicalAnd, boolean, Nan32(state, inputs[2]), Unary(state, spv::OpLogicalNot, boolean, invalidProduct)), quiet(inputs[2]), special);
    special = Select(state, u32, Nan32(state, inputs[1]), quiet(inputs[1]), special);
    special = Select(state, u32, Nan32(state, inputs[0]), quiet(inputs[0]), special);
    return Unary(state, spv::OpBitcast, TypeF32(state), Select(state, u32, nonFinite, special, finite));
}

std::uint32_t FlushDenormal32(SpirvEmitterState& state, std::uint32_t value, bool flush, std::uint32_t smallestNormal) {
    if (!flush) return value;
    const auto u32 = TypeU32(state);
    const auto bits = Unary(state, spv::OpBitcast, u32, value);
    const auto magnitude = Binary(state, spv::OpBitwiseAnd, u32, bits, ConstantU32(state, 0x7fffffffu));
    const auto denormal = Binary(state, spv::OpLogicalAnd, TypeBool(state), Binary(state, spv::OpINotEqual, TypeBool(state), magnitude, ConstantU32(state, 0u)), Binary(state, spv::OpULessThan, TypeBool(state), magnitude, ConstantU32(state, smallestNormal)));
    return Unary(state, spv::OpBitcast, TypeF32(state), Select(state, u32, denormal, Binary(state, spv::OpBitwiseAnd, u32, bits, ConstantU32(state, 0x80000000u)), bits));
}

std::uint32_t Interpolate(SpirvEmitterState& state, std::uint32_t delta, std::uint32_t coordinate, std::uint32_t base, bool halfResult, std::uint32_t mode) {
    const auto u32 = TypeU32(state);
    const bool quietNans = halfResult || (mode & InterpolationQuiet) != 0u;
    const bool flush32 = (mode & InterpolationFlush32) != 0u;
    const bool flush16 = (mode & InterpolationFlush16) != 0u;
    delta = FlushDenormal32(state, delta, flush16, 0x38800000u);
    coordinate = FlushDenormal32(state, coordinate, flush32, 0x00800000u);
    base = halfResult ? FlushDenormal32(state, base, flush32, 0x00800000u) : FlushDenormal32(state, base, flush16, 0x38800000u);
    const auto product = Exact(state, spv::OpFMul, FromF32Exact(state, delta), FromF32Exact(state, coordinate));
    const auto sum = AddRoundToOdd(state, product, FromF32Exact(state, base));
    const std::uint32_t rounding16 = halfResult ? (mode >> InterpolationRound16Shift) & 3u : 0u;
    const std::uint32_t rounding32 = halfResult ? 0u : (mode >> InterpolationRound32Shift) & 3u;
    auto rounded = halfResult ? (rounding16 == 0u ? RoundToPrecision(state, sum, 10u, 999u) : RoundToPrecisionDirected(state, sum, 10u, 999u, rounding16)) : (rounding32 == 0u ? RoundToPrecision(state, sum, 23u, 874u) : RoundToPrecisionDirected(state, sum, 23u, 874u, rounding32));
    if (halfResult) {
        const auto bits = Split(state, FromF64(state, rounded));
        const auto sign = Binary(state, spv::OpBitwiseAnd, u32, bits.high, ConstantU32(state, 0x80000000u));
        const auto magnitude = Binary(state, spv::OpBitwiseAnd, u32, bits.high, ConstantU32(state, 0x7fffffffu));
        if (rounding16 == 0u) {
            const auto overflow = Binary(state, spv::OpUGreaterThan, TypeBool(state), magnitude, ConstantU32(state, 0x40f00000u));
            rounded = ToF64(state, Join(state, SelectBits(state, overflow, {ConstantU32(state, 0u), Binary(state, spv::OpBitwiseOr, u32, sign, ConstantU32(state, 0x40f00000u))}, bits)));
        } else {
            const auto overflow = Binary(state, spv::OpUGreaterThan, TypeBool(state), magnitude, ConstantU32(state, 0x40effc00u));
            const auto negative = Binary(state, spv::OpINotEqual, TypeBool(state), sign, ConstantU32(state, 0u));
            auto limit = ConstantU32(state, 0x40effc00u);
            if (rounding16 == 1u) limit = Select(state, u32, negative, ConstantU32(state, 0x40effc00u), ConstantU32(state, 0x40f00000u));
            if (rounding16 == 2u) limit = Select(state, u32, negative, ConstantU32(state, 0x40f00000u), ConstantU32(state, 0x40effc00u));
            rounded = ToF64(state, Join(state, SelectBits(state, overflow, {ConstantU32(state, 0u), Binary(state, spv::OpBitwiseOr, u32, sign, limit)}, bits)));
            if (rounding16 == 2u) {
                const auto boolean = TypeBool(state);
                const auto zeroBits = [&](F64Bits value, std::uint32_t highMask) {
                    return Binary(state, spv::OpLogicalAnd, boolean, Binary(state, spv::OpIEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, value.high, ConstantU32(state, highMask)), ConstantU32(state, 0u)), Binary(state, spv::OpIEqual, boolean, value.low, ConstantU32(state, 0u)));
                };
                const auto positiveZeros = Binary(state, spv::OpLogicalAnd, boolean, zeroBits(Split(state, FromF64(state, product)), 0xffffffffu), zeroBits(Split(state, FromF64(state, FromF32Exact(state, base))), 0xffffffffu));
                const auto negativeZero = Binary(state, spv::OpLogicalAnd, boolean, zeroBits(Split(state, FromF64(state, sum)), 0x7fffffffu), Unary(state, spv::OpLogicalNot, boolean, positiveZeros));
                rounded = ToF64(state, Join(state, SelectBits(state, negativeZero, {ConstantU32(state, 0u), ConstantU32(state, 0x80000000u)}, Split(state, FromF64(state, rounded)))));
            }
        }
    }
    if (!halfResult && rounding32 != 0u) {
        const auto bits = Split(state, FromF64(state, rounded));
        const auto sign = Binary(state, spv::OpBitwiseAnd, u32, bits.high, ConstantU32(state, 0x80000000u));
        const auto magnitude = Binary(state, spv::OpBitwiseAnd, u32, bits.high, ConstantU32(state, 0x7fffffffu));
        const auto sumMagnitude = Binary(state, spv::OpBitwiseAnd, u32, Split(state, FromF64(state, sum)).high, ConstantU32(state, 0x7fffffffu));
        const auto exactFinite = Binary(state, spv::OpULessThan, TypeBool(state), sumMagnitude, ConstantU32(state, 0x7ff00000u));
        const auto overflow = Binary(state, spv::OpLogicalAnd, TypeBool(state), Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), magnitude, ConstantU32(state, 0x47f00000u)), exactFinite);
        const auto negative = Binary(state, spv::OpINotEqual, TypeBool(state), sign, ConstantU32(state, 0u));
        std::uint32_t limit = ConstantU32(state, 0x47efffffu);
        if (rounding32 == 1u) limit = Select(state, u32, negative, ConstantU32(state, 0x47efffffu), ConstantU32(state, 0x47f00000u));
        if (rounding32 == 2u) limit = Select(state, u32, negative, ConstantU32(state, 0x47f00000u), ConstantU32(state, 0x47efffffu));
        const auto limitLow = Select(state, u32, Binary(state, spv::OpIEqual, TypeBool(state), limit, ConstantU32(state, 0x47f00000u)), ConstantU32(state, 0u), ConstantU32(state, 0xe0000000u));
        rounded = ToF64(state, Join(state, SelectBits(state, overflow, {limitLow, Binary(state, spv::OpBitwiseOr, u32, sign, limit)}, bits)));
        if (rounding32 == 2u) {
            const auto boolean = TypeBool(state);
            const auto zeroBits = [&](F64Bits value, std::uint32_t highMask) {
                return Binary(state, spv::OpLogicalAnd, boolean, Binary(state, spv::OpIEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, value.high, ConstantU32(state, highMask)), ConstantU32(state, 0u)), Binary(state, spv::OpIEqual, boolean, value.low, ConstantU32(state, 0u)));
            };
            const auto positiveZeros = Binary(state, spv::OpLogicalAnd, boolean, zeroBits(Split(state, FromF64(state, product)), 0xffffffffu), zeroBits(Split(state, FromF64(state, FromF32Exact(state, base))), 0xffffffffu));
            const auto negativeZero = Binary(state, spv::OpLogicalAnd, boolean, zeroBits(Split(state, FromF64(state, sum)), 0x7fffffffu), Unary(state, spv::OpLogicalNot, boolean, positiveZeros));
            rounded = ToF64(state, Join(state, SelectBits(state, negativeZero, {ConstantU32(state, 0u), ConstantU32(state, 0x80000000u)}, Split(state, FromF64(state, rounded)))));
        }
    }
    auto finite = F32BitsOfRounded(state, rounded);
    if (!halfResult && (mode & InterpolationFlushResult32) != 0u) {
        const auto boolean = TypeBool(state);
        const auto unboundedRounded = rounding32 == 0u ? RoundToPrecision(state, sum, 23u, 1u) : RoundToPrecisionDirected(state, sum, 23u, 1u, rounding32);
        const auto unboundedMagnitude = Binary(state, spv::OpBitwiseAnd, u32, Split(state, FromF64(state, unboundedRounded)).high, ConstantU32(state, 0x7fffffffu));
        const auto tiny = Binary(state, spv::OpULessThan, boolean, unboundedMagnitude, ConstantU32(state, 0x38100000u));
        finite = Select(state, u32, tiny, Binary(state, spv::OpBitwiseAnd, u32, finite, ConstantU32(state, 0x80000000u)), finite);
    }
    const auto inputs = std::array{Unary(state, spv::OpBitcast, u32, delta), Unary(state, spv::OpBitcast, u32, coordinate), Unary(state, spv::OpBitcast, u32, base)};
    const auto unbounded = Split(state, FromF64(state, Exact(state, spv::OpFAdd, product, FromF32Exact(state, base))));
    auto special = Select(state, u32, Classify(state, Join(state, unbounded)).nan, ConstantU32(state, 0xffc00000u), Binary(state, spv::OpBitwiseOr, u32, Binary(state, spv::OpBitwiseAnd, u32, unbounded.high, ConstantU32(state, 0x80000000u)), ConstantU32(state, 0x7f800000u)));
    auto nonFinite = NonFinite32(state, inputs[0]);
    for (const auto input : {inputs[1], inputs[2]}) nonFinite = Binary(state, spv::OpLogicalOr, TypeBool(state), nonFinite, NonFinite32(state, input));
    const auto zero = [&](std::uint32_t bits) { return Binary(state, spv::OpIEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, u32, bits, ConstantU32(state, 0x7fffffffu)), ConstantU32(state, 0u)); };
    const auto infinite = [&](std::uint32_t bits) { return Binary(state, spv::OpIEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, u32, bits, ConstantU32(state, 0x7fffffffu)), ConstantU32(state, 0x7f800000u)); };
    const auto invalidProduct = Binary(state, spv::OpLogicalOr, TypeBool(state), Binary(state, spv::OpLogicalAnd, TypeBool(state), infinite(inputs[0]), zero(inputs[1])), Binary(state, spv::OpLogicalAnd, TypeBool(state), zero(inputs[0]), infinite(inputs[1])));
    const auto quiet = [&](std::uint32_t bits) { return quietNans ? Binary(state, spv::OpBitwiseOr, u32, bits, ConstantU32(state, 0x00400000u)) : bits; };
    special = Select(state, u32, Binary(state, spv::OpLogicalAnd, TypeBool(state), Nan32(state, inputs[2]), Unary(state, spv::OpLogicalNot, TypeBool(state), invalidProduct)), quiet(inputs[2]), special);
    special = Select(state, u32, Nan32(state, inputs[1]), quiet(inputs[1]), special);
    special = Select(state, u32, Nan32(state, inputs[0]), quiet(inputs[0]), special);
    const auto result = Unary(state, spv::OpBitcast, TypeF32(state), Select(state, u32, nonFinite, special, finite));
    return halfResult ? FlushDenormal32(state, result, (mode & InterpolationFlushResult16) != 0u, 0x38800000u) : FlushDenormal32(state, result, (mode & InterpolationFlushResult32) != 0u, 0x00800000u);
}

std::uint32_t InterpolateInteger(SpirvEmitterState& state, std::uint32_t delta, std::uint32_t coordinate, std::uint32_t base, bool halfResult, std::uint32_t mode) {
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto i32 = TypeI32(state);
    const auto boolean = TypeBool(state);
    const bool quietNans = halfResult || (mode & InterpolationQuiet) != 0u;
    const bool flush32 = (mode & InterpolationFlush32) != 0u;
    const bool flush16 = (mode & InterpolationFlush16) != 0u;
    const std::uint32_t rounding16 = halfResult ? (mode >> InterpolationRound16Shift) & 3u : 0u;
    const std::uint32_t rounding = halfResult ? rounding16 : (mode >> InterpolationRound32Shift) & 3u;
    delta = FlushDenormal32(state, delta, flush16, 0x38800000u);
    coordinate = FlushDenormal32(state, coordinate, flush32, 0x00800000u);
    base = halfResult ? FlushDenormal32(state, base, flush32, 0x00800000u) : FlushDenormal32(state, base, flush16, 0x38800000u);
    const auto c32 = [&](std::uint32_t value) { return ConstantU32(state, value); };
    const auto c64 = [&](std::uint64_t value) { return state.module.Constant(spv::OpConstant, u64, static_cast<std::uint32_t>(value), static_cast<std::uint32_t>(value >> 32u)); };
    const auto ci = [&](std::int32_t value) { return ConstantI32(state, value); };
    const auto op = [&](spv::Op opcode, std::uint32_t type, std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, opcode, type, lhs, rhs); };
    const auto pick = [&](std::uint32_t type, std::uint32_t condition, std::uint32_t whenTrue, std::uint32_t whenFalse) { return Select(state, type, condition, whenTrue, whenFalse); };
    const auto all = [&](std::uint32_t lhs, std::uint32_t rhs) { return op(spv::OpLogicalAnd, boolean, lhs, rhs); };
    const auto any = [&](std::uint32_t lhs, std::uint32_t rhs) { return op(spv::OpLogicalOr, boolean, lhs, rhs); };
    const auto not_ = [&](std::uint32_t value) { return Unary(state, spv::OpLogicalNot, boolean, value); };
    const auto msb64 = [&](std::uint32_t value) {
        const auto high = Unary(state, spv::OpUConvert, u32, op(spv::OpShiftRightLogical, u64, value, c32(32u)));
        const auto low = Unary(state, spv::OpUConvert, u32, value);
        return pick(i32, op(spv::OpINotEqual, boolean, high, c32(0u)), op(spv::OpIAdd, i32, Glsl(state, i32, GLSLstd450FindUMsb, high), ci(32)), Glsl(state, i32, GLSLstd450FindUMsb, low));
    };
    struct Decoded {
        std::uint32_t sign;
        std::uint32_t mantissa;
        std::uint32_t exponent;
        std::uint32_t zero;
    };
    const auto decode = [&](std::uint32_t bits) {
        const auto field = op(spv::OpBitwiseAnd, u32, op(spv::OpShiftRightLogical, u32, bits, c32(23u)), c32(0xffu));
        const auto fraction = op(spv::OpBitwiseAnd, u32, bits, c32(0x007fffffu));
        const auto normal = op(spv::OpINotEqual, boolean, field, c32(0u));
        const auto mantissa = Unary(state, spv::OpUConvert, u64, pick(u32, normal, op(spv::OpBitwiseOr, u32, fraction, c32(0x00800000u)), fraction));
        const auto exponent = op(spv::OpISub, i32, Unary(state, spv::OpBitcast, i32, pick(u32, normal, field, c32(1u))), ci(150));
        return Decoded{op(spv::OpShiftRightLogical, u32, bits, c32(31u)), mantissa, exponent, op(spv::OpIEqual, boolean, op(spv::OpBitwiseAnd, u32, bits, c32(0x7fffffffu)), c32(0u))};
    };
    const auto inputs = std::array{Unary(state, spv::OpBitcast, u32, delta), Unary(state, spv::OpBitcast, u32, coordinate), Unary(state, spv::OpBitcast, u32, base)};
    const auto d = decode(inputs[0]);
    const auto c = decode(inputs[1]);
    const auto b = decode(inputs[2]);
    const auto productSign = op(spv::OpBitwiseXor, u32, d.sign, c.sign);
    const auto productZero = any(d.zero, c.zero);
    const auto normalize = [&](std::uint32_t mantissa, std::uint32_t exponent, std::uint32_t& shiftedExponent) {
        const auto shift = op(spv::OpISub, i32, ci(62), msb64(mantissa));
        shiftedExponent = op(spv::OpISub, i32, exponent, shift);
        return op(spv::OpShiftLeftLogical, u64, mantissa, shift);
    };
    std::uint32_t productExponent = 0;
    std::uint32_t baseExponent = 0;
    const auto product = normalize(op(spv::OpIMul, u64, d.mantissa, c.mantissa), op(spv::OpIAdd, i32, d.exponent, c.exponent), productExponent);
    const auto addend = normalize(b.mantissa, b.exponent, baseExponent);
    const auto productLeads = any(b.zero, all(not_(productZero), op(spv::OpSGreaterThanEqual, boolean, productExponent, baseExponent)));
    const auto leading = pick(u64, productLeads, product, addend);
    const auto trailing = pick(u64, productLeads, pick(u64, b.zero, c64(0u), addend), pick(u64, productZero, c64(0u), product));
    const auto exponent = pick(i32, productLeads, productExponent, baseExponent);
    const auto leadingSign = pick(u32, productLeads, productSign, b.sign);
    const auto trailingSign = pick(u32, productLeads, b.sign, productSign);
    const auto distance = Glsl(state, i32, GLSLstd450SClamp, op(spv::OpISub, i32, exponent, pick(i32, productLeads, baseExponent, productExponent)), ci(0), ci(63));
    const auto lost = op(spv::OpINotEqual, boolean, op(spv::OpBitwiseAnd, u64, trailing, op(spv::OpISub, u64, op(spv::OpShiftLeftLogical, u64, c64(1u), distance), c64(1u))), c64(0u));
    const auto aligned = op(spv::OpBitwiseOr, u64, op(spv::OpShiftRightLogical, u64, trailing, distance), pick(u64, lost, c64(1u), c64(0u)));
    const auto sameSign = op(spv::OpIEqual, boolean, leadingSign, trailingSign);
    const auto leadingLarger = op(spv::OpUGreaterThanEqual, boolean, leading, aligned);
    const auto magnitude = pick(u64, sameSign, op(spv::OpIAdd, u64, leading, aligned), pick(u64, leadingLarger, op(spv::OpISub, u64, leading, aligned), op(spv::OpISub, u64, aligned, leading)));
    const auto sign = pick(u32, any(sameSign, leadingLarger), leadingSign, trailingSign);
    const std::int32_t precision = halfResult ? 11 : 24;
    const std::int32_t smallestStep = halfResult ? -24 : -149;
    const auto top = op(spv::OpIAdd, i32, msb64(magnitude), exponent);
    const auto step = Glsl(state, i32, GLSLstd450SMax, op(spv::OpISub, i32, top, ci(precision - 1)), ci(smallestStep));
    const auto roundSignificand = [&](std::uint32_t gridStep) {
        const auto drop = op(spv::OpISub, i32, gridStep, exponent);
        const auto kept = op(spv::OpSLessThanEqual, boolean, drop, ci(0));
        const auto beyond = op(spv::OpSGreaterThan, boolean, drop, ci(64));
        const auto dropped = Glsl(state, i32, GLSLstd450SClamp, drop, ci(1), ci(64));
        const auto whole = op(spv::OpIEqual, boolean, dropped, ci(64));
        const auto shift = Glsl(state, i32, GLSLstd450SMin, dropped, ci(63));
        const auto widened = op(spv::OpShiftLeftLogical, u64, magnitude, Glsl(state, i32, GLSLstd450SClamp, Unary(state, spv::OpSNegate, i32, drop), ci(0), ci(63)));
        const auto truncated = pick(u64, whole, c64(0u), op(spv::OpShiftRightLogical, u64, magnitude, shift));
        const auto remainder = pick(u64, whole, magnitude, op(spv::OpBitwiseAnd, u64, magnitude, op(spv::OpISub, u64, op(spv::OpShiftLeftLogical, u64, c64(1u), shift), c64(1u))));
        const auto halfway = op(spv::OpShiftLeftLogical, u64, c64(1u), op(spv::OpISub, i32, dropped, ci(1)));
        const auto inexact = all(not_(kept), op(spv::OpINotEqual, boolean, remainder, c64(0u)));
        std::uint32_t increment = 0;
        if (rounding == 0u) {
            const auto above = all(not_(beyond), op(spv::OpUGreaterThan, boolean, remainder, halfway));
            const auto tie = all(not_(beyond), op(spv::OpIEqual, boolean, remainder, halfway));
            increment = all(not_(kept), any(above, all(tie, op(spv::OpINotEqual, boolean, op(spv::OpBitwiseAnd, u64, truncated, c64(1u)), c64(0u)))));
        } else if (rounding == 1u) {
            increment = all(inexact, op(spv::OpIEqual, boolean, sign, c32(0u)));
        } else if (rounding == 2u) {
            increment = all(inexact, op(spv::OpIEqual, boolean, sign, c32(1u)));
        } else {
            increment = ConstantBool(state, false);
        }
        return Unary(state, spv::OpUConvert, u32, pick(u64, kept, widened, op(spv::OpIAdd, u64, truncated, pick(u64, increment, c64(1u), c64(0u)))));
    };
    const auto rounded = roundSignificand(step);
    const auto roundedTop = Glsl(state, i32, GLSLstd450FindUMsb, rounded);
    const auto biased = op(spv::OpIAdd, i32, op(spv::OpIAdd, i32, roundedTop, step), ci(127));
    const auto normalFraction = pick(u32, op(spv::OpSGreaterThan, boolean, roundedTop, ci(23)),
        op(spv::OpShiftRightLogical, u32, rounded, Glsl(state, i32, GLSLstd450SClamp, op(spv::OpISub, i32, roundedTop, ci(23)), ci(0), ci(31))),
        op(spv::OpShiftLeftLogical, u32, rounded, Glsl(state, i32, GLSLstd450SClamp, op(spv::OpISub, i32, ci(23), roundedTop), ci(0), ci(31))));
    const auto normalBits = op(spv::OpBitwiseOr, u32, op(spv::OpShiftLeftLogical, u32, Unary(state, spv::OpBitcast, u32, Glsl(state, i32, GLSLstd450SClamp, biased, ci(1), ci(254))), c32(23u)), op(spv::OpBitwiseAnd, u32, normalFraction, c32(0x007fffffu)));
    auto unsignedBits = pick(u32, op(spv::OpSGreaterThanEqual, boolean, biased, ci(1)), normalBits, rounded);
    unsignedBits = pick(u32, op(spv::OpSGreaterThanEqual, boolean, biased, ci(255)), c32(0x7f800000u), unsignedBits);
    unsignedBits = pick(u32, op(spv::OpIEqual, boolean, rounded, c32(0u)), c32(0u), unsignedBits);
    if (!halfResult && rounding != 0u) {
        const auto negativeResult = op(spv::OpIEqual, boolean, sign, c32(1u));
        auto f32Limit = c32(0x7f7fffffu);
        if (rounding == 1u) f32Limit = pick(u32, negativeResult, c32(0x7f7fffffu), c32(0x7f800000u));
        if (rounding == 2u) f32Limit = pick(u32, negativeResult, c32(0x7f800000u), c32(0x7f7fffffu));
        unsignedBits = pick(u32, op(spv::OpIEqual, boolean, unsignedBits, c32(0x7f800000u)), f32Limit, unsignedBits);
    }
    if (halfResult) {
        if (rounding16 == 0u) {
            unsignedBits = pick(u32, op(spv::OpUGreaterThan, boolean, unsignedBits, c32(0x47800000u)), c32(0x47800000u), unsignedBits);
        } else {
            auto limit = c32(0x477fe000u);
            const auto negative = op(spv::OpIEqual, boolean, sign, c32(1u));
            if (rounding16 == 1u) limit = pick(u32, negative, c32(0x477fe000u), c32(0x47800000u));
            if (rounding16 == 2u) limit = pick(u32, negative, c32(0x47800000u), c32(0x477fe000u));
            unsignedBits = pick(u32, op(spv::OpUGreaterThan, boolean, unsignedBits, c32(0x477fe000u)), limit, unsignedBits);
        }
    }
    const auto bothZero = all(productZero, b.zero);
    const auto zeroSign = rounding == 2u ? pick(u32, bothZero, op(spv::OpBitwiseOr, u32, productSign, b.sign), c32(1u)) : pick(u32, bothZero, op(spv::OpBitwiseAnd, u32, productSign, b.sign), c32(0u));
    const auto exactZero = op(spv::OpIEqual, boolean, magnitude, c64(0u));
    auto finite = op(spv::OpBitwiseOr, u32, pick(u32, exactZero, c32(0u), unsignedBits), op(spv::OpShiftLeftLogical, u32, pick(u32, exactZero, zeroSign, sign), c32(31u)));
    if (!halfResult && (mode & InterpolationFlushResult32) != 0u) {
        const auto ustep = op(spv::OpISub, i32, top, ci(precision - 1));
        const auto urounded = roundSignificand(ustep);
        const auto uroundedTop = Glsl(state, i32, GLSLstd450FindUMsb, urounded);
        const auto ubiased = op(spv::OpIAdd, i32, op(spv::OpIAdd, i32, uroundedTop, ustep), ci(127));
        const auto tinyUnbounded = all(not_(exactZero), op(spv::OpSGreaterThan, boolean, ci(1), ubiased));
        finite = op(spv::OpBitwiseAnd, u32, finite, pick(u32, tinyUnbounded, c32(0x80000000u), c32(0xffffffffu)));
    }
    const auto infinite = [&](std::uint32_t bits) { return op(spv::OpIEqual, boolean, op(spv::OpBitwiseAnd, u32, bits, c32(0x7fffffffu)), c32(0x7f800000u)); };
    const auto invalidProduct = any(all(infinite(inputs[0]), c.zero), all(d.zero, infinite(inputs[1])));
    const auto productNan = any(any(Nan32(state, inputs[0]), Nan32(state, inputs[1])), invalidProduct);
    const auto productInfinite = all(not_(productNan), any(infinite(inputs[0]), infinite(inputs[1])));
    const auto sumNan = any(any(productNan, Nan32(state, inputs[2])), all(all(productInfinite, infinite(inputs[2])), op(spv::OpINotEqual, boolean, productSign, b.sign)));
    const auto infinitySign = pick(u32, productInfinite, productSign, b.sign);
    auto special = pick(u32, sumNan, c32(0xffc00000u), op(spv::OpBitwiseOr, u32, op(spv::OpShiftLeftLogical, u32, infinitySign, c32(31u)), c32(0x7f800000u)));
    auto nonFinite = NonFinite32(state, inputs[0]);
    for (const auto input : {inputs[1], inputs[2]}) nonFinite = any(nonFinite, NonFinite32(state, input));
    const auto quiet = [&](std::uint32_t bits) { return quietNans ? op(spv::OpBitwiseOr, u32, bits, c32(0x00400000u)) : bits; };
    special = pick(u32, all(Nan32(state, inputs[2]), not_(invalidProduct)), quiet(inputs[2]), special);
    special = pick(u32, Nan32(state, inputs[1]), quiet(inputs[1]), special);
    special = pick(u32, Nan32(state, inputs[0]), quiet(inputs[0]), special);
    const auto result = Unary(state, spv::OpBitcast, TypeF32(state), pick(u32, nonFinite, special, finite));
    return halfResult ? FlushDenormal32(state, result, (mode & InterpolationFlushResult16) != 0u, 0x38800000u) : FlushDenormal32(state, result, (mode & InterpolationFlushResult32) != 0u, 0x00800000u);
}

std::uint32_t FusedMultiplyAdd(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2, std::uint32_t scale) {
    const auto a = Classify(state, arg0);
    const auto b = Classify(state, arg1);
    const auto c = Classify(state, arg2);
    const auto exponentA = ExponentField(state, a.bits.high);
    const auto exponentB = ExponentField(state, b.bits.high);
    const auto exponentC = ExponentField(state, c.bits.high);
    const auto isField = [&](std::uint32_t field, std::uint32_t value) {
        return Binary(state, spv::OpIEqual, TypeBool(state), field, ConstantU32(state, value));
    };
    const auto any = [&](std::initializer_list<std::uint32_t> conditions) {
        auto result = *conditions.begin();
        for (auto it = conditions.begin() + 1; it != conditions.end(); ++it) result = Binary(state, spv::OpLogicalOr, TypeBool(state), result, *it);
        return result;
    };

    const auto signedInt = [&](std::uint32_t value) { return Unary(state, spv::OpBitcast, TypeI32(state), value); };
    const auto both = [&](std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpLogicalAnd, TypeBool(state), lhs, rhs); };
    const auto either = [&](std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpLogicalOr, TypeBool(state), lhs, rhs); };
    const auto negate = [&](std::uint32_t value) { return Unary(state, spv::OpLogicalNot, TypeBool(state), value); };
    struct Normalized {
        F64Bits bits;
        std::uint32_t exponent = 0;
    };
    const auto normalize = [&](const F64Class& value, std::uint32_t bits, std::uint32_t field) {
        const auto subnormal = isField(field, 0u);
        const auto widened = Split(state, FromF64(state, Exact(state, spv::OpFMul, ToF64(state, bits), ConstantF64(state, 0x43f0000000000000ull))));
        const auto normal = SelectBits(state, subnormal, widened, value.bits);
        const auto bias = Select(state, TypeI32(state), subnormal, ConstantI32(state, 64), ConstantI32(state, 0));
        return Normalized{normal, Binary(state, spv::OpISub, TypeI32(state), signedInt(ExponentField(state, normal.high)), bias)};
    };
    const auto normalA = normalize(a, arg0, exponentA);
    const auto normalB = normalize(b, arg1, exponentB);
    const auto normalC = normalize(c, arg2, exponentC);
    const auto product = Binary(state, spv::OpISub, TypeI32(state), Binary(state, spv::OpIAdd, TypeI32(state), normalA.exponent, normalB.exponent), ConstantI32(state, 2046));
    const auto distance = Binary(state, spv::OpISub, TypeI32(state), Binary(state, spv::OpISub, TypeI32(state), normalC.exponent, ConstantI32(state, 1023)), product);
    const auto far = both(Binary(state, spv::OpSGreaterThanEqual, TypeBool(state), distance, ConstantI32(state, 60)), negate(c.zero));
    const auto tiny = Binary(state, spv::OpSLessThan, TypeBool(state), distance, ConstantI32(state, -150));
    const auto clamped = Glsl(state, TypeI32(state), GLSLstd450SClamp, distance, ConstantI32(state, -150), ConstantI32(state, 60));
    const auto sign = Binary(state, spv::OpBitwiseAnd, TypeU32(state), c.bits.high, ConstantU32(state, 0x80000000u));
    const F64Bits tinyBits{ConstantU32(state, 0u), Binary(state, spv::OpBitwiseOr, TypeU32(state), sign, ConstantU32(state, (1023u - 150u) << 20u))};
    const auto rebiased = Unary(state, spv::OpBitcast, TypeU32(state), Binary(state, spv::OpIAdd, TypeI32(state), clamped, ConstantI32(state, 1023)));
    const auto scaledC = SelectBits(state, c.zero, c.bits, SelectBits(state, tiny, tinyBits, WithExponent(state, normalC.bits, rebiased)));

    const auto exact = TwoProduct(state, ToF64(state, Join(state, WithExponent(state, normalA.bits, ConstantU32(state, 1023u)))), ToF64(state, Join(state, WithExponent(state, normalB.bits, ConstantU32(state, 1023u)))));
    const auto sum = TwoSum(state, ToF64(state, Join(state, scaledC)), exact.high);
    const auto remainder = TwoSum(state, sum.low, exact.low);
    const auto odd = AddRoundToOdd(state, sum.low, exact.low);
    const auto rounded = TwoSum(state, sum.high, odd);
    const auto residual = Exact(state, spv::OpFAdd, rounded.low, Exact(state, spv::OpFAdd, Exact(state, spv::OpFSub, remainder.high, odd), remainder.low));
    const auto productSign = Binary(state, spv::OpBitwiseAnd, TypeU32(state), Binary(state, spv::OpBitwiseXor, TypeU32(state), a.bits.high, b.bits.high), ConstantU32(state, 0x80000000u));
    const auto productNegative = Binary(state, spv::OpINotEqual, TypeBool(state), productSign, ConstantU32(state, 0u));
    const auto above = either(both(far, negate(productNegative)), both(negate(far), Binary(state, spv::OpFOrdGreaterThan, TypeBool(state), residual, ConstantF64(state, 0u))));
    const auto below = either(both(far, productNegative), both(negate(far), Binary(state, spv::OpFOrdLessThan, TypeBool(state), residual, ConstantF64(state, 0u))));

    auto value = SelectBits(state, far, normalC.bits, Split(state, FromF64(state, rounded.high)));
    const auto farTotal = Binary(state, spv::OpISub, TypeI32(state), Binary(state, spv::OpIAdd, TypeI32(state), normalC.exponent, scale), signedInt(ExponentField(state, normalC.bits.high)));
    const auto total = Select(state, TypeI32(state), far, farTotal, Binary(state, spv::OpIAdd, TypeI32(state), product, scale));
    const auto resultExponent = [&](F64Bits bits) { return Binary(state, spv::OpIAdd, TypeI32(state), signedInt(ExponentField(state, bits.high)), total); };
    const auto magnitude = Binary(state, spv::OpBitwiseOr, TypeU32(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), value.high, ConstantU32(state, 0x7fffffffu)), value.low);
    const auto zero = Binary(state, spv::OpIEqual, TypeBool(state), magnitude, ConstantU32(state, 0u));
    const auto unrounded = resultExponent(value);
    const auto shift = Binary(state, spv::OpISub, TypeI32(state), ConstantI32(state, 1), unrounded);
    const auto dropped = Unary(state, spv::OpBitcast, TypeU32(state), Glsl(state, TypeI32(state), GLSLstd450SClamp, shift, ConstantI32(state, 1), ConstantI32(state, 54)));
    const auto isHalf = [&](std::uint32_t word, std::uint32_t bits) {
        const auto mask = Binary(state, spv::OpShiftRightLogical, TypeU32(state), ConstantU32(state, 0xffffffffu), Binary(state, spv::OpISub, TypeU32(state), ConstantU32(state, 32u), bits));
        const auto half = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), ConstantU32(state, 1u), Binary(state, spv::OpISub, TypeU32(state), bits, ConstantU32(state, 1u)));
        return Binary(state, spv::OpIEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), word, mask), half);
    };
    const auto lowHalf = isHalf(value.low, Glsl(state, TypeU32(state), GLSLstd450UMin, dropped, ConstantU32(state, 32u)));
    const auto significandHigh = Binary(state, spv::OpBitwiseOr, TypeU32(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), value.high, ConstantU32(state, 0x000fffffu)), ConstantU32(state, 0x00100000u));
    const auto highBits = Binary(state, spv::OpISub, TypeU32(state), Glsl(state, TypeU32(state), GLSLstd450UMax, dropped, ConstantU32(state, 33u)), ConstantU32(state, 32u));
    const auto highHalf = both(Binary(state, spv::OpIEqual, TypeBool(state), value.low, ConstantU32(state, 0u)), isHalf(significandHigh, highBits));
    const auto wide = Binary(state, spv::OpUGreaterThan, TypeBool(state), dropped, ConstantU32(state, 32u));
    const auto onHalf = either(both(wide, highHalf), both(negate(wide), lowHalf));
    const auto inRange = both(Binary(state, spv::OpSLessThanEqual, TypeBool(state), unrounded, ConstantI32(state, 0)), Binary(state, spv::OpSLessThanEqual, TypeBool(state), shift, ConstantI32(state, 54)));
    const auto midpoint = both(both(negate(zero), inRange), both(onHalf, either(above, below)));
    const auto negative = Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), value.high, ConstantU32(state, 0x80000000u)), ConstantU32(state, 0u));
    const auto away = either(both(above, negate(negative)), both(below, negative));
    const auto carry = Select(state, TypeU32(state), Binary(state, spv::OpIEqual, TypeBool(state), value.low, ConstantU32(state, 0xffffffffu)), ConstantU32(state, 1u), ConstantU32(state, 0u));
    const auto borrow = Select(state, TypeU32(state), Binary(state, spv::OpIEqual, TypeBool(state), value.low, ConstantU32(state, 0u)), ConstantU32(state, 1u), ConstantU32(state, 0u));
    const F64Bits increased{Binary(state, spv::OpIAdd, TypeU32(state), value.low, ConstantU32(state, 1u)), Binary(state, spv::OpIAdd, TypeU32(state), value.high, carry)};
    const F64Bits decreased{Binary(state, spv::OpISub, TypeU32(state), value.low, ConstantU32(state, 1u)), Binary(state, spv::OpISub, TypeU32(state), value.high, borrow)};
    value = SelectBits(state, midpoint, SelectBits(state, away, increased, decreased), value);

    const auto exponent = resultExponent(value);
    const auto normalResult = WithExponent(state, value, Unary(state, spv::OpBitcast, TypeU32(state), Glsl(state, TypeI32(state), GLSLstd450SClamp, exponent, ConstantI32(state, 1), ConstantI32(state, 2046))));
    const auto lowest = PowerOfTwo(state, Glsl(state, TypeI32(state), GLSLstd450SMax, Binary(state, spv::OpISub, TypeI32(state), exponent, ConstantI32(state, 1)), ConstantI32(state, -60)));
    const auto subnormalResult = Split(state, FromF64(state, Exact(state, spv::OpFMul, ToF64(state, Join(state, WithExponent(state, value, ConstantU32(state, 1u)))), lowest)));
    const F64Bits infinity{ConstantU32(state, 0u), Binary(state, spv::OpBitwiseOr, TypeU32(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), value.high, ConstantU32(state, 0x80000000u)), ConstantU32(state, 0x7ff00000u))};
    auto finite = SelectBits(state, Binary(state, spv::OpSGreaterThanEqual, TypeBool(state), exponent, ConstantI32(state, 1)), normalResult, subnormalResult);
    finite = SelectBits(state, Binary(state, spv::OpSGreaterThanEqual, TypeBool(state), exponent, ConstantI32(state, 2047)), infinity, finite);
    finite = SelectBits(state, zero, value, finite);

    const auto power = PowerOfTwo(state, scale);
    auto fallback = Split(state, FromF64(state, Exact(state, spv::OpFMul, Exact(state, spv::OpFAdd, Exact(state, spv::OpFMul, ToF64(state, arg0), ToF64(state, arg1)), ToF64(state, arg2)), power)));
    const auto finiteProduct = Binary(state, spv::OpLogicalAnd, TypeBool(state), Unary(state, spv::OpLogicalNot, TypeBool(state), isField(exponentA, 0x7ffu)), Unary(state, spv::OpLogicalNot, TypeBool(state), isField(exponentB, 0x7ffu)));
    fallback = SelectBits(state, Binary(state, spv::OpLogicalAnd, TypeBool(state), c.infinite, finiteProduct), c.bits, fallback);
    fallback = SelectBits(state, Classify(state, Join(state, fallback)).nan, {ConstantU32(state, 0u), ConstantU32(state, 0xfff80000u)}, fallback);
    const auto special = any({a.zero, b.zero, isField(exponentA, 0x7ffu), isField(exponentB, 0x7ffu), isField(exponentC, 0x7ffu)});

    auto result = SelectBits(state, special, fallback, finite);
    const auto invalidProduct = either(both(a.infinite, b.zero), both(a.zero, b.infinite));
    result = SelectBits(state, both(c.nan, negate(invalidProduct)), Quiet(state, c.bits), result);
    result = SelectBits(state, b.nan, Quiet(state, b.bits), result);
    result = SelectBits(state, a.nan, Quiet(state, a.bits), result);
    return Join(state, result);
}

class IntegerFloat64 {
public:
    explicit IntegerFloat64(SpirvEmitterState& state) : state(state), u64(TypeScalarU64(state)), u32(TypeU32(state)), boolean(TypeBool(state)) {}

    std::uint32_t Add(std::uint32_t lhsBits, std::uint32_t rhsBits, std::uint32_t rounding = 0u) const {
        const auto lhs = scalar(lhsBits);
        const auto rhs = scalar(rhsBits);
        const auto lhsMagnitude = withConstant(spv::OpBitwiseAnd, lhs, MagnitudeMask);
        const auto rhsMagnitude = withConstant(spv::OpBitwiseAnd, rhs, MagnitudeMask);
        const auto swap = test(spv::OpULessThan, lhsMagnitude, rhsMagnitude);
        const auto large = pick(swap, rhs, lhs);
        const auto largeMagnitude = pick(swap, rhsMagnitude, lhsMagnitude);
        const auto smallMagnitude = pick(swap, lhsMagnitude, rhsMagnitude);
        const auto subtract = testConstant(spv::OpINotEqual, withConstant(spv::OpBitwiseAnd, op(spv::OpBitwiseXor, lhs, rhs), SignBit), 0u);
        const auto largeField = withConstant(spv::OpShiftRightLogical, largeMagnitude, 52u);
        const auto smallField = withConstant(spv::OpShiftRightLogical, smallMagnitude, 52u);
        const auto largeExponent = effectiveExponent(largeField);
        const auto wideLarge = withConstant(spv::OpShiftLeftLogical, significand(largeMagnitude, largeField), 10u);
        const auto wideSmall = shiftRightJam(withConstant(spv::OpShiftLeftLogical, significand(smallMagnitude, smallField), 10u), op(spv::OpISub, largeExponent, effectiveExponent(smallField)));
        const auto sum = op(spv::OpIAdd, wideLarge, wideSmall);
        const auto carry = testConstant(spv::OpUGreaterThanEqual, sum, SignBit);
        const auto sumSignificand = pick(carry, op(spv::OpBitwiseOr, withConstant(spv::OpShiftRightLogical, sum, 1u), withConstant(spv::OpBitwiseAnd, sum, 1u)), sum);
        const auto sumExponent = op(spv::OpIAdd, largeExponent, pick(carry, constant(1u), constant(0u)));
        const auto difference = op(spv::OpISub, wideLarge, wideSmall);
        const auto normalizing = withConstant(spv::OpISub, leadingZeros(difference), 1u);
        const auto room = withConstant(spv::OpISub, largeExponent, 1u);
        const auto shift = pick(test(spv::OpULessThan, normalizing, room), normalizing, room);
        const auto significandBits = pick(subtract, op(spv::OpShiftLeftLogical, difference, shift), sumSignificand);
        const auto exponent = pick(subtract, op(spv::OpISub, largeExponent, shift), sumExponent);
        const auto cancelled = logical(spv::OpLogicalAnd, subtract, testConstant(spv::OpIEqual, difference, 0u));
        const auto finite = pick(cancelled, constant(rounding == 2u ? SignBit : 0u), roundPack(withConstant(spv::OpBitwiseAnd, large, SignBit), exponent, significandBits, rounding));
        const auto largeSpecial = testConstant(spv::OpIEqual, largeField, 0x7ffu);
        const auto invalid = logical(spv::OpLogicalAnd, logical(spv::OpLogicalAnd, largeSpecial, testConstant(spv::OpIEqual, smallField, 0x7ffu)), subtract);
        return pair(pick(largeSpecial, pick(invalid, constant(DefaultNan), large), finite));
    }

    std::uint32_t Mul(std::uint32_t lhsBits, std::uint32_t rhsBits, std::uint32_t rounding = 0u) const {
        const auto lhs = scalar(lhsBits);
        const auto rhs = scalar(rhsBits);
        const auto sign = withConstant(spv::OpBitwiseAnd, op(spv::OpBitwiseXor, lhs, rhs), SignBit);
        const auto lhsMagnitude = withConstant(spv::OpBitwiseAnd, lhs, MagnitudeMask);
        const auto rhsMagnitude = withConstant(spv::OpBitwiseAnd, rhs, MagnitudeMask);
        const auto lhsField = withConstant(spv::OpShiftRightLogical, lhsMagnitude, 52u);
        const auto rhsField = withConstant(spv::OpShiftRightLogical, rhsMagnitude, 52u);
        const auto lhsNormal = normalized(lhsMagnitude, lhsField);
        const auto rhsNormal = normalized(rhsMagnitude, rhsField);
        const auto product = multiply(lhsNormal.significand, rhsNormal.significand);
        const auto sticky = testConstant(spv::OpINotEqual, withConstant(spv::OpBitwiseAnd, product.low, (1ull << 42u) - 1u), 0u);
        auto wide = op(spv::OpBitwiseOr, withConstant(spv::OpShiftLeftLogical, product.high, 22u), withConstant(spv::OpShiftRightLogical, product.low, 42u));
        wide = op(spv::OpBitwiseOr, wide, pick(sticky, constant(1u), constant(0u)));
        const auto carry = testConstant(spv::OpUGreaterThanEqual, wide, SignBit);
        wide = pick(carry, op(spv::OpBitwiseOr, withConstant(spv::OpShiftRightLogical, wide, 1u), withConstant(spv::OpBitwiseAnd, wide, 1u)), wide);
        auto exponent = op(spv::OpIAdd, op(spv::OpIAdd, lhsNormal.exponent, rhsNormal.exponent), pick(carry, constant(~std::uint64_t{1021u}), constant(~std::uint64_t{1022u})));
        const auto tiny = test(spv::OpSLessThan, exponent, constant(1u));
        wide = pick(tiny, shiftRightJam(wide, op(spv::OpISub, constant(1u), exponent)), wide);
        exponent = pick(tiny, constant(1u), exponent);
        const auto zero = logical(spv::OpLogicalOr, testConstant(spv::OpIEqual, lhsMagnitude, 0u), testConstant(spv::OpIEqual, rhsMagnitude, 0u));
        const auto special = logical(spv::OpLogicalOr, testConstant(spv::OpIEqual, lhsField, 0x7ffu), testConstant(spv::OpIEqual, rhsField, 0x7ffu));
        const auto infinity = withConstant(spv::OpBitwiseOr, sign, Infinity);
        return pair(pick(special, pick(zero, constant(DefaultNan), infinity), pick(zero, sign, roundPack(sign, exponent, wide, rounding))));
    }

    std::uint32_t Fma(std::uint32_t lhsBits, std::uint32_t rhsBits, std::uint32_t addendBits, std::uint32_t rounding, bool flushResult, std::uint32_t scale = 0u) const {
        auto lhs = scalar(lhsBits);
        auto rhs = scalar(rhsBits);
        auto addend = scalar(addendBits);
        if (scale != 0u) {
            const auto zero = [&](std::uint32_t value) { return testConstant(spv::OpIEqual, withConstant(spv::OpBitwiseAnd, value, MagnitudeMask), 0u); };
            const auto finite = [&](std::uint32_t value) { return testConstant(spv::OpULessThan, withConstant(spv::OpBitwiseAnd, value, MagnitudeMask), Infinity); };
            const auto zeroProduct = logical(spv::OpLogicalAnd, logical(spv::OpLogicalAnd, finite(lhs), finite(rhs)), logical(spv::OpLogicalOr, zero(lhs), zero(rhs)));
            const auto moved = logical(spv::OpLogicalAnd, zeroProduct, logical(spv::OpLogicalAnd, finite(addend), Unary(state, spv::OpLogicalNot, boolean, zero(addend))));
            lhs = pick(moved, addend, lhs);
            rhs = pick(moved, constant(0x3ff0000000000000ull), rhs);
            addend = pick(moved, constant(0u), addend);
        }
        const auto productSign = withConstant(spv::OpBitwiseAnd, op(spv::OpBitwiseXor, lhs, rhs), SignBit);
        const auto addendSign = withConstant(spv::OpBitwiseAnd, addend, SignBit);
        const auto lhsMagnitude = withConstant(spv::OpBitwiseAnd, lhs, MagnitudeMask);
        const auto rhsMagnitude = withConstant(spv::OpBitwiseAnd, rhs, MagnitudeMask);
        const auto addendMagnitude = withConstant(spv::OpBitwiseAnd, addend, MagnitudeMask);
        const auto lhsField = withConstant(spv::OpShiftRightLogical, lhsMagnitude, 52u);
        const auto rhsField = withConstant(spv::OpShiftRightLogical, rhsMagnitude, 52u);
        const auto addendField = withConstant(spv::OpShiftRightLogical, addendMagnitude, 52u);
        const auto lhsNormal = normalized(lhsMagnitude, lhsField);
        const auto rhsNormal = normalized(rhsMagnitude, rhsField);
        const auto addendNormal = normalized(addendMagnitude, addendField);
        const auto raw = multiply(lhsNormal.significand, rhsNormal.significand);
        const Product shifted{op(spv::OpBitwiseOr, withConstant(spv::OpShiftLeftLogical, raw.high, 21u), withConstant(spv::OpShiftRightLogical, raw.low, 43u)), withConstant(spv::OpShiftLeftLogical, raw.low, 21u)};
        const auto carry = testConstant(spv::OpUGreaterThanEqual, shifted.high, 1ull << 62u);
        const Product product{pick(carry, shifted.high, op(spv::OpBitwiseOr, withConstant(spv::OpShiftLeftLogical, shifted.high, 1u), withConstant(spv::OpShiftRightLogical, shifted.low, 63u))),
                              pick(carry, shifted.low, withConstant(spv::OpShiftLeftLogical, shifted.low, 1u))};
        const auto productExponent = op(spv::OpIAdd, op(spv::OpIAdd, lhsNormal.exponent, rhsNormal.exponent), pick(carry, constant(~std::uint64_t{1021u}), constant(~std::uint64_t{1022u})));
        const auto addendZero = testConstant(spv::OpIEqual, addendMagnitude, 0u);
        const auto addendExponent = pick(addendZero, productExponent, addendNormal.exponent);
        const Product wideAddend{pick(addendZero, constant(0u), withConstant(spv::OpShiftLeftLogical, addendNormal.significand, 10u)), constant(0u)};
        const auto productAbove = test(spv::OpSLessThan, addendExponent, productExponent);
        const auto alignedProduct = shiftRightJam128(product, pick(productAbove, constant(0u), op(spv::OpISub, addendExponent, productExponent)));
        const auto alignedAddend = shiftRightJam128(wideAddend, pick(productAbove, op(spv::OpISub, productExponent, addendExponent), constant(0u)));
        const auto alignedExponent = pick(productAbove, productExponent, addendExponent);
        const auto subtract = test(spv::OpINotEqual, productSign, addendSign);
        const auto productLarger = logical(spv::OpLogicalOr, test(spv::OpUGreaterThan, alignedProduct.high, alignedAddend.high),
            logical(spv::OpLogicalAnd, test(spv::OpIEqual, alignedProduct.high, alignedAddend.high), test(spv::OpUGreaterThanEqual, alignedProduct.low, alignedAddend.low)));
        const Product large{pick(productLarger, alignedProduct.high, alignedAddend.high), pick(productLarger, alignedProduct.low, alignedAddend.low)};
        const Product small{pick(productLarger, alignedAddend.high, alignedProduct.high), pick(productLarger, alignedAddend.low, alignedProduct.low)};
        const auto sumLow = op(spv::OpIAdd, large.low, small.low);
        const auto sumHigh = op(spv::OpIAdd, op(spv::OpIAdd, large.high, small.high), pick(test(spv::OpULessThan, sumLow, large.low), constant(1u), constant(0u)));
        const auto differenceLow = op(spv::OpISub, large.low, small.low);
        const auto differenceHigh = op(spv::OpISub, op(spv::OpISub, large.high, small.high), pick(test(spv::OpULessThan, large.low, small.low), constant(1u), constant(0u)));
        const Product total{pick(subtract, differenceHigh, sumHigh), pick(subtract, differenceLow, sumLow)};
        const auto sign = pick(logical(spv::OpLogicalOr, productLarger, Unary(state, spv::OpLogicalNot, boolean, subtract)), productSign, addendSign);
        const auto cancelled = testConstant(spv::OpIEqual, op(spv::OpBitwiseOr, total.high, total.low), 0u);
        const auto narrowConstant = [&](std::uint32_t value) { return ConstantU32(state, value); };
        const auto zeros = Select(state, u32, testConstant(spv::OpIEqual, total.high, 0u), Binary(state, spv::OpIAdd, u32, leadingZeros32(total.low), narrowConstant(64u)), leadingZeros32(total.high));
        const auto top = Binary(state, spv::OpIEqual, boolean, zeros, narrowConstant(0u));
        const auto leftShift = Select(state, u32, top, narrowConstant(0u), Binary(state, spv::OpISub, u32, zeros, narrowConstant(1u)));
        const auto raised = shiftLeft128(total, leftShift);
        const auto lowered = shiftRightJam128(total, constant(1u));
        const auto wideHigh = pick(top, lowered.high, raised.high);
        const auto wideLow = pick(top, lowered.low, raised.low);
        const auto unscaled = Binary(state, spv::OpISub, u32, Binary(state, spv::OpIAdd, u32, narrow(alignedExponent), narrowConstant(1u)), zeros);
        const auto unbounded = scale == 0u ? unscaled : Binary(state, spv::OpIAdd, u32, unscaled, scale);
        const auto wide = op(spv::OpBitwiseOr, wideHigh, pick(testConstant(spv::OpINotEqual, wideLow, 0u), constant(1u), constant(0u)));
        const auto tiny = Binary(state, spv::OpSLessThan, boolean, unbounded, narrowConstant(1u));
        const auto significandBits = pick(tiny, shiftRightJam32(wide, Binary(state, spv::OpISub, u32, narrowConstant(1u), unbounded)), wide);
        auto finite = roundPack(sign, widen(Select(state, u32, tiny, narrowConstant(1u), unbounded)), significandBits, rounding);
        if (flushResult) {
            const auto reachesNormal = logical(spv::OpLogicalAnd, Binary(state, spv::OpIEqual, boolean, unbounded, narrowConstant(0u)),
                logical(spv::OpLogicalAnd, testConstant(spv::OpIEqual, withConstant(spv::OpShiftRightLogical, wide, 10u), (1ull << 53u) - 1u), roundsUp(sign, wide, rounding)));
            finite = pick(logical(spv::OpLogicalAnd, tiny, Unary(state, spv::OpLogicalNot, boolean, reachesNormal)), sign, finite);
        }
        finite = pick(cancelled, constant(rounding == 2u ? SignBit : 0u), finite);
        const auto keptAddend = flushResult ? pick(testConstant(spv::OpIEqual, addendField, 0u), addendSign, addend) : addend;
        const auto zeroSum = pick(subtract, constant(rounding == 2u ? SignBit : 0u), productSign);
        const auto productZero = logical(spv::OpLogicalOr, testConstant(spv::OpIEqual, lhsMagnitude, 0u), testConstant(spv::OpIEqual, rhsMagnitude, 0u));
        const auto productSpecial = logical(spv::OpLogicalOr, testConstant(spv::OpIEqual, lhsField, 0x7ffu), testConstant(spv::OpIEqual, rhsField, 0x7ffu));
        const auto addendSpecial = testConstant(spv::OpIEqual, addendField, 0x7ffu);
        auto result = pick(productZero, pick(addendZero, zeroSum, keptAddend), finite);
        result = pick(addendSpecial, addend, result);
        const auto invalid = logical(spv::OpLogicalOr, productZero, logical(spv::OpLogicalAnd, addendSpecial, subtract));
        return pair(pick(productSpecial, pick(invalid, constant(DefaultNan), withConstant(spv::OpBitwiseOr, productSign, Infinity)), result));
    }

    std::uint32_t FromF32(std::uint32_t value) const {
        const auto bits = widen(Unary(state, spv::OpBitcast, u32, value));
        const auto sign = withConstant(spv::OpShiftLeftLogical, withConstant(spv::OpBitwiseAnd, bits, 0x80000000u), 32u);
        const auto field = withConstant(spv::OpBitwiseAnd, withConstant(spv::OpShiftRightLogical, bits, 23u), 0xffu);
        const auto fraction = withConstant(spv::OpBitwiseAnd, bits, 0x7fffffu);
        const auto normal = op(spv::OpBitwiseOr, withConstant(spv::OpShiftLeftLogical, withConstant(spv::OpIAdd, field, 896u), 52u), withConstant(spv::OpShiftLeftLogical, fraction, 29u));
        const auto zeros = leadingZeros(fraction);
        const auto subnormal = op(spv::OpBitwiseOr, withConstant(spv::OpShiftLeftLogical, op(spv::OpISub, constant(937u), zeros), 52u), withConstant(spv::OpBitwiseAnd, op(spv::OpShiftLeftLogical, fraction, withConstant(spv::OpISub, zeros, 11u)), FractionMask));
        auto magnitude = pick(testConstant(spv::OpIEqual, field, 0u), pick(testConstant(spv::OpIEqual, fraction, 0u), constant(0u), subnormal), normal);
        magnitude = pick(testConstant(spv::OpIEqual, field, 0xffu), op(spv::OpBitwiseOr, constant(Infinity), withConstant(spv::OpShiftLeftLogical, fraction, 29u)), magnitude);
        return pair(op(spv::OpBitwiseOr, sign, magnitude));
    }

    std::uint32_t ToF32(std::uint32_t pairBits) const {
        const auto value = scalar(pairBits);
        const auto sign = narrow(withConstant(spv::OpBitwiseAnd, withConstant(spv::OpShiftRightLogical, value, 32u), 0x80000000u));
        const auto magnitude = withConstant(spv::OpBitwiseAnd, value, MagnitudeMask);
        const auto wideField = withConstant(spv::OpShiftRightLogical, magnitude, 52u);
        const auto significandBits = significand(magnitude, wideField);
        const auto exponent = Binary(state, spv::OpISub, u32, narrow(wideField), ConstantU32(state, 896u));
        const auto tiny = Binary(state, spv::OpSLessThan, boolean, exponent, ConstantU32(state, 1u));
        const auto shift = Select(state, u32, tiny, Binary(state, spv::OpISub, u32, ConstantU32(state, 30u), exponent), ConstantU32(state, 29u));
        const auto inRange = Binary(state, spv::OpULessThan, boolean, shift, ConstantU32(state, 64u));
        const auto amount = Select(state, u32, inRange, shift, ConstantU32(state, 63u));
        const auto kept = op(spv::OpShiftRightLogical, significandBits, widen(amount));
        const auto remainder = op(spv::OpBitwiseAnd, significandBits, withConstant(spv::OpISub, op(spv::OpShiftLeftLogical, constant(1u), widen(amount)), 1u));
        const auto half = op(spv::OpShiftLeftLogical, constant(1u), widen(Binary(state, spv::OpISub, u32, amount, ConstantU32(state, 1u))));
        const auto odd = testConstant(spv::OpINotEqual, withConstant(spv::OpBitwiseAnd, kept, 1u), 0u);
        const auto up = logical(spv::OpLogicalOr, test(spv::OpUGreaterThan, remainder, half), logical(spv::OpLogicalAnd, test(spv::OpIEqual, remainder, half), odd));
        const auto rounded = Binary(state, spv::OpIAdd, u32, narrow(kept), Select(state, u32, up, ConstantU32(state, 1u), ConstantU32(state, 0u)));
        const auto packedExponent = Select(state, u32, tiny, ConstantU32(state, 0u), Binary(state, spv::OpISub, u32, exponent, ConstantU32(state, 1u)));
        const auto packed = Binary(state, spv::OpIAdd, u32, Binary(state, spv::OpShiftLeftLogical, u32, packedExponent, ConstantU32(state, 23u)), rounded);
        const auto overflow = Binary(state, spv::OpLogicalOr, boolean, Binary(state, spv::OpSGreaterThan, boolean, exponent, ConstantU32(state, 254u)), Binary(state, spv::OpUGreaterThanEqual, boolean, packed, ConstantU32(state, 0x7f800000u)));
        const auto result = Select(state, u32, inRange, Select(state, u32, overflow, ConstantU32(state, 0x7f800000u), packed), ConstantU32(state, 0u));
        return Binary(state, spv::OpBitwiseOr, u32, sign, result);
    }

private:
    static constexpr std::uint64_t SignBit = 0x8000000000000000ull;
    static constexpr std::uint64_t MagnitudeMask = 0x7fffffffffffffffull;
    static constexpr std::uint64_t FractionMask = 0x000fffffffffffffull;
    static constexpr std::uint64_t ImplicitBit = 0x0010000000000000ull;
    static constexpr std::uint64_t Infinity = 0x7ff0000000000000ull;
    static constexpr std::uint64_t DefaultNan = 0xfff8000000000000ull;

    struct Normalized {
        std::uint32_t significand = 0;
        std::uint32_t exponent = 0;
    };

    struct Product {
        std::uint32_t high = 0;
        std::uint32_t low = 0;
    };

    std::uint32_t constant(std::uint64_t value) const {
        return state.module.Constant(spv::OpConstant, u64, static_cast<std::uint32_t>(value), static_cast<std::uint32_t>(value >> 32u));
    }

    std::uint32_t op(spv::Op opcode, std::uint32_t lhs, std::uint32_t rhs) const {
        return Binary(state, opcode, u64, lhs, rhs);
    }

    std::uint32_t withConstant(spv::Op opcode, std::uint32_t lhs, std::uint64_t rhs) const {
        return op(opcode, lhs, constant(rhs));
    }

    std::uint32_t test(spv::Op opcode, std::uint32_t lhs, std::uint32_t rhs) const {
        return Binary(state, opcode, boolean, lhs, rhs);
    }

    std::uint32_t testConstant(spv::Op opcode, std::uint32_t lhs, std::uint64_t rhs) const {
        return test(opcode, lhs, constant(rhs));
    }

    std::uint32_t logical(spv::Op opcode, std::uint32_t lhs, std::uint32_t rhs) const {
        return Binary(state, opcode, boolean, lhs, rhs);
    }

    std::uint32_t pick(std::uint32_t condition, std::uint32_t whenTrue, std::uint32_t whenFalse) const {
        return Select(state, u64, condition, whenTrue, whenFalse);
    }

    std::uint32_t scalar(std::uint32_t bits) const {
        return Unary(state, spv::OpBitcast, u64, bits);
    }

    std::uint32_t pair(std::uint32_t value) const {
        return Unary(state, spv::OpBitcast, TypeU64(state), value);
    }

    std::uint32_t widen(std::uint32_t value) const {
        return Unary(state, spv::OpUConvert, u64, value);
    }

    std::uint32_t narrow(std::uint32_t value) const {
        return Unary(state, spv::OpUConvert, u32, value);
    }

    std::uint32_t effectiveExponent(std::uint32_t field) const {
        return pick(testConstant(spv::OpIEqual, field, 0u), constant(1u), field);
    }

    std::uint32_t significand(std::uint32_t magnitude, std::uint32_t field) const {
        return op(spv::OpBitwiseOr, withConstant(spv::OpBitwiseAnd, magnitude, FractionMask), pick(testConstant(spv::OpIEqual, field, 0u), constant(0u), constant(ImplicitBit)));
    }

    std::uint32_t leadingZeros32(std::uint32_t value) const {
        const auto high = narrow(withConstant(spv::OpShiftRightLogical, value, 32u));
        const auto highZero = Binary(state, spv::OpIEqual, boolean, high, ConstantU32(state, 0u));
        const auto highMsb = Binary(state, spv::OpIAdd, u32, Glsl(state, u32, GLSLstd450FindUMsb, high), ConstantU32(state, 32u));
        const auto msb = Select(state, u32, highZero, Glsl(state, u32, GLSLstd450FindUMsb, narrow(value)), highMsb);
        return Binary(state, spv::OpISub, u32, ConstantU32(state, 63u), msb);
    }

    std::uint32_t leadingZeros(std::uint32_t value) const {
        return widen(leadingZeros32(value));
    }

    std::uint32_t shiftRightJam32(std::uint32_t value, std::uint32_t count) const {
        const auto inRange = Binary(state, spv::OpULessThan, boolean, count, ConstantU32(state, 64u));
        const auto amount = Select(state, u32, inRange, count, ConstantU32(state, 0u));
        const auto lost = op(spv::OpBitwiseAnd, value, withConstant(spv::OpISub, op(spv::OpShiftLeftLogical, constant(1u), amount), 1u));
        const auto shifted = op(spv::OpBitwiseOr, op(spv::OpShiftRightLogical, value, amount), pick(testConstant(spv::OpINotEqual, lost, 0u), constant(1u), constant(0u)));
        return pick(inRange, shifted, pick(testConstant(spv::OpINotEqual, value, 0u), constant(1u), constant(0u)));
    }

    std::uint32_t shiftRightJam(std::uint32_t value, std::uint32_t count) const {
        const auto inRange = testConstant(spv::OpULessThan, count, 64u);
        const auto amount = pick(inRange, count, constant(0u));
        const auto lost = op(spv::OpBitwiseAnd, value, withConstant(spv::OpISub, op(spv::OpShiftLeftLogical, constant(1u), amount), 1u));
        const auto shifted = op(spv::OpBitwiseOr, op(spv::OpShiftRightLogical, value, amount), pick(testConstant(spv::OpINotEqual, lost, 0u), constant(1u), constant(0u)));
        return pick(inRange, shifted, pick(testConstant(spv::OpINotEqual, value, 0u), constant(1u), constant(0u)));
    }

    Normalized normalized(std::uint32_t magnitude, std::uint32_t field) const {
        const auto fraction = withConstant(spv::OpBitwiseAnd, magnitude, FractionMask);
        const auto subnormal = testConstant(spv::OpIEqual, field, 0u);
        const auto zeros = leadingZeros(fraction);
        return {pick(subnormal, op(spv::OpShiftLeftLogical, fraction, withConstant(spv::OpISub, zeros, 11u)), withConstant(spv::OpBitwiseOr, fraction, ImplicitBit)),
                pick(subnormal, op(spv::OpISub, constant(12u), zeros), field)};
    }

    Product multiply(std::uint32_t lhs, std::uint32_t rhs) const {
        const auto low = [&](std::uint32_t value) { return withConstant(spv::OpBitwiseAnd, value, 0xffffffffull); };
        const auto high = [&](std::uint32_t value) { return withConstant(spv::OpShiftRightLogical, value, 32u); };
        const auto lowLow = op(spv::OpIMul, low(lhs), low(rhs));
        const auto lowHigh = op(spv::OpIMul, low(lhs), high(rhs));
        const auto highLow = op(spv::OpIMul, high(lhs), low(rhs));
        const auto highHigh = op(spv::OpIMul, high(lhs), high(rhs));
        const auto middle = op(spv::OpIAdd, op(spv::OpIAdd, high(lowLow), low(lowHigh)), low(highLow));
        return {op(spv::OpIAdd, op(spv::OpIAdd, highHigh, high(lowHigh)), op(spv::OpIAdd, high(highLow), high(middle))), op(spv::OpBitwiseOr, withConstant(spv::OpShiftLeftLogical, middle, 32u), low(lowLow))};
    }

    Product shiftRightJam128(Product value, std::uint32_t count) const {
        const auto below = testConstant(spv::OpULessThan, count, 64u);
        const auto within = testConstant(spv::OpULessThan, count, 128u);
        const auto near = pick(below, count, constant(0u));
        const auto far = pick(logical(spv::OpLogicalAnd, within, Unary(state, spv::OpLogicalNot, boolean, below)), withConstant(spv::OpISub, count, 64u), constant(0u));
        const auto lost = [&](std::uint32_t bits, std::uint32_t amount) { return op(spv::OpBitwiseAnd, bits, withConstant(spv::OpISub, op(spv::OpShiftLeftLogical, constant(1u), amount), 1u)); };
        const auto jam = [&](std::uint32_t bits) { return pick(testConstant(spv::OpINotEqual, bits, 0u), constant(1u), constant(0u)); };
        const auto carried = op(spv::OpShiftLeftLogical, withConstant(spv::OpShiftLeftLogical, value.high, 1u), op(spv::OpISub, constant(63u), near));
        const auto nearLow = op(spv::OpBitwiseOr, op(spv::OpBitwiseOr, op(spv::OpShiftRightLogical, value.low, near), carried), jam(lost(value.low, near)));
        const auto farLow = op(spv::OpBitwiseOr, op(spv::OpShiftRightLogical, value.high, far), jam(op(spv::OpBitwiseOr, lost(value.high, far), value.low)));
        return {pick(below, op(spv::OpShiftRightLogical, value.high, near), constant(0u)), pick(below, nearLow, pick(within, farLow, jam(op(spv::OpBitwiseOr, value.high, value.low))))};
    }

    Product shiftLeft128(Product value, std::uint32_t count) const {
        const auto below = Binary(state, spv::OpULessThan, boolean, count, ConstantU32(state, 64u));
        const auto near = Select(state, u32, below, count, ConstantU32(state, 0u));
        const auto far = Select(state, u32, below, ConstantU32(state, 0u), Binary(state, spv::OpISub, u32, count, ConstantU32(state, 64u)));
        const auto carried = op(spv::OpShiftRightLogical, withConstant(spv::OpShiftRightLogical, value.low, 1u), Binary(state, spv::OpISub, u32, ConstantU32(state, 63u), near));
        return {pick(below, op(spv::OpBitwiseOr, op(spv::OpShiftLeftLogical, value.high, near), carried), op(spv::OpShiftLeftLogical, value.low, far)), pick(below, op(spv::OpShiftLeftLogical, value.low, near), constant(0u))};
    }

    std::uint32_t roundsUp(std::uint32_t sign, std::uint32_t significandBits, std::uint32_t rounding) const {
        const auto roundBits = withConstant(spv::OpBitwiseAnd, significandBits, 0x3ffu);
        const auto odd = testConstant(spv::OpINotEqual, withConstant(spv::OpBitwiseAnd, significandBits, 0x400u), 0u);
        if (rounding == 0u) return logical(spv::OpLogicalOr, testConstant(spv::OpUGreaterThan, roundBits, 0x200u), logical(spv::OpLogicalAnd, testConstant(spv::OpIEqual, roundBits, 0x200u), odd));
        const auto away = rounding == 3u ? test(spv::OpINotEqual, sign, sign) : testConstant(rounding == 2u ? spv::OpINotEqual : spv::OpIEqual, sign, 0u);
        return logical(spv::OpLogicalAnd, away, testConstant(spv::OpINotEqual, roundBits, 0u));
    }

    std::uint32_t roundPack(std::uint32_t sign, std::uint32_t exponent, std::uint32_t significandBits, std::uint32_t rounding) const {
        const auto kept = withConstant(spv::OpShiftRightLogical, significandBits, 10u);
        const auto away = rounding == 3u ? test(spv::OpINotEqual, sign, sign) : testConstant(rounding == 2u ? spv::OpINotEqual : spv::OpIEqual, sign, 0u);
        const auto up = roundsUp(sign, significandBits, rounding);
        const auto magnitude = op(spv::OpIAdd, withConstant(spv::OpShiftLeftLogical, withConstant(spv::OpISub, exponent, 1u), 52u), op(spv::OpIAdd, kept, pick(up, constant(1u), constant(0u))));
        const auto overflow = rounding == 0u ? constant(Infinity) : pick(away, constant(Infinity), constant(Infinity - 1u));
        return op(spv::OpBitwiseOr, sign, pick(testConstant(spv::OpUGreaterThanEqual, magnitude, Infinity), overflow, magnitude));
    }

    SpirvEmitterState& state;
    std::uint32_t u64 = 0;
    std::uint32_t u32 = 0;
    std::uint32_t boolean = 0;
};

template<typename TBody, typename... TParameters>
std::uint32_t DefineIntegerFunction(SpirvEmitterState& state, const char* name, std::uint32_t result, TBody&& body, TParameters... parameterTypes) {
    const auto function = state.module.AllocateId();
    state.module.AddName(function, name);
    state.module.AddFunction(spv::OpFunction, result, function, spv::FunctionControlDontInlineMask, state.module.Type(spv::OpTypeFunction, result, parameterTypes...));
    std::array<std::uint32_t, sizeof...(TParameters)> parameters{};
    std::size_t index = 0;
    ((parameters[index] = state.module.AllocateId(), state.module.AddFunction(spv::OpFunctionParameter, parameterTypes, parameters[index]), ++index), ...);
    EmitLabel(state, state.module.AllocateId());
    state.module.AddFunction(spv::OpReturnValue, std::apply(body, parameters));
    state.module.AddFunction(spv::OpFunctionEnd);
    return function;
}

template<typename... TArguments>
std::uint32_t CallIntegerFunction(SpirvEmitterState& state, std::uint32_t function, std::uint32_t type, TArguments... arguments) {
    if (function == 0u) FailEmit("an integer f64 function was not defined before function emission");
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionCall, type, result, function, arguments...);
    return result;
}

}

std::uint32_t EmitFPAdd64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    if (state.integerFloat64) return NanResultBits(state, CallIntegerFunction(state, state.integerAddF64Function, TypeU64(state), arg0, arg1), {arg0, arg1});
    return NanResult(state, Exact(state, spv::OpFAdd, ToF64(state, arg0), ToF64(state, arg1)), {arg0, arg1});
}

std::uint32_t EmitFPMul64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    if (state.integerFloat64) return NanResultBits(state, CallIntegerFunction(state, state.integerMulF64Function, TypeU64(state), arg0, arg1), {arg0, arg1});
    return NanResult(state, Exact(state, spv::OpFMul, ToF64(state, arg0), ToF64(state, arg1)), {arg0, arg1});
}

std::uint32_t EmitFPAddRound64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, const IrValue* rounding) {
    return NanResultBits(state, CallIntegerFunction(state, state.roundedAddF64Functions.at(rounding->ImmediateU32()), TypeU64(state), arg0, arg1), {arg0, arg1});
}

std::uint32_t EmitFPMulRound64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, const IrValue* rounding) {
    return NanResultBits(state, CallIntegerFunction(state, state.roundedMulF64Functions.at(rounding->ImmediateU32()), TypeU64(state), arg0, arg1), {arg0, arg1});
}

std::uint32_t EmitFPFma64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    return FusedMultiplyAdd(state, arg0, arg1, arg2, ConstantI32(state, 0));
}

std::uint32_t EmitFPFmaRound64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2, const IrValue* mode) {
    const auto a = Classify(state, arg0);
    const auto b = Classify(state, arg1);
    const auto c = Classify(state, arg2);
    const auto both = [&](std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpLogicalAnd, TypeBool(state), lhs, rhs); };
    const auto validProduct = Unary(state, spv::OpLogicalNot, TypeBool(state), Binary(state, spv::OpLogicalOr, TypeBool(state), both(a.infinite, b.zero), both(a.zero, b.infinite)));
    auto result = Split(state, CallIntegerFunction(state, state.roundedFmaF64Functions.at(mode->ImmediateU32()), TypeU64(state), arg0, arg1, arg2));
    result = SelectBits(state, both(c.nan, validProduct), Quiet(state, c.bits), result);
    result = SelectBits(state, b.nan, Quiet(state, b.bits), result);
    result = SelectBits(state, a.nan, Quiet(state, a.bits), result);
    return Join(state, result);
}

std::uint32_t EmitFPFmaScaleRound64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2, std::uint32_t arg3, const IrValue* mode) {
    const auto a = Classify(state, arg0);
    const auto b = Classify(state, arg1);
    const auto c = Classify(state, arg2);
    const auto both = [&](std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpLogicalAnd, TypeBool(state), lhs, rhs); };
    const auto validProduct = Unary(state, spv::OpLogicalNot, TypeBool(state), Binary(state, spv::OpLogicalOr, TypeBool(state), both(a.infinite, b.zero), both(a.zero, b.infinite)));
    auto result = Split(state, CallIntegerFunction(state, state.roundedFmaScaleF64Functions.at(mode->ImmediateU32()), TypeU64(state), arg0, arg1, arg2, arg3));
    result = SelectBits(state, both(c.nan, validProduct), Quiet(state, c.bits), result);
    result = SelectBits(state, b.nan, Quiet(state, b.bits), result);
    result = SelectBits(state, a.nan, Quiet(state, a.bits), result);
    return Join(state, result);
}

std::uint32_t EmitFPFmaScale64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2, std::uint32_t arg3) {
    return FusedMultiplyAdd(state, arg0, arg1, arg2, Unary(state, spv::OpBitcast, TypeI32(state), arg3));
}

std::uint32_t EmitFPFmaScale32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2, std::uint32_t arg3, const IrValue* rounding, const IrValue* flushTiny) {
    const auto f32 = TypeF32(state);
    const auto i32 = TypeI32(state);
    const bool flush = flushTiny->ImmediateU32() != 0u;
    const std::uint32_t mode = (rounding->ImmediateU32() & 3u) | (flush ? 4u : 0u);
    if (state.fmaScaleF32Functions[mode] == 0u) {
        const auto id = state.module.AllocateId();
        struct Restore {
            SpirvEmitterState& state;
            std::uint32_t label;
            ~Restore() {
                state.module.EndHelperFunction();
                state.currentLabel = label;
            }
        };
        state.module.BeginHelperFunction();
        const Restore restore{state, state.currentLabel};
        state.module.AddName(id, "fma_scale_f32_exact");
        state.module.AddFunction(spv::OpFunction, f32, id, spv::FunctionControlMaskNone, state.module.Type(spv::OpTypeFunction, f32, f32, f32, f32, i32));
        std::array<std::uint32_t, 4> parameters{};
        for (std::size_t index = 0; index < parameters.size(); ++index) {
            parameters[index] = state.module.AllocateId();
            state.module.AddFunction(spv::OpFunctionParameter, index == 3u ? i32 : f32, parameters[index]);
        }
        EmitLabel(state, state.module.AllocateId());
        state.module.AddFunction(spv::OpReturnValue, FmaScaleF32(state, parameters[0], parameters[1], parameters[2], parameters[3], mode & 3u, flush));
        state.module.AddFunction(spv::OpFunctionEnd);
        state.fmaScaleF32Functions[mode] = id;
    }
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionCall, f32, result, state.fmaScaleF32Functions[mode], arg0, arg1, arg2, Unary(state, spv::OpBitcast, i32, arg3));
    return result;
}

std::uint32_t EmitFPMin64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return MinMax(state, arg0, arg1, false);
}

std::uint32_t EmitFPMax64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    return MinMax(state, arg0, arg1, true);
}

std::uint32_t EmitFPSaturate64(SpirvEmitterState& state, std::uint32_t arg0) {
    const auto cls = Classify(state, arg0);
    const auto atLeastOne = Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), cls.bits.high, ConstantU32(state, 0x3ff00000u));
    const auto zero = Binary(state, spv::OpLogicalOr, TypeBool(state), cls.nan, cls.negative);
    auto result = SelectBits(state, atLeastOne, {ConstantU32(state, 0u), ConstantU32(state, 0x3ff00000u)}, cls.bits);
    result = SelectBits(state, zero, {ConstantU32(state, 0u), ConstantU32(state, 0u)}, result);
    return Join(state, result);
}

std::uint32_t EmitFPLdexp64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    const auto cls = Classify(state, arg0);
    const auto exponentOf = [&](std::uint32_t high) {
        return Binary(state, spv::OpBitwiseAnd, TypeU32(state), Binary(state, spv::OpShiftRightLogical, TypeU32(state), high, ConstantU32(state, 20u)), ConstantU32(state, 0x7ffu));
    };
    const auto subnormal = Binary(state, spv::OpIEqual, TypeBool(state), exponentOf(cls.bits.high), ConstantU32(state, 0u));
    const auto scaled = Exact(state, spv::OpFMul, ToF64(state, arg0), ConstantF64(state, 0x43f0000000000000ull));
    const auto normal = Split(state, FromF64(state, Select(state, TypeF64(state), subnormal, scaled, ToF64(state, arg0))));
    const auto bias = Select(state, TypeU32(state), subnormal, ConstantU32(state, 1022u + 64u), ConstantU32(state, 1022u));
    const auto exponent = Glsl(state, TypeI32(state), GLSLstd450SClamp, Unary(state, spv::OpBitcast, TypeI32(state), arg1), ConstantI32(state, -2200), ConstantI32(state, 2200));
    const auto shift = Binary(state, spv::OpISub, TypeU32(state), exponentOf(normal.high), bias);
    const auto total = Glsl(state, TypeI32(state), GLSLstd450SClamp, Binary(state, spv::OpIAdd, TypeI32(state), Unary(state, spv::OpBitcast, TypeI32(state), shift), exponent), ConstantI32(state, -1100), ConstantI32(state, 1100));
    const auto mantissa = Join(state, {normal.low, Binary(state, spv::OpBitwiseOr, TypeU32(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), normal.high, ConstantU32(state, 0x800fffffu)), ConstantU32(state, 1022u << 20u))});
    const auto power = [&](std::uint32_t value) {
        const auto biased = Binary(state, spv::OpIAdd, TypeI32(state), value, ConstantI32(state, 1023));
        const auto high = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), Unary(state, spv::OpBitcast, TypeU32(state), biased), ConstantU32(state, 20u));
        return ToF64(state, Join(state, {ConstantU32(state, 0u), high}));
    };
    const auto first = Glsl(state, TypeI32(state), GLSLstd450SClamp, total, ConstantI32(state, -1021), ConstantI32(state, 1023));
    const auto second = Binary(state, spv::OpISub, TypeI32(state), total, first);
    const auto exact = Exact(state, spv::OpFMul, ToF64(state, mantissa), power(first));
    const auto result = Split(state, FromF64(state, Exact(state, spv::OpFMul, exact, power(Glsl(state, TypeI32(state), GLSLstd450SMax, second, ConstantI32(state, -60))))));
    const auto special = Binary(state, spv::OpIEqual, TypeBool(state), exponentOf(cls.bits.high), ConstantU32(state, 0x7ffu));
    const auto passthrough = Binary(state, spv::OpLogicalOr, TypeBool(state), cls.zero, special);
    return Join(state, SelectBits(state, passthrough, SelectBits(state, cls.nan, Quiet(state, cls.bits), cls.bits), result));
}

std::uint32_t EmitFPRoundEven64(SpirvEmitterState& state, std::uint32_t arg0) {
    const auto cls = Classify(state, arg0);
    const auto value = ToF64(state, arg0);
    const auto magnitude = Glsl(state, TypeF64(state), GLSLstd450FAbs, value);
    const auto shift = ConstantF64(state, 0x4330000000000000ull);
    const auto rounded = Split(state, FromF64(state, Exact(state, spv::OpFSub, Exact(state, spv::OpFAdd, magnitude, shift), shift)));
    const auto sign = Binary(state, spv::OpBitwiseAnd, TypeU32(state), cls.bits.high, ConstantU32(state, 0x80000000u));
    const F64Bits signedRounded{rounded.low, Binary(state, spv::OpBitwiseOr, TypeU32(state), rounded.high, sign)};
    const auto integral = Binary(state, spv::OpFOrdGreaterThanEqual, TypeBool(state), magnitude, shift);
    const auto result = SelectBits(state, integral, cls.bits, signedRounded);
    return Join(state, SelectBits(state, cls.nan, Quiet(state, cls.bits), result));
}

std::uint32_t EmitFPFloor64(SpirvEmitterState& state, std::uint32_t arg0) {
    return FromF64(state, Floor(state, arg0));
}

std::uint32_t EmitFPCeil64(SpirvEmitterState& state, std::uint32_t arg0) {
    const auto truncated = Trunc(state, arg0);
    const auto above = Binary(state, spv::OpFOrdGreaterThan, TypeBool(state), ToF64(state, arg0), truncated);
    return FromF64(state, Select(state, TypeF64(state), above, Exact(state, spv::OpFAdd, truncated, ConstantF64(state, 0x3ff0000000000000ull)), truncated));
}

std::uint32_t EmitFPTrunc64(SpirvEmitterState& state, std::uint32_t arg0) {
    return FromF64(state, Trunc(state, arg0));
}

std::uint32_t EmitFPFract64(SpirvEmitterState& state, std::uint32_t arg0) {
    const auto value = ToF64(state, arg0);
    const auto fraction = Exact(state, spv::OpFSub, value, Floor(state, arg0));
    const auto belowOne = ConstantF64(state, 0x3fefffffffffffffull);
    const auto overflow = Binary(state, spv::OpFOrdGreaterThan, TypeBool(state), fraction, belowOne);
    return NanResult(state, Select(state, TypeF64(state), overflow, belowOne, fraction), {arg0});
}

std::uint32_t EmitFPFrexpMant64(SpirvEmitterState& state, std::uint32_t arg0) {
    const auto cls = Classify(state, arg0);
    const auto frexp = FrexpFields(state, cls);
    const auto passthrough = SelectBits(state, cls.nan, Quiet(state, cls.bits), cls.bits);
    return Join(state, SelectBits(state, frexp.passthrough, passthrough, frexp.mantissa));
}

std::uint32_t EmitFPFrexpExp64(SpirvEmitterState& state, std::uint32_t arg0) {
    const auto frexp = FrexpFields(state, Classify(state, arg0));
    return Select(state, TypeU32(state), frexp.passthrough, ConstantU32(state, 0u), frexp.exponent);
}

namespace {

struct DatapathRow {
    std::int64_t base = 0;
    std::int32_t slope = 0;
    std::int32_t curve = 0;
    std::int32_t cubic = 0;
    std::uint32_t cubicShift = 0;
};

struct DatapathUnit {
    std::uint32_t segmentBits = 0;
    std::uint32_t squareShift = 0;
    std::uint32_t coarseLog = 0;
    std::uint32_t narrowLog = 0;
    std::uint32_t wideLog = 0;
    std::uint32_t switchBits = 0;
    std::uint32_t extensionBits = 0;
    std::uint32_t cubicBits = 0;
};

constexpr DatapathUnit ReciprocalUnit{18u, 1u, 6u, 5u, 6u, 29u, 6u, 2u};
constexpr DatapathUnit RootReciprocalUnit{18u, 1u, 7u, 5u, 6u, 29u, 6u, 2u};
constexpr DatapathUnit RootUnit{19u, 2u, 6u, 6u, 7u, 30u, 5u, 1u};

constexpr std::array<DatapathRow, 32> ReciprocalRows{{
    {34359738337ll, -1073734656, 33516544, -1925, 10u},
    {33318534369ll, -1009646592, 30562816, -1705, 10u},
    {32338577121ll, -951129088, 27945984, -379, 8u},
    {31414617825ll, -897555968, 25619968, -169, 7u},
    {30541989601ll, -848384512, 23544832, -605, 9u},
    {29716530401ll, -803145728, 21687808, -543, 9u},
    {28934516449ll, -761431552, 20021248, -977, 10u},
    {28192605921ll, -722884608, 18521088, -441, 9u},
    {27487790817ll, -687192064, 17166848, -399, 9u},
    {26817356513ll, -654079488, 15941632, -181, 8u},
    {26178848481ll, -623303680, 14830592, -329, 9u},
    {25570037985ll, -594650112, 13819904, -599, 10u},
    {24988900577ll, -567927808, 12899328, -547, 10u},
    {24433591521ll, -542967296, 12058624, -501, 10u},
    {23902426849ll, -519616512, 11289600, -459, 10u},
    {23393864417ll, -497740288, 10584576, -421, 10u},
    {22906492129ll, -477217280, 9936896, -97, 8u},
    {22439012577ll, -457937920, 9340928, -357, 10u},
    {21990232289ll, -439803392, 8791552, -165, 9u},
    {21559051489ll, -422725632, 8284672, -305, 10u},
    {21144454369ll, -406623232, 7816192, -141, 9u},
    {20745502433ll, -391424000, 7382016, -131, 9u},
    {20361326305ll, -377060864, 6979584, -243, 10u},
    {19991120609ll, -363474432, 6605824, -113, 9u},
    {19634136289ll, -350608896, 6258176, -105, 9u},
    {19289677537ll, -338414592, 5934592, -49, 8u},
    {18957097185ll, -326845952, 5633024, -183, 10u},
    {18635790049ll, -315860480, 5351424, -171, 10u},
    {18325193953ll, -305419264, 5088256, -10, 6u},
    {18024780513ll, -295487488, 4842496, -75, 9u},
    {17734058721ll, -286032896, 4611584, -35, 8u},
    {17452565729ll, -277024256, 4395520, -131, 10u},
}};

constexpr std::array<DatapathRow, 64> RootReciprocalRows{{
    {68719476673ll, -1073737728, 25144320, -303, 8u},
    {67670263233ll, -1025303552, 23283712, -545, 9u},
    {66667685313ll, -980404224, 21610496, -491, 9u},
    {65708387777ll, -938688512, 20100096, -445, 9u},
    {64789343681ll, -899849216, 18734080, -403, 9u},
    {63907814849ll, -863617024, 17494016, -367, 9u},
    {63061317057ll, -829752320, 16366592, -335, 9u},
    {62247588289ll, -798044160, 15337472, -153, 8u},
    {61464568257ll, -768305152, 14397440, -35, 6u},
    {60710373825ll, -740368384, 13536256, -257, 9u},
    {59983276481ll, -714085376, 12744704, -237, 9u},
    {59281694145ll, -689320960, 12016640, -109, 8u},
    {58604166593ll, -665955328, 11345920, -201, 9u},
    {57949351361ll, -643879936, 10726400, -93, 8u},
    {57316005313ll, -622998528, 10152960, -173, 9u},
    {56702982593ll, -603222016, 9621504, -20, 6u},
    {56109218241ll, -584469504, 9127936, -149, 9u},
    {55533723073ll, -566669312, 8670208, -139, 9u},
    {54975581633ll, -549754880, 8243200, -129, 9u},
    {54433936833ll, -533664768, 7844864, -121, 9u},
    {53907993025ll, -518344704, 7473152, -113, 9u},
    {53397004737ll, -503744512, 7126016, -105, 9u},
    {52900277697ll, -489816064, 6800384, -99, 9u},
    {52417159617ll, -476518400, 6495232, -93, 9u},
    {51947041217ll, -463811584, 6209536, -87, 9u},
    {51489349057ll, -451659776, 5941248, -41, 8u},
    {51043545537ll, -440030208, 5688320, -77, 9u},
    {50609124801ll, -428890112, 5449728, -73, 9u},
    {50185609665ll, -418212864, 5225472, -17, 7u},
    {49772552641ll, -407970816, 5014528, -65, 9u},
    {49369529793ll, -398140416, 4814848, -61, 9u},
    {48976140737ll, -388699136, 4625408, -29, 8u},
    {48592007105ll, -759246848, 17779712, -107, 7u},
    {47850101185ll, -724999168, 16463872, -385, 9u},
    {47141171649ll, -693250048, 15280128, -347, 9u},
    {46462846401ll, -663752704, 14213120, -157, 8u},
    {45812984257ll, -636289024, 13246464, -285, 9u},
    {45189649857ll, -610668544, 12369920, -259, 9u},
    {44591084993ll, -586723328, 11572224, -59, 7u},
    {44015691201ll, -564301824, 10845184, -27, 6u},
    {43462013377ll, -543273984, 10180608, -99, 8u},
    {42928716225ll, -523520000, 9571328, -91, 8u},
    {42414582209ll, -504934400, 9012224, -167, 9u},
    {41918488001ll, -487422976, 8497152, -77, 8u},
    {41439403457ll, -470900736, 8023040, -71, 8u},
    {40976379329ll, -455291904, 7584768, -33, 7u},
    {40528536001ll, -440526848, 7179264, -61, 8u},
    {40095063489ll, -426542080, 6803456, -113, 9u},
    {39675208129ll, -413282304, 6454272, -105, 9u},
    {39268272577ll, -400695296, 6130688, -49, 8u},
    {38873606593ll, -388734976, 5828608, -91, 9u},
    {38490606017ll, -377358336, 5547008, -85, 9u},
    {38118707649ll, -366525440, 5283840, -10, 6u},
    {37757384129ll, -356200448, 5038080, -37, 8u},
    {37406144961ll, -346352640, 4808704, -35, 8u},
    {37064529345ll, -336949248, 4592640, -65, 9u},
    {36732105153ll, -327964672, 4390912, -61, 9u},
    {36408467905ll, -319372288, 4200448, -29, 8u},
    {36093237697ll, -311147520, 4022272, -27, 8u},
    {35786055105ll, -303270912, 3853312, -51, 9u},
    {35486585281ll, -295720960, 3695616, -6, 6u},
    {35194509761ll, -288479232, 3545088, -45, 9u},
    {34909529537ll, -281528320, 3404800, -43, 9u},
    {34631360961ll, -274851840, 3270656, -41, 9u},
}};

constexpr std::array<DatapathRow, 32> RootRows{{
    {34359738848ll, 1073737216, -16753664, 237, 9u},
    {35417207264ll, 1041678848, -15299584, 409, 10u},
    {36444005856ll, 1012330496, -14044672, 89, 8u},
    {37442656736ll, 985330688, -12952064, 39, 7u},
    {38415355360ll, 960381440, -11993600, 275, 10u},
    {39364025824ll, 937236992, -11148288, 61, 8u},
    {40290364896ll, 915688448, -10397696, 109, 9u},
    {41195878880ll, 895561216, -9727488, 195, 10u},
    {42081913312ll, 876705280, -9126400, 11, 6u},
    {42949673440ll, 858992128, -8584704, 159, 10u},
    {43800243680ll, 842311168, -8094720, 145, 10u},
    {44634609120ll, 826566144, -7649280, 33, 8u},
    {45453661664ll, 811671552, -7243264, 15, 7u},
    {46258213344ll, 797554688, -6872064, 55, 9u},
    {47049009632ll, 784149504, -6531584, 51, 9u},
    {47826730976ll, 771398144, -6218240, 47, 9u},
    {48592007648ll, 1518494208, -23693312, 335, 9u},
    {50087495136ll, 1473156608, -21637120, 289, 9u},
    {51539608032ll, 1431651328, -19862016, 503, 10u},
    {52951912928ll, 1393467904, -18316800, 441, 10u},
    {54327516640ll, 1358184960, -16962048, 389, 10u},
    {55669138912ll, 1325453312, -15766016, 173, 9u},
    {56979180000ll, 1294979072, -14704640, 77, 8u},
    {58259770848ll, 1266514944, -13756928, 277, 10u},
    {59512813024ll, 1239848448, -12906496, 249, 10u},
    {60740010464ll, 1214798848, -12140544, 225, 10u},
    {61942899168ll, 1191208448, -11447296, 205, 10u},
    {63122869728ll, 1168941056, -10818048, 93, 9u},
    {64281184736ll, 1147877376, -10244096, 171, 10u},
    {65418993120ll, 1127912448, -9718784, 39, 8u},
    {66537347552ll, 1108954624, -9237504, 9, 6u},
    {67637212128ll, 1090921984, -8794112, 133, 10u},
}};

class Datapath {
public:
    explicit Datapath(SpirvEmitterState& state) : state(state), u32(TypeU32(state)), boolean(TypeBool(state)) {}

    std::uint32_t Constant(std::uint32_t value) { return ConstantU32(state, value); }
    std::uint32_t Op(std::uint32_t opcode, std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, opcode, u32, lhs, rhs); }
    std::uint32_t Test(std::uint32_t opcode, std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, opcode, boolean, lhs, rhs); }
    std::uint32_t Pick(std::uint32_t condition, std::uint32_t whenTrue, std::uint32_t whenFalse) { return Select(state, u32, condition, whenTrue, whenFalse); }
    std::uint32_t And(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpLogicalAnd, boolean, lhs, rhs); }
    std::uint32_t Or(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpLogicalOr, boolean, lhs, rhs); }
    std::uint32_t Not(std::uint32_t value) { return Unary(state, spv::OpLogicalNot, boolean, value); }
    std::uint32_t Msb(std::uint32_t value) { return Glsl(state, u32, GLSLstd450FindUMsb, value); }

    template<std::size_t Rows>
    std::uint32_t DefineRows(const std::array<DatapathRow, Rows>& rows) {
        std::array<std::uint32_t, Rows * 6u> words{};
        for (std::size_t row = 0; row < Rows; ++row) {
            const auto base = static_cast<std::uint64_t>(rows[row].base);
            const std::array<std::uint32_t, 6> values{static_cast<std::uint32_t>(base), static_cast<std::uint32_t>(base >> 32u), static_cast<std::uint32_t>(rows[row].slope),
                                                      static_cast<std::uint32_t>(rows[row].curve), static_cast<std::uint32_t>(rows[row].cubic), rows[row].cubicShift};
            for (std::size_t column = 0; column < values.size(); ++column) words[row * 6u + column] = Constant(values[column]);
        }
        const auto arrayType = state.module.Type(spv::OpTypeArray, u32, Constant(static_cast<std::uint32_t>(words.size())));
        return state.module.DefineInitializedGlobalVariable(TypePointer(state, spv::StorageClassPrivate, arrayType), spv::StorageClassPrivate,
                                                            state.module.Constant(spv::OpConstantComposite, arrayType, std::span<const std::uint32_t>(words)));
    }

    template<std::size_t Rows>
    std::array<std::uint32_t, 6> Row(std::uint32_t slot, const std::array<DatapathRow, Rows>& rows, std::uint32_t index) {
        auto& table = state.datapathTables[slot];
        if (table == 0u) table = DefineRows(rows);
        std::array<std::uint32_t, 6> result{};
        const auto first = Op(spv::OpIMul, index, Constant(6u));
        for (std::uint32_t column = 0; column < result.size(); ++column) {
            const auto pointer = state.module.AllocateId();
            state.module.AddFunction(spv::OpAccessChain, TypePointer(state, spv::StorageClassPrivate, u32), pointer, table, Op(spv::OpIAdd, first, Constant(column)));
            result[column] = state.module.AllocateId();
            state.module.AddFunction(spv::OpLoad, u32, result[column], pointer);
        }
        return result;
    }

    F64Bits Multiply(std::uint32_t opcode, std::uint32_t lhs, std::uint32_t rhs) {
        const auto product = state.module.AllocateId();
        state.module.AddFunction(opcode, TypeU32Pair(state), product, lhs, rhs);
        F64Bits result{state.module.AllocateId(), state.module.AllocateId()};
        state.module.AddFunction(spv::OpCompositeExtract, u32, result.low, product, 0u);
        state.module.AddFunction(spv::OpCompositeExtract, u32, result.high, product, 1u);
        return result;
    }

    F64Bits Add(F64Bits lhs, F64Bits rhs) {
        const auto sum = state.module.AllocateId();
        state.module.AddFunction(spv::OpIAddCarry, TypeU32Pair(state), sum, lhs.low, rhs.low);
        const auto low = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, low, sum, 0u);
        const auto carry = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, carry, sum, 1u);
        return {low, Op(spv::OpIAdd, Op(spv::OpIAdd, lhs.high, rhs.high), carry)};
    }

    F64Bits Widen(std::uint32_t value) { return {value, Op(spv::OpShiftRightArithmetic, value, Constant(31u))}; }

    std::uint32_t Magnitude(F64Bits value) {
        const auto negative = Test(spv::OpSLessThan, value.high, Constant(0u));
        const auto negated = Op(spv::OpIAdd, Unary(state, spv::OpNot, u32, value.high), Pick(Test(spv::OpIEqual, value.low, Constant(0u)), Constant(1u), Constant(0u)));
        return Pick(negative, negated, value.high);
    }

    std::uint32_t RoundUp(std::uint32_t floor, std::uint32_t half, std::uint32_t sticky) {
        const auto odd = Test(spv::OpINotEqual, Op(spv::OpBitwiseAnd, floor, Constant(1u)), Constant(0u));
        return Pick(And(half, Or(sticky, odd)), Constant(1u), Constant(0u));
    }

    std::uint32_t RoundShift(F64Bits value, std::uint32_t shift) {
        const auto floor = Op(spv::OpBitwiseOr, Op(spv::OpShiftLeftLogical, value.high, Op(spv::OpISub, Constant(32u), shift)), Op(spv::OpShiftRightLogical, value.low, shift));
        const auto below = Op(spv::OpISub, shift, Constant(1u));
        const auto half = Test(spv::OpINotEqual, Op(spv::OpBitwiseAnd, Op(spv::OpShiftRightLogical, value.low, below), Constant(1u)), Constant(0u));
        const auto sticky = Test(spv::OpINotEqual, Op(spv::OpBitwiseAnd, value.low, Op(spv::OpISub, Op(spv::OpShiftLeftLogical, Constant(1u), below), Constant(1u))), Constant(0u));
        return Op(spv::OpIAdd, floor, RoundUp(floor, half, sticky));
    }

    std::uint32_t RoundShift(std::uint32_t value, std::uint32_t shift) {
        const auto floor = Op(spv::OpShiftRightArithmetic, value, shift);
        const auto below = Op(spv::OpISub, shift, Constant(1u));
        const auto half = Test(spv::OpINotEqual, Op(spv::OpBitwiseAnd, Op(spv::OpShiftRightLogical, value, below), Constant(1u)), Constant(0u));
        const auto sticky = Test(spv::OpINotEqual, Op(spv::OpBitwiseAnd, value, Op(spv::OpISub, Op(spv::OpShiftLeftLogical, Constant(1u), below), Constant(1u))), Constant(0u));
        return Op(spv::OpIAdd, floor, RoundUp(floor, half, sticky));
    }

    F64Bits ShiftLeft(F64Bits value, std::uint32_t shift) {
        const auto wide = Test(spv::OpUGreaterThanEqual, shift, Constant(32u));
        const auto narrow = Glsl(state, u32, GLSLstd450UMin, shift, Constant(31u));
        const auto carried = Pick(Test(spv::OpIEqual, narrow, Constant(0u)), Constant(0u), Op(spv::OpShiftRightLogical, value.low, Op(spv::OpISub, Constant(32u), narrow)));
        const auto high = Op(spv::OpBitwiseOr, Op(spv::OpShiftLeftLogical, value.high, narrow), carried);
        const auto wideHigh = Op(spv::OpShiftLeftLogical, value.low, Op(spv::OpISub, Glsl(state, u32, GLSLstd450UMax, shift, Constant(32u)), Constant(32u)));
        return {Pick(wide, Constant(0u), Op(spv::OpShiftLeftLogical, value.low, narrow)), Pick(wide, wideHigh, high)};
    }

    F64Bits ShiftRight(F64Bits value, std::uint32_t shift) {
        const auto wide = Test(spv::OpUGreaterThanEqual, shift, Constant(32u));
        const auto narrow = Glsl(state, u32, GLSLstd450UMin, shift, Constant(31u));
        const auto carried = Pick(Test(spv::OpIEqual, narrow, Constant(0u)), Constant(0u), Op(spv::OpShiftLeftLogical, value.high, Op(spv::OpISub, Constant(32u), narrow)));
        const auto low = Op(spv::OpBitwiseOr, Op(spv::OpShiftRightLogical, value.low, narrow), carried);
        const auto wideLow = Op(spv::OpShiftRightLogical, value.high, Op(spv::OpISub, Glsl(state, u32, GLSLstd450UMax, shift, Constant(32u)), Constant(32u)));
        return {Pick(wide, wideLow, low), Pick(wide, Constant(0u), Op(spv::OpShiftRightLogical, value.high, narrow))};
    }

    F64Bits Internal(const std::array<std::uint32_t, 6>& row, const DatapathUnit& unit, std::uint32_t step, std::uint32_t extension, std::uint32_t linearExtension) {
        const auto extended = Op(spv::OpBitwiseOr, Op(spv::OpShiftLeftLogical, step, Constant(unit.extensionBits)), extension);
        const auto linear = Multiply(spv::OpSMulExtended, row[2], Op(spv::OpBitwiseOr, Op(spv::OpShiftLeftLogical, step, Constant(unit.extensionBits)), linearExtension));
        const auto narrow = Test(spv::OpULessThan, Magnitude(linear), Constant(1u << (unit.switchBits + unit.segmentBits + unit.extensionBits - 32u)));
        const auto quantum = Pick(narrow, Constant(unit.narrowLog), Constant(unit.wideLog));
        const auto steps = RoundShift(linear, Op(spv::OpIAdd, quantum, Constant(unit.segmentBits + unit.extensionBits)));
        const auto sum = Add({row[0], row[1]}, Widen(Op(spv::OpShiftLeftLogical, steps, quantum)));
        const auto mask = (1u << unit.coarseLog) - 1u;
        const auto half = Test(spv::OpINotEqual, Op(spv::OpBitwiseAnd, sum.low, Constant(1u << (unit.coarseLog - 1u))), Constant(0u));
        const auto sticky = Test(spv::OpINotEqual, Op(spv::OpBitwiseAnd, sum.low, Constant(mask >> 1u)), Constant(0u));
        const auto coarseFloor = Op(spv::OpShiftRightLogical, sum.low, Constant(unit.coarseLog));
        const auto coarse = Add({Op(spv::OpBitwiseAnd, sum.low, Constant(~mask)), sum.high}, {Op(spv::OpShiftLeftLogical, RoundUp(coarseFloor, half, sticky), Constant(unit.coarseLog)), Constant(0u)});
        const auto root = Op(spv::OpShiftRightLogical, step, Constant(unit.squareShift));
        const auto squared = Multiply(spv::OpUMulExtended, root, root);
        const auto square = Op(spv::OpBitwiseOr, Op(spv::OpShiftLeftLogical, squared.high, Constant(22u)), Op(spv::OpShiftRightLogical, squared.low, Constant(10u)));
        const auto cubicStep = Op(spv::OpShiftRightLogical, extended, Constant(unit.extensionBits - unit.cubicBits));
        const auto cubic = RoundShift(Op(spv::OpIMul, row[4], Op(spv::OpIAdd, cubicStep, Constant(1u))), Op(spv::OpIAdd, row[5], Constant(unit.cubicBits)));
        const auto weight = Op(spv::OpIAdd, row[3], Op(spv::OpShiftLeftLogical, cubic, Constant(1u)));
        const auto product = Multiply(spv::OpSMulExtended, weight, square);
        const auto magnitude = Magnitude(product);
        const auto shift = Pick(Test(spv::OpUGreaterThanEqual, magnitude, Constant(1u << 16u)), Op(spv::OpIAdd, Msb(magnitude), Constant(9u)), Constant(24u));
        const auto fine = Op(spv::OpShiftLeftLogical, RoundShift(product, shift), Op(spv::OpISub, shift, Constant(24u)));
        return Add(coarse, Widen(fine));
    }

    F64Bits Make(std::uint32_t sign, F64Bits value, std::uint32_t power) {
        const auto lead = Pick(Test(spv::OpINotEqual, value.high, Constant(0u)), Op(spv::OpIAdd, Msb(value.high), Constant(32u)), Msb(value.low));
        const auto exponent = Op(spv::OpIAdd, lead, power);
        const auto mantissa = ShiftLeft(value, Op(spv::OpISub, Constant(52u), lead));
        const auto biased = Op(spv::OpShiftLeftLogical, Op(spv::OpIAdd, exponent, Constant(1023u)), Constant(20u));
        const F64Bits normal{mantissa.low, Op(spv::OpBitwiseOr, sign, Op(spv::OpBitwiseOr, biased, Op(spv::OpBitwiseAnd, mantissa.high, Constant(0x000fffffu))))};
        const auto denormalShift = Op(spv::OpISub, Constant(static_cast<std::uint32_t>(-1074)), power);
        const auto rightShift = Test(spv::OpSGreaterThan, denormalShift, Constant(0u));
        const auto shifted = SelectBits(state, rightShift, ShiftRight(value, Glsl(state, u32, GLSLstd450UMin, denormalShift, Constant(63u))), ShiftLeft(value, Glsl(state, u32, GLSLstd450UMin, Unary(state, spv::OpSNegate, u32, denormalShift), Constant(63u))));
        const auto vanished = Test(spv::OpSGreaterThanEqual, denormalShift, Constant(64u));
        const F64Bits denormal{Pick(vanished, Constant(0u), shifted.low), Op(spv::OpBitwiseOr, sign, Pick(vanished, Constant(0u), shifted.high))};
        auto result = SelectBits(state, Test(spv::OpSLessThan, exponent, Constant(static_cast<std::uint32_t>(-1022))), denormal, normal);
        return SelectBits(state, Test(spv::OpSGreaterThan, exponent, Constant(1023u)), {Constant(0u), Op(spv::OpBitwiseOr, sign, Constant(0x7ff00000u))}, result);
    }

    F64Bits Nudge(F64Bits value, std::uint32_t up, std::uint32_t down) {
        const auto magnitudeHigh = Op(spv::OpBitwiseAnd, value.high, Constant(0x7fffffffu));
        const auto zero = Test(spv::OpIEqual, Op(spv::OpBitwiseOr, magnitudeHigh, value.low), Constant(0u));
        const auto infinite = And(Test(spv::OpIEqual, magnitudeHigh, Constant(0x7ff00000u)), Test(spv::OpIEqual, value.low, Constant(0u)));
        const auto fixed = Or(zero, infinite);
        const auto increment = Pick(And(up, Not(fixed)), Constant(1u), Constant(0u));
        const auto decrement = Pick(And(down, Not(fixed)), Constant(0xffffffffu), Constant(0u));
        return Add(Add(value, {increment, Constant(0u)}), {decrement, decrement});
    }

    SpirvEmitterState& state;
    std::uint32_t u32 = 0;
    std::uint32_t boolean = 0;
};

struct DatapathInput {
    F64Class cls;
    std::uint32_t sign = 0;
    std::uint32_t high = 0;
    std::uint32_t low = 0;
    std::uint32_t exponent = 0;
    std::uint32_t zeroFraction = 0;
    std::uint32_t lowOnly = 0;
    std::uint32_t top = 0;
};

DatapathInput ReadDatapathInput(Datapath& path, std::uint32_t arg0) {
    DatapathInput input;
    input.cls = Classify(path.state, arg0);
    const auto frexp = FrexpFields(path.state, input.cls);
    input.sign = path.Op(spv::OpBitwiseAnd, input.cls.bits.high, path.Constant(0x80000000u));
    input.high = path.Op(spv::OpBitwiseAnd, frexp.mantissa.high, path.Constant(0x000fffffu));
    input.low = frexp.mantissa.low;
    input.exponent = path.Op(spv::OpISub, frexp.exponent, path.Constant(1u));
    input.zeroFraction = path.Test(spv::OpIEqual, path.Op(spv::OpBitwiseOr, input.high, input.low), path.Constant(0u));
    const auto topZero = path.And(path.Test(spv::OpIEqual, input.high, path.Constant(0u)), path.Test(spv::OpULessThan, input.low, path.Constant(1u << 23u)));
    input.lowOnly = path.And(topZero, path.Not(input.zeroFraction));
    input.top = path.Op(spv::OpBitwiseOr, path.Op(spv::OpShiftLeftLogical, input.high, path.Constant(3u)), path.Op(spv::OpShiftRightLogical, input.low, path.Constant(29u)));
    return input;
}

std::uint32_t Parity(Datapath& path, std::uint32_t exponent) {
    return path.Op(spv::OpBitwiseAnd, exponent, path.Constant(1u));
}

std::uint32_t HalfExponent(Datapath& path, std::uint32_t exponent) {
    return path.Op(spv::OpShiftRightArithmetic, path.Op(spv::OpISub, exponent, Parity(path, exponent)), path.Constant(1u));
}

std::uint32_t Negate(Datapath& path, std::uint32_t value) {
    return Unary(path.state, spv::OpSNegate, path.u32, value);
}

}

std::uint32_t EmitFPRcp64(SpirvEmitterState& state, std::uint32_t arg0) {
    Datapath path(state);
    const auto in = ReadDatapathInput(path, arg0);
    const auto allOnes = path.And(path.Test(spv::OpIEqual, in.high, path.Constant(0x000fffffu)), path.Test(spv::OpIEqual, in.low, path.Constant(0xffffffffu)));
    const auto extension = path.Op(spv::OpBitwiseAnd, path.Op(spv::OpShiftRightLogical, in.low, path.Constant(23u)), path.Constant(63u));
    const auto row = path.Row(0u, ReciprocalRows, path.Op(spv::OpShiftRightLogical, in.top, path.Constant(18u)));
    const auto internal = path.Internal(row, ReciprocalUnit, path.Op(spv::OpBitwiseAnd, in.top, path.Constant(0x3ffffu)), extension, extension);
    const auto nudged = path.Or(in.lowOnly, allOnes);
    auto value = SelectBits(state, in.zeroFraction, {path.Constant(0u), path.Constant(8u)}, internal);
    value = SelectBits(state, nudged, {path.Constant(1u), path.Constant(0u)}, value);
    const auto negated = Negate(path, in.exponent);
    auto power = path.Op(spv::OpISub, path.Constant(static_cast<std::uint32_t>(-35)), in.exponent);
    power = path.Pick(in.lowOnly, negated, path.Pick(allOnes, path.Op(spv::OpISub, negated, path.Constant(1u)), power));
    auto result = path.Nudge(path.Make(in.sign, value, power), allOnes, in.lowOnly);
    result = SelectBits(state, in.cls.zero, {path.Constant(0u), path.Op(spv::OpBitwiseOr, in.sign, path.Constant(0x7ff00000u))}, result);
    result = SelectBits(state, in.cls.infinite, {path.Constant(0u), in.sign}, result);
    return Join(state, SelectBits(state, in.cls.nan, Quiet(state, in.cls.bits), result));
}

std::uint32_t EmitFPRsq64(SpirvEmitterState& state, std::uint32_t arg0) {
    Datapath path(state);
    const auto in = ReadDatapathInput(path, arg0);
    const auto parity = Parity(path, in.exponent);
    const auto even = path.Test(spv::OpIEqual, parity, path.Constant(0u));
    const auto half = HalfExponent(path, in.exponent);
    const auto segment = path.Op(spv::OpShiftRightLogical, in.top, path.Constant(18u));
    const auto extension = path.Op(spv::OpBitwiseAnd, path.Op(spv::OpShiftRightLogical, in.low, path.Constant(23u)), path.Constant(63u));
    const auto linearExtension = path.Pick(path.Test(spv::OpIEqual, segment, path.Constant(31u)), path.Op(spv::OpBitwiseAnd, extension, path.Constant(15u)), extension);
    const auto row = path.Row(1u, RootReciprocalRows, path.Op(spv::OpIAdd, path.Op(spv::OpShiftLeftLogical, parity, path.Constant(5u)), segment));
    const auto internal = path.Internal(row, RootReciprocalUnit, path.Op(spv::OpBitwiseAnd, in.top, path.Constant(0x3ffffu)), extension, linearExtension);
    const auto nudged = path.And(even, in.lowOnly);
    auto value = SelectBits(state, path.And(even, in.zeroFraction), {path.Constant(0u), path.Constant(16u)}, internal);
    value = SelectBits(state, nudged, {path.Constant(1u), path.Constant(0u)}, value);
    const auto power = path.Pick(nudged, Negate(path, half), path.Op(spv::OpISub, path.Constant(static_cast<std::uint32_t>(-36)), half));
    auto result = path.Nudge(path.Make(path.Constant(0u), value, power), ConstantBool(state, false), nudged);
    result = SelectBits(state, in.cls.negative, {path.Constant(0u), path.Constant(0xfff80000u)}, result);
    result = SelectBits(state, in.cls.zero, {path.Constant(0u), path.Op(spv::OpBitwiseOr, in.sign, path.Constant(0x7ff00000u))}, result);
    result = SelectBits(state, in.cls.infinite, SelectBits(state, in.cls.negative, result, {path.Constant(0u), path.Constant(0u)}), result);
    return Join(state, SelectBits(state, in.cls.nan, Quiet(state, in.cls.bits), result));
}

std::uint32_t EmitFPSqrt64(SpirvEmitterState& state, std::uint32_t arg0) {
    Datapath path(state);
    const auto in = ReadDatapathInput(path, arg0);
    const auto parity = Parity(path, in.exponent);
    const auto extension = path.Op(spv::OpBitwiseAnd, path.Op(spv::OpShiftRightLogical, in.low, path.Constant(24u)), path.Constant(31u));
    const auto row = path.Row(2u, RootRows, path.Op(spv::OpIAdd, path.Op(spv::OpShiftLeftLogical, parity, path.Constant(4u)), path.Op(spv::OpShiftRightLogical, in.top, path.Constant(19u))));
    const auto internal = path.Internal(row, RootUnit, path.Op(spv::OpBitwiseAnd, in.top, path.Constant(0x7ffffu)), extension, extension);
    auto result = path.Make(path.Constant(0u), internal, path.Op(spv::OpIAdd, path.Constant(static_cast<std::uint32_t>(-35)), HalfExponent(path, in.exponent)));
    result = SelectBits(state, in.cls.negative, {path.Constant(0u), path.Constant(0xfff80000u)}, result);
    const auto passthrough = path.Or(in.cls.zero, path.And(in.cls.infinite, path.Not(in.cls.negative)));
    result = SelectBits(state, passthrough, in.cls.bits, result);
    return Join(state, SelectBits(state, in.cls.nan, Quiet(state, in.cls.bits), result));
}

namespace {

enum class Datapath32 {
    Reciprocal,
    RootReciprocal,
    Root,
};

std::uint32_t Hardware32(SpirvEmitterState& state, std::uint32_t value, std::uint32_t fallback, Datapath32 unit) {
    Datapath path(state);
    const auto bits = Unary(state, spv::OpBitcast, path.u32, value);
    const auto field = path.Op(spv::OpBitwiseAnd, path.Op(spv::OpShiftRightLogical, bits, path.Constant(23u)), path.Constant(0xffu));
    const auto exponent = path.Op(spv::OpISub, field, path.Constant(127u));
    const auto mantissa = path.Op(spv::OpBitwiseAnd, bits, path.Constant(0x7fffffu));
    const auto parity = Parity(path, exponent);
    const auto half = HalfExponent(path, exponent);
    const auto segmentBits = unit == Datapath32::Root ? RootUnit.segmentBits : ReciprocalUnit.segmentBits;
    const auto segment = path.Op(spv::OpShiftRightLogical, mantissa, path.Constant(segmentBits));
    const auto step = path.Op(spv::OpBitwiseAnd, mantissa, path.Constant((1u << segmentBits) - 1u));
    const auto zero = path.Constant(0u);
    const auto noFraction = path.Test(spv::OpIEqual, mantissa, zero);
    F64Bits internal{};
    std::uint32_t exact = 0;
    std::uint32_t power = 0;
    std::uint32_t roundBits = 12u;
    std::uint32_t sign = zero;
    if (unit == Datapath32::Reciprocal) {
        const auto row = path.Row(0u, ReciprocalRows, segment);
        internal = SelectBits(state, noFraction, {zero, path.Constant(8u)}, path.Internal(row, ReciprocalUnit, step, zero, zero));
        exact = path.Test(spv::OpIEqual, segment, zero);
        power = path.Op(spv::OpISub, Negate(path, exponent), path.Constant(1u));
        roundBits = 11u;
        sign = path.Op(spv::OpBitwiseAnd, bits, path.Constant(0x80000000u));
    } else if (unit == Datapath32::RootReciprocal) {
        const auto row = path.Row(1u, RootReciprocalRows, path.Op(spv::OpIAdd, path.Op(spv::OpShiftLeftLogical, parity, path.Constant(5u)), segment));
        const auto even = path.Test(spv::OpIEqual, parity, zero);
        internal = SelectBits(state, path.And(even, noFraction), {zero, path.Constant(16u)}, path.Internal(row, RootReciprocalUnit, step, zero, zero));
        exact = path.Test(spv::OpIEqual, segment, zero);
        power = path.Op(spv::OpISub, Negate(path, half), path.Constant(1u));
    } else {
        const auto row = path.Row(2u, RootRows, path.Op(spv::OpIAdd, path.Op(spv::OpShiftLeftLogical, parity, path.Constant(4u)), segment));
        internal = path.Internal(row, RootUnit, step, zero, zero);
        exact = path.Test(spv::OpIEqual, segment, path.Constant(15u));
        power = half;
    }
    const auto offset = path.Pick(exact, zero, path.Constant(static_cast<std::uint32_t>(unit == Datapath32::Reciprocal ? -256 : -512)));
    const auto sum = path.Add(internal, path.Widen(offset));
    const auto rounded = path.RoundShift(sum, path.Constant(roundBits));
    const auto carry = path.Op(spv::OpShiftRightLogical, rounded, path.Constant(24u));
    const auto significand = path.Op(spv::OpShiftRightLogical, rounded, carry);
    const auto biased = path.Op(spv::OpIAdd, path.Op(spv::OpIAdd, power, carry), path.Constant(127u));
    const auto result = path.Op(spv::OpBitwiseOr, sign, path.Op(spv::OpBitwiseOr, path.Op(spv::OpShiftLeftLogical, biased, path.Constant(23u)), path.Op(spv::OpBitwiseAnd, significand, path.Constant(0x7fffffu))));
    const auto normalInput = path.And(path.Test(spv::OpINotEqual, field, zero), path.Test(spv::OpINotEqual, field, path.Constant(0xffu)));
    const auto normal = path.And(normalInput, path.Test(spv::OpSGreaterThan, biased, zero));
    return Select(state, TypeF32(state), normal, Unary(state, spv::OpBitcast, TypeF32(state), result), fallback);
}

}

std::uint32_t HardwareReciprocal32(SpirvEmitterState& state, std::uint32_t value, std::uint32_t fallback) {
    return Hardware32(state, value, fallback, Datapath32::Reciprocal);
}

std::uint32_t HardwareRootReciprocal32(SpirvEmitterState& state, std::uint32_t value, std::uint32_t fallback) {
    return Hardware32(state, value, fallback, Datapath32::RootReciprocal);
}

std::uint32_t HardwareRoot32(SpirvEmitterState& state, std::uint32_t value, std::uint32_t fallback) {
    return Hardware32(state, value, fallback, Datapath32::Root);
}

std::uint32_t EmitFPTrigPreop64(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1) {
    static constexpr std::array<std::uint32_t, 40> TwoOverPi{
        0xa2f9836eu, 0x4e441529u, 0xfc2757d1u, 0xf534ddc0u, 0xdb629599u, 0x3c439041u, 0xfe5163abu, 0xdebbc561u,
        0xb7246e3au, 0x424dd2e0u, 0x06492eeau, 0x09d1921cu, 0xfe1deb1cu, 0xb129a73eu, 0xe88235f5u, 0x2ebb4484u,
        0xe99c7026u, 0xb45f7e41u, 0x3991d639u, 0x835339f4u, 0x9c845f8bu, 0xbdf9283bu, 0x1ff897ffu, 0xde05980fu,
        0xef2f118bu, 0x5a0a6d1fu, 0x6d367ecfu, 0x27cb09b7u, 0x4f463f66u, 0x9e5fea2du, 0x7527bac7u, 0xebe5f17bu,
        0x3d0739f7u, 0x8a5292eau, 0x6bfb5fb1u, 0x1f8d5d08u, 0x56033046u, 0x00000000u, 0x00000000u, 0x00000000u,
    };
    std::array<std::uint32_t, TwoOverPi.size()> words{};
    for (std::size_t index = 0; index < words.size(); ++index) words[index] = ConstantU32(state, TwoOverPi[index]);
    const auto arrayType = state.module.Type(spv::OpTypeArray, TypeU32(state), ConstantU32(state, static_cast<std::uint32_t>(words.size())));
    const auto table = state.module.DefineGlobalVariable(TypePointer(state, spv::StorageClassPrivate, arrayType), spv::StorageClassPrivate);
    state.module.AddFunction(spv::OpStore, table, state.module.Constant(spv::OpConstantComposite, arrayType, std::span<const std::uint32_t>(words)));
    const auto load = [&](std::uint32_t index) {
        const auto pointer = state.module.AllocateId();
        state.module.AddFunction(spv::OpAccessChain, TypePointer(state, spv::StorageClassPrivate, TypeU32(state)), pointer, table, index);
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, TypeU32(state), value, pointer);
        return value;
    };

    const auto bits = Split(state, arg0);
    const auto exponent = Binary(state, spv::OpBitwiseAnd, TypeU32(state), Binary(state, spv::OpShiftRightLogical, TypeU32(state), bits.high, ConstantU32(state, 20u)), ConstantU32(state, 0x7ffu));
    const auto extra = Binary(state, spv::OpISub, TypeU32(state), Glsl(state, TypeU32(state), GLSLstd450UMax, exponent, ConstantU32(state, 1077u)), ConstantU32(state, 1077u));
    const auto segment = Binary(state, spv::OpIMul, TypeU32(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), arg1, ConstantU32(state, 31u)), ConstantU32(state, 53u));
    const auto shift = Glsl(state, TypeU32(state), GLSLstd450UMin, Binary(state, spv::OpIAdd, TypeU32(state), segment, extra), ConstantU32(state, 1201u));
    const auto word = Binary(state, spv::OpShiftRightLogical, TypeU32(state), shift, ConstantU32(state, 5u));
    const auto offset = Binary(state, spv::OpBitwiseAnd, TypeU32(state), shift, ConstantU32(state, 31u));
    const auto aligned = Binary(state, spv::OpIEqual, TypeBool(state), offset, ConstantU32(state, 0u));
    const auto rest = Binary(state, spv::OpISub, TypeU32(state), ConstantU32(state, 32u), offset);
    const auto funnel = [&](std::uint32_t upper, std::uint32_t lower) {
        const auto merged = Binary(state, spv::OpBitwiseOr, TypeU32(state), Binary(state, spv::OpShiftLeftLogical, TypeU32(state), upper, offset), Binary(state, spv::OpShiftRightLogical, TypeU32(state), lower, rest));
        return Select(state, TypeU32(state), aligned, upper, merged);
    };
    const auto first = load(word);
    const auto second = load(Binary(state, spv::OpIAdd, TypeU32(state), word, ConstantU32(state, 1u)));
    const auto third = load(Binary(state, spv::OpIAdd, TypeU32(state), word, ConstantU32(state, 2u)));
    const auto high = Unary(state, spv::OpConvertUToF, TypeF64(state), funnel(first, second));
    const auto low = Unary(state, spv::OpConvertUToF, TypeF64(state), Binary(state, spv::OpShiftRightLogical, TypeU32(state), funnel(second, third), ConstantU32(state, 11u)));
    const auto mantissa = Exact(state, spv::OpFAdd, Exact(state, spv::OpFMul, high, ConstantF64(state, 0x4140000000000000ull)), low);

    const auto large = Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), exponent, ConstantU32(state, 1968u));
    const auto bias = Select(state, TypeU32(state), large, ConstantU32(state, 1023u + 600u - 53u + 128u), ConstantU32(state, 1023u + 600u - 53u));
    const auto scaleExponent = Binary(state, spv::OpISub, TypeU32(state), bias, shift);
    const auto scale = ToF64(state, Join(state, {ConstantU32(state, 0u), Binary(state, spv::OpShiftLeftLogical, TypeU32(state), scaleExponent, ConstantU32(state, 20u))}));
    return FromF64(state, Exact(state, spv::OpFMul, Exact(state, spv::OpFMul, mantissa, scale), ConstantF64(state, 0x1a70000000000000ull)));
}

namespace {

std::uint32_t Dot2F32F16Exact(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    const auto u32 = TypeU32(state);
    const auto op = [&](spv::Op opcode, std::uint32_t lhs, std::uint32_t value) { return Binary(state, opcode, u32, lhs, ConstantU32(state, value)); };
    const auto test = [&](spv::Op opcode, std::uint32_t lhs, std::uint32_t value) { return Binary(state, opcode, TypeBool(state), lhs, ConstantU32(state, value)); };
    const auto logical = [&](spv::Op opcode, std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, opcode, TypeBool(state), lhs, rhs); };
    const auto differ = [&](std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpINotEqual, TypeBool(state), lhs, rhs); };
    const auto pick = [&](std::uint32_t condition, std::uint32_t trueValue, std::uint32_t falseValue) { return Select(state, u32, condition, trueValue, falseValue); };
    struct Half {
        std::uint32_t bits = 0;
        std::uint32_t sign = 0;
        std::uint32_t nan = 0;
        std::uint32_t infinite = 0;
        std::uint32_t zero = 0;
        std::uint32_t value = 0;
    };
    const auto half = [&](std::uint32_t packed, std::uint32_t shift) {
        Half result;
        result.bits = op(spv::OpBitwiseAnd, op(spv::OpShiftRightLogical, packed, shift), 0xffffu);
        const auto magnitude = op(spv::OpBitwiseAnd, result.bits, 0x7fffu);
        result.sign = op(spv::OpShiftLeftLogical, op(spv::OpBitwiseAnd, result.bits, 0x8000u), 16u);
        result.nan = test(spv::OpUGreaterThan, magnitude, 0x7c00u);
        result.infinite = test(spv::OpIEqual, magnitude, 0x7c00u);
        result.zero = test(spv::OpIEqual, magnitude, 0u);
        const auto subnormal = Exact(state, spv::OpFMul, Unary(state, spv::OpConvertUToF, TypeF64(state), magnitude), ConstantF64(state, 0x3e70000000000000ull));
        const auto normal = ToF64(state, Join(state, {ConstantU32(state, 0u), op(spv::OpIAdd, op(spv::OpShiftLeftLogical, magnitude, 10u), 1008u << 20u)}));
        const auto unsignedBits = Split(state, FromF64(state, Select(state, TypeF64(state), test(spv::OpULessThan, magnitude, 0x400u), subnormal, normal)));
        result.value = ToF64(state, Join(state, {unsignedBits.low, Binary(state, spv::OpBitwiseOr, u32, unsignedBits.high, result.sign)}));
        return result;
    };
    const auto aLow = half(arg0, 0u);
    const auto bLow = half(arg1, 0u);
    const auto aHigh = half(arg0, 16u);
    const auto bHigh = half(arg1, 16u);

    const auto magnitudeC = op(spv::OpBitwiseAnd, arg2, 0x7fffffffu);
    const auto signC = op(spv::OpBitwiseAnd, arg2, 0x80000000u);
    const auto nanC = test(spv::OpUGreaterThan, magnitudeC, 0x7f800000u);
    const auto infiniteC = test(spv::OpIEqual, magnitudeC, 0x7f800000u);
    const auto flushedC = test(spv::OpULessThan, magnitudeC, 0x00800000u);
    const auto highC = pick(flushedC, ConstantU32(state, 0u), op(spv::OpIAdd, op(spv::OpShiftRightLogical, magnitudeC, 3u), 896u << 20u));
    const auto lowC = pick(flushedC, ConstantU32(state, 0u), op(spv::OpShiftLeftLogical, magnitudeC, 29u));
    const auto valueC = ToF64(state, Join(state, {lowC, Binary(state, spv::OpBitwiseOr, u32, highC, signC)}));

    const auto productLow = Exact(state, spv::OpFMul, aLow.value, bLow.value);
    const auto productHigh = Exact(state, spv::OpFMul, aHigh.value, bHigh.value);
    const auto upper = TwoSum(state, productHigh, valueC);
    const auto total = TwoSum(state, productLow, upper.high);
    const auto sum = Split(state, FromF64(state, AddRoundToOdd(state, total.high, AddRoundToOdd(state, total.low, upper.low))));
    const auto exponent = op(spv::OpBitwiseAnd, op(spv::OpShiftRightLogical, sum.high, 20u), 0x7ffu);
    const auto mantissa = Binary(state, spv::OpBitwiseOr, u32, op(spv::OpShiftLeftLogical, op(spv::OpBitwiseAnd, sum.high, 0x000fffffu), 3u), op(spv::OpShiftRightLogical, sum.low, 29u));
    const auto base = Binary(state, spv::OpIAdd, u32, op(spv::OpShiftLeftLogical, op(spv::OpISub, exponent, 896u), 23u), mantissa);
    const auto rest = op(spv::OpBitwiseAnd, sum.low, 0x1fffffffu);
    const auto tie = logical(spv::OpLogicalAnd, test(spv::OpIEqual, rest, 0x10000000u), test(spv::OpINotEqual, op(spv::OpBitwiseAnd, base, 1u), 0u));
    const auto roundUp = logical(spv::OpLogicalOr, test(spv::OpUGreaterThan, rest, 0x10000000u), tie);
    auto result = Binary(state, spv::OpBitwiseOr, u32, op(spv::OpBitwiseAnd, sum.high, 0x80000000u), Binary(state, spv::OpIAdd, u32, base, pick(roundUp, ConstantU32(state, 1u), ConstantU32(state, 0u))));

    const auto signLow = Binary(state, spv::OpBitwiseXor, u32, aLow.sign, bLow.sign);
    const auto signHigh = Binary(state, spv::OpBitwiseXor, u32, aHigh.sign, bHigh.sign);
    const auto zeroSign = Binary(state, spv::OpBitwiseAnd, u32, Binary(state, spv::OpBitwiseAnd, u32, signLow, signHigh), signC);
    const auto zero = test(spv::OpIEqual, Binary(state, spv::OpBitwiseOr, u32, op(spv::OpBitwiseAnd, sum.high, 0x7fffffffu), sum.low), 0u);
    result = pick(zero, zeroSign, result);

    const auto notZero = [&](const Half& value) { return Unary(state, spv::OpLogicalNot, TypeBool(state), value.zero); };
    const auto infiniteProduct = [&](const Half& lhs, const Half& rhs) {
        return logical(spv::OpLogicalOr, logical(spv::OpLogicalAnd, lhs.infinite, notZero(rhs)), logical(spv::OpLogicalAnd, rhs.infinite, notZero(lhs)));
    };
    const auto invalidProduct = [&](const Half& lhs, const Half& rhs) {
        return logical(spv::OpLogicalOr, logical(spv::OpLogicalAnd, lhs.infinite, rhs.zero), logical(spv::OpLogicalAnd, rhs.infinite, lhs.zero));
    };
    const auto infiniteLow = infiniteProduct(aLow, bLow);
    const auto infiniteHigh = infiniteProduct(aHigh, bHigh);
    auto invalid = logical(spv::OpLogicalOr, invalidProduct(aLow, bLow), invalidProduct(aHigh, bHigh));
    invalid = logical(spv::OpLogicalOr, invalid, logical(spv::OpLogicalAnd, logical(spv::OpLogicalAnd, infiniteLow, infiniteHigh), differ(signLow, signHigh)));
    invalid = logical(spv::OpLogicalOr, invalid, logical(spv::OpLogicalAnd, logical(spv::OpLogicalAnd, infiniteLow, infiniteC), differ(signLow, signC)));
    invalid = logical(spv::OpLogicalOr, invalid, logical(spv::OpLogicalAnd, logical(spv::OpLogicalAnd, infiniteHigh, infiniteC), differ(signHigh, signC)));
    const auto infinite = logical(spv::OpLogicalOr, logical(spv::OpLogicalOr, infiniteLow, infiniteHigh), infiniteC);
    const auto infiniteSign = pick(infiniteLow, signLow, pick(infiniteHigh, signHigh, signC));
    result = pick(infinite, op(spv::OpBitwiseOr, infiniteSign, 0x7f800000u), result);
    result = pick(invalid, ConstantU32(state, 0xffc00000u), result);

    const auto quietHalf = [&](const Half& value) {
        return Binary(state, spv::OpBitwiseOr, u32, op(spv::OpBitwiseOr, value.sign, 0x7fc00000u), op(spv::OpShiftLeftLogical, op(spv::OpBitwiseAnd, value.bits, 0x3ffu), 13u));
    };
    result = pick(nanC, op(spv::OpBitwiseOr, arg2, 0x00400000u), result);
    result = pick(bHigh.nan, quietHalf(bHigh), result);
    result = pick(aHigh.nan, quietHalf(aHigh), result);
    result = pick(bLow.nan, quietHalf(bLow), result);
    return pick(aLow.nan, quietHalf(aLow), result);
}


std::uint32_t ExactF32(SpirvEmitterState& state, std::uint32_t opcode, std::uint32_t lhs, std::uint32_t rhs) {
    const auto result = Binary(state, opcode, TypeF32(state), lhs, rhs);
    state.module.AddAnnotation(spv::OpDecorate, result, spv::DecorationNoContraction);
    return result;
}

std::array<std::uint32_t, 2> TwoSumF32(SpirvEmitterState& state, std::uint32_t lhs, std::uint32_t rhs) {
    const auto sum = ExactF32(state, spv::OpFAdd, lhs, rhs);
    const auto rhsPart = ExactF32(state, spv::OpFSub, sum, lhs);
    const auto lhsPart = ExactF32(state, spv::OpFSub, sum, rhsPart);
    return {sum, ExactF32(state, spv::OpFAdd, ExactF32(state, spv::OpFSub, lhs, lhsPart), ExactF32(state, spv::OpFSub, rhs, rhsPart))};
}

std::uint32_t Dot2F32F16Fast(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2, std::uint32_t& fast) {
    const auto u32 = TypeU32(state);
    const auto f32 = TypeF32(state);
    const auto boolean = TypeBool(state);
    const auto op = [&](spv::Op opcode, std::uint32_t lhs, std::uint32_t value) { return Binary(state, opcode, u32, lhs, ConstantU32(state, value)); };
    const auto test = [&](spv::Op opcode, std::uint32_t lhs, std::uint32_t value) { return Binary(state, opcode, boolean, lhs, ConstantU32(state, value)); };
    const auto all = [&](std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpLogicalAnd, boolean, lhs, rhs); };
    const auto half = [&](std::uint32_t packed, std::uint32_t shift, std::uint32_t& finite) {
        const auto bits = op(spv::OpBitwiseAnd, op(spv::OpShiftRightLogical, packed, shift), 0xffffu);
        const auto magnitude = op(spv::OpBitwiseAnd, bits, 0x7fffu);
        const auto sign = op(spv::OpShiftLeftLogical, op(spv::OpBitwiseAnd, bits, 0x8000u), 16u);
        const auto normal = op(spv::OpIAdd, op(spv::OpShiftLeftLogical, magnitude, 13u), 112u << 23u);
        const auto subnormal = Unary(state, spv::OpBitcast, u32, ExactF32(state, spv::OpFMul, Unary(state, spv::OpConvertUToF, f32, magnitude), ConstantF32(state, 0x33800000u)));
        const auto unsignedBits = Select(state, u32, test(spv::OpULessThan, magnitude, 0x400u), subnormal, normal);
        finite = all(finite, test(spv::OpULessThan, magnitude, 0x7c00u));
        return Unary(state, spv::OpBitcast, f32, Binary(state, spv::OpBitwiseOr, u32, unsignedBits, sign));
    };
    const auto magnitudeC = op(spv::OpBitwiseAnd, arg2, 0x7fffffffu);
    const auto flushedC = test(spv::OpULessThan, magnitudeC, 0x00800000u);
    fast = all(test(spv::OpULessThan, magnitudeC, 0x7f800000u), Binary(state, spv::OpLogicalOr, boolean, flushedC, test(spv::OpUGreaterThanEqual, magnitudeC, 0x0d800000u)));
    const auto valueC = Unary(state, spv::OpBitcast, f32, Select(state, u32, flushedC, op(spv::OpBitwiseAnd, arg2, 0x80000000u), arg2));
    const auto productLow = ExactF32(state, spv::OpFMul, half(arg0, 0u, fast), half(arg1, 0u, fast));
    const auto productHigh = ExactF32(state, spv::OpFMul, half(arg0, 16u, fast), half(arg1, 16u, fast));
    const auto upper = TwoSumF32(state, productHigh, valueC);
    const auto total = TwoSumF32(state, productLow, upper[0]);
    const auto errors = TwoSumF32(state, total[1], upper[1]);
    const auto nearestBits = Unary(state, spv::OpBitcast, u32, errors[0]);
    const auto errorBits = Unary(state, spv::OpBitcast, u32, errors[1]);
    const auto inexact = test(spv::OpINotEqual, op(spv::OpBitwiseAnd, errorBits, 0x7fffffffu), 0u);
    const auto even = test(spv::OpIEqual, op(spv::OpBitwiseAnd, nearestBits, 1u), 0u);
    const auto sameSign = test(spv::OpIEqual, op(spv::OpBitwiseAnd, Binary(state, spv::OpBitwiseXor, u32, nearestBits, errorBits), 0x80000000u), 0u);
    const auto odd = Binary(state, spv::OpIAdd, u32, nearestBits, Select(state, u32, sameSign, ConstantU32(state, 1u), ConstantU32(state, 0xffffffffu)));
    const auto roundedToOdd = Unary(state, spv::OpBitcast, f32, Select(state, u32, all(inexact, even), odd, nearestBits));
    const auto result = Unary(state, spv::OpBitcast, u32, ExactF32(state, spv::OpFAdd, total[0], roundedToOdd));
    const auto magnitude = op(spv::OpBitwiseAnd, result, 0x7fffffffu);
    fast = all(fast, all(test(spv::OpUGreaterThanEqual, magnitude, 0x0d800000u), test(spv::OpULessThan, magnitude, 0x7f000000u)));
    return result;
}

}

void DefineIntegerFloat64Functions(SpirvEmitterState& state) {
    if (state.requirements.float64Rounded) {
        const IntegerFloat64 rounded(state);
        const auto roundedType = TypeU64(state);
        for (const IrBlock* block : state.program.BlockOrder()) {
            for (const IrValue* inst : block->Instructions()) {
                if (inst->Opcode() == IrOpcode::FPFmaRound64) {
                    const std::uint32_t mode = inst->Argument(3u)->ImmediateU32();
                    std::uint32_t& fused = state.roundedFmaF64Functions.at(mode);
                    if (fused != 0u) continue;
                    const std::string fusedName = "f64_fma_round_" + std::to_string(mode & 3u) + ((mode & 4u) != 0u ? "_flush" : "");
                    fused = DefineIntegerFunction(state, fusedName.c_str(), roundedType, [&](std::uint32_t lhs, std::uint32_t rhs, std::uint32_t addend) { return rounded.Fma(lhs, rhs, addend, mode & 3u, (mode & 4u) != 0u); }, roundedType, roundedType, roundedType);
                    continue;
                }
                if (inst->Opcode() == IrOpcode::FPFmaScaleRound64) {
                    const std::uint32_t mode = inst->Argument(4u)->ImmediateU32();
                    std::uint32_t& scaled = state.roundedFmaScaleF64Functions.at(mode);
                    if (scaled != 0u) continue;
                    const std::string scaledName = "f64_fma_scale_round_" + std::to_string(mode & 3u) + ((mode & 4u) != 0u ? "_flush" : "");
                    scaled = DefineIntegerFunction(state, scaledName.c_str(), roundedType, [&](std::uint32_t lhs, std::uint32_t rhs, std::uint32_t addend, std::uint32_t scale) { return rounded.Fma(lhs, rhs, addend, mode & 3u, (mode & 4u) != 0u, scale); }, roundedType, roundedType, roundedType, TypeU32(state));
                    continue;
                }
                const bool add = inst->Opcode() == IrOpcode::FPAddRound64;
                if (!add && inst->Opcode() != IrOpcode::FPMulRound64) continue;
                const std::uint32_t rounding = inst->Argument(2u)->ImmediateU32();
                std::uint32_t& function = (add ? state.roundedAddF64Functions : state.roundedMulF64Functions).at(rounding);
                if (function != 0u) continue;
                const std::string name = std::string(add ? "f64_add_round_" : "f64_mul_round_") + std::to_string(rounding);
                function = DefineIntegerFunction(state, name.c_str(), roundedType, [&](std::uint32_t lhs, std::uint32_t rhs) { return add ? rounded.Add(lhs, rhs, rounding) : rounded.Mul(lhs, rhs, rounding); }, roundedType, roundedType);
            }
        }
    }
    if (!state.integerFloat64) return;
    const auto uses = [&](IrOpcode opcode) {
        for (const IrBlock* block : state.program.BlockOrder()) {
            for (const IrValue* inst : block->Instructions()) {
                if (inst->Opcode() == opcode) return true;
            }
        }
        return false;
    };
    const IntegerFloat64 integer(state);
    const auto pairType = TypeU64(state);
    if (uses(IrOpcode::FPAdd64)) state.integerAddF64Function = DefineIntegerFunction(state, "f64_add_integer", pairType, [&](std::uint32_t lhs, std::uint32_t rhs) { return integer.Add(lhs, rhs); }, pairType, pairType);
    if (uses(IrOpcode::FPMul64)) state.integerMulF64Function = DefineIntegerFunction(state, "f64_mul_integer", pairType, [&](std::uint32_t lhs, std::uint32_t rhs) { return integer.Mul(lhs, rhs); }, pairType, pairType);
    if (uses(IrOpcode::ConvertF64F32)) state.integerF64FromF32Function = DefineIntegerFunction(state, "f64_from_f32_integer", pairType, [&](std::uint32_t value) { return integer.FromF32(value); }, TypeF32(state));
    if (uses(IrOpcode::ConvertF32F64)) state.integerF32FromF64Function = DefineIntegerFunction(state, "f32_from_f64_integer", TypeU32(state), [&](std::uint32_t value) { return integer.ToF32(value); }, pairType);
}

void DefineDot2F32F16Function(SpirvEmitterState& state) {
    bool used = false;
    for (const IrBlock* block : state.program.BlockOrder()) {
        for (const IrValue* inst : block->Instructions()) used = used || inst->Opcode() == IrOpcode::FPDot2F32F16;
    }
    if (!used) return;
    const auto u32 = TypeU32(state);
    state.dot2F32F16Function = state.module.AllocateId();
    state.module.AddName(state.dot2F32F16Function, "dot2_f32_f16_exact");
    state.module.AddFunction(spv::OpFunction, u32, state.dot2F32F16Function, spv::FunctionControlDontInlineMask, state.module.Type(spv::OpTypeFunction, u32, u32, u32, u32));
    std::array<std::uint32_t, 3> parameters{};
    for (auto& parameter : parameters) {
        parameter = state.module.AllocateId();
        state.module.AddFunction(spv::OpFunctionParameter, u32, parameter);
    }
    EmitLabel(state, state.module.AllocateId());
    state.module.AddFunction(spv::OpReturnValue, Dot2F32F16Exact(state, parameters[0], parameters[1], parameters[2]));
    state.module.AddFunction(spv::OpFunctionEnd);
}

std::uint32_t EmitFPDot2F32F16(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2) {
    if (state.dot2F32F16Function == 0u) FailEmit("v_dot2_f32_f16 function was not defined before function emission");
    std::uint32_t fast = 0;
    const auto fastResult = Dot2F32F16Fast(state, arg0, arg1, arg2, fast);
    return EmitValueOrDefaultIfCondition(state, Unary(state, spv::OpLogicalNot, TypeBool(state), fast), TypeU32(state), fastResult, [&] {
        const auto result = state.module.AllocateId();
        state.module.AddFunction(spv::OpFunctionCall, TypeU32(state), result, state.dot2F32F16Function, arg0, arg1, arg2);
        return result;
    });
}

namespace {

std::uint32_t InterpolateFast(SpirvEmitterState& state, std::uint32_t delta, std::uint32_t coordinate, std::uint32_t base, bool halfResult, std::uint32_t mode, std::uint32_t& fast) {
    const auto u32 = TypeU32(state);
    const auto f32 = TypeF32(state);
    const auto boolean = TypeBool(state);
    const bool flush32 = (mode & InterpolationFlush32) != 0u;
    const bool flush16 = (mode & InterpolationFlush16) != 0u;
    delta = FlushDenormal32(state, delta, flush16, 0x38800000u);
    coordinate = FlushDenormal32(state, coordinate, flush32, 0x00800000u);
    base = halfResult ? FlushDenormal32(state, base, flush32, 0x00800000u) : FlushDenormal32(state, base, flush16, 0x38800000u);
    const auto op = [&](spv::Op opcode, std::uint32_t lhs, std::uint32_t value) { return Binary(state, opcode, u32, lhs, ConstantU32(state, value)); };
    const auto test = [&](spv::Op opcode, std::uint32_t lhs, std::uint32_t value) { return Binary(state, opcode, boolean, lhs, ConstantU32(state, value)); };
    const auto all = [&](std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpLogicalAnd, boolean, lhs, rhs); };
    const auto any = [&](std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpLogicalOr, boolean, lhs, rhs); };
    const auto bits = [&](std::uint32_t value) { return Unary(state, spv::OpBitcast, u32, value); };
    const auto zero = [&](std::uint32_t value) { return test(spv::OpIEqual, op(spv::OpBitwiseAnd, bits(value), 0x7fffffffu), 0u); };
    const auto exponent = [&](std::uint32_t value) { return op(spv::OpBitwiseAnd, op(spv::OpShiftRightLogical, bits(value), 23u), 0xffu); };
    const auto within = [&](std::uint32_t field, std::uint32_t lowest, std::uint32_t highest) { return test(spv::OpULessThanEqual, op(spv::OpISub, field, lowest), highest - lowest); };
    const auto zeroDelta = zero(delta);
    const auto zeroCoordinate = zero(coordinate);
    const auto exponentDelta = exponent(delta);
    const auto exponentCoordinate = exponent(coordinate);
    fast = all(any(zeroDelta, within(exponentDelta, 24u, 241u)), any(zeroCoordinate, within(exponentCoordinate, 24u, 241u)));
    const auto zeroBase = zero(base);
    fast = all(fast, any(zeroBase, within(exponent(base), 24u, 251u)));
    fast = all(fast, any(any(zeroDelta, zeroCoordinate), within(Binary(state, spv::OpIAdd, u32, exponentDelta, exponentCoordinate), 174u, 377u)));
    const auto split = [&](std::uint32_t value) {
        const auto spread = ExactF32(state, spv::OpFMul, value, ConstantF32(state, 0x45800800u));
        const auto high = ExactF32(state, spv::OpFSub, spread, ExactF32(state, spv::OpFSub, spread, value));
        return std::array{high, ExactF32(state, spv::OpFSub, value, high)};
    };
    const auto splitDelta = split(delta);
    const auto splitCoordinate = split(coordinate);
    const auto product = ExactF32(state, spv::OpFMul, delta, coordinate);
    auto productError = ExactF32(state, spv::OpFSub, ExactF32(state, spv::OpFMul, splitDelta[0], splitCoordinate[0]), product);
    productError = ExactF32(state, spv::OpFAdd, productError, ExactF32(state, spv::OpFMul, splitDelta[0], splitCoordinate[1]));
    productError = ExactF32(state, spv::OpFAdd, productError, ExactF32(state, spv::OpFMul, splitDelta[1], splitCoordinate[0]));
    productError = ExactF32(state, spv::OpFAdd, productError, ExactF32(state, spv::OpFMul, splitDelta[1], splitCoordinate[1]));
    const auto upper = TwoSumF32(state, base, product);
    const auto lower = TwoSumF32(state, upper[1], productError);
    const auto nearestBits = bits(lower[0]);
    const auto errorBits = bits(lower[1]);
    const auto inexact = test(spv::OpINotEqual, op(spv::OpBitwiseAnd, errorBits, 0x7fffffffu), 0u);
    const auto even = test(spv::OpIEqual, op(spv::OpBitwiseAnd, nearestBits, 1u), 0u);
    const auto sameSign = test(spv::OpIEqual, op(spv::OpBitwiseAnd, Binary(state, spv::OpBitwiseXor, u32, nearestBits, errorBits), 0x80000000u), 0u);
    const auto odd = Binary(state, spv::OpIAdd, u32, nearestBits, Select(state, u32, sameSign, ConstantU32(state, 1u), ConstantU32(state, 0xffffffffu)));
    const auto roundedToOdd = Unary(state, spv::OpBitcast, f32, Select(state, u32, all(inexact, even), odd, nearestBits));
    const auto total = TwoSumF32(state, upper[0], roundedToOdd);
    const auto signs = Binary(state, spv::OpBitwiseAnd, u32, Binary(state, spv::OpBitwiseXor, u32, bits(delta), bits(coordinate)), bits(base));
    const auto zeroSign = Select(state, u32, all(any(zeroDelta, zeroCoordinate), zeroBase), op(spv::OpBitwiseAnd, signs, 0x80000000u), ConstantU32(state, 0u));
    const auto roundedBits = bits(total[0]);
    const auto resultBits = Select(state, u32, test(spv::OpIEqual, op(spv::OpBitwiseAnd, roundedBits, 0x7fffffffu), 0u), zeroSign, roundedBits);
    if (!halfResult) return Unary(state, spv::OpBitcast, f32, resultBits);
    const auto magnitude = op(spv::OpBitwiseAnd, resultBits, 0x7fffffffu);
    const auto magnitudeValue = Unary(state, spv::OpBitcast, f32, magnitude);
    const auto shifted = ExactF32(state, spv::OpFSub, ExactF32(state, spv::OpFAdd, magnitudeValue, ConstantF32(state, 0x3f400000u)), ConstantF32(state, 0x3f400000u));
    const auto rest = bits(ExactF32(state, spv::OpFSub, magnitudeValue, shifted));
    const auto subnormal = test(spv::OpULessThan, magnitude, 0x38800000u);
    const auto normalMidpoint = test(spv::OpIEqual, op(spv::OpBitwiseAnd, resultBits, 0x1fffu), 0x1000u);
    const auto subnormalMidpoint = test(spv::OpIEqual, op(spv::OpBitwiseAnd, rest, 0x7fffffffu), 0x33000000u);
    const auto midpoint = Select(state, boolean, subnormal, subnormalMidpoint, normalMidpoint);
    const auto exact = all(Unary(state, spv::OpLogicalNot, boolean, inexact), test(spv::OpIEqual, op(spv::OpBitwiseAnd, bits(total[1]), 0x7fffffffu), 0u));
    fast = all(fast, all(test(spv::OpULessThan, magnitude, 0x477ff000u), any(Unary(state, spv::OpLogicalNot, boolean, midpoint), exact)));
    const auto increment = Binary(state, spv::OpIAdd, u32, op(spv::OpBitwiseAnd, op(spv::OpShiftRightLogical, resultBits, 13u), 1u), ConstantU32(state, 0x0fffu));
    const auto normal = op(spv::OpBitwiseAnd, Binary(state, spv::OpIAdd, u32, resultBits, increment), 0xffffe000u);
    auto small = bits(shifted);
    if ((mode & InterpolationFlushResult16) != 0u) small = Select(state, u32, test(spv::OpULessThan, small, 0x38800000u), ConstantU32(state, 0u), small);
    small = Binary(state, spv::OpBitwiseOr, u32, op(spv::OpBitwiseAnd, resultBits, 0x80000000u), small);
    return Unary(state, spv::OpBitcast, f32, Select(state, u32, subnormal, small, normal));
}

template<typename TBody>
std::uint32_t InterpolateHelper(SpirvEmitterState& state, std::map<std::pair<bool, std::uint32_t>, std::uint32_t>& functions, bool halfResult, std::uint32_t mode, const char* suffix, std::uint32_t control, TBody&& body) {
    const auto key = std::make_pair(halfResult, mode);
    if (const auto found = functions.find(key); found != functions.end()) return found->second;
    const auto f32 = TypeF32(state);
    const auto id = state.module.AllocateId();
    struct Restore {
        SpirvEmitterState& state;
        std::uint32_t label;
        ~Restore() {
            state.module.EndHelperFunction();
            state.currentLabel = label;
        }
    };
    state.module.BeginHelperFunction();
    const Restore restore{state, state.currentLabel};
    state.module.AddName(id, std::string(halfResult ? "interpolate_f16_mode_" : "interpolate_f32_mode_") + std::to_string(mode) + suffix);
    state.module.AddFunction(spv::OpFunction, f32, id, control, state.module.Type(spv::OpTypeFunction, f32, f32, f32, f32));
    std::array<std::uint32_t, 3> parameters{};
    for (auto& parameter : parameters) {
        parameter = state.module.AllocateId();
        state.module.AddFunction(spv::OpFunctionParameter, f32, parameter);
    }
    EmitLabel(state, state.module.AllocateId());
    state.module.AddFunction(spv::OpReturnValue, body(parameters));
    state.module.AddFunction(spv::OpFunctionEnd);
    functions.emplace(key, id);
    return id;
}

std::uint32_t InterpolateFunction(SpirvEmitterState& state, bool halfResult, std::uint32_t mode) {
    return InterpolateHelper(state, state.interpolateFunctions, halfResult, mode, "", spv::FunctionControlDontInlineMask, [&](const std::array<std::uint32_t, 3>& parameters) {
        return (state.integerInterpolation ? InterpolateInteger : Interpolate)(state, parameters[0], parameters[1], parameters[2], halfResult, mode);
    });
}

std::uint32_t FastInterpolateFunction(SpirvEmitterState& state, bool halfResult, std::uint32_t mode) {
    const auto exact = InterpolateFunction(state, halfResult, mode);
    return InterpolateHelper(state, state.fastInterpolateFunctions, halfResult, mode, "_fast", spv::FunctionControlMaskNone, [&](const std::array<std::uint32_t, 3>& parameters) {
        std::uint32_t fast = 0;
        const auto fastResult = InterpolateFast(state, parameters[0], parameters[1], parameters[2], halfResult, mode, fast);
        return EmitValueOrDefaultIfCondition(state, Unary(state, spv::OpLogicalNot, TypeBool(state), fast), TypeF32(state), fastResult, [&] {
            const auto result = state.module.AllocateId();
            state.module.AddFunction(spv::OpFunctionCall, TypeF32(state), result, exact, parameters[0], parameters[1], parameters[2]);
            return result;
        });
    });
}

std::uint32_t CallInterpolate(SpirvEmitterState& state, std::uint32_t delta, std::uint32_t coordinate, std::uint32_t base, bool halfResult, std::uint32_t mode) {
    const bool directed = ((mode >> (halfResult ? InterpolationRound16Shift : InterpolationRound32Shift)) & 3u) != 0u;
    const auto function = directed ? InterpolateFunction(state, halfResult, mode) : FastInterpolateFunction(state, halfResult, mode);
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionCall, TypeF32(state), result, function, delta, coordinate, base);
    return result;
}

}

std::uint32_t EmitFPInterpolateF32(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2, const IrValue* mode) {
    return CallInterpolate(state, arg0, arg1, arg2, false, mode->ImmediateU32());
}

std::uint32_t EmitFPInterpolateF16(SpirvEmitterState& state, std::uint32_t arg0, std::uint32_t arg1, std::uint32_t arg2, const IrValue* mode) {
    return CallInterpolate(state, arg0, arg1, arg2, true, mode->ImmediateU32());
}

std::uint32_t EmitConvertF32F64(SpirvEmitterState& state, std::uint32_t arg0) {
    const auto converted = state.integerFloat64 ? CallIntegerFunction(state, state.integerF32FromF64Function, TypeU32(state), arg0) : Unary(state, spv::OpBitcast, TypeU32(state), Unary(state, spv::OpFConvert, TypeF32(state), ToF64(state, arg0)));
    const auto cls = Classify(state, arg0);
    const auto sign = Binary(state, spv::OpBitwiseAnd, TypeU32(state), cls.bits.high, ConstantU32(state, 0x80000000u));
    const auto payloadHigh = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), cls.bits.high, ConstantU32(state, 0x000fffffu)), ConstantU32(state, 3u));
    const auto payloadLow = Binary(state, spv::OpShiftRightLogical, TypeU32(state), cls.bits.low, ConstantU32(state, 29u));
    const auto nan = Binary(state, spv::OpBitwiseOr, TypeU32(state), Binary(state, spv::OpBitwiseOr, TypeU32(state), sign, ConstantU32(state, 0x7fc00000u)), Binary(state, spv::OpBitwiseOr, TypeU32(state), payloadHigh, payloadLow));
    return Unary(state, spv::OpBitcast, TypeF32(state), Select(state, TypeU32(state), cls.nan, nan, converted));
}

std::uint32_t EmitConvertF64F32(SpirvEmitterState& state, std::uint32_t arg0) {
    const auto converted = Split(state, state.integerFloat64 ? CallIntegerFunction(state, state.integerF64FromF32Function, TypeU64(state), arg0) : FromF64(state, Unary(state, spv::OpFConvert, TypeF64(state), arg0)));
    const auto bits = Unary(state, spv::OpBitcast, TypeU32(state), arg0);
    const auto nan = Binary(state, spv::OpUGreaterThan, TypeBool(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), bits, ConstantU32(state, 0x7fffffffu)), ConstantU32(state, 0x7f800000u));
    const auto sign = Binary(state, spv::OpBitwiseAnd, TypeU32(state), bits, ConstantU32(state, 0x80000000u));
    const auto mantissa = Binary(state, spv::OpBitwiseAnd, TypeU32(state), bits, ConstantU32(state, 0x007fffffu));
    const auto high = Binary(state, spv::OpBitwiseOr, TypeU32(state), Binary(state, spv::OpBitwiseOr, TypeU32(state), sign, ConstantU32(state, 0x7ff80000u)), Binary(state, spv::OpShiftRightLogical, TypeU32(state), mantissa, ConstantU32(state, 3u)));
    const auto low = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), mantissa, ConstantU32(state, 29u));
    return Join(state, SelectBits(state, nan, {low, high}, converted));
}

std::uint32_t EmitConvertF64S32(SpirvEmitterState& state, std::uint32_t arg0) {
    return FromF64(state, Unary(state, spv::OpConvertSToF, TypeF64(state), Unary(state, spv::OpBitcast, TypeI32(state), arg0)));
}

std::uint32_t EmitConvertF64U32(SpirvEmitterState& state, const IrValue& inst, std::uint32_t arg0) {
    if (!SignExtendedU32(*inst.Argument(0))) return FromF64(state, Unary(state, spv::OpConvertUToF, TypeF64(state), arg0));
    const auto signedValue = Unary(state, spv::OpBitcast, TypeI32(state), arg0);
    const auto converted = Unary(state, spv::OpConvertSToF, TypeF64(state), signedValue);
    const auto negative = Binary(state, spv::OpSLessThan, TypeBool(state), signedValue, ConstantI32(state, 0));
    const auto adjusted = Exact(state, spv::OpFAdd, converted, ConstantF64(state, 0x41f0000000000000ull));
    return FromF64(state, Select(state, TypeF64(state), negative, adjusted, converted));
}

std::uint32_t EmitConvertS32F64(SpirvEmitterState& state, std::uint32_t arg0) {
    const auto value = ToF64(state, arg0);
    const auto low = Binary(state, spv::OpFOrdLessThanEqual, TypeBool(state), value, ConstantF64(state, 0xc1e0000000000000ull));
    const auto high = Binary(state, spv::OpFOrdGreaterThanEqual, TypeBool(state), value, ConstantF64(state, 0x41e0000000000000ull));
    const auto ordered = Binary(state, spv::OpFOrdEqual, TypeBool(state), value, value);
    const auto safe = Select(state, TypeF64(state), ordered, value, ConstantF64(state, 0u));
    const auto clamped = Trunc(state, FromF64(state, Select(state, TypeF64(state), Binary(state, spv::OpLogicalOr, TypeBool(state), low, high), ConstantF64(state, 0u), safe)));
    const auto converted = Unary(state, spv::OpBitcast, TypeU32(state), Unary(state, spv::OpConvertFToS, TypeI32(state), clamped));
    const auto saturated = Select(state, TypeU32(state), high, ConstantU32(state, 0x7fffffffu), converted);
    return Select(state, TypeU32(state), low, ConstantU32(state, 0x80000000u), saturated);
}

std::uint32_t EmitConvertU32F64(SpirvEmitterState& state, std::uint32_t arg0) {
    const auto value = ToF64(state, arg0);
    const auto low = Binary(state, spv::OpFUnordLessThanEqual, TypeBool(state), value, ConstantF64(state, 0u));
    const auto high = Binary(state, spv::OpFOrdGreaterThanEqual, TypeBool(state), value, ConstantF64(state, 0x41f0000000000000ull));
    const auto clamped = Trunc(state, FromF64(state, Select(state, TypeF64(state), Binary(state, spv::OpLogicalOr, TypeBool(state), low, high), ConstantF64(state, 0u), value)));
    const auto converted = Unary(state, spv::OpConvertFToU, TypeU32(state), clamped);
    const auto saturated = Select(state, TypeU32(state), high, ConstantU32(state, 0xffffffffu), converted);
    return Select(state, TypeU32(state), low, ConstantU32(state, 0u), saturated);
}

}
