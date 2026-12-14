#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderInputState.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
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
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Side = 128;
constexpr std::uint32_t Scissor = 64;
constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Format8888Unorm = 56;
constexpr std::uint32_t TileRenderTarget64KB = 0x1b;
constexpr std::uint32_t Type2D = 9;
constexpr std::size_t SurfaceBytes = 65536;
constexpr std::size_t UnalignedKeys = SurfaceBytes / 256;
constexpr std::size_t AlignedKeys = 4096;
constexpr std::size_t KeysOffset = SurfaceBytes;
constexpr std::size_t KeyRegion = 2 * AlignedKeys;
constexpr std::size_t OutputOffset = SurfaceBytes + 0x8000;
constexpr std::size_t BlockBytes = 2 * 65536;
constexpr std::uint8_t PastKeys = 0x5a;
constexpr std::uint8_t StaleTexel = 0x55;

alignas(256) constexpr std::array<std::uint32_t, 8> WriteCode{
    0x7e020280, 0x7e0402f2, 0x7e0602f2, 0x7e0802f2, 0x7e0a02f2, 0xf0201f08, 0x00010200, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 11> SampleSecondTexelCode{
    0x34060084, 0x7e2802ff, 0x3c400000, 0x7e2a02ff, 0x3b800000, 0xf09c0f08, 0x00610a14, 0xbf8c3f70,
    0xe0781000, 0x80000a03, 0xbf810000,
};

constexpr std::array<std::uint32_t, 4> PointSampler{0x00000092u, 0x00fff000u, 0u, 0u};

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};

constexpr std::array<std::array<float, 4>, 3> Triangle{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}
}};

alignas(256) constexpr std::array<std::uint32_t, 11> HalfPixelCode{
    0x7e0002ffu | (4u << 17u), 0x3f000000u,
    0x7e0002ffu | (5u << 17u), 0x3f000000u,
    0x7e0002ffu | (6u << 17u), 0x3f000000u,
    0x7e0002ffu | (7u << 17u), 0x3f000000u,
    0xf800180fu, 0x07060504u, 0xbf810000u,
};

std::uint64_t AddressOf(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

class GuestBlock {
public:
    explicit GuestBlock(bool watch) : watched(watch) {
#ifdef _WIN32
        if (watched) {
            block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, 65536));
            if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, PAGE_READWRITE, BlockBytes);
        } else {
            block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        }
#else
        if (watched) {
            constexpr std::uintptr_t alignment = 65536;
            void* mapped = mmap(nullptr, BlockBytes + alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (mapped != MAP_FAILED) {
                const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
                const auto aligned = (begin + alignment - 1) & ~(alignment - 1);
                if (aligned != begin) munmap(mapped, aligned - begin);
                if (aligned + BlockBytes != begin + BlockBytes + alignment) munmap(reinterpret_cast<void*>(aligned + BlockBytes), begin + alignment - aligned);
                block = reinterpret_cast<std::uint8_t*>(aligned);
                GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, BlockBytes);
            }
        } else {
            block = static_cast<std::uint8_t*>(std::aligned_alloc(65536, BlockBytes));
        }
#endif
        Require(block != nullptr, "DCC key pipe alignment: cannot allocate the guest block");
        Require(!watched || AgcDriver::GuestMemory::Watched(AddressOf(block), BlockBytes), "DCC key pipe alignment: the watched guest block is not write-watched");
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    ~GuestBlock() {
        AgcDriver::Graphics::StorageTexture::FlushPending(AddressOf(block), BlockBytes, nullptr, "test release");
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        if (watched) {
            GuestArena::GuestArenaReset_nid_postfix(block, BlockBytes);
            GuestArena::GuestArenaRelease_nid_postfix(block, BlockBytes);
        } else {
            VirtualFree(block, 0, MEM_RELEASE);
        }
#else
        if (watched) {
            munmap(block, BlockBytes);
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, BlockBytes);
        } else {
            std::free(block);
        }
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* Texels() { return block; }
    std::uint8_t* Keys() { return block + KeysOffset; }
    float* Output() { return reinterpret_cast<float*>(block + OutputOffset); }

