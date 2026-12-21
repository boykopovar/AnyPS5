#include "prx/libSceHttp/include/Http.hpp"
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include "SceTypes.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceHttp/src/Cookies.hpp"
#include "prx/libSceHttp/src/GuestAccess.hpp"
#include "prx/libSceHttp/src/HttpErrors.hpp"
#include "prx/libSceHttp/src/Options.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

// No network is emulated: contexts, templates and requests can be created, but any request
// that would touch the network fails with the library's network error.
static std::atomic<int> g_nextHandle{1};

struct RequestStatusRegistration {
    HttpRequestStatusCallback callback;
    void* argument;
};
static std::mutex g_statusMutex;
static std::map<int, RequestStatusRegistration> g_statusCallbacks;

static_assert(sizeof(HttpMemoryPoolStats) == 24);
static_assert(offsetof(HttpMemoryPoolStats, peakUsedSize) == 8);
static_assert(offsetof(HttpMemoryPoolStats, usedSize) == 16);
static_assert(sizeof(HttpRequestHeader) == 16);
static_assert(offsetof(HttpRequestHeader, value) == 8);

#ifdef _WIN32
struct HostMutex {
    SRWLOCK native = SRWLOCK_INIT;

    HostMutex() = default;
    HostMutex(const HostMutex&) = delete;
    HostMutex& operator=(const HostMutex&) = delete;

    void lock() { AcquireSRWLockExclusive(&native); }
    void unlock() { ReleaseSRWLockExclusive(&native); }
};
#else
using HostMutex = std::mutex;
#endif

class HostCondition {
public:
    HostCondition() = default;
    HostCondition(const HostCondition&) = delete;
    HostCondition& operator=(const HostCondition&) = delete;

    void NotifyAll() {
#ifdef _WIN32
        WakeAllConditionVariable(&native);
#else
        native.notify_all();
#endif
    }

    void Wait(std::unique_lock<HostMutex>& lock) {
#ifdef _WIN32
        if (!SleepConditionVariableSRW(&native, &lock.mutex()->native, INFINITE, 0))
            throw std::runtime_error("libSceHttp: native condition wait failed");
#else
        native.wait(lock);
#endif
    }

    void WaitUntil(std::unique_lock<HostMutex>& lock, std::chrono::steady_clock::time_point deadline) {
#ifdef _WIN32
        const auto now = std::chrono::steady_clock::now();
        if (deadline <= now) return;
        const auto milliseconds = std::chrono::ceil<std::chrono::milliseconds>(deadline - now).count();
        if (!SleepConditionVariableSRW(&native, &lock.mutex()->native, static_cast<DWORD>(milliseconds), 0) &&
            GetLastError() != ERROR_TIMEOUT)
            throw std::runtime_error("libSceHttp: native condition wait failed");
#else
        native.wait_until(lock, deadline);
#endif
    }

private:
#ifdef _WIN32
    CONDITION_VARIABLE native = CONDITION_VARIABLE_INIT;
#else
    std::condition_variable native;
#endif
};

struct HttpEpoll {
    HostMutex mutex;
    HostCondition wake;
    bool aborted = false;
    bool destroyed = false;
};

static std::mutex g_stateMutex;
static std::unordered_set<int> g_contexts;
static std::unordered_map<int, uint64_t> g_contextPoolSizes;
static std::unordered_map<int, std::pair<int, int>> g_contextRegisteredIds;
static std::unordered_map<HttpEpollHandle, std::shared_ptr<HttpEpoll>> g_epolls;

static std::shared_ptr<HttpEpoll> FindEpoll(HttpEpollHandle eh) {
    const auto it = g_epolls.find(eh);
    return it == g_epolls.end() ? nullptr : it->second;
}

static void MarkDestroyed(HttpEpoll& epoll) {
    std::lock_guard lock(epoll.mutex);
    epoll.destroyed = true;
    epoll.wake.NotifyAll();
}

constexpr std::uint32_t HeaderOverwrite = 0;
constexpr std::uint32_t HeaderAdd = 1;
constexpr std::size_t HeaderNameLimit = 0xfff;
constexpr std::size_t HeaderValueLimit = 0xffff;
constexpr std::uint32_t HttpsOptionFlags = 0x20ffu;
constexpr std::uint32_t ResolveTimeOutSdkVersion = 0x01700000u;
constexpr std::uint32_t ResolveTimeOutMinimum = 1000000u;
constexpr std::uint32_t ChunkedTransferSdkVersion = 0x03000000u;
constexpr std::uint32_t SslVersionOnRequestSdkVersion = 0x02000000u;

