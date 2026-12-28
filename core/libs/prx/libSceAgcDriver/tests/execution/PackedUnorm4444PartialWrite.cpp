#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Pipeline.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderInputState.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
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
#include <initializer_list>
#include <iostream>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::ColorTargetLayout;
using AgcDriver::Graphics::ColorTileMode;
using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 256;
constexpr std::uint32_t Height = 128;
constexpr std::uint32_t ScissorWidth = 128;
constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t Unorm4_4_4_4Info = 0x8000u | (19u << 2u);
constexpr std::uint32_t RoundModeBit = 0x40000u;
constexpr std::uint32_t TiledAttrib3 = 0x4dc6c000u;
constexpr std::uint32_t Float32Export = 9;
constexpr std::uint32_t Float16Export = 4;
constexpr std::uint32_t PositionInputs = 0x300u;
constexpr std::uint32_t DepthInput = 0x400u;
constexpr std::uint32_t LateKill = 0x40u;
constexpr std::array<std::uint32_t, 5> CheckerboardKill{0x7e040f00u, 0x7e060f01u, 0x3a040702u, 0x36040481u, 0x7da40480u};
constexpr std::array<std::uint32_t, 3> StripeKill{0x7e040f00u, 0x36040482u, 0x7da40480u};
constexpr std::uint64_t SampleReady = 1ull << 63u;
constexpr std::size_t SampleDumpStride = 256;

enum class Kill { None, BeforeExport, AfterExport, Stripes, MaskExport };

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};

constexpr std::array<std::array<float, 4>, 3> Triangle{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}
}};

alignas(256) std::array<std::array<std::uint32_t, 64>, 96> Programs{};
std::size_t programCount = 0;

std::uint32_t Unorm(float value) {
    if (!(value > 0.0f)) return 0;
    if (value >= 1.0f) return 15;
    return static_cast<std::uint32_t>(std::nearbyint(static_cast<double>(value) * 15.0));
}

std::uint32_t Packed(std::array<float, 4> rgba) {
    return Unorm(rgba[3]) | (Unorm(rgba[2]) << 4u) | (Unorm(rgba[1]) << 8u) | (Unorm(rgba[0]) << 12u);
}

std::uint32_t Half(float value) {
    Require(value == 0.0f || (value >= 0.0625f && value <= 1.0f), "the test's half values are normal and at most 1");
    if (value == 0.0f) return 0;
    const auto bits = std::bit_cast<std::uint32_t>(value);
    Require((bits & 0x1fffu) == 0, "the test's half values are exact");
    return ((((bits >> 23u) & 0xffu) - 112u) << 10u) | ((bits >> 13u) & 0x3ffu);
}

std::span<const std::uint32_t> Program(const std::array<std::uint32_t, 4>& vgprs, bool compressed, Kill kill = Kill::None) {
    Require(programCount < Programs.size(), "too many test programs");
    auto& code = Programs[programCount++];
    std::size_t at = 0;
    if (kill == Kill::BeforeExport || kill == Kill::MaskExport) {
        for (const auto word : CheckerboardKill) code[at++] = word;
    }
    if (kill == Kill::Stripes) {
        for (const auto word : StripeKill) code[at++] = word;
    }
    for (std::uint32_t vgpr = 0; vgpr < (compressed ? 2u : 4u); ++vgpr) {
        code[at++] = 0x7e0002ffu | ((4u + vgpr) << 17u);
        code[at++] = vgprs[vgpr];
    }
    if (kill == Kill::AfterExport) {
        code[at++] = compressed ? 0xf800040fu : 0xf800000fu;
        code[at++] = compressed ? 0x00000504u : 0x07060504u;
        for (const auto word : CheckerboardKill) code[at++] = word;
        code[at++] = 0xf8001890u;
        code[at++] = 0u;
    } else {
        if (kill == Kill::MaskExport) {
            code[at++] = 0xf8000084u;
            code[at++] = 0x07060504u;
        }
        code[at++] = compressed ? 0xf8001c0fu : 0xf800180fu;
        code[at++] = compressed ? 0x00000504u : 0x07060504u;
    }
    code[at++] = 0xbf810000u;
    return std::span<const std::uint32_t>(code.data(), at);
}

std::span<const std::uint32_t> Float32Program(std::array<float, 4> rgba, Kill kill = Kill::None) {
    return Program({std::bit_cast<std::uint32_t>(rgba[0]), std::bit_cast<std::uint32_t>(rgba[1]), std::bit_cast<std::uint32_t>(rgba[2]), std::bit_cast<std::uint32_t>(rgba[3])}, false, kill);
}

std::span<const std::uint32_t> Float16Program(std::array<float, 4> rgba) {
    return Program({Half(rgba[0]) | (Half(rgba[1]) << 16u), Half(rgba[2]) | (Half(rgba[3]) << 16u), 0, 0}, true);
}

std::span<const std::uint32_t> DepthAsXProgram(std::array<float, 4> rgba) {
    Require(programCount < Programs.size(), "too many test programs");
    auto& code = Programs[programCount++];
    std::size_t at = 0;
    code[at++] = 0x7e080300u;
    for (std::uint32_t vgpr = 1; vgpr < 4u; ++vgpr) {
        code[at++] = 0x7e0002ffu | ((4u + vgpr) << 17u);
        code[at++] = std::bit_cast<std::uint32_t>(rgba[vgpr]);
    }
    code[at++] = 0xf800180fu;
    code[at++] = 0x07060504u;
    code[at++] = 0xbf810000u;
    return std::span<const std::uint32_t>(code.data(), at);
}

const std::array<std::array<float, 4>, 3>& TriangleAt(float z) {
    static std::map<float, std::array<std::array<float, 4>, 3>> triangles;
    return triangles.try_emplace(z, std::array<std::array<float, 4>, 3>{{{-1.0f, -1.0f, z, 1.0f}, {3.0f, -1.0f, z, 1.0f}, {-1.0f, 3.0f, z, 1.0f}}}).first->second;
}

struct DrawSetup {
    std::uint32_t inputs = 0;
    std::uint32_t shaderControl = 0;
    std::span<const std::array<float, 4>> vertices = Triangle;
    std::uint64_t depth = 0;
    bool depthWrite = false;
    VkCompareOp depthCompare = VK_COMPARE_OP_LESS;
    std::uint32_t samples = 1u;
    bool countsSamples = true;
};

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

AgcDriver::Registers ColorRegisters(const Block& block, std::uint32_t swap, bool truncate = false) {
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(block.Address() >> 8u);
    cx[0x31b] = 0;
    cx[0x31c] = Unorm4_4_4_4Info | (swap << 11u) | (truncate ? RoundModeBit : 0u);
    cx[0x31d] = 0;
    cx[0x3b0] = ((Width - 1u) << 14u) | (Height - 1u);
    cx[0x3b8] = TiledAttrib3;
    cx[0x390] = static_cast<std::uint32_t>(block.Address() >> 40u);
    return cx;
}

AgcDriver::Graphics::ColorTarget DecodeTarget(const Block& block, std::uint32_t swap, bool truncate = false) {
    auto color = AgcDriver::Graphics::DecodeColorBuffer(ColorRegisters(block, swap, truncate), 0);
    Require(color.format == VK_FORMAT_R16_UINT && color.packing == (truncate ? ShaderRecompiler::ColorExportPacking::Unorm4_4_4_4Truncated : ShaderRecompiler::ColorExportPacking::Unorm4_4_4_4) && color.tileMode == ColorTileMode::RenderTarget && color.bytes == block.bytes, "the tiled 4_4_4_4 unorm target did not decode as a packed R16_UINT target");
    return color;
}

std::uint32_t Draw(AgcDriver::VulkanDevice& device, AgcDriver::Graphics::State state, std::uint32_t exportFormat, std::span<const std::uint32_t> pixelCode, const DrawSetup& setup = {}) {
    const auto target = device.Target();
    constexpr std::uint32_t waveSize = 64;
    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto address = reinterpret_cast<std::uintptr_t>(setup.vertices.data());
    const std::array<std::uint32_t, 4> vertexBuffer{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (16u << 16u), static_cast<std::uint32_t>(setup.vertices.size()), 0x01016facu};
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

    const auto& color = state.color;
    const bool mergeTarget = color.partialWriteMask != 0u;
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, waveSize, waveSize, std::nullopt, std::nullopt};
    state.renderExtent = {Width, Height};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(Height), static_cast<float>(Width), -static_cast<float>(Height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {ScissorWidth, Height}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.samples = setup.samples;
    state.countsSamples = setup.countsSamples;
    state.pixelKill = (setup.shaderControl & LateKill) != 0u;
    if (setup.depth != 0) {
        state.depth = AgcDriver::Graphics::DepthTarget{setup.depth, 0, {Width, Height}, VK_FORMAT_D32_SFLOAT, 1.0f, 0, 0, false};
        state.depthTest = true;
        state.depthWrite = setup.depthWrite;
        state.depthCompare = setup.depthCompare;
    }

    const auto codeAddress = reinterpret_cast<std::uintptr_t>(pixelCode.data());
    const AgcDriver::Registers context{{0x1b6, 0x8000}, {0x1b3, setup.inputs}, {0x1b4, setup.inputs}, {0x203, setup.shaderControl}, {0x1c5, exportFormat}};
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
    Require(fragment.context.pixel->pixelKillEnable == ((setup.shaderControl & LateKill) != 0u) && !fragment.context.pixel->earlyZ && std::ranges::all_of(fragment.context.pixel->targetMerges, [&](const ShaderRecompiler::TargetMerge& merge) { return merge.depthStencilWrites == (setup.depth != 0 && setup.depthWrite); }), "the draw's pixel kill under late tests or its depth and stencil writes did not decode");
    Require(fragment.context.pixel->targetMerges.size() == (mergeTarget ? 1u : 0u) &&
        (!mergeTarget || (fragment.context.pixel->targetMerges.front().mask == color.partialWriteMask &&
            fragment.context.pixel->targetMerges.front().blendControl == color.mergeBlend)), "the draw's target merge disagrees with its write mask or blend");
    const ShaderRecompiler::SrtRuntime runtime{};
    const auto invocation = AgcDriver::DriverDetail::InvocationFor(snapshot, 0, fragment);
    const auto pixelResult = invocation.Materialize(*invocation.Capture(runtime));
    const bool registered = pixelResult->variantId == ShaderRecompiler::GetPreparedArtifact(*handle).variantId;
    Require(registered != mergeTarget, mergeTarget ? "the merging draw reused the registered pixel shader" : "the full write did not use the registered pixel shader");
    const bool counts = std::ranges::any_of(pixelResult->specialization, [](const ShaderRecompiler::PipelineSpecializationConstant& constant) { return ShaderRecompiler::PipelineSpecialization::IsSampleCounter(constant.id); });
    Require(counts == (mergeTarget && (setup.shaderControl & LateKill) != 0u), counts ? "a pixel shader that does not merge and kill under late tests counts its samples" : "the pixel shader of a merge that kills under late tests does not count its samples");
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertexResult, 0},
        {ShaderStage::Fragment, pixelResult.get(), PixelPushOffset(vertexPush, target), nullptr, codeAddress}
    }};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(setup.vertices.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
    return color.partialWriteMask;
}

