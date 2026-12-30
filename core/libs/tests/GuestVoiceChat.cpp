#include "ProcessParametersFixture.hpp"
#include "prx/libSceVoiceChat/include/Api.hpp"
#include "prx/libSceVoiceChat/include/InventoryExports.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

constexpr int SignedOut = static_cast<int>(0x80550006u);
constexpr int NotInitialized = static_cast<int>(0x816D0001u);
constexpr int AlreadyInitialized = static_cast<int>(0x816D0002u);
constexpr int InvalidArgument = static_cast<int>(0x816D0003u);
constexpr int InvalidParam = static_cast<int>(0x816D0004u);
constexpr int RequestNotFound = static_cast<int>(0x816D0009u);
constexpr int HandlerNotRegistered = static_cast<int>(0x816D0014u);
constexpr int HandlerAlreadyRegistered = static_cast<int>(0x816D0015u);
constexpr int HandlerTableFull = static_cast<int>(0x816D0016u);
constexpr int MicEventMode = static_cast<int>(0x816D0022u);
constexpr std::uint32_t LastSdkWithoutMode2 = 0x0FFFFFFFu;
constexpr std::uint32_t FirstSdkWithMode2 = 0x10000000u;
constexpr std::int32_t FirstUser = 0x10000000;

alignas(16) std::array<std::byte, 0x40> process{};
int marker = 0;

void Require(bool value, const char* what) {
    if (value) return;
    std::printf("VoiceChat: %s\n", what);
    std::abort();
}

void SetSdkVersion(std::uint32_t version) {
    std::memcpy(process.data() + 0x10, &version, sizeof(version));
}

void APS5_VABI MicEvent(std::int32_t, const void*, void*) {
}

struct Param {
    std::uint32_t memorySize = 0x10000;
    std::uint32_t memorySizeHigh = 0;
    std::uint32_t micEventMode = 0;
    std::uint8_t reserved[28]{};
};

void CheckBeforeInitialize() {
    Require(sceVoiceChatTerminate() == NotInitialized, "terminate before initialize");
    Require(sceVoiceChatProcessEvent() == NotInitialized, "process event before initialize");
    Require(sceVoiceChatRegisterHandlers(nullptr, nullptr) == NotInitialized, "handlers are checked before initialization");
    Require(sceVoiceChatRegisterMicEventHandler(FirstUser, reinterpret_cast<void*>(&MicEvent), nullptr) == NotInitialized, "mic handler before initialize");
    Require(sceVoiceChatUnregisterMicEventHandler(FirstUser) == NotInitialized, "mic unregister before initialize");
    Require(sceVoiceChatRegisterMicEventHandler2(FirstUser, reinterpret_cast<void*>(&MicEvent), nullptr) == NotInitialized, "mic handler 2 before initialize");
    Require(sceVoiceChatUnregisterMicEventHandler2(FirstUser) == NotInitialized, "mic unregister 2 before initialize");
    Require(sceVoiceChatDeleteRequest(0) == NotInitialized, "request id is checked before initialization in delete");
    Require(sceVoiceChatAbortRequest(0) == NotInitialized, "request id is checked before initialization in abort");
}

void CheckInitializeParam() {
    SetSdkVersion(LastSdkWithoutMode2);
    Require(sceVoiceChatInitialize(nullptr) == InvalidArgument, "null param accepted");
    Param param;
    param.memorySize = 0;
    Require(sceVoiceChatInitialize(&param) == InvalidParam, "zero memory size accepted");
    param.memorySize = 0x4001;
    Require(sceVoiceChatInitialize(&param) == InvalidParam, "memory size not a multiple of 16 KiB accepted");
    param = Param{};
    param.memorySizeHigh = 1;
    Require(sceVoiceChatInitialize(&param) == InvalidParam, "memory size above 4 GiB accepted");
    param = Param{};
    param.reserved[0] = 1;
    Require(sceVoiceChatInitialize(&param) == InvalidParam, "first reserved byte accepted");
    param = Param{};
    param.reserved[27] = 1;
    Require(sceVoiceChatInitialize(&param) == InvalidParam, "last reserved byte accepted");
    param = Param{};
    param.micEventMode = 1;
    Require(sceVoiceChatInitialize(&param) == InvalidParam, "mic event mode 1 accepted before SDK 10.00");
    SetSdkVersion(FirstSdkWithMode2);
    param.micEventMode = 2;
    Require(sceVoiceChatInitialize(&param) == InvalidParam, "mic event mode 2 accepted");
    Require(sceVoiceChatProcessEvent() == NotInitialized, "a refused param initialized the library");
}

