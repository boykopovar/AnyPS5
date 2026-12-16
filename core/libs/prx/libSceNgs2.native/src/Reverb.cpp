#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

#include "prx/libc/include/General.hpp"
#include "Ngs2Internal.hpp"

static constexpr std::uint32_t TAP_RING_SAMPLES = 14400;
static constexpr std::uint32_t EARLY_TAPS = 4;
static constexpr std::uint32_t COMBS = 16;
static constexpr std::uint32_t ALLPASSES = 4;
static constexpr std::uint32_t LFE_CHANNEL = 3;

static constexpr float TAP_TIMES[8][EARLY_TAPS] = {
    {0, 11, 23, 35}, {0, 14.75f, 26.5499992f, 38.0299988f}, {0, 6, 17, 29}, {0, 8, 20, 53},
    {0, 11, 17, 30}, {0, 16, 30, 55}, {0, 20, 29, 40}, {0, 37, 47, 62},
};
static constexpr float TAP_GAINS[8][EARLY_TAPS] = {
    {0.7f, 0.4f, 0.134f, 0.1f}, {0.7f, 0.4f, 0.3f, 0.1f}, {0.7f, 0.45f, -0.6f, 0.2f}, {0.7f, 0.55f, -0.6f, 0.2f},
    {0.7f, -0.45f, 0.6f, 0.3f}, {0.7f, 0.7f, 0.7f, 0.4f}, {0.7f, 0.7f, -0.4f, 0.3f}, {0.7f, 0.7f, -0.4f, 0.4f},
};
static constexpr float COMB_TIMES[COMBS] = {
    22.0100002f, 23.25f, 24.75f, 26.6000004f, 28.25f, 29.6299992f, 31.0599995f, 32.4399986f,
    33.6899986f, 34.9500008f, 36.2900009f, 37.6500015f, 38.9900017f, 40.3499985f, 41.6699982f, 43.0499992f,
};
static constexpr float ALLPASS_TIMES[ALLPASSES] = {11.5799999f, 9.18999958f, 7.0999999f, 4.69000006f};
static constexpr std::int32_t ALLPASS_OFFSETS[8][ALLPASSES] = {
    {0, -32, -6, -11}, {-10, -5, 0, -34}, {-8, -3, -33, -5}, {-7, -9, -5, -8},
    {-33, -8, -8, 0}, {-11, -21, -10, -7}, {-9, -10, -27, -3}, {-6, -11, -9, -24},
};
static constexpr std::uint16_t CHANNEL_COMBS[8] = {0xaaaa, 0x5555, 0xcccc, 0x3333, 0x0ff0, 0x9ab2, 0x3c3c, 0x399c};
static constexpr Ngs2ReverbI3DL2Param SETUP_PARAMS{1.0f, 0.0f, -10000, 0, 0, 1.0f, 0.5f, -10000, 0.02f, -10000, 0.04f, 100.0f, 100.0f, 5000.0f, {}};

struct Ngs2ReverbTaps {
    std::array<std::uint32_t, EARLY_TAPS + 1> delays{};
    std::array<float, EARLY_TAPS + 1> gains{};
};

struct Ngs2Comb {
    std::vector<float> buffer;
    std::uint32_t cursor = 0;
    float feedback = 0.0f;
    float lowpassIn = 0.0f;
    float lowpassBack = 0.0f;
    float direct = 0.0f;
    float filtered = 0.0f;
    float emphasis = 0.0f;
    float emphasisBack = 0.0f;
    float previous = 0.0f;
    float lowpass = 0.0f;
};

struct Ngs2Allpass {
    std::vector<float> buffer;
    std::uint32_t cursor = 0;
};

struct Ngs2ReverbChannel {
    std::array<Ngs2Allpass, ALLPASSES> allpasses;
    float y1 = 0.0f;
    float y2 = 0.0f;
    float wet = 0.0f;
    float dry = 0.0f;
};

