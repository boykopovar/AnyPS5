#include "prx/libSceHttp2/include/Http2.hpp"
#include <cstdint>
#include <cstddef>
#include <cstring>
#include "SceTypes.hpp"
#include "Transport.hpp"
#include "Cookies.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "GuestAccess.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libSceHttp/include/Http.hpp"
#include "prx/libSceSsl/include/Ssl.hpp"
#include <atomic>
#include <mutex>
#include <memory>
#include <limits>
#include <stdexcept>
#include <string>
#include <deque>
#include <type_traits>
#include <unordered_map>

static constexpr int ERROR_INVALID_ID = static_cast<int>(0x817B1100);
static constexpr int ERROR_NULL_POINTER = static_cast<int>(0x817B1225);
static constexpr int ERROR_NOT_FOUND = static_cast<int>(0x817B1025);
static constexpr int ERROR_INVALID_VALUE = static_cast<int>(0x817B11FE);
static constexpr int ERROR_HTTP_INVALID_VALUE = static_cast<int>(0x804311FE);
static constexpr int ERROR_SSL_POOL_TOO_SMALL = static_cast<int>(0x817B121C);
static constexpr int ERROR_POOL_TOO_SMALL = static_cast<int>(0x817B121D);
static constexpr int ERROR_NOT_CONNECTED = static_cast<int>(0x817B1065);
static constexpr int ERROR_UNSUPPORTED_SCHEME = static_cast<int>(0x817B1061);
static constexpr std::uint32_t WEBSOCKET_MIN_PERIOD = 1000000;
static constexpr int ERROR_HTTP2_ASYNC_NOT_SUPPORTED = static_cast<int>(0x80436063);

static std::mutex g_completionsMutex;
static std::unordered_map<int, std::deque<Http2AsyncResult>> g_completions;

enum class Http2Kind : std::uint8_t { Context, Template, Request, CookieBox };

struct Http2Handle {
    Http2Kind kind;
    int owner;
    std::size_t poolSize;
    std::shared_ptr<void> poolMemory;
    int sslContext = 0;
    int version = 0;
    Http2::Settings settings;
    std::string method, url;
    std::shared_ptr<Http2::Request> transport;
    std::shared_ptr<Http2::Capacity> capacity;
    bool webSocket = false;
};

static std::atomic<int> g_nextHandle{1};
static std::mutex g_handlesMutex;
static std::unordered_map<int, Http2Handle> g_handles;

static Http2Handle* FindHandle(int id, Http2Kind kind) {
    const auto entry = g_handles.find(id);
    return entry != g_handles.end() && entry->second.kind == kind ? &entry->second : nullptr;
}

static Http2Handle* FindAnyHandle(int id) {
    const auto entry = g_handles.find(id);
    return entry != g_handles.end() ? &entry->second : nullptr;
}

static void ReleaseOwnedHandles(int owner, bool terminated) {
    for (;;) {
        auto child = g_handles.end();
        for (auto entry = g_handles.begin(); entry != g_handles.end(); ++entry) {
            if (entry->second.owner == owner) { child = entry; break; }
        }
        if (child == g_handles.end()) return;
        const int id = child->first;
        ReleaseOwnedHandles(id, terminated);
        auto& handle = g_handles.at(id);
        if (handle.transport) handle.transport->Stop(terminated);
        {
            std::lock_guard lock(g_completionsMutex);
            g_completions.erase(id);
        }
        g_handles.erase(id);
    }
}

static void PrepareTransport(int id, Http2Handle& handle) {
    if (!handle.transport) {
        handle.transport = Http2::CreateRequest_nid_no_patch(id, handle.version, handle.sslContext, handle.capacity, handle.settings, handle.method, handle.url);
    }
}

