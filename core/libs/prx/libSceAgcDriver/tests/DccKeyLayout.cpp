#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccKeyLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureSwizzleEquations.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using AgcDriver::Graphics::DccKeyLayout;
using AgcDriver::Graphics::DccKeys;
using AgcDriver::Graphics::GuestTextureResource;
using AgcDriver::Graphics::TextureDimension;
using AgcDriver::Graphics::TextureTileMode;

namespace {

int failures = 0;

void Expect(bool condition, const std::string& what) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    ++failures;
}

struct MeasuredOrder {
    std::uint32_t elementBytes;
    std::uint32_t format;
    std::uint32_t blockWidth;
    std::uint32_t blockHeight;
    std::string_view keyBits;
};

constexpr std::string_view SharedKeyBits = "X3^Y3^Z3 Z2^X4^Y4 Z1^Y5^X6 Z0^X5^Y6";
constexpr std::array<MeasuredOrder, 5> MeasuredOrders{{
    {1, 1, 1024, 1024, "X6 Y6 X7 Y7 X8 Y8 X9 Y9"},
    {2, 14, 1024, 512, "Y4 X6 Y6 X7 Y7 X8 Y8 X9"},
    {4, 56, 512, 512, "X3 Y4 X6 Y6 X7 Y7 X8 Y8"},
    {8, 71, 512, 256, "Y2 X3 Y4 X6 Y6 X7 Y7 X8"},
    {16, 77, 256, 256, "X2 Y2 X3 Y4 X6 Y6 X7 Y7"},
}};

std::size_t KeyInBlock(const MeasuredOrder& order, std::uint32_t x, std::uint32_t y, std::uint32_t z) {
    std::size_t key = 0;
    std::uint32_t bit = 0;
    for (const auto text : {order.keyBits, SharedKeyBits}) {
        std::uint32_t value = 0;
        for (std::size_t at = 0; at < text.size(); at += 3) {
            const auto coordinate = text[at] == 'X' ? x : text[at] == 'Y' ? y : z;
            value ^= coordinate >> static_cast<std::uint32_t>(text[at + 1] - '0') & 1u;
            if (at + 2 < text.size() && text[at + 2] == '^') continue;
            key |= std::size_t{value} << bit++;
            value = 0;
        }
    }
    return key;
}

struct FreeAligned {
    void operator()(std::uint8_t* memory) const { ::operator delete[](memory, std::align_val_t{65536}); }
};
using AlignedBytes = std::unique_ptr<std::uint8_t[], FreeAligned>;

AlignedBytes Allocate(std::size_t bytes) {
    return AlignedBytes(static_cast<std::uint8_t*>(::operator new[](bytes, std::align_val_t{65536})));
}

GuestTextureResource Surface(const MeasuredOrder& order, std::uint32_t width, std::uint32_t height, std::uint32_t slices, std::uint32_t levels) {
    GuestTextureResource resource{};
    resource.width = width;
    resource.height = height;
    resource.depthOrLastArray = slices - 1u;
    resource.mipCount = levels;
    resource.lastLevel = levels - 1u;
    resource.allocatedMipCount = levels;
    resource.tileMode = TextureTileMode::kR64KBX;
    resource.dimension = slices > 1 ? TextureDimension::k2DArray : TextureDimension::k2D;
    resource.format = order.format;
    resource.dstSelX = 4;
    resource.dstSelY = 5;
    resource.dstSelZ = 6;
    resource.dstSelW = 7;
    resource.dccAlphaOnMsb = true;
    resource.dccPipeAligned = true;
    return resource;
}

