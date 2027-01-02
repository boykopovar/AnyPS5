/* Derived from Source/WebCore/platform/network/curl/NetworkStorageSessionCurl.cpp in WebKit-300.zip of https://www.playstation.com/en-us/oss/ps5/webkit/ */
/*
 * Copyright (C) 2020 Sony Interactive Entertainment Inc.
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
/* Derived from Source/WebCore/platform/network/curl/CookieJarDB.cpp in WebKit-300.zip of https://www.playstation.com/en-us/oss/ps5/webkit/ */
/*
 * Copyright (C) 2018 Sony Interactive Entertainment Inc.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 * notice, this list of conditions and the following disclaimer in the
 * documentation and/or other materials provided with the distribution.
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

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/SessionCookieExports.hpp"
#include "prx/libSceNKWebKit/include/UrlParserExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/CookieUtil.hpp"
#include "prx/libSceNKWebKit/src/NetworkStorageSessionAbi.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/SessionCookieJar.hpp"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using NKWebKit::WebCoreAbi::Cookie;
using NKWebKit::WebCoreAbi::CookieRequestHeaderFieldProxy616;
using NKWebKit::WebCoreAbi::CookieText;
using NKWebKit::WebCoreAbi::CookieVector;
using NKWebKit::WebCoreAbi::LegacyCookieRequestHeaderFieldProxy;
using NKWebKit::WebCoreAbi::LegacyCookieRequestHeaderFieldValue;
using NKWebKit::WebCoreAbi::LegacyOptionalIdentifier;
using NKWebKit::WebCoreAbi::LegacySameSiteInfo;
using NKWebKit::WebCoreAbi::OptionalDouble;
using NKWebKit::WebCoreAbi::SessionCookies;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::StringVector;
using NKWebKit::WtfAbi::StringView;
using NKWebKit::WtfAbi::URL;

using LegacyDomains = NKWebKit::NetworkAbi::LegacyNetworkStorageSession::Domains;

struct RawPortsVector {
    const std::uint16_t* buffer;
    unsigned capacity;
    unsigned size;
};

struct RawVector {
    const void* buffer;
    unsigned capacity;
    unsigned size;
};

struct RawCookie {
    StringImpl* name;
    StringImpl* value;
    StringImpl* domain;
    StringImpl* path;
    double created;
    OptionalDouble expires;
    bool httpOnly;
    bool secure;
    bool session;
    StringImpl* comment;
    URL commentURL;
    RawPortsVector ports;
    std::uint8_t sameSite;
};

static_assert(sizeof(RawPortsVector) == sizeof(NKWebKit::WtfAbi::Vector<std::uint16_t>));
static_assert(sizeof(RawVector) == sizeof(CookieVector));
static_assert(sizeof(RawCookie) == sizeof(Cookie));
static_assert(offsetof(RawCookie, name) == offsetof(Cookie, name));
static_assert(offsetof(RawCookie, value) == offsetof(Cookie, value));
static_assert(offsetof(RawCookie, domain) == offsetof(Cookie, domain));
static_assert(offsetof(RawCookie, path) == offsetof(Cookie, path));
static_assert(offsetof(RawCookie, created) == offsetof(Cookie, created));
static_assert(offsetof(RawCookie, expires) == offsetof(Cookie, expires));
static_assert(offsetof(RawCookie, httpOnly) == offsetof(Cookie, httpOnly));
static_assert(offsetof(RawCookie, secure) == offsetof(Cookie, secure));
static_assert(offsetof(RawCookie, session) == offsetof(Cookie, session));
static_assert(offsetof(RawCookie, comment) == offsetof(Cookie, comment));
static_assert(offsetof(RawCookie, commentURL) == offsetof(Cookie, commentURL));
static_assert(offsetof(RawCookie, ports) == offsetof(Cookie, ports));
static_assert(offsetof(RawCookie, sameSite) == offsetof(Cookie, sameSite));

struct LegacyOptionalDouble {
    bool has;
    double value;
};

static_assert(sizeof(LegacyOptionalDouble) == sizeof(OptionalDouble));
static_assert(offsetof(LegacyOptionalDouble, value) == 8);

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

bool ValidSpan(const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!source) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(source);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

bool CheckReadable(const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(source, bytes)) return false;
    const ErrnoGuard guard;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    return GuestReadable_nid_no_patch(source, bytes);
}

bool CopyInBytes(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(source, bytes)) return false;
    const ErrnoGuard guard;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    return GuestReadable_nid_no_patch(source, bytes) &&
        GuestCopyIn_nid_no_patch(destination, source, bytes);
}

template<typename T>
bool CopyIn(const void* source, T& out) {
    return CopyInBytes(&out, source, sizeof(T));
}

String CloneGuestString(const StringImpl* guestImpl, const char* message) {
    if (!guestImpl) return String{};
    StringImpl implCopy{};
    if (!CopyIn(guestImpl, implCopy)) throw std::invalid_argument(message);
    const bool is8Bit = (implCopy.hashAndFlags & 4u) != 0;
    if (implCopy.length == 0) {
        return is8Bit
            ? _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(""), 0)
            : _ZN3WTF10StringImpl6createEPKDsj(u"", 0);
    }
    const std::size_t unitSize = is8Bit ? 1u : 2u;
    if (!implCopy.data || static_cast<std::size_t>(implCopy.length) > std::numeric_limits<std::size_t>::max() / unitSize)
        throw std::invalid_argument(message);
    const std::size_t byteCount = static_cast<std::size_t>(implCopy.length) * unitSize;
    if (!CheckReadable(implCopy.data, byteCount)) throw std::invalid_argument(message);
    std::vector<unsigned char> bytes(byteCount);
    if (!CopyInBytes(bytes.data(), implCopy.data, byteCount)) throw std::invalid_argument(message);
    return is8Bit
        ? _ZN3WTF10StringImpl6createEPKhj(bytes.data(), implCopy.length)
        : _ZN3WTF10StringImpl6createEPKDsj(reinterpret_cast<const char16_t*>(bytes.data()), implCopy.length);
}

String ReadGuestString(const String* guestString, const char* message) {
    StringImpl* impl{};
    if (!CopyIn(guestString, impl)) throw std::invalid_argument(message);
    return CloneGuestString(impl, message);
}

std::vector<String> ReadGuestStrings(const StringVector* guestStrings, const char* message) {
    RawVector raw{};
    if (!CopyIn(guestStrings, raw) || raw.size > raw.capacity || (raw.size && !raw.buffer)) throw std::invalid_argument(message);
    std::vector<String> strings;
    for (unsigned index = 0; index < raw.size; ++index) strings.push_back(ReadGuestString(static_cast<const String*>(raw.buffer) + index, message));
    return strings;
}

struct OwnedUrl {
    String backing;
    URL url{};
};

void ValidateUrlOffsets(const URL& url, const char* message) {
    const unsigned stringLength = url.impl ? url.impl->length : 0;
    const unsigned schemeEnd = url.bits >> 6;
    const unsigned portLength = (url.bits >> 3) & 7u;
    if (schemeEnd > url.userStart ||
        url.userStart > url.userEnd ||
        url.userEnd > url.passwordEnd ||
        url.passwordEnd > url.hostEnd ||
        url.hostEnd > url.pathAfterLastSlash ||
        portLength > url.pathAfterLastSlash - url.hostEnd ||
        url.pathAfterLastSlash > url.pathEnd ||
        url.pathEnd > url.queryEnd ||
        url.queryEnd > stringLength)
        throw std::invalid_argument(message);
    if ((url.bits & 1u) != 0) {
        if (url.passwordEnd != url.userStart && url.passwordEnd == url.hostEnd)
            throw std::invalid_argument(message);
        const unsigned basePathStart = url.hostEnd + portLength;
        if (basePathStart == schemeEnd + 1 && url.impl && stringLength - basePathStart > 1) {
            const auto view = NKWebKit::WtfAbi::ViewOf(url.impl);
            const auto unitAt = [&](unsigned index) -> char16_t {
                return view.is8Bit
                    ? static_cast<char16_t>(static_cast<const unsigned char*>(view.data)[index])
                    : static_cast<const char16_t*>(view.data)[index];
            };
            if (unitAt(basePathStart) == '/' && unitAt(basePathStart + 1) == '.' && basePathStart + 2 > url.pathEnd)
                throw std::invalid_argument(message);
        }
    }
}

OwnedUrl ReadGuestUrl(const URL* guestUrl, const char* message) {
    URL rawUrl{};
    if (!CopyIn(guestUrl, rawUrl)) throw std::invalid_argument(message);
    OwnedUrl owned;
    owned.backing = CloneGuestString(rawUrl.impl, message);
    owned.url = rawUrl;
    owned.url.impl = owned.backing.impl;
    ValidateUrlOffsets(owned.url, message);
    return owned;
}

bool ProgramHasLegacyCookies() {
    return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610;
}

OptionalDouble ReadExpires(const OptionalDouble& raw, bool legacyLayout) {
    if (!legacyLayout) return raw;
    LegacyOptionalDouble legacy;
    std::memcpy(&legacy, &raw, sizeof(legacy));
    return {legacy.value, legacy.has};
}

CookieVector WithExpiresLayout(CookieVector cookies, bool legacyLayout) {
    if (!legacyLayout) return cookies;
    for (auto& cookie : cookies) {
        const LegacyOptionalDouble legacy{cookie.expires.has, cookie.expires.value};
        std::memcpy(static_cast<void*>(&cookie.expires), &legacy, sizeof(legacy));
    }
    return cookies;
}

Cookie ReadGuestCookie(const void* guestCookie, const char* message) {
    RawCookie raw{};
    if (!CopyIn(guestCookie, raw)) throw std::invalid_argument(message);
    if (raw.ports.size > raw.ports.capacity) throw std::invalid_argument(message);
    std::vector<std::uint16_t> hostPorts;
    if (raw.ports.size > 0) {
        if (!raw.ports.buffer ||
            static_cast<std::size_t>(raw.ports.size) > std::numeric_limits<std::size_t>::max() / sizeof(std::uint16_t))
            throw std::invalid_argument(message);
        const std::size_t portBytes = static_cast<std::size_t>(raw.ports.size) * sizeof(std::uint16_t);
        if (!CheckReadable(raw.ports.buffer, portBytes)) throw std::invalid_argument(message);
        hostPorts.resize(raw.ports.size);
        if (!CopyInBytes(hostPorts.data(), raw.ports.buffer, portBytes)) throw std::invalid_argument(message);
    }
    Cookie owned;
    owned.name = CloneGuestString(raw.name, message);
    owned.value = CloneGuestString(raw.value, message);
    owned.domain = CloneGuestString(raw.domain, message);
    owned.path = CloneGuestString(raw.path, message);
    owned.created = raw.created;
    owned.expires = ReadExpires(raw.expires, ProgramHasLegacyCookies());
    owned.httpOnly = raw.httpOnly;
    owned.secure = raw.secure;
    owned.session = raw.session;
    owned.comment = CloneGuestString(raw.comment, message);
    owned.commentURL = {};
    if (!hostPorts.empty()) {
        NKWebKit::WtfAbi::Vector<std::uint16_t> ports(static_cast<unsigned>(hostPorts.size()));
        for (const std::uint16_t port : hostPorts) ports.append(port);
        owned.ports = std::move(ports);
    }
    owned.sameSite = raw.sameSite;
    return owned;
}

String TextOf(const StringView& view) {
    return view.is8Bit
        ? _ZN3WTF10StringImpl6createEPKhj(static_cast<const unsigned char*>(view.data), view.length)
        : _ZN3WTF10StringImpl6createEPKDsj(static_cast<const char16_t*>(view.data), view.length);
}

void DeleteCookieAt(NKWebKit::WebCoreAbi::SessionCookieJar& jar, const String& address, const String& name) {
    const URL base{};
    URL parsed{};
    _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&parsed, &base, &address, nullptr);
    const String parsedText(parsed.impl);
    if ((parsed.bits & 1U) == 0) return;
    jar.deleteCookie(name, TextOf(_ZNK3WTF3URL4hostEv(&parsed)), TextOf(_ZNK3WTF3URL4pathEv(&parsed)));
}

void DeleteCookieOfUrl(const void* session, const URL* url, const String* name, const char* message) {
    const OwnedUrl ownedUrl = ReadGuestUrl(url, message);
    const String ownedName = ReadGuestString(name, message);
    auto& jar = SessionCookies(session);
    if (!ownedUrl.backing.impl) return;
    auto text = NKWebKit::WtfAbi::ViewOf(ownedUrl.backing.impl);
    if (text.length && NKWebKit::WtfAbi::CodeUnitAt(text, 0) == u'.') {
        text.data = static_cast<const unsigned char*>(text.data) + (text.is8Bit ? 1 : 2);
        --text.length;
    }
    DeleteCookieAt(jar, TextOf(text), ownedName);
}

void DeleteCookiesForHostnames(const void* session, const StringVector* hostnames, bool includeHTTPOnly) {
    auto& jar = SessionCookies(session);
    for (const auto& hostname : ReadGuestStrings(hostnames, "WebCore::NetworkStorageSession::deleteCookiesForHostnames: unreadable host names"))
        jar.deleteCookiesOfDomain(hostname, includeHTTPOnly);
}

void CapLifetime(OptionalDouble& expires, double lifetime) {
    constexpr double millisecondsPerSecond = 1000;
    const double latest = _ZN3WTF8WallTime3nowEv().m_value + lifetime;
    if (expires.has && latest < expires.value / millisecondsPerSecond) expires.value = latest * millisecondsPerSecond;
}

String AddressOf(const Cookie& cookie) {
    std::u16string address = cookie.secure ? u"https://" : u"http://";
    for (const auto* part : {&cookie.domain, &cookie.path}) {
        const auto view = NKWebKit::WebCoreAbi::View(*part);
        for (unsigned index = 0; index < view.length; ++index) address.push_back(NKWebKit::WtfAbi::CodeUnitAt(view, index));
    }
    constexpr std::size_t longestString = std::numeric_limits<std::int32_t>::max();
    if (address.size() > longestString) throw std::length_error("WebCore::NetworkStorageSession::deleteCookie: address too long");
    return _ZN3WTF10StringImpl6createEPKDsj(address.data(), static_cast<unsigned>(address.size()));
}

struct HeaderText {
    std::u16string units;
    bool is8Bit = true;

    void AppendStored(const String& string, CookieText text) {
        constexpr char16_t lastASCII = 0x7f;
        constexpr char16_t lastLatin1 = 0xff;
        const auto view = NKWebKit::WebCoreAbi::View(string);
        char16_t highest = 0;
        for (unsigned index = 0; index < view.length; ++index) {
            units.push_back(NKWebKit::WtfAbi::CodeUnitAt(view, index));
            highest = std::max(highest, units.back());
        }
        const bool isNarrow = !view.length || (text == CookieText::NarrowIfASCII && highest <= lastASCII);
        const bool isAppendedLatin1Unit = view.length == 1 && units.size() > 1 && highest <= lastLatin1;
        is8Bit = is8Bit && (isNarrow || isAppendedLatin1Unit);
    }
    String ToString() const {
        if (units.empty()) return String(NKWebKit::WtfAbi::EmptyStringImpl());
        const auto length = static_cast<unsigned>(units.size());
        if (!is8Bit) return _ZN3WTF10StringImpl6createEPKDsj(units.data(), length);
        const std::vector<unsigned char> narrow(units.begin(), units.end());
        return _ZN3WTF10StringImpl6createEPKhj(narrow.data(), length);
    }
};

bool IsHttps(const URL& url) {
    constexpr std::u16string_view https = u"https";
    constexpr char16_t asciiLowercaseBit = 0x20;
    const auto protocol = _ZNK3WTF3URL8protocolEv(&url);
    if (protocol.length != https.size()) return false;
    for (unsigned index = 0; index < protocol.length; ++index) {
        if ((NKWebKit::WtfAbi::CodeUnitAt(protocol, index) | asciiLowercaseBit) != https[index]) return false;
    }
    return true;
}

LegacyCookieRequestHeaderFieldValue CookieHeaderText(const void* session, const URL* url, bool includeHTTPOnly, const char* message, std::optional<bool> includeSecure = std::nullopt) {
    const OwnedUrl ownedUrl = ReadGuestUrl(url, message);
    const auto cookies = SessionCookies(session).searchCookies(ownedUrl.url, includeHTTPOnly, includeSecure.value_or(IsHttps(ownedUrl.url)));
    const bool legacy = ProgramHasLegacyCookies();
    const auto stored = legacy ? CookieText::Wide : CookieText::NarrowIfASCII;
    HeaderText text;
    bool secureCookiesAccessed = false;
    for (const auto& cookie : cookies.value_or(CookieVector{})) {
        secureCookiesAccessed = secureCookiesAccessed || (includeSecure && cookie.secure);
        if (!text.units.empty()) text.units += u"; ";
        text.AppendStored(cookie.name, stored);
        if (legacy || NKWebKit::WebCoreAbi::View(cookie.name).length) text.units += u'=';
        text.AppendStored(cookie.value, stored);
    }
    return {text.ToString(), secureCookiesAccessed};
}

}

extern "C" {

CookieVector APS5_VABI _ZN7WebCore21NetworkStorageSession10getCookiesERKN3WTF3URLE(const void* session, const URL* url) {
    if (!url) throw std::invalid_argument("WebCore::NetworkStorageSession::getCookies requires a URL");
    if (!session) throw std::invalid_argument("NetworkStorageSession requires a session");
    const OwnedUrl ownedUrl = ReadGuestUrl(url, "WebCore::NetworkStorageSession::getCookies: unreadable URL");
    return WithExpiresLayout(SessionCookies(session).cookiesForURL(ownedUrl.url), ProgramHasLegacyCookies());
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession10setCookiesERKN3WTF6VectorINS_6CookieELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEERKNS1_3URLESB_(const void* session, const CookieVector* cookies, const URL* url, const URL* firstParty) {
    if (!cookies) throw std::invalid_argument("WebCore::NetworkStorageSession::setCookies requires a cookie vector");
    if (!url) throw std::invalid_argument("WebCore::NetworkStorageSession::setCookies requires a URL");
    if (!firstParty) throw std::invalid_argument("WebCore::NetworkStorageSession::setCookies requires a first-party URL");
    if (!session) throw std::invalid_argument("NetworkStorageSession requires a session");
    const OwnedUrl ownedUrl = ReadGuestUrl(url, "WebCore::NetworkStorageSession::setCookies: unreadable URL");
    static_cast<void>(ReadGuestUrl(firstParty, "WebCore::NetworkStorageSession::setCookies: unreadable first-party URL"));
    RawVector rawVector{};
    if (!CopyIn(cookies, rawVector)) throw std::invalid_argument("WebCore::NetworkStorageSession::setCookies: unreadable cookie vector");
    if (rawVector.size > rawVector.capacity) throw std::invalid_argument("WebCore::NetworkStorageSession::setCookies: invalid cookie vector");
    std::vector<Cookie> clonedCookies;
    if (rawVector.size > 0) {
        if (!rawVector.buffer ||
            static_cast<std::size_t>(rawVector.size) > std::numeric_limits<std::size_t>::max() / sizeof(RawCookie))
            throw std::invalid_argument("WebCore::NetworkStorageSession::setCookies: unreadable cookie buffer");
        const std::size_t totalBytes = static_cast<std::size_t>(rawVector.size) * sizeof(RawCookie);
        if (!CheckReadable(rawVector.buffer, totalBytes))
            throw std::invalid_argument("WebCore::NetworkStorageSession::setCookies: unreadable cookie buffer");
        clonedCookies.reserve(rawVector.size);
        const auto base = reinterpret_cast<std::uintptr_t>(rawVector.buffer);
        for (unsigned index = 0; index < rawVector.size; ++index) {
            const auto* entry = reinterpret_cast<const void*>(base + static_cast<std::size_t>(index) * sizeof(RawCookie));
            clonedCookies.push_back(ReadGuestCookie(entry, "WebCore::NetworkStorageSession::setCookies: unreadable cookie"));
        }
    }
    auto& jar = SessionCookies(session);
    for (const auto& cookie : clonedCookies) {
        jar.addCookie(cookie, ownedUrl.url);
    }
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession12deleteCookieERKNS_6CookieE(const void* session, const Cookie* cookie) {
    if (!cookie) throw std::invalid_argument("WebCore::NetworkStorageSession::deleteCookie requires a cookie");
    if (!session) throw std::invalid_argument("NetworkStorageSession requires a session");
    const Cookie ownedCookie = ReadGuestCookie(cookie, "WebCore::NetworkStorageSession::deleteCookie: unreadable cookie");
    DeleteCookieAt(SessionCookies(session), AddressOf(ownedCookie), ownedCookie.name);
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession9setCookieERKNS_6CookieE(const void* session, const NKWebKit::WebCoreAbi::Cookie* cookie) {
    SessionCookies(session).setCookie(ReadGuestCookie(cookie, "WebCore::NetworkStorageSession::setCookie: unreadable cookie"));
}

NKWebKit::WebCoreAbi::CookieVector APS5_VABI _ZN7WebCore21NetworkStorageSession13getAllCookiesEv(const void* session) {
    const bool legacyLayout = ProgramHasLegacyCookies();
    return WithExpiresLayout(SessionCookies(session).storedCookies(legacyLayout ? CookieText::Wide : CookieText::NarrowIfASCII), legacyLayout);
}

NKWebKit::WebCoreAbi::CookieVector APS5_VABI _ZN7WebCore21NetworkStorageSession17domCookiesForHostERKN3WTF6StringE(const void*, const NKWebKit::WtfAbi::String*) {
    return {};
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession16deleteAllCookiesEv(const void* session) {
    SessionCookies(session).deleteAllCookies();
}

void APS5_VABI _ZNK7WebCore21NetworkStorageSession12deleteCookieERKN3WTF3URLERKNS1_6StringE(const void* session, const NKWebKit::WtfAbi::URL* url, const NKWebKit::WtfAbi::String* name) {
    DeleteCookieOfUrl(session, url, name, "WebCore::NetworkStorageSession::deleteCookie: unreadable argument");
}

std::uint8_t APS5_VABI _ZNK7WebCore21NetworkStorageSession18cookieAcceptPolicyEv(const void*) {
    constexpr std::uint8_t alwaysAccept = 0;
    return alwaysAccept;
}

NKWebKit::WebCoreAbi::LegacyCookieRequestHeaderFieldValue APS5_VABI _ZNK7WebCore21NetworkStorageSession13cookiesForDOMERKN3WTF3URLERKNS_12SameSiteInfoES4_NS1_8OptionalINS1_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS8_INS9_INS_18PageIdentifierTypeEEEEENS_20IncludeSecureCookiesENS_12ShouldAskITPENS_35ShouldRelaxThirdPartyCookieBlockingE(const void* session, const NKWebKit::WtfAbi::URL*, const NKWebKit::WebCoreAbi::LegacySameSiteInfo*, const NKWebKit::WtfAbi::URL* url, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier*, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier*, bool, bool, bool) {
    return CookieHeaderText(session, url, false, "WebCore::NetworkStorageSession::cookiesForDOM: unreadable URL");
}

NKWebKit::WebCoreAbi::LegacyCookieRequestHeaderFieldValue APS5_VABI _ZNK7WebCore21NetworkStorageSession29cookieRequestHeaderFieldValueERKN3WTF3URLERKNS_12SameSiteInfoES4_NS1_8OptionalINS1_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS8_INS9_INS_18PageIdentifierTypeEEEEENS_20IncludeSecureCookiesENS_12ShouldAskITPENS_35ShouldRelaxThirdPartyCookieBlockingE(const void* session, const NKWebKit::WtfAbi::URL*, const NKWebKit::WebCoreAbi::LegacySameSiteInfo*, const NKWebKit::WtfAbi::URL* url, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier*, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier*, bool, bool, bool) {
    return CookieHeaderText(session, url, true, "WebCore::NetworkStorageSession::cookieRequestHeaderFieldValue: unreadable URL");
}

NKWebKit::WebCoreAbi::LegacyCookieRequestHeaderFieldValue APS5_VABI _ZNK7WebCore21NetworkStorageSession29cookieRequestHeaderFieldValueERKNS_29CookieRequestHeaderFieldProxyE(const void* session, const NKWebKit::WebCoreAbi::LegacyCookieRequestHeaderFieldProxy* proxy) {
    if (!proxy) throw std::invalid_argument("WebCore::NetworkStorageSession::cookieRequestHeaderFieldValue requires a proxy");
    const auto* const message = "WebCore::NetworkStorageSession::cookieRequestHeaderFieldValue: unreadable URL";
    if (NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V616) return CookieHeaderText(session, &proxy->url, true, message);
    const auto* const laterProxy = reinterpret_cast<const CookieRequestHeaderFieldProxy616*>(proxy);
    std::uint8_t includeSecureCookies = 0;
    if (!CopyIn(&laterProxy->includeSecureCookies, includeSecureCookies))
        throw std::invalid_argument("WebCore::NetworkStorageSession::cookieRequestHeaderFieldValue: unreadable proxy");
    return CookieHeaderText(session, &laterProxy->url, true, message, includeSecureCookies != 0);
}

bool APS5_VABI _ZNK7WebCore21NetworkStorageSession13getRawCookiesERKN3WTF3URLERKNS_12SameSiteInfoES4_NS1_8OptionalINS1_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS8_INS9_INS_18PageIdentifierTypeEEEEENS_12ShouldAskITPENS_35ShouldRelaxThirdPartyCookieBlockingERNS1_6VectorINS_6CookieELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(const void* session, const NKWebKit::WtfAbi::URL*, const NKWebKit::WebCoreAbi::LegacySameSiteInfo*, const NKWebKit::WtfAbi::URL* url, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier*, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier*, bool, bool, NKWebKit::WebCoreAbi::CookieVector* rawCookies) {
    if (!rawCookies) throw std::invalid_argument("WebCore::NetworkStorageSession::getRawCookies requires a cookie vector");
    const OwnedUrl ownedUrl = ReadGuestUrl(url, "WebCore::NetworkStorageSession::getRawCookies: unreadable URL");
    auto cookies = SessionCookies(session).searchCookies(ownedUrl.url, true, true);
    if (!cookies) return false;
    CookieVector found = WithExpiresLayout(std::move(*cookies), true);
    rawCookies->swap(found);
    return true;
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession25deleteCookiesForHostnamesERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(const void* session, const StringVector* hostnames) {
    DeleteCookiesForHostnames(session, hostnames, true);
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession25deleteCookiesForHostnamesERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEENS_22IncludeHttpOnlyCookiesE(const void* session, const StringVector* hostnames, std::uint8_t includeHttpOnlyCookies) {
    DeleteCookiesForHostnames(session, hostnames, includeHttpOnlyCookies != 0);
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession23getHostnamesWithCookiesERN3WTF7HashSetINS1_6StringENS1_11DefaultHashIS3_EENS1_10HashTraitsIS3_EEEE(const void* session, void* hostnames) {
    if (!hostnames) throw std::invalid_argument("WebCore::NetworkStorageSession::getHostnamesWithCookies requires a set");
    LegacyDomains domains;
    for (const auto& domain : SessionCookies(session).domains()) domains.Add(domain.impl);
    *static_cast<LegacyDomains*>(hostnames) = std::move(domains);
}

void APS5_VABI _ZNK7WebCore21NetworkStorageSession17setCookiesFromDOMERKN3WTF3URLERKNS_12SameSiteInfoES4_NS1_8OptionalINS1_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS8_INS9_INS_18PageIdentifierTypeEEEEENS_12ShouldAskITPERKNS1_6StringENS_35ShouldRelaxThirdPartyCookieBlockingE(const void* session, const URL* firstParty, const LegacySameSiteInfo*, const URL* url, const LegacyOptionalIdentifier*, const LegacyOptionalIdentifier* page, std::uint8_t, const String* value, std::uint8_t) {
    const auto* const message = "WebCore::NetworkStorageSession::setCookiesFromDOM: unreadable argument";
    auto& jar = SessionCookies(session);
    const OwnedUrl ownedFirstParty = ReadGuestUrl(firstParty, message);
    const OwnedUrl ownedUrl = ReadGuestUrl(url, message);
    const String cookieLine = ReadGuestString(value, message);
    LegacyOptionalIdentifier pageID{};
    if (!CopyIn(page, pageID)) throw std::invalid_argument(message);
    if (!NKWebKit::WebCoreAbi::View(ownedUrl.backing).length || !NKWebKit::WebCoreAbi::View(cookieLine).length) return;
    auto cookie = NKWebKit::WebCoreAbi::ParseCookieHeader(cookieLine);
    if (!cookie) return;
    if (!NKWebKit::WebCoreAbi::View(cookie->domain).length) {
        const String host = TextOf(_ZNK3WTF3URL4hostEv(&ownedUrl.url));
        cookie->domain = _ZNK3WTF6String23convertToASCIILowercaseEv(&host);
    }
    if (!NKWebKit::WebCoreAbi::View(cookie->path).length) cookie->path = _ZN7WebCore10CookieUtil17defaultPathForURLERKN3WTF3URLE(&ownedUrl.url);
    if (!jar.canAcceptCookieFromScript(*cookie, ownedUrl.url)) return;
    if (const auto cap = NKWebKit::NetworkAbi::ClientSideCookieCap(session, ownedFirstParty.url, pageID.engaged ? std::optional(pageID.value) : std::nullopt)) CapLifetime(cookie->expires, *cap);
    jar.setCookie(*cookie);
}

}
