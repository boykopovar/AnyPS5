#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MapImportGate.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderInputState.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "Recompiler.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "DepthFastClearHarness.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <array>
#include <atomic>
#include <chrono>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::ColorTargetLayout;
using AgcDriver::Graphics::ColorTileMode;
using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;
using Color = std::array<float, 4>;

constexpr std::uint32_t Width = 256;
constexpr std::uint32_t Height = 128;
constexpr std::uint32_t ScissorWidth = 128;
constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t Float16x4Info = 0x0730u;
constexpr std::uint32_t TiledAttrib3 = 0x4dc6c000u;
constexpr std::uint32_t Float32Export = 9;
constexpr std::uint32_t Float16Export = 4;
constexpr std::uint32_t Unorm16Export = 5;
constexpr std::uint32_t Snorm16Export = 6;

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};

constexpr std::array<std::array<float, 4>, 3> Triangle{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}
}};

constexpr std::array<Color, 4> Destinations{{
    {0.5f, 0.25f, 0.75f, 0.5f}, {1.0f, 0.0f, 0.125f, 0.25f}, {0.0625f, 0.875f, 0.5f, 1.0f}, {0.25f, 0.5f, 0.375f, 0.75f}
}};

alignas(256) std::array<std::array<std::uint32_t, 64>, 16> Programs{};
std::size_t programCount = 0;

std::uint16_t Half(float value) {
    Require(value == 0.0f || (value >= 0.0078125f && value <= 1.0f), "the test's half values are normal and at most 1");
    if (value == 0.0f) return 0;
    const auto bits = std::bit_cast<std::uint32_t>(value);
    Require((bits & 0x1fffu) == 0, "the test's half values are exact");
    return static_cast<std::uint16_t>(((((bits >> 23u) & 0xffu) - 112u) << 10u) | ((bits >> 13u) & 0x3ffu));
}

float FromHalf(std::uint16_t half) {
    const auto exponent = (half >> 10u) & 0x1fu;
    const auto mantissa = half & 0x3ffu;
    Require((half & 0x8000u) == 0 && exponent != 31u, "a blended texel is negative, infinite or NaN");
    return exponent == 0 ? std::ldexp(static_cast<float>(mantissa), -24) : std::ldexp(1.0f + static_cast<float>(mantissa) / 1024.0f, static_cast<int>(exponent) - 15);
}

std::uint32_t Packed16(float value, std::uint32_t exportFormat) {
    if (exportFormat == Float16Export) return Half(value);
    if (exportFormat == Unorm16Export) {
        Require(value >= 0.0f && value <= 1.0f, "the test's UNORM16 values are in [0, 1]");
        return static_cast<std::uint32_t>(std::lround(value * 65535.0f));
    }
    Require(exportFormat == Snorm16Export && value >= -1.0f && value <= 1.0f, "the test's SNORM16 values are in [-1, 1]");
    return static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lround(value * 32767.0f)));
}

std::span<const std::uint32_t> Program(const Color& color, std::uint32_t exportFormat, std::optional<std::uint32_t> sampleMask = std::nullopt, std::optional<std::uint16_t> packedAlpha = std::nullopt) {
    Require(programCount < Programs.size(), "too many test programs");
    auto& code = Programs[programCount++];
    std::size_t at = 0;
    const auto move = [&](std::uint32_t vgpr, std::uint32_t value) {
        code[at++] = 0x7e0002ffu | (vgpr << 17u);
        code[at++] = value;
    };
    if (sampleMask) {
        move(8, *sampleMask);
        code[at++] = 0xf8001084u;
        code[at++] = 0x00080000u;
    }
    if (exportFormat != Float32Export) {
        move(4, Packed16(color[0], exportFormat) | (Packed16(color[1], exportFormat) << 16u));
        move(5, Packed16(color[2], exportFormat) | ((packedAlpha ? *packedAlpha : Packed16(color[3], exportFormat)) << 16u));
        code[at++] = 0xf8001c0fu;
        code[at++] = 0x00000504u;
    } else {
        for (std::uint32_t channel = 0; channel < 4; ++channel) move(4 + channel, std::bit_cast<std::uint32_t>(color[channel]));
        code[at++] = 0xf800180fu;
        code[at++] = 0x07060504u;
    }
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

AgcDriver::Graphics::ColorTarget DecodeTargetInfo(std::uint64_t address, std::uint32_t samples, std::uint32_t info) {
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(address >> 8u);
    cx[0x31b] = 0;
    cx[0x31c] = info;
    const auto log2 = static_cast<std::uint32_t>(std::countr_zero(samples));
    cx[0x31d] = (log2 << 12u) | (log2 << 15u);
    cx[0x321] = 0;
    cx[0x3b0] = ((Width - 1u) << 14u) | (Height - 1u);
    cx[0x3b8] = TiledAttrib3;
    cx[0x390] = static_cast<std::uint32_t>(address >> 40u);
    return AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
}

AgcDriver::Graphics::ColorTarget DecodeTarget(std::uint64_t address, std::size_t bytes, std::uint32_t samples) {
    const auto color = DecodeTargetInfo(address, samples, Float16x4Info);
    Require(color.format == VK_FORMAT_R16G16B16A16_SFLOAT && color.elementBytes == 8 && color.samples == samples && color.bytes * samples == bytes, "the 16_16_16_16 float target did not decode as a 256x128 RGBA16F surface");
    return color;
}

AgcDriver::Graphics::ColorTarget DecodeTarget(const Block& block, std::uint32_t samples = 1) {
    return DecodeTarget(block.Address(), block.bytes, samples);
}

void Draw(AgcDriver::VulkanDevice& device, const AgcDriver::Graphics::ColorTarget& color, bool alphaToCoverage, std::uint32_t exportFormat, std::span<const std::uint32_t> pixelCode, bool dithered = false, bool sampleMaskExport = false, std::uint8_t ditheredSamples = 8, ShaderRecompiler::SingleSampleDither singleSample = ShaderRecompiler::SingleSampleDither::None, std::uint8_t pixelOrder = 0xe4) {
    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask = 0xf;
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
    state.blends = {blend};
    state.blend = blend;
    state.blendConstants = {};
    state.alphaToCoverage = alphaToCoverage;
    state.ditheredAlphaToCoverage = dithered;
    state.ditheredAlphaSamples = ditheredSamples;
    state.singleSampleDither = singleSample;
    state.ditheredAlphaPixelOrder = pixelOrder;
    state.samples = color.samples;

    const auto codeAddress = reinterpret_cast<std::uintptr_t>(pixelCode.data());
    const AgcDriver::Registers context{{0x1b6, 0x8000}, {0x1b3, 0}, {0x1b4, 0}, {0x203, sampleMaskExport ? 0x100u : 0u}, {0x1c5, exportFormat}};
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{codeAddress, std::as_bytes(pixelCode)}}};
    auto prepared = AgcDriver::Graphics::DecodePixelStageInfo(context, {});
    prepared.alphaToCoverage = alphaToCoverage;
    prepared.ditheredAlphaToCoverage = dithered;
    prepared.ditheredAlphaSamples = ditheredSamples;
    prepared.singleSampleDither = singleSample;
    prepared.ditheredAlphaPixelOrder = pixelOrder;
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, codeAddress, pixelCode, 0, {}},
        {waveSize, 0, {}, std::nullopt, prepared, std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    const auto handle = ShaderRecompiler::PrepareShader(fragment);
    AgcDriver::DriverDetail::ShaderSnapshot snapshot{codeAddress, 0, 1, {pixelCode.begin(), pixelCode.end()}, {}};
    snapshot.prepared->entries.push_back({0, handle});
    fragment.shader.code = snapshot.code;
    fragment.context.pixel = AgcDriver::Graphics::DecodePixelStageInfo(context, AgcDriver::Graphics::ExportMappings(state));
    fragment.context.pixel->targetExportPacking = AgcDriver::Graphics::ExportPackings(state);
    fragment.context.pixel->alphaToCoverage = state.alphaToCoverage;
    fragment.context.pixel->ditheredAlphaToCoverage = state.ditheredAlphaToCoverage;
    fragment.context.pixel->ditheredAlphaSamples = state.ditheredAlphaSamples;
    fragment.context.pixel->singleSampleDither = state.singleSampleDither;
    fragment.context.pixel->ditheredAlphaPixelOrder = state.ditheredAlphaPixelOrder;
    const ShaderRecompiler::SrtRuntime runtime{};
    const auto materialize = [&](const ShaderRecompiler::RecompileRequest& request) {
        const auto invocation = AgcDriver::DriverDetail::InvocationFor(snapshot, 0, request);
        return invocation.Materialize(*invocation.Capture(runtime));
    };
    const auto pixelResult = materialize(fragment);
    Require(pixelResult->variantId == ShaderRecompiler::GetPreparedArtifact(*handle).variantId, "the draw did not use the registered pixel shader");
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertexResult, 0},
        {ShaderStage::Fragment, pixelResult.get(), PixelPushOffset(vertexPush, target)}
    }};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Triangle.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
}

alignas(256) std::array<std::array<std::uint32_t, 9>, 3> DepthOnlyPrograms{};

void DepthOnlyCoverage(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& harness, const Block& depth, float alpha, std::size_t slot, bool written, std::uint32_t enable = 0x3u, float fourth = 0.0f) {
    namespace Harness = DepthFastClearHarness;
    const Harness::Surface surface{depth.Address(), 0, 0, false, VK_FORMAT_D32_SFLOAT};
    auto& code = DepthOnlyPrograms[slot];
    code = {0x7e0802ffu, 0x3e800000u, 0x7e0a02ffu, std::bit_cast<std::uint32_t>(alpha), 0x7e0e02ffu, std::bit_cast<std::uint32_t>(fourth), 0xf8001800u | enable, 0x07060504u, 0xbf810000u};
    const std::span<const std::uint32_t> pixelCode(code.data(), 9);
    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.wave32 = true;
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    pixel.posX = true;
    pixel.posY = true;
    pixel.targetOutputMode[0] = 3;
    pixel.targetExportMapping.fill(0xe4u);
    pixel.alphaToCoverage = true;
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(pixelCode.data()), std::as_bytes(pixelCode)}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(pixelCode.data()), pixelCode, 0, {}},
        {32, 0, {}, std::nullopt, pixel, std::nullopt, pixelMemory},
        device.Target(),
        PixelPushLayout(harness.vertexPush, device.Target())
    };
    fragment.useCache = false;
    const auto pixelResult = ShaderRecompiler::Recompile(fragment);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &harness.vertex, 0},
        {ShaderStage::Fragment, &pixelResult, PixelPushOffset(harness.vertexPush, device.Target())}
    }};
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 32u, 32u, std::nullopt, std::nullopt};
    state.depth = AgcDriver::Graphics::DepthTarget{surface.depth, 0, {Harness::Width, Harness::Height}, VK_FORMAT_D32_SFLOAT, 1.0f, 0, 0, false};
    state.depthTest = true;
    state.depthWrite = true;
    state.depthCompare = VK_COMPARE_OP_ALWAYS;
    state.alphaToCoverage = true;
    state.renderExtent = {Harness::Width, Harness::Height};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(Harness::Height), static_cast<float>(Harness::Width), -static_cast<float>(Harness::Height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {Harness::Width, Harness::Height}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blendConstants = {};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Harness::Triangles().size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
    device.WaitIdle();
    const auto passed = Harness::Draw(device, harness, surface, {.depthCompare = VK_COMPARE_OP_LESS});
    char detail[160];
    std::snprintf(detail, sizeof(detail), "a depth-only draw with alpha-to-coverage and a 32_AR alpha of %.2f (export mask 0x%x, fourth channel %.2f) left %u of %u pixels at the cleared depth", alpha, enable, fourth, passed, Harness::Covered);
    Require(passed == (written ? 0u : Harness::Covered), detail);
}

std::vector<std::uint16_t> ReadBack(AgcDriver::VulkanDevice& device, const Block& block) {
    AgcDriver::Graphics::StorageTexture::FlushPending(block.Address(), block.bytes, nullptr, "test read-back");
    device.WaitIdle();
    std::vector<std::uint16_t> stored(block.bytes / 2u);
    AgcDriver::GuestMemory::Read(block.Address(), std::as_writable_bytes(std::span(stored)), 1);
    return stored;
}

std::vector<std::uint16_t> Fill(Block& block, const ColorTargetLayout& layout) {
    std::vector<std::uint16_t> halves(block.bytes / 2u);
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto& color = Destinations[(x + y) % Destinations.size()];
            const auto index = layout.Offset(x, y) / 2u;
            for (std::uint32_t channel = 0; channel < 4; ++channel) halves[index + channel] = Half(color[channel]);
        }
    }
    std::memcpy(block.data, halves.data(), block.bytes);
    return halves;
}

void Check(AgcDriver::VulkanDevice& device, const Block& block, const ColorTargetLayout& layout, const std::vector<std::uint16_t>& before, const std::function<Color(const Color&)>& expectedColor, const std::string& what) {
    const auto stored = ReadBack(device, block);
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto index = layout.Offset(x, y) / 2u;
            const auto expected = expectedColor(Destinations[(x + y) % Destinations.size()]);
            for (std::uint32_t channel = 0; channel < 3; ++channel) {
                const bool inside = x < ScissorWidth;
                const bool match = inside ? std::fabs(FromHalf(stored[index + channel]) - expected[channel]) <= 1.0f / 2048.0f : stored[index + channel] == before[index + channel];
                if (match) continue;
                char detail[160];
                std::snprintf(detail, sizeof(detail), ": channel %u of pixel (%u, %u) %s the scissor holds half 0x%04x, expected %.6g", channel, x, y, inside ? "inside" : "outside", stored[index + channel], inside ? expected[channel] : FromHalf(before[index + channel]));
                throw std::runtime_error(what + detail);
            }
        }
    }
}

