#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"
#include <array>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <stdexcept>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#endif

static constexpr int SCE_OK = 0;

static constexpr int GUEST_CLOCK_REALTIME = 0;
static constexpr int GUEST_CLOCK_VIRTUAL = 1;
static constexpr int GUEST_CLOCK_PROF = 2;
static constexpr int GUEST_CLOCK_MONOTONIC = 4;
static constexpr int GUEST_CLOCK_UPTIME = 5;
static constexpr int GUEST_CLOCK_UPTIME_PRECISE = 7;
static constexpr int GUEST_CLOCK_UPTIME_FAST = 8;
static constexpr int GUEST_CLOCK_REALTIME_PRECISE = 9;
static constexpr int GUEST_CLOCK_REALTIME_FAST = 10;
static constexpr int GUEST_CLOCK_MONOTONIC_PRECISE = 11;
static constexpr int GUEST_CLOCK_MONOTONIC_FAST = 12;
static constexpr int GUEST_CLOCK_SECOND = 13;
static constexpr int GUEST_CLOCK_THREAD_CPUTIME_ID = 14;
static constexpr int GUEST_CLOCK_PROCESS_CPUTIME_ID = 15;

static constexpr std::int64_t NANOS_PER_SECOND = 1000000000LL;
static constexpr std::int64_t NANOS_PER_MILLISECOND = 1000000LL;
static constexpr std::int64_t BURN_NANOS = 200 * NANOS_PER_MILLISECOND;
static constexpr std::int64_t IDLE_LIMIT_NANOS = 100 * NANOS_PER_MILLISECOND;
static constexpr std::int64_t GIVE_UP_NANOS = 10 * NANOS_PER_SECOND;

#define Require(...) do { if (!(__VA_ARGS__)) { std::fprintf(stderr, "Require failed: %s at line %d\n", #__VA_ARGS__, __LINE__); std::abort(); } } while (false)

template<typename TCall>
static bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    return false;
}

static void SetTimeZone(const char* zone) {
#ifdef _WIN32
    Require(_putenv_s("TZ", zone) == 0);
    _tzset();
#else
    Require(setenv("TZ", zone, 1) == 0);
    tzset();
#endif
}

static bool OmittedResolutionSucceeds() {
    constexpr int clocks[] = {0, 1, 2, 4, 5, 7, 8, 9, 10, 11, 12, 13, 14, 15, 21, 3, 6, 9999, -1, INT_MIN, INT_MAX};
    for (const int clock : clocks) {
        *__error_nid_postfix() = 77;
        try {
            if (clock_getres_nid_postfix(clock, nullptr) == SCE_OK && *__error_nid_postfix() == 77) continue;
        } catch (const std::runtime_error&) {
        }
        std::fprintf(stderr, "clock_getres(%d, nullptr) must succeed without changing errno\n", clock);
        return false;
    }
    return true;
}

static void OutOfRangeResolutionIsInvalid() {
    constexpr int einval = static_cast<int>(0x80020016u);
    for (const int clockId : {32, 100, INT_MAX}) {
        KernelTimespec resolution{-1, -1};
        *__error_nid_postfix() = 0;
        Require(clock_getres_nid_postfix(clockId, &resolution) == -1 && *__error_nid_postfix() == 22);
        Require(sceKernelClockGetres(clockId, &resolution) == einval);
        Require(resolution.tv_sec == -1 && resolution.tv_nsec == -1);
    }
    constexpr int fault = static_cast<int>(0x8002000eu);
    Require(sceKernelClockGetres(GUEST_CLOCK_REALTIME, nullptr) == fault);
    Require(sceKernelClockGetres(32, nullptr) == fault);
}

static void OmittedTimeIsFaultAfterClockValidation() {
    constexpr int fault = static_cast<int>(0x8002000eu);
    for (const int clockId : {GUEST_CLOCK_REALTIME, GUEST_CLOCK_VIRTUAL, GUEST_CLOCK_PROF, GUEST_CLOCK_MONOTONIC,
             GUEST_CLOCK_UPTIME, GUEST_CLOCK_UPTIME_PRECISE, GUEST_CLOCK_UPTIME_FAST,
             GUEST_CLOCK_REALTIME_PRECISE, GUEST_CLOCK_REALTIME_FAST,
             GUEST_CLOCK_MONOTONIC_PRECISE, GUEST_CLOCK_MONOTONIC_FAST,
             GUEST_CLOCK_SECOND, GUEST_CLOCK_THREAD_CPUTIME_ID, GUEST_CLOCK_PROCESS_CPUTIME_ID}) {
        *__error_nid_postfix() = 0;
        Require(clock_gettime_nid_postfix(clockId, nullptr) == -1 && *__error_nid_postfix() == 14);
        Require(sceKernelClockGettime(clockId, nullptr) == fault);
    }
    for (const int clockId : {3, 6, 22, 31}) {
        *__error_nid_postfix() = 0;
        Require(clock_gettime_nid_postfix(clockId, nullptr) == -1 && *__error_nid_postfix() == 22);
        Require(sceKernelClockGettime(clockId, nullptr) == fault);
    }
    for (const int clockId : {16, 19}) {
        *__error_nid_postfix() = 0;
        Require(clock_gettime_nid_postfix(clockId, nullptr) == -1 && *__error_nid_postfix() == 5);
        Require(sceKernelClockGettime(clockId, nullptr) == fault);
    }
    Require(sceKernelClockGettime(21, nullptr) == fault);
}

static void BadTimePointersFault() {
    constexpr std::size_t page = 0x4000;
    void* memory = nullptr;
    Require(sceKernelMapFlexibleMemory(&memory, page, 3, 0) == 0 && memory != nullptr);
    Require(sceKernelMprotect(memory, page, 1) == 0);
    auto* readOnly = static_cast<KernelTimespec*>(memory);
    auto* unmapped = reinterpret_cast<KernelTimespec*>(std::uintptr_t{0x10});
    constexpr int fault = static_cast<int>(0x8002000eu);
    for (const int clockId : {GUEST_CLOCK_REALTIME, GUEST_CLOCK_MONOTONIC, GUEST_CLOCK_SECOND, GUEST_CLOCK_THREAD_CPUTIME_ID}) {
        for (auto* bad : {unmapped, readOnly}) {
            *__error_nid_postfix() = 0;
            Require(clock_gettime_nid_postfix(clockId, bad) == -1 && *__error_nid_postfix() == 14);
            *__error_nid_postfix() = 0;
            Require(clock_getres_nid_postfix(clockId, bad) == -1 && *__error_nid_postfix() == 14);
            Require(sceKernelClockGettime(clockId, bad) == fault);
            Require(sceKernelClockGetres(clockId, bad) == fault);
        }
    }
    Require(readOnly->tv_sec == 0 && readOnly->tv_nsec == 0);
}

