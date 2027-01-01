#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccKeyLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderInputState.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "Recompiler.hpp"
#include "Optimization/ResourceProgram.hpp"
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
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::ColorTargetLayout;
using AgcDriver::Graphics::ColorTileMode;
using AgcDriver::Graphics::DccKeys;
using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 256;
constexpr std::uint32_t Height = 128;
constexpr std::uint32_t ScissorWidth = 128;
constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t KeyBytes = AgcDriver::Graphics::DccKeyBlockKeys;
constexpr std::uint32_t Unorm4_4_4_4Info = 0x8000u | (19u << 2u);
constexpr std::uint32_t DccEnable = 0x10000000u;
constexpr std::uint32_t TiledAttrib3 = 0x4dc6c000u;
constexpr std::uint32_t Float32Export = 9;
constexpr std::uint16_t RegisterWord = 0x7c3a;

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};

constexpr std::array<std::array<float, 4>, 3> Triangle{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}
}};

alignas(256) std::array<std::array<std::uint32_t, 64>, 4> Programs{};
std::size_t programCount = 0;

std::span<const std::uint32_t> Float32Program(std::array<float, 4> rgba) {
    Require(programCount < Programs.size(), "too many test programs");
    auto& code = Programs[programCount++];
    std::size_t at = 0;
    for (std::uint32_t vgpr = 0; vgpr < 4u; ++vgpr) {
        code[at++] = 0x7e0002ffu | ((4u + vgpr) << 17u);
        code[at++] = std::bit_cast<std::uint32_t>(rgba[vgpr]);
    }
    code[at++] = 0xf800180fu;
    code[at++] = 0x07060504u;
    code[at++] = 0xbf810000u;
    return std::span<const std::uint32_t>(code.data(), at);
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
            Require(raw != MAP_FAILED, "cannot map the test block");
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
        Require(data != nullptr, "cannot allocate the test block");
        Require(!watched || AgcDriver::GuestMemory::Watched(Address(), bytes), "the test block is not write-watched");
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

AgcDriver::Registers TargetRegisters(const Block& block, const Block& keys, std::uint32_t swap) {
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(block.Address() >> 8u);
    cx[0x31b] = 0;
    cx[0x31c] = Unorm4_4_4_4Info | DccEnable | (swap << 11u);
    cx[0x31d] = 0;
    cx[0x323] = RegisterWord;
    cx[0x324] = 0;
    cx[0x325] = static_cast<std::uint32_t>(keys.Address() >> 8u);
    cx[0x3a8] = static_cast<std::uint32_t>(keys.Address() >> 40u);
    cx[0x3b0] = ((Width - 1u) << 14u) | (Height - 1u);
    cx[0x3b8] = TiledAttrib3;
    cx[0x390] = static_cast<std::uint32_t>(block.Address() >> 40u);
    return cx;
}

AgcDriver::Graphics::ColorTarget DecodeTarget(const Block& block, const Block& keys, std::uint32_t swap) {
    auto color = AgcDriver::Graphics::DecodeColorBuffer(TargetRegisters(block, keys, swap), 0);
    Require(color.format == VK_FORMAT_R16_UINT && color.elementBytes == 2 && color.packing == ShaderRecompiler::ColorExportPacking::Unorm4_4_4_4 && color.tileMode == ColorTileMode::RenderTarget && color.bytes == block.bytes, "the DCC 4_4_4_4 unorm target did not decode as a packed R16_UINT target");
    Require(color.samples == 1 && color.dccAddress == keys.Address() && color.dccAlphaOnMsb == (swap < 2u), "the DCC 4_4_4_4 unorm target with component swap " + std::to_string(swap) + " lost its keys or the side its alpha nibble is on");
    Require(AgcDriver::Graphics::ColorTargetDccClearFormat(color) == VK_FORMAT_R4G4B4A4_UNORM_PACK16 && AgcDriver::Graphics::SurfaceForTarget(color).dccAddress == keys.Address(), "the DCC 4_4_4_4 unorm target does not expand its clear codes over four nibbles, or its resident surface lost the keys");
    return color;
}

void Draw(AgcDriver::VulkanDevice& device, AgcDriver::Graphics::ColorTarget color, std::uint32_t exportFormat, std::span<const std::uint32_t> pixelCode, const std::function<void()>& beforeDraw = {}) {
    if (color.mergeBlend != 0u) color.partialWriteMask = AgcDriver::Graphics::PackedWriteMask(color.componentMapping, 0xfu);
    const bool merged = color.partialWriteMask != 0u;
    const auto target = device.Target();
    constexpr std::uint32_t waveSize = 64;
    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto address = reinterpret_cast<std::uintptr_t>(Triangle.data());
    const std::array<std::uint32_t, 4> vertexBuffer{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (16u << 16u), static_cast<std::uint32_t>(Triangle.size()), 0x01016facu};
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

    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, waveSize, waveSize, std::nullopt, std::nullopt};
    state.colors = {color};
    state.color = color;
    state.hasColorTarget = true;
    state.renderExtent = {Width, Height};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(Height), static_cast<float>(Width), -static_cast<float>(Height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {ScissorWidth, Height}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask = merged ? 0u : VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    state.blends = {blend};
    state.blend = blend;
    state.blendConstants = {};

    const auto codeAddress = reinterpret_cast<std::uintptr_t>(pixelCode.data());
    const AgcDriver::Registers context{{0x1b6, 0x8000}, {0x1b3, 0}, {0x1b4, 0}, {0x203, 0}, {0x1c5, exportFormat}};
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{codeAddress, std::as_bytes(pixelCode)}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, codeAddress, pixelCode, 0, {}},
        {waveSize, 0, {}, std::nullopt, AgcDriver::Graphics::DecodePixelStageInfo(context, {}), std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    const auto handle = ShaderRecompiler::PrepareShader(fragment);
    AgcDriver::DriverDetail::ShaderSnapshot snapshot{codeAddress, 0, 1, {pixelCode.begin(), pixelCode.end()}, {}};
    snapshot.prepared->entries.push_back({0, handle});
    fragment.shader.code = snapshot.code;
    fragment.context.pixel = AgcDriver::Graphics::DecodePixelStageInfo(context, AgcDriver::Graphics::ExportMappings(state));
    fragment.context.pixel->targetExportPacking = AgcDriver::Graphics::ExportPackings(state);
    fragment.context.pixel->targetMerges = AgcDriver::Graphics::ExportTargetMerges(state);
    Require(fragment.context.pixel->targetMerges.size() == (merged ? 1u : 0u) && (!merged || (fragment.context.pixel->targetMerges.front().mask == color.partialWriteMask && fragment.context.pixel->targetMerges.front().blendControl == color.mergeBlend && AgcDriver::Graphics::DecodeTextureResource(fragment.context.pixel->targetMerges.front().descriptor).dccAddress == color.dccAddress)), "the draw's target merge disagrees with its blend or lost the target's DCC keys");
    const ShaderRecompiler::SrtRuntime runtime{};
    const auto invocation = AgcDriver::DriverDetail::InvocationFor(snapshot, 0, fragment);
    const auto pixelResult = invocation.Materialize(*invocation.Capture(runtime));
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertexResult, 0},
        {ShaderStage::Fragment, pixelResult.get(), PixelPushOffset(vertexPush, target)}
    }};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Triangle.size()), 0, 1, 0, false};
    if (!beforeDraw) {
        device.Draw(state, draw, shaders);
        return;
    }
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    beforeDraw();
    device.Draw(state, draw, shaders);
}

