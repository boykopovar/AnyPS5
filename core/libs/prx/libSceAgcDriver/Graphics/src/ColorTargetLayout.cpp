#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureSwizzleEquations.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace AgcDriver::Graphics {
namespace {

void require(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(reason);
}

std::uint32_t parity(std::uint32_t value) {
    return static_cast<std::uint32_t>(std::popcount(value)) & 1u;
}

std::uint32_t standardOffset(std::uint32_t x, std::uint32_t y, std::uint32_t elementBytes) {
    switch (elementBytes) {
        case 1u: return ((y << 4) & 0x1f0u) ^ ((y << 5) & 0x400u) ^ (x & 0x00fu) ^ ((x << 5) & 0x200u) ^ ((x << 6) & 0x800u);
        case 2u: return ((y << 4) & 0x070u) ^ ((y << 5) & 0x100u) ^ ((y << 6) & 0x400u) ^ ((x << 1) & 0x00eu) ^ ((x << 4) & 0x080u) ^ ((x << 5) & 0x200u) ^ ((x << 6) & 0x800u);
        case 4u: return ((y << 4) & 0x070u) ^ ((y << 5) & 0x100u) ^ ((y << 6) & 0x400u) ^ ((x << 2) & 0x00cu) ^ ((x << 5) & 0x080u) ^ ((x << 6) & 0x200u) ^ ((x << 7) & 0x800u);
        case 8u: return ((y << 4) & 0x030u) ^ ((y << 6) & 0x100u) ^ ((y << 7) & 0x400u) ^ ((x << 3) & 0x008u) ^ ((x << 5) & 0x0c0u) ^ ((x << 6) & 0x200u) ^ ((x << 7) & 0x800u);
        default: return ((y << 4) & 0x030u) ^ ((y << 6) & 0x100u) ^ ((y << 7) & 0x400u) ^ ((x << 6) & 0x0c0u) ^ ((x << 7) & 0x200u) ^ ((x << 8) & 0x800u);
    }
}

std::uint32_t standard64Extra(std::uint32_t x, std::uint32_t y, std::uint32_t elementBytes) {
    switch (elementBytes) {
        case 1u: return ((x << 7) & 0x2000u) ^ ((x << 8) & 0x8000u) ^ ((y << 6) & 0x1000u) ^ ((y << 7) & 0x4000u);
        case 2u: return ((x << 7) & 0x2000u) ^ ((x << 8) & 0x8000u) ^ ((y << 7) & 0x1000u) ^ ((y << 8) & 0x4000u);
        case 4u: return ((x << 8) & 0x2000u) ^ ((x << 9) & 0x8000u) ^ ((y << 7) & 0x1000u) ^ ((y << 8) & 0x4000u);
        case 8u: return ((x << 8) & 0x2000u) ^ ((x << 9) & 0x8000u) ^ ((y << 8) & 0x1000u) ^ ((y << 9) & 0x4000u);
        default: return ((x << 9) & 0x2000u) ^ ((x << 10) & 0x8000u) ^ ((y << 8) & 0x1000u) ^ ((y << 9) & 0x4000u);
    }
}

}

ColorTileMode DecodeColorTileMode(std::uint32_t attrib3) {
    const auto resourceType = (attrib3 >> 24u) & 3u;
    require((attrib3 & 0x80002000u) == 0 && ((resourceType == 0 && (attrib3 & 0x1fffu) == 0) || resourceType == 1 || resourceType == 2) && ((attrib3 >> 27u) & 7u) == 1, "AGC graphics: unsupported color depth, dimension, resource level or metadata mode");
    const auto mode = (attrib3 >> 14u) & 0x1fu;
    const auto fmaskMode = (attrib3 >> 19u) & 0x1fu;
    require(mode == 0 || mode == 5 || mode == 9 || mode == 0x15 || mode == 0x16 || mode == 0x18 || mode == 0x1a || mode == 0x1b, "AGC graphics: unsupported color tile mode");
    require(fmaskMode == 0 || fmaskMode == 0x18 || fmaskMode == (mode & ~3u), "AGC graphics: unsupported color FMASK swizzle mode");
    require(resourceType != 0 || mode == 0 || mode == 0x1b, "AGC graphics: 1D color targets with a standard swizzle mode are invalid");
    return static_cast<ColorTileMode>(mode);
}