struct Ngs2ReverbState {
    Ngs2ReverbI3DL2Param params{};
    bool reset = true;
    bool custom = false;
    bool active = false;
    std::uint32_t ringSamples = TAP_RING_SAMPLES;
    bool changed = true;
    std::uint32_t sampleRate = 0;
    std::vector<float> ring;
    std::uint32_t ringCursor = 0;
    Ngs2ReverbTaps taps;
    float earlyGain = 0.0f;
    float lateGain = 0.0f;
    float density = NAN;
    std::array<Ngs2Comb, COMBS> combs;
    std::array<Ngs2ReverbChannel, 8> channels;
    std::vector<float> input;
    std::vector<float> mapped;
    std::vector<float> mono;
    std::vector<float> early;
    std::vector<float> late;
    std::vector<float> oldEarly;
    std::vector<float> oldLate;
    std::vector<float> combSamples;
    std::vector<float> tail;
    bool roomFilter = false;
    float roomB0 = 0.0f;
    float roomA1 = 0.0f;
    float roomA2 = 0.0f;
};

void Ngs2ReverbDeleter::operator()(Ngs2ReverbState* reverb) const {
    delete reverb;
}

static float Millibels(float millibels) {
    if (millibels < -10000.0f) return 0.0f;
    return static_cast<float>(std::pow(10.0, static_cast<double>(millibels * 0.0005f)));
}

static float Clamp(float value, float low, float high) {
    return value < low ? low : std::min(high, value);
}

static std::int32_t ClampMillibels(std::int32_t value, std::int32_t high) {
    return std::max<std::int32_t>(-10000, std::min(value, high));
}

static std::uint32_t Samples(float milliseconds, float rate) {
    return static_cast<std::uint32_t>(rate * milliseconds * 0.001f + 0.5f);
}

static void Ramp(float* samples, float from, float to, std::uint32_t grain, const float* source, bool accumulate) {
    if (from == to) {
        if (accumulate) {
            for (std::uint32_t i = 0; i < grain; ++i) samples[i] += source[i] * to;
        } else {
            for (std::uint32_t i = 0; i < grain; ++i) samples[i] = source[i] * to;
        }
        return;
    }
    const float step = (to - from) / static_cast<float>(grain);
    float gain = from;
    if (accumulate) {
        for (std::uint32_t i = 0; i < grain; ++i) {
            samples[i] += source[i] * gain;
            gain += step;
        }
    } else {
        for (std::uint32_t i = 0; i < grain; ++i) {
            samples[i] = source[i] * gain;
            gain += step;
        }
    }
}

static void RunTaps(const Ngs2ReverbState& reverb, const Ngs2ReverbTaps& taps, const float* __restrict__ input, std::uint32_t grain, float* __restrict__ early, float* __restrict__ late) {
    const auto size = static_cast<std::uint32_t>(reverb.ring.size());
    const float* const ringData = reverb.ring.data();
    const std::uint32_t cursor = reverb.ringCursor;
    std::fill_n(early, grain, 0.0f);
    std::fill_n(late, grain, 0.0f);
    for (std::uint32_t tap = 0; tap <= EARLY_TAPS; ++tap) {
        float* __restrict__ out = tap < EARLY_TAPS ? early : late;
        const float gain = taps.gains[tap];
        const std::uint32_t delay = taps.delays[tap];
        const std::uint32_t ringCount = std::min(grain, delay);
        std::uint32_t read = (cursor + size - delay) % size;
        std::uint32_t i = 0;
        while (i < ringCount) {
            const std::uint32_t chunk = std::min(ringCount - i, size - read);
            const float* __restrict__ src = ringData + read;
            for (std::uint32_t k = 0; k < chunk; ++k) out[i + k] += src[k] * gain;
            i += chunk;
            read += chunk;
            if (read == size) read = 0;
        }
        for (; i < grain; ++i) {
            out[i] += input[i - delay] * gain;
        }
    }
}

