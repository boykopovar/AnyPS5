#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

static void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

static constexpr int CLOCK_ID_20 = 20;

static std::int64_t ToNanos(const KernelTimespec& t) {
    return t.tv_sec * 1000000000LL + t.tv_nsec;
}

int main() {
    KernelTimespec t0{};
    Require(clock_gettime_nid_postfix(CLOCK_ID_20, &t0) == 0, "clock 20 first read failed");
    Require(t0.tv_sec >= 0 && t0.tv_nsec >= 0, "clock 20 returned negative time");

    constexpr std::int64_t tickNs = 1000000000LL / 32768;
    Require(t0.tv_nsec % 1000 == 0, "clock 20 nsec not microsecond-quantized");

    const auto hostStart = std::chrono::steady_clock::now();
    constexpr auto sleepDuration = std::chrono::milliseconds(100);
    const auto until = hostStart + sleepDuration;
    while (std::chrono::steady_clock::now() < until)
        std::this_thread::sleep_until(until);
    const auto hostEnd = std::chrono::steady_clock::now();

    KernelTimespec t1{};
    Require(clock_gettime_nid_postfix(CLOCK_ID_20, &t1) == 0, "clock 20 second read failed");

    const auto guestNs = ToNanos(t1) - ToNanos(t0);
    const auto hostNs = std::chrono::duration_cast<std::chrono::nanoseconds>(hostEnd - hostStart).count();

    const auto scaleText = std::getenv("APS5_TIME_SCALE");
    const double scale = scaleText ? std::strtod(scaleText, nullptr) : 1.0;
    const double factor = scale > 0.0 ? scale : 1.0;

    const double ratio = static_cast<double>(guestNs) / (static_cast<double>(hostNs) * factor);
    std::printf("clock 20: guest=%lld ns, host=%lld ns (scale %.2f), ratio=%.4f\n",
                static_cast<long long>(guestNs), static_cast<long long>(hostNs), factor, ratio);

    Require(ratio > 0.90, "clock 20 runs too slow (< 0.90x real time)");
    Require(ratio < 1.10, "clock 20 runs too fast (> 1.10x real time)");

    constexpr std::int64_t stepUs = 1000000 / 32768;
    KernelTimespec rapid[10]{};
    for (auto& r : rapid)
        Require(clock_gettime_nid_postfix(CLOCK_ID_20, &r) == 0, "clock 20 rapid read failed");

    for (int i = 1; i < 10; ++i) {
        const auto delta = ToNanos(rapid[i]) - ToNanos(rapid[i - 1]);
        Require(delta >= 0, "clock 20 went backwards in rapid burst");
    }

    KernelTimespec res{};
    const int rc = clock_getres_nid_postfix(CLOCK_ID_20, &res);
    Require(rc == -1, "clock 20 getres should return -1 (EINVAL)");

    std::puts("clock 20 tests passed");
    return 0;
}
