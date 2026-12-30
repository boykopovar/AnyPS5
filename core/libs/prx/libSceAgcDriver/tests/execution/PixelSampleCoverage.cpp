#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetTransfer.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SampleOrder.hpp"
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
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context Context(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 16;
constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t Rgba32FloatInfo = 0x8738u;
constexpr std::uint32_t Rgba8UnormInfo = 0x28u;
constexpr std::uint32_t LinearAttrib3 = 0x09000000u;
constexpr std::uint32_t TiledAttrib3 = 0x4dc6c000u;
constexpr std::uint32_t Float32AbgrExport = 9;

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};

constexpr std::array<std::array<float, 4>, 3> Triangle{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}
}};

constexpr std::array<std::array<float, 4>, 3> HalfTriangle{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {1.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 1.0f, 0.5f, 1.0f}
}};

constexpr std::array<std::array<float, 4>, 3> OtherHalfTriangle{{
    {1.0f, -1.0f, 0.5f, 1.0f}, {1.0f, 1.0f, 0.5f, 1.0f}, {-1.0f, 1.0f, 0.5f, 1.0f}
}};

constexpr std::uint32_t BlendStep = 32;
constexpr float BlendFactor = static_cast<float>(BlendStep) / 255.0f;

alignas(256) std::array<std::array<std::uint32_t, 16>, 128> Programs{};
alignas(256) std::array<std::byte, 256 * 1024> DepthMemory{};
std::size_t programCount = 0;

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t stride, std::uint32_t count) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), count, 0x01016facu};
}

std::span<const std::uint32_t> Program(std::uint32_t coverageVgpr) {
    Require(programCount < Programs.size(), "too many test programs");
    auto& code = Programs[programCount++];
    std::size_t at = 0;
    code[at++] = 0x7e000c00u | (20u << 17u) | (256u + coverageVgpr);
    code[at++] = 0x7e000280u | (21u << 17u);
    code[at++] = 0x7e000280u | (22u << 17u);
    code[at++] = 0x7e0002f2u | (23u << 17u);
    code[at++] = 0xf800180fu;
    code[at++] = 0x17161514u;
    code[at++] = 0xbf810000u;
    return std::span<const std::uint32_t>(code.data(), at);
}

std::span<const std::uint32_t> SampleIndexProgram() {
    Require(programCount < Programs.size(), "too many test programs");
    auto& code = Programs[programCount++];
    std::size_t at = 0;
    code[at++] = 0xd5480018u;
    code[at++] = 0x02111100u;
    code[at++] = 0x7e000c00u | (20u << 17u) | (256u + 24u);
    code[at++] = 0x7e000280u | (21u << 17u);
    code[at++] = 0x7e000280u | (22u << 17u);
    code[at++] = 0x7e0002f2u | (23u << 17u);
    code[at++] = 0xf800180fu;
    code[at++] = 0x17161514u;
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

AgcDriver::Graphics::ColorTarget DecodeTarget(const Block& block, std::uint32_t info, std::uint32_t attrib = 0, std::uint32_t attrib3 = LinearAttrib3) {
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(block.Address() >> 8u);
    cx[0x31b] = 0;
    cx[0x31c] = info;
    cx[0x31d] = attrib;
    cx[0x323] = 0;
    cx[0x324] = 0;
    cx[0x3b0] = ((Width - 1u) << 14u) | (Height - 1u);
    cx[0x3b8] = attrib3;
    cx[0x390] = static_cast<std::uint32_t>(block.Address() >> 40u);
    auto color = AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
    color.exportIndex = 0;
    return color;
}

struct DepthRule {
    VkCompareOp compare = VK_COMPARE_OP_ALWAYS;
    bool write = false;
};

void Draw(AgcDriver::VulkanDevice& device, const AgcDriver::Graphics::ColorTarget& color, std::uint32_t inputAddr, std::span<const std::uint32_t> pixelCode, std::span<const std::array<float, 4>, 3> triangle = Triangle, std::uint32_t rasterSamples = 1, const AgcDriver::Graphics::DepthTarget* depth = nullptr, bool perSample = false, const VkPipelineColorBlendAttachmentState* blending = nullptr, DepthRule depthRule = {}) {
    const auto target = device.Target();
    constexpr std::uint32_t waveSize = 64;
    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto vertexBuffer = BufferDescriptor(triangle.data(), 16u, static_cast<std::uint32_t>(triangle.size()));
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
    pixel.inputAddr = inputAddr;
    pixel.ancillary = (inputAddr & ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::Ancillary)) != 0u;
    pixel.hasPerspectiveCenterVgpr = (inputAddr & ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PerspectiveCenter)) != 0u;
    pixel.sampleShading = perSample;
    pixel.iteratesSamples = perSample;
    pixel.targetOutputMode.at(0) = Float32AbgrExport;
    pixel.targetExportMapping.fill(0xe4u);
    const std::vector<std::uint32_t> pixelUserData(8, 0u);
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
    if (blending != nullptr) blend = *blending;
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
    state.blendConstants = {BlendFactor, BlendFactor, BlendFactor, BlendFactor};
    state.samples = rasterSamples;
    state.mergedCoverage = rasterSamples > 1 && depth == nullptr;
    state.truncatedCoverage = rasterSamples > 1 && depth != nullptr;
    state.perSampleShading = perSample;
    if (depth != nullptr) {
        state.depth = *depth;
        state.depthTest = true;
        state.depthWrite = depthRule.write;
        state.depthCompare = depthRule.compare;
    }
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(triangle.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
}

