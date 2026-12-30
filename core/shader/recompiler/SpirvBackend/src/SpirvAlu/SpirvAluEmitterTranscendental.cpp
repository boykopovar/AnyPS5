// Copyright (c) 2026 Advanced Micro Devices, Inc.
// SPDX-License-Identifier: MIT
// Derived from ROCm/rocm-systems emulation/rocjitsu/lib/util/include/util/amdgpu_exp.h, amdgpu_log.h and amdgpu_trig.h@e7e27921f93b5db7ac038d15fb966d3cbdee1c8d

#include "SpirvBackend/SpirvEmitterHelpers.hpp"
#include "SpirvBackend/SpirvEmitterInstructions.hpp"
#include "IntermediateRepresentation/IrBlock.hpp"
#include "IntermediateRepresentation/IrValue.hpp"
#include <spirv/unified1/GLSL.std.450.h>
#include <spirv/unified1/spirv.hpp>
#include <array>
#include <cstdint>
#include <span>

namespace ShaderRecompiler {
namespace {

constexpr std::array<std::array<std::uint32_t, 4>, 32> ExpRows{{
    {268435456u, 5814541u, 8060268u, 29u}, {274313427u, 5941862u, 8236765u, 29u}, {280320109u, 6071972u, 8417127u, 30u}, {286458319u, 6204931u, 8601438u, 31u},
    {292730941u, 6340801u, 8789785u, 31u}, {299140913u, 6479647u, 8982256u, 32u}, {305691246u, 6621533u, 9178942u, 33u}, {312385013u, 6766525u, 9379934u, 33u},
    {319225354u, 6914693u, 9585328u, 34u}, {326215479u, 7066105u, 9795219u, 35u}, {333358667u, 7220833u, 10009707u, 36u}, {340658273u, 7378948u, 10228891u, 36u},
    {348117717u, 7540526u, 10452874u, 37u}, {355740503u, 7705642u, 10681762u, 38u}, {363530205u, 7874374u, 10915663u, 39u}, {371490480u, 8046800u, 11154685u, 40u},
    {379625062u, 8223002u, 11398940u, 41u}, {387937769u, 8403062u, 11648545u, 42u}, {396432501u, 8587066u, 11903614u, 42u}, {405113242u, 8775098u, 12164270u, 43u},
    {413984066u, 8967247u, 12430633u, 44u}, {423049137u, 9163605u, 12702828u, 45u}, {432312707u, 9364261u, 12980984u, 46u}, {441779122u, 9569312u, 13265230u, 47u},
    {451452826u, 9778853u, 13555701u, 48u}, {461338356u, 9992982u, 13852532u, 49u}, {471440350u, 10211799u, 14155863u, 50u}, {481763549u, 10435409u, 14465836u, 52u},
    {492312797u, 10663914u, 14782597u, 53u}, {503093043u, 10897424u, 15106293u, 54u}, {514109347u, 11136046u, 15437078u, 55u}, {525366876u, 11379894u, 15775106u, 56u},
}};

constexpr std::array<std::array<std::uint32_t, 4>, 33> LogRows{{
    {15u, 12102179u, 12095174u, 1925858u}, {47667825u, 11735468u, 11378345u, 1799053u}, {93912517u, 11390291u, 10714741u, 1610016u}, {138816594u, 11064855u, 10111507u, 1477533u},
    {182455591u, 10757500u, 9557803u, 1359325u}, {224898847u, 10466758u, 9048378u, 1253542u}, {266210154u, 10191316u, 8578611u, 1158417u}, {306448312u, 9930003u, 8144494u, 1072666u},
    {345667679u, 9681753u, 7742500u, 995087u}, {383918558u, 9445614u, 7369567u, 924970u}, {421247645u, 9220718u, 7022931u, 861214u}, {457698312u, 9006284u, 6700175u, 803096u},
    {493310964u, 8801596u, 6399165u, 750066u}, {528123258u, 8606005u, 6118007u, 701755u}, {562170399u, 8418918u, 5854955u, 657310u}, {595485263u, 8239793u, 5608532u, 616715u},
    {628098719u, 8068131u, 5377341u, 579376u}, {660039693u, 7903475u, 5160150u, 544955u}, {691335339u, 7745406u, 4955875u, 513361u}, {722011229u, 7593536u, 4763477u, 484038u},
    {752091435u, 7447506u, 4582059u, 456830u}, {781598650u, 7306987u, 4410807u, 431594u}, {810554297u, 7171673u, 4248984u, 408222u}, {838978616u, 7041279u, 4095937u, 386761u},
    {866890752u, 6915542u, 3950988u, 366593u}, {894308853u, 6794217u, 3813578u, 347636u}, {921250083u, 6677075u, 3683220u, 330396u}, {947730761u, 6563905u, 3559471u, 313859u},
    {973766367u, 6454506u, 3441820u, 298469u}, {999371610u, 6348694u, 3329908u, 284397u}, {1024560488u, 6246298u, 3223482u, 270890u}, {1049346329u, 6147160u, 3121894u, 258238u},
    {47667912u, 11735350u, 11363743u, 1719989u},
}};

constexpr std::array<std::array<std::uint32_t, 4>, 32> TrigRows{{
    {0u, 3294200u, 0u, static_cast<std::uint32_t>(-1322)}, {3292874u, 3290232u, static_cast<std::uint32_t>(-3968), static_cast<std::uint32_t>(-1320)},
    {6577818u, 3278340u, static_cast<std::uint32_t>(-7928), static_cast<std::uint32_t>(-1312)}, {9846914u, 3258548u, static_cast<std::uint32_t>(-11864), static_cast<std::uint32_t>(-1304)},
    {13092288u, 3230908u, static_cast<std::uint32_t>(-15778), static_cast<std::uint32_t>(-1290)}, {16306122u, 3195480u, static_cast<std::uint32_t>(-19650), static_cast<std::uint32_t>(-1274)},
    {19480674u, 3152356u, static_cast<std::uint32_t>(-23476), static_cast<std::uint32_t>(-1256)}, {22608294u, 3101636u, static_cast<std::uint32_t>(-27246), static_cast<std::uint32_t>(-1234)},
    {25681450u, 3043444u, static_cast<std::uint32_t>(-30948), static_cast<std::uint32_t>(-1210)}, {28692736u, 2977924u, static_cast<std::uint32_t>(-34576), static_cast<std::uint32_t>(-1182)},
    {31634898u, 2905224u, static_cast<std::uint32_t>(-38122), static_cast<std::uint32_t>(-1152)}, {34500850u, 2825532u, static_cast<std::uint32_t>(-41576), static_cast<std::uint32_t>(-1118)},
    {37283686u, 2739032u, static_cast<std::uint32_t>(-44928), static_cast<std::uint32_t>(-1082)}, {39976702u, 2645928u, static_cast<std::uint32_t>(-48176), static_cast<std::uint32_t>(-1042)},
    {42573412u, 2546452u, static_cast<std::uint32_t>(-51304), static_cast<std::uint32_t>(-1002)}, {45067558u, 2440844u, static_cast<std::uint32_t>(-54310), static_cast<std::uint32_t>(-958)},
    {67108864u, 0u, static_cast<std::uint32_t>(-80872), 32u}, {67028028u, static_cast<std::uint32_t>(-161636), static_cast<std::uint32_t>(-80774), 98u},
    {66785716u, static_cast<std::uint32_t>(-322884), static_cast<std::uint32_t>(-80482), 162u}, {66382510u, static_cast<std::uint32_t>(-483352), static_cast<std::uint32_t>(-79996), 226u},
    {65819384u, static_cast<std::uint32_t>(-642664), static_cast<std::uint32_t>(-79318), 290u}, {65097694u, static_cast<std::uint32_t>(-800416), static_cast<std::uint32_t>(-78448), 352u},
    {64219178u, static_cast<std::uint32_t>(-956248), static_cast<std::uint32_t>(-77390), 414u}, {63185952u, static_cast<std::uint32_t>(-1109776), static_cast<std::uint32_t>(-76144), 476u},
    {62000504u, static_cast<std::uint32_t>(-1260628), static_cast<std::uint32_t>(-74716), 536u}, {60665694u, static_cast<std::uint32_t>(-1408448), static_cast<std::uint32_t>(-73104), 594u},
    {59184734u, static_cast<std::uint32_t>(-1552872), static_cast<std::uint32_t>(-71320), 652u}, {57561192u, static_cast<std::uint32_t>(-1693552), static_cast<std::uint32_t>(-69364), 708u},
    {55798980u, static_cast<std::uint32_t>(-1830152), static_cast<std::uint32_t>(-67242), 762u}, {53902344u, static_cast<std::uint32_t>(-1962348), static_cast<std::uint32_t>(-64956), 814u},
    {51875852u, static_cast<std::uint32_t>(-2089812), static_cast<std::uint32_t>(-62514), 864u}, {49724388u, static_cast<std::uint32_t>(-2212244), static_cast<std::uint32_t>(-59922), 912u},
}};

struct Pair {
    std::uint32_t low = 0;
    std::uint32_t high = 0;
};

class Fixed {
public:
    explicit Fixed(SpirvEmitterState& state) : state(state), u32(TypeU32(state)), boolean(TypeBool(state)) {}

