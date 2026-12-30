#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/tests/ProgramResponse.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace {

using NKWebKit::HttpAbi::HTTPHeaderName;
using NKWebKit::WtfAbi::String;
using ChainStatus = WebCore::RedirectChainCacheStatus;

constexpr double responseTime = 784111777;
constexpr std::string_view dateText = "Sun, 06 Nov 1994 08:49:37 GMT";
constexpr std::string_view hourLater = "Sun, 06 Nov 1994 09:49:37 GMT";
constexpr std::string_view dayEarlier = "Sat, 05 Nov 1994 08:49:37 GMT";

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "cache validation: check failed at line %d\n", line);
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

String Text(std::string_view value) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(value.data()), static_cast<unsigned>(value.size()));
}

String WideText(std::u16string_view value) {
    return _ZN3WTF10StringImpl6createEPKDsj(value.data(), static_cast<unsigned>(value.size()));
}

std::string Plain(const String& value) {
    std::string text;
    if (!value.impl) return text;
    const NKWebKit::WtfAbi::StringView view{value.impl->data, value.impl->length, (value.impl->hashAndFlags & 4) != 0};
    for (unsigned index = 0; index < view.length; ++index) text += static_cast<char>(NKWebKit::WtfAbi::CodeUnitAt(view, index));
    return text;
}

struct Response : ProgramResponse {
    explicit Response(std::string_view address = "https://a.example/") {
        const auto text = Text(address);
        NKWebKit::WtfAbi::URL url{};
        const NKWebKit::WtfAbi::URL base{};
        _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&url, &base, &text, nullptr);
        Head().url = url;
    }

    Response& Set(HTTPHeaderName name, std::string_view value) {
        _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(&Head(), name, Text(value));
        return *this;
    }
    Response& Set(std::string_view name, std::string_view value) {
        _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldERKN3WTF6StringES4_(&Head(), Text(name), Text(value));
        return *this;
    }
    std::string Get(std::string_view name) const {
        return Plain(_ZNK7WebCore13HTTPHeaderMap3getERKN3WTF6StringE(&Head().httpHeaderFields, Text(name)));
    }
    double Lifetime() const {
        return _ZN7WebCore37computeFreshnessLifetimeForHTTPFamilyERKNS_16ResourceResponseEN3WTF8WallTimeE(&Head(), {responseTime + 100}).m_value;
    }
};

void TestLifetime() {
    Require(Response().Lifetime() == 0);
    Require(Response().Set(HTTPHeaderName::CacheControl, "max-age=60").Set(HTTPHeaderName::Date, dateText).Set(HTTPHeaderName::Expires, hourLater).Lifetime() == 60);
    Require(Response("http://a.example/").Set(HTTPHeaderName::CacheControl, "max-age=0").Set(HTTPHeaderName::Expires, hourLater).Lifetime() == 0);
    Require(Response("ftp://a.example/").Set(HTTPHeaderName::CacheControl, "max-age=60").Lifetime() == 0);
    Require(Response("data:text/plain,a").Set(HTTPHeaderName::CacheControl, "max-age=60").Lifetime() == 0);
    Require(Response().Set(HTTPHeaderName::Date, dateText).Set(HTTPHeaderName::Expires, hourLater).Lifetime() == 3600);
    Require(Response().Set(HTTPHeaderName::Expires, hourLater).Lifetime() == 3500);
    Require(Response().Set(HTTPHeaderName::Expires, dayEarlier).Lifetime() == -86500);
    Require(Response().Set(HTTPHeaderName::Date, dateText).Set(HTTPHeaderName::LastModified, dayEarlier).Lifetime() == 86400 * 0.1);
    Require(Response().Set(HTTPHeaderName::LastModified, dayEarlier).Lifetime() == 86500 * 0.1);
    for (const int status : {301, 410}) {
        Response permanent;
        permanent.SetStatus(status);
        permanent.Set(HTTPHeaderName::Date, dateText).Set(HTTPHeaderName::LastModified, dayEarlier);
        Require(permanent.Lifetime() == 31536000);
        Require(permanent.Set(HTTPHeaderName::Expires, hourLater).Lifetime() == 3600);
    }
    for (const int status : {200, 300, 302, 404, 411}) {
        Response other;
        other.SetStatus(status);
        Require(other.Set(HTTPHeaderName::Date, dateText).Set(HTTPHeaderName::LastModified, dayEarlier).Lifetime() == 86400 * 0.1);
    }
    Require(ThrowsInvalidArgument([] { _ZN7WebCore37computeFreshnessLifetimeForHTTPFamilyERKNS_16ResourceResponseEN3WTF8WallTimeE(nullptr, {responseTime}); }));
}

ChainStatus Chain(ChainStatus::Status status, double end) {
    ChainStatus chain;
    chain.endOfValidity.m_value = end;
    chain.status = status;
    return chain;
}

