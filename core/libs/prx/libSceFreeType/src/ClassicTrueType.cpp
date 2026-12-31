// Derived from FreeType src/base/ftobjs.c, src/sfnt/sfobjs.c, src/truetype/ttgload.c and src/truetype/ttobjs.c (FreeType 2.4.11, https://github.com/freetype/freetype/commit/c6a66b49e64e9a21c013f23c867d238cf1aa98cb).
// Copyright 1996-2012 by David Turner, Robert Wilhelm, and Werner Lemberg.
// This file is part of the FreeType project, and may only be used, modified, and distributed
// under the terms of the FreeType project license, LICENSE.TXT. By continuing to use, modify,
// or distribute this file you indicate that you have read the license and understand and accept it fully.

#include "prx/libSceFreeType/include/ClassicTrueType.hpp"

#include FT_COLOR_H
#include FT_FONT_FORMATS_H
#include FT_OUTLINE_H
#include FT_TRUETYPE_TABLES_H

#include <cstdint>
#include <cstring>
#include <vector>

namespace {

constexpr FT_UInt ScaledComponentOffset = 0x800;
constexpr int ComponentDepthLimit = 100;
constexpr FT_UInt ComponentRecordLimit = 65535;
constexpr std::int32_t HelperLoadFlags = FT_LOAD_NO_BITMAP | FT_LOAD_NO_HINTING | FT_LOAD_NO_AUTOHINT;

struct ComponentShift {
    FT_UInt first;
    FT_UInt count;
    FT_Vector delta;
};

struct ComponentWalk {
    std::vector<ComponentShift> shifts;
    FT_UInt points = 0;
    FT_UInt records = 0;
};

FT_Pos GridDelta(FT_Long argument, FT_Fixed scale) {
    const FT_Pos offset = FT_MulFix(argument, scale);
    return ((offset + 32) & ~FT_Pos{63}) - offset;
}

bool CollectShifts(FT_Face host, FT_UInt glyph, FT_Vector delta, int depth, bool transformed, ComponentWalk& walk) {
    if (depth > ComponentDepthLimit) return false;
    if (FT_Load_Glyph(host, glyph, FT_LOAD_NO_RECURSE | HelperLoadFlags) != 0) return false;
    const FT_GlyphSlot slot = host->glyph;
    if (slot->format == FT_GLYPH_FORMAT_OUTLINE) {
        const auto count = static_cast<FT_UInt>(slot->outline.n_points);
        if (count > FT_OUTLINE_POINTS_MAX - walk.points) return false;
        if ((delta.x || delta.y) && count) walk.shifts.push_back({walk.points, count, delta});
        walk.points += count;
        return true;
    }
    if (slot->format != FT_GLYPH_FORMAT_COMPOSITE || transformed) return false;
    struct Component {
        FT_Int index;
        FT_UInt flags;
        FT_Int x;
        FT_Int y;
        FT_Matrix matrix;
    };
    const auto count = static_cast<FT_UInt>(slot->num_subglyphs);
    if (count > ComponentRecordLimit - walk.records) return false;
    walk.records += count;
    std::vector<Component> components(count);
    for (FT_UInt index = 0; index < components.size(); ++index) {
        Component& component = components[index];
        if (FT_Get_SubGlyph_Info(slot, index, &component.index, &component.flags, &component.x, &component.y, &component.matrix) != 0) return false;
    }
    for (const Component& component : components) {
        if (!(component.flags & FT_SUBGLYPH_FLAG_ARGS_ARE_XY_VALUES) || component.index < 0) return false;
        const bool scaled = component.flags & (FT_SUBGLYPH_FLAG_SCALE | FT_SUBGLYPH_FLAG_XY_SCALE | FT_SUBGLYPH_FLAG_2X2);
        FT_Vector own = delta;
        if ((component.flags & FT_SUBGLYPH_FLAG_ROUND_XY_TO_GRID) && (component.x || component.y)) {
            if (scaled && (component.flags & ScaledComponentOffset)) return false;
            own.x += GridDelta(component.x, host->size->metrics.x_scale);
            own.y += GridDelta(component.y, host->size->metrics.y_scale);
        }
        if (!CollectShifts(host, static_cast<FT_UInt>(component.index), own, depth + 1, scaled, walk)) return false;
    }
    return true;
}

void SetComponentMetrics(FT_Face host, FT_Pos topEdge) {
    const FT_GlyphSlot slot = host->glyph;
    FT_BBox box{};
    FT_Outline_Get_CBox(&slot->outline, &box);
    FT_Glyph_Metrics& metrics = slot->metrics;
    metrics.horiBearingX = box.xMin;
    metrics.horiBearingY = box.yMax;
    metrics.width = box.xMax - box.xMin;
    metrics.height = box.yMax - box.yMin;
    metrics.vertBearingX = metrics.horiBearingX - metrics.horiAdvance / 2;
    const FT_Fixed scale = host->size->metrics.y_scale;
    const auto* vertical = static_cast<const TT_VertHeader*>(FT_Get_Sfnt_Table(host, FT_SFNT_VHEA));
    if (vertical && vertical->number_Of_VMetrics > 0) {
        metrics.vertBearingY = FT_MulFix(static_cast<FT_Short>(FT_DivFix(FT_MulFix(topEdge, scale) - box.yMax, scale)), scale);
        return;
    }
    const auto* os2 = static_cast<const TT_OS2*>(FT_Get_Sfnt_Table(host, FT_SFNT_OS2));
    const auto* horizontal = static_cast<const TT_HoriHeader*>(FT_Get_Sfnt_Table(host, FT_SFNT_HHEA));
    const FT_Pos advance = os2 ? os2->sTypoAscender - os2->sTypoDescender : horizontal->Ascender - horizontal->Descender;
    const FT_Pos height = static_cast<FT_Short>(FT_DivFix(box.yMax - box.yMin, scale));
    metrics.vertBearingY = FT_MulFix((advance - height) / 2, scale);
}

bool HasColorLayers(FT_Face host, FT_UInt glyph, std::int32_t flags) {
    if (!(flags & FT_LOAD_COLOR)) return false;
    FT_LayerIterator iterator{};
    FT_UInt layer = 0;
    FT_UInt color = 0;
    return FT_Get_Color_Glyph_Layer(host, glyph, &layer, &color, &iterator);
}

bool IsTrueType(FT_Face host) {
    const char* format = FT_Get_Font_Format(host);
    return format && std::strcmp(format, "TrueType") == 0;
}

}

