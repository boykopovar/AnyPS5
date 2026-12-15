#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/SessionCookieExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/SessionCookieJar.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

using NKWebKit::WebCoreAbi::Cookie;
using NKWebKit::WebCoreAbi::CookieVector;
using NKWebKit::WebCoreAbi::OptionalDouble;
using NKWebKit::WebCoreAbi::SessionCookies;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::URL;

struct RawPortsVector {
    const std::uint16_t* buffer;
    unsigned capacity;
    unsigned size;
};

struct RawCookieVector {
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
static_assert(sizeof(RawCookieVector) == sizeof(CookieVector));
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
    owned.expires = raw.expires;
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

}

extern "C" {

CookieVector APS5_VABI _ZN7WebCore21NetworkStorageSession10getCookiesERKN3WTF3URLE(const void* session, const URL* url) {
    if (!url) throw std::invalid_argument("WebCore::NetworkStorageSession::getCookies requires a URL");
    if (!session) throw std::invalid_argument("NetworkStorageSession requires a session");
    const OwnedUrl ownedUrl = ReadGuestUrl(url, "WebCore::NetworkStorageSession::getCookies: unreadable URL");
    return SessionCookies(session).cookiesForURL(ownedUrl.url);
}

void APS5_VABI _ZN7WebCore21NetworkStorageSession10setCookiesERKN3WTF6VectorINS_6CookieELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEERKNS1_3URLESB_(const void* session, const CookieVector* cookies, const URL* url, const URL* firstParty) {
    if (!cookies) throw std::invalid_argument("WebCore::NetworkStorageSession::setCookies requires a cookie vector");
    if (!url) throw std::invalid_argument("WebCore::NetworkStorageSession::setCookies requires a URL");
    if (!firstParty) throw std::invalid_argument("WebCore::NetworkStorageSession::setCookies requires a first-party URL");
    if (!session) throw std::invalid_argument("NetworkStorageSession requires a session");
    const OwnedUrl ownedUrl = ReadGuestUrl(url, "WebCore::NetworkStorageSession::setCookies: unreadable URL");
    static_cast<void>(ReadGuestUrl(firstParty, "WebCore::NetworkStorageSession::setCookies: unreadable first-party URL"));
    RawCookieVector rawVector{};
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
    SessionCookies(session).deleteCookie(ownedCookie);
}

}
