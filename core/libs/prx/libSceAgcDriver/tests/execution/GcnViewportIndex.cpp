#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "Recompiler.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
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
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;
using Quad = std::array<std::array<float, 4>, 6>;

constexpr std::uint32_t Width = 128;
constexpr std::uint32_t Height = 64;
constexpr std::uint32_t Strip = Width / AgcDriver::Graphics::MaxViewports;
constexpr std::uint32_t ElementBytes = 4;
constexpr std::uint32_t Format8888 = 10u;
constexpr std::uint32_t BlendClamp = 1u << 15u;
constexpr std::uint32_t Thin1DIndex = 13u;
constexpr std::uint32_t ViewportExports = (1u << 19u) | (1u << 21u);
constexpr std::uint32_t MultiViewportCapability = 57u;
constexpr std::uint32_t ShaderViewportIndexLayerCapability = 5254u;
constexpr std::uint8_t Kept = 0x40;
constexpr std::uint8_t Drawn = 255;
constexpr std::array<std::uint32_t, 5> DrawnViewports{1u, 0u, 2u, 7u, 15u};
constexpr std::size_t SurfaceBytes = std::size_t{Width} * Height * ElementBytes;
constexpr std::size_t SurfaceStride = 0x10000;
constexpr std::size_t Vertices = DrawnViewports.size() * SurfaceStride;
constexpr std::size_t BlockBytes = Vertices + 0x10000;
constexpr std::uint64_t GcnAddressLimit = std::uint64_t{1} << 40u;

alignas(256) constexpr std::array<std::uint32_t, 10> VertexCode{
    0xe0382000u, 0x80000000u, 0xbf8c0f70u, 0xf80000cfu, 0x03020100u,
    0x7e080204u, 0x7e0a0280u, 0xf80008dfu, 0x04050505u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 4> PixelCode{
    0x7e0e02f2u, 0xf800180fu, 0x07070707u, 0xbf810000u,
};

constexpr Quad FullQuad{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {1.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 1.0f, 0.5f, 1.0f},
    {1.0f, -1.0f, 0.5f, 1.0f}, {1.0f, 1.0f, 0.5f, 1.0f}, {-1.0f, 1.0f, 0.5f, 1.0f},
}};

class LowBlock {
public:
    LowBlock() {
#if defined(_WIN32) || defined(__APPLE__)
        data = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, 65536));
#ifdef _WIN32
        if (data != nullptr) GuestArena::GuestArenaCommit_nid_postfix(data, BlockBytes, PAGE_READWRITE, BlockBytes);
#else
        constexpr std::uint32_t ReadWriteProtection = 0x04;
        if (data != nullptr) GuestArena::GuestArenaCommit_nid_postfix(data, BlockBytes, ReadWriteProtection, BlockBytes);
#endif
#else
#ifdef ANYPS5_ENABLE_ASAN
        constexpr std::uintptr_t FirstHint = 0x60000000;
#else
        constexpr std::uintptr_t FirstHint = std::uintptr_t{1} << 32u;
#endif
        for (std::uintptr_t hint = FirstHint; data == nullptr && hint < GcnAddressLimit; hint += std::uintptr_t{1} << 32u) {
            void* mapped = mmap(reinterpret_cast<void*>(hint), BlockBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
            if (mapped != MAP_FAILED) data = static_cast<std::uint8_t*>(mapped);
        }
        if (data != nullptr && AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(data, BlockBytes);
#endif
        if (data == nullptr) return;
        std::memset(data, 0, BlockBytes);
        GuestAllocations::Mutation().Add(data, BlockBytes, true, true, true);
        AgcDriver::GuestMemory::CollectWritesUncached(Address(), BlockBytes);
    }

    ~LowBlock() {
        if (data == nullptr) return;
        AgcDriver::Graphics::StorageTexture::FlushPending(Address(), BlockBytes, nullptr, "test release");
        GuestAllocations::Mutation().Remove(data);
#if defined(_WIN32) || defined(__APPLE__)
        GuestArena::GuestArenaReset_nid_postfix(data, BlockBytes);
        GuestArena::GuestArenaRelease_nid_postfix(data, BlockBytes);
#else
        munmap(data, BlockBytes);
        if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(data, BlockBytes);
#endif
    }

    LowBlock(const LowBlock&) = delete;
    LowBlock& operator=(const LowBlock&) = delete;

    bool Usable() const { return data != nullptr && Address() + BlockBytes <= GcnAddressLimit; }
    std::uint64_t Address() const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data)); }
    std::uint64_t At(std::size_t offset) const { return Address() + offset; }
    std::uint8_t* Data(std::size_t offset) const { return data + offset; }

