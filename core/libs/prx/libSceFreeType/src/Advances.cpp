// Ported from FreeType 2.13.3 src/base/ftadvanc.c (FT_Get_Advance and FT_Get_Advances).
/****************************************************************************
 *
 * ftadvanc.c
 *
 *   Quick computation of advance widths (body).
 *
 * Copyright (C) 2008-2024 by
 * David Turner, Robert Wilhelm, and Werner Lemberg.
 *
 * This file is part of the FreeType project, and may only be used,
 * modified, and distributed under the terms of the FreeType project
 * license, LICENSE.TXT.  By continuing to use, modify, or distribute
 * this file you indicate that you have read the license and
 * understand and accept it fully.
 *
 */

#include "prx/libSceFreeType/libSceFreeType.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libSceFreeType/include/SmallBuffer.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include FT_ADVANCES_H

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <limits>
#include <stdexcept>

using namespace FreeType;

namespace {

bool CopyGuestIn(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

bool GuestBufferWritable(void* destination, std::size_t bytes) {
    const int savedErrno = errno;
    GuestArena::HostWrite write(destination, bytes);
    const bool writable = write.Open() && GuestWritable_nid_no_patch(destination, bytes);
    errno = savedErrno;
    return writable;
}

bool CopyGuestOut(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    GuestArena::HostWrite write(destination, bytes);
    const bool copied = write.Open() && GuestWritable_nid_no_patch(destination, bytes)
        && GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

int GetAdvances(GuestFaceRec* face, std::uint32_t start, std::uint32_t count, std::int32_t flags, std::int64_t* advances, bool single) {
    GuestFace* owner = FaceOf(face);
    if (!owner) return FT_Err_Invalid_Face_Handle;
    if (!advances) return FT_Err_Invalid_Argument;
    const auto numGlyphs = static_cast<std::uint32_t>(owner->host->num_glyphs);
    const std::uint32_t end = start + count;
    if (start >= numGlyphs || end < start || end > numGlyphs) return FT_Err_Invalid_Glyph_Index;
    if (count == 0) return 0;
    if (count > std::numeric_limits<std::size_t>::max() / sizeof(std::int64_t)) return FT_Err_Invalid_Argument;
    const std::size_t guestBytes = static_cast<std::size_t>(count) * sizeof(std::int64_t);
    if (guestBytes > std::numeric_limits<std::uintptr_t>::max() - reinterpret_cast<std::uintptr_t>(advances)) {
        return FT_Err_Invalid_Argument;
    }
    if (!GuestBufferWritable(advances, guestBytes)) return FT_Err_Invalid_Argument;

    SmallBuffer<FT_Fixed, 64> values;
    SmallBuffer<FT_Fixed, 64> repeat;
    if constexpr (sizeof(FT_Fixed) == sizeof(std::int64_t)) {
        values.ResizeUninitialized(count);
        if (!CopyGuestIn(values.Data(), advances, guestBytes)) return FT_Err_Invalid_Argument;
    }
    const auto query = [&](std::int32_t loadFlags) {
        const auto run = [&](FT_Fixed* output) {
            return single ? FT_Get_Advance(owner->host, start, loadFlags, output)
                          : FT_Get_Advances(owner->host, start, count, loadFlags, output);
        };
        if constexpr (sizeof(FT_Fixed) == sizeof(std::int64_t)) {
            return run(values.Data());
        } else {
            values.Assign(count, 0);
            repeat.Assign(count, 1);
            const FT_Error result = run(values.Data());
            if (run(repeat.Data()) != result) throw std::runtime_error("FreeType advance query: native query is not repeatable");
            return result;
        }
    };
    FT_Error error = query(flags | FT_ADVANCE_FLAG_FAST_ONLY);
    if (error == FT_Err_Unimplemented_Feature && !(flags & FT_ADVANCE_FLAG_FAST_ONLY)) {
        if constexpr (sizeof(FT_Fixed) == sizeof(std::int64_t)) {
            error = query(flags);
            SyncSlot(*owner);
        } else {
            SmallBuffer<std::int64_t, 64> loaded;
            loaded.ResizeUninitialized(count);
            const std::int64_t factor = (flags & FT_LOAD_NO_SCALE) ? 1 : 1024;
            std::uint32_t written = 0;
            for (; written < count; ++written) {
                error = FT_Load_Glyph(owner->host, start + written, flags | FT_LOAD_ADVANCE_ONLY);
                if (error) break;
                const FT_Vector advance = owner->host->glyph->advance;
                loaded[written] = static_cast<std::int64_t>((flags & FT_LOAD_VERTICAL_LAYOUT) ? advance.y : advance.x) * factor;
            }
            SyncSlot(*owner);
            if (written != 0 && !CopyGuestOut(advances, loaded.Data(), static_cast<std::size_t>(written) * sizeof(std::int64_t))) {
                return FT_Err_Invalid_Argument;
            }
            return error;
        }
    }
    if constexpr (sizeof(FT_Fixed) == sizeof(std::int64_t)) {
        if (!CopyGuestOut(advances, values.Data(), guestBytes)) return FT_Err_Invalid_Argument;
    } else {
        bool updated = false;
        for (std::uint32_t index = 0; index < count && !updated; ++index) {
            updated = values[index] == repeat[index];
        }
        if (updated) {
            SmallBuffer<std::int64_t, 64> guestAdvances;
            guestAdvances.ResizeUninitialized(count);
            if (!CopyGuestIn(guestAdvances.Data(), advances, guestBytes)) return FT_Err_Invalid_Argument;
            for (std::uint32_t index = 0; index < count; ++index) {
                if (values[index] == repeat[index]) guestAdvances[index] = values[index];
            }
            if (!CopyGuestOut(advances, guestAdvances.Data(), guestBytes)) return FT_Err_Invalid_Argument;
        }
    }
    return error;
}

}

extern "C" {

int APS5_VABI FreeTypeGetAdvance_nid_no_patch(GuestFaceRec* face, std::uint32_t glyphIndex, std::int32_t flags, std::int64_t* advance) {
    return GetAdvances(face, glyphIndex, 1, flags, advance, true);
}

int APS5_VABI FT_Get_Advance_nid_postfix(GuestFaceRec* face, std::uint32_t glyphIndex, std::int32_t flags, std::int64_t* advance) {
    return FreeTypeGetAdvance_nid_no_patch(face, glyphIndex, flags, advance);
}

int APS5_VABI FreeTypeGetAdvances_nid_no_patch(GuestFaceRec* face, std::uint32_t start, std::uint32_t count, std::int32_t flags, std::int64_t* advances) {
    return GetAdvances(face, start, count, flags, advances, false);
}

int APS5_VABI FT_Get_Advances_nid_postfix(GuestFaceRec* face, std::uint32_t start, std::uint32_t count, std::int32_t flags, std::int64_t* advances) {
    return FreeTypeGetAdvances_nid_no_patch(face, start, count, flags, advances);
}

}
