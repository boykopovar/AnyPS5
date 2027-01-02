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
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <span>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::size_t BlockBytes = 64 * 1024;
constexpr std::size_t ResultOffset = BlockBytes / 2;
constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Before = 0x40u;
constexpr std::uint32_t Value = 0x100u;
constexpr std::uint32_t GlobalStoreByte = 0xdc608000u;
constexpr std::uint32_t GlobalStoreShort = 0xdc688000u;
constexpr std::uint32_t GlobalStoreDword = 0xdc708000u;
constexpr std::uint32_t GlobalStoreDwordx2 = 0xdc748000u;
constexpr std::uint32_t GlobalAtomicAdd = 0xdcc88000u;
constexpr std::uint32_t FlatStoreDword = 0xdc700000u;
constexpr std::uint32_t FlatStoreDwordx2 = 0xdc740000u;
constexpr std::uint32_t BufferStoreDword = 0xe0701000u;
constexpr std::uint32_t BufferStoreFormatX = 0xe0101000u;
constexpr std::uint32_t GlobalOperands = 0x00040201u;
constexpr std::uint32_t FlatOperands = 0x007d0208u;
constexpr std::uint32_t WholeWindowOperands = 0x80030201u;

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "buffer load after global store: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }
    ~GuestBlock() { GuestAllocations::Mutation().Remove(block); }
    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;
    std::uint8_t* Data() { return block; }

private:
    std::uint8_t* block = nullptr;
};

struct Case {
    const char* name;
    std::uint32_t write;
    std::uint32_t operands;
    std::uint32_t kept;
    std::uint32_t dwords = 1u;
    std::uint32_t loadedDword = 0u;
};

std::array<std::uint32_t, 4> BufferDescriptor(std::uint64_t address, std::uint32_t bytes) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

void Run(AgcDriver::VulkanDevice& device, GuestBlock& guest, const Case& test) {
    auto* data = reinterpret_cast<std::uint32_t*>(guest.Data());
    std::fill_n(data, BlockBytes / 4u, Before);
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
    const auto source = BufferDescriptor(address, Threads * test.dwords * 4u);
    const auto addressShift = 0x34020081u + test.dwords;
    const auto load = 0xe0301000u | (test.loadedDword * 4u);
    const auto results = BufferDescriptor(address + ResultOffset, Threads * 8u);
    std::vector<std::uint32_t> userData(14, 0u);
    std::copy(source.begin(), source.end(), userData.begin());
    userData[4] = static_cast<std::uint32_t>(address);
    userData[5] = static_cast<std::uint32_t>(address >> 32u);
    std::copy(results.begin(), results.end(), userData.begin() + 8);
    std::copy_n(source.begin(), 2, userData.begin() + 12);
    const std::vector<std::uint32_t> code{
        0xbe8e03c1u, 0xbe8f03ffu, source[3], addressShift, 0x4a0400ffu, Value, 0x4a060481u, 0x4a100204u, 0x7e120205u, load, 0x80000401u, 0xbf8c0000u, test.write, test.operands, 0xbbfd0000u,
        load, 0x80000501u, 0xbf8c0000u, 0x340c0083u, 0xe0741000u, 0x80020406u, 0xbbfd0000u, 0xbf810000u,
    };
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(std::span(code))}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    const auto* loaded = data + ResultOffset / 4u;
    for (std::uint32_t lane = 0; lane < Threads; ++lane) {
        char message[160];
        for (std::uint32_t dword = 0; dword < test.dwords; ++dword) {
            const auto left = data[lane * test.dwords + dword];
            const auto expected = Value + lane + test.kept + dword;
            std::snprintf(message, sizeof(message), "%s: lane %u left 0x%08x in dword %u, expected 0x%08x", test.name, lane, left, dword, expected);
            Require(left == expected, message);
        }
        const auto written = Value + lane + test.kept + test.loadedDword;
        std::snprintf(message, sizeof(message), "%s: lane %u loaded 0x%08x before the write, expected 0x%08x", test.name, lane, loaded[lane * 2u], Before);
        Require(loaded[lane * 2u] == Before, message);
        std::snprintf(message, sizeof(message), "%s: lane %u loaded 0x%08x after the write, expected 0x%08x", test.name, lane, loaded[lane * 2u + 1u], written);
        Require(loaded[lane * 2u + 1u] == written, message);
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        GuestBlock guest;
        Run(*device, guest, {"global_store_dword", GlobalStoreDword, GlobalOperands, 0u});
        Run(*device, guest, {"global_store_byte", GlobalStoreByte, GlobalOperands, 0u - Value});
        Run(*device, guest, {"global_store_short", GlobalStoreShort, GlobalOperands, 0u});
        Run(*device, guest, {"global_store_dwordx2", GlobalStoreDwordx2, GlobalOperands, 0u, 2u});
        Run(*device, guest, {"global_store_dwordx2, second dword", GlobalStoreDwordx2, GlobalOperands, 0u, 2u, 1u});
        Run(*device, guest, {"flat_store_dword", FlatStoreDword, FlatOperands, 0u});
        Run(*device, guest, {"flat_store_dwordx2", FlatStoreDwordx2, FlatOperands, 0u, 2u});
        Run(*device, guest, {"flat_store_dwordx2, second dword", FlatStoreDwordx2, FlatOperands, 0u, 2u, 1u});
        Run(*device, guest, {"global_atomic_add", GlobalAtomicAdd, GlobalOperands, Before});
        Run(*device, guest, {"buffer_store_dword over the whole window", BufferStoreDword, WholeWindowOperands, 0u});
        Run(*device, guest, {"buffer_store_format_x over the whole window", BufferStoreFormatX, WholeWindowOperands, 0u});
        std::puts("buffer load after global store tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
