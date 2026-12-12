#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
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
#include <functional>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;
using Triangle = std::array<std::array<float, 4>, 3>;

constexpr std::uint32_t Width = 32;
constexpr std::uint32_t Height = 32;
constexpr std::uint32_t Depth = 8;
constexpr std::uint32_t ElementBytes = 4;
constexpr std::uint32_t Format8888 = 10u;
constexpr std::uint32_t BlendClamp = 1u << 15u;
constexpr std::uint32_t ThickTileIndex = 19u;
constexpr std::uint32_t LayerExports = (1u << 18u) | (1u << 21u);
constexpr std::size_t SliceBytes = std::size_t{Width} * Height * ElementBytes;
constexpr std::size_t VolumeBytes = SliceBytes * Depth;
constexpr std::size_t Vertices = 0x10000;
constexpr std::size_t BlockBytes = Vertices + 0x10000;
constexpr std::uint64_t GcnAddressLimit = std::uint64_t{1} << 40u;
constexpr std::array<std::uint32_t, 3> DrawnSlices{1u, 2u, 6u};

alignas(256) constexpr std::array<std::uint32_t, 10> VertexCode{
    0xe0382000u, 0x80000000u, 0xbf8c0f70u, 0xf80000cfu, 0x03020100u,
    0x7e080204u, 0x7e0a0280u, 0xf80008dfu, 0x05040505u, 0xbf810000u,
};

constexpr Triangle Lower{{{-1.0f, -1.0f, 0.5f, 1.0f}, {0.9f, -1.0f, 0.5f, 1.0f}, {-1.0f, 0.7f, 0.5f, 1.0f}}};

std::uint8_t DrawnBlue(std::uint32_t slice) {
    return static_cast<std::uint8_t>(16u + 16u * slice);
}

alignas(256) std::array<std::array<std::uint32_t, 16>, DrawnSlices.size()> Programs{};

std::span<const std::uint32_t> Program(std::size_t index, std::uint32_t slice) {
    constexpr std::uint32_t inverse255 = 0x3b808081u;
    auto& code = Programs.at(index);
    code = {
        0x7e084900u, 0x7e0a4901u,
        0x100808ffu, inverse255, 0x100a0affu, inverse255,
        0x7e0c02ffu, std::bit_cast<std::uint32_t>(static_cast<float>(DrawnBlue(slice)) / 255.0f),
        0x7e0e02f2u,
        0xf800180fu, 0x07060504u,
        0xbf810000u,
    };
    return std::span<const std::uint32_t>(code.data(), 12);
}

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

std::size_t ThickOffset(std::uint32_t x, std::uint32_t y, std::uint32_t z) {
    const auto bit = [](std::uint32_t value, std::uint32_t index) { return (value >> index) & 1u; };
    const std::array<std::uint32_t, 8> element{bit(x, 0), bit(y, 0), bit(x, 1), bit(z, 0), bit(y, 1), bit(z, 1), bit(x, 2), bit(y, 2)};
    std::uint32_t index = 0;
    for (std::uint32_t position = 0; position < element.size(); ++position) index |= element[position] << position;
    constexpr std::size_t microTileBytes = 8u * 8u * 4u * ElementBytes;
    const std::size_t slab = static_cast<std::size_t>(z / 4u) * SliceBytes * 4u;
    const std::size_t microTile = (static_cast<std::size_t>(y / 8u) * (Width / 8u) + x / 8u) * microTileBytes;
    return slab + microTile + static_cast<std::size_t>(index) * ElementBytes;
}

ShaderRecompiler::ShaderPixelStageInfo PixelInfo() {
    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    pixel.posX = true;
    pixel.posY = true;
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    return pixel;
}

