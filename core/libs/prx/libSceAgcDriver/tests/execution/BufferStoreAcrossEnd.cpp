#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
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
#include <initializer_list>
#include <iostream>
#include <span>
#include <stdexcept>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;
namespace GuestMemory = AgcDriver::GuestMemory;

constexpr std::uint32_t Lanes = 32u;
constexpr std::size_t BlockBytes = 65536u;
constexpr std::size_t GuestBytes = BlockBytes;
constexpr std::uint32_t Stored = 0xa5a5a5a5u;
constexpr std::uint8_t Before = 0x11u;
constexpr std::uint32_t UncheckedWord3 = 0x21016facu;

alignas(256) constexpr std::array<std::uint32_t, 4> Code{0x7e020205u, 0xe0700000u, 0x04000100u, 0xbf810000u};

class Pages {
public:
    Pages() {
#ifdef _WIN32
        data = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(GuestBytes, BlockBytes));
        if (data != nullptr) GuestArena::GuestArenaCommit_nid_postfix(data, GuestBytes, PAGE_READWRITE, GuestBytes);
#else
        mapped = static_cast<std::uint8_t*>(mmap(nullptr, GuestBytes + BlockBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(mapped != MAP_FAILED, "buffer store across end: cannot map guest pages");
        data = reinterpret_cast<std::uint8_t*>((reinterpret_cast<std::uintptr_t>(mapped) + BlockBytes - 1u) & ~static_cast<std::uintptr_t>(BlockBytes - 1u));
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(data, GuestBytes);
#endif
        Require(data != nullptr, "buffer store across end: cannot allocate guest pages");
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

    [[nodiscard]] std::uint8_t* Data() const { return data; }

private:
    std::uint8_t* data = nullptr;
#ifndef _WIN32
    std::uint8_t* mapped = nullptr;
#endif
};

struct Case {
    std::uint32_t begin;
    std::uint32_t end;
};

void Dispatch(AgcDriver::VulkanDevice& device, std::uint64_t address, std::uint32_t bytes, std::uint32_t offset) {
    const std::array<std::uint32_t, 6> userData{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u) & 0xffffu, bytes, UncheckedWord3, offset, Stored};
    const std::span<const std::uint32_t> code(Code);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {Lanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    device.Dispatch(ShaderRecompiler::Recompile(request), 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
}

bool ReaderWaits(AgcDriver::VulkanDevice& device, std::uint8_t* data, const Case& test) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    const auto last = test.end & ~3u;
    const auto beside = 4u - test.end % 4u;
    std::memset(data, Before, 64);
    Dispatch(device, address + test.begin, test.end - test.begin, last - test.begin);
    GuestMemory::FlushGpuWrites(address + test.end, beside);
    std::array<std::uint8_t, 4> seen{};
    std::memcpy(seen.data(), data + test.end, beside);
    device.WaitIdle();
    const bool stored = data[test.end] != Before;
    if (std::memcmp(seen.data(), data + test.end, beside) == 0) return stored;
    char text[200];
    std::snprintf(text, sizeof(text), "buffer store across end: a read of the %u bytes behind a buffer at bytes %u to %u gave 0x%02x while a store of its last DWORD was pending, the memory holds 0x%02x after it", beside, test.begin, test.end, seen[0], data[test.end]);
    throw std::runtime_error(text);
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const Pages pages;
        bool stored = false;
        for (const auto& test : {Case{0u, 5u}, Case{0u, 6u}, Case{0u, 7u}, Case{4u, 9u}, Case{2u, 7u}}) stored = ReaderWaits(*device, pages.Data(), test) || stored;
        if (!stored) {
            std::puts("skipped, no store reached the bytes behind its buffer on this device");
            return VulkanTestSkipped;
        }
        std::puts("buffer store across end tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
