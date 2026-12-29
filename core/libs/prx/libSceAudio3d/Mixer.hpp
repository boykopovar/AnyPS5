#ifndef CORE_LIBS_PRX_LIBSCEAUDIO3D_MIXER_HPP
#define CORE_LIBS_PRX_LIBSCEAUDIO3D_MIXER_HPP

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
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

inline float ReadSample(const Source& source, std::uint32_t frame, std::uint32_t channel) {
    const std::size_t index = static_cast<std::size_t>(frame) * source.channels + channel;
    if (source.is_float) {
        const float value = static_cast<const float*>(source.samples)[index];
        return std::isnan(value) ? 0.0f : value;
    }
    return static_cast<float>(static_cast<const std::int16_t*>(source.samples)[index]) / 32768.0f;
}

inline void SpatializeObject(float x, float y, float z, float gain, float spread, float downmixSpreadRadius, bool heightAware, bool passthrough, float& outGain, float& outPan) {
    if (passthrough) {
        outGain = gain;
        outPan = 0.0f;
        return;
    }
    const double dx = static_cast<double>(x);
    const double dy = static_cast<double>(y);
    const double dz = static_cast<double>(z);
    const double distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (std::isnan(distance) || distance <= 1e-6) {
        outGain = gain;
        outPan = 0.0f;
        return;
    }
    if (!std::isfinite(distance)) {
        outGain = 0.0f;
        outPan = 0.0f;
        return;
    }
    const double attenuation = distance <= 1.0 ? 1.0 : (1.0 / distance);
    const double zNorm = dz / distance;
    const double rearFactor = zNorm < 0.0 ? (0.85 + 0.15 * (1.0 + zNorm)) : 1.0;
    const double horiz = heightAware ? distance : std::sqrt(dx * dx + dz * dz);
    const double rawPan = horiz > 1e-6 ? std::clamp(dx / horiz, -1.0, 1.0) : 0.0;
    const double spreadAmount = std::clamp(static_cast<double>(spread) * static_cast<double>(downmixSpreadRadius), 0.0, 1.0);
    outPan = static_cast<float>(rawPan * (1.0 - spreadAmount));
    outGain = static_cast<float>(static_cast<double>(gain) * attenuation * rearFactor);
}

inline void MixFrame(const Source* sources, std::size_t count, std::uint32_t granularity, std::vector<std::int16_t>& out, std::vector<float>* scratch = nullptr) {
    std::vector<float> localScratch;
    std::vector<float>& mix = scratch == nullptr ? localScratch : *scratch;
    mix.assign(static_cast<std::size_t>(granularity) * 2, 0.0f);
    for (std::size_t source_index = 0; source_index < count; ++source_index) {
        const Source& src = sources[source_index];
        if (src.samples == nullptr || src.num_samples == 0 || std::isnan(src.gain)) continue;
        const float pan = std::isnan(src.pan) ? 0.0f : std::clamp(src.pan, -1.0f, 1.0f);
        const float gl = (pan <= 0.0f ? 1.0f : 1.0f - pan) * src.gain;
        const float gr = (pan >= 0.0f ? 1.0f : 1.0f + pan) * src.gain;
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
            if (gl != 0.0f) mix[left_index] += left * gl;
            if (gr != 0.0f) mix[left_index + 1] += right * gr;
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
