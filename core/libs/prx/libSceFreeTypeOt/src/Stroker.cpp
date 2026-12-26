// Derived from FreeType src/base/ftstroke.c (FreeType 2.4.11, commit c6a66b49e64e9a21c013f23c867d238cf1aa98cb).
// https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/base/ftstroke.c
// Copyright 2002-2006, 2008-2011 by David Turner, Robert Wilhelm, and Werner Lemberg.
// This file is part of the FreeType project, and may only be used, modified, and distributed
// under the terms of the FreeType project license, LICENSE.TXT. By continuing to use, modify,
// or distribute this file you indicate that you have read the license and understand and accept it fully.

#include "prx/libSceFreeTypeOt/include/Stroker.hpp"
#include "prx/libSceFreeTypeOt/include/CheckedMath.hpp"
#include "prx/libSceFreeTypeOt/include/Memory.hpp"
#include "prx/libSceFreeTypeOt/include/OutlineTransform.hpp"
#include "prx/libSceFreeTypeOt/include/Polar.hpp"
#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libSceFreeType/include/MemoryRecord.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace FreeType;
using namespace FreeType::Checked;

namespace {

constexpr int InvalidArgument = 0x06;
constexpr int InvalidOutline = 0x14;
constexpr std::int64_t AnglePi = 180ll << 16;
constexpr std::int64_t AnglePi2 = 90ll << 16;
constexpr std::int64_t SmallConicThreshold = AnglePi / 6;
constexpr std::int64_t SmallCubicThreshold = AnglePi / 8;
constexpr std::int64_t ArcCubicAngle = AnglePi / 2;
constexpr std::int64_t One = 0x10000;
constexpr std::int64_t Epsilon = 2;

constexpr std::uint8_t TagOn = 1;
constexpr std::uint8_t TagCubic = 2;
constexpr std::uint8_t TagBegin = 4;
constexpr std::uint8_t TagEnd = 8;
constexpr std::uint8_t TagBeginEnd = TagBegin | TagEnd;

constexpr int CurveTagConic = 0;
constexpr int CurveTagOn = 1;
constexpr int CurveTagCubic = 2;

constexpr std::int32_t LineCapButt = 0;
constexpr std::int32_t LineCapRound = 1;
constexpr std::int32_t LineCapSquare = 2;
constexpr std::int32_t LineJoinRound = 0;
constexpr std::int32_t LineJoinBevel = 1;
constexpr std::int32_t LineJoinMiterVariable = 2;

constexpr int OrientationTrueType = 0;

struct Border {
    std::uint32_t pointCount;
    std::uint32_t capacity;
    GuestVector* points;
    std::uint8_t* tags;
    bool movable;
    std::int32_t start;
    GuestMemoryRec* memory;
    bool valid;
};

struct Stroker {
    std::int64_t angleIn;
    std::int64_t angleOut;
    GuestVector center;
    std::int64_t lineLength;
    bool firstPoint;
    bool subpathOpen;
    std::int64_t subpathAngle;
    GuestVector subpathStart;
    std::int64_t subpathLineLength;
    bool handleWideStrokes;
    std::int32_t lineCap;
    std::int32_t lineJoin;
    std::int32_t lineJoinSaved;
    std::int64_t miterLimit;
    std::int64_t radius;
    Border borders[2];
    GuestLibrary* library;
};

static_assert(sizeof(Border) == 48 && sizeof(Stroker) == 216);

bool IsSmall(std::int64_t value) {
    return value > -Epsilon && value < Epsilon;
}

std::int64_t Magnitude(std::int64_t value) {
    return value >= 0 ? value : -value;
}

std::int64_t AngleDiff(std::int64_t first, std::int64_t second) {
    return sceFreeTypeOtAngleDiff_nid_no_patch(first, second);
}

std::int64_t AngleMean(std::int64_t first, std::int64_t second) {
    return first + AngleDiff(first, second) / 2;
}

std::int64_t SideToRotate(int side) {
    return AnglePi2 - side * AnglePi;
}

GuestMemoryRec* LibraryMemory(GuestLibrary* library, const char* function) {
    GuestMemoryRec* memory = nullptr;
    if (!GuestCopyIn_nid_no_patch(&memory, &library->guestMemory, sizeof(memory))) GuestFault_nid_no_patch(function);
    static GuestMemoryRec* const hostMemory = FT_New_Memory_nid_postfix();
    return memory ? memory : hostMemory;
}

GuestVector ReadVector(const GuestVector* vector, const char* function) {
    GuestVector value{};
    if (!vector || !GuestCopyIn_nid_no_patch(&value, vector, sizeof(value))) GuestFault_nid_no_patch(function);
    return value;
}

void WriteCount(std::uint32_t* destination, std::uint32_t value, const char* function) {
    if (!destination || !GuestCopyOut_nid_no_patch(destination, &value, sizeof(value))) GuestFault_nid_no_patch(function);
}

class Stroke {
public:
    Stroke(void* handle, const char* function) : stroker(static_cast<Stroker*>(handle)), function(function) {
        if (!handle) GuestFault_nid_no_patch(function);
    }

    void Rewind() {
        for (auto& border : stroker->borders) {
            border.pointCount = 0;
            border.start = -1;
            border.valid = false;
        }
    }

