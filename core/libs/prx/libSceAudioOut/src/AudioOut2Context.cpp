#include "prx/libSceAudioOut/include/AudioOut2.hpp"
#include <algorithm>
#include <atomic>
#include <bit>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/PreciseWait.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "AudioOut2Internal.hpp"
#include "prx/libScePad/include/HostVolumeControl.hpp"
#include "AudioOutShutdown.hpp"
#include "prx/libSceAudioOut/include/AudioOutSdl.hpp"
#include "prx/libSceAudioOut/include/HostPause.hpp"
#include "prx/libScePad/include/PadState.hpp"
#include "prx/libScePad/include/PadRumbleIntensity.hpp"

using Clock = std::chrono::steady_clock;

static constexpr std::size_t CONTEXT_MEMORY_BASE = 61196;
static constexpr std::size_t CONTEXT_MEMORY_PER_PORT = 2912;
static constexpr std::uint32_t DEFAULT_MAX_PORTS = 8;
// Pushes, polls and advances traced individually before the trace falls back to the per-second summary.
static constexpr std::uint64_t CALL_TRACE_FULL = 16;
// Grains the device waits for before it starts playing (and again whenever it ran dry), so the
// pushing thread's scheduling jitter does not starve it; the pad device queues as much silence ahead
// of its first grain.
static constexpr std::uint32_t CUSHION_MS = 40;
static constexpr std::uint32_t MAX_QUEUED_MS = 250;
static constexpr std::uint32_t UNPUBLISHED_QUEUE_LEVEL = std::numeric_limits<std::uint32_t>::max();
static constexpr std::uint32_t MAX_GRAIN = AUDIO_OUT2_SAMPLE_RATE * MAX_QUEUED_MS / 1000;
// A blocking push on a full queue gives up after this long.
static constexpr std::chrono::milliseconds FULL_WAIT_TIMEOUT{200};
static constexpr std::chrono::milliseconds FULL_WAIT_STEP{1};
static constexpr std::uint32_t FULL_ANSWERS_WITHOUT_WAIT = 64;
static constexpr std::chrono::microseconds READ_DELAY{100};
static constexpr std::uint16_t DEVICE_SAMPLES = 512;
// The summed ports (a 7.1 bed folded to stereo plus the object ports) peak above full scale in the
// intro cutscene (2.1 measured); the device takes float and clips hard, so the mix is attenuated
// and clamped.
static constexpr float MASTER_GAIN = 0.5f;
static constexpr std::chrono::seconds PAD_PROBE_INTERVAL{2};
static constexpr std::uint32_t PAD_SLACK_GRAINS = 2;

bool AudioOut2TraceEnabled() {
    static const bool enabled = std::getenv("APS5_TRACE_AUDIOOUT2") != nullptr;
    return enabled;
}

double AudioOut2TraceSeconds() {
    static const auto start = Clock::now();
    return std::chrono::duration<double>(Clock::now() - start).count();
}

std::uint64_t AudioOut2TraceOccurrence(std::atomic<std::uint64_t>& occurrences) {
    if (!AudioOut2TraceEnabled()) return 0;
    const auto occurrence = ++occurrences;
    return std::has_single_bit(occurrence) ? occurrence : 0;
}

static Clock::time_point Now(const AudioOut2Context& context) {
    return context.clockForTest ? *context.clockForTest : Clock::now();
}

static std::mutex g_contextsLock;
static std::unordered_map<AudioOut2ContextHandle, std::shared_ptr<AudioOut2Context>> g_contexts;

std::shared_ptr<AudioOut2Context> AudioOut2FindContext(AudioOut2ContextHandle ctx) {
    std::lock_guard lock(g_contextsLock);
    const auto found = g_contexts.find(ctx);
    return found == g_contexts.end() ? nullptr : found->second;
}

void AudioOut2DestroyAllContexts() {
    for (;;) {
        AudioOut2ContextHandle handle = 0;
        {
            std::lock_guard lock(g_contextsLock);
            if (g_contexts.empty()) return;
            handle = g_contexts.begin()->first;
        }
        sceAudioOut2ContextDestroy(handle);
    }
}

static Clock::duration GrainDuration(const AudioOut2Context& context) {
    return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(static_cast<double>(context.grain) / AUDIO_OUT2_SAMPLE_RATE));
}

static std::uint32_t CushionGrains(const AudioOut2Context& context) {
    return (CUSHION_MS * AUDIO_OUT2_SAMPLE_RATE / 1000 + context.grain - 1) / context.grain;
}

static std::uint32_t UnplayedGrains(const AudioOut2Context& context) {
    const auto frames = context.output.size() / AUDIO_OUT2_OUTPUT_CHANNELS;
    return static_cast<std::uint32_t>(context.pendingGrains.size() + (frames + context.grain - 1) / context.grain);
}

