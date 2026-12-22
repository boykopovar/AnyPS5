#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderInputState.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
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
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <mutex>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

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
constexpr std::size_t KeyBytes = BlockBytes / 256;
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

alignas(256) std::array<std::array<std::uint32_t, 64>, 6> Programs{};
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

std::span<const std::uint32_t> StoringFloat32Program(std::array<float, 4> rgba) {
    Require(programCount < Programs.size(), "too many test programs");
    auto& code = Programs[programCount++];
    std::size_t at = 0;
    code[at++] = 0x7e000200u;
    code[at++] = 0x7e020201u;
    code[at++] = 0x7e0402ffu;
    code[at++] = 0x0f0f0f0fu;
    code[at++] = 0xdc708000u;
    code[at++] = 0x007d0200u;
    for (std::uint32_t vgpr = 0; vgpr < 4u; ++vgpr) {
        code[at++] = 0x7e0002ffu | ((4u + vgpr) << 17u);
        code[at++] = std::bit_cast<std::uint32_t>(rgba[vgpr]);
    }
    code[at++] = 0xf800180fu;
    code[at++] = 0x07060504u;
    code[at++] = 0xbf810000u;
    return std::span<const std::uint32_t>(code.data(), at);
}

std::span<const std::uint32_t> ImageStoringFloat32Program(std::array<float, 4> rgba) {
    Require(programCount < Programs.size(), "too many test programs");
    auto& code = Programs[programCount++];
    std::size_t at = 0;
    code[at++] = 0x7e100280u;
    code[at++] = 0x7e120280u;
    for (std::uint32_t vgpr = 0; vgpr < 4u; ++vgpr) {
        code[at++] = 0x7e0002ffu | ((4u + vgpr) << 17u);
        code[at++] = std::bit_cast<std::uint32_t>(rgba[vgpr]);
    }
    code[at++] = 0xf0201f08u;
    code[at++] = 0x00000408u;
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

struct ReadOnlyKeys {
    explicit ReadOnlyKeys(std::uint8_t key) {
#ifdef _WIN32
        data = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(data != nullptr, "cannot map the read-only key block");
        std::memset(data, key, BlockBytes);
        DWORD previous = 0;
        Require(VirtualProtect(data, BlockBytes, PAGE_READONLY, &previous) != 0, "cannot make the key block read-only");
#else
        void* raw = mmap(nullptr, BlockBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(raw != MAP_FAILED, "cannot map the read-only key block");
        data = static_cast<std::uint8_t*>(raw);
        std::memset(data, key, BlockBytes);
        Require(mprotect(data, BlockBytes, PROT_READ) == 0, "cannot make the key block read-only");
#endif
        {
            GuestAllocations::Mutation mutation;
            mutation.Add(data, BlockBytes, true, false, true);
        }
        GuestAllocations::GuestAllocationsInvalidate_nid_postfix(Address(), BlockBytes);
        Require(AgcDriver::GuestMemory::Accessible(data, BlockBytes) && !AgcDriver::GuestMemory::Accessible(data, BlockBytes, true), "the key block is not readable and read-only");
    }
    ~ReadOnlyKeys() {
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(data);
        }
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, BlockBytes);
#endif
        GuestAllocations::GuestAllocationsInvalidate_nid_postfix(Address(), BlockBytes);
    }
    ReadOnlyKeys(const ReadOnlyKeys&) = delete;
    ReadOnlyKeys& operator=(const ReadOnlyKeys&) = delete;
    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(data); }
    std::uint8_t* data = nullptr;
};

