#include "prx/libSceVideoOut/include/WindowTitleUpdate.hpp"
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
    return 0;
}
