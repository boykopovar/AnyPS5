#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SYNCHRONIZATION_LABELDEADLINES_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SYNCHRONIZATION_LABELDEADLINES_HPP

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <string_view>

namespace AgcDriver::DriverDetail {

inline constexpr std::chrono::microseconds DefaultLabelIdle{4000};

struct LabelDeadlines {
    std::chrono::microseconds waiter;
    std::chrono::microseconds idle;
};

inline LabelDeadlines ReadLabelDeadlines(const char* flushUs, const char* idleUs, bool batchSubmit) {
    const auto parse = [](const char* text, int fallback) {
        if (text == nullptr) return fallback;
        constexpr std::string_view whitespace = " \t\n\v\f\r";
        std::string_view input(text);
        const auto first = input.find_first_not_of(whitespace);
        if (first == std::string_view::npos) return fallback;
        const auto last = input.find_last_not_of(whitespace);
        input.remove_suffix(input.size() - last - 1);
        input.remove_prefix(first);
        if (input.front() == '+') input.remove_prefix(1);
        if (input.empty() || input.front() == '-') return fallback;

        int value = 0;
        const auto* end = input.data() + input.size();
        const auto result = std::from_chars(input.data(), end, value);
        return result.ec == std::errc{} && result.ptr == end ? value : fallback;
    };

    const int waiter = parse(flushUs, batchSubmit ? 100 : 250);
    const int idle = parse(idleUs, static_cast<int>(DefaultLabelIdle.count()));
    return {std::chrono::microseconds(waiter), std::chrono::microseconds(std::max(waiter, idle))};
}

inline std::atomic<std::uint32_t> activeLabelWaiters{0};

void AddActiveLabelWaiter();

void RemoveActiveLabelWaiter();

struct ActiveLabelWaiter {
    ActiveLabelWaiter() { activeLabelWaiters.fetch_add(1u, std::memory_order_relaxed); }
    ~ActiveLabelWaiter() { activeLabelWaiters.fetch_sub(1u, std::memory_order_relaxed); }
    ActiveLabelWaiter(const ActiveLabelWaiter&) = delete;
    ActiveLabelWaiter& operator=(const ActiveLabelWaiter&) = delete;
};

inline std::uint32_t ActiveLabelWaiterCount() {
    return activeLabelWaiters.load(std::memory_order_relaxed);
}

inline std::chrono::microseconds EffectiveLabelIdleDeadline(const LabelDeadlines& deadlines) {
    return ActiveLabelWaiterCount() != 0 ? deadlines.waiter : deadlines.idle;
}

inline std::chrono::microseconds ReadTrappedLabelDeadline(const char* trappedUs, std::chrono::microseconds busy) {
    return std::max(busy, std::chrono::microseconds(trappedUs != nullptr ? std::atoi(trappedUs) : 4000));
}

}

#endif
