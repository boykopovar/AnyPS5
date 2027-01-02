#include "prx/libSceAudioOut/libSceAudioOut.hpp"
#include "SDL.h"
#include "prx/libSceAudioOut/include/AudioOutSdl.hpp"
#include "prx/libSceAudioOut/src/AudioOut2Internal.hpp"
#include "prx/libScePad/include/HostVolumeControl.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {
constexpr const char* outputs[] = {"Main speakers", "USB headset"};
const char* defaultName = outputs[0];
std::string openedName;
SDL_AudioDeviceID device = 0;
constexpr SDL_AudioDeviceID padTestDevice = 99;
int padQueueWrites = 0;
int failPadQueueWrite = 0;
Uint32 padQueuedBytes = 0;
int padDeviceCloses = 0;
int padQueueClears = 0;
bool unplugged = false;
bool useTestClock = false;
int opened = 0;
int closed = 0;
int failNextOpens = 0;
int failedOpens = 0;
bool failDefaultInfo = false;
bool allowUnnamedOpen = false;
int defaultInfoQueries = 0;
std::chrono::milliseconds failDelay{0};
std::chrono::steady_clock::time_point lastOpen{};
SDL_AudioSpec outputSpec{};
std::chrono::steady_clock::time_point lastFailedOpen{};

void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

bool SecondPassedSince(std::chrono::steady_clock::time_point stamp) {
    return std::chrono::steady_clock::now() - stamp >= std::chrono::seconds(1);
}

int CreateWithTestClock(AudioOut2ContextParam& params, AudioOut2ContextHandle& context) {
    useTestClock = true;
    const auto result = sceAudioOut2ContextCreate(&params, nullptr, 0, &context);
    useTestClock = false;
    return result;
}

void AdvanceClock(AudioOut2ContextHandle context, std::chrono::milliseconds elapsed) {
    auto& state = *reinterpret_cast<AudioOut2Context*>(context);
    std::lock_guard lock(state.lock);
    *state.clockForTest += elapsed;
}

void CheckUnnamedOutputResumesTracking() {
    defaultName = outputs[0];
    failDefaultInfo = true;
    allowUnnamedOpen = true;
    const int openedBefore = opened;
    const int closedBefore = closed;
    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0, "the context parameters were not reset");
    params.queue_depth = 4;
    AudioOut2ContextHandle context = 0;
    Require(CreateWithTestClock(params, context) == 0,
            "the context with an unnamed default output was not created");
    Require(opened == openedBefore + 1 && openedName.empty(),
            "the unnamed default output did not open with a null device name");
    allowUnnamedOpen = false;

    const int initialLookups = defaultInfoQueries;
    AdvanceClock(context, std::chrono::milliseconds(999));
    Require(sceAudioOut2ContextPush(context, 0) == 0 && defaultInfoQueries == initialLookups,
            "the unresolved default output name was queried before the first deadline");
    AdvanceClock(context, std::chrono::milliseconds(1));
    Require(sceAudioOut2ContextPush(context, 0) == 0 && opened == openedBefore + 1 &&
            defaultInfoQueries == initialLookups + 1,
            "the context did not retry an unresolved default output name");
    failDefaultInfo = false;
    AdvanceClock(context, std::chrono::milliseconds(1000));
    Require(sceAudioOut2ContextPush(context, 0) == 0 && opened == openedBefore + 1 &&
            defaultInfoQueries == initialLookups + 2,
            "discovering the default output name reopened the healthy device");
    Require(sceAudioOut2ContextPush(context, 0) == 0 && opened == openedBefore + 1,
            "the recovered default output name was not retained");

    defaultName = outputs[1];
    AdvanceClock(context, std::chrono::milliseconds(1000));
    Require(sceAudioOut2ContextPush(context, 0) == 0 && opened == openedBefore + 2 &&
            closed == closedBefore + 1 && openedName == outputs[1],
            "the unnamed-started context did not follow a later default output change");
    Require(sceAudioOut2ContextPush(context, 0) == 0 && opened == openedBefore + 2,
            "the context reopened repeatedly after following the new default");
    Require(sceAudioOut2ContextDestroy(context) == 0 && closed == closedBefore + 2,
            "the unnamed-started context did not destroy its current output");
    failDefaultInfo = false;
    allowUnnamedOpen = false;
    defaultName = outputs[0];
}

