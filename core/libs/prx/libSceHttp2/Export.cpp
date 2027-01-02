#include "prx/libSceHttp2/include/Http2.hpp"
#include <cstdint>
#include <cstddef>
#include <cstring>
#include "SceTypes.hpp"
#include "Transport.hpp"
#include "Cookies.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/HostThread.hpp"
#include "prx/libc/include/HostThreadSlot.hpp"
#include "GuestAccess.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libSceHttp/include/Http.hpp"
#include "prx/libSceSsl/include/Ssl.hpp"
#include <atomic>
#include <cerrno>
#include <list>
#include <exception>
#include <mutex>
#include <shared_mutex>
#include <memory>
#include <new>
#include <optional>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <vector>

static constexpr int ERROR_INVALID_ID = static_cast<int>(0x817B1100);
static constexpr int ERROR_BUSY = static_cast<int>(0x817B1021);
static constexpr int ERROR_NULL_POINTER = static_cast<int>(0x817B1225);
static constexpr int ERROR_NOT_FOUND = static_cast<int>(0x817B1025);
static constexpr int ERROR_INVALID_VALUE = static_cast<int>(0x817B11FE);
static constexpr int ERROR_TIMEOUT = static_cast<int>(0x817B1079);
static constexpr int ERROR_ABORTED = static_cast<int>(0x817B1080);
static constexpr int ERROR_HTTP_INVALID_VALUE = static_cast<int>(0x804311FE);
static constexpr int ERROR_SSL_POOL_TOO_SMALL = static_cast<int>(0x817B121C);
static constexpr int ERROR_POOL_TOO_SMALL = static_cast<int>(0x817B121D);
static constexpr int ERROR_NOT_CONNECTED = static_cast<int>(0x817B1065);
static constexpr int ERROR_UNSUPPORTED_SCHEME = static_cast<int>(0x817B1061);
static constexpr int ERROR_INVALID_URL = static_cast<int>(0x80433060);
static constexpr std::uint32_t WEBSOCKET_MIN_PERIOD = 1000000;

enum class Http2Kind : std::uint8_t { Context, Template, Request, CookieBox };

struct Http2AsyncCompletion {
    Http2AsyncResult result{};
    std::exception_ptr failure;
};

struct Http2AsyncOperation {
    Http2AsyncCompletion completion;
    std::list<std::shared_ptr<Http2AsyncOperation>>::iterator position;
};

static std::list<std::shared_ptr<Http2AsyncOperation>> PrepareAsync(int request, int kind) {
    std::list<std::shared_ptr<Http2AsyncOperation>> registration;
    auto operation = std::make_shared<Http2AsyncOperation>();
    operation->completion.result.req_id = request;
    operation->completion.result.event_type = kind;
    registration.push_back(std::move(operation));
    registration.front()->position = registration.begin();
    return registration;
}

struct Http2AsyncState {
    std::mutex mutex;
    TimedWait::Condition changed;
    std::list<std::shared_ptr<Http2AsyncOperation>> pending;
    std::list<std::shared_ptr<Http2AsyncOperation>> active;
    std::size_t InFlight() const { return active.size(); }
    bool deleted = false;
    bool retired = false;
};

struct WebSocketErrorReportTag;
using ReportingWebSocketError = HostThreadSlot<bool, WebSocketErrorReportTag>;

class Http2ErrorReports {
public:
    void Join(std::shared_ptr<Http2ErrorReports> parent) { owner = std::move(parent); }

    void Start() {
        for (auto* reports = this; reports; reports = reports->owner.get()) {
            std::lock_guard lock(reports->mutex);
            ++reports->running;
        }
    }

    void End() {
        for (auto* reports = this; reports; reports = reports->owner.get()) {
            std::lock_guard lock(reports->mutex);
            if (--reports->running == 0) reports->ended.NotifyAll();
        }
    }

    void Await() {
        if (ReportingWebSocketError::Get()) return;
        std::unique_lock lock(mutex);
        ended.Wait(lock, [&] { return running == 0; });
    }

private:
    std::shared_ptr<Http2ErrorReports> owner;
    std::mutex mutex;
    TimedWait::Condition ended;
    unsigned running = 0;
};

struct Http2WebSocket {
    Http2WebSocketErrorCallback error;
    void* argument;
    std::shared_ptr<Http2ErrorReports> reports;
};

struct Http2Handle {
    Http2Kind kind;
    int owner;
    std::size_t poolSize;
    std::shared_ptr<void> poolMemory;
    int sslContext = 0;
    int version = 0;
    Http2::Settings settings;
    std::string method, url;
    bool aborted = false;
    std::shared_ptr<Http2::Request> transport;
    std::shared_ptr<Http2::Capacity> capacity;
    std::shared_ptr<Http2AsyncState> async = std::make_shared<Http2AsyncState>();
    std::shared_ptr<const Http2WebSocket> webSocket;
    std::shared_ptr<Http2ErrorReports> reports = std::make_shared<Http2ErrorReports>();
    std::size_t ownerIndex = ~std::size_t{0};
    std::vector<int> children;
};

