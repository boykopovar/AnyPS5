#ifndef CORE_LIBS_PRX_LIBSCEAUDIOPROPAGATION_RENDERDSP_HPP
#define CORE_LIBS_PRX_LIBSCEAUDIOPROPAGATION_RENDERDSP_HPP

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
#include <immintrin.h>
#endif

namespace AudioPropagation::Dsp {

inline constexpr std::size_t MaterialBandTaps = 513;
inline constexpr int MaterialBandHalf = static_cast<int>(MaterialBandTaps / 2);
inline constexpr std::size_t HistorySize = 1u << 18;
inline constexpr std::size_t FrameSamples = 1024;
inline constexpr std::size_t MaxFrameSamples = 4096;
inline constexpr std::uint32_t MaxChannels = 36;
inline constexpr std::size_t FftRealSize = 2048;
inline constexpr std::size_t FftComplexSize = 1024;
inline constexpr std::size_t FftHalfBins = FftRealSize / 2 + 1;
inline constexpr std::size_t ConvolveInputSize = FrameSamples + MaterialBandTaps - 1;
inline constexpr std::uint64_t ExactDelaySampleLimit = std::uint64_t{1} << 38;
inline constexpr float FftMinSafePeak = 1e-12f;
inline constexpr float FftMaxSafePeak = 1e12f;

struct FilterSpectrum {
    float w0Scaled = 0.0f;
    float wNyqScaled = 0.0f;
    float wMidScaled = 0.0f;
    alignas(32) std::array<float, 512> sumWeight{};
    alignas(32) std::array<float, 512> diffWeight{};
};

struct MaterialBandData {
    std::array<std::array<float, MaterialBandTaps>, 6> taps{};
    std::array<std::array<double, FftHalfBins>, 6> spectra{};
};

struct RenderScratch {
    alignas(32) std::array<float, FftComplexSize> re{};
    alignas(32) std::array<float, FftComplexSize> im{};
    alignas(32) std::array<float, ConvolveInputSize + 1> raw{};
    alignas(32) std::array<float, MaxFrameSamples> samples{};
    alignas(32) std::array<float, MaxFrameSamples * MaxChannels> mix{};
};

template <std::size_t Q>
struct StageTwiddles {
    alignas(32) std::array<float, Q> w1Re{};
    alignas(32) std::array<float, Q> w1Im{};
    alignas(32) std::array<float, Q> w2Re{};
    alignas(32) std::array<float, Q> w2Im{};
    alignas(32) std::array<float, Q> w3Re{};
    alignas(32) std::array<float, Q> w3Im{};
};

struct FftTables {
    StageTwiddles<256> stage256{};
    StageTwiddles<64> stage64{};
    StageTwiddles<16> stage16{};
    StageTwiddles<8> stage4Dup{};
    alignas(32) std::array<float, 512> r2cCos{};
    alignas(32) std::array<float, 512> r2cSin{};
    std::array<std::uint16_t, 512> pairBinK{};
};

inline std::uint32_t reverseBase4_1024(std::uint32_t value) {
    std::uint32_t result = 0;
    for (int digit = 0; digit < 5; ++digit) {
        result = (result << 2u) | (value & 3u);
        value >>= 2u;
    }
    return result;
}

template <std::size_t Q>
inline void fillStageTwiddles(StageTwiddles<Q>& st, std::size_t logicalQ = Q) {
    constexpr double TwoPi = 6.283185307179586476925286766559;
    const double step = TwoPi / static_cast<double>(4 * logicalQ);
    for (std::size_t j = 0; j < Q; ++j) {
        const double a1 = step * static_cast<double>(j % logicalQ);
        const double a2 = a1 * 2.0;
        const double a3 = a1 * 3.0;
        st.w1Re[j] = static_cast<float>(std::cos(a1));
        st.w1Im[j] = static_cast<float>(std::sin(a1));
        st.w2Re[j] = static_cast<float>(std::cos(a2));
        st.w2Im[j] = static_cast<float>(std::sin(a2));
        st.w3Re[j] = static_cast<float>(std::cos(a3));
        st.w3Im[j] = static_cast<float>(std::sin(a3));
    }
}

inline const FftTables& fftTables() {
    static const auto tables = [] {
        constexpr double TwoPi = 6.283185307179586476925286766559;
        FftTables t{};
        fillStageTwiddles(t.stage256);
        fillStageTwiddles(t.stage64);
        fillStageTwiddles(t.stage16);
        fillStageTwiddles(t.stage4Dup, 4);

        std::size_t outIdx = 0;
        auto appendRange = [&](std::size_t start, std::size_t count) {
            for (std::size_t i = 0; i < count; ++i) {
                const std::uint32_t k = reverseBase4_1024(static_cast<std::uint32_t>(start + i));
                t.pairBinK[outIdx] = static_cast<std::uint16_t>(k);
                const double angle = TwoPi * static_cast<double>(k) / static_cast<double>(FftRealSize);
                t.r2cCos[outIdx] = static_cast<float>(std::cos(angle));
                t.r2cSin[outIdx] = static_cast<float>(std::sin(angle));
                ++outIdx;
            }
        };
        for (std::size_t stride = 256; stride >= 4; stride >>= 2u) {
            appendRange(stride, stride);
            appendRange(stride * 2, stride / 2);
        }
        appendRange(1, 1);
        return t;
    }();
    return tables;
}

inline const MaterialBandData& materialBandData() {
    static const auto data = [] {
        constexpr double Pi = 3.14159265358979323846;
        constexpr int Grid = 1024;
        constexpr int Bins = Grid / 2 + 1;
        std::array<std::array<double, Bins>, 5> lowpass{};
        for (int edge = 0; edge < 5; ++edge) {
            const double centre = static_cast<double>((4 << edge) + 1);
            const double width = (centre - 1.0) / 3.0;
            for (int bin = 0; bin < Bins; ++bin) {
                const double u = std::clamp((bin - centre) / width, -1.0, 1.0);
                lowpass[edge][bin] = 0.5 - 0.5 * std::sin(0.5 * Pi * u);
            }
        }
        std::array<double, Grid> cos1024{};
        for (int k = 0; k < Grid; ++k) {
            cos1024[static_cast<std::size_t>(k)] = std::cos(2.0 * Pi * static_cast<double>(k) / static_cast<double>(Grid));
        }
        std::array<double, FftRealSize> cos2048{};
        for (std::size_t k = 0; k < FftRealSize; ++k) {
            cos2048[k] = std::cos(2.0 * Pi * static_cast<double>(k) / static_cast<double>(FftRealSize));
        }
        MaterialBandData out{};
        for (int band = 0; band < 6; ++band) {
            std::array<double, Bins> response{};
            for (int bin = 0; bin < Bins; ++bin) {
                const double upper = band < 5 ? lowpass[band][bin] : 1.0;
                const double lower = band > 0 ? lowpass[band - 1][bin] : 0.0;
                response[bin] = upper - lower;
            }
            for (int tap = 0; tap <= 256; ++tap) {
                double sum = response[0] + response[Bins - 1] * ((tap & 1) != 0 ? -1.0 : 1.0);
                for (int bin = 1; bin < Bins - 1; ++bin) {
                    sum += 2.0 * response[bin] * cos1024[static_cast<std::size_t>((bin * tap) & (Grid - 1))];
                }
                const double window = 0.54 + 0.46 * std::cos(Pi * static_cast<double>(tap) / 256.0);
                const float value = static_cast<float>(sum / static_cast<double>(Grid) * window);
                out.taps[band][static_cast<std::size_t>(256 + tap)] = value;
                out.taps[band][static_cast<std::size_t>(256 - tap)] = value;
            }
            const auto& bandTaps = out.taps[band];
            for (std::size_t bin = 0; bin < FftHalfBins; ++bin) {
                double acc = static_cast<double>(bandTaps[256]);
                for (std::size_t tap = 1; tap <= 256; ++tap) {
                    acc += 2.0 * static_cast<double>(bandTaps[256 + tap]) * cos2048[(bin * tap) & (FftRealSize - 1)];
                }
                out.spectra[band][bin] = acc;
            }
        }
        return out;
    }();
    return data;
}

inline std::shared_ptr<const FilterSpectrum> buildFilterSpectrum(const std::array<float, 6>& absorption) {
    const auto& bands = materialBandData().spectra;
    const auto& tables = fftTables();
    std::array<double, FftHalfBins> w{};
    for (std::size_t bin = 0; bin < FftHalfBins; ++bin) {
        double value = 1.0;
        for (std::size_t band = 0; band < 6; ++band) {
            value -= static_cast<double>(absorption[band]) * bands[band][bin];
        }
        w[bin] = value;
    }
    auto spectrum = std::make_shared<FilterSpectrum>();
    constexpr double InvReal = 1.0 / static_cast<double>(FftRealSize);
    constexpr double InvComplex = 1.0 / static_cast<double>(FftComplexSize);
    constexpr double InvPair = 1.0 / static_cast<double>(FftRealSize * 2);
    spectrum->w0Scaled = static_cast<float>(w[0] * InvReal);
    spectrum->wNyqScaled = static_cast<float>(w[FftComplexSize] * InvReal);
    spectrum->wMidScaled = static_cast<float>(w[FftComplexSize / 2] * InvComplex);
    for (std::size_t i = 0; i < 511; ++i) {
        const std::size_t k = tables.pairBinK[i];
        const std::size_t kMate = FftComplexSize - k;
        spectrum->sumWeight[i] = static_cast<float>((w[k] + w[kMate]) * InvPair);
        spectrum->diffWeight[i] = static_cast<float>((w[k] - w[kMate]) * InvPair);
    }
    return spectrum;
}

inline void unwrapHistory(const std::vector<float>& history, std::int64_t firstIndex, std::size_t count, float* dst) {
    if (history.empty()) {
        std::memset(dst, 0, count * sizeof(float));
        return;
    }
    std::size_t dstOffset = 0;
    if (firstIndex < 0) {
        const std::uint64_t neg = std::uint64_t{0} - static_cast<std::uint64_t>(firstIndex);
        const std::size_t zeros = static_cast<std::size_t>(std::min<std::uint64_t>(neg, count));
        std::memset(dst, 0, zeros * sizeof(float));
        dstOffset = zeros;
        firstIndex += static_cast<std::int64_t>(zeros);
    }
    const std::size_t remaining = count - dstOffset;
    if (remaining == 0) return;
    const std::size_t mask = HistorySize - 1;
    const std::size_t startPos = static_cast<std::size_t>(static_cast<std::uint64_t>(firstIndex) & mask);
    const std::size_t firstChunk = std::min(remaining, HistorySize - startPos);
    std::memcpy(dst + dstOffset, history.data() + startPos, firstChunk * sizeof(float));
    if (firstChunk < remaining) {
        std::memcpy(dst + dstOffset + firstChunk, history.data(), (remaining - firstChunk) * sizeof(float));
    }
}

inline void renderPathScalarReference(
    const std::vector<float>& history,
    std::uint64_t start,
    std::uint32_t frame,
    float delay,
    bool filtered,
    const std::array<float, 6>& absorption,
    const std::array<float, 4>& from,
    const std::array<float, 4>& to,
    float* mix) {
    const auto read = [&](std::int64_t index) {
        if (index < 0 || history.empty()) return 0.0f;
        return history[static_cast<std::uint64_t>(index) & (HistorySize - 1)];
    };
    std::array<float, MaterialBandTaps> taps{};
    if (filtered) {
        taps[MaterialBandHalf] = 1.0f;
        const auto& responses = materialBandData().taps;
        for (std::size_t band = 0; band < 6; ++band) {
            for (std::size_t tap = 0; tap < MaterialBandTaps; ++tap) {
                taps[tap] -= absorption[band] * responses[band][tap];
            }
        }
    }
    for (std::uint32_t n = 0; n < frame; ++n) {
        const double at = static_cast<double>(start + n) - static_cast<double>(delay);
        const auto whole = static_cast<std::int64_t>(std::floor(at));
        const float fraction = static_cast<float>(at - static_cast<double>(whole));
        float sample = 0.0f;
        if (filtered) {
            for (int tap = -MaterialBandHalf; tap <= MaterialBandHalf; ++tap) {
                const float weight = taps[static_cast<std::size_t>(tap + MaterialBandHalf)];
                if (weight == 0.0f) continue;
                const float a = read(whole - tap);
                const float b = read(whole - tap + 1);
                sample += weight * (a + (b - a) * fraction);
            }
        } else {
            const float a = read(whole);
            const float b = read(whole + 1);
            sample = a + (b - a) * fraction;
        }
        const float t = static_cast<float>(n) / static_cast<float>(frame);
        for (std::uint32_t channel = 0; channel < 4; ++channel) {
            const float coefficient = from[channel] + (to[channel] - from[channel]) * t;
            mix[static_cast<std::size_t>(channel) * frame + n] += coefficient * sample;
        }
    }
}

enum class InputPackStatus {
    Ok,
    AllZero,
    Fallback,
};

template <std::size_t Q, std::size_t LogicalQ = Q>
inline void forwardStageScalar(float* re, float* im, const StageTwiddles<Q>& tw, bool zeroQ3) {
    constexpr std::size_t step = 4 * LogicalQ;
    for (std::size_t base = 0; base < FftComplexSize; base += step) {
        for (std::size_t j = 0; j < LogicalQ; ++j) {
            const std::size_t i0 = base + j;
            const std::size_t i1 = i0 + LogicalQ;
            const std::size_t i2 = i1 + LogicalQ;
            const std::size_t i3 = i2 + LogicalQ;
            const float ar = re[i0];
            const float ai = im[i0];
            const float br = re[i1];
            const float bi = im[i1];
            const float cr = re[i2];
            const float ci = im[i2];
            const float dr = zeroQ3 ? 0.0f : re[i3];
            const float di = zeroQ3 ? 0.0f : im[i3];
            const float t0r = ar + cr;
            const float t0i = ai + ci;
            const float t1r = ar - cr;
            const float t1i = ai - ci;
            const float t2r = br + dr;
            const float t2i = bi + di;
            const float t3r = br - dr;
            const float t3i = bi - di;
            re[i0] = t0r + t2r;
            im[i0] = t0i + t2i;
            const float u1r = t1r + t3i;
            const float u1i = t1i - t3r;
            const float u2r = t0r - t2r;
            const float u2i = t0i - t2i;
            const float u3r = t1r - t3i;
            const float u3i = t1i + t3r;
            const float w1r = tw.w1Re[j];
            const float w1i = tw.w1Im[j];
            const float w2r = tw.w2Re[j];
            const float w2i = tw.w2Im[j];
            const float w3r = tw.w3Re[j];
            const float w3i = tw.w3Im[j];
            re[i1] = u1r * w1r + u1i * w1i;
            im[i1] = u1i * w1r - u1r * w1i;
            re[i2] = u2r * w2r + u2i * w2i;
            im[i2] = u2i * w2r - u2r * w2i;
            re[i3] = u3r * w3r + u3i * w3i;
            im[i3] = u3i * w3r - u3r * w3i;
        }
    }
}

template <bool Inverse>
inline void stage1ButterflyScalar(float* re, float* im) {
    for (std::size_t b = 0; b < FftComplexSize; b += 4) {
        const float ar = re[b];
        const float ai = im[b];
        const float br = re[b + 1];
        const float bi = im[b + 1];
        const float cr = re[b + 2];
        const float ci = im[b + 2];
        const float dr = re[b + 3];
        const float di = im[b + 3];
        const float t0r = ar + cr;
        const float t0i = ai + ci;
        const float t1r = ar - cr;
        const float t1i = ai - ci;
        const float t2r = br + dr;
        const float t2i = bi + di;
        const float t3r = br - dr;
        const float t3i = bi - di;
        re[b] = t0r + t2r;
        im[b] = t0i + t2i;
        re[b + 2] = t0r - t2r;
        im[b + 2] = t0i - t2i;
        if constexpr (Inverse) {
            re[b + 1] = t1r - t3i;
            im[b + 1] = t1i + t3r;
            re[b + 3] = t1r + t3i;
            im[b + 3] = t1i - t3r;
        } else {
            re[b + 1] = t1r + t3i;
            im[b + 1] = t1i - t3r;
            re[b + 3] = t1r - t3i;
            im[b + 3] = t1i + t3r;
        }
    }
}

template <std::size_t Q, std::size_t LogicalQ = Q>
inline void inverseStageScalar(float* re, float* im, const StageTwiddles<Q>& tw) {
    constexpr std::size_t step = 4 * LogicalQ;
    for (std::size_t base = 0; base < FftComplexSize; base += step) {
        for (std::size_t j = 0; j < LogicalQ; ++j) {
            const std::size_t i0 = base + j;
            const std::size_t i1 = i0 + LogicalQ;
            const std::size_t i2 = i1 + LogicalQ;
            const std::size_t i3 = i2 + LogicalQ;
            const float ar = re[i0];
            const float ai = im[i0];
            const float b0r = re[i1];
            const float b0i = im[i1];
            const float c0r = re[i2];
            const float c0i = im[i2];
            const float d0r = re[i3];
            const float d0i = im[i3];
            const float w1r = tw.w1Re[j];
            const float w1i = tw.w1Im[j];
            const float w2r = tw.w2Re[j];
            const float w2i = tw.w2Im[j];
            const float w3r = tw.w3Re[j];
            const float w3i = tw.w3Im[j];
            const float br = b0r * w1r - b0i * w1i;
            const float bi = b0i * w1r + b0r * w1i;
            const float cr = c0r * w2r - c0i * w2i;
            const float ci = c0i * w2r + c0r * w2i;
            const float dr = d0r * w3r - d0i * w3i;
            const float di = d0i * w3r + d0r * w3i;
            const float t0r = ar + cr;
            const float t0i = ai + ci;
            const float t1r = ar - cr;
            const float t1i = ai - ci;
            const float t2r = br + dr;
            const float t2i = bi + di;
            const float t3r = br - dr;
            const float t3i = bi - di;
            re[i0] = t0r + t2r;
            im[i0] = t0i + t2i;
            re[i1] = t1r - t3i;
            im[i1] = t1i + t3r;
            re[i2] = t0r - t2r;
            im[i2] = t0i - t2i;
            re[i3] = t1r + t3i;
            im[i3] = t1i - t3r;
        }
    }
}

inline void inverseLastStageExtractScalar(const float* re, const float* im, const StageTwiddles<256>& tw, float* outSamples) {
    for (std::size_t j = 0; j < 256; ++j) {
        const float ar = re[j];
        const float ai = im[j];
        const float b0r = re[256 + j];
        const float b0i = im[256 + j];
        const float c0r = re[512 + j];
        const float c0i = im[512 + j];
        const float d0r = re[768 + j];
        const float d0i = im[768 + j];
        const float w1r = tw.w1Re[j];
        const float w1i = tw.w1Im[j];
        const float w2r = tw.w2Re[j];
        const float w2i = tw.w2Im[j];
        const float w3r = tw.w3Re[j];
        const float w3i = tw.w3Im[j];
        const float br = b0r * w1r - b0i * w1i;
        const float bi = b0i * w1r + b0r * w1i;
        const float cr = c0r * w2r - c0i * w2i;
        const float ci = c0i * w2r + c0r * w2i;
        const float dr = d0r * w3r - d0i * w3i;
        const float di = d0i * w3r + d0r * w3i;
        const float t0r = ar + cr;
        const float t0i = ai + ci;
        const float t1r = ar - cr;
        const float t1i = ai - ci;
        const float t2r = br + dr;
        const float t2i = bi + di;
        const float t3r = br - dr;
        const float t3i = bi - di;
        outSamples[256 + 2 * j] = t1r - t3i;
        outSamples[256 + 2 * j + 1] = t1i + t3r;
        if (j < 128) {
            outSamples[768 + 2 * j] = t0r - t2r;
            outSamples[768 + 2 * j + 1] = t0i - t2i;
        } else {
            outSamples[2 * (j - 128)] = t0r + t2r;
            outSamples[2 * (j - 128) + 1] = t0i + t2i;
        }
    }
}

inline void fusedSpectralPairScalar(
    float* re,
    float* im,
    std::size_t p,
    std::size_t q,
    float c,
    float s,
    float sw,
    float dw) {
    const float zpr = re[p];
    const float zpi = im[p];
    const float zqr = re[q];
    const float zqi = im[q];
    const float a2r = zpr + zqr;
    const float a2i = zpi - zqi;
    const float b2r = zpi + zqi;
    const float b2i = zqr - zpr;
    const float wb2r = c * b2r + s * b2i;
    const float wb2i = c * b2i - s * b2r;
    const float wa2r = c * a2r - s * a2i;
    const float wa2i = c * a2i + s * a2r;
    const float apr = sw * a2r + dw * wb2r;
    const float api = sw * a2i + dw * wb2i;
    const float bpr = sw * b2r + dw * wa2r;
    const float bpi = sw * b2i + dw * wa2i;
    re[p] = apr - bpi;
    im[p] = api + bpr;
    re[q] = apr + bpi;
    im[q] = bpr - api;
}

inline void fusedSpectralMultiplyScalar(float* re, float* im, const FilterSpectrum& spectrum, const FftTables& tables) {
    {
        const float z0r = re[0];
        const float z0i = im[0];
        const float y0 = spectrum.w0Scaled * (z0r + z0i);
        const float yNyq = spectrum.wNyqScaled * (z0r - z0i);
        re[0] = y0 + yNyq;
        im[0] = y0 - yNyq;
    }
    re[2] *= spectrum.wMidScaled;
    im[2] *= spectrum.wMidScaled;

    std::size_t idx = 0;
    auto processRange = [&](std::size_t loStart, std::size_t hiStart, std::size_t len) {
        for (std::size_t i = 0; i < len; ++i) {
            const std::size_t p = loStart + i;
            const std::size_t q = hiStart + (len - 1 - i);
            fusedSpectralPairScalar(re, im, p, q, tables.r2cCos[idx], tables.r2cSin[idx], spectrum.sumWeight[idx], spectrum.diffWeight[idx]);
            ++idx;
        }
    };
    for (std::size_t stride = 256; stride >= 4; stride >>= 2u) {
        processRange(stride, stride * 3, stride);
        processRange(stride * 2, stride * 2 + stride / 2, stride / 2);
    }
    fusedSpectralPairScalar(re, im, 1, 3, tables.r2cCos[idx], tables.r2cSin[idx], spectrum.sumWeight[idx], spectrum.diffWeight[idx]);
}

inline InputPackStatus packFilteredInputScalar(const float* raw, float fraction, float* re, float* im) {
    std::uint32_t nonFiniteMask = 0;
    float maxAbs = 0.0f;
    for (std::size_t i = 0; i < ConvolveInputSize + 1; ++i) {
        const float v = raw[i];
        const std::uint32_t bits = std::bit_cast<std::uint32_t>(v);
        nonFiniteMask |= static_cast<std::uint32_t>((bits & 0x7f800000u) == 0x7f800000u);
        const float a = std::fabs(v);
        if (a > maxAbs) maxAbs = a;
    }
    if (nonFiniteMask != 0) return InputPackStatus::Fallback;
    if (maxAbs == 0.0f) return InputPackStatus::AllZero;
    if (maxAbs < FftMinSafePeak || maxAbs > FftMaxSafePeak) return InputPackStatus::Fallback;
    if (fraction == 0.0f) {
        for (std::size_t m = 0; m < ConvolveInputSize / 2; ++m) {
            re[m] = raw[2 * m];
            im[m] = raw[2 * m + 1];
        }
    } else {
        for (std::size_t m = 0; m < ConvolveInputSize / 2; ++m) {
            const float a0 = raw[2 * m];
            const float b0 = raw[2 * m + 1];
            const float b1 = raw[2 * m + 2];
            re[m] = a0 + (b0 - a0) * fraction;
            im[m] = b0 + (b1 - b0) * fraction;
        }
    }
    std::memset(re + ConvolveInputSize / 2, 0, (FftComplexSize - ConvolveInputSize / 2) * sizeof(float));
    std::memset(im + ConvolveInputSize / 2, 0, (FftComplexSize - ConvolveInputSize / 2) * sizeof(float));
    return InputPackStatus::Ok;
}

inline bool steadyFiniteGains(const std::array<float, 4>& from, const std::array<float, 4>& to) {
    return from == to &&
        std::isfinite(from[0]) && std::isfinite(from[1]) &&
        std::isfinite(from[2]) && std::isfinite(from[3]);
}

inline void mixAmbisonicScalar(const float* samples, const std::array<float, 4>& from, const std::array<float, 4>& to, float* mix) {
    constexpr float InvFrame = 1.0f / static_cast<float>(FrameSamples);
    if (steadyFiniteGains(from, to)) {
        const float c0 = from[0] + (to[0] - from[0]);
        const float c1 = from[1] + (to[1] - from[1]);
        const float c2 = from[2] + (to[2] - from[2]);
        const float c3 = from[3] + (to[3] - from[3]);
        for (std::size_t n = 0; n < FrameSamples; ++n) {
            const float s = samples[n];
            mix[n] += c0 * s;
            mix[FrameSamples + n] += c1 * s;
            mix[FrameSamples * 2 + n] += c2 * s;
            mix[FrameSamples * 3 + n] += c3 * s;
        }
    } else {
        const float d0 = to[0] - from[0];
        const float d1 = to[1] - from[1];
        const float d2 = to[2] - from[2];
        const float d3 = to[3] - from[3];
        for (std::size_t n = 0; n < FrameSamples; ++n) {
            const float t = static_cast<float>(n) * InvFrame;
            const float s = samples[n];
            mix[n] += (from[0] + d0 * t) * s;
            mix[FrameSamples + n] += (from[1] + d1 * t) * s;
            mix[FrameSamples * 2 + n] += (from[2] + d2 * t) * s;
            mix[FrameSamples * 3 + n] += (from[3] + d3 * t) * s;
        }
    }
}

inline void lerpUnfilteredScalar(const float* raw, float fraction, float* samples) {
    for (std::size_t n = 0; n < FrameSamples; ++n) {
        const float a = raw[n];
        const float b = raw[n + 1];
        samples[n] = a + (b - a) * fraction;
    }
}

inline void convertS16ToF32Scalar(const std::int16_t* src, float* dst, std::size_t count) {
    for (std::size_t n = 0; n < count; ++n) {
        dst[n] = static_cast<float>(src[n]) / 32767.0f;
    }
}

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))

