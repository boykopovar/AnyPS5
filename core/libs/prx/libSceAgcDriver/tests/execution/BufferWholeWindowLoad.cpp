#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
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
#include <algorithm>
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
using AgcDriver::Graphics::StorageTexture;
using ShaderRecompiler::ShaderStage;
namespace GuestMemory = AgcDriver::GuestMemory;

constexpr std::uint32_t Lanes = 32u;
constexpr std::uint32_t Marker = 0x51000000u;
constexpr std::uint32_t Width = 128u;
constexpr std::uint32_t Height = 120u;
constexpr std::uint32_t FormatRgba16Float = 71u;
constexpr std::uint32_t Type2D = 9u;
constexpr std::uint32_t Standard64KB = 0x09u;
constexpr std::size_t BlockBytes = 65536u;
constexpr std::size_t Blocks = 8u;
constexpr std::size_t LoadedBlock = 1u;
constexpr std::size_t ResultBlock = 2u;
constexpr std::size_t ImageBlock = 4u;
constexpr std::size_t ImageBytes = 2u * BlockBytes;
constexpr std::size_t GuestBytes = Blocks * BlockBytes;

alignas(256) constexpr std::array<std::uint32_t, 11> ImageCode{
    0xd7460004u, 0x0401060eu, 0xd7460005u, 0x0405060fu, 0x7e100d04u, 0x7e120d05u, 0x7e140c0du, 0x7e1602f2u, 0xf0200f08u, 0x00000804u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 13> LoadCode{
    0x8801ff01u, 0x00010000u, 0xbe8203c1u, 0xbe8303ffu, 0x30005004u, 0x34020082u, 0xe0301000u, 0x80000201u, 0xbf8c0000u, 0xe0701000u, 0x80010201u, 0xbf810000u, 0xbf810000u,
};

class Pages {
public:
    Pages() {
#ifdef _WIN32
        data = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(GuestBytes, BlockBytes));
        if (data != nullptr) GuestArena::GuestArenaCommit_nid_postfix(data, GuestBytes, PAGE_READWRITE, GuestBytes);
#else
        mapped = static_cast<std::uint8_t*>(mmap(nullptr, GuestBytes + BlockBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(mapped != MAP_FAILED, "buffer whole window load: cannot map guest pages");
        data = reinterpret_cast<std::uint8_t*>((reinterpret_cast<std::uintptr_t>(mapped) + BlockBytes - 1u) & ~static_cast<std::uintptr_t>(BlockBytes - 1u));
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(data, GuestBytes);
#endif
        Require(data != nullptr, "buffer whole window load: cannot allocate guest pages");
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

void Dispatch(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData, const ShaderRecompiler::ShaderComputeStageInfo& compute, std::uint32_t waveSize, std::uint32_t groupsX, std::uint32_t groupsY) {
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {waveSize, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    device.Dispatch(ShaderRecompiler::Recompile(request), groupsX, groupsY, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
}

void StoreImage(AgcDriver::VulkanDevice& device, std::uint64_t address) {
    std::vector<std::uint32_t> userData{
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (FormatRgba16Float << 20u) | (((Width - 1u) & 3u) << 30u),
        ((Width - 1u) >> 2u) | ((Height - 1u) << 14u),
        0xfacu | (Standard64KB << 20u) | (Type2D << 28u),
    };
    userData.resize(14u, 0u);
    userData[13] = 7u;
    Dispatch(device, ImageCode, userData, {{8, 8, 1}, 0u, {true, true, true}, false, 1}, 32u, Width / 8u, Height / 8u);
}

void Run(AgcDriver::VulkanDevice& device, const Pages& pages, std::uint32_t waveSize) {
    const auto name = "buffer whole window load wave" + std::to_string(waveSize) + ": ";
    std::memset(pages.Block(0), 0, GuestBytes);
    auto* loaded = reinterpret_cast<std::uint32_t*>(pages.Block(LoadedBlock));
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) loaded[lane] = Marker | lane;
    StoreImage(device, pages.Address(ImageBlock));
    Require(StorageTexture::AnyPendingInside(pages.Address(ImageBlock), ImageBytes, nullptr), name + "the image has no result pending before the load");
    const auto window = pages.Address(LoadedBlock);
    const auto result = pages.Address(ResultBlock);
    const std::vector<std::uint32_t> userData{
        static_cast<std::uint32_t>(window), static_cast<std::uint32_t>(window >> 32u) & 0xffffu, 0u, 0u,
        static_cast<std::uint32_t>(result), static_cast<std::uint32_t>(result >> 32u) & 0xffffu, Lanes * 4u, 0x31016facu,
    };
    Dispatch(device, LoadCode, userData, {{Lanes, 1, 1}, 0u, {false, false, false}, false, 1}, waveSize, 1u, 1u);
    Require(StorageTexture::AnyPendingInside(pages.Address(ImageBlock), ImageBytes, nullptr), name + "the load stored an image it does not read");
    device.WaitIdle();
    GuestMemory::FlushGpuWrites(pages.Address(0), GuestBytes);
    const auto* results = reinterpret_cast<const std::uint32_t*>(pages.Block(ResultBlock));
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) Require(results[lane] == (Marker | lane), name + "lane " + std::to_string(lane) + " loaded " + Hex(results[lane]) + ", expected " + Hex(Marker | lane));
    const std::span<const std::uint8_t> image(pages.Block(ImageBlock), ImageBytes);
    Require(std::any_of(image.begin(), image.end(), [](std::uint8_t byte) { return byte != 0u; }), name + "the image's results never reached guest memory");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!GuestMemory::WriteWatched()) {
            std::puts("guest writes are not watched, skipping the whole window load tests");
            return VulkanTestSkipped;
        }
        const Pages pages;
        for (const std::uint32_t wave : {32u, 64u}) Run(*device, pages, wave);
        std::puts("buffer whole window load tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
