#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceJsc/include/Api.hpp"
#include "prx/libSceNKWebKit/src/NavigationData.hpp"
#include "prx/libSceNKWebKit/src/BackForwardList.hpp"
#include "prx/libSceNKWebKit/src/BundleBackForwardList.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/ProtectionSpace.hpp"
#include "prx/libSceNKWebKit/src/FrameHandle.hpp"
#include "prx/libSceNKWebKit/src/OpenPanelParameters.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/src/RenderTree.hpp"
#include "prx/libSceNKWebKit/tests/ThreadRunLoop.hpp"
#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <thread>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using WKPoint = NKWebKit::PointValue;
using WKSize = NKWebKit::SizeValue;
using WKRect = NKWebKit::RectValue;

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "libSceNKWebKit Base check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static void TestTypeIDs() {
    Require(WKArrayGetTypeID() == 1);
    Require(WKDataGetTypeID() == 8);
    Require(WKDictionaryGetTypeID() == 9);
    Require(WKErrorGetTypeID() == 10);
    Require(WKSecurityOriginGetTypeID() == 18);
    Require(WKStringGetTypeID() == 21);
    Require(WKURLGetTypeID() == 22);
    Require(WKURLRequestGetTypeID() == 23);
    Require(WKURLResponseGetTypeID() == 24);
    Require(WKUserContentURLPatternGetTypeID() == 25);
    Require(WKBooleanGetTypeID() == 30);
    Require(WKDoubleGetTypeID() == 31);
    Require(WKUInt64GetTypeID() == 32);
    Require(WKPointGetTypeID() == 34);
    Require(WKSizeGetTypeID() == 35);
    Require(WKRectGetTypeID() == 36);
    Require(WKCertificateInfoGetTypeID() == 4);
    Require(WKPageGetTypeID() == 82);
    Require(WKPreferencesGetTypeID() == 88);
    Require(WKWindowFeaturesGetTypeID() == 111);
    Require(WKBundleGetTypeID() == 113);
    Require(WKBundleInspectorGetTypeID() == 120);
    Require(WKBundleNavigationActionGetTypeID() == 121);
    Require(WKBundlePageGetTypeID() == 123);
    Require(WKApplicationCacheManagerGetTypeID() == 0);
    Require(WKBundleBackForwardListGetTypeID() == 0);
    Require(WKBundleBackForwardListItemGetTypeID() == 0);
    Require(WKContextMenuItemGetTypeID() == 0);
    Require(WKUserContentExtensionStoreGetTypeID() == 0);
    Require(WKAXObjectGetTypeID() == 132);
    Require(WKRenderLayerGetTypeID() == static_cast<std::uint32_t>(NKWebKit::ObjectType::RenderLayer));
    Require(WKRenderObjectGetTypeID() == static_cast<std::uint32_t>(NKWebKit::ObjectType::RenderObject));
    Require(WKSessionStateGetTypeID() == 19);
    Require(WKSerializedScriptValueGetTypeID() == 20);
    Require(WKContextGetTypeID() == 85);
}

struct RetainedWhileDeleted final : NKWebKit::ObjectOf<NKWebKit::ObjectType::Data> {
    explicit RetainedWhileDeleted(int& deletions) : deletions(deletions) {}

    ~RetainedWhileDeleted() override {
        Require(++deletions == 1);
        WKRelease(WKRetain(this));
    }

    int& deletions;
};

static void TestRetainWhileDeleted() {
    int deletions = 0;
    WKRelease(new RetainedWhileDeleted(deletions));
    Require(deletions == 1);
}

static void TestRetainRelease() {
    auto* s = WKStringCreateWithUTF8CString("hello");
    Require(WKGetTypeID(s) == WKStringGetTypeID());
    auto* retained = WKRetain(s);
    Require(retained == s);
    WKRelease(retained);
    WKRelease(s);

    bool caught = false;
    try {
        WKRetain(nullptr);
    } catch (const std::invalid_argument&) {
        caught = true;
    }
    Require(caught);
}

static void TestStrings() {
    auto* s = WKStringCreateWithUTF8CString("Hello, World!");
    Require(!WKStringIsEmpty(s));
    Require(WKStringGetLength(s) == 13);
    Require(WKStringGetMaximumUTF8CStringSize(s) == 13 * 3 + 1);

    unsigned short chars[16];
    std::size_t copied = WKStringGetCharacters(s, chars, 5);
    Require(copied == 5);
    Require(chars[0] == 'H' && chars[1] == 'e' && chars[2] == 'l' && chars[3] == 'l' && chars[4] == 'o');

    char buf[32];
    std::size_t written = WKStringGetUTF8CString(s, buf, sizeof(buf));
    Require(written == 14);
    Require(std::strcmp(buf, "Hello, World!") == 0);

    char smallBuf[6];
    std::size_t truncated = WKStringGetUTF8CString(s, smallBuf, sizeof(smallBuf));
    Require(truncated == 6);
    Require(std::strcmp(smallBuf, "Hello") == 0);

    Require(WKStringGetUTF8CString(s, buf, 0) == 0);

    struct SurrogateCase {
        std::u16string text;
        std::size_t strict;
        std::size_t lenient;
        unsigned char bytes[5];
    };
    for (const SurrogateCase& item : {
             SurrogateCase{{u'a', char16_t{0xD83D}}, 0, 0, {}},
             SurrogateCase{{char16_t{0xD83D}}, 0, 0, {}},
             SurrogateCase{{char16_t{0xD83D}, u'a'}, 0, 5, {0xEF, 0xBF, 0xBD, 0x61, 0x00}},
             SurrogateCase{{u'a', char16_t{0xDC00}}, 0, 5, {0x61, 0xEF, 0xBF, 0xBD, 0x00}},
             SurrogateCase{{char16_t{0xDC00}}, 0, 4, {0xEF, 0xBF, 0xBD, 0x00, 0x00}},
             SurrogateCase{{char16_t{0xD83D}, char16_t{0xDE00}}, 5, 5, {0xF0, 0x9F, 0x98, 0x80, 0x00}},
         }) {
        auto owner = NKWebKit::Make<NKWebKit::String>(item.text);
        const void* reference = NKWebKit::ToRef(owner);
        char utf8[16];
        Require(WKStringGetUTF8CString(reference, utf8, sizeof(utf8)) == item.strict);
        if (item.strict) Require(std::memcmp(utf8, item.bytes, item.strict) == 0);
        std::memset(utf8, 0x7F, sizeof(utf8));
        Require(WKStringGetUTF8CStringNonStrict(reference, utf8, sizeof(utf8)) == item.lenient);
        if (item.lenient) Require(std::memcmp(utf8, item.bytes, item.lenient) == 0);
        WKRelease(reference);
    }

    auto* s2 = WKStringCreateWithUTF8CString("hello, world!");
    Require(!WKStringIsEqual(s, s2));
    Require(WKStringIsEqualToUTF8CString(s, "Hello, World!"));
    Require(!WKStringIsEqualToUTF8CString(s, "hello, world!"));
    Require(WKStringIsEqualToUTF8CStringIgnoringCase(s, "hello, world!"));

    auto* emptyStr = WKStringCreateWithUTF8CString("");
    Require(WKStringIsEmpty(emptyStr));
    Require(WKStringGetLength(emptyStr) == 0);
    Require(WKStringGetMaximumUTF8CStringSize(emptyStr) == 1);
    buf[0] = 'X';
    Require(WKStringGetUTF8CString(emptyStr, buf, sizeof(buf)) == 1);
    Require(buf[0] == '\0');

    auto* nullStr = WKStringCreateWithUTF8CString(nullptr);
    Require(WKStringIsEmpty(nullStr));
    Require(WKStringGetLength(nullStr) == 0);

    auto* jsStr = WKStringCopyJSString(s);
    Require(jsStr != nullptr);
    Require(JSStringGetLength_nid_postfix(jsStr) == 13);
    auto* roundTrip = WKStringCreateWithJSString(jsStr);
    Require(WKStringIsEqual(s, roundTrip));
    JSStringRelease_nid_postfix(jsStr);
    WKRelease(roundTrip);

    auto* emptyJs = WKStringCopyJSString(nullStr);
    Require(emptyJs != nullptr);
    Require(JSStringGetLength_nid_postfix(emptyJs) == 0);
    JSStringRelease_nid_postfix(emptyJs);
    auto* invalidUtf8 = WKStringCreateWithUTF8CString("\xC3\x28");
    Require(WKStringIsEmpty(invalidUtf8));
    auto* invalidJs = WKStringCopyJSString(invalidUtf8);
    Require(invalidJs != nullptr);
    JSStringRelease_nid_postfix(invalidJs);
    WKRelease(invalidUtf8);
    auto* fromNullJs = WKStringCreateWithJSString(nullptr);
    Require(WKStringIsEmpty(fromNullJs));
    Require(WKStringCopyJSString(fromNullJs) == nullptr);
    WKRelease(fromNullJs);
    auto* nullJs = JSStringCreateWithUTF8CString_nid_postfix(nullptr);
    auto* fromNullJsString = WKStringCreateWithJSString(nullJs);
    auto* fromNullJsCopy = WKStringCopyJSString(fromNullJsString);
    Require(fromNullJsCopy != nullptr);
    JSStringRelease_nid_postfix(fromNullJsCopy);
    WKRelease(fromNullJsString);
    JSStringRelease_nid_postfix(nullJs);

    WKRelease(s);
    WKRelease(s2);
    WKRelease(emptyStr);
    WKRelease(nullStr);
}

static void TestURL() {
    auto* u = WKURLCreateWithUTF8CString("https://example.com/test?a=1#frag");
    Require(WKGetTypeID(u) == WKURLGetTypeID());
    auto* str = WKURLCopyString(u);
    Require(WKStringIsEqualToUTF8CString(str, "https://example.com/test?a=1#frag"));
    WKRelease(str);

    auto* scheme = WKURLCopyScheme(u);
    Require(WKStringIsEqualToUTF8CString(scheme, "https"));
    WKRelease(scheme);

    auto* host = WKURLCopyHostName(u);
    Require(WKStringIsEqualToUTF8CString(host, "example.com"));
    WKRelease(host);

    auto* path = WKURLCopyPath(u);
    Require(WKStringIsEqualToUTF8CString(path, "/test"));
    WKRelease(path);

    auto* lastComp = WKURLCopyLastPathComponent(u);
    Require(WKStringIsEqualToUTF8CString(lastComp, "test"));
    WKRelease(lastComp);

    auto* same = WKURLCreateWithUTF8CString("https://example.com/test?a=1#frag");
    auto* diff = WKURLCreateWithUTF8CString("https://example.com/other");
    Require(WKURLIsEqual(u, u));
    Require(WKURLIsEqual(u, same));
    Require(!WKURLIsEqual(u, diff));
    Require(!WKURLIsEqual(u, nullptr));
    Require(WKURLIsEqual(nullptr, nullptr));
    WKRelease(same);
    WKRelease(diff);

    auto* fileUrl = WKURLCreateWithUTF8CString("file:///path/to/folder/file.tar.gz");
    auto* fileScheme = WKURLCopyScheme(fileUrl);
    Require(WKStringIsEqualToUTF8CString(fileScheme, "file"));
    WKRelease(fileScheme);
    auto* fileHost = WKURLCopyHostName(fileUrl);
    Require(WKStringIsEqualToUTF8CString(fileHost, ""));
    WKRelease(fileHost);
    auto* filePath = WKURLCopyPath(fileUrl);
    Require(WKStringIsEqualToUTF8CString(filePath, "/path/to/folder/file.tar.gz"));
    WKRelease(filePath);
    auto* fileLast = WKURLCopyLastPathComponent(fileUrl);
    Require(WKStringIsEqualToUTF8CString(fileLast, "file.tar.gz"));
    WKRelease(fileLast);
    WKRelease(fileUrl);

    auto* authUrl = WKURLCreateWithUTF8CString("http://user:secret@sub.domain.org:8080/dir/subdir/");
    auto* authHost = WKURLCopyHostName(authUrl);
    Require(WKStringIsEqualToUTF8CString(authHost, "sub.domain.org"));
    WKRelease(authHost);
    auto* authPath = WKURLCopyPath(authUrl);
    Require(WKStringIsEqualToUTF8CString(authPath, "/dir/subdir/"));
    WKRelease(authPath);
    auto* authLast = WKURLCopyLastPathComponent(authUrl);
    Require(WKStringIsEqualToUTF8CString(authLast, "subdir"));
    WKRelease(authLast);
    WKRelease(authUrl);

    auto* ipv6Url = WKURLCreateWithUTF8CString("http://[2001:db8::1]:9000/api");
    auto* ipv6Host = WKURLCopyHostName(ipv6Url);
    Require(WKStringIsEqualToUTF8CString(ipv6Host, "[2001:db8::1]"));
    WKRelease(ipv6Host);
    WKRelease(ipv6Url);

    auto* aboutUrl = WKURLCreateWithUTF8CString("about:blank");
    auto* aboutScheme = WKURLCopyScheme(aboutUrl);
    Require(WKStringIsEqualToUTF8CString(aboutScheme, "about"));
    WKRelease(aboutScheme);
    auto* aboutPath = WKURLCopyPath(aboutUrl);
    Require(WKStringIsEqualToUTF8CString(aboutPath, "blank"));
    WKRelease(aboutPath);
    auto* aboutLast = WKURLCopyLastPathComponent(aboutUrl);
    Require(WKStringIsEqualToUTF8CString(aboutLast, "about:blank"));
    WKRelease(aboutLast);
    WKRelease(aboutUrl);

    struct ParsedCase {
        const char* url;
        const char* scheme;
        const char* host;
        const char* path;
        const char* last;
    };
    for (const ParsedCase& item : {
             ParsedCase{"https://example.com/a/../b/./c", "https", "example.com", "/b/c", "c"},
             ParsedCase{"https://example.com/a b/x y", "https", "example.com", "/a%20b/x%20y", "x%20y"},
             ParsedCase{"HTTP://EXAMPLE.com:80/x", "http", "example.com", "/x", "x"},
             ParsedCase{"http:/a/b", "http", "a", "/b", "b"},
             ParsedCase{"custom://Host.Example/a", "custom", "Host.Example", "/a", "a"},
             ParsedCase{"blob:https://example.com/2f3c", "blob", "", "https://example.com/2f3c", "2f3c"},
             ParsedCase{"data:text/plain,http://example.com/x", "data", "", "text/plain,http://example.com/x", "x"},
             ParsedCase{"mailto:someone@example.com?subject=http://x/y", "mailto", "", "someone@example.com", nullptr},
             ParsedCase{"http://example.com:80x/y", "", "", "", ""},
             ParsedCase{"not a url", "", "", "", ""},
         }) {
        auto* parsedUrl = WKURLCreateWithUTF8CString(item.url);
        auto* parsedText = WKURLCopyString(parsedUrl);
        Require(WKStringIsEqualToUTF8CString(parsedText, item.url));
        WKRelease(parsedText);
        auto* parsedScheme = WKURLCopyScheme(parsedUrl);
        Require(WKStringIsEqualToUTF8CString(parsedScheme, item.scheme));
        WKRelease(parsedScheme);
        auto* parsedHost = WKURLCopyHostName(parsedUrl);
        Require(WKStringIsEqualToUTF8CString(parsedHost, item.host));
        WKRelease(parsedHost);
        auto* parsedPath = WKURLCopyPath(parsedUrl);
        Require(WKStringIsEqualToUTF8CString(parsedPath, item.path));
        WKRelease(parsedPath);
        auto* parsedLast = WKURLCopyLastPathComponent(parsedUrl);
        Require(!item.last || WKStringIsEqualToUTF8CString(parsedLast, item.last));
        WKRelease(parsedLast);
        WKRelease(parsedUrl);
    }
    struct EqualCase {
        const char* first;
        const char* second;
        bool equal;
    };
    for (const EqualCase& item : {
             EqualCase{"https://example.com:443/a", "https://example.com/a", true},
             EqualCase{"HTTPS://EXAMPLE.com/a", "https://example.com/a", true},
             EqualCase{"https://example.com/a/../b", "https://example.com/b", true},
             EqualCase{"https://example.com/a b", "https://example.com/a%20b", true},
             EqualCase{"https://example.com:8443/a", "https://example.com/a", false},
             EqualCase{"http://example.com:80x/", "http://example.com:80x/", true},
             EqualCase{"http://example.com:80x/", "http://example.com:80y/", false},
         }) {
        auto* firstUrl = WKURLCreateWithUTF8CString(item.first);
        auto* secondUrl = WKURLCreateWithUTF8CString(item.second);
        Require(WKURLIsEqual(firstUrl, secondUrl) == item.equal);
        WKRelease(secondUrl);
        WKRelease(firstUrl);
    }
    struct ResolveCase {
        const char* base;
        const char* relative;
        const char* expected;
    };
    for (const ResolveCase& item : {
             ResolveCase{"https://example.com/dir/page.html", "a b.html", "https://example.com/dir/a%20b.html"},
             ResolveCase{"https://example.com/dir/page.html", "../x/./y", "https://example.com/x/y"},
             ResolveCase{"https://example.com/dir/page.html", "//other.example:443/z", "https://other.example/z"},
             ResolveCase{"https://example.com/dir/page.html?q#frag", "", "https://example.com/dir/page.html?q"},
             ResolveCase{"https://example.com/dir/page.html?q#frag", nullptr, "https://example.com/dir/page.html?q"},
             ResolveCase{"https://example.com/dir/", "blob:https://example.com/2f3c", "blob:https://example.com/2f3c"},
         }) {
        auto* baseUrl = WKURLCreateWithUTF8CString(item.base);
        auto* resolvedUrl = WKURLCreateWithBaseURL(baseUrl, item.relative);
        auto* resolvedText = WKURLCopyString(resolvedUrl);
        Require(WKStringIsEqualToUTF8CString(resolvedText, item.expected));
        WKRelease(resolvedText);
        WKRelease(resolvedUrl);
        WKRelease(baseUrl);
    }

    auto* rootUrl = WKURLCreateWithUTF8CString("https://example.com/");
    auto* rootPath = WKURLCopyPath(rootUrl);
    Require(WKStringIsEqualToUTF8CString(rootPath, "/"));
    WKRelease(rootPath);
    auto* rootLast = WKURLCopyLastPathComponent(rootUrl);
    Require(WKStringIsEqualToUTF8CString(rootLast, ""));
    WKRelease(rootLast);
    WKRelease(rootUrl);

    auto* base = WKURLCreateWithUTF8CString("https://example.com/dir/page.html");
    auto* r1 = WKURLCreateWithBaseURL(base, "other.html");
    auto* s1 = WKURLCopyString(r1);
    Require(WKStringIsEqualToUTF8CString(s1, "https://example.com/dir/other.html"));
    WKRelease(s1);
    WKRelease(r1);

    auto* r2 = WKURLCreateWithBaseURL(base, "../top.html");
    auto* s2 = WKURLCopyString(r2);
    Require(WKStringIsEqualToUTF8CString(s2, "https://example.com/top.html"));
    WKRelease(s2);
    WKRelease(r2);

    auto* r3 = WKURLCreateWithBaseURL(base, "/root.html");
    auto* s3 = WKURLCopyString(r3);
    Require(WKStringIsEqualToUTF8CString(s3, "https://example.com/root.html"));
    WKRelease(s3);
    WKRelease(r3);

    auto* r4 = WKURLCreateWithBaseURL(base, "?query=1");
    auto* s4 = WKURLCopyString(r4);
    Require(WKStringIsEqualToUTF8CString(s4, "https://example.com/dir/page.html?query=1"));
    WKRelease(s4);
    WKRelease(r4);

    auto* r5 = WKURLCreateWithBaseURL(base, "#section");
    auto* s5 = WKURLCopyString(r5);
    Require(WKStringIsEqualToUTF8CString(s5, "https://example.com/dir/page.html#section"));
    WKRelease(s5);
    WKRelease(r5);

    auto* r6 = WKURLCreateWithBaseURL(base, "//cdn.example.org/lib.js");
    auto* s6 = WKURLCopyString(r6);
    Require(WKStringIsEqualToUTF8CString(s6, "https://cdn.example.org/lib.js"));
    WKRelease(s6);
    WKRelease(r6);

    auto* r7 = WKURLCreateWithBaseURL(base, "http://standalone.org/");
    auto* s7 = WKURLCopyString(r7);
    Require(WKStringIsEqualToUTF8CString(s7, "http://standalone.org/"));
    WKRelease(s7);
    WKRelease(r7);

    auto* r8 = WKURLCreateWithBaseURL(base, nullptr);
    auto* s8 = WKURLCopyString(r8);
    Require(WKStringIsEqualToUTF8CString(s8, "https://example.com/dir/page.html"));
    WKRelease(s8);
    WKRelease(r8);

    auto* r9 = WKURLCreateWithBaseURL(nullptr, "https://example.com/");
    auto* s9 = WKURLCopyString(r9);
    Require(WKStringIsEqualToUTF8CString(s9, "https://example.com/"));
    WKRelease(s9);
    WKRelease(r9);

    auto* baseOrg = WKURLCreateWithUTF8CString("https://example.org/dir/page");
    auto* rDotDot = WKURLCreateWithBaseURL(baseOrg, "/a/../b");
    auto* sDotDot = WKURLCopyString(rDotDot);
    Require(WKStringIsEqualToUTF8CString(sDotDot, "https://example.org/b"));
    WKRelease(sDotDot);
    WKRelease(rDotDot);

    auto* rDot = WKURLCreateWithBaseURL(baseOrg, "/a/./b");
    auto* sDot = WKURLCopyString(rDot);
    Require(WKStringIsEqualToUTF8CString(sDot, "https://example.org/a/b"));
    WKRelease(sDot);
    WKRelease(rDot);

    auto* rDoubleSlash = WKURLCreateWithBaseURL(baseOrg, "/a//b");
    auto* sDoubleSlash = WKURLCopyString(rDoubleSlash);
    Require(WKStringIsEqualToUTF8CString(sDoubleSlash, "https://example.org/a//b"));
    WKRelease(sDoubleSlash);
    WKRelease(rDoubleSlash);

    auto* rRelDoubleSlash = WKURLCreateWithBaseURL(baseOrg, "sub//item");
    auto* sRelDoubleSlash = WKURLCopyString(rRelDoubleSlash);
    Require(WKStringIsEqualToUTF8CString(sRelDoubleSlash, "https://example.org/dir/sub//item"));
    WKRelease(sRelDoubleSlash);
    WKRelease(rRelDoubleSlash);
    WKRelease(baseOrg);

    auto* baseFrag = WKURLCreateWithUTF8CString("https://example.org/a?q#old");
    auto* rEmpty = WKURLCreateWithBaseURL(baseFrag, "");
    auto* sEmpty = WKURLCopyString(rEmpty);
    Require(WKStringIsEqualToUTF8CString(sEmpty, "https://example.org/a?q"));
    WKRelease(sEmpty);
    WKRelease(rEmpty);
    WKRelease(baseFrag);

    auto* upperUrl = WKURLCreateWithUTF8CString("HTTP://Example.COM/a");
    auto* upperScheme = WKURLCopyScheme(upperUrl);
    Require(WKStringIsEqualToUTF8CString(upperScheme, "http"));
    WKRelease(upperScheme);
    auto* upperHost = WKURLCopyHostName(upperUrl);
    Require(WKStringIsEqualToUTF8CString(upperHost, "example.com"));
    WKRelease(upperHost);
    auto* upperStr = WKURLCopyString(upperUrl);
    Require(WKStringIsEqualToUTF8CString(upperStr, "HTTP://Example.COM/a"));
    WKRelease(upperStr);
    auto* lowerUrl = WKURLCreateWithUTF8CString("http://example.com/a");
    Require(WKURLIsEqual(upperUrl, lowerUrl));
    WKRelease(lowerUrl);
    WKRelease(upperUrl);

    auto* bslashUrl = WKURLCreateWithUTF8CString("   https://example.com/dir\\file.txt   ");
    auto* bslashPath = WKURLCopyPath(bslashUrl);
    Require(WKStringIsEqualToUTF8CString(bslashPath, "/dir/file.txt"));
    WKRelease(bslashPath);
    auto* bslashLast = WKURLCopyLastPathComponent(bslashUrl);
    Require(WKStringIsEqualToUTF8CString(bslashLast, "file.txt"));
    WKRelease(bslashLast);
    auto* bslashStr = WKURLCopyString(bslashUrl);
    Require(WKStringIsEqualToUTF8CString(bslashStr, "   https://example.com/dir\\file.txt   "));
    WKRelease(bslashStr);
    WKRelease(bslashUrl);

    WKRelease(base);
    WKRelease(u);
}

