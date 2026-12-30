// Adapted from FreeType 2.15.0 src/base/ftoutln.c and src/base/ftcalc.c (commit 37515cf56ba3349656049edbed89ffc6f6466f2d).
/****************************************************************************
 *
 * ftoutln.c
 *
 *   FreeType outline management (body).
 *
 * Copyright (C) 1996-2026 by
 * David Turner, Robert Wilhelm, and Werner Lemberg.
 *
 * This file is part of the FreeType project, and may only be used,
 * modified, and distributed under the terms of the FreeType project
 * license, LICENSE.TXT.  By continuing to use, modify, or distribute
 * this file you indicate that you have read the license and
 * understand and accept it fully.
 *
 */

/****************************************************************************
 *
 * ftcalc.c
 *
 *   Arithmetic computations (body).
 *
 * Copyright (C) 1996-2026 by
 * David Turner, Robert Wilhelm, and Werner Lemberg.
 *
 * This file is part of the FreeType project, and may only be used,
 * modified, and distributed under the terms of the FreeType project
 * license, LICENSE.TXT.  By continuing to use, modify, or distribute
 * this file you indicate that you have read the license and
 * understand and accept it fully.
 *
 */

#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libSceFreeType/include/SmallBuffer.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <algorithm>
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

using namespace FreeType;