static std::atomic<int> g_nextHandle{1};
static std::mutex g_handlesMutex;
static std::unordered_map<int, Http2Handle> g_handles;
static std::shared_mutex g_asyncHooksMutex;
static std::atomic<bool> g_asyncHooksSet{false};
static GuestSceHttp2Test::AsyncPublishHook g_asyncPublishHook = nullptr;
static void* g_asyncPublishHookData = nullptr;
static GuestSceHttp2Test::AsyncPhaseHook g_asyncPhaseHook = nullptr;
static void* g_asyncPhaseHookData = nullptr;

static void ObserveAsync(int request, GuestSceHttp2Test::AsyncPhase phase) {
    if (!g_asyncHooksSet.load(std::memory_order_acquire)) return;
    const std::shared_lock lock(g_asyncHooksMutex);
    if (g_asyncPhaseHook) g_asyncPhaseHook(request, phase, g_asyncPhaseHookData);
}

static void CompleteAsync(const std::shared_ptr<Http2AsyncState>& state,
    const std::shared_ptr<Http2AsyncOperation>& operation, int req_id,
    const Http2AsyncOption* option, int result, std::exception_ptr failure,
    void* output = nullptr, const std::vector<std::uint8_t>* staged = nullptr) {
    std::lock_guard lock(state->mutex);
    ObserveAsync(req_id, GuestSceHttp2Test::AsyncPhase::Completed);
    if (state->deleted || state->retired) return;
    if (staged && result > 0 && !Http2Guest::CopyOut(output, staged->data(), static_cast<std::size_t>(result))) result = ERROR_INVALID_VALUE;
    operation->completion.result.result = result;
    operation->completion.failure = std::move(failure);
    state->pending.splice(state->pending.end(), state->active, operation->position);
    try {
        if (g_asyncHooksSet.load(std::memory_order_acquire)) {
            const std::shared_lock lock(g_asyncHooksMutex);
            if (g_asyncPublishHook) g_asyncPublishHook(g_asyncPublishHookData);
        }
        if (option) sceKernelTriggerUserEvent(option->equeue, option->user_event_id, option->user_data);
    } catch (...) {
    }
    ObserveAsync(req_id, GuestSceHttp2Test::AsyncPhase::Published);
    state->changed.NotifyAll();
}

static std::unique_lock<std::mutex> LockAsync(const std::shared_ptr<Http2AsyncState>& state, int request) {
    std::unique_lock lock(state->mutex, std::defer_lock);
    if (!lock.try_lock()) {
        ObserveAsync(request, GuestSceHttp2Test::AsyncPhase::RetirementPending);
        lock.lock();
    }
    return lock;
}

static void RetireAsync(const std::shared_ptr<Http2AsyncState>& state, int request) {
    {
        auto lock = LockAsync(state, request);
        state->retired = true;
        state->pending.clear();
        state->active.clear();
    }
    state->changed.NotifyAll();
}

static void DropAsync(const std::shared_ptr<Http2AsyncState>& state, int request) {
    auto lock = LockAsync(state, request);
    state->deleted = true;
}

static void AbortAsync(const std::shared_ptr<Http2AsyncState>& state, int req_id) {
    std::lock_guard lock(state->mutex);
    ObserveAsync(req_id, GuestSceHttp2Test::AsyncPhase::Aborting);
    state->retired = true;
    state->pending.clear();
    for (int kind = 0; kind != 2; ++kind) {
        for (auto next = state->active.begin(); next != state->active.end();) {
            const auto current = next++;
            auto& completion = (*current)->completion;
            if (completion.result.event_type != kind) continue;
            completion.result.result = ERROR_ABORTED;
            completion.failure = nullptr;
            state->pending.splice(state->pending.end(), state->active, current);
        }
    }
    ObserveAsync(req_id, GuestSceHttp2Test::AsyncPhase::Aborted);
    state->changed.NotifyAll();
}

namespace GuestSceHttp2Test {
void SetAsyncPublishHookForTests_nid_no_patch(AsyncPublishHook hook, void* data) noexcept {
    const std::unique_lock lock(g_asyncHooksMutex);
    g_asyncPublishHook = hook;
    g_asyncPublishHookData = data;
    g_asyncHooksSet.store(g_asyncPublishHook != nullptr || g_asyncPhaseHook != nullptr, std::memory_order_release);
}
void SetAsyncPhaseHookForTests_nid_no_patch(AsyncPhaseHook hook, void* data) noexcept {
    const std::unique_lock lock(g_asyncHooksMutex);
    g_asyncPhaseHook = hook;
    g_asyncPhaseHookData = data;
    g_asyncHooksSet.store(g_asyncPublishHook != nullptr || g_asyncPhaseHook != nullptr, std::memory_order_release);
}
}

