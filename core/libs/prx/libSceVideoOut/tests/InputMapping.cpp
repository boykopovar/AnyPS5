#include "prx/libScePad/include/InputMapping.hpp"
#include "SDL_keyboard.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

extern "C" void SDL_SetScancodeName(SDL_Scancode scancode, const char* name);

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

std::filesystem::path root;

void setConfigPath(const std::filesystem::path& path) {
#ifdef _WIN32
    require(_wputenv_s(L"ANYPS5_INPUT_CONFIG", path.wstring().c_str()) == 0, "set ANYPS5_INPUT_CONFIG");
#else
    require(::setenv("ANYPS5_INPUT_CONFIG", path.string().c_str(), 1) == 0, "set ANYPS5_INPUT_CONFIG");
#endif
}

void useConfig(const std::string& text) {
    const auto path = root / "anyps5-input.ini";
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << text;
        require(file.good(), "write the input mapping");
    }
    setConfigPath(path);
}

bool rejects(const std::string& text) {
    useConfig(text);
    try {
        Pad::LoadInputMapping();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

std::vector<SDL_Scancode> keysFor(Pad::InputControl control) {
    std::vector<SDL_Scancode> keys;
    for (const auto& binding : Pad::LoadInputMapping().bindings) {
        if (binding.control == control && binding.key != SDL_SCANCODE_UNKNOWN) keys.push_back(binding.key);
    }
    return keys;
}

bool hasKey(const std::vector<SDL_Scancode>& keys, SDL_Scancode key) {
    return std::find(keys.begin(), keys.end(), key) != keys.end();
}

std::uint8_t plainStickByte(std::int16_t axis) {
    return static_cast<std::uint8_t>(((static_cast<std::int32_t>(axis) + 32768) * 255 + 32767) / 65535);
}

void settingsDefault() {
    useConfig("Cross = KEY:F\n");
    const auto configuration = Pad::LoadInputMapping();
    require(configuration.settings.leftStickDeadzonePercent == 0 && configuration.settings.rightStickDeadzonePercent == 0, "deadzones default to 0");
    require(configuration.settings.mouseSensitivity == Pad::DefaultMouseSensitivity, "mouse sensitivity defaults to 1");
}

void settingsParse() {
    useConfig("leftstickdeadzone = 12 ; worn stick\nRightStickDeadzone=5\nMouseSensitivity = 2.5\nCross = KEY:F\n");
    const auto configuration = Pad::LoadInputMapping();
    require(configuration.settings.leftStickDeadzonePercent == 12, "left deadzone is read case-insensitively");
    require(configuration.settings.rightStickDeadzonePercent == 5, "right deadzone is read");
    require(configuration.settings.mouseSensitivity == 2.5, "mouse sensitivity is read");
    bool crossOnF = false;
    for (const auto& binding : configuration.bindings) crossOnF = crossOnF || (binding.control == Pad::InputControl::Button && binding.button == Pad::PadButton::Cross && binding.key == SDL_SCANCODE_F);
    require(crossOnF, "bindings are read alongside settings");
    useConfig("LeftStickDeadzone = -0\nRightStickDeadzone = -00\n");
    const auto signedZero = Pad::LoadInputMapping();
    require(signedZero.settings.leftStickDeadzonePercent == 0 && signedZero.settings.rightStickDeadzonePercent == 0, "a signed zero deadzone reads as 0");
}

void settingsReject() {
    require(rejects("LeftStickDeadzone = 91\n"), "a deadzone above 90 is rejected");
    require(rejects("LeftStickDeadzone = -1\n"), "a negative deadzone is rejected");
    require(rejects("LeftStickDeadzone = 7.5\n"), "a fractional deadzone is rejected");
    require(rejects("RightStickDeadzone =\n"), "an empty deadzone is rejected");
    require(rejects("MouseSensitivity = 0\n"), "a zero mouse sensitivity is rejected");
    require(rejects("MouseSensitivity = 10.5\n"), "a mouse sensitivity above 10 is rejected");
    require(rejects("MouseSensitivity = fast\n"), "a non-numeric mouse sensitivity is rejected");
    const std::string embeddedNull{"MouseSensitivity = 1\0\n", sizeof("MouseSensitivity = 1\0\n") - 1};
    require(rejects(embeddedNull), "an embedded NUL in a mouse sensitivity is rejected");
    require(rejects("MouseSensitivity = 1\nMouseSensitivity = 2\n"), "a setting given twice is rejected");
}

void performanceOverlayBinding() {
    useConfig("Cross = KEY:F\n");
    bool onF10 = false;
    for (const auto& binding : Pad::LoadInputMapping().bindings) onF10 = onF10 || (binding.control == Pad::InputControl::TogglePerformanceOverlay && binding.key == SDL_SCANCODE_F10);
    require(onF10, "F10 toggles the performance overlay by default");
    useConfig("togglePerformanceOverlay = KEY:F9\n");
    bool onF9 = false;
    bool stillOnF10 = false;
    for (const auto& binding : Pad::LoadInputMapping().bindings) {
        if (binding.control != Pad::InputControl::TogglePerformanceOverlay) continue;
        onF9 = onF9 || binding.key == SDL_SCANCODE_F9;
        stillOnF10 = stillOnF10 || binding.key == SDL_SCANCODE_F10;
    }
    require(onF9 && !stillOnF10, "the performance overlay toggle moves to another key");
    require(rejects("TogglePerformanceOverlay = MOUSE:Left\n"), "the performance overlay toggle refuses a mouse button");
}

void screenshotBinding() {
    useConfig("Cross = KEY:F\n");
    bool onF12 = false;
    for (const auto& binding : Pad::LoadInputMapping().bindings) onF12 = onF12 || (binding.control == Pad::InputControl::Screenshot && binding.key == SDL_SCANCODE_F12);
    require(onF12, "F12 takes a screenshot by default");
    useConfig("Screenshot = KEY:F9\n");
    bool onF9 = false;
    bool stillOnF12 = false;
    for (const auto& binding : Pad::LoadInputMapping().bindings) {
        if (binding.control != Pad::InputControl::Screenshot) continue;
        onF9 = onF9 || binding.key == SDL_SCANCODE_F9;
        stillOnF12 = stillOnF12 || binding.key == SDL_SCANCODE_F12;
    }
    require(onF9 && !stillOnF12, "the screenshot key moves to another key");
    require(rejects("Screenshot = MOUSE:Left\n"), "the screenshot key refuses a mouse button");
    require(rejects("Screenshot = WHEEL:Up\n"), "the screenshot key refuses the mouse wheel");
}

std::size_t padStatusBindingsOn(const Pad::InputConfiguration& configuration, SDL_Scancode key) {
    std::size_t count = 0;
    for (const auto& binding : configuration.bindings) count += binding.control == Pad::InputControl::ShowPadStatus && binding.key == key ? 1 : 0;
    return count;
}

void padStatusBinding() {
    useConfig("Cross = KEY:F\n");
    const auto defaults = Pad::LoadInputMapping();
    require(padStatusBindingsOn(defaults, SDL_SCANCODE_F9) == 1, "F9 shows the pad status by default");
    std::size_t padStatus = 0;
    std::size_t onF9 = 0;
    for (const auto& binding : defaults.bindings) {
        padStatus += binding.control == Pad::InputControl::ShowPadStatus ? 1 : 0;
        onF9 += binding.key == SDL_SCANCODE_F9 ? 1 : 0;
    }
    require(padStatus == 1, "the pad status has more than one default input");
    require(onF9 == 1, "another default binding uses F9");
    require(Pad::InputMapping.size() == 45, "the default bindings changed besides the pad status, host volume and reload keys");
    useConfig("ShowPadStatus = KEY:F4\n");
    const auto moved = Pad::LoadInputMapping();
    require(padStatusBindingsOn(moved, SDL_SCANCODE_F4) == 1 && padStatusBindingsOn(moved, SDL_SCANCODE_F9) == 0, "the pad status key moves to another key");
    useConfig("showpadstatus = key:f4\nSHOWPADSTATUS = KEY:F3\nShowPadStatus = KEY:F4\n");
    const auto alternates = Pad::LoadInputMapping();
    require(padStatusBindingsOn(alternates, SDL_SCANCODE_F4) == 1 && padStatusBindingsOn(alternates, SDL_SCANCODE_F3) == 1 && padStatusBindingsOn(alternates, SDL_SCANCODE_F9) == 0, "the pad status keeps alternate keys, once each, whatever the case");
    require(rejects("ShowPadStatus = MOUSE:Left\n"), "the pad status key refuses a mouse button");
    require(rejects("ShowPadStatus = MOUSE:X2\n"), "the pad status key refuses another mouse button");
    require(rejects("ShowPadStatus = WHEEL:Up\n"), "the pad status key refuses the mouse wheel");
    require(rejects("ShowPadStatus = KEY:NoSuchKey\n"), "the pad status key refuses an unknown key");
    require(rejects("ShowPadStatus =\n"), "the pad status key refuses an empty source");
}

void padStatusConflicts() {
    useConfig("ShowPadStatus = KEY:F10\n");
    const auto sharedKey = Pad::LoadInputMapping();
    std::size_t overlayOnF10 = 0;
    for (const auto& binding : sharedKey.bindings) overlayOnF10 += binding.control == Pad::InputControl::TogglePerformanceOverlay && binding.key == SDL_SCANCODE_F10 ? 1 : 0;
    require(padStatusBindingsOn(sharedKey, SDL_SCANCODE_F10) == 1 && overlayOnF10 == 1, "the pad status and the overlay cannot share a key");
    useConfig("Cross = KEY:F9\n");
    const auto taken = Pad::LoadInputMapping();
    bool crossOnF9 = false;
    for (const auto& binding : taken.bindings) crossOnF9 = crossOnF9 || (binding.control == Pad::InputControl::Button && binding.button == Pad::PadButton::Cross && binding.key == SDL_SCANCODE_F9);
    require(crossOnF9 && padStatusBindingsOn(taken, SDL_SCANCODE_F9) == 1, "a pad button on F9 removes the pad status key");
    useConfig("TogglePerformanceOverlay = KEY:F9\n");
    const auto overlayOnPadStatusKey = Pad::LoadInputMapping();
    bool overlayOnF9 = false;
    for (const auto& binding : overlayOnPadStatusKey.bindings) overlayOnF9 = overlayOnF9 || (binding.control == Pad::InputControl::TogglePerformanceOverlay && binding.key == SDL_SCANCODE_F9);
    require(overlayOnF9 && padStatusBindingsOn(overlayOnPadStatusKey, SDL_SCANCODE_F9) == 1, "the overlay on F9 removes the pad status key");
    useConfig("ShowPadStatus = KEY:F4\nTogglePerformanceOverlay = KEY:F9\n");
    const auto swapped = Pad::LoadInputMapping();
    require(padStatusBindingsOn(swapped, SDL_SCANCODE_F4) == 1 && padStatusBindingsOn(swapped, SDL_SCANCODE_F9) == 0, "moving the pad status key off F9 keeps it off");
}

void volumeUpAction() {
    useConfig("volumeup = KEY:F2\nVolumeUp = KEY:F3\n");
    const auto keys = keysFor(Pad::InputControl::VolumeUp);
    require(keys.size() == 2 && hasKey(keys, SDL_SCANCODE_F2) && hasKey(keys, SDL_SCANCODE_F3), "VolumeUp takes a first key and an alternate, case-insensitively");
    useConfig("VolumeUp = KEY:F2\nVolumeUp = KEY:F2\n");
    const auto duplicated = keysFor(Pad::InputControl::VolumeUp);
    require(duplicated.size() == 1 && duplicated[0] == SDL_SCANCODE_F2, "a duplicate VolumeUp line is ignored");
    require(rejects("VolumeUp = MOUSE:Left\n"), "VolumeUp refuses a mouse button");
    require(rejects("VolumeUp = MOUSE:X1\n"), "VolumeUp refuses another mouse button");
    require(rejects("VolumeUp = WHEEL:Up\n"), "VolumeUp refuses the mouse wheel");
    require(rejects("VolumeUp = KEY:NoSuchKey\n"), "VolumeUp refuses an unknown key name");
    require(rejects("VolumeUp =\n"), "VolumeUp refuses an empty source");
    require(rejects("VolumeUp = F2\n"), "VolumeUp refuses a source without a type");
}

void volumeDownAction() {
    useConfig("volumedown = KEY:F2\nVolumeDown = KEY:F3\n");
    const auto keys = keysFor(Pad::InputControl::VolumeDown);
    require(keys.size() == 2 && hasKey(keys, SDL_SCANCODE_F2) && hasKey(keys, SDL_SCANCODE_F3), "VolumeDown takes a first key and an alternate, case-insensitively");
    useConfig("VolumeDown = KEY:F2\nVolumeDown = KEY:F2\n");
    const auto duplicated = keysFor(Pad::InputControl::VolumeDown);
    require(duplicated.size() == 1 && duplicated[0] == SDL_SCANCODE_F2, "a duplicate VolumeDown line is ignored");
    require(rejects("VolumeDown = MOUSE:Left\n"), "VolumeDown refuses a mouse button");
    require(rejects("VolumeDown = MOUSE:X1\n"), "VolumeDown refuses another mouse button");
    require(rejects("VolumeDown = WHEEL:Up\n"), "VolumeDown refuses the mouse wheel");
    require(rejects("VolumeDown = KEY:NoSuchKey\n"), "VolumeDown refuses an unknown key name");
    require(rejects("VolumeDown =\n"), "VolumeDown refuses an empty source");
    require(rejects("VolumeDown = F2\n"), "VolumeDown refuses a source without a type");
}

void toggleMuteAction() {
    useConfig("togglemute = KEY:F2\nToggleMute = KEY:F3\n");
    const auto keys = keysFor(Pad::InputControl::ToggleMute);
    require(keys.size() == 2 && hasKey(keys, SDL_SCANCODE_F2) && hasKey(keys, SDL_SCANCODE_F3), "ToggleMute takes a first key and an alternate, case-insensitively");
    useConfig("ToggleMute = KEY:F2\nToggleMute = KEY:F2\n");
    const auto duplicated = keysFor(Pad::InputControl::ToggleMute);
    require(duplicated.size() == 1 && duplicated[0] == SDL_SCANCODE_F2, "a duplicate ToggleMute line is ignored");
    require(rejects("ToggleMute = MOUSE:Left\n"), "ToggleMute refuses a mouse button");
    require(rejects("ToggleMute = MOUSE:X1\n"), "ToggleMute refuses another mouse button");
    require(rejects("ToggleMute = WHEEL:Up\n"), "ToggleMute refuses the mouse wheel");
    require(rejects("ToggleMute = KEY:NoSuchKey\n"), "ToggleMute refuses an unknown key name");
    require(rejects("ToggleMute =\n"), "ToggleMute refuses an empty source");
    require(rejects("ToggleMute = F2\n"), "ToggleMute refuses a source without a type");
}

void toggleBorderlessAction() {
    useConfig("toggleborderless = KEY:F2\nToggleBorderless = KEY:F3\n");
    const auto keys = keysFor(Pad::InputControl::ToggleBorderless);
    require(keys.size() == 2 && hasKey(keys, SDL_SCANCODE_F2) && hasKey(keys, SDL_SCANCODE_F3), "ToggleBorderless takes a first key and an alternate, case-insensitively");
    useConfig("ToggleBorderless = KEY:F4\nToggleBorderless = KEY:F4\n");
    const auto duplicated = keysFor(Pad::InputControl::ToggleBorderless);
    require(duplicated.size() == 1 && duplicated[0] == SDL_SCANCODE_F4, "a duplicate ToggleBorderless line is ignored");
    require(rejects("ToggleBorderless = MOUSE:Left\n"), "ToggleBorderless refuses a mouse button");
    require(rejects("ToggleBorderless = MOUSE:X1\n"), "ToggleBorderless refuses another mouse button");
    require(rejects("ToggleBorderless = WHEEL:Up\n"), "ToggleBorderless refuses the mouse wheel");
    require(!rejects("ToggleBorderless = PAD:Options+R1\n"), "ToggleBorderless accepts a controller chord");
    require(rejects("ToggleBorderless = KEY:NoSuchKey\n"), "ToggleBorderless refuses an unknown key name");
    require(rejects("ToggleBorderless =\n"), "ToggleBorderless refuses an empty source");
    require(rejects("ToggleBorderless = F2\n"), "ToggleBorderless refuses a source without a type");
}

void toggleBorderlessDefault() {
    useConfig("Cross = KEY:F\n");
    const auto keys = keysFor(Pad::InputControl::ToggleBorderless);
    require(keys.size() == 1 && keys[0] == SDL_SCANCODE_F2, "F2 is the only default ToggleBorderless key");
    useConfig("ToggleBorderless = KEY:F4\n");
    const auto moved = keysFor(Pad::InputControl::ToggleBorderless);
    require(moved.size() == 1 && moved[0] == SDL_SCANCODE_F4, "a ToggleBorderless line replaces the built-in key");
}

void volumeDownDefault() {
    useConfig("Cross = KEY:F\n");
    const auto keys = keysFor(Pad::InputControl::VolumeDown);
    require(keys.size() == 1 && keys[0] == SDL_SCANCODE_F5, "F5 is the only default VolumeDown key");
    useConfig("VolumeDown = KEY:F2\n");
    const auto moved = keysFor(Pad::InputControl::VolumeDown);
    require(moved.size() == 1 && moved[0] == SDL_SCANCODE_F2, "a VolumeDown line replaces the built-in key");
}

void volumeUpDefault() {
    useConfig("Cross = KEY:F\n");
    const auto keys = keysFor(Pad::InputControl::VolumeUp);
    require(keys.size() == 1 && keys[0] == SDL_SCANCODE_F6, "F6 is the only default VolumeUp key");
    useConfig("VolumeUp = KEY:F2\n");
    const auto moved = keysFor(Pad::InputControl::VolumeUp);
    require(moved.size() == 1 && moved[0] == SDL_SCANCODE_F2, "a VolumeUp line replaces the built-in key");
}

void toggleMuteDefault() {
    useConfig("Cross = KEY:F\n");
    const auto keys = keysFor(Pad::InputControl::ToggleMute);
    require(keys.size() == 1 && keys[0] == SDL_SCANCODE_F8, "F8 is the only default ToggleMute key");
    useConfig("ToggleMute = KEY:F2\n");
    const auto moved = keysFor(Pad::InputControl::ToggleMute);
    require(moved.size() == 1 && moved[0] == SDL_SCANCODE_F2, "a ToggleMute line replaces the built-in key");
}

void hostVolumeDefaultsDoNotCollide() {
    useConfig("MouseSensitivity = 1\n");
    std::vector<SDL_Scancode> seen;
    for (const auto& binding : Pad::LoadInputMapping().bindings) {
        if (binding.key == SDL_SCANCODE_UNKNOWN) continue;
        require(!hasKey(seen, binding.key), "no built-in key is bound twice");
        seen.push_back(binding.key);
    }
    for (const auto key : {SDL_SCANCODE_F5, SDL_SCANCODE_F6, SDL_SCANCODE_F8}) require(hasKey(seen, key), "every host volume key is bound by default");
    for (const auto control : {Pad::InputControl::VolumeUp, Pad::InputControl::VolumeDown, Pad::InputControl::ToggleMute}) {
        for (const auto& binding : Pad::LoadInputMapping().bindings) {
            if (binding.control != control) continue;
            require(binding.button == Pad::PadButton::None && binding.mouseButton == Pad::MouseButton::None && binding.wheelDirection == 0, "a host volume binding is a plain keyboard key");
        }
    }
}

void hostVolumeSharedKeysAreKept() {
    useConfig("VolumeUp = KEY:F10\nToggleMute = KEY:Return\n");
    const auto configuration = Pad::LoadInputMapping();
    bool upOnF10 = false;
    bool overlayOnF10 = false;
    bool muteOnReturn = false;
    bool crossOnReturn = false;
    for (const auto& binding : configuration.bindings) {
        upOnF10 = upOnF10 || (binding.control == Pad::InputControl::VolumeUp && binding.key == SDL_SCANCODE_F10);
        overlayOnF10 = overlayOnF10 || (binding.control == Pad::InputControl::TogglePerformanceOverlay && binding.key == SDL_SCANCODE_F10);
        muteOnReturn = muteOnReturn || (binding.control == Pad::InputControl::ToggleMute && binding.key == SDL_SCANCODE_RETURN);
        crossOnReturn = crossOnReturn || (binding.control == Pad::InputControl::Button && binding.button == Pad::PadButton::Cross && binding.key == SDL_SCANCODE_RETURN);
    }
    require(upOnF10 && overlayOnF10, "a key shared with another host action keeps both bindings, as for the existing actions");
    require(muteOnReturn && crossOnReturn, "a key shared with a pad button keeps both bindings, as for the existing actions");
}

void hostVolumeActionNamesAreExact() {
    require(rejects("VolumeMute = KEY:F2\n"), "an unknown volume action name is rejected");
    require(rejects("Volume = KEY:F2\n"), "a bare Volume action is rejected");
    require(rejects("Mute = KEY:F2\n"), "a bare Mute action is rejected");
    require(rejects("VolumeUp2 = KEY:F2\n"), "a suffixed volume action name is rejected");
    useConfig("  VOLUMEUP\t=\tKEY:F2 # louder\nvolumedown=KEY:F3;quieter\n");
    require(!keysFor(Pad::InputControl::VolumeUp).empty() && !keysFor(Pad::InputControl::VolumeDown).empty(), "names ignore case, spacing and trailing comments");
}

void mouseLookDefault() {
    useConfig("Cross = KEY:F\n");
    const auto settings = Pad::LoadInputMapping().settings;
    require(settings.mouseVerticalScale == 1.0 && settings.mouseCurve == 1.0 && settings.mouseMaxSpeed == 1.0, "mouse look scales default to 1");
    require(settings.mouseDeadzoneOffset == 0.2 && settings.mouseSmoothingMs == 10.0 && settings.mouseDecayMs == 30.0, "mouse look timing and offset defaults");
    require(settings.mouseControlsRightStick, "mouse look targets the right stick by default");
}

void mouseLookParse() {
    useConfig("MouseCurve=0.7 ; softer start\nmousedeadzoneoffset = 0.15\nMouseMaxSpeed = 1.5\nMouseSmoothingMs = 0\nMouseDecayMs = 50\nMouseVerticalScale = 0.5\nMouseStickTarget = Left\n");
    const auto settings = Pad::LoadInputMapping().settings;
    require(settings.mouseCurve == 0.7, "mouse curve is read");
    require(settings.mouseDeadzoneOffset == 0.15, "mouse deadzone offset is read case-insensitively");
    require(settings.mouseMaxSpeed == 1.5, "mouse max speed is read");
    require(settings.mouseSmoothingMs == 0.0, "a 0 smoothing is accepted");
    require(settings.mouseDecayMs == 50.0, "mouse decay is read");
    require(settings.mouseVerticalScale == 0.5, "mouse vertical scale is read");
    require(!settings.mouseControlsRightStick, "mouse stick target is read");
    useConfig("mousesticktarget = RIGHT\n");
    require(Pad::LoadInputMapping().settings.mouseControlsRightStick, "mouse stick target is read case-insensitively");
}

void mouseLookReject() {
    require(rejects("MouseCurve = 0.1\n"), "a mouse curve below 0.2 is rejected");
    require(rejects("MouseCurve = steep\n"), "a non-numeric mouse curve is rejected");
    require(rejects("MouseDeadzoneOffset = 0.95\n"), "a deadzone offset above 0.9 is rejected");
    require(rejects("MouseDecayMs =\n"), "an empty decay is rejected");
    require(rejects("MouseDecayMs = 0\n"), "a zero decay is rejected");
    require(rejects("MouseSmoothingMs = 501\n"), "a smoothing above 500 is rejected");
    require(rejects("MouseMaxSpeed = nan\n"), "a non-finite max speed is rejected");
    require(rejects("MouseVerticalScale = 11\n"), "a vertical scale above 10 is rejected");
    require(rejects("MouseDecayMs = 20\nmousedecayms = 30\n"), "a mouse setting given twice is rejected");
    require(rejects("MouseStickTarget = Center\n"), "an invalid stick target is rejected");
    require(rejects("MouseStickTarget =\n"), "an empty mouse stick target is rejected");
    require(rejects("MouseStickTarget = Left\nMouseStickTarget = Right\n"), "a mouse stick target given twice is rejected");
}

void toggleActionsParse() {
    useConfig("ToggleActions = R2, L1 ; sticky\nR2 = KEY:Z\n");
    const auto configuration = Pad::LoadInputMapping();
    const auto expected = static_cast<std::uint32_t>(Pad::PadButton::R2) | static_cast<std::uint32_t>(Pad::PadButton::L1);
    require(configuration.toggleButtons == expected, "ToggleActions lists the pad buttons it names");
    useConfig("toggleactions = square\n");
    require(Pad::LoadInputMapping().toggleButtons == static_cast<std::uint32_t>(Pad::PadButton::Square), "ToggleActions is read case-insensitively");
    useConfig("Cross = KEY:F\n");
    require(Pad::LoadInputMapping().toggleButtons == 0, "no ToggleActions line leaves every action held");
}

void toggleActionsReject() {
    require(rejects("ToggleActions = LeftStickUp\n"), "ToggleActions refuses a stick direction");
    require(rejects("ToggleActions = ToggleMouse\n"), "ToggleActions refuses an emulator action");
    require(rejects("ToggleActions = Fly\n"), "ToggleActions refuses an unknown action");
    require(rejects("ToggleActions =\n"), "an empty ToggleActions is rejected");
    require(rejects("ToggleActions = R2,,L1\n"), "an empty entry in ToggleActions is rejected");
    require(rejects("ToggleActions = R2\nToggleActions = L1\n"), "ToggleActions given twice is rejected");
}

bool hasBinding(const Pad::InputConfiguration& configuration, SDL_Scancode key, Pad::PadButton button, Pad::InputMode mode) {
    return std::any_of(configuration.bindings.begin(), configuration.bindings.end(), [&](const Pad::InputBinding& binding) {
        return binding.key == key && binding.button == button && binding.mode == mode;
    });
}

void turboParse() {
    useConfig("Cross = TURBO KEY:F\nCircle = turbo MOUSE:Right\n");
    const auto configuration = Pad::LoadInputMapping();
    require(hasBinding(configuration, SDL_SCANCODE_F, Pad::PadButton::Cross, Pad::InputMode::Turbo), "a TURBO key binds the pad button in turbo mode");
    require(std::any_of(configuration.bindings.begin(), configuration.bindings.end(), [](const Pad::InputBinding& binding) {
        return binding.mouseButton == Pad::MouseButton::Right && binding.button == Pad::PadButton::Circle && binding.mode == Pad::InputMode::Turbo;
    }), "the TURBO keyword is read case-insensitively for a mouse button");
    useConfig("Cross = KEY:F\nCross = TURBO KEY:F\n");
    const auto both = Pad::LoadInputMapping();
    require(std::count_if(both.bindings.begin(), both.bindings.end(), [](const Pad::InputBinding& binding) {
        return binding.key == SDL_SCANCODE_F && binding.button == Pad::PadButton::Cross;
    }) == 2, "a held and a turbo binding of the same key are separate bindings");
    useConfig("TurboRateHz = 4\n");
    require(Pad::LoadInputMapping().settings.turboRateHz == 4, "TurboRateHz sets the turbo rate");
    useConfig("Cross = KEY:F\n");
    require(Pad::LoadInputMapping().settings.turboRateHz == 10, "the turbo rate defaults to 10 Hz");
}

void turboReject() {
    require(rejects("Shake = TURBO KEY:X\n"), "TURBO refuses an action that is not a pad button");
    require(rejects("ToggleMouse = TURBO MOUSE:Middle\n"), "TURBO refuses an emulator action");
    require(rejects("Cross = TURBO WHEEL:Up\n"), "TURBO refuses the mouse wheel");
    require(rejects("Cross = TURBO PAD:Triangle+Circle\n"), "TURBO refuses a PAD source");
    require(rejects("Cross = TURBO\n"), "TURBO without a source is rejected");
    require(rejects("Cross = TOGGLE KEY:F\n"), "TOGGLE is no longer a source mode, use ToggleActions");
    require(rejects("TurboRateHz = 31\n"), "a turbo rate above 30 is rejected");
    require(rejects("TurboRateHz = 0\n"), "a zero turbo rate is rejected");
    require(rejects("TurboRateHz = 2.5\n"), "a fractional turbo rate is rejected");
    require(rejects("TurboRateHz = 4\nturboratehz = 5\n"), "a turbo rate given twice is rejected");
}

void nonAsciiPaths() {
    const std::u8string name = u8"anyps5-input-\u00fc-\u65e5\u672c-" + std::u8string(root.filename().u8string());
    const auto directory = root / std::filesystem::path(name);
    std::filesystem::create_directories(directory);
    const auto file = directory / "anyps5-input.ini";
    {
        std::ofstream stream(file, std::ios::binary | std::ios::trunc);
        stream << "MouseSensitivity = 3\n";
        require(stream.good(), "write the input mapping in a non-ASCII directory");
    }
    setConfigPath(file);
    require(Pad::LoadInputMapping().settings.mouseSensitivity == 3.0, "ANYPS5_INPUT_CONFIG may name a path with non-ASCII characters");
    {
        std::ofstream stream(file, std::ios::binary | std::ios::trunc);
        stream << "MouseSensitivity = fast\n";
    }
    std::string message;
    try {
        Pad::LoadInputMapping();
    } catch (const std::runtime_error& error) {
        message = error.what();
    }
    const auto utf8Name = std::string(reinterpret_cast<const char*>(name.data()), name.size());
    require(message.find(utf8Name) != std::string::npos, "an error names the path in UTF-8");
    setConfigPath(directory / "missing.ini");
    message.clear();
    try {
        Pad::LoadInputMapping();
    } catch (const std::runtime_error& error) {
        message = error.what();
    }
    require(message.find(utf8Name) != std::string::npos, "a missing file names the path in UTF-8");
}

std::size_t stickModifierBindings(const Pad::InputConfiguration& configuration) {
    std::size_t count = 0;
    for (const auto& binding : configuration.bindings) count += binding.control == Pad::InputControl::StickModifier ? 1 : 0;
    return count;
}

void stickModifier() {
    useConfig("Cross = KEY:F\n");
    auto configuration = Pad::LoadInputMapping();
    require(stickModifierBindings(configuration) == 0, "no key is a stick modifier by default");
    require(configuration.settings.stickModifierScale == 0.5, "the stick modifier scale defaults to 0.5");
    useConfig("StickModifier = KEY:Z\nstickmodifier = MOUSE:X2\nStickModifierScale = 0.35\n");
    configuration = Pad::LoadInputMapping();
    require(stickModifierBindings(configuration) == 2, "StickModifier takes a key and a mouse button");
    require(configuration.settings.stickModifierScale == 0.35, "the stick modifier scale is read");
    require(rejects("StickModifier = WHEEL:Up\n"), "a wheel direction cannot be a stick modifier");
    require(rejects("StickModifierScale = 0.04\n"), "a stick modifier scale below 0.05 is rejected");
    require(rejects("StickModifierScale = 1.5\n"), "a stick modifier scale above 1 is rejected");
    require(rejects("StickModifierScale = half\n"), "a non-numeric stick modifier scale is rejected");
    require(rejects("StickModifierScale = 0.5\nStickModifierScale = 0.6\n"), "a stick modifier scale given twice is rejected");
}

void wheelTilt() {
    const auto tiltBindings = [](const Pad::InputConfiguration& configuration, Pad::PadButton button, int tilt) {
        return std::count_if(configuration.bindings.begin(), configuration.bindings.end(), [button, tilt](const Pad::InputBinding& binding) {
            return binding.control == Pad::InputControl::Button && binding.button == button && binding.wheelTilt == tilt && binding.wheelDirection == 0 &&
                binding.key == SDL_SCANCODE_UNKNOWN && binding.mouseButton == Pad::MouseButton::None;
        });
    };
    useConfig("Cross = KEY:F\n");
    auto configuration = Pad::LoadInputMapping();
    require(std::none_of(configuration.bindings.begin(), configuration.bindings.end(), [](const Pad::InputBinding& binding) { return binding.wheelTilt != 0; }), "no action tilts the wheel by default");
    useConfig("Left = WHEEL:Left\nRight = WHEEL:right\nRight = WHEEL:RIGHT\nCross = WHEEL:Left\n");
    configuration = Pad::LoadInputMapping();
    require(tiltBindings(configuration, Pad::PadButton::Left, -1) == 1, "WHEEL:Left tilts the wheel left");
    require(tiltBindings(configuration, Pad::PadButton::Right, 1) == 1, "WHEEL:Right tilts the wheel right once despite a repeated line");
    require(tiltBindings(configuration, Pad::PadButton::Cross, -1) == 1, "a wheel tilt maps to any pad button");
    require(rejects("LeftStickLeft = WHEEL:Left\n"), "a wheel tilt cannot move a stick");
    require(rejects("Up = WHEEL:Sideways\n"), "an unknown wheel direction is rejected");
}

void keyboardRamp() {
    useConfig("Cross = KEY:F\n");
    require(Pad::LoadInputMapping().settings.keyboardRampMs == 0.0, "the keyboard ramp defaults to 0");
    useConfig("KeyboardRampMs = 120\n");
    require(Pad::LoadInputMapping().settings.keyboardRampMs == 120.0, "the keyboard ramp is read");
    useConfig("keyboardrampms = 0\n");
    require(Pad::LoadInputMapping().settings.keyboardRampMs == 0.0, "a ramp of 0 is accepted");
    require(rejects("KeyboardRampMs = -1\n"), "a negative keyboard ramp is rejected");
    require(rejects("KeyboardRampMs = 2001\n"), "a keyboard ramp above 2000 is rejected");
    require(rejects("KeyboardRampMs = slow\n"), "a non-numeric keyboard ramp is rejected");
    require(rejects("KeyboardRampMs = 50\nKeyboardRampMs = 60\n"), "a keyboard ramp given twice is rejected");
}

void triggerRamp() {
    useConfig("Cross = KEY:F\n");
    require(Pad::LoadInputMapping().settings.triggerRampMs == 0.0, "the trigger ramp defaults to 0");
    useConfig("TriggerRampMs = 80\n");
    require(Pad::LoadInputMapping().settings.triggerRampMs == 80.0, "the trigger ramp is read");
    require(rejects("TriggerRampMs = -5\n"), "a negative trigger ramp is rejected");
    require(rejects("TriggerRampMs = 2500\n"), "a trigger ramp above 2000 is rejected");
    require(rejects("TriggerRampMs = 10\ntriggerrampms = 20\n"), "a trigger ramp given twice is rejected");
}

void writeProfile(const std::string& titleId, const std::string& text) {
    std::ofstream file(root / Pad::InputProfileName(titleId), std::ios::binary | std::ios::trunc);
    file << text;
    require(file.good(), "write the input profile");
}

bool crossOnKey(const Pad::InputConfiguration& configuration, SDL_Scancode key) {
    std::size_t crossBindings = 0;
    bool onKey = false;
    for (const auto& binding : configuration.bindings) {
        if (binding.control != Pad::InputControl::Button || binding.button != Pad::PadButton::Cross || binding.key == SDL_SCANCODE_UNKNOWN) continue;
        ++crossBindings;
        onKey = onKey || binding.key == key;
    }
    return crossBindings == 1 && onKey;
}

void profileNames() {
    require(Pad::InputProfileName("PPSA00001") == "anyps5-input.PPSA00001.ini", "a title ID names its profile");
    require(Pad::InputProfileName("CUSA_01-x") == "anyps5-input.CUSA_01-x.ini", "underscores and dashes are allowed");
    require(Pad::InputProfileName("").empty(), "an empty title ID has no profile");
    require(Pad::InputProfileName("../PPSA00001").empty(), "a title ID with a path separator has no profile");
    require(Pad::InputProfileName("PPSA00001.ini").empty(), "a title ID with a dot has no profile");
    require(Pad::InputProfileName(std::string(Pad::MaxTitleIdLength + 1, 'A')).empty(), "a title ID over the length limit has no profile");
}

void profileOverridesShared() {
    useConfig("MouseSensitivity = 2\nCross = KEY:F\n");
    writeProfile("PPSA00001", "MouseSensitivity = 4\nMouseCurve = 2\nCross = KEY:G\n");
    const auto profiled = Pad::LoadInputMapping("PPSA00001");
    require(profiled.settings.mouseSensitivity == 4.0 && profiled.settings.mouseCurve == 2.0, "a profile overrides and adds settings");
    require(crossOnKey(profiled, SDL_SCANCODE_G), "a profile replaces the bindings of an action it lists");
    const auto other = Pad::LoadInputMapping("PPSA00002");
    require(other.settings.mouseSensitivity == 2.0 && other.settings.mouseCurve == 1.0 && crossOnKey(other, SDL_SCANCODE_F), "another title keeps the shared file");
    const auto none = Pad::LoadInputMapping();
    require(none.settings.mouseSensitivity == 2.0 && crossOnKey(none, SDL_SCANCODE_F), "no title ID keeps the shared file");
    writeProfile("PPSA00001", "MouseCurve = 3\n");
    const auto partial = Pad::LoadInputMapping("PPSA00001");
    require(partial.settings.mouseSensitivity == 2.0 && partial.settings.mouseCurve == 3.0 && crossOnKey(partial, SDL_SCANCODE_F), "a profile keeps what it does not list");
    writeProfile("PPSA00001", "MouseSensitivity = 4\n");
    require(Pad::LoadInputMapping("PPSA00001").settings.mouseSensitivity == 4.0, "a profile may set a setting the shared file also sets");
    writeProfile("PPSA00001", "MouseCurve = 9\n");
    std::string message;
    try {
        Pad::LoadInputMapping("PPSA00001");
    } catch (const std::runtime_error& error) {
        message = error.what();
    }
    require(message.find("anyps5-input.PPSA00001.ini:1") != std::string::npos, "an invalid profile names its file and line");
    require(Pad::LoadInputMapping("PPSA00002").settings.mouseCurve == 1.0, "an invalid profile does not affect other titles");
    std::filesystem::remove(root / Pad::InputProfileName("PPSA00001"));
}

std::size_t toggleMouseBindings(const Pad::InputConfiguration& configuration, SDL_Scancode key, Pad::MouseButton button) {
    std::size_t count = 0;
    for (const auto& binding : configuration.bindings) {
        if (binding.control == Pad::InputControl::ToggleMouse && binding.key == key && binding.mouseButton == button) ++count;
    }
    return count;
}

void toggleMouseDefaults() {
    useConfig("Cross = KEY:F\n");
    auto configuration = Pad::LoadInputMapping();
    require(toggleMouseBindings(configuration, SDL_SCANCODE_F7, Pad::MouseButton::None) == 1, "F7 toggles the mouse by default");
    require(toggleMouseBindings(configuration, SDL_SCANCODE_UNKNOWN, Pad::MouseButton::Middle) == 1, "the middle button toggles the mouse by default");
    useConfig("ToggleMouse = MOUSE:Right\n");
    configuration = Pad::LoadInputMapping();
    require(toggleMouseBindings(configuration, SDL_SCANCODE_F7, Pad::MouseButton::None) == 0, "a ToggleMouse line replaces F7");
    require(toggleMouseBindings(configuration, SDL_SCANCODE_UNKNOWN, Pad::MouseButton::Right) == 1, "a ToggleMouse line adds its own binding");
}

void deadzoneOffMatchesRawSticks() {
    for (const std::int16_t axis : {std::int16_t{-32768}, std::int16_t{-20000}, std::int16_t{-1}, std::int16_t{0}, std::int16_t{1}, std::int16_t{1234}, std::int16_t{32767}}) {
        const auto stick = Pad::StickWithDeadzone(axis, axis, 0);
        require(stick[0] == plainStickByte(axis) && stick[1] == plainStickByte(axis), "a 0 deadzone keeps the raw mapping");
    }
}

void deadzoneShapesSticks() {
    require(Pad::StickWithDeadzone(3000, -3000, 15) == std::array<std::uint8_t, 2>{128, 128}, "a small deflection inside the deadzone is centered");
    require(Pad::StickWithDeadzone(32767, 0, 15) == std::array<std::uint8_t, 2>{255, 128}, "a full deflection still reaches the edge");
    require(Pad::StickWithDeadzone(-32768, 0, 15) == std::array<std::uint8_t, 2>{0, 128}, "a full negative deflection still reaches the edge");
    require(Pad::StickWithDeadzone(32767, 32767, 15) == std::array<std::uint8_t, 2>{255, 255}, "a full diagonal still reaches the corner");
    const auto justOutside = Pad::StickWithDeadzone(5100, 0, 15);
    require(justOutside[0] >= 128 && justOutside[0] <= 130 && justOutside[1] == 128, "the output starts at the center just outside the deadzone");
    const auto half = Pad::StickWithDeadzone(16384, 0, 20);
    require(half[0] > 128 && half[0] < plainStickByte(16384), "a deflection outside the deadzone is rescaled");
    bool rejected = false;
    try {
        Pad::StickWithDeadzone(0, 0, 91);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "an out-of-range deadzone is rejected");
}

void saturationShapesControllerSticks() {
    useConfig("leftsticksaturation = 80.5\nRightStickSaturation = 90\n");
    const auto settings = Pad::LoadInputMapping().settings;
    require(settings.leftStickSaturationPercent == 80.5 && settings.rightStickSaturationPercent == 90.0,
            "left and right controller saturation are parsed independently");
    require(rejects("LeftStickSaturation = 49.9\n"), "saturation below 50 is rejected");
    require(rejects("RightStickSaturation = 100.1\n"), "saturation above 100 is rejected");
    require(rejects("RightStickSaturation = nan\n"), "non-finite saturation is rejected");
    require(Pad::StickWithDeadzone(3000, -3000, 20, settings.leftStickSaturationPercent) == std::array<std::uint8_t, 2>{128, 128},
            "saturation preserves the neutral deadzone");
    require(Pad::StickWithDeadzone(28000, 0, 20, settings.leftStickSaturationPercent) == std::array<std::uint8_t, 2>{255, 128},
            "a worn stick reaches full positive deflection sooner");
    require(Pad::StickWithDeadzone(-30000, 0, 0, settings.rightStickSaturationPercent) == std::array<std::uint8_t, 2>{0, 128},
            "saturation works with negative travel and without an inner deadzone");
    const auto fullRange = Pad::StickWithDeadzone(16000, 8000, 15);
    const auto limitedRange = Pad::StickWithDeadzone(16000, 8000, 15, settings.leftStickSaturationPercent);
    require(limitedRange[0] > fullRange[0] && limitedRange[1] > fullRange[1] && limitedRange[0] < 255,
            "saturation smoothly increases diagonal deflection before clipping");
}

void snapshotSwap() {
    Pad::InputConfiguration first;
    first.settings.mouseSensitivity = 2.0;
    Pad::InputMappingStore store(first);
    const auto before = store.Snapshot();
    const auto generation = store.Generation();
    Pad::InputConfiguration second;
    second.settings.mouseSensitivity = 3.0;
    store.Publish(second);
    require(before->settings.mouseSensitivity == 2.0, "a snapshot taken before a publish keeps its values");
    require(store.Snapshot()->settings.mouseSensitivity == 3.0, "a publish replaces the snapshot");
    require(store.Snapshot() != before, "readers get a new snapshot pointer after a publish");
    require(store.Generation() == generation + 1, "a publish advances the generation");
    require(store.Snapshot()->bindings.size() == 0 && store.Snapshot()->settings.mouseSensitivity == 3.0, "the published configuration is stored whole");
}

bool applyText(Pad::InputConfiguration& configuration, const std::string& text, std::string& message) {
    std::istringstream stream(text);
    try {
        Pad::ApplyInputMapping(configuration, stream, "test.ini");
    } catch (const std::runtime_error& error) {
        message = error.what();
        return false;
    }
    return true;
}

Pad::InputConfiguration defaultConfiguration() {
    return Pad::InputConfiguration{{Pad::InputMapping.begin(), Pad::InputMapping.end()}, {}};
}

bool sameBinding(const Pad::InputBinding& left, const Pad::InputBinding& right) {
    return left.key == right.key && left.mouseButton == right.mouseButton && left.control == right.control && left.button == right.button && left.wheelDirection == right.wheelDirection;
}

bool sameConfiguration(const Pad::InputConfiguration& left, const Pad::InputConfiguration& right) {
    if (left.controllerButtons != right.controllerButtons || left.controllerAxes != right.controllerAxes || left.controllerSlots != right.controllerSlots) return false;
    if (left.bindings.size() != right.bindings.size()) return false;
    for (std::size_t index = 0; index < left.bindings.size(); ++index) {
        if (!sameBinding(left.bindings[index], right.bindings[index])) return false;
    }
    const auto& a = left.settings;
    const auto& b = right.settings;
    return a.leftStickDeadzonePercent == b.leftStickDeadzonePercent && a.rightStickDeadzonePercent == b.rightStickDeadzonePercent && a.mouseSensitivity == b.mouseSensitivity && a.mouseVerticalScale == b.mouseVerticalScale && a.mouseCurve == b.mouseCurve && a.mouseDeadzoneOffset == b.mouseDeadzoneOffset && a.mouseMaxSpeed == b.mouseMaxSpeed && a.mouseSmoothingMs == b.mouseSmoothingMs && a.mouseDecayMs == b.mouseDecayMs && a.stickModifierScale == b.stickModifierScale && a.keyboardRampMs == b.keyboardRampMs && a.triggerRampMs == b.triggerRampMs && a.mouseControlsRightStick == b.mouseControlsRightStick;
}

void parserValidText() {
    auto configuration = defaultConfiguration();
    std::string message;
    require(applyText(configuration, "Cross = KEY:F\nMouseSensitivity = 2\n", message), "a valid text is accepted");
    require(crossOnKey(configuration, SDL_SCANCODE_F) && configuration.settings.mouseSensitivity == 2.0, "a valid text is applied");
    require(applyText(configuration, "", message) && crossOnKey(configuration, SDL_SCANCODE_F), "an empty text keeps the configuration");
}

void parserInvalidText() {
    const std::array<std::string, 4> bad{"Cross KEY:F\n", "NoSuchAction = KEY:F\n", "Cross = KEY:NoSuchKey\n", "MouseSensitivity = fast\n"};
    for (const auto& text : bad) {
        auto configuration = defaultConfiguration();
        std::string message;
        require(!applyText(configuration, text, message), "an invalid text is rejected");
        require(message.find("test.ini:1") != std::string::npos, "an invalid line names the source and the line");
    }
    auto configuration = defaultConfiguration();
    std::string message;
    require(!applyText(configuration, "Cross = KEY:F\nMouseCurve = 9\n", message), "an invalid second line is rejected");
    require(message.find("test.ini:2") != std::string::npos, "the second line is named");
}

void parserPartialText() {
    auto configuration = defaultConfiguration();
    std::string message;
    require(!applyText(configuration, "Cross = KEY:F\nCircle = KEY:", message), "a text cut inside a source is rejected");
    require(message.find("test.ini:2") != std::string::npos, "the cut line is named");
    require(!applyText(configuration, "Cross = KEY:F\nCircle", message), "a text cut before the equals sign is rejected");
    require(message.find("test.ini:2") != std::string::npos, "a line without a separator is named");
    auto copy = defaultConfiguration();
    require(!applyText(copy, "MouseSensitivity = 4\nCross = KEY:", message), "a truncated text is rejected");
    require(copy.settings.mouseSensitivity == 4.0, "a failed text leaves the lines before the error applied, so callers parse into a copy and swap only on success");
}

void reloadInputMappingAction() {
    useConfig("Cross = KEY:F\n");
    const auto keys = keysFor(Pad::InputControl::ReloadInputMapping);
    require(keys.size() == 1 && keys[0] == SDL_SCANCODE_F1, "F1 is the only default ReloadInputMapping key");
    useConfig("ReloadInputMapping = KEY:F3\nreloadinputmapping = key:f2\n");
    const auto moved = keysFor(Pad::InputControl::ReloadInputMapping);
    require(moved.size() == 2 && hasKey(moved, SDL_SCANCODE_F3) && hasKey(moved, SDL_SCANCODE_F2) && !hasKey(moved, SDL_SCANCODE_F1), "a ReloadInputMapping line replaces F1 and keeps alternates");
    require(rejects("ReloadInputMapping = MOUSE:Left\n"), "ReloadInputMapping refuses a mouse button");
    require(rejects("ReloadInputMapping = WHEEL:Up\n"), "ReloadInputMapping refuses the mouse wheel");
}

void renamedKeys() {
    const auto check = [](SDL_Scancode key, const char* name, const char* platformName) {
        const auto* previous = SDL_GetScancodeName(key);
        SDL_SetScancodeName(key, platformName);
        useConfig(std::string("Cross = KEY:") + name + "\n");
        auto configuration = defaultConfiguration();
        std::string error;
        const bool loaded = Pad::TryLoadInputMapping("", configuration, error);
        const bool mapped = loaded && crossOnKey(configuration, key);
        useConfig(std::string("Cross = KEY:") + platformName + "\n");
        const bool alias = Pad::TryLoadInputMapping("", configuration, error) && crossOnKey(configuration, key);
        SDL_SetScancodeName(key, previous);
        require(mapped, "a key exported by the input mapper must reload after SDL renames it");
        require(alias, "the current SDL key name must still load");
    };
    check(SDL_SCANCODE_LALT, "Left Alt", "Left Option");
    check(SDL_SCANCODE_RALT, "right alt", "Right Option");
    check(SDL_SCANCODE_LGUI, "Left GUI", "Left Command");
    check(SDL_SCANCODE_RGUI, "Right GUI", "Right Command");
    check(SDL_SCANCODE_LGUI, "left gui", "Left Windows");
    check(SDL_SCANCODE_RGUI, "Right GUI", "Right Windows");
    check(SDL_SCANCODE_APPLICATION, "Application", "Menu");
}

void reloadErrorNamesLine() {
    useConfig("Cross = KEY:F\nMouseCurve = 9\n");
    auto configuration = defaultConfiguration();
    const auto before = configuration;
    std::string error;
    require(!Pad::TryLoadInputMapping("", configuration, error), "a reload of an invalid file fails");
    require(error.find("anyps5-input.ini:2") != std::string::npos && error.find("mouse curve") != std::string::npos, "a reload error names the file, the line and the reason");
    require(sameConfiguration(configuration, before), "a failed reload does not touch the target configuration");
    useConfig("Cross = KEY:F\n");
    require(Pad::TryLoadInputMapping("", configuration, error) && crossOnKey(configuration, SDL_SCANCODE_F), "a valid file reloads");
}

std::uint32_t padChordOf(const Pad::InputConfiguration& configuration, Pad::InputControl control) {
    for (const auto& binding : configuration.bindings) {
        if (binding.control == control && binding.padButtons != 0) return binding.padButtons;
    }
    return 0;
}

void padChordParse() {
    useConfig("ToggleFullscreen = PAD:Options+R1\nScreenshot = pad:l1\n");
    const auto configuration = Pad::LoadInputMapping();
    const auto fullscreen = static_cast<std::uint32_t>(Pad::PadButton::Options) | static_cast<std::uint32_t>(Pad::PadButton::R1);
    require(padChordOf(configuration, Pad::InputControl::ToggleFullscreen) == fullscreen, "a pad chord is a mask of its buttons");
    require(padChordOf(configuration, Pad::InputControl::Screenshot) == static_cast<std::uint32_t>(Pad::PadButton::L1), "a single pad button is a chord");
    require(keysFor(Pad::InputControl::ToggleFullscreen).size() == 0, "a pad chord does not bind a key");
    useConfig("ReloadInputMapping = PAD:L1\n");
    require(padChordOf(Pad::LoadInputMapping(), Pad::InputControl::ReloadInputMapping) == static_cast<std::uint32_t>(Pad::PadButton::L1), "ReloadInputMapping takes a pad chord");
    require(rejects("Cross = PAD:L1\n"), "a pad chord cannot trigger a pad button");
    require(rejects("ToggleMouse = PAD:L1\n"), "a pad chord cannot trigger ToggleMouse");
    require(rejects("ToggleFullscreen = PAD:Options+\n"), "a pad chord with an empty button is rejected");
    require(rejects("ToggleFullscreen = PAD:+R1\n"), "a pad chord with a leading plus is rejected");
    require(rejects("ToggleFullscreen = PAD:Nope\n"), "a pad chord with an unknown button is rejected");
    require(rejects("ToggleFullscreen = PAD:\n"), "an empty pad chord is rejected");
}

void controllerButtonOverrides() {
    auto configuration = defaultConfiguration();
    const auto originalBindings = configuration.bindings.size();
    const auto& buttons = configuration.controllerButtons;
    std::string message;
    require(!buttons[SDL_CONTROLLER_BUTTON_A], "a missing override keeps the controller default");
    require(applyText(configuration, "sdlbutton: A = circle\nSDLButton:b = None\nSDLButton:paddle1 = R2\n", message), "SDL buttons accept PlayStation button names or None");
    require(buttons[SDL_CONTROLLER_BUTTON_A] == Pad::PadButton::Circle, "the SDL name and destination are case-insensitive");
    require(buttons[SDL_CONTROLLER_BUTTON_B] == Pad::PadButton::None, "None disables an SDL button");
    require(buttons[SDL_CONTROLLER_BUTTON_PADDLE1] == Pad::PadButton::R2, "extra SDL buttons can be assigned");
    require(configuration.bindings.size() == originalBindings, "controller overrides keep keyboard and mouse bindings");
    require(applyText(configuration, "SDLButton:a = Cross\n", message), "a title profile can replace an SDL button override");
    require(buttons[SDL_CONTROLLER_BUTTON_A] == Pad::PadButton::Cross && buttons[SDL_CONTROLLER_BUTTON_B] == Pad::PadButton::None, "a profile keeps other overrides");
    require(rejects("SDLButton:a = Cross\nSDLButton:A = Circle\n"), "duplicate SDL buttons in one file are rejected");
    require(rejects("SDLButton:leftx = Cross\n"), "controller axes are not SDL buttons");
    require(rejects("SDLButton:a = ToggleFullscreen\n"), "controller remaps must target a guest button");
    require(rejects("SDLButton:a = Cross+Circle\n"), "an SDL button remaps to one destination");
}

void controllerAxisOverrides() {
    auto configuration = defaultConfiguration();
    const auto originalBindings = configuration.bindings.size();
    const auto& axes = configuration.controllerAxes;
    std::string message;
    require(!axes[SDL_CONTROLLER_AXIS_LEFTX], "a missing override keeps the axis default");
    require(applyText(configuration, "sdlaxis: LeftX = rightstickx\nSDLAxis:righty = -RightStickY\nSDLAxis:rightx = None\nSDLAxis:lefttrigger = R2\nSDLAxis:righttrigger = Cross\n", message), "SDL axes accept stick axes, buttons for triggers, or None");
    require(axes[SDL_CONTROLLER_AXIS_LEFTX] == Pad::ControllerAxisTarget{.stick = Pad::StickAxis::RightX}, "the SDL axis name and destination are case-insensitive");
    require(axes[SDL_CONTROLLER_AXIS_RIGHTY] == Pad::ControllerAxisTarget{.stick = Pad::StickAxis::RightY, .inverted = true}, "a leading minus inverts a stick axis");
    require(axes[SDL_CONTROLLER_AXIS_RIGHTX] == Pad::ControllerAxisTarget{}, "None disables an axis");
    require(axes[SDL_CONTROLLER_AXIS_TRIGGERLEFT] == Pad::ControllerAxisTarget{.button = Pad::PadButton::R2}, "a trigger can drive the other trigger");
    require(axes[SDL_CONTROLLER_AXIS_TRIGGERRIGHT] == Pad::ControllerAxisTarget{.button = Pad::PadButton::Cross}, "a trigger can press a button");
    require(!axes[SDL_CONTROLLER_AXIS_LEFTY], "an omitted axis is left alone");
    require(configuration.bindings.size() == originalBindings, "axis overrides keep keyboard and mouse bindings");
    require(applyText(configuration, "SDLAxis:leftx = LeftStickX\n", message), "a title profile can replace an axis override");
    require(axes[SDL_CONTROLLER_AXIS_LEFTX] == Pad::ControllerAxisTarget{.stick = Pad::StickAxis::LeftX} && axes[SDL_CONTROLLER_AXIS_RIGHTX] == Pad::ControllerAxisTarget{}, "a profile keeps other axis overrides");
    require(rejects("SDLAxis:leftx = LeftStickX\nSDLAxis:LEFTX = None\n"), "duplicate SDL axes in one file are rejected");
    require(rejects("SDLAxis:a = LeftStickX\n"), "controller buttons are not SDL axes");
    require(rejects("SDLAxis:-leftx = LeftStickX\n"), "an SDL axis name takes no minus");
    require(rejects("SDLAxis:+leftx = LeftStickX\n"), "an SDL axis name takes no plus");
    require(rejects("SDLAxis: = None\n"), "an empty SDL axis name is rejected");
    require(rejects("SDLAxis:leftx =\n"), "an empty axis destination is rejected");
    require(rejects("SDLAxis:leftx = --LeftStickX\n"), "a stick axis is inverted once");
    require(rejects("SDLAxis:leftx = -None\n"), "None cannot be inverted");
    require(rejects("SDLAxis:leftx = Cross\n"), "a stick axis cannot press a button");
    require(rejects("SDLAxis:lefttrigger = LeftStickX\n"), "a trigger cannot drive a stick axis");
    require(rejects("SDLAxis:lefttrigger = -L2\n"), "a trigger cannot be inverted");
}

void controllerSlotOverrides() {
    auto configuration = defaultConfiguration();
    std::string message;
    require(applyText(configuration,
        "SDLButton:a = Circle\nSDLButton:P1:a = None\nSDLButton:p2:a = Square\n"
        "SDLAxis:righty = RightStickY\nSDLAxis:P2:righty = -RightStickY\nSDLAxis:P4:righty = None\n",
        message), "controller slots accept independent axis and button overrides");
    require(configuration.ControllerButton(0, SDL_CONTROLLER_BUTTON_A) == Pad::PadButton::None, "P1 disables the shared button");
    require(configuration.ControllerButton(1, SDL_CONTROLLER_BUTTON_A) == Pad::PadButton::Square, "P2 gets its own button");
    require(configuration.ControllerButton(2, SDL_CONTROLLER_BUTTON_A) == Pad::PadButton::Circle, "P3 inherits the shared button");
    require(!configuration.ControllerButton(3, SDL_CONTROLLER_BUTTON_B), "an unmapped button retains the runtime default");
    require(configuration.ControllerAxis(0, SDL_CONTROLLER_AXIS_RIGHTY) == Pad::ControllerAxisTarget{.stick = Pad::StickAxis::RightY},
            "P1 inherits the shared axis");
    require(configuration.ControllerAxis(1, SDL_CONTROLLER_AXIS_RIGHTY) == Pad::ControllerAxisTarget{.stick = Pad::StickAxis::RightY, .inverted = true},
            "P2 gets the inverted axis");
    require(configuration.ControllerAxis(3, SDL_CONTROLLER_AXIS_RIGHTY) == Pad::ControllerAxisTarget{}, "P4 disables the shared axis");
    require(applyText(configuration, "SDLButton:P2:a = Triangle\n", message), "a title profile can replace a slot override");
    require(configuration.ControllerButton(1, SDL_CONTROLLER_BUTTON_A) == Pad::PadButton::Triangle, "the replaced override is visible");
    require(rejects("SDLButton:P0:a = Circle\n"), "slot zero is not a player");
    require(rejects("SDLAxis:P5:righty = None\n"), "the fifth slot is rejected");
    require(rejects("SDLButton:P2:a = Cross\nSDLButton:p2:A = Circle\n"), "duplicates in one slot are rejected");
}

void watchStampsAndDebounce() {
    useConfig("Cross = KEY:F\n");
    const auto first = Pad::InputMappingFileStamp("");
    require(first.shared.present && !first.profile.present, "the shared file has a stamp and a missing profile has none");
    Pad::InputMappingWatch watch(first);
    require(!watch.Poll(first), "an unchanged file is not reloaded");
    useConfig("Cross = KEY:G\nMouseCurve = 2\n");
    const auto changed = Pad::InputMappingFileStamp("");
    require(changed != first, "a rewritten file changes its stamp");
    require(!watch.Poll(changed), "a change waits one poll before it is reloaded");
    require(watch.Poll(changed), "a settled change is reloaded once");
    require(!watch.Poll(changed), "a reloaded change is not reloaded again");
    useConfig("Cross = KEY:H\n");
    const auto moving = Pad::InputMappingFileStamp("");
    require(!watch.Poll(moving), "a file still being written is not reloaded");
    useConfig("Cross = KEY:HH\nCircle = KEY:J\n");
    const auto settled = Pad::InputMappingFileStamp("");
    require(!watch.Poll(settled), "a change in the middle of a write restarts the wait");
    require(watch.Poll(settled), "the last version is reloaded once it settles");
    std::filesystem::remove(root / "anyps5-input.ini");
    require(!Pad::InputMappingFileStamp("").shared.present, "a removed file has no stamp");
}

}

int main() try {
    root = std::filesystem::temp_directory_path() / ("anyps5_input_mapping-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(root);
    settingsDefault();
    settingsParse();
    settingsReject();
    wheelTilt();
    performanceOverlayBinding();
    screenshotBinding();
    padStatusBinding();
    padStatusConflicts();
    toggleMuteAction();
    toggleMuteDefault();
    hostVolumeDefaultsDoNotCollide();
    hostVolumeSharedKeysAreKept();
    hostVolumeActionNamesAreExact();
    volumeDownAction();
    volumeDownDefault();
    toggleBorderlessAction();
    toggleBorderlessDefault();
    volumeUpAction();
    volumeUpDefault();
    mouseLookDefault();
    mouseLookParse();
    mouseLookReject();
    stickModifier();
    keyboardRamp();
    triggerRamp();
    profileNames();
    profileOverridesShared();
    toggleMouseDefaults();
    toggleActionsParse();
    toggleActionsReject();
    turboParse();
    turboReject();
    nonAsciiPaths();
    deadzoneOffMatchesRawSticks();
    deadzoneShapesSticks();
    saturationShapesControllerSticks();
    snapshotSwap();
    parserValidText();
    parserInvalidText();
    parserPartialText();
    reloadInputMappingAction();
    renamedKeys();
    reloadErrorNamesLine();
    padChordParse();
    controllerButtonOverrides();
    controllerAxisOverrides();
    controllerSlotOverrides();
    watchStampsAndDebounce();
    std::filesystem::remove_all(root);
    std::cout << "input mapping tests passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
