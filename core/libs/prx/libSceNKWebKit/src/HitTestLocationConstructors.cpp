// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/rendering/HitTestLocation.cpp
/*
 * Copyright (C) 2006, 2008, 2011, 2020 Apple Inc. All rights reserved.
 * Copyright (C) 2012 Nokia Corporation and/or its subsidiary(-ies)
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
*/

#include "prx/libSceNKWebKit/include/HitTestLocationExports.hpp"
#include "prx/libSceNKWebKit/src/ClientReader.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstddef>
#include <stdexcept>
#include <type_traits>

namespace {

using NKWebKit::WebCoreAbi::LegacyHitTestLocation;

constexpr std::size_t memberBytes = offsetof(LegacyHitTestLocation, isRectilinear) + sizeof(bool);
static_assert(memberBytes == 66);
static_assert(std::is_trivially_copyable_v<LegacyHitTestLocation>);
static_assert(sizeof(WebCore::LayoutRect) == sizeof(WebCore::IntRect));

void StoreLocation(LegacyHitTestLocation* self, const LegacyHitTestLocation& value, const char* function) {
    const int savedErrno = errno;
    bool written;
    {
        const GuestArena::HostWrite guard(self, memberBytes);
        written = guard.Open() && GuestWritable_nid_no_patch(self, memberBytes) && GuestCopyOut_nid_no_patch(self, &value, memberBytes);
    }
    errno = savedErrno;
    if (!written) GuestFault_nid_no_patch(function);
}

void DefaultLocation(LegacyHitTestLocation* self, const char* function) {
    if (!self) throw std::invalid_argument("WebCore::HitTestLocation::HitTestLocation: null this");
    LegacyHitTestLocation value{};
    value.isRectilinear = true;
    StoreLocation(self, value, function);
}

void CopyLocation(LegacyHitTestLocation* self, const LegacyHitTestLocation* other, const char* function) {
    if (!self) throw std::invalid_argument("WebCore::HitTestLocation::HitTestLocation: null this");
    if (!other) throw std::invalid_argument("WebCore::HitTestLocation::HitTestLocation: null source");
    LegacyHitTestLocation value{};
    NKWebKit::CopyInClient(&value, other, memberBytes, function);
    StoreLocation(self, value, function);
}

}  // namespace

extern "C" {

void APS5_VABI _ZN7WebCore15HitTestLocationC1Ev(LegacyHitTestLocation* self) {
    DefaultLocation(self, __func__);
}

void APS5_VABI _ZN7WebCore15HitTestLocationC1ERKS0_(LegacyHitTestLocation* self, const LegacyHitTestLocation* other) {
    CopyLocation(self, other, __func__);
}

void APS5_VABI _ZN7WebCore15HitTestLocationC2Ev(LegacyHitTestLocation* self) {
    DefaultLocation(self, __func__);
}

void APS5_VABI _ZN7WebCore15HitTestLocationC2ERKS0_(LegacyHitTestLocation* self, const LegacyHitTestLocation* other) {
    CopyLocation(self, other, __func__);
}

}