static Http2Handle* FindHandle(int id, Http2Kind kind) {
    const auto entry = g_handles.find(id);
    return entry != g_handles.end() && entry->second.kind == kind ? &entry->second : nullptr;
}

static Http2Handle* FindAnyHandle(int id) {
    const auto entry = g_handles.find(id);
    return entry != g_handles.end() ? &entry->second : nullptr;
}

static int AcceptAsyncSubmission(int requestId, std::shared_ptr<Http2AsyncState>& state) {
    {
        std::lock_guard lock(g_handlesMutex);
        auto* handle = FindHandle(requestId, Http2Kind::Request);
        if (!handle) return ERROR_INVALID_ID;
        state = handle->async;
    }
    std::lock_guard lock(state->mutex);
    if (state->deleted || state->retired) return ERROR_INVALID_ID;
    if (state->InFlight() != 0) return ERROR_BUSY;
    return 0;
}

static void AttachChild(int owner, int childId) {
    if (auto* parent = FindAnyHandle(owner)) {
        if (auto* child = FindAnyHandle(childId)) child->ownerIndex = parent->children.size();
        parent->children.push_back(childId);
    }
}

static void DetachChild(int owner, int childId) {
    auto* parent = FindAnyHandle(owner);
    auto* child = FindAnyHandle(childId);
    if (!parent || !child) return;
    const std::size_t i = child->ownerIndex;
    if (i >= parent->children.size() || parent->children[i] != childId) return;
    const int swappedId = parent->children.back();
    parent->children[i] = swappedId;
    parent->children.pop_back();
    if (swappedId != childId) {
        if (auto* swapped = FindAnyHandle(swappedId)) swapped->ownerIndex = i;
    }
    child->ownerIndex = ~std::size_t{0};
}

static std::size_t OwnedTransports(int owner) {
    const auto* handle = FindAnyHandle(owner);
    if (handle == nullptr) return 0;
    std::size_t count = handle->transport != nullptr ? 1 : 0;
    for (const int child : handle->children) count += OwnedTransports(child);
    return count;
}

static void ReleaseOwnedHandles(int owner, std::vector<std::shared_ptr<Http2::Request>>& transports) {
    auto* ownerHandle = FindAnyHandle(owner);
    if (!ownerHandle || ownerHandle->children.empty()) return;
    std::vector<int> children = std::move(ownerHandle->children);
    ownerHandle->children.clear();
    for (const int id : children) {
        if (FindAnyHandle(id) == nullptr) continue;
        ReleaseOwnedHandles(id, transports);
        auto* current = FindAnyHandle(id);
        if (current == nullptr) continue;
        RetireAsync(current->async, id);
        if (current->transport) transports.push_back(std::move(current->transport));
        g_handles.erase(id);
    }
}

