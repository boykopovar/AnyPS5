#include "prx/libSceNpWebApi/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libSceNpCommon/include/Api.hpp"
#include "prx/libSceUserService/UserService.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <vector>

static constexpr int SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT = static_cast<int>(0x80552902);
static constexpr int SCE_NP_WEBAPI_ERROR_INVALID_LIB_CONTEXT_ID = static_cast<int>(0x80552903);
static constexpr int SCE_NP_WEBAPI_ERROR_LIB_CONTEXT_NOT_FOUND = static_cast<int>(0x80552904);
static constexpr int SCE_NP_WEBAPI_ERROR_USER_CONTEXT_NOT_FOUND = static_cast<int>(0x80552905);
static constexpr int SCE_NP_WEBAPI_ERROR_REQUEST_NOT_FOUND = static_cast<int>(0x80552906);
static constexpr int SCE_NP_WEBAPI_ERROR_NOT_SIGNED_IN = static_cast<int>(0x80552907);
static constexpr int SCE_NP_WEBAPI_ERROR_INVALID_CONTENT_PARAMETER = static_cast<int>(0x80552908);
static constexpr int SCE_NP_WEBAPI_ERROR_ABORTED = static_cast<int>(0x80552909);
static constexpr int SCE_NP_WEBAPI_ERROR_USER_CONTEXT_ALREADY_EXIST = static_cast<int>(0x8055290A);
static constexpr int SCE_NP_WEBAPI_ERROR_PUSH_EVENT_FILTER_NOT_FOUND = static_cast<int>(0x8055290B);
static constexpr int SCE_NP_WEBAPI_ERROR_PUSH_EVENT_CALLBACK_NOT_FOUND = static_cast<int>(0x8055290C);
static constexpr int SCE_NP_WEBAPI_ERROR_HANDLE_NOT_FOUND = static_cast<int>(0x8055290D);
static constexpr int SCE_NP_WEBAPI_ERROR_SERVICE_PUSH_EVENT_FILTER_NOT_FOUND = static_cast<int>(0x8055290E);
static constexpr int SCE_NP_WEBAPI_ERROR_SERVICE_PUSH_EVENT_CALLBACK_NOT_FOUND = static_cast<int>(0x8055290F);
static constexpr int SCE_NP_WEBAPI_ERROR_SIGNED_IN_USER_NOT_FOUND = static_cast<int>(0x80552910);
static constexpr int SCE_NP_WEBAPI_ERROR_LIB_CONTEXT_MAX = static_cast<int>(0x8055291A);
static constexpr int SCE_NP_WEBAPI_ERROR_EXTD_PUSH_EVENT_FILTER_NOT_FOUND = static_cast<int>(0x8055291C);
static constexpr int SCE_NP_WEBAPI_ERROR_EXTD_PUSH_EVENT_CALLBACK_NOT_FOUND = static_cast<int>(0x8055291D);
static constexpr int SCE_NP_WEBAPI_ERROR_SERVER_JSON_BAD_CODE = static_cast<int>(0x8055A401);
static constexpr int SCE_NP_WEBAPI_ERROR_SERVER_JSON_BAD_FORMAT = static_cast<int>(0x80552914);
static constexpr int SCE_NP_ERROR_USER_NOT_FOUND = static_cast<int>(0x80960105);
static constexpr int SCE_NP_SERVER_ERROR_JSON_BAD_CODE = static_cast<int>(0x80559C02);
static constexpr int SCE_NP_SERVER_ERROR_JSON_BAD_FORMAT = static_cast<int>(0x80559C03);

static constexpr int SCE_HTTP_ERROR_INVALID_ID = static_cast<int>(0x80431100);
static constexpr int SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE = static_cast<int>(0x80432060);

static constexpr int SCE_NP_WEBAPI_HTTP_METHOD_DELETE = 3;
static constexpr int SCE_NP_WEBAPI_HTTP_METHOD_PATCH = 4;
static constexpr std::uint32_t SCE_NP_INVALID_SERVICE_LABEL = 0xFFFFFFFF;
static constexpr std::uint32_t SDK_VERSION_1_00 = 0x01000000;
static constexpr std::uint32_t SDK_VERSION_2_00 = 0x02000000;
static constexpr std::uint32_t SDK_VERSION_2_50 = 0x02500000;
static constexpr std::uint32_t SDK_VERSION_3_00 = 0x03000000;
static constexpr std::uint64_t TIMEOUT_SCAN_PERIOD = 1000;

namespace {

struct MultipartPart {
    std::size_t contentLength;
    std::size_t sentSize;
};

struct Request {
    bool aborted;
    bool multipart;
    bool expired;
    std::uint32_t timeout;
    std::uint64_t endTime;
    std::vector<MultipartPart> multipartParts;
};

class FlatRequestMap {
public:
    struct Slot {
        std::int64_t key = 0;
        Request value{};
    };

    Request* find(std::int64_t key) {
        if (size_ == 0 || key == 0) return nullptr;
        const std::size_t mask = slots_.size() - 1;
        std::size_t index = hashKey(key) & mask;
        while (slots_[index].key != 0) {
            if (slots_[index].key == key) return &slots_[index].value;
            index = (index + 1) & mask;
        }
        return nullptr;
    }

