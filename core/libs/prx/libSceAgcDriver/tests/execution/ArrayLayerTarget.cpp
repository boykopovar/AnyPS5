#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderInputState.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureSwizzleEquations.hpp"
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
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <mutex>
#include <semaphore>
#include <span>
#include <string>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::CompiledShader;
using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::ShaderResources;
using AgcDriver::Graphics::StorageTexture;
using AgcDriver::Graphics::TextureDimension;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Side = 128;
constexpr std::uint32_t Layers = 4;
constexpr std::size_t LayerBytes = 65536;
constexpr std::size_t SurfaceBytes = LayerBytes * Layers;
constexpr std::uint32_t LongArrayLayers = 32;
constexpr std::size_t LongArrayBytes = LayerBytes * LongArrayLayers;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t TileR64KBX = 0x1b;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Type2DArray = 13;
constexpr std::uint32_t Type3D = 10;
constexpr std::uint32_t Color32FloatInfo = (4u << 2u) | (7u << 8u);
constexpr std::uint32_t Color32UIntInfo = (4u << 2u) | (4u << 8u);
constexpr std::uint32_t Color8888UnormInfo = 10u << 2u;
constexpr std::uint32_t TiledAttrib3 = 0x4dc6c000u;
constexpr std::uint32_t Float32Export = 9;
constexpr std::uint32_t Initial = 0x5a5a5a5au;
constexpr std::uint32_t ScissorWidth = 16;
constexpr float Drawn = 0.25f;

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};

constexpr std::array<std::array<float, 4>, 3> Triangle{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}
}};

alignas(256) std::array<std::array<std::uint32_t, 9>, Layers> LoadCodes{};
alignas(256) std::array<std::array<std::uint32_t, 7>, Layers> StoreCodes{};
alignas(256) std::array<std::array<std::array<std::uint32_t, 10>, Layers>, 2> ThickVolumeCodes{};
alignas(256) constexpr std::array<std::uint32_t, 13> Sample2DCode{
    0x7e020d00, 0x060202f0, 0x100202ff, 0x3c000000, 0x7e0402ff, 0x3b800000, 0xf09c0108, 0x00610301,
    0x34080082, 0xbf8c3f70, 0xe0701000, 0x80000304, 0xbf810000,
};
alignas(256) std::array<std::uint32_t, 16> PixelCode{};
alignas(256) constexpr std::array<std::uint32_t, 7> StoreArrayCode{
    0x7e020280, 0x7e040280, 0x7e0602ff, 0x12345678, 0xf0200128, 0x00010300, 0xbf810000,
};
alignas(256) std::array<std::uint32_t, Threads> Output{};

void SampleSliceZero(AgcDriver::VulkanDevice& device, std::uint8_t* texels, std::uint32_t swizzleMode);
void OverlappingArrays(AgcDriver::VulkanDevice& device, std::uint8_t* texels, std::uint32_t swizzleMode, bool cpuWrite = false);
void OverlappingArrayLastSlice(AgcDriver::VulkanDevice& device, std::uint8_t* texels, std::uint32_t swizzleMode);

std::uint64_t AddressOf(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

class GuestBlock {
public:
    explicit GuestBlock(std::size_t registeredBytes = SurfaceBytes, std::size_t registeredOffset = 0, bool commitAll = true, std::size_t surfaceBytes = SurfaceBytes) : surfaceBytes(surfaceBytes), registeredOffset(registeredOffset) {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(surfaceBytes, LayerBytes));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block + (commitAll ? 0 : registeredOffset), commitAll ? surfaceBytes : registeredBytes, PAGE_READWRITE, commitAll ? surfaceBytes : registeredBytes);
#else
        void* mapped = mmap(nullptr, surfaceBytes + LayerBytes, commitAll ? PROT_READ | PROT_WRITE : PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + LayerBytes - 1) & ~(static_cast<std::uintptr_t>(LayerBytes) - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + surfaceBytes != begin + surfaceBytes + LayerBytes) munmap(reinterpret_cast<void*>(aligned + surfaceBytes), begin + LayerBytes - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            if (!commitAll) Require(mprotect(block + registeredOffset, registeredBytes, PROT_READ | PROT_WRITE) == 0, "cannot commit the active array slice");
            if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block + (commitAll ? 0 : registeredOffset), commitAll ? surfaceBytes : registeredBytes);
        }
#endif
        Require(block != nullptr, "array layer target: cannot allocate the guest block");
        if (!commitAll) GuestAllocations::GuestAllocationsInvalidate_nid_postfix(reinterpret_cast<std::uintptr_t>(block), surfaceBytes);
        GuestAllocations::Mutation().Add(block + registeredOffset, registeredBytes, true, true, true);
    }

    ~GuestBlock() {
        if (registered) GuestAllocations::Mutation().Remove(block + registeredOffset);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, surfaceBytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, surfaceBytes);
#else
        munmap(block, surfaceBytes);
        if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, surfaceBytes);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* Data() { return block; }
    void Unregister() {
        GuestAllocations::Mutation().Remove(block + registeredOffset);
        registered = false;
    }

private:
    std::uint8_t* block = nullptr;
    std::size_t surfaceBytes = SurfaceBytes;
    std::size_t registeredOffset = 0;
    bool registered = true;
};

#ifdef _WIN32
class DirectBlock {
public:
    DirectBlock() {
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Bytes, Bytes));
        Require(block != nullptr, "array layer target: cannot allocate the direct memory block");
        section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, static_cast<DWORD>(Bytes), nullptr);
        Require(section != nullptr, "array layer target: cannot create the direct memory section");
        GuestArena::GuestArenaMapDirect_nid_postfix(block, Bytes, section, 0, PAGE_READWRITE);
        GuestAllocations::Mutation().Add(block, Bytes, true, true, true);
    }

    ~DirectBlock() {
        GuestAllocations::Mutation().Remove(block);
        GuestArena::GuestArenaReset_nid_postfix(block, Bytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, Bytes);
        GuestArena::GuestArenaForgetSection_nid_postfix(section);
        CloseHandle(section);
    }

    DirectBlock(const DirectBlock&) = delete;
    DirectBlock& operator=(const DirectBlock&) = delete;

    std::uint8_t* Data() { return block; }

private:
    static constexpr std::size_t Bytes = std::size_t{2} << 20u;
    std::uint8_t* block = nullptr;
    HANDLE section = nullptr;
};
#else
using DirectBlock = GuestBlock;
#endif

std::array<std::uint32_t, 8> SurfaceDescriptor(std::uint64_t address, std::uint32_t swizzleMode, std::uint32_t type, std::uint32_t lastLayer, std::uint32_t height = Side, std::uint32_t format = Format32Float) {
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((Side - 1u) & 3u) << 30u),
        ((Side - 1u) >> 2u) | ((height - 1u) << 14u),
        0xfacu | (swizzleMode << 20u) | (type << 28u),
        lastLayer,
        0u,
        0u,
        0u,
    };
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = AddressOf(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

ShaderRecompiler::RecompileResult Compile(const AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData) {
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void Dispatch(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData, bool wait = true) {
    device.Dispatch(Compile(device, code, userData), 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    if (wait) device.WaitIdle();
}

std::vector<std::uint32_t> LoadUserData(const std::array<std::uint32_t, 8>& texture) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto buffer = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    const std::array<std::uint32_t, 4> pointSampler{0u, 0xfffu << 12u, 1u << 26u, 0u};
    std::copy(pointSampler.begin(), pointSampler.end(), userData.begin() + 12);
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    return userData;
}

void Load(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::array<std::uint32_t, 8>& texture, bool wait = true) {
    Output.fill(0xdeadbeefu);
    Dispatch(device, code, LoadUserData(texture), wait);
}

std::array<std::uint32_t, 9> LoadCode(std::uint32_t layer) {
    return {0x7e020280, 0x7e040280u | layer, 0xf0001128, 0x00010300, 0x34080082, 0xbf8c3f70, 0xe0701000, 0x80000304, 0xbf810000};
}

void LoadLayer(AgcDriver::VulkanDevice& device, std::uint64_t surface, std::uint32_t layer, std::uint32_t swizzleMode, std::uint32_t lastLayer = Layers - 1u, bool wait = true, std::uint32_t format = Format32Float) {
    auto& code = LoadCodes[layer];
    code = LoadCode(layer);
    Load(device, code, SurfaceDescriptor(surface, swizzleMode, Type2DArray, lastLayer, Side, format), wait);
}

void Sample2D(AgcDriver::VulkanDevice& device, std::uint64_t surface, std::uint32_t swizzleMode) {
    Load(device, Sample2DCode, SurfaceDescriptor(surface, swizzleMode, Type2D, 0u));
}

void RequireOutput(std::uint32_t inside, std::uint32_t outside, const std::string& what) {
    for (std::uint32_t x = 0; x < Threads; ++x) {
        const auto expected = x < ScissorWidth ? inside : outside;
        Require(Output[x] == expected, what + ": texel (" + std::to_string(x) + ", 0) reads " + Hex(Output[x]) + ", expected " + Hex(expected));
    }
}

AgcDriver::Graphics::ColorTarget DecodeTarget(std::uint64_t address, std::uint32_t slice, std::uint32_t swizzleMode, bool collapsed, std::uint32_t lastSlice, std::uint32_t info = Color32FloatInfo) {
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(address >> 8u);
    cx[0x31b] = slice | (slice << 13u);
    cx[0x31c] = info;
    cx[0x31d] = 0;
    cx[0x3b0] = ((Side - 1u) << 14u) | (Side - 1u);
    cx[0x3b8] = (TiledAttrib3 & ~(0x1fu << 14u)) | (swizzleMode << 14u) | (collapsed ? 0u : lastSlice);
    cx[0x390] = static_cast<std::uint32_t>(address >> 40u);
    const auto color = AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
    Require(color.format == (info == Color32UIntInfo ? VK_FORMAT_R32_UINT : VK_FORMAT_R32_SFLOAT) && color.bytes == LayerBytes && color.address == address + slice * LayerBytes, "the COLOR_32 view did not decode as a 128x128 R32 slice of the array");
    if (collapsed) Require(color.arrayAddress == 0 && color.arrayLastSlice == 0, "a collapsed slice view unexpectedly describes a whole array");
    else Require(color.arrayAddress == address && color.arrayLastSlice == lastSlice && color.arraySlice == slice, "the color view did not keep its array and slice");
    return color;
}

// A plain 2D color view, linear, of any extent and 4-byte format at any address.
AgcDriver::Graphics::ColorTarget DecodePlain(std::uint64_t address, std::uint32_t side, std::uint32_t info, VkFormat format) {
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(address >> 8u);
    cx[0x31b] = 0;
    cx[0x31c] = info;
    cx[0x31d] = 0;
    cx[0x3b0] = ((side - 1u) << 14u) | (side - 1u);
    cx[0x3b8] = TiledAttrib3 & ~(0x1fu << 14u);
    cx[0x390] = static_cast<std::uint32_t>(address >> 40u);
    const auto color = AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
    Require(color.format == format && color.bytes == side * side * 4u && color.address == address && color.arrayAddress == 0, "the plain color view did not decode as the 2D image the test draws into");
    return color;
}

struct LayerTexel {
    std::array<std::uint32_t, 8> texture{};
    std::uint32_t layer = 0;
};

void DrawTarget(AgcDriver::VulkanDevice& device, const AgcDriver::Graphics::ColorTarget& color, std::uint32_t side, std::uint32_t width, float value, bool wait, std::uint32_t height = 0, const LayerTexel* texel = nullptr, const AgcDriver::Graphics::ColorTarget* second = nullptr) {
    const auto target = device.Target();
    const auto rows = height == 0 ? side : height;
    constexpr std::uint32_t waveSize = 64;
    std::size_t at = 0;
    std::vector<std::uint32_t> pixelUserData;
    if (texel != nullptr) {
        pixelUserData.assign(16, 0u);
        std::copy(texel->texture.begin(), texel->texture.end(), pixelUserData.begin() + 4);
        for (const auto word : {0x7e000280u, 0x7e020280u, 0x7e040280u | texel->layer, 0xf0001128u, 0x00010400u, 0xbf8c3f70u, 0x7e0a0280u, 0x7e0c0280u, 0x7e0e0280u}) PixelCode[at++] = word;
    } else {
        for (std::uint32_t channel = 0; channel < 4; ++channel) {
            PixelCode[at++] = 0x7e0002ffu | ((4u + channel) << 17u);
            PixelCode[at++] = std::bit_cast<std::uint32_t>(value);
        }
    }
    if (second != nullptr) {
        PixelCode[at++] = 0xf800001fu;
        PixelCode[at++] = 0x07060504u;
    }
    PixelCode[at++] = 0xf800180fu;
    PixelCode[at++] = 0x07060504u;
    PixelCode[at++] = 0xbf810000u;
    const std::span<const std::uint32_t> pixelCode(PixelCode.data(), at);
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

    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask = 0xf;
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, waveSize, waveSize, std::nullopt, std::nullopt};
    state.colors = {color};
    state.color = color;
    state.hasColorTarget = true;
    state.renderExtent = {side, rows};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(rows), static_cast<float>(side), -static_cast<float>(rows), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {width, rows}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blends = {blend};
    state.blend = blend;
    state.blendConstants = {};
    if (second != nullptr) {
        state.colors.push_back(*second);
        state.colors.back().exportIndex = 1;
        state.blends.push_back(blend);
    }

    const auto codeAddress = reinterpret_cast<std::uintptr_t>(pixelCode.data());
    const AgcDriver::Registers context{{0x1b6, 0x8000}, {0x1b3, 0}, {0x1b4, 0}, {0x203, 0}, {0x1c5, second != nullptr ? Float32Export | (Float32Export << 4u) : Float32Export}};
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{codeAddress, std::as_bytes(pixelCode)}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, codeAddress, pixelCode, 0, {}},
        {waveSize, 0, pixelUserData, std::nullopt, AgcDriver::Graphics::DecodePixelStageInfo(context, AgcDriver::Graphics::ExportMappings(state)), std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    fragment.context.pixel->targetExportPacking = AgcDriver::Graphics::ExportPackings(state);
    fragment.useCache = false;
    const auto pixelResult = ShaderRecompiler::Recompile(fragment);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertexResult, 0},
        {ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)}
    }};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Triangle.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
    if (wait) device.WaitIdle();
}

