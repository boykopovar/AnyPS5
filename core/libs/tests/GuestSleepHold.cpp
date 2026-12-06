#include "prx/libkernel/Time/include/Time.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <string_view>
#include <thread>

static void Require(bool value) { if (!value) std::abort(); }

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

static milliseconds Since(Clock::time_point start) {
    return std::chrono::duration_cast<milliseconds>(Clock::now() - start);
}

static bool WaitFor(const std::atomic<bool>& flag, milliseconds limit) {
    const auto start = Clock::now();
    while (!flag.load()) {
        if (Since(start) >= limit) return false;
        std::this_thread::sleep_for(milliseconds(5));
    }
    return true;
}

enum class Outcome { Held, Released, StartedLate };

struct Sleeper {
    std::atomic<bool> started{false};
    std::atomic<bool> done{false};
    Clock::time_point began{};
    Clock::time_point ended{};
    std::thread thread;

    explicit Sleeper(std::function<void()> sleep) : thread([this, sleep] {
        began = Clock::now();
        started.store(true);
        sleep();
        ended = Clock::now();
        done.store(true);
    }) {
        Require(WaitFor(started, milliseconds(5000)));
    }

    ~Sleeper() {
        if (thread.joinable()) thread.join();
    }

    bool DeadlineBefore(Clock::time_point moment, milliseconds length) const { return began + length < moment; }
};

static void Usleep500() { sceKernelUsleep_nid_postfix(500000); }

static void Nanosleep600() {
    const KernelTimespec request{0, 600000000};
    Require(nanosleep_nid_postfix(&request, nullptr) == 0);
}

static void RequireHeld(const std::function<Outcome()>& attempt) {
    for (int tries = 0; tries < 3; ++tries) {
        const auto outcome = attempt();
        if (outcome == Outcome::StartedLate) continue;
        Require(outcome == Outcome::Held);
        return;
    }
    std::abort();
}

static Outcome LongSleepWaitsForTheStall(std::function<void()> sleep, milliseconds length) {
    const auto heldBefore = HeldGuestSleepsForTesting();
    const auto stall = KernelBeginHostStall_nid_no_patch();
    Sleeper sleeper(sleep);
    std::this_thread::sleep_for(length + milliseconds(400));
    const auto end = Clock::now();
    KernelEndHostStall_nid_no_patch(stall);
    Require(WaitFor(sleeper.done, milliseconds(5000)));
    if (HeldGuestSleepsForTesting() == heldBefore) return Outcome::StartedLate;
    return sleeper.ended >= end ? Outcome::Held : Outcome::Released;
}

static Outcome NestedStallsHoldUntilTheLastEnds() {
    const auto heldBefore = HeldGuestSleepsForTesting();
    const auto outer = KernelBeginHostStall_nid_no_patch();
    const auto inner = KernelBeginHostStall_nid_no_patch();
    Sleeper sleeper(Usleep500);
    std::this_thread::sleep_for(milliseconds(700));
    KernelEndHostStall_nid_no_patch(inner);
    std::this_thread::sleep_for(milliseconds(300));
    const auto end = Clock::now();
    KernelEndHostStall_nid_no_patch(outer);
    Require(WaitFor(sleeper.done, milliseconds(5000)));
    if (HeldGuestSleepsForTesting() == heldBefore || !sleeper.DeadlineBefore(end - milliseconds(300), milliseconds(500))) return Outcome::StartedLate;
    return sleeper.ended >= end ? Outcome::Held : Outcome::Released;
}

static void WaitForHoldEntry(std::uint64_t previousEntries) {
    const auto start = Clock::now();
    while (GuestSleepHoldEntriesForTesting() == previousEntries) {
        Require(Since(start) < milliseconds(5000));
        std::this_thread::sleep_for(milliseconds(5));
    }
}

static Outcome SleepEndsWithTheStallOpenAtItsDeadline() {
    const auto entries = GuestSleepHoldEntriesForTesting();
    const auto first = KernelBeginHostStall_nid_no_patch();
    Sleeper sleeper(Usleep500);
    WaitForHoldEntry(entries);
    std::atomic<bool> laterOpen{false};
    std::atomic<bool> endLater{false};
    std::atomic<bool> releasedInTime{false};
    std::thread owner([&] {
        const auto later = KernelBeginHostStall_nid_no_patch();
        laterOpen.store(true);
        releasedInTime.store(WaitFor(endLater, milliseconds(10000)));
        KernelEndHostStall_nid_no_patch(later);
    });
    Require(WaitFor(laterOpen, milliseconds(5000)));
    std::this_thread::sleep_for(milliseconds(200));
    const auto end = Clock::now();
    KernelEndHostStall_nid_no_patch(first);
    const bool woke = WaitFor(sleeper.done, milliseconds(2000));
    endLater.store(true);
    owner.join();
    Require(WaitFor(sleeper.done, milliseconds(5000)));
    return woke && releasedInTime.load() && sleeper.ended >= end ? Outcome::Held : Outcome::Released;
}