namespace {

constexpr int InvalidArgument = 0x06;
constexpr int InvalidOutline = 0x14;
constexpr int OrientationTrueType = 0;
constexpr int OrientationPostScript = 1;
constexpr int OrientationNone = 2;

std::int32_t Wrap32(std::uint32_t value) {
    return std::bit_cast<std::int32_t>(value);
}

std::uint32_t U32(std::int32_t value) {
    return std::bit_cast<std::uint32_t>(value);
}

std::int32_t Add32(std::int32_t first, std::int32_t second) {
    return Wrap32(U32(first) + U32(second));
}

std::int32_t Sub32(std::int32_t first, std::int32_t second) {
    return Wrap32(U32(first) - U32(second));
}

std::int32_t Mul32(std::int32_t first, std::int32_t second) {
    return Wrap32(U32(first) * U32(second));
}

std::int32_t Neg32(std::int32_t value) {
    return Wrap32(0u - U32(value));
}

std::int64_t Wrap64(std::uint64_t value) {
    return std::bit_cast<std::int64_t>(value);
}

std::int64_t Add64(std::int64_t first, std::int64_t second) {
    return Wrap64(static_cast<std::uint64_t>(first) + static_cast<std::uint64_t>(second));
}

std::int64_t Sub64(std::int64_t first, std::int64_t second) {
    return Wrap64(static_cast<std::uint64_t>(first) - static_cast<std::uint64_t>(second));
}

std::int64_t Mul64(std::int64_t first, std::int64_t second) {
    return Wrap64(static_cast<std::uint64_t>(first) * static_cast<std::uint64_t>(second));
}

[[noreturn]] void SignedOverflow(const char* function) {
    throw std::runtime_error(std::string(function) + ": signed 64-bit overflow, undefined in FreeType 2.15.0, is not implemented");
}

std::int64_t CheckedAdd(std::int64_t first, std::int64_t second, const char* function) {
    const __int128 sum = static_cast<__int128>(first) + second;
    if (sum < std::numeric_limits<std::int64_t>::min() || sum > std::numeric_limits<std::int64_t>::max()) SignedOverflow(function);
    return static_cast<std::int64_t>(sum);
}

std::int64_t CheckedSub(std::int64_t first, std::int64_t second, const char* function) {
    const __int128 difference = static_cast<__int128>(first) - second;
    if (difference < std::numeric_limits<std::int64_t>::min() || difference > std::numeric_limits<std::int64_t>::max()) SignedOverflow(function);
    return static_cast<std::int64_t>(difference);
}

std::int64_t CheckedNegate(std::int64_t value, const char* function) {
    if (value == std::numeric_limits<std::int64_t>::min()) SignedOverflow(function);
    return -value;
}

std::int64_t MulFix(std::int64_t first, std::int64_t second, const char* function) {
    const std::int64_t product = Mul64(first, second);
    const __int128 rounded = static_cast<__int128>(product) + 0x8000 + (product >> 63);
    if (rounded < std::numeric_limits<std::int64_t>::min() || rounded > std::numeric_limits<std::int64_t>::max()) SignedOverflow(function);
    return static_cast<std::int64_t>(rounded >> 16);
}

std::int64_t MulDiv(std::int64_t first, std::int64_t second, std::int64_t third) {
    int sign = 1;
    std::uint64_t a = 0;
    std::uint64_t b = 0;
    std::uint64_t c = 0;
    const auto moveSign = [&sign](std::int64_t value, std::uint64_t& output) {
        if (value < 0) {
            output = 0ull - static_cast<std::uint64_t>(value);
            sign = -sign;
        } else {
            output = static_cast<std::uint64_t>(value);
        }
    };
    moveSign(first, a);
    moveSign(second, b);
    moveSign(third, c);
    const std::uint64_t result = c > 0 ? (a * b + (c >> 1)) / c : 0x7FFFFFFFull;
    const std::int64_t signedResult = Wrap64(result);
    return sign < 0 ? Wrap64(0ull - static_cast<std::uint64_t>(signedResult)) : signedResult;
}

int Msb32(std::uint32_t value) {
    return 31 - std::countl_zero(value);
}

std::uint32_t NormLen(GuestVector& vector) {
    std::int32_t x_ = Wrap32(static_cast<std::uint32_t>(vector.x));
    std::int32_t y_ = Wrap32(static_cast<std::uint32_t>(vector.y));
    std::int32_t b = 0;
    std::int32_t z = 0;
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t u = 0;
    std::uint32_t v = 0;
    std::uint32_t l = 0;
    int sx = 1;
    int sy = 1;
    const auto moveSign = [](std::int32_t value, std::uint32_t& output, int& sign) {
        if (value < 0) {
            output = 0u - static_cast<std::uint32_t>(value);
            sign = -sign;
        } else {
            output = static_cast<std::uint32_t>(value);
        }
    };
    moveSign(x_, x, sx);
    moveSign(y_, y, sy);
    if (x == 0) {
        if (y > 0) vector.y = sy * 0x10000;
        return y;
    }
    if (y == 0) {
        if (x > 0) vector.x = sx * 0x10000;
        return x;
    }
    l = x > y ? x + (y >> 1) : y + (x >> 1);
    int shift = 31 - Msb32(l);
    shift -= 15 + (l >= (0xAAAAAAAAu >> shift));
    if (shift > 0) {
        x <<= shift;
        y <<= shift;
        l = x > y ? x + (y >> 1) : y + (x >> 1);
    } else {
        x >>= -shift;
        y >>= -shift;
        l >>= -shift;
    }
    b = Sub32(0x10000, Wrap32(l));
    x_ = Wrap32(x);
    y_ = Wrap32(y);
    do {
        u = U32(Add32(x_, Mul32(x_, b) >> 16));
        v = U32(Add32(y_, Mul32(y_, b) >> 16));
        const std::uint32_t sum = u * u + v * v;
        z = Neg32(Wrap32(sum)) / 0x200;
        z = Mul32(z, Add32(0x10000, b) >> 8) / 0x10000;
        b = Add32(b, z);
    } while (z > 0);
    vector.x = sx < 0 ? -static_cast<std::int64_t>(u) : static_cast<std::int64_t>(u);
    vector.y = sy < 0 ? -static_cast<std::int64_t>(v) : static_cast<std::int64_t>(v);
    const std::uint32_t dot = u * x + v * y;
    l = static_cast<std::uint32_t>(0x10000 + Wrap32(dot) / 0x10000);
    if (shift > 0) {
        l = (l + (1u << (shift - 1))) >> shift;
    } else {
        l <<= -shift;
    }
    return l;
}

bool IsGuestWritable(void* address, std::size_t size) {
    if (size == 0) return true;
    const int saved = errno;
    const GuestArena::HostWrite guard(address, size);
    const bool ok = guard.Open() && GuestWritable_nid_no_patch(address, size);
    errno = saved;
    return ok;
}

struct NativeOutline {
    GuestOutline guest{};
    SmallBuffer<GuestVector, 128> points;
    SmallBuffer<unsigned char, 128> tags;
    SmallBuffer<std::uint16_t, 32> contours;

