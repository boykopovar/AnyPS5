#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/Time/include/SleepWake.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <source_location>
#include <string_view>
#include <thread>

static void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "FAIL: %s:%u\n", location.function_name(), static_cast<unsigned>(location.line()));
    std::abort();
}

using Clock = std::chrono::steady_clock;

static constexpr std::uint64_t Millisecond = 1000000ULL;

static std::uint64_t GuestNanos() {
    return KernelGuestClockNanos_nid_no_patch();
}

static std::uint64_t RealNanos(Clock::duration duration) {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(duration).count());
}

static std::uint64_t ClockNanos(int clockId) {
    KernelTimespec time{};
    Require(clock_gettime_nid_postfix(clockId, &time) == 0);
    return static_cast<std::uint64_t>(time.tv_sec) * 1000000000ULL + static_cast<std::uint64_t>(time.tv_nsec);
}

static std::uint64_t MonotonicNanos() {
    return ClockNanos(4);
}

static std::uint64_t ProcessElapsedNanos() {
    return ClockNanos(15);
}

static bool SameMonotonicTimeDomain() {
#ifdef _WIN32
    return true;
#else
    const char* scale = std::getenv("APS5_TIME_SCALE");
    return scale == nullptr || std::strtod(scale, nullptr) == 1.0;
#endif
}

static void PausedTimeIsNotCounted() {
    const auto before = sceKernelGetProcessTime();
    KernelPauseGuestClock_nid_no_patch();
    KernelPauseGuestClock_nid_no_patch();
    const auto paused = sceKernelGetProcessTime();
    const auto pausedNanos = MonotonicNanos();
    const auto pausedTsc = sceKernelReadTsc();
    Require(paused >= before);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    KernelResumeGuestClock_nid_no_patch();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Require(sceKernelGetProcessTime() == paused);
    Require(MonotonicNanos() == pausedNanos);
    Require(sceKernelReadTsc() == pausedTsc);
    KernelResumeGuestClock_nid_no_patch();
    const auto resumed = sceKernelGetProcessTime();
    const auto resumedTsc = sceKernelReadTsc();
    const auto frequency = sceKernelGetTscFrequency();
    Require(resumed >= paused);
    Require(resumedTsc >= pausedTsc);
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    Require(sceKernelGetProcessTime() - resumed >= 15000);
    Require((sceKernelReadTsc() - resumedTsc) * 1000000 / frequency >= 15000);
    KernelResumeGuestClock_nid_no_patch();
    const auto unbalanced = sceKernelGetProcessTime();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    Require(sceKernelGetProcessTime() > unbalanced);
}

static void AnEarlierInstantLeavesOutOnlyThePausesBeforeIt() {
    constexpr std::uint64_t Tolerance = 5 * Millisecond;
    constexpr std::chrono::milliseconds Running(20), Paused(60);
    struct Instant {
        Clock::time_point host;
        std::uint64_t guest;
    };
    const auto mark = [] { return Instant{Clock::now(), GuestNanos()}; };
    const auto holds = [&](const Instant& instant) {
        const auto found = KernelGuestClockNanosAt_nid_no_patch(static_cast<std::int64_t>(RealNanos(instant.host.time_since_epoch())));
        return found + Tolerance >= instant.guest && found <= instant.guest + Tolerance;
    };
    const auto beforeBoth = mark();
    std::this_thread::sleep_for(Running);
    KernelPauseGuestClock_nid_no_patch();
    std::this_thread::sleep_for(Paused);
    const auto insideFirst = mark();
    std::this_thread::sleep_for(Paused);
    Require(holds(beforeBoth) && holds(insideFirst));
    KernelResumeGuestClock_nid_no_patch();
    Require(holds(beforeBoth) && holds(insideFirst));
    std::this_thread::sleep_for(Running);
    const auto between = mark();
    std::this_thread::sleep_for(Running);
    KernelPauseGuestClock_nid_no_patch();
    std::this_thread::sleep_for(Paused);
    KernelResumeGuestClock_nid_no_patch();
    Require(holds(beforeBoth) && holds(insideFirst) && holds(between) && holds(mark()));
}

