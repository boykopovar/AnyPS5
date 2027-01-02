#include "prx/libSceOpusCeltEnc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include "prx/libc/include/general/VabiMacros.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <thread>
#include <opus.h>
#include <opus_multistream.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void ClobberErrno(std::uintptr_t, std::size_t) {
    errno = 99;
}

void Require(bool value, const std::source_location& location = std::source_location::current()) {
    if (!value) {
        std::fprintf(stderr, "Require failed at %s:%d\n", location.file_name(), static_cast<int>(location.line()));
        std::abort();
    }
}

template <typename TFunction>
void RequireThrows(TFunction function) {
    try { function(); } catch (const std::runtime_error&) { return; }
    std::abort();
}

template <typename TFunction>
void RequireGuestFault(TFunction function) {
    try { function(); } catch (const GuestFaultError&) { return; }
    std::abort();
}

std::size_t PageBytes() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0);
    return static_cast<std::size_t>(size);
#endif
}

std::uint8_t* MapPages(std::size_t bytes, bool writable) {
#ifdef _WIN32
    const DWORD protection = writable ? PAGE_READWRITE : PAGE_READONLY;
    return static_cast<std::uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, protection));
#else
    const int protection = writable ? (PROT_READ | PROT_WRITE) : PROT_READ;
    void* memory = mmap(nullptr, bytes, protection, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return memory == MAP_FAILED ? nullptr : static_cast<std::uint8_t*>(memory);
#endif
}

void UnmapPages(std::uint8_t* memory, std::size_t bytes) {
#ifdef _WIN32
    (void)bytes;
    VirtualFree(memory, 0, MEM_RELEASE);
#else
    munmap(memory, bytes);
#endif
}

bool ProtectReadOnly(std::uint8_t* memory, std::size_t bytes) {
#ifdef _WIN32
    DWORD previous = 0;
    return VirtualProtect(memory, bytes, PAGE_READONLY, &previous) != 0;
#else
    return mprotect(memory, bytes, PROT_READ) == 0;
#endif
}

bool ProtectReadWrite(std::uint8_t* memory, std::size_t bytes) {
#ifdef _WIN32
    DWORD previous = 0;
    return VirtualProtect(memory, bytes, PAGE_READWRITE, &previous) != 0;
#else
    return mprotect(memory, bytes, PROT_READ | PROT_WRITE) == 0;
#endif
}

template <std::size_t Size>
OpusCeltEncoder* ToState(std::array<std::uint8_t, Size>& block) {
    return reinterpret_cast<OpusCeltEncoder*>(block.data());
}

void RequireGuestStatePointers(int callerApplication) {
    constexpr std::size_t stateBytes = 728;
    constexpr std::uint32_t errorBase = 0x813F0000u;
    auto* const unmapped = reinterpret_cast<OpusCeltEncoder*>(static_cast<std::uintptr_t>(0x10));
    Require(sceOpusCeltEncCreate(nullptr, 48000, 2, callerApplication) == static_cast<int>(errorBase + 0x01));
    Require(sceOpusCeltEncDestroy(nullptr) == static_cast<int>(errorBase + 0x01));
    Require(sceOpusCeltEncCreate(unmapped, 0, 2, callerApplication) == static_cast<int>(errorBase + 0x10));
    RequireGuestFault([&] { sceOpusCeltEncCreate(unmapped, 48000, 2, callerApplication); });
    RequireGuestFault([&] { sceOpusCeltEncDestroy(unmapped); });

    const std::size_t page = PageBytes();
    std::uint8_t* readOnly = MapPages(page, true);
    Require(readOnly != nullptr);
    std::memset(readOnly, 0x5A, page);
    Require(ProtectReadOnly(readOnly, page));
    RequireGuestFault([&] { sceOpusCeltEncCreate(reinterpret_cast<OpusCeltEncoder*>(readOnly), 48000, 2, callerApplication); });
    Require(readOnly[0] == 0x5A && readOnly[stateBytes - 1] == 0x5A);
    Require(sceOpusCeltEncDestroy(reinterpret_cast<OpusCeltEncoder*>(readOnly)) == static_cast<int>(errorBase + 0x16));
    UnmapPages(readOnly, page);

    std::uint8_t* liveReadOnly = MapPages(page, true);
    Require(liveReadOnly != nullptr);
    std::memset(liveReadOnly, 0x5A, page);
    Require(sceOpusCeltEncCreate(reinterpret_cast<OpusCeltEncoder*>(liveReadOnly), 48000, 1, callerApplication) == 0);
    Require(ProtectReadOnly(liveReadOnly, page));
    RequireGuestFault([&] { sceOpusCeltEncDestroy(reinterpret_cast<OpusCeltEncoder*>(liveReadOnly)); });
    Require(ProtectReadWrite(liveReadOnly, page));
    Require(sceOpusCeltEncDestroy(reinterpret_cast<OpusCeltEncoder*>(liveReadOnly)) == 0);
    UnmapPages(liveReadOnly, page);

    std::uint8_t* partial = MapPages(page * 2, true);
    Require(partial != nullptr);
#ifdef _WIN32
    Require(VirtualFree(partial + page, page, MEM_DECOMMIT) != 0);
#else
    Require(munmap(partial + page, page) == 0);
#endif
    std::uint8_t* straddling = partial + page - 16;
    std::memset(partial, 0x5A, page);
    RequireGuestFault([&] { sceOpusCeltEncCreate(reinterpret_cast<OpusCeltEncoder*>(straddling), 48000, 2, callerApplication); });
    Require(straddling[0] == 0x5A && straddling[15] == 0x5A);
    RequireGuestFault([&] { sceOpusCeltEncDestroy(reinterpret_cast<OpusCeltEncoder*>(straddling)); });
    Require(straddling[0] == 0x5A && straddling[15] == 0x5A);
#ifdef _WIN32
    VirtualFree(partial, 0, MEM_RELEASE);
#else
    munmap(partial, page);
#endif

    std::array<std::uint8_t, 1024> valid{};
    valid.fill(0x5A);
    Require(sceOpusCeltEncCreate(ToState(valid), 48000, 2, callerApplication) == 0);
    Require(sceOpusCeltEncDestroy(ToState(valid)) == 0);
}

void RequireGuestContextPointers(int callerApplication) {
    constexpr std::uint32_t errorBase = 0x813F0000u;
    auto* const unmapped = reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(0x10));
    std::array<std::uint8_t, 1024> state{};
    state.fill(0x5A);
    const auto isUntouched = [&] { return std::all_of(state.begin(), state.end(), [](std::uint8_t byte) { return byte == 0x5A; }); };

    errno = 71;
    RequireThrows([&] { sceOpusCeltEncTerminate(unmapped); });
    Require(errno == 71);

    Require(sceOpusCeltEncCreateEx(unmapped, ToState(state), 0, 2, callerApplication) == static_cast<int>(errorBase + 0x10));
    Require(isUntouched());
    errno = 71;
    RequireThrows([&] { sceOpusCeltEncCreateEx(unmapped, ToState(state), 48000, 2, callerApplication); });
    Require(errno == 71);
    Require(isUntouched());

    const std::size_t page = PageBytes();
    std::uint8_t* partial = MapPages(page * 2, true);
    Require(partial != nullptr);
#ifdef _WIN32
    Require(VirtualFree(partial + page, page, MEM_DECOMMIT) != 0);
#else
    Require(munmap(partial + page, page) == 0);
#endif
    std::memset(partial, 0x5A, page);
    auto* const straddling = reinterpret_cast<const std::uint32_t*>(partial + page - 2);
    errno = 71;
    RequireThrows([&] { sceOpusCeltEncTerminate(straddling); });
    Require(errno == 71);
    errno = 71;
    RequireThrows([&] { sceOpusCeltEncCreateEx(straddling, ToState(state), 48000, 2, callerApplication); });
    Require(errno == 71);
    Require(isUntouched());
