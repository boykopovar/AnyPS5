#include "SDL_config.h"
#include "SDL.h"
#include "SDL_joystick.h"
#include "SDL_gamecontroller.h"
#include "prx/libSceVideoOut/include/PadInput.hpp"
#include "prx/libSceVideoOut/include/DisplayWindow.hpp"
#include "prx/libScePad/include/HostAudioInControl.hpp"
#include "prx/libScePad/include/PadState.hpp"
#include "prx/libSceMouse/include/Api.hpp"
#include "prx/libSceIme/include/ImeInput.hpp"
#include "prx/libSceIme/include/ModalDialog.hpp"
#include "tests/VideoOutTestEnvironment.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#undef main

namespace {

static void Require(bool condition, std::source_location where = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "pad_sdl: check failed at line %u\n", static_cast<unsigned>(where.line()));
        std::abort();
    }
}

std::vector<ImeHostPad> forwarded;

void Forward(const ImeHostPad& pad) {
    forwarded.push_back(pad);
}

void ConfiguredControllerUsesItsPlayerSlot() {
    Pad::ControllerSerials configured{};
    configured[1] = "player-two-serial";
    Pad::ControllerAssignment assignment(configured);
    std::array<bool, Pad::ControllerAssignmentSlots> occupied{};
    Require(assignment.SelectSlot("player-two-serial", occupied) == 1);
}

void AutomaticControllersSkipReservedPlayerSlots() {
    Pad::ControllerSerials configured{};
    configured[1] = "player-two-serial";
    Pad::ControllerAssignment assignment(configured);
    std::array<bool, Pad::ControllerAssignmentSlots> occupied{};
    occupied[0] = true;
    Require(assignment.SelectSlot("unconfigured-serial", occupied) == 2);
    Require(assignment.SelectSlot("", occupied) == 2);
}

void ConnectedSerialCannotClaimAnotherPlayerSlot() {
    Pad::ControllerAssignment assignment;
    std::array<bool, Pad::ControllerAssignmentSlots> occupied{};
    Require(assignment.SelectSlot("controller-serial", occupied) == 0);
    assignment.Connect(0, "controller-serial");
    occupied[0] = true;
    Require(assignment.SelectSlot("controller-serial", occupied) == -1);
}

void DisconnectedControllerCanReconnectToItsPlayerSlot() {
    Pad::ControllerSerials configured{};
    configured[2] = "player-three-serial";
    Pad::ControllerAssignment assignment(configured);
    std::array<bool, Pad::ControllerAssignmentSlots> occupied{};
    Require(assignment.SelectSlot("player-three-serial", occupied) == 2);
    assignment.Connect(2, "player-three-serial");
    assignment.Disconnect(2);
    Require(assignment.SelectSlot("player-three-serial", occupied) == 2);
}

void DuplicateConfiguredSerialIsRejected() {
    Pad::ControllerSerials configured{};
    configured[0] = "same-serial";
    configured[3] = "same-serial";
    bool rejected = false;
    try {
        static_cast<void>(Pad::ControllerAssignment(configured));
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    Require(rejected);
}

void UpdateWithReports(PadInput& padInput, const DisplayWindow& window) {
    SDL_GameControllerUpdate();
    padInput.Update(window);
}

void TouchKeysAfterModal(PadInput& padInput, DisplayWindow& window) {
    constexpr std::uint32_t TouchPad = 0x100000;
    const auto key = [&](SDL_Scancode code, Uint32 type) {
        SDL_Event event{};
        event.type = type;
        event.key.keysym.scancode = code;
        padInput.HandleEvent(event, window);
    };
    const auto check = [&](int x) {
        const auto state = Pad::ReadState(0);
        Require((state.buttons & TouchPad) == (x == 0 ? 0 : TouchPad));
        Require(state.touch_data_touch_num == (x == 0 ? 0 : 1));
        if (x != 0) Require(state.touch_data_touch0_x == x);
    };
    ModalDialogSetPresenter_nid_postfix(true);
    ModalDialogRequest request;
    request.message = u"Continue?";
    request.buttons = {u"OK"};
    for (const auto held : {SDL_SCANCODE_BACKSPACE, SDL_SCANCODE_TAB}) {
        const auto other = held == SDL_SCANCODE_BACKSPACE ? SDL_SCANCODE_TAB : SDL_SCANCODE_BACKSPACE;
        const int x = held == SDL_SCANCODE_BACKSPACE ? kTouchPadWidth / 4 : kTouchPadWidth * 3 / 4;
        key(held, SDL_KEYDOWN);
        check(x);
        Require(ModalDialogOpen_nid_postfix(request));
        padInput.Update(window);
        Require(Pad::ReadState(0).buttons == 0x80000000);
        ModalDialogClose_nid_postfix();
        padInput.Update(window);
        check(0);
        padInput.Update(window);
        check(0);
        key(other, SDL_KEYDOWN);
        check(kTouchPadWidth - x);
        key(other, SDL_KEYUP);
        check(0);
        key(held, SDL_KEYUP);
        key(held, SDL_KEYDOWN);
        check(x);
        key(held, SDL_KEYUP);
        check(0);
        ModalDialogReset_nid_postfix();
    }
    ModalDialogSetPresenter_nid_postfix(false);
}

void HandOff(PadInput& padInput, const DisplayWindow& window, int device) {
    constexpr std::uint32_t Cross = 0x4000;
    constexpr std::uint32_t R2 = 0x0200;
    constexpr std::uint32_t Intercepted = 0x80000000;
    Pad::Initialize();
    SDL_Joystick* joystick = SDL_JoystickFromInstanceID(SDL_JoystickGetDeviceInstanceID(device));
    Require(joystick != nullptr);
    const auto button = [&](SDL_GameControllerButton which, bool down) {
        Require(SDL_JoystickSetVirtualButton(joystick, which, down ? 1 : 0) == 0);
        UpdateWithReports(padInput, window);
    };
    const auto trigger = [&](bool down) {
        Require(SDL_JoystickSetVirtualAxis(joystick, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, down ? SDL_JOYSTICK_AXIS_MAX : SDL_JOYSTICK_AXIS_MIN) == 0);
        UpdateWithReports(padInput, window);
    };
    Require(SDL_JoystickSetVirtualAxis(joystick, SDL_CONTROLLER_AXIS_TRIGGERLEFT, SDL_JOYSTICK_AXIS_MIN) == 0);
    trigger(false);
    button(SDL_CONTROLLER_BUTTON_A, true);
    Require((Pad::ReadState(0).buttons & Cross) != 0);
    button(SDL_CONTROLLER_BUTTON_A, false);
    Require((Pad::ReadState(0).buttons & Cross) == 0);
    button(SDL_CONTROLLER_BUTTON_A, true);
    button(SDL_CONTROLLER_BUTTON_A, false);

    ImeSetHostPadSink_nid_no_patch(&Forward);
    padInput.Update(window);
    button(SDL_CONTROLLER_BUTTON_A, true);
    const PadData held = Pad::ReadState(0);
    Require(held.buttons == Intercepted);
    Require(held.left_stick_x == 128 && held.left_stick_y == 128 && held.right_stick_x == 128 && held.right_stick_y == 128);
    Require(held.analog_buttons_l2 == 0 && held.analog_buttons_r2 == 0);
    Require(held.connected);
    Require(!forwarded.empty() && (forwarded.back().buttons & Cross) != 0);
    PadData queued[64]{};
    const int count = Pad::Read(queued, 64, 0);
    Require(count >= 1);
    for (int index = 0; index < count; ++index) Require(queued[index].buttons == Intercepted);
    button(SDL_CONTROLLER_BUTTON_A, false);
    Require((forwarded.back().buttons & Cross) == 0);
    trigger(true);
    Require(Pad::ReadState(0).buttons == Intercepted);
    Require((forwarded.back().buttons & R2) != 0);

    ImeSetHostPadSink_nid_no_patch(nullptr);
    const auto received = forwarded.size();
    padInput.Update(window);
    Require(forwarded.size() == received);
    PadData after = Pad::ReadState(0);
    Require((after.buttons & (R2 | Intercepted)) == 0 && after.analog_buttons_r2 == 0);
    padInput.Update(window);
    Require((Pad::ReadState(0).buttons & R2) == 0);
    trigger(false);
    Require((Pad::ReadState(0).buttons & R2) == 0);
    trigger(true);
    Require((Pad::ReadState(0).buttons & R2) != 0);
    button(SDL_CONTROLLER_BUTTON_A, true);
    Require((Pad::ReadState(0).buttons & Cross) != 0);
    button(SDL_CONTROLLER_BUTTON_A, false);
    trigger(false);

    ModalDialogSetPresenter_nid_postfix(true);
    ModalDialogRequest request;
    request.message = u"Continue?";
    request.buttons = {u"Yes", u"No"};
    request.cancel = 1;
    Require(ModalDialogOpen_nid_postfix(request));
    padInput.Update(window);
    Require((Pad::ReadState(0).buttons & Intercepted) != 0);
    button(SDL_CONTROLLER_BUTTON_A, true);
    const PadData answering = Pad::ReadState(0);
    Require(answering.buttons == Intercepted && answering.left_stick_x == 128 && answering.left_stick_y == 128);
    std::size_t chosen = 9;
    Require(ModalDialogPoll_nid_postfix(chosen) == ModalDialogState::Answered && chosen == 0);
    padInput.Update(window);
    Require((Pad::ReadState(0).buttons & (Cross | Intercepted)) == 0);
    button(SDL_CONTROLLER_BUTTON_A, false);
    button(SDL_CONTROLLER_BUTTON_A, true);
    Require((Pad::ReadState(0).buttons & Cross) != 0);
    button(SDL_CONTROLLER_BUTTON_A, false);

    Require(ModalDialogOpen_nid_postfix(request));
    Require(ModalDialogCapturesInput_nid_postfix());
    ModalDialogClose_nid_postfix();
    ModalDialogReset_nid_postfix();
    ModalDialogSetPresenter_nid_postfix(false);
}

void InjectedAnswer(PadInput& padInput, const DisplayWindow& window, const std::filesystem::path& commandPath) {
    constexpr std::uint32_t Cross = 0x4000;
    constexpr std::uint32_t Intercepted = 0x80000000;
    ModalDialogSetPresenter_nid_postfix(true);
    ModalDialogRequest request;
    request.message = u"Create new data?";
    request.buttons = {u"OK"};
    Require(ModalDialogOpen_nid_postfix(request));
    padInput.Update(window);
    Require(Pad::ReadState(0).buttons == Intercepted);
    std::ofstream(commandPath) << "1 16384 400\n";
    std::size_t chosen = 9;
    ModalDialogState state = ModalDialogState::Showing;
    for (int frame = 0; frame < 200 && state == ModalDialogState::Showing; ++frame) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        padInput.Update(window);
        Require(Pad::ReadState(0).buttons == Intercepted);
        state = ModalDialogPoll_nid_postfix(chosen);
    }
    Require(state == ModalDialogState::Answered && chosen == 0);
    padInput.Update(window);
    Require(Pad::ReadState(0).buttons == 0);
    for (int frame = 0; frame < 50; ++frame) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        padInput.Update(window);
        Require(Pad::ReadState(0).buttons == 0);
    }
    std::ofstream(commandPath) << "2 16384 400\n";
    bool reached = false;
    for (int frame = 0; frame < 200 && !reached; ++frame) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        padInput.Update(window);
        reached = Pad::ReadState(0).buttons == Cross;
    }
    Require(reached);
    ModalDialogReset_nid_postfix();
    ModalDialogSetPresenter_nid_postfix(false);
}

