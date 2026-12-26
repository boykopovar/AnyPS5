#include <cstdio>
#ifndef _WIN32
int main() { std::puts("skipped, this test drives the Windows label read traps of tiled images"); return 77; }
#else
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureSwizzleEquations.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "VulkanTestDevice.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace AgcDriver {
struct VulkanDeviceTestAccess { static Graphics::Context ContextOf(const VulkanDevice& d) { return d.graphicsContext(); } };
}

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::StorageTexture;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t TileD4KBX = 0x16;
constexpr std::uint32_t TileR64KBX = 0x1b;
constexpr std::uint32_t Type2D = 9;
constexpr std::size_t Block = 0x10000;
constexpr std::size_t RegionBytes = 0x100000;
constexpr std::size_t Regions = 9;
constexpr std::uint32_t Threads = 8;
constexpr std::uint32_t Untouched = 0xdeadbeefu;
constexpr std::uint32_t Stored = 0x12345678u;
constexpr std::uint32_t Written = 0x0badf00du;
constexpr int Skipped = 77;

alignas(256) constexpr std::array<std::uint32_t, 7> StoreCode{
    0x7e040300, 0x7e060280, 0x7e0202ff, Stored, 0xf0200108, 0x00020102, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 8> TailStoreCode{
    0x7e040300, 0x7e0602ff, 208, 0x7e0202ff, Stored, 0xf0200108, 0x00020102, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 7> WriteCode{
    0x7e040300, 0x7e060280, 0x7e0202ff, Written, 0xf0200108, 0x00020102, 0xbf810000,
};

alignas(256) std::uint32_t Labels[64]{};

struct Image {
    std::uint32_t* texels;
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t tile;
};

std::uint64_t AddressOf(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

std::array<std::uint32_t, 8> TextureDescriptor(const Image& image) {
    const auto address = AddressOf(image.texels);
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32UInt << 20u) | (((image.width - 1u) & 3u) << 30u),
        ((image.width - 1u) >> 2u) | ((image.height - 1u) << 14u),
        0xfacu | (image.tile << 20u) | (Type2D << 28u),
        0u,
        0u,
        0u,
        0u,
    };
}

std::size_t BytesOf(const Image& image) {
    return static_cast<std::size_t>(AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(image))).guestBytes);
}

void Dispatch(std::vector<std::uint32_t>& words, const Image& image, std::span<const std::uint32_t> code) {
    const auto registers = [&](const std::uint32_t first, const std::span<const std::uint32_t> values) {
        words.push_back(0xc0007600u | (static_cast<std::uint32_t>(values.size()) << 16u));
        words.push_back(first);
        words.insert(words.end(), values.begin(), values.end());
    };
    std::array<std::uint32_t, 16> userData{};
    const auto texture = TextureDescriptor(image);
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    const std::array<std::uint32_t, 3> shape{Threads, 1, 1};
    registers(0x207, shape);
    const auto address = AddressOf(code.data());
    const std::array<std::uint32_t, 2> program{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>(address >> 40u)};
    registers(0x20c, program);
    const std::array<std::uint32_t, 1> layout{static_cast<std::uint32_t>(userData.size()) << 1u};
    registers(0x213, layout);
    registers(0x240, userData);
    words.insert(words.end(), {0xc0031500u, 1u, 1u, 1u, 0x41u});
}

void SubmitWithLabel(std::vector<std::uint32_t>& words, const char* what) {
    auto* label = &Labels[0];
    std::atomic_ref<std::uint32_t>(*label).store(0);
    const auto labelAddress = AddressOf(label);
    words.insert(words.end(), {0xc0064900u, 0x514u, (1u << 29u) | (2u << 24u), static_cast<std::uint32_t>(labelAddress), static_cast<std::uint32_t>(labelAddress >> 32u), 1u, 0, 0});
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::atomic_ref<std::uint32_t>(*label).load() == 0) {
        Require(std::chrono::steady_clock::now() < deadline, std::string(what) + ": the label never landed");
        std::this_thread::yield();
    }
}

void LabelOnly(const char* what) {
    std::vector<std::uint32_t> words;
    SubmitWithLabel(words, what);
}

