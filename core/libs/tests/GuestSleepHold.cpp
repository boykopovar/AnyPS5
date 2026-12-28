#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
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

static void WaitForHoldEntry(std::uint64_t previousEntries) {
    const auto start = Clock::now();
    while (GuestSleepHoldEntriesForTesting() == previousEntries) {
        Require(Since(start) < milliseconds(5000));
        std::this_thread::sleep_for(milliseconds(5));
    }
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

static std::atomic<int> lateSleepPhase{0};
static std::uint64_t lateSleepEntryNanos = 0;

static void HoldLateSleeper(bool wokeAfterPause) {
    if (!wokeAfterPause) {
        if (lateSleepPhase.load() != 0) return;
        lateSleepEntryNanos = KernelGuestClockNanos_nid_no_patch();
        lateSleepPhase.store(1);
        return;
    }
    int entered = 1;
    if (!lateSleepPhase.compare_exchange_strong(entered, 2)) return;
    Require(WaitUntilTrue([] { return lateSleepPhase.load() == 3; }, milliseconds(10000)));
}

static void PauseGuestClockFor(milliseconds length) {
    KernelPauseGuestClock_nid_no_patch();
    std::this_thread::sleep_for(length);
    KernelResumeGuestClock_nid_no_patch();
}

static void DeadlineBeforeTheDelayedPauseIsNotCredited() {
    for (int tries = 0; tries < 3; ++tries) {
        const auto start = Clock::now();
        Sleeper sleeper(Usleep500);
        std::this_thread::sleep_for(milliseconds(430));
        Require(KernelPauseGuestClockForPipeline_nid_no_patch());
        const bool armedInTime = Since(start) < milliseconds(480);
        std::this_thread::sleep_for(milliseconds(400));
        const bool returned = sleeper.done.load();
        KernelResumeGuestClockForPipeline_nid_no_patch();
        Require(WaitFor(sleeper.done, milliseconds(5000)));
        if (!armedInTime) continue;
        Require(returned);
        Require(LastHeldSleepPausedCreditForTesting() == 0);
        return;
    }
    std::abort();
}

static void ImmediatePauseBeforeTheDeadlineIsCredited() {
    for (int tries = 0; tries < 3; ++tries) {
        const auto start = Clock::now();
        Sleeper sleeper(Usleep500);
        std::this_thread::sleep_for(milliseconds(430));
        Require(KernelPauseGuestClockForPipeline_nid_no_patch());
        KernelPauseGuestClock_nid_no_patch();
        const bool pausedInTime = Since(start) < milliseconds(480);
        std::this_thread::sleep_for(milliseconds(300));
        const bool returned = sleeper.done.load();
        KernelResumeGuestClock_nid_no_patch();
        KernelResumeGuestClockForPipeline_nid_no_patch();
        Require(WaitFor(sleeper.done, milliseconds(5000)));
        if (!pausedInTime) continue;
        Require(!returned);
        Require(LastHeldSleepPausedCreditForTesting() >= 290000000ULL);
        return;
    }
    std::abort();
}

static void ShortPipelineWaitKeepsTheCreditOfALaterPause() {
    for (int tries = 0; tries < 3; ++tries) {
        const auto start = Clock::now();
        Sleeper sleeper(Usleep500);
        std::this_thread::sleep_for(milliseconds(430));
        Require(KernelPauseGuestClockForPipeline_nid_no_patch());
        std::this_thread::sleep_for(milliseconds(10));
        KernelResumeGuestClockForPipeline_nid_no_patch();
        KernelPauseGuestClock_nid_no_patch();
        const bool pausedInTime = Since(start) < milliseconds(480);
        std::this_thread::sleep_for(milliseconds(300));
        const bool returned = sleeper.done.load();
        KernelResumeGuestClock_nid_no_patch();
        Require(WaitFor(sleeper.done, milliseconds(5000)));
        if (!pausedInTime) continue;
        Require(!returned);
        Require(LastHeldSleepPausedCreditForTesting() >= 290000000ULL);
        return;
    }
    std::abort();
}

static void ReleaseLateSleeper() {
    lateSleepPhase.store(3);
    KernelSetGuestSleepObserverForTests_nid_no_patch(nullptr);
}

static Outcome PauseAfterTheGuestDeadlineLeavesTheChainLimit() {
    const auto heldBefore = HeldGuestSleepsForTesting();
    lateSleepPhase.store(0);
    KernelSetGuestSleepObserverForTests_nid_no_patch(&HoldLateSleeper);
    const auto earliestDeadline = std::chrono::nanoseconds(KernelGuestClockNanos_nid_no_patch()) + milliseconds(500);
    Sleeper sleeper(Usleep500);
    if (!WaitUntilTrue([] { return lateSleepPhase.load() >= 1; }, milliseconds(5000))) {
        ReleaseLateSleeper();
        return Outcome::StartedLate;
    }
    const auto latestDeadline = std::chrono::nanoseconds(lateSleepEntryNanos) + milliseconds(500);
    std::this_thread::sleep_for(milliseconds(100));
    const auto firstPause = std::chrono::nanoseconds(KernelGuestClockNanos_nid_no_patch());
    PauseGuestClockFor(milliseconds(200));
    if (firstPause + milliseconds(100) >= earliestDeadline || !WaitUntilTrue([] { return lateSleepPhase.load() == 2; }, milliseconds(5000))) {
        ReleaseLateSleeper();
        Require(WaitFor(sleeper.done, milliseconds(5000)));
        return Outcome::StartedLate;
    }
    Require(WaitUntilTrue([&] { return std::chrono::nanoseconds(KernelGuestClockNanos_nid_no_patch()) >= latestDeadline + milliseconds(20); }, milliseconds(5000)));
    const auto stall = KernelBeginHostStall_nid_no_patch();
    std::this_thread::sleep_for(milliseconds(10));
    PauseGuestClockFor(milliseconds(600));
    ReleaseLateSleeper();
    const bool woke = WaitFor(sleeper.done, milliseconds(7000));
    KernelEndHostStall_nid_no_patch(stall);
    Require(WaitFor(sleeper.done, milliseconds(5000)));
    if (HeldGuestSleepsForTesting() == heldBefore) return Outcome::StartedLate;
    const auto slept = sleeper.ended - sleeper.began;
    return woke && slept >= milliseconds(4650) && slept < milliseconds(5000) ? Outcome::Held : Outcome::Released;
}

static std::atomic<int> watchPhase{0};
static std::uint64_t watchEntryNanos = 0;

static void HoldBeforeTheWatch() {
    if (watchPhase.load() != 0) return;
    watchEntryNanos = KernelGuestClockNanos_nid_no_patch();
    watchPhase.store(1);
    Require(WaitUntilTrue([] { return watchPhase.load() == 2; }, milliseconds(10000)));
}

static void PauseBeforeTheWatchIsNotCredited() {
    watchPhase.store(0);
    SetBeforeGuestSleepWatchHookForTesting(&HoldBeforeTheWatch);
    Sleeper sleeper(Usleep500);
    Require(WaitUntilTrue([] { return watchPhase.load() == 1; }, milliseconds(5000)));
    SetBeforeGuestSleepWatchHookForTesting(nullptr);
    const auto entered = std::chrono::nanoseconds(watchEntryNanos);
    Require(WaitUntilTrue([&] { return std::chrono::nanoseconds(KernelGuestClockNanos_nid_no_patch()) >= entered + milliseconds(520); }, milliseconds(5000)));
    PauseGuestClockFor(milliseconds(600));
    watchPhase.store(2);
    Require(WaitFor(sleeper.done, milliseconds(5000)));
    Require(LastHeldSleepPausedCreditForTesting() < 300000000ULL);
}

static constexpr int GuestSigUsr1 = 30;
static void* const HANDLER_EXIT = reinterpret_cast<void*>(std::uintptr_t{7});
static std::atomic<bool> handlerSawWatch{false};
static std::atomic<Pthread> exitingWorker{nullptr};

static void* APS5_VABI LongSleepWorker(void* seconds) {
    cancelSleepStarted.store(true);
    KernelTimespec request{};
    request.tv_sec = static_cast<decltype(request.tv_sec)>(reinterpret_cast<std::uintptr_t>(seconds));
    nanosleep_nid_postfix(&request, nullptr);
    return nullptr;
}

static void* APS5_VABI KernelSleepWorker(void* seconds) {
    cancelSleepStarted.store(true);
    sceKernelUsleep_nid_postfix(static_cast<KernelUseconds>(reinterpret_cast<std::uintptr_t>(seconds) * 1000000));
    return nullptr;
}

static void* APS5_VABI HalfSecondSleepWorker(void*) {
    exitingWorker.store(scePthreadSelf());
    cancelSleepStarted.store(true);
    sceKernelUsleep_nid_postfix(500000);
    return nullptr;
}

static void APS5_VABI ExitFromHandler(int, void*) {
    handlerSawWatch.store(GuestSleepWatchesLinkedForTesting());
    scePthreadExit(HANDLER_EXIT);
}

static void ExitTheWorkerHere() {
    if (exitingWorker.load() == scePthreadSelf()) scePthreadExit(HANDLER_EXIT);
}

static void RaiseOnTheWorkerHere() {
    const auto worker = exitingWorker.load();
    if (worker == scePthreadSelf()) Require(sceKernelRaiseException(worker, GuestSigUsr1) == 0);
}

static Pthread StartLinkedSleeper(void* (APS5_VABI* entry)(void*), std::uintptr_t seconds) {
    cancelSleepStarted.store(false);
    handlerSawWatch.store(false);
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, entry, reinterpret_cast<void*>(seconds), "sleep_watch_exit") == 0);
    Require(WaitFor(cancelSleepStarted, milliseconds(5000)));
    return thread;
}

