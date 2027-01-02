// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/dom/DOMRectList.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2017 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/DOMRectListExports.hpp"
#include "prx/libSceNKWebKit/include/WebCoreExports.hpp"
#include "prx/libSceNKWebKit/src/FloatGeometry.hpp"

#include <cerrno>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using NKWebKit::WebCoreAbi::DOMRect;
using NKWebKit::WebCoreAbi::DOMRectList;
using NKWebKit::WtfAbi::Vector;

const char* const className = "WebCore::DOMRectList";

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

void CopyGuestInBytes(void* destination, const void* source, std::size_t size, const char* caller) {
    if (!size) return;
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(destination, source, size))
        GuestFault_nid_no_patch(caller);
}

void CopyGuestOutBytes(void* destination, const void* source, std::size_t size, const char* caller) {
    if (!size) return;
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(destination, source, size))
        GuestFault_nid_no_patch(caller);
}

DOMRectList* RequireList(DOMRectList* self) {
    if (!self) throw std::invalid_argument(std::string(className) + ": null this");
    return self;
}

DOMRect* CreateDOMRect(double x, double y, double width, double height, const char* caller) {
    auto* rect = static_cast<DOMRect*>(_ZN3WTF10fastMallocEm(sizeof(DOMRect)));
    if (!rect) GuestFault_nid_no_patch(caller);
    const DOMRect value{nullptr, 1, x, y, width, height};
    WriteGuest(rect, value, caller);
    return rect;
}

template<typename TRect>
DOMRect* CreateFromRect(const TRect& rect, const char* caller) {
    return CreateDOMRect(rect.m_location.m_x, rect.m_location.m_y, rect.m_size.m_width, rect.m_size.m_height, caller);
}

DOMRect* CreateBoundingBox(const WebCore::FloatQuad& quad, const char* caller) {
    return CreateFromRect(WebCore::BoundingBox(quad), caller);
}

void ReleaseDOMRect(DOMRect* rect, const char* caller) {
    const unsigned next = ReadGuest(&rect->refCount, caller) - 1;
    if (next == 0) {
        _ZN3WTF8fastFreeEPv(rect);
    } else {
        WriteGuest(&rect->refCount, next, caller);
    }
}

template <typename T>
void Construct(DOMRectList* self, const Vector<T>* source, DOMRect* (*createItem)(const T&, const char*), const char* caller) {
    RequireList(self);
    if (!source) throw std::invalid_argument(std::string(className) + ": null source");
    const unsigned size = ReadGuest(&source->size, caller);
    T* const sourceBuffer = ReadGuest(&source->buffer, caller);
    if (size && !sourceBuffer) throw std::invalid_argument(std::string(className) + ": null item buffer");
    struct RawVector {
        DOMRect** buffer;
        unsigned capacity;
        unsigned size;
    };
    struct RawList {
        std::uint32_t refCount;
        RawVector items;
    };
    static_assert(sizeof(RawVector) == sizeof(Vector<DOMRect*>));
    static_assert(sizeof(RawList) == sizeof(DOMRectList));
    RawList value{};
    value.refCount = 1;
    if (size) {
        std::vector<T> items(size);
        CopyGuestInBytes(items.data(), sourceBuffer, static_cast<std::size_t>(size) * sizeof(T), caller);
        std::vector<DOMRect*> created;
        created.reserve(size);
        DOMRect** buffer = nullptr;
        try {
            for (unsigned index = 0; index < size; ++index) created.push_back(createItem(items[index], caller));
            buffer = static_cast<DOMRect**>(_ZN3WTF10fastMallocEm(static_cast<std::size_t>(size) * sizeof(DOMRect*)));
            if (!buffer) GuestFault_nid_no_patch(caller);
            CopyGuestOutBytes(buffer, created.data(), static_cast<std::size_t>(size) * sizeof(DOMRect*), caller);
            value.items = {buffer, size, size};
            WriteGuest(reinterpret_cast<RawList*>(self), value, caller);
        } catch (...) {
            if (buffer) _ZN3WTF8fastFreeEPv(buffer);
            for (DOMRect* rect : created) ReleaseDOMRect(rect, caller);
            throw;
        }
    } else {
        WriteGuest(reinterpret_cast<RawList*>(self), value, caller);
    }
}

void ConstructFromRects(DOMRectList* self, const Vector<WebCore::FloatRect>* rects, const char* caller) {
    if (WebCore::ProgramUsesFloats613()) Construct(self, reinterpret_cast<const Vector<WebCore::FloatRect613>*>(rects), CreateFromRect<WebCore::FloatRect613>, caller);
    else Construct(self, rects, CreateFromRect<WebCore::FloatRect>, caller);
}

void Destroy(DOMRectList* self, const char* caller) {
    DOMRectList* const list = RequireList(self);
    const unsigned size = ReadGuest(&list->items.size, caller);
    DOMRect** const buffer = ReadGuest(&list->items.buffer, caller);
    if (size && !buffer) GuestFault_nid_no_patch(caller);
    for (unsigned index = 0; index < size; ++index) {
        DOMRect* const rect = ReadGuest(&buffer[index], caller);
        if (rect) ReleaseDOMRect(rect, caller);
    }
    if (buffer) _ZN3WTF8fastFreeEPv(buffer);
    struct RawVector {
        DOMRect** buffer;
        unsigned capacity;
        unsigned size;
    };
    static_assert(sizeof(RawVector) == sizeof(Vector<DOMRect*>));
    const RawVector empty{};
    WriteGuest(reinterpret_cast<RawVector*>(&list->items), empty, caller);
}

}  // namespace

extern "C" {

void APS5_VABI _ZN7WebCore11DOMRectListC1ERKN3WTF6VectorINS_9FloatQuadELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(DOMRectList* self, const Vector<WebCore::FloatQuad>* quads) {
    Construct(self, quads, CreateBoundingBox, __func__);
}

void APS5_VABI _ZN7WebCore11DOMRectListC1ERKN3WTF6VectorINS_9FloatRectELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(DOMRectList* self, const Vector<WebCore::FloatRect>* rects) {
    ConstructFromRects(self, rects, __func__);
}

void APS5_VABI _ZN7WebCore11DOMRectListC2ERKN3WTF6VectorINS_9FloatQuadELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(DOMRectList* self, const Vector<WebCore::FloatQuad>* quads) {
    Construct(self, quads, CreateBoundingBox, __func__);
}

void APS5_VABI _ZN7WebCore11DOMRectListC2ERKN3WTF6VectorINS_9FloatRectELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(DOMRectList* self, const Vector<WebCore::FloatRect>* rects) {
    ConstructFromRects(self, rects, __func__);
}

void APS5_VABI _ZN7WebCore11DOMRectListD1Ev(DOMRectList* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN7WebCore11DOMRectListD2Ev(DOMRectList* self) {
    Destroy(self, __func__);
}

}
