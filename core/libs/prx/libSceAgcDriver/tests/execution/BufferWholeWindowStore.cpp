#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;
namespace GuestMemory = AgcDriver::GuestMemory;

constexpr std::uint32_t Lanes = 32u;
constexpr std::uint32_t ActiveLanes = 13u;
constexpr std::uint32_t RecordDwords = 13u;
constexpr std::uint32_t Marker = 0xc0001000u;
constexpr std::size_t BlockBytes = 65536u;
constexpr std::size_t Blocks = 8u;
constexpr std::size_t StoredBlock = 2u;
constexpr std::size_t GuestBytes = Blocks * BlockBytes;
constexpr std::size_t PageBytes = 4096u;
constexpr std::size_t StoredPage = StoredBlock * BlockBytes / PageBytes;
static_assert(ActiveLanes * RecordDwords * 4u <= PageBytes);

alignas(256) constexpr std::array<std::uint32_t, 13> Code{
    0x8801ff01u, 0x00010000u, 0xbe8203c1u, 0xbe8303ffu, 0x30005004u, 0x7da80004u, 0x160200b4u, 0x380400ffu, Marker, 0xe0701000u, 0x80000201u, 0xbf810000u, 0xbf810000u,
};

class Pages {
public:
    Pages() {
#ifdef _WIN32
        data = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(GuestBytes, BlockBytes));
        if (data != nullptr) GuestArena::GuestArenaCommit_nid_postfix(data, GuestBytes, PAGE_READWRITE, GuestBytes);
#else
        mapped = static_cast<std::uint8_t*>(mmap(nullptr, GuestBytes + BlockBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(mapped != MAP_FAILED, "buffer whole window store: cannot map guest pages");
        data = reinterpret_cast<std::uint8_t*>((reinterpret_cast<std::uintptr_t>(mapped) + BlockBytes - 1u) & ~static_cast<std::uintptr_t>(BlockBytes - 1u));
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(data, GuestBytes);
#endif
        Require(data != nullptr, "buffer whole window store: cannot allocate guest pages");
        std::memset(data, 0, GuestBytes);
        GuestAllocations::Mutation().Add(data, GuestBytes, true, true, true);
    }

    ~Pages() {
        GuestAllocations::Mutation().Remove(data);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(data, GuestBytes);
        GuestArena::GuestArenaRelease_nid_postfix(data, GuestBytes);
#else
        munmap(mapped, GuestBytes + BlockBytes);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(data, GuestBytes);
#endif
    }

    Pages(const Pages&) = delete;
    Pages& operator=(const Pages&) = delete;

    [[nodiscard]] std::uint8_t* Block(std::size_t block) const { return data + block * BlockBytes; }
    [[nodiscard]] std::uint64_t Address(std::size_t block) const { return reinterpret_cast<std::uintptr_t>(Block(block)); }

private:
    std::uint8_t* data = nullptr;
#ifndef _WIN32
    std::uint8_t* mapped = nullptr;
#endif
};

bool Run(AgcDriver::VulkanDevice& device, const Pages& pages, std::uint32_t waveSize) {
    const auto name = "buffer whole window store wave" + std::to_string(waveSize) + ": ";
    const auto address = pages.Address(StoredBlock);
    const std::vector<std::uint32_t> userData{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u) & 0xffffu, 0u, 0u, ActiveLanes};
    const std::span<const std::uint32_t> code(Code);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {waveSize, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    const auto dispatch = [&] {
        device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device.WaitIdle();
    };
    dispatch();
    if (!GuestMemory::Watched(pages.Address(0), GuestBytes)) {
        std::puts("skipped, the guest pages' host import is compared, not write-watched");
        return false;
    }
    std::memset(pages.Block(0), 0, GuestBytes);
    const auto before = GuestMemory::CollectWrites(pages.Address(0), GuestBytes);
    Require(before != 0 && GuestMemory::UnchangedSince(pages.Address(0), GuestBytes, before), name + "the guest pages are not tracked");
    dispatch();
    for (std::size_t page = 0; page < GuestBytes / PageBytes; ++page) {
        const bool unchanged = GuestMemory::UnchangedSince(pages.Address(0) + page * PageBytes, PageBytes, before);
        Require(unchanged == (page != StoredPage), name + "page " + std::to_string(page) + (unchanged ? " holds the stores and is not marked written" : " holds no store and is marked written"));
    }
    const std::span<const std::uint32_t> dwords(reinterpret_cast<const std::uint32_t*>(pages.Block(0)), GuestBytes / 4u);
    constexpr std::size_t first = StoredBlock * BlockBytes / 4u;
    for (std::size_t dword = 0; dword < dwords.size(); ++dword) {
        const auto offset = dword - first;
        const bool stored = dword >= first && offset % RecordDwords == 0u && offset / RecordDwords < ActiveLanes;
        const auto expected = stored ? Marker | static_cast<std::uint32_t>(offset / RecordDwords) : 0u;
        Require(dwords[dword] == expected, name + "dword " + std::to_string(dword) + " is " + Hex(dwords[dword]) + ", expected " + Hex(expected));
    }
    return true;
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!GuestMemory::WriteWatched()) {
            std::puts("guest writes are not watched, skipping the whole window store tests");
            return VulkanTestSkipped;
        }
        const Pages pages;
        for (const std::uint32_t wave : {32u, 64u}) {
            if (!Run(*device, pages, wave)) return VulkanTestSkipped;
        }
        std::puts("buffer whole window store tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