void CheckOutputThatAppearsLater() {
    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0, "the context parameters were not reset");
    params.queue_depth = 64;
    AudioOut2ContextHandle context = 0;
    failNextOpens = 1000;
    Require(CreateWithTestClock(params, context) == 0 && failedOpens == 1 && opened == 0, "a context without an output was not created");
    for (int push = 0; push < 32; ++push) Require(sceAudioOut2ContextPush(context, 0) == 0, "a push without an output failed");
    std::uint32_t level = 0;
    std::uint32_t available = 0;
    Require(sceAudioOut2ContextGetQueueLevel(context, &level, &available) == 0 && level == 32 && available == 33,
            "a context without an output did not report the grains it was pushed");
    Require(failedOpens == 1, "the first open was retried within a second");
    failNextOpens = 0;
    AdvanceClock(context, std::chrono::milliseconds(1000));
    Require(sceAudioOut2ContextPush(context, 0) == 0, "a push after an output appeared failed");
    Require(opened == 1 && openedName == "Main speakers", "a context created without an output did not open one that appeared later");
    Require(sceAudioOut2ContextDestroy(context) == 0 && closed == 1, "the output that appeared later was not closed with its context");
    opened = closed = failedOpens = 0;
}

struct PendingPush {
    std::atomic<bool> detached{false};
    std::atomic<bool> done{false};
    std::atomic<int> result{-1};
};

std::shared_ptr<PendingPush> StartPush(AudioOut2ContextHandle context) {
    auto pending = std::make_shared<PendingPush>();
    std::thread([pending, context] {
        pending->detached.wait(false);
        pending->result = sceAudioOut2ContextPush(context, 1);
        pending->done = true;
    }).detach();
    pending->detached = true;
    pending->detached.notify_one();
    return pending;
}

void AwaitPush(const std::shared_ptr<PendingPush>& pending, const char* message) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!pending->done && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    if (!pending->done) {
        std::fprintf(stderr, "%s\n", message);
        std::fflush(stderr);
        std::_Exit(1);
    }
    Require(pending->result == 0, message);
}

void CheckAdvancesBeforeFirstOutput() {
    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0, "the context parameters were not reset");
    params.queue_depth = 4;
    AudioOut2ContextHandle context = 0;
    failNextOpens = 1000;
    Require(CreateWithTestClock(params, context) == 0 && failedOpens == 1 && opened == 0, "the first open did not fail");
    const auto checkLevel = [&](std::uint32_t expected) {
        std::uint32_t level = 0;
        std::uint32_t available = 0;
        Require(sceAudioOut2ContextGetQueueLevel(context, &level, &available) == 0 && level == expected && available == 5 - expected,
                "the queue did not count completed grains before the first output opened");
    };
    checkLevel(0);
    for (int i = 0; i < 5; ++i) Require(sceAudioOut2ContextAdvance(context) == 0, "an advance before the first output failed");
    checkLevel(5);
    AwaitPush(StartPush(context), "the first completed grain was not pushed");
    checkLevel(5);
    AdvanceClock(context, std::chrono::milliseconds(100));
    checkLevel(4);
    for (int i = 0; i < 4; ++i) AwaitPush(StartPush(context), "a remaining completed grain was not pushed");
    AdvanceClock(context, std::chrono::milliseconds(100));
    checkLevel(0);
    AwaitPush(StartPush(context), "a push without an advance blocked before the first output opened");
    checkLevel(1);

    Require(sceAudioOut2ContextAdvance(context) == 0 && sceAudioOut2ContextAdvance(context) == 0, "the advances before retry failed");
    failNextOpens = 0;
    AdvanceClock(context, std::chrono::milliseconds(1000));
    AwaitPush(StartPush(context), "the push that opened the output blocked");
    Require(opened == 1, "the first output did not open on retry");
    Require(sceAudioOut2ContextAdvance(context) == 0, "the advance after retry failed");
    AwaitPush(StartPush(context), "the second grain from before retry was lost");
    AwaitPush(StartPush(context), "the last push waited for an extra advance");
    Require(sceAudioOut2ContextDestroy(context) == 0 && closed == 1, "the output was not closed");
    opened = closed = failedOpens = 0;
}

