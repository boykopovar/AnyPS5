#include "prx/libc/include/general/ExportMacros.hpp"
#include "prx/libSceMediaFrameworkInterface/include/InventoryExports.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

namespace {

constexpr int ErrorInvalidArgument = static_cast<int>(0x81790001u);
constexpr int ErrorNotInitialized = static_cast<int>(0x8179000Du);

struct SourceState {
    double volume = 1.0;
    std::int32_t muted = 0;
    std::int32_t loop = 0;
    std::int32_t shuffle = 0;
    double currentTime = 0.0;
    bool playing = false;
    bool paused = false;
};

std::mutex g_mutex;
bool g_initialized = false;
std::map<std::int32_t, SourceState> g_sources;
std::int32_t g_nextHandle = 1;
double g_allVolume = 1.0;

bool IsInitialized() {
    std::lock_guard lock(g_mutex);
    return g_initialized;
}

void SetInitialized(bool value) {
    std::lock_guard lock(g_mutex);
    g_initialized = value;
    if (!value) g_sources.clear();
}

} // namespace

extern "C" {

APS5_DUMMY_FUN

}

extern "C" {

int APS5_VABI sceMediaFwAbortMessage(std::int32_t) {
    if (!IsInitialized()) return ErrorNotInitialized;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwAddEsvmDecoder() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwAddSrc(const void* a1, const void*, const void* a3) {
    if (a1 == nullptr || a3 == nullptr) return ErrorInvalidArgument;
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    while (g_sources.count(g_nextHandle) != 0) ++g_nextHandle;
    const std::int32_t handle = g_nextHandle++;
    g_sources.emplace(handle, SourceState{});
    const int savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(const_cast<void*>(a3), &handle, sizeof(handle));
    errno = savedErrno;
    if (!written) {
        g_sources.erase(handle);
        return ErrorInvalidArgument;
    }
    return 0;
}

int APS5_VABI sceMediaFwAddSrcWithoutParam() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwAppendNotifyEventInfo() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwAudioTrackGetEnabled() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwAudioTrackGetId() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwAudioTrackGetKind() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwAudioTrackGetLabel() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwAudioTrackGetLanguage() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwAudioTrackListGetLength() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwAudioTrackListGetTrack() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwAudioTrackSetEnabled() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwCanPlayType() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwCancelThumbnail() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwChangeActiveStatus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwCreateEsvmCore() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwDeleteMediaKeySystemAccess() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwDestroyEsvmCore() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwFinalize() {
    std::lock_guard lock(g_mutex);
    g_initialized = false;
    g_sources.clear();
    return 0;
}

int APS5_VABI sceMediaFwFlushEsvmDecoder() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwForbidCopyrightProtectContents() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGenerateThumbnail() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetAllLoop() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetAllMuted() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetAllShuffle() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetAllSrcList() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetAllVolume(std::int32_t, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    const double volume = g_allVolume;
    const int savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(output, &volume, sizeof(volume));
    errno = savedErrno;
    if (!written) return ErrorInvalidArgument;
    return 0;
}

int APS5_VABI sceMediaFwGetAutoPlay() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetBackgroundStatus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetBufferedRanges() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetCanvasHandle() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetCanvasInfo() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetCapability(std::int32_t, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (!IsInitialized()) return ErrorNotInitialized;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetClosedCaption() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetCurrentTime(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    const auto found = g_sources.find(handle);
    if (found == g_sources.end()) NotImplemented_nid_no_patch(__func__);
    const double currentTime = found->second.currentTime;
    const int savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(output, &currentTime, sizeof(currentTime));
    errno = savedErrno;
    if (!written) return ErrorInvalidArgument;
    return 0;
}

int APS5_VABI sceMediaFwGetDisplaySize() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetDuration(std::int32_t, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (!IsInitialized()) return ErrorNotInitialized;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetLoop(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    const auto found = g_sources.find(handle);
    if (found == g_sources.end()) NotImplemented_nid_no_patch(__func__);
    const std::int32_t loop = found->second.loop;
    const int savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(output, &loop, sizeof(loop));
    errno = savedErrno;
    if (!written) return ErrorInvalidArgument;
    return 0;
}

int APS5_VABI sceMediaFwGetMediaKeys() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetMediaListEntryInfo(std::int32_t, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (!IsInitialized()) return ErrorNotInitialized;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetMuted(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    const auto found = g_sources.find(handle);
    if (found == g_sources.end()) NotImplemented_nid_no_patch(__func__);
    const std::int32_t muted = found->second.muted;
    const int savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(output, &muted, sizeof(muted));
    errno = savedErrno;
    if (!written) return ErrorInvalidArgument;
    return 0;
}

int APS5_VABI sceMediaFwGetNetworkState(std::int32_t, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (!IsInitialized()) return ErrorNotInitialized;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetPlaybackRange() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetPlaybackRate() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetPlayedRanges() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetReadyState() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetResolution() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetSeekableRanges() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetShuffle(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    const auto found = g_sources.find(handle);
    if (found == g_sources.end()) NotImplemented_nid_no_patch(__func__);
    const std::int32_t shuffle = found->second.shuffle;
    const int savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(output, &shuffle, sizeof(shuffle));
    errno = savedErrno;
    if (!written) return ErrorInvalidArgument;
    return 0;
}

int APS5_VABI sceMediaFwGetSrcId() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetStartDate() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetSupportedTypes() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetThumbnail() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetVideoOutStatus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwGetVolume(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    const auto found = g_sources.find(handle);
    if (found == g_sources.end()) NotImplemented_nid_no_patch(__func__);
    const double volume = found->second.volume;
    const int savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(output, &volume, sizeof(volume));
    errno = savedErrno;
    if (!written) return ErrorInvalidArgument;
    return 0;
}

int APS5_VABI sceMediaFwInitialize(const void* param) {
    if (param == nullptr) return ErrorInvalidArgument;
    SetInitialized(true);
    return 0;
}

int APS5_VABI sceMediaFwIsLiveStreaming() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwIsPaused(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    const auto found = g_sources.find(handle);
    if (found == g_sources.end()) NotImplemented_nid_no_patch(__func__);
    const std::int32_t paused = found->second.paused ? 1 : 0;
    const int savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(output, &paused, sizeof(paused));
    errno = savedErrno;
    if (!written) return ErrorInvalidArgument;
    return 0;
}

int APS5_VABI sceMediaFwIsPlaying(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    const auto found = g_sources.find(handle);
    if (found == g_sources.end()) NotImplemented_nid_no_patch(__func__);
    const std::int32_t playing = found->second.playing ? 1 : 0;
    const int savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(output, &playing, sizeof(playing));
    errno = savedErrno;
    if (!written) return ErrorInvalidArgument;
    return 0;
}

int APS5_VABI sceMediaFwLoad(std::int32_t handle) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    const auto found = g_sources.find(handle);
    if (found == g_sources.end()) NotImplemented_nid_no_patch(__func__);
    found->second.playing = false;
    found->second.paused = false;
    found->second.currentTime = 0.0;
    return 0;
}

int APS5_VABI sceMediaFwMediaKeySessionClose() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwMediaKeySessionGenerateRequest() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwMediaKeySessionGetSessionId() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwMediaKeySessionLoad() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwMediaKeySessionRemove() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwMediaKeySessionUpdate() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwMediaKeyStatusMapGetMap() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwMediaKeyStatusMapGet() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwMediaKeyStatusMapHas() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwMediaKeySystemAccessCreateMediaKeys() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwMediaKeySystemAccessDeleteMediaKeys() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwMediaKeySystemAccessGetConfiguration() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwMediaKeySystemAccessSetCdmStorageConfig() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwMediaKeysCreateSession() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwMediaKeysDeleteSession() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwMediaKeysSetServerCertificate() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwMediaSampleDelete() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwMediaSampleEnqueue() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwMediaSourceGetDuration() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwMediaSourceGetSourceBuffers() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwMediaSourceSetDuration() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwPause(std::int32_t handle) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    const auto found = g_sources.find(handle);
    if (found == g_sources.end()) NotImplemented_nid_no_patch(__func__);
    found->second.playing = false;
    found->second.paused = true;
    return 0;
}

int APS5_VABI sceMediaFwPlay(std::int32_t handle) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    const auto found = g_sources.find(handle);
    if (found == g_sources.end()) NotImplemented_nid_no_patch(__func__);
    found->second.playing = true;
    found->second.paused = false;
    return 0;
}

int APS5_VABI sceMediaFwRegisterNotifyMessage(const void*, const void*, const void*, const void* a4, const void* a5) {
    if (a4 == nullptr || a5 == nullptr) return ErrorInvalidArgument;
    if (!IsInitialized()) return ErrorNotInitialized;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwRemoveEsvmDecoder() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwRemoveSrc(std::int32_t handle) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    if (g_sources.erase(handle) == 0) NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceMediaFwRequestMediaKeySystemAccess() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSendMessageSynchronously(std::int32_t, const void*, const void*, const void* a4, const void*, const void*, const void* a7, const void* a8) {
    if (a4 == nullptr || a7 == nullptr || a8 == nullptr) return ErrorInvalidArgument;
    if (!IsInitialized()) return ErrorNotInitialized;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSetAllLoop() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSetAllMuted() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSetAllShuffle() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSetAllVolume(std::int32_t, double volume) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    g_allVolume = volume;
    return 0;
}

int APS5_VABI sceMediaFwSetAutoPlay() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSetBackgroundStatus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSetClosedCaption() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSetCurrentTime(std::int32_t handle, double time) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    const auto found = g_sources.find(handle);
    if (found == g_sources.end()) NotImplemented_nid_no_patch(__func__);
    found->second.currentTime = time;
    return 0;
}

int APS5_VABI sceMediaFwSetDisplaySize() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSetLoop(std::int32_t handle, std::int32_t loop) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    const auto found = g_sources.find(handle);
    if (found == g_sources.end()) NotImplemented_nid_no_patch(__func__);
    found->second.loop = loop;
    return 0;
}

int APS5_VABI sceMediaFwSetMediaKeys() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSetMuted(std::int32_t handle, std::int32_t muted) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    const auto found = g_sources.find(handle);
    if (found == g_sources.end()) NotImplemented_nid_no_patch(__func__);
    found->second.muted = muted;
    return 0;
}

int APS5_VABI sceMediaFwSetPlaybackRange() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSetPlaybackRate() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSetShuffle(std::int32_t handle, std::int32_t shuffle) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    const auto found = g_sources.find(handle);
    if (found == g_sources.end()) NotImplemented_nid_no_patch(__func__);
    found->second.shuffle = shuffle;
    return 0;
}