void ExportAlphaCoverage(AgcDriver::VulkanDevice& device) {
    struct Target {
        const char* name;
        std::uint32_t info;
        std::uint8_t mapping;
        std::uint32_t elementBytes;
    };
    constexpr std::array<Target, 8> targets{{
        {"16_16_16_16 float ALT", 0x0f30u, 0xc6, 8}, {"16_16_16_16 float STD_REV", 0x1730u, 0x1b, 8}, {"16_16_16_16 float ALT_REV", 0x1f30u, 0x93, 8}, {"16_16 float ALT", 0x0f14u, 0xec, 4},
        {"16 float ALT_REV", 0x1f08u, 0xe7, 2}, {"11_11_10 float STD", 0x071cu, 0xe4, 4}, {"11_11_10 float STD_REV", 0x171cu, 0xc6, 4}, {"4_4_4_4 unorm STD_REV", 0x104cu, 0x1b, 2},
    }};
    for (const auto& target : targets) {
        const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, target.elementBytes);
        Block block(layout.Bytes());
        const auto color = DecodeTargetInfo(block.Address(), 1, target.info);
        Require(color.componentMapping == target.mapping && color.elementBytes == target.elementBytes && color.bytes == block.bytes, std::string(target.name) + " did not decode with its component order");
        for (const auto exportFormat : {Float32Export, Float16Export}) {
            for (const bool covered : {true, false}) {
                const Color source = covered ? Color{0.25f, 0.25f, 0.25f, 0.75f} : Color{0.75f, 0.75f, 0.75f, 0.25f};
                const auto render = [&](bool alphaToCoverage) {
                    std::memset(block.data, 0x35, block.bytes);
                    Draw(device, color, alphaToCoverage, exportFormat, Program(source, exportFormat));
                    programCount = 0;
                    return ReadBack(device, block);
                };
                const auto opaque = render(false);
                const auto tested = render(true);
                const std::vector<std::uint16_t> background(opaque.size(), 0x3535u);
                Require(opaque != background, std::string(target.name) + ": the draw without alpha-to-coverage wrote nothing");
                if (tested == (covered ? opaque : background)) continue;
                char detail[160];
                std::snprintf(detail, sizeof(detail), ": alpha-to-coverage with export format %u, alpha %.2f and color %.2f did not %s the pixels", exportFormat, source[3], source[0], covered ? "write" : "discard");
                throw std::runtime_error(target.name + std::string(detail));
            }
        }
    }
}

struct DitherCase {
    std::uint32_t bits;
    std::uint32_t format;
    std::array<std::uint32_t, 4> masks;
};

constexpr std::array<DitherCase, 44> SingleE701Cases{{
    {0x00000000u, Float16Export, {0u, 0u, 0u, 0u}},
    {0x00003000u, Float16Export, {0u, 0u, 0u, 0u}},
    {0x00003400u, Float16Export, {1u, 0u, 0u, 1u}},
    {0x00003600u, Float16Export, {1u, 0u, 0u, 1u}},
    {0x00003800u, Float16Export, {1u, 0u, 1u, 1u}},
    {0x00003900u, Float16Export, {1u, 0u, 1u, 1u}},
    {0x00003a00u, Float16Export, {1u, 1u, 1u, 1u}},
    {0x00003b00u, Float16Export, {1u, 1u, 1u, 1u}},
    {0x00003c00u, Float16Export, {1u, 1u, 1u, 1u}},
    {0x000033ffu, Float16Export, {0u, 0u, 0u, 0u}},
    {0x00003401u, Float16Export, {1u, 0u, 0u, 1u}},
    {0x000037ffu, Float16Export, {1u, 0u, 0u, 1u}},
    {0x00003801u, Float16Export, {1u, 0u, 1u, 1u}},
    {0x000039ffu, Float16Export, {1u, 0u, 1u, 1u}},
    {0x00003a01u, Float16Export, {1u, 1u, 1u, 1u}},
    {0x00008000u, Float16Export, {0u, 0u, 0u, 0u}},
    {0x0000bc00u, Float16Export, {0u, 0u, 0u, 0u}},
    {0x00004000u, Float16Export, {1u, 1u, 1u, 1u}},
    {0x0000fc00u, Float16Export, {0u, 0u, 0u, 0u}},
    {0x00007c00u, Float16Export, {1u, 1u, 1u, 1u}},
    {0x00000000u, Float32Export, {0u, 0u, 0u, 0u}},
    {0x3e000000u, Float32Export, {0u, 0u, 0u, 0u}},
    {0x3e800000u, Float32Export, {1u, 0u, 0u, 1u}},
    {0x3ec00000u, Float32Export, {1u, 0u, 0u, 1u}},
    {0x3f000000u, Float32Export, {1u, 0u, 1u, 1u}},
    {0x3f200000u, Float32Export, {1u, 0u, 1u, 1u}},
    {0x3f400000u, Float32Export, {1u, 1u, 1u, 1u}},
    {0x3f600000u, Float32Export, {1u, 1u, 1u, 1u}},
    {0x3f800000u, Float32Export, {1u, 1u, 1u, 1u}},
    {0x3e7fffffu, Float32Export, {0u, 0u, 0u, 0u}},
    {0x3e800001u, Float32Export, {1u, 0u, 0u, 1u}},
    {0x3effffffu, Float32Export, {1u, 0u, 0u, 1u}},
    {0x3f000001u, Float32Export, {1u, 0u, 1u, 1u}},
    {0x3f3fffffu, Float32Export, {1u, 0u, 1u, 1u}},
    {0x3f400001u, Float32Export, {1u, 1u, 1u, 1u}},
    {0x80000000u, Float32Export, {0u, 0u, 0u, 0u}},
    {0xbf800000u, Float32Export, {0u, 0u, 0u, 0u}},
    {0x40000000u, Float32Export, {1u, 1u, 1u, 1u}},
    {0xff800000u, Float32Export, {0u, 0u, 0u, 0u}},
    {0x7f800000u, Float32Export, {1u, 1u, 1u, 1u}},
    {0x7fc12345u, Float32Export, {0u, 0u, 0u, 0u}},
    {0xffc12345u, Float32Export, {0u, 0u, 0u, 0u}},
    {0x7f812345u, Float32Export, {0u, 0u, 0u, 0u}},
    {0xff812345u, Float32Export, {0u, 0u, 0u, 0u}},
}};

constexpr std::array<DitherCase, 48> SingleRoundedCases{{
    {0x00000000u, Float16Export, {0u, 0u, 0u, 0u}},
    {0x00003000u, Float16Export, {1u, 0u, 0u, 0u}},
    {0x00003400u, Float16Export, {1u, 0u, 0u, 0u}},
    {0x00003600u, Float16Export, {1u, 0u, 0u, 1u}},
    {0x00003800u, Float16Export, {1u, 0u, 0u, 1u}},
    {0x00003900u, Float16Export, {1u, 1u, 0u, 1u}},
    {0x00003a00u, Float16Export, {1u, 1u, 0u, 1u}},
    {0x00003b00u, Float16Export, {1u, 1u, 1u, 1u}},
    {0x00003c00u, Float16Export, {1u, 1u, 1u, 1u}},
    {0x00002fffu, Float16Export, {0u, 0u, 0u, 0u}},
    {0x00003001u, Float16Export, {1u, 0u, 0u, 0u}},
    {0x000035ffu, Float16Export, {1u, 0u, 0u, 0u}},
    {0x00003601u, Float16Export, {1u, 0u, 0u, 1u}},
    {0x000038ffu, Float16Export, {1u, 0u, 0u, 1u}},
    {0x00003901u, Float16Export, {1u, 1u, 0u, 1u}},
    {0x00003affu, Float16Export, {1u, 1u, 0u, 1u}},
    {0x00003b01u, Float16Export, {1u, 1u, 1u, 1u}},
    {0x00008000u, Float16Export, {0u, 0u, 0u, 0u}},
    {0x0000bc00u, Float16Export, {0u, 0u, 0u, 0u}},
    {0x00004000u, Float16Export, {1u, 1u, 1u, 1u}},
    {0x0000fc00u, Float16Export, {0u, 0u, 0u, 0u}},
    {0x00007c00u, Float16Export, {1u, 1u, 1u, 1u}},
    {0x00000000u, Float32Export, {0u, 0u, 0u, 0u}},
    {0x3e000000u, Float32Export, {1u, 0u, 0u, 0u}},
    {0x3e800000u, Float32Export, {1u, 0u, 0u, 0u}},
    {0x3ec00000u, Float32Export, {1u, 0u, 0u, 1u}},
    {0x3f000000u, Float32Export, {1u, 0u, 0u, 1u}},
    {0x3f200000u, Float32Export, {1u, 1u, 0u, 1u}},
    {0x3f400000u, Float32Export, {1u, 1u, 0u, 1u}},
    {0x3f600000u, Float32Export, {1u, 1u, 1u, 1u}},
    {0x3f800000u, Float32Export, {1u, 1u, 1u, 1u}},
    {0x3dffffffu, Float32Export, {0u, 0u, 0u, 0u}},
    {0x3e000001u, Float32Export, {1u, 0u, 0u, 0u}},
    {0x3ebfffffu, Float32Export, {1u, 0u, 0u, 0u}},
    {0x3ec00001u, Float32Export, {1u, 0u, 0u, 1u}},
    {0x3f1fffffu, Float32Export, {1u, 0u, 0u, 1u}},
    {0x3f200001u, Float32Export, {1u, 1u, 0u, 1u}},
    {0x3f5fffffu, Float32Export, {1u, 1u, 0u, 1u}},
    {0x3f600001u, Float32Export, {1u, 1u, 1u, 1u}},
    {0x80000000u, Float32Export, {0u, 0u, 0u, 0u}},
    {0xbf800000u, Float32Export, {0u, 0u, 0u, 0u}},
    {0x40000000u, Float32Export, {1u, 1u, 1u, 1u}},
    {0xff800000u, Float32Export, {0u, 0u, 0u, 0u}},
    {0x7f800000u, Float32Export, {1u, 1u, 1u, 1u}},
    {0x7fc12345u, Float32Export, {0u, 0u, 0u, 0u}},
    {0xffc12345u, Float32Export, {0u, 0u, 0u, 0u}},
    {0x7f812345u, Float32Export, {0u, 0u, 0u, 0u}},
    {0xff812345u, Float32Export, {0u, 0u, 0u, 0u}},
}};

std::uint32_t QuadOffset(std::uint32_t word, std::uint32_t x, std::uint32_t y) {
    return (word >> (8u + 2u * ((x & 1u) + 2u * (y & 1u)))) & 3u;
}

std::array<std::uint32_t, 2> MeasuredPixelWithOffset(std::uint32_t word, std::uint32_t x, std::uint32_t y) {
    for (std::uint32_t sy = 0; sy < 2u; ++sy) {
        for (std::uint32_t sx = 0; sx < 2u; ++sx) {
            if (QuadOffset(0x18701u, sx, sy) == QuadOffset(word, x, y)) return {sx, sy};
        }
    }
    throw std::runtime_error("no measured quad pixel has this offset");
}

void SingleSampleDitheredCoverage(AgcDriver::VulkanDevice& device, ShaderRecompiler::SingleSampleDither mode, std::uint32_t format, std::uint32_t word = 0x18701u, std::uint8_t order = 0xe4) {
    const auto cases = mode == ShaderRecompiler::SingleSampleDither::E701 ? std::span<const DitherCase>(SingleE701Cases) : std::span<const DitherCase>(SingleRoundedCases);
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 8);
    std::vector<std::unique_ptr<Block>> blocks;
    for (const auto& test : cases) {
        if (test.format != format) continue;
        blocks.push_back(std::make_unique<Block>(layout.Bytes()));
        auto& block = *blocks.back();
        std::memset(block.data, 0, block.bytes);
        const auto target = DecodeTarget(block);
        Draw(device, target, false, Float32Export, Program(Color{1, 0, 0, 1}, Float32Export));
        const auto alpha = format == Float32Export ? std::bit_cast<float>(test.bits) : 0.0f;
        const auto half = format == Float16Export ? std::optional<std::uint16_t>(static_cast<std::uint16_t>(test.bits)) : std::nullopt;
        Draw(device, target, true, format, Program(Color{0, 0, 0, alpha}, format, std::nullopt, half), true, false, 1u, mode, order);
        const auto stored = ReadBack(device, block);
        for (std::uint32_t y = 0; y < Height; ++y) {
            for (std::uint32_t x = 0; x < Width; ++x) {
                const auto source = mode == ShaderRecompiler::SingleSampleDither::E701 ? std::array{x & 1u, y & 1u} : MeasuredPixelWithOffset(word, x, y);
                const auto covered = test.masks[source[0] + 2u * source[1]];
                const auto expected = x < ScissorWidth ? 1.0f - static_cast<float>(covered) : 0.0f;
                const auto actual = FromHalf(stored[layout.Offset(x, y) / 2u]);
                if (actual == expected) continue;
                char detail[192];
                std::snprintf(detail, sizeof(detail), "single-sample dither %u export %u alpha0x%08x pixel(%u,%u): %.9g expected %.9g", static_cast<unsigned>(mode), format, test.bits, x, y, actual, expected);
                throw std::runtime_error(detail);
            }
        }
        programCount = 0;
    }
}

void DitheredCoverage(AgcDriver::VulkanDevice& device, std::uint32_t samples, std::span<const DitherCase> cases, std::uint32_t word = 0x18701u, std::uint8_t order = 0xe4) {
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 8);
    std::vector<std::unique_ptr<Block>> blocks;
    for (const auto& test : cases) {
        blocks.push_back(std::make_unique<Block>(layout.Bytes() * samples));
        auto& source = *blocks.back();
        std::memset(source.data, 0, source.bytes);
        const auto multisampled = DecodeTarget(source, samples);
        for (std::uint32_t sample = 0; sample < samples; ++sample) {
            const Color color{std::ldexp(1.0f, static_cast<int>(sample) - static_cast<int>(samples - 1u)), 0, 0, 1};
            Draw(device, multisampled, false, Float32Export, Program(color, Float32Export, 1u << sample), false, true);
        }
        const auto alpha = test.format == Float32Export ? std::bit_cast<float>(test.bits) : 0.0f;
        const Color color{0, 0, 0, alpha};
        const auto half = test.format == Float16Export ? std::optional<std::uint16_t>(static_cast<std::uint16_t>(test.bits)) : std::nullopt;
        Draw(device, multisampled, true, test.format, Program(color, test.format, std::nullopt, half), true, false, static_cast<std::uint8_t>(samples), ShaderRecompiler::SingleSampleDither::None, order);
        blocks.push_back(std::make_unique<Block>(layout.Bytes()));
        auto& resolved = *blocks.back();
        std::memset(resolved.data, 0, resolved.bytes);
        AgcDriver::Graphics::ColorMetadataPass pass{};
        pass.mode = AgcDriver::Graphics::ColorMetadataPass::Mode::Resolve;
        pass.source = multisampled;
        pass.targets = {DecodeTarget(resolved)};
        device.ColorMetadataPass(pass);
        const auto stored = ReadBack(device, resolved);
        for (std::uint32_t y = 0; y < Height; ++y) {
            for (std::uint32_t x = 0; x < Width; ++x) {
                const auto source = samples == 8u ? MeasuredPixelWithOffset(word, x, y) : std::array{x & 1u, y & 1u};
                const auto mask = test.masks[2u * source[0] + source[1]];
                const auto expected = x < ScissorWidth ? static_cast<float>((1u << samples) - 1u - mask) / static_cast<float>((1u << (samples - 1u)) * samples) : 0.0f;
                const auto actual = FromHalf(stored[layout.Offset(x, y) / 2u]);
                if (actual == expected) continue;
                char detail[192];
                std::snprintf(detail, sizeof(detail), "dithered coverage export %u alpha 0x%08x pixel (%u,%u): resolved %.9g, expected %.9g for mask0x%02x", test.format, test.bits, x, y, actual, expected, mask);
                throw std::runtime_error(detail);
            }
        }
        programCount = 0;
    }
    AgcDriver::Graphics::ClearMultisampleTargets(device.Device());
}