static Ngs2ReverbTaps TapsFor(const Ngs2ReverbI3DL2Param& params, std::uint32_t size, float rate) {
    Ngs2ReverbTaps taps;
    const std::uint32_t pattern = params.reflection_pattern < 8 ? params.reflection_pattern : params.reflection_pattern - 8;
    const auto early = std::min(static_cast<std::uint32_t>(params.reflections_delay * rate * 1000.0f * 0.001f + 0.5f), size);
    const auto late = std::min(static_cast<std::uint32_t>((params.reflections_delay + params.reverb_delay) * rate * 1000.0f * 0.001f + 0.5f), size);
    const auto last = static_cast<std::uint32_t>(rate * TAP_TIMES[pattern][EARLY_TAPS - 1] * 0.001f + 0.5f);
    const std::uint32_t limit = params.reflection_pattern > 7 ? size : late;
    const float scale = early + last > limit ? static_cast<float>(limit - early) / static_cast<float>(last) : 1.0f;
    taps.delays[0] = early;
    taps.gains[0] = TAP_GAINS[pattern][0];
    for (std::uint32_t tap = 1; tap < EARLY_TAPS; tap++) {
        taps.delays[tap] = static_cast<std::uint32_t>(scale * TAP_TIMES[pattern][tap] * rate * 0.001f + 0.5f) + early;
        taps.gains[tap] = taps.delays[tap] == taps.delays[tap - 1] ? 0.0f : TAP_GAINS[pattern][tap];
    }
    taps.delays[EARLY_TAPS] = std::min(early + static_cast<std::uint32_t>(params.reverb_delay * rate * 1000.0f * 0.001f + 0.5f), size);
    taps.gains[EARLY_TAPS] = 1.0f;
    return taps;
}

static void SetupComb(Ngs2Comb& comb, std::uint32_t length, const Ngs2ReverbI3DL2Param& params, float rate, bool clear) {
    if (clear || comb.buffer.size() != length) {
        comb.buffer.assign(length, 0.0f);
        if (comb.cursor >= length) comb.cursor = 0;
    }
    comb.feedback = std::pow(10.0f, static_cast<float>(length) / rate / params.decay_time * -3.0f);
    const float ratio = params.decay_hf_ratio;
    if (ratio > 1.0f) {
        const float high = std::pow(10.0f, (ratio - 1.0f) * std::log10(comb.feedback));
        comb.lowpassIn = 0.0506209731f;
        comb.lowpassBack = 0.949379027f;
        comb.direct = 1.0f;
        comb.filtered = 1.0f - high;
    } else {
        float shaped = ratio * ratio;
        if (0.8f > ratio) {
            shaped = (0.8f - ratio) * -0.857142925f + 0.8f;
            shaped *= shaped;
        }
        const float back = std::min(0.99977994f, std::log10(comb.feedback) * 2.30258512f * 0.25f * (1.0f - 1.0f / shaped));
        comb.lowpassIn = 1.0f - back;
        comb.lowpassBack = back;
        comb.direct = 0.0f;
        comb.filtered = 1.0f;
    }
    const float root = std::sqrt(ratio);
    const float tilt = (1.0f - root) / (root + 1.0f);
    comb.emphasis = tilt / (1.0f - tilt) + 1.0f;
    comb.emphasisBack = -tilt / (1.0f - tilt);
}

static void Reset(Ngs2ReverbState& reverb) {
    reverb.ring.assign(reverb.ringSamples, 0.0f);
    reverb.ringCursor = 0;
    reverb.taps = {};
    reverb.earlyGain = 1.0f;
    reverb.lateGain = 1.0f;
    reverb.density = NAN;
    reverb.combs = {};
    reverb.channels = {};
}