void Update(ChainStatus& chain, const Response& response) {
    _ZN7WebCore25updateRedirectChainStatusERNS_24RedirectChainCacheStatusERKNS_16ResourceResponseE(&chain, &response.Head());
}

void TestRedirectChain() {
    constexpr double infinity = std::numeric_limits<double>::infinity();
    using Status = ChainStatus::Status;
    auto closed = Chain(Status::NotCachedRedirection, 5);
    Update(closed, Response().Set(HTTPHeaderName::CacheControl, "max-age=60"));
    Require(closed.status == Status::NotCachedRedirection && closed.endOfValidity.m_value == 5);

    for (const std::string_view control : {"no-store", "no-cache", "must-revalidate", "max-age=60, no-store"}) {
        for (const auto status : {Status::NoRedirection, Status::CachedRedirection}) {
            auto chain = Chain(status, 5);
            Update(chain, Response().Set(HTTPHeaderName::CacheControl, control));
            Require(chain.status == Status::NotCachedRedirection && chain.endOfValidity.m_value == 5);
        }
    }

    auto open = Chain(Status::NoRedirection, infinity);
    const auto longLived = [](Response& response) -> Response& { return response.Set(HTTPHeaderName::CacheControl, "max-age=1000").Set(HTTPHeaderName::Age, "400"); };
    Response first;
    const double before = _ZN3WTF8WallTime3nowEv().m_value;
    Update(open, longLived(first));
    const double after = _ZN3WTF8WallTime3nowEv().m_value;
    Require(open.status == Status::CachedRedirection);
    Require(open.endOfValidity.m_value > before + 599 && open.endOfValidity.m_value <= after + 600);

    const double end = open.endOfValidity.m_value;
    Response longer;
    Update(open, longer.Set(HTTPHeaderName::CacheControl, "max-age=100000"));
    Require(open.status == Status::CachedRedirection && open.endOfValidity.m_value == end);
    Response shorter;
    Update(open, shorter.Set(HTTPHeaderName::CacheControl, "max-age=10"));
    Require(open.status == Status::CachedRedirection && open.endOfValidity.m_value < end - 500);

    Response endless;
    endless.Set(HTTPHeaderName::CacheControl, "max-age=1e999").Set(HTTPHeaderName::Age, "1e999");
    auto kept = Chain(Status::NoRedirection, 5);
    Update(kept, endless);
    Require(kept.status == Status::CachedRedirection && kept.endOfValidity.m_value == 5);

    Response other("ftp://a.example/");
    auto expired = Chain(Status::NoRedirection, infinity);
    Update(expired, other.Set(HTTPHeaderName::CacheControl, "max-age=1000"));
    Require(expired.status == Status::CachedRedirection && expired.endOfValidity.m_value <= _ZN3WTF8WallTime3nowEv().m_value);

    auto chain = Chain(Status::NoRedirection, infinity);
    Response unreadable;
    unreadable.Set(HTTPHeaderName::CacheControl, "max-age=1").Set(HTTPHeaderName::Date, dateText);
    auto& headers = unreadable.Head().httpHeaderFields.common;
    auto* const date = std::find_if(headers.buffer, headers.buffer + headers.size, [](const auto& entry) { return entry.key.Name() == HTTPHeaderName::Date; });
    Require(date != headers.buffer + headers.size);
    const auto* const characters = std::exchange(date->value.impl->data, nullptr);
    Require(ThrowsInvalidArgument([&] { Update(chain, unreadable); }));
    date->value.impl->data = characters;
    Require(chain.status == Status::NoRedirection && chain.endOfValidity.m_value == infinity);

    Require(ThrowsInvalidArgument([&] { _ZN7WebCore25updateRedirectChainStatusERNS_24RedirectChainCacheStatusERKNS_16ResourceResponseE(nullptr, &first.Head()); }));
    Require(ThrowsInvalidArgument([&] { _ZN7WebCore25updateRedirectChainStatusERNS_24RedirectChainCacheStatusERKNS_16ResourceResponseE(&chain, nullptr); }));
}

void Merge(Response& response, const Response& validating) {
    _ZN7WebCore38updateResponseHeadersAfterRevalidationERNS_16ResourceResponseERKS0_(&response.Head(), &validating.Head());
}