constexpr std::array<DitherCase, 36> EightSampleDitherCases{{
    {0x00000000u, 9u, {0x00u, 0x00u, 0x00u, 0x00u}},
    {0x80000000u, 9u, {0x00u, 0x00u, 0x00u, 0x00u}},
    {0x3c7fffffu, 9u, {0x00u, 0x00u, 0x00u, 0x00u}},
    {0x3c800000u, 9u, {0x10u, 0x00u, 0x00u, 0x00u}},
    {0x3c800001u, 9u, {0x10u, 0x00u, 0x00u, 0x00u}},
    {0x3cffffffu, 9u, {0x10u, 0x00u, 0x00u, 0x00u}},
    {0x3d000000u, 9u, {0x04u, 0x00u, 0x00u, 0x00u}},
    {0x3d000001u, 9u, {0x04u, 0x00u, 0x00u, 0x00u}},
    {0x3effffffu, 9u, {0x35u, 0x36u, 0x36u, 0x35u}},
    {0x3f000000u, 9u, {0x35u, 0x36u, 0x36u, 0x35u}},
    {0x3f000001u, 9u, {0x35u, 0x36u, 0x36u, 0x35u}},
    {0x3f77ffffu, 9u, {0xffu, 0xf7u, 0xffu, 0xffu}},
    {0x3f780000u, 9u, {0xffu, 0x7fu, 0xffu, 0xffu}},
    {0x3f780001u, 9u, {0xffu, 0x7fu, 0xffu, 0xffu}},
    {0x3f800000u, 9u, {0xffu, 0xffu, 0xffu, 0xffu}},
    {0x7f800000u, 9u, {0xffu, 0xffu, 0xffu, 0xffu}},
    {0xff800000u, 9u, {0x00u, 0x00u, 0x00u, 0x00u}},
    {0x7fc00000u, 9u, {0x00u, 0x00u, 0x00u, 0x00u}},
    {0x00000000u, 4u, {0x00u, 0x00u, 0x00u, 0x00u}},
    {0x00008000u, 4u, {0x00u, 0x00u, 0x00u, 0x00u}},
    {0x000023ffu, 4u, {0x00u, 0x00u, 0x00u, 0x00u}},
    {0x00002400u, 4u, {0x10u, 0x00u, 0x00u, 0x00u}},
    {0x00002401u, 4u, {0x10u, 0x00u, 0x00u, 0x00u}},
    {0x000027ffu, 4u, {0x10u, 0x00u, 0x00u, 0x00u}},
    {0x00002800u, 4u, {0x04u, 0x00u, 0x00u, 0x00u}},
    {0x00002801u, 4u, {0x04u, 0x00u, 0x00u, 0x00u}},
    {0x000037ffu, 4u, {0x35u, 0x36u, 0x36u, 0x35u}},
    {0x00003800u, 4u, {0x35u, 0x36u, 0x36u, 0x35u}},
    {0x00003801u, 4u, {0x35u, 0x36u, 0x36u, 0x35u}},
    {0x00003bbfu, 4u, {0xffu, 0xf7u, 0xffu, 0xffu}},
    {0x00003bc0u, 4u, {0xffu, 0x7fu, 0xffu, 0xffu}},
    {0x00003bc1u, 4u, {0xffu, 0x7fu, 0xffu, 0xffu}},
    {0x00003c00u, 4u, {0xffu, 0xffu, 0xffu, 0xffu}},
    {0x00007c00u, 4u, {0xffu, 0xffu, 0xffu, 0xffu}},
    {0x0000fc00u, 4u, {0x00u, 0x00u, 0x00u, 0x00u}},
    {0x00007e00u, 4u, {0x00u, 0x00u, 0x00u, 0x00u}},
}};

constexpr std::array<DitherCase, 56> TwoSampleDitherCases{{
    {0x00000000u, 9u, {0x00u, 0x00u, 0x00u, 0x00u}},
    {0x80000000u, 9u, {0x00u, 0x00u, 0x00u, 0x00u}},
    {0x3dffffffu, 9u, {0x00u, 0x00u, 0x00u, 0x00u}},
    {0x3e000000u, 9u, {0x02u, 0x00u, 0x00u, 0x02u}},
    {0x3e000001u, 9u, {0x02u, 0x00u, 0x00u, 0x02u}},
    {0x3e7fffffu, 9u, {0x02u, 0x00u, 0x00u, 0x02u}},
    {0x3e800000u, 9u, {0x01u, 0x02u, 0x00u, 0x01u}},
    {0x3e800001u, 9u, {0x01u, 0x02u, 0x00u, 0x01u}},
    {0x3ebfffffu, 9u, {0x01u, 0x02u, 0x00u, 0x01u}},
    {0x3ec00000u, 9u, {0x01u, 0x02u, 0x02u, 0x01u}},
    {0x3ec00001u, 9u, {0x01u, 0x02u, 0x02u, 0x01u}},
    {0x3effffffu, 9u, {0x01u, 0x02u, 0x02u, 0x01u}},
    {0x3f000000u, 9u, {0x01u, 0x01u, 0x02u, 0x01u}},
    {0x3f000001u, 9u, {0x01u, 0x01u, 0x02u, 0x01u}},
    {0x3f1fffffu, 9u, {0x01u, 0x01u, 0x02u, 0x01u}},
    {0x3f200000u, 9u, {0x03u, 0x01u, 0x02u, 0x03u}},
    {0x3f200001u, 9u, {0x03u, 0x01u, 0x02u, 0x03u}},
    {0x3f3fffffu, 9u, {0x03u, 0x01u, 0x02u, 0x03u}},
    {0x3f400000u, 9u, {0x03u, 0x03u, 0x01u, 0x03u}},
    {0x3f400001u, 9u, {0x03u, 0x03u, 0x01u, 0x03u}},
    {0x3f5fffffu, 9u, {0x03u, 0x03u, 0x01u, 0x03u}},
    {0x3f600000u, 9u, {0x03u, 0x03u, 0x03u, 0x03u}},
    {0x3f600001u, 9u, {0x03u, 0x03u, 0x03u, 0x03u}},
    {0x3f800000u, 9u, {0x03u, 0x03u, 0x03u, 0x03u}},
    {0x7f800000u, 9u, {0x03u, 0x03u, 0x03u, 0x03u}},
    {0xff800000u, 9u, {0x00u, 0x00u, 0x00u, 0x00u}},
    {0x7fc00000u, 9u, {0x00u, 0x00u, 0x00u, 0x00u}},
    {0x40000000u, 9u, {0x03u, 0x03u, 0x03u, 0x03u}},
    {0xbf800000u, 9u, {0x00u, 0x00u, 0x00u, 0x00u}},
    {0x00000000u, 4u, {0x00u, 0x00u, 0x00u, 0x00u}},
    {0x00008000u, 4u, {0x00u, 0x00u, 0x00u, 0x00u}},
    {0x00002fffu, 4u, {0x00u, 0x00u, 0x00u, 0x00u}},
    {0x00003000u, 4u, {0x02u, 0x00u, 0x00u, 0x02u}},
    {0x00003001u, 4u, {0x02u, 0x00u, 0x00u, 0x02u}},
    {0x000033ffu, 4u, {0x02u, 0x00u, 0x00u, 0x02u}},
    {0x00003400u, 4u, {0x01u, 0x02u, 0x00u, 0x01u}},
    {0x00003401u, 4u, {0x01u, 0x02u, 0x00u, 0x01u}},
    {0x000035ffu, 4u, {0x01u, 0x02u, 0x00u, 0x01u}},
    {0x00003600u, 4u, {0x01u, 0x02u, 0x02u, 0x01u}},
    {0x00003601u, 4u, {0x01u, 0x02u, 0x02u, 0x01u}},
    {0x000037ffu, 4u, {0x01u, 0x02u, 0x02u, 0x01u}},
    {0x00003800u, 4u, {0x01u, 0x01u, 0x02u, 0x01u}},
    {0x00003801u, 4u, {0x01u, 0x01u, 0x02u, 0x01u}},
    {0x000038ffu, 4u, {0x01u, 0x01u, 0x02u, 0x01u}},
    {0x00003900u, 4u, {0x03u, 0x01u, 0x02u, 0x03u}},
    {0x00003901u, 4u, {0x03u, 0x01u, 0x02u, 0x03u}},
    {0x000039ffu, 4u, {0x03u, 0x01u, 0x02u, 0x03u}},
    {0x00003a00u, 4u, {0x03u, 0x03u, 0x01u, 0x03u}},
    {0x00003a01u, 4u, {0x03u, 0x03u, 0x01u, 0x03u}},
    {0x00003affu, 4u, {0x03u, 0x03u, 0x01u, 0x03u}},
    {0x00003b00u, 4u, {0x03u, 0x03u, 0x03u, 0x03u}},
    {0x00003b01u, 4u, {0x03u, 0x03u, 0x03u, 0x03u}},
    {0x00003c00u, 4u, {0x03u, 0x03u, 0x03u, 0x03u}},
    {0x00007c00u, 4u, {0x03u, 0x03u, 0x03u, 0x03u}},
    {0x0000fc00u, 4u, {0x00u, 0x00u, 0x00u, 0x00u}},
    {0x00007e00u, 4u, {0x00u, 0x00u, 0x00u, 0x00u}},
}};

void SampleMaskExportCoverage(AgcDriver::VulkanDevice& device, std::uint32_t samples, std::span<const DitherCase> cases) {
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 8);
    const auto all = (1u << samples) - 1u;
    std::vector<DitherCase> undithered;
    for (const std::uint32_t bits : {0x3e800000u, 0x3f000000u, 0x3f400000u}) {
        const auto mask = std::bit_cast<float>(bits) < 0.5f ? 0u : all;
        undithered.push_back({bits, Float32Export, {mask, mask, mask, mask}});
    }
    std::vector<std::unique_ptr<Block>> blocks;
    for (const bool dithered : {true, false}) {
        for (const auto& test : dithered ? cases : std::span<const DitherCase>(undithered)) {
            for (const std::uint32_t exported : {0x00000001u, 0xaaaaaaaau, 0xffffff0fu}) {
                blocks.push_back(std::make_unique<Block>(layout.Bytes() * samples));
                auto& source = *blocks.back();
                std::memset(source.data, 0, source.bytes);
                const auto multisampled = DecodeTarget(source, samples);
                for (std::uint32_t sample = 0; sample < samples; ++sample) {
                    const Color reference{std::ldexp(1.0f, static_cast<int>(sample) - static_cast<int>(samples - 1u)), 0, 0, 1};
                    Draw(device, multisampled, false, Float32Export, Program(reference, Float32Export, 1u << sample), false, true);
                }
                const auto alpha = test.format == Float32Export ? std::bit_cast<float>(test.bits) : 0.0f;
                const Color color{0, 0, 0, alpha};
                const auto half = test.format == Float16Export ? std::optional<std::uint16_t>(static_cast<std::uint16_t>(test.bits)) : std::nullopt;
                const auto code = Program(color, test.format, exported, half);
                if (dithered) {
                    Draw(device, multisampled, true, test.format, code, true, true, static_cast<std::uint8_t>(samples));
                } else {
                    Draw(device, multisampled, true, test.format, code, false, true);
                }
                blocks.push_back(std::make_unique<Block>(layout.Bytes()));
                auto& resolved = *blocks.back();
                std::memset(resolved.data, 0, resolved.bytes);
                AgcDriver::Graphics::ColorMetadataPass pass{};
                pass.mode = AgcDriver::Graphics::ColorMetadataPass::Mode::Resolve;
                pass.source = multisampled;
                pass.targets = {DecodeTarget(resolved)};
                device.ColorMetadataPass(pass);
                const auto stored = ReadBack(device, resolved);
                for (std::uint32_t y = 0; y < Height; ++y) {
                    for (std::uint32_t x = 0; x < Width; ++x) {
                        const auto mask = test.masks[2u * (x & 1u) + (y & 1u)] & exported & all;
                        const auto expected = x < ScissorWidth ? static_cast<float>(all - mask) / static_cast<float>((1u << (samples - 1u)) * samples) : 0.0f;
                        const auto actual = FromHalf(stored[layout.Offset(x, y) / 2u]);
                        if (actual == expected) continue;
                        char detail[224];
                        std::snprintf(detail, sizeof(detail), "%s coverage export %u alpha 0x%08x with exported mask 0x%08x pixel (%u,%u): resolved %.9g, expected %.9g for mask 0x%02x", dithered ? "dithered" : "undithered", test.format, test.bits, exported, x, y, actual, expected, mask);
                        throw std::runtime_error(detail);
                    }
                }
                programCount = 0;
            }
        }
    }
    AgcDriver::Graphics::ClearMultisampleTargets(device.Device());
}

void DccSrgbClearTests(AgcDriver::VulkanDevice& device, std::uint32_t samples) {
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 4);
    const ColorTargetLayout allocation(Width, Height, ColorTileMode::RenderTarget, 8);
    std::vector<std::unique_ptr<Block>> blocks;
    struct ClearTargets {
        AgcDriver::VulkanDevice& device;
        ~ClearTargets() {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            device.SubmitRecorded(true);
            device.WaitIdle();
            AgcDriver::Graphics::ClearMultisampleTargets(device.Device());
            AgcDriver::Graphics::ClearCachedTextures(device.Device());
        }
    } clearTargets{device};
    const auto targetFor = [&](const Block& block, std::uint32_t count, VkFormat format) {
        auto target = DecodeTarget(block, count);
        target.format = format;
        target.elementBytes = 4;
        target.bytes = layout.Bytes();
        return target;
    };
    for (const auto format : {VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_B8G8R8A8_SRGB}) {
        for (const auto key : {0x00u, 0x40u, 0x80u, 0xc0u}) {
            for (const auto alphaOnMsb : {false, true}) {
                blocks.push_back(std::make_unique<Block>(allocation.Bytes() * samples));
                auto& source = *blocks.back();
                std::memset(source.data, 0x5a, source.bytes);
                blocks.push_back(std::make_unique<Block>(BlockBytes));
                auto& metadata = *blocks.back();
                std::memset(metadata.data, key, metadata.bytes);
                auto target = targetFor(source, samples, format);
                target.dccAddress = metadata.Address();
                target.dccPipeAligned = true;
                target.dccAlphaOnMsb = alphaOnMsb;
                Draw(device, target, false, Float32Export, Program(Color{0.25f, 0.5f, 0.75f, 0.125f}, Float32Export, 0u), false, true);
                blocks.push_back(std::make_unique<Block>(allocation.Bytes()));
                auto& resolved = *blocks.back();
                std::memset(resolved.data, 0xa5, resolved.bytes);
                AgcDriver::Graphics::ColorMetadataPass pass{};
                pass.mode = AgcDriver::Graphics::ColorMetadataPass::Mode::Resolve;
                pass.source = target;
                pass.targets = {targetFor(resolved, 1u, format)};
                device.ColorMetadataPass(pass);
                const auto stored = ReadBack(device, resolved);
                const auto bytes = std::as_bytes(std::span(stored));
                std::array<std::byte, 4> expected{};
                const auto keys = key == 0x00u ? AgcDriver::Graphics::DccKeys::Clear0000 : key == 0x40u ? AgcDriver::Graphics::DccKeys::Clear0001 : key == 0x80u ? AgcDriver::Graphics::DccKeys::Clear1110 : AgcDriver::Graphics::DccKeys::Clear1111;
                Require(AgcDriver::Graphics::FillDccClear(format, keys, alphaOnMsb, expected), "the sRGB DCC expected texel was not encoded");
                for (std::uint32_t y = 0; y < Height; ++y) {
                    for (std::uint32_t x = 0; x < Width; ++x) {
                        for (std::uint32_t channel = 0; channel < 4; ++channel) Require(bytes[layout.Offset(x, y) + channel] == expected[channel], "an sRGB DCC import or resolve changed an undrawn sample endpoint");
                    }
                }
            }
        }
    }
}

