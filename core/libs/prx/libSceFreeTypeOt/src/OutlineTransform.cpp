// Derived from FreeType src/base/ftoutln.c, src/base/ftbbox.c and src/base/ftcalc.c (FreeType 2.4.11, commit c6a66b49e64e9a21c013f23c867d238cf1aa98cb).
// Copyright 1996-2008, 2010, 2012 by David Turner, Robert Wilhelm, and Werner Lemberg.
// This file is part of the FreeType project, and may only be used, modified, and distributed
// under the terms of the FreeType project license, LICENSE.TXT. By continuing to use, modify,
// or distribute this file you indicate that you have read the license and understand and accept it fully.

#include "prx/libSceFreeTypeOt/include/OutlineTransform.hpp"
#include "prx/libSceFreeTypeOt/include/Polar.hpp"
#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/SmallBuffer.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace FreeType;

namespace {

constexpr int InvalidArgument = 0x06;
constexpr int InvalidOutline = 0x14;
constexpr int CurveTagOn = 1;
constexpr int OrientationTrueType = 0;
constexpr int OrientationPostScript = 1;
constexpr int OrientationNone = 2;

std::int64_t Narrow(__int128 value, const char* function);

std::int64_t MulFix(std::int64_t a, std::int64_t b, const char* function) {
    const std::int64_t x = Narrow(a < 0 ? -static_cast<__int128>(a) : a, function);
    const std::int64_t y = Narrow(b < 0 ? -static_cast<__int128>(b) : b, function);
    const std::int64_t result = Narrow(static_cast<__int128>(x) * y + 0x8000, function) >> 16;
    return (a < 0) != (b < 0) ? -result : result;
}

std::int64_t MulDiv(std::int64_t a, std::int64_t b, std::int64_t c, const char* function) {
    const std::int64_t x = Narrow(a < 0 ? -static_cast<__int128>(a) : a, function);
    const std::int64_t y = Narrow(b < 0 ? -static_cast<__int128>(b) : b, function);
    const std::int64_t z = Narrow(c < 0 ? -static_cast<__int128>(c) : c, function);
    const std::int64_t result = z > 0 ? Narrow(static_cast<__int128>(x) * y + (z >> 1), function) / z : 0x7FFFFFFF;
    return ((a < 0) != (b < 0)) != (c < 0) ? -result : result;
}

std::int64_t Narrow(__int128 value, const char* function) {
    if (value < std::numeric_limits<std::int64_t>::min() || value > std::numeric_limits<std::int64_t>::max()) {
        throw std::runtime_error(std::string(function) + ": signed 64-bit overflow, undefined in FreeType 2.4.11, is not implemented");
    }
    return static_cast<std::int64_t>(value);
}

std::int64_t Add(std::int64_t a, std::int64_t b, const char* function) {
    return Narrow(static_cast<__int128>(a) + b, function);
}

std::int64_t Sub(std::int64_t a, std::int64_t b, const char* function) {
    return Narrow(static_cast<__int128>(a) - b, function);
}

std::int64_t Mul(std::int64_t a, std::int64_t b, const char* function) {
    return Narrow(static_cast<__int128>(a) * b, function);
}

class Points {
public:
    Points(const GuestOutline& outline, const char* function) : function(function) {
        const auto count = static_cast<std::int16_t>(outline.n_points);
        if (count <= 0 || !outline.points) return;
        points.resize(static_cast<std::size_t>(count));
        readable = GuestCopyIn_nid_no_patch(points.data(), outline.points, points.size() * sizeof(GuestVector));
    }

    bool Readable() const {
        return readable;
    }

    GuestVector& operator[](int index) {
        if (index < 0 || static_cast<std::size_t>(index) >= points.size()) NotImplemented_nid_no_patch(function);
        return points[static_cast<std::size_t>(index)];
    }

    const std::vector<GuestVector>& All() const {
        return points;
    }

private:
    const char* function;
    std::vector<GuestVector> points;
    bool readable = true;
};

class Contours {
public:
    Contours(const GuestOutline& outline, const char* function) : function(function) {
        const auto count = static_cast<std::int16_t>(outline.n_contours);
        if (count <= 0 || !outline.contours) return;
        ends.resize(static_cast<std::size_t>(count));
        readable = GuestCopyIn_nid_no_patch(ends.data(), outline.contours, ends.size() * sizeof(std::uint16_t));
    }

    bool Readable() const {
        return readable;
    }