std::uint32_t TitleButtons(bool useRead) {
    if (!useRead) return Pad::ReadState(0).buttons;
    std::array<PadData, 8> data{};
    const int count = Pad::Read(data.data(), static_cast<int>(data.size()), 0);
    Require(count > 0);
    return data[static_cast<std::size_t>(count - 1)].buttons;
}

void InjectedPressAfterUnreadRelease(PadInput& padInput, const DisplayWindow& window, const std::filesystem::path& commandPath, std::uint64_t sequence, bool useRead) {
    constexpr std::uint32_t Cross = 0x4000;
    constexpr std::uint32_t Intercepted = 0x80000000;
    PadAdvanceClockForTests_nid_postfix(500000);
    padInput.Update(window);
    Require(TitleButtons(useRead) == 0);
    ModalDialogSetPresenter_nid_postfix(true);
    ModalDialogRequest request;
    request.message = u"Create new data?";
    request.buttons = {u"OK"};
    Require(ModalDialogOpen_nid_postfix(request));
    padInput.Update(window);
    Require(TitleButtons(useRead) == Intercepted);
    std::ofstream(commandPath) << "APS5_PAD_TIMELINE 1 " << sequence << " 2\n0 1500 16384\n2000 1000 16384\n";
    const auto written = std::chrono::steady_clock::now();
    std::chrono::microseconds advanced{0};
    const auto advanceTo = [&](std::chrono::microseconds target) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - written) + advanced;
        if (elapsed >= target) return;
        PadAdvanceClockForTests_nid_postfix(static_cast<std::uint64_t>((target - elapsed).count()));
        advanced += target - elapsed;
    };
    std::size_t chosen = 9;
    ModalDialogState state = ModalDialogState::Showing;
    for (int frame = 0; frame < 30 && state == ModalDialogState::Showing; ++frame) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        padInput.Update(window);
        state = ModalDialogPoll_nid_postfix(chosen);
    }
    Require(state == ModalDialogState::Answered && chosen == 0);
    padInput.Update(window);
    Require(TitleButtons(useRead) == 0);
    Require(std::chrono::steady_clock::now() - written < std::chrono::milliseconds(1500));
    advanceTo(std::chrono::milliseconds(2500));
    padInput.Update(window);
    Require(TitleButtons(useRead) == Cross);
    advanceTo(std::chrono::milliseconds(3500));
    padInput.Update(window);
    Require(TitleButtons(useRead) == 0);
    ModalDialogReset_nid_postfix();
    ModalDialogSetPresenter_nid_postfix(false);
}

void HandleQueuedEvents(PadInput& padInput, DisplayWindow& window) {
    SDL_Event event{};
    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_CONTROLLERAXISMOTION, SDL_CONTROLLERBUTTONUP) == 1) padInput.HandleEvent(event, window);
    padInput.Update(window);
}

std::vector<PadData> ReadQueued() {
    std::array<PadData, 64> samples{};
    const int count = Pad::Read(samples.data(), static_cast<int>(samples.size()), 0);
    return std::vector<PadData>(samples.begin(), samples.begin() + count);
}

void PressesReportedTogether(PadInput& padInput, DisplayWindow& window, int device) {
    constexpr std::uint32_t Cross = 0x4000;
    constexpr std::uint32_t Circle = 0x2000;
    constexpr std::uint32_t R2 = 0x0200;
    Pad::Initialize();
    SDL_Joystick* joystick = SDL_JoystickFromInstanceID(SDL_JoystickGetDeviceInstanceID(device));
    Require(joystick != nullptr);
    const auto button = [&](SDL_GameControllerButton which, bool down) {
        Require(SDL_JoystickSetVirtualButton(joystick, which, down ? 1 : 0) == 0);
        SDL_GameControllerUpdate();
    };
    const auto trigger = [&](Sint16 value) {
        Require(SDL_JoystickSetVirtualAxis(joystick, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, value) == 0);
        SDL_GameControllerUpdate();
    };
    const auto stick = [&](Sint16 value) {
        Require(SDL_JoystickSetVirtualAxis(joystick, SDL_CONTROLLER_AXIS_LEFTX, value) == 0);
        SDL_GameControllerUpdate();
    };
    const auto pump = [&] { HandleQueuedEvents(padInput, window); };
    const auto read = [] { return ReadQueued(); };
    const auto requireButtons = [&](const std::vector<std::uint32_t>& expected, std::source_location where = std::source_location::current()) {
        pump();
        std::vector<std::uint32_t> buttons;
        for (const auto& sample : read()) buttons.push_back(sample.buttons);
        Require(buttons == expected, where);
    };
    trigger(SDL_JOYSTICK_AXIS_MIN);
    pump();
    read();

    button(SDL_CONTROLLER_BUTTON_A, true);
    button(SDL_CONTROLLER_BUTTON_A, false);
    requireButtons({Cross, 0});

    button(SDL_CONTROLLER_BUTTON_A, true);
    button(SDL_CONTROLLER_BUTTON_B, true);
    button(SDL_CONTROLLER_BUTTON_A, false);
    button(SDL_CONTROLLER_BUTTON_B, false);
    requireButtons({Cross, Cross | Circle, Circle, 0});

    button(SDL_CONTROLLER_BUTTON_A, true);
    button(SDL_CONTROLLER_BUTTON_A, false);
    button(SDL_CONTROLLER_BUTTON_B, true);
    requireButtons({Cross, 0, Circle});
    button(SDL_CONTROLLER_BUTTON_B, false);
    requireButtons({0});

    Require(SDL_JoystickSetVirtualButton(joystick, SDL_CONTROLLER_BUTTON_A, 1) == 0);
    padInput.Update(window);
    Require(Pad::ReadState(0).buttons == 0);
    SDL_GameControllerUpdate();
    button(SDL_CONTROLLER_BUTTON_A, false);
    requireButtons({Cross, 0});

    button(SDL_CONTROLLER_BUTTON_A, true);
    requireButtons({Cross});
    button(SDL_CONTROLLER_BUTTON_A, false);
    button(SDL_CONTROLLER_BUTTON_A, true);
    requireButtons({0, Cross});
    button(SDL_CONTROLLER_BUTTON_A, false);
    requireButtons({0});

    trigger(SDL_JOYSTICK_AXIS_MAX);
    trigger(SDL_JOYSTICK_AXIS_MIN);
    pump();
    const auto pulled = read();
    Require(pulled.size() == 2);
    Require(pulled[0].buttons == R2 && pulled[0].analog_buttons_r2 == 255);
    Require(pulled[1].buttons == 0 && pulled[1].analog_buttons_r2 == 0);

    trigger(SDL_JOYSTICK_AXIS_MAX);
    trigger(0);
    pump();
    const auto eased = read();
    Require(eased.size() == 2);
    Require(eased[0].analog_buttons_r2 == 255);
    Require(eased[1].analog_buttons_r2 != 0 && eased[1].analog_buttons_r2 != 255);
    trigger(SDL_JOYSTICK_AXIS_MIN);
    pump();
    read();

    stick(SDL_JOYSTICK_AXIS_MAX);
    stick(0);
    pump();
    read();
    button(SDL_CONTROLLER_BUTTON_A, true);
    button(SDL_CONTROLLER_BUTTON_A, false);
    stick(SDL_JOYSTICK_AXIS_MAX);
    pump();
    const auto ordered = read();
    Require(ordered.size() == 3);
    Require(ordered[0].buttons == Cross && ordered[0].left_stick_x == 128);
    Require(ordered[1].buttons == 0 && ordered[1].left_stick_x == 128);
    Require(ordered[2].buttons == 0 && ordered[2].left_stick_x == 255);
    stick(0);
    pump();
    read();
    stick(SDL_JOYSTICK_AXIS_MAX);
    stick(0);
    pump();
    const auto flicked = read();
    Require(flicked.size() == 2);
    Require(flicked[0].left_stick_x == 255 && flicked[1].left_stick_x == 128);

    SDL_Event remapped{};
    remapped.type = SDL_CONTROLLERDEVICEREMAPPED;
    remapped.cdevice.which = SDL_JoystickInstanceID(joystick);
    button(SDL_CONTROLLER_BUTTON_A, true);
    button(SDL_CONTROLLER_BUTTON_A, false);
    button(SDL_CONTROLLER_BUTTON_B, true);
    padInput.HandleEvent(remapped, window);
    requireButtons({Cross, 0, Circle});
    button(SDL_CONTROLLER_BUTTON_B, false);
    requireButtons({0});

    button(SDL_CONTROLLER_BUTTON_A, true);
    button(SDL_CONTROLLER_BUTTON_A, false);
    pump();
    Require(Pad::ReadState(0).buttons == Cross);
    Require(Pad::ReadState(0).buttons == 0);
    read();
}

