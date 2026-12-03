#include "prx/libSceHttp/include/Http.hpp"
#include <cerrno>
#include <cstdint>
#include <cstddef>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceHttp/src/Cookies.hpp"
#include "prx/libSceHttp/src/GuestAccess.hpp"
#include "prx/libSceHttp/src/HttpErrors.hpp"
#include "prx/libSceHttp/src/Options.hpp"
#include "prx/libSceHttp/src/Request.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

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

extern "C" {

int APS5_VABI sceHttpAbortRequest(int request_id) {
    (void)request_id;
    return 0;
}

int APS5_VABI sceHttpAbortRequestForce(int request_id) {
    return sceHttpAbortRequest(request_id);
}

int APS5_VABI sceHttpAddRequestHeader(int id, const char* name, const char* value, uint32_t mode) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    return AddHttpRequestHeader(id, name, value, mode);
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
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    AddHttpChild(id, tmpl_id);
    const int result = AddHttpTransportConnection(id, tmpl_id, server_name, scheme, port, enable_keep_alive != 0);
    if (result != 0) {
        RemoveHttpObject(id);
        return result;
    }
    return id;
}

int APS5_VABI sceHttpCreateConnectionWithURL(int tmpl_id, const char* url, int enable_keep_alive) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    AddHttpChild(id, tmpl_id);
    const int result = AddHttpTransportConnectionWithUrl(id, tmpl_id, url, enable_keep_alive != 0);
    if (result != 0) {
        RemoveHttpObject(id);
        return result;
    }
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
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    AddHttpChild(id, conn_id);
    const int result = AddHttpTransportRequest(id, conn_id, method, path, content_length);
    if (result != 0) {
        RemoveHttpObject(id);
        return result;
    }
    return id;
}

int APS5_VABI sceHttpCreateRequestWithURL2(int conn_id, const char* method, const char* url, uint64_t content_length) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    AddHttpChild(id, conn_id);
    const int result = AddHttpTransportRequestWithMethod(id, conn_id, method, url, content_length);
    if (result != 0) {
        RemoveHttpObject(id);
        return result;
    }
    return id;
}

int APS5_VABI sceHttpCreateTemplate(int http_ctx_id, const char* user_agent, int http_ver, int is_auto_proxy_conf) {
    (void)is_auto_proxy_conf;
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    if (!user_agent) return ERROR_INVALID_VALUE;
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    AddHttpTemplate(id, http_ctx_id);
    const int result = AddHttpTransportTemplate(id, http_ctx_id, user_agent, http_ver);
    if (result != 0) {
        RemoveHttpObject(id);
        return result;
    }
    return id;
}

int APS5_VABI sceHttpDeleteConnection(int conn_id) {
    RemoveHttpTransportConnection(conn_id);
    RemoveHttpObject(conn_id);
    return 0;
}

int APS5_VABI sceHttpDeleteRequest(int req_id) {
    RemoveHttpTransportRequest(req_id);
    RemoveHttpObject(req_id);
    std::lock_guard lock(g_statusMutex);
    g_statusCallbacks.erase(req_id);
    return 0;
}

int APS5_VABI sceHttpDeleteTemplate(int tmpl_id) {
    RemoveHttpTransportTemplate(tmpl_id);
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
    return GetHttpRequestAllResponseHeaders(request_id, header, header_size);
}

int APS5_VABI sceHttpGetResponseContentLength(int request_id, int* result, uint64_t* content_length) {
    return GetHttpRequestContentLength(request_id, result, content_length);
}

int APS5_VABI sceHttpGetStatusCode(int request_id, int* status_code) {
    return GetHttpRequestStatusCode(request_id, status_code);
}

int APS5_VABI sceHttpInit_nid_postfix(int memid, int ssl_ctx_id, uint64_t pool_size) {
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    std::lock_guard lock(g_stateMutex);
    try {
        g_contextPoolSizes[id] = pool_size;
        g_contextRegisteredIds[id] = {memid, ssl_ctx_id};
        g_contexts.insert(id);
        AddHttpContext(id);
        AddHttpTransportContext(id, memid, ssl_ctx_id);
    } catch (...) {
        RemoveHttpTransportContext(id);
        RemoveHttpContext(id);
        g_contextPoolSizes.erase(id);
        g_contextRegisteredIds.erase(id);
        g_contexts.erase(id);
        throw;
    }
    return id;
}

