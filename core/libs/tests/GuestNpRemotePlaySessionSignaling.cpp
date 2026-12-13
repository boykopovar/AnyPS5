#include "prx/libSceNpRemotePlaySessionSignaling/libSceNpRemotePlaySessionSignaling.hpp"
#include "prx/libSceNpSessionSignaling/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

constexpr int InvalidArgument = static_cast<int>(0x80553303u);
constexpr int Unavailable = static_cast<int>(0x80552D06u);
constexpr int NotInitialized = static_cast<int>(0x80553301u);
constexpr int AlreadyInitialized = static_cast<int>(0x80553302u);
constexpr int ContextNotFound = static_cast<int>(0x80553308u);
constexpr std::uint32_t Stale = 0x5A5A5A5Au;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "NpRemotePlaySessionSignaling: %s\n", message);
    std::abort();
}

void ClobberErrno(std::uintptr_t, std::size_t) {
    errno = 99;
}

void CheckCustomPropertyErrno() {
    SessionSignalingContextParam1 contextParam{};
    contextParam.userId = 7;
    std::uint32_t contextId = 0;
    Require(sceNpSessionSignalingCreateContext(&contextParam, &contextId) == 0, "CreateContext");

    errno = 71;
    Require(sceNpRemotePlaySessionSignalingSetCustomProperty(contextId, reinterpret_cast<const std::uint32_t*>(0x10), nullptr) == InvalidArgument,
        "SetCustomProperty: unmapped property");
    Require(errno == 71, "SetCustomProperty: unmapped property preserves errno");

    const std::uint32_t desired = 0x12345678u;
    errno = 71;
    Require(sceNpRemotePlaySessionSignalingSetCustomProperty(contextId, &desired, reinterpret_cast<std::uint32_t*>(0x10)) == InvalidArgument,
        "SetCustomProperty: unmapped previous");
    Require(errno == 71, "SetCustomProperty: unmapped previous preserves errno");

    std::uint32_t previous = Stale;
    errno = 71;
    Require(sceNpRemotePlaySessionSignalingSetCustomProperty(contextId, &desired, &previous) == 0,
        "SetCustomProperty: valid");
    Require(errno == 71, "SetCustomProperty: valid preserves errno");
    Require(previous == 0, "SetCustomProperty: initial previous value");

    std::uint32_t current = Stale;
    errno = 71;
    Require(sceNpRemotePlaySessionSignalingGetCustomProperty(contextId, &current) == 0,
        "GetCustomProperty: valid");
    Require(errno == 71, "GetCustomProperty: valid preserves errno");
    Require(current == desired, "GetCustomProperty: round-trip value");

    errno = 71;
    Require(sceNpRemotePlaySessionSignalingGetCustomProperty(contextId, reinterpret_cast<std::uint32_t*>(0x10)) == InvalidArgument,
        "GetCustomProperty: unmapped property");
    Require(errno == 71, "GetCustomProperty: unmapped property preserves errno");

    Require(sceNpRemotePlaySessionSignalingLeaveSession(contextId) == 0, "LeaveSession: destroy context");
}

