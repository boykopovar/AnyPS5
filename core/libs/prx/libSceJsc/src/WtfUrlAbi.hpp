#pragma once

#include "prx/libSceJsc/include/WtfStringBuilderLayout.hpp"
#include "prx/libSceJsc/src/WtfStringAbi.hpp"

#include <cstddef>
#include <cstdint>

namespace Jsc::WtfAbi {

struct URL {
    const StringImpl* string;
    unsigned bits;
    unsigned userStart;
    unsigned userEnd;
    unsigned passwordEnd;
    unsigned hostEnd;
    unsigned pathAfterLastSlash;
    unsigned pathEnd;
    unsigned queryEnd;
};

inline constexpr unsigned URLValidBit = 1u;
inline constexpr unsigned URLPortLengthShift = 3;
inline constexpr unsigned URLPortLengthMask = 7u;
inline constexpr unsigned URLSchemeEndShift = 6;

struct StringBuilder {
    const StringImpl* string;
    const StringImpl* buffer;
    unsigned length;
    bool shouldCrashOnOverflow;
};

struct LegacyStringBuilder {
    const StringImpl* string;
    const StringImpl* buffer;
    const void* characters;
    LegacyStringBuilderTail tail;
};

struct OptionalUInt16 {
    bool hasValue{};
    std::uint16_t value{};

    OptionalUInt16() = default;
    OptionalUInt16(bool engaged, std::uint16_t number) : hasValue(engaged), value(number) {}
    OptionalUInt16(const OptionalUInt16& other) : hasValue(other.hasValue), value(other.value) {}
    OptionalUInt16& operator=(const OptionalUInt16& other) = default;
};

enum class ClockType : std::int32_t {
    Wall,
    Monotonic,
    Approximate,
};

struct Seconds {
    double value;
};

struct TimeWithDynamicClockType {
    double value;
    ClockType type;
};

static_assert(sizeof(URL) == 40);
static_assert(offsetof(URL, string) == 0);
static_assert(offsetof(URL, bits) == 8);
static_assert(offsetof(URL, passwordEnd) == 20);
static_assert(offsetof(URL, hostEnd) == 24);
static_assert(offsetof(URL, pathEnd) == 32);
static_assert(offsetof(URL, queryEnd) == 36);
static_assert(sizeof(StringBuilder) == 24);
static_assert(offsetof(StringBuilder, string) == 0);
static_assert(offsetof(StringBuilder, buffer) == 8);
static_assert(offsetof(StringBuilder, length) == 16);
static_assert(offsetof(StringBuilder, shouldCrashOnOverflow) == 20);
static_assert(sizeof(LegacyStringBuilder) == 40);
static_assert(offsetof(LegacyStringBuilder, characters) == StringBuilderWordOffset);
static_assert(offsetof(LegacyStringBuilder, tail) == LegacyStringBuilderTailOffset);
static_assert(sizeof(OptionalUInt16) == 4);
static_assert(offsetof(OptionalUInt16, hasValue) == 0);
static_assert(offsetof(OptionalUInt16, value) == 2);
static_assert(sizeof(Seconds) == 8);
static_assert(sizeof(TimeWithDynamicClockType) == 16);
static_assert(offsetof(TimeWithDynamicClockType, type) == 8);

} // namespace Jsc::WtfAbi
