#include "prx/libSceAgcDriver/Graphics/include/GuestSamplerResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace AgcDriver::Graphics {

namespace {

VkFilter toVkFilter(std::uint32_t raw) {
    switch (raw) {
        case 0: case 2: return VK_FILTER_NEAREST;
        case 1: case 3: return VK_FILTER_LINEAR;
        default: throw std::runtime_error("AGC graphics: guest sampler descriptor uses an unknown filter " + std::to_string(raw));
    }
}

bool isAnisoFilter(std::uint32_t raw) {
    return raw == 2 || raw == 3;
}

VkSamplerReductionMode toVkReductionMode(std::uint32_t raw) {
    switch (raw) {
        case 0:
        case 3: return VK_SAMPLER_REDUCTION_MODE_WEIGHTED_AVERAGE_EXT;
        case 1: return VK_SAMPLER_REDUCTION_MODE_MIN_EXT;
        case 2: return VK_SAMPLER_REDUCTION_MODE_MAX_EXT;
        default: throw std::runtime_error("AGC graphics: guest sampler descriptor uses an unknown reduction filter mode " + std::to_string(raw));
    }
}

VkSamplerAddressMode toVkAddressMode(std::uint32_t raw) {
    switch (raw) {
        case 0: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
        case 1: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
        case 2: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        case 3: return VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
        case 4: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        case 5: return VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
        case 6: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        case 7: return VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
        default: throw std::runtime_error("AGC graphics: guest sampler descriptor uses an unknown clamp mode " + std::to_string(raw));
    }
}

bool readsBorderColor(std::uint32_t raw) {
    return raw >= 4u && raw <= 7u;
}

float toSignedLodBias(std::uint32_t raw) {
    const auto extended = static_cast<std::int32_t>((raw ^ 0x2000u) - 0x2000u);
    return static_cast<float>(extended) / 256.0f;
}

}

std::optional<std::uint32_t> BorderColorTableIndex(std::span<const std::uint32_t> words) {
    Require(words.size() == 4, "guest sampler descriptor must contain 4 dwords");
    if (((words[3] >> 30u) & 0x3u) != 3u) return std::nullopt;
    if (!readsBorderColor(words[0] & 0x7u) && !readsBorderColor((words[0] >> 3u) & 0x7u) && !readsBorderColor((words[0] >> 6u) & 0x7u)) return std::nullopt;
    return words[3] & 0xfffu;
}

std::uint64_t BorderColorTableEntry(std::uint64_t base, std::uint32_t index) {
    Require(index <= 0xfffu, "border color table index exceeds BORDER_COLOR_PTR");
    return base + static_cast<std::uint64_t>(index) * sizeof(BorderColor);
}

