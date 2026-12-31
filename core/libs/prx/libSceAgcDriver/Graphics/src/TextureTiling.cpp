#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureSwizzleEquations.hpp"
#include <string>
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>

namespace AgcDriver::Graphics {

namespace {

std::uint32_t AlignUp(std::uint32_t value, std::uint32_t alignment) {
    return (value + alignment - 1u) / alignment * alignment;
}

std::uint32_t ShiftCeil(std::uint32_t value, std::uint32_t shift) {
    return static_cast<std::uint32_t>((static_cast<std::uint64_t>(value) + (1ull << shift) - 1ull) >> shift);
}

std::uint32_t CalcLinearBlockWidth(std::uint32_t bytesPerElement) {
    return 256u / bytesPerElement;
}

struct BlockLayout {
    std::uint32_t blockSize;
    std::uint32_t blockWidth;
    std::uint32_t blockHeight;
};

struct Log2BlockDimensions {
    std::uint8_t width;
    std::uint8_t height;
};

constexpr Log2BlockDimensions kLog2BlockThin256B[] = {{4, 4}, {4, 3}, {3, 3}, {3, 2}, {2, 2}};
constexpr Log2BlockDimensions kLog2BlockThin4KB[] = {{6, 6}, {6, 5}, {5, 5}, {5, 4}, {4, 4}};
constexpr Log2BlockDimensions kLog2BlockThin64KB[] = {{8, 8}, {8, 7}, {7, 7}, {7, 6}, {6, 6}};

BlockLayout GetBlockLayout(TextureTileMode tileMode, std::uint32_t bytesPerElement) {
    Require(std::has_single_bit(bytesPerElement) && bytesPerElement <= 16u, "unsupported bytes per element for tiled texture geometry");
    const auto index = static_cast<std::size_t>(std::countr_zero(bytesPerElement));
    switch (tileMode) {
        case TextureTileMode::kLinear: throw std::runtime_error("AGC graphics: GetBlockLayout does not apply to linear tiling");
        case TextureTileMode::kStandard256B:
        case TextureTileMode::kD256B: return {256u, 1u << kLog2BlockThin256B[index].width, 1u << kLog2BlockThin256B[index].height};
        case TextureTileMode::kStandard4KB:
        case TextureTileMode::kD4KB:
        case TextureTileMode::kS4KBX:
        case TextureTileMode::kD4KBX: return {4096u, 1u << kLog2BlockThin4KB[index].width, 1u << kLog2BlockThin4KB[index].height};
        case TextureTileMode::kStandard64KB:
        case TextureTileMode::kD64KB:
        case TextureTileMode::kS64KBT:
        case TextureTileMode::kD64KBT:
        case TextureTileMode::kZ64KBX:
        case TextureTileMode::kS64KBX:
        case TextureTileMode::kD64KBX:
        case TextureTileMode::kR64KBX: return {65536u, 1u << kLog2BlockThin64KB[index].width, 1u << kLog2BlockThin64KB[index].height};
        case TextureTileMode::kGcnThin1D:
        case TextureTileMode::kGcnDisplay1D:
        case TextureTileMode::kGcnDisplay2D:
        case TextureTileMode::kGcnThin2D:
        case TextureTileMode::kGcnDepth2D64:
        case TextureTileMode::kGcnDepth2D128:
        case TextureTileMode::kGcnDepth2D256:
        case TextureTileMode::kGcnDepth2D512:
        case TextureTileMode::kGcnDepth2D1K:
        case TextureTileMode::kGcnDepthPrt256:
        case TextureTileMode::kGcnDepthPrt1K:
        case TextureTileMode::kGcnDisplayPrt:
        case TextureTileMode::kGcnDisplay2DPrt:
        case TextureTileMode::kGcnThinPrt:
        case TextureTileMode::kGcnThin2DPrt:
        case TextureTileMode::kGcnThick1D:
        case TextureTileMode::kGcnThick2D: {
            const auto geometry = GcnTiling(tileMode, bytesPerElement);
            return {geometry.blockBytes, geometry.blockWidth, geometry.blockHeight};
        }
    }
    throw std::runtime_error("AGC graphics: GetBlockLayout encountered an unknown tile mode");
}

struct MipTailLocation {
    std::uint32_t x;
    std::uint32_t y;
};

constexpr MipTailLocation kMipTailThin4KB[5][8] = {
    {{32, 0}, {16, 32}, {0, 48}, {0, 32}, {16, 16}, {16, 0}, {0, 16}, {0, 0}},
    {{32, 0}, {16, 16}, {0, 24}, {0, 16}, {16, 8}, {16, 0}, {0, 8}, {0, 0}},
    {{16, 0}, {8, 16}, {0, 24}, {0, 16}, {8, 8}, {8, 0}, {0, 8}, {0, 0}},
    {{16, 0}, {8, 8}, {0, 12}, {0, 8}, {8, 4}, {8, 0}, {0, 4}, {0, 0}},
    {{8, 0}, {4, 8}, {0, 12}, {0, 8}, {4, 4}, {4, 0}, {0, 4}, {0, 0}},
};

constexpr MipTailLocation kMipTailThin64KB[5][12] = {
    {{128, 0}, {0, 128}, {64, 0}, {0, 64}, {32, 0}, {16, 32}, {0, 48}, {0, 32}, {16, 16}, {16, 0}, {0, 16}, {0, 0}},
    {{128, 0}, {0, 64}, {64, 0}, {0, 32}, {32, 0}, {16, 16}, {0, 24}, {0, 16}, {16, 8}, {16, 0}, {0, 8}, {0, 0}},
    {{64, 0}, {0, 64}, {32, 0}, {0, 32}, {16, 0}, {8, 16}, {0, 24}, {0, 16}, {8, 8}, {8, 0}, {0, 8}, {0, 0}},
    {{64, 0}, {0, 32}, {32, 0}, {0, 16}, {16, 0}, {8, 8}, {0, 12}, {0, 8}, {8, 4}, {8, 0}, {0, 4}, {0, 0}},
    {{32, 0}, {0, 32}, {16, 0}, {0, 16}, {8, 0}, {4, 8}, {0, 12}, {0, 8}, {4, 4}, {4, 0}, {0, 4}, {0, 0}},
};

struct MipTailLayout {
    const MipTailLocation* locations;
    std::uint32_t maxLevels;
    std::uint32_t widthLimit;
    std::uint32_t heightLimit;
};

template<std::size_t TLevels>
MipTailLayout MakeMipTailLayout(const MipTailLocation (&locations)[TLevels], std::uint32_t widthLimit, std::uint32_t heightLimit) {
    return {locations, static_cast<std::uint32_t>(TLevels), widthLimit, heightLimit};
}

bool GetMipTailLayout(TextureTileMode tileMode, const BlockLayout& block, std::uint32_t bytesPerElement, MipTailLayout& out) {
    const auto index = static_cast<std::size_t>(std::countr_zero(bytesPerElement));
    switch (tileMode) {
        case TextureTileMode::kLinear:
        case TextureTileMode::kStandard256B:
        case TextureTileMode::kD256B:
        case TextureTileMode::kGcnThin1D:
        case TextureTileMode::kGcnDisplay1D:
        case TextureTileMode::kGcnDisplay2D:
        case TextureTileMode::kGcnThin2D:
        case TextureTileMode::kGcnDepth2D64:
        case TextureTileMode::kGcnDepth2D128:
        case TextureTileMode::kGcnDepth2D256:
        case TextureTileMode::kGcnDepth2D512:
        case TextureTileMode::kGcnDepth2D1K:
        case TextureTileMode::kGcnDepthPrt256:
        case TextureTileMode::kGcnDepthPrt1K:
        case TextureTileMode::kGcnDisplayPrt:
        case TextureTileMode::kGcnDisplay2DPrt:
        case TextureTileMode::kGcnThinPrt:
        case TextureTileMode::kGcnThin2DPrt:
        case TextureTileMode::kGcnThick1D:
        case TextureTileMode::kGcnThick2D: return false;
        case TextureTileMode::kStandard4KB:
        case TextureTileMode::kD4KB:
        case TextureTileMode::kS4KBX:
        case TextureTileMode::kD4KBX:
            out = MakeMipTailLayout(kMipTailThin4KB[index], block.blockWidth >> 1u, block.blockHeight);
            return true;
        case TextureTileMode::kStandard64KB:
        case TextureTileMode::kD64KB:
        case TextureTileMode::kS64KBT:
        case TextureTileMode::kD64KBT:
        case TextureTileMode::kZ64KBX:
        case TextureTileMode::kS64KBX:
        case TextureTileMode::kD64KBX:
        case TextureTileMode::kR64KBX:
            out = MakeMipTailLayout(kMipTailThin64KB[index], block.blockWidth >> 1u, block.blockHeight);
            if (tileMode == TextureTileMode::kZ64KBX && bytesPerElement <= 2u) {
                out.widthLimit >>= 1u;
                if (bytesPerElement == 1u) out.heightLimit >>= 1u;
            }
            return true;
    }
    throw std::runtime_error("AGC graphics: GetMipTailLayout encountered an unknown tile mode");
}

std::uint32_t TexelLevelDimension(std::uint32_t guestDimension, std::uint32_t level, std::uint32_t texelScale) {
    return std::max((std::max(guestDimension >> level, 1u) + texelScale - 1u) / texelScale, 1u);
}

void FillLinearMipLayout(std::span<TileMipLayout> mips, std::uint32_t bytesPerElement, std::uint32_t texelWidth, std::uint32_t texelHeight, std::uint32_t width, std::uint32_t height, std::uint32_t linearPitch) {
    const auto mipCount = static_cast<std::uint32_t>(mips.size());
    const auto compressed = texelWidth != 1u || texelHeight != 1u;
    Require(linearPitch == 0u || (!compressed && mipCount == 1u && linearPitch >= width), "a linear pitch needs a single-level uncompressed surface no wider than the pitch");
    const auto elementsWidth0 = (width + texelWidth - 1u) / texelWidth;
    const auto elementsHeight0 = (height + texelHeight - 1u) / texelHeight;
    const auto blockWidth = CalcLinearBlockWidth(bytesPerElement);

    std::uint64_t offset = 0;
    for (auto level = mipCount; level-- > 0;) {
        const auto elementsLevelWidth = std::max(ShiftCeil(elementsWidth0, level), 1u);
        const auto elementsLevelHeight = std::max(ShiftCeil(elementsHeight0, level), 1u);
        const auto paddedElementsWidth = linearPitch != 0u ? linearPitch : AlignUp(elementsLevelWidth, blockWidth);
        const auto size = static_cast<std::uint64_t>(paddedElementsWidth) * elementsLevelHeight * bytesPerElement;
        Require(size != 0, "computed a zero-sized linear texture mip level");

        auto pitchBytes = paddedElementsWidth * bytesPerElement;
        if (compressed) pitchBytes = std::max(pitchBytes, 32u);

        auto& mip = mips[level];
        mip.tiledOffset = offset;
        mip.tiledSize = size;
        mip.linearOffset = offset;
        mip.linearSize = size;
        mip.width = TexelLevelDimension(width, level, texelWidth);
        mip.height = TexelLevelDimension(height, level, texelHeight);
        mip.blocksPerRow = paddedElementsWidth;
        mip.pitchBytes = pitchBytes;
        mip.tail = false;
        mip.tailX = 0;
        mip.tailY = 0;
        offset += size;
    }
}

std::vector<TileMipLayout> ComputeLinearMipLayout(std::uint32_t bytesPerElement, std::uint32_t texelWidth, std::uint32_t texelHeight, std::uint32_t width, std::uint32_t height, std::uint32_t mipCount, std::uint32_t linearPitch) {
    std::vector<TileMipLayout> mips(mipCount);
    FillLinearMipLayout(mips, bytesPerElement, texelWidth, texelHeight, width, height, linearPitch);
    return mips;
}

void FillTiledMipLayout(std::span<TileMipLayout> mips, TextureTileMode tileMode, std::uint32_t bytesPerElement, std::uint32_t texelWidth, std::uint32_t texelHeight, std::uint32_t width, std::uint32_t height) {
    const auto mipCount = static_cast<std::uint32_t>(mips.size());
    const auto block = GetBlockLayout(tileMode, bytesPerElement);
    const auto elementsWidth0 = (width + texelWidth - 1u) / texelWidth;
    const auto elementsHeight0 = (height + texelHeight - 1u) / texelHeight;

    MipTailLayout tail{};
    const auto hasTail = GetMipTailLayout(tileMode, block, bytesPerElement, tail);

    auto firstTailLevel = mipCount;
    if (hasTail && mipCount > 1) {
        for (std::uint32_t level = 0; level < mipCount; ++level) {
            if (ShiftCeil(elementsWidth0, level) <= tail.widthLimit && ShiftCeil(elementsHeight0, level) <= tail.heightLimit && mipCount - level <= tail.maxLevels) {
                firstTailLevel = level;
                break;
            }
        }
    }

    std::uint64_t blockSliceSize = 0;

    for (std::uint32_t level = 0; level < firstTailLevel; ++level) {
        auto& mip = mips[level];
        mip.width = TexelLevelDimension(width, level, texelWidth);
        mip.height = TexelLevelDimension(height, level, texelHeight);
        const auto paddedWidth = AlignUp(std::max(ShiftCeil(elementsWidth0, level), 1u), block.blockWidth);
        const auto paddedHeight = AlignUp(std::max(ShiftCeil(elementsHeight0, level), 1u), block.blockHeight);
        mip.blocksPerRow = paddedWidth / block.blockWidth;
        mip.pitchBytes = paddedWidth * bytesPerElement;
        mip.tiledSize = static_cast<std::uint64_t>(paddedWidth) * paddedHeight * bytesPerElement;
        // The detiler writes linear rows at pitchBytes, so the region spans whole padded rows.
        mip.linearSize = static_cast<std::uint64_t>(mip.pitchBytes) * mip.height;
        mip.tail = false;
        mip.tailX = 0;
        mip.tailY = 0;
        blockSliceSize += mip.tiledSize;
    }

    if (firstTailLevel < mipCount) blockSliceSize += block.blockSize;

    for (auto level = firstTailLevel; level < mipCount; ++level) {
        auto& mip = mips[level];
        mip.width = TexelLevelDimension(width, level, texelWidth);
        mip.height = TexelLevelDimension(height, level, texelHeight);
        mip.blocksPerRow = 1u;
        mip.pitchBytes = block.blockWidth * bytesPerElement;
        mip.tiledSize = block.blockSize;
        mip.linearSize = static_cast<std::uint64_t>(mip.pitchBytes) * mip.height;
        mip.tail = true;
        mip.tailX = tail.locations[level - firstTailLevel].x;
        mip.tailY = tail.locations[level - firstTailLevel].y;
    }

    std::uint64_t offset = firstTailLevel < mipCount ? block.blockSize : 0;
    for (auto level = firstTailLevel; level-- > 0;) {
        mips[level].tiledOffset = offset;
        mips[level].linearOffset = offset;
        offset += mips[level].tiledSize;
    }
    // Tail mips share one tiled block but each needs its own linear region, placed after the chain.
    std::uint64_t linearCursor = 0;
    for (auto level = std::uint32_t{0}; level < firstTailLevel; ++level) linearCursor = std::max(linearCursor, mips[level].linearOffset + mips[level].linearSize);
    linearCursor = std::max(linearCursor, offset);
    for (auto level = firstTailLevel; level < mipCount; ++level) {
        mips[level].tiledOffset = 0;
        mips[level].linearOffset = linearCursor;
        linearCursor += mips[level].linearSize;
    }

    Require(offset == blockSliceSize, "tiled texture mip chain geometry is inconsistent");
    for (const auto& mip : mips) {
        Require(mip.width != 0 && mip.height != 0, "computed a zero-sized tiled texture mip level");
        Require(mip.tiledSize != 0 && mip.linearSize != 0, "computed a zero-sized tiled texture mip level");
    }
}

std::vector<TileMipLayout> ComputeTiledMipLayout(TextureTileMode tileMode, std::uint32_t bytesPerElement, std::uint32_t texelWidth, std::uint32_t texelHeight, std::uint32_t width, std::uint32_t height, std::uint32_t mipCount) {
    std::vector<TileMipLayout> mips(mipCount);
    FillTiledMipLayout(mips, tileMode, bytesPerElement, texelWidth, texelHeight, width, height);
    return mips;
}

void RequireMipLayout(TextureTileMode tileMode, std::uint32_t width, std::uint32_t height, std::uint32_t mipCount) {
    Require(width != 0 && height != 0, "cannot compute mip layout for a zero-sized texture");
    Require(mipCount != 0 && mipCount <= MaxMipLevels, "texture mip count is out of range");

    Require(!IsGcnTiled(tileMode), "PS4 surfaces are laid out by ComputeGcnMipLayout from their pitch");
}

void FillMipLayout(std::span<TileMipLayout> mips, TextureTileMode tileMode, std::uint32_t format, std::uint32_t width, std::uint32_t height, std::uint32_t linearPitch) {
    const auto bytesPerElement = BytesPerElement(format);
    const auto texelWidth = BlockWidth(format);
    const auto texelHeight = BlockHeight(format);

    if (tileMode == TextureTileMode::kLinear) FillLinearMipLayout(mips, bytesPerElement, texelWidth, texelHeight, width, height, linearPitch);
    else FillTiledMipLayout(mips, tileMode, bytesPerElement, texelWidth, texelHeight, width, height);
}

}

std::vector<TileMipLayout> ComputeMipLayout(TextureTileMode tileMode, std::uint32_t format, std::uint32_t width, std::uint32_t height, std::uint32_t mipCount, std::uint32_t linearPitch) {
    RequireMipLayout(tileMode, width, height, mipCount);
    std::vector<TileMipLayout> mips(mipCount);
    FillMipLayout(mips, tileMode, format, width, height, linearPitch);
    return mips;
}

std::span<const TileMipLayout> ComputeMipLayoutInto(MipLayoutStorage& storage, TextureTileMode tileMode, std::uint32_t format, std::uint32_t width, std::uint32_t height, std::uint32_t mipCount, std::uint32_t linearPitch) {
    RequireMipLayout(tileMode, width, height, mipCount);
    const auto mips = std::span<TileMipLayout>(storage).first(mipCount);
    std::fill(mips.begin(), mips.end(), TileMipLayout{});
    FillMipLayout(mips, tileMode, format, width, height, linearPitch);
    return mips;
}

std::array<std::uint32_t, 3> ThickBlockExtent(TextureTileMode tileMode, std::uint32_t bytesPerElement) {
    // addrlib Block4K_Log2_3d / Block64K_Log2_3d.
    constexpr std::uint8_t thick4KB[5][3] = {{4, 4, 4}, {3, 4, 4}, {3, 4, 3}, {3, 3, 3}, {2, 3, 3}};
    constexpr std::uint8_t thick64KB[5][3] = {{6, 5, 5}, {5, 5, 5}, {5, 5, 4}, {5, 4, 4}, {4, 4, 4}};
    Require(std::has_single_bit(bytesPerElement) && bytesPerElement <= 16u, "unsupported bytes per element for thick texture geometry");
    const auto index = static_cast<std::size_t>(std::countr_zero(bytesPerElement));
    switch (tileMode) {
        case TextureTileMode::kStandard4KB:
        case TextureTileMode::kS4KBX: return {1u << thick4KB[index][0], 1u << thick4KB[index][1], 1u << thick4KB[index][2]};
        case TextureTileMode::kStandard64KB:
        case TextureTileMode::kS64KBX:
        case TextureTileMode::kD64KBX: return {1u << thick64KB[index][0], 1u << thick64KB[index][1], 1u << thick64KB[index][2]};
        case TextureTileMode::kGcnThick1D: return {8u, 8u, 4u};
        case TextureTileMode::kGcnThick2D: {
            const auto geometry = GcnTiling(tileMode, bytesPerElement);
            return {geometry.blockWidth, geometry.blockHeight, 4u};
        }
        default: throw std::runtime_error("AGC graphics: thick 3D textures are only supported in SW_4KB_S, SW_4KB_S_X, SW_64KB_S, SW_64KB_S_X and SW_64KB_D_X, not in swizzle mode " + std::to_string(EquationSwizzleMode(tileMode)) + " at " + std::to_string(bytesPerElement) + " bytes per element");
    }
}

std::array<std::uint32_t, 3> ThinBlockLayout(TextureTileMode tileMode, std::uint32_t bytesPerElement) {
    const auto block = GetBlockLayout(tileMode, bytesPerElement);
    return {block.blockSize, block.blockWidth, block.blockHeight};
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> CoveredMipBytes(TextureTileMode tileMode, std::uint32_t bytesPerElement, const TileMipLayout& mip) {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> covered;
    if (mip.tail || mip.width == 0 || mip.height == 0 || mip.gcnSplitStride != 0) return covered;
    const auto add = [&](std::uint64_t begin, std::uint64_t end) {
        end = std::min(end, mip.tiledSize);
        if (begin >= end) return;
        if (!covered.empty() && covered.back().second == begin) covered.back().second = end;
        else covered.emplace_back(begin, end);
    };
    if (tileMode == TextureTileMode::kLinear) {
        const auto rowBytes = static_cast<std::uint64_t>(mip.width) * bytesPerElement;
        for (std::uint32_t row = 0; row < mip.height; ++row) add(static_cast<std::uint64_t>(row) * mip.pitchBytes, static_cast<std::uint64_t>(row) * mip.pitchBytes + rowBytes);
        return covered;
    }
    const auto block = ThinBlockLayout(MipTileMode(tileMode, mip), bytesPerElement);
    const auto wholeColumns = std::min(mip.width / block[1], mip.blocksPerRow);
    const auto wholeRows = mip.height / block[2];
    for (std::uint32_t row = 0; row < wholeRows && wholeColumns != 0; ++row) {
        const auto first = static_cast<std::uint64_t>(row) * mip.blocksPerRow;
        add(first * block[0], (first + wholeColumns) * block[0]);
    }
    return covered;
}

bool HasTiledPieces(const GuestTextureResource& descriptor, const SurfaceGeometry& geometry) {
    return descriptor.tileMode != TextureTileMode::kLinear && !geometry.thick && !geometry.levelMajor && std::none_of(geometry.mips.begin(), geometry.mips.end(), [](const TileMipLayout& mip) { return mip.gcnSplitStride != 0; });
}

std::vector<TiledPiece> TiledPieces(const GuestTextureResource& descriptor, const SurfaceGeometry& geometry, std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges, std::uint32_t firstLevel, std::uint32_t lastLevel) {
    Require(HasTiledPieces(descriptor, geometry), "a surface without thin tile blocks has no tiled pieces");
    std::vector<TiledPiece> pieces;
    const auto elementBytes = BytesPerElement(descriptor.format);
    const auto levels = std::min<std::uint64_t>(std::uint64_t{lastLevel} + 1u, geometry.mips.size());
    for (std::uint32_t layer = 0; layer < geometry.layers; ++layer) {
        for (auto level = firstLevel; level < levels; ++level) {
            const auto& mip = geometry.mips[level];
            const auto begin = geometry.GuestOffset(layer, mip);
            const auto end = begin + mip.tiledSize;
            auto range = std::partition_point(ranges.begin(), ranges.end(), [&](const auto& candidate) { return candidate.second <= begin; });
            if (range == ranges.end() || range->first >= end) continue;
            if (mip.tail) {
                pieces.push_back({layer, level, begin, end, 0, mip.width, 0, mip.height});
                continue;
            }
            const auto block = ThinBlockLayout(MipTileMode(descriptor.tileMode, mip), elementBytes);
            std::uint64_t next = 0;
            for (; range != ranges.end() && range->first < end; ++range) {
                auto at = std::max(next, (std::max(range->first, begin) - begin) / block[0]);
                const auto stop = (std::min(range->second, end) - begin + block[0] - 1u) / block[0];
                while (at < stop) {
                    const auto row = at / mip.blocksPerRow;
                    const auto column = at % mip.blocksPerRow;
                    const auto rows = column == 0 ? std::max<std::uint64_t>((stop - at) / mip.blocksPerRow, 1u) : 1u;
                    const auto until = std::min(stop, (row + rows) * mip.blocksPerRow);
                    const auto lastColumn = until - (row + rows - 1u) * mip.blocksPerRow;
                    TiledPiece piece{layer, level, begin + at * block[0], std::min(end, begin + until * block[0]), 0, 0, 0, 0};
                    piece.columnBegin = static_cast<std::uint32_t>(std::min<std::uint64_t>(mip.width, column * block[1]));
                    piece.columnEnd = static_cast<std::uint32_t>(std::min<std::uint64_t>(mip.width, lastColumn * block[1]));
                    piece.rowBegin = static_cast<std::uint32_t>(std::min<std::uint64_t>(mip.height, row * block[2]));
                    piece.rowEnd = static_cast<std::uint32_t>(std::min<std::uint64_t>(mip.height, (row + rows) * block[2]));
                    if (piece.columnBegin < piece.columnEnd && piece.rowBegin < piece.rowEnd) pieces.push_back(piece);
                    at = until;
                }
                next = std::max(next, stop);
            }
        }
    }
    return pieces;
}

std::vector<std::uint64_t> PartlyCoveredBlockElements(TextureTileMode tileMode, std::uint32_t bytesPerElement, const TileMipLayout& mip, std::uint32_t slice, std::uint32_t pipeBankXor) {
    std::vector<std::uint64_t> elements;
    if (tileMode == TextureTileMode::kLinear || IsGcnTiled(tileMode) || mip.tail) return elements;
    const bool standard = tileMode == TextureTileMode::kStandard256B || tileMode == TextureTileMode::kStandard4KB || tileMode == TextureTileMode::kStandard64KB;
    const auto* equation = standard ? nullptr : FindTextureSwizzleEquation(EquationSwizzleMode(tileMode), bytesPerElement);
    if (!standard && equation == nullptr) return elements;
    const auto block = ThinBlockLayout(tileMode, bytesPerElement);
    const auto wholeColumns = mip.width / block[1];
    const auto wholeRows = mip.height / block[2];
    for (std::uint32_t row = 0; row * block[2] < mip.height; ++row) {
        for (std::uint32_t column = row < wholeRows ? wholeColumns : 0u; column * block[1] < mip.width; ++column) {
            const auto offset = standard ? 0u : SwizzleElementOffset(*equation, column * block[1], row * block[2], slice) ^ pipeBankXor;
            elements.push_back((static_cast<std::uint64_t>(row) * mip.blocksPerRow + column) * block[0] + offset);
        }
    }
    return elements;
}

ThickLayout ComputeThickLayout(TextureTileMode tileMode, std::uint32_t format, std::uint32_t width, std::uint32_t height, std::uint32_t depth, std::uint32_t mipCount) {
    Require(width != 0 && height != 0 && depth != 0, "cannot compute layout for a zero-sized 3D texture");
    Require(mipCount != 0 && mipCount <= 16u, "3D texture mip count is out of range");
    const auto bytesPerElement = BytesPerElement(format);
    const auto texelWidth = BlockWidth(format);
    const auto texelHeight = BlockHeight(format);
    const auto elementsWidth0 = (width + texelWidth - 1u) / texelWidth;
    const auto elementsHeight0 = (height + texelHeight - 1u) / texelHeight;
    ThickLayout result{};
    result.depth = depth;
    result.mips.resize(mipCount);
    std::array<std::uint32_t, 3> block{CalcLinearBlockWidth(bytesPerElement), 1u, 1u};
    std::uint32_t blockBytes = 0;
    std::uint32_t maxTailLevels = 0;
    auto firstTailLevel = mipCount;
    if (tileMode != TextureTileMode::kLinear) {
        block = ThickBlockExtent(tileMode, bytesPerElement);
        blockBytes = tileMode == TextureTileMode::kStandard4KB || tileMode == TextureTileMode::kS4KBX ? 4096u : 65536u;
        const auto log2BlockBytes = static_cast<std::uint32_t>(std::countr_zero(blockBytes));
        const auto tailWidth = log2BlockBytes % 3u == 1u ? block[0] >> 1u : block[0];
        const auto tailHeight = log2BlockBytes % 3u == 0u ? block[1] >> 1u : block[1];
        const auto effectiveLog2 = log2BlockBytes - (log2BlockBytes - 8u) / 3u;
        maxTailLevels = effectiveLog2 <= 11u ? 1u + (1u << (effectiveLog2 - 9u)) : effectiveLog2 - 4u;
        for (std::uint32_t level = 0; mipCount > 1 && level < mipCount; ++level) {
            if (ShiftCeil(elementsWidth0, level) <= tailWidth && ShiftCeil(elementsHeight0, level) <= tailHeight && mipCount - level <= maxTailLevels) {
                firstTailLevel = level;
                break;
            }
        }
    }
    result.blockDepth = block[2];
    std::uint64_t tiledOffset = firstTailLevel < mipCount ? blockBytes : 0u;
    std::uint64_t linearOffset = 0;
    for (auto level = mipCount; level-- > 0;) {
        auto& mip = result.mips[level];
        mip.width = TexelLevelDimension(width, level, texelWidth);
        mip.height = TexelLevelDimension(height, level, texelHeight);
        mip.tail = level >= firstTailLevel;
        mip.tailX = 0;
        mip.tailY = 0;
        const bool tiled = tileMode != TextureTileMode::kLinear;
        const auto levelWidth = std::max(ShiftCeil(elementsWidth0, level), 1u);
        const auto levelHeight = std::max(ShiftCeil(elementsHeight0, level), 1u);
        const auto paddedWidth = AlignUp(levelWidth, block[0]);
        mip.pitchBytes = paddedWidth * bytesPerElement;
        if (mip.tail) {
            constexpr std::uint32_t microBlock[5][2] = {{8, 4}, {4, 4}, {4, 4}, {4, 2}, {2, 2}};
            const auto element = static_cast<std::size_t>(std::countr_zero(bytesPerElement));
            const auto slot = maxTailLevels - 1u - (level - firstTailLevel);
            const auto slotOffset = slot > 6u ? 16u << slot : slot << 8u;
            for (std::uint32_t bit = 0; bit < 6u; ++bit) {
                mip.tailX |= ((slotOffset >> (9u + 2u * bit)) & 1u) << bit;
                mip.tailY |= ((slotOffset >> (8u + 2u * bit)) & 1u) << bit;
            }
            mip.tailX *= microBlock[element][0];
            mip.tailY *= microBlock[element][1];
            mip.blocksPerRow = 1u;
            mip.pitchBytes = block[0] * bytesPerElement;
            mip.tiledOffset = 0;
            mip.tiledSize = blockBytes;
        } else if (!tiled) {
            mip.blocksPerRow = paddedWidth;
            mip.tiledSize = static_cast<std::uint64_t>(mip.pitchBytes) * levelHeight;
        } else {
            mip.blocksPerRow = paddedWidth / block[0];
            mip.tiledSize = static_cast<std::uint64_t>(mip.blocksPerRow) * (AlignUp(levelHeight, block[1]) / block[1]) * blockBytes;
        }
        if (!mip.tail) {
            mip.tiledOffset = tiledOffset;
            tiledOffset += mip.tiledSize;
        }
        mip.linearSize = static_cast<std::uint64_t>(mip.pitchBytes) * mip.height;
        mip.linearOffset = linearOffset;
        linearOffset += mip.linearSize;
    }
    result.slabBytes = tiledOffset;
    result.sliceLinearBytes = linearOffset;
    result.guestBytes = result.slabBytes * ((depth + result.blockDepth - 1u) / result.blockDepth);
    return result;
}

namespace {

std::uint32_t GcnLevelSlices(std::uint32_t slices, std::uint32_t level, std::uint32_t mipCount, bool pow2Pad, bool volume) {
    const auto levelSlices = volume ? std::max(slices >> level, 1u) : slices;
    return pow2Pad && mipCount > 1u ? std::bit_ceil(levelSlices) : levelSlices;
}

bool GcnMultisampleTiled(TextureTileMode tileMode) {
    return IsGcnDepthTiled(tileMode) || tileMode == TextureTileMode::kGcnDisplay2D || tileMode == TextureTileMode::kGcnThin2D;
}

}

std::vector<TileMipLayout> ComputeGcnMipLayout(TextureTileMode tileMode, std::uint32_t format, std::uint32_t width, std::uint32_t height, std::uint32_t pitch, bool pow2Pad, std::uint32_t mipCount, bool linearGeneral, std::uint32_t layers, bool volume, std::uint32_t samples) {
    Require(layers != 0, "a PS4 surface has at least one slice");
    Require(samples == 1u || (GcnMultisampleTiled(tileMode) && mipCount == 1u && layers == 1u && !volume), "a PS4 multisampled surface is modeled only as one level and one slice in a depth tile mode or a 2D color tile mode");
    Require(!linearGeneral || tileMode == TextureTileMode::kLinear, "LINEAR_GENERAL is a linear layout");
    Require(width != 0 && height != 0 && pitch >= width, "cannot compute the mip layout of an empty PS4 texture");
    Require(mipCount != 0 && mipCount <= 16u, "texture mip count is out of range");
    Require(tileMode == TextureTileMode::kLinear || IsGcnTiled(tileMode), "PS4 texture tile mode has no modeled layout");
    const auto bytes = BytesPerElement(format);
    const auto texelWidth = BlockWidth(format);
    const auto texelHeight = BlockHeight(format);
    std::vector<TileMipLayout> mips(mipCount);
    std::uint64_t offset = 0, linearOffset = 0;
    for (std::uint32_t level = 0; level < mipCount; ++level) {
        auto levelWidth = std::max(pitch >> level, 1u);
        auto levelHeight = std::max(height >> level, 1u);
        if (pow2Pad && level != 0) levelWidth = std::bit_ceil(levelWidth);
        if (pow2Pad && (level != 0 || mipCount > 1)) levelHeight = std::bit_ceil(levelHeight);
        auto rowElements = (levelWidth + texelWidth - 1u) / texelWidth;
        auto rows = (levelHeight + texelHeight - 1u) / texelHeight;
        bool macro = false;
        std::uint32_t macroWidth = 0;
        std::uint32_t splitSlices = 1;
        if (IsGcnMacroTiled(tileMode)) {
            const auto geometry = GcnTiling(tileMode, bytes, samples);
            macro = level == 0 || (rowElements >= geometry.blockWidth && rows >= geometry.blockHeight);
            if (macro) {
                macroWidth = geometry.blockWidth;
                splitSlices = geometry.splitSlices;
                rowElements = AlignUp(rowElements, geometry.blockWidth);
                rows = AlignUp(rows, geometry.blockHeight);
            }
        }
        const bool micro = !macro && tileMode != TextureTileMode::kLinear;
        if (micro) {
            rowElements = AlignUp(rowElements, 8u);
            rows = AlignUp(rows, 8u);
            while (static_cast<std::uint64_t>(rowElements) * rows * bytes % 256u != 0) rowElements += 8u;
        } else if (!macro && !linearGeneral) {
            const auto pitchAlign = std::max(8u, 64u / bytes);
            const auto sliceAlign = std::max(64u, 256u / bytes);
            rowElements = AlignUp(rowElements, pitchAlign);
            while (static_cast<std::uint64_t>(rowElements) * rows % sliceAlign != 0) rowElements += pitchAlign;
        }
        if (level == 0 && rowElements != (pitch + texelWidth - 1u) / texelWidth) Require(false, "PS4 texture pitch " + std::to_string(pitch) + " is not padded the way its tile mode pads a row (" + std::to_string(rowElements * texelWidth) + ")");
        auto& mip = mips[level];
        mip.width = TexelLevelDimension(width, level, texelWidth);
        mip.height = TexelLevelDimension(height, level, texelHeight);
        mip.blocksPerRow = macro ? rowElements / macroWidth : micro ? rowElements / 8u : rowElements;
        mip.gcnMicroTiled = micro && IsGcnMacroTiled(tileMode);
        mip.gcnSplitStride = splitSlices > 1u ? static_cast<std::uint32_t>(static_cast<std::uint64_t>(rowElements) * rows * bytes * samples / splitSlices) : 0u;
        mip.pitchBytes = rowElements * bytes * samples;
        mip.tiledSize = static_cast<std::uint64_t>(rowElements) * rows * bytes * samples;
        mip.linearSize = static_cast<std::uint64_t>(mip.pitchBytes) * mip.height;
        mip.tiledOffset = offset;
        mip.linearOffset = linearOffset;
        mip.tail = false;
        mip.tailX = 0;
        mip.tailY = 0;
        offset += mip.tiledSize * GcnLevelSlices(layers, level, mipCount, pow2Pad, volume);
        linearOffset += mip.tiledSize;
    }
    return mips;
}

std::uint32_t GcnDepthTileSplit(TextureTileMode tileMode) {
    switch (tileMode) {
        case TextureTileMode::kGcnDepth2D64: return 64u;
        case TextureTileMode::kGcnDepth2D128: return 128u;
        case TextureTileMode::kGcnDepth2D256:
        case TextureTileMode::kGcnDepthPrt256: return 256u;
        case TextureTileMode::kGcnDepth2D512: return 512u;
        case TextureTileMode::kGcnDepth2D1K:
        case TextureTileMode::kGcnDepthPrt1K: return 1024u;
        default: return 0u;
    }
}

GcnTileGeometry GcnTiling(TextureTileMode tileMode, std::uint32_t bytesPerElement, std::uint32_t samples) {
    Require(IsGcnTiled(tileMode), "PS4 tile geometry needs a PS4 tiled mode");
    Require(std::has_single_bit(bytesPerElement) && bytesPerElement <= 16u, "unsupported bytes per element for PS4 tiling");
    Require(samples == 1u || ((samples == 2u || samples == 4u || samples == 8u) && GcnMultisampleTiled(tileMode)), "PS4 multisampled tiling is only modeled for 2, 4 or 8 samples in a depth tile mode or a 2D color tile mode");
    const auto x = [](std::uint32_t bit) { return 1u << bit; };
    const auto y = [](std::uint32_t bit) { return 1u << (12u + bit); };
    const auto s = [](std::uint32_t bit) { return 1u << (GcnSampleShift + bit); };
    const std::array<std::uint32_t, 6> thin{x(0), y(0), x(1), y(1), x(2), y(2)};
    const std::array<std::array<std::uint32_t, 6>, 5> display{{
        {x(0), x(1), x(2), y(1), y(0), y(2)}, {x(0), x(1), x(2), y(0), y(1), y(2)}, {x(0), x(1), y(0), x(2), y(1), y(2)},
        {x(0), y(0), x(1), x(2), y(1), y(2)}, {x(0), y(0), x(1), y(1), x(2), y(2)},
    }};
    const auto log2Bytes = static_cast<std::uint32_t>(std::countr_zero(bytesPerElement));
    const bool displayOrder = tileMode == TextureTileMode::kGcnDisplay1D || tileMode == TextureTileMode::kGcnDisplay2D || tileMode == TextureTileMode::kGcnDisplayPrt || tileMode == TextureTileMode::kGcnDisplay2DPrt;
    const auto z = [](std::uint32_t bit) { return 1u << (24u + bit); };
    const std::array<std::uint32_t, 8> thick = log2Bytes <= 1u ? std::array<std::uint32_t, 8>{x(0), y(0), x(1), y(1), z(0), z(1), x(2), y(2)} : log2Bytes == 2u ? std::array<std::uint32_t, 8>{x(0), y(0), x(1), z(0), y(1), z(1), x(2), y(2)} : std::array<std::uint32_t, 8>{x(0), y(0), z(0), x(1), y(1), z(1), x(2), y(2)};
    const bool thickMacro = tileMode == TextureTileMode::kGcnThick2D;
    const auto log2Samples = static_cast<std::uint32_t>(std::countr_zero(samples));
    const bool depthOrder = IsGcnDepthTiled(tileMode);
    std::array<std::uint32_t, 9> order{};
    if (thickMacro) {
        std::ranges::copy(thick, order.begin());
    } else {
        for (std::uint32_t bit = 0; bit < log2Samples; ++bit) order[(depthOrder ? 0u : 6u) + bit] = s(bit);
        std::ranges::copy(displayOrder ? display[log2Bytes] : thin, order.begin() + (depthOrder ? log2Samples : 0u));
    }
    const auto orderBits = thickMacro ? static_cast<std::uint32_t>(thick.size()) : log2Samples + 6u;
    const auto microBytes = (thickMacro ? 256u : 64u) * bytesPerElement * samples;
    GcnTileGeometry geometry{};
    if (tileMode == TextureTileMode::kGcnThick1D) {
        geometry = {256u * bytesPerElement, 8u, 8u, {}};
        for (std::uint32_t bit = 0; bit < thick.size(); ++bit) geometry.equation[log2Bytes + bit] = thick[bit];
        return geometry;
    }
    if (IsGcnMicroTiled(tileMode)) {
        geometry = {microBytes, 8u, 8u, {}};
        for (std::uint32_t bit = 0; bit < orderBits; ++bit) geometry.equation[log2Bytes + bit] = order[bit];
        return geometry;
    }
    struct MacroMode { std::uint32_t bankHeight; std::uint32_t banks; std::uint32_t aspect; };
    constexpr std::array<MacroMode, 5> macroModes{{{4u, 16u, 4u}, {2u, 16u, 2u}, {1u, 16u, 2u}, {1u, 16u, 2u}, {1u, 8u, 1u}}};
    constexpr std::array<MacroMode, 5> prtMacroModes{{{8u, 16u, 4u}, {4u, 16u, 4u}, {2u, 16u, 2u}, {1u, 16u, 2u}, {1u, 8u, 1u}}};
    std::uint32_t tileSplit = std::min(1024u, std::max(256u, thickMacro ? microBytes : 2u * 64u * bytesPerElement));
    Require(!thickMacro || microBytes <= tileSplit, "PS4 2D thick tile mode with elements over 4 bytes splits its micro tiles, which is not implemented");
    if (const auto depthSplit = GcnDepthTileSplit(tileMode); depthSplit != 0u) tileSplit = depthSplit;
    const bool prt = IsGcnPrtTiled(tileMode);
    const bool splitRotation = tileMode != TextureTileMode::kGcnDisplayPrt && tileMode != TextureTileMode::kGcnThinPrt;
    const bool pipe8x16 = tileMode == TextureTileMode::kGcnDisplayPrt || tileMode == TextureTileMode::kGcnThinPrt;
    const bool insideMacroTile = pipe8x16;
    const auto tileBytes = std::min(tileSplit, microBytes);
    const auto log2TileBytes = static_cast<std::uint32_t>(std::countr_zero(tileBytes));
    const auto& mode = (prt ? prtMacroModes : macroModes)[log2TileBytes - 6u];
    constexpr std::uint32_t pipes = 8u, log2Pipes = 3u, pipeInterleaveBits = 8u;
    const auto log2BankHeight = static_cast<std::uint32_t>(std::countr_zero(mode.bankHeight));
    const auto bankBits = static_cast<std::uint32_t>(std::countr_zero(mode.banks));
    geometry.blockWidth = 8u * pipes * mode.aspect;
    geometry.blockHeight = 8u * mode.bankHeight * mode.banks / mode.aspect;
    const auto macroBytes = tileBytes * mode.bankHeight;
    Require(macroBytes % 256u == 0, "PS4 macro tile is not a whole number of pipe interleaves");
    geometry.blockBytes = macroBytes * pipes * mode.banks;
    const auto elementBits = log2TileBytes - log2Bytes;
    geometry.splitSlices = microBytes / tileBytes;
    Require(orderBits - elementBits <= geometry.splitMasks.size(), "a PS4 depth micro tile split into more than 16 slices is not implemented");
    for (auto bit = elementBits; bit < orderBits; ++bit) geometry.splitMasks[bit - elementBits] = order[bit];
    std::array<std::uint32_t, 16> inner{};
    for (std::uint32_t bit = 0; bit < elementBits; ++bit) inner[log2Bytes + bit] = order[bit];
    auto innerBits = log2TileBytes;
    for (std::uint32_t bit = 0; bit < log2BankHeight; ++bit) inner[innerBits++] = y(3u + bit);
    const auto pipe = pipe8x16 ? std::array<std::uint32_t, 3>{x(4) | y(3) | x(5), x(3) | y(4), x(5) | y(5)} : std::array<std::uint32_t, 3>{x(3) | y(3) | x(4), x(4) | y(4), x(5) | y(5)};
    const auto log2Aspect = static_cast<std::uint32_t>(std::countr_zero(mode.aspect));
    const auto tx = [&](std::uint32_t bit) { return insideMacroTile && bit >= log2Aspect ? 0u : x(3u + log2Pipes + bit); };
    const auto ty = [&](std::uint32_t bit) { return insideMacroTile && bit >= bankBits - log2Aspect ? 0u : y(3u + log2BankHeight + bit); };
    std::array<std::uint32_t, 4> bank{};
    switch (mode.banks) {
        case 16u: bank = {tx(0) | ty(3), tx(1) | ty(2) | ty(3), tx(2) | ty(1), tx(3) | ty(0)}; break;
        case 8u: bank = {tx(0) | ty(2), tx(1) | ty(1) | ty(2), tx(2) | ty(0), 0u}; break;
        default: Require(false, "PS4 macro tile bank count is not modeled");
    }
    for (std::uint32_t split = 0; splitRotation && split < 4u && geometry.splitMasks[split] != 0; ++split) {
        const auto rotation = ((mode.banks / 2u + 1u) << split) & (mode.banks - 1u);
        for (std::uint32_t bit = 0; bit < bankBits; ++bit) {
            if ((rotation >> bit) & 1u) bank[bit] ^= geometry.splitMasks[split];
        }
    }
    Require(innerBits + log2Pipes + bankBits <= 16u, "PS4 macro tile exceeds 64 KiB");
    for (std::uint32_t bit = 0; bit < pipeInterleaveBits; ++bit) geometry.equation[bit] = inner[bit];
    for (std::uint32_t bit = 0; bit < log2Pipes; ++bit) geometry.equation[pipeInterleaveBits + bit] = pipe[bit];
    for (std::uint32_t bit = 0; bit < bankBits; ++bit) geometry.equation[pipeInterleaveBits + log2Pipes + bit] = bank[bit];
    for (auto bit = pipeInterleaveBits; bit < innerBits; ++bit) geometry.equation[bit + log2Pipes + bankBits] = inner[bit];
    geometry.layerBankStep = prt ? 0u : mode.banks / 2u - 1u;
    geometry.layerThickness = thickMacro ? 4u : 1u;
    geometry.bankMask = mode.banks - 1u;
    geometry.bankShift = pipeInterleaveBits + log2Pipes;
    return geometry;
}

GcnMultisampleTextureLayout::GcnMultisampleTextureLayout(TextureTileMode tileMode, std::uint32_t elementBytes, std::uint32_t fragments, std::uint32_t width, std::uint32_t height) : elementBytes(elementBytes), fragments(fragments), width(width), height(height) {
    Require(IsGcnDepthTiled(tileMode) && (elementBytes == 1u || elementBytes == 2u || elementBytes == 4u) && (fragments == 2u || fragments == 4u || fragments == 8u), "PS4 multisampled depth layout needs a 2D or PRT depth tile mode, 1, 2 or 4 bytes and 2, 4 or 8 samples");
    Require(width != 0u && width <= 16384u && height != 0u && height <= 16384u, "invalid PS4 multisampled depth extent");
    const auto geometry = GcnTiling(tileMode, elementBytes, fragments);
    blockWidth = geometry.blockWidth;
    blockHeight = geometry.blockHeight;
    blockBytes = geometry.blockBytes;
    splitSlices = geometry.splitSlices;
    Require(width % blockWidth == 0u, "PS4 multisampled depth pitch is not a whole number of macro tiles");
    sliceBytes = static_cast<std::uint64_t>(width / blockWidth) * ((height + blockHeight - 1u) / blockHeight) * blockBytes;
    const auto bits = [&](std::uint32_t coordinate) {
        std::uint32_t value = 0u;
        for (std::uint32_t bit = 0; bit < 16u; ++bit) value |= static_cast<std::uint32_t>(std::popcount(coordinate & geometry.equation[bit]) & 1) << bit;
        for (std::uint32_t bit = 0; bit < geometry.splitMasks.size(); ++bit) value |= static_cast<std::uint32_t>(std::popcount(coordinate & geometry.splitMasks[bit]) & 1) << (16u + bit);
        return value;
    };
    xBits.resize(width);
    yBits.resize(height);
    fragmentBits.resize(fragments);
    for (std::uint32_t x = 0; x < width; ++x) xBits[x] = bits(x & 0xfffu);
    for (std::uint32_t y = 0; y < height; ++y) yBits[y] = bits((y & 0xfffu) << 12u);
    for (std::uint32_t fragment = 0; fragment < fragments; ++fragment) fragmentBits[fragment] = bits(fragment << GcnSampleShift);
}

std::uint64_t GcnMultisampleTextureLayout::offset(std::uint32_t x, std::uint32_t y, std::uint32_t fragment) const {
    const auto block = static_cast<std::uint64_t>(y / blockHeight) * (width / blockWidth) + x / blockWidth;
    const auto bits = xBits[x] ^ yBits[y] ^ fragmentBits[fragment];
    return (bits >> 16u) * sliceBytes + block * blockBytes + (bits & 0xffffu);
}

std::uint64_t GcnMultisampleTextureLayout::Offset(std::uint32_t x, std::uint32_t y, std::uint32_t fragment) const {
    Require(x < width && y < height && fragment < fragments, "PS4 multisampled depth coordinate is outside its extent");
    return offset(x, y, fragment);
}

void GcnMultisampleTextureLayout::transfer(std::span<const std::byte> source, std::span<std::byte> destination, bool retile) const {
    const auto sourceBytes = retile ? LinearBytes() : Bytes();
    const auto destinationBytes = retile ? Bytes() : LinearBytes();
    Require(source.size() >= sourceBytes && destination.size() >= destinationBytes, "PS4 multisampled depth transfer buffer is too small");
    std::uint64_t linear = 0;
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            for (std::uint32_t fragment = 0; fragment < fragments; ++fragment) {
                const auto tiled = offset(x, y, fragment);
                std::memcpy(destination.data() + (retile ? tiled : linear), source.data() + (retile ? linear : tiled), elementBytes);
                linear += elementBytes;
            }
        }
    }
}

