/*
 * Copyright (C) 2006-2021 Apple Inc.  All rights reserved.
 * Copyright (C) 2008 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 * Copyright (C) 2009 Google Inc.  All rights reserved.
 *
 * Derived from Source/WebCore/platform/ContentType.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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
#include "prx/libSceNKWebKit/include/ContentTypeExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

using NKWebKit::WebCoreAbi::ContentType;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

constexpr std::size_t notFound = std::numeric_limits<std::size_t>::max();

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

const ContentType* RequireContentType(const ContentType* self) {
    if (!self) throw std::invalid_argument("null WebCore::ContentType");
    return self;
}

ContentType* RequireContentType(ContentType* self) {
    if (!self) throw std::invalid_argument("null WebCore::ContentType");
    return self;
}

String* RequireString(String* string) {
    if (!string) throw std::invalid_argument("null WTF::String");
    return string;
}

const String* RequireString(const String* string) {
    if (!string) throw std::invalid_argument("null WTF::String");
    return string;
}

struct LoadedString {
    const StringImpl* impl = nullptr;
    std::vector<char16_t> units;

    LoadedString(const StringImpl* source, const char* caller) : impl(source) {
        if (!impl) return;
        const std::size_t length = ReadGuest(&impl->length, caller);
        const bool is8Bit = (ReadGuest(&impl->hashAndFlags, caller) & 4) != 0;
        const void* const data = ReadGuest(&impl->data, caller);
        if (!length) return;
        if (!data) GuestFault_nid_no_patch(caller);
        units.resize(length);
        if (is8Bit) {
            std::vector<unsigned char> raw(length);
            CopyGuestInBytes(raw.data(), data, length, caller);
            for (std::size_t i = 0; i < length; ++i) units[i] = raw[i];
        } else {
            CopyGuestInBytes(units.data(), data, length * sizeof(char16_t), caller);
        }
    }

    unsigned length() const { return static_cast<unsigned>(units.size()); }
    char16_t unit(std::size_t index) const { return units[index]; }
};

bool IsASCIIWhitespace(char16_t value) {
    return value == ' ' || value == '\t' || value == '\n' || value == '\f' || value == '\r';
}

char16_t ASCIILower(char16_t value) {
    return value >= 'A' && value <= 'Z' ? static_cast<char16_t>(value | 0x20) : value;
}

std::size_t FindCharacter(const LoadedString& string, char16_t character, unsigned start) {
    if (!string.impl) return notFound;
    for (std::size_t i = start; i < string.units.size(); ++i) {
        if (string.unit(i) == character) return i;
    }
    return notFound;
}

std::size_t FindIgnoringASCIICase(const LoadedString& string, const LoadedString& match, unsigned start) {
    if (!string.impl || !match.impl) return notFound;
    const unsigned length = string.length();
    const unsigned matchLength = match.length();
    if (!matchLength) return std::min(start, length);
    if (start > length || matchLength > length - start) return notFound;
    for (std::size_t i = start; i + matchLength <= length; ++i) {
        std::size_t j = 0;
        while (j < matchLength && ASCIILower(string.unit(i + j)) == ASCIILower(match.unit(j))) ++j;
        if (j == matchLength) return i;
    }
    return notFound;
}

String TrimmedSubstring(const LoadedString& string, unsigned start, unsigned length) {
    const unsigned size = string.length();
    if (start > size) start = size;
    if (length > size - start) length = size - start;
    unsigned end = start + length;
    while (start < end && IsASCIIWhitespace(string.unit(start))) ++start;
    while (end > start && IsASCIIWhitespace(string.unit(end - 1))) --end;
    return _ZN3WTF10StringImpl9substringEjj(string.impl, start, end - start);
}

}

extern "C" {

const String& APS5_VABI _ZN7WebCore11ContentType15codecsParameterEv() {
    static const String* const codecs = new String(_ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>("codecs"), 6));
    return *codecs;
}

void APS5_VABI _ZN7WebCore11ContentTypeC1EON3WTF6StringE(ContentType* self, String* type) {
    ContentType* const contentType = RequireContentType(self);
    String* const source = RequireString(type);
    StringImpl* const impl = ReadGuest(&source->impl, __func__);
    WriteGuest(&contentType->type.impl, impl, __func__);
    StringImpl* const nullImpl = nullptr;
    WriteGuest(&source->impl, nullImpl, __func__);
}

void APS5_VABI _ZN7WebCore11ContentTypeC1ERKN3WTF6StringE(ContentType* self, const String* type) {
    ContentType* const contentType = RequireContentType(self);
    StringImpl* const sourceImpl = ReadGuest(&RequireString(type)->impl, __func__);
    if (sourceImpl) static_cast<void>(ReadGuest(&sourceImpl->refCount, __func__));
    String sourceRef;
    sourceRef.impl = sourceImpl;
    String copy(sourceRef);
    sourceRef.impl = nullptr;
    WriteGuest(&contentType->type.impl, copy.impl, __func__);
    copy.impl = nullptr;
}

void APS5_VABI _ZN7WebCore11ContentTypeC2EON3WTF6StringE(ContentType* self, String* type) {
    _ZN7WebCore11ContentTypeC1EON3WTF6StringE(self, type);
}

void APS5_VABI _ZN7WebCore11ContentTypeC2ERKN3WTF6StringE(ContentType* self, const String* type) {
    _ZN7WebCore11ContentTypeC1ERKN3WTF6StringE(self, type);
}

String APS5_VABI _ZNK7WebCore11ContentType13containerTypeEv(const ContentType* self) {
    const LoadedString type(ReadGuest(&RequireContentType(self)->type.impl, __func__), __func__);
    if (!type.impl) return String();
    const std::size_t semicolon = FindCharacter(type, ';', 0);
    const unsigned length = semicolon == notFound ? type.length() : static_cast<unsigned>(semicolon);
    return TrimmedSubstring(type, 0, length);
}

String APS5_VABI _ZNK7WebCore11ContentType9parameterERKN3WTF6StringE(const ContentType* self, const String* parameterName) {
    const LoadedString type(ReadGuest(&RequireContentType(self)->type.impl, __func__), __func__);
    const LoadedString name(ReadGuest(&RequireString(parameterName)->impl, __func__), __func__);
    const std::size_t semicolonPosition = FindCharacter(type, ';', 0);
    if (semicolonPosition == notFound) return String();

    const std::size_t nameStart = FindIgnoringASCIICase(type, name, static_cast<unsigned>(semicolonPosition + 1));
    if (nameStart == notFound) return String();

    const unsigned nameLength = name.length();
    const std::size_t equalSignPosition = FindCharacter(type, '=', static_cast<unsigned>(nameStart + nameLength));
    if (equalSignPosition == notFound) return String();

    const std::size_t quotePosition = FindCharacter(type, '"', static_cast<unsigned>(equalSignPosition + 1));
    const std::size_t secondQuotePosition = FindCharacter(type, '"', static_cast<unsigned>(quotePosition + 1));
    std::size_t start;
    std::size_t end;
    if (quotePosition != notFound && secondQuotePosition != notFound) {
        start = quotePosition + 1;
        end = secondQuotePosition;
    } else {
        start = equalSignPosition + 1;
        end = FindCharacter(type, ';', static_cast<unsigned>(start));
    }
    return TrimmedSubstring(type, static_cast<unsigned>(start), static_cast<unsigned>(end - start));
}

}