TileMipLayout ComputeColorTargetMipLayout(ColorTileMode mode, std::uint32_t bytesPerElement, std::uint32_t surfaceWidth, std::uint32_t surfaceHeight, std::uint32_t mipCount, std::uint32_t mipLevel) {
    require(!ColorTileModeIsGcn(mode), "AGC graphics: PS4 color target mips are laid out by ComputeGcnMipLayout");
    auto mips = ComputeElementMipLayout(ColorTextureTileMode(mode), bytesPerElement, surfaceWidth, surfaceHeight, mipCount);
    require(mipLevel < mips.size(), "AGC graphics: color target mip is outside its surface");
    auto mip = mips[mipLevel];
    const ColorTargetLayout target(mip.width, mip.height, mode, bytesPerElement);
    require(mip.tiledSize == target.Bytes(), "AGC graphics: color target mip tiling differs from its surface layout");
    mip.tiledOffset = 0;
    mip.linearOffset = 0;
    mip.pitchBytes = mip.width * bytesPerElement;
    mip.linearSize = target.LinearBytes();
    return mip;
}

namespace {

struct SwizzleTables {
    std::vector<std::uint32_t> x;
    std::vector<std::uint32_t> y;
};

const SwizzleTables& equationTables(ColorTileMode mode, std::uint32_t bytesPerElement, std::uint32_t blockWidth, std::uint32_t blockHeight) {
    static std::once_flag once[5][5];
    static SwizzleTables tables[5][5];
    const auto modeIndex = mode == ColorTileMode::S4KBX ? 0u : mode == ColorTileMode::D4KBX ? 1u : mode == ColorTileMode::D64KBX ? 2u : mode == ColorTileMode::Z64KBX ? 4u : 3u;
    const auto index = static_cast<std::size_t>(std::countr_zero(bytesPerElement));
    std::call_once(once[modeIndex][index], [&] {
        const auto* equation = FindTextureSwizzleEquation(static_cast<std::uint32_t>(mode), bytesPerElement);
        require(equation != nullptr, "AGC graphics: no XOR swizzle equation for the color tile mode and element size");
        auto& table = tables[modeIndex][index];
        table.x.resize(blockWidth);
        table.y.resize(blockHeight);
        for (std::uint32_t x = 0; x < blockWidth; ++x) {
            std::uint32_t offset = 0;
            for (std::uint32_t bit = 0; bit < 16u; ++bit) offset |= parity(x & equation->bits[bit] & 0xfffu) << bit;
            table.x[x] = offset;
        }
        for (std::uint32_t y = 0; y < blockHeight; ++y) {
            std::uint32_t offset = 0;
            for (std::uint32_t bit = 0; bit < 16u; ++bit) offset |= parity((y << 12u) & equation->bits[bit] & 0xfff000u) << bit;
            table.y[y] = offset;
        }
    });
    return tables[modeIndex][index];
}

const SwizzleTables& standardTables(std::uint32_t bytesPerElement, std::uint32_t blockWidth, std::uint32_t blockHeight, bool block64KB) {
    static std::once_flag once[2][5];
    static SwizzleTables tables[2][5];
    const auto index = static_cast<std::size_t>(std::countr_zero(bytesPerElement));
    std::call_once(once[block64KB][index], [&] {
        auto& table = tables[block64KB][index];
        table.x.resize(blockWidth);
        table.y.resize(blockHeight);
        for (std::uint32_t x = 0; x < blockWidth; ++x) table.x[x] = standardOffset(x, 0, bytesPerElement) ^ (block64KB ? standard64Extra(x, 0, bytesPerElement) : 0u);
        for (std::uint32_t y = 0; y < blockHeight; ++y) table.y[y] = standardOffset(0, y, bytesPerElement) ^ (block64KB ? standard64Extra(0, y, bytesPerElement) : 0u);
    });
    return tables[block64KB][index];
}

}