AgcDriver::Registers TargetRegisters(const Block& block, const auto& keys, std::uint32_t swap) {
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

AgcDriver::Graphics::ColorTarget DecodeTarget(const Block& block, const auto& keys, std::uint32_t swap) {
    auto color = AgcDriver::Graphics::DecodeColorBuffer(TargetRegisters(block, keys, swap), 0);
    Require(color.format == VK_FORMAT_R16_UINT && color.elementBytes == 2 && color.packing == ShaderRecompiler::ColorExportPacking::Unorm4_4_4_4 && color.tileMode == ColorTileMode::RenderTarget && color.bytes == block.bytes, "the DCC 4_4_4_4 unorm target did not decode as a packed R16_UINT target");
    Require(color.samples == 1 && color.dccAddress == keys.Address() && color.dccAlphaOnMsb == (swap < 2u), "the DCC 4_4_4_4 unorm target with component swap " + std::to_string(swap) + " lost its keys or the side its alpha nibble is on");
    Require(AgcDriver::Graphics::ColorTargetDccClearFormat(color) == VK_FORMAT_R4G4B4A4_UNORM_PACK16 && AgcDriver::Graphics::SurfaceForTarget(color).dccAddress == keys.Address(), "the DCC 4_4_4_4 unorm target does not expand its clear codes over four nibbles, or its resident surface lost the keys");
    return color;
}

void Draw(AgcDriver::VulkanDevice& device, const AgcDriver::Graphics::ColorTarget& color, std::uint32_t exportFormat, std::span<const std::uint32_t> pixelCode, const std::function<void()>& beforeDraw = {}, const std::vector<std::uint32_t>& pixelUserData = {}) {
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
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    if (color.blendProxy) {
        blend.blendEnable = VK_TRUE;
        blend.srcColorBlendFactor = blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blend.srcAlphaBlendFactor = blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend.colorBlendOp = blend.alphaBlendOp = VK_BLEND_OP_MAX;
    }
    state.blends = {blend};
    state.blend = blend;
    state.blendConstants = {};

    const auto codeAddress = reinterpret_cast<std::uintptr_t>(pixelCode.data());
    const AgcDriver::Registers context{{0x1b6, 0x8000}, {0x1b3, 0}, {0x1b4, 0}, {0x203, 0}, {0x1c5, exportFormat}};
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{codeAddress, std::as_bytes(pixelCode)}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, codeAddress, pixelCode, 0, {}},
        {waveSize, 0, pixelUserData, std::nullopt, AgcDriver::Graphics::DecodePixelStageInfo(context, {}), std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    const auto handle = ShaderRecompiler::PrepareShader(fragment);
    AgcDriver::DriverDetail::ShaderSnapshot snapshot{codeAddress, 0, 1, {pixelCode.begin(), pixelCode.end()}, {}};
    snapshot.prepared->entries.push_back({0, handle});
    fragment.shader.code = snapshot.code;
    fragment.context.pixel = AgcDriver::Graphics::DecodePixelStageInfo(context, AgcDriver::Graphics::ExportMappings(state));
    fragment.context.pixel->targetExportPacking = AgcDriver::Graphics::ExportPackings(state);
    ShaderRecompiler::SrtRuntime runtime{};
    runtime.userData = pixelUserData;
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
    Require(layout.Bytes() == block.bytes && block.bytes / 256u == KeyBytes && keys.bytes >= KeyBytes, "the test surface or its keys disagree with the target's layout");
    constexpr std::array<KeyCase, 6> cases{{
        {0xff, DccKeys::Uncompressed, "uncompressed"},
        {0x00, DccKeys::Clear0000, "0000"},
        {0x40, DccKeys::Clear0001, "0001"},
        {0x80, DccKeys::Clear1110, "1110"},
        {0xc0, DccKeys::Clear1111, "1111"},
        {0x20, DccKeys::ClearRegister, "register"},
    }};
    std::uint32_t seed = 0;
    for (const auto& [swap, drawn] : swaps) {
        const auto alphaWord = static_cast<std::uint16_t>(swap < 2u ? 0xf000u : 0x000fu);
        for (int round = 0; round < 2; ++round) {
            for (const auto& item : cases) {
                auto before = Fill(block, ++seed);
                std::memset(keys.data, item.key, KeyBytes);
                switch (item.keys) {
                    case DccKeys::Clear0000: std::fill(before.begin(), before.end(), static_cast<std::uint16_t>(0x0000u)); break;
                    case DccKeys::Clear0001: std::fill(before.begin(), before.end(), alphaWord); break;
                    case DccKeys::Clear1110: std::fill(before.begin(), before.end(), static_cast<std::uint16_t>(~alphaWord)); break;
                    case DccKeys::Clear1111: std::fill(before.begin(), before.end(), static_cast<std::uint16_t>(0xffffu)); break;
                    case DccKeys::ClearRegister: std::fill(before.begin(), before.end(), RegisterWord); break;
                    default: break;
                }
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

void BlendTests(AgcDriver::VulkanDevice& device, Block& block, Block& keys, std::span<const std::pair<std::uint32_t, std::uint32_t>> swaps, std::span<const std::uint32_t> distinctChannels) {
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 2);
    for (const auto& [swap, drawn] : swaps) {
        auto color = DecodeTarget(block, keys, swap);
        color.blendProxy = true;
        std::memset(block.data, 0x5a, block.bytes);
        std::memset(keys.data, 0x40, KeyBytes);
        const auto clear = ClearWord(DccKeys::Clear0001, swap);
        const std::string what = "a MAX blend over DCC clear keys with component swap " + std::to_string(swap);
        if (swap == swaps.front().first) {
            const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
            std::shared_ptr<AgcDriver::Graphics::StorageTexture> resident;
            {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                resident = AgcDriver::Graphics::CachedStorageSurface(context, AgcDriver::Graphics::SurfaceForTarget(color));
            }
            const auto imageBytes = resident->BudgetBytes();
            const auto cachedBytes = AgcDriver::Graphics::TextureCacheUsage().storageBytes;
            Draw(device, color, Float32Export, distinctChannels);
            Require(resident->BudgetBytes() > imageBytes && AgcDriver::Graphics::TextureCacheUsage().storageBytes - cachedBytes == resident->BudgetBytes() - imageBytes, "the storage cache did not charge the blend proxy allocation");
        } else {
            Draw(device, color, Float32Export, distinctChannels);
        }
        ExpectSurface(device, block, layout, std::vector<std::uint16_t>(block.bytes / 2u, clear), drawn | clear, what);
        RequireUncompressedKeys(keys, what);
    }
}

void BlendStoreRefusalTests(AgcDriver::VulkanDevice& device, Block& block, Block& keys, std::uint32_t swap) {
    auto color = DecodeTarget(block, keys, swap);
    color.blendProxy = true;
    std::memset(block.data, 0x5a, block.bytes);
    std::memset(keys.data, 0x40, KeyBytes);
    const auto storing = StoringFloat32Program({1.0f / 15.0f, 2.0f / 15.0f, 7.0f / 15.0f, 14.0f / 15.0f});
    const std::vector<std::uint32_t> userData{static_cast<std::uint32_t>(block.Address()), static_cast<std::uint32_t>(block.Address() >> 32u)};
    try {
        Draw(device, color, Float32Export, storing, {}, userData);
    } catch (const std::exception& error) {
        Require(std::string(error.what()).find("through its proxy while the draw's shaders store into the same surface") != std::string::npos, std::string("a blend through the proxy with an address store into the target was refused for another reason: ") + error.what());
        return;
    }
    throw std::runtime_error("a blend through the 4_4_4_4 proxy was accepted while the draw's shader stores through a guest address into the target");
}

void BlendImageStoreRefusalTests(AgcDriver::VulkanDevice& device, Block& block, Block& keys, std::uint32_t swap) {
    auto color = DecodeTarget(block, keys, swap);
    color.blendProxy = true;
    std::memset(block.data, 0x5a, block.bytes);
    std::memset(keys.data, 0x40, KeyBytes);
    constexpr std::uint32_t imageWidth = 64;
    constexpr std::uint32_t imageHeight = 8;
    constexpr std::uint32_t float32Format = 22;
    constexpr std::uint32_t type2D = 9;
    const auto address = block.Address();
    const std::vector<std::uint32_t> userData{
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (float32Format << 20u) | (((imageWidth - 1u) & 3u) << 30u),
        ((imageWidth - 1u) >> 2u) | ((imageHeight - 1u) << 14u),
        0xfacu | (type2D << 28u),
        0u, 0u, 0u, 0u,
    };
    const auto storing = ImageStoringFloat32Program({1.0f / 15.0f, 2.0f / 15.0f, 7.0f / 15.0f, 14.0f / 15.0f});
    try {
        Draw(device, color, Float32Export, storing, {}, userData);
    } catch (const std::exception& error) {
        Require(std::string(error.what()).find("through its proxy while the draw's shaders store into the same surface") != std::string::npos, std::string("a blend through the proxy with a storage image of another extent over the target was refused for another reason: ") + error.what());
        return;
    }
    throw std::runtime_error("a blend through the 4_4_4_4 proxy was accepted while the draw's shader stores through a storage image of another extent over the target's memory");
}

bool PendingKeyFillTests(AgcDriver::VulkanDevice& device, Block& block, Block& keys, std::span<const std::pair<std::uint32_t, std::uint32_t>> swaps, std::span<const std::uint32_t> distinctChannels) {
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 2);
    std::uint32_t seed = 2000;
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
            if (!recorded) return false;
            ExpectSurface(device, block, layout, std::vector<std::uint16_t>(block.bytes / 2u, ClearWord(item.keys, swap)), drawn, what);
            RequireUncompressedKeys(keys, what);
        }
    }
    return true;
}

void ExpectUnwritableKeysRefused(const std::function<void()>& run, const Block& block, const std::vector<std::uint16_t>& before, const ReadOnlyKeys& keys, std::uint8_t key, const std::string& what) {
    try {
        run();
    } catch (const std::exception& error) {
        Require(std::string(error.what()).find("so a fast clear cannot be materialized into the surface texels") != std::string::npos, what + " was refused for another reason: " + error.what());
        Require(std::memcmp(block.data, before.data(), block.bytes) == 0, what + " changed the surface's texels before it was refused");
        Require(std::all_of(keys.data, keys.data + BlockBytes, [&](std::uint8_t stored) { return stored == key; }), what + " changed the read-only DCC keys");
        return;
    }
    throw std::runtime_error(what + " was accepted although its DCC key range is not writable");
}

void UnwritableKeyTests(AgcDriver::VulkanDevice& device, Block& block, const ReadOnlyKeys& keys, const KeyCase& item, std::span<const std::uint32_t> distinctChannels, bool resident) {
    std::uint32_t seed = 3000u + item.key;
    for (const std::uint32_t swap : {0u, 1u}) {
        const auto color = DecodeTarget(block, keys, swap);
        const std::string target = std::string(" a 4_4_4_4 unorm target with component swap ") + std::to_string(swap) + " under read-only " + item.code + " DCC keys";
        if (resident) {
            for (const bool proxy : {false, true}) {
                auto drawn = color;
                drawn.blendProxy = proxy;
                const auto before = Fill(block, ++seed);
                ExpectUnwritableKeysRefused([&] { Draw(device, drawn, Float32Export, distinctChannels); }, block, before, keys, item.key, std::string(proxy ? "a MAX blend through the proxy into" : "a draw into") + target);
            }
        }
        for (const auto mode : {AgcDriver::Graphics::ColorMetadataPass::Mode::EliminateFastClear, AgcDriver::Graphics::ColorMetadataPass::Mode::DccDecompress}) {
            const auto before = Fill(block, ++seed);
            AgcDriver::Graphics::ColorMetadataPass pass{};
            pass.mode = mode;
            pass.targets = {color};
            ExpectUnwritableKeysRefused([&] { device.ColorMetadataPass(pass); }, block, before, keys, item.key, std::string(mode == AgcDriver::Graphics::ColorMetadataPass::Mode::EliminateFastClear ? "a fast-clear eliminate of" : "a DCC decompress of") + target);
        }
    }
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

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto surfaceBytes = ColorTargetLayout(Width, Height, ColorTileMode::RenderTarget, 2).Bytes();
        const ReadOnlyKeys unwritableKeys[]{ReadOnlyKeys(OneChannelDifferentCases[0].key), ReadOnlyKeys(OneChannelDifferentCases[1].key)};
        Block unwritable[]{Block(surfaceBytes), Block(surfaceBytes)};
        Block alphaHigh(surfaceBytes);
        Block alphaHighKeys(BlockBytes);
        Block alphaLow(surfaceBytes);
        Block alphaLowKeys(BlockBytes);
        RefusalTests(alphaHigh, alphaHighKeys);
        const auto distinctChannels = Float32Program({1.0f / 15.0f, 2.0f / 15.0f, 7.0f / 15.0f, 14.0f / 15.0f});
        constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 2> alphaHighSwaps{{{0u, 0xe721u}, {1u, 0xe127u}}};
        constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 2> alphaLowSwaps{{{2u, 0x127eu}, {3u, 0x721eu}}};
        ClearTests(*device, alphaHigh, alphaHighKeys, alphaHighSwaps, distinctChannels);
        ClearTests(*device, alphaLow, alphaLowKeys, alphaLowSwaps, distinctChannels);
        if (std::getenv("APS5_NO_RESIDENT_TARGETS") == nullptr) {
            BlendTests(*device, alphaHigh, alphaHighKeys, alphaHighSwaps, distinctChannels);
            BlendTests(*device, alphaLow, alphaLowKeys, alphaLowSwaps, distinctChannels);
            BlendStoreRefusalTests(*device, alphaHigh, alphaHighKeys, alphaHighSwaps.front().first);
            BlendImageStoreRefusalTests(*device, alphaHigh, alphaHighKeys, alphaHighSwaps.front().first);
        }
        MetadataPassTests(*device, alphaHigh, alphaHighKeys, alphaHighSwaps, distinctChannels);
        MetadataPassTests(*device, alphaLow, alphaLowKeys, alphaLowSwaps, distinctChannels);
        const bool filled = PendingKeyFillTests(*device, alphaHigh, alphaHighKeys, alphaHighSwaps, distinctChannels) && PendingKeyFillTests(*device, alphaLow, alphaLowKeys, alphaLowSwaps, distinctChannels);
        for (std::size_t index = 0; index < OneChannelDifferentCases.size(); ++index) UnwritableKeyTests(*device, unwritable[index], unwritableKeys[index], OneChannelDifferentCases[index], distinctChannels, std::getenv("APS5_NO_RESIDENT_TARGETS") == nullptr);
        std::puts(filled ? "DCC 4_4_4_4 unorm color target tests passed" : "DCC 4_4_4_4 unorm color target tests passed; the pending key fill cases did not run: the device records no GPU fill of the keys");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
