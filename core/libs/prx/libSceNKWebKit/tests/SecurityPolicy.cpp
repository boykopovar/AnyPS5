#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <string>
#include <string_view>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static std::size_t HostPageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}


namespace {

using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::URL;

String MakeString(std::string_view text, bool wide) {
    if (wide) {
        std::u16string units(text.begin(), text.end());
        return _ZN3WTF10StringImpl6createEPKDsj(units.data(), static_cast<unsigned>(units.size()));
    }
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

void Check(const URL& url, const String& referrer, bool expected, std::string_view label) {
    bool actual = _ZN7WebCore14SecurityPolicy18shouldHideReferrerERKN3WTF3URLERKNS1_6StringE(&url, &referrer);
    if (actual != expected) {
        std::fprintf(stderr, "shouldHideReferrer mismatch: %.*s, expected %d got %d\n", static_cast<int>(label.size()), label.data(), expected, actual);
        std::abort();
    }
}

void Test() {
    struct ReferrerCase { std::string_view text; int scheme; };
    const ReferrerCase cases[] = {
        {"http://source/", 1}, {"https://source/", 2}, {"ftp://source/", 0},
        {"file:///source", 0}, {"data:text/plain,source", 0}, {"relative/path", 0},
        {"HtTp://source/", 1}, {"hTtPs://source/", 2},
        {" \t\r\nhttps://source/", 2}, {"\x01\x1fhttps://source/", 2},
        {std::string_view("\0https://source/", 16), 2},
        {"h\tt\rt\nps\t://source/", 2}, {"h\tt\rt\np\n://source/", 1},
        {"htt ps://source/", 0}, {"https ://source/", 0}, {"httpsx://source/", 0},
        {"https", 0}, {"http", 0}, {"https:", 2}, {"http:", 1},
        {"https\t\r\n:", 2}, {"https\v:", 0}, {"https\x01:", 0},
        {" \t\r\n", 0}, {"", 0}, {"\xa0https://source/", 0}
    };
    struct DestinationCase { std::string_view text; unsigned schemeLength; bool secure; };
    const DestinationCase destinations[] = {
        {"http://target/", 4, false}, {"https://target/", 5, true},
        {"ftp://target/", 3, false}, {"file:///target", 4, false},
        {"HtTpS://target/", 5, true}, {"httpsx://target/", 6, false},
        {" https://target/", 6, false}, {"ht\ttps://target/", 6, false}
    };
    for (bool destinationWide : {false, true}) {
        for (const auto& destination : destinations) {
            auto storage = MakeString(destination.text, destinationWide);
            URL url{storage.impl, 1U | (destination.schemeLength << 6), 0, 0, 0, 0, 0, 0, 0};
            for (bool referrerWide : {false, true}) {
                for (const auto& referrer : cases) {
                    auto text = MakeString(referrer.text, referrerWide);
                    Check(url, text, referrer.scheme == 0 || (referrer.scheme == 2 && !destination.secure), referrer.text);
                }
            }
            Check(url, String(), true, "null referrer string");
            url.bits &= ~1U;
            Check(url, MakeString("https://source/", false), true, "invalid destination, HTTPS referrer");
            Check(url, MakeString("http://source/", true), false, "invalid destination, HTTP referrer");
        }
    }
    URL empty{};
    Check(empty, MakeString("https://source/", true), true, "empty invalid destination");
    Check(empty, String(), true, "both null strings");
    auto unicode = _ZN3WTF10StringImpl6createEPKDsj(u"\u0100https://source/", 16);
    auto secureStorage = MakeString("https://target/", true);
    URL secure{secureStorage.impl, 1U | (5U << 6), 0, 0, 0, 0, 0, 0, 0};
    Check(secure, unicode, true, "non-ASCII UTF-16 prefix");
}

void Require(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "shouldHideReferrer guest pointer check failed at line %d\n", line);
        std::abort();
    }
}

bool Rejected(const String* referrer) {
    const URL url{};
    errno = 71;
    bool rejected = false;
    try {
        _ZN7WebCore14SecurityPolicy18shouldHideReferrerERKN3WTF3URLERKNS1_6StringE(&url, referrer);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    return rejected && errno == 71;
}

unsigned char* MapGuardedPage() {
    const std::size_t pageSize = HostPageSize();
#ifdef _WIN32
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr, __LINE__);
    DWORD previous = 0;
    Require(VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0, __LINE__);
#else
    void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(mapped != MAP_FAILED, __LINE__);
    auto* pages = static_cast<unsigned char*>(mapped);
    Require(mprotect(pages + pageSize, pageSize, PROT_NONE) == 0, __LINE__);
#endif
    return pages;
}