void GcnMultisampleTextureLayout::Detile(std::span<const std::byte> source, std::span<std::byte> destination) const {
    transfer(source, destination, false);
}

void GcnMultisampleTextureLayout::TileHoisted(std::span<const std::byte> source, std::span<std::byte> destination) const {
    transfer(source, destination, true);
}

namespace {

SurfaceGeometry describeGcnVolume(const GuestTextureResource& descriptor) {
    Require(descriptor.mipCount != 0 && descriptor.mipCount <= 16u, "texture mip count is out of range");
    const auto bytes = BytesPerElement(descriptor.format);
    const auto texelWidth = BlockWidth(descriptor.format);
    const auto texelHeight = BlockHeight(descriptor.format);
    Require(texelWidth == 1u && texelHeight == 1u, "PS4 block-compressed volumes are tiled thin, which is not implemented");
    const auto depth = descriptor.depthOrLastArray + 1u;
    const bool macro = IsGcnMacroTiled(descriptor.tileMode);
    Require(!macro || descriptor.mipCount == 1u, "PS4 2D thick volumes with several mip levels are not implemented");
    const auto block = macro ? GcnTiling(descriptor.tileMode, bytes) : GcnTileGeometry{0u, 8u, 8u, {}};
    SurfaceGeometry geometry;
    geometry.mips.resize(descriptor.mipCount);
    std::uint64_t offset = 0, linearOffset = 0;
    for (std::uint32_t level = 0; level < descriptor.mipCount; ++level) {
        auto levelWidth = std::max(descriptor.gcnPitch >> level, 1u);
        auto levelHeight = std::max(descriptor.height >> level, 1u);
        auto levelDepth = std::max(depth >> level, 1u);
        if (descriptor.gcnPow2Pad && descriptor.mipCount > 1u) {
            if (level != 0) levelWidth = std::bit_ceil(levelWidth);
            levelHeight = std::bit_ceil(levelHeight);
            levelDepth = std::bit_ceil(levelDepth);
        }
        const bool thin = level != 0 && levelDepth < 4u;
        auto rowElements = AlignUp(levelWidth, block.blockWidth);
        const auto rows = AlignUp(levelHeight, block.blockHeight);
        if (thin) while ((rowElements * rows * bytes) % 256u != 0) rowElements += 8u;
        const auto thickness = thin ? 1u : 4u;
        const auto slabs = (levelDepth + thickness - 1u) / thickness;
        if (level == 0 && rowElements != descriptor.gcnPitch) Require(false, "PS4 volume pitch " + std::to_string(descriptor.gcnPitch) + " is not padded to the thick micro tile");
        auto& mip = geometry.mips[level];
        mip.width = TexelLevelDimension(descriptor.width, level, texelWidth);
        mip.height = TexelLevelDimension(descriptor.height, level, texelHeight);
        mip.blocksPerRow = rowElements / block.blockWidth;
        mip.pitchBytes = rowElements * bytes;
        mip.tiledSize = static_cast<std::uint64_t>(rowElements) * rows * thickness * bytes;
        mip.gcnMicroTiled = thin;
        mip.linearSize = static_cast<std::uint64_t>(mip.pitchBytes) * mip.height;
        mip.tiledOffset = offset;
        mip.linearOffset = linearOffset;
        offset += mip.tiledSize * slabs;
        linearOffset += mip.linearSize;
    }
    geometry.layers = depth;
    geometry.imageDepth = depth;
    geometry.thick = true;
    geometry.blockDepth = 4u;
    geometry.levelMajor = descriptor.mipCount > 1u;
    geometry.guestBytes = offset;
    geometry.layerBytes = geometry.mips[0].tiledSize;
    geometry.sliceLinearBytes = linearOffset;
    return geometry;
}

SurfaceGeometry describeGcnMultisampled(const GuestTextureResource& descriptor) {
    Require(GcnMultisampleTiled(descriptor.tileMode), "PS4 multisampled textures outside the depth tile modes and the 2D color tile modes are not implemented");
    if (descriptor.samples != 2u && descriptor.samples != 4u && descriptor.samples != 8u) Require(false, "a PS4 multisampled texture of " + std::to_string(descriptor.samples) + " samples is not implemented");
    Require(descriptor.mipCount == 1u && descriptor.baseArray == 0u && descriptor.depthOrLastArray == 0u, "PS4 multisampled texture mip levels or array layers are not implemented");
    Require(!IsBlockCompressed(descriptor.format), "a PS4 multisampled block-compressed texture is not implemented");
    SurfaceGeometry geometry;
    geometry.mips = ComputeGcnMipLayout(descriptor.tileMode, descriptor.format, descriptor.width, descriptor.height, descriptor.gcnPitch, descriptor.gcnPow2Pad, 1u, false, 1u, false, descriptor.samples);
    geometry.guestBytes = geometry.mips[0].tiledSize;
    geometry.layerBytes = geometry.guestBytes;
    geometry.sliceLinearBytes = geometry.mips[0].linearSize;
    return geometry;
}

SurfaceGeometry describeGcnSurface(const GuestTextureResource& descriptor) {
    Require(!IsGcnThick(descriptor.tileMode) || descriptor.dimension == TextureDimension::k3D, "PS4 thick tile modes are only implemented for 3D textures");
    if (IsGcnThick(descriptor.tileMode)) return describeGcnVolume(descriptor);
    if (descriptor.dimension == TextureDimension::k2DMsaa) return describeGcnMultisampled(descriptor);
    const bool volume = descriptor.dimension == TextureDimension::k3D;
    const bool layered = volume || descriptor.dimension == TextureDimension::k2DArray || descriptor.dimension == TextureDimension::k1DArray || descriptor.dimension == TextureDimension::kCube;
    SurfaceGeometry geometry;
    geometry.layers = layered ? descriptor.depthOrLastArray + 1u : 1u;
    const auto allocatedSlices = layered && !volume && descriptor.mipCount > 1u ? std::max(geometry.layers, descriptor.gcnAllocatedSlices) : geometry.layers;
    geometry.levelMajor = geometry.layers > 1u && descriptor.mipCount > 1u;
    geometry.mips = ComputeGcnMipLayout(descriptor.tileMode, descriptor.format, descriptor.width, descriptor.height, descriptor.gcnPitch, descriptor.gcnPow2Pad, descriptor.mipCount, descriptor.gcnLinearGeneral, allocatedSlices, volume);
    geometry.imageLayers = volume ? 1u : geometry.layers;
    geometry.imageDepth = volume ? geometry.layers : 1u;
    geometry.guestBytes = geometry.mips.back().tiledOffset + geometry.mips.back().tiledSize * GcnLevelSlices(allocatedSlices, descriptor.mipCount - 1u, descriptor.mipCount, descriptor.gcnPow2Pad, volume);
    geometry.layerBytes = geometry.guestBytes / geometry.layers;
    for (const auto& mip : geometry.mips) geometry.sliceLinearBytes = std::max(geometry.sliceLinearBytes, mip.linearOffset + mip.linearSize);
    return geometry;
}

}

