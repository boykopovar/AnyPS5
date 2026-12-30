#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceHttpCache/libSceHttpCache.hpp"
#include "prx/libSceRtc/libSceRtc.hpp"
#include "prx/libSceUserService/libSceUserService.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

using Header = HttpCacheHeader;
using Request = HttpCacheRequest;
using ResponseHeader = HttpCacheResponseHeader;
using Response = HttpCacheResponse;
using QuotaEntry = HttpCacheQuotaEntry;
using Quota = HttpCacheQuota;

}

namespace {

constexpr int NotFound = static_cast<int>(0x817a0011);
constexpr int InvalidValue = static_cast<int>(0x817a0012);
constexpr int InvalidUser = static_cast<int>(0x817a0013);
constexpr int CacheInfoDisabled = static_cast<int>(0x817a0014);
constexpr int TooManyCaches = static_cast<int>(0x817a0002);
constexpr int UserServiceAlreadyInitialized = static_cast<int>(0x80960003);
constexpr std::int32_t InitialUser = 0x10000000;

void Require(bool value) { if (!value) std::abort(); }

template <typename TCall>
bool Faults(TCall call, const char* function) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        return std::strstr(message, function) != nullptr && std::strstr(message, "faults on") != nullptr;
    }
    return false;
}

void TestWithoutCache() {
    Require(sceHttpCacheTerm(1) == NotFound);
    Require(sceHttpCacheCreateRequest(1, -1) == NotFound);
    Require(sceHttpCacheClearAll(1, -1) == NotFound);
    Require(sceHttpCacheCompleteRequest(0x01000001) == NotFound);
    Require(sceHttpCacheDeleteRequest(0x01000001) == NotFound);
    Require(sceHttpCacheSetCacheSharing(1) == 0);
    Require(sceHttpCacheSystemSendStatistics() == 0);
    Require(sceHttpCacheSystemTerm() == 0);
    Require(sceHttpCacheSystemInit(nullptr) == InvalidValue);
    Require(sceHttpCacheSystemClearAll(nullptr) == InvalidValue);
    Require(sceHttpCacheSystemShutdown() == 0);
    Require(sceHttpCacheDebugSetUrl() == 0);
    Require(sceHttpCacheRegisterCacheInfoUrl(nullptr) == InvalidValue);
    Require(sceHttpCacheUnregisterCacheInfoUrl(nullptr) == InvalidValue);
    Require(sceHttpCacheUnregisterCacheInfoUrl("http://a/") == CacheInfoDisabled);
    Require(sceHttpCacheClearCacheInfo(InitialUser) == CacheInfoDisabled);
    Require(sceHttpCacheClearCacheInfo(5) == CacheInfoDisabled);
}

void TestRequests() {
    const int cache = sceHttpCacheInit(0);
    const int second = sceHttpCacheInit(0x10000);
    Require(cache == 1 && second == 2);
    Require(sceUserServiceInitialize(nullptr) == UserServiceAlreadyInitialized);
    Require(sceHttpCacheCreateRequest(9, -1) == NotFound);
    Require(sceHttpCacheCreateRequest(cache, 5) == InvalidUser);
    Require(sceHttpCacheCreateRequest(cache, 0x10000001) == InvalidUser);
    const int request = sceHttpCacheCreateRequest(cache, -1);
    Require(request == 0x01000001);
    Require(sceHttpCacheCreateRequest(cache, 255) == 0x01000002);
    Require(sceHttpCacheCreateRequest(cache, InitialUser) == 0x01000003);
    Require(sceHttpCacheCreateRequest(cache, 0xfe) == 0x01000004);
    Require(sceHttpCacheCreateRequest(second, -1) == 0x02000001);
    Require(sceHttpCacheCompleteRequest(request) == 0);
    Require(sceHttpCacheCompleteRequest(0x01000099) == NotFound);
    Require(sceHttpCacheCompleteRequest(0x09000001) == NotFound);
    std::array<std::uint8_t, 4> buffer{1, 2, 3, 4};
    Require(sceHttpCacheReadData(request, 4, nullptr) == InvalidValue);
    Require(sceHttpCacheReadData(request, 0, nullptr) == 0);
    Require(sceHttpCacheReadData(request, buffer.size(), buffer.data()) == 0);
    Require(buffer[0] == 1 && buffer[3] == 4);
    Require(sceHttpCacheReadData(0x01000099, buffer.size(), buffer.data()) == NotFound);
    Require(sceHttpCacheSetData(request, nullptr, 4) == InvalidValue);
    Require(sceHttpCacheSetData(0x01000099, buffer.data(), buffer.size()) == NotFound);
    Require(sceHttpCacheSetData(request, buffer.data(), buffer.size()) == 0);
    Request query{};
    Response response{};
    Request next{};
    ResponseHeader header{};
    std::int32_t result = 0;
    Require(sceHttpCacheRetrieve(request, nullptr, &response, &next, &result) == InvalidValue);
    Require(sceHttpCacheRetrieve(request, &query, &response, &next, nullptr) == InvalidValue);
    Require(sceHttpCacheRetrieve(0x01000099, &query, &response, &next, &result) == NotFound);
    const Header nullName[]{{nullptr, "a"}};
    query.url = "http://a/";
    query.headerCount = 1;
    Require(sceHttpCacheRetrieve(request, &query, &response, &next, &result) == InvalidValue);
    query.headers = nullName;
    Require(sceHttpCacheRetrieve(request, &query, &response, &next, &result) == InvalidValue);
    query.headerCount = 0;
    result = 7;
    Require(sceHttpCacheRetrieve(request, &query, &response, &next, &result) == 0 && result == 0);
    Require(sceHttpCacheRevalidate(request, nullptr, &response, &result) == InvalidValue);
    Require(sceHttpCacheRevalidate(request, &header, &response, nullptr) == InvalidValue);
    Require(sceHttpCacheRevalidate(0x01000099, &header, &response, &result) == NotFound);
    result = 7;
    Require(sceHttpCacheRevalidate(request, &header, &response, &result) == 0 && result == 0);
    Require(sceHttpCacheSetResponseHeader(request, nullptr) == InvalidValue);
    Require(sceHttpCacheSetResponseHeader(0x01000099, &header) == NotFound);
    Require(sceHttpCacheSetResponseHeader(request, &header) == 0);
    header.headerCount = 1;
    Require(sceHttpCacheSetResponseHeader(request, &header) == InvalidValue);
    Require(sceHttpCacheRevalidate(request, &header, &response, &result) == InvalidValue);
    header.headerCount = 0;
    Require(sceHttpCacheDeleteRequest(0x01000099) == 0);
    Require(sceHttpCacheDeleteRequest(0x09000001) == NotFound);
    Require(sceHttpCacheDeleteRequest(request) == 0);
    Require(sceHttpCacheCompleteRequest(request) == NotFound);
    Require(sceHttpCacheReadData(request, 0, nullptr) == NotFound);
    Require(sceHttpCacheCreateRequest(cache, -1) == 0x01000005);
    Require(sceHttpCacheClearAll(cache, -1) == 0);
    Require(sceHttpCacheTerm(second) == 0);
    Require(sceHttpCacheCompleteRequest(0x02000001) == NotFound);
    Require(sceHttpCacheTerm(cache) == 0);
    Require(sceHttpCacheTerm(cache) == NotFound);
    Require(sceUserServiceInitialize(nullptr) == 0);
    Require(sceUserServiceTerminate() == 0);
}

void TestCacheArguments() {
    const int cache = sceHttpCacheInit(0);
    Require(cache == 3);
    Require(sceHttpCacheCreateRequest(cache, -1) == 0x03000001);
    Require(sceHttpCacheSetQuota(9, nullptr) == NotFound);
    Require(sceHttpCacheSetQuota(cache, nullptr) == InvalidValue);
    Quota quota{1, nullptr};
    Require(sceHttpCacheSetQuota(cache, &quota) == InvalidValue);
    QuotaEntry entries[]{{"", 1}};
    quota.entries = entries;
    Require(sceHttpCacheSetQuota(cache, &quota) == InvalidValue);
    entries[0].name = "a";
    const std::int32_t users[]{InitialUser};
    Require(sceHttpCacheClearAllUserTags(9, users, 1) == NotFound);
    Require(sceHttpCacheClearAllUserTags(cache, nullptr, 1) == InvalidValue);
    Require(sceHttpCacheClearAllUserTags(cache, users, 21) == InvalidValue);
    Require(sceHttpCacheTerm(cache) == 0);
}

void TestCacheLimit() {
    std::vector<int> caches;
    for (int i = 0; i < 127; ++i) {
        const int cache = sceHttpCacheInit(0);
        Require(cache >= 1 && cache <= 127);
        caches.push_back(cache);
    }
    Require(caches.front() == 4 && caches[123] == 127 && caches[124] == 1 && caches.back() == 3);
    Require(sceHttpCacheInit(0) == TooManyCaches);
    Require(sceHttpCacheTerm(caches[10]) == 0);
    Require(sceHttpCacheInit(0) == caches[10]);
    for (const int cache : caches) Require(sceHttpCacheTerm(cache) == 0);
}

constexpr std::uint64_t TicksPerSecond = 1000000;

void Advance(std::uint64_t seconds) {
    RtcTick tick{};
    Require(sceRtcGetCurrentTick(&tick) == 0);
    tick.tick += seconds * TicksPerSecond;
    Require(sceRtcSetCurrentTick(&tick) == 0);
}

Header HeaderAt(const Header* headers, std::size_t index) {
    Header header{};
    std::memcpy(&header, reinterpret_cast<const std::uint8_t*>(headers) + index * sizeof(header), sizeof(header));
    return header;
}

std::string_view Value(const Response& response, std::string_view name) {
    for (std::size_t i = 0; i < response.headerCount; ++i) {
        if (name == response.headers[i].name) return response.headers[i].value;
    }
    return {};
}

std::string_view Value(const Request& request, std::string_view name) {
    for (std::size_t i = 0; i < request.headerCount; ++i) {
        if (name == request.headers[i].name) return request.headers[i].value;
    }
    return {};
}