    int operator[](int index) const {
        if (index < 0 || static_cast<std::size_t>(index) >= ends.size()) NotImplemented_nid_no_patch(function);
        return static_cast<std::int16_t>(ends[static_cast<std::size_t>(index)]);
    }

private:
    const char* function;
    std::vector<std::uint16_t> ends;
    bool readable = true;
};

int Orientation(const GuestOutline& outline, Points& points, const Contours& contourEnds, const char* function) {
    if (static_cast<std::int16_t>(outline.n_points) <= 0) return OrientationTrueType;
    std::int64_t area = 0;
    int first = 0;
    const int contours = static_cast<std::int16_t>(outline.n_contours);
    for (int c = 0; c < contours; ++c) {
        const int last = contourEnds[c];
        GuestVector previous = points[last];
        for (int n = first; n <= last; ++n) {
            const GuestVector current = points[n];
            area = Add(area, Mul(Sub(current.y, previous.y, function), Add(current.x, previous.x, function), function), function);
            previous = current;
        }
        first = last + 1;
    }
    if (area > 0) return OrientationPostScript;
    if (area < 0) return OrientationTrueType;
    return OrientationNone;
}

constexpr const char* GetBBox = "FT_Outline_Get_BBox";

std::int64_t Absolute(std::int64_t value, const char* function) {
    return Narrow(value < 0 ? -static_cast<__int128>(value) : value, function);
}

std::int64_t DivFix(std::int64_t a, std::int64_t b, const char* function) {
    const std::int64_t x = Absolute(a, function);
    const std::int64_t y = Absolute(b, function);
    const auto quotient = y == 0 ? std::uint32_t{0x7FFFFFFF} : static_cast<std::uint32_t>(Add(Mul(x, 0x10000, function), y >> 1, function) / y);
    return (a < 0) != (b < 0) ? -static_cast<std::int64_t>(quotient) : static_cast<std::int64_t>(quotient);
}

std::int32_t SqrtFixed(std::int32_t x) {
    std::uint32_t root = 0;
    if (x > 0) {
        std::uint32_t high = 0;
        auto low = static_cast<std::uint32_t>(x);
        for (int count = 24; count > 0; --count) {
            high = (high << 2) | (low >> 30);
            low <<= 2;
            root <<= 1;
            const std::uint32_t divisor = (root << 1) + 1;
            if (high >= divisor) {
                high -= divisor;
                root += 1;
            }
        }
    }
    return static_cast<std::int32_t>(root);
}

void ConicCheck(std::int64_t y1, std::int64_t y2, std::int64_t y3, std::int64_t& minimum, std::int64_t& maximum) {
    const bool monotonic = (y1 <= y3 && y2 == y1) || (y1 < y3 ? y2 >= y1 && y2 <= y3 : y2 >= y3 && y2 <= y1);
    if (!monotonic) {
        const std::int64_t rise = Sub(y2, y1, GetBBox);
        y1 = y3 = Sub(y1, MulDiv(rise, rise, Add(Sub(y1, Mul(2, y2, GetBBox), GetBBox), y3, GetBBox), GetBBox), GetBBox);
    } else if (y1 > y3) {
        std::swap(y1, y3);
    }
    if (y1 < minimum) minimum = y1;
    if (y3 > maximum) maximum = y3;
}

void CubicExtremum(std::int64_t y1, std::int64_t y2, std::int64_t y3, std::int64_t u, std::int64_t& minimum, std::int64_t& maximum) {
    const std::int64_t b = Add(Sub(y3, Mul(2, y2, GetBBox), GetBBox), y1, GetBBox);
    const std::int64_t c = Sub(y2, y1, GetBBox);
    if (u <= 0 || u >= 0x10000) return;
    const std::int64_t uu = MulFix(u, u, GetBBox);
    const std::int64_t y = Add(Add(y1, MulFix(c, Mul(2, u, GetBBox), GetBBox), GetBBox), MulFix(b, uu, GetBBox), GetBBox);
    if (y < minimum) minimum = y;
    if (y > maximum) maximum = y;
}

void CubicCheck(std::int64_t y1, std::int64_t y2, std::int64_t y3, std::int64_t y4, std::int64_t& minimum, std::int64_t& maximum) {
    if (y1 < minimum) {
        minimum = y1;
    } else if (y1 > maximum) {
        maximum = y1;
    }
    if (y4 < minimum) {
        minimum = y4;
    } else if (y4 > maximum) {
        maximum = y4;
    }
    if (y1 <= y4 ? y1 <= y2 && y2 <= y4 && y1 <= y3 && y3 <= y4 : y1 >= y2 && y2 >= y4 && y1 >= y3 && y3 >= y4) return;
    std::int64_t a = Sub(Add(Sub(y4, Mul(3, y3, GetBBox), GetBBox), Mul(3, y2, GetBBox), GetBBox), y1, GetBBox);
    std::int64_t b = Add(Sub(y3, Mul(2, y2, GetBBox), GetBBox), y1, GetBBox);
    std::int64_t c = Sub(y2, y1, GetBBox);
    auto bits = static_cast<std::uint64_t>(Absolute(a, GetBBox)) | static_cast<std::uint64_t>(Absolute(b, GetBBox)) |
                static_cast<std::uint64_t>(Absolute(c, GetBBox));
    if (bits == 0) return;
    int shift = 0;
    if (bits > 0x7FFFFF) {
        while (bits > 0x7FFFFF) {
            ++shift;
            bits >>= 1;
        }
        a >>= shift;
        b >>= shift;
        c >>= shift;
    } else if (bits < 0x400000) {
        while (bits < 0x400000) {
            ++shift;
            bits <<= 1;
        }
        const std::int64_t factor = std::int64_t{1} << shift;
        a = Mul(a, factor, GetBBox);
        b = Mul(b, factor, GetBBox);
        c = Mul(c, factor, GetBBox);
    }
    if (a == 0) {
        if (b != 0) CubicExtremum(y1, y2, y3, -DivFix(c, b, GetBBox) / 2, minimum, maximum);
        return;
    }
    const std::int64_t d = Sub(MulFix(b, b, GetBBox), MulFix(a, c, GetBBox), GetBBox);
    if (d < 0) return;
    if (d == 0) {
        CubicExtremum(y1, y2, y3, -DivFix(b, a, GetBBox), minimum, maximum);
        return;
    }
    const std::int64_t root = SqrtFixed(static_cast<std::int32_t>(d));
    CubicExtremum(y1, y2, y3, -DivFix(Sub(b, root, GetBBox), a, GetBBox), minimum, maximum);
    CubicExtremum(y1, y2, y3, -DivFix(Add(b, root, GetBBox), a, GetBBox), minimum, maximum);
}

bool OutsideX(const GuestVector& point, const GuestBBox& box) {
    return point.x < box.xMin || point.x > box.xMax;
}

bool OutsideY(const GuestVector& point, const GuestBBox& box) {
    return point.y < box.yMin || point.y > box.yMax;
}

struct BBoxWalk {
    GuestVector last{};
    GuestBBox box{};
};

APS5_VABI int BBoxMoveTo(const GuestVector* to, void* user) {
    static_cast<BBoxWalk*>(user)->last = *to;
    return 0;
}

APS5_VABI int BBoxConicTo(const GuestVector* control, const GuestVector* to, void* user) {
    auto& walk = *static_cast<BBoxWalk*>(user);
    if (OutsideX(*control, walk.box)) ConicCheck(walk.last.x, control->x, to->x, walk.box.xMin, walk.box.xMax);
    if (OutsideY(*control, walk.box)) ConicCheck(walk.last.y, control->y, to->y, walk.box.yMin, walk.box.yMax);
    walk.last = *to;
    return 0;
}

APS5_VABI int BBoxCubicTo(const GuestVector* control1, const GuestVector* control2, const GuestVector* to, void* user) {
    auto& walk = *static_cast<BBoxWalk*>(user);
    if (OutsideX(*control1, walk.box) || OutsideX(*control2, walk.box))
        CubicCheck(walk.last.x, control1->x, control2->x, to->x, walk.box.xMin, walk.box.xMax);
    if (OutsideY(*control1, walk.box) || OutsideY(*control2, walk.box))
        CubicCheck(walk.last.y, control1->y, control2->y, to->y, walk.box.yMin, walk.box.yMax);
    walk.last = *to;
    return 0;
}

void Include(const GuestVector& point, GuestBBox& box) {
    if (point.x < box.xMin) box.xMin = point.x;
    if (point.x > box.xMax) box.xMax = point.x;
    if (point.y < box.yMin) box.yMin = point.y;
    if (point.y > box.yMax) box.yMax = point.y;
}

}

