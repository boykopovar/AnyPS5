#include "prx/libSceAudioOut/include/AudioOut.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libScePad/include/HostVolumeControl.hpp"
#include "SDL.h"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <cerrno>
#include <cstdint>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

std::array<std::int16_t, 256 * 2> queued;
int g_readHookHits = 0;

void ReadHook(std::uintptr_t, std::size_t) {
    ++g_readHookHits;
    errno = 99;
}

void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

}

int InitializeSdlAudio_nid_no_patch() { return 0; }
bool WasapiDefaultOutputAbsent_nid_no_patch() { return false; }
extern "C" Uint32 SDLCALL SDL_WasInit(Uint32) { return SDL_INIT_AUDIO; }
extern "C" int SDLCALL SDL_GetDefaultAudioInfo(char**, SDL_AudioSpec*, int) { return -1; }
extern "C" void SDLCALL SDL_free(void*) {}
extern "C" int SDLCALL SDL_GetNumAudioDevices(int) { return 1; }
extern "C" const char* SDLCALL SDL_GetAudioDeviceName(int, int) { return "Main speakers"; }
extern "C" int SDLCALL SDL_GetAudioDeviceSpec(int, int, SDL_AudioSpec* spec) {
    if (spec != nullptr) {
        *spec = {};
        spec->channels = 2;
    }
    return 0;
}
extern "C" const char* SDLCALL SDL_GetCurrentAudioDriver() { return "wasapi"; }
extern "C" const char* SDLCALL SDL_GetError() { return "test error"; }
extern "C" SDL_AudioDeviceID SDLCALL SDL_OpenAudioDevice(const char*, int, const SDL_AudioSpec* desired, SDL_AudioSpec* obtained, int) {
    if (obtained != nullptr && desired != nullptr) {
        *obtained = *desired;
    }
    return 7;
}
extern "C" void SDLCALL SDL_PauseAudioDevice(SDL_AudioDeviceID, int) {}
extern "C" Uint32 SDLCALL SDL_GetQueuedAudioSize(SDL_AudioDeviceID) { return 0; }
extern "C" int SDLCALL SDL_QueueAudio(SDL_AudioDeviceID, const void* data, Uint32 bytes) {
    Require(bytes == queued.size() * sizeof(queued.front()), "unexpected queued stereo data size");
    std::copy_n(static_cast<const std::int16_t*>(data), queued.size(), queued.begin());
    return 0;
}
extern "C" void SDLCALL SDL_ClearQueuedAudio(SDL_AudioDeviceID) {}
extern "C" void SDLCALL SDL_CloseAudioDevice(SDL_AudioDeviceID) {}
extern "C" SDL_AudioStatus SDLCALL SDL_GetAudioDeviceStatus(SDL_AudioDeviceID) { return SDL_AUDIO_PLAYING; }

