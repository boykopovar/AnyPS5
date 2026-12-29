#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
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

constexpr std::uint32_t Threads = 1024;
constexpr std::uint32_t LegacyOps = 16;

alignas(256) std::array<std::uint32_t, Threads * 4> Input{};
alignas(256) std::array<std::uint32_t, Threads * LegacyOps> Output{};

alignas(256) constexpr std::array<std::uint32_t, 41> LegacyComputeBody{
    0x34060084u, 0xe0381000u, 0x80000403u, 0xbf8c3f70u, 0x0e100b04u, 0xd5500009u, 0x041a0b04u, 0xd550000au,
    0x0c1a0b04u, 0xd550000bu, 0x141a0b04u, 0xd550000cu, 0x1c1a0b04u, 0xd550800du, 0x041a0b04u, 0xd550800eu,
    0x0c1a0b04u, 0xd56d6a0fu, 0x041a0b04u, 0xd5010010u, 0x01a90280u, 0xd5070011u, 0x08020b04u, 0xd5070012u,
    0x10020b04u, 0xd5070013u, 0x18020b04u, 0xd5078014u, 0x00020b04u, 0xd5078015u, 0x08020b04u, 0x34060086u,
    0xe0781000u, 0x80010803u, 0xe0781010u, 0x80010c03u, 0xe0781020u, 0x80011003u, 0x7e2c0280u, 0x7e2e0280u,
    0xe0781030u,
};

alignas(256) constexpr std::array<std::uint32_t, 43> LegacyCode{
    0x34060084u, 0xe0381000u, 0x80000403u, 0xbf8c3f70u, 0x0e100b04u, 0xd5500009u, 0x041a0b04u, 0xd550000au,
    0x0c1a0b04u, 0xd550000bu, 0x141a0b04u, 0xd550000cu, 0x1c1a0b04u, 0xd550800du, 0x041a0b04u, 0xd550800eu,
    0x0c1a0b04u, 0xd56d6a0fu, 0x041a0b04u, 0xd5010010u, 0x01a90280u, 0xd5070011u, 0x08020b04u, 0xd5070012u,
    0x10020b04u, 0xd5070013u, 0x18020b04u, 0xd5078014u, 0x00020b04u, 0xd5078015u, 0x08020b04u, 0x34060086u,
    0xe0781000u, 0x80010803u, 0xe0781010u, 0x80010c03u, 0xe0781020u, 0x80011003u, 0x7e2c0280u, 0x7e2e0280u,
    0xe0781030u, 0x80011403u, 0xbf810000u,
};

constexpr std::array<std::uint32_t, 32> Values{
    0x00000000u, 0x80000000u, 0x3f800000u, 0xbf800000u, 0x3f800001u, 0xbf800001u, 0x00000001u, 0x80000001u,
    0x00400000u, 0x80400000u, 0x007fffffu, 0x807fffffu, 0x00800000u, 0x80800000u, 0x00800001u, 0x1f800000u,
    0x20000000u, 0x20000003u, 0x207fffffu, 0x20800000u, 0x5f800000u, 0xdf800000u, 0x7f7fffffu, 0xff7fffffu,
    0x7f800000u, 0xff800000u, 0x7fc01234u, 0x7f801234u, 0x3f7ffffeu, 0xbf7ffffeu, 0x40000000u, 0xff7ffffeu,
};

struct LegacyCase {
    std::uint32_t a;
    std::uint32_t b;
    std::uint32_t c;
};

