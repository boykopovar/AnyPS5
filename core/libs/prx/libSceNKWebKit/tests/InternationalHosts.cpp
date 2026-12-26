#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"

#include <cstdio>
#include <cstdlib>
#include <source_location>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "international host check failed at line %u\n", location.line());
    std::abort();
}

void CheckString(const void* string, const char* expected, std::source_location location = std::source_location::current()) {
    Require(string != nullptr && WKStringIsEqualToUTF8CString(string, expected), location);
    WKRelease(string);
}

void CheckHost(const char* text, const char* expected, std::source_location location = std::source_location::current()) {
    const auto* url = WKURLCreateWithUTF8CString(text);
    CheckString(WKURLCopyHostName(url), expected, location);
    WKRelease(url);
}

void CheckRequest(const char* text, const char* expected, std::source_location location = std::source_location::current()) {
    const auto* url = WKURLCreateWithUTF8CString(text);
    const auto* request = WKURLRequestCreateWithWKURL(url);
    Require(request != nullptr, location);
    const auto* kept = WKURLRequestCopyURL(request);
    CheckString(WKURLCopyString(kept), expected, location);
    WKRelease(kept);
    WKRelease(request);
    WKRelease(url);
}

bool Equal(const char* first, const char* second) {
    const auto* left = WKURLCreateWithUTF8CString(first);
    const auto* right = WKURLCreateWithUTF8CString(second);
    const bool equal = WKURLIsEqual(left, right);
    WKRelease(right);
    WKRelease(left);
    return equal;
}

bool Matches(const char* patternText, const char* text) {
    const auto* string = WKStringCreateWithUTF8CString(patternText);
    const auto* pattern = WKUserContentURLPatternCreate(string);
    const auto* url = WKURLCreateWithUTF8CString(text);
    const bool matches = WKUserContentURLPatternMatchesURL(pattern, url);
    WKRelease(url);
    WKRelease(pattern);
    WKRelease(string);
    return matches;
}

}

int main() {
    CheckHost("https://m\xC3\xBCnchen.de/a", "xn--mnchen-3ya.de");
    CheckHost("https://M\xC3\x9CNCHEN.de/a", "xn--mnchen-3ya.de");
    CheckHost("https://fa\xC3\x9F.de/", "xn--fa-hia.de");
    CheckHost("https://m%C3%BCnchen.de/", "xn--mnchen-3ya.de");
    CheckHost("https://\xEF\xBC\xA1\xEF\xBC\xA2.example/", "ab.example");
    CheckHost("https://xn--mnchen-3ya.de/", "xn--mnchen-3ya.de");

    CheckRequest("https://m\xC3\xBCnchen.de:8080/a?b#c", "https://xn--mnchen-3ya.de:8080/a?b#c");
    CheckRequest("http://\xE4\xBE\x8B\xE3\x81\x88.\xE3\x83\x86\xE3\x82\xB9\xE3\x83\x88/", "http://xn--r8jz45g.xn--zckzah/");
    CheckRequest("https://a\xE2\x80\x8C" "b.de/", "https://a\xE2\x80\x8C" "b.de/");

    Require(Equal("https://m\xC3\xBCnchen.de/", "https://xn--mnchen-3ya.de/"));
    Require(!Equal("https://m\xC3\xBCnchen.de/", "https://munchen.de/"));

    Require(Matches("http://xn--mnchen-3ya.de/*", "http://m\xC3\xBCnchen.de/x"));
    Require(Matches("http://*.xn--mnchen-3ya.de/*", "http://www.m\xC3\xBCnchen.de/x"));
    Require(!Matches("http://munchen.de/*", "http://m\xC3\xBCnchen.de/x"));
    return 0;
}