std::vector<std::uint16_t> ReadBack(AgcDriver::VulkanDevice& device, const Block& block) {
    AgcDriver::Graphics::StorageTexture::FlushPending(block.Address(), block.bytes, nullptr, "test read-back");
    device.WaitIdle();
    std::vector<std::uint16_t> stored(block.bytes / 2u);
    AgcDriver::GuestMemory::Read(block.Address(), std::as_writable_bytes(std::span(stored)), 1);
    return stored;
}

void ExpectSurface(AgcDriver::VulkanDevice& device, const Block& block, const ColorTargetLayout& layout, const std::vector<std::uint16_t>& before, std::uint32_t word, const std::string& what) {
    const auto stored = ReadBack(device, block);
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto index = layout.Offset(x, y) / 2u;
            const bool inside = x < ScissorWidth;
            const std::uint32_t expected = inside ? word : before[index];
            if (stored[index] == expected) continue;
            char detail[160];
            std::snprintf(detail, sizeof(detail), ": pixel (%u, %u) %s the scissor holds 0x%04x, expected 0x%04x", x, y, inside ? "inside" : "outside", stored[index], expected);
            throw std::runtime_error(what + detail);
        }
    }
}

std::vector<std::uint16_t> Fill(Block& block, std::uint32_t seed) {
    std::vector<std::uint16_t> words(block.bytes / 2u);
    for (std::size_t index = 0; index < words.size(); ++index) words[index] = static_cast<std::uint16_t>(((index + seed) * 0x9e3779b9u) >> 11u);
    std::memcpy(block.data, words.data(), block.bytes);
    return words;
}

