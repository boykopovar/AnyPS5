#include "prx/libSceAgcDriver/Execution/include/AspectFit.hpp"
#include <algorithm>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace AgcDriver {
namespace {

void require(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(std::string("AspectFit: ") + reason);
}

std::uint32_t roundToExtent(std::uint64_t numerator, std::uint32_t denominator) {
    require(numerator <= std::uint64_t{std::numeric_limits<std::uint32_t>::max()} * denominator, "computed extent is out of range");
    return std::max<std::uint32_t>(1, static_cast<std::uint32_t>((numerator + denominator / 2) / denominator));
}

AspectFitRect centeredRect(AspectFitSize size, std::uint32_t destinationWidth, std::uint32_t destinationHeight) {
    const auto x = (static_cast<std::int64_t>(destinationWidth) - static_cast<std::int64_t>(size.width)) / 2;
    const auto y = (static_cast<std::int64_t>(destinationHeight) - static_cast<std::int64_t>(size.height)) / 2;
    return AspectFitRect{static_cast<std::int32_t>(x), static_cast<std::int32_t>(y), size.width, size.height};
}

PresentationAspect configuredAspect() {
    static const auto aspect = SelectPresentationAspect(std::getenv("ANYPS5_ASPECT"));
    return aspect;
}

}

PresentationAspect SelectPresentationAspect(const char* value) {
    const std::string_view text = value == nullptr ? std::string_view{} : std::string_view{value};
    if (text.empty() || text == "keep") return PresentationAspect::Keep;
    if (text == "stretch") return PresentationAspect::Stretch;
    if (text == "native") return PresentationAspect::Native;
    throw std::runtime_error("ANYPS5_ASPECT must be keep, stretch or native, not \"" + std::string(text) + "\"");
}

AspectFitRect ComputePresentationRect(PresentationAspect aspect, std::uint32_t sourceWidth, std::uint32_t sourceHeight, std::uint32_t destinationWidth, std::uint32_t destinationHeight) {
    if (aspect != PresentationAspect::Stretch) {
        const auto size = ComputeContainSize_nid_postfix(sourceWidth, sourceHeight, destinationWidth, destinationHeight, aspect != PresentationAspect::Native);
        return centeredRect(size, destinationWidth, destinationHeight);
    }
    require(sourceWidth != 0 && sourceHeight != 0, "source extent must be non-zero");
    require(destinationWidth != 0 && destinationHeight != 0, "bounds extent must be non-zero");
    return AspectFitRect{0, 0, destinationWidth, destinationHeight};
}

AspectFitRect ComputeOverlayPresentationRect(AspectFitSize overlaySize, AspectFitSize destinationSize, AspectFitSize mainSize) {
    const auto aspect = configuredAspect();
    if (aspect != PresentationAspect::Native || mainSize.width == 0 || mainSize.height == 0) {
        return ComputePresentationRect(aspect, overlaySize.width, overlaySize.height, destinationSize.width, destinationSize.height);
    }
    const auto main = ComputePresentationRect(aspect, mainSize.width, mainSize.height, destinationSize.width, destinationSize.height);
    if (overlaySize.width != 0 && std::uint64_t{overlaySize.width} * mainSize.height == std::uint64_t{overlaySize.height} * mainSize.width) return main;
    auto overlay = ComputeContainRect_nid_postfix(overlaySize.width, overlaySize.height, main.width, main.height);
    overlay.x += main.x;
    overlay.y += main.y;
    return overlay;
}

extern "C" {

double ComputeContainScale_nid_postfix(std::uint32_t sourceWidth, std::uint32_t sourceHeight, std::uint32_t boundsWidth, std::uint32_t boundsHeight, bool allowUpscale) {
    require(sourceWidth != 0 && sourceHeight != 0, "source extent must be non-zero");
    require(boundsWidth != 0 && boundsHeight != 0, "bounds extent must be non-zero");
    const auto scale = std::min(static_cast<double>(boundsWidth) / static_cast<double>(sourceWidth), static_cast<double>(boundsHeight) / static_cast<double>(sourceHeight));
    return allowUpscale ? scale : std::min(scale, 1.0);
}

AspectFitSize ComputeContainSize_nid_postfix(std::uint32_t sourceWidth, std::uint32_t sourceHeight, std::uint32_t boundsWidth, std::uint32_t boundsHeight, bool allowUpscale) {
    require(sourceWidth != 0 && sourceHeight != 0, "source extent must be non-zero");
    require(boundsWidth != 0 && boundsHeight != 0, "bounds extent must be non-zero");
    if (!allowUpscale && sourceWidth <= boundsWidth && sourceHeight <= boundsHeight) return {sourceWidth, sourceHeight};
    const auto scaledHeight = std::uint64_t{boundsWidth} * sourceHeight;
    const auto scaledWidth = std::uint64_t{boundsHeight} * sourceWidth;
    if (scaledHeight <= scaledWidth) return {boundsWidth, roundToExtent(scaledHeight, sourceWidth)};
    return {roundToExtent(scaledWidth, sourceHeight), boundsHeight};
}

AspectFitRect ComputeContainRect_nid_postfix(std::uint32_t sourceWidth, std::uint32_t sourceHeight, std::uint32_t destinationWidth, std::uint32_t destinationHeight) {
    const auto size = ComputeContainSize_nid_postfix(sourceWidth, sourceHeight, destinationWidth, destinationHeight, true);
    return centeredRect(size, destinationWidth, destinationHeight);
}

std::uint32_t ComputeWidthForHeight_nid_postfix(std::uint32_t sourceWidth, std::uint32_t sourceHeight, std::uint32_t height) {
    require(sourceWidth != 0 && sourceHeight != 0, "source extent must be non-zero");
    return roundToExtent(std::uint64_t{height} * sourceWidth, sourceHeight);
}

std::uint32_t ComputeHeightForWidth_nid_postfix(std::uint32_t sourceWidth, std::uint32_t sourceHeight, std::uint32_t width) {
    require(sourceWidth != 0 && sourceHeight != 0, "source extent must be non-zero");
    return roundToExtent(std::uint64_t{width} * sourceHeight, sourceWidth);
}

bool PresentationStretches_nid_postfix() {
    return configuredAspect() == PresentationAspect::Stretch;
}

AspectFitSize ComputePresentationSize_nid_postfix(std::uint32_t sourceWidth, std::uint32_t sourceHeight, std::uint32_t boundsWidth, std::uint32_t boundsHeight) {
    const auto rect = ComputePresentationRect_nid_postfix(sourceWidth, sourceHeight, boundsWidth, boundsHeight);
    return AspectFitSize{rect.width, rect.height};
}

AspectFitRect ComputePresentationRect_nid_postfix(std::uint32_t sourceWidth, std::uint32_t sourceHeight, std::uint32_t destinationWidth, std::uint32_t destinationHeight) {
    return ComputePresentationRect(configuredAspect(), sourceWidth, sourceHeight, destinationWidth, destinationHeight);
}

}
}
