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

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Width = 32;
constexpr std::uint32_t Words = 8;
constexpr std::uint32_t Returned = 4;
constexpr std::uint32_t Type1D = 8;
constexpr std::uint32_t IdentitySwizzle = 0xfacu;
constexpr std::uint32_t DimPlane = 1u << 3u;
constexpr std::uint32_t DimPlaneArray = 5u << 3u;
constexpr std::size_t TexelBytes = 4096;
constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t CodeWords = 64;

alignas(256) std::array<std::uint32_t, Threads * Words> Buffer{};

constexpr std::array<std::uint32_t, 4> Rows{0u, 1u, 3u, 0xffffffffu};
constexpr std::array<std::uint32_t, 5> Slices{0u, 1u, 2u, 5u, 0xffffffffu};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "image atomic line through plane: cannot allocate the guest block");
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

struct Format {
    const char* name;
    std::uint32_t format;
    std::uint32_t components;
};

constexpr std::array<Format, 3> Formats{{
    {"32_UINT", 20u, 1u},
    {"32_SINT", 21u, 1u},
    {"32_32_UINT", 62u, 2u},
}};

struct Dimension {
    const char* name;
    std::uint32_t bits;
    bool layered;
};

constexpr std::array<Dimension, 2> Dimensions{{
    {"2d", DimPlane, false},
    {"2d_array", DimPlaneArray, true},
}};

alignas(256) std::array<std::array<std::uint32_t, CodeWords>, Formats.size() * Dimensions.size()> Codes{};

std::span<const std::uint32_t> AtomicCode(std::array<std::uint32_t, CodeWords>& storage, const Format& format, const Dimension& dimension) {
    const auto mask = (1u << format.components) - 1u;
    const std::array<std::uint32_t, 13> code{
        0x34020085u, 0xe0381000u, 0x80001401u, 0xbf8c3f70u, 0x7e3c0300u, 0x7e3e0316u, 0x7e400317u,
        0xf0442000u | (mask << 8u) | dimension.bits, 0x0001141eu, 0xbf8c3f70u, 0xe0741010u, 0x80001401u, 0xbf810000u,
    };
    std::copy(code.begin(), code.end(), storage.begin());
    return std::span<const std::uint32_t>(storage).first(code.size());
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

std::uint32_t Addend(std::uint32_t tid, std::uint32_t component) {
    return component == 0u ? 0x01000001u * (tid + 1u) : tid + 3u;
}

std::uint32_t Slice(std::uint32_t tid) {
    return Slices[tid % Slices.size()];
}

std::uint64_t TexelOffset(const Format& format, std::uint32_t x) {
    const auto mip = AgcDriver::Graphics::ComputeMipLayout(AgcDriver::Graphics::TextureTileMode::kLinear, format.format, Width, 1u, 1u).at(0);
    return mip.tiledOffset + static_cast<std::uint64_t>(x) * format.components * 4u;
}

std::vector<std::uint8_t> Initial() {
    std::vector<std::uint8_t> bytes(TexelBytes);
    for (std::size_t index = 0; index < bytes.size(); ++index) bytes[index] = static_cast<std::uint8_t>(0x10u + 7u * index + 3u * (index >> 4u));
    return bytes;
}

std::uint32_t Word(const std::uint8_t* bytes, std::uint64_t offset) {
    std::uint32_t value = 0;
    std::memcpy(&value, bytes + offset, sizeof(value));
    return value;
}

std::array<std::uint32_t, 2> Sum(const Format& format, const std::array<std::uint32_t, 2>& texel, std::uint32_t tid) {
    if (format.components == 1u) return {texel[0] + Addend(tid, 0u), 0u};
    const auto sum = ((static_cast<std::uint64_t>(texel[1]) << 32u) | texel[0]) + ((static_cast<std::uint64_t>(Addend(tid, 1u)) << 32u) | Addend(tid, 0u));
    return {static_cast<std::uint32_t>(sum), static_cast<std::uint32_t>(sum >> 32u)};
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::array<std::uint32_t, 8> TextureDescriptor(const void* data, std::uint32_t format) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((Width - 1u) & 3u) << 30u),
        (Width - 1u) >> 2u,
        IdentitySwizzle | (Type1D << 28u),
        0u,
        0u,
        0u,
        0u,
    };
}

void Dispatch(AgcDriver::VulkanDevice& device, std::uint8_t* texels, std::span<const std::uint32_t> code, std::uint32_t format) {
    Buffer.fill(0xdeadbeefu);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const std::array<std::uint32_t, 4> input{Addend(tid, 0u), Addend(tid, 1u), Rows[tid % Rows.size()], Slice(tid)};
        std::copy(input.begin(), input.end(), &Buffer[tid * Words]);
    }
    const auto initial = Initial();
    std::copy(initial.begin(), initial.end(), texels);
    std::vector<std::uint32_t> userData(16, 0u);
    const auto buffer = BufferDescriptor(Buffer.data(), static_cast<std::uint32_t>(Buffer.size() * 4u));
    const auto texture = TextureDescriptor(texels, format);
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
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
    AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(texels), TexelBytes, nullptr, "test");
    device.WaitIdle();
}

void Check(const std::uint8_t* texels, const Format& format, const Dimension& dimension) {
    const auto initial = Initial();
    for (std::uint32_t x = 0; x < Width; ++x) {
        const auto offset = TexelOffset(format, x);
        std::array<std::uint32_t, 2> before{};
        for (std::uint32_t component = 0; component < format.components; ++component) before[component] = Word(initial.data(), offset + component * 4u);
        const bool reached = !dimension.layered || Slice(x) == 0u;
        const auto after = reached ? Sum(format, before, x) : before;
        const auto name = std::string("image_atomic_add ") + dimension.name + " through a 1D " + format.name + " T#: y " + std::to_string(static_cast<std::int32_t>(Rows[x % Rows.size()])) + ", slice " + std::to_string(static_cast<std::int32_t>(Slice(x))) + ", texel " + std::to_string(x);
        for (std::uint32_t component = 0; component < format.components; ++component) {
            const auto actual = Word(texels, offset + component * 4u);
            Require(actual == after[component], name + " component " + std::to_string(component) + " is " + Hex(actual) + ", expected " + Hex(after[component]));
            const auto returned = Buffer[x * Words + Returned + component];
            const auto wanted = reached ? before[component] : 0u;
            Require(returned == wanted, name + " component " + std::to_string(component) + " returned " + Hex(returned) + ", expected " + Hex(wanted));
        }
    }
    const auto end = TexelOffset(format, Width);
    Require(std::equal(texels + end, texels + TexelBytes, initial.begin() + static_cast<std::ptrdiff_t>(end)), std::string("image_atomic_add ") + dimension.name + " through a 1D " + format.name + " T#: bytes past the texture changed");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        GuestBlock block;
        auto* texels = block.Data();
        auto storage = Codes.begin();
        for (const auto& dimension : Dimensions) {
            for (const auto& format : Formats) {
                Dispatch(*device, texels, AtomicCode(*storage++, format, dimension), format.format);
                Check(texels, format, dimension);
            }
        }
        std::puts("image atomic line through plane tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