ColorTargetLayout::ColorTargetLayout(std::uint32_t width, std::uint32_t height, ColorTileMode mode, std::uint32_t bytesPerElement, std::uint32_t pipeBankXor) : width(width), height(height), pitch(width), mode(mode), bytes(0), elementBytes(bytesPerElement), pipeBankXor(pipeBankXor) {
    require(width != 0 && height != 0 && width <= 16384 && height <= 16384, "AGC graphics: invalid color surface extent");
    require(std::has_single_bit(bytesPerElement) && bytesPerElement <= 16u, "AGC graphics: unsupported color element size");
    require(pipeBankXor == 0 || (ColorTileModeIsGcn(mode) && !ColorTileModeIsLinear(mode)) || (ColorTileModeIsXor(mode) && pipeBankXor < ColorTileModeBlockBytes(mode) && pipeBankXor % 256u == 0), "AGC graphics: a color pipe/bank XOR applies only to whole 256-byte units of XOR swizzle blocks");
    require(mode != ColorTileMode::D64KBX || (pipeBankXor & ~0xcf00u) == 0, "AGC graphics: unsupported display color pipe/bank XOR column bits");
    std::uint32_t paddedHeight = height;
    switch (mode) {
        case ColorTileMode::Linear: {
            const auto pitchAlignment = 256u / bytesPerElement;
            pitch = (width + pitchAlignment - 1u) / pitchAlignment * pitchAlignment;
            break;
        }
        case ColorTileMode::GcnLinear: {
            const auto pitchAlignment = std::max(8u, 64u / bytesPerElement);
            pitch = (width + pitchAlignment - 1u) / pitchAlignment * pitchAlignment;
            break;
        }
        case ColorTileMode::GcnLinearGeneral:
            pitch = width;
            break;
        case ColorTileMode::S4KBX:
        case ColorTileMode::D4KBX:
        case ColorTileMode::Z64KBX:
        case ColorTileMode::D64KBX:
        case ColorTileMode::RenderTarget: {
            const auto log2Elements = static_cast<std::uint32_t>(std::countr_zero(ColorTileModeBlockBytes(mode))) - static_cast<std::uint32_t>(std::countr_zero(bytesPerElement));
            blockWidth = 1u << ((log2Elements + 1u) / 2u);
            blockHeight = 1u << (log2Elements / 2u);
            pitch = (width + blockWidth - 1u) / blockWidth * blockWidth;
            paddedHeight = (height + blockHeight - 1u) / blockHeight * blockHeight;
            const auto& tables = equationTables(mode, bytesPerElement, blockWidth, blockHeight);
            xOffsets = tables.x.data();
            yOffsets = tables.y.data();
            if (mode == ColorTileMode::RenderTarget || mode == ColorTileMode::Z64KBX) equation = FindTextureSwizzleEquation(static_cast<std::uint32_t>(mode), bytesPerElement);
            break;
        }
        case ColorTileMode::Standard4KB:
        case ColorTileMode::Standard64KB: {
            const auto log2Bytes = static_cast<std::uint32_t>(std::countr_zero(bytesPerElement));
            const bool block64KB = mode == ColorTileMode::Standard64KB;
            const auto log2Side = block64KB ? 8u : 6u;
            blockWidth = 1u << (log2Side - log2Bytes / 2u);
            blockHeight = 1u << (log2Side - (log2Bytes + 1u) / 2u);
            pitch = (width + blockWidth - 1u) / blockWidth * blockWidth;
            paddedHeight = (height + blockHeight - 1u) / blockHeight * blockHeight;
            const auto& tables = standardTables(bytesPerElement, blockWidth, blockHeight, block64KB);
            xOffsets = tables.x.data();
            yOffsets = tables.y.data();
            break;
        }
        case ColorTileMode::GcnThin1D:
        case ColorTileMode::GcnDisplay1D:
        case ColorTileMode::GcnDisplay2D:
        case ColorTileMode::GcnThin2D:
        case ColorTileMode::GcnDisplayPrt:
        case ColorTileMode::GcnDisplay2DPrt:
        case ColorTileMode::GcnThinPrt:
        case ColorTileMode::GcnThin2DPrt: {
            const auto geometry = GcnTiling(ColorTextureTileMode(mode), bytesPerElement);
            require(pipeBankXor == 0 || (geometry.bankMask != 0u && (pipeBankXor & ~GcnSwizzleMask(geometry)) == 0), "AGC graphics: a PS4 color swizzle applies only to the pipe and bank bits of a 2D-tiled mode");
            blockWidth = geometry.blockWidth;
            blockHeight = geometry.blockHeight;
            pitch = (width + blockWidth - 1u) / blockWidth * blockWidth;
            paddedHeight = (height + blockHeight - 1u) / blockHeight * blockHeight;
            gcn = true;
            gcnEquation = geometry.equation;
            if (geometry.bankMask != 0u) baseAlignment = static_cast<std::size_t>(geometry.bankMask + 1u) << geometry.bankShift;
            break;
        }
        case ColorTileMode::GcnThick1D: {
            require(pipeBankXor == 0, "AGC graphics: a PS4 thick color target has no bank XOR");
            blockWidth = 8u;
            blockHeight = 8u;
            pitch = (width + blockWidth - 1u) / blockWidth * blockWidth;
            paddedHeight = (height + blockHeight - 1u) / blockHeight * blockHeight;
            gcn = true;
            thick = true;
            break;
        }
        default: throw std::runtime_error("AGC graphics: unsupported color tile mode");
    }
    blockBytes = gcn ? static_cast<std::size_t>(blockWidth) * blockHeight * bytesPerElement : ColorTileModeBlockBytes(mode);
    if (baseAlignment == 0u) baseAlignment = gcn ? std::min<std::size_t>(blockBytes, 256u) : blockBytes;
    const auto size = static_cast<std::uint64_t>(pitch) * paddedHeight * bytesPerElement;
    require(size <= std::numeric_limits<std::size_t>::max(), "AGC graphics: color surface size overflow");
    bytes = static_cast<std::size_t>(size);
}