void CheckBeforeInitialize() {
    Require(sceNpRemotePlaySessionSignalingTerminate() == NotInitialized, "Terminate before Initialize");
    Require(sceNpRemotePlaySessionSignalingGetMemoryInfo(nullptr) == InvalidArgument, "GetMemoryInfo: null output");
    SessionSignalingMemoryInfo memory{Stale, Stale, Stale};
    Require(sceNpRemotePlaySessionSignalingGetMemoryInfo(&memory) == NotInitialized, "GetMemoryInfo before Initialize");
    Require(memory.poolSize == Stale && memory.usedSize == Stale && memory.peakUsedSize == Stale,
        "GetMemoryInfo: a failed call writes nothing");
    Require(sceNpRemotePlaySessionSignalingGetLocalNetInfo(1, nullptr) == InvalidArgument, "GetLocalNetInfo: null output");
    std::int32_t status = static_cast<std::int32_t>(Stale);
    Require(sceNpRemotePlaySessionSignalingGetConnectionStatus(1, 2, nullptr, nullptr, nullptr) == InvalidArgument,
        "GetConnectionStatus: null status");
    Require(sceNpRemotePlaySessionSignalingGetConnectionStatus(1, 2, &status, nullptr, nullptr) == NotInitialized,
        "GetConnectionStatus before Initialize");
    Require(status == static_cast<std::int32_t>(Stale), "GetConnectionStatus: a failed call writes nothing");
    Require(sceNpRemotePlaySessionSignalingInitialize(nullptr) == InvalidArgument, "Initialize: null parameter");
    errno = 71;
    Require(sceNpRemotePlaySessionSignalingInitialize(reinterpret_cast<const SessionSignalingInitParam*>(0x10)) == InvalidArgument,
        "Initialize: unmapped parameter");
    Require(errno == 71, "Initialize: preserves errno");

    std::uint32_t group = Stale;
    std::uint32_t connection = Stale;
    Require(sceNpRemotePlaySessionSignalingCreateJoinSession("session", &group, &connection) == NotInitialized,
        "CreateJoinSession before Initialize");
    const std::uint8_t mode = 1;
    Require(sceNpRemotePlaySessionSignalingJoinSession("session", &mode, &group, &connection) == NotInitialized,
        "JoinSession before Initialize");
    Require(group == Stale && connection == Stale, "CreateJoinSession and JoinSession: a failed call writes nothing");
    Require(sceNpRemotePlaySessionSignalingManualUdpCreateJoinSession(nullptr, nullptr, nullptr) == NotInitialized, "ManualUdpCreateJoinSession before Initialize");
    Require(sceNpRemotePlaySessionSignalingManualUdpJoinSession(nullptr, nullptr, nullptr, nullptr) == NotInitialized, "ManualUdpJoinSession before Initialize");
    Require(sceNpRemotePlaySessionSignalingEstablishConnection(1, 0) == NotInitialized, "EstablishConnection before Initialize");
    Require(sceNpRemotePlaySessionSignalingAbortConnection(1) == NotInitialized, "AbortConnection before Initialize");
}