void DrawSlice(AgcDriver::VulkanDevice& device, std::uint64_t surface, std::uint32_t slice, std::uint32_t swizzleMode, bool collapsed, std::uint32_t lastSlice = Layers - 1u, std::uint32_t width = ScissorWidth, float value = Drawn, bool wait = true) {
    DrawTarget(device, DecodeTarget(surface, slice, swizzleMode, collapsed, lastSlice), Side, width, value, wait);
}

void Run(AgcDriver::VulkanDevice& device, std::uint8_t* texels, std::uint32_t swizzleMode, bool collapsed = false, std::uint32_t slice = 1) {
    const auto surface = AddressOf(texels);
    std::fill_n(reinterpret_cast<std::uint32_t*>(texels), SurfaceBytes / 4u, Initial);
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto drawn = std::bit_cast<std::uint32_t>(Drawn);
    DrawSlice(device, surface, slice, swizzleMode, collapsed);
    const auto pending = StorageTexture::FindPending(collapsed ? surface + slice * LayerBytes : surface, collapsed ? LayerBytes : SurfaceBytes);
    if (collapsed) Require(pending != nullptr && pending->Descriptor().dimension == TextureDimension::k2D && pending->Descriptor().baseAddress == surface + slice * LayerBytes, "a collapsed slice did not render into its shifted surface");
    else Require(pending != nullptr && pending->Descriptor().dimension == TextureDimension::k2DArray && pending->Descriptor().baseAddress == surface && pending->Descriptor().depthOrLastArray == Layers - 1u, "the draw into slice 1 did not render into the image of its array");
    LoadLayer(device, surface, slice, swizzleMode);
    RequireOutput(drawn, Initial, "slice " + std::to_string(slice) + " read through the array after the draw");
    for (std::uint32_t other = 0; other < Layers; ++other) {
        if (other == slice) continue;
        LoadLayer(device, surface, other, swizzleMode);
        RequireOutput(Initial, Initial, "slice " + std::to_string(other) + " after the draw into slice " + std::to_string(slice));
    }
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    LoadLayer(device, surface, slice, swizzleMode);
    RequireOutput(drawn, Initial, "slice " + std::to_string(slice) + " uploaded again from guest memory");
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
    SampleSliceZero(device, texels, swizzleMode);
    OverlappingArrays(device, texels, swizzleMode);
    OverlappingArrays(device, texels, swizzleMode, true);
    OverlappingArrayLastSlice(device, texels, swizzleMode);
}

void SampleSliceZero(AgcDriver::VulkanDevice& device, std::uint8_t* texels, std::uint32_t swizzleMode) {
    const auto surface = AddressOf(texels);
    std::fill_n(reinterpret_cast<std::uint32_t*>(texels), SurfaceBytes / 4u, Initial);
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DrawSlice(device, surface, 0, swizzleMode, false);
    const auto pending = StorageTexture::FindPending(surface, LayerBytes);
    Require(pending != nullptr && pending->Descriptor().dimension == TextureDimension::k2DArray, "the draw into slice 0 did not render into the image of its array");
    const auto plain = SurfaceDescriptor(surface, swizzleMode, Type2D, 0u);
    Require(AgcDriver::Graphics::Texture::CanCopyFrom(*pending, AgcDriver::Graphics::DecodeTextureResource(plain)), "a 2D texture over slice 0 cannot view the array image's first layer");
    Sample2D(device, surface, swizzleMode);
    RequireOutput(std::bit_cast<std::uint32_t>(Drawn), Initial, "slice 0 sampled as a 2D texture after the draw");
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
}

void SampleArrayBaseSlice(AgcDriver::VulkanDevice& device, std::uint8_t* texels) {
    constexpr std::uint32_t slice = 1;
    const auto surface = AddressOf(texels);
    std::fill_n(reinterpret_cast<std::uint32_t*>(texels), SurfaceBytes / sizeof(std::uint32_t), Initial);
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    DrawSlice(device, surface, slice, TileR64KBX, false);
    Require(StorageTexture::FindPending(surface, SurfaceBytes) != nullptr, "the draw left no pending array image");
    auto texture = SurfaceDescriptor(surface, TileR64KBX, Type2DArray, Layers - 1u);
    texture[4] |= slice << 16u;
    Load(device, Sample2DCode, texture);
    RequireOutput(std::bit_cast<std::uint32_t>(Drawn), Initial, "2D sample from the array's drawn base slice");
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
}