static int CheckHttpObject(int id) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    return FindHttpObjectKind(id) ? 0 : ERROR_INVALID_ID;
}

static int CheckNonzeroOption(int id, std::uint64_t value) {
    if (const int error = CheckHttpObject(id)) return error;
    return value == 0 ? ERROR_INVALID_VALUE : 0;
}

static bool IsHttpRequest(int id) {
    return FindHttpObjectKind(id) == HttpObjectKind::Request;
}

static int CheckHttpRequest(int id) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    return IsHttpRequest(id) ? 0 : ERROR_INVALID_ID;
}

static int AnswerUnsentRequest(int id, bool outputs) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    if (!outputs) return ERROR_INVALID_VALUE;
    return IsHttpRequest(id) ? ERROR_BEFORE_SEND : ERROR_INVALID_ID;
}

static int CheckSslObject(int id, std::uint32_t requestSdkLimit) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    const auto kind = FindHttpObjectKind(id);
    if (!kind || (*kind == HttpObjectKind::Request && ApplicationCompiledSdkVersion() >= requestSdkLimit)) return ERROR_INVALID_ID;
    return 0;
}

static int CheckHttpsFlags(std::uint32_t sslFlags) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    return (sslFlags & ~HttpsOptionFlags) != 0 ? ERROR_INVALID_VALUE : 0;
}

static int CheckHttpContext(int httpCtxId) {
    std::lock_guard lock(g_stateMutex);
    if (g_contexts.empty()) return ERROR_BEFORE_INIT;
    return g_contexts.contains(httpCtxId) ? 0 : ERROR_INVALID_ID;
}

extern "C" {

int APS5_VABI sceHttpAbortRequest(int request_id) {
    return CheckHttpRequest(request_id);
}

int APS5_VABI sceHttpAbortRequestForce(int request_id) {
    return sceHttpAbortRequest(request_id);
}

int APS5_VABI sceHttpAddRequestHeader(int id, const char* name, const char* value, uint32_t mode) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    if (mode > HeaderAdd) return ERROR_INVALID_VALUE;
    std::string headerName;
    const bool named = name && HttpGuest::CopyText(name, HeaderNameLimit, headerName);
    if (!FindHttpObjectKind(id)) return ERROR_INVALID_ID;
    if (!named) return ERROR_INVALID_VALUE;
    std::string headerValue;
    std::optional<std::string> copiedValue;
    if (value && HttpGuest::CopyText(value, HeaderValueLimit, headerValue)) copiedValue.emplace(std::move(headerValue));
    return AddHttpHeader(id, std::move(headerName), std::move(copiedValue), mode == HeaderOverwrite);
}

int APS5_VABI sceHttpAuthCacheFlush(int httpCtxId) {
    std::lock_guard lock(g_stateMutex);
    if (g_contexts.empty()) return ERROR_BEFORE_INIT;
    if (!g_contexts.contains(httpCtxId)) return ERROR_INVALID_ID;
    return 0;
}

int APS5_VABI sceHttpCookieFlush(int httpCtxId) {
    std::lock_guard lock(g_stateMutex);
    if (!g_contexts.contains(httpCtxId)) return ERROR_INVALID_ID;
    ClearHttpCookieJar(httpCtxId);
    return 0;
}

int APS5_VABI sceHttpGetMemoryPoolStats(int httpCtxId, HttpMemoryPoolStats* currentStat) {
    if (!currentStat) APS5_INVALID_ARG_EX;
    std::lock_guard lock(g_stateMutex);
    if (g_contexts.empty()) return ERROR_BEFORE_INIT;
    const auto pool = g_contextPoolSizes.find(httpCtxId);
    if (pool == g_contextPoolSizes.end()) return ERROR_INVALID_ID;
    if (!HttpGuest::Store(currentStat, HttpMemoryPoolStats{static_cast<std::size_t>(pool->second), 0, 0})) return ERROR_INVALID_VALUE;
    return 0;
}

int APS5_VABI sceHttpCreateConnection(int tmpl_id, const char* server_name, const char* scheme, uint16_t port, int enable_keep_alive) {
    (void)server_name;
    (void)scheme;
    (void)port;
    (void)enable_keep_alive;
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    AddHttpChild(id, tmpl_id, HttpObjectKind::Connection);
    return id;
}

