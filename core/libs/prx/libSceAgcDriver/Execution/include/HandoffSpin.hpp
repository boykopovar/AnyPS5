#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_HANDOFFSPIN_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_HANDOFFSPIN_HPP

#include "prx/libc/include/CpuTopology.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileSettings.hpp"
#include <algorithm>
#include <bitset>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <thread>
#include "prx/libc/include/PreciseWait.hpp"

namespace AgcDriver {

inline void SpinPause() {
    PreciseSpinPause();
}

inline unsigned UsableProcessors() {
    const auto count = static_cast<unsigned>(std::bitset<64>(CpuTopology::Get().process).count());
    return count != 0 ? count : std::thread::hardware_concurrency();
}

inline std::chrono::nanoseconds HandoffSpinWindowFor(const char* configured, unsigned usableProcessors) {
    constexpr std::chrono::microseconds automaticWindow{150};
    constexpr unsigned automaticProcessorsAbove = 8;
    constexpr long long longestWindowUs = 10000;
    if (configured != nullptr) {
        char* end = nullptr;
        const auto parsed = std::strtoll(configured, &end, 10);
        if (end == configured) return std::chrono::nanoseconds::zero();
        while (*end != '\0' && std::isspace(static_cast<unsigned char>(*end))) ++end;
        if (*end != '\0') return std::chrono::nanoseconds::zero();
        return std::chrono::microseconds(std::clamp<long long>(parsed, 0, longestWindowUs));
    }
    return usableProcessors > automaticProcessorsAbove ? std::chrono::nanoseconds(automaticWindow) : std::chrono::nanoseconds::zero();
}

inline std::chrono::nanoseconds HandoffSpinWindow() {
    static const char* const environment = std::getenv("APS5_HANDOFF_SPIN_US");
    static const std::chrono::nanoseconds unprofiled = HandoffSpinWindowFor(environment, UsableProcessors());
    if (environment != nullptr || PublishedProfileSettings().load(std::memory_order_acquire) == nullptr) return unprofiled;
    static const std::chrono::nanoseconds profiled = HandoffSpinWindowFor(ProfileOr("APS5_HANDOFF_SPIN_US", nullptr), UsableProcessors());
    return profiled;
}

template<typename TReady>
bool SpinUntil(std::chrono::nanoseconds window, TReady&& ready) {
    if (ready()) return true;
    if (window.count() <= 0) return false;
    const auto until = std::chrono::steady_clock::now() + window;
    do {
        SpinPause();
        if (ready()) return true;
    } while (std::chrono::steady_clock::now() < until);
    return false;
}

template<typename TMutex>
void LockSpinning(TMutex& mutex, std::chrono::nanoseconds window) {
    if (window.count() > 0 && SpinUntil(window, [&] { return mutex.try_lock(); })) return;
    mutex.lock();
}

}

#endif