static void InvalidClockIdFailsGettime() {
    KernelTimespec time{-1, -1};
    for (const int clockId : {-1, 999, 3, 6, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31}) {
        *__error_nid_postfix() = 0;
        Require(clock_gettime_nid_postfix(clockId, &time) == -1 && *__error_nid_postfix() == 22);
        Require(time.tv_sec == -1 && time.tv_nsec == -1);
        *__error_nid_postfix() = 0;
        Require(sceKernelClockGettime(clockId, &time) == static_cast<int>(0x80020016u));
        Require(time.tv_sec == -1 && time.tv_nsec == -1);
    }
}

static void ClockIoErrorIds() {
    for (const int clockId : {16, 17, 18, 19}) {
        KernelTimespec time{-1, -1};
        *__error_nid_postfix() = 0;
        Require(clock_gettime_nid_postfix(clockId, &time) == -1 && *__error_nid_postfix() == 5);
        Require(time.tv_sec == -1 && time.tv_nsec == -1);
        *__error_nid_postfix() = 0;
        Require(sceKernelClockGettime(clockId, &time) == static_cast<int>(0x80020005u) && *__error_nid_postfix() == 5);
        Require(time.tv_sec == -1 && time.tv_nsec == -1);
    }
}

static KernelTimespec Read(int clockId) {
    KernelTimespec time{-1, -1};
    Require(clock_gettime_nid_postfix(clockId, &time) == SCE_OK);
    Require(time.tv_sec >= 0);
    Require(time.tv_nsec >= 0 && time.tv_nsec < NANOS_PER_SECOND);
    return time;
}

static std::int64_t Nanos(int clockId) {
    const KernelTimespec time = Read(clockId);
    return time.tv_sec * NANOS_PER_SECOND + time.tv_nsec;
}

static void RequireNeverDecreases(int clockId) {
    std::int64_t previous = Nanos(clockId);
    for (int i = 0; i < 10000; ++i) {
        const std::int64_t current = Nanos(clockId);
        Require(current >= previous);
        previous = current;
    }
}

static void RequireResolution(int clockId, std::int64_t seconds, std::int64_t nanoseconds) {
    KernelTimespec resolution{-1, -1};
    *__error_nid_postfix() = 77;
    Require(clock_getres_nid_postfix(clockId, &resolution) == SCE_OK && *__error_nid_postfix() == 77);
    Require(resolution.tv_sec == seconds && resolution.tv_nsec == nanoseconds);
    resolution = {-1, -1};
    Require(sceKernelClockGetres(clockId, &resolution) == SCE_OK);
    Require(resolution.tv_sec == seconds && resolution.tv_nsec == nanoseconds);
}

static void ResolutionsAreTheConsoles() {
    for (const int clockId : {GUEST_CLOCK_REALTIME, GUEST_CLOCK_MONOTONIC, GUEST_CLOCK_UPTIME, GUEST_CLOCK_UPTIME_PRECISE, GUEST_CLOCK_UPTIME_FAST,
             GUEST_CLOCK_REALTIME_PRECISE, GUEST_CLOCK_REALTIME_FAST, GUEST_CLOCK_MONOTONIC_PRECISE, GUEST_CLOCK_MONOTONIC_FAST})
        RequireResolution(clockId, 0, 81);
    RequireResolution(GUEST_CLOCK_VIRTUAL, 0, NANOS_PER_MILLISECOND);
    RequireResolution(GUEST_CLOCK_PROF, 0, NANOS_PER_MILLISECOND);
    RequireResolution(GUEST_CLOCK_SECOND, 1, 0);
    RequireResolution(GUEST_CLOCK_THREAD_CPUTIME_ID, 0, 1000);
    RequireResolution(21, 0, 1000);
    constexpr int einval = static_cast<int>(0x80020016u);
    for (int clockId = 3; clockId < 32; ++clockId) {
        if (clockId == 4 || clockId == 5 || (clockId >= 7 && clockId <= 14) || clockId == 21) continue;
        KernelTimespec resolution{-1, -1};
        *__error_nid_postfix() = 0;
        Require(clock_getres_nid_postfix(clockId, &resolution) == -1 && *__error_nid_postfix() == 22);
        Require(resolution.tv_sec == -1 && resolution.tv_nsec == -1);
        Require(sceKernelClockGetres(clockId, &resolution) == einval);
        Require(resolution.tv_sec == -1 && resolution.tv_nsec == -1);
    }
    Read(GUEST_CLOCK_PROCESS_CPUTIME_ID);
}

static void Clock20UsesMonotonicTime() {
    constexpr int clockId = 20;
    constexpr std::int64_t tickCeilingNanos = 30518;
    constexpr std::int64_t microsecondTruncationNanos = 1000;
    const auto before = Nanos(GUEST_CLOCK_MONOTONIC);
    const auto posix = Nanos(clockId);
    KernelTimespec sceTime{-1, -1};
    Require(sceKernelClockGettime(clockId, &sceTime) == SCE_OK);
    const auto sce = sceTime.tv_sec * NANOS_PER_SECOND + sceTime.tv_nsec;
    const auto after = Nanos(GUEST_CLOCK_MONOTONIC);
    Require(before - tickCeilingNanos - microsecondTruncationNanos <= posix && posix <= sce && sce <= after);
    Require(posix % 1000 == 0 && sce % 1000 == 0);
}