void ControllerHotkeysAfterModal(PadInput& padInput, DisplayWindow& window, int device, const std::filesystem::path& configPath) {
    constexpr std::uint32_t Cross = 0x4000;
    constexpr std::uint32_t Circle = 0x2000;
    constexpr std::uint32_t Square = 0x8000;
    SDL_Joystick* joystick = SDL_JoystickFromInstanceID(SDL_JoystickGetDeviceInstanceID(device));
    Require(joystick != nullptr);
    const auto button = [&](SDL_GameControllerButton which, bool down) {
        Require(SDL_JoystickSetVirtualButton(joystick, which, down ? 1 : 0) == 0);
        SDL_GameControllerUpdate();
        SDL_Event event{};
        event.type = down ? SDL_CONTROLLERBUTTONDOWN : SDL_CONTROLLERBUTTONUP;
        event.cbutton.which = SDL_JoystickInstanceID(joystick);
        event.cbutton.button = which;
        padInput.HandleEvent(event, window);
    };
    const auto checkMapping = [&](std::uint32_t expected, std::source_location where = std::source_location::current()) {
        button(SDL_CONTROLLER_BUTTON_A, true);
        Require((Pad::ReadState(0).buttons & (Cross | Circle | Square)) == expected, where);
        button(SDL_CONTROLLER_BUTTON_A, false);
    };
    const auto writeConfig = [&](const char* buttonName) {
        std::ofstream config(configPath, std::ios::trunc);
        config << "SDLButton:a = " << buttonName << "\nReloadInputMapping = KEY:F1\nReloadInputMapping = PAD:R1\n";
        Require(config.good());
    };
    const auto reloadMapping = [&] {
        SDL_Event reload{};
        reload.key.keysym.scancode = SDL_SCANCODE_F1;
        reload.type = SDL_KEYDOWN;
        padInput.HandleEvent(reload, window);
        reload.type = SDL_KEYUP;
        padInput.HandleEvent(reload, window);
    };
    writeConfig("Circle");
    reloadMapping();
    checkMapping(Circle);

    writeConfig("Square");
    button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, true);
    checkMapping(Square);
    writeConfig("Cross");

    ModalDialogSetPresenter_nid_postfix(true);
    ModalDialogRequest request;
    request.message = u"Continue?";
    request.buttons = {u"OK"};
    Require(ModalDialogOpen_nid_postfix(request));
    Require(ModalDialogCapturesInput_nid_postfix());
    button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, false);
    ModalDialogClose_nid_postfix();
    Require(!ModalDialogCapturesInput_nid_postfix());
    button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, true);
    checkMapping(Cross);
    button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, false);

    writeConfig("Circle");
    Require(ModalDialogOpen_nid_postfix(request));
    Require(ModalDialogCapturesInput_nid_postfix());
    button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, true);
    ModalDialogClose_nid_postfix();
    Require(!ModalDialogCapturesInput_nid_postfix());
    checkMapping(Cross);
    button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, false);
    button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, true);
    checkMapping(Circle);
    button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, false);

    const auto expectFace = [&](std::uint32_t expected, std::source_location where = std::source_location::current()) {
        padInput.Update(window);
        Require((Pad::ReadState(0).buttons & (Cross | Circle | Square)) == expected, where);
    };
    writeConfig("Square");
    reloadMapping();
    for (bool releaseHeldFirst : {false, true}) {
        Require(ModalDialogOpen_nid_postfix(request));
        button(SDL_CONTROLLER_BUTTON_A, true);
        ModalDialogClose_nid_postfix();
        button(SDL_CONTROLLER_BUTTON_X, true);
        expectFace(Square);
        button(releaseHeldFirst ? SDL_CONTROLLER_BUTTON_A : SDL_CONTROLLER_BUTTON_X, false);
        expectFace(releaseHeldFirst ? Square : 0);
        button(releaseHeldFirst ? SDL_CONTROLLER_BUTTON_X : SDL_CONTROLLER_BUTTON_A, false);
        expectFace(0);
    }
    const auto trigger = [&](bool down) {
        Require(SDL_JoystickSetVirtualAxis(joystick, SDL_CONTROLLER_AXIS_TRIGGERLEFT, down ? SDL_JOYSTICK_AXIS_MAX : SDL_JOYSTICK_AXIS_MIN) == 0);
        SDL_JoystickUpdate();
        padInput.Update(window);
    };
    const auto expectTouch = [&](int x, std::source_location where = std::source_location::current()) {
        const auto state = Pad::ReadState(0);
        Require(((state.buttons & static_cast<std::uint32_t>(Pad::PadButton::TouchPad)) != 0) == (x != 0), where);
        Require(state.touch_data_touch_num == (x != 0), where);
        if (x != 0) Require(state.touch_data_touch0_x == x, where);
    };
    for (bool holdTrigger : {true, false}) {
        writeConfig(holdTrigger ? "TouchLeft\nSDLAxis:lefttrigger = TouchRight" : "TouchRight\nSDLAxis:lefttrigger = TouchLeft");
        reloadMapping();
        const auto press = [&](bool held, bool down) {
            if (held == holdTrigger) trigger(down);
            else button(SDL_CONTROLLER_BUTTON_A, down);
        };
        Require(ModalDialogOpen_nid_postfix(request));
        press(true, true);
        ModalDialogClose_nid_postfix();
        press(false, true);
        expectTouch(kTouchPadWidth / 4);
        press(false, false);
        expectTouch(0);
        press(true, false);
        press(false, true);
        press(true, true);
        expectTouch(kTouchPadWidth * 3 / 4);
        press(true, false);
        press(false, false);
    }
    writeConfig("Circle\nSDLAxis:lefttrigger = TouchRight");
    reloadMapping();
    Require(ModalDialogOpen_nid_postfix(request));
    trigger(true);
    ModalDialogClose_nid_postfix();
    writeConfig("Circle\nSDLAxis:lefttrigger = None");
    reloadMapping();
    trigger(false);
    trigger(true);
    writeConfig("Circle\nSDLAxis:lefttrigger = TouchRight");
    reloadMapping();
    padInput.Update(window);
    expectTouch(kTouchPadWidth * 3 / 4);
    trigger(false);
    writeConfig("L2");
    reloadMapping();
    Require(ModalDialogOpen_nid_postfix(request));
    button(SDL_CONTROLLER_BUTTON_A, true);
    ModalDialogClose_nid_postfix();
    Require(SDL_JoystickSetVirtualAxis(joystick, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 0) == 0);
    SDL_JoystickUpdate();
    padInput.Update(window);
    auto pressure = Pad::ReadState(0).analog_buttons_l2;
    Require(pressure > 0 && pressure < 255);
    trigger(false);
    Require(Pad::ReadState(0).analog_buttons_l2 == 0);
    button(SDL_CONTROLLER_BUTTON_A, false);
    writeConfig("Circle\nL2 = KEY:R");
    reloadMapping();
    const auto keyR = [&](bool down) {
        SDL_Event event{};
        event.type = down ? SDL_KEYDOWN : SDL_KEYUP;
        event.key.keysym.scancode = SDL_SCANCODE_R;
        padInput.HandleEvent(event, window);
    };
    keyR(true);
    Require(Pad::ReadState(0).analog_buttons_l2 == 255);
    Require(ModalDialogOpen_nid_postfix(request));
    padInput.Update(window);
    ModalDialogClose_nid_postfix();
    Require(SDL_JoystickSetVirtualAxis(joystick, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 0) == 0);
    SDL_JoystickUpdate();
    padInput.Update(window);
    Require(Pad::ReadState(0).analog_buttons_l2 == pressure);
    keyR(false);
    Require(Pad::ReadState(0).analog_buttons_l2 == pressure);
    keyR(true);
    Require(Pad::ReadState(0).analog_buttons_l2 == 255);
    trigger(false);
    Require(Pad::ReadState(0).analog_buttons_l2 == 255);
    keyR(false);
    Require(Pad::ReadState(0).analog_buttons_l2 == 0);
    writeConfig("Circle\nL2 = KEY:R\nTriggerRampMs = 250");
    reloadMapping();
    keyR(true);
    SDL_Delay(260);
    padInput.Update(window);
    Require(Pad::ReadState(0).analog_buttons_l2 == 255);
    Require(ModalDialogOpen_nid_postfix(request));
    padInput.Update(window);
    ModalDialogClose_nid_postfix();
    Require(SDL_JoystickSetVirtualAxis(joystick, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 0) == 0);
    SDL_JoystickUpdate();
    padInput.Update(window);
    Require(Pad::ReadState(0).analog_buttons_l2 == pressure);
    keyR(false);
    Require(Pad::ReadState(0).analog_buttons_l2 == pressure);
    keyR(true);
    Require(Pad::ReadState(0).analog_buttons_l2 > pressure);
    SDL_Delay(260);
    padInput.Update(window);
    Require(Pad::ReadState(0).analog_buttons_l2 == 255);
    keyR(false);
    trigger(false);
    writeConfig("Circle\nL2 = KEY:R\nTriggerRampMs = 2000");
    reloadMapping();
    Require(ModalDialogOpen_nid_postfix(request));
    trigger(true);
    ModalDialogClose_nid_postfix();
    keyR(true);
    SDL_Delay(20);
    keyR(false);
    const auto ramp = Pad::ReadState(0).analog_buttons_l2;
    Require(ramp > 0 && ramp < 255);
    trigger(false);
    const auto sendTrigger = [&](bool mouse, bool down) {
        if (!mouse) return keyR(down);
        SDL_Event event{};
        event.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
        event.button.button = SDL_BUTTON_X1;
        padInput.HandleEvent(event, window);
    };
    for (bool ramped : {false, true}) {
        writeConfig(ramped ? "Circle\nTriggerRampMs = 20" : "Circle");
        reloadMapping();
        const auto expectTrigger = [&](bool down, std::source_location where = std::source_location::current()) {
            if (ramped) SDL_Delay(25);
            padInput.Update(window);
            const auto state = Pad::ReadState(0);
            Require(state.analog_buttons_l2 == (down ? 255 : 0), where);
            Require(((state.buttons & static_cast<std::uint32_t>(Pad::PadButton::L2)) != 0) == down, where);
        };
        for (bool mouseFirst : {false, true}) {
            sendTrigger(mouseFirst, true);
            expectTrigger(true);
            Require(ModalDialogOpen_nid_postfix(request));
            padInput.Update(window);
            ModalDialogClose_nid_postfix();
            sendTrigger(!mouseFirst, true);
            expectTrigger(true);
            sendTrigger(!mouseFirst, false);
            expectTrigger(false);
            sendTrigger(mouseFirst, false);
            sendTrigger(mouseFirst, true);
            expectTrigger(true);
            sendTrigger(mouseFirst, false);
            expectTrigger(false);
        }
    }
    for (bool capture : {false, true}) {
        writeConfig("Circle");
        reloadMapping();
        button(SDL_CONTROLLER_BUTTON_A, true);
        expectFace(Circle);
        if (capture) {
            Require(ModalDialogOpen_nid_postfix(request));
            expectFace(0);
            ModalDialogClose_nid_postfix();
            expectFace(0);
        }
        writeConfig("Square");
        reloadMapping();
        expectFace(capture ? 0 : Square);
        button(SDL_CONTROLLER_BUTTON_X, true);
        expectFace(Square);
        button(SDL_CONTROLLER_BUTTON_X, false);
        expectFace(capture ? 0 : Square);
        button(SDL_CONTROLLER_BUTTON_A, false);
        expectFace(0);
        checkMapping(Square);
    }
    ModalDialogReset_nid_postfix();
    ModalDialogSetPresenter_nid_postfix(false);

    {
        std::ofstream config(configPath, std::ios::trunc);
        Require(config.good());
    }
    reloadMapping();
}

