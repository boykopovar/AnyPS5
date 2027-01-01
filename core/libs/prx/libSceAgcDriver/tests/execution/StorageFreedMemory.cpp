#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::StorageTexture;
constexpr std::uint32_t Side = 256;
constexpr std::uint32_t Threads = 64;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t TileR64KBX = 0x1b;
constexpr std::uint32_t TileLinear = 0;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Type2DArray = 13;
constexpr std::size_t Block = 0x10000;
constexpr std::size_t SurfaceBytes = 4 * Block;
constexpr std::size_t Page = 0x1000;
constexpr std::uint32_t Untouched = 0xdeadbeefu;
constexpr std::uint32_t Stored = 0x12345678u;
constexpr std::uint32_t Unread = 0xa5a5a5a5u;

alignas(256) constexpr std::array<std::uint32_t, 7> StoreCode{
    0x7e040300, 0x7e060280, 0x7e0202ff, Stored, 0xf0200108, 0x00020102, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 11> StoreTwoBlocksCode{
    0x7e040300, 0x7e060280, 0x7e0202ff, Stored, 0xf0200108, 0x00020102, 0x7e0602ff, Block / (Side * 4), 0xf0200108, 0x00020102, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 8> LoadCode{
    0x7e020280, 0xf0001108, 0x00020300, 0x34080082, 0xbf8c3f70, 0xe0701000, 0x80000304, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 9> LoadArrayCode{
    0x7e020280, 0x7e040280, 0xf0001128, 0x00020300, 0x34080082, 0xbf8c3f70, 0xe0701000, 0x80000304, 0xbf810000,
};

alignas(256) std::array<std::uint32_t, Threads> Output{};

std::uint64_t AddressOf(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

std::array<std::uint32_t, 8> TextureDescriptor(const std::uint32_t* texels, std::uint32_t type = Type2D, std::uint32_t tile = TileR64KBX) {
    const auto address = AddressOf(texels);
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32UInt << 20u) | (((Side - 1u) & 3u) << 30u),
        ((Side - 1u) >> 2u) | ((Side - 1u) << 14u),
        0xfacu | (tile << 20u) | (type << 28u),
        0u,
        0u,
        0u,
        0u,
    };
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = AddressOf(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

void Dispatch(const std::uint32_t* texels, std::span<const std::uint32_t> code, std::uint32_t type = Type2D, std::uint32_t tile = TileR64KBX) {
    std::array<std::uint32_t, 16> userData{};
    const auto buffer = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * sizeof(std::uint32_t)));
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    const auto texture = TextureDescriptor(texels, type, tile);
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    std::vector<std::uint32_t> words;
    const auto registers = [&](const std::uint32_t first, const std::span<const std::uint32_t> values) {
        words.push_back(0xc0007600u | (static_cast<std::uint32_t>(values.size()) << 16u));
        words.push_back(first);
        words.insert(words.end(), values.begin(), values.end());
    };
    const std::array<std::uint32_t, 3> shape{Threads, 1, 1};
    registers(0x207, shape);
    const auto address = AddressOf(code.data());
    const std::array<std::uint32_t, 2> program{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>(address >> 40u)};
    registers(0x20c, program);
    const std::array<std::uint32_t, 1> layout{static_cast<std::uint32_t>(userData.size()) << 1u};
    registers(0x213, layout);
    registers(0x240, userData);
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, 0x41u});
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    AgcDriverWaitIdle_nid_postfix();
}


std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

constexpr std::size_t GuestPage = 0x4000;
constexpr int FixedMap = 0x10;
constexpr int Rights = 0x33;

std::int64_t Allocate(std::size_t bytes) {
    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, bytes, Block, 0, &physical) == 0, "storage freed memory: cannot allocate direct memory");
    return physical;
}

void MapAt(std::uint8_t* at, std::size_t bytes, std::int64_t physical) {
    void* address = at;
    Require(sceKernelMapDirectMemory(&address, bytes, Rights, FixedMap, physical, Block) == 0 && address == at, "storage freed memory: cannot map at the fixed address");
}

enum class Free { None, Munmap, Release, MapOver };