int APS5_VABI sceHttpCreateConnectionWithURL(int tmpl_id, const char* url, int enable_keep_alive) {
    (void)url;
    (void)enable_keep_alive;
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    AddHttpChild(id, tmpl_id, HttpObjectKind::Connection);
    return id;
}

int APS5_VABI sceHttpCreateEpoll(int http_ctx_id, HttpEpollHandle* eh) {
    std::lock_guard lock(g_stateMutex);
    if (g_contexts.empty()) return ERROR_BEFORE_INIT;
    if (!g_contexts.contains(http_ctx_id)) return ERROR_INVALID_ID;
    if (!eh) return ERROR_INVALID_VALUE;
    auto epoll = std::make_shared<HttpEpoll>();
    const auto handle = epoll.get();
    g_epolls.emplace(handle, std::move(epoll));
    if (!GuestCopyOut_nid_no_patch(eh, &handle, sizeof(handle))) {
        g_epolls.erase(handle);
        return ERROR_INVALID_VALUE;
    }
    return 0;
}

int APS5_VABI sceHttpCreateRequest(int conn_id, int method, const char* path, uint64_t content_length) {
    (void)method;
    (void)path;
    (void)content_length;
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    AddHttpChild(id, conn_id, HttpObjectKind::Request);
    return id;
}

int APS5_VABI sceHttpCreateRequestWithURL2(int conn_id, const char* method, const char* url, uint64_t content_length) {
    (void)method;
    (void)url;
    (void)content_length;
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    AddHttpChild(id, conn_id, HttpObjectKind::Request);
    return id;
}

int APS5_VABI sceHttpCreateTemplate(int http_ctx_id, const char* user_agent, int http_ver, int is_auto_proxy_conf) {
    (void)http_ver;
    (void)is_auto_proxy_conf;
    std::string agent;
    if (user_agent && !HttpGuest::CopyText(user_agent, HeaderValueLimit, agent)) agent.clear();
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    AddHttpTemplate(id, http_ctx_id, std::move(agent));
    return id;
}

int APS5_VABI sceHttpDeleteConnection(int conn_id) {
    RemoveHttpObject(conn_id);
    return 0;
}

int APS5_VABI sceHttpDeleteRequest(int req_id) {
    RemoveHttpObject(req_id);
    std::lock_guard lock(g_statusMutex);
    g_statusCallbacks.erase(req_id);
    return 0;
}

int APS5_VABI sceHttpDeleteTemplate(int tmpl_id) {
    RemoveHttpObject(tmpl_id);
    return 0;
}

int APS5_VABI sceHttpDestroyEpoll(int http_ctx_id, HttpEpollHandle eh) {
    std::shared_ptr<HttpEpoll> epoll;
    {
        std::lock_guard lock(g_stateMutex);
        if (g_contexts.empty()) return ERROR_BEFORE_INIT;
        if (!g_contexts.contains(http_ctx_id)) return ERROR_INVALID_ID;
        if (!eh) return ERROR_INVALID_VALUE;
        epoll = FindEpoll(eh);
        if (!epoll) return ERROR_INVALID_ID;
        g_epolls.erase(eh);
    }
    MarkDestroyed(*epoll);
    return 0;
}

int APS5_VABI sceHttpGetAllResponseHeaders(int request_id, char** header, size_t* header_size) {
    return AnswerUnsentRequest(request_id, header && header_size);
}

int APS5_VABI sceHttpGetResponseContentLength(int request_id, int* result, uint64_t* content_length) {
    return AnswerUnsentRequest(request_id, result && content_length);
}

int APS5_VABI sceHttpGetStatusCode(int request_id, int* status_code) {
    return AnswerUnsentRequest(request_id, status_code != nullptr);
}

int APS5_VABI sceHttpInit_nid_postfix(int memid, int ssl_ctx_id, uint64_t pool_size) {
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    std::lock_guard lock(g_stateMutex);
    try {
        g_contextPoolSizes[id] = pool_size;
        g_contextRegisteredIds[id] = {memid, ssl_ctx_id};
        g_contexts.insert(id);
        AddHttpContext(id);
    } catch (...) {
        g_contextPoolSizes.erase(id);
        g_contextRegisteredIds.erase(id);
        g_contexts.erase(id);
        throw;
    }
    return id;
}

int APS5_VABI sceHttpsDisableOption(int id, uint32_t ssl_flags) {
    if (const int error = CheckHttpsFlags(ssl_flags)) return error;
    return CheckHttpObject(id);
}

