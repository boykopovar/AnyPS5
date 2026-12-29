#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"
#ifdef _WIN32
#include "prx/libc/include/GuestCpu.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#include <thread>

static constexpr int GUEST_EINVAL = 22;
static constexpr int GUEST_CLOCK_MONOTONIC = 4;
static constexpr int GUEST_CLOCK_THREAD_CPUTIME_ID = 14;
static constexpr int GUEST_CLOCK_PROF = 2;
static constexpr std::uint32_t PROCESS_CPU_CLOCK = 0xC0000000u;
static constexpr std::int64_t NANOS_PER_SECOND = 1000000000LL;
static constexpr std::int64_t NANOS_PER_MILLISECOND = 1000000LL;
static constexpr std::int64_t BURN_NANOS = 200 * NANOS_PER_MILLISECOND;
static constexpr std::int64_t TICK_MARGIN_NANOS = 50 * NANOS_PER_MILLISECOND;
static constexpr std::int64_t GIVE_UP_NANOS = 10 * NANOS_PER_SECOND;

static void Require(bool value) { if (!value) std::abort(); }

template <typename TCall>
static bool Faults(TCall call, const char* function) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        return std::strstr(message, function) != nullptr && std::strstr(message, "faults on") != nullptr;
    }
    return false;
}
static std::int64_t Nanos(int clockId) {
    KernelTimespec time{-1, -1};
    Require(clock_gettime_nid_postfix(clockId, &time) == 0);
    Require(time.tv_sec >= 0);
    Require(time.tv_nsec >= 0 && time.tv_nsec < NANOS_PER_SECOND);
    return time.tv_sec * NANOS_PER_SECOND + time.tv_nsec;
}

static int CpuClock(Pthread thread) {
    int clockId = 0;
    Require(pthread_getcpuclockid_nid_postfix(thread, &clockId) == 0);
    return clockId;
}

static void BurnOwnCpu(std::int64_t nanos, int clockId = GUEST_CLOCK_THREAD_CPUTIME_ID) {
    const std::int64_t wallStart = Nanos(GUEST_CLOCK_MONOTONIC);
    const std::int64_t cpuStart = Nanos(clockId);
    while (Nanos(clockId) - cpuStart < nanos)
        Require(Nanos(GUEST_CLOCK_MONOTONIC) - wallStart < GIVE_UP_NANOS);
}

static std::atomic<int> workerClock{0};
static std::atomic<bool> workerBurned{false};
static std::atomic<bool> releaseWorker{false};

static void* APS5_VABI Worker(void*) {
    workerClock.store(CpuClock(pthread_self_nid_postfix()));
    BurnOwnCpu(BURN_NANOS);
    workerBurned.store(true);
    while (!releaseWorker.load())
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    return nullptr;
}

static void OwnClockFollowsThreadCpuTime() {
    const int own = CpuClock(pthread_self_nid_postfix());
    Require((static_cast<std::uint32_t>(own) & 0xC0000000u) == 0x80000000u);
    Require(CpuClock(pthread_self_nid_postfix()) == own);
    const std::int64_t start = Nanos(own);
    BurnOwnCpu(BURN_NANOS);
    const std::int64_t before = Nanos(own);
    const std::int64_t reference = Nanos(GUEST_CLOCK_THREAD_CPUTIME_ID);
    const std::int64_t after = Nanos(own);
    Require(before - start >= BURN_NANOS - TICK_MARGIN_NANOS);
    Require(before <= reference + TICK_MARGIN_NANOS && reference <= after + TICK_MARGIN_NANOS);
    KernelTimespec ownResolution{-1, -1};
    KernelTimespec threadResolution{-1, -1};
    Require(clock_getres_nid_postfix(own, &ownResolution) == 0);
    Require(clock_getres_nid_postfix(GUEST_CLOCK_THREAD_CPUTIME_ID, &threadResolution) == 0);
    Require(ownResolution.tv_sec == threadResolution.tv_sec && ownResolution.tv_nsec == threadResolution.tv_nsec);
}