void OverlappingArrayLastSlice(AgcDriver::VulkanDevice& device, std::uint8_t* texels, std::uint32_t swizzleMode) {
    const auto neighbourAddress = AddressOf(texels);
    const auto surface = neighbourAddress + LayerBytes;
    const auto cpuValue = std::bit_cast<std::uint32_t>(0.125f);
    const auto drawn = std::bit_cast<std::uint32_t>(Drawn);
    std::fill_n(reinterpret_cast<std::uint32_t*>(texels), SurfaceBytes / sizeof(std::uint32_t), Initial);
    AgcDriver::GuestMemory::CollectWrites(neighbourAddress, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DrawSlice(device, surface, 1u, swizzleMode, false, 1u);
    DrawSlice(device, neighbourAddress, 1u, swizzleMode, false, 1u, Side);
    const auto neighbour = StorageTexture::FindPending(neighbourAddress, 2u * LayerBytes);
    Require(neighbour != nullptr && neighbour->Descriptor().baseAddress == neighbourAddress, "the preceding target has no pending results");
    std::fill_n(reinterpret_cast<std::uint32_t*>(texels + 2u * LayerBytes), LayerBytes / sizeof(std::uint32_t), cpuValue);
    AgcDriver::GuestMemory::CollectWrites(surface + LayerBytes, LayerBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DrawSlice(device, surface, 1u, swizzleMode, false, 1u);
    Require(StorageTexture::FindPending(neighbourAddress, 2u * LayerBytes) == neighbour, "CPU refresh of the last slice stored the preceding target's results");
    LoadLayer(device, surface, 1u, swizzleMode, 1u);
    RequireOutput(drawn, cpuValue, "the refreshed last slice keeps the CPU's untouched pixels");
    LoadLayer(device, surface, 0u, swizzleMode, 1u);
    RequireOutput(drawn, drawn, "the first slice sees the preceding target's pending results");
    StorageTexture::FlushPending(neighbourAddress, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
}

void UnregisteredUnusedLayer(AgcDriver::VulkanDevice& device, std::uint32_t slice) {
    GuestBlock block(LayerBytes, slice * LayerBytes);
    auto* texels = block.Data();
    const auto surface = AddressOf(texels);
    const auto active = surface + slice * LayerBytes;
    std::fill_n(reinterpret_cast<std::uint32_t*>(texels), SurfaceBytes / 4u, Initial);
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DrawSlice(device, surface, slice, TileR64KBX, false);
    Require(StorageTexture::FindPending(surface, SurfaceBytes) != nullptr, "the registered slice was not pending before its CPU write-back");
    StorageTexture::FlushPending(active, LayerBytes, nullptr, "test");
    device.WaitIdle();
    const auto* first = reinterpret_cast<std::uint32_t*>(active);
    const auto* last = reinterpret_cast<std::uint32_t*>(active + LayerBytes);
    const auto unchanged = [](std::uint32_t value) { return value == Initial; };
    const auto drawn = std::count(first, last, std::bit_cast<std::uint32_t>(Drawn));
    const bool untouched = std::all_of(reinterpret_cast<const std::uint32_t*>(texels), first, unchanged) && std::all_of(last, reinterpret_cast<const std::uint32_t*>(texels + SurfaceBytes), unchanged);
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
    Require(drawn == ScissorWidth * Side, "CPU write-back discarded the registered slice because an unused array slice was unregistered");
    Require(untouched, "CPU write-back modified an unregistered unused slice");
}

void RetiredArrayLayer(AgcDriver::VulkanDevice& device) {
    GuestBlock block(LayerBytes);
    auto* texels = block.Data();
    const auto surface = AddressOf(texels);
    std::fill_n(reinterpret_cast<std::uint32_t*>(texels), SurfaceBytes / 4u, Initial);
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DrawSlice(device, surface, 0u, TileR64KBX, false);
    Require(StorageTexture::FindPending(surface, SurfaceBytes) != nullptr, "the retired slice was not pending before it was unregistered");
    block.Unregister();
    StorageTexture::FlushPending(surface, LayerBytes, nullptr, "test");
    device.WaitIdle();
    const bool untouched = std::all_of(reinterpret_cast<const std::uint32_t*>(texels), reinterpret_cast<const std::uint32_t*>(texels + SurfaceBytes), [](std::uint32_t value) { return value == Initial; });
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
    Require(untouched, "CPU write-back stored results over a retired allocation");
}

void UncommittedUnusedLayers(AgcDriver::VulkanDevice& device, std::uint32_t slice) {
    if (!AgcDriver::GuestMemory::WriteWatched()) return;
    GuestBlock block(LayerBytes, slice * LayerBytes, false);
    const auto surface = AddressOf(block.Data());
    const auto active = surface + slice * LayerBytes;
    auto* texels = reinterpret_cast<std::uint32_t*>(active);
    std::fill_n(texels, LayerBytes / sizeof(std::uint32_t), Initial);
    Require(AgcDriver::GuestMemory::CollectWrites(active, LayerBytes) != 0, "the committed array slice has no write history");
    Require(AgcDriver::GuestMemory::CollectWritesUncached(surface, SurfaceBytes) == 0, "the uncommitted array fixture unexpectedly has complete backend write history");
    Require(AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes) == 0, "the unused array slices unexpectedly have complete write history");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DrawSlice(device, surface, slice, TileR64KBX, false);
    const auto pending = StorageTexture::FindPending(surface, SurfaceBytes);
    Require(pending != nullptr, "the committed array slice has no pending draw results");
    Require(pending->GenerationFor(active, LayerBytes) != 0, "an uncommitted unused slice erased the active slice's write history");
    const auto version = pending->Version();
    for (unsigned repeat = 0; repeat < 3; ++repeat) {
        AgcDriver::GuestMemory::BumpCollectEpoch();
        Require(pending->RefreshLayers(slice, 1), "an unchanged committed slice was uploaded again");
        Require(pending->GenerationFor(active, LayerBytes) != 0 && pending->Version() == version, "repeated refresh erased the committed slice's write history");
        Require(StorageTexture::FindPending(surface, SurfaceBytes) == pending, "refresh settled unchanged GPU results for an uncommitted unused slice");
    }
    const auto cpu = std::bit_cast<std::uint32_t>(0.125f);
    std::fill_n(texels, LayerBytes / sizeof(std::uint32_t), cpu);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(!pending->RefreshLayers(slice, 1), "the active array slice ignored a genuine CPU write");
    LoadLayer(device, surface, slice, TileR64KBX);
    RequireOutput(cpu, cpu, "a committed array slice after a genuine CPU write");
    DrawSlice(device, surface, slice, TileR64KBX, false);
    StorageTexture::FlushPending(active, LayerBytes, nullptr, "test");
    device.WaitIdle();
    Require(std::count(texels, texels + LayerBytes / sizeof(std::uint32_t), std::bit_cast<std::uint32_t>(Drawn)) == ScissorWidth * Side, "write-back lost results in the committed array slice");
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
}

void OverlappingArrays(AgcDriver::VulkanDevice& device, std::uint8_t* texels, std::uint32_t swizzleMode, bool cpuWrite) {
    const auto surface = AddressOf(texels);
    const auto next = surface + LayerBytes;
    const auto drawn = std::bit_cast<std::uint32_t>(Drawn);
    std::fill_n(reinterpret_cast<std::uint32_t*>(texels), SurfaceBytes / 4u, Initial);
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DrawSlice(device, surface, 0, swizzleMode, false, 1u);
    DrawSlice(device, next, 0, swizzleMode, false, 1u, Side);
    const auto neighbour = StorageTexture::FindPending(next, 2u * LayerBytes);
    Require(neighbour != nullptr && neighbour->Descriptor().baseAddress == next && neighbour->Descriptor().dimension == TextureDimension::k2DArray, "the next target did not render into the image of its own array");
    if (cpuWrite) {
        std::fill_n(reinterpret_cast<std::uint32_t*>(texels), LayerBytes / sizeof(std::uint32_t), std::bit_cast<std::uint32_t>(0.125f));
        AgcDriver::GuestMemory::CollectWrites(surface, LayerBytes);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }
    DrawSlice(device, surface, 0, swizzleMode, false, 1u);
    Require(StorageTexture::FindPending(next, 2u * LayerBytes) == neighbour, "a draw into slice 0 of the first array stored the next target's results, which only its unused second slice overlaps");
    Sample2D(device, surface, swizzleMode);
    RequireOutput(drawn, cpuWrite ? std::bit_cast<std::uint32_t>(0.125f) : Initial, "slice 0 of the first array sampled as a 2D texture after both draws");
    Require(StorageTexture::FindPending(next, 2u * LayerBytes) == neighbour, "a 2D texture over slice 0 of the first array stored the next target's results, which only its unused second slice overlaps");
    LoadLayer(device, next, 0, swizzleMode, 1u);
    RequireOutput(drawn, drawn, "slice 0 of the next array after the draw into the first");
    LoadLayer(device, surface, 1, swizzleMode, 1u);
    RequireOutput(drawn, drawn, "slice 1 of the first array (the next target's slice 0) read while the next target's results were pending");
    LoadLayer(device, surface, 0, swizzleMode, 1u);
    RequireOutput(drawn, cpuWrite ? std::bit_cast<std::uint32_t>(0.125f) : Initial, "slice 0 of the first array after both draws");
    LoadLayer(device, next, 1, swizzleMode, 1u);
    RequireOutput(Initial, Initial, "slice 1 of the next array, which nothing drew");
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
}

void Protect(std::uint8_t* begin, std::size_t bytes, bool committed) {
    GuestAllocations::Mutation().Protect(begin, bytes, committed, committed, committed, committed, [&] {
#ifdef _WIN32
        DWORD prior = 0;
        Require(VirtualProtect(begin, bytes, committed ? PAGE_READWRITE : PAGE_NOACCESS, &prior) != 0, "array layer target: cannot change the protection of the surface's pages");
#else
        Require(mprotect(begin, bytes, committed ? PROT_READ | PROT_WRITE : PROT_NONE) == 0, "array layer target: cannot change the protection of the surface's pages");
#endif
    });
}

void NonResidentNeighbourSlices(AgcDriver::VulkanDevice& device) {
    constexpr std::size_t Page = 0x1000;
    constexpr std::size_t SliceWords = LayerBytes / sizeof(std::uint32_t);
    GuestBlock block;
    auto* texels = block.Data();
    const auto surface = AddressOf(texels);
    const auto drawn = std::bit_cast<std::uint32_t>(Drawn);
    std::fill_n(reinterpret_cast<std::uint32_t*>(texels), SurfaceBytes / sizeof(std::uint32_t), Initial);
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    auto* missing = texels + LayerBytes - Page;
    Protect(missing, 2u * Page, false);
    std::vector<std::uint32_t> userData(16, 0u);
    const auto texture = SurfaceDescriptor(surface, TileR64KBX, Type2DArray, Layers - 1u);
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    Dispatch(device, StoreArrayCode, userData);
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    Protect(missing, 2u * Page, true);
    DrawSlice(device, surface, 0, TileR64KBX, false, Layers - 1u, Side);
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    const auto* words = reinterpret_cast<const std::uint32_t*>(texels);
    const auto first = std::count(words, words + SliceWords, drawn);
    const bool kept = std::all_of(words + SliceWords, words + 2u * SliceWords, [](std::uint32_t value) { return value == Initial; });
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
    Require(first == Side * Side, "a draw into slice 0 once its last page was committed again, while slice 1 still discarded a store to its first page, wrote back " + std::to_string(first) + " of " + std::to_string(Side * Side) + " texels");
    Require(kept, "slice 1 changed although only its first page, which was not committed, was stored to");
}

// A linear array tracks one unit per layer. A slice drawn as its own 2D target is whole layers of
// the array's image: once both images exist, the array's refresh takes the slice's pending results
// on the device, the slice stays pending and guest memory is not written. Without a host import
// or write stamps, or with APS5_NO_ALIAS_BORROW=1, the results are stored and uploaded again; the
// texels read are the same.
void LayerBorrow(AgcDriver::VulkanDevice& device, std::uint8_t* texels, std::uint32_t slice) {
    constexpr auto linear = static_cast<std::uint32_t>(AgcDriver::Graphics::ColorTileMode::Linear);
    const auto surface = AddressOf(texels);
    const auto target = surface + slice * LayerBytes;
    const auto bits = [](float value) { return std::bit_cast<std::uint32_t>(value); };
    auto* sliceTexels = reinterpret_cast<std::uint32_t*>(texels + slice * LayerBytes);
    const auto inGuest = [&](float value) { return std::count(sliceTexels, sliceTexels + LayerBytes / sizeof(std::uint32_t), bits(value)); };
    const auto name = "slice " + std::to_string(slice);
    std::fill_n(reinterpret_cast<std::uint32_t*>(texels), SurfaceBytes / 4u, Initial);
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    // The slice's own image first, stored; then the array's image, uploaded from those bytes.
    DrawSlice(device, surface, slice, linear, true);
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(inGuest(Drawn) == ScissorWidth * Side, name + ": the first draw was not stored");
    for (std::uint32_t layer = 0; layer < Layers; ++layer) {
        LoadLayer(device, surface, layer, linear);
        RequireOutput(layer == slice ? bits(Drawn) : Initial, Initial, "slice " + std::to_string(layer) + " of the linear array after the stored draw into " + name);
    }
    // Drawn again while the array's image is cached, and read through the array before the next
    // wait. WaitIdle stores every drawn linear target, as a label on queue 0 does, so only a read
    // that comes first finds the slice's results pending: the order inside a title's pass. The
    // array is sampled right after the device copy, where a missing barrier or a wrong layer
    // reads other texels.
    DrawSlice(device, surface, slice, linear, true, Layers - 1u, ScissorWidth, 0.5f, false);
    const auto found = StorageTexture::FindPending(target, LayerBytes);
    const bool imported = AgcDriver::Graphics::HostImportCovers(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), surface, SurfaceBytes);
    const bool watched = AgcDriver::GuestMemory::Watched(surface, SurfaceBytes);
    // Pending in the slice's own 2D image is the case the borrow is for. Over memory with no host
    // import or no write stamps the results need not stay pending there: then only the texels the
    // array reads and the bytes in guest memory are checked.
    const bool ownImage = found != nullptr && found->Descriptor().dimension == TextureDimension::k2D && found->Descriptor().baseAddress == target;
    Require(ownImage || !imported || !watched, name + " did not render into its own 2D image");
    const auto own = ownImage ? found : nullptr;
    const bool borrows = own != nullptr && std::getenv("APS5_NO_ALIAS_BORROW") == nullptr && imported && watched;
    if (slice == 0) std::printf("layer borrow: %s; after the draw the slice is %s (host import %d, write stamps %d)\n", borrows ? "the array takes a pending slice on the device" : "the array reads stored results", ownImage ? "pending in its own 2D image" : found != nullptr ? "pending in another image" : "not pending", imported, watched);
    const auto readThroughArray = [&](float value, std::uint32_t outside, const std::string& when) {
        LoadLayer(device, surface, slice, linear, Layers - 1u, false);
        const bool pending = own != nullptr && StorageTexture::FindPending(target, LayerBytes) == own;
        if (borrows) Require(pending && inGuest(value) == 0, name + ": the array's refresh " + when + " stored the slice's results instead of taking them on the device");
        else if (own != nullptr) Require(!pending, name + ": the array's refresh " + when + " left the slice's results pending without taking them on the device");
        device.WaitIdle();
        RequireOutput(bits(value), outside, name + " read through the array " + when);
        Require(inGuest(value) != 0, name + ": the slice's results were not stored at the wait " + when);
    };
    readThroughArray(0.5f, Initial, "after the second draw");
    for (std::uint32_t other = 0; other < Layers; ++other) {
        if (other == slice) continue;
        LoadLayer(device, surface, other, linear);
        RequireOutput(Initial, Initial, "slice " + std::to_string(other) + " after the draw into " + name);
    }
    // Read again after the wait stored the slice: the layer already holds those texels.
    LoadLayer(device, surface, slice, linear);
    RequireOutput(bits(0.5f), Initial, name + " read through the array a second time");
    // The array follows the next draw into the slice.
    DrawSlice(device, surface, slice, linear, true, Layers - 1u, Side, 0.75f, false);
    readThroughArray(0.75f, bits(0.75f), "after the third draw");
    // A CPU write over the slice replaces the layer the array took from the slice's results.
    std::fill_n(sliceTexels, LayerBytes / sizeof(std::uint32_t), bits(0.125f));
    AgcDriver::GuestMemory::CollectWrites(target, LayerBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    LoadLayer(device, surface, slice, linear);
    RequireOutput(bits(0.125f), bits(0.125f), name + " read through the array after a CPU write over the drawn slice");
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    Require(inGuest(0.75f) == 0 && inGuest(0.125f) == static_cast<std::ptrdiff_t>(LayerBytes / sizeof(std::uint32_t)), name + ": results the CPU wrote over reached guest memory");
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
}

bool LayerBorrowBesideUpload(AgcDriver::VulkanDevice& device, std::uint8_t* texels, std::uint32_t slice) {
    constexpr auto swizzleMode = static_cast<std::uint32_t>(AgcDriver::Graphics::ColorTileMode::Linear);
    const auto surface = AddressOf(texels);
    const auto target = surface + slice * LayerBytes;
    const auto written = slice + 1u;
    const auto bits = [](float value) { return std::bit_cast<std::uint32_t>(value); };
    auto* sliceTexels = reinterpret_cast<std::uint32_t*>(texels + slice * LayerBytes);
    const auto inGuest = [&](float value) { return std::count(sliceTexels, sliceTexels + LayerBytes / sizeof(std::uint32_t), bits(value)); };
    const auto name = "layer borrow beside an upload, slice " + std::to_string(slice);
    std::fill_n(reinterpret_cast<std::uint32_t*>(texels), LongArrayBytes / 4u, Initial);
    AgcDriver::GuestMemory::CollectWrites(surface, LongArrayBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    DrawSlice(device, surface, slice, swizzleMode, true, LongArrayLayers - 1u);
    StorageTexture::FlushPending(surface, LongArrayBytes, nullptr, "test");
    device.WaitIdle();
    AgcDriver::GuestMemory::CollectWrites(surface, LongArrayBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    for (std::uint32_t layer = 0; layer < Layers; ++layer) {
        LoadLayer(device, surface, layer, swizzleMode, LongArrayLayers - 1u);
        RequireOutput(layer == slice ? bits(Drawn) : Initial, Initial, name + ": slice " + std::to_string(layer) + " after the stored draw");
    }
    DrawSlice(device, surface, slice, swizzleMode, true, LongArrayLayers - 1u, ScissorWidth, 0.5f, false);
    std::fill_n(reinterpret_cast<std::uint32_t*>(texels + written * LayerBytes), LayerBytes / sizeof(std::uint32_t), bits(0.125f));
    AgcDriver::GuestMemory::CollectWrites(surface + written * LayerBytes, LayerBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    if (!AgcDriver::Graphics::HostImportCovers(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), surface, LongArrayBytes) || !AgcDriver::GuestMemory::Watched(surface, LongArrayBytes)) {
        StorageTexture::FlushPending(surface, LongArrayBytes, nullptr, "test");
        device.WaitIdle();
        return false;
    }
    const auto own = StorageTexture::FindPending(target, LayerBytes);
    Require(own != nullptr && own->Descriptor().dimension == TextureDimension::k2D && inGuest(0.5f) == 0, name + ": the draw into the slice is not pending in the slice's own image");
    auto& code = StoreCodes[slice];
    code = {0x7e020280, 0x7e040280u | slice, 0x7e0602ff, bits(0.75f), 0xf0201128, 0x00010300, 0xbf810000};
    std::vector<std::uint32_t> userData(16, 0u);
    const auto descriptor = SurfaceDescriptor(surface, swizzleMode, Type2DArray, LongArrayLayers - 1u);
    std::copy(descriptor.begin(), descriptor.end(), userData.begin() + 4);
    Dispatch(device, code, userData, false);
    StorageTexture::FlushPending(target, LayerBytes, nullptr, "test");
    device.WaitIdle();
    Require(inGuest(0.75f) == Threads && inGuest(0.5f) == ScissorWidth * (Side - 1u), name + ": " + std::to_string(inGuest(0.75f)) + " texels of the store through the array and " + std::to_string(inGuest(0.5f)) + " of the draw before it are in guest memory, expected " + std::to_string(Threads) + " and " + std::to_string(ScissorWidth * (Side - 1u)));
    LoadLayer(device, surface, slice, swizzleMode, LongArrayLayers - 1u);
    RequireOutput(bits(0.75f), bits(0.75f), name + " read through the array after the store");
    LoadLayer(device, surface, written, swizzleMode, LongArrayLayers - 1u);
    RequireOutput(bits(0.125f), bits(0.125f), name + ": the slice the CPU wrote");
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
    return true;
}

void LayerViewBorrow(AgcDriver::VulkanDevice& device, std::uint8_t* texels, std::uint32_t swizzleMode) {
    const auto surface = AddressOf(texels);
    const auto bits = [](float value) { return std::bit_cast<std::uint32_t>(value); };
    const auto value = [](std::uint32_t layer) { return 0.25f + 0.125f * static_cast<float>(layer); };
    const auto* words = reinterpret_cast<const std::uint32_t*>(texels);
    const auto inGuest = [&](float texel) { return std::count(words, words + SurfaceBytes / sizeof(std::uint32_t), bits(texel)); };
    const auto store = [&](std::uint32_t layer, float texel) {
        auto& code = StoreCodes[layer];
        code = {0x7e020280, 0x7e040280, 0x7e0602ff, bits(texel), 0xf0201128, 0x00010300, 0xbf810000};
        std::vector<std::uint32_t> userData(16, 0u);
        auto descriptor = SurfaceDescriptor(surface, swizzleMode, Type2DArray, Layers - 1u);
        descriptor[4] |= layer << 16u;
        std::copy(descriptor.begin(), descriptor.end(), userData.begin() + 4);
        Dispatch(device, code, userData, false);
    };
    const auto requireLayers = [&](std::uint32_t written, const std::string& when) {
        for (std::uint32_t layer = 0; layer < Layers; ++layer) {
            LoadLayer(device, surface, layer, swizzleMode);
            const auto expected = layer < written ? bits(value(layer)) : Initial;
            RequireOutput(expected, expected, "layer " + std::to_string(layer) + " " + when);
        }
    };
    std::fill_n(reinterpret_cast<std::uint32_t*>(texels), SurfaceBytes / 4u, Initial);
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    for (std::uint32_t layer = 0; layer < Layers; ++layer) store(layer, 0.0625f);
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    std::fill_n(reinterpret_cast<std::uint32_t*>(texels), SurfaceBytes / 4u, Initial);
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    store(0u, value(0u));
    const auto first = StorageTexture::FindPending(surface, SurfaceBytes);
    const bool imported = AgcDriver::Graphics::HostImportCovers(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), surface, SurfaceBytes);
    const bool watched = AgcDriver::GuestMemory::Watched(surface, SurfaceBytes);
    Require(first != nullptr || !imported || !watched, "layer view borrow: the store into layer 0 is not pending");
    const bool borrows = first != nullptr && std::getenv("APS5_NO_ALIAS_BORROW") == nullptr && imported && watched;
    AgcDriver::PerformanceTrace::SetOverlayTotals(true);
    const auto storedBytes = [] { return AgcDriver::PerformanceTrace::TransferredBytes()[static_cast<std::size_t>(AgcDriver::TransferReason::StorageImageWriteBack)]; };
    const auto before = storedBytes();
    store(1u, value(1u));
    const auto stored = storedBytes() - before;
    AgcDriver::PerformanceTrace::SetOverlayTotals(false);
    device.WaitIdle();
    std::printf("layer view borrow: %llu bytes stored by a write through the view based at layer 1\n", static_cast<unsigned long long>(stored));
    if (borrows) Require(stored == 0, "layer view borrow: the view based at layer 1 stored layer 0's results instead of taking them on the device");
    requireLayers(2u, "after stores through the views based at layers 0 and 1");
    for (std::uint32_t layer = 0; layer < Layers; ++layer) store(layer, value(layer));
    device.WaitIdle();
    requireLayers(Layers, "after stores through every view");
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    for (std::uint32_t layer = 0; layer < Layers; ++layer) Require(inGuest(value(layer)) == Threads, "layer view borrow: layer " + std::to_string(layer) + "'s results did not reach guest memory");
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
}

// The array takes a pending image on the device only where that image is whole layers of the
// array's own texels. Any other image over the array is stored by the array's refresh, which then
// reads the stored bytes.
void LayerBorrowFallback(AgcDriver::VulkanDevice& device, std::uint8_t* texels, const std::string& name, std::size_t offset, std::uint32_t side, std::uint32_t info, VkFormat format, float value, std::uint32_t stored, std::uint32_t layer) {
    constexpr auto linear = static_cast<std::uint32_t>(AgcDriver::Graphics::ColorTileMode::Linear);
    const auto surface = AddressOf(texels);
    const auto target = surface + offset;
    const std::size_t bytes = std::size_t{side} * side * 4u;
    std::fill_n(reinterpret_cast<std::uint32_t*>(texels), SurfaceBytes / 4u, Initial);
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    for (std::uint32_t other = 0; other < Layers; ++other) {
        LoadLayer(device, surface, other, linear);
        RequireOutput(Initial, Initial, "slice " + std::to_string(other) + " of the linear array before the draw into " + name);
    }
    DrawTarget(device, DecodePlain(target, side, info, format), side, side, value, false);
    const auto own = StorageTexture::FindPending(target, bytes);
    const bool ownImage = own != nullptr && own->Descriptor().dimension == TextureDimension::k2D && own->Descriptor().baseAddress == target && own->Descriptor().width == side;
    Require(ownImage || !AgcDriver::Graphics::HostImportCovers(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), surface, SurfaceBytes) || !AgcDriver::GuestMemory::Watched(surface, SurfaceBytes), name + " did not render into its own 2D image");
    LoadLayer(device, surface, layer, linear, Layers - 1u, false);
    if (ownImage) Require(StorageTexture::FindPending(target, bytes) != own, name + ": the array's refresh left pending an image that is not whole layers of its texels");
    device.WaitIdle();
    RequireOutput(stored, stored, name + " read through slice " + std::to_string(layer) + " of the array");
    const auto* words = reinterpret_cast<const std::uint32_t*>(texels + offset);
    Require(std::count(words, words + bytes / 4u, stored) == static_cast<std::ptrdiff_t>(bytes / 4u), name + ": the stored results are not in guest memory");
    for (std::uint32_t other = 0; other < Layers; ++other) {
        if (other == layer) continue;
        LoadLayer(device, surface, other, linear);
        RequireOutput(Initial, Initial, "slice " + std::to_string(other) + " after the draw into " + name);
    }
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
}

std::array<std::uint32_t, Layers> StoreSlices(AgcDriver::VulkanDevice& device, std::uint64_t surface, std::uint32_t round) {
    std::array<std::uint32_t, Layers> stored{};
    std::vector<std::uint32_t> userData(16, 0u);
    const auto texture = SurfaceDescriptor(surface, TileR64KBX, Type2DArray, Layers - 1u, Side, Format32UInt);
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    for (std::uint32_t slice = 0; slice < Layers; ++slice) {
        stored[slice] = 0x01000000u * (round * Layers + slice + 1u);
        auto& code = StoreCodes[slice];
        code = {0x7e020280, 0x7e040280u | slice, 0x7e0602ff, stored[slice], 0xf0201128, 0x00010300, 0xbf810000};
        Dispatch(device, code, userData, false);
    }
    return stored;
}

void RequireInGuest(AgcDriver::VulkanDevice& device, const std::uint8_t* texels, const std::array<std::uint32_t, Layers>& expected, std::initializer_list<std::uint32_t> drawn, const std::string& what) {
    StorageTexture::FlushPending(AddressOf(texels), SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    const auto* guest = reinterpret_cast<const std::uint32_t*>(texels);
    for (std::uint32_t slice = 0; slice < Layers; ++slice) {
        const auto* first = guest + slice * (LayerBytes / 4u);
        const auto count = std::count(first, first + LayerBytes / 4u, expected[slice]);
        const auto whole = std::find(drawn.begin(), drawn.end(), slice) != drawn.end();
        Require(count == static_cast<std::ptrdiff_t>(whole ? Side * Side : Threads), what + ": guest memory holds " + std::to_string(count) + " results of slice " + std::to_string(slice));
    }
}

void SharedPendingResults(AgcDriver::VulkanDevice& device, std::uint8_t* texels, bool collapsed) {
    constexpr std::uint32_t rounds = 3;
    constexpr std::uint32_t drawnSlice = 1;
    constexpr std::uint32_t copiedSlice = 2;
    const auto surface = AddressOf(texels);
    const std::string name = collapsed ? "slices drawn as their own 2D images" : "slices drawn through another format of the array";
    std::fill_n(reinterpret_cast<std::uint32_t*>(texels), SurfaceBytes / 4u, Initial);
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const LayerTexel drawn{SurfaceDescriptor(surface, TileR64KBX, Type2DArray, Layers - 1u, Side, Format32UInt), drawnSlice};
    for (std::uint32_t round = 0; round < rounds; ++round) {
        const auto value = 0.25f * static_cast<float>(round + 1u);
        auto expected = StoreSlices(device, surface, round);
        const auto readSlice = [&](std::uint32_t slice, const std::string& when) {
            for (const auto format : {Format32UInt, Format32Float}) {
                LoadLayer(device, surface, slice, TileR64KBX, Layers - 1u, false, format);
                device.WaitIdle();
                RequireOutput(expected[slice], expected[slice], name + ", round " + std::to_string(round) + ": slice " + std::to_string(slice) + " read through format " + std::to_string(format) + " after " + when);
            }
        };
        DrawSlice(device, surface, drawnSlice, TileR64KBX, collapsed, Layers - 1u, Side, value, false);
        expected[drawnSlice] = std::bit_cast<std::uint32_t>(value);
        if (round > 1) readSlice(drawnSlice, "its draw");
        DrawTarget(device, DecodeTarget(surface, copiedSlice, TileR64KBX, collapsed, Layers - 1u), Side, Side, value, false, 0, round == 0 ? nullptr : &drawn);
        expected[copiedSlice] = expected[drawnSlice];
        if (round != 0) {
            readSlice(copiedSlice, "the draw that copied slice " + std::to_string(drawnSlice) + " into it");
            for (std::uint32_t slice = 0; slice < Layers; ++slice) readSlice(slice, "both draws");
        }
        RequireInGuest(device, texels, expected, {drawnSlice, copiedSlice}, name + ", round " + std::to_string(round));
    }
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
}

void SharedPendingReuse(AgcDriver::VulkanDevice& device, std::uint8_t* texels) {
    constexpr std::uint32_t drawnSlice = 1;
    GuestBlock buffers;
    auto* results = reinterpret_cast<std::uint32_t*>(buffers.Data());
    const auto surface = AddressOf(texels);
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    StoreSlices(device, surface, 0);
    DrawSlice(device, surface, drawnSlice, TileR64KBX, false, Layers - 1u, Side, Drawn, false);
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    auto expected = StoreSlices(device, surface, 1);
    LoadCodes[drawnSlice] = LoadCode(drawnSlice);
    auto userData = LoadUserData(SurfaceDescriptor(surface, TileR64KBX, Type2DArray, Layers - 1u, Side, Format32UInt));
    const auto output = BufferDescriptor(results, static_cast<std::uint32_t>(Output.size() * 4u));
    std::copy(output.begin(), output.end(), userData.begin());
    const auto program = Compile(device, LoadCodes[drawnSlice], userData);
    const CompiledShader shader{ShaderStage::Compute, &program, 0};
    auto resources = std::make_shared<ShaderResources>(context, shader);
    Require(resources->SampledTextures().size() == 1, "the load of the array has " + std::to_string(resources->SampledTextures().size()) + " textures");
    const auto source = resources->SampledTextures().front()->SharedStorageSource();
    const bool watched = AgcDriver::GuestMemory::Watched(surface, SurfaceBytes);
    const bool tracked = AgcDriver::Graphics::HostImportCovers(context, surface, SurfaceBytes) && watched;
    Require(resources->Reusable() || !tracked, "the load of the array cannot be used again");
    std::size_t shared = 0;
    std::size_t refreshed = 0;
    float value = 0.5f;
    for (const bool proved : {true, false, true}) {
        value += 0.125f;
        DrawSlice(device, surface, drawnSlice, TileR64KBX, false, Layers - 1u, Side, value, false);
        expected[drawnSlice] = std::bit_cast<std::uint32_t>(value);
        const auto pending = StorageTexture::FindPending(surface, SurfaceBytes);
        const bool behind = source != nullptr && pending == source && source->Descriptor().format == Format32UInt;
        const auto before = behind ? source->Version() : 0;
        ShaderResources::ProofReport report;
        if (!proved || !resources->Revalidate(shader, &report)) resources = std::make_shared<ShaderResources>(context, shader);
        if (behind) Require(source->Version() != before && (!watched || !source->Behind(surface + drawnSlice * LayerBytes, LayerBytes)), std::string(proved ? "a proved view" : "a cached view") + " of the array was used without the draw's results of slice " + std::to_string(drawnSlice));
        shared += behind;
        refreshed += report.path == ShaderResources::ProofPath::OwnRefreshed;
        Require(!proved || !behind || !tracked || report.audited || report.path == ShaderResources::ProofPath::OwnRefreshed, "a proof of the array beside the draw's results did not refresh the array's own image");
        std::fill_n(results, Output.size(), 0xdeadbeefu);
        device.Dispatch(program, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(LoadCodes[drawnSlice].data()));
        device.WaitIdle();
        std::copy_n(results, Output.size(), Output.begin());
        RequireOutput(expected[drawnSlice], expected[drawnSlice], "the array read after a draw into slice " + std::to_string(drawnSlice));
    }
    std::printf("%zu of 3 draws left results in both images, %zu of 2 proofs refreshed the array's own image\n", shared, refreshed);
    RequireInGuest(device, texels, expected, {drawnSlice}, "views kept beside another image's results");
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
}

void SharedPendingTargets(AgcDriver::VulkanDevice& device, std::uint8_t* texels) {
    constexpr std::uint32_t floatSlice = 1;
    constexpr std::uint32_t integerSlice = 3;
    const auto surface = AddressOf(texels);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    for (std::uint32_t round = 0; round < 2; ++round) {
        const auto value = 0.25f * static_cast<float>(round + 1u);
        auto expected = StoreSlices(device, surface, round);
        const auto integers = DecodeTarget(surface, integerSlice, TileR64KBX, false, Layers - 1u, Color32UIntInfo);
        const auto floats = DecodeTarget(surface, floatSlice, TileR64KBX, false, Layers - 1u);
        DrawTarget(device, integers, Side, Side, value, false, 0, nullptr, &floats);
        expected[floatSlice] = expected[integerSlice] = std::bit_cast<std::uint32_t>(value);
        RequireInGuest(device, texels, expected, {floatSlice, integerSlice}, "one draw into two formats of the array, round " + std::to_string(round));
    }
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
}

void SharedPendingLentImage(AgcDriver::VulkanDevice& device, std::uint8_t* texels) {
    const auto surface = AddressOf(texels);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto& context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const auto image = [&](std::uint32_t rows) { return AgcDriver::Graphics::CachedStorageSurface(context, AgcDriver::Graphics::DecodeTextureResource(SurfaceDescriptor(surface, TileR64KBX, Type2D, 0u, rows))); };
    const auto tall = image(3u * Side);
    const auto small = image(2u * Side);
    tall->MarkDirty();
    Require(image(2u * Side) == small, "the small image was replaced");
    tall->MarkUnitsWritten({false, false, true});
    Require(image(2u * Side) == small && tall->AnyLayerPending(), "the refresh of the small image stored the tall image's results");
    const auto serial = StorageTexture::PendingSerial();
    tall->MarkUnitsWritten({true, false, false});
    Require(StorageTexture::PendingSerial() != serial, "a write into results that another image took over did not move the pending serial");
    Require(small->OlderThanPending(surface, LayerBytes) && !small->OlderThanPending(surface + LayerBytes, LayerBytes), "the wrong block of the small image counts as older");
    Require(image(2u * Side) == small, "the small image was replaced after the tall image's second write");
    tall->MarkUnitsWritten({false, false, true});
    const auto beside = StorageTexture::PendingSerial();
    tall->MarkUnitsWritten({false, true, false});
    Require(StorageTexture::PendingSerial() != beside, "a write beside the results that another image took over hid the next write into them");
    small->ForgetUpload();
    Require(image(2u * Side) == small && !small->OlderThanPending(surface, 2u * LayerBytes), "an upload of guest memory replaced results taken from the tall image");
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
}

void SharedPendingThirdImage(AgcDriver::VulkanDevice& device, std::uint8_t* texels) {
    using AgcDriver::DriverDetail::DrawPipeline;
    constexpr auto linear = static_cast<std::uint32_t>(AgcDriver::Graphics::ColorTileMode::Linear);
    const auto surface = AddressOf(texels);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto& context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const auto resource = AgcDriver::Graphics::DecodeTextureResource(SurfaceDescriptor(surface, linear, Type2DArray, Layers - 1u, Side, Format32Float));
    const auto array = AgcDriver::Graphics::CachedStorageSurface(context, resource);
    const auto third = StorageTexture::Create(context, *context.detiler, AgcDriver::Graphics::DecodeTextureResource(SurfaceDescriptor(surface, linear, Type2D, 0u, Side, Format32Float)), 0);
    DrawSlice(device, surface, 0, linear, true, Layers - 1u, Side, 0.75f, false);
    const auto second = StorageTexture::FindPending(surface, LayerBytes);
    const bool ownImage = second != nullptr && second != third && second->ImageLayers() == 1;
    Require(ownImage || !AgcDriver::Graphics::HostImportCovers(context, surface, SurfaceBytes), "the slice was not drawn as its own 2D image");
    if (!ownImage) {
        AgcDriver::Graphics::ClearCachedTextures(device.Device());
        return;
    }
    std::binary_semaphore finish{0};
    DrawPipeline::Queue0().Enqueue([&finish] { finish.acquire(); }, {}, 0, {}, {{surface, surface + LayerBytes}});
    third->MarkDirty();
    const bool sameImage = AgcDriver::Graphics::CachedStorageSurface(context, resource) == array;
    const bool held = third->AnyLayerPending();
    const bool older = array->OlderThanPending(surface, LayerBytes);
    finish.release();
    gpu.unlock();
    DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Flush);
    gpu.lock();
    Require(sameImage, "the array's image was replaced");
    Require(held, "the refresh of the array stored a slice that a queued draw still reads");
    Require(older, "results taken from the slice's second image count as newer than the third image's");
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
}

AgcDriver::Graphics::ColorTarget DecodeTall(std::uint64_t address, std::uint32_t height, std::uint32_t swizzleMode = TileR64KBX) {
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(address >> 8u);
    cx[0x31b] = 0;
    cx[0x31c] = Color32FloatInfo;
    cx[0x31d] = 0;
    cx[0x3b0] = ((Side - 1u) << 14u) | (height - 1u);
    cx[0x3b8] = (TiledAttrib3 & ~(0x1fu << 14u)) | (swizzleMode << 14u);
    cx[0x390] = static_cast<std::uint32_t>(address >> 40u);
    const auto color = AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
    const auto bytes = swizzleMode == TileR64KBX ? std::size_t{height} / Side * LayerBytes : std::size_t{height} * Side * 4u;
    Require(color.format == VK_FORMAT_R32_SFLOAT && color.bytes == bytes && color.address == address && color.arrayAddress == 0, "the tall color view did not decode as a 128-wide R32 image of " + std::to_string(height) + " rows");
    return color;
}

void TallerBorrow(AgcDriver::VulkanDevice& device, std::uint8_t* texels) {
    constexpr std::uint32_t tallRows = 2u * Side;
    constexpr std::size_t tallBytes = 2u * LayerBytes;
    const auto surface = AddressOf(texels);
    const auto bits = [](float value) { return std::bit_cast<std::uint32_t>(value); };
    auto* words = reinterpret_cast<std::uint32_t*>(texels);
    const auto inGuest = [&](float value) { return std::count(words, words + tallBytes / sizeof(std::uint32_t), bits(value)); };
    const auto expected = static_cast<std::ptrdiff_t>(ScissorWidth) * tallRows;
    std::fill_n(words, SurfaceBytes / 4u, Initial);
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto tall = DecodeTall(surface, tallRows);
    DrawTarget(device, tall, Side, ScissorWidth, Drawn, true, tallRows);
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(inGuest(Drawn) == expected, "taller borrow: the first draw into the tall image was not stored");
    Load(device, Sample2DCode, SurfaceDescriptor(surface, TileR64KBX, Type2D, 0u));
    RequireOutput(bits(Drawn), Initial, "the short image over the stored tall image");
    DrawTarget(device, tall, Side, ScissorWidth, 0.5f, false, tallRows);
    const auto found = StorageTexture::FindPending(surface, tallBytes);
    const bool imported = AgcDriver::Graphics::HostImportCovers(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), surface, SurfaceBytes);
    const bool watched = AgcDriver::GuestMemory::Watched(surface, SurfaceBytes);
    const bool ownImage = found != nullptr && found->Descriptor().dimension == TextureDimension::k2D && found->Descriptor().baseAddress == surface && found->Descriptor().height == tallRows && found->BlockUnits();
    Require(ownImage || !imported || !watched, "taller borrow: the second draw did not render into the tall image");
    const bool borrows = ownImage && std::getenv("APS5_NO_ALIAS_BORROW") == nullptr && imported && watched;
    std::printf("taller borrow: %s (host import %d, write stamps %d)\n", borrows ? "the short image takes the tall image's pending blocks on the device" : "the short image reads stored results", imported, watched);
    Load(device, Sample2DCode, SurfaceDescriptor(surface, TileR64KBX, Type2D, 0u), false);
    const bool pending = ownImage && StorageTexture::FindPending(surface, tallBytes) == found;
    const std::pair<std::uint64_t, std::uint64_t> shortRange{surface, surface + LayerBytes};
    const bool shortPending = StorageTexture::AnyPendingUnitsOverlap(std::span(&shortRange, 1u));
    const auto state = " (tall image pending " + std::to_string(pending) + ", its first block pending " + std::to_string(shortPending) + ", " + std::to_string(inGuest(0.5f)) + " texels stored)";
    if (borrows) Require(pending && shortPending && inGuest(0.5f) == 0, "taller borrow: the short image's refresh stored the tall image's results instead of taking them on the device" + state);
    else if (ownImage) Require(!shortPending, "taller borrow: the short image's refresh left the tall image's results over it pending without taking them on the device" + state);
    device.WaitIdle();
    RequireOutput(bits(0.5f), Initial, "the short image after the second draw into the tall image");
    Load(device, Sample2DCode, SurfaceDescriptor(surface, TileR64KBX, Type2D, 0u, tallRows));
    RequireOutput(bits(0.5f), Initial, "the tall image read after the short image took its blocks");
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    Require(inGuest(0.5f) == expected && inGuest(Drawn) == 0, "taller borrow: the tall image's second results were not stored whole");
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
}


void TallerBorrowPartialBlock(AgcDriver::VulkanDevice& device, std::uint8_t* texels) {
    constexpr auto swizzle = static_cast<std::uint32_t>(AgcDriver::Graphics::ColorTileMode::D4KBX);
    constexpr std::uint32_t tallRows = 3u * Side;
    constexpr std::uint32_t shortRows = Side + Side / 4u;
    constexpr std::size_t tallBytes = 3u * LayerBytes;
    const auto surface = AddressOf(texels);
    const auto bits = [](float value) { return std::bit_cast<std::uint32_t>(value); };
    auto* words = reinterpret_cast<std::uint32_t*>(texels);
    const auto inGuest = [&](float value, std::size_t from, std::size_t to) { return std::count(words + from / 4u, words + to / 4u, bits(value)); };
    const auto column = [](std::uint32_t rows) { return static_cast<std::ptrdiff_t>(ScissorWidth) * rows; };
    std::fill_n(words, SurfaceBytes / 4u, Initial);
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto tall = DecodeTall(surface, tallRows, swizzle);
    const auto low = DecodeTall(surface, shortRows, swizzle);
    DrawTarget(device, tall, Side, ScissorWidth, Drawn, true, tallRows);
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(inGuest(Drawn, 0, tallBytes) == column(tallRows), "partial block borrow: the first draw into the tall image was not stored");
    Load(device, Sample2DCode, SurfaceDescriptor(surface, swizzle, Type2D, 0u, shortRows));
    RequireOutput(bits(Drawn), Initial, "the short image that ends inside a block, over the stored tall image");
    DrawTarget(device, tall, Side, ScissorWidth, 0.5f, false, tallRows);
    const auto found = StorageTexture::FindPending(surface, tallBytes);
    const bool imported = AgcDriver::Graphics::HostImportCovers(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), surface, SurfaceBytes);
    const bool watched = AgcDriver::GuestMemory::Watched(surface, SurfaceBytes);
    const bool ownImage = found != nullptr && found->Descriptor().dimension == TextureDimension::k2D && found->Descriptor().baseAddress == surface && found->Descriptor().height == tallRows && found->BlockUnits();
    Require(ownImage || !imported || !watched, "partial block borrow: the second draw did not render into the tall image");
    const bool borrows = ownImage && std::getenv("APS5_NO_ALIAS_BORROW") == nullptr && imported && watched;
    Load(device, Sample2DCode, SurfaceDescriptor(surface, swizzle, Type2D, 0u, shortRows), false);
    const bool pending = ownImage && StorageTexture::FindPending(surface, tallBytes) == found;
    const auto blockPending = [&](std::size_t block) {
        const std::pair<std::uint64_t, std::uint64_t> range{surface + block * LayerBytes, surface + (block + 1u) * LayerBytes};
        return StorageTexture::AnyPendingUnitsOverlap(std::span(&range, 1u));
    };
    const std::array<bool, 3> blocks{blockPending(0), blockPending(1), blockPending(2)};
    const auto state = " (tall image pending " + std::to_string(pending) + ", blocks pending " + std::to_string(blocks[0]) + std::to_string(blocks[1]) + std::to_string(blocks[2]) + ")";
    std::printf("partial block borrow:%s\n", state.c_str());
    if (borrows) Require(pending && blocks[0] && !blocks[1] && blocks[2], "partial block borrow: the short image's refresh took a block it covers only in part instead of storing it, or stored a block it covers whole" + state);
    device.WaitIdle();
    RequireOutput(bits(0.5f), Initial, "the short image that ends inside a block, after the second draw into the tall image");
    DrawTarget(device, low, Side, ScissorWidth, 0.75f, true, shortRows);
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    const auto counts = " (" + std::to_string(inGuest(0.75f, 0, tallBytes)) + " short, " + std::to_string(inGuest(0.5f, 0, tallBytes)) + " tall, " + std::to_string(inGuest(Drawn, 0, tallBytes)) + " stale texels)";
    Require(inGuest(0.75f, 0, tallBytes) == column(shortRows) && inGuest(0.5f, 0, tallBytes) == column(tallRows - shortRows) && inGuest(Drawn, 0, tallBytes) == 0, "partial block borrow: the tall image's rows past the short image were not stored" + counts);
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
}