SurfaceGeometry DescribeSurface(const GuestTextureResource& descriptor) {
    if (descriptor.gcnPitch != 0) return describeGcnSurface(descriptor);
    SurfaceGeometry geometry;
    if (descriptor.samples != 1u && descriptor.tileMode != TextureTileMode::kLinear) {
        Require(descriptor.samples == 2u || descriptor.samples == 4u || descriptor.samples == 8u, "multisampled surface fragment count is not implemented");
        Require(descriptor.dimension == TextureDimension::k2DMsaa && descriptor.baseArray == 0u && descriptor.depthOrLastArray == 0u, "multisampled surface dimension or array range is not implemented");
        Require(descriptor.mipCount == 1u && descriptor.allocatedMipCount == 1u && descriptor.baseLevel == 0u && descriptor.lastLevel == 0u, "multisampled surface mip levels are not implemented");
        Require(descriptor.width != 0u && descriptor.width <= 16384u && descriptor.height != 0u && descriptor.height <= 16384u, "invalid multisampled surface extent");
        Require(!IsBlockCompressed(descriptor.format), "multisampled block-compressed surface is not implemented");
    }
    if (descriptor.dimension == TextureDimension::k3D && (descriptor.tileMode == TextureTileMode::kZ64KBX || descriptor.tileMode == TextureTileMode::kR64KBX)) {
        const auto depth = descriptor.depthOrLastArray + 1u;
        geometry.mips = ComputeMipLayout(descriptor.tileMode, descriptor.format, descriptor.width, descriptor.height, descriptor.mipCount);
        geometry.layers = depth;
        geometry.imageDepth = depth;
        geometry.guestBytes = ComputeSurfaceSize(geometry.mips, depth);
        geometry.layerBytes = geometry.guestBytes / depth;
        for (const auto& mip : geometry.mips) geometry.sliceLinearBytes = std::max(geometry.sliceLinearBytes, mip.linearOffset + mip.linearSize);
        return geometry;
    }
    if (descriptor.dimension == TextureDimension::k3D) {
        const auto depth = descriptor.depthOrLastArray + 1u;
        const auto thick = ComputeThickLayout(descriptor.tileMode, descriptor.format, descriptor.width, descriptor.height, depth, descriptor.mipCount);
        geometry.mips = thick.mips;
        geometry.layers = depth;
        geometry.imageDepth = depth;
        geometry.guestBytes = thick.guestBytes;
        geometry.sliceLinearBytes = thick.sliceLinearBytes;
        geometry.thick = descriptor.tileMode != TextureTileMode::kLinear;
        geometry.blockDepth = thick.blockDepth;
        geometry.layerBytes = thick.slabBytes;
        return geometry;
    }
    if (descriptor.dimension == TextureDimension::k2DMsaa && descriptor.tileMode != TextureTileMode::kLinear) {
        Require(descriptor.samples > 1u && std::has_single_bit(descriptor.samples), "multisampled texture has an invalid sample count");
        const auto bytesPerElement = BytesPerElement(descriptor.format);
        Require(std::has_single_bit(bytesPerElement), "multisampled texture format has an unsupported element size");
        const auto block = GetBlockLayout(descriptor.tileMode, bytesPerElement);
        Require(block.blockSize == 4096u || block.blockSize == 65536u, "multisampled surface requires 4 KiB or 64 KiB blocks");
        const auto log2Samples = static_cast<std::uint32_t>(std::countr_zero(descriptor.samples));
        const auto log2Pixels = static_cast<std::uint32_t>(std::countr_zero(block.blockSize)) - static_cast<std::uint32_t>(std::countr_zero(bytesPerElement)) - log2Samples;
        const auto log2Width = (log2Pixels + ((log2Samples & 1u) == 0u ? 1u : 0u)) / 2u;
        const auto blockWidth = 1u << log2Width;
        const auto blockHeight = 1u << (log2Pixels - log2Width);
        const auto align = [](std::uint32_t extent, std::uint32_t blockDimension) {
            return (static_cast<std::uint64_t>(extent) + blockDimension - 1u) / blockDimension * blockDimension;
        };
        geometry.guestBytes = align(descriptor.width, blockWidth) * align(descriptor.height, blockHeight) * bytesPerElement * descriptor.samples;
        geometry.layerBytes = geometry.guestBytes;
        geometry.layers = 1;
        geometry.imageLayers = 1;
        geometry.imageDepth = 1;
        geometry.sliceLinearBytes = static_cast<std::uint64_t>(descriptor.width) * descriptor.height * descriptor.samples * bytesPerElement;
        geometry.mips.push_back({0u, geometry.guestBytes, 0u, geometry.sliceLinearBytes, descriptor.width, descriptor.height, static_cast<std::uint32_t>(align(descriptor.width, blockWidth) / blockWidth), descriptor.width * descriptor.samples * bytesPerElement, false, 0u, 0u});
        return geometry;
    }
    geometry.mips = ComputeMipLayout(descriptor.tileMode, descriptor.format, descriptor.width, descriptor.height, descriptor.mipCount, descriptor.linearPitch);
    const bool layered = descriptor.dimension == TextureDimension::k2DArray || descriptor.dimension == TextureDimension::k1DArray || descriptor.dimension == TextureDimension::kCube;
    geometry.layers = layered ? descriptor.depthOrLastArray + 1u : 1u;
    geometry.imageLayers = geometry.layers;
    geometry.guestBytes = ComputeSurfaceSize(geometry.mips, geometry.layers);
    geometry.layerBytes = geometry.guestBytes / geometry.layers;
    for (const auto& mip : geometry.mips) geometry.sliceLinearBytes = std::max(geometry.sliceLinearBytes, mip.linearOffset + mip.linearSize);
    return geometry;
}

