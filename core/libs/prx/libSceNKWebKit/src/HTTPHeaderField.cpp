// Derived from Source/WebCore/loader/HTTPHeaderField.cpp@78802c1a045dfa8b124c52833f908f3e7f4edd8e
/*
 * Copyright (C) 2017 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/loader/HTTPHeaderField.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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
#include "prx/libSceNKWebKit/include/HTTPHeaderFieldExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/ReturnedOptional.hpp"

#include <cerrno>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

using NKWebKit::WebCoreAbi::HTTPHeaderField;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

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

void RequireReadable(const void* source, std::size_t size, const char* caller) {
    if (!size) return;
    const ErrnoGuard saved;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, size);
    if (!GuestReadable_nid_no_patch(source, size))
        GuestFault_nid_no_patch(caller);
}

void RequireWritable(void* destination, std::size_t size, const char* caller) {
    const ErrnoGuard saved;
    const GuestArena::HostWrite guard(destination, size);
    if (!guard.Open() || !GuestWritable_nid_no_patch(destination, size))
        GuestFault_nid_no_patch(caller);
}

HTTPHeaderField& Checked(HTTPHeaderField* self, const char* caller) {
    if (!self) throw std::invalid_argument("null WebCore::HTTPHeaderField");
    RequireWritable(self, sizeof(*self), caller);
    return *self;
}

const HTTPHeaderField& Checked(const HTTPHeaderField* self, const char* caller) {
    if (!self) throw std::invalid_argument("null WebCore::HTTPHeaderField");
    RequireReadable(self, sizeof(*self), caller);
    return *self;
}

String& Checked(String* string, const char* caller) {
    if (!string) throw std::invalid_argument("null WTF::String");
    RequireWritable(string, sizeof(*string), caller);
    return *string;
}

String CopyRetainedString(const String& source, const char* caller) {
    StringImpl* const impl = ReadGuest(&source.impl, caller);
    if (!impl) return String();
    static_cast<void>(ReadGuest(&impl->refCount, caller));
    String ref;
    ref.impl = impl;
    String copy(ref);
    ref.impl = nullptr;
    return copy;
}

void Construct(HTTPHeaderField* self, String* name, String* value, const char* caller) {
    auto& field = Checked(self, caller);
    auto& nameString = Checked(name, caller);
    auto& valueString = Checked(value, caller);
    StringImpl* const nameImpl = ReadGuest(&nameString.impl, caller);
    StringImpl* const valueImpl = ReadGuest(&valueString.impl, caller);
    StringImpl* const nullImpl = nullptr;
    WriteGuest(&field.name.impl, nameImpl, caller);
    WriteGuest(&nameString.impl, nullImpl, caller);
    WriteGuest(&field.value.impl, valueImpl, caller);
    WriteGuest(&valueString.impl, nullImpl, caller);
}

void ConstructCopy(HTTPHeaderField* self, const HTTPHeaderField* other, const char* caller) {
    auto& field = Checked(self, caller);
    const auto& source = Checked(other, caller);
    String name = CopyRetainedString(source.name, caller);
    String value = CopyRetainedString(source.value, caller);
    WriteGuest(&field.name.impl, name.impl, caller);
    name.impl = nullptr;
    WriteGuest(&field.value.impl, value.impl, caller);
    value.impl = nullptr;
}

struct Characters {
    const StringImpl* impl = nullptr;
    const void* data = nullptr;
    bool is8Bit = true;
    unsigned originalLength = 0;
    unsigned start = 0;
    unsigned length = 0;
    std::vector<char16_t> units;

    char16_t operator[](unsigned index) const {
        return units[start + index];
    }
};

bool IsASCIIAlphanumeric(char16_t c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

bool IsTokenCharacter(char16_t c) {
    return IsASCIIAlphanumeric(c)
        || c == '!' || c == '#' || c == '$'
        || c == '%' || c == '&' || c == '\''
        || c == '*' || c == '+' || c == '-'
        || c == '.' || c == '^' || c == '_'
        || c == '`' || c == '|' || c == '~';
}

bool IsDelimiter(char16_t c) {
    return c == '(' || c == ')' || c == ','
        || c == '/' || c == ':' || c == ';'
        || c == '<' || c == '=' || c == '>'
        || c == '?' || c == '@' || c == '['
        || c == '\\' || c == ']' || c == '{'
        || c == '}' || c == '"';
}

bool IsWhitespace(char16_t c) {
    return c == ' ' || c == '\t';
}

bool IsInRange(char16_t c, char16_t min, char16_t max) {
    return c >= min && c <= max;
}

bool IsOBSText(char16_t c) {
    return IsInRange(c, 0x80, 0xFF);
}

bool IsQuotedTextCharacter(char16_t c) {
    return IsWhitespace(c) || c == 0x21 || IsInRange(c, 0x23, 0x5B) || IsInRange(c, 0x5D, 0x7E) || IsOBSText(c);
}

bool IsQuotedPairSecondOctet(char16_t c) {
    return IsWhitespace(c) || IsTokenCharacter(c) || IsDelimiter(c) || IsOBSText(c);
}

bool IsCommentText(char16_t c) {
    return IsWhitespace(c) || IsInRange(c, 0x21, 0x27) || IsInRange(c, 0x2A, 0x5B) || IsInRange(c, 0x5D, 0x7E) || IsOBSText(c);
}

bool IsValidName(const Characters& name) {
    if (!name.length) return false;
    for (unsigned i = 0; i < name.length; ++i) {
        if (!IsTokenCharacter(name[i])) return false;
    }
    return true;
}

bool IsValidValue(const Characters& value) {
    enum class State { OptionalWhitespace, Token, QuotedString, Comment };
    State state = State::OptionalWhitespace;
    std::size_t commentDepth = 0;
    bool hadNonWhitespace = false;
    for (unsigned i = 0; i < value.length; ++i) {
        char16_t c = value[i];
        switch (state) {
        case State::OptionalWhitespace:
            if (IsWhitespace(c)) continue;
            hadNonWhitespace = true;
            if (IsTokenCharacter(c)) {
                state = State::Token;
                continue;
            }
            if (c == '"') {
                state = State::QuotedString;
                continue;
            }
            if (c == '(') {
                ++commentDepth;
                state = State::Comment;
                continue;
            }
            return false;
        case State::Token:
            if (!IsTokenCharacter(c)) state = State::OptionalWhitespace;
            continue;
        case State::QuotedString:
            if (c == '"') {
                state = State::OptionalWhitespace;
                continue;
            }
            if (c == '\\') {
                if (++i == value.length || !IsQuotedPairSecondOctet(value[i])) return false;
                continue;
            }
            if (!IsQuotedTextCharacter(c)) return false;
            continue;
        case State::Comment:
            if (c == '(') {
                ++commentDepth;
                continue;
            }
            if (c == ')') {
                if (!--commentDepth) state = State::OptionalWhitespace;
                continue;
            }
            if (c == '\\') {
                if (++i == value.length || !IsQuotedPairSecondOctet(value[i])) return false;
                continue;
            }
            if (!IsCommentText(c)) return false;
            continue;
        }
    }
    return (state == State::OptionalWhitespace || state == State::Token) && hadNonWhitespace;
}

Characters StripWhitespace(const String& string, const char* caller) {
    Characters characters{};
    characters.impl = ReadGuest(&string.impl, caller);
    if (characters.impl) {
        characters.originalLength = ReadGuest(&characters.impl->length, caller);
        characters.length = characters.originalLength;
        characters.is8Bit = (ReadGuest(&characters.impl->hashAndFlags, caller) & 4) != 0;
        characters.data = ReadGuest(&characters.impl->data, caller);
        if (characters.length) {
            if (!characters.data) GuestFault_nid_no_patch(caller);
            characters.units.resize(characters.length);
            if (characters.is8Bit) {
                std::vector<unsigned char> raw(characters.length);
                CopyGuestInBytes(raw.data(), characters.data, characters.length, caller);
                for (unsigned i = 0; i < characters.length; ++i) characters.units[i] = raw[i];
            } else {
                CopyGuestInBytes(characters.units.data(), characters.data, static_cast<std::size_t>(characters.length) * sizeof(char16_t), caller);
            }
        }
    }
    while (characters.length && IsWhitespace(characters[0])) {
        ++characters.start;
        --characters.length;
    }
    while (characters.length && IsWhitespace(characters[characters.length - 1])) --characters.length;
    return characters;
}

String TakeOrCopy(String& original, const Characters& stripped, const char* caller) {
    if (stripped.length == stripped.originalLength) {
        StringImpl* const impl = ReadGuest(&original.impl, caller);
        StringImpl* const nullImpl = nullptr;
        WriteGuest(&original.impl, nullImpl, caller);
        String result;
        result.impl = impl;
        return result;
    }
    if (stripped.is8Bit)
        return _ZN3WTF10StringImpl6createEPKhj(static_cast<const unsigned char*>(stripped.data) + stripped.start, stripped.length);
    return _ZN3WTF10StringImpl6createEPKDsj(static_cast<const char16_t*>(stripped.data) + stripped.start, stripped.length);
}

std::optional<HTTPHeaderField> Create(String* unparsedName, String* unparsedValue, const char* caller) {
    auto& nameString = Checked(unparsedName, caller);
    auto& valueString = Checked(unparsedValue, caller);
    auto strippedName = StripWhitespace(nameString, caller);
    auto strippedValue = StripWhitespace(valueString, caller);
    if (!IsValidName(strippedName) || !IsValidValue(strippedValue)) return std::nullopt;
    String name = TakeOrCopy(nameString, strippedName, caller);
    String value = TakeOrCopy(valueString, strippedValue, caller);
    return HTTPHeaderField{std::move(name), std::move(value)};
}

void Destroy(HTTPHeaderField* self, const char* caller) {
    auto& field = Checked(self, caller);
    StringImpl* const nullImpl = nullptr;
    String name;
    name.impl = ReadGuest(&field.name.impl, caller);
    WriteGuest(&field.name.impl, nullImpl, caller);
    String value;
    value.impl = ReadGuest(&field.value.impl, caller);
    WriteGuest(&field.value.impl, nullImpl, caller);
}

}

extern "C" {

void APS5_VABI _ZN7WebCore15HTTPHeaderFieldC1EON3WTF6StringES3_(HTTPHeaderField* self, String* name, String* value) {
    Construct(self, name, value, __func__);
}

void APS5_VABI _ZN7WebCore15HTTPHeaderFieldC1ERKS0_(HTTPHeaderField* self, const HTTPHeaderField* other) {
    ConstructCopy(self, other, __func__);
}

void APS5_VABI _ZN7WebCore15HTTPHeaderFieldC2EON3WTF6StringES3_(HTTPHeaderField* self, String* name, String* value) {
    Construct(self, name, value, __func__);
}

void APS5_VABI _ZN7WebCore15HTTPHeaderFieldC2ERKS0_(HTTPHeaderField* self, const HTTPHeaderField* other) {
    ConstructCopy(self, other, __func__);
}

void APS5_VABI _ZN7WebCore15HTTPHeaderFieldD1Ev(HTTPHeaderField* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN7WebCore15HTTPHeaderFieldD2Ev(HTTPHeaderField* self) {
    Destroy(self, __func__);
}

HTTPHeaderField& APS5_VABI _ZN7WebCore15HTTPHeaderFieldaSERKS0_(HTTPHeaderField* self, const HTTPHeaderField* other) {
    const char* const caller = __func__;
    auto& field = Checked(self, caller);
    const auto& source = Checked(other, caller);
    String name = CopyRetainedString(source.name, caller);
    String value = CopyRetainedString(source.value, caller);
    String oldName;
    oldName.impl = ReadGuest(&field.name.impl, caller);
    WriteGuest(&field.name.impl, name.impl, caller);
    name.impl = nullptr;
    String oldValue;
    oldValue.impl = ReadGuest(&field.value.impl, caller);
    WriteGuest(&field.value.impl, value.impl, caller);
    value.impl = nullptr;
    return field;
}

void* APS5_VABI _ZN7WebCore15HTTPHeaderField6createEON3WTF6StringES3_(void* result, String* name, String* value) {
    const char* const caller = __func__;
    if (!result) throw std::invalid_argument("null result of WebCore::HTTPHeaderField::create");
    RequireWritable(result, sizeof(std::optional<HTTPHeaderField>), caller);
    return NKWebKit::WebCoreAbi::ReturnOptional(result, Create(name, value, caller));
}

const String& APS5_VABI _ZNK7WebCore15HTTPHeaderField4nameEv(const HTTPHeaderField* self) {
    return Checked(self, __func__).name;
}

const String& APS5_VABI _ZNK7WebCore15HTTPHeaderField5valueEv(const HTTPHeaderField* self) {
    return Checked(self, __func__).value;
}

}