static int CompleteAsync(const char* function, int req_id, const void* postData, std::size_t size, const Http2AsyncOption* kqueue_option, const void* option) {
    if (std::getenv("APS5_NET_DISCONNECTED") == nullptr) {
        NotImplemented_nid_no_patch(function);
        return 0;
    }
    if (option != nullptr) {
        NotImplemented_nid_no_patch(function);
        return 0;
    }
    std::lock_guard handlesLock(g_handlesMutex);
    auto* handle = FindHandle(req_id, Http2Kind::Request);
    if (!handle) return ERROR_INVALID_ID;
    PrepareTransport(req_id, *handle);
    const int result = handle->transport->Send(postData, size);
    std::lock_guard completionsLock(g_completionsMutex);
    if (kqueue_option != nullptr) {
        if (sceKernelTriggerUserEvent(kqueue_option->equeue, kqueue_option->user_event_id, kqueue_option->user_data) != 0) {
            NotImplemented_nid_no_patch(function);
            return 0;
        }
    }
    Http2AsyncResult completion{};
    completion.req_id = req_id;
    completion.result = result;
    g_completions[req_id].push_back(completion);
    return 0;
}

static bool IsWebSocket(int id) {
    std::lock_guard lock(g_handlesMutex);
    const Http2Handle* handle = FindHandle(id, Http2Kind::Request);
    return handle != nullptr && handle->webSocket;
}

static int WebSocketScheme(const char* url) {
    std::size_t required = 0;
    if (const int result = sceHttpUriParse(nullptr, url, nullptr, &required, 0); result < 0) return result;
    std::vector<char> pool(required);
    SceHttpUriElement element{};
    if (const int result = sceHttpUriParse(&element, url, pool.data(), nullptr, pool.size()); result < 0) return result;
    if (strcasecmp_nid_postfix(element.scheme, "ws") == 0 || strcasecmp_nid_postfix(element.scheme, "wss") == 0) return 0;
    return ERROR_UNSUPPORTED_SCHEME;
}

static bool HasSettings(const Http2Handle& handle) {
    return handle.kind == Http2Kind::Template || handle.kind == Http2Kind::Request;
}

template<class TUpdate>
static int Update(int id, const char* function, TUpdate update, bool otherKindsAreInvalid = false, bool contextHasSettings = false) {
    std::lock_guard lock(g_handlesMutex);
    auto* handle = FindAnyHandle(id);
    if (!handle) return ERROR_INVALID_ID;
    if (!HasSettings(*handle) && !(contextHasSettings && handle->kind == Http2Kind::Context)) {
        if (otherKindsAreInvalid) return ERROR_INVALID_ID;
        NotImplemented_nid_no_patch(function);
    }
    if (handle->transport) NotImplemented_nid_no_patch(function);
    if constexpr (std::is_void_v<std::invoke_result_t<TUpdate, Http2::Settings&>>) {
        update(handle->settings);
        return 0;
    } else {
        return update(handle->settings);
    }
}

template<class TRead>
static int Read(int id, TRead read) {
    std::lock_guard lock(g_handlesMutex);
    const auto* handle = FindAnyHandle(id);
    if (!handle || !HasSettings(*handle)) return ERROR_INVALID_ID;
    return read(handle->settings);
}

static bool IsConnectionHeader(const char* name) {
    static constexpr char Connection[] = "connection";
    for (std::size_t i = 0; i < sizeof(Connection); ++i) {
        const char c = name[i] >= 'A' && name[i] <= 'Z' ? static_cast<char>(name[i] - 'A' + 'a') : name[i];
        if (c != Connection[i]) return false;
    }
    return true;
}

static std::shared_ptr<Http2::Request> Transport(int id, bool create) {
    std::lock_guard lock(g_handlesMutex);
    auto* handle = FindHandle(id, Http2Kind::Request);
    if (!handle) return nullptr;
    if (create) PrepareTransport(id, *handle);
    if (!handle->transport) NotImplemented_nid_no_patch("sceHttp2: request has not been sent");
    return handle->transport;
}


static int MapPool(const char* name, std::size_t size, std::shared_ptr<void>& memory) {
    void* address = nullptr;
    if (const int result = sceKernelMapNamedFlexibleMemory(&address, size, 3, 0, name); result != 0) return result;
    memory.reset(address, [size](void* mapped) { sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), size); });
    return 0;
}

static std::int32_t PoolRequestCapacity(std::size_t size) {
    return static_cast<std::int32_t>((size / 0x40000) * 3);
}