int APS5_VABI sceHttpSendRequest(int request_id, const void*, size_t) {
    if (const int error = CheckHttpRequest(request_id)) return error;
    return ERROR_NETWORK;
}

int APS5_VABI sceHttpSetAuthEnabled(int id, int enable) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    return SetHttpOption(id, &HttpOptions::authEnabled, enable != 0) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpSetAuthInfoCallback(int id, HttpAuthInfoCallback, void*) {
    return CheckHttpObject(id);
}

int APS5_VABI sceHttpSetCookieEnabled(int id, int enable) {
    return SetHttpCookieEnabled(id, enable) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpSetAutoRedirect(int id, int enable) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    return SetHttpOption(id, &HttpOptions::autoRedirect, enable != 0) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpSetConnectTimeOut(int id, uint32_t usec) {
    return CheckNonzeroOption(id, usec);
}

int APS5_VABI sceHttpSetEpoll(int id, HttpEpollHandle eh, void* user_arg) {
    std::lock_guard lock(g_stateMutex);
    if (g_contexts.empty()) return ERROR_BEFORE_INIT;
    if (!FindEpoll(eh)) return ERROR_INVALID_ID;
    return SetHttpEpollBinding(id, eh, user_arg) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpSetNonblock(int id, int enable) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    return SetHttpOption(id, &HttpOptions::nonblock, enable != 0) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpTrySetNonblock(int id, int enable) {
    return sceHttpSetNonblock(id, enable);
}

int APS5_VABI sceHttpSetRecvTimeOut(int id, uint32_t usec) {
    return CheckNonzeroOption(id, usec);
}

int APS5_VABI sceHttpSetRecvBlockSize(int id, uint32_t) {
    return CheckHttpObject(id);
}

int APS5_VABI sceHttpSetResponseHeaderMaxSize(int id, uint64_t) {
    return CheckHttpObject(id);
}

int APS5_VABI sceHttpSetRequestContentLength(int request_id, uint64_t) {
    return CheckHttpRequest(request_id);
}

int APS5_VABI sceHttpSetResolveRetry(int id, int32_t retry) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    if (retry < 0) return ERROR_INVALID_VALUE;
    return CheckNonzeroOption(id, static_cast<std::uint32_t>(retry));
}

int APS5_VABI sceHttpSetResolveTimeOut(int id, uint32_t usec) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    if (ApplicationCompiledSdkVersion() >= ResolveTimeOutSdkVersion && usec < ResolveTimeOutMinimum) return ERROR_INVALID_VALUE;
    return CheckNonzeroOption(id, usec);
}

int APS5_VABI sceHttpSetSendTimeOut(int id, uint32_t usec) {
    return CheckNonzeroOption(id, usec);
}

int APS5_VABI sceHttpsSetMinSslVersion(int id, uint32_t) {
    return CheckSslObject(id, SslVersionOnRequestSdkVersion);
}

int APS5_VABI sceHttpsSetSslCallback(int id, HttpsCallback, void*) {
    return CheckSslObject(id, 0);
}

int APS5_VABI sceHttpTerm_nid_postfix(int http_ctx_id) {
    decltype(g_epolls) epolls;
    {
        std::lock_guard lock(g_stateMutex);
        g_contextPoolSizes.erase(http_ctx_id);
        g_contextRegisteredIds.erase(http_ctx_id);
        if (g_contexts.empty()) return ERROR_BEFORE_INIT;
        if (g_contexts.erase(http_ctx_id) == 0) return ERROR_INVALID_ID;
        RemoveHttpContext(http_ctx_id);
        if (!g_contexts.empty()) return 0;
        epolls.swap(g_epolls);
    }
    for (const auto& entry : epolls) MarkDestroyed(*entry.second);
    return 0;
}

int APS5_VABI sceHttpUnsetEpoll(int id) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    return SetHttpEpollBinding(id, nullptr, nullptr) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpWaitRequest(HttpEpollHandle eh, HttpNBEvent* nbev, int maxevents, int timeout) {
    std::shared_ptr<HttpEpoll> epoll;
    {
        std::lock_guard lock(g_stateMutex);
        if (g_contexts.empty()) return ERROR_BEFORE_INIT;
        if (!eh || !nbev || maxevents <= 0) return ERROR_INVALID_VALUE;
        epoll = FindEpoll(eh);
        if (!epoll) return ERROR_INVALID_ID;
    }
    std::unique_lock lock(epoll->mutex);
    const auto woken = [&] { return epoll->aborted || epoll->destroyed; };
    if (timeout < 0) {
        while (!woken()) epoll->wake.Wait(lock);
    } else {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::microseconds(timeout);
        while (!woken() && std::chrono::steady_clock::now() < deadline) epoll->wake.WaitUntil(lock, deadline);
    }
    return epoll->aborted ? ERROR_ABORTED : 0;
}