int APS5_VABI sceHttpsDisableOption(int id, uint32_t ssl_flags) {
    (void)id;
    (void)ssl_flags;
    return 0;
}

int APS5_VABI sceHttpSendRequest(int request_id, const void* post_data, size_t size) {
    return SendHttpRequest(request_id, post_data, size);
}

int APS5_VABI sceHttpSetAuthEnabled(int id, int enable) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    return SetHttpOption(id, &HttpOptions::authEnabled, enable != 0) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpSetAuthInfoCallback(int id, HttpAuthInfoCallback callback, void* userArg) {
    (void)id;
    (void)callback;
    (void)userArg;
    return 0;
}

int APS5_VABI sceHttpSetCookieEnabled(int id, int enable) {
    return SetHttpCookieEnabled(id, enable) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpSetAutoRedirect(int id, int enable) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    return SetHttpOption(id, &HttpOptions::autoRedirect, enable != 0) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpSetConnectTimeOut(int id, uint32_t usec) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    return SetHttpTransportTimeout(id, 1, usec) ? 0 : ERROR_INVALID_ID;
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
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    return SetHttpTransportTimeout(id, 3, usec) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpSetRecvBlockSize(int id, uint32_t block_size) {
    (void)id;
    (void)block_size;
    return 0;
}

int APS5_VABI sceHttpSetResponseHeaderMaxSize(int id, uint64_t header_size) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    if (header_size == 0) return ERROR_INVALID_VALUE;
    return SetHttpTransportResponseHeaderMaxSize(id, header_size) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpSetRequestContentLength(int request_id, uint64_t content_length) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    return SetHttpRequestContentLength(request_id, content_length);
}

int APS5_VABI sceHttpSetResolveRetry(int id, int32_t retry) {
    (void)id;
    (void)retry;
    return 0;
}

int APS5_VABI sceHttpSetResolveTimeOut(int id, uint32_t usec) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    return SetHttpTransportTimeout(id, 0, usec) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpSetSendTimeOut(int id, uint32_t usec) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    return SetHttpTransportTimeout(id, 2, usec) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpsSetMinSslVersion(int id, uint32_t ssl_version) {
    (void)id;
    (void)ssl_version;
    return 0;
}