static std::uint32_t PendingMs(const AudioOut2Context& context) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(UnplayedGrains(context)) * context.grain * 1000 / AUDIO_OUT2_SAMPLE_RATE);
}

static bool OverQueueLimit(const AudioOut2Context& context) {
    return PendingMs(context) > MAX_QUEUED_MS && UnplayedGrains(context) >= std::uint64_t{CushionGrains(context)} + context.queueCapacity;
}

// Retires the modelled grains whose playback finished by now. The caller holds the context lock.
static void Drain(AudioOut2Context& context, Clock::time_point now) {
    const auto duration = GrainDuration(context);
    while (context.queued > 0) {
        const auto oldestEnd = context.playHead - duration * (context.queued - 1);
        if (oldestEnd > now) break;
        context.queued--;
    }
    if (context.queued == 0 && context.playHead < now) context.playHead = now;
}

// Grains queued and not yet played, as the title sees them. The caller holds the context lock.
static std::uint32_t DeviceQueueLevel(const AudioOut2Context& context) {
    const auto unplayed = UnplayedGrains(context);
    const auto cushion = CushionGrains(context);
    return unplayed > cushion ? std::min(context.queueCapacity, unplayed - cushion) : 0;
}

static std::uint32_t QueueLevel(AudioOut2Context& context, Clock::time_point now) {
    Drain(context, now);
    return context.device == 0 ? context.queued : DeviceQueueLevel(context);
}

static void PublishQueueLevel(AudioOut2Context& context) {
    const auto level = std::min(context.queueCapacity, DeviceQueueLevel(context) + static_cast<std::uint32_t>(context.advancedGrains.size()));
    context.publishedQueueLevel.store(level, std::memory_order_release);
}

struct QueueLevelPublisher {
    AudioOut2Context& context;
    const std::unique_lock<std::mutex>& lock;

    ~QueueLevelPublisher() {
        if (!lock.owns_lock()) return;
        if (context.device != 0) PublishQueueLevel(context);
        context.fullAnswers.store(0, std::memory_order_relaxed);
    }
};

static void DeviceCallback(void* userdata, Uint8* stream, int length);

static constexpr auto DEFAULT_OUTPUT_CHECK = std::chrono::seconds(1);

static void ResumeOutput(AudioOut2Context& context) {
    std::lock_guard lock(context.lock);
    if (!context.fallbackOutputEnd) return;
    using Frames = std::chrono::duration<std::int64_t, std::ratio<1, AUDIO_OUT2_SAMPLE_RATE>>;
    const auto remaining = std::max(*context.fallbackOutputEnd - Now(context), Clock::duration::zero());
    const auto frames = std::chrono::ceil<Frames>(remaining).count();
    const auto keep = std::min(context.output.size(), static_cast<std::size_t>(frames) * AUDIO_OUT2_OUTPUT_CHANNELS);
    context.output.erase(context.output.begin(), context.output.end() - static_cast<std::ptrdiff_t>(keep));
    if (context.output.empty()) context.priming = true;
    context.fallbackOutputEnd.reset();
}

static SDL_AudioDeviceID OpenDevice(AudioOut2Context& context) {
    if (InitializeSdlAudio_nid_no_patch() < 0) {
        AUDIOOUT2_TRACE("SDL audio init failed: %s\n", SDL_GetError());
        return 0;
    }
    if (SdlAudioReportsNoOutputEndpoint(SDL_GetCurrentAudioDriver(), SDL_GetNumAudioDevices(0))) {
        AUDIOOUT2_TRACE("SDL reports no WASAPI output endpoint\n");
        return 0;
    }
    SDL_AudioSpec desired{};
    desired.freq = static_cast<int>(AUDIO_OUT2_SAMPLE_RATE);
    desired.format = AUDIO_F32SYS;
    desired.channels = AUDIO_OUT2_OUTPUT_CHANNELS;
    desired.samples = DEVICE_SAMPLES;
    desired.callback = DeviceCallback;
    desired.userdata = &context;
    SDL_AudioSpec obtained{};
    // No format change is allowed: SDL converts to the device's native format itself, so the callback
    // always writes stereo float at 48 kHz.
    const char* requested = std::getenv("ANYPS5_AUDIO_DEVICE");
    const auto name = SdlSelectedOutputDeviceName(requested);
    const auto device = SDL_OpenAudioDevice(name.empty() ? nullptr : name.c_str(), 0, &desired, &obtained, 0);
    if (device == 0) {
        AUDIOOUT2_TRACE("SDL_OpenAudioDevice failed: %s\n", SDL_GetError());
        return 0;
    }
    context.followsDefaultOutput = !(requested != nullptr && name == requested);
    context.defaultOutput = context.followsDefaultOutput ? name : std::string();
    context.nextDefaultOutputCheck = Now(context) + DEFAULT_OUTPUT_CHECK;
    ResumeOutput(context);
    SDL_PauseAudioDevice(device, 0);
    AUDIOOUT2_TRACE("SDL device %u opened: %d Hz, format 0x%x, %u channels, %u samples\n", device, obtained.freq, obtained.format, obtained.channels, obtained.samples);
    return device;
}