private:
    bool watched;
    std::uint8_t* block = nullptr;
};

struct KeyCode {
    std::uint8_t key;
    const char* name;
    std::array<std::uint8_t, 4> texel;
};

constexpr KeyCode Clear0000{0x00, "0000", {0x00, 0x00, 0x00, 0x00}};
constexpr KeyCode Clear0001{0x40, "0001", {0x00, 0x00, 0x00, 0xff}};
constexpr KeyCode Clear1110{0x80, "1110", {0xff, 0xff, 0xff, 0x00}};
constexpr KeyCode Clear1111{0xc0, "1111", {0xff, 0xff, 0xff, 0xff}};

struct Step {
    bool pipeAligned;
    const KeyCode* keys;
};

using Texel = std::array<double, 4>;

Texel ClearTexel(const KeyCode& code) {
    return {static_cast<double>(code.texel[0]), static_cast<double>(code.texel[1]), static_cast<double>(code.texel[2]), static_cast<double>(code.texel[3])};
}

Texel HalfOver(const Texel& destination) {
    Texel result{};
    for (std::size_t channel = 0; channel < 4; ++channel) result[channel] = (0.5 + 0.5 * destination[channel] / 255.0) * 255.0;
    return result;
}

std::string Name(bool pipeAligned) {
    return pipeAligned ? "pipe-aligned" : "unaligned";
}

void PrepareMemory(GuestBlock& block, const Step& step) {
    const auto count = step.pipeAligned ? AlignedKeys : UnalignedKeys;
    std::memset(block.Texels(), StaleTexel, SurfaceBytes);
    std::memset(block.Keys(), step.keys->key, count);
    std::memset(block.Keys() + count, PastKeys, KeyRegion - count);
    AgcDriver::GuestMemory::BumpCollectEpoch();
}

struct KeySpan {
    std::size_t uncompressed;
    std::size_t untouchedFrom;
};

KeySpan StepKeys(std::size_t keys) {
    return {keys, keys};
}

KeySpan PendingStepKeys(std::size_t previous, std::size_t own) {
    return {previous, std::max(previous, own)};
}

void RequireMemory(AgcDriver::VulkanDevice& device, GuestBlock& block, KeySpan span, const std::string& what, auto&& expected) {
    AgcDriver::Graphics::StorageTexture::FlushPending(AddressOf(block.Texels()), SurfaceBytes, nullptr, "test read-back");
    device.WaitIdle();
    std::vector<std::byte> texels(SurfaceBytes);
    AgcDriver::GuestMemory::Read(AddressOf(block.Texels()), texels, 4);
    const AgcDriver::Graphics::ColorTargetLayout layout(Side, Side, AgcDriver::Graphics::ColorTileMode::RenderTarget, 4);
    Require(layout.Bytes() == SurfaceBytes, "DCC key pipe alignment: the 128x128 SW_64KB_R_X layout is not 64 KiB");
    for (std::uint32_t y = 0; y < Side; ++y) {
        for (std::uint32_t x = 0; x < Side; ++x) {
            const Texel want = expected(x, y);
            const auto offset = layout.Offset(x, y);
            for (std::size_t channel = 0; channel < 4; ++channel) {
                const auto actual = static_cast<double>(std::to_integer<std::uint8_t>(texels[offset + channel]));
                if (std::fabs(actual - want[channel]) > 1.0) {
                    char text[160];
                    std::snprintf(text, sizeof(text), ": texel (%u, %u) channel %zu holds %.0f, expected %.2f", x, y, channel, actual, want[channel]);
                    throw std::runtime_error(what + text);
                }
            }
        }
    }
    std::vector<std::byte> keys(KeyRegion);
    AgcDriver::GuestMemory::Read(AddressOf(block.Keys()), keys, 1);
    const auto at = [&](std::size_t offset) { return keys.begin() + static_cast<std::ptrdiff_t>(offset); };
    const auto uncompressed = static_cast<std::size_t>(std::count(keys.begin(), at(span.uncompressed), std::byte{0xff}));
    const auto either = static_cast<std::size_t>(std::count_if(at(span.uncompressed), at(span.untouchedFrom), [](std::byte key) { return key == std::byte{0xff} || key == std::byte{PastKeys}; }));
    const auto kept = static_cast<std::size_t>(std::count(at(span.untouchedFrom), keys.end(), std::byte{PastKeys}));
    Require(uncompressed == span.uncompressed, what + ": " + std::to_string(uncompressed) + " of its " + std::to_string(span.uncompressed) + " DCC keys are uncompressed");
    Require(either == span.untouchedFrom - span.uncompressed, what + ": " + std::to_string(span.untouchedFrom - span.uncompressed - either) + " of the key bytes " + std::to_string(span.uncompressed) + " to " + std::to_string(span.untouchedFrom) + " are neither uncompressed nor unchanged");
    Require(kept == KeyRegion - span.untouchedFrom, what + ": changed " + std::to_string(KeyRegion - span.untouchedFrom - kept) + " of the " + std::to_string(KeyRegion - span.untouchedFrom) + " bytes after its " + std::to_string(span.untouchedFrom) + " DCC keys");
}