void CheckAdvancedPushWithoutOutput() {
    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0, "the context parameters were not reset");
    params.queue_depth = 64;
    AudioOut2ContextHandle context = 0;
    Require(CreateWithTestClock(params, context) == 0 && opened == 5, "the advanced context did not open the output");
    Require(sceAudioOut2ContextAdvance(context) == 0, "the first advance failed");
    AwaitPush(StartPush(context), "a blocking push after an advance did not return");
    auto waiting = StartPush(context);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Require(!waiting->done, "a blocking push with the output open did not wait for the next advance");
    Require(sceAudioOut2ContextAdvance(context) == 0, "an advance for a waiting push failed");
    AwaitPush(waiting, "a blocking push with the output open did not return after the next advance");
    unplugged = true;
    failNextOpens = 1;
    failDelay = std::chrono::milliseconds(0);
    for (int frame = 0; frame < 3; ++frame) {
        Require(sceAudioOut2ContextAdvance(context) == 0, "an advance without an output failed");
        AwaitPush(StartPush(context), "a blocking push in advanced mode hung after the output could not be reopened");
    }
    Require(failedOpens == 2 && closed == 5 && opened == 5,
            "the advanced context did not try to reopen the stopped output");
    AdvanceClock(context, std::chrono::milliseconds(1000));
    Require(sceAudioOut2ContextAdvance(context) == 0, "an advance before the retry failed");
    AwaitPush(StartPush(context), "a blocking push in advanced mode hung on the push that reopened the output");
    Require(opened == 6 && failedOpens == 2, "the advanced context did not retry the failed reopen");
    waiting = StartPush(context);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Require(!waiting->done, "a blocking push to the reopened output did not wait for the next advance");
    Require(sceAudioOut2ContextAdvance(context) == 0, "an advance on the reopened output failed");
    AwaitPush(waiting, "a blocking push to the reopened output did not return after the next advance");
    Require(sceAudioOut2ContextDestroy(context) == 0 && closed == 6, "the reopened output was not closed with its context");
}

void CheckAdvancesWithoutOutputStayBounded() {
    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0, "the context parameters were not reset");
    params.queue_depth = 4;
    AudioOut2ContextHandle context = 0;
    unplugged = false;
    Require(sceAudioOut2ContextCreate(&params, nullptr, 0, &context) == 0, "the bounded context was not created");
    Require(sceAudioOut2ContextAdvance(context) == 0, "the first advance of the bounded context failed");
    AwaitPush(StartPush(context), "a blocking push to the bounded context did not return");
    unplugged = true;
    failNextOpens = 1000;
    Require(sceAudioOut2ContextAdvance(context) == 0, "an advance before the output went away failed");
    AwaitPush(StartPush(context), "a blocking push after the output went away did not return");
    for (int advance = 0; advance < 12; ++advance)
        Require(sceAudioOut2ContextAdvance(context) == 0, "an advance without an output failed");
    for (std::uint32_t push = 0; push < params.queue_depth + 1; ++push)
        AwaitPush(StartPush(context), "a blocking push did not take a grain advanced without an output");
    auto waiting = StartPush(context);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Require(!waiting->done, "advances without an output kept more grains than the queue holds");
    Require(sceAudioOut2ContextAdvance(context) == 0, "an advance for the waiting push failed");
    AwaitPush(waiting, "a blocking push without an output did not return after the next advance");
    failNextOpens = 0;
    Require(sceAudioOut2ContextDestroy(context) == 0, "the bounded context was not destroyed");
}

void SetRequestedOutput(const char* name) {
#ifdef _WIN32
    _putenv_s("ANYPS5_AUDIO_DEVICE", name);
#else
    setenv("ANYPS5_AUDIO_DEVICE", name, 1);
#endif
}

