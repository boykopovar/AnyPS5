#include "prx/libSceMsgDialog/include/Api.hpp"
#include "prx/libSceMsgDialog/include/HostMessageBox.hpp"
#include "prx/libSceMsgDialog/include/MsgDialogParam.hpp"
#include "prx/libSceIme/include/ModalDialog.hpp"
#include "SceTypes.hpp"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>

namespace {

constexpr int StatusNone = 0;
constexpr int StatusInitialized = 1;
constexpr int StatusRunning = 2;
constexpr int StatusFinished = 3;
constexpr int ErrNotInitialized = static_cast<int>(0x80B80003u);
constexpr int ErrNotFinished = static_cast<int>(0x80B80005u);
constexpr int ErrInvalidState = static_cast<int>(0x80B80006u);

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "msg dialog host box lifecycle: %s\n", message);
    std::abort();
}

struct UserMessage {
    std::int32_t buttonType;
    std::int32_t pad;
    const char* message;
};

struct Param {
    std::uint8_t bytes[MsgDialog::ParamBytes] = {};

    explicit Param(std::int32_t buttonType, const char* text = "Continue?") {
        const std::int32_t mode = MsgDialog::ModeUserMsg;
        user = {buttonType, 0, text};
        const UserMessage* pointer = &user;
        std::memcpy(bytes + 0x38, &mode, 4);
        std::memcpy(bytes + 0x40, &pointer, 8);
    }

    UserMessage user{};
};

struct HostBoxGate {
    std::mutex mutex;
    std::condition_variable changed;
    bool block = false;
    bool entered = false;
    bool release = false;
    std::optional<MsgDialog::HostBoxAnswer> answer;
};

HostBoxGate gate;

void ResetGate(std::optional<MsgDialog::HostBoxAnswer> nextAnswer) {
    std::lock_guard lock(gate.mutex);
    gate.block = true;
    gate.entered = false;
    gate.release = false;
    gate.answer = nextAnswer;
}

void WaitEntered() {
    std::unique_lock lock(gate.mutex);
    gate.changed.wait(lock, [] { return gate.entered; });
}

void ReleaseGate() {
    {
        std::lock_guard lock(gate.mutex);
        gate.release = true;
    }
    gate.changed.notify_all();
}

void EnableHostBoxEnv() {
#ifdef _WIN32
    Require(_putenv("ANYPS5_MSG_DIALOG_HOST=1") == 0, "set ANYPS5_MSG_DIALOG_HOST");
#else
    Require(setenv("ANYPS5_MSG_DIALOG_HOST", "1", 1) == 0, "set ANYPS5_MSG_DIALOG_HOST");
#endif
}

void DisableHostBoxEnv() {
#ifdef _WIN32
    Require(_putenv("ANYPS5_MSG_DIALOG_HOST=0") == 0, "unset ANYPS5_MSG_DIALOG_HOST");
#else
    Require(setenv("ANYPS5_MSG_DIALOG_HOST", "0", 1) == 0, "unset ANYPS5_MSG_DIALOG_HOST");
#endif
}

ModalDialogState PollSession(std::size_t* chosen = nullptr) {
    std::size_t value = 99;
    const ModalDialogState state = ModalDialogPoll_nid_postfix(value, ModalDialogOwnerMsgDialog);
    if (chosen != nullptr) *chosen = value;
    return state;
}

void ResetAll() {
    sceMsgDialogTerminate();
    ModalDialogReset_nid_postfix(ModalDialogOwnerMsgDialog);
    ModalDialogSetPresenter_nid_postfix(true);
    EnableHostBoxEnv();
}

}

namespace MsgDialog {

std::optional<HostBoxAnswer> ShowHostMessageBox(std::string_view, const ModalDialogRequest&) {
    std::unique_lock lock(gate.mutex);
    gate.entered = true;
    gate.changed.notify_all();
    if (gate.block) {
        gate.changed.wait(lock, [] { return gate.release; });
    }
    return gate.answer;
}

}

