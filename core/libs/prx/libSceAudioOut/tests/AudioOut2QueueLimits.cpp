#include "prx/libSceAudioOut/libSceAudioOut.hpp"
#include "SDL.h"
#include "prx/libSceAudioOut/include/AudioOutSdl.hpp"
#include "prx/libSceAudioOut/src/AudioOut2Internal.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <stdexcept>

namespace {
constexpr char outputName[] = "Main speakers";
constexpr SDL_AudioDeviceID mainDevice = 10;
constexpr SDL_AudioDeviceID padDevice = 900;
bool outputPresent = true;
Uint32 padQueuedBytes = 0;
Uint32 padWrittenBytes = 0;

void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

void CheckNonBlockingPushWithoutARenderedGrain() {
    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0, "the context parameters were not reset");
    params.num_grains = 1024;
    params.queue_depth = 3;
    AudioOut2ContextHandle context = 0;
    Require(sceAudioOut2ContextCreate(&params, nullptr, 0, &context) == 0, "the context for pushes without a grain was not created");
    auto& state = *reinterpret_cast<AudioOut2Context*>(context);
    const auto level = [&] {
        std::uint32_t queued = 99;
        std::uint32_t available = 99;
        Require(sceAudioOut2ContextGetQueueLevel(context, &queued, &available) == 0 && queued + available == 4, "the level around a push without a grain was not read");
        return queued;
    };
    for (std::uint32_t expected = 0; expected < 4;) {
        Require(sceAudioOut2ContextAdvance(context) == 0 && sceAudioOut2ContextPush(context, 0) == 0, "a push of a rendered grain failed");
        const auto before = level();
        Require(before == expected || before == expected + 1, "a rendered grain did not count as one grain");
        expected = before;
        if (expected == 4) break;
        std::uint64_t pushes = 0;
        {
            std::lock_guard lock(state.lock);
            pushes = state.pushes;
        }
        Require(sceAudioOut2ContextPush(context, 0) == 0, "a non-blocking push without a rendered grain failed");
        std::lock_guard lock(state.lock);
        Require(state.pushes == pushes && state.advancedGrains.empty(), "a non-blocking push without a rendered grain queued one");
        Require(state.publishedQueueLevel.load() == before, "a non-blocking push without a rendered grain changed the level");
    }
    Require(sceAudioOut2ContextPush(context, 0) == SCE_AUDIO_OUT2_ERROR_QUEUE_FULL, "a non-blocking push without a rendered grain on a full queue was accepted");
    Require(sceAudioOut2ContextDestroy(context) == 0, "the context for pushes without a grain was not destroyed");
}

void CheckPadQueueLimitOfAnExtremeDepth() {
    constexpr std::uint32_t padFrameBytes = AUDIO_OUT2_PAD_CHANNELS * sizeof(float);
    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0, "the context parameters were not reset");
    params.num_grains = 1024;
    params.queue_depth = 0xFFFFFFFFu / (params.num_grains * padFrameBytes) - 1;
    AudioOut2ContextHandle context = 0;
    outputPresent = false;
    Require(sceAudioOut2ContextCreate(&params, nullptr, 0, &context) == 0, "the context of an extreme depth was not created");
    auto& state = *reinterpret_cast<AudioOut2Context*>(context);
    {
        std::lock_guard lock(state.lock);
        state.padDevice = padDevice;
        state.padFrames.assign(static_cast<std::size_t>(params.num_grains) * AUDIO_OUT2_PAD_CHANNELS, 0.0f);
    }
    padQueuedBytes = 4 * params.num_grains * padFrameBytes;
    padWrittenBytes = 0;
    Require(sceAudioOut2ContextPush(context, 0) == 0, "a push to the pad output failed");
    Require(padWrittenBytes == params.num_grains * padFrameBytes, "the pad output dropped a grain far below its limit");
    Require(sceAudioOut2ContextDestroy(context) == 0, "the context of an extreme depth was not destroyed");
    outputPresent = true;
}
}

int InitializeSdlAudio_nid_no_patch() { return 0; }
bool WasapiDefaultOutputAbsent_nid_no_patch() { return false; }
extern "C" Uint32 SDLCALL SDL_WasInit(Uint32) { return SDL_INIT_AUDIO; }
extern "C" int SDLCALL SDL_GetNumAudioDevices(int) { return 1; }
extern "C" const char* SDLCALL SDL_GetAudioDeviceName(int, int) { return outputName; }
extern "C" int SDLCALL SDL_GetAudioDeviceSpec(int, int, SDL_AudioSpec* spec) { *spec = {}; spec->channels = 2; return 0; }
extern "C" const char* SDLCALL SDL_GetCurrentAudioDriver() { return "wasapi"; }
extern "C" const char* SDLCALL SDL_GetError() { return "test error"; }
extern "C" int SDLCALL SDL_GetDefaultAudioInfo(char** name, SDL_AudioSpec*, int) {
    *name = static_cast<char*>(std::malloc(sizeof(outputName)));
    std::memcpy(*name, outputName, sizeof(outputName));
    return 0;
}
extern "C" void SDLCALL SDL_free(void* memory) { std::free(memory); }
extern "C" SDL_AudioDeviceID SDLCALL SDL_OpenAudioDevice(const char*, int, const SDL_AudioSpec* desired, SDL_AudioSpec* obtained, int) {
    if (!outputPresent) return 0;
    *obtained = *desired;
    return mainDevice;
}
extern "C" void SDLCALL SDL_PauseAudioDevice(SDL_AudioDeviceID, int) {}
extern "C" void SDLCALL SDL_CloseAudioDevice(SDL_AudioDeviceID) {}
extern "C" SDL_AudioStatus SDLCALL SDL_GetAudioDeviceStatus(SDL_AudioDeviceID) { return SDL_AUDIO_PLAYING; }
extern "C" Uint32 SDLCALL SDL_GetQueuedAudioSize(SDL_AudioDeviceID id) { return id == padDevice ? padQueuedBytes : 0; }
extern "C" int SDLCALL SDL_QueueAudio(SDL_AudioDeviceID id, const void*, Uint32 bytes) {
    if (id == padDevice) padWrittenBytes += bytes;
    return 0;
}
extern "C" void SDLCALL SDL_ClearQueuedAudio(SDL_AudioDeviceID) {}

int main() {
    try {
        Require(sceAudioOut2Initialize() == 0, "AudioOut2 did not initialize");
        CheckNonBlockingPushWithoutARenderedGrain();
        CheckPadQueueLimitOfAnExtremeDepth();
        std::puts("AudioOut2 queue limit tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
