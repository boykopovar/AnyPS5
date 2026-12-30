#pragma once

#include <cstdint>
#include <limits>

namespace Libc {

inline constexpr std::uint64_t MaxHangDumpSeconds = 86400;
static_assert(MaxHangDumpSeconds * 1000ull <= std::numeric_limits<std::uint32_t>::max());

enum class HangDumpParseStatus {
    Disabled,
    Enabled,
    Invalid
};

struct HangDumpSetting {
    HangDumpParseStatus status{HangDumpParseStatus::Disabled};
    std::uint64_t seconds{0};
};

inline HangDumpSetting ParseHangDumpSeconds(const char* value) noexcept {
    if (value == nullptr || *value == '\0') return {};
    std::uint64_t seconds = 0;
    for (const char* digit = value; *digit != '\0'; ++digit) {
        if (*digit < '0' || *digit > '9') return {HangDumpParseStatus::Invalid, 0};
        const auto next = static_cast<std::uint64_t>(*digit - '0');
        if (seconds > (MaxHangDumpSeconds - next) / 10) return {HangDumpParseStatus::Invalid, 0};
        seconds = seconds * 10 + next;
    }
    if (seconds == 0) return {};
    return {HangDumpParseStatus::Enabled, seconds};
}

}