inline bool cpuSupportsAvx2() {
    static const bool supported = [] {
        __builtin_cpu_init();
        return __builtin_cpu_supports("avx2") != 0;
    }();
    return supported;
}

inline bool cpuSupportsAvx2Fma() {
    static const bool supported = [] {
        __builtin_cpu_init();
        return __builtin_cpu_supports("avx2") != 0 && __builtin_cpu_supports("fma") != 0;
    }();
    return supported;
}

[[gnu::target("avx2,fma")]] [[gnu::always_inline]] inline void transpose4x4PsInLane(
    __m256& r0, __m256& r1, __m256& r2, __m256& r3) {
    const __m256 t0 = _mm256_unpacklo_ps(r0, r1);
    const __m256 t1 = _mm256_unpackhi_ps(r0, r1);
    const __m256 t2 = _mm256_unpacklo_ps(r2, r3);
    const __m256 t3 = _mm256_unpackhi_ps(r2, r3);
    r0 = _mm256_shuffle_ps(t0, t2, _MM_SHUFFLE(1, 0, 1, 0));
    r1 = _mm256_shuffle_ps(t0, t2, _MM_SHUFFLE(3, 2, 3, 2));
    r2 = _mm256_shuffle_ps(t1, t3, _MM_SHUFFLE(1, 0, 1, 0));
    r3 = _mm256_shuffle_ps(t1, t3, _MM_SHUFFLE(3, 2, 3, 2));
}

