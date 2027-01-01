#include "prx/libScePad/include/VrControllerState.hpp"
#include <cstdio>
#include <cstdlib>
#include <source_location>

namespace {

namespace Hmd = AgcDriver::Hmd;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "VR controller state check failed at line %u\n", location.line());
    std::abort();
}

PadVrControllerData Fill(bool left, const AgcDriverHmdController& controller, const AgcDriverHmdController& other = {}) {
    PadVrControllerData state{};
    state.orientation[3] = 1.0f;
    Pad::FillVrController(state, left, controller, other);
    return state;
}

void Buttons() {
    AgcDriverHmdController controller{};
    Require(Fill(true, controller).buttons == 0 && Fill(false, controller).buttons == 0);
    controller.buttons = Hmd::ControllerPrimary;
    Require(Fill(true, controller).buttons == 0x8000 && Fill(false, controller).buttons == 0x4000);
    controller.buttons = Hmd::ControllerSecondary;
    Require(Fill(true, controller).buttons == 0x1000 && Fill(false, controller).buttons == 0x2000);
    controller.buttons = Hmd::ControllerStickClick;
    Require(Fill(true, controller).buttons == 0x2 && Fill(false, controller).buttons == 0x4);
    controller.buttons = Hmd::ControllerMenu;
    Require(Fill(false, controller).buttons == 0x8 && Fill(false, {}, controller).buttons == 0x8);
    Require(Fill(true, controller).buttons == 0 && Fill(true, {}, controller).buttons == 0);
    controller.buttons = Hmd::ControllerGripHeld;
    Require(Fill(true, controller).buttons == 0x400 && Fill(false, controller).buttons == 0x800);
    controller.buttons = Hmd::ControllerTriggerHeld;
    Require(Fill(true, controller).buttons == 0x100 && Fill(false, controller).buttons == 0x200);
}

void FrameButtons() {
    AgcDriverHmdController controller{};
    controller.buttons = Hmd::ControllerFaceDown;
    Require(Fill(true, controller).buttons == 0x8000 && Fill(true, {}, controller).buttons == 0x8000);
    Require(Fill(false, controller).buttons == 0 && Fill(false, {}, controller).buttons == 0);
    controller.buttons = Hmd::ControllerFaceUp;
    Require(Fill(true, controller).buttons == 0x1000 && Fill(true, {}, controller).buttons == 0x1000);
    Require(Fill(false, controller).buttons == 0 && Fill(false, {}, controller).buttons == 0);
}

void Analog() {
    AgcDriverHmdController controller{};
    Require(Fill(true, controller).stick[0] == 0x80 && Fill(true, controller).stick[1] == 0x80);
    controller.stick[0] = 1.0f;
    controller.stick[1] = 1.0f;
    controller.trigger = 1.0f;
    const auto left = Fill(true, controller);
    Require(left.stick[0] == 0xff && left.stick[1] == 0x01);
    Require(left.triggers[0] == 0xff && left.triggers[1] == 0);
    Require(Fill(false, controller).triggers[0] == 0 && Fill(false, controller).triggers[1] == 0xff);
}

void Orientation() {
    AgcDriverHmdController controller{};
    controller.grip[3] = 1.0f;
    Require(Fill(true, controller).orientation[0] == 0.0f && Fill(true, controller).orientation[3] == 1.0f);
    controller.tracked = 1;
    Require(Fill(true, controller).orientation[0] == 1.0f && Fill(true, controller).orientation[3] == 0.0f);
}

}

int main() {
    Buttons();
    FrameButtons();
    Analog();
    Orientation();
    return 0;
}