void CheckRequestedOutput(const char* requested, const char* first, const char* afterDefaultChange) {
    SetRequestedOutput(requested);
    defaultName = outputs[0];
    unplugged = false;
    const int openedBefore = opened;
    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0, "the context parameters were not reset");
    params.queue_depth = 4;
    AudioOut2ContextHandle context = 0;
    Require(CreateWithTestClock(params, context) == 0, "the context for a requested output was not created");
    Require(opened == openedBefore + 1 && openedName == first, "the context did not open the output ANYPS5_AUDIO_DEVICE selects");
    defaultName = "TV";
    AdvanceClock(context, std::chrono::milliseconds(1000));
    Require(sceAudioOut2ContextPush(context, 0) == 0, "a push to a requested output failed");
    Require(openedName == afterDefaultChange && opened == openedBefore + (openedName == first ? 1 : 2), "the context did not keep to the output ANYPS5_AUDIO_DEVICE selects");
    Require(sceAudioOut2ContextDestroy(context) == 0, "the context for a requested output was not destroyed");
}

void CheckRequestedOutputRetriesItsFirstOpen() {
    SetRequestedOutput(outputs[1]);
    defaultName = outputs[0];
    unplugged = false;
    failNextOpens = 1;
    failDelay = std::chrono::milliseconds(0);
    const int openedBefore = opened;
    const int failedBefore = failedOpens;
    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0, "the context parameters were not reset");
    params.queue_depth = 64;
    AudioOut2ContextHandle context = 0;
    Require(CreateWithTestClock(params, context) == 0, "the context for a busy requested output was not created");
    Require(failedOpens == failedBefore + 1 && opened == openedBefore, "the context did not try the requested output first");
    for (std::uint32_t push = 0; push < params.queue_depth; ++push) Require(sceAudioOut2ContextPush(context, 0) == 0, "a push without the requested output failed");
    std::uint32_t level = 0;
    std::uint32_t available = 0;
    Require(sceAudioOut2ContextGetQueueLevel(context, &level, &available) == 0 && level > 0, "a context waiting for the requested output reported an empty queue");
    AdvanceClock(context, std::chrono::milliseconds(1000));
    Require(sceAudioOut2ContextPush(context, 0) == 0, "a push a second after the failed first open failed");
    Require(opened == openedBefore + 1 && openedName == outputs[1], "the context did not retry the requested output after its first open failed");
    Require(sceAudioOut2ContextDestroy(context) == 0, "the context for a busy requested output was not destroyed");
}

void CheckMuteBeforeReopen() {
    SetRequestedOutput("");
    defaultName = outputs[0];
    HostVolumeConfigure_nid_no_patch("100", nullptr);
    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0, "the context parameters were not reset");
    params.queue_depth = 16;
    AudioOut2ContextHandle context = 0;
    Require(sceAudioOut2ContextCreate(&params, nullptr, 0, &context) == 0, "the playback context was not created");
    auto& state = *reinterpret_cast<AudioOut2Context*>(context);
    const auto first = device;
    const auto samples = static_cast<std::size_t>(outputSpec.samples) * outputSpec.channels;
    Require(samples != 0 && outputSpec.format == AUDIO_F32SYS, "expected a float output buffer");
    {
        std::lock_guard lock(state.lock);
        state.output.assign(2 * samples, 0.25f);
        state.priming = false;
    }
    const auto checkPlayback = [&](float expected, const char* message) {
        Require(outputSpec.callback && outputSpec.userdata == &state, "the output callback was not installed");
        std::vector<float> buffer(samples, -1.0f);
        outputSpec.callback(outputSpec.userdata, reinterpret_cast<Uint8*>(buffer.data()), static_cast<int>(buffer.size() * sizeof(float)));
        for (float sample : buffer) Require(sample == expected, message);
    };
    checkPlayback(0.25f, "the original output did not play the queued samples");
    Require(HostVolumeApply_nid_no_patch(HostVolumeCommand::ToggleMute, nullptr), "mute failed");
    unplugged = true;
    Require(sceAudioOut2ContextPush(context, 0) == 0 && device != first, "the stopped output was not replaced");
    {
        std::lock_guard lock(state.lock);
        Require(state.output.size() >= samples && state.output.front() == 0.25f, "the replacement lost the queued samples");
    }
    checkPlayback(0.0f, "the first callback on the replacement output played audio after mute");
    Require(sceAudioOut2ContextDestroy(context) == 0, "the playback context was not destroyed");
    HostVolumeConfigure_nid_no_patch(nullptr, nullptr);
}

