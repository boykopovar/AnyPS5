#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/ShaderMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "Recompiler.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <iostream>
#include <optional>
#include <span>
#include <string>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::size_t BlockBytes = 65536;
constexpr std::uintptr_t GcnAddressLimit = std::uintptr_t{1} << 44u;
constexpr std::uint32_t Untouched = 0xdeadbeefu;
constexpr std::uint32_t OutputWord = 32u;
constexpr std::uint32_t SourceWord = 128u;

alignas(256) constexpr std::array<std::uint32_t, 16> Code{
    0x7e040208u, 0x7e060209u,
    0xe0308004u, 0x0a010102u,
    0xe0388000u, 0x0a010402u,
    0xbf8c0f70u,
    0xe0700000u, 0x80000100u,
    0xe0780010u, 0x80000400u,
    0xe0708040u, 0x0a000102u,
    0xbf8c0f70u, 0xbf810000u,
};

class LowBlock {
public:
    LowBlock() : block(static_cast<std::uint32_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, BlockBytes))) {
        Require(block != nullptr, "GCN MUBUF addr64: cannot allocate the buffer block in the guest arena");
        GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, 0x04u, BlockBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    ~LowBlock() {
        GuestAllocations::Mutation().Remove(block);
        GuestArena::GuestArenaReset_nid_postfix(block, BlockBytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, BlockBytes);
    }

    LowBlock(const LowBlock&) = delete;
    LowBlock& operator=(const LowBlock&) = delete;

    std::uint32_t* Words() const { return block; }
    bool Addressable() const { return reinterpret_cast<std::uintptr_t>(block) + BlockBytes <= GcnAddressLimit; }

private:
    std::uint32_t* block = nullptr;
};

std::array<std::uint32_t, 4> Descriptor(const std::uint32_t* data, std::uint32_t records) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), records, 0x00027facu};
}

std::uint32_t Read(const std::uint32_t* data) {
    std::uint32_t word = 0;
    AgcDriver::GuestMemory::Read(reinterpret_cast<std::uintptr_t>(data), std::as_writable_bytes(std::span(&word, 1)), 4);
    return word;
}

void Run(AgcDriver::VulkanDevice& device, const LowBlock& block, std::int64_t offset, std::uint32_t soffset, std::uint32_t records) {
    auto* const words = block.Words();
    for (std::uint32_t index = 0; index < 256u; ++index) words[index] = index < SourceWord - 32u ? Untouched : 0x5a000000u + index;
    const auto output = Descriptor(words + OutputWord, 64u);
    const auto source = Descriptor(words + SourceWord, records);
    std::array<std::uint32_t, 11> userData{};
    std::copy(output.begin(), output.end(), userData.begin());
    std::copy(source.begin(), source.end(), userData.begin() + 4);
    const auto vaddr = static_cast<std::uint64_t>(offset - static_cast<std::int64_t>(soffset));
    userData[8] = static_cast<std::uint32_t>(vaddr);
    userData[9] = static_cast<std::uint32_t>(vaddr >> 32u);
    userData[10] = soffset;
    const ShaderRecompiler::ShaderComputeStageInfo compute{{64u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(Code.data()), Code, 0, {}},
        {64u, 0, userData, compute, std::nullopt, std::nullopt, {}},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    AgcDriver::ShaderMemory memory({});
    const auto capture = memory.Capture(request);
    const auto regions = memory.Regions();
    request.context.memory = regions;
    const auto result = ShaderRecompiler::Recompile(request, *capture);
    device.Dispatch(*result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Code.data()));
    device.WaitIdle();
    const auto check = [&](std::int64_t word, std::uint32_t expected, const char* what) {
        const auto got = Read(words + word);
        if (got == expected) return;
        char text[256];
        std::snprintf(text, sizeof(text), "GCN MUBUF addr64, offset %lld, SOFFSET 0x%08x, %u records: %s is 0x%08x, expected 0x%08x", static_cast<long long>(offset), soffset, records, what, got, expected);
        Require(false, text);
    };
    const auto shift = offset / 4;
    const auto loaded = 0x5a000000u + static_cast<std::uint32_t>(SourceWord + shift);
    check(OutputWord, loaded + 1u, "buffer_load_dword");
    for (std::uint32_t index = 0; index < 4u; ++index) check(OutputWord + 4u + index, loaded + index, "a buffer_load_dwordx4 component");
    check(OutputWord + 16 + shift, loaded + 1u, "the buffer_store_dword target");
    check(OutputWord + 15 + shift, Untouched, "the word before the buffer_store_dword target");
    check(OutputWord + 17 + shift, Untouched, "the word after the buffer_store_dword target");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        ShaderRecompiler::SetGcnGuestShaders(true);
        const LowBlock block;
        if (!block.Addressable()) {
            Require(GuestArena::GuestAddressOffset != 0, "GCN MUBUF addr64: the guest arena block lies above the 44-bit GCN V# address range");
            std::puts("skipped, the ASan guest arena offset places the block above the 44-bit GCN V# address range");
            return VulkanTestSkipped;
        }
        for (const std::int64_t offset : {0, 16, -16}) {
            for (const auto soffset : {0u, 8u, 0xfffffff0u}) {
                for (const auto records : {64u, 0u}) Run(*device, block, offset, soffset, records);
            }
        }
        std::puts("GCN MUBUF addr64 tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
