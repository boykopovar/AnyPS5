#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

struct InterpCase {
    std::uint32_t iBits;
    std::uint32_t p10Bits;
    std::uint32_t p0Bits;
    std::uint32_t jBits;
    std::uint32_t p20Bits;
    std::uint32_t dBits;
    std::uint32_t f16P10;
    std::uint32_t f16P0;
    std::uint32_t realP0;
    std::uint32_t realP1;
    std::uint32_t realP2;
    std::uint16_t realF16P0;
    std::uint16_t realF16P1;
};

constexpr std::uint32_t CasesCount = 32;
constexpr std::uint32_t TargetWidth = CasesCount * 2u;
constexpr std::uint32_t TargetHeight = 2u;
constexpr std::uint32_t OutputDwords = 8u;

struct Vertex {
    alignas(16) std::array<float, 4> position;
    alignas(16) std::array<std::uint32_t, 4> param0;
    alignas(16) std::array<std::uint32_t, 4> param1;
    alignas(16) std::array<std::uint32_t, 4> unused;
};

alignas(256) std::array<Vertex, CasesCount * 3u> Vertices{};
alignas(256) std::array<std::array<std::uint32_t, 4>, CasesCount> PixelInput{};
alignas(256) std::array<std::uint32_t, CasesCount * OutputDwords> Results{};
alignas(256) std::array<std::byte, TargetWidth * TargetHeight * 4u> ColorBuffer{};