    std::uint32_t K(std::uint32_t value) { return ConstantU32(state, value); }
    std::uint32_t Add(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpIAdd, u32, lhs, rhs); }
    std::uint32_t Sub(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpISub, u32, lhs, rhs); }
    std::uint32_t Mul(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpIMul, u32, lhs, rhs); }
    std::uint32_t And(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpBitwiseAnd, u32, lhs, rhs); }
    std::uint32_t Or(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpBitwiseOr, u32, lhs, rhs); }
    std::uint32_t Xor(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpBitwiseXor, u32, lhs, rhs); }
    std::uint32_t Shl(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpShiftLeftLogical, u32, lhs, Min(rhs, K(31u))); }
    std::uint32_t Shr(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpShiftRightLogical, u32, lhs, Min(rhs, K(31u))); }
    std::uint32_t Sar(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpShiftRightArithmetic, u32, lhs, Min(rhs, K(31u))); }
    std::uint32_t Min(std::uint32_t lhs, std::uint32_t rhs) { return Glsl(GLSLstd450UMin, lhs, rhs); }
    std::uint32_t Msb(std::uint32_t value) { return Glsl(GLSLstd450FindUMsb, value); }
    std::uint32_t Lt(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpULessThan, boolean, lhs, rhs); }
    std::uint32_t Le(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpULessThanEqual, boolean, lhs, rhs); }
    std::uint32_t Gt(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpUGreaterThan, boolean, lhs, rhs); }
    std::uint32_t Ge(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpUGreaterThanEqual, boolean, lhs, rhs); }
    std::uint32_t SLt(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpSLessThan, boolean, lhs, rhs); }
    std::uint32_t SGe(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpSGreaterThanEqual, boolean, lhs, rhs); }
    std::uint32_t SGt(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpSGreaterThan, boolean, lhs, rhs); }
    std::uint32_t Eq(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpIEqual, boolean, lhs, rhs); }
    std::uint32_t Ne(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpINotEqual, boolean, lhs, rhs); }
    std::uint32_t All(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpLogicalAnd, boolean, lhs, rhs); }
    std::uint32_t Not(std::uint32_t value) { return Unary(state, spv::OpLogicalNot, boolean, value); }
    std::uint32_t Pick(std::uint32_t condition, std::uint32_t whenTrue, std::uint32_t whenFalse) { return Select(state, u32, condition, whenTrue, whenFalse); }
    std::uint32_t Bit(std::uint32_t condition) { return Pick(condition, K(1u), K(0u)); }

    Pair Pick(std::uint32_t condition, Pair whenTrue, Pair whenFalse) { return {Pick(condition, whenTrue.low, whenFalse.low), Pick(condition, whenTrue.high, whenFalse.high)}; }
    Pair Wide(std::uint32_t value) { return {value, K(0u)}; }

    Pair Mul(spv::Op opcode, std::uint32_t lhs, std::uint32_t rhs) {
        const auto product = state.module.AllocateId();
        state.module.AddFunction(opcode, TypeU32Pair(state), product, lhs, rhs);
        return Split(product);
    }

    Pair Mul64(std::uint32_t lhs, std::uint32_t rhs) { return Mul(spv::OpUMulExtended, lhs, rhs); }
    Pair SMul64(std::uint32_t lhs, std::uint32_t rhs) { return Mul(spv::OpSMulExtended, lhs, rhs); }

    Pair Mul64(std::uint32_t lhs, Pair rhs) {
        const auto low = Mul64(lhs, rhs.low);
        return {low.low, Add(low.high, Mul(lhs, rhs.high))};
    }

    Pair Add(Pair lhs, Pair rhs) {
        const auto sum = state.module.AllocateId();
        state.module.AddFunction(spv::OpIAddCarry, TypeU32Pair(state), sum, lhs.low, rhs.low);
        const auto parts = Split(sum);
        return {parts.low, Add(Add(lhs.high, rhs.high), parts.high)};
    }

    Pair Sub(Pair lhs, Pair rhs) {
        const auto difference = state.module.AllocateId();
        state.module.AddFunction(spv::OpISubBorrow, TypeU32Pair(state), difference, lhs.low, rhs.low);
        const auto parts = Split(difference);
        return {parts.low, Sub(Sub(lhs.high, rhs.high), parts.high)};
    }

    Pair Shl(Pair value, std::uint32_t shift) {
        const auto wide = Ge(shift, K(32u));
        const auto narrow = Min(shift, K(31u));
        const auto carried = Pick(Eq(narrow, K(0u)), K(0u), Shr(value.low, Sub(K(32u), narrow)));
        const auto high = Or(Shl(value.high, narrow), carried);
        return {Pick(wide, K(0u), Shl(value.low, narrow)), Pick(wide, Shl(value.low, Sub(shift, K(32u))), high)};
    }

    Pair Shr(Pair value, std::uint32_t shift) {
        const auto wide = Ge(shift, K(32u));
        const auto narrow = Min(shift, K(31u));
        const auto carried = Pick(Eq(narrow, K(0u)), K(0u), Shl(value.high, Sub(K(32u), narrow)));
        const auto low = Or(Shr(value.low, narrow), carried);
        return {Pick(wide, Shr(value.high, Sub(shift, K(32u))), low), Pick(wide, K(0u), Shr(value.high, narrow))};
    }

    std::uint32_t Msb(Pair value) { return Pick(Ne(value.high, K(0u)), Add(Msb(value.high), K(32u)), Msb(value.low)); }

    std::uint32_t Round(Pair value, std::uint32_t shift) {
        const auto floor = Or(Shl(value.high, Sub(K(32u), shift)), Shr(value.low, shift));
        const auto below = Sub(shift, K(1u));
        const auto half = Ne(And(Shr(value.low, below), K(1u)), K(0u));
        const auto sticky = Ne(And(value.low, Sub(Shl(K(1u), below), K(1u))), K(0u));
        const auto odd = Ne(And(floor, K(1u)), K(0u));
        return Add(floor, Bit(All(half, Any(sticky, odd))));
    }

    std::uint32_t Round(std::uint32_t value, std::uint32_t shift) { return Round(Wide(value), shift); }

    template<std::size_t Rows>
    std::array<std::uint32_t, 4> Load(std::uint32_t slot, const std::array<std::array<std::uint32_t, 4>, Rows>& rows, std::uint32_t index) {
        auto& table = state.transcendentalTables[slot];
        if (table == 0u) {
            std::array<std::uint32_t, Rows * 4u> words{};
            for (std::size_t row = 0; row < Rows; ++row) {
                for (std::size_t column = 0; column < 4u; ++column) words[row * 4u + column] = K(rows[row][column]);
            }
            const auto arrayType = state.module.Type(spv::OpTypeArray, u32, K(static_cast<std::uint32_t>(words.size())));
            table = state.module.DefineInitializedGlobalVariable(TypePointer(state, spv::StorageClassPrivate, arrayType), spv::StorageClassPrivate,
                                                                 state.module.Constant(spv::OpConstantComposite, arrayType, std::span<const std::uint32_t>(words)));
        }
        std::array<std::uint32_t, 4> result{};
        const auto first = Mul(index, K(4u));
        for (std::uint32_t column = 0; column < result.size(); ++column) {
            const auto pointer = state.module.AllocateId();
            state.module.AddFunction(spv::OpAccessChain, TypePointer(state, spv::StorageClassPrivate, u32), pointer, table, Add(first, K(column)));
            result[column] = state.module.AllocateId();
            state.module.AddFunction(spv::OpLoad, u32, result[column], pointer);
        }
        return result;
    }

