#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RenderScale.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <algorithm>
#include <array>
#include <cmath>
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

constexpr std::uint32_t Width = 1280;
constexpr std::uint32_t Height = 720;
constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t Rgba32FloatInfo = 0x8738u;
constexpr std::uint32_t LinearAttrib3 = 0x09000000u;
constexpr std::uint32_t Float32AbgrExport = 9;

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};

constexpr std::array<std::array<float, 4>, 3> Triangle{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}
}};

alignas(256) constexpr std::array<std::uint32_t, 10> PositionCode{
    0x362800ff, 0x0000ffff, 0x2c2a0090, 0x7e280d14, 0x7e2a0d15, 0x7e2c0280, 0x7e2e02f2, 0xf800180f, 0x17161514, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 9> LoadCode{
    0x362800ff, 0x0000ffff, 0x2c2a0090, 0xf0001f08, 0x00001414, 0xbf8c3f70, 0xf800180f, 0x17161514, 0xbf810000,
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t stride, std::uint32_t count) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), count, 0x01016facu};
}

struct Block {
    explicit Block(std::size_t bytes) : bytes(bytes), watched(AgcDriver::GuestMemory::WriteWatched()) {
#ifdef _WIN32
        if (watched) {
            data = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, BlockBytes));
            GuestArena::GuestArenaCommit_nid_postfix(data, bytes, PAGE_READWRITE, bytes);
        } else {
            data = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        }
#else
        if (watched) {
            void* raw = mmap(nullptr, bytes + BlockBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            Require(raw != MAP_FAILED, "cannot map the color target");
            const auto begin = reinterpret_cast<std::uintptr_t>(raw);
            const auto aligned = (begin + BlockBytes - 1) & ~(static_cast<std::uintptr_t>(BlockBytes) - 1);
            if (aligned != begin) munmap(raw, aligned - begin);
            if (aligned + bytes != begin + bytes + BlockBytes) munmap(reinterpret_cast<void*>(aligned + bytes), begin + BlockBytes - aligned);
            data = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(data, bytes);
        } else {
            data = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, bytes));
        }
#endif
        Require(data != nullptr, "cannot allocate the color target");
        Require(!watched || AgcDriver::GuestMemory::Watched(Address(), bytes), "the color target is not write-watched");
        GuestAllocations::Mutation mutation;
        mutation.Add(data, bytes, true, true, true);
    }
    ~Block() {
        AgcDriver::Graphics::StorageTexture::FlushPending(Address(), bytes, nullptr, "test release");
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(data);
        }
#ifdef _WIN32
        if (watched) {
            GuestArena::GuestArenaReset_nid_postfix(data, bytes);
            GuestArena::GuestArenaRelease_nid_postfix(data, bytes);
        } else {
            VirtualFree(data, 0, MEM_RELEASE);
        }
#else
        if (watched) {
            munmap(data, bytes);
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(data, bytes);
        } else {
            std::free(data);
        }
#endif
    }
    Block(const Block&) = delete;
    Block& operator=(const Block&) = delete;
    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(data); }
    std::size_t bytes;
    bool watched;
    std::uint8_t* data = nullptr;
};

AgcDriver::Graphics::ColorTarget DecodeTarget(const Block& block, std::uint32_t info) {
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(block.Address() >> 8u);
    cx[0x31b] = 0;
    cx[0x31c] = info;
    cx[0x31d] = 0;
    cx[0x323] = 0;
    cx[0x324] = 0;
    cx[0x3b0] = ((Width - 1u) << 14u) | (Height - 1u);
    cx[0x3b8] = LinearAttrib3;
    cx[0x390] = static_cast<std::uint32_t>(block.Address() >> 40u);
    auto color = AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
    color.exportIndex = 0;
    return color;
}