void ReadTests(const MeasuredOrder& order, std::uint32_t width, std::uint32_t height, std::uint32_t slices, std::uint32_t levels) {
    const auto name = std::to_string(width) + "x" + std::to_string(height) + " " + std::to_string(order.elementBytes) + "-byte surface of " + std::to_string(slices) + " slices and " + std::to_string(levels) + " levels";
    auto resource = Surface(order, width, height, slices, levels);
    const auto bytes = AgcDriver::Graphics::SurfaceGuestBytes(resource);
    const auto texels = Allocate(bytes);
    resource.baseAddress = reinterpret_cast<std::uint64_t>(texels.get());
    resource.dccAddress = 65536;
    const auto keyCount = AgcDriver::Graphics::DccKeyCount(resource, bytes);
    const auto keys = Allocate(keyCount);
    resource.dccAddress = reinterpret_cast<std::uint64_t>(keys.get());
    for (std::size_t index = 0; index < bytes; ++index) texels[index] = static_cast<std::uint8_t>(1u + index % 251u);
    std::memset(keys.get(), 0x5a, keyCount);

    const auto geometry = AgcDriver::Graphics::DescribeSurface(resource);
    const auto firstTailLevel = static_cast<std::uint32_t>(std::ranges::find_if(geometry.mips, &AgcDriver::Graphics::TileMipLayout::tail) - geometry.mips.begin());
    const auto* swizzle = AgcDriver::Graphics::FindTextureSwizzleEquation(27, order.elementBytes);
    Expect(swizzle != nullptr, name + " has no texel order");
    if (swizzle == nullptr) return;
    const auto tileBlock = AgcDriver::Graphics::ThinBlockLayout(resource.tileMode, order.elementBytes);
    const auto keyed = std::min<std::uint32_t>(levels, firstTailLevel + 1u);
    std::vector<std::uint8_t> clears(bytes / order.elementBytes, 0u);
    const auto visit = [&](auto&& texel) {
        for (std::uint32_t slice = 0; slice < slices; ++slice) {
            for (std::uint32_t level = 0; level < keyed; ++level) {
                const auto& mip = geometry.mips[level];
                const auto first = slice * (keyCount / slices) + AgcDriver::Graphics::DccMipKeyOffset(width, height, order.elementBytes, levels, firstTailLevel, level).value_or(0);
                const auto keyBlocksPerRow = (((width - 1u) >> level) + order.blockWidth) / order.blockWidth;
                for (std::uint32_t row = 0; row < mip.height; ++row) {
                    for (std::uint32_t column = 0; column < mip.width; ++column) {
                        const auto x = column + mip.tailX;
                        const auto y = row + mip.tailY;
                        const auto offset = geometry.GuestOffset(slice, mip) + (std::uint64_t{y / tileBlock[2]} * mip.blocksPerRow + x / tileBlock[1]) * tileBlock[0] + AgcDriver::Graphics::SwizzleElementOffset(*swizzle, x, y, slice);
                        texel(offset, first + (std::size_t{y / order.blockHeight} * keyBlocksPerRow + x / order.blockWidth) * 4096u + KeyInBlock(order, x, y, slice));
                    }
                }
            }
        }
    };
    const auto cleared = [](std::size_t key) { return key % 3u == 0; };
    bool inside = true;
    visit([&](std::uint64_t offset, std::size_t key) {
        inside = inside && key < keyCount && offset + order.elementBytes <= bytes;
        if (!inside) return;
        keys[key] = cleared(key) ? 0x00 : 0xff;
        clears[offset / order.elementBytes] = cleared(key);
    });
    Expect(inside, name + " places a key or a texel past its memory");
    if (!inside) return;

    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto layout = DccKeyLayout::Find(resource, bytes);
    Expect(layout.has_value() && layout->KeyCount() == keyCount, name + " has no key layout over its extent");
    const auto state = AgcDriver::Graphics::TextureClearKeys(resource, bytes);
    Expect(AgcDriver::Graphics::IsDccPartlyCleared(state), name + " with some blocks cleared reads as " + AgcDriver::Graphics::DccKeysName(state));
    if (!AgcDriver::Graphics::IsDccPartlyCleared(state)) return;
    std::vector<std::byte> read(bytes);
    AgcDriver::Graphics::ReadTextureSurface(resource, state, read);
    std::size_t wrong = 0;
    visit([&](std::uint64_t offset, std::size_t) {
        const auto* actual = reinterpret_cast<const std::uint8_t*>(read.data()) + offset;
        const auto* stored = texels.get() + offset;
        const bool isCleared = clears[offset / order.elementBytes] != 0;
        for (std::uint32_t index = 0; index < order.elementBytes; ++index) {
            if (actual[index] == (isCleared ? 0u : stored[index])) continue;
            ++wrong;
            break;
        }
    });
    Expect(wrong == 0, name + " reads " + std::to_string(wrong) + " texels through another block's key");

    const auto stateUnder = [&](std::uint8_t clear, std::uint8_t rest) {
        visit([&](std::uint64_t, std::size_t key) { keys[key] = cleared(key) ? clear : rest; });
        AgcDriver::GuestMemory::MarkWritten(resource.dccAddress, keyCount);
        return AgcDriver::Graphics::TextureClearKeys(resource, bytes);
    };
    Expect(stateUnder(0xff, 0xff) == DccKeys::Uncompressed, name + " with stored blocks and unused keys left over does not read as stored");
    Expect(stateUnder(0xc0, 0xc0) == DccKeys::Clear1111, name + " with every block cleared and unused keys left over does not read as cleared");
    Expect(stateUnder(0x00, 0x33) == DccKeys::Uncompressed, name + " with an unknown key does not read as stored");
}

