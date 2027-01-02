#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "ProgramSdkVersion.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using NKWebKit::WebCoreAbi::Cookie;
using NKWebKit::WebCoreAbi::LegacyOptionalIdentifier;
using NKWebKit::WebCoreAbi::LegacySameSiteInfo;
using NKWebKit::WebCoreAbi::LegacyVaryingRequestHeader;
using NKWebKit::WebCoreAbi::ResourceResponseBase;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::StringVector;
using NKWebKit::WtfAbi::URL;
using NKWebKit::WtfAbi::Vector;

constexpr std::uint32_t Sdk300 = 0x03000000;
constexpr std::uint32_t Sdk400 = 0x04000000;
constexpr std::uint32_t Sdk550 = 0x05500000;
constexpr std::uint32_t Sdk800 = 0x08000000;
constexpr std::uint32_t Sdk900 = 0x09000000;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "script cookies: check failed at line %d\n", line);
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

constexpr auto Construct = _ZN7WebCore21NetworkStorageSessionC1EN3PAL9SessionIDE;
constexpr auto Destroy = _ZN7WebCore21NetworkStorageSessionD1Ev;
constexpr auto SetFromScript = _ZNK7WebCore21NetworkStorageSession17setCookiesFromDOMERKN3WTF3URLERKNS_12SameSiteInfoES4_NS1_8OptionalINS1_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS8_INS9_INS_18PageIdentifierTypeEEEEENS_12ShouldAskITPERKNS1_6StringENS_35ShouldRelaxThirdPartyCookieBlockingE;
constexpr auto SetCookie = _ZN7WebCore21NetworkStorageSession9setCookieERKNS_6CookieE;
constexpr auto AllCookies = _ZN7WebCore21NetworkStorageSession13getAllCookiesEv;
constexpr auto DeleteAll = _ZN7WebCore21NetworkStorageSession16deleteAllCookiesEv;
constexpr auto Hostnames = _ZN7WebCore21NetworkStorageSession23getHostnamesWithCookiesERN3WTF7HashSetINS1_6StringENS1_11DefaultHashIS3_EENS1_10HashTraitsIS3_EEEE;
constexpr auto DeleteFor = _ZN7WebCore21NetworkStorageSession25deleteCookiesForHostnamesERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE;
constexpr auto DeleteForWith = _ZN7WebCore21NetworkStorageSession25deleteCookiesForHostnamesERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEENS_22IncludeHttpOnlyCookiesE;
constexpr auto SetAgeCap = _ZN7WebCore21NetworkStorageSession29setAgeCapForClientSideCookiesEN3WTF8OptionalINS1_7SecondsEEE;
constexpr auto CommitCrossSiteLoad = _ZN7WebCore21NetworkStorageSession59didCommitCrossSiteLoadWithDataTransferFromPrevalentResourceERKNS_17RegistrableDomainEN3WTF16ObjectIdentifierINS_18PageIdentifierTypeEEE;
constexpr auto CollectVarying = _ZN7WebCore28collectVaryingRequestHeadersEPNS_21NetworkStorageSessionERKNS_15ResourceRequestERKNS_16ResourceResponseE;
constexpr auto VerifyVarying = _ZN7WebCore27verifyVaryingRequestHeadersEPNS_21NetworkStorageSessionERKN3WTF6VectorISt4pairINS2_6StringES5_ELm0ENS2_15CrashOnOverflowELm16ENS2_10FastMallocEEERKNS_15ResourceRequestE;

constexpr std::string_view Page = "https://www.a.example/dir/page";

