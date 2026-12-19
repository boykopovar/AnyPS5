#pragma once

#include <cstdint>
#include <limits>

namespace LegacySpan {

template <typename Pos>
constexpr bool Fits(std::int64_t value) {
    return value >= static_cast<std::int64_t>(std::numeric_limits<Pos>::min()) &&
           value <= static_cast<std::int64_t>(std::numeric_limits<Pos>::max());
}

template <typename Pos>
constexpr bool Round(std::int64_t value, std::int64_t& rounded) {
    const std::int64_t maximum = static_cast<std::int64_t>(std::numeric_limits<Pos>::max());
    if (value > maximum - 32) return false;
    rounded = (value + 32) & ~static_cast<std::int64_t>(63);
    return Fits<Pos>(rounded);
}

template <typename Pos>
constexpr bool FloorCeil(std::int64_t low, std::int64_t high, std::int64_t& roundedLow, std::int64_t& roundedHigh) {
    const std::int64_t maximum = static_cast<std::int64_t>(std::numeric_limits<Pos>::max());
    if (high > maximum - 63) return false;
    roundedLow = low & ~static_cast<std::int64_t>(63);
    roundedHigh = (high + 63) & ~static_cast<std::int64_t>(63);
    return Fits<Pos>(roundedLow) && Fits<Pos>(roundedHigh);
}

template <typename Pos>
constexpr bool Span(Pos low, Pos high, std::uint64_t& span) {
    if (high < low) return false;
    const std::uint64_t upper = static_cast<std::uint64_t>(static_cast<std::int64_t>(high));
    const std::uint64_t lower = static_cast<std::uint64_t>(static_cast<std::int64_t>(low));
    span = (upper - lower) >> 6;
    return true;
}

template <typename Pos>
constexpr bool Negatable(std::int64_t value) {
    return value > static_cast<std::int64_t>(std::numeric_limits<Pos>::min());
}

template <typename Int>
constexpr bool Shiftable(std::int64_t value) {
    return value > static_cast<std::int64_t>(std::numeric_limits<Int>::min()) &&
           value <= static_cast<std::int64_t>(std::numeric_limits<Int>::max());
}

}