alignas(256) constexpr std::array<std::uint32_t, 15> VertexCode{
    0x34020a86u, 0xe0381000u, 0x80000201u, 0xe0381010u, 0x80000601u, 0xe0381020u, 0x80000a01u, 0xbf8c3f70u,
    0xf800020fu, 0x09080706u, 0xf800021fu, 0x0d0c0b0au, 0xf80008cfu, 0x05040302u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 31> PixelCode{
    0xbf8cc07fu, 0x7e080f02u, 0x2c080881u, 0x340a0884u, 0xe0381000u, 0x80000605u, 0xbf8c3f70u, 0xc8280006u,
    0x7e160308u, 0xc82d0207u, 0xd600000cu, 0x0a020c00u, 0xd742000du, 0x00020c01u, 0xd743000eu, 0x04260c01u,
    0xd742000fu, 0x08020c01u, 0xc8400100u, 0xc8410101u, 0xd7420011u, 0x00020041u, 0x340a0885u, 0xe0781000u,
    0x80010a05u, 0xe0781010u, 0x80010e05u, 0x7e240280u, 0xf8001c0fu, 0x00001212u, 0xbf810000u,
};

constexpr std::array<InterpCase, CasesCount> Cases{{
    {0x3f800800u, 0x3f800800u, 0xbf801000u, 0x3f800800u, 0x3f800800u, 0xbf801000u, 0x3c00u, 0xbc00u, 0x3f800000u, 0x40000000u, 0x3f800000u, 0x3c00u, 0x4000u},
    {0x3fc00000u, 0x3f800001u, 0xb3800000u, 0x3fc00000u, 0x3f800001u, 0xb3800000u, 0x3c01u, 0xbc01u, 0xbf800000u, 0x3f800000u, 0x3f800000u, 0xbc00u, 0x0000u},
    {0xbfc00000u, 0x3f800001u, 0x33800000u, 0xbfc00000u, 0x3f800001u, 0x33800000u, 0x3c01u, 0xbc00u, 0x00000000u, 0x3f800001u, 0x3f800001u, 0x0000u, 0x3c01u},
    {0x3f800000u, 0x3f800000u, 0xbf800000u, 0x3f800000u, 0x3f800000u, 0xbf800000u, 0x3c00u, 0xbc00u, 0xbf800000u, 0x3f800000u, 0xbf800000u, 0x0000u, 0x0401u},
    {0x80000000u, 0xbf800000u, 0x80000000u, 0x80000000u, 0xbf800000u, 0x80000000u, 0xbc00u, 0x8000u, 0x00000000u, 0x7f7fffffu, 0x00000000u, 0x0000u, 0x0200u},
    {0x5d800000u, 0x61800000u, 0xff000000u, 0x5d800000u, 0x61800000u, 0xff000000u, 0x7bffu, 0x0000u, 0x00000000u, 0xff7fffffu, 0x00000000u, 0x0000u, 0x7bffu},
    {0x40000000u, 0x7f7fffffu, 0x3f800000u, 0x40000000u, 0x7f7fffffu, 0x3f800000u, 0x7bffu, 0x3c00u, 0x3f800000u, 0x7f7fffffu, 0x3f800000u, 0x3c00u, 0x3c00u},
    {0x40000000u, 0xff7fffffu, 0xbf800000u, 0x40000000u, 0xff7fffffu, 0xbf800000u, 0xfbffu, 0xbc00u, 0xbf800000u, 0xff7fffffu, 0xbf800000u, 0xbc00u, 0xbc00u},
    {0x3f7ffffeu, 0x00800001u, 0x00000000u, 0x3f7ffffeu, 0x00800001u, 0x00000000u, 0x0400u, 0x0000u, 0x00000000u, 0x00800001u, 0x00000000u, 0x0000u, 0x0400u},
    {0xbf7ffffeu, 0x00800001u, 0x00000000u, 0xbf7ffffeu, 0x00800001u, 0x00000000u, 0x0400u, 0x8000u, 0x00000000u, 0x80800001u, 0x00000000u, 0x0000u, 0x8400u},
    {0x077fc00fu, 0x00800000u, 0x00000000u, 0x077fc00fu, 0x00800000u, 0x00000000u, 0x0401u, 0x0000u, 0x00000000u, 0x00800000u, 0x00000000u, 0x0000u, 0x0401u},
    {0x877fc00fu, 0x00800000u, 0x00000000u, 0x877fc00fu, 0x00800000u, 0x00000000u, 0x0401u, 0x0000u, 0x00000000u, 0x80800000u, 0x00000000u, 0x0000u, 0x8401u},
    {0x077d477bu, 0x00800000u, 0x00000000u, 0x077d477bu, 0x00800000u, 0x00000000u, 0x040bu, 0x0000u, 0x00000000u, 0x00400000u, 0x00000000u, 0x0000u, 0x040bu},
    {0x877d477bu, 0x00800000u, 0x00000000u, 0x877d477bu, 0x00800000u, 0x00000000u, 0x040bu, 0x0000u, 0x00000000u, 0x80400000u, 0x00000000u, 0x0000u, 0x840bu},
    {0x077fffffu, 0x3f800000u, 0x00000000u, 0x077fffffu, 0x3f800000u, 0x00000000u, 0x0400u, 0x0000u, 0x00000000u, 0x3f800001u, 0x00000000u, 0x0000u, 0x3c00u},
    {0x3f800000u, 0x00400000u, 0x00400000u, 0x3f800000u, 0x00400000u, 0x00400000u, 0x0200u, 0x0200u, 0x00000000u, 0x00400000u, 0x00000000u, 0x0000u, 0x0200u},
    {0x04000000u, 0x00800000u, 0x00000000u, 0x04000000u, 0x00800000u, 0x00000000u, 0x0200u, 0x0200u, 0x00000000u, 0x00800000u, 0x00000000u, 0x0200u, 0x0400u},
    {0x01000000u, 0x81000000u, 0x00000000u, 0x01000000u, 0x81000000u, 0x00000000u, 0x0001u, 0x8000u, 0x00000000u, 0x80000000u, 0x00000000u, 0x0000u, 0x0001u},
    {0x7d800000u, 0x3f800000u, 0x00000000u, 0x7d800000u, 0x3f800000u, 0x00000000u, 0x7bffu, 0x0000u, 0x00000000u, 0x7f800000u, 0x00000000u, 0x0000u, 0x7bffu},
    {0xfd800000u, 0x3f800000u, 0x00000000u, 0xfd800000u, 0x3f800000u, 0x00000000u, 0x7bffu, 0x0000u, 0x00000000u, 0xff800000u, 0x00000000u, 0x0000u, 0xfbffu},
    {0x3f800001u, 0x3f800001u, 0x3f800000u, 0x3f800001u, 0x3f800001u, 0x3f800000u, 0x3c00u, 0xbc00u, 0x3f800000u, 0x40000000u, 0x3f800000u, 0x3c00u, 0x3c01u},
    {0xbf800001u, 0x3f800001u, 0xbf800000u, 0xbf800001u, 0x3f800001u, 0xbf800000u, 0x3c00u, 0x3c01u, 0xbf800000u, 0xbf800001u, 0xbf800000u, 0x3c00u, 0x3c01u},
    {0x3f800000u, 0x7f7fffffu, 0x00000000u, 0x3f800000u, 0x7f7fffffu, 0x00000000u, 0x3c00u, 0x7bffu, 0x00000000u, 0x7f7fffffu, 0x00000000u, 0x3c00u, 0x7bffu},
    {0x3f800000u, 0xff7fffffu, 0x00000000u, 0x3f800000u, 0xff7fffffu, 0x00000000u, 0xbc00u, 0xfbffu, 0x00000000u, 0xff7fffffu, 0x00000000u, 0xbc00u, 0xfbffu},
    {0x00000000u, 0x7f800000u, 0x3f800000u, 0x00000000u, 0x7f800000u, 0x3f800000u, 0x7c00u, 0x3c00u, 0x00000000u, 0x7f800000u, 0x00000000u, 0x0000u, 0x7c00u},
    {0x00000000u, 0x7f800000u, 0x7fc01234u, 0x00000000u, 0x7f800000u, 0x7fc01234u, 0x7c00u, 0x8000u, 0x00000000u, 0x7fc01234u, 0x00000000u, 0x0000u, 0x7c00u},
    {0x7f801234u, 0x3f800000u, 0x00000000u, 0x7f801234u, 0x3f800000u, 0x00000000u, 0x7e01u, 0x3c00u, 0x00000000u, 0x7f801234u, 0x00000000u, 0x0000u, 0x7e01u},
    {0x3f800000u, 0x7fc01234u, 0x00000000u, 0x3f800000u, 0x7fc01234u, 0x00000000u, 0x7e01u, 0x3c00u, 0x00000000u, 0x7fc01234u, 0x00000000u, 0x0000u, 0x7e01u},
    {0x3f800000u, 0x3f800000u, 0x7f801234u, 0x3f800000u, 0x3f800000u, 0x7f801234u, 0x3c00u, 0x0000u, 0x7f801234u, 0x3f800000u, 0x7f801234u, 0x0000u, 0x3c00u},
    {0x33800000u, 0x3f800000u, 0x3f800000u, 0x33800000u, 0x3f800000u, 0x3f800000u, 0x3c00u, 0x3c00u, 0x3f800000u, 0x40000000u, 0x3f800000u, 0x3c00u, 0x3c00u},
    {0x33800000u, 0x3f800000u, 0x3f800001u, 0x33800000u, 0x3f800000u, 0x3f800001u, 0x3c01u, 0x3c00u, 0x3f800000u, 0x40000001u, 0x3f800001u, 0x3c00u, 0x3c01u},
    {0x04800000u, 0x0b000000u, 0x00000000u, 0x04800000u, 0x0b000000u, 0x00000000u, 0x0400u, 0x0000u, 0x00000000u, 0x00800000u, 0x00000000u, 0x0000u, 0x0400u},
}};

std::uint32_t Magnitude(std::uint32_t value) { return value & 0x7fffffffu; }
bool IsNan(std::uint32_t value) { return Magnitude(value) > 0x7f800000u; }
bool IsInfinity(std::uint32_t value) { return Magnitude(value) == 0x7f800000u; }
bool IsDenormal(std::uint32_t value) { return Magnitude(value) != 0u && Magnitude(value) < 0x00800000u; }
std::uint32_t Flush32(std::uint32_t value) { return Magnitude(value) < 0x00800000u ? value & 0x80000000u : value; }

std::uint32_t HalfToF32Bits(std::uint32_t half, bool flush16) {
    const std::uint32_t sign = (half & 0x8000u) << 16u;
    const std::uint32_t exp = (half >> 10u) & 0x1fu;
    const std::uint32_t mant = half & 0x3ffu;
    if (exp == 0u) {
        if (mant == 0u || flush16) return sign;
        std::uint32_t m = mant;
        std::uint32_t e = 127u - 14u;
        while ((m & 0x400u) == 0u) {
            m <<= 1u;
            --e;
        }
        return sign | (e << 23u) | ((m & 0x3ffu) << 13u);
    }
    if (exp == 31u) return sign | 0x7f800000u | (mant << 13u);
    return sign | ((exp + 112u) << 23u) | (mant << 13u);
}

std::uint16_t SubtractF16Rne(std::uint16_t a, std::uint16_t b) {
    const double diff = static_cast<double>(std::bit_cast<float>(HalfToF32Bits(a, false))) -
                        static_cast<double>(std::bit_cast<float>(HalfToF32Bits(b, false)));
    const float value = static_cast<float>(diff);
    const std::uint32_t bits = std::bit_cast<std::uint32_t>(value);
    const std::uint16_t sign = static_cast<std::uint16_t>((bits >> 16u) & 0x8000u);
    const std::uint32_t mag = bits & 0x7fffffffu;
    if (mag > 0x7f800000u) return static_cast<std::uint16_t>(sign | 0x7e00u | ((mag >> 13u) & 0x3ffu));
    if (mag >= 0x47800000u) return static_cast<std::uint16_t>(sign | 0x7c00u);
    if (mag < 0x33000000u) return sign;
    if (mag < 0x38800000u) {
        const float scaled = std::fabs(value) * 16777216.0f;
        return static_cast<std::uint16_t>(sign | static_cast<std::uint32_t>(std::nearbyint(scaled)));
    }
    const std::uint32_t rounded = mag + 0xfffu + ((mag >> 13u) & 1u);
    return static_cast<std::uint16_t>(sign | ((rounded - 0x38000000u) >> 13u));
}

double F32(std::uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, 4u);
    return static_cast<double>(value);
}

