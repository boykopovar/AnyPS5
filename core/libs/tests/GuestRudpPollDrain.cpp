#include "prx/libkernel/Time/include/TimedWait.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <latch>
#include <limits>
#include <mutex>
#include <thread>
#include <vector>

namespace ObservedWait {

using TimedWait::DeadlineNanos;
using TimedWait::SleepNanos;

thread_local std::latch* registered = nullptr;
thread_local bool blocked = false;

struct Condition : TimedWait::Condition {
    template <class Predicate>
    static auto Observe(Predicate ready) {
        return [ready] {
            if (ready()) return true;
            if (!blocked && registered) registered->count_down();
            blocked = true;
            return false;
        };
    }

    template <class Lock, class Predicate>
    void Wait(Lock& lock, Predicate ready) {
        TimedWait::Condition::Wait(lock, Observe(ready));
    }

    template <class Lock, class Predicate>
    bool WaitUntil(Lock& lock, std::uint64_t deadline, Predicate ready) {
        return TimedWait::Condition::WaitUntil(lock, deadline, Observe(ready));
    }
};

}

#define TimedWait ObservedWait
#include "prx/libSceRudp/Export.cpp"
#undef TimedWait

namespace {

constexpr int Cancelled = static_cast<int>(0x80770014u);
constexpr std::uint64_t Forever = std::numeric_limits<std::uint64_t>::max();

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "Rudp poll drain: %s\n", message);
    std::abort();
}

template <typename Call>
void CheckDrain(std::initializer_list<std::uint64_t> timeouts, Call call) {
    const int poll = sceRudpPollCreate(1);
    Require(poll > 0, "sceRudpPollCreate failed");
    std::latch registered(static_cast<std::ptrdiff_t>(timeouts.size()));
    std::vector<std::thread> waiters;
    for (const auto timeout : timeouts) {
        waiters.emplace_back([poll, timeout, &registered] {
            ObservedWait::registered = &registered;
            std::array<RudpPollEvent, 4> events{};
            const int result = sceRudpPollWait(poll, events.data(), events.size(), timeout);
            Require(result == Cancelled, "a poll waiter did not return 0x80770014");
        });
    }
    registered.wait();
    ObservedWait::blocked = false;
    call(poll);
    Require(ObservedWait::blocked, "teardown did not wait for the registered waiters");
    {
        std::lock_guard lock(g_mutex);
        Require(!g_polls.contains(poll), "teardown left the poll registered");
        Require(!g_polls_leaving.contains(poll), "teardown returned with waiters still registered");
    }
    for (auto& waiter : waiters) waiter.join();
}

}

int main() {
    alignas(16) static std::array<unsigned char, 0x10000> pool{};
    Require(sceRudpInit_nid_postfix(pool.data(), static_cast<int>(pool.size())) == 0, "sceRudpInit failed");

    CheckDrain({Forever, 10000000}, [](int poll) {
        Require(sceRudpPollDestroy(poll) == 0, "sceRudpPollDestroy with waiters failed");
    });
    CheckDrain({Forever}, [](int) {
        Require(sceRudpEnd() == 0, "sceRudpEnd with a waiter failed");
    });
    Require(sceRudpInit_nid_postfix(pool.data(), static_cast<int>(pool.size())) == 0, "sceRudpInit after sceRudpEnd failed");
    Require(sceRudpEnd() == 0, "the last sceRudpEnd failed");
    std::puts("Rudp poll drain tests passed");
    return 0;
}
