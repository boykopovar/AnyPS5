#include "prx/libSceVideoOut/include/KeyboardInput.hpp"
#include "prx/libSceVideoOut/include/HostInputIgnored.hpp"
#include "prx/libSceKeyboard/include/KeyboardState.hpp"
#include "prx/libSceIme/include/ModalDialog.hpp"
#include "prx/libSceIme/include/ImeInput.hpp"

#include "SDL_keyboard.h"

namespace {

std::uint32_t LockLeds(Uint16 mods) {
    std::uint32_t led = 0;
    if ((mods & KMOD_NUM) != 0) led |= KEYBOARD_LED_NUM_LOCK;
    if ((mods & KMOD_CAPS) != 0) led |= KEYBOARD_LED_CAPS_LOCK;
    if ((mods & KMOD_SCROLL) != 0) led |= KEYBOARD_LED_SCROLL_LOCK;
    return led;
}

}

void KeyboardInput::UpdateCapture() {
    if (!focused || HostInputIgnored()) return;
    const bool captured = ModalDialogCapturesInput_nid_postfix() || ImeCapturesHostText_nid_postfix();
    if (captured && !suspended) {
        KeyboardInputEvent input{};
        input.resetKeys = true;
        KeyboardPublishInput_nid_postfix(input);
    } else if (!captured && capturedLeds) {
        KeyboardInputEvent input{};
        input.ledOnly = true;
        input.led = *capturedLeds;
        capturedLeds.reset();
        KeyboardPublishInput_nid_postfix(input);
    }
    suspended = captured;
}

void KeyboardInput::HandleEvent(const SDL_Event& event, unsigned windowId) {
    if (event.type != SDL_WINDOWEVENT && HostInputIgnored()) return;
    KeyboardInputEvent input{};
    switch (event.type) {
        case SDL_KEYDOWN:
        case SDL_KEYUP:
            if (event.key.windowID != windowId || !focused) return;
            UpdateCapture();
            if (event.key.repeat != 0) return;
            if (event.key.keysym.scancode <= SDL_SCANCODE_UNKNOWN || event.key.keysym.scancode > SDL_SCANCODE_RGUI) return;
            input.keyCode = static_cast<std::uint16_t>(event.key.keysym.scancode);
            input.pressed = event.type == SDL_KEYDOWN;
            input.led = LockLeds(event.key.keysym.mod);
            if (suspended) {
                capturedLeds = input.led;
                return;
            }
            break;
        case SDL_WINDOWEVENT:
            if (event.window.windowID != windowId) return;
            if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                focused = false;
                if (suspended) return;
                input.resetKeys = true;
            } else if (event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) {
                if (!focused && capturedLeds) capturedLeds = LockLeds(SDL_GetModState());
                focused = true;
                input.connectionChange = true;
            } else if (event.window.event == SDL_WINDOWEVENT_CLOSE) {
                focused = false;
                input.connectionChange = true;
                capturedLeds.reset();
                input.connected = false;
            } else {
                return;
            }
            break;
        default:
            return;
    }
    KeyboardPublishInput_nid_postfix(input);
}
