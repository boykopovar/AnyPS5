#include "prx/libSceHttp/include/Http.hpp"
#include "SceTypes.hpp"
#include "ProcessParametersFixture.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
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

constexpr int BeforeInit = static_cast<int>(0x80431001u);
constexpr int OutOfMemory = static_cast<int>(0x80431022u);
constexpr int NotFound = static_cast<int>(0x80431025u);
constexpr int InvalidId = static_cast<int>(0x80431100u);
constexpr int InvalidValue = static_cast<int>(0x804311FEu);
constexpr int InvalidUrl = static_cast<int>(0x80433060u);
constexpr int UnknownId = 0x7fff0000;
constexpr std::uint32_t PublicHttpsFlags = 0x20ffu;
constexpr std::uint32_t PrivateHttpsFlags = 0x2dffu;
constexpr std::uint32_t PrivateOnlyHttpsFlags = 0x0d00u;
constexpr std::uint32_t UnsupportedHttpsFlags = 0x4000u;

alignas(16) std::array<std::byte, 0x40> g_processParameters{};

void Require(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "GuestHttpBounds failed: %s\n", what);
    std::abort();
}

template <typename Fn>
int RequireErrno(int expectedErrno, Fn&& fn, const char* what) {
    errno = expectedErrno;
    const int rc = fn();
    Require(errno == expectedErrno, what);
    return rc;
}

class GuardedPage {
public:
    std::size_t pageSize = 0;
    unsigned char* base = nullptr;

    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "VirtualAlloc failed");
        DWORD prev = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &prev) != 0, "VirtualProtect NOACCESS failed");
#else
        const long sz = sysconf(_SC_PAGESIZE);
        Require(sz > 0, "sysconf(_SC_PAGESIZE) failed");
        pageSize = static_cast<std::size_t>(sz);
        void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "mmap failed");
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base + pageSize, pageSize, PROT_NONE) == 0, "mprotect PROT_NONE failed");
#endif
        std::memset(base, 'a', pageSize);
    }

    GuardedPage(const GuardedPage&) = delete;
    GuardedPage& operator=(const GuardedPage&) = delete;

    ~GuardedPage() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    void SetReadOnly(bool readOnly) {
#ifdef _WIN32
        DWORD prev = 0;
        const DWORD prot = readOnly ? PAGE_READONLY : PAGE_READWRITE;
        Require(VirtualProtect(base, pageSize, prot, &prev) != 0, "VirtualProtect toggle failed");
#else
        const int prot = readOnly ? PROT_READ : (PROT_READ | PROT_WRITE);
        Require(mprotect(base, pageSize, prot) == 0, "mprotect toggle failed");
#endif
    }

    template <typename T>
    T* FirstPagePtr() {
        return reinterpret_cast<T*>(base);
    }

    template <typename T>
    T* UnmappedPtr() {
        return reinterpret_cast<T*>(base + pageSize);
    }

    const char* StraddlingCStr() {
        base[pageSize - 3] = 'a';
        base[pageSize - 2] = 'b';
        base[pageSize - 1] = 'c';
        return reinterpret_cast<const char*>(base + pageSize - 3);
    }
};

void InstallProcessParameters() {
    const std::uint64_t size = g_processParameters.size();
    const std::uint32_t magic = 0x4942524f;
    const std::uint32_t sdk = 0x1000000;
    std::memcpy(g_processParameters.data(), &size, sizeof(size));
    std::memcpy(g_processParameters.data() + 8, &magic, sizeof(magic));
    std::memcpy(g_processParameters.data() + 16, &sdk, sizeof(sdk));
    Require(ProcessParametersFixture::Install(g_processParameters.data(), g_processParameters.size()), "install process parameters");
}