bool LevelsLieAsInChain(const GuestTextureResource& view, const GuestTextureResource& chain) {
    if (view.mipCount == chain.mipCount) return true;
    if (view.mipCount > chain.mipCount) return false;
    const auto own = DescribeSurface(view);
    const auto whole = DescribeSurface(chain);
    if (own.mips.size() > whole.mips.size() || own.thick != whole.thick || own.blockDepth != whole.blockDepth) return false;
    const auto lastLayer = own.layers - 1u;
    return std::equal(own.mips.begin(), own.mips.end(), whole.mips.begin(), [&](const TileMipLayout& mine, const TileMipLayout& theirs) {
        if (own.GuestOffset(0u, mine) != whole.GuestOffset(0u, theirs) || own.GuestOffset(lastLayer, mine) != whole.GuestOffset(lastLayer, theirs)) return false;
        if (mine.blocksPerRow != theirs.blocksPerRow || mine.pitchBytes != theirs.pitchBytes || mine.gcnMicroTiled != theirs.gcnMicroTiled || mine.gcnSplitStride != theirs.gcnSplitStride) return false;
        return mine.tail == theirs.tail && mine.tailX == theirs.tailX && mine.tailY == theirs.tailY;
    });
}

std::uint64_t DescribeSurfaceGuestBytes(const GuestTextureResource& descriptor) {
    const bool multisampled = descriptor.samples != 1u && descriptor.tileMode != TextureTileMode::kLinear;
    if (descriptor.gcnPitch != 0 || multisampled || descriptor.dimension == TextureDimension::k3D || (descriptor.dimension == TextureDimension::k2DMsaa && descriptor.tileMode != TextureTileMode::kLinear)) return DescribeSurface(descriptor).guestBytes;
    MipLayoutStorage storage;
    const auto mips = ComputeMipLayoutInto(storage, descriptor.tileMode, descriptor.format, descriptor.width, descriptor.height, descriptor.mipCount, descriptor.linearPitch);
    const bool layered = descriptor.dimension == TextureDimension::k2DArray || descriptor.dimension == TextureDimension::k1DArray || descriptor.dimension == TextureDimension::kCube;
    return ComputeSurfaceSize(mips, layered ? descriptor.depthOrLastArray + 1u : 1u);
}

