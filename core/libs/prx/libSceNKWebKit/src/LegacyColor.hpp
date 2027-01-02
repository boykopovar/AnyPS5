#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace NKWebKit {

std::optional<std::uint32_t> LegacyColorOf(std::u16string_view text);

}  // namespace NKWebKit