    void Begin(const GuestVector& to, bool open) {
        stroker->firstPoint = true;
        stroker->center = to;
        stroker->subpathOpen = open;
        stroker->handleWideStrokes = stroker->lineJoin != LineJoinRound || (open && stroker->lineCap == LineCapButt);
        stroker->subpathStart = to;
        stroker->angleIn = 0;
    }

    int LineTo(const GuestVector& to) {
        GuestVector delta = Difference(to, stroker->center);
        if (delta.x == 0 && delta.y == 0) return 0;
        const std::int64_t lineLength = OtVectorLength(delta, function);
        const std::int64_t angle = OtAtan2(delta.x, delta.y, function);
        delta = Polar(stroker->radius, angle + AnglePi2);
        int error = 0;
        if (stroker->firstPoint) {
            error = StartSubPath(angle, lineLength);
        } else {
            stroker->angleOut = angle;
            error = ProcessCorner(lineLength);
        }
        if (error) return error;
        error = AddLine(stroker->borders[0], Sum(to, delta), true);
        if (!error) error = AddLine(stroker->borders[1], Difference(to, delta), true);
        if (error) return error;
        stroker->angleIn = angle;
        stroker->center = to;
        stroker->lineLength = lineLength;
        return 0;
    }

    int ConicTo(const GuestVector& control, const GuestVector& to) {
        if (Close(stroker->center, control) && Close(control, to)) {
            stroker->center = to;
            return 0;
        }
        constexpr int Limit = 30;
        std::array<GuestVector, 34> stack{};
        stack[0] = to;
        stack[1] = control;
        stack[2] = stroker->center;
        bool firstArc = true;
        int top = 0;
        while (top >= 0) {
            GuestVector* arc = stack.data() + top;
            std::int64_t angleIn = stroker->angleIn;
            std::int64_t angleOut = stroker->angleIn;
            if (top < Limit && !ConicIsSmallEnough(arc, angleIn, angleOut)) {
                if (stroker->firstPoint) stroker->angleIn = angleIn;
                SplitConic(arc);
                top += 2;
                continue;
            }
            int error = JoinArc(firstArc, arc[2], angleIn, SmallConicThreshold / 4);
            if (!error) error = AddConicArc(arc, angleIn, angleOut);
            if (error) return error;
            top -= 2;
            stroker->angleIn = angleOut;
        }
        stroker->center = to;
        return 0;
    }

    int CubicTo(const GuestVector& control1, const GuestVector& control2, const GuestVector& to) {
        if (Close(stroker->center, control1) && Close(control1, control2) && Close(control2, to)) {
            stroker->center = to;
            return 0;
        }
        constexpr int Limit = 32;
        std::array<GuestVector, 37> stack{};
        stack[0] = to;
        stack[1] = control2;
        stack[2] = control1;
        stack[3] = stroker->center;
        bool firstArc = true;
        int top = 0;
        while (top >= 0) {
            GuestVector* arc = stack.data() + top;
            std::int64_t angleIn = stroker->angleIn;
            std::int64_t angleMid = stroker->angleIn;
            std::int64_t angleOut = stroker->angleIn;
            if (top < Limit && !CubicIsSmallEnough(arc, angleIn, angleMid, angleOut)) {
                if (stroker->firstPoint) stroker->angleIn = angleIn;
                SplitCubic(arc);
                top += 3;
                continue;
            }
            int error = JoinArc(firstArc, arc[3], angleIn, SmallCubicThreshold / 4);
            if (!error) error = AddCubicArc(arc, angleIn, angleMid, angleOut);
            if (error) return error;
            top -= 3;
            stroker->angleIn = angleOut;
        }
        stroker->center = to;
        return 0;
    }

    int End() {
        if (stroker->subpathOpen) {
            int error = AddCap(stroker->angleIn);
            if (!error) error = AddReverseLeft();
            if (error) return error;
            stroker->center = stroker->subpathStart;
            error = AddCap(stroker->subpathAngle + AnglePi);
            if (!error) CloseBorder(stroker->borders[0], false);
            return error;
        }
        if (stroker->center.x != stroker->subpathStart.x || stroker->center.y != stroker->subpathStart.y) {
            if (const int error = LineTo(stroker->subpathStart)) return error;
        }
        stroker->angleOut = stroker->subpathAngle;
        if (const int error = ProcessCorner(stroker->subpathLineLength)) return error;
        CloseBorder(stroker->borders[0], false);
        CloseBorder(stroker->borders[1], true);
        return 0;
    }

    int Parse(const GuestOutline& outline, bool opened) {
        Rewind();
        std::uint32_t first = 0;
        for (int contour = 0; contour < static_cast<std::int16_t>(outline.n_contours); ++contour) {
            std::int16_t end = 0;
            if (!outline.contours || !GuestCopyIn_nid_no_patch(&end, outline.contours + contour, sizeof(end))) GuestFault_nid_no_patch(function);
            const auto last = static_cast<std::uint32_t>(static_cast<std::int32_t>(end));
            if (last > first) {
                if (end < 0) GuestFault_nid_no_patch(function);
                if (const int error = ParseContour(outline, first, last, opened)) return error;
            }
            first = last + 1;
        }
        return 0;
    }