std::uint32_t Draw(AgcDriver::VulkanDevice& device, AgcDriver::Graphics::ColorTarget color, std::uint32_t exportedMask, std::uint32_t exportFormat, std::span<const std::uint32_t> pixelCode, const DrawSetup& setup = {}) {
    const bool mergeTarget = exportedMask != 0xfu || color.mergeBlend != 0u;
    color.partialWriteMask = mergeTarget ? AgcDriver::Graphics::PackedWriteMask(color.componentMapping, exportedMask) : 0u;
    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask = mergeTarget ? 0u : VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    AgcDriver::Graphics::State state{};
    state.colors = {color};
    state.color = color;
    state.hasColorTarget = true;
    state.blends = {blend};
    state.blend = blend;
    return Draw(device, std::move(state), exportFormat, pixelCode, setup);
}

std::vector<std::uint16_t> ReadBack(AgcDriver::VulkanDevice& device, const Block& block) {
    AgcDriver::Graphics::StorageTexture::FlushPending(block.Address(), block.bytes, nullptr, "test read-back");
    device.WaitIdle();
    std::vector<std::uint16_t> stored(block.bytes / 2u);
    AgcDriver::GuestMemory::Read(block.Address(), std::as_writable_bytes(std::span(stored)), 1);
    return stored;
}

void ExpectSurface(AgcDriver::VulkanDevice& device, const Block& block, const ColorTargetLayout& layout, const std::vector<std::uint16_t>& before, std::uint32_t word, std::uint32_t wordMask, const std::string& what) {
    const auto stored = ReadBack(device, block);
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto index = layout.Offset(x, y) / 2u;
            const bool inside = x < ScissorWidth;
            const std::uint32_t expected = inside ? (before[index] & ~wordMask) | (word & wordMask) : before[index];
            if (stored[index] == expected) continue;
            char detail[192];
            std::snprintf(detail, sizeof(detail), ": pixel (%u, %u) %s the scissor holds 0x%04x, expected 0x%04x (it held 0x%04x)", x, y, inside ? "inside" : "outside", stored[index], expected, before[index]);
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

void BlendedWrites(AgcDriver::VulkanDevice& device, Block& block, const ColorTargetLayout& layout) {
    namespace Packing = ShaderRecompiler::Packed4444Blend;
    const auto rgb = Packing::EncodeEquation(VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD);
    const auto alphaAdd = Packing::EncodeEquation(VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD);
    const auto pixelCode = Float32Program({1.25f, 0.8f, std::numeric_limits<float>::quiet_NaN(), 0.4f});
    auto color = DecodeTarget(block, 1u);
    color.mergeBlend = Packing::Encode(color.componentMapping, rgb, alphaAdd);
    std::vector<std::uint16_t> before(block.bytes / 2u, 0xc369u);
    std::memcpy(block.data, before.data(), block.bytes);
    Require(Draw(device, color, 0xfu, Float32Export, pixelCode) == 0xffffu, "a fully blended target must merge its entire packed word");
    ExpectSurface(device, block, layout, before, 0xf885u, 0xffffu, "source-over RGB and additive alpha in the alternate component order");

    auto truncated = DecodeTarget(block, 1u, true);
    truncated.mergeBlend = color.mergeBlend;
    std::memcpy(block.data, before.data(), block.bytes);
    Draw(device, truncated, 0xfu, Float32Export, pixelCode);
    ExpectSurface(device, block, layout, before, 0xf785u, 0xffffu, "ROUND_MODE 1 truncates the blended result in the alternate component order");

    const auto rgbMax = Packing::EncodeEquation(VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_MAX);
    const auto alphaMin = Packing::EncodeEquation(VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA, VK_BLEND_OP_MIN);
    color.mergeBlend = Packing::Encode(color.componentMapping, rgbMax, alphaMin);
    std::memcpy(block.data, before.data(), block.bytes);
    Draw(device, color, 0xfu, Float32Export, pixelCode);
    ExpectSurface(device, block, layout, before, 0x2669u, 0xffffu, "scaled MIN/MAX with independent RGB and alpha factors");

    constexpr std::uint32_t SourceOverRgb = 4u | (5u << 8u);
    constexpr std::uint32_t ReverseSubtractAlpha = 1u | (4u << 5u) | (1u << 8u);
    constexpr std::uint32_t BlendControl = (1u << 30u) | (1u << 29u) | (ReverseSubtractAlpha << 16u) | SourceOverRgb;
    AgcDriver::QueueState queue;
    queue.userConfig[0x242] = 4;
    queue.context = {
        {0x2d5, 0x2000}, {0x1b6, 0}, {0x207, 0}, {0x200, 0}, {0x203, 0x800},
        {0x2dc, 0xaa00}, {0x2f8, 0}, {0x292, 2}, {0x293, 0},
        {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa},
        {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
        {0x206, 0x43f}, {0x204, 0x80000}, {0x205, 0x240},
        {0x8e, 0x9}, {0x8f, 0xf}, {0x202, 0xcc0010},
        {0x1c4, 0}, {0x1c5, Float32Export}, {0x1c3, 4}, {0x1e0, BlendControl},
        {0xc, 0}, {0xd, (Height << 16u) | Width},
        {0x81, 0x80000000}, {0x82, (Height << 16u) | Width},
        {0x90, 0x80000000}, {0x91, (Height << 16u) | Width},
        {0x94, 0x80000000}, {0x95, (Height << 16u) | Width},
        {0x10f, std::bit_cast<std::uint32_t>(static_cast<float>(Width) / 2.0f)}, {0x110, std::bit_cast<std::uint32_t>(static_cast<float>(Width) / 2.0f)},
        {0x111, std::bit_cast<std::uint32_t>(-static_cast<float>(Height) / 2.0f)}, {0x112, std::bit_cast<std::uint32_t>(static_cast<float>(Height) / 2.0f)},
        {0x113, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0},
        {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)}
    };
    for (const auto& [offset, value] : ColorRegisters(block, 3u)) queue.context[offset] = value;
    queue.shader[0x008] = 0x100;
    queue.shader[0x009] = 0;
    const auto reversed = AgcDriver::Graphics::DecodeState(queue);
    std::fill(before.begin(), before.end(), 0x963cu);
    std::memcpy(block.data, before.data(), block.bytes);
    Require(Draw(device, reversed, Float32Export, pixelCode) == 0x00ffu, "the decoded reversed blend must write only its red and alpha fields");
    ExpectSurface(device, block, layout, before, 0x0086u, 0x00ffu, "a reversed-order partial blend with independent alpha subtraction");
}

struct Case {
    std::uint32_t mask;
    std::uint32_t wordMask;
    std::array<float, 4> rgba;
};

std::uint32_t DrawCase(AgcDriver::VulkanDevice& device, const AgcDriver::Graphics::ColorTarget& color, std::uint32_t mask, std::uint32_t wordMask, std::uint32_t exportFormat, std::span<const std::uint32_t> pixelCode, const DrawSetup& setup = {}) {
    const auto drawn = Draw(device, color, mask, exportFormat, pixelCode, setup);
    char detail[160];
    std::snprintf(detail, sizeof(detail), "CB_TARGET_MASK 0x%x merged the word mask 0x%04x, not 0x%04x", mask, drawn, mask == 0xfu ? 0u : wordMask);
    Require(drawn == (mask == 0xfu ? 0u : wordMask), detail);
    return wordMask;
}

void ExpectWords(AgcDriver::VulkanDevice& device, const Block& block, const ColorTargetLayout& layout, const std::vector<std::uint16_t>& expected, const std::vector<std::uint16_t>& before, const std::string& what) {
    const auto stored = ReadBack(device, block);
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto index = layout.Offset(x, y) / 2u;
            if (stored[index] == expected[index]) continue;
            char detail[192];
            std::snprintf(detail, sizeof(detail), ": pixel (%u, %u) holds 0x%04x, expected 0x%04x (it held 0x%04x)", x, y, stored[index], expected[index], before[index]);
            throw std::runtime_error(what + detail);
        }
    }
}

