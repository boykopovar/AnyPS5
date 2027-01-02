#include "prx/libSceAgcDriver/Execution/include/HmdOutput.hpp"
#include "prx/libc/include/general/LogMacros.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <deque>
#include <mutex>
#include <optional>
#include <utility>

namespace AgcDriver::Hmd {

namespace {

std::mutex mutex;
std::mutex copyMutex;
std::atomic<bool> monoscopic{false};
std::array<std::optional<DisplayBuffer>, MaxBuffers> buffers;
struct Frame {
    std::uint32_t index;
    std::uint64_t id;
    std::optional<Pose> head;
};

std::deque<Frame> submitted;
std::optional<Frame> latest;
std::uint64_t serial = 0;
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

void DropFrames() {
    submitted.clear();
    latest.reset();
}

bool ValidPose(const Pose& pose) {
    float norm = 0.0f;
    for (const float value : pose.orientation) norm += value * value;
    return std::abs(norm - 1.0f) < 0.01f && std::ranges::all_of(pose.position, [](float value) { return std::isfinite(value); });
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

Pose Combine(const Pose& parent, const Pose& child) {
    const auto& p = parent.orientation;
    const auto& c = child.orientation;
    const auto& v = child.position;
    const float t[3] = {2.0f * (p[1] * v[2] - p[2] * v[1]), 2.0f * (p[2] * v[0] - p[0] * v[2]), 2.0f * (p[0] * v[1] - p[1] * v[0])};
    return {{parent.position[0] + v[0] + p[3] * t[0] + p[1] * t[2] - p[2] * t[1], parent.position[1] + v[1] + p[3] * t[1] + p[2] * t[0] - p[0] * t[2], parent.position[2] + v[2] + p[3] * t[2] + p[0] * t[1] - p[1] * t[0]},
            {p[3] * c[0] + p[0] * c[3] + p[1] * c[2] - p[2] * c[1], p[3] * c[1] - p[0] * c[2] + p[1] * c[3] + p[2] * c[0], p[3] * c[2] + p[0] * c[1] - p[1] * c[0] + p[2] * c[3], p[3] * c[3] - p[0] * c[0] - p[1] * c[1] - p[2] * c[2]}};
}

void SetMonoscopic(bool enabled) {
    std::lock_guard lock(mutex);
    if (monoscopic.exchange(enabled) != enabled) ++serial;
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
    ++serial;
    return true;
}

void UnregisterBuffer(std::uint32_t index) {
    if (index >= MaxBuffers) return;
    std::lock_guard lock(mutex);
    buffers[index].reset();
    std::erase_if(submitted, [&](const Frame& frame) { return frame.index == index; });
    if (latest && latest->index == index) latest.reset();
}

bool Submit(std::uint32_t index, std::uint64_t frame, const Pose* head) {
    if (index >= MaxBuffers) return false;
    std::lock_guard lock(mutex);
    if (!sessionRunning || !vrMode || !buffers[index]) return false;
    if (submitted.size() == MaxBuffers) submitted.pop_front();
    submitted.push_back({index, frame, headTracked && head != nullptr && ValidPose(*head) ? std::optional(*head) : std::nullopt});
    return true;
}

void Flip(std::int32_t index, std::uint64_t frame) {
    std::lock_guard lock(mutex);
    const auto found = std::ranges::find_if(submitted, [&](const Frame& entry) { return static_cast<std::int32_t>(entry.index) == index && entry.id == frame; });
    if (found == submitted.end()) {
        static bool reported = false;
        if (index >= 0 && !submitted.empty() && !std::exchange(reported, true)) {
            APS5_LOG_OUT("[hmd] flip of buffer %d with argument %llu matches no waiting frame; the newest is buffer %u, frame %llu", index, static_cast<unsigned long long>(frame), submitted.back().index, static_cast<unsigned long long>(submitted.back().id));
        }
        return;
    }
    latest = *found;
    ++serial;
    submitted.erase(submitted.begin(), found + 1);
}

std::optional<ShownFrame> Current() {
    std::lock_guard lock(mutex);
    if (!latest) return std::nullopt;
    return ShownFrame{serial, latest->head};
}

void SetSession(bool running) {
    std::lock_guard lock(mutex);
    sessionRunning = running;
    if (running) return;
    DropFrames();
    headPoses.reset();
    controllers = {};
    gaze.reset();
    haptics.fill(-1.0f);
    recenter = false;
}

void SetVrMode(bool enabled) {
    std::lock_guard lock(mutex);
    vrMode = enabled;
    if (!enabled) DropFrames();
}

std::optional<ShownFrame> Show(const std::function<bool(const DisplayBuffer&)>& copy) {
    std::lock_guard copying(copyMutex);
    DisplayBuffer buffer;
    ShownFrame frame;
    {
        std::lock_guard lock(mutex);
        if (!latest) return std::nullopt;
        buffer = *buffers[latest->index];
        frame = {serial, latest->head};
    }
    return copy(buffer) ? std::optional(frame) : std::nullopt;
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

extern "C" bool AgcDriverHmdSubmit_nid_no_patch(std::uint32_t index, std::uint64_t frame, const float* head) {
    if (head == nullptr) return AgcDriver::Hmd::Submit(index, frame, nullptr);
    AgcDriver::Hmd::Pose pose;
    std::copy_n(head, 3, pose.position);
    std::copy_n(head + 3, 4, pose.orientation);
    return AgcDriver::Hmd::Submit(index, frame, &pose);
}

extern "C" void AgcDriverHmdFlip_nid_no_patch(std::int32_t index, std::uint64_t frame) {
    AgcDriver::Hmd::Flip(index, frame);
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