std::uint32_t Bits(float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, 4u);
    return bits;
}

std::uint32_t OverflowBits(std::uint32_t sign, std::uint32_t rounding) {
    const bool negative = sign != 0u;
    if (rounding == 1u) return negative ? 0xff7fffffu : 0x7f800000u;
    if (rounding == 2u) return negative ? 0xff800000u : 0x7f7fffffu;
    return sign | (rounding == 3u ? 0x7f7fffffu : 0x7f800000u);
}

std::uint32_t ApplyOmod(std::uint32_t bits, std::uint32_t rounding, bool ieee, bool flushResult, std::uint32_t omod) {
    if (omod == 0u || ieee || !flushResult) return bits;
    const std::uint32_t mag = Magnitude(bits);
    const std::uint32_t sign = bits & 0x80000000u;
    if (mag < 0x00800000u) return 0u;
    if (mag > 0x7f7fffffu) return bits;
    const std::uint32_t step = omod == 1u ? 0x00800000u : 0x01000000u;
    return mag < 0x7f800000u - step ? bits + step : OverflowBits(sign, rounding);
}

std::uint32_t FmaF32Exact(std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t rounding, bool flushResult, bool ieee) {
    const auto quiet = [&](std::uint32_t value) { return value | (ieee ? 0x00400000u : 0u); };
    if (IsNan(a)) return quiet(a);
    if (IsNan(b)) return quiet(b);
    const std::uint32_t productSign = (a ^ b) & 0x80000000u;
    if ((IsInfinity(a) && Magnitude(b) == 0u) || (IsInfinity(b) && Magnitude(a) == 0u)) return 0xffc00000u;
    if (IsNan(c)) return quiet(c);
    if (IsInfinity(a) || IsInfinity(b)) return IsInfinity(c) && (c & 0x80000000u) != productSign ? 0xffc00000u : productSign | 0x7f800000u;
    if (IsInfinity(c)) return c;
    const double product = F32(a) * F32(b);
    const double hi = product + F32(c);
    const double bp = hi - F32(c);
    const double err = (product - bp) + (F32(c) - (hi - bp));
    if (hi == 0.0 && err == 0.0) {
        const std::uint32_t zeroSign = productSign == (c & 0x80000000u) ? productSign : (rounding == 2u ? 0x80000000u : 0u);
        return zeroSign;
    }
    const bool negative = hi != 0.0 ? std::signbit(hi) : std::signbit(err);
    float picked;
    if (rounding == 0u) {
        picked = std::fma(std::bit_cast<float>(a), std::bit_cast<float>(b), std::bit_cast<float>(c));
    } else {
        const float nearest = static_cast<float>(hi);
        if (std::isinf(nearest)) return OverflowBits(negative ? 0x80000000u : 0u, rounding);
        const double residual = (hi - static_cast<double>(nearest)) + err;
        const float below = residual >= 0.0 ? nearest : std::nextafterf(nearest, -std::numeric_limits<float>::infinity());
        const float above = residual > 0.0 ? std::nextafterf(nearest, std::numeric_limits<float>::infinity()) : nearest;
        picked = rounding == 1u ? above : (rounding == 2u ? below : (negative ? above : below));
    }
    std::uint32_t result = Bits(picked);
    if (Magnitude(result) == 0u) result = negative ? 0x80000000u : 0u;
    if (flushResult) {
        const double magnitude = std::abs(hi + err);
        if (magnitude < 0x1.0p-126) {
            const double edge = 0x1.fffffep-127;
            bool keep = false;
            switch (rounding) {
            case 0u: keep = magnitude >= edge + 0x1.0p-151; break;
            case 1u: keep = !negative && magnitude > edge; break;
            case 2u: keep = negative && magnitude > edge; break;
            default: keep = false; break;
            }
            result = keep ? ((negative ? 0x80000000u : 0u) | 0x00800000u) : (negative ? 0x80000000u : 0u);
        }
    }
    return result;
}