    bool contains(std::int64_t key) const {
        if (size_ == 0 || key == 0) return false;
        const std::size_t mask = slots_.size() - 1;
        std::size_t index = hashKey(key) & mask;
        while (slots_[index].key != 0) {
            if (slots_[index].key == key) return true;
            index = (index + 1) & mask;
        }
        return false;
    }

    void emplace(std::int64_t key, Request&& value) {
        if ((size_ + 1) * 10 >= slots_.size() * 7) {
            rehash(slots_.empty() ? 16 : slots_.size() * 2);
        }
        const std::size_t mask = slots_.size() - 1;
        std::size_t index = hashKey(key) & mask;
        while (slots_[index].key != 0) {
            if (slots_[index].key == key) {
                slots_[index].value = std::move(value);
                return;
            }
            index = (index + 1) & mask;
        }
        slots_[index].key = key;
        slots_[index].value = std::move(value);
        ++size_;
    }

    bool erase(std::int64_t key) {
        if (size_ == 0 || key == 0) return false;
        const std::size_t mask = slots_.size() - 1;
        std::size_t index = hashKey(key) & mask;
        while (slots_[index].key != 0) {
            if (slots_[index].key == key) {
                eraseAt(index);
                return true;
            }
            index = (index + 1) & mask;
        }
        return false;
    }

    std::vector<Slot>& slots() { return slots_; }

private:
    static std::size_t hashKey(std::int64_t key) {
        std::uint64_t x = static_cast<std::uint64_t>(key);
        x ^= x >> 33;
        x *= 0xff51afd7ed558ccduLL;
        x ^= x >> 33;
        return static_cast<std::size_t>(x);
    }

    void eraseAt(std::size_t hole) {
        const std::size_t mask = slots_.size() - 1;
        std::size_t cur = (hole + 1) & mask;
        while (slots_[cur].key != 0) {
            const std::size_t home = hashKey(slots_[cur].key) & mask;
            if (((cur - home) & mask) >= ((cur - hole) & mask)) {
                slots_[hole] = std::move(slots_[cur]);
                hole = cur;
            }
            cur = (cur + 1) & mask;
        }
        slots_[hole].key = 0;
        slots_[hole].value = {};
        --size_;
    }

    void rehash(std::size_t capacity) {
        std::vector<Slot> grown(capacity);
        const std::size_t mask = capacity - 1;
        for (auto& slot : slots_) {
            if (slot.key == 0) continue;
            std::size_t index = hashKey(slot.key) & mask;
            while (grown[index].key != 0) {
                index = (index + 1) & mask;
            }
            grown[index] = std::move(slot);
        }
        slots_ = std::move(grown);
    }

    std::vector<Slot> slots_;
    std::size_t size_ = 0;
};

struct HandleEntry {
    int id;
    bool timeoutCapable;
};

template<typename T, typename Match>
bool swapEraseFirst(std::vector<T>& items, Match match) {
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (match(items[i])) {
            if (i + 1 < items.size()) {
                items[i] = std::move(items.back());
            }
            items.pop_back();
            return true;
        }
    }
    return false;
}

bool containsId(const std::vector<int>& ids, int id) {
    for (const int existing : ids) {
        if (existing == id) return true;
    }
    return false;
}

bool eraseId(std::vector<int>& ids, int id) {
    return swapEraseFirst(ids, [id](int existing) { return existing == id; });
}

struct UserContext {
    int userId;
    FlatRequestMap requests;
    std::vector<int> pushEventCallbacks;
    std::vector<int> servicePushEventCallbacks;
    std::vector<int> extdPushEventCallbacks;
};

struct LibraryContext {
    int libHttpCtxId;
    std::size_t poolSize;
    std::vector<HandleEntry> handles;
    std::vector<int> pushEventFilters;
    std::vector<int> servicePushEventFilters;
    std::vector<int> extdPushEventFilters;
    std::vector<std::pair<int, UserContext>> userContexts;
};

struct UserContextLookup {
    int error;
    LibraryContext* library;
    UserContext* user;
};

struct RequestLookup {
    int error;
    UserContext* user;
    Request* request;
};

std::mutex contextsMutex;
std::vector<std::pair<int, LibraryContext>> contexts;
int lastContext = 0;
int lastObject = 0;
int lastUserContext = 0;
std::int64_t lastRequest = 0;
std::uint64_t lastTimeoutScan = 0;

LibraryContext* findLibraryContext(int libCtxId) {
    for (auto& [id, ctx] : contexts) {
        if (id == libCtxId) return &ctx;
    }
    return nullptr;
}

HandleEntry* findHandle(LibraryContext& library, int handleId) {
    for (auto& entry : library.handles) {
        if (entry.id == handleId) return &entry;
    }
    return nullptr;
}

int nextObject() {
    lastObject = lastObject % 0xefffffff + 1;
    return lastObject;
}

