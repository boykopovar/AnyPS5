// Derived from FreeType src/base/ftadvanc.c and src/truetype/ttgload.c (FreeType 2.4.11, https://github.com/freetype/freetype/tree/c6a66b49e64e9a21c013f23c867d238cf1aa98cb).
// Copyright 1996-2012 by David Turner, Robert Wilhelm, and Werner Lemberg.
// This file is part of the FreeType project, and may only be used, modified, and distributed
// under the terms of the FreeType project license, LICENSE.TXT. By continuing to use, modify,
// or distribute this file you indicate that you have read the license and understand and accept it fully.

#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include FT_ADVANCES_H
#include FT_FONT_FORMATS_H

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

using namespace FreeType;

namespace {

bool UsesFastAdvances(std::int32_t flags) {
    return (flags & (FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING)) != 0 || FT_LOAD_TARGET_MODE(flags) == FT_RENDER_MODE_LIGHT;
}

int UseEmHeight(GuestFaceRec* face, std::uint32_t count, std::int32_t flags, std::int64_t* advances, int error, const char* caller) {
    if (error != 0 || count == 0 || !(flags & FT_LOAD_VERTICAL_LAYOUT) || !UsesFastAdvances(flags)) return error;
    const int savedErrno = errno;
    void* internal = nullptr;
    if (!GuestCopyIn_nid_no_patch(&internal, &face->internal, sizeof(internal))) GuestFault_nid_no_patch(caller);
    const FT_Face host = static_cast<GuestFace*>(internal)->host;
    const char* format = FT_Get_Font_Format(host);
    if (!FT_HAS_VERTICAL(host) && format && std::strcmp(format, "TrueType") == 0) {
        std::int64_t advance = host->units_per_EM;
        if (!(flags & FT_LOAD_NO_SCALE)) {
            const auto scale = static_cast<std::uint64_t>(static_cast<std::int64_t>(host->size->metrics.y_scale));
            advance = static_cast<std::int64_t>(static_cast<std::uint64_t>(advance) * scale + 32) / 64;
        }
        const std::vector<std::int64_t> values(count, advance);
        const std::size_t bytes = values.size() * sizeof(std::int64_t);
        const GuestArena::HostWrite write(advances, bytes);
        if (!write.Open() || !GuestCopyOut_nid_no_patch(advances, values.data(), bytes)) GuestFault_nid_no_patch(caller);
    }
    errno = savedErrno;
    return 0;
}

}

extern "C" {

int APS5_VABI sceFreeTypeOtGetAdvance_nid_no_patch(GuestFaceRec* face, std::uint32_t glyphIndex, std::int32_t flags, std::int64_t* advance) {
    return UseEmHeight(face, 1, flags, advance, FreeTypeGetAdvance_nid_no_patch(face, glyphIndex, flags, advance), "FT_Get_Advance_nid_postfix");
}
APS5_EXPORT("dMSDtQsYuJM", sceFreeTypeOtGetAdvance_nid_no_patch);

int APS5_VABI sceFreeTypeOtGetAdvances_nid_no_patch(GuestFaceRec* face, std::uint32_t start, std::uint32_t count, std::int32_t flags,
                                                    std::int64_t* advances) {
    return UseEmHeight(face, count, flags, advances, FreeTypeGetAdvances_nid_no_patch(face, start, count, flags, advances), "FT_Get_Advances_nid_postfix");
}
APS5_EXPORT("l55oKq6zmrA", sceFreeTypeOtGetAdvances_nid_no_patch);

}