static void ClockStaysMonotonicWhileToggled() {
    std::atomic<bool> stop{false};
    std::atomic<bool> backwards{false};
    std::thread reader([&] {
        auto last = MonotonicNanos();
        auto lastTsc = sceKernelReadTsc();
        while (!stop.load()) {
            const auto now = MonotonicNanos();
            const auto nowTsc = sceKernelReadTsc();
            if (now < last || nowTsc < lastTsc) backwards.store(true);
            last = now;
            lastTsc = nowTsc;
        }
    });
    for (unsigned i = 0; i < 2000; ++i) {
        KernelPauseGuestClock_nid_no_patch();
        std::this_thread::yield();
        KernelResumeGuestClock_nid_no_patch();
    }
    stop.store(true);
    reader.join();
    Require(!backwards.load());
}

static void ProcessElapsedClockFollowsThePause() {
    KernelPauseGuestClock_nid_no_patch();
    const auto elapsed = ProcessElapsedNanos();
    Require(sceKernelGetProcessTime() == elapsed / 1000);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    Require(ProcessElapsedNanos() == elapsed);
    KernelResumeGuestClock_nid_no_patch();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const auto before = sceKernelGetProcessTime();
    const auto resumed = ProcessElapsedNanos();
    const auto after = sceKernelGetProcessTime();
    Require(resumed > elapsed);
    const auto resumedMicros = resumed / 1000;
    Require(before <= resumedMicros && resumedMicros <= after);
}

static void SleepWithoutPauseTakesRealTime() {
    const auto before = KernelGuestClockPausedNanos_nid_no_patch();
    const auto start = Clock::now();
    Require(sceKernelUsleep_nid_postfix(50000) == 0);
    Require(RealNanos(Clock::now() - start) >= 50 * Millisecond);
    Require(KernelGuestClockPausedNanos_nid_no_patch() == before);
}

static constexpr std::uint64_t NotSleeping = UINT64_MAX;

static std::atomic<std::uint64_t> sleepEntry{NotSleeping};
static std::atomic<bool> wokeAfterPause{false};

static void ObserveSleep(bool woke) {
    if (woke) {
        wokeAfterPause.store(true);
        return;
    }
    std::uint64_t expected = NotSleeping;
    sleepEntry.compare_exchange_strong(expected, GuestNanos());
}

static void* APS5_VABI CancellableSleepWorker(void*) {
    usleep_nid_postfix(20000);
    return nullptr;
}

static void* APS5_VABI CompleteUsleepWorker(void*) {
    sceKernelUsleep_nid_postfix(20000);
    return nullptr;
}

static void* APS5_VABI CompleteNanosleepWorker(void*) {
    const KernelTimespec request{0, 20000000};
    sceKernelNanosleep(&request, nullptr);
    return nullptr;
}