void CheckPreInit() {
    HttpMemoryPoolStats poolStats{};
    HttpConnectionStat connStat{};
    int netPool = -1;
    int sslCtx = -1;
    int enable = -1;
    std::int32_t epId = -1;

    Require(sceHttpAbortRequestForce(1) == BeforeInit, "pre-init AbortRequestForce");
    Require(sceHttpAddRequestHeader(1, "X", "1", 0) == BeforeInit, "pre-init AddRequestHeader");
    Require(sceHttpAuthCacheFlush(1) == BeforeInit, "pre-init AuthCacheFlush");
    Require(sceHttpGetMemoryPoolStats(1, &poolStats) == BeforeInit, "pre-init GetMemoryPoolStats");
    Require(sceHttpGetRegisteredCtxIds(1, &netPool, &sslCtx) == BeforeInit, "pre-init GetRegisteredCtxIds");
    Require(sceHttpGetConnectionStat(1, &connStat) == BeforeInit, "pre-init GetConnectionStat");
    Require(sceHttpGetAuthEnabled(1, &enable) == BeforeInit, "pre-init GetAuthEnabled");
    Require(sceHttpGetAuthEnabled(1, nullptr) == BeforeInit, "pre-init GetAuthEnabled null");
    Require(sceHttpGetEpollId(1, &epId, nullptr) == BeforeInit, "pre-init GetEpollId");
    Require(sceHttpGetCookieEnabled(1, nullptr) == BeforeInit, "pre-init GetCookieEnabled null");
    Require(sceHttpGetCookieEnabled(1, &enable) == InvalidId, "pre-init GetCookieEnabled non-null");
    Require(sceHttpSetProxy(1, 0, 0, "127.0.0.1", 8080) == BeforeInit, "pre-init SetProxy");
    Require(sceHttpRemoveRequestHeader(1, "X") == BeforeInit, "pre-init RemoveRequestHeader");
    Require(sceHttpAbortWaitRequest(nullptr) == BeforeInit, "pre-init AbortWaitRequest");
    Require(sceHttpSetDefaultAcceptEncodingGZIPEnabled(1, 1) == BeforeInit, "pre-init SetDefaultAcceptEncodingGZIPEnabled");
    Require(sceHttpsEnableOptionPrivate(1, PrivateHttpsFlags) == BeforeInit, "pre-init EnableOptionPrivate");
    Require(sceHttpsDisableOptionPrivate(1, PrivateHttpsFlags) == BeforeInit, "pre-init DisableOptionPrivate");
    Require(sceHttpSetCookieTotalMaxSize(1, 1024) == InvalidId, "pre-init SetCookieTotalMaxSize");
    Require(sceHttpSetResolveRetry(1, 0) == BeforeInit, "pre-init SetResolveRetry");
}

