#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/libc.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <source_location>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

std::unordered_map<void*, std::size_t> allocations;
std::size_t allocationCount = 0;
std::size_t failingAllocation = 0;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc AudioMixerImpl check failed at line %u\n", location.line());
    std::abort();
}

template<typename TException, typename TAction>
void RequireThrows(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const TException&) {
        return;
    }
    Require(false, location);
}

void* APS5_VABI Allocate_nid_no_patch(std::size_t size) {
    if (failingAllocation != 0 && ++allocationCount == failingAllocation)
        return nullptr;
    auto* pointer = std::malloc(size);
    if (pointer)
        allocations.emplace(pointer, size);
    return pointer;
}

void APS5_VABI Free_nid_no_patch(void* pointer) {
    if (!pointer)
        return;
    Require(allocations.erase(pointer) == 1);
    std::free(pointer);
}

void* APS5_VABI Calloc_nid_no_patch(std::size_t count, std::size_t size) {
    auto* pointer = Allocate_nid_no_patch(count * size);
    if (pointer)
        std::memset(pointer, 0, count * size);
    return pointer;
}

void* APS5_VABI Reallocate_nid_no_patch(void* pointer, std::size_t size) {
    if (pointer)
        Require(allocations.erase(pointer) == 1);
    auto* moved = std::realloc(pointer, size);
    if (moved)
        allocations.emplace(moved, size);
    return moved;
}

void* APS5_VABI Align_nid_no_patch(std::size_t, std::size_t size) { return Allocate_nid_no_patch(size); }
void* APS5_VABI Realign_nid_no_patch(void* pointer, std::size_t size, std::size_t) { return Reallocate_nid_no_patch(pointer, size); }
int APS5_VABI PosixAlign_nid_no_patch(void** pointer, std::size_t alignment, std::size_t size) {
    *pointer = Align_nid_no_patch(alignment, size);
    return *pointer ? 0 : 12;
}

constexpr std::int32_t FrameNormal = 0;
constexpr std::int32_t FrameMuted = 1;
constexpr std::int32_t FrameError = 2;

struct TestSource {
    const void* vtable;
    std::int32_t preferredRate;
    std::int32_t info;
    std::int16_t value;
    std::size_t channels;
    std::uint32_t timestamp;
    WebRtcRtpPacketInfosData* packetInfos;
    int calls;
    std::int32_t lastRate;
    WebRtcAudioFrame* lastFrame;
};

std::int32_t APS5_VABI SourceGetAudioFrameWithInfo(TestSource* source, std::int32_t rate, WebRtcAudioFrame* frame) {
    ++source->calls;
    source->lastRate = rate;
    source->lastFrame = frame;
    if (source->info == FrameNormal) {
        const std::size_t samples = static_cast<std::size_t>(rate / 100);
        std::vector<std::int16_t> data(samples * source->channels);
        for (std::size_t i = 0; i < data.size(); ++i)
            data[i] = static_cast<std::int16_t>(source->value + static_cast<std::int16_t>(i % 7));
        _ZN6webrtc10AudioFrame11UpdateFrameEjPKsmiNS0_10SpeechTypeENS0_11VADActivityEm_nid_postfix(
            frame, source->timestamp, data.data(), samples, rate, WebRtcAudioFrameSpeechUndefined, WebRtcAudioFrameVadUnknown, source->channels);
    }
    if (source->packetInfos) {
        frame->packetInfos = source->packetInfos;
        source->packetInfos = nullptr;
    }
    return source->info;
}

std::int32_t APS5_VABI SourceSsrc(const TestSource*) { return 0; }
std::int32_t APS5_VABI SourcePreferredSampleRate(const TestSource* source) { return source->preferredRate; }
void APS5_VABI SourceDestroy(TestSource*) {}

void* const SourceVtable[] = {
    reinterpret_cast<void*>(&SourceGetAudioFrameWithInfo), reinterpret_cast<void*>(&SourceSsrc),
    reinterpret_cast<void*>(&SourcePreferredSampleRate), reinterpret_cast<void*>(&SourceDestroy), reinterpret_cast<void*>(&SourceDestroy)};

