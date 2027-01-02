#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Size = 8;
constexpr std::uint32_t Threads = Size * Size;
constexpr std::uint32_t Levels = 2;
constexpr std::uint32_t Layers = 3;
constexpr std::uint32_t Format32Uint = 20;
constexpr std::uint32_t Format32_32Uint = 62;
constexpr std::uint32_t Type2DArray = 13;
constexpr std::uint32_t StoreBase = 0x35000123u;
constexpr std::uint32_t StoreStep = 0x02030507u;
alignas(256) std::array<std::uint32_t, Threads * 4> Result{};
alignas(4096) std::array<std::uint32_t, 16384> Texels{};

alignas(256) constexpr std::array<std::uint32_t, 11> LoadCode{
    0x36020087, 0x2c040083, 0x34180084, 0x7e06020c, 0x7e08020d, 0xf0041f28, 0x00010801, 0xbf8c3f70, 0xe0781000, 0x8000080c, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 18> SampleCode{
    0x36020087, 0x2c040083, 0x34180084, 0x7e020d01, 0x7e040d02, 0x060202f2, 0x060404f0, 0x100202ff, 0x3e000000, 0x100404ff, 0x3e000000, 0x7e060280, 0xf09c0f28, 0x00610801, 0xbf8c3f70, 0xe0781000, 0x8000080c, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 10> StoreCode{
    0x36020087, 0x2c040083, 0x34180084, 0x7e06020c, 0xd5690008, 0x0002000e, 0x4a10100d, 0xf0201128, 0x00010801, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 10> StorePairCode{
    0x36020087, 0x2c040083, 0x7e06020c, 0xd5690008, 0x0002000e, 0x4a10100d, 0x7e126f08, 0xf0201328, 0x00010801, 0xbf810000,
};

struct PackedFormat {
    std::uint32_t format;
    std::uint32_t words;
    bool integers;
    const char* name;
};

constexpr std::array<PackedFormat, 6> Formats{{
    {141u, 1u, false, "8_24_UNORM"},
    {142u, 1u, true, "8_24_UINT"},
    {143u, 1u, false, "24_8_UNORM"},
    {144u, 1u, true, "24_8_UINT"},
    {145u, 2u, true, "X24_8_32_UINT"},
    {146u, 2u, false, "X24_8_32_FLOAT"},
}};

struct Swizzle {
    const char* name;
    std::uint32_t select;
};

constexpr std::array<Swizzle, 4> Swizzles{{
    {"X Y Z W", 0xfacu},
    {"W Z Y X", 7u | (6u << 3u) | (5u << 6u) | (4u << 9u)},
    {"Y 0 1 X", 5u | (0u << 3u) | (1u << 6u) | (4u << 9u)},
    {"W W W W", 0xfffu},
}};

struct RegisteredTexels {
    RegisteredTexels() { GuestAllocations::Mutation().Add(Texels.data(), sizeof(Texels), true, true, true); }
    ~RegisteredTexels() { GuestAllocations::Mutation().Remove(Texels.data()); }
};

std::array<std::uint32_t, 8> Descriptor(std::uint32_t format, std::uint32_t select) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Texels.data()));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((Size - 1u) & 3u) << 30u),
        ((Size - 1u) >> 2u) | ((Size - 1u) << 14u),
        select | ((Levels - 1u) << 16u) | (Type2DArray << 28u),
        Layers - 1u,
        (Levels - 1u) << 4u,
        0u,
        0u,
    };
}

using TexelWords = std::array<std::uint32_t, 2>;

std::uint32_t* Texel(const PackedFormat& packed, std::uint32_t layer, std::uint32_t level, std::uint32_t x, std::uint32_t y) {
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(Descriptor(packed.format, 0xfacu)));
    Require(geometry.layers == Layers && geometry.guestBytes <= sizeof(Texels), "image depth stencil channels: the layers do not fit the texel storage");
    const auto& mip = geometry.mips.at(level);
    return &Texels.at(static_cast<std::size_t>((geometry.GuestLayerOffset(layer) + mip.tiledOffset + static_cast<std::uint64_t>(y) * mip.pitchBytes) / 4u + x * packed.words));
}