std::vector<std::uint8_t> ReadBack(AgcDriver::VulkanDevice& device, std::uint64_t address, std::size_t bytes) {
    AgcDriver::Graphics::StorageTexture::FlushPending(address, bytes, nullptr, "test read-back");
    device.WaitIdle();
    std::vector<std::uint8_t> stored(bytes);
    AgcDriver::GuestMemory::Read(address, std::as_writable_bytes(std::span(stored)), 1);
    return stored;
}

void Expect(AgcDriver::VulkanDevice& device, std::uint32_t inputAddr, std::uint32_t coverageVgpr, const std::string& what) {
    constexpr std::size_t bytes = std::size_t{Width} * Height * 16u;
    Require(AgcDriver::Graphics::ColorTargetLayout(Width, Height, AgcDriver::Graphics::ColorTileMode::Linear, 16).Bytes() == bytes, what + ": the linear target is padded");
    Block block(bytes);
    std::fill(block.data, block.data + bytes, std::uint8_t{0xff});
    const auto color = DecodeTarget(block, Rgba32FloatInfo);
    Require(color.format == VK_FORMAT_R32G32B32A32_SFLOAT && color.elementBytes == 16 && color.bytes == bytes, what + ": the target decoded to the wrong format");
    Draw(device, color, inputAddr, Program(coverageVgpr));
    const auto stored = ReadBack(device, block.Address(), bytes);
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            std::array<float, 4> texel{};
            std::memcpy(texel.data(), stored.data() + (static_cast<std::size_t>(y) * Width + x) * 16u, sizeof(texel));
            const std::array<float, 4> expected{1.0f, 0.0f, 0.0f, 1.0f};
            Require(texel == expected, what + ": pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") holds (" + std::to_string(texel[0]) + ", " + std::to_string(texel[1]) + ", " + std::to_string(texel[2]) + ", " + std::to_string(texel[3]) + ")");
        }
    }
}

bool ExpectMerged(AgcDriver::VulkanDevice& device) {
    constexpr std::size_t bytes = std::size_t{Width} * Height * 16u;
    Block block(bytes);
    std::fill(block.data, block.data + bytes, std::uint8_t{0xff});
    const auto color = DecodeTarget(block, Rgba32FloatInfo);
    try {
        Draw(device, color, ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::SampleCoverage), Program(0u), HalfTriangle, 4u);
    } catch (const std::exception& error) {
        if (std::string_view(error.what()).find("VK_NV_framebuffer_mixed_samples") == std::string_view::npos) throw;
        return false;
    }
    const auto stored = ReadBack(device, block.Address(), bytes);
    std::uint32_t full = 0;
    std::uint32_t partial = 0;
    std::uint32_t untouched = 0;
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto* texel = stored.data() + (static_cast<std::size_t>(y) * Width + x) * 16u;
            if (std::all_of(texel, texel + 16, [](std::uint8_t byte) { return byte == 0xffu; })) {
                ++untouched;
                continue;
            }
            std::array<float, 4> value{};
            std::memcpy(value.data(), texel, sizeof(value));
            const auto mask = static_cast<std::uint32_t>(value[0]);
            Require(value[0] == static_cast<float>(mask) && mask >= 1u && mask <= 15u && value[1] == 0.0f && value[2] == 0.0f && value[3] == 1.0f, "merged coverage: pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") holds (" + std::to_string(value[0]) + ", " + std::to_string(value[1]) + ", " + std::to_string(value[2]) + ", " + std::to_string(value[3]) + ")");
            if (mask == 15u) ++full;
            else ++partial;
        }
    }
    Require(full != 0 && partial != 0 && untouched != 0, "merged coverage: a half-covering triangle wrote " + std::to_string(full) + " fully covered, " + std::to_string(partial) + " partly covered and left " + std::to_string(untouched) + " pixels");
    return true;
}

