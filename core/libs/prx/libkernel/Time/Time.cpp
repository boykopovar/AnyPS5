#include "prx/libkernel/Pthread/include/Mutex.hpp"
#include "prx/libkernel/Pthread/include/Cond.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/Time/include/TimeScaleConfig.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include "prx/libkernel/Time/include/SleepWake.hpp"
#include "prx/libkernel/Pthread/include/Cancel.hpp"

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/SonyCrt.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestTime.hpp"
#include "prx/libc/include/HostErrno.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <functional>
#include <limits>
#include <map>
#include <mutex>
#include <new>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>
#include <stdexcept>
#include <string>
#include "prx/libc/include/GuestCpu.hpp"

#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#include <sys/time.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/resource.h>
#include <dlfcn.h>
#include <link.h>
#include <pthread.h>
#include <sched.h>
#include <sys/uio.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <pthread.h>
#include <sys/sysctl.h>
#include <system_error>
#endif
#endif

static constexpr int GUEST_EPERM = 1;
static constexpr int GUEST_EIO = 5;
static constexpr int GUEST_EFAULT = 14;
static constexpr int GUEST_EINVAL = 22;
static constexpr int GUEST_CLOCK_THREAD_CPUTIME_ID = 14;
static constexpr int GUEST_CLOCK_PROCESS_CPUTIME_ID = 15;

static bool ReadGuestTime(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    const auto start = reinterpret_cast<std::uintptr_t>(source);
    if (start == 0 || bytes > UINTPTR_MAX - start) return false;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
#ifdef _WIN32
    SIZE_T copied = 0;
    return ReadProcessMemory(GetCurrentProcess(), source, destination, bytes, &copied) != 0 && copied == bytes;
#elif defined(__linux__)
    iovec local{destination, bytes};
    iovec remote{const_cast<void*>(source), bytes};
    const int saved = errno;
    const auto copied = ::process_vm_readv(::getpid(), &local, 1, &remote, 1, 0);
    if (copied < 0 && errno != EFAULT) throw std::runtime_error("time: process_vm_readv failed with errno " + std::to_string(errno));
    errno = saved;
    return copied >= 0 && static_cast<std::size_t>(copied) == bytes;
#elif defined(__APPLE__)
    mach_vm_size_t copied = 0;
    return ::mach_vm_read_overwrite(::mach_task_self(), reinterpret_cast<mach_vm_address_t>(source), bytes,
        reinterpret_cast<mach_vm_address_t>(destination), &copied) == KERN_SUCCESS && copied == bytes;
#else
    throw std::runtime_error("time: checked guest reads are not implemented on this host");
#endif
}

static bool IsCpuClock(int clockId) {
    return (static_cast<std::uint32_t>(clockId) & CPU_CLOCK_BIT) != 0;
}

static std::uint64_t RawMonotonicNanos() {
#ifdef _WIN32
    return TimedWait::NowNanos();
#else
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<std::uint64_t>(ts.tv_sec) * 1000000000ULL +
           static_cast<std::uint64_t>(ts.tv_nsec);
#endif
}

// Debug aid: APS5_TIME_SCALE=<factor> slows (or speeds) the guest's monotonic clocks and TSC, so a
// title running far below its frame rate sees plausible frame times. Sleeps still take real time.
static double TimeScale() {
    static const double scale = [] {
        const auto parsed = KernelTime::ParseTimeScale(std::getenv("APS5_TIME_SCALE"));
        if (!parsed.warning.empty()) std::fprintf(stderr, "%s\n", parsed.warning.c_str());
        return parsed.scale;
    }();
    return scale;
}

static std::uint64_t ClockOrigin() {
    static const std::uint64_t origin = RawMonotonicNanos();
    return origin;
}

namespace {

struct GuestDeadlineWatch {
    std::uint64_t deadline = 0;
    std::uint64_t pausedAtDeadline = 0;
    bool passed = false;
    GuestDeadlineWatch* previous = nullptr;
    GuestDeadlineWatch* next = nullptr;
};

struct EndedPause {
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    std::uint64_t pausedBefore = 0;
};

struct GuestClockPause {
    std::mutex mutex;
    unsigned depth = 0;
    std::array<EndedPause, 64> ended{};
    std::size_t endedCount = 0;
    unsigned immediateDepth = 0;
    std::uint64_t pipelineStopNanos = 0;
    std::uint64_t pipelineStopTicks = 0;
    GuestDeadlineWatch* deadlines = nullptr;
    std::atomic<std::uint64_t> sequence{0};
    std::atomic<bool> paused{false};
    std::atomic<std::uint64_t> pausedAt{0};
    std::atomic<std::uint64_t> pausedNanos{0};
    std::atomic<std::uint64_t> pausedAtTicks{0};
    std::atomic<std::uint64_t> pausedTicks{0};
    std::atomic<std::uint64_t> generation{0};
    TimedWait::Condition resumed;
#ifdef APS5_SLEEP_HOLD_TESTING
    std::uint64_t resumeWaiters = 0;
#endif
};

GuestClockPause& ClockPause() {
    static GuestClockPause pause;
    return pause;
}

struct OpenStall {
    std::uint64_t guest = 0;
    std::uint64_t host = 0;
};

struct HostStall {
    std::mutex mutex;
    TimedWait::Condition ended;
    std::uint64_t next = 1;
    std::map<std::uint64_t, OpenStall> open;
    std::uint64_t lastChainEnd = 0;
    std::uint64_t held = 0;
    std::uint64_t holding = 0;
    std::uint64_t chaining = 0;
#ifdef APS5_SLEEP_HOLD_TESTING
    std::uint64_t waitEntries = 0;
    std::atomic<void (*)()> beforeWatch{nullptr};
    std::atomic<void (*)()> watchLocked{nullptr};
    std::atomic<void (*)()> watchTeardown{nullptr};
    std::atomic<std::uint64_t> pausedCredit{0};
#endif
};

class ExitSafeCount {
public:
    ExitSafeCount(std::mutex& guard, std::uint64_t& value) : mutex(guard), count(value), cleanupMark(ThreadCancel::CleanupMark()) {
        ++count;
        __pthread_cleanup_push_imp_nid_postfix(&ReleaseOnThreadExit, this, &cleanup);
    }

    ~ExitSafeCount() {
        ThreadCancel::CleanupRestore(cleanupMark);
        --count;
    }

    ExitSafeCount(const ExitSafeCount&) = delete;
    ExitSafeCount& operator=(const ExitSafeCount&) = delete;

private:
    static void APS5_VABI ReleaseOnThreadExit(void* held) {
        auto* self = static_cast<ExitSafeCount*>(held);
        std::lock_guard lock(self->mutex);
        --self->count;
    }

    std::mutex& mutex;
    std::uint64_t& count;
    void* cleanupMark;
    CleanupHandler cleanup{};
};

#ifdef _WIN32
constexpr std::uint64_t DELIVERY_SLICE_NANOS = std::numeric_limits<std::uint64_t>::max();
#else
constexpr std::uint64_t DELIVERY_SLICE_NANOS = 5000000ULL;
#endif

void WaitSlice(TimedWait::Condition& condition, std::unique_lock<std::mutex>& lock, std::uint64_t limit, bool cancellable) {
    const auto now = TimedWait::NowNanos();
    const auto until = std::min(limit, now + std::min(DELIVERY_SLICE_NANOS, std::numeric_limits<std::uint64_t>::max() - now));
    const auto deadline = until == std::numeric_limits<std::uint64_t>::max() ? std::nullopt : std::optional<std::uint64_t>(until);
    if (cancellable) ThreadCancel::Wait(condition, lock, deadline);
    else if (deadline) condition.WaitUntil(lock, *deadline);
    else condition.Wait(lock);
}

HostStall& Stall() {
    static HostStall stall;
    return stall;
}

constexpr std::uint64_t HELD_SLEEP_NANOS = 500000000ULL;
constexpr std::uint64_t STALL_CHAIN_MIN_NANOS = 20000000ULL;
constexpr std::uint64_t STALL_CHAIN_GAP_NANOS = 250000000ULL;
constexpr std::uint64_t STALL_CHAIN_HOLD_NANOS = 4000000000ULL;

bool HoldSleepsForHostStalls() {
    static const bool enabled = std::getenv("APS5_SLEEP_HOLD") != nullptr;
    return enabled;
}

}

static constexpr std::uint64_t DEFAULT_PIPELINE_HOLD_DELAY_NANOS = 100000000ULL;

static const std::optional<std::uint64_t>& PipelineHoldDelayNanos() {
    static const std::optional<std::uint64_t> delay = []() -> std::optional<std::uint64_t> {
        const auto* value = std::getenv("APS5_PAUSE_CLOCK_FOR_PIPELINES");
        if (value == nullptr) return DEFAULT_PIPELINE_HOLD_DELAY_NANOS;
        if (std::strcmp(value, "1") == 0) return 0;
        return std::nullopt;
    }();
    return delay;
}

static std::uint64_t HeldAt(const std::atomic<bool>& paused, const std::atomic<std::uint64_t>& limit, std::uint64_t running) {
    return paused.load() ? std::min(running, limit.load()) : running;
}

static bool PauseEnabled() {
    static const bool enabled = [] {
        if (PipelineHoldDelayNanos().has_value()) return true;
        const auto* capture = std::getenv("APS5_FRAME_CAPTURE");
        return capture != nullptr && *capture != 0;
    }();
    return enabled;
}

static std::uint64_t PausedRawMonotonicNanos() {
    if (!PauseEnabled()) return RawMonotonicNanos();
    auto& pause = ClockPause();
    for (;;) {
        const auto sequence = pause.sequence.load();
        if ((sequence & 1u) != 0) {
            _mm_pause();
            continue;
        }
        const auto now = HeldAt(pause.paused, pause.pausedAt, RawMonotonicNanos() - pause.pausedNanos.load());
        if (pause.sequence.load() == sequence) return now;
    }
}

template <class TOuter, class TInner>
static auto ReadTogether(TOuter outer, TInner inner) {
    constexpr std::uint64_t closeReadNanos = 2000;
    constexpr int readAttempts = 16;
    std::pair<std::uint64_t, decltype(inner())> closest{};
    auto closestNanos = std::numeric_limits<std::uint64_t>::max();
    for (int attempt = 0; attempt < readAttempts && closestNanos > closeReadNanos; ++attempt) {
        const std::uint64_t before = outer();
        const auto value = inner();
        const std::uint64_t taken = outer() - before;
        if (taken >= closestNanos) continue;
        closestNanos = taken;
        closest = {before, value};
    }
    return closest;
}

