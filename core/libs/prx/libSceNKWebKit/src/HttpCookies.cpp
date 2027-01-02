// Derived from WebKit/WebKit/Source/WebCore/platform/network/curl/CookieUtil.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

// Derived from WebKit/WebKit/Source/WebCore/platform/network/curl/CookieJarDB.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/src/HttpCookies.hpp"

#include "prx/libSceNKWebKit/include/InventoryExports.hpp"
#include "prx/libSceNKWebKit/include/PublicSuffixExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/RequestAddress.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace NKWebKit {

namespace {

using WebCoreAbi::Cookie;

constexpr std::string_view kSetCookie = "set-cookie: ";
constexpr std::size_t kMaximumCookieLine = 5000;

WtfAbi::String StringOf(std::string_view text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

std::string Lowered(std::string text) {
    std::ranges::transform(text, text.begin(), [](char character) { return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a') : character; });
    return text;
}

double SecondsNow() {
    return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::optional<std::int64_t> SecondsOf(std::string_view text) {
    if (text.starts_with('+') && !text.starts_with("+-")) text.remove_prefix(1);
    std::int64_t seconds = 0;
    if (std::from_chars(text.data(), text.data() + text.size(), seconds).ec != std::errc()) return std::nullopt;
    return seconds;
}

void SetExpiry(Cookie& cookie, std::optional<double> milliseconds) {
    if (!milliseconds && ProgramWebKitVersion() == WebKitVersion::V610) return;
    cookie.session = !milliseconds;
    cookie.expires = {milliseconds.value_or(0), milliseconds.has_value()};
}

std::string DomainOf(std::string_view value) {
    const bool isName = value.find('.') != std::string_view::npos && !value.starts_with('.') && !_ZN3WTF3URL15hostIsIPAddressENS_10StringViewE({value.data(), static_cast<unsigned>(value.size()), true});
    return Lowered((isName ? "." : "") + std::string(value));
}

void ReadAttribute(std::string_view attribute, bool& hasMaximumAge, Cookie& cookie) {
    const auto end = attribute.find('=');
    const auto name = StripSpace(attribute.substr(0, end));
    const auto value = end == std::string_view::npos ? std::string_view() : StripSpace(attribute.substr(end + 1));
    if (EqualsIgnoringAsciiCase(name, "httponly")) {
        cookie.httpOnly = true;
    } else if (EqualsIgnoringAsciiCase(name, "secure")) {
        cookie.secure = true;
    } else if (EqualsIgnoringAsciiCase(name, "domain")) {
        if (!value.empty()) cookie.domain = StringOf(DomainOf(value));
    } else if (EqualsIgnoringAsciiCase(name, "max-age")) {
        const auto seconds = SecondsOf(value);
        SetExpiry(cookie, seconds ? std::optional((SecondsNow() + static_cast<double>(*seconds)) * 1000) : std::nullopt);
        if (seconds) hasMaximumAge = true;
    } else if (EqualsIgnoringAsciiCase(name, "expires")) {
        if (hasMaximumAge) return;
        const double milliseconds = _ZN3WTF37parseDateFromNullTerminatedCharactersEPKc(std::string(value).c_str());
        SetExpiry(cookie, std::isnan(milliseconds) ? std::nullopt : std::optional(milliseconds));
    } else if (EqualsIgnoringAsciiCase(name, "path")) {
        if (value.starts_with('/')) cookie.path = StringOf(value);
        else if (ProgramWebKitVersion() != WebKitVersion::V610) cookie.path = {};
    }
}

std::optional<Cookie> ReadCookie(std::string_view line) {
    if (line.empty() || line.size() >= kMaximumCookieLine) return std::nullopt;
    const auto pair = line.substr(0, line.find(';'));
    const auto end = pair.find('=');
    Cookie cookie;
    cookie.name = StringOf(end == std::string_view::npos ? std::string_view() : StripSpace(pair.substr(0, end)));
    cookie.value = StringOf(StripSpace(end == std::string_view::npos ? pair : pair.substr(end + 1)));
    cookie.session = true;
    bool hasMaximumAge = false;
    for (std::size_t start = 0; start <= line.size();) {
        const auto attribute = line.substr(start, line.find(';', start) - start);
        ReadAttribute(attribute, hasMaximumAge, cookie);
        start += attribute.size() + 1;
    }
    return cookie;
}

bool IsEmpty(const WtfAbi::String& text) {
    return !text.impl || text.impl->length == 0;
}

bool HasNoContent(const Cookie& cookie) {
    return ProgramWebKitVersion() != WebKitVersion::V610 && IsEmpty(cookie.name) && IsEmpty(cookie.value);
}

bool KeepsPromiseOfName(const Cookie& cookie) {
    if (ProgramWebKitVersion() == WebKitVersion::V610) return true;
    const auto name = Latin1Bytes(WebCoreAbi::View(cookie.name));
    if (name.starts_with("__Secure-")) return cookie.secure;
    return !name.starts_with("__Host-") || (cookie.secure && Latin1Bytes(WebCoreAbi::View(cookie.path)) == "/" && IsEmpty(cookie.domain));
}

std::optional<Cookie> CookieFor(const WtfAbi::URL& url, std::string_view line) {
    auto cookie = ReadCookie(line);
    if (!cookie || HasNoContent(*cookie) || !KeepsPromiseOfName(*cookie)) return std::nullopt;
    if (IsEmpty(cookie->domain)) cookie->domain = StringOf(Lowered(Latin1Bytes(_ZNK3WTF3URL4hostEv(&url))));
    if (IsEmpty(cookie->path)) cookie->path = _ZN7WebCore10CookieUtil17defaultPathForURLERKN3WTF3URLE(&url);
    if (_ZN7WebCore14isPublicSuffixERKN3WTF6StringE(&cookie->domain) || !WebCoreAbi::HostMatchesDomain(WebCoreAbi::View(cookie->domain), _ZNK3WTF3URL4hostEv(&url))) return std::nullopt;
    return cookie;
}

template <typename TMatches>
bool HasCookie(const WebCoreAbi::SessionCookieJar& jar, TMatches&& matches) {
    const auto cookies = jar.allCookies();
    return std::any_of(cookies.buffer, cookies.buffer + cookies.size, matches);
}

bool HasCookiesOfSite(const WebCoreAbi::SessionCookieJar& jar, const std::string& host) {
    const auto name = StringOf(host);
    if (host.empty() || _ZN7WebCore14isPublicSuffixERKN3WTF6StringE(&name)) return false;
    const auto registrable = _ZN7WebCore28topPrivatelyControlledDomainERKN3WTF6StringE(&name);
    const auto site = IsEmpty(registrable) ? host : Latin1Bytes(WebCoreAbi::View(registrable));
    return HasCookie(jar, [&](const Cookie& cookie) {
        const auto domain = Latin1Bytes(WebCoreAbi::View(cookie.domain));
        return domain == site || (!IsEmpty(registrable) && domain.ends_with("." + site));
    });
}

bool ReplacesHiddenCookie(const WebCoreAbi::SessionCookieJar& jar, const Cookie& cookie) {
    const auto isSame = [](const WtfAbi::String& text, const WtfAbi::String& other) { return Latin1Bytes(WebCoreAbi::View(text)) == Latin1Bytes(WebCoreAbi::View(other)); };
    return HasCookie(jar, [&](const Cookie& stored) { return stored.httpOnly && isSame(stored.name, cookie.name) && isSame(stored.domain, cookie.domain) && isSame(stored.path, cookie.path); });
}

}  // namespace

void StoreCookies(WebCoreAbi::SessionCookieJar& jar, const WtfAbi::URL& url, const HttpResponse& response) {
    for (const std::string_view header : response.headers) {
        if (!EqualsIgnoringAsciiCase(header.substr(0, kSetCookie.size()), kSetCookie)) continue;
        if (const auto cookie = CookieFor(url, header.substr(kSetCookie.size()))) jar.setCookie(*cookie);
    }
}

void StoreCookieOfProgram(NetworkSession& session, const std::string& hostname, std::u16string_view text) {
    auto& jar = session.Cookies();
    const auto address = ParseURL(hostname);
    const auto policy = session.acceptPolicy;
    const bool isAccepted = policy == CookieAcceptPolicy::Always || (policy == CookieAcceptPolicy::OnlyFromMainDocumentDomain && HasCookiesOfSite(jar, Lowered(address.host)));
    if (!isAccepted || text.empty()) return;
    std::string line;
    for (const auto unit : text) line += unit <= 0xff ? static_cast<char>(unit) : '?';
    const auto cookie = CookieFor(address.url, line);
    if (cookie && !cookie->httpOnly && !ReplacesHiddenCookie(jar, *cookie)) jar.setCookie(*cookie);
}

std::string CookieHeader(const WebCoreAbi::SessionCookieJar& jar, const WtfAbi::URL& url) {
    const auto cookies = jar.cookiesForURL(url);
    std::vector<const Cookie*> sorted;
    for (unsigned index = 0; index < cookies.size; ++index) sorted.push_back(cookies.buffer + index);
    std::ranges::stable_sort(sorted, std::ranges::greater(), [](const Cookie* cookie) { return WebCoreAbi::View(cookie->path).length; });
    std::string header;
    for (const auto* cookie : sorted) {
        if (!header.empty()) header += "; ";
        if (!IsEmpty(cookie->name) || ProgramWebKitVersion() == WebKitVersion::V610) header += Latin1Bytes(WebCoreAbi::View(cookie->name)) + '=';
        header += Latin1Bytes(WebCoreAbi::View(cookie->value));
    }
    return header;
}

}  // namespace NKWebKit