static void SecondClockReportsWholeSeconds() {
    KernelTimespec sceSecond{-1, -1};
    Require(sceKernelClockGettime(GUEST_CLOCK_SECOND, &sceSecond) == SCE_OK);
    Require(sceSecond.tv_sec > 0 && sceSecond.tv_nsec == 0);

    std::int64_t previous = 0;
    for (int i = 0; i < 1000; ++i) {
        const KernelTimespec before = Read(GUEST_CLOCK_REALTIME);
        const KernelTimespec second = Read(GUEST_CLOCK_SECOND);
        const KernelTimespec after = Read(GUEST_CLOCK_REALTIME);
        Require(second.tv_nsec == 0);
        Require(second.tv_sec >= before.tv_sec - 1 && second.tv_sec <= after.tv_sec);
        Require(second.tv_sec >= previous);
        previous = second.tv_sec;
    }
}

static void Clock21TracksProcessCpuTime() {
    constexpr int clockId = 21;
    const auto before = Nanos(GUEST_CLOCK_PROF);
    const auto posix = Nanos(clockId);
    KernelTimespec sceTime{-1, -1};
    Require(sceKernelClockGettime(clockId, &sceTime) == SCE_OK);
    const auto sce = sceTime.tv_sec * NANOS_PER_SECOND + sceTime.tv_nsec;
    const auto after = Nanos(GUEST_CLOCK_PROF);
    Require(before - 999 <= posix && posix <= sce && sce <= after);
    Require(posix % 1000 == 0 && sce % 1000 == 0);
}

static void ProcessClocksAreOrdered() {
    for (int i = 0; i < 1000; ++i) {
        const std::int64_t user = Nanos(GUEST_CLOCK_VIRTUAL);
        const std::int64_t userAndSystem = Nanos(GUEST_CLOCK_PROF);
        Require(user <= userAndSystem);
    }
}

static std::int64_t ResourceUsageMicros(bool countSystem) {
    GuestResourceUsage usage{};
    Require(getrusage_nid_postfix(0, &usage) == SCE_OK);
    const auto toMicros = [](const KernelTimeval& time) { return time.tv_sec * 1000000LL + time.tv_usec; };
    return toMicros(usage.ru_utime) + (countSystem ? toMicros(usage.ru_stime) : 0LL);
}

static void ProcessClocksCarryResourceUsageMicroseconds() {
    const std::int64_t wallStart = Nanos(GUEST_CLOCK_MONOTONIC);
    volatile std::uint64_t work = 0;
    while (Nanos(GUEST_CLOCK_MONOTONIC) - wallStart < 30 * NANOS_PER_MILLISECOND)
        for (int i = 0; i < 100000; ++i) work = work + 1;
    for (int i = 0; i < 1000; ++i) {
        const std::int64_t userBefore = ResourceUsageMicros(false);
        const std::int64_t user = Nanos(GUEST_CLOCK_VIRTUAL);
        const std::int64_t userAfter = ResourceUsageMicros(false);
        Require(userBefore * 1000 <= user && user < (userAfter + 1) * 1000);
        const std::int64_t bothBefore = ResourceUsageMicros(true);
        const std::int64_t both = Nanos(GUEST_CLOCK_PROF);
        KernelTimespec sceTime{-1, -1};
        Require(sceKernelClockGettime(GUEST_CLOCK_PROF, &sceTime) == SCE_OK);
        const std::int64_t sce = sceTime.tv_sec * NANOS_PER_SECOND + sceTime.tv_nsec;
        const std::int64_t clock21 = Nanos(21);
        const std::int64_t bothAfter = ResourceUsageMicros(true);
        Require(bothBefore * 1000 <= both && both <= sce && sce < (bothAfter + 2) * 1000);
        Require(bothBefore * 1000 <= clock21 && clock21 < (bothAfter + 2) * 1000);
    }
}

static void ProcessElapsedClockAdvancesWhileSleeping() {
    const auto beforeStart = Nanos(GUEST_CLOCK_MONOTONIC);
    const auto elapsedStart = Nanos(GUEST_CLOCK_PROCESS_CPUTIME_ID);
    const auto afterStart = Nanos(GUEST_CLOCK_MONOTONIC);
    Require(sceKernelUsleep_nid_postfix(100000) == SCE_OK);
    const auto beforeEnd = Nanos(GUEST_CLOCK_MONOTONIC);
    const auto elapsedEnd = Nanos(GUEST_CLOCK_PROCESS_CPUTIME_ID);
    const auto afterEnd = Nanos(GUEST_CLOCK_MONOTONIC);
    Require(beforeEnd - afterStart <= elapsedEnd - elapsedStart);
    Require(elapsedEnd - elapsedStart <= afterEnd - beforeStart);
}

static void BusyProcessAccumulatesUserTime() {
    const std::int64_t wallStart = Nanos(GUEST_CLOCK_MONOTONIC);
    const std::int64_t profStart = Nanos(GUEST_CLOCK_PROF);
    const std::int64_t userStart = Nanos(GUEST_CLOCK_VIRTUAL);
    std::int64_t user = userStart;
    volatile std::uint64_t work = 0;
    while (user - userStart < BURN_NANOS) {
        Require(Nanos(GUEST_CLOCK_MONOTONIC) - wallStart < GIVE_UP_NANOS);
        for (int i = 0; i < 1000000; ++i) work = work + 1;
        const std::int64_t current = Nanos(GUEST_CLOCK_VIRTUAL);
        Require(current >= user);
        user = current;
    }
    Require(Nanos(GUEST_CLOCK_PROF) - profStart >= user - userStart);
}

static void IdleProcessAccumulatesNone() {
    const std::int64_t userStart = Nanos(GUEST_CLOCK_VIRTUAL);
    const std::int64_t profStart = Nanos(GUEST_CLOCK_PROF);
    Require(sceKernelUsleep_nid_postfix(200000) == SCE_OK);
    Require(Nanos(GUEST_CLOCK_VIRTUAL) - userStart <= IDLE_LIMIT_NANOS);
    Require(Nanos(GUEST_CLOCK_PROF) - profStart <= IDLE_LIMIT_NANOS);
}

static std::int64_t Microseconds() {
    KernelTimeval time{-1, -1};
    Require(gettimeofday_nid_postfix(&time, nullptr) == SCE_OK);
    return time.tv_sec * 1000000LL + time.tv_usec;
}

static void XtimeTicksAreGettimeofdayMicroseconds() {
    for (int i = 0; i < 100; ++i) {
        const std::int64_t before = Microseconds();
        const std::int64_t ticks = _Xtime_get_ticks_nid_postfix();
        const std::int64_t after = Microseconds();
        Require(before <= ticks && ticks <= after);
    }
}

