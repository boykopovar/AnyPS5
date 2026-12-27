#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "ProgramSdkVersion.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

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
#include <unistd.h>
#endif

namespace {

using NKWebKit::NetworkAbi::LegacyNetworkStorageSession;
using NKWebKit::WebCoreAbi::Cookie;
using NKWebKit::WebCoreAbi::CookieVector;
using NKWebKit::WebCoreAbi::LegacyCookieJar;
using NKWebKit::WebCoreAbi::LegacyCookieRequestHeaderFieldProxy;
using NKWebKit::WebCoreAbi::LegacyCookieRequestHeaderFieldValue;
using NKWebKit::WebCoreAbi::LegacyOptionalIdentifier;
using NKWebKit::WebCoreAbi::LegacySameSiteInfo;
using NKWebKit::WebCoreAbi::StorageSessionProvider;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::URL;

constexpr std::uint32_t Sdk300 = 0x03000000;
constexpr std::uint32_t Sdk400 = 0x04000000;
constexpr std::uint32_t Sdk550 = 0x05500000;
constexpr std::uint32_t Sdk800 = 0x08000000;
constexpr std::uint32_t Sdk900 = 0x09000000;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "session cookie store: check failed at line %d\n", line);
    std::abort();
}

#define Require(value) Check((value), __LINE__)

template<typename Operation>
bool ThrowsInvalidArgument(Operation operation) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

constexpr auto SetCookie = _ZN7WebCore21NetworkStorageSession9setCookieERKNS_6CookieE;
constexpr auto AllCookies = _ZN7WebCore21NetworkStorageSession13getAllCookiesEv;
constexpr auto DeleteAll = _ZN7WebCore21NetworkStorageSession16deleteAllCookiesEv;
constexpr auto DeleteCookie = _ZN7WebCore21NetworkStorageSession12deleteCookieERKNS_6CookieE;
constexpr auto DeleteByUrl = _ZNK7WebCore21NetworkStorageSession12deleteCookieERKN3WTF3URLERKNS1_6StringE;
constexpr auto CookiesForDOM = _ZNK7WebCore21NetworkStorageSession13cookiesForDOMERKN3WTF3URLERKNS_12SameSiteInfoES4_NS1_8OptionalINS1_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS8_INS9_INS_18PageIdentifierTypeEEEEENS_20IncludeSecureCookiesENS_12ShouldAskITPENS_35ShouldRelaxThirdPartyCookieBlockingE;
constexpr auto HeaderValue = _ZNK7WebCore21NetworkStorageSession29cookieRequestHeaderFieldValueERKN3WTF3URLERKNS_12SameSiteInfoES4_NS1_8OptionalINS1_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS8_INS9_INS_18PageIdentifierTypeEEEEENS_20IncludeSecureCookiesENS_12ShouldAskITPENS_35ShouldRelaxThirdPartyCookieBlockingE;
constexpr auto HeaderValueOfProxy = _ZNK7WebCore21NetworkStorageSession29cookieRequestHeaderFieldValueERKNS_29CookieRequestHeaderFieldProxyE;
constexpr auto RawCookies = _ZNK7WebCore21NetworkStorageSession13getRawCookiesERKN3WTF3URLERKNS_12SameSiteInfoES4_NS1_8OptionalINS1_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS8_INS9_INS_18PageIdentifierTypeEEEEENS_12ShouldAskITPENS_35ShouldRelaxThirdPartyCookieBlockingERNS1_6VectorINS_6CookieELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE;

constexpr double FarFuture = 4e15;
constexpr double PastByWallClock = 1e12;

String Text(std::string_view text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

std::string Chars(const String& string) {
    if (!string.impl) return "(null)";
    std::string text;
    const auto view = NKWebKit::WtfAbi::ViewOf(string.impl);
    for (unsigned index = 0; index < view.length; ++index) text.push_back(static_cast<char>(NKWebKit::WtfAbi::CodeUnitAt(view, index)));
    return text;
}

struct Address {
    String text;
    URL url{};

    explicit Address(std::string_view address) : text(Text(address)) {
        const URL base{};
        _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&url, &base, &text, nullptr);
    }
    Address(const Address&) = delete;
    Address& operator=(const Address&) = delete;
    ~Address() {
        NKWebKit::WtfAbi::Release(url.impl);
    }
};

struct Expiry {
    double value;
    bool has;
};

struct LegacyExpiry {
    bool has;
    double value;
};

void SetExpiry(Cookie& cookie, double value, bool legacy) {
    const LegacyExpiry old{true, value};
    const Expiry current{value, true};
    std::memcpy(reinterpret_cast<std::byte*>(&cookie) + 40, legacy ? static_cast<const void*>(&old) : &current, 16);
}

Expiry ReadExpiry(const Cookie& cookie, bool legacy) {
    LegacyExpiry old;
    Expiry current;
    std::memcpy(&old, reinterpret_cast<const std::byte*>(&cookie) + 40, 16);
    std::memcpy(&current, reinterpret_cast<const std::byte*>(&cookie) + 40, 16);
    return legacy ? Expiry{old.value, old.has} : current;
}