void Draw(AgcDriver::VulkanDevice& device, const AgcDriver::Graphics::ColorTarget& color, std::span<const std::uint32_t> pixelCode, const std::vector<std::uint32_t>& pixelUserData) {
    const auto target = device.Target();
    constexpr std::uint32_t waveSize = 64;
    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto vertexBuffer = BufferDescriptor(Triangle.data(), 16u, static_cast<std::uint32_t>(Triangle.size()));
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
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionFixedPoint);
    pixel.targetOutputMode.at(0) = Float32AbgrExport;
    pixel.targetExportMapping.fill(0xe4u);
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

    VkPipelineColorBlendAttachmentState blend{};
    blend.blendEnable = VK_FALSE;
    blend.colorWriteMask = 0xf;
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, waveSize, waveSize, std::nullopt, std::nullopt};
    state.colors = {color};
    state.color = color;
    state.hasColorTarget = true;
    state.renderExtent = {Width, Height};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(Height), static_cast<float>(Width), -static_cast<float>(Height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {Width, Height}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blends = {blend};
    state.blend = blend;
    state.blendConstants = {};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Triangle.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
}

std::vector<std::uint8_t> ReadBack(AgcDriver::VulkanDevice& device, std::uint64_t address, std::size_t bytes) {
    AgcDriver::Graphics::StorageTexture::FlushPending(address, bytes, nullptr, "test read-back");
    device.WaitIdle();
    std::vector<std::uint8_t> stored(bytes);
    AgcDriver::GuestMemory::Read(address, std::as_writable_bytes(std::span(stored)), 1);
    return stored;
}

std::vector<std::uint32_t> ImageDescriptor(std::uint64_t address) {
    constexpr std::uint32_t Format32Float4 = 77;
    constexpr std::uint32_t TypeColor2D = 9;
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32Float4 << 20u) | (((Width - 1u) & 3u) << 30u),
        ((Width - 1u) >> 2u) | ((Height - 1u) << 14u),
        0xfacu | (TypeColor2D << 28u),
        0u, 0u, 0u, 0u,
    };
}

void ExpectPositions(AgcDriver::VulkanDevice& device, const Block& block, const std::string& what) {
    const auto stored = ReadBack(device, block.Address(), block.bytes);
    bool scaled = false;
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            std::array<float, 4> texel{};
            std::memcpy(texel.data(), stored.data() + (static_cast<std::size_t>(y) * Width + x) * 16u, sizeof(texel));
            const bool close = std::abs(texel[0] - static_cast<float>(x)) <= 2.0f && std::abs(texel[1] - static_cast<float>(y)) <= 2.0f;
            Require(close && texel[3] == 1.0f, what + ": pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") holds (" + std::to_string(texel[0]) + ", " + std::to_string(texel[1]) + ", " + std::to_string(texel[2]) + ", " + std::to_string(texel[3]) + ")");
            scaled = scaled || texel[0] != static_cast<float>(x);
        }
    }
    Require(scaled, what + ": the target was drawn at its full size");
}

}

void ExpectPartialUpload(AgcDriver::VulkanDevice& device, const Block& drawn, const Block& copied) {
    constexpr std::size_t rowBytes = std::size_t{Width} * 16u;
    constexpr std::size_t firstRow = 100;
    constexpr std::size_t lastRow = 227;
    const auto before = ReadBack(device, drawn.Address(), drawn.bytes);
    const std::array<float, 4> marker{-8.0f, -8.0f, 0.0f, 1.0f};
    for (std::size_t texel = firstRow * Width; texel < (lastRow + 1) * Width; ++texel) std::memcpy(drawn.data + texel * 16u, marker.data(), sizeof(marker));
    Draw(device, DecodeTarget(copied, Rgba32FloatInfo), LoadCode, ImageDescriptor(drawn.Address()));
    const auto after = ReadBack(device, copied.Address(), copied.bytes);
    for (std::size_t row = 0; row < Height; ++row) {
        if (row + 2 >= firstRow && row <= lastRow + 2) continue;
        for (std::size_t column = 0; column < Width; ++column) {
            std::array<float, 2> was{};
            std::array<float, 2> is{};
            std::memcpy(was.data(), before.data() + row * rowBytes + column * 16u, sizeof(was));
            std::memcpy(is.data(), after.data() + row * rowBytes + column * 16u, sizeof(is));
            Require(std::abs(was[0] - is[0]) <= 2.0f && std::abs(was[1] - is[1]) <= 2.0f, "a CPU write to some rows of a scaled target changed row " + std::to_string(row));
        }
    }
    std::array<float, 4> written{};
    std::memcpy(written.data(), after.data() + (firstRow + 60) * rowBytes, sizeof(written));
    Require(written == marker, "a CPU write to a scaled target was lost");
}

