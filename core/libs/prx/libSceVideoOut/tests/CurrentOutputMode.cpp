#include "prx/libSceVideoOut/include/VideoOutDriver.hpp"
#include <cstdio>
#include <cstdlib>

static void Require(bool value, const char* reason) {
    if (!value) {
        std::fprintf(stderr, "%s\n", reason);
        std::abort();
    }
}

int main() {
    VideoOutConfig closed;
    Require(closed.OutputModeRefreshRate() == VIDEO_OUT_REFRESH_RATE_59_94HZ, "an unopened port did not keep the default refresh rate");

    VideoOutConfig open;
    open.opened = true;
    open.outputMode = VIDEO_OUT_OUTPUT_MODE_119_88HZ;
    Require(open.OutputModeRefreshRate() == VIDEO_OUT_REFRESH_RATE_119_88HZ, "an open main port at 119.88 Hz did not report 119.88 Hz");

    open.closing = true;
    Require(open.OutputModeRefreshRate() == VIDEO_OUT_REFRESH_RATE_59_94HZ, "a closing main port did not keep the default refresh rate");

    open.closing = false;
    open.opened = false;
    Require(open.OutputModeRefreshRate() == VIDEO_OUT_REFRESH_RATE_59_94HZ, "a closed main port did not keep the default refresh rate");

    open.opened = true;
    open.busType = VIDEO_OUT_BUS_TYPE_OVERLAY;
    Require(open.OutputModeRefreshRate() == VIDEO_OUT_REFRESH_RATE_59_94HZ, "an overlay port did not keep the default refresh rate");

    open.busType = VIDEO_OUT_BUS_TYPE_MAIN;
    open.outputMode = VIDEO_OUT_OUTPUT_MODE_DEFAULT;
    Require(open.OutputModeRefreshRate() == VIDEO_OUT_REFRESH_RATE_59_94HZ, "the default output mode did not keep the default refresh rate");

    std::puts("video_out_current_output_mode: ok");
    return 0;
}