constexpr std::array<LegacyCase, 45> EdgeCases{{
    {0x3f800001u, 0x3f800001u, 0x3f800000u},
    {0xbf800001u, 0x3f800001u, 0x3f800000u},
    {0x3f7ffffeu, 0x00800001u, 0x3f800000u},
    {0xbf7ffffeu, 0x00800001u, 0x3f800000u},
    {0x3f400000u, 0x00800000u, 0x3f800000u},
    {0xbf400000u, 0x00800000u, 0x3f800000u},
    {0x7f7fffffu, 0x40000000u, 0x3f800000u},
    {0xff7fffffu, 0x40000000u, 0x3f800000u},
    {0x7f000000u, 0x40800000u, 0x00400000u},
    {0x3f800000u, 0x3f800000u, 0x00000000u},
    {0x3f800000u, 0xff7fffffu, 0x3f800000u},
    {0x00000000u, 0x7f800001u, 0x3f800000u},
    {0x00000000u, 0xff800000u, 0x3f800000u},
    {0x80000000u, 0x7fc00001u, 0x3f800000u},
    {0x7f800000u, 0x80000000u, 0x3f800000u},
    {0x7f801234u, 0xbf800000u, 0x3f800000u},
    {0x01000000u, 0x81000000u, 0x3f800000u},
    {0x7f7fffffu, 0x3f800000u, 0x3f800000u},
    {0xff7fffffu, 0x3f800000u, 0x3f800000u},
    {0x00800000u, 0x3f800000u, 0x3f800000u},
    {0x80800000u, 0x3f800000u, 0x3f800000u},
    {0x00400000u, 0x7f7fffffu, 0x60000000u},
    {0x80400000u, 0x7f7fffffu, 0x60000000u},
    {0x00000001u, 0x7f7fffffu, 0x60000000u},
    {0x00800000u, 0x7f7fffffu, 0x60000000u},
    {0x80800000u, 0x7f7fffffu, 0x60000000u},
    {0x1fffffffu, 0x7f7fffffu, 0x60000000u},
    {0x20000000u, 0x7f7fffffu, 0x60000000u},
    {0xa0000000u, 0x7f7fffffu, 0x60000000u},
    {0x20000003u, 0x7f7fffffu, 0x60000000u},
    {0xa0000003u, 0x7f7fffffu, 0x60000000u},
    {0x207fffffu, 0x7f7fffffu, 0x60000000u},
    {0x20800000u, 0x7f7fffffu, 0x60000000u},
    {0x00000001u, 0x00400000u, 0x00800000u},
    {0x80000001u, 0x00400000u, 0x00800000u},
    {0x5f800000u, 0x00400000u, 0x00800000u},
    {0xdf800000u, 0x00400000u, 0x00800000u},
    {0x7f7fffffu, 0x00800000u, 0x7f7fffffu},
    {0xff7fffffu, 0x00800000u, 0x7f7fffffu},
    {0x7f801234u, 0x3f800000u, 0x40000000u},
    {0x3f800000u, 0x7f801234u, 0x40000000u},
    {0x00000000u, 0x7f800000u, 0x00000000u},
    {0x00400000u, 0x3fffffffu, 0x3f800000u},
    {0x80400000u, 0x3fffffffu, 0x3f800000u},
    {0x00000001u, 0x4affffffu, 0x3f800000u},
}};

struct MeasuredScalarRow {
    std::uint32_t kind;
    std::uint32_t rounding;
    std::uint32_t denorm;
    bool ieee;
    std::uint32_t a;
    std::uint32_t b;
    std::uint32_t c;
    std::uint32_t omod;
    bool clamp;
    std::uint32_t expected;
};

