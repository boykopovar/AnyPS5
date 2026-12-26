// Derived from FreeType src/base/ftobjs.c and src/truetype/ttgload.c (FreeType 2.4.11, commit c6a66b49e64e9a21c013f23c867d238cf1aa98cb).
// Copyright 1996-2012 by David Turner, Robert Wilhelm, and Werner Lemberg.
// This file is part of the FreeType project, and may only be used, modified, and distributed
// under the terms of the FreeType project license, LICENSE.TXT. By continuing to use, modify,
// or distribute this file you indicate that you have read the license and understand and accept it fully.

#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libc/include/General.hpp"

#include FT_COLOR_H
#include FT_FONT_FORMATS_H
#include FT_OUTLINE_H
#include FT_TRUETYPE_TABLES_H

#include <cstdint>
#include <cstring>
#include <vector>

using namespace FreeType;

namespace {

struct LoadTarget {
    GuestFace* owner = nullptr;
    GuestGlyphSlotRec* slot = nullptr;
    std::uint16_t grays = 0;
};

bool ReadTarget(GuestFaceRec* face, LoadTarget& target) {
    void* internal = nullptr;
    if (!face || !GuestCopyIn_nid_no_patch(&internal, &face->internal, sizeof(internal)) || !internal) return false;
    if (!GuestCopyIn_nid_no_patch(&target.slot, &face->glyph, sizeof(target.slot)) || !target.slot) return false;
    if (!GuestCopyIn_nid_no_patch(&target.grays, &target.slot->bitmap.num_grays, sizeof(target.grays))) return false;
    target.owner = static_cast<GuestFace*>(internal);
    return true;
}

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

std::int32_t ClassicAutohintFlags(FT_Face host, std::int32_t flags) {
    constexpr std::int32_t decided = FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING | FT_LOAD_NO_AUTOHINT | FT_LOAD_FORCE_AUTOHINT;
    if ((flags & decided) || FT_LOAD_TARGET_MODE(flags) == FT_RENDER_MODE_LIGHT || !FT_IS_SCALABLE(host) || FT_IS_TRICKY(host)) return flags;
    const char* format = FT_Get_Font_Format(host);
    const auto* profile = static_cast<const TT_MaxProfile*>(FT_Get_Sfnt_Table(host, FT_SFNT_MAXP));
    if (!profile || !format || std::strcmp(format, "TrueType") != 0) return flags;
    return flags | (profile->maxSizeOfInstructions == 0 ? FT_LOAD_FORCE_AUTOHINT : FT_LOAD_NO_AUTOHINT);
}

bool RoundsComponentOffsets(FT_Face host, std::int32_t flags) {
    if (!(flags & FT_LOAD_NO_HINTING) || (flags & (FT_LOAD_NO_SCALE | FT_LOAD_NO_RECURSE))) return false;
    if ((FT_IS_TRICKY(host) && !(flags & FT_LOAD_NO_AUTOHINT)) || FT_IS_VARIATION(host) || FT_IS_NAMED_INSTANCE(host)) return false;
    if (!host->size || !host->size->metrics.x_ppem || !host->size->metrics.y_ppem) return false;
    const char* format = FT_Get_Font_Format(host);
    return format && std::strcmp(format, "TrueType") == 0;
}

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

int LoadRoundingComponents(const LoadTarget& target, FT_UInt glyph, std::int32_t flags) {
    const FT_Face host = target.owner->host;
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
        error = FT_Load_Glyph(host, glyph, flags);
        FreeTypeSyncGlyphSlot_nid_no_patch(target.slot);
        return error;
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
    FreeTypeSyncGlyphSlot_nid_no_patch(target.slot);
    return error;
}

int KeepClearedBitmap(const LoadTarget& target, int error) {
    if (error != 0) return error;
    const FT_GlyphSlot slot = target.owner->host->glyph;
    if (slot->format == FT_GLYPH_FORMAT_BITMAP) return error;
    slot->bitmap.width = 0;
    slot->bitmap.rows = 0;
    slot->bitmap.pitch = 0;
    slot->bitmap.pixel_mode = 0;
    slot->bitmap.num_grays = target.grays;
    slot->bitmap_left = 0;
    slot->bitmap_top = 0;
    FreeTypeSyncGlyphSlot_nid_no_patch(target.slot);
    return error;
}

}

extern "C" {

int APS5_VABI sceFreeTypeOtLoadGlyph_nid_no_patch(GuestFaceRec* face, std::uint32_t glyphIndex, std::int32_t loadFlags) {
    LoadTarget target;
    if (!ReadTarget(face, target)) return FreeTypeLoadGlyph_nid_no_patch(face, glyphIndex, loadFlags);
    loadFlags = ClassicAutohintFlags(target.owner->host, loadFlags);
    if (RoundsComponentOffsets(target.owner->host, loadFlags)) {
        return KeepClearedBitmap(target, LoadRoundingComponents(target, glyphIndex, loadFlags));
    }
    return KeepClearedBitmap(target, FreeTypeLoadGlyph_nid_no_patch(face, glyphIndex, loadFlags));
}
APS5_EXPORT("M156RuYoUbU", sceFreeTypeOtLoadGlyph_nid_no_patch);

int APS5_VABI sceFreeTypeOtLoadChar_nid_no_patch(GuestFaceRec* face, std::uint64_t charCode, std::int32_t loadFlags) {
    LoadTarget target;
    if (!ReadTarget(face, target)) return FreeTypeLoadChar_nid_no_patch(face, charCode, loadFlags);
    const FT_Face host = target.owner->host;
    loadFlags = ClassicAutohintFlags(host, loadFlags);
    if (RoundsComponentOffsets(host, loadFlags)) {
        const FT_ULong code = static_cast<std::uint32_t>(charCode);
        const FT_UInt glyph = host->charmap ? FT_Get_Char_Index(host, code) : static_cast<FT_UInt>(code);
        return KeepClearedBitmap(target, LoadRoundingComponents(target, glyph, loadFlags));
    }
    return KeepClearedBitmap(target, FreeTypeLoadChar_nid_no_patch(face, charCode, loadFlags));
}
APS5_EXPORT("wPQ0rMK4-JU", sceFreeTypeOtLoadChar_nid_no_patch);

}