template <std::size_t Q, bool ZeroQ3>
[[gnu::target("avx2,fma")]] [[gnu::always_inline]] inline void forwardStageAvx2Fma(
    float* re, float* im, const StageTwiddles<Q>& tw) {
    constexpr std::size_t step = 4 * Q;
    for (std::size_t base = 0; base < FftComplexSize; base += step) {
        float* r0p = re + base;
        float* i0p = im + base;
        float* r1p = r0p + Q;
        float* i1p = i0p + Q;
        float* r2p = r1p + Q;
        float* i2p = i1p + Q;
        float* r3p = r2p + Q;
        float* i3p = i2p + Q;
        for (std::size_t j = 0; j < Q; j += 8) {
            const __m256 ar = _mm256_load_ps(r0p + j);
            const __m256 ai = _mm256_load_ps(i0p + j);
            const __m256 br = _mm256_load_ps(r1p + j);
            const __m256 bi = _mm256_load_ps(i1p + j);
            const __m256 cr = _mm256_load_ps(r2p + j);
            const __m256 ci = _mm256_load_ps(i2p + j);
            const __m256 t0r = _mm256_add_ps(ar, cr);
            const __m256 t0i = _mm256_add_ps(ai, ci);
            const __m256 t1r = _mm256_sub_ps(ar, cr);
            const __m256 t1i = _mm256_sub_ps(ai, ci);
            __m256 t2r = br;
            __m256 t2i = bi;
            __m256 t3r = br;
            __m256 t3i = bi;
            if constexpr (!ZeroQ3) {
                const __m256 dr = _mm256_load_ps(r3p + j);
                const __m256 di = _mm256_load_ps(i3p + j);
                t2r = _mm256_add_ps(br, dr);
                t2i = _mm256_add_ps(bi, di);
                t3r = _mm256_sub_ps(br, dr);
                t3i = _mm256_sub_ps(bi, di);
            }
            _mm256_store_ps(r0p + j, _mm256_add_ps(t0r, t2r));
            _mm256_store_ps(i0p + j, _mm256_add_ps(t0i, t2i));

            const __m256 u1r = _mm256_add_ps(t1r, t3i);
            const __m256 u1i = _mm256_sub_ps(t1i, t3r);
            const __m256 w1r = _mm256_load_ps(tw.w1Re.data() + j);
            const __m256 w1i = _mm256_load_ps(tw.w1Im.data() + j);
            _mm256_store_ps(r1p + j, _mm256_fmadd_ps(u1r, w1r, _mm256_mul_ps(u1i, w1i)));
            _mm256_store_ps(i1p + j, _mm256_fmsub_ps(u1i, w1r, _mm256_mul_ps(u1r, w1i)));

            const __m256 u2r = _mm256_sub_ps(t0r, t2r);
            const __m256 u2i = _mm256_sub_ps(t0i, t2i);
            const __m256 w2r = _mm256_load_ps(tw.w2Re.data() + j);
            const __m256 w2i = _mm256_load_ps(tw.w2Im.data() + j);
            _mm256_store_ps(r2p + j, _mm256_fmadd_ps(u2r, w2r, _mm256_mul_ps(u2i, w2i)));
            _mm256_store_ps(i2p + j, _mm256_fmsub_ps(u2i, w2r, _mm256_mul_ps(u2r, w2i)));

            const __m256 u3r = _mm256_sub_ps(t1r, t3i);
            const __m256 u3i = _mm256_add_ps(t1i, t3r);
            const __m256 w3r = _mm256_load_ps(tw.w3Re.data() + j);
            const __m256 w3i = _mm256_load_ps(tw.w3Im.data() + j);
            _mm256_store_ps(r3p + j, _mm256_fmadd_ps(u3r, w3r, _mm256_mul_ps(u3i, w3i)));
            _mm256_store_ps(i3p + j, _mm256_fmsub_ps(u3i, w3r, _mm256_mul_ps(u3r, w3i)));
        }
    }
}

