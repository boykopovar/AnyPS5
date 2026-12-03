/*
 * Copyright (C) 2011 Google Inc. All rights reserved.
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
 * 3.  Neither the name of Google, Inc. ("Google") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY GOOGLE AND ITS CONTRIBUTORS "AS IS" AND ANY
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
/*
 * Copyright (C) 2012 Google Inc. All rights reserved.
 * Copyright (C) 2017 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 * Derived from Source/WebCore/page/SecurityPolicy.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 * and Source/WebCore/platform/ReferrerPolicy.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 */

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/SecurityOriginExports.hpp"
#include "prx/libSceNKWebKit/include/SecurityOriginFromStringExports.hpp"
#include "prx/libSceNKWebKit/include/SecurityPolicyExports.hpp"
#include "prx/libSceNKWebKit/include/SecurityPolicyReferrerExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using NKWebKit::WebCoreAbi::ReferrerPolicy;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::URL;

constexpr std::size_t kGuestPageSize = 4096;

void RequireCopied(bool copied, int savedErrno, const char* what) {
    errno = savedErrno;
    if (!copied) {
        throw std::invalid_argument(std::string("WebCore::SecurityPolicy::generateReferrerHeader: unreadable ") + what);
    }
}

String ReadGuestStringFromImpl(const StringImpl* guestImplPtr, const char* what) {
    if (!guestImplPtr) return String();
    const int savedErrno = errno;
    StringImpl impl{};
    RequireCopied(GuestCopyIn_nid_no_patch(&impl, guestImplPtr, sizeof(impl)), savedErrno, what);
    if (!impl.length) {
        return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(""), 0);
    }
    if (!impl.data) {
        errno = savedErrno;
        throw std::invalid_argument("WebCore::SecurityPolicy::generateReferrerHeader: null WTF character buffer");
    }
    const bool is8Bit = (impl.hashAndFlags & 4u) != 0;
    const std::size_t width = is8Bit ? 1 : 2;
    if (impl.length > std::numeric_limits<std::uint64_t>::max() / width) {
        errno = savedErrno;
        throw std::invalid_argument("WebCore::SecurityPolicy::generateReferrerHeader: WTF::String length overflow");
    }
    const auto* cursor = static_cast<const unsigned char*>(impl.data);
    std::uint64_t remaining = std::uint64_t{impl.length} * width;
    std::string bytes;
    std::u16string units;
    unsigned char chunk[kGuestPageSize];
    while (remaining) {
        std::size_t size = kGuestPageSize - reinterpret_cast<std::uintptr_t>(cursor) % kGuestPageSize;
        size = static_cast<std::size_t>(std::min<std::uint64_t>(size, remaining));
        size -= size % width;
        if (!size) size = width;
        RequireCopied(GuestCopyIn_nid_no_patch(chunk, cursor, size), savedErrno, "string characters");
        if (is8Bit) {
            bytes.append(reinterpret_cast<const char*>(chunk), size);
        } else {
            for (std::size_t offset = 0; offset < size; offset += 2) {
                char16_t codeUnit = 0;
                std::memcpy(&codeUnit, chunk + offset, sizeof(codeUnit));
                units.push_back(codeUnit);
            }
        }
        cursor += size;
        remaining -= size;
    }
    if (is8Bit) {
        return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(bytes.data()), impl.length);
    }
    return _ZN3WTF10StringImpl6createEPKDsj(units.data(), impl.length);
}

String ReadGuestString(const String* guestString, const char* what) {
    const int savedErrno = errno;
    StringImpl* guestImplPtr = nullptr;
    RequireCopied(GuestCopyIn_nid_no_patch(&guestImplPtr, &guestString->impl, sizeof(guestImplPtr)), savedErrno, what);
    return ReadGuestStringFromImpl(guestImplPtr, what);
}

bool ProtocolIs(std::u16string_view prefix, const char* protocol) {
    for (const char16_t codeUnit : prefix) {
        const char expectedCharacter = *protocol++;
        if (!expectedCharacter) return codeUnit == ':';
        if ((codeUnit | 32) != expectedCharacter) return false;
    }
    return false;
}

bool IsHTTPFamilyProtocol(const String& str) {
    if (!str.impl || str.impl->length == 0) return false;
    const bool is8Bit = (str.impl->hashAndFlags & 4u) != 0;
    std::u16string prefix;
    prefix.reserve(6);
    bool isLeading = true;
    for (unsigned i = 0; i < str.impl->length && prefix.size() < 6; ++i) {
        const char16_t codeUnit = is8Bit
            ? static_cast<const unsigned char*>(str.impl->data)[i]
            : static_cast<const char16_t*>(str.impl->data)[i];
        if (isLeading) {
            if (codeUnit <= ' ') continue;
            isLeading = false;
        } else if (codeUnit == '\t' || codeUnit == '\r' || codeUnit == '\n') {
            continue;
        }
        prefix.push_back(codeUnit);
        if (codeUnit == ':') break;
    }
    return ProtocolIs(prefix, "http") || ProtocolIs(prefix, "https");
}

