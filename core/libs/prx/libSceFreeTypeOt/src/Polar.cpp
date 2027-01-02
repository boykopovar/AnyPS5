// Derived from FreeType src/base/fttrigon.c (FreeType 2.4.11, commit c6a66b49e64e9a21c013f23c867d238cf1aa98cb).
// Copyright 2001-2005, 2012 by David Turner, Robert Wilhelm, and Werner Lemberg.
// This file is part of the FreeType project, and may only be used, modified, and distributed
// under the terms of the FreeType project license, LICENSE.TXT. By continuing to use, modify,
// or distribute this file you indicate that you have read the license and understand and accept it fully.

#include "prx/libSceFreeTypeOt/include/Polar.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

using namespace FreeType;

namespace {

constexpr std::int64_t AnglePi = 180ll << 16;
constexpr std::int64_t AnglePi2 = 90ll << 16;
constexpr std::int64_t Angle2Pi = 360ll << 16;
constexpr std::uint64_t TrigScale = 0x9B74EDA8;
constexpr std::int64_t TrigCoscale = 0x26DD3B6A;
constexpr int NormalBits = 27;
constexpr std::array<std::int64_t, 23> ArctanTable{
    2949120, 1740967, 919879, 466945, 234379, 117304, 58666, 29335, 14668, 7334, 3667, 1833,
    917, 458, 229, 115, 57, 29, 14, 7, 4, 2, 1};

[[noreturn]] void SignedOverflow(const char* function) {
    throw std::runtime_error(std::string(function) + ": signed 64-bit overflow, undefined in FreeType 2.4.11, is not implemented");
}

std::uint64_t Magnitude(std::int64_t value, const char* function) {
    if (value == std::numeric_limits<std::int64_t>::min()) SignedOverflow(function);
    return value < 0 ? 0 - static_cast<std::uint64_t>(value) : static_cast<std::uint64_t>(value);
}

std::int64_t ShiftLeft(std::int64_t value, int shift) {
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(value) << shift);
}

struct Normalized {
    GuestVector vector;
    int shift;
};

Normalized Prenorm(const GuestVector& vector, const char* function) {
    const std::uint64_t z = Magnitude(vector.x, function) | Magnitude(vector.y, function);
    const int msb = z == 0 ? 0 : std::min(static_cast<int>(std::bit_width(z)) - 1, 31);
    if (msb <= NormalBits) {
        const int shift = NormalBits - msb;
        return {{ShiftLeft(vector.x, shift), ShiftLeft(vector.y, shift)}, shift};
    }
    const int shift = msb - NormalBits;
    return {{vector.x >> shift, vector.y >> shift}, -shift};
}

GuestVector PseudoRotate(GuestVector vector, std::int64_t angle) {
    __int128 theta = angle;
    __int128 halfTurns = 0;
    if (theta <= -AnglePi2) {
        halfTurns = (-AnglePi2 - theta) / AnglePi + 1;
        theta += halfTurns * AnglePi;
    } else if (theta > AnglePi2) {
        halfTurns = (theta - AnglePi2 - 1) / AnglePi + 1;
        theta -= halfTurns * AnglePi;
    }
    std::int64_t x = vector.x;
    std::int64_t y = vector.y;
    if ((halfTurns & 1) != 0) {
        x = -x;
        y = -y;
    }
    auto remaining = static_cast<std::int64_t>(theta);
    for (std::size_t i = 0; i < ArctanTable.size(); ++i) {
        const std::int64_t xShifted = x >> i;
        const std::int64_t yShifted = y >> i;
        if (remaining < 0) {
            x += yShifted;
            y -= xShifted;
            remaining += ArctanTable[i];
        } else {
            x -= yShifted;
            y += xShifted;
            remaining -= ArctanTable[i];
        }
    }
    return {x, y};
}

GuestVector PseudoPolarize(GuestVector vector) {
    std::int64_t x = vector.x;
    std::int64_t y = vector.y;
    std::int64_t theta = 0;
    if (x < 0) {
        x = -x;
        y = -y;
        theta = AnglePi;
    }
    if (y > 0) theta = -theta;
    for (std::size_t i = 0; i < ArctanTable.size(); ++i) {
        const std::int64_t xShifted = x >> i;
        const std::int64_t yShifted = y >> i;
        if (y > 0) {
            x += yShifted;
            y -= xShifted;
            theta += ArctanTable[i];
        } else {
            x -= yShifted;
            y += xShifted;
            theta -= ArctanTable[i];
        }
    }
    theta = theta >= 0 ? (theta + 16) & ~std::int64_t{31} : -((-theta + 16) & ~std::int64_t{31});
    return {x, theta};
}

