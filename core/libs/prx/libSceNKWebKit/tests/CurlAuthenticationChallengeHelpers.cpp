#include "prx/libSceNKWebKit/include/CurlAuthenticationChallengeExports.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

using namespace NKWebKit::WebCoreAbi;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::URL;

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "AuthenticationChallenge curl helper check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

struct TestUrl {
    StringImpl impl;
    URL url;
};

TestUrl Make8(const char* text, unsigned schemeEnd, bool valid) {
    const unsigned length = static_cast<unsigned>(std::strlen(text));
    TestUrl result{StringImpl{2, length, text, 4}, URL{}};
    result.url.bits = (schemeEnd << 6) | (valid ? 1u : 0u);
    return result;
}

CurlProtectionSpaceServerType Server(const URL& url, bool proxy) {
    return _ZN7WebCore23AuthenticationChallenge32protectionSpaceServerTypeFromURIERKN3WTF3URLEb(nullptr, &url, proxy);
}

void ServerTypes() {
    auto https = Make8("HTTPS://example.com/", 5, true);
    https.url.impl = &https.impl;
    Require(Server(https.url, false) == CurlProtectionSpaceServerHTTPS);
    Require(Server(https.url, true) == CurlProtectionSpaceProxyHTTPS);
    auto http = Make8("http://example.com/", 4, true);
    http.url.impl = &http.impl;
    Require(Server(http.url, false) == CurlProtectionSpaceServerHTTP);
    Require(Server(http.url, true) == CurlProtectionSpaceProxyHTTP);
    auto ftp = Make8("fTp://example.com/", 3, true);
    ftp.url.impl = &ftp.impl;
    Require(Server(ftp.url, false) == CurlProtectionSpaceServerFTP);
    Require(Server(ftp.url, true) == CurlProtectionSpaceProxyFTP);
    auto ftps = Make8("ftps://example.com/", 4, true);
    ftps.url.impl = &ftps.impl;
    Require(Server(ftps.url, false) == CurlProtectionSpaceServerHTTP);
    Require(Server(ftps.url, true) == CurlProtectionSpaceProxyHTTP);
    auto socks = Make8("socks5://example.com/", 6, true);
    socks.url.impl = &socks.impl;
    Require(Server(socks.url, true) == CurlProtectionSpaceProxyHTTP);
    auto invalid = Make8("https://example.com/", 5, false);
    invalid.url.impl = &invalid.impl;
    Require(Server(invalid.url, false) == CurlProtectionSpaceServerHTTP);
    URL empty{};
    Require(Server(empty, true) == CurlProtectionSpaceProxyHTTP);
    auto truncated = Make8("http", 5, true);
    truncated.url.impl = &truncated.impl;
    Require(Server(truncated.url, false) == CurlProtectionSpaceServerHTTP);
    Require(Server(truncated.url, true) == CurlProtectionSpaceProxyHTTP);
    auto shortFtp = Make8("ft", 3, true);
    shortFtp.url.impl = &shortFtp.impl;
    Require(Server(shortFtp.url, false) == CurlProtectionSpaceServerHTTP);
    const char16_t wide[] = u"https:x";
    StringImpl wideImpl{2, 7, wide, 0};
    URL wideUrl{};
    wideUrl.impl = &wideImpl;
    wideUrl.bits = (5u << 6) | 1u;
    Require(Server(wideUrl, false) == CurlProtectionSpaceServerHTTPS);
    bool threw = false;
    try {
        _ZN7WebCore23AuthenticationChallenge32protectionSpaceServerTypeFromURIERKN3WTF3URLEb(nullptr, nullptr, false);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

CurlProtectionSpaceAuthenticationScheme Scheme(std::int64_t value) {
    return _ZN7WebCore23AuthenticationChallenge32authenticationSchemeFromCurlAuthEl(nullptr, value);
}

void Schemes() {
    Require(Scheme(0) == CurlProtectionSpaceAuthenticationSchemeUnknown);
    Require(Scheme(1L << 0) == CurlProtectionSpaceAuthenticationSchemeHTTPBasic);
    Require(Scheme(1L << 1) == CurlProtectionSpaceAuthenticationSchemeHTTPDigest);
    Require(Scheme(1L << 2) == CurlProtectionSpaceAuthenticationSchemeNegotiate);
    Require(Scheme(1L << 3) == CurlProtectionSpaceAuthenticationSchemeNTLM);
    Require(Scheme((1L << 0) | (1L << 1)) == CurlProtectionSpaceAuthenticationSchemeHTTPDigest);
    Require(Scheme((1L << 1) | (1L << 2)) == CurlProtectionSpaceAuthenticationSchemeNegotiate);
    Require(Scheme(-1L) == CurlProtectionSpaceAuthenticationSchemeNTLM);
    Require(Scheme(1L << 4) == CurlProtectionSpaceAuthenticationSchemeUnknown);
    Require(Scheme(std::int64_t{1} << 31) == CurlProtectionSpaceAuthenticationSchemeUnknown);
    Require(Scheme(std::int64_t{1} << 32) == CurlProtectionSpaceAuthenticationSchemeUnknown);
    Require(Scheme((std::int64_t{1} << 40) | (1L << 1)) == CurlProtectionSpaceAuthenticationSchemeHTTPDigest);
    Require(Scheme(INT64_MIN | (1L << 0)) == CurlProtectionSpaceAuthenticationSchemeHTTPBasic);
}

}

int main() {
    ServerTypes();
    Schemes();
    return 0;
}