void CheckDrainedOutputAfterRetry(bool advanced, bool partial) {
    SetRequestedOutput("");
    defaultName = outputs[0];
    unplugged = false;
    failNextOpens = 0;
    failDelay = std::chrono::milliseconds(0);
    HostVolumeConfigure_nid_no_patch("100", nullptr);
    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0, "the context parameters were not reset");
    params.num_grains = partial ? 12000 : 1024;
    params.queue_depth = 8;
    AudioOut2ContextHandle context = 0;
    Require(CreateWithTestClock(params, context) == 0, "the playback context was not created");
    const auto firstDevice = device;
    AudioOut2PortParam config{};
    config.data_format = 2u << 8;
    config.sampling_freq = 48000;
    AudioOut2PortHandle port = 0;
    Require(sceAudioOut2PortCreate(context, &config, &port) == 0, "the stereo port was not created");
    const auto push = [&](const void* data) {
        const AudioOut2Attribute attribute{0, 0, &data, sizeof(data)};
        Require(sceAudioOut2PortSetAttributes(port, &attribute, 1) == 0, "the source was not set");
        if (advanced) Require(sceAudioOut2ContextAdvance(context) == 0, "the source was not advanced");
        Require(sceAudioOut2ContextPush(context, 0) == 0, "the source was not pushed");
    };
    const std::vector<float> oldAudio(params.num_grains * 2, 0.5f);
    const std::vector<float> newAudio(params.num_grains * 2, -0.5f);
    for (int i = 0; i < 4; ++i) push(oldAudio.data());
    if (partial) {
        push(newAudio.data());
        push(newAudio.data());
    }
    unplugged = true;
    failNextOpens = 1;
    push(oldAudio.data());
    Require(failNextOpens == 0 && unplugged, "the output did not go away");
    AdvanceClock(context, std::chrono::milliseconds(1000));
    std::uint32_t level = 0;
    Require(sceAudioOut2ContextGetQueueLevel(context, &level, nullptr) == 0 && level == (partial ? 3u : 0u),
            "the silent queue did not drain as expected");
    for (int i = 0; i < 3; ++i) push(partial ? oldAudio.data() : newAudio.data());
    Require(device != firstDevice && outputSpec.callback, "the replacement device did not open");
    Require(sceAudioOut2ContextGetQueueLevel(context, &level, nullptr) == 0, "the recovered queue level was not read");
    std::vector<float> played(static_cast<std::size_t>(outputSpec.samples) * outputSpec.channels);
    outputSpec.callback(outputSpec.userdata, reinterpret_cast<Uint8*>(played.data()), static_cast<int>(played.size() * sizeof(float)));
    for (float sample : played) Require(sample == -0.25f, "the replacement output did not start with the first unplayed sample");
    Require(level == (partial ? 4u : 1u), "the replacement output miscounted the remaining grains");
    Require(sceAudioOut2PortDestroy(port) == 0, "the stereo port was not destroyed");
    Require(sceAudioOut2ContextDestroy(context) == 0, "the playback context was not destroyed");
    HostVolumeConfigure_nid_no_patch(nullptr, nullptr);
}