static milliseconds JoinFrom(Clock::time_point start, Pthread thread, void* expected) {
    KernelTimespec limit{};
    Require(clock_gettime_nid_postfix(0, &limit) == 0);
    limit.tv_sec += 5;
    void* result = nullptr;
    Require(pthread_timedjoin_np_nid_postfix(thread, &result, &limit) == 0);
    Require(result == expected);
    return Since(start);
}

static void RequireNoSleepStateLeft() {
    Require(!GuestSleepWatchesLinkedForTesting() && HoldingGuestSleepsForTesting() == 0 && ChainHoldingGuestSleepsForTesting() == 0 && GuestClockResumeWaitersForTesting() == 0);
    Sleeper sleeper(Usleep500);
    Require(WaitFor(sleeper.done, milliseconds(5000)));
    PauseGuestClockFor(milliseconds(50));
    Require(!GuestSleepWatchesLinkedForTesting());
}

static void CancelBeforeTheDeadlineUnlinksTheWatch() {
    const auto thread = StartLinkedSleeper(LongSleepWorker, 10);
    Require(WaitUntilTrue([] { return GuestSleepWatchesLinkedForTesting(); }, milliseconds(5000)));
    const auto cancelled = Clock::now();
    Require(scePthreadCancel(thread) == 0);
    Require(JoinFrom(cancelled, thread, CANCELED) < milliseconds(2000));
    RequireNoSleepStateLeft();
}

