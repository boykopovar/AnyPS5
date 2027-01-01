#include "prx/libSceMsgDialog/include/Api.hpp"
#include "prx/libSceMsgDialog/include/MsgDialogParam.hpp"
#include "prx/libSceIme/include/ModalDialog.hpp"
#include "SceTypes.hpp"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <cstring>
#include <iterator>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

constexpr int StatusRunning = 2;
constexpr int StatusFinished = 3;
constexpr int ErrNotInitialized = static_cast<int>(0x80B80003u);
constexpr int ErrAlreadyInitialized = static_cast<int>(0x80B80004u);
constexpr int ErrNotFinished = static_cast<int>(0x80B80005u);
constexpr int ErrInvalidState = static_cast<int>(0x80B80006u);
constexpr int ErrParam = static_cast<int>(0x80B8000Au);
constexpr int ErrNotRunning = static_cast<int>(0x80B8000Bu);
constexpr int ErrArgNull = static_cast<int>(0x80B8000Du);

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "msg dialog: %s\n", what);
    std::abort();
}

template <typename TCall>
bool Faults(TCall call, const char* function) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        return std::strstr(message, function) != nullptr && std::strstr(message, "faults on") != nullptr;
    }
    return false;
}

struct UserMessage {
    std::int32_t buttonType;
    std::int32_t pad;
    const char* message;
    const char* const* buttons = nullptr;
};

struct Param {
    std::uint8_t bytes[MsgDialog::ParamBytes] = {};

    Param(std::int32_t mode, const UserMessage* user) {
        std::memcpy(bytes + 0x38, &mode, 4);
        std::memcpy(bytes + 0x40, &user, 8);
    }
};

ModalDialogState Session(std::size_t* chosen = nullptr) {
    std::size_t value = 99;
    const auto state = ModalDialogPoll_nid_postfix(value);
    if (chosen != nullptr) *chosen = value;
    return state;
}

