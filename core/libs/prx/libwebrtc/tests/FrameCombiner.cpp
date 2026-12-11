#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <source_location>
#include <stdexcept>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void* lastFreed = nullptr;
std::size_t allocations = 0;

void* APS5_VABI TestAllocate(std::size_t size) {
    ++allocations;
    return std::malloc(size);
}
void APS5_VABI TestFree(void* pointer) { lastFreed = pointer; std::free(pointer); }
void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI TestReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return std::malloc(size); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = std::malloc(size);
    return *pointer ? 0 : 12;
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc FrameCombiner check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction> void RequireInvalidArgument(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, location);
}

struct Combiner {
    std::unique_ptr<WebRtcFrameCombiner> object = std::make_unique<WebRtcFrameCombiner>();
    explicit Combiner(bool useLimiter) { _ZN6webrtc13FrameCombinerC1Eb_nid_postfix(object.get(), useLimiter); }
    ~Combiner() { _ZN6webrtc13FrameCombinerD1Ev_nid_postfix(object.get()); }
    Combiner(const Combiner&) = delete;
    Combiner& operator=(const Combiner&) = delete;
    void Combine(const std::vector<WebRtcAudioFrame*>& frames, std::size_t channels, int rate, std::size_t streams, WebRtcAudioFrame* output) {
        _ZN6webrtc13FrameCombiner7CombineEN3rtc9ArrayViewIKPNS_10AudioFrameELln4711EEEmimS4__nid_postfix(
            object.get(), {frames.empty() ? nullptr : frames.data(), frames.size()}, channels, rate, streams, output);
    }
};

std::unique_ptr<WebRtcAudioFrame> Frame() {
    auto frame = std::make_unique<WebRtcAudioFrame>();
    _ZN6webrtc10AudioFrameC1Ev_nid_postfix(frame.get());
    return frame;
}

std::unique_ptr<WebRtcAudioFrame> Filled(int rate, std::size_t channels, std::int16_t value) {
    auto frame = Frame();
    const std::size_t samples = static_cast<std::size_t>(rate / 100);
    std::vector<std::int16_t> data(samples * channels, value);
    _ZN6webrtc10AudioFrame11UpdateFrameEjPKsmiNS0_10SpeechTypeENS0_11VADActivityEm_nid_postfix(
        frame.get(), 0, data.data(), samples, rate, WebRtcAudioFrameSpeechUndefined, WebRtcAudioFrameVadUnknown, channels);
    return frame;
}

enum class Access { ReadOnly, None };

struct GuardedPages {
    std::size_t pageSize = 0;
    std::size_t size = 0;
    unsigned char* base = nullptr;

    explicit GuardedPages(std::size_t bytes) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        size = (bytes + pageSize - 1) / pageSize * pageSize;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
#else
        pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        size = (bytes + pageSize - 1) / pageSize * pageSize;
        void* mapped = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        base = mapped == MAP_FAILED ? nullptr : static_cast<unsigned char*>(mapped);
#endif
        Require(base != nullptr);
    }

    ~GuardedPages() {
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, size);
#endif
    }

    GuardedPages(const GuardedPages&) = delete;
    GuardedPages& operator=(const GuardedPages&) = delete;

    template<typename T> T* As(std::size_t offset = 0) const { return reinterpret_cast<T*>(base + offset); }

    void Protect(Access access, std::size_t offset = 0) const {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base + offset, size - offset, access == Access::ReadOnly ? PAGE_READONLY : PAGE_NOACCESS, &previous) != 0);
#else
        Require(mprotect(base + offset, size - offset, access == Access::ReadOnly ? PROT_READ : PROT_NONE) == 0);
#endif
    }
};

void CombineRaw(WebRtcFrameCombiner* combiner, WebRtcAudioFrame* const* frames, std::size_t count, std::size_t channels, int rate, std::size_t streams,
                WebRtcAudioFrame* output) {
    _ZN6webrtc13FrameCombiner7CombineEN3rtc9ArrayViewIKPNS_10AudioFrameELln4711EEEmimS4__nid_postfix(
        combiner, {frames, count}, channels, rate, streams, output);
}

