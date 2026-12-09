#include "prx/libSceAgcDriver/Execution/include/HmdOutput.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>
#include <optional>
#include <utility>

namespace AgcDriver::Hmd {

namespace {

std::mutex mutex;
std::mutex copyMutex;
std::atomic<bool> monoscopic{false};
std::array<std::optional<DisplayBuffer>, MaxBuffers> buffers;
std::optional<std::uint32_t> latest;
bool sessionRunning = false;
bool vrMode = false;
std::optional<HeadPoses> headPoses;
std::array<std::optional<AgcDriverHmdController>, 2> controllers;
std::array<float, 2> haptics{-1.0f, -1.0f};
bool recenter = false;
bool headTracked = false;
std::optional<std::array<float, 3>> gaze;

constexpr float PressThreshold = 0.8f;
constexpr float ReleaseThreshold = 0.6f;

std::uint32_t HeldButton(float value, std::uint32_t before, std::uint32_t button) {
    return value > ((before & button) != 0 ? ReleaseThreshold : PressThreshold) ? button : 0u;
}

}

Region RegionOf(std::uint32_t eye, bool monoscopic, std::uint32_t width, std::uint32_t targetWidth) {
    const auto half = static_cast<std::int32_t>(width / 2);
    const auto target = static_cast<std::int32_t>(targetWidth);
    if (!monoscopic) return {static_cast<std::int32_t>(eye) * half, static_cast<std::int32_t>(eye + 1) * half, target};
    if (eye == 0) return {0, half, target};
    const auto shift = static_cast<std::int32_t>(std::lround((TanOut - TanIn) / (TanOut + TanIn) * static_cast<float>(half)));
    return {shift, half, static_cast<std::int32_t>(std::lround(static_cast<double>(target) * (half - shift) / half))};
}

void SetMonoscopic(bool enabled) {
    monoscopic = enabled;
}

bool Monoscopic() {
    return monoscopic;
}

void SetHeadPoses(const HeadPoses* poses) {
    std::lock_guard lock(mutex);
    if (poses == nullptr) headPoses.reset();
    else headPoses = *poses;
}

bool GetHeadPoses(HeadPoses& poses) {
    std::lock_guard lock(mutex);
    if (!headPoses) return false;
    poses = *headPoses;
    return true;
}

void SetController(std::uint32_t hand, const AgcDriverHmdController& state, bool tracked) {
    if (hand >= controllers.size()) return;
    std::lock_guard lock(mutex);
    if (tracked != headTracked) return;
    const std::uint32_t before = controllers[hand] ? controllers[hand]->buttons : 0u;
    controllers[hand] = state;
    controllers[hand]->buttons |= HeldButton(state.squeeze, before, ControllerGripHeld) | HeldButton(state.trigger, before, ControllerTriggerHeld);
}

void ReleaseControllers() {
    std::lock_guard lock(mutex);
    controllers = {};
    haptics.fill(-1.0f);
}

void RequestRecenter() {
    std::lock_guard lock(mutex);
    if (sessionRunning) recenter = true;
}

void SetGaze(const float* direction) {
    std::lock_guard lock(mutex);
    if (direction == nullptr) gaze.reset();
    else gaze = std::array<float, 3>{direction[0], direction[1], direction[2]};
}

bool TakeRecenter() {
    std::lock_guard lock(mutex);
    return std::exchange(recenter, false);
}

bool HeadTracked() {
    std::lock_guard lock(mutex);
    return headTracked;
}

float TakeHaptic(std::uint32_t hand) {
    std::lock_guard lock(mutex);
    return hand < haptics.size() ? std::exchange(haptics[hand], -1.0f) : -1.0f;
}

bool RegisterBuffer(std::uint32_t index, const DisplayBuffer& buffer) {
    if (index >= MaxBuffers) return false;
    std::lock_guard lock(mutex);
    buffers[index] = buffer;
    return true;
}

void UnregisterBuffer(std::uint32_t index) {
    if (index >= MaxBuffers) return;
    std::lock_guard lock(mutex);
    buffers[index].reset();
    if (latest == index) latest.reset();
}

bool Submit(std::uint32_t index) {
    if (index >= MaxBuffers) return false;
    std::lock_guard lock(mutex);
    if (!sessionRunning || !vrMode || !buffers[index]) return false;
    latest = index;
    return true;
}

void SetSession(bool running) {
    std::lock_guard lock(mutex);
    sessionRunning = running;
    if (running) return;
    latest.reset();
    headPoses.reset();
    controllers = {};
    gaze.reset();
    haptics.fill(-1.0f);
    recenter = false;
}

void SetVrMode(bool enabled) {
    std::lock_guard lock(mutex);
    vrMode = enabled;
    if (!enabled) latest.reset();
}

bool Show(const std::function<bool(const DisplayBuffer&)>& copy) {
    std::lock_guard copying(copyMutex);
    DisplayBuffer buffer;
    {
        std::lock_guard lock(mutex);
        if (!latest) return false;
        buffer = *buffers[*latest];
    }
    return copy(buffer);
}

void WaitUnused() {
    std::lock_guard copying(copyMutex);
}

}

