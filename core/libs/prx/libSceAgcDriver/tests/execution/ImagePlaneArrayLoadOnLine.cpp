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

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Levels = 5;
constexpr std::uint32_t RowWords = 16;
constexpr std::uint32_t AliasOutput = 8;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t Type1D = 8;
constexpr std::uint32_t IdentitySwizzle = 0xfacu;
constexpr std::size_t TexelBytes = 16384;
constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t Sentinel = 0xdeadbeefu;
constexpr std::array<std::uint32_t, 5> Rows{0u, 1u, 2u, 63u, 0xffffffffu};
constexpr std::array<std::uint32_t, 5> Slices{0u, 1u, 2u, 5u, 0xffffffffu};
constexpr std::array<std::uint32_t, 2> Extents{0u, 3u};
constexpr std::array<std::uint32_t, 2> Waves{32u, 64u};

alignas(256) std::array<std::uint32_t, 64 * RowWords> Buffer{};

alignas(256) constexpr std::array<std::uint32_t, 12> ArrayLoadCode{
    0x34020086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u,
    0xf0001f28u, 0x00011404u, 0xbf8c3f70u,
    0xe0781010u, 0x80001401u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 12> ArrayLoadMipCode{
    0x34020086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u,
    0xf0041f28u, 0x00011404u, 0xbf8c3f70u,
    0xe0781010u, 0x80001401u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 19> Alias2DCode{
    0x34020086u, 0xe0381000u, 0x80000401u, 0xe0381010u, 0x80001001u, 0xbf8c3f70u,
    0x7e100304u, 0x7e120281u, 0x7e140280u,
    0xf0201f08u, 0x00011008u, 0xbbfd0000u,
    0xf0001f08u, 0x00011404u, 0xbf8c3f70u,
    0xe0781020u, 0x80001401u, 0xbf810000u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 19> Alias2DArrayCode{
    0x34020086u, 0xe0381000u, 0x80000401u, 0xe0381010u, 0x80001001u, 0xbf8c3f70u,
    0x7e100304u, 0x7e120281u, 0x7e140280u,
    0xf0201f28u, 0x00011008u, 0xbbfd0000u,
    0xf0001f28u, 0x00011404u, 0xbf8c3f70u,
    0xe0781020u, 0x80001401u, 0xbf810000u, 0xbf810000u,
};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "image plane array load on line: cannot allocate the guest block");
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

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

std::uint32_t TexelValue(std::uint32_t mip, std::uint32_t x) {
    return 0x33000000u + (mip << 12u) + x * 3u + 1u;
}

std::uint32_t AliasValue(std::uint32_t x) {
    return 0x7a000000u | (x * 17u + 5u);
}

void FillTexels(std::uint8_t* texels, std::uint32_t levels) {
    std::fill_n(texels, TexelBytes, std::uint8_t{0});
    const auto layouts = AgcDriver::Graphics::ComputeMipLayout(AgcDriver::Graphics::TextureTileMode::kLinear, Format32UInt, Width, 1u, levels);
    for (std::uint32_t mip = 0; mip < levels; ++mip) {
        const auto extent = std::max(1u, Width >> mip);
        for (std::uint32_t x = 0; x < extent; ++x) {
            const auto value = TexelValue(mip, x);
            std::memcpy(texels + layouts.at(mip).tiledOffset + static_cast<std::size_t>(x) * 4u, &value, 4u);
        }
    }
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::array<std::uint32_t, 8> LineDescriptor(const void* data, std::uint32_t levels, std::uint32_t extent) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32UInt << 20u) | (((Width - 1u) & 3u) << 30u),
        (extent << 14u) | ((Width - 1u) >> 2u),
        IdentitySwizzle | ((levels - 1u) << 16u) | (Type1D << 28u),
        extent,
        (levels - 1u) << 4u,
        0u,
        0u,
    };
}