static std::uint64_t PausedSoFar(std::uint64_t raw, std::uint64_t pausedAt, std::uint64_t before) {
    return raw - before > pausedAt ? raw - pausedAt : before;
}

static std::uint64_t OrderedTsc() {
    _mm_lfence();
    const auto ticks = GuestCpu::ReadTsc();
    _mm_lfence();
    return ticks;
}

static std::uint64_t PausedTsc() {
    auto& pause = ClockPause();
    for (;;) {
        const auto sequence = pause.sequence.load();
        if ((sequence & 1u) != 0) {
            _mm_pause();
            continue;
        }
        const auto now = HeldAt(pause.paused, pause.pausedAtTicks, OrderedTsc() - pause.pausedTicks.load());
        if (pause.sequence.load() == sequence) return now;
    }
}

static std::uint64_t ScaledMonotonicNanos(std::uint64_t raw) {
    if (TimeScale() == 1.0) return raw;
    const auto origin = ClockOrigin();
    if (raw < origin) return origin - static_cast<std::uint64_t>(static_cast<double>(origin - raw) * TimeScale());
    return origin + static_cast<std::uint64_t>(static_cast<double>(raw - origin) * TimeScale());
}

static std::uint64_t GetMonotonicNanos() {
    return ScaledMonotonicNanos(PausedRawMonotonicNanos());
}

extern "C" bool KernelGuestClockPauseEnabled_nid_no_patch() {
    return PauseEnabled();
}

static void MarkPassedDeadlines(GuestClockPause& pause) {
    const auto pausedAt = pause.pausedAt.load();
    for (auto* watch = pause.deadlines; watch != nullptr; watch = watch->next) {
        if (watch->passed || watch->deadline > pausedAt) continue;
        watch->passed = true;
        watch->pausedAtDeadline = pause.pausedNanos.load();
    }
}

static void ClearFutureDeadlines(GuestClockPause& pause) {
    const auto pausedAt = pause.pausedAt.load();
    for (auto* watch = pause.deadlines; watch != nullptr; watch = watch->next) {
        if (watch->deadline > pausedAt) watch->passed = false;
    }
}

static void StartGuestClockPause(GuestClockPause& pause, std::uint64_t delayNanos, std::uint64_t delayTicks) {
    pause.generation.fetch_add(1);
    pause.sequence.fetch_add(1);
    pause.pausedAt.store(RawMonotonicNanos() - pause.pausedNanos.load() + delayNanos);
    pause.pausedAtTicks.store(OrderedTsc() - pause.pausedTicks.load() + delayTicks);
    pause.paused.store(true);
    pause.sequence.fetch_add(1);
    ClearFutureDeadlines(pause);
    MarkPassedDeadlines(pause);
}

static void StopGuestClockNow(GuestClockPause& pause) {
    pause.sequence.fetch_add(1);
    pause.pausedAt.store(std::min(pause.pausedAt.load(), RawMonotonicNanos() - pause.pausedNanos.load()));
    pause.pausedAtTicks.store(std::min(pause.pausedAtTicks.load(), OrderedTsc() - pause.pausedTicks.load()));
    pause.sequence.fetch_add(1);
    ClearFutureDeadlines(pause);
}

static void NoteEndedPause(GuestClockPause& pause, std::uint64_t now) {
    const auto before = pause.pausedNanos.load();
    const auto begin = pause.pausedAt.load() + before;
    if (now > begin) pause.ended[pause.endedCount++ % pause.ended.size()] = {begin, now, before};
}

static void EndGuestClockPause(GuestClockPause& pause) {
    const auto now = RawMonotonicNanos();
    NoteEndedPause(pause, now);
    pause.sequence.fetch_add(1);
    pause.pausedNanos.store(PausedSoFar(now, pause.pausedAt.load(), pause.pausedNanos.load()));
    pause.pausedTicks.store(PausedSoFar(OrderedTsc(), pause.pausedAtTicks.load(), pause.pausedTicks.load()));
    pause.paused.store(false);
    pause.sequence.fetch_add(1);
    pause.resumed.NotifyAll();
}

static void RunGuestClockUntilPipelineStop(GuestClockPause& pause) {
    pause.sequence.fetch_add(1);
    const auto nanos = RawMonotonicNanos();
    const auto ticks = OrderedTsc();
    const bool runs = nanos < pause.pipelineStopNanos && ticks < pause.pipelineStopTicks;
    if (runs) {
        NoteEndedPause(pause, nanos);
        pause.generation.fetch_add(1);
        pause.pausedNanos.store(PausedSoFar(nanos, pause.pausedAt.load(), pause.pausedNanos.load()));
        pause.pausedTicks.store(PausedSoFar(ticks, pause.pausedAtTicks.load(), pause.pausedTicks.load()));
        pause.pausedAt.store(pause.pipelineStopNanos - pause.pausedNanos.load());
        pause.pausedAtTicks.store(pause.pipelineStopTicks - pause.pausedTicks.load());
    }
    pause.sequence.fetch_add(1);
    if (!runs) return;
    MarkPassedDeadlines(pause);
    pause.resumed.NotifyAll();
}

extern "C" void KernelPauseGuestClock_nid_no_patch() {
    if (!PauseEnabled()) return;
    auto& pause = ClockPause();
    std::lock_guard lock(pause.mutex);
    ++pause.immediateDepth;
    if (pause.depth++ == 0) StartGuestClockPause(pause, 0, 0);
    else StopGuestClockNow(pause);
}

extern "C" bool KernelPauseGuestClockForPipeline_nid_no_patch() {
    const auto& delay = PipelineHoldDelayNanos();
    if (!delay) return false;
    static const std::uint64_t ticks = *delay == 0 ? 0 : TicksFromNanos(*delay, HostTscFrequency_nid_no_patch());
    auto& pause = ClockPause();
    std::lock_guard lock(pause.mutex);
    if (pause.depth == pause.immediateDepth) {
        pause.pipelineStopNanos = RawMonotonicNanos() + *delay;
        pause.pipelineStopTicks = OrderedTsc() + ticks;
    }
    if (pause.depth++ == 0) StartGuestClockPause(pause, *delay, ticks);
    return true;
}

extern "C" std::uint64_t KernelBeginHostStall_nid_no_patch() {
    if (!HoldSleepsForHostStalls()) return 0;
    try {
        auto& stall = Stall();
        std::lock_guard lock(stall.mutex);
        const auto id = stall.next;
        stall.open.emplace(id, OpenStall{PausedRawMonotonicNanos(), TimedWait::NowNanos()});
        ++stall.next;
        return id;
    } catch (const std::exception&) {
        return 0;
    }
}

extern "C" void KernelEndHostStall_nid_no_patch(std::uint64_t id) {
    auto& stall = Stall();
    std::lock_guard lock(stall.mutex);
    const auto found = stall.open.find(id);
    if (found == stall.open.end()) return;
    const auto now = TimedWait::NowNanos();
    if (now - found->second.host >= STALL_CHAIN_MIN_NANOS) stall.lastChainEnd = now;
    stall.open.erase(found);
    stall.ended.NotifyAll();
}

extern "C" void KernelResumeGuestClock_nid_no_patch() {
    if (!PauseEnabled()) return;
    auto& pause = ClockPause();
    std::lock_guard lock(pause.mutex);
    if (pause.immediateDepth == 0) return;
    --pause.immediateDepth;
    if (--pause.depth == 0) {
        EndGuestClockPause(pause);
        return;
    }
    if (pause.immediateDepth == 0) RunGuestClockUntilPipelineStop(pause);
}

extern "C" void KernelResumeGuestClockForPipeline_nid_no_patch() {
    auto& pause = ClockPause();
    std::lock_guard lock(pause.mutex);
    if (pause.depth == pause.immediateDepth) return;
    if (--pause.depth == 0) EndGuestClockPause(pause);
}

extern "C" std::uint64_t KernelGuestClockNanos_nid_no_patch() {
    return PausedRawMonotonicNanos();
}

extern "C" std::uint64_t KernelGuestClockNanosAt_nid_no_patch(std::int64_t steadyNanos) {
    const auto [rawNow, steadyNow] = ReadTogether(RawMonotonicNanos, [] {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    });
    const auto at = rawNow - static_cast<std::uint64_t>(std::max<std::int64_t>(steadyNow - steadyNanos, 0));
    if (!PauseEnabled()) return at;
    auto& pause = ClockPause();
    std::lock_guard lock(pause.mutex);
    auto paused = pause.pausedNanos.load();
    if (pause.depth != 0 && at >= pause.pausedAt.load() + paused) return pause.pausedAt.load();
    for (std::size_t newest = 0; newest < std::min(pause.endedCount, pause.ended.size()); ++newest) {
        const auto& ended = pause.ended[(pause.endedCount - 1 - newest) % pause.ended.size()];
        if (at >= ended.end) break;
        paused = ended.pausedBefore;
        if (at < ended.begin) continue;
        paused += at - ended.begin;
        break;
    }
    return at - paused;
}

extern "C" std::uint64_t KernelGuestClockPausedNanos_nid_no_patch() {
    auto& pause = ClockPause();
    for (;;) {
        const auto sequence = pause.sequence.load();
        if ((sequence & 1u) != 0) {
            _mm_pause();
            continue;
        }
        const auto before = pause.pausedNanos.load();
        const auto total = pause.paused.load() ? PausedSoFar(RawMonotonicNanos(), pause.pausedAt.load(), before) : before;
        if (pause.sequence.load() == sequence) return total;
    }
}

extern "C" std::uint64_t KernelGuestClockPauseGeneration_nid_no_patch() {
    return ClockPause().generation.load();
}

static std::atomic<void (*)(bool)> guestSleepObserver{nullptr};

extern "C" void KernelSetGuestSleepObserverForTests_nid_no_patch(void (*observer)(bool wokeAfterPause)) {
    guestSleepObserver.store(observer);
}

extern "C" void KernelNotifyGuestSleepObserver_nid_no_patch(bool wokeAfterPause) {
    if (const auto observer = guestSleepObserver.load()) observer(wokeAfterPause);
}

