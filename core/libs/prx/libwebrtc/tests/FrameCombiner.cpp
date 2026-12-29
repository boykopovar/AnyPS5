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
#include <new>
#include <source_location>
#include <stdexcept>
#include <unordered_set>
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
std::size_t failAllocationAt = 0;
std::unordered_set<void*> liveAllocations;

void* APS5_VABI TestAllocate(std::size_t size) {
    if (failAllocationAt != 0 && --failAllocationAt == 0)
        return nullptr;
    void* pointer = std::malloc(size);
    if (pointer) {
        ++allocations;
        liveAllocations.insert(pointer);
    }
    return pointer;
}
void APS5_VABI TestFree(void* pointer) {
    if (!pointer)
        return;
    if (liveAllocations.erase(pointer) != 1) {
        std::fprintf(stderr, "libwebrtc FrameCombiner unexpected free\n");
        std::abort();
    }
    lastFreed = pointer;
    std::free(pointer);
}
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

struct PacketInfoSpec {
    std::uint32_t ssrc = 0;
    std::vector<std::uint32_t> csrcs;
    std::uint8_t trivialSeed = 0;
    bool reserveEmptyCsrc = false;
};

WebRtcRtpPacketInfosData* MakePacketInfos(std::int32_t refCount, const std::vector<PacketInfoSpec>& specs, bool reserveEmptyEntries = false) {
    auto* data = static_cast<WebRtcRtpPacketInfosData*>(_Znwm_nid_postfix(sizeof(WebRtcRtpPacketInfosData)));
    WebRtcRtpPacketInfoEntry* entries = nullptr;
    const std::size_t capacityCount = specs.empty() && reserveEmptyEntries ? 1 : specs.size();
    if (capacityCount != 0)
        entries = static_cast<WebRtcRtpPacketInfoEntry*>(_Znwm_nid_postfix(capacityCount * sizeof(WebRtcRtpPacketInfoEntry)));
    for (std::size_t i = 0; i < specs.size(); ++i) {
        WebRtcRtpPacketInfoEntry entry{};
        entry.ssrc = specs[i].ssrc;
        const std::size_t csrcCapacity = specs[i].csrcs.empty() && specs[i].reserveEmptyCsrc ? 1 : specs[i].csrcs.size();
        if (csrcCapacity != 0) {
            entry.csrcsBegin = static_cast<std::uint32_t*>(_Znwm_nid_postfix(csrcCapacity * sizeof(std::uint32_t)));
            entry.csrcsEnd = entry.csrcsBegin + specs[i].csrcs.size();
            entry.csrcsCapacity = entry.csrcsBegin + csrcCapacity;
            if (!specs[i].csrcs.empty())
                std::memcpy(entry.csrcsBegin, specs[i].csrcs.data(), specs[i].csrcs.size() * sizeof(std::uint32_t));
        }
        for (std::size_t j = 0; j < sizeof(entry.trivial); ++j)
            entry.trivial[j] = static_cast<std::uint8_t>(specs[i].trivialSeed + j);
        entries[i] = entry;
    }
    return new (data) WebRtcRtpPacketInfosData{refCount, entries, entries + specs.size(), entries + capacityCount};
}

void RequireEntryMatches(const WebRtcRtpPacketInfoEntry& actual, const PacketInfoSpec& expected) {
    Require(actual.ssrc == expected.ssrc);
    Require(actual.csrcsCapacity == actual.csrcsEnd);
    if (expected.csrcs.empty()) {
        Require(actual.csrcsBegin == nullptr && actual.csrcsEnd == nullptr && actual.csrcsCapacity == nullptr);
    } else {
        Require(actual.csrcsBegin != nullptr && actual.csrcsEnd != nullptr);
        Require(static_cast<std::size_t>(actual.csrcsEnd - actual.csrcsBegin) == expected.csrcs.size());
        Require(std::memcmp(actual.csrcsBegin, expected.csrcs.data(), expected.csrcs.size() * sizeof(std::uint32_t)) == 0);
    }
    for (std::size_t j = 0; j < sizeof(actual.trivial); ++j)
        Require(actual.trivial[j] == static_cast<std::uint8_t>(expected.trivialSeed + j));
}