void CheckMode0() {
    SetSdkVersion(LastSdkWithoutMode2);
    Param param;
    param.memorySize = 0x4000;
    Require(sceVoiceChatInitialize(&param) == 0, "initialization failed");
    Require(sceVoiceChatInitialize(&param) == AlreadyInitialized, "second initialization accepted");
    Require(sceVoiceChatProcessEvent() == 0, "event processing failed");

    void* handlers[6] = {&marker, nullptr, &marker, nullptr, nullptr, &marker};
    Require(sceVoiceChatRegisterHandlers(nullptr, &marker) == InvalidArgument, "null handlers accepted");
    Require(sceVoiceChatRegisterHandlers(handlers, &marker) == 0, "register handlers failed");
    Require(sceVoiceChatRegisterHandlers(handlers, nullptr) == 0, "handlers are not replaced");

    void* handler = reinterpret_cast<void*>(&MicEvent);
    Require(sceVoiceChatRegisterMicEventHandler2(-1, nullptr, nullptr) == MicEventMode, "mode is not checked first by register 2");
    Require(sceVoiceChatUnregisterMicEventHandler2(-1) == MicEventMode, "mode is not checked first by unregister 2");
    Require(sceVoiceChatRegisterMicEventHandler(FirstUser - 1, handler, nullptr) == InvalidArgument, "user below the range accepted");
    Require(sceVoiceChatRegisterMicEventHandler(0x40000000, handler, nullptr) == InvalidArgument, "user above the range accepted");
    Require(sceVoiceChatRegisterMicEventHandler(-1, handler, nullptr) == InvalidArgument, "user -1 accepted");
    Require(sceVoiceChatRegisterMicEventHandler(FirstUser, nullptr, nullptr) == InvalidArgument, "null mic handler accepted");
    Require(sceVoiceChatUnregisterMicEventHandler(FirstUser) == HandlerNotRegistered, "empty table unregistered a user");
    for (std::int32_t index = 0; index < 4; ++index) {
        Require(sceVoiceChatRegisterMicEventHandler(FirstUser + index, handler, &marker) == 0, "mic handler was not registered");
    }
    Require(sceVoiceChatRegisterMicEventHandler(FirstUser + 1, handler, nullptr) == HandlerTableFull, "table size is not checked first");
    Require(sceVoiceChatRegisterMicEventHandler(0x3FFFFFFF, handler, nullptr) == HandlerTableFull, "fifth user accepted");
    Require(sceVoiceChatUnregisterMicEventHandler(0x3FFFFFFF) == HandlerNotRegistered, "unknown user unregistered");
    Require(sceVoiceChatUnregisterMicEventHandler(0) == InvalidArgument, "user 0 is not refused on unregister");
    Require(sceVoiceChatUnregisterMicEventHandler(FirstUser + 2) == 0, "mic handler was not unregistered");
    Require(sceVoiceChatUnregisterMicEventHandler(FirstUser + 2) == HandlerNotRegistered, "mic handler unregistered twice");
    Require(sceVoiceChatRegisterMicEventHandler(FirstUser + 1, handler, nullptr) == HandlerAlreadyRegistered, "user registered twice");
    Require(sceVoiceChatRegisterMicEventHandler(0x3FFFFFFF, handler, nullptr) == 0, "freed slot was not reused");

    Require(sceVoiceChatDeleteRequest(0) == InvalidArgument, "request 0 accepted by delete");
    Require(sceVoiceChatAbortRequest(0) == InvalidArgument, "request 0 accepted by abort");
    Require(sceVoiceChatDeleteRequest(1) == RequestNotFound, "unknown request deleted");
    Require(sceVoiceChatAbortRequest(-1) == RequestNotFound, "unknown request aborted");
}

