#include "prx/libSceVoiceChat/include/InventoryExports.hpp"
#include "prx/libSceVoiceChat/include/Api.hpp"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstddef>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include "SceTypes.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"

namespace {
constexpr int VOICECHAT_ERROR_SIGNED_OUT = static_cast<int>(0x80550006u);
constexpr int ErrorNotInitialized = static_cast<int>(0x816D0001u);
constexpr int ErrorAlreadyInitialized = static_cast<int>(0x816D0002u);
constexpr int ErrorInvalidArgument = static_cast<int>(0x816D0003u);
constexpr int ErrorInvalidParam = static_cast<int>(0x816D0004u);
constexpr int ErrorRequestNotFound = static_cast<int>(0x816D0009u);
constexpr int ErrorHandlerNotRegistered = static_cast<int>(0x816D0014u);
constexpr int ErrorHandlerAlreadyRegistered = static_cast<int>(0x816D0015u);
constexpr int ErrorHandlerTableFull = static_cast<int>(0x816D0016u);
constexpr int ErrorMicEventMode = static_cast<int>(0x816D0022u);
constexpr std::uint32_t MicEventMode2SdkVersion = 0x10000000u;
constexpr std::size_t MicHandlerSlots = 4;

struct InitializeParam {
    std::uint32_t memorySize;
    std::uint32_t memorySizeHigh;
    std::uint32_t micEventMode;
    std::uint8_t reserved[28];
};
static_assert(sizeof(InitializeParam) == 0x28);

struct MicHandler {
    std::int32_t userId = -1;
    void* handler = nullptr;
    void* userArg = nullptr;
};

struct VoiceChatState {
    std::mutex lock;
    bool initialized = false;
    std::uint32_t micEventMode = 0;
    std::uint8_t handlers[0x30]{};
    void* handlersArg = nullptr;
    MicHandler micHandlers[2][MicHandlerSlots];
};

VoiceChatState& State() {
    static VoiceChatState state;
    return state;
}

bool ValidUserId(std::int32_t userId) {
    return static_cast<std::uint32_t>(userId) - 0x10000000u < 0x30000000u;
}

int RegisterMicHandler(std::uint32_t mode, std::int32_t userId, void* handler, void* userArg) {
    auto& state = State();
    std::lock_guard<std::mutex> guard(state.lock);
    if (!state.initialized) return ErrorNotInitialized;
    if (state.micEventMode != mode) return ErrorMicEventMode;
    if (!ValidUserId(userId) || handler == nullptr) return ErrorInvalidArgument;
    auto& table = state.micHandlers[mode];
    MicHandler* free = nullptr;
    for (auto& entry : table) {
        if (free == nullptr && entry.userId == -1) free = &entry;
    }
    if (free == nullptr) return ErrorHandlerTableFull;
    for (const auto& entry : table) {
        if (entry.userId == userId) return ErrorHandlerAlreadyRegistered;
    }
    *free = MicHandler{userId, handler, userArg};
    return 0;
}

int UnregisterMicHandler(std::uint32_t mode, std::int32_t userId) {
    auto& state = State();
    std::lock_guard<std::mutex> guard(state.lock);
    if (!state.initialized) return ErrorNotInitialized;
    if (state.micEventMode != mode) return ErrorMicEventMode;
    if (!ValidUserId(userId)) return ErrorInvalidArgument;
    for (auto& entry : state.micHandlers[mode]) {
        if (entry.userId == userId) {
            entry = MicHandler{};
            return 0;
        }
    }
    return ErrorHandlerNotRegistered;
}

int CheckRequest(int requestId) {
    auto& state = State();
    std::lock_guard<std::mutex> guard(state.lock);
    if (!state.initialized) return ErrorNotInitialized;
    if (requestId == 0) return ErrorInvalidArgument;
    return ErrorRequestNotFound;
}
}  // namespace

namespace {
void logSoft(const char* func, const char* what) {
    static std::mutex mtx;
    static std::map<std::string, int> hits;
    std::lock_guard<std::mutex> lk(mtx);
    if (++hits[func] > 3) {
        return;
    }
    std::fprintf(stderr, "[SOFT-VOICECHAT] %s -> %s\n", func, what);
    std::fflush(stderr);
}

int offlineRequest(const char* func) {
    logSoft(func, "SIGNED_OUT (offline)");
    return VOICECHAT_ERROR_SIGNED_OUT;
}
}  // namespace