static void CancelSleepDuringPause(PthreadEntry entry, bool cancelBeforeResume) {
    sleepEntry.store(NotSleeping);
    wokeAfterPause.store(false);
    Pthread worker = nullptr;
    KernelPauseGuestClock_nid_no_patch();
    KernelSetGuestSleepObserverForTests_nid_no_patch(&ObserveSleep);
    Require(pthread_create_nid_postfix(&worker, nullptr, entry, nullptr) == 0);
    const auto observeDeadline = Clock::now() + std::chrono::seconds(2);
    while (!wokeAfterPause.load() && Clock::now() < observeDeadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const bool waitingForResume = wokeAfterPause.load();
    Require(pthread_cancel_nid_postfix(worker) == 0);
    KernelTimespec deadline{};
    Require(clock_gettime_nid_postfix(0, &deadline) == 0);
    ++deadline.tv_sec;
    void* result = nullptr;
    const int joined = pthread_timedjoin_np_nid_postfix(worker, &result, &deadline);
    KernelResumeGuestClock_nid_no_patch();
    KernelSetGuestSleepObserverForTests_nid_no_patch(nullptr);
    if (joined != 0) Require(pthread_join_nid_postfix(worker, &result) == 0);
    Require(waitingForResume && (joined == 0) == cancelBeforeResume && result == reinterpret_cast<void*>(std::uintptr_t{1}));
}

static void CancelSleepBeforeClockResumes() {
    CancelSleepDuringPause(CancellableSleepWorker, true);
}

static void CancelledKernelSleepsWaitForTheClockResume() {
    CancelSleepDuringPause(CompleteUsleepWorker, false);
    CancelSleepDuringPause(CompleteNanosleepWorker, false);
}

template <class TSleep>
static bool SleepWhilePauserRunsOnce(TSleep sleep, std::uint64_t requested, std::uint64_t pauseNanos) {
    sleepEntry.store(NotSleeping);
    wokeAfterPause.store(false);
    std::atomic<bool> returned{false};
    std::uint64_t pausedAt = NotSleeping;
    std::uint64_t enteredAt = NotSleeping;
    Clock::time_point resumingAt;
    std::thread pauser([&] {
        while ((enteredAt = sleepEntry.load()) == NotSleeping) {
            if (returned.load()) return;
            std::this_thread::yield();
        }
        while (GuestNanos() < enteredAt + requested / 4) std::this_thread::yield();
        KernelPauseGuestClock_nid_no_patch();
        pausedAt = GuestNanos();
        while (!wokeAfterPause.load() && !returned.load()) std::this_thread::yield();
        std::this_thread::sleep_for(std::chrono::nanoseconds(pauseNanos));
        resumingAt = Clock::now();
        KernelResumeGuestClock_nid_no_patch();
    });
    const auto guestStart = GuestNanos();
    const auto start = Clock::now();
    KernelSetGuestSleepObserverForTests_nid_no_patch(&ObserveSleep);
    sleep();
    KernelSetGuestSleepObserverForTests_nid_no_patch(nullptr);
    const auto end = Clock::now();
    const auto guestEnd = GuestNanos();
    returned.store(true);
    pauser.join();
    Require(guestEnd - guestStart >= requested);
    Require(RealNanos(end - start) >= requested);
    if (pausedAt == NotSleeping || pausedAt >= enteredAt + requested) return false;
    Require(wokeAfterPause.load());
    Require(end >= resumingAt);
    return true;
}

template <class TSleep>
static void SleepWhilePauserRuns(TSleep sleep, std::uint64_t requested, std::uint64_t pauseNanos) {
    for (unsigned attempt = 0; !SleepWhilePauserRunsOnce(sleep, requested, pauseNanos); ++attempt) Require(attempt < 4);
}

static void SleepSpanningPauseWaitsOutThePause() {
    SleepWhilePauserRuns([] { Require(sceKernelUsleep_nid_postfix(100000) == 0); }, 100 * Millisecond, 150 * Millisecond);
}

static void NanosleepSpanningPauseWaitsOutThePause() {
    SleepWhilePauserRuns([] {
        const KernelTimespec request{0, 60000000};
        Require(nanosleep_nid_postfix(&request, nullptr) == 0);
    }, 60 * Millisecond, 100 * Millisecond);
}

static void LibcxxSleepForSpanningPauseWaitsOutThePause() {
    SleepWhilePauserRuns([] {
        const std::int64_t nanos = 50 * Millisecond;
        _ZNSt3__111this_thread9sleep_forERKNS_6chrono8durationIxNS_5ratioILl1ELl1000000000EEEEE_nid_postfix(&nanos);
    }, 50 * Millisecond, 200 * Millisecond);
}

static void SleepStartedInNestedPauseWaitsForTheOuterResume() {
    KernelPauseGuestClock_nid_no_patch();
    KernelPauseGuestClock_nid_no_patch();
    const auto held = GuestNanos();
    sleepEntry.store(NotSleeping);
    wokeAfterPause.store(false);
    KernelSetGuestSleepObserverForTests_nid_no_patch(&ObserveSleep);
    std::uint64_t guestStart = 0;
    std::uint64_t guestEnd = 0;
    Clock::time_point end;
    std::thread sleeper([&] {
        guestStart = GuestNanos();
        Require(usleep_nid_postfix(20000) == 0);
        end = Clock::now();
        guestEnd = GuestNanos();
    });
    const auto timeout = Clock::now() + std::chrono::seconds(5);
    while (sleepEntry.load() == NotSleeping || !wokeAfterPause.load()) {
        Require(Clock::now() < timeout);
        std::this_thread::yield();
    }
    Require(sleepEntry.load() == held);
    KernelResumeGuestClock_nid_no_patch();
    Require(GuestNanos() == held);
    const auto resumingAt = Clock::now();
    KernelResumeGuestClock_nid_no_patch();
    sleeper.join();
    KernelSetGuestSleepObserverForTests_nid_no_patch(nullptr);
    Require(end > resumingAt);
    Require(RealNanos(end - resumingAt) >= 20 * Millisecond);
    Require(guestEnd - guestStart >= 20 * Millisecond);
}

static void SpinReal(std::uint64_t nanos) {
    const auto end = Clock::now() + std::chrono::nanoseconds(nanos);
    while (Clock::now() < end) std::this_thread::yield();
}

static void SpinGuest(std::uint64_t nanos) {
    const auto start = GuestNanos();
    while (GuestNanos() - start < nanos) std::this_thread::yield();
}

static void PauseFor(std::uint64_t nanos) {
    KernelPauseGuestClock_nid_no_patch();
    SpinReal(nanos);
    KernelResumeGuestClock_nid_no_patch();
}

static void LongSleepRemainderIgnoresGpuCompletions() {
    constexpr auto remaining = SleepWake::MAX_WAKEABLE_NANOS;
    std::atomic<bool> waking{false};
    std::jthread completer([&](std::stop_token stop) {
        while (!stop.stop_requested()) {
            KernelWakeSleepers_nid_no_patch();
            waking.store(true, std::memory_order_release);
            std::this_thread::yield();
        }
    });
    while (!waking.load(std::memory_order_acquire)) std::this_thread::yield();
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        const auto start = TimedWait::NowNanos();
        SleepWake::Request request{2 * remaining};
        SleepWake::Sleep(remaining, request);
        Require(TimedWait::NowNanos() - start >= remaining);
    }
}

