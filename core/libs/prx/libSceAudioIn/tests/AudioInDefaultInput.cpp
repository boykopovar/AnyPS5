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
#include <functional>
#include <future>
#include <latch>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace {
std::chrono::steady_clock::time_point inputTime{};
}

std::chrono::steady_clock::time_point defaultInputNow() {
    return inputTime;
}

namespace {
const char* defaultName = "Headset microphone";
const char* listedName = "Headset microphone";
const char* secondListedName = nullptr;
const char* renumberedName = nullptr;
bool expectUnnamedOpen = false;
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
std::function<void()> onDefaultQuery;
int opened = 0;
int closed = 0;
bool stallNextOpen = false;
std::latch stallEntered{1};
std::latch releaseStall{1};
std::latch abandonedClosed{1};
bool stallFirstOpen = false;
std::latch firstOpenEntered{1};
std::latch releaseFirstOpen{1};
bool explicitDeviceMode = false;
bool explicitMicAAvailable = true;
bool explicitMicBAvailable = true;
int explicitNameLookups = 0;
constexpr SDL_AudioDeviceID AbandonedDevice = 99;
constexpr std::uint64_t FocusReturned = 4;
bool changeMuteDuringDequeue = false;
bool partialNextDequeue = false;
std::size_t queueClearCount = 0;

void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
}

extern "C" std::uint64_t HostAudioInMuteState_nid_no_patch() { return muteState; }
extern "C" int SDLCALL SDL_InitSubSystem(Uint32) { return 0; }
extern "C" int SDLCALL SDL_GetNumAudioDevices(int) { return secondListedName ? 2 : 1; }
extern "C" const char* SDLCALL SDL_GetAudioDeviceName(int index, int) {
    if (!explicitDeviceMode) return index == 1 ? secondListedName : listedName;
    ++explicitNameLookups;
    return explicitNameLookups == 1 ? "Mic A" : "Mic B";
}
extern "C" int SDLCALL SDL_GetDefaultAudioInfo(char** name, SDL_AudioSpec* spec, int capture) {
    ++defaultInfoQueries;
    if (auto query = std::exchange(onDefaultQuery, {})) query();
    Require(capture == 1 && spec != nullptr, "the default input was not queried as a capture device");
    if (!defaultName) return -1;
    const auto bytes = std::strlen(defaultName) + 1;
    *name = static_cast<char*>(std::malloc(bytes));
    std::memcpy(*name, defaultName, bytes);
    return 0;
}
extern "C" void SDLCALL SDL_free(void* memory) { std::free(memory); }
extern "C" SDL_AudioDeviceID SDLCALL SDL_OpenAudioDevice(const char* name, int capture, const SDL_AudioSpec* desired, SDL_AudioSpec* obtained, int) {
    if (explicitDeviceMode) {
        Require(capture == 1 && name != nullptr, "the explicitly selected input was not opened by name");
        ++openAttempts;
        const std::string_view requested = name;
        const bool available = (requested == "Mic A" && explicitMicAAvailable) || (requested == "Mic B" && explicitMicBAvailable);
        if (!available) return 0;
        openedName = requested;
        ++opened;
        device = static_cast<SDL_AudioDeviceID>(40 + opened);
        unplugged = false;
        *obtained = *desired;
        return device;
    }
    const char* expectedName = expectUnnamedOpen ? nullptr : renumberedName ? renumberedName : defaultName;
    Require(capture == 1 && (expectedName == nullptr ? name == nullptr : name != nullptr && std::string_view(name) == expectedName), "the port was not opened on the default input by name");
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
    if (changeMuteDuringDequeue) {
        muteState += 2;
        muteState += 2;
        changeMuteDuringDequeue = false;
    }
    const Uint32 returned = partialNextDequeue ? length / 2 : length;
    partialNextDequeue = false;
    std::memset(dest, queuedWhileMuted ? 0x67 : 0x35, returned);
    queuedWhileMuted = false;
    return returned;
}
extern "C" void SDLCALL SDL_ClearQueuedAudio(SDL_AudioDeviceID) {
    ++queueClearCount;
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
    inputTime += std::chrono::seconds(1);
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
    inputTime += std::chrono::seconds(1);
    std::array<std::int16_t, 256 * 2> block{};
    Require(sceAudioInInput(port, block.data()) == 256 && defaultInfoQueries == queriesBefore,
            "an explicitly named input began polling the system default after disconnect");
    Require(sceAudioInClose(port) == 0, "the explicitly named control input did not close");
    SetConfiguredDevice("");
    unplugged = false;
}

