#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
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
#include <iostream>
#include <limits>
#include <span>
#include <string>
#include <string_view>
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
constexpr std::uint32_t BlendClampBit = 0x8000u;
constexpr std::uint32_t RoundModeBit = 0x40000u;
constexpr std::uint32_t LinearAttrib3 = 0x09000000u;
constexpr std::uint32_t TiledAttrib3 = 0x4dc6c000u;
constexpr std::uint32_t Float32Export = 9;
constexpr std::uint32_t Float16Export = 4;

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};

constexpr std::array<std::array<float, 4>, 3> Triangle{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}
}};

alignas(256) std::array<std::array<std::uint32_t, 64>, 256> Programs{};
std::size_t programCount = 0;

struct Golden {
    std::array<float, 4> rgba;
    std::uint16_t word;
    std::uint16_t truncatedWord;
};

std::uint32_t Half(float value) {
    Require(value == 0.0f || (value >= 0.0625f && value <= 1.0f), "the test's half values are normal and at most 1");
    if (value == 0.0f) return 0;
    const auto bits = std::bit_cast<std::uint32_t>(value);
    Require((bits & 0x1fffu) == 0, "the test's half values are exact");
    return ((((bits >> 23u) & 0xffu) - 112u) << 10u) | ((bits >> 13u) & 0x3ffu);
}

std::span<const std::uint32_t> Program(const std::array<std::uint32_t, 4>& vgprs, bool compressed) {
    Require(programCount < Programs.size(), "too many test programs");
    auto& code = Programs[programCount++];
    std::size_t at = 0;
    for (std::uint32_t vgpr = 0; vgpr < (compressed ? 2u : 4u); ++vgpr) {
        code[at++] = 0x7e0002ffu | ((4u + vgpr) << 17u);
        code[at++] = vgprs[vgpr];
    }
    code[at++] = compressed ? 0xf8001c0fu : 0xf800180fu;
    code[at++] = compressed ? 0x00000504u : 0x07060504u;
    code[at++] = 0xbf810000u;
    return std::span<const std::uint32_t>(code.data(), at);
}

std::span<const std::uint32_t> Float32Program(std::array<float, 4> rgba) {
    return Program({std::bit_cast<std::uint32_t>(rgba[0]), std::bit_cast<std::uint32_t>(rgba[1]), std::bit_cast<std::uint32_t>(rgba[2]), std::bit_cast<std::uint32_t>(rgba[3])}, false);
}