    void CountBorder(std::uint32_t border, std::uint32_t& points, std::uint32_t& contours) {
        auto& source = Intact(stroker->borders[border]);
        points = 0;
        contours = 0;
        bool inContour = false;
        std::uint32_t ends = 0;
        for (std::uint32_t index = 0; index < source.pointCount; ++index) {
            const std::uint8_t tag = source.tags[index];
            if (((tag & TagBegin) != 0) == inContour) return;
            inContour = (tag & TagEnd) == 0;
            if (!inContour) ++ends;
        }
        if (inContour) return;
        source.valid = true;
        points = source.pointCount;
        contours = ends;
    }

    void ExportBorder(std::uint32_t border, GuestOutline* outline) {
        if (!stroker->borders[border].valid) return;
        const auto& source = Intact(stroker->borders[border]);
        GuestOutline target{};
        if (!outline || !GuestCopyIn_nid_no_patch(&target, outline, sizeof(target))) GuestFault_nid_no_patch(function);
        const auto pointBase = static_cast<std::int16_t>(target.n_points);
        const auto contourBase = static_cast<std::int16_t>(target.n_contours);
        std::vector<std::uint8_t> tags(source.pointCount);
        std::vector<std::uint16_t> contours;
        for (std::uint32_t index = 0; index < source.pointCount; ++index) {
            const std::uint8_t tag = source.tags[index];
            tags[index] = static_cast<std::uint8_t>((tag & TagOn) ? CurveTagOn : (tag & TagCubic) ? CurveTagCubic : CurveTagConic);
            if (tag & TagEnd) contours.push_back(static_cast<std::uint16_t>(target.n_points + index));
        }
        target.n_points = static_cast<std::uint16_t>(target.n_points + source.pointCount);
        target.n_contours = static_cast<std::uint16_t>(target.n_contours + contours.size());
        constexpr std::size_t CountBytes = offsetof(GuestOutline, n_points) + sizeof(target.n_points);
        if (!Write(target.points, pointBase, source.points, source.pointCount) || !Write(target.tags, pointBase, tags.data(), tags.size()) ||
            !Write(target.contours, contourBase, contours.data(), contours.size()) || !GuestCopyOut_nid_no_patch(outline, &target, CountBytes)) {
            GuestFault_nid_no_patch(function);
        }
    }

private:
    Stroker* stroker;
    const char* function;

    template <typename T>
    static bool Write(T* array, std::int16_t offset, const T* source, std::size_t count) {
        return count == 0 || (array && GuestCopyOut_nid_no_patch(array + offset, source, count * sizeof(T)));
    }

    GuestVector Sum(const GuestVector& a, const GuestVector& b) const {
        return {Add(a.x, b.x, function), Add(a.y, b.y, function)};
    }

    GuestVector Difference(const GuestVector& a, const GuestVector& b) const {
        return {Sub(a.x, b.x, function), Sub(a.y, b.y, function)};
    }

    GuestVector Middle(const GuestVector& a, const GuestVector& b) const {
        const GuestVector sum = Sum(a, b);
        return {sum.x / 2, sum.y / 2};
    }

    GuestVector Polar(std::int64_t length, std::int64_t angle) const {
        return OtVectorFromPolar(length, angle, function);
    }

    std::int64_t Atan2(const GuestVector& vector) const {
        return OtAtan2(vector.x, vector.y, function);
    }

    bool Close(const GuestVector& a, const GuestVector& b) const {
        const GuestVector delta = Difference(a, b);
        return IsSmall(delta.x) && IsSmall(delta.y);
    }

    void SplitConic(GuestVector* base) const {
        base[4] = base[2];
        base[3] = Middle(base[2], base[1]);
        base[1] = Middle(base[0], base[1]);
        base[2] = Middle(base[3], base[1]);
    }

    void SplitCubic(GuestVector* base) const {
        const GuestVector middle = Middle(base[1], base[2]);
        base[6] = base[3];
        base[5] = Middle(base[3], base[2]);
        base[1] = Middle(base[0], base[1]);
        base[2] = Middle(base[1], middle);
        base[4] = Middle(base[5], middle);
        base[3] = Middle(base[2], base[4]);
    }

    bool ConicIsSmallEnough(const GuestVector* base, std::int64_t& angleIn, std::int64_t& angleOut) const {
        const GuestVector d1 = Difference(base[1], base[2]);
        const GuestVector d2 = Difference(base[0], base[1]);
        const bool close1 = IsSmall(d1.x) && IsSmall(d1.y);
        const bool close2 = IsSmall(d2.x) && IsSmall(d2.y);
        if (!close1 || !close2) {
            angleIn = Atan2(close1 ? d2 : d1);
            angleOut = Atan2(close2 ? d1 : d2);
        }
        return Magnitude(AngleDiff(angleIn, angleOut)) < SmallConicThreshold;
    }

    bool CubicIsSmallEnough(const GuestVector* base, std::int64_t& angleIn, std::int64_t& angleMid, std::int64_t& angleOut) const {
        const GuestVector d1 = Difference(base[2], base[3]);
        const GuestVector d2 = Difference(base[1], base[2]);
        const GuestVector d3 = Difference(base[0], base[1]);
        const bool close1 = IsSmall(d1.x) && IsSmall(d1.y);
        const bool close2 = IsSmall(d2.x) && IsSmall(d2.y);
        const bool close3 = IsSmall(d3.x) && IsSmall(d3.y);
        if (!close1 || !close2 || !close3) {
            angleIn = Atan2(!close1 ? d1 : !close2 ? d2 : d3);
            angleOut = Atan2(!close3 ? d3 : !close2 ? d2 : d1);
            angleMid = close2 ? AngleMean(angleIn, angleOut) : Atan2(d2);
        }
        return Magnitude(AngleDiff(angleIn, angleMid)) < SmallCubicThreshold && Magnitude(AngleDiff(angleMid, angleOut)) < SmallCubicThreshold;
    }

