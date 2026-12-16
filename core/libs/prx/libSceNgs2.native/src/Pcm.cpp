#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>
#include <stdexcept>

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
#include <immintrin.h>
#endif

#include "Ngs2Internal.hpp"

std::size_t Ngs2PcmSampleBytes(std::uint32_t waveformType) {
    switch (waveformType) {
        case SCE_NGS2_WAVEFORM_TYPE_PCM_U8: return 1;
        case SCE_NGS2_WAVEFORM_TYPE_PCM_I16L: return 2;
        case SCE_NGS2_WAVEFORM_TYPE_PCM_I24L: return 3;
        case SCE_NGS2_WAVEFORM_TYPE_PCM_I32L:
        case SCE_NGS2_WAVEFORM_TYPE_PCM_F32L: return 4;
        case SCE_NGS2_WAVEFORM_TYPE_PCM_F64L: return 8;
        default: throw std::runtime_error("NGS2: PCM waveform type " + Ngs2Hex(waveformType) + " is not implemented");
    }
}

static std::int16_t ReadI16Le(const std::uint8_t* p) {
    if constexpr (std::endian::native == std::endian::little) {
        std::int16_t value = 0;
        std::memcpy(&value, p, sizeof(value));
        return value;
    } else {
        const auto raw = static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[0]) | (static_cast<std::uint16_t>(p[1]) << 8));
        return std::bit_cast<std::int16_t>(raw);
    }
}

static std::int32_t ReadI32Le(const std::uint8_t* p) {
    if constexpr (std::endian::native == std::endian::little) {
        std::int32_t value = 0;
        std::memcpy(&value, p, sizeof(value));
        return value;
    } else {
        const auto raw = static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
            (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
        return std::bit_cast<std::int32_t>(raw);
    }
}

static float ReadF32Le(const std::uint8_t* p) {
    if constexpr (std::endian::native == std::endian::little) {
        float value = 0.0f;
        std::memcpy(&value, p, sizeof(value));
        return value;
    } else {
        const auto raw = static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
            (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
        return std::bit_cast<float>(raw);
    }
}

static double ReadF64Le(const std::uint8_t* p) {
    if constexpr (std::endian::native == std::endian::little) {
        double value = 0.0;
        std::memcpy(&value, p, sizeof(value));
        return value;
    } else {
        std::uint64_t raw = 0;
        for (std::size_t i = 0; i < 8; ++i) raw |= static_cast<std::uint64_t>(p[i]) << (i * 8);
        return std::bit_cast<double>(raw);
    }
}

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
static const bool kPcmCpuHasAvx2 = [] {
    __builtin_cpu_init();
    return __builtin_cpu_supports("avx2") != 0;
}();

static inline bool PcmCpuHasAvx2() { return kPcmCpuHasAvx2; }

[[gnu::target("avx2")]]
static std::uint32_t ReadPcmI16MonoAvx2(const std::uint8_t* frames, float* dest, std::uint32_t count) {
    const __m256 vscale = _mm256_set1_ps(1.0f / 32768.0f);
    std::uint32_t i = 0;
    for (; i + 8 <= count; i += 8) {
        const __m128i raw = _mm_loadu_si128(reinterpret_cast<const __m128i*>(frames + static_cast<std::size_t>(i) * 2));
        const __m256i i32 = _mm256_cvtepi16_epi32(raw);
        _mm256_storeu_ps(dest + i, _mm256_mul_ps(_mm256_cvtepi32_ps(i32), vscale));
    }
    return i;
}

[[gnu::target("avx2")]]
static std::uint32_t ReadPcmI16StereoAvx2(const std::uint8_t* frames, float* d0, float* d1, std::uint32_t count) {
    const __m256 vscale = _mm256_set1_ps(1.0f / 32768.0f);
    std::uint32_t i = 0;
    for (; i + 8 <= count; i += 8) {
        const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(frames + static_cast<std::size_t>(i) * 4));
        const __m256i ri = _mm256_srai_epi32(v, 16);
        const __m256i li = _mm256_srai_epi32(_mm256_slli_epi32(v, 16), 16);
        _mm256_storeu_ps(d0 + i, _mm256_mul_ps(_mm256_cvtepi32_ps(li), vscale));
        _mm256_storeu_ps(d1 + i, _mm256_mul_ps(_mm256_cvtepi32_ps(ri), vscale));
    }
    return i;
}

[[gnu::target("avx2")]]
static std::uint32_t ReadPcmF32StereoAvx2(const std::uint8_t* frames, float* d0, float* d1, std::uint32_t count) {
    std::uint32_t i = 0;
    for (; i + 8 <= count; i += 8) {
        const __m256 a = _mm256_loadu_ps(reinterpret_cast<const float*>(frames + static_cast<std::size_t>(i) * 8));
        const __m256 b = _mm256_loadu_ps(reinterpret_cast<const float*>(frames + static_cast<std::size_t>(i) * 8 + 32));
        const __m256 t0 = _mm256_shuffle_ps(a, b, 0x88);
        const __m256 t1 = _mm256_shuffle_ps(a, b, 0xDD);
        const __m256 lf = _mm256_castpd_ps(_mm256_permute4x64_pd(_mm256_castps_pd(t0), 0xD8));
        const __m256 rf = _mm256_castpd_ps(_mm256_permute4x64_pd(_mm256_castps_pd(t1), 0xD8));
        _mm256_storeu_ps(d0 + i, lf);
        _mm256_storeu_ps(d1 + i, rf);
    }
    return i;
}

[[gnu::target("avx2")]]
static std::uint32_t ReadPcmU8MonoAvx2(const std::uint8_t* frames, float* dest, std::uint32_t count) {
    const __m256 vscale = _mm256_set1_ps(1.0f / 128.0f);
    const __m256i vbias = _mm256_set1_epi32(128);
    std::uint32_t i = 0;
    for (; i + 8 <= count; i += 8) {
        const __m128i raw = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(frames + i));
        const __m256i i32 = _mm256_sub_epi32(_mm256_cvtepu8_epi32(raw), vbias);
        _mm256_storeu_ps(dest + i, _mm256_mul_ps(_mm256_cvtepi32_ps(i32), vscale));
    }
    return i;
}