private:
    std::uint32_t Any(std::uint32_t lhs, std::uint32_t rhs) { return Binary(state, spv::OpLogicalOr, boolean, lhs, rhs); }

    template<typename... TArguments>
    std::uint32_t Glsl(std::uint32_t opcode, TArguments... arguments) {
        const auto result = state.module.AllocateId();
        state.module.AddFunction(spv::OpExtInst, u32, result, GlslStd450(state), opcode, arguments...);
        return result;
    }

    Pair Split(std::uint32_t pair) {
        Pair result{state.module.AllocateId(), state.module.AllocateId()};
        state.module.AddFunction(spv::OpCompositeExtract, u32, result.low, pair, 0u);
        state.module.AddFunction(spv::OpCompositeExtract, u32, result.high, pair, 1u);
        return result;
    }

    SpirvEmitterState& state;
    std::uint32_t u32 = 0;
    std::uint32_t boolean = 0;
};

std::uint32_t Quadratic(Fixed& f, Pair product) {
    return f.Pick(f.Ge(product.high, f.K(1u << 15u)), f.Shl(f.Round(product, f.K(24u)), f.K(1u)), f.Round(product, f.K(23u)));
}

std::uint32_t Renormalize(Fixed& f, std::uint32_t& lead, std::uint32_t mantissa) {
    const auto carry = f.Eq(mantissa, f.K(1u << 24u));
    lead = f.Add(lead, f.Bit(carry));
    return f.And(f.Pick(carry, f.Shr(mantissa, f.K(1u)), mantissa), f.K(0x7fffffu));
}

