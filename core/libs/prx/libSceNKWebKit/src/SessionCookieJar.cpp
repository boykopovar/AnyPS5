/* Derived from Source/WebCore/platform/network/curl/CookieJarDB.cpp in WebKit-300.zip of https://www.playstation.com/en-us/oss/ps5/webkit/ */
/* Derived from Source/WebCore/platform/network/curl/CookieUtil.cpp in WebKit-300.zip of https://www.playstation.com/en-us/oss/ps5/webkit/ */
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

#include "prx/libSceNKWebKit/src/SessionCookieJar.hpp"

#include "prx/libSceNKWebKit/include/PublicSuffixExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace NKWebKit::WebCoreAbi {

namespace {

using WtfAbi::StringView;

std::size_t UnitSize(const StringView& view) {
    return view.is8Bit ? 1 : 2;
}

char16_t Unit(const StringView& view, unsigned index) {
    return view.is8Bit
        ? static_cast<char16_t>(static_cast<const unsigned char*>(view.data)[index])
        : static_cast<const char16_t*>(view.data)[index];
}

StringView Slice(const StringView& view, unsigned start) {
    const std::size_t size = UnitSize(view);
    return StringView{static_cast<const unsigned char*>(view.data) + start * size, view.length - start, view.is8Bit};
}

char16_t ToASCIILower(char16_t value) {
    return value >= u'A' && value <= u'Z' ? static_cast<char16_t>(value - u'A' + u'a') : value;
}

bool EqualIgnoringAsciiCase(const StringView& a, const StringView& b) {
    if (a.length != b.length) return false;
    for (unsigned i = 0; i < a.length; ++i) {
        if (ToASCIILower(Unit(a, i)) != ToASCIILower(Unit(b, i))) return false;
    }
    return true;
}

bool KeyEqual(const Cookie& a, const Cookie& b) {
    const auto aPath = View(a.path);
    const auto bPath = View(b.path);
    return _ZN3WTF5equalEPKNS_10StringImplES2_(a.name.impl, b.name.impl)
        && EqualIgnoringAsciiCase(View(a.domain), View(b.domain))
        && ((!aPath.length && !bPath.length) || _ZN3WTF22equalRespectingNullityENS_10StringViewES0_(aPath, bPath));
}

bool SecureRequest(const WtfAbi::URL& url) {
    const StringView protocol = _ZNK3WTF3URL8protocolEv(&url);
    static constexpr StringView secureProtocols[] = {{"https", 5, true}, {"wss", 3, true}};
    for (const auto& secure : secureProtocols) {
        if (EqualIgnoringAsciiCase(protocol, secure)) return true;
    }
    return false;
}

double NowMilliseconds() {
    using namespace std::chrono;
    return static_cast<double>(duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
}

std::u16string Units(const StringView& view) {
    std::u16string units(view.length, u'\0');
    for (unsigned index = 0; index < view.length; ++index) units[index] = Unit(view, index);
    return units;
}

std::u16string LowercaseUnits(const StringView& view) {
    auto units = Units(view);
    std::transform(units.begin(), units.end(), units.begin(), ToASCIILower);
    return units;
}

WtfAbi::String MakeText(const std::u16string& units, CookieText text) {
    if (units.empty()) return WtfAbi::String(WtfAbi::EmptyStringImpl());
    const auto isASCII = [](char16_t unit) { return unit < 0x80; };
    if (text == CookieText::Wide || !std::all_of(units.begin(), units.end(), isASCII))
        return _ZN3WTF10StringImpl6createEPKDsj(units.data(), static_cast<unsigned>(units.size()));
    const std::string characters(units.begin(), units.end());
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(characters.data()), static_cast<unsigned>(characters.size()));
}

bool SameText(const WtfAbi::String& left, const WtfAbi::String& right) {
    const auto a = View(left);
    const auto b = View(right);
    return a.length == b.length && (!a.length || _ZN3WTF5equalEPKNS_10StringImplES2_(left.impl, right.impl));
}

std::int64_t WholeMilliseconds(double value) {
    constexpr double limit = 0x1p63;
    return value >= -limit && value < limit ? static_cast<std::int64_t>(value) : std::numeric_limits<std::int64_t>::min();
}

Cookie ReadBack(const Cookie& stored, CookieText text) {
    Cookie cookie;
    cookie.name = MakeText(Units(View(stored.name)), text);
    cookie.value = MakeText(Units(View(stored.value)), text);
    cookie.domain = MakeText(LowercaseUnits(View(stored.domain)), text);
    cookie.path = MakeText(Units(View(stored.path)), text);
    if (!stored.session) cookie.expires = stored.expires;
    cookie.httpOnly = stored.httpOnly;
    cookie.secure = stored.secure;
    cookie.session = stored.session;
    return cookie;
}

std::u16string RegistrableDomainForSearch(const StringView& host) {
    const auto units = Units(host);
    const WtfAbi::String hostString = MakeText(units, CookieText::Wide);
    if (units.find(u'.') == std::u16string::npos || _ZN3WTF3URL15hostIsIPAddressENS_10StringViewE(host)) return {};
    const auto domain = _ZN7WebCore28topPrivatelyControlledDomainERKN3WTF6StringE(&hostString);
    return domain.impl && domain.impl->length ? Units(View(domain)) : units;
}

bool DomainMatches(std::u16string_view cookieDomain, std::u16string_view host) {
    const auto index = host.find(cookieDomain);
    if (index != std::u16string_view::npos && index + cookieDomain.size() == host.size() && (!index || host[index] == u'.')) return true;
    return cookieDomain.starts_with(u'.') && cookieDomain.find(host) == 1;
}

bool PathMatchesRequest(std::u16string_view cookiePath, std::u16string_view requestPath) {
    if (!requestPath.starts_with(cookiePath)) return false;
    return cookiePath.size() == requestPath.size() || cookiePath.ends_with(u'/') || requestPath[cookiePath.size()] == u'/';
}

struct SessionJars {
    std::mutex mutex;
    std::unordered_map<const void*, SessionCookieJar> jars;
};

SessionJars& Sessions() {
    static SessionJars sessions;
    return sessions;
}

const void* CheckedSession(const void* session) {
    if (!session) throw std::invalid_argument("NetworkStorageSession requires a session");
    return session;
}

}  // namespace