namespace {

void TestUninterrupted() {
    ResetAll();
    Require(sceMsgDialogInitialize() == 0, "init uninterrupted");
    Param yesNo(MsgDialog::ButtonTypeYesNo);

    ResetGate(MsgDialog::HostBoxAnswer{1});
    ReleaseGate();
    Require(sceMsgDialogOpen(&yesNo) == 0, "open answered host box");
    MsgDialogResult result{};
    Require(sceMsgDialogGetStatus() == StatusFinished, "answered host box finishes");
    Require(sceMsgDialogGetResult(&result) == 0 && result.button_id == 2, "answered host box returns No");

    ResetGate(MsgDialog::HostBoxAnswer{std::nullopt});
    ReleaseGate();
    Require(sceMsgDialogOpen(&yesNo) == 0, "open cancelled host box");
    Require(sceMsgDialogGetStatus() == StatusFinished, "cancelled host box finishes");
    Require(sceMsgDialogGetResult(&result) == 0 && result.button_id == 2, "cancelled host box uses cancel button");

    ResetGate(std::nullopt);
    ReleaseGate();
    Require(sceMsgDialogOpen(&yesNo) == 0, "open unavailable host box");
    Require(sceMsgDialogGetStatus() == StatusRunning && PollSession() == ModalDialogState::Showing, "unavailable host box falls back to overlay");
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Next);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
    Require(sceMsgDialogGetStatus() == StatusFinished && sceMsgDialogGetResult(&result) == 0 && result.button_id == 2, "fallback overlay answer");
    Require(sceMsgDialogTerminate() == 0, "term uninterrupted");
}

void RequireWaitingState(const Param& param, const char* label) {
    Require(sceMsgDialogGetStatus() == StatusRunning, label);
    Require(sceMsgDialogUpdateStatus() == StatusRunning, label);
    MsgDialogResult result{};
    Require(sceMsgDialogGetResult(&result) == ErrNotFinished, label);
    Require(sceMsgDialogOpen(&param) == ErrInvalidState, label);
}

void TestTerminateDuringHostBox(std::optional<MsgDialog::HostBoxAnswer> answer, const char* label) {
    ResetAll();
    Require(sceMsgDialogInitialize() == 0, label);
    Param yesNo(MsgDialog::ButtonTypeYesNo);
    ResetGate(answer);
    int openResult = -1;
    std::thread opener([&] { openResult = sceMsgDialogOpen(&yesNo); });
    WaitEntered();
    RequireWaitingState(yesNo, label);
    Require(sceMsgDialogTerminate() == 0, label);
    ReleaseGate();
    opener.join();
    Require(openResult == 0, label);
    Require(sceMsgDialogGetStatus() == StatusNone, "terminated dialog must not be resurrected by host box return");
    MsgDialogResult result{};
    Require(sceMsgDialogGetResult(&result) == ErrNotInitialized, "terminated dialog result must remain uninitialized");
    Require(PollSession() == ModalDialogState::Idle, "terminated dialog must not open overlay after host box return");
}

void TestCloseDuringHostBox(std::int32_t buttonType, int expectedButtonId, std::optional<MsgDialog::HostBoxAnswer> answer, const char* label) {
    ResetAll();
    Require(sceMsgDialogInitialize() == 0, label);
    Param param(buttonType);
    ResetGate(answer);
    int openResult = -1;
    std::thread opener([&] { openResult = sceMsgDialogOpen(&param); });
    WaitEntered();
    RequireWaitingState(param, label);
    Require(sceMsgDialogClose() == 0, label);
    ReleaseGate();
    opener.join();
    Require(openResult == 0, label);
    Require(sceMsgDialogGetStatus() == StatusFinished, "closed dialog must stay finished after host box return");
    MsgDialogResult result{};
    Require(sceMsgDialogGetResult(&result) == 0 && result.button_id == expectedButtonId, "closed dialog must keep button id after host box return");
    Require(PollSession() == ModalDialogState::Idle, "closed dialog must not open overlay after host box return");
}