extern "C" bool AgcDriverHmdRegisterBuffer_nid_no_patch(std::uint32_t index, const AgcDriver::DisplayBuffer* buffer) {
    return buffer != nullptr && AgcDriver::Hmd::RegisterBuffer(index, *buffer);
}

extern "C" void AgcDriverHmdUnregisterBuffer_nid_no_patch(std::uint32_t index) {
    AgcDriver::Hmd::UnregisterBuffer(index);
}

extern "C" bool AgcDriverHmdSubmit_nid_no_patch(std::uint32_t index) {
    return AgcDriver::Hmd::Submit(index);
}

extern "C" void AgcDriverHmdSetVrMode_nid_no_patch(bool enabled) {
    AgcDriver::Hmd::SetVrMode(enabled);
}

extern "C" void AgcDriverHmdWaitUnused_nid_no_patch() {
    AgcDriver::Hmd::WaitUnused();
}

extern "C" bool AgcDriverHmdHeadPoses_nid_no_patch(float* out) {
    AgcDriver::Hmd::HeadPoses poses;
    if (out == nullptr || !AgcDriver::Hmd::GetHeadPoses(poses)) return false;
    const AgcDriver::Hmd::Pose* all[3] = {&poses.head, &poses.eyes[0], &poses.eyes[1]};
    for (int i = 0; i < 3; ++i) {
        std::copy_n(all[i]->position, 3, out + i * 7);
        std::copy_n(all[i]->orientation, 4, out + i * 7 + 3);
    }
    return true;
}

extern "C" void AgcDriverHmdSetMonoscopic_nid_no_patch(bool enabled) {
    AgcDriver::Hmd::SetMonoscopic(enabled);
}

extern "C" bool AgcDriverHmdController_nid_no_patch(std::uint32_t hand, AgcDriverHmdController* out) {
    if (out == nullptr || hand >= AgcDriver::Hmd::controllers.size()) return false;
    std::lock_guard lock(AgcDriver::Hmd::mutex);
    if (!AgcDriver::Hmd::controllers[hand]) return false;
    *out = *AgcDriver::Hmd::controllers[hand];
    return true;
}

extern "C" void AgcDriverHmdHaptic_nid_no_patch(std::uint32_t hand, float amplitude) {
    std::lock_guard lock(AgcDriver::Hmd::mutex);
    if (AgcDriver::Hmd::sessionRunning && hand < AgcDriver::Hmd::haptics.size()) AgcDriver::Hmd::haptics[hand] = amplitude;
}

extern "C" bool AgcDriverHmdGaze_nid_no_patch(float* direction) {
    std::lock_guard lock(AgcDriver::Hmd::mutex);
    if (direction == nullptr || !AgcDriver::Hmd::gaze) return false;
    std::copy_n(AgcDriver::Hmd::gaze->begin(), 3, direction);
    return true;
}

extern "C" void AgcDriverHmdRecenter_nid_no_patch() {
    AgcDriver::Hmd::RequestRecenter();
}

extern "C" void AgcDriverHmdTrackHead_nid_no_patch(bool tracked) {
    std::lock_guard lock(AgcDriver::Hmd::mutex);
    if (!tracked) AgcDriver::Hmd::recenter = false;
    if (AgcDriver::Hmd::headTracked == tracked) return;
    AgcDriver::Hmd::headTracked = tracked;
    AgcDriver::Hmd::controllers = {};
}