std::uint32_t Exp(Fixed& f, std::uint32_t bits) {
    const auto magnitude = f.And(bits, f.K(0x7fffffffu));
    const auto negative = f.Ne(f.Shr(bits, f.K(31u)), f.K(0u));
    const auto exponent = f.Sub(f.Shr(magnitude, f.K(23u)), f.K(127u));
    const auto mantissa = f.Or(f.And(magnitude, f.K(0x7fffffu)), f.K(0x800000u));
    const auto shift = f.Add(exponent, f.K(6u));
    const auto left = f.SGe(shift, f.K(0u));
    const auto scaled = f.Pick(left, f.Shl(f.Wide(mantissa), f.Pick(left, shift, f.K(0u))), f.Wide(f.Shr(mantissa, f.Sub(f.K(0u), shift))));
    const auto phase = f.Pick(negative, Pair{f.Xor(scaled.low, f.K(0xffffffffu)), f.Xor(scaled.high, f.K(0xffffffffu))}, scaled);
    const auto fraction = f.And(phase.low, f.K(0xffffffu));
    const auto row = f.Load(0u, ExpRows, f.And(f.Shr(phase.low, f.K(24u)), f.K(31u)));
    const auto product = f.Mul64(row[1], fraction);
    const auto linear = f.Pick(f.Ge(product.high, f.K(1u << 15u)), f.Round(product, f.K(24u)), f.Shr(f.Round(product, f.K(23u)), f.K(1u)));
    const auto coarse = f.Shr(fraction, f.K(6u));
    const auto squared = f.Mul64(coarse, coarse);
    const auto square = f.Or(f.Shl(squared.high, f.K(20u)), f.Shr(squared.low, f.K(12u)));
    const auto inner = f.Round(f.Add(f.Shl(row[2], f.K(7u)), f.Mul(row[3], coarse)), f.K(7u));
    const auto quadratic = Quadratic(f, f.Mul64(inner, square));
    const auto base = f.Add(row[0], linear);
    const auto sum = f.Add(Pair{f.Shl(base, f.K(8u)), f.Shr(base, f.K(24u))}, f.Wide(quadratic));
    const auto power = f.Or(f.Shl(phase.high, f.K(3u)), f.Shr(phase.low, f.K(29u)));
    auto result = f.Add(f.Shl(f.Add(power, f.K(126u)), f.K(23u)), f.Round(sum, f.K(13u)));
    result = f.Pick(f.All(negative, f.Gt(magnitude, f.K(0x42fc0000u))), f.K(0u), result);
    result = f.Pick(f.All(f.Not(negative), f.Ge(magnitude, f.K(0x43000000u))), f.K(0x7f800000u), result);
    result = f.Pick(f.Lt(magnitude, f.K(0x33800000u)), f.K(0x3f800000u), result);
    result = f.Pick(f.Eq(magnitude, f.K(0x7f800000u)), f.Pick(negative, f.K(0u), f.K(0x7f800000u)), result);
    return f.Pick(f.Gt(magnitude, f.K(0x7f800000u)), bits, result);
}