constexpr std::array<MeasuredScalarRow, 35> MeasuredScalarRows{{
    {0u, 1u, 0u, false, 0x3f800001u, 0x3f800001u, 0u, 0u, false, 0x3f800003u},
    {0u, 1u, 0u, false, 0x3f7ffffeu, 0x00800001u, 0u, 0u, false, 0x00800000u},
    {0u, 2u, 0u, false, 0x3f7ffffeu, 0x00800001u, 0u, 0u, false, 0x00000000u},
    {0u, 2u, 3u, false, 0x3f7ffffeu, 0x00800001u, 0u, 0u, false, 0x007fffffu},
    {0u, 1u, 3u, false, 0xbf7ffffeu, 0x00800001u, 0u, 0u, false, 0x807fffffu},
    {0u, 1u, 0u, false, 0xbf7ffffeu, 0x00800001u, 0u, 0u, false, 0x80000000u},
    {0u, 2u, 0u, false, 0xbf7ffffeu, 0x00800001u, 0u, 0u, false, 0x80800000u},
    {0u, 1u, 3u, false, 0x7f000000u, 0x40800000u, 0u, 0u, false, 0x7f800000u},
    {0u, 2u, 3u, false, 0x7f000000u, 0x40800000u, 0u, 0u, false, 0x7f7fffffu},
    {0u, 1u, 3u, false, 0xff000000u, 0x40800000u, 0u, 0u, false, 0xff7fffffu},
    {0u, 2u, 3u, false, 0xff000000u, 0x40800000u, 0u, 0u, false, 0xff800000u},
    {0u, 2u, 0u, false, 0x00000000u, 0x7f800001u, 0u, 0u, false, 0x00000000u},
    {0u, 2u, 0u, false, 0x80000000u, 0xff800000u, 0u, 0u, false, 0x00000000u},
    {0u, 2u, 3u, false, 0x81000000u, 0x01000000u, 0u, 0u, false, 0x80000001u},
    {0u, 1u, 1u, false, 0x00400000u, 0x3fffffffu, 0u, 0u, false, 0x00000000u},
    {0u, 2u, 1u, false, 0x80400000u, 0x3fffffffu, 0u, 0u, false, 0x80000000u},
    {0u, 1u, 1u, false, 0x00000001u, 0x4affffffu, 0u, 0u, false, 0x00000000u},
    {1u, 1u, 1u, false, 0x7f000000u, 0x40800000u, 0x00400000u, 0u, false, 0x7f800000u},
    {1u, 2u, 2u, false, 0x7f000000u, 0x40800000u, 0x00400000u, 0u, false, 0xff7fffffu},
    {1u, 1u, 1u, false, 0x3f800000u, 0x3f800000u, 0x00000000u, 0u, false, 0xff7fffffu},
    {1u, 1u, 1u, false, 0x3f800000u, 0x3f800000u, 0x00000000u, 1u, false, 0xff7fffffu},
    {1u, 2u, 1u, false, 0x3f800000u, 0x3f800000u, 0x00000000u, 1u, false, 0xff800000u},
    {1u, 1u, 1u, false, 0x3f800000u, 0x3f800000u, 0x00000000u, 3u, false, 0xfeffffffu},
    {1u, 1u, 1u, false, 0x3f800000u, 0x3f800000u, 0x00000000u, 0u, true, 0x00000000u},
    {1u, 1u, 1u, false, 0x7f7fffffu, 0x3f800000u, 0x3f800000u, 1u, false, 0x7f800000u},
    {1u, 2u, 2u, false, 0x7f7fffffu, 0x3f800000u, 0x3f800000u, 1u, false, 0x7f7fffffu},
    {2u, 1u, 1u, false, 0x00400000u, 0x7f7fffffu, 0x60000000u, 0u, false, 0x7f800000u},
    {2u, 2u, 1u, false, 0x00400000u, 0x7f7fffffu, 0x60000000u, 0u, false, 0x7f7fffffu},
    {2u, 1u, 1u, false, 0x80400000u, 0x7f7fffffu, 0x60000000u, 0u, false, 0xff7fffffu},
    {2u, 2u, 1u, false, 0x80400000u, 0x7f7fffffu, 0x60000000u, 0u, false, 0xff800000u},
    {2u, 1u, 3u, false, 0x20000003u, 0x7f7fffffu, 0x60000000u, 0u, false, 0x00400001u},
    {2u, 1u, 3u, false, 0x207fffffu, 0x7f7fffffu, 0x60000000u, 0u, false, 0x007fffffu},
    {2u, 1u, 0u, false, 0x207fffffu, 0x7f7fffffu, 0x60000000u, 0u, false, 0x00000000u},
    {2u, 2u, 3u, false, 0x5f800000u, 0x00400000u, 0x00800000u, 0u, false, 0x7f7fffffu},
    {2u, 1u, 3u, true, 0x7f801234u, 0x3f800000u, 0x40000000u, 0u, false, 0x7f801234u},
}};

std::uint32_t Magnitude(std::uint32_t value) { return value & 0x7fffffffu; }
bool IsNan(std::uint32_t value) { return Magnitude(value) > 0x7f800000u; }
bool IsInfinity(std::uint32_t value) { return Magnitude(value) == 0x7f800000u; }
std::uint32_t Flush(std::uint32_t value) { return Magnitude(value) < 0x00800000u ? value & 0x80000000u : value; }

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

std::uint32_t ApplyModifiers(std::uint32_t bits, std::uint32_t rounding, std::uint32_t denorm, bool ieee, bool dx10Clamp, std::uint32_t omod, bool clamp) {
    if (omod != 0u && !ieee && (denorm & 2u) == 0u) {
        const std::uint32_t mag = Magnitude(bits);
        const std::uint32_t sign = bits & 0x80000000u;
        if (mag < 0x00800000u) {
            bits = 0u;
        } else if (mag <= 0x7f7fffffu) {
            if (omod == 3u) {
                bits = mag < 0x01000000u ? sign : bits - 0x00800000u;
            } else {
                const std::uint32_t step = omod == 1u ? 0x00800000u : 0x01000000u;
                bits = mag < 0x7f800000u - step ? bits + step : OverflowBits(sign, rounding);
            }
        }
    }
    if (clamp) {
        if (IsNan(bits)) return dx10Clamp ? 0u : bits;
        const float value = std::bit_cast<float>(bits);
        if (value <= 0.0f) return 0u;
        if (value >= 1.0f) return 0x3f800000u;
    }
    return bits;
}

