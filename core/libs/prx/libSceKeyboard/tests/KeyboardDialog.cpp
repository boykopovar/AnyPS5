#include "prx/libSceKeyboard/include/Api.hpp"
#include "prx/libSceKeyboard/include/keyboard_structs.h"
#include "prx/libSceKeyboard/include/KeyboardState.hpp"
#include "prx/libSceIme/include/ModalDialog.hpp"
#include "prx/libSceUserService/UserService.hpp"
#include "prx/libSceVideoOut/include/KeyboardInput.hpp"
#include "SDL_events.h"
#include "SDL_keyboard.h"

#include <cstdio>
#include <cstdlib>
#include "prx/libSceIme/include/ImeInput.hpp"

namespace {

constexpr unsigned Window = 7;
constexpr int InitialUserId = 0x10000000;

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "keyboard dialog: %s\n", what);
    std::abort();
}

SDL_Event Key(Uint32 type, SDL_Scancode scancode, Uint8 repeat = 0) {
    SDL_Event event{};
    event.type = type;
    event.key.windowID = Window;
    event.key.repeat = repeat;
    event.key.keysym.scancode = scancode;
    return event;
}

int Read(KeyboardData* data) {
    return sceKeyboardRead(KEYBOARD_HANDLE, data, 16);
}

void IgnoreText(ImeHostInputKind, const char16_t*, std::size_t) {
}

void OpenDialog() {
    ModalDialogRequest request;
    request.message = u"Choose";
    request.buttons = {u"Yes", u"No"};
    Require(ModalDialogOpen_nid_postfix(request), "the dialog did not open");
}

void CaptureAtFocusLoss(KeyboardInput& input, KeyboardData* data, bool ime, bool endsBeforeLoss) {
    const auto endCapture = [ime] {
        if (ime) ImeSetHostTextSink_nid_no_patch(nullptr);
        else ModalDialogReset_nid_postfix();
    };
    for (int i = 0; i < KEYBOARD_MAX_DATA_NUM - 1; ++i) {
        input.HandleEvent(Key(i % 2 == 0 ? SDL_KEYDOWN : SDL_KEYUP, SDL_SCANCODE_W), Window);
    }
    if (ime) ImeSetHostTextSink_nid_no_patch(&IgnoreText);
    else OpenDialog();
    if (endsBeforeLoss) {
        input.UpdateCapture();
        endCapture();
    }
    SDL_Event focus{};
    focus.type = SDL_WINDOWEVENT;
    focus.window.windowID = Window;
    focus.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
    input.HandleEvent(focus, Window);
    focus.window.event = SDL_WINDOWEVENT_FOCUS_GAINED;
    input.HandleEvent(focus, Window);
    input.UpdateCapture();
    Require(Read(data) == KEYBOARD_MAX_DATA_NUM, "focus loss during capture did not fill the last history slot");
    Require(data[0].key_code[0] == SDL_SCANCODE_W, "a duplicate focus reset evicted the first key press");
    const auto& reset = data[KEYBOARD_MAX_DATA_NUM - 1];
    Require(reset.connected && reset.modifier_key == 0 && reset.key_code[0] == 0, "capture on focus loss did not release the held key");
    if (!endsBeforeLoss) endCapture();
    input.UpdateCapture();
}