std::uint32_t ExpectedInterpF32(std::uint32_t delta, std::uint32_t coord, std::uint32_t base, std::uint32_t rounding, bool ieee, std::uint32_t omod = 0u) {
    delta = Flush32(delta);
    coord = Flush32(coord);
    base = Flush32(base);
    const std::uint32_t product = FmaF32Exact(delta, coord, (delta ^ coord) & 0x80000000u, rounding, true, ieee);
    const std::uint32_t sum = FmaF32Exact(product, 0x3f800000u, base, rounding, true, ieee);
    return ApplyOmod(sum, rounding, ieee, true, omod);
}

std::uint32_t ExpectedInterpF16(std::uint16_t p10Half, std::uint32_t coord, std::uint16_t p0Half, std::uint32_t rounding,
                                std::uint32_t denorm32, std::uint32_t denorm16, bool ieee, std::uint32_t omod = 0u) {
    const std::uint32_t delta = HalfToF32Bits(p10Half, (denorm16 & 1u) == 0u);
    const std::uint32_t coordFlushed = (denorm32 & 1u) == 0u ? Flush32(coord) : coord;
    const std::uint32_t base = HalfToF32Bits(p0Half, (denorm16 & 1u) == 0u);
    const bool flushResult = (denorm32 & 2u) == 0u;
    const std::uint32_t sum = FmaF32Exact(delta, coordFlushed, base, rounding, flushResult, ieee);
    return ApplyOmod(sum, rounding, ieee, flushResult, omod);
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t stride, std::uint32_t count) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {
        static_cast<std::uint32_t>(address),
        static_cast<std::uint32_t>((address >> 32u) & 0xffffu),
        stride * count,
        0x31016facu,
    };
}