void CheckLongQueueFillsToItsDepth(bool advanced) {
    SetRequestedOutput("");
    defaultName = outputs[0];
    unplugged = false;
    failNextOpens = 0;
    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0, "the context parameters were not reset");
    params.num_grains = 1024;
    params.queue_depth = 16;
    AudioOut2ContextHandle context = 0;
    Require(sceAudioOut2ContextCreate(&params, nullptr, 0, &context) == 0, "the context with a long queue was not created");
    int accepted = 0;
    int result = 0;
    while (accepted < 40) {
        if (advanced) Require(sceAudioOut2ContextAdvance(context) == 0, "an advance of the long queue failed");
        result = sceAudioOut2ContextPush(context, 0);
        if (result != 0) break;
        ++accepted;
    }
    std::uint32_t level = 0;
    std::uint32_t available = 0;
    Require(sceAudioOut2ContextGetQueueLevel(context, &level, &available) == 0, "the level of the long queue was not read");
    auto& state = *reinterpret_cast<AudioOut2Context*>(context);
    std::uint64_t dropped = 0;
    {
        std::lock_guard lock(state.lock);
        dropped = state.dropped;
    }
    std::printf("long queue, advanced %d: accepted %d, result 0x%08x, level %u, available %u, dropped %llu\n", advanced ? 1 : 0, accepted,
        static_cast<unsigned>(result), level, available, static_cast<unsigned long long>(dropped));
    std::fflush(stdout);
    Require(dropped == 0, "a queue longer than 250 ms dropped grains it had accepted");
    Require(result == SCE_AUDIO_OUT2_ERROR_QUEUE_FULL && level == 17 && available == 0, "a queue longer than 250 ms did not fill up");
    Require(sceAudioOut2ContextDestroy(context) == 0, "the context with a long queue was not destroyed");
}

void CheckPadQueueFailure(int failedWrite) {
    AudioOut2ContextParam params{};
    Require(sceAudioOut2ContextResetParam(&params) == 0, "pad queue failure context parameters were not reset");
    params.queue_depth = 4;
    AudioOut2ContextHandle context = 0;
    Require(sceAudioOut2ContextCreate(&params, nullptr, 0, &context) == 0, "pad queue failure context was not created");
    AudioOut2PortParam portParams{};
    portParams.port_type = AUDIO_OUT2_PORT_TYPE_PAD_SPEAKER;
    portParams.data_format = 2u << 8;
    portParams.sampling_freq = AUDIO_OUT2_SAMPLE_RATE;
    AudioOut2PortHandle port = 0;
    Require(sceAudioOut2PortCreate(context, &portParams, &port) == 0, "pad speaker port was not created");
    std::array<float, 512> samples{};
    samples.fill(0.25f);
    const void* data = samples.data();
    const AudioOut2Attribute attribute{0, 0, &data, sizeof(data)};
    Require(sceAudioOut2PortSetAttributes(port, &attribute, 1) == 0, "pad speaker samples were not set");

    auto& state = *reinterpret_cast<AudioOut2Context*>(context);
    {
        std::lock_guard lock(state.lock);
        state.padDevice = padTestDevice;
        state.hasPadDevice.store(true, std::memory_order_release);
        state.padLayout = AudioOut2PadLayoutForDriver("wasapi");
        state.advancedMode = true;
        state.advancedGrains.emplace_back();
    }
    padQueueWrites = 0;
    failPadQueueWrite = failedWrite;
    padQueuedBytes = failedWrite == 0 ? UINT32_MAX : 0;
    padDeviceCloses = 0;
    padQueueClears = 0;
    Require(sceAudioOut2ContextPush(context, 0) == 0, "the rejected pad grain made its push fail");
    if (failedWrite == 0) {
        Require(padQueueWrites == 0 && !state.padQueueFailed, "backlog throttling was treated as a failed route");
        {
            std::lock_guard lock(state.lock);
            state.advancedGrains.emplace_back();
        }
        Require(sceAudioOut2ContextPush(context, 0) == 0 && state.padDevice == padTestDevice && padDeviceCloses == 0,
                "backlog throttling retired a healthy controller route");
    } else {
        Require(padQueueWrites == failedWrite && state.padQueueFailed, "the failed cushion or payload write was not recorded");

        {
            std::lock_guard lock(state.lock);
            state.advancedGrains.emplace_back();
        }
        Require(sceAudioOut2ContextPush(context, 0) == 0, "the push after a rejected pad write failed");
        Require(state.padDevice == 0 && padDeviceCloses == 1 && padQueueClears == 1,
                "the rejected controller route was not retired exactly once");
        Require(padQueueWrites == failedWrite && state.mix[0] != 0.0f,
                "the next grain did not use the speaker fallback route");
    }
    Require(sceAudioOut2PortDestroy(port) == 0 && sceAudioOut2ContextDestroy(context) == 0,
            "the pad queue failure fixture did not clean up");
    failPadQueueWrite = 0;
}
}