void TestInaccessibleGuestPointersThrow() {
    const std::size_t allocationsBefore = allocations;
    {
        GuardedPages readOnly(sizeof(WebRtcFrameCombiner));
        std::memset(readOnly.base, 0x5a, readOnly.size);
        readOnly.Protect(Access::ReadOnly);
        RequireInvalidArgument([&] { _ZN6webrtc13FrameCombinerC1Eb_nid_postfix(readOnly.As<WebRtcFrameCombiner>(), true); });
        GuardedPages none(sizeof(WebRtcFrameCombiner));
        none.Protect(Access::None);
        RequireInvalidArgument([&] { _ZN6webrtc13FrameCombinerC1Eb_nid_postfix(none.As<WebRtcFrameCombiner>(), true); });
        RequireInvalidArgument([&] { _ZN6webrtc13FrameCombinerD1Ev_nid_postfix(none.As<WebRtcFrameCombiner>()); });
        Require(allocations == allocationsBefore && readOnly.As<unsigned char>()[0] == 0x5a);
    }

    GuardedPages combinerPages(sizeof(WebRtcFrameCombiner));
    auto* combiner = combinerPages.As<WebRtcFrameCombiner>();
    _ZN6webrtc13FrameCombinerC1Eb_nid_postfix(combiner, false);
    void* dumper = combiner->dataDumper;
    combinerPages.Protect(Access::ReadOnly);
    lastFreed = nullptr;
    RequireInvalidArgument([&] { _ZN6webrtc13FrameCombinerD1Ev_nid_postfix(combiner); });
    Require(lastFreed == nullptr && combiner->dataDumper == dumper);

    auto first = Filled(16000, 1, 100);
    auto second = Filled(16000, 1, 200);
    WebRtcAudioFrame* const pair[] = {first.get(), second.get()};
    auto output = Filled(16000, 1, 7);
    const auto outputBefore = std::make_unique<WebRtcAudioFrame>(*output);
    RequireInvalidArgument([&] { CombineRaw(combiner, pair, 2, 1, 16000, 2, output.get()); });
    Require(std::memcmp(output.get(), outputBefore.get(), sizeof(WebRtcAudioFrame)) == 0);
    CombineRaw(combiner, pair, 2, 1, 16000, 1, output.get());
    Require(output->data[0] == 100 && output->data[159] == 100 && !output->muted);
    *output = *outputBefore;

    GuardedPages readOnlyOutput(sizeof(WebRtcAudioFrame));
    *readOnlyOutput.As<WebRtcAudioFrame>() = *outputBefore;
    readOnlyOutput.Protect(Access::ReadOnly);
    RequireInvalidArgument([&] { CombineRaw(combiner, pair, 2, 1, 16000, 1, readOnlyOutput.As<WebRtcAudioFrame>()); });
    Require(std::memcmp(readOnlyOutput.As<WebRtcAudioFrame>(), outputBefore.get(), sizeof(WebRtcAudioFrame)) == 0);

    GuardedPages mono(sizeof(WebRtcAudioFrame));
    *mono.As<WebRtcAudioFrame>() = *first;
    mono.Protect(Access::ReadOnly);
    WebRtcAudioFrame* const readOnlyMono[] = {mono.As<WebRtcAudioFrame>()};
    RequireInvalidArgument([&] { CombineRaw(combiner, readOnlyMono, 1, 2, 16000, 1, output.get()); });
    Require(std::memcmp(output.get(), outputBefore.get(), sizeof(WebRtcAudioFrame)) == 0);
    CombineRaw(combiner, readOnlyMono, 1, 1, 16000, 1, output.get());
    Require(output->data[0] == 100 && mono.As<WebRtcAudioFrame>()->numChannels == 1);
    *output = *outputBefore;

    GuardedPages hidden(sizeof(WebRtcAudioFrame));
    hidden.Protect(Access::None);
    WebRtcAudioFrame* const hiddenFrame[] = {first.get(), hidden.As<WebRtcAudioFrame>()};
    RequireInvalidArgument([&] { CombineRaw(combiner, hiddenFrame, 2, 1, 16000, 1, output.get()); });
    Require(std::memcmp(output.get(), outputBefore.get(), sizeof(WebRtcAudioFrame)) == 0);

    GuardedPages list(2 * combinerPages.pageSize);
    auto* tail = list.As<WebRtcAudioFrame*>(list.pageSize - sizeof(pair));
    tail[0] = first.get();
    tail[1] = second.get();
    list.Protect(Access::None, list.pageSize);
    RequireInvalidArgument([&] { CombineRaw(combiner, tail, std::size_t{1} << 40, 1, 16000, 1, output.get()); });
    RequireInvalidArgument([&] { CombineRaw(combiner, tail, 3, 1, 16000, 1, output.get()); });
    Require(std::memcmp(output.get(), outputBefore.get(), sizeof(WebRtcAudioFrame)) == 0);
    CombineRaw(combiner, tail, 2, 1, 16000, 1, output.get());
    Require(output->data[0] == 100);
    Require(allocations == allocationsBefore + 1);
}