std::int64_t Downscale(std::int64_t value, const char* function) {
    const std::uint64_t magnitude = Magnitude(value, function);
    if (magnitude > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) / TrigScale) SignedOverflow(function);
    const std::int64_t scaled = static_cast<std::int64_t>(magnitude * TrigScale + 0x100000000ull) >> 32;
    return value >= 0 ? scaled : -scaled;
}

std::int64_t Trivial(std::int64_t value, const char* function) {
    return static_cast<std::int64_t>(Magnitude(value, function));
}

GuestVector Rotated(const GuestVector& vector, std::int64_t angle, const char* function) {
    if (angle == 0 || (vector.x == 0 && vector.y == 0)) return vector;
    const Normalized normalized = Prenorm(vector, function);
    const GuestVector rotated = PseudoRotate(normalized.vector, angle);
    const int shift = normalized.shift;
    const GuestVector scaled{Downscale(rotated.x, function), Downscale(rotated.y, function)};
    if (shift > 0) {
        const std::int64_t half = std::int64_t{1} << (shift - 1);
        return GuestVector{(scaled.x + half + (scaled.x >> 63)) >> shift, (scaled.y + half + (scaled.y >> 63)) >> shift};
    }
    return GuestVector{ShiftLeft(scaled.x, -shift), ShiftLeft(scaled.y, -shift)};
}

GuestVector UnitRotated(std::int64_t angle) {
    return PseudoRotate({TrigCoscale >> 2, 0}, angle);
}

std::int64_t Cosine(std::int64_t angle) {
    return UnitRotated(angle).x / (1 << 12);
}

std::int64_t DivFix(std::int64_t a, std::int64_t b) {
    const bool negative = (a < 0) != (b < 0);
    const std::int64_t numerator = a < 0 ? -a : a;
    const std::int64_t denominator = b < 0 ? -b : b;
    const std::uint32_t quotient = denominator == 0 ? 0x7FFFFFFF : static_cast<std::uint32_t>(((numerator << 16) + (denominator >> 1)) / denominator);
    return negative ? -static_cast<std::int64_t>(quotient) : static_cast<std::int64_t>(quotient);
}

bool GuestWritable(void* destination, std::size_t bytes) {
    const int savedErrno = errno;
    bool writable = false;
    {
        const GuestArena::HostWrite guard(destination, bytes);
        writable = guard.Open() && GuestWritable_nid_no_patch(destination, bytes);
    }
    errno = savedErrno;
    return writable;
}

}

namespace FreeType {

std::int64_t OtVectorLength(const GuestVector& vector, const char* function) {
    if (vector.x == 0) return Trivial(vector.y, function);
    if (vector.y == 0) return Trivial(vector.x, function);
    const Normalized normalized = Prenorm(vector, function);
    const GuestVector polar = PseudoPolarize(normalized.vector);
    const int shift = normalized.shift;
    const std::int64_t scaled = Downscale(polar.x, function);
    return shift > 0 ? (scaled + (std::int64_t{1} << (shift - 1))) >> shift : ShiftLeft(scaled, -shift);
}

GuestVector OtVectorFromPolar(std::int64_t length, std::int64_t angle, const char* function) {
    return Rotated({length, 0}, angle, function);
}

std::int64_t OtAtan2(std::int64_t x, std::int64_t y, const char* function) {
    if (x == 0 && y == 0) return 0;
    return PseudoPolarize(Prenorm({x, y}, function).vector).y;
}

}