AgcDriver::Graphics::ColorTarget DecodeTarget(GuestBlock& block, bool pipeAligned) {
    const auto surface = AddressOf(block.Texels());
    const auto meta = AddressOf(block.Keys());
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(surface >> 8u);
    cx[0x390] = static_cast<std::uint32_t>(surface >> 40u);
    cx[0x31b] = 0;
    cx[0x31c] = 0x10028028u;
    cx[0x31d] = 0;
    cx[0x3b0] = ((Side - 1u) << 14u) | (Side - 1u);
    cx[0x3b8] = 0x9000000u | (TileRenderTarget64KB << 14u) | (pipeAligned ? 1u << 30u : 0u);
    cx[0x325] = static_cast<std::uint32_t>(meta >> 8u);
    cx[0x3a8] = static_cast<std::uint32_t>(meta >> 40u);
    const auto color = AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
    const auto keyCount = AgcDriver::Graphics::DccKeyCount(AgcDriver::Graphics::SurfaceForTarget(color), color.bytes);
    Require(color.format == VK_FORMAT_R8G8B8A8_UNORM && color.bytes == SurfaceBytes && color.mipCount == 1 && color.dccAddress == meta && color.dccAlphaOnMsb && color.dccPipeAligned == pipeAligned && AgcDriver::Graphics::SurfaceForTarget(color).dccPipeAligned == pipeAligned, "a one-mip DCC 8_8_8_8 UNORM target with " + Name(pipeAligned) + " keys did not decode with its keys, their alignment and its alpha on the last channel");
    Require(keyCount == (pipeAligned ? AlignedKeys : UnalignedKeys), "a 128x128 SW_64KB_R_X target with " + Name(pipeAligned) + " keys covers " + std::to_string(keyCount) + " DCC keys");
    return color;
}

void Draw(AgcDriver::VulkanDevice& device, const AgcDriver::Graphics::ColorTarget& color) {
    const auto target = device.Target();
    constexpr std::uint32_t waveSize = 64;
    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto address = AddressOf(Triangle.data());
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
    state.color = state.colors.front();
    state.hasColorTarget = true;
    state.renderExtent = {Side, Side};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(Side), static_cast<float>(Side), -static_cast<float>(Side), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {Scissor, Side}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    VkPipelineColorBlendAttachmentState blend{};
    blend.blendEnable = VK_TRUE;
    blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    blend.colorBlendOp = VK_BLEND_OP_ADD;
    blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    blend.alphaBlendOp = VK_BLEND_OP_ADD;
    blend.colorWriteMask = 0xf;
    state.blends = {blend};
    state.blend = blend;
    state.blendConstants = {};

    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(HalfPixelCode.data()), std::as_bytes(std::span(HalfPixelCode))}}};
    const AgcDriver::Registers pixelContext{{0x1b6, 0x8000}, {0x1b3, 0}, {0x1b4, 0}, {0x203, 0}, {0x1c5, 9}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(HalfPixelCode.data()), HalfPixelCode, 0, {}},
        {waveSize, 0, {}, std::nullopt, AgcDriver::Graphics::DecodePixelStageInfo(pixelContext, {}), std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    fragment.useCache = false;
    fragment.context.pixel = AgcDriver::Graphics::DecodePixelStageInfo(pixelContext, AgcDriver::Graphics::ExportMappings(state));
    Require(AgcDriver::Graphics::ExportTargetMerges(state).empty(), "the clamped blend into the DCC target merges in the shader");
    const auto pixelResult = ShaderRecompiler::Recompile(fragment);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertexResult, 0},
        {ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)}
    }};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Triangle.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
}