std::span<const std::uint32_t> Float16Program(std::array<float, 4> rgba) {
    return Program({Half(rgba[0]) | (Half(rgba[1]) << 16u), Half(rgba[2]) | (Half(rgba[3]) << 16u), 0, 0}, true);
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

AgcDriver::Graphics::ColorTarget DecodeTargetInfo(const Block& block, std::uint32_t attrib3, std::uint32_t info, std::uint32_t sampleShift = 0) {
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(block.Address() >> 8u);
    cx[0x31b] = 0;
    cx[0x31c] = info;
    cx[0x31d] = (sampleShift << 12u) | (sampleShift << 15u);
    cx[0x3b0] = ((Width - 1u) << 14u) | (Height - 1u);
    cx[0x3b8] = attrib3;
    cx[0x390] = static_cast<std::uint32_t>(block.Address() >> 40u);
    return AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
}

AgcDriver::Graphics::ColorTarget DecodeTarget(const Block& block, std::uint32_t attrib3, std::uint32_t swap, bool truncate = false, std::uint32_t sampleShift = 0) {
    auto color = DecodeTargetInfo(block, attrib3, Unorm4_4_4_4Info | (swap << 11u) | (truncate ? RoundModeBit : 0u), sampleShift);
    Require(color.format == VK_FORMAT_R16_UINT && color.elementBytes == 2 && color.packing == (truncate ? ShaderRecompiler::ColorExportPacking::Unorm4_4_4_4Truncated : ShaderRecompiler::ColorExportPacking::Unorm4_4_4_4) && color.samples == 1u << sampleShift && (color.bytes << sampleShift) == block.bytes, "the 4_4_4_4 unorm target did not decode as a packed R16_UINT target");
    return color;
}

void Draw(AgcDriver::VulkanDevice& device, const AgcDriver::Graphics::ColorTarget& color, std::uint32_t exportFormat, std::span<const std::uint32_t> pixelCode, std::uint16_t sampleMask = 0xffffu) {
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
    state.blends = {blend};
    state.blend = blend;
    state.blendConstants = {};
    state.samples = color.samples;
    state.quadSampleMask.fill(sampleMask);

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
    const ShaderRecompiler::SrtRuntime runtime{};
    const auto materialize = [&](const ShaderRecompiler::RecompileRequest& request) {
        const auto invocation = AgcDriver::DriverDetail::InvocationFor(snapshot, 0, request);
        return invocation.Materialize(*invocation.Capture(runtime));
    };
    const auto pixelResult = materialize(fragment);
    auto unpacked = fragment;
    unpacked.context.pixel->targetExportPacking.fill(ShaderRecompiler::ColorExportPacking::None);
    const auto plain = materialize(unpacked);
    Require(pixelResult->variantId == ShaderRecompiler::GetPreparedArtifact(*handle).variantId && plain->variantId == pixelResult->variantId, "the draw did not use the registered pixel shader");
    const bool packs = fragment.context.pixel->targetExportPacking != unpacked.context.pixel->targetExportPacking;
    Require((plain->PipelineVariantId() != pixelResult->PipelineVariantId()) == packs && materialize(fragment)->PipelineVariantId() == pixelResult->PipelineVariantId(), "the unorm packing did not key its own specialization");
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertexResult, 0},
        {ShaderStage::Fragment, pixelResult.get(), PixelPushOffset(vertexPush, target)}
    }};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Triangle.size()), 0, 1, 0, false};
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

std::vector<std::uint16_t> Fill(Block& block) {
    std::vector<std::uint16_t> words(block.bytes / 2u);
    for (std::size_t index = 0; index < words.size(); ++index) words[index] = static_cast<std::uint16_t>((index * 0x9e3779b9u) >> 11u);
    std::memcpy(block.data, words.data(), block.bytes);
    return words;
}

std::string Describe(std::array<float, 4> rgba) {
    char text[112];
    std::snprintf(text, sizeof(text), "(%.9g, %.9g, %.9g, %.9g)", rgba[0], rgba[1], rgba[2], rgba[3]);
    return text;
}