private:
    std::uint8_t* data = nullptr;
};

std::size_t TextureOffset(std::uint64_t base, std::uint32_t x, std::uint32_t y) {
    using namespace AgcDriver::Graphics;
    GuestTextureResource texture{};
    texture.baseAddress = base;
    texture.width = Width;
    texture.height = Height;
    texture.mipCount = 1u;
    texture.allocatedMipCount = 1u;
    texture.tileMode = TextureTileMode::kGcnThin1D;
    texture.dimension = TextureDimension::k2D;
    texture.format = 56u;
    texture.gcnPitch = Width;
    static const auto geometry = GcnTiling(TextureTileMode::kGcnThin1D, ElementBytes);
    static const auto surface = DescribeSurface(texture);
    const auto& mip = surface.mips[0];
    std::uint32_t inBlock = 0;
    for (std::uint32_t bit = 0; bit < 16u; ++bit) inBlock |= static_cast<std::uint32_t>(std::popcount((x & geometry.equation[bit] & 0xfffu) ^ ((y << 12u) & geometry.equation[bit] & 0xfff000u)) & 1) << bit;
    const auto block = static_cast<std::uint64_t>(y / geometry.blockHeight) * mip.blocksPerRow + x / geometry.blockWidth;
    return static_cast<std::size_t>(surface.GuestOffset(0, mip) + block * geometry.blockBytes + inBlock);
}

VkRect2D StripScissor(std::uint32_t viewport) {
    return {{static_cast<std::int32_t>(viewport * Strip), 0}, {Strip, viewport + 1u}};
}

void SetStrips(AgcDriver::Graphics::State& state) {
    state.viewportExports = 1u << 19u;
    std::array<VkViewport, AgcDriver::Graphics::MaxViewports> viewports{};
    for (std::uint32_t index = 0; index < viewports.size(); ++index) {
        viewports[index] = {static_cast<float>(index * Strip), static_cast<float>(Height), static_cast<float>(Strip), -static_cast<float>(Height), 0, 1};
        state.viewportScissors.push_back(StripScissor(index));
    }
    state.viewport = viewports[0];
    state.extraViewports.assign(viewports.begin() + 1, viewports.end());
    state.scissor = {{0, 0}, {Width, Height}};
}

void Draw(AgcDriver::VulkanDevice& device, const LowBlock& block, const AgcDriver::Graphics::ColorTarget& color, std::uint32_t viewport) {
    const auto target = device.Target();
    std::memcpy(block.Data(Vertices), FullQuad.data(), sizeof(FullQuad));
    const auto address = block.At(Vertices);
    const std::vector<std::uint32_t> vertexUserData{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (16u << 16u), static_cast<std::uint32_t>(sizeof(FullQuad)), 0xfacu | (7u << 12u) | (14u << 15u), viewport};
    ShaderRecompiler::ShaderVertexStageInfo vertexInfo{};
    vertexInfo.paClVsOutCntl = ViewportExports;
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {64u, 0, vertexUserData, std::nullopt, std::nullopt, vertexInfo, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertex.useCache = false;
    const auto vertexResult = ShaderRecompiler::Recompile(vertex);
    const auto vertexPush = static_cast<std::uint32_t>(vertexResult.pushConstants.size());
    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    const std::vector<std::uint32_t> pixelUserData(8, 0u);
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(PixelCode.data()), std::as_bytes(std::span(PixelCode))}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(PixelCode.data()), PixelCode, 0, {}},
        {64u, 0, pixelUserData, std::nullopt, pixel, std::nullopt, pixelMemory},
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
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 64u, 64u, std::nullopt, std::nullopt};
    state.colors = {color};
    state.color = color;
    state.hasColorTarget = true;
    state.renderExtent = {Width, Height};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.negativeOneToOne = false;
    SetStrips(state);
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask = 0xf;
    state.blends = {blend};
    state.blend = blend;
    state.blendConstants = {};
    state.samples = 1u;
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(FullQuad.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
    device.WaitIdle();
}