std::int16_t ExpectedDownmix(const WebRtcAudioFrame& stereo, std::size_t index) {
    return static_cast<std::int16_t>((std::int32_t{stereo.data[2 * index]} + stereo.data[2 * index + 1]) / 2);
}

void TestLaterFrameFailureLeavesEarlierFramesUnchanged() {
    Combiner combiner(false);
    auto first = Filled(16000, 2, 0);
    for (std::size_t i = 0; i < 320; ++i)
        first->data[i] = static_cast<std::int16_t>(i % 2 ? 40 : 20);
    const auto firstBefore = std::make_unique<WebRtcAudioFrame>(*first);
    auto output = Filled(16000, 1, 7);
    const auto outputBefore = std::make_unique<WebRtcAudioFrame>(*output);

    GuardedPages readOnly(sizeof(WebRtcAudioFrame));
    *readOnly.As<WebRtcAudioFrame>() = *Filled(16000, 2, 300);
    readOnly.Protect(Access::ReadOnly);
    GuardedPages hidden(sizeof(WebRtcAudioFrame));
    hidden.Protect(Access::None);
    for (std::size_t streams : {std::size_t{1}, std::size_t{2}}) {
        WebRtcAudioFrame* const unwritable[] = {first.get(), readOnly.As<WebRtcAudioFrame>()};
        RequireInvalidArgument([&] { CombineRaw(combiner.object.get(), unwritable, 2, 1, 16000, streams, output.get()); });
        WebRtcAudioFrame* const unreadable[] = {first.get(), hidden.As<WebRtcAudioFrame>()};
        RequireInvalidArgument([&] { CombineRaw(combiner.object.get(), unreadable, 2, 1, 16000, streams, output.get()); });
        Require(std::memcmp(first.get(), firstBefore.get(), sizeof(WebRtcAudioFrame)) == 0);
        Require(std::memcmp(output.get(), outputBefore.get(), sizeof(WebRtcAudioFrame)) == 0);
    }
}

void TestRemixedFramesAreWrittenAfterEveryFrameIsRead() {
    for (std::size_t streams : {std::size_t{1}, std::size_t{2}}) {
        Combiner combiner(false);
        auto first = Filled(16000, 2, 1000);
        auto second = Filled(16000, 1, 200);
        WebRtcAudioFrame* const pointers[] = {first.get(), second.get()};
        std::memcpy(first->data, pointers, sizeof(pointers));
        const auto firstBefore = std::make_unique<WebRtcAudioFrame>(*first);
        auto output = Frame();
        CombineRaw(combiner.object.get(), reinterpret_cast<WebRtcAudioFrame* const*>(first->data), streams, 1, 16000, streams, output.get());
        Require(first->numChannels == 1 && output->numChannels == 1 && output->samplesPerChannel == 160);
        for (std::size_t i = 0; i < 160; ++i) {
            const std::int16_t downmixed = ExpectedDownmix(*firstBefore, i);
            const std::int32_t mixed = streams == 1 ? downmixed : std::clamp(std::int32_t{downmixed} + 200, -32768, 32767);
            Require(first->data[i] == downmixed && output->data[i] == mixed);
        }
    }
}

