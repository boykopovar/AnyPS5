// Derived from Source/WebCore/platform/graphics/iso/ISOVTTCue.h@73a35b43be7ae44c084885bd3fa4b403e59723c8
/*
 * Copyright (C) 2014-2020 Apple Inc. All rights reserved.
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

// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/platform/graphics/iso/ISOVTTCue.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2014-2023 Apple Inc. All rights reserved.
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

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/IsoBoxExports.hpp"
#include "prx/libSceNKWebKit/include/MediaExports.hpp"
#include "prx/libSceNKWebKit/include/WebCoreExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>
#include <string_view>

namespace {

using NKWebKit::IsoAbi::WebVTTCue;
using namespace NKWebKit::WtfAbi;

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

bool ShouldEncodeUnit(unsigned character) {
    return character <= 0x20 || character > 0x7E ||
        std::string_view("\"#/:;<=>?@[\\]^`{|}").find(static_cast<char>(character)) != std::string_view::npos;
}

void CountEscapedUnit(std::uint64_t& total, unsigned& pendingHigh, unsigned unit, bool is8Bit) {
    if (is8Bit) {
        total += unit < 0x80 ? (ShouldEncodeUnit(unit) ? 3U : 1U) : 6U;
        return;
    }
    if (pendingHigh != 0) {
        if (unit >= 0xDC00 && unit <= 0xDFFF) {
            total += 12;
            pendingHigh = 0;
            return;
        }
        total += 9;
        pendingHigh = 0;
    }
    if (unit >= 0xD800 && unit <= 0xDBFF) {
        pendingHigh = unit;
    } else if (unit >= 0xDC00 && unit <= 0xDFFF) {
        total += 9;
    } else if (unit < 0x80) {
        total += ShouldEncodeUnit(unit) ? 3U : 1U;
    } else if (unit < 0x800) {
        total += 6;
    } else {
        total += 9;
    }
}

std::uint64_t EncodedLength(const std::uint8_t* source, unsigned length, bool is8Bit) {
    constexpr unsigned ChunkLength = 4096;
    unsigned char narrow[ChunkLength];
    char16_t wide[ChunkLength];
    std::uint64_t total = 0;
    unsigned pendingHigh = 0;
    for (std::size_t index = 0; index < length;) {
        const unsigned count = static_cast<unsigned>(std::min<std::size_t>(ChunkLength, length - index));
        const ErrnoGuard savedErrno;
        const bool copied = is8Bit ? GuestCopyIn_nid_no_patch(narrow, source + index, count)
                                   : GuestCopyIn_nid_no_patch(wide, source + index * sizeof(char16_t), count * sizeof(char16_t));
        if (!copied) throw std::invalid_argument("WebCore::ISOWebVTTCue::toJSONString: unreadable string characters");
        for (unsigned offset = 0; offset < count; ++offset) CountEscapedUnit(total, pendingHigh, is8Bit ? narrow[offset] : wide[offset], is8Bit);
        index += count;
    }
    if (pendingHigh != 0) total += 9;
    return total;
}

std::uint64_t HostEncodedLength(const StringImpl* impl) {
    const bool is8Bit = (impl->hashAndFlags & 4) != 0;
    const auto* narrow = static_cast<const unsigned char*>(impl->data);
    const auto* wide = static_cast<const char16_t*>(impl->data);
    std::uint64_t total = 0;
    unsigned pendingHigh = 0;
    for (unsigned index = 0; index < impl->length; ++index) CountEscapedUnit(total, pendingHigh, is8Bit ? narrow[index] : wide[index], is8Bit);
    if (pendingHigh != 0) total += 9;
    return total;
}

String CopyGuestString(const WebVTTCue* self, std::size_t offset, const StringBuilder& builder, bool escaped) {
    const ErrnoGuard savedErrno;
    StringImpl* impl = nullptr;
    if (!ReadBytes(&impl, reinterpret_cast<const std::uint8_t*>(self) + offset, sizeof(impl)))
        throw std::invalid_argument("WebCore::ISOWebVTTCue::toJSONString: unreadable string");
    if (!impl) return String();
    StringImpl header{};
    if (!ReadBytes(&header, impl, sizeof(header)))
        throw std::invalid_argument("WebCore::ISOWebVTTCue::toJSONString: unreadable string implementation");
    if (!header.length) return String();
    if (!header.data) throw std::invalid_argument("invalid WebCore::ISOWebVTTCue string");
    const bool is8Bit = (header.hashAndFlags & 4) != 0;
    constexpr std::uint64_t BuilderCapacityLimit = 0x40000000u;
    const std::uint64_t builderUsed = static_cast<std::uint64_t>(static_cast<unsigned>(builder.length)) + 2;
    if (builderUsed > BuilderCapacityLimit || (escaped && static_cast<std::uint64_t>(header.length) > (BuilderCapacityLimit - builderUsed) / 6))
        throw std::length_error("WTF::StringBuilder overflowed");
    const std::uint64_t projected = escaped
        ? EncodedLength(static_cast<const std::uint8_t*>(header.data), header.length, is8Bit)
        : static_cast<std::uint64_t>(header.length);
    if (projected > (BuilderCapacityLimit - builderUsed) / 6)
        throw std::length_error("WTF::StringBuilder overflowed");
    const std::size_t bytes = static_cast<std::size_t>(header.length) * (is8Bit ? sizeof(std::uint8_t) : sizeof(std::uint16_t));
    if (!Readable(header.data, bytes))
        throw std::invalid_argument("WebCore::ISOWebVTTCue::toJSONString: unreadable string characters");
    void* characters = nullptr;
    StringImpl* snapshot = NKWebKit::WtfAbi::TryCreateUninitialized(header.length, is8Bit, characters);
    if (!snapshot) throw std::bad_alloc();
    String value(snapshot);
    if (!ReadBytes(characters, header.data, bytes))
        throw std::invalid_argument("WebCore::ISOWebVTTCue::toJSONString: unreadable string characters");
    if (escaped) {
        const std::uint64_t actual = HostEncodedLength(value.impl);
        if (builderUsed > BuilderCapacityLimit || actual > (BuilderCapacityLimit - builderUsed) / 6)
            throw std::length_error("WTF::StringBuilder overflowed");
    }
    return value;
}

String EncodeGuestString(const WebVTTCue* self, std::size_t offset, const StringBuilder& builder) {
    String snapshot = CopyGuestString(self, offset, builder, true);
    if (!snapshot.impl || HostEncodedLength(snapshot.impl) == snapshot.impl->length) return snapshot;
    return _ZN3WTF28encodeWithURLEscapeSequencesERKNS_6StringE(snapshot);
}

NKWebKit::MediaAbi::MediaTime ReadTime(const WebVTTCue* self, std::size_t offset) {
    std::uint8_t bytes[sizeof(NKWebKit::MediaAbi::MediaTime)]{};
    if (!ReadBytes(bytes, reinterpret_cast<const std::uint8_t*>(self) + offset, sizeof(bytes)))
        throw std::invalid_argument("WebCore::ISOWebVTTCue::toJSONString: unreadable time");
    std::int64_t value = 0;
    std::uint32_t scale = 0;
    std::uint8_t flags = 0;
    std::memcpy(&value, bytes, sizeof(value));
    std::memcpy(&scale, bytes + offsetof(NKWebKit::MediaAbi::MediaTime, m_timeScale), sizeof(scale));
    std::memcpy(&flags, bytes + offsetof(NKWebKit::MediaAbi::MediaTime, m_timeFlags), sizeof(flags));
    return NKWebKit::MediaAbi::MediaTime(value, scale, flags);
}

struct JSONBuilder {
    StringBuilder builder{};

    JSONBuilder() { builder.is8Bit = true; }
    ~JSONBuilder() { Clear(builder); }
};

void AppendKey(StringBuilder& builder, const char* name) {
    if (builder.length > 1) AppendCharacter(builder, ',');
    AppendCharacter(builder, '"');
    AppendCString(builder, name);
    AppendCString(builder, "\":");
}

void AppendQuotedMember(StringBuilder& builder, const String& string) {
    if (string.impl && string.impl->length && !string.impl->data)
        throw std::invalid_argument("invalid WebCore::ISOWebVTTCue string");
    _ZN3WTF13StringBuilder22appendQuotedJSONStringERKNS_6StringE(&builder, string);
}

void AppendMember(StringBuilder& builder, const char* name, const String& string) {
    AppendKey(builder, name);
    AppendQuotedMember(builder, string);
}

void AppendMember(StringBuilder& builder, const char* name, const NKWebKit::MediaAbi::MediaTime& time) {
    const double value = _ZNK3WTF9MediaTime8toDoubleEv(&time);
    AppendKey(builder, name);
    AppendCString(builder, std::isfinite(value) ? NumberToString(value).c_str() : "null");
}

}  // namespace

extern "C" {

WebCore::FourCC APS5_VABI _ZN7WebCore12ISOWebVTTCue11boxTypeNameEv() {
    return WebCore::FourCC("vttc");
}

String APS5_VABI _ZNK7WebCore12ISOWebVTTCue12toJSONStringEv(const WebVTTCue* self) {
    if (!self) throw std::invalid_argument("null WebCore::ISOWebVTTCue");

    JSONBuilder json;
    auto& builder = json.builder;
    AppendCharacter(builder, '{');
    AppendKey(builder, "text");
    AppendQuotedMember(builder, CopyGuestString(self, offsetof(WebVTTCue, cueText), builder, false));
    AppendKey(builder, "sourceId");
    AppendQuotedMember(builder, EncodeGuestString(self, offsetof(WebVTTCue, sourceID), builder));
    AppendKey(builder, "id");
    AppendQuotedMember(builder, EncodeGuestString(self, offsetof(WebVTTCue, identifier), builder));
    AppendKey(builder, "originalStartTime");
    AppendQuotedMember(builder, EncodeGuestString(self, offsetof(WebVTTCue, originalStartTime), builder));
    AppendKey(builder, "settings");
    AppendQuotedMember(builder, EncodeGuestString(self, offsetof(WebVTTCue, settings), builder));
    AppendMember(builder, "presentationTime", ReadTime(self, offsetof(WebVTTCue, presentationTime)));
    AppendMember(builder, "duration", ReadTime(self, offsetof(WebVTTCue, duration)));
    AppendCharacter(builder, '}');
    return ToString(builder);
}

}
