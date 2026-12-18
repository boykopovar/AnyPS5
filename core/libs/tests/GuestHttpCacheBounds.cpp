#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceHttpCache/libSceHttpCache.hpp"
#include "prx/libSceUserService/libSceUserService.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int kErrNotFound = static_cast<int>(0x817a0011u);
constexpr int kErrInvalidValue = static_cast<int>(0x817a0012u);
constexpr std::int32_t kInitialUser = 0x10000000;
constexpr std::int32_t kMethodGet = 0;
constexpr std::int32_t kResultMiss = 0;
constexpr std::int32_t kResultHit = 1;
constexpr std::int32_t kResultRevalidate = 2;
constexpr std::uint8_t kSentinel = 0xA5;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "HttpCache bounds check failed at line %u\n", location.line());
        std::abort();
    }
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

struct GuardSpan {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    GuardSpan() {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(static_cast<std::byte*>(region) + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        Require(mprotect(static_cast<std::byte*>(region) + pageSize, pageSize, PROT_NONE) == 0);
        base = static_cast<std::byte*>(region);
#endif
        std::memset(base, kSentinel, pageSize);
    }

    ~GuardSpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    GuardSpan(const GuardSpan&) = delete;
    GuardSpan& operator=(const GuardSpan&) = delete;

    std::byte* Guard() const {
        return base + pageSize;
    }
};

struct ReadOnlyPage {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    explicit ReadOnlyPage(const void* initialData, std::size_t initialSize) {
        Require(initialSize <= pageSize);
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        base = static_cast<std::byte*>(region);
        std::memset(base, kSentinel, pageSize);
        if (initialData && initialSize > 0) std::memcpy(base, initialData, initialSize);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        void* region = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        base = static_cast<std::byte*>(region);
        std::memset(base, kSentinel, pageSize);
        if (initialData && initialSize > 0) std::memcpy(base, initialData, initialSize);
        Require(mprotect(base, pageSize, PROT_READ) == 0);
#endif
    }

    ~ReadOnlyPage() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize);
#endif
    }

    ReadOnlyPage(const ReadOnlyPage&) = delete;
    ReadOnlyPage& operator=(const ReadOnlyPage&) = delete;
};

char* PlaceStringEndingAtGuard(GuardSpan& span, const char* text) {
    const std::size_t len = std::strlen(text) + 1;
    Require(len <= span.pageSize);
    auto* dst = reinterpret_cast<char*>(span.Guard() - len);
    std::memcpy(dst, text, len);
    return dst;
}

char* PlaceUnterminatedStringAtGuard(GuardSpan& span, std::size_t prefixLen) {
    Require(prefixLen > 0 && prefixLen <= span.pageSize);
    auto* dst = reinterpret_cast<char*>(span.Guard() - prefixLen);
    std::memset(dst, 'a', prefixLen);
    return dst;
}

}

