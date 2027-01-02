#include "prx/libSceIme/include/ImeInput.hpp"
#include "prx/libSceIme/include/ModalDialog.hpp"
#include "prx/libSceVideoOut/include/DialogInput.hpp"
#include "prx/libScePad/include/InputMapping.hpp"
#include "prx/libScePad/include/KeyboardMouse.hpp"
#include "SDL.h"
#include "SDL_events.h"
#include "SDL_keyboard.h"
#include "SDL_mouse.h"
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <stdexcept>
#include <string>
#undef main

namespace {

constexpr unsigned Window = 7;

void Require(bool condition, const char* reason) {
    if (!condition) {
        std::fprintf(stderr, "dialog input: %s\n", reason);
        std::abort();
    }
}

SDL_Event Key(SDL_Scancode scancode, unsigned window = Window, std::uint8_t repeat = 0, std::uint16_t mod = 0) {
    SDL_Event event{};
    event.type = SDL_KEYDOWN;
    event.key.windowID = window;
    event.key.repeat = repeat;
    event.key.keysym.scancode = scancode;
    event.key.keysym.mod = mod;
    return event;
}

SDL_Event Wheel(int y, unsigned window = Window, std::uint32_t direction = SDL_MOUSEWHEEL_NORMAL) {
    SDL_Event event{};
    event.type = SDL_MOUSEWHEEL;
    event.wheel.windowID = window;
    event.wheel.y = y;
    event.wheel.direction = direction;
    return event;
}

SDL_Event Button(std::uint8_t button, unsigned window = Window) {
    SDL_Event event{};
    event.type = SDL_MOUSEBUTTONDOWN;
    event.button.windowID = window;
    event.button.button = button;
    return event;
}

void CheckPreeditFocus(DialogInput& input) {
    static std::u16string preedit;
    ImeSetHostPreeditSink_nid_no_patch([](const char16_t* text, std::size_t size, std::int32_t, std::int32_t) {
        preedit.assign(text, size);
    });
    SDL_Event edit{};
    edit.type = SDL_TEXTEDITING;
    edit.edit.windowID = Window;
    edit.edit.text[0] = 'k';
    edit.edit.text[1] = 'a';
    input.HandleEvent(edit, Window);
    Require(preedit == u"ka", "the IME did not receive the preedit");

    SDL_Event focus{};
    focus.type = SDL_WINDOWEVENT;
    focus.window.windowID = Window + 1;
    focus.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
    input.HandleEvent(focus, Window);
    focus.window.windowID = Window;
    focus.window.event = SDL_WINDOWEVENT_FOCUS_GAINED;
    input.HandleEvent(focus, Window);
    Require(preedit == u"ka", "another window losing focus or this window gaining focus cleared the preedit");
    focus.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
    input.HandleEvent(focus, Window);
    Require(preedit.empty(), "the preedit survived focus loss");
    ImeSetHostPreeditSink_nid_no_patch(nullptr);
}

std::size_t Focus() {
    ModalDialogView view;
    Require(ModalDialogReadView_nid_postfix(view), "no dialog is shown");
    for (std::size_t index = 0; index < view.buttons.size(); ++index) {
        if (view.buttons[index].selected) return index;
    }
    return ModalDialogNoButton;
}

ModalDialogState State(std::size_t* chosen = nullptr) {
    std::size_t value = 0;
    const auto state = ModalDialogPoll_nid_postfix(value);
    if (chosen != nullptr) *chosen = value;
    return state;
}

void Open() {
    ModalDialogRequest request;
    request.message = u"Choose";
    request.buttons = {u"A", u"B", u"C"};
    request.focus = 0;
    request.cancel = 2;
    Require(ModalDialogOpen_nid_postfix(request), "the dialog did not open");
}

void TestToggleBorderlessPadChord() {
    Pad::InputConfiguration configuration{{Pad::InputMapping.begin(), Pad::InputMapping.end()}, {}};
    std::istringstream stream("ToggleBorderless = PAD:L1+R1\n");
    Pad::ApplyInputMapping(configuration, stream, "test");
    const std::uint32_t expectedChord = static_cast<std::uint32_t>(Pad::PadButton::L1) | static_cast<std::uint32_t>(Pad::PadButton::R1);
    bool found = false;
    for (const auto& binding : configuration.bindings) {
        if (binding.control == Pad::InputControl::ToggleBorderless) {
            Require(!found && binding.padButtons == expectedChord && binding.key == SDL_SCANCODE_UNKNOWN && binding.mouseButton == Pad::MouseButton::None,
                "ToggleBorderless did not map exclusively to PAD:L1+R1");
            found = true;
        }
    }
    Require(found, "ToggleBorderless PAD chord binding missing");

    Pad::KeyboardMouse keyboardMouse(configuration);
    const std::uint32_t l1 = static_cast<std::uint32_t>(Pad::PadButton::L1);
    Require(!keyboardMouse.PadChordRequests(l1).toggleBorderless, "partial PAD chord triggered ToggleBorderless");
    Require(keyboardMouse.PadChordRequests(expectedChord).toggleBorderless, "PAD:L1+R1 chord did not trigger ToggleBorderless");
    Require(!keyboardMouse.PadChordRequests(expectedChord).toggleBorderless, "held PAD:L1+R1 chord re-triggered ToggleBorderless");
    Require(!keyboardMouse.PadChordRequests(0).toggleBorderless, "releasing PAD:L1+R1 chord triggered ToggleBorderless");
    Require(keyboardMouse.PadChordRequests(expectedChord).toggleBorderless, "re-pressing PAD:L1+R1 chord did not trigger ToggleBorderless");

    const auto expectThrow = [](const char* text, const char* reason) {
        Pad::InputConfiguration bad{};
        std::istringstream badStream(text);
        bool threw = false;
        try {
            Pad::ApplyInputMapping(bad, badStream, "test");
        } catch (const std::runtime_error&) {
            threw = true;
        }
        Require(threw, reason);
    };
    expectThrow("ToggleBorderless = MOUSE:LEFT\n", "ToggleBorderless accepted a MOUSE binding");
    expectThrow("Cross = PAD:L1+R1\n", "Cross accepted a PAD chord binding");
}

}