void ShorterBorrow(AgcDriver::VulkanDevice& device, std::uint8_t* texels, std::uint32_t swizzle, std::uint32_t tallRows, std::uint32_t shortRows, const std::string& name) {
    const std::size_t tallBytes = std::size_t{tallRows} / Side * LayerBytes;
    const std::size_t shortBytes = std::size_t{shortRows} * Side * 4u;
    const auto surface = AddressOf(texels);
    const auto bits = [](float value) { return std::bit_cast<std::uint32_t>(value); };
    auto* words = reinterpret_cast<std::uint32_t*>(texels);
    const auto inGuest = [&](float value, std::size_t from, std::size_t to) { return std::count(words + from / 4u, words + to / 4u, bits(value)); };
    const auto column = [](std::uint32_t rows) { return static_cast<std::ptrdiff_t>(ScissorWidth) * rows; };
    const auto fullUnits = shortBytes / LayerBytes;
    std::fill_n(words, SurfaceBytes / 4u, Initial);
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto tall = DecodeTall(surface, tallRows, swizzle);
    const auto low = DecodeTall(surface, shortRows, swizzle);
    DrawTarget(device, tall, Side, ScissorWidth, Drawn, true, tallRows);
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(inGuest(Drawn, 0, tallBytes) == column(tallRows), name + ": the first draw into the tall image was not stored");
    Load(device, Sample2DCode, SurfaceDescriptor(surface, swizzle, Type2D, 0u, tallRows));
    RequireOutput(bits(Drawn), Initial, name + ": the tall image over the stored draw");
    DrawTarget(device, low, Side, ScissorWidth, 0.5f, false, shortRows);
    const auto found = StorageTexture::FindPending(surface, shortBytes);
    const bool imported = AgcDriver::Graphics::HostImportCovers(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), surface, SurfaceBytes);
    const bool watched = AgcDriver::GuestMemory::Watched(surface, SurfaceBytes);
    const bool ownImage = found != nullptr && found->Descriptor().dimension == TextureDimension::k2D && found->Descriptor().baseAddress == surface && found->Descriptor().height == shortRows && found->BlockUnits();
    Require(ownImage || !imported || !watched, name + ": the draw did not render into the short image");
    const bool borrows = ownImage && std::getenv("APS5_NO_ALIAS_BORROW") == nullptr && imported && watched;
    Load(device, Sample2DCode, SurfaceDescriptor(surface, swizzle, Type2D, 0u, tallRows), false);
    const bool pending = ownImage && StorageTexture::FindPending(surface, shortBytes) == found;
    const auto blockPending = [&](std::size_t block) {
        const std::pair<std::uint64_t, std::uint64_t> range{surface + block * LayerBytes, surface + (block + 1u) * LayerBytes};
        return StorageTexture::AnyPendingUnitsOverlap(std::span(&range, 1u));
    };
    const bool firstPending = blockPending(0);
    const bool edgePending = fullUnits * LayerBytes < shortBytes && blockPending(fullUnits);
    const auto state = " (short image pending " + std::to_string(pending) + ", first block pending " + std::to_string(firstPending) + ", edge block pending " + std::to_string(edgePending) + ", " + std::to_string(inGuest(0.5f, 0, tallBytes)) + " texels stored)";
    std::printf("%s: %s%s\n", name.c_str(), borrows ? "the tall image takes the short image's pending blocks on the device" : "the tall image reads stored results", state.c_str());
    if (borrows) Require(pending && firstPending && !edgePending, name + ": the tall image's refresh stored the short image's whole blocks instead of taking them on the device, or left its edge block pending" + state);
    else if (ownImage) Require(!firstPending, name + ": the tall image's refresh left the short image's results over it pending without taking them on the device" + state);
    device.WaitIdle();
    RequireOutput(bits(0.5f), Initial, name + ": the tall image after the draw into the short image");
    DrawTarget(device, tall, Side, ScissorWidth, 0.75f, false, tallRows);
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    Require(inGuest(0.75f, 0, tallBytes) == column(tallRows) && inGuest(0.5f, 0, tallBytes) == 0 && inGuest(Drawn, 0, tallBytes) == 0, name + ": the tall image's draw over the borrowed blocks was not stored whole, or the short image's superseded results were stored over it");
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
}