extern "C" {

std::int64_t APS5_VABI sceFreeTypeOtVectorLength_nid_no_patch(GuestVector* vector) {
    if (!vector) GuestFault_nid_no_patch(__func__);
    GuestVector localVector{};
    if (!GuestCopyIn_nid_no_patch(&localVector, vector, sizeof(localVector))) GuestFault_nid_no_patch(__func__);
    return OtVectorLength(localVector, __func__);
}
APS5_EXPORT("1jmC2QcpRl0", sceFreeTypeOtVectorLength_nid_no_patch);

void APS5_VABI sceFreeTypeOtVectorPolarize_nid_no_patch(GuestVector* vector, std::int64_t* length, std::int64_t* angle) {
    if (!vector) GuestFault_nid_no_patch(__func__);
    GuestVector localVector{};
    if (!GuestCopyIn_nid_no_patch(&localVector, vector, sizeof(localVector))) GuestFault_nid_no_patch(__func__);
    if (localVector.x == 0 && localVector.y == 0) return;
    if (!length || !angle || !GuestWritable(length, sizeof(*length)) || !GuestWritable(angle, sizeof(*angle))) GuestFault_nid_no_patch(__func__);
    const Normalized normalized = Prenorm(localVector, __func__);
    const GuestVector polar = PseudoPolarize(normalized.vector);
    const int shift = normalized.shift;
    const std::int64_t scaled = Downscale(polar.x, __func__);
    const std::int64_t result = shift >= 0 ? scaled >> shift : ShiftLeft(scaled, -shift);
    if (!GuestCopyOut_nid_no_patch(length, &result, sizeof(result))) GuestFault_nid_no_patch(__func__);
    if (!GuestCopyOut_nid_no_patch(angle, &polar.y, sizeof(polar.y))) GuestFault_nid_no_patch(__func__);
}
APS5_EXPORT("HMcNe70D9TI", sceFreeTypeOtVectorPolarize_nid_no_patch);

void APS5_VABI sceFreeTypeOtVectorFromPolar_nid_no_patch(GuestVector* vector, std::int64_t length, std::int64_t angle) {
    if (!vector || !GuestWritable(vector, sizeof(*vector))) GuestFault_nid_no_patch(__func__);
    const GuestVector rotated = OtVectorFromPolar(length, angle, __func__);
    if (!GuestCopyOut_nid_no_patch(vector, &rotated, sizeof(rotated))) GuestFault_nid_no_patch(__func__);
}
APS5_EXPORT("2rmvbvOCyjY", sceFreeTypeOtVectorFromPolar_nid_no_patch);

void APS5_VABI sceFreeTypeOtVectorRotate_nid_no_patch(GuestVector* vector, std::int64_t angle) {
    if (!vector) GuestFault_nid_no_patch(__func__);
    GuestVector localVector{};
    if (!GuestCopyIn_nid_no_patch(&localVector, vector, sizeof(localVector))) GuestFault_nid_no_patch(__func__);
    if (angle == 0 || (localVector.x == 0 && localVector.y == 0)) return;
    if (!GuestWritable(vector, sizeof(*vector))) GuestFault_nid_no_patch(__func__);
    const GuestVector rotated = Rotated(localVector, angle, __func__);
    if (!GuestCopyOut_nid_no_patch(vector, &rotated, sizeof(rotated))) GuestFault_nid_no_patch(__func__);
}
APS5_EXPORT("6wJwUIVwAxg", sceFreeTypeOtVectorRotate_nid_no_patch);

std::int64_t APS5_VABI sceFreeTypeOtCos_nid_no_patch(std::int64_t angle) {
    return Cosine(angle);
}
APS5_EXPORT("yD4-QaNSink", sceFreeTypeOtCos_nid_no_patch);

std::int64_t APS5_VABI sceFreeTypeOtSin_nid_no_patch(std::int64_t angle) {
    const __int128 complement = static_cast<__int128>(AnglePi2) - angle;
    if (complement > std::numeric_limits<std::int64_t>::max()) SignedOverflow(__func__);
    return Cosine(static_cast<std::int64_t>(complement));
}
APS5_EXPORT("L1uHkWTazkI", sceFreeTypeOtSin_nid_no_patch);

std::int64_t APS5_VABI sceFreeTypeOtTan_nid_no_patch(std::int64_t angle) {
    const GuestVector rotated = UnitRotated(angle);
    return DivFix(rotated.y, rotated.x);
}
APS5_EXPORT("dojyaLKzKN0", sceFreeTypeOtTan_nid_no_patch);

void APS5_VABI sceFreeTypeOtVectorUnit_nid_no_patch(GuestVector* vector, std::int64_t angle) {
    if (!vector) return;
    GuestArena::HostWrite write(vector, sizeof(*vector));
    if (!write.Open() || !GuestWritable_nid_no_patch(vector, sizeof(*vector))) return;
    const GuestVector rotated = UnitRotated(angle);
    const GuestVector unit{rotated.x >> 12, rotated.y >> 12};
    GuestCopyOut_nid_no_patch(vector, &unit, sizeof(unit));
}
APS5_EXPORT("3WpTQrvGUcU", sceFreeTypeOtVectorUnit_nid_no_patch);

std::int64_t APS5_VABI sceFreeTypeOtAngleDiff_nid_no_patch(std::int64_t first, std::int64_t second) {
    const __int128 difference = static_cast<__int128>(second) - first;
    if (difference < std::numeric_limits<std::int64_t>::min() || difference > std::numeric_limits<std::int64_t>::max()) SignedOverflow(__func__);
    std::int64_t delta = static_cast<std::int64_t>(difference) % Angle2Pi;
    if (delta < 0) delta += Angle2Pi;
    if (delta > AnglePi) delta -= Angle2Pi;
    return delta;
}
APS5_EXPORT("D1l8+Bu+-Y8", sceFreeTypeOtAngleDiff_nid_no_patch);

}