int main() {
    TestToggleBorderlessPadChord();

    DialogInput input;
    CheckPreeditFocus(input);
    ModalDialogSetPresenter_nid_postfix(true);

    input.HandleEvent(Key(SDL_SCANCODE_RETURN), Window);
    Require(State() == ModalDialogState::Idle, "a key answered a dialog that is not open");

    Open();
    input.HandleEvent(Key(SDL_SCANCODE_RIGHT), Window);
    Require(Focus() == 1, "Right did not focus the next button");
    input.HandleEvent(Key(SDL_SCANCODE_TAB), Window);
    Require(Focus() == 2, "Tab did not focus the next button");
    input.HandleEvent(Key(SDL_SCANCODE_TAB, Window, 0, KMOD_LSHIFT), Window);
    Require(Focus() == 1, "Shift+Tab did not focus the previous button");
    input.HandleEvent(Key(SDL_SCANCODE_UP), Window);
    Require(Focus() == 0, "Up did not focus the previous button");
    input.HandleEvent(Key(SDL_SCANCODE_DOWN), Window);
    Require(Focus() == 1, "Down did not focus the next button");
    input.HandleEvent(Key(SDL_SCANCODE_LEFT), Window);
    Require(Focus() == 0, "Left did not focus the previous button");
    input.HandleEvent(Wheel(-1), Window);
    Require(Focus() == 1, "the wheel down did not focus the next button");
    input.HandleEvent(Wheel(1), Window);
    Require(Focus() == 0, "the wheel up did not focus the previous button");
    input.HandleEvent(Wheel(0), Window);
    Require(Focus() == 0, "a zero wheel step moved the focus");
    input.HandleEvent(Wheel(1, Window, SDL_MOUSEWHEEL_FLIPPED), Window);
    Require(Focus() == 1, "a flipped wheel up did not focus the next button");
    input.HandleEvent(Wheel(-1, Window, SDL_MOUSEWHEEL_FLIPPED), Window);
    Require(Focus() == 0, "a flipped wheel down did not focus the previous button");
    input.HandleEvent(Wheel(1, Window, SDL_MOUSEWHEEL_FLIPPED), Window);
    Require(Focus() == 1, "a flipped wheel up did not focus the next button before INT_MIN check");
    input.HandleEvent(Wheel(INT_MIN, Window, SDL_MOUSEWHEEL_FLIPPED), Window);
    Require(Focus() == 0, "a flipped INT_MIN wheel did not focus the previous button");
    input.HandleEvent(Wheel(0, Window, SDL_MOUSEWHEEL_FLIPPED), Window);
    Require(Focus() == 0, "a zero flipped wheel step moved the focus");
    input.HandleEvent(Wheel(1, Window + 1, SDL_MOUSEWHEEL_FLIPPED), Window);
    Require(Focus() == 0, "a flipped wheel event for another window moved the focus");

    input.HandleEvent(Key(SDL_SCANCODE_RIGHT, Window + 1), Window);
    input.HandleEvent(Wheel(-1, Window + 1), Window);
    input.HandleEvent(Button(SDL_BUTTON_LEFT, Window + 1), Window);
    input.HandleEvent(Key(SDL_SCANCODE_A), Window);
    input.HandleEvent(Button(SDL_BUTTON_MIDDLE), Window);
    Require(Focus() == 0 && State() == ModalDialogState::Showing, "an event for another window or an unmapped event reached the dialog");

    input.HandleEvent(Key(SDL_SCANCODE_RETURN, Window, 1), Window);
    input.HandleEvent(Key(SDL_SCANCODE_ESCAPE, Window, 1), Window);
    Require(State() == ModalDialogState::Showing, "a repeated Enter or Escape answered the dialog");

    input.HandleEvent(Key(SDL_SCANCODE_RETURN), Window);
    std::size_t chosen = 9;
    Require(State(&chosen) == ModalDialogState::Answered && chosen == 0, "Enter did not choose the focused button");

    Open();
    input.HandleEvent(Key(SDL_SCANCODE_RIGHT), Window);
    input.HandleEvent(Key(SDL_SCANCODE_SPACE), Window);
    Require(State(&chosen) == ModalDialogState::Answered && chosen == 1, "Space did not choose the focused button");

    Open();
    input.HandleEvent(Key(SDL_SCANCODE_ESCAPE), Window);
    Require(State(&chosen) == ModalDialogState::Answered && chosen == 2, "Escape did not choose the cancel button");

    Open();
    input.HandleEvent(Button(SDL_BUTTON_RIGHT), Window);
    Require(State(&chosen) == ModalDialogState::Answered && chosen == 2, "a right click did not choose the cancel button");

    Open();
    input.HandleEvent(Wheel(-1), Window);
    input.HandleEvent(Button(SDL_BUTTON_LEFT), Window);
    Require(State(&chosen) == ModalDialogState::Answered && chosen == 1, "a left click did not choose the focused button");

    Open();
    input.HandleEvent(Key(SDL_SCANCODE_KP_ENTER), Window);
    Require(State(&chosen) == ModalDialogState::Answered && chosen == 0, "the keypad Enter did not choose the focused button");
    for (const auto key : {SDL_SCANCODE_RETURN, SDL_SCANCODE_KP_ENTER, SDL_SCANCODE_ESCAPE}) {
        Open();
        static ImeHostInputKind action;
        static int calls;
        calls = 0;
        ImeSetHostTextSink_nid_no_patch([](ImeHostInputKind kind, const char16_t*, std::size_t) {
            action = kind;
            ++calls;
            ImeSetHostTextSink_nid_no_patch(nullptr);
        });
        input.HandleEvent(Key(key), Window);
        const bool cancel = key == SDL_SCANCODE_ESCAPE;
        Require(calls == 1 && action == (cancel ? ImeHostInputKind::Escape : ImeHostInputKind::Enter), "the key did not finish the IME");
        Require(!ImeCapturesKeyboard_nid_postfix() && State() == ModalDialogState::Showing, "the same key also answered the dialog under the IME");
        input.HandleEvent(Key(key), Window);
        Require(State(&chosen) == ModalDialogState::Answered && chosen == (cancel ? 2u : 0u), "the next key did not reach the dialog");
    }
    ModalDialogSetPresenter_nid_postfix(false);
}
