#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SYNCHRONIZATION_LABELDEADLINES_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SYNCHRONIZATION_LABELDEADLINES_HPP

#include <algorithm>
#include <charconv>
#include <chrono>
#include <string_view>

namespace AgcDriver::DriverDetail {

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
    const int idle = parse(idleUs, waiter);
    return {std::chrono::microseconds(waiter), std::chrono::microseconds(std::max(waiter, idle))};
}

inline std::chrono::microseconds ReadTrappedLabelDeadline(const char* trappedUs, std::chrono::microseconds busy) {
    return std::max(busy, std::chrono::microseconds(trappedUs != nullptr ? std::atoi(trappedUs) : 4000));
}

}

#endif