static void PendingCompletionKeepsOriginalWakeEligibility() {
    const auto sleep = [](std::uint64_t nanos, std::uint64_t requestedNanos) {
        SleepWake::Request request{requestedNanos};
        return SleepWake::Sleep(nanos, request);
    };
    KernelNoteGpuSubmit_nid_no_patch();
    KernelWakeSleepers_nid_no_patch();
    Require(sleep(Millisecond, Millisecond));
    Require(!sleep(Millisecond, Millisecond));
    KernelNoteGpuSubmit_nid_no_patch();
    KernelWakeSleepers_nid_no_patch();
    Require(!sleep(Millisecond, 2 * Millisecond));
    constexpr std::uint64_t remainder = 20000;
    KernelNoteGpuSubmit_nid_no_patch();
    KernelWakeSleepers_nid_no_patch();
    Require(sleep(remainder, Millisecond));
#ifdef _WIN32
    KernelNoteGpuSubmit_nid_no_patch();
    KernelWakeSleepers_nid_no_patch();
    Require(!sleep(remainder, remainder));
    KernelNoteGpuSubmit_nid_no_patch();
    KernelWakeSleepers_nid_no_patch();
    Require(sleep(remainder, 50000));
#endif
}

static void SatisfiedSleepDoesNotSleepThePauseAgain() {
    unsigned calls = 0;
    const auto start = GuestNanos();
    SleepGuestNanos(Millisecond, false, [&](std::uint64_t nanos) {
        ++calls;
        SpinGuest(nanos);
        PauseFor(100 * Millisecond);
    });
    Require(calls == 1);
    Require(GuestNanos() - start >= Millisecond);
}

static void WokenSleepReturnsAfterAPause() {
    unsigned calls = 0;
    SleepGuestNanos(100 * Millisecond, false, [&](std::uint64_t) {
        ++calls;
        PauseFor(Millisecond);
        return true;
    });
    Require(calls == 1);
}