static void CloseDevice(SDL_AudioDeviceID device) {
    if (device != 0 && SDL_WasInit(SDL_INIT_AUDIO) != 0) SDL_CloseAudioDevice(device);
}

static void QueuePendingGrain(AudioOut2Context& context);

static void UpdateMainDevice(AudioOut2Context& context) {
    if (!context.deviceBacked) return;
    std::lock_guard deviceLock(context.deviceLock);
    Clock::time_point now;
    SDL_AudioDeviceID current = 0;
    {
        std::lock_guard lock(context.lock);
        if (context.destroyed) return;
        current = context.device;
        now = Now(context);
    }
    bool replace = current == 0 ? now >= context.nextDeviceRetry : SDL_GetAudioDeviceStatus(current) == SDL_AUDIO_STOPPED;
    if (!replace && current != 0 && context.followsDefaultOutput && now >= context.nextDefaultOutputCheck) {
        context.nextDefaultOutputCheck = now + DEFAULT_OUTPUT_CHECK;
        const auto name = SdlDefaultOutputDeviceName();
        if (!name.empty()) {
            if (context.defaultOutput.empty()) context.defaultOutput = name;
            else replace = name != context.defaultOutput;
        }
    }
    if (!replace) return;
    Clock::time_point outputEnd{};
    Clock::time_point readAt{};
    if (current != 0) {
        {
            std::lock_guard lock(context.lock);
            outputEnd = context.playHead;
            if (!context.pendingSince.empty()) readAt = context.pendingSince.back() + READ_DELAY;
            context.device = 0;
            context.publishedQueueLevel.store(UNPUBLISHED_QUEUE_LEVEL, std::memory_order_release);
        }
        CloseDevice(current);
    }
    context.defaultOutput.clear();
    context.hostGain = HostGainRamp(AUDIO_OUT2_SAMPLE_RATE / 100, HostVolumeGain_nid_no_patch());
    const auto device = OpenDevice(context);
    if (device == 0 && current != 0) std::this_thread::sleep_until(readAt);
    std::lock_guard lock(context.lock);
    if (device == 0) {
        if (current != 0) {
            while (!context.pendingGrains.empty()) QueuePendingGrain(context);
            context.fallbackOutputEnd = outputEnd;
        }
        context.nextDeviceRetry = Now(context) + DEFAULT_OUTPUT_CHECK;
    }
    context.device = device;
}

static void OpenPadDevice(AudioOut2Context& context) {
    if (SDL_WasInit(SDL_INIT_AUDIO) == 0 && InitializeSdlAudio_nid_no_patch() < 0) return;
    const int count = SDL_GetNumAudioDevices(0);
    for (int index = 0; index < count; index++) {
        const char* listed = SDL_GetAudioDeviceName(index, 0);
        if (!AudioOut2IsPadAudioDevice(listed)) continue;
        const std::string name(listed);
        SDL_AudioSpec native{};
        if (SDL_GetAudioDeviceSpec(index, 0, &native) == 0 && native.channels != 0 && native.channels != AUDIO_OUT2_PAD_CHANNELS) continue;
        const auto layout = AudioOut2PadLayoutForDriver(SDL_GetCurrentAudioDriver());
        SDL_AudioSpec desired{};
        desired.freq = static_cast<int>(AUDIO_OUT2_SAMPLE_RATE);
        desired.format = AUDIO_F32SYS;
        desired.channels = static_cast<Uint8>(layout.channels);
        desired.samples = DEVICE_SAMPLES;
        desired.callback = nullptr;
        SDL_AudioSpec obtained{};
        context.padDevice = SDL_OpenAudioDevice(name.c_str(), 0, &desired, &obtained, 0);
        if (context.padDevice == 0) {
            APS5_LOG_ERR("AudioOut2: could not open the controller sound card '%s': %s", name.c_str(), SDL_GetError());
            return;
        }
        context.hasPadDevice.store(true, std::memory_order_release);
        context.padLayout = layout;
        context.padMix.assign(static_cast<std::size_t>(context.grain) * AUDIO_OUT2_PAD_CHANNELS, 0.0f);
        context.padFrames.assign(static_cast<std::size_t>(context.grain) * layout.channels, 0.0f);
        SDL_PauseAudioDevice(context.padDevice, 0);
        APS5_LOG_OUT("AudioOut2: controller speaker and vibration ports play on '%s'", name.c_str());
        return;
    }
}

static void ClosePadDevice(AudioOut2Context& context) {
    if (context.padDevice != 0 && SDL_WasInit(SDL_INIT_AUDIO) != 0) {
        SDL_ClearQueuedAudio(context.padDevice);
        SDL_CloseAudioDevice(context.padDevice);
    }
    context.padDevice = 0;
    context.padQueueFailed = false;
    context.hasPadDevice.store(false, std::memory_order_release);
}