static void CancelInTheResumeWaitUnlinksTheWatch() {
    KernelPauseGuestClock_nid_no_patch();
    const auto thread = StartLinkedSleeper(LongSleepWorker, 1);
    const bool blocked = WaitUntilTrue([] { return GuestClockResumeWaitersForTesting() == 1; }, milliseconds(5000));
    const auto cancelled = Clock::now();
    Require(scePthreadCancel(thread) == 0);
    const auto took = JoinFrom(cancelled, thread, CANCELED);
    KernelResumeGuestClock_nid_no_patch();
    Require(blocked && took < milliseconds(2000));
    RequireNoSleepStateLeft();
}

static void RaiseAnExitWhen(Pthread thread, const std::function<bool()>& inside) {
    Require(WaitUntilTrue(inside, milliseconds(5000)));
    const auto raised = Clock::now();
    Require(sceKernelRaiseException(thread, GuestSigUsr1) == 0);
    Require(JoinFrom(raised, thread, HANDLER_EXIT) < milliseconds(2000));
    Require(handlerSawWatch.load());
}

static void HandlerExitUnlinksTheWatch() {
    const auto thread = StartLinkedSleeper(KernelSleepWorker, 10);
    RaiseAnExitWhen(thread, [] { return GuestSleepWatchesLinkedForTesting(); });
    RequireNoSleepStateLeft();
}

static void HandlerExitInTheResumeWaitReleasesTheSleep() {
#ifndef _WIN32
    KernelPauseGuestClock_nid_no_patch();
    const auto thread = StartLinkedSleeper(LongSleepWorker, 1);
    RaiseAnExitWhen(thread, [] { return GuestClockResumeWaitersForTesting() == 1; });
    KernelResumeGuestClock_nid_no_patch();
    RequireNoSleepStateLeft();
#endif
}

static void HandlerExitInTheStallHoldReleasesTheSleep() {
#ifndef _WIN32
    const auto stall = KernelBeginHostStall_nid_no_patch();
    const auto thread = StartLinkedSleeper(KernelSleepWorker, 1);
    RaiseAnExitWhen(thread, [] { return HoldingGuestSleepsForTesting() == 1; });
    KernelEndHostStall_nid_no_patch(stall);
    RequireNoSleepStateLeft();
#endif
}

