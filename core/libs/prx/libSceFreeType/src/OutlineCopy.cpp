// Ported from FreeType 2.13.3 src/base/ftoutln.c (FT_Outline_Copy).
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

#include <ft2build.h>
#include FT_OUTLINE_H

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace FreeType;

namespace {

bool IsGuestWritable(void* address, std::size_t size) {
    if (size == 0) return true;
    const int saved = errno;
    const GuestArena::HostWrite guard(address, size);
    const bool ok = guard.Open() && GuestWritable_nid_no_patch(address, size);
    errno = saved;
    return ok;
}

}

extern "C" {

int APS5_VABI FT_Outline_Copy_nid_postfix(const GuestOutline* source, GuestOutline* target) {
    if (!source || !target) return FT_Err_Invalid_Outline;
    GuestOutline from{};
    GuestOutline to{};
    if (!GuestCopyIn_nid_no_patch(&from, source, sizeof(from)) || !GuestCopyIn_nid_no_patch(&to, target, sizeof(to))) return FT_Err_Invalid_Outline;
    if (from.n_points != to.n_points || from.n_contours != to.n_contours) return FT_Err_Invalid_Argument;
    if (source == target) return FT_Err_Ok;
    const std::size_t pointBytes = std::size_t{from.n_points} * sizeof(GuestVector);
    const std::size_t tagBytes = from.n_points;
    const std::size_t contourBytes = std::size_t{from.n_contours} * sizeof(std::uint16_t);
    if (!GuestReadable_nid_no_patch(from.points, pointBytes) || !GuestReadable_nid_no_patch(from.tags, tagBytes) ||
        !GuestReadable_nid_no_patch(from.contours, contourBytes) || !IsGuestWritable(to.points, pointBytes) ||
        !IsGuestWritable(to.tags, tagBytes) || !IsGuestWritable(to.contours, contourBytes) ||
        !IsGuestWritable(target, sizeof(to))) return FT_Err_Invalid_Outline;
    std::vector<GuestVector> points(from.n_points);
    std::vector<unsigned char> tags(tagBytes);
    std::vector<std::uint16_t> contours(from.n_contours);
    if (!GuestCopyIn_nid_no_patch(points.data(), from.points, pointBytes) || !GuestCopyIn_nid_no_patch(tags.data(), from.tags, tagBytes) ||
        !GuestCopyIn_nid_no_patch(contours.data(), from.contours, contourBytes)) return FT_Err_Invalid_Outline;
    to.flags = (from.flags & ~FT_OUTLINE_OWNER) | (to.flags & FT_OUTLINE_OWNER);
    if (!GuestCopyOut_nid_no_patch(to.points, points.data(), pointBytes) || !GuestCopyOut_nid_no_patch(to.tags, tags.data(), tags.size()) ||
        !GuestCopyOut_nid_no_patch(to.contours, contours.data(), contourBytes) || !GuestCopyOut_nid_no_patch(target, &to, sizeof(to))) return FT_Err_Invalid_Outline;
    return FT_Err_Ok;
}

}
