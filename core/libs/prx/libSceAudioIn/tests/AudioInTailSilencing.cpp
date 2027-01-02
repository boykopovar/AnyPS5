#include "prx/libSceAudioIn/include/AudioIn.hpp"
#include "SDL.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string_view>

namespace {
constexpr SDL_AudioDeviceID CaptureDevice = 1;
constexpr std::size_t BlockBytes = 256 * 2 * sizeof(std::int16_t);
std::uint32_t queuedBytes = 0;
std::uint8_t queuedValue = 0;
std::uint64_t muteState = 0;
std::size_t queueClearCount = 0;
bool noDevice = false;

void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

bool IsBlock(const std::uint16_t* samples, std::uint16_t value) {
    return std::all_of(samples, samples + BlockBytes / sizeof(*samples),
                       [value](std::uint16_t sample) { return sample == value; });
}
}

extern "C" std::uint64_t HostAudioInMuteState_nid_no_patch() { return muteState; }
extern "C" int SDLCALL SDL_InitSubSystem(Uint32) { return 0; }
extern "C" int SDLCALL SDL_GetNumAudioDevices(int) { return 1; }
extern "C" const char* SDLCALL SDL_GetAudioDeviceName(int, int) { return "Tail microphone"; }
extern "C" int SDLCALL SDL_GetDefaultAudioInfo(char** name, SDL_AudioSpec* spec, int capture) {
    if (capture != 1 || spec == nullptr) return -1;
    constexpr char DefaultName[] = "Tail microphone";
    *name = static_cast<char*>(std::malloc(sizeof(DefaultName)));
    if (!*name) return -1;
    std::memcpy(*name, DefaultName, sizeof(DefaultName));
    return 0;
}
extern "C" void SDLCALL SDL_free(void* memory) { std::free(memory); }
extern "C" SDL_AudioDeviceID SDLCALL SDL_OpenAudioDevice(const char* name, int capture, const SDL_AudioSpec* desired,
                                                          SDL_AudioSpec* obtained, int) {
    if (noDevice || capture != 1 || name == nullptr || std::string_view(name) != "Tail microphone") return 0;
    *obtained = *desired;
    return CaptureDevice;
}
extern "C" void SDLCALL SDL_PauseAudioDevice(SDL_AudioDeviceID, int) {}
extern "C" void SDLCALL SDL_CloseAudioDevice(SDL_AudioDeviceID) {}
extern "C" SDL_AudioStatus SDLCALL SDL_GetAudioDeviceStatus(SDL_AudioDeviceID) { return SDL_AUDIO_PLAYING; }
extern "C" Uint32 SDLCALL SDL_GetQueuedAudioSize(SDL_AudioDeviceID) { return queuedBytes; }
extern "C" Uint32 SDLCALL SDL_DequeueAudio(SDL_AudioDeviceID, void* dest, Uint32 length) {
    const auto count = std::min<std::uint32_t>(queuedBytes, length);
    std::memset(dest, queuedValue, count);
    queuedBytes -= count;
    return count;
}
extern "C" void SDLCALL SDL_ClearQueuedAudio(SDL_AudioDeviceID) {
    ++queueClearCount;
    queuedBytes = 0;
}

int main() {
    const int port = sceAudioInOpen(1, 0, 0, 256, 48000, 2);
    Require(port > 0, "the capture port did not open");
    std::array<std::uint16_t, BlockBytes / sizeof(std::uint16_t) + 2> guarded;
    auto output = guarded.data() + 1;

    queuedBytes = static_cast<std::uint32_t>(BlockBytes);
    queuedValue = 0x44;
    guarded.fill(0x7bad);
    Require(sceAudioInInput(port, output) == 256 && IsBlock(output, 0x4444),
            "a complete capture changed while moving tail clearing");
    Require(guarded.front() == 0x7bad && guarded.back() == 0x7bad,
            "a complete capture wrote outside its destination");

    queuedBytes = static_cast<std::uint32_t>(BlockBytes / 2);
    queuedValue = 0x55;
    guarded.fill(0x7bad);
    Require(sceAudioInInput(port, output) == 256 &&
            std::all_of(output, output + BlockBytes / (2 * sizeof(*output)), [](auto sample) { return sample == 0x5555; }) &&
            std::all_of(output + BlockBytes / (2 * sizeof(*output)), output + BlockBytes / sizeof(*output),
                        [](auto sample) { return sample == 0; }),
            "a partial capture did not retain its prefix and clear its tail once");
    Require(guarded.front() == 0x7bad && guarded.back() == 0x7bad,
            "a partial capture wrote outside its destination");

    queuedBytes = static_cast<std::uint32_t>(BlockBytes);
    queuedValue = 0x66;
    muteState = 1;
    const auto clearsBeforeMute = queueClearCount;
    guarded.fill(0x7bad);
    Require(sceAudioInInput(port, output) == 256 && IsBlock(output, 0),
            "a muted capture exposed queued PCM");
    Require(guarded.front() == 0x7bad && guarded.back() == 0x7bad &&
            queueClearCount == clearsBeforeMute + 1 && queuedBytes == 0,
            "a muted capture did not clear the queued data exactly once");
    muteState = 0;
    Require(sceAudioInClose(port) == 0, "the capture port did not close");

    noDevice = true;
    const int silentPort = sceAudioInOpen(1, 0, 0, 256, 48000, 2);
    Require(silentPort > 0 && sceAudioInGetSilentState(silentPort) == 1,
            "the unavailable device did not leave a silent port");
    guarded.fill(0x7bad);
    Require(sceAudioInInput(silentPort, output) == 256 && IsBlock(output, 0),
            "an absent device did not clear the full output block");
    Require(guarded.front() == 0x7bad && guarded.back() == 0x7bad,
            "an absent device wrote outside its destination");
    Require(sceAudioInClose(silentPort) == 0, "the silent port did not close");
    return 0;
}
