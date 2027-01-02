#pragma once

#include "prx/libSceNKWebKit/src/CssToken.hpp"

#include <cstdint>
#include <optional>

namespace NKWebKit::Css {

struct ColorValue {
    enum class Kind : std::uint8_t { Plain, CurrentColor };

    Kind kind{Kind::Plain};
    std::uint32_t argb{};

    bool operator==(const ColorValue&) const = default;
};

std::optional<std::uint32_t> ColorOfName(const TextView& name);
std::optional<std::uint32_t> ColorOfHex(const TextView& digits);
std::optional<ColorValue> ConsumePlainColor(TokenRange& range);

}  // namespace NKWebKit::Css