int APS5_VABI sceHttpCreateRequestWithURL(int conn_id, int method, const char* url, uint64_t content_length) {
    (void)method;
    (void)url;
    (void)content_length;
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    AddHttpChild(id, conn_id, HttpObjectKind::Request);
    return id;
}

int APS5_VABI sceHttpReadData(int request_id, void* data, size_t) {
    return AnswerUnsentRequest(request_id, data != nullptr);
}

int APS5_VABI sceHttpRedirectCacheFlush(int http_ctx_id) {
    return CheckHttpContext(http_ctx_id);
}

int APS5_VABI sceHttpSetChunkedTransferEnabled(int id, int enable) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    if (ApplicationCompiledSdkVersion() >= ChunkedTransferSdkVersion && static_cast<std::uint32_t>(enable) > 1) return ERROR_INVALID_VALUE;
    return CheckHttpObject(id);
}

int APS5_VABI sceHttpSetInflateGZIPEnabled(int id, int enable) {
    (void)id;
    if (static_cast<uint32_t>(enable) > 1) return ERROR_INVALID_VALUE;
    return 0;
}

int APS5_VABI sceHttpSetRequestStatusCallback(int id, HttpRequestStatusCallback callback, void* argument) {
    if (id <= 0 || id >= g_nextHandle.load(std::memory_order_relaxed)) return static_cast<int>(0x80431100u);
    std::lock_guard lock(g_statusMutex);
    if (callback) g_statusCallbacks[id] = {callback, argument};
    else g_statusCallbacks.erase(id);
    return 0;
}

int APS5_VABI sceHttpParseResponseHeader(const char* header, std::size_t headerLen, const char* fieldStr,
                                       const char** fieldValue, std::size_t* valueLen) {
    constexpr int invalidResponse = static_cast<int>(0x80432060);
    constexpr int invalidValue = static_cast<int>(0x804321FE);
    constexpr int notFound = static_cast<int>(0x80432025);
    if (!header) return invalidResponse;
    if (!fieldStr || !fieldValue || !valueLen) return invalidValue;

    const auto headerAddress = reinterpret_cast<std::uintptr_t>(header);
    if (headerLen > static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max()) ||
        headerLen > std::numeric_limits<std::uintptr_t>::max() - headerAddress) return invalidResponse;

    std::array<char, 0xfff> field{};
    const auto fieldAddress = reinterpret_cast<std::uintptr_t>(fieldStr);
    std::size_t fieldLen = 0;
    while (fieldLen < field.size()) {
        if (fieldLen > std::numeric_limits<std::uintptr_t>::max() - fieldAddress ||
            !GuestCopyIn_nid_no_patch(&field[fieldLen], reinterpret_cast<const void*>(fieldAddress + fieldLen), 1)) return invalidValue;
        if (field[fieldLen] == '\0') break;
        ++fieldLen;
    }
    if (headerLen == 0) return notFound;
    std::unique_ptr<char, decltype(&std::free)> storage(nullptr, std::free);
    std::size_t capacity = 0;
    std::array<char, 4096> chunk;
    for (std::size_t offset = 0; offset < headerLen;) {
        const auto address = headerAddress + offset;
        const std::size_t count = std::min(headerLen - offset, chunk.size());
        if (!GuestCopyIn_nid_no_patch(chunk.data(), reinterpret_cast<const void*>(address), count)) return invalidResponse;
        if (offset + count > capacity) {
            capacity = std::max(offset + count, capacity + std::min(capacity, headerLen - capacity));
            char* const previous = storage.release();
            const int savedErrno = errno;
            auto* const replacement = static_cast<char*>(std::realloc(previous, capacity));
            errno = savedErrno;
            storage.reset(replacement ? replacement : previous);
            if (!replacement) return invalidResponse;
        }
        std::memcpy(storage.get() + offset, chunk.data(), count);
        offset += count;
    }
    const std::string_view input(storage.get(), headerLen);
    const auto isSpace = [](char c) { return c == ' ' || (c >= '\t' && c <= '\r'); };
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; };
    std::size_t start = 0;
    bool found = false;
    while (start < headerLen) {
        if (!isSpace(input[start]) && fieldLen < headerLen - start && input[start + fieldLen] == ':') {
            std::size_t i = 0;
            while (i < fieldLen && lower(input[start + i]) == lower(field[i])) ++i;
            if (i == fieldLen) {
                start += fieldLen + 1;
                found = true;
                break;
            }
        }
        const auto newline = input.find('\n', start);
        if (newline == std::string_view::npos) break;
        start = newline + 1;
    }
    if (!found) return notFound;

    const auto continues = [&input, headerLen](std::size_t next) { return next < headerLen && (input[next] == ' ' || input[next] == '\t'); };
    const auto empty = [fieldValue, valueLen] {
        return HttpGuest::Store(fieldValue, static_cast<const char*>(nullptr)) && HttpGuest::Store(valueLen, std::size_t{0}) ? 0 : invalidValue;
    };
    while (start < headerLen) {
        const std::size_t lineFeed = input[start] == '\r' && start + 1 < headerLen && input[start + 1] == '\n' ? start + 1 : start;
        if (input[lineFeed] == '\n') {
            if (!continues(lineFeed + 1)) return empty();
            start = lineFeed + 1;
        } else if (isSpace(input[start])) {
            ++start;
        } else {
            break;
        }
    }
    if (start == headerLen) return empty();
    std::size_t end = headerLen;
    std::size_t scan = start;
    while (scan < headerLen) {
        const auto newline = input.find('\n', scan);
        if (newline == std::string_view::npos || newline + 1 == headerLen) break;
        if (continues(newline + 1)) {
            scan = newline + 1;
            continue;
        }
        end = newline > start && input[newline - 1] == '\r' ? newline - 1 : newline;
        break;
    }
    if (end > static_cast<std::size_t>(std::numeric_limits<int>::max())) return invalidResponse;
    const auto* const value = reinterpret_cast<const char*>(headerAddress + start);
    const std::size_t length = end - start;
    return HttpGuest::Store(fieldValue, value) && HttpGuest::Store(valueLen, length) ? static_cast<int>(end) : invalidValue;
}