void ControllerRemapping(PadInput& padInput, DisplayWindow& window, int device, const std::filesystem::path& configPath) {
    constexpr std::uint32_t Cross = 0x4000;
    constexpr std::uint32_t Circle = 0x2000;
    constexpr std::uint32_t Square = 0x8000;
    constexpr std::uint32_t R2 = 0x0200;
    constexpr std::uint32_t TouchPad = 0x100000;
    Pad::Initialize();
    SDL_Joystick* joystick = SDL_JoystickFromInstanceID(SDL_JoystickGetDeviceInstanceID(device));
    Require(joystick != nullptr);
    const auto button = [&](SDL_GameControllerButton which, bool down) {
        Require(SDL_JoystickSetVirtualButton(joystick, which, down ? 1 : 0) == 0);
        UpdateWithReports(padInput, window);
    };
    const auto keyboard = [&](Uint32 type, SDL_Scancode key) {
        SDL_Event event{};
        event.type = type;
        event.key.keysym.scancode = key;
        padInput.HandleEvent(event, window);
    };
    const auto reload = [&] {
        keyboard(SDL_KEYDOWN, SDL_SCANCODE_F1);
        keyboard(SDL_KEYUP, SDL_SCANCODE_F1);
    };
    const auto writeConfig = [&](const char* contents) {
        std::ofstream config(configPath, std::ios::trunc);
        config << contents;
        Require(config.good());
    };

    writeConfig("SDLButton:back = TouchLeft\n"
                "SDLButton:start = TouchLeft\n"
                "SDLButton:P1:start = TouchRight\n"
                "ReloadInputMapping = KEY:F1\n");
    reload();
    const auto requireTouch = [&](SDL_GameControllerButton which, int x, std::source_location where = std::source_location::current()) {
        button(which, true);
        const auto held = Pad::ReadState(0);
        Require(held.buttons == TouchPad && held.touch_data_touch_num == 1, where);
        Require(held.touch_data_touch0_x == x && held.touch_data_touch0_y == kTouchPadHeight / 2, where);
        button(which, false);
        const auto released = Pad::ReadState(0);
        Require(released.buttons == 0 && released.touch_data_touch_num == 0, where);
    };
    requireTouch(SDL_CONTROLLER_BUTTON_BACK, kTouchPadWidth / 4);
    requireTouch(SDL_CONTROLLER_BUTTON_START, kTouchPadWidth * 3 / 4);
    button(SDL_CONTROLLER_BUTTON_START, true);
    button(SDL_CONTROLLER_BUTTON_BACK, true);
    Require(Pad::ReadState(0).touch_data_touch0_x == kTouchPadWidth * 3 / 4);
    button(SDL_CONTROLLER_BUTTON_START, false);
    Require(Pad::ReadState(0).touch_data_touch0_x == kTouchPadWidth / 4);
    button(SDL_CONTROLLER_BUTTON_BACK, false);
    Require(Pad::ReadState(0).touch_data_touch_num == 0);

    button(SDL_CONTROLLER_BUTTON_A, true);
    Require(Pad::ReadState(0).buttons == Cross);
    writeConfig("SDLButton:a = Circle\n"
                "SDLButton:b = Cross\n"
                "SDLButton:x = None\n"
                "SDLButton:y = R2\n"
                "SDLButton:back = Square\n"
                "SDLButton:rightstick = TouchPad\n"
                "ReloadInputMapping = KEY:F1\n"
                "ReloadInputMapping = PAD:Circle\n");
    reload();
    Require(Pad::ReadState(0).buttons == Circle);
    button(SDL_CONTROLLER_BUTTON_A, false);
    button(SDL_CONTROLLER_BUTTON_B, true);
    Require(Pad::ReadState(0).buttons == Cross);
    button(SDL_CONTROLLER_BUTTON_B, false);
    button(SDL_CONTROLLER_BUTTON_X, true);
    Require(Pad::ReadState(0).buttons == 0);
    button(SDL_CONTROLLER_BUTTON_X, false);
    button(SDL_CONTROLLER_BUTTON_Y, true);
    Require(Pad::ReadState(0).buttons == R2 && Pad::ReadState(0).analog_buttons_r2 == 255);
    button(SDL_CONTROLLER_BUTTON_Y, false);
    Require(Pad::ReadState(0).analog_buttons_r2 == 0);
    button(SDL_CONTROLLER_BUTTON_BACK, true);
    Require(Pad::ReadState(0).buttons == Square && Pad::ReadState(0).touch_data_touch_num == 0);
    button(SDL_CONTROLLER_BUTTON_BACK, false);
    button(SDL_CONTROLLER_BUTTON_RIGHTSTICK, true);
    const auto touch = Pad::ReadState(0);
    Require(touch.buttons == TouchPad && touch.touch_data_touch_num == 1);
    Require(touch.touch_data_touch0_x == kTouchPadWidth / 2 && touch.touch_data_touch0_y == kTouchPadHeight / 2);
    button(SDL_CONTROLLER_BUTTON_RIGHTSTICK, false);
    keyboard(SDL_KEYDOWN, SDL_SCANCODE_RETURN);
    Require(Pad::ReadState(0).buttons == Cross);
    keyboard(SDL_KEYUP, SDL_SCANCODE_RETURN);

    writeConfig("SDLButton:a = Circle\nSDLButton:A = Cross\n");
    reload();
    button(SDL_CONTROLLER_BUTTON_B, true);
    Require(Pad::ReadState(0).buttons == Cross);
    button(SDL_CONTROLLER_BUTTON_B, false);

    writeConfig("");
    SDL_Event event{};
    event.type = SDL_CONTROLLERBUTTONUP;
    event.cbutton.which = SDL_JoystickInstanceID(joystick);
    event.cbutton.button = SDL_CONTROLLER_BUTTON_A;
    padInput.HandleEvent(event, window);
    Require(SDL_JoystickSetVirtualButton(joystick, SDL_CONTROLLER_BUTTON_A, 1) == 0);
    SDL_GameControllerUpdate();
    event.type = SDL_CONTROLLERBUTTONDOWN;
    padInput.HandleEvent(event, window);
    Require(Pad::ReadState(0).buttons == Cross);
    button(SDL_CONTROLLER_BUTTON_A, false);

    writeConfig("SDLButton:a = Circle\nReloadInputMapping = KEY:F1\nReloadInputMapping = PAD:R2\n");
    reload();
    writeConfig("SDLButton:a = Square\nReloadInputMapping = PAD:R2\n");
    const auto trigger = [&](Sint16 value) {
        Require(SDL_JoystickSetVirtualAxis(joystick, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, value) == 0);
        SDL_GameControllerUpdate();
        SDL_Event axis{};
        axis.type = SDL_CONTROLLERAXISMOTION;
        axis.caxis.which = SDL_JoystickInstanceID(joystick);
        axis.caxis.axis = SDL_CONTROLLER_AXIS_TRIGGERRIGHT;
        axis.caxis.value = SDL_GameControllerGetAxis(SDL_GameControllerFromInstanceID(axis.caxis.which), SDL_CONTROLLER_AXIS_TRIGGERRIGHT);
        padInput.HandleEvent(axis, window);
    };
    const auto requireButtonsWithA = [&](std::uint32_t buttons, std::source_location where = std::source_location::current()) {
        button(SDL_CONTROLLER_BUTTON_A, true);
        Require(Pad::ReadState(0).buttons == buttons, where);
        button(SDL_CONTROLLER_BUTTON_A, false);
    };
    trigger(SDL_JOYSTICK_AXIS_MIN + 16);
    requireButtonsWithA(Circle);
    trigger(SDL_JOYSTICK_AXIS_MAX / 2);
    requireButtonsWithA(Square | R2);
    writeConfig("SDLButton:a = Cross\nReloadInputMapping = PAD:R2\n");
    trigger(SDL_JOYSTICK_AXIS_MAX);
    requireButtonsWithA(Square | R2);
    trigger(SDL_JOYSTICK_AXIS_MIN);
    requireButtonsWithA(Square);
    trigger(SDL_JOYSTICK_AXIS_MAX / 2);
    requireButtonsWithA(Cross | R2);
    trigger(SDL_JOYSTICK_AXIS_MIN);
    writeConfig("ReloadInputMapping = KEY:F1\n");
    trigger(SDL_JOYSTICK_AXIS_MAX);
    trigger(SDL_JOYSTICK_AXIS_MIN);
}