static void UpdatePadDevice(AudioOut2Context& context, Clock::time_point now) {
    if (context.padDevice != 0 && context.padQueueFailed) {
        APS5_LOG_CHARS_OUT("AudioOut2: the controller sound card rejected queued audio; speaker audio falls back to the main mix, haptic audio uses the fallback route");
        ClosePadDevice(context);
        context.nextPadProbe = now + PAD_PROBE_INTERVAL;
    } else if (context.padDevice != 0 && SDL_GetAudioDeviceStatus(context.padDevice) == SDL_AUDIO_STOPPED) {
        APS5_LOG_CHARS_OUT("AudioOut2: the controller sound card went away; speaker audio falls back to the main mix, haptic audio stays muted");
        ClosePadDevice(context);
        context.nextPadProbe = now + PAD_PROBE_INTERVAL;
    }
    if (context.padDevice != 0 || now < context.nextPadProbe) return;
    context.nextPadProbe = now + PAD_PROBE_INTERVAL;
    if (AudioOut2HasPadPorts(context)) OpenPadDevice(context);
}

static void QueuePadGrain(AudioOut2Context& context) {
    if (context.padQueueFailed) return;
    AudioOut2WritePadFrames(context.padMix.data(), context.padLayout, context.padFrames.data(), context.grain, Pad::RumblePercent());
    const auto frameBytes = static_cast<std::uint32_t>(context.padLayout.channels * sizeof(float));
    const auto grainBytes = context.grain * frameBytes;
    const auto cushionBytes = CUSHION_MS * (AUDIO_OUT2_SAMPLE_RATE / 1000) * frameBytes;
    const std::uint64_t mainQueuedBytes = context.device != 0 ? std::uint64_t{UnplayedGrains(context)} * grainBytes : cushionBytes + std::uint64_t{context.queueCapacity} * grainBytes;
    const auto queuedBytes = SDL_GetQueuedAudioSize(context.padDevice);
    if (queuedBytes > mainQueuedBytes + std::uint64_t{PAD_SLACK_GRAINS} * grainBytes) return;
    if (queuedBytes == 0) {
        static const std::vector<float> silence(static_cast<std::size_t>(CUSHION_MS) * AUDIO_OUT2_SAMPLE_RATE / 1000 * AUDIO_OUT2_PAD_DEVICE_CHANNELS_MAX, 0.0f);
        if (SDL_QueueAudio(context.padDevice, silence.data(), cushionBytes) < 0) {
            context.padQueueFailed = true;
            return;
        }
    }
    if (SDL_QueueAudio(context.padDevice, context.padFrames.data(), grainBytes) < 0) context.padQueueFailed = true;
}

static void Render(AudioOut2Context& context, const AudioOut2Grain& grain) {
    float* pad = nullptr;
    if (context.padDevice != 0 || AudioOut2HasPadPorts(context)) {
        context.padMix.resize(static_cast<std::size_t>(context.grain) * AUDIO_OUT2_PAD_CHANNELS);
        std::fill(context.padMix.begin(), context.padMix.end(), 0.0f);
        pad = context.padMix.data();
    }
    std::fill(context.mix.begin(), context.mix.end(), 0.0f);
    AudioOut2MixPorts(context, grain, context.mix.data(), pad, context.grain);
    for (float& sample : context.mix) {
        sample = std::clamp(sample * MASTER_GAIN, -1.0f, 1.0f);
        if (AudioOut2TraceEnabled()) context.summaryPeak = std::max(context.summaryPeak, std::abs(sample));
    }
    if (pad != nullptr) {
        AudioOut2FinishPadMix(pad, context.grain);
        if (context.padDevice != 0) QueuePadGrain(context);
        else if (PadHapticStreamOpen_nid_postfix()) {
            PadSubmitHapticFrames_nid_postfix(pad + AUDIO_OUT2_PAD_VIBRATION_LEFT, pad + AUDIO_OUT2_PAD_VIBRATION_RIGHT, AUDIO_OUT2_PAD_CHANNELS, context.grain, AUDIO_OUT2_SAMPLE_RATE);
        } else {
            const auto rumble = AudioOut2RumbleFromPadFrames(pad, context.grain);
            PadSubmitAudioHaptics_nid_postfix(rumble[0], rumble[1]);
        }
    }
}

static void QueuePendingGrain(AudioOut2Context& context) {
    Render(context, context.pendingGrains.front());
    context.pendingGrains.pop_front();
    context.pendingSince.pop_front();
    if (OverQueueLimit(context)) ++context.dropped;
    else context.output.insert(context.output.end(), context.mix.begin(), context.mix.end());
}