static void CalendarConversionsInitializeTheirState() {
    SetTimeZone("UTC0");
    constexpr std::uint64_t sentinel = 0xa5a5a5a5a5a5a5a5ull;
    struct GuardedState {
        std::uint64_t before;
        KernelTimesec state;
        std::uint64_t after;
    };
    struct GuardedDst {
        std::int32_t seconds;
        std::uint32_t after;
    };
    static_assert(sizeof(GuardedDst) == 8);
    for (const auto seconds : std::array<std::int64_t, 4>{-86400, 0, 1767225600, 2147483648}) {
        GuardedState local{sentinel, {-1, 0xa5a5a5a5u, 0xa5a5a5a5u}, sentinel};
        std::int64_t utc = -1;
        std::int32_t dst = -1;
        Require(sceKernelConvertLocaltimeToUtc(seconds, 0, &utc, &local.state, &dst) == SCE_OK);
        Require(utc == seconds && dst == 0);
        Require(local.state.t == seconds && local.state.west_sec == 0 && local.state.dst_sec == 0);
        Require(local.before == sentinel && local.after == sentinel);
        GuardedState universal{sentinel, {-1, 0xa5a5a5a5u, 0xa5a5a5a5u}, sentinel};
        std::int64_t converted = -1;
        GuardedDst universalDst{-1, 0xa5a5a5a5u};
        Require(sceKernelConvertUtcToLocaltime(utc, &converted, &universal.state, &universalDst.seconds) == SCE_OK);
        Require(converted == seconds && universalDst.seconds == 0);
        Require(universalDst.after == 0xa5a5a5a5u);
        Require(universal.state.t == seconds && universal.state.west_sec == 0 && universal.state.dst_sec == 0);
        Require(universal.before == sentinel && universal.after == sentinel);
    }
    Require(sceKernelConvertLocaltimeToUtc(0, 0, nullptr, nullptr, nullptr) == SCE_OK);
    Require(sceKernelConvertUtcToLocaltime(0, nullptr, nullptr, nullptr) == SCE_OK);
    auto* const badTime = reinterpret_cast<std::int64_t*>(static_cast<std::uintptr_t>(0x10));
    auto* const badState = reinterpret_cast<KernelTimesec*>(static_cast<std::uintptr_t>(0x10));
    auto* const badDst = reinterpret_cast<std::int32_t*>(static_cast<std::uintptr_t>(0x10));
    Require(sceKernelConvertLocaltimeToUtc(0, 0, badTime, nullptr, nullptr) == static_cast<int>(0x8002000eu));
    Require(sceKernelConvertLocaltimeToUtc(0, 0, nullptr, badState, nullptr) == static_cast<int>(0x8002000eu));
    Require(sceKernelConvertLocaltimeToUtc(0, 0, nullptr, nullptr, badDst) == static_cast<int>(0x8002000eu));
    Require(Faults([&] { sceKernelConvertUtcToLocaltime(0, badTime, nullptr, nullptr); }));
    Require(Faults([&] { sceKernelConvertUtcToLocaltime(0, nullptr, badState, nullptr); }));
    Require(Faults([&] { sceKernelConvertUtcToLocaltime(0, nullptr, nullptr, badDst); }));
}

static void RequireSettimeError(int clockId, const KernelTimespec* time, int error) {
    *__error_nid_postfix() = 0;
    Require(clock_settime_nid_postfix(clockId, time) == -1 && *__error_nid_postfix() == error);
}

extern "C" int SetTimeOfDay_nid_no_patch(const KernelTimeval* tv, const KernelTimezone* tz);

static void SettimeFollowsTheMeasuredConsoleModel() {
    RequireSettimeError(GUEST_CLOCK_REALTIME, nullptr, 22);
    RequireSettimeError(GUEST_CLOCK_MONOTONIC, nullptr, 22);
    for (const std::uintptr_t bad : {std::uintptr_t{1}, std::uintptr_t{0x10}}) {
        RequireSettimeError(GUEST_CLOCK_REALTIME, reinterpret_cast<const KernelTimespec*>(bad), 14);
        RequireSettimeError(GUEST_CLOCK_MONOTONIC, reinterpret_cast<const KernelTimespec*>(bad), 14);
    }
    KernelTimespec stamp{};
    Require(clock_gettime_nid_postfix(GUEST_CLOCK_REALTIME, &stamp) == 0 && stamp.tv_sec > 0);
    const KernelTimespec negativeNanoseconds{0, -1};
    const KernelTimespec wholeSecondOfNanoseconds{0, NANOS_PER_SECOND};
    const KernelTimespec negativeSeconds{-1, 0};
    for (const int clockId : {GUEST_CLOCK_REALTIME, GUEST_CLOCK_MONOTONIC, 16})
        for (const KernelTimespec* time : {&negativeNanoseconds, &wholeSecondOfNanoseconds, &negativeSeconds})
            RequireSettimeError(clockId, time, 22);
    for (const int clockId : {GUEST_CLOCK_VIRTUAL, GUEST_CLOCK_PROF, 3, GUEST_CLOCK_MONOTONIC, GUEST_CLOCK_UPTIME, GUEST_CLOCK_UPTIME_PRECISE,
             GUEST_CLOCK_UPTIME_FAST, GUEST_CLOCK_REALTIME_PRECISE, GUEST_CLOCK_REALTIME_FAST, GUEST_CLOCK_MONOTONIC_PRECISE,
             GUEST_CLOCK_MONOTONIC_FAST, GUEST_CLOCK_SECOND, GUEST_CLOCK_THREAD_CPUTIME_ID, GUEST_CLOCK_PROCESS_CPUTIME_ID, 18, 19, 20, 21, -1})
        RequireSettimeError(clockId, &stamp, 22);
    for (const int clockId : {16, 17}) {
        *__error_nid_postfix() = 0;
        Require(clock_settime_nid_postfix(clockId, &stamp) == 0 && *__error_nid_postfix() == 0);
    }
    RequireSettimeError(GUEST_CLOCK_REALTIME, &stamp, 1);
    KernelTimespec after{};
    Require(clock_gettime_nid_postfix(GUEST_CLOCK_REALTIME, &after) == 0);
    const std::int64_t drift = after.tv_sec > stamp.tv_sec ? after.tv_sec - stamp.tv_sec : stamp.tv_sec - after.tv_sec;
    Require(drift <= 10);
}

