#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <thread>

namespace {

constexpr std::uint64_t CloseReadNanos = 2000;
constexpr std::uint64_t VblankNanos = 16683333;
constexpr int Samples = 200;
constexpr std::chrono::microseconds Lateness(300);

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "FAIL: %s:%u\n", location.function_name(), static_cast<unsigned>(location.line()));
    std::abort();
}

void InstantIsTheOneAskedFor() {
    int closeTicks = 0;
    const auto readTicks = TicksFromNanos(CloseReadNanos, HostTscFrequency_nid_no_patch());
    for (int sample = 0; sample < Samples; ++sample) {
        const auto ticksBefore = sceKernelReadTsc();
        const auto timeBefore = sceKernelGetProcessTime();
        const auto counterBefore = sceKernelGetProcessTimeCounter();
        const auto asked = KernelGuestClockNanos_nid_no_patch();
        const auto timeAfter = sceKernelGetProcessTime();
        const auto counterAfter = sceKernelGetProcessTimeCounter();
        const auto ticksAfter = sceKernelReadTsc();
        std::this_thread::sleep_for(Lateness);
        KernelGuestInstant instant;
        KernelGuestInstantAt_nid_no_patch(asked, &instant);
        Require(timeBefore <= instant.processTime && instant.processTime <= timeAfter);
        Require(counterBefore <= instant.processTimeCounter && instant.processTimeCounter <= counterAfter);
        if (ticksBefore <= instant.tsc + readTicks && instant.tsc <= ticksAfter + readTicks) ++closeTicks;
    }
    Require(closeTicks >= Samples * 9 / 10);
}

void EqualDistancesStayEqual() {
    const auto first = KernelGuestClockNanos_nid_no_patch();
    KernelGuestInstant start;
    KernelGuestInstant one;
    KernelGuestInstant ten;
    KernelGuestInstantAt_nid_no_patch(first, &start);
    std::this_thread::sleep_for(Lateness);
    KernelGuestInstantAt_nid_no_patch(first + VblankNanos, &one);
    KernelGuestInstantAt_nid_no_patch(first + 10 * VblankNanos, &ten);
    const auto step = one.processTime - start.processTime;
    const auto steps = ten.processTime - start.processTime;
    Require(steps + 11 >= step * 10 && steps <= step * 10 + 11);
    Require(start.tsc < one.tsc && one.tsc < ten.tsc);
}

}

int main() {
    InstantIsTheOneAskedFor();
    EqualDistancesStayEqual();
    std::puts("guest clock instant tests passed");
    return 0;
}
