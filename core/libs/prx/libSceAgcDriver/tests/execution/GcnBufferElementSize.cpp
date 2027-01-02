#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/ShaderMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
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

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::size_t BlockBytes = 65536;
constexpr std::uintptr_t GcnAddressLimit = std::uintptr_t{1} << 44u;
constexpr std::uint32_t Stride = 64;
constexpr std::uint32_t Records = 32;

struct Access {
    std::uint32_t elementSize;
    std::uint32_t indexStride;
    std::uint32_t index;
    std::uint32_t offset;
};

constexpr Access Accesses[]{
    {1u, 0u, 1u, 4u},
    {2u, 0u, 1u, 4u},
    {2u, 0u, 11u, 24u},
    {3u, 0u, 1u, 4u},
    {3u, 0u, 11u, 56u},
    {3u, 1u, 21u, 28u},
};

constexpr Access WideAccesses[]{
    {2u, 0u, 1u, 0u},
    {2u, 0u, 1u, 4u},
    {3u, 0u, 1u, 0u},
    {3u, 0u, 11u, 8u},
    {3u, 1u, 21u, 28u},
};

alignas(256) constexpr std::array<std::uint32_t, 8> Code{
    0x7e000208u, 0x7e020209u,
    0xe0303000u, 0x80010200u,
    0xbf8c0f70u,
    0xe0700000u, 0x80000200u,
    0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 8> LoadFourCode{
    0x7e000208u, 0x7e020209u,
    0xe0383000u, 0x80010200u,
    0xbf8c0f70u,
    0xe0780000u, 0x80000200u,
    0xbf810000u,
};

constexpr std::array<std::uint32_t, 2> StoredWords{0x51515151u, 0x62626262u};

alignas(256) constexpr std::array<std::uint32_t, 9> StoreTwoCode{
    0x7e000208u, 0x7e020209u,
    0x7e0402ffu, StoredWords[0],
    0x7e0602ffu, StoredWords[1],
    0xe0743000u, 0x80010200u,
    0xbf810000u,
};

class LowBlock {
public:
    LowBlock() : block(static_cast<std::uint32_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, BlockBytes))) {
        Require(block != nullptr, "GCN swizzled buffer: cannot allocate the buffer block in the guest arena");
        GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, 0x04u, BlockBytes);
    }

    ~LowBlock() {
        GuestArena::GuestArenaReset_nid_postfix(block, BlockBytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, BlockBytes);
    }

    LowBlock(const LowBlock&) = delete;
    LowBlock& operator=(const LowBlock&) = delete;

    std::uint32_t* Output() const { return block; }
    std::uint32_t* Source() const { return block + 64; }
    bool Addressable() const { return reinterpret_cast<std::uintptr_t>(block) + BlockBytes <= GcnAddressLimit; }

private:
    std::uint32_t* block = nullptr;
};

std::array<std::uint32_t, 4> Descriptor(const std::uint32_t* data, std::uint32_t word1, std::uint32_t records, std::uint32_t word3) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | word1, records, 0x00027facu | word3};
}

std::uint32_t SwizzledByte(const Access& access) {
    const auto element = 2u << access.elementSize;
    const auto indices = 8u << access.indexStride;
    return (access.index / indices * Stride + access.offset / element * element) * indices + access.index % indices * element + access.offset % element;
}
std::uint32_t Read(const std::uint32_t* data) {
    std::uint32_t word = 0;
    AgcDriver::GuestMemory::Read(reinterpret_cast<std::uintptr_t>(data), std::as_writable_bytes(std::span(&word, 1)), 4);
    return word;
}

void Dispatch(AgcDriver::VulkanDevice& device, const LowBlock& block, const Access& access, std::span<const std::uint32_t> code) {
    std::fill_n(block.Output(), 4, 0xdeadbeefu);
    for (std::uint32_t word = 0; word < Stride * Records / 4u; ++word) block.Source()[word] = word * 4u;
    const auto output = Descriptor(block.Output(), 0u, 64u, 0u);
    const auto source = Descriptor(block.Source(), (Stride << 16u) | (1u << 31u), Records, (access.elementSize << 19u) | (access.indexStride << 21u));
    std::array<std::uint32_t, 10> userData{};
    std::copy(output.begin(), output.end(), userData.begin());
    std::copy(source.begin(), source.end(), userData.begin() + 4);
    userData[8] = access.index;
    userData[9] = access.offset;
    const ShaderRecompiler::ShaderComputeStageInfo compute{{64u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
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
    device.Dispatch(*result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void Run(AgcDriver::VulkanDevice& device, const LowBlock& block, const Access& access) {
    Dispatch(device, block, access, Code);
    const auto loaded = Read(block.Output());
    char what[160];
    std::snprintf(what, sizeof(what), "GCN swizzled buffer, ELEMENT_SIZE %u INDEX_STRIDE %u index %u offset %u: read byte %u, expected %u",
        access.elementSize, access.indexStride, access.index, access.offset, loaded, SwizzledByte(access));
    Require(loaded == SwizzledByte(access), what);
}

void RunWide(AgcDriver::VulkanDevice& device, const LowBlock& block, const Access& access) {
    const auto byteOf = [&](std::uint32_t word) { return SwizzledByte({access.elementSize, access.indexStride, access.index, access.offset + word * 4u}); };
    const auto check = [&](const char* name, std::uint32_t word, std::uint32_t found, std::uint32_t expected) {
        char what[200];
        std::snprintf(what, sizeof(what), "GCN swizzled buffer, ELEMENT_SIZE %u INDEX_STRIDE %u index %u offset %u: %s %u holds 0x%x, expected 0x%x",
            access.elementSize, access.indexStride, access.index, access.offset, name, word, found, expected);
        Require(found == expected, what);
    };
    Dispatch(device, block, access, LoadFourCode);
    for (std::uint32_t word = 0; word < 4u; ++word) check("loaded dword", word, Read(block.Output() + word), byteOf(word));
    Dispatch(device, block, access, StoreTwoCode);
    for (std::uint32_t word = 0; word < Stride * Records / 4u; ++word) {
        const auto expected = word * 4u == byteOf(0) ? StoredWords[0] : word * 4u == byteOf(1) ? StoredWords[1] : word * 4u;
        check("buffer dword after the store", word, Read(block.Source() + word), expected);
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        ShaderRecompiler::SetGcnGuestShaders(true);
        const LowBlock block;
        if (!block.Addressable()) {
            Require(GuestArena::GuestAddressOffset != 0, "GCN swizzled buffer: the guest arena block lies above the 44-bit GCN V# address range");
            std::puts("skipped, the ASan guest arena offset places the block above the 44-bit GCN V# address range");
            return VulkanTestSkipped;
        }
        for (const auto& access : Accesses) Run(*device, block, access);
        for (const auto& access : WideAccesses) RunWide(*device, block, access);
        std::puts("GCN swizzled buffer tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
