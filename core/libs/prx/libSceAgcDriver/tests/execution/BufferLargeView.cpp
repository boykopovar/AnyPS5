#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <span>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Lanes = 32u;
constexpr std::uint32_t ActiveLanes = 13u;
constexpr std::uint32_t RecordDwords = 13u;
constexpr std::uint32_t Marker = 0xc0001000u;
constexpr std::uint32_t ViewBytes = 0x80000000u;
constexpr std::size_t BlockBytes = 65536u;
constexpr std::size_t GuestBytes = ViewBytes + BlockBytes;
constexpr std::size_t CheckedDwords = BlockBytes / 4u;

alignas(256) constexpr std::array<std::uint32_t, 8> Code{
    0x7da80004u, 0x160200b4u, 0x380400ffu, Marker, 0xe0701000u, 0x80000201u, 0xbf810000u, 0xbf810000u,
};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        base = VirtualAlloc(nullptr, GuestBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
        base = mmap(nullptr, GuestBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (base == MAP_FAILED) base = nullptr;
#endif
        if (base != nullptr) GuestAllocations::Mutation().Add(base, GuestBytes, true, true, true);
    }

    ~GuestBlock() {
        if (base == nullptr) return;
        GuestAllocations::Mutation().Remove(base);
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, GuestBytes);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    [[nodiscard]] std::uint32_t* Dwords() const { return static_cast<std::uint32_t*>(base); }

private:
    void* base = nullptr;
};

void Check(std::span<const std::uint32_t> dwords, bool start, const std::string& run) {
    for (std::uint32_t dword = 0; dword < dwords.size(); ++dword) {
        const bool stored = start && dword % RecordDwords == 0u && dword / RecordDwords < ActiveLanes;
        const auto expected = stored ? Marker | dword / RecordDwords : 0u;
        Require(dwords[dword] == expected, "buffer large view " + run + ": dword " + std::to_string(dword) + (start ? " of the view is " : " of its end is ") + Hex(dwords[dword]) + ", expected " + Hex(expected));
    }
}

void Run(AgcDriver::VulkanDevice& device, std::uint32_t* guest, std::uint32_t waveSize) {
    const std::span<std::uint32_t> start(guest, CheckedDwords);
    const std::span<std::uint32_t> end(guest + (GuestBytes - 2u * BlockBytes) / 4u, 2u * CheckedDwords);
    std::fill(start.begin(), start.end(), 0u);
    const auto view = BufferDescriptor(guest, ViewBytes);
    const std::vector<std::uint32_t> userData{view[0], view[1], view[2], view[3], ActiveLanes};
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
    device.Dispatch(ShaderRecompiler::Recompile(request), 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    const auto run = "wave" + std::to_string(waveSize);
    Check(start, true, run);
    Check(end, false, run);
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (device->StorageBufferRangeLimit() < ViewBytes) {
            std::puts("the device binds storage buffers of less than 2 GiB, skipping the large buffer view tests");
            return VulkanTestSkipped;
        }
        const GuestBlock guest;
        if (guest.Dwords() == nullptr) {
            std::puts("no 2 GiB guest block, skipping the large buffer view tests");
            return VulkanTestSkipped;
        }
        for (const std::uint32_t wave : {32u, 64u}) Run(*device, guest.Dwords(), wave);
        std::puts("buffer large view tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
