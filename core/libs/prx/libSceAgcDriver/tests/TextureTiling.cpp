#include "GraphicsTests.hpp"
#include "AllocationCounter.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureSwizzleEquations.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace AgcDriver::Graphics;

template<typename TAction>
void reject(TAction action, std::string_view reason) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        Require(std::string_view(error.what()).find(reason) != std::string_view::npos, std::string("unexpected texture tiling test error: ") + error.what());
        return;
    }
    throw std::runtime_error(std::string("expected texture tiling rejection: ") + std::string(reason));
}

struct ElementAddress {
    std::uint32_t mip;
    std::uint32_t x;
    std::uint32_t y;
    std::uint32_t z;
    std::uint64_t address;
    std::uint32_t pipeBankXor = 0;
};

std::uint64_t equationOffset(const TextureSwizzleEquation& equation, std::uint32_t x, std::uint32_t y, std::uint32_t z) {
    std::uint64_t offset = 0;
    for (std::uint32_t bit = 0; bit < 16; ++bit) {
        const auto mask = equation.bits[bit];
        const auto selected = (x & (mask & 0xfffu)) ^ ((y << 12) & (mask & 0xfff000u)) ^ ((z << 24) & (mask & 0xff000000u));
        offset |= static_cast<std::uint64_t>(std::popcount(selected) & 1u) << bit;
    }
    return offset;
}

GuestTextureResource thickVolume(TextureTileMode tileMode, std::uint32_t format, std::uint32_t width, std::uint32_t height, std::uint32_t depth, std::uint32_t mipCount) {
    GuestTextureResource resource{};
    resource.width = width;
    resource.height = height;
    resource.depthOrLastArray = depth - 1u;
    resource.mipCount = mipCount;
    resource.tileMode = tileMode;
    resource.dimension = TextureDimension::k3D;
    resource.format = format;
    return resource;
}

void requireThickAddresses(const GuestTextureResource& resource, std::uint32_t bytesPerElement, std::uint32_t firstTailLevel, std::uint64_t guestBytes, std::span<const ElementAddress> expected, const std::string& what) {
    const auto geometry = DescribeSurface(resource);
    Require(geometry.thick && geometry.mips.size() == resource.mipCount && geometry.guestBytes == guestBytes, what + ": guest size differs from addrlib");
    for (std::uint32_t level = 0; level < resource.mipCount; ++level) Require(geometry.mips[level].tail == (level >= firstTailLevel), what + ": mip " + std::to_string(level) + " is on the wrong side of the mip tail");
    const auto blockBytes = resource.tileMode == TextureTileMode::kStandard4KB || resource.tileMode == TextureTileMode::kS4KBX ? 4096u : 65536u;
    const auto* equation = FindTextureSwizzleEquation(0x100u | (resource.tileMode == TextureTileMode::kStandard4KB ? 5u : resource.tileMode == TextureTileMode::kStandard64KB ? 9u : XorSwizzleMode(resource.tileMode)), bytesPerElement);
    Require(equation != nullptr, what + ": missing thick swizzle equation");
    const auto block = ThickBlockExtent(resource.tileMode, bytesPerElement);
    for (const auto& element : expected) {
        Require(geometry.HasLayer(element.mip, element.z), what + ": sample slice lies outside its level");
        const auto& mip = geometry.mips.at(element.mip);
        auto address = geometry.GuestLayerOffset(element.z) + mip.tiledOffset;
        if (mip.tail) {
            address += equationOffset(*equation, element.x + mip.tailX, element.y + mip.tailY, element.z);
        } else {
            address += (static_cast<std::uint64_t>(element.y / block[1]) * mip.blocksPerRow + element.x / block[0]) * blockBytes + equationOffset(*equation, element.x, element.y, element.z);
        }
        address ^= element.pipeBankXor;
        Require(address == element.address, what + ": mip " + std::to_string(element.mip) + " element (" + std::to_string(element.x) + ", " + std::to_string(element.y) + ", " + std::to_string(element.z) + ") detiles from " + std::to_string(address) + " instead of addrlib's " + std::to_string(element.address));
    }
}

void requireBlockVolumeLayout(TextureTileMode tileMode, std::uint32_t format, std::uint32_t blockFormat, std::uint32_t width, std::uint32_t height, std::uint32_t depth, std::uint32_t mipCount, const std::string& what) {
    const auto compressed = DescribeSurface(thickVolume(tileMode, format, width, height, depth, mipCount));
    const auto blocks = DescribeSurface(thickVolume(tileMode, blockFormat, (width + 3u) / 4u, (height + 3u) / 4u, depth, mipCount));
    Require(compressed.thick == blocks.thick && compressed.guestBytes == blocks.guestBytes && compressed.layerBytes == blocks.layerBytes && compressed.blockDepth == blocks.blockDepth, what + ": the volume is not tiled as a volume of its blocks");
    for (std::uint32_t level = 0; level < mipCount; ++level) {
        const auto& mip = compressed.mips[level];
        const auto& block = blocks.mips[level];
        Require(mip.blocksPerRow == block.blocksPerRow && mip.pitchBytes == block.pitchBytes && mip.tiledOffset == block.tiledOffset && mip.tiledSize == block.tiledSize && mip.tail == block.tail && mip.tailX == block.tailX && mip.tailY == block.tailY, what + ": mip " + std::to_string(level) + " is not tiled as the same mip of a volume of its blocks");
        Require(mip.width == std::max((std::max(width >> level, 1u) + 3u) / 4u, 1u) && mip.height == std::max((std::max(height >> level, 1u) + 3u) / 4u, 1u), what + ": mip " + std::to_string(level) + " is not sized in blocks");
        Require(mip.linearSize == static_cast<std::uint64_t>(mip.pitchBytes) * mip.height, what + ": mip " + std::to_string(level) + " linear region does not cover its block rows");
    }
}

void requireThinAddresses(TextureTileMode tileMode, std::uint32_t format, std::uint32_t width, std::uint32_t height, std::uint32_t mipCount, std::uint32_t slices, std::uint64_t guestBytes, std::uint64_t layerBytes, std::span<const ElementAddress> expected, const std::string& what) {
    GuestTextureResource resource{};
    resource.width = width;
    resource.height = height;
    resource.depthOrLastArray = slices - 1u;
    resource.mipCount = mipCount;
    resource.tileMode = tileMode;
    resource.dimension = slices > 1u ? TextureDimension::k2DArray : TextureDimension::k2D;
    resource.format = format;
    const auto geometry = DescribeSurface(resource);
    Require(geometry.guestBytes == guestBytes && geometry.layerBytes == layerBytes, what + ": surface or slice size differs from addrlib");
    const auto bytesPerElement = BytesPerElement(format);
    const auto* equation = FindTextureSwizzleEquation(EquationSwizzleMode(tileMode), bytesPerElement);
    Require(equation != nullptr, what + ": missing swizzle equation");
    const auto block = ThinBlockLayout(tileMode, bytesPerElement);
    for (const auto& element : expected) {
        const auto& mip = geometry.mips.at(element.mip);
        auto address = geometry.GuestLayerOffset(element.z) + mip.tiledOffset;
        if (mip.tail) {
            address += equationOffset(*equation, element.x + mip.tailX, element.y + mip.tailY, element.z);
        } else {
            address += (static_cast<std::uint64_t>(element.y / block[2]) * mip.blocksPerRow + element.x / block[1]) * block[0] + equationOffset(*equation, element.x, element.y, element.z);
        }
        Require(address == element.address, what + ": mip " + std::to_string(element.mip) + " element (" + std::to_string(element.x) + ", " + std::to_string(element.y) + ", " + std::to_string(element.z) + ") detiles from " + std::to_string(address) + " instead of addrlib's " + std::to_string(element.address));
    }
}

void requireSliceAddresses(const GuestTextureResource& resource, std::uint32_t bytesPerElement, std::uint64_t guestBytes, std::span<const ElementAddress> expected, const std::string& what) {
    const auto geometry = DescribeSurface(resource);
    Require(!geometry.thick && geometry.mips.size() == resource.mipCount && geometry.guestBytes == guestBytes, what + ": guest size differs from addrlib");
    const auto* equation = FindTextureSwizzleEquation(XorSwizzleMode(resource.tileMode), bytesPerElement);
    Require(equation != nullptr, what + ": missing swizzle equation");
    const auto block = ThinBlockLayout(resource.tileMode, bytesPerElement);
    for (const auto& element : expected) {
        Require(geometry.HasLayer(element.mip, element.z), what + ": sample slice lies outside its level");
        const auto& mip = geometry.mips.at(element.mip);
        auto address = geometry.GuestLayerOffset(element.z) + mip.tiledOffset;
        if (mip.tail) {
            address += equationOffset(*equation, element.x + mip.tailX, element.y + mip.tailY, element.z);
        } else {
            address += (static_cast<std::uint64_t>(element.y / block[2]) * mip.blocksPerRow + element.x / block[1]) * block[0] + equationOffset(*equation, element.x, element.y, element.z);
        }
        Require(address == element.address, what + ": mip " + std::to_string(element.mip) + " element (" + std::to_string(element.x) + ", " + std::to_string(element.y) + ", " + std::to_string(element.z) + ") detiles from " + std::to_string(address) + " instead of addrlib's " + std::to_string(element.address));
    }
}

std::uint64_t referenceGcnAddress(TextureTileMode mode, std::uint32_t bytes, std::uint32_t pitch, std::uint32_t height, std::uint32_t x, std::uint32_t y, std::uint32_t slice = 0u, std::uint32_t samples = 1u, std::uint32_t sample = 0u) {
    const auto bit = [](std::uint32_t value, std::uint32_t index) { return (value >> index) & 1u; };
    const std::uint32_t x0 = bit(x, 0), x1 = bit(x, 1), x2 = bit(x, 2), y0 = bit(y, 0), y1 = bit(y, 1), y2 = bit(y, 2);
    std::array<std::uint32_t, 6> pixel{x0, y0, x1, y1, x2, y2};
    if (mode == TextureTileMode::kGcnDisplay1D || mode == TextureTileMode::kGcnDisplay2D || mode == TextureTileMode::kGcnDisplayPrt || mode == TextureTileMode::kGcnDisplay2DPrt) {
        switch (bytes) {
            case 1u: pixel = {x0, x1, x2, y1, y0, y2}; break;
            case 2u: pixel = {x0, x1, x2, y0, y1, y2}; break;
            case 4u: pixel = {x0, x1, y0, x2, y1, y2}; break;
            case 8u: pixel = {x0, y0, x1, x2, y1, y2}; break;
            default: pixel = {x0, y0, x1, y1, x2, y2}; break;
        }
    }
    std::uint32_t pixelIndex = 0;
    for (std::uint32_t index = 0; index < 6u; ++index) pixelIndex |= pixel[index] << index;
    std::uint64_t microBytes = 64u * bytes * samples;
    const bool depthOrder = IsGcnDepthTiled(mode);
    std::uint64_t elementOffset = depthOrder ? (static_cast<std::uint64_t>(pixelIndex) * samples + sample) * bytes : static_cast<std::uint64_t>(pixelIndex) * bytes + static_cast<std::uint64_t>(sample) * (microBytes / samples);
    if (mode == TextureTileMode::kGcnThin1D || mode == TextureTileMode::kGcnDisplay1D) {
        return (static_cast<std::uint64_t>(y / 8u) * (pitch / 8u) + x / 8u) * microBytes + elementOffset;
    }
    std::uint32_t tileSplit = std::min(1024u, std::max(256u, 2u * 64u * bytes));
    if (mode >= TextureTileMode::kGcnDepth2D64 && mode <= TextureTileMode::kGcnDepth2D1K) tileSplit = 64u << (static_cast<std::uint32_t>(mode) - static_cast<std::uint32_t>(TextureTileMode::kGcnDepth2D64));
    if (mode == TextureTileMode::kGcnDepthPrt256) tileSplit = 256u;
    if (mode == TextureTileMode::kGcnDepthPrt1K) tileSplit = 1024u;
    const bool prt = IsGcnPrtTiled(mode);
    const auto macroMode = std::bit_width(std::min<std::uint64_t>(tileSplit, microBytes) / 64u) - 1u + (prt ? 8u : 0u);
    std::uint64_t splitSlice = 0;
    if (microBytes > tileSplit) {
        splitSlice = elementOffset / tileSplit;
        elementOffset %= tileSplit;
        microBytes = tileSplit;
    }
    constexpr std::uint32_t bankHeights[] = {4u, 2u, 1u, 1u, 1u, 0u, 0u, 0u, 8u, 4u, 2u, 1u, 1u}, bankCounts[] = {16u, 16u, 16u, 16u, 8u, 0u, 0u, 0u, 16u, 16u, 16u, 16u, 8u}, aspects[] = {4u, 2u, 2u, 2u, 1u, 0u, 0u, 0u, 4u, 4u, 2u, 2u, 1u};
    const std::uint32_t pipes = 8u, bankWidth = 1u, bankHeight = bankHeights[macroMode], banks = bankCounts[macroMode], aspect = aspects[macroMode];
    const std::uint32_t macroPitch = 8u * bankWidth * pipes * aspect;
    const std::uint32_t macroHeight = 8u * bankHeight * banks / aspect;
    const std::uint64_t macroBytes = microBytes * (macroPitch / 8u) * (macroHeight / 8u) / (pipes * banks);
    const std::uint64_t macroOffset = (static_cast<std::uint64_t>(y / macroHeight) * (pitch / macroPitch) + x / macroPitch) * macroBytes;
    const std::uint32_t tileIndex = ((y / 8u) % bankHeight) * bankWidth + ((x / 8u) / pipes) % bankWidth;
    const std::uint64_t sliceBytes = static_cast<std::uint64_t>(pitch / macroPitch) * (height / macroHeight) * macroBytes;
    const std::uint64_t total = splitSlice * sliceBytes + macroOffset + elementOffset + static_cast<std::uint64_t>(tileIndex) * microBytes;
    const bool prtNoRotation = mode == TextureTileMode::kGcnDisplayPrt || mode == TextureTileMode::kGcnThinPrt;
    const std::uint32_t px = prtNoRotation ? x % macroPitch : x, py = prtNoRotation ? y % macroHeight : y;
    const std::uint32_t tx = px / 8u, ty = py / 8u;
    const bool pipe8x16 = mode == TextureTileMode::kGcnDisplayPrt || mode == TextureTileMode::kGcnThinPrt;
    const std::uint32_t pipe = pipe8x16 ? (bit(tx, 1) ^ bit(ty, 0) ^ bit(tx, 2)) | ((bit(tx, 0) ^ bit(ty, 1)) << 1u) | ((bit(tx, 2) ^ bit(ty, 2)) << 2u)
                                        : (bit(tx, 0) ^ bit(ty, 0) ^ bit(tx, 1)) | ((bit(tx, 1) ^ bit(ty, 1)) << 1u) | ((bit(tx, 2) ^ bit(ty, 2)) << 2u);
    const std::uint32_t bx = px / 8u / (bankWidth * pipes), by = py / 8u / bankHeight;
    std::uint32_t bank = 0;
    if (banks == 16u) bank = (bit(bx, 0) ^ bit(by, 3)) | ((bit(bx, 1) ^ bit(by, 2) ^ bit(by, 3)) << 1u) | ((bit(bx, 2) ^ bit(by, 1)) << 2u) | ((bit(bx, 3) ^ bit(by, 0)) << 3u);
    else bank = (bit(bx, 0) ^ bit(by, 2)) | ((bit(bx, 1) ^ bit(by, 1) ^ bit(by, 2)) << 1u) | ((bit(bx, 2) ^ bit(by, 0)) << 2u);
    if (!prt) bank ^= (banks / 2u - 1u) * slice;
    if (!pipe8x16) bank ^= static_cast<std::uint32_t>((banks / 2u + 1u) * splitSlice);
    bank &= banks - 1u;
    const std::uint32_t bankBits = static_cast<std::uint32_t>(std::countr_zero(banks));
    return ((total >> 8u) << (8u + 3u + bankBits)) | (static_cast<std::uint64_t>(bank) << 11u) | (static_cast<std::uint64_t>(pipe) << 8u) | (total & 0xffu);
}

