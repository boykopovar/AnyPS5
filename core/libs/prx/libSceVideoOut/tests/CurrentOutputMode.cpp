#define SDL_MAIN_HANDLED
#include "prx/libSceVideoOut/include/VideoOutDriver.hpp"
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <stdexcept>
#include <stop_token>

static void Require(bool value, const char* reason) {
    if (!value) {
        std::fprintf(stderr, "%s\n", reason);
        std::abort();
    }
}

struct StoredFailure final : std::runtime_error {
    using std::runtime_error::runtime_error;
};

template<typename Exception>
static bool ThrowsQuery(const VideoOutConfig& config) {
    try {
        static_cast<void>(config.QueryOutputModeRefreshRate());
    } catch (const Exception&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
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

    std::stop_source shutdown;
    shutdown.request_stop();

    VideoOutConfig failedClosed;
    failedClosed.failure = std::make_exception_ptr(StoredFailure("simulated flip failure"));
    Require(!ThrowsQuery<StoredFailure>(failedClosed), "a closed main port rethrew its stored flip failure");
    Require(failedClosed.QueryOutputModeRefreshRate() == VIDEO_OUT_REFRESH_RATE_59_94HZ, "a closed main port with a stored flip failure did not keep the default refresh rate");

    VideoOutConfig failedClosing;
    failedClosing.opened = true;
    failedClosing.closing = true;
    failedClosing.outputMode = VIDEO_OUT_OUTPUT_MODE_119_88HZ;
    failedClosing.failure = std::make_exception_ptr(StoredFailure("simulated flip failure"));
    Require(!ThrowsQuery<StoredFailure>(failedClosing), "a closing main port rethrew its stored flip failure");
    Require(failedClosing.QueryOutputModeRefreshRate() == VIDEO_OUT_REFRESH_RATE_59_94HZ, "a closing main port with a stored flip failure did not keep the default refresh rate");

    VideoOutConfig failedOpen;
    failedOpen.opened = true;
    failedOpen.failure = std::make_exception_ptr(StoredFailure("simulated flip failure"));
    Require(ThrowsQuery<StoredFailure>(failedOpen), "an open main port did not rethrow its stored flip failure");

    VideoOutConfig failedShutdownOpen;
    failedShutdownOpen.opened = true;
    failedShutdownOpen.failure = std::make_exception_ptr(StoredFailure("simulated flip failure"));
    failedShutdownOpen.shutdownToken = shutdown.get_token();
    Require(ThrowsQuery<StoredFailure>(failedShutdownOpen), "an open main port did not rethrow its stored flip failure before shutdown");

    VideoOutConfig shutdownClosed;
    shutdownClosed.shutdownToken = shutdown.get_token();
    Require(ThrowsQuery<ProcessShutdown>(shutdownClosed), "a closed main port did not propagate shutdown");

    VideoOutConfig shutdownFailedClosed;
    shutdownFailedClosed.failure = std::make_exception_ptr(StoredFailure("simulated flip failure"));
    shutdownFailedClosed.shutdownToken = shutdown.get_token();
    Require(ThrowsQuery<ProcessShutdown>(shutdownFailedClosed), "a closed main port with a stored flip failure did not propagate shutdown");

    VideoOutConfig shutdownOpen;
    shutdownOpen.opened = true;
    shutdownOpen.shutdownToken = shutdown.get_token();
    Require(ThrowsQuery<ProcessShutdown>(shutdownOpen), "an open main port did not propagate shutdown");

    std::puts("video_out_current_output_mode: ok");
    return 0;
}