std::uint64_t SurfaceGuestBytes(const GuestTextureResource& descriptor) {
    return RuntimeSwitches::Set(RuntimeSwitch::NoSizeOnlySurfaceBytes) ? DescribeSurface(descriptor).guestBytes : DescribeSurfaceGuestBytes(descriptor);
}

std::optional<MinLodResidency> MinLodResidentLevels(const GuestTextureResource& descriptor) {
    if (descriptor.baseLevel != 0u || descriptor.dccAddress != 0u || descriptor.samples != 1u || descriptor.gcnPitch != 0u) return std::nullopt;
    if (descriptor.dimension != TextureDimension::k2D && descriptor.dimension != TextureDimension::k2DArray) return std::nullopt;
    const auto clamp = static_cast<std::uint32_t>(EffectiveMinLod(descriptor));
    if (clamp == 0u) return std::nullopt;
    const auto geometry = DescribeSurface(descriptor);
    if (geometry.thick || geometry.levelMajor || geometry.layers != 1u || clamp >= geometry.mips.size()) return std::nullopt;
    std::uint64_t resident = 0;
    for (std::size_t level = clamp; level < geometry.mips.size(); ++level) resident = std::max(resident, geometry.mips[level].tiledOffset + geometry.mips[level].tiledSize);
    for (std::uint32_t level = 0; level < clamp; ++level) {
        if (geometry.mips[level].tail || geometry.mips[level].tiledOffset < resident) return std::nullopt;
    }
    if (resident == 0u || resident >= geometry.guestBytes) return std::nullopt;
    return MinLodResidency{clamp, resident};
}

