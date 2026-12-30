// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/runtime/DataView.h
/*
 * Copyright (C) 2013-2021 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/runtime/ArrayBufferView.h
/*
 * Copyright (C) 2009-2021 Apple Inc. All rights reserved.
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
#pragma once

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/src/GuestValue.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace NKWebKit::JscAbi {

class DataView;

struct DataView610 {
    const void* const* vtable;
    std::uint32_t refCount;
    std::uint32_t byteOffsetAndIsNeuterable;
    std::uint32_t byteLength;
    std::uint8_t* baseAddress;
    void* buffer;
};

struct DataView613 {
    const void* const* vtable;
    std::uint32_t refCount;
    std::uint64_t byteOffsetAndIsDetachable;
    std::uint64_t byteLength;
    std::uint8_t* baseAddress;
    void* buffer;
};

struct DataView616 {
    std::uint32_t refCount;
    std::uint8_t type;
    bool isDetachable;
    std::uint8_t isResizableOrShared;
    std::uint64_t byteOffset;
    std::uint64_t byteLength;
    std::uint8_t* baseAddress;
    void* buffer;
};

struct DataBytes {
    const std::uint8_t* baseAddress;
    std::uint64_t byteLength;
};

inline constexpr const char* DataViewName = "JSC::DataView";

inline DataBytes BytesOf(const DataView* view) {
    return WithProgramLayout<DataView610, DataView613, DataView616>([view]<typename TView>(std::type_identity<TView>) {
        const TView data = LoadGuest(reinterpret_cast<const TView*>(view), DataViewName);
        if constexpr (std::is_same_v<TView, DataView616>) {
            if (data.isResizableOrShared & 7) NotImplemented_nid_no_patch("JSC::DataView of a resizable buffer");
        }
        return DataBytes{data.baseAddress, data.byteLength};
    });
}

inline std::uint32_t CheckedOffset(std::uint64_t offset) {
    if (offset > std::numeric_limits<std::uint32_t>::max()) GuestFault_nid_no_patch(__func__);
    return static_cast<std::uint32_t>(offset);
}

template<typename TValue>
bool ReadBytes(TValue& value, const DataBytes& view, std::uint32_t& offset) {
    const std::uint64_t end = std::uint64_t{offset} + sizeof(TValue);
    if (end > view.byteLength) return false;
    value = LoadGuest(reinterpret_cast<const TValue*>(view.baseAddress + offset), DataViewName);
    offset = CheckedOffset(end);
    return true;
}

template<typename TInteger>
bool ReadBigEndian(TInteger& value, const DataBytes& view, std::uint32_t& offset) {
    if (!ReadBytes(value, view, offset)) return false;
    if constexpr (sizeof(TInteger) == 4) value = __builtin_bswap32(value);
    if constexpr (sizeof(TInteger) == 8) value = __builtin_bswap64(value);
    return true;
}

static_assert(std::endian::native == std::endian::little);
static_assert(sizeof(DataView610) == 0x28);
static_assert(offsetof(DataView610, byteLength) == 0x10);
static_assert(offsetof(DataView610, baseAddress) == 0x18);
static_assert(sizeof(DataView613) == 0x30);
static_assert(offsetof(DataView613, refCount) == 0x08);
static_assert(offsetof(DataView613, byteOffsetAndIsDetachable) == 0x10);
static_assert(offsetof(DataView613, byteLength) == 0x18);
static_assert(offsetof(DataView613, baseAddress) == 0x20);
static_assert(sizeof(DataView616) == 0x28);
static_assert(offsetof(DataView616, isResizableOrShared) == 0x06);
static_assert(offsetof(DataView616, byteLength) == 0x10);
static_assert(offsetof(DataView616, baseAddress) == 0x18);

}  // namespace NKWebKit::JscAbi