void TallerBorrowOtherTiling(AgcDriver::VulkanDevice& device, std::uint8_t* texels) {
    constexpr auto other = static_cast<std::uint32_t>(AgcDriver::Graphics::ColorTileMode::D4KBX);
    constexpr std::uint32_t tallRows = 2u * Side;
    constexpr std::size_t tallBytes = 2u * LayerBytes;
    const auto surface = AddressOf(texels);
    const auto bits = [](float value) { return std::bit_cast<std::uint32_t>(value); };
    auto* words = reinterpret_cast<std::uint32_t*>(texels);
    const auto inGuest = [&](float value) { return std::count(words, words + tallBytes / sizeof(std::uint32_t), bits(value)); };
    const auto expected = static_cast<std::ptrdiff_t>(ScissorWidth) * tallRows;
    std::fill_n(words, SurfaceBytes / 4u, Initial);
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto tall = DecodeTall(surface, tallRows);
    DrawTarget(device, tall, Side, ScissorWidth, Drawn, true, tallRows);
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Load(device, Sample2DCode, SurfaceDescriptor(surface, other, Type2D, 0u));
    DrawTarget(device, tall, Side, ScissorWidth, 0.5f, false, tallRows);
    const auto found = StorageTexture::FindPending(surface, tallBytes);
    const bool ownImage = found != nullptr && found->Descriptor().dimension == TextureDimension::k2D && found->Descriptor().baseAddress == surface && found->Descriptor().height == tallRows && found->BlockUnits();
    Load(device, Sample2DCode, SurfaceDescriptor(surface, other, Type2D, 0u), false);
    const std::pair<std::uint64_t, std::uint64_t> shortRange{surface, surface + LayerBytes};
    const bool shortPending = StorageTexture::AnyPendingUnitsOverlap(std::span(&shortRange, 1u));
    if (ownImage) Require(!shortPending, "other tiling: a short image of another tile mode took the tall image's blocks instead of reading them stored");
    device.WaitIdle();
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    Require(inGuest(0.5f) == expected && inGuest(Drawn) == 0, "other tiling: the tall image's second results were not stored whole");
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
}

