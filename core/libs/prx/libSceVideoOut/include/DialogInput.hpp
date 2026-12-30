#ifndef CORE_LIBS_PRX_LIBSCEVIDEOOUT_DIALOGINPUT_HPP
#define CORE_LIBS_PRX_LIBSCEVIDEOOUT_DIALOGINPUT_HPP

#include "prx/libSceVideoOut/include/ImeTextInput.hpp"

#include "SDL_events.h"

class DialogInput {
public:
    explicit DialogInput(ImeTextInput::ClipboardProvider clipboard = nullptr) { textInput.SetClipboardProvider(clipboard); }
    void HandleEvent(const SDL_Event& event, unsigned windowId);

private:
    ImeTextInput textInput;
};

#endif