template <class TSleep, class TDuringResumeWait>
static std::uint64_t GuestNanosOfSleepHeldPastItsEnd(TSleep sleep, TDuringResumeWait duringResumeWait) {
    sleepEntry.store(NotSleeping);
    wokeAfterPause.store(false);
    KernelPauseGuestClock_nid_no_patch();
    std::thread resumer([&] {
        while (!wokeAfterPause.load()) std::this_thread::yield();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        duringResumeWait();
        KernelResumeGuestClock_nid_no_patch();
    });
    KernelSetGuestSleepObserverForTests_nid_no_patch(&ObserveSleep);
    const auto start = GuestNanos();
    sleep();
    const auto end = GuestNanos();
    KernelSetGuestSleepObserverForTests_nid_no_patch(nullptr);
    resumer.join();
    return end - start;
}

template <class TSleep>
static void CompletionDuringTheResumeWaitEndsTheRetry(TSleep sleep) {
    bool ended = false;
    for (unsigned attempt = 0; attempt < 8 && !ended; ++attempt) {
        KernelNoteGpuSubmit_nid_no_patch();
        ended = GuestNanosOfSleepHeldPastItsEnd(sleep, [] { KernelWakeSleepers_nid_no_patch(); }) < Millisecond;
        const auto next = GuestNanos();
        sleep();
        Require(GuestNanos() - next >= Millisecond);
    }
    Require(ended);
}

template <class TSleep>
static void HeldSleepWithoutACompletionIsFull(TSleep sleep) {
    KernelWakeSleepers_nid_no_patch();
    KernelNoteGpuSubmit_nid_no_patch();
    Require(GuestNanosOfSleepHeldPastItsEnd(sleep, [] {}) >= Millisecond);
}

template <class TSleep>
static void HeldSleepKeepsTheEarlyWakeLimit(TSleep sleep) {
    bool full = false;
    for (unsigned attempt = 0; attempt < 8 && !full; ++attempt) {
        KernelNoteGpuSubmit_nid_no_patch();
        for (unsigned wake = 0; wake < SleepWake::EARLY_WAKES_PER_RUN; ++wake) {
            KernelWakeSleepers_nid_no_patch();
            sleep();
        }
        full = GuestNanosOfSleepHeldPastItsEnd(sleep, [] { KernelWakeSleepers_nid_no_patch(); }) >= Millisecond;
    }
    Require(full);
}

template <class TSleep>
static void CompletionEndsASleepWhileTheClockIsPaused(TSleep sleep) {
    std::atomic<bool> returned{false};
    wokeAfterPause.store(false);
    KernelNoteGpuSubmit_nid_no_patch();
    KernelWakeSleepers_nid_no_patch();
    KernelPauseGuestClock_nid_no_patch();
    std::thread resumer([&] {
        const auto limit = Clock::now() + std::chrono::seconds(5);
        while (!returned.load() && Clock::now() < limit) std::this_thread::yield();
        KernelResumeGuestClock_nid_no_patch();
    });
    KernelSetGuestSleepObserverForTests_nid_no_patch(&ObserveSleep);
    const auto start = GuestNanos();
    sleep();
    const auto end = GuestNanos();
    KernelSetGuestSleepObserverForTests_nid_no_patch(nullptr);
    returned.store(true);
    resumer.join();
    Require(end == start);
    Require(!wokeAfterPause.load());
    const auto next = GuestNanos();
    sleep();
    Require(GuestNanos() - next >= Millisecond);
}

template <class TSleep>
static void ShortSleepKeepsItsCompletionsThroughAHold(TSleep sleep) {
    CompletionEndsASleepWhileTheClockIsPaused(sleep);
    HeldSleepWithoutACompletionIsFull(sleep);
    CompletionDuringTheResumeWaitEndsTheRetry(sleep);
    HeldSleepKeepsTheEarlyWakeLimit(sleep);
}

static void ShortUsleep() {
    Require(sceKernelUsleep_nid_postfix(1000) == 0);
}

static void ShortNanosleep() {
    const KernelTimespec request{0, 1000000};
    Require(nanosleep_nid_postfix(&request, nullptr) == 0);
}