bool EqualsLiteral(const String& str, std::string_view literal) {
    if (!str.impl || str.impl->length != literal.size()) return false;
    const bool is8Bit = (str.impl->hashAndFlags & 4u) != 0;
    for (unsigned i = 0; i < str.impl->length; ++i) {
        const char16_t codeUnit = is8Bit
            ? static_cast<const unsigned char*>(str.impl->data)[i]
            : static_cast<const char16_t*>(str.impl->data)[i];
        if (codeUnit != static_cast<unsigned char>(literal[i])) return false;
    }
    return true;
}

String ReferrerToOriginString(const String& referrer) {
    const auto origin = _ZN7WebCore14SecurityOrigin16createFromStringERKN3WTF6StringE(&referrer);
    const String originString = _ZNK7WebCore14SecurityOrigin8toStringEv(origin.get());
    if (!originString.impl || originString.impl->length == 0 || EqualsLiteral(originString, "null")) {
        return String();
    }
    const bool is8Bit = (originString.impl->hashAndFlags & 4u) != 0;
    if (is8Bit) {
        std::string withSlash(static_cast<const char*>(originString.impl->data), originString.impl->length);
        withSlash.push_back('/');
        return _ZN3WTF10StringImpl6createEPKhj(
            reinterpret_cast<const unsigned char*>(withSlash.data()),
            static_cast<unsigned>(withSlash.size()));
    }
    std::u16string withSlash(static_cast<const char16_t*>(originString.impl->data), originString.impl->length);
    withSlash.push_back(u'/');
    return _ZN3WTF10StringImpl6createEPKDsj(withSlash.data(), static_cast<unsigned>(withSlash.size()));
}

bool IsSameOrigin(const URL& url, const String& referrer) {
    const auto referrerOrigin = _ZN7WebCore14SecurityOrigin16createFromStringERKN3WTF6StringE(&referrer);
    const auto targetOrigin = _ZN7WebCore14SecurityOrigin6createERKN3WTF3URLE(&url);
    return _ZNK7WebCore14SecurityOrigin20isSameSchemeHostPortERKS0_(referrerOrigin.get(), targetOrigin.get());
}

}  // namespace

extern "C" {

String APS5_VABI _ZN7WebCore14SecurityPolicy22generateReferrerHeaderENS_14ReferrerPolicyERKN3WTF3URLERKNS2_6StringE(
    ReferrerPolicy referrerPolicy,
    const URL* url,
    const String* referrer) {
    if (static_cast<std::uint8_t>(referrerPolicy) > static_cast<std::uint8_t>(ReferrerPolicy::UnsafeUrl)) {
        throw std::invalid_argument("WebCore::SecurityPolicy::generateReferrerHeader: invalid ReferrerPolicy");
    }
    if (!url) throw std::invalid_argument("WebCore::SecurityPolicy::generateReferrerHeader: null WTF::URL");
    if (!referrer) throw std::invalid_argument("WebCore::SecurityPolicy::generateReferrerHeader: null WTF::String");

    const int savedErrno = errno;
    URL guestUrl{};
    RequireCopied(GuestCopyIn_nid_no_patch(&guestUrl, url, sizeof(guestUrl)), savedErrno, "WTF::URL");
    String safeUrlString = ReadGuestStringFromImpl(guestUrl.impl, "WTF::URL StringImpl");
    URL safeUrl = guestUrl;
    safeUrl.impl = safeUrlString.impl;

    String safeReferrer = ReadGuestString(referrer, "referrer");
    if (!safeReferrer.impl || safeReferrer.impl->length == 0) return String();
    if (!IsHTTPFamilyProtocol(safeReferrer)) return String();

    switch (referrerPolicy) {
    case ReferrerPolicy::EmptyString:
    case ReferrerPolicy::NoReferrerWhenDowngrade:
        break;
    case ReferrerPolicy::NoReferrer:
        return String();
    case ReferrerPolicy::SameOrigin:
        if (!IsSameOrigin(safeUrl, safeReferrer)) return String();
        break;
    case ReferrerPolicy::Origin:
        return ReferrerToOriginString(safeReferrer);
    case ReferrerPolicy::StrictOrigin:
        if (_ZN7WebCore14SecurityPolicy18shouldHideReferrerERKN3WTF3URLERKNS1_6StringE(&safeUrl, &safeReferrer)) {
            return String();
        }
        return ReferrerToOriginString(safeReferrer);
    case ReferrerPolicy::OriginWhenCrossOrigin:
        if (!IsSameOrigin(safeUrl, safeReferrer)) return ReferrerToOriginString(safeReferrer);
        break;
    case ReferrerPolicy::StrictOriginWhenCrossOrigin:
        if (!IsSameOrigin(safeUrl, safeReferrer)) {
            if (_ZN7WebCore14SecurityPolicy18shouldHideReferrerERKN3WTF3URLERKNS1_6StringE(&safeUrl, &safeReferrer)) {
                return String();
            }
            return ReferrerToOriginString(safeReferrer);
        }
        break;
    case ReferrerPolicy::UnsafeUrl:
        return safeReferrer;
    }

    return _ZN7WebCore14SecurityPolicy18shouldHideReferrerERKN3WTF3URLERKNS1_6StringE(&safeUrl, &safeReferrer)
        ? String()
        : safeReferrer;
}

}