AgcDriver::Graphics::ColorTarget DecodeTarget(std::uint64_t base) {
    AgcDriver::Registers cx;
    cx[0x207] = ViewportExports;
    cx[0x318] = static_cast<std::uint32_t>(base >> 8u);
    cx[0x319] = Width / 8u - 1u;
    cx[0x31a] = Width * Height / 64u - 1u;
    cx[0x31b] = 0u;
    cx[0x31c] = (Format8888 << 2u) | BlendClamp;
    cx[0x31d] = Thin1DIndex;
    const auto target = AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
    Require(target.format == VK_FORMAT_R8G8B8A8_UNORM && target.address == base && target.bytes == SurfaceBytes, "the GCN color target did not decode as one thin 1D surface");
    return target;
}

void Check(std::span<const std::uint8_t> guest, std::uint64_t base, std::uint32_t viewport) {
    const auto scissor = StripScissor(viewport);
    const auto left = static_cast<std::uint32_t>(scissor.offset.x);
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const bool inside = x >= left && x < left + scissor.extent.width && y < scissor.extent.height;
            const auto expected = inside ? Drawn : Kept;
            const auto texel = guest.subspan(TextureOffset(base, x, y), ElementBytes);
            const bool matches = std::ranges::all_of(texel, [expected](std::uint8_t channel) { return channel == expected; });
            Require(matches, "every vertex exports viewport " + std::to_string(viewport) + " in w: texel (" + std::to_string(x) + ", " + std::to_string(y) + ") starts with " + std::to_string(texel[0]) + ", expected " + std::to_string(expected) + (inside ? " inside that viewport" : " outside that viewport"));
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto& capabilities = device->Target().supportedCapabilities;
        if (std::ranges::find(capabilities, MultiViewportCapability) == capabilities.end() || std::ranges::find(capabilities, ShaderViewportIndexLayerCapability) == capabilities.end()) {
            std::puts("skipped, the device has no multiViewport or VK_EXT_shader_viewport_index_layer");
            return VulkanTestSkipped;
        }
        ShaderRecompiler::SetGcnGuestShaders(true);
        const LowBlock block;
        if (!block.Usable()) {
            std::printf("skipped, no guest block below the 40-bit GCN color base range (0x%llx)\n", static_cast<unsigned long long>(block.Address()));
            return VulkanTestSkipped;
        }
        std::vector<std::uint8_t> guest(SurfaceBytes);
        for (std::size_t index = 0; index < DrawnViewports.size(); ++index) {
            const auto base = block.At(index * SurfaceStride);
            std::ranges::fill(guest, Kept);
            AgcDriver::GuestMemory::Write(base, std::as_bytes(std::span(guest)), 256);
            Draw(*device, block, DecodeTarget(base), DrawnViewports[index]);
            AgcDriver::Graphics::StorageTexture::FlushPending(base, SurfaceBytes, nullptr, "test read-back");
            device->WaitIdle();
            AgcDriver::GuestMemory::Read(base, std::as_writable_bytes(std::span(guest)), 256);
            Check(guest, base, DrawnViewports[index]);
        }
        std::puts("GCN viewport index tests passed: a vertex shader that exports the index in w of the misc vector draws into that viewport");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
