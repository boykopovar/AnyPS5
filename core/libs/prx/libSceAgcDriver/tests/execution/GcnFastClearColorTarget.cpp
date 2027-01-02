#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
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
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;
using Color = std::array<float, 4>;
using Texel = std::array<std::uint8_t, 4>;
using Triangle = std::array<std::array<float, 4>, 3>;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 64;
constexpr std::uint32_t Format8888 = 10u;
constexpr std::uint32_t BlendClamp = 1u << 15u;
constexpr std::uint32_t FastClear = 1u << 13u;
constexpr std::uint32_t Compression = 1u << 14u;
constexpr std::uint32_t OneFragmentSamples = 4;
constexpr std::uint32_t Thin1D = 13u;
constexpr std::size_t ColorBytes = Width * Height * 4u;
constexpr std::size_t CmaskBytes = 128u;
constexpr std::size_t Slot = 0x10000;
constexpr std::size_t FmaskBytes = Width * Height;
constexpr std::size_t BlockBytes = 112u * Slot;
constexpr std::size_t Vertices = 111u * Slot;
constexpr std::uint32_t Thin2D = 14u;
constexpr std::uint32_t TiledWidth = 512;
constexpr std::uint32_t TiledHeight = 512;
constexpr std::size_t TiledColorBytes = TiledWidth * TiledHeight * 4u;
constexpr std::size_t TiledCmaskBytes = 2048u;
constexpr std::uint32_t SmallTiledSize = 128;
constexpr std::uint64_t GcnAddressLimit = std::uint64_t{1} << 40u;
constexpr std::uint32_t RedClear = 0xff0000ffu;
constexpr Texel Red{0xff, 0x00, 0x00, 0xff};
constexpr Texel Green{0x00, 0xff, 0x00, 0xff};
constexpr Texel Blue{0x00, 0x00, 0xff, 0xff};

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000u, 0x80000000u, 0xbf8c0f70u, 0xf80008cfu, 0x03020100u, 0xbf810000u,
};

constexpr Triangle Lower{{{-1.0f, -1.0f, 0.5f, 1.0f}, {0.9f, -1.0f, 0.5f, 1.0f}, {-1.0f, 0.7f, 0.5f, 1.0f}}};

alignas(256) std::array<std::uint32_t, 64> GreenProgram{};

std::span<const std::uint32_t> Program(const Color& color) {
    std::size_t at = 0;
    for (std::uint32_t channel = 0; channel < 4; ++channel) {
        GreenProgram[at++] = 0x7e0002ffu | ((4u + channel) << 17u);
        GreenProgram[at++] = std::bit_cast<std::uint32_t>(color[channel]);
    }
    GreenProgram[at++] = 0xf800180fu;
    GreenProgram[at++] = 0x07060504u;
    GreenProgram[at++] = 0xbf810000u;
    return std::span<const std::uint32_t>(GreenProgram.data(), at);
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

private:
    std::uint8_t* data = nullptr;
};

struct Case {
    std::size_t color;
    std::size_t cmask;
    std::size_t fmask = 0;
    std::uint32_t slice = 0;
};

constexpr Case Cleared{0u * Slot, 1u * Slot};
constexpr Case Expanded{2u * Slot, 3u * Slot};
constexpr Case Mixed{4u * Slot, 5u * Slot};
constexpr Case Eliminated{6u * Slot, 7u * Slot};
constexpr Case OneCleared{8u * Slot, 9u * Slot, 10u * Slot};
constexpr Case OneExpanded{11u * Slot, 12u * Slot, 13u * Slot};
constexpr Case OneUnknownCode{14u * Slot, 15u * Slot, 16u * Slot};
constexpr Case SliceCleared{17u * Slot, 18u * Slot, 0u, 1u};
constexpr Case OneSliceCleared{19u * Slot, 20u * Slot, 21u * Slot, 1u};
constexpr Case TiledPartial{22u * Slot, 38u * Slot};
constexpr Case TiledCodeOne{39u * Slot, 55u * Slot};
constexpr Case TiledUnknownCode{56u * Slot, 72u * Slot};
constexpr Case SmallTiledPartial{73u * Slot, 74u * Slot};
constexpr Case ProofSmall{75u * Slot, 76u * Slot};
constexpr Case ProofLarge{77u * Slot, 76u * Slot};
constexpr Case SplitSmall{93u * Slot, 94u * Slot};
constexpr Case SplitLarge{95u * Slot, 94u * Slot};
constexpr Case PendingFill{96u * Slot, 97u * Slot};
constexpr Case Layered{98u * Slot, 100u * Slot};

