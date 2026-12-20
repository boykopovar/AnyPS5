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

#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>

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

String CopyGuestString(const WebVTTCue* self, std::size_t offset, const StringBuilder& builder) {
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
    constexpr std::uint64_t BuilderCapacityLimit = 0x40000000u;
    const std::uint64_t builderUsed = static_cast<std::uint64_t>(static_cast<unsigned>(builder.length)) + 2;
    if (builderUsed > BuilderCapacityLimit || static_cast<std::uint64_t>(header.length) > (BuilderCapacityLimit - builderUsed) / 6)
        throw std::length_error("WTF::StringBuilder overflowed");
    const bool is8Bit = (header.hashAndFlags & 4) != 0;
    const std::size_t bytes = static_cast<std::size_t>(header.length) * (is8Bit ? sizeof(std::uint8_t) : sizeof(std::uint16_t));
    if (!Readable(header.data, bytes))
        throw std::invalid_argument("WebCore::ISOWebVTTCue::toJSONString: unreadable string characters");
    if (is8Bit) {
        std::vector<std::uint8_t> characters(header.length);
        if (!ReadBytes(characters.data(), header.data, bytes))
            throw std::invalid_argument("WebCore::ISOWebVTTCue::toJSONString: unreadable string characters");
        return _ZN3WTF10StringImpl6createEPKhj(characters.data(), header.length);
    }
    std::vector<char16_t> characters(header.length);
    if (!ReadBytes(characters.data(), header.data, bytes))
        throw std::invalid_argument("WebCore::ISOWebVTTCue::toJSONString: unreadable string characters");
    return _ZN3WTF10StringImpl6createEPKDsj(characters.data(), header.length);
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
    AppendQuotedMember(builder, CopyGuestString(self, offsetof(WebVTTCue, cueText), builder));
    AppendKey(builder, "sourceId");
    AppendQuotedMember(builder, _ZN3WTF28encodeWithURLEscapeSequencesERKNS_6StringE(CopyGuestString(self, offsetof(WebVTTCue, sourceID), builder)));
    AppendKey(builder, "id");
    AppendQuotedMember(builder, _ZN3WTF28encodeWithURLEscapeSequencesERKNS_6StringE(CopyGuestString(self, offsetof(WebVTTCue, identifier), builder)));
    AppendKey(builder, "originalStartTime");
    AppendQuotedMember(builder, _ZN3WTF28encodeWithURLEscapeSequencesERKNS_6StringE(CopyGuestString(self, offsetof(WebVTTCue, originalStartTime), builder)));
    AppendKey(builder, "settings");
    AppendQuotedMember(builder, _ZN3WTF28encodeWithURLEscapeSequencesERKNS_6StringE(CopyGuestString(self, offsetof(WebVTTCue, settings), builder)));
    AppendMember(builder, "presentationTime", ReadTime(self, offsetof(WebVTTCue, presentationTime)));
    AppendMember(builder, "duration", ReadTime(self, offsetof(WebVTTCue, duration)));
    AppendCharacter(builder, '}');
    return ToString(builder);
}

}
