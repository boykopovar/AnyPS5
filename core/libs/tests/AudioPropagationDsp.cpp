#include "prx/libSceAudioPropagation/RenderDsp.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "AudioPropagation DSP: %s\n", message);
        std::abort();
    }
}

bool SameStage(const AudioPropagation::Dsp::BiquadStage& left, const AudioPropagation::Dsp::BiquadStage& right) {
    return left.a0 == right.a0 && left.a1 == right.a1 && left.a2 == right.a2 && left.b1 == right.b1 && left.b2 == right.b2 &&
           left.y1 == right.y1 && left.y2 == right.y2 && left.x1 == right.x1 && left.x2 == right.x2;
}

void RequireSameFilter(const AudioPropagation::Dsp::PathFilter& left, const AudioPropagation::Dsp::PathFilter& right) {
    for (std::size_t index = 0; index < left.stages.size(); ++index) {
        Require(SameStage(left.stages[index], right.stages[index]), "split filter histories match uninterrupted histories");
    }
}

void TestFeedbackStateAcrossSplitBlocks() {
    using namespace AudioPropagation::Dsp;
    PathFilter uninterrupted{};
    uninterrupted.stages[0].a0 = 1.0f;
    uninterrupted.stages[0].b1 = 0.5f;

    PathFilter split = uninterrupted;
    std::array<float, 8> expected{1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    std::array<float, 8> actual = expected;
    applyPathFilter(uninterrupted, expected.data(), static_cast<std::uint32_t>(expected.size()));
    applyPathFilter(split, actual.data(), 1);
    applyPathFilter(split, nullptr, 0);
    applyPathFilter(split, actual.data() + 1, 2);
    applyPathFilter(split, actual.data() + 3, 5);

    constexpr std::array<float, 4> expectedImpulse{1.0f, 0.5f, 0.25f, 0.125f};
    for (std::size_t index = 0; index < expectedImpulse.size(); ++index) {
        Require(expected[index] == expectedImpulse[index], "feedback impulse response");
    }
    for (std::size_t index = 0; index < expected.size(); ++index) {
        Require(actual[index] == expected[index], "split feedback output matches uninterrupted output");
    }
    RequireSameFilter(split, uninterrupted);
}

void TestCascadeFeedforwardStateAcrossSplitBlocks() {
    using namespace AudioPropagation::Dsp;
    PathFilter uninterrupted{};
    uninterrupted.stages[0] = {0.75f, 0.125f, -0.0625f, 0.25f, -0.125f};
    uninterrupted.stages[1] = {0.5f, -0.25f, 0.125f, 0.125f, 0.0f};
    uninterrupted.stages[2] = {0.875f, 0.0625f, 0.03125f, -0.25f, 0.0625f};

    PathFilter split = uninterrupted;
    std::array<float, 8> expected{1.0f, -0.5f, 0.25f, 0.0f, 0.75f, -1.0f, 0.125f, 0.5f};
    std::array<float, 8> actual = expected;
    applyPathFilter(uninterrupted, expected.data(), static_cast<std::uint32_t>(expected.size()));
    applyPathFilter(split, actual.data(), 2);
    applyPathFilter(split, actual.data() + 2, 1);
    applyPathFilter(split, actual.data() + 3, 1);
    applyPathFilter(split, actual.data() + 4, 4);

    for (std::size_t index = 0; index < expected.size(); ++index) {
        Require(std::isfinite(expected[index]), "cascade output stays finite");
        Require(actual[index] == expected[index], "split cascade output matches uninterrupted output");
    }
    RequireSameFilter(split, uninterrupted);
}

void TestPanningAroundTheFront() {
    constexpr int Centre = 2;
    for (const float x : {0.0f, -0.0f, 1e-30f, -1e-30f, -1e-8f, -4.371139e-8f, -1e-7f, -2.3e-7f, -1e-6f}) {
        const float direction[3]{x, 0.0f, -1.0f};
        std::array<float, 8> gains{};
        AudioPropagation::Dsp::panCoefficients(direction, gains.data());
        float power = 0.0f;
        for (const float gain : gains) power += gain * gain;
        Require(std::abs(gains[Centre] - 1.0f) < 1e-4f, "a direction straight ahead reaches the centre speaker");
        Require(std::abs(power - 1.0f) < 1e-4f, "panning keeps the power of the source");
    }
}

}

int main() {
    TestPanningAroundTheFront();
    TestFeedbackStateAcrossSplitBlocks();
    TestCascadeFeedforwardStateAcrossSplitBlocks();
    return 0;
}
