/*
 * Copyright (C) 2016 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/platform/network/ParsedContentRange.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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
 * THIS SOFTWARE IS PROVIDED BY APPLE COMPUTER, INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE COMPUTER, INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/ParsedContentRangeExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <cerrno>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using NKWebKit::WebCoreAbi::ParsedContentRange;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

constexpr std::size_t notFound = static_cast<std::size_t>(-1);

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

void RequireRange(const void* self) {
    if (!self) throw std::invalid_argument("null WebCore::ParsedContentRange");
}

const String* RequireString(const String* string) {
    if (!string) throw std::invalid_argument("null WTF::String");
    return string;
}

class Text {
public:
    Text(const String* string, const char* caller) {
        const StringImpl* const impl = ReadGuest(&RequireString(string)->impl, caller);
        if (!impl) return;
        const std::size_t length = ReadGuest(&impl->length, caller);
        const bool is8Bit = (ReadGuest(&impl->hashAndFlags, caller) & 4) != 0;
        const void* const data = ReadGuest(&impl->data, caller);
        if (!length) return;
        if (!data) throw std::invalid_argument("null WTF::StringImpl characters");
        m_units.resize(length);
        if (is8Bit) {
            std::vector<unsigned char> raw(length);
            CopyGuestInBytes(raw.data(), data, length, caller);
            for (std::size_t i = 0; i < length; ++i) m_units[i] = raw[i];
        } else {
            CopyGuestInBytes(m_units.data(), data, length * sizeof(char16_t), caller);
        }
    }

    std::size_t size() const { return m_units.size(); }

    char16_t at(std::size_t index) const { return m_units[index]; }

    std::size_t find(char16_t value, std::size_t start) const {
        for (std::size_t i = start; i < m_units.size(); ++i) {
            if (m_units[i] == value) return i;
        }
        return notFound;
    }

private:
    std::vector<char16_t> m_units;
};

bool AreContentRangeValuesValid(std::int64_t firstBytePosition, std::int64_t lastBytePosition, std::int64_t instanceLength) {
    if (firstBytePosition < 0) return false;
    if (lastBytePosition < firstBytePosition) return false;
    if (instanceLength == ParsedContentRange::unknownLength) return true;
    return lastBytePosition < instanceLength;
}

bool ParseDigits(const Text& text, std::size_t begin, std::size_t end, std::int64_t& value) {
    if (begin >= end) return false;
    std::int64_t result = 0;
    for (std::size_t i = begin; i < end; ++i) {
        const char16_t unit = text.at(i);
        if (unit < u'0' || unit > u'9') return false;
        const int digit = unit - u'0';
        if (result > (ParsedContentRange::unknownLength - digit) / 10) return false;
        result = result * 10 + digit;
    }
    value = result;
    return true;
}

bool ParseContentRange(const Text& text, ParsedContentRange& range) {
    static constexpr char16_t prefix[] = u"bytes ";
    constexpr std::size_t prefixLength = 6;

    if (text.size() < prefixLength) return false;
    for (std::size_t i = 0; i < prefixLength; ++i) {
        if (text.at(i) != prefix[i]) return false;
    }

    const std::size_t byteSeparator = text.find(u'-', prefixLength);
    if (byteSeparator == notFound) return false;

    const std::size_t instanceLengthSeparator = text.find(u'/', byteSeparator + 1);
    if (instanceLengthSeparator == notFound) return false;

    if (!ParseDigits(text, prefixLength, byteSeparator, range.firstBytePosition)) return false;
    if (!ParseDigits(text, byteSeparator + 1, instanceLengthSeparator, range.lastBytePosition)) return false;

    const std::size_t instanceBegin = instanceLengthSeparator + 1;
    if (text.size() - instanceBegin == 1 && text.at(instanceBegin) == u'*') {
        range.instanceLength = ParsedContentRange::unknownLength;
    } else if (!ParseDigits(text, instanceBegin, text.size(), range.instanceLength)) {
        return false;
    }

    return AreContentRangeValuesValid(range.firstBytePosition, range.lastBytePosition, range.instanceLength);
}

void Construct(ParsedContentRange* self, const String* headerValue, const char* caller) {
    RequireRange(self);
    const Text text(headerValue, caller);
    ParsedContentRange range{0, 0, ParsedContentRange::invalidLength};
    if (!ParseContentRange(text, range)) range.instanceLength = ParsedContentRange::invalidLength;
    WriteGuest(self, range, caller);
}

void Construct(ParsedContentRange* self, std::int64_t firstBytePosition, std::int64_t lastBytePosition, std::int64_t instanceLength, const char* caller) {
    RequireRange(self);
    ParsedContentRange range{firstBytePosition, lastBytePosition, instanceLength};
    if (!AreContentRangeValuesValid(firstBytePosition, lastBytePosition, instanceLength)) range.instanceLength = ParsedContentRange::invalidLength;
    WriteGuest(self, range, caller);
}

}

extern "C" {

void APS5_VABI _ZN7WebCore18ParsedContentRangeC1ERKN3WTF6StringE(ParsedContentRange* self, const String* headerValue) {
    Construct(self, headerValue, __func__);
}

void APS5_VABI _ZN7WebCore18ParsedContentRangeC1Elll(ParsedContentRange* self, std::int64_t firstBytePosition, std::int64_t lastBytePosition, std::int64_t instanceLength) {
    Construct(self, firstBytePosition, lastBytePosition, instanceLength, __func__);
}

void APS5_VABI _ZN7WebCore18ParsedContentRangeC2ERKN3WTF6StringE(ParsedContentRange* self, const String* headerValue) {
    Construct(self, headerValue, __func__);
}

void APS5_VABI _ZN7WebCore18ParsedContentRangeC2Elll(ParsedContentRange* self, std::int64_t firstBytePosition, std::int64_t lastBytePosition, std::int64_t instanceLength) {
    Construct(self, firstBytePosition, lastBytePosition, instanceLength, __func__);
}

String APS5_VABI _ZNK7WebCore18ParsedContentRange11headerValueEv(const ParsedContentRange* self) {
    RequireRange(self);
    const ParsedContentRange range = ReadGuest(self, __func__);
    if (range.instanceLength == ParsedContentRange::invalidLength) return String();
    std::string text = "bytes " + std::to_string(range.firstBytePosition) + '-' + std::to_string(range.lastBytePosition) + '/';
    if (range.instanceLength == ParsedContentRange::unknownLength) text += '*';
    else text += std::to_string(range.instanceLength);
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

}