    Border& Intact(Border& border) const {
        if (border.pointCount > border.capacity) GuestFault_nid_no_patch(function);
        return border;
    }

    GuestVector& Last(Border& border) const {
        if (border.pointCount == 0) GuestFault_nid_no_patch(function);
        return Intact(border).points[border.pointCount - 1];
    }

    int Grow(Border& border, std::uint32_t added) const {
        const std::uint32_t needed = Intact(border).pointCount + added;
        if (needed <= border.capacity) return 0;
        std::uint32_t capacity = border.capacity;
        while (capacity < needed) capacity += (capacity >> 1) + 16;
        int error = 0;
        border.points = static_cast<GuestVector*>(OtMemRealloc(border.memory, sizeof(GuestVector), border.capacity, capacity, border.points, &error));
        if (error) return error;
        border.tags = static_cast<std::uint8_t*>(OtMemRealloc(border.memory, sizeof(std::uint8_t), border.capacity, capacity, border.tags, &error));
        if (!error) border.capacity = capacity;
        return error;
    }

    void Append(Border& border, const GuestVector& point, std::uint8_t tag) const {
        border.points[border.pointCount] = point;
        border.tags[border.pointCount] = tag;
        ++border.pointCount;
    }

    void CloseBorder(Border& border, bool reverse) const {
        const auto start = static_cast<std::uint32_t>(border.start);
        std::uint32_t count = border.pointCount;
        if (count <= start + 1) {
            border.pointCount = start;
        } else {
            if (border.start < 0) GuestFault_nid_no_patch(function);
            border.pointCount = --count;
            border.points[start] = border.points[count];
            if (reverse) {
                std::reverse(border.points + start + 1, border.points + count);
                std::reverse(border.tags + start + 1, border.tags + count);
            }
            border.tags[start] |= TagBegin;
            border.tags[count - 1] |= TagEnd;
        }
        border.start = -1;
        border.movable = false;
    }

    int AddLine(Border& border, const GuestVector& to, bool movable) const {
        if (border.movable) {
            Last(border) = to;
        } else {
            if (border.pointCount > 0 && Close(Last(border), to)) return 0;
            if (const int error = Grow(border, 1)) return error;
            Append(border, to, TagOn);
        }
        border.movable = movable;
        return 0;
    }

    int AddConic(Border& border, const GuestVector& control, const GuestVector& to) const {
        const int error = Grow(border, 2);
        if (!error) {
            Append(border, control, 0);
            Append(border, to, TagOn);
        }
        border.movable = false;
        return error;
    }

    int AddCubic(Border& border, const GuestVector& control1, const GuestVector& control2, const GuestVector& to) const {
        const int error = Grow(border, 3);
        if (!error) {
            Append(border, control1, TagCubic);
            Append(border, control2, TagCubic);
            Append(border, to, TagOn);
        }
        border.movable = false;
        return error;
    }

    int AddArc(Border& border, std::int64_t angleStart, std::int64_t angleDiff) const {
        const std::int64_t radius = stroker->radius;
        const std::int64_t rotate = angleDiff >= 0 ? AnglePi2 : -AnglePi2;
        GuestVector from = Sum(Polar(radius, angleStart), stroker->center);
        std::int64_t angle = angleStart;
        std::int64_t total = angleDiff;
        while (total != 0) {
            const std::int64_t step = std::clamp(total, -ArcCubicAngle, ArcCubicAngle);
            const std::int64_t next = angle + step;
            const std::int64_t theta = Magnitude(step) >> 1;
            const GuestVector to = Sum(Polar(radius, next), stroker->center);
            const std::int64_t length = MulDiv(radius, sceFreeTypeOtSin_nid_no_patch(theta) * 4, (One + sceFreeTypeOtCos_nid_no_patch(theta)) * 3, function);
            const GuestVector control1 = Sum(Polar(length, angle + rotate), from);
            const GuestVector control2 = Sum(Polar(length, next - rotate), to);
            if (const int error = AddCubic(border, control1, control2, to)) return error;
            from = to;
            total -= step;
            angle = next;
        }
        return 0;
    }

    int MoveTo(Border& border, const GuestVector& to) const {
        if (border.start >= 0) CloseBorder(border, false);
        border.start = static_cast<std::int32_t>(border.pointCount);
        border.movable = false;
        return AddLine(border, to, false);
    }

    int AddRound(int side) const {
        auto& border = stroker->borders[side];
        const std::int64_t rotate = SideToRotate(side);
        std::int64_t total = AngleDiff(stroker->angleIn, stroker->angleOut);
        if (total == AnglePi) total = -rotate * 2;
        const int error = AddArc(border, stroker->angleIn + rotate, total);
        border.movable = false;
        return error;
    }

    int AddCap(std::int64_t angle) {
        auto& border = stroker->borders[0];
        const std::int64_t rotate = SideToRotate(0);
        const std::int64_t radius = stroker->radius;
        if (stroker->lineCap == LineCapRound) {
            stroker->angleIn = angle;
            stroker->angleOut = angle + AnglePi;
            return AddRound(0);
        }
        if (stroker->lineCap != LineCapSquare && stroker->lineCap != LineCapButt) return 0;
        const GuestVector offset = stroker->lineCap == LineCapSquare ? Polar(radius, angle) : GuestVector{};
        const int error = AddLine(border, Sum(Sum(offset, Polar(radius, angle + rotate)), stroker->center), false);
        return error ? error : AddLine(border, Sum(Sum(offset, Polar(radius, angle - rotate)), stroker->center), false);
    }