void Dcc565ClearTests(AgcDriver::VulkanDevice& device, std::uint32_t selectedSamples) {
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 2);
    constexpr std::uint32_t Color565Info = 0x9040u;
    std::vector<std::unique_ptr<Block>> blocks;
    struct ClearTargets {
        AgcDriver::VulkanDevice& device;
        ~ClearTargets() {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            device.SubmitRecorded(true);
            device.WaitIdle();
            AgcDriver::Graphics::ClearMultisampleTargets(device.Device());
            AgcDriver::Graphics::ClearCachedTextures(device.Device());
        }
    } clearTargets{device};
    for (const auto samples : {2u, 4u, 8u}) {
        if (selectedSamples != 0 && samples != selectedSamples) continue;
        for (const auto& [key, expected] : {std::pair{std::uint8_t{0x00}, std::uint16_t{0x0000u}}, std::pair{std::uint8_t{0xc0}, std::uint16_t{0xffffu}}}) {
            blocks.push_back(std::make_unique<Block>(layout.Bytes() * samples));
            auto& source = *blocks.back();
            std::memset(source.data, 0x5a, source.bytes);
            blocks.push_back(std::make_unique<Block>(BlockBytes));
            auto& metadata = *blocks.back();
            std::memset(metadata.data, key, metadata.bytes);
            auto target = DecodeTargetInfo(source.Address(), samples, Color565Info);
            target.dccAddress = metadata.Address();
            target.dccPipeAligned = true;
            Draw(device, target, false, Float32Export, Program(Color{0.25f, 0.5f, 0.75f, 0.125f}, Float32Export, 0u), false, true);
            blocks.push_back(std::make_unique<Block>(layout.Bytes()));
            auto& resolved = *blocks.back();
            std::memset(resolved.data, 0xa5, resolved.bytes);
            AgcDriver::Graphics::ColorMetadataPass pass{};
            pass.mode = AgcDriver::Graphics::ColorMetadataPass::Mode::Resolve;
            pass.source = target;
            pass.targets = {DecodeTargetInfo(resolved.Address(), 1u, Color565Info)};
            device.ColorMetadataPass(pass);
            const auto stored = ReadBack(device, resolved);
            for (std::uint32_t y = 0; y < Height; ++y) {
                for (std::uint32_t x = 0; x < Width; ++x) Require(stored[layout.Offset(x, y) / 2u] == expected, "a multisampled 5_6_5 DCC clear did not resolve to its clear color");
            }
            programCount = 0;
        }
    }
}

void DccFastClearTests(AgcDriver::VulkanDevice& device, std::uint32_t selectedSamples) {
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 8);
    const auto expectRange = [](std::string_view message, const char* plane, std::uint64_t address, std::size_t bytes, std::uint32_t samples) {
        char detail[160];
        std::snprintf(detail, sizeof(detail), "(%s range 0x%llx+0x%zx, %u samples)", plane, static_cast<unsigned long long>(address), bytes, samples);
        Require(message.find(detail) != std::string_view::npos, "a resident multisampled DCC refusal did not identify the affected plane, range and sample count");
    };
    std::vector<std::unique_ptr<Block>> blocks;
    struct ClearTargets {
        AgcDriver::VulkanDevice& device;
        ~ClearTargets() {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            device.SubmitRecorded(true);
            device.WaitIdle();
            AgcDriver::Graphics::ClearMultisampleTargets(device.Device());
            AgcDriver::Graphics::ClearCachedTextures(device.Device());
        }
    } clearTargets{device};
    for (const auto samples : {2u, 4u, 8u}) {
        if (selectedSamples != 0 && samples != selectedSamples) continue;
        for (const auto code : {0x00u, 0x20u, 0x40u, 0x80u, 0xc0u}) {
            for (const auto alphaOnMsb : {false, true}) {
                for (const auto cmaskMode : {0u, 0xccu, 0xffu}) {
                    blocks.push_back(std::make_unique<Block>(layout.Bytes() * samples));
                    auto& source = *blocks.back();
                    std::memset(source.data, 0, source.bytes);
                    blocks.push_back(std::make_unique<Block>(BlockBytes));
                    auto& metadata = *blocks.back();
                    std::memset(metadata.data, code, BlockBytes);
                    auto target = DecodeTarget(source, samples);
                    target.dccAddress = metadata.Address();
                    target.dccPipeAligned = true;
                    target.dccAlphaOnMsb = alphaOnMsb;
                    if (code == 0x20u) target.clearWords = {0x38003000u, 0x3c003a00u};
                    if (cmaskMode != 0) {
                        blocks.push_back(std::make_unique<Block>(BlockBytes));
                        auto& cmask = *blocks.back();
                        const auto expanded = samples == 2 ? 0xddu : samples == 4 ? 0xeeu : 0xffu;
                        std::memset(cmask.data, cmaskMode == 0xccu ? cmaskMode : expanded, BlockBytes);
                        target.cmaskAddress = cmask.Address();
                        target.cmaskBytes = AgcDriver::Graphics::CmaskBytes(Width, Height);
                        target.cmaskFastClear = true;
                    }
                    const bool colorOne = code == 0x80u || code == 0xc0u;
                    const bool alphaOne = code == 0x40u || code == 0xc0u;
                    Color initial{};
                    for (std::uint32_t channel = 0; channel < 4; ++channel) initial[channel] = channel == (alphaOnMsb ? 3u : 0u) ? static_cast<float>(alphaOne) : static_cast<float>(colorOne);
                    if (code == 0x20u) initial = {0.125f, 0.5f, 0.75f, 1.0f};
                    const Color written{0.25f, 0.25f, 0.25f, 0.25f};
                    const auto decompress = cmaskMode != 0 ? AgcDriver::Graphics::ColorMetadataPass::Mode::FmaskDecompress : AgcDriver::Graphics::ColorMetadataPass::Mode::DccDecompress;
                    device.ColorMetadataPass({decompress, {target}});
                    Draw(device, target, false, Float32Export, Program(written, Float32Export, 1u), false, true);
                    if (cmaskMode == 0) device.ColorMetadataPass({decompress, {target}});
                    if (cmaskMode != 0) {
                        auto recolored = target;
                        recolored.clearWords = {0x3c003c00u, 0x3c003c00u};
                        device.ColorMetadataPass({AgcDriver::Graphics::ColorMetadataPass::Mode::FmaskDecompress, {recolored}});
                    }
                    blocks.push_back(std::make_unique<Block>(layout.Bytes()));
                    auto& resolved = *blocks.back();
                    std::memset(resolved.data, 0, resolved.bytes);
                    AgcDriver::Graphics::ColorMetadataPass pass{};
                    pass.mode = AgcDriver::Graphics::ColorMetadataPass::Mode::Resolve;
                    pass.source = target;
                    pass.targets = {DecodeTarget(resolved)};
                    device.ColorMetadataPass(pass);
                    const auto stored = ReadBack(device, resolved);
                    for (std::uint32_t y = 0; y < Height; ++y) {
                        for (std::uint32_t x = 0; x < Width; ++x) {
                            for (std::uint32_t channel = 0; channel < 4; ++channel) {
                                const auto expected = x < ScissorWidth ? initial[channel] + (written[channel] - initial[channel]) / static_cast<float>(samples) : initial[channel];
                                const auto actual = FromHalf(stored[layout.Offset(x, y) / 2u + channel]);
                                Require(actual == expected, "multisampled DCC clear did not preserve undrawn samples, channels or scissor pixels");
                            }
                        }
                    }
                    if (code == 0 && !alphaOnMsb && cmaskMode == 0) {
                        const auto dccBytes = AgcDriver::Graphics::MultisampledDccBytes(target);
                        Require(dccBytes + 8u <= metadata.bytes, "the DCC fixture has no adjacent-page control");
                        const std::array<std::byte, 4> adjacent{std::byte{0x7b}, std::byte{0x7b}, std::byte{0x7b}, std::byte{0x7b}};
                        AgcDriver::GuestMemory::Write(metadata.Address() + dccBytes, adjacent);
                        device.ColorMetadataPass(pass);
                        Require(ReadBack(device, resolved) == stored, "an adjacent driver store changed the resident DCC target");
                        static_cast<volatile std::uint8_t*>(metadata.data)[dccBytes + 4u] = 0x7c;
                        AgcDriver::GuestMemory::CollectWritesUncached(metadata.Address() + dccBytes, 8u);
                        device.ColorMetadataPass(pass);
                        Require(ReadBack(device, resolved) == stored, "an adjacent CPU store changed the resident DCC target");
                        const std::array<std::byte, 1> same{std::byte{0}};
                        AgcDriver::GuestMemory::Write(metadata.Address(), same);
                        bool refused = false;
                        try {
                            device.ColorMetadataPass(pass);
                        } catch (const std::runtime_error& error) {
                            refused = std::string_view(error.what()).find("writes to a resident multisampled DCC") != std::string_view::npos;
                        }
                        Require(refused, "a same-value driver DCC store did not invalidate multisampled DCC residency");
                    }
                    if (code == 0 && alphaOnMsb && cmaskMode == 0) {
                        static_cast<volatile std::uint8_t*>(source.data)[0] = 0;
                        bool refused = false;
                        try {
                            device.ColorMetadataPass(pass);
                        } catch (const std::runtime_error& error) {
                            refused = std::string_view(error.what()).find("writes to a resident multisampled DCC") != std::string_view::npos;
                            if (refused) expectRange(error.what(), "color", source.Address(), AgcDriver::Graphics::MultisampledColorBytes(target), samples);
                        }
                        Require(refused, "a same-value CPU color store did not invalidate multisampled DCC residency");
                    }
                    if (code == 0x40u && alphaOnMsb && cmaskMode == 0) {
                        static_cast<volatile std::uint8_t*>(metadata.data)[0] = 0x40u;
                        bool refused = false;
                        try {
                            device.ColorMetadataPass(pass);
                        } catch (const std::runtime_error& error) {
                            refused = std::string_view(error.what()).find("writes to a resident multisampled DCC") != std::string_view::npos;
                            if (refused) expectRange(error.what(), "DCC", metadata.Address(), AgcDriver::Graphics::MultisampledDccBytes(target), samples);
                        }
                        Require(refused, "a same-value CPU DCC store did not invalidate multisampled DCC residency");
                    }
                    if (code == 0x40u && alphaOnMsb && cmaskMode == 0xccu) {
                        reinterpret_cast<volatile std::uint8_t*>(target.cmaskAddress)[0] = 0xccu;
                        bool refused = false;
                        try {
                            device.ColorMetadataPass(pass);
                        } catch (const std::runtime_error& error) {
                            refused = std::string_view(error.what()).find("writes to a resident multisampled DCC") != std::string_view::npos;
                            if (refused) expectRange(error.what(), "CMASK", target.cmaskAddress, target.cmaskBytes, samples);
                        }
                        Require(refused, "a same-value CPU CMASK store did not invalidate multisampled DCC residency");
                    }
                    if (code == 0xc0u && alphaOnMsb && cmaskMode == 0) {
                        AgcDriver::GuestMemory::Unwatch(metadata.Address(), 4096);
                        device.ColorMetadataPass(pass);
                        Require(ReadBack(device, resolved) == stored, "unchanged metadata leaving the watch changed the multisampled target");
                        static_cast<volatile std::uint8_t*>(metadata.data)[0] = 0xffu;
                        bool refused = false;
                        try {
                            device.ColorMetadataPass(pass);
                        } catch (const std::runtime_error& error) {
                            refused = std::string_view(error.what()).find("writes to a resident multisampled DCC") != std::string_view::npos;
                            if (refused) expectRange(error.what(), "DCC", metadata.Address(), AgcDriver::Graphics::MultisampledDccBytes(target), samples);
                        }
                        Require(refused, "a changed unwatched metadata range remained eligible for multisampled DCC reuse");
                    }
                    if (code == 0x80u && alphaOnMsb && cmaskMode == 0) {
                        {
                            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
                            device.SubmitRecorded(true);
                            device.WaitIdle();
                        }
                        {
                            GuestAllocations::Mutation mutation;
                            mutation.Remove(metadata.data);
                        }
                        {
                            GuestAllocations::Mutation mutation;
                            mutation.Add(metadata.data, metadata.bytes, true, true, true);
                        }
                        bool readRefused = false;
                        try {
                            AgcDriver::Graphics::RequireNoMultisampleTarget(source.Address(), source.bytes, "a CPU read");
                        } catch (const std::runtime_error&) {
                            readRefused = true;
                        }
                        Require(readRefused, "releasing DCC metadata removed the unpublished color read guard");
                        bool reuseRefused = false;
                        try {
                            device.ColorMetadataPass(pass);
                        } catch (const std::runtime_error& error) {
                            reuseRefused = std::string_view(error.what()).find("metadata was released") != std::string_view::npos;
                        }
                        Require(reuseRefused, "recreated DCC metadata reused a resident color target");
                    }
                    programCount = 0;
                }
            }
        }
    }
    for (const auto samples : {2u, 4u, 8u}) {
        if (selectedSamples != 0 && samples != selectedSamples) continue;
        blocks.push_back(std::make_unique<Block>(layout.Bytes() * samples));
        auto& source = *blocks.back();
        std::memset(source.data, 0, source.bytes);
        blocks.push_back(std::make_unique<Block>(BlockBytes));
        auto& metadata = *blocks.back();
        std::memset(metadata.data, 0, BlockBytes);
        auto first = DecodeTarget(source, samples);
        first.dccAddress = metadata.Address();
        first.dccPipeAligned = true;
        const Color written{0.25f, 0.25f, 0.25f, 0.25f};
        Draw(device, first, false, Float32Export, Program(written, Float32Export, 1u), false, true);
        const std::vector<std::byte> ones(AgcDriver::Graphics::MultisampledDccBytes(first), std::byte{0xc0});
        AgcDriver::GuestMemory::Write(metadata.Address(), ones);
        auto second = first;
        second.pipeBankXor = 0x4000u;
        Draw(device, second, false, Float32Export, Program(written, Float32Export, 1u), false, true);
        blocks.push_back(std::make_unique<Block>(layout.Bytes()));
        auto& resolved = *blocks.back();
        std::memset(resolved.data, 0, resolved.bytes);
        AgcDriver::Graphics::ColorMetadataPass pass{};
        pass.mode = AgcDriver::Graphics::ColorMetadataPass::Mode::Resolve;
        pass.source = second;
        pass.targets = {DecodeTarget(resolved)};
        device.ColorMetadataPass(pass);
        const auto stored = ReadBack(device, resolved);
        for (std::uint32_t y = 0; y < Height; ++y) {
            for (std::uint32_t x = 0; x < Width; ++x) {
                for (std::uint32_t channel = 0; channel < 4; ++channel) {
                    const auto expected = x < ScissorWidth ? 1.0f + (written[channel] - 1.0f) / static_cast<float>(samples) : 1.0f;
                    Require(FromHalf(stored[layout.Offset(x, y) / 2u + channel]) == expected, "a multisampled DCC target recreated with another pipe-bank XOR did not start from its new fast clear");
                }
            }
        }
        auto third = second;
        third.dccAlphaOnMsb = true;
        bool refused = false;
        try {
            Draw(device, third, false, Float32Export, Program(written, Float32Export, 1u), false, true);
        } catch (const std::runtime_error& error) {
            refused = std::string_view(error.what()).find("layout or metadata changed") != std::string_view::npos;
        }
        Require(refused, "a resident multisampled DCC target accepted a use with other DCC metadata");
        programCount = 0;
    }
    for (const auto samples : {2u, 4u, 8u}) {
        if (selectedSamples != 0 && samples != selectedSamples) continue;
        for (const auto mode : {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u}) {
            blocks.push_back(std::make_unique<Block>(layout.Bytes() * samples));
            auto& source = *blocks.back();
            std::memset(source.data, 0, source.bytes);
            blocks.push_back(std::make_unique<Block>(BlockBytes));
            auto& metadata = *blocks.back();
            std::memset(metadata.data, mode == 0 ? 0xff : 0, metadata.bytes);
            auto target = DecodeTarget(source, samples);
            target.dccAddress = metadata.Address();
            target.dccPipeAligned = true;
            std::string_view expected = "not a supported uniform fast clear";
            if (mode == 1) {
                metadata.data[0] = 0x40u;
                expected = "mixed multisampled DCC metadata";
            }
            if (mode == 2 || mode == 3 || mode == 7) {
                blocks.push_back(std::make_unique<Block>(BlockBytes));
                auto& cmask = *blocks.back();
                std::memset(cmask.data, mode == 2 ? 0 : 0xcc, cmask.bytes);
                if (mode == 3) cmask.data[0] = 0xdd;
                target.cmaskAddress = cmask.Address();
                target.cmaskBytes = AgcDriver::Graphics::CmaskBytes(Width, Height);
                target.cmaskFastClear = true;
                expected = "CMASK compression or register clear";
            }
            if (mode == 4) {
                AgcDriver::GuestMemory::Unwatch(metadata.Address(), 4096);
                expected = "initial multisampled DCC contents require watched";
            }
            if (mode == 5) {
                target.dccAddress = source.Address();
                expected = "overlapping multisampled DCC";
            }
            if (mode == 6) {
                target.dccAddress += 256u;
                expected = "metadata base alignment";
            }
            if (mode == 7) {
                target.dccControl = 0x80u;
                expected = "color transform, lossy mode";
            }
            bool refused = false;
            try {
                if (mode == 7) device.ColorMetadataPass({AgcDriver::Graphics::ColorMetadataPass::Mode::FmaskDecompress, {target}});
                else Draw(device, target, false, Float32Export, Program({0.25f, 0.25f, 0.25f, 0.25f}, Float32Export));
            } catch (const std::runtime_error& error) {
                refused = std::string_view(error.what()).find(expected) != std::string_view::npos;
            }
            Require(refused, "unsupported initial multisampled DCC contents were not refused explicitly");
            programCount = 0;
        }
    }
}

}