int createUserContext(int libCtxId, LibraryContext& library, int userId) {
    for (const auto& [id, user] : library.userContexts) {
        if (user.userId == userId) return SCE_NP_WEBAPI_ERROR_USER_CONTEXT_ALREADY_EXIST;
    }
    lastUserContext = lastUserContext % 0xffff + 1;
    const int titleUserCtxId = (libCtxId << 16) | lastUserContext;
    library.userContexts.emplace_back(titleUserCtxId, UserContext{userId, {}, {}, {}, {}});
    return titleUserCtxId;
}

UserContextLookup findUserContext(int titleUserCtxId) {
    LibraryContext* library = findLibraryContext(titleUserCtxId >> 16);
    if (!library) return {SCE_NP_WEBAPI_ERROR_LIB_CONTEXT_NOT_FOUND, nullptr, nullptr};
    for (auto& [id, user] : library->userContexts) {
        if (id == titleUserCtxId) return {0, library, &user};
    }
    return {SCE_NP_WEBAPI_ERROR_USER_CONTEXT_NOT_FOUND, library, nullptr};
}

int registerServicePushEventCallback(int titleUserCtxId, int filterId, void* callback) {
    std::lock_guard lock(contextsMutex);
    const auto lookup = findUserContext(titleUserCtxId);
    if (lookup.error != 0) return lookup.error;
    if (ApplicationCompiledSdkVersion() >= SDK_VERSION_2_50 && !containsId(lookup.library->servicePushEventFilters, filterId)) return SCE_NP_WEBAPI_ERROR_SERVICE_PUSH_EVENT_FILTER_NOT_FOUND;
    if (!callback) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    const auto callbackId = nextObject();
    lookup.user->servicePushEventCallbacks.push_back(callbackId);
    return callbackId;
}

int registerExtdPushEventCallback(int titleUserCtxId, int filterId, const void* callback) {
    std::lock_guard lock(contextsMutex);
    const auto lookup = findUserContext(titleUserCtxId);
    if (lookup.error != 0) return lookup.error;
    if (!containsId(lookup.library->extdPushEventFilters, filterId)) return SCE_NP_WEBAPI_ERROR_EXTD_PUSH_EVENT_FILTER_NOT_FOUND;
    const auto callbackId = nextObject();
    if (!callback) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    lookup.user->extdPushEventCallbacks.push_back(callbackId);
    return callbackId;
}

RequestLookup findRequest(std::int64_t requestId) {
    const auto lookup = findUserContext(static_cast<int>(requestId >> 32));
    if (lookup.error != 0) return {lookup.error, nullptr, nullptr};
    Request* request = lookup.user->requests.find(requestId);
    if (!request) return {SCE_NP_WEBAPI_ERROR_REQUEST_NOT_FOUND, lookup.user, nullptr};
    return {0, lookup.user, request};
}

bool copyIn(void* dst, const void* src, std::size_t size) {
    const int saved = errno;
    const bool ok = GuestCopyIn_nid_no_patch(dst, src, size);
    errno = saved;
    return ok;
}

bool copyOut(void* dst, const void* src, std::size_t size) {
    const int saved = errno;
    const bool ok = GuestCopyOut_nid_no_patch(dst, src, size);
    errno = saved;
    return ok;
}

int createRequest(int titleUserCtxId, bool multipart, std::int64_t* requestId) {
    const auto lookup = findUserContext(titleUserCtxId);
    if (lookup.error != 0) return lookup.error;
    lastRequest = lastRequest % 0xffffffff + 1;
    const std::int64_t base = static_cast<std::int64_t>(static_cast<std::uint64_t>(static_cast<std::uint32_t>(titleUserCtxId)) << 32);
    std::int64_t id = base | lastRequest;
    while (lookup.user->requests.contains(id)) --id;
    if (id <= base) throw std::runtime_error("sceNpWebApiCreateRequest: every request id of the user context is in use");
    if (requestId && !copyOut(requestId, &id, sizeof(id))) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    lookup.user->requests.emplace(id, Request{false, multipart, false, 0, 0, {}});
    return 0;
}

int sendRequest(std::int64_t requestId) {
    std::lock_guard lock(contextsMutex);
    const auto lookup = findRequest(requestId);
    if (lookup.error != 0) return lookup.error;
    auto& request = *lookup.request;
    if (request.timeout != 0 && request.endTime == 0) request.endTime = sceKernelGetProcessTime() + request.timeout;
    if (request.multipart) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    if (request.aborted && !request.expired) return SCE_NP_WEBAPI_ERROR_ABORTED;
    return SCE_NP_WEBAPI_ERROR_NOT_SIGNED_IN;
}

int sendMultipartRequest(std::int64_t requestId, int partIndex, const void* data, std::size_t dataSize) {
    if (partIndex <= 0 || !data || dataSize == 0) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    const auto lookup = findRequest(requestId);
    if (lookup.error != 0) return lookup.error;
    auto& request = *lookup.request;
    if (request.timeout != 0 && request.endTime == 0) request.endTime = sceKernelGetProcessTime() + request.timeout;
    if (request.multipart) {
        if (partIndex > static_cast<int>(request.multipartParts.size())) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
        auto& part = request.multipartParts[static_cast<std::size_t>(partIndex - 1)];
        constexpr std::size_t maxSize = std::numeric_limits<std::size_t>::max();
        part.sentSize = dataSize > maxSize - part.sentSize ? maxSize : part.sentSize + dataSize;
        for (const auto& p : request.multipartParts) {
            if (p.sentSize < p.contentLength) return 0;
        }
    }
    if (request.aborted && !request.expired) return SCE_NP_WEBAPI_ERROR_ABORTED;
    return SCE_NP_WEBAPI_ERROR_NOT_SIGNED_IN;
}

}

