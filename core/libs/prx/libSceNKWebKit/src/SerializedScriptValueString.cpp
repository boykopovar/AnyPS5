/*
 * Copyright (C) 2009-2019 Apple Inc. All rights reserved.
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
 *
 */
/*
 * Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/bindings/js/SerializedScriptValue.cpp
 */

#include "prx/libSceNKWebKit/include/SerializedScriptValueExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace {

struct SerializedScriptValuePrefix {
    std::uint32_t refCount;
    std::uintptr_t buffer;
    unsigned capacity;
    unsigned size;
};

static_assert(std::endian::native == std::endian::little);
static_assert(sizeof(SerializedScriptValuePrefix) == 24);
static_assert(offsetof(SerializedScriptValuePrefix, buffer) == 8);
static_assert(offsetof(SerializedScriptValuePrefix, size) == 20);

unsigned CurrentVersion() {
    switch (NKWebKit::ProgramWebKitVersion()) {
        case NKWebKit::WebKitVersion::V610: return 7;
        case NKWebKit::WebKitVersion::V616: return 13;
        default: return 10;
    }
}

const void* WireAddress(std::uintptr_t buffer, unsigned offset, std::size_t bytes) {
    if (!buffer || offset > UINTPTR_MAX - buffer || bytes > UINTPTR_MAX - buffer - offset)
        throw std::invalid_argument("SerializedScriptValue: invalid wire address");
    return reinterpret_cast<const void*>(buffer + offset);
}

template<typename T>
T ReadField(std::uintptr_t buffer, unsigned offset) {
    T value;
    if (!GuestCopyIn_nid_no_patch(&value, WireAddress(buffer, offset, sizeof(T)), sizeof(T)))
        throw std::invalid_argument("SerializedScriptValue: unreadable wire field");
    return value;
}

}

extern "C" NKWebKit::WtfAbi::String APS5_VABI _ZN7WebCore21SerializedScriptValue8toStringEv(WebCore::SerializedScriptValue* self) {
    constexpr std::uint8_t stringTag = 16;
    constexpr std::uint32_t narrowFlag = 0x80000000u;
    constexpr unsigned headerSize = 9;
    SerializedScriptValuePrefix prefix;
    if (!GuestCopyIn_nid_no_patch(&prefix, self, sizeof(prefix)))
        throw std::invalid_argument("SerializedScriptValue: unreadable object");
    if (prefix.size < 4 || ReadField<std::uint32_t>(prefix.buffer, 0) > CurrentVersion()) return {};
    if (prefix.size < 5 || ReadField<std::uint8_t>(prefix.buffer, 4) != stringTag) return {};
    if (prefix.size < headerSize) return {};

    const auto encodedLength = ReadField<std::uint32_t>(prefix.buffer, 5);
    const bool narrow = (encodedLength & narrowFlag) != 0;
    const auto length = encodedLength & ~narrowFlag;
    if (length >= std::numeric_limits<std::int32_t>::max() / sizeof(char16_t)) return {};
    if (!length) return NKWebKit::WtfAbi::String(NKWebKit::WtfAbi::EmptyStringImpl());
    const auto bytes = length * (narrow ? 1 : sizeof(char16_t));
    if (bytes > prefix.size - headerSize) return {};

    const auto* payload = WireAddress(prefix.buffer, headerSize, bytes);
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(payload, bytes);
    if (!GuestReadable_nid_no_patch(payload, bytes))
        throw std::invalid_argument("SerializedScriptValue: unreadable string");
    void* characters = nullptr;
    NKWebKit::WtfAbi::String result(NKWebKit::WtfAbi::CreateUninitialized(length, narrow, characters));
    if (!GuestCopyIn_nid_no_patch(characters, payload, bytes))
        throw std::invalid_argument("SerializedScriptValue: failed to copy string");
    return result;
}