TexelWords ReadTexel(const PackedFormat& packed, std::uint32_t layer, std::uint32_t level, std::uint32_t x, std::uint32_t y) {
    const auto* words = Texel(packed, layer, level, x, y);
    return {words[0], packed.words == 2u ? words[1] : 0u};
}

void Run(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::array<std::uint32_t, 8>& texture, const std::array<std::uint32_t, 4>& tail) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto buffer = BufferDescriptor(Result.data(), sizeof(Result));
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    std::copy(tail.begin(), tail.end(), userData.begin() + 12);
    const auto pc = reinterpret_cast<std::uintptr_t>(code.data());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{pc, std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, pc, code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, pc);
    device.WaitIdle();
}

std::uint32_t Normalized(std::uint32_t value, double scale) {
    return std::bit_cast<std::uint32_t>(static_cast<float>(static_cast<double>(value) / scale));
}

std::array<std::uint32_t, 2> Channels(const PackedFormat& packed, const TexelWords& texel) {
    const auto word = texel[0];
    switch (packed.format) {
        case 141u: return {Normalized(word & 0xffffffu, 16777215.0), Normalized(word >> 24u, 255.0)};
        case 142u: return {word & 0xffffffu, word >> 24u};
        case 143u: return {Normalized(word & 0xffu, 255.0), Normalized(word >> 8u, 16777215.0)};
        case 144u: return {word & 0xffu, word >> 8u};
        case 145u: return {texel[1] & 0xffu, texel[1] & 0xffu};
        default: return {word, word};
    }
}

std::uint32_t One(const PackedFormat& packed) {
    return packed.integers ? 1u : 0x3f800000u;
}

std::uint32_t Selected(const PackedFormat& packed, const std::array<std::uint32_t, 2>& channels, std::uint32_t select, std::uint32_t component) {
    const auto selector = (select >> (component * 3u)) & 7u;
    if (selector < 2u) return selector == 0u ? 0u : One(packed);
    return channels[selector & 1u];
}

void FillTexels(const PackedFormat& packed) {
    std::uint32_t index = 0;
    for (std::uint32_t layer = 0; layer < Layers; ++layer) {
        for (std::uint32_t level = 0; level < Levels; ++level) {
            for (std::uint32_t y = 0; y < Size >> level; ++y) {
                for (std::uint32_t x = 0; x < Size >> level; ++x, ++index) {
                    const auto depth = index < 24u ? 1u << index : index == 24u ? 0u : index == 25u ? 0xffffffu : (index * 0x9e3779u) & 0xffffffu;
                    const auto stencil = 255u - (index & 255u);
                    auto* words = Texel(packed, layer, level, x, y);
                    if (packed.words == 2u) {
                        words[0] = 0x3e000000u | (depth << 1u);
                        words[1] = (depth << 8u) | stencil;
                    } else {
                        words[0] = packed.format < 143u ? (stencil << 24u) | depth : (depth << 8u) | stencil;
                    }
                }
            }
        }
    }
}

void CheckComponents(const PackedFormat& packed, std::uint32_t tid, const std::array<std::uint32_t, 2>& channels, std::uint32_t select, const std::string& what) {
    for (std::uint32_t component = 0; component < 4u; ++component) {
        const auto expected = Selected(packed, channels, select, component);
        const auto actual = Result[tid * 4u + component];
        Require(actual == expected, what + " of " + packed.name + ": lane " + std::to_string(tid) + " component " + std::to_string(component) + " is " + Hex(actual) + ", expected " + Hex(expected));
    }
}

void CheckLoads(AgcDriver::VulkanDevice& device, const PackedFormat& packed, const Swizzle& swizzle) {
    for (std::uint32_t layer = 0; layer < Layers; ++layer) {
        for (std::uint32_t level = 0; level < Levels; ++level) {
            Result.fill(0xdeadbeefu);
            Run(device, LoadCode, Descriptor(packed.format, swizzle.select), {layer, level, 0u, 0u});
            for (std::uint32_t tid = 0; tid < Threads; ++tid) {
                const auto x = tid % Size;
                const auto y = tid / Size;
                if (x >= Size >> level || y >= Size >> level) continue;
                CheckComponents(packed, tid, Channels(packed, ReadTexel(packed, layer, level, x, y)), swizzle.select, "image_load_mip with DST_SEL " + std::string(swizzle.name) + " at layer " + std::to_string(layer) + " level " + std::to_string(level));
            }
        }
    }
}