std::vector<std::uint8_t> ReadTiledBack(AgcDriver::VulkanDevice& device, const AgcDriver::Graphics::ColorTarget& color) {
    AgcDriver::Graphics::StorageTexture::FlushPending(color.address, color.bytes, nullptr, "test read-back");
    device.WaitIdle();
    std::vector<std::uint8_t> texels(std::size_t{Width} * Height * color.elementBytes);
    AgcDriver::Graphics::ReadColorTarget(color, std::as_writable_bytes(std::span(texels)));
    return texels;
}

void StoreTexels(const AgcDriver::Graphics::ColorTarget& color, std::span<const std::uint8_t> texels) {
    std::vector<std::byte> before(texels.size());
    AgcDriver::Graphics::WriteColorTarget(color, std::as_bytes(texels), AgcDriver::Graphics::ReadColorTarget(color, before));
}

std::string DrawsTruncated(AgcDriver::VulkanDevice& device, const AgcDriver::Graphics::ColorTarget& color, std::uint32_t samples, const std::function<void()>& draw) {
    try {
        draw();
    } catch (const std::exception& error) {
        if (std::string_view(error.what()).find("truncated coverage reduction") == std::string_view::npos) throw;
        Require(AgcDriver::Graphics::SampleOrderStorageFormat(AgcDriver::VulkanDeviceTestAccess::Context(device), color.format, color.elementBytes, samples) == VK_FORMAT_UNDEFINED, "a one-sample color target beside a " + std::to_string(samples) + "-sample depth target was refused on a device with " + std::to_string(samples) + "-sample storage images: " + error.what());
        return "the device lacks VK_AMD_mixed_attachment_samples, VK_NV_framebuffer_mixed_samples with truncated coverage reduction and multisampled storage images";
    }
    return {};
}

bool HasDepthSamples(AgcDriver::VulkanDevice& device, std::uint32_t samples) {
    return (AgcDriver::VulkanDeviceTestAccess::Context(device).limits.framebufferDepthSampleCounts & samples) != 0;
}

AgcDriver::Graphics::DepthTarget MultisampledDepth(std::uint32_t samples) {
    AgcDriver::Graphics::DepthTarget depth{reinterpret_cast<std::uintptr_t>(DepthMemory.data()), 0u, {Width, Height}, VK_FORMAT_D32_SFLOAT, 0.0f, 0};
    depth.samples = samples;
    return depth;
}

