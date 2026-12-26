#pragma once

#include <cstdint>
#include <limits>
#include <type_traits>

namespace LegacySpan {

template <typename Pos>
constexpr bool Fits(std::int64_t value) {
    return value >= static_cast<std::int64_t>(std::numeric_limits<Pos>::min()) &&
           value <= static_cast<std::int64_t>(std::numeric_limits<Pos>::max());
}

template <typename Pos, typename Wide>
constexpr bool Round(std::int64_t value, Wide& rounded) {
    static_assert(std::is_signed_v<Wide> && sizeof(Wide) == sizeof(std::int64_t));
    const std::int64_t maximum = static_cast<std::int64_t>(std::numeric_limits<Pos>::max());
    if (value > maximum - 32) return false;
    const std::int64_t result = (value + 32) & ~static_cast<std::int64_t>(63);
    rounded = static_cast<Wide>(result);
    return Fits<Pos>(result);
}

template <typename Pos, typename Wide>
constexpr bool FloorCeil(std::int64_t low, std::int64_t high, Wide& roundedLow, Wide& roundedHigh) {
    static_assert(std::is_signed_v<Wide> && sizeof(Wide) == sizeof(std::int64_t));
    const std::int64_t maximum = static_cast<std::int64_t>(std::numeric_limits<Pos>::max());
    if (high > maximum - 63) return false;
    const std::int64_t lowResult = low & ~static_cast<std::int64_t>(63);
    const std::int64_t highResult = (high + 63) & ~static_cast<std::int64_t>(63);
    roundedLow = static_cast<Wide>(lowResult);
    roundedHigh = static_cast<Wide>(highResult);
    return Fits<Pos>(lowResult) && Fits<Pos>(highResult);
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
