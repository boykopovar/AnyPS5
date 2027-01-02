#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_HMDOUTPUT_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_HMDOUTPUT_HPP

#include "prx/libSceAgcDriver/Execution/include/DisplayBuffer.hpp"
#include <cstdint>
#include <functional>
#include <optional>

struct AgcDriverHmdController {
    std::uint32_t tracked;
    std::uint32_t buttons;
    float grip[7];
    float aim[7];
    float trigger;
    float squeeze;
    float stick[2];
};

namespace AgcDriver::Hmd {

inline constexpr std::uint32_t MaxBuffers = 16;

inline constexpr float TanOut = 1.84177089f;
inline constexpr float TanIn = 0.947190642f;
inline constexpr float TanTop = 1.32898104f;
inline constexpr float TanBottom = 1.32898104f;

struct Region {
    std::int32_t sourceLeft;
    std::int32_t sourceRight;
    std::int32_t targetWidth;

    bool operator==(const Region&) const = default;
};

Region RegionOf(std::uint32_t eye, bool monoscopic, std::uint32_t width, std::uint32_t targetWidth);

struct Pose {
    float position[3];
    float orientation[4];
};

struct HeadPoses {
    Pose head;
    Pose eyes[2];
};

struct ShownFrame {
    std::uint64_t serial;
    std::optional<Pose> head;
};

Pose Combine(const Pose& parent, const Pose& child);

void SetMonoscopic(bool enabled);
bool Monoscopic();

bool RegisterBuffer(std::uint32_t index, const DisplayBuffer& buffer);
void UnregisterBuffer(std::uint32_t index);
bool Submit(std::uint32_t index, std::uint64_t frame, const Pose* head);
void Flip(std::int32_t index, std::uint64_t frame);
std::optional<ShownFrame> Current();
void SetSession(bool running);
void SetVrMode(bool enabled);
std::optional<ShownFrame> Show(const std::function<bool(const DisplayBuffer&)>& copy);
void WaitUnused();

inline constexpr std::uint32_t ControllerPrimary = 1;
inline constexpr std::uint32_t ControllerSecondary = 2;
inline constexpr std::uint32_t ControllerStickClick = 4;
inline constexpr std::uint32_t ControllerMenu = 8;
inline constexpr std::uint32_t ControllerFaceUp = 32;
inline constexpr std::uint32_t ControllerFaceDown = 64;
inline constexpr std::uint32_t ControllerGripHeld = 128;
inline constexpr std::uint32_t ControllerTriggerHeld = 256;

void SetHeadPoses(const HeadPoses* poses);
bool GetHeadPoses(HeadPoses& poses);
void SetController(std::uint32_t hand, const ::AgcDriverHmdController& state, bool headTracked);
void ReleaseControllers();
void SetGaze(const float* direction);
float TakeHaptic(std::uint32_t hand);
void RequestRecenter();
bool TakeRecenter();
bool HeadTracked();

}

extern "C" bool AgcDriverHmdRegisterBuffer_nid_no_patch(std::uint32_t index, const AgcDriver::DisplayBuffer* buffer);
extern "C" void AgcDriverHmdUnregisterBuffer_nid_no_patch(std::uint32_t index);
extern "C" bool AgcDriverHmdSubmit_nid_no_patch(std::uint32_t index, std::uint64_t frame, const float* head);
extern "C" void AgcDriverHmdFlip_nid_no_patch(std::int32_t index, std::uint64_t frame);
extern "C" void AgcDriverHmdSetVrMode_nid_no_patch(bool enabled);
extern "C" void AgcDriverHmdWaitUnused_nid_no_patch();
extern "C" void AgcDriverHmdSetMonoscopic_nid_no_patch(bool enabled);

extern "C" bool AgcDriverHmdController_nid_no_patch(std::uint32_t hand, AgcDriverHmdController* out);
extern "C" void AgcDriverHmdHaptic_nid_no_patch(std::uint32_t hand, float amplitude);
extern "C" bool AgcDriverHmdGaze_nid_no_patch(float* direction);
extern "C" bool AgcDriverHmdHeadPoses_nid_no_patch(float* out);
extern "C" void AgcDriverHmdRecenter_nid_no_patch();
extern "C" void AgcDriverHmdTrackHead_nid_no_patch(bool tracked);

#endif