String Text(std::string_view text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

String Wide(std::u16string_view units) {
    return _ZN3WTF10StringImpl6createEPKDsj(units.data(), static_cast<unsigned>(units.size()));
}

std::string Chars(const String& string) {
    if (!string.impl) return "(null)";
    std::string text;
    const auto view = NKWebKit::WtfAbi::ViewOf(string.impl);
    for (unsigned index = 0; index < view.length; ++index) {
        const char16_t unit = NKWebKit::WtfAbi::CodeUnitAt(view, index);
        text.push_back(unit > 0xff ? '?' : static_cast<char>(unit));
    }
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

struct Session {
    alignas(16) std::byte memory[200]{};

    Session() {
        Construct(memory, 1);
    }
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    ~Session() {
        Destroy(memory);
    }
    void Write(const String& line, std::string_view address = Page, std::string_view firstParty = Page, LegacyOptionalIdentifier page = {}) const {
        const Address url(address);
        const Address first(firstParty);
        const LegacySameSiteInfo sameSite{};
        const LegacyOptionalIdentifier frame{};
        SetFromScript(memory, &first.url, &sameSite, &url.url, &frame, &page, 1, &line, 0);
    }
    void Write(std::string_view line, std::string_view address = Page) const {
        Write(Text(line), address);
    }
    std::string List() const {
        std::string text;
        for (const auto& cookie : AllCookies(memory)) {
            text += Chars(cookie.name) + '=' + Chars(cookie.value) + '@' + Chars(cookie.domain) + Chars(cookie.path);
            if (cookie.httpOnly) text += " httponly";
            if (cookie.secure) text += " secure";
            if (cookie.session) text += " session";
            text += ';';
        }
        return text;
    }
    std::optional<double> Expiry() const {
        const auto cookies = AllCookies(memory);
        Require(cookies.size == 1);
        bool has = false;
        double value = 0;
        std::memcpy(&has, reinterpret_cast<const std::byte*>(cookies.buffer) + 40, sizeof(has));
        std::memcpy(&value, reinterpret_cast<const std::byte*>(cookies.buffer) + 48, sizeof(value));
        return has ? std::optional(value) : std::nullopt;
    }
};

double Now() {
    using namespace std::chrono;
    return static_cast<double>(duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
}

std::string Written(std::string_view line, std::string_view address = Page) {
    const Session session;
    session.Write(line, address);
    return session.List();
}

void TestNamesAndValues() {
    Require(Written("a=1") == "a=1@www.a.example/dir session;");
    Require(Written(" a = 1 ") == "a=1@www.a.example/dir session;");
    Require(Written("\ta\v=\f v w \r\n") == "a=v w@www.a.example/dir session;");
    Require(Written("a=b=c") == "a=b=c@www.a.example/dir session;");
    Require(Written("a") == "=a@www.a.example/dir session;");
    Require(Written("=a") == "=a@www.a.example/dir session;");
    Require(Written("a=") == "a=@www.a.example/dir session;");
    Require(Written("a=\"x;y\"") == "a=\"x@www.a.example/dir session;");
    Require(Written("\xa0" "a=\xa0") == "\xa0" "a=\xa0@www.a.example/dir session;");
    Require(Written(";") == "=@www.a.example/dir session;");
    Require(Written("secure") == "=secure@www.a.example/dir secure session;");
    Require(Written("path=/x") == "path=/x@www.a.example/x session;");
    const Session session;
    session.Write(Wide(u"\u2003a\u3000=\u20031\u4e2d\u1680"));
    Require(session.List() == "a=1?@www.a.example/dir session;");
}

void TestDomains() {
    struct Case { std::string_view attribute, stored; };
    static constexpr Case cases[] = {
        {"domain=a.example", ".a.example"}, {"Domain=.a.example", ".a.example"}, {" DOMAIN = A.Example ", ".a.example"}, {"domain=www.a.example", ".www.a.example"},
        {"domain=", "www.a.example"}, {"domain", "www.a.example"}, {"domain=a.example;domain=", ".a.example"}, {"domain=b.example;domain=a.example", ".a.example"},
        {"domain=b.example", ""}, {"domain=sub.www.a.example", ""}, {"domain=xample", ""}, {"domain=a.example.", ""}, {"domain=..a.example", ""}, {"domain=.", ""},
        {"domain=example", ""}, {"domain=.example", ".example"}, {"domain=a.example;domain=b.example", ""}, {"domain=0.0.1", ""}, {"domain=a.example=b", ""}
    };
    for (const auto& test : cases) {
        const auto written = Written("n=v;" + std::string(test.attribute));
        Require(written == (test.stored.empty() ? "" : "n=v@" + std::string(test.stored) + "/dir session;"));
    }
    Require(Written("a=1", "https://WWW.A.example/") == "a=1@www.a.example/ session;");
    Require(Written("a=1", "foo://HOST.Example/x/y") == "a=1@host.example/x session;");
    Require(Written("a=1;domain=10.0.0.1", "http://10.0.0.1/") == "a=1@10.0.0.1/ session;");
    Require(Written("a=1;domain=0.0.1", "http://10.0.0.1/") == "a=1@.0.0.1/ session;");
    Require(Written("a=1;domain=localhost", "http://localhost/") == "a=1@localhost/ session;");
    Require(Written("a=1;domain=co.uk", "http://news.co.uk/").empty());
    Require(Written("a=1;domain=news.co.uk", "http://news.co.uk/") == "a=1@.news.co.uk/ session;");
    Require(Written("a=1", "http://co.uk/").empty());
}

void TestPaths() {
    struct Case { std::string_view attribute, stored; };
    static constexpr Case cases[] = {{"path=/", "/"}, {"PATH = /dir/ ", "/dir/"}, {"path=/other", "/other"}, {"path=/x=y", "/x=y"}, {"path=dir", "/dir"}, {"path=", "/dir"}, {"path", "/dir"}, {"path=/x;path=y", "/x"}, {"path=/x;path=/y", "/y"}};
    for (const auto& test : cases) Require(Written("n=v; " + std::string(test.attribute)) == "n=v@www.a.example" + std::string(test.stored) + " session;");
    Require(Written("n=v", "http://a.example") == "n=v@a.example/ session;");
    Require(Written("n=v", "http://a.example/x/y/z?q=/1") == "n=v@a.example/x/y session;");
}

void TestLifetimes() {
    struct Case { std::string_view attributes; double seconds; };
    static constexpr Case relative[] = {{"max-age=1000", 1000}, {"Max-Age = +2000 ", 2000}, {"max-age=3000abc", 3000}, {"max-age=4000.9", 4000}, {"max-age=000000000000000000000000005000", 5000},
        {"max-age=-1000", -1000}, {"max-age=1000;expires=Wed, 09 Jun 2100 10:18:14 GMT", 1000}, {"expires=Wed, 09 Jun 2100 10:18:14 GMT;max-age=1000", 1000}, {"max-age=1000;max-age=2000", 2000}, {"max-age=1000;max-age=x", 1000}};
    for (const auto& test : relative) {
        const Session session;
        const double before = Now();
        session.Write("n=v;" + std::string(test.attributes));
        const double after = Now();
        const auto expiry = session.Expiry();
        Require(expiry && *expiry >= before + test.seconds * 1000 && *expiry <= after + 1 + test.seconds * 1000);
        Require(session.List() == "n=v@www.a.example/dir;");
    }
    struct Date { std::string_view attributes; double milliseconds; };
    static constexpr Date dates[] = {{"expires=Wed, 09 Jun 2100 10:18:14 GMT", 4116219494000}, {"EXPIRES = Fri, 31-Dec-2099 23:59:59 GMT ", 4102444799000}, {"expires=Sun, 06 Nov 1994 08:49:37 GMT", 784111777000},
        {"max-age=x;expires=Wed, 09 Jun 2100 10:18:14 GMT", 4116219494000}, {"expires=Wed, 09 Jun 2100 10:18:14 GMT;expires=no", 4116219494000}};
    for (const auto& test : dates) {
        const Session session;
        session.Write("n=v;" + std::string(test.attributes));
        Require(session.Expiry() == test.milliseconds && session.List() == "n=v@www.a.example/dir;");
    }
    for (const std::string_view none : {"max-age", "max-age=", "max-age=x", "max-age=+", "max-age=-", "max-age=+-5", "max-age=--5", "max-age=- 5", "max-age=\"5\"", "max-age=9223372036854775808", "max-age=-9223372036854775809", "max-agex=5", "expires", "expires=", "expires=never"}) {
        const Session session;
        session.Write("n=v;" + std::string(none));
        Require(!session.Expiry() && session.List() == "n=v@www.a.example/dir session;");
    }
    const Session session;
    session.Write("n=v");
    session.Write("m=v;max-age=1000");
    session.Write("n=w;max-age=-99999999999999");
    session.Write("m=w;expires=Thu, 01 Jan 1970 00:00:00 GMT");
    Require(session.List().empty());
}

void TestRefused() {
    const Session session;
    session.Write("a=1;httponly");
    session.Write("a=1; HttpOnly=no");
    session.Write("httponly");
    session.Write("");
    session.Write(String{});
    session.Write("a=1", "");
    session.Write("a=1", "nonsense");
    Require(session.List().empty());
    session.Write("a=1", "about:blank");
    Require(session.List() == "a=1@/ session;");
    DeleteAll(session.memory);

    Cookie hidden;
    hidden.name = Text("a");
    hidden.value = Text("server");
    hidden.domain = Text(".a.example");
    hidden.path = Text("/");
    hidden.httpOnly = true;
    hidden.session = true;
    SetCookie(session.memory, &hidden);
    session.Write("a=script;domain=a.example;path=/");
    session.Write("a=script;domain=a.example;path=/;max-age=-99999999999999");
    Require(session.List() == "a=server@.a.example/ httponly session;");
    session.Write("A=1;domain=a.example;path=/");
    session.Write("a=2;domain=a.example;path=/x");
    session.Write("a=3;path=/");
    Require(session.List() == "a=server@.a.example/ httponly session;A=1@.a.example/ session;a=2@.a.example/x session;a=3@www.a.example/ session;");

    constexpr std::size_t longestLine = 4999;
    Require(Written("a=" + std::string(longestLine - 2, 'v')) == "a=" + std::string(longestLine - 2, 'v') + "@www.a.example/dir session;");
    Require(Written("a=" + std::string(longestLine - 1, 'v')).empty());

    const Address url(Page);
    const LegacySameSiteInfo sameSite{};
    const LegacyOptionalIdentifier none{};
    const auto line = Text("a=1");
    const unsigned references = line.impl->refCount;
    Require(ThrowsInvalidArgument([&] { SetFromScript(nullptr, &url.url, &sameSite, &url.url, &none, &none, 1, &line, 0); }));
    Require(ThrowsInvalidArgument([&] { SetFromScript(session.memory, nullptr, &sameSite, &url.url, &none, &none, 1, &line, 0); }));
    Require(ThrowsInvalidArgument([&] { SetFromScript(session.memory, &url.url, &sameSite, nullptr, &none, &none, 1, &line, 0); }));
    Require(ThrowsInvalidArgument([&] { SetFromScript(session.memory, &url.url, &sameSite, &url.url, &none, nullptr, 1, &line, 0); }));
    Require(ThrowsInvalidArgument([&] { SetFromScript(session.memory, &url.url, &sameSite, &url.url, &none, &none, 1, nullptr, 0); }));
    Require(line.impl->refCount == references);
}

void TestAgeCap() {
    constexpr double cap = 7000;
    const auto lifetime = [](const Session& session, std::string_view attributes, std::string_view firstParty, LegacyOptionalIdentifier page) {
        DeleteAll(session.memory);
        const double before = Now();
        session.Write(Text("n=v;" + std::string(attributes)), Page, firstParty, page);
        const auto expiry = session.Expiry();
        Require(expiry.has_value());
        return std::round((*expiry - before) / 100000) * 100;
    };
    Session session;
    const auto domain = Text("a.example");
    const auto nullOrigin = Text("nullOrigin");
    CommitCrossSiteLoad(session.memory, &domain, 5);
    CommitCrossSiteLoad(session.memory, &nullOrigin, 6);
    const LegacyOptionalIdentifier page{true, 5};
    Require(lifetime(session, "max-age=50000", Page, page) == 50000);
    const NKWebKit::NetworkAbi::LegacyOptionalSeconds seconds{true, cap};
    SetAgeCap(session.memory, &seconds);
    Require(lifetime(session, "max-age=50000", Page, page) == cap / 7);
    Require(lifetime(session, "max-age=50000", "https://other.a.example/", page) == cap / 7);
    Require(lifetime(session, "max-age=50000", "https://b.example/", page) == cap);
    Require(lifetime(session, "max-age=50000", Page, {}) == cap);
    Require(lifetime(session, "max-age=50000", Page, {true, 7}) == cap);
    Require(lifetime(session, "max-age=50000", "about:blank", {true, 6}) == cap / 7);
    Require(lifetime(session, "max-age=50000", Page, {true, 6}) == cap);
    Require(lifetime(session, "expires=Wed, 09 Jun 2100 10:18:14 GMT", Page, {}) == cap);
    Require(lifetime(session, "max-age=500", Page, page) == 500);
    Require(lifetime(session, "max-age=5000", Page, {}) == 5000);
    DeleteAll(session.memory);
    session.Write("n=v");
    Require(!session.Expiry());
}

using StringSet = NKWebKit::NetworkAbi::LegacyNetworkStorageSession::Domains;

std::string Contents(const StringSet& set) {
    std::vector<std::string> texts;
    set.ForEach([&](const auto& entry) { texts.push_back(Chars(entry.key)); });
    std::sort(texts.begin(), texts.end());
    std::string text;
    for (const auto& entry : texts) text += entry + ';';
    return text;
}

StringVector Names(std::initializer_list<const char*> names) {
    StringVector vector;
    vector.buffer = static_cast<String*>(_ZN3WTF10fastMallocEm(names.size() * sizeof(String)));
    vector.capacity = static_cast<unsigned>(names.size());
    for (const char* name : names) std::construct_at(vector.buffer + vector.size++, name ? Text(name) : String{});
    return vector;
}

void TestHostnames() {
    const Session session;
    StringSet set;
    const auto earlier = Text("earlier");
    set.Add(earlier.impl);
    Require(earlier.impl->refCount == 4);
    Hostnames(session.memory, &set);
    Require(Contents(set).empty() && earlier.impl->refCount == 2);
    session.Write("a=1");
    session.Write("b=1");
    session.Write("c=1;domain=a.example");
    session.Write("d=1", "http://localhost/");
    Hostnames(session.memory, &set);
    Require(Contents(set) == ".a.example;localhost;www.a.example;");
    set.ForEach([](const auto& entry) { Require(entry.key.impl->refCount == 2 && !NKWebKit::WtfAbi::ViewOf(entry.key.impl).is8Bit); });
    Require(ThrowsInvalidArgument([&] { Hostnames(session.memory, nullptr); }));
    Require(ThrowsInvalidArgument([&] { Hostnames(nullptr, &set); }));
    Require(Contents(set) == ".a.example;localhost;www.a.example;");
}

void TestDeletions() {
    const Session session;
    const auto fill = [&] {
        DeleteAll(session.memory);
        for (const std::string_view host : {".a.example", "a.example", "A.example", "b.example", ""}) {
            for (const bool httpOnly : {false, true}) {
                Cookie cookie;
                cookie.name = Text(httpOnly ? "h" : "n");
                cookie.domain = Text(host);
                cookie.path = Text("/");
                cookie.httpOnly = httpOnly;
                cookie.session = true;
                SetCookie(session.memory, &cookie);
            }
        }
    };
    const auto left = [&] {
        std::string text;
        for (const auto& cookie : AllCookies(session.memory)) text += Chars(cookie.name) + '@' + Chars(cookie.domain) + ' ';
        return text;
    };
    fill();
    const auto one = Names({"a.example"});
    DeleteFor(session.memory, &one);
    Require(left() == "n@.a.example h@.a.example n@a.example h@a.example n@b.example h@b.example n@ h@ ");
    Require(one.buffer[0].impl->refCount == 2);
    fill();
    const auto many = Names({"b.example", ".a.example", "absent", nullptr});
    DeleteForWith(session.memory, &many, 1);
    Require(left() == "n@a.example h@a.example n@a.example h@a.example ");
    fill();
    DeleteForWith(session.memory, &many, 0);
    Require(left() == "h@.a.example n@a.example h@a.example n@a.example h@a.example h@b.example h@ ");
    const StringVector none;
    DeleteFor(session.memory, &none);
    DeleteForWith(session.memory, &none, 1);
    Require(left() == "h@.a.example n@a.example h@a.example n@a.example h@a.example h@b.example h@ ");
    Require(ThrowsInvalidArgument([&] { DeleteFor(session.memory, nullptr); }));
    Require(ThrowsInvalidArgument([&] { DeleteFor(nullptr, &none); }));
    Require(ThrowsInvalidArgument([&] { DeleteForWith(session.memory, nullptr, 1); }));
}

struct Request {
    alignas(8) std::byte memory[192]{};
    std::size_t headers;
    std::size_t flags;

    Request(std::string_view address, bool later) : headers(later ? 96 : 112), flags(later ? 184 : 180) {
        const URL base{};
        const auto text = Text(address);
        for (const std::size_t offset : {std::size_t{0}, std::size_t{48}}) _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(reinterpret_cast<URL*>(memory + offset), &base, &text, nullptr);
    }
    Request(const Request&) = delete;
    Request& operator=(const Request&) = delete;
    ~Request() {
        for (const std::size_t offset : {std::size_t{0}, std::size_t{48}}) NKWebKit::WtfAbi::Release(*reinterpret_cast<StringImpl**>(memory + offset));
        std::destroy_at(Headers());
    }
    NKWebKit::HttpAbi::HTTPHeaderMap* Headers() {
        return reinterpret_cast<NKWebKit::HttpAbi::HTTPHeaderMap*>(memory + headers);
    }
    void Set(std::string_view name, std::string_view value) {
        _ZN7WebCore13HTTPHeaderMap3setERKN3WTF6StringES4_(Headers(), Text(name), Text(value));
    }
};

std::string Varying(const void* session, Request& request, std::optional<std::string_view> vary) {
    alignas(8) std::byte memory[512]{};
    auto* const response = reinterpret_cast<ResourceResponseBase*>(memory);
    if (vary) _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(response, NKWebKit::HttpAbi::HTTPHeaderName::Vary, Text(*vary));
    std::string text;
    {
        const Vector<LegacyVaryingRequestHeader> headers = CollectVarying(session, request.memory, response);
        for (const auto& header : headers) text += '[' + Chars(header.name) + '=' + Chars(header.value) + ']';
    }
    std::destroy_at(&response->httpHeaderFields);
    return text;
}

void TestVaryingHeaders(bool later) {
    const Session session;
    const auto store = [&](std::string_view name, bool secure, bool httpOnly) {
        Cookie cookie;
        cookie.name = Text(name);
        cookie.value = Text("1");
        cookie.domain = Text("www.a.example");
        cookie.path = Text("/");
        cookie.secure = secure;
        cookie.httpOnly = httpOnly;
        cookie.session = true;
        SetCookie(session.memory, &cookie);
    };
    store("plain", false, false);
    store("hidden", false, true);
    store("safe", true, false);
    Request secure(Page, later);
    secure.Set("Accept", "text/html");
    secure.Set("Cookie", "own=1");
    Require(Varying(session.memory, secure, "Cookie, Accept,X-Missing") == "[Cookie=plain=1; hidden=1; safe=1][Accept=text/html][X-Missing=(null)]");
    Require(secure.memory[secure.flags] != std::byte{0});
    Require(Varying(session.memory, secure, "cookie") == "[cookie=own=1]");
    Require(Varying(session.memory, secure, "").empty());
    Require(Varying(session.memory, secure, std::nullopt).empty());
    Require(Varying(nullptr, secure, "Cookie, Accept").empty());
    Request plain("http://www.a.example/", later);
    Require(Varying(session.memory, plain, " Cookie ") == "[Cookie=plain=1; hidden=1]");
    Request other("https://b.example/", later);
    Require(Varying(session.memory, other, "Cookie") == "[Cookie=]");
}

struct Varied {
    std::string_view name;
    std::optional<std::string_view> value;
};

bool Verifies(const void* session, Request& request, std::initializer_list<Varied> list) {
    Vector<LegacyVaryingRequestHeader> headers(static_cast<unsigned>(list.size()));
    for (const auto& entry : list) headers.append({Text(entry.name), entry.value ? Text(*entry.value) : String()});
    return VerifyVarying(session, &headers, request.memory);
}

void TestVerification(bool later) {
    const Session session;
    const auto store = [&](std::string_view name) {
        Cookie cookie;
        cookie.name = Text(name);
        cookie.value = Text("1");
        cookie.domain = Text("www.a.example");
        cookie.path = Text("/");
        cookie.secure = true;
        cookie.session = true;
        SetCookie(session.memory, &cookie);
    };
    store("safe");
    Request secure(Page, later);
    secure.Set("Accept", "text/html");
    secure.Set("Cookie", "own=1");
    Require(Verifies(session.memory, secure, {}));
    Require(Verifies(session.memory, secure, {{"Accept", "text/html"}, {"Cookie", "safe=1"}, {"X-Missing", std::nullopt}, {"cookie", "own=1"}}));
    Require(secure.memory[secure.flags] != std::byte{0});
    Require(!Verifies(session.memory, secure, {{"Accept", "text/html"}, {"Cookie", "own=1"}}));
    Require(!Verifies(session.memory, secure, {{"Accept", "text/HTML"}}));
    Require(!Verifies(session.memory, secure, {{"X-Missing", ""}}));
    Require(!Verifies(session.memory, secure, {{"*", std::nullopt}}));
    Require(!Verifies(session.memory, secure, {{"Accept", "text/html"}, {"*", std::nullopt}}));
    store("second");
    Require(!Verifies(session.memory, secure, {{"Cookie", "safe=1"}}));
    Require(Verifies(session.memory, secure, {{"Cookie", "safe=1; second=1"}}));
    Request plain("http://www.a.example/", later);
    Require(Verifies(session.memory, plain, {{"Cookie", ""}}));
    Require(!Verifies(session.memory, plain, {{"Cookie", std::nullopt}}));
    Require(!Verifies(nullptr, secure, {}));
    Require(!Verifies(nullptr, secure, {{"Accept", "text/html"}}));
    Require(ThrowsInvalidArgument([&] { VerifyVarying(session.memory, nullptr, secure.memory); }));
    const Vector<LegacyVaryingRequestHeader> none;
    Require(ThrowsInvalidArgument([&] { VerifyVarying(session.memory, &none, nullptr); }));
}

void TestWritingThreads() {
    constexpr int threadCount = 4;
    constexpr int cookiesPerThread = 50;
    const Session session;
    std::vector<std::thread> threads;
    for (int thread = 0; thread < threadCount; ++thread) {
        threads.emplace_back([&session, thread] {
            for (int index = 0; index < cookiesPerThread; ++index) {
                session.Write("t" + std::to_string(thread) + '_' + std::to_string(index) + "=1");
                StringSet hosts;
                Hostnames(session.memory, &hosts);
                Require(Contents(hosts) == "www.a.example;");
            }
        });
    }
    for (auto& thread : threads) thread.join();
    Require(AllCookies(session.memory).size == threadCount * cookiesPerThread);
}

}  // namespace

int main() {
    for (const auto sdk : {Sdk300, Sdk400, Sdk550}) {
        ProgramSdkVersion::Set(sdk);
        TestNamesAndValues();
        TestDomains();
        TestPaths();
        TestLifetimes();
        TestRefused();
        TestAgeCap();
        TestHostnames();
        TestWritingThreads();
    }
    for (const auto sdk : {Sdk300, Sdk400, Sdk550, Sdk800, Sdk900}) {
        ProgramSdkVersion::Set(sdk);
        TestVaryingHeaders(sdk == Sdk900);
        TestVerification(sdk == Sdk900);
        if (sdk != Sdk900) TestDeletions();
    }
    ProgramSdkVersion::Set(Sdk300);
    std::puts("libSceNKWebKit script cookies tests passed");
    return 0;
}