void DccRefillTests(AgcDriver::VulkanDevice& device, std::uint32_t selectedSamples) {
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 8);
    std::vector<std::unique_ptr<Block>> blocks;
    struct ClearTargets {
        AgcDriver::VulkanDevice& device;
        ~ClearTargets() {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            device.SubmitRecorded(true);
            device.WaitIdle();
            AgcDriver::Graphics::ClearMultisampleTargets(device.Device());
            AgcDriver::Graphics::ClearCachedTextures(device.Device());
        }
    } clearTargets{device};
#ifndef _WIN32
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const auto decided = AgcDriver::Graphics::PrepareImportWatch(context);
    struct Restore {
        const AgcDriver::Graphics::Context& context;
        AgcDriver::Graphics::ImportWatch decided;
        ~Restore() { AgcDriver::Graphics::SetImportWatch(context, decided); }
    } restore{context, decided};
#endif
    const auto fill = [](const Block& block, std::size_t bytes, std::uint32_t pattern) {
        for (std::size_t offset = 0; offset + sizeof(pattern) <= bytes; offset += sizeof(pattern)) std::memcpy(block.data + offset, &pattern, sizeof(pattern));
        AgcDriver::Graphics::NoteColorMetadataFill(block.Address(), bytes, pattern);
    };
    const Color written{0.25f, 0.25f, 0.25f, 0.25f};
    for (const auto samples : {2u, 4u, 8u}) {
        if (selectedSamples != 0 && samples != selectedSamples) continue;
        for (const auto mode : {0u, 1u, 2u, 3u, 4u, 5u, 6u}) {
            for (const auto cmasked : {false, true}) {
                for (const auto code : {0xc0u, 0x20u}) {
                    if (mode == 4 && !cmasked) continue;
                    if (code == 0x20u && (mode == 2 || mode == 3 || mode == 4)) continue;
                    const auto refill = code * 0x01010101u;
#ifdef _WIN32
                    if (mode == 6) continue;
#else
                    AgcDriver::Graphics::SetImportWatch(context, mode == 5 ? AgcDriver::Graphics::ImportWatch::Watch : mode == 6 ? AgcDriver::Graphics::ImportWatch::Unwatch : decided);
#endif
                    blocks.push_back(std::make_unique<Block>(layout.Bytes() * samples));
                    auto& source = *blocks.back();
                    std::memset(source.data, 0, source.bytes);
                    blocks.push_back(std::make_unique<Block>(BlockBytes));
                    auto& metadata = *blocks.back();
                    std::memset(metadata.data, 0, BlockBytes);
                    auto target = DecodeTarget(source, samples);
                    target.dccAddress = metadata.Address();
                    target.dccPipeAligned = true;
                    target.dccAlphaOnMsb = true;
                    if (code == 0x20u) target.clearWords = {0x38003000u, 0x3c003a00u};
                    const Color cleared = code == 0x20u ? Color{0.125f, 0.5f, 0.75f, 1.0f} : Color{1.0f, 1.0f, 1.0f, 1.0f};
                    Block* cmask = nullptr;
                    if (cmasked) {
                        blocks.push_back(std::make_unique<Block>(BlockBytes));
                        cmask = blocks.back().get();
                        std::memset(cmask->data, 0xcc, BlockBytes);
                        target.cmaskAddress = cmask->Address();
                        target.cmaskBytes = AgcDriver::Graphics::CmaskBytes(Width, Height);
                        target.cmaskFastClear = true;
                        device.ColorMetadataPass({AgcDriver::Graphics::ColorMetadataPass::Mode::FmaskDecompress, {target}});
                    }
                    Draw(device, target, false, Float32Export, Program(written, Float32Export, 1u), false, true);
                    const auto dccBytes = AgcDriver::Graphics::MultisampledDccBytes(target);
                    std::string_view expected;
                    bool rewatchable = false;
                    if (mode == 0) {
                        fill(metadata, dccBytes, refill);
                        if (cmask != nullptr) fill(*cmask, target.cmaskBytes, 0xccccccccu);
                    } else if (mode == 1) {
                        fill(metadata, dccBytes, refill);
                    } else if (mode >= 5) {
                        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
                        const auto record = [&](const Block& block, std::size_t bytes, std::uint32_t value) {
                            const std::array<std::uint32_t, 4> pattern{value, value, value, value};
                            Require(device.FillBuffer(block.Address(), bytes, pattern), "the metadata fill was not recorded on the GPU");
                            AgcDriver::Graphics::NoteColorMetadataFill(block.Address(), bytes, value);
                        };
                        record(metadata, dccBytes, refill);
                        if (cmask != nullptr) record(*cmask, target.cmaskBytes, 0xccccccccu);
                        const bool unwatched = !AgcDriver::GuestMemory::Watched(metadata.Address(), dccBytes) || (cmask != nullptr && !AgcDriver::GuestMemory::Watched(cmask->Address(), target.cmaskBytes));
#ifdef _WIN32
                        if (unwatched) expected = "requires watched guest memory";
                        rewatchable = unwatched;
#else
                        Require(unwatched == (mode == 6), "a GPU fill of multisampled DCC metadata did not take the write-watch mode of its host import");
#endif
                    } else if (mode == 2) {
                        fill(metadata, dccBytes / 2u, 0xc0c0c0c0u);
                        expected = "writes to a resident multisampled DCC";
                    } else if (mode == 3) {
                        fill(metadata, dccBytes, 0xffffffffu);
                        expected = "not a supported uniform fast clear";
                    } else {
                        fill(*cmask, target.cmaskBytes, 0xccccccccu);
                        expected = "writes to a resident multisampled DCC";
                    }
                    bool drawn = false;
                    if (!expected.empty()) {
                        bool refused = false;
                        try {
                            Draw(device, target, false, Float32Export, Program(written, Float32Export, 1u), false, true);
                            drawn = true;
                        } catch (const std::runtime_error& error) {
                            refused = std::string_view(error.what()).find(expected) != std::string_view::npos;
                        }
                        Require(refused || (drawn && rewatchable), "a write to resident multisampled DCC metadata that is not a full fast-clear fill was not refused");
                        if (refused) {
                            programCount = 0;
                            continue;
                        }
                    }
                    if (!drawn) Draw(device, target, false, Float32Export, Program(written, Float32Export, 1u), false, true);
                    blocks.push_back(std::make_unique<Block>(layout.Bytes()));
                    auto& resolved = *blocks.back();
                    std::memset(resolved.data, 0, resolved.bytes);
                    AgcDriver::Graphics::ColorMetadataPass pass{};
                    pass.mode = AgcDriver::Graphics::ColorMetadataPass::Mode::Resolve;
                    pass.source = target;
                    pass.targets = {DecodeTarget(resolved)};
                    device.ColorMetadataPass(pass);
                    const auto stored = ReadBack(device, resolved);
                    for (std::uint32_t y = 0; y < Height; ++y) {
                        for (std::uint32_t x = 0; x < Width; ++x) {
                            for (std::uint32_t channel = 0; channel < 4; ++channel) {
                                const auto expectedValue = x < ScissorWidth ? cleared[channel] + (written[channel] - cleared[channel]) / static_cast<float>(samples) : cleared[channel];
                                const auto actual = FromHalf(stored[layout.Offset(x, y) / 2u + channel]);
                                Require(actual == expectedValue, "a full DCC fast-clear fill of a resident multisampled target did not clear it to the new color before the next draw");
                            }
                        }
                    }
                    programCount = 0;
                }
            }
        }
    }
}

void DccQueuedWriteTests(AgcDriver::VulkanDevice& device, std::uint32_t selectedSamples) {
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 8);
    std::vector<std::unique_ptr<Block>> blocks;
    struct ClearTargets {
        AgcDriver::VulkanDevice& device;
        ~ClearTargets() {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            device.SubmitRecorded(true);
            device.WaitIdle();
            AgcDriver::Graphics::ClearMultisampleTargets(device.Device());
            AgcDriver::Graphics::ClearCachedTextures(device.Device());
        }
    } clearTargets{device};
    const auto allocate = [&](std::size_t bytes, int value) -> const Block& {
        blocks.push_back(std::make_unique<Block>(bytes));
        std::memset(blocks.back()->data, value, bytes);
        return *blocks.back();
    };
    const auto queueFill = [&](const Block& plane, std::uint32_t value) {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        const std::array<std::uint32_t, 4> pattern{value, value, value, value};
        Require(device.FillBuffer(plane.Address(), plane.bytes, pattern), "the fill of a multisampled DCC target's memory was not recorded on the GPU");
        const auto* recorder = AgcDriver::Graphics::Recorder::Active();
        Require(recorder != nullptr && recorder->PendingWriteOverlaps(plane.Address(), plane.bytes), "the fill of a multisampled DCC target's memory landed before the target was used");
    };
    const Color written{0.25f, 0.25f, 0.25f, 0.25f};
    for (const auto samples : {2u, 4u, 8u}) {
        if (selectedSamples != 0 && samples != selectedSamples) continue;
        for (const bool fmasked : {false, true}) {
            if (fmasked && samples == 4u) continue;
            const auto* queued = &allocate(layout.Bytes() * samples, 0);
            auto target = DecodeTarget(*queued, samples);
            target.dccAddress = allocate(BlockBytes, 0xc0).Address();
            target.dccPipeAligned = true;
            target.dccAlphaOnMsb = true;
            if (fmasked) {
                target.cmaskAddress = allocate(BlockBytes, 0xcc).Address();
                target.cmaskBytes = AgcDriver::Graphics::CmaskBytes(Width, Height);
                target.cmaskFastClear = true;
                queued = &allocate(samples == 8u ? 2u * BlockBytes : BlockBytes, 0);
                target.fmaskAddress = queued->Address();
            }
            constexpr std::uint32_t value = 0x11111111u;
            queueFill(*queued, value);
            if (fmasked) device.ColorMetadataPass({AgcDriver::Graphics::ColorMetadataPass::Mode::FmaskDecompress, {target}});
            Draw(device, target, false, Float32Export, Program(written, Float32Export, 1u), false, true);
            const auto& resolved = allocate(layout.Bytes(), 0);
            AgcDriver::Graphics::ColorMetadataPass pass{};
            pass.mode = AgcDriver::Graphics::ColorMetadataPass::Mode::Resolve;
            pass.source = target;
            pass.targets = {DecodeTarget(resolved)};
            device.ColorMetadataPass(pass);
            const auto stored = ReadBack(device, resolved);
            for (std::uint32_t y = 0; y < Height; ++y) {
                for (std::uint32_t x = 0; x < Width; ++x) {
                    for (std::uint32_t channel = 0; channel < 4; ++channel) {
                        const auto expected = x < ScissorWidth ? 1.0f + (written[channel] - 1.0f) / static_cast<float>(samples) : 1.0f;
                        Require(FromHalf(stored[layout.Offset(x, y) / 2u + channel]) == expected, "a multisampled DCC target over memory with a queued GPU write did not start from its clear color");
                    }
                }
            }
            for (std::size_t offset = 0; offset < queued->bytes; offset += sizeof(value)) Require(std::memcmp(queued->data + offset, &value, sizeof(value)) == 0, "a GPU write queued before a multisampled DCC target took its memory was lost");
            queueFill(*queued, 0x22222222u);
            bool refused = false;
            try {
                Draw(device, target, false, Float32Export, Program(written, Float32Export, 1u), false, true);
            } catch (const std::runtime_error& error) {
                refused = std::string_view(error.what()).find("writes to a resident") != std::string_view::npos;
            }
            Require(refused, "a GPU write queued over the memory of a resident multisampled DCC target was not refused");
            programCount = 0;
        }
    }
}