static bool WaitForGuestClockResumeSlice(std::uint64_t generation, std::uint64_t deadline, bool cancellable) {
    auto& pause = ClockPause();
    const TimedWait::DeliveryDeferral deferral;
    std::unique_lock lock(pause.mutex);
    if (pause.depth == 0 || pause.generation.load() != generation || pause.pausedAt.load() >= deadline) return false;
    if (RawMonotonicNanos() - pause.pausedNanos.load() < pause.pausedAt.load()) return false;
    if (cancellable && ThreadCancel::Requested()) return false;
#ifdef APS5_SLEEP_HOLD_TESTING
    const ExitSafeCount waiting(pause.mutex, pause.resumeWaiters);
#endif
    WaitSlice(pause.resumed, lock, std::numeric_limits<std::uint64_t>::max(), cancellable);
    return true;
}

extern "C" void KernelWaitGuestClockResume_nid_no_patch(std::uint64_t generation, std::uint64_t deadline, bool cancellable) {
    if (cancellable) ThreadCancel::Check();
    auto& pause = ClockPause();
    if (pause.paused.load() && pause.generation.load() == generation) {
        while (WaitForGuestClockResumeSlice(generation, deadline, cancellable)) TimedWait::DeliverDeferred();
        TimedWait::DeliverDeferred();
    }
    if (cancellable) ThreadCancel::Check();
}

static std::uint64_t GetStartNanos() {
    static const std::uint64_t start = GetMonotonicNanos();
    return start;
}

static const std::uint64_t g_processStart = GetStartNanos();
static std::uint64_t APS5_VABI LibcMonotonicNanos() {
    return GetMonotonicNanos();
}
static void APS5_VABI LibcRelativeSleep(std::uint64_t nanos) {
    SleepGuestNanos(nanos, false, [](std::uint64_t remaining) { TimedWait::SleepUntil(TimedWait::NowNanos() + remaining); });
}
static bool LibcUsesKernelMonotonicClock() {
#ifdef _WIN32
    return true;
#else
    return PauseEnabled();
#endif
}
static const bool g_clockSourceInstalled = [] {
    LibcSetProcessTimeSource_nid_no_patch(&sceKernelGetProcessTime);
    if (LibcUsesKernelMonotonicClock()) LibcSetMonotonicTimeSource_nid_no_patch(&LibcMonotonicNanos);
    if (PauseEnabled()) LibcSetRelativeSleep_nid_no_patch(&LibcRelativeSleep);
    return true;
}();

#ifdef _WIN32
// Every relative wait in the process (winpthreads nanosleep, std::condition_variable::wait_for, the
// GPU driver's poll sleeps) rounds up to the scheduler tick, 15.6 ms by default; a console game and
// its driver hand labels between queues dozens of times per frame, so the tick is raised to 0.5 ms at
// load, and Windows 11 is told not to drop it while the window is unfocused. APS5_NO_TIMER_RESOLUTION=1
// keeps the default for comparison.
static const bool g_timerResolutionRaised = [] {
    const bool keepTick = std::getenv("APS5_NO_TIMER_RESOLUTION") != nullptr;
    PROCESS_POWER_THROTTLING_STATE throttling{};
    throttling.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    throttling.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED | (keepTick ? 0 : PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION);
    if (SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &throttling, sizeof(throttling)) == 0 && !keepTick) {
        throttling.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
        SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &throttling, sizeof(throttling));
    }
    if (keepTick) return false;
    using NtSetTimerResolutionFn = LONG(WINAPI*)(ULONG, BOOLEAN, PULONG);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto setResolution = ntdll ? reinterpret_cast<NtSetTimerResolutionFn>(reinterpret_cast<void*>(GetProcAddress(ntdll, "NtSetTimerResolution"))) : nullptr;
    ULONG previous = 0;
    const bool raised = setResolution != nullptr && setResolution(5000, TRUE, &previous) >= 0;
    using NtQueryTimerResolutionFn = LONG(WINAPI*)(PULONG, PULONG, PULONG);
    const auto queryResolution = ntdll ? reinterpret_cast<NtQueryTimerResolutionFn>(reinterpret_cast<void*>(GetProcAddress(ntdll, "NtQueryTimerResolution"))) : nullptr;
    ULONG minimum = 0, maximum = 0, current = 0;
    if (queryResolution) queryResolution(&minimum, &maximum, &current);
    const double timerLateUs = TimedWait::Coarse() ? 0.0 : static_cast<double>(TimedWait::TimerLateNanos()) / 1000.0;
    std::fprintf(stderr, "[time] scheduler tick %s (was %.2f ms, now %.2f ms, timed waits %s, timers fire %.0f us late)\n", raised ? "raised to 0.5 ms" : "unchanged", previous / 10000.0, current / 10000.0, TimedWait::Coarse() ? "coarse" : "fine", timerLateUs);
    return raised;
}();

static void ReportTimedWait(const char* name, const std::function<void()>& body) {
    std::vector<double> samples(200);
    for (auto& sample : samples) {
        const std::uint64_t start = TimedWait::NowNanos();
        body();
        sample = static_cast<double>(TimedWait::NowNanos() - start) / 1000.0;
    }
    std::sort(samples.begin(), samples.end());
    double sum = 0.0;
    for (const double sample : samples) sum += sample;
    std::fprintf(stderr, "[timers] %-44s mean %8.1f  p50 %8.1f  max %8.1f us\n", name, sum / static_cast<double>(samples.size()), samples[samples.size() / 2], samples.back());
}

static const bool g_timerSelfTest = [] {
    if (std::getenv("APS5_TRACE_TIMERS") == nullptr) return false;
    std::mutex mutex;
    std::condition_variable cv;
    ReportTimedWait("std::condition_variable::wait_for(1 ms)", [&] { std::unique_lock<std::mutex> lock(mutex); cv.wait_for(lock, std::chrono::milliseconds(1)); });
    PthreadCond cond = nullptr;
    PthreadMutex guestMutex = nullptr;
    scePthreadCondInit(&cond, nullptr, nullptr);
    scePthreadMutexInit(&guestMutex, nullptr, nullptr);
    scePthreadMutexLock(&guestMutex);

    ReportTimedWait("scePthreadCondTimedwait(1000 us)", [&] { scePthreadCondTimedwait(&cond, &guestMutex, 1000); });
    ReportTimedWait("scePthreadCondTimedwait(13000 us)", [&] { scePthreadCondTimedwait(&cond, &guestMutex, 13000); });
    scePthreadMutexUnlock(&guestMutex);
    scePthreadMutexDestroy(&guestMutex);
    scePthreadCondDestroy(&cond);

    ReportTimedWait("sceKernelUsleep(1000)", [&] { sceKernelUsleep_nid_postfix(1000); });
    ReportTimedWait("Sleep(1)", [&] { Sleep(1); });
    HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ReportTimedWait("WaitForSingleObject(event, 1)", [&] { WaitForSingleObject(event, 1); });
    CloseHandle(event);
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    ReportTimedWait("high-resolution waitable timer 1 ms", [&] { LARGE_INTEGER due{}; due.QuadPart = -10000; SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE); WaitForSingleObject(timer, INFINITE); });
    CloseHandle(timer);
    return true;
}();
#endif

namespace {

class CurrentCpuPin {
public:
    CurrentCpuPin() {
#ifdef _WIN32
        previous = SetThreadAffinityMask(GetCurrentThread(), DWORD_PTR{1} << GetCurrentProcessorNumber());
#elif defined(__linux__)
        const int cpu = sched_getcpu();
        if (cpu < 0 || cpu >= CPU_SETSIZE || pthread_getaffinity_np(pthread_self(), sizeof(previous), &previous) != 0) return;
        cpu_set_t one;
        CPU_ZERO(&one);
        CPU_SET(cpu, &one);
        pinned = pthread_setaffinity_np(pthread_self(), sizeof(one), &one) == 0;
#endif
    }

    ~CurrentCpuPin() {
#ifdef _WIN32
        if (previous != 0) SetThreadAffinityMask(GetCurrentThread(), previous);
#elif defined(__linux__)
        if (pinned) pthread_setaffinity_np(pthread_self(), sizeof(previous), &previous);
#endif
    }

    CurrentCpuPin(const CurrentCpuPin&) = delete;
    CurrentCpuPin& operator=(const CurrentCpuPin&) = delete;

private:
#ifdef _WIN32
    DWORD_PTR previous = 0;
#elif defined(__linux__)
    cpu_set_t previous{};
    bool pinned = false;
#endif
};

std::uint64_t SleepDeadline(std::uint64_t start, std::uint64_t nanos) {
    return start + std::min(nanos, std::numeric_limits<std::uint64_t>::max() - start);
}

class WatchedGuestDeadline {
public:
    explicit WatchedGuestDeadline(std::uint64_t nanos) : cleanupMark(ThreadCancel::CleanupMark()) {
        __pthread_cleanup_push_imp_nid_postfix(&UnlinkOnThreadExit, this, &cleanup);
        Link(nanos);
        TimedWait::DeliverDeferred();
    }

    ~WatchedGuestDeadline() {
        Unlink();
        ThreadCancel::CleanupRestore(cleanupMark);
#ifdef APS5_SLEEP_HOLD_TESTING
        if (const auto hook = Stall().watchTeardown.load()) hook();
#endif
        TimedWait::DeliverDeferred();
    }

    WatchedGuestDeadline(const WatchedGuestDeadline&) = delete;
    WatchedGuestDeadline& operator=(const WatchedGuestDeadline&) = delete;

    std::uint64_t Deadline() const { return watch.deadline; }

    std::uint64_t PausedNanosBeforeDeadline() const {
        const auto paused = ReadPausedNanosBeforeDeadline();
        TimedWait::DeliverDeferred();
        return paused;
    }

private:
    static void APS5_VABI UnlinkOnThreadExit(void* watched) {
        static_cast<WatchedGuestDeadline*>(watched)->Unlink();
    }