#ifdef _WIN32
    VirtualFree(partial, 0, MEM_RELEASE);
#else
    munmap(partial, page);
#endif

    std::uint8_t* readOnlyPage = MapPages(page, true);
    Require(readOnlyPage != nullptr);
    auto* const readOnlyContext = reinterpret_cast<std::uint32_t*>(readOnlyPage);
    Require(sceOpusCeltEncInitialize(readOnlyContext) == 0);
    Require(ProtectReadOnly(readOnlyPage, page));
    errno = 71;
    Require(sceOpusCeltEncCreateEx(readOnlyContext, ToState(state), 48000, 2, callerApplication) == 0);
    Require(errno == 71);
    errno = 71;
    RequireThrows([&] { sceOpusCeltEncTerminate(readOnlyContext); });
    Require(errno == 71);
    Require(sceOpusCeltEncDestroy(ToState(state)) == 0);
    errno = 71;
    Require(sceOpusCeltEncTerminate(readOnlyContext) == 0);
    Require(errno == 71);
    UnmapPages(readOnlyPage, page);
}

std::uint32_t Word(const std::uint8_t* data, std::size_t offset) {
    std::uint32_t word = 0;
    std::memcpy(&word, data + offset, sizeof word);
    return word;
}

struct SetupWord {
    std::size_t offset;
    std::uint32_t value;
};

void RequireState(const std::uint8_t* state, std::size_t stateSize, const SetupWord* words, std::size_t wordCount, std::uint8_t canary) {
    std::array<bool, 1024> covered{};
    for (std::size_t index = 0; index < wordCount; ++index) {
        Require(words[index].offset + 4 <= stateSize);
        Require(Word(state, words[index].offset) == words[index].value);
        for (std::size_t byte = 0; byte < 4; ++byte) covered[words[index].offset + byte] = true;
    }
    for (std::size_t index = 0; index < stateSize; ++index)
        if (!covered[index]) Require(state[index] == 0);
    Require(state[stateSize] == canary);
}

std::uint32_t Bitrate(int rate, int channels) {
    if (rate == 8000) return channels == 1 ? 11000u : 19000u;
    if (rate == 12000) return channels == 1 ? 15000u : 27000u;
    if (rate == 16000) return channels == 1 ? 19000u : 35000u;
    if (rate == 24000) return channels == 1 ? 27000u : 51000u;
    return channels == 1 ? 51000u : 99000u;
}

std::array<SetupWord, 21> SetupWords(std::uint32_t instanceId, int rate, int channels) {
    const auto bandwidth = Bitrate(rate, channels);
    const auto rateWord = static_cast<std::uint32_t>(rate);
    const auto frameWord = static_cast<std::uint32_t>(rate / 50);
    const auto channelWord = static_cast<std::uint32_t>(channels);
    return {{
        {0x00, instanceId},
        {0x08, 8u * channelWord},
        {0x0C, 2u},
        {0x10, channelWord},
        {0x14, rateWord},
        {0x1C, bandwidth},
        {0x20, 2u},
        {0x24, 0x451u},
        {0x28, 0x5E0u},
        {0x2C, 10u},
        {0x40, frameWord},
        {0xA8, 0x803u},
        {0xAC, 0x451u},
        {0xB0, 0x451u},
        {0xB4, 1u},
        {0xB8, 1u},
        {0xBC, 0xFFFFFC18u},
        {0xC0, bandwidth},
        {0xC4, 0x10u},
        {0xC8, frameWord},
        {0xCC, 0x17B2u},
    }};
}

void FillSine(std::int16_t* samples, int frameSize, int channels, int rate, int position) {
    for (int index = 0; index < frameSize; ++index) {
        const int value = static_cast<int>(3000 * std::sin(2 * 3.14159265358979323846 * 2000 * (position + index) / rate));
        for (int channel = 0; channel < channels; ++channel) samples[index * channels + channel] = static_cast<std::int16_t>(value);
    }
}

void RequireTone(const std::int16_t* pcm, int samples, int channels, int rate) {
    for (int channel = 0; channel < channels; ++channel) {
        int peak = 0, crossings = 0;
        for (int sample = 0; sample < samples; ++sample) {
            const int value = pcm[sample * channels + channel];
            peak = std::max(peak, std::abs(value));
            if (sample > 0) {
                const int previous = pcm[(sample - 1) * channels + channel];
                if ((previous <= 0 && value > 0) || (previous >= 0 && value < 0)) ++crossings;
            }
        }
        Require(peak > 30 && peak < 32000);
        const int expected = 2 * samples * 2000 / rate;
        Require(crossings >= expected - expected / 3 && crossings <= expected + expected / 3);
    }
}

template <std::size_t Size>
OpusCeltMultistreamEncoder* ToMultistreamState(std::array<std::uint8_t, Size>& block) {
    return reinterpret_cast<OpusCeltMultistreamEncoder*>(block.data());
}

void SetWord(std::uint8_t* data, std::size_t offset, std::uint32_t value) {
    std::memcpy(data + offset, &value, sizeof value);
}

int EncoderError(std::uint32_t offset) {
    return static_cast<int>(0x813F0000u + offset);
}

struct MultistreamCreateCase {
    int sampleRate;
    int streams;
    int coupledStreams;
    std::array<std::uint8_t, 12> mapping;
    bool createEx;
};

void RequireCreatedMultistreamState(const std::uint8_t* state, std::size_t stateBytes, std::uint8_t canary) {
    constexpr std::size_t multistreamStateBytes = 0x2A0u;
    constexpr std::size_t markerOffset = 0x98u;
    std::uint32_t marker = 0;
    std::memcpy(&marker, state + markerOffset, sizeof marker);
    Require(marker == 0x17B2u);
    for (std::size_t offset = 0; offset < multistreamStateBytes; ++offset) {
        if (offset >= markerOffset && offset < markerOffset + sizeof marker) continue;
        Require(state[offset] == 0);
    }
    for (std::size_t offset = multistreamStateBytes; offset < stateBytes; ++offset) Require(state[offset] == canary);
}

