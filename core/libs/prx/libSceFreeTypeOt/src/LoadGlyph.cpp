// Derived from FreeType src/base/ftobjs.c and src/truetype/ttgload.c (FreeType 2.4.11, commit c6a66b49e64e9a21c013f23c867d238cf1aa98cb).
// Copyright 1996-2012 by David Turner, Robert Wilhelm, and Werner Lemberg.
// This file is part of the FreeType project, and may only be used, modified, and distributed
// under the terms of the FreeType project license, LICENSE.TXT. By continuing to use, modify,
// or distribute this file you indicate that you have read the license and understand and accept it fully.

#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/ClassicTrueType.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libc/include/General.hpp"

#include FT_FONT_FORMATS_H
#include FT_TRUETYPE_TABLES_H

#include <cstdint>
#include <cstring>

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

std::int32_t ClassicAutohintFlags(FT_Face host, std::int32_t flags) {
    constexpr std::int32_t decided = FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING | FT_LOAD_NO_AUTOHINT | FT_LOAD_FORCE_AUTOHINT;
    if ((flags & decided) || FT_LOAD_TARGET_MODE(flags) == FT_RENDER_MODE_LIGHT || !FT_IS_SCALABLE(host) || FT_IS_TRICKY(host)) return flags;
    const char* format = FT_Get_Font_Format(host);
    const auto* profile = static_cast<const TT_MaxProfile*>(FT_Get_Sfnt_Table(host, FT_SFNT_MAXP));
    if (!profile || !format || std::strcmp(format, "TrueType") != 0) return flags;
    return flags | (profile->maxSizeOfInstructions == 0 ? FT_LOAD_FORCE_AUTOHINT : FT_LOAD_NO_AUTOHINT);
}

int LoadRoundingComponents(const LoadTarget& target, FT_UInt glyph, std::int32_t flags) {
    const FT_Error error = LoadRoundedComponents(target.owner->host, glyph, flags);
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
