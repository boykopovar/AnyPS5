#include "prx/libSceMusicFrameworkInterface/libSceMusicFrameworkInterface.hpp"
#include "prx/libSceMediaFrameworkInterface/include/InventoryExports.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace {

void Require(bool value) {
    if (!value) std::abort();
}

constexpr int invalidArgument = static_cast<int>(0x81797001u);
constexpr int unknownHandle = static_cast<int>(0x81797003u);
constexpr int mediaNotInitialized = static_cast<int>(0x8179700Au);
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

    Require(sceMusicFwFinalize() == 0);
    Require(sceMusicFwRemoveSrc(badHandle) == mediaNotInitialized);
    Require(sceMusicFwAbortMessage(badHandle) == mediaNotInitialized);
    Require(sceMusicFwUnregisterNotifyMessage(badHandle) == mediaNotInitialized);
    Require(sceMusicFwGetVolume2(out) == mediaNotInitialized);

    std::uint64_t mediaParam = 0;
    Require(sceMediaFwInitialize(&mediaParam) == 0);
    std::int32_t newHandle = 0;
    Require(sceMusicFwAddSrc(out, out, &newHandle) == 0);
    Require(newHandle != 0);
    double volume = 0.0;
    Require(sceMusicFwGetVolume(newHandle, &volume) == 0);
    Require(volume == 1.0);
    Require(sceMusicFwSetVolume(newHandle, 0.25) == 0);
    Require(sceMusicFwGetVolume(newHandle, &volume) == 0);
    Require(volume == 0.25);
    std::int32_t loop = -1;
    Require(sceMusicFwSetLoop(newHandle, 3) == 0);
    Require(sceMusicFwGetLoop(newHandle, &loop) == 0);
    Require(loop == 3);
    std::int32_t mutedRaw = 0;
    Require(sceMusicFwSetMuted(newHandle, true) == 0);
    Require(sceMusicFwGetMuted(newHandle, &mutedRaw) == 0);
    Require(mutedRaw != 0);
    std::int32_t shuffleRaw = -1;
    Require(sceMusicFwSetShuffle(newHandle, true) == 0);
    Require(sceMusicFwGetShuffle(newHandle, &shuffleRaw) == 0);
    Require(shuffleRaw != 0);
    double currentTime = -1.0;
    Require(sceMusicFwSetCurrentTime(newHandle, 12.5) == 0);
    Require(sceMusicFwGetCurrentTime(newHandle, &currentTime) == 0);
    Require(currentTime == 12.5);
    std::int32_t playing = -1;
    std::int32_t paused = -1;
    std::int32_t stopped = -1;
    std::int32_t ended = -1;
    std::int32_t seeking = -1;
    Require(sceMusicFwLoad(newHandle) == 0);
    Require(sceMusicFwPlay(newHandle) == 0);
    Require(sceMusicFwIsPlaying(newHandle, &playing) == 0);
    Require(playing == 1);
    Require(sceMusicFwIsPaused(newHandle, &paused) == 0);
    Require(paused == 0);
    Require(sceMusicFwIsStopped(newHandle, &stopped) == 0);
    Require(stopped == 0);
    Require(sceMusicFwPause(newHandle) == 0);
    Require(sceMusicFwIsPlaying(newHandle, &playing) == 0);
    Require(playing == 0);
    Require(sceMusicFwIsPaused(newHandle, &paused) == 0);
    Require(paused == 1);
    Require(sceMusicFwStop(newHandle) == 0);
    Require(sceMusicFwIsStopped(newHandle, &stopped) == 0);
    Require(stopped == 1);
    Require(sceMusicFwIsEnded(newHandle, &ended) == 0);
    Require(ended == 0);
    Require(sceMusicFwIsSeeking(newHandle, &seeking) == 0);
    Require(seeking == 0);
    Require(sceMusicFwRemoveSrc(newHandle) == 0);
    Require(sceMusicFwGetVolume(newHandle, &volume) == unknownHandle);
    Require(sceMusicFwInitialize() == 0);
    return 0;
}
