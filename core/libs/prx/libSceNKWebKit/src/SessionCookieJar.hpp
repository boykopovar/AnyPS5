#pragma once

#include "prx/libSceNKWebKit/src/CookieAbi.hpp"

#include <mutex>
#include <optional>
#include <vector>

namespace NKWebKit::WebCoreAbi {

enum class CookieText { Wide, NarrowIfASCII };

class SessionCookieJar {
public:
    void setCookie(const Cookie& cookie);
    void addCookie(const Cookie& cookie, const WtfAbi::URL& url);
    void deleteCookie(const WtfAbi::String& name, const WtfAbi::String& domain, const WtfAbi::String& path);
    void deleteCookiesOfDomain(const WtfAbi::String& domain, bool includeHTTPOnly);
    void deleteAllCookies();
    void deleteSessionCookies();
    CookieVector cookiesForURL(const WtfAbi::URL& url) const;
    CookieVector allCookies() const;
    CookieVector storedCookies(CookieText text) const;
    std::vector<WtfAbi::String> domains() const;
    bool canAcceptCookieFromScript(const Cookie& cookie, const WtfAbi::URL& url) const;
    std::optional<CookieVector> searchCookies(const WtfAbi::URL& url, bool includeHTTPOnly, bool includeSecure) const;

private:
    mutable std::mutex m_mutex;
    std::vector<Cookie> m_cookies;
};

SessionCookieJar& SessionCookies(const void* session);
SessionCookieJar& CreateSessionCookies(const void* session);
void ForgetSessionCookies(const void* session);

WtfAbi::StringView View(const WtfAbi::String& string);
bool HostMatchesDomain(const WtfAbi::StringView& domain, const WtfAbi::StringView& host);
bool PathMatches(const WtfAbi::StringView& cookiePath, const WtfAbi::StringView& requestPath);
bool IsExpired(const Cookie& cookie, double now);

}  // namespace NKWebKit::WebCoreAbi