void RequireMultistreamCreate(int callerApplication) {
    constexpr int codecApplication = OPUS_APPLICATION_RESTRICTED_CELT;
    constexpr std::size_t stateBytes = 1024;
    constexpr std::uint8_t canary = 0x5A;
    const std::array<std::uint8_t, 12> identity{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    const std::array<MultistreamCreateCase, 10> cases{{
        {8000, 1, 0, identity, false},
        {12000, 1, 1, identity, true},
        {16000, 2, 0, identity, false},
        {24000, 2, 1, identity, true},
        {48000, 2, 1, {2, 1, 0}, false},
        {48000, 3, 1, identity, true},
        {48000, 4, 2, identity, false},
        {48000, 6, 6, identity, true},
        {48000, 12, 0, identity, false},
        {48000, 8, 4, identity, true},
    }};

    static std::uint32_t context = 0;
    Require(sceOpusCeltEncInitialize(&context) == 0);

    for (const auto& testCase : cases) {
        std::array<std::uint8_t, stateBytes> state{};
        state.fill(canary);
        const int channels = testCase.streams + testCase.coupledStreams;
        errno = 71;
        const int created = testCase.createEx
            ? sceOpusCeltMultistreamEncCreateEx(&context, ToMultistreamState(state), testCase.sampleRate, testCase.streams, testCase.coupledStreams, testCase.mapping.data(), callerApplication)
            : sceOpusCeltMultistreamEncCreate(ToMultistreamState(state), testCase.sampleRate, testCase.streams, testCase.coupledStreams, testCase.mapping.data(), callerApplication);
        Require(created == 0);
        Require(errno == 71);
        RequireCreatedMultistreamState(state.data(), state.size(), canary);
        RequireThrows([&] { sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), 4000); });
        Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), 3999) == EncoderError(0x08));
        int opusError = OPUS_OK;
        OpusMSEncoder* reference = opus_multistream_encoder_create(testCase.sampleRate, channels, testCase.streams, testCase.coupledStreams, testCase.mapping.data(), codecApplication, &opusError);
        Require(reference != nullptr && opusError == OPUS_OK);
        opus_multistream_encoder_destroy(reference);
    }

    std::array<std::uint8_t, stateBytes> replaced{};
    replaced.fill(canary);
    Require(sceOpusCeltMultistreamEncCreate(ToMultistreamState(replaced), 48000, 1, 0, identity.data(), callerApplication) == 0);
    Require(sceOpusCeltMultistreamEncCreateEx(&context, ToMultistreamState(replaced), 24000, 2, 1, identity.data(), callerApplication) == 0);
    RequireCreatedMultistreamState(replaced.data(), replaced.size(), canary);

    std::array<std::uint8_t, stateBytes> untouched{};
    untouched.fill(canary);
    Require(sceOpusCeltMultistreamEncCreate(ToMultistreamState(untouched), 48000, 2, 1, identity.data(), OPUS_APPLICATION_VOIP) == EncoderError(0x11));
    Require(untouched[0] == canary && untouched[0x98] == canary && untouched[0x2A0] == canary);

    const std::uint32_t unknownContext = 0xFFFFFFFFu;
    RequireThrows([&] { sceOpusCeltMultistreamEncCreateEx(&unknownContext, ToMultistreamState(untouched), 48000, 1, 0, identity.data(), callerApplication); });
    Require(untouched[0] == canary && untouched[0x98] == canary);

    auto* const unmapped = reinterpret_cast<OpusCeltMultistreamEncoder*>(static_cast<std::uintptr_t>(0x10));
    RequireGuestFault([&] { sceOpusCeltMultistreamEncCreate(unmapped, 48000, 1, 0, identity.data(), callerApplication); });
    RequireGuestFault([&] { sceOpusCeltMultistreamEncCreateEx(&context, unmapped, 48000, 1, 0, identity.data(), callerApplication); });

    const std::size_t page = PageBytes();
    std::uint8_t* readOnly = MapPages(page, true);
    Require(readOnly != nullptr);
    std::memset(readOnly, canary, page);
    Require(ProtectReadOnly(readOnly, page));
    RequireGuestFault([&] { sceOpusCeltMultistreamEncCreate(reinterpret_cast<OpusCeltMultistreamEncoder*>(readOnly), 48000, 1, 0, identity.data(), callerApplication); });
    Require(readOnly[0] == canary && readOnly[0x2A0 - 1] == canary);
    UnmapPages(readOnly, page);

    RequireThrows([&] { sceOpusCeltEncTerminate(&context); });
}

void RequireCrossKindReuse(int callerApplication) {
    constexpr std::size_t stateBytes = 1024;
    constexpr std::uint8_t canary = 0x5A;
    const std::array<std::uint8_t, 12> identity{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    std::array<std::int16_t, 1920> pcm{};
    std::array<std::uint8_t, 1500> packet{};

    std::uint32_t singleContext = 0;
    static std::uint32_t multistreamContext = 0;
    Require(sceOpusCeltEncInitialize(&singleContext) == 0);
    Require(sceOpusCeltEncInitialize(&multistreamContext) == 0);

    std::array<std::uint8_t, stateBytes> singleThenMultistream{};
    singleThenMultistream.fill(canary);
    Require(sceOpusCeltEncCreateEx(&singleContext, ToState(singleThenMultistream), 48000, 2, callerApplication) == 0);
    Require(sceOpusCeltEncEncode(ToState(singleThenMultistream), pcm.data(), 960, packet.data(), static_cast<int>(packet.size())) > 0);
    Require(sceOpusCeltMultistreamEncCreateEx(&multistreamContext, ToMultistreamState(singleThenMultistream), 48000, 2, 1, identity.data(), callerApplication) == 0);
    std::uint32_t reusedMarker = 0;
    std::memcpy(&reusedMarker, singleThenMultistream.data() + 0x98, sizeof reusedMarker);
    Require(reusedMarker == 0x17B2u);
    Require(sceOpusCeltEncDestroy(ToState(singleThenMultistream)) == EncoderError(0x16));
    Require(sceOpusCeltEncTerminate(&singleContext) == 0);
    RequireThrows([&] { sceOpusCeltEncTerminate(&multistreamContext); });

    std::uint32_t reusedSingleContext = 0;
    std::uint32_t reusedMultistreamContext = 0;
    Require(sceOpusCeltEncInitialize(&reusedSingleContext) == 0);
    Require(sceOpusCeltEncInitialize(&reusedMultistreamContext) == 0);
    std::array<std::uint8_t, stateBytes> multistreamThenSingle{};
    multistreamThenSingle.fill(canary);
    Require(sceOpusCeltMultistreamEncCreateEx(&reusedMultistreamContext, ToMultistreamState(multistreamThenSingle), 48000, 2, 1, identity.data(), callerApplication) == 0);
    Require(sceOpusCeltEncCreateEx(&reusedSingleContext, ToState(multistreamThenSingle), 48000, 2, callerApplication) == 0);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(multistreamThenSingle), 4000) == EncoderError(0x16));
    Require(sceOpusCeltEncEncode(ToState(multistreamThenSingle), pcm.data(), 960, packet.data(), static_cast<int>(packet.size())) > 0);
    Require(sceOpusCeltEncTerminate(&reusedMultistreamContext) == 0);
    Require(sceOpusCeltEncDestroy(ToState(multistreamThenSingle)) == 0);
    Require(sceOpusCeltEncTerminate(&reusedSingleContext) == 0);

    std::uint32_t faultSingleContext = 0;
    std::uint32_t faultMultistreamContext = 0;
    Require(sceOpusCeltEncInitialize(&faultSingleContext) == 0);
    Require(sceOpusCeltEncInitialize(&faultMultistreamContext) == 0);
    const std::size_t page = PageBytes();
    std::uint8_t* live = MapPages(page, true);
    Require(live != nullptr);
    std::memset(live, canary, page);
    Require(sceOpusCeltEncCreateEx(&faultSingleContext, reinterpret_cast<OpusCeltEncoder*>(live), 48000, 1, callerApplication) == 0);
    Require(ProtectReadOnly(live, page));
    RequireGuestFault([&] { sceOpusCeltMultistreamEncCreateEx(&faultMultistreamContext, reinterpret_cast<OpusCeltMultistreamEncoder*>(live), 48000, 1, 0, identity.data(), callerApplication); });
    Require(ProtectReadWrite(live, page));
    Require(sceOpusCeltEncEncode(reinterpret_cast<OpusCeltEncoder*>(live), pcm.data(), 960, packet.data(), static_cast<int>(packet.size())) > 0);
    Require(sceOpusCeltEncDestroy(reinterpret_cast<OpusCeltEncoder*>(live)) == 0);
    Require(sceOpusCeltEncTerminate(&faultSingleContext) == 0);
    Require(sceOpusCeltEncTerminate(&faultMultistreamContext) == 0);

    static std::uint32_t faultReuseSingleContext = 0;
    static std::uint32_t faultReuseMultistreamContext = 0;
    Require(sceOpusCeltEncInitialize(&faultReuseSingleContext) == 0);
    Require(sceOpusCeltEncInitialize(&faultReuseMultistreamContext) == 0);
    std::uint8_t* liveMultistream = MapPages(page, true);
    Require(liveMultistream != nullptr);
    std::memset(liveMultistream, canary, page);
    Require(sceOpusCeltMultistreamEncCreateEx(&faultReuseMultistreamContext, reinterpret_cast<OpusCeltMultistreamEncoder*>(liveMultistream), 48000, 1, 0, identity.data(), callerApplication) == 0);
    Require(ProtectReadOnly(liveMultistream, page));
    RequireGuestFault([&] { sceOpusCeltEncCreateEx(&faultReuseSingleContext, reinterpret_cast<OpusCeltEncoder*>(liveMultistream), 48000, 1, callerApplication); });
    Require(ProtectReadWrite(liveMultistream, page));
    RequireThrows([&] { sceOpusCeltMultistreamEncCtl(reinterpret_cast<OpusCeltMultistreamEncoder*>(liveMultistream), 4000); });
    UnmapPages(live, page);
    UnmapPages(liveMultistream, page);
}