std::size_t Case(const std::string& name, Free free, bool ownAllocations, bool uncommitted, bool cpuWrites) {

    void* reserved = nullptr;
    if (ownAllocations) {
        const auto scout = Allocate(SurfaceBytes);
        Require(sceKernelMapDirectMemory(&reserved, SurfaceBytes, Rights, 0, scout, Block) == 0, "storage freed memory: cannot find free addresses");
        Require(sceKernelMunmap(AddressOf(reserved), SurfaceBytes) == 0 && sceKernelReleaseDirectMemory(scout, SurfaceBytes) == 0, "storage freed memory: cannot free the addresses again");
    } else Require(sceKernelReserveVirtualRange(&reserved, SurfaceBytes, 0, Block) == 0, "storage freed memory: cannot reserve addresses");
    auto* base = static_cast<std::uint8_t*>(reserved);
    auto* texels = reinterpret_cast<std::uint32_t*>(base);
    constexpr auto SecondBytes = SurfaceBytes - Block;
    const auto first = Allocate(Block);
    const auto second = Allocate(SecondBytes);
    const auto third = Allocate(SecondBytes);
    MapAt(base, Block, first);
    MapAt(base + Block, SecondBytes, second);
    std::fill(texels, texels + SurfaceBytes / 4u, Untouched);
    if (uncommitted) Require(sceKernelMprotect(base + GuestPage, Block - GuestPage, 0) == 0, "storage freed memory: cannot protect the first allocation");
    Dispatch(texels, StoreTwoBlocksCode, Type2D, TileLinear);
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{AddressOf(base), AddressOf(base) + SurfaceBytes}}};
    const bool before = StorageTexture::AnyPendingOverlaps(range);
    Require(before, "storage freed memory: " + name + ": no results are pending after the dispatch");
    if (cpuWrites) std::fill_n(texels + (uncommitted ? 0 : 0x1000 / 4u), uncommitted ? GuestPage / 4u : 1u, 0x0badf00du);
    if (free == Free::Munmap) Require(sceKernelMunmap(AddressOf(base + Block), SecondBytes) == 0, "storage freed memory: munmap failed");
    if (free == Free::Munmap || free == Free::Release) Require(sceKernelReleaseDirectMemory(second, SecondBytes) == 0, "storage freed memory: release failed");
    const bool between = StorageTexture::AnyPendingOverlaps(range);
    if (free != Free::None) MapAt(base + Block, SecondBytes, third);
    const auto* owner = texels + Block / 4u;
    const std::vector<std::uint32_t> expected(owner, owner + SecondBytes / 4u);
    const bool after = StorageTexture::AnyPendingOverlaps(range);
    StorageTexture::FlushAllPending("storage freed memory");
    AgcDriverWaitIdle_nid_postfix();
    std::size_t changed = 0;
    std::uint32_t seen = 0;
    for (std::size_t word = 0; word < expected.size(); ++word) {
        if (owner[word] == expected[word]) continue;
        if (changed++ == 0) seen = owner[word];
    }
    std::printf("storage freed memory: %s, write watch %d, pending after dispatch %d, after free %d, before flush %d, words changed %zu%s\n", name.c_str(), AgcDriver::GuestMemory::WriteWatched(), before, between, after, changed, changed != 0 ? (" to " + Hex(seen)).c_str() : "");
    std::fflush(stdout);
    sceKernelMunmap(AddressOf(base), SurfaceBytes);
    sceKernelReleaseDirectMemory(first, Block);
    sceKernelReleaseDirectMemory(third, SecondBytes);
    if (free == Free::MapOver || free == Free::None) sceKernelReleaseDirectMemory(second, SecondBytes);
    return changed;
}

}

int main() {
    try {
#ifdef _WIN32
        _putenv_s("APS5_NO_IDLE_STORE", "1");
#else
        setenv("APS5_NO_IDLE_STORE", "1", 1);
#endif
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        struct ShutdownGuard {
            ~ShutdownGuard() { try { AgcDriverShutdown_nid_postfix(); } catch (...) {} }
        } shutdown;
        std::size_t failed = 0;
        for (const bool ownAllocations : {true, false}) {
            for (const auto& [text, free] : {std::pair{"control, not freed", Free::None}, std::pair{"munmap and release", Free::Munmap}, std::pair{"release", Free::Release}, std::pair{"new map over it", Free::MapOver}}) {
                for (const bool uncommitted : {false, true}) {
                    for (const bool cpuWrites : {false, true}) {
                        const auto name = std::string(text) + (ownAllocations ? ", separate allocations" : ", one reservation") + (uncommitted ? ", part uncommitted" : ", all committed") + (cpuWrites ? ", CPU write" : ", no CPU write");
                        const auto changed = Case(name, free, ownAllocations, uncommitted, cpuWrites);
                        if ((changed != 0) == (free == Free::None)) continue;
                        ++failed;
                        std::printf("FAILED: %s: %s\n", name.c_str(), free == Free::None ? "the control saw no stored results" : "old results reached the memory's new owner");
                    }
                }
            }
        }
        Require(failed == 0, "storage freed memory: " + std::to_string(failed) + " of 32 cases failed");
        std::puts("storage freed memory tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