void RequirePacketInfosMatch(const WebRtcRtpPacketInfosData* actual, const std::vector<PacketInfoSpec>& expected) {
    if (expected.empty()) {
        Require(actual == nullptr);
        return;
    }
    Require(actual != nullptr);
    Require(actual->refCount.load() == 1);
    Require(actual->begin != nullptr && actual->end != nullptr);
    Require(static_cast<std::size_t>(actual->end - actual->begin) == expected.size());
    Require(actual->capacity == actual->end);
    for (std::size_t i = 0; i < expected.size(); ++i)
        RequireEntryMatches(actual->begin[i], expected[i]);
}

void RequirePacketInfosDisjoint(const WebRtcRtpPacketInfosData* actual, const WebRtcRtpPacketInfosData* source) {
    Require(actual != source);
    if (actual->begin && source->begin)
        Require(actual->begin != source->begin);
    const auto actualCount = static_cast<std::size_t>(actual->end - actual->begin);
    const auto sourceCount = static_cast<std::size_t>(source->end - source->begin);
    for (std::size_t i = 0; i < actualCount; ++i) {
        if (!actual->begin[i].csrcsBegin)
            continue;
        for (std::size_t j = 0; j < sourceCount; ++j)
            Require(actual->begin[i].csrcsBegin != source->begin[j].csrcsBegin);
    }
}

void DropPacketInfos(WebRtcRtpPacketInfosData* data) {
    auto owner = std::make_unique<WebRtcAudioFrame>();
    auto empty = std::make_unique<WebRtcAudioFrame>();
    owner->packetInfos = data;
    empty->muted = true;
    _ZN6webrtc10AudioFrame8CopyFromERKS0__nid_postfix(owner.get(), empty.get());
    Require(owner->packetInfos == nullptr);
}

void TestPacketInfosEmptyCases() {
    for (std::size_t streams : {std::size_t{1}, std::size_t{2}}) {
        const std::size_t liveBefore = liveAllocations.size();
        {
            Combiner combiner(false);
            const std::vector<PacketInfoSpec> oldSpec{{11, {1, 2}, 0x10, false}};
            auto* oldInfos = MakePacketInfos(1, oldSpec);
            auto output = Filled(16000, 1, 7);
            output->packetInfos = oldInfos;

            combiner.Combine({}, 1, 16000, streams, output.get());
            Require(output->packetInfos == oldInfos && oldInfos->refCount.load() == 1);
            RequirePacketInfosMatch(static_cast<WebRtcRtpPacketInfosData*>(output->packetInfos), oldSpec);

            GuardedPages inaccessible(sizeof(WebRtcRtpPacketInfosData));
            inaccessible.Protect(Access::None);
            output->packetInfos = inaccessible.As<WebRtcRtpPacketInfosData>();
            combiner.Combine({}, 1, 16000, streams, output.get());
            Require(output->packetInfos == inaccessible.As<WebRtcRtpPacketInfosData>());

            output->packetInfos = oldInfos;
            auto nullFrame = Filled(16000, 1, 10);
            auto emptyFrame = Filled(16000, 1, 20);
            emptyFrame->packetInfos = MakePacketInfos(1, {});
            const std::size_t liveWithEmpty = liveAllocations.size();
            combiner.Combine({nullFrame.get(), emptyFrame.get()}, 1, 16000, streams, output.get());
            Require(output->packetInfos == nullptr);
            Require(liveAllocations.size() == liveWithEmpty - 3);
            DropPacketInfos(static_cast<WebRtcRtpPacketInfosData*>(emptyFrame->packetInfos));

            auto* sharedOld = MakePacketInfos(2, oldSpec);
            output->packetInfos = sharedOld;
            auto reservedEmpty = Filled(16000, 1, 30);
            reservedEmpty->packetInfos = MakePacketInfos(1, {}, true);
            combiner.Combine({reservedEmpty.get()}, 1, 16000, streams, output.get());
            Require(output->packetInfos == nullptr && sharedOld->refCount.load() == 1);
            DropPacketInfos(sharedOld);
            DropPacketInfos(static_cast<WebRtcRtpPacketInfosData*>(reservedEmpty->packetInfos));

            output->packetInfos = MakePacketInfos(1, {}, true);
            combiner.Combine({nullFrame.get()}, 1, 16000, streams, output.get());
            Require(output->packetInfos == nullptr);
        }
        Require(liveAllocations.size() == liveBefore);
    }
}