static void TestArray() {
    auto* s1 = WKStringCreateWithUTF8CString("one");
    auto* s2 = WKStringCreateWithUTF8CString("two");
    const void* items[] = { s1, s2 };
    auto* arr = WKArrayCreate(items, 2);
    Require(WKGetTypeID(arr) == WKArrayGetTypeID());
    Require(WKArrayGetSize(arr) == 2);
    Require(WKStringIsEqual(WKArrayGetItemAtIndex(arr, 0), s1));
    Require(WKStringIsEqual(WKArrayGetItemAtIndex(arr, 1), s2));

    bool rejectedNull = false;
    try {
        WKArrayCreate(nullptr, 1);
    } catch (...) {
        rejectedNull = true;
    }
    Require(rejectedNull);
    rejectedNull = false;
    try {
        WKArrayCreateAdoptingValues(nullptr, 1);
    } catch (...) {
        rejectedNull = true;
    }
    Require(rejectedNull);
    rejectedNull = false;
    try {
        WKDictionaryCreate(nullptr, nullptr, 1);
    } catch (...) {
        rejectedNull = true;
    }
    Require(rejectedNull);

    bool caught = false;
    try {
        WKArrayGetItemAtIndex(arr, 2);
    } catch (const std::out_of_range&) {
        caught = true;
    }
    Require(caught);

    auto* mutArr = WKMutableArrayCreate();
    Require(WKArrayGetSize(mutArr) == 0);
    WKArrayAppendItem(mutArr, s1);
    WKArrayAppendItem(mutArr, s2);
    Require(WKArrayGetSize(mutArr) == 2);
    WKArrayRemoveItemAtIndex(mutArr, 0);
    Require(WKArrayGetSize(mutArr) == 1);
    Require(WKStringIsEqual(WKArrayGetItemAtIndex(mutArr, 0), s2));

    auto* adoptS = WKStringCreateWithUTF8CString("adopted");
    const void* adoptItems[] = { adoptS };
    auto* adoptArr = WKArrayCreateAdoptingValues(adoptItems, 1);
    Require(WKArrayGetSize(adoptArr) == 1);

    WKRelease(adoptArr);
    WKRelease(mutArr);
    WKRelease(arr);
    WKRelease(s1);
    WKRelease(s2);
}

static void TestDictionary() {
    auto* k1 = WKStringCreateWithUTF8CString("key1");
    auto* k2 = WKStringCreateWithUTF8CString("key2");
    auto* v1 = WKStringCreateWithUTF8CString("val1");
    auto* v2 = WKStringCreateWithUTF8CString("val2");
    const void* keys[] = { k1, k2 };
    const void* vals[] = { v1, v2 };
    auto* dict = WKDictionaryCreate(keys, vals, 2);
    Require(WKGetTypeID(dict) == WKDictionaryGetTypeID());
    Require(WKDictionaryGetSize(dict) == 2);
    Require(WKStringIsEqual(WKDictionaryGetItemForKey(dict, k1), v1));
    Require(WKStringIsEqual(WKDictionaryGetItemForKey(dict, k2), v2));

    auto* nonExistent = WKStringCreateWithUTF8CString("other");
    Require(WKDictionaryGetItemForKey(dict, nonExistent) == nullptr);

    auto* allKeys = WKDictionaryCopyKeys(dict);
    Require(WKArrayGetSize(allKeys) == 2);
    WKRelease(allKeys);

    auto* k1Again = WKStringCreateWithUTF8CString("key1");
    const void* repeatedKeys[] = { k1, k2, k1Again, k2 };
    const void* repeatedVals[] = { v1, v2, v2, v1 };
    auto* repeated = WKDictionaryCreate(repeatedKeys, repeatedVals, 4);
    Require(WKDictionaryGetSize(repeated) == 2);
    Require(WKDictionaryGetItemForKey(repeated, k1) == v1);
    Require(WKDictionaryGetItemForKey(repeated, k2) == v2);
    WKRelease(repeated);
    WKRelease(k1Again);

    auto* mutDict = WKMutableDictionaryCreate();
    Require(WKDictionarySetItem(mutDict, k1, v1) == true);
    Require(WKDictionarySetItem(mutDict, k1, v2) == false);
    Require(WKDictionaryGetSize(mutDict) == 1);
    Require(WKStringIsEqual(WKDictionaryGetItemForKey(mutDict, k1), v2));

    WKRelease(mutDict);
    WKRelease(dict);
    WKRelease(nonExistent);
    WKRelease(k1);
    WKRelease(k2);
    WKRelease(v1);
    WKRelease(v2);
}

static int liveNullItemProbes = 0;

class NullItemProbe final : public NKWebKit::ObjectOf<NKWebKit::ObjectType::Null> {
public:
    NullItemProbe() { ++liveNullItemProbes; }
    ~NullItemProbe() override { --liveNullItemProbes; }
};

static const void* NewNullItemProbe() {
    return NKWebKit::ToRef(NKWebKit::Make<NullItemProbe>());
}

static void TestNullContainerItems() {
    Require(liveNullItemProbes == 0);
    const void* first = NewNullItemProbe();
    const void* last = NewNullItemProbe();
    Require(liveNullItemProbes == 2);

    const void* items[] = { first, nullptr, last };
    auto* created = WKArrayCreate(items, 3);
    Require(WKArrayGetSize(created) == 3);
    Require(WKArrayGetItemAtIndex(created, 0) == first);
    Require(WKArrayGetItemAtIndex(created, 1) == nullptr);
    Require(WKArrayGetItemAtIndex(created, 2) == last);
    const void* onlyNull[] = { nullptr };
    auto* createdFromNull = WKArrayCreate(onlyNull, 1);
    Require(WKArrayGetSize(createdFromNull) == 1);
    Require(WKArrayGetItemAtIndex(createdFromNull, 0) == nullptr);
    WKRelease(createdFromNull);
    WKRelease(created);
    Require(liveNullItemProbes == 2);

    const void* adoptedItem = NewNullItemProbe();
    Require(liveNullItemProbes == 3);
    const void* adoptedItems[] = { nullptr, adoptedItem, nullptr };
    auto* adopted = WKArrayCreateAdoptingValues(adoptedItems, 3);
    Require(WKArrayGetSize(adopted) == 3);
    Require(WKArrayGetItemAtIndex(adopted, 0) == nullptr);
    Require(WKArrayGetItemAtIndex(adopted, 1) == adoptedItem);
    Require(WKArrayGetItemAtIndex(adopted, 2) == nullptr);
    Require(liveNullItemProbes == 3);
    WKRelease(adopted);
    Require(liveNullItemProbes == 2);

    auto* appended = WKMutableArrayCreate();
    WKArrayAppendItem(appended, first);
    WKArrayAppendItem(appended, nullptr);
    WKArrayAppendItem(appended, last);
    WKArrayAppendItem(appended, nullptr);
    Require(WKArrayGetSize(appended) == 4);
    Require(WKArrayGetItemAtIndex(appended, 0) == first);
    Require(WKArrayGetItemAtIndex(appended, 1) == nullptr);
    Require(WKArrayGetItemAtIndex(appended, 2) == last);
    Require(WKArrayGetItemAtIndex(appended, 3) == nullptr);
    WKArrayRemoveItemAtIndex(appended, 1);
    Require(WKArrayGetSize(appended) == 3);
    Require(WKArrayGetItemAtIndex(appended, 0) == first);
    Require(WKArrayGetItemAtIndex(appended, 1) == last);
    Require(WKArrayGetItemAtIndex(appended, 2) == nullptr);
    WKArrayRemoveItemAtIndex(appended, 0);
    Require(WKArrayGetSize(appended) == 2);
    Require(liveNullItemProbes == 2);
    bool rejected = false;
    try {
        WKArrayAppendItem(nullptr, first);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected);
    WKRelease(appended);
    Require(liveNullItemProbes == 2);

    auto* key = WKStringCreateWithUTF8CString("key");
    auto* otherKey = WKStringCreateWithUTF8CString("other");
    auto* dictionary = WKMutableDictionaryCreate();
    Require(WKDictionarySetItem(dictionary, key, nullptr) == true);
    Require(WKDictionaryGetSize(dictionary) == 1);
    Require(WKDictionaryGetItemForKey(dictionary, key) == nullptr);
    auto* keys = WKDictionaryCopyKeys(dictionary);
    Require(WKArrayGetSize(keys) == 1);
    Require(WKStringIsEqual(WKArrayGetItemAtIndex(keys, 0), key));
    WKRelease(keys);
    Require(WKDictionarySetItem(dictionary, key, first) == false);
    Require(WKDictionaryGetItemForKey(dictionary, key) == first);
    Require(WKDictionarySetItem(dictionary, key, nullptr) == false);
    Require(WKDictionaryGetItemForKey(dictionary, key) == nullptr);
    Require(WKDictionaryGetSize(dictionary) == 1);
    Require(WKDictionarySetItem(dictionary, otherKey, last) == true);
    Require(WKDictionaryGetSize(dictionary) == 2);
    Require(WKDictionaryGetItemForKey(dictionary, otherKey) == last);
    Require(WKDictionaryGetItemForKey(dictionary, key) == nullptr);
    rejected = false;
    try {
        WKDictionarySetItem(dictionary, nullptr, first);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected);
    Require(WKDictionaryGetSize(dictionary) == 2);
    Require(liveNullItemProbes == 2);
    WKRelease(dictionary);
    Require(liveNullItemProbes == 2);

    const void* createdKeys[] = { key, otherKey, key };
    const void* createdValues[] = { nullptr, last, first };
    auto* createdDictionary = WKDictionaryCreate(createdKeys, createdValues, 3);
    Require(WKDictionaryGetSize(createdDictionary) == 2);
    Require(WKDictionaryGetItemForKey(createdDictionary, key) == nullptr);
    Require(WKDictionaryGetItemForKey(createdDictionary, otherKey) == last);
    auto* createdKeyArray = WKDictionaryCopyKeys(createdDictionary);
    Require(WKArrayGetSize(createdKeyArray) == 2);
    WKRelease(createdKeyArray);
    WKRelease(createdDictionary);
    Require(liveNullItemProbes == 2);

    WKRelease(otherKey);
    WKRelease(key);
    WKRelease(last);
    Require(liveNullItemProbes == 1);
    WKRelease(first);
    Require(liveNullItemProbes == 0);
}

static void TestData() {
    const unsigned char raw[] = { 0xDE, 0xAD, 0xBE, 0xEF };
    auto* d = WKDataCreate(raw, sizeof(raw));
    Require(WKGetTypeID(d) == WKDataGetTypeID());
    Require(WKDataGetSize(d) == 4);
    Require(std::memcmp(WKDataGetBytes(d), raw, 4) == 0);
    WKRelease(d);
}

static void TestNumbers() {
    auto* b = WKBooleanCreate(true);
    Require(WKGetTypeID(b) == WKBooleanGetTypeID());
    Require(WKBooleanGetValue(b) == true);
    WKRelease(b);

    auto* dbl = WKDoubleCreate(3.14159);
    Require(WKGetTypeID(dbl) == WKDoubleGetTypeID());
    Require(WKDoubleGetValue(dbl) == 3.14159);
    WKRelease(dbl);

    auto* u = WKUInt64Create(123456789012345ULL);
    Require(WKGetTypeID(u) == WKUInt64GetTypeID());
    Require(WKUInt64GetValue(u) == 123456789012345ULL);
    WKRelease(u);
}

static void TestGeometry() {
    WKPoint pt{ 10.5, 20.25 };
    auto* pObj = WKPointCreate(pt);
    Require(WKGetTypeID(pObj) == WKPointGetTypeID());
    WKPoint pVal = WKPointGetValue(pObj);
    Require(pVal.x == 10.5 && pVal.y == 20.25);
    WKRelease(pObj);

    WKSize sz{ 100.0, 200.0 };
    auto* sObj = WKSizeCreate(sz);
    Require(WKGetTypeID(sObj) == WKSizeGetTypeID());
    WKSize sVal = WKSizeGetValue(sObj);
    Require(sVal.width == 100.0 && sVal.height == 200.0);
    WKRelease(sObj);

    WKRect rc{ { 1.0, 2.0 }, { 30.0, 40.0 } };
    auto* rObj = WKRectCreate(rc);
    Require(WKGetTypeID(rObj) == WKRectGetTypeID());
    WKRect rVal = WKRectGetValue(rObj);
    Require(rVal.origin.x == 1.0 && rVal.origin.y == 2.0);
    Require(rVal.size.width == 30.0 && rVal.size.height == 40.0);
    WKRelease(rObj);
}

static void TestUserContentURLPattern() {
    auto* patStr = WKStringCreateWithUTF8CString("http://*.example.com/foo/*");
    auto* pat = WKUserContentURLPatternCreate(patStr);
    Require(WKGetTypeID(pat) == WKUserContentURLPatternGetTypeID());
    Require(WKUserContentURLPatternIsValid(pat));
    Require(WKUserContentURLPatternMatchesSubdomains(pat));

    auto* schemeStr = WKUserContentURLPatternCopyScheme(pat);
    Require(WKStringIsEqualToUTF8CString(schemeStr, "http"));
    WKRelease(schemeStr);

    auto* hostStr = WKUserContentURLPatternCopyHost(pat);
    Require(WKStringIsEqualToUTF8CString(hostStr, "example.com"));
    WKRelease(hostStr);

    auto* url1 = WKURLCreateWithUTF8CString("http://example.com/foo/bar");
    Require(WKUserContentURLPatternMatchesURL(pat, url1));
    WKRelease(url1);

    auto* url2 = WKURLCreateWithUTF8CString("http://sub.example.com/foo/baz?query=1#hash");
    Require(WKUserContentURLPatternMatchesURL(pat, url2));
    WKRelease(url2);

    auto* urlPort = WKURLCreateWithUTF8CString("http://example.com:8080/foo/bar");
    Require(WKUserContentURLPatternMatchesURL(pat, urlPort));
    WKRelease(urlPort);

    auto* urlAuth = WKURLCreateWithUTF8CString("http://user:pass@example.com/foo/bar");
    Require(WKUserContentURLPatternMatchesURL(pat, urlAuth));
    WKRelease(urlAuth);

    auto* urlAuthPort = WKURLCreateWithUTF8CString("http://user:pass@example.com:8080/foo/bar");
    Require(WKUserContentURLPatternMatchesURL(pat, urlAuthPort));
    WKRelease(urlAuthPort);

    auto* ipv6Pat = WKUserContentURLPatternCreate(WKStringCreateWithUTF8CString("http://[2001:db8::1]/api/*"));
    Require(WKUserContentURLPatternIsValid(ipv6Pat));
    auto* ipv6Url = WKURLCreateWithUTF8CString("http://user:secret@[2001:db8::1]:9000/api/v1");
    Require(WKUserContentURLPatternMatchesURL(ipv6Pat, ipv6Url));
    WKRelease(ipv6Url);
    WKRelease(ipv6Pat);

    auto* urlDiffScheme = WKURLCreateWithUTF8CString("https://example.com/foo/bar");
    Require(!WKUserContentURLPatternMatchesURL(pat, urlDiffScheme));
    WKRelease(urlDiffScheme);

    auto* urlDiffHost = WKURLCreateWithUTF8CString("http://other.com/foo/bar");
    Require(!WKUserContentURLPatternMatchesURL(pat, urlDiffHost));
    WKRelease(urlDiffHost);

    auto* urlDiffPath = WKURLCreateWithUTF8CString("http://example.com/bar");
    Require(!WKUserContentURLPatternMatchesURL(pat, urlDiffPath));
    WKRelease(urlDiffPath);

    auto* urlCase = WKURLCreateWithUTF8CString("HTTP://EXAMPLE.COM/foo/bar");
    Require(WKUserContentURLPatternMatchesURL(pat, urlCase));
    WKRelease(urlCase);

    auto* simplePat = WKUserContentURLPatternCreate(WKStringCreateWithUTF8CString("http://example.com/*"));
    Require(WKUserContentURLPatternIsValid(simplePat));
    auto* queryUrl = WKURLCreateWithUTF8CString("http://example.com?x=1");
    Require(WKUserContentURLPatternMatchesURL(simplePat, queryUrl));
    WKRelease(queryUrl);
    auto* fragUrl = WKURLCreateWithUTF8CString("http://example.com#part");
    Require(WKUserContentURLPatternMatchesURL(simplePat, fragUrl));
    WKRelease(fragUrl);
    auto* literalStarUrl = WKURLCreateWithUTF8CString("http://example.com/*tail");
    Require(WKUserContentURLPatternMatchesURL(simplePat, literalStarUrl));
    WKRelease(literalStarUrl);
    WKRelease(simplePat);

    struct PatternCase {
        const char* pattern;
        const char* url;
        bool matches;
    };
    for (const PatternCase& item : {
             PatternCase{"https://example.com/public/*", "https://example.com/public/../private/x", false},
             PatternCase{"https://example.com/public/*", "https://example.com/other/../public/x", true},
             PatternCase{"https://*.example.com/x", "https://a.example.com/./x", true},
             PatternCase{"https://example.com/a%20b/*", "https://example.com/a b/c", true},
             PatternCase{"https://example.com/*", "https://example.com:80x/a", false},
             PatternCase{"https://example.com/*", "https:/example.com/a", true},
             PatternCase{"https://example.com/*", "not a url", false},
             PatternCase{"*://example.com/*", "HTTPS://EXAMPLE.com/a", true},
             PatternCase{"*://example.com/*", "ftp://example.com/a", false},
             PatternCase{"https://example.com/*", "blob:https://example.com/a", false},
             PatternCase{"file:///tmp/*", "file://localhost/tmp/x", true},
             PatternCase{"https://example.com/*", "https://user:pw@example.com:8443/a?q#f", true},
         }) {
        auto* casePattern = WKUserContentURLPatternCreate(WKStringCreateWithUTF8CString(item.pattern));
        Require(WKUserContentURLPatternIsValid(casePattern));
        auto* caseUrl = WKURLCreateWithUTF8CString(item.url);
        Require(WKUserContentURLPatternMatchesURL(casePattern, caseUrl) == item.matches);
        WKRelease(caseUrl);
        WKRelease(casePattern);
    }

    auto* upperPat = WKUserContentURLPatternCreate(WKStringCreateWithUTF8CString("http://EXAMPLE.COM/*"));
    Require(WKUserContentURLPatternIsValid(upperPat));
    auto* lowerUrl = WKURLCreateWithUTF8CString("http://example.com/foo");
    Require(WKUserContentURLPatternMatchesURL(upperPat, lowerUrl));
    WKRelease(lowerUrl);
    WKRelease(upperPat);

    auto* allSchemes = WKUserContentURLPatternCreate(WKStringCreateWithUTF8CString("*://example.com/*"));
    Require(WKUserContentURLPatternIsValid(allSchemes));
    auto* httpUrl = WKURLCreateWithUTF8CString("http://example.com/test");
    Require(WKUserContentURLPatternMatchesURL(allSchemes, httpUrl));
    WKRelease(httpUrl);
    auto* httpsUrl = WKURLCreateWithUTF8CString("https://example.com/test");
    Require(WKUserContentURLPatternMatchesURL(allSchemes, httpsUrl));
    WKRelease(httpsUrl);
    auto* ftpUrl = WKURLCreateWithUTF8CString("ftp://example.com/test");
    Require(!WKUserContentURLPatternMatchesURL(allSchemes, ftpUrl));
    WKRelease(ftpUrl);
    WKRelease(allSchemes);

    auto* filePat = WKUserContentURLPatternCreate(WKStringCreateWithUTF8CString("file:///path/*"));
    Require(WKUserContentURLPatternIsValid(filePat));
    auto* fileUrl = WKURLCreateWithUTF8CString("file:///path/to/file");
    Require(WKUserContentURLPatternMatchesURL(filePat, fileUrl));
    WKRelease(fileUrl);
    WKRelease(filePat);

    auto* invalidPat = WKUserContentURLPatternCreate(WKStringCreateWithUTF8CString("not_a_valid_pattern"));
    Require(!WKUserContentURLPatternIsValid(invalidPat));
    auto* testUrl = WKURLCreateWithUTF8CString("http://example.com/");
    Require(!WKUserContentURLPatternMatchesURL(invalidPat, testUrl));
    WKRelease(testUrl);
    auto* invalidScheme = WKUserContentURLPatternCopyScheme(invalidPat);
    Require(WKStringIsEmpty(invalidScheme));
    WKRelease(invalidScheme);
    WKRelease(invalidPat);

    auto* missingHost = WKUserContentURLPatternCreate(WKStringCreateWithUTF8CString("http://"));
    Require(!WKUserContentURLPatternIsValid(missingHost));
    auto* missingHostScheme = WKUserContentURLPatternCopyScheme(missingHost);
    Require(WKStringIsEqualToUTF8CString(missingHostScheme, "http"));
    WKRelease(missingHostScheme);
    WKRelease(missingHost);

    auto* allHosts = WKUserContentURLPatternCreate(WKStringCreateWithUTF8CString("https://*/"));
    Require(WKUserContentURLPatternIsValid(allHosts));
    Require(WKUserContentURLPatternMatchesSubdomains(allHosts));
    auto* allHostsHost = WKUserContentURLPatternCopyHost(allHosts);
    Require(WKStringIsEmpty(allHostsHost));
    WKRelease(allHostsHost);
    WKRelease(allHosts);

    auto* fileLocalhost = WKUserContentURLPatternCreate(WKStringCreateWithUTF8CString("FILE://LocalHost/x"));
    Require(WKUserContentURLPatternIsValid(fileLocalhost));
    Require(!WKUserContentURLPatternMatchesSubdomains(fileLocalhost));
    auto* fileHost = WKUserContentURLPatternCopyHost(fileLocalhost);
    Require(WKStringIsEmpty(fileHost));
    WKRelease(fileHost);
    WKRelease(fileLocalhost);

    auto* fileNoHost = WKUserContentURLPatternCreate(WKStringCreateWithUTF8CString("file:///"));
    Require(WKUserContentURLPatternIsValid(fileNoHost));
    WKRelease(fileNoHost);

    auto* innerStar = WKUserContentURLPatternCreate(WKStringCreateWithUTF8CString("http://a.*.com/"));
    Require(!WKUserContentURLPatternIsValid(innerStar));
    auto* innerStarHost = WKUserContentURLPatternCopyHost(innerStar);
    Require(WKStringIsEqualToUTF8CString(innerStarHost, "a.*.com"));
    WKRelease(innerStarHost);
    WKRelease(innerStar);

    WKRelease(pat);
    WKRelease(patStr);
}

static void TestSecurityOriginStringCopies() {
    auto nullString = NKWebKit::Make<NKWebKit::String>();
    Require(nullString->null);
    const void* unset = WKSecurityOriginCreate(nullString.Get(), nullString.Get(), 0);
    for (const void* copy : {WKSecurityOriginCopyProtocol(unset), WKSecurityOriginCopyHost(unset), WKSecurityOriginCopyToString(unset)}) {
        Require(copy != nullptr);
        Require(WKStringIsEmpty(copy));
        Require(!static_cast<const NKWebKit::String*>(copy)->null);
        WKRelease(copy);
    }
    WKRelease(unset);

    auto emptyString = NKWebKit::String::FromUtf8("");
    Require(!emptyString->null);
    const void* empty = WKSecurityOriginCreate(emptyString.Get(), emptyString.Get(), 0);
    for (const void* copy : {WKSecurityOriginCopyProtocol(empty), WKSecurityOriginCopyHost(empty), WKSecurityOriginCopyToString(empty)}) {
        Require(WKStringIsEmpty(copy));
        Require(!static_cast<const NKWebKit::String*>(copy)->null);
        WKRelease(copy);
    }
    WKRelease(empty);

    auto protocol = NKWebKit::String::FromUtf8("https");
    auto host = NKWebKit::String::FromUtf8("example.org");
    const void* origin = WKSecurityOriginCreate(protocol.Get(), host.Get(), 8443);
    const void* copiedProtocol = WKSecurityOriginCopyProtocol(origin);
    const void* copiedHost = WKSecurityOriginCopyHost(origin);
    const void* copiedText = WKSecurityOriginCopyToString(origin);
    Require(WKStringIsEqualToUTF8CString(copiedProtocol, "https"));
    Require(WKStringIsEqualToUTF8CString(copiedHost, "example.org"));
    Require(WKStringIsEqualToUTF8CString(copiedText, "https://example.org:8443"));
    for (const void* copy : {copiedProtocol, copiedHost, copiedText}) {
        Require(!static_cast<const NKWebKit::String*>(copy)->null);
        WKRelease(copy);
    }
    WKRelease(origin);
}