int APS5_VABI sceHttpCreateRequest2(int conn_id, const char* method, const char* path, uint64_t content_length) {
    (void)method;
    (void)path;
    (void)content_length;
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    AddHttpChild(id, conn_id, HttpObjectKind::Request);
    return id;
}

int APS5_VABI sceHttpsEnableOption(int id, uint32_t ssl_flags) {
    if (const int error = CheckHttpsFlags(ssl_flags)) return error;
    return CheckHttpObject(id);
}

int APS5_VABI sceHttpsLoadCert(int http_ctx_id, int, void*, void*, void*) {
    return CheckHttpContext(http_ctx_id);
}

int APS5_VABI sceHttpsUnloadCert(int http_ctx_id) {
    return CheckHttpContext(http_ctx_id);
}

int APS5_VABI sceHttpGetLastErrno(int request_id, int* errno_out) {
    (void)request_id;
    if (errno_out == nullptr) {
        return ERROR_INVALID_VALUE;
    }
    const int zeroErrno = 0;
    if (!HttpGuest::Store(errno_out, zeroErrno)) {
        return ERROR_INVALID_VALUE;
    }
    return 0;
}

int APS5_VABI sceHttpsGetSslError(int id, int* err_num, uint32_t* detail) {
    (void)id;
    if (err_num == nullptr || detail == nullptr) {
        return ERROR_INVALID_VALUE;
    }
    const int zeroErr = 0;
    const uint32_t zeroDetail = 0;
    const int savedErrno = errno;
    const bool copiedErr = GuestCopyOut_nid_no_patch(err_num, &zeroErr, sizeof(zeroErr));
    const bool copiedDetail = GuestCopyOut_nid_no_patch(detail, &zeroDetail, sizeof(zeroDetail));
    errno = savedErrno;
    if (!copiedErr || !copiedDetail) {
        return ERROR_INVALID_VALUE;
    }
    return 0;
}

int APS5_VABI sceHttpSetCookieRecvCallback(int id, HttpCookieRecvCallback, void*) {
    return CheckHttpObject(id);
}

int APS5_VABI sceHttpsSetSslVersion(int id, int) {
    return CheckSslObject(id, SslVersionOnRequestSdkVersion);
}

int APS5_VABI sceHttpSetRedirectCallback(int id, HttpRedirectCallback, void*) {
    return CheckHttpObject(id);
}