int APS5_VABI sceMediaFwSetThumbnailInfo() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSetVideoMode() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSetVolume(std::int32_t handle, double volume) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    const auto found = g_sources.find(handle);
    if (found == g_sources.end()) NotImplemented_nid_no_patch(__func__);
    found->second.volume = volume;
    return 0;
}

int APS5_VABI sceMediaFwSourceBufferAbort() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSourceBufferAppendBuffer() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSourceBufferGetAudioTracks() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSourceBufferGetBuffered() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSourceBufferGetMediaSampleLength() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSourceBufferGetMediaSamples() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSourceBufferGetMode() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSourceBufferGetUpdating() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSourceBufferGetVideoTracks() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSourceBufferListGetLength() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSourceBufferListGetSourceBuffer() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSourceBufferRemove() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwSourceBufferSetMode() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwStop(std::int32_t handle) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    const auto found = g_sources.find(handle);
    if (found == g_sources.end()) NotImplemented_nid_no_patch(__func__);
    found->second.playing = false;
    found->second.paused = false;
    found->second.currentTime = 0.0;
    return 0;
}

int APS5_VABI sceMediaFwSuppressBgm() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwUnregisterNotifyMessage(std::int32_t) {
    if (!IsInitialized()) return ErrorNotInitialized;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwVideoTrackGetId() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwVideoTrackGetKind() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwVideoTrackGetLabel() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwVideoTrackGetLanguage() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwVideoTrackGetSelected() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwVideoTrackListGetLength() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwVideoTrackListGetTrack() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMediaFwVideoTrackSetSelected() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI libSceMediaFrameworkInterfaceUnknown__plus_OzWD0pkv9k_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("+OzWD0pkv9k", libSceMediaFrameworkInterfaceUnknown__plus_OzWD0pkv9k_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown__plus_STGw1QE_minus_8Q_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("+STGw1QE-8Q", libSceMediaFrameworkInterfaceUnknown__plus_STGw1QE_minus_8Q_nid_no_patch);

int APS5_VABI sceMediaFwIsStopped(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    const auto found = g_sources.find(handle);
    if (found == g_sources.end()) NotImplemented_nid_no_patch(__func__);
    const std::int32_t stopped = (!found->second.playing && !found->second.paused) ? 1 : 0;
    const int savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(output, &stopped, sizeof(stopped));
    errno = savedErrno;
    if (!written) return ErrorInvalidArgument;
    return 0;
}

int APS5_VABI sceMediaFwIsSeeking(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    const auto found = g_sources.find(handle);
    if (found == g_sources.end()) NotImplemented_nid_no_patch(__func__);
    const std::int32_t seeking = 0;
    const int savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(output, &seeking, sizeof(seeking));
    errno = savedErrno;
    if (!written) return ErrorInvalidArgument;
    return 0;
}

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_1mkt123TV1A_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("1mkt123TV1A", libSceMediaFrameworkInterfaceUnknown_1mkt123TV1A_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_2nC8PGMUJAo_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("2nC8PGMUJAo", libSceMediaFrameworkInterfaceUnknown_2nC8PGMUJAo_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_38TxrfgTXA8_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("38TxrfgTXA8", libSceMediaFrameworkInterfaceUnknown_38TxrfgTXA8_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_38g7siaqu94_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("38g7siaqu94", libSceMediaFrameworkInterfaceUnknown_38g7siaqu94_nid_no_patch);

int APS5_VABI sceMediaFwSkipPrevious(std::int32_t) {
    if (!IsInitialized()) return ErrorNotInitialized;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_4a1rh7CJPJ4_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("4a1rh7CJPJ4", libSceMediaFrameworkInterfaceUnknown_4a1rh7CJPJ4_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_5JPxq7vlrOI_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("5JPxq7vlrOI", libSceMediaFrameworkInterfaceUnknown_5JPxq7vlrOI_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_6WXB_plus_jOQwnE_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("6WXB+jOQwnE", libSceMediaFrameworkInterfaceUnknown_6WXB_plus_jOQwnE_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_7ajrszKS9O0_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("7ajrszKS9O0", libSceMediaFrameworkInterfaceUnknown_7ajrszKS9O0_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_9s8tIZKJIZk_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("9s8tIZKJIZk", libSceMediaFrameworkInterfaceUnknown_9s8tIZKJIZk_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_AsrLLQuaW1I_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("AsrLLQuaW1I", libSceMediaFrameworkInterfaceUnknown_AsrLLQuaW1I_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_BWQY_minus_uFPMBk_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("BWQY-uFPMBk", libSceMediaFrameworkInterfaceUnknown_BWQY_minus_uFPMBk_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_C5aB_minus_EAsBaY_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("C5aB-EAsBaY", libSceMediaFrameworkInterfaceUnknown_C5aB_minus_EAsBaY_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_EAoGjn2BBf4_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("EAoGjn2BBf4", libSceMediaFrameworkInterfaceUnknown_EAoGjn2BBf4_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_ErZ0u9_plus_gDNc_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("ErZ0u9+gDNc", libSceMediaFrameworkInterfaceUnknown_ErZ0u9_plus_gDNc_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_Gv907DkshBU_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("Gv907DkshBU", libSceMediaFrameworkInterfaceUnknown_Gv907DkshBU_nid_no_patch);

int APS5_VABI sceMediaFwSkipNext(std::int32_t) {
    if (!IsInitialized()) return ErrorNotInitialized;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_Lzn67DjK5Bw_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("Lzn67DjK5Bw", libSceMediaFrameworkInterfaceUnknown_Lzn67DjK5Bw_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_PLJs4B6fCk0_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("PLJs4B6fCk0", libSceMediaFrameworkInterfaceUnknown_PLJs4B6fCk0_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_PY205YKjtSc_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("PY205YKjtSc", libSceMediaFrameworkInterfaceUnknown_PY205YKjtSc_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_QiZr1yU3Cqw_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("QiZr1yU3Cqw", libSceMediaFrameworkInterfaceUnknown_QiZr1yU3Cqw_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_Qku1cx0MTv8_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("Qku1cx0MTv8", libSceMediaFrameworkInterfaceUnknown_Qku1cx0MTv8_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_S8_plus_GY2JSXnA_nid_no_patch(const void* param, bool reserved) {
    if (param == nullptr || reserved) return ErrorInvalidArgument;
    SetInitialized(true);
    return 0;
}
APS5_EXPORT("S8+GY2JSXnA", libSceMediaFrameworkInterfaceUnknown_S8_plus_GY2JSXnA_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_SGrk1zDc8vI_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("SGrk1zDc8vI", libSceMediaFrameworkInterfaceUnknown_SGrk1zDc8vI_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_WBBO8yQhDP4_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("WBBO8yQhDP4", libSceMediaFrameworkInterfaceUnknown_WBBO8yQhDP4_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_WK_minus_HN0qxt0o_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("WK-HN0qxt0o", libSceMediaFrameworkInterfaceUnknown_WK_minus_HN0qxt0o_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_Ydg6uTyZNpc_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("Ydg6uTyZNpc", libSceMediaFrameworkInterfaceUnknown_Ydg6uTyZNpc_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_adlOfNfaBik_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("adlOfNfaBik", libSceMediaFrameworkInterfaceUnknown_adlOfNfaBik_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_bIImFNnBDxI_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("bIImFNnBDxI", libSceMediaFrameworkInterfaceUnknown_bIImFNnBDxI_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_bIdGmQV6WIg_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("bIdGmQV6WIg", libSceMediaFrameworkInterfaceUnknown_bIdGmQV6WIg_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_bbK28FMEVIc_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("bbK28FMEVIc", libSceMediaFrameworkInterfaceUnknown_bbK28FMEVIc_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_cQ5ulXacSKU_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("cQ5ulXacSKU", libSceMediaFrameworkInterfaceUnknown_cQ5ulXacSKU_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_em7CI24EAQw_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("em7CI24EAQw", libSceMediaFrameworkInterfaceUnknown_em7CI24EAQw_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_eqlL8X_plus_0rds_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("eqlL8X+0rds", libSceMediaFrameworkInterfaceUnknown_eqlL8X_plus_0rds_nid_no_patch);

int APS5_VABI sceMediaFwSendMessageAsynchronously(std::int32_t, const void*, const void*, const void* a4, const void*, const void*, const void*, const void* a8) {
    if (a4 == nullptr || a8 == nullptr) return ErrorInvalidArgument;
    if (!IsInitialized()) return ErrorNotInitialized;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_kxB_plus_oSh4qZo_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("kxB+oSh4qZo", libSceMediaFrameworkInterfaceUnknown_kxB_plus_oSh4qZo_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_lQbgalouV2E_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("lQbgalouV2E", libSceMediaFrameworkInterfaceUnknown_lQbgalouV2E_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_mSV4I8ylxE8_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("mSV4I8ylxE8", libSceMediaFrameworkInterfaceUnknown_mSV4I8ylxE8_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_uGeKO31s5Fs_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("uGeKO31s5Fs", libSceMediaFrameworkInterfaceUnknown_uGeKO31s5Fs_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_vTdFuGzVGh4_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("vTdFuGzVGh4", libSceMediaFrameworkInterfaceUnknown_vTdFuGzVGh4_nid_no_patch);

int APS5_VABI libSceMediaFrameworkInterfaceUnknown_vzcDDgUCCrc_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("vzcDDgUCCrc", libSceMediaFrameworkInterfaceUnknown_vzcDDgUCCrc_nid_no_patch);

int APS5_VABI sceMediaFwIsEnded(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return ErrorNotInitialized;
    const auto found = g_sources.find(handle);
    if (found == g_sources.end()) NotImplemented_nid_no_patch(__func__);
    const std::int32_t ended = 0;
    const int savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(output, &ended, sizeof(ended));
    errno = savedErrno;
    if (!written) return ErrorInvalidArgument;
    return 0;
}

}

extern "C" {
int APS5_VABI sceMediaFwAddEsvmDecoder2(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}
int APS5_VABI sceMediaFwAudioSyncFlush(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}
int APS5_VABI sceMediaFwChangeVideoOutputMode(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}
int APS5_VABI sceMediaFwChangeVideoOutputMode2(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}
int APS5_VABI sceMediaFwInitializeCdm(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}
int APS5_VABI sceMediaFwMediaKeySystemAccessCreateMediaKeys2(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}
int APS5_VABI sceMediaFwMediaKeysSetServerCertificate2(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}
int APS5_VABI sceMediaFwRegisterSrcAllocateStateChangeCallback(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}
int APS5_VABI sceMediaFwReleaseVideoFrame(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}
int APS5_VABI sceMediaFwRequestMediaKeySystemAccess2(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}
int APS5_VABI sceMediaFwSetAudioTagFeature(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}
int APS5_VABI sceMediaFwSetUniversalEsvm(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}
int APS5_VABI sceMediaFwSourceBufferCanSwitchToType(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}
int APS5_VABI sceMediaFwSyncVideo(void) {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}
}
