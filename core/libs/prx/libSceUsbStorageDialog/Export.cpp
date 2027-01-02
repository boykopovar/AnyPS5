#include "prx/libSceUsbStorageDialog/include/Api.hpp"
#include "prx/libSceUserService/UserService.hpp"
#include <mutex>
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include "SceTypes.hpp"
#include "prx/libSceCommonDialog/CommonDialog.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"

namespace {

struct DialogState {
    int status = COMMON_DIALOG_STATUS_NONE;
    std::uint32_t sdkVersion = 0;
    bool closed = false;
};

std::mutex g_mutex;
DialogState g_dialog;

}

extern "C" {

int APS5_VABI sceUsbStorageDialogInitialize(void) {
    std::lock_guard lock(g_mutex);
    if (g_dialog.status != COMMON_DIALOG_STATUS_NONE) return COMMON_DIALOG_ERROR_ALREADY_INITIALIZED;
    g_dialog = {COMMON_DIALOG_STATUS_INITIALIZED, ApplicationCompiledSdkVersion(), false};
    return 0;
}

int APS5_VABI sceUsbStorageDialogOpen(const UsbStorageDialogParam* param) {
    if (param == nullptr) return COMMON_DIALOG_ERROR_ARG_NULL;
    UsbStorageDialogParam local{};
    const int savedErrno = errno;
    if (!GuestCopyIn_nid_no_patch(&local, param, sizeof(local))) {
        errno = savedErrno;
        GuestFault_nid_no_patch(__func__);
    }
    errno = savedErrno;
    if (!ValidateCommonDialogBaseParam(local.base, reinterpret_cast<std::uintptr_t>(param))) return COMMON_DIALOG_ERROR_INVALID_ARGUMENT;
    {
        std::lock_guard lock(g_mutex);
        if (g_dialog.status == COMMON_DIALOG_STATUS_NONE) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
    }
    UserServiceLoginUserIdList users{};
    const bool loggedIn = local.userId != -1 && sceUserServiceGetLoginUserIdList(&users) == 0 &&
        std::find(std::begin(users.user_id), std::end(users.user_id), local.userId) != std::end(users.user_id);
    std::lock_guard lock(g_mutex);
    if (g_dialog.status == COMMON_DIALOG_STATUS_NONE) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
    if (!loggedIn) return COMMON_DIALOG_ERROR_INVALID_ARGUMENT;
    if (local.path[1023] != 0 || local.path[0] == 0) return COMMON_DIALOG_ERROR_INVALID_ARGUMENT;
    if (g_dialog.sdkVersion >= 0x04500000 && (std::strpbrk(local.path, ",*?\"<>|") != nullptr || std::strstr(local.path, "..") != nullptr)) return static_cast<int>(0x812D0003u);
    if (g_dialog.status == COMMON_DIALOG_STATUS_RUNNING) return COMMON_DIALOG_ERROR_INVALID_STATE;
    g_dialog.closed = false;
    g_dialog.status = COMMON_DIALOG_STATUS_RUNNING;
    return 0;
}

int APS5_VABI sceUsbStorageDialogGetStatus(void) {
    std::lock_guard lock(g_mutex);
    return g_dialog.status;
}

int APS5_VABI sceUsbStorageDialogUpdateStatus(void) {
    std::lock_guard lock(g_mutex);
    if (g_dialog.status == COMMON_DIALOG_STATUS_RUNNING) g_dialog.status = COMMON_DIALOG_STATUS_FINISHED;
    return g_dialog.status;
}

int APS5_VABI sceUsbStorageDialogGetResult(UsbStorageDialogResult* result) {
    if (result == nullptr) return COMMON_DIALOG_ERROR_ARG_NULL;
    DialogState dialog;
    {
        std::lock_guard lock(g_mutex);
        dialog = g_dialog;
    }
    if (dialog.status == COMMON_DIALOG_STATUS_NONE) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
    if (dialog.closed) {
        const std::int32_t notFinished = COMMON_DIALOG_ERROR_NOT_FINISHED;
        const std::int32_t zeroStatus = 0;
        const int savedErrno = errno;
        if (!GuestCopyOut_nid_no_patch(&result->result, &notFinished, sizeof(notFinished)) ||
            !GuestCopyOut_nid_no_patch(&result->status, &zeroStatus, sizeof(zeroStatus))) {
            errno = savedErrno;
            GuestFault_nid_no_patch(__func__);
        }
        errno = savedErrno;
        return 0;
    }
    if (dialog.status != COMMON_DIALOG_STATUS_FINISHED) return COMMON_DIALOG_ERROR_NOT_FINISHED;
    if (dialog.sdkVersion >= 0x04500000) {
        std::uint64_t size = 0;
        std::int32_t currentResult = 0;
        const int savedErrno = errno;
        if (!GuestCopyIn_nid_no_patch(&size, &result->size, sizeof(size)) ||
            !GuestCopyIn_nid_no_patch(&currentResult, &result->result, sizeof(currentResult))) {
            errno = savedErrno;
            GuestFault_nid_no_patch(__func__);
        }
        errno = savedErrno;
        if (size != sizeof(*result) || currentResult != COMMON_DIALOG_ERROR_RESULT_NONE) return COMMON_DIALOG_ERROR_INVALID_ARGUMENT;
    }
    const std::int32_t cancelResult = COMMON_DIALOG_RESULT_USER_CANCELED;
    const int savedErrno = errno;
    if (!GuestCopyOut_nid_no_patch(&result->result, &cancelResult, sizeof(cancelResult))) {
        errno = savedErrno;
        GuestFault_nid_no_patch(__func__);
    }
    errno = savedErrno;
    return COMMON_DIALOG_RESULT_USER_CANCELED;
}

int APS5_VABI sceUsbStorageDialogClose(void) {
    std::lock_guard lock(g_mutex);
    if (g_dialog.status == COMMON_DIALOG_STATUS_NONE) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
    if (g_dialog.status != COMMON_DIALOG_STATUS_RUNNING) return COMMON_DIALOG_ERROR_NOT_RUNNING;
    g_dialog.closed = true;
    g_dialog.status = COMMON_DIALOG_STATUS_FINISHED;
    return 0;
}

int APS5_VABI sceUsbStorageDialogTerminate(void) {
    std::lock_guard lock(g_mutex);
    if (g_dialog.status == COMMON_DIALOG_STATUS_NONE) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
    g_dialog = {};
    return 0;
}

}
