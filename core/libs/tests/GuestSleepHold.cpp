#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <functional>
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

static bool WaitUntilTrue(const std::function<bool()>& ready, milliseconds limit) {
    const auto start = Clock::now();
    while (!ready()) {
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

static Outcome LaterStallHoldsTheSleepUntilTheChainLimit() {
    const auto heldBefore = HeldGuestSleepsForTesting();
    const auto first = KernelBeginHostStall_nid_no_patch();
    Sleeper sleeper(Usleep500);
    std::this_thread::sleep_for(milliseconds(700));
    const auto later = KernelBeginHostStall_nid_no_patch();
    const auto handOver = Clock::now();
    KernelEndHostStall_nid_no_patch(first);
    const bool woke = WaitFor(sleeper.done, milliseconds(7000));
    KernelEndHostStall_nid_no_patch(later);
    Require(WaitFor(sleeper.done, milliseconds(5000)));
    if (HeldGuestSleepsForTesting() == heldBefore || !sleeper.DeadlineBefore(handOver, milliseconds(500))) return Outcome::StartedLate;
    return woke && sleeper.ended - sleeper.began >= milliseconds(4500) && sleeper.ended - sleeper.began < milliseconds(5500) ? Outcome::Held : Outcome::Released;
}

static Clock::time_point RunStallChain(Clock::time_point until, milliseconds length, milliseconds gap) {
    Clock::time_point lastEnd{};
    while (Clock::now() < until) {
        const auto stall = KernelBeginHostStall_nid_no_patch();
        std::this_thread::sleep_for(length);
        lastEnd = Clock::now();
        KernelEndHostStall_nid_no_patch(stall);
        std::this_thread::sleep_for(gap);
    }
    return lastEnd;
}

static Outcome ChainOfShortStallsHoldsTheSleep() {
    const auto heldBefore = HeldGuestSleepsForTesting();
    Sleeper sleeper(Usleep500);
    const auto end = RunStallChain(sleeper.began + milliseconds(2000), milliseconds(60), milliseconds(30));
    Require(WaitFor(sleeper.done, milliseconds(5000)));
    if (HeldGuestSleepsForTesting() == heldBefore) return Outcome::StartedLate;
    return sleeper.ended >= end ? Outcome::Held : Outcome::Released;
}

static Outcome SleepWaitsForTheStallOpenAtItsDeadlineWhenALaterOneEnds() {
    const auto heldBefore = HeldGuestSleepsForTesting();
    const auto first = KernelBeginHostStall_nid_no_patch();
    Sleeper sleeper(Usleep500);
    std::this_thread::sleep_for(milliseconds(2000));
    Clock::time_point opened{};
    std::thread owner([&] {
        const auto later = KernelBeginHostStall_nid_no_patch();
        opened = Clock::now();
        KernelEndHostStall_nid_no_patch(later);
    });
    owner.join();
    std::this_thread::sleep_for(milliseconds(300));
    const auto end = Clock::now();
    KernelEndHostStall_nid_no_patch(first);
    Require(WaitFor(sleeper.done, milliseconds(5000)));
    if (HeldGuestSleepsForTesting() == heldBefore || !sleeper.DeadlineBefore(opened, milliseconds(500))) return Outcome::StartedLate;
    return sleeper.ended >= end ? Outcome::Held : Outcome::Released;
}

static void* const CANCELED = reinterpret_cast<void*>(std::uintptr_t{1});
static std::atomic<bool> cancelSleepStarted{false};

static void* APS5_VABI HeldSleepWorker(void*) {
    cancelSleepStarted.store(true);
    const KernelTimespec request{0, 600000000};
    nanosleep_nid_postfix(&request, nullptr);
    return nullptr;
}

static void CancelEndsAHeldSleep() {
    cancelSleepStarted.store(false);
    const auto stall = KernelBeginHostStall_nid_no_patch();
    std::atomic<bool> joined{false};
    std::atomic<bool> stallEnded{false};
    const auto endStall = [&] { if (!stallEnded.exchange(true)) KernelEndHostStall_nid_no_patch(stall); };
    std::thread backstop([&] {
        WaitFor(joined, milliseconds(10000));
        endStall();
    });
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, HeldSleepWorker, nullptr, "sleep_hold_cancel") == 0);
    Require(WaitFor(cancelSleepStarted, milliseconds(5000)));
    const bool heldPastDeadline = WaitUntilTrue([] { return HoldingGuestSleepsForTesting() == 1; }, milliseconds(5000));
    const auto cancelled = Clock::now();
    Require(scePthreadCancel(thread) == 0);
    void* result = nullptr;
    Require(scePthreadJoin(thread, &result) == 0);
    const auto took = Since(cancelled);
    joined.store(true);
    backstop.join();
    endStall();
    Require(heldPastDeadline && result == CANCELED && took < milliseconds(2000));
}

static void CancelEndsASleepTheChainHolds() {
    cancelSleepStarted.store(false);
    const auto first = KernelBeginHostStall_nid_no_patch();
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, HeldSleepWorker, nullptr, "sleep_chain_cancel") == 0);
    Require(WaitFor(cancelSleepStarted, milliseconds(5000)));
    const bool heldPastDeadline = WaitUntilTrue([] { return HoldingGuestSleepsForTesting() == 1; }, milliseconds(5000));
    const auto later = KernelBeginHostStall_nid_no_patch();
    KernelEndHostStall_nid_no_patch(first);
    const bool chainHolds = WaitUntilTrue([] { return ChainHoldingGuestSleepsForTesting() == 1; }, milliseconds(2000));
    const auto cancelled = Clock::now();
    Require(scePthreadCancel(thread) == 0);
    void* result = nullptr;
    Require(scePthreadJoin(thread, &result) == 0);
    const auto took = Since(cancelled);
    KernelEndHostStall_nid_no_patch(later);
    Require(heldPastDeadline && chainHolds && result == CANCELED && took < milliseconds(2000));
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

int main() {
    if (std::getenv("APS5_SLEEP_HOLD") == nullptr) {
        LongSleepReturnsDuringAStallByDefault();
        return 0;
    }
    RequireHeld([] { return LongSleepWaitsForTheStall(Usleep500, milliseconds(500)); });
    RequireHeld(NestedStallsHoldUntilTheLastEnds);
    RequireHeld(LaterStallHoldsTheSleepUntilTheChainLimit);
    RequireHeld(SleepWaitsForTheStallOpenAtItsDeadlineWhenALaterOneEnds);
    RequireHeld([] { return LongSleepWaitsForTheStall(Nanosleep600, milliseconds(600)); });
    RequireHeld(ChainOfShortStallsHoldsTheSleep);
    CancelEndsAHeldSleep();
    CancelEndsASleepTheChainHolds();
    ShortSleepIsNotHeld();
    LongSleepWithoutAStallReturnsOnTime();
    return 0;
}