void TestPacketInfosMergeOrderAndDeepLifetime() {
    std::vector<std::uint32_t> largeCsrcs(1100);
    for (std::size_t i = 0; i < largeCsrcs.size(); ++i)
        largeCsrcs[i] = static_cast<std::uint32_t>(0x1000u + i);

    for (std::size_t streams : {std::size_t{1}, std::size_t{2}}) {
        const std::size_t liveBefore = liveAllocations.size();
        {
            Combiner combiner(false);
            const std::vector<PacketInfoSpec> specsA{
                {101, {10, 20}, 0x20, false},
                {102, {}, 0x40, true},
            };
            const std::vector<PacketInfoSpec> specsC{
                {203, largeCsrcs, 0x80, false},
            };
            const std::vector<PacketInfoSpec> expected{specsA[0], specsA[1], specsC[0]};

            auto frameA = Filled(16000, 1, 10);
            auto frameB = Filled(16000, 1, 20);
            auto frameC = Filled(16000, 1, 30);
            auto* infosA = MakePacketInfos(1, specsA);
            auto* infosC = MakePacketInfos(1, specsC);
            frameA->packetInfos = infosA;
            frameC->packetInfos = infosC;

            auto output = Filled(16000, 1, 0);
            output->packetInfos = MakePacketInfos(1, {{999, {5}, 0x01, false}});

            combiner.Combine({frameA.get(), frameB.get(), frameC.get()}, 1, 16000, streams, output.get());
            Require(output->data[0] == (streams == 1 ? 10 : 60));
            auto* merged = static_cast<WebRtcRtpPacketInfosData*>(output->packetInfos);
            RequirePacketInfosMatch(merged, expected);
            RequirePacketInfosDisjoint(merged, infosA);
            RequirePacketInfosDisjoint(merged, infosC);

            infosA->begin[0].csrcsBegin[0] = 0xdeadbeefu;
            infosA->begin[0].trivial[0] = 0xffu;
            infosC->begin[0].csrcsBegin[1099] = 0xbadc0de0u;
            DropPacketInfos(infosA);
            DropPacketInfos(infosC);
            frameA->packetInfos = nullptr;
            frameC->packetInfos = nullptr;
            RequirePacketInfosMatch(merged, expected);
            DropPacketInfos(merged);
            output->packetInfos = nullptr;

            auto* dupInfos = MakePacketInfos(1, specsA);
            frameA->packetInfos = dupInfos;
            combiner.Combine({frameA.get(), frameA.get()}, 1, 16000, streams, output.get());
            auto* duplicated = static_cast<WebRtcRtpPacketInfosData*>(output->packetInfos);
            RequirePacketInfosMatch(duplicated, {specsA[0], specsA[1], specsA[0], specsA[1]});
            Require(dupInfos->refCount.load() == 1);
            Require(duplicated->begin[0].csrcsBegin != duplicated->begin[2].csrcsBegin);
            duplicated->begin[0].csrcsBegin[0] = 777;
            Require(duplicated->begin[2].csrcsBegin[0] == 10);
            DropPacketInfos(duplicated);
            output->packetInfos = nullptr;

            auto frameD = Filled(16000, 1, 40);
            dupInfos->refCount.fetch_add(1);
            frameD->packetInfos = dupInfos;
            combiner.Combine({frameA.get(), frameD.get()}, 1, 16000, streams, output.get());
            auto* sharedMerged = static_cast<WebRtcRtpPacketInfosData*>(output->packetInfos);
            RequirePacketInfosMatch(sharedMerged, {specsA[0], specsA[1], specsA[0], specsA[1]});
            Require(dupInfos->refCount.load() == 2);
            Require(sharedMerged->begin[0].csrcsBegin != sharedMerged->begin[2].csrcsBegin);
            DropPacketInfos(sharedMerged);
            output->packetInfos = nullptr;

            frameD->packetInfos = nullptr;
            output->packetInfos = dupInfos;
            auto* infosC2 = MakePacketInfos(1, specsC);
            frameC->packetInfos = infosC2;
            combiner.Combine({frameA.get(), frameC.get()}, 1, 16000, streams, output.get());
            Require(dupInfos->refCount.load() == 1);
            Require(infosC2->refCount.load() == 1);
            auto* replaced = static_cast<WebRtcRtpPacketInfosData*>(output->packetInfos);
            RequirePacketInfosMatch(replaced, expected);
            RequirePacketInfosDisjoint(replaced, dupInfos);
            RequirePacketInfosDisjoint(replaced, infosC2);
            DropPacketInfos(dupInfos);
            DropPacketInfos(infosC2);
            DropPacketInfos(replaced);
        }
        Require(liveAllocations.size() == liveBefore);
    }
}