void CheckSslErrorAndCaList(GuardedPage& guard, int ctx) {
    int errNum = -1;
    std::uint32_t detail = 99;
    Require(RequireErrno(0x1234, [&] { return sceHttpsGetSslError(ctx, &errNum, &detail); }, "GetSslError errno") == 0, "GetSslError valid");
    Require(errNum == 0 && detail == 0, "GetSslError outputs");
    Require(RequireErrno(0x2345, [&] { return sceHttpsGetSslError(UnknownId, nullptr, &detail); }, "GetSslError null err errno") == InvalidValue, "GetSslError null err");
    Require(RequireErrno(0x2346, [&] { return sceHttpsGetSslError(ctx, &errNum, nullptr); }, "GetSslError null detail errno") == InvalidValue, "GetSslError null detail");
    Require(RequireErrno(0x2347, [&] { return sceHttpsGetSslError(ctx, guard.UnmappedPtr<int>(), &detail); }, "GetSslError unmapped err errno") == InvalidValue, "GetSslError unmapped err");
    Require(RequireErrno(0x2348, [&] { return sceHttpsGetSslError(ctx, &errNum, guard.UnmappedPtr<std::uint32_t>()); }, "GetSslError unmapped detail errno") == InvalidValue, "GetSslError unmapped detail");

    HttpsCaList caList{reinterpret_cast<void*>(0x1), 7};
    Require(sceHttpsGetCaList(ctx, nullptr) == InvalidValue, "GetCaList null");
    Require(sceHttpsFreeCaList(ctx, nullptr) == InvalidValue, "FreeCaList null");
    Require(sceHttpsGetCaList(ctx, guard.UnmappedPtr<HttpsCaList>()) == InvalidValue, "GetCaList unmapped");
    Require(sceHttpsFreeCaList(ctx, guard.UnmappedPtr<HttpsCaList>()) == InvalidValue, "FreeCaList unmapped");

    guard.SetReadOnly(true);
    Require(RequireErrno(0x3456, [&] { return sceHttpsGetSslError(ctx, guard.FirstPagePtr<int>(), &detail); }, "GetSslError ro err errno") == InvalidValue, "GetSslError ro err");
    Require(RequireErrno(0x3457, [&] { return sceHttpsGetSslError(ctx, &errNum, guard.FirstPagePtr<std::uint32_t>()); }, "GetSslError ro detail errno") == InvalidValue, "GetSslError ro detail");
    Require(sceHttpsGetCaList(ctx, guard.FirstPagePtr<HttpsCaList>()) == InvalidValue, "GetCaList ro");
    Require(sceHttpsFreeCaList(ctx, guard.FirstPagePtr<HttpsCaList>()) == InvalidValue, "FreeCaList ro");
    guard.SetReadOnly(false);

    Require(sceHttpsGetCaList(UnknownId, &caList) == 0 && caList.certs == nullptr && caList.certsNum == 0, "GetCaList valid");
    caList = {reinterpret_cast<void*>(0x2), 3};
    Require(sceHttpsFreeCaList(UnknownId, &caList) == 0 && caList.certs == nullptr && caList.certsNum == 0, "FreeCaList valid");
}