void VolumeFromLayers(AgcDriver::VulkanDevice& device, std::uint8_t* texels) {
    constexpr std::uint32_t slice = 1;
    constexpr std::uint32_t volumeSide = Side / 2u;
    const auto surface = AddressOf(texels);
    std::fill_n(reinterpret_cast<std::uint32_t*>(texels), SurfaceBytes / 4u, Initial);
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    DrawSlice(device, surface, slice, TileR64KBX, false);
    const auto pending = StorageTexture::FindPending(surface, SurfaceBytes);
    Require(pending != nullptr && pending->Descriptor().dimension == TextureDimension::k2DArray && pending->ImageLayers() == Layers, "the draw into slice 1 did not render into the image of its array");
    const auto volume = [&](std::uint32_t depth) {
        auto words = SurfaceDescriptor(surface, TileR64KBX, Type3D, depth - 1u, volumeSide);
        words[1] = (words[1] & ~(3u << 30u)) | (((volumeSide - 1u) & 3u) << 30u);
        words[2] = ((volumeSide - 1u) >> 2u) | ((volumeSide - 1u) << 14u);
        return words;
    };
    const auto resource = AgcDriver::Graphics::DecodeTextureResource(volume(Layers));
    Require(resource.dimension == TextureDimension::k3D && resource.width == volumeSide && resource.height == volumeSide, "the volume descriptor did not decode as a 64x64x4 3D texture");
    Require(AgcDriver::Graphics::Texture::CanBlockCopyFrom(*pending, resource), "a volume with one slice per array layer cannot copy the array image's layers");
    Require(!AgcDriver::Graphics::Texture::CanBlockCopyFrom(*pending, AgcDriver::Graphics::DecodeTextureResource(volume(Layers - 1u))), "a volume with fewer slices than the array has layers took the array image's layers");
    for (std::uint32_t depth = 0; depth < Layers; ++depth) {
        auto& code = LoadCodes[depth];
        code = {0x7e020280, 0x7e040280u | depth, 0xf0001110, 0x00010300, 0x34080082, 0xbf8c3f70, 0xe0701000, 0x80000304, 0xbf810000};
        Load(device, code, volume(Layers));
        if (depth == slice) RequireOutput(std::bit_cast<std::uint32_t>(Drawn), Initial, "volume slice 1 sampled after the draw into array layer 1");
        else RequireOutput(Initial, Initial, "volume slice " + std::to_string(depth) + " after the draw into array layer 1");
    }
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
}