    int AddInside(int side, std::int64_t lineLength) const {
        auto& border = stroker->borders[side];
        const std::int64_t rotate = SideToRotate(side);
        const std::int64_t theta = AngleDiff(stroker->angleIn, stroker->angleOut) / 2;
        bool intersect = false;
        if (border.movable && lineLength != 0) {
            const std::int64_t minimum = Magnitude(MulFix(stroker->radius, sceFreeTypeOtTan_nid_no_patch(theta), function));
            intersect = stroker->lineLength >= minimum && lineLength >= minimum;
        }
        GuestVector delta{};
        if (intersect) {
            delta = Polar(DivFix(stroker->radius, sceFreeTypeOtCos_nid_no_patch(theta), function), stroker->angleIn + theta + rotate);
        } else {
            delta = Polar(stroker->radius, stroker->angleOut + rotate);
            border.movable = false;
        }
        return AddLine(border, Sum(delta, stroker->center), false);
    }

    int AddOutside(int side, std::int64_t lineLength) const {
        if (stroker->lineJoin == LineJoinRound) return AddRound(side);
        auto& border = stroker->borders[side];
        const std::int64_t rotate = SideToRotate(side);
        const std::int64_t radius = stroker->radius;
        const bool fixedBevel = stroker->lineJoin != LineJoinMiterVariable;
        const auto end = [&] { return Sum(Polar(radius, stroker->angleOut + rotate), stroker->center); };
        bool bevel = stroker->lineJoin == LineJoinBevel;
        std::int64_t theta = 0;
        std::int64_t phi = 0;
        std::int64_t cosine = 0;
        std::int64_t sigma = 0;
        if (!bevel) {
            theta = AngleDiff(stroker->angleIn, stroker->angleOut);
            if (theta == AnglePi) {
                theta = rotate;
                phi = stroker->angleIn;
            } else {
                theta /= 2;
                phi = stroker->angleIn + theta + rotate;
            }
            cosine = sceFreeTypeOtCos_nid_no_patch(theta);
            sigma = MulFix(stroker->miterLimit, cosine, function);
            bevel = sigma < One && (fixedBevel || Magnitude(theta) > 57);
        }
        int error = 0;
        if (!bevel) {
            error = AddLine(border, Sum(Polar(DivFix(radius, cosine, function), phi), stroker->center), false);
        } else if (fixedBevel) {
            border.movable = false;
            return AddLine(border, end(), false);
        } else {
            const GuestVector middle = Sum(Polar(MulFix(radius, stroker->miterLimit, function), phi), stroker->center);
            const std::int64_t length = MulDiv(radius, One - sigma, Magnitude(sceFreeTypeOtSin_nid_no_patch(theta)), function);
            error = AddLine(border, Sum(Polar(length, phi + rotate), middle), false);
            if (!error) error = AddLine(border, Sum(Polar(length, phi - rotate), middle), false);
        }
        return error || lineLength != 0 ? error : AddLine(border, end(), false);
    }

    int ProcessCorner(std::int64_t lineLength) const {
        const std::int64_t turn = AngleDiff(stroker->angleIn, stroker->angleOut);
        if (turn == 0) return 0;
        const int inside = turn < 0 ? 1 : 0;
        const int error = AddInside(inside, lineLength);
        return error ? error : AddOutside(1 - inside, lineLength);
    }

    int StartSubPath(std::int64_t angle, std::int64_t lineLength) {
        const GuestVector delta = Polar(stroker->radius, angle + AnglePi2);
        if (const int error = MoveTo(stroker->borders[0], Sum(stroker->center, delta))) return error;
        const int error = MoveTo(stroker->borders[1], Difference(stroker->center, delta));
        stroker->subpathAngle = angle;
        stroker->firstPoint = false;
        stroker->subpathLineLength = lineLength;
        return error;
    }

    int JoinArc(bool& firstArc, const GuestVector& start, std::int64_t angleIn, std::int64_t threshold) {
        if (firstArc) {
            firstArc = false;
            if (stroker->firstPoint) return StartSubPath(angleIn, 0);
            stroker->angleOut = angleIn;
            return ProcessCorner(0);
        }
        if (Magnitude(AngleDiff(stroker->angleIn, angleIn)) <= threshold) return 0;
        stroker->center = start;
        stroker->angleOut = angleIn;
        stroker->lineJoin = LineJoinRound;
        const int error = ProcessCorner(0);
        stroker->lineJoin = stroker->lineJoinSaved;
        return error;
    }

    bool Reversed(Border& border, std::int64_t direction, const GuestVector& end) const {
        return Magnitude(AngleDiff(direction, Atan2(Difference(end, Last(border))))) > AnglePi / 2;
    }