static void TestURLRequestResponse() {
    Require(WKURLRequestGetTypeID() == 23);
    Require(WKURLResponseGetTypeID() == 24);

    Require(WKURLRequestCreateWithWKURL(nullptr) == nullptr);

    auto* url = WKURLCreateWithUTF8CString("https://playstation.com/en-us/");
    auto* request = WKURLRequestCreateWithWKURL(url);
    Require(request != nullptr);
    Require(WKGetTypeID(request) == WKURLRequestGetTypeID());

    auto* reqUrl = WKURLRequestCopyURL(request);
    Require(reqUrl != nullptr);
    auto* reqUrlStr = WKURLCopyString(reqUrl);
    Require(WKStringIsEqualToUTF8CString(reqUrlStr, "https://playstation.com/en-us/"));
    WKRelease(reqUrlStr);
    WKRelease(reqUrl);

    auto* partyUrl = WKURLRequestCopyFirstPartyForCookies(request);
    Require(partyUrl == nullptr);

    auto* method = WKURLRequestCopyHTTPMethod(request);
    Require(method != nullptr);
    Require(WKStringIsEqualToUTF8CString(method, "GET"));
    WKRelease(method);

    const unsigned char postData[] = "test=123";
    auto* bodyData = WKDataCreate(postData, sizeof(postData) - 1);
    auto* modifiedRequest = WKURLRequestCopySettingHTTPBody(request, bodyData);
    Require(modifiedRequest != nullptr);
    Require(modifiedRequest != request);

    auto* modMethod = WKURLRequestCopyHTTPMethod(modifiedRequest);
    Require(WKStringIsEqualToUTF8CString(modMethod, "GET"));
    WKRelease(modMethod);

    auto* clearedRequest = WKURLRequestCopySettingHTTPBody(modifiedRequest, nullptr);
    Require(clearedRequest != nullptr);
    WKRelease(clearedRequest);

    WKRelease(modifiedRequest);
    WKRelease(bodyData);
    WKRelease(request);
    WKRelease(url);

    struct RequestCase {
        const char* given;
        const char* kept;
    };
    for (const RequestCase& item : {
             RequestCase{"https://playstation.com", "https://playstation.com/"},
             RequestCase{"HTTPS://PlayStation.COM:443/a/../b c?q r#f", "https://playstation.com/b%20c?q%20r#f"},
             RequestCase{"http://example.com:80x/y", "http://example.com:80x/y"},
             RequestCase{"not a url", "not a url"},
             RequestCase{"", ""},
             RequestCase{"about:blank", "about:blank"},
             RequestCase{"file://localhost/tmp/x", "file:///tmp/x"},
         }) {
        auto* givenUrl = WKURLCreateWithUTF8CString(item.given);
        auto* givenRequest = WKURLRequestCreateWithWKURL(givenUrl);
        auto* keptUrl = WKURLRequestCopyURL(givenRequest);
        Require(keptUrl != nullptr);
        auto* keptText = WKURLCopyString(keptUrl);
        Require(WKStringIsEqualToUTF8CString(keptText, item.kept));
        auto* withBody = WKURLRequestCopySettingHTTPBody(givenRequest, nullptr);
        auto* bodyUrl = WKURLRequestCopyURL(withBody);
        auto* bodyText = WKURLCopyString(bodyUrl);
        Require(WKStringIsEqualToUTF8CString(bodyText, item.kept));
        auto* givenText = WKURLCopyString(givenUrl);
        Require(WKStringIsEqualToUTF8CString(givenText, item.given));
        WKRelease(givenText);
        WKRelease(bodyText);
        WKRelease(bodyUrl);
        WKRelease(withBody);
        WKRelease(keptText);
        WKRelease(keptUrl);
        WKRelease(givenRequest);
        WKRelease(givenUrl);
    }
    auto* invalidUtf8Url = WKURLCreateWithUTF8CString("http://example.com/\xC3");
    auto* invalidUtf8Request = WKURLRequestCreateWithWKURL(invalidUtf8Url);
    Require(WKURLRequestCopyURL(invalidUtf8Request) == nullptr);
    WKRelease(invalidUtf8Request);
    WKRelease(invalidUtf8Url);

    auto responseObj = NKWebKit::Make<NKWebKit::URLResponse>(
        NKWebKit::Make<NKWebKit::URL>("https://example.com/test.png"),
        NKWebKit::String::FromUtf8("image/png"),
        200,
        NKWebKit::String::FromUtf8("test.png"),
        true,
        123456789LL
    );
    const void* responseRef = NKWebKit::ToRef(responseObj);

    auto* responseUrl = WKURLResponseCopyURL(responseRef);
    auto* urlString = WKURLCopyString(responseUrl);
    Require(WKStringIsEqualToUTF8CString(urlString, "https://example.com/test.png"));
    WKRelease(urlString);
    WKRelease(responseUrl);

    auto* mime = WKURLResponseCopyMIMEType(responseRef);
    Require(WKStringIsEqualToUTF8CString(mime, "image/png"));
    WKRelease(mime);

    Require(WKURLResponseHTTPStatusCode(responseRef) == 200);

    auto* filename = WKURLResponseCopySuggestedFilename(responseRef);
    Require(WKStringIsEqualToUTF8CString(filename, "test.png"));
    WKRelease(filename);

    Require(WKURLResponseIsAttachment(responseRef));
    Require(WKURLResponseGetExpectedContentLength(responseRef) == 123456789u);
    WKRelease(responseRef);

    for (const auto& [stored, expected] : {std::pair<std::int64_t, std::uint32_t>{4294967297LL, 1u}, std::pair<std::int64_t, std::uint32_t>{-1LL, std::numeric_limits<std::uint32_t>::max()}}) {
        auto lengthObj = NKWebKit::Make<NKWebKit::URLResponse>(NKWebKit::Make<NKWebKit::URL>("https://example.com/"), NKWebKit::String::FromUtf8(""), 200, NKWebKit::String::FromUtf8(""), false, stored);
        const void* lengthRef = NKWebKit::ToRef(lengthObj);
        Require(WKURLResponseGetExpectedContentLength(lengthRef) == expected);
        WKRelease(lengthRef);
    }

    auto defaultObj = NKWebKit::Make<NKWebKit::URLResponse>();
    const void* defaultRef = NKWebKit::ToRef(defaultObj);

    Require(WKURLResponseCopyURL(defaultRef) == nullptr);

    auto* emptyMime = WKURLResponseCopyMIMEType(defaultRef);
    Require(WKStringIsEmpty(emptyMime));
    Require(!static_cast<const NKWebKit::String*>(emptyMime)->null);
    WKRelease(emptyMime);

    Require(WKURLResponseHTTPStatusCode(defaultRef) == 0);

    auto* emptyFilename = WKURLResponseCopySuggestedFilename(defaultRef);
    Require(WKStringIsEmpty(emptyFilename));
    Require(!static_cast<const NKWebKit::String*>(emptyFilename)->null);
    WKRelease(emptyFilename);

    Require(!WKURLResponseIsAttachment(defaultRef));
    Require(WKURLResponseGetExpectedContentLength(defaultRef) == 0);
    WKRelease(defaultRef);

    auto nullStringsObj = NKWebKit::Make<NKWebKit::URLResponse>(
        NKWebKit::Make<NKWebKit::URL>("https://example.com/"),
        NKWebKit::Make<NKWebKit::String>(),
        200,
        NKWebKit::Make<NKWebKit::String>(),
        false,
        0LL
    );
    const void* nullStringsRef = NKWebKit::ToRef(nullStringsObj);
    for (const void* copy : {WKURLResponseCopyMIMEType(nullStringsRef), WKURLResponseCopySuggestedFilename(nullStringsRef)}) {
        Require(copy != nullptr);
        Require(WKStringIsEmpty(copy));
        Require(!static_cast<const NKWebKit::String*>(copy)->null);
        WKRelease(copy);
    }
    WKRelease(nullStringsRef);

    bool threw = false;
    try {
        WKURLResponseCopyURL(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKURLResponseCopyMIMEType(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKURLResponseHTTPStatusCode(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKURLResponseCopySuggestedFilename(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKURLResponseIsAttachment(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKURLResponseGetExpectedContentLength(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

static void TestError() {
    Require(WKErrorGetTypeID() == 10);
    auto* domain = WKErrorCopyWKErrorDomain();
    Require(WKStringIsEqualToUTF8CString(domain, "WebKitErrorDomain"));
    WKRelease(domain);
}

template<typename Function>
static bool ThrowsNavigationData(Function function, const void* ref) {
    try {
        function(ref);
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

static void TestNavigationData() {
    auto* data = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::NavigationData>(NKWebKit::String::FromUtf8("Page Title"), std::string("https://example.com/final"), std::string("https://example.com/original")));
    Require(WKGetTypeID(data) == WKNavigationDataGetTypeID());
    auto* title = WKNavigationDataCopyTitle(data);
    Require(WKStringIsEqualToUTF8CString(title, "Page Title"));
    WKRelease(title);
    auto* url = WKNavigationDataCopyURL(data);
    auto* urlString = WKURLCopyString(url);
    Require(WKStringIsEqualToUTF8CString(urlString, "https://example.com/original"));
    WKRelease(urlString);
    WKRelease(url);
    auto* destination = WKNavigationDataCopyNavigationDestinationURL(data);
    auto* destinationString = WKURLCopyString(destination);
    Require(WKStringIsEqualToUTF8CString(destinationString, "https://example.com/final"));
    WKRelease(destinationString);
    WKRelease(destination);
    WKRelease(data);

    auto* empty = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::NavigationData>());
    auto* emptyTitle = WKNavigationDataCopyTitle(empty);
    Require(WKStringIsEmpty(emptyTitle));
    WKRelease(emptyTitle);
    Require(WKNavigationDataCopyURL(empty) == nullptr);
    Require(WKNavigationDataCopyNavigationDestinationURL(empty) == nullptr);
    WKRelease(empty);

    auto* emptyURL = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::NavigationData>(nullptr, std::string(), std::string()));
    auto* blank = WKNavigationDataCopyNavigationDestinationURL(emptyURL);
    Require(blank != nullptr);
    auto* blankString = WKURLCopyString(blank);
    Require(WKStringIsEmpty(blankString));
    WKRelease(blankString);
    WKRelease(blank);
    WKRelease(emptyURL);

    auto* notData = NKWebKit::ToRef(NKWebKit::String::FromUtf8("not navigation data"));
    Require(ThrowsNavigationData(WKNavigationDataCopyTitle, notData));
    Require(ThrowsNavigationData(WKNavigationDataCopyURL, notData));
    Require(ThrowsNavigationData(WKNavigationDataCopyNavigationDestinationURL, notData));
    Require(ThrowsNavigationData(WKNavigationDataCopyTitle, nullptr));
    Require(ThrowsNavigationData(WKNavigationDataCopyURL, nullptr));
    WKRelease(notData);
}

static void TestHitTestResult() {
    Require(WKHitTestResultGetTypeID() == 63);
    auto hit = NKWebKit::Make<NKWebKit::HitTestResult>();
    hit->absoluteImageURL = "https://example.com/img.png";
    hit->absoluteLinkURL = "https://example.com/link";
    hit->absoluteMediaURL = "https://example.com/media.mp4";
    hit->absolutePDFURL = "https://example.com/doc.pdf";
    hit->linkLabel = u"Click here";
    hit->linkTitle = u"Title";
    hit->lookupText = u"Search text";
    hit->elementBoundingBox = WKRect{{1.0, 2.0}, {30.0, 40.0}};
    hit->isContentEditable = true;

    const void* ref = NKWebKit::ToRef(hit);
    auto* imgUrl = WKHitTestResultCopyAbsoluteImageURL(ref);
    Require(imgUrl != nullptr);
    auto* imgUrlStr = WKURLCopyString(imgUrl);
    Require(WKStringIsEqualToUTF8CString(imgUrlStr, "https://example.com/img.png"));
    WKRelease(imgUrlStr);
    WKRelease(imgUrl);

    auto* linkUrl = WKHitTestResultCopyAbsoluteLinkURL(ref);
    Require(linkUrl != nullptr);
    auto* linkUrlStr = WKURLCopyString(linkUrl);
    Require(WKStringIsEqualToUTF8CString(linkUrlStr, "https://example.com/link"));
    WKRelease(linkUrlStr);
    WKRelease(linkUrl);

    auto* mediaUrl = WKHitTestResultCopyAbsoluteMediaURL(ref);
    Require(mediaUrl != nullptr);
    auto* mediaUrlStr = WKURLCopyString(mediaUrl);
    Require(WKStringIsEqualToUTF8CString(mediaUrlStr, "https://example.com/media.mp4"));
    WKRelease(mediaUrlStr);
    WKRelease(mediaUrl);

    auto* pdfUrl = WKHitTestResultCopyAbsolutePDFURL(ref);
    Require(pdfUrl != nullptr);
    auto* pdfUrlStr = WKURLCopyString(pdfUrl);
    Require(WKStringIsEqualToUTF8CString(pdfUrlStr, "https://example.com/doc.pdf"));
    WKRelease(pdfUrlStr);
    WKRelease(pdfUrl);

    auto* label = WKHitTestResultCopyLinkLabel(ref);
    Require(WKStringIsEqualToUTF8CString(label, "Click here"));
    WKRelease(label);

    auto* title = WKHitTestResultCopyLinkTitle(ref);
    Require(WKStringIsEqualToUTF8CString(title, "Title"));
    WKRelease(title);

    auto* lookup = WKHitTestResultCopyLookupText(ref);
    Require(WKStringIsEqualToUTF8CString(lookup, "Search text"));
    WKRelease(lookup);

    WKRect box = WKHitTestResultGetElementBoundingBox(ref);
    Require(box.origin.x == 1.0 && box.origin.y == 2.0);
    Require(box.size.width == 30.0 && box.size.height == 40.0);
    Require(WKHitTestResultIsContentEditable(ref));

    auto unset = NKWebKit::Make<NKWebKit::HitTestResult>();
    const void* unsetRef = NKWebKit::ToRef(unset);
    Require(WKHitTestResultCopyAbsoluteImageURL(unsetRef) == nullptr);
    Require(WKHitTestResultCopyAbsoluteLinkURL(unsetRef) == nullptr);
    Require(WKHitTestResultCopyAbsoluteMediaURL(unsetRef) == nullptr);
    Require(WKHitTestResultCopyAbsolutePDFURL(unsetRef) == nullptr);
    WKRelease(unsetRef);

    bool threw = false;
    try {
        WKHitTestResultCopyLinkLabel(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    WKRelease(ref);
}

static NKWebKit::Retained<NKWebKit::BackForwardListItem> MakeBackForwardItem(const char* url, const char* title, const char* originalURL) {
    return NKWebKit::Make<NKWebKit::BackForwardListItem>(std::string(url), NKWebKit::String::FromUtf8(title), std::string(originalURL));
}

template<typename Function>
static bool Throws(Function function, const void* ref) {
    try {
        function(ref);
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

static void TestBackForwardList() {
    using ItemList = std::vector<NKWebKit::Retained<NKWebKit::BackForwardListItem>>;
    ItemList entries;
    for (int index = 0; index < 5; ++index) {
        std::string url = "https://example.com/" + std::to_string(index);
        entries.push_back(MakeBackForwardItem(url.c_str(), url.c_str(), url.c_str()));
    }
    const void* items[5];
    for (int index = 0; index < 5; ++index) items[index] = entries[index].Get();

    auto* list = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::BackForwardList>(entries, 2));
    Require(WKGetTypeID(list) == WKBackForwardListGetTypeID());
    Require(WKBackForwardListGetBackListCount(list) == 2);
    Require(WKBackForwardListGetForwardListCount(list) == 2);
    Require(WKBackForwardListGetCurrentItem(list) == items[2]);
    Require(WKBackForwardListGetBackItem(list) == items[1]);
    Require(WKBackForwardListGetForwardItem(list) == items[3]);
    Require(WKBackForwardListGetItemAtIndex(list, 0) == items[2]);
    Require(WKBackForwardListGetItemAtIndex(list, -2) == items[0]);
    Require(WKBackForwardListGetItemAtIndex(list, 2) == items[4]);
    Require(WKBackForwardListGetItemAtIndex(list, -3) == nullptr);
    Require(WKBackForwardListGetItemAtIndex(list, 3) == nullptr);
    Require(WKBackForwardListGetItemAtIndex(list, INT32_MIN) == nullptr);
    Require(WKBackForwardListGetItemAtIndex(list, INT32_MAX) == nullptr);

    auto* back = WKBackForwardListCopyBackListWithLimit(list, 1);
    Require(WKArrayGetSize(back) == 1);
    Require(WKArrayGetItemAtIndex(back, 0) == items[1]);
    WKRelease(back);
    back = WKBackForwardListCopyBackListWithLimit(list, 10);
    Require(WKArrayGetSize(back) == 2);
    Require(WKArrayGetItemAtIndex(back, 0) == items[0]);
    Require(WKArrayGetItemAtIndex(back, 1) == items[1]);
    WKRelease(back);
    back = WKBackForwardListCopyBackListWithLimit(list, 0);
    Require(WKArrayGetSize(back) == 0);
    WKRelease(back);
    auto* forward = WKBackForwardListCopyForwardListWithLimit(list, 1);
    Require(WKArrayGetSize(forward) == 1);
    Require(WKArrayGetItemAtIndex(forward, 0) == items[3]);
    WKRelease(forward);
    forward = WKBackForwardListCopyForwardListWithLimit(list, 0xFFFFFFFFu);
    Require(WKArrayGetSize(forward) == 2);
    Require(WKArrayGetItemAtIndex(forward, 1) == items[4]);
    WKRelease(forward);

    auto* url = WKBackForwardListItemCopyURL(items[1]);
    auto* urlString = WKURLCopyString(url);
    Require(WKStringIsEqualToUTF8CString(urlString, "https://example.com/1"));
    WKRelease(urlString);
    WKRelease(url);
    auto* title = WKBackForwardListItemCopyTitle(items[1]);
    Require(WKStringIsEqualToUTF8CString(title, "https://example.com/1"));
    WKRelease(title);
    auto* original = WKBackForwardListItemCopyOriginalURL(items[3]);
    auto* originalString = WKURLCopyString(original);
    Require(WKStringIsEqualToUTF8CString(originalString, "https://example.com/3"));
    WKRelease(originalString);
    WKRelease(original);

    WKBackForwardListClear(list);
    Require(WKBackForwardListGetBackListCount(list) == 0);
    Require(WKBackForwardListGetForwardListCount(list) == 0);
    Require(WKBackForwardListGetCurrentItem(list) == items[2]);
    Require(WKBackForwardListGetBackItem(list) == nullptr);
    Require(WKBackForwardListGetForwardItem(list) == nullptr);
    Require(WKBackForwardListGetItemAtIndex(list, 0) == items[2]);
    WKRelease(list);

    ItemList pair{entries[0], entries[1]};
    auto* atStart = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::BackForwardList>(pair, 0));
    Require(WKBackForwardListGetBackItem(atStart) == nullptr);
    Require(WKBackForwardListGetForwardItem(atStart) == items[1]);
    Require(WKBackForwardListGetItemAtIndex(atStart, -1) == nullptr);
    WKRelease(atStart);

    auto* atEnd = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::BackForwardList>(pair, 1));
    Require(WKBackForwardListGetBackItem(atEnd) == items[0]);
    Require(WKBackForwardListGetForwardItem(atEnd) == nullptr);
    Require(WKBackForwardListGetForwardListCount(atEnd) == 0);
    WKRelease(atEnd);

    auto* noCurrent = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::BackForwardList>(pair, std::nullopt));
    Require(WKBackForwardListGetCurrentItem(noCurrent) == nullptr);
    Require(WKBackForwardListGetBackListCount(noCurrent) == 0);
    Require(WKBackForwardListGetForwardListCount(noCurrent) == 0);
    Require(WKBackForwardListGetItemAtIndex(noCurrent, 0) == nullptr);
    auto* none = WKBackForwardListCopyForwardListWithLimit(noCurrent, 5);
    Require(WKArrayGetSize(none) == 0);
    WKRelease(none);
    WKBackForwardListClear(noCurrent);
    Require(NKWebKit::Cast<NKWebKit::BackForwardList>(noCurrent, "test")->entries.empty());
    WKRelease(noCurrent);

    auto* single = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::BackForwardList>(ItemList{entries[0]}, 0));
    WKBackForwardListClear(single);
    Require(WKBackForwardListGetCurrentItem(single) == items[0]);
    WKRelease(single);

    auto detached = NKWebKit::Make<NKWebKit::BackForwardList>(entries, 2);
    detached->attached = false;
    auto* detachedRef = NKWebKit::ToRef(std::move(detached));
    Require(WKBackForwardListGetCurrentItem(detachedRef) == nullptr);
    Require(WKBackForwardListGetBackListCount(detachedRef) == 0);
    Require(WKBackForwardListGetForwardListCount(detachedRef) == 0);
    Require(WKBackForwardListGetItemAtIndex(detachedRef, 1) == nullptr);
    WKBackForwardListClear(detachedRef);
    Require(NKWebKit::Cast<NKWebKit::BackForwardList>(detachedRef, "test")->entries.size() == 5);
    WKRelease(detachedRef);

    auto* empty = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::BackForwardList>());
    Require(WKBackForwardListGetCurrentItem(empty) == nullptr);
    Require(WKBackForwardListGetBackListCount(empty) == 0);
    WKRelease(empty);

    auto* bare = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::BackForwardListItem>());
    Require(WKBackForwardListItemCopyURL(bare) == nullptr);
    Require(WKBackForwardListItemCopyOriginalURL(bare) == nullptr);
    auto* bareTitle = WKBackForwardListItemCopyTitle(bare);
    Require(WKStringIsEmpty(bareTitle));
    WKRelease(bareTitle);
    WKRelease(bare);

    auto* notList = NKWebKit::ToRef(NKWebKit::String::FromUtf8("not a list"));
    Require(Throws(WKBackForwardListGetCurrentItem, notList));
    Require(Throws(WKBackForwardListItemCopyURL, notList));
    Require(Throws(WKBackForwardListGetCurrentItem, nullptr));
    Require(Throws(WKBackForwardListItemCopyTitle, nullptr));
    WKRelease(notList);
}

static NKWebKit::Retained<NKWebKit::BundleBackForwardListItem> MakeBundleBackForwardItem(
    const char* url, const char* title, const char* originalURL, const char* target = nullptr,
    bool isTargetItem = false, std::vector<NKWebKit::Retained<NKWebKit::BundleBackForwardListItem>> children = {},
    bool inBackForwardCache = false, bool hasCachedPageExpired = false, std::uint64_t identifier = 0) {
    return NKWebKit::Make<NKWebKit::BundleBackForwardListItem>(
        url ? std::optional<std::string>(url) : std::nullopt,
        title ? NKWebKit::String::FromUtf8(title) : nullptr,
        originalURL ? std::optional<std::string>(originalURL) : std::nullopt,
        target ? NKWebKit::String::FromUtf8(target) : nullptr,
        isTargetItem,
        std::move(children),
        inBackForwardCache,
        hasCachedPageExpired,
        identifier);
}

static void TestBundleBackForwardList() {
    using ItemList = std::vector<NKWebKit::Retained<NKWebKit::BundleBackForwardListItem>>;
    ItemList entries;
    for (int index = 0; index < 5; ++index) {
        std::string url = "https://example.com/" + std::to_string(index);
        std::string target = "target_" + std::to_string(index);
        entries.push_back(MakeBundleBackForwardItem(url.c_str(), url.c_str(), url.c_str(), target.c_str(), index == 2, {}, index % 2 == 1, index % 2 == 0, 100 + index));
    }
    const void* items[5];
    for (int index = 0; index < 5; ++index) items[index] = entries[index].Get();

    auto* list = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::BundleBackForwardList>(entries, 2));
    Require(WKGetTypeID(list) == NKWebKit::TypeID(NKWebKit::ObjectType::BundleBackForwardList));
    Require(WKBundleBackForwardListGetBackListCount(list) == 2);
    Require(WKBundleBackForwardListGetForwardListCount(list) == 2);

    auto* item0 = WKBundleBackForwardListCopyItemAtIndex(list, -2);
    Require(item0 == items[0]);
    WKRelease(item0);
    auto* item2 = WKBundleBackForwardListCopyItemAtIndex(list, 0);
    Require(item2 == items[2]);
    WKRelease(item2);
    auto* item4 = WKBundleBackForwardListCopyItemAtIndex(list, 2);
    Require(item4 == items[4]);
    WKRelease(item4);

    Require(WKBundleBackForwardListCopyItemAtIndex(list, -3) == nullptr);
    Require(WKBundleBackForwardListCopyItemAtIndex(list, 3) == nullptr);
    Require(WKBundleBackForwardListCopyItemAtIndex(list, INT32_MIN) == nullptr);
    Require(WKBundleBackForwardListCopyItemAtIndex(list, INT32_MAX) == nullptr);

    Require(WKGetTypeID(items[1]) == NKWebKit::TypeID(NKWebKit::ObjectType::BundleBackForwardListItem));
    auto* url = WKBundleBackForwardListItemCopyURL(items[1]);
    auto* urlString = WKURLCopyString(url);
    Require(WKStringIsEqualToUTF8CString(urlString, "https://example.com/1"));
    WKRelease(urlString);
    WKRelease(url);

    auto* orig = WKBundleBackForwardListItemCopyOriginalURL(items[1]);
    auto* origString = WKURLCopyString(orig);
    Require(WKStringIsEqualToUTF8CString(origString, "https://example.com/1"));
    WKRelease(origString);
    WKRelease(orig);

    auto* title = WKBundleBackForwardListItemCopyTitle(items[1]);
    Require(WKStringIsEqualToUTF8CString(title, "https://example.com/1"));
    WKRelease(title);

    auto* target = WKBundleBackForwardListItemCopyTarget(items[1]);
    Require(WKStringIsEqualToUTF8CString(target, "target_1"));
    WKRelease(target);

    Require(WKBundleBackForwardListItemIsTargetItem(items[2]) == true);
    Require(WKBundleBackForwardListItemIsTargetItem(items[1]) == false);
    Require(WKBundleBackForwardListItemIsInBackForwardCache(items[1]) == true);
    Require(WKBundleBackForwardListItemIsInBackForwardCache(items[0]) == false);
    Require(WKBundleBackForwardListItemHasCachedPageExpired(items[0]) == true);
    Require(WKBundleBackForwardListItemHasCachedPageExpired(items[1]) == false);

    Require(WKBundleBackForwardListItemIsSame(items[1], items[1]) == true);
    Require(WKBundleBackForwardListItemIsSame(items[1], items[2]) == false);
    auto sameIdItem = MakeBundleBackForwardItem("https://example.com/1", "title", "orig", nullptr, false, {}, false, false, 101);
    Require(WKBundleBackForwardListItemIsSame(items[1], sameIdItem.Get()) == true);

    auto* children = WKBundleBackForwardListItemCopyChildren(items[0]);
    Require(WKArrayGetSize(children) == 0);
    WKRelease(children);

    ItemList childList{entries[0], entries[1]};
    auto itemWithChildren = MakeBundleBackForwardItem("https://example.com/parent", "parent", "orig", nullptr, false, childList);
    auto* childrenArr = WKBundleBackForwardListItemCopyChildren(itemWithChildren.Get());
    Require(WKArrayGetSize(childrenArr) == 2);
    Require(WKArrayGetItemAtIndex(childrenArr, 0) == items[0]);
    Require(WKArrayGetItemAtIndex(childrenArr, 1) == items[1]);
    WKRelease(childrenArr);

    WKBundleBackForwardListClear(list);
    Require(WKBundleBackForwardListGetBackListCount(list) == 0);
    Require(WKBundleBackForwardListGetForwardListCount(list) == 0);
    auto* currentAfterClear = WKBundleBackForwardListCopyItemAtIndex(list, 0);
    Require(currentAfterClear == items[2]);
    WKRelease(currentAfterClear);
    Require(WKBundleBackForwardListCopyItemAtIndex(list, -1) == nullptr);
    Require(WKBundleBackForwardListCopyItemAtIndex(list, 1) == nullptr);
    WKRelease(list);

    ItemList pair{entries[0], entries[1]};
    auto* noCurrent = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::BundleBackForwardList>(pair, std::nullopt));
    Require(WKBundleBackForwardListGetBackListCount(noCurrent) == 0);
    Require(WKBundleBackForwardListGetForwardListCount(noCurrent) == 0);
    Require(WKBundleBackForwardListCopyItemAtIndex(noCurrent, 0) == nullptr);
    WKBundleBackForwardListClear(noCurrent);
    Require(NKWebKit::Cast<NKWebKit::BundleBackForwardList>(noCurrent, "test")->entries.empty());
    WKRelease(noCurrent);

    auto* single = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::BundleBackForwardList>(ItemList{entries[0]}, 0));
    WKBundleBackForwardListClear(single);
    auto* singleItem = WKBundleBackForwardListCopyItemAtIndex(single, 0);
    Require(singleItem == items[0]);
    WKRelease(singleItem);
    WKRelease(single);

    auto detached = NKWebKit::Make<NKWebKit::BundleBackForwardList>(entries, 2);
    detached->attached = false;
    auto* detachedRef = NKWebKit::ToRef(std::move(detached));
    Require(WKBundleBackForwardListGetBackListCount(detachedRef) == 0);
    Require(WKBundleBackForwardListGetForwardListCount(detachedRef) == 0);
    Require(WKBundleBackForwardListCopyItemAtIndex(detachedRef, 0) == nullptr);
    WKBundleBackForwardListClear(detachedRef);
    Require(NKWebKit::Cast<NKWebKit::BundleBackForwardList>(detachedRef, "test")->entries.size() == 5);
    WKRelease(detachedRef);

    auto* empty = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::BundleBackForwardList>());
    Require(WKBundleBackForwardListGetBackListCount(empty) == 0);
    Require(WKBundleBackForwardListGetForwardListCount(empty) == 0);
    Require(WKBundleBackForwardListCopyItemAtIndex(empty, 0) == nullptr);
    WKRelease(empty);

    auto* bare = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::BundleBackForwardListItem>());
    Require(WKBundleBackForwardListItemCopyURL(bare) == nullptr);
    Require(WKBundleBackForwardListItemCopyOriginalURL(bare) == nullptr);
    auto* bareTitle = WKBundleBackForwardListItemCopyTitle(bare);
    Require(WKStringIsEmpty(bareTitle));
    WKRelease(bareTitle);
    auto* bareTarget = WKBundleBackForwardListItemCopyTarget(bare);
    Require(WKStringIsEmpty(bareTarget));
    WKRelease(bareTarget);
    Require(WKBundleBackForwardListItemIsTargetItem(bare) == false);
    Require(WKBundleBackForwardListItemIsInBackForwardCache(bare) == false);
    Require(WKBundleBackForwardListItemHasCachedPageExpired(bare) == false);
    WKRelease(bare);

    auto* notList = NKWebKit::ToRef(NKWebKit::String::FromUtf8("not a list"));
    Require(Throws(WKBundleBackForwardListGetBackListCount, notList));
    Require(Throws(WKBundleBackForwardListGetForwardListCount, notList));
    Require(Throws(WKBundleBackForwardListClear, notList));
    Require(Throws(WKBundleBackForwardListItemCopyChildren, notList));
    Require(Throws(WKBundleBackForwardListItemCopyURL, notList));
    Require(Throws(WKBundleBackForwardListItemCopyOriginalURL, notList));
    Require(Throws(WKBundleBackForwardListItemCopyTitle, notList));
    Require(Throws(WKBundleBackForwardListItemCopyTarget, notList));
    Require(Throws(WKBundleBackForwardListItemHasCachedPageExpired, notList));
    Require(Throws(WKBundleBackForwardListItemIsInBackForwardCache, notList));
    Require(Throws(WKBundleBackForwardListItemIsTargetItem, notList));
    Require(Throws(WKBundleBackForwardListGetBackListCount, nullptr));
    Require(Throws(WKBundleBackForwardListItemCopyTitle, nullptr));
    Require(Throws([](const void* p) { WKBundleBackForwardListCopyItemAtIndex(p, 0); }, nullptr));
    Require(Throws([](const void* p) { WKBundleBackForwardListCopyItemAtIndex(p, 0); }, notList));
    Require(Throws([](const void* p) { WKBundleBackForwardListItemIsSame(p, p); }, nullptr));
    Require(Throws([](const void* p) { WKBundleBackForwardListItemIsSame(p, p); }, notList));
    Require(Throws([&](const void* p) { WKBundleBackForwardListItemIsSame(items[0], p); }, nullptr));
    Require(Throws([&](const void* p) { WKBundleBackForwardListItemIsSame(p, items[0]); }, nullptr));
    WKRelease(notList);
}