void TargetTests(AgcDriver::VulkanDevice& device, Block& block, std::uint32_t attrib3, ColorTileMode mode, const char* kind, bool truncate) {
    const ColorTargetLayout layout(Width, Height, mode, 2);
    Require(layout.Bytes() == block.bytes, "the test surface size disagrees with its layout");
    const auto color = DecodeTarget(block, attrib3, 2u, truncate);
    auto before = Fill(block);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float infinity = std::numeric_limits<float>::infinity();
    const std::array<Golden, 12> float32Cases{{
        {{1.0f, 0.0f, 0.0f, 0.0f}, 0xf000u, 0xf000u},
        {{0.0f, 1.0f, 0.0f, 0.0f}, 0x0f00u, 0x0f00u},
        {{0.0f, 0.0f, 1.0f, 0.0f}, 0x00f0u, 0x00f0u},
        {{0.0f, 0.0f, 0.0f, 1.0f}, 0x000fu, 0x000fu},
        {{1.0f, 1.0f, 1.0f, 1.0f}, 0xffffu, 0xffffu},
        {{1.0f, 0.5f, 0.0f, 0.25f}, 0xf804u, 0xf703u},
        {{0.0f, 1.0f, 0.5f, 0.25f}, 0x0f84u, 0x0f73u},
        {{nan, -1.0f, 2.0f, infinity}, 0x00ffu, 0x00ffu},
        {{1.0f / 15.0f, 2.0f / 15.0f, 7.0f / 15.0f, 14.0f / 15.0f}, 0x127eu, 0x127eu},
        {{0.1f, 0.7f, 0.9f, 0.3f}, 0x2ad5u, 0x1ad4u},
        {{-infinity, std::numeric_limits<float>::min(), 0.999999940f, std::numeric_limits<float>::denorm_min()}, 0x00f0u, 0x00e0u},
        {{std::bit_cast<float>(0x3d888888u), std::bit_cast<float>(0x3d888889u), std::bit_cast<float>(0x3f088888u), std::bit_cast<float>(0x3f088889u)}, 0x1188u, 0x0178u},
    }};
    for (const auto& golden : float32Cases) {
        Draw(device, color, Float32Export, Float32Program(golden.rgba));
        ExpectSurface(device, block, layout, before, truncate ? golden.truncatedWord : golden.word, std::string("a 32_ABGR export of ") + Describe(golden.rgba) + " into a " + kind + " 4_4_4_4 unorm target");
        before = ReadBack(device, block);
    }
    const std::array<Golden, 7> float16Cases{{
        {{1.0f, 0.0f, 0.0f, 0.0f}, 0xf000u, 0xf000u},
        {{0.0f, 1.0f, 0.0f, 0.0f}, 0x0f00u, 0x0f00u},
        {{0.0f, 0.0f, 1.0f, 0.0f}, 0x00f0u, 0x00f0u},
        {{0.0f, 0.0f, 0.0f, 1.0f}, 0x000fu, 0x000fu},
        {{1.0f, 1.0f, 1.0f, 1.0f}, 0xffffu, 0xffffu},
        {{1.0f, 0.5f, 0.0f, 0.25f}, 0xf804u, 0xf703u},
        {{0.5f, 0.75f, 0.125f, 0.25f}, 0x8b24u, 0x7b13u},
    }};
    for (const auto& golden : float16Cases) {
        Draw(device, color, Float16Export, Float16Program(golden.rgba));
        ExpectSurface(device, block, layout, before, truncate ? golden.truncatedWord : golden.word, std::string("an FP16_ABGR export of ") + Describe(golden.rgba) + " into a " + kind + " 4_4_4_4 unorm target");
        before = ReadBack(device, block);
    }
    const auto distinctChannels = Float32Program({1.0f / 15.0f, 2.0f / 15.0f, 7.0f / 15.0f, 14.0f / 15.0f});
    for (const auto& [swap, word] : {std::pair{1u, 0xe127u}, std::pair{0u, 0xe721u}, std::pair{3u, 0x721eu}}) {
        Draw(device, DecodeTarget(block, attrib3, swap), Float32Export, distinctChannels);
        ExpectSurface(device, block, layout, before, word, "a 4_4_4_4 unorm target with component swap " + std::to_string(swap));
    }
}

std::uint32_t Average(const std::vector<std::array<std::uint32_t, 4>>& codes, std::size_t field, bool truncate) {
    std::uint32_t sum = 0;
    for (const auto& sample : codes) sum += sample[field];
    const auto count = static_cast<std::uint32_t>(codes.size());
    return (sum + (truncate ? 0u : count / 2u)) / count;
}

void ResolveCase(AgcDriver::VulkanDevice& device, std::uint32_t sampleShift, bool truncate, const std::vector<std::array<std::uint32_t, 4>>& codes, const std::string& what) {
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 2);
    Block source(layout.Bytes() << sampleShift);
    Block resolved(layout.Bytes());
    std::memset(source.data, 0, source.bytes);
    std::memset(resolved.data, 0x5a, resolved.bytes);
    const auto multisampled = DecodeTarget(source, TiledAttrib3, 2u, truncate, sampleShift);
    for (std::uint32_t sample = 0; sample < (1u << sampleShift); ++sample) {
        std::array<float, 4> rgba{};
        for (std::size_t field = 0; field < 4; ++field) rgba[field] = (static_cast<float>(codes[sample][field]) + 0.25f) / 15.0f;
        Draw(device, multisampled, Float32Export, Float32Program(rgba), static_cast<std::uint16_t>(1u << sample));
    }
    AgcDriver::Graphics::ColorMetadataPass pass{};
    pass.mode = AgcDriver::Graphics::ColorMetadataPass::Mode::Resolve;
    pass.source = multisampled;
    pass.targets = {DecodeTarget(resolved, TiledAttrib3, 2u, truncate)};
    device.ColorMetadataPass(pass);
    const auto word = (Average(codes, 0, truncate) << 12u) | (Average(codes, 1, truncate) << 8u) | (Average(codes, 2, truncate) << 4u) | Average(codes, 3, truncate);
    ExpectSurface(device, resolved, layout, std::vector<std::uint16_t>(resolved.bytes / 2u, 0u), word, what + (truncate ? " with ROUND_MODE 1" : " with ROUND_MODE 0"));
    AgcDriver::Graphics::ClearMultisampleTargets(device.Device());
}