void ControllerAxisRemapping(PadInput& padInput, DisplayWindow& window, int device, const std::filesystem::path& configPath) {
    constexpr std::uint32_t Cross = 0x4000;
    constexpr std::uint32_t L2 = 0x0100;
    constexpr std::uint32_t R2 = 0x0200;
    constexpr std::uint32_t TouchPad = 0x100000;
    SDL_Joystick* joystick = SDL_JoystickFromInstanceID(SDL_JoystickGetDeviceInstanceID(device));
    Require(joystick != nullptr);
    const auto apply = [&](const char* contents) {
        {
            std::ofstream config(configPath, std::ios::trunc);
            config << "ReloadInputMapping = KEY:F1\n" << contents;
            Require(config.good());
        }
        for (const Uint32 type : {SDL_KEYDOWN, SDL_KEYUP}) {
            SDL_Event event{};
            event.type = type;
            event.key.keysym.scancode = SDL_SCANCODE_F1;
            padInput.HandleEvent(event, window);
        }
    };
    const auto move = [&](SDL_GameControllerAxis axis, Sint16 value) {
        Require(SDL_JoystickSetVirtualAxis(joystick, axis, value) == 0);
        UpdateWithReports(padInput, window);
    };
    const auto requireSticks = [](int leftX, int leftY, int rightX, int rightY, std::source_location where = std::source_location::current()) {
        const auto state = Pad::ReadState(0);
        Require(state.left_stick_x == leftX && state.left_stick_y == leftY, where);
        Require(state.right_stick_x == rightX && state.right_stick_y == rightY, where);
    };
    const auto requireTriggers = [](std::uint32_t buttons, int l2, int r2, std::source_location where = std::source_location::current()) {
        const auto state = Pad::ReadState(0);
        Require(state.buttons == buttons && state.analog_buttons_l2 == l2 && state.analog_buttons_r2 == r2, where);
    };
    constexpr Sint16 Low = SDL_JOYSTICK_AXIS_MIN;
    constexpr Sint16 High = SDL_JOYSTICK_AXIS_MAX;

    apply("");
    for (const auto axis : {SDL_CONTROLLER_AXIS_LEFTX, SDL_CONTROLLER_AXIS_LEFTY, SDL_CONTROLLER_AXIS_RIGHTX, SDL_CONTROLLER_AXIS_RIGHTY}) move(axis, 0);
    for (const auto axis : {SDL_CONTROLLER_AXIS_TRIGGERLEFT, SDL_CONTROLLER_AXIS_TRIGGERRIGHT}) move(axis, Low);
    requireSticks(128, 128, 128, 128);
    requireTriggers(0, 0, 0);
    move(SDL_CONTROLLER_AXIS_LEFTX, High);
    move(SDL_CONTROLLER_AXIS_RIGHTY, Low);
    requireSticks(255, 128, 128, 0);

    apply("SDLAxis:leftx = RightStickX\nSDLAxis:lefty = RightStickY\nSDLAxis:rightx = LeftStickX\nSDLAxis:righty = LeftStickY\n");
    padInput.Update(window);
    requireSticks(128, 0, 255, 128);

    apply("SDLAxis:leftx = -LeftStickX\nSDLAxis:righty = -RightStickY\n");
    padInput.Update(window);
    requireSticks(0, 128, 128, 255);

    apply("SDLAxis:leftx = None\nSDLAxis:righty = LeftStickX\nSDLAxis:rightx = LeftStickX\n");
    move(SDL_CONTROLLER_AXIS_RIGHTX, High / 2);
    requireSticks(0, 128, 128, 128);
    move(SDL_CONTROLLER_AXIS_RIGHTX, 0);

    apply("SDLAxis:leftx = RightStickX\nRightStickDeadzone = 50\n");
    move(SDL_CONTROLLER_AXIS_RIGHTY, 0);
    move(SDL_CONTROLLER_AXIS_LEFTX, High / 4);
    requireSticks(128, 128, 128, 128);
    move(SDL_CONTROLLER_AXIS_LEFTX, High);
    requireSticks(128, 128, 255, 128);
    move(SDL_CONTROLLER_AXIS_LEFTX, 0);

    apply("SDLAxis:lefttrigger = R2\nSDLAxis:righttrigger = L2\n");
    move(SDL_CONTROLLER_AXIS_TRIGGERLEFT, High);
    requireTriggers(R2, 0, 255);
    move(SDL_CONTROLLER_AXIS_TRIGGERLEFT, Low);
    move(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 0);
    const auto half = Pad::ReadState(0);
    Require(half.buttons == L2 && half.analog_buttons_l2 >= 127 && half.analog_buttons_l2 <= 128 && half.analog_buttons_r2 == 0);
    move(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, Low);

    apply("SDLAxis:lefttrigger = TouchRight\n");
    move(SDL_CONTROLLER_AXIS_TRIGGERLEFT, Low / 2);
    requireTriggers(0, 0, 0);
    Require(Pad::ReadState(0).touch_data_touch_num == 0);
    move(SDL_CONTROLLER_AXIS_TRIGGERLEFT, High / 2);
    requireTriggers(TouchPad, 0, 0);
    const auto right = Pad::ReadState(0);
    Require(right.touch_data_touch_num == 1 && right.touch_data_touch0_x == kTouchPadWidth * 3 / 4 && right.touch_data_touch0_y == kTouchPadHeight / 2);
    move(SDL_CONTROLLER_AXIS_TRIGGERLEFT, Low);
    requireTriggers(0, 0, 0);
    Require(Pad::ReadState(0).touch_data_touch_num == 0);

    apply("SDLAxis:lefttrigger = Cross\nSDLAxis:righttrigger = TouchPad\n");
    move(SDL_CONTROLLER_AXIS_TRIGGERLEFT, Low / 2);
    requireTriggers(0, 0, 0);
    move(SDL_CONTROLLER_AXIS_TRIGGERLEFT, High / 2);
    requireTriggers(Cross, 0, 0);
    move(SDL_CONTROLLER_AXIS_TRIGGERLEFT, Low);
    move(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, High);
    requireTriggers(TouchPad, 0, 0);
    Require(Pad::ReadState(0).touch_data_touch_num == 1);

    apply("SDLAxis:righttrigger = None\n");
    padInput.Update(window);
    requireTriggers(0, 0, 0);
    move(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, Low);
    apply("");
}

