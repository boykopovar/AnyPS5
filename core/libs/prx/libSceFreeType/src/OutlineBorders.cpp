// Ported from FreeType 2.13.3 src/base/ftoutln.c (FT_Outline_Get_Orientation).
/****************************************************************************
 *
 * ftoutln.c
 *
 *   FreeType outline management (body).
 *
 * Copyright (C) 1996-2024 by
 * David Turner, Robert Wilhelm, and Werner Lemberg.
 *
 * This file is part of the FreeType project, and may only be used,
 * modified, and distributed under the terms of the FreeType project
 * license, LICENSE.TXT.  By continuing to use, modify, or distribute
 * this file you indicate that you have read the license and
 * understand and accept it fully.
 *
 */

// Ported from FreeType 2.13.3 src/base/ftstroke.c (FT_Outline_GetInsideBorder and FT_Outline_GetOutsideBorder).
/****************************************************************************
 *
 * ftstroke.c
 *
 *   FreeType path stroker (body).
 *
 * Copyright (C) 2002-2024 by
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
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <bit>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace {

bool Clockwise(const FreeType::GuestOutline* outline) {
    if (!outline) return true;
    FreeType::GuestOutline local{};
    if (!GuestCopyIn_nid_no_patch(&local, outline, sizeof(local)))
        throw std::invalid_argument("FreeType outline border: unreadable outline");
    if (local.n_points == 0) return true;
    if (!local.points) throw std::invalid_argument("FreeType outline border: null points");
    std::vector<FreeType::GuestVector> points(local.n_points);
    if (!GuestCopyIn_nid_no_patch(points.data(), local.points, points.size() * sizeof(FreeType::GuestVector)))
        throw std::invalid_argument("FreeType outline border: unreadable points");
    auto minimum = points[0];
    auto maximum = minimum;
    for (unsigned i = 1; i < local.n_points; ++i) {
        const auto point = points[i];
        minimum.x = std::min(minimum.x, point.x);
        minimum.y = std::min(minimum.y, point.y);
        maximum.x = std::max(maximum.x, point.x);
        maximum.y = std::max(maximum.y, point.y);
    }
    if (minimum.x == maximum.x || minimum.y == maximum.y) return false;
    constexpr std::int64_t limit = 0x1000000;
    if (minimum.x < -limit || minimum.y < -limit || maximum.x > limit || maximum.y > limit) return false;
    if (local.n_contours == 0) return false;
    if (!local.contours) throw std::invalid_argument("FreeType outline border: null contours");
    std::vector<std::uint16_t> contours(local.n_contours);
    if (!GuestCopyIn_nid_no_patch(contours.data(), local.contours, contours.size() * sizeof(std::uint16_t)))
        throw std::invalid_argument("FreeType outline border: unreadable contours");
    unsigned first = 0;
    for (unsigned contour = 0; contour < local.n_contours; ++contour) {
        const unsigned last = contours[contour];
        if (last < first || last >= local.n_points)
            throw std::invalid_argument("FreeType outline border: invalid contour endpoint");
        first = last + 1;
    }
    const auto magnitude = [](std::int64_t value) { return static_cast<std::uint32_t>(value < 0 ? -value : value); };
    const auto shift = [](std::uint32_t value) { const auto bits = std::bit_width(value); return bits > 15 ? bits - 15 : 0; };
    const auto xShift = shift(magnitude(maximum.x) | magnitude(minimum.x));
    const auto yShift = shift(static_cast<std::uint32_t>(maximum.y - minimum.y));
    std::int64_t area = 0;
    first = 0;
    for (unsigned contour = 0; contour < local.n_contours; ++contour) {
        const unsigned last = static_cast<unsigned>(contours[contour]);
        auto previous = points[last];
        previous.x >>= xShift;
        previous.y >>= yShift;
        for (unsigned i = first; i <= last; ++i) {
            auto current = points[i];
            current.x >>= xShift;
            current.y >>= yShift;
            area += (current.y - previous.y) * (current.x + previous.x);
            previous = current;
        }
        first = last + 1;
    }
    return area < 0;
}

}

extern "C" {

std::int32_t APS5_VABI FT_Outline_GetInsideBorder_nid_postfix(const FreeType::GuestOutline* outline) {
    return Clockwise(outline) ? 1 : 0;
}

std::int32_t APS5_VABI FT_Outline_GetOutsideBorder_nid_postfix(const FreeType::GuestOutline* outline) {
    return Clockwise(outline) ? 0 : 1;
}

}
