#include "prx/libc/include/general/ExportMacros.hpp"
#include "prx/libSceMusicFrameworkInterface/include/InventoryExports.hpp"
#include "prx/libSceMusicFrameworkInterface/include/Api.hpp"
#include "prx/libSceMediaFrameworkInterface/include/InventoryExports.hpp"
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <mutex>
#include <set>
#include <stdexcept>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

namespace {

constexpr int ErrorInvalidArgument = static_cast<int>(0x81797001u);
constexpr int ErrorUnknownHandle = static_cast<int>(0x81797003u);
constexpr std::size_t MessageSizeLimit = 0x40000;
constexpr std::int32_t AllChannelsHandle = 0x200;
constexpr std::uint64_t MediaParamSize = 0x18;
constexpr std::uint64_t DefaultMediaParam1 = 0x3F;
constexpr std::uint32_t DefaultMediaParam2 = 0x2BC;

std::mutex g_mutex;
std::set<std::int32_t> g_handles;

bool HasHandle(std::int32_t handle) {
    return g_handles.find(handle) != g_handles.end();
}

int CheckHandle(std::int32_t handle) {
    std::lock_guard lock(g_mutex);
    if (!HasHandle(handle)) return ErrorUnknownHandle;
    return 0;
}

int TranslateMediaResult(std::int32_t result) {
    static constexpr struct {
        std::uint32_t from;
        std::uint32_t to;
    } table[] = {
        {0x00000000u, 0x00000000u},
        {0x81790001u, 0x81797001u},
        {0x81790002u, 0x81797002u},
        {0x81790003u, 0x81797003u},
        {0x81790004u, 0x81797004u},
        {0x81790007u, 0x81797005u},
        {0x81790008u, 0x81797006u},
        {0x81790009u, 0x81797007u},
        {0x8179000Au, 0x81797008u},
        {0x8179000Bu, 0x81797009u},
        {0x8179000Du, 0x8179700Au},
        {0x81790015u, 0x8179700Bu},
        {0x81790016u, 0x8179700Cu},
        {0x81790FFFu, 0x81790FFFu},
    };
    const auto code = static_cast<std::uint32_t>(result);
    for (const auto& entry : table) {
        if (entry.from == code) return static_cast<int>(entry.to);
    }
    return static_cast<int>(0x81790FFFu);
}

void ResetHandles() {
    std::lock_guard lock(g_mutex);
    g_handles.clear();
}

int InitializeMedia(std::uint64_t value1, std::uint32_t value2) {
    struct {
        std::uint64_t size;
        std::uint64_t value1;
        std::uint32_t value2;
        std::uint32_t reserved;
    } param{MediaParamSize, value1, value2, 0};
    const int result = libSceMediaFrameworkInterfaceUnknown_S8_plus_GY2JSXnA_nid_no_patch(&param, false);
    ResetHandles();
    return TranslateMediaResult(result);
}

} // namespace

extern "C" {

int APS5_VABI sceMusicFwGetCurrentTime(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwGetCurrentTime(handle, output));
}

int APS5_VABI sceMusicFwGetLoop(std::int32_t handle, std::int32_t* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    std::int32_t temp = 0;
    const int result = sceMediaFwGetLoop(handle, &temp);
    const int savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(output, &temp, sizeof(temp));
    errno = savedErrno;
    if (!written) return ErrorInvalidArgument;
    return TranslateMediaResult(result);
}

int APS5_VABI sceMusicFwGetMuted(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwGetMuted(handle, output));
}

int APS5_VABI sceMusicFwGetNetworkState(std::int32_t handle, std::int32_t* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwGetVolume(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwGetVolume(handle, output));
}

int APS5_VABI sceMusicFwIsEnded(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwIsEnded(handle, output));
}

int APS5_VABI sceMusicFwIsPlaying(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwIsPlaying(handle, output));
}

int APS5_VABI sceMusicFwIsStopped(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwIsStopped(handle, output));
}

int APS5_VABI sceMusicFwRemoveSrc(std::int32_t handle) {
    const int result = sceMediaFwRemoveSrc(handle);
    if (result != 0) return TranslateMediaResult(result);
    std::lock_guard lock(g_mutex);
    g_handles.erase(handle);
    return 0;
}

int APS5_VABI sceMusicFwSendMessageAsynchronously(std::int32_t handle, std::int32_t message, const void* data, std::size_t dataSize, std::size_t a5, const void* a6, const void* a7) {
    (void)message;
    (void)a5;
    (void)a6;
    if (data == nullptr || a7 == nullptr) return ErrorInvalidArgument;
    if (dataSize > MessageSizeLimit) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwSendMessageSynchronously(std::int32_t handle, std::int32_t message, const void* data, std::size_t dataSize, std::size_t a5, const void* a6, const void* a7) {
    (void)message;
    if (data == nullptr || a6 == nullptr || a7 == nullptr) return ErrorInvalidArgument;
    if (dataSize > MessageSizeLimit || a5 > MessageSizeLimit) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwSetCurrentTime(std::int32_t handle, double time) {
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwSetCurrentTime(handle, time));
}

int APS5_VABI sceMusicFwSetLoop(std::int32_t handle, std::int32_t loop) {
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwSetLoop(handle, loop));
}