static void SettimeofdayFollowsTheMeasuredConsoleModel() {
    Require(SetTimeOfDay_nid_no_patch(nullptr, nullptr) == 0);
    auto* const bad = reinterpret_cast<const KernelTimeval*>(static_cast<std::uintptr_t>(0x10));
    *__error_nid_postfix() = 0;
    Require(SetTimeOfDay_nid_no_patch(bad, nullptr) == -1 && *__error_nid_postfix() == 14);
    const KernelTimeval negativeSeconds{-1, 0};
    const KernelTimeval wholeSecondOfMicroseconds{0, 1000000};
    for (const KernelTimeval* time : {&negativeSeconds, &wholeSecondOfMicroseconds}) {
        *__error_nid_postfix() = 0;
        Require(SetTimeOfDay_nid_no_patch(time, nullptr) == -1 && *__error_nid_postfix() == 22);
    }
    const KernelTimezone zone{0, 0};
    *__error_nid_postfix() = 0;
    Require(SetTimeOfDay_nid_no_patch(nullptr, &zone) == -1 && *__error_nid_postfix() == 1);
    KernelTimespec now{};
    Require(clock_gettime_nid_postfix(GUEST_CLOCK_REALTIME, &now) == 0 && now.tv_sec > 0);
    const KernelTimeval stamp{now.tv_sec, 0};
    *__error_nid_postfix() = 0;
    Require(SetTimeOfDay_nid_no_patch(&stamp, nullptr) == -1 && *__error_nid_postfix() == 1);
    Require(clock_gettime_nid_postfix(GUEST_CLOCK_REALTIME, &now) == 0 && now.tv_sec > 0);
}

static std::int32_t RuntimeDaylight(std::int32_t daylight) {
#ifdef _WIN32
    long bias = 0;
    Require(_get_dstbias(&bias) == 0);
    return daylight == 0 ? 0 : static_cast<std::int32_t>(-bias);
#else
    return daylight;
#endif
}

static void RequireZoneTransition(std::int64_t utc, std::int64_t transition) {
    std::int64_t local = -1;
    std::int64_t converted = -1;
    KernelTimesec universal{-1, 0, 0};
    KernelTimesec state{-1, 0, 0};
    for (int call = 0; call < 2; ++call) {
        Require(sceKernelConvertUtcToLocaltime(utc, &local, &universal, nullptr) == SCE_OK && universal.t == transition);
        Require(sceKernelConvertLocaltimeToUtc(local, 0, &converted, &state, nullptr) == SCE_OK);
        Require(converted == utc && state.t == transition);
    }
}

static void RequireZone(const char* zone, std::int64_t utc, std::int64_t standardEast, std::int32_t zoneDaylight, std::int32_t daylightInEffect) {
    SetTimeZone(zone);
    std::int64_t local = -1;
    KernelTimesec universal{-1, 0xa5a5a5a5u, 0xa5a5a5a5u};
    std::int32_t universalDst = -1;
    Require(sceKernelConvertUtcToLocaltime(utc, &local, &universal, &universalDst) == SCE_OK);
    zoneDaylight = RuntimeDaylight(zoneDaylight);
    const std::int32_t daylight = daylightInEffect == 0 ? 0 : zoneDaylight;
    const std::int64_t east = standardEast + daylight;
    Require(local == utc + east && universalDst == zoneDaylight);
    Require(universal.t <= utc && universal.west_sec == static_cast<std::uint32_t>(east - daylight) && universal.dst_sec == static_cast<std::uint32_t>(daylight));
    std::int64_t converted = -1;
    KernelTimesec state{-1, 0xa5a5a5a5u, 0xa5a5a5a5u};
    std::int32_t dst = -1;
    Require(sceKernelConvertLocaltimeToUtc(local, 0, &converted, &state, &dst) == SCE_OK);
    Require(converted == utc && dst == zoneDaylight);
    Require(state.t == universal.t || (universal.t == utc && state.t == local));
    Require(state.west_sec == universal.west_sec && state.dst_sec == universal.dst_sec);
}

static std::int32_t DaylightAt(std::time_t instant, std::int32_t daylightMinutes) {
    std::tm local{};
#ifdef _WIN32
    Require(localtime_s(&local, &instant) == 0);
#else
    Require(localtime_r(&instant, &local) != nullptr);
#endif
    return local.tm_isdst > 0 ? RuntimeDaylight(daylightMinutes * 60) / 60 : 0;
}

static void RequireTimezone(const char* zone, std::int32_t minutesEast, std::int32_t daylightMinutes) {
    SetTimeZone(zone);
    KernelTimezone tz{-1, -1};
    const auto before = std::time(nullptr);
    Require(sceKernelGettimezone(&tz) == SCE_OK);
    const auto after = std::time(nullptr);
    Require(tz.tz_minuteswest == minutesEast);
    Require(tz.tz_dsttime == DaylightAt(before, daylightMinutes) || tz.tz_dsttime == DaylightAt(after, daylightMinutes));
}

#ifndef _WIN32
static bool HostZonesUseNegativeDaylight() {
    SetTimeZone("Europe/Dublin");
    const std::time_t winter = 1768478400;
    std::tm local{};
    Require(localtime_r(&winter, &local) != nullptr);
    return local.tm_isdst > 0;
}
#endif

static void TimezoneReportsTheStandardOffsetAndCurrentDaylight() {
    RequireTimezone("UTC0", 0, 0);
    RequireTimezone("IST-5:30", 330, 0);
    RequireTimezone("BRT+3", -180, 0);
    RequireTimezone("EST5EDT", -300, 60);
    RequireTimezone("CET-1CEST", 60, 60);
#ifndef _WIN32
    RequireTimezone("CET-1CEST,M4.1.0,M9.1.0", 60, 60);
    RequireTimezone("AEST-10AEDT,M10.1.0,M3.1.0", 600, 60);
    RequireTimezone("LHST-10:30LHDT-11,M8.1.0,M5.1.0", 630, 30);
    RequireTimezone("IST-1GMT0,M10.5.0,M3.5.0/1", 60, -60);
    if (HostZonesUseNegativeDaylight()) RequireTimezone("Europe/Dublin", 60, -60);
    else RequireTimezone("Europe/Dublin", 0, 60);
#endif
    Require(sceKernelGettimezone(nullptr) == SCE_OK);
    SetTimeZone("UTC0");
}

