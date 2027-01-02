#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numbers>

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
#include <xmmintrin.h>
#endif

#include "Ngs2Internal.hpp"

static const std::array<std::array<float, 4>, 512>& SamplerKernel() {
    static const auto table = [] {
        std::array<std::array<float, 4>, 512> result{};
        for (std::uint32_t phase = 0; phase < 512; ++phase) {
            std::array<double, 4> taps{};
            double sum = 0.0;
            for (std::uint32_t tap = 0; tap < 4; ++tap) {
                const double x = static_cast<double>(tap) - 1.0 - static_cast<double>(phase) / 512.0;
                const double sinc = x == 0.0 ? 1.0 : std::sin(std::numbers::pi * x) / (std::numbers::pi * x);
                taps[tap] = sinc * (0.5 + 0.5 * std::cos(std::numbers::pi * x / 2.0));
                sum += taps[tap];
            }
            for (std::uint32_t tap = 0; tap < 4; ++tap) result[phase][tap] = static_cast<float>(std::round(taps[tap] / sum * 1e10) / 1e10);
        }
        return result;
    }();
    return table;
}

void Ngs2RestartSampler(Ngs2Voice& voice) {
    voice.phase = 0;
    voice.samplerHistory = {};
    voice.samplerCachedFrames = 4;
    voice.samplerStarved = false;
    voice.samplerEnded = false;
    voice.pcmRemaining = 0;
}

void Ngs2SaveSamplerBlock(Ngs2Voice& voice, Ngs2Block& block) {
    block.submittedRepeats = block.info.num_repeats;
    if (voice.samplerWritePosition == voice.samplerReplayBlocks.size()) voice.samplerReplayBlocks.push_back(block);
    else voice.samplerReplayBlocks[voice.samplerWritePosition] = block;
    voice.samplerWritePosition = (voice.samplerWritePosition + 1) % std::max(1u, voice.rack->maxWaveformBlocks);
}

void Ngs2ReplaySampler(Ngs2Voice& voice) {
    const auto count = voice.samplerWritePosition != 0 ? voice.samplerWritePosition : voice.samplerReplayBlocks.size();
    voice.blocks.assign(voice.samplerReplayBlocks.begin(), voice.samplerReplayBlocks.begin() + count);
    for (auto& block : voice.blocks) {
        block.numRepeated = 0;
        block.dataCursor = 0;
        block.pcmCursor = 0;
        block.started = false;
        block.info.num_repeats = block.submittedRepeats;
    }
    ++voice.waveformRevision;
    voice.decodedSamples = 0;
    voice.decodedBytes = 0;
    voice.waveformData = nullptr;
    voice.waveformUserData = 0;
    if (voice.waveformType == SCE_NGS2_WAVEFORM_TYPE_ATRAC9) Ngs2RestartAtrac9(voice);
    Ngs2RestartSampler(voice);
    Ngs2PublishBlockQueue(voice);
}

void Ngs2PrepareSampler(Ngs2Voice& voice) {
    voice.samplerScratch.resize((static_cast<std::size_t>(voice.rack->maxGrainSamples) * 4 + 4) * voice.channels);
    Ngs2RestartSampler(voice);
    voice.pendingBlockCallbacks.reserve(voice.rack->maxWaveformBlocks);
    voice.dispatchBlockCallbacks.reserve(voice.rack->maxWaveformBlocks);
    SamplerKernel();
}

