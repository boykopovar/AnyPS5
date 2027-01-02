#include "prx/libSceMouse/include/Api.hpp"
#include "prx/libSceVideoOut/include/MouseInput.hpp"
#include "prx/libSceMouse/include/mouse_structs.h"
#include "prx/libSceIme/include/ModalDialog.hpp"
#include "prx/libSceIme/include/ImeInput.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "SDL.h"
#include "SDL_events.h"
#include "SDL_mouse.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#undef main

namespace {

void Require(bool condition, const char* reason) {
    if (!condition) {
        std::fprintf(stderr, "mouse input: %s\n", reason);
        std::abort();
    }
}

SDL_Event Motion(unsigned windowId, int xrel, int yrel) {
    SDL_Event event{};
    event.type = SDL_MOUSEMOTION;
    event.motion.windowID = windowId;
    event.motion.xrel = xrel;
    event.motion.yrel = yrel;
    return event;
}

SDL_Event Wheel(unsigned windowId, int y) {
    SDL_Event event{};
    event.type = SDL_MOUSEWHEEL;
    event.wheel.windowID = windowId;
    event.wheel.y = y;
    return event;
}

SDL_Event Button(unsigned windowId, std::uint8_t button, bool pressed) {
    SDL_Event event{};
    event.type = pressed ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
    event.button.windowID = windowId;
    event.button.button = button;
    return event;
}

SDL_Event Window(unsigned windowId, std::uint8_t kind) {
    SDL_Event event{};
    event.type = SDL_WINDOWEVENT;
    event.window.windowID = windowId;
    event.window.event = kind;
    return event;
}
void CaptureDecision(MouseInput& input, std::int32_t handle) {
    Require(!input.CaptureWanted(true, false), "an inactive window wants capture at startup");
    Require(input.CaptureWanted(true, true), "a focused window with an open mouse does not want the capture");
    Require(!input.CaptureWanted(false, true), "the pad's mouse-to-stick toggle does not release the capture");
    Require(!input.CaptureWanted(true, false), "focus loss before the window event keeps capture");
    input.HandleEvent(Window(3, SDL_WINDOWEVENT_FOCUS_LOST), 3);
    Require(!input.CaptureWanted(true, true), "losing focus does not release the capture");
    input.HandleEvent(Window(3, SDL_WINDOWEVENT_FOCUS_GAINED), 3);
    Require(input.CaptureWanted(true, true), "regaining focus does not restore the capture");
    input.HandleEvent(Window(4, SDL_WINDOWEVENT_FOCUS_LOST), 3);
    Require(input.CaptureWanted(true, true), "another window's focus loss released the capture");
    Require(sceMouseClose(handle) == 0, "close failed");
    Require(!input.CaptureWanted(true, true), "a closed mouse keeps the capture");
    Require(sceMouseOpen(255, 0, 0, nullptr) >= 0, "reopen failed");
    Require(input.CaptureWanted(true, true), "a reopened mouse does not want the capture");
    input.HandleEvent(Window(3, SDL_WINDOWEVENT_CLOSE), 3);
    Require(!input.CaptureWanted(true, true), "a closed window keeps the capture");
    input.HandleEvent(Window(3, SDL_WINDOWEVENT_FOCUS_GAINED), 3);
}
void CaptureApplied(MouseInput& input) {
    SDL_SetHint("SDL_VIDEODRIVER", "dummy");
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        std::fprintf(stderr, "mouse input: SDL video unavailable (%s): capture application not checked\n", SDL_GetError());
        return;
    }
    input.UpdateCapture(true, true);
    const bool applied = SDL_GetRelativeMouseMode() == SDL_TRUE;
    if (applied) {
        input.UpdateCapture(true, false);
        Require(SDL_GetRelativeMouseMode() == SDL_FALSE, "capture stays applied after window focus loss");
        input.UpdateCapture(true, true);
        Require(SDL_GetRelativeMouseMode() == SDL_TRUE, "capture was not restored after window focus returned");
        input.UpdateCapture(false, false);
        Require(SDL_GetRelativeMouseMode() == SDL_TRUE, "mouse-to-stick mode lost relative mouse mode");
        Require(SDL_SetRelativeMouseMode(SDL_FALSE) == 0, "mouse-to-stick mode could not release relative mode");
        input.UpdateCapture(true, true);
        Require(SDL_GetRelativeMouseMode() == SDL_TRUE, "guest mouse capture was not restored after mouse-to-stick mode");
        input.UpdateCapture(false, true);
        Require(SDL_SetRelativeMouseMode(SDL_FALSE) == 0, "relative mouse mode could not be reset");
    }
    std::printf("mouse input: SDL %s relative mode under the %s driver\n", applied ? "applied" : "refused", SDL_GetCurrentVideoDriver());
    SDL_Quit();
}
void Sum(std::int32_t handle, std::int32_t& x, std::int32_t& y) {
    MouseData data[MOUSE_MAX_DATA_NUM]{};
    const int count = sceMouseRead(handle, data, MOUSE_MAX_DATA_NUM);
    Require(count >= 0, "read failed");
    x = 0;
    y = 0;
    for (int index = 0; index < count; ++index) {
        x += data[index].x_axis;
        y += data[index].y_axis;
    }
}