static void CalendarConversionsFollowTheHostZone() {
    constexpr std::int64_t winter = 1768478400;
    constexpr std::int64_t summer = 1782907200;
    RequireZone("UTC0", summer, 0, 0, 0);
    RequireZone("IST-5:30", winter, 19800, 0, 0);
    RequireZone("BRT+3", summer, -10800, 0, 0);
    RequireZone("EST5EDT", winter, -18000, 3600, 0);
    RequireZone("EST5EDT", summer, -18000, 3600, 3600);
#ifndef _WIN32
    constexpr std::int64_t dublinSummer1940 = -931003200;
    constexpr std::int64_t casablancaRamadan2025 = 1742040000;
    RequireZone("IST-1GMT0,M10.5.0,M3.5.0/1", winter, 3600, -3600, -3600);
    RequireZone("IST-1GMT0,M10.5.0,M3.5.0/1", summer, 3600, -3600, 0);
    if (HostZonesUseNegativeDaylight()) {
        RequireZone("Europe/Dublin", winter, 3600, -3600, -3600);
        RequireZone("Europe/Dublin", summer, 3600, -3600, 0);
        RequireZone("Africa/Casablanca", casablancaRamadan2025, 3600, -3600, -3600);
    } else {
        RequireZone("Europe/Dublin", winter, 0, 3600, 0);
        RequireZone("Europe/Dublin", summer, 0, 3600, 3600);
        RequireZone("Africa/Casablanca", casablancaRamadan2025, 0, 3600, 0);
    }
    RequireZone("Europe/Dublin", dublinSummer1940, 0, 3600, 3600);
    RequireZone("Australia/Lord_Howe", winter, 37800, 1800, 1800);
    RequireZone("Australia/Lord_Howe", summer, 37800, 1800, 0);
#endif
    constexpr std::int64_t cycle = 146097LL * 86400LL;
    for (const std::int64_t cycles : {700000000LL, -700000000LL}) {
        RequireZone("IST-5:30", winter + cycles * cycle, 19800, 0, 0);
        RequireZone("EST5EDT", winter + cycles * cycle, -18000, 3600, 0);
        RequireZone("EST5EDT", summer + cycles * cycle, -18000, 3600, 3600);
    }
    SetTimeZone("UTC0");
}

static void RequireUniversalDaylight(const char* zone, std::int64_t utc, std::int64_t offset, std::int32_t daylight) {
    SetTimeZone(zone);
    for (int call = 0; call < 2; ++call) {
        std::int64_t local = -1;
        std::int32_t amount = -1;
        Require(sceKernelConvertUtcToLocaltime(utc, &local, nullptr, &amount) == SCE_OK);
        Require(local == utc + offset && amount == daylight);
    }
}

static void UniversalDaylightAmountFollowsZoneAndDayChanges() {
    constexpr std::int64_t winter = 1768478400;
    constexpr std::int64_t day = 86400;
    RequireUniversalDaylight("EST5EDT", winter, -18000, 3600);
    RequireUniversalDaylight("EST5", winter, -18000, 0);
    RequireUniversalDaylight("EST5EDT", winter, -18000, 3600);
    RequireUniversalDaylight("EST5EDT", winter + day, -18000, 3600);
    RequireUniversalDaylight("EST5", winter + day, -18000, 0);
    RequireUniversalDaylight("UTC0", winter + day, 0, 0);
#ifndef _WIN32
    RequireUniversalDaylight("America/Sao_Paulo", winter, -10800, 3600);
    RequireUniversalDaylight("BRT+3", winter, -10800, 0);
    RequireUniversalDaylight("America/Sao_Paulo", winter, -10800, 3600);
#endif
    SetTimeZone("UTC0");
}

static void UniversalDaylightAmountAcceptsExtremeTimes() {
    for (const std::int64_t utc : std::array<std::int64_t, 2>{INT64_MIN, INT64_MAX}) {
        for (int call = 0; call < 2; ++call) {
            std::int32_t amount = -1;
            SetTimeZone("EST5EDT");
            Require(sceKernelConvertUtcToLocaltime(utc, nullptr, nullptr, &amount) == SCE_OK && amount == 3600);
            SetTimeZone("EST5");
            Require(sceKernelConvertUtcToLocaltime(utc, nullptr, nullptr, &amount) == SCE_OK && amount == 0);
        }
    }
    SetTimeZone("UTC0");
}

#ifndef _WIN32
static void UniversalDaylightAmountReachesPastSummerTime() {
    for (const std::int64_t utc : std::array<std::int64_t, 3>{0, 1767225600, 2147483647}) {
        RequireUniversalDaylight("America/Sao_Paulo", utc, -10800, 3600);
    }
    RequireUniversalDaylight("Europe/Berlin", 0, 3600, 3600);
    RequireUniversalDaylight("Etc/UTC", 1767225600, 0, 0);
    SetTimeZone("UTC0");
}
#endif

#ifdef _WIN32
static bool replacedZoneHasSummerTime = false;

static DWORD WINAPI ReplacedTimeZoneInformation(TIME_ZONE_INFORMATION* information) {
    *information = {};
    if (!replacedZoneHasSummerTime) return TIME_ZONE_ID_UNKNOWN;
    information->StandardDate.wMonth = 10;
    information->StandardDate.wDay = 5;
    information->StandardDate.wHour = 2;
    information->DaylightDate.wMonth = 3;
    information->DaylightDate.wDay = 5;
    information->DaylightDate.wHour = 1;
    information->DaylightBias = -60;
    return TIME_ZONE_ID_STANDARD;
}

static void WriteCode(unsigned char* target, const std::array<unsigned char, 12>& code) {
    DWORD protection = 0;
    Require(VirtualProtect(target, code.size(), PAGE_EXECUTE_READWRITE, &protection));
    std::memcpy(target, code.data(), code.size());
    Require(VirtualProtect(target, code.size(), protection, &protection));
    Require(FlushInstructionCache(GetCurrentProcess(), target, code.size()));
}