void TestConstructorAndDestructor() {
    auto object = std::make_unique<WebRtcFrameCombiner>();
    std::memset(static_cast<void*>(object.get()), 0x5a, sizeof(*object));
    _ZN6webrtc13FrameCombinerC1Eb_nid_postfix(object.get(), true);
    const WebRtcFrameCombiner& c = *object;
    void* dumper = c.dataDumper;
    Require(dumper != nullptr && c.useLimiter);
    Require(c.limiter.apmDataDumper == dumper && c.limiter.levelEstimator.apmDataDumper == dumper && c.limiter.interpGainCurve.apmDataDumper == dumper);
    Require(c.limiter.interpGainCurve.identityHistogram == nullptr && c.limiter.interpGainCurve.saturationHistogram == nullptr);
    Require(!c.limiter.interpGainCurve.stats.available && c.limiter.interpGainCurve.stats.region == 0 && c.limiter.interpGainCurve.stats.regionDurationFrames == 0);
    Require(c.limiter.interpGainCurve.stats.lookUpsIdentityRegion == 0 && c.limiter.interpGainCurve.stats.lookUpsSaturationRegion == 0);
    Require(c.limiter.levelEstimator.filterStateLevel == 0.0f);
    Require(c.limiter.levelEstimator.samplesInFrame == 480 && c.limiter.levelEstimator.samplesInSubFrame == 24);
    Require(c.limiter.lastScalingFactor == 1.0f && c.limiter.scalingFactors[0] == 0.0f && c.limiter.perSampleScalingFactors[479] == 0.0f);
    Require(c.mixingBuffer[0] == 0.0f && c.mixingBuffer[3839] == 0.0f);
    _ZN6webrtc13FrameCombinerD1Ev_nid_postfix(object.get());
    Require(lastFreed == dumper);
    _ZN6webrtc13FrameCombinerC1Eb_nid_postfix(object.get(), false);
    Require(!object->useLimiter);
    _ZN6webrtc13FrameCombinerD1Ev_nid_postfix(object.get());
}

void TestZeroFramesProduceSilence() {
    Combiner combiner(true);
    auto output = Filled(48000, 2, 1000);
    output->timestamp = 77;
    combiner.Combine({}, 2, 48000, 0, output.get());
    Require(output->muted && output->samplesPerChannel == 480 && output->numChannels == 2 && output->sampleRateHz == 48000);
    Require(output->timestamp == 0 && output->elapsedTimeMs == -1);
    Require(output->speechType == WebRtcAudioFrameSpeechUndefined && output->vadActivity == WebRtcAudioFrameVadUnknown);
    Require(output->channelLayout == WebRtcChannelLayoutStereo);
}

void TestOneStreamCopiesTheFrame() {
    Combiner combiner(true);
    auto input = Frame();
    std::array<std::int16_t, 320> data{};
    for (std::size_t i = 0; i < data.size(); ++i)
        data[i] = static_cast<std::int16_t>(i * 97 - 15000);
    _ZN6webrtc10AudioFrame11UpdateFrameEjPKsmiNS0_10SpeechTypeENS0_11VADActivityEm_nid_postfix(input.get(), 1234, data.data(), 160, 16000, 0, 1, 2);
    input->elapsedTimeMs = 50;
    input->ntpTimeMs = 9000;
    auto output = Frame();
    combiner.Combine({input.get()}, 2, 16000, 1, output.get());
    Require(!output->muted && output->samplesPerChannel == 160 && output->numChannels == 2 && output->sampleRateHz == 16000);
    Require(output->timestamp == 1234 && output->elapsedTimeMs == 50 && output->ntpTimeMs == 9000);
    Require(std::memcmp(output->data, data.data(), sizeof(data)) == 0);
    Require(combiner.object->mixingBuffer[0] == 0.0f);
}

