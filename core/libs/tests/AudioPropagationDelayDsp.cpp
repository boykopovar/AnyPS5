#include "prx/libSceAudioPropagation/RenderDsp.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

namespace {

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "AudioPropagation delay DSP: %s\n", message);
        std::abort();
    }
}

void TestFractionalDelayPrecisionCutoff() {
    using namespace AudioPropagation::Dsp;
    std::vector<float> history(HistorySize);
    for (std::size_t index = 0; index < history.size(); ++index) {
        const auto value = static_cast<std::int32_t>(index % 251) - 125;
        history[index] = static_cast<float>(value) * 0.01f;
    }

    constexpr float delay = 256.25f;
    constexpr std::uint64_t limit = ExactDelaySampleLimit;
    constexpr std::array<std::uint64_t, 3> starts{
        limit - FrameSamples - 1,
        limit - FrameSamples,
        limit - FrameSamples + 1};
    constexpr float guard = 777.0f;
    const std::array<float, 6> absorption{};
    auto scratch = std::make_unique<RenderScratch>();

    for (const std::uint64_t start : starts) {
        std::array<float, FrameSamples + 2> expected{};
        std::array<float, FrameSamples + 2> actual{};
        expected.fill(guard);
        actual.fill(guard);
        scratch->samples.fill(guard);
        producePathSamplesScalar(history, start, FrameSamples, delay, false, absorption, expected.data() + 1);
        producePathSamples(history, start, FrameSamples, delay, false, absorption, nullptr, *scratch, actual.data() + 1);
        producePathSamples(history, start, FrameSamples, delay, false, absorption, nullptr, *scratch, scratch->samples.data());

        Require(expected.front() == guard && expected.back() == guard, "scalar fractional delay output guards");
        Require(actual.front() == guard && actual.back() == guard, "dispatch fractional delay output guards");
        Require(scratch->samples[FrameSamples] == guard, "scratch-backed fractional delay output guard");
        for (std::size_t index = 0; index < FrameSamples; ++index) {
            Require(std::abs(actual[index + 1] - expected[index + 1]) <= 1e-6f,
                    "dispatch fractional delay matches scalar at precision cutoff");
            Require(std::abs(scratch->samples[index] - expected[index + 1]) <= 1e-6f,
                    "scratch-backed fractional delay matches scalar at precision cutoff");
        }
    }
}

}

int main() {
    TestFractionalDelayPrecisionCutoff();
    return 0;
}
