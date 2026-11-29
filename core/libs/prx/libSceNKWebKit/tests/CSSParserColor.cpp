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

using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

void Require(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "CSSParserColor check failed at line %d\n", line);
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

constexpr WebCore::Color MakeExpectedSRGBA(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
    constexpr std::uint64_t colorSpaceSrgb = 17ULL << 56;
    constexpr std::uint64_t valid = 1ULL << 50;
    return WebCore::Color{colorSpaceSrgb | valid | (static_cast<std::uint64_t>(r) << 24)
                          | (static_cast<std::uint64_t>(g) << 16)
                          | (static_cast<std::uint64_t>(b) << 8) | a};
}

WebCore::Color Parse(std::string_view text, bool strict, bool wide) {
    const String str = MakeString(text, wide);
    WebCore::Color out{};
    WebCore::Color* ret = _ZN7WebCore9CSSParser10parseColorERKN3WTF6StringEb(&out, &str, strict);
    REQUIRE(ret == &out);
    return out;
}

std::string SerializeHTML(const WebCore::Color& color) {
    const String str = _ZN7WebCore20serializationForHTMLERKNS_5ColorE(&color);
    REQUIRE(str.impl != nullptr);
    REQUIRE((str.impl->hashAndFlags & 4u) != 0);
    return std::string(static_cast<const char*>(str.impl->data), str.impl->length);
}

void ExpectValid(std::string_view input, bool strict, std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
    const WebCore::Color expected = MakeExpectedSRGBA(r, g, b, a);
    for (bool wide : {false, true}) {
        const WebCore::Color actual = Parse(input, strict, wide);
        if (actual.m_colorAndFlags != expected.m_colorAndFlags) {
            std::fprintf(stderr, "Mismatch input='%.*s' strict=%d wide=%d actual=0x%llx expected=0x%llx\n",
                static_cast<int>(input.size()), input.data(), strict ? 1 : 0, wide ? 1 : 0,
                static_cast<unsigned long long>(actual.m_colorAndFlags),
                static_cast<unsigned long long>(expected.m_colorAndFlags));
            std::abort();
        }
    }
}

void ExpectInvalid(std::string_view input, bool strict) {
    for (bool wide : {false, true}) {
        const WebCore::Color actual = Parse(input, strict, wide);
        REQUIRE(actual.m_colorAndFlags == 0);
    }
}

void TestHexAndQuirks() {
    ExpectValid("#abc", true, 0xaa, 0xbb, 0xcc, 0xff);
    ExpectValid("#1234", true, 0x11, 0x22, 0x33, 0x44);
    ExpectValid("#1a2B3c", true, 0x1a, 0x2b, 0x3c, 0xff);
    ExpectValid("#12345678", true, 0x12, 0x34, 0x56, 0x78);
    ExpectValid(" \t\n\r\f#ff8000\t\f ", true, 0xff, 0x80, 0x00, 0xff);

    ExpectInvalid("abc", true);
    ExpectInvalid("112233", true);
    ExpectInvalid(" 112233 ", false);
    ExpectValid("abc", false, 0xaa, 0xbb, 0xcc, 0xff);
    ExpectValid("112233", false, 0x11, 0x22, 0x33, 0xff);
    ExpectInvalid("1234", false);
    ExpectInvalid("#12345", true);
    ExpectInvalid("#12g", true);
    ExpectInvalid("#1234567", true);
}

void TestNamedColors() {
    ExpectValid("red", true, 255, 0, 0, 255);
    ExpectValid("ReBeCcApUrPlE", true, 0x66, 0x33, 0x99, 255);
    ExpectValid(" \tCornFlowerBlue\n", true, 0x64, 0x95, 0xed, 255);
    ExpectValid("transparent", true, 0, 0, 0, 0);
    ExpectValid("alpha", true, 0, 0, 0, 0);
    ExpectValid("gray", true, 0x80, 0x80, 0x80, 255);
    ExpectValid("grey", true, 0x80, 0x80, 0x80, 255);
    ExpectValid("green", true, 0x00, 0x80, 0x00, 255);
    ExpectValid("darkgray", true, 0xa9, 0xa9, 0xa9, 255);
    ExpectValid("darkgreen", true, 0x00, 0x64, 0x00, 255);
    ExpectValid("darkgrey", true, 0xa9, 0xa9, 0xa9, 255);
    ExpectValid("lightslategray", true, 0x77, 0x88, 0x99, 255);
    ExpectValid("lightslategrey", true, 0x77, 0x88, 0x99, 255);
    ExpectValid("lightsteelblue", true, 0xb0, 0xc4, 0xde, 255);
    ExpectValid("yellowgreen", true, 0x9a, 0xcd, 0x32, 255);

    ExpectInvalid("notacolor", true);
    ExpectInvalid("currentcolor", true);
    ExpectInvalid("", true);
}