struct KeyCase {
    std::uint8_t key;
    DccKeys keys;
    const char* code;
};

constexpr std::array<KeyCase, 6> KeyCases{{
    {0xff, DccKeys::Uncompressed, "uncompressed"},
    {0x00, DccKeys::Clear0000, "0000"},
    {0x40, DccKeys::Clear0001, "0001"},
    {0x80, DccKeys::Clear1110, "1110"},
    {0xc0, DccKeys::Clear1111, "1111"},
    {0x20, DccKeys::ClearRegister, "register"},
}};

std::vector<std::uint16_t> FillUnderKeys(Block& block, Block& keys, const KeyCase& item, std::uint32_t swap, std::uint32_t seed) {
    auto before = Fill(block, seed);
    std::memset(keys.data, item.key, KeyBytes);
    const auto alphaWord = static_cast<std::uint16_t>(swap < 2u ? 0xf000u : 0x000fu);
    switch (item.keys) {
        case DccKeys::Clear0000: std::fill(before.begin(), before.end(), static_cast<std::uint16_t>(0x0000u)); break;
        case DccKeys::Clear0001: std::fill(before.begin(), before.end(), alphaWord); break;
        case DccKeys::Clear1110: std::fill(before.begin(), before.end(), static_cast<std::uint16_t>(~alphaWord)); break;
        case DccKeys::Clear1111: std::fill(before.begin(), before.end(), static_cast<std::uint16_t>(0xffffu)); break;
        case DccKeys::ClearRegister: std::fill(before.begin(), before.end(), RegisterWord); break;
        default: break;
    }
    return before;
}

constexpr std::array<KeyCase, 2> OneChannelDifferentCases{{
    {0x40, DccKeys::Clear0001, "0001"},
    {0x80, DccKeys::Clear1110, "1110"},
}};

std::uint16_t AlphaWord(std::uint32_t swap) {
    return static_cast<std::uint16_t>(swap < 2u ? 0xf000u : 0x000fu);
}

std::uint16_t ClearWord(DccKeys keys, std::uint32_t swap) {
    return keys == DccKeys::Clear0001 ? AlphaWord(swap) : static_cast<std::uint16_t>(~AlphaWord(swap));
}

void RequireUncompressedKeys(const Block& keys, const std::string& what) {
    std::array<std::uint8_t, KeyBytes> after{};
    AgcDriver::GuestMemory::Read(keys.Address(), std::as_writable_bytes(std::span(after)), 1);
    Require(std::all_of(after.begin(), after.end(), [](std::uint8_t key) { return key == 0xff; }), what + " left compressed DCC keys");
}

void DrawAndStore(AgcDriver::VulkanDevice& device, Block& block, Block& keys, const AgcDriver::Graphics::ColorTarget& color, std::span<const std::uint32_t> pixelCode, std::uint32_t seed) {
    Fill(block, seed);
    std::memset(keys.data, 0xff, KeyBytes);
    Draw(device, color, Float32Export, pixelCode);
    static_cast<void>(ReadBack(device, block));
}