void Draw(AgcDriver::VulkanDevice& device, const LowBlock& block, const AgcDriver::Graphics::ColorTarget& color, std::uint32_t layer, std::span<const std::uint32_t> pixelCode) {
    const auto target = device.Target();
    std::memcpy(block.Data(Vertices), Lower.data(), sizeof(Lower));
    const auto address = block.At(Vertices);
    const std::vector<std::uint32_t> vertexUserData{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (16u << 16u), static_cast<std::uint32_t>(sizeof(Lower)), 0xfacu | (7u << 12u) | (14u << 15u), layer};
    ShaderRecompiler::ShaderVertexStageInfo vertexInfo{};
    vertexInfo.paClVsOutCntl = LayerExports;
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
    const std::vector<std::uint32_t> pixelUserData(8, 0u);
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(pixelCode.data()), std::as_bytes(pixelCode)}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(pixelCode.data()), pixelCode, 0, {}},
        {64u, 0, pixelUserData, std::nullopt, PixelInfo(), std::nullopt, pixelMemory},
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
    state.viewport = {0, static_cast<float>(Height), static_cast<float>(Width), -static_cast<float>(Height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {Width, Height}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask = 0xf;
    state.blends = {blend};
    state.blend = blend;
    state.blendConstants = {};
    state.samples = 1u;
    state.renderLayers = color.layers;
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Lower.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
    device.WaitIdle();
}

std::array<std::uint8_t, 4> Background(std::uint32_t slice, std::uint32_t x, std::uint32_t y) {
    return {static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y), static_cast<std::uint8_t>(200u + slice), 0u};
}

std::array<std::uint8_t, 4> Drawn(std::uint32_t slice, std::uint32_t x, std::uint32_t y) {
    return {static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y), DrawnBlue(slice), 255u};
}

AgcDriver::Registers VolumeRegisters(std::uint64_t base) {
    AgcDriver::Registers cx;
    cx[0x207] = LayerExports;
    cx[0x318] = static_cast<std::uint32_t>(base >> 8u);
    cx[0x319] = Width / 8u - 1u;
    cx[0x31a] = Width * Height / 64u - 1u;
    cx[0x31b] = (Depth - 1u) << 13u;
    cx[0x31c] = (Format8888 << 2u) | BlendClamp;
    cx[0x31d] = ThickTileIndex | (ThickTileIndex << 5u);
    return cx;
}

void ExpectFailure(const std::function<void()>& action, const std::string& expected) {
    try {
        action();
    } catch (const std::exception& error) {
        Require(std::string(error.what()).find(expected) != std::string::npos, "expected \"" + expected + "\", got \"" + error.what() + "\"");
        return;
    }
    throw std::runtime_error("expected a failure containing \"" + expected + "\"");
}

AgcDriver::Graphics::ColorTarget DecodeVolume(std::uint64_t base) {
    const auto target = AgcDriver::Graphics::DecodeColorBuffer(VolumeRegisters(base), 0);
    Require(target.volume && target.depth == Depth && target.layers == Depth && target.depthSlice == 0u && target.arrayLastSlice == 0u && target.address == base && target.bytes == VolumeBytes && target.extent.width == Width && target.extent.height == Height && target.tileMode == AgcDriver::Graphics::ColorTileMode::GcnThick1D, "a thick 1D GCN view of slices 0 to 7 with a vertex render target index did not decode as an eight-slice 3D target of the whole volume");
    return target;
}

void RequireDecodeLimits(std::uint64_t base) {
    auto unlayered = VolumeRegisters(base);
    unlayered[0x207] = 0u;
    const auto single = AgcDriver::Graphics::DecodeColorBuffer(unlayered, 0);
    Require(single.volume && single.depth == Depth && single.layers == 1u && single.depthSlice == 0u, "a thick 1D GCN view without a vertex render target index did not draw into its first slice alone");
    auto later = VolumeRegisters(base);
    later[0x31b] |= 2u;
    ExpectFailure([&] { static_cast<void>(AgcDriver::Graphics::DecodeColorBuffer(later, 0)); }, "a PS4 thick color view that starts past slice 0 is not implemented");
    auto multisampled = VolumeRegisters(base);
    multisampled[0x207] = 0u;
    multisampled[0x31d] |= (1u << 12u) | (1u << 15u);
    ExpectFailure([&] { static_cast<void>(AgcDriver::Graphics::DecodeColorBuffer(multisampled, 0)); }, "multisampled PS4 thick color target");
    auto cleared = VolumeRegisters(base);
    cleared[0x31c] |= 1u << 13u;
    ExpectFailure([&] { static_cast<void>(AgcDriver::Graphics::DecodeColorBuffer(cleared, 0)); }, "fast-cleared or compressed PS4 thick color target");
    const AgcDriver::Graphics::ColorTargetLayout slice(Width, Height, AgcDriver::Graphics::ColorTileMode::GcnThick1D, ElementBytes);
    Require(slice.Bytes() == SliceBytes, "the 2D layout of a thick 1D color target does not span one slice");
    ExpectFailure([&] { static_cast<void>(slice.Offset(0, 0)); }, "addressed through its 3D surface");
}