static bool IsWebSocket(int id) {
    std::lock_guard lock(g_handlesMutex);
    const Http2Handle* handle = FindHandle(id, Http2Kind::Request);
    return handle != nullptr && handle->webSocket != nullptr;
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

static std::string WebSocketTarget(const std::string& url) {
    const std::size_t scheme = url.find("://");
    if (scheme != 2 && scheme != 3) return url;
    const std::string target = (scheme == 2 ? "http" : "https") + url.substr(scheme);
    return Http2::AcceptsUrl(target) ? target : url;
}

static void ReportWebSocketError(const std::shared_ptr<Http2AsyncState>& state, const Http2WebSocket& webSocket, int request, int error) {
    {
        std::lock_guard lock(state->mutex);
        if (state->deleted || state->retired) return;
        webSocket.reports->Start();
    }
    struct Report {
        Http2ErrorReports& reports;
        explicit Report(Http2ErrorReports& reports) : reports(reports) { ReportingWebSocketError::Set(true); }
        ~Report() {
            ReportingWebSocketError::Set(false);
            reports.End();
        }
    } const report(*webSocket.reports);
    webSocket.error(request, error, webSocket.argument);
}

static bool HasSettings(const Http2Handle& handle) {
    return handle.kind == Http2Kind::Template || handle.kind == Http2Kind::Request;
}

template<class TUpdate>
static int Update(int id, const char* function, TUpdate update, bool contextHasSettings = false) {
    std::lock_guard lock(g_handlesMutex);
    auto* handle = FindAnyHandle(id);
    if (!handle || (!HasSettings(*handle) && !(contextHasSettings && handle->kind == Http2Kind::Context))) return ERROR_INVALID_ID;
    if (handle->transport) NotImplemented_nid_no_patch(function);
    if constexpr (std::is_void_v<std::invoke_result_t<TUpdate, Http2::Settings&>>) {
        update(handle->settings);
        return 0;
    } else {
        return update(handle->settings);
    }
}

static int SetFlag(int id, bool Http2::Settings::* flag, int value) {
    std::lock_guard lock(g_handlesMutex);
    auto* handle = FindAnyHandle(id);
    if (!handle || !HasSettings(*handle)) return ERROR_INVALID_ID;
    handle->settings.*flag = value != 0;
    return 0;
}

template<class TRead>
static int Read(int id, TRead read) {
    std::lock_guard lock(g_handlesMutex);
    const auto* handle = FindAnyHandle(id);
    if (!handle || !HasSettings(*handle)) return ERROR_INVALID_ID;
    return read(handle->settings);
}

static bool CopyGuestString(const char* source, std::string& destination) {
    constexpr std::size_t maxStringBytes = 65536;
    const int savedErrno = errno;
    const int result = CopyGuestString_nid_no_patch(source, maxStringBytes, destination);
    errno = savedErrno;
    if (result == 12) throw std::bad_alloc();
    return result == 0;
}

static bool IsConnectionHeader(const std::string& name) {
    static constexpr char Connection[] = "connection";
    if (name.size() != sizeof(Connection) - 1) return false;
    for (std::size_t i = 0; i < sizeof(Connection) - 1; ++i) {
        const char c = name[i] >= 'A' && name[i] <= 'Z' ? static_cast<char>(name[i] - 'A' + 'a') : name[i];
        if (c != Connection[i]) return false;
    }
    return true;
}

static std::shared_ptr<Http2::Request> Transport(int id, bool create, std::shared_ptr<Http2AsyncState>* async = nullptr, bool ignoresTotalTimeout = false, std::shared_ptr<const Http2WebSocket>* webSocket = nullptr) {
    std::lock_guard lock(g_handlesMutex);
    auto* handle = FindHandle(id, Http2Kind::Request);
    if (!handle) return nullptr;
    if (create && !handle->transport) {
        const std::string target = handle->webSocket ? WebSocketTarget(handle->url) : handle->url;
        handle->transport = Http2::CreateRequest_nid_no_patch(id, handle->version, handle->sslContext, handle->capacity, handle->settings, handle->method, target, ignoresTotalTimeout);
        if (handle->webSocket) handle->transport->ExpectWebSocket();
    }
    if (create && handle->aborted) handle->transport->Cancel();
    if (!handle->transport) NotImplemented_nid_no_patch("sceHttp2: request has not been sent");
    if (async) *async = handle->async;
    if (webSocket) *webSocket = handle->webSocket;
    return handle->transport;
}

static std::shared_ptr<Http2::Request> ReadyTransport(int req_id, int& status) {
    std::lock_guard lock(g_handlesMutex);
    const auto* handle = FindHandle(req_id, Http2Kind::Request);
    if (!handle) {
        status = ERROR_INVALID_ID;
        return nullptr;
    }
    if (!handle->transport) {
        status = ERROR_NOT_CONNECTED;
        return nullptr;
    }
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
    std::string copiedName;
    if (name) {
        if (!CopyGuestString(name, copiedName)) return ERROR_INVALID_VALUE;
        if (IsConnectionHeader(copiedName)) return ERROR_HTTP_INVALID_VALUE;
    }
    {
        std::lock_guard lock(g_handlesMutex);
        const auto* handle = FindAnyHandle(id);
        if (!handle || !HasSettings(*handle)) return ERROR_INVALID_ID;
        if (handle->transport) NotImplemented_nid_no_patch(__func__);
    }
    std::string copiedValue;
    if (name && value && !CopyGuestString(value, copiedValue)) return ERROR_INVALID_VALUE;
    return Update(id, __func__, [&](auto& settings) {
        return Http2::AddHeader(settings, name ? copiedName.c_str() : nullptr, (name && value) ? copiedValue.c_str() : nullptr, mode);
    });
}

int APS5_VABI sceHttp2CreateRequestWithURL(int tmpl_id, const char* method, const char* url, uint64_t content_length) {
    {
        std::lock_guard lock(g_handlesMutex);
        if (!FindHandle(tmpl_id, Http2Kind::Template)) return ERROR_INVALID_ID;
    }
    if (!method || !url) NotImplemented_nid_no_patch(__func__);
    std::string copiedMethod;
    std::string copiedUrl;
    if (!CopyGuestString(method, copiedMethod) || !CopyGuestString(url, copiedUrl)) return ERROR_INVALID_VALUE;
    std::lock_guard lock(g_handlesMutex);
    const auto* parent = FindHandle(tmpl_id, Http2Kind::Template);
    if (!parent) return ERROR_INVALID_ID;
    Http2Handle handle{Http2Kind::Request, tmpl_id, 0};
    handle.sslContext = parent->sslContext;
    handle.capacity = parent->capacity;
    handle.version = parent->version;
    handle.settings = parent->settings;
    handle.settings.contentLength = content_length;
    handle.method = std::move(copiedMethod);
    handle.url = std::move(copiedUrl);
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    g_handles.emplace(id, std::move(handle));
    AttachChild(tmpl_id, id);
    return id;
}

int APS5_VABI sceHttp2CreateTemplate(int lib_http2_ctx_id, const char* user_agent, int http_ver, int is_auto_proxy_conf) {
    {
        std::lock_guard lock(g_handlesMutex);
        if (!FindHandle(lib_http2_ctx_id, Http2Kind::Context)) return ERROR_INVALID_ID;
    }
    if ((is_auto_proxy_conf != 0 && is_auto_proxy_conf != 1) || http_ver < 1 || http_ver > 3) NotImplemented_nid_no_patch(__func__);
    std::string copiedUserAgent;
    if (user_agent != nullptr && !CopyGuestString(user_agent, copiedUserAgent)) return ERROR_INVALID_VALUE;
    std::lock_guard lock(g_handlesMutex);
    const auto* parent = FindHandle(lib_http2_ctx_id, Http2Kind::Context);
    if (!parent) return ERROR_INVALID_ID;
    Http2Handle handle{Http2Kind::Template, lib_http2_ctx_id, 0};
    handle.sslContext = parent->sslContext;
    handle.capacity = parent->capacity;
    handle.version = http_ver;
    handle.settings = parent->settings;
    handle.settings.userAgent = std::move(copiedUserAgent);
    handle.reports->Join(parent->reports);
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    g_handles.emplace(id, std::move(handle));
    AttachChild(lib_http2_ctx_id, id);
    return id;
}

int APS5_VABI sceHttp2DeleteRequest(int req_id) {
    std::shared_ptr<Http2AsyncState> async;
    std::shared_ptr<Http2ErrorReports> reports;
    std::shared_ptr<Http2::Request> transport;
    {
        std::lock_guard lock(g_handlesMutex);
        auto* handle = FindHandle(req_id, Http2Kind::Request);
        if (!handle) return ERROR_INVALID_ID;
        async = handle->async;
        reports = handle->reports;
        transport = handle->transport;
        DetachChild(handle->owner, req_id);
        DropAsync(async, req_id);
        g_handles.erase(req_id);
        ObserveAsync(req_id, GuestSceHttp2Test::AsyncPhase::HandleRemoved);
    }
    ObserveAsync(req_id, GuestSceHttp2Test::AsyncPhase::Deleting);
    AbortAsync(async, req_id);
    if (transport) transport->Stop(false);
    reports->Await();
    return 0;
}

int APS5_VABI sceHttp2DeleteTemplate(int tmpl_id) {
    std::shared_ptr<Http2ErrorReports> reports;
    std::vector<std::shared_ptr<Http2::Request>> transports;
    {
        std::lock_guard lock(g_handlesMutex);
        const auto* tmpl = FindHandle(tmpl_id, Http2Kind::Template);
        if (!tmpl) return ERROR_INVALID_ID;
        const int owner = tmpl->owner;
        reports = tmpl->reports;
        transports.reserve(OwnedTransports(tmpl_id));
        ReleaseOwnedHandles(tmpl_id, transports);
        DetachChild(owner, tmpl_id);
        g_handles.erase(tmpl_id);
    }
    for (const auto& transport : transports) transport->Stop(false);
    reports->Await();
    return 0;
}

int APS5_VABI sceHttp2GetAllResponseHeaders(int req_id, char** header, size_t* header_size) {
    int status = 0;
    const auto request = ReadyTransport(req_id, status);
    return request ? request->Headers(header, header_size) : status;
}

int APS5_VABI sceHttp2GetAllTrailingHeaders(int req_id, char** header, size_t* header_size) {
    const auto request = Transport(req_id, false);
    return request ? request->TrailingHeaders(header, header_size) : ERROR_INVALID_ID;
}

int APS5_VABI sceHttp2GetResponseContentLength(int req_id, int* result, uint64_t* content_length) {
    int status = 0;
    const auto request = ReadyTransport(req_id, status);
    return request ? request->ContentLength(result, content_length) : status;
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
    handle.settings.authCache = std::make_shared<Http2::AuthCache>();
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    std::lock_guard lock(g_handlesMutex);
    g_handles.emplace(id, std::move(handle));
    return id;
}

int APS5_VABI sceHttp2ReadData(int req_id, void* data, size_t size) {
    int status = 0;
    const auto request = ReadyTransport(req_id, status);
    return request ? request->Read(data, size) : status;
}

int APS5_VABI sceHttp2ReadDataAsync(int req_id, void* data, size_t size, void* kqueue_option, void* option) {
    (void)option;
    if (!data && size) return ERROR_NULL_POINTER;
    std::shared_ptr<Http2AsyncState> state;
    const auto request = Transport(req_id, false, &state);
    if (!request) return ERROR_INVALID_ID;
    ObserveAsync(req_id, GuestSceHttp2Test::AsyncPhase::SubmissionResolved);
    std::optional<Http2AsyncOption> async;
    if (kqueue_option && !Http2Guest::CopyIn(&async.emplace(), kqueue_option, sizeof(Http2AsyncOption)))
        return ERROR_INVALID_VALUE;
    auto registration = PrepareAsync(req_id, 1);
    const auto operation = registration.front();
    {
        std::lock_guard lock(state->mutex);
        if (state->deleted || state->retired) return ERROR_INVALID_ID;
        ObserveAsync(req_id, GuestSceHttp2Test::AsyncPhase::WorkerStarting);
        Libc::StartDetachedHostThread([request, state, operation, async, data, size, req_id] {
            ObserveAsync(req_id, GuestSceHttp2Test::AsyncPhase::WorkerEntered);
            std::vector<std::uint8_t> staged;
            int result = 0;
            std::exception_ptr failure;
            try {
                staged.resize(size);
                result = request->Read(size ? staged.data() : nullptr, size);
            } catch (...) {
                failure = std::current_exception();
            }
            CompleteAsync(state, operation, req_id, async ? &*async : nullptr, result, std::move(failure), data, &staged);
        });
        state->active.splice(state->active.end(), registration);
    }
    return 0;
}

int APS5_VABI sceHttp2SendRequest(int req_id, const void* post_data, size_t size) {
    std::shared_ptr<const Http2WebSocket> webSocket;
    const auto request = Transport(req_id, true, nullptr, false, &webSocket);
    if (!request) return ERROR_INVALID_ID;
    return webSocket ? ERROR_UNSUPPORTED_SCHEME : request->Send(post_data, size);
}

int APS5_VABI sceHttp2SendRequestAsync(int req_id, const void* post_data, size_t size, Http2AsyncOption* kqueue_option, void* option) {
    (void)option;
    if (!post_data && size) return ERROR_NULL_POINTER;
    std::optional<Http2AsyncOption> async;
    if (kqueue_option && !Http2Guest::CopyIn(&async.emplace(), kqueue_option, sizeof(Http2AsyncOption)))
        return ERROR_INVALID_VALUE;
    std::shared_ptr<Http2AsyncState> state;
    if (const int result = AcceptAsyncSubmission(req_id, state)) return result;
    ObserveAsync(req_id, GuestSceHttp2Test::AsyncPhase::SubmissionResolved);
    std::vector<std::uint8_t> body;
    if (size) {
        try {
            body.resize(size);
        } catch (const std::bad_alloc&) {
            return ERROR_INVALID_VALUE;
        } catch (const std::length_error&) {
            return ERROR_INVALID_VALUE;
        }
        if (!Http2Guest::CopyIn(body.data(), post_data, size)) return ERROR_INVALID_VALUE;
    }
    std::shared_ptr<const Http2WebSocket> webSocket;
    const auto request = Transport(req_id, true, &state, true, &webSocket);
    if (!request) return ERROR_INVALID_ID;
    const bool disconnected = !webSocket && std::getenv("APS5_NET_DISCONNECTED") != nullptr;
    auto registration = PrepareAsync(req_id, 0);
    const auto operation = registration.front();
    if (disconnected) {
        {
            std::lock_guard lock(state->mutex);
            if (state->deleted || state->retired) return ERROR_INVALID_ID;
            if (state->InFlight() != 0) return ERROR_BUSY;
            state->active.splice(state->active.end(), registration);
        }
        int result = 0;
        std::exception_ptr failure;
        try {
            result = request->SendOwned(std::move(body));
        } catch (...) {
            failure = std::current_exception();
        }
        CompleteAsync(state, operation, req_id, async ? &*async : nullptr, result, std::move(failure));
        return 0;
    }
    {
        std::lock_guard lock(state->mutex);
        if (state->deleted || state->retired) return ERROR_INVALID_ID;
        if (state->InFlight() != 0) return ERROR_BUSY;
        if (webSocket && !size) request->BeginWebSocket();
        ObserveAsync(req_id, GuestSceHttp2Test::AsyncPhase::WorkerStarting);
        Libc::StartDetachedHostThread([request, state, operation, async, webSocket, body = std::move(body), size, req_id]() mutable {
            int result = 0;
            std::exception_ptr failure;
            try {
                if (!webSocket) result = request->SendOwned(std::move(body));
                else if (size) result = ERROR_UNSUPPORTED_SCHEME;
                else {
                    result = request->OpenWebSocket();
                    ReportWebSocketError(state, *webSocket, req_id, result);
                }
            } catch (...) {
                failure = std::current_exception();
            }
            CompleteAsync(state, operation, req_id, async ? &*async : nullptr, result, std::move(failure));
        });
        state->active.splice(state->active.end(), registration);
    }
    return 0;
}

int APS5_VABI sceHttp2SetAuthEnabled(int id, int is_enable) {
    return Update(id, __func__, [&](auto& settings) { settings.auth = is_enable != 0; });
}

int APS5_VABI sceHttp2SetAutoRedirect(int id, int enable) {
    return Update(id, __func__, [&](auto& settings) { settings.redirect = enable; });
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
    return SetFlag(id, &Http2::Settings::inflateGzip, enable);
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
    });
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
        if (FindHandle(id, Http2Kind::Context)) NotImplemented_nid_no_patch(__func__);
    }
    return Update(id, __func__, [&](auto& settings) {
        settings.sslCallback = cb_func;
        settings.sslArgument = user_arg;
    });
}