int APS5_VABI sceHttpAbortWaitRequest(HttpEpollHandle eh) {
    std::shared_ptr<HttpEpoll> epoll;
    {
        std::lock_guard lock(g_stateMutex);
        if (g_contexts.empty()) return ERROR_BEFORE_INIT;
        if (!eh) return ERROR_INVALID_VALUE;
        epoll = FindEpoll(eh);
        if (!epoll) return ERROR_INVALID_ID;
    }
    std::lock_guard lock(epoll->mutex);
    epoll->aborted = true;
    epoll->wake.NotifyAll();
    return 0;
}

int APS5_VABI sceHttpsGetCaList(int http_ctx_id, HttpsCaList* ca_list) {
    (void)http_ctx_id;
    if (!ca_list) return ERROR_INVALID_VALUE;
    if (!HttpGuest::Store(ca_list, HttpsCaList{nullptr, 0})) return ERROR_INVALID_VALUE;
    return 0;
}

int APS5_VABI sceHttpsFreeCaList(int http_ctx_id, HttpsCaList* ca_list) {
    (void)http_ctx_id;
    if (!ca_list) return ERROR_INVALID_VALUE;
    if (!HttpGuest::Store(ca_list, HttpsCaList{nullptr, 0})) return ERROR_INVALID_VALUE;
    return 0;
}

int APS5_VABI sceHttpAuthCacheImport(int contextId, const void* buffer, std::size_t size) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceHttpAuthCacheExport(int contextId, void* buffer, std::size_t size, std::size_t* requiredSize) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceHttpDbgEnableProfile(void) {
    return 0;
}

int APS5_VABI sceHttpDbgSetPrintf(void) {
    return 0;
}

