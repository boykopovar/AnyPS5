#include "prx/libSceAudioIn/include/AudioIn.hpp"
#include "SDL.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <latch>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace {
const char* defaultName = "Headset microphone";
std::string openedName;
SDL_AudioDeviceID device = 0;
bool unplugged = false;
bool failNextOpen = false;
bool haveSamples = false;
bool queuedWhileMuted = false;
bool pendingWhileMuted = false;
bool clearedDuringPendingCapture = false;
bool changeMuteDuringOpen = false;
bool allowUnnamedOpen = false;
std::uint64_t muteState = 0;
std::atomic<int> openAttempts = 0;
int defaultInfoQueries = 0;
int opened = 0;
int closed = 0;
bool stallNextOpen = false;
std::latch stallEntered{1};
std::latch releaseStall{1};
std::latch abandonedClosed{1};
bool stallFirstOpen = false;
std::latch firstOpenEntered{1};
std::latch releaseFirstOpen{1};
constexpr SDL_AudioDeviceID AbandonedDevice = 99;
constexpr std::uint64_t FocusReturned = 4;

void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
}

extern "C" std::uint64_t HostAudioInMuteState_nid_no_patch() { return muteState; }
extern "C" int SDLCALL SDL_InitSubSystem(Uint32) { return 0; }
extern "C" int SDLCALL SDL_GetNumAudioDevices(int) { return 1; }
extern "C" const char* SDLCALL SDL_GetAudioDeviceName(int, int) { return "Headset microphone"; }
extern "C" int SDLCALL SDL_GetDefaultAudioInfo(char** name, SDL_AudioSpec* spec, int capture) {
    ++defaultInfoQueries;
    Require(capture == 1 && spec != nullptr, "the default input was not queried as a capture device");
    if (!defaultName) return -1;
    const auto bytes = std::strlen(defaultName) + 1;
    *name = static_cast<char*>(std::malloc(bytes));
    std::memcpy(*name, defaultName, bytes);
    return 0;
}
extern "C" void SDLCALL SDL_free(void* memory) { std::free(memory); }
extern "C" SDL_AudioDeviceID SDLCALL SDL_OpenAudioDevice(const char* name, int capture, const SDL_AudioSpec* desired, SDL_AudioSpec* obtained, int) {
    Require(capture == 1 && (defaultName == nullptr ? name == nullptr : name != nullptr && std::string_view(name) == defaultName), "the port was not opened on the default input by name");
    ++openAttempts;
    if (stallNextOpen) {
        stallNextOpen = false;
        stallEntered.count_down();
        releaseStall.wait();
        return AbandonedDevice;
    }
    if (stallFirstOpen) {
        stallFirstOpen = false;
        firstOpenEntered.count_down();
        releaseFirstOpen.wait();
        return 0;
    }
    if (failNextOpen || (defaultName == nullptr && !allowUnnamedOpen)) {
        failNextOpen = false;
        return 0;
    }
    openedName = name ? name : "";
    ++opened;
    device = static_cast<SDL_AudioDeviceID>(20 + opened);
    unplugged = false;
    *obtained = *desired;
    return device;
}
extern "C" void SDLCALL SDL_PauseAudioDevice(SDL_AudioDeviceID, int paused) {
    if (paused == 0 && changeMuteDuringOpen) {
        changeMuteDuringOpen = false;
        pendingWhileMuted = true;
        muteState = FocusReturned;
    }
}
extern "C" void SDLCALL SDL_CloseAudioDevice(SDL_AudioDeviceID id) {
    if (id == AbandonedDevice) {
        abandonedClosed.count_down();
        return;
    }
    Require(id == device, "the wrong input was closed");
    ++closed;
    queuedWhileMuted = false;
    pendingWhileMuted = false;
    clearedDuringPendingCapture = false;
    device = 0;
}
extern "C" SDL_AudioStatus SDLCALL SDL_GetAudioDeviceStatus(SDL_AudioDeviceID id) { return id == device && !unplugged ? SDL_AUDIO_PLAYING : SDL_AUDIO_STOPPED; }
extern "C" Uint32 SDLCALL SDL_GetQueuedAudioSize(SDL_AudioDeviceID) {
    if (pendingWhileMuted && clearedDuringPendingCapture) {
        queuedWhileMuted = true;
        pendingWhileMuted = false;
    }
    return haveSamples ? 1024 : 0;
}
extern "C" Uint32 SDLCALL SDL_DequeueAudio(SDL_AudioDeviceID id, void* dest, Uint32 length) {
    Require(id == device && id != 0, "capture read from a closed device");
    if (!haveSamples) return 0;
    std::memset(dest, queuedWhileMuted ? 0x67 : 0x35, length);
    queuedWhileMuted = false;
    return length;
}
extern "C" void SDLCALL SDL_ClearQueuedAudio(SDL_AudioDeviceID) {
    queuedWhileMuted = false;
    clearedDuringPendingCapture = pendingWhileMuted;
}