std::string ExpectTruncated(AgcDriver::VulkanDevice& device, std::uint32_t samples) {
    if (!HasDepthSamples(device, samples)) return "the device has no such depth targets (framebufferDepthSampleCounts)";
    const std::string what = "truncated coverage at " + std::to_string(samples) + " samples: ";
    const auto depth = MultisampledDepth(samples);
    const std::uint32_t allSamples = (1u << samples) - 1u;
    std::uint32_t full = 0;
    std::uint32_t partial = 0;
    std::uint32_t untouched = 0;
    for (const auto* triangle : {&HalfTriangle, &OtherHalfTriangle}) {
        Block block(BlockBytes);
        std::fill(block.data, block.data + BlockBytes, std::uint8_t{0xff});
        const auto color = DecodeTarget(block, Rgba32FloatInfo, 0u, TiledAttrib3);
        if (const auto skipped = DrawsTruncated(device, color, samples, [&] { Draw(device, color, ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::SampleCoverage), Program(0u), *triangle, samples, &depth); }); !skipped.empty()) return skipped;
        const auto stored = ReadTiledBack(device, color);
        for (std::uint32_t y = 0; y < Height; ++y) {
            for (std::uint32_t x = 0; x < Width; ++x) {
                const auto* texel = stored.data() + (static_cast<std::size_t>(y) * Width + x) * 16u;
                if (std::all_of(texel, texel + 16, [](std::uint8_t byte) { return byte == 0xffu; })) {
                    ++untouched;
                    continue;
                }
                std::array<float, 4> value{};
                std::memcpy(value.data(), texel, sizeof(value));
                const auto mask = static_cast<std::uint32_t>(value[0]);
                Require(value[0] == static_cast<float>(mask) && mask >= 1u && mask <= allSamples && value[1] == 0.0f && value[2] == 0.0f && value[3] == 1.0f, what + "pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") holds (" + std::to_string(value[0]) + ", " + std::to_string(value[1]) + ", " + std::to_string(value[2]) + ", " + std::to_string(value[3]) + ")");
                Require((mask & 1u) != 0, what + "pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") was written with coverage " + std::to_string(mask) + ", which lacks sample 0");
                if (mask == allSamples) ++full;
                else ++partial;
            }
        }
    }
    Require(full != 0 && partial != 0 && full + partial == Width * Height && untouched == Width * Height, what + "two half-covering triangles wrote " + std::to_string(full) + " fully covered and " + std::to_string(partial) + " partly covered pixels and left " + std::to_string(untouched));
    std::uint32_t perSampleWritten = 0;
    for (const auto* triangle : {&HalfTriangle, &OtherHalfTriangle}) {
        Block block(BlockBytes);
        std::fill(block.data, block.data + BlockBytes, std::uint8_t{0xff});
        const auto color = DecodeTarget(block, Rgba32FloatInfo, 0u, TiledAttrib3);
        Draw(device, color, ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::Ancillary), SampleIndexProgram(), *triangle, samples, &depth, true);
        const auto stored = ReadTiledBack(device, color);
        for (std::uint32_t y = 0; y < Height; ++y) {
            for (std::uint32_t x = 0; x < Width; ++x) {
                const auto* texel = stored.data() + (static_cast<std::size_t>(y) * Width + x) * 16u;
                if (std::all_of(texel, texel + 16, [](std::uint8_t byte) { return byte == 0xffu; })) continue;
                std::array<float, 4> value{};
                std::memcpy(value.data(), texel, sizeof(value));
                Require(value == std::array<float, 4>{0.0f, 0.0f, 0.0f, 1.0f}, what + "per sample, pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") holds (" + std::to_string(value[0]) + ", " + std::to_string(value[1]) + ", " + std::to_string(value[2]) + ", " + std::to_string(value[3]) + "), not sample 0's result");
                ++perSampleWritten;
            }
        }
    }
    Require(perSampleWritten == full + partial, what + "per sample, the draws wrote " + std::to_string(perSampleWritten) + " pixels where one invocation per pixel wrote " + std::to_string(full + partial));
    return {};
}

VkPipelineColorBlendAttachmentState AddStep() {
    VkPipelineColorBlendAttachmentState add{};
    add.blendEnable = VK_TRUE;
    add.srcColorBlendFactor = VK_BLEND_FACTOR_CONSTANT_COLOR;
    add.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
    add.colorBlendOp = VK_BLEND_OP_ADD;
    add.srcAlphaBlendFactor = VK_BLEND_FACTOR_CONSTANT_ALPHA;
    add.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    add.alphaBlendOp = VK_BLEND_OP_ADD;
    add.colorWriteMask = 0xf;
    return add;
}