struct Drained {
    int count = 0;
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t wheel = 0;
    std::uint32_t buttons = 0;
};

Drained Drain(std::int32_t handle) {
    MouseData data[MOUSE_MAX_DATA_NUM]{};
    const int count = sceMouseRead(handle, data, MOUSE_MAX_DATA_NUM);
    Require(count >= 0, "read failed");
    Drained drained;
    drained.count = count;
    for (int index = 0; index < count; ++index) {
        drained.x += data[index].x_axis;
        drained.y += data[index].y_axis;
        drained.wheel += data[index].wheel;
        drained.buttons = data[index].buttons;
    }
    return drained;
}

void OpenDialog() {
    ModalDialogRequest request;
    request.message = u"Choose";
    request.buttons = {u"Yes", u"No"};
    Require(ModalDialogOpen_nid_postfix(request), "the dialog did not open");
}

void IgnoreText(ImeHostInputKind, const char16_t*, std::size_t) {
}

void IdleDialogCapture(MouseInput& input, std::int32_t handle, bool ime) {
    static_cast<void>(Drain(handle));
    ModalDialogSetPresenter_nid_postfix(true);
    input.HandleEvent(Button(3, SDL_BUTTON_LEFT, true), 3);
    input.HandleEvent(Button(3, SDL_BUTTON_RIGHT, true), 3);
    input.HandleEvent(Button(3, SDL_BUTTON_RIGHT, false), 3);
    Require(Drain(handle).buttons == 1, "the title did not receive the held left button");
    if (ime) ImeSetHostTextSink_nid_no_patch(&IgnoreText);
    else OpenDialog();
    input.UpdateDialogCapture();
    const auto released = Drain(handle);
    Require(released.count == 1 && released.buttons == 0, "a held mouse button survived idle dialog capture");
    input.UpdateDialogCapture();
    input.HandleEvent(Button(3, SDL_BUTTON_MIDDLE, true), 3);
    Require(Drain(handle).count == 0, "dialog capture repeated the mouse reset");
    if (ime) ImeSetHostTextSink_nid_no_patch(nullptr);
    else ModalDialogReset_nid_postfix();
    input.UpdateDialogCapture();
    input.HandleEvent(Motion(3, 1, 1), 3);
    const auto motion = Drain(handle);
    Require(motion.count == 1 && motion.buttons == 0, "motion restored a held button after the dialog closed");
    input.HandleEvent(Button(3, SDL_BUTTON_LEFT, false), 3);
    input.HandleEvent(Button(3, SDL_BUTTON_RIGHT, true), 3);
    Require(Drain(handle).buttons == 2, "the title did not regain its mouse after capture");
    Require(sceMouseClose(handle) == 0, "close failed with a held button");
    Require(sceMouseOpen(255, 0, 0, nullptr) == handle, "reopen failed");
    static_cast<void>(Drain(handle));
    OpenDialog();
    input.UpdateDialogCapture();
    Require(Drain(handle).count == 0, "capture published a mouse reset with no held buttons");
    ModalDialogReset_nid_postfix();
    input.UpdateDialogCapture();
    ModalDialogSetPresenter_nid_postfix(false);
}

void DialogButtonPress(MouseInput& input, std::int32_t handle) {
    static_cast<void>(Drain(handle));
    ModalDialogSetPresenter_nid_postfix(true);
    OpenDialog();
    input.HandleEvent(Button(3, SDL_BUTTON_LEFT, true), 3);
    Require(Drain(handle).buttons == 0, "a button press reached the title while a dialog was shown");
    ModalDialogClose_nid_postfix();
    input.HandleEvent(Button(3, SDL_BUTTON_LEFT, true), 3);
    Require(Drain(handle).buttons == 1, "a button press does not reach the title after the dialog closed");
    input.HandleEvent(Button(3, SDL_BUTTON_LEFT, false), 3);
    Require(Drain(handle).buttons == 0, "a button release does not reach the title");
    ModalDialogReset_nid_postfix();
    ModalDialogSetPresenter_nid_postfix(false);
}

