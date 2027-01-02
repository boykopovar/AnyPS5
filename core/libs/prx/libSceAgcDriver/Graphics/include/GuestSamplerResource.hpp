#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_GUESTSAMPLERRESOURCE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_GUESTSAMPLERRESOURCE_HPP

#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>
#include <cstdint>
#include <array>
#include <bit>
#include <cstddef>
#include <optional>
#include <span>

namespace AgcDriver::Graphics {

struct GuestSamplerResource {
    VkFilter magFilter;
    VkFilter minFilter;
    VkSamplerMipmapMode mipmapMode;
    VkSamplerAddressMode addressModeU;
    VkSamplerAddressMode addressModeV;
    VkSamplerAddressMode addressModeW;
    bool anisotropyEnable;
    float maxAnisotropy;
    float minLod;
    float maxLod;
    float lodBias;
    bool truncCoord = false;
    VkBorderColor borderColor;
    VkSamplerReductionMode reductionMode = VK_SAMPLER_REDUCTION_MODE_WEIGHTED_AVERAGE_EXT;
    bool forceDegamma = false;
    bool disableDegamma = false;
    bool compareEnable = false;
    VkCompareOp compareOp = VK_COMPARE_OP_NEVER;
    bool unnormalizedCoordinates = false;
    bool nonSeamlessCube = false;
    std::array<std::uint32_t, 4> customBorderColor{};
};

using BorderColor = std::array<std::uint32_t, 4>;

GuestSamplerResource DecodeSamplerResource(std::span<const std::uint32_t> words, bool unnormalizedProven = false, bool forceDegammaPaired = false, bool integerBorder = false, const BorderColor* tableColor = nullptr, bool scaledUnnormalized = false);
std::optional<std::uint32_t> BorderColorTableIndex(std::span<const std::uint32_t> words);
std::uint64_t BorderColorTableEntry(std::uint64_t base, std::uint32_t index);
std::optional<std::array<std::uint32_t, 4>> SingleLevelSamplerWords(std::span<const std::uint32_t, 4> words, bool singleLevelImage, bool mipmappedImage);
bool HoldsLodAtZero(std::span<const std::uint32_t, 4> words);
std::array<std::uint32_t, 4> PinnedLodSamplerWords(std::span<const std::uint32_t, 4> words, std::uint32_t lod);

template<typename TVisit>
void ForEachPairedSampler(std::uint64_t pairs, std::size_t samplers, TVisit&& visit) {
    for (auto mask = pairs; mask != 0u; mask &= mask - 1u) {
        const auto sampler = static_cast<std::uint32_t>(std::countr_zero(mask));
        if (sampler >= samplers) return;
        visit(sampler);
    }
}

}

#endif