int APS5_VABI sceHttp2SetStripGZIPHeadersEnabled(int id, int enable) {
    return SetFlag(id, &Http2::Settings::stripGzipHeaders, enable);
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
    }, true);
}

int APS5_VABI sceHttp2SslEnableOption(int id, uint32_t ssl_flags) {
    if (ssl_flags & 0xffffde40u) return ERROR_INVALID_VALUE;
    return Update(id, __func__, [&](auto& settings) {
        if (ssl_flags & ~0x3du) NotImplemented_nid_no_patch("sceHttp2SslEnableOption");
        settings.verifyFlags |= ssl_flags;
    }, true);
}

int APS5_VABI sceHttp2SetMinSslVersion(int id, uint32_t ssl_version) {
    return Update(id, __func__, [&](auto&) { if (ssl_version < 2 || ssl_version > 5) NotImplemented_nid_no_patch("sceHttp2SetMinSslVersion"); });
}

int APS5_VABI sceHttp2Term(int lib_http2_ctx_id) {
    std::shared_ptr<Http2ErrorReports> reports;
    std::vector<std::shared_ptr<Http2::Request>> transports;
    {
        std::lock_guard lock(g_handlesMutex);
        const auto* context = FindHandle(lib_http2_ctx_id, Http2Kind::Context);
        if (!context) return ERROR_INVALID_ID;
        reports = context->reports;
        transports.reserve(OwnedTransports(lib_http2_ctx_id));
        ReleaseOwnedHandles(lib_http2_ctx_id, transports);
        g_handles.erase(lib_http2_ctx_id);
    }
    for (const auto& transport : transports) transport->Stop(true);
    reports->Await();
    return 0;
}