std::array<std::uint32_t, 8> TextureDescriptor(GuestBlock& block, bool pipeAligned) {
    const auto address = AddressOf(block.Texels());
    const auto meta = AddressOf(block.Keys()) >> 8u;
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format8888Unorm << 20u) | (((Side - 1u) & 3u) << 30u),
        ((Side - 1u) >> 2u) | ((Side - 1u) << 14u),
        0xfacu | (TileRenderTarget64KB << 20u) | (Type2D << 28u),
        0u,
        0u,
        (pipeAligned ? 1u << 19u : 0u) | (1u << 20u) | (1u << 21u) | (1u << 22u) | (static_cast<std::uint32_t>(meta & 0xffu) << 24u),
        static_cast<std::uint32_t>(meta >> 8u),
    };
}

void Dispatch(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData) {
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
}

void Store(AgcDriver::VulkanDevice& device, const std::array<std::uint32_t, 8>& texture) {
    std::vector<std::uint32_t> userData(16, 0u);
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    Dispatch(device, WriteCode, userData);
}

std::array<float, 4> SampleSecondTexel(AgcDriver::VulkanDevice& device, GuestBlock& block, const std::array<std::uint32_t, 8>& texture) {
    auto* output = block.Output();
    std::fill(output, output + Threads * 4u, -1.0f);
    const auto address = AddressOf(output);
    const std::array<std::uint32_t, 4> results{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), Threads * 16u, 0x31016facu};
    std::vector<std::uint32_t> userData(24, 0u);
    std::copy(results.begin(), results.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    std::copy(PointSampler.begin(), PointSampler.end(), userData.begin() + 12);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Dispatch(device, SampleSecondTexelCode, userData);
    device.WaitIdle();
    AgcDriver::Graphics::StorageTexture::FlushPending(address, Threads * 16u, nullptr, "test read-back");
    device.WaitIdle();
    std::array<float, 4> first{};
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        for (std::uint32_t channel = 0; channel < 4u; ++channel) {
            const auto value = output[thread * 4u + channel];
            if (thread == 0) first[channel] = value;
            Require(value == first[channel], "DCC key pipe alignment: the threads of one sample read different values");
        }
    }
    return first;
}

void RequireTextureKeys(GuestBlock& block, bool pipeAligned) {
    const auto resource = AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(block, pipeAligned));
    const auto keyCount = AgcDriver::Graphics::DccKeyCount(resource, SurfaceBytes);
    Require(resource.dccAddress == AddressOf(block.Keys()) && resource.dccPipeAligned == pipeAligned && resource.dccAlphaOnMsb && AgcDriver::Graphics::SurfaceGuestBytes(resource) == SurfaceBytes, "a 128x128 SW_64KB_R_X texture descriptor with " + Name(pipeAligned) + " keys did not decode with its keys, their alignment and its alpha on the last channel");
    Require(keyCount == (pipeAligned ? AlignedKeys : UnalignedKeys), "a 128x128 SW_64KB_R_X texture descriptor with " + Name(pipeAligned) + " keys covers " + std::to_string(keyCount) + " DCC keys");
}

std::size_t ownKeyChecks = 0;