void Results() {
    MsgDialogResult result{};
    Require(sceMsgDialogGetResult(&result) == ErrNotInitialized, "a result before initialize");
    Require(sceMsgDialogInitialize() == 0, "initialize");
    Require(sceMsgDialogInitialize() == ErrAlreadyInitialized, "a second initialize was accepted");
    Require(sceMsgDialogGetResult(&result) == ErrNotFinished, "a result before any dialog");
    Require(sceMsgDialogGetResult(nullptr) == ErrArgNull, "a null result pointer");
    UserMessage focusNo{7, 0, "Delete?"};
    Param focusParam(MsgDialog::ModeUserMsg, &focusNo);
    Require(sceMsgDialogOpen(&focusParam) == 0, "open without a presenter");
    for (int read = 0; read < 3; ++read) Require(sceMsgDialogGetResult(&result) == ErrNotFinished, "a result of a running dialog");
    Require(sceMsgDialogGetStatus() == StatusRunning, "reading the result counted as a status poll");
    Require(sceMsgDialogGetStatus() == StatusFinished, "second poll without a presenter");
    std::memset(&result, 0x5a, sizeof(result));
    Require(sceMsgDialogGetResult(&result) == 0, "the result of a finished dialog");
    Require(result.mode == 0 && result.result == 0 && result.button_id == 2, "a YES_NO_FOCUS_NO dialog without UI did not answer NO with result 0");
    Require(std::all_of(std::begin(result.reserved), std::end(result.reserved), [](char byte) { return byte == 0; }), "the reserved bytes of the result were not cleared");
    Require(Faults([] { sceMsgDialogGetResult(reinterpret_cast<MsgDialogResult*>(0x10)); }, "sceMsgDialogGetResult"), "an unwritable result pointer faults");

    ModalDialogSetPresenter_nid_postfix(true);
    UserMessage yesNo{MsgDialog::ButtonTypeYesNo, 0, "Continue?"};
    Param param(MsgDialog::ModeUserMsg, &yesNo);
    Require(sceMsgDialogOpen(&param) == 0 && Session() == ModalDialogState::Showing, "the dialog was not shown");
    Require(sceMsgDialogGetResult(&result) == ErrNotFinished, "a result of a shown dialog before its answer");
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Next);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
    Require(sceMsgDialogUpdateStatus() == StatusFinished, "an answered dialog did not finish");
    Require(sceMsgDialogGetResult(&result) == 0 && result.button_id == 2, "the picked NO button was not returned");
    Require(sceMsgDialogOpen(&param) == 0 && Session() == ModalDialogState::Showing, "a second dialog was not shown");
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
    Require(sceMsgDialogGetStatus() == StatusFinished, "the second dialog did not finish");
    Require(sceMsgDialogGetResult(&result) == 0 && result.button_id == 1, "the picked YES button was not returned");
    const char* labels[] = {"Save", "Discard"};
    UserMessage custom{9, 0, "Keep changes?", labels};
    Param customParam(MsgDialog::ModeUserMsg, &custom);
    Require(sceMsgDialogOpen(&customParam) == 0 && Session() == ModalDialogState::Showing, "the custom buttons were skipped");
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
    Require(sceMsgDialogGetStatus() == StatusFinished && sceMsgDialogGetResult(&result) == 0 && result.button_id == 1, "the first custom button was not returned");
    Require(sceMsgDialogOpen(&customParam) == 0, "the custom dialog did not reopen");
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Cancel);
    Require(sceMsgDialogGetStatus() == StatusFinished && sceMsgDialogGetResult(&result) == 0 && result.result == 0 && result.button_id == 2, "cancel did not choose the second custom button");
    for (const int buttonType : {7, 8}) {
        UserMessage focusSecond{buttonType, 0, "Delete?"};
        Param secondParam(MsgDialog::ModeUserMsg, &focusSecond);
        Require(sceMsgDialogOpen(&secondParam) == 0 && Session() == ModalDialogState::Showing, "a dialog that focuses the second button was not shown");
        ModalDialogView view;
        Require(ModalDialogReadView_nid_postfix(view) && view.buttons.size() == 2 && !view.buttons[0].selected && view.buttons[1].selected, "the second button was not focused");
        ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
        Require(sceMsgDialogGetStatus() == StatusFinished && sceMsgDialogGetResult(&result) == 0, "missing focused button result");
        if (buttonType == MsgDialog::ButtonTypeOkCancelFocusCancel) {
            Require(result.result == 1 && result.button_id == 0, "confirming Cancel reported a second choice");
        } else {
            Require(result.result == 0 && result.button_id == 2, "confirming No reported a cancellation");
        }
    }
    Require(sceMsgDialogOpen(&param) == 0 && Session() == ModalDialogState::Showing, "a third dialog was not shown");
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Next);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
    Require(sceMsgDialogClose() == ErrNotRunning, "an answered dialog could be closed before its status was read");
    Require(sceMsgDialogGetStatus() == StatusFinished && sceMsgDialogGetResult(&result) == 0 && result.button_id == 2, "closing an answered dialog discarded the picked NO button");
    Require(sceMsgDialogOpen(&focusParam) == 0 && Session() == ModalDialogState::Showing, "open before title close");
    Require(sceMsgDialogClose() == 0, "close unanswered question");
    Require(sceMsgDialogGetResult(&result) == 0 && result.result == 0 && result.button_id == 0, "closing an unanswered question picked the focused button");
    Require(sceMsgDialogTerminate() == 0, "terminate");
    Require(sceMsgDialogGetResult(&result) == ErrNotInitialized, "a result after terminate");
    ModalDialogSetPresenter_nid_postfix(false);
}

void WithoutStatusPoll() {
    ModalDialogSetPresenter_nid_postfix(true);
    Require(sceMsgDialogInitialize() == 0, "initialize without status polls");
    UserMessage notice{MsgDialog::ButtonTypeOk, 0, "Download complete"};
    Param first(MsgDialog::ModeUserMsg, &notice);
    Require(sceMsgDialogOpen(&first) == 0, "open notice");
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);

    UserMessage question{MsgDialog::ButtonTypeYesNo, 0, "Install now?"};
    Param next(MsgDialog::ModeUserMsg, &question);
    Require(sceMsgDialogOpen(&next) == 0, "an acknowledged notice blocked the next question");
    ModalDialogView view;
    Require(ModalDialogReadView_nid_postfix(view) && view.message == u"Install now?", "the question was not shown");
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Next);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
    MsgDialogResult result{};
    Require(sceMsgDialogGetResult(&result) == 0 && result.button_id == MsgDialog::ButtonIdNo, "a confirmed No required a status poll");
    Require(sceMsgDialogGetStatus() == StatusFinished, "the question was still running");
    Require(sceMsgDialogTerminate() == 0, "terminate without status polls");
    ModalDialogSetPresenter_nid_postfix(false);
}