int APS5_VABI sceHttp2WaitAsync(int req_id, Http2AsyncResult* result, uint32_t* timeout, void* option) {
    if (!result) return ERROR_NULL_POINTER;
    Http2AsyncResult requested{};
    if (!Http2Guest::CopyIn(&requested, result, sizeof(requested))) return ERROR_NULL_POINTER;
    if (!Http2Guest::Store(result, requested)) return ERROR_NULL_POINTER;
    if (option || requested.reserved) return ERROR_INVALID_VALUE;
    std::shared_ptr<Http2AsyncState> state;
    {
        std::lock_guard lock(g_handlesMutex);
        auto* handle = FindHandle(req_id, Http2Kind::Request);
        if (!handle) return ERROR_INVALID_ID;
        state = handle->async;
    }
    ObserveAsync(req_id, GuestSceHttp2Test::AsyncPhase::WaitResolved);
    std::unique_lock lock(state->mutex);
    const auto available = [&] { return state->retired || !state->pending.empty(); };
    if (!available() && !state->deleted && state->InFlight() == 0) return ERROR_NOT_CONNECTED;
    std::uint32_t budget = 0;
    if (timeout && !Http2Guest::CopyIn(&budget, timeout, sizeof(budget))) return ERROR_INVALID_VALUE;
    if (timeout && budget == 0) {
        if (!available()) return ERROR_TIMEOUT;
    } else if (timeout) {
        if (!state->retired && state->pending.empty()) {
            ObserveAsync(req_id, GuestSceHttp2Test::AsyncPhase::WaitPending);
            if (!Http2Guest::Store(timeout, budget)) return ERROR_INVALID_VALUE;
            const auto deadline = TimedWait::DeadlineNanos(budget);
            const bool ready = state->changed.WaitUntil(lock, deadline, available);
            const auto left = static_cast<std::uint32_t>(TimedWait::RemainingMicros(deadline));
            if (!Http2Guest::Store(timeout, left)) return ERROR_INVALID_VALUE;
            if (!ready) return ERROR_TIMEOUT;
        }
    } else {
        if (!available()) ObserveAsync(req_id, GuestSceHttp2Test::AsyncPhase::WaitPending);
        state->changed.Wait(lock, available);
    }
    if (!state->pending.empty()) {
        if (const auto failure = state->pending.front()->completion.failure) {
            state->pending.pop_front();
            std::rethrow_exception(failure);
        }
        if (!Http2Guest::Store(result, state->pending.front()->completion.result)) return ERROR_NULL_POINTER;
        state->pending.pop_front();
        return 0;
    }
    if (!state->retired) throw std::logic_error("sceHttp2WaitAsync: wait returned without a completion");
    return ERROR_INVALID_ID;
}