extern "C" {

int APS5_VABI sceVoiceChatRegisterMicEventHandler2(std::int32_t userId, void* handler, void* userArg) {
    return RegisterMicHandler(1, userId, handler, userArg);
}

int APS5_VABI sceVoiceChatUnregisterMicEventHandler2(std::int32_t userId) {
    return UnregisterMicHandler(1, userId);
}

int APS5_VABI sceVoiceChatInitialize(const void* param) {
    auto& state = State();
    std::lock_guard<std::mutex> guard(state.lock);
    if (state.initialized) return ErrorAlreadyInitialized;
    InitializeParam value{};
    if (param == nullptr || !GuestCopyIn_nid_no_patch(&value, param, sizeof(value))) return ErrorInvalidArgument;
    for (const auto byte : value.reserved) {
        if (byte != 0) return ErrorInvalidParam;
    }
    if (value.memorySize == 0 || (value.memorySize & 0x3FFFu) != 0 || value.memorySizeHigh != 0) return ErrorInvalidParam;
    const std::uint32_t maximumMode = ApplicationCompiledSdkVersion() >= MicEventMode2SdkVersion ? 1u : 0u;
    if (value.micEventMode > maximumMode) return ErrorInvalidParam;
    state.initialized = true;
    state.micEventMode = value.micEventMode;
    std::memset(state.handlers, 0, sizeof(state.handlers));
    state.handlersArg = nullptr;
    for (auto& table : state.micHandlers) {
        for (auto& entry : table) entry = MicHandler{};
    }
    return 0;
}

int APS5_VABI sceVoiceChatTerminate(void) {
    auto& state = State();
    std::lock_guard<std::mutex> guard(state.lock);
    if (!state.initialized) return ErrorNotInitialized;
    state.initialized = false;
    return 0;
}

int APS5_VABI sceVoiceChatRegisterHandlers(const void* handlers, void* userArg) {
    auto& state = State();
    std::lock_guard<std::mutex> guard(state.lock);
    if (!state.initialized) return ErrorNotInitialized;
    std::uint8_t value[sizeof(state.handlers)];
    if (handlers == nullptr || !GuestCopyIn_nid_no_patch(value, handlers, sizeof(value))) return ErrorInvalidArgument;
    std::memcpy(state.handlers, value, sizeof(value));
    state.handlersArg = userArg;
    return 0;
}

int APS5_VABI sceVoiceChatRegisterMicEventHandler(std::int32_t userId, void* handler, void* userArg) {
    return RegisterMicHandler(0, userId, handler, userArg);
}

int APS5_VABI sceVoiceChatProcessEvent(void) {
    auto& state = State();
    std::lock_guard<std::mutex> guard(state.lock);
    return state.initialized ? 0 : ErrorNotInitialized;
}

int APS5_VABI sceVoiceChatDeleteRequest(int requestId) {
    return CheckRequest(requestId);
}

int APS5_VABI sceVoiceChatCreateRequest(void* a, void* b) {
    (void)a;
    (void)b;
    logSoft(__func__, "SIGNED_OUT (offline)");
    return VOICECHAT_ERROR_SIGNED_OUT;
}

int APS5_VABI sceVoiceChatRequestRegisterSession(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }
int APS5_VABI sceVoiceChatRequestUnregisterSession(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }
int APS5_VABI sceVoiceChatRequestCreateGameSessionVoiceChatChannel(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }
int APS5_VABI sceVoiceChatRequestDeleteGameSessionVoiceChatChannel(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }
int APS5_VABI sceVoiceChatRequestJoinGameSessionVoiceChatChannel(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }
int APS5_VABI sceVoiceChatRequestLeaveGameSessionVoiceChatChannel(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }
int APS5_VABI sceVoiceChatRequestCreatePlayerSessionVoiceChatChannel(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }
int APS5_VABI sceVoiceChatRequestDeletePlayerSessionVoiceChatChannel(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }
int APS5_VABI sceVoiceChatRequestJoinPlayerSessionVoiceChatChannel(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }
int APS5_VABI sceVoiceChatRequestLeavePlayerSessionVoiceChatChannel(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }
int APS5_VABI sceVoiceChatRequestCreateVoiceChatGroup(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }
int APS5_VABI sceVoiceChatRequestJoinVoiceChatGroup(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }
int APS5_VABI sceVoiceChatRequestLeaveVoiceChatGroup(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }
int APS5_VABI sceVoiceChatRequestDeleteVoiceChatGroup(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }

int APS5_VABI sceVoiceChatRequest0(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }
int APS5_VABI sceVoiceChatRequest1(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }
int APS5_VABI sceVoiceChatRequestAcsTts(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }
int APS5_VABI sceVoiceChatRequestAction(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }
int APS5_VABI sceVoiceChatRequestSetMemberVolume(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }
int APS5_VABI sceVoiceChatRequestUpdateGameSessionVoiceChatChannelName(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }
int APS5_VABI sceVoiceChatRequestUpdatePlayerSessionVoiceChatChannelName(int requestId, void* a, void* b) { (void)requestId; (void)a; (void)b; return offlineRequest(__func__); }

int APS5_VABI sceVoiceChatAbortRequest(int requestId) {
    return CheckRequest(requestId);
}

int APS5_VABI sceVoiceChatGetActiveChannel(void* channel) {
    (void)channel;
    logSoft(__func__, "SIGNED_OUT (offline)");
    return VOICECHAT_ERROR_SIGNED_OUT;
}

int APS5_VABI sceVoiceChatGetChannelMemberActiveChannelMatchingState(void* a, void* b) {
    (void)a;
    (void)b;
    logSoft(__func__, "SIGNED_OUT (offline)");
    return VOICECHAT_ERROR_SIGNED_OUT;
}

int APS5_VABI sceVoiceChatGetChannelMemberVoiceConnectionState(void* a, void* b) {
    (void)a;
    (void)b;
    logSoft(__func__, "SIGNED_OUT (offline)");
    return VOICECHAT_ERROR_SIGNED_OUT;
}

int APS5_VABI sceVoiceChatGetChatChannelMemberInfoList(void* a, void* b) {
    (void)a;
    (void)b;
    logSoft(__func__, "SIGNED_OUT (offline)");
    return VOICECHAT_ERROR_SIGNED_OUT;
}

int APS5_VABI sceVoiceChatGetChatGroupMemberInfoList(void* a, void* b) {
    (void)a;
    (void)b;
    logSoft(__func__, "SIGNED_OUT (offline)");
    return VOICECHAT_ERROR_SIGNED_OUT;
}

int APS5_VABI sceVoiceChatGetMicState(void* state) {
    (void)state;
    logSoft(__func__, "SIGNED_OUT (offline)");
    return VOICECHAT_ERROR_SIGNED_OUT;
}

int APS5_VABI sceVoiceChatGetUserVoiceVolumeGain(void* a, void* gain) {
    (void)a;
    (void)gain;
    logSoft(__func__, "SIGNED_OUT (offline)");
    return VOICECHAT_ERROR_SIGNED_OUT;
}

int APS5_VABI sceVoiceChatSetUserVoiceVolumeGain(void* a, int32_t gain) {
    (void)a;
    (void)gain;
    logSoft(__func__, "SIGNED_OUT (offline)");
    return VOICECHAT_ERROR_SIGNED_OUT;
}

int APS5_VABI sceVoiceChatRegisterChannelEventHandler(void*, void*) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI sceVoiceChatRegisterDaemonEventHandler(void*, void*) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI sceVoiceChatRegisterMemberEventHandler(void*, void*) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI sceVoiceChatRegisterPartyUserStateChangedHandler(void*, void*) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI sceVoiceChatRegisterVoiceEventHandler(void*, void*) {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVoiceChatStartAccessibilityEvent(void*) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI sceVoiceChatStartChannelEvent(void*) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI sceVoiceChatStartDaemonEvent(void*) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI sceVoiceChatStartMemberEvent(void*) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI sceVoiceChatStartRangedMemberEvent(void*) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI sceVoiceChatStartVoiceEvent(void*) {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVoiceChatStopAccessibilityEvent(void*) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI sceVoiceChatStopChannelEvent(void*) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI sceVoiceChatStopDaemonEvent(void*) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI sceVoiceChatStopMemberEvent(void*) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI sceVoiceChatStopRangedMemberEvent(void*) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI sceVoiceChatStopVoiceEvent(void*) {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceVoiceChatUnregisterAccessibilityEventHandler(void*) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI sceVoiceChatUnregisterChannelEventHandler(void*) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI sceVoiceChatUnregisterDaemonEventHandler(void*) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI sceVoiceChatUnregisterMemberEventHandler(void*) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI sceVoiceChatUnregisterMicEventHandler(std::int32_t userId) {
    return UnregisterMicHandler(0, userId);
}
int APS5_VABI sceVoiceChatUnregisterPartyUserStateChangedHandler(void*) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI sceVoiceChatUnregisterRangedMemberEventHandler(void*) {
    NotImplemented_nid_no_patch(__func__);
}
int APS5_VABI sceVoiceChatUnregisterVoiceEventHandler(void*) {
    NotImplemented_nid_no_patch(__func__);
}

}