void CheckOfflineQueries() {
    Require(sceVoiceChatGetMicState(nullptr) == SignedOut, "get mic state did not return signed out");
    Require(sceVoiceChatGetUserVoiceVolumeGain(nullptr, nullptr) == SignedOut, "get volume gain did not return signed out");
    Require(sceVoiceChatSetUserVoiceVolumeGain(nullptr, 50) == SignedOut, "set volume gain did not return signed out");
    Require(sceVoiceChatGetChannelMemberActiveChannelMatchingState(nullptr, nullptr) == SignedOut, "matching state did not return signed out");
    Require(sceVoiceChatGetChannelMemberVoiceConnectionState(nullptr, nullptr) == SignedOut, "voice connection state did not return signed out");
    Require(sceVoiceChatGetChatChannelMemberInfoList(nullptr, nullptr) == SignedOut, "channel member list did not return signed out");
    Require(sceVoiceChatGetChatGroupMemberInfoList(nullptr, nullptr) == SignedOut, "group member list did not return signed out");
    Require(sceVoiceChatGetActiveChannel(nullptr) == SignedOut, "get active channel did not return signed out");
    Require(sceVoiceChatCreateRequest(nullptr, nullptr) == SignedOut, "create request did not return signed out");
    Require(sceVoiceChatRequestRegisterSession(1, nullptr, nullptr) == SignedOut, "register session did not return signed out");
    Require(sceVoiceChatRequestUnregisterSession(1, nullptr, nullptr) == SignedOut, "unregister session did not return signed out");
    Require(sceVoiceChatRequestCreateGameSessionVoiceChatChannel(1, nullptr, nullptr) == SignedOut, "create game session did not return signed out");
    Require(sceVoiceChatRequestDeleteGameSessionVoiceChatChannel(1, nullptr, nullptr) == SignedOut, "delete game session did not return signed out");
    Require(sceVoiceChatRequestJoinGameSessionVoiceChatChannel(1, nullptr, nullptr) == SignedOut, "join game session did not return signed out");
    Require(sceVoiceChatRequestLeaveGameSessionVoiceChatChannel(1, nullptr, nullptr) == SignedOut, "leave game session did not return signed out");
    Require(sceVoiceChatRequestCreatePlayerSessionVoiceChatChannel(1, nullptr, nullptr) == SignedOut, "create player session did not return signed out");
    Require(sceVoiceChatRequestDeletePlayerSessionVoiceChatChannel(1, nullptr, nullptr) == SignedOut, "delete player session did not return signed out");
    Require(sceVoiceChatRequestJoinPlayerSessionVoiceChatChannel(1, nullptr, nullptr) == SignedOut, "join player session did not return signed out");
    Require(sceVoiceChatRequestLeavePlayerSessionVoiceChatChannel(1, nullptr, nullptr) == SignedOut, "leave player session did not return signed out");
    Require(sceVoiceChatRequestCreateVoiceChatGroup(1, nullptr, nullptr) == SignedOut, "create voice chat group did not return signed out");
    Require(sceVoiceChatRequestJoinVoiceChatGroup(1, nullptr, nullptr) == SignedOut, "join voice chat group did not return signed out");
    Require(sceVoiceChatRequestLeaveVoiceChatGroup(1, nullptr, nullptr) == SignedOut, "leave voice chat group did not return signed out");
    Require(sceVoiceChatRequestDeleteVoiceChatGroup(1, nullptr, nullptr) == SignedOut, "delete voice chat group did not return signed out");
    Require(sceVoiceChatRequest0(1, nullptr, nullptr) == SignedOut, "request 0 did not return signed out");
    Require(sceVoiceChatRequest1(1, nullptr, nullptr) == SignedOut, "request 1 did not return signed out");
    Require(sceVoiceChatRequestAction(1, nullptr, nullptr) == SignedOut, "request action did not return signed out");
    Require(sceVoiceChatRequestUpdateGameSessionVoiceChatChannelName(1, nullptr, nullptr) == SignedOut, "update game session name did not return signed out");
    Require(sceVoiceChatRequestUpdatePlayerSessionVoiceChatChannelName(1, nullptr, nullptr) == SignedOut, "update player session name did not return signed out");
    Require(sceVoiceChatRequestSetMemberVolume(1, nullptr, nullptr) == SignedOut, "set member volume did not return signed out");
    Require(sceVoiceChatRequestAcsTts(1, nullptr, nullptr) == SignedOut, "tts request did not return signed out");
}

