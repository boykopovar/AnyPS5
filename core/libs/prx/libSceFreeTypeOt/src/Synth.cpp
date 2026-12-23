// Derived from FreeType src/base/ftsynth.c and src/base/ftcalc.c (FreeType 2.4.11, commit c6a66b49e64e9a21c013f23c867d238cf1aa98cb).
// Copyright 1996-2006, 2008, 2010, 2012 by David Turner, Robert Wilhelm, and Werner Lemberg.
// This file is part of the FreeType project, and may only be used, modified, and distributed
// under the terms of the FreeType project license, LICENSE.TXT. By continuing to use, modify,
// or distribute this file you indicate that you have read the license and understand and accept it fully.

#include "prx/libSceFreeTypeOt/include/OutlineTransform.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libc/include/general/ExportMacros.hpp"

#include FT_BITMAP_H
#include FT_SYNTHESIS_H

#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

using namespace FreeType;

namespace {

[[noreturn]] void SignedOverflow() {
    throw std::runtime_error("FT_GlyphSlot_Embolden: signed 64-bit overflow, undefined in FreeType 2.4.11, is not implemented");
}

std::uint64_t Magnitude(std::int64_t value) {
    if (value == std::numeric_limits<std::int64_t>::min()) SignedOverflow();
    return value < 0 ? 0 - static_cast<std::uint64_t>(value) : static_cast<std::uint64_t>(value);
}

FT_Pos MulFix(std::int64_t a, std::int64_t b) {
    const unsigned __int128 product = static_cast<unsigned __int128>(Magnitude(a)) * Magnitude(b) + 0x8000;
    if (product > static_cast<unsigned __int128>(std::numeric_limits<std::int64_t>::max())) SignedOverflow();
    const auto result = static_cast<std::int64_t>(product >> 16);
    return static_cast<FT_Pos>((a < 0) != (b < 0) ? -result : result);
}

void EmboldenOutline(FT_Outline& outline, FT_Pos xstr, FT_Pos ystr) {
    std::vector<GuestVector> points(outline.n_points);
    for (std::size_t index = 0; index < points.size(); ++index) points[index] = {outline.points[index].x, outline.points[index].y};
    GuestOutline guest{outline.n_contours, outline.n_points, points.empty() ? nullptr : points.data(), outline.tags, outline.contours, outline.flags};
    sceFreeTypeOtOutlineEmboldenXY_nid_no_patch(&guest, xstr, ystr);
    for (const GuestVector& point : points) {
        if (point.x < std::numeric_limits<FT_Pos>::min() || point.x > std::numeric_limits<FT_Pos>::max() ||
            point.y < std::numeric_limits<FT_Pos>::min() || point.y > std::numeric_limits<FT_Pos>::max()) {
            throw std::runtime_error("FT_GlyphSlot_Embolden: an outline coordinate outside the host FT_Pos range is not implemented");
        }
    }
    for (std::size_t index = 0; index < points.size(); ++index) {
        outline.points[index].x = static_cast<FT_Pos>(points[index].x);
        outline.points[index].y = static_cast<FT_Pos>(points[index].y);
    }
}

void Embolden(FT_GlyphSlot slot) {
    if (slot->format != FT_GLYPH_FORMAT_OUTLINE && slot->format != FT_GLYPH_FORMAT_BITMAP) return;
    FT_Pos xstr = MulFix(slot->face->units_per_EM, slot->face->size->metrics.y_scale) / 24;
    FT_Pos ystr = xstr;
    if (slot->format == FT_GLYPH_FORMAT_OUTLINE) {
        EmboldenOutline(slot->outline, xstr, ystr);
    } else {
        xstr &= ~63;
        if (xstr == 0) xstr = 1 << 6;
        ystr &= ~63;
        const std::int64_t rows = static_cast<std::int64_t>(ystr) >> 6;
        if (rows > std::numeric_limits<FT_Int>::max() || rows < std::numeric_limits<FT_Int>::min()) return;
        if (FT_GlyphSlot_Own_Bitmap(slot) != 0 || FT_Bitmap_Embolden(slot->library, &slot->bitmap, xstr, ystr) != 0) return;
    }
    if (slot->advance.x) slot->advance.x += xstr;
    if (slot->advance.y) slot->advance.y += ystr;
    slot->metrics.width += xstr;
    slot->metrics.height += ystr;
    slot->metrics.horiAdvance += xstr;
    slot->metrics.vertAdvance += ystr;
    if (slot->format == FT_GLYPH_FORMAT_BITMAP) slot->bitmap_top += static_cast<FT_Int>(ystr >> 6);
}

}

extern "C" {

void APS5_VABI sceFreeTypeOtGlyphSlotEmbolden_nid_no_patch(GuestGlyphSlotRec* slot) {
    if (const FT_GlyphSlot host = FreeTypeGlyphSlotHost_nid_no_patch(slot)) Embolden(host);
    FreeTypeSyncGlyphSlot_nid_no_patch(slot);
}
APS5_EXPORT("73vg+nRH68g", sceFreeTypeOtGlyphSlotEmbolden_nid_no_patch);

}