void ClearTests(AgcDriver::VulkanDevice& device, Block& block, Block& keys, std::span<const std::pair<std::uint32_t, std::uint32_t>> swaps, std::span<const std::uint32_t> distinctChannels) {
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 2);
    Require(layout.Bytes() == block.bytes && AgcDriver::Graphics::DccKeyCount(AgcDriver::Graphics::TextureTileMode::kR64KBX, 2, Width, Height, block.bytes) == KeyBytes && keys.bytes >= KeyBytes, "the test surface or its keys disagree with the target's layout");
    std::uint32_t seed = 0;
    for (const auto& [swap, drawn] : swaps) {
        for (int round = 0; round < 2; ++round) {
            for (const auto& item : KeyCases) {
                const auto before = FillUnderKeys(block, keys, item, swap, ++seed);
                const auto color = DecodeTarget(block, keys, swap);
                Draw(device, color, Float32Export, distinctChannels);
                const std::string what = std::string("a draw into a 4_4_4_4 unorm target with component swap ") + std::to_string(swap) + " under " + item.code + " DCC keys (round " + std::to_string(round) + ")";
                ExpectSurface(device, block, layout, before, drawn, what);
                RequireUncompressedKeys(keys, what);
            }
        }
    }
}

void MetadataPassTests(AgcDriver::VulkanDevice& device, Block& block, Block& keys, std::span<const std::pair<std::uint32_t, std::uint32_t>> swaps, std::span<const std::uint32_t> distinctChannels) {
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 2);
    std::uint32_t seed = 1000;
    for (const auto& [swap, drawn] : swaps) {
        for (const auto mode : {AgcDriver::Graphics::ColorMetadataPass::Mode::EliminateFastClear, AgcDriver::Graphics::ColorMetadataPass::Mode::DccDecompress}) {
            for (const auto& item : OneChannelDifferentCases) {
                const auto color = DecodeTarget(block, keys, swap);
                DrawAndStore(device, block, keys, color, distinctChannels, ++seed);
                std::memset(keys.data, item.key, KeyBytes);
                AgcDriver::Graphics::ColorMetadataPass pass{};
                pass.mode = mode;
                pass.targets = {color};
                device.ColorMetadataPass(pass);
                const auto word = ClearWord(item.keys, swap);
                const std::vector<std::uint16_t> cleared(block.bytes / 2u, word);
                const std::string what = std::string(mode == AgcDriver::Graphics::ColorMetadataPass::Mode::EliminateFastClear ? "a fast-clear eliminate" : "a DCC decompress") + " of a drawn 4_4_4_4 unorm target with component swap " + std::to_string(swap) + " under " + item.code + " DCC keys";
                ExpectSurface(device, block, layout, cleared, word, what);
                RequireUncompressedKeys(keys, what);
                Draw(device, color, Float32Export, distinctChannels);
                ExpectSurface(device, block, layout, cleared, drawn, what + ", then a draw");
            }
        }
    }
}

struct FillCases {
    std::size_t tried = 0;
    std::size_t recorded = 0;
};

FillCases PendingKeyFillTests(AgcDriver::VulkanDevice& device, Block& block, Block& keys, std::span<const std::pair<std::uint32_t, std::uint32_t>> swaps, std::span<const std::uint32_t> distinctChannels, std::uint32_t seed) {
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 2);
    FillCases cases;
    for (const auto& [swap, drawn] : swaps) {
        for (const auto& item : OneChannelDifferentCases) {
            const auto color = DecodeTarget(block, keys, swap);
            DrawAndStore(device, block, keys, color, distinctChannels, ++seed);
            const std::string what = std::string("a second draw into a 4_4_4_4 unorm target with component swap ") + std::to_string(swap) + " after a pending GPU fill of its DCC keys with " + item.code;
            const std::uint32_t word = item.key * 0x01010101u;
            const std::array<std::uint32_t, 4> pattern{word, word, word, word};
            bool recorded = true;
            Draw(device, color, Float32Export, distinctChannels, [&] {
                recorded = device.FillBuffer(keys.Address(), KeyBytes, pattern);
                Require(!recorded || AgcDriver::Graphics::DccKeyWritersPending(keys.Address(), KeyBytes), what + ": the recorded fill is not a pending key writer");
            });
            ++cases.tried;
            if (!recorded) continue;
            ++cases.recorded;
            ExpectSurface(device, block, layout, std::vector<std::uint16_t>(block.bytes / 2u, ClearWord(item.keys, swap)), drawn, what);
            RequireUncompressedKeys(keys, what);
        }
    }
    return cases;
}

