#ifndef CORE_LIBS_PRX_LIBSCEAUDIO3D_MIXER_HPP
#define CORE_LIBS_PRX_LIBSCEAUDIO3D_MIXER_HPP

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

namespace Audio3dInternal {

struct Source {
    const void* samples;
    std::uint32_t num_samples;
    std::uint32_t channels;
    bool is_float;
    float gain;
    float pan;
};

constexpr float kSurroundFold = 0.7071f;
constexpr std::uint32_t kChannelL = 0;
constexpr std::uint32_t kChannelR = 1;
constexpr std::uint32_t kChannelCenter = 2;
[[maybe_unused]] constexpr std::uint32_t kChannelLfe = 3;
constexpr std::uint32_t kChannelLs = 4;
constexpr std::uint32_t kChannelRs = 5;
constexpr std::uint32_t kChannelLrs = 6;
constexpr std::uint32_t kChannelRrs = 7;

inline float SanitizeFloatSample(float value) {
    return std::isnan(value) ? 0.0f : value;
}

inline float ReadSample(const Source& source, std::uint32_t frame, std::uint32_t channel) {
    const std::size_t index = static_cast<std::size_t>(frame) * source.channels + channel;
    if (source.is_float) {
        return SanitizeFloatSample(static_cast<const float*>(source.samples)[index]);
    }
    return static_cast<float>(static_cast<const std::int16_t*>(source.samples)[index]) * (1.0f / 32768.0f);
}

template <typename TSample>
inline float LoadSampleNormalized(const TSample* ptr, std::size_t index) {
    if constexpr (std::is_same_v<TSample, float>) {
        return SanitizeFloatSample(ptr[index]);
    } else {
        return static_cast<float>(ptr[index]) * (1.0f / 32768.0f);
    }
}

template <typename TSample, std::uint32_t FixedChannels>
inline void MixSourceSpecialized(const TSample* samples, std::uint32_t channels, std::uint32_t frames, float gl, float gr, float* mix) {
    for (std::uint32_t frame = 0; frame < frames; ++frame) {
        const std::size_t base = static_cast<std::size_t>(frame) * (FixedChannels ? FixedChannels : channels);
        const std::size_t outIdx = static_cast<std::size_t>(frame) * 2;
        if constexpr (FixedChannels == 1) {
            const float sample = LoadSampleNormalized(samples, base);
            mix[outIdx] += sample * gl;
            mix[outIdx + 1] += sample * gr;
        } else if constexpr (FixedChannels == 2) {
            mix[outIdx] += LoadSampleNormalized(samples, base) * gl;
            mix[outIdx + 1] += LoadSampleNormalized(samples, base + 1) * gr;
        } else if constexpr (FixedChannels == 6) {
            const float center = LoadSampleNormalized(samples, base + kChannelCenter) * kSurroundFold;
            const float left = LoadSampleNormalized(samples, base + kChannelL) + center + LoadSampleNormalized(samples, base + kChannelLs) * kSurroundFold;
            const float right = LoadSampleNormalized(samples, base + kChannelR) + center + LoadSampleNormalized(samples, base + kChannelRs) * kSurroundFold;
            mix[outIdx] += left * gl;
            mix[outIdx + 1] += right * gr;
        } else if constexpr (FixedChannels == 8) {
            const float center = LoadSampleNormalized(samples, base + kChannelCenter) * kSurroundFold;
            const float left = LoadSampleNormalized(samples, base + kChannelL) + center
                + LoadSampleNormalized(samples, base + kChannelLs) * kSurroundFold
                + LoadSampleNormalized(samples, base + kChannelLrs) * kSurroundFold;
            const float right = LoadSampleNormalized(samples, base + kChannelR) + center
                + LoadSampleNormalized(samples, base + kChannelRs) * kSurroundFold
                + LoadSampleNormalized(samples, base + kChannelRrs) * kSurroundFold;
            mix[outIdx] += left * gl;
            mix[outIdx + 1] += right * gr;
        } else {
            float left = LoadSampleNormalized(samples, base + kChannelL);
            float right = channels == 1 ? left : LoadSampleNormalized(samples, base + kChannelR);
            if (channels > kChannelCenter) {
                const float center = LoadSampleNormalized(samples, base + kChannelCenter) * kSurroundFold;
                left += center;
                right += center;
            }
            if (channels > kChannelLs) left += LoadSampleNormalized(samples, base + kChannelLs) * kSurroundFold;
            if (channels > kChannelRs) right += LoadSampleNormalized(samples, base + kChannelRs) * kSurroundFold;
            if (channels > kChannelLrs) left += LoadSampleNormalized(samples, base + kChannelLrs) * kSurroundFold;
            if (channels > kChannelRrs) right += LoadSampleNormalized(samples, base + kChannelRrs) * kSurroundFold;
            mix[outIdx] += left * gl;
            mix[outIdx + 1] += right * gr;
        }
    }
}

template <typename TSample>
inline void MixSourceTyped(const Source& src, std::uint32_t frames, float gl, float gr, float* mix) {
    const auto* samples = static_cast<const TSample*>(src.samples);
    switch (src.channels) {
        case 1: MixSourceSpecialized<TSample, 1>(samples, 1, frames, gl, gr, mix); break;
        case 2: MixSourceSpecialized<TSample, 2>(samples, 2, frames, gl, gr, mix); break;
        case 6: MixSourceSpecialized<TSample, 6>(samples, 6, frames, gl, gr, mix); break;
        case 8: MixSourceSpecialized<TSample, 8>(samples, 8, frames, gl, gr, mix); break;
        default: MixSourceSpecialized<TSample, 0>(samples, src.channels, frames, gl, gr, mix); break;
    }
}

inline void MixFrame(const Source* sources, std::size_t count, std::uint32_t granularity, std::vector<std::int16_t>& out) {
    const std::size_t outSamples = static_cast<std::size_t>(granularity) * 2;
    if (count == 0 || outSamples == 0) {
        out.assign(outSamples, 0);
        return;
    }
    constexpr std::size_t kStackMixSamples = 2048;
    float stackMix[kStackMixSamples];
    std::vector<float> heapMix;
    float* mix = outSamples <= kStackMixSamples ? stackMix : (heapMix.resize(outSamples), heapMix.data());
    std::fill_n(mix, outSamples, 0.0f);
    for (std::size_t source_index = 0; source_index < count; ++source_index) {
        const Source& src = sources[source_index];
        if (src.samples == nullptr || src.num_samples == 0 || src.channels == 0 || std::isnan(src.gain)) continue;
        const float pan = std::isnan(src.pan) ? 0.0f : std::clamp(src.pan, -1.0f, 1.0f);
        const float gl = (pan <= 0.0f ? 1.0f : 1.0f - pan) * src.gain;
        const float gr = (pan >= 0.0f ? 1.0f : 1.0f + pan) * src.gain;
        const std::uint32_t frames = std::min(granularity, src.num_samples);
        if (src.is_float) MixSourceTyped<float>(src, frames, gl, gr, mix);
        else MixSourceTyped<std::int16_t>(src, frames, gl, gr, mix);
    }
    out.resize(outSamples);
    for (std::size_t i = 0; i < outSamples; ++i) {
        const float value = mix[i];
        if (std::isnan(value)) {
            out[i] = 0;
            continue;
        }
        const float clamped = value < -1.0f ? -1.0f : (value > 1.0f ? 1.0f : value);
        const double scaled = static_cast<double>(clamped * 32767.0f);
        out[i] = static_cast<std::int16_t>(scaled >= 0.0 ? scaled + 0.5 : scaled - 0.5);
    }
}

}

#endif
