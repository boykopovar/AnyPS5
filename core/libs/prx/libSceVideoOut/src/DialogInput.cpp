#include "prx/libSceVideoOut/include/DialogInput.hpp"
#include "prx/libSceAgcDriver/Execution/include/Presentation.hpp"
#include "prx/libSceIme/include/ImeInput.hpp"
#include "prx/libSceIme/include/ModalDialog.hpp"

#include "SDL_keyboard.h"
#include "SDL_mouse.h"
#include "SDL_timer.h"
#include "SDL_vulkan.h"

#include <chrono>

namespace {

void ClickDialog(SDL_Window* window, const SDL_MouseButtonEvent& button) {
    if (SDL_GetWindowFlags(window) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED)) return;
    int width = 0;
    int height = 0;
    int drawableWidth = 0;
    int drawableHeight = 0;
    SDL_GetWindowSize(window, &width, &height);
    SDL_Vulkan_GetDrawableSize(window, &drawableWidth, &drawableHeight);
    if (button.x < 0 || button.y < 0 || button.x >= width || button.y >= height || drawableWidth <= 0 || drawableHeight <= 0) return;
    const auto x = static_cast<std::uint32_t>(static_cast<std::int64_t>(button.x) * drawableWidth / width);
    const auto y = static_cast<std::uint32_t>(static_cast<std::int64_t>(button.y) * drawableHeight / height);
    std::size_t index = ModalDialogNoButton;
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    const auto age = SDL_GetTicks() - button.timestamp;
    const auto eventTimeMs = std::chrono::duration_cast<std::chrono::milliseconds>(now).count() - age;
    const auto generation = AgcDriverHitTestDialog_nid_postfix(x, y, drawableWidth, drawableHeight, eventTimeMs, index);
    if (generation != 0) ModalDialogChoose_nid_postfix(generation, index);
}

}

void DialogInput::HandleEvent(const SDL_Event& event, unsigned windowId) {
    ModalDialogInputKind kind;
    switch (event.type) {
        case SDL_TEXTEDITING:
        case SDL_TEXTEDITING_EXT:
        case SDL_TEXTINPUT:
            textInput.HandleEvent(event, windowId);
            return;
        case SDL_KEYDOWN:
            if (event.key.windowID != windowId) return;
            if (ImeCapturesKeyboard_nid_postfix()) {
                textInput.HandleEvent(event, windowId);
                return;
            }
            switch (event.key.keysym.scancode) {
                case SDL_SCANCODE_LEFT:
                case SDL_SCANCODE_UP:
                    kind = ModalDialogInputKind::Previous;
                    break;
                case SDL_SCANCODE_RIGHT:
                case SDL_SCANCODE_DOWN:
                    kind = ModalDialogInputKind::Next;
                    break;
                case SDL_SCANCODE_TAB:
                    kind = (event.key.keysym.mod & KMOD_SHIFT) != 0 ? ModalDialogInputKind::Previous : ModalDialogInputKind::Next;
                    break;
                case SDL_SCANCODE_RETURN:
                case SDL_SCANCODE_KP_ENTER:
                case SDL_SCANCODE_SPACE:
                    if (event.key.repeat != 0) return;
                    kind = ModalDialogInputKind::Confirm;
                    break;
                case SDL_SCANCODE_ESCAPE:
                    if (event.key.repeat != 0) return;
                    kind = ModalDialogInputKind::Cancel;
                    break;
                default:
                    return;
            }
            break;
        case SDL_MOUSEWHEEL: {
            if (event.wheel.windowID != windowId || event.wheel.y == 0) return;
            const bool previous = (event.wheel.y > 0) != (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED);
            kind = previous ? ModalDialogInputKind::Previous : ModalDialogInputKind::Next;
            break;
        }
        case SDL_MOUSEBUTTONDOWN:
            if (event.button.windowID != windowId) return;
            if (event.button.button == SDL_BUTTON_LEFT) {
                if (!ModalDialogCapturesInput_nid_postfix()) return;
                auto* window = SDL_GetWindowFromID(windowId);
                if (window && SDL_GetRelativeMouseMode() == SDL_FALSE && SDL_ShowCursor(SDL_QUERY) == SDL_ENABLE) {
                    ClickDialog(window, event.button);
                    return;
                }
                kind = ModalDialogInputKind::Confirm;
            } else if (event.button.button == SDL_BUTTON_RIGHT) kind = ModalDialogInputKind::Cancel;
            else return;
            break;
        default:
            return;
    }
    ModalDialogPublishInput_nid_postfix(kind);
}