std::uint32_t BlockOffset(const AgcDriver::Graphics::TextureSwizzleEquation& equation, std::uint32_t x, std::uint32_t y, std::uint32_t z) {
    const auto coordinates = x | (y << 12u) | (z << 24u);
    std::uint32_t offset = 0;
    for (std::uint32_t bit = 0; bit < equation.bits.size(); ++bit) offset |= (static_cast<std::uint32_t>(std::popcount(coordinates & equation.bits[bit])) & 1u) << bit;
    return offset;
}

void ThickVolumeFromLayers(AgcDriver::VulkanDevice& device, std::uint8_t* texels) {
    constexpr std::uint32_t slice = 1;
    constexpr std::uint32_t volumeSide = Side / 2u;
    constexpr auto swizzleMode = static_cast<std::uint32_t>(AgcDriver::Graphics::ColorTileMode::D64KBX);
    const auto surface = AddressOf(texels);
    auto words = SurfaceDescriptor(surface, swizzleMode, Type3D, Layers - 1u, volumeSide);
    words[1] = (words[1] & ~(3u << 30u)) | (((volumeSide - 1u) & 3u) << 30u);
    words[2] = ((volumeSide - 1u) >> 2u) | ((volumeSide - 1u) << 14u);
    const auto resource = AgcDriver::Graphics::DecodeTextureResource(words);
    const auto geometry = AgcDriver::Graphics::DescribeSurface(resource);
    Require(geometry.thick && geometry.imageDepth == Layers && geometry.guestBytes == SurfaceBytes, "the D64KBX descriptor did not decode as a thick 64x64x4 volume over the whole array");
    const auto* thin = AgcDriver::Graphics::FindTextureSwizzleEquation(swizzleMode, 4u);
    const auto* thick = AgcDriver::Graphics::FindTextureSwizzleEquation(0x100u | swizzleMode, 4u);
    Require(thin != nullptr && thick != nullptr, "the D64KBX swizzle equations are missing");
    std::vector<std::uint32_t> stored(SurfaceBytes / 4u, Initial);
    for (std::uint32_t y = 0; y < Side; ++y) {
        for (std::uint32_t x = 0; x < ScissorWidth; ++x) stored[(slice * LayerBytes + BlockOffset(*thin, x, y, slice)) / 4u] = std::bit_cast<std::uint32_t>(Drawn);
    }
    const auto block = AgcDriver::Graphics::ThickBlockExtent(resource.tileMode, 4u);
    std::fill_n(reinterpret_cast<std::uint32_t*>(texels), SurfaceBytes / 4u, Initial);
    AgcDriver::GuestMemory::CollectWrites(surface, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    DrawSlice(device, surface, slice, swizzleMode, false);
    const auto pending = StorageTexture::FindPending(surface, SurfaceBytes);
    Require(pending != nullptr && pending->Descriptor().dimension == TextureDimension::k2DArray && pending->ImageLayers() == Layers, "the draw into slice 1 did not render into the image of its D64KBX array");
    std::uint32_t drawnTexels = 0;
    for (std::uint32_t half = 0; half < 2u; ++half) {
        for (std::uint32_t depth = 0; depth < Layers; ++depth) {
            auto& code = ThickVolumeCodes[half][depth];
            code = {0x7e020280, 0x7e040280u | depth, 0x34080082, 0x38000080u | (half * Threads), 0xf0001110, 0x00010300, 0xbf8c3f70, 0xe0701000, 0x80000304, 0xbf810000};
            Load(device, code, words);
            for (std::uint32_t lane = 0; lane < Threads; ++lane) {
                const auto x = half * Threads + lane;
                const auto offset = geometry.GuestLayerOffset(depth) + x / block[0] * LayerBytes + BlockOffset(*thick, x, 0u, depth);
                const auto expected = stored[offset / 4u];
                Require(Output[lane] == expected, "thick volume slice " + std::to_string(depth) + " after the draw into array layer 1: texel (" + std::to_string(x) + ", 0) reads " + Hex(Output[lane]) + ", expected " + Hex(expected));
                drawnTexels += expected == std::bit_cast<std::uint32_t>(Drawn) ? 1u : 0u;
            }
        }
    }
    Require(drawnTexels != 0u, "no loaded texel of the thick volume lies in the drawn part of array layer 1");
    Require(!AgcDriver::Graphics::Texture::CanBlockCopyFrom(*pending, resource), "a thick volume took the layers of a thin array image as its depth slices");
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
}
}