void ClosePreservesConcurrentAnswer() {
    ModalDialogSetPresenter_nid_postfix(true);
    Require(sceMsgDialogInitialize() == 0, "initialize for concurrent close");
    UserMessage yesNo{MsgDialog::ButtonTypeYesNo, 0, "Continue?"};
    Param param(MsgDialog::ModeUserMsg, &yesNo);
    constexpr int rounds = 512;
    std::atomic<bool> confirm{false};
    std::thread player([&] {
        for (int round = 0; round < rounds; ++round) {
            while (!confirm.load()) std::this_thread::yield();
            ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
            confirm.store(false);
        }
    });
    for (int round = 0; round < rounds; ++round) {
        Require(sceMsgDialogOpen(&param) == 0, "open for concurrent close");
        ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Next);
        ModalDialogView view;
        Require(ModalDialogReadView_nid_postfix(view) && view.buttons.size() == 2 && view.buttons[1].selected, "NO was not focused");
        confirm.store(true);
        const int code = sceMsgDialogClose();
        while (confirm.load()) std::this_thread::yield();
        MsgDialogResult result{};
        Require(sceMsgDialogGetResult(&result) == 0, "missing result after concurrent close");
        std::size_t chosen = 0;
        const auto state = Session(&chosen);
        if (state == ModalDialogState::Answered) {
            Require(chosen == 1 && result.button_id == MsgDialog::ButtonIdNo, "concurrent close discarded NO");
            Require(code == ErrNotRunning, "close succeeded after the answer");
        } else {
            Require(state == ModalDialogState::Closed && code == 0 && result.result == 0 && result.button_id == 0, "close lost to late input");
        }
    }
    player.join();
    Require(sceMsgDialogTerminate() == 0, "terminate after concurrent close");
    ModalDialogSetPresenter_nid_postfix(false);
}

void Headless() {
    UserMessage user{MsgDialog::ButtonTypeYesNo, 0, "Continue?"};
    Param param(MsgDialog::ModeUserMsg, &user);
    Require(!ModalDialogHasPresenter_nid_postfix(), "a presenter is registered");
    Require(sceMsgDialogInitialize() == 0, "initialize");
    Require(sceMsgDialogOpen(&param) == 0, "open without a presenter");
    Require(Session() == ModalDialogState::Idle, "a dialog was shown without a presenter");
    Require(sceMsgDialogGetStatus() == StatusRunning, "first poll without a presenter");
    Require(sceMsgDialogGetStatus() == StatusFinished, "second poll without a presenter");
    Require(sceMsgDialogTerminate() == 0, "terminate");
}

void Shown() {
    ModalDialogSetPresenter_nid_postfix(true);
    UserMessage user{MsgDialog::ButtonTypeYesNo, 0, "Continue?"};
    Param param(MsgDialog::ModeUserMsg, &user);
    Require(sceMsgDialogOpen(&param) == 0, "open with a presenter");
    Require(Session() == ModalDialogState::Showing, "the dialog was not shown");
    ModalDialogView view;
    Require(ModalDialogReadView_nid_postfix(view) && view.message == u"Continue?" && view.buttons.size() == 2, "the shown dialog is not the message");
    for (int poll = 0; poll < 5; ++poll) Require(sceMsgDialogGetStatus() == StatusRunning && sceMsgDialogUpdateStatus() == StatusRunning, "a shown dialog finished before it was answered");
    Require(sceMsgDialogOpen(&param) == ErrInvalidState, "a second open was accepted while the dialog ran");
    Require(sceMsgDialogOpen(nullptr) == ErrArgNull, "a null param was not refused before the busy check");
    Require(sceMsgDialogProgressBarInc(0, 10) == ErrNotRunning, "progress bar inc during running user message dialog");
    Require(sceMsgDialogProgressBarSetValue(0, 50) == ErrNotRunning, "progress bar set value during running user message dialog");
    Require(sceMsgDialogProgressBarSetMsg(0, "test") == ErrNotRunning, "progress bar set msg during running user message dialog");
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Next);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
    Require(sceMsgDialogGetStatus() == StatusFinished, "an answered dialog did not finish");
    Require(sceMsgDialogClose() == ErrNotRunning, "a finished dialog could be closed");
    Require(sceMsgDialogOpen(&param) == 0 && Session() == ModalDialogState::Showing, "a new dialog was not shown after the answer");
    Require(sceMsgDialogClose() == 0, "close");
    Require(Session() == ModalDialogState::Closed, "close did not close the session");
    Require(sceMsgDialogGetStatus() == StatusFinished, "a closed dialog is still running");
    Require(sceMsgDialogOpen(&param) == 0 && Session() == ModalDialogState::Showing, "a new dialog was not shown after a close");
    Require(sceMsgDialogTerminate() == 0, "terminate");
    Require(Session() == ModalDialogState::Idle, "terminate left the session");
    Require(sceMsgDialogGetStatus() == 0, "status after terminate");
}