namespace {
bool IsSilent(int port) {
    std::array<std::int16_t, 256 * 2> block;
    block.fill(1);
    Require(sceAudioInInput(port, block.data()) == 256, "a port without a microphone did not return a grain");
    return std::ranges::all_of(block, [](auto sample) { return sample == 0; });
}

void SetConfiguredDevice(const char* name) {
#ifdef _WIN32
    _putenv_s("ANYPS5_AUDIO_IN_DEVICE", name);
#else
    if (name[0] == '\0') unsetenv("ANYPS5_AUDIO_IN_DEVICE");
    else setenv("ANYPS5_AUDIO_IN_DEVICE", name, 1);
#endif
}

void CheckUnnamedDefaultDisconnect() {
    SetConfiguredDevice("");
    defaultName = nullptr;
    allowUnnamedOpen = true;
    haveSamples = true;
    openAttempts = opened = closed = 0;
    const int port = sceAudioInOpen(1, 0, 0, 256, 48000, 2);
    Require(port > 0 && openAttempts == 1 && opened == 1 && openedName.empty(),
            "an unnamed default input did not open successfully");
    unplugged = true;
    defaultName = "Restored microphone";
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    std::array<std::int16_t, 256 * 2> block{};
    Require(sceAudioInInput(port, block.data()) == 256 && openAttempts == 2 && opened == 2
            && openedName == "Restored microphone" && sceAudioInGetSilentState(port) == 0,
            "the original port did not reconnect to the discovered default microphone");
    Require(std::ranges::all_of(block, [](auto sample) { return sample == 0x3535; }),
            "the reconnected default microphone did not deliver fresh samples");
    Require(sceAudioInClose(port) == 0 && closed == 2, "the unnamed default port did not close both devices");
    allowUnnamedOpen = false;
    haveSamples = false;
}

void CheckNamedDeviceDoesNotPollDefault() {
    SetConfiguredDevice("Headset microphone");
    defaultName = "Headset microphone";
    const int queriesBefore = defaultInfoQueries;
    const int port = sceAudioInOpen(1, 0, 0, 256, 48000, 2);
    Require(port > 0 && defaultInfoQueries == queriesBefore,
            "an explicitly named input queried the system default");
    unplugged = true;
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    std::array<std::int16_t, 256 * 2> block{};
    Require(sceAudioInInput(port, block.data()) == 256 && defaultInfoQueries == queriesBefore,
            "an explicitly named input began polling the system default after disconnect");
    Require(sceAudioInClose(port) == 0, "the explicitly named control input did not close");
    SetConfiguredDevice("");
    unplugged = false;
}

void CheckMicrophoneThatAppearsLater(bool firstOpenTimesOut) {
    defaultName = nullptr;
    haveSamples = true;
    stallFirstOpen = firstOpenTimesOut;
    openAttempts = opened = closed = 0;
    const auto openedAt = std::chrono::steady_clock::now();
    const int port = sceAudioInOpen(1, 0, 0, 256, 48000, 2);
    const auto returnedAt = std::chrono::steady_clock::now();
    if (firstOpenTimesOut) {
        firstOpenEntered.wait();
        releaseFirstOpen.count_down();
    }
    Require(port > 0 && openAttempts == 1 && (returnedAt - openedAt >= std::chrono::seconds(3)) == firstOpenTimesOut,
        "the port did not open without a microphone");
    Require(sceAudioInGetSilentState(port) == 1 && IsSilent(port), "a port without a microphone did not report silence");
    Require(openAttempts == 1 || std::chrono::steady_clock::now() - returnedAt >= std::chrono::seconds(1),
        "the failed first open was retried within a second");
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    Require(IsSilent(port) && (openAttempts == 1) == firstOpenTimesOut,
        firstOpenTimesOut ? "a first open that timed out was repeated while no default input was named" : "the failed first open was not retried");
    defaultName = "Late microphone";
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    Require(!IsSilent(port) && opened == 1 && openedName == "Late microphone" && sceAudioInGetSilentState(port) == 0,
        "the port did not capture from a microphone that appeared after it was opened");
    Require(sceAudioInClose(port) == 0 && closed == 1, "the port did not close the microphone that appeared later");
    haveSamples = false;
}
}