void BackToBack(AgcDriver::VulkanDevice& device, Block& block, const ColorTargetLayout& layout, const AgcDriver::Graphics::ColorTarget& color, std::span<const Case> draws, std::uint32_t seed, const std::string& what) {
    const auto before = Fill(block, seed);
    auto expected = before;
    for (const auto& [mask, wordMask, rgba] : draws) {
        DrawCase(device, color, mask, wordMask, Float32Export, Float32Program(rgba));
        for (std::uint32_t y = 0; y < Height; ++y) {
            for (std::uint32_t x = 0; x < ScissorWidth; ++x) {
                auto& word = expected[layout.Offset(x, y) / 2u];
                word = static_cast<std::uint16_t>((word & ~wordMask) | (Packed(rgba) & wordMask));
            }
        }
    }
    ExpectWords(device, block, layout, expected, before, what);
}

void SameDrawOverdraw(AgcDriver::VulkanDevice& device, Block& block, const ColorTargetLayout& layout, const AgcDriver::Graphics::ColorTarget& color, float first, float last, std::uint32_t seed) {
    constexpr std::uint32_t Layers = 16;
    static std::map<float, std::vector<std::array<float, 4>>> stacks;
    auto& vertices = stacks[last];
    for (std::uint32_t layer = 0; layer < Layers; ++layer) {
        const auto& triangle = TriangleAt(layer % 2u == Layers % 2u ? first : last);
        vertices.insert(vertices.end(), triangle.begin(), triangle.end());
    }
    const auto before = Fill(block, seed);
    auto expected = before;
    const std::uint32_t nibble = static_cast<std::uint32_t>(std::nearbyint(static_cast<double>(last) * 15.0));
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < ScissorWidth; ++x) {
            auto& word = expected[layout.Offset(x, y) / 2u];
            word = static_cast<std::uint16_t>((word & 0x0fffu) | (nibble << 12u));
        }
    }
    DrawCase(device, color, 0x1u, 0xf000u, Float32Export, DepthAsXProgram({0.0f, 0.4f, 0.6f, 1.0f}), {DepthInput, 0u, vertices});
    char what[160];
    std::snprintf(what, sizeof(what), "one draw of %u full-screen triangles alternating z %.2f and %.2f, merging z into X", Layers, first, last);
    ExpectWords(device, block, layout, expected, before, what);
}

void DepthRejection(AgcDriver::VulkanDevice& device, Block& block, const ColorTargetLayout& layout, const AgcDriver::Graphics::ColorTarget& color) {
    Block depth(static_cast<std::size_t>(Width) * Height * 4u);
    const std::array<float, 4> nearer{0.6f, 0.2f, 0.8f, 0.4f};
    const std::array<float, 4> behind{0.0f, 1.0f, 1.0f, 1.0f};
    const std::array<float, 4> front{1.0f, 0.0f, 0.0f, 1.0f / 15.0f};
    DrawCase(device, color, 0xfu, 0xffffu, Float32Export, Float32Program(behind), {0u, 0u, TriangleAt(1.0f), depth.Address(), true, VK_COMPARE_OP_ALWAYS});
    ReadBack(device, block);
    auto before = Fill(block, 301u);
    auto expected = before;
    const auto inside = [](std::uint32_t x) { return x < ScissorWidth; };
    const auto survivor = [&](std::uint32_t x, std::uint32_t y) { return inside(x) && ((x ^ y) & 1u) == 0u; };
    const auto expect = [&](const auto& select, std::uint32_t word, std::uint32_t wordMask) {
        for (std::uint32_t y = 0; y < Height; ++y) {
            for (std::uint32_t x = 0; x < Width; ++x) {
                if (!select(x, y)) continue;
                auto& stored = expected[layout.Offset(x, y) / 2u];
                stored = static_cast<std::uint16_t>((stored & ~wordMask) | (word & wordMask));
            }
        }
    };
    DrawCase(device, color, 0xfu, 0xffffu, Float32Export, Float32Program(nearer, Kill::BeforeExport), {PositionInputs, LateKill, TriangleAt(0.5f), depth.Address(), true});
    expect(survivor, Packed(nearer), 0xffffu);
    ExpectWords(device, block, layout, expected, before, "a full write at z 0.5 that kills a checkerboard and writes depth");
    before = expected;
    DrawCase(device, color, 0x1u, 0xf000u, Float32Export, Float32Program(behind), {0u, 0u, TriangleAt(0.75f), depth.Address(), false});
    expect([&](std::uint32_t x, std::uint32_t y) { return inside(x) && !survivor(x, y); }, Packed(behind), 0xf000u);
    ExpectWords(device, block, layout, expected, before, "an X merge at z 0.75 behind the depth 0.5 the surviving pixels hold");
    before = expected;
    DrawCase(device, color, 0x1u, 0xf000u, Float32Export, Float32Program(front), {0u, 0u, TriangleAt(0.25f), depth.Address(), false});
    expect([&](std::uint32_t x, std::uint32_t) { return inside(x); }, Packed(front), 0xf000u);
    ExpectWords(device, block, layout, expected, before, "an X merge at z 0.25 in front of every stored depth");
}

void ExpectKilled(AgcDriver::VulkanDevice& device, const Block& block, const ColorTargetLayout& layout, const std::vector<std::uint16_t>& before, std::uint32_t word, std::uint32_t wordMask, const std::string& what) {
    const auto stored = ReadBack(device, block);
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto index = layout.Offset(x, y) / 2u;
            const bool kept = x < ScissorWidth && ((x ^ y) & 1u) == 0u;
            const std::uint32_t expected = kept ? (before[index] & ~wordMask) | (word & wordMask) : before[index];
            if (stored[index] == expected) continue;
            char detail[192];
            std::snprintf(detail, sizeof(detail), ": %s pixel (%u, %u) holds 0x%04x, expected 0x%04x (it held 0x%04x)", kept ? "a surviving" : x < ScissorWidth ? "a killed" : "an unscissored", x, y, stored[index], expected, before[index]);
            throw std::runtime_error(what + detail);
        }
    }
}

std::string Describe(std::uint32_t mask, std::array<float, 4> rgba) {
    char text[160];
    std::snprintf(text, sizeof(text), "CB_TARGET_MASK 0x%x write of (%.9g, %.9g, %.9g, %.9g)", mask, rgba[0], rgba[1], rgba[2], rgba[3]);
    return text;
}

AgcDriver::Graphics::Recorder& TestRecorder() {
    auto* recorder = AgcDriver::Graphics::Recorder::Active();
    Require(recorder != nullptr, "the test device has no command recorder to count samples");
    return *recorder;
}

class SampleMarks {
public:
    SampleMarks(AgcDriver::VulkanDevice& device, bool gpu) : device(device), gpu(gpu) {}

    bool Mark() {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        if (gpu) {
            Require(SampleDumpStride * (marks + 1u) <= dumps.bytes, "too many occlusion counter dumps for the dump block");
            if (!device.DumpSamplesOnGpu(dumps.Address() + SampleDumpStride * marks, 1u)) return false;
        } else {
            auto& recorder = TestRecorder();
            recorder.CountSamples();
            totals.push_back(recorder.SamplesTotal());
        }
        ++marks;
        return true;
    }

    std::vector<std::uint64_t> Counts() {
        if (!gpu) return totals;
        AgcDriver::Graphics::StorageTexture::FlushPending(dumps.Address(), dumps.bytes, nullptr, "test occlusion dump read-back");
        device.WaitIdle();
        std::vector<std::uint64_t> words(dumps.bytes / sizeof(std::uint64_t));
        AgcDriver::GuestMemory::Read(dumps.Address(), std::as_writable_bytes(std::span(words)), 8);
        std::vector<std::uint64_t> counts;
        for (std::size_t mark = 0; mark < marks; ++mark) {
            const auto word = words[mark * SampleDumpStride / sizeof(std::uint64_t)];
            Require((word & SampleReady) != 0, "occlusion counter dump " + std::to_string(mark) + " has no ready bit");
            counts.push_back(word & ~SampleReady);
        }
        return counts;
    }

private:
    AgcDriver::VulkanDevice& device;
    bool gpu;
    Block dumps{BlockBytes};
    std::size_t marks = 0;
    std::vector<std::uint64_t> totals;
};

struct CountedInterval {
    const char* what;
    std::uint64_t hardware;
    std::uint64_t shader;
};

void ExpectCounts(SampleMarks& marks, std::span<const CountedInterval> intervals, bool precise, const char* path, bool fresh) {
    const auto counts = marks.Counts();
    Require(counts.size() == intervals.size() + 1u, "the occlusion counter was not read around every counted draw");
    Require(!fresh || counts.front() == 0u, std::string("the first read through ") + path + " counted " + std::to_string(counts.front()) + " samples, so the killing merges drawn before counting started were not dropped");
    for (std::size_t index = 0; index < intervals.size(); ++index) {
        const auto& interval = intervals[index];
        Require(counts[index + 1u] >= counts[index], std::string("the occlusion counter went backwards over ") + interval.what);
        const auto counted = counts[index + 1u] - counts[index];
        if (interval.hardware == 0u || precise) {
            if (counted == interval.hardware + interval.shader) continue;
        } else if (counted > interval.shader) {
            continue;
        }
        char detail[480];
        std::snprintf(detail, sizeof(detail), "%s counted %llu samples through %s, expected %llu (%llu by the occlusion queries, %llu by the merging pixel shader)", interval.what, static_cast<unsigned long long>(counted), path, static_cast<unsigned long long>(interval.hardware + interval.shader), static_cast<unsigned long long>(interval.hardware), static_cast<unsigned long long>(interval.shader));
        throw std::runtime_error(detail);
    }
}