[[gnu::target("avx2,fma")]] [[gnu::always_inline]] inline __m256 loadPair128(const float* lo, const float* hi) {
    return _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_load_ps(lo)), _mm_load_ps(hi), 1);
}

[[gnu::target("avx2,fma")]] [[gnu::always_inline]] inline void storePair128(float* lo, float* hi, __m256 v) {
    _mm_store_ps(lo, _mm256_castps256_ps128(v));
    _mm_store_ps(hi, _mm256_extractf128_ps(v, 1));
}

[[gnu::target("avx2,fma")]] [[gnu::always_inline]] inline void forwardStage4Avx2Fma(
    float* re, float* im, const StageTwiddles<8>& tw) {
    for (std::size_t b = 0; b < FftComplexSize; b += 32) {
        const __m256 ar = loadPair128(re + b, re + b + 16);
        const __m256 br = loadPair128(re + b + 4, re + b + 20);
        const __m256 cr = loadPair128(re + b + 8, re + b + 24);
        const __m256 dr = loadPair128(re + b + 12, re + b + 28);

        const __m256 ai = loadPair128(im + b, im + b + 16);
        const __m256 bi = loadPair128(im + b + 4, im + b + 20);
        const __m256 ci = loadPair128(im + b + 8, im + b + 24);
        const __m256 di = loadPair128(im + b + 12, im + b + 28);

        const __m256 t0r = _mm256_add_ps(ar, cr);
        const __m256 t0i = _mm256_add_ps(ai, ci);
        const __m256 t1r = _mm256_sub_ps(ar, cr);
        const __m256 t1i = _mm256_sub_ps(ai, ci);
        const __m256 t2r = _mm256_add_ps(br, dr);
        const __m256 t2i = _mm256_add_ps(bi, di);
        const __m256 t3r = _mm256_sub_ps(br, dr);
        const __m256 t3i = _mm256_sub_ps(bi, di);

        storePair128(re + b, re + b + 16, _mm256_add_ps(t0r, t2r));
        storePair128(im + b, im + b + 16, _mm256_add_ps(t0i, t2i));

        const __m256 u1r = _mm256_add_ps(t1r, t3i);
        const __m256 u1i = _mm256_sub_ps(t1i, t3r);
        const __m256 w1r = _mm256_load_ps(tw.w1Re.data());
        const __m256 w1i = _mm256_load_ps(tw.w1Im.data());
        storePair128(re + b + 4, re + b + 20, _mm256_fmadd_ps(u1r, w1r, _mm256_mul_ps(u1i, w1i)));
        storePair128(im + b + 4, im + b + 20, _mm256_fmsub_ps(u1i, w1r, _mm256_mul_ps(u1r, w1i)));

        const __m256 u2r = _mm256_sub_ps(t0r, t2r);
        const __m256 u2i = _mm256_sub_ps(t0i, t2i);
        const __m256 w2r = _mm256_load_ps(tw.w2Re.data());
        const __m256 w2i = _mm256_load_ps(tw.w2Im.data());
        storePair128(re + b + 8, re + b + 24, _mm256_fmadd_ps(u2r, w2r, _mm256_mul_ps(u2i, w2i)));
        storePair128(im + b + 8, im + b + 24, _mm256_fmsub_ps(u2i, w2r, _mm256_mul_ps(u2r, w2i)));

        const __m256 u3r = _mm256_sub_ps(t1r, t3i);
        const __m256 u3i = _mm256_add_ps(t1i, t3r);
        const __m256 w3r = _mm256_load_ps(tw.w3Re.data());
        const __m256 w3i = _mm256_load_ps(tw.w3Im.data());
        storePair128(re + b + 12, re + b + 28, _mm256_fmadd_ps(u3r, w3r, _mm256_mul_ps(u3i, w3i)));
        storePair128(im + b + 12, im + b + 28, _mm256_fmsub_ps(u3i, w3r, _mm256_mul_ps(u3r, w3i)));
    }
}

template <bool Inverse>
[[gnu::target("avx2,fma")]] [[gnu::always_inline]] inline void stage1ButterflyAvx2Fma(float* re, float* im) {
    for (std::size_t b = 0; b < FftComplexSize; b += 32) {
        __m256 ar = _mm256_load_ps(re + b);
        __m256 br = _mm256_load_ps(re + b + 8);
        __m256 cr = _mm256_load_ps(re + b + 16);
        __m256 dr = _mm256_load_ps(re + b + 24);
        transpose4x4PsInLane(ar, br, cr, dr);

        __m256 ai = _mm256_load_ps(im + b);
        __m256 bi = _mm256_load_ps(im + b + 8);
        __m256 ci = _mm256_load_ps(im + b + 16);
        __m256 di = _mm256_load_ps(im + b + 24);
        transpose4x4PsInLane(ai, bi, ci, di);

        const __m256 t0r = _mm256_add_ps(ar, cr);
        const __m256 t0i = _mm256_add_ps(ai, ci);
        const __m256 t1r = _mm256_sub_ps(ar, cr);
        const __m256 t1i = _mm256_sub_ps(ai, ci);
        const __m256 t2r = _mm256_add_ps(br, dr);
        const __m256 t2i = _mm256_add_ps(bi, di);
        const __m256 t3r = _mm256_sub_ps(br, dr);
        const __m256 t3i = _mm256_sub_ps(bi, di);

        __m256 y0r = _mm256_add_ps(t0r, t2r);
        __m256 y2r = _mm256_sub_ps(t0r, t2r);
        __m256 y1r;
        __m256 y3r;
        if constexpr (Inverse) {
            y1r = _mm256_sub_ps(t1r, t3i);
            y3r = _mm256_add_ps(t1r, t3i);
        } else {
            y1r = _mm256_add_ps(t1r, t3i);
            y3r = _mm256_sub_ps(t1r, t3i);
        }
        transpose4x4PsInLane(y0r, y1r, y2r, y3r);
        _mm256_store_ps(re + b, y0r);
        _mm256_store_ps(re + b + 8, y1r);
        _mm256_store_ps(re + b + 16, y2r);
        _mm256_store_ps(re + b + 24, y3r);

        __m256 y0i = _mm256_add_ps(t0i, t2i);
        __m256 y2i = _mm256_sub_ps(t0i, t2i);
        __m256 y1i;
        __m256 y3i;
        if constexpr (Inverse) {
            y1i = _mm256_add_ps(t1i, t3r);
            y3i = _mm256_sub_ps(t1i, t3r);
        } else {
            y1i = _mm256_sub_ps(t1i, t3r);
            y3i = _mm256_add_ps(t1i, t3r);
        }
        transpose4x4PsInLane(y0i, y1i, y2i, y3i);
        _mm256_store_ps(im + b, y0i);
        _mm256_store_ps(im + b + 8, y1i);
        _mm256_store_ps(im + b + 16, y2i);
        _mm256_store_ps(im + b + 24, y3i);
    }
}

