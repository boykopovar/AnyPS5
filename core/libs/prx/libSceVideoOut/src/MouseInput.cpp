#include "prx/libSceVideoOut/include/MouseInput.hpp"
#include "prx/libSceVideoOut/include/HostInputIgnored.hpp"
#include "prx/libSceMouse/include/MouseState.hpp"
#include "prx/libSceIme/include/ModalDialog.hpp"
#include "prx/libSceIme/include/ImeInput.hpp"

#include "SDL_mouse.h"
#include "SDL_video.h"
#include <algorithm>
#include <limits>
#include <cstdio>

namespace {

bool DialogCapturesInput() {
    return ModalDialogCapturesInput_nid_postfix() || ImeCapturesHostText_nid_postfix();
}

}

void MouseInput::UpdateDialogCapture() {
    if (!focused || HostInputIgnored()) return;
    const bool active = DialogCapturesInput();
    if (active && !suspended) {
        MouseInputEvent release{};
        release.resetButtonsIfHeld = true;
        MousePublishInput_nid_no_patch(release);
    }
    suspended = active;
}

void MouseInput::HandleEvent(const SDL_Event& event, unsigned windowId) {
    if (event.type != SDL_WINDOWEVENT && HostInputIgnored()) return;
    MouseInputEvent input{};
    switch (event.type) {
        case SDL_MOUSEMOTION:
            if (event.motion.windowID != windowId || !focused || padOwnsMouse || DialogCapturesInput()) return;
            input.x = xAxis.Scale(event.motion.xrel);
            input.y = yAxis.Scale(event.motion.yrel);
            input.countsX = event.motion.xrel;
            input.countsY = event.motion.yrel;
            break;
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:
            if (event.button.windowID != windowId || !focused) return;
            if (padOwnsMouse && event.type == SDL_MOUSEBUTTONDOWN) return;
            UpdateDialogCapture();
            if (suspended) return;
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
    const bool xChanged = !xAxis.Matches(sourceWidth, presentedWidth);
    const bool yChanged = !yAxis.Matches(sourceHeight, presentedHeight);
    if (!xChanged && !yChanged) return;
    const double x = static_cast<double>(sourceWidth) / static_cast<double>(presentedWidth);
    const double y = static_cast<double>(sourceHeight) / static_cast<double>(presentedHeight);
    std::fprintf(stderr, "[mouse] video driver %s: guest %ux%u presented at %ux%u, delta scale %.4f x %.4f\n", SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "?", sourceWidth, sourceHeight, presentedWidth, presentedHeight, x, y);
    if (xChanged) xAxis = {sourceWidth, presentedWidth};
    if (yChanged) yAxis = {sourceHeight, presentedHeight};
}

bool MouseInput::Axis::Matches(std::uint32_t src, std::uint32_t dst) const {
    return static_cast<std::uint64_t>(source) * dst == static_cast<std::uint64_t>(src) * presented;
}

std::int32_t MouseInput::Axis::Scale(std::int32_t delta) {
    const std::int64_t units = static_cast<std::int64_t>(delta) * source + remainder;
    remainder = units % presented;
    const auto pixels = units / presented;
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(pixels, std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::max()));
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
    xAxis.remainder = 0;
    yAxis.remainder = 0;
    captured = wanted;
}
