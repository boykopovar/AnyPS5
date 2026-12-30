#include "prx/libScePlayerInvitationDialog/libScePlayerInvitationDialog.h"
#include "prx/libSceCommonDialog/include/DialogUse.hpp"
#include "prx/libSceCommonDialog/CommonDialog.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libSceUserService/UserService.hpp"

#include <algorithm>
#include <cerrno>
#include <iterator>
#include <mutex>
#include <string>
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/LogMacros.hpp"

namespace {

std::mutex g_dialog_mutex;
PlayerInvitationDialogStatus g_dialog_status = PlayerInvitationDialogStatus::None;
bool g_owns_common_dialog = false;

std::int32_t status_nid_no_patch() {
    return static_cast<std::int32_t>(g_dialog_status);
}

constexpr std::int32_t ModeSend = 1;
constexpr std::size_t SessionIdBytes = 45;
constexpr int GuestStringTooLong = 63;

bool Zeroed_nid_no_patch(const std::uint8_t (&bytes)[64]) {
    return std::all_of(std::begin(bytes), std::end(bytes), [](std::uint8_t value) { return value == 0; });
}

bool LoggedIn_nid_no_patch(std::int32_t userId) {
    UserServiceLoginUserIdList users{};
    if (userId == -1 || sceUserServiceGetLoginUserIdList(&users) != 0) return false;
    return std::find(std::begin(users.user_id), std::end(users.user_id), userId) != std::end(users.user_id);
}

std::int32_t checkSendParam_nid_no_patch(const ScePlayerInvitationDialogSendParam* send) {
    if (send == nullptr) return COMMON_DIALOG_ERROR_INVALID_ARGUMENT;
    ScePlayerInvitationDialogSendParam local{};
    if (!GuestCopyIn_nid_no_patch(&local, send, sizeof(local))) return COMMON_DIALOG_ERROR_ARG_NULL;
    if (local.sessionId == nullptr) return COMMON_DIALOG_ERROR_INVALID_ARGUMENT;
    std::string sessionId;
    const int copied = CopyGuestString_nid_no_patch(local.sessionId, SessionIdBytes, sessionId);
    if (copied == GuestStringTooLong) return COMMON_DIALOG_ERROR_INVALID_ARGUMENT;
    if (copied != 0) return COMMON_DIALOG_ERROR_ARG_NULL;
    return Zeroed_nid_no_patch(local.reserved) ? 0 : COMMON_DIALOG_ERROR_INVALID_ARGUMENT;
}

std::int32_t checkParam_nid_no_patch(const ScePlayerInvitationDialogParam* param) {
    ScePlayerInvitationDialogParam local{};
    if (!GuestCopyIn_nid_no_patch(&local, param, sizeof(local))) return COMMON_DIALOG_ERROR_ARG_NULL;
    if (local.size != sizeof(local) || !LoggedIn_nid_no_patch(local.userId) || local.mode != ModeSend || !Zeroed_nid_no_patch(local.reserved)) {
        return COMMON_DIALOG_ERROR_INVALID_ARGUMENT;
    }
    return checkSendParam_nid_no_patch(local.sendParam);
}

}

extern "C" {

std::int32_t APS5_VABI scePlayerInvitationDialogInitialize(void) {
    std::lock_guard lock(g_dialog_mutex);
    APS5_LOG_OUT("status=%d", status_nid_no_patch());
    if (g_dialog_status != PlayerInvitationDialogStatus::None) return COMMON_DIALOG_ERROR_ALREADY_INITIALIZED;
    if (CommonDialogAcquire_nid_no_patch()) {
        g_owns_common_dialog = true;
    } else if (CommonDialogSystemInitialized_nid_no_patch()) {
        return COMMON_DIALOG_ERROR_BUSY;
    }
    g_dialog_status = PlayerInvitationDialogStatus::Initialized;
    return 0;
}

std::int32_t APS5_VABI scePlayerInvitationDialogOpen(const ScePlayerInvitationDialogParam* param) {
    std::lock_guard lock(g_dialog_mutex);
    APS5_LOG_OUT("param=%p status=%d", static_cast<const void*>(param), status_nid_no_patch());
    if (param == nullptr) return COMMON_DIALOG_ERROR_ARG_NULL;
    const int savedErrno = errno;
    const std::int32_t invalid = checkParam_nid_no_patch(param);
    errno = savedErrno;
    if (invalid != 0) return invalid;
    if (g_dialog_status == PlayerInvitationDialogStatus::None) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
    g_dialog_status = PlayerInvitationDialogStatus::Running;
    return 0;
}

std::int32_t APS5_VABI scePlayerInvitationDialogUpdateStatus(void) {
    std::lock_guard lock(g_dialog_mutex);
    APS5_LOG_OUT("status=%d", status_nid_no_patch());
    if (g_dialog_status == PlayerInvitationDialogStatus::Running) {
        g_dialog_status = PlayerInvitationDialogStatus::Finished;
    }
    return status_nid_no_patch();
}

std::int32_t APS5_VABI scePlayerInvitationDialogGetStatus(void) {
    std::lock_guard lock(g_dialog_mutex);
    APS5_LOG_OUT("status=%d", status_nid_no_patch());
    return status_nid_no_patch();
}

std::int32_t APS5_VABI scePlayerInvitationDialogClose(void) {
    std::lock_guard lock(g_dialog_mutex);
    APS5_LOG_OUT("status=%d", status_nid_no_patch());
    if (g_dialog_status == PlayerInvitationDialogStatus::Running) {
        g_dialog_status = PlayerInvitationDialogStatus::Finished;
    }
    return 0;
}

std::int32_t APS5_VABI scePlayerInvitationDialogTerminate(void) {
    std::lock_guard lock(g_dialog_mutex);
    APS5_LOG_OUT("status=%d", status_nid_no_patch());
    if (g_dialog_status == PlayerInvitationDialogStatus::None) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
    g_dialog_status = PlayerInvitationDialogStatus::None;
    if (g_owns_common_dialog) {
        CommonDialogRelease_nid_no_patch();
        g_owns_common_dialog = false;
    }
    return 0;
}

std::int32_t APS5_VABI scePlayerInvitationDialogGetResult(ScePlayerInvitationDialogResult* result) {
    std::lock_guard lock(g_dialog_mutex);
    APS5_LOG_OUT("result=%p status=%d", static_cast<void*>(result), status_nid_no_patch());
    if (g_dialog_status == PlayerInvitationDialogStatus::None) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
    if (result == nullptr) return COMMON_DIALOG_ERROR_ARG_NULL;
    if (g_dialog_status != PlayerInvitationDialogStatus::Finished) return COMMON_DIALOG_ERROR_NOT_FINISHED;
    ScePlayerInvitationDialogResult completed{};
    completed.result = COMMON_DIALOG_RESULT_USER_CANCELED;
    const int savedErrno = errno;
    if (!GuestCopyOut_nid_no_patch(result, &completed, sizeof(completed))) {
        errno = savedErrno;
        return COMMON_DIALOG_ERROR_ARG_NULL;
    }
    errno = savedErrno;
    return 0;
}

}
