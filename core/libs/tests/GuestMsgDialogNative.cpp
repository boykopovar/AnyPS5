#include "prx/libSceMsgDialog.native/libSceMsgDialog.native.hpp"
#include "prx/libSceMsgDialog/include/MsgDialogParam.hpp"
#include "prx/libSceIme/include/ModalDialog.hpp"
#include "prx/libSceIme/include/PsnDialogNotice.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <chrono>
#include <cstring>
#include <stdexcept>
#include <thread>

extern "C" {
extern int SceMsgDialogNativeModuleLoaded_nid_no_patch;

}

namespace {

void Require(bool value) { if (!value) std::abort(); }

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

void ClobberErrno(std::uintptr_t, std::size_t) {
    errno = 99;
}

constexpr int kStatusInitialized = 1;
constexpr int kStatusFinished = 3;
constexpr int kErrAlreadyInitialized = static_cast<int>(0x80B80004u);
constexpr int kErrNotInitialized = static_cast<int>(0x80B80003u);
constexpr int kErrNotFinished = static_cast<int>(0x80B80005u);
constexpr int kErrNotRunning = static_cast<int>(0x80B8000Bu);
constexpr int kErrArgNull = static_cast<int>(0x80B8000Du);
constexpr int kButtonIdOk = 1;
constexpr int kButtonIdNo = 2;
constexpr int kStatusRunning = 2;
constexpr int kRaceRounds = 100000;

struct UserMessage {
    std::int32_t buttonType;
    std::int32_t pad;
    const char* message;
    const char* const* buttons = nullptr;
};

struct UserParam {
    std::uint8_t bytes[MsgDialog::ParamBytes] = {};

    UserParam(std::int32_t mode, const UserMessage* user) {
        std::memcpy(bytes + 0x38, &mode, 4);
        std::memcpy(bytes + 0x40, &user, 8);
    }
};

ModalDialogState Session() {
    std::size_t chosen = 0;
    return ModalDialogPoll_nid_postfix(chosen);
}

void CustomButtons() {
    char first[] = "Retry";
    const char* labels[] = {first, "Arrêter"};
    UserMessage message{9, 0, "Continue?", labels};
    UserParam param(MsgDialog::ModeUserMsg, &message);
    MsgDialogResult result{};
    ModalDialogSetPresenter_nid_postfix(true);
    Require(sceMsgDialogInitialize() == 0);
    Require(sceMsgDialogOpen(&param) == 0 && sceMsgDialogGetStatus() == kStatusRunning);
    first[0] = 'X';
    ModalDialogView view;
    Require(ModalDialogReadView_nid_postfix(view) && view.buttons.size() == 2);
    Require(view.buttons[0].label == u"Retry" && view.buttons[0].selected);
    Require(view.buttons[1].label == u"Arrêter" && !view.buttons[1].selected);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Next);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
    Require(sceMsgDialogGetStatus() == kStatusFinished);
    Require(sceMsgDialogGetResult(&result) == 0 && result.button_id == 2);
    labels[1] = nullptr;
    Require(sceMsgDialogOpen(&param) == 0 && sceMsgDialogGetStatus() == kStatusFinished);
    Require(sceMsgDialogGetResult(&result) == 0 && result.button_id == 1);
    Require(sceMsgDialogTerminate() == 0);
    ModalDialogSetPresenter_nid_postfix(false);
}

