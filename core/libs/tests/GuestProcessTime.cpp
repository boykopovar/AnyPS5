#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/Time/include/TimeScaleConfig.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <x86intrin.h>

static void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

static void CheckRdtscElapsed(std::uint64_t sleptMicros, double scale, bool delayed) {
    const std::uint64_t frequency = sceKernelGetTscFrequency();
    Require(frequency != 0, "reported TSC frequency is zero");
    const auto earliestStart = std::chrono::steady_clock::now();
    const std::uint64_t nativeStart = __rdtsc();
    const std::uint64_t readStart = sceKernelReadTsc();
    const auto latestStart = std::chrono::steady_clock::now();
    const auto until = latestStart + std::chrono::microseconds(sleptMicros);
    if (delayed) {
        const auto resume = until + std::chrono::microseconds(sleptMicros);
        while (std::chrono::steady_clock::now() < resume) std::this_thread::sleep_until(resume);
    }
    while (std::chrono::steady_clock::now() < until) std::this_thread::sleep_until(until);
    const auto earliestEnd = std::chrono::steady_clock::now();
    const std::uint64_t nativeEnd = __rdtsc();
    const std::uint64_t readEnd = sceKernelReadTsc();
    const auto latestEnd = std::chrono::steady_clock::now();
    Require(nativeEnd >= nativeStart && readEnd >= readStart, "TSC went backwards during the elapsed-time check");
    const auto micros = [frequency](std::uint64_t ticks) { return ticks / frequency * 1000000 + ticks % frequency * 1000000 / frequency; };
    const double factor = scale > 0.0 ? scale : 1.0;
    const double minimumMicros = std::chrono::duration<double, std::micro>(earliestEnd - latestStart).count() * factor * 19 / 20;
    const double maximumMicros = std::chrono::duration<double, std::micro>(latestEnd - earliestStart).count() * factor * 3 / 2;
    const auto nativeMicros = micros(nativeEnd - nativeStart);
    const auto readMicros = micros(readEnd - readStart);
    Require(nativeMicros >= minimumMicros && nativeMicros < maximumMicros, "native rdtsc ticks over the reported TSC frequency do not follow the time scale");
    Require(readMicros >= minimumMicros && readMicros < maximumMicros, "sceKernelReadTsc ticks over the reported TSC frequency do not follow the time scale");
}

static void CheckCounterTicks() {
    for (const std::uint64_t frequency : {1593844360ULL, 3400000000ULL, 18446744074ULL, 103030303030ULL, 3400000000000ULL}) {
        std::uint64_t last = 0;
        for (std::uint64_t nanos = 0; nanos <= 3000000000ULL; nanos += 9999999ULL) {
            const std::uint64_t ticks = TicksFromNanos(nanos, frequency);
            const auto expected = static_cast<long double>(nanos) * static_cast<long double>(frequency) / 1000000000.0L;
            Require(ticks >= last, "process time counter goes backwards at a raised TSC frequency");
            Require(static_cast<long double>(ticks) <= expected + 0.001L && static_cast<long double>(ticks) >= expected - 1.001L, "process time counter does not count the elapsed time at the TSC frequency");
            last = ticks;
        }
    }
}

