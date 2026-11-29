#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

using NKWebKit::WebCoreAbi::ReferrerPolicy;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::URL;

void Require(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "SecurityPolicyReferrer check failed at line %d\n", line);
        std::abort();
    }
}

#define REQUIRE(cond) Require((cond), __LINE__)

String MakeString(std::string_view text, bool wide) {
    if (wide) {
        std::u16string units(text.begin(), text.end());
        return _ZN3WTF10StringImpl6createEPKDsj(units.data(), static_cast<unsigned>(units.size()));
    }
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

URL MakeURL(std::string_view text, bool wide) {
    const URL base{};
    const String relative = MakeString(text, wide);
    URL out{};
    _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&out, &base, &relative, nullptr);
    return out;
}

std::string ReadAscii(const String& value) {
    if (!value.impl) return {};
    if (value.impl->hashAndFlags & 4u) {
        return std::string(static_cast<const char*>(value.impl->data), value.impl->length);
    }
    const auto* ptr = static_cast<const char16_t*>(value.impl->data);
    std::string out;
    out.reserve(value.impl->length);
    for (unsigned i = 0; i < value.impl->length; ++i) out.push_back(static_cast<char>(ptr[i]));
    return out;
}

void ExpectHeader(ReferrerPolicy policy, std::string_view destText, std::string_view refText, std::string_view expected, bool wide = false) {
    const URL dest = MakeURL(destText, wide);
    const String ref = MakeString(refText, wide);
    const String actual = _ZN7WebCore14SecurityPolicy22generateReferrerHeaderENS_14ReferrerPolicyERKN3WTF3URLERKNS2_6StringE(
        policy, &dest, &ref);
    if (expected.empty()) {
        REQUIRE(actual.impl == nullptr || actual.impl->length == 0);
    } else {
        REQUIRE(actual.impl != nullptr);
        REQUIRE(ReadAscii(actual) == expected);
    }
}

void TestPolicies() {
    const std::string_view httpsSameDest = "https://a.example/dest";
    const std::string_view httpsCrossDest = "https://b.example/dest";
    const std::string_view httpCrossDest = "http://b.example/dest";
    const std::string_view httpsRef = "https://a.example/page?q=1";
    const std::string_view httpSameDest = "http://a.example/dest";
    const std::string_view httpRef = "http://a.example/page?q=1";

    for (bool wide : {false, true}) {
        ExpectHeader(ReferrerPolicy::NoReferrer, httpsSameDest, httpsRef, "", wide);
        ExpectHeader(ReferrerPolicy::NoReferrer, httpCrossDest, httpRef, "", wide);

        ExpectHeader(ReferrerPolicy::NoReferrerWhenDowngrade, httpsSameDest, httpsRef, httpsRef, wide);
        ExpectHeader(ReferrerPolicy::NoReferrerWhenDowngrade, httpsCrossDest, httpsRef, httpsRef, wide);
        ExpectHeader(ReferrerPolicy::NoReferrerWhenDowngrade, httpCrossDest, httpsRef, "", wide);
        ExpectHeader(ReferrerPolicy::NoReferrerWhenDowngrade, httpsCrossDest, httpRef, httpRef, wide);
        ExpectHeader(ReferrerPolicy::EmptyString, httpCrossDest, httpsRef, "", wide);
        ExpectHeader(ReferrerPolicy::EmptyString, httpsCrossDest, httpRef, httpRef, wide);

        ExpectHeader(ReferrerPolicy::SameOrigin, httpsSameDest, httpsRef, httpsRef, wide);
        ExpectHeader(ReferrerPolicy::SameOrigin, httpsCrossDest, httpsRef, "", wide);
        ExpectHeader(ReferrerPolicy::SameOrigin, httpSameDest, httpsRef, "", wide);
        ExpectHeader(ReferrerPolicy::SameOrigin, "https://a.example:443/dest", httpsRef, httpsRef, wide);
        ExpectHeader(ReferrerPolicy::SameOrigin, "https://a.example:8443/dest", httpsRef, "", wide);

        ExpectHeader(ReferrerPolicy::Origin, httpsSameDest, httpsRef, "https://a.example/", wide);
        ExpectHeader(ReferrerPolicy::Origin, httpCrossDest, httpsRef, "https://a.example/", wide);

        ExpectHeader(ReferrerPolicy::StrictOrigin, httpsSameDest, httpsRef, "https://a.example/", wide);
        ExpectHeader(ReferrerPolicy::StrictOrigin, httpsCrossDest, httpsRef, "https://a.example/", wide);
        ExpectHeader(ReferrerPolicy::StrictOrigin, httpCrossDest, httpsRef, "", wide);
        ExpectHeader(ReferrerPolicy::StrictOrigin, httpCrossDest, httpRef, "http://a.example/", wide);

        ExpectHeader(ReferrerPolicy::OriginWhenCrossOrigin, httpsSameDest, httpsRef, httpsRef, wide);
        ExpectHeader(ReferrerPolicy::OriginWhenCrossOrigin, httpsCrossDest, httpsRef, "https://a.example/", wide);
        ExpectHeader(ReferrerPolicy::OriginWhenCrossOrigin, httpCrossDest, httpsRef, "https://a.example/", wide);

        ExpectHeader(ReferrerPolicy::StrictOriginWhenCrossOrigin, httpsSameDest, httpsRef, httpsRef, wide);
        ExpectHeader(ReferrerPolicy::StrictOriginWhenCrossOrigin, httpsCrossDest, httpsRef, "https://a.example/", wide);
        ExpectHeader(ReferrerPolicy::StrictOriginWhenCrossOrigin, httpCrossDest, httpsRef, "", wide);
        ExpectHeader(ReferrerPolicy::StrictOriginWhenCrossOrigin, httpCrossDest, httpRef, "http://a.example/", wide);

        ExpectHeader(ReferrerPolicy::UnsafeUrl, httpsSameDest, httpsRef, httpsRef, wide);
        ExpectHeader(ReferrerPolicy::UnsafeUrl, httpCrossDest, httpsRef, httpsRef, wide);

        ExpectHeader(ReferrerPolicy::UnsafeUrl, httpsSameDest, "file:///etc/passwd", "", wide);
        ExpectHeader(ReferrerPolicy::UnsafeUrl, httpsSameDest, "ftp://a.example/file", "", wide);
        ExpectHeader(ReferrerPolicy::UnsafeUrl, httpsSameDest, "data:text/plain,hi", "", wide);
        ExpectHeader(ReferrerPolicy::UnsafeUrl, httpsSameDest, "", "", wide);
    }

    const URL dest = MakeURL(httpsSameDest, false);
    const String nullRef;
    const String result = _ZN7WebCore14SecurityPolicy22generateReferrerHeaderENS_14ReferrerPolicyERKN3WTF3URLERKNS2_6StringE(
        ReferrerPolicy::UnsafeUrl, &dest, &nullRef);
    REQUIRE(result.impl == nullptr);

    ExpectHeader(ReferrerPolicy::Origin, httpsCrossDest, "https://a.example:8443/path", "https://a.example:8443/");
}

