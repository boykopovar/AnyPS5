#include "prx/libSceAgcDriver/Graphics/include/DccKeyLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureSwizzleEquations.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include <algorithm>
#include <bit>

namespace AgcDriver::Graphics {
namespace {

constexpr std::uint32_t RenderTargetSwizzle = 27;

constexpr TextureSwizzleEquation KeyEquations[] = {
    {RenderTargetSwizzle, 1u, {0x00000040u, 0x00040000u, 0x00000080u, 0x00080000u, 0x00000100u, 0x00100000u, 0x00000200u, 0x00200000u, 0x08008008u, 0x04010010u, 0x02020040u, 0x01040020u}},
    {RenderTargetSwizzle, 2u, {0x00010000u, 0x00000040u, 0x00040000u, 0x00000080u, 0x00080000u, 0x00000100u, 0x00100000u, 0x00000200u, 0x08008008u, 0x04010010u, 0x02020040u, 0x01040020u}},
    {RenderTargetSwizzle, 4u, {0x00000008u, 0x00010000u, 0x00000040u, 0x00040000u, 0x00000080u, 0x00080000u, 0x00000100u, 0x00100000u, 0x08008008u, 0x04010010u, 0x02020040u, 0x01040020u}},
    {RenderTargetSwizzle, 8u, {0x00004000u, 0x00000008u, 0x00010000u, 0x00000040u, 0x00040000u, 0x00000080u, 0x00080000u, 0x00000100u, 0x08008008u, 0x04010010u, 0x02020040u, 0x01040020u}},
    {RenderTargetSwizzle, 16u, {0x00000004u, 0x00004000u, 0x00000008u, 0x00010000u, 0x00000040u, 0x00040000u, 0x00000080u, 0x00080000u, 0x08008008u, 0x04010010u, 0x02020040u, 0x01040020u}},
};

std::array<std::uint32_t, 2> texelBlockExtent(std::uint32_t elementBytes) {
    const auto log2Texels = static_cast<std::uint32_t>(std::countr_zero(DccKeyTexelBytes) - std::countr_zero(elementBytes));
    return {1u << ((log2Texels + 1u) / 2u), 1u << (log2Texels / 2u)};
}

std::array<std::uint32_t, 2> singleKeyTileExtent(std::uint32_t elementBytes) {
    constexpr std::uint32_t LargestTile = 8;
    const auto texels = texelBlockExtent(elementBytes);
    return {std::min(texels[0], LargestTile), std::min(texels[1], LargestTile)};
}

}

std::array<std::uint32_t, 2> DccKeyBlockExtent(std::uint32_t elementBytes) {
    const auto texels = texelBlockExtent(elementBytes);
    constexpr auto Side = 1u << (std::countr_zero(DccKeyBlockKeys) / 2);
    return {texels[0] * Side, texels[1] * Side};
}

const TextureSwizzleEquation* FindDccKeyEquation(std::uint32_t elementBytes) {
    const auto found = std::ranges::find(KeyEquations, elementBytes, &TextureSwizzleEquation::elementBytes);
    return found == std::ranges::end(KeyEquations) ? nullptr : &*found;
}

std::uint32_t DccSliceKeyXor(std::uint32_t elementBytes, std::uint32_t slice) {
    const auto* equation = FindDccKeyEquation(elementBytes);
    return equation == nullptr ? 0u : SwizzleSliceXor(*equation, slice);
}

bool DccKeyLayout::Covers(const GuestTextureResource& surface, std::uint64_t surfaceBytes) {
    if (surface.dccAddress == 0 || surface.dccAddress % DccKeyBlockKeys != 0 || !surface.dccPipeAligned || surface.tileMode != TextureTileMode::kR64KBX) return false;
    const bool layered = surface.dimension == TextureDimension::k2DArray || surface.dimension == TextureDimension::kCube;
    if ((!layered && surface.dimension != TextureDimension::k2D) || surface.samples != 1 || surface.gcnPitch != 0 || IsBlockCompressed(surface.format)) return false;
    if (layered && surface.depthOrLastArray != 0 && surface.mipCount != 1) return false;
    return FindDccKeyEquation(BytesPerElement(surface.format)) != nullptr && SurfaceGuestBytes(surface) == surfaceBytes;
}

std::optional<DccKeyLayout> DccKeyLayout::Find(const GuestTextureResource& surface, std::uint64_t surfaceBytes) {
    if (!Covers(surface, surfaceBytes)) return std::nullopt;
    const auto elementBytes = BytesPerElement(surface.format);
    const auto* keyEquation = FindDccKeyEquation(elementBytes);
    const auto* texelEquation = FindTextureSwizzleEquation(RenderTargetSwizzle, elementBytes);
    if (texelEquation == nullptr) return std::nullopt;
    const auto geometry = DescribeSurface(surface);

    const auto tail = std::ranges::find_if(geometry.mips, &TileMipLayout::tail);
    const auto firstTailLevel = static_cast<std::uint32_t>(tail - geometry.mips.begin());
    const auto levelCount = static_cast<std::uint32_t>(geometry.mips.size());
    const auto tileBlock = ThinBlockLayout(surface.tileMode, elementBytes);
    const auto keyBlock = DccKeyBlockExtent(elementBytes);
    const auto tile = singleKeyTileExtent(elementBytes);
    const auto blockSwizzle = [&](std::uint32_t x, std::uint32_t y) { return SwizzleElementOffset(*texelEquation, x, y, 0) / std::uint32_t{DccKeyTexelBytes} * std::uint32_t{DccKeyTexelBytes}; };

    DccKeyLayout layout;
    layout.layerBytes = geometry.layerBytes;
    layout.layerKeys = DccKeyCount(surface, surfaceBytes) / geometry.layers;
    for (std::uint32_t layer = 0; layer < geometry.layers; ++layer) layout.layers.push_back({0, 0, SwizzleSliceXor(*texelEquation, layer) ^ surface.pipeBankXor, DccSliceKeyXor(elementBytes, layer) ^ surface.dccKeyXor});
    for (std::uint32_t index = 0; index < std::min(firstTailLevel + 1u, levelCount); ++index) {
        const auto& mip = geometry.mips[index];
        const auto firstKey = DccMipKeyOffset(surface.width, surface.height, elementBytes, levelCount, firstTailLevel, index);
        if (!firstKey) return std::nullopt;
        const auto levelWidth = std::max((surface.width + (1u << index) - 1u) >> index, 1u);
        const auto keyBlocksPerRow = (levelWidth + keyBlock[0] - 1u) / keyBlock[0];
        Level level{mip.tiledOffset, *firstKey, {}, {}};
        for (std::uint32_t x = mip.tailX; x < mip.tailX + mip.width; x += tile[0]) level.columns.push_back({std::uint64_t{x / tileBlock[1]} * tileBlock[0], std::size_t{x / keyBlock[0]} * DccKeyBlockKeys, blockSwizzle(x, 0), SwizzleElementOffset(*keyEquation, x, 0, 0)});
        for (std::uint32_t y = mip.tailY; y < mip.tailY + mip.height; y += tile[1]) level.rows.push_back({std::uint64_t{y / tileBlock[2]} * mip.blocksPerRow * tileBlock[0], std::size_t{y / keyBlock[1]} * keyBlocksPerRow * DccKeyBlockKeys, blockSwizzle(0, y), SwizzleElementOffset(*keyEquation, 0, y, 0)});
        layout.levels.push_back(std::move(level));
    }
    return layout;
}

}
