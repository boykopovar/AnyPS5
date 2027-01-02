#include "prx/libSceAudioOut/libSceAudioOut.hpp"
#include "SDL.h"
#include "prx/libSceAudioOut/include/AudioOutSdl.hpp"
#include "prx/libSceAudioOut/src/AudioOut2Internal.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;

constexpr char outputName[] = "Main speakers";
constexpr SDL_AudioDeviceID mainDevice = 10;
constexpr std::uint32_t grain = 1024;
constexpr std::uint32_t capacity = 4;
constexpr int answersAtOnce = 64;
constexpr int answersWhileFull = 400;
constexpr auto fullFor = std::chrono::milliseconds(100);
constexpr auto oneWaitPerAnswer = std::chrono::milliseconds(answersAtOnce);
bool outputPresent = true;
SDL_AudioSpec outputSpec{};

void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

struct Queue {
    AudioOut2ContextHandle handle = 0;
    AudioOut2Context* state = nullptr;

    explicit Queue(bool testClock = false) {
        AudioOut2ContextParam params{};
        Require(sceAudioOut2ContextResetParam(&params) == 0, "the context parameters were not reset");
        params.num_grains = grain;
        params.queue_depth = capacity - 1;
        Require(sceAudioOut2ContextCreate(&params, nullptr, 0, &handle) == 0, "the context was not created");
        state = reinterpret_cast<AudioOut2Context*>(handle);
        if (!testClock) return;
        std::lock_guard lock(state->lock);
        state->clockForTest = state->playHead;
    }

    ~Queue() {
        static_cast<void>(sceAudioOut2ContextDestroy(handle));
    }

    Queue(const Queue&) = delete;
    Queue& operator=(const Queue&) = delete;

    std::uint32_t Level() const {
        std::uint32_t level = capacity + 1;
        std::uint32_t available = capacity + 1;
        Require(sceAudioOut2ContextGetQueueLevel(handle, &level, &available) == 0 && level + available == capacity, "the queue level was not read");
        return level;
    }

    void Push() const {
        Require(sceAudioOut2ContextAdvance(handle) == 0 && sceAudioOut2ContextPush(handle, 0) == 0, "a grain was not queued");
    }

    void Fill() const {
        for (int pushed = 0; pushed < 16 && Level() != capacity; ++pushed) Push();
        Require(Level() == capacity, "the queue did not fill");
    }

    void RejectedPush() const {
        Require(sceAudioOut2ContextPush(handle, 0) == SCE_AUDIO_OUT2_ERROR_QUEUE_FULL, "a full queue took a grain");
    }

    int AnswersWhileFull() const {
        int answers = 0;
        for (const auto end = Clock::now() + fullFor; Clock::now() < end; ++answers) Require(Level() == capacity, "a full queue that nothing plays got room");
        return answers;
    }

    Clock::duration TimeOfAnswers(int count, std::uint32_t expected) const {
        const auto start = Clock::now();
        for (int answer = 0; answer < count; ++answer) Require(Level() == expected, "the level changed while it was asked for");
        return Clock::now() - start;
    }

    void PlayOneGrain() const {
        std::vector<float> played(static_cast<std::size_t>(grain) * AUDIO_OUT2_OUTPUT_CHANNELS);
        outputSpec.callback(outputSpec.userdata, reinterpret_cast<Uint8*>(played.data()), static_cast<int>(played.size() * sizeof(float)));
    }
};

template<typename Prepare>
Clock::duration FastestFullAnswers(const Queue& queue, Prepare prepare) {
    auto fastest = Clock::duration::max();
    for (int attempt = 0; attempt < 5; ++attempt) {
        prepare();
        fastest = std::min(fastest, queue.TimeOfAnswers(answersAtOnce, capacity));
    }
    return fastest;
}

void CheckFullQueueThatIsAskedAgainAndAgain() {
    const Queue queue;
    queue.Fill();
    Require(queue.AnswersWhileFull() <= answersWhileFull, "a thread that keeps asking for room in a full queue never waits");
    errno = 12345;
    Require(queue.Level() == capacity && errno == 12345, "the wait before an answer changed errno");
}

void CheckFirstAnswersAfterAChange() {
    const Queue queue;
    queue.Fill();
    Require(FastestFullAnswers(queue, [&] { queue.RejectedPush(); }) < oneWaitPerAnswer / 2, "the first answers after a push waited");
    Require(FastestFullAnswers(queue, [&] {
        static_cast<void>(queue.AnswersWhileFull());
        queue.RejectedPush();
    }) < oneWaitPerAnswer / 2, "a push did not end the waits before the answers");
}

void CheckRoomAfterAPlayedGrain() {
    const Queue queue;
    queue.Fill();
    static_cast<void>(queue.AnswersWhileFull());
    for (int played = 0; played < 64 && queue.Level() == capacity; ++played) queue.PlayOneGrain();
    const auto level = queue.Level();
    Require(level < capacity, "a played grain left no room in the queue");
    Require(queue.TimeOfAnswers(10 * answersAtOnce, level) < 5 * oneWaitPerAnswer, "a queue with room was not answered at once");
}

void CheckQueueWithoutAnOutput() {
    outputPresent = false;
    const Queue queue(true);
    outputPresent = true;
    queue.Fill();
    Require(queue.AnswersWhileFull() <= answersWhileFull, "a full queue without an output was asked without a wait");
    Require(FastestFullAnswers(queue, [&] { queue.RejectedPush(); }) < oneWaitPerAnswer / 2, "a push to a queue without an output did not end the waits");
    {
        std::lock_guard lock(queue.state->lock);
        *queue.state->clockForTest += std::chrono::milliseconds(30);
    }
    const auto level = queue.Level();
    Require(level < capacity, "a queue without an output did not play in real time");
    Require(queue.TimeOfAnswers(10 * answersAtOnce, level) < 5 * oneWaitPerAnswer, "a queue with room and without an output was not answered at once");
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
    outputSpec = *desired;
    *obtained = *desired;
    return mainDevice;
}
extern "C" void SDLCALL SDL_PauseAudioDevice(SDL_AudioDeviceID, int) {}
extern "C" void SDLCALL SDL_CloseAudioDevice(SDL_AudioDeviceID) {}
extern "C" SDL_AudioStatus SDLCALL SDL_GetAudioDeviceStatus(SDL_AudioDeviceID) { return SDL_AUDIO_PLAYING; }
extern "C" Uint32 SDLCALL SDL_GetQueuedAudioSize(SDL_AudioDeviceID) { return 0; }
extern "C" int SDLCALL SDL_QueueAudio(SDL_AudioDeviceID, const void*, Uint32) { return 0; }
extern "C" void SDLCALL SDL_ClearQueuedAudio(SDL_AudioDeviceID) {}

int main() {
    try {
        Require(sceAudioOut2Initialize() == 0, "AudioOut2 did not initialize");
        CheckFullQueueThatIsAskedAgainAndAgain();
        CheckFirstAnswersAfterAChange();
        CheckRoomAfterAPlayedGrain();
        CheckQueueWithoutAnOutput();
        std::puts("AudioOut2 full queue poll tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