[[gnu::target("avx2,fma")]] [[gnu::always_inline]] inline void inverseStage4Avx2Fma(
    float* re, float* im, const StageTwiddles<8>& tw) {
    for (std::size_t b = 0; b < FftComplexSize; b += 32) {
        const __m256 ar = loadPair128(re + b, re + b + 16);
        const __m256 b0r = loadPair128(re + b + 4, re + b + 20);
        const __m256 c0r = loadPair128(re + b + 8, re + b + 24);
        const __m256 d0r = loadPair128(re + b + 12, re + b + 28);

        const __m256 ai = loadPair128(im + b, im + b + 16);
        const __m256 b0i = loadPair128(im + b + 4, im + b + 20);
        const __m256 c0i = loadPair128(im + b + 8, im + b + 24);
        const __m256 d0i = loadPair128(im + b + 12, im + b + 28);

        const __m256 w1r = _mm256_load_ps(tw.w1Re.data());
        const __m256 w1i = _mm256_load_ps(tw.w1Im.data());
        const __m256 br = _mm256_fmsub_ps(b0r, w1r, _mm256_mul_ps(b0i, w1i));
        const __m256 bi = _mm256_fmadd_ps(b0i, w1r, _mm256_mul_ps(b0r, w1i));

        const __m256 w2r = _mm256_load_ps(tw.w2Re.data());
        const __m256 w2i = _mm256_load_ps(tw.w2Im.data());
        const __m256 cr = _mm256_fmsub_ps(c0r, w2r, _mm256_mul_ps(c0i, w2i));
        const __m256 ci = _mm256_fmadd_ps(c0i, w2r, _mm256_mul_ps(c0r, w2i));

        const __m256 w3r = _mm256_load_ps(tw.w3Re.data());
        const __m256 w3i = _mm256_load_ps(tw.w3Im.data());
        const __m256 dr = _mm256_fmsub_ps(d0r, w3r, _mm256_mul_ps(d0i, w3i));
        const __m256 di = _mm256_fmadd_ps(d0i, w3r, _mm256_mul_ps(d0r, w3i));

        const __m256 t0r = _mm256_add_ps(ar, cr);
        const __m256 t0i = _mm256_add_ps(ai, ci);
        const __m256 t1r = _mm256_sub_ps(ar, cr);
        const __m256 t1i = _mm256_sub_ps(ai, ci);
        const __m256 t2r = _mm256_add_ps(br, dr);
        const __m256 t2i = _mm256_add_ps(bi, di);
        const __m256 t3r = _mm256_sub_ps(br, dr);
        const __m256 t3i = _mm256_sub_ps(bi, di);

        storePair128(re + b, re + b + 16, _mm256_add_ps(t0r, t2r));
        storePair128(im + b, im + b + 16, _mm256_add_ps(t0i, t2i));
        storePair128(re + b + 4, re + b + 20, _mm256_sub_ps(t1r, t3i));
        storePair128(im + b + 4, im + b + 20, _mm256_add_ps(t1i, t3r));
        storePair128(re + b + 8, re + b + 24, _mm256_sub_ps(t0r, t2r));
        storePair128(im + b + 8, im + b + 24, _mm256_sub_ps(t0i, t2i));
        storePair128(re + b + 12, re + b + 28, _mm256_add_ps(t1r, t3i));
        storePair128(im + b + 12, im + b + 28, _mm256_sub_ps(t1i, t3r));
    }
}

template <std::size_t Q>
[[gnu::target("avx2,fma")]] [[gnu::always_inline]] inline void inverseStageAvx2Fma(
    float* re, float* im, const StageTwiddles<Q>& tw) {
    constexpr std::size_t step = 4 * Q;
    for (std::size_t base = 0; base < FftComplexSize; base += step) {
        float* r0p = re + base;
        float* i0p = im + base;
        float* r1p = r0p + Q;
        float* i1p = i0p + Q;
        float* r2p = r1p + Q;
        float* i2p = i1p + Q;
        float* r3p = r2p + Q;
        float* i3p = i2p + Q;
        for (std::size_t j = 0; j < Q; j += 8) {
            const __m256 ar = _mm256_load_ps(r0p + j);
            const __m256 ai = _mm256_load_ps(i0p + j);

            const __m256 b0r = _mm256_load_ps(r1p + j);
            const __m256 b0i = _mm256_load_ps(i1p + j);
            const __m256 w1r = _mm256_load_ps(tw.w1Re.data() + j);
            const __m256 w1i = _mm256_load_ps(tw.w1Im.data() + j);
            const __m256 br = _mm256_fmsub_ps(b0r, w1r, _mm256_mul_ps(b0i, w1i));
            const __m256 bi = _mm256_fmadd_ps(b0i, w1r, _mm256_mul_ps(b0r, w1i));

            const __m256 c0r = _mm256_load_ps(r2p + j);
            const __m256 c0i = _mm256_load_ps(i2p + j);
            const __m256 w2r = _mm256_load_ps(tw.w2Re.data() + j);
            const __m256 w2i = _mm256_load_ps(tw.w2Im.data() + j);
            const __m256 cr = _mm256_fmsub_ps(c0r, w2r, _mm256_mul_ps(c0i, w2i));
            const __m256 ci = _mm256_fmadd_ps(c0i, w2r, _mm256_mul_ps(c0r, w2i));

            const __m256 d0r = _mm256_load_ps(r3p + j);
            const __m256 d0i = _mm256_load_ps(i3p + j);
            const __m256 w3r = _mm256_load_ps(tw.w3Re.data() + j);
            const __m256 w3i = _mm256_load_ps(tw.w3Im.data() + j);
            const __m256 dr = _mm256_fmsub_ps(d0r, w3r, _mm256_mul_ps(d0i, w3i));
            const __m256 di = _mm256_fmadd_ps(d0i, w3r, _mm256_mul_ps(d0r, w3i));

            const __m256 t0r = _mm256_add_ps(ar, cr);
            const __m256 t0i = _mm256_add_ps(ai, ci);
            const __m256 t1r = _mm256_sub_ps(ar, cr);
            const __m256 t1i = _mm256_sub_ps(ai, ci);
            const __m256 t2r = _mm256_add_ps(br, dr);
            const __m256 t2i = _mm256_add_ps(bi, di);
            const __m256 t3r = _mm256_sub_ps(br, dr);
            const __m256 t3i = _mm256_sub_ps(bi, di);

            _mm256_store_ps(r0p + j, _mm256_add_ps(t0r, t2r));
            _mm256_store_ps(i0p + j, _mm256_add_ps(t0i, t2i));
            _mm256_store_ps(r1p + j, _mm256_sub_ps(t1r, t3i));
            _mm256_store_ps(i1p + j, _mm256_add_ps(t1i, t3r));
            _mm256_store_ps(r2p + j, _mm256_sub_ps(t0r, t2r));
            _mm256_store_ps(i2p + j, _mm256_sub_ps(t0i, t2i));
            _mm256_store_ps(r3p + j, _mm256_add_ps(t1r, t3i));
            _mm256_store_ps(i3p + j, _mm256_sub_ps(t1i, t3r));
        }
    }
}

[[gnu::target("avx2,fma")]] [[gnu::always_inline]] inline void storeInterleavedPs(float* dst, __m256 vr, __m256 vi) {
    const __m256 lo = _mm256_unpacklo_ps(vr, vi);
    const __m256 hi = _mm256_unpackhi_ps(vr, vi);
    _mm256_store_ps(dst, _mm256_permute2f128_ps(lo, hi, 0x20));
    _mm256_store_ps(dst + 8, _mm256_permute2f128_ps(lo, hi, 0x31));
}

[[gnu::target("avx2,fma")]] [[gnu::always_inline]] inline void inverseLastStageExtractAvx2Fma(
    const float* re, const float* im, const StageTwiddles<256>& tw, float* outSamples) {
    for (std::size_t j = 0; j < 256; j += 8) {
        const __m256 ar = _mm256_load_ps(re + j);
        const __m256 ai = _mm256_load_ps(im + j);

        const __m256 b0r = _mm256_load_ps(re + 256 + j);
        const __m256 b0i = _mm256_load_ps(im + 256 + j);
        const __m256 w1r = _mm256_load_ps(tw.w1Re.data() + j);
        const __m256 w1i = _mm256_load_ps(tw.w1Im.data() + j);
        const __m256 br = _mm256_fmsub_ps(b0r, w1r, _mm256_mul_ps(b0i, w1i));
        const __m256 bi = _mm256_fmadd_ps(b0i, w1r, _mm256_mul_ps(b0r, w1i));

        const __m256 c0r = _mm256_load_ps(re + 512 + j);
        const __m256 c0i = _mm256_load_ps(im + 512 + j);
        const __m256 w2r = _mm256_load_ps(tw.w2Re.data() + j);
        const __m256 w2i = _mm256_load_ps(tw.w2Im.data() + j);
        const __m256 cr = _mm256_fmsub_ps(c0r, w2r, _mm256_mul_ps(c0i, w2i));
        const __m256 ci = _mm256_fmadd_ps(c0i, w2r, _mm256_mul_ps(c0r, w2i));

        const __m256 d0r = _mm256_load_ps(re + 768 + j);
        const __m256 d0i = _mm256_load_ps(im + 768 + j);
        const __m256 w3r = _mm256_load_ps(tw.w3Re.data() + j);
        const __m256 w3i = _mm256_load_ps(tw.w3Im.data() + j);
        const __m256 dr = _mm256_fmsub_ps(d0r, w3r, _mm256_mul_ps(d0i, w3i));
        const __m256 di = _mm256_fmadd_ps(d0i, w3r, _mm256_mul_ps(d0r, w3i));

        const __m256 t0r = _mm256_add_ps(ar, cr);
        const __m256 t0i = _mm256_add_ps(ai, ci);
        const __m256 t1r = _mm256_sub_ps(ar, cr);
        const __m256 t1i = _mm256_sub_ps(ai, ci);
        const __m256 t2r = _mm256_add_ps(br, dr);
        const __m256 t2i = _mm256_add_ps(bi, di);
        const __m256 t3r = _mm256_sub_ps(br, dr);
        const __m256 t3i = _mm256_sub_ps(bi, di);

        storeInterleavedPs(outSamples + 256 + 2 * j, _mm256_sub_ps(t1r, t3i), _mm256_add_ps(t1i, t3r));
        if (j < 128) {
            storeInterleavedPs(outSamples + 768 + 2 * j, _mm256_sub_ps(t0r, t2r), _mm256_sub_ps(t0i, t2i));
        } else {
            storeInterleavedPs(outSamples + 2 * (j - 128), _mm256_add_ps(t0r, t2r), _mm256_add_ps(t0i, t2i));
        }
    }
}