void gcnThickTilingTests() {
    for (std::uint32_t bytes = 1u; bytes <= 16u; bytes <<= 1u) {
        const auto geometry = GcnTiling(TextureTileMode::kGcnThick1D, bytes);
        const auto what = "PS4 thick tile mode at " + std::to_string(bytes) + " bytes";
        Require(geometry.blockBytes == 256u * bytes && geometry.blockWidth == 8u && geometry.blockHeight == 8u, what + ": a micro tile holds 8x8x4 elements");
        std::vector<std::uint8_t> seen(256u, 0u);
        const auto address = [&](std::uint32_t x, std::uint32_t y, std::uint32_t z) {
            std::uint32_t offset = 0;
            for (std::uint32_t bit = 0; bit < 16u; ++bit) offset |= static_cast<std::uint32_t>(std::popcount((x & geometry.equation[bit] & 0xfffu) ^ ((y << 12u) & geometry.equation[bit] & 0xfff000u) ^ ((z << 24u) & geometry.equation[bit] & 0xff000000u)) & 1) << bit;
            return offset;
        };
        for (std::uint32_t z = 0; z < 4u; ++z) {
            for (std::uint32_t y = 0; y < 8u; ++y) {
                for (std::uint32_t x = 0; x < 8u; ++x) {
                    const auto offset = address(x, y, z);
                    if (offset % bytes != 0 || offset / bytes >= 256u || seen[offset / bytes]++ != 0) Require(false, what + ": two elements share an address or one leaves the micro tile");
                }
            }
        }
        const std::uint32_t zBit = bytes <= 2u ? 4u : bytes == 4u ? 3u : 2u;
        Require(address(1u, 0u, 0u) == bytes && address(0u, 1u, 0u) == 2u * bytes && address(0u, 0u, 1u) == (bytes << zBit) && address(4u, 4u, 0u) == 0xc0u * bytes, what + ": element order differs from addrlib's thick micro tile");
    }
    GuestTextureResource padded{};
    padded.width = 16u;
    padded.height = 20u;
    padded.depthOrLastArray = 5u;
    padded.mipCount = 2u;
    padded.lastLevel = 1u;
    padded.tileMode = TextureTileMode::kGcnThick1D;
    padded.dimension = TextureDimension::k3D;
    padded.format = 20u;
    padded.gcnPitch = 16u;
    padded.gcnPow2Pad = true;
    const auto paddedGeometry = DescribeSurface(padded);
    Require(paddedGeometry.mips[1].tiledOffset == 16384u && paddedGeometry.mips[1].tiledSize == 2048u && paddedGeometry.guestBytes == 18432u, "a POW2_PAD PS4 thick volume chain does not pad the rows and slices of level 0");
    GuestTextureResource volume{};
    volume.width = 16u;
    volume.height = 8u;
    volume.depthOrLastArray = 7u;
    volume.mipCount = 2u;
    volume.lastLevel = 1u;
    volume.tileMode = TextureTileMode::kGcnThick1D;
    volume.dimension = TextureDimension::k3D;
    volume.format = 20u;
    volume.gcnPitch = 16u;
    const auto geometry = DescribeSurface(volume);
    Require(geometry.thick && geometry.levelMajor && geometry.blockDepth == 4u && geometry.imageDepth == 8u && geometry.guestBytes == 5120u, "PS4 thick volume size changed");
    Require(geometry.mips[0].tiledSize == 2048u && geometry.mips[1].tiledOffset == 4096u && geometry.mips[1].tiledSize == 1024u && geometry.mips[0].blocksPerRow == 2u, "PS4 thick volume levels are not slabs of four slices");
    Require(geometry.GuestOffset(5u, geometry.mips[0]) == 2048u && geometry.GuestOffset(3u, geometry.mips[1]) == 4096u, "PS4 thick volume slab offset is misplaced");
    Require(geometry.mips[0].linearSize == 512u && geometry.mips[1].linearOffset == 512u && geometry.sliceLinearBytes == 640u, "PS4 thick volume linear staging is not per slice");
    GuestTextureResource deep = volume;
    deep.width = 32u;
    deep.height = 32u;
    deep.depthOrLastArray = 31u;
    deep.mipCount = 4u;
    deep.lastLevel = 3u;
    deep.gcnPitch = 32u;
    const auto deepGeometry = DescribeSurface(deep);
    Require(deepGeometry.levelMajor && deepGeometry.mips.size() == 4u, "PS4 thick volume with four levels is not level-major");
    std::vector<std::pair<std::uint64_t, std::uint64_t>> slabs;
    for (std::uint32_t level = 0; level < 4u; ++level) {
        const auto& mip = deepGeometry.mips[level];
        for (std::uint32_t z = 0; z < std::max(32u >> level, 1u); ++z) {
            const auto begin = deepGeometry.GuestOffset(z, mip);
            Require(begin == deepGeometry.GuestOffset(z & ~3u, mip), "PS4 thick volume slices of one slab are not at one offset");
            Require(begin + mip.tiledSize <= deepGeometry.guestBytes, "PS4 thick volume slab lies past the surface");
            if (z % 4u == 0) slabs.emplace_back(begin, begin + mip.tiledSize);
        }
    }
    std::sort(slabs.begin(), slabs.end());
    for (std::size_t i = 1; i < slabs.size(); ++i) Require(slabs[i].first >= slabs[i - 1].second, "PS4 thick volume slabs overlap");
    Require(slabs.size() == 8u + 4u + 2u + 1u && slabs.back().second == deepGeometry.guestBytes, "PS4 thick volume slab count or size changed");
    Require(deepGeometry.GuestOffset(4u, deepGeometry.mips[1]) == deepGeometry.mips[1].tiledOffset + deepGeometry.mips[1].tiledSize, "PS4 thick volume level 1 slab stride is not its own slab size");
    deep.mipCount = 6u;
    deep.lastLevel = 5u;
    const auto full = DescribeSurface(deep);
    Require(full.guestBytes == 151296u && full.mips[4].tiledOffset == 150528u && full.mips[5].tiledOffset == 151040u, "PS4 full volume mip chain differs from addrlib");
    Require(full.mips[4].tiledSize == 256u && full.GuestOffset(1u, full.mips[4]) == 150784u, "PS4 two-slice mip must use separate thin slices");
    Require(MipTileMode(deep.tileMode, full.mips[4]) == TextureTileMode::kGcnThin1D && MipTileMode(deep.tileMode, full.mips[3]) == deep.tileMode, "PS4 mip tile mode must degrade only below four slices");
    for (const auto format : {1u, 12u}) {
        deep.format = format;
        const auto narrow = DescribeSurface(deep);
        Require(narrow.mips[5].tiledSize == 256u && narrow.mips[5].pitchBytes == 32u, "PS4 thin volume mip needs SI slice alignment at small element sizes");
    }
}

void gcnThickMacroTilingTests() {
    const auto bit = [](std::uint32_t value, std::uint32_t index) { return (value >> index) & 1u; };
    for (const std::uint32_t bytes : {1u, 2u, 4u}) {
        const auto geometry = GcnTiling(TextureTileMode::kGcnThick2D, bytes);
        const auto what = "PS4 2D thick tile mode at " + std::to_string(bytes) + " bytes";
        const std::uint32_t microBytes = 256u * bytes;
        const std::uint32_t macroMode = static_cast<std::uint32_t>(std::bit_width(microBytes / 64u)) - 1u;
        constexpr std::uint32_t bankHeights[] = {4u, 2u, 1u, 1u, 1u}, bankCounts[] = {16u, 16u, 16u, 16u, 8u}, aspects[] = {4u, 2u, 2u, 2u, 1u};
        const std::uint32_t pipes = 8u, bankHeight = bankHeights[macroMode], banks = bankCounts[macroMode], aspect = aspects[macroMode];
        const std::uint32_t macroPitch = 8u * pipes * aspect, macroHeight = 8u * bankHeight * banks / aspect;
        const std::uint32_t bankBits = static_cast<std::uint32_t>(std::countr_zero(banks));
        const std::uint32_t macroBytes = microBytes * (macroPitch / 8u) * (macroHeight / 8u) / (pipes * banks);
        Require(geometry.blockWidth == macroPitch && geometry.blockHeight == macroHeight && geometry.blockBytes == macroBytes * pipes * banks && geometry.splitSlices == 1u && geometry.layerThickness == 4u, what + ": macro tile extent differs from addrlib");
        const std::uint32_t pitch = 3u * macroPitch, height = 2u * macroHeight, depth = 12u;
        const std::uint64_t slabBytes = static_cast<std::uint64_t>(pitch) * height * 4u * bytes;
        std::vector<std::uint8_t> seen(slabBytes * (depth / 4u) / bytes, 0u);
        for (std::uint32_t z = 0; z < depth; ++z) {
            for (std::uint32_t y = 0; y < height; ++y) {
                for (std::uint32_t x = 0; x < pitch; ++x) {
                    const std::uint32_t x0 = bit(x, 0), x1 = bit(x, 1), x2 = bit(x, 2), y0 = bit(y, 0), y1 = bit(y, 1), y2 = bit(y, 2), z0 = bit(z, 0), z1 = bit(z, 1);
                    const std::array<std::uint32_t, 8> pixel = bytes <= 2u ? std::array<std::uint32_t, 8>{x0, y0, x1, y1, z0, z1, x2, y2} : std::array<std::uint32_t, 8>{x0, y0, x1, z0, y1, z1, x2, y2};
                    std::uint32_t pixelIndex = 0;
                    for (std::uint32_t index = 0; index < 8u; ++index) pixelIndex |= pixel[index] << index;
                    const std::uint64_t macroOffset = (static_cast<std::uint64_t>(z / 4u) * (pitch / macroPitch) * (height / macroHeight) + static_cast<std::uint64_t>(y / macroHeight) * (pitch / macroPitch) + x / macroPitch) * macroBytes;
                    const std::uint64_t total = macroOffset + static_cast<std::uint64_t>((y / 8u) % bankHeight) * microBytes + static_cast<std::uint64_t>(pixelIndex) * bytes;
                    const std::uint32_t tx = x / 8u, ty = y / 8u;
                    const std::uint32_t pipe = (bit(tx, 0) ^ bit(ty, 0) ^ bit(tx, 1)) | ((bit(tx, 1) ^ bit(ty, 1)) << 1u) | ((bit(tx, 2) ^ bit(ty, 2)) << 2u);
                    const std::uint32_t bx = tx / pipes, by = ty / bankHeight;
                    std::uint32_t bank = banks == 16u ? (bit(bx, 0) ^ bit(by, 3)) | ((bit(bx, 1) ^ bit(by, 2) ^ bit(by, 3)) << 1u) | ((bit(bx, 2) ^ bit(by, 1)) << 2u) | ((bit(bx, 3) ^ bit(by, 0)) << 3u)
                                                     : (bit(bx, 0) ^ bit(by, 2)) | ((bit(bx, 1) ^ bit(by, 1) ^ bit(by, 2)) << 1u) | ((bit(bx, 2) ^ bit(by, 0)) << 2u);
                    bank = (bank ^ ((banks / 2u - 1u) * (z / 4u))) & (banks - 1u);
                    const std::uint64_t expected = ((total >> 8u) << (11u + bankBits)) | (static_cast<std::uint64_t>(bank) << 11u) | (static_cast<std::uint64_t>(pipe) << 8u) | (total & 0xffu);
                    std::uint32_t offset = 0;
                    for (std::uint32_t index = 0; index < 16u; ++index) offset |= static_cast<std::uint32_t>(std::popcount((x & geometry.equation[index] & 0xfffu) ^ ((y << 12u) & geometry.equation[index] & 0xfff000u) ^ ((z << 24u) & geometry.equation[index] & 0xff000000u)) & 1) << index;
                    const std::uint64_t address = static_cast<std::uint64_t>(z / 4u) * slabBytes + (static_cast<std::uint64_t>(y / macroHeight) * (pitch / macroPitch) + x / macroPitch) * geometry.blockBytes + (offset ^ GcnLayerBankXor(geometry, z));
                    if (address != expected) Require(false, what + ": element (" + std::to_string(x) + ", " + std::to_string(y) + ", " + std::to_string(z) + ") is at " + std::to_string(address) + " instead of addrlib's " + std::to_string(expected));
                    if (address % bytes != 0 || address / bytes >= seen.size() || seen[address / bytes]++ != 0) Require(false, what + ": two elements share an address or one leaves the surface");
                }
            }
        }
    }
    for (const std::uint32_t bytes : {8u, 16u}) {
        bool refused = false;
        try {
            static_cast<void>(GcnTiling(TextureTileMode::kGcnThick2D, bytes));
        } catch (const std::exception&) {
            refused = true;
        }
        Require(refused, "PS4 2D thick tile mode must refuse elements that split a micro tile");
    }
    GuestTextureResource volume{};
    volume.width = 160u;
    volume.height = 90u;
    volume.depthOrLastArray = 127u;
    volume.mipCount = 1u;
    volume.tileMode = TextureTileMode::kGcnThick2D;
    volume.dimension = TextureDimension::k3D;
    volume.format = 20u;
    volume.gcnPitch = 192u;
    const auto geometry = DescribeSurface(volume);
    Require(geometry.thick && !geometry.levelMajor && geometry.blockDepth == 4u && geometry.imageDepth == 128u, "PS4 2D thick volume is not a thick volume of four-slice slabs");
    Require(geometry.mips[0].blocksPerRow == 3u && geometry.mips[0].tiledSize == 192u * 128u * 4u * 4u && geometry.guestBytes == geometry.mips[0].tiledSize * 32u, "PS4 2D thick volume is not padded to whole macro tiles");
    Require(geometry.GuestOffset(7u, geometry.mips[0]) == geometry.mips[0].tiledSize && MipTileMode(volume.tileMode, geometry.mips[0]) == volume.tileMode, "PS4 2D thick volume slab offset is misplaced");
    volume.mipCount = 2u;
    volume.lastLevel = 1u;
    bool refused = false;
    try {
        static_cast<void>(DescribeSurface(volume));
    } catch (const std::exception&) {
        refused = true;
    }
    Require(refused, "PS4 2D thick volume with a mip chain must be refused");
}

