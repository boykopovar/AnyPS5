#include "prx/libSceHttp2/include/Http2.hpp"
#include "prx/libSceSsl/include/Ssl.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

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
constexpr int kErrInvalidId = static_cast<int>(0x817B1100);
constexpr int kErrOutOfSize = static_cast<int>(0x817B1104);
constexpr int kErrInvalidValue = static_cast<int>(0x817B11FE);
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
    Require(sceHttp2DeleteTemplate(tmpl) == kOk);
    Require(sceHttp2DeleteCookieBox(box) == kOk);
    Require(sceHttp2Term(ctx) == kOk);
    Require(sceSslTerm_nid_postfix(ssl) == kOk);

    std::puts("guest_http2_bounds ok");
    return 0;
}
