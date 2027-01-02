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
#include <vector>

namespace {
constexpr SDL_AudioDeviceID CaptureDevice = 1;
constexpr std::size_t BlockBytes = 256 * 2 * sizeof(std::int16_t);
std::vector<std::uint8_t> queuedAudio;

void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

void EnqueueBlock(std::uint8_t value) {
    queuedAudio.insert(queuedAudio.end(), BlockBytes, value);
}

bool IsBlock(const std::uint16_t* samples, std::uint16_t value) {
    return std::all_of(samples, samples + BlockBytes / sizeof(*samples),
                       [value](std::uint16_t sample) { return sample == value; });
}

bool IsQueuedBlock(std::size_t index, std::uint8_t value) {
    const auto first = queuedAudio.begin() + static_cast<std::ptrdiff_t>(index * BlockBytes);
    return std::all_of(first, first + static_cast<std::ptrdiff_t>(BlockBytes),
                       [value](std::uint8_t sample) { return sample == value; });
}
}

extern "C" std::uint64_t HostAudioInMuteState_nid_no_patch() { return 0; }
extern "C" int SDLCALL SDL_InitSubSystem(Uint32) { return 0; }
extern "C" int SDLCALL SDL_GetNumAudioDevices(int) { return 1; }
extern "C" const char* SDLCALL SDL_GetAudioDeviceName(int, int) { return "Backlog microphone"; }
extern "C" int SDLCALL SDL_GetDefaultAudioInfo(char** name, SDL_AudioSpec* spec, int capture) {
    if (capture != 1 || spec == nullptr) return -1;
    constexpr char DefaultName[] = "Backlog microphone";
    *name = static_cast<char*>(std::malloc(sizeof(DefaultName)));
    if (!*name) return -1;
    std::memcpy(*name, DefaultName, sizeof(DefaultName));
    return 0;
}
extern "C" void SDLCALL SDL_free(void* memory) { std::free(memory); }
extern "C" SDL_AudioDeviceID SDLCALL SDL_OpenAudioDevice(const char* name, int capture, const SDL_AudioSpec* desired,
                                                          SDL_AudioSpec* obtained, int) {
    if (capture != 1 || name == nullptr || std::string_view(name) != "Backlog microphone") return 0;
    *obtained = *desired;
    return CaptureDevice;
}
extern "C" void SDLCALL SDL_PauseAudioDevice(SDL_AudioDeviceID, int) {}
extern "C" void SDLCALL SDL_CloseAudioDevice(SDL_AudioDeviceID id) {
    if (id != CaptureDevice) throw std::runtime_error("closed the wrong capture device");
}
extern "C" SDL_AudioStatus SDLCALL SDL_GetAudioDeviceStatus(SDL_AudioDeviceID id) {
    return id == CaptureDevice ? SDL_AUDIO_PLAYING : SDL_AUDIO_STOPPED;
}
extern "C" Uint32 SDLCALL SDL_GetQueuedAudioSize(SDL_AudioDeviceID id) {
    return id == CaptureDevice ? static_cast<Uint32>(queuedAudio.size()) : 0;
}
extern "C" Uint32 SDLCALL SDL_DequeueAudio(SDL_AudioDeviceID id, void* dest, Uint32 length) {
    if (id != CaptureDevice) return 0;
    const auto count = std::min<std::size_t>(length, queuedAudio.size());
    std::memcpy(dest, queuedAudio.data(), count);
    queuedAudio.erase(queuedAudio.begin(), queuedAudio.begin() + static_cast<std::ptrdiff_t>(count));
    return static_cast<Uint32>(count);
}
extern "C" void SDLCALL SDL_ClearQueuedAudio(SDL_AudioDeviceID) { queuedAudio.clear(); }

int main() {
    const int port = sceAudioInOpen(1, 0, 0, 256, 48000, 2);
    Require(port > 0, "the backlog capture port did not open");

    for (std::uint8_t block = 1; block <= 7; ++block) EnqueueBlock(static_cast<std::uint8_t>(block * 0x11));
    std::array<std::uint16_t, BlockBytes / sizeof(std::uint16_t) + 2> guarded{};
    guarded.front() = 0x7bad;
    guarded.back() = 0x7bad;
    Require(sceAudioInInput(port, guarded.data() + 1) == 256, "the seven-block capture did not return one grain");
    Require(guarded.front() == 0x7bad && guarded.back() == 0x7bad && IsBlock(guarded.data() + 1, 0x4444),
            "the capture did not discard blocks one through three and return block four");
    Require(queuedAudio.size() == BlockBytes * 3 && IsQueuedBlock(0, 0x55) &&
            IsQueuedBlock(1, 0x66) && IsQueuedBlock(2, 0x77),
            "the capture did not retain blocks five through seven in the queue");

    queuedAudio.clear();
    for (std::uint8_t block = 1; block <= 4; ++block) EnqueueBlock(static_cast<std::uint8_t>(block * 0x11));
    Require(sceAudioInInput(port, guarded.data() + 1) == 256, "the four-block capture did not return one grain");
    Require(IsBlock(guarded.data() + 1, 0x1111) && queuedAudio.size() == BlockBytes * 3,
            "the exactly four-block queue was trimmed before capture");
    Require(sceAudioInClose(port) == 0, "the backlog capture port did not close");
    return 0;
}
