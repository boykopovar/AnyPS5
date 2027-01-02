#include "prx/libSceNKWebKit/src/PagePicture.hpp"

#include <cstddef>
#include <utility>

namespace NKWebKit {

ViewPicture DrawPage(PageStyle style, ViewSize size, float deviceScale, std::uint32_t baseColor) {
    ViewPicture picture{size, deviceScale, {}, std::move(style.unsupported)};
    if (picture.undrawn.empty() && style.greatestHeight > size.height) picture.undrawn = "a page that can scroll";
    const auto pixels = picture.PixelSize();
    if (!picture.undrawn.empty()) picture.undrawn += " is not drawn yet";
    else if (!pixels.IsEmpty()) picture.pixels.assign(static_cast<std::size_t>(pixels.width) * static_cast<std::size_t>(pixels.height), style.canvasColor ? style.canvasColor : baseColor);
    return picture;
}

}  // namespace NKWebKit
