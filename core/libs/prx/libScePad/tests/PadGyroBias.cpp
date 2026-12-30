#include "prx/libScePad/include/PadGyroBias.hpp"
#include <cmath>
#include <cstdlib>

namespace {

constexpr float kDegree = 0.017453292f;

void Require(bool condition) {
    if (!condition) std::abort();
}

struct Feed {
    PadGyroBias bias;
    std::uint64_t time = 1000;

    int Seconds(int seconds, float rate, float wobble, std::uint64_t step = 4000) {
        int changes = 0;
        for (std::uint64_t end = time + seconds * 1000000ull; time < end; time += step) {
            const float value = (rate + ((time / step) % 2 == 0 ? wobble : -wobble)) * kDegree;
            changes += bias.Add({value, -value, 0.0f}, time);
        }
        return changes;
    }

    bool Holds(float degrees) const {
        const auto& value = bias.Value();
        return std::fabs(value[0] - degrees * kDegree) < 0.02f * kDegree && std::fabs(value[1] + degrees * kDegree) < 0.02f * kDegree && value[2] == 0.0f;
    }
};

void TestStillControllerFindsTheOffset() {
    Feed feed;
    Require(feed.Seconds(1, 2.0f, 0.5f) == 0 && feed.Holds(0.0f));
    Require(feed.Seconds(1, 2.0f, 0.5f) == 1 && feed.Holds(2.0f));
    Require(feed.Seconds(2, -1.0f, 0.5f) >= 1 && feed.Holds(-1.0f));
}

void TestLargeOffsetMovesInSteps() {
    Feed feed;
    feed.Seconds(1, 14.0f, 0.1f);
    Require(feed.Seconds(1, 14.0f, 0.1f) == 1 && feed.Holds(6.0f));
    Require(feed.Seconds(1, 14.0f, 0.1f) == 1 && feed.Holds(12.0f));
    Require(feed.Seconds(1, 14.0f, 0.1f) == 1 && feed.Holds(14.0f));
}

void TestQuietControllerMovesSlowly() {
    Feed feed;
    Require(feed.Seconds(6, 2.0f, 2.0f) == 0 && feed.Holds(0.0f));
    Require(feed.Seconds(1, 2.0f, 2.0f) == 1 && feed.Holds(0.5f));
    Require(feed.Seconds(5, 2.0f, 2.0f) == 0 && feed.Holds(0.5f));
}

void TestTooFewQuietWindows() {
    Feed feed;
    Require(feed.Seconds(3, 2.0f, 2.0f) == 0);
    Require(feed.Seconds(5, 2.0f, 40.0f) == 0 && feed.Holds(0.0f));
}

void TestMovingControllerIsIgnored() {
    Feed feed;
    Require(feed.Seconds(20, 30.0f, 10.0f) == 0 && feed.Holds(0.0f));
}

void TestGapsAndSkipsRestartTheWindow() {
    Feed feed;
    for (int part = 0; part < 6; ++part) {
        for (int sample = 0; sample < 200; ++sample, feed.time += 4000) Require(!feed.bias.Add({kDegree, -kDegree, 0.0f}, feed.time));
        if (part % 2 == 0) feed.time += 300000;
        else feed.bias.Skip();
    }
    Require(feed.Holds(0.0f));
    Require(!feed.bias.Add({kDegree, -kDegree, 0.0f}, 0));
    feed.time = 4000;
    Require(feed.Seconds(2, 1.0f, 0.0f) == 1 && feed.Holds(1.0f));
}

void TestFrameRateSampling() {
    Feed feed;
    Require(feed.Seconds(2, 2.0f, 0.5f, 33333) == 1 && feed.Holds(2.0f));
}

} // namespace

int main() {
    TestStillControllerFindsTheOffset();
    TestLargeOffsetMovesInSteps();
    TestQuietControllerMovesSlowly();
    TestTooFewQuietWindows();
    TestMovingControllerIsIgnored();
    TestGapsAndSkipsRestartTheWindow();
    TestFrameRateSampling();
}