void CancelAndFallbacks() {
    MsgDialogResult result{};
    UserMessage yesNo{MsgDialog::ButtonTypeYesNo, 0, "Continue?"};
    UserParam param(MsgDialog::ModeUserMsg, &yesNo);
    ModalDialogSetPresenter_nid_postfix(true);
    Require(sceMsgDialogInitialize() == 0);
    Require(sceMsgDialogOpen(&param) == 0);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Cancel);
    Require(sceMsgDialogGetStatus() == kStatusFinished);
    Require(sceMsgDialogGetResult(&result) == 0 && result.button_id == kButtonIdNo);

    UserMessage okCancel{MsgDialog::ButtonTypeOkCancel, 0, "Apply changes?"};
    UserParam apply(MsgDialog::ModeUserMsg, &okCancel);
    Require(sceMsgDialogOpen(&apply) == 0);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Cancel);
    Require(sceMsgDialogGetStatus() == kStatusFinished);
    Require(sceMsgDialogGetResult(&result) == 0 && result.result == 1 && result.button_id == 0);

    UserMessage okOnly{MsgDialog::ButtonTypeOk, 0, "Saved"};
    UserParam okParam(MsgDialog::ModeUserMsg, &okOnly);
    Require(sceMsgDialogOpen(&okParam) == 0 && sceMsgDialogGetStatus() == kStatusRunning);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Cancel);
    Require(sceMsgDialogGetStatus() == kStatusFinished);
    Require(sceMsgDialogGetResult(&result) == 0 && result.result == 0 && result.button_id == kButtonIdOk);

    UserMessage none{MsgDialog::ButtonTypeNone, 0, "Wait"};
    UserParam noneParam(MsgDialog::ModeUserMsg, &none);
    Require(sceMsgDialogOpen(&noneParam) == 0 && sceMsgDialogGetStatus() == kStatusFinished && Session() != ModalDialogState::Showing);
    UserParam progress(MsgDialog::ModeProgressBar, &yesNo);
    Require(sceMsgDialogOpen(&progress) == 0 && sceMsgDialogGetStatus() == kStatusFinished && Session() != ModalDialogState::Showing);
    UserParam system(MsgDialog::ModeSystemMsg, &yesNo);
    Require(sceMsgDialogOpen(&system) == 0 && sceMsgDialogGetStatus() == kStatusFinished && Session() != ModalDialogState::Showing);
    result = MsgDialogResult{};
    errno = 71;
    Require(sceMsgDialogGetResult(&result) == 0 && result.button_id == kButtonIdOk && errno == 71);
    errno = 71;
    Require(Faults([] { sceMsgDialogGetResult(reinterpret_cast<MsgDialogResult*>(0x10)); }, "sceMsgDialogGetResult") && errno == 71);
    Require(sceMsgDialogGetResult(nullptr) == kErrArgNull);

    UserMessage missing{MsgDialog::ButtonTypeYesNoFocusNo, 0, nullptr};
    UserParam missingParam(MsgDialog::ModeUserMsg, &missing);
    Require(sceMsgDialogOpen(&missingParam) == 0 && sceMsgDialogGetStatus() == kStatusFinished);
    Require(sceMsgDialogGetResult(&result) == 0 && result.result == 0 && result.button_id == kButtonIdNo);
    missing.buttonType = MsgDialog::ButtonTypeOkCancelFocusCancel;
    Require(sceMsgDialogOpen(&missingParam) == 0 && sceMsgDialogGetStatus() == kStatusFinished);
    Require(sceMsgDialogGetResult(&result) == 0 && result.result == 1 && result.button_id == 0);

    ModalDialogSetPresenter_nid_postfix(false);
    UserMessage focusNo{MsgDialog::ButtonTypeYesNoFocusNo, 0, "Delete?"};
    UserParam focusParam(MsgDialog::ModeUserMsg, &focusNo);
    Require(sceMsgDialogOpen(&focusParam) == 0 && sceMsgDialogGetStatus() == kStatusFinished && Session() != ModalDialogState::Showing);
    Require(sceMsgDialogGetResult(&result) == 0 && result.result == 0 && result.button_id == kButtonIdNo);
    UserMessage focusCancel{MsgDialog::ButtonTypeOkCancelFocusCancel, 0, "Replace?"};
    UserParam cancelParam(MsgDialog::ModeUserMsg, &focusCancel);
    Require(sceMsgDialogOpen(&cancelParam) == 0 && sceMsgDialogGetStatus() == kStatusFinished);
    Require(sceMsgDialogGetResult(&result) == 0 && result.result == 1 && result.button_id == 0);
    Require(sceMsgDialogTerminate() == 0);
}

