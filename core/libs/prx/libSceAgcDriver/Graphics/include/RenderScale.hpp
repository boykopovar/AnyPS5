#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_RENDERSCALE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_RENDERSCALE_HPP

#include <PipelineSpecialization.hpp>
#include <vulkan/vulkan.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace AgcDriver::Graphics {

inline float ParseRenderScaleValue(const char* raw) {
    if (raw == nullptr || raw[0] == '\0') return 1.0f;
    const std::string_view text(raw);
    char* end = nullptr;
    const float value = std::strtof(raw, &end);
    if (end == raw || static_cast<std::size_t>(end - raw) != text.size() || !std::isfinite(value) || value < 0.25f || value > 1.0f) {
        throw std::runtime_error("APS5_RENDER_SCALE must be a number between 0.25 and 1.0, got \"" + std::string(text) + "\"");
    }
    return value;
}

inline float RenderScale() {
    static const float scale = ParseRenderScaleValue(std::getenv("APS5_RENDER_SCALE"));
    return scale;
}

inline bool RenderScaleEnabled() {
    return RenderScale() < 1.0f;
}

inline std::uint32_t ScaleDimension(std::uint32_t dimension, float scale) {
    if (dimension <= 1u || scale >= 1.0f) return dimension;
    const auto scaled = static_cast<std::int64_t>(std::ceil(static_cast<double>(dimension) * static_cast<double>(scale) - 0.5));
    return static_cast<std::uint32_t>(std::max<std::int64_t>(1, scaled));
}

inline VkExtent2D ScaleExtent(VkExtent2D extent, float scale) {
    return {ScaleDimension(extent.width, scale), ScaleDimension(extent.height, scale)};
}

inline VkExtent2D ScaledVisibleExtent(VkExtent2D visible, VkExtent2D host, float scale) {
    const auto scaled = ScaleExtent(visible, scale);
    return {std::min(scaled.width, host.width), std::min(scaled.height, host.height)};
}

inline std::vector<VkImageBlit> ScaledRegionBlits(std::span<const VkBufferImageCopy> regions, VkExtent2D guest, VkExtent2D host, VkImageAspectFlags aspect, std::uint32_t layer) {
    struct Span {
        std::int32_t guestBegin;
        std::int32_t guestEnd;
        std::int32_t hostBegin;
        std::int32_t hostEnd;
    };
    const auto cover = [](std::int32_t offset, std::uint32_t size, std::uint32_t guestSize, std::uint32_t hostSize) {
        const auto begin = static_cast<std::uint64_t>(offset) * hostSize / guestSize;
        const auto end = std::min<std::uint64_t>((static_cast<std::uint64_t>(offset) + size) * hostSize / guestSize + (((static_cast<std::uint64_t>(offset) + size) * hostSize) % guestSize != 0u ? 1u : 0u), hostSize);
        const auto toGuest = [&](std::uint64_t value) { return static_cast<std::int32_t>((value * guestSize + hostSize / 2u) / hostSize); };
        return Span{toGuest(begin), toGuest(end), static_cast<std::int32_t>(begin), static_cast<std::int32_t>(end)};
    };
    std::vector<VkImageBlit> blits;
    blits.reserve(regions.size());
    for (const auto& region : regions) {
        const auto x = cover(region.imageOffset.x, region.imageExtent.width, guest.width, host.width);
        const auto y = cover(region.imageOffset.y, region.imageExtent.height, guest.height, host.height);
        VkImageBlit blit{};
        blit.srcSubresource = {aspect, 0, 0, 1};
        blit.srcOffsets[0] = {x.guestBegin, y.guestBegin, 0};
        blit.srcOffsets[1] = {x.guestEnd, y.guestEnd, 1};
        blit.dstSubresource = {aspect, 0, layer, 1};
        blit.dstOffsets[0] = {x.hostBegin, y.hostBegin, 0};
        blit.dstOffsets[1] = {x.hostEnd, y.hostEnd, 1};
        blits.push_back(blit);
    }
    return blits;
}

inline bool EligibleForRenderScale(std::uint32_t width, std::uint32_t height, std::uint32_t depth, std::uint32_t samples, std::uint32_t mips, bool compressed) {
    return RenderScaleEnabled() && !compressed && depth == 1u && samples == 1u && mips == 1u && width >= ShaderRecompiler::PipelineSpecialization::ScaledImageMinWidth && height >= ShaderRecompiler::PipelineSpecialization::ScaledImageMinHeight;
}

inline VkViewport ScaleViewport(const VkViewport& viewport, float scale) {
    if (scale >= 1.0f) return viewport;
    VkViewport scaled = viewport;
    scaled.x *= scale;
    scaled.y *= scale;
    scaled.width *= scale;
    scaled.height *= scale;
    return scaled;
}

inline VkRect2D ScaleScissor(const VkRect2D& scissor, float scale, VkExtent2D hostExtent) {
    if (scale >= 1.0f) return scissor;
    const auto x0 = static_cast<std::int32_t>(std::lround(static_cast<double>(scissor.offset.x) * static_cast<double>(scale)));
    const auto y0 = static_cast<std::int32_t>(std::lround(static_cast<double>(scissor.offset.y) * static_cast<double>(scale)));
    const auto x1 = static_cast<std::int64_t>(std::lround(static_cast<double>(static_cast<std::int64_t>(scissor.offset.x) + static_cast<std::int64_t>(scissor.extent.width)) * static_cast<double>(scale)));
    const auto y1 = static_cast<std::int64_t>(std::lround(static_cast<double>(static_cast<std::int64_t>(scissor.offset.y) + static_cast<std::int64_t>(scissor.extent.height)) * static_cast<double>(scale)));
    const auto clampedX0 = std::clamp<std::int64_t>(x0, 0, hostExtent.width);
    const auto clampedY0 = std::clamp<std::int64_t>(y0, 0, hostExtent.height);
    const auto clampedX1 = std::clamp<std::int64_t>(x1, clampedX0, hostExtent.width);
    const auto clampedY1 = std::clamp<std::int64_t>(y1, clampedY0, hostExtent.height);
    return {{static_cast<std::int32_t>(clampedX0), static_cast<std::int32_t>(clampedY0)}, {static_cast<std::uint32_t>(clampedX1 - clampedX0), static_cast<std::uint32_t>(clampedY1 - clampedY0)}};
}

}

#endif