std::size_t CountedKill(AgcDriver::VulkanDevice& device, Block& block, Block& depth, const ColorTargetLayout& layout, const AgcDriver::Graphics::ColorTarget& color, bool gpu) {
    const std::array<float, 4> nearer{0.6f, 0.2f, 0.8f, 0.4f};
    const std::array<float, 4> behind{0.0f, 1.0f, 1.0f, 1.0f};
    const std::array<float, 4> front{1.0f, 2.0f / 15.0f, 13.0f / 15.0f, 0.0f};
    const std::array<float, 4> last{0.0f, 0.0f, 0.0f, 7.0f / 15.0f};
    const std::array<float, 4> probe{1.0f, 0.0f, 0.0f, 1.0f / 15.0f};
    DrawCase(device, color, 0xfu, 0xffffu, Float32Export, Float32Program(behind), {0u, 0u, TriangleAt(1.0f), depth.Address(), true, VK_COMPARE_OP_ALWAYS});
    static_cast<void>(ReadBack(device, block));
    SampleMarks marks(device, gpu);
    const char* path = gpu ? "occlusion counter dumps on the GPU" : "the CPU sample total";
    if (!marks.Mark()) {
        std::printf("skipped %s: the device refused the dump block\n", path);
        return 0;
    }
    const bool precise = device.graphicsContext().occlusionQueryPrecise;
    const auto before = Fill(block, gpu ? 701u : 702u);
    auto expected = before;
    const auto inside = [](std::uint32_t x) { return x < ScissorWidth; };
    const auto checker = [&](std::uint32_t x, std::uint32_t y) { return inside(x) && ((x ^ y) & 1u) == 0u; };
    const auto stripes = [&](std::uint32_t x, std::uint32_t y) { return inside(x) && !checker(x, y) && (x & 2u) == 0u; };
    const auto expect = [&](const auto& select, std::uint32_t word, std::uint32_t wordMask) {
        std::uint64_t pixels = 0;
        for (std::uint32_t y = 0; y < Height; ++y) {
            for (std::uint32_t x = 0; x < Width; ++x) {
                if (!select(x, y)) continue;
                auto& stored = expected[layout.Offset(x, y) / 2u];
                stored = static_cast<std::uint16_t>((stored & ~wordMask) | (word & wordMask));
                ++pixels;
            }
        }
        return pixels;
    };
    std::vector<CountedInterval> intervals;
    DrawCase(device, color, 0xfu, 0xffffu, Float32Export, Float32Program(nearer, Kill::BeforeExport), {PositionInputs, LateKill, TriangleAt(0.5f), depth.Address(), true});
    intervals.push_back({"a full write at z 0.5 that kills a checkerboard and writes depth", expect(checker, Packed(nearer), 0xffffu), 0u});
    Require(marks.Mark(), std::string("the occlusion counter could not be read again through ") + path);
    DrawCase(device, color, 0x1u, 0xf000u, Float32Export, Float32Program(behind, Kill::Stripes), {PositionInputs, LateKill, TriangleAt(0.75f), depth.Address(), false});
    intervals.push_back({"an X merge at z 0.75 behind the checkerboard's depth that kills every other column pair", 0u, expect(stripes, Packed(behind), 0xf000u)});
    Require(marks.Mark(), std::string("the occlusion counter could not be read again through ") + path);
    DrawCase(device, color, 0x6u, 0x0ff0u, Float32Export, Float32Program(front, Kill::BeforeExport), {PositionInputs, LateKill, TriangleAt(0.25f), depth.Address(), false});
    const auto killing = expect(checker, Packed(front), 0x0ff0u);
    DrawCase(device, color, 0x8u, 0x000fu, Float32Export, Float32Program(last), {0u, 0u, TriangleAt(0.25f), depth.Address(), false});
    intervals.push_back({"a Y and Z merge at z 0.25 that kills a checkerboard, then a W merge that kills nothing", expect([&](std::uint32_t x, std::uint32_t) { return inside(x); }, Packed(last), 0x000fu), killing});
    Require(marks.Mark(), std::string("the occlusion counter could not be read again through ") + path);
    DrawCase(device, color, 0x1u, 0xf000u, Float32Export, Float32Program(probe), {0u, 0u, TriangleAt(0.75f), depth.Address(), false});
    intervals.push_back({"an X merge at z 0.75 that only the pixels the first draw killed pass", expect([&](std::uint32_t x, std::uint32_t y) { return inside(x) && !checker(x, y); }, Packed(probe), 0xf000u), 0u});
    Require(marks.Mark(), std::string("the occlusion counter could not be read again through ") + path);
    ExpectWords(device, block, layout, expected, before, std::string("killing merges with depth tests counted through ") + path);

    namespace Packing = ShaderRecompiler::Packed4444Blend;
    auto blended = DecodeTarget(block, 1u);
    blended.mergeBlend = Packing::Encode(blended.componentMapping, Packing::EncodeEquation(VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD), Packing::EncodeEquation(VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD));
    const std::vector<std::uint16_t> uniform(block.bytes / 2u, 0xc369u);
    std::memcpy(block.data, uniform.data(), block.bytes);
    Require(Draw(device, blended, 0xfu, Float32Export, Float32Program({1.25f, 0.8f, std::numeric_limits<float>::quiet_NaN(), 0.4f}, Kill::BeforeExport), {PositionInputs, LateKill}) == 0xffffu, "a blend that kills under late tests did not merge the whole packed word");
    intervals.push_back({"a blend of the whole packed word without depth or stencil tests that kills a checkerboard", 0u, static_cast<std::uint64_t>(ScissorWidth) * Height / 2u});
    Require(marks.Mark(), std::string("the occlusion counter could not be read again through ") + path);
    ExpectKilled(device, block, layout, uniform, 0xf885u, 0xffffu, std::string("a killing blend counted through ") + path);

    std::memcpy(block.data, uniform.data(), block.bytes);
    Require(Draw(device, blended, 0xfu, Float32Export, Float32Program({1.25f, 0.8f, std::numeric_limits<float>::quiet_NaN(), 0.4f}, Kill::BeforeExport), {PositionInputs, LateKill, Triangle, 0u, false, VK_COMPARE_OP_LESS, 1u, false}) == 0xffffu, "a blend that kills under late tests while the draw does not count samples did not merge the whole packed word");
    intervals.push_back({"the same killing blend drawn while the draw does not count samples, which adds nothing", 0u, 0u});
    Require(marks.Mark(), std::string("the occlusion counter could not be read again through ") + path);
    ExpectKilled(device, block, layout, uniform, 0xf885u, 0xffffu, std::string("a killing blend drawn without counting samples through ") + path);
    const auto pairs = [&](std::uint32_t x, std::uint32_t) { return inside(x) && (x & 2u) == 0u; };
    const DrawSetup uncountedKill{PositionInputs, LateKill, Triangle, 0u, false, VK_COMPARE_OP_LESS, 1u, false};
    const auto surrounded = Fill(block, gpu ? 705u : 706u);
    expected = surrounded;
    DrawCase(device, color, 0x4u, 0x00f0u, Float32Export, Float32Program(probe, Kill::Stripes), uncountedKill);
    static_cast<void>(expect(pairs, Packed(probe), 0x00f0u));
    intervals.push_back({"a killing Z merge whose draw leaves the counter off", 0u, 0u});
    Require(marks.Mark(), std::string("the occlusion counter could not be read again through ") + path);
    DrawCase(device, color, 0x1u, 0xf000u, Float32Export, Float32Program(front, Kill::BeforeExport), {PositionInputs, LateKill});
    const auto first = expect(checker, Packed(front), 0xf000u);
    DrawCase(device, color, 0x1u, 0xf000u, Float32Export, Float32Program(behind, Kill::Stripes), uncountedKill);
    static_cast<void>(expect(pairs, Packed(behind), 0xf000u));
    DrawCase(device, color, 0x8u, 0x000fu, Float32Export, Float32Program(last), {0u, 0u, Triangle, 0u, false, VK_COMPARE_OP_LESS, 1u, false});
    static_cast<void>(expect([&](std::uint32_t x, std::uint32_t) { return inside(x); }, Packed(last), 0x000fu));
    DrawCase(device, color, 0x2u, 0x0f00u, Float32Export, Float32Program(front, Kill::BeforeExport), {PositionInputs, LateKill});
    const auto second = expect(checker, Packed(front), 0x0f00u);
    intervals.push_back({"a killing X merge, a killing X merge and a W merge that leave the counter off, then a killing Y merge", 0u, first + second});
    Require(marks.Mark(), std::string("the occlusion counter could not be read again through ") + path);
    ExpectWords(device, block, layout, expected, surrounded, std::string("killing merges with the counter off between counted ones through ") + path);

    const std::array<float, 4> under{4.0f / 15.0f, 9.0f / 15.0f, 2.0f / 15.0f, 12.0f / 15.0f};
    const std::array<float, 4> larger{10.0f / 15.0f, 3.0f / 15.0f, 6.0f / 15.0f, 5.0f / 15.0f};
    const std::array<float, 4> over{1.0f / 15.0f, 14.0f / 15.0f, 8.0f / 15.0f, 3.0f / 15.0f};
    const auto mixed = Fill(block, gpu ? 703u : 704u);
    expected = mixed;
    const auto maximum = [&](const auto& select, std::uint32_t word) {
        std::uint64_t pixels = 0;
        for (std::uint32_t y = 0; y < Height; ++y) {
            for (std::uint32_t x = 0; x < Width; ++x) {
                if (!select(x, y)) continue;
                auto& stored = expected[layout.Offset(x, y) / 2u];
                std::uint32_t merged = 0;
                for (std::uint32_t shift = 0; shift < 16u; shift += 4u) merged |= std::max((static_cast<std::uint32_t>(stored) >> shift) & 0xfu, (word >> shift) & 0xfu) << shift;
                stored = static_cast<std::uint16_t>(merged);
                ++pixels;
            }
        }
        return pixels;
    };
    DrawCase(device, color, 0xfu, 0xffffu, Float32Export, Float32Program(under));
    const auto ordinary = expect([&](std::uint32_t x, std::uint32_t) { return inside(x); }, Packed(under), 0xffffu);
    auto maximal = color;
    maximal.mergeBlend = Packing::Encode(maximal.componentMapping, Packing::EncodeEquation(VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_MAX), Packing::EncodeEquation(VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_MAX));
    Require(Draw(device, maximal, 0xfu, Float32Export, Float32Program(larger, Kill::BeforeExport), {PositionInputs, LateKill}) == 0xffffu, "a MAX blend that kills under late tests did not merge the whole packed word");
    const auto survivors = maximum(checker, Packed(larger));
    DrawCase(device, color, 0xfu, 0xffffu, Float32Export, Float32Program(over, Kill::Stripes), {PositionInputs, LateKill, TriangleAt(0.75f), depth.Address(), false});
    const auto behindDepth = expect(stripes, Packed(over), 0xffffu);
    intervals.push_back({"a full write, a MAX blend of the whole packed word without depth or stencil tests that kills a checkerboard, then a full write at z 0.75 that kills every other column pair", ordinary + behindDepth, survivors});
    Require(marks.Mark(), std::string("the occlusion counter could not be read again through ") + path);
    ExpectWords(device, block, layout, expected, mixed, std::string("a killing MAX blend between two full writes counted through ") + path);

    const auto rejected = Fill(block, gpu ? 705u : 706u);
    expected = rejected;
    DrawCase(device, color, 0xfu, 0xffffu, Float32Export, Float32Program(under), {0u, 0u, TriangleAt(1.0f), depth.Address(), false});
    Require(Draw(device, maximal, 0xfu, Float32Export, Float32Program(larger, Kill::BeforeExport), {PositionInputs, LateKill}) == 0xffffu, "a MAX blend that kills under late tests did not merge the whole packed word");
    const auto blendSurvivors = maximum(checker, Packed(larger));
    DrawCase(device, color, 0xfu, 0xffffu, Float32Export, Float32Program(over), {0u, 0u, TriangleAt(1.0f), depth.Address(), false});
    intervals.push_back({"a full write at z 1.0 that every stored depth rejects, a MAX blend of the whole packed word without depth or stencil tests that kills a checkerboard, then another full write at z 1.0 that every stored depth rejects", 0u, blendSurvivors});
    Require(marks.Mark(), std::string("the occlusion counter could not be read again through ") + path);
    ExpectWords(device, block, layout, expected, rejected, std::string("a killing MAX blend between two depth-rejected full writes counted through ") + path);

    constexpr std::uint64_t seed = 0xfffff000u;
    std::memcpy(block.data, uniform.data(), block.bytes);
    device.WaitIdle();
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        auto* counter = device.graphicsContext().shaderSampleCounter;
        Require(counter != nullptr, "the device has no shader sample counter to seed");
        const auto words = counter->Bytes().first(sizeof(std::uint64_t));
        std::uint64_t current = 1;
        std::memcpy(&current, words.data(), sizeof(current));
        Require(current == 0u, std::string("the shader sample counter held ") + std::to_string(current) + " after a read through " + path + ", which should have zeroed it");
        std::memcpy(words.data(), &seed, sizeof(seed));
    }
    Require(Draw(device, blended, 0xfu, Float32Export, Float32Program({1.25f, 0.8f, std::numeric_limits<float>::quiet_NaN(), 0.4f}, Kill::BeforeExport), {PositionInputs, LateKill}) == 0xffffu, "a blend that kills under late tests did not merge the whole packed word");
    intervals.push_back({"the killing blend again after the shader counter's low word was set to 0xfffff000, so its count carries into the high word", 0u, seed + static_cast<std::uint64_t>(ScissorWidth) * Height / 2u});
    Require(marks.Mark(), std::string("the occlusion counter could not be read again through ") + path);
    ExpectKilled(device, block, layout, uniform, 0xf885u, 0xffffu, std::string("a killing blend over a seeded shader counter counted through ") + path);
    ExpectCounts(marks, intervals, precise, path, gpu);
    return intervals.size();
}