int APS5_VABI sceHttp2AbortRequest(int req_id) {
    std::lock_guard lock(g_handlesMutex);
    auto* handle = FindHandle(req_id, Http2Kind::Request);
    if (!handle) return ERROR_INVALID_ID;
    handle->aborted = true;
    if (handle->transport) handle->transport->Cancel();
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
    localStats.max_inuse_size = 0x1640;
    localStats.current_inuse_size = 0x1640;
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
    });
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
    if (textCallback == nullptr || dataCallback == nullptr || closeCallback == nullptr || errorCallback == nullptr || receiveBuffer == nullptr || receiveBufferSize == 0 || option != nullptr) return ERROR_INVALID_VALUE;
    static constexpr std::byte zeros[0x1000]{};
    for (std::size_t offset = 0; offset < receiveBufferSize;) {
        const std::size_t chunk = receiveBufferSize - offset < sizeof(zeros) ? receiveBufferSize - offset : sizeof(zeros);
        if (!Http2Guest::CopyOut(static_cast<std::byte*>(receiveBuffer) + offset, zeros, chunk)) return ERROR_INVALID_VALUE;
        offset += chunk;
    }
    {
        std::lock_guard lock(g_handlesMutex);
        if (FindHandle(templateId, Http2Kind::Template) == nullptr) return ERROR_INVALID_ID;
    }
    std::string copiedUrl;
    if (!CopyGuestString(url, copiedUrl)) return ERROR_INVALID_URL;
    if (const int result = WebSocketScheme(copiedUrl.c_str()); result < 0) return result;
    std::lock_guard lock(g_handlesMutex);
    const auto* parent = FindHandle(templateId, Http2Kind::Template);
    if (parent == nullptr) return ERROR_INVALID_ID;
    Http2Handle handle{Http2Kind::Request, templateId, 0};
    handle.sslContext = parent->sslContext;
    handle.capacity = parent->capacity;
    handle.version = parent->version;
    handle.settings = parent->settings;
    handle.method = "GET";
    handle.url = std::move(copiedUrl);
    handle.reports->Join(parent->reports);
    handle.webSocket = std::make_shared<const Http2WebSocket>(Http2WebSocket{errorCallback, userData, handle.reports});
    const int id = g_nextHandle.fetch_add(1, std::memory_order_relaxed);
    g_handles.emplace(id, std::move(handle));
    AttachChild(templateId, id);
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
    const auto* context = FindHandle(lib_http2_ctx_id, Http2Kind::Context);
    if (!context) return ERROR_INVALID_ID;
    context->settings.authCache->Clear();
    return 0;
}

