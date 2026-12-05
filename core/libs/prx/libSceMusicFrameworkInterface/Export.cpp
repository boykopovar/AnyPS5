#include "prx/libc/include/general/ExportMacros.hpp"
#include "prx/libSceMusicFrameworkInterface/include/InventoryExports.hpp"
#include "prx/libSceMusicFrameworkInterface/include/Api.hpp"
#include <cstdint>
#include <cstddef>
#include <mutex>
#include <set>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

namespace {

constexpr int ErrorInvalidArgument = static_cast<int>(0x81797001u);
constexpr int ErrorUnknownHandle = static_cast<int>(0x81797003u);
constexpr std::size_t MessageSizeLimit = 0x40000;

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

void ResetHandles() {
    std::lock_guard lock(g_mutex);
    g_handles.clear();
}

} // namespace

extern "C" {

int APS5_VABI sceMusicFwGetCurrentTime(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwGetLoop(std::int32_t handle, std::int32_t* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwGetMuted(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwGetNetworkState(std::int32_t handle, std::int32_t* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwGetVolume(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwIsEnded(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwIsPlaying(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwIsStopped(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwRemoveSrc(std::int32_t handle) {
    (void)handle;
    NotImplemented_nid_no_patch(__func__);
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
    (void)time;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwSetLoop(std::int32_t handle, std::int32_t loop) {
    (void)loop;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwSetShuffle(std::int32_t handle, bool shuffle) {
    (void)shuffle;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwSetVolume(std::int32_t handle, double volume) {
    (void)volume;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwSkipNext(std::int32_t handle) {
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwSkipPrevious(std::int32_t handle) {
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

}

extern "C" {

int APS5_VABI sceMusicFwAddSrc(const void* a1, const void* a2, const void* a3) {
    if (a1 == nullptr || a2 == nullptr || a3 == nullptr) return ErrorInvalidArgument;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwFinalize() {
    ResetHandles();
    return 0;
}

int APS5_VABI sceMusicFwGetCapability(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwGetDuration(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwGetShuffle(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwGetVolume2(void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwInitialize() {
    ResetHandles();
    return 0;
}

int APS5_VABI sceMusicFwInitialize2(const void* param) {
    if (param == nullptr) return ErrorInvalidArgument;
    ResetHandles();
    return 0;
}

int APS5_VABI sceMusicFwIsPaused(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwIsSeeking(std::int32_t handle, void* output) {
    if (output == nullptr) return ErrorInvalidArgument;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwLoad(std::int32_t handle) {
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwPause(std::int32_t handle) {
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwPlay(std::int32_t handle) {
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwSetMuted(std::int32_t handle, bool muted) {
    (void)muted;
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwSetVolume2() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwStop(std::int32_t handle) {
    if (const int error = CheckHandle(handle)) return error;
    NotImplemented_nid_no_patch(__func__);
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

int APS5_VABI sceMusicFwUnregisterNotifyMessage() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceMusicFwAbortMessage() {
    NotImplemented_nid_no_patch(__func__);
}

}