static bool SleepSpanningTwoPausesRetriesAnEarlyWakeOnce() {
    constexpr std::uint64_t requested = 500 * Millisecond;
    unsigned calls = 0;
    std::uint64_t firstEntry = 0;
    std::uint64_t afterFirst = 0;
    std::uint64_t secondEntry = 0;
    std::uint64_t second = 0;
    const auto before = GuestNanos();
    SleepGuestNanos(requested, false, [&](std::uint64_t nanos) {
        switch (++calls) {
        case 1:
            firstEntry = GuestNanos();
            Require(nanos == requested);
            PauseFor(60 * Millisecond);
            PauseFor(60 * Millisecond);
            afterFirst = GuestNanos();
            break;
        case 2:
            secondEntry = GuestNanos();
            second = nanos;
            break;
        default:
            Require(calls == 3 && nanos <= second);
            SpinGuest(nanos);
            break;
        }
    });
    Require(GuestNanos() - before >= requested);
    if (calls < 3) {
        Require(calls == 1 || calls == 2);
        return false;
    }
    Require(calls == 3);
    Require(afterFirst + second <= firstEntry + requested);
    Require(secondEntry + second >= before + requested);
    return true;
}

static void SleepSpanningTwoPausesRetriesAnEarlyWake() {
    for (unsigned attempt = 0; !SleepSpanningTwoPausesRetriesAnEarlyWakeOnce(); ++attempt) Require(attempt < 4);
}

static void ResumeWaitEndsWithTheObservedPause() {
    KernelPauseGuestClock_nid_no_patch();
    const auto first = KernelGuestClockPauseGeneration_nid_no_patch();
    KernelResumeGuestClock_nid_no_patch();
    KernelWaitGuestClockResume_nid_no_patch(first, UINT64_MAX, false);
    KernelPauseGuestClock_nid_no_patch();
    Require(KernelGuestClockPauseGeneration_nid_no_patch() != first);
    KernelWaitGuestClockResume_nid_no_patch(first, UINT64_MAX, false);
    KernelResumeGuestClock_nid_no_patch();
}

static void ResumeWaitEndsAtAPassedDeadline() {
    KernelPauseGuestClock_nid_no_patch();
    const auto generation = KernelGuestClockPauseGeneration_nid_no_patch();
    const auto frozen = GuestNanos();
    KernelWaitGuestClockResume_nid_no_patch(generation, frozen, false);
    Require(GuestNanos() == frozen);
    KernelResumeGuestClock_nid_no_patch();
}