std::uint32_t MulProductF32(std::uint32_t lhs, std::uint32_t rhs, std::uint32_t rounding, std::uint32_t denorm) {
    const std::uint32_t sign = (lhs ^ rhs) & 0x80000000u;
    const double product = F32(lhs) * F32(rhs);
    if (std::isinf(static_cast<float>(product))) return OverflowBits(sign, rounding);
    const bool negative = sign != 0u;
    const float nearest = static_cast<float>(product);
    const double residual = product - static_cast<double>(nearest);
    const float below = residual >= 0.0 ? nearest : std::nextafterf(nearest, -std::numeric_limits<float>::infinity());
    const float above = residual > 0.0 ? std::nextafterf(nearest, std::numeric_limits<float>::infinity()) : nearest;
    const float picked = rounding == 0u ? nearest : (rounding == 1u ? above : (rounding == 2u ? below : (negative ? above : below)));
    std::uint32_t result = Bits(picked);
    if (Magnitude(result) == 0u) result = sign;
    if ((denorm & 2u) == 0u) {
        const double magnitude = std::abs(product);
        if (magnitude < 0x1.0p-126) {
            const double edge = 0x1.fffffep-127;
            bool keep = false;
            switch (rounding) {
            case 0u: keep = magnitude >= edge + 0x1.0p-151; break;
            case 1u: keep = !negative && magnitude > edge; break;
            case 2u: keep = negative && magnitude > edge; break;
            default: keep = false; break;
            }
            result = keep ? (sign | 0x00800000u) : sign;
        }
    }
    return result;
}

std::uint32_t ExpectedMulLegacy(std::uint32_t a, std::uint32_t b, std::uint32_t rounding, std::uint32_t denorm, bool ieee, bool dx10Clamp, std::uint32_t omod, bool clamp) {
    if ((denorm & 1u) == 0u) {
        a = Flush(a);
        b = Flush(b);
    }
    std::uint32_t base = 0u;
    if (Magnitude(a) != 0u && Magnitude(b) != 0u) {
        if (IsNan(a)) base = a | (ieee ? 0x00400000u : 0u);
        else if (IsNan(b)) base = b | (ieee ? 0x00400000u : 0u);
        else if (IsInfinity(a) || IsInfinity(b)) base = ((a ^ b) & 0x80000000u) | 0x7f800000u;
        else base = MulProductF32(a, b, rounding, denorm);
    }
    return ApplyModifiers(base, rounding, denorm, ieee, dx10Clamp, omod, clamp);
}

std::uint32_t ExpectedMullit(std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t rounding, std::uint32_t denorm, bool ieee, bool dx10Clamp, std::uint32_t omod, bool clamp) {
    if ((denorm & 1u) == 0u) {
        a = Flush(a);
        b = Flush(b);
        c = Flush(c);
    }
    std::uint32_t base = 0u;
    if (IsNan(b) || IsNan(c) || (c & 0x80000000u) != 0u || Magnitude(c) == 0u || b > 0xff7ffffeu) {
        base = 0xff7fffffu;
    } else if (Magnitude(a) == 0u || Magnitude(b) == 0u) {
        base = 0u;
    } else if (IsNan(a)) {
        base = a | (ieee ? 0x00400000u : 0u);
    } else if (IsInfinity(a) || IsInfinity(b)) {
        base = ((a ^ b) & 0x80000000u) | 0x7f800000u;
    } else {
        base = MulProductF32(a, b, rounding, denorm);
    }
    return ApplyModifiers(base, rounding, denorm, ieee, dx10Clamp, omod, clamp);
}