void CheckExplicitDeviceIdentity() {
    explicitDeviceMode = true;
    explicitMicAAvailable = true;
    explicitMicBAvailable = true;
    explicitNameLookups = 0;
    openAttempts = opened = closed = 0;
    SetConfiguredDevice("Mic A");
    const int first = sceAudioInOpen(1, 0, 0, 256, 48000, 2);
    Require(first > 0 && opened == 1 && openedName == "Mic A" && explicitNameLookups == 1,
            "a reordered device index did not preserve the requested microphone identity");
    Require(sceAudioInClose(first) == 0 && closed == 1, "the explicitly selected microphone did not close");

    explicitMicAAvailable = false;
    explicitNameLookups = 0;
    const int missing = sceAudioInOpen(1, 0, 0, 256, 48000, 2);
    Require(missing == static_cast<int>(0x8026010F) && opened == 1,
            "a vanished requested microphone fell back to another device");

    explicitMicAAvailable = true;
    explicitNameLookups = 0;
    const int reused = sceAudioInOpen(1, 0, 0, 256, 48000, 2);
    Require(reused == first && opened == 2 && openedName == "Mic A",
            "a failed explicit open did not release its port slot for the requested microphone");
    Require(sceAudioInClose(reused) == 0 && closed == 2, "the reopened explicit microphone did not close");
    explicitDeviceMode = false;
    SetConfiguredDevice("");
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
    muteState = 1;
    Require(sceAudioInGetSilentState(port) == 5, "a muted port without a microphone did not report both states");
    muteState = 0;
    Require(openAttempts == 1,
        "the failed first open was retried within a second");
    inputTime += std::chrono::seconds(1);
    Require(IsSilent(port) && (openAttempts == 1) == firstOpenTimesOut,
        firstOpenTimesOut ? "a first open that timed out was repeated while no default input was named" : "the failed first open was not retried");
    defaultName = "Late microphone";
    const auto recoveryEnd = std::chrono::steady_clock::now() + std::chrono::seconds(firstOpenTimesOut ? 10 : 0);
    inputTime += std::chrono::seconds(1);
    bool silent = IsSilent(port);
    while (silent && std::chrono::steady_clock::now() < recoveryEnd) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        inputTime += std::chrono::seconds(1);
        silent = IsSilent(port);
    }
    Require(!silent && opened == 1 && openedName == "Late microphone" && sceAudioInGetSilentState(port) == 0,
        "the port did not capture from a microphone that appeared after it was opened");
    Require(sceAudioInClose(port) == 0 && closed == 1, "the port did not close the microphone that appeared later");
    haveSamples = false;
}

void CheckMuteTransitionDuringDequeue(bool partialRead) {
    defaultName = "Headset microphone";
    haveSamples = true;
    muteState = 0;
    changeMuteDuringDequeue = true;
    partialNextDequeue = partialRead;
    queueClearCount = 0;
    const int port = sceAudioInOpen(1, 0, 0, 256, 48000, 2);
    Require(port > 0, "the capture port did not open for the dequeue mute test");
    std::array<std::uint16_t, 514> guarded;
    guarded.fill(0x7bad);
    const auto output = guarded.data() + 1;
    Require(sceAudioInInput(port, output) == 256 && queueClearCount == 1,
            "a mute transition during dequeue did not clear the stale queue");
    Require(guarded.front() == 0x7bad && guarded.back() == 0x7bad &&
            std::ranges::all_of(guarded.begin() + 1, guarded.end() - 1, [](auto sample) { return sample == 0; }),
            "a mute transition during dequeue exposed PCM or wrote outside the output block");
    guarded.fill(0x7bad);
    Require(sceAudioInInput(port, output) == 256 && queueClearCount == 2,
            "the next capture did not clear the previous generation before reading fresh PCM");
    Require(guarded.front() == 0x7bad && guarded.back() == 0x7bad &&
            std::ranges::all_of(guarded.begin() + 1, guarded.end() - 1, [](auto sample) { return sample == 0x3535; }),
            "the next capture did not deliver only fresh PCM within the output guards");
    Require(sceAudioInClose(port) == 0, "the dequeue mute test port did not close");
    haveSamples = false;
}