TestSource Source(std::int32_t preferredRate, std::int32_t info, std::int16_t value, std::size_t channels) {
    return TestSource{SourceVtable, preferredRate, info, value, channels, 0, nullptr, 0, 0, nullptr};
}

WebRtcAudioMixerSource* AsSource(TestSource& source) {
    return reinterpret_cast<WebRtcAudioMixerSource*>(&source);
}

template<typename TFunction> TFunction Slot(const WebRtcAudioMixerImpl* mixer, std::size_t slot) {
    return reinterpret_cast<TFunction>(static_cast<void* const*>(const_cast<void*>(mixer->vtable))[slot]);
}

void AddRef(WebRtcAudioMixerImpl* mixer) { Slot<void(APS5_VABI*)(const WebRtcAudioMixerImpl*)>(mixer, 0)(mixer); }
std::int32_t Release(WebRtcAudioMixerImpl* mixer) { return Slot<std::int32_t(APS5_VABI*)(const WebRtcAudioMixerImpl*)>(mixer, 1)(mixer); }
bool AddSource(WebRtcAudioMixerImpl* mixer, TestSource& source) {
    return Slot<bool(APS5_VABI*)(WebRtcAudioMixerImpl*, WebRtcAudioMixerSource*)>(mixer, 4)(mixer, AsSource(source));
}
void RemoveSource(WebRtcAudioMixerImpl* mixer, TestSource& source) {
    Slot<void(APS5_VABI*)(WebRtcAudioMixerImpl*, WebRtcAudioMixerSource*)>(mixer, 5)(mixer, AsSource(source));
}
void Mix(WebRtcAudioMixerImpl* mixer, std::size_t channels, WebRtcAudioFrame* frame) {
    Slot<void(APS5_VABI*)(WebRtcAudioMixerImpl*, std::size_t, WebRtcAudioFrame*)>(mixer, 6)(mixer, channels, frame);
}
bool HasOneRef(WebRtcAudioMixerImpl* mixer) { return Slot<bool(APS5_VABI*)(const WebRtcAudioMixerImpl*)>(mixer, 7)(mixer); }

WebRtcAudioMixerImpl* Create() {
    WebRtcAudioMixerImpl* mixer = nullptr;
    Require(_ZN6webrtc14AudioMixerImpl6CreateEv_nid_postfix(&mixer) == &mixer);
    Require(mixer != nullptr);
    return mixer;
}

bool MixerAllocated(std::uintptr_t address, std::size_t offset) {
    for (const auto& [pointer, size] : allocations)
        if (size == sizeof(WebRtcAudioMixerImpl) && address == reinterpret_cast<std::uintptr_t>(pointer) + offset)
            return true;
    return false;
}

bool MixerAllocated() {
    for (const auto& [pointer, size] : allocations)
        if (size == sizeof(WebRtcAudioMixerImpl))
            return true;
    return false;
}

struct ThrowingWrite {
    std::uintptr_t result = 0;
    bool mixerMutex = false;
    bool fired = false;
    bool sourceFrame = false;
};

ThrowingWrite throwingWrite;

bool SourceFrameAllocated(std::uintptr_t address) {
    for (const auto& [pointer, size] : allocations) {
        const auto frame = reinterpret_cast<std::uintptr_t>(pointer) + offsetof(WebRtcAudioMixerSourceStatus, audioFrame);
        if (size == sizeof(WebRtcAudioMixerSourceStatus) && address >= frame && address < frame + sizeof(WebRtcAudioFrame))
            return true;
    }
    return false;
}

void ThrowingHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (throwingWrite.fired)
        return;
    const bool pointerWrite = bytes == sizeof(void*);
    const bool publishing = pointerWrite && throwingWrite.result != 0 && address == throwingWrite.result && MixerAllocated();
    const bool mutex = pointerWrite && throwingWrite.mixerMutex && MixerAllocated(address, offsetof(WebRtcAudioMixerImpl, mutex));
    const bool frame = throwingWrite.sourceFrame && SourceFrameAllocated(address);
    if (!publishing && !mutex && !frame)
        return;
    throwingWrite.fired = true;
    throw std::runtime_error("host write hook");
}

