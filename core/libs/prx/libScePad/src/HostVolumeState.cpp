#include "prx/libScePad/include/HostVolumeControl.hpp"
#include "prx/libScePad/include/HostAudioInControl.hpp"

#include <atomic>
#include <cstdlib>
#include <mutex>

#include "prx/libScePad/include/HostVolumeSettings.hpp"

namespace {

std::mutex stateMutex;
HostVolume state;
std::atomic<std::uint32_t> publishedGain{HostVolume::UnityGain};
std::atomic<bool> publishedFocus{true};
bool muteAudioInOnFocusLoss = false;
bool audioInMutedByController = false;
std::atomic<std::uint64_t> publishedAudioInMuteState{0};

HostVolume parseHostVolumeConfig(const char* initialVolume, const char* muteOnFocusLoss) {
    HostVolume fresh;
    if (initialVolume != nullptr) fresh.SetVolume(ParseHostVolumeLevel("ANYPS5_VOLUME", initialVolume));
    if (muteOnFocusLoss != nullptr) fresh.SetMuteOnFocusLoss(ParseHostVolumeFlag("ANYPS5_MUTE_ON_FOCUS_LOSS", muteOnFocusLoss));
    return fresh;
}

bool parseHostAudioInConfig(const char* muteOnFocusLoss) {
    return muteOnFocusLoss != nullptr && ParseHostVolumeFlag("ANYPS5_AUDIO_IN_MUTE_ON_FOCUS_LOSS", muteOnFocusLoss);
}

void publish() {
    publishedGain.store(state.Gain(), std::memory_order_release);
    publishedFocus.store(state.Focused(), std::memory_order_release);
    const bool muted = audioInMutedByController || (muteAudioInOnFocusLoss && !state.Focused());
    const std::uint64_t previous = publishedAudioInMuteState.load(std::memory_order_relaxed);
    const std::uint64_t generation = (previous >> 1) + ((previous & 1u) != muted ? 1u : 0u);
    publishedAudioInMuteState.store((generation << 1) | static_cast<std::uint64_t>(muted), std::memory_order_release);
}

}

bool HostVolumeApply_nid_no_patch(HostVolumeCommand command, HostVolume* after) {
    std::lock_guard lock(stateMutex);
    bool changed = false;
    switch (command) {
        case HostVolumeCommand::VolumeUp: changed = state.VolumeUp(); break;
        case HostVolumeCommand::VolumeDown: changed = state.VolumeDown(); break;
        case HostVolumeCommand::ToggleMute: changed = state.ToggleMute(); break;
    }
    publish();
    if (after != nullptr) *after = state;
    return changed;
}

bool HostVolumeFocus_nid_no_patch(bool focused, HostVolume* after) {
    std::lock_guard lock(stateMutex);
    const bool changed = state.FocusChanged(focused);
    publish();
    if (after != nullptr) *after = state;
    return changed;
}

void HostVolumeConfigure_nid_no_patch(const char* initialVolume, const char* muteOnFocusLoss) {
    const HostVolume fresh = parseHostVolumeConfig(initialVolume, muteOnFocusLoss);
    std::lock_guard lock(stateMutex);
    state = fresh;
    publish();
}

void HostVolumeConfigureFromEnvironment_nid_no_patch() {
    const HostVolume fresh = parseHostVolumeConfig(std::getenv("ANYPS5_VOLUME"), std::getenv("ANYPS5_MUTE_ON_FOCUS_LOSS"));
    const bool audioInEnabled = parseHostAudioInConfig(std::getenv("ANYPS5_AUDIO_IN_MUTE_ON_FOCUS_LOSS"));
    std::lock_guard lock(stateMutex);
    state = fresh;
    muteAudioInOnFocusLoss = audioInEnabled;
    publish();
}

std::uint32_t HostVolumeGain_nid_no_patch() {
    return publishedGain.load(std::memory_order_acquire);
}

bool HostVolumeFocused_nid_no_patch() {
    return publishedFocus.load(std::memory_order_acquire);
}

void HostAudioInConfigure_nid_no_patch(const char* muteOnFocusLoss) {
    const bool enabled = parseHostAudioInConfig(muteOnFocusLoss);
    std::lock_guard lock(stateMutex);
    muteAudioInOnFocusLoss = enabled;
    publish();
}

void HostAudioInSetControllerMute_nid_no_patch(bool muted) {
    std::lock_guard lock(stateMutex);
    audioInMutedByController = muted;
    publish();
}

std::uint64_t HostAudioInMuteState_nid_no_patch() {
    return publishedAudioInMuteState.load(std::memory_order_acquire);
}