void MappingsOutsideTheUsual(PadInput& padInput, DisplayWindow& window) {
    constexpr std::uint32_t Cross = 0x4000;
    constexpr std::uint8_t Centre = 128;
    constexpr int PressInput = 0;
    constexpr int StickInput = 1;
    constexpr int TriggerInput = 2;
    SDL_VirtualJoystickDesc desc{};
    desc.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
    desc.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
    desc.naxes = 6;
    desc.nbuttons = 16;
    desc.vendor_id = 0x1209;
    desc.product_id = 0x0002;
    desc.name = "a:Controller";
    const int device = SDL_JoystickAttachVirtualEx(&desc);
    Require(device >= 0);
    std::array<char, 33> guid{};
    SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(device), guid.data(), static_cast<int>(guid.size()));
    Require(SDL_GameControllerAddMapping((std::string(guid.data()) + "," + desc.name + ",a:b0,leftx:a0,rightx:a0,LeftY:b1,lefttrigger:b2,").c_str()) >= 0);
    SDL_Event event{};
    event.type = SDL_CONTROLLERDEVICEADDED;
    event.cdevice.which = device;
    padInput.HandleEvent(event, window);
    Require(padInput.SlotOccupied(0));
    SDL_Joystick* joystick = SDL_JoystickFromInstanceID(SDL_JoystickGetDeviceInstanceID(device));
    Require(joystick != nullptr);
    const auto button = [&](int input, bool down) {
        Require(SDL_JoystickSetVirtualButton(joystick, input, down ? 1 : 0) == 0);
        SDL_GameControllerUpdate();
    };
    HandleQueuedEvents(padInput, window);
    ReadQueued();

    button(PressInput, true);
    button(PressInput, false);
    HandleQueuedEvents(padInput, window);
    const auto tapped = ReadQueued();
    Require(tapped.size() == 2 && tapped[0].buttons == Cross && tapped[1].buttons == 0);

    Require(SDL_JoystickSetVirtualAxis(joystick, 0, SDL_JOYSTICK_AXIS_MAX) == 0);
    SDL_GameControllerUpdate();
    HandleQueuedEvents(padInput, window);
    const auto moved = ReadQueued();
    Require(!moved.empty());
    for (const auto& sample : moved) Require(sample.left_stick_x == 255 && sample.right_stick_x == 255);

    button(StickInput, true);
    HandleQueuedEvents(padInput, window);
    Require(Pad::ReadState(0).left_stick_y == 255);
    ReadQueued();
    button(StickInput, false);
    HandleQueuedEvents(padInput, window);
    const auto released = ReadQueued();
    Require(!released.empty());
    for (const auto& sample : released) Require(sample.left_stick_y == Centre);

    button(PressInput, true);
    button(PressInput, false);
    Require(SDL_JoystickSetVirtualAxis(joystick, 0, SDL_JOYSTICK_AXIS_MIN) == 0);
    SDL_GameControllerUpdate();
    HandleQueuedEvents(padInput, window);
    const auto tappedThenMoved = ReadQueued();
    Require(tappedThenMoved.size() == 3);
    Require(tappedThenMoved[0].buttons == Cross && tappedThenMoved[0].left_stick_x == 255 && tappedThenMoved[0].right_stick_x == 255);
    Require(tappedThenMoved[1].buttons == 0 && tappedThenMoved[1].left_stick_x == 255 && tappedThenMoved[1].right_stick_x == 255);
    Require(tappedThenMoved[2].buttons == 0 && tappedThenMoved[2].left_stick_x == 0 && tappedThenMoved[2].right_stick_x == 0);

    button(PressInput, true);
    button(StickInput, true);
    button(PressInput, false);
    Require(SDL_JoystickSetVirtualAxis(joystick, 0, SDL_JOYSTICK_AXIS_MAX) == 0);
    SDL_GameControllerUpdate();
    HandleQueuedEvents(padInput, window);
    const auto stickBetween = ReadQueued();
    Require(stickBetween.size() == 4);
    for (const auto& sample : stickBetween) {
        const bool last = &sample == &stickBetween.back();
        Require(sample.left_stick_x == (last ? 255 : 0) && sample.right_stick_x == (last ? 255 : 0));
    }
    Require(stickBetween[1].buttons == Cross && stickBetween[1].left_stick_y == 255 && stickBetween[2].buttons == 0);
    button(StickInput, false);
    HandleQueuedEvents(padInput, window);
    ReadQueued();

    button(TriggerInput, true);
    button(TriggerInput, false);
    HandleQueuedEvents(padInput, window);
    const auto pulled = ReadQueued();
    Require(pulled.size() == 2 && pulled[0].analog_buttons_l2 == 255 && pulled[1].analog_buttons_l2 == 0);

    event.type = SDL_CONTROLLERDEVICEREMOVED;
    event.cdevice.which = SDL_JoystickGetDeviceInstanceID(device);
    padInput.HandleEvent(event, window);
    Require(!padInput.SlotOccupied(0));
    Require(SDL_JoystickDetachVirtual(device) == 0);
}

void OutputsWithTwoBindings(PadInput& padInput, DisplayWindow& window, const std::filesystem::path& configPath) {
    constexpr std::uint32_t Cross = 0x4000;
    constexpr std::uint32_t Circle = 0x2000;
    constexpr std::uint32_t L2 = 0x0100;
    constexpr std::array<int, 3> firstInputs{0, 2, 4};
    constexpr std::array<int, 3> secondInputs{1, 3, 5};
    SDL_VirtualJoystickDesc desc{};
    desc.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
    desc.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
    desc.naxes = 6;
    desc.nbuttons = 16;
    desc.vendor_id = 0x1209;
    desc.product_id = 0x0001;
    desc.name = "Virtual Controller With Shared Outputs";
    const int device = SDL_JoystickAttachVirtualEx(&desc);
    Require(device >= 0);
    std::array<char, 33> guid{};
    SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(device), guid.data(), static_cast<int>(guid.size()));
    Require(SDL_GameControllerAddMapping((std::string(guid.data()) + "," + desc.name + ",a:b0,a:b1,lefttrigger:b2,lefttrigger:b3,b:b4, b :b5,leftx:a0,x:+a0,y:+a1,rightx:a1,").c_str()) >= 0);

    SDL_Event event{};
    event.type = SDL_CONTROLLERDEVICEADDED;
    event.cdevice.which = device;
    padInput.HandleEvent(event, window);
    Require(padInput.SlotOccupied(0));
    SDL_Joystick* joystick = SDL_JoystickFromInstanceID(SDL_JoystickGetDeviceInstanceID(device));
    Require(joystick != nullptr);
    const auto press = [&](const std::array<int, 3>& inputs, bool down) {
        for (const int input : inputs) Require(SDL_JoystickSetVirtualButton(joystick, input, down ? 1 : 0) == 0);
        SDL_GameControllerUpdate();
        HandleQueuedEvents(padInput, window);
    };
    press(firstInputs, true);
    press(secondInputs, true);
    Require(Pad::ReadState(0).buttons == (Cross | Circle | L2) && Pad::ReadState(0).analog_buttons_l2 == 255);
    ReadQueued();
    press(firstInputs, false);
    for (const auto& sample : ReadQueued()) Require(sample.buttons == (Cross | Circle | L2) && sample.analog_buttons_l2 == 255);
    press(secondInputs, false);
    Require(Pad::ReadState(0).buttons == 0 && Pad::ReadState(0).analog_buttons_l2 == 0);

    const auto reload = [&] {
        SDL_Event key{};
        key.key.keysym.scancode = SDL_SCANCODE_F1;
        key.type = SDL_KEYDOWN;
        padInput.HandleEvent(key, window);
        key.type = SDL_KEYUP;
        padInput.HandleEvent(key, window);
    };
    const auto configure = [&](const char* target) {
        std::ofstream config(configPath, std::ios::trunc);
        config << "ReloadInputMapping = KEY:F1\nReloadInputMapping = PAD:Square\nReloadInputMapping = PAD:Triangle\n"
               << "SDLButton:b = " << target << "\n";
        Require(config.good());
    };
    configure("Circle");
    reload();
    Require(SDL_JoystickSetVirtualButton(joystick, 4, 1) == 0);
    SDL_GameControllerUpdate();
    HandleQueuedEvents(padInput, window);
    Require(Pad::ReadState(0).buttons == Circle);
    const auto checkChord = [&](int axis, std::uint32_t button) {
        for (const bool swap : {true, false}) {
            configure(swap ? "Cross" : "Circle");
            Require(SDL_JoystickSetVirtualAxis(joystick, axis, SDL_JOYSTICK_AXIS_MAX) == 0);
            SDL_GameControllerUpdate();
            HandleQueuedEvents(padInput, window);
            const auto expected = swap ? Cross : Circle;
            Require(Pad::ReadState(0).buttons == (button | expected));
            configure(swap ? "Circle" : "Cross");
            Require(SDL_JoystickSetVirtualAxis(joystick, axis, SDL_JOYSTICK_AXIS_MAX - 1) == 0);
            SDL_GameControllerUpdate();
            HandleQueuedEvents(padInput, window);
            Require(Pad::ReadState(0).buttons == (button | expected));
            Require(SDL_JoystickSetVirtualAxis(joystick, axis, 0) == 0);
            SDL_GameControllerUpdate();
            HandleQueuedEvents(padInput, window);
            Require(Pad::ReadState(0).buttons == expected);
        }
    };
    constexpr std::uint32_t Triangle = 0x1000;
    constexpr std::uint32_t Square = 0x8000;
    checkChord(1, Triangle);
    checkChord(0, Square);
    Require(SDL_JoystickSetVirtualButton(joystick, 4, 0) == 0);
    SDL_GameControllerUpdate();
    HandleQueuedEvents(padInput, window);
    Require(std::ofstream(configPath, std::ios::trunc).good());
    reload();

    event.type = SDL_CONTROLLERDEVICEREMOVED;
    event.cdevice.which = SDL_JoystickGetDeviceInstanceID(device);
    padInput.HandleEvent(event, window);
    Require(!padInput.SlotOccupied(0));
    Require(SDL_JoystickDetachVirtual(device) == 0);
}