int main(int argc, char** argv) {
    try {
        GuestBlock block;
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (argc > 1 && std::strcmp(argv[1], "--taller-borrow") == 0) {
            TallerBorrow(*device, block.Data());
            TallerBorrowPartialBlock(*device, block.Data());
            TallerBorrowOtherTiling(*device, block.Data());
            ShorterBorrow(*device, block.Data(), TileR64KBX, 2u * Side, Side, "shorter borrow");
            ShorterBorrow(*device, block.Data(), static_cast<std::uint32_t>(AgcDriver::Graphics::ColorTileMode::D4KBX), 3u * Side, Side + Side / 4u, "shorter borrow over a partial block");
            std::puts("taller alias borrow tests passed");
            return 0;
        }
        if (argc > 1 && std::strcmp(argv[1], "--shared-pending") == 0) {
            DirectBlock direct;
            SharedPendingResults(*device, direct.Data(), false);
            SharedPendingResults(*device, direct.Data(), true);
            SharedPendingReuse(*device, direct.Data());
            SharedPendingTargets(*device, direct.Data());
            SharedPendingLentImage(*device, direct.Data());
            SharedPendingThirdImage(*device, direct.Data());
            std::puts("array beside another image's pending results tests passed");
            return 0;
        }
        if (argc > 1 && std::strcmp(argv[1], "--volume-from-layers") == 0) {
            VolumeFromLayers(*device, block.Data());
            ThickVolumeFromLayers(*device, block.Data());
            std::puts("volume from array layers tests passed");
            return 0;
        }
        if (argc > 1 && std::strcmp(argv[1], "--layer-borrow") == 0) {
            for (std::uint32_t slice = 0; slice < Layers; ++slice) LayerBorrow(*device, block.Data(), slice);
            const auto bits = [](float value) { return std::bit_cast<std::uint32_t>(value); };
            // Half a layer in: the image's row 64 is row 0 of slice 1.
            LayerBorrowFallback(*device, block.Data(), "an image based inside a layer", LayerBytes / 2u, Side, Color32FloatInfo, VK_FORMAT_R32_SFLOAT, 0.5f, bits(0.5f), 1u);
            // 64 texels wide: its rows 0 and 1 are row 0 of the slice.
            LayerBorrowFallback(*device, block.Data(), "an image of another extent", 2u * LayerBytes, Side / 2u, Color32FloatInfo, VK_FORMAT_R32_SFLOAT, 0.5f, bits(0.5f), 2u);
            // 51 of 255 in each of the four channels.
            LayerBorrowFallback(*device, block.Data(), "an image of another format", LayerBytes, Side, Color8888UnormInfo, VK_FORMAT_R8G8B8A8_UNORM, 0.2f, 0x33333333u, 1u);
            LayerViewBorrow(*device, block.Data(), TileR64KBX);
            std::puts("array layer borrow tests passed");
            return 0;
        }
        if (argc > 1 && std::strcmp(argv[1], "--borrow-beside-upload") == 0) {
            const auto& context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
            if (context.driverId == VK_DRIVER_ID_MESA_LLVMPIPE) AgcDriver::Graphics::SetImportWatch(context, AgcDriver::Graphics::ImportWatch::Watch);
            GuestBlock longArray(LongArrayBytes, 0, true, LongArrayBytes);
            for (std::uint32_t slice = 0; slice + 1u < Layers; ++slice) {
                if (LayerBorrowBesideUpload(*device, longArray.Data(), slice)) continue;
                std::puts("array layer borrow beside an upload: skipped, imported memory does not stay write watched here");
                return VulkanTestSkipped;
            }
            std::puts("array layer borrow beside an upload tests passed");
            return 0;
        }
        Run(*device, block.Data(), TileR64KBX);
        Run(*device, block.Data(), static_cast<std::uint32_t>(AgcDriver::Graphics::ColorTileMode::D64KBX));
        for (std::uint32_t slice = 1; slice < Layers; ++slice) Run(*device, block.Data(), TileR64KBX, true, slice);
        SampleArrayBaseSlice(*device, block.Data());
        UnregisteredUnusedLayer(*device, 0u);
        UnregisteredUnusedLayer(*device, Layers - 1u);
        RetiredArrayLayer(*device);
        UncommittedUnusedLayers(*device, 0u);
        UncommittedUnusedLayers(*device, Layers - 1u);
        NonResidentNeighbourSlices(*device);
        std::puts("array layer target tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