int APS5_VABI sceHttpDbgShowStat(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceHttpDbgShowConnectionStat(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceHttpDbgShowRequestStat(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceHttpDbgShowMemoryPoolStat(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceHttpDbgGetConnectionStat(std::int32_t connectionId, HttpConnectionStat* stat) {
    if (!stat) NotImplemented_nid_no_patch("sceHttpDbgGetConnectionStat (null stat)");
    if (connectionId != -1) NotImplemented_nid_no_patch("sceHttpDbgGetConnectionStat (connectionId other than -1)");
    if (HttpInitialised()) NotImplemented_nid_no_patch("sceHttpDbgGetConnectionStat (initialized library)");
    return ERROR_INVALID_ID;
}

int APS5_VABI sceHttpDbgGetRequestStat(std::int32_t requestId, HttpRequestStat* stat) {
    if (!stat) NotImplemented_nid_no_patch("sceHttpDbgGetRequestStat (null stat)");
    if (requestId != -1) NotImplemented_nid_no_patch("sceHttpDbgGetRequestStat (requestId other than -1)");
    if (HttpInitialised()) NotImplemented_nid_no_patch("sceHttpDbgGetRequestStat (initialized library)");
    return ERROR_INVALID_ID;
}

int APS5_VABI sceHttpAddRequestHeaderRaw(int id, const char* header, int mode) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceHttpRemoveRequestHeader(int id, const char* name) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    if (!name) return ERROR_HTTP_NOT_FOUND;
    if (!FindHttpObjectKind(id)) return ERROR_INVALID_ID;
    std::string headerName;
    if (!HttpGuest::CopyText(name, HeaderNameLimit, headerName)) return ERROR_INVALID_VALUE;
    return RemoveHttpHeader(id, headerName);
}

int APS5_VABI sceHttpGetAuthEnabled(int id, int* enable) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    if (!enable) return ERROR_INVALID_VALUE;
    const auto options = FindHttpOptions(id);
    if (!options) return ERROR_INVALID_ID;
    if (!HttpGuest::Store(enable, options->authEnabled ? 1 : 0)) return ERROR_INVALID_VALUE;
    return 0;
}

int APS5_VABI sceHttpSetEpollId(std::int32_t id, std::int32_t epollId, void* userArg) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    (void)userArg;
    return SetHttpEpollId(id, epollId) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpGetEpollId(std::int32_t id, std::int32_t* epollId, void** userArg) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    if (!epollId) return ERROR_INVALID_VALUE;
    const auto options = FindHttpOptions(id);
    if (!options) return ERROR_INVALID_ID;
    if (!HttpGuest::Store(epollId, options->epollId)) return ERROR_INVALID_VALUE;
    (void)userArg;
    return 0;
}

int APS5_VABI sceHttpGetCookieEnabled(int id, int* enable) {
    if (!enable) return HttpInitialised() ? ERROR_INVALID_VALUE : ERROR_BEFORE_INIT;
    const auto options = FindHttpOptions(id);
    if (!options) return ERROR_INVALID_ID;
    if (!HttpGuest::Store(enable, options->cookieEnabled)) return ERROR_INVALID_VALUE;
    return 0;
}

int APS5_VABI sceHttpSetCookieSendCallback(std::int32_t id, HttpCookieSendCallback, void*) {
    return CheckHttpObject(id);
}

int APS5_VABI sceHttpCookieExport(int contextId, void* buffer, std::size_t size, std::size_t* requiredSize) {
    return ExportHttpCookies(contextId, buffer, size, requiredSize);
}

int APS5_VABI sceHttpCookieImport(int contextId, const void* buffer, std::size_t size) {
    return ImportHttpCookies(contextId, buffer, size);
}

int APS5_VABI sceHttpSetPriorityOption(int id, int priority) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    (void)priority;
    return FindHttpOptions(id) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpSetPolicyOption(int id, int policy) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    (void)policy;
    return FindHttpOptions(id) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpRequestGetAllHeaders(int requestId, HttpRequestHeader* headers, std::uint32_t* headerCount, char* contentLength, std::size_t* contentLengthSize) {
    if (!headers) NotImplemented_nid_no_patch("sceHttpRequestGetAllHeaders (null headers)");
    if (!headerCount) NotImplemented_nid_no_patch("sceHttpRequestGetAllHeaders (null headerCount)");
    if (!contentLength) NotImplemented_nid_no_patch("sceHttpRequestGetAllHeaders (null contentLength)");
    if (!contentLengthSize) NotImplemented_nid_no_patch("sceHttpRequestGetAllHeaders (null contentLengthSize)");
    if (requestId != 0) NotImplemented_nid_no_patch("sceHttpRequestGetAllHeaders (requestId other than 0)");
    if (HttpInitialised()) NotImplemented_nid_no_patch("sceHttpRequestGetAllHeaders (initialized library)");
    return ERROR_INVALID_ID;
}

int APS5_VABI sceHttpSetDefaultAcceptEncodingGZIPEnabled(int http_ctx_id, int enable) {
    std::lock_guard lock(g_stateMutex);
    if (g_contexts.empty()) return ERROR_BEFORE_INIT;
    return SetHttpContextAcceptEncodingGzip(http_ctx_id, enable != 0) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpSetProxy(int id, int httpProxyConf, int wlanProxyConf, const char* hostname, std::uint16_t port) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    if (!hostname) return ERROR_INVALID_VALUE;
    std::string host;
    if (!HttpGuest::CopyText(hostname, std::numeric_limits<std::size_t>::max(), host)) return ERROR_INVALID_VALUE;
    return SetHttpProxy(id, httpProxyConf, wlanProxyConf, std::move(host), port) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpSetHttp09Enabled(int id, int enabled) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    (void)enabled;
    return FindHttpOptions(id) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpGetRegisteredCtxIds(int contextId, int* netPoolId, int* sslContextId) {
    if (!netPoolId || !sslContextId) APS5_INVALID_ARG_EX;
    std::lock_guard lock(g_stateMutex);
    if (g_contexts.empty()) return ERROR_BEFORE_INIT;
    const auto ids = g_contextRegisteredIds.find(contextId);
    if (ids == g_contextRegisteredIds.end()) return ERROR_INVALID_ID;
    if (!HttpGuest::Store(netPoolId, static_cast<int>(ids->second.first))) return ERROR_INVALID_VALUE;
    if (!HttpGuest::Store(sslContextId, static_cast<int>(ids->second.second))) return ERROR_INVALID_VALUE;
    return 0;
}

int APS5_VABI sceHttpGetConnectionStat(std::int32_t connectionId, HttpConnectionStat* stat) {
    static_assert(sizeof(HttpConnectionStat) == 16);
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    if (!stat) return ERROR_INVALID_VALUE;
    const auto options = FindHttpOptions(connectionId);
    if (!options) return ERROR_INVALID_ID;
    if (!HttpGuest::Store(stat, HttpConnectionStat{})) return ERROR_INVALID_VALUE;
    return 0;
}

int APS5_VABI sceHttpAddQuery(int id, const char* query) {
    if (!query) return ERROR_INVALID_VALUE;
    return IsHttpRequest(id) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpSetDelayBuildRequestEnabled(int id, int enabled) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    return SetHttpOption(id, &HttpOptions::delayBuildRequest, enabled != 0) ? 0 : ERROR_INVALID_ID;
}

}