std::uint16_t BlendedWord(std::uint16_t stored, std::uint8_t mapping, const std::array<float, 4>& rgba, bool additive) {
    const float alpha = std::clamp(rgba[3], 0.0f, 1.0f);
    std::uint32_t word = 0;
    for (std::uint32_t field = 0; field < 4u; ++field) {
        const auto component = (mapping >> (2u * field)) & 3u;
        const float source = std::clamp(rgba[component], 0.0f, 1.0f);
        const float destination = static_cast<float>((stored >> (4u * field)) & 0xfu) / 15.0f;
        const float blended = component == 3u || additive ? source + destination : source * alpha + destination * (1.0f - alpha);
        word |= static_cast<std::uint32_t>(std::nearbyint(std::clamp(blended, 0.0f, 1.0f) * 15.0f)) << (4u * field);
    }
    return static_cast<std::uint16_t>(word);
}

void ExpectBlended(AgcDriver::VulkanDevice& device, const Block& block, const ColorTargetLayout& layout, const std::vector<std::uint16_t>& before, std::uint8_t mapping, const std::array<float, 4>& rgba, bool additive, const std::string& what) {
    const auto stored = ReadBack(device, block);
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto index = layout.Offset(x, y) / 2u;
            const bool inside = x < ScissorWidth;
            const std::uint32_t expected = inside ? BlendedWord(before[index], mapping, rgba, additive) : before[index];
            if (stored[index] == expected) continue;
            char detail[192];
            std::snprintf(detail, sizeof(detail), ": pixel (%u, %u) %s the scissor holds 0x%04x, expected 0x%04x (stored before 0x%04x)", x, y, inside ? "inside" : "outside", stored[index], expected, before[index]);
            throw std::runtime_error(what + detail);
        }
    }
}

AgcDriver::Graphics::ColorTarget BlendedTarget(const Block& block, const Block& keys, std::uint32_t swap, bool additive) {
    namespace Packing = ShaderRecompiler::Packed4444Blend;
    const auto over = Packing::EncodeEquation(VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD);
    const auto add = Packing::EncodeEquation(VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD);
    auto color = DecodeTarget(block, keys, swap);
    color.mergeBlend = Packing::Encode(color.componentMapping, additive ? add : over, add);
    return color;
}

std::uint32_t BlendTests(AgcDriver::VulkanDevice& device, Block& block, Block& keys, std::span<const std::uint32_t> swaps, const std::array<float, 4>& rgba, std::span<const std::uint32_t> pixelCode) {
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 2);
    std::uint32_t seed = 0x100;
    std::uint32_t draws = 0;
    for (const auto swap : swaps) {
        const bool additive = (swap & 1u) != 0u;
        for (const auto& item : KeyCases) {
            const auto before = FillUnderKeys(block, keys, item, swap, ++seed);
            const auto color = BlendedTarget(block, keys, swap, additive);
            Draw(device, color, Float32Export, pixelCode);
            const std::string what = std::string("a ") + (additive ? "ONE/ONE" : "SRC_ALPHA/ONE_MINUS_SRC_ALPHA") + " blend into a 4_4_4_4 unorm target with component swap " + std::to_string(swap) + " under " + item.code + " DCC keys";
            ExpectBlended(device, block, layout, before, color.componentMapping, rgba, additive, what);
            RequireUncompressedKeys(keys, what);
            ++draws;
        }
    }
    return draws;
}