void TestRGBAndRGBA() {
    ExpectValid("rgb(12, 34, 56)", true, 12, 34, 56, 255);
    ExpectValid("RGBA( 12 , 34 , 56 , 0.5 )", true, 12, 34, 56, 128);
    ExpectValid("rgb(100%, 0%, 50%)", true, 255, 0, 128, 255);
    ExpectValid("rgba(100%, 50%, 0%, 25%)", true, 255, 128, 0, 64);
    ExpectValid("rgb(-10, 300, 127.6)", true, 0, 255, 128, 255);
    ExpectValid("rgba(10, 20, 30, 1.5)", true, 10, 20, 30, 255);
    ExpectValid("rgba(10, 20, 30, -0.5)", true, 10, 20, 30, 0);
    ExpectValid("rgb(12 34 56)", true, 12, 34, 56, 255);
    ExpectValid("rgb(12 34 56 / 0.5)", true, 12, 34, 56, 128);
    ExpectValid("rgba(100% 50% 0% / 50%)", true, 255, 128, 0, 128);
    ExpectValid("rgb(1e2, .5, 10)", true, 100, 1, 10, 255);

    ExpectInvalid("rgb(255, 50%, 0)", true);
    ExpectInvalid("rgb(255 50% 0)", true);
    ExpectInvalid("rgb(12, 34)", true);
    ExpectInvalid("rgb(12 34, 56)", true);
    ExpectInvalid("rgb(12, 34, 56 / 0.5)", true);
    ExpectInvalid("rgb(12 34 56, 0.5)", true);
    ExpectInvalid("rgb(12, 34, 56) extra", true);
    ExpectInvalid("rgb (12, 34, 56)", true);
    ExpectInvalid("rgb(1., 2, 3)", true);
    ExpectInvalid("rgb(12px, 34, 56)", true);
}

void TestHSLAndHSLA() {
    ExpectValid("hsl(0, 100%, 50%)", true, 255, 0, 0, 255);
    ExpectValid("hsl(120deg, 100%, 50%)", true, 0, 255, 0, 255);
    ExpectValid("hsla(240deg, 100%, 50%, 0.5)", true, 0, 0, 255, 128);
    ExpectValid("hsl(0.5turn, 100%, 50%)", true, 0, 255, 255, 255);
    ExpectValid("hsl(200grad, 100%, 50%)", true, 0, 255, 255, 255);
    ExpectValid("hsl(3.141592653589793rad, 100%, 50%)", true, 0, 255, 255, 255);
    ExpectValid("hsl(-120, 100%, 50%)", true, 0, 0, 255, 255);
    ExpectValid("hsl(60 100% 50% / 20%)", true, 255, 255, 0, 51);
    ExpectValid("hsl(180, 0%, 50%)", true, 128, 128, 128, 255);
    ExpectValid("hsl(0, 200%, 150%)", true, 255, 255, 255, 255);

    ExpectInvalid("hsl(0, 100, 50%)", true);
    ExpectInvalid("hsl(0%, 100%, 50%)", true);
    ExpectInvalid("hsl(0deg, 100%, 50% / 0.5)", true);
    ExpectInvalid("hsl(0px, 100%, 50%)", true);
}

void TestRoundTripAndNull() {
    const String input = MakeString("rgba(12, 34, 56, 0.5)", false);
    WebCore::Color color{};
    _ZN7WebCore9CSSParser10parseColorERKN3WTF6StringEb(&color, &input, true);
    REQUIRE(SerializeHTML(color) == "rgba(12, 34, 56, 0.5)");

    const String nullString;
    WebCore::Color nullOut{};
    _ZN7WebCore9CSSParser10parseColorERKN3WTF6StringEb(&nullOut, &nullString, true);
    REQUIRE(nullOut.m_colorAndFlags == 0);

    const String nonAscii = _ZN3WTF10StringImpl6createEPKDsj(u"\u00e9red", 4);
    _ZN7WebCore9CSSParser10parseColorERKN3WTF6StringEb(&nullOut, &nonAscii, true);
    REQUIRE(nullOut.m_colorAndFlags == 0);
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

void TestInvalidPointers() {
    WebCore::Color out{};
    const String valid = MakeString("red", false);
    bool threw = false;
    try {
        _ZN7WebCore9CSSParser10parseColorERKN3WTF6StringEb(nullptr, &valid, true);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    REQUIRE(threw);

    threw = false;
    try {
        _ZN7WebCore9CSSParser10parseColorERKN3WTF6StringEb(&out, nullptr, true);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    REQUIRE(threw);

    REQUIRE(ThrowsInvalidArgumentPreservingErrno([&] {
        _ZN7WebCore9CSSParser10parseColorERKN3WTF6StringEb(&out, reinterpret_cast<const String*>(std::uintptr_t{0x10}), true);
    }));

    {
        String badImpl(reinterpret_cast<StringImpl*>(std::uintptr_t{0x10}));
        REQUIRE(ThrowsInvalidArgumentPreservingErrno([&] {
            _ZN7WebCore9CSSParser10parseColorERKN3WTF6StringEb(&out, &badImpl, true);
        }));
        badImpl.impl = nullptr;
    }

    StringImpl impl{2, 4, nullptr, 4};
    String str(&impl);
    REQUIRE(ThrowsInvalidArgumentPreservingErrno([&] {
        _ZN7WebCore9CSSParser10parseColorERKN3WTF6StringEb(&out, &str, true);
    }));

    unsigned char* pages = MapGuardedPage();
    std::memset(pages, ' ', 4096);
    impl.data = pages;
    impl.length = 8192;
    impl.hashAndFlags = 4;
    REQUIRE(ThrowsInvalidArgumentPreservingErrno([&] {
        _ZN7WebCore9CSSParser10parseColorERKN3WTF6StringEb(&out, &str, true);
    }));
    UnmapGuardedPage(pages);
    str.impl = nullptr;
}

} // namespace

int main() {
    TestHexAndQuirks();
    TestNamedColors();
    TestRGBAndRGBA();
    TestHSLAndHSLA();
    TestRoundTripAndNull();
    TestInvalidPointers();
    return 0;
}