void gcnTilingTests() {
    using enum TextureTileMode;
    for (const auto mode : {kGcnThin1D, kGcnDisplay1D, kGcnDisplay2D, kGcnThin2D, kGcnDepth2D64, kGcnDepth2D128, kGcnDepth2D256, kGcnDepth2D512, kGcnDepth2D1K, kGcnDepthPrt256, kGcnDepthPrt1K, kGcnDisplayPrt, kGcnDisplay2DPrt, kGcnThinPrt, kGcnThin2DPrt}) {
        for (std::uint32_t bytes = 1u; bytes <= 16u; bytes <<= 1u) {
            const auto geometry = GcnTiling(mode, bytes);
            const auto what = "PS4 tile mode " + std::to_string(static_cast<int>(mode)) + " at " + std::to_string(bytes) + " bytes";
            Require(geometry.blockBytes * geometry.splitSlices == geometry.blockWidth * geometry.blockHeight * bytes, what + ": a block holds its elements exactly");
            const auto splitStride = 16u * geometry.blockBytes;
            const auto pitch = geometry.blockWidth * 4u;
            const auto height = geometry.blockHeight * 4u;
            std::vector<std::uint8_t> seen(static_cast<std::size_t>(pitch) * height, 0u);
            for (std::uint32_t y = 0; y < height; ++y) {
                for (std::uint32_t x = 0; x < pitch; ++x) {
                    std::uint32_t inBlock = 0;
                    for (std::uint32_t bit = 0; bit < 16u; ++bit) inBlock |= static_cast<std::uint32_t>(std::popcount((x & geometry.equation[bit] & 0xfffu) ^ ((y << 12u) & geometry.equation[bit] & 0xfff000u)) & 1) << bit;
                    const auto block = static_cast<std::uint64_t>(y / geometry.blockHeight) * (pitch / geometry.blockWidth) + x / geometry.blockWidth;
                    std::uint32_t split = 0;
                    for (std::uint32_t bit = 0; bit < 4u; ++bit) split |= static_cast<std::uint32_t>(std::popcount((x & geometry.splitMasks[bit] & 0xfffu) ^ ((y << 12u) & geometry.splitMasks[bit] & 0xfff000u)) & 1) << bit;
                    const auto address = block * geometry.blockBytes + inBlock + static_cast<std::uint64_t>(split) * splitStride;
                    if (address != referenceGcnAddress(mode, bytes, pitch, height, x, y)) Require(false, what + ": element " + std::to_string(x) + "," + std::to_string(y) + " is at " + std::to_string(address) + ", addrlib places it at " + std::to_string(referenceGcnAddress(mode, bytes, pitch, height, x, y)));
                    if (address % bytes != 0 || address / bytes >= seen.size() || seen[address / bytes]++ != 0) Require(false, what + ": two elements share an address or one leaves the surface");
                }
            }
        }
    }
    for (const auto mode : {kGcnDisplay2D, kGcnThin2D, kGcnDepth2D64, kGcnDepth2D256, kGcnDepth2D1K, kGcnDepthPrt256, kGcnDisplayPrt, kGcnThin2DPrt}) {
        for (std::uint32_t bytes = 1u; bytes <= 16u; bytes <<= 1u) {
            const auto geometry = GcnTiling(mode, bytes);
            constexpr std::array<std::uint32_t, 5> formats{1u, 7u, 20u, 62u, 75u};
            for (const auto mipCount : {1u, 2u}) {
                GuestTextureResource array{};
                array.width = geometry.blockWidth * 4u;
                array.height = geometry.blockHeight * 4u;
                array.depthOrLastArray = 5u;
                array.mipCount = mipCount;
                array.lastLevel = mipCount - 1u;
                array.tileMode = mode;
                array.dimension = TextureDimension::k2DArray;
                array.format = formats[std::countr_zero(bytes)];
                array.gcnPitch = array.width;
                const auto surface = DescribeSurface(array);
                const auto what = "PS4 tile mode " + std::to_string(static_cast<int>(mode)) + " at " + std::to_string(bytes) + " bytes with " + std::to_string(mipCount) + " mips";
                for (std::uint32_t level = 0; level < mipCount; ++level) {
                    const auto& mip = surface.mips[level];
                    Require(!mip.gcnMicroTiled, what + ": level " + std::to_string(level) + " is micro-tiled");
                    const auto width = mip.blocksPerRow * geometry.blockWidth;
                    const auto height = ((array.height >> level) + geometry.blockHeight - 1u) / geometry.blockHeight * geometry.blockHeight;
                    for (std::uint32_t layer = 0; layer < surface.layers; ++layer) {
                        for (std::uint32_t y = 0; y < height; ++y) {
                            for (std::uint32_t x = 0; x < width; ++x) {
                                if (layer != 0 && (x + layer) % 8u != y % 8u) continue;
                                std::uint32_t inBlock = 0, split = 0;
                                for (std::uint32_t bit = 0; bit < 16u; ++bit) inBlock |= static_cast<std::uint32_t>(std::popcount((x & geometry.equation[bit] & 0xfffu) ^ ((y << 12u) & geometry.equation[bit] & 0xfff000u)) & 1) << bit;
                                for (std::uint32_t bit = 0; bit < 4u; ++bit) split |= static_cast<std::uint32_t>(std::popcount((x & geometry.splitMasks[bit] & 0xfffu) ^ ((y << 12u) & geometry.splitMasks[bit] & 0xfff000u)) & 1) << bit;
                                const auto block = static_cast<std::uint64_t>(y / geometry.blockHeight) * mip.blocksPerRow + x / geometry.blockWidth;
                                const auto address = surface.GuestOffset(layer, mip) + block * geometry.blockBytes + (inBlock ^ GcnLayerBankXor(geometry, layer)) + static_cast<std::uint64_t>(split) * mip.gcnSplitStride;
                                const auto expected = surface.GuestOffset(layer, mip) + referenceGcnAddress(mode, bytes, width, height, x, y, layer);
                                if (address != expected) Require(false, what + ": element " + std::to_string(x) + "," + std::to_string(y) + " of level " + std::to_string(level) + ", array layer " + std::to_string(layer) + " is at " + std::to_string(address) + ", addrlib places it at " + std::to_string(expected));
                            }
                        }
                    }
                }
            }
        }
    }
    constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 5> display2DPrt{{{256u, 256u}, {256u, 128u}, {128u, 128u}, {128u, 64u}, {64u, 64u}}};
    for (std::uint32_t log2 = 0; log2 < 5u; ++log2) {
        const auto geometry = GcnTiling(TextureTileMode::kGcnDisplay2DPrt, 1u << log2);
        Require(geometry.blockWidth == display2DPrt[log2].first && geometry.blockHeight == display2DPrt[log2].second, "PS4 Display2DThinPrt macro tile extent changed");
    }
    {
        Require(ComputeGcnMipLayout(TextureTileMode::kLinear, 20u, 100u, 3u, 100u, false, 1u, true)[0].pitchBytes == 400u, "PS4 linear general pitch changed");
        reject([] { ComputeGcnMipLayout(TextureTileMode::kLinear, 20u, 100u, 3u, 100u, false, 1u); }, "is not padded the way its tile mode pads a row");
    }
    constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 5> display2D{{{256u, 128u}, {128u, 128u}, {128u, 64u}, {128u, 64u}, {64u, 64u}}};
    for (std::uint32_t log2 = 0; log2 < 5u; ++log2) {
        const auto geometry = GcnTiling(TextureTileMode::kGcnDisplay2D, 1u << log2);
        Require(geometry.blockWidth == display2D[log2].first && geometry.blockHeight == display2D[log2].second, "PS4 Display2DThin macro tile extent changed");
    }
    {
        GuestTextureResource array{};
        array.baseAddress = 0x10000;
        array.width = 16u;
        array.height = 16u;
        array.depthOrLastArray = 2u;
        array.mipCount = 3u;
        array.lastLevel = 2u;
        array.tileMode = TextureTileMode::kGcnThin1D;
        array.dimension = TextureDimension::k2DArray;
        array.format = 20u;
        array.gcnPitch = 16u;
        const auto geometry = DescribeSurface(array);
        Require(geometry.levelMajor && geometry.layers == 3u && geometry.guestBytes == 4608u, "PS4 layered mip chain size changed");
        Require(geometry.mips[1].tiledOffset == 3072u && geometry.mips[2].tiledOffset == 3840u && geometry.mips[1].tiledSize == 256u, "PS4 levels do not follow every slice of the level before");
        Require(geometry.GuestOffset(2u, geometry.mips[1]) == 3584u && geometry.GuestOffset(1u, geometry.mips[0]) == 1024u, "PS4 slice of a level is misplaced");
        Require(geometry.mips[1].linearOffset == 1024u && geometry.mips[2].linearOffset == 1280u, "PS4 linear staging is not per slice");
        array.gcnPow2Pad = true;
        const auto padded = DescribeSurface(array);
        Require(padded.mips[1].tiledOffset == 4096u && padded.mips[2].tiledOffset == 5120u && padded.guestBytes == 6144u, "a POW2_PAD PS4 array of three slices does not keep four in every level");
        Require(padded.layers == 3u && padded.imageLayers == 3u && padded.GuestOffset(2u, padded.mips[1]) == 4608u, "the padding slices of a POW2_PAD PS4 array became layers");
        auto cube = array;
        cube.dimension = TextureDimension::kCube;
        cube.depthOrLastArray = 5u;
        const auto faces = DescribeSurface(cube);
        Require(faces.mips[1].tiledOffset == 8192u && faces.mips[2].tiledOffset == 10240u && faces.guestBytes == 12288u, "a POW2_PAD PS4 cube does not keep eight faces in every level");
        Require(faces.imageLayers == 6u && faces.GuestOffset(5u, faces.mips[1]) == 9472u, "the last face of a POW2_PAD PS4 cube level is misplaced");
        cube.mipCount = 1u;
        cube.lastLevel = 0u;
        Require(DescribeSurface(cube).guestBytes == 6144u, "a single-level POW2_PAD PS4 cube is padded to eight faces");
        array.gcnPow2Pad = false;
        array.mipCount = 1u;
        array.lastLevel = 0u;
        Require(!DescribeSurface(array).levelMajor, "a single-level PS4 array is slice-major");
        auto volume = array;
        volume.dimension = TextureDimension::k3D;
        volume.depthOrLastArray = 3u;
        volume.mipCount = 3u;
        volume.lastLevel = 2u;
        const auto volumeGeometry = DescribeSurface(volume);
        Require(volumeGeometry.levelMajor && volumeGeometry.layers == 4u && volumeGeometry.imageDepth == 4u && volumeGeometry.imageLayers == 1u, "a PS4 volume is not one image of four slices");
        Require(volumeGeometry.mips[1].tiledOffset == 4096u && volumeGeometry.mips[2].tiledOffset == 4608u && volumeGeometry.guestBytes == 4864u, "PS4 volume levels do not halve their slices");
        Require(volumeGeometry.GuestOffset(1u, volumeGeometry.mips[1]) == 4352u, "PS4 slice of a volume level is misplaced");
        Require(volumeGeometry.HasLayer(1u, 1u) && !volumeGeometry.HasLayer(1u, 2u) && volumeGeometry.HasLayer(2u, 0u) && !volumeGeometry.HasLayer(2u, 1u), "PS4 volume levels keep slices they do not have");
        volume.mipCount = 1u;
        volume.lastLevel = 0u;
        const auto singleLevel = DescribeSurface(volume);
        Require(!singleLevel.levelMajor && singleLevel.guestBytes == 4096u && singleLevel.layerBytes == 1024u && singleLevel.imageDepth == 4u, "a single-level PS4 volume is not four slices of one level");
        volume.depthOrLastArray = 5u;
        volume.mipCount = 2u;
        volume.lastLevel = 1u;
        Require(DescribeSurface(volume).guestBytes == 1024u * 6u + 256u * 3u, "a PS4 volume level does not keep half the slices of the level before");
        volume.gcnPow2Pad = true;
        Require(DescribeSurface(volume).guestBytes == 1024u * 8u + 256u * 4u, "a pow2-padded PS4 volume level does not round its slices up to a power of two");
    }
    {
        const auto mips = ComputeGcnMipLayout(TextureTileMode::kGcnDepth2D64, 20u, 2048u, 1152u, 2048u, false, 1u);
        Require(mips[0].tiledSize == 2048u * 1152u * 4u && mips[0].gcnSplitStride == 2048u * 1152u, "PS4 tile-split depth layout changed");
        Require(GcnTiling(TextureTileMode::kGcnDepth2D64, 4u).splitSlices == 4u && GcnTiling(TextureTileMode::kGcnDepth2D256, 4u).splitSlices == 1u, "PS4 depth split slice count changed");
    }
    {
        const auto mips = ComputeGcnMipLayout(TextureTileMode::kGcnThin1D, 14u, 212u, 35u, 224u, false, 1u);
        Require(mips[0].tiledSize == 224u * 40u * 2u && mips[0].blocksPerRow == 28u && mips[0].pitchBytes == 448u && !mips[0].gcnMicroTiled, "PS4 1D thin texture layout changed");
        reject([] { ComputeGcnMipLayout(TextureTileMode::kGcnThin1D, 14u, 212u, 35u, 216u, false, 1u); }, "is not padded the way its tile mode pads a row");
    }
    {
        const auto mips = ComputeGcnMipLayout(TextureTileMode::kGcnThin1D, 20u, 68u, 68u, 128u, true, 7u);
        Require(mips[0].tiledSize == 128u * 128u * 4u && mips[1].tiledOffset == 0x10000u && mips[2].tiledOffset == 0x14000u, "a POW2_PAD PS4 mip chain pads the rows of level 0");
        Require(ComputeGcnMipLayout(TextureTileMode::kGcnThin1D, 20u, 68u, 68u, 128u, true, 1u)[0].tiledSize == 128u * 72u * 4u, "a single POW2_PAD PS4 level keeps its micro-tile rows");
    }
    {
        const auto mips = ComputeGcnMipLayout(TextureTileMode::kGcnDisplay2D, 56u, 256u, 256u, 256u, false, 4u);
        Require(!mips[0].gcnMicroTiled && !mips[1].gcnMicroTiled && mips[2].gcnMicroTiled && mips[3].gcnMicroTiled, "PS4 2D tiled mips switch to 1D tiling below one macro tile");
        Require(mips[0].tiledOffset == 0u && mips[1].tiledOffset == 256u * 256u * 4u && mips[1].blocksPerRow == 1u, "PS4 mips follow level 0 in order");
        Require(mips[2].tiledOffset == mips[1].tiledOffset + 128u * 128u * 4u && mips[2].blocksPerRow == 8u, "PS4 1D tiled mip after the 2D levels");
        Require(MipTileMode(TextureTileMode::kGcnDisplay2D, mips[2]) == TextureTileMode::kGcnDisplay1D, "a 1D tiled level of a 2D surface uses the 1D display mode");
    }
    {
        Require(ColorTargetLayout(100u, 4u, ColorTileMode::GcnLinear, 4u).Bytes() == 112u * 4u * 4u, "a PS4 linear-aligned 32-bit target row is not padded to 16 elements");
        Require(ColorTargetLayout(100u, 4u, ColorTileMode::GcnLinear, 1u).Bytes() == 128u * 4u, "a PS4 linear-aligned 8-bit target row is not padded to 64 elements");
        Require(ColorTargetLayout(100u, 4u, ColorTileMode::GcnLinear, 16u).Bytes() == 104u * 4u * 16u, "a PS4 linear-aligned 128-bit target row is not padded to 8 elements");
        Require(ColorTargetLayout(100u, 4u, ColorTileMode::Linear, 4u).Bytes() == 128u * 4u * 4u, "a PS5 linear target row is not padded to 256 bytes");
    }
    for (const auto mode : {ColorTileMode::GcnDisplay2D, ColorTileMode::GcnThin2D}) {
        for (std::uint32_t bytes = 1u; bytes <= 16u; bytes <<= 1u) {
            const auto geometry = GcnTiling(ColorTextureTileMode(mode), bytes);
            const auto width = geometry.blockWidth * 2u;
            const auto height = geometry.blockHeight;
            Require(ColorTargetLayout(width, height, mode, bytes).Alignment() == (bytes == 16u ? 16384u : 32768u), "a PS4 2D-tiled color base is not aligned to one pass over the pipes and banks");
            for (std::uint32_t slice = 0; slice < 6u; ++slice) {
                const ColorTargetLayout layout(width, height, mode, bytes, GcnLayerBankXor(geometry, slice));
                for (std::uint32_t y = 0; y < height; ++y) {
                    for (std::uint32_t x = 0; x < width; ++x) {
                        const auto expected = referenceGcnAddress(ColorTextureTileMode(mode), bytes, width, height, x, y, slice);
                        if (layout.Offset(x, y) != expected) Require(false, "PS4 color tile mode " + std::to_string(static_cast<int>(mode)) + " at " + std::to_string(bytes) + " bytes places element " + std::to_string(x) + "," + std::to_string(y) + " of array slice " + std::to_string(slice) + " at " + std::to_string(layout.Offset(x, y)) + ", addrlib places it at " + std::to_string(expected));
                    }
                }
            }
        }
    }
    reject([] { ColorTargetLayout(64u, 64u, ColorTileMode::GcnThin1D, 4u, 1u << 11u); }, "pipe and bank bits of a 2D-tiled mode");
    reject([] { ColorTargetLayout(128u, 64u, ColorTileMode::GcnThin2D, 4u, 1u << 7u); }, "pipe and bank bits of a 2D-tiled mode");
    reject([] { ColorTargetLayout(64u, 4u, ColorTileMode::GcnLinear, 4u, 1u << 11u); }, "whole 256-byte units of XOR swizzle blocks");
}

bool sameMip(const TileMipLayout& a, const TileMipLayout& b) {
    return a.tiledOffset == b.tiledOffset && a.tiledSize == b.tiledSize && a.linearOffset == b.linearOffset && a.linearSize == b.linearSize && a.width == b.width && a.height == b.height && a.blocksPerRow == b.blocksPerRow && a.pitchBytes == b.pitchBytes && a.tail == b.tail && a.tailX == b.tailX && a.tailY == b.tailY && a.gcnMicroTiled == b.gcnMicroTiled && a.gcnSplitStride == b.gcnSplitStride;
}

template<typename TAction>
std::string failure(TAction action) {
    try {
        action();
    } catch (const std::exception& error) {
        return std::string("rejected: ") + error.what();
    }
    return {};
}

TileMipLayout sentinelMip() {
    TileMipLayout mip{};
    mip.tiledOffset = 0x5a5a5a5a5a5a5a5aull;
    mip.tiledSize = 0xa5a5a5a5a5a5a5a5ull;
    mip.width = 0xdeadbeefu;
    mip.gcnSplitStride = 0x1234u;
    return mip;
}

struct SizeOnlyCounts {
    std::size_t layouts = 0;
    std::size_t layoutRejections = 0;
    std::size_t sizeOnly = 0;
    std::size_t described = 0;
    std::size_t rejected = 0;
    std::size_t switched = 0;
};

void compareMipLayoutInto(TextureTileMode mode, std::uint32_t format, std::uint32_t width, std::uint32_t height, std::uint32_t mipCount, std::uint32_t linearPitch, SizeOnlyCounts& counts) {
    std::vector<TileMipLayout> full;
    const auto fullError = failure([&] { full = ComputeMipLayout(mode, format, width, height, mipCount, linearPitch); });
    MipLayoutStorage storage;
    storage.fill(sentinelMip());
    std::span<const TileMipLayout> into;
    const auto intoError = failure([&] { into = ComputeMipLayoutInto(storage, mode, format, width, height, mipCount, linearPitch); });
    Require(intoError == fullError, "ComputeMipLayoutInto rejects unlike ComputeMipLayout: '" + intoError + "' / '" + fullError + "'");
    if (!fullError.empty()) {
        ++counts.layoutRejections;
        return;
    }
    Require(into.data() == storage.data() && into.size() == full.size() && std::equal(into.begin(), into.end(), full.begin(), sameMip), "ComputeMipLayoutInto differs from ComputeMipLayout");
    Require(std::all_of(storage.begin() + static_cast<std::ptrdiff_t>(into.size()), storage.end(), [](const TileMipLayout& mip) { return sameMip(mip, sentinelMip()); }), "ComputeMipLayoutInto wrote past its mip count");
    ++counts.layouts;
}

void compareSurfaceBytes(const GuestTextureResource& resource, bool checkSwitch, SizeOnlyCounts& counts) {
    std::uint64_t expected = 0;
    const auto expectedError = failure([&] { expected = DescribeSurface(resource).guestBytes; });
    std::uint64_t bytes = 0;
    const auto error = failure([&] { bytes = DescribeSurfaceGuestBytes(resource); });
    Require(error == expectedError, "DescribeSurfaceGuestBytes rejects unlike DescribeSurface: '" + error + "' / '" + expectedError + "'");
    Require(bytes == expected, "DescribeSurfaceGuestBytes differs from DescribeSurface: " + std::to_string(bytes) + " / " + std::to_string(expected));
    if (checkSwitch) {
        for (const auto set : {true, false}) {
            RuntimeSwitches::Assign(RuntimeSwitch::NoSizeOnlySurfaceBytes, set);
            std::uint64_t switched = 0;
            Require(failure([&] { switched = SurfaceGuestBytes(resource); }) == expectedError && switched == expected, "SurfaceGuestBytes differs from DescribeSurface");
        }
        ++counts.switched;
    }
    const bool multisampled = resource.samples != 1u && resource.tileMode != TextureTileMode::kLinear;
    const bool thin = resource.gcnPitch == 0 && !multisampled && resource.dimension != TextureDimension::k3D && (resource.dimension != TextureDimension::k2DMsaa || resource.tileMode == TextureTileMode::kLinear);
    if (!expectedError.empty()) ++counts.rejected;
    else ++(thin ? counts.sizeOnly : counts.described);
}

GuestTextureResource sweptResource(TextureTileMode mode, std::uint32_t format, std::uint32_t width, std::uint32_t height, std::uint32_t mipCount, TextureDimension dimension, std::uint32_t lastLayer, std::uint32_t samples, bool pitched) {
    GuestTextureResource resource{};
    resource.width = width;
    resource.height = height;
    resource.depthOrLastArray = lastLayer;
    resource.mipCount = mipCount;
    resource.allocatedMipCount = mipCount;
    resource.lastLevel = mipCount - 1u;
    resource.tileMode = mode;
    resource.dimension = dimension;
    resource.format = format;
    resource.samples = samples;
    if (pitched && IsGcnTiled(mode)) resource.gcnPitch = (width + 63u) & ~63u;
    else if (pitched) resource.linearPitch = width + 13u;
    return resource;
}

void sizeOnlySurfaceTests() {
    constexpr TextureTileMode modes[] = {TextureTileMode::kLinear, TextureTileMode::kStandard256B, TextureTileMode::kStandard4KB, TextureTileMode::kStandard64KB, TextureTileMode::kZ64KBX, TextureTileMode::kS64KBX, TextureTileMode::kD64KBX, TextureTileMode::kR64KBX, TextureTileMode::kD256B, TextureTileMode::kD4KB, TextureTileMode::kD64KB, TextureTileMode::kS64KBT, TextureTileMode::kD64KBT, TextureTileMode::kS4KBX, TextureTileMode::kD4KBX};
    constexpr TextureTileMode pitchModes[] = {TextureTileMode::kLinear, TextureTileMode::kR64KBX, TextureTileMode::kGcnThin1D, TextureTileMode::kGcnDisplay2D};
    constexpr TextureTileMode edgeModes[] = {TextureTileMode::kLinear, TextureTileMode::kStandard64KB, TextureTileMode::kR64KBX, TextureTileMode::kD4KBX, TextureTileMode::kGcnThin1D};
    constexpr std::pair<TextureDimension, std::uint32_t> dimensionLayers[] = {{TextureDimension::k1D, 0u}, {TextureDimension::k2D, 0u}, {TextureDimension::k2DArray, 5u}, {TextureDimension::kCube, 5u}, {TextureDimension::k1DArray, 5u}, {TextureDimension::k3D, 5u}, {TextureDimension::k2DMsaa, 0u}};
    constexpr std::uint32_t widths[] = {1, 333, 1920};
    constexpr std::uint32_t heights[] = {5, 1080};
    constexpr std::uint32_t mipCounts[] = {1, 5, 16};
    constexpr std::uint32_t sampleCounts[] = {1, 4, 8};
    constexpr std::array<std::uint32_t, 4> edges[] = {{0u, 5u, 1u, 1u}, {7u, 0u, 1u, 1u}, {7u, 5u, 0u, 1u}, {7u, 5u, 17u, 1u}, {7u, 5u, 0xffffffffu, 1u}, {64u, 64u, 1u, 2u}, {64u, 64u, 3u, 8u}, {16384u, 16384u, 1u, 8u}, {16385u, 64u, 1u, 2u}};
    const auto noSizeOnly = RuntimeSwitches::Set(RuntimeSwitch::NoSizeOnlySurfaceBytes);
    std::vector<std::uint32_t> formats;
    std::vector<std::array<std::uint32_t, 3>> shapes;
    std::vector<std::uint32_t> shapeFormats;
    for (std::uint32_t format = 0; format < 256; ++format) {
        std::array<std::uint32_t, 3> shape{};
        if (!failure([&] { shape = {BytesPerElement(format), BlockWidth(format), BlockHeight(format)}; }).empty()) continue;
        formats.push_back(format);
        if (std::find(shapes.begin(), shapes.end(), shape) != shapes.end()) continue;
        shapes.push_back(shape);
        shapeFormats.push_back(format);
    }
    SizeOnlyCounts counts;
    std::size_t index = 0;
    for (const auto format : shapeFormats) {
        for (const auto mode : modes) {
            for (const auto width : widths) {
                for (const auto height : heights) {
                    for (const auto mipCount : mipCounts) {
                        compareMipLayoutInto(mode, format, width, height, mipCount, 0u, counts);
                        for (const auto& [dimension, lastLayer] : dimensionLayers) compareSurfaceBytes(sweptResource(mode, format, width, height, mipCount, dimension, lastLayer, 1u, false), index++ % 5u == 0u, counts);
                    }
                }
            }
        }
        for (const auto mode : pitchModes) {
            for (const auto mipCount : {1u, 17u}) {
                for (const auto linearPitch : {0u, 333u, 346u}) compareMipLayoutInto(mode, format, 333u, 5u, mipCount, linearPitch, counts);
                for (const auto& [dimension, lastLayer] : dimensionLayers) {
                    for (const auto samples : sampleCounts) {
                        for (const auto pitched : {false, true}) compareSurfaceBytes(sweptResource(mode, format, 333u, 5u, mipCount, dimension, lastLayer, samples, pitched), index++ % 3u == 0u, counts);
                    }
                }
            }
        }
        for (const auto mode : edgeModes) {
            for (const auto& [width, height, mipCount, samples] : edges) {
                compareMipLayoutInto(mode, format, width, height, mipCount, 0u, counts);
                for (const auto& [dimension, lastLayer] : dimensionLayers) compareSurfaceBytes(sweptResource(mode, format, width, height, mipCount, dimension, lastLayer, samples, false), index++ % 3u == 0u, counts);
            }
        }
    }
    for (const auto format : formats) {
        for (const auto mode : modes) {
            for (const auto mipCount : {1u, 11u}) {
                compareMipLayoutInto(mode, format, 333u, 1080u, mipCount, 0u, counts);
                compareSurfaceBytes(sweptResource(mode, format, 333u, 1080u, mipCount, TextureDimension::k2D, 0u, 1u, false), index++ % 3u == 0u, counts);
                compareSurfaceBytes(sweptResource(mode, format, 333u, 1080u, mipCount, TextureDimension::k2DArray, 5u, 1u, false), false, counts);
                compareSurfaceBytes(sweptResource(mode, format, 333u, 1080u, mipCount, TextureDimension::k3D, 5u, 1u, false), false, counts);
                compareSurfaceBytes(sweptResource(mode, format, 333u, 1080u, 1u, TextureDimension::k2DMsaa, 0u, 4u, false), false, counts);
            }
        }
    }
    RuntimeSwitches::Assign(RuntimeSwitch::NoSizeOnlySurfaceBytes, noSizeOnly);
    Require(formats.size() > 60 && shapes.size() > 6 && counts.layouts > 3000 && counts.layoutRejections > 500 && counts.sizeOnly > 10000 && counts.described > 2500 && counts.rejected > 5000 && counts.switched > 4000, "the size-only surface sweep covered too little");

    GuestTextureResource array{};
    array.width = 4;
    array.height = 4;
    array.mipCount = 2;
    array.allocatedMipCount = 2;
    array.lastLevel = 1;
    array.tileMode = TextureTileMode::kLinear;
    array.dimension = TextureDimension::k2DArray;
    array.format = 1;
    array.depthOrLastArray = 5;
    Require(DescribeSurfaceGuestBytes(array) == 1536u * 6u && DescribeSurface(array).guestBytes == 1536u * 6u, "a six-layer linear 4x4 chain of two levels holds six 1536-byte slices");
    array.mipCount = 17;
    reject([&] { DescribeSurfaceGuestBytes(array); }, "texture mip count is out of range");
}

