#include "prx/libSceOpusCeltEnc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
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

template <std::size_t Size>
OpusCeltEncoder* ToState(std::array<std::uint8_t, Size>& block) {
    return reinterpret_cast<OpusCeltEncoder*>(block.data());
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

void RequireMultistreamState(const std::uint8_t* state, std::uint32_t expectedContextId, int rate, int streams, int coupledStreams, const std::uint8_t* mapping, std::uint8_t canary) {
    constexpr std::size_t msStateSize = 0x2A0u;
    const int channels = streams + coupledStreams;
    const int flagChannels = (streams < 6) ? channels : (channels >= 10 ? channels : 9);
    const std::uint64_t expectedFlags = 0x100000001ULL | (static_cast<std::uint64_t>(flagChannels) << 3);
    const std::uint32_t expectedBitrate = static_cast<std::uint32_t>(channels * rate + 0xBB8);
    const std::uint32_t expectedFrame = static_cast<std::uint32_t>(rate / 50);

    Require(Word(state, 0x00u) != 0u);
    std::uint64_t flags = 0;
    std::memcpy(&flags, state + 0x08u, sizeof flags);
    Require(flags == expectedFlags);
    Require(Word(state, 0x10u) == static_cast<std::uint32_t>(streams));
    Require(Word(state, 0x14u) == static_cast<std::uint32_t>(coupledStreams));
    for (int i = 0; i < channels; ++i) Require(state[0x18u + static_cast<std::size_t>(i)] == mapping[i]);
    Require(Word(state, 0x24u) == static_cast<std::uint32_t>(rate));
    Require(Word(state, 0x28u) == expectedBitrate);
    Require(Word(state, 0x2Cu) == 2u);
    Require(Word(state, 0x30u) == 0x451u);
    Require(Word(state, 0x34u) == 10u);
    Require(Word(state, 0x4Cu) == expectedFrame);
    Require(Word(state, 0x78u) == 0x803u);
    Require(Word(state, 0x7Cu) == 0x451u);
    Require(Word(state, 0x80u) == 0x451u);
    Require(Word(state, 0x84u) == 1u);
    Require(Word(state, 0x88u) == 1u);
    Require(Word(state, 0x8Cu) == 0xFFFFFC18u);
    Require(Word(state, 0x90u) == expectedBitrate);
    Require(Word(state, 0x94u) == expectedFrame);
    Require(Word(state, 0x98u) == 0x17B2u);
    Require(Word(state, 0x9Cu) == 0u);
    Require(Word(state, 0xA0u) == expectedContextId);

    std::array<bool, msStateSize> covered{};
    for (std::size_t b = 0; b < 4; ++b) {
        covered[0x00u + b] = true;
        covered[0x10u + b] = true;
        covered[0x14u + b] = true;
        covered[0x24u + b] = true;
        covered[0x28u + b] = true;
        covered[0x2Cu + b] = true;
        covered[0x30u + b] = true;
        covered[0x34u + b] = true;
        covered[0x4Cu + b] = true;
        covered[0x78u + b] = true;
        covered[0x7Cu + b] = true;
        covered[0x80u + b] = true;
        covered[0x84u + b] = true;
        covered[0x88u + b] = true;
        covered[0x8Cu + b] = true;
        covered[0x90u + b] = true;
        covered[0x94u + b] = true;
        covered[0x98u + b] = true;
        covered[0xA0u + b] = true;
    }
    for (std::size_t b = 0; b < 8; ++b) covered[0x08u + b] = true;
    for (int i = 0; i < channels; ++i) covered[0x18u + static_cast<std::size_t>(i)] = true;
    for (std::size_t i = 0; i < msStateSize; ++i)
        if (!covered[i]) Require(state[i] == 0u);
    Require(state[msStateSize] == canary);
}

void RequireMultistream(int callerApplication) {
    constexpr std::size_t msStateSize = 0x2A0u;
    const std::array<std::uint8_t, 12> identity{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    const std::array<std::uint8_t, 3> reversed{2, 1, 0};

    std::array<std::uint8_t, 1024> state{};
    state.fill(0xA5u);
    errno = 71;
    Require(sceOpusCeltMultistreamEncCreate(ToMultistreamState(state), 48000, 2, 1, reversed.data(), callerApplication) == 0);
    Require(errno == 71);
    RequireMultistreamState(state.data(), 0u, 48000, 2, 1, reversed.data(), 0xA5u);
    const std::uint32_t firstInstance = Word(state.data(), 0x00u);

    const std::uint32_t contextId = 0x42u;
    state.fill(0x5Au);
    errno = 71;
    Require(sceOpusCeltMultistreamEncCreateEx(&contextId, ToMultistreamState(state), 48000, 6, 0, identity.data(), callerApplication) == 0);
    Require(errno == 71);
    RequireMultistreamState(state.data(), contextId, 48000, 6, 0, identity.data(), 0x5Au);
    Require(Word(state.data(), 0x00u) != firstInstance);

    RequireThrows([&] { sceOpusCeltMultistreamEncCreateEx(reinterpret_cast<const std::uint32_t*>(0x10), ToMultistreamState(state), 48000, 1, 0, identity.data(), callerApplication); });

    for (const int unsupported : std::array<int, 8>{4012, 4013, 4016, 4017, 4018, 4019, 4026, 4030}) {
        std::int32_t dummy = static_cast<std::int32_t>(0xA5A5A5A5u);
        Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), unsupported, &dummy) == EncoderError(0x08));
        Require(dummy == static_cast<std::int32_t>(0xA5A5A5A5u));
    }

    std::int32_t out = static_cast<std::int32_t>(0xA5A5A5A5u);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_APPLICATION_REQUEST, static_cast<std::int32_t*>(nullptr)) == EncoderError(0x19));
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_APPLICATION_REQUEST, &out) == 0);
    Require(out == callerApplication);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_APPLICATION_REQUEST, OPUS_APPLICATION_AUDIO) == EncoderError(0x11));
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_APPLICATION_REQUEST, callerApplication) == 0);

    out = static_cast<std::int32_t>(0xA5A5A5A5u);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_BITRATE_REQUEST, static_cast<std::int32_t*>(nullptr)) == EncoderError(0x19));
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_BITRATE_REQUEST, &out) == 0);
    Require(out == 6 * 48000 + 3000);

    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_BITRATE_REQUEST, 5999) == EncoderError(0x09));
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_BITRATE_REQUEST, 1080001) == EncoderError(0x09));
    errno = 71;
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_BITRATE_REQUEST, 720001) == 0);
    Require(errno == 71);
    Require(Word(state.data(), 0x8Cu) == 720001u);
    Require(Word(state.data(), 0x9Cu) == 1u);

    std::array<std::uint8_t, 1024> smallState{};
    smallState.fill(0xA5u);
    Require(sceOpusCeltMultistreamEncCreate(ToMultistreamState(smallState), 16000, 5, 3, identity.data(), callerApplication) == 0);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(smallState), OPUS_SET_BITRATE_REQUEST, 720001) == EncoderError(0x09));
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(smallState), OPUS_SET_BITRATE_REQUEST, 720000) == 0);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(smallState), OPUS_SET_BITRATE_REQUEST, 6000) == 0);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(smallState), OPUS_SET_BITRATE_REQUEST, OPUS_AUTO) == 0);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(smallState), OPUS_SET_BITRATE_REQUEST, OPUS_BITRATE_MAX) == 0);

    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_MAX_BANDWIDTH_REQUEST, OPUS_BANDWIDTH_MEDIUMBAND) == EncoderError(0x0F));
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_MAX_BANDWIDTH_REQUEST, OPUS_BANDWIDTH_WIDEBAND) == 0);
    out = 0;
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_MAX_BANDWIDTH_REQUEST, &out) == 0);
    Require(out == OPUS_BANDWIDTH_WIDEBAND);

    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_VBR_REQUEST, 2) == EncoderError(0x0A));
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_VBR_REQUEST, 0) == 0);
    out = 99;
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_VBR_REQUEST, &out) == 0);
    Require(out == 0);

    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_BANDWIDTH_REQUEST, OPUS_BANDWIDTH_MEDIUMBAND) == EncoderError(0x0E));
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_BANDWIDTH_REQUEST, OPUS_BANDWIDTH_NARROWBAND) == 0);
    out = 0;
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_BANDWIDTH_REQUEST, &out) == 0);
    Require(out == OPUS_BANDWIDTH_NARROWBAND);

    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_COMPLEXITY_REQUEST, 11) == EncoderError(0x13));
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_COMPLEXITY_REQUEST, 3) == 0);
    out = 0;
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_COMPLEXITY_REQUEST, &out) == 0);
    Require(out == 3);

    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_PACKET_LOSS_PERC_REQUEST, 101) == EncoderError(0x14));
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_PACKET_LOSS_PERC_REQUEST, 12) == 0);
    out = 0;
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_PACKET_LOSS_PERC_REQUEST, &out) == 0);
    Require(out == 12);

    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_VBR_CONSTRAINT_REQUEST, 2) == EncoderError(0x0B));
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_VBR_CONSTRAINT_REQUEST, 0) == 0);
    out = 99;
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_VBR_CONSTRAINT_REQUEST, &out) == 0);
    Require(out == 0);

    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_FORCE_CHANNELS_REQUEST, 3) == EncoderError(0x0C));
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_FORCE_CHANNELS_REQUEST, 1) == 0);
    out = 0;
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_FORCE_CHANNELS_REQUEST, &out) == 0);
    Require(out == 1);
    errno = 71;
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_FORCE_CHANNELS_REQUEST, 2) == EncoderError(0x0C));
    Require(errno == 71);
    Require(Word(state.data(), 0x38u) == 1u);
    out = 99;
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_FORCE_CHANNELS_REQUEST, &out) == 0);
    Require(out == 1);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_FORCE_CHANNELS_REQUEST, OPUS_AUTO) == 0);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_FORCE_CHANNELS_REQUEST, &out) == 0);
    Require(out == 0);

    std::array<std::uint8_t, 1024> coupledState{};
    coupledState.fill(0x5Au);
    Require(sceOpusCeltMultistreamEncCreate(ToMultistreamState(coupledState), 48000, 2, 2, identity.data(), callerApplication) == 0);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(coupledState), OPUS_SET_FORCE_CHANNELS_REQUEST, 2) == 0);
    out = 0;
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(coupledState), OPUS_GET_FORCE_CHANNELS_REQUEST, &out) == 0);
    Require(out == 2);
    Require(Word(coupledState.data(), 0x9Cu) == 1u);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(coupledState), OPUS_SET_FORCE_CHANNELS_REQUEST, OPUS_AUTO) == 0);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(coupledState), OPUS_GET_FORCE_CHANNELS_REQUEST, &out) == 0);
    Require(out == 0);
    Require(coupledState[msStateSize] == 0x5Au);

    std::array<std::uint8_t, 1024> mixedState{};
    mixedState.fill(0x5Au);
    Require(sceOpusCeltMultistreamEncCreate(ToMultistreamState(mixedState), 48000, 2, 1, identity.data(), callerApplication) == 0);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(mixedState), OPUS_SET_FORCE_CHANNELS_REQUEST, 1) == 0);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(mixedState), OPUS_RESET_STATE) == 0);
    Require(Word(mixedState.data(), 0x9Cu) == 0u);
    errno = 71;
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(mixedState), OPUS_SET_FORCE_CHANNELS_REQUEST, 2) == EncoderError(0x0C));
    Require(errno == 71);
    Require(Word(mixedState.data(), 0x38u) == 0u);
    Require(Word(mixedState.data(), 0x9Cu) == 0u);
    Require(mixedState[msStateSize] == 0x5Au);

    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_SIGNAL_REQUEST, 3003) == EncoderError(0x12));
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_SIGNAL_REQUEST, OPUS_SIGNAL_VOICE) == 0);
    out = 0;
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_SIGNAL_REQUEST, &out) == 0);
    Require(out == OPUS_SIGNAL_VOICE);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_SIGNAL_REQUEST, OPUS_AUTO) == 0);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_SIGNAL_REQUEST, &out) == 0);
    Require(out == 0);

    out = static_cast<std::int32_t>(0xA5A5A5A5u);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_LOOKAHEAD_REQUEST, &out) == 0);
    Require(out == 120);
    out = static_cast<std::int32_t>(0xA5A5A5A5u);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_SAMPLE_RATE_REQUEST, &out) == 0);
    Require(out == 48000);

    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_PREDICTION_DISABLED_REQUEST, 2) == EncoderError(0x1E));
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_PREDICTION_DISABLED_REQUEST, 1) == 0);
    out = 0;
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_PREDICTION_DISABLED_REQUEST, &out) == 0);
    Require(out == 1);

    SetWord(state.data(), 0x70u, 0x11223344u);
    SetWord(state.data(), 0x74u, 0x55667788u);
    std::int32_t r0 = static_cast<std::int32_t>(0xA5A5A5A5u);
    std::int32_t r1 = static_cast<std::int32_t>(0xA5A5A5A5u);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), -1, static_cast<std::int32_t*>(nullptr), &r1) == EncoderError(0x19));
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), -1, &r0, static_cast<std::int32_t*>(nullptr)) == EncoderError(0x19));
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), -1, &r0, &r1) == 0);
    Require(r0 == 0x11223344 && r1 == 0x55667788);

    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_RESET_STATE) == 0);
    Require(Word(state.data(), 0x9Cu) == 0u);
    errno = 71;
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_SET_FORCE_CHANNELS_REQUEST, 2) == EncoderError(0x0C));
    Require(errno == 71);
    Require(Word(state.data(), 0x9Cu) == 0u);
    Require(Word(state.data(), 0x38u) == 0u);
    out = 99;
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_FORCE_CHANNELS_REQUEST, &out) == 0);
    Require(out == 0);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_COMPLEXITY_REQUEST, &out) == 0);
    Require(out == 10);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_VBR_REQUEST, &out) == 0);
    Require(out == 1);
    Require(sceOpusCeltMultistreamEncCtl(ToMultistreamState(state), OPUS_GET_PREDICTION_DISABLED_REQUEST, &out) == 0);
    Require(out == 0);
    Require(state[msStateSize] == 0x5Au);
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
    RequireMultistream(callerApplication);
    RequireConcurrentDestroyAndIndependentEncoders(callerApplication, codecApplication);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
}