void RequireEarlyAnswers(int callerApplication) {
    std::array<std::uint8_t, 1024> blank{};
    std::array<std::uint8_t, 1024> wideMarker{};
    SetWord(wideMarker.data(), 0xCC, 0x000117B2u);
    SetWord(wideMarker.data(), 0x14, 48000u);
    std::array<std::uint8_t, 1024> marked{};
    SetWord(marked.data(), 0xCC, 0x17B2u);
    SetWord(marked.data(), 0x14, 16000u);
    std::array<std::int16_t, 5760> pcm{};
    std::array<float, 5760> floatPcm{};
    std::array<std::uint8_t, 1500> packet{};

    Require(sceOpusCeltEncEncodeWithPriority(nullptr, nullptr, 0, nullptr, 0, 0) == EncoderError(0x01));
    Require(sceOpusCeltEncEncodeWithPriority(ToState(blank), nullptr, 0, nullptr, 0, 0) == EncoderError(0x02));
    Require(sceOpusCeltEncEncodeWithPriority(ToState(blank), pcm.data(), 0, nullptr, 0, 0) == EncoderError(0x04));
    Require(sceOpusCeltEncEncodeWithPriority(ToState(blank), pcm.data(), 0, packet.data(), 0, 0) == EncoderError(0x05));
    for (const std::uint32_t priority : std::array<std::uint32_t, 5>{0u, 19u, 101u, 0x80000000u, 0xFFFFFFFFu}) {
        Require(sceOpusCeltEncEncodeWithPriority(ToState(blank), pcm.data(), 0, packet.data(), -1, priority) == EncoderError(0x15));
        Require(sceOpusCeltEncEncodeWithPriority(ToState(marked), pcm.data(), 7, packet.data(), 1500, priority) == EncoderError(0x15));
    }
    for (const std::uint32_t priority : std::array<std::uint32_t, 3>{20u, 60u, 100u}) {
        Require(sceOpusCeltEncEncodeWithPriority(ToState(blank), pcm.data(), 960, packet.data(), 1500, priority) == EncoderError(0x16));
        Require(sceOpusCeltEncEncodeWithPriority(ToState(wideMarker), pcm.data(), 960, packet.data(), 1500, priority) == EncoderError(0x16));
        for (const int frameSize : std::array<int, 6>{0, 39, 41, 1920, -40, 2147483647})
            Require(sceOpusCeltEncEncodeWithPriority(ToState(marked), pcm.data(), frameSize, packet.data(), 1500, priority) == EncoderError(0x03));
    }
    std::array<std::uint8_t, 1024> live{};
    Require(sceOpusCeltEncCreate(ToState(live), 48000, 2, callerApplication) == 0);
    Require(sceOpusCeltEncEncodeWithPriority(ToState(live), pcm.data(), 1000, packet.data(), 1500, 50) == EncoderError(0x03));
    Require(sceOpusCeltEncEncodeWithPriority(ToState(live), pcm.data(), 960, packet.data(), 1500, 10) == EncoderError(0x15));
    Require(sceOpusCeltEncCtl(ToState(live), 3999) == EncoderError(0x08));
    Require(sceOpusCeltEncDestroy(ToState(live)) == 0);

    Require(sceOpusCeltEncCtl(nullptr, 4000) == EncoderError(0x01));
    errno = 71;
    Require(sceOpusCeltEncCtl(ToState(blank), 4000) == EncoderError(0x16));
    Require(errno == 71);
    errno = 71;
    RequireThrows([&] { sceOpusCeltEncCtl(reinterpret_cast<OpusCeltEncoder*>(0x10), 4000); });
    Require(errno == 71);
    Require(sceOpusCeltEncCtl(ToState(wideMarker), 4000) == EncoderError(0x16));
    for (const int request : std::array<int, 6>{0, 3999, 4048, -3, 2147483647, -2147483647 - 1})
        Require(sceOpusCeltEncCtl(ToState(marked), request) == EncoderError(0x08));

    Require(sceOpusCeltEncEncodeFloatWithPriority(nullptr, nullptr, 0, nullptr, 0, 0) == EncoderError(0x01));
    Require(sceOpusCeltEncEncodeFloatWithPriority(ToState(blank), nullptr, 0, nullptr, 0, 0) == EncoderError(0x02));
    Require(sceOpusCeltEncEncodeFloatWithPriority(ToState(blank), floatPcm.data(), 0, nullptr, 0, 0) == EncoderError(0x03));
    Require(sceOpusCeltEncEncodeFloatWithPriority(ToState(marked), floatPcm.data(), 0, packet.data(), 1500, 50) == EncoderError(0x03));
    Require(sceOpusCeltEncEncodeFloatWithPriority(ToState(blank), floatPcm.data(), 960, nullptr, 0, 0) == EncoderError(0x16));
    Require(sceOpusCeltEncEncodeFloatWithPriority(ToState(wideMarker), floatPcm.data(), 960, packet.data(), 1500, 50) == EncoderError(0x16));
    Require(sceOpusCeltEncEncodeFloatWithPriority(ToState(marked), floatPcm.data(), 960, nullptr, 0, 0) == EncoderError(0x04));
    Require(sceOpusCeltEncEncodeFloatWithPriority(ToState(marked), floatPcm.data(), 960, packet.data(), 0, 0) == EncoderError(0x05));
    for (const std::uint32_t priority : std::array<std::uint32_t, 5>{0u, 19u, 101u, 0x80000000u, 0xFFFFFFFFu})
        Require(sceOpusCeltEncEncodeFloatWithPriority(ToState(marked), floatPcm.data(), 7, packet.data(), 1500, priority) == EncoderError(0x15));
    for (const int frameSize : std::array<int, 3>{39, 41, 1920})
        Require(sceOpusCeltEncEncodeFloatWithPriority(ToState(marked), floatPcm.data(), frameSize, packet.data(), 1500, 50) == EncoderError(0x03));

    std::uint32_t ajmContext = 0x12345678u;
    Require(sceOpusCeltEncGetAjmContext(nullptr, &ajmContext) == EncoderError(0x01));
    Require(sceOpusCeltEncGetAjmContext(nullptr, nullptr) == EncoderError(0x01));
    Require(sceOpusCeltEncGetAjmContext(ToState(blank), nullptr) == 0);
    Require(sceOpusCeltEncGetAjmContext(ToState(marked), nullptr) == 0);
    Require(sceOpusCeltEncGetAjmContext(reinterpret_cast<const OpusCeltEncoder*>(0x10), nullptr) == 0);
    Require(ajmContext == 0x12345678u);
    Require(sceOpusCeltEncGetAjmContext(ToState(blank), &ajmContext) == 0);
    Require(ajmContext == 0);
    SetWord(marked.data(), 0xD4, 0x0A1B2C3Du);
    std::array<std::uint32_t, 3> contextWords{0xBAD0C0DEu, 0u, 0xBAD0C0DEu};
    Require(sceOpusCeltEncGetAjmContext(ToState(marked), &contextWords[1]) == 0);
    Require(contextWords == std::array<std::uint32_t, 3>{0xBAD0C0DEu, 0x0A1B2C3Du, 0xBAD0C0DEu});
    errno = 71;
    RequireThrows([&] { sceOpusCeltEncGetAjmContext(reinterpret_cast<const OpusCeltEncoder*>(0x10), &ajmContext); });
    RequireThrows([&] { sceOpusCeltEncGetAjmContext(ToState(marked), reinterpret_cast<std::uint32_t*>(0x10)); });
    Require(errno == 71);

    std::array<std::uint8_t, 1024> multistream{};
    SetWord(multistream.data(), 0x98, 0x17B2u);
    std::array<std::uint8_t, 1024> wideMultistream{};
    SetWord(wideMultistream.data(), 0x98, 0x000117B2u);
    Require(sceOpusCeltMultistreamEncCtl(nullptr, 4000) == EncoderError(0x01));
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(blank), 4000) == EncoderError(0x16));
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(marked), 4000) == EncoderError(0x16));
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(wideMultistream), 4000) == EncoderError(0x16));
    for (const int request : std::array<int, 6>{0, 3999, 4048, -2, 2147483647, -2147483647 - 1})
        Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(multistream), request) == EncoderError(0x08));

    const std::uint32_t context = 1;
    constexpr int lowDelay = OPUS_APPLICATION_RESTRICTED_LOWDELAY;
    const std::array<std::uint8_t, 12> identity{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    Require(sceOpusCeltMultistreamEncCreateEx(nullptr, ToMultistreamState(blank), 48000, 2, 1, identity.data(), lowDelay) == EncoderError(0x01));
    Require(sceOpusCeltMultistreamEncCreateEx(&context, nullptr, 48000, 2, 1, identity.data(), lowDelay) == EncoderError(0x01));
    Require(sceOpusCeltMultistreamEncCreate(nullptr, 48000, 2, 1, identity.data(), lowDelay) == EncoderError(0x01));
    for (const int rate : std::array<int, 5>{0, 7999, 44100, 96000, -48000}) {
        Require(sceOpusCeltMultistreamEncCreateEx(&context, ToMultistreamState(blank), rate, 0, 13, nullptr, 0) == EncoderError(0x10));
        Require(sceOpusCeltMultistreamEncCreate(ToMultistreamState(blank), rate, 2, 1, identity.data(), lowDelay) == EncoderError(0x10));
    }
    for (const int streams : std::array<int, 4>{0, 13, -1, 2147483647}) {
        Require(sceOpusCeltMultistreamEncCreateEx(&context, ToMultistreamState(blank), 48000, streams, 0, nullptr, 0) == EncoderError(0x1B));
        Require(sceOpusCeltMultistreamEncCreate(ToMultistreamState(blank), 8000, streams, 0, identity.data(), lowDelay) == EncoderError(0x1B));
    }
    for (const auto& counts : std::array<std::array<int, 2>, 3>{{{2, 3}, {1, -1}, {12, 13}}}) {
        Require(sceOpusCeltMultistreamEncCreateEx(&context, ToMultistreamState(blank), 24000, counts[0], counts[1], nullptr, 0) == EncoderError(0x1C));
        Require(sceOpusCeltMultistreamEncCreate(ToMultistreamState(blank), 12000, counts[0], counts[1], identity.data(), lowDelay) == EncoderError(0x1C));
    }
    for (const auto& counts : std::array<std::array<int, 2>, 3>{{{8, 5}, {12, 1}, {7, 6}}}) {
        Require(sceOpusCeltMultistreamEncCreateEx(&context, ToMultistreamState(blank), 16000, counts[0], counts[1], nullptr, 0) == EncoderError(0x0D));
        Require(sceOpusCeltMultistreamEncCreate(ToMultistreamState(blank), 48000, counts[0], counts[1], identity.data(), lowDelay) == EncoderError(0x0D));
    }
    const std::array<std::array<std::uint8_t, 3>, 4> badMappings{{{0, 0, 2}, {0, 1, 3}, {1, 2, 2}, {255, 1, 0}}};
    for (const auto& mapping : badMappings) {
        Require(sceOpusCeltMultistreamEncCreateEx(&context, ToMultistreamState(blank), 48000, 2, 1, mapping.data(), 0) == EncoderError(0x1D));
        Require(sceOpusCeltMultistreamEncCreate(ToMultistreamState(blank), 48000, 2, 1, mapping.data(), lowDelay) == EncoderError(0x1D));
    }
    std::array<std::uint8_t, 12> lastMissing = identity;
    lastMissing[5] = 12;
    Require(sceOpusCeltMultistreamEncCreateEx(&context, ToMultistreamState(blank), 48000, 6, 6, lastMissing.data(), lowDelay) == EncoderError(0x1D));
    const std::array<std::uint8_t, 3> reversed{2, 1, 0};
    for (const int application : std::array<int, 4>{0, OPUS_APPLICATION_VOIP, OPUS_APPLICATION_AUDIO, OPUS_APPLICATION_RESTRICTED_CELT}) {
        Require(sceOpusCeltMultistreamEncCreateEx(&context, ToMultistreamState(blank), 48000, 2, 1, reversed.data(), application) == EncoderError(0x11));
        Require(sceOpusCeltMultistreamEncCreate(ToMultistreamState(blank), 24000, 12, 0, identity.data(), application) == EncoderError(0x11));
    }
    errno = 71;
    Require(sceOpusCeltMultistreamEncCreate(ToMultistreamState(blank), 24000, 2, 1, identity.data(), OPUS_APPLICATION_VOIP) == EncoderError(0x11));
    Require(errno == 71);
    errno = 71;
    RequireThrows([&] { sceOpusCeltMultistreamEncCreate(ToMultistreamState(blank), 24000, 2, 1, reinterpret_cast<const std::uint8_t*>(0x10), lowDelay); });
    Require(errno == 71);
}