std::pair<std::uint32_t, std::uint32_t> ExpectedDivScale(std::uint32_t value, std::uint32_t denom, std::uint32_t numer, std::uint32_t rounding, std::uint32_t denorm) {
    if ((denorm & 1u) == 0u) {
        value = Flush(value);
        denom = Flush(denom);
        numer = Flush(numer);
    }
    const auto expOf = [](std::uint32_t word) { return static_cast<std::int32_t>((word >> 23u) & 0xffu); };
    const std::int32_t dExp = expOf(denom);
    const std::int32_t nExp = expOf(numer);
    const std::int32_t diff = nExp - dExp;
    const bool nearMax = diff >= 96;
    const bool nearMin = diff <= -96;
    const bool denomDenorm = dExp == 0;
    const bool denomHuge = dExp >= 253;
    const bool numerTiny = nExp <= 24;
    const bool isDenom = value == denom;
    const bool scaleUp = (nearMax && isDenom) || (!nearMax && denomDenorm) ||
        (!nearMax && !denomDenorm && !denomHuge && ((nearMin && !isDenom) || (!nearMin && numerTiny)));
    const bool scaleDown = !nearMax && !denomDenorm && denomHuge && (!nearMin || isDenom);
    const std::uint32_t vcc = (nearMax || (!denomDenorm && nearMin)) ? 1u : 0u;
    if (Magnitude(denom) == 0u || Magnitude(numer) == 0u) return {0xffc00000u, vcc};
    if (IsNan(value)) return {value, vcc};
    const std::uint32_t mag = Magnitude(value);
    const std::uint32_t sign = value & 0x80000000u;
    std::uint32_t out = value;
    if (scaleUp) {
        if (!IsInfinity(value)) {
            out = mag >= 0x5f800000u ? OverflowBits(sign, rounding) : Bits(static_cast<float>(F32(value) * 18446744073709551616.0));
        }
    } else if (scaleDown) {
        if (mag != 0u && !IsInfinity(value)) {
            if (mag < 0x20000000u) {
                out = OverflowBits(sign, rounding);
            } else if (mag < 0x20800000u) {
                out = (denorm & 2u) == 0u ? sign : (sign | ((0x00800000u | (value & 0x007fffffu)) >> 1u));
            } else {
                out = Bits(static_cast<float>(F32(value) * 5.42101086242752217e-20));
            }
        }
    } else if ((denorm & 2u) == 0u && mag < 0x00800000u) {
        out = sign;
    }
    return {out, vcc};
}

std::array<std::uint32_t, 4> Descriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

void VerifyPinnedReference() {
    for (const auto& row : MeasuredScalarRows) {
        const std::uint32_t actual = row.kind == 0u
            ? ExpectedMulLegacy(row.a, row.b, row.rounding, row.denorm, row.ieee, false, row.omod, row.clamp)
            : (row.kind == 1u
                ? ExpectedMullit(row.a, row.b, row.c, row.rounding, row.denorm, row.ieee, false, row.omod, row.clamp)
                : ExpectedDivScale(row.a, row.b, row.c, row.rounding, row.denorm).first);
        if (actual != row.expected) {
            std::printf("pinned reference mismatch kind=%u r=%u d=%u a=%08x b=%08x c=%08x actual=%08x expected=%08x\n",
                row.kind, row.rounding, row.denorm, row.a, row.b, row.c, actual, row.expected);
            throw std::runtime_error("pinned hardware reference mismatch");
        }
    }
}