namespace {

GuestSamplerResource decodeSamplerResource(std::span<const std::uint32_t> words, bool unnormalizedProven, bool forceDegammaPaired, bool integerBorder, const BorderColor* tableColor) {
    Require(words.size() == 4, "guest sampler descriptor must contain 4 dwords");

    const auto clampX = (words[0] >> 0u) & 0x7u;
    const auto clampY = (words[0] >> 3u) & 0x7u;
    const auto clampZ = (words[0] >> 6u) & 0x7u;
    const auto maxAnisoRatio = (words[0] >> 9u) & 0x7u;
    const auto depthCompareFunc = (words[0] >> 12u) & 0x7u;
    const auto forceUnormCoords = ((words[0] >> 15u) & 0x1u) != 0;
    const auto anisoThreshold = (words[0] >> 16u) & 0x7u;
    const auto mcCoordTrunc = ((words[0] >> 19u) & 0x1u) != 0;
    const auto forceSrgb = ((words[0] >> 20u) & 0x1u) != 0;
    const auto anisoBias = (words[0] >> 21u) & 0x3fu;
    const auto truncCoord = ((words[0] >> 27u) & 0x1u) != 0;
    const auto disableCubeWrap = ((words[0] >> 28u) & 0x1u) != 0;
    const auto filterMode = (words[0] >> 29u) & 0x3u;
    const auto disableDegamma = ((words[0] >> 31u) & 0x1u) != 0;

    const auto minLodRaw = (words[1] >> 0u) & 0xfffu;
    const auto maxLodRaw = (words[1] >> 12u) & 0xfffu;
    const auto perfMip = (words[1] >> 24u) & 0xfu;
    const auto perfZ = (words[1] >> 28u) & 0xfu;

    const auto lodBiasRaw = (words[2] >> 0u) & 0x3fffu;
    const auto lodBiasSec = (words[2] >> 14u) & 0x3fu;
    const auto xyMagFilter = (words[2] >> 20u) & 0x3u;
    const auto xyMinFilter = (words[2] >> 22u) & 0x3u;
    const auto mipFilter = (words[2] >> 26u) & 0x3u;
    const auto pointPreclamp = ((words[2] >> 28u) & 0x1u) != 0;
    const auto anisoOverride = ((words[2] >> 29u) & 0x1u) != 0;
    const auto blendZeroPrt = ((words[2] >> 30u) & 0x1u) != 0;

    const auto borderColorType = (words[3] >> 30u) & 0x3u;

    Require(!forceUnormCoords || unnormalizedProven, "guest sampler descriptor uses unnormalized coordinates which are not implemented");
    if (forceUnormCoords) {
        Require(!isAnisoFilter(xyMagFilter) && !isAnisoFilter(xyMinFilter), "guest sampler descriptor uses unnormalized coordinates with anisotropic filtering, which is not implemented");
        Require(clampX <= 3u || clampX >= 6u, "guest sampler descriptor uses unnormalized coordinates with clamp mode " + std::to_string(clampX) + " on X; only wrap, mirror, clamp-to-last-texel, mirror-once, clamp-to-border and mirror-once-border are implemented");
        Require(clampY <= 3u || clampY >= 6u, "guest sampler descriptor uses unnormalized coordinates with clamp mode " + std::to_string(clampY) + " on Y; only wrap, mirror, clamp-to-last-texel, mirror-once, clamp-to-border and mirror-once-border are implemented");
        Require(!mcCoordTrunc, "guest sampler descriptor uses unnormalized coordinates with MC_COORD_TRUNC, which is not implemented");
    } else {
        Require(!unnormalizedProven, "guest sampler descriptor is bound as unnormalized without FORCE_UNNORMALIZED");
    }
    Require(!forceSrgb || forceDegammaPaired, "guest sampler descriptor forces sRGB decoding which is not implemented");
    // The perf fields trade mip/depth precision for speed and are accepted as is. ANISO_THRESHOLD and
    // ANISO_BIAS only tune how many anisotropic taps the hardware takes; the host filter picks its own.
    static_cast<void>(truncCoord);
    static_cast<void>(anisoThreshold);
    static_cast<void>(anisoBias);
    const auto reductionMode = toVkReductionMode(filterMode);
    static_cast<void>(disableDegamma);
    static_cast<void>(lodBiasSec);
    static_cast<void>(anisoOverride);
    static_cast<void>(blendZeroPrt);

    const auto aniso = isAnisoFilter(xyMagFilter) || isAnisoFilter(xyMinFilter);
    auto anisoRatio = 1.0f;
    if (aniso) {
        if (maxAnisoRatio > 4u) Require(false, "guest sampler descriptor uses an unknown anisotropy ratio " + std::to_string(maxAnisoRatio));
        const std::array ratios{1.0f, 2.0f, 4.0f, 8.0f, 16.0f};
        anisoRatio = ratios[maxAnisoRatio];
    }

    auto minLod = 0.0f;
    auto maxLod = 0.0f;
    if (mipFilter != 0u) {
        Require(minLodRaw <= maxLodRaw, "guest sampler descriptor has a minimum LOD past its maximum LOD");
        minLod = static_cast<float>(minLodRaw) / 256.0f;
        maxLod = static_cast<float>(maxLodRaw) / 256.0f;
        if (pointPreclamp && mipFilter == 3u) Require(false, "guest sampler descriptor uses point preclamping with the anisotropy-adjusted point mip filter, which is not implemented");
        if (pointPreclamp && mipFilter == 1u) {
            Require(minLodRaw == 0u || minLodRaw >= 256u || xyMagFilter == xyMinFilter, "guest sampler descriptor uses point preclamping with a minimum LOD between 0 and 1 and different magnification and minification filters, which is not implemented");
            minLod = static_cast<float>(minLodRaw / 256u);
            maxLod = static_cast<float>(maxLodRaw / 256u);
        }
    } else if (minLodRaw <= maxLodRaw) {
        minLod = static_cast<float>(std::min(minLodRaw, 1u)) / 256.0f;
        maxLod = static_cast<float>(std::min(maxLodRaw, 1u)) / 256.0f;
    }

    VkBorderColor border;
    switch (borderColorType) {
        case 0: border = integerBorder ? VK_BORDER_COLOR_INT_TRANSPARENT_BLACK : VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK; break;
        case 1: border = integerBorder ? VK_BORDER_COLOR_INT_OPAQUE_BLACK : VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK; break;
        case 2: border = integerBorder ? VK_BORDER_COLOR_INT_OPAQUE_WHITE : VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE; break;
        default:
            if (!readsBorderColor(clampX) && !readsBorderColor(clampY) && !readsBorderColor(clampZ)) {
                border = integerBorder ? VK_BORDER_COLOR_INT_TRANSPARENT_BLACK : VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
                break;
            }
            Require(tableColor != nullptr, "guest sampler descriptor reads border color table entry " + std::to_string(words[3] & 0xfffu) + ", which was not read from the table");
            Require(!integerBorder, "guest sampler descriptor reads an integer border color from the border color table, which is not implemented");
            border = VK_BORDER_COLOR_FLOAT_CUSTOM_EXT;
            break;
    }

    GuestSamplerResource result{};
    result.magFilter = toVkFilter(xyMagFilter);
    result.minFilter = toVkFilter(xyMinFilter);
    result.mipmapMode = mipFilter == 2u ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    result.addressModeU = toVkAddressMode(clampX);
    result.addressModeV = toVkAddressMode(clampY);
    result.addressModeW = toVkAddressMode(clampZ);
    result.anisotropyEnable = aniso;
    result.maxAnisotropy = anisoRatio;
    result.minLod = minLod;
    result.maxLod = maxLod;
    result.lodBias = toSignedLodBias(lodBiasRaw);
    result.borderColor = border;
    if (border == VK_BORDER_COLOR_FLOAT_CUSTOM_EXT) result.customBorderColor = *tableColor;
    result.reductionMode = reductionMode;
    const std::array compareOps{VK_COMPARE_OP_NEVER, VK_COMPARE_OP_LESS, VK_COMPARE_OP_EQUAL, VK_COMPARE_OP_LESS_OR_EQUAL, VK_COMPARE_OP_GREATER, VK_COMPARE_OP_NOT_EQUAL, VK_COMPARE_OP_GREATER_OR_EQUAL, VK_COMPARE_OP_ALWAYS};
    result.compareOp = compareOps.at(depthCompareFunc);
    result.forceDegamma = forceSrgb;
    result.disableDegamma = disableDegamma;
    result.nonSeamlessCube = disableCubeWrap;
    if (forceUnormCoords) {
        result.unnormalizedCoordinates = true;
        result.minFilter = result.magFilter;
        result.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        result.addressModeU = clampX >= 6u ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        result.addressModeV = clampY >= 6u ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        result.minLod = 0.0f;
        result.maxLod = 0.0f;
        result.lodBias = 0.0f;
        result.anisotropyEnable = false;
        result.maxAnisotropy = 1.0f;
    }
    return result;
}

}