static void UniversalDaylightAmountFollowsTheSystemZone() {
    const HMODULE system = GetModuleHandleW(L"kernelbase.dll");
    Require(system != nullptr);
    auto* const target = reinterpret_cast<unsigned char*>(GetProcAddress(system, "GetTimeZoneInformation"));
    Require(target != nullptr);
    std::array<unsigned char, 12> original{};
    std::memcpy(original.data(), target, original.size());
    std::array<unsigned char, 12> jump{0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0};
    const auto replacement = reinterpret_cast<std::uintptr_t>(&ReplacedTimeZoneInformation);
    std::memcpy(jump.data() + 2, &replacement, sizeof(replacement));
    WriteCode(target, jump);
    for (const bool summerTime : {true, false, true, false}) {
        replacedZoneHasSummerTime = summerTime;
        RequireUniversalDaylight("", 1768478400, 0, summerTime ? 3600 : 0);
    }
    WriteCode(target, original);
    SetTimeZone("UTC0");
}

static void ExplicitDaylightRulesRefreshAZeroHostBias() {
    SetTimeZone("EST5EDT");
    long savedBias = 0;
    Require(_get_dstbias(&savedBias) == 0);
    const struct { std::int64_t utc; std::int32_t daylight; std::int64_t transition; } cases[]{
        {1768478400, 0, 1762063200},
        {1782907200, 3600, 1772953200}
    };
    for (const auto& item : cases) {
        const std::int64_t expectedLocal = item.utc - 18000 + item.daylight;
        _dstbias = 0;
        std::int64_t local = -1;
        KernelTimesec forward{-1, 0xa5a5a5a5u, 0xa5a5a5a5u};
        std::int32_t forwardDaylight = -1;
        Require(sceKernelConvertUtcToLocaltime(item.utc, &local, &forward, &forwardDaylight) == SCE_OK);
        Require(local == expectedLocal && forwardDaylight == 3600);
        Require(forward.t == item.transition && forward.west_sec == static_cast<std::uint32_t>(-18000)
            && forward.dst_sec == static_cast<std::uint32_t>(item.daylight));
        _dstbias = 0;
        std::int64_t utc = -1;
        KernelTimesec reverse{-1, 0xa5a5a5a5u, 0xa5a5a5a5u};
        std::int32_t availableDaylight = -1;
        Require(sceKernelConvertLocaltimeToUtc(expectedLocal, 0, &utc, &reverse, &availableDaylight) == SCE_OK);
        Require(utc == item.utc && availableDaylight == 3600);
        Require(reverse.t == item.transition && reverse.west_sec == static_cast<std::uint32_t>(-18000)
            && reverse.dst_sec == static_cast<std::uint32_t>(item.daylight));
    }
    _dstbias = savedBias;
    SetTimeZone("UTC0");
}
#endif

static void ZoneBlockHoldsTheLastTransition() {
    constexpr std::int64_t winter = 1768478400;
    constexpr std::int64_t summer = 1782907200;
    constexpr std::int64_t autumnChange = 1762063200;
    constexpr std::int64_t springChange = 1772953200;
    constexpr std::int64_t nextWinter = 1800014400;
    constexpr std::int64_t nextAutumnChange = 1793512800;
    SetTimeZone("EST5EDT");
    RequireZoneTransition(winter, autumnChange);
    RequireZoneTransition(summer, springChange);
    RequireZoneTransition(springChange, springChange);
    RequireZoneTransition(springChange - 1, autumnChange);
    RequireZoneTransition(winter, autumnChange);
    RequireZoneTransition(winter + 1, autumnChange);
    RequireZoneTransition(nextWinter, nextAutumnChange);
    RequireZoneTransition(nextWinter + 1, nextAutumnChange);
    RequireZoneTransition(winter, autumnChange);
    std::int64_t local = -1;
    std::int64_t utc = -1;
    KernelTimesec block{-1, 0, 0};
    constexpr std::int64_t skippedLocalTime = 1772937000;
    constexpr std::int64_t beforeSpringChange = 1772951400;
    Require(sceKernelConvertLocaltimeToUtc(skippedLocalTime, 0, &utc, &block, nullptr) == SCE_OK);
    Require(utc == beforeSpringChange && block.t == autumnChange);
#ifndef _WIN32
    SetTimeZone("AAA0BBB,J100/0,J101/0");
    for (const std::int64_t later : std::array<std::int64_t, 3>{1775862000, 1775950200, 1775952000}) RequireZoneTransition(later, 1775862000);
    RequireZoneTransition(1775800000, 1775779200);
    SetTimeZone("AAA0BBB,J1/0,J200/0");
    RequireZoneTransition(0, 0);
#endif
    SetTimeZone("EST5");
    Require(sceKernelConvertUtcToLocaltime(winter, &local, &block, nullptr) == SCE_OK && block.t == winter);
    Require(sceKernelConvertLocaltimeToUtc(local, 0, &utc, &block, nullptr) == SCE_OK && utc == winter && block.t == local);
    for (const std::int64_t extreme : std::array<std::int64_t, 2>{INT64_MIN, INT64_MAX})
        Require(sceKernelConvertUtcToLocaltime(extreme, nullptr, &block, nullptr) == SCE_OK && block.t == extreme);
    SetTimeZone("UTC0");
    for (const std::int64_t instant : std::array<std::int64_t, 4>{winter, winter + 1, nextWinter, winter}) RequireZoneTransition(instant, instant);
}

static void RequireZoneHistory(const char* zone, void (*select)(const char*)) {
    const struct { const char* zone; std::int64_t utc; std::int64_t transition; } cases[]{
        {"America/Sao_Paulo", 0, -57967200},
        {"America/Sao_Paulo", 1767225600, 1550368800},
        {"America/Sao_Paulo", 2147483647, 1550368800},
        {"America/Boa_Vista", 1767225600, 971578800},
        {"America/Cambridge_Bay", 1000000000, 986115600},
        {"America/Dawson", 1767225600, 1604214000},
        {"Europe/Berlin", 1000000000, 985482000},
        {"Europe/Berlin", 1767225600, 1761440400},
        {"Europe/Berlin", 1782864000, 1774746000},
        {"Europe/Berlin", 2147483647, 2140045200}
    };
    select(zone);
    for (const auto& item : cases) {
        if (std::strcmp(item.zone, zone) != 0) continue;
        KernelTimesec block{-1, 0, 0};
        Require(sceKernelConvertUtcToLocaltime(item.utc, nullptr, &block, nullptr) == SCE_OK && block.t == item.transition);
    }
}

