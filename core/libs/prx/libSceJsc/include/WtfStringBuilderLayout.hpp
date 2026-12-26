#pragma once

#include <cstddef>
#include <cstdint>

namespace Jsc::WtfAbi {

enum class StringBuilderLayout { Current, Legacy, DependsOnTail };

struct LegacyStringBuilderTail {
    std::uint8_t overflowed;
    std::uint8_t shouldCrashOnOverflow;
    std::uint8_t padding[2];
    std::uint32_t length;
    std::uint8_t is8Bit;
};

template<typename StringImpl> StringBuilderLayout GetStringBuilderLayout(const StringImpl* string, const StringImpl* buffer, std::uint64_t word) {
    constexpr std::uint32_t overflowedLength = 0xFFFFFFFF;
    if (buffer) return word == reinterpret_cast<std::uintptr_t>(buffer->data) ? StringBuilderLayout::Legacy : StringBuilderLayout::Current;
    const auto length = static_cast<std::uint32_t>(word);
    const auto shouldCrashOnOverflow = static_cast<std::uint8_t>(word >> 32);
    const bool isLength = length == (string ? string->length : 0) || length == overflowedLength;
    return word && isLength && shouldCrashOnOverflow <= 1 ? StringBuilderLayout::Current : StringBuilderLayout::DependsOnTail;
}

template<typename StringImpl> bool IsLegacyStringBuilderTail(const StringImpl* string, const LegacyStringBuilderTail& tail, bool isLegacyProgram) {
    const std::uint32_t length = string ? string->length : 0;
    if (tail.overflowed > 1 || tail.shouldCrashOnOverflow > 1 || tail.is8Bit > 1) return false;
    if (!tail.overflowed && tail.length != length) return false;
    return length || tail.is8Bit || tail.shouldCrashOnOverflow || isLegacyProgram;
}

inline constexpr std::size_t StringBuilderWordOffset = 16;
inline constexpr std::size_t LegacyStringBuilderTailOffset = 24;

static_assert(sizeof(LegacyStringBuilderTail) == 12);
static_assert(offsetof(LegacyStringBuilderTail, overflowed) == 0);
static_assert(offsetof(LegacyStringBuilderTail, shouldCrashOnOverflow) == 1);
static_assert(offsetof(LegacyStringBuilderTail, length) == 4);
static_assert(offsetof(LegacyStringBuilderTail, is8Bit) == 8);

}  // namespace Jsc::WtfAbi