void ExpectValues() {
    using namespace AgcDriver::Graphics;
    Require(ParseRenderScaleValue(nullptr) == 1.0f && ParseRenderScaleValue("") == 1.0f && ParseRenderScaleValue("0.5") == 0.5f && ParseRenderScaleValue("1") == 1.0f, "a valid render scale was read wrong");
    for (const auto* text : {"0", "0.2", "1.1", "-0.5", "nan", "0.5x", "half"}) {
        bool refused = false;
        try {
            static_cast<void>(ParseRenderScaleValue(text));
        } catch (const std::runtime_error&) {
            refused = true;
        }
        Require(refused, std::string("the render scale ") + text + " was accepted");
    }
    const auto scissor = ScaleScissor({{1, 1}, {1279, 719}}, 0.5f, {640, 360});
    Require(scissor.offset.x == 1 && scissor.offset.y == 1 && scissor.extent.width == 639u && scissor.extent.height == 359u, "a scaled scissor does not end at the edge of the image");
    Require(ScaleDimension(1440u, 0.5f) == 720u && ScaleDimension(1081u, 0.5f) == 540u && ScaleDimension(1u, 0.25f) == 1u, "a scaled extent reaches past the last pixel the scaled viewport covers");
    const auto visible = ScaledVisibleExtent({1920, 1080}, {1024, 544}, 0.5f);
    Require(visible.width == 960u && visible.height == 540u, "the visible part of a padded image was scaled to its allocation");
    VkBufferImageCopy region{};
    region.imageOffset = {3, 10, 0};
    region.imageExtent = {4, 1, 1};
    const auto blit = ScaledRegionBlits(std::span(&region, 1), {1280, 720}, {640, 360}, VK_IMAGE_ASPECT_COLOR_BIT, 0).front();
    Require(blit.dstOffsets[0].x == 1 && blit.dstOffsets[1].x == 4 && blit.dstOffsets[0].y == 5 && blit.dstOffsets[1].y == 6, "a partial upload does not cover exactly the host texels it touches");
    Require(blit.srcOffsets[0].x == 2 && blit.srcOffsets[1].x == 8 && blit.srcOffsets[0].y == 10 && blit.srcOffsets[1].y == 12, "a partial upload samples other texels than the ones under its host rectangle");
}

int main() {
    try {
        ExpectValues();
        setenv("APS5_RENDER_SCALE", "0.5", 1);
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        constexpr std::size_t bytes = std::size_t{Width} * Height * 16u;
        Block positions(bytes);
        Block copied(bytes);
        std::fill(positions.data, positions.data + bytes, std::uint8_t{0xff});
        std::fill(copied.data, copied.data + bytes, std::uint8_t{0xff});
        Draw(*device, DecodeTarget(positions, Rgba32FloatInfo), PositionCode, std::vector<std::uint32_t>(8, 0u));
        Draw(*device, DecodeTarget(copied, Rgba32FloatInfo), LoadCode, ImageDescriptor(positions.Address()));
        ExpectPositions(*device, copied, "image_load from a scaled target");
        ExpectPositions(*device, positions, "pixel position in a scaled target");
        ExpectPartialUpload(*device, positions, copied);
        std::puts("render scale tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