void CloseAndTerminate() {
    MsgDialogResult result{};
    UserMessage yesNo{MsgDialog::ButtonTypeYesNo, 0, "Continue?"};
    UserParam param(MsgDialog::ModeUserMsg, &yesNo);
    ModalDialogSetPresenter_nid_postfix(true);
    Require(sceMsgDialogInitialize() == 0);
    Require(sceMsgDialogOpen(&param) == 0 && Session() == ModalDialogState::Showing);
    Require(sceMsgDialogClose() == 0);
    Require(Session() == ModalDialogState::Closed);
    Require(sceMsgDialogGetStatus() == kStatusFinished);
    Require(sceMsgDialogClose() == kErrNotRunning);
    Require(sceMsgDialogGetResult(&result) == 0 && result.result == 0 && result.button_id == 0);

    Require(sceMsgDialogOpen(&param) == 0 && Session() == ModalDialogState::Showing);
    UserMessage okOnly{MsgDialog::ButtonTypeOk, 0, "Saved"};
    UserParam okParam(MsgDialog::ModeUserMsg, &okOnly);
    Require(sceMsgDialogOpen(&okParam) == 0 && Session() == ModalDialogState::Showing);
    ModalDialogView view;
    Require(ModalDialogReadView_nid_postfix(view) && view.message == u"Saved" && view.buttons.size() == 1);
    Require(sceMsgDialogGetStatus() == kStatusRunning);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
    Require(sceMsgDialogGetStatus() == kStatusFinished);

    Require(sceMsgDialogOpen(&param) == 0 && Session() == ModalDialogState::Showing);
    Require(sceMsgDialogProgressBarInc(0, 10) == 0);
    Require(sceMsgDialogProgressBarSetMsg(0, "progress") == 0);
    Require(sceMsgDialogProgressBarSetValue(0, 50) == 0);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Next);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
    Require(sceMsgDialogProgressBarInc(0, 10) == kErrNotRunning);
    Require(sceMsgDialogProgressBarSetMsg(0, "progress") == kErrNotRunning);
    Require(sceMsgDialogProgressBarSetValue(0, 50) == kErrNotRunning);
    Require(sceMsgDialogGetStatus() == kStatusFinished);
    result = MsgDialogResult{};
    Require(sceMsgDialogGetResult(&result) == 0 && result.button_id == kButtonIdNo);

    Require(sceMsgDialogOpen(&param) == 0 && Session() == ModalDialogState::Showing);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Next);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
    Require(sceMsgDialogClose() == kErrNotRunning);
    Require(sceMsgDialogGetStatus() == kStatusFinished);
    result = MsgDialogResult{};
    Require(sceMsgDialogGetResult(&result) == 0 && result.button_id == kButtonIdNo);

    Require(sceMsgDialogOpen(&param) == 0 && Session() == ModalDialogState::Showing);
    Require(sceMsgDialogTerminate() == 0);
    Require(Session() == ModalDialogState::Idle);
    Require(!ModalDialogCapturesInput_nid_postfix());
    ModalDialogSetPresenter_nid_postfix(false);
}

void OtherLibraryDialog() {
    ModalDialogSetPresenter_nid_postfix(true);
    ModalDialogRequest other;
    other.owner = ModalDialogOwnerErrorDialog;
    other.message = u"Error";
    other.buttons = {u"OK"};
    Require(ModalDialogOpen_nid_postfix(other));
    Require(sceMsgDialogInitialize() == 0);
    Require(sceMsgDialogTerminate() == 0);
    std::size_t chosen = 0;
    Require(ModalDialogPoll_nid_postfix(chosen, ModalDialogOwnerErrorDialog) == ModalDialogState::Showing && ModalDialogCapturesInput_nid_postfix());
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
    Require(ModalDialogPoll_nid_postfix(chosen, ModalDialogOwnerErrorDialog) == ModalDialogState::Answered && chosen == 0);

    UserMessage yesNo{MsgDialog::ButtonTypeYesNo, 0, "Continue?"};
    UserParam param(MsgDialog::ModeUserMsg, &yesNo);
    ModalDialogReset_nid_postfix();
    Require(sceMsgDialogInitialize() == 0);
    Require(sceMsgDialogOpen(&param) == 0 && Session() == ModalDialogState::Showing);
    ModalDialogReset_nid_postfix(ModalDialogOwnerErrorDialog);
    Require(Session() == ModalDialogState::Showing && sceMsgDialogGetStatus() == kStatusRunning);
    Require(sceMsgDialogTerminate() == 0);
    Require(Session() == ModalDialogState::Idle);
    ModalDialogSetPresenter_nid_postfix(false);
}