std::size_t ColorTargetLayout::offset(std::uint32_t x, std::uint32_t y) const {
    require(!thick, "AGC graphics: a PS4 thick color target interleaves four slices per micro tile and is addressed through its 3D surface, not a 2D layout");
    if (ColorTileModeIsLinear(mode)) return (static_cast<std::size_t>(y) * pitch + x) * elementBytes;
    const auto block = static_cast<std::size_t>(y / blockHeight) * (pitch / blockWidth) + x / blockWidth;
    if (gcn) {
        std::uint32_t inBlock = 0;
        for (std::uint32_t bit = 0; bit < 16u; ++bit) inBlock |= parity((x & gcnEquation[bit] & 0xfffu) ^ ((y << 12u) & gcnEquation[bit] & 0xfff000u)) << bit;
        return block * blockBytes + (inBlock ^ pipeBankXor);
    }
    auto inBlock = xOffsets[x % blockWidth] ^ yOffsets[y % blockHeight];
    if (equation != nullptr) {
        const auto highX = (x & ~(blockWidth - 1u)) & 0xfffu;
        const auto highY = ((y & ~(blockHeight - 1u)) << 12u) & 0xfff000u;
        for (std::uint32_t bit = 0; bit < 16u; ++bit) {
            const auto coordinates = (highX & equation->bits[bit]) ^ (highY & equation->bits[bit]);
            inBlock ^= (parity(coordinates) << bit);
        }
    }
    return block * blockBytes + (inBlock ^ pipeBankXor);
}

std::size_t ColorTargetLayout::Offset(std::uint32_t x, std::uint32_t y) const {
    require(x < width && y < height, "AGC graphics: color surface coordinate out of range");
    return offset(x, y);
}