bool LevelsFitAllocation(const GuestTextureResource& surface, std::uint32_t levels) {
    Require(levels >= surface.mipCount && levels <= 16u, "a view's mip chain must cover the surface's levels and at most 16");
    auto view = surface;
    view.mipCount = levels;
    const auto allocated = DescribeSurface(surface);
    const auto extended = DescribeSurface(view);
    if (allocated.guestBytes != extended.guestBytes || allocated.layerBytes != extended.layerBytes || allocated.layers != extended.layers) return false;
    for (std::uint32_t level = 0; level < surface.mipCount; ++level) {
        const auto& before = allocated.mips[level];
        const auto& after = extended.mips[level];
        if (before.tiledOffset != after.tiledOffset || before.tiledSize != after.tiledSize || before.blocksPerRow != after.blocksPerRow || before.tail != after.tail || before.tailX != after.tailX || before.tailY != after.tailY) return false;
    }
    for (auto level = surface.mipCount; level < levels; ++level) {
        const auto& mip = extended.mips[level];
        if (mip.tiledOffset + mip.tiledSize > extended.layerBytes) return false;
    }
    return true;
}

GuestTextureResource ViewedArrayWindow(const GuestTextureResource& viewed, bool keysReadAsStored) {
    const bool layered = viewed.dimension == TextureDimension::k2DArray || viewed.dimension == TextureDimension::k1DArray || viewed.dimension == TextureDimension::kCube;
    if (!layered || viewed.baseArray == 0 || viewed.baseArray > viewed.depthOrLastArray || (viewed.dccAddress != 0 && !keysReadAsStored) || IsGcnMacroTiled(viewed.tileMode)) return viewed;
    std::uint32_t sliceMask = 0;
    if (const auto xorMode = XorSwizzleMode(viewed.tileMode); xorMode != 0u) {
        const auto* equation = FindTextureSwizzleEquation(xorMode, BytesPerElement(viewed.format));
        if (equation == nullptr) return viewed;
        std::uint32_t sliceBits = 0;
        for (const auto bit : equation->bits) sliceBits |= bit >> 24u;
        sliceMask = sliceBits == 0 ? 0u : (1u << std::bit_width(sliceBits)) - 1u;
    }
    const auto first = viewed.baseArray & ~sliceMask;
    if (first == 0) return viewed;
    const auto geometry = DescribeSurface(viewed);
    if (geometry.thick || geometry.levelMajor || geometry.layers != viewed.depthOrLastArray + 1u) return viewed;
    auto window = viewed;
    window.baseAddress = viewed.baseAddress + geometry.GuestLayerOffset(first);
    window.depthOrLastArray = viewed.depthOrLastArray - first;
    window.baseArray = viewed.baseArray - first;
    window.dccAddress = 0;
    return window;
}