void TestOneStreamUpmixesMonoInPlace() {
    Combiner combiner(false);
    auto input = Frame();
    const std::array<std::int16_t, 160> data = [] {
        std::array<std::int16_t, 160> values{};
        for (std::size_t i = 0; i < values.size(); ++i)
            values[i] = static_cast<std::int16_t>(i + 1);
        return values;
    }();
    _ZN6webrtc10AudioFrame11UpdateFrameEjPKsmiNS0_10SpeechTypeENS0_11VADActivityEm_nid_postfix(input.get(), 0, data.data(), 160, 16000, 0, 1, 1);
    auto output = Frame();
    combiner.Combine({input.get()}, 2, 16000, 1, output.get());
    Require(input->numChannels == 2 && output->numChannels == 2 && output->samplesPerChannel == 160);
    for (std::size_t i = 0; i < 160; ++i)
        Require(input->data[2 * i] == data[i] && input->data[2 * i + 1] == data[i] && output->data[2 * i] == data[i] && output->data[2 * i + 1] == data[i]);
}

void TestTwoStreamsSumAndSaturateWithoutLimiter() {
    Combiner combiner(false);
    auto first = Filled(48000, 2, 0);
    auto second = Filled(48000, 2, 0);
    for (std::size_t i = 0; i < 480; ++i) {
        first->data[2 * i] = 20000;
        second->data[2 * i] = 20000;
        first->data[2 * i + 1] = static_cast<std::int16_t>(i % 2 ? -20000 : 100);
        second->data[2 * i + 1] = static_cast<std::int16_t>(i % 2 ? -20000 : 200);
    }
    first->timestamp = 500;
    second->timestamp = 300;
    first->ntpTimeMs = 10;
    second->ntpTimeMs = 20;
    first->elapsedTimeMs = 7;
    second->elapsedTimeMs = 9;
    auto output = Frame();
    combiner.Combine({first.get(), second.get()}, 2, 48000, 2, output.get());
    Require(!output->muted && output->samplesPerChannel == 480 && output->numChannels == 2);
    Require(output->timestamp == 300 && output->ntpTimeMs == 10 && output->elapsedTimeMs == 9);
    for (std::size_t i = 0; i < 480; ++i) {
        Require(output->data[2 * i] == 32767);
        Require(output->data[2 * i + 1] == (i % 2 ? -32768 : 300));
    }
    Require(combiner.object->limiter.lastScalingFactor == 1.0f && !combiner.object->limiter.interpGainCurve.stats.available);
}

void TestStereoFramesDownmixToMonoByTruncatingAverage() {
    Combiner combiner(false);
    auto first = Filled(8000, 2, 0);
    auto second = Frame();
    _ZN6webrtc10AudioFrame11UpdateFrameEjPKsmiNS0_10SpeechTypeENS0_11VADActivityEm_nid_postfix(second.get(), 0, nullptr, 80, 8000, 0, 1, 1);
    for (std::size_t i = 0; i < 80; ++i) {
        first->data[2 * i] = static_cast<std::int16_t>(i % 2 ? -3 : 3);
        first->data[2 * i + 1] = static_cast<std::int16_t>(i % 2 ? -4 : 4);
    }
    auto output = Frame();
    combiner.Combine({first.get(), second.get()}, 1, 8000, 2, output.get());
    Require(first->numChannels == 1 && second->numChannels == 1 && second->muted);
    Require(output->numChannels == 1 && output->samplesPerChannel == 80);
    for (std::size_t i = 0; i < 80; ++i)
        Require(first->data[i] == (i % 2 ? -3 : 3) && output->data[i] == (i % 2 ? -3 : 3));
}