static void DeviceCallback(void* userdata, Uint8* stream, int length) {
    auto& context = *static_cast<AudioOut2Context*>(userdata);
    std::unique_lock lock(context.lock);
    const QueueLevelPublisher publication{context, lock};
    auto* out = reinterpret_cast<float*>(stream);
    const auto samples = static_cast<std::size_t>(length) / sizeof(float);
    const auto cushionSamples = static_cast<std::size_t>(CushionGrains(context)) * context.grain * AUDIO_OUT2_OUTPUT_CHANNELS;
    const bool inputIdle = Clock::now() - context.lastPush >= std::chrono::milliseconds(CUSHION_MS);
    if (inputIdle) {
        while (!context.pendingGrains.empty()) QueuePendingGrain(context);
    }
    if (context.priming && (context.output.size() >= cushionSamples || (inputIdle && !context.output.empty()))) context.priming = false;
    const auto count = context.priming ? 0 : std::min(samples, context.output.size());
    std::copy_n(context.output.begin(), count, out);
    context.output.erase(context.output.begin(), context.output.begin() + static_cast<std::ptrdiff_t>(count));
    std::fill(out + count, out + samples, 0.0f);
    context.hostGain.Apply(out, samples / AUDIO_OUT2_OUTPUT_CHANNELS, AUDIO_OUT2_OUTPUT_CHANNELS, HostVolumeGain_nid_no_patch());
    if (count < samples && !context.priming) {
        context.priming = true;
        context.primes++;
    }
    AudioOutSilenceFloatsWhilePaused(out, samples);
}

static void TraceSummary(AudioOut2Context& context, Clock::time_point now) {
    if (!AudioOut2TraceEnabled()) return;
    if (context.summaryStart == Clock::time_point{}) {
        context.summaryStart = now;
        return;
    }
    const auto elapsed = std::chrono::duration<double>(now - context.summaryStart).count();
    if (elapsed < 1.0) return;
    std::fprintf(stderr, "[audioout2] t=%.3f ctx %p: %.1f pushes/s, %.1f advances/s, %.1f queue polls/s, hw queue %u/%u, unread %u ms, mix peak %.3f; totals: pushes %llu (%llu blocking, %llu queue-full rejects), primes %llu, dropped %llu\n",
        AudioOut2TraceSeconds(), static_cast<void*>(&context), static_cast<double>(context.summaryPushes) / elapsed, static_cast<double>(context.summaryAdvances) / elapsed,
        static_cast<double>(context.summaryPolls) / elapsed, QueueLevel(context, now), context.queueCapacity, PendingMs(context), static_cast<double>(context.summaryPeak),
        static_cast<unsigned long long>(context.pushes), static_cast<unsigned long long>(context.blockingPushes), static_cast<unsigned long long>(context.fullRejects),
        static_cast<unsigned long long>(context.primes), static_cast<unsigned long long>(context.dropped));
    context.summaryStart = now;
    context.summaryPushes = 0;
    context.summaryAdvances = 0;
    context.summaryPolls = 0;
    context.summaryPeak = 0.0f;
}

static void WaitOneStep([[maybe_unused]] bool timerOnly) {
    constexpr auto stepUs = std::chrono::microseconds(FULL_WAIT_STEP).count();
#ifdef _WIN32
    if (timerOnly) {
        PreciseSleepWaitableTimerWithHandle(PreciseWaitThreadTimer(), stepUs * 10ULL);
        return;
    }
#endif
    PreciseSleepUs(stepUs);
}

static Clock::time_point WaitForRoom(AudioOut2Context& context, std::unique_lock<std::mutex>& lock) {
    auto now = Now(context);
    const auto waitStart = now;
    while (!context.destroyed && QueueLevel(context, now) >= context.queueCapacity && now - waitStart <= FULL_WAIT_TIMEOUT) {
        const bool timerOnly = context.device != 0;
        lock.unlock();
        WaitOneStep(timerOnly);
        lock.lock();
        now = Now(context);
    }
    return now;
}

static void WaitAfterFullAnswers(const AudioOut2Context& context) {
    if (context.fullAnswers.load(std::memory_order_relaxed) < FULL_ANSWERS_WITHOUT_WAIT) return;
    const int savedErrno = errno;
    WaitOneStep(true);
    errno = savedErrno;
}

static void CountAnswer(AudioOut2Context& context, std::uint32_t level) {
    if (level < context.queueCapacity) context.fullAnswers.store(0, std::memory_order_relaxed);
    else if (context.fullAnswers.load(std::memory_order_relaxed) < FULL_ANSWERS_WITHOUT_WAIT) context.fullAnswers.fetch_add(1, std::memory_order_relaxed);
}