void NonResidentBlendRefusal(AgcDriver::VulkanDevice& device, Block& block, Block& keys, std::span<const std::uint32_t> pixelCode) {
    static_cast<void>(FillUnderKeys(block, keys, KeyCases.front(), 0u, 0x200u));
    try {
        Draw(device, BlendedTarget(block, keys, 0u, false), Float32Export, pixelCode);
    } catch (const std::exception& error) {
        Require(std::string(error.what()).find("merged into its resident image") != std::string::npos, std::string("a blend into a non-resident DCC 4_4_4_4 unorm target was refused for another reason: ") + error.what());
        return;
    }
    throw std::runtime_error("a blend into a non-resident DCC 4_4_4_4 unorm target, which merges only into a resident image, was drawn");
}

std::uint32_t PartialWriteTests(AgcDriver::VulkanDevice& device, Block& block, Block& keys, std::span<const std::pair<std::uint32_t, std::uint32_t>> swaps, std::span<const std::uint32_t> distinctChannels) {
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 2);
    std::uint32_t seed = 0x300;
    std::uint32_t draws = 0;
    for (const auto& [swap, drawn] : swaps) {
        for (const auto& item : KeyCases) {
            const auto before = FillUnderKeys(block, keys, item, swap, ++seed);
            auto color = DecodeTarget(block, keys, swap);
            color.partialWriteMask = AgcDriver::Graphics::PackedWriteMask(color.componentMapping, 0x5u);
            const std::uint32_t mask = swap < 2u ? 0x0f0fu : 0xf0f0u;
            Require(color.partialWriteMask == mask, "red and blue of a 4_4_4_4 unorm target with component swap " + std::to_string(swap) + " did not map to the nibbles of mask " + (swap < 2u ? "0x0f0f" : "0xf0f0"));
            Draw(device, color, Float32Export, distinctChannels);
            const std::string what = std::string("a partial write of red and blue into a 4_4_4_4 unorm target with component swap ") + std::to_string(swap) + " under " + item.code + " DCC keys";
            const auto stored = ReadBack(device, block);
            for (std::uint32_t y = 0; y < Height; ++y) {
                for (std::uint32_t x = 0; x < Width; ++x) {
                    const auto index = layout.Offset(x, y) / 2u;
                    const bool inside = x < ScissorWidth;
                    const std::uint32_t expected = inside ? (before[index] & ~mask) | (drawn & mask) : before[index];
                    if (stored[index] == expected) continue;
                    char detail[192];
                    std::snprintf(detail, sizeof(detail), ": pixel (%u, %u) %s the scissor holds 0x%04x, expected 0x%04x (stored before 0x%04x)", x, y, inside ? "inside" : "outside", stored[index], expected, before[index]);
                    throw std::runtime_error(what + detail);
                }
            }
            RequireUncompressedKeys(keys, what);
            ++draws;
        }
    }
    return draws;
}

void RefusalTests(const Block& block, const Block& keys) {
    auto cx = TargetRegisters(block, keys, 2u);
    cx[0x31d] = (1u << 12u) | (1u << 15u);
    try {
        static_cast<void>(AgcDriver::Graphics::DecodeColorBuffer(cx, 0));
    } catch (const std::exception& error) {
        Require(std::string(error.what()).find("DCC-compressed multisampled 4_4_4_4 unorm color targets") != std::string::npos, std::string("a multisampled DCC 4_4_4_4 unorm target was refused for another reason: ") + error.what());
        return;
    }
    throw std::runtime_error("a multisampled DCC 4_4_4_4 unorm target, whose clears are not modeled, was accepted");
}

}