using State = OpusCeltEncoder;

constexpr int CtlLastRequest = 4047;
constexpr std::uint32_t CtlRequestError = 0x08u;
constexpr std::uint32_t CtlMarkerError = 0x16u;
constexpr std::uint32_t CtlOrphanInstance = 0xFFFFFFF0u;
constexpr std::array<int, 10> CtlUnsupportedRequests{4018, 4026, 4030, OPUS_GET_PITCH_REQUEST, OPUS_SET_GAIN_REQUEST, OPUS_GET_LAST_PACKET_DURATION_REQUEST, 4044, OPUS_GET_GAIN_REQUEST, -1, -2};

template <typename... TArguments>
int CtlCall(State* state, int request, TArguments... arguments) {
    return sceOpusCeltEncCtl(state, request, arguments...);
}

int CreateCall(State* state, int rate, int channels, int application) {
    return sceOpusCeltEncCreate(state, rate, channels, application);
}

int EncodeCall(State* state, const std::int16_t* samples, int frameSize, std::uint8_t* data, int maxDataBytes) {
    return sceOpusCeltEncEncode(state, samples, frameSize, data, maxDataBytes);
}

int DestroyCall(State* state) {
    return sceOpusCeltEncDestroy(state);
}

struct CtlSetting {
    int request;
    int value;
};

constexpr std::array<int, 18> CtlGetRequests{OPUS_GET_BITRATE_REQUEST, OPUS_GET_MAX_BANDWIDTH_REQUEST, OPUS_GET_VBR_REQUEST, OPUS_GET_BANDWIDTH_REQUEST,
                                              OPUS_GET_COMPLEXITY_REQUEST, OPUS_GET_INBAND_FEC_REQUEST, OPUS_GET_PACKET_LOSS_PERC_REQUEST, OPUS_GET_DTX_REQUEST,
                                              OPUS_GET_VBR_CONSTRAINT_REQUEST, OPUS_GET_FORCE_CHANNELS_REQUEST, OPUS_GET_SIGNAL_REQUEST, OPUS_GET_LOOKAHEAD_REQUEST,
                                              OPUS_GET_SAMPLE_RATE_REQUEST, OPUS_GET_FINAL_RANGE_REQUEST, OPUS_GET_LSB_DEPTH_REQUEST, OPUS_GET_EXPERT_FRAME_DURATION_REQUEST,
                                              OPUS_GET_PREDICTION_DISABLED_REQUEST, OPUS_GET_PHASE_INVERSION_DISABLED_REQUEST};

