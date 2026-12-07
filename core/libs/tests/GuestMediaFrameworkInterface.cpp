#include "prx/libSceMediaFrameworkInterface/libSceMediaFrameworkInterface.hpp"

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

constexpr int invalidArgument = static_cast<int>(0x81790001u);
constexpr int notInitialized = static_cast<int>(0x8179000Du);

void RequireBackendThrow(const char* mediaFunction, const std::string& message) {
    Require(message.find(mediaFunction) != std::string::npos);
}

} // namespace

int main() {
    Require(sceMediaFwInitialize(nullptr) == invalidArgument);

    std::uint64_t sink[8] = {};
    void* out = sink;
    using Getter = decltype(&sceMediaFwGetVolume);
    const std::array<Getter, 15> getters{
        sceMediaFwGetAllVolume, sceMediaFwGetCapability, sceMediaFwGetCurrentTime, sceMediaFwGetDuration,
        sceMediaFwGetLoop, sceMediaFwGetMediaListEntryInfo, sceMediaFwGetMuted, sceMediaFwGetNetworkState,
        sceMediaFwGetShuffle, sceMediaFwGetVolume, sceMediaFwIsEnded, sceMediaFwIsPaused, sceMediaFwIsPlaying,
        sceMediaFwIsSeeking, sceMediaFwIsStopped};
    for (const Getter getter : getters)
        Require(getter(0, nullptr) == invalidArgument);
    Require(sceMediaFwAddSrc(nullptr, out, out) == invalidArgument);
    Require(sceMediaFwAddSrc(out, out, nullptr) == invalidArgument);
    Require(sceMediaFwSendMessageSynchronously(0, out, out, nullptr, out, out, out, out) == invalidArgument);
    Require(sceMediaFwSendMessageSynchronously(0, out, out, out, out, out, nullptr, out) == invalidArgument);
    Require(sceMediaFwSendMessageSynchronously(0, out, out, out, out, out, out, nullptr) == invalidArgument);
    Require(sceMediaFwSendMessageAsynchronously(0, out, out, nullptr, out, out, out, out) == invalidArgument);
    Require(sceMediaFwSendMessageAsynchronously(0, out, out, out, out, out, out, nullptr) == invalidArgument);
    Require(sceMediaFwRegisterNotifyMessage(out, out, out, nullptr, out) == invalidArgument);
    Require(sceMediaFwRegisterNotifyMessage(out, out, out, out, nullptr) == invalidArgument);

    for (const Getter getter : getters)
        Require(getter(0, out) == notInitialized);
    Require(sceMediaFwLoad(0) == notInitialized);
    Require(sceMediaFwRemoveSrc(0) == notInitialized);
    Require(sceMediaFwAbortMessage(0) == notInitialized);
    Require(sceMediaFwUnregisterNotifyMessage(0) == notInitialized);
    Require(sceMediaFwAddSrc(out, out, out) == notInitialized);

    std::uint64_t initParam = 0;
    Require(libSceMediaFrameworkInterfaceUnknown_S8_plus_GY2JSXnA_nid_no_patch(nullptr, false) == invalidArgument);
    Require(libSceMediaFrameworkInterfaceUnknown_S8_plus_GY2JSXnA_nid_no_patch(&initParam, true) == invalidArgument);
    Require(sceMediaFwAddSrc(out, out, out) == notInitialized);
    Require(libSceMediaFrameworkInterfaceUnknown_S8_plus_GY2JSXnA_nid_no_patch(&initParam, false) == 0);
    Require(sceMediaFwFinalize() == 0);
    Require(sceMediaFwAddSrc(out, out, out) == notInitialized);
    Require(sceMediaFwInitialize(&initParam) == 0);

    std::int32_t newHandle = 0;
    Require(sceMediaFwAddSrc(out, out, &newHandle) == 0);
    Require(newHandle != 0);
    double volume = 0.0;
    Require(sceMediaFwGetVolume(newHandle, &volume) == 0);
    Require(volume == 1.0);
    Require(sceMediaFwSetVolume(newHandle, 0.5) == 0);
    Require(sceMediaFwGetVolume(newHandle, &volume) == 0);
    Require(volume == 0.5);
    std::int32_t loop = -1;
    Require(sceMediaFwSetLoop(newHandle, 2) == 0);
    Require(sceMediaFwGetLoop(newHandle, &loop) == 0);
    Require(loop == 2);
    std::int32_t muted = -1;
    Require(sceMediaFwSetMuted(newHandle, 1) == 0);
    Require(sceMediaFwGetMuted(newHandle, &muted) == 0);
    Require(muted == 1);
    std::int32_t shuffle = -1;
    Require(sceMediaFwSetShuffle(newHandle, 1) == 0);
    Require(sceMediaFwGetShuffle(newHandle, &shuffle) == 0);
    Require(shuffle == 1);
    double currentTime = -1.0;
    Require(sceMediaFwSetCurrentTime(newHandle, 7.5) == 0);
    Require(sceMediaFwGetCurrentTime(newHandle, &currentTime) == 0);
    Require(currentTime == 7.5);
    Require(sceMediaFwGetAllVolume(0x200, &volume) == 0);
    Require(volume == 1.0);
    Require(sceMediaFwSetAllVolume(0x200, 0.3) == 0);
    Require(sceMediaFwGetAllVolume(0x200, &volume) == 0);
    Require(volume == 0.3);
    Require(sceMediaFwRemoveSrc(newHandle) == 0);

    std::int32_t playing = -1;
    std::int32_t paused = -1;
    std::int32_t stopped = -1;
    std::int32_t ended = -1;
    std::int32_t seeking = -1;
    Require(sceMediaFwAddSrc(out, out, &newHandle) == 0);
    Require(sceMediaFwLoad(newHandle) == 0);
    Require(sceMediaFwPlay(newHandle) == 0);
    Require(sceMediaFwIsPlaying(newHandle, &playing) == 0);
    Require(playing == 1);
    Require(sceMediaFwIsPaused(newHandle, &paused) == 0);
    Require(paused == 0);
    Require(sceMediaFwIsStopped(newHandle, &stopped) == 0);
    Require(stopped == 0);
    Require(sceMediaFwPause(newHandle) == 0);
    Require(sceMediaFwIsPlaying(newHandle, &playing) == 0);
    Require(playing == 0);
    Require(sceMediaFwIsPaused(newHandle, &paused) == 0);
    Require(paused == 1);
    Require(sceMediaFwStop(newHandle) == 0);
    Require(sceMediaFwIsStopped(newHandle, &stopped) == 0);
    Require(stopped == 1);
    Require(sceMediaFwIsEnded(newHandle, &ended) == 0);
    Require(ended == 0);
    Require(sceMediaFwIsSeeking(newHandle, &seeking) == 0);
    Require(seeking == 0);
    Require(sceMediaFwRemoveSrc(newHandle) == 0);

    try {
        sceMediaFwGetVolume(newHandle, &volume);
    } catch (const std::runtime_error& error) {
        RequireBackendThrow("sceMediaFwGetVolume", error.what());
        Require(sceMediaFwFinalize() == 0);
        Require(sceMediaFwGetVolume(newHandle, &volume) == notInitialized);
        return 0;
    }
    std::abort();
}
