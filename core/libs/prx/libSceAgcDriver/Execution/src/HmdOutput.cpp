#include "prx/libSceAgcDriver/Execution/include/HmdOutput.hpp"
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>
#include <optional>

namespace AgcDriver::Hmd {

namespace {

std::mutex mutex;
std::mutex copyMutex;
std::atomic<bool> monoscopic{false};
std::array<std::optional<DisplayBuffer>, MaxBuffers> buffers;
std::optional<std::uint32_t> latest;
bool sessionRunning = false;
bool vrMode = false;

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
    if (!running) latest.reset();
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

extern "C" void AgcDriverHmdSetMonoscopic_nid_no_patch(bool enabled) {
    AgcDriver::Hmd::SetMonoscopic(enabled);
}