void ResolveCaseIfSupported(AgcDriver::VulkanDevice& device, std::uint32_t sampleShift, bool truncate, const std::vector<std::array<std::uint32_t, 4>>& codes, const std::string& what) {
    try {
        ResolveCase(device, sampleShift, truncate, codes, what);
    } catch (const std::runtime_error& error) {
        if (std::string_view(error.what()) != "AGC graphics: the device cannot render color with the target's sample count") throw;
        std::printf("%s skipped, the device lacks color attachments with that sample count\n", what.c_str());
    }
}

void ResolveTests(AgcDriver::VulkanDevice& device, bool truncate) {
    ResolveCaseIfSupported(device, 1u, truncate, {{7u, 0u, 4u, 15u}, {8u, 15u, 4u, 14u}}, "a CB resolve of a two-sample 4_4_4_4 unorm target");
    ResolveCaseIfSupported(device, 2u, truncate, {{1u, 0u, 15u, 3u}, {2u, 0u, 15u, 5u}, {2u, 1u, 15u, 7u}, {2u, 1u, 14u, 9u}}, "a CB resolve of a four-sample 4_4_4_4 unorm target");
    ResolveCaseIfSupported(device, 3u, truncate, {{0u, 15u, 1u, 12u}, {1u, 15u, 0u, 12u}, {2u, 15u, 0u, 12u}, {3u, 15u, 0u, 12u}, {4u, 15u, 0u, 12u}, {5u, 15u, 0u, 12u}, {6u, 15u, 0u, 12u}, {7u, 15u, 0u, 13u}},
        "a CB resolve of an eight-sample 4_4_4_4 unorm target");
}

struct UnormTarget {
    const char* name;
    std::uint32_t format;
    std::uint32_t elementBytes;
    std::array<std::uint32_t, 4> bits;
    std::uint32_t swap = 0;
    bool packed = false;
};

std::uint64_t UnormElement(const UnormTarget& target, std::array<float, 4> rgba, bool truncate) {
    constexpr std::array<std::array<std::size_t, 4>, 4> channels{{{0, 1, 2, 3}, {2, 1, 0, 3}, {3, 2, 1, 0}, {3, 0, 1, 2}}};
    std::uint64_t element = 0;
    std::uint32_t offset = 0;
    for (std::size_t component = 0; component < rgba.size(); ++component) {
        const auto maximum = (1u << target.bits[component]) - 1u;
        const auto scaled = std::clamp(static_cast<double>(rgba[channels[target.swap][component]]), 0.0, 1.0) * maximum;
        element |= static_cast<std::uint64_t>(truncate ? std::floor(scaled) : std::floor(scaled + 0.5)) << offset;
        offset += target.bits[component];
    }
    return element;
}