void WithoutGpuCounter(AgcDriver::VulkanDevice& device, Block& block, const ColorTargetLayout& layout, const AgcDriver::Graphics::ColorTarget& color) {
    const std::array<float, 4> rgba{0.6f, 0.2f, 0.8f, 0.4f};
    const auto before = Fill(block, 801u);
    const auto mask = DrawCase(device, color, 0x1u, 0xf000u, Float32Export, Float32Program(rgba, Kill::BeforeExport), {PositionInputs, LateKill});
    ExpectKilled(device, block, layout, before, Packed(rgba), mask, "a killing merge drawn before counting on a device without the GPU occlusion counter");
    SampleMarks marks(device, false);
    Require(marks.Mark(), "the CPU sample total could not be read without the GPU occlusion counter");
    const auto counts = marks.Counts();
    Require(counts.size() == 1u && counts.front() == 0u, "the CPU sample total counted " + std::to_string(counts.front()) + " samples of a killing merge drawn before counting started, on a device without the GPU occlusion counter");
    bool refused = false;
    try {
        DrawCase(device, color, 0x1u, 0xf000u, Float32Export, Float32Program(rgba, Kill::BeforeExport), {PositionInputs, LateKill});
    } catch (const std::exception& error) {
        refused = std::string(error.what()).find("needs the device's shader sample counter and the GPU occlusion counter") != std::string::npos;
    }
    Require(refused, "a killing merge was not refused while counting on a device without the GPU occlusion counter");
    Require(marks.Mark(), "the CPU sample total could not be read after the refusal");
    const auto after = marks.Counts();
    Require(after.size() == 2u && after.back() == 0u, "the CPU sample total counted " + std::to_string(after.back()) + " samples after a refused draw, on a device without the GPU occlusion counter");
}

void MultisampledKillWhileCounting(AgcDriver::VulkanDevice& device, Block& block, const ColorTargetLayout& layout, const AgcDriver::Graphics::ColorTarget& color) {
    const std::array<float, 4> rgba{0.6f, 0.2f, 0.8f, 0.4f};
    SampleMarks marks(device, false);
    Require(marks.Mark(), "the CPU sample total could not be read before a multisampled killing merge");
    bool refused = false;
    try {
        DrawCase(device, color, 0x1u, 0xf000u, Float32Export, Float32Program(rgba, Kill::BeforeExport), {PositionInputs, LateKill, Triangle, 0u, false, VK_COMPARE_OP_LESS, 4u});
    } catch (const std::exception& error) {
        refused = std::string(error.what()).find("cannot be drawn to a multisampled target while occlusion queries count samples") != std::string::npos;
    }
    Require(refused, "a killing merge to a multisampled target was not refused while counting");
    const auto before = Fill(block, 1001u);
    const auto mask = DrawCase(device, color, 0x1u, 0xf000u, Float32Export, Float32Program(rgba, Kill::BeforeExport), {PositionInputs, LateKill});
    Require(marks.Mark(), "the CPU sample total could not be read after the single-sample killing merge");
    ExpectKilled(device, block, layout, before, Packed(rgba), mask, "a single-sample killing merge drawn after a refused multisampled one");
    const auto counts = marks.Counts();
    const std::uint64_t expected = static_cast<std::uint64_t>(ScissorWidth) * Height / 2u;
    Require(counts.size() == 2u && counts.back() - counts.front() == expected, "the CPU sample total counted " + std::to_string(counts.back() - counts.front()) + " samples around a refused multisampled killing merge and a single-sample one, expected " + std::to_string(expected));
}

void RefusedWhileCounting(AgcDriver::VulkanDevice& device, Block& block, const ColorTargetLayout& layout, const AgcDriver::Graphics::ColorTarget& color, const AgcDriver::Graphics::ColorTarget& refused, std::span<const std::uint32_t> refusedProgram, std::uint32_t refusedControl, const char* needle, const std::string& what) {
    const std::array<float, 4> rgba{0.6f, 0.2f, 0.8f, 0.4f};
    SampleMarks marks(device, false);
    Require(marks.Mark(), "the CPU sample total could not be read before " + what);
    bool thrown = false;
    std::string message = "no exception";
    try {
        DrawCase(device, refused, 0x1u, 0xf000u, Float32Export, refusedProgram, {PositionInputs, refusedControl});
    } catch (const std::exception& error) {
        message = error.what();
        thrown = message.find(needle) != std::string::npos;
    }
    Require(thrown, what + " was not refused while counting: " + message.substr(0, 300));
    const auto before = Fill(block, 1101u);
    const auto mask = DrawCase(device, color, 0x1u, 0xf000u, Float32Export, Float32Program(rgba, Kill::BeforeExport), {PositionInputs, LateKill});
    Require(marks.Mark(), "the CPU sample total could not be read after the plain killing merge");
    ExpectKilled(device, block, layout, before, Packed(rgba), mask, "a plain killing merge drawn after " + what);
    const auto counts = marks.Counts();
    const std::uint64_t expected = static_cast<std::uint64_t>(ScissorWidth) * Height / 2u;
    Require(counts.size() == 2u && counts.back() - counts.front() == expected, "the CPU sample total counted " + std::to_string(counts.back() - counts.front()) + " samples around " + what + " and a plain killing merge, expected " + std::to_string(expected));
}