void WithoutFlips() {
    MsgDialogResult result{};
    UserMessage focusNo{MsgDialog::ButtonTypeYesNoFocusNo, 0, "Delete?"};
    UserParam param(MsgDialog::ModeUserMsg, &focusNo);
    ModalDialogSetPresenter_nid_postfix(true);
    ModalDialogSetShowTimeout_nid_postfix(40);
    Require(sceMsgDialogInitialize() == 0);
    Require(sceMsgDialogOpen(&param) == 0);
    Require(sceMsgDialogGetStatus() == kStatusRunning);
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    Require(sceMsgDialogGetStatus() == kStatusFinished);
    Require(sceMsgDialogGetResult(&result) == 0 && result.button_id == kButtonIdNo);
    Require(!ModalDialogCapturesInput_nid_postfix() && Session() == ModalDialogState::Unshown);

    Require(sceMsgDialogOpen(&param) == 0 && sceMsgDialogGetStatus() == kStatusRunning);
    ModalDialogView view;
    Require(ModalDialogReadView_nid_postfix(view));
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    Require(sceMsgDialogUpdateStatus() == kStatusRunning);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Previous);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
    Require(sceMsgDialogUpdateStatus() == kStatusFinished);
    Require(sceMsgDialogGetResult(&result) == 0 && result.button_id == kButtonIdOk);
    Require(sceMsgDialogTerminate() == 0);
    ModalDialogSetShowTimeout_nid_postfix(ModalDialogShowTimeoutMilliseconds);
    ModalDialogSetPresenter_nid_postfix(false);
}

void ShownDialog() {
    UserMessage yesNo{MsgDialog::ButtonTypeYesNo, 0, "Continue?"};
    UserParam param(MsgDialog::ModeUserMsg, &yesNo);
    MsgDialogResult result{};
    ModalDialogSetPresenter_nid_postfix(true);
    Require(sceMsgDialogInitialize() == 0);
    Require(sceMsgDialogOpen(&param) == 0);
    Require(Session() == ModalDialogState::Showing);
    for (int poll = 0; poll < 3; ++poll) Require(sceMsgDialogUpdateStatus() == kStatusRunning && sceMsgDialogGetStatus() == kStatusRunning);
    Require(sceMsgDialogGetResult(&result) == kErrNotFinished);
    ModalDialogView view;
    Require(ModalDialogReadView_nid_postfix(view) && view.buttons.size() == 2);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Next);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
    PsnDialogNoticeSetMode_nid_postfix(PsnDialogNoticeMode::Show);
    Require(PsnDialogNoticeOffer_nid_postfix(PsnDialogNoticeKind::PsnFeature));
    Require(sceMsgDialogGetStatus() == kStatusFinished);
    result = MsgDialogResult{};
    Require(sceMsgDialogGetResult(&result) == 0 && result.result == 0 && result.button_id == kButtonIdNo);
    Require(ModalDialogReadView_nid_postfix(view) && view.buttons.size() == 1);
    ModalDialogReset_nid_postfix(ModalDialogOwnerPsnNotice);
    PsnDialogNoticeSetMode_nid_postfix(PsnDialogNoticeMode::Silent);

    Require(sceMsgDialogOpen(&param) == 0 && sceMsgDialogGetStatus() == kStatusRunning);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
    Require(sceMsgDialogUpdateStatus() == kStatusFinished);
    Require(sceMsgDialogGetResult(&result) == 0 && result.button_id == kButtonIdOk);

    UserMessage focusNo{7, 0, "Delete?"};
    UserParam focusParam(MsgDialog::ModeUserMsg, &focusNo);
    Require(sceMsgDialogOpen(&focusParam) == 0 && sceMsgDialogGetStatus() == kStatusRunning);
    ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
    Require(sceMsgDialogGetStatus() == kStatusFinished);
    Require(sceMsgDialogGetResult(&result) == 0 && result.button_id == kButtonIdNo);
    Require(sceMsgDialogTerminate() == 0);
    ModalDialogSetPresenter_nid_postfix(false);
}

void TerminateWinsOverOpen() {
    UserMessage yesNo{MsgDialog::ButtonTypeYesNo, 0, "Continue?"};
    UserParam param(MsgDialog::ModeUserMsg, &yesNo);
    ModalDialogSetPresenter_nid_postfix(true);
    std::atomic<int> round{0};
    std::atomic<int> done{0};
    std::thread terminator([&] {
        for (int i = 1; i <= kRaceRounds; ++i) {
            while (round.load() != i) std::this_thread::yield();
            sceMsgDialogTerminate();
            done.fetch_add(1);
        }
    });
    for (int i = 1; i <= kRaceRounds; ++i) {
        Require(sceMsgDialogInitialize() == 0);
        round.store(i);
        sceMsgDialogOpen(&param);
        while (done.load() != i) std::this_thread::yield();
        Require(sceMsgDialogGetStatus() == 0);
        Require(Session() == ModalDialogState::Idle);
    }
    terminator.join();
    ModalDialogSetPresenter_nid_postfix(false);
}