    bool Read(const GuestOutline* source, const char* function) {
        if (!GuestCopyIn_nid_no_patch(&guest, source, sizeof(guest))) return false;
        const std::size_t pointBytes = std::size_t{guest.n_points} * sizeof(GuestVector);
        const std::size_t tagBytes = guest.tags ? guest.n_points : 0;
        const std::size_t contourBytes = std::size_t{guest.n_contours} * sizeof(std::uint16_t);
        if (!IsGuestWritable(guest.points, pointBytes) || !GuestReadable_nid_no_patch(guest.points, pointBytes) ||
            !GuestReadable_nid_no_patch(guest.tags, tagBytes) || !GuestReadable_nid_no_patch(guest.contours, contourBytes)) return false;
        points.ResizeUninitialized(guest.n_points);
        tags.ResizeUninitialized(tagBytes);
        contours.ResizeUninitialized(guest.n_contours);
        if (!GuestCopyIn_nid_no_patch(points.Data(), guest.points, pointBytes) ||
            !GuestCopyIn_nid_no_patch(tags.Data(), guest.tags, tagBytes) ||
            !GuestCopyIn_nid_no_patch(contours.Data(), guest.contours, contourBytes)) return false;
        return true;
    }

    bool Publish() const {
        return GuestCopyOut_nid_no_patch(guest.points, points.Data(), points.Size() * sizeof(GuestVector));
    }
};

int Orientation(const NativeOutline& native) {
    if (native.guest.n_points <= 0) return OrientationTrueType;
    const auto& points = native.points;
    const auto& contours = native.contours;
    std::int64_t area = 0;
    int last = -1;
    for (int c = 0; c < static_cast<int>(native.guest.n_contours); ++c) {
        const int first = last + 1;
        last = contours[static_cast<std::size_t>(c)];
        std::int64_t previousX = points[static_cast<std::size_t>(last)].x;
        std::int64_t previousY = points[static_cast<std::size_t>(last)].y;
        for (int n = first; n <= last; ++n) {
            const std::int64_t currentX = points[static_cast<std::size_t>(n)].x;
            const std::int64_t currentY = points[static_cast<std::size_t>(n)].y;
            area = Add64(area, Mul64(Sub64(currentY, previousY), Add64(currentX, previousX)));
            previousX = currentX;
            previousY = currentY;
        }
    }
    if (area > 0) return OrientationPostScript;
    if (area < 0) return OrientationTrueType;
    return OrientationNone;
}

int EmboldenXY(GuestOutline* outline, std::int64_t xStrength, std::int64_t yStrength, const char* function) {
    if (!outline) return InvalidOutline;
    xStrength /= 2;
    yStrength /= 2;
    if (xStrength == 0 && yStrength == 0) return 0;
    NativeOutline native;
    if (!native.Read(outline, function)) return InvalidOutline;
    const int orientation = Orientation(native);
    if (orientation == OrientationNone) return native.guest.n_contours ? InvalidArgument : 0;
    auto& points = native.points;
    int last = -1;
    for (int c = 0; c < static_cast<int>(native.guest.n_contours); ++c) {
        GuestVector in{};
        GuestVector out{};
        GuestVector anchor{};
        GuestVector shift{};
        std::int64_t lIn = 0;
        std::int64_t lOut = 0;
        std::int64_t lAnchor = 0;
        std::int64_t l = 0;
        std::int64_t q = 0;
        std::int64_t d = 0;
        const int first = last + 1;
        last = native.contours[static_cast<std::size_t>(c)];
        for (int i = last, j = first, k = -1; j != i && i != k; j = j < last ? j + 1 : first) {
            if (j != k) {
                out.x = CheckedSub(points[static_cast<std::size_t>(j)].x, points[static_cast<std::size_t>(i)].x, function);
                out.y = CheckedSub(points[static_cast<std::size_t>(j)].y, points[static_cast<std::size_t>(i)].y, function);
                lOut = static_cast<std::int64_t>(NormLen(out));
                if (lOut == 0) continue;
            } else {
                out = anchor;
                lOut = lAnchor;
            }
            if (lIn != 0) {
                if (k < 0) {
                    k = i;
                    anchor = in;
                    lAnchor = lIn;
                }
                d = CheckedAdd(MulFix(in.x, out.x, function), MulFix(in.y, out.y, function), function);
                if (d > -0xF000LL) {
                    d = CheckedAdd(d, 0x10000LL, function);
                    shift.x = CheckedAdd(in.y, out.y, function);
                    shift.y = CheckedAdd(in.x, out.x, function);
                    if (orientation == OrientationTrueType) {
                        shift.x = CheckedNegate(shift.x, function);
                    } else {
                        shift.y = CheckedNegate(shift.y, function);
                    }
                    q = CheckedSub(MulFix(out.x, in.y, function), MulFix(out.y, in.x, function), function);
                    if (orientation == OrientationTrueType) q = CheckedNegate(q, function);
                    l = std::min(lIn, lOut);
                    if (MulFix(xStrength, q, function) <= MulFix(l, d, function)) {
                        shift.x = MulDiv(shift.x, xStrength, d);
                    } else {
                        shift.x = MulDiv(shift.x, l, q);
                    }
                    if (MulFix(yStrength, q, function) <= MulFix(l, d, function)) {
                        shift.y = MulDiv(shift.y, yStrength, d);
                    } else {
                        shift.y = MulDiv(shift.y, l, q);
                    }
                } else {
                    shift.x = 0;
                    shift.y = 0;
                }
                for (; i != j; i = i < last ? i + 1 : first) {
                    points[static_cast<std::size_t>(i)].x =
                        CheckedAdd(points[static_cast<std::size_t>(i)].x, CheckedAdd(xStrength, shift.x, function), function);
                    points[static_cast<std::size_t>(i)].y =
                        CheckedAdd(points[static_cast<std::size_t>(i)].y, CheckedAdd(yStrength, shift.y, function), function);
                }
            } else {
                i = j;
            }
            in = out;
            lIn = lOut;
        }
    }
    if (!native.Publish()) return InvalidOutline;
    return 0;
}

void TransformOutline(const GuestOutline* outline, const GuestMatrix* matrix, const char* function) {
    if (!outline || !matrix) return;
    NativeOutline native;
    if (!native.Read(outline, function)) return;
    GuestMatrix factors{};
    if (!GuestCopyIn_nid_no_patch(&factors, matrix, sizeof(factors))) return;
    for (std::size_t index = 0; index < native.points.Size(); ++index) {
        const GuestVector point = native.points[index];
        const std::int64_t x = CheckedAdd(MulFix(point.x, factors.xx, function), MulFix(point.y, factors.xy, function), function);
        const std::int64_t y = CheckedAdd(MulFix(point.x, factors.yx, function), MulFix(point.y, factors.yy, function), function);
        native.points[index] = {x, y};
    }
    native.Publish();
}

}

extern "C" {

int APS5_VABI FT_Outline_Embolden_nid_postfix(GuestOutline* outline, std::int64_t strength) {
    return EmboldenXY(outline, strength, strength, __func__);
}

int APS5_VABI FT_Outline_EmboldenXY_nid_postfix(GuestOutline* outline, std::int64_t xStrength, std::int64_t yStrength) {
    return EmboldenXY(outline, xStrength, yStrength, __func__);
}

void APS5_VABI FT_Outline_Transform_nid_postfix(const GuestOutline* outline, const GuestMatrix* matrix) {
    TransformOutline(outline, matrix, __func__);
}

}
