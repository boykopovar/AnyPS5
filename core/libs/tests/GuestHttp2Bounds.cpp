#include "prx/libSceHttp2/include/Http2.hpp"
#include "prx/libSceSsl/include/Ssl.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int kOk = 0;
constexpr int kErrNotFound = static_cast<int>(0x817B1025);
constexpr int kErrNetwork = static_cast<int>(0x80431063);
constexpr int kErrInvalidId = static_cast<int>(0x817B1100);
constexpr int kErrOutOfSize = static_cast<int>(0x817B1104);
constexpr int kErrInvalidValue = static_cast<int>(0x817B11FE);
constexpr int kErrHttpInvalidValue = static_cast<int>(0x804311FE);
constexpr int kErrInvalidUrl = static_cast<int>(0x80433060);
constexpr int kErrTooSmallPool = static_cast<int>(0x817B121D);
constexpr int kErrNullPointer = static_cast<int>(0x817B1225);
constexpr int kErrSslInvalidId = static_cast<int>(0x8095F006);
constexpr int kSavedErrno = 73;

void Check(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "HTTP2 bounds check failed at line %d\n", line);
    std::abort();
}

#define Require(cond) Check((cond), __LINE__)

#define RequireErrno(call, expected)   \
    do {                               \
        errno = kSavedErrno;           \
        Require((call) == (expected)); \
        Require(errno == kSavedErrno); \
    } while (0)

struct GuardSpan {
    void* base = nullptr;
    std::size_t mappedSize = 0;
    std::size_t pageSize = 0;
    char* page = nullptr;

    GuardSpan() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? info.dwPageSize : 4096;
        mappedSize = pageSize * 2;
        base = VirtualAlloc(nullptr, mappedSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(base != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(static_cast<char*>(base) + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
        const long sysPage = sysconf(_SC_PAGESIZE);
        pageSize = sysPage > 0 ? static_cast<std::size_t>(sysPage) : 4096;
        mappedSize = pageSize * 2;
        base = mmap(nullptr, mappedSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(base != MAP_FAILED);
        Require(mprotect(static_cast<char*>(base) + pageSize, pageSize, PROT_NONE) == 0);
#endif
        page = static_cast<char*>(base);
        std::memset(page, 0x5A, pageSize);
    }

    ~GuardSpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, mappedSize);
#endif
    }

    char* end() const { return page + pageSize; }
};

struct ReadOnlySpan {
    void* base = nullptr;
    std::size_t pageSize = 0;

    explicit ReadOnlySpan(std::uint8_t fill) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? info.dwPageSize : 4096;
        base = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(base != nullptr);
        std::memset(base, fill, pageSize);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        const long sysPage = sysconf(_SC_PAGESIZE);
        pageSize = sysPage > 0 ? static_cast<std::size_t>(sysPage) : 4096;
        base = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(base != MAP_FAILED);
        std::memset(base, fill, pageSize);
        Require(mprotect(base, pageSize, PROT_READ) == 0);
#endif
    }

    ~ReadOnlySpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize);
#endif
    }

    char* ptr() const { return static_cast<char*>(base); }
};

void APS5_VABI TextCallback(std::int32_t, const char*, std::uint32_t, void*) {}
void APS5_VABI DataCallback(std::int32_t, const void*, std::size_t, std::uint32_t, void*) {}
void APS5_VABI CloseCallback(std::int32_t, const std::uint16_t*, const char*, std::uint32_t, void*) {}
void APS5_VABI ErrorCallback(std::int32_t, std::int32_t, void*) {}

void SetDisconnectedEnv(const char* value) {
#ifdef _WIN32
    _putenv_s("APS5_NET_DISCONNECTED", value ? value : "");
#else
    if (value && value[0] != '\0') {
        setenv("APS5_NET_DISCONNECTED", value, 1);
    } else {
        unsetenv("APS5_NET_DISCONNECTED");
    }
#endif
}

}