void CreatePressesMissingTouchpadButton(PadInput& padInput, DisplayWindow& window, Uint16 product, SDL_GameControllerType type, const char* bindings) {
    constexpr std::uint32_t TouchPad = 0x100000;
    SDL_VirtualJoystickDesc desc{};
    desc.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
    desc.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
    desc.naxes = 6;
    desc.nbuttons = 16;
    desc.vendor_id = 0x054c;
    desc.product_id = product;
    desc.name = "Virtual PlayStation Controller";
    const int device = SDL_JoystickAttachVirtualEx(&desc);
    Require(device >= 0);
    if (bindings != nullptr) {
        std::array<char, 33> guid{};
        SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(device), guid.data(), static_cast<int>(guid.size()));
        Require(SDL_GameControllerAddMapping((std::string(guid.data()) + "," + desc.name + "," + bindings).c_str()) >= 0);
    }
    SDL_GameController* controller = SDL_GameControllerOpen(device);
    Require(controller != nullptr);
    Require(SDL_GameControllerGetType(controller) == type);
    Require((SDL_GameControllerHasButton(controller, SDL_CONTROLLER_BUTTON_TOUCHPAD) == SDL_TRUE) == (bindings != nullptr));

    SDL_Event event{};
    event.type = SDL_CONTROLLERDEVICEADDED;
    event.cdevice.which = device;
    padInput.HandleEvent(event, window);
    Require(padInput.SlotOccupied(0));
    const auto press = [&](int button) {
        SDL_Joystick* joystick = SDL_GameControllerGetJoystick(controller);
        Require(SDL_JoystickSetVirtualButton(joystick, button, 1) == 0);
        UpdateWithReports(padInput, window);
        const PadData held = Pad::ReadState(0);
        Require(SDL_JoystickSetVirtualButton(joystick, button, 0) == 0);
        UpdateWithReports(padInput, window);
        const PadData released = Pad::ReadState(0);
        Require(released.buttons == 0 && released.touch_data_touch_num == 0);
        return held;
    };
    const PadData create = press(4);
    if (bindings == nullptr) {
        Require(create.buttons == TouchPad && create.touch_data_touch_num == 1);
        Require(create.touch_data_touch0_x == kTouchPadWidth / 2 && create.touch_data_touch0_y == kTouchPadHeight / 2);
        ModalDialogSetPresenter_nid_postfix(true);
        ModalDialogRequest request;
        request.message = u"Continue?";
        request.buttons = {u"Yes", u"No"};
        Require(ModalDialogOpen_nid_postfix(request));
        Require(SDL_JoystickSetVirtualButton(SDL_GameControllerGetJoystick(controller), 4, 1) == 0);
        UpdateWithReports(padInput, window);
        ModalDialogClose_nid_postfix();
        ModalDialogReset_nid_postfix();
        ModalDialogSetPresenter_nid_postfix(false);
        padInput.Update(window);
        const PadData afterDialog = Pad::ReadState(0);
        Require(afterDialog.buttons == 0 && afterDialog.touch_data_touch_num == 0);
        Require(SDL_JoystickSetVirtualButton(SDL_GameControllerGetJoystick(controller), 4, 0) == 0);
        UpdateWithReports(padInput, window);
        const PadData pressedAgain = press(4);
        Require(pressedAgain.buttons == TouchPad && pressedAgain.touch_data_touch_num == 1);
    } else {
        Require(create.buttons == 0 && create.touch_data_touch_num == 0);
        Require(press(5).buttons == TouchPad);
    }

    event.type = SDL_CONTROLLERDEVICEREMOVED;
    event.cdevice.which = SDL_JoystickGetDeviceInstanceID(device);
    padInput.HandleEvent(event, window);
    Require(!padInput.SlotOccupied(0));
    SDL_GameControllerClose(controller);
    Require(SDL_JoystickDetachVirtual(device) == 0);
}

struct SentEffects {
    std::vector<std::vector<std::uint8_t>> mutes;
    int result = 0;
};

int SDLCALL RecordEffect(void* userdata, const void* data, int size) {
    auto& sent = *static_cast<SentEffects*>(userdata);
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    if (size == 47 && (bytes[1] & 0x02) != 0) sent.mutes.emplace_back(bytes, bytes + size);
    return sent.result;
}

void MuteButtonMutesTheMicrophone(PadInput& padInput, DisplayWindow& window, const std::filesystem::path& configPath) {
    const auto connect = [&](Uint16 vendor, Uint16 product, SentEffects& sent) {
        SDL_VirtualJoystickDesc desc{};
        desc.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
        desc.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
        desc.naxes = 6;
        desc.nbuttons = 16;
        desc.vendor_id = vendor;
        desc.product_id = product;
        desc.name = "Virtual Mute Controller";
        desc.userdata = &sent;
        desc.SendEffect = RecordEffect;
        const int device = SDL_JoystickAttachVirtualEx(&desc);
        Require(device >= 0);
        SDL_Event event{};
        event.type = SDL_CONTROLLERDEVICEADDED;
        event.cdevice.which = device;
        padInput.HandleEvent(event, window);
        Require(padInput.SlotOccupied(0));
        return device;
    };
    const auto disconnect = [&](int device) {
        SDL_Event event{};
        event.type = SDL_CONTROLLERDEVICEREMOVED;
        event.cdevice.which = SDL_JoystickGetDeviceInstanceID(device);
        padInput.HandleEvent(event, window);
        Require(!padInput.SlotOccupied(0));
        Require(SDL_JoystickDetachVirtual(device) == 0);
    };
    const auto press = [&](int device) {
        SDL_Event event{};
        event.type = SDL_CONTROLLERBUTTONDOWN;
        event.cbutton.which = SDL_JoystickGetDeviceInstanceID(device);
        event.cbutton.button = SDL_CONTROLLER_BUTTON_MISC1;
        event.cbutton.state = SDL_PRESSED;
        padInput.HandleEvent(event, window);
        Require(Pad::ReadState(0).buttons == 0);
        event.type = SDL_CONTROLLERBUTTONUP;
        event.cbutton.state = SDL_RELEASED;
        padInput.HandleEvent(event, window);
    };
    const auto muted = [] { return (HostAudioInMuteState_nid_no_patch() & 1u) != 0; };
    const auto isMute = [](const std::vector<std::uint8_t>& effect, bool on) {
        std::vector<std::uint8_t> expected(47);
        expected[1] = 0x03;
        expected[8] = on ? 0x01 : 0x00;
        expected[9] = on ? 0x10 : 0x00;
        return effect == expected;
    };

    SentEffects other;
    int device = connect(0x045e, 0x0b12, other);
    press(device);
    Require(other.mutes.empty() && !muted());
    disconnect(device);

    SentEffects dualSense;
    device = connect(0x054c, 0x0ce6, dualSense);
    Require(dualSense.mutes.size() == 1 && isMute(dualSense.mutes[0], false) && !muted());
    press(device);
    Require(dualSense.mutes.size() == 2 && isMute(dualSense.mutes[1], true) && muted());
    press(device);
    Require(dualSense.mutes.size() == 3 && isMute(dualSense.mutes[2], false) && !muted());

    dualSense.result = -1;
    press(device);
    Require(dualSense.mutes.size() == 4 && !muted());
    dualSense.result = 0;
    press(device);
    Require(muted());
    disconnect(device);
    Require(isMute(dualSense.mutes.back(), false) && muted());

    device = connect(0x054c, 0x0ce6, dualSense);
    Require(isMute(dualSense.mutes.back(), false) && !muted());
    {
        std::ofstream config(configPath, std::ios::trunc);
        config << "SDLButton:misc1 = None\n";
        Require(config.good());
    }
    SDL_Event reload{};
    reload.type = SDL_KEYDOWN;
    reload.key.keysym.scancode = SDL_SCANCODE_F1;
    padInput.HandleEvent(reload, window);
    padInput.Update(window);
    const auto count = dualSense.mutes.size();
    press(device);
    Require(dualSense.mutes.size() == count && !muted());
    disconnect(device);
}

void MouseOpenReleasesBindings() {
    Pad::Initialize();
    Require(sceMouseInit() == 0);
    DisplayWindow window;
    PadInput padInput;
    padInput.Update(window);
    constexpr auto square = static_cast<std::uint32_t>(Pad::PadButton::Square);
    for (bool windowEvent : {false, true}) {
        SDL_Event button{};
        button.type = SDL_MOUSEBUTTONDOWN;
        button.button.button = SDL_BUTTON_LEFT;
        padInput.HandleEvent(button, window);
        Require((Pad::ReadState(0).buttons & square) != 0);
        const int handle = sceMouseOpen(255, 0, 0, nullptr);
        Require(handle >= 0);
        if (windowEvent) {
            SDL_Event resize{};
            resize.type = SDL_WINDOWEVENT;
            resize.window.event = SDL_WINDOWEVENT_SIZE_CHANGED;
            padInput.HandleEvent(resize, window);
        } else {
            padInput.Update(window);
        }
        Require((Pad::ReadState(0).buttons & square) == 0);
        button.type = SDL_MOUSEBUTTONUP;
        padInput.HandleEvent(button, window);
        Require(sceMouseClose(handle) == 0);
    }
}

int MouseTouchRelease() {
    VideoOutTestEnvironment environment;
    const bool displayRequired = std::getenv("ANYPS5_REQUIRE_DISPLAY") != nullptr;
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) {
        Require(!displayRequired);
        std::printf("skipped, no display: %s\n", SDL_GetError());
        return 77;
    }
    DisplayWindow window;
    try {
        window.Ensure(960, 540);
    } catch (const std::runtime_error& error) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        if (displayRequired) throw;
        std::printf("skipped, no display or Vulkan device: %s\n", error.what());
        return 77;
    }
    int height = 0;
    SDL_GetWindowSize(window.Handle(), nullptr, &height);
    Require(height > 1);
    Pad::Initialize();
    {
        PadInput input;
        std::array<PadData, 8> samples{};
        input.Update(window);
        Pad::Read(samples.data(), 8, 0);
        SDL_Event button{};
        button.type = SDL_MOUSEBUTTONDOWN;
        button.button.button = SDL_BUTTON_LEFT;
        input.HandleEvent(button, window);
        SDL_Event move{};
        move.type = SDL_MOUSEMOTION;
        move.motion.y = height / 2;
        input.HandleEvent(move, window);
        move.motion.y = height - 1;
        input.HandleEvent(move, window);
        button.type = SDL_MOUSEBUTTONUP;
        button.button.y = move.motion.y;
        input.HandleEvent(button, window);
        input.Update(window);
        Require(Pad::Read(samples.data(), 8, 0) == 3);
        Require(samples[0].touch_data_touch_num == 1 && samples[0].touch_data_touch0_y == 0);
        Require(samples[1].touch_data_touch_num == 1 && samples[1].touch_data_touch0_y == (height - 1) * kTouchPadHeight / height);
        Require(samples[1].touch_data_touch0_id == samples[0].touch_data_touch0_id);
        Require(samples[2].touch_data_touch_num == 0 && Pad::ReadState(0).touch_data_touch_num == 0);
    }
    window.Destroy();
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return 0;
}

}