Cookie MakeCookie(std::string_view name, std::string_view value, std::string_view domain, std::string_view path) {
    Cookie cookie;
    cookie.name = Text(name);
    cookie.value = Text(value);
    cookie.domain = Text(domain);
    cookie.path = Text(path);
    cookie.session = true;
    return cookie;
}

void Put(const void* session, std::string_view name, std::string_view value, std::string_view domain, std::string_view path) {
    const auto cookie = MakeCookie(name, value, domain, path);
    SetCookie(session, &cookie);
}

std::string List(const CookieVector& cookies) {
    std::string text;
    for (const auto& cookie : cookies) text += Chars(cookie.name) + '=' + Chars(cookie.value) + '@' + Chars(cookie.domain) + Chars(cookie.path) + ' ';
    return text;
}

std::string All(const void* session) {
    return List(AllCookies(session));
}

template<typename Query>
std::string Header(Query query, const void* session, std::string_view address, bool narrow = false) {
    const Address url(address);
    const LegacySameSiteInfo sameSite{};
    const LegacyOptionalIdentifier none{};
    LegacyCookieRequestHeaderFieldValue value = query(session, &url.url, &sameSite, &url.url, &none, &none, false, false, false);
    Require(value.value.impl && !value.secureCookiesAccessed);
    Require(!value.value.impl->length || NKWebKit::WtfAbi::ViewOf(value.value.impl).is8Bit == narrow);
    if (query == HeaderValue) {
        alignas(8) std::array<std::byte, sizeof(LegacyCookieRequestHeaderFieldProxy)> memory{};
        auto* const proxy = reinterpret_cast<LegacyCookieRequestHeaderFieldProxy*>(memory.data());
        std::memcpy(memory.data() + 48, &url.url, sizeof(url.url));
        const auto same = HeaderValueOfProxy(session, proxy);
        Require(Chars(same.value) == Chars(value.value) && !same.secureCookiesAccessed);
    }
    return Chars(value.value);
}

bool Raw(const void* session, std::string_view address, CookieVector& cookies) {
    const Address url(address);
    const LegacySameSiteInfo sameSite{};
    const LegacyOptionalIdentifier none{};
    return RawCookies(session, &url.url, &sameSite, &url.url, &none, &none, false, false, &cookies);
}

void TestStoredForm() {
    static const char session{};
    for (const auto sdk : {Sdk300, Sdk400, Sdk550, Sdk800, Sdk900}) {
        ProgramSdkVersion::Set(sdk);
        const bool legacy = sdk <= Sdk550;
        auto cookie = MakeCookie("name", "", "Shop.Example", "/Path");
        cookie.session = false;
        cookie.secure = true;
        cookie.created = 5;
        cookie.comment = Text("comment");
        cookie.sameSite = 2;
        SetExpiry(cookie, FarFuture + 0.5, legacy);
        SetCookie(&session, &cookie);
        const unsigned char latin[] = {0xe9};
        cookie.name = _ZN3WTF10StringImpl6createEPKhj(latin, 1);
        cookie.value = String{};
        cookie.httpOnly = true;
        cookie.secure = false;
        cookie.session = true;
        SetCookie(&session, &cookie);

        const auto cookies = AllCookies(&session);
        Require(cookies.size == 2 && Chars(cookies[0].name) == "name" && Chars(cookies[0].domain) == "shop.example" && Chars(cookies[0].path) == "/Path");
        Require(NKWebKit::WtfAbi::ViewOf(cookies[0].name.impl).is8Bit == !legacy && !NKWebKit::WtfAbi::ViewOf(cookies[1].name.impl).is8Bit);
        Require(cookies[1].name.impl->length == 1 && NKWebKit::WtfAbi::CodeUnitAt(NKWebKit::WtfAbi::ViewOf(cookies[1].name.impl), 0) == 0xe9);
        for (const auto& stored : cookies) Require(stored.value.impl && !stored.value.impl->length && !stored.created && !stored.comment.impl && !stored.sameSite);
        const auto expiry = ReadExpiry(cookies[0], legacy);
        Require(expiry.has && expiry.value == FarFuture && !ReadExpiry(cookies[1], legacy).has);
        Require(cookies[0].secure && !cookies[0].httpOnly && !cookies[0].session && !cookies[1].secure && cookies[1].httpOnly && cookies[1].session);

        const Address url("https://shop.example/Path");
        DeleteAll(&session);
        Require(!AllCookies(&session).size);

        CookieVector batch;
        batch.append(MakeCookie("batch", "1", "shop.example", "/"));
        batch[0].session = false;
        SetExpiry(batch[0], FarFuture, legacy);
        batch.append(MakeCookie("gone", "1", "shop.example", "/"));
        batch[1].session = false;
        SetExpiry(batch[1], 1000, legacy);
        _ZN7WebCore21NetworkStorageSession10setCookiesERKN3WTF6VectorINS_6CookieELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEERKNS1_3URLESB_(&session, &batch, &url.url, &url.url);
        const auto found = _ZN7WebCore21NetworkStorageSession10getCookiesERKN3WTF3URLE(&session, &url.url);
        Require(found.size == 1 && Chars(found[0].name) == "batch");
        const auto foundExpiry = ReadExpiry(found[0], legacy);
        Require(foundExpiry.has && foundExpiry.value == FarFuture);
        DeleteAll(&session);

        const auto host = Text("shop.example");
        const auto forHost = _ZN7WebCore21NetworkStorageSession17domCookiesForHostERKN3WTF6StringE(&session, &host);
        Require(!forHost.buffer && !forHost.capacity && !forHost.size);
        Require(_ZNK7WebCore21NetworkStorageSession18cookieAcceptPolicyEv(&session) == 0);
    }
    ProgramSdkVersion::Set(Sdk300);
}