class RoundGate {
public:
    void Release(int round) {
        done.store(0, std::memory_order_relaxed);
        currentRound.store(round, std::memory_order_release);
    }

    void WaitRelease(int round) const {
        while (currentRound.load(std::memory_order_acquire) != round) {
            std::this_thread::yield();
        }
    }

    void Finish() {
        done.fetch_add(1, std::memory_order_acq_rel);
    }

    void WaitFinished() const {
        while (done.load(std::memory_order_acquire) != 2) {
            std::this_thread::yield();
        }
    }

private:
    std::atomic<int> currentRound{-1};
    std::atomic<int> done{0};
};

void ConcurrentInitializeAndTerminate() {
    constexpr int kRounds = 20000;
    RoundGate gate;
    int firstInit = 0;
    int secondInit = 0;
    int firstTerm = 0;
    int secondTerm = 0;
    std::thread first([&] {
        for (int round = 0; round < kRounds; ++round) {
            gate.WaitRelease(round * 2);
            firstInit = sceMsgDialogInitialize();
            gate.Finish();
            gate.WaitRelease(round * 2 + 1);
            firstTerm = sceMsgDialogTerminate();
            gate.Finish();
        }
    });
    std::thread second([&] {
        for (int round = 0; round < kRounds; ++round) {
            gate.WaitRelease(round * 2);
            secondInit = sceMsgDialogInitialize();
            gate.Finish();
            gate.WaitRelease(round * 2 + 1);
            secondTerm = sceMsgDialogTerminate();
            gate.Finish();
        }
    });
    for (int round = 0; round < kRounds; ++round) {
        Require(sceMsgDialogGetStatus() == 0);
        gate.Release(round * 2);
        gate.WaitFinished();
        Require((firstInit == 0 && secondInit == kErrAlreadyInitialized) ||
                (firstInit == kErrAlreadyInitialized && secondInit == 0));
        Require(sceMsgDialogGetStatus() == kStatusInitialized);
        gate.Release(round * 2 + 1);
        gate.WaitFinished();
        Require((firstTerm == 0 && secondTerm == kErrNotInitialized) ||
                (firstTerm == kErrNotInitialized && secondTerm == 0));
        Require(sceMsgDialogGetStatus() == 0);
    }
    first.join();
    second.join();
}

void ConcurrentOpens() {
    UserMessage yesNo{MsgDialog::ButtonTypeYesNo, 0, "Continue?"};
    UserParam shown(MsgDialog::ModeUserMsg, &yesNo);
    UserParam headless(MsgDialog::ModeProgressBar, &yesNo);
    ModalDialogSetPresenter_nid_postfix(true);
    constexpr int kRounds = 10000;
    RoundGate gate;
    std::thread first([&] {
        for (int round = 0; round < kRounds; ++round) {
            gate.WaitRelease(round);
            Require(sceMsgDialogOpen(&shown) == 0);
            gate.Finish();
        }
    });
    std::thread second([&] {
        for (int round = 0; round < kRounds; ++round) {
            gate.WaitRelease(round);
            Require(sceMsgDialogOpen(&headless) == 0);
            gate.Finish();
        }
    });
    for (int round = 0; round < kRounds; ++round) {
        Require(sceMsgDialogInitialize() == 0);
        gate.Release(round);
        gate.WaitFinished();
        const int status = sceMsgDialogGetStatus();
        if (status == kStatusRunning) {
            Require(Session() == ModalDialogState::Showing && ModalDialogCapturesInput_nid_postfix());
        } else {
            Require(status == kStatusFinished);
            Require(Session() != ModalDialogState::Showing && !ModalDialogCapturesInput_nid_postfix());
        }
        Require(sceMsgDialogTerminate() == 0);
    }
    first.join();
    second.join();
    ModalDialogSetPresenter_nid_postfix(false);
}

