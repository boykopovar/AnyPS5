#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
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
#include <cstring>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Size = 64;
constexpr std::uint32_t Levels = 5;
constexpr std::uint32_t Columns = Size + 8u;
constexpr std::uint32_t Mips = Levels + 2u;
constexpr std::uint32_t Threads = Columns * Mips;
constexpr std::uint32_t RowWords = 8;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t Type1D = 8;
constexpr std::uint32_t IdentitySwizzle = 0xfacu;
constexpr std::size_t TexelBytes = 16384;
constexpr std::size_t BlockBytes = 65536;
constexpr std::uint8_t Fill = 0xcd;
constexpr std::array<std::uint32_t, 5> Rows{0u, 1u, 2u, 63u, 0xffffffffu};
constexpr std::array<std::uint32_t, 5> Slices{0u, 1u, 0u, 2u, 0xffffffffu};

alignas(256) std::array<std::uint32_t, Threads * RowWords> Input{};

constexpr std::array<std::uint32_t, 9> StoreCode(std::uint32_t instruction) {
    return {0x34020085u, 0xe0381000u, 0x80001401u, 0xe0301010u, 0x80001801u, 0xbf8c3f70u, instruction, 0x00011814u, 0xbf810000u};
}

struct Address {
    const char* name;
    bool row;
    bool slice;
    alignas(256) std::array<std::uint32_t, 9> code;
};

constinit std::array<Address, 4> Addresses{{
    {"1D", false, false, StoreCode(0xf0241100u)},
    {"2D", true, false, StoreCode(0xf0241108u)},
    {"2D array", true, true, StoreCode(0xf0241128u)},
    {"3D", true, true, StoreCode(0xf0241110u)},
}};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "image store mip line: cannot allocate the guest block");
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

std::uint32_t Value(std::uint32_t x, std::uint32_t mip) {
    return 0x10000u + (mip << 8u) + x;
}

std::uint32_t SliceOf(std::uint32_t x, std::uint32_t mip) {
    return Slices[(x + mip) % Slices.size()];
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::array<std::uint32_t, 8> LineDescriptor(const void* data) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32UInt << 20u) | (((Size - 1u) & 3u) << 30u),
        (Size - 1u) >> 2u,
        IdentitySwizzle | ((Levels - 1u) << 16u) | (Type1D << 28u),
        0u,
        (Levels - 1u) << 4u,
        0u,
        0u,
    };
}

void Dispatch(AgcDriver::VulkanDevice& device, const Address& address, std::uint8_t* texels, std::size_t bytes) {
    for (std::uint32_t mip = 0; mip < Mips; ++mip) {
        for (std::uint32_t x = 0; x < Columns; ++x) {
            auto* next = &Input[(mip * Columns + x) * RowWords];
            next[4] = Value(x, mip);
            *next++ = x;
            if (address.row) *next++ = Rows[x % Rows.size()];
            if (address.slice) *next++ = SliceOf(x, mip);
            *next = mip;
        }
    }
    std::fill(texels, texels + TexelBytes, Fill);
    std::vector<std::uint32_t> userData(16, 0u);
    const auto buffer = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
    const auto texture = LineDescriptor(texels);
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    const std::span<const std::uint32_t> code(address.code);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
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
    AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(texels), bytes, nullptr, "test");
    device.WaitIdle();
}

void Check(const Address& address, const std::uint8_t* texels) {
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(LineDescriptor(texels)));
    const std::string prefix = std::string("image_store_mip ") + address.name + " through a 1D T#: ";
    const std::uint32_t fill = 0x01010101u * Fill;
    for (std::uint32_t level = 0; level < Levels; ++level) {
        for (std::uint32_t x = 0; x < (Size >> level); ++x) {
            std::uint32_t actual = 0;
            std::memcpy(&actual, texels + geometry.mips.at(level).tiledOffset + x * 4u, 4u);
            const auto expected = address.slice && SliceOf(x, level) != 0u ? fill : Value(x, level);
            Require(actual == expected, prefix + "mip " + std::to_string(level) + " texel " + std::to_string(x) + " is " + std::to_string(actual) + ", expected " + std::to_string(expected));
        }
    }
    for (std::size_t offset = 0; offset < TexelBytes; offset += 4u) {
        std::uint32_t actual = 0;
        std::memcpy(&actual, texels + offset, 4u);
        bool inside = false;
        for (std::uint32_t level = 0; level < Levels; ++level) {
            const auto begin = geometry.mips.at(level).tiledOffset;
            inside = inside || (offset >= begin && offset < begin + (Size >> level) * 4u);
        }
        Require(inside || actual == fill, prefix + "byte " + std::to_string(offset) + " outside the levels was written");
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        GuestBlock block;
        auto* texels = block.Data();
        const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(LineDescriptor(texels)));
        Require(geometry.guestBytes <= TexelBytes, "image store mip line: the texture does not fit the texel storage");
        for (const auto& address : Addresses) {
            Dispatch(*device, address, texels, geometry.guestBytes);
            Check(address, texels);
        }
        std::puts("image store mip line tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