std::string ReadAll(int request) {
    std::string body;
    char buffer[4];
    for (;;) {
        const int read = sceHttpCacheReadData(request, sizeof(buffer), buffer);
        Require(read >= 0 && read <= static_cast<int>(sizeof(buffer)));
        if (read == 0) return body;
        body.append(buffer, static_cast<std::size_t>(read));
    }
}

struct Exchange {
    int cache;
    std::int32_t user = InitialUser;
    std::uint32_t method = 0;
    std::vector<Header> requestHeaders;
    Request next{};
    Response response{};
    std::int32_t result = -1;
    int request = 0;
    const char* tag = nullptr;

    int Retrieve(const char* url) {
        request = tag == nullptr ? sceHttpCacheCreateRequest(cache, user) : sceHttpCacheCreateRequestWithTag(cache, user, tag);
        Require(request > 0);
        Request query{method, 0, url, requestHeaders.size(), requestHeaders.data()};
        next = Request{};
        response = Response{};
        result = -1;
        return sceHttpCacheRetrieve(request, &query, &response, &next, &result);
    }

    void Store(std::uint32_t status, std::vector<Header> headers, std::string_view body) {
        ResponseHeader header{status, 0, headers.size(), headers.data()};
        Require(sceHttpCacheSetResponseHeader(request, &header) == 0);
        Require(sceHttpCacheSetData(request, body.data(), body.size()) == 0);
        Require(sceHttpCacheReadData(request, 0, nullptr) == 0);
        Require(sceHttpCacheCompleteRequest(request) == 0);
    }

    int Revalidate(std::uint32_t status, std::vector<Header> headers) {
        ResponseHeader header{status, 0, headers.size(), headers.data()};
        response = Response{};
        result = -1;
        return sceHttpCacheRevalidate(request, &header, &response, &result);
    }

    void Done() {
        Require(sceHttpCacheDeleteRequest(request) == 0);
    }
};

void Cached(Exchange& exchange, const char* url, std::vector<Header> headers, std::string_view body) {
    Require(exchange.Retrieve(url) == 0 && exchange.result == 0);
    exchange.Store(200, std::move(headers), body);
    exchange.Done();
}

void RequireMiss(Exchange& exchange, const char* url) {
    Require(exchange.Retrieve(url) == 0 && exchange.result == 0);
    exchange.Done();
}

void TestStoreAndHit() {
    Exchange exchange{sceHttpCacheInit(0)};
    exchange.requestHeaders = {{"User-Agent", "agent"}};
    Require(exchange.Retrieve("http://store/a") == 0 && exchange.result == 0);
    exchange.Store(200, {{"Cache-Control", "max-age=3600"}, {"ETag", "\"v1\""}}, "hello world");
    Require(sceHttpCacheSetData(exchange.request, "!", 1) == 0);
    exchange.Done();
    Require(exchange.Retrieve("http://store/a") == 0 && exchange.result == 1);
    Require(exchange.response.statusCode == 200 && exchange.response.headerCount == 2 && exchange.response.contentLength == 11);
    Require(Value(exchange.response, "Cache-Control") == "max-age=3600" && Value(exchange.response, "ETag") == "\"v1\"");
    Require(ReadAll(exchange.request) == "hello world");
    Request again{0, 0, "http://store/a", 0, nullptr};
    std::int32_t result = -1;
    Require(sceHttpCacheRetrieve(exchange.request, &again, nullptr, &exchange.next, &result) == InvalidValue && result == 1);
    exchange.Done();
    exchange.requestHeaders = {{"User-Agent", "other"}};
    RequireMiss(exchange, "http://store/a");
    exchange.requestHeaders = {{"user-agent", "agent"}, {"If-None-Match", "\"v1\""}};
    RequireMiss(exchange, "http://store/a");
    exchange.requestHeaders = {{"User-Agent", "agent"}};
    exchange.method = 1;
    RequireMiss(exchange, "http://store/a");
    exchange.method = 0;
    exchange.user = -1;
    RequireMiss(exchange, "http://store/a");
    Cached(exchange, "http://store/system", {{"Cache-Control", "max-age=3600"}}, "x");
    RequireMiss(exchange, "http://store/system");
    exchange.user = InitialUser;
    Require(exchange.Retrieve("http://store/a") == 0 && exchange.result == 1);
    exchange.Done();
    Require(exchange.Retrieve("http://store/a") == 0 && exchange.result == 1);
    exchange.Store(200, {{"Content-Type", "text/plain"}}, "uncacheable");
    exchange.Done();
    RequireMiss(exchange, "http://store/a");
    Cached(exchange, "http://store/b", {{"Cache-Control", "no-store, max-age=60"}}, "x");
    RequireMiss(exchange, "http://store/b");
    Require(exchange.Retrieve("http://store/b") == 0 && exchange.result == 0);
    exchange.Store(404, {{"Cache-Control", "max-age=60"}}, "x");
    exchange.Done();
    RequireMiss(exchange, "http://store/b");
    Require(exchange.Retrieve("http://store/c") == 0 && exchange.result == 0);
    ResponseHeader pending{200, 0, 1, nullptr};
    Header maxAge[]{{"Cache-Control", "max-age=60"}};
    pending.headers = maxAge;
    Require(sceHttpCacheSetResponseHeader(exchange.request, &pending) == 0);
    Require(sceHttpCacheSetData(exchange.request, "lost", 4) == 0);
    exchange.Done();
    RequireMiss(exchange, "http://store/c");
    Cached(exchange, "http://store/d", {{"Expires", "x"}}, "expires");
    Require(exchange.Retrieve("http://store/d") == 0 && exchange.result == 0);
    exchange.Done();
    Cached(exchange, "http://store/e", {{"Cache-Control", "max-age=60"}, {"Vary", "Accept-Language"}}, "en");
    exchange.requestHeaders = {{"User-Agent", "agent"}, {"Accept-Language", "fr"}};
    RequireMiss(exchange, "http://store/e");
    exchange.requestHeaders = {{"User-Agent", "agent"}};
    Require(exchange.Retrieve("http://store/e") == 0 && exchange.result == 1);
    exchange.Done();
    Require(sceHttpCacheClearAll(exchange.cache, -1) == 0);
    Require(sceHttpCacheClearAll(exchange.cache, 5) == 0);
    Require(exchange.Retrieve("http://store/e") == 0 && exchange.result == 1);
    exchange.Done();
    Require(sceHttpCacheTerm(exchange.cache) == 0);
    exchange.cache = sceHttpCacheInit(0);
    Require(exchange.Retrieve("http://store/e") == 0 && exchange.result == 1);
    exchange.Done();
    Require(sceHttpCacheClearAll(exchange.cache, InitialUser) == 0);
    RequireMiss(exchange, "http://store/e");
    Require(sceHttpCacheTerm(exchange.cache) == 0);
}

void TestLifetimeOrder() {
    Exchange exchange{sceHttpCacheInit(0)};
    Cached(exchange, "http://order/expires-later", {{"Date", "Sat, 01 Jan 2000 00:00:00 GMT"}, {"Expires", "Sat, 01 Jan 2000 01:00:00 GMT"}}, "x");
    RequireMiss(exchange, "http://order/expires-later");
    Cached(exchange, "http://order/expires-earlier", {{"Date", "Sat, 01 Jan 2000 01:00:00 GMT"}, {"Expires", "Sat, 01 Jan 2000 00:00:00 GMT"}}, "expired");
    Require(exchange.Retrieve("http://order/expires-earlier") == 0 && exchange.result == 1);
    Require(ReadAll(exchange.request) == "expired" && Value(exchange.response, "Warning").empty());
    exchange.Done();
    Cached(exchange, "http://order/modified-earlier", {{"Date", "Mon, 10 Jan 2000 00:00:00 GMT"}, {"Last-Modified", "Sat, 01 Jan 2000 00:00:00 GMT"}}, "x");
    Require(exchange.Retrieve("http://order/modified-earlier") == 0 && exchange.result == 2);
    Require(Value(exchange.next, "If-Modified-Since") == "Sat, 01 Jan 2000 00:00:00 GMT");
    exchange.Done();
    Cached(exchange, "http://order/modified-later", {{"Date", "Sat, 01 Jan 2000 00:00:00 GMT"}, {"Last-Modified", "Sun, 02 Jan 2000 00:00:00 GMT"}}, "modified");
    Advance(400 * 24 * 3600);
    Require(exchange.Retrieve("http://order/modified-later") == 0 && exchange.result == 1);
    Require(ReadAll(exchange.request) == "modified" && !Value(exchange.response, "Warning").empty());
    exchange.Done();
    Require(sceHttpCacheTerm(exchange.cache) == 0);
}