void CheckUriBounds(GuardedPage& guard) {
    char buf[16]{};
    std::size_t req = 0;

    Require(sceHttpUriEscape(nullptr, nullptr, 0, "a") == InvalidValue, "UriEscape no outputs");
    Require(sceHttpUriEscape(buf, &req, sizeof(buf), nullptr) == InvalidValue, "UriEscape null in");
    Require(sceHttpUriEscape(buf, &req, sizeof(buf), guard.UnmappedPtr<const char>()) == InvalidValue, "UriEscape unmapped in");
    Require(sceHttpUriEscape(buf, &req, sizeof(buf), guard.StraddlingCStr()) == InvalidValue, "UriEscape straddling in");

    req = 0;
    Require(sceHttpUriEscape(nullptr, &req, 0, "") == 0 && req == 1, "UriEscape empty measure");
    Require(sceHttpUriEscape(buf, &req, 0, "") == OutOfMemory && req == 1, "UriEscape empty zero cap");
    buf[0] = 'x';
    Require(sceHttpUriEscape(buf, &req, 1, "") == 0 && req == 1 && buf[0] == '\0', "UriEscape empty exact");

    req = 99;
    Require(sceHttpUriEscape(nullptr, &req, 0, "a b") == 0 && req == 6, "UriEscape measure");
    req = 99;
    std::memset(buf, 'x', sizeof(buf));
    Require(sceHttpUriEscape(buf, &req, 0, "a b") == OutOfMemory && req == 99 && buf[0] == 'x', "UriEscape zero cap");
    Require(sceHttpUriEscape(buf, &req, 2, "a b") == OutOfMemory && req == 99 && buf[0] == 'a' && buf[1] == 'x', "UriEscape whole unit short cap");
    Require(sceHttpUriEscape(buf, &req, 5, "a b") == OutOfMemory && req == 99, "UriEscape short cap");
    Require(sceHttpUriEscape(buf, &req, 6, "a b") == 0 && req == 6 && std::strcmp(buf, "a%20b") == 0, "UriEscape exact");

    Require(sceHttpUriUnescape(nullptr, nullptr, 0, "a") == InvalidValue, "UriUnescape no outputs");
    Require(sceHttpUriUnescape(buf, &req, sizeof(buf), nullptr) == InvalidValue, "UriUnescape null in");
    Require(sceHttpUriUnescape(buf, &req, sizeof(buf), guard.UnmappedPtr<const char>()) == InvalidValue, "UriUnescape unmapped in");
    Require(sceHttpUriUnescape(buf, &req, sizeof(buf), guard.StraddlingCStr()) == InvalidValue, "UriUnescape straddling in");

    req = 99;
    Require(sceHttpUriUnescape(nullptr, &req, 0, "") == 0 && req == 1, "UriUnescape empty measure");
    req = 99;
    Require(sceHttpUriUnescape(buf, &req, 0, "") == OutOfMemory && req == 99, "UriUnescape empty zero cap");
    buf[0] = 'x';
    Require(sceHttpUriUnescape(buf, &req, 1, "") == 0 && req == 1 && buf[0] == '\0', "UriUnescape empty exact");

    Require(sceHttpUriUnescape(buf, &req, sizeof(buf), "%") == InvalidUrl, "UriUnescape lone percent");
    Require(sceHttpUriUnescape(buf, &req, sizeof(buf), "%2") == InvalidUrl, "UriUnescape truncated percent");
    Require(sceHttpUriUnescape(buf, &req, sizeof(buf), "%2G") == InvalidUrl, "UriUnescape nonhex percent");
    Require(sceHttpUriUnescape(buf, &req, sizeof(buf), "a%ZZb") == InvalidUrl, "UriUnescape bad mid percent");

    req = 99;
    std::memset(buf, 'x', sizeof(buf));
    Require(sceHttpUriUnescape(buf, &req, 0, "a%20b") == OutOfMemory && req == 99 && buf[0] == 'x', "UriUnescape zero cap");
    Require(sceHttpUriUnescape(buf, &req, 3, "a%20b") == OutOfMemory && req == 99 && buf[0] == 'a' && buf[1] == ' ' && buf[2] == 'b' && buf[3] == 'x', "UriUnescape short cap");
    Require(sceHttpUriUnescape(guard.UnmappedPtr<char>(), &req, 4, "a%20b") == InvalidValue, "UriUnescape unmapped out");
    Require(sceHttpUriUnescape(buf, guard.UnmappedPtr<std::size_t>(), 4, "a%20b") == InvalidValue, "UriUnescape unmapped req");
    guard.SetReadOnly(true);
    Require(sceHttpUriUnescape(guard.FirstPagePtr<char>(), &req, 4, "a%20b") == InvalidValue, "UriUnescape ro out");
    Require(sceHttpUriUnescape(buf, guard.FirstPagePtr<std::size_t>(), 4, "a%20b") == InvalidValue, "UriUnescape ro req");
    guard.SetReadOnly(false);
    Require(sceHttpUriUnescape(buf, &req, 4, "a%20b") == 0 && req == 4 && std::strcmp(buf, "a b") == 0, "UriUnescape exact");

    char shared[] = "prefix%00%25%2f0123456789abcdef%FF";
    constexpr char expected[] = "prefix\0%/0123456789abcdef\xff";
    Require(sceHttpUriUnescape(shared + 2, &req, sizeof(expected), shared) == 0 && req == sizeof(expected), "UriUnescape overlapping buffers");
    Require(std::memcmp(shared + 2, expected, sizeof(expected)) == 0, "UriUnescape preserves bytes after an embedded null");
}

}