static bool SleepEndsWhenItsDeadlinePassesBetweenTwoPausesOnce() {
    constexpr std::uint64_t requested = 200 * Millisecond;
    std::atomic<bool> firstPaused{false};
    std::atomic<bool> secondSleep{false};
    std::atomic<bool> secondPaused{false};
    std::atomic<bool> done{false};
    std::uint64_t firstEntry = 0;
    bool returnedDuringSecond = false;
    std::thread pauser([&] {
        while (!firstPaused.load()) std::this_thread::yield();
        while (!secondSleep.load() && !done.load()) {
            KernelResumeGuestClock_nid_no_patch();
            KernelPauseGuestClock_nid_no_patch();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        KernelResumeGuestClock_nid_no_patch();
        if (!secondSleep.load()) return;
        while (GuestNanos() < firstEntry + requested) std::this_thread::yield();
        KernelPauseGuestClock_nid_no_patch();
        secondPaused.store(true);
        const auto giveUp = Clock::now() + std::chrono::seconds(5);
        while (!done.load() && Clock::now() < giveUp) std::this_thread::yield();
        returnedDuringSecond = done.load();
        KernelResumeGuestClock_nid_no_patch();
    });
    KernelPauseGuestClock_nid_no_patch();
    const auto before = GuestNanos();
    unsigned calls = 0;
    SleepGuestNanos(requested, false, [&](std::uint64_t) {
        if (++calls != 1) {
            secondSleep.store(true);
            while (!secondPaused.load()) std::this_thread::yield();
            return;
        }
        firstEntry = GuestNanos();
        SpinReal(Millisecond);
        firstPaused.store(true);
    });
    const auto after = GuestNanos();
    done.store(true);
    pauser.join();
    Require(after - before >= requested);
    if (calls == 1) return false;
    Require(calls == 2);
    Require(returnedDuringSecond);
    return true;
}

static void SleepEndsWhenItsDeadlinePassesBetweenTwoPauses() {
    for (unsigned attempt = 0; !SleepEndsWhenItsDeadlinePassesBetweenTwoPausesOnce(); ++attempt) Require(attempt < 4);
}

static void MonotonicClocksAgree() {
    const auto outerStart = MonotonicNanos();
    const auto innerStart = sceKernelGetProcessTime();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const auto innerEnd = sceKernelGetProcessTime();
    const auto outerEnd = MonotonicNanos();
    Require(outerEnd - outerStart + 1000 >= (innerEnd - innerStart) * 1000);
    const auto processStart = sceKernelGetProcessTime();
    const auto monotonicStart = MonotonicNanos();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const auto monotonicEnd = MonotonicNanos();
    const auto processEnd = sceKernelGetProcessTime();
    Require((processEnd - processStart + 1) * 1000 >= monotonicEnd - monotonicStart);
}

static void DisabledPauseKeepsRealTime() {
    const auto nanos = MonotonicNanos();
    const auto elapsed = ProcessElapsedNanos();
    const auto tsc = sceKernelReadTsc();
    KernelPauseGuestClock_nid_no_patch();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Require(MonotonicNanos() > nanos);
    Require(ProcessElapsedNanos() - elapsed >= 15 * Millisecond);
    Require(sceKernelReadTsc() > tsc);
    KernelResumeGuestClock_nid_no_patch();
    Require(KernelGuestClockPausedNanos_nid_no_patch() == 0);
    const auto start = Clock::now();
    Require(sceKernelUsleep_nid_postfix(20000) == 0);
    Require(RealNanos(Clock::now() - start) >= 20 * Millisecond);
    const std::int64_t sleepNanos = 20 * Millisecond;
    const auto libcxxStart = Clock::now();
    _ZNSt3__111this_thread9sleep_forERKNS_6chrono8durationIxNS_5ratioILl1ELl1000000000EEEEE_nid_postfix(&sleepNanos);
    Require(RealNanos(Clock::now() - libcxxStart) >= 20 * Millisecond);
}

int main(int argc, char** argv) {
    Require(argc == 2);
    const std::string_view expected = argv[1];
    Require(expected == "enabled" || expected == "disabled");
    const bool pauseEnabled = KernelGuestClockPauseEnabled_nid_no_patch();
    Require(pauseEnabled == (expected == "enabled"));
    if (SameMonotonicTimeDomain()) MonotonicClocksAgree();
    if (!pauseEnabled) {
        DisabledPauseKeepsRealTime();
        return 0;
    }
    PausedTimeIsNotCounted();
    AnEarlierInstantLeavesOutOnlyThePausesBeforeIt();
    ProcessElapsedClockFollowsThePause();
    ClockStaysMonotonicWhileToggled();
    SleepWithoutPauseTakesRealTime();
    CancelSleepBeforeClockResumes();
    CancelledKernelSleepsWaitForTheClockResume();
    SleepSpanningPauseWaitsOutThePause();
    SleepStartedInNestedPauseWaitsForTheOuterResume();
    NanosleepSpanningPauseWaitsOutThePause();
    LibcxxSleepForSpanningPauseWaitsOutThePause();
    LongSleepRemainderIgnoresGpuCompletions();
    PendingCompletionKeepsOriginalWakeEligibility();
    SatisfiedSleepDoesNotSleepThePauseAgain();
    WokenSleepReturnsAfterAPause();
    ShortSleepKeepsItsCompletionsThroughAHold(&ShortUsleep);
    ShortSleepKeepsItsCompletionsThroughAHold(&ShortNanosleep);
    SleepSpanningTwoPausesRetriesAnEarlyWake();
    ResumeWaitEndsWithTheObservedPause();
    ResumeWaitEndsAtAPassedDeadline();
    SleepEndsWhenItsDeadlinePassesBetweenTwoPauses();
    return 0;
}