void DialogButtonRelease(MouseInput& input, std::int32_t handle) {
    static_cast<void>(Drain(handle));
    ModalDialogSetPresenter_nid_postfix(true);
    input.HandleEvent(Button(3, SDL_BUTTON_RIGHT, true), 3);
    Require(Drain(handle).buttons == 2, "a button press does not reach the title without a dialog");
    OpenDialog();
    input.HandleEvent(Button(3, SDL_BUTTON_RIGHT, false), 3);
    auto drained = Drain(handle);
    Require(drained.count == 1 && drained.buttons == 0, "the held button was not released when the dialog started taking clicks");
    input.HandleEvent(Button(3, SDL_BUTTON_LEFT, true), 3);
    input.HandleEvent(Button(3, SDL_BUTTON_LEFT, false), 3);
    Require(Drain(handle).count == 0, "a button press or release reached the title while a dialog was shown");
    ModalDialogClose_nid_postfix();
    input.HandleEvent(Button(3, SDL_BUTTON_LEFT, true), 3);
    Require(Drain(handle).buttons == 1, "a button press does not reach the title after the dialog closed");
    input.HandleEvent(Button(3, SDL_BUTTON_LEFT, false), 3);
    Require(Drain(handle).buttons == 0, "a button release does not reach the title after the dialog closed");
    ModalDialogReset_nid_postfix();
    ModalDialogSetPresenter_nid_postfix(false);
}

void DialogMotionAndWheel(MouseInput& input, std::int32_t handle) {
    static_cast<void>(Drain(handle));
    ModalDialogSetPresenter_nid_postfix(true);
    input.HandleEvent(Wheel(3, 2), 3);
    auto drained = Drain(handle);
    Require(drained.wheel == 2, "the wheel does not reach the title without a dialog");
    OpenDialog();
    input.HandleEvent(Motion(3, 5, 5), 3);
    input.HandleEvent(Wheel(3, 2), 3);
    drained = Drain(handle);
    Require(drained.count == 0, "motion or wheel reached the title while a dialog was shown");
    ModalDialogClose_nid_postfix();
    input.HandleEvent(Motion(3, 4, 6), 3);
    drained = Drain(handle);
    Require(drained.x == 8 && drained.y == 12, "motion does not reach the title after the dialog closed");
    ModalDialogReset_nid_postfix();
    ModalDialogSetPresenter_nid_postfix(false);
}

void IgnoredHostInput(MouseInput& input, std::int32_t handle) {
    static_cast<void>(Drain(handle));
    input.HandleEvent(Motion(3, 10, -7), 3);
    input.HandleEvent(Button(3, SDL_BUTTON_LEFT, true), 3);
    input.HandleEvent(Button(3, SDL_BUTTON_LEFT, false), 3);
    input.HandleEvent(Wheel(3, 2), 3);
    Require(Drain(handle).count == 0, "motion, a button or the wheel reached the title with APS5_NO_PAD_INPUT");
    Require(!input.CaptureWanted(true, true), "APS5_NO_PAD_INPUT does not keep the pointer free");
    input.HandleEvent(Window(3, SDL_WINDOWEVENT_FOCUS_LOST), 3);
    input.HandleEvent(Window(3, SDL_WINDOWEVENT_FOCUS_GAINED), 3);
    Require(Drain(handle).count > 0, "a focus change does not reach the title with APS5_NO_PAD_INPUT");
}

}