static void OtherThreadClockReadsThatThread() {
    Pthread worker = nullptr;
    Require(scePthreadCreate(&worker, nullptr, Worker, nullptr, "cpu clock worker") == 0);
    const std::int64_t wallStart = Nanos(GUEST_CLOCK_MONOTONIC);
    while (!workerBurned.load()) {
        Require(Nanos(GUEST_CLOCK_MONOTONIC) - wallStart < GIVE_UP_NANOS);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const int clockId = workerClock.load();
    Require(clockId == CpuClock(worker));
    Require(clockId != CpuClock(pthread_self_nid_postfix()));
    const std::int64_t burned = Nanos(clockId);
    Require(burned >= BURN_NANOS - TICK_MARGIN_NANOS);
    BurnOwnCpu(BURN_NANOS);
    Require(Nanos(clockId) - burned <= TICK_MARGIN_NANOS);
    releaseWorker.store(true);
    Require(scePthreadJoin(worker, nullptr) == 0);
    KernelTimespec time{-1, -1};
    *__error_nid_postfix() = 0;
    Require(clock_gettime_nid_postfix(clockId, &time) == -1);
    Require(*__error_nid_postfix() == GUEST_EINVAL);
    *__error_nid_postfix() = 0;
    Require(sceKernelClockGettime(clockId, &time) == SCE_KERNEL_ERROR_EINVAL);
    Require(*__error_nid_postfix() == GUEST_EINVAL);
}

static void ProcessClocksNameOnlyTheGuest() {
    const int self = getpid_nid_postfix();
    const int own = static_cast<int>(PROCESS_CPU_CLOCK | static_cast<std::uint32_t>(self));
    const int other = static_cast<int>(PROCESS_CPU_CLOCK | static_cast<std::uint32_t>(self + 1));
    const std::int64_t start = Nanos(own);
    BurnOwnCpu(BURN_NANOS, own);
    const std::int64_t before = Nanos(own);
    const std::int64_t reference = Nanos(GUEST_CLOCK_PROF);
    const std::int64_t after = Nanos(own);
    Require(before - start >= BURN_NANOS - TICK_MARGIN_NANOS);
    Require(before <= reference + TICK_MARGIN_NANOS && reference <= after + TICK_MARGIN_NANOS);
    KernelTimespec time{-1, -1};
    *__error_nid_postfix() = 0;
    Require(clock_gettime_nid_postfix(other, &time) == -1 && *__error_nid_postfix() == GUEST_EINVAL);
    Require(time.tv_sec == -1 && time.tv_nsec == -1);
    Require(sceKernelClockGettime(other, &time) == SCE_KERNEL_ERROR_EINVAL);
    KernelTimespec threadResolution{-1, -1};
    Require(clock_getres_nid_postfix(GUEST_CLOCK_THREAD_CPUTIME_ID, &threadResolution) == 0);
    for (const int clockId : {own, other}) {
        KernelTimespec resolution{-1, -1};
        Require(clock_getres_nid_postfix(clockId, &resolution) == 0);
        Require(resolution.tv_sec == threadResolution.tv_sec && resolution.tv_nsec == threadResolution.tv_nsec);
    }
}

static bool HostHasInvariantTsc() {
#ifdef _WIN32
    return GuestCpu::Cpuid(0x80000000u, 0)[0] >= 0x80000007u && (GuestCpu::Cpuid(0x80000007u, 0)[3] & (1u << 8u)) != 0;
#else
    return true;
#endif
}

static std::int64_t ProcessCpuNanos() {
#ifdef _WIN32
    if (HostHasInvariantTsc()) {
        ULONG64 cycles = 0;
        Require(QueryProcessCycleTime(GetCurrentProcess(), &cycles) != 0);
        const std::uint64_t frequency = HostTscFrequency_nid_no_patch();
        return static_cast<std::int64_t>(cycles / frequency * 1000000000ULL + cycles % frequency * 1000000000ULL / frequency);
    }
#endif
    constexpr int processCpuClock = 2;
    return Nanos(processCpuClock);
}

static int DistinctReadingsWhileBurning(int clockId) {
    constexpr std::int64_t coarseClockStep = 15625000;
    const std::int64_t wallStart = Nanos(GUEST_CLOCK_MONOTONIC);
    const std::int64_t processStart = ProcessCpuNanos();
    const std::int64_t start = Nanos(clockId);
    std::int64_t previous = start;
    int distinct = 0;
    while (previous - start < BURN_NANOS) {
        Require(Nanos(GUEST_CLOCK_MONOTONIC) - wallStart < GIVE_UP_NANOS);
        volatile std::uint32_t work = 0;
        for (std::uint32_t i = 0; i < 1000; ++i)
            work = work + i;
        const std::int64_t now = Nanos(clockId);
        Require(now >= previous);
        if (now != previous)
            ++distinct;
        previous = now;
    }
    const std::int64_t process = ProcessCpuNanos() - processStart;
    const std::int64_t wall = Nanos(GUEST_CLOCK_MONOTONIC) - wallStart;
    Require(previous - start <= wall + wall / 50 + 2 * NANOS_PER_MILLISECOND);
    Require(previous - start >= process - process / 10 - 2 * coarseClockStep);
    return distinct;
}

static void ThreadClocksAdvanceInSmallSteps() {
    constexpr int fewestReadings = 100;
    const int threadReadings = DistinctReadingsWhileBurning(GUEST_CLOCK_THREAD_CPUTIME_ID);
    const int ownReadings = DistinctReadingsWhileBurning(CpuClock(pthread_self_nid_postfix()));
    if (!HostHasInvariantTsc())
        return;
    Require(threadReadings >= fewestReadings);
    Require(ownReadings >= fewestReadings);
}

static bool ReadsBetweenMicroseconds(int clockId) {
    for (int i = 0; i < 100000; ++i)
        if (Nanos(clockId) % 1000 != 0)
            return true;
    return false;
}

static void ThreadClocksResolveBelowAMicrosecond() {
    if (!HostHasInvariantTsc())
        return;
    Require(ReadsBetweenMicroseconds(GUEST_CLOCK_THREAD_CPUTIME_ID));
    Require(ReadsBetweenMicroseconds(CpuClock(pthread_self_nid_postfix())));
}

int main() {
    int clockId = 0;
    Require(pthread_getcpuclockid_nid_postfix(nullptr, &clockId) == GUEST_EINVAL);
    errno = 71;
    for (int* bad : {static_cast<int*>(nullptr), reinterpret_cast<int*>(0x10)})
        Require(Faults([&] { pthread_getcpuclockid_nid_postfix(pthread_self_nid_postfix(), bad); }, "pthread_getcpuclockid"));
    Require(errno == 71);
    OwnClockFollowsThreadCpuTime();
    OtherThreadClockReadsThatThread();
    ProcessClocksNameOnlyTheGuest();
    ThreadClocksAdvanceInSmallSteps();
    ThreadClocksResolveBelowAMicrosecond();
}