[[gnu::target("avx2,fma")]] [[gnu::always_inline]] inline void fusedSpectralRangeAvx2Fma(
    float* re,
    float* im,
    std::size_t loStart,
    std::size_t hiStart,
    std::size_t len,
    std::size_t& idx,
    const FilterSpectrum& spectrum,
    const FftTables& tables) {
    const __m256i revPerm = _mm256_setr_epi32(7, 6, 5, 4, 3, 2, 1, 0);
    for (std::size_t i = 0; i < len; i += 8) {
        const std::size_t p = loStart + i;
        const std::size_t q = hiStart + (len - 8 - i);
        const __m256 zpr = _mm256_load_ps(re + p);
        const __m256 zpi = _mm256_load_ps(im + p);
        const __m256 zqr = _mm256_permutevar8x32_ps(_mm256_load_ps(re + q), revPerm);
        const __m256 zqi = _mm256_permutevar8x32_ps(_mm256_load_ps(im + q), revPerm);

        const __m256 a2r = _mm256_add_ps(zpr, zqr);
        const __m256 a2i = _mm256_sub_ps(zpi, zqi);
        const __m256 b2r = _mm256_add_ps(zpi, zqi);
        const __m256 b2i = _mm256_sub_ps(zqr, zpr);

        const __m256 c = _mm256_load_ps(tables.r2cCos.data() + idx);
        const __m256 s = _mm256_load_ps(tables.r2cSin.data() + idx);
        const __m256 sw = _mm256_load_ps(spectrum.sumWeight.data() + idx);
        const __m256 dw = _mm256_load_ps(spectrum.diffWeight.data() + idx);
        idx += 8;

        const __m256 wb2r = _mm256_fmadd_ps(c, b2r, _mm256_mul_ps(s, b2i));
        const __m256 wb2i = _mm256_fmsub_ps(c, b2i, _mm256_mul_ps(s, b2r));
        const __m256 wa2r = _mm256_fmsub_ps(c, a2r, _mm256_mul_ps(s, a2i));
        const __m256 wa2i = _mm256_fmadd_ps(c, a2i, _mm256_mul_ps(s, a2r));

        const __m256 apr = _mm256_fmadd_ps(dw, wb2r, _mm256_mul_ps(sw, a2r));
        const __m256 api = _mm256_fmadd_ps(dw, wb2i, _mm256_mul_ps(sw, a2i));
        const __m256 bpr = _mm256_fmadd_ps(dw, wa2r, _mm256_mul_ps(sw, b2r));
        const __m256 bpi = _mm256_fmadd_ps(dw, wa2i, _mm256_mul_ps(sw, b2i));

        _mm256_store_ps(re + p, _mm256_sub_ps(apr, bpi));
        _mm256_store_ps(im + p, _mm256_add_ps(api, bpr));
        _mm256_store_ps(re + q, _mm256_permutevar8x32_ps(_mm256_add_ps(apr, bpi), revPerm));
        _mm256_store_ps(im + q, _mm256_permutevar8x32_ps(_mm256_sub_ps(bpr, api), revPerm));
    }
}

[[gnu::target("avx2,fma")]] [[gnu::always_inline]] inline void fusedSpectralMultiplyAvx2Fma(
    float* re, float* im, const FilterSpectrum& spectrum, const FftTables& tables) {
    {
        const float z0r = re[0];
        const float z0i = im[0];
        const float y0 = spectrum.w0Scaled * (z0r + z0i);
        const float yNyq = spectrum.wNyqScaled * (z0r - z0i);
        re[0] = y0 + yNyq;
        im[0] = y0 - yNyq;
    }
    re[2] *= spectrum.wMidScaled;
    im[2] *= spectrum.wMidScaled;

    std::size_t idx = 0;
    for (std::size_t stride = 256; stride >= 16; stride >>= 2u) {
        fusedSpectralRangeAvx2Fma(re, im, stride, stride * 3, stride, idx, spectrum, tables);
        fusedSpectralRangeAvx2Fma(re, im, stride * 2, stride * 2 + stride / 2, stride / 2, idx, spectrum, tables);
    }
    {
        const __m128 zpr = _mm_load_ps(re + 4);
        const __m128 zpi = _mm_load_ps(im + 4);
        const __m128 zqr = _mm_shuffle_ps(_mm_load_ps(re + 12), _mm_load_ps(re + 12), _MM_SHUFFLE(0, 1, 2, 3));
        const __m128 zqi = _mm_shuffle_ps(_mm_load_ps(im + 12), _mm_load_ps(im + 12), _MM_SHUFFLE(0, 1, 2, 3));
        const __m128 a2r = _mm_add_ps(zpr, zqr);
        const __m128 a2i = _mm_sub_ps(zpi, zqi);
        const __m128 b2r = _mm_add_ps(zpi, zqi);
        const __m128 b2i = _mm_sub_ps(zqr, zpr);
        const __m128 c = _mm_load_ps(tables.r2cCos.data() + idx);
        const __m128 s = _mm_load_ps(tables.r2cSin.data() + idx);
        const __m128 sw = _mm_load_ps(spectrum.sumWeight.data() + idx);
        const __m128 dw = _mm_load_ps(spectrum.diffWeight.data() + idx);
        idx += 4;
        const __m128 wb2r = _mm_fmadd_ps(c, b2r, _mm_mul_ps(s, b2i));
        const __m128 wb2i = _mm_fmsub_ps(c, b2i, _mm_mul_ps(s, b2r));
        const __m128 wa2r = _mm_fmsub_ps(c, a2r, _mm_mul_ps(s, a2i));
        const __m128 wa2i = _mm_fmadd_ps(c, a2i, _mm_mul_ps(s, a2r));
        const __m128 apr = _mm_fmadd_ps(dw, wb2r, _mm_mul_ps(sw, a2r));
        const __m128 api = _mm_fmadd_ps(dw, wb2i, _mm_mul_ps(sw, a2i));
        const __m128 bpr = _mm_fmadd_ps(dw, wa2r, _mm_mul_ps(sw, b2r));
        const __m128 bpi = _mm_fmadd_ps(dw, wa2i, _mm_mul_ps(sw, b2i));
        _mm_store_ps(re + 4, _mm_sub_ps(apr, bpi));
        _mm_store_ps(im + 4, _mm_add_ps(api, bpr));
        const __m128 uqr = _mm_add_ps(apr, bpi);
        const __m128 uqi = _mm_sub_ps(bpr, api);
        _mm_store_ps(re + 12, _mm_shuffle_ps(uqr, uqr, _MM_SHUFFLE(0, 1, 2, 3)));
        _mm_store_ps(im + 12, _mm_shuffle_ps(uqi, uqi, _MM_SHUFFLE(0, 1, 2, 3)));
    }
    fusedSpectralPairScalar(re, im, 8, 11, tables.r2cCos[idx], tables.r2cSin[idx], spectrum.sumWeight[idx], spectrum.diffWeight[idx]);
    ++idx;
    fusedSpectralPairScalar(re, im, 9, 10, tables.r2cCos[idx], tables.r2cSin[idx], spectrum.sumWeight[idx], spectrum.diffWeight[idx]);
    ++idx;
    fusedSpectralPairScalar(re, im, 1, 3, tables.r2cCos[idx], tables.r2cSin[idx], spectrum.sumWeight[idx], spectrum.diffWeight[idx]);
}

[[gnu::target("avx2")]] inline InputPackStatus packFilteredInputAvx2(const float* raw, float fraction, float* re, float* im) {
    const __m256i expMask = _mm256_set1_epi32(0x7f800000);
    const __m256 absMask = _mm256_castsi256_ps(_mm256_set1_epi32(0x7fffffff));
    __m256i nonFiniteAcc = _mm256_setzero_si256();
    __m256 maxAbsVec = _mm256_setzero_ps();
    if (fraction == 0.0f) {
        for (std::size_t m = 0; m < ConvolveInputSize; m += 16) {
            const __m256 v0 = _mm256_load_ps(raw + m);
            const __m256 v1 = _mm256_load_ps(raw + m + 8);
            const __m256i eq0 = _mm256_cmpeq_epi32(_mm256_and_si256(_mm256_castps_si256(v0), expMask), expMask);
            const __m256i eq1 = _mm256_cmpeq_epi32(_mm256_and_si256(_mm256_castps_si256(v1), expMask), expMask);
            nonFiniteAcc = _mm256_or_si256(nonFiniteAcc, _mm256_or_si256(eq0, eq1));
            maxAbsVec = _mm256_max_ps(maxAbsVec, _mm256_max_ps(_mm256_and_ps(v0, absMask), _mm256_and_ps(v1, absMask)));
            const __m256 ev = _mm256_shuffle_ps(v0, v1, _MM_SHUFFLE(2, 0, 2, 0));
            const __m256 od = _mm256_shuffle_ps(v0, v1, _MM_SHUFFLE(3, 1, 3, 1));
            _mm256_store_ps(re + m / 2, _mm256_castpd_ps(_mm256_permute4x64_pd(_mm256_castps_pd(ev), 0xd8)));
            _mm256_store_ps(im + m / 2, _mm256_castpd_ps(_mm256_permute4x64_pd(_mm256_castps_pd(od), 0xd8)));
        }
    } else {
        const __m256 vf = _mm256_set1_ps(fraction);
        for (std::size_t m = 0; m < ConvolveInputSize; m += 16) {
            const __m256 a0 = _mm256_load_ps(raw + m);
            const __m256 b0 = _mm256_loadu_ps(raw + m + 1);
            const __m256 a1 = _mm256_load_ps(raw + m + 8);
            const __m256 b1 = _mm256_loadu_ps(raw + m + 9);
            const __m256i eq0 = _mm256_cmpeq_epi32(_mm256_and_si256(_mm256_castps_si256(a0), expMask), expMask);
            const __m256i eq1 = _mm256_cmpeq_epi32(_mm256_and_si256(_mm256_castps_si256(a1), expMask), expMask);
            nonFiniteAcc = _mm256_or_si256(nonFiniteAcc, _mm256_or_si256(eq0, eq1));
            maxAbsVec = _mm256_max_ps(maxAbsVec, _mm256_max_ps(_mm256_and_ps(a0, absMask), _mm256_and_ps(a1, absMask)));
            const __m256 y0 = _mm256_add_ps(a0, _mm256_mul_ps(_mm256_sub_ps(b0, a0), vf));
            const __m256 y1 = _mm256_add_ps(a1, _mm256_mul_ps(_mm256_sub_ps(b1, a1), vf));
            const __m256 ev = _mm256_shuffle_ps(y0, y1, _MM_SHUFFLE(2, 0, 2, 0));
            const __m256 od = _mm256_shuffle_ps(y0, y1, _MM_SHUFFLE(3, 1, 3, 1));
            _mm256_store_ps(re + m / 2, _mm256_castpd_ps(_mm256_permute4x64_pd(_mm256_castps_pd(ev), 0xd8)));
            _mm256_store_ps(im + m / 2, _mm256_castpd_ps(_mm256_permute4x64_pd(_mm256_castps_pd(od), 0xd8)));
        }
    }
    const float tailVal = raw[ConvolveInputSize];
    const std::uint32_t tailBits = std::bit_cast<std::uint32_t>(tailVal);
    if (_mm256_movemask_epi8(nonFiniteAcc) != 0 || (tailBits & 0x7f800000u) == 0x7f800000u) {
        return InputPackStatus::Fallback;
    }
    const __m128 hi = _mm256_extractf128_ps(maxAbsVec, 1);
    const __m128 lo = _mm256_castps256_ps128(maxAbsVec);
    __m128 m4 = _mm_max_ps(lo, hi);
    m4 = _mm_max_ps(m4, _mm_movehl_ps(m4, m4));
    m4 = _mm_max_ss(m4, _mm_shuffle_ps(m4, m4, 1));
    const float maxAbs = std::max(_mm_cvtss_f32(m4), std::fabs(tailVal));
    if (maxAbs == 0.0f) return InputPackStatus::AllZero;
    if (maxAbs < FftMinSafePeak || maxAbs > FftMaxSafePeak) return InputPackStatus::Fallback;
    const __m256 zero = _mm256_setzero_ps();
    for (std::size_t m = ConvolveInputSize / 2; m < FftComplexSize; m += 8) {
        _mm256_store_ps(re + m, zero);
        _mm256_store_ps(im + m, zero);
    }
    return InputPackStatus::Ok;
}