void DccReplacementTests(AgcDriver::VulkanDevice& device, std::uint32_t selectedSamples) {
#ifdef _WIN32
    static_cast<void>(device);
    static_cast<void>(selectedSamples);
    return;
#else
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 8);
    std::vector<std::unique_ptr<Block>> blocks;
    struct ClearTargets {
        AgcDriver::VulkanDevice& device;
        ~ClearTargets() {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            device.SubmitRecorded(true);
            device.WaitIdle();
            AgcDriver::Graphics::ClearMultisampleTargets(device.Device());
            AgcDriver::Graphics::ClearCachedTextures(device.Device());
        }
    } clearTargets{device};
    const Color written{0.25f, 0.25f, 0.25f, 0.25f};
    const auto fill = [](const Block& block, std::size_t bytes, std::uint32_t pattern) {
        for (std::size_t offset = 0; offset + sizeof(pattern) <= bytes; offset += sizeof(pattern)) std::memcpy(block.data + offset, &pattern, sizeof(pattern));
        AgcDriver::Graphics::NoteColorMetadataFill(block.Address(), bytes, pattern);
    };
    for (const auto samples : {2u, 4u, 8u}) {
        if (selectedSamples != 0 && samples != selectedSamples) continue;
        for (const auto mode : {0u, 1u, 2u}) {
            blocks.push_back(std::make_unique<Block>(layout.Bytes() * samples));
            auto& source = *blocks.back();
            std::memset(source.data, 0, source.bytes);
            blocks.push_back(std::make_unique<Block>(BlockBytes));
            auto& metadata = *blocks.back();
            std::memset(metadata.data, 0, BlockBytes);
            auto target = DecodeTarget(source, samples);
            target.dccAddress = metadata.Address();
            target.dccPipeAligned = true;
            target.dccAlphaOnMsb = true;
            const auto dccBytes = AgcDriver::Graphics::MultisampledDccBytes(target);
            Draw(device, target, false, Float32Export, Program(written, Float32Export, 1u), false, true);
            fill(metadata, dccBytes, 0xc0c0c0c0u);
            Draw(device, target, false, Float32Export, Program(written, Float32Export, 1u), false, true);
            programCount = 0;
            AgcDriver::Graphics::GuestTextureResource cleared{};
            cleared.baseAddress = target.surfaceAddress;
            cleared.width = target.extent.width;
            cleared.height = target.extent.height;
            cleared.samples = target.samples;
            cleared.pipeBankXor = target.pipeBankXor;
            AgcDriver::Graphics::NoteMultisampledSingleClear(cleared, {0x3c003c00u, 0x3c003c00u, 0u, 0u});
            const std::vector<std::byte> keys(dccBytes, std::byte{0x10});
            const auto recorded = [&] {
                try {
                    AgcDriver::Graphics::MultisampledDccClear(target, keys, {});
                    return true;
                } catch (const std::runtime_error& error) {
                    if (std::string_view(error.what()).find("without a recorded clear color") == std::string_view::npos) throw;
                    return false;
                }
            };
            Require(recorded(), "a recorded comp-to-single clear is not found before the replacement");
            if (mode == 2u) {
                {
                    GuestAllocations::Mutation mutation;
                    mutation.Unmap(metadata.data, 4096u, [](const void*, std::size_t, const void*, bool) {});
                }
                bool refused = false;
                try {
                    Draw(device, target, false, Float32Export, Program(written, Float32Export, 1u), false, true);
                } catch (const std::runtime_error& error) {
                    refused = std::string_view(error.what()).find("metadata was released") != std::string_view::npos;
                }
                Require(refused, "a resident multisampled DCC target was drawn after part of its metadata was unmapped");
                programCount = 0;
                continue;
            }
            const auto replaced = mode == 0u ? metadata.Address() : source.Address() + source.bytes / 2u;
            AgcDriver::Graphics::RetireResidentImagesOver_nid_no_patch(replaced, 4096u);
            AgcDriver::Graphics::RequireNoMultisampleTarget(source.Address(), source.bytes, mode == 0u ? "a replaced metadata page" : "a replaced interior color page");
            Require(!recorded(), "a recorded comp-to-single clear survived the replacement of a page of its surface");
            fill(metadata, dccBytes, 0xc0c0c0c0u);
            Draw(device, target, false, Float32Export, Program(written, Float32Export, 1u), false, true);
            programCount = 0;
        }
    }
#endif
}

void DccImportWindowTests(AgcDriver::VulkanDevice& device, std::uint32_t selectedSamples) {
    if (!AgcDriver::GuestMemory::WriteWatched()) return;
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 8);
    std::vector<std::unique_ptr<Block>> blocks;
    struct ClearTargets {
        AgcDriver::VulkanDevice& device;
        ~ClearTargets() {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            device.SubmitRecorded(true);
            device.WaitIdle();
            AgcDriver::Graphics::ClearMultisampleTargets(device.Device());
            AgcDriver::Graphics::ClearCachedTextures(device.Device());
        }
    } clearTargets{device};
    const Color written{0.25f, 0.25f, 0.25f, 0.25f};
    for (const auto samples : {2u, 4u, 8u}) {
        if (selectedSamples != 0 && samples != selectedSamples) continue;
        blocks.push_back(std::make_unique<Block>(layout.Bytes() * samples));
        auto& source = *blocks.back();
        std::memset(source.data, 0, source.bytes);
        blocks.push_back(std::make_unique<Block>(BlockBytes));
        auto& metadata = *blocks.back();
        std::memset(metadata.data, 0, BlockBytes);
        auto target = DecodeTarget(source, samples);
        target.dccAddress = metadata.Address();
        target.dccPipeAligned = true;
        target.dccAlphaOnMsb = true;
        Draw(device, target, false, Float32Export, Program(written, Float32Export, 1u), false, true);
        Require(AgcDriver::GuestMemory::ImportWatched(metadata.Address(), BlockBytes, [&] {
            auto* first = reinterpret_cast<volatile std::uint8_t*>(metadata.data);
            *first = *first;
            return true;
        }), "the import over resident multisampled DCC metadata failed");
        Draw(device, target, false, Float32Export, Program(written, Float32Export, 1u), false, true);
        Require(AgcDriver::GuestMemory::ImportWatched(metadata.Address(), BlockBytes, [&] {
            auto* first = reinterpret_cast<volatile std::uint8_t*>(metadata.data);
            *first = static_cast<std::uint8_t>(*first ^ 0xffu);
            return true;
        }), "the second import over resident multisampled DCC metadata failed");
        bool refused = false;
        try {
            Draw(device, target, false, Float32Export, Program(written, Float32Export, 1u), false, true);
        } catch (const std::runtime_error& error) {
            refused = std::string_view(error.what()).find("writes to a resident multisampled DCC") != std::string_view::npos;
        }
        Require(refused, "a store of new bytes to resident multisampled DCC metadata within an import window was not refused");
        programCount = 0;
    }
}

struct DccUnwatchCleanup {
    AgcDriver::VulkanDevice& device;
    bool finished = false;
    ~DccUnwatchCleanup() {
        if (finished) return;
        try {
            Finish();
        } catch (const std::exception& error) {
            std::fprintf(stderr, "multisample test cleanup: %s\n", error.what());
        }
    }
    void Finish() {
        AgcDriver::Graphics::SetMultisampleDccPublishHookForTest(nullptr);
        AgcDriver::Graphics::SetMultisampleDccCopyHookForTest(nullptr);
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        device.SubmitRecorded(true);
        device.WaitIdle();
        AgcDriver::Graphics::ClearMultisampleTargets(device.Device());
        AgcDriver::Graphics::ClearCachedTextures(device.Device());
        programCount = 0;
        finished = true;
    }
};

volatile std::uint8_t* dccCopyMutation = nullptr;

void MutateDccDuringCopy() {
    AgcDriver::Graphics::SetMultisampleDccCopyHookForTest(nullptr);
    *dccCopyMutation = *dccCopyMutation;
}

void DccUnwatchTests(AgcDriver::VulkanDevice& device) {
    Require(AgcDriver::GuestMemory::WriteWatched(), "color unwatch test requires the guest write watch");
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 8);
#ifdef _WIN32
    constexpr auto modeCount = 11u;
#else
    constexpr auto modeCount = 10u;
#endif
    for (auto mode = 0u; mode < modeCount; ++mode) {
        const auto samples = mode >= 7u ? 8u : 4u;
        Block source(layout.Bytes() * samples);
        Block metadata(BlockBytes);
        Block resolved(layout.Bytes());
        std::unique_ptr<Block> cmask;
        std::unique_ptr<Block> fmask;
        DccUnwatchCleanup cleanup{device};
        std::memset(source.data, 0, source.bytes);
        std::memset(metadata.data, 0xc0, metadata.bytes);
        std::memset(resolved.data, 0, resolved.bytes);
        auto target = DecodeTarget(source, samples);
        target.dccAddress = metadata.Address();
        target.dccPipeAligned = true;
        if (mode >= 6u) {
            cmask = std::make_unique<Block>(BlockBytes);
            std::memset(cmask->data, 0xcc, cmask->bytes);
            target.cmaskAddress = cmask->Address();
            target.cmaskBytes = AgcDriver::Graphics::CmaskBytes(Width, Height);
            target.cmaskFastClear = true;
            if (mode >= 7u) {
                fmask = std::make_unique<Block>(2u * BlockBytes);
                std::memset(fmask->data, 0x11, fmask->bytes);
                target.fmaskAddress = fmask->Address();
            }
        }
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        if (mode >= 6u) device.ColorMetadataPass({AgcDriver::Graphics::ColorMetadataPass::Mode::FmaskDecompress, {target}});
        const Color written{0.25f, 0.25f, 0.25f, 0.25f};
        Draw(device, target, false, Float32Export, Program(written, Float32Export, 1u), false, true);
        AgcDriver::Graphics::ColorMetadataPass pass{};
        pass.mode = AgcDriver::Graphics::ColorMetadataPass::Mode::Resolve;
        pass.source = target;
        pass.targets = {DecodeTarget(resolved)};
        device.ColorMetadataPass(pass);
        const auto before = ReadBack(device, resolved);
        if (mode == 1u) static_cast<volatile std::uint8_t*>(source.data)[0] = 0;
        if (mode == 5u) {
            dccCopyMutation = source.data;
            AgcDriver::Graphics::SetMultisampleDccCopyHookForTest(&MutateDccDuringCopy);
        }
        if (mode == 10u) {
            constexpr std::uint64_t pageBytes = 4096u;
            const auto address = metadata.Address();
            AgcDriver::GuestMemory::Unwatch(address, pageBytes);
            Require(!AgcDriver::GuestMemory::Watched(address, pageBytes), "the DCC metadata page was not unwatched");
            const std::array<std::byte, 1> same{static_cast<std::byte>(metadata.data[0])};
            AgcDriver::GuestMemory::StoreOwnBytes(address, same);
            const std::array ranges{std::pair{address, address + pageBytes}};
            AgcDriver::GuestMemory::Rewatch(ranges);
            Require(AgcDriver::GuestMemory::Watched(address, pageBytes), "the DCC metadata page was not rewatched");
        } else if (mode >= 7u) {
            AgcDriver::GuestMemory::Unwatch(fmask->Address(), 4096u);
        } else if (mode == 6u) {
            AgcDriver::GuestMemory::Unwatch(cmask->Address(), 4096u);
        } else if (mode == 4u) {
            AgcDriver::GuestMemory::Unwatch(metadata.Address(), 4096u);
        } else {
            AgcDriver::GuestMemory::Unwatch(source.Address() + 4096u, 4096u);
            if (mode == 2u || mode == 3u) source.data[source.bytes - 1u] = 0x55u;
            if (mode == 3u) AgcDriver::GuestMemory::Unwatch(source.Address() + 65536u, 4096u);
        }
        bool refused = false;
        try {
            device.ColorMetadataPass(pass);
        } catch (const std::runtime_error& error) {
            const std::string_view reason(error.what());
            refused = reason.find("writes to a resident multisampled DCC") != std::string_view::npos || reason.find("requires watched guest memory") != std::string_view::npos;
            if (!refused) throw;
        }
        if (mode == 10u) Require(refused, "a same-value DCC metadata store before rewatch was accepted");
        else Require(refused == (mode == 1u || mode == 2u || mode == 3u || mode == 5u), "DCC unwatch did not preserve unchanged data or refused a real write incorrectly");
        if (!refused) Require(ReadBack(device, resolved) == before, "color unwatch changed a rendered sample");
        if (!refused && (mode == 4u || mode >= 6u)) {
            if (mode == 7u) fmask->data[0] = 0x55u;
            else if (mode == 6u) cmask->data[0] = 0xffu;
            else if (mode == 9u) {
                const std::array<std::byte, 1> same{static_cast<std::byte>(metadata.data[0])};
                AgcDriver::GuestMemory::StoreOwnBytes(metadata.Address(), same);
            } else metadata.data[0] = 0xffu;
            bool changedRefused = false;
            try {
                device.ColorMetadataPass(pass);
            } catch (const std::runtime_error& error) {
                changedRefused = std::string_view(error.what()).find("writes to a resident") != std::string_view::npos;
            }
            Require(changedRefused, mode == 9u ? "a same-value DCC metadata store after unwatch was accepted" : "a DCC metadata write after unwatch was accepted");
        }
        {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            device.SubmitRecorded(true);
            device.WaitIdle();
            AgcDriver::Graphics::ClearMultisampleTargets(device.Device());
        }
        const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> span{{{source.Address(), source.Address() + source.bytes}}};
        Require(!AgcDriver::Graphics::MultisampleDccUnwatchLocksGpu(span), "a retired multisample color target still defers imports");
        gpu.unlock();
        cleanup.Finish();
    }
    std::puts("multisample DCC unwatch: partial range, writes before/during/after, repeated unwatch and metadata mutation controls passed");
}

std::atomic<int> dccGateStage{0};
std::atomic<int> dccGateImport{-1};
std::atomic<bool> dccGateWaited{false};

void ColorPublishGateHook() {
    AgcDriver::Graphics::SetMultisampleDccPublishHookForTest(nullptr);
    dccGateStage.store(1, std::memory_order_release);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (std::chrono::steady_clock::now() < deadline) {
        if (AgcDriver::Graphics::MapImportGate::DrainingImportsForTest() != 0) {
            dccGateWaited.store(true, std::memory_order_release);
            return;
        }
        if (dccGateImport.load(std::memory_order_acquire) != -1) return;
        std::this_thread::yield();
    }
}