void UnmapGuardedPage(unsigned char* pages) {
#ifdef _WIN32
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0, __LINE__);
#else
    Require(munmap(pages, HostPageSize() * 2) == 0, __LINE__);
#endif
}

void TestGuestPointers() {
    Require(Rejected(reinterpret_cast<const String*>(std::uintptr_t{0x10})), __LINE__);
    {
        String unmapped(reinterpret_cast<NKWebKit::WtfAbi::StringImpl*>(std::uintptr_t{0x10}));
        Require(Rejected(&unmapped), __LINE__);
        unmapped.impl = nullptr;
    }
    NKWebKit::WtfAbi::StringImpl impl{2, 0, nullptr, 4};
    String referrer(&impl);
    impl.length = INT32_MAX;
    impl.data = reinterpret_cast<const void*>(std::uintptr_t{0x10});
    Require(Rejected(&referrer), __LINE__);
    impl.hashAndFlags = 0;
    Require(Rejected(&referrer), __LINE__);

    unsigned char* pages = MapGuardedPage();
    const std::size_t pageSize = HostPageSize();
    std::memset(pages, ' ', pageSize);
    impl.data = pages;
    impl.length = static_cast<unsigned>(pageSize * 2);
    impl.hashAndFlags = 4;
    Require(Rejected(&referrer), __LINE__);

    const URL url{};
    std::memcpy(pages + pageSize - 5, "http:", 5);
    impl.data = pages + pageSize - 5;
    impl.length = 100;
    Require(!_ZN7WebCore14SecurityPolicy18shouldHideReferrerERKN3WTF3URLERKNS1_6StringE(&url, &referrer), __LINE__);
    const char16_t wide[] = u"http:";
    std::memcpy(pages + pageSize - 10, wide, 10);
    impl.data = pages + pageSize - 10;
    impl.hashAndFlags = 0;
    Require(!_ZN7WebCore14SecurityPolicy18shouldHideReferrerERKN3WTF3URLERKNS1_6StringE(&url, &referrer), __LINE__);
    UnmapGuardedPage(pages);
    referrer.impl = nullptr;
    std::puts("shouldHideReferrer: unreadable referrers throw and keep errno, reads stop at the scheme");
}

std::string ReadAscii(const String& string) {
    if (!string.impl || !string.impl->length) return {};
    const auto view = NKWebKit::WtfAbi::ViewOf(string.impl);
    std::string out;
    out.reserve(view.length);
    for (unsigned i = 0; i < view.length; ++i) out.push_back(static_cast<char>(NKWebKit::WtfAbi::CodeUnitAt(view, i)));
    return out;
}

void MakeUrl(URL& out, std::string_view text) {
    const URL base{};
    const String input = MakeString(text, false);
    _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&out, &base, &input, nullptr);
}

void CheckHeader(NKWebKit::WebCoreAbi::ReferrerPolicy policy, const URL& url, const String& referrer,
                 std::string_view expected, int line) {
    const String actual = _ZN7WebCore14SecurityPolicy22generateReferrerHeaderENS_14ReferrerPolicyERKN3WTF3URLERKNS2_6StringE(
        policy, &url, &referrer);
    const std::string text = ReadAscii(actual);
    if (text != expected) {
        std::fprintf(stderr, "generateReferrerHeader mismatch at line %d: expected '%.*s' got '%s'\n",
                     line, static_cast<int>(expected.size()), expected.data(), text.c_str());
        std::abort();
    }
}