void TestLimiterInTheKneeRegion() {
    Combiner combiner(true);
    auto first = Filled(48000, 1, 15500);
    auto second = Filled(48000, 1, 15500);
    auto output = Frame();
    const float gain = -7.353257842623861507e-06f * 31000.0f + 1.224629044532775879f;
    const float firstSubframe = 1.0f * (1.0f - gain) + gain;
    const std::int16_t limited = static_cast<std::int16_t>(31000.0f * gain + 0.5f);
    combiner.Combine({first.get(), second.get()}, 1, 48000, 2, output.get());
    const WebRtcLimiter& limiter = combiner.object->limiter;
    Require(gain < 1.0f && limited < 31000);
    Require(limiter.levelEstimator.filterStateLevel == 31000.0f);
    Require(limiter.lastScalingFactor == gain && limiter.scalingFactors[0] == 1.0f && limiter.scalingFactors[20] == gain);
    Require(limiter.interpGainCurve.stats.available && limiter.interpGainCurve.stats.lookUpsKneeRegion == 20);
    Require(limiter.interpGainCurve.stats.lookUpsIdentityRegion == 0 && limiter.interpGainCurve.stats.region == 1);
    Require(limiter.interpGainCurve.stats.regionDurationFrames == 19);
    const std::int16_t unscaled = static_cast<std::int16_t>(31000.0f * firstSubframe + 0.5f);
    for (std::size_t i = 0; i < 24; ++i)
        Require(output->data[i] == unscaled);
    for (std::size_t i = 24; i < 480; ++i)
        Require(output->data[i] == limited);
    combiner.Combine({first.get(), second.get()}, 1, 48000, 2, output.get());
    for (std::size_t i = 0; i < 480; ++i)
        Require(output->data[i] == limited);
    Require(limiter.interpGainCurve.stats.lookUpsKneeRegion == 40 && limiter.interpGainCurve.stats.regionDurationFrames == 39);
}

void TestHighRatesMixOnly480SamplesPerChannel() {
    Combiner combiner(false);
    auto first = Filled(96000, 2, 1);
    auto second = Filled(96000, 2, 2);
    auto output = Frame();
    combiner.Combine({first.get(), second.get()}, 2, 96000, 2, output.get());
    Require(output->sampleRateHz == 96000 && output->samplesPerChannel == 480 && output->numChannels == 2);
    for (std::size_t i = 0; i < 960; ++i)
        Require(output->data[i] == 3);
}

void TestChannelCountIsCappedAtEight() {
    Combiner combiner(false);
    auto output = Frame();
    combiner.Combine({}, 12, 16000, 0, output.get());
    Require(output->numChannels == 8 && output->samplesPerChannel == 160 && output->channelLayout == WebRtcChannelLayout7_1);
}

void TestNonMultipleOf20WorksWithoutLimiter() {
    Combiner combiner(false);
    auto first = Filled(44100, 1, 5);
    auto second = Filled(44100, 1, 6);
    auto output = Frame();
    combiner.Combine({first.get(), second.get()}, 1, 44100, 2, output.get());
    Require(output->samplesPerChannel == 441 && output->data[0] == 11 && output->data[440] == 11);
}

void TestRejectsUpstreamPreconditions() {
    Combiner combiner(true);
    auto first = Filled(44100, 1, 5);
    auto second = Filled(44100, 1, 6);
    auto output = Frame();
    RequireInvalidArgument([&] { combiner.Combine({first.get(), second.get()}, 1, 44100, 2, output.get()); });
    RequireInvalidArgument([&] { combiner.Combine({}, 2, -1, 0, output.get()); });
    RequireInvalidArgument([&] { combiner.Combine({}, 8, 192000, 0, output.get()); });
    RequireInvalidArgument([&] { combiner.Combine({}, 2, 48000, 0, nullptr); });
    RequireInvalidArgument([] { _ZN6webrtc13FrameCombinerC1Eb_nid_postfix(nullptr, true); });
}

std::uintptr_t g_expectedHostWriteAddress = 0;
std::size_t g_expectedHostWriteSize = 0;
std::size_t g_expectedHostWriteHits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == g_expectedHostWriteSize)
        ++g_expectedHostWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

