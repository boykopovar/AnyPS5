/*
 * Copyright (C) 2010 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/platform/Cursor.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/CursorExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WebCoreLayoutUnit.hpp"

#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>

namespace NKWebKit::WebCoreAbi {

namespace {

template <std::size_t... Index>
constexpr std::array<Cursor, StandardCursorCount> MakeStandardCursors(std::index_sequence<Index...>) {
    return {Cursor{static_cast<CursorType>(Index)}...};
}

constinit std::array<Cursor, StandardCursorCount> standardCursors =
    MakeStandardCursors(std::make_index_sequence<StandardCursorCount>{});

}

const Cursor& StandardCursor(CursorType type) {
    return standardCursors[static_cast<std::uint32_t>(type)];
}

}

using NKWebKit::WebCoreAbi::Cursor;
using NKWebKit::WebCoreAbi::CursorType;
using NKWebKit::WebCoreAbi::CursorTypeValueCount;
using NKWebKit::WebCoreAbi::ImageOrientation;
using NKWebKit::WebCoreAbi::ImageSize613;
using NKWebKit::WebCoreAbi::OptionalIntPoint;
using NKWebKit::WebCoreAbi::OptionalIntPoint610;
using NKWebKit::WebCoreAbi::StandardCursor;
using NKWebKit::WebCoreAbi::StandardCursorCount;

namespace {

constexpr unsigned ImageSizeSlot610 = 18;
constexpr unsigned ImageHotSpotSlot610 = 19;
constexpr unsigned ImageSizeSlot = 19;
constexpr unsigned ImageHotSpotSlot = 22;

struct GuestImageHeader {
    const void* vtable;
    std::uint32_t refCount;
};
static_assert(offsetof(GuestImageHeader, refCount) == 8, "guest Image m_refCount sits right after the vtable pointer");
static_assert(std::atomic_ref<std::uint32_t>::is_always_lock_free);

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

template<typename T>
T ReadGuest(const T* source, const char* caller) {
    T value{};
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value)))
        GuestFault_nid_no_patch(caller);
    return value;
}

template<typename T>
void WriteGuest(T* destination, const T& value, const char* caller) {
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value)))
        GuestFault_nid_no_patch(caller);
}

void AdjustRefCount(std::uint32_t* refCountPtr, bool increment, const char* caller) {
    const ErrnoGuard saved;
    const GuestArena::HostWrite guard(refCountPtr, sizeof(*refCountPtr));
    if (!guard.Open() || !GuestWritable_nid_no_patch(refCountPtr, sizeof(*refCountPtr)))
        GuestFault_nid_no_patch(caller);
    std::atomic_ref<std::uint32_t> refCount(*refCountPtr);
    if (increment) refCount.fetch_add(1, std::memory_order_relaxed);
    else refCount.fetch_sub(1, std::memory_order_relaxed);
}

using ImageSizeFunction = WebCore::FloatSize (APS5_VABI*)(const void* self, ImageOrientation orientation);
using ImageSizeFunction613 = ImageSize613 (APS5_VABI*)(const void* self, ImageOrientation orientation);
using ImageHotSpotFunction = OptionalIntPoint (APS5_VABI*)(const void* self);
using ImageHotSpotFunction610 = OptionalIntPoint610* (APS5_VABI*)(OptionalIntPoint610* result, const void* self);

bool ImageIsOf610() {
    return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610;
}

bool ImageIsOf613() {
    return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V613;
}

const void* const* GuestImageVtable(const void* image, const char* caller) {
    const void* const* vtable = ReadGuest(reinterpret_cast<const void* const* const*>(image), caller);
    if (!vtable) throw std::invalid_argument(std::string(caller) + ": image vtable is null");
    return vtable;
}

WebCore::FloatSize GuestImageSize(const void* image, const char* caller) {
    const void* const* vtable = GuestImageVtable(image, caller);
    const void* entry = ReadGuest(&vtable[ImageIsOf610() ? ImageSizeSlot610 : ImageSizeSlot], caller);
    if (!entry) throw std::invalid_argument(std::string(caller) + ": image size slot is null");
    if (!ImageIsOf613()) return reinterpret_cast<ImageSizeFunction>(const_cast<void*>(entry))(image, ImageOrientation{0});
    const ImageSize613 size = reinterpret_cast<ImageSizeFunction613>(const_cast<void*>(entry))(image, ImageOrientation{0});
    return {size.width, size.height};
}

OptionalIntPoint GuestImageHotSpot(const void* image, const char* caller) {
    const void* const* vtable = GuestImageVtable(image, caller);
    const void* entry = ReadGuest(&vtable[ImageIsOf610() ? ImageHotSpotSlot610 : ImageHotSpotSlot], caller);
    if (!entry) throw std::invalid_argument(std::string(caller) + ": image hot spot slot is null");
    if (!ImageIsOf610()) return reinterpret_cast<ImageHotSpotFunction>(const_cast<void*>(entry))(image);
    OptionalIntPoint610 hotSpot;
    reinterpret_cast<ImageHotSpotFunction610>(const_cast<void*>(entry))(&hotSpot, image);
    return {hotSpot.value, hotSpot.hasValue};
}

bool Contains(const WebCore::IntRect& rect, const WebCore::IntPoint& point) {
    return point.m_x >= rect.m_location.m_x && point.m_x < rect.m_location.m_x + rect.m_size.m_width
        && point.m_y >= rect.m_location.m_y && point.m_y < rect.m_location.m_y + rect.m_size.m_height;
}

WebCore::IntPoint DetermineHotSpot(const void* image, const WebCore::IntPoint& specifiedHotSpot, const char* caller) {
    const WebCore::FloatSize nullCheckSize = GuestImageSize(image, caller);
    if (nullCheckSize.m_width <= 0.0f || nullCheckSize.m_height <= 0.0f) return {};
    const WebCore::FloatSize imageSize = GuestImageSize(image, caller);
    const WebCore::IntRect imageRect{{}, {WebCore::ClampToInteger(imageSize.m_width), WebCore::ClampToInteger(imageSize.m_height)}};
    if (Contains(imageRect, specifiedHotSpot)) return specifiedHotSpot;
    const OptionalIntPoint intrinsicHotSpot = GuestImageHotSpot(image, caller);
    if (intrinsicHotSpot.hasValue != 0 && Contains(imageRect, intrinsicHotSpot.value)) return intrinsicHotSpot.value;
    return {};
}

void ConstructCursor(Cursor* self, void* image, const WebCore::IntPoint* hotSpot, const char* caller) {
    if (!self) throw std::invalid_argument(std::string(caller) + ": null this");
    if (!image) throw std::invalid_argument(std::string(caller) + ": null image");
    if (!hotSpot) throw std::invalid_argument(std::string(caller) + ": null hot spot");
    const WebCore::IntPoint specifiedHotSpot = ReadGuest(hotSpot, caller);
    std::uint32_t* const refCount = &static_cast<GuestImageHeader*>(image)->refCount;
    AdjustRefCount(refCount, true, caller);
    WebCore::IntPoint determined;
    try {
        determined = DetermineHotSpot(image, specifiedHotSpot, caller);
        const Cursor cursor{CursorType::Custom, image, determined, nullptr};
        WriteGuest(self, cursor, caller);
    } catch (...) {
        AdjustRefCount(refCount, false, caller);
        throw;
    }
}

}

extern "C" {

const Cursor& APS5_VABI _ZN7WebCore10handCursorEv() {
    return StandardCursor(CursorType::Hand);
}

const Cursor& APS5_VABI _ZN7WebCore11iBeamCursorEv() {
    return StandardCursor(CursorType::IBeam);
}

const Cursor& APS5_VABI _ZN7WebCore6Cursor8fromTypeENS0_4TypeE(CursorType type) {
    const auto value = static_cast<std::uint32_t>(type);
    if (value >= CursorTypeValueCount) {
        throw std::out_of_range("WebCore::Cursor::fromType: value outside the Cursor::Type range");
    }
    if (value >= StandardCursorCount) {
        return StandardCursor(CursorType::Pointer);
    }
    return StandardCursor(type);
}

void APS5_VABI _ZN7WebCore6CursorC1EPNS_5ImageERKNS_8IntPointE(Cursor* self, void* image, const WebCore::IntPoint* hotSpot) {
    ConstructCursor(self, image, hotSpot, "WebCore::Cursor::Cursor");
}

void APS5_VABI _ZN7WebCore6CursorC2EPNS_5ImageERKNS_8IntPointE(Cursor* self, void* image, const WebCore::IntPoint* hotSpot) {
    ConstructCursor(self, image, hotSpot, "WebCore::Cursor::Cursor");
}

}
