#include "prx/libSceGameUpdate/include/Api.hpp"
#include <cerrno>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceRegMgr/include/Api.hpp"

static constexpr int SCE_GAME_UPDATE_ERROR_NOT_INITIALIZED = static_cast<int>(0x80412801);
static constexpr int SCE_GAME_UPDATE_ERROR_ALREADY_INITIALIZED = static_cast<int>(0x80412802);
static constexpr int SCE_GAME_UPDATE_ERROR_INVALID_ARGUMENT = static_cast<int>(0x80412803);
static constexpr int SCE_GAME_UPDATE_ERROR_INVALID_SIZE = static_cast<int>(0x80412804);
static constexpr int SCE_GAME_UPDATE_ERROR_REQUEST_NOT_FOUND = static_cast<int>(0x80412805);
static constexpr int SCE_GAME_UPDATE_ERROR_TOO_MANY_REQUESTS = static_cast<int>(0x80412806);
static constexpr int SCE_GAME_UPDATE_ERROR_ABORTED = static_cast<int>(0x80412807);
static constexpr int FIRST_REQUEST_ID = 0x20000000;
static constexpr int LAST_REQUEST_ID = 0x2FFFFFFF;
static constexpr std::int64_t CHECK_TITLE_DEBUG_KEY = 0x0c44671a5fb18a34;
static constexpr char CHECK_TITLE_UPDATE_VERSION[] = "99.999.999";

static_assert(sizeof(GameUpdateCheckParam) == 0x30);
static_assert(sizeof(GameUpdateCheckResult) == 0x30);

struct Request {
    int id;
    bool aborted;
};

static std::mutex stateMutex;
static bool initialized = false;
static int nextRequestId = FIRST_REQUEST_ID;
static std::array<Request, 8> requests{};

static Request* findRequest(int requestId) {
    for (Request& request : requests) {
        if (request.id != 0 && request.id == requestId) {
            return &request;
        }
    }
    return nullptr;
}

static int followingRequestId(int requestId) {
    return requestId == LAST_REQUEST_ID ? FIRST_REQUEST_ID : requestId + 1;
}

static int takeRequestId() {
    int requestId = nextRequestId;
    while (findRequest(requestId) != nullptr) {
        requestId = followingRequestId(requestId);
    }
    nextRequestId = followingRequestId(requestId);
    return requestId;
}

static int checkRequestId(int requestId, Request** request) {
    if (requestId <= 0) {
        return SCE_GAME_UPDATE_ERROR_REQUEST_NOT_FOUND;
    }
    if (!initialized) {
        return SCE_GAME_UPDATE_ERROR_NOT_INITIALIZED;
    }
    *request = findRequest(requestId);
    if (*request == nullptr) {
        return SCE_GAME_UPDATE_ERROR_REQUEST_NOT_FOUND;
    }
    return 0;
}

static bool hasNonZeroReserved(const GameUpdateCheckParam* param) {
    for (std::uint32_t word : param->reserved) {
        if (word != 0) {
            return true;
        }
    }
    return false;
}