void NotPresented() {
    Require(sceMsgDialogOpen(nullptr) == ErrArgNull && sceMsgDialogGetStatus() == 0, "a null param was not refused");
    UserMessage none{MsgDialog::ButtonTypeNone, 0, "Wait"};
    Param withoutButtons(MsgDialog::ModeUserMsg, &none);
    Require(sceMsgDialogOpen(&withoutButtons) == 0 && Session() == ModalDialogState::Idle, "a dialog without buttons was shown");
    Require(sceMsgDialogGetStatus() == StatusRunning && sceMsgDialogGetStatus() == StatusFinished, "a dialog without buttons did not finish on the second poll");
    UserMessage user{MsgDialog::ButtonTypeOk, 0, "Progress"};
    Param progress(MsgDialog::ModeProgressBar, &user);
    Require(sceMsgDialogProgressBarInc(0, 10) == ErrNotRunning, "ProgressBarInc when not running");
    Require(sceMsgDialogProgressBarSetValue(0, 50) == ErrNotRunning, "ProgressBarSetValue when not running");
    Require(sceMsgDialogProgressBarSetMsg(0, "test") == ErrNotRunning, "ProgressBarSetMsg when not running");
    Require(sceMsgDialogOpen(&progress) == 0 && Session() == ModalDialogState::Idle, "a progress bar was shown");
    Require(sceMsgDialogProgressBarSetValue(1, 50) == ErrParam, "ProgressBarSetValue invalid target");
    Require(sceMsgDialogProgressBarSetValue(0, 101) == ErrParam, "ProgressBarSetValue rate > 100");
    Require(sceMsgDialogProgressBarSetValue(0, 100) == 0, "ProgressBarSetValue rate == 100");
    Require(sceMsgDialogProgressBarSetValue(0, 50) == 0, "ProgressBarSetValue valid");
    Require(sceMsgDialogProgressBarInc(1, 10) == ErrParam, "ProgressBarInc invalid target");
    Require(sceMsgDialogProgressBarInc(0, 10) == 0, "ProgressBarInc valid");
    Require(sceMsgDialogProgressBarSetMsg(1, "test") == ErrParam, "ProgressBarSetMsg invalid target");
    Require(sceMsgDialogProgressBarSetMsg(0, nullptr) == ErrArgNull, "ProgressBarSetMsg null msg");
    Require(sceMsgDialogProgressBarSetMsg(0, "test") == 0, "ProgressBarSetMsg valid");
    Require(sceMsgDialogClose() == 0, "close of the progress bar");
    Param system(MsgDialog::ModeSystemMsg, &user);
    Require(sceMsgDialogOpen(&system) == 0 && Session() == ModalDialogState::Idle, "a system message was shown");
    Require(sceMsgDialogGetStatus() == StatusRunning && sceMsgDialogGetStatus() == StatusFinished, "a system message did not finish on the second poll");
    UserMessage busy{MsgDialog::ButtonTypeOk, 0, "Other"};
    ModalDialogRequest other;
    other.message = u"Other";
    other.buttons = {u"OK"};
    Require(ModalDialogOpen_nid_postfix(other), "the session did not open");
    Param param(MsgDialog::ModeUserMsg, &busy);
    Require(sceMsgDialogOpen(&param) == 0, "open while another dialog is showing");
    Require(sceMsgDialogGetStatus() == StatusRunning && sceMsgDialogGetStatus() == StatusFinished, "a dialog refused by the session did not finish on the second poll");
    ModalDialogReset_nid_postfix();
}