void CheckMode2() {
    SetSdkVersion(FirstSdkWithMode2);
    Param param;
    param.micEventMode = 1;
    Require(sceVoiceChatInitialize(&param) == 0, "mic event mode 1 refused from SDK 10.00");
    void* handler = reinterpret_cast<void*>(&MicEvent);
    Require(sceVoiceChatRegisterMicEventHandler(FirstUser, handler, nullptr) == MicEventMode, "mic handler accepted in mode 1");
    Require(sceVoiceChatUnregisterMicEventHandler(FirstUser) == MicEventMode, "mic unregister accepted in mode 1");
    Require(sceVoiceChatRegisterMicEventHandler2(FirstUser - 1, handler, nullptr) == InvalidArgument, "invalid user accepted by register 2");
    Require(sceVoiceChatRegisterMicEventHandler2(FirstUser, nullptr, nullptr) == InvalidArgument, "null handler accepted by register 2");
    Require(sceVoiceChatRegisterMicEventHandler2(FirstUser, handler, &marker) == 0, "register mic event handler 2 failed");
    Require(sceVoiceChatRegisterMicEventHandler2(FirstUser, handler, nullptr) == HandlerAlreadyRegistered, "user registered twice in mode 1");
    Require(sceVoiceChatUnregisterMicEventHandler2(FirstUser) == 0, "unregister mic event handler 2 failed");
    Require(sceVoiceChatUnregisterMicEventHandler2(FirstUser) == HandlerNotRegistered, "user unregistered twice in mode 1");
    Require(sceVoiceChatRegisterMicEventHandler2(FirstUser + 3, handler, nullptr) == 0, "register mic event handler 2 failed");
    Require(sceVoiceChatTerminate() == 0, "termination failed");

    param.micEventMode = 0;
    Require(sceVoiceChatInitialize(&param) == 0, "mic event mode 0 refused from SDK 10.00");
    Require(sceVoiceChatUnregisterMicEventHandler(FirstUser + 1) == HandlerNotRegistered, "a mic handler outlived termination");
    Require(sceVoiceChatTerminate() == 0, "termination failed");
}

}  // namespace

int main() {
    const std::uint64_t size = process.size();
    const std::uint32_t magic = 0x4942524f;
    std::memcpy(process.data(), &size, sizeof(size));
    std::memcpy(process.data() + 8, &magic, sizeof(magic));
    Require(ProcessParametersFixture::Install(process.data(), process.size()), "process parameters were not installed");
    CheckBeforeInitialize();
    CheckInitializeParam();
    CheckMode0();
    CheckOfflineQueries();
    Require(sceVoiceChatTerminate() == 0, "termination failed");
    Require(sceVoiceChatTerminate() == NotInitialized, "second termination accepted");
    Require(sceVoiceChatProcessEvent() == NotInitialized, "events processed after termination");
    CheckMode2();
    std::puts("VoiceChat tests passed");
    return 0;
}