void CheckFiltered(AgcDriver::VulkanDevice& device, const PackedFormat& packed) {
    VkFormatProperties properties{};
    device.graphicsContext().formatProperties(device.graphicsContext().physical, AgcDriver::Graphics::SampledTextureFormat(device.graphicsContext(), packed.format), &properties);
    if ((properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) == 0) {
        std::printf("bilinear image_sample_lz of %s not checked, the device does not filter its host format linearly\n", packed.name);
        return;
    }
    Result.fill(0xdeadbeefu);
    Run(device, SampleCode, Descriptor(packed.format, 0xfacu), {0x92u, 0xfffu << 12u, (1u << 20u) | (1u << 22u) | (1u << 26u), 0u});
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto x = tid % Size;
        const auto left = Channels(packed, ReadTexel(packed, 0u, 0u, x, tid / Size));
        const auto right = Channels(packed, ReadTexel(packed, 0u, 0u, std::min(x + 1u, Size - 1u), tid / Size));
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const auto expected = 0.5f * (std::bit_cast<float>(left[component & 1u]) + std::bit_cast<float>(right[component & 1u]));
            const auto actual = std::bit_cast<float>(Result[tid * 4u + component]);
            Require(std::abs(actual - expected) <= 2e-6f, std::string("bilinear image_sample_lz of ") + packed.name + ": lane " + std::to_string(tid) + " component " + std::to_string(component) + " is " + std::to_string(actual) + ", expected " + std::to_string(expected));
        }
    }
}

void CheckBorders(AgcDriver::VulkanDevice& device, const PackedFormat& packed, const Swizzle& swizzle) {
    for (std::uint32_t border = 0; border < 3u; ++border) {
        Result.fill(0xdeadbeefu);
        Run(device, SampleCode, Descriptor(packed.format, swizzle.select), {0x1b6u, 0xfffu << 12u, 1u << 26u, border << 30u});
        const auto outside = border == 2u ? One(packed) : 0u;
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            const auto x = tid % Size + 1u;
            const auto channels = x < Size ? Channels(packed, ReadTexel(packed, 0u, 0u, x, tid / Size)) : std::array<std::uint32_t, 2>{outside, outside};
            CheckComponents(packed, tid, channels, swizzle.select, "point image_sample_lz with border type " + std::to_string(border) + " and DST_SEL " + swizzle.name);
        }
    }
}

void CheckStoredThenLoaded(AgcDriver::VulkanDevice& device, const PackedFormat& packed) {
    const bool pair = packed.words == 2u;
    for (std::uint32_t layer = 0; layer < Layers; ++layer) Run(device, pair ? std::span<const std::uint32_t>(StorePairCode) : std::span<const std::uint32_t>(StoreCode), Descriptor(pair ? Format32_32Uint : Format32Uint, pair ? 0x22cu : 0xfacu), {layer, StoreBase + layer, StoreStep, 0u});
    Result.fill(0xdeadbeefu);
    Run(device, LoadCode, Descriptor(packed.format, 0xfacu), {1u, 0u, 0u, 0u});
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto word = StoreBase + 1u + StoreStep * tid;
        CheckComponents(packed, tid, Channels(packed, {word, ~word}), 0xfacu, "image_load of texels a shader stored as integers and");
    }
}

void CheckStoreRefused(AgcDriver::VulkanDevice& device, const PackedFormat& packed) {
    bool refused = false;
    try {
        Run(device, StoreCode, Descriptor(packed.format, 0xfacu), {0u, StoreBase, StoreStep, 0u});
    } catch (const std::exception&) {
        refused = true;
    }
    Require(refused, std::string("image_store to ") + packed.name + " must be refused");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const RegisteredTexels registration;
        for (const auto& packed : Formats) {
            FillTexels(packed);
            for (const auto& swizzle : Swizzles) CheckLoads(*device, packed, swizzle);
            if (!packed.integers) CheckFiltered(*device, packed);
            for (const auto& swizzle : Swizzles) CheckBorders(*device, packed, swizzle);
            CheckStoredThenLoaded(*device, packed);
            CheckStoreRefused(*device, packed);
        }
        std::puts("image depth stencil channel tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
