// Ported from FreeType 2.13.3 src/base/ftoutln.c (FT_Outline_New and FT_Outline_Done).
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

#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include FT_OUTLINE_H

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

using namespace FreeType;

namespace {

FT_Library ReadGuestLibrary(GuestLibrary* library, const char* func) {
    if (!library) return nullptr;
    FT_Library host = nullptr;
    if (reinterpret_cast<std::uintptr_t>(library) % alignof(GuestLibrary) != 0 || !GuestCopyIn_nid_no_patch(&host, &library->host, sizeof(host))) GuestFault_nid_no_patch(func);
    return host;
}

bool ReadOutline(GuestOutline& copy, const GuestOutline* outline) {
    if (!GuestCopyIn_nid_no_patch(&copy, outline, sizeof(copy))) return false;
    const int saved = errno;
    auto* target = const_cast<GuestOutline*>(outline);
    const GuestArena::HostWrite guard(target, sizeof(copy));
    const bool ok = guard.Open() && GuestWritable_nid_no_patch(target, sizeof(copy));
    errno = saved;
    return ok;
}

bool WriteOutline(GuestOutline* outline, const GuestOutline& value) {
    return GuestCopyOut_nid_no_patch(outline, &value, sizeof(value));
}

void ReleaseOwned(const GuestOutline& outline) {
    if (outline.flags & FT_OUTLINE_OWNER) {
        std::free(outline.points);
        std::free(outline.tags);
        std::free(outline.contours);
    }
}

}

extern "C" {

int APS5_VABI FT_Outline_Done_nid_postfix(GuestLibrary* library, GuestOutline* outline) {
    if (!library) return FT_Err_Invalid_Library_Handle;
    if (!outline) return FT_Err_Invalid_Outline;
    if (!ReadGuestLibrary(library, __func__)) return FT_Err_Invalid_Argument;
    GuestOutline current;
    if (!ReadOutline(current, outline)) return FT_Err_Invalid_Outline;
    ReleaseOwned(current);
    WriteOutline(outline, GuestOutline{});
    return 0;
}

int APS5_VABI FT_Outline_New_nid_postfix(GuestLibrary* library, std::uint32_t numPoints, std::int32_t numContours, GuestOutline* outline) {
    if (!library) return FT_Err_Invalid_Library_Handle;
    if (!outline) return FT_Err_Invalid_Argument;
    if (!ReadGuestLibrary(library, __func__)) return FT_Err_Invalid_Argument;
    if (!WriteOutline(outline, GuestOutline{})) return FT_Err_Invalid_Argument;
    if (numContours < 0 || static_cast<std::uint32_t>(numContours) > numPoints) return FT_Err_Invalid_Argument;
    if (numPoints > FT_OUTLINE_POINTS_MAX) return FT_Err_Array_Too_Large;
    GuestOutline created{};
    if (numPoints != 0) {
        created.points = static_cast<GuestVector*>(std::calloc(numPoints, sizeof(GuestVector)));
        created.tags = static_cast<unsigned char*>(std::calloc(numPoints, sizeof(unsigned char)));
    }
    if (numContours != 0) created.contours = static_cast<std::uint16_t*>(std::calloc(static_cast<std::uint32_t>(numContours), sizeof(std::uint16_t)));
    const bool failed = numPoints != 0 && (!created.points || !created.tags) || numContours != 0 && !created.contours;
    created.flags |= FT_OUTLINE_OWNER;
    if (failed) {
        ReleaseOwned(created);
        return FT_Err_Out_Of_Memory;
    }
    created.n_points = static_cast<std::uint16_t>(numPoints);
    created.n_contours = static_cast<std::uint16_t>(numContours);
    if (!WriteOutline(outline, created)) {
        ReleaseOwned(created);
        return FT_Err_Invalid_Argument;
    }
    return 0;
}

}