constexpr std::array<CtlSetting, 17> CtlSettings{{{OPUS_SET_BITRATE_REQUEST, 32000}, {OPUS_SET_COMPLEXITY_REQUEST, 3}, {OPUS_SET_VBR_REQUEST, 0},
                                                  {OPUS_SET_VBR_CONSTRAINT_REQUEST, 0}, {OPUS_SET_MAX_BANDWIDTH_REQUEST, OPUS_BANDWIDTH_WIDEBAND},
                                                  {OPUS_SET_BANDWIDTH_REQUEST, OPUS_BANDWIDTH_NARROWBAND}, {OPUS_SET_PACKET_LOSS_PERC_REQUEST, 12},
                                                  {OPUS_SET_INBAND_FEC_REQUEST, 1}, {OPUS_SET_DTX_REQUEST, 1}, {OPUS_SET_FORCE_CHANNELS_REQUEST, 1},
                                                  {OPUS_SET_SIGNAL_REQUEST, OPUS_SIGNAL_VOICE}, {OPUS_SET_LSB_DEPTH_REQUEST, 16},
                                                  {OPUS_SET_EXPERT_FRAME_DURATION_REQUEST, OPUS_FRAMESIZE_20_MS}, {OPUS_SET_PREDICTION_DISABLED_REQUEST, 1},
                                                  {OPUS_SET_PHASE_INVERSION_DISABLED_REQUEST, 1}, {OPUS_SET_COMPLEXITY_REQUEST, 11}, {OPUS_SET_BITRATE_REQUEST, -5}}};

void RequireGetsThrow(State* state) {
    for (const int request : CtlGetRequests) {
        if (request > CtlLastRequest) continue;
        std::uint32_t output = 0xA5A5A5A5u;
        RequireThrows([&] { CtlCall(state, request, reinterpret_cast<std::int32_t*>(&output)); });
        Require(output == 0xA5A5A5A5u);
    }
}

void RequireSamePackets(State* state, OpusEncoder* reference, int rate, int channels, int position) {
    std::array<std::int16_t, 5760> pcm{};
    const int frameSize = rate / 50;
    for (int frame = 0; frame < 3; ++frame) {
        FillSine(pcm.data(), frameSize, channels, rate, position + frame * frameSize);
        std::array<std::uint8_t, 1500> packet{};
        std::array<std::uint8_t, 1500> expected{};
        const int bytes = EncodeCall(state, pcm.data(), frameSize, packet.data(), static_cast<int>(packet.size()));
        const int expectedBytes = opus_encode(reference, pcm.data(), frameSize, expected.data(), static_cast<int>(expected.size()));
        Require(bytes > 0 && bytes == expectedBytes && std::equal(packet.begin(), packet.begin() + bytes, expected.begin()));
    }
}

void RequireCtl(int callerApplication, int codecApplication) {
    constexpr int rate = 48000;
    constexpr int channels = 2;
    std::array<std::uint8_t, 1024> live{};
    Require(CreateCall(ToState(live), rate, channels, callerApplication) == 0);
    int opusError = OPUS_OK;
    auto* reference = opus_encoder_create(rate, channels, codecApplication, &opusError);
    Require(reference && opusError == OPUS_OK);

    RequireGetsThrow(ToState(live));
    RequireSamePackets(ToState(live), reference, rate, channels, 0);
    int position = 3 * rate / 50;
    int accepted = 0;

    for (const CtlSetting& setting : CtlSettings) {
        if (setting.request > CtlLastRequest) {
            Require(CtlCall(ToState(live), setting.request, setting.value) == EncoderError(CtlRequestError));
            continue;
        }
        if (opus_encoder_ctl(reference, setting.request, static_cast<opus_int32>(setting.value)) == OPUS_OK) {
            errno = 71;
            Require(CtlCall(ToState(live), setting.request, setting.value) == 0);
            Require(errno == 71);
            ++accepted;
        } else {
            RequireThrows([&] { CtlCall(ToState(live), setting.request, setting.value); });
        }
        RequireSamePackets(ToState(live), reference, rate, channels, position);
        position += 3 * rate / 50;
    }
    Require(accepted >= 10);
    RequireGetsThrow(ToState(live));

    Require(opus_encoder_ctl(reference, OPUS_RESET_STATE) == OPUS_OK);
    Require(CtlCall(ToState(live), OPUS_RESET_STATE) == 0);
    RequireSamePackets(ToState(live), reference, rate, channels, 0);

    std::int32_t output = 0;
    RequireThrows([&] { CtlCall(ToState(live), OPUS_SET_APPLICATION_REQUEST, OPUS_APPLICATION_AUDIO); });
    RequireThrows([&] { CtlCall(ToState(live), OPUS_GET_APPLICATION_REQUEST, &output); });
    for (const int request : CtlUnsupportedRequests) RequireThrows([&] { CtlCall(ToState(live), request, &output); });
    Require(output == 0);

    std::array<std::uint8_t, 1024> orphan = live;
    std::memcpy(orphan.data(), &CtlOrphanInstance, sizeof CtlOrphanInstance);
    RequireThrows([&] { CtlCall(ToState(orphan), OPUS_SET_BITRATE_REQUEST, 32000); });

    Require(DestroyCall(ToState(live)) == 0);
    Require(CtlCall(ToState(live), OPUS_SET_BITRATE_REQUEST, 32000) == EncoderError(CtlMarkerError));
    Require(CtlCall(ToState(live), OPUS_RESET_STATE) == EncoderError(CtlMarkerError));
    opus_encoder_destroy(reference);
}

void RequireConcurrentDestroyAndIndependentEncoders(int callerApplication, int codecApplication) {
    std::uint32_t context = 0;
    Require(sceOpusCeltEncInitialize(&context) == 0);
    std::array<std::int16_t, 1920> samples{};
    FillSine(samples.data(), 960, 2, 48000, 0);
    bool sawCompleted = false;
    bool sawDestroyed = false;
    for (int round = 0; round < 64; ++round) {
        std::array<std::uint8_t, 1024> state{};
        Require(sceOpusCeltEncCreateEx(&context, ToState(state), 48000, 2, callerApplication) == 0);
        std::array<std::uint8_t, 1024> packet{};
        packet.fill(0x23u);
        std::atomic<bool> started{false};
        int result = 0;
        std::thread worker([&] {
            started.store(true, std::memory_order_release);
            result = sceOpusCeltEncEncode(ToState(state), samples.data(), 960, packet.data(), static_cast<int>(packet.size()));
        });
        while (!started.load(std::memory_order_acquire)) {}
        Require(sceOpusCeltEncDestroy(ToState(state)) == 0);
        packet.fill(0x5Au);
        worker.join();
        Require(result > 2 || result == EncoderError(CtlMarkerError));
        if (result > 2) sawCompleted = true;
        else sawDestroyed = true;
        Require(std::all_of(packet.begin(), packet.end(), [](std::uint8_t byte) { return byte == 0x5Au; }));
    }
    Require(sawCompleted || sawDestroyed);

    std::array<std::uint8_t, 1024> stateA{}, stateB{};
    Require(sceOpusCeltEncCreateEx(&context, ToState(stateA), 48000, 2, callerApplication) == 0);
    Require(sceOpusCeltEncCreateEx(&context, ToState(stateB), 48000, 2, callerApplication) == 0);
    const auto runWorker = [&](OpusCeltEncoder* encoderState) {
        int opusError = OPUS_OK;
        auto* reference = opus_encoder_create(48000, 2, codecApplication, &opusError);
        Require(reference && opusError == OPUS_OK);
        std::array<std::int16_t, 1920> frameSamples{};
        std::array<std::uint8_t, 1024> packet{}, expected{};
        for (int frame = 0; frame < 32; ++frame) {
            FillSine(frameSamples.data(), 960, 2, 48000, frame * 960);
            const int bytes = sceOpusCeltEncEncode(encoderState, frameSamples.data(), 960, packet.data(), static_cast<int>(packet.size()));
            const int expectedBytes = opus_encode(reference, frameSamples.data(), 960, expected.data(), static_cast<int>(expected.size()));
            Require(bytes > 2 && bytes == expectedBytes && std::equal(packet.begin(), packet.begin() + bytes, expected.begin()));
        }
        opus_encoder_destroy(reference);
    };
    std::thread threadA(runWorker, ToState(stateA));
    std::thread threadB(runWorker, ToState(stateB));
    threadA.join();
    threadB.join();
    Require(sceOpusCeltEncDestroy(ToState(stateA)) == 0);
    Require(sceOpusCeltEncDestroy(ToState(stateB)) == 0);
    Require(sceOpusCeltEncTerminate(&context) == 0);
}

} // namespace