void gcnMultisampleTilingTests() {
    using enum TextureTileMode;
    std::uint32_t compared = 0;
    for (const auto mode : {kGcnDepth2D64, kGcnDepth2D128, kGcnDepth2D256, kGcnDepth2D512, kGcnDepth2D1K, kGcnDepthPrt256, kGcnDepthPrt1K, kGcnDisplay2D, kGcnThin2D}) {
        const bool depth = IsGcnDepthTiled(mode);
        for (std::uint32_t bytes = 1u; bytes <= (depth ? 8u : 16u); bytes <<= 1u) {
            for (std::uint32_t samples = 2u; samples <= 8u; samples <<= 1u) {
                const auto what = std::string(depth ? "PS4 depth" : "PS4 color") + " tile mode " + std::to_string(static_cast<int>(mode)) + " at " + std::to_string(bytes) + " bytes and " + std::to_string(samples) + " samples";
                const auto split = !depth ? std::min(1024u, std::max(256u, 2u * 64u * bytes)) : mode == kGcnDepthPrt256 ? 256u : mode == kGcnDepthPrt1K ? 1024u : 64u << (static_cast<std::uint32_t>(mode) - static_cast<std::uint32_t>(kGcnDepth2D64));
                const auto microBytes = 64u * bytes * samples;
                if (microBytes / std::min(split, microBytes) > 16u) {
                    reject([&] { GcnTiling(mode, bytes, samples); }, "split into more than 16 slices");
                    continue;
                }
                const auto geometry = GcnTiling(mode, bytes, samples);
                Require(geometry.splitSlices == microBytes / std::min(split, microBytes), what + ": split slice count differs from addrlib");
                Require(geometry.blockBytes * geometry.splitSlices == geometry.blockWidth * geometry.blockHeight * bytes * samples, what + ": a block holds its samples exactly");
                const auto splitStride = 16u * geometry.blockBytes;
                const auto pitch = geometry.blockWidth * 4u;
                const auto height = geometry.blockHeight * 4u;
                const auto parity = [](std::uint32_t x, std::uint32_t y, std::uint32_t sample, std::uint32_t mask) { return static_cast<std::uint32_t>(std::popcount((x & mask & 0xfffu) ^ ((y << 12u) & mask & 0xfff000u) ^ ((sample << GcnSampleShift) & mask)) & 1); };
                std::vector<std::uint8_t> seen(static_cast<std::size_t>(pitch) * height * samples, 0u);
                for (std::uint32_t y = 0; y < height; ++y) {
                    for (std::uint32_t x = 0; x < pitch; ++x) {
                        for (std::uint32_t sample = 0; sample < samples; ++sample) {
                            std::uint32_t inBlock = 0, slice = 0;
                            for (std::uint32_t bit = 0; bit < 16u; ++bit) inBlock |= parity(x, y, sample, geometry.equation[bit]) << bit;
                            for (std::uint32_t bit = 0; bit < geometry.splitMasks.size(); ++bit) slice |= parity(x, y, sample, geometry.splitMasks[bit]) << bit;
                            const auto block = static_cast<std::uint64_t>(y / geometry.blockHeight) * (pitch / geometry.blockWidth) + x / geometry.blockWidth;
                            const auto address = block * geometry.blockBytes + inBlock + static_cast<std::uint64_t>(slice) * splitStride;
                            const auto expected = referenceGcnAddress(mode, bytes, pitch, height, x, y, 0u, samples, sample);
                            if (address != expected) Require(false, what + ": sample " + std::to_string(sample) + " of element " + std::to_string(x) + "," + std::to_string(y) + " is at " + std::to_string(address) + ", addrlib places it at " + std::to_string(expected));
                            if (address % bytes != 0 || address / bytes >= seen.size() || seen[address / bytes]++ != 0) Require(false, what + ": two samples share an address or one leaves the surface");
                        }
                    }
                }
                ++compared;
            }
        }
    }
    Require(compared == 80u + 30u, "the PS4 multisampled tiling sweep compared " + std::to_string(compared) + " layouts, not 80 depth and 30 color ones");
    Require(GcnTiling(kGcnThin2D, 4u, 2u).equation[15] == 1u << GcnSampleShift && GcnTiling(kGcnDepth2D64, 4u, 2u).equation[2] == 1u << GcnSampleShift, "sample 1 of a 2-sample 32-bit PS4 color tile is 256 bytes past sample 0 (address bit 15, past the pipe and bank bits), and in a depth tile the next element (address bit 2)");
    const auto fourSamples = GcnTiling(kGcnThin2D, 4u, 4u);
    Require(fourSamples.splitSlices == 2u && fourSamples.blockWidth == 128u && fourSamples.blockHeight == 64u, "a 4-sample 32-bit PS4 color micro tile (1 KiB) splits at twice the single-sample micro tile, 512 bytes, into two slices of 128x64 macro tiles");
    const auto eightBytes = GcnTiling(kGcnThin2D, 1u, 8u);
    Require(eightBytes.splitSlices == 2u && eightBytes.blockWidth == 128u && eightBytes.blockHeight == 64u, "an 8-sample 8-bit PS4 color micro tile (512 bytes) splits at 256 bytes, twice the single-sample micro tile raised to 256, into two slices of 128x64 macro tiles");

    GuestTextureResource depth{};
    depth.width = 1600u;
    depth.height = 1800u;
    depth.gcnPitch = 1792u;
    depth.mipCount = 1u;
    depth.allocatedMipCount = 1u;
    depth.samples = 2u;
    depth.tileMode = kGcnDepth2D64;
    depth.dimension = TextureDimension::k2DMsaa;
    depth.format = 20u;
    const auto described = DescribeSurface(depth);
    Require(described.guestBytes == 1792u * 1920u * 4u * 2u && DescribeSurfaceGuestBytes(depth) == described.guestBytes && described.layerBytes == described.guestBytes, "a 2-sample 32-bit PS4 depth texture of pitch 1792 and height 1800 holds 1792 x 1920 x 4 bytes x 2 samples");
    Require(described.mips.size() == 1u && described.mips[0].gcnSplitStride == 1792u * 1920u * 4u * 2u / 8u && described.sliceLinearBytes == 1792u * 1800u * 4u * 2u, "a 2-sample 32-bit PS4 depth texture splits into eight 64-byte slices");
    Require(described.mips[0].pitchBytes == 1792u * 2u * 4u && described.mips[0].linearSize == static_cast<std::uint64_t>(described.mips[0].pitchBytes) * 1800u, "a 2-sample 32-bit PS4 depth row holds both samples of its 1792 elements, as a PS5 multisampled row does");
    auto splitBy128 = depth;
    splitBy128.tileMode = kGcnDepth2D128;
    const auto described128 = DescribeSurface(splitBy128);
    Require(described128.guestBytes == 1792u * 1920u * 4u * 2u && described128.mips[0].gcnSplitStride == 1792u * 1920u * 4u * 2u / 4u && GcnTiling(kGcnDepth2D128, 4u, 2u).blockWidth == 128u && GcnTiling(kGcnDepth2D128, 4u, 2u).blockHeight == 128u, "a 2-sample 32-bit PS4 depth texture in the 128-byte split mode pads 1800 rows to 1920 in 128x128 macro tiles and splits into four slices");
    auto stencil = depth;
    stencil.format = 1u;
    Require(DescribeSurface(stencil).guestBytes == 1792u * 1920u * 2u, "a 2-sample 8-bit PS4 depth texture of pitch 1792 and height 1800 holds 1792 x 1920 x 2 bytes");
    auto color = depth;
    color.tileMode = kGcnThin2D;
    color.gcnPitch = 1664u;
    const auto describedColor = DescribeSurface(color);
    Require(describedColor.mips.size() == 1u && describedColor.guestBytes == 1664u * 1856u * 4u * 2u && DescribeSurfaceGuestBytes(color) == describedColor.guestBytes && describedColor.layerBytes == describedColor.guestBytes, "a 2-sample 32-bit PS4 color texture of pitch 1664 and height 1800 pads to 1856 rows of 128x64 macro tiles and holds 1664 x 1856 x 4 bytes x 2 samples");
    Require(describedColor.mips[0].gcnSplitStride == 0u && describedColor.mips[0].pitchBytes == 1664u * 2u * 4u && describedColor.sliceLinearBytes == 1664u * 1800u * 4u * 2u, "a 2-sample 32-bit PS4 color texture is not split (its 512-byte micro tile is the tile split) and its row holds both samples");
    auto oneD = color;
    oneD.tileMode = kGcnThin1D;
    reject([&] { DescribeSurface(oneD); }, "PS4 multisampled textures outside the depth tile modes and the 2D color tile modes are not implemented");
    auto linear = color;
    linear.tileMode = kLinear;
    reject([&] { DescribeSurface(linear); }, "PS4 multisampled textures outside the depth tile modes and the 2D color tile modes are not implemented");
    reject([&] { GcnTiling(kGcnThin1D, 4u, 2u); }, "only modeled for 2, 4 or 8 samples in a depth tile mode or a 2D color tile mode");
    reject([&] { GcnTiling(kGcnThinPrt, 4u, 2u); }, "only modeled for 2, 4 or 8 samples in a depth tile mode or a 2D color tile mode");
    auto prt = color;
    prt.tileMode = kGcnThin2DPrt;
    reject([&] { DescribeSurface(prt); }, "PS4 multisampled textures outside the depth tile modes and the 2D color tile modes are not implemented");
    auto mipped = depth;
    mipped.mipCount = 2u;
    reject([&] { DescribeSurface(mipped); }, "mip levels or array layers are not implemented");
    reject([&] { ComputeGcnMipLayout(kGcnDepth2D64, 20u, 1792u, 1800u, 1792u, false, 2u, false, 1u, false, 2u); }, "one level and one slice in a depth tile mode or a 2D color tile mode");
}

void gcnMultisampleLayoutTests() {
    using enum TextureTileMode;
    std::uint32_t compared = 0;
    for (const auto mode : {kGcnDepth2D64, kGcnDepth2D128, kGcnDepth2D256, kGcnDepth2D512, kGcnDepth2D1K, kGcnDepthPrt256, kGcnDepthPrt1K}) {
        for (std::uint32_t bytes = 1u; bytes <= 4u; bytes <<= 1u) {
            for (std::uint32_t samples = 2u; samples <= 8u; samples <<= 1u) {
                const auto split = mode == kGcnDepthPrt256 ? 256u : mode == kGcnDepthPrt1K ? 1024u : 64u << (static_cast<std::uint32_t>(mode) - static_cast<std::uint32_t>(kGcnDepth2D64));
                if (64u * bytes * samples / std::min(split, 64u * bytes * samples) > 16u) continue;
                const auto what = "the PS4 multisampled depth layout of tile mode " + std::to_string(static_cast<int>(mode)) + " at " + std::to_string(bytes) + " bytes and " + std::to_string(samples) + " samples";
                const auto geometry = GcnTiling(mode, bytes, samples);
                const auto pitch = geometry.blockWidth * 2u;
                const auto rows = geometry.blockHeight * 2u - 8u;
                const auto padded = geometry.blockHeight * 2u;
                const GcnMultisampleTextureLayout layout(mode, bytes, samples, pitch, rows);
                Require(layout.Bytes() == static_cast<std::uint64_t>(pitch) * padded * bytes * samples, what + ": its size is not the pitch x padded height x bytes x samples");
                Require(layout.LinearBytes() == static_cast<std::uint64_t>(pitch) * rows * bytes * samples, what + ": its linear size is not the pitch x rows x bytes x samples");
                for (std::uint32_t y = 0; y < rows; ++y) {
                    for (std::uint32_t x = 0; x < pitch; ++x) {
                        for (std::uint32_t sample = 0; sample < samples; ++sample) {
                            const auto expected = referenceGcnAddress(mode, bytes, pitch, padded, x, y, 0u, samples, sample);
                            if (layout.Offset(x, y, sample) != expected) Require(false, what + ": sample " + std::to_string(sample) + " of element " + std::to_string(x) + "," + std::to_string(y) + " is at " + std::to_string(layout.Offset(x, y, sample)) + ", addrlib places it at " + std::to_string(expected));
                        }
                    }
                }
                ++compared;
            }
        }
    }
    Require(compared == 62u, "the PS4 multisampled depth layout sweep compared " + std::to_string(compared) + " layouts, not 62");

    const GcnMultisampleTextureLayout depth(kGcnDepth2D128, 4u, 2u, 1792u, 1920u);
    const GcnMultisampleTextureLayout stencil(kGcnDepth2D128, 1u, 2u, 1792u, 1920u);
    Require(depth.Bytes() == 1792u * 1920u * 4u * 2u && stencil.Bytes() == 1792u * 1920u * 2u, "a 2-sample D32 S8 PS4 depth target of 1792 x 1920 in the 128-byte split mode holds 1792 x 1920 x 4 x 2 and 1792 x 1920 x 2 bytes");

    const GcnMultisampleTextureLayout small(kGcnDepth2D128, 4u, 2u, 128u, 120u);
    std::vector<std::byte> linear(static_cast<std::size_t>(small.LinearBytes()));
    for (std::size_t index = 0; index < linear.size(); ++index) linear[index] = static_cast<std::byte>((index * 7u + index / 251u) & 0xffu);
    std::vector<std::byte> tiled(static_cast<std::size_t>(small.Bytes()), std::byte{0x5a});
    small.TileHoisted(linear, tiled);
    std::vector<std::byte> back(linear.size());
    small.Detile(tiled, back);
    Require(back == linear, "PS4 multisampled depth samples changed in a tile and detile round trip");
    std::vector<bool> written(tiled.size(), false);
    for (std::uint32_t y = 0; y < 120u; ++y) {
        for (std::uint32_t x = 0; x < 128u; ++x) {
            for (std::uint32_t sample = 0; sample < 2u; ++sample) {
                for (std::uint32_t byte = 0; byte < 4u; ++byte) written[static_cast<std::size_t>(small.Offset(x, y, sample)) + byte] = true;
            }
        }
    }
    for (std::size_t offset = 0; offset < tiled.size(); ++offset) {
        if (!written[offset]) Require(tiled[offset] == std::byte{0x5a}, "tiling PS4 multisampled depth samples wrote a byte of the padded rows");
    }
    Require(std::ranges::count(written, false) == 128u * 8u * 4u * 2u, "the padded rows of a 128 x 120 PS4 multisampled depth surface are not 8 rows of both samples");

    reject([&] { GcnMultisampleTextureLayout(kGcnThin2D, 4u, 2u, 128u, 128u); }, "needs a 2D or PRT depth tile mode");
    reject([&] { GcnMultisampleTextureLayout(kGcnThin1D, 4u, 2u, 128u, 128u); }, "needs a 2D or PRT depth tile mode");
    reject([&] { GcnMultisampleTextureLayout(kGcnDepth2D128, 4u, 1u, 128u, 128u); }, "needs a 2D or PRT depth tile mode");
    reject([&] { GcnMultisampleTextureLayout(kGcnDepth2D128, 8u, 2u, 128u, 128u); }, "needs a 2D or PRT depth tile mode");
    reject([&] { GcnMultisampleTextureLayout(kGcnDepth2D128, 4u, 2u, 192u, 128u); }, "pitch is not a whole number of macro tiles");
    reject([&] { (void)depth.Offset(1792u, 0u, 0u); }, "coordinate is outside its extent");
    reject([&] { (void)depth.Offset(0u, 0u, 2u); }, "coordinate is outside its extent");
}

}