    void Link(std::uint64_t nanos) {
        const TimedWait::DeliveryDeferral deferral;
        auto& pause = ClockPause();
        std::lock_guard lock(pause.mutex);
        pausedBefore = KernelGuestClockPausedNanos_nid_no_patch();
        watch.deadline = SleepDeadline(PausedRawMonotonicNanos(), nanos);
        if (pause.depth != 0 && watch.deadline <= pause.pausedAt.load()) {
            watch.passed = true;
            watch.pausedAtDeadline = pausedBefore;
        }
        watch.next = pause.deadlines;
        if (watch.next != nullptr) watch.next->previous = &watch;
        pause.deadlines = &watch;
        linked = true;
#ifdef APS5_SLEEP_HOLD_TESTING
        if (const auto hook = Stall().watchLocked.load()) hook();
#endif
    }

    std::uint64_t ReadPausedNanosBeforeDeadline() const {
        const TimedWait::DeliveryDeferral deferral;
        auto& pause = ClockPause();
        std::lock_guard lock(pause.mutex);
        return (watch.passed ? watch.pausedAtDeadline : KernelGuestClockPausedNanos_nid_no_patch()) - pausedBefore;
    }

    void Unlink() {
        const TimedWait::DeliveryDeferral deferral;
        auto& pause = ClockPause();
        std::lock_guard lock(pause.mutex);
        if (!linked) return;
        linked = false;
        if (watch.previous != nullptr) watch.previous->next = watch.next;
        else pause.deadlines = watch.next;
        if (watch.next != nullptr) watch.next->previous = watch.previous;
    }

    GuestDeadlineWatch watch;
    std::uint64_t pausedBefore = 0;
    bool linked = false;
    void* cleanupMark = nullptr;
    CleanupHandler cleanup{};
};

bool StallChainContinues(const HostStall& stall, std::uint64_t now) {
    return !stall.open.empty() || (stall.lastChainEnd != 0 && now - stall.lastChainEnd < STALL_CHAIN_GAP_NANOS);
}

struct StallHold {
    std::uint64_t deadline;
    std::uint64_t limit;
    bool cancellable;
    bool chaining = false;
    bool waited = false;
};

bool HoldForHostStallSlice(StallHold& hold) {
    auto& stall = Stall();
    const TimedWait::DeliveryDeferral deferral;
    std::unique_lock lock(stall.mutex);
    if (!hold.chaining && !stall.open.empty() && stall.open.begin()->second.guest <= hold.deadline) {
#ifdef APS5_SLEEP_HOLD_TESTING
        if (!hold.waited) ++stall.waitEntries;
#endif
        hold.waited = true;
        const ExitSafeCount holding(stall.mutex, stall.holding);
        if (hold.cancellable && ThreadCancel::Requested()) return false;
        WaitSlice(stall.ended, lock, std::numeric_limits<std::uint64_t>::max(), hold.cancellable);
        return true;
    }
    hold.chaining = true;
    const auto now = TimedWait::NowNanos();
    if (now < hold.limit && StallChainContinues(stall, now)) {
        hold.waited = true;
        const ExitSafeCount chaining(stall.mutex, stall.chaining);
        if (hold.cancellable && ThreadCancel::Requested()) return false;
        WaitSlice(stall.ended, lock, stall.open.empty() ? std::min(hold.limit, stall.lastChainEnd + STALL_CHAIN_GAP_NANOS) : hold.limit, hold.cancellable);
        return true;
    }
    if (hold.waited) ++stall.held;
    return false;
}

void HoldForHostStall(std::uint64_t deadline, std::uint64_t hostDeadline, bool cancellable) {
    StallHold hold{deadline, SleepDeadline(hostDeadline, STALL_CHAIN_HOLD_NANOS), cancellable};
    while (HoldForHostStallSlice(hold)) TimedWait::DeliverDeferred();
    TimedWait::DeliverDeferred();
}

template <class TSleep, class TAfterSleep>
void SleepThroughHostStalls(std::uint64_t nanos, bool cancelHostStall, TSleep sleep, TAfterSleep afterSleep) {
    if (nanos < HELD_SLEEP_NANOS || !HoldSleepsForHostStalls()) {
        SleepGuestNanos(nanos, cancelHostStall, sleep);
        afterSleep();
        return;
    }
    const auto hostDeadline = SleepDeadline(TimedWait::NowNanos(), nanos);
#ifdef APS5_SLEEP_HOLD_TESTING
    if (const auto hook = Stall().beforeWatch.load()) hook();
#endif
    WatchedGuestDeadline watched(nanos);
    SleepGuestUntil(watched.Deadline(), cancelHostStall, sleep);
    afterSleep();
    const int savedErrno = errno;
    const auto pausedCredit = watched.PausedNanosBeforeDeadline();
#ifdef APS5_SLEEP_HOLD_TESTING
    Stall().pausedCredit.store(pausedCredit);
#endif
    HoldForHostStall(watched.Deadline(), SleepDeadline(hostDeadline, pausedCredit), cancelHostStall);
    errno = savedErrno;
}

}

extern "C" {

std::uint64_t APS5_VABI sceKernelGetProcessTime() {
    const std::uint64_t start = GetStartNanos();
    return (GetMonotonicNanos() - start) / 1000ULL;
}

std::uint64_t APS5_VABI sceKernelGetProcessTimeCounter() {
    return TicksFromNanos(GetMonotonicNanos() - GetStartNanos(), sceKernelGetTscFrequency());
}

std::uint64_t APS5_VABI sceKernelGetProcessTimeCounterFrequency() {
    return sceKernelGetTscFrequency();
}

void KernelGuestInstantAt_nid_no_patch(std::uint64_t guestClockNanos, KernelGuestInstant* instant) {
    const auto start = GetStartNanos();
    const auto scaled = ScaledMonotonicNanos(guestClockNanos);
    const auto elapsed = scaled > start ? scaled - start : 0;
    instant->processTime = elapsed / 1000ULL;
    instant->processTimeCounter = TicksFromNanos(elapsed, sceKernelGetTscFrequency());
    const auto frequency = HostTscFrequency_nid_no_patch();
    const auto [now, ticks] = ReadTogether(PausedRawMonotonicNanos, [] { return sceKernelReadTsc(); });
    instant->tsc = now >= guestClockNanos ? ticks - TicksFromNanos(now - guestClockNanos, frequency) : ticks + TicksFromNanos(guestClockNanos - now, frequency);
}

static std::string DescribeCallSite(const void* caller) {
    const auto address = reinterpret_cast<std::uintptr_t>(caller);
    char text[192];
#ifdef _WIN32
    const auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    std::snprintf(text, sizeof(text), "exe+0x%llx", static_cast<unsigned long long>(address - image));
#elif defined(__linux__)
    Dl_info info{};
    link_map* map = nullptr;
    if (dladdr1(caller, &info, reinterpret_cast<void**>(&map), RTLD_DL_LINKMAP) == 0 || map == nullptr) {
        std::snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(address));
        return text;
    }
    const char* path = map->l_name;
    const char* slash = path == nullptr ? nullptr : std::strrchr(path, '/');
    const char* module = path == nullptr || *path == '\0' ? "exe" : slash == nullptr ? path : slash + 1;
    std::snprintf(text, sizeof(text), "%s+0x%llx", module, static_cast<unsigned long long>(address - map->l_addr));
#else
    std::snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(address));
#endif
    return text;
}

static unsigned long CurrentThreadIdForTrace() {
#ifdef _WIN32
    return GetCurrentThreadId();
#elif defined(__linux__)
    return static_cast<unsigned long>(gettid());
#else
    return 0;
#endif
}

// Debug aid: APS5_TRACE_USLEEP reports every 2000 calls which guest call sites sleep, so a CPU
// thread polling for GPU or I/O completion can be found (offsets are relative to the executable).
static void TraceSleep(const void* caller, std::uint64_t microseconds) {
    static const bool enabled = std::getenv("APS5_TRACE_USLEEP") != nullptr;
    if (!enabled) return;
    static std::mutex mutex;
    static std::unordered_map<std::uintptr_t, std::pair<std::uint64_t, std::uint64_t>> sites;
    static std::uint64_t calls = 0;
    std::lock_guard lock(mutex);
    auto& site = sites[reinterpret_cast<std::uintptr_t>(caller)];
    ++site.first;
    site.second += microseconds;
    if (++calls % 2000 != 0) return;
    std::vector<std::pair<std::uintptr_t, std::pair<std::uint64_t, std::uint64_t>>> hot(sites.begin(), sites.end());
    std::sort(hot.begin(), hot.end(), [](const auto& a, const auto& b) { return a.second.first > b.second.first; });
    std::fprintf(stderr, "[usleep] %llu calls:", static_cast<unsigned long long>(calls));
    for (std::size_t i = 0; i < hot.size() && i < 6; ++i) std::fprintf(stderr, " %s x%llu (%llu us)", DescribeCallSite(reinterpret_cast<const void*>(hot[i].first)).c_str(), static_cast<unsigned long long>(hot[i].second.first), static_cast<unsigned long long>(hot[i].second.second));
    std::fprintf(stderr, "\n");
}

static std::mutex g_waitTraceMutex;
static std::uint64_t g_waitTraceLastReport = 0;

void KernelAgeWaitTraceForTests_nid_no_patch(std::uint64_t nanos) {
    std::lock_guard lock(g_waitTraceMutex);
    g_waitTraceLastReport -= nanos;
}

void KernelTraceWait_nid_postfix(const char* kind, const void* caller, std::uint64_t waitedNanos, bool timedOut) {
    if (!KernelTraceWaitEnabled()) return;
    struct Site { std::uint64_t calls = 0; std::uint64_t timeouts = 0; std::uint64_t nanos = 0; std::uint64_t longest = 0; unsigned long lastThread = 0; };
    static std::unordered_map<std::string, Site> sites;
    static std::unordered_map<const void*, std::string> callSites;
    char key[224];
    const unsigned long thread = CurrentThreadIdForTrace();
    std::lock_guard lock(g_waitTraceMutex);
    auto callSite = callSites.find(caller);
    if (callSite == callSites.end()) callSite = callSites.emplace(caller, DescribeCallSite(caller)).first;
    std::snprintf(key, sizeof(key), "%s %s", kind, callSite->second.c_str());
    auto& site = sites[key];
    ++site.calls;
    site.timeouts += timedOut ? 1u : 0u;
    site.nanos += waitedNanos;
    site.longest = std::max(site.longest, waitedNanos);
    site.lastThread = thread;
    const auto now = GetMonotonicNanos();
    if (g_waitTraceLastReport == 0) g_waitTraceLastReport = now;
    if (now - g_waitTraceLastReport < 3000000000ULL) return;
    g_waitTraceLastReport = now;
    std::vector<std::pair<std::string, Site>> hot(sites.begin(), sites.end());
    std::erase_if(hot, [](const auto& item) { return item.second.calls == 0; });
    std::sort(hot.begin(), hot.end(), [](const auto& a, const auto& b) { return a.second.nanos > b.second.nanos; });
    std::fprintf(stderr, "[waits]");
    for (std::size_t i = 0; i < hot.size() && i < 8; ++i) {
        const auto& s = hot[i].second;
        std::fprintf(stderr, " | %s x%llu %.1fs (avg %.1f ms, max %.0f ms, %llu timeouts, tid %lu)", hot[i].first.c_str(), static_cast<unsigned long long>(s.calls), s.nanos / 1e9, s.nanos / 1e6 / static_cast<double>(s.calls), s.longest / 1e6, static_cast<unsigned long long>(s.timeouts), s.lastThread);
    }
    std::fprintf(stderr, "\n");
    for (auto& [name, s] : sites) s = Site{};
}