void DccPublishGateTests(AgcDriver::VulkanDevice& device) {
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 8);
    Block source(layout.Bytes() * 4u);
    Block metadata(BlockBytes);
    DccUnwatchCleanup cleanup{device};
    std::memset(source.data, 0, source.bytes);
    std::memset(metadata.data, 0xc0, metadata.bytes);
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    if (context.hostImportAlignment == 0) throw std::runtime_error("color publication gate test requires host imports");
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        Require(AgcDriver::Graphics::ImportMappedRanges(context, {}, GuestAllocations::GuestAllocationsGeneration_nid_postfix(), true), "cannot adopt the device for the color publication test");
    }
    GuestAllocations::Mapped mapped;
    for (const auto& range : GuestAllocations::GuestAllocationsAcquireRegistered_nid_postfix()) {
        if (range->address == source.Address()) mapped.push_back(range);
    }
    Require(!mapped.empty(), "the color publication test has no registered color range");
    dccGateStage.store(0);
    dccGateImport.store(-1);
    dccGateWaited.store(false);
    const auto before = AgcDriver::Graphics::MapImportGate::CountersForTest();
    AgcDriver::Graphics::SetMultisampleDccPublishHookForTest(&ColorPublishGateHook);
    std::exception_ptr failure;
    std::jthread mapping([&] {
        try {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
            while (dccGateStage.load(std::memory_order_acquire) == 0 && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
            if (dccGateStage.load(std::memory_order_acquire) == 0) {
                dccGateImport.store(-2, std::memory_order_release);
                return;
            }
            const auto imported = AgcDriver::Graphics::ImportMappedRanges(context, mapped, GuestAllocations::GuestAllocationsGeneration_nid_postfix(), false);
            dccGateImport.store(imported ? 0 : 1, std::memory_order_release);
        } catch (...) {
            failure = std::current_exception();
        }
    });
    auto target = DecodeTarget(source, 4u);
    target.dccAddress = metadata.Address();
    target.dccPipeAligned = true;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Draw(device, target, false, Float32Export, Program({0.25f, 0.25f, 0.25f, 0.25f}, Float32Export, 1u), false, true);
    }
    mapping.join();
    if (failure) std::rethrow_exception(failure);
    const auto after = AgcDriver::Graphics::MapImportGate::CountersForTest();
    Require(dccGateWaited.load() && after.drainWaits > before.drainWaits, "the map-time import did not wait for color publication");
    Require(dccGateImport.load() == 1, "the map-time import did not defer after the color target was published");
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        Require(AgcDriver::Graphics::ImportMappedRanges(context, mapped, GuestAllocations::GuestAllocationsGeneration_nid_postfix(), true), "the color import failed when retried under the GPU lock");
        Draw(device, target, false, Float32Export, Program({0.25f, 0.25f, 0.25f, 0.25f}, Float32Export, 1u), false, true);
    }
    std::puts("multisample color publication: no-GPU import waited, deferred and retried under the GPU lock");
    cleanup.Finish();
}

AgcDriver::Graphics::MapImportGate::Stripes StripesOfRange(std::uint64_t begin, std::uint64_t end) {
    return AgcDriver::Graphics::MapImportGate::StripesOf(begin, end);
}

std::uint32_t LowestStripe(const AgcDriver::Graphics::MapImportGate::Stripes& stripes) {
    for (std::uint32_t index = 0; index < stripes.size(); ++index) {
        if (stripes[index]) return index;
    }
    return static_cast<std::uint32_t>(stripes.size());
}

std::uint32_t HighestStripe(const AgcDriver::Graphics::MapImportGate::Stripes& stripes) {
    for (std::uint32_t index = static_cast<std::uint32_t>(stripes.size()); index-- > 0;) {
        if (stripes[index]) return index;
    }
    return 0;
}

void ResolvePublicationOrderTests(AgcDriver::VulkanDevice& device) {
    namespace Gate = AgcDriver::Graphics::MapImportGate;
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 8);
    const std::size_t colorBytes = layout.Bytes() * 4u;
    const std::size_t stripeBytes = std::size_t{1} << Gate::StripeShift;
    Require(layout.Bytes() <= stripeBytes, "the resolve destination does not fit below the source's first stripe");
    std::vector<std::unique_ptr<Block>> blocks;
    const auto sourceStripes = [&](const Block& block) { return StripesOfRange(block.Address() + stripeBytes, block.Address() + stripeBytes + colorBytes + BlockBytes); };
    const auto destinationStripes = [&](const Block& block) { return StripesOfRange(block.Address(), block.Address() + layout.Bytes()); };
    const Block* chosen = nullptr;
    for (std::uint32_t round = 0; round < 8 && chosen == nullptr; ++round) {
        blocks.push_back(std::make_unique<Block>(stripeBytes + colorBytes + BlockBytes));
        const auto held = sourceStripes(*blocks.back());
        const auto missing = destinationStripes(*blocks.back()) & ~held;
        if (missing.any() && LowestStripe(missing) < HighestStripe(held)) chosen = blocks.back().get();
    }
    Require(chosen != nullptr, "the guest arena gave no resolve destination below a multisampled source in the map-time import gate stripes");
    const auto source = chosen->Address() + stripeBytes;
    const auto used = sourceStripes(*chosen) | destinationStripes(*chosen);
    Require(!used.all(), "the resolve test leaves no free map-time import gate stripe");
    Gate::Stripes importStripes;
    importStripes.set(LowestStripe(~used));
    DccUnwatchCleanup cleanup{device};
    std::memset(chosen->data, 0, layout.Bytes());
    std::memset(chosen->data + stripeBytes, 0, colorBytes);
    std::memset(chosen->data + stripeBytes + colorBytes, 0xc0, BlockBytes);
    auto target = DecodeTarget(source, colorBytes, 4u);
    target.dccAddress = source + colorBytes;
    target.dccPipeAligned = true;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Draw(device, target, false, Float32Export, Program({0.25f, 0.25f, 0.25f, 0.25f}, Float32Export, 1u), false, true);
    }
    std::atomic<bool> importHeld{false};
    std::atomic<bool> importReleased{false};
    std::atomic<bool> resolveFinished{false};
    std::jthread import([&] {
        const Gate::ImportHold hold(importStripes);
        importHeld.store(true, std::memory_order_release);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!resolveFinished.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
        importReleased.store(true, std::memory_order_release);
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!importHeld.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    Require(importHeld.load(std::memory_order_acquire), "the map-time import did not take its stripe");
    const auto before = Gate::CountersForTest();
    AgcDriver::Graphics::ColorMetadataPass pass{};
    pass.mode = AgcDriver::Graphics::ColorMetadataPass::Mode::Resolve;
    pass.source = target;
    pass.targets = {DecodeTarget(chosen->Address(), layout.Bytes(), 1u)};
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        device.ColorMetadataPass(pass);
    }
    const bool resolvedWhileHeld = !importReleased.load(std::memory_order_acquire);
    resolveFinished.store(true, std::memory_order_release);
    import.join();
    const auto after = Gate::CountersForTest();
    Require(resolvedWhileHeld, "the resolve waited for a map-time import of an unrelated stripe");
    Require(after.stripedPublications - before.stripedPublications >= 2, "the resolve did not publish through the map-time import gate stripes");
    std::printf("multisample resolve: source stripes %u-%u, destination from stripe %u, import on stripe %u, %llu striped publications\n", LowestStripe(sourceStripes(*chosen)), HighestStripe(sourceStripes(*chosen)), LowestStripe(destinationStripes(*chosen)), LowestStripe(importStripes), static_cast<unsigned long long>(after.stripedPublications - before.stripedPublications));
    cleanup.Finish();
}

const char* DccComparedImportTests(AgcDriver::VulkanDevice& device, std::uint32_t selectedSamples) {
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    if (context.hostImportAlignment == 0) return "skipped, the device imports no host memory, so no multisampled DCC plane lies in a compared host import";
    Require(AgcDriver::GuestMemory::WriteWatched(), "the guest arena is not write-watched");
    const auto decided = AgcDriver::Graphics::PrepareImportWatch(context);
    if (decided != AgcDriver::Graphics::ImportWatch::Unwatch) return "skipped, the device reports host imports that keep write protection, so the write-watch probe compares none of them";
    struct Restore {
        const AgcDriver::Graphics::Context& context;
        AgcDriver::Graphics::ImportWatch decided;
        ~Restore() { AgcDriver::Graphics::SetImportWatch(context, decided); }
    } restore{context, decided};
    const auto probe = AgcDriver::Graphics::ProbeImportWriteProtection(context);
    const bool watchedImportsHold = probe.failure == nullptr && probe.writtenAtImport == 0 && probe.writtenAfterSubmit == 0;
    if (!watchedImportsHold) std::cout << "the watched-import control case is skipped: " << (probe.failure != nullptr ? "the write-watch probe failed at " + std::string(probe.failure) : "the device reports watched host memory written when it imports or reads it") << '\n';
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 8);
    std::vector<std::unique_ptr<Block>> blocks;
    struct ClearTargets {
        AgcDriver::VulkanDevice& device;
        ~ClearTargets() {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            device.SubmitRecorded(true);
            device.WaitIdle();
            AgcDriver::Graphics::ClearMultisampleTargets(device.Device());
            AgcDriver::Graphics::ClearCachedTextures(device.Device());
        }
    } clearTargets{device};
#ifdef _WIN32
    blocks.push_back(std::make_unique<Block>(BlockBytes));
    {
        const auto& settled = *blocks.back();
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        Require(AgcDriver::Graphics::HostImportFor(context, settled.Address(), settled.bytes) != nullptr, "the host import of the settle check failed");
        if (AgcDriver::Graphics::WatchedAfterSettle(context, settled.Address(), settled.bytes)) return "skipped, the device reports settled host imports that return to the write watch, so none of them stays compared";
    }
#endif
    const auto expectRange = [](std::string_view message, const char* plane, std::uint64_t address, std::size_t bytes, std::uint32_t samples) {
        char detail[160];
        std::snprintf(detail, sizeof(detail), "(%s range 0x%llx+0x%zx, %u samples)", plane, static_cast<unsigned long long>(address), bytes, samples);
        Require(message.find(detail) != std::string_view::npos, "a refusal over a compared host import did not identify the affected plane, range and sample count");
    };
    const auto importAlone = [&](const Block& block) {
        AgcDriver::Graphics::SetHostImportMaxBytes(block.bytes);
        const auto* import = AgcDriver::Graphics::HostImportFor(context, block.Address(), block.bytes);
        AgcDriver::Graphics::SetHostImportMaxBytes(0);
        return import;
    };
    const Color written{0.25f, 0.25f, 0.25f, 0.25f};
    const Color initial{0.0f, 0.0f, 0.0f, 1.0f};
    constexpr std::string_view deviceLimit = "AGC graphics: the device cannot render color with the target's sample count";
    for (const auto samples : {2u, 4u, 8u}) {
        if (selectedSamples != 0 && samples != selectedSamples) continue;
        for (const auto mode : {7u, 8u, 9u, 10u, 11u, 0u, 1u, 2u, 3u, 4u, 5u, 6u}) {
            if (mode >= 7 && samples != 8) continue;
            if (mode == 5 && !watchedImportsHold) continue;
            const bool watchedImports = mode == 5;
            AgcDriver::Graphics::SetImportWatch(context, watchedImports ? AgcDriver::Graphics::ImportWatch::Watch : decided);
            blocks.push_back(std::make_unique<Block>(layout.Bytes() * samples));
            auto& source = *blocks.back();
            std::memset(source.data, 0, source.bytes);
            blocks.push_back(std::make_unique<Block>(BlockBytes));
            auto& metadata = *blocks.back();
            std::memset(metadata.data, 0x40, metadata.bytes);
            blocks.push_back(std::make_unique<Block>(BlockBytes));
            auto& cmask = *blocks.back();
            std::memset(cmask.data, 0xcc, cmask.bytes);
            auto target = DecodeTarget(source, samples);
            target.dccAddress = metadata.Address();
            target.dccPipeAligned = true;
            target.dccAlphaOnMsb = true;
            target.cmaskAddress = cmask.Address();
            target.cmaskBytes = AgcDriver::Graphics::CmaskBytes(Width, Height);
            target.cmaskFastClear = true;
            Block* fmask = nullptr;
            if (mode >= 7) {
                blocks.push_back(std::make_unique<Block>(2u * BlockBytes));
                fmask = blocks.back().get();
                std::memset(fmask->data, 0x11, fmask->bytes);
                target.fmaskAddress = fmask->Address();
                target.fmaskPipeBankXor = 0;
            }
            const std::array<std::pair<const Block*, std::size_t>, 3> planes{{{&source, static_cast<std::size_t>(AgcDriver::Graphics::MultisampledColorBytes(target))}, {&metadata, AgcDriver::Graphics::MultisampledDccBytes(target)}, {&cmask, static_cast<std::size_t>(target.cmaskBytes)}}};
            if (mode == 4) {
                AgcDriver::GuestMemory::Unwatch(source.Address(), source.bytes);
            } else if (mode == 11) {
                AgcDriver::GuestMemory::Unwatch(fmask->Address(), fmask->bytes);
            } else {
                std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
                for (std::size_t plane = 0; plane < planes.size(); ++plane) {
                    if ((mode == 6 && plane != 1) || mode == 8) continue;
                    const auto* import = importAlone(*planes[plane].first);
                    Require(import != nullptr, "the host import of a multisampled DCC plane failed");
                    Require(import->unwatched != watchedImports && AgcDriver::GuestMemory::Watched(planes[plane].first->Address(), planes[plane].second) == watchedImports, "a host import of a multisampled DCC plane did not take the write-watch mode the test set");
                }
                if (fmask != nullptr) {
                    const auto* import = importAlone(*fmask);
                    Require(import != nullptr && import->unwatched && !AgcDriver::GuestMemory::Watched(fmask->Address(), fmask->bytes), "the host import of the FMASK plane was not compared");
                }
                if (mode == 8) {
                    for (const auto& [block, bytes] : planes) Require(AgcDriver::GuestMemory::Watched(block->Address(), bytes), "the FMASK plane's import took a color or metadata plane out of the write watch");
                }
            }
            const char* fmaskCase = mode == 7 ? "color, DCC, CMASK and FMASK compared" : mode == 8 ? "only the FMASK compared" : mode == 9 ? "a CPU store of a new byte into a compared FMASK" : mode == 10 ? "a same-value driver store into a compared FMASK" : "an explicitly unwatched FMASK";
            const std::string_view refusal = mode == 4 ? "initial multisampled DCC contents require watched" : mode == 11 ? "native FMASK contents require watched guest memory" : "";
            bool refused = false;
            try {
                device.ColorMetadataPass({AgcDriver::Graphics::ColorMetadataPass::Mode::FmaskDecompress, {target}});
                Draw(device, target, false, Float32Export, Program(written, Float32Export, 1u), false, true);
            } catch (const std::runtime_error& error) {
                if (mode >= 7 && mode != 11 && std::string_view(error.what()) == deviceLimit) {
                    std::printf("8 samples, %s: the FMASK passed the initial import checks, then %s, so its reuse is not tested\n", fmaskCase, error.what());
                    programCount = 0;
                    continue;
                }
                if (refusal.empty()) throw;
                refused = std::string_view(error.what()).find(refusal) != std::string_view::npos;
            }
            if (!refusal.empty()) {
                Require(refused, mode == 11 ? "an explicitly unwatched FMASK range was not refused at its initial import" : "an explicitly unwatched multisampled DCC color range was not refused at its initial import");
                if (mode == 11) std::printf("8 samples, %s: refused at the initial import\n", fmaskCase);
                programCount = 0;
                continue;
            }
            blocks.push_back(std::make_unique<Block>(layout.Bytes()));
            auto& resolved = *blocks.back();
            AgcDriver::Graphics::ColorMetadataPass pass{};
            pass.mode = AgcDriver::Graphics::ColorMetadataPass::Mode::Resolve;
            pass.source = target;
            pass.targets = {DecodeTarget(resolved)};
            const auto resolve = [&] {
                std::memset(resolved.data, 0, resolved.bytes);
                device.ColorMetadataPass(pass);
                const auto stored = ReadBack(device, resolved);
                for (std::uint32_t y = 0; y < Height; ++y) {
                    for (std::uint32_t x = 0; x < Width; ++x) {
                        for (std::uint32_t channel = 0; channel < 4; ++channel) {
                            const auto expectedValue = x < ScissorWidth ? initial[channel] + (written[channel] - initial[channel]) / static_cast<float>(samples) : initial[channel];
                            Require(FromHalf(stored[layout.Offset(x, y) / 2u + channel]) == expectedValue, "a multisampled DCC target over a compared host import did not start from the fast clear its metadata holds");
                        }
                    }
                }
            };
            resolve();
            if (mode == 0 || (mode >= 5 && mode <= 8)) {
                Draw(device, target, false, Float32Export, Program(written, Float32Export, 1u), false, true);
                resolve();
                if (mode >= 7) std::printf("8 samples, %s: imported and reused\n", fmaskCase);
                programCount = 0;
                continue;
            }
            const char* plane = mode == 1 ? "color" : mode == 2 ? "DCC" : mode == 3 ? "CMASK" : "FMASK";
            const auto& [block, bytes] = mode >= 9 ? std::pair<const Block*, std::size_t>{fmask, fmask->bytes} : planes[mode - 1u];
            if (mode == 1) static_cast<volatile std::uint8_t*>(source.data)[0] = 0x5au;
            if (mode == 2) static_cast<volatile std::uint8_t*>(metadata.data)[0] = 0x00u;
            if (mode == 3) {
                const std::array<std::byte, 1> same{std::byte{0xcc}};
                AgcDriver::GuestMemory::Write(cmask.Address(), same);
            }
            if (mode == 9) static_cast<volatile std::uint8_t*>(fmask->data)[0] = 0x5au;
            if (mode == 10) {
                const std::array<std::byte, 1> same{std::byte{0x11}};
                AgcDriver::GuestMemory::Write(fmask->Address(), same);
            }
            const std::string_view storeRefusal = mode >= 9 ? "writes to a resident native FMASK" : "writes to a resident multisampled DCC";
            try {
                Draw(device, target, false, Float32Export, Program(written, Float32Export, 1u), false, true);
            } catch (const std::runtime_error& error) {
                refused = std::string_view(error.what()).find(storeRefusal) != std::string_view::npos;
                if (refused) expectRange(error.what(), plane, block->Address(), bytes, samples);
            }
            Require(refused, mode == 3 ? "a same-value driver store over a compared CMASK range did not invalidate multisampled DCC residency" : mode == 10 ? "a same-value driver store over a compared FMASK range did not invalidate its residency" : mode == 9 ? "a CPU store of a new byte over a compared FMASK range did not invalidate its residency" : "a CPU store of new bytes over a compared multisampled DCC plane did not invalidate its residency");
            if (mode >= 9) std::printf("8 samples, %s: refused at reuse\n", fmaskCase);
            programCount = 0;
        }
    }
    return nullptr;
}

