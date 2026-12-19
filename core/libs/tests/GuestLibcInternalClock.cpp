#include "prx/libSceLibcInternal/libSceLibcInternal.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <type_traits>

namespace {

static_assert(std::is_same_v<decltype(&clock_nid_disambig1_nid_postfix), std::int64_t (APS5_VABI*)()>);

constexpr int SCE_OK = 0;
constexpr KernelClockid GUEST_CLOCK_PROF = 2;
constexpr int GUEST_CLOCK_MONOTONIC = 4;
constexpr int GUEST_CLOCK_THREAD_CPUTIME_ID = 14;

constexpr std::int64_t NANOS_PER_SECOND = 1000000000LL;
constexpr std::int64_t NANOS_PER_MICROSECOND = 1000LL;
constexpr std::int64_t MICROS_PER_SECOND = 1000000LL;
constexpr KernelUseconds IDLE_SLEEP_MICROS = 300000u;
constexpr std::int64_t MINIMUM_IDLE_WALL_MICROS = 250000LL;
constexpr std::int64_t IDLE_CPU_LIMIT_MICROS = 100000LL;
constexpr std::int64_t BURN_MICROS = 200000LL;
constexpr std::int64_t CALLER_BURN_MICROS = 50000LL;
constexpr std::int64_t GIVE_UP_NANOS = 5 * NANOS_PER_SECOND;

std::atomic<bool> stopBurning{false};

void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "libc internal clock: %s\n", message);
    std::abort();
}

std::int64_t Nanos(int clockId) {
    KernelTimespec time{-1, -1};
    Require(clock_gettime_nid_postfix(clockId, &time) == SCE_OK, "clock_gettime failed");
    Require(time.tv_sec >= 0, "clock_gettime returned negative seconds");
    Require(time.tv_nsec >= 0 && time.tv_nsec < NANOS_PER_SECOND, "clock_gettime returned out-of-range nanoseconds");
    return time.tv_sec * NANOS_PER_SECOND + time.tv_nsec;
}

std::int64_t ProfMicros() {
    KernelTimespec time{-1, -1};
    Require(sceKernelClockGettime(GUEST_CLOCK_PROF, &time) == SCE_OK, "sceKernelClockGettime(CLOCK_PROF) failed");
    Require(time.tv_sec >= 0, "CLOCK_PROF returned negative seconds");
    Require(time.tv_nsec >= 0 && time.tv_nsec < NANOS_PER_SECOND, "CLOCK_PROF returned out-of-range nanoseconds");
    return time.tv_sec * MICROS_PER_SECOND + time.tv_nsec / NANOS_PER_MICROSECOND;
}

void* APS5_VABI Burn(void*) {
    volatile std::uint32_t sink = 0;
    while (!stopBurning.load(std::memory_order_relaxed)) {
        sink = sink + 1u;
    }
    return nullptr;
}

void SamplesMatchClockProfAndPreserveErrno() {
    const std::int64_t before = ProfMicros();
    int* const guestError = __error_nid_postfix();
    const bool sharedErrno = guestError == &errno;
    *guestError = 77;
    if (!sharedErrno) errno = 71;
    const std::int64_t sample = clock_nid_disambig1_nid_postfix();
    const int guestErrorAfterClock = *guestError;
    const int hostErrorAfterClock = errno;
    const std::int64_t after = ProfMicros();
    Require(sample >= 0, "clock returned negative value");
    Require(before <= sample && sample <= after, "clock sample outside bracketing CLOCK_PROF samples");
    Require(guestErrorAfterClock == 77, "clock changed guest errno on success");
    if (!sharedErrno) Require(hostErrorAfterClock == 71, "clock changed host errno on success");
}

void RequireNeverDecreases() {
    const std::int64_t startProf = ProfMicros();
    std::int64_t previous = clock_nid_disambig1_nid_postfix();
    Require(previous >= startProf, "initial monotonicity sample below CLOCK_PROF");
    for (int i = 0; i < 1000; ++i) {
        const std::int64_t current = clock_nid_disambig1_nid_postfix();
        Require(current >= previous, "clock decreased");
        previous = current;
    }
    const std::int64_t endProf = ProfMicros();
    Require(previous <= endProf, "final monotonicity sample above CLOCK_PROF");
}

