#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static void StoreBufferFill(VulkanDevice& device, std::uint64_t base, std::size_t bytes, std::uint32_t pattern) {
        const std::shared_ptr<VulkanDevice> borrowed(&device, [](VulkanDevice*) {});
        Driver::Get().storeBufferFill(0, base, bytes, {pattern, pattern, pattern, pattern}, borrowed, false, false);
    }
};

}

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::StorageTexture;

constexpr std::uint32_t Threads = 64;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t Type2D = 9, Type3D = 10, Type2DArray = 13;
constexpr std::uint32_t TileLinear = 0, TileS4KB = 5, TileS64KBX = 25, TileR64KBX = 27;
constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t MemoryBytes = 80 * BlockBytes;
constexpr std::uint32_t Before = 0x37373737u;
constexpr std::uint32_t Pattern = 0x3f000000u;

struct Surface {
    const char* name;
    std::uint32_t type, tileMode, width, height, depth;
    bool lastLayerOnly;
};

alignas(256) std::array<std::uint32_t, Threads * 4> Input{};

alignas(256) constexpr std::array<std::uint32_t, 7> StoreCode{
    0x34020084, 0xe0381000, 0x80001401, 0xbf8c3f70, 0xf0201110, 0x00011714, 0xbf810000,
};

class GuestMemoryBlock {
public:
    GuestMemoryBlock() {
#ifdef _WIN32
        words = static_cast<std::uint32_t*>(GuestArena::GuestArenaAllocate_nid_postfix(MemoryBytes, BlockBytes));
        Require(words != nullptr, "cannot reserve the guest memory");
        GuestArena::GuestArenaCommit_nid_postfix(words, MemoryBytes, PAGE_READWRITE, BlockBytes);
#else
        words = static_cast<std::uint32_t*>(std::aligned_alloc(BlockBytes, MemoryBytes));
        if (words != nullptr && AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(words, MemoryBytes);
#endif
        Require(words != nullptr, "cannot allocate the guest memory");
        std::ranges::fill(Words(), Before);
        GuestAllocations::Mutation().Add(words, MemoryBytes, true, true, true);
    }

    ~GuestMemoryBlock() {
        GuestAllocations::Mutation().Remove(words);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(words, MemoryBytes);
        GuestArena::GuestArenaRelease_nid_postfix(words, MemoryBytes);
#else
        if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(words, MemoryBytes);
        std::free(words);
#endif
    }

    GuestMemoryBlock(const GuestMemoryBlock&) = delete;
    GuestMemoryBlock& operator=(const GuestMemoryBlock&) = delete;

    std::span<std::uint32_t> Words() const { return {words, MemoryBytes / sizeof(std::uint32_t)}; }
    std::uint64_t Address() const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words)); }

private:
    std::uint32_t* words = nullptr;
};

std::array<std::uint32_t, 8> Descriptor(const Surface& surface, std::uint64_t address) {
    constexpr std::uint32_t IdentitySwizzle = 0xfacu;
    const auto width = surface.width - 1u;
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32Float << 20u) | ((width & 3u) << 30u),
        (width >> 2u) | ((surface.height - 1u) << 14u),
        IdentitySwizzle | (surface.tileMode << 20u) | (surface.type << 28u),
        surface.depth - 1u,
        0u,
        0u,
        0u,
    };
}

std::uint32_t Value(std::uint32_t round, std::uint32_t thread) {
    return 0x40000000u + (round << 16u) + thread;
}

void StoreTexels(AgcDriver::VulkanDevice& device, const Surface& surface, std::uint64_t address, std::uint32_t round) {
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        const std::array<std::uint32_t, 4> words{thread % 8u, thread / 8u, surface.depth - 1u, Value(round, thread)};
        std::ranges::copy(words, Input.begin() + thread * 4u);
    }
    const auto input = reinterpret_cast<std::uintptr_t>(Input.data());
    const auto texture = Descriptor(surface, address);
    std::vector<std::uint32_t> userData{static_cast<std::uint32_t>(input), static_cast<std::uint32_t>((input >> 32u) & 0xffffu), static_cast<std::uint32_t>(sizeof(Input)), 0x31016facu};
    userData.insert(userData.end(), texture.begin(), texture.end());
    userData.resize(16u);
    const std::span<const std::uint32_t> code(StoreCode);
    const auto program = reinterpret_cast<std::uintptr_t>(code.data());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{program, std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, program, code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    device.Dispatch(ShaderRecompiler::Recompile(request), 1, 1, 1, {}, program);
}