std::uint32_t LogInner(Fixed& f, std::uint32_t curve, std::uint32_t cubic, std::uint32_t step, bool subtract) {
    const Pair scaled{f.Shl(curve, f.K(22u)), f.Shr(curve, f.K(10u))};
    const auto term = f.Mul64(cubic, step);
    return f.Round(subtract ? f.Sub(scaled, term) : f.Add(scaled, term), f.K(22u));
}

std::uint32_t LogBelowOne(Fixed& f, std::uint32_t bits) {
    const auto distance = f.Sub(f.K(0x3f800000u), bits);
    const auto upper = f.Ge(distance, f.K(0x20000u));
    const auto slope = f.Pick(upper, f.K(12102221u), f.K(12102203u));
    const auto curve = f.Pick(upper, f.K(12097323u), f.K(12101979u));
    const auto cubic = f.Pick(upper, f.K(2088428u), f.K(2035248u));
    const auto width = f.Add(f.Msb(distance), f.K(1u));
    const auto zeros = f.Pick(f.Lt(width, f.K(18u)), f.Shl(f.Shr(f.Sub(f.K(18u), width), f.K(2u)), f.K(2u)), f.K(0u));
    const auto linearShift = f.Pick(f.Lt(zeros, f.K(14u)), f.Sub(f.K(14u), zeros), f.K(0u));
    const auto squareShift = f.Pick(f.Lt(zeros, f.K(12u)), f.Sub(f.K(12u), zeros), f.K(0u));
    const auto linear = f.Shl(f.Shr(f.Mul64(f.Shl(slope, f.K(1u)), distance), linearShift), linearShift);
    const auto square = f.Shl(f.Shr(f.Mul64(distance, distance), squareShift), squareShift);
    const auto inner = LogInner(f, curve, cubic, f.Sub(distance, f.K(1u)), false);
    const auto productShift = f.Sub(f.K(38u), zeros);
    const auto mask = f.Sub(f.Shl(f.Wide(f.K(1u)), productShift), f.Wide(f.K(1u)));
    const auto quadratic = f.Shr(f.Add(f.Mul64(inner, square), mask), productShift);
    const auto offset = f.Pick(upper, f.K(100u << 16u), f.K(0u));
    const auto fixed = f.Sub(f.Add(f.Shl(linear, f.K(2u)), f.Shl(quadratic, f.Sub(f.K(16u), zeros))), f.Wide(offset));
    auto lead = f.Msb(fixed);
    const auto shift = f.Sub(lead, f.K(23u));
    const auto rounding = f.Sub(f.Shl(f.Wide(f.K(1u)), shift), f.Wide(f.K(1u)));
    const auto mantissa = Renormalize(f, lead, f.Shr(f.Add(fixed, rounding), shift).low);
    return f.Or(f.K(0x80000000u), f.Or(f.Shl(f.Sub(f.Add(lead, f.K(127u)), f.K(50u)), f.K(23u)), mantissa));
}

std::uint32_t LogAboveOne(Fixed& f, std::uint32_t bits) {
    const auto step = f.Sub(bits, f.K(0x3f800000u));
    const auto first = f.Lt(step, f.K(0x10000u));
    const auto second = f.Lt(step, f.K(0x20000u));
    const auto pick = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) { return f.Pick(first, f.K(a), f.Pick(second, f.K(b), f.K(c))); };
    const auto constant = pick(0u, 192u, 2856u);
    const auto slope = pick(12102203u, 12102186u, 12102072u);
    const auto curve = pick(12102094u, 12097614u, 12084310u);
    const auto cubic = pick(1999052u, 1948887u, 1883467u);
    const auto width = f.Add(f.Msb(step), f.K(1u));
    const auto zeros = f.Pick(first, f.Shl(f.Shr(f.Sub(f.K(18u), width), f.K(2u)), f.K(2u)), f.K(0u));
    const auto normalized = f.Shl(step, zeros);
    const auto linearProduct = f.Mul64(slope, normalized);
    const auto linear = f.Shl(f.Or(f.Shl(linearProduct.high, f.K(19u)), f.Shr(linearProduct.low, f.K(13u))), f.K(2u));
    const auto squared = f.Mul64(normalized, step);
    const auto square = f.Or(f.Shl(squared.high, f.K(20u)), f.Shr(squared.low, f.K(12u)));
    const auto inner = LogInner(f, curve, cubic, f.Add(f.Shl(step, f.K(1u)), f.K(1u)), true);
    const auto fixed = f.Sub(f.Add(constant, linear), Quadratic(f, f.Mul64(inner, square)));
    auto lead = f.Msb(fixed);
    const auto mantissa = Renormalize(f, lead, f.Add(f.Shr(fixed, f.Sub(lead, f.K(23u))), f.K(1u)));
    return f.Or(f.Shl(f.Sub(f.Sub(f.Add(lead, f.K(127u)), f.K(35u)), zeros), f.K(23u)), mantissa);
}