void TestHostWriteGuards() {
    GuardedPages roCombinerPages(sizeof(WebRtcFrameCombiner));
    auto* roCombiner = roCombinerPages.As<WebRtcFrameCombiner>();
    _ZN6webrtc13FrameCombinerC1Eb_nid_postfix(roCombiner, false);
    void* const dumper = roCombiner->dataDumper;
    roCombinerPages.Protect(Access::ReadOnly);

    auto first = Filled(16000, 1, 100);
    auto second = Filled(16000, 1, 200);
    WebRtcAudioFrame* const pair[] = {first.get(), second.get()};
    auto output = Filled(16000, 1, 7);

    GuardedPages roOutputPages(sizeof(WebRtcAudioFrame));
    *roOutputPages.As<WebRtcAudioFrame>() = *output;
    roOutputPages.Protect(Access::ReadOnly);

    GuardedPages roMonoPages(sizeof(WebRtcAudioFrame));
    *roMonoPages.As<WebRtcAudioFrame>() = *first;
    roMonoPages.Protect(Access::ReadOnly);
    WebRtcAudioFrame* const roMonoList[] = {roMonoPages.As<WebRtcAudioFrame>()};

    {
        const ScopedHostWriteHook hook;

        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roCombiner);
        g_expectedHostWriteSize = sizeof(WebRtcFrameCombiner);
        g_expectedHostWriteHits = 0;
        errno = 71;
        RequireInvalidArgument([&] { _ZN6webrtc13FrameCombinerC1Eb_nid_postfix(roCombiner, false); });
        Require(g_expectedHostWriteHits == 1 && errno == 71);

        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roCombiner) + offsetof(WebRtcFrameCombiner, dataDumper);
        g_expectedHostWriteSize = sizeof(void*);
        g_expectedHostWriteHits = 0;
        errno = 71;
        RequireInvalidArgument([&] { _ZN6webrtc13FrameCombinerD1Ev_nid_postfix(roCombiner); });
        Require(g_expectedHostWriteHits == 1 && errno == 71);

        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roOutputPages.As<WebRtcAudioFrame>());
        g_expectedHostWriteSize = sizeof(WebRtcAudioFrame);
        g_expectedHostWriteHits = 0;
        errno = 71;
        RequireInvalidArgument([&] { CombineRaw(roCombiner, pair, 2, 1, 16000, 1, roOutputPages.As<WebRtcAudioFrame>()); });
        Require(g_expectedHostWriteHits == 1 && errno == 71);

        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roMonoPages.As<WebRtcAudioFrame>());
        g_expectedHostWriteSize = sizeof(WebRtcAudioFrame);
        g_expectedHostWriteHits = 0;
        errno = 71;
        RequireInvalidArgument([&] { CombineRaw(roCombiner, roMonoList, 1, 2, 16000, 1, output.get()); });
        Require(g_expectedHostWriteHits == 1 && errno == 71);

        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roCombiner);
        g_expectedHostWriteSize = sizeof(WebRtcFrameCombiner);
        g_expectedHostWriteHits = 0;
        errno = 71;
        RequireInvalidArgument([&] { CombineRaw(roCombiner, pair, 2, 1, 16000, 2, output.get()); });
        Require(g_expectedHostWriteHits == 1 && errno == 71);
    }

    _ZdlPv_nid_postfix(dumper);
}

}

int main() {
    const std::array<void*, 10> api {
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    TestConstructorAndDestructor();
    TestZeroFramesProduceSilence();
    TestOneStreamCopiesTheFrame();
    TestOneStreamUpmixesMonoInPlace();
    TestTwoStreamsSumAndSaturateWithoutLimiter();
    TestStereoFramesDownmixToMonoByTruncatingAverage();
    TestLimiterInTheKneeRegion();
    TestHighRatesMixOnly480SamplesPerChannel();
    TestChannelCountIsCappedAtEight();
    TestNonMultipleOf20WorksWithoutLimiter();
    TestRejectsUpstreamPreconditions();
    TestInaccessibleGuestPointersThrow();
    TestLaterFrameFailureLeavesEarlierFramesUnchanged();
    TestHostWriteGuards();
    TestRemixedFramesAreWrittenAfterEveryFrameIsRead();
    return 0;
}