void WriteThenLabel(const Image& image, std::span<const std::uint32_t> code, const char* what) {
    std::vector<std::uint32_t> words;
    Dispatch(words, image, code);
    SubmitWithLabel(words, what);
}

bool PageInaccessible(const void* page) {
    MEMORY_BASIC_INFORMATION memory{};
    Require(VirtualQuery(page, &memory, sizeof(memory)) == sizeof(memory), "cannot read the protection of a page");
    return memory.State == MEM_COMMIT && (memory.Protect & 0xff) == PAGE_NOACCESS;
}

bool Pending(const Image& image) {
    return StorageTexture::FindPending(AddressOf(image.texels), BytesOf(image)) != nullptr;
}

bool Trapped(const Image& image) {
    return PageInaccessible(image.texels) && Pending(image);
}

bool Untrapped(const Image& image) {
    return !PageInaccessible(image.texels) && !Pending(image);
}

// Where the dispatch's texels (x = 0..7 on row `y`) sit in the guest image: from addrlib's GFX10
// swizzle equations and the block extents of the two modes, not from the driver's retiler, so a
// wrong tile-address conversion moves results away from these places.
std::vector<std::size_t> Expected(const Image& image, std::uint32_t y) {
    const auto* equation = AgcDriver::Graphics::FindTextureSwizzleEquation(image.tile, sizeof(std::uint32_t));
    Require(equation != nullptr, "no swizzle equation for the test image's tile mode");
    const std::uint32_t blockBytes = image.tile == TileR64KBX ? 0x10000u : 0x1000u;
    const std::uint32_t blockSide = image.tile == TileR64KBX ? 128u : 32u;
    const std::uint32_t blocksPerRow = (image.width + blockSide - 1u) / blockSide;
    std::vector<std::size_t> indices;
    for (std::uint32_t x = 0; x < Threads; ++x) {
        std::uint64_t offset = static_cast<std::uint64_t>((y / blockSide) * blocksPerRow + x / blockSide) * blockBytes;
        for (std::uint32_t bit = 0; bit < 16; ++bit) {
            const auto mask = equation->bits[bit];
            const auto selected = (x & (mask & 0xfffu)) ^ ((y << 12u) & (mask & 0xfff000u));
            offset |= static_cast<std::uint64_t>(std::popcount(selected) & 1u) << bit;
        }
        indices.push_back(static_cast<std::size_t>(offset / sizeof(std::uint32_t)));
    }
    std::sort(indices.begin(), indices.end());
    return indices;
}

std::vector<std::uint32_t> Read(const Image& image) {
    std::vector<std::uint32_t> copy(BytesOf(image) / sizeof(std::uint32_t));
    std::memcpy(copy.data(), image.texels, copy.size() * sizeof(std::uint32_t));
    return copy;
}

std::vector<std::size_t> Holding(const std::vector<std::uint32_t>& texels, std::uint32_t value) {
    std::vector<std::size_t> indices;
    for (std::size_t index = 0; index < texels.size(); ++index) {
        if (texels[index] == value) indices.push_back(index);
    }
    return indices;
}

void RequireOnly(const std::vector<std::uint32_t>& texels, std::uint32_t value, const std::vector<std::size_t>& expected, const std::string& what) {
    const auto held = Holding(texels, value);
    Require(held == expected, what + ": " + std::to_string(held.size()) + " texels hold the dispatch's value at the expected places of " + std::to_string(expected.size()));
    Require(Holding(texels, Untouched).size() + held.size() == texels.size(), what + ": texels the dispatch did not write lost their bytes");
}

class ArenaRegion {
public:
    ArenaRegion() {
        region = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(RegionBytes, Block));
        Require(region != nullptr, "cannot allocate a guest region");
        GuestArena::GuestArenaCommit_nid_postfix(region, RegionBytes, PAGE_READWRITE, Block);
        auto* words = reinterpret_cast<std::uint32_t*>(region);
        std::fill(words, words + RegionBytes / sizeof(std::uint32_t), Untouched);
        GuestAllocations::Mutation().Add(region, RegionBytes, true, true, true);
    }

    ~ArenaRegion() {
        GuestAllocations::Mutation().Remove(region);
        GuestArena::GuestArenaReset_nid_postfix(region, RegionBytes);
        GuestArena::GuestArenaRelease_nid_postfix(region, RegionBytes);
    }

    ArenaRegion(const ArenaRegion&) = delete;
    ArenaRegion& operator=(const ArenaRegion&) = delete;

    std::uint32_t* At(std::size_t offset) const { return reinterpret_cast<std::uint32_t*>(region + offset); }