void TestTerminateInitDuringHostBox(std::optional<MsgDialog::HostBoxAnswer> answer, const char* label) {
    ResetAll();
    Require(sceMsgDialogInitialize() == 0, label);
    Param yesNo(MsgDialog::ButtonTypeYesNo);
    ResetGate(answer);
    int openResult = -1;
    std::thread opener([&] { openResult = sceMsgDialogOpen(&yesNo); });
    WaitEntered();
    RequireWaitingState(yesNo, label);
    Require(sceMsgDialogTerminate() == 0, label);
    Require(sceMsgDialogInitialize() == 0, label);
    ReleaseGate();
    opener.join();
    Require(openResult == 0, label);
    Require(sceMsgDialogGetStatus() == StatusInitialized, "reinitialized dialog must stay initialized after stale host box return");
    MsgDialogResult result{};
    Require(sceMsgDialogGetResult(&result) == ErrNotFinished, "reinitialized dialog result must remain not finished");
    Require(PollSession() == ModalDialogState::Idle, "reinitialized dialog must not open overlay after stale host box return");
}

void TestReplacementDuringHostBox(bool viaTerminate, std::optional<MsgDialog::HostBoxAnswer> answer, const char* label) {
    ResetAll();
    Require(sceMsgDialogInitialize() == 0, label);
    Param first(MsgDialog::ButtonTypeYesNo, "First?");
    Param second(MsgDialog::ButtonTypeOk, "Second?");
    ResetGate(answer);
    int firstOpenResult = -1;
    std::thread opener([&] { firstOpenResult = sceMsgDialogOpen(&first); });
    WaitEntered();
    RequireWaitingState(first, label);
    if (viaTerminate) {
        Require(sceMsgDialogTerminate() == 0, label);
        Require(sceMsgDialogInitialize() == 0, label);
    } else {
        Require(sceMsgDialogClose() == 0, label);
    }
    DisableHostBoxEnv();
    Require(sceMsgDialogOpen(&second) == 0, label);
    Require(PollSession() == ModalDialogState::Showing, label);
    ReleaseGate();
    opener.join();
    Require(firstOpenResult == 0, label);
    Require(sceMsgDialogGetStatus() == StatusRunning, "replacement dialog must stay running after stale host box return");
    ModalDialogView view{};
    Require(ModalDialogReadView_nid_postfix(view) && view.message == u"Second?" && view.buttons.size() == 1, "replacement overlay must remain intact");
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
    MsgDialogResult result{};
    Require(sceMsgDialogGetStatus() == StatusFinished && sceMsgDialogGetResult(&result) == 0 && result.button_id == MsgDialog::ButtonIdOk, "replacement dialog answer must not be clobbered");
    Require(sceMsgDialogTerminate() == 0, label);
}

}

int main() {
    TestUninterrupted();
    TestTerminateDuringHostBox(MsgDialog::HostBoxAnswer{1}, "terminate while host box answered");
    TestTerminateDuringHostBox(MsgDialog::HostBoxAnswer{std::nullopt}, "terminate while host box cancelled");
    TestTerminateDuringHostBox(std::nullopt, "terminate while host box unavailable");
    TestCloseDuringHostBox(MsgDialog::ButtonTypeYesNoFocusNo, MsgDialog::ButtonIdNo, MsgDialog::HostBoxAnswer{0}, "close focus-no while host box answered");
    TestCloseDuringHostBox(MsgDialog::ButtonTypeYesNo, MsgDialog::ButtonIdOk, MsgDialog::HostBoxAnswer{1}, "close yes-no while host box answered");
    TestCloseDuringHostBox(MsgDialog::ButtonTypeYesNoFocusNo, MsgDialog::ButtonIdNo, MsgDialog::HostBoxAnswer{std::nullopt}, "close while host box cancelled");
    TestCloseDuringHostBox(MsgDialog::ButtonTypeYesNoFocusNo, MsgDialog::ButtonIdNo, std::nullopt, "close while host box unavailable");
    TestTerminateInitDuringHostBox(MsgDialog::HostBoxAnswer{1}, "terminate and init while host box answered");
    TestTerminateInitDuringHostBox(std::nullopt, "terminate and init while host box unavailable");
    TestReplacementDuringHostBox(true, MsgDialog::HostBoxAnswer{1}, "terminate and reopen while host box answered");
    TestReplacementDuringHostBox(true, std::nullopt, "terminate and reopen while host box unavailable");
    TestReplacementDuringHostBox(false, MsgDialog::HostBoxAnswer{1}, "close and reopen while host box answered");
    TestReplacementDuringHostBox(false, std::nullopt, "close and reopen while host box unavailable");
    ModalDialogSetPresenter_nid_postfix(false);
    return 0;
}
