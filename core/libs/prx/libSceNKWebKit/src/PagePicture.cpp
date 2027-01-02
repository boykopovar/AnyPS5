#include "prx/libSceNKWebKit/src/PagePicture.hpp"

#include <cstddef>
#include <utility>

namespace NKWebKit {

namespace {

bool IsTooLarge(ViewSize size, double deviceScale) {
    constexpr double longestSide = 32767.0;
    constexpr double mostPixels = 268435456.0;
    const double width = size.width * deviceScale;
    const double height = size.height * deviceScale;
    return width > longestSide || height > longestSide || width * height > mostPixels;
}

}  // namespace

ViewPicture DescribePage(PageStyle style, ViewSize size, float deviceScale, std::uint32_t baseColor) {
    ViewPicture picture{size, deviceScale, style.canvasColor ? style.canvasColor : baseColor, std::move(style.unsupported), {}};
    if (picture.undrawn.empty() && style.greatestHeight > size.height) picture.undrawn = "a page that can scroll";
    if (picture.undrawn.empty() && IsTooLarge(size, deviceScale)) picture.undrawn = "a view of this size";
    if (!picture.undrawn.empty()) picture.undrawn += " is not drawn yet";
    return picture;
}

void DrawPage(ViewPicture& picture) {
    if (!picture.undrawn.empty()) return;
    const auto pixels = picture.PixelSize();
    if (!pixels.IsEmpty()) picture.pixels.assign(static_cast<std::size_t>(pixels.width) * static_cast<std::size_t>(pixels.height), picture.color);
}

}  // namespace NKWebKit