static void ApplyParams(Ngs2ReverbState& reverb, float rate) {
    const auto& params = reverb.params;
    reverb.taps = TapsFor(params, static_cast<std::uint32_t>(reverb.ring.size()), rate);
    const float room = std::min(1.0f, Millibels(static_cast<float>(params.room)));
    reverb.earlyGain = Millibels(static_cast<float>(ClampMillibels(params.reflections, 1000))) * room;
    reverb.lateGain = Millibels(static_cast<float>(ClampMillibels(params.reverb, 2000) - 2400)) * room;
    const bool densityChanged = !(reverb.density == params.density);
    reverb.density = params.density;
    const float densityScale = params.density * -3.0f / 100.0f + 4.0f;
    for (std::uint32_t i = 0; i < COMBS; i++) {
        auto length = static_cast<std::uint32_t>(rate * COMB_TIMES[i] / densityScale * 0.001f + 0.5f);
        length += ~length & 1;
        SetupComb(reverb.combs[i], length, params, rate, densityChanged);
    }
    for (std::uint32_t channel = 0; channel < 8; channel++) {
        for (std::uint32_t stage = 0; stage < ALLPASSES; stage++) {
            auto& allpass = reverb.channels[channel].allpasses[stage];
            const auto signedLength = static_cast<std::int32_t>(Samples(ALLPASS_TIMES[stage], rate)) + ALLPASS_OFFSETS[channel][stage];
            if (signedLength < 1) throw std::runtime_error("NGS2: reverb at a sample rate of " + std::to_string(reverb.sampleRate) + " Hz is not implemented");
            const auto length = static_cast<std::uint32_t>(signedLength);
            if (allpass.buffer.size() != length) allpass.buffer.assign(length, 0.0f);
            if (allpass.cursor >= length) allpass.cursor = 0;
        }
    }
}

static void UpdateRoomFilter(Ngs2ReverbState& reverb, float rate) {
    const auto& params = reverb.params;
    const float roomHf = Millibels(static_cast<float>(ClampMillibels(params.room_hf, 0)));
    reverb.roomFilter = 1.0f > roomHf;
    if (!reverb.roomFilter) return;
    const float cosine = std::cos(params.hf_reference * 6.28318548f / rate);
    const float root = std::sqrt((roomHf + roomHf) * (1.0f - cosine) - roomHf * roomHf * (1.0f - cosine * cosine));
    const float pole = ((1.0f - roomHf * cosine) - root) / (1.0f - roomHf);
    reverb.roomB0 = (1.0f - pole) * (1.0f - pole);
    reverb.roomA1 = pole + pole;
    reverb.roomA2 = pole * -pole;
}

static void RunCustomRoomFilter(const Ngs2ReverbState& reverb, Ngs2ReverbChannel& state, float* samples, std::uint32_t grain) {
    const float b = reverb.roomB0;
    const float a1 = reverb.roomA1;
    const float a2 = reverb.roomA2;
    const float h1 = b * a1;
    const float h2 = b * a2 + h1 * a1;
    const float h3 = h1 * a2 + h2 * a1;
    const std::array<float, 4> x0{b, h1, h2, h3};
    const std::array<float, 4> x1{0, b, h1, h2};
    const std::array<float, 4> x2{0, 0, b, h1};
    const std::array<float, 4> x3{0, 0, 0, b};
    const float feedback1 = a2 + a1 * a1;
    const float feedback2 = a1 * a2 + feedback1 * a1;
    const float feedback3 = feedback1 * a2 + feedback2 * a1;
    const float previous1 = a2 * a1;
    const float previous2 = a2 * a2 + previous1 * a1;
    const float previous3 = previous1 * a2 + previous2 * a1;
    const std::array<float, 4> y1{a1, feedback1, feedback2, feedback3};
    const std::array<float, 4> y2{a2, previous1, previous2, previous3};
    std::uint32_t i = 0;
    for (; i + 4 <= grain; i += 4) {
        const std::array<float, 4> input{samples[i], samples[i + 1], samples[i + 2], samples[i + 3]};
        for (std::uint32_t lane = 0; lane < 4; lane++) {
            float odd = std::fma(x1[lane], input[1], x3[lane] * input[3]);
            odd = std::fma(y1[lane], state.y1, odd);
            float even = std::fma(x0[lane], input[0], x2[lane] * input[2]);
            even = std::fma(y2[lane], state.y2, even);
            samples[i + lane] = even + odd;
        }
        state.y2 = samples[i + 2];
        state.y1 = samples[i + 3];
    }
    for (; i < grain; i++) {
        const float y = std::fma(a2, state.y2, std::fma(a1, state.y1, b * samples[i]));
        state.y2 = state.y1;
        state.y1 = y;
        samples[i] = y;
    }
}