ShaderRecompiler::ShaderPixelStageInfo MakePixelStage(std::uint32_t waveSize) {
    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.interpolatorCount = 2u;
    pixel.interpolatorSettings[0] = 0x00u;
    pixel.interpolatorSettings[1] = 0x03080001u;
    pixel.wave32 = waveSize == 32u;
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PerspectiveCenter) |
                      ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX);
    pixel.hasPerspectiveCenterVgpr = true;
    pixel.posX = true;
    pixel.targetOutputMode[0] = 4u;
    pixel.targetExportMapping.fill(0xe4u);
    return pixel;
}

void RunDrawTest(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, std::uint32_t wave,
                 std::uint32_t rounding, bool integer, bool runtimeMode) {
    if (runtimeMode && rounding == 0u) return;
    std::vector<std::uint32_t> pixelWords;
    if (runtimeMode) {
        pixelWords.push_back(0xbfa40000u | rounding);
    }
    pixelWords.insert(pixelWords.end(), PixelCode.begin(), PixelCode.end());
    alignas(256) std::array<std::uint32_t, 64> alignedPixelCode{};
    std::copy(pixelWords.begin(), pixelWords.end(), alignedPixelCode.begin());
    const std::span<const std::uint32_t> pixelSpan(alignedPixelCode.data(), pixelWords.size());
    const std::span<const std::uint32_t> vertexSpan(VertexCode);

    const std::uint32_t codeRound = runtimeMode ? 0u : rounding;
    const auto pixelStage = MakePixelStage(wave);
    for (const std::uint32_t denorm32 : {0u, 3u}) {
        for (const std::uint32_t denorm16 : {0u, 3u}) {
            for (const bool ieee : {false, true}) {
                if (runtimeMode && (denorm32 != 3u || denorm16 != 0u || !ieee)) continue;
                std::vector<std::uint32_t> vertexUserData(4, 0u);
                const auto vDesc = BufferDescriptor(Vertices.data(), sizeof(Vertex), static_cast<std::uint32_t>(Vertices.size()));
                std::copy(vDesc.begin(), vDesc.end(), vertexUserData.begin());
                const std::array<ShaderRecompiler::MemoryRegion, 1> vMemory{{{reinterpret_cast<std::uintptr_t>(vertexSpan.data()), std::as_bytes(vertexSpan)}}};
                ShaderRecompiler::ShaderVertexStageInfo vStage{};
                ShaderRecompiler::RecompileRequest vertexReq{
                    {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(vertexSpan.data()), vertexSpan, 0, {}},
                    {wave, 0, vertexUserData, std::nullopt, std::nullopt, vStage, vMemory},
                    target,
                    {0, 0, 0, 128}
                };
                vertexReq.useCache = false;
                const auto vertexResult = ShaderRecompiler::Recompile(vertexReq);
                const auto vertexPush = static_cast<std::uint32_t>(vertexResult.pushConstants.size());

                std::vector<std::uint32_t> pixelUserData(8, 0u);
                const auto inDesc = BufferDescriptor(PixelInput.data(), 16u, CasesCount);
                const auto outDesc = BufferDescriptor(Results.data(), OutputDwords * 4u, CasesCount);
                std::copy(inDesc.begin(), inDesc.end(), pixelUserData.begin());
                std::copy(outDesc.begin(), outDesc.end(), pixelUserData.begin() + 4);
                const std::array<ShaderRecompiler::MemoryRegion, 1> pMemory{{{reinterpret_cast<std::uintptr_t>(pixelSpan.data()), std::as_bytes(pixelSpan)}}};
                ShaderRecompiler::RecompileRequest pixelReq{
                    {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(pixelSpan.data()), pixelSpan, 0, {}},
                    {wave, 0, pixelUserData, std::nullopt, pixelStage, std::nullopt, pMemory},
                    target,
                    PixelPushLayout(vertexPush, target)
                };
                pixelReq.useCache = false;
                pixelReq.context.floatMode = ShaderRecompiler::ShaderFloatMode{(denorm16 << 6u) | (denorm32 << 4u) | codeRound, true, ieee, false};
                const auto pixelResult = ShaderRecompiler::Recompile(pixelReq);
                Require(pixelResult.barycentricEmulation.active == !target.fragmentShaderBarycentricEnabled,
                        "barycentric emulation flag mismatch");

                std::vector<AgcDriver::Graphics::CompiledShader> shaders{{ShaderStage::Vertex, &vertexResult, 0}};
                ShaderRecompiler::RecompileResult geometryResult;
                if (pixelResult.barycentricEmulation.active) {
                    geometryResult = ShaderRecompiler::BuildBarycentricGeometryShader(vertexResult, pixelResult, target, device.GeometryLimits());
                    shaders.push_back({ShaderStage::Geometry, &geometryResult, 0});
                }
                shaders.push_back({ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)});

                AgcDriver::Graphics::State state{};
                state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, wave, wave, std::nullopt, std::nullopt};
                state.color.address = reinterpret_cast<std::uintptr_t>(ColorBuffer.data());
                state.color.extent = {TargetWidth, TargetHeight};
                state.color.format = VK_FORMAT_R8G8B8A8_UNORM;
                state.color.bytes = ColorBuffer.size();
                state.color.componentMapping = 0xe4u;
                state.colors = {state.color};
                state.hasColorTarget = true;
                state.renderExtent = {TargetWidth, TargetHeight};
                state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
                state.viewport = {0.0f, 0.0f, static_cast<float>(TargetWidth), static_cast<float>(TargetHeight), 0.0f, 1.0f};
                state.negativeOneToOne = true;
                state.scissor = {{0, 0}, {TargetWidth, TargetHeight}};
                state.cullMode = VK_CULL_MODE_NONE;
                state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
                state.blend.colorWriteMask = 15;
                state.blends = {state.blend};
                state.blendConstants = {};

                Results.fill(0xdeadbeefu);
                ColorBuffer.fill(std::byte{0});
                const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Vertices.size()), 0, 1, 0, false};
                device.Draw(state, draw, shaders);
                device.WaitIdle();

                std::uint32_t mismatches = 0u;
                for (std::uint32_t k = 0; k < CasesCount; ++k) {
                    const auto& c = Cases[k];
                    const auto f32Sub = [](std::uint32_t lhs, std::uint32_t rhs) {
                        return Bits(static_cast<float>(F32(lhs) - F32(rhs)));
                    };
                    const std::uint32_t actualP0x = Vertices[k * 3u].param0[0];
                    const std::uint32_t actualP10x = f32Sub(Vertices[k * 3u + 1u].param0[0], actualP0x);
                    const std::uint32_t realP10 = f32Sub(c.realP1, c.realP0);
                    const std::uint32_t realP20 = f32Sub(c.realP2, c.realP0);
                    const std::uint32_t realF16P10 = SubtractF16Rne(c.realF16P1, c.realF16P0);
                    const std::uint16_t actualF16P0 = static_cast<std::uint16_t>(Vertices[k * 3u].param1[0]);
                    const std::uint16_t actualF16P10 = SubtractF16Rne(static_cast<std::uint16_t>(Vertices[k * 3u + 1u].param1[0]), actualF16P0);
                    const std::uint32_t expRealF32 = ExpectedInterpF32(
                        realP20, 0x3e800000u, ExpectedInterpF32(realP10, 0x3e800000u, c.realP0, rounding, ieee), rounding, ieee);
                    const std::uint32_t expRealF16 = ExpectedInterpF16(
                        static_cast<std::uint16_t>(realF16P10), 0x3e800000u, c.realF16P0, rounding, denorm32, denorm16, ieee);
                    const std::array<std::uint32_t, 8> expected{
                        ExpectedInterpF32(actualP10x, c.iBits, actualP0x, rounding, ieee, 0u),
                        ExpectedInterpF32(c.p20Bits, c.jBits, c.dBits, rounding, ieee, 0u),
                        ExpectedInterpF32(actualP10x, c.iBits, actualP0x, rounding, ieee, 1u),
                        ExpectedInterpF16(actualF16P10, c.iBits, actualF16P0, rounding, denorm32, denorm16, ieee, 0u),
                        ExpectedInterpF16(static_cast<std::uint16_t>(c.f16P10), c.iBits, static_cast<std::uint16_t>(c.f16P0), rounding, denorm32, denorm16, ieee, 0u),
                        ExpectedInterpF16(actualF16P10, c.iBits, actualF16P0, rounding, denorm32, denorm16, ieee, 1u),
                        expRealF32,
                        expRealF16,
                    };
                    const bool deltaNan = IsNan(actualP10x);
                    const bool realDeltaNan = IsNan(realP10) || IsNan(realP20);
                    const std::array<bool, 8> setupNan{deltaNan, false, deltaNan, false, false, false, realDeltaNan, false};
                    const bool nearestKeptDenormals = rounding == 0u && denorm32 != 0u;
                    const bool nearestDenormalP0 = rounding == 0u && IsDenormal(actualP0x);
                    const bool nearestDenormalRealP0 = rounding == 0u && IsDenormal(c.realP0);
                    const std::array<bool, 8> nearestDriverDenormals{nearestKeptDenormals, nearestKeptDenormals, nearestKeptDenormals, false, false, false, nearestKeptDenormals, false};
                    const std::array<bool, 8> nearestHostDelta{nearestDenormalP0, false, nearestDenormalP0, false, false, false, nearestDenormalRealP0, false};
                    for (std::uint32_t outIdx = 0; outIdx < 8u; ++outIdx) {
                        if (nearestHostDelta[outIdx] || (nearestDriverDenormals[outIdx] && !IsNan(expected[outIdx]))) continue;
                        const std::uint32_t actual = Results[k * OutputDwords + outIdx];
                        const bool samePayload = IsNan(actual) && IsNan(expected[outIdx]) && (actual & 0x003fffffu) == (expected[outIdx] & 0x003fffffu);
                        if (actual != expected[outIdx] && !(setupNan[outIdx] && samePayload)) {
                            std::printf("pixel interp mismatch int=%u wave=%u rt=%u r=%u d32=%u d16=%u ieee=%u k=%u out=%u actual=%08x expected=%08x\n",
                                integer, wave, runtimeMode, rounding, denorm32, denorm16, ieee, k, outIdx, actual, expected[outIdx]);
                            ++mismatches;
                        }
                    }
                }
                if (mismatches != 0u) throw std::runtime_error("pixel interp directed rounding mismatch");
            }
        }
    }
}