extern "C" {

void APS5_VABI sceFreeTypeOtOutlineTransform_nid_no_patch(const GuestOutline* outline, const GuestMatrix* matrix) {
    if (!outline || !matrix) return;
    GuestOutline header{};
    if (!GuestCopyIn_nid_no_patch(&header, outline, sizeof(header))) {
        throw std::invalid_argument("FT_Outline_Transform: unreadable outline");
    }
    const auto count = static_cast<std::int16_t>(header.n_points);
    if (count <= 0 || (count == 1 && !header.points)) return;
    GuestMatrix factors{};
    if (!GuestCopyIn_nid_no_patch(&factors, matrix, sizeof(factors))) {
        throw std::invalid_argument("FT_Outline_Transform: unreadable matrix");
    }
    std::vector<GuestVector> transformed(static_cast<std::size_t>(count));
    if (!GuestCopyIn_nid_no_patch(transformed.data(), header.points, transformed.size() * sizeof(GuestVector))) {
        throw std::invalid_argument("FT_Outline_Transform: unreadable points");
    }
    for (auto& point : transformed) {
        point = {MulFix(point.x, factors.xx, __func__) + MulFix(point.y, factors.xy, __func__),
                 MulFix(point.x, factors.yx, __func__) + MulFix(point.y, factors.yy, __func__)};
    }
    if (!GuestCopyOut_nid_no_patch(header.points, transformed.data(), transformed.size() * sizeof(GuestVector))) {
        throw std::invalid_argument("FT_Outline_Transform: unwritable points");
    }
}
APS5_EXPORT("0Lv6K1d47jg", sceFreeTypeOtOutlineTransform_nid_no_patch);

int APS5_VABI sceFreeTypeOtOutlineEmboldenXY_nid_no_patch(GuestOutline* outline, std::int64_t xstrength, std::int64_t ystrength) {
    if (!outline) return InvalidArgument;
    xstrength /= 2;
    ystrength /= 2;
    if (xstrength == 0 && ystrength == 0) return 0;
    GuestOutline header{};
    if (!GuestCopyIn_nid_no_patch(&header, outline, sizeof(header))) return InvalidArgument;
    Points points(header, __func__);
    const Contours contourEnds(header, __func__);
    if (!points.Readable() || !contourEnds.Readable()) return InvalidArgument;
    const int orientation = Orientation(header, points, contourEnds, __func__);
    const int contours = static_cast<std::int16_t>(header.n_contours);
    if (orientation == OrientationNone) return contours != 0 ? InvalidArgument : 0;
    int first = 0;
    for (int c = 0; c < contours; ++c) {
        const int last = contourEnds[c];
        const GuestVector vFirst = points[first];
        const GuestVector vPrev = points[last];
        GuestVector vCur = vFirst;
        GuestVector in{Sub(vCur.x, vPrev.x, __func__), Sub(vCur.y, vPrev.y, __func__)};
        std::int64_t lIn = OtVectorLength(in, __func__);
        for (int n = first; n <= last; ++n) {
            const GuestVector vNext = n < last ? points[n + 1] : vFirst;
            const GuestVector out{Sub(vNext.x, vCur.x, __func__), Sub(vNext.y, vCur.y, __func__)};
            const std::int64_t lOut = OtVectorLength(out, __func__);
            const std::int64_t lengths = Mul(lIn, lOut, __func__);
            const std::int64_t d = Add(Add(lengths, Mul(in.x, out.x, __func__), __func__), Mul(in.y, out.y, __func__), __func__);
            GuestVector shift{0, 0};
            if (Mul(16, d, __func__) > lengths) {
                shift.x = Add(Mul(lOut, in.y, __func__), Mul(lIn, out.y, __func__), __func__);
                shift.y = Add(Mul(lOut, in.x, __func__), Mul(lIn, out.x, __func__), __func__);
                if (orientation == OrientationTrueType) {
                    shift.x = Sub(0, shift.x, __func__);
                } else {
                    shift.y = Sub(0, shift.y, __func__);
                }
                const std::int64_t l = std::min(lIn, lOut);
                std::int64_t q = Sub(Mul(out.x, in.y, __func__), Mul(out.y, in.x, __func__), __func__);
                if (orientation == OrientationTrueType) q = Sub(0, q, __func__);
                shift.x = MulDiv(xstrength, q, l, __func__) < d ? MulDiv(shift.x, xstrength, d, __func__) : MulDiv(shift.x, l, q, __func__);
                shift.y = MulDiv(ystrength, q, l, __func__) < d ? MulDiv(shift.y, ystrength, d, __func__) : MulDiv(shift.y, l, q, __func__);
            }
            points[n] = {Add(Add(vCur.x, xstrength, __func__), shift.x, __func__), Add(Add(vCur.y, ystrength, __func__), shift.y, __func__)};
            in = out;
            lIn = lOut;
            vCur = vNext;
        }
        first = last + 1;
    }
    const auto& result = points.All();
    if (!result.empty() && !GuestCopyOut_nid_no_patch(header.points, result.data(), result.size() * sizeof(GuestVector))) {
        return InvalidArgument;
    }
    return 0;
}
APS5_EXPORT("BgUMBGvhATU", sceFreeTypeOtOutlineEmboldenXY_nid_no_patch);

int APS5_VABI sceFreeTypeOtOutlineEmbolden_nid_no_patch(GuestOutline* outline, std::int64_t strength) {
    return sceFreeTypeOtOutlineEmboldenXY_nid_no_patch(outline, strength, strength);
}
APS5_EXPORT("l6Cf9rb9fZQ", sceFreeTypeOtOutlineEmbolden_nid_no_patch);

int APS5_VABI sceFreeTypeOtOutlineGetBBox_nid_no_patch(GuestOutline* outline, GuestBBox* boundingBox) {
    if (!boundingBox) return InvalidArgument;
    GuestArena::HostWrite write(boundingBox, sizeof(*boundingBox));
    if (!write.Open() || !GuestWritable_nid_no_patch(boundingBox, sizeof(*boundingBox))) return InvalidArgument;
    if (!outline) return InvalidOutline;
    GuestOutline header{};
    if (!GuestCopyIn_nid_no_patch(&header, outline, sizeof(header))) return InvalidArgument;
    if (header.n_points == 0 || header.n_contours == 0) {
        GuestBBox empty{};
        if (!GuestCopyOut_nid_no_patch(boundingBox, &empty, sizeof(empty))) return InvalidArgument;
        return 0;
    }
    if (!header.points || !header.tags)
        throw std::invalid_argument("FT_Outline_Get_BBox: null point or tag array in a nonempty outline");
    SmallBuffer<GuestVector, 128> points;
    points.ResizeUninitialized(header.n_points);
    SmallBuffer<unsigned char, 128> tags;
    tags.ResizeUninitialized(header.n_points);
    if (!GuestCopyIn_nid_no_patch(points.Data(), header.points, points.Size() * sizeof(GuestVector)) ||
        !GuestCopyIn_nid_no_patch(tags.Data(), header.tags, tags.Size())) {
        return InvalidArgument;
    }
    GuestBBox control{points[0].x, points[0].y, points[0].x, points[0].y};
    GuestBBox on = control;
    for (std::size_t index = 1; index < points.Size(); ++index) {
        Include(points[index], control);
        if ((tags[index] & 3) == CurveTagOn) Include(points[index], on);
    }
    GuestBBox result = on;
    if (control.xMin < on.xMin || control.xMax > on.xMax || control.yMin < on.yMin || control.yMax > on.yMax) {
        if (!header.contours) throw std::invalid_argument("FT_Outline_Get_BBox: null contour array in a nonempty outline");
        BBoxWalk walk{{}, on};
        const GuestOutlineFuncs functions{BBoxMoveTo, BBoxMoveTo, BBoxConicTo, BBoxCubicTo, 0, 0};
        const int error = FT_Outline_Decompose_nid_postfix(outline, &functions, &walk);
        if (error != 0) return error;
        result = walk.box;
    }
    if (!GuestCopyOut_nid_no_patch(boundingBox, &result, sizeof(result))) return InvalidArgument;
    return 0;
}
APS5_EXPORT("0Aal-TIC4so", sceFreeTypeOtOutlineGetBBox_nid_no_patch);

int APS5_VABI sceFreeTypeOtOutlineGetOrientation_nid_no_patch(GuestOutline* outline) {
    if (!outline) return OrientationTrueType;
    const int savedErrno = errno;
    GuestOutline header{};
    if (!GuestCopyIn_nid_no_patch(&header, outline, sizeof(header))) {
        errno = savedErrno;
        GuestFault_nid_no_patch(__func__);
    }
    if (static_cast<std::int16_t>(header.n_points) <= 0) {
        errno = savedErrno;
        return OrientationTrueType;
    }
    if (static_cast<std::int16_t>(header.n_contours) <= 0) {
        errno = savedErrno;
        return OrientationNone;
    }
    if (!header.points || !header.contours) {
        errno = savedErrno;
        GuestFault_nid_no_patch(__func__);
    }
    Points points(header, __func__);
    Contours contourEnds(header, __func__);
    errno = savedErrno;
    if (!points.Readable() || !contourEnds.Readable()) GuestFault_nid_no_patch(__func__);
    return Orientation(header, points, contourEnds, __func__);
}
APS5_EXPORT("weVsBCT+TTQ", sceFreeTypeOtOutlineGetOrientation_nid_no_patch);

}