void TestRevalidation() {
    Exchange exchange{sceHttpCacheInit(0)};
    Cached(exchange, "http://stale/a", {{"Cache-Control", "max-age=60"}, {"ETag", "e1"}, {"Last-Modified", "lm"}}, "old body");
    Advance(120);
    exchange.requestHeaders = {{"Accept", "*/*"}};
    Require(exchange.Retrieve("http://stale/a") == 0 && exchange.result == 2);
    Require(std::string_view(exchange.next.url) == "http://stale/a" && exchange.next.method == 0 && exchange.next.headerCount == 3);
    Require(Value(exchange.next, "Accept") == "*/*" && Value(exchange.next, "If-Modified-Since") == "lm" && Value(exchange.next, "If-None-Match") == "e1");
    Require(exchange.response.headers == nullptr);
    Require(sceHttpCacheReadData(exchange.request, 0, nullptr) == 0);
    Request query{0, 0, "http://stale/a", 0, nullptr};
    std::int32_t result = -1;
    Require(sceHttpCacheRetrieve(exchange.request, &query, nullptr, nullptr, &result) == InvalidValue && result == 2);
    {
        const Header badHeaders[] = {{"Cache-Control", "max-age=999"}};
        const ResponseHeader badReval{304, 0, 1, badHeaders};
        errno = 71;
        Require(sceHttpCacheRevalidate(exchange.request, &badReval, &exchange.response,
                                       reinterpret_cast<std::int32_t*>(static_cast<std::uintptr_t>(0x10))) == InvalidValue &&
                errno == 71);
        std::int32_t untouched = -1;
        errno = 71;
        Require(sceHttpCacheRevalidate(exchange.request,
                                       reinterpret_cast<const ResponseHeader*>(static_cast<std::uintptr_t>(0x10)),
                                       &exchange.response, &untouched) == InvalidValue &&
                errno == 71);
        errno = 71;
        Require(sceHttpCacheRevalidate(exchange.request, &badReval,
                                       reinterpret_cast<Response*>(static_cast<std::uintptr_t>(0x10)),
                                       &untouched) == InvalidValue &&
                errno == 71);
    }
    Require(exchange.Revalidate(304, {{"Cache-Control", "max-age=600"}, {"ETag", "e2"}, {"X-New", "1"}}) == 0 && exchange.result == 1);
    Require(exchange.response.statusCode == 200 && exchange.response.contentLength == 8);
    Require(Value(exchange.response, "Cache-Control") == "max-age=600" && Value(exchange.response, "ETag") == "e1" && Value(exchange.response, "X-New").empty());
    Require(ReadAll(exchange.request) == "old body");
    exchange.Done();
    Advance(120);
    Require(exchange.Retrieve("http://stale/a") == 0 && exchange.result == 1);
    Require(ReadAll(exchange.request) == "old body");
    exchange.Done();
    exchange.requestHeaders = {{"Cache-Control", "no-cache"}};
    Require(exchange.Retrieve("http://stale/a") == 0 && exchange.result == 2);
    Require(exchange.Revalidate(200, {{"Cache-Control", "max-age=600"}, {"ETag", "e3"}}) == 0 && exchange.result == 0);
    Require(exchange.response.headers == nullptr);
    Require(sceHttpCacheSetData(exchange.request, "new body", 8) == 0);
    Require(sceHttpCacheCompleteRequest(exchange.request) == 0);
    exchange.Done();
    exchange.requestHeaders = {{"Pragma", "no-cache"}};
    Require(exchange.Retrieve("http://stale/a") == 0 && exchange.result == 2 && Value(exchange.next, "If-None-Match") == "e3");
    exchange.Done();
    exchange.requestHeaders = {};
    Require(exchange.Retrieve("http://stale/a") == 0 && exchange.result == 1);
    Require(ReadAll(exchange.request) == "new body");
    exchange.Done();
    Require(exchange.Retrieve("http://stale/a") == 0 && exchange.result == 1);
    Require(exchange.Revalidate(304, {{"Cache-Control", "max-age=60"}}) == 0 && exchange.result == 0);
    exchange.Done();
    exchange.requestHeaders = {{"Cache-Control", "no-cache"}};
    Require(exchange.Retrieve("http://stale/a") == 0 && exchange.result == 2);
    Require(exchange.Revalidate(304, {{"ETag", "e3"}}) == 0 && exchange.result == 0);
    exchange.Done();
    exchange.requestHeaders = {};
    RequireMiss(exchange, "http://stale/a");
    Cached(exchange, "http://stale/b", {{"Cache-Control", "max-age=60"}, {"ETag", "b"}}, "b");
    exchange.requestHeaders = {{"Cache-Control", "no-cache"}};
    Require(exchange.Retrieve("http://stale/b") == 0 && exchange.result == 2);
    Require(exchange.Revalidate(404, {{"Cache-Control", "max-age=60"}}) == 0 && exchange.result == 0);
    exchange.Done();
    exchange.requestHeaders = {};
    RequireMiss(exchange, "http://stale/b");
    Cached(exchange, "http://stale/c", {{"Cache-Control", "max-age=60"}}, "c");
    Advance(120);
    RequireMiss(exchange, "http://stale/c");
    exchange.requestHeaders = {{"Cache-Control", "max-stale"}};
    RequireMiss(exchange, "http://stale/c");
    exchange.requestHeaders = {};
    Cached(exchange, "http://stale/d", {{"Cache-Control", "max-age=60"}}, "d");
    Advance(120);
    exchange.requestHeaders = {{"Cache-Control", "max-stale"}};
    Require(exchange.Retrieve("http://stale/d") == 0 && exchange.result == 1);
    Require(Value(exchange.response, "Warning") == "110 - \"Response is Stale\"" && ReadAll(exchange.request) == "d");
    exchange.Done();
    exchange.requestHeaders = {{"Cache-Control", "max-stale=30"}};
    RequireMiss(exchange, "http://stale/d");
    exchange.requestHeaders = {};
    Cached(exchange, "http://stale/e", {{"Cache-Control", "max-age=60, stale-while-revalidate=600"}, {"ETag", "e"}}, "swr");
    Advance(120);
    Require(exchange.Retrieve("http://stale/e") == 0 && exchange.result == 2);
    Require(exchange.response.statusCode == 200 && Value(exchange.response, "Warning") == "110 - \"Response is Stale\"");
    Require(Value(exchange.response, "Age").substr(0, 2) == "12" && ReadAll(exchange.request) == "swr");
    exchange.Done();
    Cached(exchange, "http://stale/f", {{"Cache-Control", "max-age=60, stale-if-error=600"}, {"ETag", "f"}}, "sie");
    Advance(120);
    Require(exchange.Retrieve("http://stale/f") == 0 && exchange.result == 2 && exchange.response.headers == nullptr);
    Require(exchange.Revalidate(503, {}) == 0 && exchange.result == 1);
    Require(exchange.response.statusCode == 200 && Value(exchange.response, "Warning") == "110 - \"Response is Stale\"" && ReadAll(exchange.request) == "sie");
    exchange.Done();
    Require(sceHttpCacheTerm(exchange.cache) == 0);
}

void TestReplacementReadsFromStart() {
    Exchange exchange{sceHttpCacheInit(0)};
    Cached(exchange, "http://replace/a", {{"Cache-Control", "max-age=60, stale-while-revalidate=600"}, {"ETag", "old"}}, "stale body");
    Advance(120);
    Require(exchange.Retrieve("http://replace/a") == 0 && exchange.result == 2);
    Require(ReadAll(exchange.request) == "stale body");
    Require(exchange.Revalidate(200, {{"Cache-Control", "max-age=60"}, {"ETag", "new"}}) == 0 && exchange.result == 0);
    Require(sceHttpCacheSetData(exchange.request, "new", 3) == 0);
    Require(sceHttpCacheCompleteRequest(exchange.request) == 0);
    Require(exchange.Revalidate(304, {{"Cache-Control", "max-age=60"}}) == 0 && exchange.result == 1);
    Require(exchange.response.contentLength == 3);
    char buffer[8]{};
    Require(sceHttpCacheReadData(exchange.request, sizeof(buffer), buffer) == 3 && std::string_view(buffer, 3) == "new");
    Require(sceHttpCacheReadData(exchange.request, sizeof(buffer), buffer) == 0);
    exchange.Done();
    Require(sceHttpCacheTerm(exchange.cache) == 0);
}