void BuildScene() {
    const auto toNdcX = [](float px) { return (px / static_cast<float>(TargetWidth)) * 2.0f - 1.0f; };
    const auto toNdcY = [](float py) { return (py / static_cast<float>(TargetHeight)) * 2.0f - 1.0f; };
    for (std::uint32_t k = 0; k < CasesCount; ++k) {
        const auto& c = Cases[k];
        PixelInput[k] = {c.iBits, c.jBits, c.dBits, c.f16P0};
        const float bx = static_cast<float>(k * 2u);
        const std::array<std::pair<float, float>, 3> pos{{{bx + 0.25f, 0.25f}, {bx + 1.25f, 0.25f}, {bx + 0.25f, 1.25f}}};
        const std::uint32_t p0xV1 = Bits(static_cast<float>(F32(c.p0Bits) + F32(c.p10Bits)));
        const std::array<std::uint32_t, 3> p0x{c.p0Bits, p0xV1, c.p0Bits};
        const std::array<std::uint32_t, 3> p0y{c.realP0, c.realP1, c.realP2};
        const std::array<std::uint32_t, 3> p0z{0u, 0u, c.p20Bits};
        const std::array<std::uint32_t, 3> p1x{0u, c.f16P10, 0u};
        const std::array<std::uint32_t, 3> p1y{c.realF16P0, c.realF16P1, c.realF16P0};
        for (std::uint32_t v = 0; v < 3u; ++v) {
            auto& dst = Vertices[k * 3u + v];
            dst.position = {toNdcX(pos[v].first), toNdcY(pos[v].second), 0.0f, 1.0f};
            dst.param0 = {p0x[v], p0y[v], p0z[v], 0u};
            dst.param1 = {p1x[v], p1y[v], 0u, 0u};
        }
    }
}

}