unsigned char* MapGuardedPage() {
#ifdef _WIN32
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, 8192, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    REQUIRE(pages != nullptr);
    DWORD previous = 0;
    REQUIRE(VirtualProtect(pages + 4096, 4096, PAGE_NOACCESS, &previous) != 0);
#else
    void* mapped = mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    REQUIRE(mapped != MAP_FAILED);
    auto* pages = static_cast<unsigned char*>(mapped);
    REQUIRE(mprotect(pages + 4096, 4096, PROT_NONE) == 0);
#endif
    return pages;
}

void UnmapGuardedPage(unsigned char* pages) {
#ifdef _WIN32
    REQUIRE(VirtualFree(pages, 0, MEM_RELEASE) != 0);
#else
    REQUIRE(munmap(pages, 8192) == 0);
#endif
}

template <typename Fn>
bool ThrowsInvalidArgumentPreservingErrno(Fn&& fn) {
    errno = 71;
    bool threw = false;
    try {
        fn();
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    return threw && errno == 71;
}

void TestErrorsAndGuestPointers() {
    const URL dest = MakeURL("https://a.example/dest", false);
    const String ref = MakeString("https://a.example/page", false);

    REQUIRE(ThrowsInvalidArgumentPreservingErrno([&] {
        _ZN7WebCore14SecurityPolicy22generateReferrerHeaderENS_14ReferrerPolicyERKN3WTF3URLERKNS2_6StringE(
            static_cast<ReferrerPolicy>(9), &dest, &ref);
    }));
    REQUIRE(ThrowsInvalidArgumentPreservingErrno([&] {
        _ZN7WebCore14SecurityPolicy22generateReferrerHeaderENS_14ReferrerPolicyERKN3WTF3URLERKNS2_6StringE(
            ReferrerPolicy::NoReferrerWhenDowngrade, nullptr, &ref);
    }));
    REQUIRE(ThrowsInvalidArgumentPreservingErrno([&] {
        _ZN7WebCore14SecurityPolicy22generateReferrerHeaderENS_14ReferrerPolicyERKN3WTF3URLERKNS2_6StringE(
            ReferrerPolicy::NoReferrerWhenDowngrade, &dest, nullptr);
    }));
    REQUIRE(ThrowsInvalidArgumentPreservingErrno([&] {
        _ZN7WebCore14SecurityPolicy22generateReferrerHeaderENS_14ReferrerPolicyERKN3WTF3URLERKNS2_6StringE(
            ReferrerPolicy::NoReferrerWhenDowngrade, reinterpret_cast<const URL*>(std::uintptr_t{0x10}), &ref);
    }));
    REQUIRE(ThrowsInvalidArgumentPreservingErrno([&] {
        _ZN7WebCore14SecurityPolicy22generateReferrerHeaderENS_14ReferrerPolicyERKN3WTF3URLERKNS2_6StringE(
            ReferrerPolicy::NoReferrerWhenDowngrade, &dest, reinterpret_cast<const String*>(std::uintptr_t{0x10}));
    }));

    unsigned char* pages = MapGuardedPage();
    std::memset(pages, 'a', 4096);
    StringImpl impl{2, 8192, pages, 4};
    String str(&impl);
    REQUIRE(ThrowsInvalidArgumentPreservingErrno([&] {
        _ZN7WebCore14SecurityPolicy22generateReferrerHeaderENS_14ReferrerPolicyERKN3WTF3URLERKNS2_6StringE(
            ReferrerPolicy::NoReferrerWhenDowngrade, &dest, &str);
    }));
    UnmapGuardedPage(pages);
    str.impl = nullptr;
}

}  // namespace

int main() {
    TestPolicies();
    TestErrorsAndGuestPointers();
    return 0;
}
