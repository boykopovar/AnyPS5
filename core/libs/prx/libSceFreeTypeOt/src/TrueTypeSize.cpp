// Derived from FreeType src/truetype/ttdriver.c, src/truetype/ttobjs.c, src/base/ftobjs.c and src/base/ftcalc.c (FreeType 2.4.11, commit c6a66b49e64e9a21c013f23c867d238cf1aa98cb).
// Copyright 1996-2012 by David Turner, Robert Wilhelm, and Werner Lemberg.
// This file is part of the FreeType project, and may only be used, modified, and distributed
// under the terms of the FreeType project license, LICENSE.TXT. By continuing to use, modify,
// or distribute this file you indicate that you have read the license and understand and accept it fully.

#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libc/include/General.hpp"

#include FT_FONT_FORMATS_H
#include FT_TRUETYPE_TABLES_H

#include <cstdint>
#include <cstring>

using namespace FreeType;

namespace {

FT_Long MulFix(std::int64_t a, std::int64_t b) {
    const std::int64_t product = ((a < 0 ? -a : a) * (b < 0 ? -b : b) + 0x8000) >> 16;
    return static_cast<FT_Long>((a < 0) != (b < 0) ? -product : product);
}

FT_Long DivFix(std::int64_t a, std::int64_t b) {
    const auto quotient = static_cast<std::uint32_t>((((a < 0 ? -a : a) << 16) + ((b < 0 ? -b : b) >> 1)) / (b < 0 ? -b : b));
    return (a < 0) != (b < 0) ? -static_cast<FT_Long>(quotient) : static_cast<FT_Long>(quotient);
}

FT_Pos PixelRound(FT_Pos value) {
    return (value + 32) & ~FT_Pos{63};
}

bool SelectsStrike(FT_Face host, const FT_Size_RequestRec& request) {
    if (!FT_HAS_FIXED_SIZES(host) || request.type != FT_SIZE_REQUEST_TYPE_NOMINAL) return false;
    FT_Pos width = request.horiResolution ? (request.width * static_cast<FT_Pos>(request.horiResolution) + 36) / 72 : request.width;
    FT_Pos height = request.vertResolution ? (request.height * static_cast<FT_Pos>(request.vertResolution) + 36) / 72 : request.height;
    if (request.width && !request.height) height = width;
    else if (!request.width && request.height) width = height;
    for (FT_Int index = 0; index < host->num_fixed_sizes; ++index) {
        const FT_Bitmap_Size& strike = host->available_sizes[index];
        if (PixelRound(height) == PixelRound(strike.y_ppem) && PixelRound(width) == PixelRound(strike.x_ppem)) return true;
    }
    return false;
}

int RoundTrueTypeSize(GuestFaceRec* face, const FT_Size_RequestRec& request, int error, const char* caller) {
    if (error != 0) return error;
    void* internal = nullptr;
    if (!GuestCopyIn_nid_no_patch(&internal, &face->internal, sizeof(internal))) GuestFault_nid_no_patch(caller);
    const FT_Face host = static_cast<GuestFace*>(internal)->host;
    const char* format = FT_Get_Font_Format(host);
    if (!FT_IS_SCALABLE(host) || !format || std::strcmp(format, "TrueType") != 0 || SelectsStrike(host, request)) return 0;
    const auto* head = static_cast<const TT_Header*>(FT_Get_Sfnt_Table(host, FT_SFNT_HEAD));
    if (!head || !(head->Flags & 8)) return 0;
    FT_Size_Metrics& metrics = host->size->metrics;
    metrics.x_scale = DivFix(metrics.x_ppem << 6, host->units_per_EM);
    metrics.y_scale = DivFix(metrics.y_ppem << 6, host->units_per_EM);
    metrics.ascender = PixelRound(MulFix(host->ascender, metrics.y_scale));
    metrics.descender = PixelRound(MulFix(host->descender, metrics.y_scale));
    metrics.height = PixelRound(MulFix(host->height, metrics.y_scale));
    metrics.max_advance = PixelRound(MulFix(host->max_advance_width, metrics.x_scale));
    FreeTypeSyncSize_nid_no_patch(face);
    return 0;
}

}

extern "C" {

int APS5_VABI sceFreeTypeOtRequestSize_nid_no_patch(GuestFaceRec* face, const GuestSizeRequestRec* request) {
    const int error = FreeTypeRequestSize_nid_no_patch(face, request);
    if (error != 0) return error;
    GuestSizeRequestRec copy{};
    if (!GuestCopyIn_nid_no_patch(&copy, request, sizeof(copy))) GuestFault_nid_no_patch(__func__);
    return RoundTrueTypeSize(face, {static_cast<FT_Size_Request_Type>(copy.type), static_cast<FT_Long>(copy.width), static_cast<FT_Long>(copy.height),
        copy.horiResolution, copy.vertResolution}, 0, __func__);
}
APS5_EXPORT("PaDk9bdmdhU", sceFreeTypeOtRequestSize_nid_no_patch);

int APS5_VABI sceFreeTypeOtSetCharSize_nid_no_patch(GuestFaceRec* face, std::int64_t charWidth, std::int64_t charHeight,
                                                     std::uint32_t horizontalResolution, std::uint32_t verticalResolution) {
    const int error = FreeTypeSetCharSize_nid_no_patch(face, charWidth, charHeight, horizontalResolution, verticalResolution);
    if (!charWidth) charWidth = charHeight;
    else if (!charHeight) charHeight = charWidth;
    if (!horizontalResolution) horizontalResolution = verticalResolution;
    else if (!verticalResolution) verticalResolution = horizontalResolution;
    if (charWidth < 64) charWidth = 64;
    if (charHeight < 64) charHeight = 64;
    if (!horizontalResolution) horizontalResolution = verticalResolution = 72;
    return RoundTrueTypeSize(face, {FT_SIZE_REQUEST_TYPE_NOMINAL, static_cast<FT_Long>(charWidth), static_cast<FT_Long>(charHeight),
        horizontalResolution, verticalResolution}, error, __func__);
}
APS5_EXPORT("xuY99Qcb108", sceFreeTypeOtSetCharSize_nid_no_patch);

int APS5_VABI sceFreeTypeOtSetPixelSizes_nid_no_patch(GuestFaceRec* face, std::uint32_t pixelWidth, std::uint32_t pixelHeight) {
    const int error = FreeTypeSetPixelSizes_nid_no_patch(face, pixelWidth, pixelHeight);
    if (!pixelWidth) pixelWidth = pixelHeight;
    else if (!pixelHeight) pixelHeight = pixelWidth;
    if (pixelWidth < 1) pixelWidth = 1;
    if (pixelHeight < 1) pixelHeight = 1;
    if (pixelWidth >= 0xFFFFu) pixelWidth = 0xFFFFu;
    if (pixelHeight >= 0xFFFFu) pixelHeight = 0xFFFFu;
    return RoundTrueTypeSize(face, {FT_SIZE_REQUEST_TYPE_NOMINAL, static_cast<FT_Long>(pixelWidth << 6), static_cast<FT_Long>(pixelHeight << 6), 0, 0},
        error, __func__);
}
APS5_EXPORT("lJxMIwj81SQ", sceFreeTypeOtSetPixelSizes_nid_no_patch);

}