int main(int argc, char** argv) {
    try {
        std::unique_lock setup(AgcDriver::GuestMemory::GpuMutex(), std::defer_lock);
        if (argc == 2 && (std::string_view(argv[1]) == "--dcc-unwatch" || std::string_view(argv[1]) == "--dcc-publish-gate" || std::string_view(argv[1]) == "--resolve-publication-order")) setup.lock();
        const auto device = OpenVulkanTestDevice();
        if (setup.owns_lock()) setup.unlock();
        if (!device) return VulkanTestSkipped;
        if (argc == 2 && (std::string_view(argv[1]) == "--dcc-unwatch" || std::string_view(argv[1]) == "--dcc-publish-gate" || std::string_view(argv[1]) == "--resolve-publication-order")) {
            if (!AgcDriver::GuestMemory::WriteWatched()) {
                std::puts("skipped, multisample DCC unwatch tests require the guest write watch");
                return VulkanTestSkipped;
            }
            const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
            const bool unwatch = std::string_view(argv[1]) == "--dcc-unwatch";
            if (std::string_view(argv[1]) == "--dcc-publish-gate" && context.hostImportAlignment == 0) {
                std::puts("skipped, host imports are unavailable for the multisample DCC publication gate test");
                return VulkanTestSkipped;
            }
            const VkSampleCountFlags requiredSamples = unwatch ? VK_SAMPLE_COUNT_4_BIT | VK_SAMPLE_COUNT_8_BIT : VK_SAMPLE_COUNT_4_BIT;
            if ((context.limits.framebufferColorSampleCounts & requiredSamples) != requiredSamples) {
                std::puts("skipped, the device lacks the requested multisample color attachments");
                return VulkanTestSkipped;
            }
        }
        if (argc == 2 && std::string_view(argv[1]) == "--dcc-unwatch") {
            DccUnwatchTests(*device);
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--dcc-publish-gate") {
            DccPublishGateTests(*device);
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--resolve-publication-order") {
            ResolvePublicationOrderTests(*device);
            return 0;
        }
        if (argc == 3 && std::string_view(argv[1]) == "--dcc-srgb-clear") {
            const auto samples = std::string_view(argv[2]) == "2" ? 2u : std::string_view(argv[2]) == "4" ? 4u : std::string_view(argv[2]) == "8" ? 8u : 0u;
            Require(samples != 0, "unknown sRGB DCC test sample count");
            try {
                DccSrgbClearTests(*device, samples);
            } catch (const std::runtime_error& error) {
                if (std::string_view(error.what()) != "AGC graphics: the device cannot render color with the target's sample count") throw;
                std::printf("skipped, the device lacks the requested multisample color attachments: %s\n", error.what());
                return VulkanTestSkipped;
            }
            std::cout << "Multisampled sRGB DCC clear tests passed\n";
            return 0;
        }
        if ((argc == 2 || argc == 3) && std::string_view(argv[1]) == "--dcc-fast-clear") {
            const auto samples = argc == 2 ? 0u : std::string_view(argv[2]) == "2" ? 2u : std::string_view(argv[2]) == "4" ? 4u : std::string_view(argv[2]) == "8" ? 8u : 0u;
            Require(argc == 2 || samples != 0, "unknown DCC test sample count");
            try {
                Dcc565ClearTests(*device, samples);
                DccFastClearTests(*device, samples);
                DccRefillTests(*device, samples);
                DccQueuedWriteTests(*device, samples);
                DccReplacementTests(*device, samples);
                DccImportWindowTests(*device, samples);
            } catch (const std::runtime_error& error) {
                if (std::string_view(error.what()) != "AGC graphics: the device cannot render color with the target's sample count") throw;
                std::printf("skipped, the device lacks the requested multisample color attachments: %s\n", error.what());
                return VulkanTestSkipped;
            }
            std::cout << "Multisampled DCC fast clear tests passed\n";
            return 0;
        }
        if ((argc == 2 || argc == 3) && std::string_view(argv[1]) == "--dcc-compared-import") {
            const auto samples = argc == 2 ? 0u : std::string_view(argv[2]) == "2" ? 2u : std::string_view(argv[2]) == "4" ? 4u : std::string_view(argv[2]) == "8" ? 8u : 0u;
            Require(argc == 2 || samples != 0, "unknown DCC test sample count");
            const char* skipped = nullptr;
            try {
                skipped = DccComparedImportTests(*device, samples);
            } catch (const std::runtime_error& error) {
                if (std::string_view(error.what()) != "AGC graphics: the device cannot render color with the target's sample count") throw;
                std::printf("skipped, the device lacks the requested multisample color attachments: %s\n", error.what());
                return VulkanTestSkipped;
            }
            if (skipped != nullptr) {
                std::puts(skipped);
                return VulkanTestSkipped;
            }
            std::cout << "Multisampled DCC compared host import tests passed\n";
            return 0;
        }
        if (argc == 2) {
            const std::string_view arg(argv[1]);
            const bool first = arg == "--single-e701-f16" || arg == "--single-e701-f32";
            const bool rounded = arg == "--single-rounded-f16" || arg == "--single-rounded-f32";
            const bool permuted = arg == "--single-rounded-16c01-f16" || arg == "--single-rounded-16c01-f32";
            if (first || rounded || permuted) {
                const auto format = arg.ends_with("f16") ? Float16Export : Float32Export;
                const auto mode = first ? ShaderRecompiler::SingleSampleDither::E701 : ShaderRecompiler::SingleSampleDither::Rounded18701;
                SingleSampleDitheredCoverage(*device, mode, format, permuted ? 0x16c01u : 0x18701u, permuted ? 0x8du : 0xe4u);
                std::puts("single-sample dithered alpha-to-coverage tests passed");
                return 0;
            }
        }
        if (argc == 2 && (std::string_view(argv[1]) == "--dithered8" || std::string_view(argv[1]) == "--dithered8-16c01")) {
            try {
                const bool measured = std::string_view(argv[1]) == "--dithered8";
                DitheredCoverage(*device, 8, EightSampleDitherCases, measured ? 0x18701u : 0x16c01u, measured ? 0xe4u : 0x8du);
            } catch (const std::runtime_error& error) {
                if (std::string_view(error.what()) != "AGC graphics: the device cannot render color with the target's sample count") throw;
                std::printf("skipped, the device lacks eight-sample color attachments: %s\n", error.what());
                return VulkanTestSkipped;
            }
            std::puts("dithered eight-sample alpha-to-coverage tests passed");
            return 0;
        }
        if (argc == 2 && (std::string_view(argv[1]) == "--sample-mask8" || std::string_view(argv[1]) == "--sample-mask2")) {
            const bool eight = std::string_view(argv[1]) == "--sample-mask8";
            try {
                SampleMaskExportCoverage(*device, eight ? 8u : 2u, eight ? std::span<const DitherCase>(EightSampleDitherCases) : std::span<const DitherCase>(TwoSampleDitherCases));
            } catch (const std::runtime_error& error) {
                if (std::string_view(error.what()) != "AGC graphics: the device cannot render color with the target's sample count") throw;
                std::printf("skipped, the device lacks %s-sample color attachments: %s\n", eight ? "eight" : "two", error.what());
                return VulkanTestSkipped;
            }
            std::printf("%s-sample alpha-to-coverage with sample-mask export tests passed\n", eight ? "eight" : "two");
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--dithered2") {
            try {
                DitheredCoverage(*device, 2, TwoSampleDitherCases);
            } catch (const std::runtime_error& error) {
                if (std::string_view(error.what()) != "AGC graphics: the device cannot render color with the target's sample count") throw;
                std::printf("skipped, the device lacks two-sample color attachments: %s\n", error.what());
                return VulkanTestSkipped;
            }
            std::puts("dithered two-sample alpha-to-coverage tests passed");
            return 0;
        }
        Require(argc == 1, "unknown alpha-to-coverage test argument");
        const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 8);
        Block block(layout.Bytes());
        struct Case {
            std::uint32_t alpha;
            bool alphaToCoverage;
            bool written;
        };
        constexpr std::array<Case, 17> cases{{
            {0x00000000u, true, false}, {0x80000000u, true, false}, {0x3e800000u, true, false}, {0x3efffffeu, true, false},
            {0x3effffffu, true, false}, {0x3f000000u, true, true}, {0x3f000001u, true, true}, {0x3f000002u, true, true},
            {0x3f400000u, true, true}, {0x3f800000u, true, true}, {0x40000000u, true, true}, {0xbf800000u, true, false},
            {0x7f800000u, true, true}, {0xff800000u, true, false}, {0x7fc00000u, true, false}, {0xffc00000u, true, false},
            {0x3e800000u, false, true},
        }};
        for (const auto& test : cases) {
            const Color source{0.25f, 0.5f, 0.125f, std::bit_cast<float>(test.alpha)};
            const auto before = Fill(block, layout);
            Draw(*device, DecodeTarget(block), test.alphaToCoverage, Float32Export, Program(source, Float32Export));
            char name[96];
            std::snprintf(name, sizeof(name), "alpha 0x%08x with alpha-to-coverage %s", test.alpha, test.alphaToCoverage ? "on" : "off");
            Check(*device, block, layout, before, [&](const Color& destination) { return test.written ? source : destination; }, name);
            programCount = 0;
        }
        struct PackedCase {
            std::uint32_t exportFormat;
            const char* name;
            float alpha;
            bool written;
        };
        constexpr std::array<PackedCase, 7> packedCases{{
            {Float16Export, "FP16_ABGR", 0.75f, true}, {Float16Export, "FP16_ABGR", 0.25f, false},
            {Unorm16Export, "UNORM16_ABGR", 0.75f, true}, {Unorm16Export, "UNORM16_ABGR", 0.25f, false},
            {Snorm16Export, "SNORM16_ABGR", 0.75f, true}, {Snorm16Export, "SNORM16_ABGR", 0.25f, false}, {Snorm16Export, "SNORM16_ABGR", -0.5f, false},
        }};
        for (const auto& test : packedCases) {
            const Color source{0.25f, 0.5f, 0.125f, test.alpha};
            const auto before = Fill(block, layout);
            Draw(*device, DecodeTarget(block), true, test.exportFormat, Program(source, test.exportFormat));
            char name[96];
            std::snprintf(name, sizeof(name), "alpha %.2f with %s exports", test.alpha, test.name);
            Check(*device, block, layout, before, [&](const Color& destination) { return test.written ? source : destination; }, name);
            programCount = 0;
        }
        ExportAlphaCoverage(*device);
        const auto harness = DepthFastClearHarness::Compile(*device);
        const Block coveredDepth(BlockBytes);
        const Block discardedDepth(BlockBytes);
        DepthOnlyCoverage(*device, harness, coveredDepth, 0.75f, 0, true);
        DepthOnlyCoverage(*device, harness, discardedDepth, 0.25f, 1, false);
        const Block fullMaskDepth(BlockBytes);
        DepthOnlyCoverage(*device, harness, fullMaskDepth, 0.25f, 2, false, 0xfu, 0.75f);
        std::puts("alpha-to-coverage tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