void TestDropAndReplaceState() {
    Exchange exchange{sceHttpCacheInit(0)};
    const auto requireRepeatMiss = [&](int request, const char* url) {
        Request query{0, 0, url, 0, nullptr};
        Response response{};
        Request next{};
        std::int32_t result = -1;
        Require(sceHttpCacheRetrieve(request, &query, &response, &next, &result) == 0 && result == 0);
        Require(response.headers == nullptr && next.url == nullptr);
    };
    const Header plain[]{{"Content-Type", "text/plain"}};
    const ResponseHeader uncacheable{200, 0, 1, plain};

    Cached(exchange, "http://drop/swr", {{"Cache-Control", "max-age=60, stale-while-revalidate=600"}, {"ETag", "d1"}}, "stale body");
    Advance(120);
    Require(exchange.Retrieve("http://drop/swr") == 0 && exchange.result == 2);
    Require(exchange.Revalidate(200, {{"Cache-Control", "no-store"}}) == 0 && exchange.result == 0);
    Require(ReadAll(exchange.request).empty());
    Require(exchange.Revalidate(304, {{"Cache-Control", "max-age=600"}}) == 0 && exchange.result == 0);
    requireRepeatMiss(exchange.request, "http://drop/swr");
    exchange.Done();

    Cached(exchange, "http://drop/304-empty", {{"Cache-Control", "max-age=60, stale-while-revalidate=600"}, {"ETag", "d1b"}}, "empty304");
    Advance(120);
    Require(exchange.Retrieve("http://drop/304-empty") == 0 && exchange.result == 2);
    Require(exchange.Revalidate(304, {}) == 0 && exchange.result == 0);
    Require(ReadAll(exchange.request).empty());
    Require(exchange.Revalidate(304, {{"Cache-Control", "max-age=600"}}) == 0 && exchange.result == 0);
    requireRepeatMiss(exchange.request, "http://drop/304-empty");
    exchange.Done();

    Cached(exchange, "http://drop/404", {{"Cache-Control", "max-age=60, stale-while-revalidate=600"}, {"ETag", "d2"}}, "gone");
    Advance(120);
    Require(exchange.Retrieve("http://drop/404") == 0 && exchange.result == 2);
    const int droppedRequest = exchange.request;
    Require(exchange.Revalidate(404, {{"Cache-Control", "max-age=60"}}) == 0 && exchange.result == 0);
    Require(ReadAll(droppedRequest).empty());
    Require(exchange.Revalidate(304, {{"Cache-Control", "max-age=600"}}) == 0 && exchange.result == 0);
    requireRepeatMiss(droppedRequest, "http://drop/404");
    Cached(exchange, "http://drop/404", {{"Cache-Control", "max-age=600"}}, "reborn");
    {
        Request query{0, 0, "http://drop/404", 0, nullptr};
        Response response{};
        Request next{};
        std::int32_t result = -1;
        Require(sceHttpCacheRetrieve(droppedRequest, &query, &response, &next, &result) == 0 && result == 1);
        Require(response.contentLength == 6 && ReadAll(droppedRequest) == "reborn");
    }
    Require(sceHttpCacheDeleteRequest(droppedRequest) == 0);

    Cached(exchange, "http://drop/rollback", {{"Cache-Control", "max-age=60, stale-while-revalidate=600"}, {"ETag", "d3"}}, "kept");
    Advance(120);
    Require(exchange.Retrieve("http://drop/rollback") == 0 && exchange.result == 2);
    {
        Response response{};
        const Header noStore[]{{"Cache-Control", "no-store"}};
        const ResponseHeader dropHeader{200, 0, 1, noStore};
        errno = 71;
        Require(sceHttpCacheRevalidate(exchange.request, &dropHeader, &response,
                                       reinterpret_cast<std::int32_t*>(static_cast<std::uintptr_t>(0x10))) == InvalidValue &&
                errno == 71);
        const Header maxAge[]{{"Cache-Control", "max-age=60"}};
        const ResponseHeader notFoundHeader{404, 0, 1, maxAge};
        errno = 71;
        Require(sceHttpCacheRevalidate(exchange.request, &notFoundHeader, &response,
                                       reinterpret_cast<std::int32_t*>(static_cast<std::uintptr_t>(0x10))) == InvalidValue &&
                errno == 71);
        std::size_t requiredSize = 0;
        errno = 71;
        Require(sceHttpCacheRevalidateWithMemoryPool(exchange.request, &dropHeader, &response,
                                                     reinterpret_cast<std::int32_t*>(static_cast<std::uintptr_t>(0x10)),
                                                     nullptr, &requiredSize, 0) == InvalidValue &&
                errno == 71);
    }
    Require(exchange.Revalidate(304, {{"Cache-Control", "max-age=600"}}) == 0 && exchange.result == 1);
    Require(ReadAll(exchange.request) == "kept");
    exchange.Done();
    Require(exchange.Retrieve("http://drop/rollback") == 0 && exchange.result == 1);
    Require(ReadAll(exchange.request) == "kept");
    exchange.Done();

    Cached(exchange, "http://drop/reval-pool-null", {{"Cache-Control", "max-age=60, stale-while-revalidate=600"}, {"ETag", "d4"}}, "nullhdr");
    Advance(120);
    Require(exchange.Retrieve("http://drop/reval-pool-null") == 0 && exchange.result == 2);
    {
        Response response{};
        std::int32_t result = -1;
        std::size_t requiredSize = 0;
        Require(sceHttpCacheRevalidateWithMemoryPool(exchange.request, nullptr, &response, &result, nullptr, &requiredSize, 0) == 0 && result == 0);
    }
    Require(ReadAll(exchange.request).empty());
    Require(exchange.Revalidate(304, {{"Cache-Control", "max-age=600"}}) == 0 && exchange.result == 0);
    requireRepeatMiss(exchange.request, "http://drop/reval-pool-null");
    exchange.Done();

    Cached(exchange, "http://drop/hit", {{"Cache-Control", "max-age=600"}}, "cached");
    Require(exchange.Retrieve("http://drop/hit") == 0 && exchange.result == 1);
    Require(sceHttpCacheSetResponseHeader(exchange.request, &uncacheable) == 0);
    Require(ReadAll(exchange.request).empty());
    Require(sceHttpCacheSetData(exchange.request, "x", 1) == 0);
    Require(sceHttpCacheCompleteRequest(exchange.request) == 0);
    Require(exchange.Revalidate(304, {{"Cache-Control", "max-age=600"}}) == 0 && exchange.result == 0);
    requireRepeatMiss(exchange.request, "http://drop/hit");
    exchange.Done();
    RequireMiss(exchange, "http://drop/hit");

    Require(exchange.Retrieve("http://drop/pending") == 0 && exchange.result == 0);
    {
        const Header maxAge[]{{"Cache-Control", "max-age=600"}};
        const ResponseHeader storable{200, 0, 1, maxAge};
        Require(sceHttpCacheSetResponseHeader(exchange.request, &storable) == 0);
        Require(sceHttpCacheSetData(exchange.request, "partial", 7) == 0);
        Require(sceHttpCacheSetResponseHeader(exchange.request, &uncacheable) == 0);
        Require(sceHttpCacheCompleteRequest(exchange.request) == 0);
    }
    exchange.Done();
    RequireMiss(exchange, "http://drop/pending");

    Cached(exchange, "http://drop/swr-hdr", {{"Cache-Control", "max-age=60, stale-while-revalidate=600"}, {"ETag", "d5"}}, "stalehdr");
    Advance(120);
    Require(exchange.Retrieve("http://drop/swr-hdr") == 0 && exchange.result == 2);
    Require(sceHttpCacheSetResponseHeader(exchange.request, &uncacheable) == 0);
    Require(ReadAll(exchange.request).empty());
    Require(exchange.Revalidate(304, {{"Cache-Control", "max-age=600"}}) == 0 && exchange.result == 0);
    requireRepeatMiss(exchange.request, "http://drop/swr-hdr");
    exchange.Done();

    Cached(exchange, "http://drop/validated-hdr", {{"Cache-Control", "max-age=60"}, {"ETag", "d6"}}, "valhdr");
    Advance(120);
    Require(exchange.Retrieve("http://drop/validated-hdr") == 0 && exchange.result == 2);
    Require(exchange.Revalidate(304, {{"Cache-Control", "max-age=600"}}) == 0 && exchange.result == 1);
    Require(sceHttpCacheSetResponseHeader(exchange.request, &uncacheable) == 0);
    Require(ReadAll(exchange.request).empty());
    Require(exchange.Revalidate(304, {{"Cache-Control", "max-age=600"}}) == 0 && exchange.result == 0);
    requireRepeatMiss(exchange.request, "http://drop/validated-hdr");
    exchange.Done();

    Cached(exchange, "http://replace/reval", {{"Cache-Control", "max-age=60"}, {"ETag", "r1"}}, "old");
    Advance(120);
    Require(exchange.Retrieve("http://replace/reval") == 0 && exchange.result == 2);
    exchange.Store(200, {{"Cache-Control", "max-age=600"}}, "fresh");
    Require(ReadAll(exchange.request).empty());
    requireRepeatMiss(exchange.request, "http://replace/reval");
    Require(exchange.Revalidate(304, {{"Cache-Control", "max-age=600"}}) == 0 && exchange.result == 0);
    exchange.Done();
    Require(exchange.Retrieve("http://replace/reval") == 0 && exchange.result == 1);
    Require(exchange.response.contentLength == 5 && ReadAll(exchange.request) == "fresh");
    exchange.Store(200, {{"Cache-Control", "max-age=600"}}, "newer");
    Require(ReadAll(exchange.request).empty());
    requireRepeatMiss(exchange.request, "http://replace/reval");
    Require(exchange.Revalidate(304, {{"Cache-Control", "max-age=600"}}) == 0 && exchange.result == 0);
    exchange.Done();
    Require(exchange.Retrieve("http://replace/reval") == 0 && exchange.result == 1);
    Require(exchange.response.contentLength == 5 && ReadAll(exchange.request) == "newer");
    exchange.Done();

    Cached(exchange, "http://replace/swr", {{"Cache-Control", "max-age=60, stale-while-revalidate=600"}, {"ETag", "rs"}}, "oldswr");
    Advance(120);
    Require(exchange.Retrieve("http://replace/swr") == 0 && exchange.result == 2);
    exchange.Store(200, {{"Cache-Control", "max-age=600"}}, "newswr");
    Require(ReadAll(exchange.request).empty());
    requireRepeatMiss(exchange.request, "http://replace/swr");
    Require(exchange.Revalidate(304, {{"Cache-Control", "max-age=600"}}) == 0 && exchange.result == 0);
    exchange.Done();
    Require(exchange.Retrieve("http://replace/swr") == 0 && exchange.result == 1);
    Require(exchange.response.contentLength == 6 && ReadAll(exchange.request) == "newswr");
    exchange.Done();

    Cached(exchange, "http://replace/validated", {{"Cache-Control", "max-age=60"}, {"ETag", "rv"}}, "oldval");
    Advance(120);
    Require(exchange.Retrieve("http://replace/validated") == 0 && exchange.result == 2);
    Require(exchange.Revalidate(304, {{"Cache-Control", "max-age=600"}}) == 0 && exchange.result == 1);
    exchange.Store(200, {{"Cache-Control", "max-age=600"}}, "newval");
    Require(ReadAll(exchange.request).empty());
    requireRepeatMiss(exchange.request, "http://replace/validated");
    Require(exchange.Revalidate(304, {{"Cache-Control", "max-age=600"}}) == 0 && exchange.result == 0);
    exchange.Done();
    Require(exchange.Retrieve("http://replace/validated") == 0 && exchange.result == 1);
    Require(exchange.response.contentLength == 6 && ReadAll(exchange.request) == "newval");
    exchange.Done();

    Cached(exchange, "http://replace/drop", {{"Cache-Control", "max-age=60"}, {"ETag", "r2"}}, "v1");
    Advance(120);
    Require(exchange.Retrieve("http://replace/drop") == 0 && exchange.result == 2);
    Require(exchange.Revalidate(404, {{"Cache-Control", "max-age=60"}}) == 0 && exchange.result == 0);
    exchange.Store(200, {{"Cache-Control", "max-age=600"}}, "v2");
    Require(ReadAll(exchange.request).empty());
    requireRepeatMiss(exchange.request, "http://replace/drop");
    Require(exchange.Revalidate(304, {{"Cache-Control", "max-age=600"}}) == 0 && exchange.result == 0);
    exchange.Done();
    Require(exchange.Retrieve("http://replace/drop") == 0 && exchange.result == 1);
    Require(exchange.response.contentLength == 2 && ReadAll(exchange.request) == "v2");
    exchange.Done();

    Cached(exchange, "http://replace/keep", {{"Cache-Control", "max-age=60"}, {"ETag", "r3"}}, "v1");
    Advance(120);
    Require(exchange.Retrieve("http://replace/keep") == 0 && exchange.result == 2);
    Require(exchange.Revalidate(200, {{"Cache-Control", "max-age=60"}, {"ETag", "r4"}}) == 0 && exchange.result == 0);
    exchange.Store(200, {{"Cache-Control", "max-age=60"}, {"ETag", "r5"}}, "v5");
    Require(exchange.Revalidate(304, {{"Cache-Control", "max-age=600"}}) == 0 && exchange.result == 1);
    Require(exchange.response.contentLength == 2 && ReadAll(exchange.request) == "v5");
    exchange.Done();

    Require(sceHttpCacheTerm(exchange.cache) == 0);
}