static bool CancellableRealSleep(std::uint64_t nanos, SleepWake::Request& request) {
    ThreadCancel::Check();
    const int savedErrno = errno;
    bool woken = false;
    if (request.nanos <= SleepWake::MAX_WAKEABLE_NANOS) {
        woken = SleepWake::Sleep(nanos, request);
    } else {
        const auto deadline = SleepDeadline(TimedWait::NowNanos(), nanos);
        std::mutex mutex;
        TimedWait::Condition condition;
        std::unique_lock lock(mutex);
        while (!ThreadCancel::Requested() && TimedWait::NowNanos() < deadline) {
            ThreadCancel::Wait(condition, lock, deadline);
        }
    }
    errno = savedErrno;
    ThreadCancel::Check();
    return woken;
}

static void CancellableSleep(std::uint64_t nanos) {
    SleepWake::Request request{nanos};
    SleepThroughHostStalls(nanos, true, [&request](std::uint64_t remaining) { return CancellableRealSleep(remaining, request); }, [] {});
    ThreadCancel::Check();
}

static void SleepUntilComplete(std::uint64_t nanos) {
    ThreadCancel::Check();
    SleepWake::Request request{nanos};
    SleepThroughHostStalls(nanos, false, [&request](std::uint64_t remaining) { return SleepWake::Sleep(remaining, request); }, [] { ParkCurrentGuestThread_nid_no_patch(); });
    ThreadCancel::Check();
}

int APS5_VABI sceKernelUsleep_nid_postfix(KernelUseconds microseconds) {
    TraceSleep(__builtin_return_address(0), microseconds);
    SleepUntilComplete(static_cast<std::uint64_t>(microseconds) * 1000ULL);
    return 0;
}

static int SleepForRequest(const KernelTimespec* rqtp, bool cancellable) {
    constexpr int guestFault = 14;
    constexpr int guestInvalid = 22;
    KernelTimespec request{};
    const int savedErrno = errno;
    const bool readable = ReadGuestTime(&request, rqtp, sizeof(request));
    errno = savedErrno;
    if (!readable) return guestFault;
    rqtp = &request;
    if (rqtp->tv_nsec < 0 || rqtp->tv_nsec >= 1000000000LL) return guestInvalid;
    constexpr std::int64_t longestSleepSeconds = INT32_MAX / 2;
    if (rqtp->tv_sec >= 0) {
        const auto nanos = static_cast<std::uint64_t>(
                               std::min(static_cast<std::int64_t>(rqtp->tv_sec), longestSleepSeconds)) *
                           1000000000ULL + static_cast<std::uint64_t>(rqtp->tv_nsec);
        if (cancellable) CancellableSleep(nanos);
        else SleepUntilComplete(nanos);
    }
    return 0;
}

int APS5_VABI sceKernelNanosleep(const KernelTimespec* rqtp, KernelTimespec* rmtp) {
    const int error = SleepForRequest(rqtp, false);
    return error == 0 ? 0 : SceKernelError(error);
}

int APS5_VABI nanosleep_nid_postfix(const KernelTimespec* rqtp, KernelTimespec* rmtp) {
    const int error = SleepForRequest(rqtp, true);
    if (error == 0) return 0;
    *__error_nid_postfix() = error;
    return -1;
}

int APS5_VABI _nanosleep_nid_postfix(const KernelTimespec* rqtp, KernelTimespec* rmtp) {
    return nanosleep_nid_postfix(rqtp, rmtp);
}

int APS5_VABI usleep_nid_postfix(KernelUseconds microseconds) {
    CancellableSleep(static_cast<std::uint64_t>(microseconds) * 1000ULL);
    return 0;
}

#ifdef _WIN32
int APS5_VABI ClockTimeWin32ErrorToGuestErrno_nid_no_patch(std::uint32_t error) {
    if (error == ERROR_NOACCESS) return GUEST_EFAULT;
    if (error == ERROR_ACCESS_DENIED) return GUEST_EPERM;
    return GUEST_EIO;
}

static bool InvariantTsc() {
    static const bool invariant = GuestCpu::Cpuid(0x80000000u, 0)[0] >= 0x80000007u && (GuestCpu::Cpuid(0x80000007u, 0)[3] & (1u << 8u)) != 0;
    return invariant;
}

bool HostThreadCpuNanos_nid_no_patch(void* thread, std::uint64_t* nanos) {
    if (InvariantTsc()) {
        const std::uint64_t frequency = HostTscFrequency_nid_no_patch();
        ULONG64 cycles = 0;
        if (!QueryThreadCycleTime(static_cast<HANDLE>(thread), &cycles)) return false;
        *nanos = cycles / frequency * 1000000000ULL + cycles % frequency * 1000000000ULL / frequency;
        return true;
    }
    FILETIME creation{};
    FILETIME exitTime{};
    FILETIME kernel{};
    FILETIME user{};
    if (!GetThreadTimes(static_cast<HANDLE>(thread), &creation, &exitTime, &kernel, &user)) return false;
    const auto toTicks = [](const FILETIME& time) {
        return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    };
    *nanos = (toTicks(user) + toTicks(kernel)) * 100ULL;
    return true;
}

static bool ThreadCpuTimeNanos(std::uint64_t* nanos) {
    if (HostThreadCpuNanos_nid_no_patch(GetCurrentThread(), nanos)) return true;
    *__error_nid_postfix() = ClockTimeWin32ErrorToGuestErrno_nid_no_patch(GetLastError());
    return false;
}

static bool ProcessCpuTimeNanos(bool countKernel, std::uint64_t* nanos) {
    FILETIME creation{};
    FILETIME exitTime{};
    FILETIME kernel{};
    FILETIME user{};
    if (!GetProcessTimes(GetCurrentProcess(), &creation, &exitTime, &kernel, &user)) {
        *__error_nid_postfix() = ClockTimeWin32ErrorToGuestErrno_nid_no_patch(GetLastError());
        return false;
    }
    const auto toTicks = [](const FILETIME& time) {
        return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    };
    *nanos = (toTicks(user) + (countKernel ? toTicks(kernel) : 0ULL)) * 100ULL;
    return true;
}

#else
#ifdef __APPLE__
enum class HostThreadClockUnit : int { Unknown, Nanoseconds, TimebaseTicks };

static constexpr std::uint64_t HOST_THREAD_CLOCK_UNIT_MIN_NANOS = 10000000ULL;
static std::atomic<HostThreadClockUnit> hostThreadClockUnit{HostThreadClockUnit::Unknown};

static bool MachThreadInfoNanos(mach_port_t thread, std::uint64_t* nanos) {
    thread_basic_info_data_t info{};
    mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
    if (thread_info(thread, THREAD_BASIC_INFO, reinterpret_cast<thread_info_t>(&info), &count) != KERN_SUCCESS) return false;
    const auto microseconds = (static_cast<std::uint64_t>(info.user_time.seconds) + static_cast<std::uint64_t>(info.system_time.seconds)) * 1000000ULL +
        static_cast<std::uint64_t>(info.user_time.microseconds) + static_cast<std::uint64_t>(info.system_time.microseconds);
    *nanos = microseconds * 1000ULL;
    return true;
}

static std::uint64_t HostTimebaseFrequency() {
    static const std::uint64_t frequency = [] {
        std::int64_t value = 0;
        std::size_t size = sizeof(value);
        if (sysctlbyname("hw.tbfrequency", &value, &size, nullptr, 0) != 0)
            throw std::system_error(errno, std::generic_category(), "clock_gettime: reading hw.tbfrequency");
        if (value <= 0 || value > 1000000000LL) throw std::runtime_error("clock_gettime: hw.tbfrequency out of range");
        return static_cast<std::uint64_t>(value);
    }();
    return frequency;
}

static std::uint64_t TimebaseTicksToNanos(std::uint64_t ticks) {
    const std::uint64_t frequency = HostTimebaseFrequency();
    return ticks / frequency * 1000000000ULL + ticks % frequency * 1000000000ULL / frequency;
}

static std::uint64_t HostThreadClockValue() {
    struct timespec time{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time) != 0)
        throw std::system_error(errno, std::generic_category(), "clock_gettime: reading the host thread CPU clock");
    return static_cast<std::uint64_t>(time.tv_sec) * 1000000000ULL + static_cast<std::uint64_t>(time.tv_nsec);
}

static bool WithinOnePercent(std::uint64_t value, std::uint64_t reference) {
    const std::uint64_t difference = value > reference ? value - reference : reference - value;
    return difference <= reference / 100;
}

static std::uint64_t HostThreadClockNanos(HostThreadClockUnit unit, std::uint64_t value) {
    return unit == HostThreadClockUnit::TimebaseTicks ? TimebaseTicksToNanos(value) : value;
}

