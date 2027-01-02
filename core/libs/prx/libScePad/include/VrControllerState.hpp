#ifndef CORE_LIBS_PRX_LIBSCEPAD_VRCONTROLLERSTATE_HPP
#define CORE_LIBS_PRX_LIBSCEPAD_VRCONTROLLERSTATE_HPP

#include "prx/libSceAgcDriver/Execution/include/HmdOutput.hpp"
#include "prx/libScePad/include/Pad.hpp"
#include <algorithm>
#include <cstdint>

namespace Pad {

enum VrButton : std::uint32_t {
    VrL3 = 0x2,
    VrR3 = 0x4,
    VrOptions = 0x8,
    VrL2 = 0x100,
    VrR2 = 0x200,
    VrL1 = 0x400,
    VrR1 = 0x800,
    VrTriangle = 0x1000,
    VrCircle = 0x2000,
    VrCross = 0x4000,
    VrSquare = 0x8000
};

inline std::uint8_t VrStickAxis(float value) {
    return static_cast<std::uint8_t>(std::clamp(128.0f + value * 127.0f, 0.0f, 255.0f));
}

inline void FillVrController(PadVrControllerData& state, bool left, const AgcDriverHmdController& controller, const AgcDriverHmdController& other) {
    using namespace AgcDriver::Hmd;
    const auto button = [&](std::uint32_t mask, std::uint32_t value) { return (controller.buttons & mask) != 0 ? value : 0u; };
    const std::uint32_t both = controller.buttons | other.buttons;
    state.buttons = left
        ? button(ControllerPrimary, VrSquare) | button(ControllerSecondary, VrTriangle) | ((both & ControllerFaceDown) != 0 ? VrSquare : 0u) | ((both & ControllerFaceUp) != 0 ? VrTriangle : 0u) | button(ControllerStickClick, VrL3) | button(ControllerGripHeld, VrL1) | button(ControllerTriggerHeld, VrL2)
        : button(ControllerPrimary, VrCross) | button(ControllerSecondary, VrCircle) | button(ControllerStickClick, VrR3) | button(ControllerGripHeld, VrR1) | button(ControllerTriggerHeld, VrR2)
            | ((both & ControllerMenu) != 0 ? VrOptions : 0u);
    state.stick[0] = VrStickAxis(controller.stick[0]);
    state.stick[1] = VrStickAxis(-controller.stick[1]);
    state.triggers[left ? 0 : 1] = static_cast<std::uint8_t>(std::clamp(controller.trigger * 255.0f, 0.0f, 255.0f));
    if (controller.tracked != 0) std::copy_n(controller.grip + 3, 4, state.orientation);
}

}

#endif
