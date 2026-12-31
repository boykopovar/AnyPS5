#include "prx/libSceAgcDriver/Graphics/include/GuestSamplerResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "RdnaDecoder/RdnaDescriptorFormat.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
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
    if (!ShaderRecompiler::SamplerUsesBorderColorTable(words[0], words[3])) return std::nullopt;
    return words[3] & 0xfffu;
}

std::uint64_t BorderColorTableEntry(std::uint64_t base, std::uint32_t index) {
    Require(index <= 0xfffu, "border color table index exceeds BORDER_COLOR_PTR");
    return base + static_cast<std::uint64_t>(index) * sizeof(BorderColor);
}

namespace {

GuestSamplerResource decodeSamplerResource(std::span<const std::uint32_t> words, bool unnormalizedProven, bool forceDegammaPaired, bool integerBorder, const BorderColor* tableColor, bool scaledUnnormalized) {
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

    const auto minLodRaw = ShaderRecompiler::SamplerMinLod(words[1]);
    const auto maxLodRaw = ShaderRecompiler::SamplerMaxLod(words[1]);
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

    Require(!forceUnormCoords || unnormalizedProven || scaledUnnormalized, "guest sampler descriptor uses unnormalized coordinates which are not implemented");
    if (forceUnormCoords) {
        Require(!isAnisoFilter(xyMagFilter) && !isAnisoFilter(xyMinFilter), "guest sampler descriptor uses unnormalized coordinates with anisotropic filtering, which is not implemented");
        Require(!mcCoordTrunc || filterMode == 0u, "guest sampler descriptor uses unnormalized MC_COORD_TRUNC with a min or max reduction, which is not implemented");
    } else {
        Require(!unnormalizedProven, "guest sampler descriptor is bound as unnormalized without FORCE_UNNORMALIZED");
    }
    Require(!forceSrgb || forceDegammaPaired, "guest sampler descriptor forces sRGB decoding which is not implemented");
    // The perf fields trade mip/depth precision for speed and are accepted as is. ANISO_THRESHOLD and
    // ANISO_BIAS only tune how many anisotropic taps the hardware takes; the host filter picks its own.
    static_cast<void>(perfMip);
    static_cast<void>(perfZ);
    static_cast<void>(anisoThreshold);
    static_cast<void>(anisoBias);
    const auto reductionMode = toVkReductionMode(filterMode);
    static_cast<void>(disableDegamma);
    static_cast<void>(lodBiasSec);
    Require(!pointPreclamp, "guest sampler descriptor uses point preclamping which is not implemented");
    static_cast<void>(anisoOverride);
    Require(!blendZeroPrt, "guest sampler descriptor uses PRT blend-zero which is not implemented");
    if (mipFilter > 2u) Require(false, "guest sampler descriptor uses an unknown mip filter " + std::to_string(mipFilter));

    const auto aniso = isAnisoFilter(xyMagFilter) || isAnisoFilter(xyMinFilter);
    auto anisoRatio = 1.0f;
    if (aniso) {
        const std::array ratios{1.0f, 2.0f, 4.0f, 8.0f, 16.0f, 1.0f, 1.0f, 1.0f};
        anisoRatio = ratios[maxAnisoRatio];
    }

    auto minLod = 0.0f;
    auto maxLod = 0.0f;
    if (mipFilter != 0u) {
        Require(!forceUnormCoords || minLodRaw <= ((words[1] >> 12u) & 0xfffu), "guest sampler descriptor uses unnormalized coordinates with a minimum LOD past its maximum LOD, which is not implemented");
        minLod = static_cast<float>(minLodRaw) / 256.0f;
        maxLod = static_cast<float>(maxLodRaw) / 256.0f;
    } else {
        minLod = minLodRaw != 0u ? 0.25f : 0.0f;
        maxLod = maxLodRaw != 0u ? 0.25f : 0.0f;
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
            if (tableColor == nullptr) Require(false, "guest sampler descriptor reads border color table entry " + std::to_string(words[3] & 0xfffu) + ", which was not read from the table");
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
    if (!aniso && xyMagFilter == 0u && xyMinFilter == 0u) {
        if (clampX == 4u) result.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        if (clampY == 4u) result.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    }
    result.anisotropyEnable = aniso;
    result.maxAnisotropy = anisoRatio;
    result.minLod = minLod;
    result.maxLod = maxLod;
    result.lodBias = toSignedLodBias(lodBiasRaw);
    result.truncCoord = truncCoord;
    result.borderColor = border;
    if (border == VK_BORDER_COLOR_FLOAT_CUSTOM_EXT) result.customBorderColor = *tableColor;
    result.reductionMode = reductionMode;
    const std::array compareOps{VK_COMPARE_OP_NEVER, VK_COMPARE_OP_LESS, VK_COMPARE_OP_EQUAL, VK_COMPARE_OP_LESS_OR_EQUAL, VK_COMPARE_OP_GREATER, VK_COMPARE_OP_NOT_EQUAL, VK_COMPARE_OP_GREATER_OR_EQUAL, VK_COMPARE_OP_ALWAYS};
    result.compareOp = compareOps.at(depthCompareFunc);
    result.forceDegamma = forceSrgb;
    result.disableDegamma = disableDegamma;
    result.nonSeamlessCube = disableCubeWrap;
    const auto unnormalizedAddressMode = [&](std::uint32_t clamp) {
        const bool border = clamp >= 6u || (clamp >= 4u && result.magFilter == VK_FILTER_LINEAR);
        return border ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    };
    if (forceUnormCoords && !scaledUnnormalized) {
        result.unnormalizedCoordinates = true;
        if (minLodRaw != 0u) result.magFilter = result.minFilter;
        else result.minFilter = result.magFilter;
        result.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        result.addressModeU = unnormalizedAddressMode(clampX);
        result.addressModeV = unnormalizedAddressMode(clampY);
        result.minLod = 0.0f;
        result.maxLod = 0.0f;
        result.lodBias = 0.0f;
        result.anisotropyEnable = false;
        result.maxAnisotropy = 1.0f;
    } else if (forceUnormCoords) {
        result.addressModeU = unnormalizedAddressMode(clampX);
        result.addressModeV = unnormalizedAddressMode(clampY);
    }
    return result;
}

}

GuestSamplerResource DecodeSamplerResource(std::span<const std::uint32_t> words, bool unnormalizedProven, bool forceDegammaPaired, bool integerBorder, const BorderColor* tableColor, bool scaledUnnormalized) {
    try {
        return decodeSamplerResource(words, unnormalizedProven, forceDegammaPaired, integerBorder, tableColor, scaledUnnormalized);
    } catch (const std::runtime_error& error) {
        if (words.size() != 4) throw;
        char suffix[48];
        std::snprintf(suffix, sizeof(suffix), " (S# %08x %08x %08x %08x)", words[0], words[1], words[2], words[3]);
        throw std::runtime_error(error.what() + std::string(suffix));
    }
}

bool HoldsLodAtZero(std::span<const std::uint32_t, 4> words) {
    return (words[0] & (1u << 15u)) == 0u && (((words[2] >> 26u) & 3u) == 0u || ShaderRecompiler::SamplerMaxLod(words[1]) == 0u);
}

std::array<std::uint32_t, 4> PinnedLodSamplerWords(std::span<const std::uint32_t, 4> words, std::uint32_t lod) {
    std::array<std::uint32_t, 4> pinned{words[0], (words[1] & ~0xffffffu) | lod | (lod << 12u), words[2], words[3]};
    if (((pinned[2] >> 26u) & 3u) == 0u) pinned[2] |= 1u << 26u;
    return pinned;
}

std::optional<std::array<std::uint32_t, 4>> SingleLevelSamplerWords(std::span<const std::uint32_t, 4> words, bool singleLevelImage, bool mipmappedImage) {
    const auto filters = words[2];
    if (ShaderRecompiler::GcnGuestShaders() || ((filters >> 29u) & 1u) == 0 || !singleLevelImage || (!isAnisoFilter((filters >> 20u) & 3u) && !isAnisoFilter((filters >> 22u) & 3u))) return std::nullopt;
    Require(!mipmappedImage, "guest sampler with ANISO_OVERRIDE is paired with both single-level and mipmapped images in one draw, which is not implemented");
    return std::array<std::uint32_t, 4>{words[0], words[1], filters & ~((2u << 20u) | (2u << 22u)), words[3]};
}

}
