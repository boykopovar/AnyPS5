#ifndef CORE_LIBS_PRX_LIBSCEPAD_PADSTATE_HPP
#define CORE_LIBS_PRX_LIBSCEPAD_PADSTATE_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include "SceTypes.hpp"

constexpr std::uint16_t kTouchPadWidth = 1920;
constexpr std::uint16_t kTouchPadHeight = 1080;

struct PadTouchPoint {
    bool active = false;
    std::uint16_t x = 0;
    std::uint16_t y = 0;
    std::uint8_t id = 0;

    bool operator==(const PadTouchPoint&) const = default;
};

enum class PadGyroSource : std::uint8_t { Controller, ControllerAndSimulated, Simulated, CachedController };

struct PadInputState {
    std::uint32_t buttons = 0;
    std::array<std::uint8_t, 4> sticks{128, 128, 128, 128};
    std::uint8_t analogButtonsL2 = 0;
    std::uint8_t analogButtonsR2 = 0;
    bool touchLeft = false;
    bool touchRight = false;
    bool hasMotion = false;
    std::array<float, 3> accel{0.0f, 9.80665f, 0.0f};
    std::array<float, 3> gyro{0.0f, 0.0f, 0.0f};
    PadGyroSource gyroSource = PadGyroSource::Controller;
    std::array<PadTouchPoint, 2> touch{};
    std::uint8_t deviceKind = 0;
    bool intercepted = false;

    PadInputState TakeForPublication() {
        auto input = *this;
        if (hasMotion && gyroSource == PadGyroSource::Controller) gyroSource = PadGyroSource::CachedController;
        return input;
    }
};

struct PadTriggerRequest {
    bool valid = false;
    std::uint8_t effect[11]{};
    std::uint8_t fallback = 0;
    std::uint32_t mode = 0;
};

struct PadOutputState {
    std::uint32_t sequence = 0;
    std::uint8_t vibrationLarge = 0;
    std::uint8_t vibrationSmall = 0;
    std::uint8_t audioVibrationLarge = 0;
    std::uint8_t audioVibrationSmall = 0;
    bool lightBarValid = false;
    std::uint8_t lightBar[3]{};
    PadTriggerRequest trigger[2];
    bool triggerTouched[2]{};
    bool triggerDisabled = false;
    bool motionEnabled = true;
    int vibrationMode = 0;
    int audioOutPath = 0;
    bool volumeGainValid = false;
    std::uint8_t speakerVolume = 0;
    std::uint8_t headsetVolume = 0;
    std::uint8_t micGain = 0;
};

struct PadConnection {
    bool connected = false;
    std::uint8_t count = 0;
};

namespace Pad {
void Initialize();
bool IsInitialized();
PadData ReadState(int port = 0);
void ReadState(int port, PadData& data);
int Read(PadData* data, int num, int port = 0);
void SetVibration(int port, std::uint8_t large, std::uint8_t small);
void SetVibration(std::uint8_t large, std::uint8_t small);
void SetVibrationMode(int port, int mode);
void SetVibrationMode(int mode);
void SetAudioOutPath(int port, int path);
void SetVolumeGain(int port, std::uint8_t speaker, std::uint8_t headset, std::uint8_t mic);
void SetLightBar(int port, bool valid, std::uint8_t r, std::uint8_t g, std::uint8_t b);
void SetLightBar(bool valid, std::uint8_t r, std::uint8_t g, std::uint8_t b);
void SetTriggerCommand(int port, int trigger, const std::uint8_t* command);
void SetTriggerCommand(int trigger, const std::uint8_t* command);
void SetTriggerEffectsDisabled(int port, bool disabled);
void SetTriggerEffectsDisabled(bool disabled);
void ResetOrientation(int port = 0);
void SetMotionEnabled(int port, bool enabled);
void SetMotionEnabled(bool enabled);
void SetTiltCorrection(int port, bool enabled);
void SetTiltCorrection(bool enabled);
void SetAngularVelocityDeadband(int port, bool enabled);
void SetAngularVelocityDeadband(bool enabled);
void SetAngularVelocityBiasCorrection(int port, bool enabled);
void SetConnected(int port, bool connected);
bool IsConnected(int port);
bool IsUsb(int port);
PadConnection Connection(int port);
std::uint64_t IdleTime();
bool IsPortOpen(int port);
bool OpenPort(int port);
void ClosePort(int port);
}

extern "C" void PadPublishInput_nid_postfix(const PadInputState& input);
extern "C" void PadPublishInputForPort_nid_postfix(int port, const PadInputState& input);
extern "C" void PadApplyInjectedInput_nid_postfix(PadInputState* state);
extern "C" bool PadScriptActive_nid_postfix();
extern "C" void PadAdvanceClockForTests_nid_postfix(std::uint64_t micros);
extern "C" void PadReportInputFailure_nid_postfix(std::exception_ptr error);
extern "C" bool PadFetchOutput_nid_postfix(std::uint32_t* seenSequence, PadOutputState* out);
extern "C" bool PadFetchOutputForPort_nid_postfix(int port, std::uint32_t* seenSequence, PadOutputState* out);
extern "C" void PadPublishTriggerStatus_nid_postfix(int port, std::uint8_t leftEffect, std::uint8_t leftStatus, std::uint8_t rightEffect, std::uint8_t rightStatus);
extern "C" void PadClearTriggerStatus_nid_postfix(int port);
extern "C" void PadGetTriggerEffectState_nid_postfix(int port, std::int32_t* states);
extern "C" void PadSubmitAudioHaptics_nid_postfix(std::uint8_t large, std::uint8_t small);
extern "C" void PadQueueLegacyAudioHaptics_nid_postfix(int source, std::uint64_t begin, std::uint64_t end, std::uint8_t large, std::uint8_t small);
extern "C" void PadClearLegacyAudioHaptics_nid_postfix(int source);
extern "C" void PadSubmitAudioHapticsForPort_nid_postfix(int port, std::uint8_t large, std::uint8_t small);
extern "C" void PadSetPortConnected_nid_postfix(int port, bool connected);
extern "C" void PadSetPortUsb_nid_postfix(int port, bool usb);
extern "C" void PadSetHapticStreamOpen_nid_postfix(bool open);
extern "C" bool PadHapticStreamOpen_nid_postfix();
extern "C" void PadSubmitHapticFrames_nid_postfix(const float* left, const float* right, std::size_t stride, std::uint32_t frames, std::uint32_t rate);
extern "C" bool PadWaitTakeHapticBlock_nid_postfix(std::int8_t* block, std::uint32_t timeoutMs);

#endif
