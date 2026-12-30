#pragma once

#include "WtfTextAbi.hpp"

#include <cstdint>
#include <limits>
#include <utility>

namespace NKWebKit::WtfAbi {

class StringBuilderScope {
public:
    explicit StringBuilderScope(StringBuilder& guest)
        : legacy(IsLegacy(guest) ? reinterpret_cast<LegacyStringBuilder*>(&guest) : nullptr), builder(legacy ? converted : guest) {
        if (!legacy) return;
        std::swap(builder.string, legacy->string);
        std::swap(builder.buffer, legacy->buffer);
        builder.length = legacy->overflowed ? std::numeric_limits<unsigned>::max() : static_cast<unsigned>(legacy->length);
        builder.shouldCrashOnOverflow = legacy->shouldCrashOnOverflow;
    }

    ~StringBuilderScope() {
        if (!legacy) return;
        legacy->overflowed = HasOverflowed(builder);
        if (!legacy->overflowed) legacy->length = static_cast<std::int32_t>(builder.length);
        legacy->is8Bit = Is8Bit(builder);
        legacy->characters = builder.buffer ? builder.buffer->data : nullptr;
        std::swap(builder.string, legacy->string);
        std::swap(builder.buffer, legacy->buffer);
    }

    StringBuilderScope(const StringBuilderScope&) = delete;
    StringBuilderScope& operator=(const StringBuilderScope&) = delete;

private:
    LegacyStringBuilder* legacy;
    StringBuilder converted{};

public:
    StringBuilder& builder;
};

}  // namespace NKWebKit::WtfAbi
