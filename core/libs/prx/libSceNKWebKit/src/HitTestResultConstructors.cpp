// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/rendering/HitTestResult.cpp
/*
 * Copyright (C) 2006, 2008, 2011-2020 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/include/HitTestResultExports.hpp"
#include "prx/libSceNKWebKit/src/ClientReader.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstddef>
#include <stdexcept>
#include <type_traits>

namespace {

using NKWebKit::WebCoreAbi::HitTestResultStorage;
using NKWebKit::WebCoreAbi::LegacyHitTestLocation;

constexpr auto locationBytes = offsetof(LegacyHitTestLocation, isRectilinear) + sizeof(bool);
static_assert(locationBytes == 66);
static_assert(sizeof(WebCore::IntRect) == sizeof(WebCore::LayoutRect));
static_assert(std::is_trivially_copyable_v<HitTestResultStorage>);

void StoreResult(HitTestResultStorage* self, const HitTestResultStorage& value, const char* function) {
    constexpr auto nodes = offsetof(HitTestResultStorage, innerNode);
    constexpr auto widgetEnd = offsetof(HitTestResultStorage, isOverWidget) + sizeof(bool);
    constexpr auto list = offsetof(HitTestResultStorage, listBasedTestResult);
    const auto write = [&](std::size_t offset, std::size_t size) {
        return GuestCopyOut_nid_no_patch(reinterpret_cast<std::byte*>(self) + offset,
                                         reinterpret_cast<const std::byte*>(&value) + offset, size);
    };
    const int savedErrno = errno;
    bool written;
    {
        const GuestArena::HostWrite guard(self, sizeof(value));
        written = guard.Open() && GuestWritable_nid_no_patch(self, sizeof(value))
            && write(0, locationBytes) && write(nodes, widgetEnd - nodes) && write(list, sizeof(value.listBasedTestResult));
    }
    errno = savedErrno;
    if (!written) GuestFault_nid_no_patch(function);
}

void DefaultResult(HitTestResultStorage* self, const char* function) {
    if (!self) throw std::invalid_argument("WebCore::HitTestResult: null this");
    HitTestResultStorage result{};
    result.location.isRectilinear = true;
    StoreResult(self, result, function);
}

void ResultFromLocation(HitTestResultStorage* self, const LegacyHitTestLocation* location, const char* function) {
    if (!self || !location) throw std::invalid_argument("WebCore::HitTestResult: null argument");
    HitTestResultStorage result{};
    NKWebKit::CopyInClient(&result.location, location, locationBytes, function);
    result.pointInInnerNodeFrame = result.location.point;
    StoreResult(self, result, function);
}

}  // namespace

extern "C" {

void APS5_VABI _ZN7WebCore13HitTestResultC1Ev(HitTestResultStorage* self) {
    DefaultResult(self, __func__);
}

void APS5_VABI _ZN7WebCore13HitTestResultC2Ev(HitTestResultStorage* self) {
    DefaultResult(self, __func__);
}

void APS5_VABI _ZN7WebCore13HitTestResultC1ERKNS_15HitTestLocationE(HitTestResultStorage* self, const LegacyHitTestLocation* location) {
    ResultFromLocation(self, location, __func__);
}

void APS5_VABI _ZN7WebCore13HitTestResultC2ERKNS_15HitTestLocationE(HitTestResultStorage* self, const LegacyHitTestLocation* location) {
    ResultFromLocation(self, location, __func__);
}

}