private:
    std::uint8_t* region = nullptr;
};

Image Large(const ArenaRegion& region) {
    return {region.At(0), 256, 256, TileR64KBX};
}

Image Partial(const ArenaRegion& region) {
    return {region.At(0), 256, 224, TileD4KBX};
}

Image Neighbour(const ArenaRegion& region) {
    return {region.At(224 * 1024), 32, 32, TileD4KBX};
}

void TrapsInsteadOfStoring(const ArenaRegion& region) {
    const auto image = Large(region);
    const auto traps = StorageTexture::OccasionalLabelTraps();
    const auto stores = StorageTexture::OccasionalLabelStores();
    WriteThenLabel(image, StoreCode, "trapped tiled image");
    Require(StorageTexture::OccasionalLabelTraps() == traps + 1u, "a label did not trap a lone tiled storage image the occasional rule armed");
    Require(StorageTexture::OccasionalLabelStores() == stores, "a label stored a lone tiled storage image it could trap");
    Require(Trapped(image), "a tiled storage image a label trapped is not pending behind inaccessible pages");
    const auto texels = Read(image);
    Require(Untrapped(image), "the first CPU read of a trapped tiled image did not store it and give back its pages");
    RequireOnly(texels, Stored, Expected(image, 0), "a CPU read of a trapped tiled image");
}

void EvictionStoresFirst(const ArenaRegion& region) {
    const auto image = Large(region);
    WriteThenLabel(image, StoreCode, "evicted tiled image");
    Require(Trapped(image), "a label did not trap the tiled image before its eviction");
    const auto texture = StorageTexture::FindPending(AddressOf(image.texels), BytesOf(image));
    Require(texture != nullptr, "the trapped tiled image is not pending");
    texture->Flush("cache eviction");
    Require(!Pending(image), "evicting a trapped tiled image left it pending");
    // A raw read, nothing flushed or published first: the pages stay trapped until the eviction's
    // store has landed in the import.
    RequireOnly(Read(image), Stored, Expected(image, 0), "the eviction of a trapped tiled image");
    Require(Untrapped(image), "a read after the eviction of a trapped tiled image left its pages trapped");
}

void PageReadStoresWholeImage(const ArenaRegion& region) {
    const auto image = Large(region);
    WriteThenLabel(image, StoreCode, "trapped tiled image read from its last page");
    Require(Trapped(image), "a label did not trap the tiled image before a read of its last page");
    // The results sit in the first 64 KiB block; the first read touches the last page only.
    const auto last = BytesOf(image) / sizeof(std::uint32_t) - 1u;
    Require(std::atomic_ref<std::uint32_t>(image.texels[last]).load() == Untouched, "a read of the last page of a trapped tiled image sees a dispatch result there");
    Require(Untrapped(image), "a read of the last page of a trapped tiled image did not store it and give back its pages");
    RequireOnly(Read(image), Stored, Expected(image, 0), "a raw read after a trapped tiled image was stored for one page");
}

void StoreOverTrappedStoresItFirst(const ArenaRegion& region) {
    const auto image = Large(region);
    const auto expected = Expected(image, 0);
    WriteThenLabel(image, StoreCode, "tiled image under a later store");
    Require(Trapped(image), "a label did not trap the tiled image before the store over it");
    const Image over{image.texels, 32, 8, 0};
    WriteThenLabel(over, WriteCode, "store over a trapped tiled image");
    const auto texels = Read(image);
    Require(Untrapped(image), "a read after a store over a trapped tiled image left an image pending or its pages trapped");
    const auto written = Holding(texels, Written);
    Require(written.size() == Threads, "the linear image written over a trapped tiled image lost " + std::to_string(Threads - written.size()) + " of its texels to the tiled image's later store");
    std::vector<std::size_t> kept;
    for (const auto index : expected) {
        if (std::find(written.begin(), written.end(), index) == written.end()) kept.push_back(index);
    }
    Require(Holding(texels, Stored) == kept, "the trapped tiled image's results outside the linear image were not stored");
}

