#ifndef CORE_LIBS_PRX_LIBKERNEL_TIME_INCLUDE_TIME_HPP
#define CORE_LIBS_PRX_LIBKERNEL_TIME_INCLUDE_TIME_HPP

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <type_traits>
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#ifdef APS5_MQUEUE_TESTING
using RealtimeClockHookForTesting = int (*)(KernelTimespec*);
#endif

struct KernelGuestInstant {
    std::uint64_t processTime = 0;
    std::uint64_t processTimeCounter = 0;
    std::uint64_t tsc = 0;
};

extern "C" {

    std::uint64_t APS5_VABI sceKernelGetProcessTime();
    std::uint64_t APS5_VABI sceKernelGetProcessTimeCounter();
    std::uint64_t APS5_VABI sceKernelGetProcessTimeCounterFrequency();
    std::uint64_t APS5_VABI sceKernelGetTscFrequency();
    std::uint64_t APS5_VABI HostTscFrequency_nid_no_patch();
    int APS5_VABI sceKernelUsleep_nid_postfix(KernelUseconds microseconds);
    int APS5_VABI sceKernelNanosleep(const KernelTimespec* rqtp, KernelTimespec* rmtp);
    int APS5_VABI nanosleep_nid_postfix(const KernelTimespec* rqtp, KernelTimespec* rmtp);
    int APS5_VABI clock_gettime_nid_postfix(int clockId, KernelTimespec* tp);
    int APS5_VABI clock_getres_nid_postfix(int clockId, KernelTimespec* res);
#ifdef _WIN32
    int APS5_VABI ClockTimeWin32ErrorToGuestErrno_nid_no_patch(std::uint32_t error);
    bool HostThreadCpuNanos_nid_no_patch(void* thread, std::uint64_t* nanos);
#elif defined(__APPLE__)
    bool HostMachThreadCpuNanos_nid_no_patch(unsigned int thread, std::uint64_t* nanos);
#endif
    int APS5_VABI gettimeofday_nid_postfix(KernelTimeval* tv, KernelTimezone* tz);
    void SetGuestTimezone_nid_no_patch(std::int32_t minutesWest, std::int32_t daylightTime);
    void ResetGuestTimezone_nid_no_patch();
    bool StoredGuestTimezone_nid_no_patch(std::int32_t* minutesEast, std::int32_t* daylightMinutes);
#ifdef APS5_MQUEUE_TESTING
    void SetRealtimeClockHookForTesting(RealtimeClockHookForTesting hook);
#endif
#ifdef APS5_SLEEP_HOLD_TESTING
    std::uint64_t HeldGuestSleepsForTesting();
    std::uint64_t GuestSleepHoldEntriesForTesting();
    std::uint64_t HoldingGuestSleepsForTesting();
    std::uint64_t ChainHoldingGuestSleepsForTesting();
    void SetBeforeGuestSleepWatchHookForTesting(void (*hook)());
    std::uint64_t LastHeldSleepPausedCreditForTesting();
    bool GuestSleepWatchesLinkedForTesting();
    std::uint64_t GuestClockResumeWaitersForTesting();
    void SetGuestSleepWatchHooksForTesting(void (*locked)(), void (*teardown)());
#endif

    bool KernelGuestClockPauseEnabled_nid_no_patch();
    void KernelPauseGuestClock_nid_no_patch();
    bool KernelPauseGuestClockForPipeline_nid_no_patch();
    void KernelResumeGuestClock_nid_no_patch();
    void KernelResumeGuestClockForPipeline_nid_no_patch();
    std::uint64_t KernelGuestClockNanos_nid_no_patch();
    std::uint64_t KernelGuestClockNanosAt_nid_no_patch(std::int64_t steadyNanos);
    std::uint64_t KernelGuestClockPausedNanos_nid_no_patch();
    void KernelGuestInstantAt_nid_no_patch(std::uint64_t guestClockNanos, KernelGuestInstant* instant);
    std::uint64_t KernelGuestClockPauseGeneration_nid_no_patch();
    void KernelWaitGuestClockResume_nid_no_patch(std::uint64_t generation, std::uint64_t deadline, bool cancellable);
    void KernelSetGuestSleepObserverForTests_nid_no_patch(void (*observer)(bool wokeAfterPause));
    void KernelNotifyGuestSleepObserver_nid_no_patch(bool wokeAfterPause);
    std::uint64_t KernelBeginHostStall_nid_no_patch();
    void KernelEndHostStall_nid_no_patch(std::uint64_t stall);

    // Debug aid: APS5_TRACE_WAITS=1 aggregates blocking waits (event flags, semaphores, condition
    // variables, event queues) per guest call site and prints the sites that wait longest every 3 s,
    // with their timeout rate; a site that times out once per frame is a lost wake-up.
    void KernelTraceWait_nid_postfix(const char* kind, const void* caller, std::uint64_t waitedNanos, bool timedOut);
    void KernelAgeWaitTraceForTests_nid_no_patch(std::uint64_t nanos);

}