void CoverageSamplesKillWhileCounting(AgcDriver::VulkanDevice& device, Block& block, const ColorTargetLayout& layout, const AgcDriver::Graphics::ColorTarget& color) {
    const std::array<float, 4> rgba{0.6f, 0.2f, 0.8f, 0.4f};
    auto eqaa = color;
    eqaa.coverageSamples = 2u;
    RefusedWhileCounting(device, block, layout, color, eqaa, Float32Program(rgba, Kill::BeforeExport), LateKill, "a color target with several coverage samples", "a killing merge to a one-fragment target with several coverage samples");
}

void SampleMaskKillWhileCounting(AgcDriver::VulkanDevice& device, Block& block, const ColorTargetLayout& layout, const AgcDriver::Graphics::ColorTarget& color) {
    const std::array<float, 4> rgba{0.6f, 0.2f, 0.8f, 0.4f};
    RefusedWhileCounting(device, block, layout, color, color, Float32Program(rgba, Kill::MaskExport), LateKill | 0x100u, "exports depth, stencil or coverage", "a killing merge whose pixel shader exports a sample mask");
}

void DiscardedCountStart(AgcDriver::VulkanDevice& device, Block& block, const ColorTargetLayout& layout, const AgcDriver::Graphics::ColorTarget& color) {
    const std::array<float, 4> rgba{0.6f, 0.2f, 0.8f, 0.4f};
    auto before = Fill(block, 901u);
    auto mask = DrawCase(device, color, 0x1u, 0xf000u, Float32Export, Float32Program(rgba, Kill::BeforeExport), {PositionInputs, LateKill});
    ExpectKilled(device, block, layout, before, Packed(rgba), mask, "a killing merge drawn before counting started");
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        auto& recorder = TestRecorder();
        recorder.CountSamples();
        AgcDriver::Graphics::Recorder::FailNextSubmitsForTest(1u);
        bool failed = false;
        try {
            recorder.Submit();
        } catch (const std::runtime_error&) {
            failed = true;
        }
        AgcDriver::Graphics::Recorder::FailNextSubmitsForTest(0u);
        Require(failed, "the batch that started counting was submitted past an injected failure");
    }
    device.WaitIdle();
    SampleMarks marks(device, false);
    Require(marks.Mark(), "the CPU sample total could not be read after the batch that started counting was discarded");
    before = Fill(block, 902u);
    mask = DrawCase(device, color, 0x1u, 0xf000u, Float32Export, Float32Program(rgba, Kill::BeforeExport), {PositionInputs, LateKill});
    Require(marks.Mark(), "the CPU sample total could not be read after a counted killing merge");
    ExpectKilled(device, block, layout, before, Packed(rgba), mask, "a killing merge drawn after the batch that started counting was discarded");
    const auto counts = marks.Counts();
    Require(counts.size() == 2u, "the CPU sample total was not read twice");
    Require(counts.front() == 0u, "the CPU sample total counted " + std::to_string(counts.front()) + " samples drawn before counting started, after the batch that reset the shader counter was discarded");
    const std::uint64_t expected = static_cast<std::uint64_t>(ScissorWidth) * Height / 2u;
    Require(counts.back() - counts.front() == expected, "a counted killing merge counted " + std::to_string(counts.back() - counts.front()) + " samples, expected " + std::to_string(expected) + ", after the batch that started counting was discarded");
}

alignas(256) constexpr std::array<std::uint32_t, 16> GuestVertexCode{
    0x7e000d05u, 0x080200f4u, 0x10020300u, 0x100202f4u, 0x060202f3u, 0x060400f3u, 0x10040500u, 0x060404f3u,
    0x7e060280u, 0x7e0802f2u, 0xf80008cfu, 0x04030201u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};
constexpr std::uint16_t GuestFill = 0u;
constexpr std::size_t GuestDumpBytes = 4096;
alignas(256) volatile std::uint32_t GuestDone = 0;

struct GuestHeader {
    Shader shader{};
    ShaderUserData userData{};
};

std::array<GuestHeader, 4> GuestHeaders{};
std::size_t guestHeaderCount = 0;

void RegisterGuestShader(std::span<const std::uint32_t> code, std::uint8_t type) {
    Require(guestHeaderCount < GuestHeaders.size(), "too many guest shaders");
    auto& header = GuestHeaders[guestHeaderCount++];
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18u;
    header.shader.header_size = sizeof(GuestHeader);
    header.shader.shader_size = static_cast<std::uint32_t>(code.size_bytes());
    header.shader.code = code.data();
    header.shader.type = type;
    header.shader.user_data = &header.userData;
    AgcDriverRegisterShader_nid_postfix(&header.shader);
}

void AppendPacket(std::vector<std::uint32_t>& commands, std::uint32_t opcode, std::initializer_list<std::uint32_t> payload) {
    commands.push_back(0xc0000000u | (static_cast<std::uint32_t>(payload.size() - 1) << 16u) | (opcode << 8u));
    commands.insert(commands.end(), payload);
}

void AppendDump(std::vector<std::uint32_t>& commands, std::uint64_t address) {
    AppendPacket(commands, 0x46, {0x139u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u)});
}

std::uint64_t GuestCountedDraw(const Block& target, Block& dumps, std::size_t dumpOffset, std::uint32_t targetMask, std::uint32_t shaderControl, std::uint32_t inputs, std::span<const std::uint32_t> pixelCode, bool counted = true) {
    RegisterGuestShader(pixelCode, 1);
    const auto vertex = reinterpret_cast<std::uintptr_t>(GuestVertexCode.data());
    const auto pixel = reinterpret_cast<std::uintptr_t>(pixelCode.data());
    const auto color = target.Address();
    const auto slots = dumps.Address() + dumpOffset;
    std::memset(dumps.data + dumpOffset, 0, GuestDumpBytes);
    const std::uint32_t scissor = ScissorWidth | (Height << 16u);
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> context{
        {0x001, 0x11000100u}, {0x2d5, 0x2000},
        {0x1b6, 0}, {0x207, 0}, {0x200, 0}, {0x203, 0x800u | shaderControl}, {0x1b3, inputs}, {0x1b4, inputs},
        {0x2dc, 0xaa00}, {0x2f8, 0}, {0x292, 2}, {0x293, 0},
        {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa},
        {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
        {0x206, 0x43f}, {0x204, 0x80000}, {0x205, 0x240},
        {0x8e, targetMask}, {0x8f, 0xf}, {0x202, 0xcc0010},
        {0x1c4, 0}, {0x1c5, Float32Export}, {0x1c3, 4}, {0x1e0, 0},
        {0x318, static_cast<std::uint32_t>(color >> 8u)}, {0x390, static_cast<std::uint32_t>(color >> 40u)},
        {0x31b, 0}, {0x31c, Unorm4_4_4_4Info}, {0x31d, 0}, {0x3b0, ((Width - 1u) << 14u) | (Height - 1u)}, {0x3b8, TiledAttrib3},
        {0xc, 0}, {0xd, scissor},
        {0x81, 0x80000000}, {0x82, scissor},
        {0x90, 0x80000000}, {0x91, scissor},
        {0x94, 0x80000000}, {0x95, scissor},
        {0x10f, std::bit_cast<std::uint32_t>(static_cast<float>(ScissorWidth) / 2.0f)}, {0x110, std::bit_cast<std::uint32_t>(static_cast<float>(ScissorWidth) / 2.0f)},
        {0x111, std::bit_cast<std::uint32_t>(-static_cast<float>(Height) / 2.0f)}, {0x112, std::bit_cast<std::uint32_t>(static_cast<float>(Height) / 2.0f)},
        {0x113, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0},
        {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)},
        {0x2fe, 0}, {0x302, 0}, {0x306, 0}, {0x30a, 0},
    };
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> shader{
        {0xc8, static_cast<std::uint32_t>(vertex >> 8u)}, {0xc9, static_cast<std::uint32_t>(vertex >> 40u)}, {0x8b, 1u << 1u}, {0x8c, 0},
        {0x008, static_cast<std::uint32_t>(pixel >> 8u)}, {0x009, static_cast<std::uint32_t>(pixel >> 40u)}, {0x00b, 1u << 1u}, {0x00c, 0},
    };
    std::vector<std::uint32_t> commands;
    AppendPacket(commands, 0x79, {0x242, 4});
    for (const auto& [offset, value] : context) AppendPacket(commands, 0x69, {offset, value});
    for (const auto& [offset, value] : shader) AppendPacket(commands, 0x76, {offset, value});
    if (counted) AppendDump(commands, slots);
    AppendPacket(commands, 0x2d, {3, 2});
    if (counted) AppendDump(commands, slots + 8u);
    const auto done = reinterpret_cast<std::uintptr_t>(&GuestDone);
    GuestDone = 0;
    AppendPacket(commands, 0x37, {0x00100200u, static_cast<std::uint32_t>(done), static_cast<std::uint32_t>(done >> 32u), 1u});
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "the guest submission failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(GuestDone == 1, "the guest submission did not finish");
    if (!counted) return 0;
    AgcDriver::GuestMemory::FlushGpuWrites(slots, GuestDumpBytes);
    std::array<std::uint64_t, 2> counts{};
    AgcDriver::GuestMemory::Read(slots, std::as_writable_bytes(std::span(counts)), 8);
    Require((counts[0] & SampleReady) != 0 && (counts[1] & SampleReady) != 0, "an occlusion counter dump around the guest draw has no ready bit");
    Require((counts[1] & ~SampleReady) >= (counts[0] & ~SampleReady), "the occlusion counter went backwards over the guest draw");
    return (counts[1] & ~SampleReady) - (counts[0] & ~SampleReady);
}