template<typename T>
auto Snapshot(const T& value) {
    auto bytes = std::make_unique<unsigned char[]>(sizeof(T));
    std::memcpy(bytes.get(), &value, sizeof(T));
    return bytes;
}

void TestPacketInfosAllocationFailureRollsBack() {
    for (std::size_t streams : {std::size_t{1}, std::size_t{2}}) {
        const std::size_t baseLive = liveAllocations.size();
        {
            Combiner combiner(false);
            const std::vector<PacketInfoSpec> inputSpecs{
                {301, {1, 2}, 0x30, false},
                {302, {3, 4, 5}, 0x60, false},
            };
            const std::vector<PacketInfoSpec> oldSpecs{{901, {9}, 0x09, false}};
            auto first = Filled(16000, 2, 100);
            auto* inputInfos = MakePacketInfos(1, inputSpecs);
            first->packetInfos = inputInfos;
            auto output = Filled(16000, 1, 7);
            auto* oldInfos = MakePacketInfos(1, oldSpecs);
            output->packetInfos = oldInfos;

            const auto firstBefore = Snapshot(*first);
            const auto outputBefore = Snapshot(*output);
            const auto combinerBefore = Snapshot(*combiner.object);
            const std::size_t liveBefore = liveAllocations.size();

            for (std::size_t step = 1; step <= 4; ++step) {
                failAllocationAt = step;
                errno = 73;
                bool threw = false;
                try {
                    combiner.Combine({first.get()}, 1, 16000, streams, output.get());
                } catch (const std::bad_alloc&) {
                    threw = true;
                }
                failAllocationAt = 0;
                Require(threw && errno == 73);
                Require(liveAllocations.size() == liveBefore);
                Require(std::memcmp(first.get(), firstBefore.get(), sizeof(WebRtcAudioFrame)) == 0);
                Require(std::memcmp(output.get(), outputBefore.get(), sizeof(WebRtcAudioFrame)) == 0);
                Require(std::memcmp(combiner.object.get(), combinerBefore.get(), sizeof(WebRtcFrameCombiner)) == 0);
                Require(oldInfos->refCount.load() == 1);
                RequirePacketInfosMatch(oldInfos, oldSpecs);
                Require(inputInfos->refCount.load() == 1);
                RequirePacketInfosMatch(inputInfos, inputSpecs);
            }

            combiner.Combine({first.get()}, 1, 16000, streams, output.get());
            Require(first->numChannels == 1);
            RequirePacketInfosMatch(static_cast<WebRtcRtpPacketInfosData*>(output->packetInfos), inputSpecs);
            DropPacketInfos(inputInfos);
            DropPacketInfos(static_cast<WebRtcRtpPacketInfosData*>(output->packetInfos));
        }
        Require(liveAllocations.size() == baseLive);
    }
}