int InitializeSdlAudio_nid_no_patch() { return 0; }
bool WasapiDefaultOutputAbsent_nid_no_patch() { return false; }
extern "C" Uint32 SDLCALL SDL_WasInit(Uint32) { return SDL_INIT_AUDIO; }
extern "C" int SDLCALL SDL_GetNumAudioDevices(int) { return 2; }
extern "C" const char* SDLCALL SDL_GetAudioDeviceName(int index, int) { return outputs[index]; }
extern "C" int SDLCALL SDL_GetAudioDeviceSpec(int, int, SDL_AudioSpec* spec) { *spec = {}; spec->channels = 2; return 0; }
extern "C" const char* SDLCALL SDL_GetCurrentAudioDriver() { return "wasapi"; }
extern "C" const char* SDLCALL SDL_GetError() { return "test error"; }
extern "C" int SDLCALL SDL_GetDefaultAudioInfo(char** name, SDL_AudioSpec* spec, int capture) {
    ++defaultInfoQueries;
    Require(capture == 0 && spec != nullptr, "the default output was not queried as an output");
    if (failDefaultInfo) return -1;
    const auto bytes = std::strlen(defaultName) + 1;
    *name = static_cast<char*>(std::malloc(bytes));
    std::memcpy(*name, defaultName, bytes);
    return 0;
}
extern "C" void SDLCALL SDL_free(void* memory) { std::free(memory); }
extern "C" SDL_AudioDeviceID SDLCALL SDL_OpenAudioDevice(const char* name, int capture, const SDL_AudioSpec* desired, SDL_AudioSpec* obtained, int) {
    Require(capture == 0 && (allowUnnamedOpen ? name == nullptr : name != nullptr && (std::string_view(name) == defaultName || std::string_view(name) == outputs[1])), "the main output was not opened by the selected name");
    if (useTestClock) {
        auto& state = *static_cast<AudioOut2Context*>(desired->userdata);
        std::lock_guard lock(state.lock);
        state.clockForTest = state.playHead;
    }
    if (failNextOpens > 0) {
        --failNextOpens;
        ++failedOpens;
        std::this_thread::sleep_for(failDelay);
        lastFailedOpen = std::chrono::steady_clock::now();
        return 0;
    }
    openedName = name ? name : "";
    ++opened;
    device = static_cast<SDL_AudioDeviceID>(10 + opened);
    unplugged = false;
    outputSpec = *desired;
    *obtained = *desired;
    lastOpen = std::chrono::steady_clock::now();
    return device;
}
extern "C" void SDLCALL SDL_PauseAudioDevice(SDL_AudioDeviceID, int) {}
extern "C" void SDLCALL SDL_CloseAudioDevice(SDL_AudioDeviceID id) {
    if (id == padTestDevice) { ++padDeviceCloses; return; }
    Require(id == device, "the wrong output was closed");
    ++closed;
}
extern "C" SDL_AudioStatus SDLCALL SDL_GetAudioDeviceStatus(SDL_AudioDeviceID id) { return (id == device && !unplugged) || id == padTestDevice ? SDL_AUDIO_PLAYING : SDL_AUDIO_STOPPED; }
extern "C" Uint32 SDLCALL SDL_GetQueuedAudioSize(SDL_AudioDeviceID id) { return id == padTestDevice ? padQueuedBytes : 0; }
extern "C" int SDLCALL SDL_QueueAudio(SDL_AudioDeviceID id, const void*, Uint32) {
    if (id != padTestDevice) return 0;
    ++padQueueWrites;
    return padQueueWrites == failPadQueueWrite ? -1 : 0;
}
extern "C" void SDLCALL SDL_ClearQueuedAudio(SDL_AudioDeviceID id) { if (id == padTestDevice) ++padQueueClears; }

