#include "prx/libSceVideoOut/include/WindowTitleUpdate.hpp"
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

static void Require(bool value, const char* reason) {
    if (!value) {
        std::fprintf(stderr, "%s\n", reason);
        std::abort();
    }
}

int main() {
    Require(WindowTitleUpdate::ShouldPush(1, false), "first flip must push the initial title");
    Require(WindowTitleUpdate::ShouldPush(2, true), "a closed fps window must push the title");
    Require(!WindowTitleUpdate::ShouldPush(2, false), "a flip without a closed fps window must not push the title");
    Require(!WindowTitleUpdate::ShouldPush(60, false), "steady-state flips must not push the title");
    Require(WindowTitleUpdate::ShouldPush(121, true), "an fps window closed on a later flip must push the title");
    Require(WindowTitleUpdate::PipelineSuffix({}).empty(), "an idle driver must leave the title unchanged");
    Require(WindowTitleUpdate::PipelineSuffix({0, 212, 0, 0}).empty(), "finished builds alone must leave the title unchanged");
    Require(WindowTitleUpdate::PipelineSuffix({3, 212, 0, 0}) == " | building 3 pipelines (212 built)", "builds in flight must name their count and the builds finished");
    Require(WindowTitleUpdate::PipelineSuffix({1, 0, 0, 0}) == " | building 1 pipeline (0 built)", "a single build in flight must use the singular");
    Require(WindowTitleUpdate::PipelineSuffix({2, 40, 340, 1200}) == " | pipelines 340/1200", "a replay with a known total must show its progress");
    Require(WindowTitleUpdate::PipelineSuffix({0, 1200, 1200, 1200}).empty(), "a finished replay with nothing in flight must leave the title unchanged");
    Require(WindowTitleUpdate::PipelineSuffix({2, 1200, 1200, 1200}) == " | building 2 pipelines (1200 built)", "builds after a finished replay must show as builds in flight");
    using namespace std::chrono_literals;
    const auto start = WindowTitleUpdate::Clock::time_point{} + 1h;
    WindowTitleUpdate update(start);
    Require(!update.Refresh(start + 999ms), "a refresh before the interval must not push the title");
    Require(update.Refresh(start + 1s), "a refresh without a flip for the interval must push the title");
    Require(!update.Refresh(start + 1500ms), "a refresh must not push again before the interval");
    Require(update.Flip(1, start + 1600ms), "the first flip must push the initial title");
    Require(update.FpsUpdated(), "the first flip must mark the FPS update");
    auto now = start + 1600ms;
    for (std::uint64_t frame = 2; frame <= 120; ++frame) {
        now += 20ms;
        const bool pushed = update.Flip(frame, now);
        Require(update.FpsUpdated() == pushed, "a flip must report only its own FPS update");
        Require(pushed == (frame == 101) && !update.Refresh(now + 10ms), "steady-state flips must push only when the fps window closes and refreshes must not push");
        Require(!update.FpsUpdated(), "an early refresh must clear the FPS update flag");
        if (pushed) Require(update.Fps() > 49.0 && update.Fps() < 51.0, "the fps window must count the flips it saw");
    }
    const auto lastFlip = now;
    Require(!update.Refresh(lastFlip + 999ms), "a refresh less than the interval after a flip must not push the title");
    Require(update.Refresh(lastFlip + 1s), "a refresh without a flip for the interval must push the title");
    Require(update.Fps() > 0.0, "a refresh must keep the fps of a window that saw flips");
    Require(!update.Refresh(lastFlip + 1999ms), "a refresh must not push again before the interval");
    Require(update.Refresh(lastFlip + 2s) && update.Refresh(lastFlip + 3s) && update.Refresh(lastFlip + 4s), "refreshes without flips must push once per interval");
    Require(update.Fps() == 0.0, "a whole fps window without flips must report 0 fps");
    Require(!update.Flip(121, lastFlip + 4500ms) && update.Fps() == 0.0, "a flip inside an open fps window must not push the title");
    Require(!update.Refresh(lastFlip + 5s), "a refresh less than the interval after a flip must not push the title");
    return 0;
}