static void RunComb(Ngs2Comb& comb, const float* __restrict__ input, float* __restrict__ output, std::uint32_t grain) {
    const auto length = static_cast<std::uint32_t>(comb.buffer.size());
    float* __restrict__ buf = comb.buffer.data();
    std::uint32_t cursor = comb.cursor;
    const float emphasis = comb.emphasis;
    const float emphasisBack = comb.emphasisBack;
    const float lowpassIn = comb.lowpassIn;
    const float lowpassBack = comb.lowpassBack;
    const float direct = comb.direct;
    const float filtered = comb.filtered;
    const float feedback = comb.feedback;
    float previous = comb.previous;
    float lowpass = comb.lowpass;
    std::uint32_t pos = 0;
    while (pos < grain) {
        const std::uint32_t chunk = std::min(grain - pos, length - cursor);
        for (std::uint32_t k = 0; k < chunk; ++k) {
            const float in = input[pos + k];
            const float emphasized = in * emphasis + previous * emphasisBack;
            previous = in;
            const float delayed = buf[cursor + k];
            lowpass = delayed * lowpassIn + lowpass * lowpassBack;
            const float back = (delayed * direct + lowpass * filtered) * feedback;
            buf[cursor + k] = emphasized + back;
            output[pos + k] = back;
        }
        pos += chunk;
        cursor += chunk;
        if (cursor == length) cursor = 0;
    }
    comb.cursor = cursor;
    comb.previous = previous;
    comb.lowpass = lowpass;
}

static void RunAllpass(Ngs2Allpass& allpass, float gain, float* __restrict__ samples, std::uint32_t grain) {
    const auto length = static_cast<std::uint32_t>(allpass.buffer.size());
    float* __restrict__ buf = allpass.buffer.data();
    std::uint32_t cursor = allpass.cursor;
    std::uint32_t pos = 0;
    while (pos < grain) {
        const std::uint32_t chunk = std::min(grain - pos, length - cursor);
        for (std::uint32_t k = 0; k < chunk; ++k) {
            const float delayed = buf[cursor + k];
            const float stored = delayed * gain + samples[pos + k];
            buf[cursor + k] = stored;
            samples[pos + k] = delayed - gain * stored;
        }
        pos += chunk;
        cursor += chunk;
        if (cursor == length) cursor = 0;
    }
    allpass.cursor = cursor;
}

static void MixDown(const float* input, std::uint32_t channels, std::uint32_t grain, float* mono, const Ngs2ReverbState& reverb) {
    if (reverb.custom) {
        const auto mask = reverb.params.reserved[0];
        const auto count = std::popcount(((1u << channels) - 1) & ~mask);
        const float gain = count == 0 ? 0.0f : (count <= 2 ? 1.0f : 0.707106769f) / std::sqrt(static_cast<float>(count));
        bool first = true;
        for (std::uint32_t c = 0; c < channels; c++) {
            if ((mask & (1u << c)) != 0) continue;
            const float* channel = input + static_cast<std::size_t>(c) * grain;
            for (std::uint32_t i = 0; i < grain; i++) mono[i] = first ? channel[i] * gain : mono[i] + channel[i] * gain;
            first = false;
        }
        return;
    }
    const float* channel[8];
    for (std::uint32_t c = 0; c < channels; c++) channel[c] = input + static_cast<std::size_t>(c) * grain;
    if (channels == 1) {
        std::copy(channel[0], channel[0] + grain, mono);
        return;
    }
    const float gain = channels == 2 ? 0.707000017f : channels == 6 ? 0.316000015f : 0.26699999f;
    for (std::uint32_t i = 0; i < grain; i++) mono[i] = channel[0][i] * gain;
    for (std::uint32_t c = 1; c < channels; c++) {
        if (c == LFE_CHANNEL) continue;
        for (std::uint32_t i = 0; i < grain; i++) mono[i] += channel[c][i] * gain;
    }
}

