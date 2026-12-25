#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::size_t BlockBytes = 65536;

constexpr std::uint32_t Workgroups = 16;
constexpr std::uint32_t Threads = 64;
constexpr std::uint32_t Readers = (Workgroups - 1u) * Threads;

alignas(256) constexpr std::array<std::uint32_t, 60> AcquireAfterAtomicCode{
    0x7e040280u, 0x34020087u, 0x4a0202ffu, 0x00000100u, 0x7e0a0280u, 0xbe840380u, 0xbf068002u, 0xbf840013u,
    0xdcc98004u, 0x06000502u, 0xbf8c3f70u, 0x7d880cffu, 0x000003c0u, 0xbf860004u, 0x80048104u, 0xbf0aff04u,
    0x00004e20u, 0xbf85fff6u, 0x7e0a0287u, 0xdcc18000u, 0x06000501u, 0xbf8c3f70u, 0xbbfd0000u, 0x7e0a0281u,
    0xdcc88000u, 0x00000502u, 0xbf810000u, 0xdc308000u, 0x03000001u, 0xbf8c3f70u, 0x360806ffu, 0x00000100u,
    0x4a080881u, 0xdcc88004u, 0x00000402u, 0xdcc98000u, 0x06000502u, 0xbf8c3f70u, 0xe1c80000u, 0x00000000u,
    0xe1c40000u, 0x00000000u, 0x7d8a0cc0u, 0xbf860005u, 0x80048104u, 0xbf0aff04u, 0x00004e20u, 0xbf85fff3u,
    0xbf810000u, 0xdc308000u, 0x07000001u, 0xbf8c3f70u, 0x7e080281u, 0xdcc88008u, 0x00000402u, 0x7d8a0e87u,
    0x02080905u, 0xdcc8800cu, 0x00000402u, 0xbf810000u,
};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "acquire after atomic: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }
    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(block, 0, MEM_RELEASE);
#else
        std::free(block);
#endif
    }
    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;
    std::uint8_t* Data() { return block; }

private:
    std::uint8_t* block = nullptr;
};

void Run(AgcDriver::VulkanDevice& device, GuestBlock& guest) {
    std::memset(guest.Data(), 0, BlockBytes);
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(guest.Data()));
    const std::vector<std::uint32_t> userData{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u)};
    const std::span<const std::uint32_t> code(AcquireAfterAtomicCode);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0, {true, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {64, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, Workgroups, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    std::array<std::uint32_t, 4> words{};
    std::memcpy(words.data(), guest.Data(), sizeof(words));
    const auto [flag, ready, seen, stale] = words;
    std::printf("flag %u, ready %u, seen %u, stale %u\n", flag, ready, seen, stale);
    Require(flag == Threads && ready == Readers, "acquire after atomic: the dispatch did not run every lane");
    Require(seen != 0u, "acquire after atomic: no lane saw the flag");
    Require(stale == 0u, "acquire after atomic: " + std::to_string(stale) + " of " + std::to_string(seen) + " lanes saw the flag and then loaded the value from before it was set");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (device->DriverId() == VK_DRIVER_ID_NVIDIA_PROPRIETARY) {
            std::puts("skipped, the device reports NVIDIA's proprietary driver, which returns a cached value for the plain load after the fence");
            return VulkanTestSkipped;
        }
        GuestBlock guest;
        Run(*device, guest);
        std::puts("acquire after atomic tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