std::uint32_t LogOrdinary(Fixed& f, std::uint32_t bits) {
    const auto fraction = f.And(bits, f.K(0x3ffffu));
    const auto segment = f.And(f.Shr(bits, f.K(18u)), f.K(31u));
    const auto row = f.Load(1u, LogRows, f.Pick(f.All(f.Eq(segment, f.K(1u)), f.Ge(fraction, f.K(0x20000u))), f.K(32u), segment));
    const auto linearProduct = f.Mul64(row[1], fraction);
    const auto linear = f.Or(f.Shl(linearProduct.high, f.K(16u)), f.Shr(linearProduct.low, f.K(16u)));
    const auto inner = LogInner(f, row[2], row[3], f.Add(f.Shl(fraction, f.K(1u)), f.K(1u)), true);
    const auto squared = f.Mul64(fraction, fraction);
    const auto square = f.Or(f.Shl(squared.high, f.K(20u)), f.Shr(squared.low, f.K(12u)));
    const auto quadratic = Quadratic(f, f.Mul64(inner, square));
    const auto base = f.Add(row[0], linear);
    const auto exponent = f.Sub(f.Shr(bits, f.K(23u)), f.K(127u));
    const auto fixed = f.Add(Pair{f.K(0u), f.Shl(exponent, f.K(3u))}, f.Sub(Pair{f.Shl(base, f.K(5u)), f.Shr(base, f.K(27u))}, f.Wide(quadratic)));
    const auto negative = f.SLt(fixed.high, f.K(0u));
    const auto magnitude = f.Pick(negative, f.Sub(f.Wide(f.K(0u)), fixed), fixed);
    auto lead = f.Msb(magnitude);
    const auto shift = f.Sub(lead, f.K(23u));
    const auto rounding = f.Pick(negative, f.Sub(f.Shl(f.Wide(f.K(1u)), shift), f.Wide(f.K(1u))), f.Wide(f.K(0u)));
    const auto mantissa = Renormalize(f, lead, f.Shr(f.Add(magnitude, rounding), shift).low);
    return f.Or(f.Pick(negative, f.K(0x80000000u), f.K(0u)), f.Or(f.Shl(f.Sub(f.Add(lead, f.K(127u)), f.K(35u)), f.K(23u)), mantissa));
}

std::uint32_t Log(Fixed& f, std::uint32_t bits) {
    const auto magnitude = f.And(bits, f.K(0x7fffffffu));
    auto result = LogOrdinary(f, bits);
    result = f.Pick(f.All(f.Ge(bits, f.K(0x3f7c0000u)), f.Lt(bits, f.K(0x3f800000u))), LogBelowOne(f, bits), result);
    result = f.Pick(f.All(f.Gt(bits, f.K(0x3f800000u)), f.Lt(bits, f.K(0x3f840000u))), LogAboveOne(f, bits), result);
    result = f.Pick(f.Eq(bits, f.K(0x3f800000u)), f.K(0u), result);
    result = f.Pick(f.Eq(magnitude, f.K(0x7f800000u)), f.K(0x7f800000u), result);
    result = f.Pick(f.Ne(f.Shr(bits, f.K(31u)), f.K(0u)), f.K(0xffc00000u), result);
    result = f.Pick(f.Lt(magnitude, f.K(0x800000u)), f.K(0xff800000u), result);
    return f.Pick(f.Gt(magnitude, f.K(0x7f800000u)), bits, result);
}

std::uint32_t FloatFromFixed(Fixed& f, Pair value, std::uint32_t fractionBits) {
    const auto lead = f.Msb(value);
    const auto large = f.Ge(lead, f.K(23u));
    const auto mantissa = f.Pick(large, f.Shr(value, f.Pick(large, f.Sub(lead, f.K(23u)), f.K(0u))).low, f.Shl(value.low, f.Pick(large, f.K(0u), f.Sub(f.K(23u), lead))));
    const auto exponent = f.Add(f.Sub(lead, fractionBits), f.K(127u));
    return f.Or(f.Shl(exponent, f.K(23u)), f.And(mantissa, f.K(0x7fffffu)));
}

std::uint32_t LinearFraction(Fixed& f, std::uint32_t fraction, std::uint32_t shift, std::uint32_t reflected) {
    const auto value = f.Sub(fraction, reflected);
    const auto block = f.Shr(value, f.K(20u + shift));
    const auto rounded = f.Shr(f.Add(value, f.K(1u << (shift - 1u))), f.K(shift));
    const auto limit = f.Sub(f.Shl(f.Add(block, f.K(1u)), f.K(20u)), f.K(1u));
    return f.Shl(f.Min(rounded, limit), f.K(shift));
}

std::uint32_t SmallSine(Fixed& f, std::uint32_t bits) {
    const auto magnitude = f.And(bits, f.K(0x7fffffffu));
    const auto sign = f.And(bits, f.K(0x80000000u));
    const auto field = f.Shr(magnitude, f.K(23u));
    const auto normal = f.Ne(field, f.K(0u));
    const auto mantissa = f.Or(f.And(magnitude, f.K(0x7fffffu)), f.Pick(normal, f.K(0x800000u), f.K(0u)));
    const auto exponent = f.Pick(normal, f.Sub(field, f.K(127u)), f.K(static_cast<std::uint32_t>(-126)));
    const auto product = f.Mul64(mantissa, f.K(0xc90fd5u));
    auto lead = f.Msb(product);
    const auto power = f.Add(f.Sub(exponent, f.K(44u)), lead);
    const auto shift = f.Sub(lead, f.K(23u));
    const auto rounded = f.Pick(f.Eq(shift, f.K(0u)), product.low, f.Round(product, f.Pick(f.Eq(shift, f.K(0u)), f.K(1u), shift)));
    auto power2 = power;
    const auto significand = Renormalize(f, power2, rounded);
    const auto normalResult = f.Or(f.Shl(f.Add(power2, f.K(127u)), f.K(23u)), significand);
    const auto result = f.Pick(f.SLt(power, f.K(static_cast<std::uint32_t>(-126))), f.Round(product, f.K(21u)), normalResult);
    return f.Pick(f.Eq(f.Or(product.low, product.high), f.K(0u)), sign, f.Or(result, sign));
}