void RunTextureTilingTests() {
    RunTextureTilingMessageTests();
    gcnTilingTests();
    gcnThickTilingTests();
    gcnMultisampleTilingTests();
    gcnThickMacroTilingTests();
    gcnMultisampleLayoutTests();
    sizeOnlySurfaceTests();
    {
        const auto mips = ComputeMipLayout(TextureTileMode::kLinear, 1, 4, 4, 2);
        Require(mips.size() == 2, "linear mip chain must contain the requested mip count");
        Require(mips[0].tiledOffset == 512 && mips[0].tiledSize == 1024, "linear mip 0 offset or size changed");
        Require(mips[0].width == 4 && mips[0].height == 4, "linear mip 0 dimensions changed");
        Require(mips[0].blocksPerRow == 256 && mips[0].pitchBytes == 256, "linear mip 0 row layout changed");
        Require(!mips[0].tail, "linear mips must never fall into a mip tail");
        Require(mips[1].tiledOffset == 0 && mips[1].tiledSize == 512, "linear mip 1 offset or size changed");
        Require(mips[1].width == 2 && mips[1].height == 2, "linear mip 1 dimensions changed");
        Require(mips[1].linearOffset == mips[1].tiledOffset && mips[1].linearSize == mips[1].tiledSize, "linear tiling must keep linear and tiled layout identical");
    }
    {
        const auto mips = ComputeMipLayout(TextureTileMode::kLinear, 169, 8, 8, 1);
        Require(mips.size() == 1, "compressed linear layout must contain one mip");
        Require(mips[0].width == 2 && mips[0].height == 2, "compressed linear mip block dimensions changed");
        Require(mips[0].blocksPerRow == 32 && mips[0].pitchBytes == 256, "compressed linear mip row layout changed");
        Require(mips[0].tiledSize == 512 && mips[0].linearSize == 512, "compressed linear mip size changed");
    }
    {
        const auto mips = ComputeMipLayout(TextureTileMode::kStandard256B, 1, 64, 64, 1);
        Require(mips.size() == 1, "standard 256B layout must contain one mip");
        Require(mips[0].tiledOffset == 0 && mips[0].tiledSize == 4096, "standard 256B mip 0 offset or size changed");
        Require(mips[0].width == 64 && mips[0].height == 64, "standard 256B mip 0 dimensions changed");
        Require(mips[0].blocksPerRow == 4 && mips[0].pitchBytes == 64, "standard 256B mip 0 row layout changed");
        Require(!mips[0].tail, "standard 256B textures must never use a mip tail");

        const auto surfaceSize = ComputeSurfaceSize(mips, 3);
        Require(surfaceSize == 4096ull * 3ull, "surface size must multiply the slice size by the array layer count");
    }
    {
        const auto mips = ComputeMipLayout(TextureTileMode::kStandard256B, 1, 32, 32, 6);
        Require(mips.size() == 6, "standard 256B mip chain must contain the requested mip count");
        for (const auto& mip : mips) Require(!mip.tail, "standard 256B tile mode must never produce a mip tail");
    }
    {
        const auto mips = ComputeMipLayout(TextureTileMode::kStandard64KB, 1, 1024, 1024, 11);
        Require(mips.size() == 11, "standard 64KB mip chain must contain the requested mip count");
        auto tailSeen = false;
        for (const auto& mip : mips) {
            Require(mip.width != 0 && mip.height != 0, "every standard 64KB mip must have nonzero dimensions");
            Require(mip.tiledSize != 0 && mip.linearSize != 0, "every standard 64KB mip must have a nonzero size");
            if (mip.tail) {
                tailSeen = true;
                Require(mip.blocksPerRow == 1, "mip tail levels must report a single block per row");
                Require(mip.tiledOffset == 0, "mip tail levels must share the tiled tail block offset");
            }
        }
        Require(tailSeen, "a deep standard 64KB mip chain must fall into the mip tail");
        Require(!mips.front().tail, "the base level of a deep mip chain must not be in the mip tail");
    }
    {
        const auto mips = ComputeMipLayout(TextureTileMode::kStandard4KB, 1, 512, 512, 10);
        Require(mips.size() == 10, "standard 4KB mip chain must contain the requested mip count");
        auto tailSeen = false;
        for (const auto& mip : mips) {
            if (mip.tail) tailSeen = true;
        }
        Require(tailSeen, "a deep standard 4KB mip chain must fall into the mip tail");
    }

    {
        const auto mips = ComputeMipLayout(TextureTileMode::RenderTarget64KB, 56, 257, 129, 1);
        Require(mips[0].blocksPerRow == 3 && mips[0].tiledSize == 393216, "render target surfaces must pad to complete 128 by 128 blocks for 32-bit pixels");
        Require(mips[0].pitchBytes == 1536 && mips[0].linearSize == 1536u * 129u, "detiled render target rows must span the padded block width");
        Require(ComputeSurfaceSize(mips, 6) == 2359296, "render target cube faces must retain the padded guest slice stride");
    }
    for (const auto format : std::array<std::uint32_t, 5>{1, 7, 56, 71, 77}) {
        const auto mips = ComputeMipLayout(TextureTileMode::RenderTarget64KB, format, 1024, 513, 11);
        std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
        bool tailSeen = false;
        for (const auto& mip : mips) {
            Require(mip.linearOffset % 4 == 0, "detiled mip levels must start word-aligned");
            Require(mip.linearSize >= static_cast<std::uint64_t>(mip.pitchBytes) * mip.height, "detiled mip allocation must contain every row");
            Require(mip.linearSize % 4 == 0, "detiled mip sizes must preserve word alignment between array layers");
            ranges.emplace_back(mip.linearOffset, mip.linearOffset + mip.linearSize);
            if (mip.tail) {
                tailSeen = true;
                Require(mip.tiledOffset == 0 && mip.tiledSize == 65536, "render target mip tails must share one guest 64KB block");
            }
        }
        std::sort(ranges.begin(), ranges.end());
        for (std::size_t index = 1; index < ranges.size(); ++index) Require(ranges[index].first >= ranges[index - 1].second, "detiled mip levels must occupy separate ranges");
        Require(tailSeen && !mips.front().tail, "render target mip chains must cover both regular blocks and mip tails");
    }
    const auto compressed = ComputeMipLayout(TextureTileMode::RenderTarget64KB, 169, 64, 64, 1);
    Require(compressed.size() == 1 && compressed[0].tiledSize == 65536 && compressed[0].linearSize != 0, "block compressed render target layout is wrong");
    Require(ComputeMipLayout(TextureTileMode::RenderTarget64KB, 132, 64, 64, 1).size() == 1, "format 132 render target layout is missing");
    reject([] { ComputeMipLayout(TextureTileMode::RenderTarget64KB, 74, 64, 64, 1); }, "unsupported bytes per element");

    reject([] { ComputeMipLayout(TextureTileMode::kLinear, 1, 0, 4, 1); }, "zero-sized texture");
    reject([] { ComputeMipLayout(TextureTileMode::kLinear, 1, 4, 0, 1); }, "zero-sized texture");
    reject([] { ComputeMipLayout(TextureTileMode::kLinear, 1, 4, 4, 0); }, "mip count is out of range");
    reject([] { ComputeMipLayout(TextureTileMode::kLinear, 1, 4, 4, 17); }, "mip count is out of range");

    {
        GuestTextureResource volume{};
        volume.width = 64;
        volume.height = 64;
        volume.depthOrLastArray = 31;
        volume.mipCount = 3;
        volume.tileMode = TextureTileMode::kStandard4KB;
        volume.dimension = TextureDimension::k3D;
        volume.format = 56;
        const auto geometry = DescribeSurface(volume);
        Require(geometry.thick && geometry.blockDepth == 8 && geometry.mips.size() == 3, "mipmapped 3D texture geometry changed");
        Require(geometry.mips[2].tiledOffset == 0 && geometry.mips[2].tiledSize == 8192, "3D mip 2 must lead each slab");
        Require(geometry.mips[1].tiledOffset == 8192 && geometry.mips[1].tiledSize == 32768, "3D mip 1 offset or size changed");
        Require(geometry.mips[0].tiledOffset == 40960 && geometry.mips[0].tiledSize == 131072, "3D mip 0 must end each slab");
        Require(geometry.layerBytes == 172032 && geometry.guestBytes == 172032ull * 4, "3D slabs must hold the whole mip chain");
        Require(geometry.HasLayer(1, 15) && !geometry.HasLayer(1, 16) && !geometry.HasLayer(2, 8), "3D mips must halve their depth");
        volume.width = 33;
        volume.height = 20;
        volume.depthOrLastArray = 11;
        volume.mipCount = 2;
        const auto odd = DescribeSurface(volume);
        Require(odd.mips[1].width == 16 && odd.mips[1].blocksPerRow == 3 && odd.mips[1].tiledSize == 12288, "a 3D level must be padded from its size rounded up, as addrlib does");
        Require(odd.mips[0].blocksPerRow == 5 && odd.mips[0].tiledOffset == 12288 && odd.mips[0].tiledSize == 40960, "3D mip 0 of a non-power-of-two volume changed");
    }

    {
        constexpr ElementAddress s4xTail1[] = {{0, 0, 0, 0, 0x3000, 0x0}, {0, 32, 19, 11, 0x843c, 0x0}, {0, 8, 9, 8, 0x3e08, 0x0}, {0, 15, 2, 8, 0x3163, 0x700}, {1, 0, 0, 0, 0x1000, 0x0}, {1, 15, 9, 5, 0x1acf, 0x0}, {1, 12, 4, 0, 0x1340, 0x0}, {1, 7, 2, 5, 0x17e7, 0x700}, {2, 0, 0, 0, 0x800, 0x0}, {2, 7, 4, 2, 0x953, 0x0}, {2, 2, 2, 0, 0x822, 0x0}, {2, 0, 1, 1, 0xf0c, 0x700}, {3, 0, 0, 0, 0x300, 0x0}, {3, 3, 1, 0, 0x30b, 0x0}, {3, 3, 1, 0, 0x30b, 0x0}, {3, 0, 0, 0, 0x400, 0x700}, {4, 0, 0, 0, 0x200, 0x0}, {4, 1, 0, 0, 0x201, 0x0}, {4, 0, 0, 0, 0x200, 0x0}, {4, 0, 0, 0, 0x500, 0x700}, {5, 0, 0, 0, 0x100, 0x0}, {5, 0, 0, 0, 0x100, 0x0}, {5, 0, 0, 0, 0x100, 0x0}, {5, 0, 0, 0, 0x600, 0x700}};
        requireThickAddresses(thickVolume(TextureTileMode::kS4KBX, 1, 33, 20, 12, 6), 1, 2, 36864, s4xTail1, "SW_4KB_S_X 8 bpp 33x20x12, 6 levels");
        constexpr ElementAddress s4xTail2[] = {{0, 0, 0, 0, 0x6000, 0x0}, {0, 32, 19, 11, 0xf13c, 0x0}, {0, 8, 9, 8, 0x7408, 0x0}, {0, 15, 2, 8, 0x7962, 0x700}, {1, 0, 0, 0, 0x3000, 0x0}, {1, 15, 9, 5, 0x42ce, 0x0}, {1, 12, 4, 0, 0x4b00, 0x0}, {1, 7, 2, 5, 0x35e6, 0x700}, {2, 0, 0, 0, 0x1000, 0x0}, {2, 7, 4, 2, 0x1352, 0x0}, {2, 2, 2, 0, 0x1060, 0x0}, {2, 0, 1, 1, 0x170c, 0x700}, {3, 0, 0, 0, 0x800, 0x0}, {3, 3, 1, 0, 0x84a, 0x0}, {3, 3, 1, 0, 0x84a, 0x0}, {3, 0, 0, 0, 0xf00, 0x700}, {4, 0, 0, 0, 0x300, 0x0}, {4, 1, 0, 0, 0x302, 0x0}, {4, 0, 0, 0, 0x300, 0x0}, {4, 0, 0, 0, 0x400, 0x700}, {5, 0, 0, 0, 0x200, 0x0}, {5, 0, 0, 0, 0x200, 0x0}, {5, 0, 0, 0, 0x200, 0x0}, {5, 0, 0, 0, 0x500, 0x700}};
        requireThickAddresses(thickVolume(TextureTileMode::kS4KBX, 12, 33, 20, 12, 6), 2, 3, 65536, s4xTail2, "SW_4KB_S_X 16 bpp 33x20x12, 6 levels");
        constexpr ElementAddress s4xWide4[] = {{0, 0, 0, 0, 0x20000, 0x0}, {0, 127, 127, 7, 0x9f4fc, 0x0}, {0, 24, 93, 0, 0x73108, 0x0}, {0, 42, 22, 4, 0x35f60, 0x700}, {1, 0, 0, 0, 0x0, 0x0}, {1, 63, 63, 3, 0x1f0fc, 0x0}, {1, 28, 38, 2, 0x13da0, 0x0}, {1, 55, 52, 1, 0x1e754, 0x700}};
        requireThickAddresses(thickVolume(TextureTileMode::kS4KBX, 56, 128, 128, 8, 2), 4, 2, 655360, s4xWide4, "SW_4KB_S_X 32 bpp 128x128x8, 2 levels");
        constexpr ElementAddress s4xTail4[] = {{0, 0, 0, 0, 0x6000, 0x0}, {0, 32, 19, 11, 0x1fdb8, 0x0}, {0, 8, 9, 8, 0x17808, 0x0}, {0, 15, 2, 8, 0x17564, 0x700}, {1, 0, 0, 0, 0x3000, 0x0}, {1, 15, 9, 5, 0x465c, 0x0}, {1, 12, 4, 0, 0x4b00, 0x0}, {1, 7, 2, 5, 0x3174, 0x700}, {2, 0, 0, 0, 0x1000, 0x0}, {2, 7, 4, 2, 0x13c4, 0x0}, {2, 2, 2, 0, 0x1060, 0x0}, {2, 0, 1, 1, 0x1718, 0x700}, {3, 0, 0, 0, 0x800, 0x0}, {3, 3, 1, 0, 0x84c, 0x0}, {3, 3, 1, 0, 0x84c, 0x0}, {3, 0, 0, 0, 0xf00, 0x700}, {4, 0, 0, 0, 0x300, 0x0}, {4, 1, 0, 0, 0x304, 0x0}, {4, 0, 0, 0, 0x300, 0x0}, {4, 0, 0, 0, 0x400, 0x700}, {5, 0, 0, 0, 0x200, 0x0}, {5, 0, 0, 0, 0x200, 0x0}, {5, 0, 0, 0, 0x200, 0x0}, {5, 0, 0, 0, 0x500, 0x700}};
        requireThickAddresses(thickVolume(TextureTileMode::kS4KBX, 56, 33, 20, 12, 6), 4, 3, 131072, s4xTail4, "SW_4KB_S_X 32 bpp 33x20x12, 6 levels");
        constexpr ElementAddress s4xTail8[] = {{0, 0, 0, 0, 0x9000, 0x0}, {0, 32, 19, 11, 0x2fab0, 0x0}, {0, 8, 9, 8, 0x27420, 0x0}, {0, 15, 2, 8, 0x22448, 0x700}, {1, 0, 0, 0, 0x3000, 0x0}, {1, 15, 9, 5, 0x7a78, 0x0}, {1, 12, 4, 0, 0x4200, 0x0}, {1, 7, 2, 5, 0x3058, 0x700}, {2, 0, 0, 0, 0x1000, 0x0}, {2, 7, 4, 2, 0x1ac8, 0x0}, {2, 2, 2, 0, 0x1140, 0x0}, {2, 0, 1, 1, 0x1730, 0x700}, {3, 0, 0, 0, 0x800, 0x0}, {3, 3, 1, 0, 0x868, 0x0}, {3, 3, 1, 0, 0x868, 0x0}, {3, 0, 0, 0, 0xf00, 0x700}, {4, 0, 0, 0, 0x300, 0x0}, {4, 1, 0, 0, 0x308, 0x0}, {4, 0, 0, 0, 0x300, 0x0}, {4, 0, 0, 0, 0x400, 0x700}, {5, 0, 0, 0, 0x200, 0x0}, {5, 0, 0, 0, 0x200, 0x0}, {5, 0, 0, 0, 0x200, 0x0}, {5, 0, 0, 0, 0x500, 0x700}};
        requireThickAddresses(thickVolume(TextureTileMode::kS4KBX, 71, 33, 20, 12, 6), 8, 3, 196608, s4xTail8, "SW_4KB_S_X 64 bpp 33x20x12, 6 levels");
        constexpr ElementAddress s4xTail16[] = {{0, 0, 0, 0, 0x10000, 0x0}, {0, 32, 19, 11, 0x55bb0, 0x0}, {0, 8, 9, 8, 0x46820, 0x0}, {0, 15, 2, 8, 0x3e040, 0x700}, {1, 0, 0, 0, 0x6000, 0x0}, {1, 15, 9, 5, 0xee70, 0x0}, {1, 12, 4, 0, 0x9400, 0x0}, {1, 7, 2, 5, 0x7850, 0x700}, {2, 0, 0, 0, 0x3000, 0x0}, {2, 7, 4, 2, 0x42c0, 0x0}, {2, 2, 2, 0, 0x3300, 0x0}, {2, 0, 1, 1, 0x3730, 0x700}, {3, 0, 0, 0, 0x1000, 0x0}, {3, 3, 1, 0, 0x1260, 0x0}, {3, 3, 1, 0, 0x1260, 0x0}, {3, 0, 0, 0, 0x1700, 0x700}, {4, 0, 0, 0, 0x800, 0x0}, {4, 1, 0, 0, 0x840, 0x0}, {4, 0, 0, 0, 0x800, 0x0}, {4, 0, 0, 0, 0xf00, 0x700}, {5, 0, 0, 0, 0x300, 0x0}, {5, 0, 0, 0, 0x300, 0x0}, {5, 0, 0, 0, 0x300, 0x0}, {5, 0, 0, 0, 0x400, 0x700}};
        requireThickAddresses(thickVolume(TextureTileMode::kS4KBX, 77, 33, 20, 12, 6), 16, 4, 352256, s4xTail16, "SW_4KB_S_X 128 bpp 33x20x12, 6 levels");
        requireBlockVolumeLayout(TextureTileMode::kS4KBX, 169, 71, 60, 36, 20, 5, "SW_4KB_S_X BC1 60x36x20, 5 levels");
    }

    {
        constexpr ElementAddress chainInTail[] = {{0, 0, 0, 0, 0x800}, {0, 7, 7, 7, 0xffc}, {0, 4, 2, 4, 0xe20}, {0, 2, 7, 0, 0x968}, {0, 7, 0, 7, 0xed4}, {1, 0, 0, 0, 0x300}, {1, 3, 3, 3, 0x3fc}, {1, 2, 1, 2, 0x3c8}, {1, 1, 3, 0, 0x32c}, {1, 3, 0, 3, 0x3d4}};
        requireThickAddresses(thickVolume(TextureTileMode::kStandard4KB, 56, 8, 8, 8, 2), 4, 0, 4096, chainInTail, "SW_4KB_S 32 bpp 8x8x8, 2 levels");
        requireBlockVolumeLayout(TextureTileMode::kStandard4KB, 175, 71, 128, 128, 128, 8, "SW_4KB_S BC4 128x128x128, 8 levels");
        requireBlockVolumeLayout(TextureTileMode::kStandard64KB, 181, 77, 130, 66, 12, 6, "SW_64KB_S BC7 130x66x12, 6 levels");
        requireBlockVolumeLayout(TextureTileMode::kS64KBX, 169, 71, 60, 36, 20, 5, "SW_64KB_S_X BC1 60x36x20, 5 levels");
        constexpr ElementAddress unevenTail[] = {{0, 0, 0, 0, 0x6000}, {0, 32, 19, 11, 0x1f0b8}, {0, 16, 6, 6, 0x85a0}, {0, 11, 19, 0, 0xc06c}, {0, 32, 0, 11, 0x1a090}, {1, 0, 0, 0, 0x3000}, {1, 15, 9, 5, 0x4e5c}, {1, 8, 3, 3, 0x40b8}, {1, 5, 9, 0, 0x3a0c}, {1, 15, 0, 5, 0x4654}, {2, 0, 0, 0, 0x1000}, {2, 7, 4, 2, 0x13c4}, {2, 4, 1, 1, 0x1218}, {2, 2, 4, 0, 0x1140}, {2, 7, 0, 2, 0x12c4}, {3, 0, 0, 0, 0x800}, {3, 3, 1, 0, 0x84c}, {3, 2, 0, 0, 0x840}, {3, 1, 1, 0, 0x80c}, {3, 3, 0, 0, 0x844}, {4, 0, 0, 0, 0x300}, {4, 1, 0, 0, 0x304}, {4, 0, 0, 0, 0x300}, {5, 0, 0, 0, 0x200}};
        requireThickAddresses(thickVolume(TextureTileMode::kStandard4KB, 56, 33, 20, 12, 6), 4, 3, 131072, unevenTail, "SW_4KB_S 32 bpp 33x20x12, 6 levels");
        constexpr ElementAddress wideTail[] = {{0, 0, 0, 0, 0x20000}, {0, 39, 23, 19, 0xb0bf8}, {0, 20, 8, 10, 0x2e280}, {0, 13, 23, 0, 0x41b28}, {0, 39, 0, 19, 0x902d8}, {1, 0, 0, 0, 0x10000}, {1, 19, 11, 9, 0x1e178}, {1, 10, 4, 5, 0x11c50}, {1, 6, 11, 0, 0x14360}, {1, 19, 0, 9, 0x1a058}, {2, 0, 0, 0, 0x8000}, {2, 9, 5, 4, 0x9c28}, {2, 5, 2, 2, 0x8388}, {2, 3, 5, 0, 0x8868}, {2, 9, 0, 4, 0x9408}, {3, 0, 0, 0, 0x4000}, {3, 4, 2, 1, 0x4310}, {3, 2, 1, 1, 0x4070}, {3, 1, 2, 0, 0x4108}, {3, 4, 0, 1, 0x4210}, {4, 0, 0, 0, 0x1000}, {4, 1, 0, 0, 0x1008}, {5, 0, 0, 0, 0xa00}};
        requireThickAddresses(thickVolume(TextureTileMode::kStandard64KB, 71, 40, 24, 20, 6), 8, 2, 786432, wideTail, "SW_64KB_S 64 bpp 40x24x20, 6 levels");
        constexpr ElementAddress byteTail[] = {{0, 0, 0, 0, 0x20000}, {0, 99, 59, 69, 0x11c8af}, {0, 50, 20, 35, 0x8d116}, {0, 33, 59, 0, 0x4c829}, {0, 99, 0, 69, 0xf8087}, {1, 0, 0, 0, 0x10000}, {1, 49, 29, 34, 0x7d919}, {1, 25, 10, 17, 0x13a25}, {1, 16, 29, 0, 0x15908}, {1, 49, 0, 34, 0x79011}, {2, 0, 0, 0, 0x8000}, {2, 24, 14, 16, 0xbb20}, {2, 12, 5, 8, 0x8748}, {2, 8, 14, 0, 0x8b20}, {2, 24, 0, 16, 0xb200}, {3, 0, 0, 0, 0x4000}, {3, 11, 6, 7, 0x43b7}, {3, 6, 2, 4, 0x40e2}, {3, 4, 6, 0, 0x4160}, {3, 11, 0, 7, 0x4297}, {4, 0, 0, 0, 0x1000}, {4, 5, 2, 3, 0x1075}, {4, 3, 1, 2, 0x101b}, {4, 2, 2, 0, 0x1022}, {4, 5, 0, 3, 0x1055}, {5, 0, 0, 0, 0xa00}, {5, 2, 0, 1, 0xa06}, {5, 1, 0, 0, 0xa01}, {6, 0, 0, 0, 0x900}};
        requireThickAddresses(thickVolume(TextureTileMode::kStandard64KB, 1, 100, 60, 70, 7), 1, 2, 1179648, byteTail, "SW_64KB_S 8 bpp 100x60x70, 7 levels");
        constexpr ElementAddress wideElementTail[] = {{0, 0, 0, 0, 0x3000}, {0, 8, 4, 2, 0x5880}, {0, 4, 1, 1, 0x4030}, {0, 3, 4, 0, 0x3a40}, {0, 8, 0, 2, 0x5080}, {1, 0, 0, 0, 0x1000}, {1, 3, 1, 0, 0x1260}, {1, 2, 0, 0, 0x1200}, {1, 1, 1, 0, 0x1060}, {1, 3, 0, 0, 0x1240}, {2, 0, 0, 0, 0x800}, {2, 1, 0, 0, 0x840}, {3, 0, 0, 0, 0x300}};
        requireThickAddresses(thickVolume(TextureTileMode::kStandard4KB, 77, 9, 5, 3, 4), 16, 2, 24576, wideElementTail, "SW_4KB_S 128 bpp 9x5x3, 4 levels");
        constexpr ElementAddress xorZx32[] = {{0, 0, 0, 0, 0x8400}, {0, 39, 23, 19, 0x1382fc}, {0, 20, 8, 10, 0xab240}, {0, 13, 23, 0, 0x87ec}, {0, 39, 0, 19, 0x138054}, {1, 0, 0, 0, 0x4800}, {1, 19, 11, 9, 0x9723c}, {1, 10, 4, 5, 0x54390}, {1, 6, 11, 0, 0x5978}, {1, 19, 0, 9, 0x96314}, {2, 0, 0, 0, 0x800}, {2, 9, 5, 4, 0x40b8c}, {2, 5, 2, 2, 0x20c64}, {2, 3, 5, 0, 0x89c}, {2, 9, 0, 4, 0x40b04}, {3, 0, 0, 0, 0x400}, {3, 4, 2, 1, 0x10c60}, {3, 2, 1, 1, 0x10c18}, {3, 1, 2, 0, 0x424}, {3, 4, 0, 1, 0x10c40}};
        requireSliceAddresses(thickVolume(TextureTileMode::kZ64KBX, 56, 40, 24, 20, 4), 4, 1310720, xorZx32, "thin SW_64KB_Z_X 32 bpp 40x24x20, 4 levels");
        constexpr ElementAddress xorSx8[] = {{0, 0, 0, 0, 0x20000}, {0, 99, 59, 69, 0x11caaf}, {0, 50, 20, 35, 0x8db16}, {0, 33, 59, 0, 0x4ca29}, {0, 99, 0, 69, 0xf8487}, {1, 0, 0, 0, 0x10000}, {1, 49, 29, 34, 0x7d319}, {1, 25, 10, 17, 0x13a25}, {1, 16, 29, 0, 0x15508}, {1, 49, 0, 34, 0x79e11}, {2, 0, 0, 0, 0x8400}, {2, 24, 14, 16, 0xbf20}, {2, 12, 5, 8, 0x8348}, {2, 8, 14, 0, 0x8f20}, {2, 24, 0, 16, 0xb600}, {3, 0, 0, 0, 0x4400}, {3, 11, 6, 7, 0x47b7}, {3, 6, 2, 4, 0x44e2}, {3, 4, 6, 0, 0x4560}, {3, 11, 0, 7, 0x4697}, {4, 0, 0, 0, 0x1800}, {4, 5, 2, 3, 0x1875}, {4, 3, 1, 2, 0x181b}, {4, 2, 2, 0, 0x1822}, {4, 5, 0, 3, 0x1855}, {5, 0, 0, 0, 0xa00}, {5, 2, 0, 1, 0xa06}, {5, 1, 0, 1, 0xa05}, {5, 1, 0, 0, 0xa01}, {5, 2, 0, 1, 0xa06}, {6, 0, 0, 0, 0x900}, {6, 0, 0, 0, 0x900}, {6, 0, 0, 0, 0x900}, {6, 0, 0, 0, 0x900}, {6, 0, 0, 0, 0x900}};
        requireThickAddresses(thickVolume(TextureTileMode::kS64KBX, 1, 100, 60, 70, 7), 1, 2, 1179648, xorSx8, "SW_64KB_S_X 8 bpp 100x60x70, 7 levels");
        constexpr ElementAddress xorSx128[] = {{0, 0, 0, 0, 0x10000}, {0, 8, 4, 2, 0x18c80}, {0, 4, 1, 1, 0x11830}, {0, 3, 4, 0, 0x10a40}, {0, 8, 0, 2, 0x18480}, {1, 0, 0, 0, 0x8400}, {1, 3, 1, 0, 0x8660}, {1, 2, 0, 0, 0x8600}, {1, 1, 1, 0, 0x8460}, {1, 3, 0, 0, 0x8640}, {2, 0, 0, 0, 0x4400}, {2, 1, 0, 0, 0x4440}, {2, 1, 0, 0, 0x4440}, {2, 0, 0, 0, 0x4400}, {2, 1, 0, 0, 0x4440}, {3, 0, 0, 0, 0x1800}, {3, 0, 0, 0, 0x1800}, {3, 0, 0, 0, 0x1800}, {3, 0, 0, 0, 0x1800}, {3, 0, 0, 0, 0x1800}};
        requireThickAddresses(thickVolume(TextureTileMode::kS64KBX, 77, 9, 5, 3, 4), 16, 1, 131072, xorSx128, "SW_64KB_S_X 128 bpp 9x5x3, 4 levels");
        {
            const auto linear = DescribeSurface(thickVolume(TextureTileMode::kLinear, 1, 100, 60, 8, 4));
            constexpr std::uint64_t offsets[] = {0x3500u, 0x1700u, 0x800u, 0u};
            Require(!linear.thick && linear.layerBytes == 28928u && linear.guestBytes == 231424u, "linear 8 bpp 100x60x8, 4 levels: slice size differs from addrlib");
            for (std::uint32_t level = 0; level < 4u; ++level) Require(linear.mips[level].tiledOffset == offsets[level], "linear 8 bpp 100x60x8, 4 levels: mip " + std::to_string(level) + " offset differs from addrlib");
        }
        constexpr ElementAddress xorZx64[] = {{0, 0, 0, 0, 0x8400}, {0, 32, 19, 11, 0xbc350}, {0, 16, 6, 6, 0x69040}, {0, 11, 19, 0, 0xe778}, {0, 32, 0, 11, 0xb8100}, {1, 0, 0, 0, 0x400}, {1, 15, 9, 5, 0x52eb8}, {1, 8, 3, 3, 0x32950}, {1, 5, 9, 0, 0x598}, {1, 15, 0, 5, 0x52fa8}, {2, 0, 0, 0, 0x800}, {2, 7, 4, 2, 0x21ca8}, {2, 4, 1, 1, 0x10090}, {2, 2, 4, 0, 0x1820}, {2, 7, 0, 2, 0x20ca8}, {3, 0, 0, 0, 0x4200}, {3, 3, 1, 0, 0x4238}, {3, 2, 0, 0, 0x4220}, {3, 1, 1, 0, 0x4218}, {3, 3, 0, 0, 0x4228}, {4, 0, 0, 0, 0x200}, {4, 1, 0, 0, 0x208}, {4, 1, 0, 0, 0x208}, {4, 0, 0, 0, 0x200}, {4, 1, 0, 0, 0x208}, {5, 0, 0, 0, 0x2000}, {5, 0, 0, 0, 0x2000}, {5, 0, 0, 0, 0x2000}, {5, 0, 0, 0, 0x2000}, {5, 0, 0, 0, 0x2000}};
        requireSliceAddresses(thickVolume(TextureTileMode::kZ64KBX, 71, 33, 20, 12, 6), 8, 786432, xorZx64, "thin SW_64KB_Z_X 64 bpp 33x20x12, 6 levels");
        constexpr ElementAddress xorDx32[] = {{0, 0, 0, 0, 0x0}, {0, 63, 63, 15, 0x3f0fc}, {0, 47, 4, 9, 0x13134}, {0, 54, 3, 3, 0x19af8}, {0, 23, 39, 12, 0x2ba5c}, {0, 57, 14, 7, 0x1c6e4}};
        requireThickAddresses(thickVolume(TextureTileMode::kD64KBX, 56, 64, 64, 16, 1), 4, 1, 262144, xorDx32, "SW_64KB_D_X 32 bpp 64x64x16, 1 level");
        constexpr ElementAddress xorDx8[] = {{0, 0, 0, 0, 0x20000}, {0, 99, 59, 69, 0x112b9f}, {0, 15, 52, 41, 0xa1347}, {0, 86, 43, 67, 0x11637e}, {0, 87, 59, 38, 0xb61fb}, {1, 0, 0, 0, 0x10000}, {1, 49, 29, 34, 0x76d29}, {1, 11, 28, 6, 0x126a3}, {1, 8, 27, 2, 0x12238}, {1, 30, 6, 17, 0x1c756}, {2, 0, 0, 0, 0x800}, {2, 24, 14, 16, 0xee10}, {2, 8, 3, 12, 0x1998}, {2, 15, 5, 9, 0x1d4f}, {2, 8, 8, 11, 0x3824}, {3, 0, 0, 0, 0x200}, {3, 11, 6, 7, 0x7b7}, {3, 7, 3, 6, 0x2fb}, {3, 3, 5, 4, 0x68b}, {3, 7, 2, 0, 0x253}, {4, 0, 0, 0, 0x4200}, {4, 5, 2, 3, 0x4275}, {4, 0, 2, 1, 0x4214}, {4, 2, 1, 1, 0x420e}, {4, 0, 2, 0, 0x4210}, {5, 0, 0, 0, 0x2000}, {5, 2, 0, 1, 0x2006}, {5, 1, 0, 0, 0x2001}, {6, 0, 0, 0, 0x2500}};
        requireThickAddresses(thickVolume(TextureTileMode::kD64KBX, 1, 100, 60, 70, 7), 1, 2, 1179648, xorDx8, "SW_64KB_D_X 8 bpp 100x60x70, 7 levels");
        constexpr ElementAddress xorDx128[] = {{0, 0, 0, 0, 0x10000}, {0, 8, 4, 2, 0x1c180}, {0, 0, 2, 1, 0x10820}, {0, 2, 3, 0, 0x10a40}, {0, 8, 4, 1, 0x1c120}, {1, 0, 0, 0, 0x8100}, {1, 3, 1, 0, 0x8350}, {1, 1, 0, 0, 0x8110}, {1, 0, 1, 0, 0x8140}, {1, 2, 0, 0, 0x8300}, {2, 0, 0, 0, 0x100}, {2, 1, 0, 0, 0x110}, {3, 0, 0, 0, 0x1000}};
        requireThickAddresses(thickVolume(TextureTileMode::kD64KBX, 77, 9, 5, 3, 4), 16, 1, 131072, xorDx128, "SW_64KB_D_X 128 bpp 9x5x3, 4 levels");
    }

    {
        constexpr ElementAddress atD256B[] = {{0, 0, 0, 0, 0x300}, {0, 39, 19, 0, 0x81f}, {0, 20, 6, 0, 0x42c}, {0, 39, 0, 0, 0x507}, {0, 0, 19, 0, 0x618}, {1, 0, 0, 0, 0x100}, {1, 19, 9, 0, 0x293}, {1, 10, 3, 0, 0x15a}, {1, 19, 0, 0, 0x203}, {1, 0, 9, 0, 0x190}, {2, 0, 0, 0, 0x0}, {2, 9, 4, 0, 0x61}, {2, 5, 1, 0, 0x15}, {2, 9, 0, 0, 0x41}, {2, 0, 4, 0, 0x20}};
        requireThinAddresses(TextureTileMode::kD256B, 1, 40, 20, 3, 1, 2304, 2304, atD256B, "swizzle mode 2, 1 bytes, 40x20, 3 levels, 1 slices");
        constexpr ElementAddress atD4KB[] = {{0, 0, 0, 0, 0x6000}, {0, 99, 59, 0, 0x154b8}, {0, 50, 20, 0, 0xb920}, {0, 99, 0, 0, 0x9028}, {0, 0, 59, 0, 0x12490}, {1, 0, 0, 0, 0x2000}, {1, 49, 29, 0, 0x5d18}, {1, 25, 10, 0, 0x2e88}, {1, 49, 0, 0, 0x3808}, {1, 0, 29, 0, 0x4510}, {2, 0, 0, 0, 0x1000}, {2, 24, 14, 0, 0x1f80}, {2, 12, 5, 0, 0x1350}, {2, 24, 0, 0, 0x1a00}, {2, 0, 14, 0, 0x1580}, {3, 0, 0, 0, 0x800}, {3, 11, 6, 0, 0xba8}, {3, 6, 2, 0, 0x8e0}, {3, 11, 0, 0, 0xa28}, {3, 0, 6, 0, 0x980}, {4, 0, 0, 0, 0x600}, {4, 5, 2, 0, 0x6c8}, {4, 3, 1, 0, 0x638}, {4, 5, 0, 0, 0x648}, {4, 0, 2, 0, 0x680}, {5, 0, 0, 0, 0x500}, {5, 2, 0, 0, 0x520}, {5, 1, 0, 0, 0x508}, {5, 2, 0, 0, 0x520}, {5, 0, 0, 0, 0x500}, {6, 0, 0, 0, 0x400}, {6, 0, 0, 0, 0x400}, {6, 0, 0, 0, 0x400}, {6, 0, 0, 0, 0x400}, {6, 0, 0, 0, 0x400}};
        requireThinAddresses(TextureTileMode::kD4KB, 71, 100, 60, 7, 1, 90112, 90112, atD4KB, "swizzle mode 6, 8 bytes, 100x60, 7 levels, 1 slices");
        constexpr ElementAddress atD64KB[] = {{0, 0, 0, 0, 0x20000}, {0, 199, 149, 0, 0x584dc}, {0, 100, 50, 0, 0x2b4a0}, {0, 199, 0, 0, 0x3808c}, {0, 0, 149, 0, 0x40450}, {1, 0, 0, 0, 0x10000}, {1, 99, 74, 0, 0x1e12c}, {1, 50, 25, 0, 0x12d18}, {1, 99, 0, 0, 0x1a00c}, {1, 0, 74, 0, 0x14120}, {2, 0, 0, 0, 0x8000}, {2, 49, 36, 0, 0xb844}, {2, 25, 12, 0, 0x8b44}, {2, 49, 0, 0, 0xa804}, {2, 0, 36, 0, 0x9040}, {3, 0, 0, 0, 0x4000}, {3, 24, 17, 0, 0x4e10}, {3, 12, 6, 0, 0x42e0}, {3, 24, 0, 0, 0x4a00}, {3, 0, 17, 0, 0x4410}, {4, 0, 0, 0, 0x2000}, {4, 11, 8, 0, 0x230c}, {4, 6, 3, 0, 0x20b8}, {4, 11, 0, 0, 0x220c}, {4, 0, 8, 0, 0x2100}, {5, 0, 0, 0, 0x1000}, {5, 5, 3, 0, 0x10b4}, {5, 3, 1, 0, 0x101c}, {5, 5, 0, 0, 0x1084}, {5, 0, 3, 0, 0x1030}};
        requireThinAddresses(TextureTileMode::kD64KB, 56, 200, 150, 6, 1, 393216, 393216, atD64KB, "swizzle mode 10, 4 bytes, 200x150, 6 levels, 1 slices");
        constexpr ElementAddress atS64KBT[] = {{0, 0, 0, 0, 0x90000}, {0, 519, 259, 0, 0x1700bc}, {0, 260, 86, 0, 0xb46e0}, {0, 519, 0, 0, 0xd008c}, {0, 0, 259, 0, 0x130030}, {0, 0, 0, 1, 0x210000}, {0, 519, 259, 1, 0x2f00bc}, {0, 260, 86, 1, 0x2346e0}, {0, 519, 0, 1, 0x25008c}, {0, 0, 259, 1, 0x2b0030}, {0, 0, 0, 2, 0x390000}, {0, 519, 259, 2, 0x4700bc}, {0, 260, 86, 2, 0x3b46e0}, {0, 519, 0, 2, 0x3d008c}, {0, 0, 259, 2, 0x430030}, {1, 0, 0, 0, 0x30000}, {1, 259, 129, 0, 0x8001c}, {1, 130, 43, 0, 0x41938}, {1, 259, 0, 0, 0x5000c}, {1, 0, 129, 0, 0x60010}, {1, 0, 0, 1, 0x1b0000}, {1, 259, 129, 1, 0x20001c}, {1, 130, 43, 1, 0x1c1938}, {1, 259, 0, 1, 0x1d000c}, {1, 0, 129, 1, 0x1e0010}, {1, 0, 0, 2, 0x330000}, {1, 259, 129, 2, 0x38001c}, {1, 130, 43, 2, 0x341938}, {1, 259, 0, 2, 0x35000c}, {1, 0, 129, 2, 0x360010}, {2, 0, 0, 0, 0x10000}, {2, 129, 64, 0, 0x24204}, {2, 65, 21, 0, 0x18554}, {2, 129, 0, 0, 0x20004}, {2, 0, 64, 0, 0x14200}, {2, 0, 0, 1, 0x190000}, {2, 129, 64, 1, 0x1a4204}, {2, 65, 21, 1, 0x198554}, {2, 129, 0, 1, 0x1a0004}, {2, 0, 64, 1, 0x194200}, {2, 0, 0, 2, 0x310000}, {2, 129, 64, 2, 0x324204}, {2, 65, 21, 2, 0x318554}, {2, 129, 0, 2, 0x320004}, {2, 0, 64, 2, 0x314200}, {3, 0, 0, 0, 0x0}, {3, 64, 31, 0, 0x8470}, {3, 32, 10, 0, 0x2520}, {3, 64, 0, 0, 0x8100}, {3, 0, 31, 0, 0x570}, {3, 0, 0, 1, 0x180000}, {3, 64, 31, 1, 0x188470}, {3, 32, 10, 1, 0x182520}, {3, 64, 0, 1, 0x188100}, {3, 0, 31, 1, 0x180570}, {3, 0, 0, 2, 0x300000}, {3, 64, 31, 2, 0x308470}, {3, 32, 10, 2, 0x302520}, {3, 64, 0, 2, 0x308100}, {3, 0, 31, 2, 0x300570}};
        requireThinAddresses(TextureTileMode::kS64KBT, 56, 520, 260, 4, 3, 4718592, 1572864, atS64KBT, "swizzle mode 17, 4 bytes, 520x260, 4 levels, 3 slices");
        constexpr ElementAddress atD64KBT[] = {{0, 0, 0, 0, 0x10000}, {0, 63, 39, 0, 0x1ecf0}, {0, 32, 13, 0, 0x18420}, {0, 63, 0, 0, 0x1af50}, {0, 0, 39, 0, 0x143a0}, {0, 0, 0, 1, 0x30000}, {0, 63, 39, 1, 0x3ecf0}, {0, 32, 13, 1, 0x38420}, {0, 63, 0, 1, 0x3af50}, {0, 0, 39, 1, 0x343a0}, {1, 0, 0, 0, 0x8100}, {1, 31, 19, 0, 0xb7f0}, {1, 16, 6, 0, 0xa480}, {1, 31, 0, 0, 0xaf50}, {1, 0, 19, 0, 0x99a0}, {1, 0, 0, 1, 0x28100}, {1, 31, 19, 1, 0x2b7f0}, {1, 16, 6, 1, 0x2a480}, {1, 31, 0, 1, 0x2af50}, {1, 0, 19, 1, 0x299a0}, {2, 0, 0, 0, 0x4200}, {2, 15, 9, 0, 0x4c70}, {2, 8, 3, 0, 0x4aa0}, {2, 15, 0, 0, 0x4850}, {2, 0, 9, 0, 0x4620}, {2, 0, 0, 1, 0x24200}, {2, 15, 9, 1, 0x24c70}, {2, 8, 3, 1, 0x24aa0}, {2, 15, 0, 1, 0x24850}, {2, 0, 9, 1, 0x24620}, {3, 0, 0, 0, 0x2400}, {3, 7, 4, 0, 0x2750}, {3, 4, 1, 0, 0x2620}, {3, 7, 0, 0, 0x2650}, {3, 0, 4, 0, 0x2500}, {3, 0, 0, 1, 0x22400}, {3, 7, 4, 1, 0x22750}, {3, 4, 1, 1, 0x22620}, {3, 7, 0, 1, 0x22650}, {3, 0, 4, 1, 0x22500}, {4, 0, 0, 0, 0x1800}, {4, 3, 1, 0, 0x1870}, {4, 2, 0, 0, 0x1840}, {4, 3, 0, 0, 0x1850}, {4, 0, 1, 0, 0x1820}, {4, 0, 0, 1, 0x21800}, {4, 3, 1, 1, 0x21870}, {4, 2, 0, 1, 0x21840}, {4, 3, 0, 1, 0x21850}, {4, 0, 1, 1, 0x21820}};
        requireThinAddresses(TextureTileMode::kD64KBT, 77, 64, 40, 5, 2, 262144, 131072, atD64KBT, "swizzle mode 18, 16 bytes, 64x40, 5 levels, 2 slices");
        constexpr ElementAddress atS4KBX[] = {{0, 0, 0, 0, 0x2000}, {0, 99, 69, 0, 0x5453}, {0, 50, 23, 0, 0x2b72}, {0, 99, 0, 0, 0x3c03}, {0, 0, 69, 0, 0x4850}, {0, 0, 0, 1, 0x8800}, {0, 99, 69, 1, 0xbc53}, {0, 50, 23, 1, 0x8372}, {0, 99, 0, 1, 0x9403}, {0, 0, 69, 1, 0xa050}, {0, 0, 0, 2, 0xe400}, {0, 99, 69, 2, 0x11053}, {0, 50, 23, 2, 0xef72}, {0, 99, 0, 2, 0xf803}, {0, 0, 69, 2, 0x10c50}, {1, 0, 0, 0, 0x1000}, {1, 49, 34, 0, 0x1e21}, {1, 25, 11, 0, 0x12b9}, {1, 49, 0, 0, 0x1a01}, {1, 0, 34, 0, 0x1420}, {1, 0, 0, 1, 0x7800}, {1, 49, 34, 1, 0x7621}, {1, 25, 11, 1, 0x7ab9}, {1, 49, 0, 1, 0x7201}, {1, 0, 34, 1, 0x7c20}, {1, 0, 0, 2, 0xd400}, {1, 49, 34, 2, 0xda21}, {1, 25, 11, 2, 0xd6b9}, {1, 49, 0, 2, 0xde01}, {1, 0, 34, 2, 0xd020}, {2, 0, 0, 0, 0x800}, {2, 24, 16, 0, 0xb08}, {2, 12, 5, 0, 0x85c}, {2, 24, 0, 0, 0xa08}, {2, 0, 16, 0, 0x900}, {2, 0, 0, 1, 0x6000}, {2, 24, 16, 1, 0x6308}, {2, 12, 5, 1, 0x605c}, {2, 24, 0, 1, 0x6208}, {2, 0, 16, 1, 0x6100}, {2, 0, 0, 2, 0xcc00}, {2, 24, 16, 2, 0xcf08}, {2, 12, 5, 2, 0xcc5c}, {2, 24, 0, 2, 0xce08}, {2, 0, 16, 2, 0xcd00}, {3, 0, 0, 0, 0x600}, {3, 11, 7, 0, 0x67b}, {3, 6, 2, 0, 0x626}, {3, 11, 0, 0, 0x60b}, {3, 0, 7, 0, 0x670}, {3, 0, 0, 1, 0x6e00}, {3, 11, 7, 1, 0x6e7b}, {3, 6, 2, 1, 0x6e26}, {3, 11, 0, 1, 0x6e0b}, {3, 0, 7, 1, 0x6e70}, {3, 0, 0, 2, 0xc200}, {3, 11, 7, 2, 0xc27b}, {3, 6, 2, 2, 0xc226}, {3, 11, 0, 2, 0xc20b}, {3, 0, 7, 2, 0xc270}, {4, 0, 0, 0, 0x500}, {4, 5, 3, 0, 0x535}, {4, 3, 1, 0, 0x513}, {4, 5, 0, 0, 0x505}, {4, 0, 3, 0, 0x530}, {4, 0, 0, 1, 0x6d00}, {4, 5, 3, 1, 0x6d35}, {4, 3, 1, 1, 0x6d13}, {4, 5, 0, 1, 0x6d05}, {4, 0, 3, 1, 0x6d30}, {4, 0, 0, 2, 0xc100}, {4, 5, 3, 2, 0xc135}, {4, 3, 1, 2, 0xc113}, {4, 5, 0, 2, 0xc105}, {4, 0, 3, 2, 0xc130}, {5, 0, 0, 0, 0x400}, {5, 2, 1, 0, 0x412}, {5, 1, 0, 0, 0x401}, {5, 2, 0, 0, 0x402}, {5, 0, 1, 0, 0x410}, {5, 0, 0, 1, 0x6c00}, {5, 2, 1, 1, 0x6c12}, {5, 1, 0, 1, 0x6c01}, {5, 2, 0, 1, 0x6c02}, {5, 0, 1, 1, 0x6c10}, {5, 0, 0, 2, 0xc000}, {5, 2, 1, 2, 0xc012}, {5, 1, 0, 2, 0xc001}, {5, 2, 0, 2, 0xc002}, {5, 0, 1, 2, 0xc010}};
        requireThinAddresses(TextureTileMode::kS4KBX, 1, 100, 70, 6, 3, 73728, 24576, atS4KBX, "swizzle mode 21, 1 bytes, 100x70, 6 levels, 3 slices");
        constexpr ElementAddress atD4KBX[] = {{0, 0, 0, 0, 0x2000}, {0, 32, 19, 0, 0x3030}, {0, 16, 6, 0, 0x2860}, {0, 32, 0, 0, 0x3400}, {0, 0, 19, 0, 0x2430}, {0, 0, 0, 1, 0x6800}, {0, 32, 19, 1, 0x7830}, {0, 16, 6, 1, 0x6060}, {0, 32, 0, 1, 0x7c00}, {0, 0, 19, 1, 0x6c30}, {1, 0, 0, 0, 0x1000}, {1, 15, 9, 0, 0x139c}, {1, 8, 3, 0, 0x1230}, {1, 15, 0, 0, 0x128c}, {1, 0, 9, 0, 0x1110}, {1, 0, 0, 1, 0x5800}, {1, 15, 9, 1, 0x5b9c}, {1, 8, 3, 1, 0x5a30}, {1, 15, 0, 1, 0x5a8c}, {1, 0, 9, 1, 0x5910}, {2, 0, 0, 0, 0x800}, {2, 7, 4, 0, 0x8cc}, {2, 4, 1, 0, 0x890}, {2, 7, 0, 0, 0x88c}, {2, 0, 4, 0, 0x840}, {2, 0, 0, 1, 0x4000}, {2, 7, 4, 1, 0x40cc}, {2, 4, 1, 1, 0x4090}, {2, 7, 0, 1, 0x408c}, {2, 0, 4, 1, 0x4040}, {3, 0, 0, 0, 0x600}, {3, 3, 1, 0, 0x61c}, {3, 2, 0, 0, 0x608}, {3, 3, 0, 0, 0x60c}, {3, 0, 1, 0, 0x610}, {3, 0, 0, 1, 0x4e00}, {3, 3, 1, 1, 0x4e1c}, {3, 2, 0, 1, 0x4e08}, {3, 3, 0, 1, 0x4e0c}, {3, 0, 1, 1, 0x4e10}};
        requireThinAddresses(TextureTileMode::kD4KBX, 56, 33, 20, 4, 2, 32768, 16384, atD4KBX, "swizzle mode 22, 4 bytes, 33x20, 4 levels, 2 slices");
        constexpr ElementAddress atZ64KBX8[] = {{0, 0, 0, 0, 0x20000}, {1, 0, 0, 0, 0x10000}};
        requireThinAddresses(TextureTileMode::kZ64KBX, 1, 256, 256, 9, 1, 196608, 196608, atZ64KBX8, "swizzle mode 24, 1 bytes, 256x256, 9 levels, 1 slices");
        constexpr ElementAddress atZ64KBX16[] = {{0, 0, 0, 0, 0x10000}};
        requireThinAddresses(TextureTileMode::kZ64KBX, 7, 128, 128, 8, 1, 131072, 131072, atZ64KBX16, "swizzle mode 24, 2 bytes, 128x128, 8 levels, 1 slices");
    }

    {
        // CoveredMipBytes against the XOR address equations: every element slot of a covered range
        // holds exactly one element of the mip, and every tile block left out holds a slot no
        // element does (the bytes a write-back must keep).
        constexpr std::array<TextureTileMode, 4> modes{TextureTileMode::kZ64KBX, TextureTileMode::kS64KBX, TextureTileMode::kD64KBX, TextureTileMode::kR64KBX};
        constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 6> sizes{{{200, 150}, {1920, 1080}, {2432, 1368}, {960, 540}, {256, 128}, {300, 1}}};
        for (const auto mode : modes) {
            for (std::uint32_t bytesPerElement = 1; bytesPerElement <= 16; bytesPerElement *= 2) {
                const auto* equation = FindTextureSwizzleEquation(XorSwizzleMode(mode), bytesPerElement);
                Require(equation != nullptr, "missing XOR swizzle equation");
                const auto block = ThinBlockLayout(mode, bytesPerElement);
                for (const auto& [width, height] : sizes) {
                    if (static_cast<std::uint64_t>(width) * height > (1u << 20) && mode != TextureTileMode::kR64KBX) continue;
                    const auto what = "XOR mode " + std::to_string(XorSwizzleMode(mode)) + ", " + std::to_string(bytesPerElement) + " bytes, " + std::to_string(width) + "x" + std::to_string(height);
                    for (const auto& mip : ComputeElementMipLayout(mode, bytesPerElement, width, height, 3)) {
                        const auto covered = CoveredMipBytes(mode, bytesPerElement, mip);
                        if (mip.tail) {
                            Require(covered.empty(), what + ": a tail mip has covered bytes");
                            continue;
                        }
                        std::vector<std::uint8_t> held(static_cast<std::size_t>(mip.tiledSize / bytesPerElement), 0);
                        for (std::uint32_t y = 0; y < mip.height; ++y) {
                            for (std::uint32_t x = 0; x < mip.width; ++x) {
                                const auto offset = (static_cast<std::uint64_t>(y / block[2]) * mip.blocksPerRow + x / block[1]) * block[0] + equationOffset(*equation, x, y, 0);
                                if (offset % bytesPerElement != 0 || offset >= mip.tiledSize) Require(false, what + ": an element lies outside the mip");
                                held[static_cast<std::size_t>(offset / bytesPerElement)] += 1;
                            }
                        }
                        std::vector<bool> inCovered(static_cast<std::size_t>(mip.tiledSize / block[0]), false);
                        std::uint64_t previous = 0;
                        for (const auto& [begin, end] : covered) {
                            if (begin < previous || begin >= end || end > mip.tiledSize || begin % block[0] != 0 || end % block[0] != 0) Require(false, what + ": covered ranges are not ascending whole blocks");
                            previous = end;
                            for (auto slot = begin / bytesPerElement; slot < end / bytesPerElement; ++slot) if (held[static_cast<std::size_t>(slot)] != 1) Require(false, what + ": a covered byte holds no element or several");
                            for (auto at = begin; at < end; at += block[0]) inCovered[static_cast<std::size_t>(at / block[0])] = true;
                        }
                        for (std::size_t index = 0; index < inCovered.size(); ++index) {
                            if (inCovered[index]) continue;
                            const auto first = index * block[0] / bytesPerElement;
                            const auto last = (index + 1) * block[0] / bytesPerElement;
                            if (std::none_of(held.begin() + static_cast<std::ptrdiff_t>(first), held.begin() + static_cast<std::ptrdiff_t>(last), [](std::uint8_t count) { return count == 0; })) Require(false, what + ": a block every byte of which holds an element is left out");
                        }
                    }
                }
            }
        }
        const auto linear = ComputeElementMipLayout(TextureTileMode::kLinear, 4, 200, 3, 1).front();
        const auto rows = CoveredMipBytes(TextureTileMode::kLinear, 4, linear);
        Require(linear.pitchBytes > 800 && rows.size() == 3 && rows[1].first == linear.pitchBytes && rows[1].second == linear.pitchBytes + 800, "linear covered bytes are not the rows without their pitch padding");
        const auto dense = ComputeElementMipLayout(TextureTileMode::kLinear, 4, 256, 3, 1).front();
        Require(dense.pitchBytes == 1024 && CoveredMipBytes(TextureTileMode::kLinear, 4, dense) == std::vector<std::pair<std::uint64_t, std::uint64_t>>{{0, 3072}}, "linear rows without padding are not one range");
    }

    {
        constexpr TextureSwizzleEquation standard64KB{9u, 4u, {0u, 0u, 0x1u, 0x2u, 0x1000u, 0x2000u, 0x4000u, 0x4u, 0x8000u, 0x8u, 0x10000u, 0x10u, 0x20000u, 0x20u, 0x40000u, 0x40u}};
        constexpr std::array<TextureTileMode, 10> modes{TextureTileMode::kStandard64KB, TextureTileMode::kZ64KBX, TextureTileMode::kS64KBX, TextureTileMode::kD64KBX, TextureTileMode::kR64KBX, TextureTileMode::kS64KBT, TextureTileMode::kD64KB, TextureTileMode::kS4KBX, TextureTileMode::kD4KB, TextureTileMode::kD256B};
        constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 5> sizes{{{80, 68}, {200, 150}, {300, 1}, {256, 128}, {129, 64}}};
        std::size_t partial = 0;
        for (const auto mode : modes) {
            for (std::uint32_t bytesPerElement = 1; bytesPerElement <= 16; bytesPerElement *= 2) {
                const bool standard = mode == TextureTileMode::kStandard64KB;
                if (standard && bytesPerElement != standard64KB.elementBytes) continue;
                const auto* equation = standard ? &standard64KB : FindTextureSwizzleEquation(EquationSwizzleMode(mode), bytesPerElement);
                if (equation == nullptr) continue;
                const auto block = ThinBlockLayout(mode, bytesPerElement);
                const auto pipeBankXor = XorSwizzleMode(mode) != 0u ? 0x5a00u & (block[0] - 256u) : 0u;
                for (const auto& [width, height] : sizes) {
                    for (const auto& mip : ComputeElementMipLayout(mode, bytesPerElement, width, height, 3)) {
                        for (const std::uint32_t slice : {0u, 1u, 6u}) {
                            const auto what = "swizzle mode " + std::to_string(standard ? 9u : EquationSwizzleMode(mode)) + ", " + std::to_string(bytesPerElement) + " bytes, a " + std::to_string(mip.width) + "x" + std::to_string(mip.height) + " level of slice " + std::to_string(slice);
                            const auto elements = PartlyCoveredBlockElements(mode, bytesPerElement, mip, slice, pipeBankXor);
                            if (mip.tail) {
                                Require(elements.empty(), what + ": a tail level has partly covered blocks");
                                continue;
                            }
                            std::vector<bool> held(static_cast<std::size_t>(mip.tiledSize / bytesPerElement), false);
                            std::vector<bool> reached(static_cast<std::size_t>(mip.tiledSize / block[0]), false);
                            for (std::uint32_t y = 0; y < mip.height; ++y) {
                                for (std::uint32_t x = 0; x < mip.width; ++x) {
                                    const auto tile = static_cast<std::uint64_t>(y / block[2]) * mip.blocksPerRow + x / block[1];
                                    held[static_cast<std::size_t>((tile * block[0] + (equationOffset(*equation, x, y, slice) ^ pipeBankXor)) / bytesPerElement)] = true;
                                    reached[static_cast<std::size_t>(tile)] = true;
                                }
                            }
                            for (const auto& [begin, end] : CoveredMipBytes(mode, bytesPerElement, mip)) {
                                for (auto at = begin; at < end; at += block[0]) reached[static_cast<std::size_t>(at / block[0])] = false;
                            }
                            for (const auto element : elements) {
                                if (element % bytesPerElement != 0 || element >= mip.tiledSize || !held[static_cast<std::size_t>(element / bytesPerElement)]) Require(false, what + ": a partly covered block names bytes no element holds");
                                if (!reached[static_cast<std::size_t>(element / block[0])]) Require(false, what + ": a block is whole, untouched or named twice");
                                reached[static_cast<std::size_t>(element / block[0])] = false;
                            }
                            Require(std::ranges::find(reached, true) == reached.end(), what + ": a partly covered block names no element");
                            partial += elements.size();
                        }
                    }
                }
            }
        }
        Require(partial != 0, "no level has a partly covered block");
        const auto linear = ComputeElementMipLayout(TextureTileMode::kLinear, 4, 200, 3, 1).front();
        Require(PartlyCoveredBlockElements(TextureTileMode::kLinear, 4, linear, 0, 0).empty(), "a linear level has partly covered blocks");
        const auto gcn = ComputeGcnMipLayout(TextureTileMode::kGcnThin2D, 20, 80, 68, 128, false, 1).front();
        Require(PartlyCoveredBlockElements(TextureTileMode::kGcnThin2D, 4, gcn, 0, 0).empty(), "a PS4 level has partly covered blocks");
    }

    {
        const auto* equation = FindTextureSwizzleEquation(XorSwizzleMode(TextureTileMode::kZ64KBX), 4u);
        Require(equation != nullptr, "missing the 64KB Z_X swizzle equation of 4-byte elements");
        for (const auto mask : equation->bits) Require((mask & 0x00f80f80u) == 0u, "a 64KB Z_X address bit of a 4-byte element reads x or y bits past one 128x128 tile");
        GuestTextureResource plane{};
        plane.width = 3840;
        plane.height = 2160;
        plane.mipCount = 1;
        plane.tileMode = TextureTileMode::kZ64KBX;
        plane.dimension = TextureDimension::k2D;
        plane.format = 22;
        const auto geometry = DescribeSurface(plane);
        const auto& mip = geometry.mips.front();
        const auto block = ThinBlockLayout(TextureTileMode::kZ64KBX, 4u);
        Require(block[0] == 65536u && block[1] == 128u && block[2] == 128u, "a 64KB Z_X tile of 4-byte elements is not 128x128");
        Require(!mip.tail && mip.tiledOffset == 0u && mip.blocksPerRow == 30u && geometry.guestBytes == 510ull * 65536ull, "a 3840x2160 D32 Z_X plane is not 30x17 tiles");
        const std::array<std::pair<std::uint32_t, std::uint32_t>, 8> samples{{{0, 0}, {127, 127}, {128, 0}, {3839, 0}, {0, 128}, {1000, 700}, {2047, 1151}, {3839, 2159}}};
        for (const auto& [x, y] : samples) {
            const auto offset = mip.tiledOffset + (static_cast<std::uint64_t>(y / block[2]) * mip.blocksPerRow + x / block[1]) * block[0] + equationOffset(*equation, x, y, 0);
            Require(offset / 65536u == static_cast<std::uint64_t>(y >> 7u) * 30u + (x >> 7u), "element (" + std::to_string(x) + ", " + std::to_string(y) + ") of a 3840x2160 D32 Z_X plane lies outside the 64 KiB unit of its 128x128 tile");
        }
    }

    reject([] { ComputeSurfaceSize({}, 1); }, "empty mip chain");
    reject([] { ComputeSurfaceSize(ComputeMipLayout(TextureTileMode::kLinear, 1, 4, 4, 1), 0); }, "zero array layers");

    {
        GuestTextureResource array{};
        array.baseAddress = 0x10000000ull;
        array.width = 3328;
        array.height = 1872;
        array.format = 1;
        array.mipCount = 2;
        array.dimension = TextureDimension::k2DArray;
        array.tileMode = TextureTileMode::kR64KBX;
        array.depthOrLastArray = 1536;
        array.baseArray = 1536;
        const auto layerBytes = DescribeSurface(array).layerBytes;
        const auto window = ViewedArrayWindow(array, false);
        Require(window.baseAddress == array.baseAddress + 1536ull * layerBytes && window.depthOrLastArray == 0 && window.baseArray == 0, "a sampled view of one slice at 1536 of an R_X array must start at that slice");
        Require(DescribeSurface(window).layerBytes == layerBytes && DescribeSurface(window).layers == 1, "a sampled array window must keep the slice layout");

        auto unaligned = array;
        unaligned.baseArray = 1530;
        const auto mixed = ViewedArrayWindow(unaligned, false);
        Require(mixed.baseAddress == array.baseAddress + 1520ull * layerBytes && mixed.baseArray == 10 && mixed.depthOrLastArray == 16, "an R_X view at a slice the swizzle mixes in must start its window at the last slice before it with those bits clear");
        auto low = array;
        low.baseArray = 9;
        Require(ViewedArrayWindow(low, false).baseAddress == array.baseAddress, "an R_X view below the first slice with those bits clear keeps the whole array");

        auto plain = array;
        plain.tileMode = TextureTileMode::kStandard64KB;
        plain.baseArray = 1530;
        Require(ViewedArrayWindow(plain, false).baseAddress == array.baseAddress + 1530ull * DescribeSurface(plain).layerBytes && ViewedArrayWindow(plain, false).depthOrLastArray == 6, "a non-XOR window may start at any slice");

        auto fromZero = array;
        fromZero.baseArray = 0;
        Require(ViewedArrayWindow(fromZero, false).baseAddress == array.baseAddress && ViewedArrayWindow(fromZero, false).depthOrLastArray == 1536, "a view from slice 0 keeps its descriptor");

        GuestTextureResource levels{};
        levels.baseAddress = 0x40000000ull;
        levels.width = 16u;
        levels.height = 16u;
        levels.depthOrLastArray = 2u;
        levels.baseArray = 1u;
        levels.mipCount = 3u;
        levels.lastLevel = 2u;
        levels.tileMode = TextureTileMode::kGcnThin1D;
        levels.dimension = TextureDimension::k2DArray;
        levels.format = 20u;
        levels.gcnPitch = 16u;
        Require(DescribeSurface(levels).levelMajor && ViewedArrayWindow(levels, false).baseAddress == levels.baseAddress && ViewedArrayWindow(levels, false).baseArray == 1u && ViewedArrayWindow(levels, false).depthOrLastArray == 2u, "a view past slice 0 of a PS4 array stored level by level keeps its descriptor");
        levels.mipCount = 1u;
        levels.lastLevel = 0u;
        Require(!DescribeSurface(levels).levelMajor && ViewedArrayWindow(levels, false).baseAddress == levels.baseAddress + DescribeSurface(levels).layerBytes && ViewedArrayWindow(levels, false).depthOrLastArray == 1u, "a view past slice 0 of a single-level PS4 array starts at its slice");
        auto banked = levels;
        banked.tileMode = TextureTileMode::kGcnThin2D;
        banked.width = GcnTiling(banked.tileMode, 4u).blockWidth * 4u;
        banked.height = GcnTiling(banked.tileMode, 4u).blockHeight * 4u;
        banked.gcnPitch = banked.width;
        banked.depthOrLastArray = 5u;
        Require(!DescribeSurface(banked).levelMajor && GcnLayerBankXor(GcnTiling(banked.tileMode, 4u), 1u) != 0u && ViewedArrayWindow(banked, false).baseAddress == banked.baseAddress && ViewedArrayWindow(banked, false).baseArray == 1u && ViewedArrayWindow(banked, false).depthOrLastArray == 5u, "a view past slice 0 of a PS4 macro-tiled array, whose slices take their bank XOR from their index, keeps its descriptor");

        auto compressed = array;
        compressed.dccAddress = 0x20000000ull;
        Require(ViewedArrayWindow(compressed, false).baseAddress == array.baseAddress, "a view with DCC metadata keeps its descriptor");
        const auto stored = ViewedArrayWindow(compressed, true);
        Require(stored.baseAddress == window.baseAddress && stored.depthOrLastArray == 0 && stored.baseArray == 0 && stored.dccAddress == 0, "a view whose DCC keys read as stored is cut to its slices without metadata");
        auto compressedFromZero = compressed;
        compressedFromZero.baseArray = 0;
        Require(ViewedArrayWindow(compressedFromZero, true).baseAddress == array.baseAddress && ViewedArrayWindow(compressedFromZero, true).dccAddress == compressed.dccAddress, "a view with DCC metadata from slice 0 keeps its descriptor");

        GuestTextureResource cube{};
        cube.baseAddress = 0x30000000ull;
        cube.width = 256;
        cube.height = 256;
        cube.format = 71;
        cube.mipCount = 1;
        cube.dimension = TextureDimension::kCube;
        cube.tileMode = TextureTileMode::kStandard4KB;
        cube.depthOrLastArray = 7232;
        cube.baseArray = 7227;
        const auto faces = ViewedArrayWindow(cube, false);
        Require(faces.baseAddress == cube.baseAddress + 7227ull * DescribeSurface(cube).layerBytes && faces.depthOrLastArray == 5 && faces.baseArray == 0 && faces.dimension == TextureDimension::kCube, "a cube view of six faces at 7227 must start at its first face");

        auto compressedVolume = cube;
        compressedVolume.dimension = TextureDimension::k3D;
        compressedVolume.baseArray = 0;
        compressedVolume.dccAddress = 0x20000000ull;
        Require(ViewedArrayWindow(compressedVolume, true).dccAddress == compressedVolume.dccAddress, "a volume with DCC metadata keeps its descriptor");

        auto volume = cube;
        volume.dimension = TextureDimension::k3D;
        volume.baseArray = 0;
        Require(ViewedArrayWindow(volume, false).baseAddress == cube.baseAddress, "a volume keeps its descriptor");
    }

    {
        const std::array<std::uint32_t, 8> words{0x027c0000u, 0xc1600000u, 0x00ffc0ffu, 0xd1800924u, 0x027cc27cu, 0xc1400000u, 0x00704018u, 0x91b00204u};
        const auto view = DecodeTextureResource(words);
        Require(view.baseAddress == 0x27c000000ull && view.dccAddress == 0x91b002040000ull && view.dimension == TextureDimension::k2DArray && view.baseArray == 636 && view.depthOrLastArray == 636 && view.width == 1024 && view.height == 1024 && view.format == 22, "the title's DCC array view decodes to slice 636 of 637");
        const auto whole = DescribeSurface(view);
        Require(whole.guestBytes == 2671771648ull, "the uncut DCC array view covers all 637 slices (" + std::to_string(whole.guestBytes) + " bytes)");
        Require(TextureClearKeys(view, whole.guestBytes) == DccKeys::Uncompressed, "unreadable DCC keys of the uncut view read the texels as stored");
        Require(ViewedArrayWindow(view, false).baseAddress == view.baseAddress, "a DCC view whose keys are not known to read as stored keeps its descriptor");
        const auto window = ViewedArrayWindow(view, true);
        const auto cut = DescribeSurface(window);
        Require(window.baseAddress == view.baseAddress + whole.GuestLayerOffset(624) && window.dccAddress == 0 && window.baseArray == 12 && window.depthOrLastArray == 12, "the window of a stored-keys DCC view starts at the slice-swizzle boundary below its slice without metadata");
        Require(cut.layers == 13 && cut.layerBytes == whole.layerBytes && window.baseAddress + cut.guestBytes == view.baseAddress + whole.guestBytes, "the window covers slices 624..636 (" + std::to_string(cut.guestBytes) + " bytes)");
        for (std::uint32_t slice = 0; slice < cut.layers; ++slice) Require(window.baseAddress + cut.GuestLayerOffset(slice) == view.baseAddress + whole.GuestLayerOffset(624 + slice), "a window slice lies where the uncut surface keeps it");
        const auto* equation = FindTextureSwizzleEquation(XorSwizzleMode(view.tileMode), 4);
        const auto block = ThinBlockLayout(view.tileMode, 4);
        Require(equation != nullptr && whole.mips.size() == 1 && !whole.mips[0].tail, "the title's DCC array is one untailed Z_X level");
        const auto texel = [&](const GuestTextureResource& surface, const SurfaceGeometry& geometry, std::uint32_t x, std::uint32_t y, std::uint32_t slice) {
            const auto& mip = geometry.mips[0];
            return surface.baseAddress + geometry.GuestLayerOffset(slice) + mip.tiledOffset + (static_cast<std::uint64_t>(y / block[2]) * mip.blocksPerRow + x / block[1]) * block[0] + equationOffset(*equation, x, y, slice);
        };
        for (std::uint32_t y = 0; y < 1024; y += 7) {
            for (std::uint32_t x = 0; x < 1024; x += 5) Require(texel(window, cut, x, y, window.baseArray) == texel(view, whole, x, y, view.baseArray), "a texel of the viewed slice detiles from the same guest byte in the window as in the uncut surface");
        }
        Require(TextureClearKeys(window, cut.guestBytes) == DccKeys::Uncompressed, "the window reads its texels as stored, as the uncut view does");
    }

    {
        GuestTextureResource array{};
        array.baseAddress = 0x10000000ull;
        array.width = 16;
        array.height = 16;
        array.depthOrLastArray = 3200;
        array.baseArray = 1536;
        array.mipCount = 2;
        array.tileMode = TextureTileMode::kStandard64KB;
        array.dimension = TextureDimension::k2DArray;
        array.format = 56;
        const auto geometry = DescribeSurface(array);
        const auto window = ArrayLayerWindow(array, 2048);
        Require(window.baseAddress == array.baseAddress + 1536ull * geometry.layerBytes, "a storage view past maxImageArrayLayers must start at its first viewed slice");
        Require(window.baseArray == 0 && window.depthOrLastArray == 1664, "a storage view past maxImageArrayLayers must hold exactly its viewed slices");
        Require(DescribeSurface(window).layerBytes == geometry.layerBytes && DescribeSurface(window).mips[1].tiledOffset == geometry.mips[1].tiledOffset, "a viewed slice must keep the layout of the whole array's slice");

        auto fitting = array;
        fitting.depthOrLastArray = 2047;
        const auto kept = ArrayLayerWindow(fitting, 2048);
        Require(kept.baseAddress == fitting.baseAddress && kept.baseArray == fitting.baseArray && kept.depthOrLastArray == fitting.depthOrLastArray, "an array within maxImageArrayLayers must keep its descriptor");

        auto linear = array;
        linear.tileMode = TextureTileMode::kLinear;
        Require(ArrayLayerWindow(linear, 2048).baseAddress == linear.baseAddress + 1536ull * DescribeSurface(linear).layerBytes, "a linear storage view past maxImageArrayLayers must start at its first viewed slice");

        auto wide = array;
        wide.baseArray = 1000;
        reject([&] { static_cast<void>(ArrayLayerWindow(wide, 2048)); }, "more array slices than maxImageArrayLayers");
        auto xorSwizzle = array;
        xorSwizzle.tileMode = TextureTileMode::kR64KBX;
        reject([&] { static_cast<void>(ArrayLayerWindow(xorSwizzle, 2048)); }, "depends on the slice");
        auto volume = array;
        volume.dimension = TextureDimension::k3D;
        Require(ArrayLayerWindow(volume, 2048).baseAddress == volume.baseAddress && ArrayLayerWindow(volume, 2048).depthOrLastArray == volume.depthOrLastArray, "a volume deeper than maxImageArrayLayers is not an array and keeps its descriptor");
        auto flat = array;
        flat.dimension = TextureDimension::k2D;
        Require(ArrayLayerWindow(flat, 2048).baseAddress == flat.baseAddress && ArrayLayerWindow(flat, 2048).depthOrLastArray == flat.depthOrLastArray, "a 2D image is one layer whatever its last array field holds and keeps its descriptor");
        auto cube = array;
        cube.dimension = TextureDimension::kCube;
        reject([&] { static_cast<void>(ArrayLayerWindow(cube, 2048)); }, "not a 1D or 2D array");
    }
    {
        GuestTextureResource array{};
        array.baseAddress = 0x100000;
        array.width = 256;
        array.height = 1;
        array.depthOrLastArray = 5119;
        array.baseArray = 0;
        array.mipCount = 1;
        array.allocatedMipCount = 1;
        array.dimension = TextureDimension::k1DArray;
        array.tileMode = TextureTileMode::kLinear;
        array.format = 1;
        const auto layerBytes = DescribeSurface(array).layerBytes;
        auto flat = array;
        FlattenLargeOneDimensionalArray(flat, 8192u);
        Require(flat.dimension == TextureDimension::k2D && flat.width == 256 && flat.height == 5120 && flat.depthOrLastArray == 0 && flat.baseArray == 0 && flat.baseAddress == array.baseAddress, "a 1D array past maxImageArrayLayers flattens to a 2D image of its layers");
        auto window = array;
        window.baseArray = 1000;
        FlattenLargeOneDimensionalArray(window, 8192u);
        Require(window.baseAddress == array.baseAddress + 1000ull * layerBytes && window.height == 4120 && window.depthOrLastArray == 0 && window.baseArray == 0 && window.dimension == TextureDimension::k2D, "a windowed 1D array past maxImageArrayLayers flattens from its first viewed layer");
    }

}

