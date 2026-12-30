#include "prx/libSceMsgDialog.native/libSceMsgDialog.native.hpp"
#include "prx/libSceCommonDialog/CommonDialog.hpp"
#include "prx/libSceMsgDialog/include/MsgDialogRequest.hpp"
#include "prx/libSceIme/include/ModalDialog.hpp"
#include <cstdint>
#include <cstddef>
#include <mutex>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

namespace {
std::mutex g_mutex;
int g_status = COMMON_DIALOG_STATUS_NONE;
bool g_presented = false;
MsgDialog::Choice g_choice;

void Refresh() {
    if (g_status != COMMON_DIALOG_STATUS_RUNNING || !g_presented) return;
    std::size_t chosen = 0;
    const ModalDialogState state = ModalDialogPoll_nid_postfix(chosen, ModalDialogOwnerMsgDialog);
    if (state == ModalDialogState::Showing) return;
    if (state == ModalDialogState::Answered) g_choice.index = chosen;
    g_presented = false;
    g_status = COMMON_DIALOG_STATUS_FINISHED;
}

int Status() {
    std::lock_guard lock(g_mutex);
    Refresh();
    return g_status;
}

int MsgDialogResultStatus(MsgDialog::Choice& choice) {
    std::lock_guard lock(g_mutex);
    Refresh();
    choice = g_choice;
    return g_status;
}
}

extern "C" {

int SceMsgDialogNativeModuleLoaded_nid_no_patch = 1;

int APS5_VABI sceMsgDialogClose(void) {
    std::lock_guard lock(g_mutex);
    Refresh();
    if (g_status != COMMON_DIALOG_STATUS_RUNNING) return COMMON_DIALOG_ERROR_NOT_RUNNING;
    if (g_presented) {
        ModalDialogClose_nid_postfix(ModalDialogOwnerMsgDialog);
        std::size_t chosen = 0;
        const ModalDialogState state = ModalDialogPoll_nid_postfix(chosen, ModalDialogOwnerMsgDialog);
        g_presented = false;
        if (state == ModalDialogState::Answered) {
            g_choice.index = chosen;
            g_status = COMMON_DIALOG_STATUS_FINISHED;
            return COMMON_DIALOG_ERROR_NOT_RUNNING;
        }
    }
    g_choice.index = ModalDialogNoButton;
    g_status = COMMON_DIALOG_STATUS_FINISHED;
    return 0;
}

int APS5_VABI sceMsgDialogInitialize(void) {
    std::lock_guard lock(g_mutex);
    if (g_status != COMMON_DIALOG_STATUS_NONE) return COMMON_DIALOG_ERROR_ALREADY_INITIALIZED;
    g_status = COMMON_DIALOG_STATUS_INITIALIZED;
    g_presented = false;
    g_choice = {};
    return 0;
}

int APS5_VABI sceMsgDialogOpen(const void* param) {
    std::lock_guard lock(g_mutex);
    if (g_status == COMMON_DIALOG_STATUS_NONE) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
    if (param == nullptr) return COMMON_DIALOG_ERROR_ARG_NULL;
    if (g_presented) ModalDialogClose_nid_postfix(ModalDialogOwnerMsgDialog);
    ModalDialogRequest request;
    const auto parsed = MsgDialog::ParseParam(param);
    bool presented = MsgDialog::BuildRequest(parsed, request);
    request.owner = ModalDialogOwnerMsgDialog;
    presented = presented && ModalDialogOpen_nid_postfix(request);
    g_choice = {parsed.buttonType, MsgDialog::InitialFocus(parsed.buttonType)};
    g_presented = presented;
    g_status = presented ? COMMON_DIALOG_STATUS_RUNNING : COMMON_DIALOG_STATUS_FINISHED;
    return 0;
}

int APS5_VABI sceMsgDialogTerminate(void) {
    std::lock_guard lock(g_mutex);
    if (g_status == COMMON_DIALOG_STATUS_NONE) return COMMON_DIALOG_ERROR_NOT_INITIALIZED;
    g_status = COMMON_DIALOG_STATUS_NONE;
    g_presented = false;
    g_choice = {};
    ModalDialogReset_nid_postfix(ModalDialogOwnerMsgDialog);
    return 0;
}

int APS5_VABI sceMsgDialogUpdateStatus(void) {
    return Status();
}

int APS5_VABI sceMsgDialogProgressBarInc(int target, std::uint32_t delta) {
    (void)target;
    (void)delta;
    return Status() == COMMON_DIALOG_STATUS_RUNNING ? 0 : COMMON_DIALOG_ERROR_NOT_RUNNING;
}

int APS5_VABI sceMsgDialogProgressBarSetMsg(int target, const char* msg) {
    (void)target;
    (void)msg;
    return Status() == COMMON_DIALOG_STATUS_RUNNING ? 0 : COMMON_DIALOG_ERROR_NOT_RUNNING;
}

int APS5_VABI sceMsgDialogProgressBarSetValue(int target, std::uint32_t rate) {
    (void)target;
    (void)rate;
    return Status() == COMMON_DIALOG_STATUS_RUNNING ? 0 : COMMON_DIALOG_ERROR_NOT_RUNNING;
}

int APS5_VABI sceMsgDialogGetStatus(void) {
    return Status();
}

}

#include "Result.cpp"