void OtherLibraryDialog() {
    ModalDialogSetPresenter_nid_postfix(true);
    ModalDialogRequest other;
    other.owner = ModalDialogOwnerErrorDialog;
    other.message = u"Error";
    other.buttons = {u"OK"};
    Require(ModalDialogOpen_nid_postfix(other), "the other library's dialog did not open");
    Require(sceMsgDialogInitialize() == 0, "initialize");
    Require(sceMsgDialogTerminate() == 0, "terminate");
    std::size_t chosen = 0;
    Require(ModalDialogPoll_nid_postfix(chosen, ModalDialogOwnerErrorDialog) == ModalDialogState::Showing && ModalDialogCapturesInput_nid_postfix(), "terminating libSceMsgDialog ended another library's dialog");
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
    Require(ModalDialogPoll_nid_postfix(chosen, ModalDialogOwnerErrorDialog) == ModalDialogState::Answered && chosen == 0, "the other library's dialog was not answerable");
    ModalDialogReset_nid_postfix();
    ModalDialogSetPresenter_nid_postfix(false);
}

void WithoutFlips() {
    ModalDialogSetPresenter_nid_postfix(true);
    ModalDialogSetShowTimeout_nid_postfix(40);
    UserMessage user{MsgDialog::ButtonTypeYesNoFocusNo, 0, "Continue?"};
    Param param(MsgDialog::ModeUserMsg, &user);
    Require(sceMsgDialogOpen(&param) == 0, "open without flips");
    Require(sceMsgDialogGetStatus() == StatusRunning, "the dialog finished before the bound");
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    Require(sceMsgDialogGetStatus() == StatusFinished, "a dialog that was never drawn kept the title waiting");
    Require(!ModalDialogCapturesInput_nid_postfix() && Session() == ModalDialogState::Unshown, "an undrawn dialog still holds the session");
    Require(sceMsgDialogOpen(&param) == 0 && sceMsgDialogUpdateStatus() == StatusRunning, "a new dialog was refused after the bound");
    ModalDialogView view;
    Require(ModalDialogReadView_nid_postfix(view), "the new dialog was not drawn");
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    Require(sceMsgDialogGetStatus() == StatusRunning, "a drawn dialog finished without an answer");
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
    Require(sceMsgDialogGetStatus() == StatusFinished, "a drawn dialog could not be answered after the bound");
    Require(sceMsgDialogTerminate() == 0, "terminate");
    ModalDialogSetShowTimeout_nid_postfix(ModalDialogShowTimeoutMilliseconds);
    ModalDialogSetPresenter_nid_postfix(false);
}

void LogTextSanitization() {
    const std::string utf8 = "Caf\xC3\xA9 \xE4\xB8\xAD \xF0\x9F\x98\x80";
    Require(MsgDialog::LogText(utf8) == utf8, "valid multi-byte UTF-8 text was not preserved");

    const std::string controls = std::string("a\0b\x01\x1F\n~\x7F", 8);
    Require(MsgDialog::LogText(controls) == "a?b??\n~?", "ASCII control bytes or DEL were not sanitized");

    const std::string splitAt159 = std::string(159, 'a') + "\xC3\xA9";
    Require(MsgDialog::LogText(splitAt159) == std::string(159, 'a'), "truncation at 160 bytes split a 2-byte UTF-8 character");

    const std::string fitAt160 = std::string(158, 'a') + "\xC3\xA9";
    Require(MsgDialog::LogText(fitAt160) == fitAt160, "2-byte UTF-8 character fitting in 160 bytes was truncated");

    const std::string split3At158 = std::string(158, 'a') + "\xE4\xB8\xAD";
    Require(MsgDialog::LogText(split3At158) == std::string(158, 'a'), "truncation at 160 bytes split a 3-byte UTF-8 character");

    const std::string invalidBytes = "ok\xFF\x80\xC0\xAF\xE0\x9F\xBF\xED\xA0\x80\xF0\x8F\xBF\xBF\xF4\x90\x80\x80!";
    Require(MsgDialog::LogText(invalidBytes) == "ok??????????????????!", "invalid UTF-8 bytes were not replaced with '?'");
}

}

int main() {
    Results();
    WithoutStatusPoll();
    ClosePreservesConcurrentAnswer();
    Headless();
    Shown();
    NotPresented();
    WithoutFlips();
    OtherLibraryDialog();
    LogTextSanitization();
    ModalDialogSetPresenter_nid_postfix(false);
}