std::size_t CheckVolume(AgcDriver::VulkanDevice& device, const LowBlock& block) {
    const auto base = block.At(0);
    AgcDriver::Graphics::GuestTextureResource volume{};
    volume.baseAddress = base;
    volume.width = Width;
    volume.height = Height;
    volume.depthOrLastArray = Depth - 1u;
    volume.mipCount = 1u;
    volume.allocatedMipCount = 1u;
    volume.tileMode = AgcDriver::Graphics::TextureTileMode::kGcnThick1D;
    volume.dimension = AgcDriver::Graphics::TextureDimension::k3D;
    volume.format = 56u;
    volume.gcnPitch = Width;
    const auto surface = AgcDriver::Graphics::DescribeSurface(volume);
    Require(surface.guestBytes == VolumeBytes, "the texture path does not see the thick 1D volume as eight whole slices");
    std::vector<std::uint8_t> guest(VolumeBytes);
    for (std::uint32_t z = 0; z < Depth; ++z) {
        for (std::uint32_t y = 0; y < Height; ++y) {
            for (std::uint32_t x = 0; x < Width; ++x) std::memcpy(guest.data() + ThickOffset(x, y, z), Background(z, x, y).data(), ElementBytes);
        }
    }
    AgcDriver::GuestMemory::Write(base, std::as_bytes(std::span(guest)), 256);
    const auto target = DecodeVolume(base);
    for (std::size_t index = 0; index < DrawnSlices.size(); ++index) Draw(device, block, target, DrawnSlices[index], Program(index, DrawnSlices[index]));
    AgcDriver::Graphics::StorageTexture::FlushPending(base, VolumeBytes, nullptr, "test read-back");
    device.WaitIdle();
    AgcDriver::GuestMemory::Read(base, std::as_writable_bytes(std::span(guest)), 256);
    std::size_t drawnTotal = 0;
    for (std::uint32_t z = 0; z < Depth; ++z) {
        const bool drawnSlice = std::ranges::find(DrawnSlices, z) != DrawnSlices.end();
        std::size_t drawn = 0;
        for (std::uint32_t y = 0; y < Height; ++y) {
            for (std::uint32_t x = 0; x < Width; ++x) {
                const auto* texel = guest.data() + ThickOffset(x, y, z);
                const bool kept = std::memcmp(texel, Background(z, x, y).data(), ElementBytes) == 0;
                const bool written = drawnSlice && std::memcmp(texel, Drawn(z, x, y).data(), ElementBytes) == 0;
                if (!kept && !written) {
                    char text[192];
                    std::snprintf(text, sizeof(text), "slice %u: the texel the thick 1D layout places at (%u, %u) holds %02x %02x %02x %02x, %s", z, x, y, texel[0], texel[1], texel[2], texel[3], drawnSlice ? "neither its background nor the color drawn for it" : "which no render target index chose, but not its background");
                    throw std::runtime_error(text);
                }
                drawn += written ? 1u : 0u;
            }
        }
        const auto texels = std::size_t{Width} * Height;
        Require(!drawnSlice || (drawn > texels / 4u && drawn < texels * 3u / 4u), "slice " + std::to_string(z) + ": the triangle covers " + std::to_string(drawn) + " of " + std::to_string(texels) + " texels");
        drawnTotal += drawn;
    }
    return drawnTotal;
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        ShaderRecompiler::SetGcnGuestShaders(true);
        const LowBlock block;
        if (!block.Usable()) {
            std::printf("skipped, no guest block below the 40-bit GCN color base range (0x%llx)\n", static_cast<unsigned long long>(block.Address()));
            return VulkanTestSkipped;
        }
        RequireDecodeLimits(block.At(0));
        const auto drawn = CheckVolume(*device, block);
        std::printf("GCN thick color target tests passed: draws exporting render target index 1, 2 and 6 into a 32x32x8 thick 1D volume land in those depth slices where the texture path places them (%zu texels), and the other five slices keep their background\n", drawn);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
