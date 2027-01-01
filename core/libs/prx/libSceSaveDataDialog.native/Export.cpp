#include "prx/libSceSaveDataDialog.native/include/Api.hpp"
#include "prx/libSceSaveDataDialog/include/Api.hpp"
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include "SceTypes.hpp"
#include "prx/libSceSaveDataDialog.native/SaveDataDialog.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

namespace {

bool CopyInPreservingErrno(void* destination, const void* source, std::size_t size) {
 const int savedErrno = errno;
 const bool copied = GuestCopyIn_nid_no_patch(destination, source, size);
 errno = savedErrno;
 return copied;
}

bool CopyOutPreservingErrno(void* destination, const void* source, std::size_t size) {
 const int savedErrno = errno;
 const bool copied = GuestCopyOut_nid_no_patch(destination, source, size);
 errno = savedErrno;
 return copied;
}

} // namespace

static int g_status = SAVE_DATA_DIALOG_STATUS_NONE;
static int g_mode = 0;
static void* g_user_data = nullptr;
static char g_dir_name[32] = {};
static std::mutex g_mutex;

extern "C" {

int APS5_VABI sceSaveDataDialogInitialize(void) {
 std::lock_guard lock(g_mutex);
 if (g_status != SAVE_DATA_DIALOG_STATUS_NONE) {
  return SAVE_DATA_DIALOG_ERROR_ALREADY_INITIALIZED;
 }
 g_status = SAVE_DATA_DIALOG_STATUS_INITIALIZED;
 g_mode = 0;
 g_user_data = nullptr;
 g_dir_name[0] = '\0';
 return SAVE_DATA_DIALOG_OK;
}

int APS5_VABI sceSaveDataDialogGetStatus(void) {
 std::lock_guard lock(g_mutex);
 return g_status;
}

int APS5_VABI sceSaveDataDialogUpdateStatus(void) {
 std::lock_guard lock(g_mutex);
 return g_status;
}

int APS5_VABI sceSaveDataDialogGetResult(void* result) {
 std::lock_guard lock(g_mutex);
 if (g_status != SAVE_DATA_DIALOG_STATUS_FINISHED) {
  return SAVE_DATA_DIALOG_ERROR_NOT_FINISHED;
 }
 if (result == nullptr) {
  return SAVE_DATA_DIALOG_ERROR_ARG_NULL;
 }
 SaveDataDialogResult local{};
 constexpr std::size_t writeLen = offsetof(SaveDataDialogResult, user_data) + sizeof(local.user_data);
 if (!CopyInPreservingErrno(&local, result, writeLen)) {
  return SAVE_DATA_DIALOG_ERROR_ARG_NULL;
 }
 if (local.dir_name != nullptr) {
  const std::size_t len = std::strlen(g_dir_name) + 1;
  const int savedErrno = errno;
  bool writable = false;
  {
   const GuestArena::HostWrite writeDir(local.dir_name, len);
   writable = writeDir.Open() && GuestWritable_nid_no_patch(local.dir_name, len);
  }
  errno = savedErrno;
  if (!writable) {
   return SAVE_DATA_DIALOG_ERROR_ARG_NULL;
  }
 }
 local.mode = g_mode;
 local.result = SAVE_DATA_DIALOG_RESULT_OK;
 local.button_id = SAVE_DATA_DIALOG_BUTTON_ID_OK;
 local.user_data = g_user_data;
 if (!CopyOutPreservingErrno(result, &local, writeLen)) {
  return SAVE_DATA_DIALOG_ERROR_ARG_NULL;
 }
 if (local.dir_name != nullptr) {
  const std::size_t len = std::strlen(g_dir_name) + 1;
  if (!CopyOutPreservingErrno(local.dir_name, g_dir_name, len)) {
   return SAVE_DATA_DIALOG_ERROR_ARG_NULL;
  }
 }
 return SAVE_DATA_DIALOG_OK;
}

int APS5_VABI sceSaveDataDialogOpen(const void* param) {
 std::lock_guard lock(g_mutex);
 if (g_status != SAVE_DATA_DIALOG_STATUS_INITIALIZED && g_status != SAVE_DATA_DIALOG_STATUS_FINISHED) {
  return SAVE_DATA_DIALOG_ERROR_INVALID_STATE;
 }
 if (param == nullptr) {
  return SAVE_DATA_DIALOG_ERROR_ARG_NULL;
 }
 const int savedErrno = errno;
 SaveDataDialogParam p{};
 const std::size_t copyLen = offsetof(SaveDataDialogParam, user_data) + sizeof(p.user_data);
 if (!GuestCopyIn_nid_no_patch(&p, param, copyLen)) {
  errno = savedErrno;
  return SAVE_DATA_DIALOG_ERROR_ARG_NULL;
 }
 SaveDataDialogItems items{};
 if (p.items != nullptr && !GuestCopyIn_nid_no_patch(&items, p.items, sizeof(items))) {
  errno = savedErrno;
  return SAVE_DATA_DIALOG_ERROR_ARG_NULL;
 }
 char dir_name[sizeof(g_dir_name)] = {};
 if (items.dir_names != nullptr) {
  const char* preferred = p.mode == SAVE_DATA_DIALOG_MODE_LIST ? std::getenv("ANYPS5_SAVEDATA_DIALOG_DIR") : nullptr;
  for (std::uint32_t i = 0; i < items.dir_names_num; i++) {
   SaveDataDirName name{};
   if (!GuestCopyIn_nid_no_patch(&name, &items.dir_names[i], sizeof(name))) {
    errno = savedErrno;
    return SAVE_DATA_DIALOG_ERROR_ARG_NULL;
   }
   if (name.data[0] != '\0') {
    if (std::memchr(name.data, '\0', sizeof(name.data)) == nullptr) {
     errno = savedErrno;
     return SAVE_DATA_DIALOG_ERROR_ARG_NULL;
    }
    const bool match = preferred != nullptr && std::strcmp(preferred, name.data) == 0;
    if (dir_name[0] == '\0' || match) std::snprintf(dir_name, sizeof(dir_name), "%s", name.data);
    if (preferred == nullptr || *preferred == '\0' || match) break;
   }
  }
 }
 errno = savedErrno;
 g_mode = p.mode;
 g_user_data = p.user_data;
 std::memcpy(g_dir_name, dir_name, sizeof(g_dir_name));
 g_status = g_mode == SAVE_DATA_DIALOG_MODE_PROGRESS_BAR
  ? SAVE_DATA_DIALOG_STATUS_RUNNING : SAVE_DATA_DIALOG_STATUS_FINISHED;
 return SAVE_DATA_DIALOG_OK;
}

int APS5_VABI sceSaveDataDialogClose(const void* closeParam) {
 std::lock_guard lock(g_mutex);
 (void)closeParam;
 if (g_status != SAVE_DATA_DIALOG_STATUS_RUNNING) {
  return SAVE_DATA_DIALOG_ERROR_NOT_RUNNING;
 }
 g_status = SAVE_DATA_DIALOG_STATUS_FINISHED;
 return SAVE_DATA_DIALOG_OK;
}

int APS5_VABI sceSaveDataDialogIsReadyToDisplay(void) {
 return 1;
}

int APS5_VABI sceSaveDataDialogTerminate(void) {
 std::lock_guard lock(g_mutex);
 if (g_status == SAVE_DATA_DIALOG_STATUS_NONE) {
  return SAVE_DATA_DIALOG_ERROR_NOT_INITIALIZED;
 }
 g_status = SAVE_DATA_DIALOG_STATUS_NONE;
 g_mode = 0;
 g_user_data = nullptr;
 g_dir_name[0] = '\0';
 return SAVE_DATA_DIALOG_OK;
}

int APS5_VABI sceSaveDataDialogProgressBarInc(int target, std::uint32_t delta) {
 std::lock_guard lock(g_mutex);
 (void)delta;
 if (g_status != SAVE_DATA_DIALOG_STATUS_RUNNING) {
  return SAVE_DATA_DIALOG_ERROR_NOT_RUNNING;
 }
 if (target != 0) {
  return SAVE_DATA_DIALOG_ERROR_PARAM;
 }
 return SAVE_DATA_DIALOG_OK;
}

int APS5_VABI sceSaveDataDialogProgressBarSetValue(int target, std::uint32_t rate) {
 std::lock_guard lock(g_mutex);
 if (g_status != SAVE_DATA_DIALOG_STATUS_RUNNING) {
  return SAVE_DATA_DIALOG_ERROR_NOT_RUNNING;
 }
 if (target != 0 || rate > 100) {
  return SAVE_DATA_DIALOG_ERROR_PARAM;
 }
 return SAVE_DATA_DIALOG_OK;
}

}