StringView View(const WtfAbi::String& string) {
    return string.impl ? WtfAbi::ViewOf(string.impl) : StringView{nullptr, 0, true};
}

bool HostMatchesDomain(const StringView& domain, const StringView& host) {
    if (!domain.length || !host.length) return false;
    if (Unit(domain, 0) != '.') return EqualIgnoringAsciiCase(domain, host);
    if (domain.length == 1) return false;
    const auto suffix = Slice(domain, 1);
    if (EqualIgnoringAsciiCase(suffix, host)) return true;
    if (host.length <= domain.length) return false;
    const auto start = host.length - suffix.length;
    return Unit(host, start - 1) == '.' && EqualIgnoringAsciiCase(Slice(host, start), suffix);
}

bool PathMatches(const StringView& cookiePath, const StringView& requestPath) {
    if (!cookiePath.length) return true;
    if (cookiePath.length > requestPath.length) return false;
    for (unsigned i = 0; i < cookiePath.length; ++i) {
        if (Unit(cookiePath, i) != Unit(requestPath, i)) return false;
    }
    if (Unit(cookiePath, cookiePath.length - 1) == '/') return true;
    if (cookiePath.length == requestPath.length) return true;
    return Unit(requestPath, cookiePath.length) == '/';
}

bool IsExpired(const Cookie& cookie, double now) {
    return cookie.expires.has && now > cookie.expires.value;
}

SessionCookieJar& SessionCookies(const void* session) {
    auto& sessions = Sessions();
    std::lock_guard lock(sessions.mutex);
    return sessions.jars.try_emplace(CheckedSession(session)).first->second;
}