    GuestVector Intersection(const GuestVector& arcStart, const GuestVector& arcEnd, const GuestVector& start, const GuestVector& end) const {
        const GuestVector chord = Difference(end, start);
        const std::int64_t alpha = Atan2(chord);
        const std::int64_t beta = Atan2(Difference(arcStart, start));
        const std::int64_t gamma = Atan2(Difference(arcEnd, end));
        const std::int64_t sinA = Magnitude(sceFreeTypeOtSin_nid_no_patch(alpha - gamma));
        const std::int64_t sinB = Magnitude(sceFreeTypeOtSin_nid_no_patch(beta - gamma));
        return Sum(Polar(MulDiv(OtVectorLength(chord, function), sinA, sinB, function), beta), start);
    }

    int AddConicArc(const GuestVector* arc, std::int64_t angleIn, std::int64_t angleOut) const {
        const std::int64_t theta = AngleDiff(angleIn, angleOut) / 2;
        const std::int64_t phi = angleIn + theta;
        const std::int64_t length = DivFix(stroker->radius, sceFreeTypeOtCos_nid_no_patch(theta), function);
        const std::int64_t direction = stroker->handleWideStrokes ? Atan2(Difference(arc[0], arc[2])) : 0;
        for (int side = 0; side <= 1; ++side) {
            auto& border = stroker->borders[side];
            const std::int64_t rotate = SideToRotate(side);
            const GuestVector control = Sum(Polar(length, phi + rotate), arc[1]);
            const GuestVector end = Sum(Polar(stroker->radius, angleOut + rotate), arc[0]);
            int error = 0;
            if (stroker->handleWideStrokes && Reversed(border, direction, end)) {
                const GuestVector start = Last(border);
                border.movable = false;
                error = AddLine(border, Intersection(arc[2], arc[0], start, end), false);
                if (!error) error = AddLine(border, end, false);
                if (!error) error = AddConic(border, control, start);
                if (!error) error = AddLine(border, end, false);
            } else {
                error = AddConic(border, control, end);
            }
            if (error) return error;
        }
        return 0;
    }

    int AddCubicArc(const GuestVector* arc, std::int64_t angleIn, std::int64_t angleMid, std::int64_t angleOut) const {
        const std::int64_t theta1 = AngleDiff(angleIn, angleMid) / 2;
        const std::int64_t theta2 = AngleDiff(angleMid, angleOut) / 2;
        const std::int64_t phi1 = AngleMean(angleIn, angleMid);
        const std::int64_t phi2 = AngleMean(angleMid, angleOut);
        const std::int64_t length1 = DivFix(stroker->radius, sceFreeTypeOtCos_nid_no_patch(theta1), function);
        const std::int64_t length2 = DivFix(stroker->radius, sceFreeTypeOtCos_nid_no_patch(theta2), function);
        const std::int64_t direction = stroker->handleWideStrokes ? Atan2(Difference(arc[0], arc[3])) : 0;
        for (int side = 0; side <= 1; ++side) {
            auto& border = stroker->borders[side];
            const std::int64_t rotate = SideToRotate(side);
            const GuestVector control1 = Sum(Polar(length1, phi1 + rotate), arc[2]);
            const GuestVector control2 = Sum(Polar(length2, phi2 + rotate), arc[1]);
            const GuestVector end = Sum(Polar(stroker->radius, angleOut + rotate), arc[0]);
            int error = 0;
            if (stroker->handleWideStrokes && Reversed(border, direction, end)) {
                const GuestVector start = Last(border);
                border.movable = false;
                error = AddLine(border, Intersection(arc[3], arc[0], start, end), false);
                if (!error) error = AddLine(border, end, false);
                if (!error) error = AddCubic(border, control2, control1, start);
                if (!error) error = AddLine(border, end, false);
            } else {
                error = AddCubic(border, control1, control2, end);
            }
            if (error) return error;
        }
        return 0;
    }

    int AddReverseLeft() const {
        auto& right = stroker->borders[0];
        auto& left = Intact(stroker->borders[1]);
        if (left.start < 0) GuestFault_nid_no_patch(function);
        const auto start = static_cast<std::uint32_t>(left.start);
        if (left.pointCount <= start) return 0;
        if (const int error = Grow(right, left.pointCount - start)) return error;
        for (std::uint32_t index = left.pointCount; index > start; --index) {
            Append(right, left.points[index - 1], static_cast<std::uint8_t>(left.tags[index - 1] & ~TagBeginEnd));
        }
        left.pointCount = start;
        right.movable = false;
        left.movable = false;
        return 0;
    }

