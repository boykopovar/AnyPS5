#ifndef CORE_LIBS_PRX_LIBSCEVIDEOOUT_KEYBOARDINPUT_HPP
#define CORE_LIBS_PRX_LIBSCEVIDEOOUT_KEYBOARDINPUT_HPP

#include "SDL_events.h"

#include <cstdint>
#include <optional>

class KeyboardInput {
public:
    void UpdateCapture();
    void HandleEvent(const SDL_Event& event, unsigned windowId);

private:
    bool focused = true;
    bool suspended = false;
    std::optional<std::uint32_t> capturedLeds;
};

#endif
