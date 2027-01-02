#ifndef CORE_LIBS_PRX_LIBSCEVIDEOOUT_PADINPUT_HPP
#define CORE_LIBS_PRX_LIBSCEVIDEOOUT_PADINPUT_HPP

#include "SDL_events.h"
#include "SDL_gamecontroller.h"
#include "SDL_hidapi.h"
#include "prx/libScePad/include/InputMapping.hpp"
#include "prx/libScePad/include/KeyboardMouse.hpp"
#include "prx/libScePad/include/PadState.hpp"
#include "prx/libScePad/include/Pad.hpp"
#include "prx/libScePad/include/PadIdentify.hpp"
#include "prx/libScePad/include/ControllerAssignment.hpp"
#include "prx/libSceVideoOut/include/PadOutputPacing.hpp"
#include "prx/libSceVideoOut/include/Port0Presence.hpp"
#include "prx/libSceAgcDriver/Execution/include/PadStatus.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include "prx/libSceVideoOut/include/Telemetry.hpp"

class DisplayWindow;

class PadInput {
public:
    static constexpr std::size_t HostOutputs = SDL_CONTROLLER_BUTTON_MAX + SDL_CONTROLLER_AXIS_MAX;
    static_assert(HostOutputs <= 32);

    PadInput();
    ~PadInput();
    PadInput(const PadInput&) = delete;
    PadInput& operator=(const PadInput&) = delete;
    void HandleEvent(const SDL_Event& event, DisplayWindow& window);
    void Update(const DisplayWindow& window);
    bool MouseModeEnabled() const { return keyboardMouse.MouseMode(); }
    bool SlotOccupied(int slot) const {
        return slot >= 0 && slot < PAD_MAX_CONTROLLERS && slots[slot].controller != nullptr;
    }

private:
    struct ControllerSlot {
        SDL_GameController* controller = nullptr;
        SDL_JoystickID instanceId = -1;
        PadInputState state{};
        std::array<bool, SDL_CONTROLLER_BUTTON_MAX> hostButtons{};
        std::array<bool, SDL_CONTROLLER_BUTTON_MAX> heldHostButtons{};
        std::uint32_t remappedHeldButtons = 0;
        std::uint32_t uncapturedHostButtons = 0;
        std::uint8_t heldHostL2 = 0;
        std::array<bool, SDL_CONTROLLER_AXIS_MAX> activeHostAxes{};
        std::array<bool, SDL_CONTROLLER_AXIS_MAX> heldHostAxes{};
        std::array<Sint16, SDL_CONTROLLER_AXIS_MAX> hostAxes{};
        std::array<std::uint32_t, HostOutputs> readTogether{};
        std::uint32_t outputSequence = 0;
        PadOutputState outputState{};
        bool outputPending = false;
        bool rumbleLive = false;
        std::chrono::steady_clock::time_point nextRumbleRefresh{};
        LightBarPacer lightBar;
        TriggerEffectCache triggerEffect;
        std::uint32_t heldThroughCapture = 0;
        bool heldTouchLeft = false;
        bool heldTouchRight = false;
        bool intercepted = false;
        bool touchFromButton = false;
        bool microphoneMuted = false;
        SDL_hid_device* statusHid = nullptr;
        Pad::IdentifyScheduler identify;
        AgcDriver::PadKind kind = AgcDriver::PadKind::Unknown;
        std::string name;
    };

    explicit PadInput(Pad::InputConfiguration configuration);
    void publish(std::uint64_t frame);
    bool applyMappingSnapshot();
    void reloadInputMapping();
    void dispatchPadChords(DisplayWindow& window);
    void applyRequests(const Pad::InputRequests& requests, bool windowFocused, DisplayWindow& window);
    void startInputMappingWatch();
    void watchInputMapping(std::string titleId, Pad::InputMappingWatch watch);
    void publish(std::uint64_t frame, int slot);
    void setMouseMode(bool enabled);
    void pauseMouseMode();
    void showMouseModeStatus() const;
    void openAvailableControllers();
    void openController(int deviceIndex);
    void closeController(int slot);
    PadInputState sampleController(int slot);
    void readHost(int slot);
    void readBindings(int slot);
    void readPolled(int slot, std::uint32_t outputs);
    PadInputState handOff(int slot, PadInputState state);
    void applyOutput();
    void enableSensors(int slot);
    void openStatus(int slot);
    void pollStatus(int slot);
    void closeStatus(int slot);
    void sendMicrophoneMute(int slot, bool muted);
    void observeMicrophoneMute(int slot, bool muted);
    void pressMuteButton(int slot);
    AgcDriver::PadStatusSnapshot statusSnapshot() const;
    void reportStatus();
    void updatePort0();
    void applyPort0(bool connected);
    void openHaptics(SDL_GameController* controller);
    void closeHaptics();
    void streamHaptics();

    Pad::InputMappingStore mappings;
    std::shared_ptr<const Pad::InputConfiguration> appliedMapping;
    Pad::KeyboardMouse keyboardMouse;
    std::uint32_t heldKeyboardTriggers = 0;
    Pad::IdentifyMode identifyMode = Pad::IdentifyMode::Off;
    Pad::ControllerAssignment controllerAssignment = Pad::ControllerAssignment::FromEnvironment();
    std::array<ControllerSlot, PAD_MAX_CONTROLLERS> slots{};
    VideoOutTelemetry::PadChangeFilter telemetryFilter;
    AgcDriver::PadStatusProvider statusProvider;
    Port0Presence::Mode port0Mode;
    Port0Presence::Presence port0;
    bool controllerSubsystem = false;
    bool mouseModePaused = false;
    bool hostFocusSynced = false;
    SDL_hid_device* haptics = nullptr;
    std::atomic<bool> hapticsRunning{false};
    std::thread hapticsThread;
    bool hapticsRumbled = false;
    std::atomic<std::chrono::steady_clock::rep> hapticsReconfigureAt{0};
    std::atomic<bool> hapticsMicrophoneMuted{false};
    std::thread mappingWatchThread;
    std::atomic<bool> mappingWatchStop{false};
};

#endif
