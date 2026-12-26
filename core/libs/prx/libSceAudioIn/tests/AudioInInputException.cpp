#include "prx/libSceAudioIn/include/AudioIn.hpp"
#include "SDL.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <future>
#include <latch>
#include <new>
#include <stdexcept>

namespace {
constexpr SDL_AudioDeviceID CaptureDevice = 1;
constexpr int BusyError = static_cast<int>(0x8026010A);
std::uint32_t queuedBytes = 0;
bool blockNextQueueRead = false;
bool throwAfterQueueRead = false;
std::latch queueReadEntered{1};
std::latch releaseQueueRead{1};

void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
}

extern "C" std::uint64_t HostAudioInMuteState_nid_no_patch() { return 0; }
extern "C" int SDLCALL SDL_InitSubSystem(Uint32) { return 0; }
extern "C" int SDLCALL SDL_GetNumAudioDevices(int) { return 1; }
extern "C" const char* SDLCALL SDL_GetAudioDeviceName(int, int) { return "Exception microphone"; }
extern "C" int SDLCALL SDL_GetDefaultAudioInfo(char** name, SDL_AudioSpec* spec, int capture) {
    if (capture != 1 || spec == nullptr) return -1;
    constexpr char DefaultName[] = "Exception microphone";
    *name = static_cast<char*>(std::malloc(sizeof(DefaultName)));
    if (!*name) return -1;
    std::memcpy(*name, DefaultName, sizeof(DefaultName));
    return 0;
}
extern "C" void SDLCALL SDL_free(void* memory) { std::free(memory); }
extern "C" SDL_AudioDeviceID SDLCALL SDL_OpenAudioDevice(const char* name, int capture, const SDL_AudioSpec* desired,
                                                          SDL_AudioSpec* obtained, int) {
    if (capture != 1 || name == nullptr) return 0;
    *obtained = *desired;
    return CaptureDevice;
}
extern "C" void SDLCALL SDL_PauseAudioDevice(SDL_AudioDeviceID, int) {}
extern "C" void SDLCALL SDL_CloseAudioDevice(SDL_AudioDeviceID) {}
extern "C" SDL_AudioStatus SDLCALL SDL_GetAudioDeviceStatus(SDL_AudioDeviceID) { return SDL_AUDIO_PLAYING; }
extern "C" Uint32 SDLCALL SDL_GetQueuedAudioSize(SDL_AudioDeviceID) {
    if (blockNextQueueRead) {
        blockNextQueueRead = false;
        queueReadEntered.count_down();
        releaseQueueRead.wait();
        if (throwAfterQueueRead) {
            throwAfterQueueRead = false;
            throw std::bad_alloc();
        }
    }
    return queuedBytes;
}
extern "C" Uint32 SDLCALL SDL_DequeueAudio(SDL_AudioDeviceID, void* dest, Uint32 length) {
    const auto count = std::min<std::uint32_t>(queuedBytes, length);
    std::memset(dest, 0x35, count);
    queuedBytes -= count;
    return count;
}
extern "C" void SDLCALL SDL_ClearQueuedAudio(SDL_AudioDeviceID) { queuedBytes = 0; }

int main() {
    const int port = sceAudioInOpen(1, 0, 0, 256, 48000, 2);
    Require(port > 0, "the capture port did not open");
    queuedBytes = 1024;
    blockNextQueueRead = true;
    throwAfterQueueRead = true;
    std::array<std::uint16_t, 256 * 2> failedBlock{};
    auto failingInput = std::async(std::launch::async, [&] {
        try {
            sceAudioInInput(port, failedBlock.data());
        } catch (const std::bad_alloc&) {
            return true;
        }
        return false;
    });
    queueReadEntered.wait();
    std::array<std::uint16_t, 256 * 2> concurrentBlock{};
    const int concurrentResult = sceAudioInInput(port, concurrentBlock.data());
    releaseQueueRead.count_down();
    Require(concurrentResult == BusyError, "a concurrent capture entered while the first capture was active");
    Require(failingInput.get(), "the injected capture allocation failure did not propagate");

    queuedBytes = 1024;
    std::array<std::uint16_t, 256 * 2> recoveredBlock{};
    Require(sceAudioInInput(port, recoveredBlock.data()) == 256,
            "the port stayed busy after the capture exception");
    Require(std::all_of(recoveredBlock.begin(), recoveredBlock.end(), [](auto sample) { return sample == 0x3535; }),
            "the capture did not recover with fresh PCM after the exception");
    Require(sceAudioInClose(port) == 0, "the recovered capture port did not close");
    return 0;
}