void FillFreedMemory() {
    constexpr std::size_t largestBlock = 2048;
    constexpr unsigned blocksPerSize = 8;
    std::vector<void*> blocks;
    for (std::size_t size = 16; size <= largestBlock; size += 16) {
        for (unsigned count = 0; count < blocksPerSize; ++count) {
            blocks.push_back(_ZN3WTF10fastMallocEm(size));
            std::memset(blocks.back(), 0xaa, size);
        }
    }
    for (void* block : blocks) _ZN3WTF8fastFreeEPv(block);
}

void TestSameSiteWidth() {
    static const char session{};
    constexpr std::size_t sameSiteOffset = 128;
    constexpr std::uint32_t none = 0;
    constexpr std::uint32_t strict = 2;
    const Address url("https://shop.example/");
    const auto strictCookie = [&](std::string_view name, std::uint32_t sdk) {
        auto cookie = MakeCookie(name, "1", "shop.example", "/");
        auto* const field = reinterpret_cast<std::byte*>(&cookie) + sameSiteOffset;
        std::memcpy(field, &strict, sizeof(strict));
        if (sdk >= Sdk900) std::memset(field + 1, 0xaa, sizeof(strict) - 1);
        return cookie;
    };
    const auto expect = [&](const CookieVector& cookies, std::uint32_t expected) {
        Require(cookies.size == 3);
        for (const auto& cookie : cookies) {
            std::uint32_t sameSite;
            std::memcpy(&sameSite, reinterpret_cast<const std::byte*>(&cookie) + sameSiteOffset, sizeof(sameSite));
            Require(sameSite == expected);
        }
    };
    for (const auto sdk : {Sdk300, Sdk550, Sdk800, Sdk900}) {
        ProgramSdkVersion::Set(sdk);
        CookieVector batch;
        for (const auto* name : {"a", "b", "c"}) {
            const auto cookie = strictCookie(name, sdk);
            SetCookie(&session, &cookie);
            batch.append(cookie);
        }
        FillFreedMemory();
        expect(AllCookies(&session), none);
        FillFreedMemory();
        CookieVector raw;
        Require(Raw(&session, "https://shop.example/", raw));
        expect(raw, none);
        DeleteAll(&session);
        _ZN7WebCore21NetworkStorageSession10setCookiesERKN3WTF6VectorINS_6CookieELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEERKNS1_3URLESB_(&session, &batch, &url.url, &url.url);
        FillFreedMemory();
        expect(_ZN7WebCore21NetworkStorageSession10getCookiesERKN3WTF3URLE(&session, &url.url), strict);
        DeleteAll(&session);
    }
    ProgramSdkVersion::Set(Sdk300);
}

void TestNullText() {
    static const char session{};
    for (const auto sdk : {Sdk300, Sdk550, Sdk800, Sdk900}) {
        ProgramSdkVersion::Set(sdk);
        for (const auto member : {&Cookie::name, &Cookie::value, &Cookie::domain, &Cookie::path}) {
            auto cookie = MakeCookie("n", "v", "x.example", "/");
            cookie.*member = String{};
            SetCookie(&session, &cookie);
            const auto stored = AllCookies(&session);
            Require(stored.size == 1 && (stored[0].*member).impl && !(stored[0].*member).impl->length);
            cookie.*member = Text("");
            SetCookie(&session, &cookie);
            Require(AllCookies(&session).size == 1);
            cookie.*member = String{};
            cookie.session = false;
            SetCookie(&session, &cookie);
            Require(!AllCookies(&session).size);
        }
        Put(&session, "", "v", "x.example", "/");
        Put(&session, "n", "v", "x.example", "/");
        const Address url("https://x.example/");
        const String nullName;
        DeleteByUrl(&session, &url.url, &nullName);
        Require(All(&session) == "n=v@x.example/ ");
        DeleteAll(&session);
    }
    ProgramSdkVersion::Set(Sdk300);
}