constexpr std::uint64_t TicksFromNanos(std::uint64_t nanos, std::uint64_t frequency) {
    constexpr std::uint64_t secondNanos = 1000000000ULL;
    const std::uint64_t rest = nanos % secondNanos;
    return nanos / secondNanos * frequency + rest * (frequency / secondNanos) + rest * (frequency % secondNanos) / secondNanos;
}

inline bool KernelTraceWaitEnabled() {
    static const bool enabled = std::getenv("APS5_TRACE_WAITS") != nullptr;
    return enabled;
}

template <class TSleep>
bool SleepEndedByWake(TSleep& sleep, std::uint64_t nanos) {
    if constexpr (std::is_same_v<std::invoke_result_t<TSleep&, std::uint64_t>, bool>) {
        return sleep(nanos);
    } else {
        sleep(nanos);
        return false;
    }
}

template <class TSleep>
void SleepGuestToDeadline(std::uint64_t target, std::uint64_t remaining, std::uint64_t pausedBefore, bool cancellable, TSleep sleep) {
    bool held = false;
    for (;;) {
        if (SleepEndedByWake(sleep, remaining)) return;
        if (KernelGuestClockPausedNanos_nid_no_patch() != pausedBefore) {
            held = true;
            KernelNotifyGuestSleepObserver_nid_no_patch(true);
            const auto generation = KernelGuestClockPauseGeneration_nid_no_patch();
            if (KernelGuestClockNanos_nid_no_patch() >= target) return;
            KernelWaitGuestClockResume_nid_no_patch(generation, target, cancellable);
            pausedBefore = KernelGuestClockPausedNanos_nid_no_patch();
        } else if (!held) {
            return;
        }
        const auto now = KernelGuestClockNanos_nid_no_patch();
        if (now >= target) return;
        remaining = target - now;
    }
}

template <class TSleep>
void SleepGuestNanos(std::uint64_t nanos, bool cancellable, TSleep sleep) {
    if (nanos == 0 || !KernelGuestClockPauseEnabled_nid_no_patch()) {
        sleep(nanos);
        return;
    }
    KernelNotifyGuestSleepObserver_nid_no_patch(false);
    const auto pausedBefore = KernelGuestClockPausedNanos_nid_no_patch();
    const auto start = KernelGuestClockNanos_nid_no_patch();
    SleepGuestToDeadline(start + std::min(nanos, UINT64_MAX - start), nanos, pausedBefore, cancellable, sleep);
}

template <class TSleep>
void SleepGuestUntil(std::uint64_t deadline, bool cancellable, TSleep sleep) {
    const auto remainingAt = [deadline](std::uint64_t now) { return deadline > now ? deadline - now : 0; };
    if (!KernelGuestClockPauseEnabled_nid_no_patch()) {
        sleep(remainingAt(KernelGuestClockNanos_nid_no_patch()));
        return;
    }
    KernelNotifyGuestSleepObserver_nid_no_patch(false);
    const auto pausedBefore = KernelGuestClockPausedNanos_nid_no_patch();
    SleepGuestToDeadline(deadline, remainingAt(KernelGuestClockNanos_nid_no_patch()), pausedBefore, cancellable, sleep);
}

#endif