int main() {
    try {
#ifdef _WIN32
        SetRequestedOutput("");
#else
        unsetenv("ANYPS5_AUDIO_DEVICE");
#endif
        Require(sceAudioOut2Initialize() == 0, "AudioOut2 did not initialize");
        CheckUnnamedOutputResumesTracking();
        opened = closed = 0;
        CheckOutputThatAppearsLater();
        CheckAdvancesBeforeFirstOutput();
        AudioOut2ContextParam params{};
        Require(sceAudioOut2ContextResetParam(&params) == 0, "the context parameters were not reset");
        params.queue_depth = 64;
        AudioOut2ContextHandle context = 0;
        Require(sceAudioOut2ContextCreate(&params, nullptr, 0, &context) == 0, "the context was not created");
        Require(opened == 1 && openedName == "Main speakers", "the context did not open the default output by name");
        const auto createdAt = lastOpen;
        defaultName = "Headset";
        Require(sceAudioOut2ContextPush(context, 0) == 0, "a push right after the context was created failed");
        Require(opened == 1 || (SecondPassedSince(createdAt) && opened == 2 && closed == 1), "the default output was checked again within a second");
        std::this_thread::sleep_for(std::chrono::milliseconds(1100));
        Require(sceAudioOut2ContextPush(context, 0) == 0, "a push after the host changed its default output failed");
        Require(opened == 2 && closed == 1 && openedName == "Headset", "the context did not follow the new default output");
        unplugged = true;
        Require(sceAudioOut2ContextPush(context, 0) == 0, "a push after the output went away failed");
        Require(opened == 3 && closed == 2, "the context did not reopen a stopped output");
        for (int push = 0; push < 16; ++push) Require(sceAudioOut2ContextPush(context, 0) == 0, "a push to the open output failed");
        std::uint32_t level = 0;
        std::uint32_t available = 0;
        Require(sceAudioOut2ContextGetQueueLevel(context, &level, &available) == 0 && level > 0, "the open output published no queue level");
        unplugged = true;
        failNextOpens = 1;
        failDelay = std::chrono::milliseconds(800);
        Require(sceAudioOut2ContextPush(context, 0) == 0, "a push after the output went away again failed");
        Require(failedOpens == 1 && opened == 3 && closed == 3, "the context did not try to reopen the stopped output");
        const auto failedAt = lastFailedOpen;
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        Require(sceAudioOut2ContextGetQueueLevel(context, &level, &available) == 0 && level == 0 && available == 65,
            "the queue level stayed at the value published before the output went away");
        Require(sceAudioOut2ContextPush(context, 0) == 0, "a push within a second of the failed reopen failed");
        Require(failedOpens == 1 && (opened == 3 || (SecondPassedSince(failedAt) && opened == 4)), "the failed reopen was retried within a second of the failure");
        std::this_thread::sleep_for(std::chrono::milliseconds(800));
        Require(sceAudioOut2ContextPush(context, 0) == 0, "a push a second after the failed reopen failed");
        Require(opened == 4 && failedOpens == 1 && openedName == "Headset", "the context did not retry the failed reopen");
        Require(sceAudioOut2ContextDestroy(context) == 0 && closed == 4, "the output was not closed with its context");
        CheckAdvancedPushWithoutOutput();
        CheckAdvancesWithoutOutputStayBounded();
        CheckRequestedOutput("USB headset", "USB headset", "USB headset");
        CheckRequestedOutput("Not connected", "Main speakers", "TV");
        CheckRequestedOutputRetriesItsFirstOpen();
        CheckMuteBeforeReopen();
        for (bool advanced : {false, true}) {
            CheckDrainedOutputAfterRetry(advanced, false);
            CheckDrainedOutputAfterRetry(advanced, true);
        }
        CheckLongQueueFillsToItsDepth(false);
        CheckLongQueueFillsToItsDepth(true);
        CheckPadQueueFailure(0);
        CheckPadQueueFailure(1);
        CheckPadQueueFailure(2);
        std::puts("AudioOut2 default output tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