std::vector<bool> GuestCoverage(const Block& target, const ColorTargetLayout& layout, bool checkerboard, const std::string& what) {
    AgcDriver::Graphics::StorageTexture::FlushPending(target.Address(), target.bytes, nullptr, "test guest read-back");
    AgcDriver::GuestMemory::FlushGpuWrites(target.Address(), target.bytes);
    std::vector<std::uint16_t> stored(target.bytes / 2u);
    AgcDriver::GuestMemory::Read(target.Address(), std::as_writable_bytes(std::span(stored)), 1);
    std::optional<std::uint16_t> written;
    std::vector<bool> covered(static_cast<std::size_t>(Width) * Height, false);
    std::uint64_t pixels = 0;
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto word = stored[layout.Offset(x, y) / 2u];
            if (word == GuestFill) continue;
            const bool may = x < ScissorWidth && (!checkerboard || ((x ^ y) & 1u) == 0u);
            if (!written) written = word;
            if (may && word == *written) {
                covered[static_cast<std::size_t>(y) * Width + x] = true;
                ++pixels;
                continue;
            }
            char detail[192];
            std::snprintf(detail, sizeof(detail), ": pixel (%u, %u) holds 0x%04x, expected the fill 0x%04x%s", x, y, word, GuestFill, may ? " or the word the draw wrote elsewhere" : "");
            throw std::runtime_error(what + detail);
        }
    }
    Require(pixels != 0, what + " wrote no pixel");
    return covered;
}

std::uint64_t CoveredPixels(const std::vector<bool>& covered) {
    return static_cast<std::uint64_t>(std::ranges::count(covered, true));
}

int GuestCounted(bool verifyReplay) {
    using namespace AgcDriver::Graphics;
    bool interlock = false;
    bool sampleCounter = false;
    bool precise = false;
    {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        interlock = TargetHasCapability(device->Target(), spv::CapabilityFragmentShaderPixelInterlockEXT) && TargetHasCapability(device->Target(), spv::CapabilityStorageImageReadWithoutFormat);
        sampleCounter = device->graphicsContext().bufferDeviceAddress;
        precise = device->graphicsContext().occlusionQueryPrecise;
    }
    if (!interlock) {
        std::puts("pipeline retranslation fixture lacks pixel interlock or formatless storage image reads");
        return VulkanTestSkipped;
    }
    if (!sampleCounter) {
        std::puts("pipeline retranslation fixture lacks bufferDeviceAddress, which the shader sample counter and the GPU occlusion counter need");
        return VulkanTestSkipped;
    }
    RegisterGuestShader(GuestVertexCode, 2);
    if (verifyReplay) {
        AgcDriverWaitForPipelineJournal_nid_postfix();
        const auto replay = PipelineJournalTotals();
        Require(replay.loadedRecipes == 3 && replay.replayedGraphics == 3 &&
                    replay.replayFailed == 0 && replay.replayRejected == 0,
                "the live device did not build all three retranslated pipelines at boot");
    }
    const auto pipelinesBefore = PipelineStoreTotals();
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 2);
    {
        Block dumps(BlockBytes);
        Block control(layout.Bytes());
        Block merged(layout.Bytes());
        Block uncounted(layout.Bytes());
        const std::vector<std::uint16_t> filled(control.bytes / 2u, GuestFill);
        std::memcpy(control.data, filled.data(), control.bytes);
        std::memcpy(merged.data, filled.data(), merged.bytes);
        std::memcpy(uncounted.data, filled.data(), uncounted.bytes);
        const std::array<float, 4> full{0.1f, 0.7f, 0.9f, 0.3f};
        const auto controlCounted = GuestCountedDraw(control, dumps, 0, 0xfu, 0u, 0u, Float32Program(full));
        const auto controlCoverage = GuestCoverage(control, layout, false, "the guest full write");
        const auto controlWritten = CoveredPixels(controlCoverage);
        std::printf("guest counted: a full write wrote %llu pixels and counted %llu samples (hardware intervals %s)\n", static_cast<unsigned long long>(controlWritten), static_cast<unsigned long long>(controlCounted), precise ? "exact" : "nonzero");
        Require(precise ? controlCounted == controlWritten : controlCounted != 0u, "the guest full write counted " + std::to_string(controlCounted) + " samples for " + std::to_string(controlWritten) + " written pixels");
        const std::array<float, 4> wide{0.6f, 0.2f, 0.8f, 0.4f};
        const auto counted = GuestCountedDraw(merged, dumps, GuestDumpBytes, 0x7u, LateKill, PositionInputs, Float32Program(wide, Kill::BeforeExport));
        const auto survivorCoverage = GuestCoverage(merged, layout, true, "the guest killing X, Y and Z merge");
        std::uint64_t expectedSurvivors = 0;
        for (std::uint32_t y = 0; y < Height; ++y) {
            for (std::uint32_t x = 0; x < Width; ++x) {
                const auto pixel = static_cast<std::size_t>(y) * Width + x;
                const bool survives = controlCoverage[pixel] && ((x ^ y) & 1u) == 0u;
                if (survives) ++expectedSurvivors;
                if (survivorCoverage[pixel] == survives) continue;
                char detail[160];
                std::snprintf(detail, sizeof(detail), ": pixel (%u, %u) is %s by the full write and %s by the checkerboard kill, but the merge %s it", x, y, controlCoverage[pixel] ? "covered" : "not covered", ((x ^ y) & 1u) == 0u ? "kept" : "killed", survives ? "did not write" : "wrote");
                throw std::runtime_error(std::string("the guest killing X, Y and Z merge") + detail);
            }
        }
        std::printf("guest counted: a killing X, Y and Z merge kept %llu pixels and counted %llu samples\n", static_cast<unsigned long long>(expectedSurvivors), static_cast<unsigned long long>(counted));
        Require(counted == expectedSurvivors, "the guest killing X, Y and Z merge counted " + std::to_string(counted) + " samples for " + std::to_string(expectedSurvivors) + " pixels that the full write covers and the checkerboard keeps");
        static_cast<void>(GuestCountedDraw(uncounted, dumps, 0, 0x7u, 0u, 0u, Float32Program(wide), false));
        const auto mergedCoverage = GuestCoverage(uncounted, layout, false, "the guest X, Y and Z merge without a kill");
        std::printf("guest counted: an X, Y and Z merge without a kill wrote %llu pixels\n", static_cast<unsigned long long>(CoveredPixels(mergedCoverage)));
        Require(mergedCoverage == controlCoverage, "the guest X, Y and Z merge without a kill wrote " + std::to_string(CoveredPixels(mergedCoverage)) + " pixels, not exactly the " + std::to_string(controlWritten) + " pixels of the full write");
    }
    if (verifyReplay) {
        const auto drawn = PipelineStoreTotals();
        Require(drawn.hits == pipelinesBefore.hits + 3 && drawn.misses == pipelinesBefore.misses &&
                    drawn.uncached == pipelinesBefore.uncached,
                "the first three draws did not reuse the pipelines built at boot");
        std::puts("boot replay built three pipelines and all three first draws reused them");
    }
    AgcDriverShutdown_nid_postfix();
    std::puts("4_4_4_4 unorm partial write test passed with a guest killing merge counted through occlusion counter dumps");
    return 0;
}

}