int main() {
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(ClobberErrno);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ClobberErrno);
    constexpr std::uint32_t errorBase = 0x813F0000u;
    constexpr std::size_t stateSize = 728;
    constexpr int callerApplication = OPUS_APPLICATION_RESTRICTED_LOWDELAY;
    constexpr int codecApplication = OPUS_APPLICATION_RESTRICTED_CELT;
    std::uint32_t instanceId = 1;
    Require(sceOpusCeltEncInitialize(nullptr) == static_cast<int>(errorBase + 0x19));
    errno = 71;
    Require(sceOpusCeltEncInitialize(reinterpret_cast<std::uint32_t*>(0x10)) == static_cast<int>(errorBase + 0x19));
    Require(errno == 71);
    Require(sceOpusCeltEncDestroy(nullptr) == static_cast<int>(errorBase + 0x01));
    std::uint32_t context = 0;
    Require(sceOpusCeltEncInitialize(&context) == 0);
    RequireThrows([&] { sceOpusCeltEncInitialize(&context); });
    RequireThrows([&] { sceOpusCeltEncTerminate(nullptr); });

    std::array<std::uint8_t, 65536> invalidState{};
    std::array<std::int16_t, 5760> samples{};
    samples.fill(12345);
    std::array<float, 5760> floatSamples{};
    std::uint8_t packet[1024];
    for (auto& byte : packet) byte = 0x5A;
    Require(sceOpusCeltEncCreate(nullptr, 48000, 2, callerApplication) == static_cast<int>(errorBase + 0x01));
    Require(sceOpusCeltEncCreate(ToState(invalidState), 48000, 0, callerApplication) == static_cast<int>(errorBase + 0x0D));
    Require(sceOpusCeltEncCreate(ToState(invalidState), 0, 0, callerApplication) == static_cast<int>(errorBase + 0x10));
    Require(sceOpusCeltEncCreate(ToState(invalidState), 22050, 2, callerApplication) == static_cast<int>(errorBase + 0x10));
    Require(sceOpusCeltEncCreate(ToState(invalidState), 48000, 2, OPUS_APPLICATION_VOIP) == static_cast<int>(errorBase + 0x11));
    Require(sceOpusCeltEncCreateEx(nullptr, ToState(invalidState), 0, 0, callerApplication) == static_cast<int>(errorBase + 0x01));
    Require(sceOpusCeltEncCreateEx(&context, ToState(invalidState), 0, 0, callerApplication) == static_cast<int>(errorBase + 0x10));
    Require(sceOpusCeltEncCreateEx(&context, ToState(invalidState), 48000, 0, callerApplication) == static_cast<int>(errorBase + 0x0D));
    Require(sceOpusCeltEncCreateEx(&context, ToState(invalidState), 48000, 2, OPUS_APPLICATION_VOIP) == static_cast<int>(errorBase + 0x11));
    Require(sceOpusCeltEncGetSize(1) == 728);
    Require(sceOpusCeltEncGetSize(2) == 728);
    Require(sceOpusCeltEncGetSize(3) == static_cast<int>(errorBase + 0x0D));

    std::array<std::uint8_t, 65536> state{};
    state.fill(0x5A);
    Require(sceOpusCeltEncCreateEx(&context, ToState(state), 48000, 2, callerApplication) == 0);
    const auto words = SetupWords(instanceId, 48000, 2);
    RequireState(state.data(), stateSize, words.data(), words.size(), 0x5A);
    ++instanceId;
    Require(sceOpusCeltEncEncode(nullptr, samples.data(), 960, packet, sizeof(packet)) == static_cast<int>(errorBase + 0x01));
    Require(sceOpusCeltEncEncode(ToState(state), nullptr, 960, packet, sizeof(packet)) == static_cast<int>(errorBase + 0x02));
    Require(sceOpusCeltEncEncode(ToState(state), nullptr, 0, packet, sizeof(packet)) == static_cast<int>(errorBase + 0x02));
    Require(sceOpusCeltEncEncode(ToState(state), samples.data(), 0, packet, sizeof(packet)) == static_cast<int>(errorBase + 0x03));
    Require(sceOpusCeltEncEncode(ToState(state), samples.data(), -1, nullptr, sizeof(packet)) == static_cast<int>(errorBase + 0x04));
    Require(sceOpusCeltEncEncode(ToState(state), samples.data(), -1, packet, 0) == static_cast<int>(errorBase + 0x05));
    Require(sceOpusCeltEncEncode(ToState(state), samples.data(), -1, nullptr, 0) == static_cast<int>(errorBase + 0x04));
    Require(sceOpusCeltEncEncode(ToState(state), samples.data(), 1, packet, sizeof(packet)) == static_cast<int>(errorBase + 0x03));
    Require(sceOpusCeltEncEncode(ToState(state), samples.data(), 119, packet, sizeof(packet)) == static_cast<int>(errorBase + 0x03));
    Require(sceOpusCeltEncEncode(ToState(state), samples.data(), 959, packet, sizeof(packet)) == static_cast<int>(errorBase + 0x03));
    Require(sceOpusCeltEncEncode(ToState(state), samples.data(), 5760, packet, sizeof(packet)) == static_cast<int>(errorBase + 0x03));
    Require(packet[0] == 0x5A && packet[1] == 0x5A);
    Require(sceOpusCeltEncEncode(ToState(state), samples.data(), 120, packet, sizeof(packet)) > 2);
    Require(sceOpusCeltEncEncode(ToState(state), samples.data(), 240, packet, sizeof(packet)) > 2);
    RequireThrows([&] { sceOpusCeltEncEncode(ToState(state), samples.data(), 960, packet, -1); });
    Require(sceOpusCeltEncEncodeFloat(nullptr, floatSamples.data(), 960, packet, sizeof(packet)) == static_cast<int>(errorBase + 0x01));
    Require(sceOpusCeltEncEncodeFloat(ToState(state), nullptr, 960, packet, sizeof(packet)) == static_cast<int>(errorBase + 0x02));
    Require(sceOpusCeltEncEncodeFloat(ToState(state), floatSamples.data(), 0, packet, sizeof(packet)) == static_cast<int>(errorBase + 0x03));
    Require(sceOpusCeltEncEncodeFloat(ToState(invalidState), floatSamples.data(), -1, packet, sizeof(packet)) == static_cast<int>(errorBase + 0x16));
    Require(sceOpusCeltEncEncodeFloat(ToState(invalidState), nullptr, 960, packet, sizeof(packet)) == static_cast<int>(errorBase + 0x02));
    RequireThrows([&] { sceOpusCeltEncEncodeFloat(ToState(state), floatSamples.data(), -1, packet, sizeof(packet)); });
    RequireThrows([&] { sceOpusCeltEncEncodeFloat(ToState(state), floatSamples.data(), 1100000, packet, sizeof(packet)); });

    auto snapshot = state;
    Require(sceOpusCeltEncDestroy(ToState(state)) == 0);
    for (std::size_t index = 0; index < stateSize; ++index)
        if (index < 0xCC || index >= 0xD0) Require(state[index] == snapshot[index]);
    Require(Word(state.data(), 0xCC) == 0);
    Require(sceOpusCeltEncDestroy(ToState(state)) == static_cast<int>(errorBase + 0x16));
    Require(sceOpusCeltEncEncode(ToState(state), samples.data(), 960, packet, sizeof(packet)) == static_cast<int>(errorBase + 0x16));
    Require(sceOpusCeltEncEncodeFloat(ToState(state), floatSamples.data(), 960, packet, sizeof(packet)) == static_cast<int>(errorBase + 0x16));

    for (int rate : {8000, 12000, 16000, 24000, 48000}) {
        for (int channels : {1, 2}) {
            std::array<std::uint8_t, 65536> matrixState{};
            matrixState.fill(0x5A);
            Require(sceOpusCeltEncCreateEx(&context, ToState(matrixState), rate, channels, callerApplication) == 0);
            const auto matrixWords = SetupWords(instanceId, rate, channels);
            RequireState(matrixState.data(), stateSize, matrixWords.data(), matrixWords.size(), 0x5A);
            ++instanceId;
            int opusError = OPUS_OK;
            auto* reference = opus_encoder_create(rate, channels, codecApplication, &opusError);
            Require(reference && opusError == OPUS_OK);
            const int frameSize = rate / 50;
            for (int frame = 0; frame < 4; ++frame) {
                FillSine(samples.data(), frameSize, channels, rate, frame * frameSize);
                const int bytes = frame % 2 == 0 ? sceOpusCeltEncEncode(ToState(matrixState), samples.data(), frameSize, packet, sizeof(packet))
                                                 : sceOpusCeltEncEncodeWithPriority(ToState(matrixState), samples.data(), frameSize, packet, sizeof(packet), frame == 1 ? 20u : 100u);
                Require(bytes > 2 && static_cast<int>(packet[0]) >> 3 >= 16);
                std::array<std::uint8_t, 1024> expected{};
                const int expectedBytes = opus_encode(reference, samples.data(), frameSize, expected.data(), sizeof(expected));
                Require(expectedBytes == bytes && std::equal(packet, packet + bytes, expected.begin()));
            }
            int decodeError = OPUS_OK;
            auto* decoder = opus_decoder_create(rate, channels, &decodeError);
            Require(decoder && decodeError == OPUS_OK);
            std::array<std::int16_t, 5762> pcm{};
            for (int frame = 0; frame < 4; ++frame) {
                FillSine(samples.data(), frameSize, channels, rate, frame * frameSize);
                const int bytes = sceOpusCeltEncEncode(ToState(matrixState), samples.data(), frameSize, packet, sizeof(packet));
                pcm.fill(12345);
                Require(opus_decode(decoder, packet, bytes, pcm.data() + 1, frameSize, 0) == frameSize);
                Require(pcm.front() == 12345 && pcm.back() == 12345);
                RequireTone(pcm.data() + 1, frameSize, channels, rate);
            }
            opus_decoder_destroy(decoder);
            opus_encoder_destroy(reference);
            Require(sceOpusCeltEncDestroy(ToState(matrixState)) == 0);
        }
    }
    Require(sceOpusCeltEncDestroy(ToState(invalidState)) == static_cast<int>(errorBase + 0x16));

    std::array<std::uint8_t, 65536> retireState{};
    retireState.fill(0x5A);
    Require(sceOpusCeltEncCreateEx(&context, ToState(retireState), 48000, 1, callerApplication) == 0);
    ++instanceId;
    Require(sceOpusCeltEncCreateEx(&context, ToState(retireState), 48000, 2, callerApplication) == 0);
    const auto retireWords = SetupWords(instanceId, 48000, 2);
    RequireState(retireState.data(), stateSize, retireWords.data(), retireWords.size(), 0x5A);
    ++instanceId;
    Require(sceOpusCeltEncEncode(ToState(retireState), samples.data(), 960, packet, sizeof(packet)) > 2);
    Require(sceOpusCeltEncDestroy(ToState(retireState)) == 0);

    std::array<std::uint8_t, 65536> wideRateState{};
    Require(sceOpusCeltEncCreateEx(&context, ToState(wideRateState), 48000, 1, callerApplication) == 0);
    ++instanceId;
    const std::uint32_t wideRate = 0x40000064u;
    std::memcpy(wideRateState.data() + 0x14, &wideRate, sizeof wideRate);
    for (const int wrappedFrame : {1, 2, 4, 6}) {
        Require(sceOpusCeltEncEncode(ToState(wideRateState), samples.data(), wrappedFrame, packet, sizeof(packet)) == static_cast<int>(errorBase + 0x03));
        Require(sceOpusCeltEncEncodeFloat(ToState(wideRateState), floatSamples.data(), wrappedFrame, packet, sizeof(packet)) == static_cast<int>(errorBase + 0x03));
    }
    Require(sceOpusCeltEncDestroy(ToState(wideRateState)) == 0);

    std::array<std::uint8_t, 65536> floatState{};
    floatState.fill(0x5A);
    Require(sceOpusCeltEncCreateEx(&context, ToState(floatState), 48000, 1, callerApplication) == 0);
    const auto floatWords = SetupWords(instanceId, 48000, 1);
    RequireState(floatState.data(), stateSize, floatWords.data(), floatWords.size(), 0x5A);
    ++instanceId;
    for (int index = 0; index < 960; ++index)
        floatSamples[static_cast<std::size_t>(index)] = static_cast<float>(0.2 * std::sin(2 * 3.14159265358979323846 * 2000 * index / 48000.0));
    const int floatResult = sceOpusCeltEncEncodeFloat(ToState(floatState), floatSamples.data(), 960, packet, static_cast<int>(sizeof(packet)));
    Require(floatResult > 2 && static_cast<int>(packet[0]) >> 3 >= 16);
    int floatOpusError = OPUS_OK;
    auto* floatReference = opus_encoder_create(48000, 1, codecApplication, &floatOpusError);
    Require(floatReference && floatOpusError == OPUS_OK);
    std::array<std::uint8_t, 1024> floatExpected{};
    const int floatExpectedBytes = opus_encode_float(floatReference, floatSamples.data(), 960, floatExpected.data(), sizeof(floatExpected));
    Require(floatExpectedBytes == floatResult && std::equal(packet, packet + floatResult, floatExpected.begin()));
    const int priorityFloatResult = sceOpusCeltEncEncodeFloatWithPriority(ToState(floatState), floatSamples.data(), 960, packet, static_cast<int>(sizeof(packet)), 20u);
    Require(priorityFloatResult > 2 && static_cast<int>(packet[0]) >> 3 >= 16);
    const int priorityFloatExpectedBytes = opus_encode_float(floatReference, floatSamples.data(), 960, floatExpected.data(), sizeof(floatExpected));
    Require(priorityFloatExpectedBytes == priorityFloatResult && std::equal(packet, packet + priorityFloatResult, floatExpected.begin()));
    opus_encoder_destroy(floatReference);
    Require(sceOpusCeltEncDestroy(ToState(floatState)) == 0);

    std::array<std::uint8_t, 65536> liveState{};
    Require(sceOpusCeltEncCreateEx(&context, ToState(liveState), 48000, 2, callerApplication) == 0);
    ++instanceId;
    Require(sceOpusCeltEncDestroy(ToState(liveState)) == 0);
    Require(sceOpusCeltEncTerminate(&context) == 0);
    RequireThrows([&] { sceOpusCeltEncTerminate(&context); });
    RequireThrows([&] { sceOpusCeltEncCreateEx(&context, ToState(liveState), 48000, 2, callerApplication); });
    Require(sceOpusCeltEncCreate(ToState(liveState), 48000, 1, callerApplication) == 0);
    ++instanceId;
    Require(sceOpusCeltEncCreate(ToState(liveState), 48000, 2, callerApplication) == 0);
    ++instanceId;
    Require(sceOpusCeltEncDestroy(ToState(liveState)) == 0);
    RequireCtl(callerApplication, codecApplication);
    RequireEarlyAnswers(callerApplication);
    RequireMultistreamCreate(callerApplication);
    RequireCrossKindReuse(callerApplication);
    RequireConcurrentDestroyAndIndependentEncoders(callerApplication, codecApplication);
    RequireGuestStatePointers(callerApplication);
    RequireGuestContextPointers(callerApplication);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
}