void TestRevalidationPrefixExclusions() {
    Exchange exchange{sceHttpCacheInit(0)};
    Cached(exchange,
           "http://prefix/a",
           {{"Cache-Control", "max-age=60"},
            {"ETag", "e1"},
            {"Content-Type", "text/plain"},
            {"Content-Length", "8"},
            {"X-Content-Type-Options", "nosniff"},
            {"X-WebKit-CSP", "default-src 'self'"},
            {"Content", "old"}},
           "old body");
    Advance(120);
    Require(exchange.Retrieve("http://prefix/a") == 0 && exchange.result == 2);
    Require(exchange.Revalidate(304,
                                {{"Cache-Control", "max-age=600"},
                                 {"Content-Type", "application/json"},
                                 {"content-length", "999"},
                                 {"X-Content-Type-Options", "changed"},
                                 {"X-WebKit-CSP", "changed"},
                                 {"Content", "new"}}) == 0 &&
            exchange.result == 1);
    Require(Value(exchange.response, "Cache-Control") == "max-age=600");
    Require(Value(exchange.response, "Content-Type") == "text/plain");
    Require(Value(exchange.response, "Content-Length") == "8");
    Require(Value(exchange.response, "X-Content-Type-Options") == "nosniff");
    Require(Value(exchange.response, "X-WebKit-CSP") == "default-src 'self'");
    Require(Value(exchange.response, "Content") == "new");
    exchange.Done();
    Require(exchange.Retrieve("http://prefix/a") == 0 && exchange.result == 1);
    Require(Value(exchange.response, "Content-Type") == "text/plain");
    Require(Value(exchange.response, "Content-Length") == "8");
    Require(Value(exchange.response, "X-Content-Type-Options") == "nosniff");
    Require(Value(exchange.response, "X-WebKit-CSP") == "default-src 'self'");
    Require(Value(exchange.response, "Content") == "new");
    exchange.Done();
    Require(sceHttpCacheTerm(exchange.cache) == 0);
}

void TestSystemLifecycle() {
    Require(sceHttpCacheSystemInit("/data/cache") == 0);
    Require(sceHttpCacheSystemInit("/data/other") == 0);
    Require(sceHttpCacheSystemShutdown() == 0);
    std::string longPath(0x401, 'a');
    Require(sceHttpCacheSystemInit(longPath.c_str()) == InvalidValue);
    Require(sceHttpCacheSystemClearAll(longPath.c_str()) == InvalidValue);
}