[[gnu::target("avx2,fma")]] inline void executeFilteredFftAvx2Fma(
    float* re, float* im, const FilterSpectrum& spectrum, float* outSamples) {
    const auto& tables = fftTables();
    forwardStageAvx2Fma<256, true>(re, im, tables.stage256);
    forwardStageAvx2Fma<64, false>(re, im, tables.stage64);
    forwardStageAvx2Fma<16, false>(re, im, tables.stage16);
    forwardStage4Avx2Fma(re, im, tables.stage4Dup);
    stage1ButterflyAvx2Fma<false>(re, im);
    fusedSpectralMultiplyAvx2Fma(re, im, spectrum, tables);
    stage1ButterflyAvx2Fma<true>(re, im);
    inverseStage4Avx2Fma(re, im, tables.stage4Dup);
    inverseStageAvx2Fma<16>(re, im, tables.stage16);
    inverseStageAvx2Fma<64>(re, im, tables.stage64);
    inverseLastStageExtractAvx2Fma(re, im, tables.stage256, outSamples);
}

[[gnu::target("avx2")]] inline void lerpUnfilteredAvx2(const float* raw, float fraction, float* samples) {
    const __m256 vf = _mm256_set1_ps(fraction);
    for (std::size_t n = 0; n < FrameSamples; n += 8) {
        const __m256 va = _mm256_load_ps(raw + n);
        const __m256 vb = _mm256_loadu_ps(raw + n + 1);
        _mm256_store_ps(samples + n, _mm256_add_ps(va, _mm256_mul_ps(_mm256_sub_ps(vb, va), vf)));
    }
}

[[gnu::target("avx2")]] inline void mixAmbisonicAvx2(
    const float* samples, const std::array<float, 4>& from, const std::array<float, 4>& to, float* mix) {
    float* m0 = mix;
    float* m1 = mix + FrameSamples;
    float* m2 = mix + FrameSamples * 2;
    float* m3 = mix + FrameSamples * 3;
    if (steadyFiniteGains(from, to)) {
        const __m256 c0 = _mm256_set1_ps(from[0] + (to[0] - from[0]));
        const __m256 c1 = _mm256_set1_ps(from[1] + (to[1] - from[1]));
        const __m256 c2 = _mm256_set1_ps(from[2] + (to[2] - from[2]));
        const __m256 c3 = _mm256_set1_ps(from[3] + (to[3] - from[3]));
        for (std::size_t n = 0; n < FrameSamples; n += 8) {
            const __m256 s = _mm256_load_ps(samples + n);
            _mm256_store_ps(m0 + n, _mm256_add_ps(_mm256_load_ps(m0 + n), _mm256_mul_ps(c0, s)));
            _mm256_store_ps(m1 + n, _mm256_add_ps(_mm256_load_ps(m1 + n), _mm256_mul_ps(c1, s)));
            _mm256_store_ps(m2 + n, _mm256_add_ps(_mm256_load_ps(m2 + n), _mm256_mul_ps(c2, s)));
            _mm256_store_ps(m3 + n, _mm256_add_ps(_mm256_load_ps(m3 + n), _mm256_mul_ps(c3, s)));
        }
        return;
    }
    constexpr float InvFrame = 1.0f / static_cast<float>(FrameSamples);
    const __m256 f0 = _mm256_set1_ps(from[0]);
    const __m256 f1 = _mm256_set1_ps(from[1]);
    const __m256 f2 = _mm256_set1_ps(from[2]);
    const __m256 f3 = _mm256_set1_ps(from[3]);
    const __m256 d0 = _mm256_set1_ps(to[0] - from[0]);
    const __m256 d1 = _mm256_set1_ps(to[1] - from[1]);
    const __m256 d2 = _mm256_set1_ps(to[2] - from[2]);
    const __m256 d3 = _mm256_set1_ps(to[3] - from[3]);
    const __m256 inv = _mm256_set1_ps(InvFrame);
    const __m256 step = _mm256_set1_ps(8.0f);
    __m256 idx = _mm256_setr_ps(0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f);
    for (std::size_t n = 0; n < FrameSamples; n += 8) {
        const __m256 t = _mm256_mul_ps(idx, inv);
        idx = _mm256_add_ps(idx, step);
        const __m256 s = _mm256_load_ps(samples + n);
        const __m256 c0 = _mm256_add_ps(f0, _mm256_mul_ps(d0, t));
        const __m256 c1 = _mm256_add_ps(f1, _mm256_mul_ps(d1, t));
        const __m256 c2 = _mm256_add_ps(f2, _mm256_mul_ps(d2, t));
        const __m256 c3 = _mm256_add_ps(f3, _mm256_mul_ps(d3, t));
        _mm256_store_ps(m0 + n, _mm256_add_ps(_mm256_load_ps(m0 + n), _mm256_mul_ps(c0, s)));
        _mm256_store_ps(m1 + n, _mm256_add_ps(_mm256_load_ps(m1 + n), _mm256_mul_ps(c1, s)));
        _mm256_store_ps(m2 + n, _mm256_add_ps(_mm256_load_ps(m2 + n), _mm256_mul_ps(c2, s)));
        _mm256_store_ps(m3 + n, _mm256_add_ps(_mm256_load_ps(m3 + n), _mm256_mul_ps(c3, s)));
    }
}

[[gnu::target("avx2")]] inline void convertS16ToF32Avx2(const std::int16_t* src, float* dst, std::size_t count) {
    const __m256 denom = _mm256_set1_ps(32767.0f);
    std::size_t n = 0;
    for (; n + 8 <= count; n += 8) {
        const __m128i s16 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + n));
        const __m256i s32 = _mm256_cvtepi16_epi32(s16);
        const __m256 f32 = _mm256_cvtepi32_ps(s32);
        _mm256_storeu_ps(dst + n, _mm256_div_ps(f32, denom));
    }
    for (; n < count; ++n) {
        dst[n] = static_cast<float>(src[n]) / 32767.0f;
    }
}

#endif

inline void executeFilteredFftScalar(float* re, float* im, const FilterSpectrum& spectrum, float* outSamples) {
    const auto& tables = fftTables();
    forwardStageScalar<256>(re, im, tables.stage256, true);
    forwardStageScalar<64>(re, im, tables.stage64, false);
    forwardStageScalar<16>(re, im, tables.stage16, false);
    forwardStageScalar<8, 4>(re, im, tables.stage4Dup, false);
    stage1ButterflyScalar<false>(re, im);
    fusedSpectralMultiplyScalar(re, im, spectrum, tables);
    stage1ButterflyScalar<true>(re, im);
    inverseStageScalar<8, 4>(re, im, tables.stage4Dup);
    inverseStageScalar<16>(re, im, tables.stage16);
    inverseStageScalar<64>(re, im, tables.stage64);
    inverseLastStageExtractScalar(re, im, tables.stage256, outSamples);
}

inline void convertS16ToF32(const std::int16_t* src, float* dst, std::size_t count) {
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
    if (cpuSupportsAvx2()) {
        convertS16ToF32Avx2(src, dst, count);
        return;
    }
#endif
    convertS16ToF32Scalar(src, dst, count);
}

inline void ambisonicCoefficients(const float direction[3], float* out) {
    const float x = direction[0];
    const float y = direction[1];
    const float z = direction[2];
    const float y2 = y * y;
    const auto fma231 = [](float dest, float a, float b) { return std::fma(a, b, dest); };
    const auto fma213 = [](float dest, float a, float b) { return std::fma(dest, a, b); };
    const auto fnmadd231 = [](float dest, float a, float b) { return dest - a * b; };
    const auto fnmsub231 = [](float dest, float a, float b) { return -a * b - dest; };

    out[0] = 1.0f;
    out[1] = -x;
    out[2] = y;
    out[3] = z;

    float q = fma213(1.5f, y2, -0.5f);
    float c1 = fma213(2.5f, y2, -1.5f);
    const float y175 = y * 1.75f;
    const float s = 0.866025388f;
    const float y1837 = y * 1.83711731f;
    const float neg079 = -0.790569425f;
    out[6] = q;
    q *= -0.75f;
    c1 *= y;
    out[12] = c1;
    const float a20 = fma231(q, c1, y175);
    const float y18 = y * 1.8f;
    c1 *= -0.8f;
    out[20] = a20;
    const float a30 = fma231(c1, a20, y18);
    float cross = x * z;
    cross = fnmsub231(cross, z, x);
    out[30] = a30;

    const float d = y * -1.73205078f;
    const float out4 = s * cross;
    out[5] = x * d;
    const float e = fma213(-5.5339860916137695f, y2, 2.3717081546783447f);
    const float f = y * e;
    out[21] = f * (-z);
    out[19] = f * x;
    out[4] = out4;

    const float g = fma213(-3.0618622303009033f, y2, 0.6123724579811096f);
    const float h = z * z - x * x;
    const float gx10 = g * neg079;
    const float m1 = fma231(gx10, f, y1837);
    const float i1 = fma213(7.685213088989258f, y2, -2.5617377758026123f);
    const float m1x = m1 * x;
    const float i = i1 * y;
    out[28] = i * cross;
    out[11] = g * x;
    const float m1z = m1 * (-z);
    const float j = fma213(-4.706212520599365f, y2, 0.5229125022888184f);
    out[31] = m1z;
    const float l = y * 1.9364917278289795f;
    out[29] = m1x;
    out[32] = i * h;

    const float yNeg = y * -2.0916500091552734f;
    const float yPos = y * 2.2185299396514893f;
    const float k = fnmadd231(x * h, z, cross);
    out[7] = (-z) * d;
    out[8] = s * h;
    out[9] = neg079 * k;
    out[10] = cross * l;
    out[17] = yNeg * k;
    out[27] = j * k;

    const float m = fma213(3.913119077682495f, y2, -0.55901700258255f);
    const float n = fnmsub231(x * cross, z, h);
    const float o = fnmadd231(x * n, z, k);
    out[13] = g * (-z);
    out[14] = h * l;
    out[15] = neg079 * n;
    out[16] = 0.7395099997520447f * o;
    out[18] = cross * m;
    out[33] = j * n;
    out[22] = h * m;
    out[23] = yNeg * n;
    const float p = fnmsub231(k * x, z, n);
    out[24] = 0.7395099997520447f * p;
    out[34] = p * yPos;
    out[26] = o * yPos;
    const float qq = fnmadd231(p * x, z, o);
    const float r = fnmsub231(o * x, z, p);
    out[35] = r * -0.7015607357025146f;
    out[25] = -0.7015607357025146f * qq;
}

