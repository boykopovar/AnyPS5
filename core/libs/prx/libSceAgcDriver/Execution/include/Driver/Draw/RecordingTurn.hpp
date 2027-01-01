#ifndef LIBSCEAGCDRIVER_EXECUTION_DRIVER_DRAW_RECORDINGTURN_HPP
#define LIBSCEAGCDRIVER_EXECUTION_DRIVER_DRAW_RECORDINGTURN_HPP

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace AgcDriver {

class RecordingTurn {
public:
    struct Limits {
        unsigned jobs = 64;
        std::chrono::nanoseconds idle = std::chrono::microseconds(500);
        std::chrono::nanoseconds longest = std::chrono::milliseconds(20);
        std::chrono::nanoseconds stretch = std::chrono::microseconds(500);
    };
    struct Counts {
        std::uint64_t turns = 0;
        std::uint64_t jobs = 0;
        std::uint64_t full = 0;
        std::uint64_t expired = 0;
        std::uint64_t waits = 0;
        std::uint64_t waitedNs = 0;
        std::uint64_t stretches = 0;
        std::uint64_t commits = 0;
    };

    RecordingTurn() = default;
    explicit RecordingTurn(const Limits& limits) : limits(limits) {}
    RecordingTurn(const RecordingTurn&) = delete;
    RecordingTurn& operator=(const RecordingTurn&) = delete;

    void Begin();
    void End();
    void Leave();
    void Await();
    void Finish();
    bool Awaiting() const;
    std::size_t Waiting() const;
    Counts Totals() const;

private:
    using Clock = std::chrono::steady_clock;
    bool expire(Clock::time_point now, Clock::time_point since);
    bool heldOff(Clock::time_point now) const;
    void release();
    void endStretch();

    const Limits limits{};
    mutable std::mutex mutex;
    std::condition_variable changed;
    std::atomic<std::uint64_t> holder{0};
    std::uint64_t handedOut = 0;
    unsigned held = 0;
    std::size_t waiting = 0;
    bool recording = false;
    std::atomic<bool> passing{false};
    Clock::time_point stretchEnd{};
    Clock::time_point active{};
    Counts counts;
};

}

#endif