int main() {
    GuardSpan span;
    const std::uint32_t sentinel32 = 0x11223344u;
    ReadOnlyPage roPage(&sentinel32, sizeof(sentinel32));
    auto* roInt = reinterpret_cast<std::int32_t*>(roPage.base);
    auto* roSize = reinterpret_cast<std::size_t*>(roPage.base);
    auto* roResp = reinterpret_cast<HttpCacheResponse*>(roPage.base);
    auto* roReq = reinterpret_cast<HttpCacheRequest*>(roPage.base);

    Require(sceHttpCacheSystemInit(nullptr) == kErrInvalidValue);
    Require(sceHttpCacheSystemInit(reinterpret_cast<const char*>(span.Guard())) == kErrInvalidValue);
    Require(sceHttpCacheSystemInit(PlaceUnterminatedStringAtGuard(span, 5)) == kErrInvalidValue);
    Require(sceHttpCacheSystemInit(PlaceStringEndingAtGuard(span, "/savedata0/hc")) == 0);

    const int cacheId = sceHttpCacheInit(0);
    Require(cacheId > 0);

    Require(sceHttpCacheCreateRequestWithTag(cacheId, kInitialUser, nullptr) == kErrInvalidValue);
    Require(sceHttpCacheCreateRequestWithTag(cacheId, kInitialUser, reinterpret_cast<const char*>(span.Guard())) == kErrInvalidValue);
    Require(sceHttpCacheCreateRequestWithTag(cacheId, kInitialUser, PlaceUnterminatedStringAtGuard(span, 4)) == kErrInvalidValue);
    const int taggedReq = sceHttpCacheCreateRequestWithTag(cacheId, kInitialUser, PlaceStringEndingAtGuard(span, "tag1"));
    Require(taggedReq > 0);
    Require(sceHttpCacheDeleteRequest(taggedReq) == 0);

    Require(sceHttpCacheClear(cacheId, kInitialUser, nullptr) == kErrInvalidValue);
    Require(sceHttpCacheClear(cacheId, kInitialUser, reinterpret_cast<const char*>(span.Guard())) == kErrInvalidValue);
    Require(sceHttpCacheClear(cacheId, kInitialUser, PlaceUnterminatedStringAtGuard(span, 3)) == kErrInvalidValue);
    Require(sceHttpCacheClear(cacheId, kInitialUser, PlaceStringEndingAtGuard(span, "tag1")) == 0);

    Require(sceHttpCacheClearAllUserTags(cacheId, reinterpret_cast<const std::int32_t*>(span.Guard()), 1) == kErrInvalidValue);
    Require(sceHttpCacheClearAllUserTags(cacheId, reinterpret_cast<const std::int32_t*>(span.Guard() - 2), 1) == kErrInvalidValue);
    auto* exactUser = reinterpret_cast<std::int32_t*>(span.Guard() - sizeof(std::int32_t));
    *exactUser = kInitialUser;
    Require(sceHttpCacheClearAllUserTags(cacheId, exactUser, 1) == 0);

    const int reqId = sceHttpCacheCreateRequest(cacheId, kInitialUser);
    Require(reqId > 0);

    std::int32_t result = 0;
    HttpCacheResponse response{};
    HttpCacheRequest nextReq{};

    Require(sceHttpCacheRetrieve(reqId, nullptr, &response, &nextReq, &result) == kErrInvalidValue);
    Require(sceHttpCacheRetrieve(reqId, reinterpret_cast<const HttpCacheRequest*>(span.Guard()), &response, &nextReq, &result) == kErrInvalidValue);
    Require(sceHttpCacheRetrieve(reqId, reinterpret_cast<const HttpCacheRequest*>(span.Guard() - (sizeof(HttpCacheRequest) - 1)), &response, &nextReq, &result) == kErrInvalidValue);

    const char* validUrl = "http://example.invalid/item";
    HttpCacheRequest badUrlReq{kMethodGet, 0, reinterpret_cast<const char*>(span.Guard()), 0, nullptr};
    Require(sceHttpCacheRetrieve(reqId, &badUrlReq, &response, &nextReq, &result) == kErrInvalidValue);

    badUrlReq.url = PlaceUnterminatedStringAtGuard(span, 6);
    Require(sceHttpCacheRetrieve(reqId, &badUrlReq, &response, &nextReq, &result) == kErrInvalidValue);

    const HttpCacheHeader badHdr{PlaceUnterminatedStringAtGuard(span, 4), "value"};
    HttpCacheRequest badHdrReq{kMethodGet, 0, validUrl, 1, &badHdr};
    Require(sceHttpCacheRetrieve(reqId, &badHdrReq, &response, &nextReq, &result) == kErrInvalidValue);

    HttpCacheRequest badHdrArrReq{kMethodGet, 0, validUrl, 1, reinterpret_cast<const HttpCacheHeader*>(span.Guard() - (sizeof(HttpCacheHeader) - 1))};
    Require(sceHttpCacheRetrieve(reqId, &badHdrArrReq, &response, &nextReq, &result) == kErrInvalidValue);

    GuardSpan urlSpan;
    const char* exactUrl = PlaceStringEndingAtGuard(urlSpan, validUrl);
    auto* exactReq = reinterpret_cast<HttpCacheRequest*>(span.Guard() - sizeof(HttpCacheRequest));
    exactReq->method = kMethodGet;
    exactReq->reserved = 0;
    exactReq->url = exactUrl;
    exactReq->headerCount = 0;
    exactReq->headers = nullptr;

    Require(sceHttpCacheRetrieve(reqId, exactReq, &response, &nextReq, nullptr) == kErrInvalidValue);
    Require(sceHttpCacheRetrieve(reqId, exactReq, &response, &nextReq, reinterpret_cast<std::int32_t*>(span.Guard() - 2)) == kErrInvalidValue);
    Require(sceHttpCacheRetrieve(reqId, exactReq, &response, &nextReq, roInt) == kErrInvalidValue);

    result = 0;
    Require(sceHttpCacheRetrieve(reqId, exactReq, &response, &nextReq, &result) == 0 && result == kResultMiss);

    const HttpCacheHeader storeHeaders[] = {
        {"Cache-Control", "max-age=60"},
        {"Content-Length", "5"},
    };
    HttpCacheResponseHeader badRespHdr{200, 0, 1, reinterpret_cast<const HttpCacheHeader*>(span.Guard() - 1)};
    Require(sceHttpCacheSetResponseHeader(reqId, nullptr) == kErrInvalidValue);
    Require(sceHttpCacheSetResponseHeader(reqId, reinterpret_cast<const HttpCacheResponseHeader*>(span.Guard() - (sizeof(HttpCacheResponseHeader) - 1))) == kErrInvalidValue);
    Require(sceHttpCacheSetResponseHeader(reqId, &badRespHdr) == kErrInvalidValue);

    HttpCacheResponseHeader validRespHdr{200, 0, 2, storeHeaders};
    Require(sceHttpCacheSetResponseHeader(reqId, &validRespHdr) == 0);

    Require(sceHttpCacheSetData(reqId, nullptr, 5) == kErrInvalidValue);
    Require(sceHttpCacheSetData(reqId, span.Guard() - 2, 5) == kErrInvalidValue);
    const char payload[] = "hello";
    Require(sceHttpCacheSetData(reqId, payload, sizeof(payload) - 1) == 0);
    Require(sceHttpCacheCompleteRequest(reqId) == 0);

    const int hitReq = sceHttpCacheCreateRequest(cacheId, kInitialUser);
    Require(hitReq > 0);
    HttpCacheRequest hitInput{kMethodGet, 0, validUrl, 0, nullptr};

    Require(sceHttpCacheRetrieve(hitReq, &hitInput, roResp, &nextReq, &result) == kErrInvalidValue);
    Require(sceHttpCacheRetrieve(hitReq, &hitInput, reinterpret_cast<HttpCacheResponse*>(span.Guard() - (sizeof(HttpCacheResponse) - 1)), &nextReq, &result) == kErrInvalidValue);

    errno = 71;
    std::size_t requiredSize = 0;
    Require(sceHttpCacheRetrieveWithMemoryPool(hitReq, &hitInput, &response, &nextReq, roInt, nullptr, &requiredSize, 0) == kErrInvalidValue && errno == 71);
    errno = 71;
    Require(sceHttpCacheRetrieveWithMemoryPool(hitReq, &hitInput, &response, &nextReq, &result, nullptr, roSize, 0) == kErrInvalidValue && errno == 71);
    errno = 71;
    Require(sceHttpCacheRetrieveWithMemoryPool(hitReq, &hitInput, &response, &nextReq, &result, nullptr, &requiredSize, 0) == 0 && errno == 71 && result == kResultHit && requiredSize > 0);

    std::vector<std::byte> smallPool(requiredSize);
    errno = 71;
    Require(sceHttpCacheRetrieveWithMemoryPool(hitReq, &hitInput, &response, &nextReq, &result, roPage.base, &requiredSize, roPage.pageSize) == kErrInvalidValue && errno == 71);
    errno = 71;
    Require(sceHttpCacheRetrieveWithMemoryPool(hitReq, &hitInput, roResp, &nextReq, &result, smallPool.data(), &requiredSize, smallPool.size()) == kErrInvalidValue && errno == 71);
    errno = 71;
    Require(sceHttpCacheRetrieveWithMemoryPool(hitReq, &hitInput, &response, &nextReq, &result, smallPool.data(), &requiredSize, smallPool.size()) == 0 && errno == 71 && result == kResultHit && response.contentLength == 5);

    Require(sceHttpCacheReadData(hitReq, 5, nullptr) == kErrInvalidValue);
    Require(sceHttpCacheReadData(hitReq, 5, span.Guard() - 2) == kErrInvalidValue);
    Require(sceHttpCacheReadData(hitReq, 5, roPage.base) == kErrInvalidValue);
    auto* exactRead = reinterpret_cast<char*>(span.Guard() - 5);
    Require(sceHttpCacheReadData(hitReq, 5, exactRead) == 5 && std::memcmp(exactRead, "hello", 5) == 0);

    const HttpCacheHeader revalReqHdrs[] = {
        {"Cache-Control", "no-cache"},
        {"ETag", "\"v1\""},
        {"Last-Modified", "Wed, 21 Oct 2015 07:28:00 GMT"},
        {"Content-Length", "5"},
    };
    const int revalReq = sceHttpCacheCreateRequest(cacheId, kInitialUser);
    Require(revalReq > 0);
    HttpCacheRequest revalMiss{kMethodGet, 0, "http://example.invalid/reval", 0, nullptr};
    Require(sceHttpCacheRetrieve(revalReq, &revalMiss, &response, &nextReq, &result) == 0 && result == kResultMiss);
    HttpCacheResponseHeader revalStore{200, 0, 4, revalReqHdrs};
    Require(sceHttpCacheSetResponseHeader(revalReq, &revalStore) == 0);
    Require(sceHttpCacheSetData(revalReq, payload, 5) == 0);
    Require(sceHttpCacheCompleteRequest(revalReq) == 0);

    const int revalHitReq = sceHttpCacheCreateRequest(cacheId, kInitialUser);
    Require(revalHitReq > 0);
    HttpCacheRequest revalCheck{kMethodGet, 0, "http://example.invalid/reval", 0, nullptr};
    Require(sceHttpCacheRetrieve(revalHitReq, &revalCheck, &response, roReq, &result) == kErrInvalidValue);
    Require(sceHttpCacheRetrieve(revalHitReq, &revalCheck, &response, &nextReq, &result) == 0 && result == kResultRevalidate);

    HttpCacheResponseHeader reval304{304, 0, 4, revalReqHdrs};
    errno = 71;
    Require(sceHttpCacheRevalidate(revalHitReq, nullptr, &response, &result) == kErrInvalidValue && errno == 71);
    errno = 71;
    Require(sceHttpCacheRevalidate(revalHitReq, &reval304, &response, roInt) == kErrInvalidValue && errno == 71);
    errno = 71;
    Require(sceHttpCacheRevalidate(revalHitReq, &reval304, roResp, &result) == kErrInvalidValue && errno == 71);
    errno = 71;
    Require(sceHttpCacheRevalidateWithMemoryPool(revalHitReq, &reval304, &response, &result, nullptr, roSize, 0) == kErrInvalidValue && errno == 71);

    Require(sceHttpCacheDeleteRequest(revalHitReq) == 0);
    Require(sceHttpCacheDeleteRequest(revalReq) == 0);
    Require(sceHttpCacheDeleteRequest(hitReq) == 0);
    Require(sceHttpCacheDeleteRequest(reqId) == 0);
    Require(sceHttpCacheTerm(cacheId) == 0);
    Require(sceHttpCacheTerm(cacheId) == kErrNotFound);
    return 0;
}