int main(int argc, char** argv) {
    try {
        const bool pendingKeyFill = argc == 2 && std::string_view(argv[1]) == "--pending-key-fill";
        Require(argc == 1 || pendingKeyFill, "unknown argument; the only one is --pending-key-fill");
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto surfaceBytes = ColorTargetLayout(Width, Height, ColorTileMode::RenderTarget, 2).Bytes();
        Block alphaHigh(surfaceBytes);
        Block alphaHighKeys(BlockBytes);
        Block alphaLow(surfaceBytes);
        Block alphaLowKeys(BlockBytes);
        const auto distinctChannels = Float32Program({1.0f / 15.0f, 2.0f / 15.0f, 7.0f / 15.0f, 14.0f / 15.0f});
        constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 2> alphaHighSwaps{{{0u, 0xe721u}, {1u, 0xe127u}}};
        constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 2> alphaLowSwaps{{{2u, 0x127eu}, {3u, 0x721eu}}};
        if (pendingKeyFill) {
            const auto high = PendingKeyFillTests(*device, alphaHigh, alphaHighKeys, alphaHighSwaps, distinctChannels, 2000);
            const auto low = PendingKeyFillTests(*device, alphaLow, alphaLowKeys, alphaLowSwaps, distinctChannels, 3000);
            std::cout << "pending key fill cases checked: alpha-high swaps " << high.recorded << " of " << high.tried << ", alpha-low swaps " << low.recorded << " of " << low.tried << '\n';
            if (high.recorded + low.recorded == 0) {
                std::puts("skipped, the device records no GPU fill of the DCC keys (VulkanDevice::FillBuffer returned false for every case)");
                return VulkanTestSkipped;
            }
            Require(high.recorded == high.tried && low.recorded == low.tried, "the device recorded the GPU fill of the keys for some cases only");
            std::puts("DCC 4_4_4_4 unorm pending key fill tests passed");
            return 0;
        }
        RefusalTests(alphaHigh, alphaHighKeys);
        ClearTests(*device, alphaHigh, alphaHighKeys, alphaHighSwaps, distinctChannels);
        ClearTests(*device, alphaLow, alphaLowKeys, alphaLowSwaps, distinctChannels);
        MetadataPassTests(*device, alphaHigh, alphaHighKeys, alphaHighSwaps, distinctChannels);
        MetadataPassTests(*device, alphaLow, alphaLowKeys, alphaLowSwaps, distinctChannels);
        constexpr std::array<float, 4> blendedChannels{1.25f, 0.2f, 7.0f / 15.0f, 0.6f};
        const auto blendedProgram = Float32Program(blendedChannels);
        for (const auto& [capability, feature] : {std::pair{spv::CapabilityFragmentShaderPixelInterlockEXT, "fragmentShaderPixelInterlock"}, std::pair{spv::CapabilityStorageImageReadWithoutFormat, "shaderStorageImageReadWithoutFormat"}}) {
            if (TargetHasCapability(device->Target(), capability)) continue;
            std::printf("DCC 4_4_4_4 unorm color target tests passed; the blends and partial writes, which merge through pixel interlock, were skipped: the device lacks %s (the pending key fill cases are the --pending-key-fill entry)\n", feature);
            return 0;
        }
        if (std::getenv("APS5_NO_RESIDENT_TARGETS") != nullptr) {
            NonResidentBlendRefusal(*device, alphaHigh, alphaHighKeys, blendedProgram);
            std::puts("DCC 4_4_4_4 unorm color target tests passed; a blend into a non-resident target was refused (the pending key fill cases are the --pending-key-fill entry)");
            return 0;
        }
        constexpr std::array<std::uint32_t, 2> alphaHighBlendSwaps{0u, 1u};
        constexpr std::array<std::uint32_t, 2> alphaLowBlendSwaps{2u, 3u};
        const auto blended = BlendTests(*device, alphaHigh, alphaHighKeys, alphaHighBlendSwaps, blendedChannels, blendedProgram) + BlendTests(*device, alphaLow, alphaLowKeys, alphaLowBlendSwaps, blendedChannels, blendedProgram);
        const auto partial = PartialWriteTests(*device, alphaHigh, alphaHighKeys, alphaHighSwaps, distinctChannels) + PartialWriteTests(*device, alphaLow, alphaLowKeys, alphaLowSwaps, distinctChannels);
        std::printf("DCC 4_4_4_4 unorm color target tests passed, with %u blended draws and %u partial writes through the pixel-interlock merge (the pending key fill cases are the --pending-key-fill entry)\n", blended, partial);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
