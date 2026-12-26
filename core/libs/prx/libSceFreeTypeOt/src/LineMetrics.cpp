// Derived from FreeType src/sfnt/sfobjs.c and src/base/ftobjs.c (FreeType 2.4.11, commit c6a66b49e64e9a21c013f23c867d238cf1aa98cb).
// Copyright 1996-2012 by David Turner, Robert Wilhelm, and Werner Lemberg.
// This file is part of the FreeType project, and may only be used, modified, and distributed
// under the terms of the FreeType project license, LICENSE.TXT. By continuing to use, modify,
// or distribute this file you indicate that you have read the license and understand and accept it fully.

#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libc/include/General.hpp"

#include FT_TRUETYPE_TABLES_H

#include <cstdint>

using namespace FreeType;

namespace {

void UseHorizontalHeaderMetrics(FT_Face host) {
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

int PublishLineMetrics(GuestFaceRec** aface, int error, const char* caller) {
    if (error != 0 || !aface) return error;
    GuestFaceRec* face = nullptr;
    void* internal = nullptr;
    if (!GuestCopyIn_nid_no_patch(&face, aface, sizeof(face)) || !face || !GuestCopyIn_nid_no_patch(&internal, &face->internal, sizeof(internal)) ||
        !internal) {
        GuestFault_nid_no_patch(caller);
    }
    UseHorizontalHeaderMetrics(static_cast<GuestFace*>(internal)->host);
    FreeTypeSyncFace_nid_no_patch(face);
    return error;
}

}

extern "C" {

int APS5_VABI sceFreeTypeOtNewFace_nid_no_patch(GuestLibrary* library, const char* filepathname, std::int64_t faceIndex, GuestFaceRec** aface) {
    return PublishLineMetrics(aface, FreeTypeNewFace_nid_no_patch(library, filepathname, faceIndex, aface), __func__);
}
APS5_EXPORT("j-uMQE+unFY", sceFreeTypeOtNewFace_nid_no_patch);

int APS5_VABI sceFreeTypeOtNewMemoryFace_nid_no_patch(GuestLibrary* library, const unsigned char* fileBase, std::int64_t fileSize, std::int64_t faceIndex,
                                                      GuestFaceRec** aface) {
    return PublishLineMetrics(aface, FreeTypeNewMemoryFace_nid_no_patch(library, fileBase, fileSize, faceIndex, aface), __func__);
}
APS5_EXPORT("40Wa2neSLM0", sceFreeTypeOtNewMemoryFace_nid_no_patch);

int APS5_VABI sceFreeTypeOtOpenFace_nid_no_patch(GuestLibrary* library, const GuestOpenArgs* args, std::int64_t faceIndex, GuestFaceRec** aface) {
    return PublishLineMetrics(aface, FreeTypeOpenFace_nid_no_patch(library, args, faceIndex, aface), __func__);
}
APS5_EXPORT("OeNH41MA2Vs", sceFreeTypeOtOpenFace_nid_no_patch);

}