AgcDriver::Graphics::ColorTarget DecodeTarget(const LowBlock& block, const Case& at) {
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(block.At(at.color) >> 8u);
    cx[0x319] = Width / 8u - 1u;
    cx[0x31a] = Width * Height / 64u - 1u;
    cx[0x31b] = at.slice | (at.slice << 13u);
    const bool oneFragment = at.fmask != 0u;
    cx[0x31c] = (Format8888 << 2u) | BlendClamp | FastClear | (oneFragment ? Compression : 0u);
    cx[0x31d] = Thin1D | (oneFragment ? static_cast<std::uint32_t>(std::countr_zero(OneFragmentSamples)) << 12u : 0u);
    cx[0x31f] = static_cast<std::uint32_t>(block.At(at.cmask) >> 8u);
    cx[0x320] = static_cast<std::uint32_t>(CmaskBytes / 128u - 1u);
    cx[0x321] = oneFragment ? static_cast<std::uint32_t>(block.At(at.fmask) >> 8u) : 0u;
    cx[0x322] = Width * Height / 64u - 1u;
    cx[0x323] = RedClear;
    cx[0x324] = 0u;
    const auto target = AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
    Require(target.samples == 1u && target.cmaskFastClear && target.cmaskAddress == block.At(at.cmask) + at.slice * CmaskBytes && target.cmaskBytes == CmaskBytes, "the fast-cleared GCN target did not decode with the CMASK of its slice");
    Require(!oneFragment || (target.coverageSamples == OneFragmentSamples && target.fmaskAddress == block.At(at.fmask) + at.slice * FmaskBytes && target.gcnFmaskBytes == FmaskBytes), "the fast-cleared 4-sample 1-fragment GCN target did not decode with its coverage samples and the FMASK of its slice");
    Require(target.format == VK_FORMAT_R8G8B8A8_UNORM && target.address == block.At(at.color) + at.slice * ColorBytes && target.bytes == ColorBytes && target.tileMode == AgcDriver::Graphics::ColorTileMode::GcnThin1D, "the 8_8_8_8 unorm GCN target did not decode as a thin 1D RGBA8 target at its slice");
    return target;
}

AgcDriver::Graphics::ColorTarget DecodeTiledTarget(const LowBlock& block, const Case& at, std::uint32_t size = TiledWidth, std::size_t slice = 0, std::uint32_t layers = 1) {
    const auto cmaskSlice = slice != 0u ? slice : static_cast<std::size_t>((size + 511u) / 512u * 512u) * ((size + 255u) / 256u * 256u) / 128u;
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(block.At(at.color) >> 8u);
    cx[0x319] = size / 8u - 1u;
    cx[0x31a] = size * size / 64u - 1u;
    cx[0x207] = layers > 1u ? 1u << 18u : 0u;
    cx[0x31b] = (layers - 1u) << 13u;
    cx[0x31c] = (Format8888 << 2u) | BlendClamp | FastClear;
    cx[0x31d] = Thin2D;
    cx[0x31f] = static_cast<std::uint32_t>(block.At(at.cmask) >> 8u);
    cx[0x320] = static_cast<std::uint32_t>(cmaskSlice / 128u - 1u);
    cx[0x323] = RedClear;
    cx[0x324] = 0u;
    const auto target = AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
    Require(target.samples == 1u && target.cmaskFastClear && target.cmaskAddress == block.At(at.cmask) && target.cmaskBytes == cmaskSlice && target.bytes == static_cast<std::size_t>(size) * size * 4u && target.tileMode == AgcDriver::Graphics::ColorTileMode::GcnThin2D, "the fast-cleared GCN target did not decode as a 2D thin target with the CB_COLOR_CMASK_SLICE Mesa gives it");
    Require(target.layers == layers, "the fast-cleared 2D thin GCN target did not decode with every slice of its color view");
    return target;
}