int APS5_VABI sceHttpsSetSslCallback(int id, HttpsCallback cbfunc, void* user_arg) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    return SetHttpTransportSslCallback(id, cbfunc, user_arg) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttpTerm_nid_postfix(int http_ctx_id) {
    decltype(g_epolls) epolls;
    {
        std::lock_guard lock(g_stateMutex);
        if (g_contexts.empty()) return ERROR_BEFORE_INIT;
        if (g_contexts.erase(http_ctx_id) == 0) return ERROR_INVALID_ID;
        g_contextPoolSizes.erase(http_ctx_id);
        g_contextRegisteredIds.erase(http_ctx_id);
        RemoveHttpContext(http_ctx_id);
        RemoveHttpTransportContext(http_ctx_id);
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
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    AddHttpChild(id, conn_id);
    static constexpr const char* methods[]{"GET", "POST", "HEAD", "OPTIONS", "PUT", "DELETE", "TRACE", "CONNECT"};
    const int result = method < 0 || method >= 8 ? ERROR_INVALID_VALUE :
        AddHttpTransportRequestWithMethod(id, conn_id, methods[method], url, content_length);
    if (result != 0) {
        RemoveHttpObject(id);
        return result;
    }
    return id;
}

int APS5_VABI sceHttpReadData(int request_id, void* data, size_t size) {
    return ReadHttpRequestData(request_id, data, size);
}

int APS5_VABI sceHttpRedirectCacheFlush(int http_ctx_id) {
    (void)http_ctx_id;
    return 0;
}

int APS5_VABI sceHttpSetChunkedTransferEnabled(int id, int enable) {
    (void)id;
    (void)enable;
    return 0;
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

    std::size_t fieldLen = 0;
    while (fieldLen < 0xfff && fieldStr[fieldLen] != '\0') ++fieldLen;
    const std::string_view input(header, headerLen);
    const auto isSpace = [](char c) { return c == ' ' || (c >= '\t' && c <= '\r'); };
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; };
    std::size_t start = 0;
    bool found = false;
    while (start < headerLen) {
        if (!isSpace(input[start]) && fieldLen < headerLen - start && input[start + fieldLen] == ':') {
            std::size_t i = 0;
            while (i < fieldLen && lower(input[start + i]) == lower(fieldStr[i])) ++i;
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
        *fieldValue = nullptr;
        *valueLen = 0;
        return 0;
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
    if (end > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::out_of_range("sceHttpParseResponseHeader: value end exceeds int");
    }
    *fieldValue = header + start;
    *valueLen = end - start;
    return static_cast<int>(end);
}

int APS5_VABI sceHttpCreateRequest2(int conn_id, const char* method, const char* path, uint64_t content_length) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    AddHttpChild(id, conn_id);
    const int result = AddHttpTransportRequestWithMethodAndPath(id, conn_id, method, path, content_length);
    if (result != 0) {
        RemoveHttpObject(id);
        return result;
    }
    return id;
}

int APS5_VABI sceHttpsEnableOption(int id, uint32_t ssl_flags) {
    (void)id;
    (void)ssl_flags;
    return 0;
}

int APS5_VABI sceHttpsLoadCert(int http_ctx_id, int num, void* ca_list, void* cert, void* key) {
    (void)http_ctx_id;
    (void)num;
    (void)ca_list;
    (void)cert;
    (void)key;
    return 0;
}

int APS5_VABI sceHttpsUnloadCert(int http_ctx_id) {
    (void)http_ctx_id;
    return 0;
}

int APS5_VABI sceHttpGetLastErrno(int request_id, int* errno_out) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    int lastError = 0;
    if (errno_out == nullptr || !GuestCopyIn_nid_no_patch(&lastError, errno_out, sizeof(lastError))) {
        return ERROR_INVALID_VALUE;
    }
    if (const int result = GetHttpRequestLastErrno(request_id, &lastError); result != 0) return result;
    if (!HttpGuest::Store(errno_out, lastError)) {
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

int APS5_VABI sceHttpSetCookieRecvCallback(int id, HttpCookieRecvCallback cbfunc, void* user_arg) {
    (void)id;
    (void)cbfunc;
    (void)user_arg;
    return 0;
}

int APS5_VABI sceHttpsSetSslVersion(int id, int ssl_version) {
    (void)id;
    (void)ssl_version;
    return 0;
}

int APS5_VABI sceHttpSetRedirectCallback(int id, HttpRedirectCallback cbfunc, void* user_arg) {
    (void)id;
    (void)cbfunc;
    (void)user_arg;
    return 0;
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
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceHttpDbgGetRequestStat(std::int32_t requestId, HttpRequestStat* stat) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceHttpAddRequestHeaderRaw(int id, const char* header, int mode) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    return AddHttpRequestHeaderRaw(id, header, mode);
}

int APS5_VABI sceHttpRemoveRequestHeader(int id, const char* name) {
    (void)id;
    (void)name;
    return 0;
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

int APS5_VABI sceHttpSetCookieSendCallback(std::int32_t id, HttpCookieSendCallback callback, void* userArg) {
    (void)id;
    (void)callback;
    (void)userArg;
    return 0;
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
    NotImplemented_nid_no_patch(__func__);
    return 0;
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
    (void)id;
    (void)query;
    return 0;
}

int APS5_VABI sceHttpSetDelayBuildRequestEnabled(int id, int enabled) {
    if (!HttpInitialised()) return ERROR_BEFORE_INIT;
    return SetHttpOption(id, &HttpOptions::delayBuildRequest, enabled != 0) ? 0 : ERROR_INVALID_ID;
}

}