void SharedBlockKeepsBothResults(const ArenaRegion& region) {
    const auto image = Partial(region);
    const auto neighbour = Neighbour(region);
    Require(BytesOf(image) == 224 * 1024 && BytesOf(neighbour) <= StorageTexture::SmallStoreBytes, "the shared block images do not have the expected sizes");
    WriteThenLabel(image, TailStoreCode, "trapped image ending inside a block");
    Require(Trapped(image), "a label did not trap a tiled image ending inside a 64 KiB block");
    WriteThenLabel(neighbour, WriteCode, "image sharing the trapped image's last block");
    Require(Untrapped(neighbour), "a label did not store an image sharing a 64 KiB block with a trapped one");
    Require(Trapped(image), "storing an image in a trapped image's 64 KiB block took the trap off the trapped image without storing it");
    const auto texels = Read(image);
    Require(Untrapped(image), "a read of a trapped image whose block another image was stored into did not store it");
    const auto expected = Expected(image, 208);
    Require(expected.front() * sizeof(std::uint32_t) >= 192 * 1024, "the tail dispatch's texels do not sit in the trapped image's last 64 KiB block");
    RequireOnly(texels, Stored, expected, "a read of a trapped image whose block another image was stored into");
    Require(Holding(Read(neighbour), Written).size() == Threads, "the trapped image's store lost the results of the image stored into its block");
}

void SharingImageStoresAtLabel(const ArenaRegion& region) {
    const auto image = Partial(region);
    const auto neighbour = Neighbour(region);
    const auto traps = StorageTexture::OccasionalLabelTraps();
    const auto stores = StorageTexture::OccasionalLabelStores();
    std::vector<std::uint32_t> words;
    Dispatch(words, neighbour, WriteCode);
    Dispatch(words, image, StoreCode);
    SubmitWithLabel(words, "tiled image sharing a block");
    Require(StorageTexture::OccasionalLabelTraps() == traps, "a label trapped a tiled image sharing a 64 KiB block with another pending image");
    Require(StorageTexture::OccasionalLabelStores() == stores + 1u, "a label did not store a tiled image sharing a 64 KiB block with another pending image");
    Require(Untrapped(image), "a tiled image sharing a 64 KiB block was left pending or trapped by its label");
    RequireOnly(Read(image), Stored, Expected(image, 0), "the label store of a tiled image sharing a block");
}

void DroppedTrapIsSetAgain(const ArenaRegion& region) {
    const auto image = Large(region);
    WriteThenLabel(image, StoreCode, "dropped trap");
    Require(Trapped(image), "a label did not trap the tiled image before its trap was dropped");
    GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(image.texels, BytesOf(image));
    Require(!PageInaccessible(image.texels) && Pending(image), "dropping a trap did not leave the tiled image pending behind readable pages");
    LabelOnly("dropped trap");
    Require(Trapped(image), "a label left a tiled image whose trap was dropped pending behind readable pages");
    RequireOnly(Read(image), Stored, Expected(image, 0), "a read of a tiled image trapped again after its trap was dropped");
    Require(Untrapped(image), "a read of a tiled image trapped again did not store it");
}

void DroppedTrapSharingBlockIsStored(const ArenaRegion& region) {
    const auto image = Partial(region);
    const auto neighbour = Neighbour(region);
    WriteThenLabel(image, TailStoreCode, "dropped trap next to a new image");
    Require(Trapped(image), "a label did not trap the tiled image before its trap was dropped");
    GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(image.texels, BytesOf(image));
    Require(!PageInaccessible(image.texels) && Pending(image), "dropping a trap did not leave the tiled image pending behind readable pages");
    WriteThenLabel(neighbour, WriteCode, "dropped trap next to a new image");
    Require(Untrapped(image), "a label left a tiled image whose trap was dropped, next to another pending image in its block, pending");
    RequireOnly(Read(image), Stored, Expected(image, 208), "the label store of a tiled image whose trap was dropped");
    Require(Holding(Read(neighbour), Written).size() == Threads, "the image next to a tiled image whose trap was dropped lost its results");
}

