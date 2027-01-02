#include "prx/libSceAudioOut/libSceAudioOut.hpp"
#include "SDL.h"
#include "prx/libSceAudioOut/include/AudioOutSdl.hpp"
#include "prx/libSceAudioOut/src/AudioOut2Internal.hpp"
#include "prx/libScePad/include/HostVolumeControl.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

SDL_AudioCallback mainCallback = nullptr;
void* mainCallbackUserdata = nullptr;
int deviceCloseCount = 0;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void CheckFirstCallbackGain() {
    for (const auto [volume, expected] : {std::pair{0, 0.0f}, std::pair{50, 0.125f}, std::pair{100, 0.5f}}) {
        const auto setting = std::to_string(volume);
        HostVolumeConfigure_nid_no_patch(setting.c_str(), nullptr);
        AudioOut2ContextParam params{};
        Require(sceAudioOut2ContextResetParam(&params) == 0, "host gain context parameters were not reset");
        AudioOut2ContextHandle handle = 0;
        Require(sceAudioOut2ContextCreate(&params, nullptr, 0, &handle) == 0, "host gain context was not created");
        auto& context = *reinterpret_cast<AudioOut2Context*>(handle);
        Require(mainCallback != nullptr && mainCallbackUserdata == &context, "the fake SDL device did not retain the context callback");
        {
            std::lock_guard lock(context.lock);
            context.priming = false;
            context.output.assign(512, 0.5f);
        }
        std::array<float, 512> output{};
        mainCallback(mainCallbackUserdata, reinterpret_cast<Uint8*>(output.data()), static_cast<int>(output.size() * sizeof(float)));
        for (const float sample : output) Require(sample == expected, "the first callback did not use the configured host gain");

        if (volume == 100) {
            HostVolumeConfigure_nid_no_patch("0", nullptr);
            {
                std::lock_guard lock(context.lock);
                context.priming = false;
                context.output.assign(512, 0.5f);
            }
            mainCallback(mainCallbackUserdata, reinterpret_cast<Uint8*>(output.data()), static_cast<int>(output.size() * sizeof(float)));
            Require(output.front() < 0.5f && output.front() > output.back(), "a later mute did not ramp down from the current gain");
        }
        Require(sceAudioOut2ContextDestroy(handle) == 0, "the host gain context was not destroyed");
    }
    HostVolumeConfigure_nid_no_patch("100", nullptr);
}

}

int InitializeSdlAudio_nid_no_patch() { return 0; }
bool WasapiDefaultOutputAbsent_nid_no_patch() { return false; }

extern "C" Uint32 SDLCALL SDL_WasInit(Uint32) { return SDL_INIT_AUDIO; }
extern "C" int SDLCALL SDL_GetNumAudioDevices(int capture) { return capture == 0 ? 1 : 0; }
extern "C" const char* SDLCALL SDL_GetAudioDeviceName(int, int) { return "Main speakers"; }
extern "C" int SDLCALL SDL_GetAudioDeviceSpec(int, int, SDL_AudioSpec* spec) { *spec = {}; spec->channels = 2; return 0; }
extern "C" const char* SDLCALL SDL_GetCurrentAudioDriver() { return "wasapi"; }
extern "C" const char* SDLCALL SDL_GetError() { return "test error"; }
extern "C" int SDLCALL SDL_GetDefaultAudioInfo(char** name, SDL_AudioSpec* spec, int capture) {
    if (capture != 0 || spec == nullptr) return -1;
    constexpr char output[] = "Main speakers";
    *name = static_cast<char*>(std::malloc(sizeof(output)));
    std::memcpy(*name, output, sizeof(output));
    return 0;
}
extern "C" void SDLCALL SDL_free(void* memory) { std::free(memory); }
extern "C" SDL_AudioDeviceID SDLCALL SDL_OpenAudioDevice(const char* name, int capture, const SDL_AudioSpec* desired, SDL_AudioSpec* obtained, int) {
    Require(capture == 0 && name != nullptr && std::string(name) == "Main speakers", "the main output was not opened");
    *obtained = *desired;
    mainCallback = desired->callback;
    mainCallbackUserdata = desired->userdata;
    return 42;
}
extern "C" void SDLCALL SDL_PauseAudioDevice(SDL_AudioDeviceID, int) {}
extern "C" SDL_AudioStatus SDLCALL SDL_GetAudioDeviceStatus(SDL_AudioDeviceID) { return SDL_AUDIO_PLAYING; }
extern "C" Uint32 SDLCALL SDL_GetQueuedAudioSize(SDL_AudioDeviceID) { return 0; }
extern "C" int SDLCALL SDL_QueueAudio(SDL_AudioDeviceID, const void*, Uint32) { return 0; }
extern "C" void SDLCALL SDL_ClearQueuedAudio(SDL_AudioDeviceID) {}
extern "C" void SDLCALL SDL_CloseAudioDevice(SDL_AudioDeviceID) { ++deviceCloseCount; }

int main() try {
#ifdef _WIN32
    _putenv_s("ANYPS5_AUDIO_DEVICE", "");
#else
    unsetenv("ANYPS5_AUDIO_DEVICE");
#endif
    Require(sceAudioOut2Initialize() == 0, "AudioOut2 did not initialize");
    CheckFirstCallbackGain();
    Require(deviceCloseCount == 3, "a host gain context device was not closed exactly once");
    std::puts("AudioOut2 initial host gain tests passed");
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