static void TestBundleScriptWorld() {
    Require(WKBundleScriptWorldGetTypeID() == 127);
    const void* normal = WKBundleScriptWorldNormalWorld();
    Require(normal != nullptr);
    Require(WKGetTypeID(normal) == WKBundleScriptWorldGetTypeID());
    auto* normalName = WKBundleScriptWorldCopyName(normal);
    Require(normalName != nullptr);
    Require(WKStringIsEqualToUTF8CString(normalName, ""));
    WKRelease(normalName);

    auto world = NKWebKit::Make<NKWebKit::BundleScriptWorld>();
    const void* ref = world.Get();
    auto* unsetWorldName = WKBundleScriptWorldCopyName(ref);
    Require(unsetWorldName != nullptr);
    Require(WKStringIsEqualToUTF8CString(unsetWorldName, ""));
    WKRelease(unsetWorldName);

    world->name = NKWebKit::String::FromUtf8("CustomWorld");
    auto* name = WKBundleScriptWorldCopyName(ref);
    Require(name != nullptr);
    Require(WKStringIsEqualToUTF8CString(name, "CustomWorld"));
    WKRelease(name);

    bool threw = false;
    try {
        WKBundleScriptWorldCopyName(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

static void TestBundlePageGroup() {
    Require(WKBundlePageGroupGetTypeID() == static_cast<std::uint32_t>(NKWebKit::ObjectType::BundlePageGroup));

    auto group = NKWebKit::Make<NKWebKit::BundlePageGroup>();
    const void* ref = group.Get();

    auto* defaultId = WKBundlePageGroupCopyIdentifier(ref);
    Require(defaultId != nullptr);
    Require(WKGetTypeID(defaultId) == WKStringGetTypeID());
    Require(WKStringGetLength(defaultId) == 0);
    WKRelease(defaultId);

    group->identifier = NKWebKit::String::FromUtf8("group-identifier-42");
    auto* id = WKBundlePageGroupCopyIdentifier(ref);
    Require(id != nullptr);
    Require(WKGetTypeID(id) == WKStringGetTypeID());
    Require(WKStringIsEqualToUTF8CString(id, "group-identifier-42"));
    WKRelease(id);

    bool threw = false;
    try {
        WKBundlePageGroupCopyIdentifier(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

static void TestBundleDOMWindowExtension() {
    Require(WKBundleDOMWindowExtensionGetTypeID() == 117);
    auto frame = NKWebKit::Make<NKWebKit::BundleFrame>();
    auto world = NKWebKit::Make<NKWebKit::BundleScriptWorld>();
    world->name = NKWebKit::String::FromUtf8("CustomExtensionWorld");

    auto* ext = WKBundleDOMWindowExtensionCreate(frame.Get(), world.Get());
    Require(ext != nullptr);
    Require(WKGetTypeID(ext) == WKBundleDOMWindowExtensionGetTypeID());
    Require(WKBundleDOMWindowExtensionGetFrame(ext) == frame.Get());
    Require(WKBundleDOMWindowExtensionGetScriptWorld(ext) == world.Get());
    WKRelease(ext);

    auto* emptyExt = WKBundleDOMWindowExtensionCreate(nullptr, nullptr);
    Require(emptyExt != nullptr);
    Require(WKGetTypeID(emptyExt) == WKBundleDOMWindowExtensionGetTypeID());
    Require(WKBundleDOMWindowExtensionGetFrame(emptyExt) == nullptr);
    Require(WKBundleDOMWindowExtensionGetScriptWorld(emptyExt) == nullptr);
    WKRelease(emptyExt);

    bool threw = false;
    try {
        WKBundleDOMWindowExtensionGetFrame(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKBundleDOMWindowExtensionGetScriptWorld(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

static void TestBundleNodeHandle() {
    Require(WKBundleNodeHandleGetTypeID() == 122);
    auto handle = NKWebKit::Make<NKWebKit::BundleNodeHandle>();
    const void* ref = handle.Get();
    Require(WKBundleNodeHandleCopyDocument(ref) == nullptr);
    Require(WKBundleNodeHandleCopyDocumentFrame(ref) == nullptr);
    Require(WKBundleNodeHandleCopyHTMLIFrameElementContentFrame(ref) == nullptr);

    auto doc = NKWebKit::Make<NKWebKit::BundleNodeHandle>();
    auto docFrame = NKWebKit::Make<NKWebKit::BundleFrame>();
    auto iframeContent = NKWebKit::Make<NKWebKit::BundleFrame>();

    handle->document = doc;
    handle->documentFrame = docFrame;
    handle->htmlIFrameElementContentFrame = iframeContent;

    auto* copiedDoc = WKBundleNodeHandleCopyDocument(ref);
    Require(copiedDoc == doc.Get());
    WKRelease(copiedDoc);

    auto* copiedDocFrame = WKBundleNodeHandleCopyDocumentFrame(ref);
    Require(copiedDocFrame == docFrame.Get());
    WKRelease(copiedDocFrame);

    auto* copiedIframe = WKBundleNodeHandleCopyHTMLIFrameElementContentFrame(ref);
    Require(copiedIframe == iframeContent.Get());
    WKRelease(copiedIframe);

    WKBundleNodeHandleSetHTMLInputElementAutoFillAvailable(ref, true);
    Require(handle->htmlInputElementAutoFillAvailable);
    WKBundleNodeHandleSetHTMLInputElementAutoFillAvailable(ref, false);
    Require(!handle->htmlInputElementAutoFillAvailable);

    bool threwSetterNull = false;
    try {
        WKBundleNodeHandleSetHTMLInputElementAutoFillAvailable(nullptr, true);
    } catch (const std::invalid_argument&) {
        threwSetterNull = true;
    }
    Require(threwSetterNull);

    bool threwSetterWrongType = false;
    try {
        WKBundleNodeHandleSetHTMLInputElementAutoFillAvailable(docFrame.Get(), true);
    } catch (const std::invalid_argument&) {
        threwSetterWrongType = true;
    }
    Require(threwSetterWrongType);

    Require(!handle->htmlInputElementAutoFilled);
    Require(!WKBundleNodeHandleGetHTMLInputElementLastChangeWasUserEdit(ref));
    Require(!WKBundleNodeHandleGetHTMLTextAreaElementLastChangeWasUserEdit(ref));
    Require(handle->htmlInputElementSpellcheckEnabled);
    Require(!handle->htmlInputElementAutoFilledAndViewable);
    Require(handle->htmlInputElementValue.Get() == nullptr);

    WKBundleNodeHandleSetHTMLInputElementAutoFilled(ref, true);
    Require(handle->htmlInputElementAutoFilled);

    WKBundleNodeHandleSetHTMLInputElementAutofilled(ref, false);
    Require(!handle->htmlInputElementAutoFilled);

    WKBundleNodeHandleSetHTMLInputElementAutoFilledAndViewable(ref, true);
    Require(handle->htmlInputElementAutoFilledAndViewable);
    WKBundleNodeHandleSetHTMLInputElementAutoFilledAndViewable(ref, false);
    Require(!handle->htmlInputElementAutoFilledAndViewable);

    WKBundleNodeHandleSetHTMLInputElementSpellcheckEnabled(ref, false);
    Require(!handle->htmlInputElementSpellcheckEnabled);
    WKBundleNodeHandleSetHTMLInputElementSpellcheckEnabled(ref, true);
    Require(handle->htmlInputElementSpellcheckEnabled);

    const void* val = WKStringCreateWithUTF8CString("test-user-value");
    WKBundleNodeHandleSetHTMLInputElementValueForUser(ref, val);
    Require(WKBundleNodeHandleGetHTMLInputElementLastChangeWasUserEdit(ref));
    Require(handle->htmlInputElementValue.Get() != nullptr);
    Require(WKStringIsEqualToUTF8CString(handle->htmlInputElementValue.Get(), "test-user-value"));
    WKRelease(val);

    WKBundleNodeHandleSetHTMLInputElementValueForUser(ref, nullptr);
    Require(handle->htmlInputElementValue.Get() == nullptr);
    Require(WKBundleNodeHandleGetHTMLInputElementLastChangeWasUserEdit(ref));

    auto requireThrows = [](auto&& fn) {
        bool threwEx = false;
        try {
            fn();
        } catch (const std::invalid_argument&) {
            threwEx = true;
        }
        Require(threwEx);
    };

    requireThrows([&] { WKBundleNodeHandleSetHTMLInputElementAutoFilled(nullptr, true); });
    requireThrows([&] { WKBundleNodeHandleSetHTMLInputElementAutoFilled(docFrame.Get(), true); });
    requireThrows([&] { WKBundleNodeHandleSetHTMLInputElementAutofilled(nullptr, true); });
    requireThrows([&] { WKBundleNodeHandleSetHTMLInputElementAutofilled(docFrame.Get(), true); });
    requireThrows([&] { WKBundleNodeHandleSetHTMLInputElementAutoFilledAndViewable(nullptr, true); });
    requireThrows([&] { WKBundleNodeHandleSetHTMLInputElementAutoFilledAndViewable(docFrame.Get(), true); });
    requireThrows([&] { WKBundleNodeHandleSetHTMLInputElementSpellcheckEnabled(nullptr, false); });
    requireThrows([&] { WKBundleNodeHandleSetHTMLInputElementSpellcheckEnabled(docFrame.Get(), false); });
    requireThrows([&] { WKBundleNodeHandleSetHTMLInputElementValueForUser(nullptr, nullptr); });
    requireThrows([&] { WKBundleNodeHandleSetHTMLInputElementValueForUser(docFrame.Get(), nullptr); });
    requireThrows([&] { WKBundleNodeHandleSetHTMLInputElementValueForUser(ref, docFrame.Get()); });
    requireThrows([&] { WKBundleNodeHandleGetHTMLInputElementLastChangeWasUserEdit(nullptr); });
    requireThrows([&] { WKBundleNodeHandleGetHTMLInputElementLastChangeWasUserEdit(docFrame.Get()); });
    requireThrows([&] { WKBundleNodeHandleGetHTMLTextAreaElementLastChangeWasUserEdit(nullptr); });
    requireThrows([&] { WKBundleNodeHandleGetHTMLTextAreaElementLastChangeWasUserEdit(docFrame.Get()); });

    bool threw = false;
    try {
        WKBundleNodeHandleCopyDocument(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

static void TestBundleFrameScroll() {
    Require(WKBundleFrameGetTypeID() == 118);
    auto frame = NKWebKit::Make<NKWebKit::BundleFrame>();
    const void* ref = frame.Get();

    auto cb = WKBundleFrameGetContentBounds(ref);
    Require(cb.origin.x == 0.0 && cb.size.width == 0.0);
    auto vcb = WKBundleFrameGetVisibleContentBounds(ref);
    Require(vcb.origin.x == 0.0 && vcb.size.width == 0.0);
    auto vcbes = WKBundleFrameGetVisibleContentBoundsExcludingScrollbars(ref);
    Require(vcbes.origin.x == 0.0 && vcbes.size.width == 0.0);
    auto so = WKBundleFrameGetScrollOffset(ref);
    Require(so.width == 0.0 && so.height == 0.0);
    Require(!WKBundleFrameHasHorizontalScrollbar(ref));
    Require(!WKBundleFrameHasVerticalScrollbar(ref));

    frame->contentBounds = NKWebKit::RectValue{{1.0, 2.0}, {800.0, 600.0}};
    frame->visibleContentBounds = NKWebKit::RectValue{{3.0, 4.0}, {400.0, 300.0}};
    frame->visibleContentBoundsExcludingScrollbars = NKWebKit::RectValue{{5.0, 6.0}, {390.0, 290.0}};
    frame->scrollOffset = NKWebKit::SizeValue{10.0, 20.0};
    frame->hasHorizontalScrollbar = true;
    frame->hasVerticalScrollbar = true;

    auto cb2 = WKBundleFrameGetContentBounds(ref);
    Require(cb2.origin.x == 1.0 && cb2.size.width == 800.0);
    auto vcb2 = WKBundleFrameGetVisibleContentBounds(ref);
    Require(vcb2.origin.x == 3.0 && vcb2.size.width == 400.0);
    auto vcbes2 = WKBundleFrameGetVisibleContentBoundsExcludingScrollbars(ref);
    Require(vcbes2.origin.x == 5.0 && vcbes2.size.width == 390.0);
    auto so2 = WKBundleFrameGetScrollOffset(ref);
    Require(so2.width == 10.0 && so2.height == 20.0);
    Require(WKBundleFrameHasHorizontalScrollbar(ref));
    Require(WKBundleFrameHasVerticalScrollbar(ref));

    bool threw = false;
    try {
        WKBundleFrameGetContentBounds(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

static void TestBundlePagination() {
    auto bundle = NKWebKit::Make<NKWebKit::Bundle>();
    auto frame = NKWebKit::Make<NKWebKit::BundleFrame>();
    const void* bundleRef = bundle.Get();
    const void* frameRef = frame.Get();

    Require(WKBundleNumberOfPages(bundleRef, frameRef, 800.0, 600.0) == 1);
    Require(WKBundleNumberOfPages(bundleRef, frameRef, 0.0, 600.0) == 0);
    Require(WKBundleNumberOfPages(bundleRef, frameRef, -10.0, 600.0) == 0);
    Require(WKBundleNumberOfPages(bundleRef, frameRef, 800.0, 0.0) == 0);
    Require(WKBundleNumberOfPages(bundleRef, frameRef, 800.0, -5.0) == 0);

    frame->numberOfPages = 7;
    Require(WKBundleNumberOfPages(bundleRef, frameRef, 1024.0, 768.0) == 7);

    Require(!WKBundleIsPageBoxVisible(bundleRef, frameRef, 0));
    Require(!WKBundleIsPageBoxVisible(bundleRef, frameRef, -1));
    Require(!WKBundleIsPageBoxVisible(bundleRef, frameRef, 100));

    frame->pageBoxVisibility = {true, false, true};
    Require(WKBundleIsPageBoxVisible(bundleRef, frameRef, 0));
    Require(!WKBundleIsPageBoxVisible(bundleRef, frameRef, 1));
    Require(WKBundleIsPageBoxVisible(bundleRef, frameRef, 2));
    Require(!WKBundleIsPageBoxVisible(bundleRef, frameRef, 3));
    Require(!WKBundleIsPageBoxVisible(bundleRef, frameRef, -1));

    bool threw = false;
    try {
        WKBundleNumberOfPages(nullptr, frameRef, 800.0, 600.0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKBundleNumberOfPages(bundleRef, nullptr, 800.0, 600.0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKBundleIsPageBoxVisible(nullptr, frameRef, 0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKBundleIsPageBoxVisible(bundleRef, nullptr, 0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKBundleNumberOfPages(frameRef, bundleRef, 800.0, 600.0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

static void TestBundleFrameForms() {
    auto frame = NKWebKit::Make<NKWebKit::BundleFrame>();
    const void* ref = frame.Get();

    Require(!WKBundleFrameContainsAnyFormElements(ref));
    Require(!WKBundleFrameContainsAnyFormControls(ref));

    frame->containsAnyFormElements = true;
    Require(WKBundleFrameContainsAnyFormElements(ref));
    Require(!WKBundleFrameContainsAnyFormControls(ref));

    frame->containsAnyFormControls = true;
    Require(WKBundleFrameContainsAnyFormElements(ref));
    Require(WKBundleFrameContainsAnyFormControls(ref));

    frame->containsAnyFormElements = false;
    Require(!WKBundleFrameContainsAnyFormElements(ref));
    Require(WKBundleFrameContainsAnyFormControls(ref));

    bool threw = false;
    try {
        WKBundleFrameContainsAnyFormElements(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKBundleFrameContainsAnyFormControls(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

static void TestBundleFrameActions() {
    auto frame = NKWebKit::Make<NKWebKit::BundleFrame>();
    const void* ref = frame.Get();

    Require(!frame->isFocused);
    Require(!frame->hasOpener);

    frame->hasOpener = true;
    WKBundleFrameClearOpener(ref);
    Require(!frame->hasOpener);

    WKBundleFrameFocus(ref);
    Require(frame->isFocused);

    bool threw = false;
    try {
        WKBundleFrameClearOpener(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKBundleFrameFocus(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        auto wrongObj = NKWebKit::Make<NKWebKit::String>();
        WKBundleFrameClearOpener(wrongObj.Get());
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        auto wrongObj = NKWebKit::Make<NKWebKit::String>();
        WKBundleFrameFocus(wrongObj.Get());
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

static void TestBundleHitTestResult() {
    Require(WKBundleHitTestResultGetTypeID() == 119);
    auto hit = NKWebKit::Make<NKWebKit::BundleHitTestResult>();
    const void* ref = hit.Get();

    Require(WKBundleHitTestResultCopyAbsoluteImageURL(ref) == nullptr);
    Require(WKBundleHitTestResultCopyAbsoluteLinkURL(ref) == nullptr);
    Require(WKBundleHitTestResultCopyAbsoluteMediaURL(ref) == nullptr);
    Require(WKBundleHitTestResultCopyAbsolutePDFURL(ref) == nullptr);
    auto* unsetLabel = WKBundleHitTestResultCopyLinkLabel(ref);
    Require(unsetLabel != nullptr);
    Require(WKStringIsEqualToUTF8CString(unsetLabel, ""));
    WKRelease(unsetLabel);
    auto* unsetTitle = WKBundleHitTestResultCopyLinkTitle(ref);
    Require(unsetTitle != nullptr);
    Require(WKStringIsEqualToUTF8CString(unsetTitle, ""));
    WKRelease(unsetTitle);
    auto* unsetSuggestedFilename = WKBundleHitTestResultCopyLinkSuggestedFilename(ref);
    Require(unsetSuggestedFilename != nullptr);
    Require(WKStringIsEqualToUTF8CString(unsetSuggestedFilename, ""));
    WKRelease(unsetSuggestedFilename);
    Require(!WKBundleHitTestResultGetIsSelected(ref));
    Require(WKBundleHitTestResultGetMediaType(ref) == 0);
    Require(!WKBundleHitTestResultIsDownloadableMedia(ref));
    Require(!WKBundleHitTestResultMediaHasAudio(ref));
    Require(!WKBundleHitTestResultMediaIsInFullscreen(ref));

    hit->absoluteImageURL = NKWebKit::Make<NKWebKit::URL>("https://example.com/img.png");
    hit->absoluteLinkURL = NKWebKit::Make<NKWebKit::URL>("https://example.com/link");
    hit->absoluteMediaURL = NKWebKit::Make<NKWebKit::URL>("https://example.com/media.mp4");
    hit->absolutePDFURL = NKWebKit::Make<NKWebKit::URL>("https://example.com/doc.pdf");
    hit->linkLabel = NKWebKit::String::FromUtf8("Example Link");
    hit->linkTitle = NKWebKit::String::FromUtf8("Example Title");

    auto* imgUrl = WKBundleHitTestResultCopyAbsoluteImageURL(ref);
    Require(imgUrl != nullptr);
    auto* imgStr = WKURLCopyString(imgUrl);
    Require(WKStringIsEqualToUTF8CString(imgStr, "https://example.com/img.png"));
    WKRelease(imgStr);
    WKRelease(imgUrl);

    auto* linkUrl = WKBundleHitTestResultCopyAbsoluteLinkURL(ref);
    Require(linkUrl != nullptr);
    auto* linkStr = WKURLCopyString(linkUrl);
    Require(WKStringIsEqualToUTF8CString(linkStr, "https://example.com/link"));
    WKRelease(linkStr);
    WKRelease(linkUrl);

    auto* mediaUrl = WKBundleHitTestResultCopyAbsoluteMediaURL(ref);
    Require(mediaUrl != nullptr);
    auto* mediaStr = WKURLCopyString(mediaUrl);
    Require(WKStringIsEqualToUTF8CString(mediaStr, "https://example.com/media.mp4"));
    WKRelease(mediaStr);
    WKRelease(mediaUrl);

    auto* pdfUrl = WKBundleHitTestResultCopyAbsolutePDFURL(ref);
    Require(pdfUrl != nullptr);
    auto* pdfStr = WKURLCopyString(pdfUrl);
    Require(WKStringIsEqualToUTF8CString(pdfStr, "https://example.com/doc.pdf"));
    WKRelease(pdfStr);
    WKRelease(pdfUrl);

    auto* label = WKBundleHitTestResultCopyLinkLabel(ref);
    Require(label != nullptr);
    Require(WKStringIsEqualToUTF8CString(label, "Example Link"));
    WKRelease(label);

    auto* title = WKBundleHitTestResultCopyLinkTitle(ref);
    Require(title != nullptr);
    Require(WKStringIsEqualToUTF8CString(title, "Example Title"));
    WKRelease(title);

    hit->linkSuggestedFilename = NKWebKit::String::FromUtf8("example_file.pdf");
    hit->isSelected = true;
    hit->mediaType = 1;
    hit->isDownloadableMedia = true;
    hit->mediaHasAudio = true;
    hit->mediaIsInFullscreen = true;

    auto* suggestedFilename = WKBundleHitTestResultCopyLinkSuggestedFilename(ref);
    Require(suggestedFilename != nullptr);
    Require(WKStringIsEqualToUTF8CString(suggestedFilename, "example_file.pdf"));
    WKRelease(suggestedFilename);
    Require(WKBundleHitTestResultGetIsSelected(ref));
    Require(WKBundleHitTestResultGetMediaType(ref) == 1);
    Require(WKBundleHitTestResultIsDownloadableMedia(ref));
    Require(WKBundleHitTestResultMediaHasAudio(ref));
    Require(WKBundleHitTestResultMediaIsInFullscreen(ref));

    Require(WKBundleHitTestResultCopyNodeHandle(ref) == nullptr);
    Require(WKBundleHitTestResultCopyURLElementHandle(ref) == nullptr);
    Require(WKBundleHitTestResultCopyImage(ref) == nullptr);
    Require(WKBundleHitTestResultGetFrame(ref) == nullptr);
    Require(WKBundleHitTestResultGetTargetFrame(ref) == nullptr);
    auto defaultRect = WKBundleHitTestResultGetImageRect(ref);
    Require(defaultRect.origin.x == 0.0 && defaultRect.size.width == 0.0);

    auto node = NKWebKit::Make<NKWebKit::BundleNodeHandle>();
    auto urlElem = NKWebKit::Make<NKWebKit::BundleNodeHandle>();
    auto testFrame = NKWebKit::Make<NKWebKit::BundleFrame>();
    auto testTargetFrame = NKWebKit::Make<NKWebKit::BundleFrame>();
    auto testImage = NKWebKit::Make<NKWebKit::Image>(64, 48);
    hit->nodeHandle = node;
    hit->urlElementHandle = urlElem;
    hit->frame = testFrame;
    hit->targetFrame = testTargetFrame;
    hit->image = testImage;
    hit->imageRect = NKWebKit::RectValue{{10.0, 20.0}, {30.0, 40.0}};

    auto* copiedNode = WKBundleHitTestResultCopyNodeHandle(ref);
    Require(copiedNode == node.Get());
    WKRelease(copiedNode);

    auto* copiedUrlElem = WKBundleHitTestResultCopyURLElementHandle(ref);
    Require(copiedUrlElem == urlElem.Get());
    WKRelease(copiedUrlElem);

    Require(WKBundleHitTestResultGetFrame(ref) == testFrame.Get());
    Require(WKBundleHitTestResultGetTargetFrame(ref) == testTargetFrame.Get());

    auto* copiedImage = WKBundleHitTestResultCopyImage(ref);
    Require(copiedImage == testImage.Get());
    WKRelease(copiedImage);

    auto rect = WKBundleHitTestResultGetImageRect(ref);
    Require(rect.origin.x == 10.0 && rect.origin.y == 20.0);
    Require(rect.size.width == 30.0 && rect.size.height == 40.0);

    auto frame = NKWebKit::Make<NKWebKit::BundleFrame>();
    auto* createdHit = WKBundleFrameCreateHitTestResult(frame.Get(), NKWebKit::PointValue{15.0, 25.0});
    Require(createdHit != nullptr);
    Require(WKGetTypeID(createdHit) == WKBundleHitTestResultGetTypeID());
    Require(WKBundleHitTestResultGetFrame(createdHit) == frame.Get());
    Require(WKBundleHitTestResultGetTargetFrame(createdHit) == nullptr);
    Require(WKBundleHitTestResultCopyImage(createdHit) == nullptr);
    auto* hitNode = WKBundleHitTestResultCopyNodeHandle(createdHit);
    Require(hitNode != nullptr);
    auto* hitFrame = WKBundleNodeHandleCopyDocumentFrame(hitNode);
    Require(hitFrame == frame.Get());
    WKRelease(hitFrame);
    WKRelease(hitNode);
    Require(WKBundleHitTestResultCopyURLElementHandle(createdHit) == nullptr);
    auto createdRect = WKBundleHitTestResultGetImageRect(createdHit);
    Require(createdRect.origin.x == 15.0 && createdRect.origin.y == 25.0);
    WKRelease(createdHit);

    bool frameThrew = false;
    try {
        WKBundleFrameCreateHitTestResult(nullptr, NKWebKit::PointValue{0.0, 0.0});
    } catch (const std::invalid_argument&) {
        frameThrew = true;
    }
    Require(frameThrew);

    bool threw = false;
    try {
        WKBundleHitTestResultCopyLinkLabel(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKBundleHitTestResultCopyLinkSuggestedFilename(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKBundleHitTestResultGetIsSelected(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKBundleHitTestResultGetMediaType(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKBundleHitTestResultIsDownloadableMedia(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKBundleHitTestResultMediaHasAudio(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKBundleHitTestResultMediaIsInFullscreen(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKBundleHitTestResultCopyImage(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKBundleHitTestResultGetFrame(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKBundleHitTestResultGetTargetFrame(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKBundleHitTestResultCopyImage(frame.Get());
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKBundleHitTestResultGetFrame(frame.Get());
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKBundleHitTestResultGetTargetFrame(frame.Get());
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

static void TestDownload() {
    Require(WKDownloadGetTypeID() == 52);
    auto download = NKWebKit::Make<NKWebKit::Download>();
    const void* ref = download.Get();

    Require(WKDownloadGetWasUserInitiated(ref));
    auto* initialRequest = WKDownloadCopyRequest(ref);
    Require(initialRequest != nullptr);
    Require(WKGetTypeID(initialRequest) == WKURLRequestGetTypeID());
    Require(WKURLRequestCopyURL(initialRequest) == nullptr);
    WKRelease(initialRequest);
    Require(WKDownloadGetOriginatingPage(ref) == nullptr);
    Require(WKDownloadGetID(ref) == 0);
    Require(WKDownloadGetResumeData(ref) == nullptr);

    auto* initialChain = WKDownloadCopyRedirectChain(ref);
    Require(initialChain != nullptr);
    Require(WKGetTypeID(initialChain) == WKArrayGetTypeID());
    Require(WKArrayGetSize(initialChain) == 0);
    WKRelease(initialChain);

    download->id = 987654321ULL;
    Require(WKDownloadGetID(ref) == 987654321ULL);

    auto dummyResume = NKWebKit::Make<NKWebKit::Data>(std::vector<std::uint8_t>{10, 20, 30});
    download->resumeData = dummyResume;
    auto* resumeData = WKDownloadGetResumeData(ref);
    Require(resumeData != nullptr);
    Require(WKGetTypeID(resumeData) == WKDataGetTypeID());

    auto dummyChain = NKWebKit::Make<NKWebKit::Array>();
    auto itemStr = NKWebKit::Make<NKWebKit::String>(std::u16string(u"https://example.com/redirect"));
    dummyChain->elements.push_back(std::move(itemStr));
    download->redirectChain = dummyChain;
    auto* chain = WKDownloadCopyRedirectChain(ref);
    Require(chain != nullptr);
    Require(WKGetTypeID(chain) == WKArrayGetTypeID());
    Require(WKArrayGetSize(chain) == 1);
    WKRelease(chain);

    download->wasUserInitiated = false;
    Require(!WKDownloadGetWasUserInitiated(ref));
    download->wasUserInitiated = true;
    Require(WKDownloadGetWasUserInitiated(ref));

    auto dummyReq = NKWebKit::Make<NKWebKit::Data>(std::vector<std::uint8_t>{1, 2, 3});
    download->request = std::move(dummyReq);
    auto* req = WKDownloadCopyRequest(ref);
    Require(req != nullptr);
    Require(WKGetTypeID(req) == WKDataGetTypeID());
    WKRelease(req);

    bool threw = false;
    try {
        WKDownloadGetWasUserInitiated(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKDownloadGetID(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKDownloadGetResumeData(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKDownloadCopyRedirectChain(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    Require(!download->isCancelled);
    WKDownloadCancel(ref);
    Require(download->isCancelled);

    threw = false;
    try {
        WKDownloadCancel(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

static void RequireEmptyStringCopy(const void* string, int line) {
    Check(string != nullptr, line);
    Check(WKGetTypeID(string) == WKStringGetTypeID(), line);
    Check(WKStringIsEmpty(string), line);
    Check(!static_cast<const NKWebKit::String*>(string)->null, line);
    WKRelease(string);
}

static void TestAXObject() {
    Require(WKAXObjectGetTypeID() == 132);
    auto ax = NKWebKit::Make<NKWebKit::AccessibilityObject>();
    const void* ref = ax.Get();

    RequireEmptyStringCopy(WKAXObjectCopyTitle(ref), __LINE__);
    RequireEmptyStringCopy(WKAXObjectCopyDescription(ref), __LINE__);
    RequireEmptyStringCopy(WKAXObjectCopyHelpText(ref), __LINE__);
    RequireEmptyStringCopy(WKAXObjectCopyURL(ref), __LINE__);

    ax->title = NKWebKit::Make<NKWebKit::String>();
    ax->description = NKWebKit::Make<NKWebKit::String>();
    ax->helpText = NKWebKit::Make<NKWebKit::String>();
    ax->url = NKWebKit::Make<NKWebKit::String>();
    RequireEmptyStringCopy(WKAXObjectCopyTitle(ref), __LINE__);
    RequireEmptyStringCopy(WKAXObjectCopyDescription(ref), __LINE__);
    RequireEmptyStringCopy(WKAXObjectCopyHelpText(ref), __LINE__);
    RequireEmptyStringCopy(WKAXObjectCopyURL(ref), __LINE__);

    ax->title = NKWebKit::String::FromUtf8("Submit Button");
    ax->description = NKWebKit::String::FromUtf8("Submits the form");
    ax->helpText = NKWebKit::String::FromUtf8("Click to send your input");
    ax->url = NKWebKit::String::FromUtf8("https://example.com/action");

    auto* title = WKAXObjectCopyTitle(ref);
    Require(title != nullptr);
    Require(title != static_cast<const NKWebKit::Object*>(ax->title.Get()));
    Require(WKStringIsEqualToUTF8CString(title, "Submit Button"));
    WKRelease(title);

    auto* desc = WKAXObjectCopyDescription(ref);
    Require(desc != nullptr);
    Require(WKStringIsEqualToUTF8CString(desc, "Submits the form"));
    WKRelease(desc);

    auto* help = WKAXObjectCopyHelpText(ref);
    Require(help != nullptr);
    Require(WKStringIsEqualToUTF8CString(help, "Click to send your input"));
    WKRelease(help);

    auto* url = WKAXObjectCopyURL(ref);
    Require(url != nullptr);
    Require(WKGetTypeID(url) == WKStringGetTypeID());
    Require(WKStringIsEqualToUTF8CString(url, "https://example.com/action"));
    WKRelease(url);

    bool threw = false;
    try {
        WKAXObjectCopyTitle(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

static void TestPopupMenuItem() {
    Require(WKPopupMenuItemGetTypeID() == 131);
    auto item = NKWebKit::Make<NKWebKit::PopupMenuItem>();
    const void* ref = item.Get();

    Require(WKPopupMenuItemIsEnabled(ref));
    Require(WKPopupMenuItemIsItem(ref));
    Require(!WKPopupMenuItemIsSeparator(ref));
    RequireEmptyStringCopy(WKPopupMenuItemCopyText(ref), __LINE__);
    item->text = NKWebKit::Make<NKWebKit::String>();
    RequireEmptyStringCopy(WKPopupMenuItemCopyText(ref), __LINE__);

    item->text = NKWebKit::String::FromUtf8("Option 1");
    auto* text = WKPopupMenuItemCopyText(ref);
    Require(text != nullptr);
    Require(text != static_cast<const NKWebKit::Object*>(item->text.Get()));
    Require(WKStringIsEqualToUTF8CString(text, "Option 1"));
    WKRelease(text);

    item->enabled = false;
    Require(!WKPopupMenuItemIsEnabled(ref));
    Require(WKPopupMenuItemIsItem(ref));
    Require(!WKPopupMenuItemIsSeparator(ref));

    item->enabled = true;
    item->isItem = false;
    Require(WKPopupMenuItemIsEnabled(ref));
    Require(!WKPopupMenuItemIsItem(ref));
    Require(!WKPopupMenuItemIsSeparator(ref));

    item->isItem = true;
    item->isSeparator = true;
    Require(WKPopupMenuItemIsEnabled(ref));
    Require(WKPopupMenuItemIsItem(ref));
    Require(WKPopupMenuItemIsSeparator(ref));

    bool threw = false;
    try {
        WKPopupMenuItemIsEnabled(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

static void TestMediaSessionMetadata() {
    Require(WKMediaSessionMetadataGetTypeID() == static_cast<std::uint32_t>(NKWebKit::ObjectType::MediaSessionMetadata));
    auto meta = NKWebKit::Make<NKWebKit::MediaSessionMetadata>();
    const void* ref = meta.Get();
    Require(WKGetTypeID(ref) == WKMediaSessionMetadataGetTypeID());

    auto* unsetTitle = WKMediaSessionMetadataCopyTitle(ref);
    Require(unsetTitle != nullptr);
    Require(WKStringGetLength(unsetTitle) == 0);
    WKRelease(unsetTitle);

    auto* unsetAlbum = WKMediaSessionMetadataCopyAlbum(ref);
    Require(unsetAlbum != nullptr);
    Require(WKStringGetLength(unsetAlbum) == 0);
    WKRelease(unsetAlbum);

    auto* unsetArtist = WKMediaSessionMetadataCopyArtist(ref);
    Require(unsetArtist != nullptr);
    Require(WKStringGetLength(unsetArtist) == 0);
    WKRelease(unsetArtist);

    Require(WKMediaSessionMetadataCopyArtworkURL(ref) == nullptr);

    meta->title = NKWebKit::String::FromUtf8("Test Song");
    meta->album = NKWebKit::String::FromUtf8("Test Album");
    meta->artist = NKWebKit::String::FromUtf8("Test Artist");
    meta->artworkURL = NKWebKit::Make<NKWebKit::URL>("https://example.com/artwork.jpg");

    auto* title = WKMediaSessionMetadataCopyTitle(ref);
    Require(title != nullptr);
    Require(WKStringIsEqualToUTF8CString(title, "Test Song"));
    WKRelease(title);

    auto* album = WKMediaSessionMetadataCopyAlbum(ref);
    Require(album != nullptr);
    Require(WKStringIsEqualToUTF8CString(album, "Test Album"));
    WKRelease(album);

    auto* artist = WKMediaSessionMetadataCopyArtist(ref);
    Require(artist != nullptr);
    Require(WKStringIsEqualToUTF8CString(artist, "Test Artist"));
    WKRelease(artist);

    auto* artworkURL = WKMediaSessionMetadataCopyArtworkURL(ref);
    Require(artworkURL != nullptr);
    Require(WKGetTypeID(artworkURL) == WKURLGetTypeID());
    auto* urlStr = WKURLCopyString(artworkURL);
    Require(WKStringIsEqualToUTF8CString(urlStr, "https://example.com/artwork.jpg"));
    WKRelease(urlStr);
    WKRelease(artworkURL);

    bool threw = false;
    try {
        WKMediaSessionMetadataCopyTitle(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKMediaSessionMetadataCopyAlbum(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKMediaSessionMetadataCopyArtist(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKMediaSessionMetadataCopyArtworkURL(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    auto wrongObj = NKWebKit::Make<NKWebKit::String>();
    threw = false;
    try {
        WKMediaSessionMetadataCopyTitle(wrongObj.Get());
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

static void TestOpenPanelResultListener() {
    Require(WKOpenPanelResultListenerGetTypeID() == 57);

    auto listener = NKWebKit::Make<NKWebKit::OpenPanelResultListener>();
    const void* ref = listener.Get();

    Require(!listener->cancelled);
    Require(listener->chosenFiles.empty());

    WKOpenPanelResultListenerCancel(ref);
    Require(listener->cancelled);

    auto urlObj = NKWebKit::Make<NKWebKit::URL>("file:///path/to/file.txt");
    const void* urlValues[] = { urlObj.Get() };
    const void* fileArray = WKArrayCreate(urlValues, 1);

    WKOpenPanelResultListenerChooseFiles(ref, fileArray, nullptr);
    Require(!listener->cancelled);
    Require(listener->chosenFiles.size() == 1);
    Require(listener->chosenFiles[0]->Utf8() == "/path/to/file.txt");
    WKRelease(fileArray);

    WKOpenPanelResultListenerChooseFiles(ref, nullptr, nullptr);
    Require(listener->chosenFiles.empty());

    bool threw = false;
    try {
        WKOpenPanelResultListenerCancel(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKOpenPanelResultListenerChooseFiles(nullptr, nullptr, nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

static const void* MakeProtectionSpace(const char* host, int port, NKWebKit::ProtectionSpaceServerType serverType, const char* realm, NKWebKit::ProtectionSpaceAuthenticationScheme scheme) {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::ProtectionSpace>(NKWebKit::String::FromUtf8(host), port, serverType, NKWebKit::String::FromUtf8(realm), scheme));
}

static void TestProtectionSpace() {
    using Server = NKWebKit::ProtectionSpaceServerType;
    using Scheme = NKWebKit::ProtectionSpaceAuthenticationScheme;

    auto* space = MakeProtectionSpace("example.com", 8443, Server::HTTPS, "Private Area", Scheme::HTTPBasic);
    Require(WKGetTypeID(space) == WKProtectionSpaceGetTypeID());
    auto* host = WKProtectionSpaceCopyHost(space);
    Require(WKStringIsEqualToUTF8CString(host, "example.com"));
    WKRelease(host);
    auto* realm = WKProtectionSpaceCopyRealm(space);
    Require(WKStringIsEqualToUTF8CString(realm, "Private Area"));
    WKRelease(realm);
    Require(WKProtectionSpaceGetPort(space) == 8443);
    Require(WKProtectionSpaceGetServerType(space) == 2);
    Require(WKProtectionSpaceGetAuthenticationScheme(space) == 2);
    Require(!WKProtectionSpaceGetIsProxy(space));
    Require(WKProtectionSpaceGetReceivesCredentialSecurely(space));
    Require(WKProtectionSpaceCopyCertificateInfo(space) == nullptr);
    WKRelease(space);

    const Server servers[] = {Server::HTTP, Server::HTTPS, Server::FTP, Server::FTPS, Server::ProxyHTTP, Server::ProxyHTTPS, Server::ProxyFTP, Server::ProxySOCKS};
    const bool proxies[] = {false, false, false, false, true, true, true, true};
    const bool secure[] = {false, true, false, true, false, true, false, false};
    for (int index = 0; index < 8; ++index) {
        auto* typed = MakeProtectionSpace("h", 1, servers[index], "r", Scheme::Default);
        Require(WKProtectionSpaceGetServerType(typed) == static_cast<std::uint32_t>(index + 1));
        Require(WKProtectionSpaceGetIsProxy(typed) == proxies[index]);
        Require(WKProtectionSpaceGetReceivesCredentialSecurely(typed) == secure[index]);
        WKRelease(typed);
    }

    const Scheme schemes[] = {Scheme::Default, Scheme::HTTPBasic, Scheme::HTTPDigest, Scheme::HTMLForm, Scheme::NTLM, Scheme::Negotiate, Scheme::ClientCertificateRequested, Scheme::ServerTrustEvaluationRequested, Scheme::OAuth};
    for (int index = 0; index < 9; ++index) {
        auto* typed = MakeProtectionSpace("h", 1, Server::HTTP, "r", schemes[index]);
        Require(WKProtectionSpaceGetAuthenticationScheme(typed) == static_cast<std::uint32_t>(index + 1));
        Require(WKProtectionSpaceGetReceivesCredentialSecurely(typed) == (schemes[index] == Scheme::HTTPDigest));
        WKRelease(typed);
    }

    auto* unknown = MakeProtectionSpace("h", 1, Server::HTTP, "r", Scheme::Unknown);
    Require(WKProtectionSpaceGetAuthenticationScheme(unknown) == 100);
    WKRelease(unknown);
    auto* outOfRange = MakeProtectionSpace("h", 1, static_cast<Server>(0), "r", static_cast<Scheme>(42));
    Require(WKProtectionSpaceGetServerType(outOfRange) == 1);
    Require(WKProtectionSpaceGetAuthenticationScheme(outOfRange) == 100);
    WKRelease(outOfRange);

    auto* empty = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::ProtectionSpace>());
    auto* emptyHost = WKProtectionSpaceCopyHost(empty);
    Require(WKStringIsEmpty(emptyHost));
    WKRelease(emptyHost);
    auto* emptyRealm = WKProtectionSpaceCopyRealm(empty);
    Require(WKStringIsEmpty(emptyRealm));
    WKRelease(emptyRealm);
    Require(WKProtectionSpaceGetPort(empty) == 0);
    Require(WKProtectionSpaceGetServerType(empty) == 1);
    Require(WKProtectionSpaceGetAuthenticationScheme(empty) == 1);
    Require(!WKProtectionSpaceGetIsProxy(empty));
    Require(!WKProtectionSpaceGetReceivesCredentialSecurely(empty));
    Require(WKProtectionSpaceCopyCertificateInfo(empty) == nullptr);
    WKRelease(empty);

    auto certInfo = NKWebKit::Make<NKWebKit::CertificateInfo>();
    auto* spaceWithCert = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::ProtectionSpace>(
        NKWebKit::String::FromUtf8("secure.example.com"), 443, Server::HTTPS, NKWebKit::String::FromUtf8("Secure Realm"), Scheme::ServerTrustEvaluationRequested, certInfo));
    auto* copiedCert = WKProtectionSpaceCopyCertificateInfo(spaceWithCert);
    Require(copiedCert == NKWebKit::ToRef(certInfo));
    WKRelease(copiedCert);
    WKRelease(spaceWithCert);

    auto* notSpace = NKWebKit::ToRef(NKWebKit::String::FromUtf8("not a protection space"));
    bool threw = false;
    try {
        WKProtectionSpaceGetPort(notSpace);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKProtectionSpaceCopyCertificateInfo(notSpace);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
    WKRelease(notSpace);

    threw = false;
    try {
        WKProtectionSpaceCopyHost(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKProtectionSpaceCopyCertificateInfo(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

static void TestPermissionRequests() {
    Require(WKGeolocationPermissionRequestGetTypeID() == 61);
    Require(WKNotificationPermissionRequestGetTypeID() == 78);

    int geoCalls = 0;
    bool geoDecision = false;
    auto geoAllow = NKWebKit::Make<NKWebKit::GeolocationPermissionRequest>([&](bool res) {
        geoCalls++;
        geoDecision = res;
    });
    Require(geoAllow->state == NKWebKit::GeolocationPermissionRequest::State::Pending);
    WKGeolocationPermissionRequestAllow(geoAllow.Get());
    Require(geoAllow->state == NKWebKit::GeolocationPermissionRequest::State::Allowed);
    Require(geoCalls == 1);
    Require(geoDecision);

    WKGeolocationPermissionRequestAllow(geoAllow.Get());
    Require(geoCalls == 1);

    geoCalls = 0;
    auto geoDeny = NKWebKit::Make<NKWebKit::GeolocationPermissionRequest>([&](bool res) {
        geoCalls++;
        geoDecision = res;
    });
    WKGeolocationPermissionRequestDeny(geoDeny.Get());
    Require(geoDeny->state == NKWebKit::GeolocationPermissionRequest::State::Denied);
    Require(geoCalls == 1);
    Require(!geoDecision);

    int notifCalls = 0;
    bool notifDecision = false;
    auto notifAllow = NKWebKit::Make<NKWebKit::NotificationPermissionRequest>([&](bool res) {
        notifCalls++;
        notifDecision = res;
    });
    Require(notifAllow->state == NKWebKit::NotificationPermissionRequest::State::Pending);
    WKNotificationPermissionRequestAllow(notifAllow.Get());
    Require(notifAllow->state == NKWebKit::NotificationPermissionRequest::State::Allowed);
    Require(notifCalls == 1);
    Require(notifDecision);

    WKNotificationPermissionRequestAllow(notifAllow.Get());
    Require(notifCalls == 1);

    notifCalls = 0;
    auto notifDeny = NKWebKit::Make<NKWebKit::NotificationPermissionRequest>([&](bool res) {
        notifCalls++;
        notifDecision = res;
    });
    WKNotificationPermissionRequestDeny(notifDeny.Get());
    Require(notifDeny->state == NKWebKit::NotificationPermissionRequest::State::Denied);
    Require(notifCalls == 1);
    Require(!notifDecision);

    bool threw = false;
    try {
        WKGeolocationPermissionRequestAllow(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKGeolocationPermissionRequestDeny(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKNotificationPermissionRequestAllow(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKNotificationPermissionRequestDeny(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    auto dummy = NKWebKit::Make<NKWebKit::URL>("https://example.com");
    threw = false;
    try {
        WKGeolocationPermissionRequestAllow(dummy.Get());
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKNotificationPermissionRequestAllow(dummy.Get());
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

static void TestFrameHandle() {
    auto* handle = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::FrameHandle>(0x0123456789ABCDEFull));
    Require(WKGetTypeID(handle) == WKFrameHandleGetTypeID());
    Require(WKFrameHandleGetFrameID(handle) == 0x0123456789ABCDEFull);
    WKRelease(handle);

    auto* zero = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::FrameHandle>());
    Require(WKFrameHandleGetFrameID(zero) == 0);
    WKRelease(zero);

    auto* maximum = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::FrameHandle>(UINT64_MAX));
    Require(WKFrameHandleGetFrameID(maximum) == UINT64_MAX);
    WKRelease(maximum);

    auto* notHandle = NKWebKit::ToRef(NKWebKit::String::FromUtf8("not a frame handle"));
    bool threw = false;
    try {
        WKFrameHandleGetFrameID(notHandle);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
    WKRelease(notHandle);

    threw = false;
    try {
        WKFrameHandleGetFrameID(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

template<typename Function>
static bool ThrowsOpenPanel(Function function, const void* ref) {
    try {
        function(ref);
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

template<typename Function>
static bool ThrowsOpenPanelCopy(Function function, const void* ref) {
    try {
        function(ref);
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

static void TestOpenPanelParameters() {
    using Strings = std::vector<NKWebKit::Retained<NKWebKit::String>>;
    auto* parameters = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::OpenPanelParameters>(
        true, true,
        Strings{NKWebKit::String::FromUtf8("Image/PNG"), NKWebKit::String::FromUtf8("image/png"), NKWebKit::String::FromUtf8("TEXT/*")},
        Strings{NKWebKit::String::FromUtf8(".txt"), NKWebKit::String::FromUtf8("PNG"), NKWebKit::String::FromUtf8(".unknown")},
        Strings{NKWebKit::String::FromUtf8("/tmp/a.txt"), NKWebKit::String::FromUtf8("/tmp/b.txt"), NKWebKit::String::FromUtf8("/tmp/c.txt")}));
    Require(WKGetTypeID(parameters) == WKOpenPanelParametersGetTypeID());
    Require(WKOpenPanelParametersGetAllowsDirectories(parameters));
    Require(WKOpenPanelParametersGetAllowsMultipleFiles(parameters));

    auto* mimeTypes = WKOpenPanelParametersCopyAcceptedMIMETypes(parameters);
    Require(WKGetTypeID(mimeTypes) == WKArrayGetTypeID());
    Require(WKArrayGetSize(mimeTypes) == 3);
    Require(WKStringIsEqualToUTF8CString(WKArrayGetItemAtIndex(mimeTypes, 0), "Image/PNG"));
    Require(WKStringIsEqualToUTF8CString(WKArrayGetItemAtIndex(mimeTypes, 1), "image/png"));
    Require(WKStringIsEqualToUTF8CString(WKArrayGetItemAtIndex(mimeTypes, 2), "TEXT/*"));
    WKRelease(mimeTypes);

    auto* allowedMime = WKOpenPanelParametersCopyAllowedMIMETypes(parameters);
    Require(WKGetTypeID(allowedMime) == WKArrayGetTypeID());
    Require(WKArrayGetSize(allowedMime) == 3);
    Require(WKStringIsEqualToUTF8CString(WKArrayGetItemAtIndex(allowedMime, 0), "image/png"));
    Require(WKStringIsEqualToUTF8CString(WKArrayGetItemAtIndex(allowedMime, 1), "text/*"));
    Require(WKStringIsEqualToUTF8CString(WKArrayGetItemAtIndex(allowedMime, 2), "text/plain"));
    WKRelease(allowedMime);

    auto* extensions = WKOpenPanelParametersCopyAcceptedFileExtensions(parameters);
    Require(WKArrayGetSize(extensions) == 3);
    Require(WKStringIsEqualToUTF8CString(WKArrayGetItemAtIndex(extensions, 0), ".txt"));
    Require(WKStringIsEqualToUTF8CString(WKArrayGetItemAtIndex(extensions, 1), "PNG"));
    Require(WKStringIsEqualToUTF8CString(WKArrayGetItemAtIndex(extensions, 2), ".unknown"));
    WKRelease(extensions);

    auto* selected = WKOpenPanelParametersCopySelectedFileNames(parameters);
    Require(WKArrayGetSize(selected) == 3);
    Require(WKStringIsEqualToUTF8CString(WKArrayGetItemAtIndex(selected, 2), "/tmp/c.txt"));
    WKRelease(selected);
    WKRelease(parameters);

    auto* empty = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::OpenPanelParameters>());
    Require(!WKOpenPanelParametersGetAllowsDirectories(empty));
    Require(!WKOpenPanelParametersGetAllowsMultipleFiles(empty));
    auto* none = WKOpenPanelParametersCopyAcceptedMIMETypes(empty);
    Require(WKArrayGetSize(none) == 0);
    WKRelease(none);
    none = WKOpenPanelParametersCopyAllowedMIMETypes(empty);
    Require(WKArrayGetSize(none) == 0);
    WKRelease(none);
    none = WKOpenPanelParametersCopyAcceptedFileExtensions(empty);
    Require(WKArrayGetSize(none) == 0);
    WKRelease(none);
    none = WKOpenPanelParametersCopySelectedFileNames(empty);
    Require(WKArrayGetSize(none) == 0);
    WKRelease(none);
    WKRelease(empty);

    auto* withNull = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::OpenPanelParameters>(false, false, Strings{nullptr}, Strings{}, Strings{}));
    auto* nullTypes = WKOpenPanelParametersCopyAcceptedMIMETypes(withNull);
    Require(WKArrayGetSize(nullTypes) == 1);
    Require(WKStringIsEmpty(WKArrayGetItemAtIndex(nullTypes, 0)));
    WKRelease(nullTypes);
    WKRelease(withNull);

    auto* notParameters = NKWebKit::ToRef(NKWebKit::String::FromUtf8("not parameters"));
    Require(ThrowsOpenPanel(WKOpenPanelParametersGetAllowsDirectories, notParameters));
    Require(ThrowsOpenPanel(WKOpenPanelParametersGetAllowsMultipleFiles, nullptr));
    Require(ThrowsOpenPanelCopy(WKOpenPanelParametersCopyAcceptedMIMETypes, notParameters));
    Require(ThrowsOpenPanelCopy(WKOpenPanelParametersCopyAllowedMIMETypes, notParameters));
    Require(ThrowsOpenPanelCopy(WKOpenPanelParametersCopyAllowedMIMETypes, nullptr));
    Require(ThrowsOpenPanelCopy(WKOpenPanelParametersCopyAcceptedFileExtensions, nullptr));
    Require(ThrowsOpenPanelCopy(WKOpenPanelParametersCopySelectedFileNames, nullptr));
    WKRelease(notParameters);
}

static void TestNotification() {
    Require(WKNotificationGetTypeID() == 76);

    {
        auto fresh = NKWebKit::Make<NKWebKit::Notification>();
        auto other = NKWebKit::Make<NKWebKit::Notification>();
        const void* freshRef = NKWebKit::ToRef(fresh);
        const void* otherRef = NKWebKit::ToRef(other);
        auto* freshDir = WKNotificationCopyDir(freshRef);
        Require(WKGetTypeID(freshDir) == 21);
        Require(WKStringIsEqualToUTF8CString(freshDir, "auto"));
        auto* againDir = WKNotificationCopyDir(freshRef);
        Require(againDir != freshDir);
        Require(WKStringIsEqualToUTF8CString(againDir, "auto"));
        WKRelease(againDir);
        WKRelease(freshDir);
        const std::uint64_t freshID = WKNotificationGetID(freshRef);
        Require(freshID != 0);
        Require(freshID != std::numeric_limits<std::uint64_t>::max());
        Require(WKNotificationGetID(otherRef) == freshID + 1);
        Require(WKNotificationGetID(freshRef) == freshID);
        WKRelease(otherRef);
        WKRelease(freshRef);
    }

    auto notif = NKWebKit::Make<NKWebKit::Notification>();
    notif->title = u"Alert";
    notif->body = u"Something happened";
    notif->iconURL = u"https://example.com/icon.png";
    notif->tag = u"tag1";
    notif->lang = u"en-US";
    notif->dir = NKWebKit::NotificationDirection::Ltr;
    notif->notificationID = 42;

    const void* ref = NKWebKit::ToRef(notif);

    auto* title = WKNotificationCopyTitle(ref);
    Require(WKStringIsEqualToUTF8CString(title, "Alert"));
    WKRelease(title);

    auto* body = WKNotificationCopyBody(ref);
    Require(WKStringIsEqualToUTF8CString(body, "Something happened"));
    WKRelease(body);

    auto* icon = WKNotificationCopyIconURL(ref);
    Require(WKGetTypeID(icon) == 21);
    Require(WKStringIsEqualToUTF8CString(icon, "https://example.com/icon.png"));
    WKRelease(icon);

    auto* tag = WKNotificationCopyTag(ref);
    Require(WKStringIsEqualToUTF8CString(tag, "tag1"));
    WKRelease(tag);

    auto* lang = WKNotificationCopyLang(ref);
    Require(WKStringIsEqualToUTF8CString(lang, "en-US"));
    WKRelease(lang);

    auto* dir = WKNotificationCopyDir(ref);
    Require(WKStringIsEqualToUTF8CString(dir, "ltr"));
    WKRelease(dir);

    notif->dir = NKWebKit::NotificationDirection::Rtl;
    auto* rtlDir = WKNotificationCopyDir(ref);
    Require(WKStringIsEqualToUTF8CString(rtlDir, "rtl"));
    WKRelease(rtlDir);

    notif->dir = NKWebKit::NotificationDirection::Auto;
    auto* autoDir = WKNotificationCopyDir(ref);
    Require(WKStringIsEqualToUTF8CString(autoDir, "auto"));
    WKRelease(autoDir);

    notif->dir = static_cast<NKWebKit::NotificationDirection>(3);
    bool rejectedDirection = false;
    try {
        WKNotificationCopyDir(ref);
    } catch (const std::logic_error&) {
        rejectedDirection = true;
    }
    Require(rejectedDirection);
    notif->dir = NKWebKit::NotificationDirection::Ltr;

    Require(WKNotificationGetID(ref) == 42);

    bool threw = false;
    try {
        WKNotificationCopyTitle(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    WKRelease(ref);
}

static void TestCertificateInfo() {
    auto information = NKWebKit::Make<NKWebKit::CertificateInfo>();
    Require(WKGetTypeID(information.Get()) == WKCertificateInfoGetTypeID());
    Require(WKCertificateInfoCreateWithCertficateChain(nullptr) == nullptr);
    Require(WKCertificateInfoGetVerificationError(nullptr) == 0);
    Require(WKCertificateInfoCopyVerificationErrorDescription(nullptr) == nullptr);
    Require(WKCertificateInfoGetCertificateChainSize(nullptr) == 0);
    Require(WKCertificateInfoCopyCertificateAtIndex(nullptr, 0) == nullptr);
}

static void TestEmptyFrameLoaderResourceCallbacks() {
    _ZN7WebCore22EmptyFrameLoaderClient11prefetchDNSERKN3WTF6StringE();
    _ZN7WebCore22EmptyFrameLoaderClient13startDownloadERKNS_15ResourceRequestERKN3WTF6StringE();
    _ZN7WebCore22EmptyFrameLoaderClient18makeRepresentationEPNS_14DocumentLoaderE();
    _ZN7WebCore22EmptyFrameLoaderClient19dispatchDidFailLoadERKNS_13ResourceErrorE();
    _ZN7WebCore22EmptyFrameLoaderClient33convertMainResourceLoadToDownloadEPNS_14DocumentLoaderERKNS_15ResourceRequestERKNS_16ResourceResponseE();
}

static void TestEmptyFrameLoaderClient() {
    _ZN7WebCore22EmptyFrameLoaderClient35dispatchDidChangeLocationWithinPageEv();
    _ZN7WebCore22EmptyFrameLoaderClient14didChangeTitleEPNS_14DocumentLoaderE();
    _ZN7WebCore22EmptyFrameLoaderClient15finishedLoadingEPNS_14DocumentLoaderE();
    _ZN7WebCore22EmptyFrameLoaderClient15willChangeTitleEPNS_14DocumentLoaderE();
    _ZN7WebCore22EmptyFrameLoaderClient20setMainDocumentErrorEPNS_14DocumentLoaderERKNS_13ResourceErrorE();
    _ZN7WebCore22EmptyFrameLoaderClient24revertToProvisionalStateEPNS_14DocumentLoaderE();
    _ZN7WebCore22EmptyFrameLoaderClient19saveViewStateToItemERNS_11HistoryItemE();
    _ZN7WebCore22EmptyFrameLoaderClient20redirectDataToPluginERNS_6WidgetE();
    _ZN7WebCore22EmptyFrameLoaderClient21didRunInsecureContentERNS_14SecurityOriginERKN3WTF3URLE();
    _ZN7WebCore22EmptyFrameLoaderClient23dispatchDidReceiveTitleERKNS_19StringWithDirectionE();
    _ZN7WebCore22EmptyFrameLoaderClient36transitionToCommittedFromCachedFrameEPNS_11CachedFrameE();

    const auto reportsNotImplemented = [](const char* symbol, auto call) {
        try {
            call();
        } catch (const std::runtime_error& error) {
            const std::string expected = std::string(symbol) + " not implemented";
            if (expected == error.what()) {
                std::fprintf(stderr, "NotImplemented: %s\n", symbol);
            } else {
                std::fprintf(stderr, "Unexpected exception for %s: %s\n", symbol, error.what());
            }
            return true;
        }
        return false;
    };

    const bool assignIdentifier = reportsNotImplemented(
        "_ZN7WebCore22EmptyFrameLoaderClient32assignIdentifierToInitialRequestEmPNS_14DocumentLoaderERKNS_15ResourceRequestE",
        [] { _ZN7WebCore22EmptyFrameLoaderClient32assignIdentifierToInitialRequestEmPNS_14DocumentLoaderERKNS_15ResourceRequestE(); });
    const bool updateCachedLoader = reportsNotImplemented(
        "_ZN7WebCore22EmptyFrameLoaderClient26updateCachedDocumentLoaderERNS_14DocumentLoaderE",
        [] { _ZN7WebCore22EmptyFrameLoaderClient26updateCachedDocumentLoaderERNS_14DocumentLoaderE(); });
    const bool unableToImplementPolicy = reportsNotImplemented(
        "_ZN7WebCore22EmptyFrameLoaderClient31dispatchUnableToImplementPolicyERKNS_13ResourceErrorE",
        [] { _ZN7WebCore22EmptyFrameLoaderClient31dispatchUnableToImplementPolicyERKNS_13ResourceErrorE(); });
    const bool setTitle = reportsNotImplemented(
        "_ZN7WebCore22EmptyFrameLoaderClient8setTitleERKNS_19StringWithDirectionERKN3WTF3URLE",
        [] { _ZN7WebCore22EmptyFrameLoaderClient8setTitleERKNS_19StringWithDirectionERKN3WTF3URLE(); });

    Require(!assignIdentifier && !updateCachedLoader && !unableToImplementPolicy && !setTitle);
}

template <typename Function>
static bool HasNamedLoadLifecycleThrow(Function function, const char* name) {
    try {
        function();
    } catch (const std::runtime_error& error) {
        if (std::string(error.what()).find(name) == std::string::npos) {
            throw std::runtime_error(std::string("UNEXPECTED_LOAD_LIFECYCLE_THROW: ") + error.what());
        }
        std::fprintf(stderr, "EXPECTED_LOAD_LIFECYCLE_THROW %s\n", name);
        return true;
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string("UNEXPECTED_LOAD_LIFECYCLE_EXCEPTION: ") + error.what());
    } catch (...) {
        throw std::runtime_error("UNEXPECTED_LOAD_LIFECYCLE_EXCEPTION: non-standard exception");
    }
    return false;
}

static void TestEmptyFrameLoaderLifecycleCallbacks() {
#define CheckLoadLifecycleCallback(function) HasNamedLoadLifecycleThrow([] { function(); }, #function)
    const bool willSendRequestThrew = CheckLoadLifecycleCallback(_ZN7WebCore22EmptyFrameLoaderClient23dispatchWillSendRequestEPNS_14DocumentLoaderEmRNS_15ResourceRequestERKNS_16ResourceResponseE);
    const bool authenticationChallengeThrew = CheckLoadLifecycleCallback(_ZN7WebCore22EmptyFrameLoaderClient41dispatchDidReceiveAuthenticationChallengeEPNS_14DocumentLoaderEmRKNS_23AuthenticationChallengeE);
    const bool receiveResponseThrew = CheckLoadLifecycleCallback(_ZN7WebCore22EmptyFrameLoaderClient26dispatchDidReceiveResponseEPNS_14DocumentLoaderEmRKNS_16ResourceResponseE);
    const bool receiveContentLengthThrew = CheckLoadLifecycleCallback(_ZN7WebCore22EmptyFrameLoaderClient31dispatchDidReceiveContentLengthEPNS_14DocumentLoaderEmi);
    const bool finishLoadingThrew = CheckLoadLifecycleCallback(_ZN7WebCore22EmptyFrameLoaderClient24dispatchDidFinishLoadingEPNS_14DocumentLoaderEm);
    const bool failLoadingThrew = CheckLoadLifecycleCallback(_ZN7WebCore22EmptyFrameLoaderClient22dispatchDidFailLoadingEPNS_14DocumentLoaderEmRKNS_13ResourceErrorE);
#undef CheckLoadLifecycleCallback
    if (willSendRequestThrew || authenticationChallengeThrew || receiveResponseThrew || receiveContentLengthThrew || finishLoadingThrew || failLoadingThrew) {
        throw std::runtime_error("EXPECTED_LOAD_LIFECYCLE_RED: one or more callbacks still throw");
    }
}

static void TestSessionState() {
    Require(WKSessionStateCreateFromData(nullptr) == nullptr);
    Require(WKSessionStateCopyData(nullptr) == nullptr);

    const unsigned char damaged[] = { 0x12, 0x34, 0x56, 0x78 };
    auto* damagedData = WKDataCreate(damaged, sizeof(damaged));
    Require(WKSessionStateCreateFromData(damagedData) == nullptr);
    WKRelease(damagedData);

    unsigned char raw[44] = { 0, 0, 0x9E, 0x08 };
    std::memset(raw + 40, 0xFF, 4);
    auto* d = WKDataCreate(raw, sizeof(raw));
    auto* sessionState = WKSessionStateCreateFromData(d);
    Require(sessionState != nullptr);
    Require(WKGetTypeID(sessionState) == WKSessionStateGetTypeID());

    auto* copiedData = WKSessionStateCopyData(sessionState);
    Require(copiedData != nullptr);
    Require(WKGetTypeID(copiedData) == WKDataGetTypeID());
    Require(WKDataGetSize(copiedData) == sizeof(raw));
    Require(std::memcmp(WKDataGetBytes(copiedData), raw, sizeof(raw)) == 0);

    WKRetain(sessionState);
    WKRelease(sessionState);

    WKRelease(copiedData);
    WKRelease(sessionState);
    WKRelease(d);
}

static void TestInspector() {
    Require(WKInspectorGetTypeID() == 67);
    auto inspector = NKWebKit::Make<NKWebKit::Inspector>();
    const void* ref = inspector.Get();

    Require(!WKInspectorIsAttached(ref));
    Require(!WKInspectorIsConnected(ref));
    Require(!WKInspectorIsElementSelectionActive(ref));
    Require(!WKInspectorIsFront(ref));
    Require(!WKInspectorIsProfilingPage(ref));
    Require(!WKInspectorIsVisible(ref));

    inspector->isAttached = true;
    Require(WKInspectorIsAttached(ref));
    Require(!WKInspectorIsConnected(ref));
    Require(!WKInspectorIsElementSelectionActive(ref));
    Require(!WKInspectorIsFront(ref));
    Require(!WKInspectorIsProfilingPage(ref));
    Require(!WKInspectorIsVisible(ref));

    inspector->isAttached = false;
    inspector->isConnected = true;
    Require(!WKInspectorIsAttached(ref));
    Require(WKInspectorIsConnected(ref));
    Require(!WKInspectorIsElementSelectionActive(ref));
    Require(!WKInspectorIsFront(ref));
    Require(!WKInspectorIsProfilingPage(ref));
    Require(!WKInspectorIsVisible(ref));

    inspector->isConnected = false;
    inspector->isElementSelectionActive = true;
    Require(!WKInspectorIsAttached(ref));
    Require(!WKInspectorIsConnected(ref));
    Require(WKInspectorIsElementSelectionActive(ref));
    Require(!WKInspectorIsFront(ref));
    Require(!WKInspectorIsProfilingPage(ref));
    Require(!WKInspectorIsVisible(ref));

    inspector->isElementSelectionActive = false;
    inspector->isFront = true;
    Require(!WKInspectorIsAttached(ref));
    Require(!WKInspectorIsConnected(ref));
    Require(!WKInspectorIsElementSelectionActive(ref));
    Require(WKInspectorIsFront(ref));
    Require(!WKInspectorIsProfilingPage(ref));
    Require(!WKInspectorIsVisible(ref));

    inspector->isFront = false;
    inspector->isProfilingPage = true;
    Require(!WKInspectorIsAttached(ref));
    Require(!WKInspectorIsConnected(ref));
    Require(!WKInspectorIsElementSelectionActive(ref));
    Require(!WKInspectorIsFront(ref));
    Require(WKInspectorIsProfilingPage(ref));
    Require(!WKInspectorIsVisible(ref));

    inspector->isProfilingPage = false;
    inspector->isVisible = true;
    Require(!WKInspectorIsAttached(ref));
    Require(!WKInspectorIsConnected(ref));
    Require(!WKInspectorIsElementSelectionActive(ref));
    Require(!WKInspectorIsFront(ref));
    Require(!WKInspectorIsProfilingPage(ref));
    Require(WKInspectorIsVisible(ref));

    WKInspectorHide(ref);
    Require(!WKInspectorIsVisible(ref));

    WKInspectorAttach(ref);
    Require(!WKInspectorIsAttached(ref));
    WKInspectorConnect(ref);
    Require(!WKInspectorIsConnected(ref));
    WKInspectorShow(ref);
    WKInspectorShowConsole(ref);
    WKInspectorShowResources(ref);
    Require(!WKInspectorIsVisible(ref));
    Require(!WKInspectorIsFront(ref));
    WKInspectorToggleElementSelection(ref);
    Require(!WKInspectorIsElementSelectionActive(ref));
    WKInspectorTogglePageProfiling(ref);
    Require(!WKInspectorIsProfilingPage(ref));

    WKInspectorDetach(ref);
    WKInspectorClose(ref);
    Require(!WKInspectorIsAttached(ref));
    Require(!WKInspectorIsConnected(ref));
    Require(!WKInspectorIsVisible(ref));
    Require(!WKInspectorIsFront(ref));
    Require(!WKInspectorIsElementSelectionActive(ref));
    Require(!WKInspectorIsProfilingPage(ref));

    bool threw = false;
    try {
        WKInspectorIsAttached(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKInspectorAttach(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKInspectorClose(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKInspectorConnect(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKInspectorDetach(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKInspectorHide(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKInspectorShow(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKInspectorShowConsole(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKInspectorShowResources(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKInspectorToggleElementSelection(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKInspectorTogglePageProfiling(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}
static void TestFrame() {
    Require(WKFrameGetTypeID() == 55);

    auto frame = NKWebKit::Make<NKWebKit::Frame>();
    const void* ref = frame.Get();

    Require(!WKFrameCanProvideSource(ref));
    Require(!WKFrameIsDisplayingMarkupDocument(ref));
    Require(!WKFrameIsDisplayingStandaloneImageDocument(ref));
    Require(!WKFrameIsMainFrame(ref));
    Require(!WKFrameIsFrameSet(ref));

    frame->isDisplayingMarkupDocument = true;
    Require(WKFrameCanProvideSource(ref));
    Require(WKFrameIsDisplayingMarkupDocument(ref));
    Require(!WKFrameIsDisplayingStandaloneImageDocument(ref));
    Require(!WKFrameIsMainFrame(ref));
    Require(!WKFrameIsFrameSet(ref));

    frame->isDisplayingMarkupDocument = false;
    frame->isDisplayingStandaloneImageDocument = true;
    Require(!WKFrameCanProvideSource(ref));
    Require(!WKFrameIsDisplayingMarkupDocument(ref));
    Require(WKFrameIsDisplayingStandaloneImageDocument(ref));
    Require(!WKFrameIsMainFrame(ref));
    Require(!WKFrameIsFrameSet(ref));

    frame->isDisplayingStandaloneImageDocument = false;
    auto framePage = NKWebKit::Make<NKWebKit::Page>();
    frame->page = framePage.Get();
    Require(!WKFrameIsMainFrame(ref));
    framePage->mainFrame = frame;
    Require(!WKFrameCanProvideSource(ref));
    Require(!WKFrameIsDisplayingMarkupDocument(ref));
    Require(!WKFrameIsDisplayingStandaloneImageDocument(ref));
    Require(WKFrameIsMainFrame(ref));
    Require(!WKFrameIsFrameSet(ref));

    frame->page = nullptr;
    frame->isFrameSet = true;
    Require(!WKFrameCanProvideSource(ref));
    Require(!WKFrameIsDisplayingMarkupDocument(ref));
    Require(!WKFrameIsDisplayingStandaloneImageDocument(ref));
    Require(!WKFrameIsMainFrame(ref));
    Require(WKFrameIsFrameSet(ref));

    bool caught = false;
    try {
        WKFrameIsMainFrame(nullptr);
    } catch (const std::invalid_argument&) {
        caught = true;
    }
    Require(caught);

    caught = false;
    try {
        WKFrameIsFrameSet(nullptr);
    } catch (const std::invalid_argument&) {
        caught = true;
    }
    Require(caught);

    Require(WKFrameCopyURL(ref) == nullptr);
    auto* defaultTitle = WKFrameCopyTitle(ref);
    Require(defaultTitle != nullptr && WKGetTypeID(defaultTitle) == WKStringGetTypeID() && WKStringGetLength(defaultTitle) == 0);
    WKRelease(defaultTitle);
    auto* defaultMime = WKFrameCopyMIMEType(ref);
    Require(defaultMime != nullptr && WKGetTypeID(defaultMime) == WKStringGetTypeID() && WKStringGetLength(defaultMime) == 0);
    WKRelease(defaultMime);
    Require(WKFrameCopyProvisionalURL(ref) == nullptr);
    Require(WKFrameCopyUnreachableURL(ref) == nullptr);
    Require(WKFrameGetFrameLoadState(ref) == 2);

    auto* defaultHandle = WKFrameCreateFrameHandle(ref);
    Require(defaultHandle != nullptr);
    Require(WKGetTypeID(defaultHandle) == WKFrameHandleGetTypeID());
    Require(WKFrameHandleGetFrameID(defaultHandle) == 0);
    WKRelease(defaultHandle);

    frame->frameID = 1001;
    frame->loadState = 1;
    frame->url = NKWebKit::Make<NKWebKit::URL>("https://anyps5.org/index.html");
    frame->title = NKWebKit::String::FromUtf8("AnyPS5 Main Frame");
    frame->mimeType = NKWebKit::String::FromUtf8("text/html");
    frame->provisionalURL = NKWebKit::Make<NKWebKit::URL>("https://anyps5.org/provisional");
    frame->unreachableURL = NKWebKit::Make<NKWebKit::URL>("https://anyps5.org/unreachable");

    Require(WKFrameGetFrameLoadState(ref) == 1);

    auto* handle = WKFrameCreateFrameHandle(ref);
    Require(handle != nullptr);
    Require(WKGetTypeID(handle) == WKFrameHandleGetTypeID());
    Require(WKFrameHandleGetFrameID(handle) == 1001);
    WKRelease(handle);

    auto* urlRef = WKFrameCopyURL(ref);
    Require(urlRef != nullptr);
    Require(WKGetTypeID(urlRef) == WKURLGetTypeID());
    WKRelease(urlRef);

    auto* titleRef = WKFrameCopyTitle(ref);
    Require(titleRef != nullptr);
    Require(WKGetTypeID(titleRef) == WKStringGetTypeID());
    WKRelease(titleRef);

    auto* mimeRef = WKFrameCopyMIMEType(ref);
    Require(mimeRef != nullptr);
    Require(WKGetTypeID(mimeRef) == WKStringGetTypeID());
    WKRelease(mimeRef);

    auto* provUrlRef = WKFrameCopyProvisionalURL(ref);
    Require(provUrlRef != nullptr);
    Require(WKGetTypeID(provUrlRef) == WKURLGetTypeID());
    WKRelease(provUrlRef);

    auto* unreachUrlRef = WKFrameCopyUnreachableURL(ref);
    Require(unreachUrlRef != nullptr);
    Require(WKGetTypeID(unreachUrlRef) == WKURLGetTypeID());
    WKRelease(unreachUrlRef);

    Require(WKFrameGetPage(ref) == nullptr);
    WKFrameStopLoading(ref);

    auto* resourceUrl = WKURLCreateWithUTF8CString("https://example.test/a");
    int emptyAnswers = 0;
    const WKResultErrorFunction countEmpty = [](const void* result, const void* error, void* context) APS5_VABI {
        Require(!result && !error);
        ++*static_cast<int*>(context);
    };
    WKFrameGetMainResourceData(ref, countEmpty, &emptyAnswers);
    WKFrameGetResourceData(ref, resourceUrl, countEmpty, &emptyAnswers);
    WKFrameGetWebArchive(ref, countEmpty, &emptyAnswers);
    Require(emptyAnswers == 3);
    WKFrameGetMainResourceData(ref, nullptr, nullptr);

    auto dummyPage = NKWebKit::Make<NKWebKit::ObjectOf<NKWebKit::ObjectType::Page>>();
    frame->page = dummyPage.Get();
    auto* page = WKFrameGetPage(ref);
    Require(page != nullptr);
    Require(WKGetTypeID(page) == WKPageGetTypeID());

    auto checkThrows = [](auto fn) {
        bool threw = false;
        try {
            fn(nullptr);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        Require(threw);
    };

    checkThrows(WKFrameCopyURL);
    checkThrows(WKFrameCopyTitle);
    checkThrows(WKFrameCopyMIMEType);
    checkThrows(WKFrameCopyProvisionalURL);
    checkThrows(WKFrameCopyUnreachableURL);
    checkThrows(WKFrameCreateFrameHandle);
    checkThrows(WKFrameGetFrameLoadState);
    auto* htmlMime = WKStringCreateWithUTF8CString("text/html");
    Require(WKFrameCanShowMIMEType(ref, htmlMime));
    auto* const pageOfFrame = std::exchange(frame->page, nullptr);
    Require(!WKFrameCanShowMIMEType(ref, htmlMime));
    frame->page = pageOfFrame;
    WKRelease(htmlMime);

    auto* pngMime = WKStringCreateWithUTF8CString("image/png");
    Require(WKFrameCanShowMIMEType(ref, pngMime));
    WKRelease(pngMime);

    auto* unsupportedMime = WKStringCreateWithUTF8CString("text/rtf");
    Require(!WKFrameCanShowMIMEType(ref, unsupportedMime));
    WKRelease(unsupportedMime);

    auto* emptyMime = WKStringCreateWithUTF8CString("");
    Require(!WKFrameCanShowMIMEType(ref, emptyMime));
    WKRelease(emptyMime);

    auto* nullMime = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::String>());
    Require(!WKFrameCanShowMIMEType(ref, nullMime));
    WKRelease(nullMime);

    bool threwMime = false;
    try {
        WKFrameCanShowMIMEType(nullptr, ref);
    } catch (const std::invalid_argument&) {
        threwMime = true;
    }
    Require(threwMime);

    threwMime = false;
    try {
        WKFrameCanShowMIMEType(ref, nullptr);
    } catch (const std::invalid_argument&) {
        threwMime = true;
    }
    Require(threwMime);

    threwMime = false;
    try {
        WKFrameCanShowMIMEType(ref, ref);
    } catch (const std::invalid_argument&) {
        threwMime = true;
    }
    Require(threwMime);

    checkThrows([](const void* missing) { WKFrameGetMainResourceData(missing, nullptr, nullptr); });
    checkThrows([&](const void* missing) { WKFrameGetResourceData(missing, resourceUrl, nullptr, nullptr); });
    checkThrows([&](const void* missing) { WKFrameGetResourceData(ref, missing, nullptr, nullptr); });
    checkThrows([](const void* missing) { WKFrameGetWebArchive(missing, nullptr, nullptr); });
    WKRelease(resourceUrl);
    checkThrows(WKFrameGetPage);
    checkThrows(WKFrameStopLoading);
}

static void TestImage() {
    Require(WKImageGetTypeID() == 12);
    NKWebKit::SizeValue sz{640.0, 480.0};
    auto* img = WKImageCreate(sz, 0);
    Require(img != nullptr);
    Require(WKGetTypeID(img) == WKImageGetTypeID());
    auto outSz = WKImageGetSize(img);
    Require(outSz.width == 640.0);
    Require(outSz.height == 480.0);
    WKRelease(img);

    NKWebKit::SizeValue fracSz{640.7, 480.2};
    auto* fracImg = WKImageCreate(fracSz, 0);
    Require(fracImg != nullptr);
    auto fracOut = WKImageGetSize(fracImg);
    Require(fracOut.width == 640.0);
    Require(fracOut.height == 480.0);
    WKRelease(fracImg);

    bool threw = false;
    try {
        WKImageGetSize(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    bool threwNan = false;
    try {
        WKImageCreate(NKWebKit::SizeValue{std::numeric_limits<double>::quiet_NaN(), 100.0}, 0);
    } catch (const std::invalid_argument&) {
        threwNan = true;
    }
    Require(threwNan);

    bool threwOutOfRange = false;
    try {
        WKImageCreate(NKWebKit::SizeValue{1e15, 100.0}, 0);
    } catch (const std::invalid_argument&) {
        threwOutOfRange = true;
    }
    Require(threwOutOfRange);
}

static void TestAuthentication() {
    Require(WKAuthenticationChallengeGetTypeID() == 2);
    Require(WKAuthenticationDecisionListenerGetTypeID() == 3);

    {
        auto fresh = NKWebKit::Make<NKWebKit::AuthenticationChallenge>();
        const void* freshRef = fresh.Get();
        Require(WKAuthenticationChallengCopyRequestURL(freshRef) == nullptr);
        Require(WKAuthenticationChallengeGetPreviousFailureCount(freshRef) == 0);
        Require(!WKAuthenticationChallengeIsForMainResource(freshRef));
        Require(!WKAuthenticationChallengeIsInMainFrame(freshRef));

        const void* freshListener = WKAuthenticationChallengeGetDecisionListener(freshRef);
        Require(freshListener != nullptr);
        Require(WKGetTypeID(freshListener) == WKAuthenticationDecisionListenerGetTypeID());
        Require(WKAuthenticationChallengeGetDecisionListener(freshRef) == freshListener);
        Require(fresh->decisionListener.Get() == freshListener);
        Require(fresh->decisionListener->decision == NKWebKit::AuthenticationDecisionListener::Decision::None);
        WKAuthenticationDecisionListenerCancel(freshListener);
        Require(fresh->decisionListener->decision == NKWebKit::AuthenticationDecisionListener::Decision::Cancel);

        const void* freshCredential = WKAuthenticationChallengeGetProposedCredential(freshRef);
        Require(freshCredential != nullptr);
        Require(WKGetTypeID(freshCredential) == WKCredentialGetTypeID());
        Require(WKAuthenticationChallengeGetProposedCredential(freshRef) == freshCredential);
        Require(fresh->proposedCredential.Get() == freshCredential);
        auto* freshUser = WKCredentialCopyUser(freshCredential);
        Require(WKStringIsEmpty(freshUser));
        WKRelease(freshUser);

        const void* freshSpace = WKAuthenticationChallengeGetProtectionSpace(freshRef);
        Require(freshSpace != nullptr);
        Require(WKGetTypeID(freshSpace) == WKProtectionSpaceGetTypeID());
        Require(WKAuthenticationChallengeGetProtectionSpace(freshRef) == freshSpace);
        Require(fresh->protectionSpace.Get() == freshSpace);
        auto* freshHost = WKProtectionSpaceCopyHost(freshSpace);
        Require(WKStringIsEmpty(freshHost));
        WKRelease(freshHost);
        auto* freshRealm = WKProtectionSpaceCopyRealm(freshSpace);
        Require(WKStringIsEmpty(freshRealm));
        WKRelease(freshRealm);
        Require(WKProtectionSpaceGetPort(freshSpace) == 0);
        Require(WKProtectionSpaceGetServerType(freshSpace) == 1);
        Require(WKProtectionSpaceGetAuthenticationScheme(freshSpace) == 1);
        Require(!WKProtectionSpaceGetIsProxy(freshSpace));
        Require(!WKProtectionSpaceGetReceivesCredentialSecurely(freshSpace));

        auto other = NKWebKit::Make<NKWebKit::AuthenticationChallenge>();
        const void* otherRef = other.Get();
        Require(WKAuthenticationChallengeGetDecisionListener(otherRef) != nullptr);
        Require(WKAuthenticationChallengeGetDecisionListener(otherRef) != freshListener);
        Require(WKAuthenticationChallengeGetProposedCredential(otherRef) != nullptr);
        Require(WKAuthenticationChallengeGetProposedCredential(otherRef) != freshCredential);
        Require(WKAuthenticationChallengeGetProtectionSpace(otherRef) != nullptr);
        Require(WKAuthenticationChallengeGetProtectionSpace(otherRef) != freshSpace);

        fresh->requestURL = std::string();
        auto* emptyUrl = WKAuthenticationChallengCopyRequestURL(freshRef);
        Require(emptyUrl != nullptr);
        Require(WKGetTypeID(emptyUrl) == WKURLGetTypeID());
        auto* emptyText = WKURLCopyString(emptyUrl);
        Require(WKStringIsEmpty(emptyText));
        WKRelease(emptyText);
        WKRelease(emptyUrl);
        Require(WKAuthenticationChallengCopyRequestURL(otherRef) == nullptr);
    }

    auto challenge = NKWebKit::Make<NKWebKit::AuthenticationChallenge>();
    challenge->requestURL = "https://auth.example.com/login";
    challenge->previousFailureCount = 2;
    challenge->isForMainResource = true;
    challenge->isInMainFrame = true;

    auto listener = NKWebKit::Make<NKWebKit::AuthenticationDecisionListener>();
    challenge->decisionListener = NKWebKit::Retained<NKWebKit::AuthenticationDecisionListener>::Share(listener.Get());

    auto cred = NKWebKit::Make<NKWebKit::ObjectOf<NKWebKit::ObjectType::Credential>>();
    challenge->proposedCredential = NKWebKit::Retained<NKWebKit::Object>::Share(cred.Get());

    auto space = NKWebKit::Make<NKWebKit::ObjectOf<NKWebKit::ObjectType::ProtectionSpace>>();
    challenge->protectionSpace = NKWebKit::Retained<NKWebKit::Object>::Share(space.Get());

    const void* challengeRef = challenge.Get();
    auto* reqUrl = WKAuthenticationChallengCopyRequestURL(challengeRef);
    Require(reqUrl != nullptr);
    Require(WKGetTypeID(reqUrl) == WKURLGetTypeID());
    auto* reqText = WKURLCopyString(reqUrl);
    Require(WKStringIsEqualToUTF8CString(reqText, "https://auth.example.com/login"));
    WKRelease(reqText);
    auto* reqUrlAgain = WKAuthenticationChallengCopyRequestURL(challengeRef);
    Require(reqUrlAgain != nullptr);
    Require(reqUrlAgain != reqUrl);
    WKRelease(reqUrlAgain);
    WKRelease(reqUrl);

    Require(WKAuthenticationChallengeGetDecisionListener(challengeRef) == listener.Get());
    Require(WKAuthenticationChallengeGetPreviousFailureCount(challengeRef) == 2);
    Require(WKAuthenticationChallengeGetProposedCredential(challengeRef) == cred.Get());
    Require(WKAuthenticationChallengeGetProtectionSpace(challengeRef) == space.Get());
    Require(WKAuthenticationChallengeIsForMainResource(challengeRef));
    Require(WKAuthenticationChallengeIsInMainFrame(challengeRef));

    const void* listenerRef = listener.Get();
    WKAuthenticationDecisionListenerCancel(listenerRef);
    Require(listener->decision == NKWebKit::AuthenticationDecisionListener::Decision::Cancel);

    WKAuthenticationDecisionListenerRejectProtectionSpaceAndContinue(listenerRef);
    Require(listener->decision == NKWebKit::AuthenticationDecisionListener::Decision::RejectProtectionSpace);

    WKAuthenticationDecisionListenerUseCredential(listenerRef, cred.Get());
    Require(listener->decision == NKWebKit::AuthenticationDecisionListener::Decision::UseCredential);
    Require(listener->credential.Get() == cred.Get());

    for (int turn = 0; turn < 200; ++turn) {
        const auto shared = NKWebKit::Make<NKWebKit::AuthenticationDecisionListener>();
        std::atomic<int> answers{0}, waiting{2};
        shared->completionHandler = [&](NKWebKit::AuthenticationDecisionListener::Decision decision, const NKWebKit::Object* given) {
            ++answers;
            Require((decision == NKWebKit::AuthenticationDecisionListener::Decision::UseCredential) == (given != nullptr));
        };
        const auto meet = [&] { for (--waiting; waiting > 0;) std::this_thread::yield(); };
        std::thread other([&] { meet(); WKAuthenticationDecisionListenerCancel(shared.Get()); });
        meet();
        WKAuthenticationDecisionListenerUseCredential(shared.Get(), cred.Get());
        other.join();
        Require(answers == 1);
    }

    bool threw = false;
    try {
        WKAuthenticationChallengeGetDecisionListener(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKAuthenticationDecisionListenerCancel(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

static void TestFormSubmissionListener() {
    Require(WKFormSubmissionListenerGetTypeID() == 54);
    auto listener = NKWebKit::Make<NKWebKit::FormSubmissionListener>();
    int callCount = 0;
    listener->completionHandler = [&callCount]() {
        callCount++;
    };
    const void* ref = listener.Get();
    Require(!listener->continued);
    Require(callCount == 0);

    WKFormSubmissionListenerContinue(ref);
    Require(listener->continued);
    Require(callCount == 1);

    WKFormSubmissionListenerContinue(ref);
    Require(callCount == 1);

    bool threw = false;
    try {
        WKFormSubmissionListenerContinue(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

static int s_runLoopCallCount = 0;
static void* s_runLoopReceivedContext = nullptr;

static void APS5_VABI RunLoopCallback1(void* ctx) {
    s_runLoopCallCount++;
    s_runLoopReceivedContext = ctx;
    WKRunLoopStopMain();
}

static void APS5_VABI RunLoopCallback2(void* ctx) {
    auto* count = static_cast<int*>(ctx);
    (*count) += 10;
    WKRunLoopStopMain();
}

static void APS5_VABI RunLoopStep(void* ctx) {
    (*static_cast<std::function<void()>*>(ctx))();
}

static void ExpectReturn(const char* reason) {
    std::fprintf(stderr, "libSceNKWebKit Base: %s; nothing after this line means that WKRunLoopRunMain hangs\n", reason);
}

static void TestRunLoopRounds() {
    std::string order;
    std::function<void()> later = [&] { order += 'l'; };
    std::function<void()> stop = [&] {
        order += 's';
        WKRunLoopStopMain();
        WKRunLoopCallOnMainThread(RunLoopStep, &later);
    };
    WKRunLoopCallOnMainThread(RunLoopStep, &stop);
    WKRunLoopCallOnMainThread(RunLoopStep, &later);
    WKRunLoopRunMain();
    Require(order == "sl");

    std::function<void()> nested = [&] {
        order += 'n';
        WKRunLoopCallOnMainThread(RunLoopStep, &stop);
        WKRunLoopRunMain();
        order += 'r';
        WKRunLoopStopMain();
    };
    WKRunLoopCallOnMainThread(RunLoopStep, &nested);
    WKRunLoopCallOnMainThread(RunLoopStep, &later);
    WKRunLoopRunMain();
    Require(order == "sllnlsr");
    std::function<void()> stopOnly = [&] {
        order += 'e';
        WKRunLoopStopMain();
    };
    WKRunLoopCallOnMainThread(RunLoopStep, &stopOnly);
    WKRunLoopRunMain();
    Require(order == "sllnlsrle");

    order.clear();
    std::function<void()> nestedOnly = [&] {
        order += 'n';
        WKRunLoopRunMain();
        order += 'r';
    };
    WKRunLoopCallOnMainThread(RunLoopStep, &nestedOnly);
    WKRunLoopCallOnMainThread(RunLoopStep, &stopOnly);
    WKRunLoopCallOnMainThread(RunLoopStep, &stopOnly);
    std::function<void()> stopOuter = [&] {
        order += 'o';
        WKRunLoopCallOnMainThread(RunLoopStep, &stopOnly);
    };
    WKRunLoopCallOnMainThread(RunLoopStep, &stopOuter);
    ExpectReturn("a nested run finds its stop already queued");
    WKRunLoopRunMain();
    Require(order == "neeore");

    order.clear();
    std::function<void()> fail = [] { throw std::runtime_error("task"); };
    WKRunLoopCallOnMainThread(RunLoopStep, &fail);
    WKRunLoopCallOnMainThread(RunLoopStep, &stop);
    bool failed = false;
    try {
        WKRunLoopRunMain();
    } catch (const std::runtime_error&) {
        failed = true;
    }
    Require(failed && order.empty());
    ExpectReturn("a task before this run failed and left a stop in the queue");
    WKRunLoopRunMain();
    Require(order == "s");
    WKRunLoopCallOnMainThread(RunLoopStep, &stopOnly);
    WKRunLoopRunMain();
    Require(order == "sle");
}

static void TestRunLoopThreads() {
    std::string order;
    std::function<void()> task = [&] { order += 't'; };
    std::function<void()> stop = [&] {
        order += 's';
        WKRunLoopStopMain();
    };
    const auto runOnAnotherThread = [] {
        std::thread([] {
            WKRunLoopInitializeMain();
            NKWebKit::Tests::RunLoopOfThisThread();
        }).join();
    };
    WKRunLoopCallOnMainThread(RunLoopStep, &task);
    ExpectReturn("another thread runs its own run loop");
    runOnAnotherThread();
    Require(order.empty());
    std::function<void()> during = [&] {
        order += 'd';
        WKRunLoopCallOnMainThread(RunLoopStep, &stop);
        runOnAnotherThread();
    };
    WKRunLoopCallOnMainThread(RunLoopStep, &during);
    WKRunLoopRunMain();
    Require(order == "tds");

    order.clear();
    WKRunLoopCallOnMainThread(RunLoopStep, &task);
    WKRunLoopInitializeMain();
    WKRunLoopCallOnMainThread(RunLoopStep, &stop);
    WKRunLoopRunMain();
    Require(order == "ts");
}

static void TestRunLoop() {
    WKRunLoopInitializeMain();
    WKRunLoopStopMain();
    s_runLoopCallCount = 0;
    s_runLoopReceivedContext = nullptr;

    WKRunLoopCallOnMainThread(nullptr, nullptr);

    int testContext = 42;
    WKRunLoopCallOnMainThread(RunLoopCallback1, &testContext);
    Require(s_runLoopCallCount == 0);

    WKRunLoopRunMain();

    Require(s_runLoopCallCount == 1);
    Require(s_runLoopReceivedContext == &testContext);

    WKRunLoopInitializeMain();

    std::thread backgroundThread([] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        WKRunLoopCallOnMainThread(RunLoopCallback2, &s_runLoopCallCount);
    });

    WKRunLoopRunMain();
    backgroundThread.join();

    Require(s_runLoopCallCount == 11);
    TestRunLoopRounds();
    TestRunLoopThreads();
}

static void TestContext() {
    Require(WKContextGetTypeID() == 85);

    const auto* context = WKContextCreate();
    Require(WKGetTypeID(context) == WKContextGetTypeID());
    Require(!WKContextGetUsesSingleWebProcess(context));
    WKContextSetUsesSingleWebProcess(context, true);
    Require(WKContextGetUsesSingleWebProcess(context));
    WKRelease(context);

    const auto* config = WKContextConfigurationCreate();
    const auto* contextFromConfig = WKContextCreateWithConfiguration(config);
    Require(WKGetTypeID(contextFromConfig) == WKContextGetTypeID());
    Require(!WKContextGetUsesSingleWebProcess(contextFromConfig));
    WKRelease(contextFromConfig);
    WKRelease(config);

    const auto* nullContext = WKContextCreateWithConfiguration(nullptr);
    Require(WKGetTypeID(nullContext) == WKContextGetTypeID());
    WKRelease(nullContext);

    auto* pathStr = WKStringCreateWithUTF8CString("/app0/bundle.js");
    const auto* contextFromPath = WKContextCreateWithInjectedBundlePath(pathStr);
    Require(WKGetTypeID(contextFromPath) == WKContextGetTypeID());
    WKRelease(contextFromPath);
    WKRelease(pathStr);
}

static void TestIconDatabase() {
    Require(WKIconDatabaseGetTypeID() != 0);

    const auto* context = WKContextCreate();
    Require(context != nullptr);

    const auto* iconDb = WKContextGetIconDatabase(context);
    Require(iconDb != nullptr);
    Require(WKContextGetIconDatabase(context) == iconDb);
    Require(WKGetTypeID(iconDb) == WKIconDatabaseGetTypeID());

    auto* pathStr = WKStringCreateWithUTF8CString("/app0/icons");
    WKContextSetIconDatabasePath(context, pathStr);
    WKRelease(pathStr);
    WKContextSetIconDatabasePath(context, nullptr);

    WKIconDatabaseCheckIntegrityBeforeOpening(iconDb);
    WKIconDatabaseEnableDatabaseCleanup(iconDb);
    WKIconDatabaseClose(iconDb);

    int dummyClient = 123;
    WKIconDatabaseSetIconDatabaseClient(iconDb, &dummyClient);
    WKIconDatabaseSetIconDatabaseClient(iconDb, nullptr);

    auto* pageURL = WKURLCreateWithUTF8CString("https://example.com/home");
    auto* iconURL = WKURLCreateWithUTF8CString("https://example.com/icon.png");

    Require(WKIconDatabaseCopyIconURLForPageURL(iconDb, pageURL) == nullptr);
    Require(WKIconDatabaseCopyIconDataForPageURL(iconDb, pageURL) == nullptr);

    WKIconDatabaseSetIconURLForPageURL(iconDb, iconURL, pageURL);
    auto* retrievedIconURL = WKIconDatabaseCopyIconURLForPageURL(iconDb, pageURL);
    Require(retrievedIconURL != nullptr);
    Require(WKURLIsEqual(retrievedIconURL, iconURL));
    WKRelease(retrievedIconURL);

    const unsigned char bytes[] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    auto* iconData = WKDataCreate(bytes, sizeof(bytes));
    WKIconDatabaseSetIconDataForIconURL(iconDb, iconData, iconURL);

    auto* retrievedData = WKIconDatabaseCopyIconDataForPageURL(iconDb, pageURL);
    Require(retrievedData != nullptr);
    Require(WKDataGetSize(retrievedData) == sizeof(bytes));
    Require(std::memcmp(WKDataGetBytes(retrievedData), bytes, sizeof(bytes)) == 0);
    WKRelease(retrievedData);

    WKIconDatabaseRetainIconForURL(iconDb, pageURL);
    WKIconDatabaseRetainIconForURL(iconDb, pageURL);
    WKIconDatabaseReleaseIconForURL(iconDb, pageURL);
    WKIconDatabaseReleaseIconForURL(iconDb, pageURL);
    WKIconDatabaseReleaseIconForURL(iconDb, pageURL);

    WKIconDatabaseRemoveAllIcons(iconDb);
    Require(WKIconDatabaseCopyIconURLForPageURL(iconDb, pageURL) == nullptr);
    Require(WKIconDatabaseCopyIconDataForPageURL(iconDb, pageURL) == nullptr);

    auto checkThrows = [](auto&& fn) {
        bool threw = false;
        try {
            fn();
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        Require(threw);
    };

    checkThrows([&] { WKContextGetIconDatabase(nullptr); });
    checkThrows([&] { WKContextSetIconDatabasePath(nullptr, nullptr); });
    checkThrows([&] { WKIconDatabaseCheckIntegrityBeforeOpening(nullptr); });
    checkThrows([&] { WKIconDatabaseClose(nullptr); });
    checkThrows([&] { WKIconDatabaseEnableDatabaseCleanup(nullptr); });
    checkThrows([&] { WKIconDatabaseSetIconDatabaseClient(nullptr, nullptr); });
    checkThrows([&] { WKIconDatabaseRetainIconForURL(nullptr, pageURL); });
    checkThrows([&] { WKIconDatabaseRetainIconForURL(iconDb, nullptr); });
    checkThrows([&] { WKIconDatabaseReleaseIconForURL(nullptr, pageURL); });
    checkThrows([&] { WKIconDatabaseReleaseIconForURL(iconDb, nullptr); });
    checkThrows([&] { WKIconDatabaseCopyIconURLForPageURL(nullptr, pageURL); });
    checkThrows([&] { WKIconDatabaseCopyIconURLForPageURL(iconDb, nullptr); });
    checkThrows([&] { WKIconDatabaseSetIconURLForPageURL(nullptr, iconURL, pageURL); });
    checkThrows([&] { WKIconDatabaseSetIconURLForPageURL(iconDb, nullptr, pageURL); });
    checkThrows([&] { WKIconDatabaseSetIconURLForPageURL(iconDb, iconURL, nullptr); });
    checkThrows([&] { WKIconDatabaseSetIconDataForIconURL(nullptr, iconData, iconURL); });
    checkThrows([&] { WKIconDatabaseSetIconDataForIconURL(iconDb, nullptr, iconURL); });
    checkThrows([&] { WKIconDatabaseSetIconDataForIconURL(iconDb, iconData, nullptr); });
    checkThrows([&] { WKIconDatabaseCopyIconDataForPageURL(nullptr, pageURL); });
    checkThrows([&] { WKIconDatabaseCopyIconDataForPageURL(iconDb, nullptr); });
    checkThrows([&] { WKIconDatabaseRemoveAllIcons(nullptr); });

    WKRelease(iconData);
    WKRelease(iconURL);
    WKRelease(pageURL);
    WKRelease(context);
}

static void TestSerializedScriptValue() {
    Require(WKSerializedScriptValueGetTypeID() == 20);
    Require(WKSerializedScriptValueCreate(nullptr, nullptr, nullptr) == nullptr);
    Require(WKSerializedScriptValueDeserialize(nullptr, nullptr, nullptr) == nullptr);

    auto* ctx = JSGlobalContextCreate(nullptr);
    Require(ctx != nullptr);
    Require(WKSerializedScriptValueCreate(ctx, nullptr, nullptr) == nullptr);

    auto* numVal = JSValueMakeNumber(ctx, 42.0);
    auto* serNum = WKSerializedScriptValueCreate(ctx, numVal, nullptr);
    Require(serNum != nullptr);
    Require(WKGetTypeID(serNum) == WKSerializedScriptValueGetTypeID());
    Require(WKSerializedScriptValueDeserialize(serNum, nullptr, nullptr) == nullptr);
    auto* deNum = WKSerializedScriptValueDeserialize(serNum, ctx, nullptr);
    Require(deNum != nullptr);
    Require(JSValueIsNumber(ctx, deNum));
    Require(JSValueToNumber(ctx, deNum, nullptr) == 42.0);

    auto* retained = WKRetain(serNum);
    Require(retained == serNum);
    WKRelease(retained);
    WKRelease(serNum);

    auto* nanVal = JSValueMakeNumber(ctx, std::numeric_limits<double>::quiet_NaN());
    auto* serNan = WKSerializedScriptValueCreate(ctx, nanVal, nullptr);
    Require(serNan != nullptr);
    auto* deNan = WKSerializedScriptValueDeserialize(serNan, ctx, nullptr);
    Require(deNan != nullptr && JSValueIsNumber(ctx, deNan) && std::isnan(JSValueToNumber(ctx, deNan, nullptr)));
    WKRelease(serNan);

    auto* infVal = JSValueMakeNumber(ctx, std::numeric_limits<double>::infinity());
    auto* serInf = WKSerializedScriptValueCreate(ctx, infVal, nullptr);
    Require(serInf != nullptr);
    auto* deInf = WKSerializedScriptValueDeserialize(serInf, ctx, nullptr);
    Require(deInf != nullptr && JSValueIsNumber(ctx, deInf) && std::isinf(JSValueToNumber(ctx, deInf, nullptr)) && JSValueToNumber(ctx, deInf, nullptr) > 0);
    WKRelease(serInf);

    auto* negInfVal = JSValueMakeNumber(ctx, -std::numeric_limits<double>::infinity());
    auto* serNegInf = WKSerializedScriptValueCreate(ctx, negInfVal, nullptr);
    Require(serNegInf != nullptr);
    auto* deNegInf = WKSerializedScriptValueDeserialize(serNegInf, ctx, nullptr);
    Require(deNegInf != nullptr && JSValueIsNumber(ctx, deNegInf) && std::isinf(JSValueToNumber(ctx, deNegInf, nullptr)) && JSValueToNumber(ctx, deNegInf, nullptr) < 0);
    WKRelease(serNegInf);

    auto* boolVal = JSValueMakeBoolean(ctx, true);
    auto* serBool = WKSerializedScriptValueCreate(ctx, boolVal, nullptr);
    Require(serBool != nullptr);
    auto* deBool = WKSerializedScriptValueDeserialize(serBool, ctx, nullptr);
    Require(deBool != nullptr && JSValueIsBoolean(ctx, deBool) && JSValueToBoolean(ctx, deBool));
    WKRelease(serBool);

    auto* nullVal = JSValueMakeNull(ctx);
    auto* serNull = WKSerializedScriptValueCreate(ctx, nullVal, nullptr);
    Require(serNull != nullptr);
    auto* deNull = WKSerializedScriptValueDeserialize(serNull, ctx, nullptr);
    Require(deNull != nullptr && JSValueIsNull(ctx, deNull));
    WKRelease(serNull);

    auto* undefVal = JSValueMakeUndefined(ctx);
    auto* serUndef = WKSerializedScriptValueCreate(ctx, undefVal, nullptr);
    Require(serUndef != nullptr);
    auto* deUndef = WKSerializedScriptValueDeserialize(serUndef, ctx, nullptr);
    Require(deUndef != nullptr && JSValueIsUndefined(ctx, deUndef));
    WKRelease(serUndef);

    auto* jsJsonStr = JSStringCreateWithUTF8CString_nid_postfix("\"hello AnyPS5\"");
    Require(jsJsonStr != nullptr);
    auto* strVal = JSValueMakeFromJSONString(ctx, jsJsonStr);
    JSStringRelease_nid_postfix(jsJsonStr);
    Require(strVal != nullptr);
    auto* serStr = WKSerializedScriptValueCreate(ctx, strVal, nullptr);
    Require(serStr != nullptr);

    auto* otherCtx = JSGlobalContextCreate(nullptr);
    Require(otherCtx != nullptr);
    auto* deStrOther = WKSerializedScriptValueDeserialize(serStr, otherCtx, nullptr);
    Require(deStrOther != nullptr && JSValueIsString(otherCtx, deStrOther));
    auto* outStr = JSValueToStringCopy(otherCtx, deStrOther, nullptr);
    Require(outStr != nullptr && JSStringIsEqualToUTF8CString(outStr, "hello AnyPS5"));
    JSStringRelease_nid_postfix(outStr);
    JSGlobalContextRelease(otherCtx);

    WKRelease(serStr);

    NKWebKit::JSValueRef exc = nullptr;
    auto* badSer = NKWebKit::ToRef(NKWebKit::Make<NKWebKit::SerializedScriptValue>("invalid json {{{", NKWebKit::SerializedScriptValueKind::Json));
    auto* deBad = WKSerializedScriptValueDeserialize(badSer, ctx, &exc);
    Require(deBad == nullptr);
    Require(exc != nullptr);
    WKRelease(badSer);

    JSGlobalContextRelease(ctx);
}

static void TestRenderTree() {
    auto requireThrows = [](auto&& fn) {
        bool caught = false;
        try {
            fn();
        } catch (const std::invalid_argument&) {
            caught = true;
        }
        Require(caught);
    };

    auto obj = NKWebKit::Make<NKWebKit::RenderObject>();
    Require(WKGetTypeID(obj.Get()) == WKRenderObjectGetTypeID());
    Require(WKRenderObjectCopyElementID(obj.Get()) == nullptr);
    Require(WKRenderObjectCopyElementTagName(obj.Get()) == nullptr);
    Require(WKRenderObjectCopyName(obj.Get()) == nullptr);
    Require(WKRenderObjectCopyTextSnippet(obj.Get()) == nullptr);
    Require(WKRenderObjectGetElementClassNames(obj.Get()) == nullptr);
    Require(WKRenderObjectGetChildren(obj.Get()) == nullptr);
    auto defaultObjRect = WKRenderObjectGetFrameRect(obj.Get());
    Require(defaultObjRect.origin.x == 0.0 && defaultObjRect.origin.y == 0.0);
    Require(defaultObjRect.size.width == 0.0 && defaultObjRect.size.height == 0.0);
    auto defaultObjPos = WKRenderObjectGetAbsolutePosition(obj.Get());
    Require(defaultObjPos.x == 0.0 && defaultObjPos.y == 0.0);
    Require(WKRenderObjectGetTextLength(obj.Get()) == 0);

    obj->elementID = NKWebKit::String::FromUtf8("main-content");
    obj->elementTagName = NKWebKit::String::FromUtf8("div");
    obj->name = NKWebKit::String::FromUtf8("RenderBlock");
    obj->textSnippet = NKWebKit::String::FromUtf8("Hello World");
    auto classes = NKWebKit::Make<NKWebKit::Array>();
    classes->elements.push_back(NKWebKit::String::FromUtf8("container"));
    obj->elementClassNames = classes;
    auto children = NKWebKit::Make<NKWebKit::Array>();
    auto childObj = NKWebKit::Make<NKWebKit::RenderObject>();
    children->elements.push_back(std::move(childObj));
    obj->children = children;
    obj->frameRect = {{10.0, 20.0}, {300.0, 400.0}};
    obj->absolutePosition = {10.0, 20.0};
    obj->textLength = 11;

    auto* idStr = WKRenderObjectCopyElementID(obj.Get());
    Require(idStr != nullptr);
    Require(WKGetTypeID(idStr) == WKStringGetTypeID());
    Require(static_cast<const NKWebKit::String*>(idStr)->Utf8() == "main-content");
    WKRelease(idStr);

    auto* tagStr = WKRenderObjectCopyElementTagName(obj.Get());
    Require(tagStr != nullptr);
    Require(static_cast<const NKWebKit::String*>(tagStr)->Utf8() == "div");
    WKRelease(tagStr);

    auto* nameStr = WKRenderObjectCopyName(obj.Get());
    Require(nameStr != nullptr);
    Require(static_cast<const NKWebKit::String*>(nameStr)->Utf8() == "RenderBlock");
    WKRelease(nameStr);

    auto* snippetStr = WKRenderObjectCopyTextSnippet(obj.Get());
    Require(snippetStr != nullptr);
    Require(static_cast<const NKWebKit::String*>(snippetStr)->Utf8() == "Hello World");
    WKRelease(snippetStr);

    Require(WKRenderObjectGetElementClassNames(obj.Get()) == classes.Get());
    Require(WKRenderObjectGetChildren(obj.Get()) == children.Get());
    auto objRect = WKRenderObjectGetFrameRect(obj.Get());
    Require(objRect.origin.x == 10.0 && objRect.origin.y == 20.0);
    Require(objRect.size.width == 300.0 && objRect.size.height == 400.0);
    auto objPos = WKRenderObjectGetAbsolutePosition(obj.Get());
    Require(objPos.x == 10.0 && objPos.y == 20.0);
    Require(WKRenderObjectGetTextLength(obj.Get()) == 11);

    auto layer = NKWebKit::Make<NKWebKit::RenderLayer>();
    Require(WKGetTypeID(layer.Get()) == WKRenderLayerGetTypeID());
    Require(WKRenderLayerGetRenderer(layer.Get()) == nullptr);
    Require(WKRenderLayerGetFrameContentsLayer(layer.Get()) == nullptr);
    Require(WKRenderLayerCopyRendererName(layer.Get()) == nullptr);
    Require(WKRenderLayerCopyElementTagName(layer.Get()) == nullptr);
    Require(WKRenderLayerCopyElementID(layer.Get()) == nullptr);
    Require(WKRenderLayerGetElementClassNames(layer.Get()) == nullptr);
    Require(WKRenderLayerGetNegativeZOrderList(layer.Get()) == nullptr);
    Require(WKRenderLayerGetPositiveZOrderList(layer.Get()) == nullptr);
    Require(WKRenderLayerGetNormalFlowList(layer.Get()) == nullptr);
    Require(!WKRenderLayerIsClipping(layer.Get()));
    Require(!WKRenderLayerIsClipped(layer.Get()));
    Require(!WKRenderLayerIsReflection(layer.Get()));
    Require(WKRenderLayerGetCompositingLayerType(layer.Get()) == 0);
    Require(WKRenderLayerGetBackingStoreMemoryEstimate(layer.Get()) == 0);
    auto defaultLayerBounds = WKRenderLayerGetAbsoluteBounds(layer.Get());
    Require(defaultLayerBounds.origin.x == 0.0 && defaultLayerBounds.origin.y == 0.0);
    Require(defaultLayerBounds.size.width == 0.0 && defaultLayerBounds.size.height == 0.0);

    auto childLayer = NKWebKit::Make<NKWebKit::RenderLayer>();
    auto negList = NKWebKit::Make<NKWebKit::Array>();
    auto posList = NKWebKit::Make<NKWebKit::Array>();
    auto flowList = NKWebKit::Make<NKWebKit::Array>();
    layer->renderer = obj;
    layer->frameContentsLayer = childLayer;
    layer->rendererName = NKWebKit::String::FromUtf8("RenderLayerModel");
    layer->elementTagName = NKWebKit::String::FromUtf8("body");
    layer->elementID = NKWebKit::String::FromUtf8("page-body");
    layer->elementClassNames = classes;
    layer->negativeZOrderList = negList;
    layer->positiveZOrderList = posList;
    layer->normalFlowList = flowList;
    layer->isClipping = true;
    layer->isClipped = true;
    layer->isReflection = true;
    layer->compositingLayerType = 2;
    layer->backingStoreMemoryEstimate = 1048576;
    layer->absoluteBounds = {{5.0, 15.0}, {800.0, 600.0}};

    Require(WKRenderLayerGetRenderer(layer.Get()) == obj.Get());
    Require(WKRenderLayerGetFrameContentsLayer(layer.Get()) == childLayer.Get());
    auto* rName = WKRenderLayerCopyRendererName(layer.Get());
    Require(rName != nullptr);
    Require(static_cast<const NKWebKit::String*>(rName)->Utf8() == "RenderLayerModel");
    WKRelease(rName);
    auto* eTag = WKRenderLayerCopyElementTagName(layer.Get());
    Require(eTag != nullptr);
    Require(static_cast<const NKWebKit::String*>(eTag)->Utf8() == "body");
    WKRelease(eTag);
    auto* eId = WKRenderLayerCopyElementID(layer.Get());
    Require(eId != nullptr);
    Require(static_cast<const NKWebKit::String*>(eId)->Utf8() == "page-body");
    WKRelease(eId);
    Require(WKRenderLayerGetElementClassNames(layer.Get()) == classes.Get());
    Require(WKRenderLayerGetNegativeZOrderList(layer.Get()) == negList.Get());
    Require(WKRenderLayerGetPositiveZOrderList(layer.Get()) == posList.Get());
    Require(WKRenderLayerGetNormalFlowList(layer.Get()) == flowList.Get());
    Require(WKRenderLayerIsClipping(layer.Get()));
    Require(WKRenderLayerIsClipped(layer.Get()));
    Require(WKRenderLayerIsReflection(layer.Get()));
    Require(WKRenderLayerGetCompositingLayerType(layer.Get()) == 2);
    Require(WKRenderLayerGetBackingStoreMemoryEstimate(layer.Get()) == 1048576);
    auto bounds = WKRenderLayerGetAbsoluteBounds(layer.Get());
    Require(bounds.origin.x == 5.0 && bounds.origin.y == 15.0);
    Require(bounds.size.width == 800.0 && bounds.size.height == 600.0);

    requireThrows([] { WKRenderObjectCopyElementID(nullptr); });
    requireThrows([] { WKRenderObjectCopyElementTagName(nullptr); });
    requireThrows([] { WKRenderObjectCopyName(nullptr); });
    requireThrows([] { WKRenderObjectCopyTextSnippet(nullptr); });
    requireThrows([] { WKRenderObjectGetAbsolutePosition(nullptr); });
    requireThrows([] { WKRenderObjectGetChildren(nullptr); });
    requireThrows([] { WKRenderObjectGetElementClassNames(nullptr); });
    requireThrows([] { WKRenderObjectGetFrameRect(nullptr); });
    requireThrows([] { WKRenderObjectGetTextLength(nullptr); });

    requireThrows([] { WKRenderLayerCopyElementID(nullptr); });
    requireThrows([] { WKRenderLayerCopyElementTagName(nullptr); });
    requireThrows([] { WKRenderLayerCopyRendererName(nullptr); });
    requireThrows([] { WKRenderLayerGetAbsoluteBounds(nullptr); });
    requireThrows([] { WKRenderLayerGetBackingStoreMemoryEstimate(nullptr); });
    requireThrows([] { WKRenderLayerGetCompositingLayerType(nullptr); });
    requireThrows([] { WKRenderLayerGetElementClassNames(nullptr); });
    requireThrows([] { WKRenderLayerGetFrameContentsLayer(nullptr); });
    requireThrows([] { WKRenderLayerGetNegativeZOrderList(nullptr); });
    requireThrows([] { WKRenderLayerGetNormalFlowList(nullptr); });
    requireThrows([] { WKRenderLayerGetPositiveZOrderList(nullptr); });
    requireThrows([] { WKRenderLayerGetRenderer(nullptr); });
    requireThrows([] { WKRenderLayerIsClipped(nullptr); });
    requireThrows([] { WKRenderLayerIsClipping(nullptr); });
    requireThrows([] { WKRenderLayerIsReflection(nullptr); });

    requireThrows([&] { WKRenderLayerGetRenderer(obj.Get()); });
    requireThrows([&] { WKRenderObjectGetChildren(layer.Get()); });
}

static void TestView() {
    auto view = NKWebKit::Make<NKWebKit::View>();
    const void* ref = view.Get();

    Require(WKViewGetPageScaleFactor(ref) == 1.0);
    Require(WKViewGetViewScaleFactor(ref) == 1.0);
    Require(!WKViewIsFullScreen(ref));
    Require(view->drawsBackground);

    WKViewSetPageScaleFactor(ref, 2.5);
    Require(WKViewGetPageScaleFactor(ref) == 2.5);

    WKViewSetViewScaleFactor(ref, 1.75);
    Require(WKViewGetViewScaleFactor(ref) == 1.75);

    Require(!view->isActive);
    Require(!view->isFocused);
    Require(!view->isVisible);
    Require(view->size.width == 0.0);
    Require(view->size.height == 0.0);

    WKViewSetActive(ref, true);
    Require(view->isActive);
    WKViewSetActive(ref, false);
    Require(!view->isActive);

    WKViewSetFocus(ref, true);
    Require(view->isFocused);
    WKViewSetFocus(ref, false);
    Require(!view->isFocused);

    WKViewSetVisible(ref, true);
    Require(view->isVisible);
    WKViewSetVisible(ref, false);
    Require(!view->isVisible);

    WKViewSetSize(ref, NKWebKit::SizeValue{ 1920.0, 1080.0 });
    Require(view->size.width == 1920.0);
    Require(view->size.height == 1080.0);

    WKViewSetDrawsBackground(ref, false);
    Require(!view->drawsBackground);
    WKViewSetDrawsBackground(ref, true);
    Require(view->drawsBackground);

    WKViewWillEnterFullScreen(ref);
    Require(WKViewIsFullScreen(ref));
    WKViewDidEnterFullScreen(ref);
    Require(WKViewIsFullScreen(ref));
    WKViewRequestExitFullScreen(ref);
    Require(WKViewIsFullScreen(ref));
    WKViewWillExitFullScreen(ref);
    Require(WKViewIsFullScreen(ref));
    WKViewDidExitFullScreen(ref);
    Require(!WKViewIsFullScreen(ref));

    WKViewDidEnterFullScreen(ref);
    Require(!WKViewIsFullScreen(ref));
    WKViewRequestExitFullScreen(ref);
    Require(!WKViewIsFullScreen(ref));
    WKViewWillExitFullScreen(ref);
    Require(!WKViewIsFullScreen(ref));
    WKViewDidExitFullScreen(ref);
    Require(!WKViewIsFullScreen(ref));
    WKViewWillEnterFullScreen(ref);
    WKViewWillEnterFullScreen(ref);
    Require(WKViewIsFullScreen(ref));
    WKViewDidExitFullScreen(ref);
    Require(!WKViewIsFullScreen(ref));

    bool threw = false;
    try {
        WKViewSetPageScaleFactor(ref, 0.0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewSetPageScaleFactor(ref, -1.0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewSetViewScaleFactor(ref, 0.0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewSetViewScaleFactor(ref, -0.5);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewDidEnterFullScreen(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewDidExitFullScreen(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewRequestExitFullScreen(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewWillEnterFullScreen(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewWillExitFullScreen(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewGetPageScaleFactor(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewGetViewScaleFactor(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewIsFullScreen(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewSetDrawsBackground(nullptr, true);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewSetPageScaleFactor(nullptr, 1.0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewSetViewScaleFactor(nullptr, 1.0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewSetSize(ref, NKWebKit::SizeValue{ -1.0, 1080.0 });
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewSetSize(ref, NKWebKit::SizeValue{ 1920.0, -1.0 });
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewSetSize(ref, NKWebKit::SizeValue{ std::numeric_limits<double>::quiet_NaN(), 1080.0 });
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewSetActive(nullptr, true);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewSetFocus(nullptr, true);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewSetVisible(nullptr, true);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        WKViewSetSize(nullptr, NKWebKit::SizeValue{ 100.0, 100.0 });
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

int main() {
    TestTypeIDs();
    TestRetainRelease();
    TestRetainWhileDeleted();
    TestStrings();
    TestURL();
    TestArray();
    TestDictionary();
    TestNullContainerItems();
    TestData();
    TestNumbers();
    TestGeometry();
    TestUserContentURLPattern();
    TestURLRequestResponse();
    TestError();
    TestNavigationData();
    TestHitTestResult();
    TestBackForwardList();
    TestBundleBackForwardList();
    TestBundleScriptWorld();
    TestBundlePageGroup();
    TestBundleDOMWindowExtension();
    TestBundleHitTestResult();
    TestBundleNodeHandle();
    TestBundleFrameScroll();
    TestBundlePagination();
    TestBundleFrameForms();
    TestBundleFrameActions();
    TestDownload();
    TestAXObject();
    TestPopupMenuItem();
    TestMediaSessionMetadata();
    TestOpenPanelResultListener();
    TestProtectionSpace();
    TestPermissionRequests();
    TestFrameHandle();
    TestOpenPanelParameters();
    TestNotification();
    TestImage();
    TestAuthentication();
    TestCertificateInfo();
    TestSecurityOriginStringCopies();
    try {
        TestEmptyFrameLoaderClient();
        TestEmptyFrameLoaderResourceCallbacks();
    } catch (const std::runtime_error& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }

    TestInspector();
    TestFormSubmissionListener();
    TestContext();
    TestIconDatabase();
    TestSessionState();
    TestSerializedScriptValue();
    TestRunLoop();
    try {
        TestEmptyFrameLoaderLifecycleCallbacks();
    } catch (const std::runtime_error& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    TestFrame();
    TestRenderTree();
    TestView();
    std::printf("All libSceNKWebKit Base tests passed!\n");
    return 0;
}