void Check(AgcDriver::VulkanDevice& device, const Surface& surface) {
    const GuestMemoryBlock guest;
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(Descriptor(surface, guest.Address())));
    Require(geometry.guestBytes <= MemoryBytes, "the surface does not fit the guest memory");
    const auto skipped = surface.lastLayerOnly ? static_cast<std::size_t>(geometry.GuestLayerOffset(surface.depth - 1u)) : std::size_t{0};
    const auto filled = static_cast<std::size_t>(geometry.guestBytes) - skipped;
    StoreTexels(device, surface, guest.Address(), 0);
    device.WaitIdle();
    Require(StorageTexture::ClassifyFill(guest.Address() + skipped, filled).image != nullptr, "the fill does not cover a live image, so nothing is tested");
    AgcDriver::DriverDetail::DriverTestAccess::StoreBufferFill(device, guest.Address() + skipped, filled, Pattern);
    StoreTexels(device, surface, guest.Address(), 1);
    device.WaitIdle();
    StorageTexture::FlushPending(guest.Address(), MemoryBytes, nullptr, "test");
    device.WaitIdle();
    const auto range = guest.Words().subspan(skipped / sizeof(std::uint32_t), filled / sizeof(std::uint32_t));
    const auto lost = std::ranges::count(range, Before);
    const auto stored = std::ranges::count_if(range, [](std::uint32_t word) { return word >= Value(1, 0) && word < Value(1, Threads); });
    const auto kept = std::ranges::count(range, Pattern);
    std::printf("%s: %zu dwords filled, %lld hold the bytes from before the fill, %lld the store after it\n", surface.name, range.size(), static_cast<long long>(lost), static_cast<long long>(stored));
    Require(lost == 0, "the fill left bytes between the texels as they were");
    Require(stored == Threads, "the store after the fill is not in guest memory");
    Require(kept + stored == static_cast<std::ptrdiff_t>(range.size()), "a dword holds neither the fill nor the store after it");
    Require(std::ranges::count(guest.Words().subspan(static_cast<std::size_t>(geometry.guestBytes) / sizeof(std::uint32_t)), Before) == static_cast<std::ptrdiff_t>((MemoryBytes - geometry.guestBytes) / sizeof(std::uint32_t)), "the fill wrote past its range");
    Require(std::ranges::count(guest.Words().first(skipped / sizeof(std::uint32_t)), Pattern) == 0, "the fill of the last layer wrote into the layer before it");
}

void CheckNeighbourLayer(AgcDriver::VulkanDevice& device, const Surface& surface, std::size_t offset, bool storedBefore) {
    const GuestMemoryBlock guest;
    const auto address = guest.Address() + offset;
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(Descriptor(surface, address)));
    Require(offset + geometry.guestBytes <= MemoryBytes, "the surface does not fit the guest memory");
    const auto filled = static_cast<std::size_t>(geometry.layerBytes);
    Require((offset + filled) % BlockBytes != 0, "the layers share no block, so nothing is tested");
    if (storedBefore) {
        StoreTexels(device, surface, address, 0);
        StorageTexture::FlushPending(guest.Address(), MemoryBytes, nullptr, "test");
        device.WaitIdle();
    }
    StoreTexels(device, surface, address, 1);
    Require(StorageTexture::ClassifyFill(address, filled).cover == StorageTexture::FillCover::Layer, "the fill does not cover one layer of a live image, so nothing is tested");
    AgcDriver::DriverDetail::DriverTestAccess::StoreBufferFill(device, address, filled, Pattern);
    StorageTexture::FlushPending(guest.Address(), MemoryBytes, nullptr, "test");
    device.WaitIdle();
    const auto first = guest.Words().subspan(offset / sizeof(std::uint32_t), filled / sizeof(std::uint32_t));
    const auto second = guest.Words().subspan(offset / sizeof(std::uint32_t) + first.size(), first.size());
    const auto stored = std::ranges::count_if(second, [](std::uint32_t word) { return word >= Value(1, 0) && word < Value(1, Threads); });
    std::printf("%s: %zu bytes filled, %lld of %u texels of the next layer in guest memory\n", surface.name, filled, static_cast<long long>(stored), Threads);
    Require(stored == Threads, "the fill of one layer lost the pending texels of the next one");
    Require(std::ranges::count(first, Pattern) == static_cast<std::ptrdiff_t>(first.size()), "the filled layer holds something else than the fill");
}

}

int main() {
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            constexpr std::array Surfaces{
                Surface{"volume with thick blocks", Type3D, TileS64KBX, 33, 33, 5, false},
                Surface{"linear plane with a pitch over its width", Type2D, TileLinear, 33, 20, 1, false},
                Surface{"plane of partly used blocks", Type2D, TileR64KBX, 150, 200, 1, false},
                Surface{"last layer of an array", Type2DArray, TileR64KBX, 150, 100, 2, true},
            };
            for (const auto& surface : Surfaces) Check(*device, surface);
            CheckNeighbourLayer(*device, {"first layer that ends inside a 64 KiB block", Type2DArray, TileS4KB, 1080, 520, 2, false}, 0, true);
            CheckNeighbourLayer(*device, {"first layer of an array that starts inside a 64 KiB block", Type2DArray, TileS4KB, 150, 100, 2, false}, 0x1000, false);
        }
        LibcRunShutdown_nid_postfix();
        std::puts("storage fill between texels tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try { LibcRunShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