GuestTextureResource ArrayLayerWindow(const GuestTextureResource& viewed, std::uint32_t maxArrayLayers) {
    const bool layered = viewed.dimension == TextureDimension::k2DArray || viewed.dimension == TextureDimension::k1DArray || viewed.dimension == TextureDimension::kCube;
    if (viewed.depthOrLastArray < maxArrayLayers || !layered) return viewed;
    Require(viewed.dimension != TextureDimension::kCube, "an image with more layers than maxImageArrayLayers that is not a 1D or 2D array is not implemented");
    Require(viewed.baseArray <= viewed.depthOrLastArray, "an image view's first array slice lies past its last");
    Require(viewed.depthOrLastArray - viewed.baseArray < maxArrayLayers, "an image view of more array slices than maxImageArrayLayers is not implemented");
    if (const auto xorMode = XorSwizzleMode(viewed.tileMode); xorMode != 0u) {
        const auto* equation = FindTextureSwizzleEquation(xorMode, BytesPerElement(viewed.format));
        Require(equation != nullptr && std::none_of(equation->bits.begin(), equation->bits.end(), [](std::uint32_t bit) { return (bit & 0xff000000u) != 0; }), "an image view past maxImageArrayLayers of a swizzle that depends on the slice is not implemented");
    }
    const auto geometry = DescribeSurface(viewed);
    Require(!geometry.thick && geometry.layers == viewed.depthOrLastArray + 1u, "an array past maxImageArrayLayers must be a thin array");
    auto window = viewed;
    window.baseAddress = viewed.baseAddress + geometry.GuestLayerOffset(viewed.baseArray);
    window.depthOrLastArray = viewed.depthOrLastArray - viewed.baseArray;
    window.baseArray = 0;
    return window;
}

