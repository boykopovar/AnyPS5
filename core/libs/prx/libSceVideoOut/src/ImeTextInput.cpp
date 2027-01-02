#include "prx/libSceVideoOut/include/ImeTextInput.hpp"
#include "prx/libSceIme/include/ImeHostText.hpp"
#include "prx/libSceIme/include/ImeInput.hpp"

#include <algorithm>
#include <cstring>

#include "SDL_keyboard.h"

namespace {

void PublishPreedit(const char* text, std::size_t size, std::int32_t start, std::int32_t length) {
#ifdef __APPLE__
    const std::int64_t firstUnit = std::max(start, 0);
    const std::int64_t endUnit = firstUnit + std::max(length, 0);
    std::int64_t unit = 0;
    start = 0;
    length = 0;
    for (const char32_t point : ImeHostText::DecodeUtf8Lenient(text, size, true)) {
        if (unit >= endUnit) break;
        if (!ImeHostText::IsControl(point)) {
            if (unit < firstUnit) ++start;
            else ++length;
        }
        unit += point >= 0x10000 ? 2 : 1;
    }
#endif
    ImePublishPreedit_nid_postfix(text, size, start, length);
}

bool IsPasteShortcut(const SDL_KeyboardEvent& key) {
    const unsigned modifiers = key.keysym.mod;
    if ((modifiers & KMOD_ALT) != 0) return false;
#ifdef __APPLE__
    const bool command = (modifiers & KMOD_GUI) != 0;
#else
    const bool command = (modifiers & KMOD_CTRL) != 0;
#endif
    if (command && key.keysym.sym == SDLK_v) return true;
    return (modifiers & KMOD_SHIFT) != 0 && !command && key.keysym.scancode == SDL_SCANCODE_INSERT;
}

}

void ImeTextInput::HandleEvent(const SDL_Event& event, unsigned windowId) {
    ImeHostInput input{};
    switch (event.type) {
        case SDL_TEXTEDITING_EXT:
            if (event.editExt.windowID != windowId || event.editExt.text == nullptr) return;
            PublishPreedit(event.editExt.text, std::strlen(event.editExt.text), event.editExt.start, event.editExt.length);
            return;
        case SDL_TEXTEDITING: {
            if (event.edit.windowID != windowId) return;
            const auto& text = event.edit.text;
            const auto size = std::find(text, text + sizeof(text), '\0') - text;
            PublishPreedit(text, size, event.edit.start, event.edit.length);
            return;
        }
        case SDL_TEXTINPUT:
            if (event.text.windowID != windowId) return;
            static_assert(sizeof(input.text) >= sizeof(event.text.text));
            std::memcpy(input.text, event.text.text, sizeof(event.text.text));
            input.kind = ImeHostInputKind::Text;
            break;
        case SDL_KEYDOWN:
            if (event.key.windowID != windowId) return;
            if (IsPasteShortcut(event.key)) {
                if (event.key.repeat != 0 || clipboard == nullptr || !ImeCapturesKeyboard_nid_postfix()) return;
                std::string text;
                if (clipboard(text) && !text.empty()) ImePublishPaste_nid_postfix(text.data(), text.size());
                return;
            }
            switch (event.key.keysym.scancode) {
                case SDL_SCANCODE_BACKSPACE: input.kind = ImeHostInputKind::Backspace; break;
                case SDL_SCANCODE_DELETE: input.kind = ImeHostInputKind::Delete; break;
                case SDL_SCANCODE_LEFT: input.kind = ImeHostInputKind::Left; break;
                case SDL_SCANCODE_RIGHT: input.kind = ImeHostInputKind::Right; break;
                case SDL_SCANCODE_HOME:
                case SDL_SCANCODE_END:
                    input.kind = event.key.keysym.scancode == SDL_SCANCODE_HOME ? ImeHostInputKind::Home : ImeHostInputKind::End;
                    input.moveToLineBoundary = (event.key.keysym.mod & KMOD_CTRL) == 0;
                    break;
                case SDL_SCANCODE_RETURN:
                case SDL_SCANCODE_KP_ENTER:
                    if (event.key.repeat != 0) return;
                    input.kind = ImeHostInputKind::Enter;
                    break;
                case SDL_SCANCODE_ESCAPE:
                    if (event.key.repeat != 0) return;
                    input.kind = ImeHostInputKind::Escape;
                    break;
                default: return;
            }
            break;
        default:
            return;
    }
    ImePublishInput_nid_postfix(input);
}
