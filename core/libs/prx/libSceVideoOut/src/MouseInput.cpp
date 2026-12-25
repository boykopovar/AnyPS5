#include "prx/libSceVideoOut/include/MouseInput.hpp"
#include "prx/libSceVideoOut/include/HostInputIgnored.hpp"
#include "prx/libSceMouse/include/MouseState.hpp"
#include "prx/libSceIme/include/ModalDialog.hpp"
#include "prx/libSceIme/include/ImeInput.hpp"

#include "SDL_mouse.h"
#include "SDL_video.h"
#include <cmath>
#include <cstdio>

namespace {

bool DialogCapturesInput() {
    return ModalDialogCapturesInput_nid_postfix() || ImeCapturesHostText_nid_postfix();
}

}

void MouseInput::HandleEvent(const SDL_Event& event, unsigned windowId) {
    if (event.type != SDL_WINDOWEVENT && HostInputIgnored()) return;
    MouseInputEvent input{};
    switch (event.type) {
        case SDL_MOUSEMOTION:
            if (event.motion.windowID != windowId || !focused || padOwnsMouse || DialogCapturesInput()) return;
            input.x = scaled(event.motion.xrel, scaleX, remainderX);
            input.y = scaled(event.motion.yrel, scaleY, remainderY);
            input.countsX = event.motion.xrel;
            input.countsY = event.motion.yrel;
            break;
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:
            if (event.button.windowID != windowId || !focused) return;
            if (padOwnsMouse && event.type == SDL_MOUSEBUTTONDOWN) return;
            if (DialogCapturesInput()) {
                if (suspended) return;
                suspended = true;
                input.resetButtons = true;
                break;
            }
            suspended = false;
            switch (event.button.button) {
                case SDL_BUTTON_LEFT: input.button = 1; break;
                case SDL_BUTTON_RIGHT: input.button = 2; break;
                case SDL_BUTTON_MIDDLE: input.button = 4; break;
                default: return;
            }
            input.pressed = event.type == SDL_MOUSEBUTTONDOWN;
            break;
        case SDL_MOUSEWHEEL:
            if (event.wheel.windowID != windowId || !focused || padOwnsMouse || DialogCapturesInput()) return;
            input.wheel = event.wheel.y;
            input.tilt = event.wheel.x;
            if (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) {
                input.wheel = -input.wheel;
                input.tilt = -input.tilt;
            }
            if (input.wheel == 0 && input.tilt == 0) return;
            break;
        case SDL_WINDOWEVENT:
            if (event.window.windowID != windowId) return;
            if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                focused = false;
                input.resetButtons = true;
            } else if (event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) {
                focused = true;
                input.connectionChange = true;
            } else if (event.window.event == SDL_WINDOWEVENT_CLOSE) {
                focused = false;
                input.connectionChange = true;
                input.connected = false;
            } else {
                return;
            }
            break;
        default:
            return;
    }
    MousePublishInput_nid_no_patch(input);
}

void MouseInput::SetPresentation(std::uint32_t sourceWidth, std::uint32_t sourceHeight, std::uint32_t presentedWidth, std::uint32_t presentedHeight) {
    if (sourceWidth == 0 || sourceHeight == 0 || presentedWidth == 0 || presentedHeight == 0) return;
    const double x = static_cast<double>(sourceWidth) / static_cast<double>(presentedWidth);
    const double y = static_cast<double>(sourceHeight) / static_cast<double>(presentedHeight);
    if (x != scaleX || y != scaleY) {
        std::fprintf(stderr, "[mouse] video driver %s: guest %ux%u presented at %ux%u, delta scale %.4f x %.4f\n", SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "?", sourceWidth, sourceHeight, presentedWidth, presentedHeight, x, y);
        scaleX = x;
        scaleY = y;
        remainderX = 0.0;
        remainderY = 0.0;
    }
}

std::int32_t MouseInput::scaled(std::int32_t delta, double scale, double& remainder) {
    const double exact = static_cast<double>(delta) * scale + remainder;
    const double whole = std::trunc(exact);
    remainder = exact - whole;
    return static_cast<std::int32_t>(whole);
}

void MouseInput::SetPadOwnsMouse(bool owns) {
    if (owns == padOwnsMouse) return;
    padOwnsMouse = owns;
    if (!owns) return;
    MouseInputEvent release{};
    release.resetButtons = true;
    MousePublishInput_nid_no_patch(release);
}

bool MouseInput::CaptureWanted(bool allowed, bool windowFocused) const {
    return allowed && windowFocused && focused && !HostInputIgnored() && MouseIsOpen_nid_no_patch();
}

void MouseInput::UpdateCapture(bool allowed, bool windowFocused) {
    if (!allowed) {
        captured = false;
        return;
    }
    const bool wanted = CaptureWanted(allowed, windowFocused);
    if (wanted == captured && (SDL_GetRelativeMouseMode() == SDL_TRUE) == wanted) return;
    if (SDL_SetRelativeMouseMode(wanted ? SDL_TRUE : SDL_FALSE) != 0) {
        static bool warned = false;
        if (!warned) {
            warned = true;
            std::fprintf(stderr, "[mouse] relative mouse mode unavailable: %s\n", SDL_GetError());
        }
        return;
    }
    int ignoredX = 0;
    int ignoredY = 0;
    SDL_GetRelativeMouseState(&ignoredX, &ignoredY);
    remainderX = 0.0;
    remainderY = 0.0;
    captured = wanted;
}