int main(int argc, char** argv) {
    if (argc > 1 && std::string_view(argv[1]) == "touch-release") return MouseTouchRelease();
    ConfiguredControllerUsesItsPlayerSlot();
    AutomaticControllersSkipReservedPlayerSlots();
    ConnectedSerialCannotClaimAnotherPlayerSlot();
    DisconnectedControllerCanReconnectToItsPlayerSlot();
    DuplicateConfiguredSerialIsRejected();
#ifdef SDL_JOYSTICK_HIDAPI
    std::puts("pad_sdl: SDL drives controllers through HIDAPI");
#else
    std::fputs("pad_sdl: SDL is built without HIDAPI, so a DualSense gets no light bar, touchpad or trigger effects\n", stderr);
    return 1;
#endif
#ifdef __linux__
    SDL_hid_device* const hidraw = SDL_hid_open_path("/dev/null", 0);
    if (hidraw == nullptr) {
        std::fputs("pad_sdl: SDL is built without libudev and has no hidraw backend, so a DualSense gets no light bar, touchpad or trigger effects\n", stderr);
        return 1;
    }
    SDL_hid_close(hidraw);
    Require(SDL_hid_exit() == 0);
#endif

    const auto commandPath = std::filesystem::temp_directory_path() / ("anyps5-pad-sdl-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() { std::error_code error; std::filesystem::remove(path, error); }
    } cleanup{commandPath};
    auto configPath = commandPath;
    configPath.replace_extension(".ini");
    Cleanup configCleanup{configPath};
    {
        std::ofstream config(configPath);
        Require(config.good());
    }
#ifdef _WIN32
    Require(_wputenv_s(L"APS5_PAD_INPUT_FILE", commandPath.c_str()) == 0);
    Require(_wputenv_s(L"ANYPS5_INPUT_CONFIG", configPath.c_str()) == 0);
#else
    Require(setenv("APS5_PAD_INPUT_FILE", commandPath.string().c_str(), 1) == 0);
    Require(setenv("ANYPS5_INPUT_CONFIG", configPath.string().c_str(), 1) == 0);
#endif

    const auto controllerSubsystemLive = [] { return (SDL_WasInit(SDL_INIT_GAMECONTROLLER) & SDL_INIT_GAMECONTROLLER) != 0; };
    Require(!controllerSubsystemLive());
    std::thread([&] {
        PadInput owner;
        Require(controllerSubsystemLive());
    }).join();
    Require(!controllerSubsystemLive());

    Require(SDL_Init(SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK) == 0);

    const int hostJoysticks = SDL_NumJoysticks();
    if (hostJoysticks < 0) {
        std::fprintf(stderr, "pad_sdl: SDL_NumJoysticks failed: %s\n", SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK);
        return 1;
    }
    if (hostJoysticks > 0) {
        std::fprintf(stderr, "pad_sdl: skipped, SDL sees %d host joysticks, which take the pad slots this test checks\n", hostJoysticks);
        SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK);
        return 77;
    }

    MouseOpenReleasesBindings();

    SDL_VirtualJoystickDesc desc{};
    desc.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
    desc.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
    desc.naxes = 6;
    desc.nbuttons = 16;
    desc.name = "Virtual Controller 0";
    const int dev0 = SDL_JoystickAttachVirtualEx(&desc);
    Require(dev0 >= 0);
    Require(SDL_IsGameController(dev0));
    SDL_GameController* serialProbe = SDL_GameControllerOpen(dev0);
    Require(serialProbe != nullptr);
    Require(SDL_GameControllerGetSerial(serialProbe) == nullptr);
    SDL_GameControllerClose(serialProbe);

    const std::array<const char*, Pad::ControllerAssignmentSlots> serialVariables{
        "ANYPS5_PAD_PLAYER_1_SERIAL", "ANYPS5_PAD_PLAYER_2_SERIAL",
        "ANYPS5_PAD_PLAYER_3_SERIAL", "ANYPS5_PAD_PLAYER_4_SERIAL"};
    for (std::size_t slot = 0; slot < serialVariables.size(); ++slot) {
        const char* value = slot == 1 ? "reserved-test-serial" : "";
#ifdef _WIN32
        Require(_putenv_s(serialVariables[slot], value) == 0);
#else
        Require(setenv(serialVariables[slot], value, 1) == 0);
#endif
    }

    {
        PadInput shared;
        Require(controllerSubsystemLive());
    }
    Require(controllerSubsystemLive());

    DisplayWindow window;
    PadInput padInput;
    Require(padInput.SlotOccupied(0));
    Require(!padInput.SlotOccupied(1));
    Require(!padInput.SlotOccupied(2));

    const auto pump = [&] {
        SDL_Event event{};
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_CONTROLLERDEVICEADDED || event.type == SDL_CONTROLLERDEVICEREMOVED) {
                padInput.HandleEvent(event, window);
            }
        }
    };
    const auto attach = [&] {
        const int device = SDL_JoystickAttachVirtualEx(&desc);
        Require(device >= 0 && SDL_IsGameController(device));
        pump();
        return device;
    };
    const auto detach = [&](SDL_JoystickID instance) {
        for (int device = 0; device < SDL_NumJoysticks(); ++device) {
            if (SDL_JoystickGetDeviceInstanceID(device) == instance) {
                Require(SDL_JoystickDetachVirtual(device) == 0);
                pump();
                return;
            }
        }
        Require(false);
    };
    pump();
    Require(padInput.SlotOccupied(0));
    Require(!padInput.SlotOccupied(1));
    Require(!padInput.SlotOccupied(2));

    desc.name = "Virtual Controller 1";
    const auto id1 = SDL_JoystickGetDeviceInstanceID(attach());
    Require(padInput.SlotOccupied(0));
    Require(!padInput.SlotOccupied(1));
    Require(padInput.SlotOccupied(2));
    Require(Pad::IsConnected(2));

    detach(SDL_JoystickGetDeviceInstanceID(dev0));
    Require(!padInput.SlotOccupied(0));
    Require(!padInput.SlotOccupied(1));
    Require(padInput.SlotOccupied(2));
    Require(Pad::IsConnected(2));

    desc.name = "Virtual Controller 0";
    const int reconnected = attach();
    const auto id0 = SDL_JoystickGetDeviceInstanceID(reconnected);
    Require(padInput.SlotOccupied(0));
    Require(!padInput.SlotOccupied(1));
    Require(padInput.SlotOccupied(2));
    HandOff(padInput, window, reconnected);
    TouchKeysAfterModal(padInput, window);
    PressesReportedTogether(padInput, window, reconnected);
    ControllerHotkeysAfterModal(padInput, window, reconnected, configPath);
    ControllerRemapping(padInput, window, reconnected, configPath);
    ControllerAxisRemapping(padInput, window, reconnected, configPath);

    const auto id2 = SDL_JoystickGetDeviceInstanceID(attach());
    const auto spare = SDL_JoystickGetDeviceInstanceID(attach());
    const auto nextSpare = SDL_JoystickGetDeviceInstanceID(attach());
    Require(padInput.SlotOccupied(3));
    Require(SDL_GameControllerFromInstanceID(spare) == nullptr);
    Require(SDL_GameControllerFromInstanceID(nextSpare) == nullptr);

    detach(id1);
    Require(!padInput.SlotOccupied(1));
    Require(padInput.SlotOccupied(2));
    Require(Pad::IsConnected(2));
    auto* replacement = SDL_JoystickFromInstanceID(spare);
    Require(replacement != nullptr);
    Require(SDL_JoystickSetVirtualButton(replacement, SDL_CONTROLLER_BUTTON_A, 1) == 0);
    SDL_GameControllerUpdate();
    padInput.Update(window);
    Require(Pad::ReadState(2).buttons == static_cast<std::uint32_t>(Pad::PadButton::Cross));
    Require(Pad::ReadState(3).buttons == 0);

    Require(SDL_GameControllerFromInstanceID(nextSpare) == nullptr);
    const auto pull = [&](SDL_Joystick* pad, Sint16 value) {
        Require(pad != nullptr);
        Require(SDL_JoystickSetVirtualAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT, value) == 0);
        SDL_JoystickUpdate();
        padInput.Update(window);
        return Pad::ReadState(2).analog_buttons_l2;
    };
    Require(pull(replacement, SDL_JOYSTICK_AXIS_MAX) == 255);
    ModalDialogSetPresenter_nid_postfix(true);
    ModalDialogRequest request;
    request.message = u"Continue?";
    request.buttons = {u"OK"};
    Require(ModalDialogOpen_nid_postfix(request));
    detach(spare);
    ModalDialogClose_nid_postfix();
    ModalDialogSetPresenter_nid_postfix(false);
    Require(pull(SDL_JoystickFromInstanceID(nextSpare), SDL_JOYSTICK_AXIS_MAX) == 255);
    Require(padInput.SlotOccupied(2));
    Require(SDL_GameControllerFromInstanceID(nextSpare) != nullptr);
    detach(nextSpare);
    Require(padInput.SlotOccupied(0));
    Require(!padInput.SlotOccupied(1));
    Require(!padInput.SlotOccupied(2));
    Require(!Pad::IsConnected(2));

    detach(id2);
    detach(id0);
    Require(!padInput.SlotOccupied(0));
    Require(!padInput.SlotOccupied(1));
    Require(!padInput.SlotOccupied(2));
    InjectedAnswer(padInput, window, commandPath);
    InjectedPressAfterUnreadRelease(padInput, window, commandPath, 3, false);
    InjectedPressAfterUnreadRelease(padInput, window, commandPath, 4, true);
    OutputsWithTwoBindings(padInput, window, configPath);
    MappingsOutsideTheUsual(padInput, window);
    CreatePressesMissingTouchpadButton(padInput, window, 0x0ce6, SDL_CONTROLLER_TYPE_PS5, nullptr);
    CreatePressesMissingTouchpadButton(padInput, window, 0x09cc, SDL_CONTROLLER_TYPE_PS4, "a:b0,back:b4,touchpad:b5,");
    MuteButtonMutesTheMicrophone(padInput, window, configPath);

    SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK);

    return 0;
}
