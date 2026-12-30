// Adapted from FreeType 2.15.0 src/base/fttrigon.c (commit 37515cf56ba3349656049edbed89ffc6f6466f2d).
/****************************************************************************
 *
 * fttrigon.c
 *
 *   FreeType trigonometric functions (body).
 *
 * Copyright (C) 2001-2026 by
 * David Turner, Robert Wilhelm, and Werner Lemberg.
 *
 * This file is part of the FreeType project, and may only be used,
 * modified, and distributed under the terms of the FreeType project
 * license, LICENSE.TXT.  By continuing to use, modify, or distribute
 * this file you indicate that you have read the license and
 * understand and accept it fully.
 *
 */

#include "prx/libSceFreeType/include/GuestFreeType.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRIGONOMETRY_H

#include <bit>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

using namespace FreeType;

namespace {

constexpr std::int64_t TrigScale = 0xDBD95B16LL;
constexpr int TrigSafeMsb = 29;
constexpr int TrigMaxIters = 23;
constexpr std::int64_t AnglePi4 = 45LL << 16;
constexpr std::int64_t AnglePi2 = 90LL << 16;
constexpr std::int64_t AnglePi = 180LL << 16;
constexpr std::int64_t Angle2Pi = 360LL << 16;
constexpr std::int64_t ArctanTable[TrigMaxIters] = {
    1740967, 919879, 466945, 234379, 117304, 58666, 29335, 14668, 7334, 3667, 1833, 917,
    458, 229, 115, 57, 29, 14, 7, 4, 2, 1};

[[noreturn]] void SignedOverflow(const char* function) {
    throw std::runtime_error(std::string(function) + ": signed 64-bit overflow, undefined in FreeType 2.15.0, is not implemented");
}

std::int64_t Wrap64(std::uint64_t value) {
    return std::bit_cast<std::int64_t>(value);
}

std::uint64_t Magnitude(std::int64_t value, const char* function) {
    if (value == std::numeric_limits<std::int64_t>::min()) SignedOverflow(function);
    return value < 0 ? 0 - static_cast<std::uint64_t>(value) : static_cast<std::uint64_t>(value);
}

std::int64_t Negate(std::int64_t value, const char* function) {
    if (value == std::numeric_limits<std::int64_t>::min()) SignedOverflow(function);
    return -value;
}

std::int64_t Add(std::int64_t first, std::int64_t second, const char* function) {
    const __int128 sum = static_cast<__int128>(first) + second;
    if (sum < std::numeric_limits<std::int64_t>::min() || sum > std::numeric_limits<std::int64_t>::max()) SignedOverflow(function);
    return static_cast<std::int64_t>(sum);
}

std::int64_t ShiftLeft(std::int64_t value, int shift) {
    return Wrap64(static_cast<std::uint64_t>(value) << shift);
}

int Msb32(std::uint32_t value, const char* function) {
    if (value == 0) throw std::runtime_error(std::string(function) + ": zero FT_MSB argument, undefined in FreeType 2.15.0, is not implemented");
    return 31 - std::countl_zero(value);
}

int Prenorm(GuestVector& vector, const char* function) {
    const std::uint64_t x = Magnitude(vector.x, function);
    const std::uint64_t y = Magnitude(vector.y, function);
    int shift = Msb32(static_cast<std::uint32_t>(x | y), function);
    if (shift <= TrigSafeMsb) {
        shift = TrigSafeMsb - shift;
        const __int128 shiftedX = static_cast<__int128>(vector.x) << shift;
        const __int128 shiftedY = static_cast<__int128>(vector.y) << shift;
        if (shiftedX < std::numeric_limits<std::int64_t>::min() || shiftedX > std::numeric_limits<std::int64_t>::max() ||
            shiftedY < std::numeric_limits<std::int64_t>::min() || shiftedY > std::numeric_limits<std::int64_t>::max()) {
            SignedOverflow(function);
        }
        vector.x = static_cast<std::int64_t>(shiftedX);
        vector.y = static_cast<std::int64_t>(shiftedY);
    } else {
        shift -= TrigSafeMsb;
        vector.x >>= shift;
        vector.y >>= shift;
        shift = -shift;
    }
    return shift;
}

void PseudoRotate(GuestVector& vector, std::int64_t theta, const char* function) {
    std::int64_t x = vector.x;
    std::int64_t y = vector.y;
    while (theta < -AnglePi4) {
        const std::int64_t temp = y;
        y = Negate(x, function);
        x = temp;
        theta += AnglePi2;
    }
    while (theta > AnglePi4) {
        const std::int64_t temp = Negate(y, function);
        y = x;
        x = temp;
        theta -= AnglePi2;
    }
    std::int64_t b = 1;
    for (int i = 1; i < TrigMaxIters; ++i, b <<= 1) {
        const std::int64_t xShifted = Add(x, b, function) >> i;
        const std::int64_t yShifted = Add(y, b, function) >> i;
        if (theta < 0) {
            const std::int64_t temp = Add(x, yShifted, function);
            y = Add(y, Negate(xShifted, function), function);
            x = temp;
            theta += ArctanTable[i - 1];
        } else {
            const std::int64_t temp = Add(x, Negate(yShifted, function), function);
            y = Add(y, xShifted, function);
            x = temp;
            theta -= ArctanTable[i - 1];
        }
    }
    vector = {x, y};
}

void PseudoPolarize(GuestVector& vector, const char* function) {
    std::int64_t x = vector.x;
    std::int64_t y = vector.y;
    std::int64_t theta = 0;
    if (y > x) {
        if (y > Negate(x, function)) {
            theta = AnglePi2;
            const std::int64_t temp = y;
            y = Negate(x, function);
            x = temp;
        } else {
            theta = y > 0 ? AnglePi : -AnglePi;
            x = Negate(x, function);
            y = Negate(y, function);
        }
    } else {
        if (y < Negate(x, function)) {
            theta = -AnglePi2;
            const std::int64_t temp = Negate(y, function);
            y = x;
            x = temp;
        } else {
            theta = 0;
        }
    }
    std::int64_t b = 1;
    for (int i = 1; i < TrigMaxIters; ++i, b <<= 1) {
        const std::int64_t xShifted = Add(x, b, function) >> i;
        const std::int64_t yShifted = Add(y, b, function) >> i;
        if (y > 0) {
            const std::int64_t temp = Add(x, yShifted, function);
            y = Add(y, Negate(xShifted, function), function);
            x = temp;
            theta += ArctanTable[i - 1];
        } else {
            const std::int64_t temp = Add(x, Negate(yShifted, function), function);
            y = Add(y, xShifted, function);
            x = temp;
            theta -= ArctanTable[i - 1];
        }
    }
    if (theta >= 0) {
        theta = (theta + 8) & ~std::int64_t{15};
    } else {
        theta = -((-theta + 8) & ~std::int64_t{15});
    }
    vector = {x, theta};
}

std::int64_t Downscale(std::int64_t value, const char* function) {
    int sign = 1;
    if (value < 0) {
        value = static_cast<std::int64_t>(Magnitude(value, function));
        sign = -1;
    }
    value = static_cast<std::int64_t>((static_cast<std::uint64_t>(value) * static_cast<std::uint64_t>(TrigScale) + 0x40000000ULL) >> 32);
    return sign < 0 ? -value : value;
}

std::int64_t HostValue(std::int64_t value, const char* function) {
    return value < 0 ? Negate(value, function) : value;
}

std::int64_t HostAngle(std::int64_t angle) {
    const auto normalized = NormalizeAngle_nid_no_patch(angle);
    return normalized == 0 && angle != 0 ? FT_ANGLE_2PI : normalized;
}

std::int64_t WideAtan2(std::int64_t x, std::int64_t y) {
    if (y == 0) return x < 0 ? 180ll << 16 : 0ll;
    if (x == 0) return y > 0 ? 90ll << 16 : -(90ll << 16);
    constexpr double radiansPerTurn = 6.283185307179586476925286766559;
    const double angle = std::atan2(static_cast<double>(y), static_cast<double>(x));
    return static_cast<std::int64_t>(std::llround(angle * (360.0 * 65536.0 / radiansPerTurn)));
}

GuestVector LoadVector(const GuestVector* vector, const char* function) {
    GuestVector value{};
    if (!GuestCopyIn_nid_no_patch(&value, vector, sizeof(value))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return value;
}

void StoreVector(GuestVector* vector, const GuestVector& value, const char* function) {
    if (!GuestCopyOut_nid_no_patch(vector, &value, sizeof(value))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

bool IsGuestWritable(void* address, std::size_t size) {
    const int saved = errno;
    const GuestArena::HostWrite guard(address, size);
    const bool ok = guard.Open() && GuestWritable_nid_no_patch(address, size);
    errno = saved;
    return ok;
}

GuestVector RotateVector(GuestVector vector, std::int64_t angle, const char* function) {
    const std::int64_t normalized = HostAngle(angle);
    if (normalized == 0 || (vector.x == 0 && vector.y == 0)) return vector;
    const int shift = Prenorm(vector, function);
    PseudoRotate(vector, normalized, function);
    vector.x = Downscale(vector.x, function);
    vector.y = Downscale(vector.y, function);
    if (shift > 0) {
        const std::int64_t half = std::int64_t{1} << (shift - 1);
        vector.x = (vector.x + half - (vector.x < 0)) >> shift;
        vector.y = (vector.y + half - (vector.y < 0)) >> shift;
    } else {
        const int left = -shift;
        vector.x = Wrap64(static_cast<std::uint64_t>(vector.x) << left);
        vector.y = Wrap64(static_cast<std::uint64_t>(vector.y) << left);
    }
    return vector;
}

}

extern "C" {

std::int64_t APS5_VABI FT_Atan2_nid_postfix(std::int64_t x, std::int64_t y) {
    if (x < std::numeric_limits<std::int32_t>::min() || x > std::numeric_limits<std::int32_t>::max()
        || y < std::numeric_limits<std::int32_t>::min() || y > std::numeric_limits<std::int32_t>::max()) {
        return WideAtan2(x, y);
    }
    const FT_Angle angle = FT_Atan2(static_cast<FT_Fixed>(x), static_cast<FT_Fixed>(y));
    return x < 0 && y == 0 ? FT_ANGLE_PI : angle;
}

std::int64_t APS5_VABI FT_Vector_Length_nid_postfix(const GuestVector* vector) {
    if (!vector) return 0;
    GuestVector value = LoadVector(vector, __func__);
    if (value.x == 0) return HostValue(value.y, __func__);
    if (value.y == 0) return HostValue(value.x, __func__);
    const int shift = Prenorm(value, __func__);
    PseudoPolarize(value, __func__);
    value.x = Downscale(value.x, __func__);
    if (shift > 0) return (value.x + (1LL << (shift - 1))) >> shift;
    return static_cast<std::int64_t>(static_cast<std::uint32_t>(value.x) << -shift);
}

void APS5_VABI FT_Vector_Rotate_nid_postfix(GuestVector* vector, std::int64_t angle) {
    if (!vector) return;
    const GuestVector value = RotateVector(LoadVector(vector, __func__), angle, __func__);
    StoreVector(vector, value, __func__);
}

void APS5_VABI FT_Vector_Polarize_nid_postfix(const GuestVector* vector, std::int64_t* length, std::int64_t* angle) {
    if (!vector || !length || !angle) return;
    GuestVector value = LoadVector(vector, __func__);
    if (value.x == 0 && value.y == 0) return;
    const int shift = Prenorm(value, __func__);
    PseudoPolarize(value, __func__);
    value.x = Downscale(value.x, __func__);
    const std::int64_t guestLength = shift >= 0 ? (value.x >> shift) : static_cast<std::int64_t>(static_cast<std::uint32_t>(value.x) << -shift);
    const std::int64_t guestAngle = value.y;
    if (!IsGuestWritable(length, sizeof(guestLength)) || !IsGuestWritable(angle, sizeof(guestAngle))) {
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    }
    if (!GuestCopyOut_nid_no_patch(length, &guestLength, sizeof(guestLength)) ||
        !GuestCopyOut_nid_no_patch(angle, &guestAngle, sizeof(guestAngle))) {
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    }
}

void APS5_VABI FT_Vector_From_Polar_nid_postfix(GuestVector* vector, std::int64_t length, std::int64_t angle) {
    if (!vector) return;
    const GuestVector value = RotateVector(GuestVector{length, 0}, angle, __func__);
    StoreVector(vector, value, __func__);
}

}
