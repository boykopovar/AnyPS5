#include "prx/libSceImeDialog/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceIme/include/ImeInput.hpp"
#include "prx/libSceIme/include/ImeKeyboardView.hpp"
#include "prx/libSceIme/include/ModalDialog.hpp"
#include "prx/libSceVideoOut/include/ImeTextInput.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#include <string>

namespace {

void ClobberErrno(std::uintptr_t, std::size_t) { errno = 99; }

constexpr int StatusNone = 0;
constexpr int StatusRunning = 1;
constexpr int StatusFinished = 2;
constexpr std::uint32_t EndStatusOk = 0;
constexpr std::uint32_t EndStatusUserCanceled = 1;
constexpr std::uint32_t EndStatusAborted = 2;
constexpr int ErrorBusy = static_cast<int>(0x80bc0001u);
constexpr int ErrorSuspending = static_cast<int>(0x80bc0009u);
constexpr int ErrorNotOpened = static_cast<int>(0x80bc0002u);
constexpr int ErrorNotInUse = static_cast<int>(0x80bc0107u);
constexpr int ErrorInvalidMaxTextLength = static_cast<int>(0x80bc0016u);
constexpr int ErrorInvalidInputTextBuffer = static_cast<int>(0x80bc0017u);
constexpr int ErrorInvalidAddress = static_cast<int>(0x80bc0031u);
constexpr int ErrorInternal = static_cast<int>(0x80bc00ffu);

void Require(bool value) { if (!value) std::abort(); }

constexpr unsigned WindowId = 7;
ImeTextInput g_window;

void Type(const char* utf8) {
    SDL_Event event{};
    event.type = SDL_TEXTINPUT;
    event.text.windowID = WindowId;
    std::strncpy(event.text.text, utf8, sizeof(event.text.text) - 1);
    g_window.HandleEvent(event, WindowId);
}

constexpr std::uint32_t PadCross = 0x4000;
constexpr std::uint32_t PadCircle = 0x2000;
constexpr std::uint32_t PadTriangle = 0x1000;
constexpr std::uint32_t PadSquare = 0x8000;
constexpr std::uint32_t PadR2 = 0x0200;
constexpr std::uint32_t PadL1 = 0x0400;
constexpr std::uint32_t PadRight = 0x0020;

void Pad(std::uint32_t buttons) {
    ImePublishPad_nid_postfix({buttons, 128, 128, 0});
}

void Tap(std::uint32_t button) {
    Pad(button);
    Pad(0);
}

std::u16string SelectedKey() {
    ImeKeyboardView view;
    Require(ImeReadKeyboardView_nid_postfix(view));
    for (const auto& key : view.keys) {
        if (key.selected) return key.label;
    }
    return {};
}

void Press(SDL_Scancode scancode) {
    SDL_Event event{};
    event.type = SDL_KEYDOWN;
    event.key.windowID = WindowId;
    event.key.keysym.scancode = scancode;
    g_window.HandleEvent(event, WindowId);
}

Param DialogParam(char16_t* buffer, std::uint32_t maxLength) {
    Param param{};
    param.max_text_length = maxLength;
    param.input_text_buffer = buffer;
    return param;
}

std::uint32_t EndStatus() {
    Require(sceImeDialogGetResult(nullptr) == ErrorNotOpened);
    Require(sceImeDialogGetResult(reinterpret_cast<Result*>(0x10)) == ErrorNotOpened);
    Result result{};
    Require(sceImeDialogGetResult(&result) == 0);
    return result.endstatus;
}

void Open(const Param& param) {
    Require(sceImeDialogInit(&param, nullptr) == 0);
    Require(sceImeDialogGetStatus() == StatusRunning);
    Require(ImeCapturesKeyboard_nid_postfix());
}

void Close() {
    Require(sceImeDialogTerm() == 0);
    Require(sceImeDialogGetStatus() == StatusNone);
}

void CheckInitialLineBreaks() {
    const auto edit = [](const char16_t* initial, std::initializer_list<SDL_Scancode> keys, const char16_t* expected) {
        char16_t buffer[16]{};
        std::u16string(initial).copy(buffer, 15);
        auto param = DialogParam(buffer, 15);
        param.option = 1;
        Open(param);
        for (auto key : keys) Press(key);
        Type("X");
        Require(std::u16string(buffer) == initial);
        Press(SDL_SCANCODE_RETURN);
        Require(EndStatus() == EndStatusOk && std::u16string(buffer) == expected);
        Close();
    };
    edit(u"a\r\nb", {SDL_SCANCODE_LEFT, SDL_SCANCODE_LEFT}, u"aX\r\nb");
    edit(u"a\r\nb", {SDL_SCANCODE_HOME, SDL_SCANCODE_RIGHT, SDL_SCANCODE_RIGHT}, u"a\r\nXb");
    edit(u"a\r\nb", {SDL_SCANCODE_LEFT, SDL_SCANCODE_BACKSPACE}, u"aXb");
    edit(u"a\r\nb", {SDL_SCANCODE_HOME, SDL_SCANCODE_RIGHT, SDL_SCANCODE_DELETE}, u"aXb");
    edit(u"a\rZ\nb", {SDL_SCANCODE_LEFT, SDL_SCANCODE_LEFT, SDL_SCANCODE_BACKSPACE}, u"aX\r\nb");
    edit(u"a\rZ\nb", {SDL_SCANCODE_HOME, SDL_SCANCODE_RIGHT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_DELETE}, u"aX\r\nb");
    edit(u"a\nb", {SDL_SCANCODE_LEFT, SDL_SCANCODE_BACKSPACE}, u"aXb");
}

void CheckInitialTextSurrogateBoundary() {
    char16_t buffer[] = u"A\U0001F600";
    ImeKeyboardView view;
    Open(DialogParam(buffer, 3));
    Require(ImeReadKeyboardView_nid_postfix(view) && view.text == u"A\U0001F600" && view.caret == 3);
    Press(SDL_SCANCODE_LEFT);
    Require(ImeReadKeyboardView_nid_postfix(view) && view.caret == 1);
    Press(SDL_SCANCODE_RETURN);
    Require(EndStatus() == EndStatusOk && std::u16string(buffer) == u"A\U0001F600");
    Close();

    Open(DialogParam(buffer, 2));
    Require(ImeReadKeyboardView_nid_postfix(view) && view.text == u"A" && view.caret == 1);
    Type("B");
    Require(ImeReadKeyboardView_nid_postfix(view) && view.text == u"AB" && view.caret == 2);
    Press(SDL_SCANCODE_ESCAPE);
    Require(EndStatus() == EndStatusUserCanceled && std::u16string(buffer) == u"A\U0001F600");
    Close();

    Open(DialogParam(buffer, 2));
    Require(std::u16string(buffer) == u"A\U0001F600");
    Press(SDL_SCANCODE_RETURN);
    Require(EndStatus() == EndStatusOk && std::u16string(buffer) == u"A");
    Close();
}

}

