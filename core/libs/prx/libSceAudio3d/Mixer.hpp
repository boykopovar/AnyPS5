#ifndef CORE_LIBS_PRX_LIBSCEAUDIO3D_MIXER_HPP
#define CORE_LIBS_PRX_LIBSCEAUDIO3D_MIXER_HPP

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "prx/libSceAudioOut/src/AudioOut2Spatial.hpp"

namespace Audio3dInternal {

struct Source {
    const void* samples;
    std::uint32_t num_samples;
    std::uint32_t channels;
    bool is_float;
    AudioOut2StereoGain gain;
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

inline float ReadSample(const Source& source, std::uint32_t frame, std::uint32_t channel) {
    const std::size_t index = static_cast<std::size_t>(frame) * source.channels + channel;
    if (source.is_float) {
        const float value = static_cast<const float*>(source.samples)[index];
        return std::isnan(value) ? 0.0f : value;
    }
    return static_cast<float>(static_cast<const std::int16_t*>(source.samples)[index]) / 32768.0f;
}

inline AudioOut2StereoGain ObjectGain(const AudioOut2ObjectPlacement& placement, float gain, float spread, float spreadRadius) {
    auto placed = AudioOut2ObjectGain(placement);
    if (placement.position && placement.passthrough == 0 && !AudioOut2IsAmbisonicsChannel(placement.ambisonics)) {
        const auto center = AudioOut2PanDirection({0.0f, 0.0f, 1.0f});
        const float amount = std::clamp(spread * spreadRadius, 0.0f, 1.0f);
        placed.left += (center.left - placed.left) * amount;
        placed.right += (center.right - placed.right) * amount;
    }
    return {placed.left * gain, placed.right * gain};
}

inline void MixFrame(const Source* sources, std::size_t count, std::uint32_t granularity, std::vector<std::int16_t>& out, std::vector<float>* scratch = nullptr) {
    std::vector<float> localScratch;
    std::vector<float>& mix = scratch == nullptr ? localScratch : *scratch;
    mix.assign(static_cast<std::size_t>(granularity) * 2, 0.0f);
    for (std::size_t source_index = 0; source_index < count; ++source_index) {
        const Source& src = sources[source_index];
        if (src.samples == nullptr || src.num_samples == 0 || std::isnan(src.gain.left) || std::isnan(src.gain.right)) continue;
        for (std::uint32_t frame = 0; frame < granularity && frame < src.num_samples; ++frame) {
            const std::size_t left_index = static_cast<std::size_t>(frame) * 2;
            float left = ReadSample(src, frame, kChannelL);
            float right = src.channels == 1 ? left : ReadSample(src, frame, kChannelR);
            if (src.channels > kChannelCenter) {
                const float center = ReadSample(src, frame, kChannelCenter) * kSurroundFold;
                left += center;
                right += center;
            }
            if (src.channels > kChannelLs) left += ReadSample(src, frame, kChannelLs) * kSurroundFold;
            if (src.channels > kChannelRs) right += ReadSample(src, frame, kChannelRs) * kSurroundFold;
            if (src.channels > kChannelLrs) left += ReadSample(src, frame, kChannelLrs) * kSurroundFold;
            if (src.channels > kChannelRrs) right += ReadSample(src, frame, kChannelRrs) * kSurroundFold;
            mix[left_index] += left * src.gain.left;
            mix[left_index + 1] += right * src.gain.right;
        }
    }
    out.resize(static_cast<std::size_t>(granularity) * 2);
    for (std::size_t i = 0; i < out.size(); ++i) {
        const float clamped = std::isnan(mix[i]) ? 0.0f : std::clamp(mix[i], -1.0f, 1.0f);
        out[i] = static_cast<std::int16_t>(std::lround(clamped * 32767.0f));
    }
}

}

#endif
