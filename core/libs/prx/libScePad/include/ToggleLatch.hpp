#ifndef CORE_LIBS_PRX_LIBSCEPAD_TOGGLELATCH_HPP
#define CORE_LIBS_PRX_LIBSCEPAD_TOGGLELATCH_HPP

#include <cstdint>

namespace Pad {

class ToggleLatch {
public:
    void Toggle(std::uint32_t buttons, bool fromMouse = false) {
        latched ^= buttons;
        mouseLatched &= ~buttons;
        if (fromMouse) mouseLatched |= latched & buttons;
    }

    bool Held(std::uint32_t buttons) const {
        return (latched & buttons) != 0;
    }

    bool MouseHeld(std::uint32_t buttons) const {
        return (mouseLatched & buttons) != 0;
    }

    bool ReleaseMouse() {
        if (mouseLatched == 0) return false;
        latched &= ~mouseLatched;
        mouseLatched = 0;
        return true;
    }

    void Clear() {
        latched = 0;
        mouseLatched = 0;
    }

private:
    std::uint32_t latched = 0;
    std::uint32_t mouseLatched = 0;
};

}

#endif
