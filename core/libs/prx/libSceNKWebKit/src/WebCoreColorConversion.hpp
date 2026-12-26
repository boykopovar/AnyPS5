#pragma once

#include <array>
#include <cstdint>
#include <optional>

namespace WebCore {

using ColorComponentArray = std::array<float, 4>;

ColorComponentArray ResolveColorComponents(const ColorComponentArray& components);
std::optional<ColorComponentArray> ResolvedSRGB(std::uint8_t colorSpace, const ColorComponentArray& components);
float RelativeLuminance(std::uint8_t colorSpace, const ColorComponentArray& components);

}