bool FreeType::RoundTrueTypeScale(FT_Face host) {
    if (!FT_IS_SCALABLE(host) || !host->size || !IsTrueType(host)) return false;
    const auto* head = static_cast<const TT_Header*>(FT_Get_Sfnt_Table(host, FT_SFNT_HEAD));
    if (!head || !(head->Flags & 8)) return false;
    FT_Size_Metrics& metrics = host->size->metrics;
    metrics.x_scale = FT_DivFix(FT_Long{metrics.x_ppem} << 6, host->units_per_EM);
    metrics.y_scale = FT_DivFix(FT_Long{metrics.y_ppem} << 6, host->units_per_EM);
    return true;
}

bool FreeType::RoundsComponentOffsets(FT_Face host, FT_Int32 flags) {
    if (!(flags & FT_LOAD_NO_HINTING) || (flags & (FT_LOAD_NO_SCALE | FT_LOAD_NO_RECURSE))) return false;
    if ((FT_IS_TRICKY(host) && !(flags & FT_LOAD_NO_AUTOHINT)) || FT_IS_VARIATION(host) || FT_IS_NAMED_INSTANCE(host)) return false;
    if (!host->size || !host->size->metrics.x_ppem || !host->size->metrics.y_ppem) return false;
    return IsTrueType(host);
}