ColorAxisOffsets ColorTargetLayout::AxisOffsets() const {
    ColorAxisOffsets axes;
    axes.xBlock.resize(width);
    axes.yBlock.resize(height);
    axes.xSwizzle.assign(width, 0u);
    axes.ySwizzle.assign(height, 0u);
    if (ColorTileModeIsLinear(mode)) {
        for (std::uint32_t x = 0; x < width; ++x) axes.xBlock[x] = static_cast<std::size_t>(x) * elementBytes;
        for (std::uint32_t y = 0; y < height; ++y) axes.yBlock[y] = static_cast<std::size_t>(y) * pitch * elementBytes;
        return axes;
    }
    axes.pipeBankXor = pipeBankXor;
    for (std::uint32_t x = 0; x < width; ++x) {
        axes.xBlock[x] = static_cast<std::size_t>(x / blockWidth) * blockBytes;
        std::uint32_t swizzle = 0;
        if (gcn) {
            for (std::uint32_t bit = 0; bit < 16u; ++bit) swizzle |= parity(x & gcnEquation[bit] & 0xfffu) << bit;
        } else {
            swizzle = xOffsets[x % blockWidth];
            if (equation != nullptr) {
                const auto highX = (x & ~(blockWidth - 1u)) & 0xfffu;
                for (std::uint32_t bit = 0; bit < 16u; ++bit) swizzle ^= parity(highX & equation->bits[bit]) << bit;
            }
        }
        axes.xSwizzle[x] = swizzle;
    }
    for (std::uint32_t y = 0; y < height; ++y) {
        axes.yBlock[y] = static_cast<std::size_t>(y / blockHeight) * (pitch / blockWidth) * blockBytes;
        std::uint32_t swizzle = 0;
        if (gcn) {
            for (std::uint32_t bit = 0; bit < 16u; ++bit) swizzle |= parity((y << 12u) & gcnEquation[bit] & 0xfff000u) << bit;
        } else {
            swizzle = yOffsets[y % blockHeight];
            if (equation != nullptr) {
                const auto highY = ((y & ~(blockHeight - 1u)) << 12u) & 0xfff000u;
                for (std::uint32_t bit = 0; bit < 16u; ++bit) swizzle ^= parity(highY & equation->bits[bit]) << bit;
            }
        }
        axes.ySwizzle[y] = swizzle;
    }
    return axes;
}

void ColorTargetLayout::Detile(std::span<const std::byte> source, std::span<std::byte> destination) const {
    require(source.size() == Bytes() && destination.size() == LinearBytes(), "AGC graphics: color detile buffer size mismatch");
    for (std::uint32_t y = 0; y < height; ++y) {
        auto* row = destination.data() + static_cast<std::size_t>(y) * width * elementBytes;
        for (std::uint32_t x = 0; x < width; ++x) std::memcpy(row + static_cast<std::size_t>(x) * elementBytes, source.data() + offset(x, y), elementBytes);
    }
}

void ColorTargetLayout::Tile(std::span<const std::byte> source, std::span<std::byte> destination) const {
    require(source.size() == LinearBytes() && destination.size() == Bytes(), "AGC graphics: color tile buffer size mismatch");
    for (std::uint32_t y = 0; y < height; ++y) {
        const auto* row = source.data() + static_cast<std::size_t>(y) * width * elementBytes;
        for (std::uint32_t x = 0; x < width; ++x) std::memcpy(destination.data() + offset(x, y), row + static_cast<std::size_t>(x) * elementBytes, elementBytes);
    }
}

CmaskLayout::CmaskLayout(std::uint32_t width, std::uint32_t height) : width(width), height(height), blocksPerRow((width + 1023u) / 1024u), bytes(0) {
    require(width != 0 && height != 0 && width <= 16384 && height <= 16384, "AGC graphics: invalid CMASK surface extent");
    bytes = static_cast<std::size_t>(blocksPerRow) * ((height + 511u) / 512u) * Alignment;
}

std::size_t CmaskLayout::Nibble(std::uint32_t tileX, std::uint32_t tileY, std::uint32_t slice) const {
    require(tileX < TilesX() && tileY < TilesY(), "AGC graphics: CMASK tile out of range");
    static constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 13> equation{{
        {0x008u, 0x000u}, {0x000u, 0x010u}, {0x040u, 0x000u}, {0x000u, 0x040u}, {0x080u, 0x000u}, {0x000u, 0x080u}, {0x100u, 0x000u},
        {0x000u, 0x100u}, {0x200u, 0x000u}, {0x008u, 0x008u}, {0x010u, 0x010u}, {0x040u, 0x020u}, {0x020u, 0x040u},
    }};
    const auto x = tileX * 8u;
    const auto y = tileY * 8u;
    std::size_t offset = 0;
    for (std::size_t bit = 0; bit < equation.size(); ++bit) offset |= static_cast<std::size_t>(parity((x & equation[bit].first) ^ (y & equation[bit].second))) << bit;
    offset ^= static_cast<std::size_t>(((slice & 1u) << 12u) | ((slice & 2u) << 10u) | ((slice & 4u) << 8u) | ((slice & 8u) << 6u));
    const auto block = static_cast<std::size_t>(y / 512u) * blocksPerRow + x / 1024u;
    return block * Alignment * 2u + offset;
}