int main(int argc, char** argv) {
    constexpr std::uint64_t minuteMicros = 60ULL * 1000 * 1000;
    constexpr std::uint64_t sleptMicros = 50ULL * 1000;
    const char* scaleText = std::getenv("APS5_TIME_SCALE");
    const double scale = KernelTime::ParseTimeScale(scaleText).scale;
    const auto elapsedMicros = static_cast<std::uint64_t>(static_cast<double>(sleptMicros) * (scale > 0.0 ? scale : 1.0));
    const auto minimumElapsedMicros = elapsedMicros * 19 / 20;
    if (argc > 1 && std::strcmp(argv[1], "rdtsc") == 0) {
        CheckRdtscElapsed(sleptMicros, scale, argc > 2 && std::strcmp(argv[2], "delayed") == 0);
        return 0;
    }
    const auto slept = std::chrono::steady_clock::now() + std::chrono::microseconds(sleptMicros);
    while (std::chrono::steady_clock::now() < slept) std::this_thread::sleep_until(slept);
    if (argc > 1 && std::strcmp(argv[1], "tsc") == 0) {
        const std::uint64_t frequency = sceKernelGetTscFrequency();
        const auto start = std::chrono::steady_clock::now();
        const std::uint64_t before = sceKernelReadTsc();
        const auto until = start + std::chrono::microseconds(sleptMicros);
        while (std::chrono::steady_clock::now() < until) std::this_thread::sleep_until(until);
        const std::uint64_t ticks = sceKernelReadTsc() - before;
        const auto measuredMicros = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
        const std::uint64_t tscMicros = ticks / frequency * 1000000 + ticks % frequency * 1000000 / frequency;
        Require(tscMicros >= minimumElapsedMicros, "TSC advanced less than the sleep at the TSC frequency");
        Require(static_cast<double>(tscMicros) <= static_cast<double>(measuredMicros) * (scale > 0.0 ? scale : 1.0) * 1.05, "TSC advanced more than the measured time at the time scale");
        Require(sceKernelReadTsc() >= before + ticks, "TSC went backwards");
        return 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "counter") == 0) {
        CheckCounterTicks();
        const std::uint64_t counter = sceKernelGetProcessTimeCounter();
        const std::uint64_t frequency = sceKernelGetProcessTimeCounterFrequency();
        Require(frequency == sceKernelGetTscFrequency(), "process time counter frequency differs from the TSC frequency");
        const std::uint64_t counterMicros = counter / frequency * 1000000 + counter % frequency * 1000000 / frequency;
        Require(counterMicros < minuteMicros, "first process time counter wrapped");
        Require(counterMicros >= minimumElapsedMicros, "first process time counter does not include the time before the first call");
        Require(sceKernelGetProcessTimeCounter() >= counter, "process time counter went backwards");
        return 0;
    }
    const std::uint64_t first = sceKernelGetProcessTime();
    Require(first < minuteMicros, "first process time wrapped");
    Require(first >= minimumElapsedMicros, "first process time does not include the time before the first call");
    Require(sceKernelGetProcessTime() >= first, "process time went backwards");
    for (const int clockId : {4, 5, 7, 8, 11, 12}) {
        KernelTimespec start{};
        KernelTimespec end{};
        const std::uint64_t earliestStart = sceKernelGetProcessTime();
        Require(clock_gettime_nid_postfix(clockId, &start) == 0, "monotonic clock_gettime failed");
        const std::uint64_t latestStart = sceKernelGetProcessTime();
        const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(sleptMicros);
        while (std::chrono::steady_clock::now() < until) std::this_thread::sleep_until(until);
        const std::uint64_t earliestEnd = sceKernelGetProcessTime();
        Require(clock_gettime_nid_postfix(clockId, &end) == 0, "monotonic clock_gettime failed");
        const std::uint64_t latestEnd = sceKernelGetProcessTime();
        const std::int64_t clockMicros = ((end.tv_sec - start.tv_sec) * 1000000000LL + (end.tv_nsec - start.tv_nsec)) / 1000;
        Require(clockMicros + 1 >= static_cast<std::int64_t>(earliestEnd - latestStart) && clockMicros <= static_cast<std::int64_t>(latestEnd - earliestStart) + 1, "monotonic clock_gettime does not advance with the process time at the time scale");
    }
    const std::uint64_t beforeClock = sceKernelGetProcessTime();
    const std::int64_t clocked = clock_nid_postfix();
    const std::uint64_t afterClock = sceKernelGetProcessTime();
    Require(clocked >= static_cast<std::int64_t>(beforeClock) && clocked <= static_cast<std::int64_t>(afterClock), "clock() is not the process time");
    return 0;
}