FT_Error FreeType::LoadRoundedComponents(FT_Face host, FT_UInt glyph, FT_Int32 flags) {
    ComponentWalk walk;
    FT_Pos topEdge = 0;
    bool rounds = !HasColorLayers(host, glyph, flags) && CollectShifts(host, glyph, {}, 0, false, walk) && !walk.shifts.empty();
    const auto* vertical = static_cast<const TT_VertHeader*>(FT_Get_Sfnt_Table(host, FT_SFNT_VHEA));
    if (rounds && vertical && vertical->number_Of_VMetrics > 0) {
        rounds = FT_Load_Glyph(host, glyph, FT_LOAD_NO_SCALE | HelperLoadFlags) == 0;
        topEdge = host->glyph->metrics.vertBearingY + host->glyph->metrics.horiBearingY;
    }
    FT_Error error = rounds ? FT_Load_Glyph(host, glyph, (flags & ~FT_LOAD_RENDER) | FT_LOAD_IGNORE_TRANSFORM) : 0;
    const FT_GlyphSlot slot = host->glyph;
    if (!rounds || error != 0 || slot->format != FT_GLYPH_FORMAT_OUTLINE || static_cast<FT_UInt>(slot->outline.n_points) != walk.points) {
        return FT_Load_Glyph(host, glyph, flags);
    }
    for (const ComponentShift& shift : walk.shifts) {
        for (FT_UInt index = shift.first; index < shift.first + shift.count; ++index) {
            slot->outline.points[index].x += shift.delta.x;
            slot->outline.points[index].y += shift.delta.y;
        }
    }
    SetComponentMetrics(host, topEdge);
    if (!(flags & FT_LOAD_IGNORE_TRANSFORM)) {
        FT_Matrix matrix{};
        FT_Vector delta{};
        FT_Get_Transform(host, &matrix, &delta);
        FT_Outline_Transform(&slot->outline, &matrix);
        FT_Outline_Translate(&slot->outline, delta.x, delta.y);
        FT_Vector_Transform(&slot->advance, &matrix);
    }
    if ((flags & FT_LOAD_RENDER) && !(flags & FT_LOAD_BITMAP_METRICS_ONLY)) {
        FT_Render_Mode mode = FT_LOAD_TARGET_MODE(flags);
        if (mode == FT_RENDER_MODE_NORMAL && (flags & FT_LOAD_MONOCHROME)) mode = FT_RENDER_MODE_MONO;
        error = FT_Render_Glyph(slot, mode);
    }
    return error;
}

void FreeType::UseHorizontalHeaderMetrics(FT_Face host) {
    if (!FT_IS_SFNT(host) || !FT_IS_SCALABLE(host)) return;
    const auto* os2 = static_cast<const TT_OS2*>(FT_Get_Sfnt_Table(host, FT_SFNT_OS2));
    const auto* hhea = static_cast<const TT_HoriHeader*>(FT_Get_Sfnt_Table(host, FT_SFNT_HHEA));
    if (!os2 || !hhea || !(os2->fsSelection & 128)) return;
    FT_Short ascender = hhea->Ascender;
    FT_Short descender = hhea->Descender;
    auto height = static_cast<FT_Short>(ascender - descender + hhea->Line_Gap);
    if (!(ascender || descender)) {
        if (os2->sTypoAscender || os2->sTypoDescender) {
            ascender = os2->sTypoAscender;
            descender = os2->sTypoDescender;
            height = static_cast<FT_Short>(ascender - descender + os2->sTypoLineGap);
        } else {
            ascender = static_cast<FT_Short>(os2->usWinAscent);
            descender = static_cast<FT_Short>(-static_cast<FT_Short>(os2->usWinDescent));
            height = static_cast<FT_Short>(static_cast<FT_UShort>(ascender - descender));
        }
    }
    if (height < 0) height = static_cast<FT_Short>(-height);
    host->ascender = ascender;
    host->descender = descender;
    host->height = height;
    if (!FT_HAS_VERTICAL(host)) host->max_advance_height = height;
}