void ResultRacesReopen() {
    UserMessage yesNo{MsgDialog::ButtonTypeYesNo, 0, "Continue?"};
    UserParam shown(MsgDialog::ModeUserMsg, &yesNo);
    ModalDialogSetPresenter_nid_postfix(true);
    Require(sceMsgDialogInitialize() == 0);
    std::atomic<bool> stop{false};
    std::thread reader([&] {
        while (!stop.load(std::memory_order_acquire)) {
            MsgDialogResult result{};
            const int code = sceMsgDialogGetResult(&result);
            if (code == 0) {
                Require(result.button_id == kButtonIdNo);
            } else {
                Require(code == kErrNotFinished);
            }
        }
    });
    for (int round = 0; round < 10000; ++round) {
        Require(sceMsgDialogOpen(&shown) == 0);
        ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Next);
        ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
        Require(sceMsgDialogGetStatus() == kStatusFinished);
    }
    stop.store(true, std::memory_order_release);
    reader.join();
    Require(sceMsgDialogTerminate() == 0);
    ModalDialogSetPresenter_nid_postfix(false);
}

void CloseRacesAnswer() {
    UserMessage focusNo{MsgDialog::ButtonTypeYesNoFocusNo, 0, "Delete?"};
    UserMessage focusYes{MsgDialog::ButtonTypeYesNo, 0, "Continue?"};
    UserParam noParam(MsgDialog::ModeUserMsg, &focusNo);
    UserParam yesParam(MsgDialog::ModeUserMsg, &focusYes);
    ModalDialogSetPresenter_nid_postfix(true);
    Require(sceMsgDialogInitialize() == 0);
    constexpr int kRounds = 20000;
    RoundGate gate;
    int closeCode = 0;
    std::thread closer([&] {
        for (int round = 0; round < kRounds; ++round) {
            gate.WaitRelease(round);
            closeCode = sceMsgDialogClose();
            gate.Finish();
        }
    });
    std::thread player([&] {
        for (int round = 0; round < kRounds; ++round) {
            gate.WaitRelease(round);
            ModalDialogPublishInput_nid_postfix(ModalDialogInputKind::Confirm);
            gate.Finish();
        }
    });
    for (int round = 0; round < kRounds; ++round) {
        const bool expectNo = (round & 1) == 0;
        Require(sceMsgDialogOpen(expectNo ? &noParam : &yesParam) == 0);
        gate.Release(round);
        gate.WaitFinished();
        Require(sceMsgDialogGetStatus() == kStatusFinished);
        MsgDialogResult result{};
        Require(sceMsgDialogGetResult(&result) == 0);
        if (closeCode == 0) {
            Require(Session() == ModalDialogState::Closed && result.result == 0 && result.button_id == 0);
        } else {
            Require(closeCode == kErrNotRunning && Session() == ModalDialogState::Answered &&
                    result.button_id == (expectNo ? kButtonIdNo : kButtonIdOk));
        }
    }
    closer.join();
    player.join();
    Require(sceMsgDialogTerminate() == 0);
    ModalDialogSetPresenter_nid_postfix(false);
}

void TerminateRacesReopen() {
    UserMessage yesNo{MsgDialog::ButtonTypeYesNo, 0, "Continue?"};
    UserParam shown(MsgDialog::ModeUserMsg, &yesNo);
    ModalDialogSetPresenter_nid_postfix(true);
    constexpr int kRounds = 10000;
    RoundGate gate;
    std::thread terminator([&] {
        for (int round = 0; round < kRounds; ++round) {
            gate.WaitRelease(round);
            sceMsgDialogTerminate();
            gate.Finish();
        }
    });
    std::thread opener([&] {
        for (int round = 0; round < kRounds; ++round) {
            gate.WaitRelease(round);
            sceMsgDialogInitialize();
            sceMsgDialogOpen(&shown);
            gate.Finish();
        }
    });
    for (int round = 0; round < kRounds; ++round) {
        Require(sceMsgDialogInitialize() == 0);
        Require(sceMsgDialogOpen(&shown) == 0);
        gate.Release(round);
        gate.WaitFinished();
        const int status = sceMsgDialogGetStatus();
        if (status == kStatusRunning) {
            Require(Session() == ModalDialogState::Showing && ModalDialogCapturesInput_nid_postfix());
            Require(sceMsgDialogTerminate() == 0);
        } else {
            Require(status == 0 && Session() == ModalDialogState::Idle && !ModalDialogCapturesInput_nid_postfix());
        }
    }
    terminator.join();
    opener.join();
    ModalDialogSetPresenter_nid_postfix(false);
}

}