static bool ProcessReverb(const std::vector<float>& source, std::vector<float>& dest, std::uint32_t inputChannels, std::uint32_t channels, Ngs2ReverbState& reverb, std::uint32_t grain, std::uint32_t sampleRate) {
    const float rate = static_cast<float>(sampleRate);
    if (reverb.sampleRate != sampleRate) {
        reverb.sampleRate = sampleRate;
        reverb.reset = true;
    }
    const bool reset = reverb.reset;
    if (reset) {
        Reset(reverb);
        reverb.changed = true;
    }
    const bool aliasInput = &source == &dest && inputChannels == channels;
    if (aliasInput) {
        reverb.input.resize(source.size());
        if (!source.empty()) std::memcpy(reverb.input.data(), source.data(), source.size() * sizeof(float));
    }
    const auto& input = aliasInput ? reverb.input : source;
    auto& mono = reverb.mono;
    auto& early = reverb.early;
    auto& late = reverb.late;
    mono.assign(grain, 0.0f);
    early.resize(grain);
    late.resize(grain);
    MixDown(input.data(), inputChannels, grain, mono.data(), reverb);
    auto& mapped = reverb.mapped;
    if (inputChannels != channels) {
        mapped.assign(static_cast<std::size_t>(grain) * channels, 0.0f);
        for (std::uint32_t dst = 0; dst < channels; dst++) {
            for (std::uint32_t src = 0; src < inputChannels; src++) {
                const float level = Ngs2FixedDownmixLevel(inputChannels, src, channels, dst);
                if (level == 0.0f) continue;
                for (std::uint32_t i = 0; i < grain; i++) mapped[static_cast<std::size_t>(dst) * grain + i] += input[static_cast<std::size_t>(src) * grain + i] * level;
            }
        }
        dest.assign(static_cast<std::size_t>(grain) * channels, 0.0f);
    }
    const std::vector<float>& direct = inputChannels != channels ? mapped : input;
    if (reverb.changed) {
        auto& oldEarly = reverb.oldEarly;
        auto& oldLate = reverb.oldLate;
        oldEarly.resize(grain);
        oldLate.resize(grain);
        RunTaps(reverb, reverb.taps, mono.data(), grain, oldEarly.data(), oldLate.data());
        ApplyParams(reverb, rate);
        UpdateRoomFilter(reverb, rate);
        RunTaps(reverb, reverb.taps, mono.data(), grain, early.data(), late.data());
        Ramp(early.data(), 0.0f, 1.0f, grain, early.data(), false);
        Ramp(early.data(), 1.0f, 0.0f, grain, oldEarly.data(), true);
        Ramp(late.data(), 0.0f, 1.0f, grain, late.data(), false);
        Ramp(late.data(), 1.0f, 0.0f, grain, oldLate.data(), true);
    } else {
        RunTaps(reverb, reverb.taps, mono.data(), grain, early.data(), late.data());
    }
    const auto ringSize = static_cast<std::uint32_t>(reverb.ring.size());
    std::uint32_t ringCursor = reverb.ringCursor;
    std::uint32_t writtenRing = 0;
    while (writtenRing < grain) {
        const std::uint32_t chunk = std::min(grain - writtenRing, ringSize - ringCursor);
        std::memcpy(reverb.ring.data() + ringCursor, mono.data() + writtenRing, chunk * sizeof(float));
        writtenRing += chunk;
        ringCursor += chunk;
        if (ringCursor == ringSize) ringCursor = 0;
    }
    reverb.ringCursor = ringCursor;
    auto& combs = reverb.combSamples;
    combs.resize(static_cast<std::size_t>(COMBS) * grain);
    for (std::uint32_t i = 0; i < COMBS; i++) RunComb(reverb.combs[i], late.data(), combs.data() + static_cast<std::size_t>(i) * grain, grain);
    const auto& params = reverb.params;
    bool audible = false;
    for (std::uint32_t channel = 0; channel < channels; channel++) {
        auto& state = reverb.channels[channel];
        float* out = dest.data() + static_cast<std::size_t>(channel) * grain;
        const float* in = direct.data() + static_cast<std::size_t>(channel) * grain;
        const bool excluded = reverb.custom ? (params.reserved[0] & (1u << channel)) != 0 : channel == LFE_CHANNEL;
        if (excluded) {
            std::copy(in, in + grain, out);
        } else {
            auto& tail = reverb.tail;
            tail.assign(grain, 0.0f);
            std::uint32_t selected = 0;
            for (std::uint32_t i = 0; i < COMBS; i++) {
                if ((CHANNEL_COMBS[channel] >> i & 1) == 0) continue;
                const float weight = (selected & 1) != 0 ? 1.0f : 1.0f / (static_cast<float>(selected) * 0.5f * 20.0f + 40.0f) * (params.density + -100.0f) + 1.0f;
                const float* comb = combs.data() + static_cast<std::size_t>(i) * grain;
                for (std::uint32_t n = 0; n < grain; n++) tail[n] += comb[n] * weight;
                selected++;
            }
            for (auto& allpass : state.allpasses) RunAllpass(allpass, params.diffusion * 0.005f, tail.data(), grain);
            for (std::uint32_t n = 0; n < grain; n++) out[n] = early[n] * reverb.earlyGain + tail[n] * reverb.lateGain;
            if (reverb.custom && reverb.roomFilter) {
                RunCustomRoomFilter(reverb, state, out, grain);
            } else if (reverb.roomFilter) {
                const float b0 = reverb.roomB0;
                const float a1 = reverb.roomA1;
                const float a2 = reverb.roomA2;
                float y1 = state.y1;
                float y2 = state.y2;
                for (std::uint32_t n = 0; n < grain; n++) {
                    const float y = b0 * out[n] + a1 * y1 + a2 * y2;
                    y2 = y1;
                    y1 = y;
                    out[n] = y;
                }
                state.y1 = y1;
                state.y2 = y2;
            } else if (grain >= 2) {
                state.y2 = out[grain - 2];
                state.y1 = out[grain - 1];
            } else if (grain == 1) {
                state.y2 = state.y1;
                state.y1 = out[0];
            }
        }
        const float wet = excluded ? 0.0f : params.wet;
        Ramp(out, reset ? wet : state.wet, wet, grain, out, false);
        Ramp(out, reset ? params.dry : state.dry, params.dry, grain, in, true);
        state.wet = wet;
        state.dry = params.dry;
        for (std::uint32_t n = 0; n < grain && !audible; n++) audible = out[n] != 0.0f;
    }
    reverb.reset = false;
    reverb.changed = false;
    return audible;
}