extern "C" {

int APS5_VABI sceHttp2AddRequestHeader(int id, const char* name, const char* value, uint32_t mode) {
    if (mode > 1) return ERROR_INVALID_VALUE;
    if (name && IsConnectionHeader(name)) return ERROR_HTTP_INVALID_VALUE;
    return Update(id, __func__, [&](auto& settings) { return Http2::AddHeader(settings, name, value, mode); }, true);
}

int APS5_VABI sceHttp2CreateRequestWithURL(int tmpl_id, const char* method, const char* url, uint64_t content_length) {
    std::lock_guard lock(g_handlesMutex);
    const auto* parent = FindHandle(tmpl_id, Http2Kind::Template);
    if (!parent) return ERROR_INVALID_ID;
    if (!method || !url) NotImplemented_nid_no_patch(__func__);
    Http2Handle handle{Http2Kind::Request, tmpl_id, 0};
    handle.sslContext = parent->sslContext;
    handle.capacity = parent->capacity;
    handle.version = parent->version;
    handle.settings = parent->settings;
    handle.settings.contentLength = content_length;
    handle.method = method;
    handle.url = url;
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    g_handles.emplace(id, std::move(handle));
    return id;
}

int APS5_VABI sceHttp2CreateTemplate(int lib_http2_ctx_id, const char* user_agent, int http_ver, int is_auto_proxy_conf) {
    std::lock_guard lock(g_handlesMutex);
    const auto* parent = FindHandle(lib_http2_ctx_id, Http2Kind::Context);
    if (!parent) return ERROR_INVALID_ID;
    if (!user_agent) NotImplemented_nid_no_patch(__func__);
    if ((is_auto_proxy_conf != 0 && is_auto_proxy_conf != 1) || http_ver < 1 || http_ver > 3) NotImplemented_nid_no_patch(__func__);
    Http2Handle handle{Http2Kind::Template, lib_http2_ctx_id, 0};
    handle.sslContext = parent->sslContext;
    handle.capacity = parent->capacity;
    handle.version = http_ver;
    handle.settings = parent->settings;
    handle.settings.userAgent = user_agent;
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    g_handles.emplace(id, std::move(handle));
    return id;
}

int APS5_VABI sceHttp2DeleteRequest(int req_id) {
    std::lock_guard lock(g_handlesMutex);
    auto* handle = FindHandle(req_id, Http2Kind::Request);
    if (!handle) return ERROR_INVALID_ID;
    if (handle->transport) handle->transport->Stop(false);
    {
        std::lock_guard completionsLock(g_completionsMutex);
        g_completions.erase(req_id);
    }
    g_handles.erase(req_id);
    return 0;
}

int APS5_VABI sceHttp2DeleteTemplate(int tmpl_id) {
    std::lock_guard lock(g_handlesMutex);
    if (!FindHandle(tmpl_id, Http2Kind::Template)) return ERROR_INVALID_ID;
    ReleaseOwnedHandles(tmpl_id, false);
    g_handles.erase(tmpl_id);
    return 0;
}

int APS5_VABI sceHttp2GetAllResponseHeaders(int req_id, char** header, size_t* header_size) {
    {
        std::lock_guard lock(g_handlesMutex);
        const auto* handle = FindHandle(req_id, Http2Kind::Request);
        if (!handle) return ERROR_INVALID_ID;
        if (!handle->transport) return ERROR_NOT_CONNECTED;
    }
    const auto request = Transport(req_id, false);
    return request ? request->Headers(header, header_size) : ERROR_INVALID_ID;
}

int APS5_VABI sceHttp2GetAllTrailingHeaders(int req_id, char** header, size_t* header_size) {
    const auto request = Transport(req_id, false);
    return request ? request->TrailingHeaders(header, header_size) : ERROR_INVALID_ID;
}

int APS5_VABI sceHttp2GetResponseContentLength(int req_id, int* result, uint64_t* content_length) {
    {
        std::lock_guard lock(g_handlesMutex);
        const auto* handle = FindHandle(req_id, Http2Kind::Request);
        if (!handle) return ERROR_INVALID_ID;
        if (!handle->transport) return ERROR_NOT_CONNECTED;
    }
    const auto request = Transport(req_id, false);
    return request ? request->ContentLength(result, content_length) : ERROR_INVALID_ID;
}

int APS5_VABI sceHttp2GetStatusCode(int req_id, int* status_code) {
    const auto request = Transport(req_id, false);
    if (!request) return ERROR_INVALID_ID;
    if (!status_code) return request->Status(status_code);
    int status = 0;
    const int result = request->Status(&status);
    if (result != 0) return result;
    return Http2Guest::Store(status_code, status) ? 0 : ERROR_NULL_POINTER;
}

int APS5_VABI sceHttp2Init(int libnetMemId, int libsslCtxId, size_t poolSize, int maxConcurrentRequest) {
    if (maxConcurrentRequest == 0) return ERROR_INVALID_VALUE;
    SceSsl::MemoryPoolStats ssl{};
    if (const int result = sceSslGetMemoryPoolStats(libsslCtxId, &ssl); result < 0) return result;
    if (PoolRequestCapacity(ssl.poolSize - ssl.currentInuseSize + 0x1da0) < maxConcurrentRequest) return ERROR_SSL_POOL_TOO_SMALL;
    constexpr auto pageMask = std::size_t{0x3fff};
    constexpr auto largestPool = std::numeric_limits<std::size_t>::max() - 0x7fff;
    const auto mappedSize = poolSize >= largestPool ? largestPool : (poolSize + pageMask) & ~pageMask;
    if (PoolRequestCapacity(mappedSize) < maxConcurrentRequest) return ERROR_POOL_TOO_SMALL;
    std::shared_ptr<void> mapping;
    if (const int result = MapPool("SceLibHttp2", mappedSize, mapping); result != 0) return result;
    void* arena = sceLibcMspaceCreate_nid_postfix("SceLibHttp2", mapping.get(), mappedSize, 0);
    if (!arena) return 0;
    std::shared_ptr<void> pool(arena, [mapping = std::move(mapping)](void* heap) { sceLibcMspaceDestroy_nid_postfix(heap); });
    if (!sceLibcMspaceCalloc_nid_postfix(arena, 1, 0x1078)) return static_cast<int>(0x817B1022);
    Http2Handle handle{Http2Kind::Context, 0, mappedSize, std::move(pool)};
    handle.sslContext = libsslCtxId;
    handle.capacity = Http2::CreateCapacity_nid_no_patch(maxConcurrentRequest);
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    std::lock_guard lock(g_handlesMutex);
    g_handles.emplace(id, std::move(handle));
    return id;
}

int APS5_VABI sceHttp2ReadData(int req_id, void* data, size_t size) {
    const auto request = Transport(req_id, false);
    return request ? request->Read(data, size) : ERROR_INVALID_ID;
}

int APS5_VABI sceHttp2ReadDataAsync(int req_id, void* data, size_t size, void* kqueue_option, void* option) {
    return ERROR_HTTP2_ASYNC_NOT_SUPPORTED;
}

int APS5_VABI sceHttp2SendRequest(int req_id, const void* post_data, size_t size) {
    const auto request = Transport(req_id, true);
    return request ? request->Send(post_data, size) : ERROR_INVALID_ID;
}

int APS5_VABI sceHttp2SendRequestAsync(int req_id, const void* post_data, size_t size, Http2AsyncOption* kqueue_option, void* option) {
    return CompleteAsync(__func__, req_id, post_data, size, kqueue_option, option);
}

int APS5_VABI sceHttp2SetAuthEnabled(int id, int is_enable) {
    return Update(id, __func__, [&](auto& settings) { settings.auth = is_enable != 0; }, true);
}

int APS5_VABI sceHttp2SetAutoRedirect(int id, int enable) {
    return Update(id, __func__, [&](auto& settings) { settings.redirect = enable; }, true);
}

int APS5_VABI sceHttp2SetConnectionWaitTimeOut(int id, uint32_t usec) {
    return Update(id, __func__, [&](auto& settings) {
        if (!usec) NotImplemented_nid_no_patch("sceHttp2SetConnectionWaitTimeOut");
        settings.connectionWaitTimeout = usec;
    });
}

int APS5_VABI sceHttp2SetConnectTimeOut(int id, uint32_t usec) {
    return Update(id, __func__, [&](auto& settings) {
        if (!usec) NotImplemented_nid_no_patch("sceHttp2SetConnectTimeOut");
        settings.connectTimeout = usec;
    });
}

int APS5_VABI sceHttp2SetInflateGZIPEnabled(int id, int enable) {
    return Update(id, __func__, [&](auto& settings) { settings.inflateGzip = enable != 0; });
}

int APS5_VABI sceHttp2SetRecvTimeOut(int id, uint32_t usec) {
    return Update(id, __func__, [&](auto& settings) {
        if (!usec) NotImplemented_nid_no_patch("sceHttp2SetRecvTimeOut");
        settings.recvTimeout = usec;
    });
}

int APS5_VABI sceHttp2SetRedirectCallback(int id, Http2RedirectCallback cb_func, void* user_arg) {
    return Update(id, __func__, [&](auto& settings) {
        settings.redirectCallback = cb_func;
        settings.redirectArgument = user_arg;
    }, true);
}

int APS5_VABI sceHttp2SetRequestContentLength(int id, uint64_t content_length) {
    return Update(id, __func__, [&](auto& settings) { settings.contentLength = content_length; settings.noContentLength = false; });
}

int APS5_VABI sceHttp2SetResolveTimeOut(int id, uint32_t usec) {
    return Update(id, __func__, [&](auto& settings) {
        if (!usec) NotImplemented_nid_no_patch("sceHttp2SetResolveTimeOut");
        settings.resolveTimeout = usec;
    });
}

int APS5_VABI sceHttp2SetSendTimeOut(int id, uint32_t usec) {
    return Update(id, __func__, [&](auto& settings) {
        if (!usec) NotImplemented_nid_no_patch("sceHttp2SetSendTimeOut");
        settings.sendTimeout = usec;
    });
}

int APS5_VABI sceHttp2SetSslCallback(int id, HttpsCallback cb_func, void* user_arg) {
    {
        std::lock_guard lock(g_handlesMutex);
        if (FindHandle(id, Http2Kind::CookieBox)) return ERROR_INVALID_ID;
    }
    return Update(id, __func__, [&](auto& settings) {
        settings.sslCallback = cb_func;
        settings.sslArgument = user_arg;
    });
}

int APS5_VABI sceHttp2SetStripGZIPHeadersEnabled(int id, int enable) {
    {
        std::lock_guard lock(g_handlesMutex);
        if (FindHandle(id, Http2Kind::Context)) return ERROR_INVALID_ID;
        const auto* request = FindHandle(id, Http2Kind::Request);
        if (request && request->transport) return 0;
    }
    return Update(id, __func__, [&](auto& settings) { settings.stripGzipHeaders = enable != 0; });
}

int APS5_VABI sceHttp2SetTimeOut(int id, uint32_t usec) {
    return Update(id, __func__, [&](auto& settings) {
        if (!usec) NotImplemented_nid_no_patch("sceHttp2SetTimeOut");
        settings.timeout = usec;
    });
}

int APS5_VABI sceHttp2SslDisableOption(int id, uint32_t ssl_flags) {
    if (ssl_flags & 0xffffdf40u) return ERROR_INVALID_VALUE;
    return Update(id, __func__, [&](auto& settings) {
        if (ssl_flags & ~0x3du) NotImplemented_nid_no_patch("sceHttp2SslDisableOption");
        settings.verifyFlags &= ~ssl_flags;
    }, false, true);
}

int APS5_VABI sceHttp2SslEnableOption(int id, uint32_t ssl_flags) {
    if (ssl_flags & 0xffffde40u) return ERROR_INVALID_VALUE;
    return Update(id, __func__, [&](auto& settings) {
        if (ssl_flags & ~0x3du) NotImplemented_nid_no_patch("sceHttp2SslEnableOption");
        settings.verifyFlags |= ssl_flags;
    }, false, true);
}

int APS5_VABI sceHttp2SetMinSslVersion(int id, uint32_t ssl_version) {
    return Update(id, __func__, [&](auto&) { if (ssl_version < 2 || ssl_version > 5) NotImplemented_nid_no_patch("sceHttp2SetMinSslVersion"); });
}

int APS5_VABI sceHttp2Term(int lib_http2_ctx_id) {
    std::lock_guard lock(g_handlesMutex);
    if (!FindHandle(lib_http2_ctx_id, Http2Kind::Context)) return ERROR_INVALID_ID;
    ReleaseOwnedHandles(lib_http2_ctx_id, true);
    g_handles.erase(lib_http2_ctx_id);
    return 0;
}

int APS5_VABI sceHttp2WaitAsync(int req_id, Http2AsyncResult* result, uint32_t* timeout, void* option) {
    (void)timeout;
    if (result == nullptr) return ERROR_NULL_POINTER;
    if (option != nullptr) return ERROR_INVALID_VALUE;
    {
        std::lock_guard lock(g_handlesMutex);
        if (FindHandle(req_id, Http2Kind::Request) == nullptr) return ERROR_INVALID_ID;
    }
    if (std::getenv("APS5_NET_DISCONNECTED") != nullptr) {
        std::lock_guard lock(g_completionsMutex);
        const auto pending = g_completions.find(req_id);
        if (pending != g_completions.end() && !pending->second.empty()) {
            const Http2AsyncResult completed = pending->second.front();
            if (!Http2Guest::Store(result, completed)) return ERROR_NULL_POINTER;
            pending->second.pop_front();
            return 0;
        }
    }
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceHttp2AbortRequest(int req_id) {
    const auto request = Transport(req_id, !IsWebSocket(req_id));
    if (!request) return ERROR_INVALID_ID;
    request->Cancel();
    return 0;
}

int APS5_VABI sceHttp2GetMemoryPoolStats(int lib_http2_ctx_id, Http2MemoryPoolStats* stats) {
    if (stats == nullptr) return ERROR_NULL_POINTER;
    std::lock_guard lock(g_handlesMutex);
    const auto* context = FindHandle(lib_http2_ctx_id, Http2Kind::Context);
    if (!context) {
        Http2MemoryPoolStats zero{};
        std::memset(&zero, 0, sizeof(zero));
        if (!GuestCopyOut_nid_no_patch(stats, &zero, sizeof(zero))) return ERROR_NULL_POINTER;
        return ERROR_INVALID_ID;
    }
    Http2MemoryPoolStats localStats{};
    std::memset(&localStats, 0, sizeof(localStats));
    localStats.pool_size = context->poolSize;
    if (!GuestCopyOut_nid_no_patch(stats, &localStats, sizeof(localStats))) return ERROR_NULL_POINTER;
    return 0;
}

int APS5_VABI sceHttp2CookieFlush(int id) {
    Http2FlushCookies(id);
    return 0;
}

int APS5_VABI sceHttp2CreateCookieBox(std::size_t poolSize) {
    if (poolSize < 0x10000) return static_cast<int>(0x817b121du);
    const auto mappedSize = (poolSize + 0x3fff) & ~std::size_t{0x3fff};
    std::shared_ptr<void> memory;
    if (const int result = MapPool("SceHttp2CookieBox", mappedSize, memory); result != 0) return result;
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    Http2AddCookieBox(id);
    try {
        std::lock_guard lock(g_handlesMutex);
        g_handles.emplace(id, Http2Handle{Http2Kind::CookieBox, 0, poolSize, std::move(memory)});
    } catch (...) {
        Http2ForgetCookies(id);
        throw;
    }
    return id;
}

int APS5_VABI sceHttp2DeleteCookieBox(int cookie_box_id) {
    {
        std::lock_guard lock(g_handlesMutex);
        if (!FindHandle(cookie_box_id, Http2Kind::CookieBox)) return ERROR_INVALID_ID;
        g_handles.erase(cookie_box_id);
    }
    Http2ForgetCookies(cookie_box_id);
    return 0;
}

int APS5_VABI sceHttp2SetCookieBox(int id, int cookie_box_id) {
    return Update(id, __func__, [&](auto& settings) {
        if (cookie_box_id != 0 && !FindHandle(cookie_box_id, Http2Kind::CookieBox)) return ERROR_INVALID_ID;
        settings.cookieBox = cookie_box_id;
        return 0;
    }, true);
}

int APS5_VABI sceHttp2SetRequestNoContentLength(int id) {
    return Update(id, __func__, [&](auto& settings) { settings.noContentLength = true; });
}

extern "C" void Http2SetLookupHook_nid_no_patch(Http2::LookupHook hook) {
    Http2::LookupHookSlot().store(hook, std::memory_order_release);
}

int APS5_VABI sceHttp2SetResolveRetry(int id, int32_t retry) {
    return Update(id, __func__, [&](auto& settings) {
        if (retry < 0) NotImplemented_nid_no_patch("sceHttp2SetResolveRetry");
        settings.resolveRetry = retry;
    });
}

int APS5_VABI sceHttp2WebSocketCreateRequest(std::int32_t templateId, const char* url, Http2WebSocketTextCallback textCallback, Http2WebSocketDataCallback dataCallback, Http2WebSocketCloseCallback closeCallback, Http2WebSocketErrorCallback errorCallback, void* receiveBuffer, std::size_t receiveBufferSize, void* userData, const void* option) {
    (void)userData;
    if (textCallback == nullptr || dataCallback == nullptr || closeCallback == nullptr || errorCallback == nullptr || receiveBuffer == nullptr || receiveBufferSize == 0 || option != nullptr) return ERROR_INVALID_VALUE;
    static constexpr std::byte zeros[0x1000]{};
    for (std::size_t offset = 0; offset < receiveBufferSize;) {
        const std::size_t chunk = receiveBufferSize - offset < sizeof(zeros) ? receiveBufferSize - offset : sizeof(zeros);
        if (!Http2Guest::CopyOut(static_cast<std::byte*>(receiveBuffer) + offset, zeros, chunk)) return ERROR_INVALID_VALUE;
        offset += chunk;
    }
    std::lock_guard lock(g_handlesMutex);
    const auto* parent = FindHandle(templateId, Http2Kind::Template);
    if (parent == nullptr) return ERROR_INVALID_ID;
    if (const int result = WebSocketScheme(url); result < 0) return result;
    Http2Handle handle{Http2Kind::Request, templateId, 0};
    handle.sslContext = parent->sslContext;
    handle.capacity = parent->capacity;
    handle.version = parent->version;
    handle.settings = parent->settings;
    handle.method = "GET";
    handle.url = url;
    handle.webSocket = true;
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    g_handles.emplace(id, std::move(handle));
    return id;
}

int APS5_VABI sceHttp2WebSocketCloseAsync(std::int32_t requestId, const std::uint16_t* status, const char* reason, std::uint8_t flags, const Http2AsyncOption* asyncOption, const void* option) {
    (void)flags;
    (void)asyncOption;
    if (option != nullptr || (reason != nullptr && status == nullptr)) return ERROR_INVALID_VALUE;
    return IsWebSocket(requestId) ? ERROR_NOT_CONNECTED : ERROR_INVALID_ID;
}

int APS5_VABI sceHttp2WebSocketSendTextMessageAsync(std::int32_t requestId, const char* text, std::uint8_t flags, const Http2AsyncOption* asyncOption, const void* option) {
    (void)flags;
    (void)asyncOption;
    if (option != nullptr || text == nullptr) return ERROR_INVALID_VALUE;
    return IsWebSocket(requestId) ? ERROR_NOT_CONNECTED : ERROR_INVALID_ID;
}

int APS5_VABI sceHttp2WebSocketSendDataMessageAsync(std::int32_t requestId, const void* data, std::size_t dataSize, std::uint8_t flags, const Http2AsyncOption* asyncOption, const void* option) {
    (void)dataSize;
    (void)flags;
    (void)asyncOption;
    if (option != nullptr || data == nullptr) return ERROR_INVALID_VALUE;
    return IsWebSocket(requestId) ? ERROR_NOT_CONNECTED : ERROR_INVALID_ID;
}

int APS5_VABI sceHttp2WebSocketSetPingInterval(std::int32_t requestId, std::uint32_t intervalMicroseconds) {
    if (intervalMicroseconds != 0 && intervalMicroseconds < WEBSOCKET_MIN_PERIOD) return ERROR_INVALID_VALUE;
    return IsWebSocket(requestId) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttp2WebSocketSetPingTimeout(std::int32_t requestId, std::uint32_t timeoutMicroseconds) {
    if (timeoutMicroseconds < WEBSOCKET_MIN_PERIOD) return ERROR_INVALID_VALUE;
    return IsWebSocket(requestId) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttp2AuthCacheFlush(int lib_http2_ctx_id) {
    std::lock_guard lock(g_handlesMutex);
    return FindHandle(lib_http2_ctx_id, Http2Kind::Context) ? 0 : ERROR_INVALID_ID;
}

int APS5_VABI sceHttp2CookieExport(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceHttp2CookieImport(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceHttp2GetAuthEnabled(int id, int* is_enable) {
    return Read(id, [&](const auto& settings) {
        if (!is_enable) throw std::invalid_argument("sceHttp2GetAuthEnabled: null out-pointer");
        if (!Http2Guest::Store(is_enable, settings.auth ? 1 : 0)) return ERROR_NULL_POINTER;
        return 0;
    });
}

int APS5_VABI sceHttp2GetAutoRedirect(int id, int* enable) {
    return Read(id, [&](const auto& settings) {
        if (!enable) return ERROR_INVALID_VALUE;
        if (!Http2Guest::Store(enable, static_cast<int>(settings.redirect))) return ERROR_NULL_POINTER;
        return 0;
    });
}

int APS5_VABI sceHttp2GetCookieBox(int id, int* cookieBoxId) {
    if (!cookieBoxId) return ERROR_NULL_POINTER;
    if (!Http2Guest::Store(cookieBoxId, 0)) return ERROR_NULL_POINTER;
    return Read(id, [&](const auto& settings) {
        if (settings.cookieBox == 0) return ERROR_NOT_FOUND;
        if (!Http2Guest::Store(cookieBoxId, static_cast<int>(settings.cookieBox))) return ERROR_NULL_POINTER;
        return 0;
    });
}

int APS5_VABI sceHttp2RedirectCacheFlush(int lib_http2_ctx_id) {
    (void)lib_http2_ctx_id;
    return 0;
}

int APS5_VABI sceHttp2RemoveRequestHeader(int id, const char* name) {
    if (!name) return ERROR_NOT_FOUND;
    std::string key = name;
    for (char& c : key) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return Update(id, __func__, [&](auto& settings) {
        return std::erase_if(settings.headers, [&](const auto& header) { return header.first == key; }) ? 0 : ERROR_NOT_FOUND;
    }, true);
}

int APS5_VABI sceHttp2SetAuthInfoCallback(int id, Http2AuthInfoCallback cb_func, void* user_arg) {
    return Update(id, __func__, [&](auto& settings) {
        settings.authInfoCallback = reinterpret_cast<void*>(cb_func);
        settings.authInfoArgument = user_arg;
    }, true);
}

int APS5_VABI sceHttp2SetCookieRecvCallback(int id, Http2CookieRecvCallback cb_func, void* user_arg) {
    return Update(id, __func__, [&](auto& settings) {
        settings.cookieRecvCallback = cb_func;
        settings.cookieRecvArgument = user_arg;
    }, true);
}

int APS5_VABI sceHttp2SetCookieSendCallback(int id, Http2CookieSendCallback cb_func, void* user_arg) {
    return Update(id, __func__, [&](auto& settings) {
        settings.cookieSendCallback = cb_func;
        settings.cookieSendArgument = user_arg;
    }, true);
}

int APS5_VABI sceHttp2SetPreSendCallback(int id, void* cb_func, void* user_arg) {
    return Update(id, __func__, [&](auto& settings) {
        settings.preSendCallback = cb_func;
        settings.preSendArgument = user_arg;
    }, true);
}

int APS5_VABI _Z5dummyv_nid_postfix() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

}

extern "C" void Http2SetConnectHook_nid_no_patch(Http2::ConnectHook hook) {
    Http2::ConnectHookSlot().store(hook, std::memory_order_release);
}

extern "C" void Http2SetPollHook_nid_no_patch(Http2::PollHook hook) {
    Http2::PollHookSlot().store(hook, std::memory_order_release);
}

extern "C" void Http2SetCheckHook_nid_no_patch(Http2::CheckHook hook) {
    Http2::CheckHookSlot().store(hook, std::memory_order_release);
}

extern "C" void Http2SetWriteHook_nid_no_patch(Http2::WriteHook hook) {
    Http2::WriteHookSlot().store(hook, std::memory_order_release);
}
