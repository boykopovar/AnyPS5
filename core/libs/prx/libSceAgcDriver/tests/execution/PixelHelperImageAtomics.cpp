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
constexpr std::uint32_t Height = 32;
constexpr std::uint32_t Type2D = 9;
constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t TexelBytes = 16384;
alignas(256) std::array<std::byte, Width * Height * 4> Pixels{};

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 13> OwnTexelCode{
    0xbec4047e, 0xbefe0a7e, 0x7e040f00, 0x7e060f01, 0x7e080281, 0xf0442108, 0x00020402,
    0xbf8c3f70, 0xbefe0444, 0x7e0a02f2, 0xf800180f, 0x05050505, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 13> SharedTexelCode{
    0xbec4047e, 0xbefe0a7e, 0x7e040280, 0x7e060280, 0x7e080281, 0xf0442108, 0x00020402,
    0xbf8c3f70, 0xbefe0444, 0x7e0a02f2, 0xf800180f, 0x05050505, 0xbf810000,
};

struct Format {
    const char* name;
    std::uint32_t format;
    std::uint32_t bits;
};

constexpr std::array<Format, 3> Formats{{
    {"32_UINT", 20u, 32u},
    {"16_UINT", 11u, 16u},
    {"8_UINT", 5u, 8u},
}};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "pixel helper image atomics: cannot allocate the guest block");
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

std::array<std::uint32_t, 4> VertexBufferDescriptor(const void* data, std::uint32_t stride, std::uint32_t count) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), count, 0x01016facu};
}

std::array<std::uint32_t, 8> TextureDescriptor(const void* data, std::uint32_t format) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((Width - 1u) & 3u) << 30u),
        ((Width - 1u) >> 2u) | ((Height - 1u) << 14u),
        0xfacu | (Type2D << 28u),
        0u, 0u, 0u, 0u,
    };
}

AgcDriver::Graphics::TileMipLayout Mip(const Format& format) {
    return AgcDriver::Graphics::ComputeMipLayout(AgcDriver::Graphics::TextureTileMode::kLinear, format.format, Width, Height, 1u).at(0);
}

std::uint32_t TexelAt(const std::uint8_t* texels, const Format& format, std::uint32_t x, std::uint32_t y) {
    const auto mip = Mip(format);
    std::uint32_t value = 0;
    std::memcpy(&value, texels + mip.tiledOffset + static_cast<std::uint64_t>(y) * mip.pitchBytes + static_cast<std::uint64_t>(x) * (format.bits / 8u), format.bits / 8u);
    return value;
}

std::uint32_t Initial(const Format& format, std::uint32_t x, std::uint32_t y) {
    const auto mask = format.bits == 32u ? 0xffffffffu : (1u << format.bits) - 1u;
    return (0x5au + 29u * (y * Width + x)) & mask;
}

std::vector<std::array<float, 4>> Triangles() {
    std::vector<std::array<float, 4>> vertices;
    constexpr std::uint32_t columns = 6;
    constexpr std::uint32_t rows = 4;
    for (std::uint32_t cell = 0; cell < columns * rows; ++cell) {
        const float width = 2.0f / columns;
        const float height = 2.0f / rows;
        const float x = -1.0f + width * static_cast<float>(cell % columns);
        const float y = -1.0f + height * static_cast<float>(cell / columns);
        const float skew = 0.07f * static_cast<float>(cell % 5u);
        vertices.push_back({x + (0.05f + skew) * width, y + 0.05f * height, 0.5f, 1.0f});
        vertices.push_back({x + 0.93f * width, y + (0.11f + skew) * height, 0.5f, 1.0f});
        vertices.push_back({x + (0.37f - skew * 0.5f) * width, y + 0.91f * height, 0.5f, 1.0f});
    }
    return vertices;
}