void TestSystemPathMemory() {
    Require(sceHttpCacheSystemInit(reinterpret_cast<const char*>(0x10)) == InvalidValue);
    Require(sceHttpCacheSystemClearAll(reinterpret_cast<const char*>(0x10)) == InvalidValue);
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t page = info.dwPageSize;
    auto* memory = static_cast<char*>(VirtualAlloc(nullptr, 2 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(memory != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous) != 0);
#else
    const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* memory = static_cast<char*>(mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(memory != MAP_FAILED);
    Require(mprotect(memory + page, page, PROT_NONE) == 0);
#endif
    std::memset(memory, 'a', page);
    const char* unterminated = memory + page - 8;
    Require(sceHttpCacheSystemInit(unterminated) == InvalidValue);
    Require(sceHttpCacheSystemClearAll(unterminated) == InvalidValue);
#ifdef _WIN32
    Require(VirtualFree(memory, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(memory, 2 * page) == 0);
#endif
}

void TestPublicResponses() {
    Exchange exchange{sceHttpCacheInit(0)};
    Require(exchange.Retrieve("http://public/a") == 0 && exchange.result == 0);
    std::vector<Header> headers{{"Cache-Control", "public, max-age=60"}};
    ResponseHeader header{200, 0, headers.size(), headers.data()};
    Require(sceHttpCacheSetCacheSharing(0) == 0);
    Require(sceHttpCacheSetResponseHeader(exchange.request, &header) == 0);
    Require(sceHttpCacheCompleteRequest(exchange.request) == 0);
    exchange.Done();
    Require(exchange.Retrieve("http://public/a") == 0 && exchange.result == 1);
    exchange.Done();
    Require(sceHttpCacheSetCacheSharing(1) == 0);
    exchange.user = 0xfe;
    Cached(exchange, "http://public/b", headers, "shared");
    Require(exchange.Retrieve("http://public/b") == 0 && exchange.result == 1 && ReadAll(exchange.request) == "shared");
    exchange.Done();
    exchange.user = InitialUser;
    Require(exchange.Retrieve("http://public/a") == 0);
    exchange.Done();
    Require(sceHttpCacheClearAll(exchange.cache, 0xfe) == 0);
    RequireMiss(exchange, "http://public/b");
    Require(sceHttpCacheTerm(exchange.cache) == 0);
}

void TestTags() {
    Exchange exchange{sceHttpCacheInit(0)};
    exchange.tag = "alpha";
    Cached(exchange, "http://tags/a", {{"Cache-Control", "max-age=3600"}}, "a");
    exchange.tag = "beta";
    Cached(exchange, "http://tags/b", {{"Cache-Control", "max-age=3600"}}, "b");
    exchange.tag = nullptr;
    Cached(exchange, "http://tags/plain", {{"Cache-Control", "max-age=3600"}}, "p");
    Require(sceHttpCacheClear(exchange.cache, InitialUser, nullptr) == InvalidValue);
    Require(sceHttpCacheClear(exchange.cache, InitialUser, "") == InvalidValue);
    Require(sceHttpCacheClear(9, InitialUser, "alpha") == NotFound);
    Require(sceHttpCacheCreateRequestWithTag(exchange.cache, InitialUser, nullptr) == InvalidValue);
    Require(sceHttpCacheCreateRequestWithTag(exchange.cache, InitialUser, "") == InvalidValue);
    Require(sceHttpCacheCreateRequestWithTag(exchange.cache, InitialUser, "01234567890123456789012345678901") == InvalidValue);
    Require(sceHttpCacheCreateRequestWithTag(9, InitialUser, "alpha") == NotFound);
    Require(sceHttpCacheCreateRequestWithTag(exchange.cache, 5, "alpha") == InvalidUser);
    const std::array<std::uint8_t, 16> target{};
    Require(sceHttpCacheRemoveTag(9, InitialUser, "alpha", target.data()) == NotFound);
    Require(sceHttpCacheRemoveTag(exchange.cache, InitialUser, nullptr, target.data()) == NotFound);
    Require(sceHttpCacheRemoveTag(exchange.cache, InitialUser, "alpha", nullptr) == NotFound);
    Exchange tagged{exchange.cache};
    tagged.tag = "gamma";
    Cached(tagged, "http://tags/remove", {{"Cache-Control", "max-age=3600"}}, "r");
    Request taggedUrl{};
    taggedUrl.url = "http://tags/remove";
    Require(sceHttpCacheRemoveTag(exchange.cache, InitialUser, "gamma", &taggedUrl) == 0);
    Require(sceHttpCacheClear(exchange.cache, InitialUser, "gamma") == 0);
    Require(tagged.Retrieve("http://tags/remove") == 0 && tagged.result == 1);
    tagged.Done();
    Require(exchange.Retrieve("http://tags/a") == 0 && exchange.result == 1);
    exchange.Done();
    Require(sceHttpCacheClear(exchange.cache, InitialUser, "alpha") == 0);
    RequireMiss(exchange, "http://tags/a");
    Require(exchange.Retrieve("http://tags/b") == 0 && exchange.result == 1);
    exchange.Done();
    Require(exchange.Retrieve("http://tags/plain") == 0 && exchange.result == 1);
    exchange.Done();
    Require(sceHttpCacheClear(exchange.cache, -1, "beta") == 0);
    Require(exchange.Retrieve("http://tags/b") == 0 && exchange.result == 1);
    exchange.Done();
    const std::int32_t users[]{InitialUser};
    Require(sceHttpCacheClearAllUserTags(exchange.cache, users, 1) == 0);
    RequireMiss(exchange, "http://tags/b");
    Require(exchange.Retrieve("http://tags/plain") == 0 && exchange.result == 1);
    exchange.Done();
    Require(sceHttpCacheClearAllUserTags(exchange.cache, users, 0) == 0);
    Require(exchange.Retrieve("http://tags/plain") == 0 && exchange.result == 1);
    exchange.Done();
    Require(sceHttpCacheClearAllUserTags(exchange.cache, reinterpret_cast<const std::int32_t*>(0x10), 1) == InvalidValue);
    Require(sceHttpCacheClearAllUserTags(exchange.cache, users, 21) == InvalidValue);
    Require(sceHttpCacheTerm(exchange.cache) == 0);
}

void TestMemoryPool() {
    Exchange exchange{sceHttpCacheInit(0)};
    const int request = sceHttpCacheCreateRequest(exchange.cache, InitialUser);
    Require(request > 0);
    Request query{0, 0, "http://pool/a", 0, nullptr};
    ResponseHeader header{200, 0, 0, nullptr};
    Response response{};
    Request next{};
    std::int32_t result = -1;
    std::size_t size = 7;
    std::array<std::uint8_t, 16> pool;
    pool.fill(0xa5);
    Require(sceHttpCacheRetrieveWithMemoryPool(request + 0x100, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, 0) == NotFound);
    Require(sceHttpCacheRetrieveWithMemoryPool(request, &query, &response, &next, &result, nullptr, nullptr, 0) == InvalidValue);
    Require(sceHttpCacheRetrieveWithMemoryPool(request, nullptr, &response, &next, nullptr, nullptr, &size, 0) == InvalidValue);
    Require(sceHttpCacheRetrieveWithMemoryPool(request, &query, &response, &next, nullptr, nullptr, &size, 0) == InvalidValue);
    query.headerCount = 1;
    Require(sceHttpCacheRetrieveWithMemoryPool(request, &query, &response, &next, &result, nullptr, &size, 0) == InvalidValue && result == -1);
    query.headerCount = 0;
    errno = 71;
    Require(sceHttpCacheRetrieveWithMemoryPool(request, reinterpret_cast<const Request*>(static_cast<std::uintptr_t>(0x10)),
                                               nullptr, nullptr, &result, nullptr, &size, 0) == InvalidValue && errno == 71);
    errno = 71;
    Require(sceHttpCacheRetrieveWithMemoryPool(request, &query, nullptr, nullptr, reinterpret_cast<std::int32_t*>(static_cast<std::uintptr_t>(0x10)),
                                               nullptr, &size, 0) == InvalidValue && errno == 71);
    Require(sceHttpCacheRetrieveWithMemoryPool(request, &query, nullptr, nullptr, &result, nullptr, &size, 0) == 0 && result == 0 && size == 7);
    result = -1;
    Require(sceHttpCacheRetrieveWithMemoryPool(request, &query, nullptr, nullptr, &result, pool.data(), nullptr, pool.size()) == 0 && result == 0);
    Require(pool[0] == 0xa5 && pool[15] == 0xa5);
    result = -1;
    Require(sceHttpCacheRevalidateWithMemoryPool(request + 0x100, nullptr, nullptr, nullptr, nullptr, nullptr, 0) == NotFound);
    Require(sceHttpCacheRevalidateWithMemoryPool(request, &header, &response, &result, nullptr, nullptr, 0) == InvalidValue);
    Require(sceHttpCacheRevalidateWithMemoryPool(request, nullptr, &response, nullptr, nullptr, &size, 0) == InvalidValue);
    Require(sceHttpCacheRevalidateWithMemoryPool(request, &header, &response, nullptr, nullptr, &size, 0) == InvalidValue);
    header.headerCount = 1;
    Require(sceHttpCacheRevalidateWithMemoryPool(request, &header, &response, &result, nullptr, &size, 0) == InvalidValue && result == -1);
    header.headerCount = 0;
    errno = 71;
    Require(sceHttpCacheRevalidateWithMemoryPool(request, reinterpret_cast<const ResponseHeader*>(static_cast<std::uintptr_t>(0x10)),
                                                 nullptr, &result, nullptr, &size, 0) == InvalidValue && errno == 71);
    Require(sceHttpCacheRevalidateWithMemoryPool(request, nullptr, nullptr, &result, nullptr, &size, 0) == 0 && result == 0 && size == 7);
    Require(sceHttpCacheRevalidateWithMemoryPool(request, &header, nullptr, &result, nullptr, &size, 0) == 0 && result == 0 && size == 7);
    const Header maxAge[]{{"Cache-Control", "max-age=600"}};
    const ResponseHeader stored{200, 0, 1, maxAge};
    Require(sceHttpCacheSetResponseHeader(request, &stored) == 0);
    Require(sceHttpCacheSetData(request, "a", 1) == 0 && sceHttpCacheCompleteRequest(request) == 0);
    Require(sceHttpCacheDeleteRequest(request) == 0);
    const int hit = sceHttpCacheCreateRequest(exchange.cache, InitialUser);
    Require(hit > 0);
    result = -1;
    size = 0;
    Require(sceHttpCacheRetrieveWithMemoryPool(hit, &query, nullptr, nullptr, &result, nullptr, &size, 0) == 0 && result == 1);
    Require(size > pool.size());
    std::array<std::uint8_t, 512> hitPool;
    hitPool.fill(0xa5);
    Require(sceHttpCacheRetrieveWithMemoryPool(hit, &query, &response, nullptr, &result, hitPool.data(), &size, hitPool.size()) == 0 && result == 1);
    Require(response.statusCode == 200 && response.contentLength == 1 && response.headerCount == 1);
    Require(response.headers == reinterpret_cast<const Header*>(hitPool.data()));
    Require(std::strcmp(response.headers[0].name, "Cache-Control") == 0);
    Require(std::strcmp(response.headers[0].value, "max-age=600") == 0);
    Require(hitPool.back() == 0);
    result = -1;
    size = 7;
    Require(sceHttpCacheRetrieveWithMemoryPool(hit, &query, nullptr, nullptr, &result, pool.data(), &size, pool.size()) == InvalidValue && result == 1);
    Require(pool[0] == 0xa5 && pool[15] == 0xa5 && size == 7 && ReadAll(hit) == "a");
    Require(sceHttpCacheDeleteRequest(hit) == 0);
    Require(exchange.Retrieve("http://pool/a") == 0 && exchange.result == 1 && ReadAll(exchange.request) == "a");
    exchange.Done();
    Cached(exchange, "http://pool/b", {{"Cache-Control", "max-age=60"}, {"ETag", "b1"}}, "old");
    Advance(120);
    Require(exchange.Retrieve("http://pool/b") == 0 && exchange.result == 2);
    const Header fresh[]{{"Cache-Control", "max-age=600"}, {"ETag", "b2"}};
    const ResponseHeader replaced{200, 0, 2, fresh};
    result = -1;
    Require(sceHttpCacheRevalidateWithMemoryPool(exchange.request, &replaced, nullptr, &result, pool.data(), nullptr, pool.size()) == 0 && result == 0);
    Require(pool[0] == 0xa5 && pool[15] == 0xa5);
    Require(sceHttpCacheSetData(exchange.request, "new", 3) == 0 && sceHttpCacheCompleteRequest(exchange.request) == 0);
    exchange.Done();
    Require(exchange.Retrieve("http://pool/b") == 0 && exchange.result == 1 && ReadAll(exchange.request) == "new");
    exchange.Done();
    Advance(700);
    const int stale = sceHttpCacheCreateRequest(exchange.cache, InitialUser);
    Require(stale > 0);
    const Request queryB{0, 0, "http://pool/b", 0, nullptr};
    result = -1;
    Require(sceHttpCacheRetrieveWithMemoryPool(stale, &queryB, nullptr, &next, &result, pool.data(), &size, pool.size()) == InvalidValue && result == 2);
    Require(pool[0] == 0xa5 && pool[15] == 0xa5 && size == 7 && next.url == nullptr);
    const Header longer[]{{"Cache-Control", "max-age=3600"}};
    const ResponseHeader notModified{304, 0, 1, longer};
    result = -1;
    Require(sceHttpCacheRevalidateWithMemoryPool(stale, &notModified, nullptr, &result, pool.data(), &size, pool.size()) == InvalidValue && result == 1);
    Require(pool[0] == 0xa5 && pool[15] == 0xa5 && size == 7 && ReadAll(stale) == "new");
    Require(sceHttpCacheDeleteRequest(stale) == 0);
    Require(exchange.Retrieve("http://pool/b") == 0 && exchange.result == 1 && ReadAll(exchange.request) == "new");
    exchange.Done();

    Cached(exchange, "http://pool/c", {{"Cache-Control", "max-age=60"}, {"ETag", "c1"}, {"X-Test", "value"}}, "body");
    Advance(120);
    const int sized = sceHttpCacheCreateRequest(exchange.cache, InitialUser);
    Require(sized > 0);
    const Request queryC{0, 0, "http://pool/c", 0, nullptr};
    Require(sceHttpCacheRetrieve(sized, &queryC, &response, &next, &result) == 0 && result == 2);
    const Header refreshed[]{{"Cache-Control", "max-age=3600"}};
    const ResponseHeader refresh{304, 0, 1, refreshed};
    size = 0;
    Require(sceHttpCacheRevalidateWithMemoryPool(sized, &refresh, nullptr, &result, nullptr, &size, 0) == 0 && result == 1);
    Require(size >= 3 * sizeof(Header));
    Require(sceHttpCacheDeleteRequest(sized) == 0);

    Advance(3700);
    const int pooled = sceHttpCacheCreateRequest(exchange.cache, InitialUser);
    Require(pooled > 0);
    Require(sceHttpCacheRetrieve(pooled, &queryC, &response, &next, &result) == 0 && result == 2);
    std::array<std::uint8_t, 512> responsePool;
    responsePool.fill(0xa5);
    Require(sceHttpCacheRevalidateWithMemoryPool(pooled, &refresh, &response, &result, responsePool.data(), &size, responsePool.size()) == 0 && result == 1);
    Require(response.statusCode == 200 && response.contentLength == 4 && response.headerCount == 3);
    Require(response.headers == reinterpret_cast<const Header*>(responsePool.data()));
    Require(std::strcmp(response.headers[0].name, "Cache-Control") == 0);
    Require(std::strcmp(response.headers[0].value, "max-age=3600") == 0);
    Require(std::strcmp(response.headers[2].name, "X-Test") == 0);
    Require(std::strcmp(response.headers[2].value, "value") == 0);
    Require(responsePool.back() == 0);
    Require(sceHttpCacheDeleteRequest(pooled) == 0);

    Cached(exchange, "http://pool/d", {{"Cache-Control", "max-age=60, stale-while-revalidate=600"}, {"ETag", "d1"}}, "data");
    Advance(120);
    const int pooledRevalidation = sceHttpCacheCreateRequest(exchange.cache, InitialUser);
    Require(pooledRevalidation > 0);
    const Request queryD{0, 0, "http://pool/d", 0, nullptr};
    size = 0;
    Require(sceHttpCacheRetrieveWithMemoryPool(pooledRevalidation, &queryD, nullptr, nullptr, &result, nullptr, &size, 0) == 0 && result == 2);
    const std::size_t poolRequired = size;
    std::array<std::uint8_t, 512> revalidationPool;
    revalidationPool.fill(0xa5);
    Response staleResponse{};
    Request revalidationNext{};
    Require(sceHttpCacheRetrieveWithMemoryPool(pooledRevalidation, &queryD, &staleResponse, &revalidationNext, &result,
                                               revalidationPool.data(), &size, revalidationPool.size()) == 0 && result == 2);
    Require(size == poolRequired && revalidationNext.method == 0 && revalidationNext.headerCount == 1);
    Require(std::strcmp(revalidationNext.headers[0].name, "If-None-Match") == 0);
    Require(std::strcmp(revalidationNext.headers[0].value, "d1") == 0);
    Require(std::strcmp(revalidationNext.url, "http://pool/d") == 0);
    const std::size_t nextHeaderSize = revalidationNext.headerCount * sizeof(Header)
        + std::strlen(revalidationNext.headers[0].name) + 1
        + std::strlen(revalidationNext.headers[0].value) + 1;
    const std::size_t nextRequestSize = nextHeaderSize + std::strlen(revalidationNext.url) + 1;
    Require(poolRequired > nextRequestSize);
    Require(staleResponse.statusCode == 200 && staleResponse.contentLength == 4 && staleResponse.headerCount == 4);
    Require(staleResponse.headers == reinterpret_cast<const Header*>(revalidationPool.data() + nextRequestSize));
    Require(std::strcmp(HeaderAt(staleResponse.headers, 0).name, "Cache-Control") == 0);
    Require(std::strcmp(HeaderAt(staleResponse.headers, 2).name, "Warning") == 0);
    Require(std::strcmp(HeaderAt(staleResponse.headers, 2).value, "110 - \"Response is Stale\"") == 0);
    Require(sceHttpCacheDeleteRequest(pooledRevalidation) == 0);
    Require(sceHttpCacheTerm(exchange.cache) == 0);
}

void TestMemoryPoolWriteValidation() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t pageSize = static_cast<std::size_t>(info.dwPageSize);
    auto* guardBase = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    auto* roBase = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(guardBase != nullptr && roBase != nullptr);
    DWORD oldProtect = 0;
    std::memset(guardBase, 0xa5, pageSize);
    std::memset(roBase, 0xa5, pageSize);
    Require(VirtualProtect(guardBase + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
    Require(VirtualProtect(roBase, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
    const long rawPageSize = sysconf(_SC_PAGESIZE);
    const std::size_t pageSize = rawPageSize > 0 ? static_cast<std::size_t>(rawPageSize) : 4096;
    auto* guardBase = static_cast<std::uint8_t*>(mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    auto* roBase = static_cast<std::uint8_t*>(mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(guardBase != MAP_FAILED && roBase != MAP_FAILED);
    std::memset(guardBase, 0xa5, pageSize);
    std::memset(roBase, 0xa5, pageSize);
    Require(mprotect(guardBase + pageSize, pageSize, PROT_NONE) == 0);
    Require(mprotect(roBase, pageSize, PROT_READ) == 0);
#endif
    auto* guard = guardBase + pageSize;
    auto* roReq = reinterpret_cast<Request*>(roBase);
    auto* roResp = reinterpret_cast<Response*>(roBase);
    auto* roSize = reinterpret_cast<std::size_t*>(roBase);
    const auto allSentinel = [](const std::uint8_t* ptr, std::size_t count) {
        for (std::size_t i = 0; i < count; ++i) {
            if (ptr[i] != 0xa5) return false;
        }
        return true;
    };

    Exchange exchange{sceHttpCacheInit(0)};
    Cached(exchange, "http://pool-guard/hit", {{"Cache-Control", "max-age=600"}}, "body");
    const Request hitQuery{0, 0, "http://pool-guard/hit", 0, nullptr};
    std::size_t hitSize = 0;
    std::int32_t result = -1;
    Response response{};
    Request next{};
    const int hitReq = sceHttpCacheCreateRequest(exchange.cache, InitialUser);
    Require(hitReq > 0);
    Require(sceHttpCacheRetrieveWithMemoryPool(hitReq, &hitQuery, nullptr, nullptr, &result, nullptr, &hitSize, 0) == 0 && result == 1);
    Require(hitSize > 0 && hitSize <= pageSize);
    Require(sceHttpCacheDeleteRequest(hitReq) == 0);

    std::array<std::uint8_t, 512> pool{};
    pool.fill(0xa5);
    const int hitRoRespReq = sceHttpCacheCreateRequest(exchange.cache, InitialUser);
    Require(hitRoRespReq > 0);
    errno = 71;
    Require(sceHttpCacheRetrieveWithMemoryPool(hitRoRespReq, &hitQuery, roResp, nullptr, &result, pool.data(), nullptr, pool.size()) == InvalidValue && errno == 71);
    Require(allSentinel(pool.data(), pool.size()) && ReadAll(hitRoRespReq).empty());
    Require(sceHttpCacheDeleteRequest(hitRoRespReq) == 0);

    const int hitGuardReq = sceHttpCacheCreateRequest(exchange.cache, InitialUser);
    Require(hitGuardReq > 0);
    std::memset(guardBase, 0xa5, pageSize);
    errno = 71;
    Require(sceHttpCacheRetrieveWithMemoryPool(hitGuardReq, &hitQuery, &response, nullptr, &result, guard - 8, nullptr, pool.size()) == InvalidValue && errno == 71);
    Require(allSentinel(guard - 8, 8) && ReadAll(hitGuardReq).empty());
    errno = 71;
    Require(sceHttpCacheRetrieveWithMemoryPool(hitGuardReq, &hitQuery, &response, nullptr, &result, guard - hitSize, nullptr, hitSize + 16) == InvalidValue && errno == 71);
    Require(allSentinel(guard - hitSize, hitSize) && ReadAll(hitGuardReq).empty());
    Require(sceHttpCacheRetrieveWithMemoryPool(hitGuardReq, &hitQuery, &response, nullptr, &result, pool.data(), nullptr, hitSize) == 0 && result == 1 && response.contentLength == 4);
    Require(sceHttpCacheDeleteRequest(hitGuardReq) == 0);

    Cached(exchange, "http://pool-guard/reval", {{"Cache-Control", "no-cache, max-age=60"}, {"ETag", "\"r1\""}}, "rev");
    const Request revalQuery{0, 0, "http://pool-guard/reval", 0, nullptr};
    const int revalRoReq = sceHttpCacheCreateRequest(exchange.cache, InitialUser);
    Require(revalRoReq > 0);
    pool.fill(0xa5);
    errno = 71;
    Require(sceHttpCacheRetrieveWithMemoryPool(revalRoReq, &revalQuery, nullptr, roReq, &result, pool.data(), nullptr, pool.size()) == InvalidValue && errno == 71);
    Require(allSentinel(pool.data(), pool.size()));
    std::memset(guardBase, 0xa5, pageSize);
    errno = 71;
    Require(sceHttpCacheRetrieveWithMemoryPool(revalRoReq, &revalQuery, nullptr, &next, &result, guard - 8, nullptr, pool.size()) == InvalidValue && errno == 71);
    Require(allSentinel(guard - 8, 8) && next.url == nullptr);
    Require(sceHttpCacheRetrieveWithMemoryPool(revalRoReq, &revalQuery, nullptr, &next, &result, pool.data(), nullptr, pool.size()) == 0 && result == 2 && next.url != nullptr);
    Require(sceHttpCacheDeleteRequest(revalRoReq) == 0);

    Cached(exchange, "http://pool-guard/swr", {{"Cache-Control", "max-age=60, stale-while-revalidate=600"}, {"ETag", "\"s1\""}}, "swr");
    Cached(exchange, "http://pool-guard/reval-ro", {{"Cache-Control", "max-age=60"}, {"ETag", "\"o1\""}}, "old");
    Advance(120);

    const Request swrQuery{0, 0, "http://pool-guard/swr", 0, nullptr};
    const int swrSizeRoReq = sceHttpCacheCreateRequest(exchange.cache, InitialUser);
    Require(swrSizeRoReq > 0);
    errno = 71;
    Require(sceHttpCacheRetrieveWithMemoryPool(swrSizeRoReq, &swrQuery, nullptr, nullptr, &result, nullptr, roSize, 0) == InvalidValue && errno == 71);
    Require(ReadAll(swrSizeRoReq).empty());
    std::size_t swrTotalSize = 0;
    Require(sceHttpCacheRetrieveWithMemoryPool(swrSizeRoReq, &swrQuery, nullptr, nullptr, &result, nullptr, &swrTotalSize, 0) == 0 && result == 2);
    Require(swrTotalSize > 16 && swrTotalSize <= pool.size() && swrTotalSize <= pageSize);
    Require(sceHttpCacheDeleteRequest(swrSizeRoReq) == 0);

    const int swrShortReq = sceHttpCacheCreateRequest(exchange.cache, InitialUser);
    Require(swrShortReq > 0);
    pool.fill(0xa5);
    next = Request{};
    response = Response{};
    std::size_t untouchedSize = 7;
    errno = 71;
    Require(sceHttpCacheRetrieveWithMemoryPool(swrShortReq, &swrQuery, &response, &next, &result, pool.data(), &untouchedSize, swrTotalSize - 1) == InvalidValue && errno == 71);
    Require(allSentinel(pool.data(), pool.size()) && next.url == nullptr && next.headerCount == 0 && response.headers == nullptr && untouchedSize == 7);
    errno = 71;
    Require(sceHttpCacheRetrieveWithMemoryPool(swrShortReq, &swrQuery, nullptr, &next, &result, pool.data(), &untouchedSize, swrTotalSize) == InvalidValue && errno == 71);
    Require(allSentinel(pool.data(), pool.size()) && next.url == nullptr && next.headerCount == 0);
    Require(sceHttpCacheDeleteRequest(swrShortReq) == 0);

    const int swrReq = sceHttpCacheCreateRequest(exchange.cache, InitialUser);
    Require(swrReq > 0);
    pool.fill(0xa5);
    next = Request{};
    response = Response{};
    errno = 71;
    Require(sceHttpCacheRetrieveWithMemoryPool(swrReq, &swrQuery, roResp, &next, &result, pool.data(), &untouchedSize, swrTotalSize) == InvalidValue && errno == 71);
    Require(allSentinel(pool.data(), pool.size()) && next.url == nullptr && next.headerCount == 0 && ReadAll(swrReq).empty());
    std::memset(guardBase, 0xa5, pageSize);
    errno = 71;
    Require(sceHttpCacheRetrieveWithMemoryPool(swrReq, &swrQuery, &response, &next, &result, guard - (swrTotalSize - 1), &untouchedSize, swrTotalSize) == InvalidValue && errno == 71);
    Require(allSentinel(guard - (swrTotalSize - 1), swrTotalSize - 1) && next.url == nullptr && next.headerCount == 0 && ReadAll(swrReq).empty());
    Require(sceHttpCacheRetrieveWithMemoryPool(swrReq, &swrQuery, &response, &next, &result, pool.data(), &untouchedSize, swrTotalSize) == 0 && result == 2);
    Require(next.headerCount == 1 && response.headerCount == 4);
    Require(sceHttpCacheDeleteRequest(swrReq) == 0);

    const Request revalRoQuery{0, 0, "http://pool-guard/reval-ro", 0, nullptr};
    const int revalPoolReq = sceHttpCacheCreateRequest(exchange.cache, InitialUser);
    Require(revalPoolReq > 0);
    Require(sceHttpCacheRetrieve(revalPoolReq, &revalRoQuery, &response, &next, &result) == 0 && result == 2);
    const Header refreshed[]{{"Cache-Control", "max-age=3600"}};
    const ResponseHeader notModified{304, 0, 1, refreshed};
    pool.fill(0xa5);
    errno = 71;
    Require(sceHttpCacheRevalidateWithMemoryPool(revalPoolReq, &notModified, roResp, &result, pool.data(), nullptr, pool.size()) == InvalidValue && errno == 71);
    Require(allSentinel(pool.data(), pool.size()));
    std::memset(guardBase, 0xa5, pageSize);
    errno = 71;
    Require(sceHttpCacheRevalidateWithMemoryPool(revalPoolReq, &notModified, &response, &result, guard - 8, nullptr, pool.size()) == InvalidValue && errno == 71);
    Require(allSentinel(guard - 8, 8));
    Require(exchange.Retrieve("http://pool-guard/reval-ro") == 0 && exchange.result == 2);
    exchange.Done();
    Require(sceHttpCacheRevalidateWithMemoryPool(revalPoolReq, &notModified, &response, &result, pool.data(), nullptr, pool.size()) == 0 && result == 1);
    Require(sceHttpCacheDeleteRequest(revalPoolReq) == 0);
    Require(sceHttpCacheTerm(exchange.cache) == 0);

#ifdef _WIN32
    Require(VirtualFree(guardBase, 0, MEM_RELEASE) != 0);
    Require(VirtualFree(roBase, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(guardBase, pageSize * 2) == 0);
    Require(munmap(roBase, pageSize) == 0);
#endif
}

void TestTrailingEqualsDirective() {
    Exchange exchange{sceHttpCacheInit(0)};
    Cached(exchange, "http://trailing-eq/hit", {{"Cache-Control", "max-age=60="}, {"ETag", "\"t1\""}}, "ok");
    Require(exchange.Retrieve("http://trailing-eq/hit") == 0 && exchange.result == 1);
    Require(ReadAll(exchange.request) == "ok");
    exchange.Done();
    Advance(120);
    Require(exchange.Retrieve("http://trailing-eq/hit") == 0 && exchange.result == 2);
    exchange.Done();
    Cached(exchange, "http://trailing-eq/ignored", {{"Cache-Control", "max-age=60=1"}}, "ignored");
    RequireMiss(exchange, "http://trailing-eq/ignored");
    Require(sceHttpCacheTerm(exchange.cache) == 0);
}

void TestCacheInfoAndPoolRequest() {
    const int cache = sceHttpCacheInit(0);
    Require(sceHttpCacheEnableCacheInfo(false) == 0);
    Require(sceHttpCacheClearCacheInfo(InitialUser) == CacheInfoDisabled);
    Require(sceHttpCacheUnregisterCacheInfoUrl("http://disabled/") == CacheInfoDisabled);
    Require(sceHttpCacheEnableCacheInfo(true) == 0);
    Require(sceHttpCacheClearCacheInfo(5) == InvalidUser);
    Require(sceHttpCacheClearCacheInfo(InitialUser) == 0);
    Require(sceHttpCacheUnregisterCacheInfoUrl(nullptr) == InvalidValue);
    Require(sceHttpCacheUnregisterCacheInfoUrl("http://enabled/") == 0);
    errno = 71;
    Require(sceHttpCacheUnregisterCacheInfoUrl(reinterpret_cast<const char*>(static_cast<std::uintptr_t>(0x10))) == 0 && errno == 71);
    Request target{};
    char url[] = "http://tags/";
    target.url = url;
    Require(sceHttpCacheRemoveTag(cache, InitialUser, "alpha", &target) == 0);
    Request noUrl{};
    Require(sceHttpCacheRemoveTag(cache, InitialUser, "alpha", &noUrl) == InvalidValue);
    Require(sceHttpCacheRemoveTag(cache, InitialUser, "", &target) == InvalidValue);
    errno = 71;
    Require(sceHttpCacheRemoveTag(cache, InitialUser, "alpha", reinterpret_cast<const void*>(static_cast<std::uintptr_t>(0x10))) == InvalidValue && errno == 71);
    const int request = sceHttpCacheCreateRequest(cache, InitialUser);
    Require(request > 0);
    Request query{};
    query.url = "http://pool-request/";
    std::int32_t result = -1;
    Response response{};
    Request next{};
    std::size_t size = 0;
    std::array<std::uint8_t, 256> pool{};
    Require(sceHttpCacheRetrieveWithMemoryPool(request, &query, &response, &next, &result, nullptr, &size, 0) == 0 && result == 0);
    Require(sceHttpCacheRetrieveWithMemoryPool(request, &query, nullptr, nullptr, &result, pool.data(), nullptr, pool.size()) == 0);
    Require(sceHttpCacheDeleteRequest(request) == 0);
    Require(sceHttpCacheEnableCacheInfo(false) == 0);
    Require(sceHttpCacheTerm(cache) == 0);
}

}

int main() {
    TestWithoutCache();
    TestRequests();
    TestCacheArguments();
    TestCacheLimit();
    TestStoreAndHit();
    TestLifetimeOrder();
    TestRevalidation();
    TestReplacementReadsFromStart();
    TestDropAndReplaceState();
    TestRevalidationPrefixExclusions();
    TestSystemLifecycle();
    TestSystemPathMemory();
    TestPublicResponses();
    TestTags();
    TestMemoryPool();
    TestMemoryPoolWriteValidation();
    TestTrailingEqualsDirective();
    TestCacheInfoAndPoolRequest();
    {
        const int cache = sceHttpCacheInit(0);
        Require(cache > 0);
        const int request = sceHttpCacheCreateRequest(cache, InitialUser);
        Require(request > 0);
        std::int32_t result = 0;
        Response response{};
        Request next{};
        errno = 71;
        Require(sceHttpCacheRetrieve(request, reinterpret_cast<const Request*>(static_cast<std::uintptr_t>(0x10)),
                                     &response, &next, &result) == InvalidValue && errno == 71);
        Request badUrlRequest{};
        badUrlRequest.method = 1;
        badUrlRequest.url = reinterpret_cast<const char*>(static_cast<std::uintptr_t>(0x10));
        errno = 71;
        Require(sceHttpCacheRetrieve(request, &badUrlRequest, &response, &next, &result) == InvalidValue && errno == 71);
        Request nullUrlRequest{};
        nullUrlRequest.method = 0;
        result = 7;
        errno = 71;
        Require(Faults([&] { sceHttpCacheRetrieve(request, &nullUrlRequest, &response, &next, &result); }, "sceHttpCacheRetrieve"));
        Require(errno == 71 && result == 7);
        result = 0;
        Request goodRequest{};
        goodRequest.method = 0;
        goodRequest.url = "https://example.com/item";
        errno = 71;
        Require(sceHttpCacheRetrieve(request, &goodRequest, &response, &next,
                                     reinterpret_cast<std::int32_t*>(static_cast<std::uintptr_t>(0x10))) == InvalidValue && errno == 71);
        errno = 71;
        Require(sceHttpCacheSetData(request, reinterpret_cast<const void*>(static_cast<std::uintptr_t>(0x10)), 16) == 0 && errno == 71);
        Require(sceHttpCacheRetrieve(request, &goodRequest, &response, &next, &result) == 0 && result == 0);
        ResponseHeader pendingHeader{};
        pendingHeader.statusCode = 200;
        Header cacheHeaders[] = {{"Cache-Control", "max-age=60"}};
        pendingHeader.headerCount = 1;
        pendingHeader.headers = cacheHeaders;
        Require(sceHttpCacheSetResponseHeader(request, &pendingHeader) == 0);
        errno = 71;
        Require(sceHttpCacheSetData(request, reinterpret_cast<const void*>(static_cast<std::uintptr_t>(0x10)), 16) == InvalidValue && errno == 71);
        const char sampleByte = 'x';
        errno = 71;
        Require(sceHttpCacheSetData(request, &sampleByte, std::numeric_limits<std::size_t>::max()) == InvalidValue && errno == 71);
        Require(sceHttpCacheSetData(request, "ok", 2) == 0);
        Require(sceHttpCacheCompleteRequest(request) == 0);
        const int hitRequest = sceHttpCacheCreateRequest(cache, InitialUser);
        Require(hitRequest > 0);
        Require(sceHttpCacheRetrieve(hitRequest, &goodRequest,
                                     reinterpret_cast<Response*>(static_cast<std::uintptr_t>(0x10)),
                                     &next, &result) == InvalidValue);
        Require(sceHttpCacheRetrieve(hitRequest, &goodRequest, &response, &next, &result) == 0 && result == 1);
        errno = 71;
        Require(sceHttpCacheReadData(hitRequest, 2, reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x10))) == InvalidValue && errno == 71);
        Require(ReadAll(hitRequest) == "ok");
        Require(sceHttpCacheDeleteRequest(hitRequest) == 0);
        Quota badCountQuota{};
        badCountQuota.count = 0xFFFFFFFFu;
        badCountQuota.entries = reinterpret_cast<const QuotaEntry*>(static_cast<std::uintptr_t>(0x10));
        errno = 71;
        Require(sceHttpCacheSetQuota(cache, &badCountQuota) == InvalidValue && errno == 71);
        Quota badEntriesQuota{};
        badEntriesQuota.count = 1;
        badEntriesQuota.entries = reinterpret_cast<const QuotaEntry*>(static_cast<std::uintptr_t>(0x10));
        errno = 71;
        Require(sceHttpCacheSetQuota(cache, &badEntriesQuota) == InvalidValue && errno == 71);
        QuotaEntry badNameEntry{};
        badNameEntry.name = reinterpret_cast<const char*>(static_cast<std::uintptr_t>(0x10));
        Quota badNameQuota{};
        badNameQuota.count = 1;
        badNameQuota.entries = &badNameEntry;
        errno = 71;
        Require(sceHttpCacheSetQuota(cache, &badNameQuota) == InvalidValue && errno == 71);
        errno = 71;
        Require(sceHttpCacheSetQuota(cache, reinterpret_cast<const Quota*>(static_cast<std::uintptr_t>(0x10))) == InvalidValue && errno == 71);
        Require(sceHttpCacheDeleteRequest(request) == 0);
        Require(sceHttpCacheTerm(cache) == 0);
    }
    return 0;
}