int main() {
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
    char16_t buffer[16] = u"Hi";
    const Param param = DialogParam(buffer, 8);
    Require(!ImeCapturesKeyboard_nid_postfix());
    Require(sceImeDialogGetStatus() == StatusNone);
    Require(sceImeDialogTerm() == ErrorNotInUse);
    Require(sceImeDialogAbort() == ErrorNotInUse);
    Result earlyResult;
    std::memset(&earlyResult, 0xcc, sizeof(earlyResult));
    Require(sceImeDialogGetResult(&earlyResult) == ErrorNotInUse);
    Result untouched;
    std::memset(&untouched, 0xcc, sizeof(untouched));
    Require(std::memcmp(&earlyResult, &untouched, sizeof(earlyResult)) == 0);
    Require(sceImeDialogInit(nullptr, nullptr) == ErrorInvalidAddress);
    Require(sceImeDialogInitInternal(nullptr, nullptr) == ErrorInvalidAddress);

    Open(param);
    for (int poll = 0; poll < 8; ++poll) Require(sceImeDialogGetStatus() == StatusRunning);
    Require(sceImeDialogInit(&param, nullptr) == ErrorBusy);
    Result early{};
    Require(sceImeDialogGetResult(&early) == ErrorNotOpened);
    Type("\xc3\xa9");
    Type("\xf0\x9f\x98\x80");
    Require(std::u16string(buffer) == u"Hi");
    Press(SDL_SCANCODE_RETURN);
    errno = 71;
    Require(sceImeDialogGetStatus() == StatusFinished);
    Require(errno == 71);
    Require(!ImeCapturesKeyboard_nid_postfix());
    errno = 71;
    Require(sceImeDialogGetResult(reinterpret_cast<Result*>(1)) == ErrorNotOpened);
    Require(errno == 71);
    errno = 71;
    Require(EndStatus() == EndStatusOk);
    Require(errno == 71);
    Require(std::u16string(buffer) == u"Hi\u00e9\U0001F600");
    Require(sceImeDialogAbort() == ErrorNotOpened);
    Close();
    Require(sceImeDialogTerm() == ErrorNotInUse);

    CheckInitialLineBreaks();
    CheckInitialTextSurrogateBoundary();

    buffer[0] = u'\0';
    Open(param);
    Type("abc");
    Press(SDL_SCANCODE_HOME);
    Press(SDL_SCANCODE_DELETE);
    Press(SDL_SCANCODE_END);
    Type("\xf0\x9f\x98\x80");
    Press(SDL_SCANCODE_BACKSPACE);
    Press(SDL_SCANCODE_LEFT);
    Type("X");
    Type("1234");
    Press(SDL_SCANCODE_END);
    Type("\xf0\x9f\x98\x80");
    Type("98");
    Type("Z");
    Press(SDL_SCANCODE_RETURN);
    Require(EndStatus() == EndStatusOk);
    Require(std::u16string(buffer) == u"bX1234c9");
    Close();

    buffer[0] = u'\0';
    Open(param);
    Press(SDL_SCANCODE_RETURN);
    Require(EndStatus() == EndStatusOk);
    Require(buffer[0] == u'\0');
    Close();

    std::memcpy(buffer, u"keep", sizeof(u"keep"));
    Open(param);
    Type("zz");
    Press(SDL_SCANCODE_ESCAPE);
    Require(sceImeDialogGetStatus() == StatusFinished);
    Require(EndStatus() == EndStatusUserCanceled);
    Require(std::u16string(buffer) == u"keep");
    Close();

    Open(param);
    Require(sceImeDialogAbort() == 0);
    Require(sceImeDialogGetStatus() == StatusFinished);
    Require(!ImeCapturesKeyboard_nid_postfix());
    Require(EndStatus() == EndStatusAborted);
    Type("ignored");
    Press(SDL_SCANCODE_RETURN);
    Require(std::u16string(buffer) == u"keep");
    Close();

    Require(sceImeDialogForceClose() == ErrorNotInUse);
    Open(param);
    Type("zz");
    Require(sceImeDialogForceClose() == 0);
    Require(sceImeDialogGetStatus() == StatusNone);
    Require(!ImeCapturesKeyboard_nid_postfix());
    Type("ignored");
    Press(SDL_SCANCODE_RETURN);
    Require(std::u16string(buffer) == u"keep");
    Result closed{};
    Require(sceImeDialogGetResult(&closed) == ErrorNotInUse);
    Require(sceImeDialogTerm() == ErrorNotInUse);
    Require(sceImeDialogForceClose() == ErrorNotInUse);

    Open(param);
    Type("!");
    Press(SDL_SCANCODE_RETURN);
    Require(sceImeDialogGetStatus() == StatusFinished);
    Require(sceImeDialogForceClose() == 0);
    Require(sceImeDialogGetStatus() == StatusNone);
    Require(std::u16string(buffer) == u"keep!");

    Open(param);
    Require(sceImeDialogAbort() == 0);
    Require(sceImeDialogForceClose() == 0);
    Require(sceImeDialogGetStatus() == StatusNone);
    Open(param);
    PositionAndForm form{};
    Require(sceImeDialogGetPanelPositionAndForm(&form) == 0 && form.width == 1920 && form.height == 1080);
    Close();

    Require(sceImeDialogGetPanelPositionAndForm(nullptr) == ErrorNotOpened);
    errno = 71;
    Require(sceImeDialogGetPanelPositionAndForm(reinterpret_cast<PositionAndForm*>(0x10)) == ErrorNotOpened);
    Require(errno == 71);
    form = PositionAndForm{};
    Require(sceImeDialogGetPanelPositionAndForm(&form) == ErrorNotOpened);
    std::uint32_t panelWidth = 0;
    std::uint32_t panelHeight = 0;
    Require(sceImeDialogGetPanelSize(nullptr, &panelWidth, &panelHeight) == 0 && panelWidth == 1920 && panelHeight == 1080);
    panelWidth = 0;
    panelHeight = 0;
    Require(sceImeDialogGetPanelSizeExtended(nullptr, nullptr, &panelWidth, &panelHeight) == 0 && panelWidth == 1920 && panelHeight == 1080);
    Require(sceImeDialogInit(nullptr, nullptr) == ErrorInvalidAddress);
    const Param empty = DialogParam(buffer, 0);
    Require(sceImeDialogInit(&empty, nullptr) == ErrorInvalidMaxTextLength);
    const Param tooLong = DialogParam(buffer, 2049);
    Require(sceImeDialogInit(&tooLong, nullptr) == ErrorInvalidMaxTextLength);
    const Param noBuffer = DialogParam(nullptr, 8);
    Require(sceImeDialogInit(&noBuffer, nullptr) == ErrorInvalidInputTextBuffer);
    Require(sceImeDialogGetStatus() == StatusNone);
    Require(!ImeCapturesKeyboard_nid_postfix());

    std::uint32_t star = 0xa5a5a5a5u;
    const auto starAddress = static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(&star));
    Require(sceImeDialogGetCurrentStarState(starAddress) == ErrorNotInUse && star == 0xa5a5a5a5u);
    Require(sceImeDialogSetPanelPosition(640, 360) == ErrorNotInUse);
    Require(sceImeDialogInitInternal(nullptr, nullptr) == ErrorInvalidAddress);
    Require(sceImeDialogInitInternal(&empty, nullptr) == ErrorInvalidMaxTextLength);
    Require(sceImeDialogGetStatus() == StatusNone);
    Require(sceImeDialogInitInternal(&param, nullptr) == 0);
    Require(sceImeDialogGetStatus() == StatusRunning && ImeCapturesKeyboard_nid_postfix());
    Require(sceImeDialogInitInternal(&param, nullptr) == ErrorBusy);
    Require(sceImeDialogGetCurrentStarState(0) == ErrorInvalidAddress);
    Require(sceImeDialogGetCurrentStarState(starAddress) == 0 && star == 0);
    Require(sceImeDialogSetPanelPosition(640, 360) == ErrorSuspending);
    Require(sceImeDialogAbort() == 0);
    Require(sceImeDialogSetPanelPosition(0, 0) == ErrorSuspending);
    Close();

    Require(!ImeCapturesPad_nid_postfix());
    buffer[0] = u'\0';
    Open(param);
    Require(ImeCapturesPad_nid_postfix());
    Pad(0);
    Require(SelectedKey() == u"g");
    Tap(PadCross);
    Tap(PadRight);
    Require(SelectedKey() == u"h");
    Tap(PadCross);
    Tap(PadTriangle);
    Tap(PadSquare);
    Tap(PadL1);
    Tap(PadCross);
    ImeKeyboardView view;
    Require(ImeReadKeyboardView_nid_postfix(view) && view.text == u"ghh" && view.caret == 2 && view.rows == 6 && view.columns == 10);
    Require(std::u16string(buffer).empty());
    Tap(PadR2);
    Require(sceImeDialogGetStatus() == StatusFinished);
    Require(EndStatus() == EndStatusOk);
    Require(std::u16string(buffer) == u"ghh");
    Require(!ImeCapturesPad_nid_postfix() && !ImeCapturesKeyboard_nid_postfix());
    Require(!ImeReadKeyboardView_nid_postfix(view));
    Close();

    std::memcpy(buffer, u"Old", sizeof(u"Old"));
    Open(param);
    Pad(0);
    Tap(PadCross);
    Tap(PadCircle);
    Require(sceImeDialogGetStatus() == StatusFinished);
    Require(EndStatus() == EndStatusUserCanceled);
    Require(std::u16string(buffer) == u"Old");
    Require(!ImeCapturesPad_nid_postfix());
    Close();

    ModalDialogSetPresenter_nid_postfix(true);
    for (const auto button : {PadCircle, PadCross}) {
        ModalDialogRequest request;
        request.buttons = {u"Yes", u"No"};
        request.cancel = 1;
        Require(ModalDialogOpen_nid_postfix(request));
        ModalDialogView modal;
        Require(ModalDialogReadView_nid_postfix(modal));
        ModalDialogPublishPad_nid_postfix({0, 128, 128, 0});

        Open(param);
        Require(ImeCapturesPad_nid_postfix());
        Pad(0);
        Pad(button);
        if (button == PadCross) Require(sceImeDialogAbort() == 0);
        Require(EndStatus() == (button == PadCircle ? EndStatusUserCanceled : EndStatusAborted));
        Require(!ImeCapturesPad_nid_postfix());
        Close();

        std::size_t chosen = ModalDialogNoButton;
        for (int i = 0; i < 2; ++i) {
            ModalDialogPublishPad_nid_postfix({button, 128, 128, 0});
            Require(ModalDialogPoll_nid_postfix(chosen) == ModalDialogState::Showing);
        }
        ModalDialogPublishPad_nid_postfix({0, 128, 128, 0});
        ModalDialogPublishPad_nid_postfix({button, 128, 128, 0});
        Require(ModalDialogPoll_nid_postfix(chosen) == ModalDialogState::Answered);
        Require(chosen == (button == PadCircle ? 1u : 0u));
        ModalDialogReset_nid_postfix();
    }
    for (const auto right : {ImeHostPad{PadRight, 128, 128, 0}, ImeHostPad{0, 240, 128, 0}}) {
        ModalDialogRequest request;
        request.buttons = {u"One", u"Two", u"Three"};
        Require(ModalDialogOpen_nid_postfix(request));
        ModalDialogView modal;
        ModalDialogPublishPad_nid_postfix(right);
        Require(ModalDialogReadView_nid_postfix(modal) && modal.buttons[1].selected);
        Open(param);
        ImePublishPad_nid_postfix(right);
        Require(sceImeDialogAbort() == 0);
        Close();
        ModalDialogPublishPad_nid_postfix(right);
        Require(ModalDialogReadView_nid_postfix(modal) && modal.buttons[1].selected);
        ModalDialogPublishPad_nid_postfix({});
        ModalDialogPublishPad_nid_postfix(right);
        Require(ModalDialogReadView_nid_postfix(modal) && modal.buttons[2].selected);
        ModalDialogReset_nid_postfix();
    }
    ModalDialogSetPresenter_nid_postfix(false);

    Open(param);
    Pad(0);
    Tap(PadCross);
    Require(sceImeDialogAbort() == 0);
    Require(EndStatus() == EndStatusAborted && !ImeCapturesPad_nid_postfix());
    Tap(PadR2);
    Require(std::u16string(buffer) == u"Old");
    Close();

    Open(param);
    Pad(0);
    Tap(PadCross);
    Require(sceImeDialogTerm() == 0);
    Require(sceImeDialogGetStatus() == StatusNone && !ImeCapturesPad_nid_postfix());
    Open(param);
    Pad(0);
    Tap(PadCross);
    Require(sceImeDialogForceClose() == 0);
    Require(sceImeDialogGetStatus() == StatusNone && !ImeCapturesPad_nid_postfix());
    Tap(PadR2);
    Require(std::u16string(buffer) == u"Old");

    buffer[0] = u'\0';
    Open(param);
    Pad(PadCross | PadR2);
    Pad(PadCross | PadR2);
    Require(sceImeDialogGetStatus() == StatusRunning);
    Pad(0);
    Tap(PadCross);
    Type("ab");
    Tap(PadCross);
    Press(SDL_SCANCODE_RETURN);
    Require(EndStatus() == EndStatusOk);
    Require(std::u16string(buffer) == u"gabg");
    Close();

    std::memcpy(buffer, u"a", sizeof(u"a"));
    const Param narrow = DialogParam(buffer, 2);
    Open(narrow);
    Pad(0);
    Type("\xf0\x9f\x98\x80");
    Tap(PadCross);
    Tap(PadCross);
    Tap(PadR2);
    Require(EndStatus() == EndStatusOk);
    Require(std::u16string(buffer) == u"ag");
    Close();

    buffer[0] = u'\0';
    ExtendedParam noController{};
    noController.disable_device = 0x00000001;
    errno = 71;
    Require(sceImeDialogInit(&param, &noController) == 0);
    Require(errno == 71);
    Require(ImeCapturesPad_nid_postfix());
    Pad(0);
    Tap(PadCross);
    Tap(PadR2);
    Require(sceImeDialogGetStatus() == StatusRunning);
    Press(SDL_SCANCODE_RETURN);
    Require(EndStatus() == EndStatusOk && buffer[0] == u'\0');
    Close();

    ExtendedParam symbols{};
    symbols.option = 0x00000002;
    symbols.priority = 2;
    Require(sceImeDialogInit(&param, &symbols) == 0);
    Pad(0);
    Require(SelectedKey() == u"!");
    Tap(PadCross);
    Tap(PadR2);
    Require(std::u16string(buffer) == u"!");
    Close();

    Require(sceImeDialogTerm() == ErrorNotInUse);
    Require(sceImeDialogAbort() == ErrorNotInUse);
    Require(sceImeDialogGetResult(&earlyResult) == ErrorNotInUse);
    Require(sceImeDialogInit(nullptr, nullptr) == ErrorInvalidAddress);
    Require(sceImeDialogInitInternal(nullptr, nullptr) == ErrorInvalidAddress);
    errno = 71;
    Require(sceImeDialogInit(reinterpret_cast<const Param*>(1), nullptr) == ErrorInvalidAddress);
    Require(errno == 71);
    {
        unsigned char subInfo[0x128] = {};
        const auto subInfoFaults = [&](const void* value) {
            try {
                sceImeDialogInitInternalWithSubInfo(&param, nullptr, value);
            } catch (const std::runtime_error& error) {
                const char* message = error.what();
                constexpr const char* name = "sceImeDialogInitInternalWithSubInfo";
                return std::strncmp(message, name, std::strlen(name)) == 0 && std::strstr(message, "faults on") != nullptr;
            }
            return false;
        };
        Require(subInfoFaults(nullptr));
        Require(sceImeDialogGetStatus() == StatusNone);
        Require(subInfoFaults(reinterpret_cast<const void*>(0x10)));
        Require(sceImeDialogGetStatus() == StatusNone);
        Require(sceImeDialogInitInternalWithSubInfo(nullptr, nullptr, subInfo) == ErrorInvalidAddress);
        Require(sceImeDialogInitInternalWithSubInfo(nullptr, nullptr, nullptr) == ErrorInvalidAddress);
        Require(sceImeDialogInitInternalWithSubInfo(&param, nullptr, subInfo) == 0);
        Require(sceImeDialogGetStatus() == StatusRunning);
        Require(sceImeDialogInitInternalWithSubInfo(&param, nullptr, subInfo) == ErrorBusy);
        Require(sceImeDialogInitInternalWithSubInfo(&param, nullptr, nullptr) == ErrorBusy);
        Require(sceImeDialogTerm() == 0);
        Require(sceImeDialogGetStatus() == StatusNone);
    }
    errno = 71;
    Require(sceImeDialogForTestFunction() == ErrorInternal);
    Require(errno == 71);
    Require(sceImeDialogGetStatus() == StatusNone);
    Open(param);
    errno = 71;
    Require(sceImeDialogForTestFunction() == ErrorInternal);
    Require(errno == 71);
    Require(sceImeDialogGetStatus() == StatusRunning);
    Require(sceImeDialogAbort() == 0);
    errno = 71;
    Require(sceImeDialogForTestFunction() == ErrorInternal);
    Require(errno == 71);
    Require(sceImeDialogGetStatus() == StatusFinished);
    Require(EndStatus() == EndStatusAborted);
    Close();
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
}