void TestGenerateReferrerHeader() {
    using RP = NKWebKit::WebCoreAbi::ReferrerPolicy;
    const String httpsRef = MakeString("https://source.example/a/b?q=1", false);
    const String httpRef = MakeString("http://source.example/a/b?q=1", false);
    const String fileRef = MakeString("file:///tmp/index.html", false);
    const String emptyRef;

    URL sameOriginHttps{};
    MakeUrl(sameOriginHttps, "https://source.example/other");
    URL crossOriginHttps{};
    MakeUrl(crossOriginHttps, "https://other.example/path");
    URL crossOriginHttp{};
    MakeUrl(crossOriginHttp, "http://other.example/path");
    URL sameHostHttp{};
    MakeUrl(sameHostHttp, "http://source.example/other");

    CheckHeader(RP::EmptyString, sameOriginHttps, emptyRef, "", __LINE__);
    CheckHeader(RP::UnsafeUrl, sameOriginHttps, fileRef, "", __LINE__);
    CheckHeader(RP::NoReferrer, sameOriginHttps, httpsRef, "", __LINE__);
    CheckHeader(RP::EmptyString, crossOriginHttps, httpsRef, "https://source.example/a/b?q=1", __LINE__);
    CheckHeader(RP::EmptyString, crossOriginHttp, httpsRef, "", __LINE__);
    CheckHeader(RP::NoReferrerWhenDowngrade, crossOriginHttps, httpsRef, "https://source.example/a/b?q=1", __LINE__);
    CheckHeader(RP::NoReferrerWhenDowngrade, crossOriginHttp, httpsRef, "", __LINE__);
    CheckHeader(RP::NoReferrerWhenDowngrade, crossOriginHttp, httpRef, "http://source.example/a/b?q=1", __LINE__);
    CheckHeader(RP::SameOrigin, sameOriginHttps, httpsRef, "https://source.example/a/b?q=1", __LINE__);
    CheckHeader(RP::SameOrigin, crossOriginHttps, httpsRef, "", __LINE__);
    CheckHeader(RP::SameOrigin, sameHostHttp, httpsRef, "", __LINE__);
    CheckHeader(RP::Origin, crossOriginHttps, httpsRef, "https://source.example/", __LINE__);
    CheckHeader(RP::Origin, crossOriginHttp, httpsRef, "https://source.example/", __LINE__);
    CheckHeader(RP::StrictOrigin, crossOriginHttps, httpsRef, "https://source.example/", __LINE__);
    CheckHeader(RP::StrictOrigin, crossOriginHttp, httpsRef, "", __LINE__);
    CheckHeader(RP::OriginWhenCrossOrigin, sameOriginHttps, httpsRef, "https://source.example/a/b?q=1", __LINE__);
    CheckHeader(RP::OriginWhenCrossOrigin, crossOriginHttps, httpsRef, "https://source.example/", __LINE__);
    CheckHeader(RP::OriginWhenCrossOrigin, crossOriginHttp, httpsRef, "https://source.example/", __LINE__);
    CheckHeader(RP::StrictOriginWhenCrossOrigin, sameOriginHttps, httpsRef, "https://source.example/a/b?q=1", __LINE__);
    CheckHeader(RP::StrictOriginWhenCrossOrigin, crossOriginHttps, httpsRef, "https://source.example/", __LINE__);
    CheckHeader(RP::StrictOriginWhenCrossOrigin, crossOriginHttp, httpsRef, "", __LINE__);
    CheckHeader(RP::UnsafeUrl, crossOriginHttp, httpsRef, "https://source.example/a/b?q=1", __LINE__);

    bool nullRejected = false;
    try {
        static_cast<void>(_ZN7WebCore14SecurityPolicy22generateReferrerHeaderENS_14ReferrerPolicyERKN3WTF3URLERKNS2_6StringE(
            RP::NoReferrer, &sameOriginHttps, nullptr));
    } catch (const std::invalid_argument&) {
        nullRejected = true;
    }
    Require(nullRejected, __LINE__);

    for (const String* candidate : {&httpsRef, &emptyRef, &fileRef}) {
        bool invalidPolicyRejected = false;
        try {
            static_cast<void>(_ZN7WebCore14SecurityPolicy22generateReferrerHeaderENS_14ReferrerPolicyERKN3WTF3URLERKNS2_6StringE(
                static_cast<RP>(9), &sameOriginHttps, candidate));
        } catch (const std::runtime_error&) {
            invalidPolicyRejected = true;
        }
        Require(invalidPolicyRejected, __LINE__);
    }

    const String releasedSame(sameOriginHttps.impl);
    const String releasedCrossHttps(crossOriginHttps.impl);
    const String releasedCrossHttp(crossOriginHttp.impl);
    const String releasedSameHttp(sameHostHttp.impl);
    std::puts("generateReferrerHeader: all ReferrerPolicy cases and error guards passed");
}

}

int main() {
    try {
        Test();
        TestGuestPointers();
        TestGenerateReferrerHeader();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "SecurityPolicy test exception: %s\n", error.what());
        return 1;
    }
}