extern "C" {

int APS5_VABI sceAudioOut2ContextAdvance(AudioOut2ContextHandle ctx) try {
    const AudioOutCall call;
    if (ctx == 0) return 0;
    const auto context = AudioOut2FindContext(ctx);
    if (!context) return SCE_AUDIO_OUT2_ERROR_INVALID_HANDLE;
    std::unique_lock lock(context->lock);
    if (context->destroyed) return SCE_AUDIO_OUT2_ERROR_INVALID_HANDLE;
    const QueueLevelPublisher publication{*context, lock};
    if (context->device != 0 && !context->advancedMode) {
        while (!context->pendingGrains.empty()) {
            Render(*context, context->pendingGrains.front());
            context->output.insert(context->output.end(), context->mix.begin(), context->mix.end());
            context->pendingGrains.pop_front();
            context->pendingSince.pop_front();
        }
        context->advancedMode = true;
    }
    if (context->device == 0 && context->advancedGrains.size() >= context->queueCapacity) context->advancedGrains.pop_front();
    context->advancedGrains.push_back(AudioOut2CaptureGrain(*context, true));
    context->grainReady.notify_one();
    context->advances++;
    context->summaryAdvances++;
    if (context->advances <= CALL_TRACE_FULL) AUDIOOUT2_TRACE("t=%.3f Advance ctx %p (pushes so far %llu)\n", AudioOut2TraceSeconds(), static_cast<void*>(context.get()), static_cast<unsigned long long>(context->pushes));
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceAudioOut2ContextCreate(const AudioOut2ContextParam* params, void* buffer, size_t buffer_size, AudioOut2ContextHandle* ctx) {
    if (!params || !ctx) return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
    AudioOut2ContextParam guestParams{};
    if (!GuestCopyIn_nid_no_patch(&guestParams, params, sizeof(guestParams))) return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
    if (guestParams.num_grains > MAX_GRAIN) return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
    const float padSpeakerFallbackGain = AudioPadSpeakerFallbackGain();
    const std::shared_ptr<AudioOut2Context> context(new AudioOut2Context(), [](AudioOut2Context* unused) {
        CloseDevice(unused->device);
        delete unused;
    });
    context->hostGain = HostGainRamp(AUDIO_OUT2_SAMPLE_RATE / 100, HostVolumeGain_nid_no_patch());
    context->padSpeakerFallbackGain = padSpeakerFallbackGain;
    context->grain = guestParams.num_grains ? guestParams.num_grains : AUDIO_OUT2_DEFAULT_GRAIN;
    context->queueCapacity = std::min(std::max(guestParams.queue_depth, 1u), UNPUBLISHED_QUEUE_LEVEL - 2) + 1;
    context->playHead = Clock::now();
    context->mix.assign(static_cast<std::size_t>(context->grain) * AUDIO_OUT2_OUTPUT_CHANNELS, 0.0f);
    AUDIOOUT2_TRACE("t=%.3f ContextCreate: max_ports=%u max_object_ports=%u guarantee_object_ports=%u queue_depth=%u num_grains=%u flags=0x%x buffer=%p size=%zu -> ctx %p: %u-sample grains (%.2f ms), %u queued, %u Hz stereo float output\n",
        AudioOut2TraceSeconds(), guestParams.max_ports, guestParams.max_object_ports, guestParams.guarantee_object_ports, guestParams.queue_depth, guestParams.num_grains, guestParams.flags, buffer, buffer_size,
        static_cast<void*>(context.get()), context->grain, 1000.0 * context->grain / AUDIO_OUT2_SAMPLE_RATE, context->queueCapacity, AUDIO_OUT2_SAMPLE_RATE);
    const auto device = OpenDevice(*context);
    {
        std::lock_guard deviceState(context->lock);
        context->device = device;
        context->deviceBacked = true;
        if (device == 0) {
            context->nextDeviceRetry = Now(*context) + DEFAULT_OUTPUT_CHECK;
            context->publishedQueueLevel.store(UNPUBLISHED_QUEUE_LEVEL, std::memory_order_release);
        }
    }
    const auto handle = reinterpret_cast<AudioOut2ContextHandle>(context.get());
    std::lock_guard lock(g_contextsLock);
    if (!GuestCopyOut_nid_no_patch(ctx, &handle, sizeof(handle))) return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
    g_contexts.emplace(handle, context);
    return 0;
}

int APS5_VABI sceAudioOut2ContextDestroy(AudioOut2ContextHandle ctx) try {
    const AudioOutCall call;
    std::shared_ptr<AudioOut2Context> context;
    {
        std::lock_guard lock(g_contextsLock);
        const auto found = g_contexts.find(ctx);
        if (found == g_contexts.end()) return SCE_AUDIO_OUT2_ERROR_INVALID_HANDLE;
        context = std::move(found->second);
        g_contexts.erase(found);
    }
    SDL_AudioDeviceID device = 0;
    {
        std::lock_guard deviceLock(context->deviceLock);
        std::lock_guard lock(context->lock);
        AUDIOOUT2_TRACE("t=%.3f ContextDestroy ctx %p after %llu pushes\n", AudioOut2TraceSeconds(), static_cast<void*>(context.get()), static_cast<unsigned long long>(context->pushes));
        context->destroyed = true;
        device = std::exchange(context->device, 0);
        ClosePadDevice(*context);
        context->grainReady.notify_all();
    }
    CloseDevice(device);
    AudioOut2ReleasePorts(*context);
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

static int GetQueueLevel(AudioOut2ContextHandle ctx, uint32_t* queue_level, uint32_t* available_queue, bool requireOutput) {
    const auto context = AudioOut2FindContext(ctx);
    if (!context) return SCE_AUDIO_OUT2_ERROR_INVALID_HANDLE;
    if (requireOutput && !queue_level && !available_queue) return static_cast<int>(0x80268001);
    const auto copyOutput = [](std::uint32_t* destination, std::uint32_t value) {
        if (!destination) return true;
        const int savedErrno = errno;
        const bool copied = GuestCopyOut_nid_no_patch(destination, &value, sizeof(value));
        errno = savedErrno;
        return copied;
    };
    WaitAfterFullAnswers(*context);
    if (context->deviceBacked && !AudioOut2TraceEnabled()) {
        const auto level = context->publishedQueueLevel.load(std::memory_order_acquire);
        if (level != UNPUBLISHED_QUEUE_LEVEL) {
            CountAnswer(*context, level);
            if (!copyOutput(queue_level, level) || !copyOutput(available_queue, context->queueCapacity - level))
                return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
            return 0;
        }
    }
    std::lock_guard lock(context->lock);
    const auto level = std::min(context->queueCapacity, QueueLevel(*context, Now(*context)) + static_cast<std::uint32_t>(context->advancedGrains.size()));
    CountAnswer(*context, level);
    if (!copyOutput(queue_level, level) || !copyOutput(available_queue, context->queueCapacity - level))
        return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
    context->queueLevelPolls++;
    context->summaryPolls++;
    if (context->queueLevelPolls <= CALL_TRACE_FULL) AUDIOOUT2_TRACE("t=%.3f GetQueueLevel ctx %p -> level %u, available %u\n", AudioOut2TraceSeconds(), static_cast<void*>(context.get()), level, context->queueCapacity - level);
    return 0;
}

int APS5_VABI sceAudioOut2ContextGetQueueLevel(AudioOut2ContextHandle ctx, uint32_t* queue_level, uint32_t* available_queue) {
    return GetQueueLevel(ctx, queue_level, available_queue, true);
}

int APS5_VABI sceAudioOut2LoContextGetQueueLevel(AudioOut2ContextHandle ctx, uint32_t* queue_level, uint32_t* available_queue) {
    return GetQueueLevel(ctx, queue_level, available_queue, false);
}

int APS5_VABI sceAudioOut2ContextPush(AudioOut2ContextHandle ctx, uint32_t blocking) try {
    const AudioOutCall call;
    if (ctx == 0) return 0;
    const auto context = AudioOut2FindContext(ctx);
    if (!context) return SCE_AUDIO_OUT2_ERROR_INVALID_HANDLE;
    UpdateMainDevice(*context);
    std::unique_lock lock(context->lock);
    if (context->destroyed) return SCE_AUDIO_OUT2_ERROR_INVALID_HANDLE;
    const QueueLevelPublisher publication{*context, lock};
    auto now = Now(*context);
    if (!blocking && QueueLevel(*context, now) >= context->queueCapacity) {
        context->fullRejects++;
        if (context->fullRejects <= CALL_TRACE_FULL) AUDIOOUT2_TRACE("t=%.3f Push ctx %p non-blocking on a full queue (%u): rejected\n", AudioOut2TraceSeconds(), static_cast<void*>(context.get()), context->queueCapacity);
        return SCE_AUDIO_OUT2_ERROR_QUEUE_FULL;
    }
    if (blocking) now = WaitForRoom(*context, lock);
    if (context->destroyed) return SCE_AUDIO_OUT2_ERROR_INVALID_HANDLE;
    if (context->advancedMode && context->advancedGrains.empty()) {
        if (!blocking) return 0;
        if (!context->grainReady.wait(lock, LibcShutdownToken_nid_postfix(), [&] { return context->destroyed || !context->advancedGrains.empty(); })) throw ProcessShutdown{};
        if (context->destroyed) return SCE_AUDIO_OUT2_ERROR_INVALID_HANDLE;
        now = Now(*context);
        Drain(*context, now);
    }
    context->queued++;
    context->playHead += GrainDuration(*context);
    UpdatePadDevice(*context, now);
    const bool hasAdvancedGrain = !context->advancedGrains.empty();
    auto grain = hasAdvancedGrain ? std::move(context->advancedGrains.front()) : AudioOut2CaptureGrain(*context);
    if (hasAdvancedGrain) context->advancedGrains.pop_front();
    const auto mixed = static_cast<std::uint32_t>(grain.size());
    context->lastPush = Clock::now();
    if (context->device == 0) {
        Render(*context, grain);
    } else if (context->advancedMode) {
        Render(*context, grain);
        if (OverQueueLimit(*context)) context->dropped++;
        else context->output.insert(context->output.end(), context->mix.begin(), context->mix.end());
    } else {
        context->pendingGrains.push_back(std::move(grain));
        context->pendingSince.push_back(Clock::now());
        while (context->pendingGrains.size() >= 2) {
            const auto readAt = context->pendingSince.front() + READ_DELAY;
            if (Clock::now() < readAt) {
                if (context->device != 0) PublishQueueLevel(*context);
                lock.unlock();
                while (Clock::now() < readAt) std::this_thread::yield();
                lock.lock();
                if (context->destroyed) return SCE_AUDIO_OUT2_ERROR_INVALID_HANDLE;
                continue;
            }
            QueuePendingGrain(*context);
        }
    }
    if (blocking) now = WaitForRoom(*context, lock);
    if (context->destroyed) return SCE_AUDIO_OUT2_ERROR_INVALID_HANDLE;
    context->pushes++;
    context->summaryPushes++;
    if (blocking) context->blockingPushes++;
    if (context->pushes <= CALL_TRACE_FULL) {
        AUDIOOUT2_TRACE("t=%.3f Push ctx %p blocking=%u: grain from %u ports, hw queue %u/%u, unread %u ms\n", AudioOut2TraceSeconds(), static_cast<void*>(context.get()), blocking,
            mixed, QueueLevel(*context, now), context->queueCapacity, PendingMs(*context));
    }
    TraceSummary(*context, now);
    return 0;
} catch (const ProcessShutdown&) {
    LibcAwaitExit_nid_postfix();
}

int APS5_VABI sceAudioOut2ContextQueryMemory(const AudioOut2ContextParam* params, size_t* memory_size) {
    if (!params) return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
    if (!memory_size) return static_cast<int>(0x80268001);
    const int savedErrno = errno;
    static_assert(offsetof(AudioOut2ContextParam, max_ports) == 0);
    std::uint32_t maxPorts = 0;
    if (!GuestCopyIn_nid_no_patch(&maxPorts, params, sizeof(maxPorts))) {
        errno = savedErrno;
        return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
    }
    const std::size_t size = CONTEXT_MEMORY_BASE + CONTEXT_MEMORY_PER_PORT * maxPorts;
    const bool copied = GuestCopyOut_nid_no_patch(memory_size, &size, sizeof(size));
    errno = savedErrno;
    return copied ? 0 : SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
}

int APS5_VABI sceAudioOut2ContextResetParam(AudioOut2ContextParam* params) {
    if (!params) return SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
    AudioOut2ContextParam defaults{};
    defaults.max_ports = DEFAULT_MAX_PORTS;
    defaults.queue_depth = 1;
    defaults.num_grains = AUDIO_OUT2_DEFAULT_GRAIN;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(params, &defaults, sizeof(defaults));
    errno = savedErrno;
    return copied ? 0 : SCE_AUDIO_OUT2_ERROR_INVALID_ARGUMENT;
}

int APS5_VABI sceAudioOut2ContextSetAttributes(AudioOut2ContextHandle ctx, const AudioOut2Attribute* attributes, uint32_t num) {
    const auto context = AudioOut2FindContext(ctx);
    if (!context && ctx != 0) return SCE_AUDIO_OUT2_ERROR_INVALID_HANDLE;
    constexpr int ErrorInvalidParam = static_cast<int>(0x80268001);
    if (!attributes) return ErrorInvalidParam;
    for (uint32_t index = 0; index < num; index++) {
        AudioOut2Attribute attribute{};
        const auto address = reinterpret_cast<std::uintptr_t>(attributes) + static_cast<std::size_t>(index) * sizeof(attribute);
        if (!GuestCopyIn_nid_no_patch(&attribute, reinterpret_cast<const void*>(address), sizeof(attribute))) return ErrorInvalidParam;
        const auto id = attribute.attribute_id;
        if (id == 0 || id == 3 || id == 4 || id == 0x100 || id == 0xffffffffu) return ErrorInvalidParam;
        if (id == 2 && (attribute.value == nullptr || attribute.value_size == 0)) return ErrorInvalidParam;
        AUDIOOUT2_TRACE("t=%.3f ContextSetAttributes ctx %p: id=0x%x size=%zu value=%p (ignored)\n", AudioOut2TraceSeconds(), static_cast<void*>(context.get()), attribute.attribute_id, attribute.value_size, attribute.value);
    }
    return 0;
}

int APS5_VABI sceAudioOut2ContextBedWrite(AudioOut2ContextHandle ctx, uint64_t arg2, uint64_t arg3, uint64_t arg4, uint64_t arg5, uint32_t layout, uint8_t flag) {
    constexpr int ErrorInvalidParam = static_cast<int>(0x80268001);
    (void)arg2; (void)arg3; (void)arg4; (void)arg5; (void)layout; (void)flag;
    if (!AudioOut2FindContext(ctx)) return ErrorInvalidParam;
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

}