GuestSamplerResource DecodeSamplerResource(std::span<const std::uint32_t> words, bool unnormalizedProven, bool forceDegammaPaired, bool integerBorder, const BorderColor* tableColor) {
    try {
        return decodeSamplerResource(words, unnormalizedProven, forceDegammaPaired, integerBorder, tableColor);
    } catch (const std::runtime_error& error) {
        if (words.size() != 4) throw;
        char suffix[48];
        std::snprintf(suffix, sizeof(suffix), " (S# %08x %08x %08x %08x)", words[0], words[1], words[2], words[3]);
        throw std::runtime_error(error.what() + std::string(suffix));
    }
}

bool HoldsLodAtZero(std::span<const std::uint32_t, 4> words) {
    return (words[0] & (1u << 15u)) == 0u && (((words[2] >> 26u) & 3u) == 0u || ((words[1] >> 12u) & 0xfffu) == 0u);
}

std::array<std::uint32_t, 4> PinnedLodSamplerWords(std::span<const std::uint32_t, 4> words, std::uint32_t lod) {
    std::array<std::uint32_t, 4> pinned{words[0], (words[1] & ~0xffffffu) | lod | (lod << 12u), words[2], words[3]};
    if (((pinned[2] >> 26u) & 3u) == 0u) pinned[2] |= 1u << 26u;
    return pinned;
}

std::optional<std::array<std::uint32_t, 4>> SingleLevelSamplerWords(std::span<const std::uint32_t, 4> words, bool singleLevelImage, bool mipmappedImage) {
    const auto filters = words[2];
    if (((filters >> 29u) & 1u) == 0 || !singleLevelImage || (!isAnisoFilter((filters >> 20u) & 3u) && !isAnisoFilter((filters >> 22u) & 3u))) return std::nullopt;
    Require(!mipmappedImage, "guest sampler with ANISO_OVERRIDE is paired with both single-level and mipmapped images in one draw, which is not implemented");
    return std::array<std::uint32_t, 4>{words[0], words[1], filters & ~((2u << 20u) | (2u << 22u)), words[3]};
}

}