void TestRevalidatedHeaders() {
    Response stored;
    stored.Set(HTTPHeaderName::ETag, "old").Set(HTTPHeaderName::CacheControl, "max-age=1").Set("X-Own", "old").Set(HTTPHeaderName::ContentType, "text/html").Set("X-Kept", "kept");
    Response validating;
    for (const std::string_view name : {"Allow", "Connection", "ETag", "Keep-Alive", "Last-Modified", "Proxy-Authenticate", "Proxy-Connection", "Trailer", "Transfer-Encoding", "Upgrade", "WWW-Authenticate", "X-Frame-Options", "X-XSS-Protection", "Content-Type", "CONTENT-LENGTH", "x-content-type-options", "X-WebKit-CSP", "x-webkit-"})
        validating.Set(name, "new");
    for (const std::string_view name : {"Cache-Control", "x-own", "Date", "X-New", "ETagged", "xcontent-type", "Allowed", "Conten", "X-WebKi"}) validating.Set(name, "fresh");
    Merge(stored, validating);
    Require(stored.Get("ETag") == "old" && stored.Get("Content-Type") == "text/html" && stored.Get("X-Kept") == "kept");
    for (const std::string_view name : {"Cache-Control", "X-Own", "Date", "X-New", "ETagged", "xcontent-type", "Allowed", "Conten", "X-WebKi"}) Require(stored.Get(name) == "fresh");
    for (const std::string_view name : {"Allow", "Connection", "Keep-Alive", "Last-Modified", "Proxy-Authenticate", "Proxy-Connection", "Trailer", "Transfer-Encoding", "Upgrade", "WWW-Authenticate", "X-Frame-Options", "X-XSS-Protection", "Content-Length", "X-Content-Type-Options", "X-WebKit-CSP", "X-WebKit-"})
        Require(stored.Get(name).empty());
    Require(validating.Get("ETag") == "new" && validating.Get("X-New") == "fresh");
    Require(stored.Head().httpHeaderFields.uncommon.size == 8);

    const bool keepsSecurityPolicy = NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V616;
    for (const std::string_view name : {"Content-Security-Policy", "Content-Security-Policy-Report-Only", "CONTENT-SECURITY-OWN"}) {
        Response secured;
        secured.Set(name, "old");
        Response replacement;
        replacement.Set(name, "new").Set("Content-Securit", "no");
        Merge(secured, replacement);
        Require(secured.Get(name) == (keepsSecurityPolicy ? "old" : "new") && secured.Get("Content-Securit").empty());
    }

    Response wide;
    _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldERKN3WTF6StringES4_(&wide.Head(), WideText(u"Content-Own"), Text("no"));
    _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldERKN3WTF6StringES4_(&wide.Head(), WideText(u"X-Wide"), Text("yes"));
    Response target;
    Merge(target, wide);
    Require(target.Get("Content-Own").empty() && target.Get("X-Wide") == "yes");

    Response empty;
    Merge(target, empty);
    Require(target.Get("X-Wide") == "yes" && target.Head().httpHeaderFields.uncommon.size == 1);
    Require(ThrowsInvalidArgument([&] { _ZN7WebCore38updateResponseHeadersAfterRevalidationERNS_16ResourceResponseERKS0_(&target.Head(), nullptr); }));
    Require(ThrowsInvalidArgument([&] { _ZN7WebCore38updateResponseHeadersAfterRevalidationERNS_16ResourceResponseERKS0_(nullptr, &wide.Head()); }));
}

void TestBrokenHeaders() {
    Response validating;
    validating.Set(HTTPHeaderName::CacheControl, "new").Set("X-Own", "new").Set("X-Last", "new");
    auto& common = validating.Head().httpHeaderFields.common;
    auto& uncommon = validating.Head().httpHeaderFields.uncommon;
    Response stored;
    stored.Set(HTTPHeaderName::CacheControl, "old").Set("X-Own", "old");
    const auto refusesAndKeeps = [&] {
        return ThrowsInvalidArgument([&] { Merge(stored, validating); }) && stored.Get("Cache-Control") == "old" && stored.Get("X-Own") == "old"
            && stored.Head().httpHeaderFields.uncommon.size == 1;
    };
    for (auto* const size : {&common.size, &uncommon.size}) {
        const auto original = std::exchange(*size, 0x10000000);
        Require(refusesAndKeeps());
        *size = original;
    }
    auto* const buffer = std::exchange(uncommon.buffer, nullptr);
    Require(refusesAndKeeps());
    uncommon.buffer = buffer;

    auto& last = buffer[uncommon.size - 1].key.impl;
    auto* const name = std::exchange(last, nullptr);
    Require(refusesAndKeeps());
    last = name;
    const auto* const characters = std::exchange(name->data, nullptr);
    Require(refusesAndKeeps());
    name->data = characters;

    Merge(stored, validating);
    Require(stored.Get("Cache-Control") == "new" && stored.Get("X-Own") == "new" && stored.Get("X-Last") == "new");
}

}  // namespace

int main() {
    ProgramSdk::Install();
    for (const auto sdk : {ProgramSdk::Sdk300, ProgramSdk::Sdk800, ProgramSdk::Sdk900}) {
        ProgramSdk::Use(sdk);
        TestLifetime();
        TestRedirectChain();
        TestRevalidatedHeaders();
        TestBrokenHeaders();
    }
    ProgramSdk::Use(ProgramSdk::Sdk300);
    std::puts("cache validation: ok");
    return 0;
}