void LevelClearTests(const MeasuredOrder& order) {
    constexpr std::uint32_t levels = 6;
    const auto name = "mip chain of " + std::to_string(order.elementBytes) + "-byte texels";
    auto resource = Surface(order, 2000, 1100, 1, levels);
    resource.baseAddress = 65536;
    resource.dccAddress = 65536;
    const auto bytes = AgcDriver::Graphics::SurfaceGuestBytes(resource);
    const auto keyCount = AgcDriver::Graphics::DccKeyCount(resource, bytes);
    const auto keys = Allocate(keyCount);
    resource.dccAddress = reinterpret_cast<std::uint64_t>(keys.get());
    const auto geometry = AgcDriver::Graphics::DescribeSurface(resource);
    const auto aboveTail = static_cast<std::uint32_t>(std::ranges::count(geometry.mips, false, &AgcDriver::Graphics::TileMipLayout::tail));
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto clears = [&] {
        AgcDriver::GuestMemory::MarkWritten(resource.dccAddress, keyCount);
        return AgcDriver::Graphics::DccLevelClears(resource, bytes);
    };
    std::memset(keys.get(), 0x00, keyCount);
    if (aboveTail < levels) {
        Expect(clears().empty(), name + " with a cleared mip tail is cleared level by level");
        std::memset(keys.get(), 0xff, 4096);
    }
    const auto every = clears();
    Expect(every.size() == aboveTail, name + " clears " + std::to_string(every.size()) + " of " + std::to_string(aboveTail) + " levels above its tail");
    for (const auto& level : every) {
        std::memset(keys.get(), 0xff, keyCount);
        auto* first = keys.get() + (level.metaAddress - resource.dccAddress);
        std::memset(first, 0x40, level.keyCount);
        const auto one = clears();
        Expect(one.size() == 1 && one[0].level == level.level && one[0].keys == DccKeys::Clear0001, name + " does not clear level " + std::to_string(level.level) + " alone");
        const auto begin = geometry.GuestOffset(0, geometry.mips[level.level]);
        const auto end = begin + geometry.mips[level.level].tiledSize;
        std::size_t misplaced = 0;
        const auto layout = DccKeyLayout::Find(resource, bytes);
        if (layout) layout->ForEachTile([&](std::uint64_t offset, std::size_t key) { misplaced += (offset >= begin && offset < end) != (keys[key] == 0x40); });
        Expect(layout.has_value() && misplaced == 0, name + " clears texels outside level " + std::to_string(level.level));
        first[5] = 0xff;
        Expect(clears().empty(), name + " clears all of level " + std::to_string(level.level) + " although one of its keys is stored");
    }
}

void RefusalTests() {
    const auto& order = MeasuredOrders[2];
    const auto covers = [](const GuestTextureResource& resource) { return DccKeyLayout::Covers(resource, AgcDriver::Graphics::SurfaceGuestBytes(resource)); };
    auto surface = Surface(order, 256, 256, 1, 1);
    surface.baseAddress = 65536;
    surface.dccAddress = 0x200000;
    Expect(covers(surface), "a pipe-aligned 256x256 4-byte SW_64KB_R_X surface has no key layout");
    Expect(!DccKeyLayout::Covers(surface, AgcDriver::Graphics::SurfaceGuestBytes(surface) + 65536u), "a surface read over other bytes than its own has a key layout");
    auto refused = surface;
    refused.dccPipeAligned = false;
    Expect(!covers(refused), "a surface whose keys are not pipe-aligned has a key layout");
    refused = surface;
    refused.dccAddress += 256;
    Expect(!covers(refused), "keys that do not start at a 4096-key block have a key layout");
    refused = surface;
    refused.dccAddress = 0;
    Expect(!covers(refused), "a surface without keys has a key layout");
    refused = surface;
    refused.tileMode = TextureTileMode::kD64KBX;
    Expect(!covers(refused), "an SW_64KB_D_X surface has a key layout");
    refused = Surface(order, 256, 256, 4, 1);
    refused.dimension = TextureDimension::k3D;
    refused.dccAddress = surface.dccAddress;
    Expect(!covers(refused), "a volume has a key layout");
    refused = Surface(order, 256, 256, 6, 9);
    refused.dccAddress = surface.dccAddress;
    Expect(!covers(refused), "a mipmapped array has a key layout");
    const auto refusedBytes = AgcDriver::Graphics::SurfaceGuestBytes(refused);
    Expect(AgcDriver::Graphics::DccKeyCount(refused, refusedBytes) == refusedBytes / 256u, "a mipmapped array takes an unmeasured key extent");
}

}

int main() {
    try {
        for (const auto& order : MeasuredOrders) {
            const auto extent = AgcDriver::Graphics::DccKeyBlockExtent(order.elementBytes);
            Expect(extent[0] == order.blockWidth && extent[1] == order.blockHeight, "4096 keys of " + std::to_string(order.elementBytes) + "-byte texels cover " + std::to_string(extent[0]) + "x" + std::to_string(extent[1]) + " texels");
            ReadTests(order, order.blockWidth + order.blockWidth / 2u - 3u, order.blockHeight + 5u, 1, 1);
            ReadTests(order, order.blockWidth / 4u, order.blockHeight / 4u, 16, 1);
            ReadTests(order, 2u * order.blockWidth, order.blockHeight, 1, 6);
            LevelClearTests(order);
        }
        RefusalTests();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    if (failures != 0) return 1;
    std::puts("DCC key layout tests passed");
    return 0;
}