bool HostMachThreadCpuNanos_nid_no_patch(unsigned int thread, std::uint64_t* nanos) {
    if (thread != pthread_mach_thread_np(pthread_self())) return MachThreadInfoNanos(thread, nanos);
    HostThreadClockUnit unit = hostThreadClockUnit.load(std::memory_order_acquire);
    if (unit != HostThreadClockUnit::Unknown) {
        *nanos = HostThreadClockNanos(unit, HostThreadClockValue());
        return true;
    }
    std::uint64_t reference = 0;
    if (!MachThreadInfoNanos(thread, &reference)) return false;
    const std::uint64_t value = HostThreadClockValue();
    if (reference < HOST_THREAD_CLOCK_UNIT_MIN_NANOS) {
        *nanos = reference;
        return true;
    }
    if (WithinOnePercent(value, reference))
        unit = HostThreadClockUnit::Nanoseconds;
    else if (WithinOnePercent(TimebaseTicksToNanos(value), reference))
        unit = HostThreadClockUnit::TimebaseTicks;
    else
        throw std::runtime_error("clock_gettime: the host thread CPU clock counts neither nanoseconds nor timebase ticks");
    hostThreadClockUnit.store(unit, std::memory_order_release);
    *nanos = HostThreadClockNanos(unit, value);
    return true;
}

static std::uint64_t CurrentThreadCpuNanos() {
    std::uint64_t nanos = 0;
    if (!HostMachThreadCpuNanos_nid_no_patch(pthread_mach_thread_np(pthread_self()), &nanos))
        throw std::runtime_error("clock_gettime: thread_info failed");
    return nanos;
}
#endif

static bool ProcessCpuTimeNanos(bool countSystem, std::uint64_t* nanos) {
    struct rusage usage{};
    if (::getrusage(RUSAGE_SELF, &usage) != 0) {
        *__error_nid_postfix() = GuestErrnoFromHost_nid_no_patch(errno);
        return false;
    }
    const auto toMicros = [](const struct timeval& time) {
        return static_cast<std::uint64_t>(time.tv_sec) * 1000000ULL + static_cast<std::uint64_t>(time.tv_usec);
    };
    *nanos = (toMicros(usage.ru_utime) + (countSystem ? toMicros(usage.ru_stime) : 0ULL)) * 1000ULL;
    return true;
}
#endif

static constexpr int SLOW_CLOCK_ID = 20;

#ifdef APS5_SLEEP_HOLD_TESTING
std::uint64_t HeldGuestSleepsForTesting() {
    auto& stall = Stall();
    std::lock_guard lock(stall.mutex);
    return stall.held;
}

std::uint64_t GuestSleepHoldEntriesForTesting() {
    auto& stall = Stall();
    std::lock_guard lock(stall.mutex);
    return stall.waitEntries;
}

std::uint64_t HoldingGuestSleepsForTesting() {
    auto& stall = Stall();
    std::lock_guard lock(stall.mutex);
    return stall.holding;
}

std::uint64_t ChainHoldingGuestSleepsForTesting() {
    auto& stall = Stall();
    std::lock_guard lock(stall.mutex);
    return stall.chaining;
}

void SetBeforeGuestSleepWatchHookForTesting(void (*hook)()) {
    Stall().beforeWatch.store(hook);
}

std::uint64_t LastHeldSleepPausedCreditForTesting() {
    return Stall().pausedCredit.load();
}

bool GuestSleepWatchesLinkedForTesting() {
    auto& pause = ClockPause();
    std::lock_guard lock(pause.mutex);
    return pause.deadlines != nullptr;
}

void SetGuestSleepWatchHooksForTesting(void (*locked)(), void (*teardown)()) {
    Stall().watchLocked.store(locked);
    Stall().watchTeardown.store(teardown);
}

std::uint64_t GuestClockResumeWaitersForTesting() {
    auto& pause = ClockPause();
    std::lock_guard lock(pause.mutex);
    return pause.resumeWaiters;
}
#endif

#ifdef APS5_MQUEUE_TESTING
static std::atomic<RealtimeClockHookForTesting> g_realtimeClockHookForTesting{nullptr};

void SetRealtimeClockHookForTesting(RealtimeClockHookForTesting hook) {
    g_realtimeClockHookForTesting.store(hook, std::memory_order_release);
}
#endif

