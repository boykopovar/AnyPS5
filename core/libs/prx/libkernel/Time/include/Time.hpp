#ifndef CORE_LIBS_PRX_LIBKERNEL_TIME_INCLUDE_TIME_HPP
#define CORE_LIBS_PRX_LIBKERNEL_TIME_INCLUDE_TIME_HPP

#include <cstdint>
#include <cstdlib>
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#ifdef APS5_MQUEUE_TESTING
using RealtimeClockHookForTesting = int (*)(KernelTimespec*);
#endif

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
    std::uint64_t HoldingGuestSleepsForTesting();
    std::uint64_t ChainHoldingGuestSleepsForTesting();
#endif

    void KernelPauseGuestClock_nid_no_patch();
    void KernelResumeGuestClock_nid_no_patch();
    std::uint64_t KernelBeginHostStall_nid_no_patch();
    void KernelEndHostStall_nid_no_patch(std::uint64_t stall);

    // Debug aid: APS5_TRACE_WAITS=1 aggregates blocking waits (event flags, semaphores, condition
    // variables, event queues) per guest call site and prints the sites that wait longest every 3 s,
    // with their timeout rate; a site that times out once per frame is a lost wake-up.
    void KernelTraceWait_nid_postfix(const char* kind, const void* caller, std::uint64_t waitedNanos, bool timedOut);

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

#endif
