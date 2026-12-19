#include "prx/libSceVideoOut/include/HostDisplayMode.hpp"
#include "prx/libSceVideoOut/include/FrameTimingLog.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <ios>
#include <mutex>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>

static void Require(bool value, const char* reason) {
    if (!value) {
        std::fprintf(stderr, "%s\n", reason);
        std::abort();
    }
}

namespace {

struct ScopedTempDir {
    std::filesystem::path original;
    std::filesystem::path path;

    ScopedTempDir() : original(std::filesystem::current_path()) {
        const auto base = std::filesystem::temp_directory_path();
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        for (int attempt = 0; attempt < 1000; ++attempt) {
            const auto candidate = base / ("anyps5-host-display-mode-test-" + std::to_string(stamp) + "-" + std::to_string(attempt));
            if (std::filesystem::create_directory(candidate)) {
                path = candidate;
                std::filesystem::current_path(path);
                return;
            }
        }
        Require(false, "creating temporary test directory failed");
    }

    ~ScopedTempDir() {
        std::error_code error;
        std::filesystem::current_path(original, error);
        if (!path.empty()) {
            std::filesystem::remove_all(path, error);
        }
    }
};

void TestFrameTimingLogFailureAndClose() {
    ScopedTempDir tempDir;

    {
        std::mutex gateMutex;
        std::condition_variable gateCv;
        bool report0Entered = false;
        bool releaseReport0 = false;
        std::atomic<bool> ranAfterFailure{false};

        FrameTimingLog log;
        log.Enqueue([&](std::ostream& out) {
            out << "first\n";
            {
                std::lock_guard lock(gateMutex);
                report0Entered = true;
            }
            gateCv.notify_all();
            std::unique_lock lock(gateMutex);
            gateCv.wait(lock, [&] { return releaseReport0; });
        });
        {
            std::unique_lock lock(gateMutex);
            gateCv.wait(lock, [&] { return report0Entered; });
        }

        log.Enqueue([](std::ostream& out) {
            out.setstate(std::ios::badbit);
        });
        log.Enqueue([&](std::ostream& out) {
            ranAfterFailure.store(true, std::memory_order_relaxed);
            out << "after-failure\n";
        });

        {
            std::lock_guard lock(gateMutex);
            releaseReport0 = true;
        }
        gateCv.notify_all();

        bool threwFailure = false;
        try {
            log.Finish();
        } catch (const std::ios_base::failure&) {
            threwFailure = true;
        }
        Require(threwFailure, "Finish did not throw ios_base::failure when a report failed the stream");
        Require(!ranAfterFailure.load(std::memory_order_relaxed), "subsequent report in the same batch ran after stream failure");

        std::error_code removeError;
        Require(std::filesystem::remove("frame-timing.log", removeError) && !removeError, "removing frame-timing.log after stream failure test failed");
    }

    {
        FrameTimingLog log;
        log.Finish();

        bool threwClosed = false;
        try {
            log.Enqueue([](std::ostream& out) { out << "post-finish\n"; });
        } catch (const std::runtime_error& error) {
            threwClosed = std::string(error.what()) == "frame timing log is closed";
        }
        Require(threwClosed, "Enqueue after Finish did not throw frame timing log is closed");

        std::error_code removeError;
        Require(std::filesystem::remove("frame-timing.log", removeError) && !removeError, "removing frame-timing.log after post-Finish Enqueue test failed");
    }

    {
        std::mutex gateMutex;
        std::condition_variable gateCv;
        bool report0Entered = false;
        bool releaseReport0 = false;

        FrameTimingLog log;
        log.Enqueue([&](std::ostream& out) {
            out << "concurrent\n";
            {
                std::lock_guard lock(gateMutex);
                report0Entered = true;
            }
            gateCv.notify_all();
            std::unique_lock lock(gateMutex);
            gateCv.wait(lock, [&] { return releaseReport0; });
        });
        {
            std::unique_lock lock(gateMutex);
            gateCv.wait(lock, [&] { return report0Entered; });
        }

        std::atomic<bool> finishStarted{false};
        std::thread finisher([&] {
            finishStarted.store(true, std::memory_order_release);
            log.Finish();
        });
        while (!finishStarted.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }

        bool sawClosed = false;
        for (int attempt = 0; attempt < 20000; ++attempt) {
            try {
                log.Enqueue([](std::ostream& out) { out << "probe\n"; });
            } catch (const std::runtime_error& error) {
                const std::string message = error.what();
                if (message == "frame timing log is closed") {
                    sawClosed = true;
                    break;
                }
                if (message != "frame timing log queue is full") {
                    Require(false, "unexpected runtime_error from concurrent Enqueue during Finish");
                }
            }
            std::this_thread::sleep_for(std::chrono::microseconds(50));
        }

        {
            std::lock_guard lock(gateMutex);
            releaseReport0 = true;
        }
        gateCv.notify_all();
        finisher.join();

        Require(sawClosed, "concurrent Enqueue during Finish did not observe frame timing log is closed");

        std::error_code removeError;
        Require(std::filesystem::remove("frame-timing.log", removeError) && !removeError, "removing frame-timing.log after concurrent Finish test failed");
    }
}

}

int main() {
    const std::string failure = "SDL_GetWindowDisplayIndex failed: Couldn't find any displays";
    bool threw = false;
    try {
        static_cast<void>(KeepHostDisplayMode(std::nullopt, std::nullopt, failure));
    } catch (const std::runtime_error& error) {
        threw = failure == error.what();
    }
    Require(threw, "a missing display before any mode was measured did not stop with the lookup failure");

    const HostDisplayMode measured{60, 3};
    const auto first = KeepHostDisplayMode(std::nullopt, measured, {});
    Require(first.refreshRate == 60 && first.resolution == 3, "the first measured mode was not taken");

    const auto kept = KeepHostDisplayMode(first, std::nullopt, failure);
    Require(kept.refreshRate == 60 && kept.resolution == 3, "the known mode was not kept while no display was found");

    const HostDisplayMode changed{120, 2};
    const auto updated = KeepHostDisplayMode(kept, changed, {});
    Require(updated.refreshRate == 120 && updated.resolution == 2, "a new measurement did not replace the known mode");

    TestFrameTimingLogFailureAndClose();

    std::puts("video_out_host_display_mode: ok");
    return 0;
}