static int ReadClock(int clockId, KernelTimespec* tp) {
#ifdef APS5_MQUEUE_TESTING
    if (clockId == 0) {
        if (const auto hook = g_realtimeClockHookForTesting.load(std::memory_order_acquire)) return hook(tp);
    }
#endif
    if (clockId == 21) {
        if (ReadClock(2, tp) != 0) return -1;
        tp->tv_nsec -= tp->tv_nsec % 1000;
        return 0;
    }
    if (clockId == SLOW_CLOCK_ID) {
        KernelTimespec monotonic{};
        if (ReadClock(4, &monotonic) != 0) return -1;
        constexpr std::int64_t ticksPerSecond = 32768;
        const auto ticks = monotonic.tv_sec * ticksPerSecond
            + monotonic.tv_nsec * ticksPerSecond / 1000000000;
        tp->tv_sec = ticks / ticksPerSecond;
        tp->tv_nsec = (ticks % ticksPerSecond) * 1000000 / ticksPerSecond * 1000;
        return 0;
    }
    if (IsCpuClock(clockId)) {
        const int id = static_cast<int>(static_cast<std::uint32_t>(clockId) & CPU_CLOCK_ID_MASK);
        const bool process = (static_cast<std::uint32_t>(clockId) & CPU_CLOCK_PROCESS_BIT) != 0;
        if (process && id == getpid_nid_postfix()) return ReadClock(GUEST_CLOCK_PROCESS_CPUTIME_ID, tp);
        std::uint64_t nanos = 0;
        if (process || !GuestThreadCpuNanos(id, &nanos)) {
            *__error_nid_postfix() = GUEST_EINVAL;
            return -1;
        }
        tp->tv_sec = static_cast<std::int64_t>(nanos / 1000000000ULL);
        tp->tv_nsec = static_cast<std::int64_t>(nanos % 1000000000ULL);
        return 0;
    }
    if (clockId == 1 || clockId == 2) {
        std::uint64_t nanos = 0;
        if (!ProcessCpuTimeNanos(clockId == 2, &nanos)) return -1;
        tp->tv_sec = static_cast<std::int64_t>(nanos / 1000000000ULL);
        tp->tv_nsec = static_cast<std::int64_t>(nanos % 1000000000ULL);
        return 0;
    }
#ifdef _WIN32
    if (clockId == 0 || clockId == 9) {
        FILETIME ft{};
        GetSystemTimePreciseAsFileTime(&ft);
        std::uint64_t t = (static_cast<std::uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
        t -= 116444736000000000ULL;
        t *= 100ULL;
        tp->tv_sec = static_cast<std::int64_t>(t / 1000000000ULL);
        tp->tv_nsec = static_cast<std::int64_t>(t % 1000000000ULL);
        return 0;
    }
    if (clockId == 10 || clockId == 13) {
        FILETIME ft{};
        GetSystemTimeAsFileTime(&ft);
        std::uint64_t t = (static_cast<std::uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
        t -= 116444736000000000ULL;
        t *= 100ULL;
        tp->tv_sec = static_cast<std::int64_t>(t / 1000000000ULL);
        tp->tv_nsec = clockId == 13 ? 0 : static_cast<std::int64_t>(t % 1000000000ULL);
        return 0;
    }
    if (clockId == 4 || clockId == 5 || clockId == 7 || clockId == 8 || clockId == 11 || clockId == 12) {
        std::uint64_t nanos = GetMonotonicNanos();
        tp->tv_sec = static_cast<std::int64_t>(nanos / 1000000000ULL);
        tp->tv_nsec = static_cast<std::int64_t>(nanos % 1000000000ULL);
        return 0;
    }
    if (clockId == 14 || clockId == 15) {
        std::uint64_t nanos = 0;
        if (!(clockId == 14 ? ThreadCpuTimeNanos(&nanos) : ProcessCpuTimeNanos(true, &nanos))) return -1;
        tp->tv_sec = static_cast<std::int64_t>(nanos / 1000000000ULL);
        tp->tv_nsec = static_cast<std::int64_t>(nanos % 1000000000ULL);
        return 0;
    }
    throw std::runtime_error(std::string("clock_gettime") + ": unsupported clock_id " + std::to_string(clockId));
#else
    clockid_t nativeId;
    switch (clockId) {
        case 0:
        case 9:
            nativeId = CLOCK_REALTIME;
            break;
        case 10:
        case 13:
#ifdef CLOCK_REALTIME_COARSE
            nativeId = CLOCK_REALTIME_COARSE;
#else
            nativeId = CLOCK_REALTIME;
#endif
            break;
        case 4:
        case 7:
        case 11:
            nativeId = CLOCK_MONOTONIC;
            break;
        case 5:
        case 8:
        case 12:
            nativeId = CLOCK_MONOTONIC;
            break;
        case 14:
            nativeId = CLOCK_THREAD_CPUTIME_ID;
            break;
        case 15:
            nativeId = CLOCK_PROCESS_CPUTIME_ID;
            break;
        default:
            throw std::runtime_error(std::string("clock_gettime") + ": unsupported clock_id " + std::to_string(clockId));
    }
#ifdef __APPLE__
    if (clockId == 14) {
        const std::uint64_t nanos = CurrentThreadCpuNanos();
        tp->tv_sec = static_cast<std::int64_t>(nanos / 1000000000ULL);
        tp->tv_nsec = static_cast<std::int64_t>(nanos % 1000000000ULL);
        return 0;
    }
#endif
    if (nativeId == CLOCK_MONOTONIC) {
        const std::uint64_t nanos = GetMonotonicNanos();
        tp->tv_sec = static_cast<std::int64_t>(nanos / 1000000000ULL);
        tp->tv_nsec = static_cast<std::int64_t>(nanos % 1000000000ULL);
        return 0;
    }
    struct timespec ts{};
    if (clock_gettime(nativeId, &ts) != 0) {
        return -1;
    }
    tp->tv_sec = static_cast<std::int64_t>(ts.tv_sec);
    tp->tv_nsec = clockId == 13 ? 0 : static_cast<std::int64_t>(ts.tv_nsec);
    return 0;
#endif
}

static bool MeasuredInvalidClock(int clockId) {
    return clockId == 3 || clockId == 6 || (clockId >= 22 && clockId < 32);
}

static bool MeasuredIoErrorClock(int clockId) {
    return clockId >= 16 && clockId <= 19;
}

int APS5_VABI clock_gettime_nid_postfix(int clockId, KernelTimespec* tp) {
    if (!IsCpuClock(clockId) && (clockId < 0 || clockId >= 32 || MeasuredInvalidClock(clockId))) {
        *__error_nid_postfix() = GUEST_EINVAL;
        return -1;
    }
    if (MeasuredIoErrorClock(clockId)) {
        *__error_nid_postfix() = GUEST_EIO;
        return -1;
    }
    KernelTimespec value{};
    if (clockId == GUEST_CLOCK_PROCESS_CPUTIME_ID) {
        const auto elapsed = GetMonotonicNanos() - GetStartNanos();
        value.tv_sec = static_cast<std::int64_t>(elapsed / 1000000000ULL);
        value.tv_nsec = static_cast<std::int64_t>(elapsed % 1000000000ULL);
    } else if (ReadClock(clockId, &value) != 0) {
        return -1;
    }
    if (tp == nullptr || !GuestCopyOut_nid_no_patch(tp, &value, sizeof(value))) {
        *__error_nid_postfix() = GUEST_EFAULT;
        return -1;
    }
    return 0;
}

int APS5_VABI gettimeofday_nid_postfix(KernelTimeval* output, KernelTimezone* zoneOutput) {
    KernelTimeval current{};
    auto* tv = &current;
    KernelTimezone zone{};
#ifdef _WIN32
    FILETIME ft{};
    GetSystemTimePreciseAsFileTime(&ft);
    std::uint64_t t = (static_cast<std::uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    t -= 116444736000000000ULL;
    tv->tv_sec = static_cast<std::int64_t>(t / 10000000ULL);
    tv->tv_usec = static_cast<std::int64_t>((t % 10000000ULL) / 10ULL);
#else
    struct timeval native{};
    if (gettimeofday(&native, nullptr) != 0) {
        return -1;
    }
    tv->tv_sec = static_cast<std::int64_t>(native.tv_sec);
    tv->tv_usec = static_cast<std::int64_t>(native.tv_usec);
#endif
    if (output != nullptr && !GuestCopyOut_nid_no_patch(output, &current, sizeof(current))) {
        *__error_nid_postfix() = 14;
        return -1;
    }
    if (zoneOutput != nullptr && !GuestCopyOut_nid_no_patch(zoneOutput, &zone, sizeof(zone))) {
        *__error_nid_postfix() = 14;
        return -1;
    }
    return 0;
}

int APS5_VABI clock_getres_nid_postfix(int clockId, KernelTimespec* res) {
    if (res == nullptr) return 0;
    if (IsCpuClock(clockId)) clockId = GUEST_CLOCK_THREAD_CPUTIME_ID;
    KernelTimespec value{};
    switch (clockId) {
        case 0:
        case 4:
        case 5:
        case 7:
        case 8:
        case 9:
        case 10:
        case 11:
        case 12:
            value = {0, 81};
            break;
        case 1:
        case 2:
            value = {0, 1000000};
            break;
        case 13:
            value = {1, 0};
            break;
        case GUEST_CLOCK_THREAD_CPUTIME_ID:
        case 21:
            value = {0, 1000};
            break;
        default:
            *__error_nid_postfix() = GUEST_EINVAL;
            return -1;
    }
    if (!GuestCopyOut_nid_no_patch(res, &value, sizeof(value))) {
        *__error_nid_postfix() = GUEST_EFAULT;
        return -1;
    }
    return 0;
}

int APS5_VABI clock_settime_nid_postfix(int clockId, const KernelTimespec* tp) {
    if (tp == nullptr) {
        *__error_nid_postfix() = GUEST_EINVAL;
        return -1;
    }
    KernelTimespec time{};
    if (!ReadGuestTime(&time, tp, sizeof(time))) {
        *__error_nid_postfix() = GUEST_EFAULT;
        return -1;
    }
    if (time.tv_sec < 0 || time.tv_nsec < 0 || time.tv_nsec >= 1000000000LL) {
        *__error_nid_postfix() = GUEST_EINVAL;
        return -1;
    }
    if (clockId == 16 || clockId == 17) return 0;
    if (clockId != 0) {
        *__error_nid_postfix() = GUEST_EINVAL;
        return -1;
    }
    *__error_nid_postfix() = GUEST_EPERM;
    return -1;
}

int SetTimeOfDay_nid_no_patch(const KernelTimeval* tv, const KernelTimezone* tz) {
    if (tv == nullptr && tz == nullptr) return 0;
    KernelTimeval time{};
    if (tv != nullptr && !ReadGuestTime(&time, tv, sizeof(time))) {
        *__error_nid_postfix() = GUEST_EFAULT;
        return -1;
    }
    if (tz != nullptr) {
        KernelTimezone zone{};
        if (!ReadGuestTime(&zone, tz, sizeof(zone))) {
            *__error_nid_postfix() = GUEST_EFAULT;
            return -1;
        }
        static_cast<void>(zone);
        *__error_nid_postfix() = GUEST_EPERM;
        return -1;
    }
    if (time.tv_sec < 0 || time.tv_usec < 0 || time.tv_usec >= 1000000LL) {
        *__error_nid_postfix() = GUEST_EINVAL;
        return -1;
    }
    *__error_nid_postfix() = GUEST_EPERM;
    return -1;
}

// ---------------------------------------------------------------------------
// Moved as-is (not yet implemented) from the monolithic libkernel/Export.cpp.
// ---------------------------------------------------------------------------

static constexpr int SceKernelErrorEfault = static_cast<int>(0x8002000e);

using HostZone = SonyHostTimeZone;

static HostZone HostZoneAt(std::int64_t utcTime) {
    return SonyHostZoneAt_nid_no_patch(utcTime);
}

static std::int64_t HostDaylightAmount(std::int64_t utcTime) {
    return SonyHostDaylightAmount_nid_no_patch(utcTime);
}

static std::int64_t LatestDaylightAmount(std::int64_t utcTime) {
    const std::int64_t amount = HostDaylightAmount(utcTime);
#ifdef _WIN32
    return amount;
#else
    if (amount != 0) return amount;
    constexpr std::int64_t monthSeconds = 2629746;
    constexpr std::int64_t earliest = -2208988800LL;
    constexpr std::int64_t latest = 2147483647LL;
    for (std::int64_t time = std::min(utcTime, latest); time > earliest; time -= monthSeconds) {
        const HostZone zone = HostZoneAt(time);
        if (zone.daylight != 0) return zone.daylight;
    }
    return 0;
#endif
}

static std::string HostZoneIdentity() {
    const char* const variable = std::getenv("TZ");
    std::string identity = variable == nullptr ? "-" : std::string("=") + variable;
#ifdef _WIN32
    if (variable != nullptr && variable[0] != 0) return identity;
    TIME_ZONE_INFORMATION system{};
    if (GetTimeZoneInformation(&system) != TIME_ZONE_ID_INVALID) identity.append(reinterpret_cast<const char*>(&system), sizeof(system));
#else
    if (variable != nullptr && variable[0] != ':') return identity;
    struct stat file{};
    const int savedErrno = errno;
    if (::stat("/etc/localtime", &file) == 0) {
        for (const auto value : {static_cast<std::int64_t>(file.st_dev), static_cast<std::int64_t>(file.st_ino), static_cast<std::int64_t>(file.st_mtime)})
            identity += ' ' + std::to_string(value);
    }
    errno = savedErrno;
#endif
    return identity;
}

static std::int64_t DaylightAmountAt(std::int64_t utcTime, const HostZone& zone) {
    if (zone.daylight != 0) return zone.daylight;
    struct Memo {
        std::string identity;
        std::int64_t standardEast;
        std::int64_t day;
        std::int64_t amount;
    };
    static std::mutex& memoMutex = *new std::mutex();
    static std::optional<Memo>& memo = *new std::optional<Memo>();
    constexpr std::int64_t daySeconds = 86400;
    constexpr std::int64_t limit = std::numeric_limits<std::int64_t>::max() - 146097LL * daySeconds;
    const std::int64_t day = std::clamp(utcTime, -limit, limit) / daySeconds;
    const std::string identity = HostZoneIdentity();
    if (const std::unique_lock lock(memoMutex, std::try_to_lock); lock && memo && memo->day == day && memo->standardEast == zone.standardEast && memo->identity == identity) {
        return memo->amount;
    }
    const std::int64_t amount = LatestDaylightAmount(day * daySeconds);
    if (HostZoneIdentity() != identity) return amount;
    if (const std::unique_lock lock(memoMutex, std::try_to_lock); lock) memo = Memo{identity, zone.standardEast, day, amount};
    return amount;
}

#ifdef _WIN32
static bool SystemZoneTransition(std::int64_t utcTime, std::optional<std::int64_t>& transition) {
    struct Icu {
        void* (*open)(const char16_t* zone, std::int32_t length, const char* locale, int type, int* status);
        void (*close)(void* calendar);
        void (*setMillis)(void* calendar, double millis, int* status);
        signed char (*transitionDate)(const void* calendar, int type, double* millis, int* status);
    };
    static const std::optional<Icu> icu = []() -> std::optional<Icu> {
        const HMODULE module = LoadLibraryExW(L"icu.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (module == nullptr) return std::nullopt;
        const auto find = [module]<typename TFunction>(TFunction& function, const char* name) {
            function = reinterpret_cast<TFunction>(reinterpret_cast<void*>(GetProcAddress(module, name)));
            return function != nullptr;
        };
        Icu found{};
        if (!find(found.open, "ucal_open") || !find(found.close, "ucal_close") || !find(found.setMillis, "ucal_setMillis")
            || !find(found.transitionDate, "ucal_getTimeZoneTransitionDate")) return std::nullopt;
        return found;
    }();
    constexpr int gregorian = 1;
    constexpr int previousInclusive = 3;
    const char* const variable = std::getenv("TZ");
    if (!icu || (variable != nullptr && variable[0] != 0)) return false;
    static const std::string& icuZone = *new std::string(HostZoneIdentity());
    if (HostZoneIdentity() != icuZone) return false;
    int status = 0;
    void* const calendar = icu->open(nullptr, -1, "en_US", gregorian, &status);
    if (status > 0 || calendar == nullptr) return false;
    double millis = 0;
    icu->setMillis(calendar, static_cast<double>(utcTime) * 1000.0, &status);
    const bool found = icu->transitionDate(calendar, previousInclusive, &millis, &status) != 0;
    icu->close(calendar);
    if (status > 0) return false;
    if (found) transition = static_cast<std::int64_t>(millis / 1000.0);
    return true;
}
#endif

static constexpr std::int64_t EarliestZoneSearch = -2208988800LL;

static std::pair<std::int64_t, bool> HostClockState(std::int64_t utcTime) {
#ifndef _WIN32
    const std::time_t time = static_cast<std::time_t>(utcTime);
    std::tm local{};
    if (::localtime_r(&time, &local) != nullptr) return {local.tm_gmtoff, local.tm_isdst > 0};
#endif
    const HostZone zone = HostZoneAt(utcTime);
    return {zone.standardEast + zone.daylight, zone.daylight != 0};
}

static std::optional<std::int64_t> SearchZoneTransition(std::int64_t utcTime, std::int64_t earliest) {
    constexpr std::int64_t everyRule = 400 * 86400;
#ifdef _WIN32
    constexpr std::int64_t recentStep = 14 * 86400;
    constexpr std::int64_t earlierStep = recentStep;
#else
    constexpr std::int64_t recentStep = 43200;
    constexpr std::int64_t earlierStep = 6 * 86400;
#endif
    const auto state = HostClockState(utcTime);
    const auto same = [&state](std::int64_t time) { return HostClockState(time) == state; };
    for (std::int64_t after = utcTime; after > earliest;) {
        std::int64_t before = std::max(after - (utcTime - after < everyRule ? recentStep : earlierStep), earliest);
        if (utcTime - before > everyRule) {
#ifdef _WIN32
            return std::nullopt;
#else
            before = std::max(std::min(before, std::int64_t{2147483647}), earliest);
#endif
        }
        if (!same(before)) {
            while (after - before > 1) {
                const std::int64_t middle = before + (after - before) / 2;
                (same(middle) ? after : before) = middle;
            }
            return after;
        }
        after = before;
    }
    return std::nullopt;
}

static std::optional<std::int64_t> LastZoneTransition(std::int64_t utcTime) {
    struct Era {
        std::string identity;
        std::int64_t begin;
        std::int64_t end;
        std::optional<std::int64_t> transition;
    };
    static std::mutex& eraMutex = *new std::mutex();
    static std::optional<Era>& era = *new std::optional<Era>();
    constexpr std::int64_t limit = std::numeric_limits<std::int64_t>::max() - 146097LL * 86400LL;
    const std::int64_t time = std::clamp(utcTime, -limit, limit);
    const std::string identity = HostZoneIdentity();
    std::int64_t begin = EarliestZoneSearch;
    std::int64_t searched = EarliestZoneSearch;
    std::optional<std::int64_t> known;
    if (const std::unique_lock lock(eraMutex, std::try_to_lock); lock && era && era->begin <= time && era->identity == identity) {
        if (time <= era->end) return era->transition;
        begin = era->begin;
        searched = era->end;
        known = era->transition;
    }
    std::optional<std::int64_t> transition;
#ifdef _WIN32
    if (SystemZoneTransition(time, transition)) begin = EarliestZoneSearch;
    else
#endif
    {
        transition = SearchZoneTransition(time, searched);
        if (!transition) transition = known;
    }
    if (transition) begin = *transition;
    if (begin <= time && HostZoneIdentity() == identity) {
        if (const std::unique_lock lock(eraMutex, std::try_to_lock); lock) era = Era{identity, begin, time, transition};
    }
    return transition;
}

static KernelTimesec ZoneState(std::int64_t time, std::optional<std::int64_t> transition, const HostZone& zone) {
    return {transition.value_or(time), static_cast<std::uint32_t>(zone.standardEast), static_cast<std::uint32_t>(zone.daylight)};
}

int APS5_VABI sceKernelClockGetres(KernelClockid clock_id, KernelTimespec* tp) {
    if (tp == nullptr) return SceKernelErrorEfault;
    if (clock_getres_nid_postfix(static_cast<int>(clock_id), tp) != 0) return SceKernelError(*__error_nid_postfix());
    return 0;
}

int APS5_VABI sceKernelClockGettime(KernelClockid clock_id, KernelTimespec* tp) {
    if (tp == nullptr) return SceKernelErrorEfault;
    if (clock_gettime_nid_postfix(static_cast<int>(clock_id), tp) != 0) return SceKernelError(*__error_nid_postfix());
    return 0;
}

int APS5_VABI sceKernelConvertLocaltimeToUtc(int64_t local_time, int64_t reserved, int64_t* utc_time, KernelTimesec* timezone, int32_t* dst_seconds) {
    (void)reserved;
    const HostZone guess = HostZoneAt(local_time);
    const HostZone zone = HostZoneAt(local_time - guess.standardEast - guess.daylight);
    if (utc_time != nullptr) {
        const int64_t converted = local_time - zone.standardEast - zone.daylight;
        if (!GuestCopyOut_nid_no_patch(utc_time, &converted, sizeof(converted))) return SceKernelErrorEfault;
    }
    if (timezone != nullptr) {
        const KernelTimesec state = ZoneState(local_time, LastZoneTransition(local_time - zone.standardEast - zone.daylight), zone);
        if (!GuestCopyOut_nid_no_patch(timezone, &state, sizeof(state))) return SceKernelErrorEfault;
    }
    if (dst_seconds != nullptr) {
        const int32_t daylight = static_cast<int32_t>(HostDaylightAmount(local_time - zone.standardEast - zone.daylight));
        if (!GuestCopyOut_nid_no_patch(dst_seconds, &daylight, sizeof(daylight))) return SceKernelErrorEfault;
    }
    return 0;
}

int APS5_VABI sceKernelConvertUtcToLocaltime(int64_t utc_time, int64_t* local_time, KernelTimesec* st, int32_t* dst_sec) {
    const HostZone zone = HostZoneAt(utc_time);
    if (local_time != nullptr) {
        const int64_t converted = utc_time + zone.standardEast + zone.daylight;
        if (!GuestCopyOut_nid_no_patch(local_time, &converted, sizeof(converted))) GuestFault_nid_no_patch(__func__);
    }
    if (st != nullptr) {
        const KernelTimesec state = ZoneState(utc_time, LastZoneTransition(utc_time), zone);
        if (!GuestCopyOut_nid_no_patch(st, &state, sizeof(state))) GuestFault_nid_no_patch(__func__);
    }
    if (dst_sec != nullptr) {
        const int32_t daylight = static_cast<int32_t>(DaylightAmountAt(utc_time, zone));
        if (!GuestCopyOut_nid_no_patch(dst_sec, &daylight, sizeof(daylight))) GuestFault_nid_no_patch(__func__);
    }
    return 0;
}

int APS5_VABI sceKernelGettimeofday(KernelTimeval* tp) {
    if (tp == nullptr) return SceKernelErrorEfault;
    const int result = gettimeofday_nid_postfix(tp, nullptr);
    return result != 0 && *__error_nid_postfix() == 14 ? SceKernelErrorEfault : result;
}

namespace {

std::mutex guestTimezoneMutex;
bool guestTimezoneStored = false;
KernelTimezone guestTimezone{};

}

void SetGuestTimezone_nid_no_patch(std::int32_t minutesWest, std::int32_t daylightTime) {
    std::lock_guard lock(guestTimezoneMutex);
    guestTimezone = KernelTimezone{minutesWest, daylightTime};
    guestTimezoneStored = true;
}

void ResetGuestTimezone_nid_no_patch() {
    std::lock_guard lock(guestTimezoneMutex);
    guestTimezoneStored = false;
    guestTimezone = KernelTimezone{};
}

bool StoredGuestTimezone_nid_no_patch(std::int32_t* minutesEast, std::int32_t* daylightMinutes) {
    std::lock_guard lock(guestTimezoneMutex);
    if (!guestTimezoneStored) return false;
    if (minutesEast != nullptr) *minutesEast = guestTimezone.tz_minuteswest;
    if (daylightMinutes != nullptr) *daylightMinutes = guestTimezone.tz_dsttime;
    return true;
}

int APS5_VABI sceKernelGettimezone(KernelTimezone* tz) {
    if (tz == nullptr) return 0;
    KernelTimezone zone{};
    bool stored = false;
    {
        std::lock_guard lock(guestTimezoneMutex);
        stored = guestTimezoneStored;
        zone = guestTimezone;
    }
    if (!stored) {
        const HostZone current = HostZoneAt(static_cast<std::int64_t>(std::time(nullptr)));
        zone = KernelTimezone{static_cast<std::int32_t>(current.standardEast / 60), static_cast<std::int32_t>(current.daylight / 60)};
    }
    return GuestCopyOut_nid_no_patch(tz, &zone, sizeof(zone)) ? 0 : SceKernelErrorEfault;
}

uint64_t APS5_VABI sceKernelReadTsc(void) {
    if (!PauseEnabled()) return GuestCpu::ReadTsc();
    return PausedTsc();
}

std::uint64_t APS5_VABI HostTscFrequency_nid_no_patch() {
    static const std::uint64_t frequency = [] {
        const CurrentCpuPin pin;
        const std::uint64_t startNanos = RawMonotonicNanos();
        const std::uint64_t startTicks = GuestCpu::ReadTsc();
        TimedWait::SleepNanos(20000000ULL);
        const std::uint64_t elapsedNanos = RawMonotonicNanos() - startNanos;
        const std::uint64_t elapsedTicks = GuestCpu::ReadTsc() - startTicks;
        return static_cast<std::uint64_t>(static_cast<long double>(elapsedTicks) * 1000000000.0L / static_cast<long double>(elapsedNanos));
    }();
    return frequency;
}

uint64_t APS5_VABI sceKernelGetTscFrequency(void) {
    static const std::uint64_t frequency = static_cast<std::uint64_t>(static_cast<double>(HostTscFrequency_nid_no_patch()) / TimeScale());
    return frequency;
}

std::int64_t APS5_VABI sceKernelGetCpuFrequency(void) {
    return static_cast<std::int64_t>(sceKernelGetTscFrequency());
}

unsigned int APS5_VABI sceKernelSleep(unsigned int seconds) {
    SleepUntilComplete(static_cast<std::uint64_t>(seconds) * 1000000000ULL);
    return 0;
}

}

namespace {
const bool clockResolutionRegistered = (RegisterClockGetres_nid_no_patch(&sceKernelClockGetres), true);
}
