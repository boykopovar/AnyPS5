#pragma once

#include "prx/libSceNKWebKit/src/ComputedStyle.hpp"
#include "prx/libSceNKWebKit/src/ViewPainting.hpp"

#include <cstdint>

namespace NKWebKit {

constexpr std::uint32_t kOpaqueWhite = 0xffffffff;

ViewPicture DescribePage(PageStyle style, ViewSize size, float deviceScale, std::uint32_t baseColor);
void DrawPage(ViewPicture& picture);

}  // namespace NKWebKit