inline void panCoefficients(const float direction[3], float* out) {
    for (int i = 0; i < 8; ++i) out[i] = 0.0f;
    float angle = std::atan2(direction[0], -direction[2]);
    const float twoPi = 6.2831854820251465f;
    if (angle < 0.0f) angle += twoPi;
    const float halfPi = 1.5707963705062866f;
    auto segment = [&](float lower, float upper, int lowerChannel, int upperChannel) {
        const float t = (angle - lower) / (upper - lower) * halfPi;
        out[lowerChannel] += std::cos(t);
        out[upperChannel] += std::sin(t);
    };
    if (angle >= 0.0f && angle < 0.6981317400932312f) {
        segment(0.0f, 0.6981317400932312f, 2, 1);
    } else if (angle >= 0.6981317400932312f && angle < 1.919862151145935f) {
        segment(0.6981317400932312f, 1.919862151145935f, 1, 5);
    } else if (angle >= 1.919862151145935f && angle < 2.6179940700531006f) {
        segment(1.919862151145935f, 2.6179940700531006f, 5, 7);
    } else if (angle >= 2.6179940700531006f && angle < 3.665191650390625f) {
        segment(2.6179940700531006f, 3.665191650390625f, 7, 6);
    } else if (angle >= 3.665191650390625f && angle < 4.363323211669922f) {
        segment(3.665191650390625f, 4.363323211669922f, 6, 4);
    } else if (angle >= 4.363323211669922f && angle < 5.58505392074585f) {
        segment(4.363323211669922f, 5.58505392074585f, 4, 0);
    } else if (angle >= 5.58505392074585f && angle < twoPi) {
        segment(5.58505392074585f, twoPi, 0, 2);
    }
}

struct BiquadStage {
    float a0 = 1.0f;
    float a1 = 0.0f;
    float a2 = 0.0f;
    float b1 = 0.0f;
    float b2 = 0.0f;
    float y1 = 0.0f;
    float y2 = 0.0f;
    float x1 = 0.0f;
    float x2 = 0.0f;
};

struct PathFilter {
    std::array<BiquadStage, 3> stages{};
};

inline void applyPathFilter(PathFilter& filter, float* samples, std::uint32_t frame) {
    for (auto& stage : filter.stages) {
        for (std::uint32_t n = 0; n < frame; ++n) {
            const float x = samples[n];
            float y = stage.a1 * stage.x1;
            y = std::fma(stage.a0, x, y);
            y = std::fma(stage.a2, stage.x2, y);
            y = std::fma(stage.b1, stage.y1, y);
            y = std::fma(stage.b2, stage.y2, y);
            samples[n] = y;
            const float oldY1 = stage.y1;
            const float oldX1 = stage.x1;
            stage.y1 = y;
            stage.y2 = oldY1;
            stage.x1 = x;
            stage.x2 = oldX1;
        }
    }
}

inline void producePathSamplesScalar(
    const std::vector<float>& history,
    std::uint64_t start,
    std::uint32_t frame,
    float delay,
    bool filtered,
    const std::array<float, 6>& absorption,
    float* out) {
    const auto read = [&](std::int64_t index) {
        if (index < 0 || history.empty()) return 0.0f;
        return history[static_cast<std::uint64_t>(index) & (HistorySize - 1)];
    };
    std::array<float, MaterialBandTaps> taps{};
    if (filtered) {
        taps[MaterialBandHalf] = 1.0f;
        const auto& responses = materialBandData().taps;
        for (std::size_t band = 0; band < 6; ++band) {
            for (std::size_t tap = 0; tap < MaterialBandTaps; ++tap) {
                taps[tap] -= absorption[band] * responses[band][tap];
            }
        }
    }
    for (std::uint32_t n = 0; n < frame; ++n) {
        const double at = static_cast<double>(start + n) - static_cast<double>(delay);
        const auto whole = static_cast<std::int64_t>(std::floor(at));
        const float fraction = static_cast<float>(at - static_cast<double>(whole));
        float sample = 0.0f;
        if (filtered) {
            for (int tap = -MaterialBandHalf; tap <= MaterialBandHalf; ++tap) {
                const float weight = taps[static_cast<std::size_t>(tap + MaterialBandHalf)];
                if (weight == 0.0f) continue;
                const float a = read(whole - tap);
                const float b = read(whole - tap + 1);
                sample += weight * (a + (b - a) * fraction);
            }
        } else {
            const float a = read(whole);
            const float b = read(whole + 1);
            sample = a + (b - a) * fraction;
        }
        out[n] = sample;
    }
}

inline void producePathSamples(
    const std::vector<float>& history,
    std::uint64_t start,
    std::uint32_t frame,
    float delay,
    bool filtered,
    const std::array<float, 6>& absorption,
    const FilterSpectrum* spectrum,
    RenderScratch& scratch,
    float* out) {
    if (frame != FrameSamples || start + frame >= ExactDelaySampleLimit || (filtered && spectrum == nullptr)) {
        producePathSamplesScalar(history, start, frame, delay, filtered, absorption, out);
        return;
    }
    const double at0 = static_cast<double>(start) - static_cast<double>(delay);
    const auto whole0 = static_cast<std::int64_t>(std::floor(at0));
    const float fraction = static_cast<float>(at0 - static_cast<double>(whole0));
    if (filtered) {
        unwrapHistory(history, whole0 - MaterialBandHalf, ConvolveInputSize + 1, scratch.raw.data());
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
        if (cpuSupportsAvx2Fma()) {
            const InputPackStatus status = packFilteredInputAvx2(scratch.raw.data(), fraction, scratch.re.data(), scratch.im.data());
            if (status == InputPackStatus::Fallback) {
                producePathSamplesScalar(history, start, frame, delay, filtered, absorption, out);
                return;
            }
            if (status == InputPackStatus::AllZero) {
                std::memset(out, 0, FrameSamples * sizeof(float));
                return;
            }
            executeFilteredFftAvx2Fma(scratch.re.data(), scratch.im.data(), *spectrum, scratch.samples.data());
            if (out != scratch.samples.data()) std::memcpy(out, scratch.samples.data(), FrameSamples * sizeof(float));
            return;
        }
#endif
        const InputPackStatus status = packFilteredInputScalar(scratch.raw.data(), fraction, scratch.re.data(), scratch.im.data());
        if (status == InputPackStatus::Fallback) {
            producePathSamplesScalar(history, start, frame, delay, filtered, absorption, out);
            return;
        }
        if (status == InputPackStatus::AllZero) {
            std::memset(out, 0, FrameSamples * sizeof(float));
            return;
        }
        executeFilteredFftScalar(scratch.re.data(), scratch.im.data(), *spectrum, scratch.samples.data());
        if (out != scratch.samples.data()) std::memcpy(out, scratch.samples.data(), FrameSamples * sizeof(float));
        return;
    }
    unwrapHistory(history, whole0, FrameSamples + 1, scratch.raw.data());
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
    if (cpuSupportsAvx2()) {
        lerpUnfilteredAvx2(scratch.raw.data(), fraction, scratch.samples.data());
        if (out != scratch.samples.data()) std::memcpy(out, scratch.samples.data(), FrameSamples * sizeof(float));
        return;
    }
#endif
    lerpUnfilteredScalar(scratch.raw.data(), fraction, scratch.samples.data());
    if (out != scratch.samples.data()) std::memcpy(out, scratch.samples.data(), FrameSamples * sizeof(float));
}

inline void mixPathSamples(
    const float* samples,
    std::uint32_t frame,
    std::uint32_t channels,
    const float* from,
    const float* to,
    bool interleaved,
    float* mix) {
    for (std::uint32_t channel = 0; channel < channels; ++channel) {
        const float oldValue = from[channel];
        const float newValue = to[channel];
        const std::size_t first = interleaved ? channel : static_cast<std::size_t>(channel) * frame;
        const std::size_t stride = interleaved ? channels : 1;
        if (oldValue == newValue) {
            if (oldValue == 0.0f) continue;
            std::size_t index = first;
            for (std::uint32_t n = 0; n < frame; ++n, index += stride) {
                mix[index] = std::fma(samples[n], oldValue, mix[index]);
            }
            continue;
        }
        const float delta = (newValue - oldValue) / static_cast<float>(frame);
        std::size_t index = first;
        for (std::uint32_t n = 0; n < frame; ++n, index += stride) {
            const float coefficient = std::fma(static_cast<float>(n), delta, oldValue);
            mix[index] = std::fma(samples[n], coefficient, mix[index]);
        }
    }
}

}

#endif