int main() {
    GuardSpan span;
    ReadOnlySpan ro(0x3C);

    Require(sceHttp2Init(1, 0, 0x10000, 4) == kErrSslInvalidId);
    Require(sceHttp2Init(1, 1, 0x10000, 0) == kErrInvalidValue);
    Require(sceHttp2CreateCookieBox(0xFFFF) == kErrTooSmallPool);

    const int ssl = sceSslInit_nid_postfix(0x80000);
    Require(ssl > 0);
    const int ctx = sceHttp2Init(1, ssl, 0x80000, 4);
    Require(ctx > 0);
    const int tmpl = sceHttp2CreateTemplate(ctx, "bounds-agent", 3, 0);
    Require(tmpl > 0);
    const int box = sceHttp2CreateCookieBox(0x10000);
    Require(box > 0);

    RequireErrno(sceHttp2GetMemoryPoolStats(ctx, nullptr), kErrNullPointer);
    RequireErrno(sceHttp2GetMemoryPoolStats(-1, nullptr), kErrNullPointer);
    RequireErrno(sceHttp2GetMemoryPoolStats(ctx, reinterpret_cast<Http2MemoryPoolStats*>(span.end() - 8)), kErrNullPointer);
    RequireErrno(sceHttp2GetMemoryPoolStats(ctx, reinterpret_cast<Http2MemoryPoolStats*>(ro.ptr())), kErrNullPointer);

    Http2MemoryPoolStats poolStats{};
    std::memset(&poolStats, 0x7F, sizeof(poolStats));
    Require(sceHttp2GetMemoryPoolStats(-1, &poolStats) == kErrInvalidId);
    Require(poolStats.pool_size == 0 && poolStats.max_inuse_size == 0 && poolStats.current_inuse_size == 0 && poolStats.reserved == 0);
    Require(sceHttp2GetMemoryPoolStats(ctx, &poolStats) == kOk);
    Require(poolStats.pool_size == 0x80000);
    Require(poolStats.max_inuse_size == 0x1640 && poolStats.current_inuse_size == 0x1640 && poolStats.reserved == 0);

    RequireErrno(sceHttp2GetAuthEnabled(tmpl, reinterpret_cast<int*>(span.end() - 2)), kErrNullPointer);
    RequireErrno(sceHttp2GetAuthEnabled(tmpl, reinterpret_cast<int*>(ro.ptr())), kErrNullPointer);
    RequireErrno(sceHttp2GetAutoRedirect(tmpl, nullptr), kErrInvalidValue);
    RequireErrno(sceHttp2GetAutoRedirect(tmpl, reinterpret_cast<int*>(span.end() - 2)), kErrNullPointer);
    RequireErrno(sceHttp2GetAutoRedirect(tmpl, reinterpret_cast<int*>(ro.ptr())), kErrNullPointer);

    RequireErrno(sceHttp2GetCookieBox(tmpl, nullptr), kErrNullPointer);
    RequireErrno(sceHttp2GetCookieBox(tmpl, reinterpret_cast<int*>(span.end() - 2)), kErrNullPointer);
    RequireErrno(sceHttp2GetCookieBox(tmpl, reinterpret_cast<int*>(ro.ptr())), kErrNullPointer);
    int outBox = 999;
    Require(sceHttp2GetCookieBox(tmpl, &outBox) == kErrNotFound);
    Require(outBox == 0);
    Require(sceHttp2SetCookieBox(tmpl, box) == kOk);
    Require(sceHttp2GetCookieBox(tmpl, &outBox) == kOk);
    Require(outBox == box);

    std::memset(span.page, 0x5A, span.pageSize);
    char* const urlSplit = span.end() - 4;
    std::memcpy(urlSplit, "http", 4);
    const char cookieVal[] = "sid=abc; Path=/; Domain=example.com";
    RequireErrno(sceHttp2AddCookie(box, urlSplit, cookieVal, sizeof(cookieVal) - 1), kErrInvalidValue);

    char* const cookieSplit = span.end() - 4;
    std::memcpy(cookieSplit, "sid=", 4);
    RequireErrno(sceHttp2AddCookie(box, "https://example.com/", cookieSplit, 8), kErrInvalidValue);
    RequireErrno(sceHttp2AddCookie(box, "https://example.com/", span.page, ~std::size_t{0}), kErrInvalidValue);
    Require(sceHttp2AddCookie(box, "https://example.com/", cookieVal, sizeof(cookieVal) - 1) == kOk);

    RequireErrno(sceHttp2GetCookie(box, urlSplit, nullptr, reinterpret_cast<std::size_t*>(span.page), 0), kErrInvalidValue);
    RequireErrno(sceHttp2GetCookie(box, "https://example.com/", nullptr, reinterpret_cast<std::size_t*>(span.end() - 2), 0), kErrInvalidValue);
    RequireErrno(sceHttp2GetCookie(box, "https://example.com/", nullptr, reinterpret_cast<std::size_t*>(ro.ptr()), 0), kErrInvalidValue);

    std::size_t reqSize = 0;
    Require(sceHttp2GetCookie(box, "https://example.com/", nullptr, &reqSize, 0) == kOk);
    Require(reqSize > 4);

    char cookieBuf[128]{};
    RequireErrno(sceHttp2GetCookie(box, "https://example.com/", ro.ptr(), &reqSize, 1), kErrInvalidValue);
    RequireErrno(sceHttp2GetCookie(box, "https://example.com/", span.end(), &reqSize, 1), kErrInvalidValue);
    char tiny = 'x';
    Require(sceHttp2GetCookie(box, "https://example.com/", &tiny, &reqSize, 1) == kErrOutOfSize);
    Require(tiny == '\0');
    RequireErrno(sceHttp2GetCookie(box, "https://example.com/", span.end() - 2, &reqSize, reqSize), kErrInvalidValue);
    RequireErrno(sceHttp2GetCookie(box, "https://example.com/", cookieBuf, reinterpret_cast<std::size_t*>(span.end() - 2), sizeof(cookieBuf)), kErrInvalidValue);
    RequireErrno(sceHttp2GetCookie(box, "https://example.com/", cookieBuf, reinterpret_cast<std::size_t*>(ro.ptr()), sizeof(cookieBuf)), kErrInvalidValue);
    Require(sceHttp2GetCookie(box, "https://example.com/", cookieBuf, &reqSize, sizeof(cookieBuf)) == kOk);
    Require(std::strstr(cookieBuf, "sid=abc") != nullptr);

    RequireErrno(sceHttp2GetCookieStats(box, nullptr), kErrInvalidValue);
    RequireErrno(sceHttp2GetCookieStats(box, reinterpret_cast<Http2CookieStats*>(span.end() - 4)), kErrInvalidValue);
    RequireErrno(sceHttp2GetCookieStats(box, reinterpret_cast<Http2CookieStats*>(ro.ptr())), kErrInvalidValue);
    Http2CookieStats cstats{};
    Require(sceHttp2GetCookieStats(box, &cstats) == kOk);
    Require(cstats.currentInuseNum == 1);

    RequireErrno(sceHttp2WebSocketCreateRequest(tmpl, "ws://127.0.0.1/", TextCallback, DataCallback, CloseCallback, ErrorCallback, span.end() - 64, 128, nullptr, nullptr), kErrInvalidValue);
    RequireErrno(sceHttp2WebSocketCreateRequest(tmpl, "ws://127.0.0.1/", TextCallback, DataCallback, CloseCallback, ErrorCallback, ro.ptr(), 64, nullptr, nullptr), kErrInvalidValue);
    RequireErrno(sceHttp2WebSocketCreateRequest(tmpl, "ws://127.0.0.1/", TextCallback, DataCallback, CloseCallback, ErrorCallback, span.page, ~std::size_t{0}, nullptr, nullptr), kErrInvalidValue);
    char wsBuf[128]{};
    std::memset(wsBuf, 0x22, sizeof(wsBuf));
    const int wsReq = sceHttp2WebSocketCreateRequest(tmpl, "ws://127.0.0.1/", TextCallback, DataCallback, CloseCallback, ErrorCallback, wsBuf, sizeof(wsBuf), nullptr, nullptr);
    Require(wsReq > 0);
    for (char c : wsBuf) Require(c == 0);
    Require(sceHttp2DeleteRequest(wsReq) == kOk);

    const int req = sceHttp2CreateRequestWithURL(tmpl, "GET", "https://example.invalid/bounds", 0);
    Require(req > 0);
    SetDisconnectedEnv("1");
    Require(sceHttp2SendRequestAsync(req, nullptr, 0, nullptr, nullptr) == kOk);
    RequireErrno(sceHttp2GetStatusCode(req, reinterpret_cast<int*>(span.end() - 2)), kErrNullPointer);
    RequireErrno(sceHttp2GetStatusCode(req, reinterpret_cast<int*>(ro.ptr())), kErrNullPointer);
    RequireErrno(sceHttp2WaitAsync(req, nullptr, nullptr, nullptr), kErrNullPointer);
    RequireErrno(sceHttp2WaitAsync(req, reinterpret_cast<Http2AsyncResult*>(span.end() - 4), nullptr, nullptr), kErrNullPointer);
    RequireErrno(sceHttp2WaitAsync(req, reinterpret_cast<Http2AsyncResult*>(ro.ptr()), nullptr, nullptr), kErrNullPointer);
    Http2AsyncResult asyncRes{};
    Require(sceHttp2WaitAsync(req, &asyncRes, nullptr, nullptr) == kOk);
    Require(asyncRes.req_id == req);
    SetDisconnectedEnv(nullptr);

    Require(sceHttp2DeleteRequest(req) == kOk);

    const int headerReq = sceHttp2CreateRequestWithURL(tmpl, "GET", "https://example.invalid/headers", 0);
    Require(headerReq > 0);
    auto* const unmapped = reinterpret_cast<const char*>(0x10);
    RequireErrno(sceHttp2AddRequestHeader(headerReq, unmapped, unmapped, 2), kErrInvalidValue);
    RequireErrno(sceHttp2AddRequestHeader(headerReq, unmapped, "value", 0), kErrInvalidValue);
    RequireErrno(sceHttp2AddRequestHeader(0, unmapped, "value", 0), kErrInvalidValue);
    RequireErrno(sceHttp2AddRequestHeader(0, nullptr, unmapped, 0), kErrInvalidId);
    RequireErrno(sceHttp2AddRequestHeader(ctx, "X-Ctx", unmapped, 0), kErrInvalidId);

    std::memset(span.page, 0x5A, span.pageSize);
    char* const nameSplit = span.end() - 6;
    std::memcpy(nameSplit, "connec", 6);
    RequireErrno(sceHttp2AddRequestHeader(headerReq, nameSplit, "value", 0), kErrInvalidValue);

    char* const connNoNul = span.end() - 10;
    std::memcpy(connNoNul, "connection", 10);
    RequireErrno(sceHttp2AddRequestHeader(headerReq, connNoNul, "value", 0), kErrInvalidValue);

    char* const connAtEnd = span.end() - 11;
    std::memcpy(connAtEnd, "Connection", 11);
    RequireErrno(sceHttp2AddRequestHeader(0, connAtEnd, unmapped, 0), kErrHttpInvalidValue);

    Require(sceHttp2AddRequestHeader(headerReq, "X-Keep", "one", 0) == kOk);
    RequireErrno(sceHttp2AddRequestHeader(headerReq, "X-Keep", unmapped, 0), kErrInvalidValue);
    char* const valueSplit = span.end() - 3;
    std::memcpy(valueSplit, "val", 3);
    RequireErrno(sceHttp2AddRequestHeader(headerReq, "X-Keep", valueSplit, 0), kErrInvalidValue);
    Require(sceHttp2RemoveRequestHeader(headerReq, "X-Keep") == kOk);

    char* const validNameAtEnd = span.end() - 7;
    std::memcpy(validNameAtEnd, "X-Edge", 7);
    Require(sceHttp2AddRequestHeader(headerReq, validNameAtEnd, "first", 0) == kOk);
    char* const validValAtEnd = span.end() - 3;
    std::memcpy(validValAtEnd, "ok", 3);
    Require(sceHttp2AddRequestHeader(headerReq, "X-Edge", validValAtEnd, 0) == kOk);
    RequireErrno(sceHttp2AddRequestHeader(headerReq, "X-Edge", nullptr, 0), kErrInvalidValue);
    Require(sceHttp2RemoveRequestHeader(headerReq, "X-Edge") == kErrNotFound);

    const std::string oversized(65536, 'a');
    const std::string maxAccepted(65535, 'a');
    RequireErrno(sceHttp2AddRequestHeader(headerReq, oversized.c_str(), "value", 0), kErrInvalidValue);
    RequireErrno(sceHttp2AddRequestHeader(headerReq, "X-Big", oversized.c_str(), 0), kErrInvalidValue);

    errno = kSavedErrno;
    const int nullAgentTmpl = sceHttp2CreateTemplate(ctx, nullptr, 3, 0);
    Require(nullAgentTmpl > 0 && errno == kSavedErrno);
    Require(sceHttp2DeleteTemplate(nullAgentTmpl) == kOk);
    RequireErrno(sceHttp2CreateTemplate(0, unmapped, 3, 0), kErrInvalidId);
    RequireErrno(sceHttp2CreateTemplate(ctx, unmapped, 3, 0), kErrInvalidValue);
    std::memset(span.page, 0x5A, span.pageSize);
    char* const agentSplit = span.end() - 5;
    std::memcpy(agentSplit, "agent", 5);
    RequireErrno(sceHttp2CreateTemplate(ctx, agentSplit, 3, 0), kErrInvalidValue);
    RequireErrno(sceHttp2CreateTemplate(ctx, oversized.c_str(), 3, 0), kErrInvalidValue);
    const int maxAgentTmpl = sceHttp2CreateTemplate(ctx, maxAccepted.c_str(), 3, 0);
    Require(maxAgentTmpl > 0);
    Require(sceHttp2DeleteTemplate(maxAgentTmpl) == kOk);
    char* const agentAtEnd = span.end() - 6;
    std::memcpy(agentAtEnd, "ua-ok", 6);
    const int edgeTmpl = sceHttp2CreateTemplate(ctx, agentAtEnd, 3, 0);
    Require(edgeTmpl > 0);
    Require(sceHttp2DeleteTemplate(edgeTmpl) == kOk);

    RequireErrno(sceHttp2CreateRequestWithURL(0, unmapped, unmapped, 0), kErrInvalidId);
    RequireErrno(sceHttp2CreateRequestWithURL(tmpl, unmapped, "https://example.invalid/", 0), kErrInvalidValue);
    RequireErrno(sceHttp2CreateRequestWithURL(tmpl, "GET", unmapped, 0), kErrInvalidValue);
    std::memset(span.page, 0x5A, span.pageSize);
    char* const methodSplit = span.end() - 3;
    std::memcpy(methodSplit, "GET", 3);
    RequireErrno(sceHttp2CreateRequestWithURL(tmpl, methodSplit, "https://example.invalid/", 0), kErrInvalidValue);
    char* const reqUrlSplit = span.end() - 9;
    std::memcpy(reqUrlSplit, "https://a", 9);
    RequireErrno(sceHttp2CreateRequestWithURL(tmpl, "GET", reqUrlSplit, 0), kErrInvalidValue);
    RequireErrno(sceHttp2CreateRequestWithURL(tmpl, oversized.c_str(), "https://example.invalid/", 0), kErrInvalidValue);
    RequireErrno(sceHttp2CreateRequestWithURL(tmpl, "GET", oversized.c_str(), 0), kErrInvalidValue);
    const int maxMethodReq = sceHttp2CreateRequestWithURL(tmpl, maxAccepted.c_str(), "https://example.invalid/", 0);
    Require(maxMethodReq > 0);
    Require(sceHttp2DeleteRequest(maxMethodReq) == kOk);
    const int maxUrlReq = sceHttp2CreateRequestWithURL(tmpl, "GET", maxAccepted.c_str(), 0);
    Require(maxUrlReq > 0);
    Require(sceHttp2DeleteRequest(maxUrlReq) == kOk);
    char* const methodAtEnd = span.end() - 4;
    std::memcpy(methodAtEnd, "GET", 4);
    RequireErrno(sceHttp2CreateRequestWithURL(tmpl, methodAtEnd, unmapped, 0), kErrInvalidValue);
    const int edgeMethodReq = sceHttp2CreateRequestWithURL(tmpl, methodAtEnd, "https://example.invalid/edge", 0);
    Require(edgeMethodReq > 0);
    Require(sceHttp2DeleteRequest(edgeMethodReq) == kOk);
    constexpr char kEdgeUrl[] = "https://example.invalid/edge";
    char* const reqUrlAtEnd = span.end() - sizeof(kEdgeUrl);
    std::memcpy(reqUrlAtEnd, kEdgeUrl, sizeof(kEdgeUrl));
    const int edgeUrlReq = sceHttp2CreateRequestWithURL(tmpl, "GET", reqUrlAtEnd, 0);
    Require(edgeUrlReq > 0);
    SetDisconnectedEnv("1");
    Require(sceHttp2SendRequest(edgeUrlReq, nullptr, 0) == kErrNetwork);
    SetDisconnectedEnv(nullptr);
    Require(sceHttp2DeleteRequest(edgeUrlReq) == kOk);

    Require(sceHttp2AddRequestHeader(headerReq, "X-Stay", "one", 0) == kOk);
    RequireErrno(sceHttp2RemoveRequestHeader(0, unmapped), kErrInvalidValue);
    RequireErrno(sceHttp2RemoveRequestHeader(ctx, unmapped), kErrInvalidValue);
    RequireErrno(sceHttp2RemoveRequestHeader(headerReq, unmapped), kErrInvalidValue);
    std::memset(span.page, 0x5A, span.pageSize);
    char* const removeSplit = span.end() - 6;
    std::memcpy(removeSplit, "X-Stay", 6);
    RequireErrno(sceHttp2RemoveRequestHeader(headerReq, removeSplit), kErrInvalidValue);
    RequireErrno(sceHttp2RemoveRequestHeader(headerReq, oversized.c_str()), kErrInvalidValue);
    char* const removeAtEnd = span.end() - 7;
    std::memcpy(removeAtEnd, "X-Stay", 7);
    Require(sceHttp2RemoveRequestHeader(headerReq, removeAtEnd) == kOk);
    Require(sceHttp2RemoveRequestHeader(headerReq, removeAtEnd) == kErrNotFound);
    Require(sceHttp2AddRequestHeader(headerReq, maxAccepted.c_str(), "v", 0) == kOk);
    Require(sceHttp2RemoveRequestHeader(headerReq, maxAccepted.c_str()) == kOk);
    Require(sceHttp2RemoveRequestHeader(headerReq, maxAccepted.c_str()) == kErrNotFound);

    std::memset(wsBuf, 0x22, sizeof(wsBuf));
    RequireErrno(sceHttp2WebSocketCreateRequest(0, unmapped, TextCallback, DataCallback, CloseCallback, ErrorCallback, wsBuf, sizeof(wsBuf), nullptr, nullptr), kErrInvalidId);
    Require(wsBuf[0] == 0);
    std::memset(wsBuf, 0x22, sizeof(wsBuf));
    RequireErrno(sceHttp2WebSocketCreateRequest(tmpl, nullptr, TextCallback, DataCallback, CloseCallback, ErrorCallback, wsBuf, sizeof(wsBuf), nullptr, nullptr), kErrInvalidUrl);
    Require(wsBuf[0] == 0);
    std::memset(wsBuf, 0x22, sizeof(wsBuf));
    RequireErrno(sceHttp2WebSocketCreateRequest(tmpl, unmapped, TextCallback, DataCallback, CloseCallback, ErrorCallback, wsBuf, sizeof(wsBuf), nullptr, nullptr), kErrInvalidUrl);
    Require(wsBuf[0] == 0);
    std::memset(span.page, 0x5A, span.pageSize);
    char* const wsUrlSplit = span.end() - 8;
    std::memcpy(wsUrlSplit, "ws://127", 8);
    std::memset(wsBuf, 0x22, sizeof(wsBuf));
    RequireErrno(sceHttp2WebSocketCreateRequest(tmpl, wsUrlSplit, TextCallback, DataCallback, CloseCallback, ErrorCallback, wsBuf, sizeof(wsBuf), nullptr, nullptr), kErrInvalidUrl);
    Require(wsBuf[0] == 0);
    const std::string oversizedWsUrl = "ws://127.0.0.1/" + std::string(65521, 'a');
    std::memset(wsBuf, 0x22, sizeof(wsBuf));
    RequireErrno(sceHttp2WebSocketCreateRequest(tmpl, oversizedWsUrl.c_str(), TextCallback, DataCallback, CloseCallback, ErrorCallback, wsBuf, sizeof(wsBuf), nullptr, nullptr), kErrInvalidUrl);
    Require(wsBuf[0] == 0);
    const std::string maxWsUrl = "ws://127.0.0.1/" + std::string(65520, 'a');
    const int maxWsReq = sceHttp2WebSocketCreateRequest(tmpl, maxWsUrl.c_str(), TextCallback, DataCallback, CloseCallback, ErrorCallback, wsBuf, sizeof(wsBuf), nullptr, nullptr);
    Require(maxWsReq > 0);
    Require(sceHttp2DeleteRequest(maxWsReq) == kOk);
    constexpr char kEdgeWsUrl[] = "ws://127.0.0.1/edge";
    char* const wsUrlAtEnd = span.end() - sizeof(kEdgeWsUrl);
    std::memcpy(wsUrlAtEnd, kEdgeWsUrl, sizeof(kEdgeWsUrl));
    const int edgeWsReq = sceHttp2WebSocketCreateRequest(tmpl, wsUrlAtEnd, TextCallback, DataCallback, CloseCallback, ErrorCallback, wsBuf, sizeof(wsBuf), nullptr, nullptr);
    Require(edgeWsReq > 0);
    Require(sceHttp2DeleteRequest(edgeWsReq) == kOk);

    Require(sceHttp2DeleteRequest(headerReq) == kOk);
    Require(sceHttp2DeleteTemplate(tmpl) == kOk);
    Require(sceHttp2DeleteCookieBox(box) == kOk);
    Require(sceHttp2Term(ctx) == kOk);
    Require(sceSslTerm_nid_postfix(ssl) == kOk);

    std::puts("guest_http2_bounds ok");
    return 0;
}