void RunTextureTilingMessageTests() {
#ifdef APS5_AGC_ALLOCATION_COUNT
    const auto count = [](auto&& action) {
        BeginAllocationCount_nid_no_patch();
        action();
        return EndAllocationCount_nid_no_patch();
    };
    const auto mipLayout = count([] { static_cast<void>(ComputeGcnMipLayout(TextureTileMode::kGcnThin1D, 14u, 212u, 35u, 224u, false, 1u)); });
    Require(mipLayout == 1, "a valid PS4 texture mip layout built failure messages: " + std::to_string(mipLayout) + " allocations");
    GuestTextureResource volume{};
    volume.width = 160u;
    volume.height = 90u;
    volume.depthOrLastArray = 127u;
    volume.mipCount = 1u;
    volume.tileMode = TextureTileMode::kGcnThick2D;
    volume.dimension = TextureDimension::k3D;
    volume.format = 20u;
    volume.gcnPitch = 192u;
    const auto thick = count([&] { static_cast<void>(DescribeSurface(volume)); });
    Require(thick == 1, "a valid PS4 thick volume layout built failure messages: " + std::to_string(thick) + " allocations");
    GuestTextureResource multisampled{};
    multisampled.width = 1600u;
    multisampled.height = 1800u;
    multisampled.gcnPitch = 1792u;
    multisampled.mipCount = 1u;
    multisampled.allocatedMipCount = 1u;
    multisampled.samples = 2u;
    multisampled.tileMode = TextureTileMode::kGcnDepth2D64;
    multisampled.dimension = TextureDimension::k2DMsaa;
    multisampled.format = 20u;
    const auto msaa = count([&] { static_cast<void>(DescribeSurface(multisampled)); });
    Require(msaa == 1, "a valid PS4 multisampled layout built failure messages: " + std::to_string(msaa) + " allocations");
#endif
}