int main() {
    InstallProcessParameters();
    GuardedPage guard;

    CheckPreInit();

    const int ctx = sceHttpInit_nid_postfix(0x11, 0x22, 0x10000);
    Require(ctx > 0, "init ctx");
    const int tmpl = sceHttpCreateTemplate(ctx, "bounds-test", 2, 0);
    Require(tmpl > 0, "create template");
    const int conn = sceHttpCreateConnection(tmpl, "example.com", "http", 80, 1);
    Require(conn > 0, "create connection");
    const int req = sceHttpCreateRequestWithURL2(conn, "GET", "http://example.com/bounds", 0);
    Require(req > 0, "create request with url2");

    int netPool = -1;
    int sslCtx = -1;
    Require(sceHttpGetRegisteredCtxIds(ctx, &netPool, &sslCtx) == 0 && netPool == 0x11 && sslCtx == 0x22, "GetRegisteredCtxIds valid");
    Require(sceHttpGetRegisteredCtxIds(UnknownId, &netPool, &sslCtx) == InvalidId, "GetRegisteredCtxIds unknown");
    Require(sceHttpGetRegisteredCtxIds(tmpl, &netPool, &sslCtx) == InvalidId, "GetRegisteredCtxIds wrong kind");
    Require(sceHttpGetRegisteredCtxIds(ctx, guard.UnmappedPtr<int>(), &sslCtx) == InvalidValue, "GetRegisteredCtxIds unmapped net");
    Require(sceHttpGetRegisteredCtxIds(ctx, &netPool, guard.UnmappedPtr<int>()) == InvalidValue, "GetRegisteredCtxIds unmapped ssl");

    HttpMemoryPoolStats poolStats{};
    Require(sceHttpGetMemoryPoolStats(ctx, &poolStats) == 0 && poolStats.poolSize == 0x10000 && poolStats.peakUsedSize == 0 && poolStats.usedSize == 0, "GetMemoryPoolStats valid");
    Require(sceHttpGetMemoryPoolStats(UnknownId, &poolStats) == InvalidId, "GetMemoryPoolStats unknown");
    Require(sceHttpGetMemoryPoolStats(ctx, guard.UnmappedPtr<HttpMemoryPoolStats>()) == InvalidValue, "GetMemoryPoolStats unmapped");

    for (const int id : {tmpl, conn, req}) {
        Require(sceHttpsEnableOptionPrivate(id, PrivateHttpsFlags) == 0, "EnableOptionPrivate all");
        Require(sceHttpsDisableOptionPrivate(id, PrivateHttpsFlags) == 0, "DisableOptionPrivate all");
        Require(sceHttpsEnableOptionPrivate(id, 0u) == 0, "EnableOptionPrivate zero");
        Require(sceHttpsDisableOptionPrivate(id, 0u) == 0, "DisableOptionPrivate zero");
        Require(sceHttpsEnableOptionPrivate(id, PrivateOnlyHttpsFlags) == 0, "EnableOptionPrivate private bits");
        Require(sceHttpsDisableOptionPrivate(id, PrivateOnlyHttpsFlags) == 0, "DisableOptionPrivate private bits");
        Require(sceHttpsEnableOption(id, PublicHttpsFlags) == 0, "EnableOption public");
        Require(sceHttpsDisableOption(id, PublicHttpsFlags) == 0, "DisableOption public");
        Require(sceHttpsEnableOption(id, PrivateOnlyHttpsFlags) == InvalidValue, "EnableOption rejects private bits");
        Require(sceHttpsDisableOption(id, PrivateOnlyHttpsFlags) == InvalidValue, "DisableOption rejects private bits");
        Require(sceHttpsEnableOptionPrivate(id, UnsupportedHttpsFlags) == InvalidValue, "EnableOptionPrivate bad flags");
        Require(sceHttpsDisableOptionPrivate(id, UnsupportedHttpsFlags) == InvalidValue, "DisableOptionPrivate bad flags");
    }
    Require(sceHttpsEnableOptionPrivate(UnknownId, UnsupportedHttpsFlags) == InvalidValue, "EnableOptionPrivate bad flags before id");
    Require(sceHttpsDisableOptionPrivate(UnknownId, UnsupportedHttpsFlags) == InvalidValue, "DisableOptionPrivate bad flags before id");
    Require(sceHttpsEnableOptionPrivate(UnknownId, PrivateHttpsFlags) == InvalidId, "EnableOptionPrivate unknown");
    Require(sceHttpsDisableOptionPrivate(UnknownId, PrivateHttpsFlags) == InvalidId, "DisableOptionPrivate unknown");
    Require(sceHttpsEnableOptionPrivate(ctx, PrivateHttpsFlags) == InvalidId, "EnableOptionPrivate ctx wrong kind");
    Require(sceHttpsDisableOptionPrivate(ctx, PrivateHttpsFlags) == InvalidId, "DisableOptionPrivate ctx wrong kind");

    Require(sceHttpAbortRequestForce(req) == 0, "AbortRequestForce req");
    Require(sceHttpAbortRequestForce(conn) == InvalidId, "AbortRequestForce conn wrong kind");
    Require(sceHttpAbortRequestForce(tmpl) == InvalidId, "AbortRequestForce tmpl wrong kind");
    Require(sceHttpAbortRequestForce(ctx) == InvalidId, "AbortRequestForce ctx wrong kind");
    Require(sceHttpAbortRequestForce(UnknownId) == InvalidId, "AbortRequestForce unknown");

    Require(sceHttpAddQuery(req, "k=v") == 0, "AddQuery req");
    Require(sceHttpAddQuery(req, nullptr) == InvalidValue, "AddQuery null");
    Require(sceHttpAddQuery(conn, "k=v") == InvalidId, "AddQuery conn wrong kind");
    Require(sceHttpAddQuery(tmpl, "k=v") == InvalidId, "AddQuery tmpl wrong kind");
    Require(sceHttpAddQuery(ctx, "k=v") == InvalidId, "AddQuery ctx wrong kind");
    Require(sceHttpAddQuery(UnknownId, "k=v") == InvalidId, "AddQuery unknown");

    Require(sceHttpSetCookieTotalMaxSize(ctx, 0) == 0, "SetCookieTotalMaxSize zero");
    Require(sceHttpSetCookieTotalMaxSize(ctx, std::numeric_limits<std::uint32_t>::max()) == 0, "SetCookieTotalMaxSize max");
    Require(sceHttpSetCookieTotalMaxSize(tmpl, 64) == InvalidId, "SetCookieTotalMaxSize tmpl");
    Require(sceHttpSetCookieTotalMaxSize(conn, 64) == InvalidId, "SetCookieTotalMaxSize conn");
    Require(sceHttpSetCookieTotalMaxSize(req, 64) == InvalidId, "SetCookieTotalMaxSize req");
    Require(sceHttpSetCookieTotalMaxSize(UnknownId, 64) == InvalidId, "SetCookieTotalMaxSize unknown");

    Require(sceHttpSetDefaultAcceptEncodingGZIPEnabled(ctx, 1) == 0, "SetDefaultAcceptEncodingGZIPEnabled ctx");
    Require(sceHttpSetDefaultAcceptEncodingGZIPEnabled(tmpl, 1) == InvalidId, "SetDefaultAcceptEncodingGZIPEnabled tmpl");
    Require(sceHttpSetDefaultAcceptEncodingGZIPEnabled(UnknownId, 1) == InvalidId, "SetDefaultAcceptEncodingGZIPEnabled unknown");

    Require(sceHttpAuthCacheFlush(ctx) == 0, "AuthCacheFlush ctx");
    Require(sceHttpAuthCacheFlush(tmpl) == InvalidId, "AuthCacheFlush tmpl");
    Require(sceHttpAuthCacheFlush(UnknownId) == InvalidId, "AuthCacheFlush unknown");

    Require(sceHttpSetResolveRetry(req, -1) == InvalidValue, "SetResolveRetry negative");
    Require(sceHttpSetResolveRetry(UnknownId, -1) == InvalidValue, "SetResolveRetry negative before id");
    Require(sceHttpSetResolveRetry(req, 0) == InvalidValue, "SetResolveRetry zero");
    Require(sceHttpSetResolveRetry(UnknownId, 0) == InvalidId, "SetResolveRetry unknown");
    Require(sceHttpSetResolveRetry(req, 1) == 0, "SetResolveRetry valid");

    HttpConnectionStat connStat{};
    Require(sceHttpGetConnectionStat(conn, &connStat) == 0, "GetConnectionStat valid");
    Require(sceHttpGetConnectionStat(conn, nullptr) == InvalidValue, "GetConnectionStat null");
    Require(sceHttpGetConnectionStat(conn, guard.UnmappedPtr<HttpConnectionStat>()) == InvalidValue, "GetConnectionStat unmapped");
    Require(sceHttpGetConnectionStat(ctx, &connStat) == InvalidId, "GetConnectionStat ctx wrong kind");
    Require(sceHttpGetConnectionStat(UnknownId, &connStat) == InvalidId, "GetConnectionStat unknown");

    int flag = -1;
    std::int32_t epId = -1;
    Require(sceHttpGetAuthEnabled(req, guard.UnmappedPtr<int>()) == InvalidValue, "GetAuthEnabled unmapped");
    Require(sceHttpGetEpollId(req, nullptr, nullptr) == InvalidValue, "GetEpollId null");
    Require(sceHttpGetEpollId(req, guard.UnmappedPtr<std::int32_t>(), nullptr) == InvalidValue, "GetEpollId unmapped");
    Require(sceHttpGetEpollId(ctx, &epId, nullptr) == InvalidId, "GetEpollId ctx wrong kind");
    Require(sceHttpGetEpollId(UnknownId, &epId, nullptr) == InvalidId, "GetEpollId unknown");
    Require(sceHttpGetCookieEnabled(UnknownId, nullptr) == InvalidValue, "GetCookieEnabled null");
    Require(sceHttpGetCookieEnabled(req, guard.UnmappedPtr<int>()) == InvalidValue, "GetCookieEnabled unmapped");
    Require(sceHttpGetCookieEnabled(ctx, &flag) == InvalidId, "GetCookieEnabled ctx wrong kind");

    guard.SetReadOnly(true);
    Require(sceHttpGetRegisteredCtxIds(ctx, guard.FirstPagePtr<int>(), &sslCtx) == InvalidValue, "GetRegisteredCtxIds ro net");
    Require(sceHttpGetRegisteredCtxIds(ctx, &netPool, guard.FirstPagePtr<int>()) == InvalidValue, "GetRegisteredCtxIds ro ssl");
    Require(sceHttpGetMemoryPoolStats(ctx, guard.FirstPagePtr<HttpMemoryPoolStats>()) == InvalidValue, "GetMemoryPoolStats ro");
    Require(sceHttpGetConnectionStat(conn, guard.FirstPagePtr<HttpConnectionStat>()) == InvalidValue, "GetConnectionStat ro");
    Require(sceHttpGetAuthEnabled(req, guard.FirstPagePtr<int>()) == InvalidValue, "GetAuthEnabled ro");
    Require(sceHttpGetEpollId(req, guard.FirstPagePtr<std::int32_t>(), nullptr) == InvalidValue, "GetEpollId ro");
    Require(sceHttpGetCookieEnabled(req, guard.FirstPagePtr<int>()) == InvalidValue, "GetCookieEnabled ro");
    guard.SetReadOnly(false);

    Require(sceHttpAddRequestHeader(req, "X-Test", "1", 2) == InvalidValue, "AddRequestHeader invalid mode");
    Require(sceHttpAddRequestHeader(UnknownId, "X-Test", "1", 2) == InvalidValue, "AddRequestHeader mode before id");
    Require(sceHttpAddRequestHeader(UnknownId, guard.UnmappedPtr<const char>(), "1", 0) == InvalidId, "AddRequestHeader unknown before unmapped");
    Require(sceHttpAddRequestHeader(req, nullptr, "1", 0) == InvalidValue, "AddRequestHeader null name");
    Require(sceHttpAddRequestHeader(req, guard.UnmappedPtr<const char>(), "1", 0) == InvalidValue, "AddRequestHeader unmapped name");
    Require(sceHttpAddRequestHeader(req, guard.StraddlingCStr(), "1", 0) == InvalidValue, "AddRequestHeader straddling name");

    Require(sceHttpRemoveRequestHeader(req, nullptr) == NotFound, "RemoveRequestHeader null");
    Require(sceHttpRemoveRequestHeader(UnknownId, guard.UnmappedPtr<const char>()) == InvalidId, "RemoveRequestHeader unknown");
    Require(sceHttpRemoveRequestHeader(req, guard.UnmappedPtr<const char>()) == InvalidValue, "RemoveRequestHeader unmapped");
    Require(sceHttpRemoveRequestHeader(req, guard.StraddlingCStr()) == InvalidValue, "RemoveRequestHeader straddling");

    Require(sceHttpSetProxy(tmpl, 0, 0, nullptr, 8080) == InvalidValue, "SetProxy null host");
    Require(sceHttpSetProxy(tmpl, 0, 0, guard.UnmappedPtr<const char>(), 8080) == InvalidValue, "SetProxy unmapped host");
    Require(sceHttpSetProxy(tmpl, 0, 0, guard.StraddlingCStr(), 8080) == InvalidValue, "SetProxy straddling host");
    Require(sceHttpSetProxy(ctx, 0, 0, "proxy.example", 8080) == InvalidId, "SetProxy ctx wrong kind");

    CheckSslErrorAndCaList(guard, ctx);
    CheckUriBounds(guard);

    HttpEpollHandle eh = nullptr;
    Require(sceHttpCreateEpoll(ctx, &eh) == 0 && eh != nullptr, "CreateEpoll");
    Require(sceHttpAbortWaitRequest(nullptr) == InvalidValue, "AbortWaitRequest null");
    Require(sceHttpAbortWaitRequest(reinterpret_cast<HttpEpollHandle>(0x1234)) == InvalidId, "AbortWaitRequest unknown");
    Require(sceHttpAbortWaitRequest(eh) == 0, "AbortWaitRequest valid");
    Require(sceHttpDestroyEpoll(ctx, eh) == 0, "DestroyEpoll");
    Require(sceHttpAbortWaitRequest(eh) == InvalidId, "AbortWaitRequest stale");

    Require(sceHttpDeleteRequest(req) == 0, "DeleteRequest");
    Require(sceHttpAbortRequestForce(req) == InvalidId, "AbortRequestForce stale");
    Require(sceHttpAddQuery(req, "a=1") == InvalidId, "AddQuery stale");
    Require(sceHttpsEnableOptionPrivate(req, PrivateHttpsFlags) == InvalidId, "EnableOptionPrivate stale");
    Require(sceHttpGetAuthEnabled(req, &flag) == InvalidId, "GetAuthEnabled stale");

    Require(sceHttpDeleteConnection(conn) == 0, "DeleteConnection");
    Require(sceHttpDeleteTemplate(tmpl) == 0, "DeleteTemplate");
    Require(sceHttpTerm_nid_postfix(ctx) == 0, "Term");

    Require(sceHttpGetRegisteredCtxIds(ctx, &netPool, &sslCtx) == BeforeInit, "post-term GetRegisteredCtxIds");
    Require(sceHttpSetCookieTotalMaxSize(ctx, 64) == InvalidId, "post-term SetCookieTotalMaxSize");

    return 0;
}