namespace {

constexpr std::uint32_t GcnCmaskPipes = 8u;
constexpr std::uint32_t GcnCmaskPipeInterleaveBits = 256u * 8u;
constexpr std::uint32_t GcnCmaskMacroTilesX = 64u;
constexpr std::uint32_t GcnCmaskMacroTilesY = 32u;
constexpr std::uint32_t GcnCmaskTilesPerPipe = 256u;
constexpr std::uint32_t GcnCmaskElementBits = 4u;

std::size_t gcnCmaskSliceBytes(std::uint32_t pitch, std::uint32_t height) {
    return static_cast<std::size_t>(pitch) * height * GcnCmaskElementBits / 8u / 64u;
}

std::uint32_t bitOf(std::uint32_t value, std::uint32_t bit) {
    return (value >> bit) & 1u;
}

}

GcnCmaskLayout::GcnCmaskLayout(std::uint32_t width, std::uint32_t height) : width(width), height(height), pitch(0), paddedHeight(0), bytes(0) {
    require(width != 0 && height != 0 && width <= 16384 && height <= 16384, "AGC graphics: invalid GCN CMASK surface extent");
    const auto macroWidth = GcnCmaskMacroTilesX * 8u;
    const auto macroHeight = GcnCmaskMacroTilesY * 8u;
    pitch = (width + macroWidth - 1u) / macroWidth * macroWidth;
    paddedHeight = (height + macroHeight - 1u) / macroHeight * macroHeight;
    while (gcnCmaskSliceBytes(pitch, paddedHeight) % (GcnCmaskPipeInterleaveBits / 8u * GcnCmaskPipes) != 0) paddedHeight += macroHeight;
    bytes = gcnCmaskSliceBytes(pitch, paddedHeight);
}

std::size_t GcnCmaskLayout::Nibble(std::uint32_t tileX, std::uint32_t tileY) const {
    require(tileX < TilesX() && tileY < TilesY(), "AGC graphics: GCN CMASK tile out of range");
    const auto macroNumber = static_cast<std::uint64_t>(tileX / GcnCmaskMacroTilesX) + static_cast<std::uint64_t>(tileY / GcnCmaskMacroTilesY) * (pitch / (GcnCmaskMacroTilesX * 8u));
    const auto microX = (tileX % GcnCmaskMacroTilesX) / 4u;
    const auto microY = (tileY % GcnCmaskMacroTilesY) / 4u;
    const auto element = (bitOf(tileX, 1u) ^ bitOf(tileY, 0u)) | (bitOf(tileX, 1u) << 1u);
    const auto microNumber = ((static_cast<std::uint64_t>(microX + microY * (GcnCmaskMacroTilesX / 4u)) << 1u) & ~std::uint64_t{3}) + element;
    const auto offset = microNumber * GcnCmaskElementBits + macroNumber * GcnCmaskTilesPerPipe * GcnCmaskElementBits;
    const auto pipe = (bitOf(tileX, 0u) ^ bitOf(tileY, 0u) ^ bitOf(tileX, 1u)) | ((bitOf(tileX, 1u) ^ bitOf(tileY, 1u)) << 1u) | ((bitOf(tileX, 2u) ^ bitOf(tileY, 2u)) << 2u);
    const auto bit = offset % GcnCmaskPipeInterleaveBits + pipe * GcnCmaskPipeInterleaveBits + offset / GcnCmaskPipeInterleaveBits * GcnCmaskPipeInterleaveBits * GcnCmaskPipes;
    return static_cast<std::size_t>(bit / GcnCmaskElementBits);
}

}