void IdleProcessAccumulatesMinimalCpu() {
    static_cast<void>(Nanos(GUEST_CLOCK_THREAD_CPUTIME_ID));
    const std::int64_t profBeforeStart = ProfMicros();
    const std::int64_t clockBefore = clock_nid_disambig1_nid_postfix();
    const std::int64_t profAfterStart = ProfMicros();
    Require(profBeforeStart <= clockBefore && clockBefore <= profAfterStart, "idle start sample outside CLOCK_PROF");

    const std::int64_t wallStart = Nanos(GUEST_CLOCK_MONOTONIC);
    Require(sceKernelUsleep_nid_postfix(IDLE_SLEEP_MICROS) == SCE_OK, "idle sleep failed");
    const std::int64_t wallEnd = Nanos(GUEST_CLOCK_MONOTONIC);

    const std::int64_t profBeforeEnd = ProfMicros();
    const std::int64_t clockAfter = clock_nid_disambig1_nid_postfix();
    const std::int64_t profAfterEnd = ProfMicros();
    Require(profBeforeEnd <= clockAfter && clockAfter <= profAfterEnd, "idle end sample outside CLOCK_PROF");

    const std::int64_t wallDeltaMicros = (wallEnd - wallStart) / NANOS_PER_MICROSECOND;
    const std::int64_t clockDelta = clockAfter - clockBefore;
    Require(wallDeltaMicros >= MINIMUM_IDLE_WALL_MICROS, "idle sleep ended too early");
    Require(clockDelta >= 0, "idle clock delta decreased");
    Require(clockDelta <= IDLE_CPU_LIMIT_MICROS, "idle process accumulated too much clock time");
    Require(clockDelta < wallDeltaMicros / 2, "clock tracked elapsed wall time instead of CPU time");
}

void WorkerOnlyCpuAccounting() {
    const std::int64_t profBeforeStart = ProfMicros();
    const std::int64_t clockStart = clock_nid_disambig1_nid_postfix();
    const std::int64_t profAfterStart = ProfMicros();
    Require(profBeforeStart <= clockStart && clockStart <= profAfterStart, "worker start sample outside CLOCK_PROF");

    const std::int64_t threadStart = Nanos(GUEST_CLOCK_THREAD_CPUTIME_ID);
    const std::int64_t wallStart = Nanos(GUEST_CLOCK_MONOTONIC);
    stopBurning.store(false, std::memory_order_relaxed);

    Pthread burner = nullptr;
    Require(scePthreadCreate(&burner, nullptr, Burn, nullptr, nullptr) == SCE_OK, "scePthreadCreate failed");
    while (ProfMicros() - profAfterStart < BURN_MICROS) {
        Require(Nanos(GUEST_CLOCK_MONOTONIC) - wallStart < GIVE_UP_NANOS, "worker CPU burn timed out");
        Require(sceKernelUsleep_nid_postfix(50000u) == SCE_OK, "caller wait sleep failed");
    }
    stopBurning.store(true, std::memory_order_relaxed);
    Require(scePthreadJoin(burner, nullptr) == SCE_OK, "scePthreadJoin failed");

    const std::int64_t profBeforeEnd = ProfMicros();
    const std::int64_t clockEnd = clock_nid_disambig1_nid_postfix();
    const std::int64_t profAfterEnd = ProfMicros();
    Require(profBeforeEnd <= clockEnd && clockEnd <= profAfterEnd, "worker end sample outside CLOCK_PROF");

    const std::int64_t clockDelta = clockEnd - clockStart;
    const std::int64_t threadDeltaMicros = (Nanos(GUEST_CLOCK_THREAD_CPUTIME_ID) - threadStart) / NANOS_PER_MICROSECOND;
    Require(clockDelta >= BURN_MICROS, "clock did not count worker thread CPU time");
    Require(threadDeltaMicros <= BURN_MICROS / 2, "caller thread accumulated unexpected CPU time while sleeping");
    Require(clockDelta - threadDeltaMicros >= BURN_MICROS / 2, "clock did not exceed caller-only CPU time");
}

void CallerWorkloadAdvancesClock() {
    const std::int64_t wallStart = Nanos(GUEST_CLOCK_MONOTONIC);
    const std::int64_t profBeforeStart = ProfMicros();
    const std::int64_t clockStart = clock_nid_disambig1_nid_postfix();
    const std::int64_t profAfterStart = ProfMicros();
    Require(profBeforeStart <= clockStart && clockStart <= profAfterStart, "caller workload start sample outside CLOCK_PROF");

    volatile std::uint32_t sink = 0;
    std::int64_t clockCurrent = clockStart;
    while (clockCurrent - clockStart < CALLER_BURN_MICROS) {
        Require(Nanos(GUEST_CLOCK_MONOTONIC) - wallStart < GIVE_UP_NANOS, "caller workload timed out");
        for (std::uint32_t i = 0; i < 10000; ++i) sink = sink + i;
        const std::int64_t next = clock_nid_disambig1_nid_postfix();
        Require(next >= clockCurrent, "clock decreased during caller workload");
        clockCurrent = next;
    }
    const std::int64_t profAfterEnd = ProfMicros();
    Require(clockCurrent <= profAfterEnd, "caller workload end sample exceeded CLOCK_PROF");
}

}

int main() {
    SamplesMatchClockProfAndPreserveErrno();
    RequireNeverDecreases();
    IdleProcessAccumulatesMinimalCpu();
    WorkerOnlyCpuAccounting();
    CallerWorkloadAdvancesClock();
    return 0;
}