void RunLegacyMatrix(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, std::uint32_t wave,
                     std::uint32_t rounding, bool integer, bool runtimeMode) {
    if (runtimeMode && rounding == 0u) return;
    std::vector<std::uint32_t> codeVector;
    if (runtimeMode) {
        codeVector.push_back(0xbfa40000u | rounding);
        codeVector.insert(codeVector.end(), LegacyComputeBody.begin(), LegacyComputeBody.end());
        codeVector.push_back(0x80011403u);
        codeVector.push_back(0xbf810000u);
    } else {
        codeVector.assign(LegacyCode.begin(), LegacyCode.end());
    }
    alignas(256) std::array<std::uint32_t, 64> alignedCode{};
    std::copy(codeVector.begin(), codeVector.end(), alignedCode.begin());
    const std::span<const std::uint32_t> code(alignedCode.data(), codeVector.size());
    std::vector<std::uint32_t> userData(8);
    const auto inputDesc = Descriptor(Input.data(), sizeof(Input));
    const auto outputDesc = Descriptor(Output.data(), sizeof(Output));
    std::copy(inputDesc.begin(), inputDesc.end(), userData.begin());
    std::copy(outputDesc.begin(), outputDesc.end(), userData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    const std::uint32_t codeRound = runtimeMode ? 0u : rounding;
    for (const std::uint32_t denorm : {0u, 1u, 2u, 3u}) {
        if (denorm != 0u && (!target.float32DenormPreserve || (denorm != 3u && target.float32FlushToZero))) continue;
        for (const bool ieee : {false, true}) {
            for (const bool dx10Clamp : {false, true}) {
                if (runtimeMode && (denorm != 0u && denorm != 3u)) continue;
                if (runtimeMode && dx10Clamp) continue;
                ShaderRecompiler::RecompileRequest request{
                    {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
                    {wave, 0, userData, compute, std::nullopt, std::nullopt, memory},
                    target,
                    {0, 0, 0, 128}
                };
                request.useCache = false;
                request.context.floatMode = ShaderRecompiler::ShaderFloatMode{(denorm << 4u) | codeRound, dx10Clamp, ieee, false};
                const auto compiled = ShaderRecompiler::Recompile(request);
                Output.fill(0xdeadbeefu);
                device.Dispatch(compiled, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
                device.WaitIdle();
                for (std::uint32_t tid = 0; tid < Threads; ++tid) {
                    const std::uint32_t a = Input[tid * 4u];
                    const std::uint32_t b = Input[tid * 4u + 1u];
                    const std::uint32_t c = Input[tid * 4u + 2u];
                    const std::array<std::uint32_t, 14> expected{
                        ExpectedMulLegacy(a, b, rounding, denorm, ieee, dx10Clamp, 0u, false),
                        ExpectedMullit(a, b, c, rounding, denorm, ieee, dx10Clamp, 0u, false),
                        ExpectedMullit(a, b, c, rounding, denorm, ieee, dx10Clamp, 1u, false),
                        ExpectedMullit(a, b, c, rounding, denorm, ieee, dx10Clamp, 2u, false),
                        ExpectedMullit(a, b, c, rounding, denorm, ieee, dx10Clamp, 3u, false),
                        ExpectedMullit(a, b, c, rounding, denorm, ieee, dx10Clamp, 0u, true),
                        ExpectedMullit(a, b, c, rounding, denorm, ieee, dx10Clamp, 1u, true),
                        ExpectedDivScale(a, b, c, rounding, denorm).first,
                        ExpectedDivScale(a, b, c, rounding, denorm).second,
                        ExpectedMulLegacy(a, b, rounding, denorm, ieee, dx10Clamp, 1u, false),
                        ExpectedMulLegacy(a, b, rounding, denorm, ieee, dx10Clamp, 2u, false),
                        ExpectedMulLegacy(a, b, rounding, denorm, ieee, dx10Clamp, 3u, false),
                        ExpectedMulLegacy(a, b, rounding, denorm, ieee, dx10Clamp, 0u, true),
                        ExpectedMulLegacy(a, b, rounding, denorm, ieee, dx10Clamp, 1u, true),
                    };
                    for (std::uint32_t op = 0; op < 14u; ++op) {
                        const std::uint32_t actual = Output[tid * LegacyOps + op];
                        if (actual != expected[op]) {
                            std::printf("remaining scalar mismatch int=%u wave=%u rt=%u round=%u denorm=%u ieee=%u dx10=%u tid=%u op=%u a=%08x b=%08x c=%08x actual=%08x expected=%08x\n",
                                integer, wave, runtimeMode, rounding, denorm, ieee, dx10Clamp, tid, op, a, b, c, actual, expected[op]);
                            throw std::runtime_error("remaining f32 directed rounding scalar mismatch");
                        }
                    }
                }
            }
        }
    }
}

}

int main(int argc, char** argv) {
    try {
        VerifyPinnedReference();
        const auto wave = argc > 1 ? static_cast<std::uint32_t>(std::stoul(argv[1])) : 32u;
        const auto rounding = argc > 2 ? static_cast<std::uint32_t>(std::stoul(argv[2])) : 1u;
        const bool integer = argc > 3 && std::stoul(argv[3]) != 0u;
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        auto target = device->Target();
        if (target.maxWorkgroupSize[0] < Threads || target.maxWorkgroupInvocations < Threads) return VulkanTestSkipped;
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
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            Input[tid * 4u] = Values[tid % Values.size()];
            Input[tid * 4u + 1u] = Values[(tid / Values.size()) % Values.size()];
            Input[tid * 4u + 2u] = Values[(tid * 13u + 7u) % Values.size()];
            Input[tid * 4u + 3u] = 0u;
        }
        for (std::uint32_t tid = 0; tid < EdgeCases.size(); ++tid) {
            Input[tid * 4u] = EdgeCases[tid].a;
            Input[tid * 4u + 1u] = EdgeCases[tid].b;
            Input[tid * 4u + 2u] = EdgeCases[tid].c;
        }
        RunLegacyMatrix(*device, target, wave, rounding, integer, false);
        RunLegacyMatrix(*device, target, wave, rounding, integer, true);
        std::cout << "remaining f32 directed rounding wave=" << wave << " round=" << rounding << " integer=" << integer << " passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