void Ngs2CheckReverbParams(const Ngs2ReverbI3DL2Param& params) {
    if (std::isnan(params.wet) || std::isnan(params.dry) || std::isnan(params.decay_time) || std::isnan(params.decay_hf_ratio) || std::isnan(params.reflections_delay) ||
        std::isnan(params.reverb_delay) || std::isnan(params.diffusion) || std::isnan(params.density) || std::isnan(params.hf_reference)) {
        APS5_INVALID_ARG_EX;
    }
}

static void SetReverbParams(Ngs2Reverb& reverb, const Ngs2ReverbI3DL2Param& params) {
    Ngs2CheckReverbParams(params);
    if (!reverb) reverb.reset(new Ngs2ReverbState{});
    auto& stored = reverb->params;
    stored = params;
    stored.wet = reverb->custom ? params.wet : Clamp(params.wet, 0.0f, 32.0f);
    stored.dry = reverb->custom ? params.dry : Clamp(params.dry, 0.0f, 32.0f);
    stored.reflection_pattern = params.reflection_pattern < 16 ? params.reflection_pattern : 0;
    stored.decay_time = Clamp(params.decay_time, 0.1f, 20.0f);
    stored.decay_hf_ratio = Clamp(params.decay_hf_ratio, 0.00999999978f, 2.0f);
    stored.reflections_delay = Clamp(params.reflections_delay, 0.0f, 0.300000012f);
    stored.reverb_delay = Clamp(params.reverb_delay, 0.0f, 0.100000001f);
    stored.diffusion = Clamp(params.diffusion, 0.0f, 100.0f);
    stored.density = Clamp(params.density, 0.0f, 100.0f);
    stored.hf_reference = Clamp(params.hf_reference, 20.0f, 20000.0f);
    reverb->changed = true;
}

