#include <algorithm>
#include <bit>
#include <cstddef>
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

static std::uint16_t ReadLe16(const std::uint8_t* data) {
    if constexpr (std::endian::native == std::endian::little) {
        std::uint16_t value = 0;
        std::memcpy(&value, data, sizeof(value));
        return value;
    } else {
        return static_cast<std::uint16_t>(data[0]) | (static_cast<std::uint16_t>(data[1]) << 8);
    }
}

static std::uint32_t ReadLe24(const std::uint8_t* data) {
    return static_cast<std::uint32_t>(data[0]) |
           (static_cast<std::uint32_t>(data[1]) << 8) |
           (static_cast<std::uint32_t>(data[2]) << 16);
}

static std::uint32_t ReadLe32(const std::uint8_t* data) {
    if constexpr (std::endian::native == std::endian::little) {
        std::uint32_t value = 0;
        std::memcpy(&value, data, sizeof(value));
        return value;
    } else {
        return static_cast<std::uint32_t>(data[0]) |
               (static_cast<std::uint32_t>(data[1]) << 8) |
               (static_cast<std::uint32_t>(data[2]) << 16) |
               (static_cast<std::uint32_t>(data[3]) << 24);
    }
}

static std::uint64_t ReadLe64(const std::uint8_t* data) {
    if constexpr (std::endian::native == std::endian::little) {
        std::uint64_t value = 0;
        std::memcpy(&value, data, sizeof(value));
        return value;
    } else {
        std::uint64_t value = 0;
        for (std::size_t i = 0; i < 8; ++i) value |= static_cast<std::uint64_t>(data[i]) << (i * 8);
        return value;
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

void Ngs2ReadPcmFrames(std::uint32_t waveformType, std::uint32_t channels, const std::uint8_t* frames, float* dest, std::uint32_t stride, std::uint32_t count) {
    Ngs2PcmSampleBytes(waveformType);
    if (count == 0 || channels == 0) return;
    if (frames == nullptr) {
        for (std::uint32_t c = 0; c < channels; ++c) {
            std::fill_n(dest + static_cast<std::size_t>(c) * stride, count, 0.0f);
        }
        return;
    }
    switch (waveformType) {
        case SCE_NGS2_WAVEFORM_TYPE_PCM_U8: {
            constexpr float scale = 1.0f / 128.0f;
            if (channels == 1) {
                std::uint32_t i = 0;
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
                if (count >= 8 && PcmCpuHasAvx2()) i = ReadPcmU8MonoAvx2(frames, dest, count);
#endif
                for (; i < count; ++i) {
                    dest[i] = static_cast<float>(static_cast<int>(frames[i]) - 128) * scale;
                }
            } else if (channels == 2) {
                float* __restrict__ out0 = dest;
                float* __restrict__ out1 = dest + stride;
                std::uint32_t i = 0;
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
                if (count >= 8 && PcmCpuHasAvx2()) i = ReadPcmU8StereoAvx2(frames, out0, out1, count);
#endif
                for (; i < count; ++i) {
                    out0[i] = static_cast<float>(static_cast<int>(frames[i * 2]) - 128) * scale;
                    out1[i] = static_cast<float>(static_cast<int>(frames[i * 2 + 1]) - 128) * scale;
                }
            } else {
                for (std::uint32_t c = 0; c < channels; ++c) {
                    float* __restrict__ out = dest + static_cast<std::size_t>(c) * stride;
                    const std::uint8_t* p = frames + c;
                    for (std::uint32_t i = 0; i < count; ++i) {
                        out[i] = static_cast<float>(static_cast<int>(p[static_cast<std::size_t>(i) * channels]) - 128) * scale;
                    }
                }
            }
            return;
        }
        case SCE_NGS2_WAVEFORM_TYPE_PCM_I16L: {
            constexpr float scale = 1.0f / 32768.0f;
            if (channels == 1) {
                std::uint32_t i = 0;
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
                if (count >= 8 && PcmCpuHasAvx2()) i = ReadPcmI16MonoAvx2(frames, dest, count);
#endif
                for (; i < count; ++i) {
                    const auto s = std::bit_cast<std::int16_t>(ReadLe16(frames + static_cast<std::size_t>(i) * 2));
                    dest[i] = static_cast<float>(s) * scale;
                }
            } else if (channels == 2) {
                float* __restrict__ out0 = dest;
                float* __restrict__ out1 = dest + stride;
                std::uint32_t i = 0;
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
                if (count >= 8 && PcmCpuHasAvx2()) i = ReadPcmI16StereoAvx2(frames, out0, out1, count);
#endif
                for (; i < count; ++i) {
                    const auto* f = frames + static_cast<std::size_t>(i) * 4;
                    out0[i] = static_cast<float>(std::bit_cast<std::int16_t>(ReadLe16(f))) * scale;
                    out1[i] = static_cast<float>(std::bit_cast<std::int16_t>(ReadLe16(f + 2))) * scale;
                }
            } else {
                for (std::uint32_t c = 0; c < channels; ++c) {
                    float* __restrict__ out = dest + static_cast<std::size_t>(c) * stride;
                    const std::uint8_t* p = frames + static_cast<std::size_t>(c) * 2;
                    for (std::uint32_t i = 0; i < count; ++i) {
                        const auto s = std::bit_cast<std::int16_t>(ReadLe16(p + static_cast<std::size_t>(i) * channels * 2));
                        out[i] = static_cast<float>(s) * scale;
                    }
                }
            }
            return;
        }
        case SCE_NGS2_WAVEFORM_TYPE_PCM_I24L: {
            constexpr float scale = 1.0f / 8388608.0f;
            for (std::uint32_t c = 0; c < channels; ++c) {
                float* __restrict__ out = dest + static_cast<std::size_t>(c) * stride;
                const std::uint8_t* p = frames + static_cast<std::size_t>(c) * 3;
                for (std::uint32_t i = 0; i < count; ++i) {
                    const std::uint32_t u = ReadLe24(p + static_cast<std::size_t>(i) * channels * 3);
                    out[i] = static_cast<float>(static_cast<std::int32_t>(u ^ 0x800000u) - 0x800000) * scale;
                }
            }
            return;
        }
        case SCE_NGS2_WAVEFORM_TYPE_PCM_I32L: {
            constexpr double scale = 1.0 / 2147483648.0;
            for (std::uint32_t c = 0; c < channels; ++c) {
                float* __restrict__ out = dest + static_cast<std::size_t>(c) * stride;
                const std::uint8_t* p = frames + static_cast<std::size_t>(c) * 4;
                for (std::uint32_t i = 0; i < count; ++i) {
                    const auto s = std::bit_cast<std::int32_t>(ReadLe32(p + static_cast<std::size_t>(i) * channels * 4));
                    out[i] = static_cast<float>(static_cast<double>(s) * scale);
                }
            }
            return;
        }
        case SCE_NGS2_WAVEFORM_TYPE_PCM_F32L: {
            if (channels == 1 && std::endian::native == std::endian::little) {
                std::memcpy(dest, frames, static_cast<std::size_t>(count) * sizeof(float));
                return;
            }
            if (channels == 2) {
                float* __restrict__ out0 = dest;
                float* __restrict__ out1 = dest + stride;
                std::uint32_t i = 0;
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
                if (count >= 8 && PcmCpuHasAvx2()) i = ReadPcmF32StereoAvx2(frames, out0, out1, count);
#endif
                for (; i < count; ++i) {
                    const auto* f = frames + static_cast<std::size_t>(i) * 8;
                    out0[i] = std::bit_cast<float>(ReadLe32(f));
                    out1[i] = std::bit_cast<float>(ReadLe32(f + 4));
                }
                return;
            }
            for (std::uint32_t c = 0; c < channels; ++c) {
                float* __restrict__ out = dest + static_cast<std::size_t>(c) * stride;
                const std::uint8_t* p = frames + static_cast<std::size_t>(c) * 4;
                for (std::uint32_t i = 0; i < count; ++i) {
                    out[i] = std::bit_cast<float>(ReadLe32(p + static_cast<std::size_t>(i) * channels * 4));
                }
            }
            return;
        }
        case SCE_NGS2_WAVEFORM_TYPE_PCM_F64L: {
            for (std::uint32_t c = 0; c < channels; ++c) {
                float* __restrict__ out = dest + static_cast<std::size_t>(c) * stride;
                const std::uint8_t* p = frames + static_cast<std::size_t>(c) * 8;
                for (std::uint32_t i = 0; i < count; ++i) {
                    out[i] = static_cast<float>(std::bit_cast<double>(ReadLe64(p + static_cast<std::size_t>(i) * channels * 8)));
                }
            }
            return;
        }
        default: throw std::runtime_error("NGS2: PCM sample conversion is not implemented");
    }
}