SessionCookieJar& CreateSessionCookies(const void* session) {
    ForgetSessionCookies(session);
    return SessionCookies(session);
}

void ForgetSessionCookies(const void* session) {
    auto& sessions = Sessions();
    std::lock_guard lock(sessions.mutex);
    sessions.jars.erase(CheckedSession(session));
}

void SessionCookieJar::setCookie(const Cookie& cookie) {
    constexpr double millisecondsPerSecond = 1000;
    const double expires = cookie.expires.has ? cookie.expires.value : 0;
    if (!cookie.session && expires / millisecondsPerSecond <= _ZN3WTF13MonotonicTime3nowEv().m_value) {
        deleteCookie(cookie.name, cookie.domain, cookie.path);
        return;
    }
    Cookie stored;
    stored.name = cookie.name;
    stored.value = cookie.value;
    stored.domain = cookie.domain;
    stored.path = cookie.path;
    if (!cookie.session) stored.expires = {static_cast<double>(WholeMilliseconds(expires)), true};
    stored.httpOnly = cookie.httpOnly;
    stored.secure = cookie.secure;
    stored.session = cookie.session;
    std::lock_guard<std::mutex> lock(m_mutex);
    std::erase_if(m_cookies, [&](const Cookie& other) {
        return SameText(other.name, stored.name) && SameText(other.domain, stored.domain) && SameText(other.path, stored.path);
    });
    m_cookies.push_back(std::move(stored));
}

void SessionCookieJar::deleteCookie(const WtfAbi::String& name, const WtfAbi::String& domain, const WtfAbi::String& path) {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::erase_if(m_cookies, [&](const Cookie& stored) {
        return SameText(stored.name, name) && SameText(stored.domain, domain) && (!View(path).length || SameText(stored.path, path));
    });
}

void SessionCookieJar::deleteCookiesOfDomain(const WtfAbi::String& domain, bool includeHTTPOnly) {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::erase_if(m_cookies, [&](const Cookie& stored) {
        return SameText(stored.domain, domain) && (includeHTTPOnly || !stored.httpOnly);
    });
}

CookieVector SessionCookieJar::storedCookies(CookieText text) const {
    CookieVector cookies;
    std::lock_guard<std::mutex> lock(m_mutex);
    for (const auto& stored : m_cookies) cookies.append(ReadBack(stored, text));
    return cookies;
}

std::vector<WtfAbi::String> SessionCookieJar::domains() const {
    std::vector<WtfAbi::String> domains;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (const auto& stored : m_cookies) domains.push_back(MakeText(Units(View(stored.domain)), CookieText::Wide));
    }
    std::sort(domains.begin(), domains.end(), [](const auto& left, const auto& right) { return _ZN3WTF16codePointCompareERKNS_6StringES2_(left, right) < 0; });
    domains.erase(std::unique(domains.begin(), domains.end(), SameText), domains.end());
    return domains;
}

bool SessionCookieJar::canAcceptCookieFromScript(const Cookie& cookie, const WtfAbi::URL& url) const {
    if (_ZN7WebCore14isPublicSuffixERKN3WTF6StringE(&cookie.domain) || cookie.httpOnly) return false;
    if ((url.bits & 1U) == 0 || !DomainMatches(Units(View(cookie.domain)), LowercaseUnits(_ZNK3WTF3URL4hostEv(&url)))) return false;
    std::lock_guard<std::mutex> lock(m_mutex);
    return std::none_of(m_cookies.begin(), m_cookies.end(), [&](const Cookie& stored) {
        return stored.httpOnly && SameText(stored.name, cookie.name) && SameText(stored.domain, cookie.domain) && SameText(stored.path, cookie.path);
    });
}