void CheckInitialized() {
    SessionSignalingInitParam param{};
    param.userId = 7;
    param.poolSize = 0x40000;
    param.affinityMask = 1;
    param.threadPriority = 700;
    param.stackSize = 0x4000;
    Require(sceNpRemotePlaySessionSignalingInitialize(&param) == 0, "Initialize");
    Require(sceNpRemotePlaySessionSignalingInitialize(&param) == AlreadyInitialized, "Initialize twice");
    Require(sceNpSessionSignalingInitialize(&param) == AlreadyInitialized, "the session signaling library is initialized");

    SessionSignalingMemoryInfo memory{Stale, Stale, Stale};
    errno = 71;
    Require(sceNpRemotePlaySessionSignalingGetMemoryInfo(reinterpret_cast<SessionSignalingMemoryInfo*>(0x10)) == InvalidArgument,
        "GetMemoryInfo: unmapped pointer");
    Require(errno == 71, "GetMemoryInfo: preserves errno");
    Require(sceNpRemotePlaySessionSignalingGetMemoryInfo(&memory) == 0, "GetMemoryInfo");
    Require(memory.poolSize == 0x40000 && memory.usedSize == 0 && memory.peakUsedSize == 0, "GetMemoryInfo: values");

    NpRemotePlaySessionSignalingLocalNetInfo net{Stale, Stale, Stale};
    Require(sceNpRemotePlaySessionSignalingGetLocalNetInfo(1, &net) == Unavailable, "GetLocalNetInfo: library result");
    Require(net.localAddress == Stale && net.mappedAddress == Stale && net.mappedPort == Stale,
        "GetLocalNetInfo: a failed call writes nothing");
    errno = 71;
    Require(sceNpRemotePlaySessionSignalingGetLocalNetInfo(1, reinterpret_cast<NpRemotePlaySessionSignalingLocalNetInfo*>(0x10)) == Unavailable,
        "GetLocalNetInfo: unmapped pointer");
    Require(errno == 71, "GetLocalNetInfo: preserves errno");

    std::int32_t status = static_cast<std::int32_t>(Stale);
    Require(sceNpRemotePlaySessionSignalingGetConnectionStatus(999, 2, &status, nullptr, nullptr) == ContextNotFound,
        "GetConnectionStatus: unknown context");
    Require(status == static_cast<std::int32_t>(Stale), "GetConnectionStatus: a failed call writes nothing");
    errno = 71;
    Require(sceNpRemotePlaySessionSignalingGetConnectionStatus(999, 2, reinterpret_cast<std::int32_t*>(0x10), nullptr, nullptr) == ContextNotFound,
        "GetConnectionStatus: unmapped pointer");
    Require(errno == 71, "GetConnectionStatus: preserves errno");

    std::uint32_t property = Stale;
    Require(sceNpRemotePlaySessionSignalingGetCustomProperty(999, &property) == ContextNotFound, "GetCustomProperty");
    Require(property == Stale, "GetCustomProperty: a failed call writes nothing");
    Require(sceNpRemotePlaySessionSignalingSetCustomProperty(999, nullptr, nullptr) == InvalidArgument, "SetCustomProperty");
    Require(sceNpRemotePlaySessionSignalingLeaveSession(999) == ContextNotFound, "LeaveSession");
    CheckCustomPropertyErrno();
    const unsigned char manualParam[16] = {};
    std::uint32_t manualId = Stale;
    Require(sceNpRemotePlaySessionSignalingManualUdpCreateJoinSession(nullptr, &manualId, nullptr) == InvalidArgument, "ManualUdpCreateJoinSession: null parameter");
    Require(sceNpRemotePlaySessionSignalingManualUdpJoinSession(manualParam, "", &manualId, nullptr) == InvalidArgument, "ManualUdpJoinSession: empty name");
    errno = 71;
    Require(sceNpRemotePlaySessionSignalingManualUdpJoinSession(manualParam, reinterpret_cast<const char*>(0x10), &manualId, nullptr) == InvalidArgument,
        "ManualUdpJoinSession: unmapped name");
    Require(errno == 71, "ManualUdpJoinSession: preserves errno");
    Require(manualId == Stale, "ManualUdp: a failed call writes nothing");
    Require(sceNpRemotePlaySessionSignalingEstablishConnection(999, 0) == ContextNotFound, "EstablishConnection: unknown context");
    Require(sceNpRemotePlaySessionSignalingAbortConnection(999) == ContextNotFound, "AbortConnection: unknown context");

    std::uint32_t group = Stale;
    std::uint32_t connection = Stale;
    Require(sceNpRemotePlaySessionSignalingCreateJoinSession(nullptr, &group, &connection) == InvalidArgument,
        "CreateJoinSession: null session id");
    Require(sceNpRemotePlaySessionSignalingCreateJoinSession("session", nullptr, &connection) == InvalidArgument,
        "CreateJoinSession: null group");
    Require(sceNpRemotePlaySessionSignalingCreateJoinSession("session", &group, &connection) == Unavailable,
        "CreateJoinSession: no service");
    Require(group == Stale && connection == Stale, "CreateJoinSession: a failed call writes nothing");

    std::uint8_t mode = 1;
    Require(sceNpRemotePlaySessionSignalingJoinSession(nullptr, &mode, &group, &connection) == InvalidArgument,
        "JoinSession: null session id");
    Require(sceNpRemotePlaySessionSignalingJoinSession("session", nullptr, &group, &connection) == InvalidArgument,
        "JoinSession: null parameter");
    Require(sceNpRemotePlaySessionSignalingJoinSession("session", &mode, nullptr, &connection) == InvalidArgument,
        "JoinSession: null group");
    mode = 0;
    Require(sceNpRemotePlaySessionSignalingJoinSession("session", &mode, &group, &connection) == InvalidArgument,
        "JoinSession: zero mode");
    errno = 71;
    Require(sceNpRemotePlaySessionSignalingJoinSession("session", reinterpret_cast<const void*>(0x10), &group, &connection) == InvalidArgument,
        "JoinSession: unmapped parameter");
    Require(errno == 71, "JoinSession: preserves errno");
    mode = 1;
    Require(sceNpRemotePlaySessionSignalingJoinSession("session", &mode, &group, &connection) == Unavailable,
        "JoinSession: no service");
    Require(group == Stale && connection == Stale, "JoinSession: a failed call writes nothing");

    Require(sceNpRemotePlaySessionSignalingTerminate() == 0, "Terminate");
    Require(sceNpRemotePlaySessionSignalingTerminate() == NotInitialized, "Terminate twice");
    Require(sceNpSessionSignalingGetMemoryInfo(&memory) == NotInitialized, "the session signaling library is terminated");
}

void CheckInitializeWithReadHook() {
    SessionSignalingInitParam param{};
    param.userId = 7;
    param.poolSize = 0x40000;
    param.affinityMask = 1;
    param.threadPriority = 700;
    param.stackSize = 0x4000;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
    errno = 71;
    Require(sceNpRemotePlaySessionSignalingInitialize(&param) == 0, "Initialize with read hook");
    Require(errno == 71, "Initialize with read hook: preserves errno");
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    Require(sceNpRemotePlaySessionSignalingTerminate() == 0, "Terminate after read hook");
}

}

int main() {
    CheckBeforeInitialize();
    CheckInitialized();
    CheckInitializeWithReadHook();
    std::puts("NpRemotePlaySessionSignaling tests passed");
    return 0;
}