extern "C" {

int APS5_VABI sceNpWebApiAbortRequest(std::int64_t requestId) {
    std::lock_guard lock(contextsMutex);
    const auto lookup = findRequest(requestId);
    if (lookup.error != 0) return lookup.error;
    lookup.request->aborted = true;
    return 0;
}

int APS5_VABI sceNpWebApiCreateContext(int libCtxId, const void* onlineId) {
    if (libCtxId >= 0x8000) return SCE_NP_WEBAPI_ERROR_INVALID_LIB_CONTEXT_ID;
    if (!onlineId) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    LibraryContext* context = findLibraryContext(libCtxId);
    if (!context) return SCE_NP_WEBAPI_ERROR_LIB_CONTEXT_NOT_FOUND;
    return createUserContext(libCtxId, *context, USER_SERVICE_INITIAL_USER_ID);
}

int APS5_VABI sceNpWebApiCreateContextA(int libCtxId, int userId) {
    if (userId < 0) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    LibraryContext* context = findLibraryContext(libCtxId);
    if (!context) return SCE_NP_WEBAPI_ERROR_INVALID_LIB_CONTEXT_ID;
    if (userId != USER_SERVICE_INITIAL_USER_ID) return SCE_NP_ERROR_USER_NOT_FOUND;
    return createUserContext(libCtxId, *context, userId);
}

int APS5_VABI sceNpWebApiCreateExtdPushEventFilter(int libCtxId, int handleId, const char* npServiceName, std::uint32_t npServiceLabel, const void* filterParam, std::size_t filterParamNum) {
    return sceNpWebApiCreateServicePushEventFilter(libCtxId, handleId, npServiceName, npServiceLabel, filterParam, filterParamNum);
}

int APS5_VABI sceNpWebApiCreateHandle(int libCtxId) {
    std::lock_guard lock(contextsMutex);
    LibraryContext* context = findLibraryContext(libCtxId);
    if (!context) return SCE_NP_WEBAPI_ERROR_LIB_CONTEXT_NOT_FOUND;
    const auto handle = nextObject();
    context->handles.push_back({handle, ApplicationCompiledSdkVersion() >= SDK_VERSION_3_00});
    return handle;
}

int APS5_VABI sceNpWebApiCreatePushEventFilter(int libCtxId, const void* filterParam, std::size_t filterParamNum) {
    if (!filterParam || filterParamNum == 0) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    LibraryContext* context = findLibraryContext(libCtxId);
    if (!context) return SCE_NP_WEBAPI_ERROR_LIB_CONTEXT_NOT_FOUND;
    const auto filter = nextObject();
    context->pushEventFilters.push_back(filter);
    return filter;
}

int APS5_VABI sceNpWebApiCreateRequest(int titleUserCtxId, const char* apiGroup, const char* path, int method, const NpWebApiContentParameter* contentParameter, std::int64_t* requestId) {
    if (!apiGroup || !path) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    if (contentParameter) {
        NpWebApiContentParameter localContent{};
        if (!copyIn(&localContent, contentParameter, sizeof(localContent))) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
        if (localContent.contentLength != 0 && !localContent.contentType) return SCE_NP_WEBAPI_ERROR_INVALID_CONTENT_PARAMETER;
    }
    if (method < 0 || (method > SCE_NP_WEBAPI_HTTP_METHOD_DELETE && ApplicationCompiledSdkVersion() >= SDK_VERSION_2_50)) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    return createRequest(titleUserCtxId, false, requestId);
}

int APS5_VABI sceNpWebApiCreateServicePushEventFilter(int libCtxId, int handleId, const char* npServiceName, std::uint32_t npServiceLabel, const void* filterParam, std::size_t filterParamNum) {
    if (!npServiceName || !filterParam || filterParamNum == 0) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    if (npServiceLabel == SCE_NP_INVALID_SERVICE_LABEL && ApplicationCompiledSdkVersion() >= SDK_VERSION_2_00) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    LibraryContext* context = findLibraryContext(libCtxId);
    if (!context) return SCE_NP_WEBAPI_ERROR_LIB_CONTEXT_NOT_FOUND;
    if (!findHandle(*context, handleId)) return SCE_NP_WEBAPI_ERROR_HANDLE_NOT_FOUND;
    return SCE_NP_WEBAPI_ERROR_SIGNED_IN_USER_NOT_FOUND;
}

int APS5_VABI sceNpWebApiDeleteContext(int titleUserCtxId) {
    std::lock_guard lock(contextsMutex);
    LibraryContext* library = findLibraryContext(titleUserCtxId >> 16);
    if (!library) return SCE_NP_WEBAPI_ERROR_LIB_CONTEXT_NOT_FOUND;
    const bool erased = swapEraseFirst(library->userContexts, [titleUserCtxId](const auto& entry) { return entry.first == titleUserCtxId; });
    return erased ? 0 : SCE_NP_WEBAPI_ERROR_USER_CONTEXT_NOT_FOUND;
}

int APS5_VABI sceNpWebApiDeleteExtdPushEventFilter(int libCtxId, int filterId) {
    std::lock_guard lock(contextsMutex);
    LibraryContext* context = findLibraryContext(libCtxId);
    if (!context) return SCE_NP_WEBAPI_ERROR_LIB_CONTEXT_NOT_FOUND;
    return eraseId(context->extdPushEventFilters, filterId) ? 0 : SCE_NP_WEBAPI_ERROR_EXTD_PUSH_EVENT_FILTER_NOT_FOUND;
}

int APS5_VABI sceNpWebApiDeleteHandle(int libCtxId, int handleId) {
    std::lock_guard lock(contextsMutex);
    LibraryContext* context = findLibraryContext(libCtxId);
    if (!context) return SCE_NP_WEBAPI_ERROR_LIB_CONTEXT_NOT_FOUND;
    const bool erased = swapEraseFirst(context->handles, [handleId](const HandleEntry& entry) { return entry.id == handleId; });
    return erased ? 0 : SCE_NP_WEBAPI_ERROR_HANDLE_NOT_FOUND;
}

int APS5_VABI sceNpWebApiDeletePushEventFilter(int libCtxId, int filterId) {
    std::lock_guard lock(contextsMutex);
    LibraryContext* context = findLibraryContext(libCtxId);
    if (!context) return SCE_NP_WEBAPI_ERROR_LIB_CONTEXT_NOT_FOUND;
    return eraseId(context->pushEventFilters, filterId) ? 0 : SCE_NP_WEBAPI_ERROR_PUSH_EVENT_FILTER_NOT_FOUND;
}

int APS5_VABI sceNpWebApiDeleteRequest(std::int64_t requestId) {
    std::lock_guard lock(contextsMutex);
    const auto lookup = findUserContext(static_cast<int>(requestId >> 32));
    if (lookup.error != 0) return lookup.error;
    return lookup.user->requests.erase(requestId) ? 0 : SCE_NP_WEBAPI_ERROR_REQUEST_NOT_FOUND;
}

int APS5_VABI sceNpWebApiDeleteServicePushEventFilter(int libCtxId, int filterId) {
    std::lock_guard lock(contextsMutex);
    LibraryContext* context = findLibraryContext(libCtxId);
    if (!context) return SCE_NP_WEBAPI_ERROR_LIB_CONTEXT_NOT_FOUND;
    return eraseId(context->servicePushEventFilters, filterId) ? 0 : SCE_NP_WEBAPI_ERROR_SERVICE_PUSH_EVENT_FILTER_NOT_FOUND;
}

int APS5_VABI sceNpWebApiGetHttpResponseHeaderValue(std::int64_t requestId, const char* fieldName, char* value, std::size_t valueSize) {
    if (!fieldName || !value || valueSize == 0) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    const auto lookup = findRequest(requestId);
    if (lookup.error != 0) return lookup.error;
    return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;
}

int APS5_VABI sceNpWebApiGetHttpResponseHeaderValueLength(std::int64_t requestId, const char* fieldName, std::size_t* valueLength) {
    if (!fieldName || !valueLength) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    const auto lookup = findRequest(requestId);
    if (lookup.error != 0) return lookup.error;
    return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;
}

int APS5_VABI sceNpWebApiGetHttpStatusCode(std::int64_t requestId, int* statusCode) {
    if (!statusCode) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    const auto lookup = findRequest(requestId);
    if (lookup.error != 0) return lookup.error;
    return SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE;
}

int APS5_VABI sceNpWebApiGetMemoryPoolStats(int libCtxId, NpWebApiMemoryPoolStats* stats) {
    if (!stats) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    const LibraryContext* context = findLibraryContext(libCtxId);
    if (!context) return SCE_NP_WEBAPI_ERROR_LIB_CONTEXT_NOT_FOUND;
    const NpWebApiMemoryPoolStats localStats{context->poolSize, 0, 0};
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(stats, &localStats, sizeof(localStats));
    errno = savedErrno;
    if (!copied) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceNpWebApiInitialize(int libHttpCtxId, std::size_t poolSize) {
    std::lock_guard lock(contextsMutex);
    for (int attempt = 0; attempt < 0x7fff; ++attempt) {
        lastContext = lastContext % 0x7fff + 1;
        if (findLibraryContext(lastContext)) continue;
        contexts.emplace_back(lastContext, LibraryContext{libHttpCtxId, poolSize, {}, {}, {}, {}, {}});
        return lastContext;
    }
    return SCE_NP_WEBAPI_ERROR_LIB_CONTEXT_MAX;
}

int APS5_VABI sceNpWebApiReadData(std::int64_t requestId, void* data, std::size_t size) {
    if (!data || size == 0) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    const auto lookup = findRequest(requestId);
    if (lookup.error != 0) return lookup.error;
    if (lookup.request->aborted) return SCE_NP_WEBAPI_ERROR_ABORTED;
    return SCE_HTTP_ERROR_INVALID_ID;
}

int APS5_VABI sceNpWebApiRegisterExtdPushEventCallbackA(int titleUserCtxId, int filterId, const void* callback, void* userArg) {
    (void)userArg;
    return registerExtdPushEventCallback(titleUserCtxId, filterId, callback);
}

int APS5_VABI sceNpWebApiRegisterPushEventCallback(int titleUserCtxId, int filterId, void* callback, void* userArg) {
    (void)userArg;
    if (!callback && ApplicationCompiledSdkVersion() >= SDK_VERSION_1_00) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    const auto lookup = findUserContext(titleUserCtxId);
    if (lookup.error != 0) return lookup.error;
    if (!containsId(lookup.library->pushEventFilters, filterId) && ApplicationCompiledSdkVersion() >= SDK_VERSION_2_50) return SCE_NP_WEBAPI_ERROR_PUSH_EVENT_FILTER_NOT_FOUND;
    const auto callbackId = nextObject();
    lookup.user->pushEventCallbacks.push_back(callbackId);
    return callbackId;
}

int APS5_VABI sceNpWebApiRegisterServicePushEventCallback(int titleUserCtxId, int filterId, void* callback, void* userArg) {
    (void)userArg;
    if (!callback && ApplicationCompiledSdkVersion() >= SDK_VERSION_1_00) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    return registerServicePushEventCallback(titleUserCtxId, filterId, callback);
}

int APS5_VABI sceNpWebApiSendRequest(std::int64_t requestId, const void* data, std::size_t dataSize) {
    (void)data;
    (void)dataSize;
    return sendRequest(requestId);
}

int APS5_VABI sceNpWebApiTerminate(int libCtxId) {
    std::lock_guard lock(contextsMutex);
    const bool erased = swapEraseFirst(contexts, [libCtxId](const auto& entry) { return entry.first == libCtxId; });
    return erased ? 0 : SCE_NP_WEBAPI_ERROR_LIB_CONTEXT_NOT_FOUND;
}

int APS5_VABI sceNpWebApiUnregisterExtdPushEventCallback(int titleUserCtxId, int callbackId) {
    std::lock_guard lock(contextsMutex);
    const auto lookup = findUserContext(titleUserCtxId);
    if (lookup.error != 0) return lookup.error;
    return eraseId(lookup.user->extdPushEventCallbacks, callbackId) ? 0 : SCE_NP_WEBAPI_ERROR_EXTD_PUSH_EVENT_CALLBACK_NOT_FOUND;
}

int APS5_VABI sceNpWebApiUnregisterPushEventCallback(int titleUserCtxId, int callbackId) {
    std::lock_guard lock(contextsMutex);
    const auto lookup = findUserContext(titleUserCtxId);
    if (lookup.error != 0) return lookup.error;
    return eraseId(lookup.user->pushEventCallbacks, callbackId) ? 0 : SCE_NP_WEBAPI_ERROR_PUSH_EVENT_CALLBACK_NOT_FOUND;
}

int APS5_VABI sceNpWebApiUnregisterServicePushEventCallback(int titleUserCtxId, int callbackId) {
    std::lock_guard lock(contextsMutex);
    const auto lookup = findUserContext(titleUserCtxId);
    if (lookup.error != 0) return lookup.error;
    return eraseId(lookup.user->servicePushEventCallbacks, callbackId) ? 0 : SCE_NP_WEBAPI_ERROR_SERVICE_PUSH_EVENT_CALLBACK_NOT_FOUND;
}

int APS5_VABI sceNpWebApiAbortHandle(int libCtxId, int handleId) {
    std::lock_guard lock(contextsMutex);
    LibraryContext* context = findLibraryContext(libCtxId);
    if (!context) return SCE_NP_WEBAPI_ERROR_LIB_CONTEXT_NOT_FOUND;
    return findHandle(*context, handleId) ? 0 : SCE_NP_WEBAPI_ERROR_HANDLE_NOT_FOUND;
}

int APS5_VABI sceNpWebApiAddHttpRequestHeader(std::int64_t requestId, const char* fieldName, const char* value) {
    if (!fieldName || !value) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    return findRequest(requestId).error;
}

int APS5_VABI sceNpWebApiAddMultipartPart(std::int64_t requestId, const NpWebApiMultipartPartParameter* parameter, int* partIndex) {
    if (!parameter) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    NpWebApiMultipartPartParameter localParameter{};
    if (!copyIn(&localParameter, parameter, sizeof(localParameter))) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    const auto lookup = findRequest(requestId);
    if (lookup.error != 0) return lookup.error;
    if (localParameter.headerNum != 0 && !localParameter.headers) NotImplemented_nid_no_patch(__func__);
    lookup.request->multipartParts.push_back({localParameter.contentLength, 0});
    if (partIndex) {
        const int index = static_cast<int>(lookup.request->multipartParts.size());
        if (!copyOut(partIndex, &index, sizeof(index))) {
            lookup.request->multipartParts.pop_back();
            return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
        }
    }
    return 0;
}

void APS5_VABI sceNpWebApiCheckTimeout() {
    const std::uint64_t now = sceKernelGetProcessTime();
    std::lock_guard lock(contextsMutex);
    if (contexts.empty() || now < lastTimeoutScan + TIMEOUT_SCAN_PERIOD) return;
    lastTimeoutScan = now;
    for (auto& [libCtxId, library] : contexts) {
        for (auto& [titleUserCtxId, user] : library.userContexts) {
            for (auto& slot : user.requests.slots()) {
                if (slot.key == 0) continue;
                auto& request = slot.value;
                if (request.expired || request.endTime == 0 || request.endTime >= now) continue;
                request.expired = true;
                request.aborted = true;
            }
        }
    }
}

int APS5_VABI sceNpWebApiClearAllUnusedConnection(int titleUserCtxId, bool keep) {
    std::lock_guard lock(contextsMutex);
    const auto lookup = findUserContext(titleUserCtxId);
    if (lookup.error != 0) return lookup.error;
    (void)keep;
    return 0;
}

int APS5_VABI sceNpWebApiClearUnusedConnection(int titleUserCtxId, const void* target, bool keep) {
    if (!target) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    const auto lookup = findUserContext(titleUserCtxId);
    if (lookup.error != 0) return lookup.error;
    (void)keep;
    return 0;
}

int APS5_VABI sceNpWebApiCreateMultipartRequest(int titleUserCtxId, const char* apiGroup, const char* path, int method, std::int64_t* requestId) {
    if (!apiGroup || !path) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    if (method < 0 || (method > SCE_NP_WEBAPI_HTTP_METHOD_DELETE && ApplicationCompiledSdkVersion() >= SDK_VERSION_2_50)) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    return createRequest(titleUserCtxId, true, requestId);
}

int APS5_VABI sceNpWebApiGetConnectionStats(int titleUserCtxId, const void* target, void* result) {
    if (!target || !result) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    const auto lookup = findUserContext(titleUserCtxId);
    if (lookup.error != 0) return lookup.error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceNpWebApiGetErrorCode(std::int32_t httpStatus, const char* json, std::size_t length) {
    const int result = ApplicationCompiledSdkVersion() >= SDK_VERSION_2_50
        ? sceNpServerErrorJsonMultiGetErrorCode(httpStatus, json, length)
        : sceNpServerErrorJsonGetErrorCode(httpStatus, json, length);
    if (result == SCE_NP_SERVER_ERROR_JSON_BAD_CODE) return SCE_NP_WEBAPI_ERROR_SERVER_JSON_BAD_CODE;
    if (result == SCE_NP_SERVER_ERROR_JSON_BAD_FORMAT) return SCE_NP_WEBAPI_ERROR_SERVER_JSON_BAD_FORMAT;
    return result;
}

int APS5_VABI sceNpWebApiInitializeForPresence(int libHttpCtxId, std::size_t poolSize) {
    return sceNpWebApiInitialize(libHttpCtxId, poolSize);
}

int APS5_VABI sceNpWebApiIntCreateCtxIndExtdPushEventFilter(int libCtxId, int handleId, const void* filterParam, std::size_t filterParamNum) {
    if (!filterParam || filterParamNum == 0) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    LibraryContext* context = findLibraryContext(libCtxId);
    if (!context) return SCE_NP_WEBAPI_ERROR_LIB_CONTEXT_NOT_FOUND;
    if (!findHandle(*context, handleId)) return SCE_NP_WEBAPI_ERROR_HANDLE_NOT_FOUND;
    const auto filter = nextObject();
    context->extdPushEventFilters.push_back(filter);
    return filter;
}

int APS5_VABI sceNpWebApiIntCreateRequest(int titleUserCtxId, const char* apiGroup, const char* path, int method, const NpWebApiContentParameter* contentParameter, const NpWebApiIntCreateRequestExtraArgs* internalArgs, std::int64_t* requestId) {
    if (!apiGroup || !path || method < 0 || method > SCE_NP_WEBAPI_HTTP_METHOD_PATCH) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    if (contentParameter) {
        NpWebApiContentParameter localContent{};
        if (!copyIn(&localContent, contentParameter, sizeof(localContent))) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
        if (localContent.contentLength != 0 && !localContent.contentType) return SCE_NP_WEBAPI_ERROR_INVALID_CONTENT_PARAMETER;
    }
    NpWebApiIntCreateRequestExtraArgs localInternal{};
    if (internalArgs && !copyIn(&localInternal, internalArgs, sizeof(localInternal))) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    if (internalArgs && (localInternal.unknown0 || localInternal.unknown1 || localInternal.unknown2)) {
        const auto lookup = findUserContext(titleUserCtxId);
        if (lookup.error != 0) return lookup.error;
        NotImplemented_nid_no_patch("sceNpWebApiIntCreateRequest with internal arguments set");
    }
    return createRequest(titleUserCtxId, false, requestId);
}

int APS5_VABI sceNpWebApiIntCreateServicePushEventFilter(int libCtxId, int handleId, const char* npServiceName, std::uint32_t npServiceLabel, const void* filterParam, std::size_t filterParamNum) {
    (void)npServiceLabel;
    if (!filterParam || filterParamNum == 0) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    LibraryContext* context = findLibraryContext(libCtxId);
    if (!context) return SCE_NP_WEBAPI_ERROR_LIB_CONTEXT_NOT_FOUND;
    if (!findHandle(*context, handleId)) return SCE_NP_WEBAPI_ERROR_HANDLE_NOT_FOUND;
    if (npServiceName) return SCE_NP_WEBAPI_ERROR_SIGNED_IN_USER_NOT_FOUND;
    const auto filter = nextObject();
    context->servicePushEventFilters.push_back(filter);
    return filter;
}

int APS5_VABI sceNpWebApiIntInitialize(const NpWebApiIntInitializeArgs* args) {
    NpWebApiIntInitializeArgs localArgs{};
    if (!args || !copyIn(&localArgs, args, sizeof(localArgs)) || localArgs.structSize != sizeof(NpWebApiIntInitializeArgs)) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    return sceNpWebApiInitialize(static_cast<int>(localArgs.libHttpCtxId), localArgs.poolSize);
}

int APS5_VABI sceNpWebApiIntRegisterServicePushEventCallback(int titleUserCtxId, int filterId, void* callback, void* userArg) {
    (void)userArg;
    if (!callback) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    return registerServicePushEventCallback(titleUserCtxId, filterId, callback);
}

int APS5_VABI sceNpWebApiIntRegisterServicePushEventCallbackA(int titleUserCtxId, int filterId, void* callback, void* userArg) {
    (void)userArg;
    if (!callback) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    return registerServicePushEventCallback(titleUserCtxId, filterId, callback);
}

int APS5_VABI sceNpWebApiRegisterExtdPushEventCallback(int titleUserCtxId, int filterId, void* callback, void* userArg) {
    (void)userArg;
    if (!callback) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    return registerExtdPushEventCallback(titleUserCtxId, filterId, callback);
}

int APS5_VABI sceNpWebApiRegisterNotificationCallback(int titleUserCtxId, void* callback, void* userArg) {
    (void)userArg;
    if (!callback) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    return findUserContext(titleUserCtxId).error;
}

int APS5_VABI sceNpWebApiSendMultipartRequest(std::int64_t requestId, int partIndex, const void* data, std::size_t dataSize) {
    return sendMultipartRequest(requestId, partIndex, data, dataSize);
}

int APS5_VABI sceNpWebApiSendMultipartRequest2(std::int64_t requestId, int partIndex, const void* data, std::size_t dataSize, void* responseInformation) {
    (void)responseInformation;
    return sendMultipartRequest(requestId, partIndex, data, dataSize);
}

int APS5_VABI sceNpWebApiSendRequest2(std::int64_t requestId, const void* data, std::size_t dataSize, void* responseInformation) {
    (void)data;
    (void)dataSize;
    (void)responseInformation;
    return sendRequest(requestId);
}

int APS5_VABI sceNpWebApiSetHandleTimeout(int libCtxId, int handleId, std::uint32_t timeout) {
    (void)timeout;
    std::lock_guard lock(contextsMutex);
    LibraryContext* context = findLibraryContext(libCtxId);
    if (!context) return SCE_NP_WEBAPI_ERROR_LIB_CONTEXT_NOT_FOUND;
    const HandleEntry* entry = findHandle(*context, handleId);
    return entry && entry->timeoutCapable ? 0 : SCE_NP_WEBAPI_ERROR_HANDLE_NOT_FOUND;
}

int APS5_VABI sceNpWebApiSetMaxConnection(int libCtxId, int maxConnection) {
    if (maxConnection > 16) return SCE_NP_WEBAPI_ERROR_INVALID_ARGUMENT;
    std::lock_guard lock(contextsMutex);
    return findLibraryContext(libCtxId) ? 0 : SCE_NP_WEBAPI_ERROR_LIB_CONTEXT_NOT_FOUND;
}

int APS5_VABI sceNpWebApiSetMultipartContentType(std::int64_t requestId, const char* typeName, const char* boundary) {
    (void)typeName;
    (void)boundary;
    std::lock_guard lock(contextsMutex);
    return findRequest(requestId).error;
}

int APS5_VABI sceNpWebApiSetRequestTimeout(std::int64_t requestId, std::uint32_t timeout) {
    std::lock_guard lock(contextsMutex);
    const auto lookup = findRequest(requestId);
    if (lookup.error != 0) return lookup.error;
    lookup.request->timeout = timeout;
    return 0;
}

int APS5_VABI sceNpWebApiUnregisterNotificationCallback(int titleUserCtxId) {
    std::lock_guard lock(contextsMutex);
    return findUserContext(titleUserCtxId).error;
}

int APS5_VABI sceNpWebApiVshInitialize(int libHttpCtxId, std::size_t poolSize) {
    return sceNpWebApiInitialize(libHttpCtxId, poolSize);
}

}