std::optional<CookieVector> SessionCookieJar::searchCookies(const WtfAbi::URL& url, bool includeHTTPOnly, bool includeSecure) const {
    constexpr std::size_t maximumCookiesPerDomain = 80;
    const StringView hostView = _ZNK3WTF3URL4hostEv(&url);
    if (!hostView.length) return std::nullopt;
    const auto host = LowercaseUnits(hostView);
    auto path = Units(_ZNK3WTF3URL4pathEv(&url));
    if (path.empty()) path = u"/";
    const auto registrableDomain = RegistrableDomainForSearch(hostView);
    const double now = static_cast<double>(WholeMilliseconds(NowMilliseconds()));
    std::vector<const Cookie*> found;
    std::lock_guard<std::mutex> lock(m_mutex);
    for (const auto& cookie : m_cookies) {
        if (!cookie.session && cookie.expires.has && cookie.expires.value < now) continue;
        if ((cookie.httpOnly && !includeHTTPOnly) || (cookie.secure && !includeSecure)) continue;
        const auto domain = Units(View(cookie.domain));
        if (domain != host && (registrableDomain.empty() || !domain.ends_with(u'.' + registrableDomain))) continue;
        if (!DomainMatches(LowercaseUnits(View(cookie.domain)), host) || !PathMatchesRequest(Units(View(cookie.path)), path)) continue;
        found.push_back(&cookie);
    }
    std::stable_sort(found.begin(), found.end(), [](const Cookie* left, const Cookie* right) { return View(left->path).length > View(right->path).length; });
    if (found.size() > maximumCookiesPerDomain + 1) found.resize(maximumCookiesPerDomain + 1);
    CookieVector cookies;
    for (const auto* cookie : found) cookies.append(ReadBack(*cookie, CookieText::Wide));
    return cookies;
}

void SessionCookieJar::addCookie(const Cookie& cookie, const WtfAbi::URL& url) {
    const StringView name = View(cookie.name);
    if (!name.length) return;
    if (!HostMatchesDomain(View(cookie.domain), _ZNK3WTF3URL4hostEv(&url))) return;
    const bool secureOrigin = SecureRequest(url);
    if (cookie.secure && !secureOrigin) return;
    const double now = NowMilliseconds();
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto existing = std::find_if(m_cookies.begin(), m_cookies.end(),
        [&](const Cookie& stored) { return KeyEqual(stored, cookie); });
    if (existing != m_cookies.end() && existing->secure && !secureOrigin) return;
    if (IsExpired(cookie, now)) {
        if (existing != m_cookies.end()) m_cookies.erase(existing);
        return;
    }
    auto stored = cookie;
    stored.commentURL = {};
    if (existing != m_cookies.end()) {
        *existing = std::move(stored);
    } else {
        m_cookies.push_back(std::move(stored));
    }
}

void SessionCookieJar::deleteAllCookies() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_cookies.clear();
}

void SessionCookieJar::deleteSessionCookies() {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::erase_if(m_cookies, [](const Cookie& stored) { return stored.session; });
}

CookieVector SessionCookieJar::cookiesForURL(const WtfAbi::URL& url) const {
    const StringView host = _ZNK3WTF3URL4hostEv(&url);
    CookieVector cookies;
    if (!host.length) return cookies;
    StringView requestPath = _ZNK3WTF3URL4pathEv(&url);
    if (!requestPath.length) requestPath = StringView{"/", 1, true};
    const bool secure = SecureRequest(url);
    const double now = NowMilliseconds();
    std::lock_guard<std::mutex> lock(m_mutex);
    for (const auto& cookie : m_cookies) {
        if (IsExpired(cookie, now)) continue;
        if (cookie.secure && !secure) continue;
        if (!HostMatchesDomain(View(cookie.domain), host)) continue;
        if (!PathMatches(View(cookie.path), requestPath)) continue;
        cookies.append(cookie);
    }
    return cookies;
}

CookieVector SessionCookieJar::allCookies() const {
    const double now = NowMilliseconds();
    std::lock_guard<std::mutex> lock(m_mutex);
    CookieVector cookies;
    for (const auto& cookie : m_cookies) {
        if (IsExpired(cookie, now)) continue;
        cookies.append(cookie);
    }
    return cookies;
}

}  // namespace NKWebKit::WebCoreAbi