void CheckReconnectedDefaultIsRenumbered() {
    defaultName = "Headset microphone";
    haveSamples = true;
    muteState = 0;
    const int port = sceAudioInOpen(1, 0, 0, 256, 48000, 2);
    Require(port > 0 && openedName == "Headset microphone", "the port did not open before the reconnect");
    listedName = "Headset microphone (2)";
    renumberedName = listedName;
    unplugged = true;
    std::array<std::uint16_t, 512> block{};
    Require(sceAudioInInput(port, block.data()) == 256 && openedName == "Headset microphone (2)" &&
            sceAudioInGetSilentState(port) == 0 && std::ranges::all_of(block, [](auto sample) { return sample == 0x3535; }),
            "the port did not record from the reconnected microphone under its new SDL name");
    listedName = "Headset microphone (Front)";
    renumberedName = nullptr;
    unplugged = true;
    Require(sceAudioInInput(port, block.data()) == 256 && openedName == "Headset microphone",
            "another microphone was taken for the reconnected one");
    listedName = "Headset microphone (3)";
    secondListedName = "Headset microphone (2)";
    expectUnnamedOpen = true;
    unplugged = true;
    Require(sceAudioInInput(port, block.data()) == 256 && openedName.empty() && sceAudioInGetSilentState(port) == 0,
            "one of several numbered microphones was guessed instead of the host's default device");
    secondListedName = "Headset microphone";
    expectUnnamedOpen = false;
    unplugged = true;
    Require(sceAudioInInput(port, block.data()) == 256 && openedName == "Headset microphone",
            "the exact name was not preferred to a numbered one");
    secondListedName = nullptr;
    Require(sceAudioInClose(port) == 0, "the reconnected port did not close");
    listedName = "Headset microphone";
    haveSamples = false;
}
}

int main() {
    try {
        CheckExplicitDeviceIdentity();
        CheckUnnamedDefaultDisconnect();
        CheckNamedDeviceDoesNotPollDefault();
        CheckMicrophoneThatAppearsLater(false);
        CheckMicrophoneThatAppearsLater(true);
        defaultName = "Headset microphone";
        failNextOpen = true;
        const int silentPort = sceAudioInOpen(2, 0, 0, 256, 48000, 2);
        Require(silentPort > 0 && sceAudioInGetSilentState(silentPort) == 1, "open a second port without a device");
        openAttempts = opened = closed = 0;
        std::array<std::int16_t, 256 * 2> block{};
        const int port = sceAudioInOpen(1, 0, 0, 256, 48000, 2);
        Require(port > 0 && opened == 1 && openedName == "Headset microphone", "the port did not open the default input by name");
        defaultName = "Webcam microphone";
        inputTime += std::chrono::milliseconds(999);
        sceAudioInInput(port, block.data());
        Require(opened == 1, "the default input was checked again within a second");
        inputTime += std::chrono::milliseconds(1);
        std::future<int> silentState;
        bool completedDuringQuery = false;
        onDefaultQuery = [&] {
            std::promise<void> starting;
            auto started = starting.get_future();
            silentState = std::async(std::launch::async, [silentPort, ready = std::move(starting)]() mutable {
                ready.set_value();
                return sceAudioInGetSilentState(silentPort);
            });
            started.wait();
            completedDuringQuery = silentState.wait_for(std::chrono::seconds(2)) == std::future_status::ready;
        };
        const int samples = sceAudioInInput(port, block.data());
        Require(silentState.valid() && silentState.get() == 1, "the second port did not remain silent");
        Require(sceAudioInClose(silentPort) == 0, "close the silent port");
        Require(completedDuringQuery, "default input lookup blocked the silent state query on another port");
        Require(samples == 256 && opened == 2 && closed == 1 && openedName == "Webcam microphone", "the port did not follow the new default input");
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
        inputTime += std::chrono::seconds(1);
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
            inputTime += std::chrono::seconds(1);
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
        inputTime += std::chrono::seconds(1);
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
        Require(sceAudioInGetSilentState(deferredPort) == 4, "a muted port did not report the mute");
        ++muteState;
        Require(sceAudioInGetSilentState(deferredPort) == 0, "an unmuted port still reported the mute");
        Require(sceAudioInInput(deferredPort, block.data()) == 256 && openAttempts == 11 &&
            std::ranges::all_of(block, [](auto sample) { return sample == 0x3535; }),
            "the recovered port did not start a fresh stream on the next focus return");
        Require(sceAudioInClose(deferredPort) == 0 && closed == 8, "the deferred port did not close its acquired microphone");
        CheckMuteTransitionDuringDequeue(false);
        CheckMuteTransitionDuringDequeue(true);
        CheckReconnectedDefaultIsRenumbered();
        std::puts("AudioIn default input tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
