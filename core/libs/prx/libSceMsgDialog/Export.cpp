#include "prx/libSceMsgDialog/include/Api.hpp"
#include "prx/libSceMsgDialog/include/MsgDialogParam.hpp"
#include "prx/libSceMsgDialog/include/HostMessageBox.hpp"
#include "prx/libSceMsgDialog/include/MsgDialogRequest.hpp"
#include "prx/libSceIme/include/ModalDialog.hpp"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <chrono>

#include "SceTypes.hpp"
#include "HitLog.hpp"
#include "prx/libc/include/General.hpp"

namespace {
constexpr int kStatusNone = 0;
constexpr int kStatusInitialized = 1;
constexpr int kStatusRunning = 2;
constexpr int kStatusFinished = 3;

constexpr int kErrOk = 0;
constexpr int kErrNotInitialized = static_cast<int>(0x80B80003u);
constexpr int kErrInvalidState = static_cast<int>(0x80B80006u);
constexpr int kErrNotRunning = static_cast<int>(0x80B8000Bu);
constexpr int kErrParam = static_cast<int>(0x80B80001u);
constexpr int kErrArgNull = static_cast<int>(0x80B8000Du);

constexpr int kButtonIdOk = MsgDialog::ButtonIdOk;
constexpr int kButtonIdNo = MsgDialog::ButtonIdNo;
constexpr int kModeUserMsg = MsgDialog::ModeUserMsg;
constexpr int kModeProgressBar = MsgDialog::ModeProgressBar;
#ifdef __APPLE__
constexpr bool kAppleBuild = true;
#else
constexpr bool kAppleBuild = false;
#endif

std::mutex g_lock;
int g_status = kStatusNone;
std::uint64_t g_generation = 0;
int g_mode = kModeUserMsg;
int g_buttonId = kButtonIdOk;
int g_pollsLeft = 0;
bool g_presented = false;
bool g_hostBox = false;
std::chrono::steady_clock::time_point g_openedAt;

void Inspect(const MsgDialog::ParsedParam& parsed) {
    g_mode = parsed.mode;
    g_buttonId = kButtonIdOk;
    if (!parsed.hasUserMessage) return;
    if (parsed.buttonType == MsgDialog::ButtonTypeYesNoFocusNo || parsed.buttonType == MsgDialog::ButtonTypeOkCancelFocusCancel) g_buttonId = kButtonIdNo;
}

bool Present(const MsgDialog::ParsedParam& parsed) {
    ModalDialogRequest request;
    if (!MsgDialog::BuildRequest(parsed, request)) return false;
    request.owner = ModalDialogOwnerMsgDialog;
    return ModalDialogOpen_nid_postfix(request);
}

ModalDialogState PollPresented() {
    std::size_t chosen = 0;
    const ModalDialogState state = ModalDialogPoll_nid_postfix(chosen, ModalDialogOwnerMsgDialog);
    if (state == ModalDialogState::Answered) g_buttonId = MsgDialog::ButtonIdOf(chosen);
    if (state != ModalDialogState::Showing) g_status = kStatusFinished;
    return state;
}

int RefreshStatus() {
    if (g_status == kStatusRunning && g_presented) PollPresented();
    return g_status;
}

int Poll() {
    std::lock_guard g(g_lock);
    if (RefreshStatus() == kStatusRunning && !g_presented && !g_hostBox) {
        bool done = false;
        if (g_mode == kModeProgressBar) {
            done = std::chrono::steady_clock::now() - g_openedAt > std::chrono::seconds(30);
        } else {
            done = --g_pollsLeft <= 0;
        }
        if (done) g_status = kStatusFinished;
    }
    return g_status;
}

int MsgDialogResultStatus(int& buttonId) {
    std::lock_guard g(g_lock);
    const int status = RefreshStatus();
    buttonId = g_buttonId;
    return status;
}
}

