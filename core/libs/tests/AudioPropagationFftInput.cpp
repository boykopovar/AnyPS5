#include "prx/libSceAudioPropagation/RenderDsp.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>

namespace {

using AudioPropagation::Dsp::InputPackStatus;
using AudioPropagation::Dsp::RenderScratch;

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "AudioPropagation FFT input: %s\n", message);
        std::abort();
    }
}

void RequireZeroFftTail(const RenderScratch& scratch) {
    for (std::size_t index = AudioPropagation::Dsp::ConvolveInputSize / 2;
         index < AudioPropagation::Dsp::FftComplexSize; ++index) {
        Require(scratch.re[index] == 0.0f && scratch.im[index] == 0.0f, "successful pack clears FFT tails");
    }
}

void TestInputClassification() {
    using namespace AudioPropagation::Dsp;
    auto scratch = std::make_unique<RenderScratch>();
    const auto check = [&](float value, bool finalOnly, InputPackStatus expected) {
        scratch->raw.fill(0.0f);
        if (finalOnly) scratch->raw[ConvolveInputSize] = value;
        else scratch->raw.fill(value);
        scratch->re.fill(17.0f);
        scratch->im.fill(19.0f);
        const InputPackStatus scalar = packFilteredInputScalar(scratch->raw.data(), 0.0f, scratch->re.data(), scratch->im.data());
        Require(scalar == expected, "scalar input classification");
        if (scalar == InputPackStatus::Ok) RequireZeroFftTail(*scratch);

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
        if (cpuSupportsAvx2()) {
            scratch->re.fill(17.0f);
            scratch->im.fill(19.0f);
            const InputPackStatus vector = packFilteredInputAvx2(scratch->raw.data(), 0.0f, scratch->re.data(), scratch->im.data());
            Require(vector == expected, "AVX2 input classification matches scalar");
            if (vector == InputPackStatus::Ok) RequireZeroFftTail(*scratch);
        }
#endif
    };

    const float belowMinimum = std::nextafter(FftMinSafePeak, 0.0f);
    const float aboveMaximum = std::nextafter(FftMaxSafePeak, std::numeric_limits<float>::infinity());
    check(0.0f, false, InputPackStatus::AllZero);
    check(-0.0f, false, InputPackStatus::AllZero);
    check(FftMinSafePeak, false, InputPackStatus::Ok);
    check(-FftMinSafePeak, false, InputPackStatus::Ok);
    check(belowMinimum, false, InputPackStatus::Fallback);
    check(-belowMinimum, false, InputPackStatus::Fallback);
    check(FftMaxSafePeak, false, InputPackStatus::Ok);
    check(-FftMaxSafePeak, false, InputPackStatus::Ok);
    check(aboveMaximum, false, InputPackStatus::Fallback);
    check(-aboveMaximum, false, InputPackStatus::Fallback);
    check(std::numeric_limits<float>::infinity(), false, InputPackStatus::Fallback);
    check(std::numeric_limits<float>::quiet_NaN(), false, InputPackStatus::Fallback);
    check(std::numeric_limits<float>::infinity(), true, InputPackStatus::Fallback);
    check(std::numeric_limits<float>::quiet_NaN(), true, InputPackStatus::Fallback);
    check(aboveMaximum, true, InputPackStatus::Fallback);
}

}

int main() {
    TestInputClassification();
    return 0;
}