int APS5_VABI sceHttp2GetAuthEnabled(int id, int* is_enable) {
    return Read(id, [&](const auto& settings) {
        if (!is_enable) GuestFault_nid_no_patch("sceHttp2GetAuthEnabled");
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
    std::string key;
    if (!CopyGuestString(name, key)) return ERROR_INVALID_VALUE;
    for (char& c : key) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return Update(id, __func__, [&](auto& settings) {
        return std::erase_if(settings.headers, [&](const auto& header) { return header.first == key; }) ? 0 : ERROR_NOT_FOUND;
    });
}

int APS5_VABI sceHttp2SetAuthInfoCallback(int id, Http2AuthInfoCallback cb_func, void* user_arg) {
    return Update(id, __func__, [&](auto& settings) {
        settings.authInfoCallback = cb_func;
        settings.authInfoArgument = user_arg;
    });
}

int APS5_VABI sceHttp2SetCookieRecvCallback(int id, Http2CookieRecvCallback cb_func, void* user_arg) {
    return Update(id, __func__, [&](auto& settings) {
        settings.cookieRecvCallback = cb_func;
        settings.cookieRecvArgument = user_arg;
    });
}

int APS5_VABI sceHttp2SetCookieSendCallback(int id, Http2CookieSendCallback cb_func, void* user_arg) {
    return Update(id, __func__, [&](auto& settings) {
        settings.cookieSendCallback = cb_func;
        settings.cookieSendArgument = user_arg;
    });
}

int APS5_VABI sceHttp2SetPreSendCallback(int id, void* cb_func, void* user_arg) {
    return Update(id, __func__, [&](auto& settings) {
        settings.preSendCallback = cb_func;
        settings.preSendArgument = user_arg;
    });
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

extern "C" void Http2SetReadHook_nid_no_patch(Http2::ReadHook hook) {
    Http2::ReadHookSlot().store(hook, std::memory_order_release);
}