static void ExitAfterTheExitHandlerIsRemovedFindsTheWatchUnlinked() {
    cancelSleepStarted.store(false);
    Pthread thread = nullptr;
    SetGuestSleepWatchHooksForTesting(nullptr, &ExitTheWorkerHere);
    Require(scePthreadCreate(&thread, nullptr, HalfSecondSleepWorker, nullptr, "sleep_watch_teardown") == 0);
    const auto started = Clock::now();
    const auto took = JoinFrom(started, thread, HANDLER_EXIT);
    SetGuestSleepWatchHooksForTesting(nullptr, nullptr);
    exitingWorker.store(nullptr);
    Require(took < milliseconds(3000));
    RequireNoSleepStateLeft();
}

static void RaiseUnderThePauseLockIsDeferred() {
#ifndef _WIN32
    cancelSleepStarted.store(false);
    handlerSawWatch.store(false);
    Pthread thread = nullptr;
    SetGuestSleepWatchHooksForTesting(&RaiseOnTheWorkerHere, nullptr);
    Require(scePthreadCreate(&thread, nullptr, HalfSecondSleepWorker, nullptr, "sleep_watch_locked") == 0);
    const auto started = Clock::now();
    const auto took = JoinFrom(started, thread, HANDLER_EXIT);
    SetGuestSleepWatchHooksForTesting(nullptr, nullptr);
    exitingWorker.store(nullptr);
    Require(took < milliseconds(3000) && handlerSawWatch.load());
    RequireNoSleepStateLeft();
#endif
}

static void ExitsInsideHeldSleepsLeaveNothingBehind(bool paused) {
    Require(sceKernelInstallExceptionHandler(GuestSigUsr1, reinterpret_cast<void*>(&ExitFromHandler)) == 0);
    HandlerExitUnlinksTheWatch();
    HandlerExitInTheStallHoldReleasesTheSleep();
    if (paused) HandlerExitInTheResumeWaitReleasesTheSleep();
    ExitAfterTheExitHandlerIsRemovedFindsTheWatchUnlinked();
    RaiseUnderThePauseLockIsDeferred();
    Require(sceKernelRemoveExceptionHandler(GuestSigUsr1) == 0);
}

int main(int argc, char** argv) {
    Require(argc == 2);
    const std::string_view mode = argv[1];
    Require((std::getenv("APS5_SLEEP_HOLD") == nullptr) == (mode == "default"));
    if (mode == "default") {
        LongSleepReturnsDuringAStallByDefault();
        return 0;
    }
    Require(KernelGuestClockPauseEnabled_nid_no_patch() == (mode == "paused" || mode == "delayed"));
    if (mode == "delayed") {
        DeadlineBeforeTheDelayedPauseIsNotCredited();
        ImmediatePauseBeforeTheDeadlineIsCredited();
        ShortPipelineWaitKeepsTheCreditOfALaterPause();
        return 0;
    }
    if (mode == "paused") {
        RequireHeld([] { return PausedSleepHoldsAStallBeforeItsGuestDeadline(Usleep500, milliseconds(500)); });
        RequireHeld([] { return PausedSleepHoldsAStallBeforeItsGuestDeadline(Nanosleep600, milliseconds(600)); });
        RequireHeld(PauseAfterTheGuestDeadlineLeavesTheChainLimit);
        PauseBeforeTheWatchIsNotCredited();
        CancelBeforeTheDeadlineUnlinksTheWatch();
        CancelInTheResumeWaitUnlinksTheWatch();
        ExitsInsideHeldSleepsLeaveNothingBehind(true);
        return 0;
    }
    Require(mode == "ordinary");
    RequireHeld([] { return LongSleepWaitsForTheStall(Usleep500, milliseconds(500)); });
    RequireHeld(NestedStallsHoldUntilTheLastEnds);
    RequireHeld(LaterStallHoldsTheSleepUntilTheChainLimit);
    RequireHeld(SleepWaitsForTheStallOpenAtItsDeadlineWhenALaterOneEnds);
    RequireHeld([] { return LongSleepWaitsForTheStall(Nanosleep600, milliseconds(600)); });
    RequireHeld(ChainOfShortStallsHoldsTheSleep);
    CancelEndsAHeldSleep();
    CancelEndsASleepTheChainHolds();
    CancelBeforeTheDeadlineUnlinksTheWatch();
    ExitsInsideHeldSleepsLeaveNothingBehind(false);
    ShortSleepIsNotHeld();
    LongSleepWithoutAStallReturnsOnTime();
    return 0;
}