void SplitCountRefusal(AgcDriver::VulkanDevice& device) {
    using namespace AgcDriver::Graphics;
    State state{};
    state.colors.resize(1);
    state.colors.front().componentMapping = 0xecu;
    state.blends.resize(1);
    state.blends.front().blendEnable = VK_TRUE;
    state.blends.front().srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    Require(SplitsAlternateAlpha(state), "the counter fixture did not select the split second color channel");
    ShaderRecompiler::RecompileResult pixel;
    pixel.specialization.push_back({ShaderRecompiler::PipelineSpecialization::SampleCounterBase, 0u});
    const std::array shaders{CompiledShader{ShaderRecompiler::ShaderStage::Fragment, &pixel, 0u}};
    try {
        Pipeline pipeline(device.graphicsContext(), state, {}, PipelineSetLayouts{}, shaders);
    } catch (const std::runtime_error& error) {
        Require(std::string_view(error.what()).find("shader sample counting with a split second color channel") != std::string_view::npos, error.what());
        return;
    }
    throw std::runtime_error("a split second color channel accepted a sample-counting fragment shader");
}

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::strcmp(argv[1], "guest-counted") == 0) return GuestCounted(false);
        if (argc == 2 && std::strcmp(argv[1], "verify-counted-replay") == 0) return GuestCounted(true);
        const bool discardedStart = argc > 1 && std::strcmp(argv[1], "discarded-start") == 0;
        const bool withoutGpuCounter = argc > 1 && std::strcmp(argv[1], "no-gpu-counter") == 0;
        const bool multisampledKill = argc > 1 && std::strcmp(argv[1], "multisampled-kill") == 0;
        const bool coverageKill = argc > 1 && std::strcmp(argv[1], "coverage-kill") == 0;
        const bool maskKill = argc > 1 && std::strcmp(argv[1], "sample-mask-kill") == 0;
        if (withoutGpuCounter) AgcDriver::Graphics::Recorder::RefuseGpuSampleCounterForTest(true);
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!TargetHasCapability(device->Target(), spv::CapabilityFragmentShaderPixelInterlockEXT)) {
            std::puts("skipped, the device lacks fragmentShaderPixelInterlock");
            return VulkanTestSkipped;
        }
        if (!TargetHasCapability(device->Target(), spv::CapabilityStorageImageReadWithoutFormat)) {
            std::puts("skipped, the device lacks shaderStorageImageReadWithoutFormat");
            return VulkanTestSkipped;
        }
        const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 2);
        Block block(layout.Bytes());
        Block countedDepth(static_cast<std::size_t>(Width) * Height * 4u);
        const auto color = DecodeTarget(block, 2u);
        if (withoutGpuCounter) {
            WithoutGpuCounter(*device, block, layout, color);
            std::puts("4_4_4_4 unorm partial write test passed without the GPU occlusion counter: a killing merge drawn before counting is not counted, and one drawn while counting is refused");
            return 0;
        }
        if (coverageKill) {
            CoverageSamplesKillWhileCounting(*device, block, layout, color);
            std::puts("4_4_4_4 unorm partial write test passed with a killing merge to a target with several coverage samples: it is refused while counting, and a plain one after it counts its samples");
            return 0;
        }
        if (maskKill) {
            SampleMaskKillWhileCounting(*device, block, layout, color);
            std::puts("4_4_4_4 unorm partial write test passed with a killing merge that exports a sample mask: the shader is refused when it is compiled, and a plain one after it counts its samples");
            return 0;
        }
        if (multisampledKill) {
            MultisampledKillWhileCounting(*device, block, layout, color);
            std::puts("4_4_4_4 unorm partial write test passed with a multisampled killing merge while counting: it is refused before it is counted, and a single-sample one after it counts its samples");
            return 0;
        }
        if (discardedStart) {
            DiscardedCountStart(*device, block, layout, color);
            std::puts("4_4_4_4 unorm partial write test passed with the batch that started counting discarded: samples drawn before counting never count, and a counted killing merge after it does");
            return 0;
        }
        BlendedWrites(*device, block, layout);
        Require(AgcDriver::Graphics::PackedWriteMask(color.componentMapping, 1u) == 0xf000u && AgcDriver::Graphics::PackedWriteMask(color.componentMapping, 8u) == 0x000fu && AgcDriver::Graphics::PackedWriteMask(color.componentMapping, 5u) == 0xf0f0u, "the export components did not map to the guest nibbles (X in 15..12, W in 3..0)");
        const std::array<Case, 9> cases{{
            {0x1u, 0xf000u, {1.0f, 0.0f, 0.0f, 0.0f}},
            {0x1u, 0xf000u, {7.0f / 15.0f, 1.0f, 1.0f, 1.0f}},
            {0x5u, 0xf0f0u, {0.2f, 0.4f, 0.6f, 0.8f}},
            {0x2u, 0x0f00u, {0.0f, 2.0f / 15.0f, 1.0f, 1.0f}},
            {0x8u, 0x000fu, {1.0f, 1.0f, 1.0f, 11.0f / 15.0f}},
            {0x6u, 0x0ff0u, {0.0f, 0.0f, 0.0f, 0.0f}},
            {0xeu, 0x0fffu, {0.0f, 1.0f, 0.5f, 0.25f}},
            {0xfu, 0xffffu, {0.1f, 0.7f, 0.9f, 0.3f}},
            {0x1u, 0xf000u, {0.0f, 0.0f, 0.0f, 0.0f}},
        }};
        const std::array<std::uint16_t, 9> goldens{0xf000u, 0x7fffu, 0x369cu, 0x02ffu, 0xfffbu, 0x0000u, 0x0f84u, 0x2ad5u, 0x0000u};
        auto before = Fill(block, 0);
        for (std::size_t index = 0; index < cases.size(); ++index) {
            const auto& [mask, wordMask, rgba] = cases[index];
            DrawCase(*device, color, mask, wordMask, Float32Export, Float32Program(rgba));
            ExpectSurface(*device, block, layout, before, goldens[index], wordMask, "a 32_ABGR " + Describe(mask, rgba) + " into a tiled 4_4_4_4 unorm target");
            before = ReadBack(*device, block);
        }
        const auto truncating = DecodeTarget(block, 2u, true);
        const std::array<std::uint16_t, 9> truncatedGoldens{0xf000u, 0x7fffu, 0x369cu, 0x02ffu, 0xfffbu, 0x0000u, 0x0f73u, 0x1ad4u, 0x0000u};
        for (std::size_t index = 0; index < cases.size(); ++index) {
            const auto& [mask, wordMask, rgba] = cases[index];
            DrawCase(*device, truncating, mask, wordMask, Float32Export, Float32Program(rgba));
            ExpectSurface(*device, block, layout, before, truncatedGoldens[index], wordMask, "a 32_ABGR " + Describe(mask, rgba) + " into a tiled ROUND_MODE 1 4_4_4_4 unorm target");
            before = ReadBack(*device, block);
        }
        const std::array<float, 4> b{2.0f / 15.0f, 1.0f, 1.0f, 1.0f};
        const std::array<float, 4> c{0.6f, 0.2f, 0.8f, 0.4f};
        const std::array<float, 4> d{1.0f, 0.0f, 9.0f / 15.0f, 0.0f};
        const std::array<Case, 2> mergeThenFull{{{0x1u, 0xf000u, b}, {0xfu, 0xffffu, c}}};
        const std::array<Case, 2> fullThenMerge{{{0xfu, 0xffffu, c}, {0x1u, 0xf000u, b}}};
        const std::array<Case, 3> mergeThenMerge{{{0x1u, 0xf000u, b}, {0x4u, 0x00f0u, d}, {0x8u, 0x000fu, c}}};
        BackToBack(*device, block, layout, color, mergeThenFull, 11, "a merged X write followed at once by a full write");
        BackToBack(*device, block, layout, color, fullThenMerge, 12, "a full write followed at once by a merged X write");
        BackToBack(*device, block, layout, color, mergeThenMerge, 13, "merged X, Z and W writes drawn back to back");
        before = Fill(block, 77);
        const std::array<float, 4> halves{0.5f, 0.75f, 0.125f, 0.25f};
        const auto wordMask = DrawCase(*device, color, 0x9u, 0xf00fu, Float16Export, Float16Program(halves));
        ExpectSurface(*device, block, layout, before, Packed(halves), wordMask, "an FP16_ABGR " + Describe(0x9u, halves) + " into a tiled 4_4_4_4 unorm target");
        for (const auto kill : {Kill::BeforeExport, Kill::AfterExport}) {
            for (const auto& [mask, wordMask, rgba] : {Case{0x1u, 0xf000u, {0.6f, 0.2f, 0.8f, 0.4f}}, Case{0x6u, 0x0ff0u, {1.0f, 2.0f / 15.0f, 13.0f / 15.0f, 0.0f}}}) {
                before = Fill(block, 91u + mask);
                const auto killedMask = DrawCase(*device, color, mask, wordMask, Float32Export, Float32Program(rgba, kill), {PositionInputs, LateKill});
                ExpectKilled(*device, block, layout, before, Packed(rgba), killedMask, std::string(kill == Kill::BeforeExport ? "a late-test checkerboard kill before " : "a late-test checkerboard kill after ") + Describe(mask, rgba) + " into a tiled 4_4_4_4 unorm target");
            }
        }
        SameDrawOverdraw(*device, block, layout, color, 0.2f, 0.8f, 401u);
        SameDrawOverdraw(*device, block, layout, color, 0.8f, 0.2f, 402u);
        DepthRejection(*device, block, layout, color);
        SplitCountRefusal(*device);
        const auto dumped = CountedKill(*device, block, countedDepth, layout, color, true);
        const auto totalled = CountedKill(*device, block, countedDepth, layout, color, false);
        struct SwapCase {
            std::uint32_t swap;
            std::uint32_t redMask;
            std::uint32_t alphaMask;
            std::uint32_t packed;
        };
        const auto red = Float32Program({1.0f, 0.0f, 0.0f, 0.0f});
        const auto distinct = Float32Program({1.0f / 15.0f, 2.0f / 15.0f, 7.0f / 15.0f, 14.0f / 15.0f});
        const std::array<SwapCase, 3> swaps{{
            {1u, 0x0f00u, 0xf000u, 0xe127u},
            {0u, 0x000fu, 0xf000u, 0xe721u},
            {3u, 0x00f0u, 0x000fu, 0x721eu},
        }};
        for (const auto& [swap, redMask, alphaMask, packed] : swaps) {
            const auto target = DecodeTarget(block, swap);
            before = Fill(block, 601u + swap);
            DrawCase(*device, target, 1u, redMask, Float32Export, red);
            ExpectSurface(*device, block, layout, before, redMask, redMask, "a red-only 4_4_4_4 write with component swap " + std::to_string(swap));
            before = ReadBack(*device, block);
            const auto redAlphaMask = redMask | alphaMask;
            DrawCase(*device, target, 9u, redAlphaMask, Float32Export, distinct);
            ExpectSurface(*device, block, layout, before, packed, redAlphaMask, "a red-and-alpha 4_4_4_4 write with component swap " + std::to_string(swap));
        }
        std::printf("4_4_4_4 unorm partial write tests passed: %zu masked draws, 3 back-to-back sequences, 4 checkerboard-killing draws, 2 same-draw overdraws of 16 layers, a depth-rejected merge, %zu occlusion intervals around killing merges counted by GPU dumps and %zu by the CPU total (hardware intervals %s), into a %ux%u tiled target, the killed, rejected and unscissored pixels kept\n", cases.size() + 7u, dumped, totalled, device->graphicsContext().occlusionQueryPrecise ? "exact" : "nonzero", Width, Height);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