extern "C" {

int APS5_VABI sceGameUpdateAbortRequest(int requestId) {
    std::lock_guard lock(stateMutex);
    Request* request = nullptr;
    if (int error = checkRequestId(requestId, &request); error != 0) {
        return error;
    }
    request->aborted = true;
    return 0;
}

int APS5_VABI sceGameUpdateCheck(int requestId, const GameUpdateCheckParam* param, GameUpdateCheckResult* result) {
    const int savedErrno = errno;
    if (requestId <= 0) {
        return SCE_GAME_UPDATE_ERROR_REQUEST_NOT_FOUND;
    }
    if (param == nullptr || result == nullptr) {
        return SCE_GAME_UPDATE_ERROR_INVALID_ARGUMENT;
    }
    GameUpdateCheckParam localParam{};
    GameUpdateCheckResult localResult{};
    if (!GuestCopyIn_nid_no_patch(&localParam, param, sizeof(localParam)) ||
        !GuestCopyIn_nid_no_patch(&localResult, result, sizeof(localResult))) {
        errno = savedErrno;
        return SCE_GAME_UPDATE_ERROR_INVALID_ARGUMENT;
    }
    if (localParam.size != sizeof(GameUpdateCheckParam) || localResult.size != sizeof(GameUpdateCheckResult)) {
        errno = savedErrno;
        return SCE_GAME_UPDATE_ERROR_INVALID_SIZE;
    }
    if (localParam.option != 0 || hasNonZeroReserved(&localParam)) {
        errno = savedErrno;
        return SCE_GAME_UPDATE_ERROR_INVALID_ARGUMENT;
    }
    std::lock_guard lock(stateMutex);
    Request* request = nullptr;
    if (int error = checkRequestId(requestId, &request); error != 0) {
        errno = savedErrno;
        return error;
    }
    if (request->aborted) {
        errno = savedErrno;
        return SCE_GAME_UPDATE_ERROR_ABORTED;
    }
    localResult.found = false;
    localResult.addcont_found = false;
    const GuestArena::HostWrite guard(result, sizeof(localResult));
    const bool copied = guard.Open() && GuestWritable_nid_no_patch(result, sizeof(localResult)) &&
        GuestCopyOut_nid_no_patch(result, &localResult, sizeof(localResult));
    errno = savedErrno;
    if (!copied) return SCE_GAME_UPDATE_ERROR_INVALID_ARGUMENT;
    return 0;
}

int APS5_VABI sceGameUpdateCreateRequest(void) {
    std::lock_guard lock(stateMutex);
    if (!initialized) {
        return SCE_GAME_UPDATE_ERROR_NOT_INITIALIZED;
    }
    for (Request& request : requests) {
        if (request.id != 0) {
            continue;
        }
        const int requestId = takeRequestId();
        request = {requestId, false};
        return requestId;
    }
    return SCE_GAME_UPDATE_ERROR_TOO_MANY_REQUESTS;
}

int APS5_VABI sceGameUpdateDeleteRequest(int requestId) {
    std::lock_guard lock(stateMutex);
    Request* request = nullptr;
    if (int error = checkRequestId(requestId, &request); error != 0) {
        return error;
    }
    *request = {};
    return 0;
}

int APS5_VABI sceGameUpdateGetAddcontLatestVersion(uint32_t serviceLabel, const NpUnifiedEntitlementLabel* entitlementLabel, GameUpdateAddcontVersionInfo* info) {
    (void)serviceLabel;
    if (info == nullptr) {
        return SCE_GAME_UPDATE_ERROR_INVALID_ARGUMENT;
    }
    if (entitlementLabel == nullptr) {
        return SCE_GAME_UPDATE_ERROR_INVALID_ARGUMENT;
    }
    {
        std::lock_guard lock(stateMutex);
        if (!initialized) {
            return SCE_GAME_UPDATE_ERROR_NOT_INITIALIZED;
        }
    }
    NpUnifiedEntitlementLabel localLabel{};
    const int savedErrno = errno;
    if (!GuestCopyIn_nid_no_patch(&localLabel, entitlementLabel, sizeof(localLabel))) {
        errno = savedErrno;
        return SCE_GAME_UPDATE_ERROR_INVALID_ARGUMENT;
    }
    constexpr bool found = false;
    const bool copied = GuestCopyOut_nid_no_patch(&info->found, &found, sizeof(found));
    errno = savedErrno;
    return copied ? 0 : SCE_GAME_UPDATE_ERROR_INVALID_ARGUMENT;
}

int APS5_VABI sceGameUpdateInitialize(void) {
    std::lock_guard lock(stateMutex);
    if (initialized) {
        return SCE_GAME_UPDATE_ERROR_ALREADY_INITIALIZED;
    }
    initialized = true;
    return 0;
}

int APS5_VABI sceGameUpdateTerminate(void) {
    std::lock_guard lock(stateMutex);
    if (!initialized) {
        return SCE_GAME_UPDATE_ERROR_NOT_INITIALIZED;
    }
    initialized = false;
    requests = {};
    return 0;
}

int APS5_VABI sceGameUpdateCheckTitle(int requestId, int title, GameUpdateCheckResult* result) {
    const int savedErrno = errno;
    if (requestId <= 0) {
        return SCE_GAME_UPDATE_ERROR_REQUEST_NOT_FOUND;
    }
    if (title == -1 || result == nullptr) {
        return SCE_GAME_UPDATE_ERROR_INVALID_ARGUMENT;
    }
    decltype(GameUpdateCheckResult::size) size{};
    if (!GuestCopyIn_nid_no_patch(&size, result, sizeof(size))) {
        errno = savedErrno;
        return SCE_GAME_UPDATE_ERROR_INVALID_ARGUMENT;
    }
    if (size != sizeof(GameUpdateCheckResult)) {
        errno = savedErrno;
        return SCE_GAME_UPDATE_ERROR_INVALID_SIZE;
    }
    {
        std::lock_guard lock(stateMutex);
        Request* request = nullptr;
        if (int error = checkRequestId(requestId, &request); error != 0) {
            errno = savedErrno;
            return error;
        }
    }
    bool found = false;
    bool addcontFound = false;
    std::int32_t debugValue = 0;
    if (sceRegMgrNonSysGetInt(CHECK_TITLE_DEBUG_KEY, 0, &debugValue) >= 0 &&
        (static_cast<std::uint32_t>(debugValue) & 1u) != 0) {
        found = (static_cast<std::uint32_t>(debugValue) & 2u) != 0;
        addcontFound = (static_cast<std::uint32_t>(debugValue) & 4u) != 0;
    }
    {
        std::lock_guard lock(stateMutex);
        Request* request = findRequest(requestId);
        if (request == nullptr) {
            errno = savedErrno;
            return SCE_GAME_UPDATE_ERROR_REQUEST_NOT_FOUND;
        }
        if (request->aborted) {
            errno = savedErrno;
            return SCE_GAME_UPDATE_ERROR_ABORTED;
        }
    }
    GameUpdateCheckResult localResult{};
    if (!GuestCopyIn_nid_no_patch(&localResult, result, sizeof(localResult))) {
        errno = savedErrno;
        return SCE_GAME_UPDATE_ERROR_INVALID_ARGUMENT;
    }
    localResult.found = found;
    localResult.addcont_found = addcontFound;
    if (found) {
        static_assert(sizeof(CHECK_TITLE_UPDATE_VERSION) == sizeof(localResult.content_version));
        std::memcpy(localResult.content_version, CHECK_TITLE_UPDATE_VERSION, sizeof(CHECK_TITLE_UPDATE_VERSION));
    }
    const GuestArena::HostWrite guard(result, sizeof(localResult));
    const bool copied = guard.Open() && GuestWritable_nid_no_patch(result, sizeof(localResult)) &&
        GuestCopyOut_nid_no_patch(result, &localResult, sizeof(localResult));
    errno = savedErrno;
    if (!copied) return SCE_GAME_UPDATE_ERROR_INVALID_ARGUMENT;
    return 0;
}

}
