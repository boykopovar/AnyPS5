#pragma once

#include <algorithm>
#include <string>
#include <string_view>

namespace NKWebKit {

constexpr bool IsSpaceUnit(char16_t unit) {
    return unit == u' ' || (unit >= u'\t' && unit <= u'\r' && unit != u'\v');
}

inline std::u16string_view Trimmed(std::u16string_view text, bool (*isRemoved)(char16_t) = [](char16_t unit) { return IsSpaceUnit(unit); }) {
    while (!text.empty() && isRemoved(text.front())) text.remove_prefix(1);
    while (!text.empty() && isRemoved(text.back())) text.remove_suffix(1);
    return text;
}

inline std::u16string Lowered(std::u16string_view text) {
    std::u16string lowered(text);
    std::ranges::transform(lowered, lowered.begin(), [](char16_t unit) { return unit >= u'A' && unit <= u'Z' ? static_cast<char16_t>(unit + (u'a' - u'A')) : unit; });
    return lowered;
}

}  // namespace NKWebKit