std::optional<std::string> PendingImageKeys(GuestBlock& block, bool pipeAligned) {
    const auto image = AgcDriver::Graphics::StorageTexture::FindPending(AddressOf(block.Texels()), SurfaceBytes);
    if (image == nullptr) return std::nullopt;
    ++ownKeyChecks;
    const auto& descriptor = image->Descriptor();
    if (descriptor.dccAddress != AddressOf(block.Keys()) || descriptor.dccPipeAligned != pipeAligned) return std::string(": its pending image was made for ") + (descriptor.dccPipeAligned ? "pipe-aligned" : "unaligned") + " keys";
    if (!AgcDriver::Graphics::StorageImageServesKeys(*image, {descriptor.dccAddress, descriptor.dccAlphaOnMsb})) return std::string(": its pending image does not serve its own keys");
    return std::nullopt;
}

std::size_t Draws(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<const Step> steps, const char* memory) {
    std::optional<Texel> pendingInside;
    std::optional<Texel> pendingOutside;
    std::size_t pendingKeys = 0;
    std::size_t index = 0;
    for (const auto& step : steps) {
        const auto color = DecodeTarget(block, step.pipeAligned);
        std::string what = "draw " + std::to_string(++index) + " into a DCC 8_8_8_8 target in " + memory + " memory with " + Name(step.pipeAligned) + " keys";
        Texel inside;
        Texel outside;
        const auto ownKeys = step.pipeAligned ? AlignedKeys : UnalignedKeys;
        KeySpan span{};
        if (step.keys != nullptr) {
            PrepareMemory(block, step);
            what += std::string(" under ") + step.keys->name + " keys";
            outside = ClearTexel(*step.keys);
            inside = HalfOver(outside);
            span = StepKeys(ownKeys);
        } else {
            Require(pendingInside.has_value() && pendingOutside.has_value(), "a draw over pending results follows a draw");
            what += ", over the previous draw's pending results";
            outside = *pendingOutside;
            inside = HalfOver(*pendingInside);
            span = PendingStepKeys(pendingKeys, ownKeys);
        }
        pendingKeys = span.untouchedFrom;
        std::optional<std::string> imageKeys;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            Draw(device, color);
            device.WaitIdle();
            imageKeys = PendingImageKeys(block, step.pipeAligned);
        }
        const bool checked = index == steps.size() || steps[index].keys != nullptr;
        if (checked) {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            RequireMemory(device, block, span, what, [&](std::uint32_t x, std::uint32_t) { return x < Scissor ? inside : outside; });
        }
        Require(!imageKeys.has_value(), what + imageKeys.value_or(""));
        pendingInside = inside;
        pendingOutside = outside;
    }
    return steps.size();
}

std::size_t Dispatches(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<const Step> steps, const char* memory) {
    const Texel written{255.0, 255.0, 255.0, 255.0};
    std::optional<Texel> pendingRest;
    std::size_t pendingKeys = 0;
    std::size_t index = 0;
    for (const auto& step : steps) {
        RequireTextureKeys(block, step.pipeAligned);
        std::string what = "dispatch " + std::to_string(++index) + " storing into a DCC 8_8_8_8 texture in " + memory + " memory with " + Name(step.pipeAligned) + " keys";
        Texel rest;
        const auto ownKeys = step.pipeAligned ? AlignedKeys : UnalignedKeys;
        KeySpan span{};
        if (step.keys != nullptr) {
            PrepareMemory(block, step);
            what += std::string(" under ") + step.keys->name + " keys";
            rest = ClearTexel(*step.keys);
            span = StepKeys(ownKeys);
        } else {
            Require(pendingRest.has_value(), "a dispatch over pending results follows a dispatch");
            what += ", over the previous dispatch's pending results";
            rest = *pendingRest;
            span = PendingStepKeys(pendingKeys, ownKeys);
        }
        pendingKeys = span.untouchedFrom;
        std::optional<std::string> imageKeys;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            Store(device, TextureDescriptor(block, step.pipeAligned));
            device.WaitIdle();
            imageKeys = PendingImageKeys(block, step.pipeAligned);
        }
        const bool checked = index == steps.size() || steps[index].keys != nullptr;
        if (checked) {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            RequireMemory(device, block, span, what, [&](std::uint32_t x, std::uint32_t y) { return y == 0 && x < Threads ? written : rest; });
        }
        Require(!imageKeys.has_value(), what + imageKeys.value_or(""));
        pendingRest = rest;
    }
    return steps.size();
}