extern "C" {

int APS5_VABI sceMsgDialogInitialize(void) {
 std::lock_guard g(g_lock);
 if (g_status == kStatusNone) g_status = kStatusInitialized;
 APS5_HIT("MSGDIALOG", "sceMsgDialogInitialize");
 return kErrOk;
}
int APS5_VABI sceMsgDialogTerminate(void) {
 std::lock_guard g(g_lock);
 const bool was = g_status != kStatusNone;
 ++g_generation;
 g_status = kStatusNone;
 g_presented = false;
 g_hostBox = false;
 ModalDialogReset_nid_postfix(ModalDialogOwnerMsgDialog);
 return was ? kErrOk : kErrNotInitialized;
}
int APS5_VABI sceMsgDialogOpen(const void* param) {
 if (param == nullptr) return kErrArgNull;
 std::unique_lock g(g_lock);
 if (RefreshStatus() == kStatusRunning) return kErrInvalidState;
 const MsgDialog::ParsedParam parsed = MsgDialog::ParseParam(param);
 Inspect(parsed);
 const std::uint64_t session = ++g_generation;
 ModalDialogRequest hostRequest;
 if (MsgDialog::HostMessageBoxEnabled(std::getenv("ANYPS5_MSG_DIALOG_HOST"), kAppleBuild) && MsgDialog::BuildRequest(parsed, hostRequest)) {
  g_presented = false;
  g_hostBox = true;
  g_status = kStatusRunning;
  g.unlock();
  const auto answer = MsgDialog::ShowHostMessageBox(parsed.text, hostRequest);
  g.lock();
  if (g_status != kStatusRunning || g_generation != session) return kErrOk;
  g_hostBox = false;
  if (answer) {
   const std::size_t fallback = hostRequest.cancel != ModalDialogNoButton ? hostRequest.cancel : 0;
   g_buttonId = MsgDialog::ButtonIdOf(answer->chosen ? *answer->chosen : fallback);
   g_status = kStatusFinished;
   APS5_HIT("MSGDIALOG", "open: buttons=%zu -> host box, button %d", hostRequest.buttons.size(), g_buttonId);
   return kErrOk;
  }
  APS5_HIT("MSGDIALOG", "open: host box unavailable, using the in-game dialog");
 }
 g_hostBox = false;
 g_presented = Present(parsed);
 if (parsed.hasText) APS5_HIT("MSGDIALOG", "open: buttons=%d text=\"%s\" -> %s", parsed.buttonType, MsgDialog::LogText(parsed.text).c_str(), g_presented ? "shown" : "auto answer");
 g_pollsLeft = 2;
 g_openedAt = std::chrono::steady_clock::now();
 g_status = kStatusRunning;
 return kErrOk;
}
int APS5_VABI sceMsgDialogGetStatus(void) {
 return Poll();
}
int APS5_VABI sceMsgDialogUpdateStatus(void) {
 return Poll();
}
int APS5_VABI sceMsgDialogClose(void) {
 std::lock_guard g(g_lock);
 if (RefreshStatus() != kStatusRunning) return kErrNotRunning;
 if (g_presented) {
  ModalDialogClose_nid_postfix(ModalDialogOwnerMsgDialog);
  if (PollPresented() == ModalDialogState::Answered) return kErrNotRunning;
 }
 ++g_generation;
 g_hostBox = false;
 g_status = kStatusFinished;
 return kErrOk;
}
int APS5_VABI sceMsgDialogProgressBarInc(int target, std::uint32_t delta) {
 (void)delta;
 std::lock_guard g(g_lock);
 if (g_status != kStatusRunning || g_mode != kModeProgressBar) return kErrNotRunning;
 if (target != 0) return kErrParam;
 return kErrOk;
}
int APS5_VABI sceMsgDialogProgressBarSetMsg(int target, const char* msg) {
 std::lock_guard g(g_lock);
 if (g_status != kStatusRunning || g_mode != kModeProgressBar) return kErrNotRunning;
 if (target != 0) return kErrParam;
 if (msg == nullptr) return kErrArgNull;
 return kErrOk;
}
int APS5_VABI sceMsgDialogProgressBarSetValue(int target, std::uint32_t rate) {
 std::lock_guard g(g_lock);
 if (g_status != kStatusRunning || g_mode != kModeProgressBar) return kErrNotRunning;
 if (target != 0 || rate > 100) return kErrParam;
 return kErrOk;
}
}

#include "../libSceMsgDialog.native/Result.cpp"