int main(int argc, char** argv) {
    try {
        BuildScene();
        const auto wave = argc > 1 ? static_cast<std::uint32_t>(std::stoul(argv[1])) : 32u;
        const auto rounding = argc > 2 ? static_cast<std::uint32_t>(std::stoul(argv[2])) : 1u;
        const bool integer = argc > 3 && std::stoul(argv[3]) != 0u;
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!device->Target().fragmentShaderBarycentricEnabled && !device->GeometryLimits()) {
            std::puts("skipped, the device has no fragmentShaderBarycentric and no geometryShader");
            return VulkanTestSkipped;
        }
        auto target = device->Target();
        if (!integer && std::ranges::find(target.supportedCapabilities, 10u) == target.supportedCapabilities.end()) {
            std::puts("skipped, the device has no Float64, so integer=0 would test the integer path");
            return VulkanTestSkipped;
        }
        std::vector<std::uint32_t> capabilities(target.supportedCapabilities.begin(), target.supportedCapabilities.end());
        if (integer) {
            std::erase(capabilities, 10u);
            target.supportedCapabilities = capabilities;
            target.featureDigestSealed = false;
        }
        RunDrawTest(*device, target, wave, rounding, integer, false);
        RunDrawTest(*device, target, wave, rounding, integer, true);
        std::cout << "pixel interp directed rounding wave=" << wave << " round=" << rounding << " integer=" << integer << " passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