void IdleCapture(KeyboardInput& input, KeyboardData* data, bool ime) {
    input.HandleEvent(Key(SDL_KEYDOWN, SDL_SCANCODE_LSHIFT), Window);
    input.HandleEvent(Key(SDL_KEYDOWN, SDL_SCANCODE_W), Window);
    Require(Read(data) == 2 && data[1].modifier_key == KEYBOARD_MOD_LEFT_SHIFT && data[1].key_code[0] == SDL_SCANCODE_W, "the title did not receive Shift and W");
    if (ime) ImeSetHostTextSink_nid_no_patch(&IgnoreText);
    else OpenDialog();
    input.UpdateCapture();
    KeyboardData state{};
    Require(sceKeyboardReadState(KEYBOARD_HANDLE, &state) == KEYBOARD_OK && state.connected, "keyboard disconnected during capture");
    Require(state.modifier_key == 0 && state.length == 1 && state.key_code[0] == 0, "keys stayed down until another keyboard event");
    input.UpdateCapture();
    input.HandleEvent(Key(SDL_KEYDOWN, SDL_SCANCODE_W, 1), Window);
    Require(Read(data) == 1 && data[0].modifier_key == 0 && data[0].key_code[0] == 0, "capture did not release held keys exactly once");
    SDL_Event focus{};
    focus.type = SDL_WINDOWEVENT;
    focus.window.windowID = Window;
    focus.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
    input.HandleEvent(focus, Window);
    input.UpdateCapture();
    focus.window.event = SDL_WINDOWEVENT_FOCUS_GAINED;
    input.HandleEvent(focus, Window);
    input.UpdateCapture();
    Require(Read(data) == 0, "changing focus during capture repeated the key reset");
    if (ime) ImeSetHostTextSink_nid_no_patch(nullptr);
    else ModalDialogReset_nid_postfix();
    input.UpdateCapture();
    input.HandleEvent(Key(SDL_KEYUP, SDL_SCANCODE_W), Window);
    input.HandleEvent(Key(SDL_KEYUP, SDL_SCANCODE_LSHIFT), Window);
    Require(Read(data) == 0, "key releases reached the title twice");
}

void IgnoredHostInput(KeyboardInput& input, KeyboardData* data) {
    ImeSetHostTextSink_nid_no_patch(&IgnoreText);
    input.UpdateCapture();
    ImeSetHostTextSink_nid_no_patch(nullptr);
    Require(Read(data) == 0, "capture published a key reset with APS5_NO_PAD_INPUT");
    input.HandleEvent(Key(SDL_KEYDOWN, SDL_SCANCODE_B), Window);
    input.HandleEvent(Key(SDL_KEYUP, SDL_SCANCODE_B), Window);
    Require(Read(data) == 0, "a key press or release reached the title with APS5_NO_PAD_INPUT");
    SDL_Event event{};
    event.type = SDL_WINDOWEVENT;
    event.window.windowID = Window;
    event.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
    input.HandleEvent(event, Window);
    Require(Read(data) == 1, "losing the focus does not reach the title with APS5_NO_PAD_INPUT");
}

}