int APS5_VABI sceMusicFwSetShuffle(std::int32_t handle, bool shuffle) {
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwSetShuffle(handle, shuffle));
}

int APS5_VABI sceMusicFwSetVolume(std::int32_t handle, double volume) {
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwSetVolume(handle, volume));
}

int APS5_VABI sceMusicFwSkipNext(std::int32_t handle) {
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwSkipNext(handle));
}

int APS5_VABI sceMusicFwSkipPrevious(std::int32_t handle) {
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwSkipPrevious(handle));
}

}

extern "C" {

int APS5_VABI sceMusicFwAddSrc(const void* a1, const void* a2, const void* a3) {
    if (a1 == nullptr || a2 == nullptr || a3 == nullptr) return ErrorInvalidArgument;
    const int result = sceMediaFwAddSrc(a1, a2, a3);
    if (result != 0) return TranslateMediaResult(result);
    std::int32_t handle = 0;
    const int savedErrno = errno;
    const bool read = GuestCopyIn_nid_no_patch(&handle, a3, sizeof(handle));
    errno = savedErrno;
    if (!read) return ErrorInvalidArgument;
    std::lock_guard lock(g_mutex);
    g_handles.insert(handle);
    return 0;
}

int APS5_VABI sceMusicFwFinalize() {
    const int result = sceMediaFwFinalize();
    ResetHandles();
    return TranslateMediaResult(result);
}

int APS5_VABI sceMusicFwGetCapability(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwGetDuration(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwGetDuration(handle, output));
}

int APS5_VABI sceMusicFwGetShuffle(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwGetShuffle(handle, output));
}

int APS5_VABI sceMusicFwGetVolume2(void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    return TranslateMediaResult(sceMediaFwGetAllVolume(AllChannelsHandle, output));
}

int APS5_VABI sceMusicFwInitialize() {
    return InitializeMedia(DefaultMediaParam1, DefaultMediaParam2);
}

int APS5_VABI sceMusicFwInitialize2(const void* param) {
    if (param == nullptr) return ErrorInvalidArgument;
    std::uint64_t value1 = 0;
    std::uint32_t value2 = 0;
    if (!GuestCopyIn_nid_no_patch(&value1, param, sizeof(value1)) ||
        !GuestCopyIn_nid_no_patch(&value2, static_cast<const std::byte*>(param) + 8, sizeof(value2))) {
        throw std::invalid_argument("sceMusicFwInitialize2: unreadable parameter");
    }
    return InitializeMedia(value1, value2);
}

int APS5_VABI sceMusicFwIsPaused(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwIsPaused(handle, output));
}

int APS5_VABI sceMusicFwIsSeeking(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwIsSeeking(handle, output));
}

int APS5_VABI sceMusicFwLoad(std::int32_t handle) {
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwLoad(handle));
}

int APS5_VABI sceMusicFwPause(std::int32_t handle) {
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwPause(handle));
}

int APS5_VABI sceMusicFwPlay(std::int32_t handle) {
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwPlay(handle));
}

int APS5_VABI sceMusicFwSetMuted(std::int32_t handle, bool muted) {
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwSetMuted(handle, muted));
}

int APS5_VABI sceMusicFwSetVolume2() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwStop(std::int32_t handle) {
    if (const int error = CheckHandle(handle)) return error;
    return TranslateMediaResult(sceMediaFwStop(handle));
}

int APS5_VABI libSceMusicFrameworkInterfaceUnknown_X9GN6gWabWM_nid_no_patch(std::int32_t handle, void* output) {
    (void)handle;
    if (output == nullptr) return ErrorInvalidArgument;
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("X9GN6gWabWM", libSceMusicFrameworkInterfaceUnknown_X9GN6gWabWM_nid_no_patch);

int APS5_VABI sceMusicFwRegisterNotifyMessage(const void* a1, const void* a2, const void* a3) {
    (void)a2;
    if (a1 == nullptr || a3 == nullptr) return ErrorInvalidArgument;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwUnregisterNotifyMessage(std::int32_t handle) {
    return TranslateMediaResult(sceMediaFwUnregisterNotifyMessage(handle));
}

int APS5_VABI sceMusicFwAbortMessage(std::int32_t handle) {
    return TranslateMediaResult(sceMediaFwAbortMessage(handle));
}

}