std::uint32_t Trig(Fixed& f, std::uint32_t bits, bool cosine) {
    const auto magnitude = f.And(bits, f.K(0x7fffffffu));
    const auto exponent = f.Sub(f.Shr(magnitude, f.K(23u)), f.K(127u));
    const auto mantissa = f.Or(f.And(magnitude, f.K(0x7fffffu)), f.K(0x800000u));
    const auto shift = f.Add(exponent, f.K(8u));
    const auto right = f.Sub(f.K(0u), shift);
    const auto phase = f.Pick(f.SGe(shift, f.K(0u)), f.And(f.Shl(mantissa, shift), f.K(0x7fffffffu)), f.Pick(f.Lt(right, f.K(32u)), f.Shr(mantissa, right), f.K(0u)));
    const auto quadrant = f.Shr(phase, f.K(29u));
    const auto within = f.And(phase, f.K(0x1fffffffu));
    const auto reflected = f.Bit(f.Ge(within, f.K(0x10000000u)));
    const auto reduced = f.Pick(f.Ne(reflected, f.K(0u)), f.Sub(f.K(0x20000000u), within), within);
    const auto table = f.Xor(f.Xor(f.K(cosine ? 1u : 0u), f.And(quadrant, f.K(1u))), reflected);
    const auto start = f.Sub(reduced, reflected);
    const auto index = f.Shr(start, f.K(24u));
    const auto fraction = f.Sub(reduced, f.Shl(index, f.K(24u)));
    const auto row = f.Load(2u, TrigRows, f.Add(f.Shl(table, f.K(4u)), index));
    const auto offset = f.Sub(fraction, reflected);
    const auto squareInput = f.Shr(offset, f.K(7u));
    const auto rising = f.SGt(row[3], f.K(0u));
    const auto cubicStep = f.And(f.Pick(rising, f.Sub(f.Add(f.Sub(f.K(1u << 24u), fraction), reflected), f.K(1u)), offset), f.K(~63u));
    const auto curve = f.Pick(rising, f.Add(row[2], row[3]), row[2]);
    const auto scaledCurve = f.Sub(f.Wide(f.K(0u)), Pair{f.Shl(curve, f.K(24u)), f.Sar(curve, f.K(8u))});
    const auto cubicTerm = f.SMul64(row[3], cubicStep);
    const auto inner = f.Round(f.Pick(rising, f.Add(scaledCurve, cubicTerm), f.Sub(scaledCurve, cubicTerm)), f.K(17u));

    const auto first = f.Eq(index, f.K(0u));
    const auto width = f.Add(f.Msb(fraction), f.K(1u));
    const auto zeros = f.Pick(first, f.Shl(f.Shr(f.Pick(f.Lt(width, f.K(24u)), f.Sub(f.K(24u), width), f.K(0u)), f.K(2u)), f.K(2u)), f.K(0u));
    const auto outerZeros = f.Pick(first, f.Shl(f.Shr(f.Pick(f.Lt(width, f.K(25u)), f.Sub(f.K(25u), width), f.K(0u)), f.K(2u)), f.K(2u)), f.K(0u));
    const auto exact = f.All(f.All(first, f.Ne(reflected, f.K(0u))), f.Eq(f.And(f.Shl(fraction, zeros), f.K(0xfffffu)), f.K(0u)));
    const auto nearInput = f.Pick(first, f.Sub(f.Shl(fraction, outerZeros), f.Bit(exact)), LinearFraction(f, fraction, 2u, reflected));
    const auto linearPrecision = f.Pick(first, f.Add(f.K(32u), zeros), f.K(30u));
    const auto quadraticPrecision = f.Add(f.K(34u), zeros);
    const auto nearLinear = f.Shr(f.Mul64(row[1], nearInput), f.Sub(f.Add(f.K(50u), outerZeros), linearPrecision)).low;
    const auto squarePrecision = f.Min(f.Add(f.K(24u), zeros), f.K(34u));
    const auto nearSquare = f.Shr(f.Mul64(squareInput, squareInput), f.Sub(f.K(34u), squarePrecision));
    const auto nearQuadratic = f.Round(f.Mul64(inner, nearSquare), f.Sub(f.Add(f.K(33u), squarePrecision), quadraticPrecision));
    const auto nearSum = f.Sub(f.Add(f.Shl(f.Wide(row[0]), f.Sub(quadraticPrecision, f.K(26u))), f.Shl(f.Wide(nearLinear), f.Sub(quadraticPrecision, linearPrecision))), f.Wide(nearQuadratic));
    const auto nearResult = FloatFromFixed(f, nearSum, quadraticPrecision);

    const auto farInput = LinearFraction(f, fraction, 4u, reflected);
    const auto product = f.SMul64(row[1], farInput);
    const auto negativeProduct = f.SLt(product.high, f.K(0u));
    const auto absolute = f.Pick(negativeProduct, f.Sub(f.Wide(f.K(0u)), product), product);
    const auto linearMagnitude = f.Pick(f.Ge(absolute.high, f.K(1u << 13u)), f.Shl(f.Round(absolute, f.K(22u)), f.K(1u)), f.Round(absolute, f.K(21u)));
    const auto farLinear = f.Pick(negativeProduct, f.Sub(f.K(0u), linearMagnitude), linearMagnitude);
    const auto farSquared = f.Mul64(squareInput, squareInput);
    const auto farSquare = f.Or(f.Shl(farSquared.high, f.K(22u)), f.Shr(farSquared.low, f.K(10u)));
    const auto farProduct = f.Mul64(inner, farSquare);
    const auto bias = f.Pick(f.Ge(farProduct.high, f.K(1u << 15u)), f.K(1u << 23u), f.K(1u << 22u));
    const auto small = f.All(f.Eq(farProduct.high, f.K(0u)), f.Le(farProduct.low, bias));
    const auto excess = f.Shr(f.Add(f.Sub(farProduct, f.Wide(bias)), f.Wide(f.K((1u << 29u) - 1u))), f.K(29u)).low;
    const auto farQuadratic = f.Pick(small, f.K(0u), f.Sub(f.K(0u), excess));
    const auto farSum = f.Add(f.Add(f.Shl(row[0], f.K(3u)), farLinear), f.Shl(farQuadratic, f.K(1u)));
    const auto farResult = FloatFromFixed(f, f.Wide(farSum), f.K(29u));

    auto result = f.Pick(f.All(f.Eq(table, f.K(0u)), f.Lt(index, f.K(2u))), nearResult, farResult);
    result = f.Pick(f.All(f.Eq(table, f.K(0u)), f.Eq(reduced, f.K(0u))), f.K(0u), result);
    result = f.Pick(f.All(f.Ne(table, f.K(0u)), f.Lt(start, f.K(46592u))), f.K(0x3f800000u), result);
    auto negative = f.Shr(quadrant, f.K(1u));
    if (cosine) {
        negative = f.Xor(negative, f.And(quadrant, f.K(1u)));
    } else {
        negative = f.Xor(negative, f.Shr(bits, f.K(31u)));
    }
    result = f.Pick(f.Eq(result, f.K(0u)), f.K(0u), f.Or(result, f.Shl(negative, f.K(31u))));
    result = f.Pick(f.SGe(exponent, f.K(23u)), f.K(cosine ? 0x3f800000u : 0u), result);
    if (!cosine) result = f.Pick(f.Lt(magnitude, f.K(0x39c00000u)), SmallSine(f, bits), result);
    result = f.Pick(f.Eq(magnitude, f.K(0u)), cosine ? f.K(0x3f800000u) : f.And(bits, f.K(0x80000000u)), result);
    result = f.Pick(f.Eq(magnitude, f.K(0x7f800000u)), f.K(0xffc00000u), result);
    return f.Pick(f.Gt(magnitude, f.K(0x7f800000u)), bits, result);
}