struct ScopedThrowingHook {
    explicit ScopedThrowingHook(const ThrowingWrite& write) {
        throwingWrite = write;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ThrowingHostWriteHook);
    }
    ~ScopedThrowingHook() { GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr); }
    ScopedThrowingHook(const ScopedThrowingHook&) = delete;
    ScopedThrowingHook& operator=(const ScopedThrowingHook&) = delete;
};

std::unique_ptr<WebRtcAudioFrame> Frame() {
    auto frame = std::make_unique<WebRtcAudioFrame>();
    _ZN6webrtc10AudioFrameC1Ev_nid_postfix(frame.get());
    return frame;
}

WebRtcRtpPacketInfosData* PacketInfos(std::size_t count) {
    auto* data = static_cast<WebRtcRtpPacketInfosData*>(_Znwm_nid_postfix(sizeof(WebRtcRtpPacketInfosData)));
    auto* entries = static_cast<WebRtcRtpPacketInfoEntry*>(_Znwm_nid_postfix(count * sizeof(WebRtcRtpPacketInfoEntry)));
    std::memset(entries, 0, count * sizeof(WebRtcRtpPacketInfoEntry));
    return new (data) WebRtcRtpPacketInfosData{1, entries, entries + count, entries + count};
}

struct CapturedLine {
    std::string message;
    std::string filename;
    std::int32_t line;
    std::int32_t severity;
};

struct CaptureSink {
    WebRtcLogSink sink;
    std::vector<CapturedLine> lines;
};

void APS5_VABI SinkDestroy(WebRtcLogSink*) {}

void APS5_VABI CaptureLine(WebRtcLogSink* sink, const WebRtcLogLineRef* line) {
    reinterpret_cast<CaptureSink*>(sink)->lines.push_back({std::string(WebRtcGuestStringData(line->message), line->message.size),
                                                           std::string(line->filename.data, line->filename.size), line->line, line->severity});
}

void* const SinkVtable[] = {
    reinterpret_cast<void*>(&SinkDestroy), reinterpret_cast<void*>(&SinkDestroy), nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
    reinterpret_cast<void*>(&CaptureLine)};

void TestCreateAndReferenceCounting() {
    RequireThrows<std::invalid_argument>([] { _ZN6webrtc14AudioMixerImpl6CreateEv_nid_postfix(nullptr); });
    const std::size_t before = allocations.size();
    WebRtcAudioMixerImpl* mixer = Create();
    Require(allocations.size() > before);
    Require(mixer->refCount.load() == 1 && HasOneRef(mixer));
    Require(mixer->sourcesFirst == nullptr && mixer->sourcesLast == nullptr && mixer->maxSourceCountEver == 0);
    Require(mixer->frameCombiner.useLimiter);
    AddRef(mixer);
    Require(!HasOneRef(mixer));
    Require(Release(mixer) == 1);
    Require(HasOneRef(mixer));
    Require(Release(mixer) == 0);
    Require(allocations.size() == before);
}

void TestCreateReleasesEverythingWhenPublishingThrows() {
    const std::size_t before = allocations.size();
    auto* const untouched = reinterpret_cast<WebRtcAudioMixerImpl*>(static_cast<std::uintptr_t>(0x5a5a5a5a));
    WebRtcAudioMixerImpl* result = untouched;
    {
        const ScopedThrowingHook hook({reinterpret_cast<std::uintptr_t>(&result), false, false});
        RequireThrows<std::runtime_error>([&] { _ZN6webrtc14AudioMixerImpl6CreateEv_nid_postfix(&result); });
        Require(throwingWrite.fired);
    }
    Require(result == untouched && allocations.size() == before);
}