void TestReplacement() {
    static const char session{};
    static const char other{};
    Put(&session, "a", "1", "x.example", "/");
    Put(&session, "b", "1", "x.example", "/");
    Put(&other, "a", "other", "x.example", "/");
    Put(&session, "a", "2", "x.example", "/");
    Require(All(&session) == "b=1@x.example/ a=2@x.example/ ");
    Put(&session, "a", "3", "x.example", "/sub");
    Put(&session, "A", "4", "x.example", "/");
    Put(&session, "a", "5", "X.example", "/");
    Require(All(&session) == "b=1@x.example/ a=2@x.example/ a=3@x.example/sub A=4@x.example/ a=5@x.example/ ");

    auto expired = MakeCookie("a", "", "x.example", "/");
    expired.session = false;
    SetCookie(&session, &expired);
    Require(All(&session) == "b=1@x.example/ a=3@x.example/sub A=4@x.example/ a=5@x.example/ ");
    Put(&session, "a", "6", "x.example", "/");
    expired.path = Text("");
    SetExpiry(expired, -1, true);
    SetCookie(&session, &expired);
    Require(All(&session) == "b=1@x.example/ A=4@x.example/ a=5@x.example/ ");
    Require(All(&other) == "a=other@x.example/ ");

    auto old = MakeCookie("old", "1", "x.example", "/");
    old.session = false;
    SetExpiry(old, PastByWallClock, true);
    SetCookie(&session, &old);
    Require(AllCookies(&session).size == 4 && Header(HeaderValue, &session, "http://x.example/") == "b=1; A=4");
    const double uptime = _ZN3WTF13MonotonicTime3nowEv().m_value;
    SetExpiry(old, uptime * 999, true);
    SetCookie(&session, &old);
    Require(AllCookies(&session).size == 3);
    SetExpiry(old, (uptime + 100) * 1000, true);
    SetCookie(&session, &old);
    Require(AllCookies(&session).size == 4);
    DeleteAll(&session);
    const LegacyExpiry unset{false, FarFuture};
    std::memcpy(reinterpret_cast<std::byte*>(&old) + 40, &unset, sizeof(unset));
    SetCookie(&session, &old);
    Require(!AllCookies(&session).size);
    auto bare = MakeCookie("bare", "1", "x.example", "");
    SetCookie(&session, &bare);
    bare.path = String{};
    SetCookie(&session, &bare);
    Require(All(&session) == "bare=1@x.example ");
    DeleteAll(&session);
    DeleteAll(&other);
    Require(ThrowsInvalidArgument([] { SetCookie(&session, nullptr); }) && ThrowsInvalidArgument([] { AllCookies(nullptr); }));
}

void TestDeletionByUrl() {
    static const char session{};
    for (const auto* path : {"/", "/dir/page", "/dir"}) Put(&session, "n", "1", "x.example", path);
    Put(&session, "m", "1", "x.example", "/dir/page");
    const auto name = Text("n");
    const auto remove = [&](std::string_view address) {
        const Address url(address);
        DeleteByUrl(&session, &url.url, &name);
        return AllCookies(&session).size;
    };
    Require(remove("http://sub.x.example/dir/page") == 4 && remove("about:blank") == 4 && remove("not an address") == 4);
    Require(remove("http://x.example/dir/page?query#fragment") == 3);
    Require(All(&session) == "n=1@x.example/ n=1@x.example/dir m=1@x.example/dir/page ");
    Put(&session, "n", "2", "", "/");
    Require(remove("not an address") == 4 && remove("custom:/") == 3);
    Address dotted("https://x.example/dir");
    const auto withDot = Text(".https://x.example/dir");
    NKWebKit::WtfAbi::Release(dotted.url.impl);
    withDot.impl->refCount += 2;
    dotted.url.impl = withDot.impl;
    DeleteByUrl(&session, &dotted.url, &name);
    Require(All(&session) == "n=1@x.example/ m=1@x.example/dir/page ");
    const URL null{};
    DeleteByUrl(&session, &null, &name);
    Require(AllCookies(&session).size == 2);
    Require(ThrowsInvalidArgument([&] { DeleteByUrl(&session, nullptr, &name); }) && ThrowsInvalidArgument([&] { DeleteByUrl(&session, &null, nullptr); }));
    DeleteAll(&session);
}

struct Deletion {
    std::string_view storedDomain;
    std::string_view storedPath;
    std::string_view domain;
    std::string_view path;
    bool removes;
};

String WideText(std::string_view text) {
    const std::u16string units(text.begin(), text.end());
    return _ZN3WTF10StringImpl6createEPKDsj(units.data(), static_cast<unsigned>(units.size()));
}