bool UsesOpcode(SpirvEmitterState& state, IrOpcode opcode) {
    for (const IrBlock* block : state.program.BlockOrder()) {
        for (const IrValue* inst : block->Instructions()) {
            if (inst->Opcode() == opcode) return true;
        }
    }
    return false;
}

}

void DefineTranscendentalFunctions(SpirvEmitterState& state) {
    if (!ExactReciprocal()) return;
    const std::array<IrOpcode, 4> opcodes{IrOpcode::FPExp2, IrOpcode::FPLog2, IrOpcode::FPSin, IrOpcode::FPCos};
    const std::array<const char*, 4> names{"exp_f32_hardware", "log_f32_hardware", "sin_f32_hardware", "cos_f32_hardware"};
    for (std::size_t slot = 0; slot < opcodes.size(); ++slot) {
        if (!UsesOpcode(state, opcodes[slot])) continue;
        const auto u32 = TypeU32(state);
        const auto function = state.module.AllocateId();
        state.transcendentalFunctions[slot] = function;
        state.module.AddName(function, names[slot]);
        state.module.AddFunction(spv::OpFunction, u32, function, spv::FunctionControlDontInlineMask, state.module.Type(spv::OpTypeFunction, u32, u32));
        const auto bits = state.module.AllocateId();
        state.module.AddFunction(spv::OpFunctionParameter, u32, bits);
        EmitLabel(state, state.module.AllocateId());
        Fixed f(state);
        const auto result = slot == 0u ? Exp(f, bits) : slot == 1u ? Log(f, bits) : Trig(f, bits, slot == 3u);
        state.module.AddFunction(spv::OpReturnValue, result);
        state.module.AddFunction(spv::OpFunctionEnd);
    }
}

std::uint32_t HardwareTranscendental32(SpirvEmitterState& state, IrOpcode opcode, std::uint32_t value) {
    const auto slot = opcode == IrOpcode::FPExp2 ? 0u : opcode == IrOpcode::FPLog2 ? 1u : opcode == IrOpcode::FPSin ? 2u : 3u;
    const auto u32 = TypeU32(state);
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionCall, u32, result, state.transcendentalFunctions[slot], Unary(state, spv::OpBitcast, u32, value));
    return Unary(state, spv::OpBitcast, TypeF32(state), result);
}

}
