#include "prx/libSceLibcInternal/include/RecoveredInventory.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#ifdef _WIN32
#include "prx/libc/include/PreciseWait.hpp"
#endif
#include <algorithm>
#include <chrono>
#include <thread>

extern "C" void APS5_VABI _ZNSt8__sce_v215_Thrd_sleep_forEm_nid_postfix(std::uint64_t milliseconds) {
    if (milliseconds == 0) {
        std::this_thread::yield();
        return;
    }
    constexpr std::uint64_t maximumChunk = 86400000;
    while (milliseconds != 0) {
        const auto chunk = std::min(milliseconds, maximumChunk);
        SleepGuestNanos(chunk * 1000000ULL, false, [](std::uint64_t nanos) {
#ifdef _WIN32
            PreciseSleepHundredNanos((nanos + 99ULL) / 100ULL);
#else
            std::this_thread::sleep_for(std::chrono::nanoseconds(nanos));
#endif
        });
        milliseconds -= chunk;
    }
}