void TestDeletionByCookie() {
    static const char session{};
    static constexpr Deletion deletions[] = {
        {"x.example", "/dir", "x.example", "/dir", true},
        {"x.example", "/dir", "x.example", "/Dir", false},
        {"x.example", "/dir", "y.example", "/dir", false},
        {"x.example", "/dir", "x.example", "", false},
        {"x.example", "/", "x.example", "", true},
        {"x.example", "", "x.example", "", false},
        {"x.example", "/", "X.Example", "/", true},
        {"X.example", "/", "X.example", "/", false},
        {".x.example", "/", ".x.example", "/", true},
        {"x.example", "/", ".x.example", "/", false},
        {"x.example", "/b", "x.example", "/a/../b", true},
        {"x.example", "/a/../b", "x.example", "/a/../b", false},
        {"x.example", "/a", "x.example", "/a?query", true},
        {"x.example", "/a", "x.example", "/a#fragment", true},
        {"x.example", "/a%20b", "x.example", "/a b", true},
        {"x.example", "/a b", "x.example", "/a b", false},
        {"x.example", "/dir", "x.example:81", "/dir", true},
        {"x.example", "/", "user:password@x.example", "/", true},
        {"10.0.0.1", "/", "10.1", "/", true},
        {"x", "/", "", "/x", true},
        {"x y.example", "/", "x y.example", "/", false},
    };
    for (const auto& deletion : deletions) {
        for (const bool secure : {false, true}) {
            for (const bool wide : {false, true}) {
                Put(&session, "a", "1", deletion.storedDomain, deletion.storedPath);
                Put(&session, "A", "2", deletion.storedDomain, deletion.storedPath);
                auto cookie = MakeCookie("a", "", deletion.domain, deletion.path);
                cookie.secure = secure;
                if (wide) {
                    cookie.name = WideText("a");
                    cookie.domain = WideText(deletion.domain);
                    cookie.path = WideText(deletion.path);
                }
                DeleteCookie(&session, &cookie);
                const auto left = AllCookies(&session);
                Require(left.size == (deletion.removes ? 1u : 2u) && Chars(left[left.size - 1].name) == "A");
                DeleteAll(&session);
            }
        }
    }
    Put(&session, "a", "1", "x.example", "/");
    auto cookie = MakeCookie("a", "", "x.example", "/");
    cookie.domain = String{};
    DeleteCookie(&session, &cookie);
    Require(AllCookies(&session).size == 1);
    cookie = MakeCookie("a", "", "x.example", "/");
    cookie.path = String{};
    DeleteCookie(&session, &cookie);
    Require(!AllCookies(&session).size);
}

void TestHeaderWidth() {
    static const char session{};
    const auto header = [&](bool narrow) { return Header(HeaderValue, &session, "http://x.example/dir", narrow); };
    Put(&session, "", "", "x.example", "/dir");
    Require(header(true) == "=");
    Put(&session, "", "v", "x.example", "/dir");
    Require(header(true) == "=v");
    Put(&session, "n", "", "x.example", "/");
    Require(header(true) == "=v; n=");
    Put(&session, "long", "", "x.example", "/");
    Require(header(false) == "=v; n=; long=");
    DeleteAll(&session);
    Put(&session, "", "vv", "x.example", "/");
    Require(header(false) == "=vv");
    DeleteAll(&session);
    Put(&session, "n", "v", "x.example", "/");
    Require(header(false) == "n=v");
    DeleteAll(&session);

    auto cookie = MakeCookie("", "", "x.example", "/");
    const auto store = [&](char16_t unit) {
        cookie.value = _ZN3WTF10StringImpl6createEPKDsj(&unit, 1);
        SetCookie(&session, &cookie);
    };
    store(0xff);
    Require(header(true) == "=\xff");
    store(0x100);
    Require(header(false).size() == 2);
    DeleteAll(&session);
}