    int ParseContour(const GuestOutline& outline, std::uint32_t first, std::uint32_t last, bool opened) {
        const std::size_t count = std::size_t{last} - first + 1;
        std::vector<GuestVector> points(count);
        std::vector<std::uint8_t> tags(count);
        if (!outline.points || !outline.tags || !GuestCopyIn_nid_no_patch(points.data(), outline.points + first, count * sizeof(GuestVector)) ||
            !GuestCopyIn_nid_no_patch(tags.data(), outline.tags + first, count)) {
            GuestFault_nid_no_patch(function);
        }
        const auto tagAt = [&](int index) { return tags[static_cast<std::size_t>(index)] & 3; };
        const auto pointAt = [&](int index) -> const GuestVector& { return points[static_cast<std::size_t>(index)]; };
        const int end = static_cast<int>(count) - 1;
        int limit = end;
        int point = 0;
        GuestVector start = points.front();
        if (tagAt(0) == CurveTagCubic) return InvalidOutline;
        if (tagAt(0) == CurveTagConic) {
            if (tagAt(end) == CurveTagOn) {
                start = points.back();
                --limit;
            } else {
                start = Middle(start, points.back());
            }
            --point;
        }
        Begin(start, opened);
        while (point < limit) {
            ++point;
            int error = 0;
            if (tagAt(point) == CurveTagOn) {
                error = LineTo(pointAt(point));
            } else if (tagAt(point) == CurveTagConic) {
                GuestVector control = pointAt(point);
                bool open = true;
                while (open && !error && point < limit) {
                    ++point;
                    const GuestVector next = pointAt(point);
                    if (tagAt(point) == CurveTagOn) {
                        error = ConicTo(control, next);
                        open = false;
                    } else if (tagAt(point) == CurveTagConic) {
                        error = ConicTo(control, Middle(control, next));
                        control = next;
                    } else {
                        return InvalidOutline;
                    }
                }
                if (open && !error) error = ConicTo(control, start);
            } else {
                if (point + 1 > limit || tagAt(point + 1) != CurveTagCubic) return InvalidOutline;
                point += 2;
                error = CubicTo(pointAt(point - 2), pointAt(point - 1), point <= limit ? pointAt(point) : start);
            }
            if (error) return error;
        }
        return stroker->firstPoint ? 0 : End();
    }
};

class OutlineStroke final : public GlyphStroke {
public:
    explicit OutlineStroke(void* stroker) : stroker(stroker) {}

    int Parse(GuestOutline& outline, std::uint32_t& points, std::uint32_t& contours) override {
        const int error = sceFreeTypeOtStrokerParseOutline_nid_no_patch(stroker, &outline, 0);
        if (!error) sceFreeTypeOtStrokerGetCounts_nid_no_patch(stroker, &points, &contours);
        return error;
    }

    void Export(GuestOutline& outline) override {
        sceFreeTypeOtStrokerExport_nid_no_patch(stroker, &outline);
    }

private:
    void* stroker;
};

class BorderStroke final : public GlyphStroke {
public:
    BorderStroke(void* stroker, bool inside) : stroker(stroker), inside(inside) {}

    int Parse(GuestOutline& outline, std::uint32_t& points, std::uint32_t& contours) override {
        const bool trueType = sceFreeTypeOtOutlineGetOrientation_nid_no_patch(&outline) == OrientationTrueType;
        border = trueType == inside ? 1 : 0;
        const int error = sceFreeTypeOtStrokerParseOutline_nid_no_patch(stroker, &outline, 0);
        if (!error) sceFreeTypeOtStrokerGetBorderCounts_nid_no_patch(stroker, border, &points, &contours);
        return error;
    }

    void Export(GuestOutline& outline) override {
        sceFreeTypeOtStrokerExportBorder_nid_no_patch(stroker, border, &outline);
    }

private:
    void* stroker;
    bool inside;
    std::uint32_t border = 0;
};

}