int main() {
    constexpr int INVALID_PORT = -2144993277;
    constexpr int INVALID_POINTER = -2144993276;

    int vol[8] = {32768, 32768, 32768, 32768, 32768, 32768, 32768, 32768};
    Require(sceAudioOutSetVolume(-1, 1, vol) == INVALID_PORT, "invalid handle returns invalid port");
    Require(sceAudioOutSetVolume(0, 1, vol) == INVALID_PORT, "zero handle returns invalid port");
    Require(sceAudioOutSetVolume(999, 1, vol) == INVALID_PORT, "out of range handle returns invalid port");

    Require(sceAudioOutSetVolume(-1, 1, nullptr) == INVALID_POINTER, "null volume pointer returns invalid pointer");

    const int port = sceAudioOutOpen(0x10000000, 0, 0, 256, 48000, 1);
    Require(port > 0, "open valid port");
    Require(sceAudioOutSetVolume(port, 1, nullptr) == INVALID_POINTER, "null volume pointer on valid port returns invalid pointer");
    errno = 0;
    Require(sceAudioOutSetVolume(port, 1, reinterpret_cast<int*>(0x10)) == INVALID_POINTER, "an unreadable volume pointer is rejected");
    Require(errno == 0, "copy failure preserves errno");
    Require(sceAudioOutSetVolume(port, 1, vol) == 0, "valid port and volume returns success");
    constexpr int INVALID_VOLUME = -2144993271;
    int zero[8] = {};
    Require(sceAudioOutSetVolume(port, 0xff, zero) == 0, "volume 0 is accepted");
    Require(sceAudioOutSetVolume(port, 0xff, vol) == 0, "volume 32768 is accepted");
    constexpr int INVALID_CHANNEL_FLAG = -2144993261;
    Require(sceAudioOutSetVolume(port, 0x0, vol) == INVALID_CHANNEL_FLAG, "a flag without a channel bit returns the invalid flag code");
    Require(sceAudioOutSetVolume(port, 0x100, vol) == INVALID_CHANNEL_FLAG, "a flag with only a bit above the eight channels returns the invalid flag code");
    Require(sceAudioOutSetVolume(port, 0x3, vol) == 0, "flag 0x3 is accepted");
    Require(sceAudioOutSetVolume(port, 0x4, vol) == 0, "flag 0x4 is accepted");
    for (const int bad : {32769, 65535, -1, -32768}) {
        int badVol[8] = {bad, bad, bad, bad, bad, bad, bad, bad};
        Require(sceAudioOutSetVolume(port, 0xff, badVol) == INVALID_VOLUME, "volume outside 0..32768 returns invalid volume");
    }

    int distinctVol[8] = {16384, 32768, 0, 0, 0, 0, 0, 0};
    Require(sceAudioOutSetVolume(port, 0x3, distinctVol) == 0, "set distinct stereo volume");
    std::array<std::int16_t, 256 * 2> samples;
    samples.fill(1000);
    Require(sceAudioOutOutput(port, samples.data()) == 256, "render baseline output");
    const auto baseline = queued;

#ifdef _WIN32
    SYSTEM_INFO sysInfo{};
    GetSystemInfo(&sysInfo);
    const std::size_t pageSize = sysInfo.dwPageSize;
    auto* const guarded = static_cast<char*>(VirtualAlloc(nullptr, 2 * pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(guarded != nullptr, "allocate guard pages");
    DWORD oldProtect = 0;
    Require(VirtualProtect(guarded + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0, "protect unreadable page");
#else
    const long rawPageSize = sysconf(_SC_PAGESIZE);
    Require(rawPageSize > 0, "query page size");
    const std::size_t pageSize = static_cast<std::size_t>(rawPageSize);
    auto* const guarded = static_cast<char*>(mmap(nullptr, 2 * pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(guarded != MAP_FAILED, "allocate guard pages");
    Require(mprotect(guarded + pageSize, pageSize, PROT_NONE) == 0, "protect unreadable page");
#endif
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ReadHook);
    int* const partialVol = reinterpret_cast<int*>(guarded + pageSize) - 1;
    partialVol[0] = 0;
    g_readHookHits = 0;
    errno = 71;
    Require(sceAudioOutSetVolume(port, 0x3, partialVol) == INVALID_POINTER, "partial array across guard page fails");
    Require(g_readHookHits > 0 && errno == 71, "partial failure preserves errno");
    Require(sceAudioOutOutput(port, samples.data()) == 256 && queued == baseline, "failed copy leaves gains unchanged");

    int invalidRangeVol[8] = {8192, 40000, 0, 0, 0, 0, 0, 0};
    Require(sceAudioOutSetVolume(port, 0x3, invalidRangeVol) == INVALID_VOLUME, "out of range second channel is rejected");
    Require(sceAudioOutOutput(port, samples.data()) == 256 && queued == baseline, "range failure leaves gains unchanged");

    partialVol[0] = 8192;
    Require(sceAudioOutSetVolume(port, 0x1, partialVol) == 0, "sparse single-channel flag reads only first channel");
    Require(sceAudioOutOutput(port, samples.data()) == 256 && queued != baseline, "sparse single-channel volume applies gain");
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
#ifdef _WIN32
    Require(VirtualFree(guarded, 0, MEM_RELEASE) != 0, "free guard pages");
#else
    Require(munmap(guarded, 2 * pageSize) == 0, "free guard pages");
#endif

    Require(sceAudioOutClose(port) == 0, "close port");
    Require(sceAudioOutSetVolume(port, 1, vol) == -2144993279, "closed port returns the closed-port code");

    Require(HostVolumeApply_nid_no_patch(HostVolumeCommand::ToggleMute, nullptr), "mute host output");
    const int mutedPort = sceAudioOutOpen(0x10000000, 0, 0, 256, 48000, 1);
    Require(mutedPort > 0, "open a new output port while muted");
    queued.fill(1);
    Require(sceAudioOutOutput(mutedPort, samples.data()) == 256, "submit the first muted output block");
    Require(std::all_of(queued.begin(), queued.end(), [](auto sample) { return sample == 0; }), "a new port must stay muted from the first sample");
    Require(sceAudioOutClose(mutedPort) == 0, "close muted output port");

    std::puts("audio out set volume validation: PASS");
}