void Draw(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> pixelCode, std::uint8_t* texels, const Format& format, std::uint32_t waveSize) {
    static const auto triangles = Triangles();
    Pixels.fill(std::byte{0});
    std::memset(texels, 0, TexelBytes);
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto mip = Mip(format);
            const auto value = Initial(format, x, y);
            std::memcpy(texels + mip.tiledOffset + static_cast<std::uint64_t>(y) * mip.pitchBytes + static_cast<std::uint64_t>(x) * (format.bits / 8u), &value, format.bits / 8u);
        }
    }
    const auto& target = device.Target();

    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto vertexBuffer = VertexBufferDescriptor(triangles.data(), 16u, static_cast<std::uint32_t>(triangles.size()));
    std::copy(vertexBuffer.begin(), vertexBuffer.end(), vertexUserData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {waveSize, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertex.useCache = false;
    const auto vertexResult = ShaderRecompiler::Recompile(vertex);
    const auto vertexPush = static_cast<std::uint32_t>(vertexResult.pushConstants.size());

    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.wave32 = waveSize == 32u;
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    pixel.posX = true;
    pixel.posY = true;
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    std::vector<std::uint32_t> pixelUserData(16, 0u);
    const auto texture = TextureDescriptor(texels, format.format);
    std::copy(texture.begin(), texture.end(), pixelUserData.begin() + 8);
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(pixelCode.data()), std::as_bytes(pixelCode)}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(pixelCode.data()), pixelCode, 0, {}},
        {waveSize, 0, pixelUserData, std::nullopt, pixel, std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    fragment.useCache = false;
    const auto pixelResult = ShaderRecompiler::Recompile(fragment);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertexResult, 0},
        {ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)}
    }};

    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, waveSize, waveSize, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {Width, Height}, VK_FORMAT_R8G8B8A8_UNORM, Pixels.size(), 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {Width, Height};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(Height), static_cast<float>(Width), -static_cast<float>(Height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {Width, Height}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    state.blendConstants = {};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(triangles.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
    device.WaitIdle();
    AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(texels), TexelBytes, nullptr, "test");
    device.WaitIdle();
}

std::uint32_t CoveredPixels() {
    std::uint32_t covered = 0;
    for (std::uint32_t pixel = 0; pixel < Width * Height; ++pixel) covered += Pixels[pixel * 4u + 3u] != std::byte{0} ? 1u : 0u;
    return covered;
}

void Check(const std::uint8_t* texels, const Format& format, std::uint32_t waveSize, bool shared) {
    const auto what = std::string("pixel helper image atomics of ") + format.name + " wave" + std::to_string(waveSize) + (shared ? " on one texel" : " on each pixel's texel");
    const auto mask = format.bits == 32u ? 0xffffffffu : (1u << format.bits) - 1u;
    const auto total = CoveredPixels();
    std::uint32_t partialQuads = 0;
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const bool covered = Pixels[(y * Width + x) * 4u + 3u] != std::byte{0};
            const auto adds = shared ? (x == 0u && y == 0u ? total : 0u) : (covered ? 1u : 0u);
            const auto wanted = (Initial(format, x, y) + adds) & mask;
            const auto stored = TexelAt(texels, format, x, y);
            Require(stored == wanted, what + ": " + (adds != 0u ? "added" : "untouched") + " texel (" + std::to_string(x) + ", " + std::to_string(y) + ") left " + std::to_string(stored) + ", expected " + std::to_string(wanted));
            if (covered && (x & 1u) == 0u && (y & 1u) == 0u) {
                for (const auto [dx, dy] : {std::array<std::uint32_t, 2>{1u, 0u}, std::array<std::uint32_t, 2>{0u, 1u}, std::array<std::uint32_t, 2>{1u, 1u}}) {
                    if (Pixels[((y + dy) * Width + x + dx) * 4u + 3u] == std::byte{0}) {
                        ++partialQuads;
                        break;
                    }
                }
            }
        }
    }
    Require(partialQuads > 16u, what + ": the triangles left only " + std::to_string(partialQuads) + " partly covered quads, too few helper lanes");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (device->Target().subgroupSize < 32u) {
            std::printf("skipped, subgroup size %u cannot hold a wave32\n", device->Target().subgroupSize);
            return VulkanTestSkipped;
        }
        if (!TargetHasCapability(device->Target(), spv::CapabilityStorageImageReadWithoutFormat) || !TargetHasCapability(device->Target(), spv::CapabilityStorageImageWriteWithoutFormat)) {
            std::puts("skipped, the device lacks shaderStorageImageReadWithoutFormat or shaderStorageImageWriteWithoutFormat");
            return VulkanTestSkipped;
        }
        GuestBlock block;
        for (const bool shared : {false, true}) {
            for (const auto& format : Formats) {
                for (const auto waveSize : {64u, 32u}) {
                    Draw(*device, shared ? std::span<const std::uint32_t>(SharedTexelCode) : std::span<const std::uint32_t>(OwnTexelCode), block.Data(), format, waveSize);
                    Check(block.Data(), format, waveSize, shared);
                }
            }
        }
        std::puts("pixel helper image atomics tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
