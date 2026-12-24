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
constexpr std::uint32_t Format8_24UNorm = 141;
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

std::uint32_t& Texel(std::uint32_t layer, std::uint32_t level, std::uint32_t x, std::uint32_t y) {
    static const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(Descriptor(Format8_24UNorm, 0xfacu)));
    Require(geometry.layers == Layers && geometry.guestBytes <= sizeof(Texels), "image depth stencil channels: the layers do not fit the texel storage");
    const auto& mip = geometry.mips.at(level);
    return Texels.at(static_cast<std::size_t>((geometry.GuestLayerOffset(layer) + mip.tiledOffset + static_cast<std::uint64_t>(y) * mip.pitchBytes) / 4u + x));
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

std::array<float, 2> Channels(std::uint32_t texel) {
    return {static_cast<float>(static_cast<double>(texel & 0xffffffu) / 16777215.0), static_cast<float>(static_cast<double>(texel >> 24u) / 255.0)};
}

std::uint32_t Expected(std::uint32_t texel, std::uint32_t select, std::uint32_t component) {
    const auto selector = (select >> (component * 3u)) & 7u;
    if (selector < 2u) return std::bit_cast<std::uint32_t>(static_cast<float>(selector));
    return std::bit_cast<std::uint32_t>(Channels(texel)[selector & 1u]);
}

void FillTexels() {
    std::uint32_t index = 0;
    for (std::uint32_t layer = 0; layer < Layers; ++layer) {
        for (std::uint32_t level = 0; level < Levels; ++level) {
            for (std::uint32_t y = 0; y < Size >> level; ++y) {
                for (std::uint32_t x = 0; x < Size >> level; ++x, ++index) {
                    const auto depth = index < 24u ? 1u << index : index == 24u ? 0u : index == 25u ? 0xffffffu : (index * 0x9e3779u) & 0xffffffu;
                    Texel(layer, level, x, y) = ((255u - (index & 255u)) << 24u) | depth;
                }
            }
        }
    }
}

void CheckLoads(AgcDriver::VulkanDevice& device, const Swizzle& swizzle, const std::string& what) {
    for (std::uint32_t layer = 0; layer < Layers; ++layer) {
        for (std::uint32_t level = 0; level < Levels; ++level) {
            Result.fill(0xdeadbeefu);
            Run(device, LoadCode, Descriptor(Format8_24UNorm, swizzle.select), {layer, level, 0u, 0u});
            for (std::uint32_t tid = 0; tid < Threads; ++tid) {
                const auto x = tid % Size;
                const auto y = tid / Size;
                if (x >= Size >> level || y >= Size >> level) continue;
                const auto texel = Texel(layer, level, x, y);
                for (std::uint32_t component = 0; component < 4u; ++component) {
                    const auto expected = Expected(texel, swizzle.select, component);
                    const auto actual = Result[tid * 4u + component];
                    Require(actual == expected, what + " with DST_SEL " + swizzle.name + ": layer " + std::to_string(layer) + " level " + std::to_string(level) + " texel " + Hex(texel) + " component " + std::to_string(component) + " is " + Hex(actual) + ", expected " + Hex(expected));
                }
            }
        }
    }
}

void CheckFiltered(AgcDriver::VulkanDevice& device) {
    VkFormatProperties properties{};
    device.graphicsContext().formatProperties(device.graphicsContext().physical, VK_FORMAT_R32G32_SFLOAT, &properties);
    if ((properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) == 0) {
        std::puts("bilinear image_sample_lz of 8_24_UNORM not checked, the device does not filter R32G32_SFLOAT linearly");
        return;
    }
    Result.fill(0xdeadbeefu);
    Run(device, SampleCode, Descriptor(Format8_24UNorm, 0xfacu), {0x92u, 0xfffu << 12u, (1u << 20u) | (1u << 22u) | (1u << 26u), 0u});
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto x = tid % Size;
        const auto left = Channels(Texel(0u, 0u, x, tid / Size));
        const auto right = Channels(Texel(0u, 0u, std::min(x + 1u, Size - 1u), tid / Size));
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const auto expected = 0.5f * (left[component & 1u] + right[component & 1u]);
            const auto actual = std::bit_cast<float>(Result[tid * 4u + component]);
            Require(std::abs(actual - expected) <= 2e-6f, "bilinear image_sample_lz of 8_24_UNORM: lane " + std::to_string(tid) + " component " + std::to_string(component) + " is " + std::to_string(actual) + ", expected " + std::to_string(expected));
        }
    }
}

void CheckBorders(AgcDriver::VulkanDevice& device, const Swizzle& swizzle) {
    for (std::uint32_t border = 0; border < 3u; ++border) {
        Result.fill(0xdeadbeefu);
        Run(device, SampleCode, Descriptor(Format8_24UNorm, swizzle.select), {0x1b6u, 0xfffu << 12u, 1u << 26u, border << 30u});
        const std::uint32_t outside = border == 2u ? 0xffffffffu : 0u;
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            const auto x = tid % Size + 1u;
            const auto texel = x < Size ? Texel(0u, 0u, x, tid / Size) : outside;
            for (std::uint32_t component = 0; component < 4u; ++component) {
                const auto expected = Expected(texel, swizzle.select, component);
                const auto actual = Result[tid * 4u + component];
                Require(actual == expected, "point image_sample_lz of 8_24_UNORM with border type " + std::to_string(border) + " and DST_SEL " + swizzle.name + ": lane " + std::to_string(tid) + " component " + std::to_string(component) + " is " + Hex(actual) + ", expected " + Hex(expected));
            }
        }
    }
}

void CheckStoredThenLoaded(AgcDriver::VulkanDevice& device) {
    for (std::uint32_t layer = 0; layer < Layers; ++layer) Run(device, StoreCode, Descriptor(Format32Uint, 0xfacu), {layer, StoreBase + layer, StoreStep, 0u});
    Result.fill(0xdeadbeefu);
    Run(device, LoadCode, Descriptor(Format8_24UNorm, 0xfacu), {1u, 0u, 0u, 0u});
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto texel = StoreBase + 1u + StoreStep * tid;
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const auto expected = Expected(texel, 0xfacu, component);
            const auto actual = Result[tid * 4u + component];
            Require(actual == expected, "image_load of 8_24_UNORM texels a shader stored as 32_UINT: texel " + Hex(texel) + " component " + std::to_string(component) + " is " + Hex(actual) + ", expected " + Hex(expected));
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const RegisteredTexels registration;
        FillTexels();
        for (const auto& swizzle : Swizzles) CheckLoads(*device, swizzle, "image_load_mip of 8_24_UNORM");
        CheckFiltered(*device);
        for (const auto& swizzle : Swizzles) CheckBorders(*device, swizzle);
        CheckStoredThenLoaded(*device);
        std::puts("image depth stencil channel tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