int main() {
    try {
        CheckUnnamedDefaultDisconnect();
        CheckNamedDeviceDoesNotPollDefault();
        CheckMicrophoneThatAppearsLater(false);
        CheckMicrophoneThatAppearsLater(true);
        defaultName = "Headset microphone";
        openAttempts = opened = closed = 0;
        std::array<std::int16_t, 256 * 2> block{};
        const int port = sceAudioInOpen(1, 0, 0, 256, 48000, 2);
        Require(port > 0 && opened == 1 && openedName == "Headset microphone", "the port did not open the default input by name");
        defaultName = "Webcam microphone";
        sceAudioInInput(port, block.data());
        Require(opened == 1, "the default input was checked again within a second");
        std::this_thread::sleep_for(std::chrono::milliseconds(1100));
        sceAudioInInput(port, block.data());
        Require(opened == 2 && closed == 1 && openedName == "Webcam microphone", "the port did not follow the new default input");
        unplugged = true;
        sceAudioInInput(port, block.data());
        Require(opened == 3 && closed == 2, "the port did not reopen a stopped input");
        unplugged = true;
        failNextOpen = true;
        block.fill(1);
        Require(sceAudioInInput(port, block.data()) == 256 && openAttempts == 4 && closed == 3,
            "the input did not poll the stopped device and return a full grain after the failed reopen");
        Require(sceAudioInGetSilentState(port) == 1 && std::ranges::all_of(block, [](auto sample) { return sample == 0; }),
            "a failed reopen did not report silence");
        Require(sceAudioInInput(port, block.data()) == 256 && openAttempts == 4,
            "the port retried the failed reopen within a second");
        defaultName = "Replacement microphone";
        haveSamples = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1100));
        Require(sceAudioInInput(port, block.data()) == 256 && openAttempts == 5 &&
            openedName == "Replacement microphone" && sceAudioInGetSilentState(port) == 0 &&
            std::ranges::all_of(block, [](auto sample) { return sample == 0x3535; }),
            "the same port did not capture PCM after the default input recovered");
        unplugged = true;
        stallNextOpen = true;
        Require(sceAudioInInput(port, block.data()) == 256, "the stalled reopen did not return a grain");
        stallEntered.wait();
        defaultName = nullptr;
        const int deferredPort = sceAudioInOpen(2, 0, 0, 256, 48000, 2);
        releaseStall.count_down();
        abandonedClosed.wait();
        Require(deferredPort > 0 && deferredPort != port && openAttempts == 6 &&
            sceAudioInGetSilentState(deferredPort) == 1,
            "the new default port did not stay silent while the worker was outstanding");
        defaultName = "Replacement microphone";
        failNextOpen = true;
        const auto retryDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2500);
        do {
            block.fill(1);
            Require(sceAudioInInput(deferredPort, block.data()) == 256, "the waiting port did not return a grain");
        } while (openAttempts == 6 && std::chrono::steady_clock::now() < retryDeadline);
        Require(openAttempts == 7 && sceAudioInGetSilentState(deferredPort) == 1 &&
            std::ranges::all_of(block, [](auto sample) { return sample == 0; }),
            "the deferred port did not return silence after its first retry failed");
        Require(sceAudioInInput(port, block.data()) == 256 && openAttempts == 7,
            "the port retried a default input whose reopen timed out");
        Require(sceAudioInInput(deferredPort, block.data()) == 256 && openAttempts == 7,
            "the deferred port retried again within a second");
        defaultName = "Restored microphone";
        std::this_thread::sleep_for(std::chrono::milliseconds(1100));
        Require(sceAudioInInput(port, block.data()) == 256 && openAttempts == 8 &&
            std::ranges::all_of(block, [](auto sample) { return sample == 0x3535; }),
            "the timed-out port did not recover after the default input changed");
        Require(sceAudioInClose(port) == 0 && closed == 5, "the original port did not close its replacement microphone");
        changeMuteDuringOpen = true;
        Require(sceAudioInInput(deferredPort, block.data()) == 256 && openAttempts == 9 &&
            sceAudioInGetSilentState(deferredPort) == 0,
            "the deferred default port did not recover after its first retry failed");
        Require(std::ranges::all_of(block, [](auto sample) { return sample == 0; }),
            "the reopened port delivered in-flight PCM across a mute transition");
        Require(sceAudioInInput(deferredPort, block.data()) == 256 && openAttempts == 10 &&
            std::ranges::all_of(block, [](auto sample) { return sample == 0x3535; }),
            "the deferred port did not capture fresh PCM after restarting");
        muteState = FocusReturned + 3;
        Require(sceAudioInInput(deferredPort, block.data()) == 256 && openAttempts == 10 &&
            std::ranges::all_of(block, [](auto sample) { return sample == 0; }),
            "the recovered port did not stay silent while unfocused");
        ++muteState;
        Require(sceAudioInInput(deferredPort, block.data()) == 256 && openAttempts == 11 &&
            std::ranges::all_of(block, [](auto sample) { return sample == 0x3535; }),
            "the recovered port did not start a fresh stream on the next focus return");
        Require(sceAudioInClose(deferredPort) == 0 && closed == 8, "the deferred port did not close its acquired microphone");
        std::puts("AudioIn default input tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