static void ZoneBlockFollowsTheZoneHistory() {
#ifdef _WIN32
    using SetDefault = void (*)(const char16_t* zone, int* status);
    const HMODULE icu = LoadLibraryExW(L"icu.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (icu == nullptr) return;
    static const auto setDefault = reinterpret_cast<SetDefault>(reinterpret_cast<void*>(GetProcAddress(icu, "ucal_setDefaultTimeZone")));
    Require(setDefault != nullptr);
    SetTimeZone("");
    for (const char* zone : {"America/Sao_Paulo", "America/Boa_Vista", "America/Cambridge_Bay", "America/Dawson", "Europe/Berlin"}) {
        RequireZoneHistory(zone, [](const char* name) {
            int status = 0;
            setDefault(std::u16string(name, name + std::strlen(name)).c_str(), &status);
            Require(status <= 0);
            KernelTimesec block{-1, 0, 0};
            SetTimeZone("EST5EDT");
            Require(sceKernelConvertUtcToLocaltime(1768478400, nullptr, &block, nullptr) == SCE_OK);
            SetTimeZone("");
        });
    }
#else
    for (const char* zone : {"America/Sao_Paulo", "America/Boa_Vista", "America/Cambridge_Bay", "America/Dawson", "Europe/Berlin"}) RequireZoneHistory(zone, SetTimeZone);
#endif
    SetTimeZone("UTC0");
}

static void KernelTimezoneIsUtc() {
    SetTimeZone("UTC0");
    Require(sceKernelGettimezone(nullptr) == SCE_OK);
    KernelTimezone zone{-1, -1};
    Require(sceKernelGettimezone(&zone) == SCE_OK && zone.tz_minuteswest == 0 && zone.tz_dsttime == 0);
}

int main() {
    if (!OmittedResolutionSucceeds()) return 1;
    KernelTimezoneIsUtc();
    OutOfRangeResolutionIsInvalid();
    OmittedTimeIsFaultAfterClockValidation();
    BadTimePointersFault();
    InvalidClockIdFailsGettime();
    ClockIoErrorIds();
    Clock20UsesMonotonicTime();
    SettimeFollowsTheMeasuredConsoleModel();
    SettimeofdayFollowsTheMeasuredConsoleModel();
    CalendarConversionsInitializeTheirState();
    CalendarConversionsFollowTheHostZone();
    UniversalDaylightAmountFollowsZoneAndDayChanges();
    UniversalDaylightAmountAcceptsExtremeTimes();
    ZoneBlockHoldsTheLastTransition();
    ZoneBlockFollowsTheZoneHistory();
#ifdef _WIN32
    UniversalDaylightAmountFollowsTheSystemZone();
    ExplicitDaylightRulesRefreshAZeroHostBias();
#else
    UniversalDaylightAmountReachesPastSummerTime();
#endif
    TimezoneReportsTheStandardOffsetAndCurrentDaylight();
    SecondClockReportsWholeSeconds();
    ResolutionsAreTheConsoles();
    KernelTimezone zone{-1, -1};
    Require(gettimeofday_nid_postfix(nullptr, nullptr) == SCE_OK);
    Require(gettimeofday_nid_postfix(nullptr, &zone) == SCE_OK && zone.tz_minuteswest == 0 && zone.tz_dsttime == 0);
    constexpr int fault = static_cast<int>(0x8002000eu);
    Require(sceKernelGettimeofday(nullptr) == fault);
    auto* const badTimeval = reinterpret_cast<KernelTimeval*>(static_cast<std::uintptr_t>(0x10));
    *__error_nid_postfix() = 0;
    Require(gettimeofday_nid_postfix(badTimeval, nullptr) == -1 && *__error_nid_postfix() == 14);
    Require(sceKernelGettimeofday(badTimeval) == fault);
    const std::int64_t beforeSce = Microseconds();
    KernelTimeval sceTime{-1, -1};
    Require(sceKernelGettimeofday(&sceTime) == SCE_OK);
    const std::int64_t afterSce = Microseconds();
    const std::int64_t sceMicroseconds = sceTime.tv_sec * 1000000LL + sceTime.tv_usec;
    Require(sceTime.tv_usec >= 0 && sceTime.tv_usec < 1000000 && beforeSce <= sceMicroseconds && sceMicroseconds <= afterSce);
    const int nullResolutionClocks[] = {GUEST_CLOCK_REALTIME, GUEST_CLOCK_VIRTUAL, GUEST_CLOCK_MONOTONIC, GUEST_CLOCK_SECOND, GUEST_CLOCK_PROCESS_CPUTIME_ID};
    for (const int clockId : nullResolutionClocks) Require(clock_getres_nid_postfix(clockId, nullptr) == SCE_OK);

    KernelTimespec time{-1, -1};
    Require(sceKernelClockGettime(GUEST_CLOCK_VIRTUAL, &time) == SCE_OK);
    Require(time.tv_sec >= 0 && time.tv_nsec >= 0 && time.tv_nsec < NANOS_PER_SECOND);
    time = {-1, -1};
    Require(sceKernelClockGettime(GUEST_CLOCK_PROF, &time) == SCE_OK);
    Require(time.tv_sec >= 0 && time.tv_nsec >= 0 && time.tv_nsec < NANOS_PER_SECOND);

    RequireNeverDecreases(GUEST_CLOCK_VIRTUAL);
    RequireNeverDecreases(GUEST_CLOCK_PROF);
    Clock21TracksProcessCpuTime();
    ProcessClocksAreOrdered();
    ProcessClocksCarryResourceUsageMicroseconds();
    ProcessElapsedClockAdvancesWhileSleeping();
    BusyProcessAccumulatesUserTime();
    IdleProcessAccumulatesNone();
    XtimeTicksAreGettimeofdayMicroseconds();
}