void TestHeaderOfLaterPrograms(std::uint32_t sdk) {
    static const char session{};
    const bool followsProxy = sdk == Sdk900;
    const auto ask = [&](std::string_view address, bool includeSecure) {
        const Address url(address);
        constexpr std::size_t includeSecure613 = 120;
        constexpr std::size_t includeSecure616 = 128;
        alignas(8) std::array<std::byte, 136> memory{};
        std::memcpy(memory.data() + 48, &url.url, sizeof(url.url));
        memory[followsProxy ? includeSecure616 : includeSecure613] = std::byte{includeSecure};
        memory[followsProxy ? includeSecure613 : includeSecure616] = std::byte{!includeSecure};
        return HeaderValueOfProxy(&session, reinterpret_cast<const LegacyCookieRequestHeaderFieldProxy*>(memory.data()));
    };
    const auto expect = [&](std::string_view expected, bool narrow) {
        const auto value = ask("http://x.example/", false);
        Require(Chars(value.value) == expected && !value.secureCookiesAccessed);
        Require(NKWebKit::WtfAbi::ViewOf(value.value.impl).is8Bit == narrow);
    };
    ProgramSdkVersion::Set(sdk);
    expect("", true);
    Put(&session, "", "value", "x.example", "/");
    expect("value", true);
    Put(&session, "name", "", "x.example", "/");
    expect("value; name=", true);
    auto cookie = MakeCookie("", "", "x.example", "/");
    constexpr char16_t latin1[] = {0xe9, 0xe9};
    cookie.value = _ZN3WTF10StringImpl6createEPKDsj(latin1, 1);
    SetCookie(&session, &cookie);
    expect("name=; \xe9", true);
    cookie.value = _ZN3WTF10StringImpl6createEPKDsj(latin1, 2);
    SetCookie(&session, &cookie);
    expect("name=; \xe9\xe9", false);
    DeleteAll(&session);
    SetCookie(&session, &cookie);
    expect("\xe9\xe9", false);
    cookie.value = _ZN3WTF10StringImpl6createEPKDsj(latin1, 1);
    SetCookie(&session, &cookie);
    expect("\xe9", false);
    DeleteAll(&session);
    constexpr char16_t lastASCII[] = {'~', 0x7f};
    cookie.value = _ZN3WTF10StringImpl6createEPKDsj(lastASCII, 2);
    SetCookie(&session, &cookie);
    expect("~\x7f", true);
    DeleteAll(&session);

    Put(&session, "open", "1", "x.example", "/");
    cookie = MakeCookie("locked", "2", "x.example", "/");
    cookie.secure = true;
    SetCookie(&session, &cookie);
    cookie = MakeCookie("script", "3", "x.example", "/");
    cookie.httpOnly = true;
    SetCookie(&session, &cookie);
    for (const std::string_view address : {"http://x.example/", "https://x.example/"}) {
        for (const bool includeSecure : {false, true}) {
            const auto value = ask(address, includeSecure);
            const bool findsSecure = followsProxy ? includeSecure : address.starts_with("https");
            Require(Chars(value.value) == (findsSecure ? "open=1; locked=2; script=3" : "open=1; script=3"));
            Require(value.secureCookiesAccessed == (followsProxy && includeSecure));
        }
    }
    DeleteAll(&session);
    const auto nothing = ask("https://x.example/", true);
    Require(Chars(nothing.value).empty() && !nothing.secureCookiesAccessed);
    ProgramSdkVersion::Set(Sdk300);
}