bool Ngs2ProcessReverb(Ngs2Voice& voice, std::uint32_t grain, std::uint32_t sampleRate) {
    return ProcessReverb(voice.samples, voice.samples, voice.InputChannels(), voice.channels, *voice.reverb, grain, sampleRate);
}

void Ngs2SetReverbParams(Ngs2Voice& voice, const Ngs2ReverbI3DL2Param& params) {
    SetReverbParams(voice.reverb, params);
}

Ngs2Reverb Ngs2CreateCustomReverb(std::uint32_t size) {
    Ngs2Reverb reverb(new Ngs2ReverbState{});
    reverb->custom = true;
    reverb->ringSamples = size == 0 ? 4800 : 14400;
    return reverb;
}

void Ngs2SetCustomReverbParams(Ngs2Reverb& reverb, const Ngs2ReverbI3DL2Param& params) {
    SetReverbParams(reverb, params);
    reverb->active = true;
}

bool Ngs2ProcessCustomReverb(Ngs2Voice& voice, std::size_t module, std::uint32_t grain, std::uint32_t sampleRate) {
    auto& reverb = *voice.customReverb[module];
    const auto& info = voice.rack->customModules[module];
    if (!voice.customBuffers.empty() && (voice.outputTransition != Ngs2VoiceTransition::None || voice.state == Ngs2PlayState::Paused ||
        (voice.stateFlags & SCE_NGS2_VOICE_STATE_FLAG_PAUSED) != 0)) {
        throw std::runtime_error("NGS2: custom Reverb voice transitions with multiple buffers are not verified");
    }
    if (!reverb.active) {
        if (info.source_buffer_id != info.dest_buffer_id) throw std::runtime_error("NGS2: custom Reverb bypass between different buffers is not verified");
        return voice.hasSamples;
    }
    return ProcessReverb(voice.Samples(info.source_buffer_id), voice.Samples(info.dest_buffer_id), voice.InputChannels(), voice.channels, reverb, grain, sampleRate);
}

void Ngs2SetupReverb(Ngs2Voice& voice) {
    voice.reverb.reset(new Ngs2ReverbState{});
    Ngs2SetReverbParams(voice, SETUP_PARAMS);
}

void Ngs2ClearCustomReverb(Ngs2Voice& voice) {
    for (auto& reverb : voice.customReverb) {
        if (reverb) reverb->reset = true;
    }
}

void Ngs2ResetCustomReverb(Ngs2Voice& voice) {
    for (auto& reverb : voice.customReverb) {
        if (reverb) {
            reverb->active = false;
            reverb->reset = true;
        }
    }
}

void Ngs2ClearReverb(Ngs2Voice& voice) {
    if (voice.reverb) voice.reverb->reset = true;
    Ngs2ClearCustomReverb(voice);
}
