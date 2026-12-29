// Derived from https://github.com/WebKit/WebKit/blob/73a35b43be7ae44c084885bd3fa4b403e59723c8/Source/WebCore/page/SecurityOriginData.cpp
// Derived from https://github.com/WebKit/WebKit/blob/5b9a715490246c58c0957c2d1e8102c5f965d98f/Source/WebCore/page/SecurityOriginData.cpp
/*
 * Copyright (C) 2011, 2015 Apple Inc. All rights reserved.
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

// Derived from https://github.com/WebKit/WebKit/blob/73a35b43be7ae44c084885bd3fa4b403e59723c8/Source/WTF/wtf/text/WTFString.cpp
/*
 * (C) 1999 Lars Knoll (knoll@kde.org)
 * Copyright (C) 2004-2019 Apple Inc. All rights reserved.
 * Copyright (C) 2007-2009 Torch Mobile, Inc.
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

// Derived from https://github.com/WebKit/WebKit/blob/73a35b43be7ae44c084885bd3fa4b403e59723c8/Source/WTF/wtf/text/StringToIntegerConversion.h
// Derived from https://github.com/WebKit/WebKit/blob/5b9a715490246c58c0957c2d1e8102c5f965d98f/Source/WTF/wtf/text/StringToIntegerConversion.h
/*
 * Copyright (C) 2018-2021 Apple Inc. All rights reserved.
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

// Derived from https://github.com/WebKit/WebKit/blob/73a35b43be7ae44c084885bd3fa4b403e59723c8/Source/WTF/wtf/text/StringImpl.cpp
/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller ( mueller@kde.org )
 * Copyright (C) 2003-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2006 Andrew Wellington (proton@wiretapped.net)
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

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/LegacySecurityOriginTupleExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceIcu/Properties.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <optional>
#include <stdexcept>
#include <type_traits>

namespace {

using NKWebKit::WebCoreAbi::LegacyOptionalSecurityOriginTuple;
using NKWebKit::WebCoreAbi::OptionalSecurityOriginTuple613;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

bool Readable(const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (source == nullptr) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(source);
    if (bytes - 1 > std::numeric_limits<std::uintptr_t>::max() - address) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    return GuestReadable_nid_no_patch(source, bytes);
}

bool ReadBytes(void* destination, const void* source, std::size_t bytes) {
    if (!Readable(source, bytes)) return false;
    const ErrnoGuard savedErrno;
    return GuestCopyIn_nid_no_patch(destination, source, bytes);
}

constexpr std::int32_t kWhiteSpaceNeutral = 9;
constexpr char16_t kSeparator = u'_';
constexpr unsigned kNotFound = ~0U;

template<typename TOperation>
decltype(auto) WithResultLayout(TOperation operation) {
    return NKWebKit::WithProgramLayout<LegacyOptionalSecurityOriginTuple, OptionalSecurityOriginTuple613, LegacyOptionalSecurityOriginTuple>(operation);
}

bool IsAsciiSpace(char16_t c) {
    return c == u' ' || (c <= 0xD && c >= 0x9);
}

bool IsSpaceOrNewline(char16_t c) {
    if (c <= 0xFF) return IsAsciiSpace(c);
    return u_charDirection_nid_postfix(c) == kWhiteSpaceNeutral;
}

bool IsDigit(char16_t c) {
    return c >= u'0' && c <= u'9';
}

struct GuestText {
    const std::uint8_t* source;
    unsigned length;
    bool is8Bit;
    unsigned cachedStart = 0;
    unsigned cachedCount = 0;
    unsigned char narrow[4096];
    char16_t wide[4096];

    void Load(unsigned index) {
        constexpr unsigned ChunkLength = 4096;
        cachedStart = index;
        cachedCount = static_cast<unsigned>(std::min<std::size_t>(ChunkLength, length - index));
        const ErrnoGuard savedErrno;
        const bool copied = is8Bit ? GuestCopyIn_nid_no_patch(narrow, source + index, cachedCount)
                                   : GuestCopyIn_nid_no_patch(wide, source + index * sizeof(char16_t), cachedCount * sizeof(char16_t));
        if (!copied) throw std::invalid_argument("WebCore::SecurityOriginData::fromDatabaseIdentifier: unreadable WTF::String characters");
    }

    char16_t At(unsigned index) {
        if (index < cachedStart || index >= cachedStart + cachedCount) Load(index);
        return is8Bit ? static_cast<char16_t>(narrow[index - cachedStart]) : wide[index - cachedStart];
    }
};

int ToInt(GuestText& text, unsigned start, bool& ok) {
    ok = false;
    unsigned end = start;
    while (end != text.length && IsSpaceOrNewline(text.At(end))) ++end;
    if (end != text.length && (text.At(end) == u'+' || text.At(end) == u'-')) ++end;
    while (end != text.length && IsDigit(text.At(end))) ++end;

    unsigned position = start;
    while (position != end && IsSpaceOrNewline(text.At(position))) ++position;
    bool negative = false;
    if (position != end && text.At(position) == u'-') {
        ++position;
        negative = true;
    } else if (position != end && text.At(position) == u'+') {
        ++position;
    }
    if (position == end || !IsDigit(text.At(position))) return 0;
    constexpr std::uint32_t max = std::numeric_limits<int>::max();
    std::uint32_t value = 0;
    for (; position != end; ++position) {
        const std::uint32_t digit = text.At(position) - u'0';
        if (value > max / 10 || (value == max / 10 && digit > max % 10 + (negative ? 1U : 0U))) return 0;
        value = value * 10 + digit;
    }
    ok = true;
    return static_cast<int>(negative ? 0U - value : value);
}

std::optional<std::uint16_t> ParsePort610(GuestText& text, unsigned start) {
    bool ok = false;
    const int port = ToInt(text, start, ok);
    if (!ok || port < 0 || port > std::numeric_limits<std::uint16_t>::max()) return std::nullopt;
    return static_cast<std::uint16_t>(port);
}

std::optional<std::uint16_t> ParsePort613(GuestText& text, unsigned position) {
    while (position != text.length && IsAsciiSpace(text.At(position))) ++position;
    if (position != text.length && text.At(position) == u'+') ++position;
    if (position == text.length || !IsDigit(text.At(position))) return std::nullopt;
    std::uint32_t value = 0;
    for (; position != text.length && IsDigit(text.At(position)); ++position) {
        value = value * 10 + (text.At(position) - u'0');
        if (value > std::numeric_limits<std::uint16_t>::max()) return std::nullopt;
    }
    return static_cast<std::uint16_t>(value);
}

StringImpl* Create(GuestText& text, unsigned start, unsigned length) {
    void* characters = nullptr;
    StringImpl* impl = NKWebKit::WtfAbi::TryCreateUninitialized(length, text.is8Bit, characters);
    if (!impl) throw std::bad_alloc();
    try {
        for (unsigned index = 0; index < length; ++index) {
            const char16_t unit = text.At(start + index);
            if (text.is8Bit) static_cast<unsigned char*>(characters)[index] = static_cast<unsigned char>(unit);
            else static_cast<char16_t*>(characters)[index] = unit;
        }
    } catch (...) {
        NKWebKit::WtfAbi::Release(impl);
        throw;
    }
    return impl;
}

}  // namespace

extern "C" {

LegacyOptionalSecurityOriginTuple* APS5_VABI _ZN7WebCore18SecurityOriginData22fromDatabaseIdentifierERKN3WTF6StringE(
    LegacyOptionalSecurityOriginTuple* result, const String* databaseIdentifier) {
    if (!result) throw std::invalid_argument("WebCore::SecurityOriginData::fromDatabaseIdentifier: null result");
    if (!databaseIdentifier) throw std::invalid_argument("WebCore::SecurityOriginData::fromDatabaseIdentifier: null WTF::String");
    bool* const engagedFlag = WithResultLayout([result]<typename TOptional>(std::type_identity<TOptional>) {
        return reinterpret_cast<bool*>(reinterpret_cast<std::uintptr_t>(result) + offsetof(TOptional, engaged));
    });
    if (!GuestWritable_nid_no_patch(engagedFlag, sizeof(bool)))
        throw std::invalid_argument("WebCore::SecurityOriginData::fromDatabaseIdentifier: unwritable result");
    const ErrnoGuard savedErrno;

    const auto finish = [result, engagedFlag](bool engaged, StringImpl* protocol, StringImpl* host, bool portEngaged, std::uint16_t portValue) -> LegacyOptionalSecurityOriginTuple* {
        if (!engaged) {
            const bool falseValue = false;
            const GuestArena::HostWrite write(engagedFlag, sizeof(falseValue));
            if (!write.Open() || !GuestCopyOut_nid_no_patch(engagedFlag, &falseValue, sizeof(falseValue)))
                throw std::invalid_argument("WebCore::SecurityOriginData::fromDatabaseIdentifier: unwritable result");
            return result;
        }
        WithResultLayout([&]<typename TOptional>(std::type_identity<TOptional>) {
            constexpr std::size_t writtenBytes = std::max(offsetof(TOptional, value) + sizeof(TOptional::value), offsetof(TOptional, engaged) + sizeof(bool));
            TOptional value{};
            value.engaged = true;
            value.value.protocol = protocol;
            value.value.host = host;
            value.value.port.engaged = portEngaged;
            value.value.port.value = portValue;
            try {
                if (!GuestWritable_nid_no_patch(result, writtenBytes))
                    throw std::invalid_argument("WebCore::SecurityOriginData::fromDatabaseIdentifier: unwritable result");
                const GuestArena::HostWrite write(result, writtenBytes);
                if (!write.Open() || !GuestCopyOut_nid_no_patch(result, &value, writtenBytes))
                    throw std::invalid_argument("WebCore::SecurityOriginData::fromDatabaseIdentifier: unwritable result");
            } catch (...) {
                NKWebKit::WtfAbi::Release(protocol);
                NKWebKit::WtfAbi::Release(host);
                throw;
            }
        });
        return result;
    };

    StringImpl* guestImpl = nullptr;
    if (!ReadBytes(&guestImpl, databaseIdentifier, sizeof(guestImpl)))
        throw std::invalid_argument("WebCore::SecurityOriginData::fromDatabaseIdentifier: unreadable WTF::String");
    if (!guestImpl) return finish(false, nullptr, nullptr, false, 0);
    StringImpl header{};
    if (!ReadBytes(&header, guestImpl, sizeof(header)))
        throw std::invalid_argument("WebCore::SecurityOriginData::fromDatabaseIdentifier: unreadable WTF::String implementation");
    const bool is8Bit = (header.hashAndFlags & 4) != 0;
    if (!header.length) return finish(false, nullptr, nullptr, false, 0);
    if (!header.data) throw std::invalid_argument("WebCore::SecurityOriginData::fromDatabaseIdentifier: null WTF::String storage");
    const std::size_t bytes = static_cast<std::size_t>(header.length) * (is8Bit ? sizeof(std::uint8_t) : sizeof(std::uint16_t));
    if (!Readable(header.data, bytes))
        throw std::invalid_argument("WebCore::SecurityOriginData::fromDatabaseIdentifier: unreadable WTF::String characters");
    GuestText view{static_cast<const std::uint8_t*>(header.data), header.length, is8Bit};
    unsigned first = kNotFound;
    unsigned last = kNotFound;
    for (unsigned index = 0; index < view.length; ++index) {
        if (view.At(index) != kSeparator) continue;
        if (first == kNotFound) first = index;
        last = index;
    }
    if (first == kNotFound || first == last) return finish(false, nullptr, nullptr, false, 0);
    const bool portAbsent = last == view.length - 1;
    const bool is613 = NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V613;
    const auto parsedPort = is613 ? ParsePort613(view, last + 1) : ParsePort610(view, last + 1);
    if (!parsedPort && !portAbsent) return finish(false, nullptr, nullptr, false, 0);
    const std::uint16_t port = parsedPort.value_or(0);
    StringImpl* protocol = Create(view, 0, first);
    StringImpl* host = nullptr;
    try {
        host = Create(view, first + 1, last - first - 1);
    } catch (...) {
        NKWebKit::WtfAbi::Release(protocol);
        throw;
    }
    return finish(true, protocol, host, port != 0, port);
}

}