void TestCreateReleasesEverythingWhenTheMutexCannotBeInitialized() {
    const std::size_t before = allocations.size();
    auto* const untouched = reinterpret_cast<WebRtcAudioMixerImpl*>(static_cast<std::uintptr_t>(0x5a5a5a5a));
    WebRtcAudioMixerImpl* result = untouched;
    {
        const ScopedThrowingHook hook({0, true, false});
        RequireThrows<std::runtime_error>([&] { _ZN6webrtc14AudioMixerImpl6CreateEv_nid_postfix(&result); });
        Require(throwingWrite.fired);
    }
    Require(result == untouched && allocations.size() == before);
    Require(Release(Create()) == 0 && allocations.size() == before);
}

void TestMixWithoutSourcesIsSilentAt48kHz() {
    WebRtcAudioMixerImpl* mixer = Create();
    auto output = Frame();
    output->timestamp = 99;
    Mix(mixer, 2, output.get());
    Require(output->muted && output->sampleRateHz == 48000 && output->samplesPerChannel == 480 && output->numChannels == 2);
    Require(output->timestamp == 0 && output->elapsedTimeMs == -1);
    Require(Release(mixer) == 0);
}

void TestOneSourceIsCopiedAtItsRate() {
    WebRtcAudioMixerImpl* mixer = Create();
    TestSource source = Source(16000, FrameNormal, 1200, 1);
    source.timestamp = 4321;
    Require(AddSource(mixer, source));
    Require(mixer->maxSourceCountEver == 1);
    auto output = Frame();
    Mix(mixer, 1, output.get());
    Require(source.calls == 1 && source.lastRate == 16000);
    Require(source.lastFrame == &mixer->sourcesFirst[0]->audioFrame);
    Require(!output->muted && output->sampleRateHz == 16000 && output->samplesPerChannel == 160 && output->numChannels == 1);
    Require(output->timestamp == 4321);
    for (std::size_t i = 0; i < 160; ++i)
        Require(output->data[i] == static_cast<std::int16_t>(1200 + i % 7));
    Require(Release(mixer) == 0);
}

void TestOutputRateRoundsTheHighestPreferenceUp() {
    WebRtcAudioMixerImpl* mixer = Create();
    TestSource low = Source(8000, FrameMuted, 0, 1);
    TestSource odd = Source(22050, FrameMuted, 0, 1);
    Require(AddSource(mixer, low) && AddSource(mixer, odd));
    auto output = Frame();
    Mix(mixer, 1, output.get());
    Require(low.lastRate == 32000 && odd.lastRate == 32000 && output->sampleRateHz == 32000 && output->samplesPerChannel == 320);
    odd.preferredRate = 0;
    low.preferredRate = -5;
    Mix(mixer, 1, output.get());
    Require(low.lastRate == 8000 && output->sampleRateHz == 8000);
    odd.preferredRate = 96000;
    const int calls = low.calls;
    RequireThrows<std::runtime_error>([&] { Mix(mixer, 1, output.get()); });
    Require(low.calls == calls);
    odd.preferredRate = 48000;
    Mix(mixer, 1, output.get());
    Require(low.lastRate == 48000);
    Require(Release(mixer) == 0);
}

