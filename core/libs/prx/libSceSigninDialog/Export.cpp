#include "prx/libSceSigninDialog/include/Api.hpp"
#include <algorithm>
#include <cerrno>
#include <atomic>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <iterator>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceCommonDialog/CommonDialog.hpp"
#include "prx/libSceUserService/UserService.hpp"

namespace {

constexpr int SIGNIN_DIALOG_ERROR_NOT_INITIALIZED = static_cast<int>(0x81350001u);
constexpr int SIGNIN_DIALOG_ERROR_ALREADY_INITIALIZED = static_cast<int>(0x81350002u);
constexpr int SIGNIN_DIALOG_ERROR_PARAM_INVALID = static_cast<int>(0x81350003u);
constexpr int SIGNIN_DIALOG_ERROR_INVALID_STATE = static_cast<int>(0x81350005u);
constexpr int SIGNIN_DIALOG_ERROR_INVALID_USER_ID = static_cast<int>(0x81350007u);

struct SceSigninDialogParam {
 std::int32_t size;
 std::int32_t userId;
 std::int32_t reserved[2];
};
static_assert(sizeof(SceSigninDialogParam) == 16);

struct SceSigninDialogResult {
 std::int32_t result = COMMON_DIALOG_RESULT_USER_CANCELED;
 std::int32_t reserved[3] = {};
};

std::atomic<int> g_status{COMMON_DIALOG_STATUS_NONE};

bool IsLoggedIn(std::int32_t userId) {
 if (userId == USER_SERVICE_USER_ID_INVALID) return false;
 UserServiceLoginUserIdList users{};
 if (sceUserServiceGetLoginUserIdList(&users) != USER_SERVICE_OK) return false;
 return std::find(std::begin(users.user_id), std::end(users.user_id), userId) != std::end(users.user_id);
}

}

extern "C" {

int APS5_VABI sceSigninDialogClose(void) {
 if (g_status.load() == COMMON_DIALOG_STATUS_NONE) return SIGNIN_DIALOG_ERROR_NOT_INITIALIZED;
 g_status = COMMON_DIALOG_STATUS_FINISHED;
 return 0;
}

int APS5_VABI sceSigninDialogGetResult(void* result) {
 const int status = g_status.load();
 if (status == COMMON_DIALOG_STATUS_NONE) return SIGNIN_DIALOG_ERROR_NOT_INITIALIZED;
 if (status != COMMON_DIALOG_STATUS_FINISHED) return SIGNIN_DIALOG_ERROR_INVALID_STATE;
 if (result == nullptr) return SIGNIN_DIALOG_ERROR_PARAM_INVALID;
 const SceSigninDialogResult dialogResult{};
 const int savedErrno = errno;
 const bool copied = GuestCopyOut_nid_no_patch(result, &dialogResult, sizeof(dialogResult));
 errno = savedErrno;
 if (!copied) return SIGNIN_DIALOG_ERROR_PARAM_INVALID;
 return 0;
}

int APS5_VABI sceSigninDialogGetStatus(void) {
 return g_status.load();
}

int APS5_VABI sceSigninDialogInitialize(void) {
 int expected = COMMON_DIALOG_STATUS_NONE;
 if (!g_status.compare_exchange_strong(expected, COMMON_DIALOG_STATUS_INITIALIZED)) return SIGNIN_DIALOG_ERROR_ALREADY_INITIALIZED;
 return 0;
}

int APS5_VABI sceSigninDialogOpen(const void* param) {
 int status = g_status.load();
 if (status == COMMON_DIALOG_STATUS_NONE) return SIGNIN_DIALOG_ERROR_NOT_INITIALIZED;
 if (status == COMMON_DIALOG_STATUS_RUNNING) return SIGNIN_DIALOG_ERROR_INVALID_STATE;
 if (param == nullptr) return SIGNIN_DIALOG_ERROR_PARAM_INVALID;
 SceSigninDialogParam localParam{};
 const int savedErrno = errno;
 const bool readable = GuestCopyIn_nid_no_patch(&localParam, param, sizeof(localParam));
 errno = savedErrno;
 if (!readable) return SIGNIN_DIALOG_ERROR_PARAM_INVALID;
 if (localParam.size != sizeof(localParam) || localParam.reserved[0] != 0 || localParam.reserved[1] != 0) return SIGNIN_DIALOG_ERROR_PARAM_INVALID;
 if (!IsLoggedIn(localParam.userId)) return SIGNIN_DIALOG_ERROR_INVALID_USER_ID;
 while (!g_status.compare_exchange_weak(status, COMMON_DIALOG_STATUS_FINISHED)) {
  if (status == COMMON_DIALOG_STATUS_NONE) return SIGNIN_DIALOG_ERROR_NOT_INITIALIZED;
  if (status == COMMON_DIALOG_STATUS_RUNNING) return SIGNIN_DIALOG_ERROR_INVALID_STATE;
 }
 return 0;
}

int APS5_VABI sceSigninDialogTerminate(void) {
 if (g_status.exchange(COMMON_DIALOG_STATUS_NONE) == COMMON_DIALOG_STATUS_NONE) return SIGNIN_DIALOG_ERROR_NOT_INITIALIZED;
 return 0;
}

int APS5_VABI sceSigninDialogUpdateStatus(void) {
 return g_status.load();
}

}