void TestUnreadableProxyFlag() {
    static const char session{};
    constexpr std::size_t page = 4096;
    constexpr std::size_t urlOffset = 48;
    constexpr std::size_t urlEnd = 88;
#ifdef _WIN32
    auto* const pages = static_cast<std::byte*>(VirtualAlloc(nullptr, 2 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    DWORD previous = 0;
    Require(pages && VirtualProtect(pages + page, page, PAGE_NOACCESS, &previous));
#else
    Require(sysconf(_SC_PAGESIZE) == static_cast<long>(page));
    void* const mapped = mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* const pages = static_cast<std::byte*>(mapped);
    Require(!mprotect(pages + page, page, PROT_NONE));
#endif
    const Address url("http://x.example/");
    auto* const memory = pages + page - urlEnd;
    std::memcpy(memory + urlOffset, &url.url, sizeof(url.url));
    const auto* const proxy = reinterpret_cast<const LegacyCookieRequestHeaderFieldProxy*>(memory);
    Put(&session, "n", "v", "x.example", "/");
    ProgramSdkVersion::Set(Sdk800);
    Require(Chars(HeaderValueOfProxy(&session, proxy).value) == "n=v");
    ProgramSdkVersion::Set(Sdk900);
    Require(ThrowsInvalidArgument([&] { HeaderValueOfProxy(&session, proxy); }));
    ProgramSdkVersion::Set(Sdk300);
    DeleteAll(&session);
#ifdef _WIN32
    Require(VirtualFree(pages, 0, MEM_RELEASE));
#else
    Require(!munmap(pages, 2 * page));
#endif
}

void TestSearch() {
    static const char session{};
    Put(&session, "exact", "1", "www.shop.example", "/");
    Put(&session, "dot", "2", ".shop.example", "/");
    Put(&session, "plain", "3", "shop.example", "/");
    Put(&session, "deep", "4", ".www.shop.example", "/dir");
    Put(&session, "slash", "5", ".shop.example", "/dir/");
    Put(&session, "case", "6", ".Shop.example", "/");
    Put(&session, "foreign", "7", ".other.example", "/");
    Put(&session, "tail", "8", ".fakeshop.example", "/");
    Require(Header(HeaderValue, &session, "http://www.shop.example/") == "exact=1; dot=2");
    Require(Header(HeaderValue, &session, "http://WWW.shop.example/dir/page") == "slash=5; deep=4; exact=1; dot=2");
    Require(Header(HeaderValue, &session, "http://www.shop.example/dir") == "deep=4; exact=1; dot=2");
    Require(Header(HeaderValue, &session, "http://www.shop.example/directory") == "exact=1; dot=2");
    Require(Header(HeaderValue, &session, "http://shop.example/") == "dot=2; plain=3");
    Require(Header(HeaderValue, &session, "custom://WWW.shop.example") == "exact=1; dot=2");
    Require(Header(HeaderValue, &session, "http://nothing.example/").empty() && Header(CookiesForDOM, &session, "about:blank").empty());

    auto cookie = MakeCookie("script", "no", "www.shop.example", "/");
    cookie.httpOnly = true;
    SetCookie(&session, &cookie);
    cookie = MakeCookie("secure", "yes", "www.shop.example", "/");
    cookie.secure = true;
    SetCookie(&session, &cookie);
    Require(Header(HeaderValue, &session, "http://www.shop.example/") == "exact=1; dot=2; script=no");
    Require(Header(CookiesForDOM, &session, "http://www.shop.example/") == "exact=1; dot=2");
    Require(Header(HeaderValue, &session, "https://www.shop.example/") == "exact=1; dot=2; script=no; secure=yes");
    Require(Header(CookiesForDOM, &session, "https://www.shop.example/") == "exact=1; dot=2; secure=yes");

    CookieVector raw;
    raw.append(MakeCookie("before", "", "", ""));
    const auto before = raw[0].name;
    Require(!Raw(&session, "about:blank", raw) && raw.size == 1 && before.impl->refCount == 4);
    auto lasting = MakeCookie("lasting", "1", "www.shop.example", "/");
    lasting.session = false;
    SetExpiry(lasting, FarFuture, true);
    SetCookie(&session, &lasting);
    for (const auto sdk : {Sdk300, Sdk900}) {
        ProgramSdkVersion::Set(sdk);
        Require(Raw(&session, "http://www.shop.example/", raw) && raw.size == 5 && before.impl->refCount == 2);
        Require(Chars(raw[3].name) == "secure" && raw[3].secure && raw[2].httpOnly && !NKWebKit::WtfAbi::ViewOf(raw[0].name.impl).is8Bit);
        const auto expiry = ReadExpiry(raw[4], true);
        Require(expiry.has && expiry.value == FarFuture && !ReadExpiry(raw[0], true).has);
    }
    ProgramSdkVersion::Set(Sdk300);
    Require(Raw(&session, "http://nothing.example/", raw) && !raw.size);
    DeleteAll(&session);

    Put(&session, "local", "1", "localhost", "/");
    Put(&session, "suffix", "2", ".localhost", "/");
    Put(&session, "rooted", "6", ".localhost.", "/");
    Put(&session, "number", "3", "127.0.0.1", "/");
    Put(&session, "short", "4", ".0.0.1", "/");
    Put(&session, "dotted", "5", ".127.0.0.1", "/");
    Require(Header(HeaderValue, &session, "http://localhost/") == "local=1" && Header(HeaderValue, &session, "http://127.0.0.1/") == "number=3");
    DeleteAll(&session);

    Put(&session, "inner", "1", "b.shop.example", "/");
    Require(Header(HeaderValue, &session, "http://ab.shop.example/").empty() && Header(HeaderValue, &session, "http://a.b.shop.example/").empty());
    Require(Header(HeaderValue, &session, "http://b.shop.example/") == "inner=1");
    DeleteAll(&session);

    for (unsigned index = 0; index < 90; ++index) Put(&session, "c" + std::to_string(index), "v", "many.example", "/");
    Require(Raw(&session, "http://many.example/", raw) && raw.size == 81 && Chars(raw[80].name) == "c80");
    DeleteAll(&session);
}

void TestSessionLifetime() {
    alignas(8) std::array<std::byte, sizeof(LegacyNetworkStorageSession)> memory{};
    auto* const session = reinterpret_cast<LegacyNetworkStorageSession*>(memory.data());
    Put(session, "stale", "1", "x.example", "/");
    _ZN7WebCore21NetworkStorageSessionC1EN3PAL9SessionIDE(session, 1);
    Require(!AllCookies(session).size);
    Put(session, "kept", "1", "x.example", "/");
    Require(AllCookies(session).size == 1);
    _ZN7WebCore21NetworkStorageSessionD1Ev(session);
    _ZN7WebCore21NetworkStorageSessionC2EN3PAL9SessionIDE(session, 1);
    Require(!AllCookies(session).size);
    Put(session, "again", "1", "x.example", "/");
    _ZN7WebCore21NetworkStorageSessionD2Ev(session);
    Require(!AllCookies(session).size);
}

const void* providedSession;
unsigned destroyedProviders;

void* APS5_VABI ProvideSession(const StorageSessionProvider*) {
    return const_cast<void*>(providedSession);
}

void APS5_VABI DestroyProvider(StorageSessionProvider*) {
    std::abort();
}

void APS5_VABI DeleteProvider(StorageSessionProvider* provider) {
    Require(provider->refCount == 1);
    ++destroyedProviders;
}

constexpr StorageSessionProvider::Vtable ProviderVtable{ProvideSession, DestroyProvider, DeleteProvider};

void TestCookieJar() {
    static const char session{};
    const Address url("http://x.example/");
    const LegacySameSiteInfo sameSite{};
    const LegacyOptionalIdentifier none{};
    const auto name = Text("a");
    const auto cookie = MakeCookie("a", "1", "x.example", "/");
    constexpr auto headerValue = _ZNK7WebCore9CookieJar29cookieRequestHeaderFieldValueERKN3WTF3URLERKNS_12SameSiteInfoES4_NS1_8OptionalINS1_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS8_INS9_INS_18PageIdentifierTypeEEEEENS_20IncludeSecureCookiesE;
    constexpr auto cookiesEnabled = _ZNK7WebCore9CookieJar14cookiesEnabledERKNS_8DocumentE;
    constexpr auto setRawCookie = _ZN7WebCore9CookieJar12setRawCookieERKNS_8DocumentERKNS_6CookieE;
    constexpr auto deleteCookie = _ZN7WebCore9CookieJar12deleteCookieERKNS_8DocumentERKN3WTF3URLERKNS4_6StringE;

    StorageSessionProvider provider{&ProviderVtable, 2};
    StorageSessionProvider* moved = &provider;
    LegacyCookieJar* jar = nullptr;
    Require(_ZN7WebCore9CookieJar6createEON3WTF3RefINS_22StorageSessionProviderENS1_13DumbPtrTraitsIS3_EEEE(&jar, &moved) == &jar);
    Require(jar && !moved && jar->refCount == 1 && jar->storageSessionProvider == &provider && provider.refCount == 2);

    void* const* const slots = *reinterpret_cast<void* const* const*>(jar);
    Require(!slots[-1] && !slots[-2]);
    const auto slot = [&]<typename Function>(unsigned index, Function*) { return reinterpret_cast<Function*>(slots[index]); };
    for (const bool throughVtable : {false, true}) {
        const auto enabled = throughVtable ? slot(2, cookiesEnabled) : cookiesEnabled;
        const auto header = throughVtable ? slot(3, headerValue) : headerValue;
        const auto set = throughVtable ? slot(5, setRawCookie) : setRawCookie;
        const auto remove = throughVtable ? slot(6, deleteCookie) : deleteCookie;
        providedSession = &session;
        Require(enabled(jar, nullptr));
        set(jar, nullptr, &cookie);
        Require(All(&session) == "a=1@x.example/ ");
        Require(Chars(header(jar, &url.url, &sameSite, &url.url, &none, &none, false).value) == "a=1");
        remove(jar, nullptr, &url.url, &name);
        Require(!AllCookies(&session).size);
        providedSession = nullptr;
        Require(!enabled(jar, nullptr));
        set(jar, nullptr, &cookie);
        remove(jar, nullptr, &url.url, &name);
        Require(!header(jar, &url.url, &sameSite, &url.url, &none, &none, false).value.impl);
    }
    slot(7, _ZN7WebCore9CookieJar10clearCacheEv)();
    slot(8, _ZN7WebCore9CookieJar17clearCacheForHostERKN3WTF6StringE)();
    const auto destroy = slot(9, _ZN7WebCore9CookieJarD1Ev);
    slot(10, _ZN7WebCore9CookieJarD0Ev)(jar);
    Require(provider.refCount == 1 && !destroyedProviders);

    alignas(8) std::array<std::byte, 24> memory{};
    auto* const local = reinterpret_cast<LegacyCookieJar*>(memory.data());
    for (const auto construct : {_ZN7WebCore9CookieJarC1EON3WTF3RefINS_22StorageSessionProviderENS1_13DumbPtrTraitsIS3_EEEE, _ZN7WebCore9CookieJarC2EON3WTF3RefINS_22StorageSessionProviderENS1_13DumbPtrTraitsIS3_EEEE}) {
        moved = &provider;
        construct(local, &moved);
        Require(!moved && local->refCount == 1);
        Require(*reinterpret_cast<void* const* const*>(local) == slots);
        provider.refCount = 2;
        destroy(local);
        Require(provider.refCount == 1 && !local->storageSessionProvider);
        moved = &provider;
        construct(local, &moved);
        _ZN7WebCore9CookieJarD2Ev(local);
    }
    Require(destroyedProviders == 2);
    moved = nullptr;
    Require(ThrowsInvalidArgument([&] { _ZN7WebCore9CookieJar6createEON3WTF3RefINS_22StorageSessionProviderENS1_13DumbPtrTraitsIS3_EEEE(&jar, &moved); }));
    Require(ThrowsInvalidArgument([&] { cookiesEnabled(nullptr, nullptr); }));
}

}  // namespace

int main() {
    ProgramSdkVersion::Set(Sdk300);
    TestStoredForm();
    TestSameSiteWidth();
    TestNullText();
    TestReplacement();
    TestDeletionByUrl();
    TestDeletionByCookie();
    TestHeaderWidth();
    for (const auto sdk : {Sdk800, Sdk900}) TestHeaderOfLaterPrograms(sdk);
    TestUnreadableProxyFlag();
    TestSearch();
    TestSessionLifetime();
    TestCookieJar();
    std::puts("session cookie store: ok");
    return 0;
}