void TestTwoSourcesMixLikeTheFrameCombiner() {
    WebRtcAudioMixerImpl* mixer = Create();
    TestSource first = Source(48000, FrameNormal, 9000, 2);
    TestSource second = Source(32000, FrameNormal, 12000, 2);
    TestSource muted = Source(16000, FrameMuted, 0, 2);
    first.timestamp = 700;
    second.timestamp = 500;
    Require(AddSource(mixer, first) && AddSource(mixer, second) && AddSource(mixer, muted));
    Require(mixer->maxSourceCountEver == 3);
    auto output = Frame();
    Mix(mixer, 2, output.get());
    Require(first.calls == 1 && second.calls == 1 && muted.calls == 1);

    auto expectedFirst = Frame();
    auto expectedSecond = Frame();
    TestSource replayFirst = Source(48000, FrameNormal, 9000, 2);
    TestSource replaySecond = Source(32000, FrameNormal, 12000, 2);
    replayFirst.timestamp = 700;
    replaySecond.timestamp = 500;
    SourceGetAudioFrameWithInfo(&replayFirst, 48000, expectedFirst.get());
    SourceGetAudioFrameWithInfo(&replaySecond, 48000, expectedSecond.get());
    auto combiner = std::make_unique<WebRtcFrameCombiner>();
    _ZN6webrtc13FrameCombinerC1Eb_nid_postfix(combiner.get(), true);
    auto expected = Frame();
    const std::array<WebRtcAudioFrame*, 2> frames{expectedFirst.get(), expectedSecond.get()};
    _ZN6webrtc13FrameCombiner7CombineEN3rtc9ArrayViewIKPNS_10AudioFrameELln4711EEEmimS4__nid_postfix(
        combiner.get(), {frames.data(), frames.size()}, 2, 48000, 3, expected.get());
    _ZN6webrtc13FrameCombinerD1Ev_nid_postfix(combiner.get());
    Require(!output->muted && output->sampleRateHz == 48000 && output->samplesPerChannel == 480 && output->numChannels == 2);
    Require(output->timestamp == expected->timestamp && output->timestamp == 500);
    Require(std::memcmp(output->data, expected->data, 960 * sizeof(std::int16_t)) == 0);
    Require(Release(mixer) == 0);
}

void TestErrorSourcesAreLoggedAndSkipped() {
    CaptureSink capture{{SinkVtable, nullptr, 0}, {}};
    _ZN3rtc10LogMessage14AddLogToStreamEPNS_7LogSinkENS_15LoggingSeverityE_nid_postfix(&capture.sink, WebRtcLsWarning);
    WebRtcAudioMixerImpl* mixer = Create();
    TestSource failing = Source(16000, FrameError, 5, 1);
    TestSource muted = Source(16000, FrameMuted, 5, 1);
    Require(AddSource(mixer, failing) && AddSource(mixer, muted));
    auto output = Frame();
    Mix(mixer, 1, output.get());
    _ZN3rtc10LogMessage17RemoveLogToStreamEPNS_7LogSinkE_nid_postfix(&capture.sink);
    Require(failing.calls == 1 && muted.calls == 1);
    Require(output->sampleRateHz == 16000 && output->samplesPerChannel == 160);
    Require(capture.lines.size() == 1);
    Require(capture.lines[0].message == "GetAudioFromSources: failed to GetAudioFrameWithInfo() from source\n");
    Require(capture.lines[0].filename == "audio_mixer_impl.cc" && capture.lines[0].line == 137 && capture.lines[0].severity == WebRtcLsWarning);
    Require(Release(mixer) == 0);
}

void TestRemoveSource() {
    WebRtcAudioMixerImpl* mixer = Create();
    TestSource first = Source(16000, FrameMuted, 0, 1);
    TestSource second = Source(16000, FrameMuted, 0, 1);
    TestSource absent = Source(16000, FrameMuted, 0, 1);
    Require(AddSource(mixer, first) && AddSource(mixer, second) && AddSource(mixer, first));
    auto output = Frame();
    Mix(mixer, 1, output.get());
    Require(first.calls == 2 && second.calls == 1);
    RemoveSource(mixer, first);
    Require(mixer->sourcesLast - mixer->sourcesFirst == 2 && mixer->maxSourceCountEver == 3);
    Mix(mixer, 1, output.get());
    Require(first.calls == 3 && second.calls == 2);
    RequireThrows<std::runtime_error>([&] { RemoveSource(mixer, absent); });
    RemoveSource(mixer, first);
    RemoveSource(mixer, second);
    Mix(mixer, 1, output.get());
    Require(first.calls == 3 && second.calls == 2);
    Require(output->muted && output->sampleRateHz == 48000);
    Require(AddSource(mixer, second));
    Mix(mixer, 1, output.get());
    Require(second.calls == 3);
    Require(Release(mixer) == 0);
}