int main(int argc, char**) {
    KeyboardData data[16]{};
    Require(sceKeyboardInit() == KEYBOARD_OK, "init failed");
    Require(sceUserServiceInitialize(nullptr) == USER_SERVICE_OK, "user service init failed");
    Require(sceKeyboardOpen(InitialUserId, 0, 0, nullptr) == KEYBOARD_HANDLE, "open failed");
    Require(Read(data) == 1, "the open state was not queued");
    KeyboardInput input;
    if (argc > 1) {
        IgnoredHostInput(input, data);
        return 0;
    }
    ModalDialogSetPresenter_nid_postfix(true);
    IdleCapture(input, data, false);
    IdleCapture(input, data, true);

    input.HandleEvent(Key(SDL_KEYDOWN, SDL_SCANCODE_B), Window);
    Require(Read(data) == 1 && data[0].key_code[0] == 0x05, "a key press did not reach the title without a dialog");
    OpenDialog();
    input.HandleEvent(Key(SDL_KEYUP, SDL_SCANCODE_B), Window);
    Require(Read(data) == 1 && data[0].length == 1 && data[0].key_code[0] == 0, "the held key was not released when the dialog started taking keys");
    input.HandleEvent(Key(SDL_KEYDOWN, SDL_SCANCODE_A), Window);
    input.HandleEvent(Key(SDL_KEYUP, SDL_SCANCODE_A), Window);
    input.HandleEvent(Key(SDL_KEYDOWN, SDL_SCANCODE_RETURN), Window);
    Require(Read(data) == 0, "a key press or release reached the title while a dialog was shown");
    ModalDialogClose_nid_postfix();
    input.HandleEvent(Key(SDL_KEYDOWN, SDL_SCANCODE_A), Window);
    Require(Read(data) == 1 && data[0].key_code[0] == 0x04, "a key press did not reach the title after the dialog closed");
    input.HandleEvent(Key(SDL_KEYUP, SDL_SCANCODE_A), Window);
    Require(Read(data) == 1 && data[0].key_code[0] == 0, "a key release did not reach the title after the dialog closed");
    ModalDialogReset_nid_postfix();

    OpenDialog();
    input.HandleEvent(Key(SDL_KEYDOWN, SDL_SCANCODE_A), Window);
    Require(Read(data) == 1 && data[0].length == 1 && data[0].key_code[0] == 0, "a dialog that starts taking keys on a key press did not reset them");
    Require(Read(data) == 0, "the key press itself reached the title");
    ModalDialogClose_nid_postfix();
    ModalDialogReset_nid_postfix();

    input.HandleEvent(Key(SDL_KEYDOWN, SDL_SCANCODE_A), Window);
    Require(Read(data) == 1 && data[0].length == 1 && data[0].key_code[0] == 0x04, "a key press did not reach the title before the repeat dialog test");
    OpenDialog();
    input.HandleEvent(Key(SDL_KEYDOWN, SDL_SCANCODE_A, 1), Window);
    Require(Read(data) == 1 && data[0].length == 1 && data[0].key_code[0] == 0, "a repeated key event did not release held keys when the dialog opened");
    input.HandleEvent(Key(SDL_KEYDOWN, SDL_SCANCODE_A, 1), Window);
    input.HandleEvent(Key(SDL_KEYDOWN, SDL_SCANCODE_B), Window);
    input.HandleEvent(Key(SDL_KEYUP, SDL_SCANCODE_A), Window);
    Require(Read(data) == 0, "key events while the dialog remained open published input");
    ModalDialogClose_nid_postfix();
    ModalDialogReset_nid_postfix();
    input.HandleEvent(Key(SDL_KEYDOWN, SDL_SCANCODE_A, 1), Window);
    Require(Read(data) == 0, "a repeated key event published input after the dialog closed");
    input.HandleEvent(Key(SDL_KEYDOWN, SDL_SCANCODE_A), Window);
    Require(Read(data) == 1 && data[0].length == 1 && data[0].key_code[0] == 0x04, "normal key press did not resume after the dialog closed");
    input.HandleEvent(Key(SDL_KEYUP, SDL_SCANCODE_A), Window);
    Require(Read(data) == 1 && data[0].length == 1 && data[0].key_code[0] == 0, "normal key release did not resume after the dialog closed");

    input.HandleEvent(Key(SDL_KEYDOWN, SDL_SCANCODE_B), Window);
    Require(Read(data) == 1 && data[0].key_code[0] == 0x05, "a key press did not reach the title before the IME dialog took the keyboard");
    ImeSetHostTextSink_nid_no_patch(&IgnoreText);
    input.HandleEvent(Key(SDL_KEYDOWN, SDL_SCANCODE_A), Window);
    Require(Read(data) == 1 && data[0].length == 1 && data[0].key_code[0] == 0, "the held key was not released when the IME dialog took the keyboard");
    input.HandleEvent(Key(SDL_KEYUP, SDL_SCANCODE_B), Window);
    input.HandleEvent(Key(SDL_KEYDOWN, SDL_SCANCODE_ESCAPE), Window);
    Require(Read(data) == 0, "a key press or release reached the title while the IME dialog held the keyboard");
    ImeSetHostTextSink_nid_no_patch(nullptr);
    input.HandleEvent(Key(SDL_KEYDOWN, SDL_SCANCODE_A), Window);
    Require(Read(data) == 1 && data[0].key_code[0] == 0x04, "a key press did not reach the title after the IME dialog released the keyboard");
    input.HandleEvent(Key(SDL_KEYUP, SDL_SCANCODE_A), Window);
    Require(Read(data) == 1 && data[0].key_code[0] == 0, "a key release did not reach the title after the IME dialog released the keyboard");

    for (const bool endsBeforeLoss : {false, true}) {
        CaptureAtFocusLoss(input, data, false, endsBeforeLoss);
        CaptureAtFocusLoss(input, data, true, endsBeforeLoss);
    }
    ModalDialogSetPresenter_nid_postfix(false);
    Require(sceKeyboardClose(KEYBOARD_HANDLE) == KEYBOARD_OK, "close failed");
}