int main() {
    Require(SceMsgDialogNativeModuleLoaded_nid_no_patch == 1);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
    std::uint8_t param[0x60]{};
    MsgDialogResult result{};

    Require(sceMsgDialogTerminate() == kErrNotInitialized);
    Require(sceMsgDialogClose() == kErrNotRunning);
    Require(sceMsgDialogOpen(nullptr) == kErrNotInitialized);
    Require(sceMsgDialogOpen(param) == kErrNotInitialized);
    Require(sceMsgDialogGetResult(nullptr) == kErrNotInitialized);
    Require(sceMsgDialogGetResult(&result) == kErrNotInitialized);
    Require(sceMsgDialogUpdateStatus() == 0);
    Require(sceMsgDialogGetStatus() == 0);
    Require(sceMsgDialogProgressBarInc(0, 10) == kErrNotRunning);
    Require(sceMsgDialogProgressBarSetMsg(0, "progress") == kErrNotRunning);
    Require(sceMsgDialogProgressBarSetValue(0, 50) == kErrNotRunning);

    Require(sceMsgDialogInitialize() == 0);
    Require(sceMsgDialogInitialize() == kErrAlreadyInitialized);
    Require(sceMsgDialogClose() == kErrNotRunning);
    Require(sceMsgDialogGetResult(&result) == kErrNotFinished);
    Require(sceMsgDialogGetResult(reinterpret_cast<MsgDialogResult*>(0x10)) == kErrNotFinished);
    Require(sceMsgDialogGetResult(nullptr) == kErrArgNull);
    Require(sceMsgDialogOpen(nullptr) == kErrArgNull);
    Require(sceMsgDialogUpdateStatus() == kStatusInitialized);
    Require(sceMsgDialogGetStatus() == kStatusInitialized);

    Require(sceMsgDialogProgressBarSetValue(0, 50) == kErrNotRunning);
    Require(sceMsgDialogOpen(param) == 0);
    Require(sceMsgDialogUpdateStatus() == kStatusFinished);
    Require(sceMsgDialogGetStatus() == kStatusFinished);
    Require(sceMsgDialogOpen(nullptr) == kErrArgNull);
    Require(sceMsgDialogOpen(param) == 0);
    Require(sceMsgDialogProgressBarInc(0, 10) == kErrNotRunning);
    Require(sceMsgDialogProgressBarSetMsg(0, "progress") == kErrNotRunning);
    Require(sceMsgDialogProgressBarSetValue(0, 100) == kErrNotRunning);
    Require(sceMsgDialogClose() == kErrNotRunning);
    Require(sceMsgDialogUpdateStatus() == kStatusFinished);
    Require(sceMsgDialogGetStatus() == kStatusFinished);

    result = MsgDialogResult{};
    result.button_id = -1;
    Require(sceMsgDialogGetResult(&result) == 0);
    Require(result.result == 0);
    Require(result.button_id == kButtonIdOk);

    Require(sceMsgDialogTerminate() == 0);
    Require(sceMsgDialogTerminate() == kErrNotInitialized);
    Require(sceMsgDialogOpen(nullptr) == kErrNotInitialized);
    Require(sceMsgDialogOpen(param) == kErrNotInitialized);
    Require(sceMsgDialogGetResult(nullptr) == kErrNotInitialized);
    Require(sceMsgDialogGetResult(&result) == kErrNotInitialized);
    Require(sceMsgDialogClose() == kErrNotRunning);
    Require(sceMsgDialogGetStatus() == 0);
    Require(sceMsgDialogUpdateStatus() == 0);
    Require(sceMsgDialogProgressBarInc(0, 10) == kErrNotRunning);
    Require(sceMsgDialogProgressBarInc(-1, 0) == kErrNotRunning);
    Require(sceMsgDialogProgressBarSetMsg(0, "progress") == kErrNotRunning);
    Require(sceMsgDialogProgressBarSetMsg(0, nullptr) == kErrNotRunning);
    Require(sceMsgDialogProgressBarSetValue(0, 50) == kErrNotRunning);
    Require(sceMsgDialogProgressBarSetValue(-1, 0xffffffffu) == kErrNotRunning);

    ShownDialog();
    CustomButtons();
    CancelAndFallbacks();
    CloseAndTerminate();
    WithoutFlips();
    OtherLibraryDialog();
    TerminateWinsOverOpen();
    ConcurrentInitializeAndTerminate();
    ConcurrentOpens();
    ResultRacesReopen();
    CloseRacesAnswer();
    TerminateRacesReopen();
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
}