std::string ExpectTruncatedBlend(AgcDriver::VulkanDevice& device, std::uint32_t samples) {
    if (!HasDepthSamples(device, samples)) return "the device has no such depth targets (framebufferDepthSampleCounts)";
    constexpr std::uint32_t texelBytes = 4;
    constexpr std::size_t bytes = std::size_t{Width} * Height * texelBytes;
    const auto depth = MultisampledDepth(samples);
    Block block(BlockBytes);
    const auto before = [](std::uint32_t x, std::uint32_t y) { return std::array<std::uint8_t, texelBytes>{static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(x * 3u + y), static_cast<std::uint8_t>(255u - x - y), static_cast<std::uint8_t>(y * 5u)}; };
    std::vector<std::uint8_t> initial(bytes);
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto texel = before(x, y);
            std::memcpy(initial.data() + (static_cast<std::size_t>(y) * Width + x) * texelBytes, texel.data(), texel.size());
        }
    }
    const auto color = DecodeTarget(block, Rgba8UnormInfo, 0u, TiledAttrib3);
    Require(color.format == VK_FORMAT_R8G8B8A8_UNORM && color.elementBytes == texelBytes && color.bytes == BlockBytes, "truncated coverage with blending: the target decoded to the wrong format");
    StoreTexels(color, initial);
    const auto add = AddStep();
    for (const auto* triangle : {&HalfTriangle, &OtherHalfTriangle, &HalfTriangle}) {
        if (const auto skipped = DrawsTruncated(device, color, samples, [&] { Draw(device, color, ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::SampleCoverage), Program(0u), *triangle, samples, &depth, false, &add); }); !skipped.empty()) return skipped;
    }
    const auto stored = ReadTiledBack(device, color);
    std::array<std::uint32_t, 3> pixels{};
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto* texel = stored.data() + (static_cast<std::size_t>(y) * Width + x) * texelBytes;
            const auto old = before(x, y);
            const std::uint32_t added = static_cast<std::uint32_t>(texel[0]) - old[0];
            Require((added == BlendStep || added == 2u * BlendStep) && texel[1] == old[1] && texel[2] == old[2] && texel[3] == old[3] + added, "truncated coverage with blending at " + std::to_string(samples) + " samples: pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") went from (" + std::to_string(old[0]) + ", " + std::to_string(old[1]) + ", " + std::to_string(old[2]) + ", " + std::to_string(old[3]) + ") to (" + std::to_string(texel[0]) + ", " + std::to_string(texel[1]) + ", " + std::to_string(texel[2]) + ", " + std::to_string(texel[3]) + ")");
            ++pixels[added / BlendStep];
        }
    }
    Require(pixels[1] != 0 && pixels[2] != 0, "truncated coverage with blending: the triangles do not both reach the target");
    return {};
}

std::string ExpectTruncatedReload(AgcDriver::VulkanDevice& device, std::uint32_t samples) {
    if (!HasDepthSamples(device, samples)) return "the device has no such depth targets (framebufferDepthSampleCounts)";
    constexpr std::uint32_t texelBytes = 4;
    constexpr std::size_t bytes = std::size_t{Width} * Height * texelBytes;
    const auto context = AgcDriver::VulkanDeviceTestAccess::Context(device);
    const auto depth = MultisampledDepth(samples);
    const auto add = AddStep();
    const auto coverage = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::SampleCoverage);
    Block block(BlockBytes);
    const auto color = DecodeTarget(block, Rgba8UnormInfo, 0u, TiledAttrib3);
    std::vector<std::uint8_t> expected(bytes);
    const auto fill = [&](std::uint32_t seed) {
        for (std::size_t at = 0; at < bytes; ++at) expected[at] = static_cast<std::uint8_t>((at * 7u + seed) % 128u);
        StoreTexels(color, expected);
    };
    const auto addStep = [&] {
        for (std::size_t at = 0; at < bytes; at += texelBytes) {
            expected[at] = static_cast<std::uint8_t>(expected[at] + BlendStep);
            expected[at + 3u] = static_cast<std::uint8_t>(expected[at + 3u] + BlendStep);
        }
    };
    const auto oneSample = [&] {
        Draw(device, color, coverage, Program(0u), Triangle, 1u, nullptr, false, &add);
        addStep();
    };
    const auto truncated = [&] {
        const auto skipped = DrawsTruncated(device, color, samples, [&] { Draw(device, color, coverage, Program(0u), Triangle, samples, &depth, false, &add); });
        if (skipped.empty()) addStep();
        return skipped;
    };
    const auto check = [&](const std::string& step) {
        const auto stored = ReadTiledBack(device, color);
        const auto wrong = std::ranges::mismatch(stored, expected);
        Require(wrong.in1 == stored.end(), "truncated coverage at " + std::to_string(samples) + " samples, " + step + ": byte " + std::to_string(wrong.in1 - stored.begin()) + " holds " + (wrong.in1 == stored.end() ? std::string{} : std::to_string(*wrong.in1) + ", not " + std::to_string(*wrong.in2)));
    };
    fill(3u);
    oneSample();
    const auto live = AgcDriver::Graphics::StorageTexture::LiveBudgetBytes();
    if (const auto skipped = truncated(); !skipped.empty()) return skipped;
    if ((context.truncatedCoverageSampleCounts & samples) == 0) {
        const auto counted = AgcDriver::Graphics::StorageTexture::LiveBudgetBytes();
        Require(counted >= live + bytes * samples, "the multisampled copy of a one-sample target is not counted in the storage image budget: " + std::to_string(live) + " bytes before it, " + std::to_string(counted) + " after");
    }
    check("the first pass");
    fill(58u);
    truncated();
    check("a pass after a guest write");
    oneSample();
    truncated();
    check("a pass after a one-sample draw");
    return {};
}