[[gnu::target("avx2")]]
static std::uint32_t ReadPcmU8StereoAvx2(const std::uint8_t* frames, float* d0, float* d1, std::uint32_t count) {
    const __m256 vscale = _mm256_set1_ps(1.0f / 128.0f);
    const __m256i vbias = _mm256_set1_epi32(128);
    const __m256i vmask = _mm256_set1_epi32(0xFF);
    std::uint32_t i = 0;
    for (; i + 8 <= count; i += 8) {
        const __m128i raw = _mm_loadu_si128(reinterpret_cast<const __m128i*>(frames + static_cast<std::size_t>(i) * 2));
        const __m256i v = _mm256_cvtepu16_epi32(raw);
        const __m256i li = _mm256_sub_epi32(_mm256_and_si256(v, vmask), vbias);
        const __m256i ri = _mm256_sub_epi32(_mm256_srli_epi32(v, 8), vbias);
        _mm256_storeu_ps(d0 + i, _mm256_mul_ps(_mm256_cvtepi32_ps(li), vscale));
        _mm256_storeu_ps(d1 + i, _mm256_mul_ps(_mm256_cvtepi32_ps(ri), vscale));
    }
    return i;
}
#endif

void Ngs2ReadPcmFrames(std::uint32_t waveformType, std::uint32_t channels, const std::uint8_t* frames,
                       float* dest, std::uint32_t stride, std::uint32_t count) {
    if (count == 0 || channels == 0) return;
    if (frames == nullptr) {
        static_cast<void>(Ngs2PcmSampleBytes(waveformType));
        for (std::uint32_t ch = 0; ch < channels; ++ch) {
            std::fill_n(dest + static_cast<std::size_t>(ch) * stride, count, 0.0f);
        }
        return;
    }
    switch (waveformType) {
        case SCE_NGS2_WAVEFORM_TYPE_PCM_I16L: {
            constexpr float scale = 1.0f / 32768.0f;
            if (channels == 1) {
                std::uint32_t i = 0;
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
                if (count >= 8 && PcmCpuHasAvx2()) i = ReadPcmI16MonoAvx2(frames, dest, count);
#endif
                for (; i < count; ++i) {
                    dest[i] = static_cast<float>(ReadI16Le(frames + static_cast<std::size_t>(i) * 2)) * scale;
                }
            } else if (channels == 2) {
                float* d0 = dest;
                float* d1 = dest + stride;
                std::uint32_t i = 0;
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
                if (count >= 8 && PcmCpuHasAvx2()) i = ReadPcmI16StereoAvx2(frames, d0, d1, count);
#endif
                for (; i < count; ++i) {
                    const auto* p = frames + static_cast<std::size_t>(i) * 4;
                    d0[i] = static_cast<float>(ReadI16Le(p)) * scale;
                    d1[i] = static_cast<float>(ReadI16Le(p + 2)) * scale;
                }
            } else {
                const std::size_t frameBytes = static_cast<std::size_t>(channels) * 2;
                for (std::uint32_t i = 0; i < count; ++i) {
                    const auto* p = frames + static_cast<std::size_t>(i) * frameBytes;
                    for (std::uint32_t ch = 0; ch < channels; ++ch) {
                        dest[static_cast<std::size_t>(ch) * stride + i] = static_cast<float>(ReadI16Le(p + static_cast<std::size_t>(ch) * 2)) * scale;
                    }
                }
            }
            return;
        }
        case SCE_NGS2_WAVEFORM_TYPE_PCM_F32L: {
            if (channels == 1) {
                if constexpr (std::endian::native == std::endian::little) {
                    std::memcpy(dest, frames, static_cast<std::size_t>(count) * sizeof(float));
                } else {
                    for (std::uint32_t i = 0; i < count; ++i) dest[i] = ReadF32Le(frames + static_cast<std::size_t>(i) * 4);
                }
            } else if (channels == 2) {
                float* d0 = dest;
                float* d1 = dest + stride;
                std::uint32_t i = 0;
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
                if (count >= 8 && PcmCpuHasAvx2()) i = ReadPcmF32StereoAvx2(frames, d0, d1, count);
#endif
                for (; i < count; ++i) {
                    const auto* p = frames + static_cast<std::size_t>(i) * 8;
                    d0[i] = ReadF32Le(p);
                    d1[i] = ReadF32Le(p + 4);
                }
            } else {
                const std::size_t frameBytes = static_cast<std::size_t>(channels) * 4;
                for (std::uint32_t i = 0; i < count; ++i) {
                    const auto* p = frames + static_cast<std::size_t>(i) * frameBytes;
                    for (std::uint32_t ch = 0; ch < channels; ++ch) {
                        dest[static_cast<std::size_t>(ch) * stride + i] = ReadF32Le(p + static_cast<std::size_t>(ch) * 4);
                    }
                }
            }
            return;
        }
        case SCE_NGS2_WAVEFORM_TYPE_PCM_U8: {
            constexpr float scale = 1.0f / 128.0f;
            if (channels == 1) {
                std::uint32_t i = 0;
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
                if (count >= 8 && PcmCpuHasAvx2()) i = ReadPcmU8MonoAvx2(frames, dest, count);
#endif
                for (; i < count; ++i) dest[i] = static_cast<float>(static_cast<int>(frames[i]) - 128) * scale;
            } else if (channels == 2) {
                float* d0 = dest;
                float* d1 = dest + stride;
                std::uint32_t i = 0;
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
                if (count >= 8 && PcmCpuHasAvx2()) i = ReadPcmU8StereoAvx2(frames, d0, d1, count);
#endif
                for (; i < count; ++i) {
                    d0[i] = static_cast<float>(static_cast<int>(frames[static_cast<std::size_t>(i) * 2]) - 128) * scale;
                    d1[i] = static_cast<float>(static_cast<int>(frames[static_cast<std::size_t>(i) * 2 + 1]) - 128) * scale;
                }
            } else {
                for (std::uint32_t i = 0; i < count; ++i) {
                    const auto* p = frames + static_cast<std::size_t>(i) * channels;
                    for (std::uint32_t ch = 0; ch < channels; ++ch) {
                        dest[static_cast<std::size_t>(ch) * stride + i] = static_cast<float>(static_cast<int>(p[ch]) - 128) * scale;
                    }
                }
            }
            return;
        }
        case SCE_NGS2_WAVEFORM_TYPE_PCM_I24L: {
            constexpr float scale = 1.0f / 8388608.0f;
            const std::size_t frameBytes = static_cast<std::size_t>(channels) * 3;
            for (std::uint32_t i = 0; i < count; ++i) {
                const auto* p = frames + static_cast<std::size_t>(i) * frameBytes;
                for (std::uint32_t ch = 0; ch < channels; ++ch) {
                    const auto* s = p + static_cast<std::size_t>(ch) * 3;
                    const auto u = static_cast<std::uint32_t>(s[0]) | (static_cast<std::uint32_t>(s[1]) << 8) | (static_cast<std::uint32_t>(s[2]) << 16);
                    dest[static_cast<std::size_t>(ch) * stride + i] = static_cast<float>(static_cast<std::int32_t>(u ^ 0x800000u) - 0x800000) * scale;
                }
            }
            return;
        }
        case SCE_NGS2_WAVEFORM_TYPE_PCM_I32L: {
            constexpr double scale = 1.0 / 2147483648.0;
            const std::size_t frameBytes = static_cast<std::size_t>(channels) * 4;
            for (std::uint32_t i = 0; i < count; ++i) {
                const auto* p = frames + static_cast<std::size_t>(i) * frameBytes;
                for (std::uint32_t ch = 0; ch < channels; ++ch) {
                    dest[static_cast<std::size_t>(ch) * stride + i] = static_cast<float>(static_cast<double>(ReadI32Le(p + static_cast<std::size_t>(ch) * 4)) * scale);
                }
            }
            return;
        }
        case SCE_NGS2_WAVEFORM_TYPE_PCM_F64L: {
            const std::size_t frameBytes = static_cast<std::size_t>(channels) * 8;
            for (std::uint32_t i = 0; i < count; ++i) {
                const auto* p = frames + static_cast<std::size_t>(i) * frameBytes;
                for (std::uint32_t ch = 0; ch < channels; ++ch) {
                    dest[static_cast<std::size_t>(ch) * stride + i] = static_cast<float>(ReadF64Le(p + static_cast<std::size_t>(ch) * 8));
                }
            }
            return;
        }
        default:
            throw std::runtime_error("NGS2: PCM sample conversion is not implemented");
    }
}