void Fill(std::uint64_t address, std::size_t bytes, std::span<const std::uint8_t> pattern) {
    std::vector<std::byte> data(bytes);
    for (std::size_t offset = 0; offset < bytes; ++offset) data[offset] = static_cast<std::byte>(pattern[offset % pattern.size()]);
    AgcDriver::GuestMemory::Write(address, data, 256);
}

std::vector<std::uint8_t> Stored(std::uint64_t address, std::size_t bytes) {
    AgcDriver::Graphics::StorageTexture::FlushPending(address, bytes, nullptr, "test read-back");
    std::vector<std::uint8_t> stored(bytes);
    AgcDriver::GuestMemory::Read(address, std::as_writable_bytes(std::span(stored)), 1);
    return stored;
}

std::size_t Count(std::span<const std::uint8_t> texels, const Texel& value) {
    std::size_t count = 0;
    for (std::size_t offset = 0; offset + 4u <= texels.size(); offset += 4u) {
        if (std::equal(value.begin(), value.end(), texels.begin() + static_cast<std::ptrdiff_t>(offset))) ++count;
    }
    return count;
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

void Draw(AgcDriver::VulkanDevice& device, const LowBlock& block, const AgcDriver::Graphics::ColorTarget& color, std::span<const std::uint32_t> pixelCode) {
    const auto target = device.Target();
    std::vector<std::byte> vertices(sizeof(Lower));
    std::memcpy(vertices.data(), Lower.data(), sizeof(Lower));
    AgcDriver::GuestMemory::Write(block.At(Vertices), vertices, 256);
    const auto address = block.At(Vertices);
    const std::vector<std::uint32_t> vertexUserData{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (16u << 16u), static_cast<std::uint32_t>(sizeof(Lower)), 0xfacu | (7u << 12u) | (14u << 15u)};
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {64u, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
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
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Lower.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
    device.WaitIdle();
}

void Eliminate(AgcDriver::VulkanDevice& device, const AgcDriver::Graphics::ColorTarget& color) {
    AgcDriver::Graphics::ColorMetadataPass pass{};
    pass.mode = AgcDriver::Graphics::ColorMetadataPass::Mode::EliminateFastClear;
    pass.targets = {color};
    device.ColorMetadataPass(pass);
    device.WaitIdle();
}

std::size_t TiledTexelsMismatching(std::span<const std::uint8_t> stored, const std::vector<std::pair<std::uint32_t, std::uint32_t>>& clearedTiles) {
    const AgcDriver::Graphics::ColorTargetLayout surface(TiledWidth, TiledHeight, AgcDriver::Graphics::ColorTileMode::GcnThin2D, 4u);
    std::size_t mismatches = 0;
    for (std::uint32_t y = 0; y < TiledHeight; ++y) {
        for (std::uint32_t x = 0; x < TiledWidth; ++x) {
            const bool cleared = std::find(clearedTiles.begin(), clearedTiles.end(), std::pair{x / 8u, y / 8u}) != clearedTiles.end();
            const auto& expected = cleared ? Red : Blue;
            if (!std::equal(expected.begin(), expected.end(), stored.begin() + static_cast<std::ptrdiff_t>(surface.Offset(x, y)))) ++mismatches;
        }
    }
    return mismatches;
}

bool AllBytes(std::span<const std::uint8_t> bytes, std::uint8_t value) {
    return std::all_of(bytes.begin(), bytes.end(), [&](std::uint8_t entry) { return entry == value; });
}

bool Guarded(std::uint64_t address) {
    try {
        AgcDriver::Graphics::RequireNoMultisampleColorTarget(address, 256u, "a test read");
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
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
        const auto green = Program({0.0f, 1.0f, 0.0f, 1.0f});
        constexpr auto texels = Width * Height;

        Fill(block.At(Cleared.cmask), CmaskBytes, std::array<std::uint8_t, 1>{0x00});
        Draw(*device, block, DecodeTarget(block, Cleared), green);
        const auto cleared = Stored(block.At(Cleared.color), ColorBytes);
        const auto clearedRed = Count(cleared, Red);
        const auto clearedGreen = Count(cleared, Green);
        Require(clearedRed > 0u && clearedGreen > 0u && clearedRed + clearedGreen == texels, "a draw over a GCN target whose CMASK holds the fast clear code did not land on the clear color everywhere else: " + std::to_string(clearedRed) + " red and " + std::to_string(clearedGreen) + " green of " + std::to_string(texels) + " texels");
        Require(AllBytes(Stored(block.At(Cleared.cmask), CmaskBytes), 0xffu), "the CMASK of the materialized GCN fast clear was not expanded");

        Fill(block.At(Expanded.cmask), CmaskBytes, std::array<std::uint8_t, 1>{0xff});
        Fill(block.At(Expanded.color), ColorBytes, Blue);
        Draw(*device, block, DecodeTarget(block, Expanded), green);
        const auto expanded = Stored(block.At(Expanded.color), ColorBytes);
        const auto expandedBlue = Count(expanded, Blue);
        const auto expandedGreen = Count(expanded, Green);
        Require(expandedBlue > 0u && expandedGreen > 0u && expandedBlue + expandedGreen == texels && Count(expanded, Red) == 0u, "a draw over a GCN target whose CMASK is expanded did not keep its texels: " + std::to_string(expandedBlue) + " blue and " + std::to_string(expandedGreen) + " green of " + std::to_string(texels) + " texels");
        Require(clearedGreen == expandedGreen, "the same triangle covered a different number of texels over the cleared and the expanded GCN target");

        Fill(block.At(Eliminated.cmask), CmaskBytes, std::array<std::uint8_t, 1>{0x00});
        AgcDriver::Graphics::ColorMetadataPass pass{};
        pass.mode = AgcDriver::Graphics::ColorMetadataPass::Mode::EliminateFastClear;
        pass.targets = {DecodeTarget(block, Eliminated)};
        device->ColorMetadataPass(pass);
        device->WaitIdle();
        Require(Count(Stored(block.At(Eliminated.color), ColorBytes), Red) == texels, "the fast clear eliminate of a GCN target did not store the clear color in every texel");
        Require(AllBytes(Stored(block.At(Eliminated.cmask), CmaskBytes), 0xffu), "the fast clear eliminate of a GCN target did not expand its CMASK");

        Fill(block.At(OneCleared.cmask), CmaskBytes, std::array<std::uint8_t, 1>{0x00});
        Draw(*device, block, DecodeTarget(block, OneCleared), green);
        const auto oneCleared = Stored(block.At(OneCleared.color), ColorBytes);
        Require(Count(oneCleared, Red) + Count(oneCleared, Green) == texels && Count(oneCleared, Green) == clearedGreen, "a draw over a 4-sample 1-fragment GCN target whose CMASK holds the fast clear code did not land on the clear color everywhere else");
        Require(AllBytes(Stored(block.At(OneCleared.cmask), CmaskBytes), 0xffu), "the CMASK of the materialized one-fragment GCN fast clear was not expanded");

        Fill(block.At(OneExpanded.cmask), CmaskBytes, std::array<std::uint8_t, 1>{0xcc});
        Fill(block.At(OneExpanded.color), ColorBytes, Blue);
        Draw(*device, block, DecodeTarget(block, OneExpanded), green);
        const auto oneExpanded = Stored(block.At(OneExpanded.color), ColorBytes);
        Require(Count(oneExpanded, Blue) + Count(oneExpanded, Green) == texels && Count(oneExpanded, Red) == 0u, "a draw over a 4-sample 1-fragment GCN target whose CMASK holds code 0xc on every tile did not keep its texels");

        std::array<std::uint8_t, CmaskBytes> mixed{};
        mixed[CmaskBytes / 2u] = 0x0fu;
        Fill(block.At(Mixed.cmask), CmaskBytes, mixed);
        std::string refusal;
        try {
            Draw(*device, block, DecodeTarget(block, Mixed), green);
        } catch (const std::runtime_error& error) {
            refusal = error.what();
        }
        Require(refusal.find("fast clears only some tiles") != std::string::npos, "a GCN CMASK with mixed codes was not refused by name: " + refusal);

        Fill(block.At(OneUnknownCode.cmask), CmaskBytes, std::array<std::uint8_t, 1>{0x55});
        std::string unknown;
        try {
            Draw(*device, block, DecodeTarget(block, OneUnknownCode), green);
        } catch (const std::runtime_error& error) {
            unknown = error.what();
        }
        Require(unknown.find("CMASK code 0x5 of a one-fragment GCN color target is not implemented") != std::string::npos, "an unknown CMASK code of a one-fragment GCN target was not refused by name: " + unknown);

        std::array<std::uint8_t, 2u * CmaskBytes> sliceMasks{};
        std::fill_n(sliceMasks.begin(), CmaskBytes, std::uint8_t{0xff});
        for (const auto& at : {SliceCleared, OneSliceCleared}) {
            const auto kind = std::string(at.fmask != 0u ? "a 4-sample 1-fragment" : "a single-sample");
            Fill(block.At(at.color), 2u * ColorBytes, Blue);
            Fill(block.At(at.cmask), sliceMasks.size(), sliceMasks);
            Draw(*device, block, DecodeTarget(block, at), green);
            const auto drawn = Stored(block.At(at.color) + ColorBytes, ColorBytes);
            Require(Count(drawn, Red) + Count(drawn, Green) == texels && Count(drawn, Green) == clearedGreen, "a draw into slice 1 of " + kind + " GCN array whose slice 1 CMASK holds the fast clear code did not land on the clear color everywhere else: " + std::to_string(Count(drawn, Red)) + " red, " + std::to_string(Count(drawn, Green)) + " green and " + std::to_string(Count(drawn, Blue)) + " blue of " + std::to_string(texels) + " texels");
            Require(Count(Stored(block.At(at.color), ColorBytes), Blue) == texels, "a draw into slice 1 of " + kind + " fast-cleared GCN array changed slice 0");
            Require(AllBytes(Stored(block.At(at.cmask), 2u * CmaskBytes), 0xffu), "the CMASK of slice 1 of " + kind + " GCN array was not expanded where that slice's CMASK starts");
        }
        Require(Guarded(block.At(OneSliceCleared.fmask) + FmaskBytes) && !Guarded(block.At(OneSliceCleared.fmask)), "the FMASK guard of slice 1 of a 4-sample 1-fragment GCN array does not cover that slice's FMASK alone");

        std::array<std::uint8_t, TiledCmaskBytes> partial{};
        partial.fill(0xffu);
        partial[0] = 0x00u;
        partial[1] = 0xf0u;
        partial[256] = 0xf0u;
        partial[1024] = 0xf0u;
        Fill(block.At(TiledPartial.cmask), TiledCmaskBytes, partial);
        Fill(block.At(TiledPartial.color), TiledColorBytes, Blue);
        Eliminate(*device, DecodeTiledTarget(block, TiledPartial));
        const auto partialMismatches = TiledTexelsMismatching(Stored(block.At(TiledPartial.color), TiledColorBytes), {{0u, 0u}, {1u, 1u}, {2u, 3u}, {1u, 0u}, {4u, 0u}});
        Require(partialMismatches == 0u, "the fast clear eliminate of a 2D thin GCN target whose CMASK clears nibbles 0, 1, 2, 512 and 2048 did not store the clear color in tiles (0,0), (1,1), (2,3), (1,0) and (4,0) alone: " + std::to_string(partialMismatches) + " texels differ");
        Require(AllBytes(Stored(block.At(TiledPartial.cmask), TiledCmaskBytes), 0xffu), "the fast clear eliminate of a partly cleared 2D thin GCN target did not expand its CMASK");

        std::array<std::uint8_t, 256> codeOne{};
        codeOne.fill(0x10u);
        std::fill_n(codeOne.begin() + 128, 128, std::uint8_t{0x00});
        Fill(block.At(TiledCodeOne.cmask), TiledCmaskBytes, codeOne);
        Fill(block.At(TiledCodeOne.color), TiledColorBytes, Blue);
        Eliminate(*device, DecodeTiledTarget(block, TiledCodeOne));
        Require(Count(Stored(block.At(TiledCodeOne.color), TiledColorBytes), Red) == TiledWidth * TiledHeight, "the fast clear eliminate of a single-sample GCN target whose CMASK holds codes 0 and 1 did not store the clear color in every texel");
        Require(AllBytes(Stored(block.At(TiledCodeOne.cmask), TiledCmaskBytes), 0xffu), "the fast clear eliminate of a single-sample GCN target under codes 0 and 1 did not expand its CMASK");

        Fill(block.At(TiledUnknownCode.cmask), TiledCmaskBytes, std::array<std::uint8_t, 1>{0x55});
        Fill(block.At(SmallTiledPartial.cmask), 1024u, partial);
        std::string undersized;
        try {
            Eliminate(*device, DecodeTiledTarget(block, SmallTiledPartial, SmallTiledSize));
        } catch (const std::runtime_error& error) {
            undersized = error.what();
        }
        Require(undersized.find("CMASK_SLICE smaller than addrlib's padded CMASK") != std::string::npos, "a partial CMASK of a 128x128 2D thin target, whose 1024-byte CMASK_SLICE is smaller than addrlib's 2048-byte CMASK, was not refused by name: " + undersized);

        std::string singleUnknown;
        try {
            Eliminate(*device, DecodeTiledTarget(block, TiledUnknownCode));
        } catch (const std::runtime_error& error) {
            singleUnknown = error.what();
        }
        Require(singleUnknown.find("CMASK code 0x5 of a single-sample GCN color target is not implemented") != std::string::npos, "CMASK code 0x5 of a single-sample GCN target was not refused by name: " + singleUnknown);

        std::array<std::uint8_t, TiledCmaskBytes> outside{};
        outside.fill(0xffu);
        const auto outsideNibble = AgcDriver::Graphics::GcnCmaskLayout(TiledWidth, TiledHeight).Nibble(32u, 0u);
        outside[outsideNibble / 2u] &= static_cast<std::uint8_t>(~(0xfu << ((outsideNibble % 2u) * 4u)));
        Fill(block.At(ProofSmall.cmask), TiledCmaskBytes, outside);
        Fill(block.At(ProofSmall.color), static_cast<std::size_t>(SmallTiledSize) * SmallTiledSize * 4u, Blue);
        Eliminate(*device, DecodeTiledTarget(block, ProofSmall, SmallTiledSize, TiledCmaskBytes));
        Require(Count(Stored(block.At(ProofSmall.color), static_cast<std::size_t>(SmallTiledSize) * SmallTiledSize * 4u), Blue) == SmallTiledSize * SmallTiledSize, "the fast clear eliminate of a 128x128 2D thin GCN target changed its texels although none of its tiles is cleared");
        Fill(block.At(ProofLarge.color), TiledColorBytes, Blue);
        Eliminate(*device, DecodeTiledTarget(block, ProofLarge));
        const auto proofMismatches = TiledTexelsMismatching(Stored(block.At(ProofLarge.color), TiledColorBytes), {{32u, 0u}});
        Require(proofMismatches == 0u, "the fast clear eliminate of a 512x512 2D thin GCN target, over a CMASK whose only cleared tile (32,0) lies outside a 128x128 target that used it first, did not store the clear color in tile (32,0) alone: " + std::to_string(proofMismatches) + " texels differ");
        Require(AllBytes(Stored(block.At(ProofLarge.cmask), TiledCmaskBytes), 0xffu), "the fast clear eliminate of a 512x512 2D thin GCN target after a 128x128 target used its CMASK did not expand it");

        std::array<std::uint8_t, TiledCmaskBytes> split{};
        split.fill(0xffu);
        const AgcDriver::Graphics::GcnCmaskLayout splitLayout(TiledWidth, TiledHeight);
        for (const auto nibble : {splitLayout.Nibble(0u, 0u), splitLayout.Nibble(32u, 0u)}) split[nibble / 2u] &= static_cast<std::uint8_t>(~(0xfu << ((nibble % 2u) * 4u)));
        Fill(block.At(SplitSmall.cmask), TiledCmaskBytes, split);
        Fill(block.At(SplitSmall.color), static_cast<std::size_t>(SmallTiledSize) * SmallTiledSize * 4u, Blue);
        Eliminate(*device, DecodeTiledTarget(block, SplitSmall, SmallTiledSize, TiledCmaskBytes));
        Require(Count(Stored(block.At(SplitSmall.color), static_cast<std::size_t>(SmallTiledSize) * SmallTiledSize * 4u), Red) == 64u, "the fast clear eliminate of a 128x128 2D thin GCN target whose CMASK clears tile (0,0) did not store the clear color in that tile alone");
        Fill(block.At(SplitLarge.color), TiledColorBytes, Blue);
        Eliminate(*device, DecodeTiledTarget(block, SplitLarge));
        const auto splitMismatches = TiledTexelsMismatching(Stored(block.At(SplitLarge.color), TiledColorBytes), {{32u, 0u}});
        Require(splitMismatches == 0u, "the fast clear eliminate of a 512x512 2D thin GCN target, after a 128x128 target materialized tile (0,0) of the same CMASK, did not store the clear color in tile (32,0) alone: " + std::to_string(splitMismatches) + " texels differ");
        Require(AllBytes(Stored(block.At(SplitLarge.cmask), TiledCmaskBytes), 0xffu), "the fast clear eliminate of a 512x512 2D thin GCN target after a 128x128 target materialized part of its CMASK did not expand it");

        const auto pendingTarget = DecodeTiledTarget(block, PendingFill, SmallTiledSize, TiledCmaskBytes);
        const auto pendingCmask = block.At(PendingFill.cmask);
        Fill(block.At(PendingFill.color), static_cast<std::size_t>(SmallTiledSize) * SmallTiledSize * 4u, Blue);
        Fill(pendingCmask, TiledCmaskBytes, std::array<std::uint8_t, 1>{0xff});
        {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            const std::array<std::uint32_t, 4> clearCode{0u, 0u, 0u, 0u};
            Require(device->FillBuffer(pendingCmask, TiledCmaskBytes, clearCode), "the fast clear code was not filled into the GCN CMASK on the GPU");
            const auto* recorder = AgcDriver::Graphics::Recorder::Active();
            Require(recorder != nullptr, "no recorder holds the GPU fill of the GCN CMASK");
            const auto filled = recorder->PendingWritesOver(pendingCmask, TiledCmaskBytes);
            const auto fill = std::find_if(filled.begin(), filled.end(), [&](const AgcDriver::Graphics::Recorder::PendingWrite& write) { return write.word == 0 && write.begin <= pendingCmask && write.end >= pendingCmask + TiledCmaskBytes; });
            Require(fill != filled.end(), "the GPU fill of the GCN CMASK was not noted as a pending word fill");
            const auto note = fill->note;
            AgcDriver::Graphics::ColorMetadataPass pass{};
            pass.mode = AgcDriver::Graphics::ColorMetadataPass::Mode::EliminateFastClear;
            pass.targets = {pendingTarget};
            device->ColorMetadataPass(pass);
            const auto after = recorder->PendingWritesOver(pendingCmask, TiledCmaskBytes);
            Require(std::any_of(after.begin(), after.end(), [&](const AgcDriver::Graphics::Recorder::PendingWrite& write) { return write.note == note; }), "the fast clear eliminate of a GCN target waited for the GPU fill of its CMASK instead of taking the CMASK from the fill");
        }
        device->WaitIdle();
        Require(Count(Stored(block.At(PendingFill.color), static_cast<std::size_t>(SmallTiledSize) * SmallTiledSize * 4u), Red) == SmallTiledSize * SmallTiledSize, "the fast clear eliminate of a GCN target whose CMASK a pending GPU fill cleared did not store the clear color in every texel");
        std::vector<std::uint8_t> expandedPending(TiledCmaskBytes, 0u);
        const AgcDriver::Graphics::GcnCmaskLayout pendingLayout(SmallTiledSize, SmallTiledSize);
        for (std::uint32_t tileY = 0; tileY < pendingLayout.TilesY(); ++tileY) {
            for (std::uint32_t tileX = 0; tileX < pendingLayout.TilesX(); ++tileX) {
                const auto nibble = pendingLayout.Nibble(tileX, tileY);
                expandedPending[nibble / 2u] |= static_cast<std::uint8_t>(0xfu << ((nibble % 2u) * 4u));
            }
        }
        Require(Stored(pendingCmask, TiledCmaskBytes) == expandedPending, "the fast clear eliminate of a GCN target whose CMASK a pending GPU fill cleared did not expand the CMASK nibbles of its tiles alone");

        constexpr std::uint32_t Layers = 2;
        constexpr std::size_t LayerBytes = static_cast<std::size_t>(SmallTiledSize) * SmallTiledSize * 4u;
        const auto layeredTarget = DecodeTiledTarget(block, Layered, SmallTiledSize, TiledCmaskBytes, Layers);
        Fill(block.At(Layered.color), Layers * LayerBytes, Blue);
        Fill(block.At(Layered.cmask), Layers * TiledCmaskBytes, std::array<std::uint8_t, 1>{0x00});
        Eliminate(*device, layeredTarget);
        for (std::uint32_t layer = 0; layer < Layers; ++layer) {
            const auto red = Count(Stored(block.At(Layered.color) + layer * LayerBytes, LayerBytes), Red);
            Require(red == SmallTiledSize * SmallTiledSize, "the fast clear eliminate of a two-layer 2D thin GCN target stored the clear color in " + std::to_string(red) + " of the " + std::to_string(SmallTiledSize * SmallTiledSize) + " texels of layer " + std::to_string(layer));
            Require(Stored(block.At(Layered.cmask) + layer * TiledCmaskBytes, TiledCmaskBytes) == expandedPending, "the fast clear eliminate of a two-layer 2D thin GCN target did not expand the CMASK nibbles of layer " + std::to_string(layer));
        }

        std::vector<std::uint8_t> layerMasks(Layers * TiledCmaskBytes, 0xffu);
        const auto layerNibble = pendingLayout.Nibble(1u, 0u);
        layerMasks[TiledCmaskBytes + layerNibble / 2u] &= static_cast<std::uint8_t>(~(0xfu << ((layerNibble % 2u) * 4u)));
        Fill(block.At(Layered.color), Layers * LayerBytes, Blue);
        Fill(block.At(Layered.cmask), layerMasks.size(), layerMasks);
        Eliminate(*device, layeredTarget);
        Require(Count(Stored(block.At(Layered.color), LayerBytes), Blue) == SmallTiledSize * SmallTiledSize, "the fast clear eliminate of a two-layer 2D thin GCN target whose CMASK clears a tile of layer 1 changed layer 0");
        const auto layerTexels = Stored(block.At(Layered.color) + LayerBytes, LayerBytes);
        const auto layerXor = AgcDriver::Graphics::GcnLayerBankXor(AgcDriver::Graphics::GcnTiling(AgcDriver::Graphics::TextureTileMode::kGcnThin2D, 4u), 1u);
        Require(layerXor != 0u, "layer 1 of a 2D thin GCN array has no bank rotation to test");
        const AgcDriver::Graphics::ColorTargetLayout layerSurface(SmallTiledSize, SmallTiledSize, AgcDriver::Graphics::ColorTileMode::GcnThin2D, 4u, layerXor);
        std::size_t layerMismatches = 0;
        for (std::uint32_t y = 0; y < SmallTiledSize; ++y) {
            for (std::uint32_t x = 0; x < SmallTiledSize; ++x) {
                const auto& expected = x / 8u == 1u && y / 8u == 0u ? Red : Blue;
                if (!std::equal(expected.begin(), expected.end(), layerTexels.begin() + static_cast<std::ptrdiff_t>(layerSurface.Offset(x, y)))) ++layerMismatches;
            }
        }
        Require(layerMismatches == 0u, "the fast clear eliminate of a two-layer 2D thin GCN target whose CMASK clears tile (1,0) of layer 1 did not store the clear color in that tile alone, through the bank rotation of layer 1: " + std::to_string(layerMismatches) + " texels differ");
        Require(AllBytes(Stored(block.At(Layered.cmask), Layers * TiledCmaskBytes), 0xffu), "the fast clear eliminate of a two-layer 2D thin GCN target whose CMASK clears a tile of layer 1 did not expand it");
        std::printf("GCN single-sample fast clear tests passed: a cleared CMASK materializes the clear color under a draw (%zu clear, %zu drawn texels), an expanded CMASK keeps the texels, mixed codes are refused, an eliminate stores the clear color, a 4-sample 1-fragment target clears under code 0, keeps its texels under code 0xc and refuses code 0x5, a draw into slice 1 of a single-sample or 1-fragment array clears that slice through its own CMASK and keeps slice 0, a partial CMASK of a 2D thin target clears only its tiles in the addrlib tile order, codes 1 to 3 of a single-sample target are fast clears, code 0x5 and a partial CMASK smaller than addrlib's padded CMASK are refused, a larger target clears a tile that a smaller target over the same CMASK did not cover, a smaller target that materializes its own tiles keeps the clear of a tile outside it, an eliminate over a CMASK that a pending GPU fill cleared takes the CMASK from the fill without waiting for it and expands only its tiles' nibbles, and an eliminate of a two-layer 2D thin target clears each layer through its own CMASK and bank rotation\n", clearedRed, clearedGreen);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