std::string ExpectTruncatedDepthTest(AgcDriver::VulkanDevice& device, std::uint32_t samples) {
    if (!HasDepthSamples(device, samples)) return "the device has no such depth targets (framebufferDepthSampleCounts)";
    constexpr float nearDepth = 0.25f;
    constexpr float farDepth = 0.75f;
    const std::string what = "truncated coverage behind a depth test at " + std::to_string(samples) + " samples: ";
    const std::uint32_t allSamples = (1u << samples) - 1u;
    const auto depth = MultisampledDepth(samples);
    const auto coverage = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::SampleCoverage);
    const auto at = [](std::array<std::array<float, 4>, 3> triangle, float z) {
        for (auto& vertex : triangle) vertex[2] = z;
        return triangle;
    };
    const auto everywhereNear = at(Triangle, nearDepth);
    std::vector<std::unique_ptr<Block>> blocks;
    const auto draw = [&](const std::array<std::array<float, 4>, 3>& triangle, DepthRule rule, std::vector<float>& red) -> std::string {
        blocks.push_back(std::make_unique<Block>(BlockBytes));
        auto& block = *blocks.back();
        std::fill(block.data, block.data + BlockBytes, std::uint8_t{0});
        const auto color = DecodeTarget(block, Rgba32FloatInfo, 0u, TiledAttrib3);
        if (const auto skipped = DrawsTruncated(device, color, samples, [&] { Draw(device, color, coverage, Program(0u), triangle, samples, &depth, false, nullptr, rule); }); !skipped.empty()) return skipped;
        const auto stored = ReadTiledBack(device, color);
        red.resize(std::size_t{Width} * Height);
        for (std::size_t pixel = 0; pixel < red.size(); ++pixel) std::memcpy(&red[pixel], stored.data() + pixel * 16u, sizeof(float));
        return {};
    };
    std::uint32_t zeroRejected = 0;
    std::uint32_t othersRejected = 0;
    for (const auto& [farTriangle, otherTriangle] : {std::pair{&HalfTriangle, &OtherHalfTriangle}, std::pair{&OtherHalfTriangle, &HalfTriangle}}) {
        std::vector<float> cleared;
        std::vector<float> farMask;
        std::vector<float> otherMask;
        std::vector<float> tested;
        if (const auto skipped = draw(everywhereNear, {VK_COMPARE_OP_ALWAYS, true}, cleared); !skipped.empty()) return skipped;
        draw(at(*farTriangle, farDepth), {VK_COMPARE_OP_ALWAYS, true}, farMask);
        draw(*otherTriangle, {}, otherMask);
        draw(Triangle, {VK_COMPARE_OP_GREATER, false}, tested);
        for (std::size_t pixel = 0; pixel < tested.size(); ++pixel) {
            const std::string where = "pixel (" + std::to_string(pixel % Width) + ", " + std::to_string(pixel / Width) + ")";
            Require((farMask[pixel] != 0.0f) != (otherMask[pixel] != 0.0f), what + where + " has a sample 0 that is not in exactly one of the two triangles");
            const bool rejectsZero = farMask[pixel] != 0.0f;
            const auto mask = static_cast<std::uint32_t>(rejectsZero ? farMask[pixel] : otherMask[pixel]);
            Require((tested[pixel] == 0.0f) == rejectsZero, what + where + (rejectsZero ? " was written although the depth test rejects its sample 0" : " was not written although its sample 0 passes the depth test"));
            if (mask != allSamples) ++(rejectsZero ? zeroRejected : othersRejected);
        }
    }
    Require(zeroRejected != 0 && othersRejected != 0, what + std::to_string(zeroRejected) + " pixels reject sample 0 and pass others, " + std::to_string(othersRejected) + " pass sample 0 and reject others");
    return {};
}