std::vector<TileMipLayout> ComputeElementMipLayout(TextureTileMode tileMode, std::uint32_t bytesPerElement, std::uint32_t width, std::uint32_t height, std::uint32_t mipCount) {
    Require(width != 0 && height != 0 && mipCount != 0 && mipCount <= 16u, "invalid surface mip chain");
    Require(!IsGcnTiled(tileMode), "PS4 surfaces are laid out by ComputeGcnMipLayout from their pitch");
    if (tileMode == TextureTileMode::kLinear) return ComputeLinearMipLayout(bytesPerElement, 1u, 1u, width, height, mipCount, 0u);
    return ComputeTiledMipLayout(tileMode, bytesPerElement, 1u, 1u, width, height, mipCount);
}

std::uint64_t ComputeSurfaceSize(std::span<const TileMipLayout> mips, std::uint32_t arrayLayers) {
    Require(!mips.empty(), "cannot compute surface size for an empty mip chain");
    Require(arrayLayers != 0, "cannot compute surface size for zero array layers");

    std::uint64_t sliceSize = 0;
    for (const auto& mip : mips) {
        Require(mip.tiledSize != 0, "encountered a zero-sized mip level while computing surface size");
        sliceSize = std::max(sliceSize, mip.tiledOffset + mip.tiledSize);
    }

    Require(sliceSize <= UINT64_MAX / arrayLayers, "tiled texture surface size overflows");
    return sliceSize * arrayLayers;
}

}
