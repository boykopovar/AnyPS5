#ifndef CORE_LIBS_PRX_LIBSCEVIDEOOUT_MOUSEINPUT_HPP
#define CORE_LIBS_PRX_LIBSCEVIDEOOUT_MOUSEINPUT_HPP

#include "SDL_events.h"
#include <cstdint>

class MouseInput {
public:
    void UpdateDialogCapture();
    void HandleEvent(const SDL_Event& event, unsigned windowId);
    void SetPresentation(std::uint32_t sourceWidth, std::uint32_t sourceHeight, std::uint32_t presentedWidth, std::uint32_t presentedHeight);
    bool CaptureWanted(bool allowed, bool windowFocused) const;
    void UpdateCapture(bool allowed, bool windowFocused);
    void SetPadOwnsMouse(bool owns);

private:
    struct Axis {
        std::uint32_t source = 1;
        std::uint32_t presented = 1;
        std::int64_t remainder = 0;

        bool Matches(std::uint32_t src, std::uint32_t dst) const;
        std::int32_t Scale(std::int32_t delta);
    };

    bool focused = true;
    bool captured = false;
    bool suspended = false;
    bool padOwnsMouse = false;
    Axis xAxis;
    Axis yAxis;
};

#endif