static Outcome SleepWaitsForTheStallOpenAtItsDeadlineWhenALaterOneEnds() {
    const auto entries = GuestSleepHoldEntriesForTesting();
    const auto first = KernelBeginHostStall_nid_no_patch();
    Sleeper sleeper(Usleep500);
    WaitForHoldEntry(entries);
    std::thread owner([&] {
        const auto later = KernelBeginHostStall_nid_no_patch();
        KernelEndHostStall_nid_no_patch(later);
    });
    owner.join();
    std::this_thread::sleep_for(milliseconds(300));
    const auto end = Clock::now();
    KernelEndHostStall_nid_no_patch(first);
    Require(WaitFor(sleeper.done, milliseconds(5000)));
    return sleeper.ended >= end ? Outcome::Held : Outcome::Released;
}

static void ShortSleepIsNotHeld() {
    const auto stall = KernelBeginHostStall_nid_no_patch();
    const auto start = Clock::now();
    sceKernelUsleep_nid_postfix(100000);
    const auto slept = Since(start);
    KernelEndHostStall_nid_no_patch(stall);
    Require(slept >= milliseconds(90) && slept < milliseconds(5000));
}

static void LongSleepWithoutAStallReturnsOnTime() {
    const auto start = Clock::now();
    sceKernelUsleep_nid_postfix(500000);
    const auto slept = Since(start);
    Require(slept >= milliseconds(490) && slept < milliseconds(5000));
}

static void LongSleepReturnsDuringAStallByDefault() {
    const auto stall = KernelBeginHostStall_nid_no_patch();
    const auto start = Clock::now();
    sceKernelUsleep_nid_postfix(500000);
    const auto slept = Since(start);
    KernelEndHostStall_nid_no_patch(stall);
    Require(slept >= milliseconds(490) && slept < milliseconds(5000));
}

static std::atomic<bool> pausedSleepEntered{false};
static std::uint64_t pausedSleepEntryNanos = 0;

static void ObservePausedSleep(bool wokeAfterPause) {
    if (wokeAfterPause) return;
    pausedSleepEntryNanos = KernelGuestClockNanos_nid_no_patch();
    pausedSleepEntered.store(true);
}

static Outcome PausedSleepHoldsAStallBeforeItsGuestDeadline(std::function<void()> sleep, milliseconds length) {
    const auto heldBefore = HeldGuestSleepsForTesting();
    pausedSleepEntered.store(false);
    KernelSetGuestSleepObserverForTests_nid_no_patch(&ObservePausedSleep);
    const auto earliestDeadline = std::chrono::nanoseconds(KernelGuestClockNanos_nid_no_patch()) + length;
    Sleeper sleeper(std::move(sleep));
    const bool entered = WaitFor(pausedSleepEntered, milliseconds(5000));
    KernelSetGuestSleepObserverForTests_nid_no_patch(nullptr);
    if (!entered) return Outcome::StartedLate;
    const auto latestDeadline = std::chrono::nanoseconds(pausedSleepEntryNanos) + length;
    std::this_thread::sleep_for(milliseconds(100));
    KernelPauseGuestClock_nid_no_patch();
    std::this_thread::sleep_for(milliseconds(650));
    KernelResumeGuestClock_nid_no_patch();
    std::this_thread::sleep_for(milliseconds(200));
    const auto stall = KernelBeginHostStall_nid_no_patch();
    const auto opened = std::chrono::nanoseconds(KernelGuestClockNanos_nid_no_patch());
    std::this_thread::sleep_for(milliseconds(500));
    const auto ended = Clock::now();
    const auto guestEnded = std::chrono::nanoseconds(KernelGuestClockNanos_nid_no_patch());
    KernelEndHostStall_nid_no_patch(stall);
    Require(WaitFor(sleeper.done, milliseconds(5000)));
    if (earliestDeadline <= opened + milliseconds(80) || guestEnded <= latestDeadline) return Outcome::StartedLate;
    return HeldGuestSleepsForTesting() > heldBefore && sleeper.ended >= ended ? Outcome::Held : Outcome::Released;
}

int main(int argc, char** argv) {
    Require(argc == 2);
    const std::string_view mode = argv[1];
    Require((std::getenv("APS5_SLEEP_HOLD") == nullptr) == (mode == "default"));
    if (mode == "default") {
        LongSleepReturnsDuringAStallByDefault();
        return 0;
    }
    Require(KernelGuestClockPauseEnabled_nid_no_patch() == (mode == "paused"));
    if (mode == "paused") {
        RequireHeld([] { return PausedSleepHoldsAStallBeforeItsGuestDeadline(Usleep500, milliseconds(500)); });
        RequireHeld([] { return PausedSleepHoldsAStallBeforeItsGuestDeadline(Nanosleep600, milliseconds(600)); });
        return 0;
    }
    Require(mode == "ordinary");
    RequireHeld([] { return LongSleepWaitsForTheStall(Usleep500, milliseconds(500)); });
    RequireHeld(NestedStallsHoldUntilTheLastEnds);
    RequireHeld(SleepEndsWithTheStallOpenAtItsDeadline);
    RequireHeld(SleepWaitsForTheStallOpenAtItsDeadlineWhenALaterOneEnds);
    RequireHeld([] { return LongSleepWaitsForTheStall(Nanosleep600, milliseconds(600)); });
    ShortSleepIsNotHeld();
    LongSleepWithoutAStallReturnsOnTime();
    return 0;
}