void TestPacketInfosValidationAndGuards() {
    const std::size_t baseLive = liveAllocations.size();
    {
        Combiner combiner(false);
        const std::vector<PacketInfoSpec> validSpecs{{401, {7, 8}, 0x55, false}};
        const std::vector<PacketInfoSpec> oldSpecs{{501, {4}, 0x22, false}};

        GuardedPages roCsrcs(sizeof(std::uint32_t) * 2);
        roCsrcs.As<std::uint32_t>()[0] = 7;
        roCsrcs.As<std::uint32_t>()[1] = 8;
        roCsrcs.Protect(Access::ReadOnly);

        GuardedPages roEntry(sizeof(WebRtcRtpPacketInfoEntry));
        auto* entry = roEntry.As<WebRtcRtpPacketInfoEntry>();
        std::memset(entry, 0, sizeof(*entry));
        entry->ssrc = 401;
        entry->csrcsBegin = roCsrcs.As<std::uint32_t>();
        entry->csrcsEnd = entry->csrcsBegin + 2;
        entry->csrcsCapacity = entry->csrcsEnd;
        for (std::size_t j = 0; j < sizeof(entry->trivial); ++j)
            entry->trivial[j] = static_cast<std::uint8_t>(0x55 + j);
        roEntry.Protect(Access::ReadOnly);

        GuardedPages roInputInfos(sizeof(WebRtcRtpPacketInfosData));
        new (roInputInfos.As<WebRtcRtpPacketInfosData>()) WebRtcRtpPacketInfosData{1, entry, entry + 1, entry + 1};
        roInputInfos.Protect(Access::ReadOnly);

        auto input = Filled(16000, 1, 15);
        input->packetInfos = roInputInfos.As<WebRtcRtpPacketInfosData>();
        auto output = Filled(16000, 1, 7);
        combiner.Combine({input.get()}, 1, 16000, 1, output.get());
        RequirePacketInfosMatch(static_cast<WebRtcRtpPacketInfosData*>(output->packetInfos), validSpecs);
        DropPacketInfos(static_cast<WebRtcRtpPacketInfosData*>(output->packetInfos));
        output->packetInfos = nullptr;

        auto first = Filled(16000, 2, 100);
        auto* oldInfos = MakePacketInfos(1, oldSpecs);
        output->packetInfos = oldInfos;
        const auto firstBefore = Snapshot(*first);
        const auto outputBefore = Snapshot(*output);
        const std::size_t liveBefore = liveAllocations.size();

        auto checkRejected = [&](WebRtcAudioFrame* frame, std::size_t streams) {
            errno = 71;
            RequireInvalidArgument([&] { combiner.Combine({frame}, 1, 16000, streams, output.get()); });
            Require(errno == 71);
            Require(liveAllocations.size() == liveBefore);
            Require(std::memcmp(frame, firstBefore.get(), sizeof(WebRtcAudioFrame)) == 0);
            Require(std::memcmp(output.get(), outputBefore.get(), sizeof(WebRtcAudioFrame)) == 0);
            Require(oldInfos->refCount.load() == 1);
        };

        GuardedPages noneInfos(sizeof(WebRtcRtpPacketInfosData));
        noneInfos.Protect(Access::None);
        first->packetInfos = noneInfos.As<WebRtcRtpPacketInfosData>();
        std::memcpy(firstBefore.get(), first.get(), sizeof(WebRtcAudioFrame));
        checkRejected(first.get(), 1);
        checkRejected(first.get(), 2);

        WebRtcRtpPacketInfosData misalignedStorage[2]{};
        first->packetInfos = reinterpret_cast<unsigned char*>(&misalignedStorage[0]) + 4;
        std::memcpy(firstBefore.get(), first.get(), sizeof(WebRtcAudioFrame));
        checkRejected(first.get(), 1);

        WebRtcRtpPacketInfosData badTriple{1, nullptr, nullptr, reinterpret_cast<WebRtcRtpPacketInfoEntry*>(0x10)};
        first->packetInfos = &badTriple;
        std::memcpy(firstBefore.get(), first.get(), sizeof(WebRtcAudioFrame));
        checkRejected(first.get(), 1);

        GuardedPages hugeEntries(noneInfos.pageSize * 2);
        auto* hugeEntryStart = hugeEntries.As<WebRtcRtpPacketInfoEntry>();
        hugeEntries.Protect(Access::None, hugeEntries.pageSize);
        WebRtcRtpPacketInfosData hugeData{
            1, hugeEntryStart,
            reinterpret_cast<WebRtcRtpPacketInfoEntry*>(reinterpret_cast<std::uintptr_t>(hugeEntryStart) + sizeof(WebRtcRtpPacketInfoEntry) * (std::size_t{1} << 20)),
            reinterpret_cast<WebRtcRtpPacketInfoEntry*>(reinterpret_cast<std::uintptr_t>(hugeEntryStart) + sizeof(WebRtcRtpPacketInfoEntry) * (std::size_t{1} << 20))};
        first->packetInfos = &hugeData;
        std::memcpy(firstBefore.get(), first.get(), sizeof(WebRtcAudioFrame));
        checkRejected(first.get(), 1);

        GuardedPages hugeCsrcs(noneInfos.pageSize * 2);
        auto* hugeCsrcStart = hugeCsrcs.As<std::uint32_t>();
        hugeCsrcs.Protect(Access::None, hugeCsrcs.pageSize);
        WebRtcRtpPacketInfoEntry hugeCsrcEntry{};
        hugeCsrcEntry.csrcsBegin = hugeCsrcStart;
        hugeCsrcEntry.csrcsEnd = reinterpret_cast<std::uint32_t*>(reinterpret_cast<std::uintptr_t>(hugeCsrcStart) + (std::size_t{1} << 22));
        hugeCsrcEntry.csrcsCapacity = hugeCsrcEntry.csrcsEnd;
        WebRtcRtpPacketInfosData hugeCsrcData{1, &hugeCsrcEntry, &hugeCsrcEntry + 1, &hugeCsrcEntry + 1};
        first->packetInfos = &hugeCsrcData;
        std::memcpy(firstBefore.get(), first.get(), sizeof(WebRtcAudioFrame));
        checkRejected(first.get(), 1);

        first->packetInfos = nullptr;
        output->packetInfos = noneInfos.As<WebRtcRtpPacketInfosData>();
        std::memcpy(firstBefore.get(), first.get(), sizeof(WebRtcAudioFrame));
        std::memcpy(outputBefore.get(), output.get(), sizeof(WebRtcAudioFrame));
        checkRejected(first.get(), 1);

        WebRtcRtpPacketInfosData zeroRefOld{0, nullptr, nullptr, nullptr};
        output->packetInfos = &zeroRefOld;
        std::memcpy(outputBefore.get(), output.get(), sizeof(WebRtcAudioFrame));
        checkRejected(first.get(), 1);
        Require(zeroRefOld.refCount.load() == 0);

        WebRtcRtpPacketInfoEntry badOldEntry{};
        badOldEntry.csrcsBegin = reinterpret_cast<std::uint32_t*>(0x102);
        badOldEntry.csrcsEnd = badOldEntry.csrcsBegin;
        badOldEntry.csrcsCapacity = badOldEntry.csrcsBegin;
        WebRtcRtpPacketInfosData badOldData{1, &badOldEntry, &badOldEntry + 1, &badOldEntry + 1};
        output->packetInfos = &badOldData;
        std::memcpy(outputBefore.get(), output.get(), sizeof(WebRtcAudioFrame));
        checkRejected(first.get(), 1);
        Require(badOldData.refCount.load() == 1);

        auto* overlapOld = reinterpret_cast<WebRtcRtpPacketInfosData*>(output.get());
        output->packetInfos = overlapOld;
        std::memcpy(outputBefore.get(), output.get(), sizeof(WebRtcAudioFrame));
        checkRejected(first.get(), 1);

        GuardedPages roOld(sizeof(WebRtcRtpPacketInfosData));
        new (roOld.As<WebRtcRtpPacketInfosData>()) WebRtcRtpPacketInfosData{1, nullptr, nullptr, nullptr};
        roOld.Protect(Access::ReadOnly);
        output->packetInfos = roOld.As<WebRtcRtpPacketInfosData>();
        std::memcpy(outputBefore.get(), output.get(), sizeof(WebRtcAudioFrame));
        {
            const ScopedHostWriteHook hook;
            g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roOld.As<WebRtcRtpPacketInfosData>());
            g_expectedHostWriteSize = sizeof(WebRtcRtpPacketInfosData);
            g_expectedHostWriteHits = 0;
            checkRejected(first.get(), 1);
            Require(g_expectedHostWriteHits == 1);
        }

        DropPacketInfos(oldInfos);
    }
    Require(liveAllocations.size() == baseLive);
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
    TestPacketInfosEmptyCases();
    TestPacketInfosMergeOrderAndDeepLifetime();
    TestPacketInfosAllocationFailureRollsBack();
    TestPacketInfosValidationAndGuards();
    return 0;
}
