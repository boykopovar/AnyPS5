#include "prx/libSceMusicFrameworkInterface/libSceMusicFrameworkInterface.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace {

void Require(bool value) {
    if (!value) std::abort();
}

using FinalizeFunc = decltype(&sceMusicFwFinalize);
using HandleFunc = decltype(&sceMusicFwRemoveSrc);
using OutputFunc = decltype(&sceMusicFwGetVolume2);

void RequireForwarded(const char* mediaFunction, const std::string& message) {
    Require(message.find(mediaFunction) != std::string::npos);
}

void RequireMediaThrow(const char* mediaFunction, FinalizeFunc func) {
    try {
        func();
    } catch (const std::runtime_error& error) {
        RequireForwarded(mediaFunction, error.what());
        return;
    }
    std::abort();
}

void RequireMediaThrow(const char* mediaFunction, HandleFunc func, std::int32_t handle) {
    try {
        func(handle);
    } catch (const std::runtime_error& error) {
        RequireForwarded(mediaFunction, error.what());
        return;
    }
    std::abort();
}

void RequireMediaThrow(const char* mediaFunction, OutputFunc func, void* output) {
    try {
        func(output);
    } catch (const std::runtime_error& error) {
        RequireForwarded(mediaFunction, error.what());
        return;
    }
    std::abort();
}

constexpr int invalidArgument = static_cast<int>(0x81797001u);
constexpr int unknownHandle = static_cast<int>(0x81797003u);
constexpr std::int32_t badHandle = 0x12345678;

} // namespace

int main() {
    Require(sceMusicFwInitialize() == 0);
    std::uint64_t initParam[3] = {0x18, 0x3f, 0x2bc};
    Require(sceMusicFwInitialize2(initParam) == 0);
    Require(sceMusicFwInitialize2(nullptr) == invalidArgument);

    std::uint64_t sink[8] = {};
    void* out = sink;
    std::int32_t intOut = 0;
    using Getter = decltype(&sceMusicFwGetVolume);
    const std::array<Getter, 11> getters{
        sceMusicFwGetCurrentTime, sceMusicFwGetMuted, sceMusicFwGetVolume,
        sceMusicFwIsEnded, sceMusicFwIsPlaying, sceMusicFwIsStopped, sceMusicFwGetCapability, sceMusicFwGetDuration,
        sceMusicFwGetShuffle, sceMusicFwIsPaused, sceMusicFwIsSeeking};
    for (const Getter getter : getters) {
        for (const std::int32_t handle : std::array<std::int32_t, 4>{0, 1, -1, 0x7fffffff})
            Require(getter(handle, nullptr) == invalidArgument);
        Require(getter(badHandle, out) == unknownHandle);
    }
    using IntGetter = decltype(&sceMusicFwGetLoop);
    const std::array<IntGetter, 2> intGetters{sceMusicFwGetLoop, sceMusicFwGetNetworkState};
    for (const IntGetter getter : intGetters) {
        for (const std::int32_t handle : std::array<std::int32_t, 4>{0, 1, -1, 0x7fffffff})
            Require(getter(handle, nullptr) == invalidArgument);
        Require(getter(badHandle, &intOut) == unknownHandle);
    }
    Require(sceMusicFwGetVolume2(nullptr) == invalidArgument);
    Require(libSceMusicFrameworkInterfaceUnknown_X9GN6gWabWM_nid_no_patch(badHandle, nullptr) == invalidArgument);

    using HandleOnly = decltype(&sceMusicFwLoad);
    const std::array<HandleOnly, 6> handleOnly{
        sceMusicFwLoad, sceMusicFwPlay, sceMusicFwPause, sceMusicFwStop, sceMusicFwSkipNext, sceMusicFwSkipPrevious};
    for (const HandleOnly func : handleOnly)
        Require(func(badHandle) == unknownHandle);

    Require(sceMusicFwSetCurrentTime(badHandle, 0.0) == unknownHandle);
    Require(sceMusicFwSetVolume(badHandle, 0.0) == unknownHandle);
    Require(sceMusicFwSetLoop(badHandle, 0) == unknownHandle);
    Require(sceMusicFwSetShuffle(badHandle, false) == unknownHandle);
    Require(sceMusicFwSetMuted(badHandle, false) == unknownHandle);

    Require(sceMusicFwAddSrc(nullptr, out, out) == invalidArgument);
    Require(sceMusicFwAddSrc(out, nullptr, out) == invalidArgument);
    Require(sceMusicFwAddSrc(out, out, nullptr) == invalidArgument);

    Require(sceMusicFwRegisterNotifyMessage(nullptr, out, out) == invalidArgument);
    Require(sceMusicFwRegisterNotifyMessage(out, out, nullptr) == invalidArgument);

    Require(sceMusicFwSendMessageSynchronously(badHandle, 0, nullptr, 0, 0, out, out) == invalidArgument);
    Require(sceMusicFwSendMessageSynchronously(badHandle, 0, out, 0, 0, nullptr, out) == invalidArgument);
    Require(sceMusicFwSendMessageSynchronously(badHandle, 0, out, 0, 0, out, nullptr) == invalidArgument);
    Require(sceMusicFwSendMessageSynchronously(badHandle, 0, out, 0x40001, 0, out, out) == invalidArgument);
    Require(sceMusicFwSendMessageSynchronously(badHandle, 0, out, 0, 0x40001, out, out) == invalidArgument);
    Require(sceMusicFwSendMessageSynchronously(badHandle, 0, out, 0x40000, 0x40000, out, out) == unknownHandle);
    Require(sceMusicFwSendMessageAsynchronously(badHandle, 0, nullptr, 0, 0, out, out) == invalidArgument);
    Require(sceMusicFwSendMessageAsynchronously(badHandle, 0, out, 0, 0, out, nullptr) == invalidArgument);
    Require(sceMusicFwSendMessageAsynchronously(badHandle, 0, out, 0x40001, 0, out, out) == invalidArgument);
    Require(sceMusicFwSendMessageAsynchronously(badHandle, 0, out, 0, 0, out, out) == unknownHandle);

    RequireMediaThrow("sceMediaFwFinalize", sceMusicFwFinalize);
    RequireMediaThrow("sceMediaFwRemoveSrc", sceMusicFwRemoveSrc, badHandle);
    RequireMediaThrow("sceMediaFwAbortMessage", sceMusicFwAbortMessage, badHandle);
    RequireMediaThrow("sceMediaFwUnregisterNotifyMessage", sceMusicFwUnregisterNotifyMessage, badHandle);
    RequireMediaThrow("sceMediaFwGetAllVolume", sceMusicFwGetVolume2, out);
    Require(sceMusicFwInitialize() == 0);
    return 0;
}