void RewriteBeforeReadIsStored(const ArenaRegion& region) {
    const auto image = Large(region);
    WriteThenLabel(image, StoreCode, "rewritten trapped image");
    Require(Trapped(image), "a label did not trap the tiled image before its rewrite");
    WriteThenLabel(image, WriteCode, "rewritten trapped image");
    Require(Trapped(image), "a rewrite and label after a trap left the tiled image pending behind readable pages");
    const auto texels = Read(image);
    Require(Untrapped(image), "a read of a rewritten trapped image did not store it");
    Require(Holding(texels, Stored).empty(), "a read of a rewritten trapped image sees the results of the write before its trap");
    RequireOnly(texels, Written, Expected(image, 0), "a read of a rewritten trapped image");
}

void StoresAtLabel(const ArenaRegion& region, const std::string& why) {
    const auto image = Large(region);
    const auto traps = StorageTexture::OccasionalLabelTraps();
    const auto stores = StorageTexture::OccasionalLabelStores();
    WriteThenLabel(image, StoreCode, "stored at the label");
    Require(StorageTexture::OccasionalLabelTraps() == traps, why + " a label trapped a tiled image");
    Require(StorageTexture::OccasionalLabelStores() == stores + 1u, why + " a label did not store an armed tiled image");
    Require(Untrapped(image), why + " a label left a tiled image pending");
    RequireOnly(Read(image), Stored, Expected(image, 0), why + " the label store");
}

}

int main() {
    try {
        bool trappable = false;
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
            trappable = context.hostImportAlignment != 0 && context.memoryPolicy.readTrapsOverHostPointerImports;
        }
        const bool off = std::getenv("APS5_NO_LABEL_READ_TRAP") != nullptr;
        const bool unimported = std::getenv("APS5_NO_HOST_IMPORT") != nullptr;
        if (!off && !unimported && !trappable) {
            std::puts("skipped, this driver keeps label read traps off host pointer imports");
            return Skipped;
        }
        struct ShutdownGuard {
            ~ShutdownGuard() { try { AgcDriverShutdown_nid_postfix(); } catch (...) {} }
        } shutdown;
        GuestAllocations::Mutation().Add(Labels, sizeof(Labels), true, true, true);
        struct Unregister {
            ~Unregister() { GuestAllocations::Mutation().Remove(Labels); }
        } unregister;
        std::vector<std::unique_ptr<ArenaRegion>> regions;
        for (std::size_t index = 0; index < Regions; ++index) regions.push_back(std::make_unique<ArenaRegion>());
        const auto bytes = BytesOf(Large(*regions[0]));
        Require(bytes > StorageTexture::SmallStoreBytes && bytes <= StorageTexture::OccasionalStoreBytes, "the tiled image is not an occasional store's size");
        if (off) {
            StoresAtLabel(*regions[0], "with APS5_NO_LABEL_READ_TRAP set");
        } else if (unimported) {
            StoresAtLabel(*regions[0], "with APS5_NO_HOST_IMPORT set");
        } else {
            TrapsInsteadOfStoring(*regions[0]);
            EvictionStoresFirst(*regions[1]);
            StoreOverTrappedStoresItFirst(*regions[2]);
            SharedBlockKeepsBothResults(*regions[3]);
            SharingImageStoresAtLabel(*regions[4]);
            DroppedTrapIsSetAgain(*regions[5]);
            RewriteBeforeReadIsStored(*regions[6]);
            DroppedTrapSharingBlockIsStored(*regions[7]);
            PageReadStoresWholeImage(*regions[8]);
        }
        AgcDriverWaitIdle_nid_postfix();
        regions.clear();
        AgcDriverShutdown_nid_postfix();
        std::puts(off ? "tiled label read trap tests passed with the traps off" : unimported ? "tiled label read trap tests passed without host imports" : "tiled label read trap tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
#endif