int main(int argc, char**) {
    Require(sceMouseInit() == 0, "init failed");
    const std::int32_t handle = sceMouseOpen(255, 0, 0, nullptr);
    Require(handle >= 0, "open failed");
    MouseInput input;
    if (argc > 1) {
        IgnoredHostInput(input, handle);
        return 0;
    }
    std::int32_t x = 0;
    std::int32_t y = 0;

    input.HandleEvent(Motion(3, 10, -7), 3);
    input.HandleEvent(Motion(4, 100, 100), 3);
    Sum(handle, x, y);
    Require(x == 10 && y == -7, "unscaled deltas are not passed through or another window's motion was not ignored");

    input.SetPresentation(1920, 1080, 1843, 1037);
    for (int step = 0; step < 5; ++step) input.HandleEvent(Motion(3, 10, -7), 3);
    Sum(handle, x, y);
    Require(x == 52 && y == -36, "deltas are not scaled by the presented image with sub-pixel carry");

    input.SetPresentation(1280, 720, 1920, 1080);
    input.HandleEvent(Motion(3, 1, -1), 3);
    input.SetPresentation(640, 360, 960, 540);
    input.HandleEvent(Motion(3, 1, -1), 3);
    input.HandleEvent(Motion(3, 1, -1), 3);
    Sum(handle, x, y);
    Require(x == 2 && y == -2, "three one-pixel motions at two thirds must reach two pixels even across an equivalent presentation");

    const auto resize = [&](std::uint32_t width, std::uint32_t height) {
        MouseInput stretched;
        stretched.SetPresentation(1280, 720, 1920, 1080);
        stretched.HandleEvent(Motion(3, 1, -1), 3);
        stretched.SetPresentation(1280, 720, width, height);
        stretched.HandleEvent(Motion(3, 1, -1), 3);
        Sum(handle, x, y);
    };
    resize(1920, 1440);
    Require(x == 1 && y == 0, "a height-only resize must preserve X carry and reset Y carry");
    resize(2560, 1080);
    Require(x == 0 && y == -1, "a width-only resize must reset X carry and preserve negative Y carry");

    input.SetPresentation(2560, 1440, 1920, 1080);
    for (int step = 0; step < 3; ++step) input.HandleEvent(Motion(3, -1, 1), 3);
    Sum(handle, x, y);
    Require(x == -4 && y == 4, "three one-pixel motions at four thirds must reach four pixels");

    input.SetPresentation(1920, 1080, 960, 540);
    input.HandleEvent(Motion(3, 1, 1), 3);
    input.HandleEvent(Motion(3, 1, 1), 3);
    Sum(handle, x, y);
    Require(x == 4 && y == 4, "a half-size presentation does not double the deltas");

    input.SetPresentation(0, 0, 0, 0);
    input.HandleEvent(Motion(3, 3, 3), 3);
    Sum(handle, x, y);
    Require(x == 6 && y == 6, "an empty presentation changed the scale");

    {
        SDL_Event leftDown{};
        leftDown.type = SDL_MOUSEBUTTONDOWN;
        leftDown.button.windowID = 3;
        leftDown.button.button = SDL_BUTTON_LEFT;
        leftDown.button.state = SDL_PRESSED;
        input.HandleEvent(leftDown, 3);
        MouseData data{};
        int read = sceMouseRead(handle, &data, 1);
        Require(read == 1, "failed to read mouse data");
        Require(data.buttons == 1, "left mouse button should use guest mouse bit 0");

        SDL_Event leftUp{};
        leftUp.type = SDL_MOUSEBUTTONUP;
        leftUp.button.windowID = 3;
        leftUp.button.button = SDL_BUTTON_LEFT;
        leftUp.button.state = SDL_RELEASED;
        input.HandleEvent(leftUp, 3);
        read = sceMouseRead(handle, &data, 1);
        Require(read == 1, "failed to read mouse data");
        Require(data.buttons == 0, "left mouse button up should clear guest mouse bit 0");

        SDL_Event rightDown{};
        rightDown.type = SDL_MOUSEBUTTONDOWN;
        rightDown.button.windowID = 3;
        rightDown.button.button = SDL_BUTTON_RIGHT;
        rightDown.button.state = SDL_PRESSED;
        input.HandleEvent(rightDown, 3);
        read = sceMouseRead(handle, &data, 1);
        Require(read == 1, "failed to read mouse data");
        Require(data.buttons == 2, "right mouse button should use guest mouse bit 1");

        SDL_Event rightUp{};
        rightUp.type = SDL_MOUSEBUTTONUP;
        rightUp.button.windowID = 3;
        rightUp.button.button = SDL_BUTTON_RIGHT;
        rightUp.button.state = SDL_RELEASED;
        input.HandleEvent(rightUp, 3);
        read = sceMouseRead(handle, &data, 1);
        Require(read == 1, "failed to read mouse data");
        Require(data.buttons == 0, "right mouse button up should clear guest mouse bit 1");

        SDL_Event middleDown{};
        middleDown.type = SDL_MOUSEBUTTONDOWN;
        middleDown.button.windowID = 3;
        middleDown.button.button = SDL_BUTTON_MIDDLE;
        middleDown.button.state = SDL_PRESSED;
        input.HandleEvent(middleDown, 3);
        read = sceMouseRead(handle, &data, 1);
        Require(read == 1, "failed to read mouse data");
        Require(data.buttons == 4, "middle mouse button should use guest mouse bit 2");

        SDL_Event middleUp{};
        middleUp.type = SDL_MOUSEBUTTONUP;
        middleUp.button.windowID = 3;
        middleUp.button.button = SDL_BUTTON_MIDDLE;
        middleUp.button.state = SDL_RELEASED;
        input.HandleEvent(middleUp, 3);
        read = sceMouseRead(handle, &data, 1);
        Require(read == 1, "failed to read mouse data");
        Require(data.buttons == 0, "middle mouse button up should clear guest mouse bit 2");
    }

    IdleDialogCapture(input, handle, false);
    IdleDialogCapture(input, handle, true);
    DialogMotionAndWheel(input, handle);
    DialogButtonPress(input, handle);
    DialogButtonRelease(input, handle);
    CaptureDecision(input, handle);
    CaptureApplied(input);
    std::puts("mouse input tests passed");
    return 0;
}