void Dispatch(AgcDriver::VulkanDevice& device, std::uint8_t* texels, std::span<const std::uint32_t> code, std::uint32_t waveSize, std::uint32_t levels, std::uint32_t extent) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto buffer = BufferDescriptor(Buffer.data(), static_cast<std::uint32_t>(waveSize * RowWords * 4u));
    const auto texture = LineDescriptor(texels, levels, extent);
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{waveSize, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {waveSize, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void CheckLoad(AgcDriver::VulkanDevice& device, std::uint8_t* texels, bool withMip, std::uint32_t waveSize, std::uint32_t extent) {
    const std::uint32_t levels = withMip ? Levels : 1u;
    FillTexels(texels, levels);
    for (std::uint32_t tid = 0; tid < waveSize; ++tid) {
        const std::uint32_t x = tid % 16u == 15u ? Width + (tid / 16u) : (tid % 2u == 0u ? tid % Width : std::min(Width - 1u, (tid * 3u) % Width));
        const std::uint32_t y = Rows[tid % Rows.size()];
        const std::uint32_t slice = (tid % 3u == 0u) ? 0u : Slices[(tid + 1u) % Slices.size()];
        const std::uint32_t mip = withMip ? (tid % (Levels + 2u)) : 0u;
        Buffer[tid * RowWords + 0u] = x;
        Buffer[tid * RowWords + 1u] = y;
        Buffer[tid * RowWords + 2u] = slice;
        Buffer[tid * RowWords + 3u] = mip;
        Buffer[tid * RowWords + 4u] = Sentinel;
        Buffer[tid * RowWords + 5u] = Sentinel;
        Buffer[tid * RowWords + 6u] = Sentinel;
        Buffer[tid * RowWords + 7u] = Sentinel;
    }
    Dispatch(device, texels, withMip ? std::span<const std::uint32_t>{ArrayLoadMipCode} : std::span<const std::uint32_t>{ArrayLoadCode}, waveSize, levels, extent);
    for (std::uint32_t tid = 0; tid < waveSize; ++tid) {
        const std::uint32_t x = Buffer[tid * RowWords + 0u];
        const std::uint32_t y = Buffer[tid * RowWords + 1u];
        const std::uint32_t slice = Buffer[tid * RowWords + 2u];
        const std::uint32_t mip = Buffer[tid * RowWords + 3u];
        const bool inside = slice == 0u && (!withMip || mip < Levels) && x < std::max(1u, Width >> mip);
        const std::uint32_t wanted = inside ? TexelValue(mip, x) : 0u;
        const std::uint32_t actual = Buffer[tid * RowWords + 4u];
        Require(actual == wanted, std::string(withMip ? "image_load_mip" : "image_load") + " 2d_array on a 1D T# (wave " + std::to_string(waveSize) + ", extent " + std::to_string(extent) + ", tid " + std::to_string(tid) + ", x " + std::to_string(x) + ", y " + std::to_string(static_cast<std::int32_t>(y)) + ", slice " + std::to_string(static_cast<std::int32_t>(slice)) + ", mip " + std::to_string(mip) + "): got " + Hex(actual) + ", expected " + Hex(wanted));
    }
}

void CheckAlias(AgcDriver::VulkanDevice& device, std::uint8_t* texels, bool arrayed, std::uint32_t waveSize, std::uint32_t extent) {
    std::fill_n(texels, TexelBytes, std::uint8_t{0});
    for (std::uint32_t tid = 0; tid < waveSize; ++tid) {
        const std::uint32_t x = tid % Width;
        const std::uint32_t y = Rows[(tid + 2u) % Rows.size()];
        const std::uint32_t slice = (!arrayed || tid % 2u == 0u) ? 0u : Slices[(tid % (Slices.size() - 1u)) + 1u];
        Buffer[tid * RowWords + 0u] = x;
        Buffer[tid * RowWords + 1u] = y;
        Buffer[tid * RowWords + 2u] = slice;
        Buffer[tid * RowWords + 3u] = 0u;
        Buffer[tid * RowWords + 4u] = AliasValue(x);
        Buffer[tid * RowWords + 5u] = 0u;
        Buffer[tid * RowWords + 6u] = 0u;
        Buffer[tid * RowWords + 7u] = 0u;
        for (std::uint32_t word = 0; word < 4u; ++word) Buffer[tid * RowWords + AliasOutput + word] = Sentinel;
    }
    Dispatch(device, texels, arrayed ? std::span<const std::uint32_t>{Alias2DArrayCode} : std::span<const std::uint32_t>{Alias2DCode}, waveSize, 1u, extent);
    AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(texels), TexelBytes, nullptr, "test");
    device.WaitIdle();
    for (std::uint32_t tid = 0; tid < waveSize; ++tid) {
        const std::uint32_t x = Buffer[tid * RowWords + 0u];
        const std::uint32_t y = Buffer[tid * RowWords + 1u];
        const std::uint32_t slice = Buffer[tid * RowWords + 2u];
        const std::uint32_t wanted = (!arrayed || slice == 0u) ? AliasValue(x) : 0u;
        const std::uint32_t actual = Buffer[tid * RowWords + AliasOutput];
        Require(actual == wanted, std::string("store+load alias ") + (arrayed ? "2d_array" : "2d") + " on a 1D T# (wave " + std::to_string(waveSize) + ", extent " + std::to_string(extent) + ", tid " + std::to_string(tid) + ", x " + std::to_string(x) + ", y " + std::to_string(static_cast<std::int32_t>(y)) + ", slice " + std::to_string(static_cast<std::int32_t>(slice)) + "): got " + Hex(actual) + ", expected " + Hex(wanted));
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        GuestBlock block;
        auto* texels = block.Data();
        for (const auto waveSize : Waves) {
            for (const auto extent : Extents) {
                CheckLoad(*device, texels, false, waveSize, extent);
                CheckLoad(*device, texels, true, waveSize, extent);
                CheckAlias(*device, texels, false, waveSize, extent);
                CheckAlias(*device, texels, true, waveSize, extent);
            }
        }
        std::puts("image plane array load on line tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