void Ngs2ConsumeSampler(Ngs2Voice& voice, std::uint32_t grain, std::uint32_t sampleRate) {
    const auto revision = voice.waveformRevision;
    const auto channels = voice.channels;
    const auto maxStride = static_cast<std::size_t>(grain) * 4 + 4;
    if (voice.samplerScratch.size() < maxStride * channels) {
        throw std::runtime_error("NGS2: sampler grain exceeds its prepared scratch buffer");
    }
    const float ratio = (1.0f / static_cast<float>(sampleRate)) * static_cast<float>(voice.sampleRate) * voice.pitch;
    const auto step = std::min(static_cast<std::uint32_t>(std::min(ratio, 4.0f) * 16384.0f), 65535u);
    const auto consumed = static_cast<std::uint32_t>((voice.phase + static_cast<std::uint64_t>(step) * grain) >> 14);
    const auto cached = voice.samplerCachedFrames;
    const auto requested = consumed + 4 - cached;
    const auto stride = cached + requested;
    alignas(32) float stackScratch[2048];
    const auto needed = static_cast<std::size_t>(stride) * channels;
    float* scratch = needed <= 2048 ? stackScratch : voice.samplerScratch.data();
    for (std::uint32_t channel = 0; channel < channels; ++channel) {
        auto* dest = scratch + static_cast<std::size_t>(channel) * stride;
        std::copy_n(voice.samplerHistory[channel].begin(), cached, dest);
    }
    const auto count = voice.waveformType == SCE_NGS2_WAVEFORM_TYPE_ATRAC9
        ? Ngs2ReadSamplerAtrac9(voice, scratch + cached, stride, requested)
        : voice.waveformType == SCE_NGS2_WAVEFORM_TYPE_VAG ? Ngs2ReadSamplerVag(voice, scratch + cached, stride, requested)
        : Ngs2ReadSamplerPcm(voice, scratch + cached, stride, requested);
    if (voice.waveformRevision != revision) {
        std::fill(voice.samples.begin(), voice.samples.end(), 0.0f);
        return;
    }
    if (count < requested) {
        const auto tail = requested - count;
        for (std::uint32_t channel = 0; channel < channels; ++channel) {
            auto* dest = scratch + static_cast<std::size_t>(channel) * stride;
            std::fill_n(dest + cached + count, tail, 0.0f);
        }
    }
    if (step == 16384 && voice.phase == 0) {
        for (std::uint32_t channel = 0; channel < channels; ++channel) {
            const auto* source = scratch + static_cast<std::size_t>(channel) * stride;
            auto* dest = voice.samples.data() + static_cast<std::size_t>(channel) * grain;
            std::memcpy(dest, source + 1, static_cast<std::size_t>(grain) * sizeof(float));
            std::memcpy(voice.samplerHistory[channel].data(), source + consumed, 4 * sizeof(float));
        }
    } else if (channels == 2) {
        const auto& kernel = SamplerKernel();
        const auto* source0 = scratch;
        const auto* source1 = scratch + stride;
        auto* dest0 = voice.samples.data();
        auto* dest1 = voice.samples.data() + grain;
        auto phase = static_cast<std::uint32_t>(voice.phase);
        for (std::uint32_t i = 0; i < grain; ++i) {
            const auto index = phase >> 14;
            const auto& coefficients = kernel[(phase & 0x3fff) >> 5];
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
            const __m128 c = _mm_loadu_ps(coefficients.data());
            const __m128 p0 = _mm_mul_ps(_mm_loadu_ps(source0 + index), c);
            const __m128 p1 = _mm_mul_ps(_mm_loadu_ps(source1 + index), c);
            const __m128 s0 = _mm_add_ps(p0, _mm_shuffle_ps(p0, p0, 0xB1));
            const __m128 s1 = _mm_add_ps(p1, _mm_shuffle_ps(p1, p1, 0xB1));
            dest0[i] = _mm_cvtss_f32(_mm_add_ss(s0, _mm_movehl_ps(s0, s0)));
            dest1[i] = _mm_cvtss_f32(_mm_add_ss(s1, _mm_movehl_ps(s1, s1)));
#else
            dest0[i] = (source0[index] * coefficients[0] + source0[index + 1] * coefficients[1]) +
                (source0[index + 2] * coefficients[2] + source0[index + 3] * coefficients[3]);
            dest1[i] = (source1[index] * coefficients[0] + source1[index + 1] * coefficients[1]) +
                (source1[index + 2] * coefficients[2] + source1[index + 3] * coefficients[3]);
#endif
            phase += step;
        }
        std::memcpy(voice.samplerHistory[0].data(), source0 + consumed, 4 * sizeof(float));
        std::memcpy(voice.samplerHistory[1].data(), source1 + consumed, 4 * sizeof(float));
    } else {
        const auto& kernel = SamplerKernel();
        for (std::uint32_t channel = 0; channel < channels; ++channel) {
            const auto* source = scratch + static_cast<std::size_t>(channel) * stride;
            auto* dest = voice.samples.data() + static_cast<std::size_t>(channel) * grain;
            auto phase = static_cast<std::uint32_t>(voice.phase);
            for (std::uint32_t i = 0; i < grain; ++i) {
                const auto index = phase >> 14;
                const auto& coefficients = kernel[(phase & 0x3fff) >> 5];
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
                const __m128 p = _mm_mul_ps(_mm_loadu_ps(source + index), _mm_loadu_ps(coefficients.data()));
                const __m128 s = _mm_add_ps(p, _mm_shuffle_ps(p, p, 0xB1));
                dest[i] = _mm_cvtss_f32(_mm_add_ss(s, _mm_movehl_ps(s, s)));
#else
                const float a = source[index] * coefficients[0];
                const float b = source[index + 1] * coefficients[1];
                const float c = source[index + 2] * coefficients[2];
                const float d = source[index + 3] * coefficients[3];
                dest[i] = (a + b) + (c + d);
#endif
                phase += step;
            }
            std::memcpy(voice.samplerHistory[channel].data(), source + consumed, 4 * sizeof(float));
        }
    }
    voice.phase = (voice.phase + static_cast<std::uint64_t>(step) * grain) & 0x3fff;
    voice.samplerCachedFrames = cached + count > consumed ? std::min(4u, cached + count - consumed) : 0;
    voice.samplerStarved = count < requested;
    voice.samplerEnded = voice.samplerStarved && !voice.acceptsBlocks;
    voice.hasSamples = count != 0 || std::any_of(voice.samples.begin(), voice.samples.end(), [](float sample) { return sample != 0.0f; });
}
