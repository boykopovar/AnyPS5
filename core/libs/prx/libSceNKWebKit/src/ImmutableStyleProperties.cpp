/**
 * Copyright (C) 2023 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
 * ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
/**
 * (C) 1999-2003 Lars Knoll (knoll@kde.org)
 * Copyright (C) 2004-2023 Apple Inc. All rights reserved.
 * Copyright (C) 2013 Intel Corporation. All rights reserved.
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
 */
/*
 * Derived from Source/WebCore/css/ImmutableStyleProperties.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 * Derived from Source/WebCore/css/ImmutableStyleProperties.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 * Derived from Source/WebCore/css/StyleProperties.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 * Derived from Source/WebCore/css/CSSValue.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 */

#include "prx/libSceNKWebKit/include/ImmutableStylePropertiesExports.hpp"
#include "prx/libSceNKWebKit/include/LegacyExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace {

struct StylePropertiesLayout {
    std::uint32_t refCount;
    std::uint32_t flags;
};

struct ImmutableStylePropertiesLayout {
    StylePropertiesLayout base;
    void* storage;
};

struct StylePropertyMetadataLayout {
    std::uint16_t bits;
};

struct CSSValueLayout {
    std::uint32_t refCount;
    std::uint32_t bitfields;
};

static_assert(sizeof(std::uintptr_t) == 8);
static_assert(sizeof(StylePropertiesLayout) == 8);
static_assert(offsetof(StylePropertiesLayout, flags) == 4);
static_assert(sizeof(ImmutableStylePropertiesLayout) == 16);
static_assert(offsetof(ImmutableStylePropertiesLayout, storage) == 8);
static_assert(sizeof(StylePropertyMetadataLayout) == 2);
static_assert(sizeof(CSSValueLayout) == 8);
static_assert(offsetof(CSSValueLayout, refCount) == 0);

constexpr std::uint32_t kIsMutableMask = 1u << 3;
constexpr std::uint32_t kArraySizeShift = 4;
constexpr std::size_t kPackedPtrBytes = 6;
constexpr unsigned kEffectiveAddressWidth = 48;
constexpr std::uint32_t kCSSValueRefCountIncrement = 0x2;

struct ErrnoGuard {
    int saved{errno};
    ~ErrnoGuard() { errno = saved; }
};

template<typename T>
void ReadGuest(const void* source, T& out, const char* caller) {
    if (!source) {
        GuestFault_nid_no_patch(caller);
    }
    ErrnoGuard guard;
    if (!GuestCopyIn_nid_no_patch(&out, source, sizeof(T))) {
        GuestFault_nid_no_patch(caller);
    }
}

void WriteGuestUint32(std::uint8_t* destination, std::uint32_t value, const char* caller) {
    if (!destination) {
        GuestFault_nid_no_patch(caller);
    }
    ErrnoGuard guard;
    const GuestArena::HostWrite hostWrite(destination, sizeof(value));
    if (!hostWrite.Open() || !GuestWritable_nid_no_patch(destination, sizeof(value))) {
        GuestFault_nid_no_patch(caller);
    }
    std::memcpy(destination, &value, sizeof(value));
}

void* DecodePackedPtr(const std::array<std::uint8_t, kPackedPtrBytes>& bytes) {
    std::uint64_t value = 0;
    std::memcpy(&value, bytes.data(), kPackedPtrBytes);
    constexpr unsigned shiftBits = 64 - kEffectiveAddressWidth;
    const auto signedValue = static_cast<std::int64_t>(value << shiftBits) >> shiftBits;
    return reinterpret_cast<void*>(static_cast<std::uintptr_t>(signedValue));
}

void DestroyImmutableStyleProperties(void* self, const char* caller) {
    if (!self) {
        GuestFault_nid_no_patch(caller);
    }
    ImmutableStylePropertiesLayout header{};
    ReadGuest(self, header, caller);
    if ((header.base.flags & kIsMutableMask) != 0) {
        GuestFault_nid_no_patch(caller);
    }
    const std::size_t count = header.base.flags >> kArraySizeShift;
    if (count == 0) {
        return;
    }
    const auto baseAddress = reinterpret_cast<std::uintptr_t>(self);
    constexpr std::uintptr_t maxAddress = std::numeric_limits<std::uintptr_t>::max();
    if (offsetof(ImmutableStylePropertiesLayout, storage) > maxAddress - baseAddress) {
        GuestFault_nid_no_patch(caller);
    }
    const std::uintptr_t metadataStart = baseAddress + offsetof(ImmutableStylePropertiesLayout, storage);
    if (count > std::numeric_limits<std::size_t>::max() / sizeof(StylePropertyMetadataLayout)) {
        GuestFault_nid_no_patch(caller);
    }
    const std::size_t metadataBytes = count * sizeof(StylePropertyMetadataLayout);
    if (metadataBytes > maxAddress - metadataStart) {
        GuestFault_nid_no_patch(caller);
    }
    const std::uintptr_t valueArrayStart = metadataStart + metadataBytes;
    if (count > std::numeric_limits<std::size_t>::max() / kPackedPtrBytes) {
        GuestFault_nid_no_patch(caller);
    }
    const std::size_t valueArrayBytes = count * kPackedPtrBytes;
    if (valueArrayBytes > maxAddress - valueArrayStart) {
        GuestFault_nid_no_patch(caller);
    }
    for (std::size_t i = 0; i < count; ++i) {
        std::array<std::uint8_t, kPackedPtrBytes> packed{};
        const auto slotAddress = valueArrayStart + i * kPackedPtrBytes;
        ReadGuest(reinterpret_cast<const void*>(slotAddress), packed, caller);
        auto* value = static_cast<std::uint8_t*>(DecodePackedPtr(packed));
        if (!value) {
            GuestFault_nid_no_patch(caller);
        }
        CSSValueLayout cssValue{};
        ReadGuest(value, cssValue, caller);
        const std::uint32_t nextRefCount = cssValue.refCount - kCSSValueRefCountIncrement;
        if (nextRefCount == 0) {
            _ZN7WebCore8CSSValue7destroyEv();
            continue;
        }
        WriteGuestUint32(value + offsetof(CSSValueLayout, refCount), nextRefCount, caller);
    }
}

} // namespace

extern "C" {

void APS5_VABI _ZN7WebCore24ImmutableStylePropertiesD2Ev(void* self) {
    DestroyImmutableStyleProperties(self, __func__);
}

void APS5_VABI _ZN7WebCore24ImmutableStylePropertiesD1Ev(void* self) {
    _ZN7WebCore24ImmutableStylePropertiesD2Ev(self);
}

}