std::size_t Samples(AgcDriver::VulkanDevice& device, GuestBlock& block, bool pipeAligned, const KeyCode& code, const char* memory) {
    const auto color = DecodeTarget(block, pipeAligned);
    RequireTextureKeys(block, !pipeAligned);
    PrepareMemory(block, {pipeAligned, &code});
    const auto outside = ClearTexel(code);
    const auto inside = HalfOver(outside);
    const std::string what = "a sample through " + Name(!pipeAligned) + " keys of a DCC 8_8_8_8 target in " + memory + " memory right after a draw into it with " + Name(pipeAligned) + " keys under " + code.name + " keys";
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Draw(device, color);
    device.WaitIdle();
    const auto imageKeys = PendingImageKeys(block, pipeAligned);
    Require(!imageKeys.has_value(), what + imageKeys.value_or(""));
    const auto sampled = SampleSecondTexel(device, block, TextureDescriptor(block, !pipeAligned));
    for (std::size_t channel = 0; channel < 4; ++channel) {
        char text[160];
        std::snprintf(text, sizeof(text), ": channel %zu of texel (1, 0) reads %.4f, expected %.4f", channel, static_cast<double>(sampled[channel]), inside[channel] / 255.0);
        Require(std::fabs(static_cast<double>(sampled[channel]) * 255.0 - inside[channel]) <= 1.0, what + text);
    }
    RequireMemory(device, block, StepKeys(pipeAligned ? AlignedKeys : UnalignedKeys), what, [&](std::uint32_t x, std::uint32_t) { return x < Scissor ? inside : outside; });
    return 1;
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        constexpr std::array<Step, 4> alignedFirst{{{true, &Clear0000}, {false, &Clear0001}, {true, &Clear1110}, {false, nullptr}}};
        constexpr std::array<Step, 4> unalignedFirst{{{false, &Clear1111}, {true, &Clear0000}, {false, &Clear1110}, {true, nullptr}}};
        const bool watch = AgcDriver::GuestMemory::WriteWatched();
        constexpr std::size_t PerMemory = 6;
        std::vector<std::unique_ptr<GuestBlock>> blocks;
        for (std::size_t i = 0; i < (watch ? 2u : 1u) * PerMemory; ++i) blocks.push_back(std::make_unique<GuestBlock>(i >= PerMemory));
        std::vector<std::string> failures;
        std::size_t draws = 0;
        std::size_t dispatches = 0;
        std::size_t samples = 0;
        const auto run = [&](auto&& body) {
            try {
                body();
            } catch (const std::exception& error) {
                failures.emplace_back(error.what());
            }
        };
        for (std::size_t memory = 0; memory < (watch ? 2u : 1u); ++memory) {
            const char* name = memory == 0 ? "unwatched" : "write-watched";
            auto* set = &blocks[memory * PerMemory];
            run([&] { draws += Draws(*device, *set[0], alignedFirst, name); });
            run([&] { draws += Draws(*device, *set[1], unalignedFirst, name); });
            run([&] { dispatches += Dispatches(*device, *set[2], alignedFirst, name); });
            run([&] { dispatches += Dispatches(*device, *set[3], unalignedFirst, name); });
            run([&] { samples += Samples(*device, *set[4], true, Clear0000, name); });
            run([&] { samples += Samples(*device, *set[5], false, Clear0001, name); });
        }
        if (!failures.empty()) {
            for (const auto& failure : failures) std::cerr << failure << '\n';
            return 1;
        }
        std::printf("DCC key pipe alignment tests passed: %zu draws, %zu dispatches and %zu samples over one target's memory and key block, the keys' pipe alignment changing between them%s; %zu pending images carried their step's key alignment\n", draws, dispatches, samples, watch ? ", in unwatched and write-watched memory" : ", in unwatched memory (no write watch)", ownKeyChecks);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
