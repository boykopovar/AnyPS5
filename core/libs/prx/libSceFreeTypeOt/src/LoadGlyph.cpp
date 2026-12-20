// Derived from FreeType src/base/ftobjs.c (FreeType 2.4.11, commit c6a66b49e64e9a21c013f23c867d238cf1aa98cb).
// Copyright 1996-2012 by David Turner, Robert Wilhelm, and Werner Lemberg.
// This file is part of the FreeType project, and may only be used, modified, and distributed
// under the terms of the FreeType project license, LICENSE.TXT. By continuing to use, modify,
// or distribute this file you indicate that you have read the license and understand and accept it fully.

#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libc/include/General.hpp"

#include <cstdint>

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
    return KeepClearedBitmap(target, FreeTypeLoadGlyph_nid_no_patch(face, glyphIndex, loadFlags));
}
APS5_EXPORT("M156RuYoUbU", sceFreeTypeOtLoadGlyph_nid_no_patch);

int APS5_VABI sceFreeTypeOtLoadChar_nid_no_patch(GuestFaceRec* face, std::uint64_t charCode, std::int32_t loadFlags) {
    LoadTarget target;
    if (!ReadTarget(face, target)) return FreeTypeLoadChar_nid_no_patch(face, charCode, loadFlags);
    return KeepClearedBitmap(target, FreeTypeLoadChar_nid_no_patch(face, charCode, loadFlags));
}
APS5_EXPORT("wPQ0rMK4-JU", sceFreeTypeOtLoadChar_nid_no_patch);

}