void UnormTargetTests(AgcDriver::VulkanDevice& device, const UnormTarget& target, bool truncatePacked = false) {
    const ColorTargetLayout layout(Width, Height, ColorTileMode::Linear, target.elementBytes);
    Block block(layout.Bytes());
    constexpr float belowOne = 0.999999940f;
    const std::array<std::pair<std::uint32_t, std::array<float, 4>>, 6> cases{{
        {Float32Export, {belowOne, belowOne, belowOne, belowOne}},
        {Float32Export, {belowOne, 0.71f, 0.91f, belowOne}},
        {Float32Export, {0.31f, belowOne, 2.0f, 0.62f}},
        {Float32Export, {1.0f, 0.0f, -1.0f, 1.0f}},
        {Float16Export, {0.9990234375f, 0.75f, 0.625f, 0.9990234375f}},
        {Float32Export, {0.5f, 0.5f, 0.5f, 0.5f}},
    }};
    for (const bool truncate : {false, true}) {
        if (target.packed && truncate != truncatePacked) continue;
        const auto color = DecodeTargetInfo(block, LinearAttrib3, BlendClampBit | (target.format << 2u) | (target.swap << 11u) | (truncate ? RoundModeBit : 0u));
        for (const auto& [exportFormat, rgba] : std::span(cases).first(truncate || target.packed ? cases.size() : 1u)) {
            std::memset(block.data, 0x5a, block.bytes);
            Draw(device, color, exportFormat, exportFormat == Float16Export ? Float16Program(rgba) : Float32Program(rgba));
            const auto stored = ReadBack(device, block);
            const auto expected = UnormElement(target, rgba, truncate);
            for (std::uint32_t y = 0; y < Height; ++y) {
                for (std::uint32_t x = 0; x < ScissorWidth; ++x) {
                    std::uint64_t element = 0;
                    std::memcpy(&element, reinterpret_cast<const std::uint8_t*>(stored.data()) + layout.Offset(x, y), target.elementBytes);
                    if (element == expected) continue;
                    char detail[128];
                    std::snprintf(detail, sizeof(detail), " with ROUND_MODE %u: pixel (%u, %u) holds 0x%llx, expected 0x%llx", truncate ? 1u : 0u, x, y, static_cast<unsigned long long>(element), static_cast<unsigned long long>(expected));
                    throw std::runtime_error("an export of " + Describe(rgba) + " into a " + target.name + " unorm target with component swap " + std::to_string(target.swap) + detail);
                }
            }
        }
        AgcDriver::Graphics::State state{};
        state.colors = {color};
        state.blends.resize(1);
        const auto opaque = AgcDriver::Graphics::ExportPackings(state)[0];
        state.blends[0].blendEnable = VK_TRUE;
        const auto blended = AgcDriver::Graphics::ExportPackings(state)[0];
        if (target.packed) {
            Require(opaque == color.packing && blended == color.packing, "the draw lost the packed target's export mode");
        } else {
            Require(ShaderRecompiler::TruncatesUnorm(opaque) == truncate && blended == ShaderRecompiler::ColorExportPacking::None, std::string("a ") + target.name + " unorm target did not select its rounding mode");
        }
    }
}

}

int main(int argc, char** argv) {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (argc == 2 && std::string_view(argv[1]) == "round-mode-1010102") {
            for (std::uint32_t swap = 0; swap < 4; ++swap) {
                UnormTargetTests(*device, {"10_10_10_2", 8, 4, {2, 10, 10, 10}, swap, true}, true);
            }
            std::puts("10_10_10_2 UNORM ROUND_MODE full writes passed for all four component swaps");
            return 0;
        }
        Block linear(ColorTargetLayout(Width, Height, ColorTileMode::Linear, 2).Bytes());
        TargetTests(*device, linear, LinearAttrib3, ColorTileMode::Linear, "linear", false);
        TargetTests(*device, linear, LinearAttrib3, ColorTileMode::Linear, "linear ROUND_MODE 1", true);
        ResolveTests(*device, false);
        ResolveTests(*device, true);
        constexpr std::array<UnormTarget, 9> unormTargets{{
            {"8", 1, 1, {8, 0, 0, 0}},
            {"16", 2, 2, {16, 0, 0, 0}},
            {"8_8", 3, 2, {8, 8, 0, 0}},
            {"16_16", 5, 4, {16, 16, 0, 0}},
            {"2_10_10_10", 9, 4, {10, 10, 10, 2}},
            {"8_8_8_8", 10, 4, {8, 8, 8, 8}},
            {"16_16_16_16", 12, 8, {16, 16, 16, 16}},
            {"5_6_5", 16, 2, {5, 6, 5, 0}},
            {"1_5_5_5", 17, 2, {5, 5, 5, 1}},
        }};
        for (const auto& target : unormTargets) UnormTargetTests(*device, target);
        for (std::uint32_t swap = 0; swap < 4; ++swap) UnormTargetTests(*device, {"10_10_10_2", 8, 4, {2, 10, 10, 10}, swap, true});
        std::puts("4_4_4_4 (draws and CB resolves) and rounding or truncating unorm color target tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