extern "C" {

int APS5_VABI sceFreeTypeOtStrokerNew_nid_no_patch(GuestLibrary* library, void** stroker) {
    if (!library) return InvalidArgument;
    GuestMemoryRec* memory = LibraryMemory(library, __func__);
    int error = 0;
    auto* created = static_cast<Stroker*>(OtMemAlloc(memory, sizeof(Stroker), &error));
    if (!error) {
        created->library = library;
        for (auto& border : created->borders) {
            border.memory = memory;
            border.start = -1;
        }
    }
    if (!stroker || !GuestCopyOut_nid_no_patch(stroker, &created, sizeof(created))) {
        OtMemFree(memory, created);
        GuestFault_nid_no_patch(__func__);
    }
    return error;
}
APS5_EXPORT("eqGCaeizvWM", sceFreeTypeOtStrokerNew_nid_no_patch);

void APS5_VABI sceFreeTypeOtStrokerSet_nid_no_patch(void* stroker, std::int64_t radius, std::int32_t lineCap, std::int32_t lineJoin, std::int64_t miterLimit) {
    if (!stroker) GuestFault_nid_no_patch(__func__);
    auto& target = *static_cast<Stroker*>(stroker);
    target.radius = radius;
    target.lineCap = lineCap;
    target.lineJoin = lineJoin;
    target.lineJoinSaved = lineJoin;
    target.miterLimit = std::max(miterLimit, One);
    Stroke(stroker, __func__).Rewind();
}
APS5_EXPORT("B3uU5aDZn94", sceFreeTypeOtStrokerSet_nid_no_patch);

void APS5_VABI sceFreeTypeOtStrokerRewind_nid_no_patch(void* stroker) {
    if (stroker) Stroke(stroker, __func__).Rewind();
}
APS5_EXPORT("Po8kyd3DlIw", sceFreeTypeOtStrokerRewind_nid_no_patch);

void APS5_VABI sceFreeTypeOtStrokerDone_nid_no_patch(void* stroker) {
    if (!stroker) return;
    auto& target = *static_cast<Stroker*>(stroker);
    GuestMemoryRec* memory = target.borders[0].memory;
    for (auto& border : target.borders) {
        OtMemFree(memory, border.points);
        OtMemFree(memory, border.tags);
    }
    OtMemFree(memory, stroker);
}
APS5_EXPORT("+RLa-6fbshA", sceFreeTypeOtStrokerDone_nid_no_patch);

int APS5_VABI sceFreeTypeOtStrokerParseOutline_nid_no_patch(void* stroker, const GuestOutline* outline, std::uint8_t opened) {
    if (!stroker || !outline) return InvalidArgument;
    GuestOutline header{};
    if (!GuestCopyIn_nid_no_patch(&header, outline, sizeof(header))) GuestFault_nid_no_patch(__func__);
    return Stroke(stroker, __func__).Parse(header, opened != 0);
}
APS5_EXPORT("RvFx7dv9ThU", sceFreeTypeOtStrokerParseOutline_nid_no_patch);

int APS5_VABI sceFreeTypeOtStrokerBeginSubPath_nid_no_patch(void* stroker, const GuestVector* to, std::uint8_t open) {
    Stroke(stroker, __func__).Begin(ReadVector(to, __func__), open != 0);
    return 0;
}
APS5_EXPORT("xj3tNJptfLI", sceFreeTypeOtStrokerBeginSubPath_nid_no_patch);

int APS5_VABI sceFreeTypeOtStrokerEndSubPath_nid_no_patch(void* stroker) {
    return Stroke(stroker, __func__).End();
}
APS5_EXPORT("pBqh-Uh-gns", sceFreeTypeOtStrokerEndSubPath_nid_no_patch);

int APS5_VABI sceFreeTypeOtStrokerLineTo_nid_no_patch(void* stroker, const GuestVector* to) {
    return Stroke(stroker, __func__).LineTo(ReadVector(to, __func__));
}
APS5_EXPORT("cKndiZnt0EA", sceFreeTypeOtStrokerLineTo_nid_no_patch);

int APS5_VABI sceFreeTypeOtStrokerConicTo_nid_no_patch(void* stroker, const GuestVector* control, const GuestVector* to) {
    return Stroke(stroker, __func__).ConicTo(ReadVector(control, __func__), ReadVector(to, __func__));
}
APS5_EXPORT("TPKhRt1QIeE", sceFreeTypeOtStrokerConicTo_nid_no_patch);

int APS5_VABI sceFreeTypeOtStrokerCubicTo_nid_no_patch(void* stroker, const GuestVector* control1, const GuestVector* control2, const GuestVector* to) {
    return Stroke(stroker, __func__).CubicTo(ReadVector(control1, __func__), ReadVector(control2, __func__), ReadVector(to, __func__));
}
APS5_EXPORT("6+yXRlVrjbc", sceFreeTypeOtStrokerCubicTo_nid_no_patch);

int APS5_VABI sceFreeTypeOtStrokerGetBorderCounts_nid_no_patch(void* stroker, std::uint32_t border, std::uint32_t* points, std::uint32_t* contours) {
    std::uint32_t pointCount = 0;
    std::uint32_t contourCount = 0;
    const bool valid = stroker && border <= 1;
    if (valid) Stroke(stroker, __func__).CountBorder(border, pointCount, contourCount);
    if (points) WriteCount(points, pointCount, __func__);
    if (contours) WriteCount(contours, contourCount, __func__);
    return valid ? 0 : InvalidArgument;
}
APS5_EXPORT("LfyUi-LkdCk", sceFreeTypeOtStrokerGetBorderCounts_nid_no_patch);

int APS5_VABI sceFreeTypeOtStrokerGetCounts_nid_no_patch(void* stroker, std::uint32_t* points, std::uint32_t* contours) {
    std::uint32_t pointCounts[2]{};
    std::uint32_t contourCounts[2]{};
    Stroke stroke(stroker, __func__);
    for (std::uint32_t border = 0; border < 2; ++border) stroke.CountBorder(border, pointCounts[border], contourCounts[border]);
    WriteCount(points, pointCounts[0] + pointCounts[1], __func__);
    WriteCount(contours, contourCounts[0] + contourCounts[1], __func__);
    return 0;
}
APS5_EXPORT("rzIWh7FJnmU", sceFreeTypeOtStrokerGetCounts_nid_no_patch);

void APS5_VABI sceFreeTypeOtStrokerExportBorder_nid_no_patch(void* stroker, std::uint32_t border, GuestOutline* outline) {
    if (border <= 1) Stroke(stroker, __func__).ExportBorder(border, outline);
}
APS5_EXPORT("7cIS2cFG3PE", sceFreeTypeOtStrokerExportBorder_nid_no_patch);

void APS5_VABI sceFreeTypeOtStrokerExport_nid_no_patch(void* stroker, GuestOutline* outline) {
    Stroke stroke(stroker, __func__);
    stroke.ExportBorder(0, outline);
    stroke.ExportBorder(1, outline);
}
APS5_EXPORT("2rcvKZfm5rI", sceFreeTypeOtStrokerExport_nid_no_patch);

int APS5_VABI FT_Glyph_Stroke_nid_postfix(GuestGlyphRec** glyph, void* stroker, std::uint8_t destroy) {
    OutlineStroke stroke(stroker);
    return FreeTypeGlyphMutationStrokeHost_nid_no_patch(glyph, stroke, destroy, __func__);
}

int APS5_VABI sceFreeTypeOtGlyphStrokeBorder_nid_no_patch(GuestGlyphRec** glyph, void* stroker, std::uint8_t inside, std::uint8_t destroy) {
    BorderStroke stroke(stroker, inside != 0);
    return FreeTypeGlyphMutationStrokeHost_nid_no_patch(glyph, stroke, destroy, __func__);
}
APS5_EXPORT("BBRhYfYBDgU", sceFreeTypeOtGlyphStrokeBorder_nid_no_patch);

}