std::string ExpectOneFragment(AgcDriver::VulkanDevice& device) {
    if (!HasDepthSamples(device, 4u)) return "the device has no four-sample depth targets (framebufferDepthSampleCounts)";
    const auto depth = MultisampledDepth(4u);
    std::array<std::uint32_t, 16> written{};
    std::uint32_t untouched = 0;
    for (const auto* triangle : {&HalfTriangle, &OtherHalfTriangle}) {
        Block block(BlockBytes);
        std::fill(block.data, block.data + BlockBytes, std::uint8_t{0xff});
        const auto color = DecodeTarget(block, Rgba32FloatInfo, 0x2000u, TiledAttrib3);
        Require(color.samples == 1u, "a 4-sample color target with one fragment did not decode as one stored sample");
        if (const auto skipped = DrawsTruncated(device, color, 4u, [&] { Draw(device, color, ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::SampleCoverage), Program(0u), *triangle, 4u, &depth); }); !skipped.empty()) return skipped;
        const auto stored = ReadTiledBack(device, color);
        for (std::uint32_t y = 0; y < Height; ++y) {
            for (std::uint32_t x = 0; x < Width; ++x) {
                const auto* texel = stored.data() + (static_cast<std::size_t>(y) * Width + x) * 16u;
                if (std::all_of(texel, texel + 16, [](std::uint8_t byte) { return byte == 0xffu; })) {
                    ++untouched;
                    continue;
                }
                std::array<float, 4> value{};
                std::memcpy(value.data(), texel, sizeof(value));
                const auto mask = static_cast<std::uint32_t>(value[0]);
                Require(value[0] == static_cast<float>(mask) && mask >= 1u && mask <= 15u && value[1] == 0.0f && value[2] == 0.0f && value[3] == 1.0f, "one-fragment coverage: pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") holds (" + std::to_string(value[0]) + ", " + std::to_string(value[1]) + ", " + std::to_string(value[2]) + ", " + std::to_string(value[3]) + ")");
                ++written[mask];
            }
        }
    }
    std::uint32_t withoutSampleZero = 0;
    std::uint32_t partial = 0;
    for (std::uint32_t mask = 1; mask < 16u; ++mask) {
        if ((mask & 1u) == 0) withoutSampleZero += written[mask];
        else if (mask != 15u) partial += written[mask];
    }
    Require(withoutSampleZero == 0, "one-fragment coverage: " + std::to_string(withoutSampleZero) + " pixels whose coverage lacks sample 0 were written into the one fragment");
    Require(written[15] != 0 && partial != 0 && untouched != 0, "one-fragment coverage: two half-covering triangles wrote " + std::to_string(written[15]) + " fully covered and " + std::to_string(partial) + " partly covered pixels and left " + std::to_string(untouched) + " untouched");
    return {};
}

}

int main() {
    try {
        using ShaderRecompiler::PixelInput;
        using ShaderRecompiler::PixelInputBit;
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Expect(*device, PixelInputBit(PixelInput::SampleCoverage), 0u, "SAMPLE_COVERAGE alone");
        Expect(*device, PixelInputBit(PixelInput::PerspectiveCenter) | PixelInputBit(PixelInput::SampleCoverage), 2u, "SAMPLE_COVERAGE after the perspective center");
        Expect(*device, PixelInputBit(PixelInput::Ancillary) | PixelInputBit(PixelInput::SampleCoverage), 1u, "SAMPLE_COVERAGE after ANCILLARY");
        if (!ExpectMerged(*device)) std::puts("merged coverage not tested: the device lacks VK_NV_framebuffer_mixed_samples with merged coverage reduction");
        for (const std::uint32_t samples : {2u, 4u, 8u}) {
            if (const auto skipped = ExpectTruncated(*device, samples); !skipped.empty()) std::printf("truncated coverage not tested at %u samples: %s\n", samples, skipped.c_str());
            if (const auto skipped = ExpectTruncatedReload(*device, samples); !skipped.empty()) std::printf("truncated coverage of a changed target not tested at %u samples: %s\n", samples, skipped.c_str());
            if (const auto skipped = ExpectTruncatedBlend(*device, samples); !skipped.empty()) std::printf("truncated coverage with blending not tested at %u samples: %s\n", samples, skipped.c_str());
            if (const auto skipped = ExpectTruncatedDepthTest(*device, samples); !skipped.empty()) std::printf("truncated coverage behind a depth test not tested at %u samples: %s\n", samples, skipped.c_str());
        }
        if (const auto skipped = ExpectOneFragment(*device); !skipped.empty()) std::printf("one-fragment coverage not tested: %s\n", skipped.c_str());
        std::puts("pixel sample coverage tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