void TestAddSourceSurvivesAllocationFailure() {
    const std::size_t before = allocations.size();
    TestSource source = Source(16000, FrameNormal, 1200, 1);
    for (std::size_t failing = 1; failing <= 4; ++failing) {
        WebRtcAudioMixerImpl* mixer = Create();
        allocationCount = 0;
        failingAllocation = failing;
        RequireThrows<std::bad_alloc>([&] { AddSource(mixer, source); });
        failingAllocation = 0;
        Require(mixer->sourcesLast == mixer->sourcesFirst && mixer->maxSourceCountEver == 0);
        const int calls = source.calls;
        auto output = Frame();
        Mix(mixer, 1, output.get());
        Require(source.calls == calls && output->muted && output->sampleRateHz == 48000);
        Require(AddSource(mixer, source) && mixer->sourcesLast - mixer->sourcesFirst == 1 && mixer->maxSourceCountEver == 1);
        Mix(mixer, 1, output.get());
        Require(source.calls == calls + 1 && source.lastRate == 16000 && !output->muted && output->sampleRateHz == 16000);
        Require(Release(mixer) == 0);
    }
    Require(allocations.size() == before);
}

void TestAddSourceReleasesTheStatusWhenTheFrameCannotBeBuilt() {
    const std::size_t before = allocations.size();
    TestSource source = Source(16000, FrameNormal, 1200, 1);
    WebRtcAudioMixerImpl* mixer = Create();
    const std::size_t created = allocations.size();
    {
        const ScopedThrowingHook hook({0, false, false, true});
        RequireThrows<std::runtime_error>([&] { AddSource(mixer, source); });
        Require(throwingWrite.fired);
    }
    Require(allocations.size() == created && mixer->sourcesLast == mixer->sourcesFirst && mixer->maxSourceCountEver == 0);
    Require(AddSource(mixer, source) && mixer->sourcesLast - mixer->sourcesFirst == 1 && mixer->maxSourceCountEver == 1);
    Require(Release(mixer) == 0 && allocations.size() == before);
}

void TestReleaseFreesSourcesAndPacketInfos() {
    const std::size_t before = allocations.size();
    WebRtcAudioMixerImpl* mixer = Create();
    std::vector<TestSource> sources;
    sources.reserve(5);
    for (int i = 0; i < 5; ++i)
        sources.push_back(Source(16000, FrameMuted, 0, 1));
    for (TestSource& source : sources)
        Require(AddSource(mixer, source));
    sources[1].packetInfos = PacketInfos(3);
    auto output = Frame();
    Mix(mixer, 1, output.get());
    Require(mixer->sourcesFirst[1]->audioFrame.packetInfos != nullptr);
    RemoveSource(mixer, sources[3]);
    AddRef(mixer);
    Require(Release(mixer) == 1);
    Require(allocations.size() > before);
    Require(Release(mixer) == 0);
    Require(allocations.size() == before);
}

}

int main() {
    const std::array<void*, 10> api {
        reinterpret_cast<void*>(&Allocate_nid_no_patch), reinterpret_cast<void*>(&Free_nid_no_patch),
        reinterpret_cast<void*>(&Calloc_nid_no_patch), reinterpret_cast<void*>(&Reallocate_nid_no_patch),
        reinterpret_cast<void*>(&Align_nid_no_patch), reinterpret_cast<void*>(&Realign_nid_no_patch),
        reinterpret_cast<void*>(&PosixAlign_nid_no_patch), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    TestCreateAndReferenceCounting();
    TestCreateReleasesEverythingWhenPublishingThrows();
    TestCreateReleasesEverythingWhenTheMutexCannotBeInitialized();
    TestMixWithoutSourcesIsSilentAt48kHz();
    TestOneSourceIsCopiedAtItsRate();
    TestOutputRateRoundsTheHighestPreferenceUp();
    TestTwoSourcesMixLikeTheFrameCombiner();
    TestErrorSourcesAreLoggedAndSkipped();
    TestRemoveSource();
    TestAddSourceSurvivesAllocationFailure();
    TestAddSourceReleasesTheStatusWhenTheFrameCannotBeBuilt();
    TestReleaseFreesSourcesAndPacketInfos();
    return 0;
}
