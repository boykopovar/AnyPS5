#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetTransfer.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/EpochProofCounters.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RecordingPool.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "DepthFastClearHarness.hpp"
#include "HostImportWatch.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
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
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::Require;
using DepthFastClearHarness::BufferDescriptor;
using DepthFastClearHarness::PixelCode;
using DepthFastClearHarness::VertexCode;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Format8Unorm = 1;
constexpr std::uint32_t Format8Uint = 5;
constexpr std::uint32_t Format8Sint = 6;
constexpr std::uint32_t Format16Unorm = 7;
constexpr std::uint32_t Format16Uint = 11;
constexpr std::uint32_t Format32Uint = 20;
constexpr std::uint32_t Format32Sint = 21;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t TypeCube = 11;
constexpr std::uint32_t Type2DArray = 13;
constexpr std::uint32_t Swizzle64KbS = 9;
constexpr std::uint32_t Swizzle64KbZX = 24;
constexpr std::uint64_t SliceBytes = 65536;
constexpr std::size_t BlockBytes = 11u << 20u;
constexpr std::size_t OutputOffset = 0;
constexpr std::size_t ArrayOffset = 0x10000;
constexpr std::size_t CubeOffset = 0x40000;
constexpr std::size_t IntegerOffset = 0xa0000;
constexpr std::size_t DepthBitsOffset = 0xb0000;
constexpr std::size_t OneSliceOffset = 0xd0000;
constexpr std::size_t FirstSliceOffset = 0xe0000;
constexpr std::size_t PaddedCubeOffset = 0x120000;
constexpr std::size_t SmallCubeOffset = 0x180000;
constexpr std::size_t LargeCubeOffset = 0x200000;
constexpr std::size_t GuestDepthBitsOffset = 0x480000;
constexpr std::size_t FrameCopiesOffset = 0x520000;
constexpr std::size_t ReusedArrayOffset = 0x680000;
constexpr std::size_t ReloadOffset = 0x700000;
constexpr std::uint32_t TailLastArray = 255;
constexpr std::uint32_t GapCommittedSlice = 5;
constexpr std::uint32_t TableLanes = 64;
constexpr std::uint32_t TableTextures = 1500;
constexpr std::uint32_t TableStride = 32;
constexpr std::size_t TableSurfaceBytes = 256;
constexpr std::uint32_t Format8888UNorm = 56;
constexpr std::size_t TableSrtOffset = 4096;
constexpr std::size_t TableInputOffset = 8192;
constexpr std::size_t TableOutputOffset = 12288;
constexpr std::size_t TableHeapOffset = 65536;
constexpr std::size_t TableDepthOffset = 0x20000;
constexpr std::size_t TableBlockBytes = 0x40000;
constexpr std::size_t TableSurfaceBlockBytes = (std::size_t{TableTextures} * TableSurfaceBytes + 65535u) & ~std::size_t{65535};
constexpr std::array<std::uint32_t, 25> TableCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080300u, 0xfa000020u, 0xf4080700u, 0xfa000030u,
    0x34080082u, 0x7e200500u, 0x8f108510u, 0xf42c0502u, 0x20000000u, 0xbf8cc07fu,
    0xe0301000u, 0x80030504u, 0xf09c0f08u, 0x00450000u, 0xbf8c3f70u, 0x4a000105u,
    0xe0701000u, 0x80070004u, 0xbf810000u, 0u, 0u};
constexpr std::size_t StencilArrayDepthOffset = 0x720000;
constexpr std::size_t StencilArrayOffset = 0x780000;
constexpr std::size_t StencilUnormDepthOffset = 0x7c0000;
constexpr std::size_t StencilUnormOffset = 0x7e0000;
constexpr std::size_t StencilCubeDepthOffset = 0x800000;
constexpr std::size_t StencilCubeOffset = 0x820000;
constexpr std::size_t ParallelAtlasOffset = 0x840000;
constexpr std::size_t ParallelStencilOffset = 0x860000;
constexpr std::size_t ParallelStencilPlaneOffset = 0x880000;
constexpr std::size_t ParallelD16Offset = 0x8a0000;
constexpr std::size_t EpochExitOffset = 0x8c0000;
constexpr std::size_t EpochSurfaceOffset = 0x8e0000;
constexpr std::size_t EpochUnrelatedOffset = 0x900000;
constexpr std::size_t EpochRetiredOffset = 0x910000;
constexpr std::size_t EpochPerUseOffset = 0x940000;
constexpr std::size_t AliasOffset = 0x980000;
constexpr std::size_t RewrittenArrayOffset = 0x9c0000;
constexpr std::size_t ThinSliceOffset = 0xa00000;
constexpr std::size_t ThinColorOffset = 0xa40000;
constexpr std::size_t ThinVertexOffset = 0xa50000;
constexpr float DrawnDepth = 0.25f;
constexpr float DrawnD16Depth = 0.2f;
constexpr std::uint32_t DrawnD16Bits = 13107;

constexpr std::array<std::uint32_t, 3> LoadDims{1u, 3u, 5u};

std::array<std::uint32_t, 11> LoadCode(std::uint32_t dim, std::uint32_t channel = 0u) {
    return {
        0x7e02020d,
        0x7e04020c,                        // v_mov_b32 v2, s12 (slice or face)
        0xf0001000u | (0x100u << channel) | (dim << 3u),
        0x00010300,
        0xbf8c3f70,                        // s_waitcnt vmcnt(0)
        0x34080082,                        // v_lshlrev_b32 v4, 2, v0
        0xe0701000,                        // buffer_store_dword v3, v4, s[0:3], 0 offen
        0x80000304,
        0xbf810000,                        // s_endpgm
        0xbf810000,
        0xbf810000,
    };
}

alignas(256) std::array<std::uint32_t, 11> Load2D = LoadCode(LoadDims[0]);
alignas(256) std::array<std::uint32_t, 11> LoadCube = LoadCode(LoadDims[1]);
alignas(256) std::array<std::uint32_t, 11> LoadArray = LoadCode(LoadDims[2]);
alignas(256) std::array<std::uint32_t, 11> Load2DGreen = LoadCode(LoadDims[0], 1u);
alignas(256) std::array<std::uint32_t, 11> Load2DBlue = LoadCode(LoadDims[0], 2u);
alignas(256) std::array<std::uint32_t, 11> Load2DAlpha = LoadCode(LoadDims[0], 3u);

enum class Gather { None, LevelZero, BorderAtLevel };

struct alignas(256) GatherProgram {
    std::array<std::uint32_t, 11> words;
};

GatherProgram GatherCode(Gather gather, std::uint32_t channel) {
    constexpr std::uint32_t movHalf = 0x7e0002f0u;
    constexpr std::uint32_t movMinusHalf = 0x7e0002f1u;
    constexpr std::uint32_t gatherLevelZero = 0xf11c0008u;
    constexpr std::uint32_t gatherAtLevel = 0xf1100008u;
    const bool border = gather == Gather::BorderAtLevel;
    const auto move = border ? movMinusHalf : movHalf;
    return {{
        move | (1u << 17u),
        move | (2u << 17u),
        0x7e060280,
        (border ? gatherAtLevel : gatherLevelZero) | (0x100u << channel),
        0x00610301,
        0xbf8c3f70,
        0x34080082,
        0xe0701000,
        0x80000304,
        0xbf810000,
        0xbf810000,
    }};
}

std::array<GatherProgram, 4> GatherPrograms(Gather gather) {
    return {GatherCode(gather, 0u), GatherCode(gather, 1u), GatherCode(gather, 2u), GatherCode(gather, 3u)};
}

std::array<GatherProgram, 4> LevelZeroGathers = GatherPrograms(Gather::LevelZero);
std::array<GatherProgram, 4> BorderGathers = GatherPrograms(Gather::BorderAtLevel);

alignas(256) std::array<std::byte, 320 * 320 * 4> Pixels{};

class GuestBlock {
public:
    using Range = std::pair<std::size_t, std::size_t>;

    explicit GuestBlock(std::size_t size = BlockBytes, bool gpu = true) : GuestBlock({{0, size}}, size, gpu) {}

    GuestBlock(std::vector<Range> committed, std::size_t reserved, bool gpu = true) : committed(std::move(committed)), reserved(reserved) {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(reserved, 65536));
        if (block != nullptr) {
            for (const auto& [offset, bytes] : this->committed) GuestArena::GuestArenaCommit_nid_postfix(block + offset, bytes, PAGE_READWRITE, bytes);
        }
#else
        constexpr std::uintptr_t alignment = 65536;
        void* mapped = mmap(nullptr, reserved + alignment, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + alignment - 1) & ~(alignment - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + reserved != begin + reserved + alignment) munmap(reinterpret_cast<void*>(aligned + reserved), begin + alignment - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            const bool mapped = std::all_of(this->committed.begin(), this->committed.end(), [&](const Range& range) { return mprotect(block + range.first, range.second, PROT_READ | PROT_WRITE) == 0; });
            if (!mapped) {
                munmap(block, reserved);
                block = nullptr;
            } else {
                for (const auto& [offset, bytes] : this->committed) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block + offset, bytes);
            }
        }
#endif
        Require(block != nullptr, "depth plane sampling: cannot allocate the guest block");
        for (const auto& [offset, bytes] : this->committed) {
            std::memset(block + offset, 0, bytes);
            GuestAllocations::Mutation().Add(block + offset, bytes, true, true, gpu);
            AgcDriver::GuestMemory::CollectWritesUncached(reinterpret_cast<std::uintptr_t>(block + offset), bytes);
        }
    }

    ~GuestBlock() {
        for (const auto& range : committed) GuestAllocations::Mutation().Remove(block + range.first);
#ifdef _WIN32
        for (const auto& [offset, bytes] : committed) GuestArena::GuestArenaReset_nid_postfix(block + offset, bytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, reserved);
#else
        for (const auto& [offset, bytes] : committed) GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block + offset, bytes);
        munmap(block, reserved);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* At(std::size_t offset) { return block + offset; }

private:
    std::vector<Range> committed;
    std::size_t reserved;
    std::uint8_t* block = nullptr;
};

struct Shape {
    std::uint32_t format;
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t type;
    std::uint32_t lastArray;
    std::uint32_t swizzle;
    std::uint32_t baseArray = 0;
    std::uint32_t select = 0xfacu;
    std::uint32_t channel = 0;
    Gather gather = Gather::None;
    std::uint32_t borderColor = 0;
};

const std::array<std::uint32_t, 11>& LoadProgram(const Shape& shape, bool shaderImage2D) {
    if (shape.gather != Gather::None) return (shape.gather == Gather::BorderAtLevel ? BorderGathers : LevelZeroGathers).at(shape.channel).words;
    if (shape.channel != 0u) return *std::array{&Load2D, &Load2DGreen, &Load2DBlue, &Load2DAlpha}.at(shape.channel);
    return shaderImage2D ? Load2D : shape.type == TypeCube ? LoadCube : shape.type == Type2DArray ? LoadArray : Load2D;
}

std::array<std::uint32_t, 8> TextureDescriptor(const void* data, const Shape& shape) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (shape.format << 20u) | (((shape.width - 1u) & 3u) << 30u),
        ((shape.width - 1u) >> 2u) | ((shape.height - 1u) << 14u),
        shape.select | (shape.swizzle << 20u) | (shape.type << 28u),
        shape.lastArray | (shape.baseArray << 16u),
        0u, 0u, 0u,
    };
}

std::uint32_t Bits(float value) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

// Draws a full-target triangle at depth `z` into the depth surface at `address`, which makes the driver create the
// surface (the base slice a later plane copy reads from the surface instead of from guest memory).
alignas(256) constexpr std::array<std::uint32_t, 4> NullPixelCode{0x7e0002f2u, 0xf8001890u, 0x00000000u, 0xbf810000u};

void DrawTriangle(AgcDriver::VulkanDevice& device, VkExtent2D extent, float z, const std::optional<AgcDriver::Graphics::ColorTarget>& color, std::optional<AgcDriver::Graphics::DepthTarget> depth, std::optional<std::uint8_t> stencilValue = std::nullopt, bool waitIdle = true, bool depthWrite = true) {
    static std::deque<std::vector<std::array<float, 4>>> vertexData;
    vertexData.push_back({{-1.0f, -1.0f, z, 1.0f}, {3.0f, -1.0f, z, 1.0f}, {-1.0f, 3.0f, z, 1.0f}});
    const auto& vertices = vertexData.back();
    const auto target = device.Target();
    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto vertexBuffer = BufferDescriptor(vertices.data(), 16u, static_cast<std::uint32_t>(vertices.size()));
    std::copy(vertexBuffer.begin(), vertexBuffer.end(), vertexUserData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertexRequest{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {32, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertexRequest.useCache = false;
    const auto vertex = ShaderRecompiler::Recompile(vertexRequest);
    const auto vertexPush = static_cast<std::uint32_t>(vertex.pushConstants.size());
    ShaderRecompiler::ShaderPixelStageInfo pixelInfo{};
    pixelInfo.wave32 = true;
    pixelInfo.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    pixelInfo.posX = true;
    pixelInfo.posY = true;
    pixelInfo.targetOutputMode[0] = color.has_value() ? 9u : 0u;
    pixelInfo.targetExportMapping.fill(0xe4u);
    std::vector<std::uint32_t> pixelUserData(4, 0u);
    const auto pixelCode = color.has_value() ? std::span<const std::uint32_t>(PixelCode) : std::span<const std::uint32_t>(NullPixelCode);
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(pixelCode.data()), std::as_bytes(pixelCode)}}};
    ShaderRecompiler::RecompileRequest fragmentRequest{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(pixelCode.data()), pixelCode, 0, {}},
        {32, 0, pixelUserData, std::nullopt, pixelInfo, std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    fragmentRequest.useCache = false;
    const auto pixel = ShaderRecompiler::Recompile(fragmentRequest);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertex, 0},
        {ShaderStage::Fragment, &pixel, PixelPushOffset(vertexPush, target)}
    }};
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 32u, 32u, std::nullopt, std::nullopt};
    if (color.has_value()) {
        state.color = *color;
        state.colors = {state.color};
        state.hasColorTarget = true;
    } else {
        state.hasColorTarget = false;
    }
    state.depth = depth;
    state.depthTest = depth.has_value();
    state.depthWrite = depth.has_value() && depthWrite;
    state.depthCompare = VK_COMPARE_OP_ALWAYS;
    if (stencilValue.has_value()) {
        state.stencilTest = true;
        state.stencilFront = {VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_REPLACE, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, *stencilValue};
        state.stencilBack = state.stencilFront;
    }
    state.renderExtent = extent;
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(extent.height), static_cast<float>(extent.width), -static_cast<float>(extent.height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, extent};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = color.has_value() ? std::vector<VkPipelineColorBlendAttachmentState>{state.blend} : std::vector<VkPipelineColorBlendAttachmentState>{};
    state.blendConstants = {};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(vertices.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
    if (waitIdle) device.WaitIdle();
}

void DrawDepth(AgcDriver::VulkanDevice& device, std::uint64_t address, VkExtent2D extent, VkFormat format, float z, std::uint32_t swizzle = 0, std::uint64_t stencilAddress = 0, std::optional<std::uint8_t> stencilValue = std::nullopt, bool depthOnly = false, bool waitIdle = true, bool write = true) {
    std::optional<AgcDriver::Graphics::ColorTarget> color;
    if (!depthOnly) color = AgcDriver::Graphics::ColorTarget{reinterpret_cast<std::uintptr_t>(Pixels.data()), extent, VK_FORMAT_R8G8B8A8_UNORM, AgcDriver::Graphics::ColorTargetLayout(extent.width, extent.height, AgcDriver::Graphics::ColorTileMode::Linear).Bytes(), 0xe4u};
    AgcDriver::Graphics::DepthTarget depth{address, stencilAddress, extent, format, 1.0f, 0};
    depth.depthSwizzle = swizzle;
    DrawTriangle(device, extent, z, color, depth, stencilValue, waitIdle, write);
}

void DrawColor(AgcDriver::VulkanDevice& device, std::uint64_t address, VkExtent2D extent) {
    AgcDriver::Graphics::ColorTarget color{address, extent, VK_FORMAT_R32_SFLOAT, AgcDriver::Graphics::ColorTargetLayout(extent.width, extent.height, AgcDriver::Graphics::ColorTileMode::RenderTarget).Bytes(), 0xe4u};
    color.tileMode = AgcDriver::Graphics::ColorTileMode::RenderTarget;
    color.surfaceAddress = address;
    color.surfaceExtent = extent;
    DrawTriangle(device, extent, 0.0f, color, std::nullopt);
}

ShaderRecompiler::RecompileResult CompileLoad(AgcDriver::VulkanDevice& device, std::uint8_t* texels, const Shape& shape, std::uint32_t slice, std::span<std::uint32_t> output, bool shaderImage2D = false, std::uint32_t row = 0, std::uintptr_t metadata = 0, bool metadataPipeAligned = false, bool useCache = false) {
    const auto& code = LoadProgram(shape, shaderImage2D);
    std::vector<std::uint32_t> userData(16, 0u);
    const auto out = std::array<std::uint32_t, 4>{static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(output.data())), static_cast<std::uint32_t>((reinterpret_cast<std::uintptr_t>(output.data()) >> 32u) & 0xffffu), static_cast<std::uint32_t>(output.size_bytes()), 0x31016facu};
    auto texture = TextureDescriptor(texels, shape);
    if (metadata != 0) {
        const auto meta = metadata >> 8u;
        texture[6] = (metadataPipeAligned ? 1u << 19u : 0u) | (1u << 20u) | (1u << 21u) | (static_cast<std::uint32_t>(meta & 0xffu) << 24u);
        texture[7] = static_cast<std::uint32_t>(meta >> 8u);
    }
    std::copy(out.begin(), out.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    userData[12] = slice;
    userData[13] = row;
    userData[15] = shape.borderColor << 30u;
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(std::span(code))}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = useCache;
    return ShaderRecompiler::Recompile(request);
}

void DispatchLoad(AgcDriver::VulkanDevice& device, const ShaderRecompiler::RecompileResult& result, const Shape& shape, std::span<std::uint32_t> output, bool shaderImage2D = false) {
    const auto& code = LoadProgram(shape, shaderImage2D);
    std::fill(output.begin(), output.end(), 0xdeadbeefu);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void Load(AgcDriver::VulkanDevice& device, std::uint8_t* texels, const Shape& shape, std::uint32_t slice, std::span<std::uint32_t> output, bool shaderImage2D = false, std::uint32_t row = 0, bool useCache = false) {
    const auto result = CompileLoad(device, texels, shape, slice, output, shaderImage2D, row, 0, false, useCache);
    DispatchLoad(device, result, shape, output, shaderImage2D);
}

void Expect(std::span<const std::uint32_t> output, std::uint32_t expected, const std::string& what) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        char text[160];
        std::snprintf(text, sizeof(text), "%s: texel %u read 0x%08x, expected 0x%08x", what.c_str(), tid, output[tid], expected);
        Require(output[tid] == expected, text);
    }
}

void FillSlice(std::uint8_t* slice, std::uint64_t bytes, std::uint32_t value, std::uint32_t elementBytes) {
    for (std::uint64_t offset = 0; offset < bytes; offset += elementBytes) std::memcpy(slice + offset, &value, elementBytes);
}

// A 3-slice D32 array: slice 0 from the live depth surface, slices 1 and 2 from guest memory (detiled).
void ArrayCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    auto* base = block.At(ArrayOffset);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(base), {128, 128}, VK_FORMAT_D32_SFLOAT, DrawnDepth);
    FillSlice(base + SliceBytes, SliceBytes, Bits(0.5f), 4u);
    FillSlice(base + 2u * SliceBytes, SliceBytes, Bits(0.75f), 4u);
    const Shape shape{Format32Float, 128, 128, Type2DArray, 2, Swizzle64KbZX};
    const std::array<float, 3> expected{DrawnDepth, 0.5f, 0.75f};
    for (std::uint32_t slice = 0; slice < 3u; ++slice) {
        Load(device, base, shape, slice, output);
        Expect(output, Bits(expected[slice]), "D32 2D array slice " + std::to_string(slice));
    }
}

void ReusedArrayCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    auto* base = block.At(ReusedArrayOffset);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(base), {128, 128}, VK_FORMAT_D32_SFLOAT, DrawnDepth);
    FillSlice(base + SliceBytes, SliceBytes, Bits(0.5f), 4u);
    FillSlice(base + 2u * SliceBytes, SliceBytes, Bits(0.75f), 4u);
    const Shape shape{Format32Float, 128, 128, Type2DArray, 2, Swizzle64KbZX};
    const auto first = CompileLoad(device, base, shape, 0, output);
    const auto second = CompileLoad(device, base, shape, 1, output);
    auto& cache = AgcDriver::Graphics::SharedResourceCache();
    cache.Clear();
    DispatchLoad(device, first, shape, output);
    Expect(output, Bits(DrawnDepth), "reused D32 array slice 0");
    if (std::getenv("APS5_NO_PER_USE_TEXTURE_TEMPLATES") == nullptr && std::getenv("APS5_NO_HOST_IMPORT") == nullptr) Require(cache.Size() != 0, "a dispatch over a depth plane copy did not enter the resource cache");
    DispatchLoad(device, second, shape, output);
    Expect(output, Bits(0.5f), "reused D32 array slice 1");
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(base), {128, 128}, VK_FORMAT_D32_SFLOAT, 0.625f);
    DispatchLoad(device, first, shape, output);
    Expect(output, Bits(0.625f), "reused D32 array slice 0 after the surface was drawn again");
    FillSlice(base + SliceBytes, SliceBytes, Bits(0.875f), 4u);
    DispatchLoad(device, second, shape, output);
    Expect(output, Bits(0.875f), "reused D32 array slice 1 after its guest memory changed");
    DispatchLoad(device, first, shape, output);
    Expect(output, Bits(0.625f), "reused D32 array slice 0 dispatched again unchanged");
}

ShaderRecompiler::RecompileResult CompileTable(AgcDriver::VulkanDevice& device, GuestBlock& block) {
    const auto base = reinterpret_cast<std::uint64_t>(block.At(0));
    const auto srt = reinterpret_cast<std::uint64_t>(block.At(TableSrtOffset));
    const std::array<std::uint32_t, 2> userData{static_cast<std::uint32_t>(srt), static_cast<std::uint32_t>(srt >> 32u)};
    const std::span<const std::uint32_t> code(reinterpret_cast<const std::uint32_t*>(block.At(0)), TableCode.size());
    const std::array<ShaderRecompiler::MemoryRegion, 3> memory{{
        {base, std::as_bytes(code)},
        {srt, std::as_bytes(std::span<const std::uint32_t>(reinterpret_cast<const std::uint32_t*>(block.At(TableSrtOffset)), 64))},
        {reinterpret_cast<std::uint64_t>(block.At(TableHeapOffset)), std::as_bytes(std::span<const std::uint32_t>(reinterpret_cast<const std::uint32_t*>(block.At(TableHeapOffset)), static_cast<std::size_t>(TableTextures) * TableStride / 4u))},
    }};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{TableLanes, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, base, code, 0, {}},
        {TableLanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void TableOverBoundCase(AgcDriver::VulkanDevice& device) {
    auto& block = *new GuestBlock(TableBlockBytes, true);
    auto& surfaces = *new GuestBlock(TableSurfaceBlockBytes, false);
    std::memcpy(block.At(0), TableCode.data(), sizeof(TableCode));
    auto* depth = block.At(TableDepthOffset);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(depth), {256, 128}, VK_FORMAT_D16_UNORM, DrawnD16Depth);
    const auto plane = TextureDescriptor(depth, {Format16Uint, 256, 128, Type2D, 0, Swizzle64KbS});
    std::memcpy(block.At(TableHeapOffset), plane.data(), sizeof(plane));
    for (std::uint32_t texture = 1; texture < TableTextures; ++texture) {
        const auto offset = static_cast<std::size_t>(texture) * TableSurfaceBytes;
        std::memset(surfaces.At(offset), static_cast<int>(texture & 0xffu), TableSurfaceBytes);
        const auto surface = reinterpret_cast<std::uint64_t>(surfaces.At(offset));
        const std::array<std::uint32_t, 8> words{static_cast<std::uint32_t>(surface >> 8u), static_cast<std::uint32_t>((surface >> 40u) & 0xffu) | (Format8888UNorm << 20u) | (3u << 30u), 1u | (7u << 14u), 0xfacu | (Type2D << 28u), 0u, 0u, 0u, 0u};
        std::memcpy(block.At(TableHeapOffset + static_cast<std::size_t>(texture) * TableStride), words.data(), sizeof(words));
    }
    auto* srt = reinterpret_cast<std::uint32_t*>(block.At(TableSrtOffset));
    const auto heap = BufferDescriptor(block.At(TableHeapOffset), TableStride, TableTextures);
    const auto input = BufferDescriptor(block.At(TableInputOffset), 0u, TableLanes * 4u);
    const auto output = BufferDescriptor(block.At(TableOutputOffset), 0u, TableLanes * 4u);
    std::copy(heap.begin(), heap.end(), srt);
    std::copy(input.begin(), input.end(), srt + 8);
    std::copy(output.begin(), output.end(), srt + 12);
    AgcDriver::GuestMemory::CollectWritesUncached(reinterpret_cast<std::uintptr_t>(block.At(0)), TableHeapOffset + std::size_t{TableTextures} * TableStride);
    AgcDriver::GuestMemory::CollectWritesUncached(reinterpret_cast<std::uintptr_t>(surfaces.At(0)), TableSurfaceBlockBytes);
    const auto result = CompileTable(device, block);
    const auto table = std::find_if(result.bindings.begin(), result.bindings.end(), [](const auto& binding) { return binding.role == ShaderRecompiler::DescriptorRole::ImageTable; });
    Require(table != result.bindings.end() && table->count == TableTextures, "table over the bound: the program does not bind an image table of " + std::to_string(TableTextures) + " textures");
    using AgcDriver::Graphics::ShaderResources;
    const bool templates = std::getenv("APS5_NO_PER_USE_TEXTURE_TEMPLATES") == nullptr;
    const bool partial = std::getenv("APS5_NO_PER_USE_PARTIAL_WALK") == nullptr;
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const AgcDriver::Graphics::CompiledShader shader{ShaderStage::Compute, &result, 0};
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    auto resources = std::make_shared<ShaderResources>(context, shader);
    const auto& sampled = resources->SampledTextures();
    const auto perUse = std::count_if(sampled.begin(), sampled.end(), [](const auto& texture) { return texture != nullptr && texture->RefreshedPerUse(); });
    const bool planeReuse = std::getenv("APS5_NO_DEPTH_PLANE_REUSE") == nullptr;
    Require(sampled.size() == TableTextures && perUse == (planeReuse ? 0 : 1), "table over the bound: the build holds " + std::to_string(sampled.size()) + " textures, " + std::to_string(perUse) + " of them refreshed per use, instead of " + std::to_string(TableTextures) + " with " + (planeReuse ? "none" : "one"));
    if (planeReuse) return;
    if (!templates) {
        Require(!resources->Reusable(), "table over the bound: APS5_NO_PER_USE_TEXTURE_TEMPLATES kept a build over a per-use texture reusable");
        return;
    }
    Require(resources->Reusable(), "table over the bound: a build over a per-use texture whose " + std::to_string(TableTextures) + " entries all have records is not reusable");
    const auto prove = [&](const char* what) {
        ShaderResources::ProofReport report;
        Require(resources->Revalidate(shader, &report), std::string("table over the bound: the cached build was not proved current ") + what);
        return report;
    };
    const auto path = [](ShaderResources::ProofPath value) { return value == ShaderResources::ProofPath::Fast ? std::string("the fast proof") : value == ShaderResources::ProofPath::OwnRefreshed ? std::string("the own refresh") : std::string("the full walk"); };
    const auto expected = partial ? ShaderResources::ProofPath::Fast : ShaderResources::ProofPath::Full;
    static_cast<void>(prove("after the build"));
    auto report = prove("with its memory unchanged");
    Require(report.path == expected, "table over the bound: a hit with its memory unchanged took " + path(report.path) + " instead of " + path(expected));
    gpu.unlock();
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(depth), {256, 128}, VK_FORMAT_D16_UNORM, 0.6f);
    gpu.lock();
    report = prove("after its depth plane was drawn again");
    Require(report.path == expected, "table over the bound: a hit after its depth plane was drawn again took " + path(report.path) + " instead of " + path(expected));
}

// A cube over six square D32 slices: face 0 from the live surface, faces 1-5 from guest memory.
void CubeCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    auto* base = block.At(CubeOffset);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(base), {128, 128}, VK_FORMAT_D32_SFLOAT, DrawnDepth);
    for (std::uint32_t face = 1; face < 6u; ++face) FillSlice(base + face * SliceBytes, SliceBytes, Bits(static_cast<float>(face) / 8.0f), 4u);
    const Shape shape{Format32Float, 128, 128, TypeCube, 0, Swizzle64KbZX};
    for (std::uint32_t face = 0; face < 6u; ++face) {
        Load(device, base, shape, face, output);
        Expect(output, Bits(face == 0 ? DrawnDepth : static_cast<float>(face) / 8.0f), "D32 cube face " + std::to_string(face));
    }
}

// A D16 plane read through an R16_UINT view (a non-depth swizzle, so not flagged as depth bits): the raw depth value.
void IntegerCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    auto* base = block.At(IntegerOffset);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(base), {256, 128}, VK_FORMAT_D16_UNORM, DrawnD16Depth);
    Load(device, base, {Format16Uint, 256, 128, Type2D, 0, Swizzle64KbS}, 0, output);
    Expect(output, DrawnD16Bits, "D16 plane as R16_UINT");
}

// A D16 2D array whose R16_UINT T# has a depth swizzle (flagged as depth bits): both slices' raw values.
void DepthBitsArrayCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    auto* base = block.At(DepthBitsOffset);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(base), {256, 128}, VK_FORMAT_D16_UNORM, DrawnD16Depth);
    FillSlice(base + SliceBytes, SliceBytes, 0x1234u, 2u);
    const Shape shape{Format16Uint, 256, 128, Type2DArray, 1, Swizzle64KbZX};
    Load(device, base, shape, 0, output);
    Expect(output, DrawnD16Bits, "D16 depth-bits array slice 0");
    Load(device, base, shape, 1, output);
    Expect(output, 0x1234u, "D16 depth-bits array slice 1");
}

// A 2D shader image over a 2D-array T# reads the array's first slice: a one-slice array, which samples the depth
// image itself, and a 3-slice array, which samples the plane copy.
void DepthBitsBaseSliceCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    Shape shape{Format16Uint, 256, 128, Type2DArray, 1, Swizzle64KbZX};
    shape.baseArray = 1;
    Load(device, block.At(DepthBitsOffset), shape, 0, output);
    Expect(output, 0x1234u, "D16 depth-bits array from base slice 1");
}

void GuestDepthBitsCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    constexpr std::array<std::uint32_t, 9> values{0x00000001u, 0x007fffffu, 0x80000000u, 0x80000001u, 0x7f800001u, 0x7fc00001u, 0xffffffffu, 0x3e800000u, 0x12345678u};
    for (std::size_t index = 0; index < values.size(); ++index) {
        auto* base = block.At(GuestDepthBitsOffset + index * SliceBytes);
        FillSlice(base, SliceBytes, values[index], 4u);
        Load(device, base, {Format32Uint, 128, 128, Type2D, 0, Swizzle64KbZX}, 0, output, false, static_cast<std::uint32_t>(index * 13u));
        char what[96];
        std::snprintf(what, sizeof(what), "32-bit depth-bits read of guest memory holding 0x%08x", values[index]);
        Expect(output, values[index], what);
    }
}

void DepthBitsSelectCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    constexpr std::uint32_t selectX = 4;
    constexpr std::uint32_t borderClamp = 6u | (6u << 3u);
    constexpr std::uint32_t borderColors = 3;
    constexpr std::uint32_t opaqueWhite = 2;
    constexpr std::uint32_t stored = 0x12345678u;
    constexpr std::uint32_t negative = 0x80800001u;
    auto* guest = block.At(GuestDepthBitsOffset);
    auto* negativeGuest = block.At(GuestDepthBitsOffset + SliceBytes);
    auto* drawn = block.At(DepthBitsOffset);
    FillSlice(guest, SliceBytes, stored, 4u);
    FillSlice(negativeGuest, SliceBytes, negative, 4u);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(drawn), {256, 128}, VK_FORMAT_D16_UNORM, DrawnD16Depth);
    struct Source {
        std::uint8_t* texels;
        Shape shape;
        std::uint32_t value;
    };
    const std::array<Source, 4> sources{{
        {guest, {Format32Uint, 128, 128, Type2D, 0, Swizzle64KbZX}, stored},
        {guest, {Format32Sint, 128, 128, Type2D, 0, Swizzle64KbZX}, stored},
        {negativeGuest, {Format32Sint, 128, 128, Type2D, 0, Swizzle64KbZX}, negative},
        {drawn, {Format16Uint, 256, 128, Type2D, 0, Swizzle64KbZX}, DrawnD16Bits},
    }};
    constexpr std::array<std::array<std::uint32_t, 4>, 3> selects{{{selectX, selectX, selectX, selectX}, {1u, 1u, selectX, 0u}, {0u, selectX, 0u, 1u}}};
    for (const auto& source : sources) {
        for (const auto& select : selects) {
            for (std::uint32_t access = 0; access < 3u * select.size(); ++access) {
                const auto channel = access % static_cast<std::uint32_t>(select.size());
                const auto gather = std::array{Gather::None, Gather::LevelZero, Gather::BorderAtLevel}.at(access / select.size());
                const bool border = gather == Gather::BorderAtLevel;
                auto shape = source.shape;
                shape.select = select[0] | (select[1] << 3u) | (select[2] << 6u) | (select[3] << 9u);
                shape.channel = channel;
                shape.gather = gather;
                shape.borderColor = border ? channel % borderColors : 0u;
                const auto texel = border ? (shape.borderColor == opaqueWhite ? 1u : 0u) : source.value;
                Load(device, source.texels, shape, border ? borderClamp : 0u, output);
                char what[96];
                std::snprintf(what, sizeof(what), "depth-bits %s of format %u, DST_SEL 0x%03x, channel %u", border ? "border gather" : gather == Gather::LevelZero ? "gather" : "load", shape.format, shape.select, channel);
                Expect(output, select[channel] == selectX ? texel : select[channel], what);
            }
        }
    }
}

void SampleClearedDepthMetadataWithoutFill(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    constexpr VkExtent2D extent{128, 128};
    auto* texels = block.At(ReloadOffset + 0x10000u);
    auto* keys = reinterpret_cast<std::uint32_t*>(block.At(0x910000));
    std::memset(texels, 0, 0x10000u);
    std::fill_n(keys, AgcDriver::Graphics::HtileMetadataBytes(extent) / sizeof(*keys), 0xfffffff0u);
    const Shape shape{Format16Unorm, extent.width, extent.height, Type2D, 0, Swizzle64KbZX};
    const auto sample = CompileLoad(device, texels, shape, 0, output, false, 0, reinterpret_cast<std::uintptr_t>(keys), true);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        DispatchLoad(device, sample, shape, output);
    }
    Expect(output, Bits(1.0f), "unregistered typed D16 HTILE clear 1.0");
    std::printf("unregistered typed D16 HTILE: %u sampled pixels 0x%08x\n", Threads, output.front());
}

void SampleClearedR32MetadataWithoutFill(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    constexpr VkExtent2D extent{128, 128};
    auto* texels = block.At(ReloadOffset + 0x30000u);
    auto* keys = reinterpret_cast<std::uint32_t*>(block.At(0x950000));
    std::memset(texels, 0, 0x10000u);
    std::fill_n(keys, AgcDriver::Graphics::HtileMetadataBytes(extent) / sizeof(*keys), 0xfffc0000u);
    const Shape shape{Format32Float, extent.width, extent.height, Type2D, 0, Swizzle64KbZX};
    const auto sample = CompileLoad(device, texels, shape, 0, output, false, 0, reinterpret_cast<std::uintptr_t>(keys), true);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        DispatchLoad(device, sample, shape, output);
    }
    Expect(output, Bits(1.0f), "unregistered typed R32 HTILE clear 1.0");
    std::printf("unregistered typed R32 HTILE: %u sampled pixels 0x%08x\n", Threads, output.front());
}

bool SamplePendingMetadataWrite(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    using namespace AgcDriver::Graphics;
    constexpr VkExtent2D extent{128, 128};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    auto* texels = block.At(ReloadOffset + 0x20000u);
    auto* keys = reinterpret_cast<std::uint32_t*>(block.At(0x930000));
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(keys));
    std::memset(texels, 0, 0x10000u);
    std::fill_n(keys, bytes / sizeof(*keys), 0xfffffff0u);
    const Shape shape{Format16Unorm, extent.width, extent.height, Type2D, 0, Swizzle64KbZX};
    const auto sample = CompileLoad(device, texels, shape, 0, output, false, 0, reinterpret_cast<std::uintptr_t>(keys), true);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    auto* recorder = Recorder::Active();
    Require(recorder != nullptr, "the pending metadata write case needs the device's active recorder");
    const auto* import = HostImportFor(context, address, bytes);
    if (import == nullptr) {
        std::puts("skipped pending HTILE write: the Vulkan device cannot import the metadata");
        return false;
    }
    const auto commands = recorder->Commands();
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands, import->buffer, address - import->base, bytes, 0xfffc000fu);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_HOST_READ_BIT);
    recorder->NotePendingWrite(address, bytes);
    AgcDriver::GuestMemory::MarkWritten(address, bytes);
    Require(recorder->PendingWriteOverlaps(address, bytes) && keys[0] == 0xfffffff0u, "the expanding metadata write must still be pending when the texture is sampled");
    DispatchLoad(device, sample, shape, output);
    Expect(output, Bits(0.0f), "a pending GPU write that expands the HTILE must make the descriptor read its stored texels");
    Require(std::all_of(keys, keys + bytes / sizeof(*keys), [](std::uint32_t word) { return word == 0xfffc000fu; }), "the pending GPU write over the HTILE did not land");
    std::printf("pending HTILE write: %u sampled pixels 0x%08x\n", Threads, output.front());
    return true;
}

void SampleStoredDepthClear(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    using namespace AgcDriver::Graphics;
    constexpr VkExtent2D extent{128, 128};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    auto* texels = block.At(ReloadOffset + 0x40000u);
    auto* keys = reinterpret_cast<std::uint32_t*>(block.At(0x970000));
    const auto metadata = reinterpret_cast<std::uintptr_t>(keys);
    std::fill_n(keys, bytes / sizeof(*keys), 0xfffc000fu);
    DepthTarget depth{reinterpret_cast<std::uintptr_t>(texels), 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    depth.depthSwizzle = XorSwizzleMode(TextureTileMode::kZ64KBX);
    depth.htileAddress = metadata;
    DrawTriangle(device, extent, DrawnDepth, std::nullopt, depth);
    const Shape shape{Format32Float, extent.width, extent.height, Type2D, 0, Swizzle64KbZX};
    const auto sample = CompileLoad(device, texels, shape, 0, output, false, 0, metadata, true);
    const auto load = [&] {
        AgcDriver::GuestMemory::BumpCollectEpoch();
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        DispatchLoad(device, sample, shape, output);
    };
    load();
    Expect(output, Bits(DrawnDepth), "depth sampled before a clear was stored in its HTILE");
    std::fill_n(keys, bytes / sizeof(*keys), 0xfffffff0u);
    load();
    Expect(output, Bits(1.0f), "depth sampled after a clear was stored in its HTILE");
    auto withoutHtile = depth;
    withoutHtile.htileAddress = 0;
    DrawTriangle(device, extent, DrawnDepth, std::nullopt, withoutHtile);
    load();
    Expect(output, Bits(DrawnDepth), "depth drawn after its stored HTILE clear was sampled");
    std::printf("HTILE clear stored without a fill: sampled, drawn over and sampled again\n");
}

void SampleDepthBesideHtileReach(AgcDriver::VulkanDevice& device, GuestBlock& block) {
    using namespace AgcDriver::Graphics;
    constexpr VkExtent2D extent{128, 128};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    auto* keys = reinterpret_cast<std::uint32_t*>(block.At(0x990000));
    const auto metadata = reinterpret_cast<std::uintptr_t>(keys);
    std::fill_n(keys, bytes / sizeof(*keys), 0xfffc000fu);
    DepthTarget depth{reinterpret_cast<std::uintptr_t>(block.At(ReloadOffset + 0x50000u)), 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    depth.depthSwizzle = XorSwizzleMode(TextureTileMode::kZ64KBX);
    depth.htileAddress = metadata;
    DrawTriangle(device, extent, DrawnDepth, std::nullopt, depth);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    auto* recorder = Recorder::Active();
    Require(recorder != nullptr, "the HTILE reach case needs the device's active recorder");
    static_cast<void>(recorder->Commands());
    const std::array reach{std::pair<std::uint64_t, std::uint64_t>{metadata, metadata + bytes}};
    recorder->NotePendingReach(reach);
    Require(recorder->PendingWriteOverlaps(metadata, bytes), "the reach over the HTILE was not noted");
    GuestTextureResource resource{};
    resource.baseAddress = depth.address;
    resource.width = extent.width;
    resource.height = extent.height;
    resource.format = Format32Float;
    resource.dimension = TextureDimension::k2D;
    resource.tileMode = TextureTileMode::kZ64KBX;
    resource.mipCount = resource.allocatedMipCount = 1u;
    resource.dccAddress = metadata;
    resource.dccPipeAligned = true;
    resource.dstSelX = 4u; resource.dstSelY = 5u; resource.dstSelZ = 6u; resource.dstSelW = 7u;
    const std::array<std::uint32_t, 8> descriptor{};
    Require(DepthSurfaceTexture(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), descriptor, resource, {}) != nullptr, "depth could not be sampled while a dispatch may write its HTILE");
    Require(recorder->PendingWriteOverlaps(metadata, bytes), "sampling depth waited for a dispatch that only may write its HTILE");
}

void SampleExpandedDepthMetadata(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    auto* texels = block.At(ReloadOffset);
    auto* keys = reinterpret_cast<std::uint32_t*>(block.At(0x900000));
    std::fill_n(keys, 4096u / sizeof(*keys), 0xfffc000fu);
    const VkExtent2D extent{128, 128};
    const auto surface = reinterpret_cast<std::uintptr_t>(texels);
    const auto metadata = reinterpret_cast<std::uintptr_t>(keys);
    AgcDriver::Graphics::DepthTarget depth{surface, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    depth.depthSwizzle = AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX);
    depth.htileAddress = metadata;
    DrawTriangle(device, extent, DrawnDepth, std::nullopt, depth);
    const Shape shape{Format32Float, extent.width, extent.height, Type2D, 0, Swizzle64KbZX};
    const auto sample = CompileLoad(device, texels, shape, 0, output, false, 0, metadata);
    std::fill(output.begin(), output.end(), 0xdeadbeefu);
    const auto program = reinterpret_cast<std::uintptr_t>(Load2D.data());
    auto prepared = device.PrepareDispatch(sample, {}, Threads, program);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        device.Dispatch(sample, 1, 1, 1, {}, program, std::move(prepared));
        device.WaitIdle();
    }
    Expect(output, Bits(DrawnDepth), "expanded HTILE through a resident D32 sampled view");
    std::printf("resident depth 0x%llx HTILE 0x%llx word 0x%08x: %u sampled pixels 0x%08x\n",
                static_cast<unsigned long long>(surface), static_cast<unsigned long long>(metadata), keys[0], Threads, output.front());
}

bool GuestWriteAfterDrawCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    auto* base = block.At(ReloadOffset);
    if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(reinterpret_cast<std::uintptr_t>(base), SliceBytes)) {
        std::puts("guest memory has no write watch: the guest write after a draw is not checked");
        return false;
    }
    const Shape shape{Format32Float, 128, 128, Type2D, 0, Swizzle64KbZX};
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(base), {128, 128}, VK_FORMAT_D32_SFLOAT, DrawnDepth, AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX));
    Load(device, base, shape, 0, output);
    Expect(output, Bits(DrawnDepth), "D32 plane sampled after a draw");
    FillSlice(base, SliceBytes, Bits(0.75f), 4u);
    Load(device, base, shape, 0, output);
    Expect(output, Bits(0.75f), "D32 plane the guest wrote after a draw, sampled before its surface is bound again");
    return true;
}

bool GuestWriteUnderArrayCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    auto* base = block.At(RewrittenArrayOffset);
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(address, 2u * SliceBytes)) {
        std::puts("guest memory has no write watch: the guest write under a sampled depth array is not checked");
        return false;
    }
    const auto swizzle = AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX);
    const Shape shape{Format32Float, 128, 128, Type2DArray, 1, Swizzle64KbZX};
    const auto expect = [&](float first, float second, const std::string& when) {
        Load(device, base, shape, 0, output);
        Expect(output, Bits(first), "D32 array slice 0 " + when);
        Load(device, base, shape, 1, output);
        Expect(output, Bits(second), "D32 array slice 1 " + when);
    };
    DrawDepth(device, address, {128, 128}, VK_FORMAT_D32_SFLOAT, DrawnDepth, swizzle);
    DrawDepth(device, address + SliceBytes, {128, 128}, VK_FORMAT_D32_SFLOAT, 0.5f, swizzle);
    expect(DrawnDepth, 0.5f, "after both slices were drawn");
    FillSlice(base, SliceBytes, Bits(0.75f), 4u);
    expect(0.75f, 0.5f, "after the guest wrote slice 0");
    FillSlice(base + SliceBytes, SliceBytes, Bits(0.875f), 4u);
    expect(0.75f, 0.875f, "after the guest wrote slice 1");
    DrawDepth(device, address, {128, 128}, VK_FORMAT_D32_SFLOAT, 0.625f, swizzle);
    expect(0.625f, 0.875f, "after slice 0 was drawn over the guest write");
    return true;
}

void ExpectMemory(const std::uint8_t* base, std::uint64_t bytes, float expected, const std::string& what) {
    for (std::uint64_t offset = 0; offset < bytes; offset += 4u) {
        std::uint32_t bits = 0;
        std::memcpy(&bits, base + offset, sizeof(bits));
        char text[160];
        std::snprintf(text, sizeof(text), "%s: guest word at +0x%llx holds 0x%08x, expected 0x%08x", what.c_str(), static_cast<unsigned long long>(offset), bits, Bits(expected));
        Require(bits == Bits(expected), text);
    }
}

bool AliasedStoreAfterDrawCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    auto* base = block.At(AliasOffset);
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(base));
    constexpr VkExtent2D extent{128, 256};
    const auto bytes = AgcDriver::Graphics::DepthSliceBytes(extent, 4u);
    if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(address, static_cast<std::size_t>(bytes))) {
        std::puts("guest memory has no write watch: an aliased image stored after a draw is not checked");
        return false;
    }
    const auto swizzle = AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX);
    const Shape shape{Format32Float, extent.width, extent.height, Type2D, 0, Swizzle64KbZX};
    DrawDepth(device, address, extent, VK_FORMAT_D32_SFLOAT, 0.5f, swizzle);
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(address, static_cast<std::size_t>(bytes)));
    device.WaitIdle();
    DrawColor(device, address, {256, 256});
    FillSlice(base + SliceBytes, SliceBytes, Bits(0.75f), 4u);
    DrawDepth(device, address, extent, VK_FORMAT_D32_SFLOAT, DrawnDepth, swizzle);
    Load(device, base, shape, 0, output);
    Expect(output, Bits(DrawnDepth), "D32 plane drawn after an aliasing image's results were recorded, sampled after those results were stored");
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(address, static_cast<std::size_t>(bytes)));
    device.WaitIdle();
    ExpectMemory(base, bytes, DrawnDepth, "D32 plane stored after the aliasing image");
    const auto before = AgcDriver::Graphics::NextRecordOrder();
    DrawDepth(device, address, extent, VK_FORMAT_D32_SFLOAT, 0.375f, swizzle);
    static_cast<void>(AgcDriver::Graphics::KeepNewerDepthUnits(address, static_cast<std::size_t>(bytes), before, [&] { return AgcDriver::GuestMemory::MarkPossiblyWritten(address, static_cast<std::size_t>(bytes)); }));
    Load(device, base, shape, 0, output);
    Expect(output, Bits(0.375f), "D32 plane sampled after a GPU write recorded before its draw completed");
    const auto after = AgcDriver::Graphics::NextRecordOrder();
    static_cast<void>(AgcDriver::Graphics::KeepNewerDepthUnits(address, static_cast<std::size_t>(bytes), after, [&] { return AgcDriver::GuestMemory::MarkPossiblyWritten(address, static_cast<std::size_t>(bytes)); }));
    Load(device, base, shape, 0, output);
    Expect(output, Bits(DrawnDepth), "D32 plane sampled after a GPU write recorded after its draw completed");
    return true;
}

bool EpochExitPlaneCase(AgcDriver::VulkanDevice& device, GuestBlock& block) {
    using AgcDriver::Graphics::ShaderResources;
    auto* base = block.At(EpochExitOffset);
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(base));
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    if (context.hostImportAlignment == 0) {
        std::puts("host imports unavailable: a depth plane drawn under a buffer read in place is not checked against the epoch exit");
        return false;
    }
    ShaderRecompiler::RecompileResult program;
    ShaderRecompiler::DescriptorBinding binding;
    binding.kind = ShaderRecompiler::DescriptorKind::StorageBuffer;
    binding.role = ShaderRecompiler::DescriptorRole::GuestBuffers;
    binding.descriptorSet = 0;
    binding.binding = 0;
    binding.count = 1;
    binding.guestDescriptor = {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u) & 0xffffu, static_cast<std::uint32_t>(SliceBytes), 0x31000000u};
    binding.bufferWritten = {false};
    binding.bufferRead = {true};
    program.bindings.push_back(binding);
    const AgcDriver::Graphics::CompiledShader shader{ShaderStage::Compute, &program, 0};
    const bool noFastRevalidate = std::getenv("APS5_NO_FAST_REVALIDATE") != nullptr;
    const auto unrelated = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block.At(EpochUnrelatedOffset)));
    DrawDepth(device, unrelated, {128, 128}, VK_FORMAT_D32_SFLOAT, DrawnDepth, AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX), 0, std::nullopt, true);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    AgcDriver::GuestMemory::MarkProofThread();
    Require(ShaderResources::EpochProofs(), "depth plane epoch exit: epoch proofs are off");
    Require(AgcDriver::Graphics::DepthPlanesStale(), "depth plane epoch exit: the draw away from the buffer left no stale plane");
    Require(AgcDriver::Graphics::DepthPlanesStaleOver(unrelated + 4u, 4u), "depth plane epoch exit: a range inside the stale plane was not reported stale");
    Require(!AgcDriver::Graphics::DepthPlanesStaleOver(unrelated + 4u, 0u), "depth plane epoch exit: an empty range inside a stale plane was reported stale");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    auto resources = std::make_shared<ShaderResources>(context, shader);
    const auto reads = resources->InPlaceReads();
    const bool inPlace = std::any_of(reads.begin(), reads.end(), [&](const auto& range) { return range.first <= address && range.second >= address + SliceBytes; });
    if (!resources->Reusable() || !inPlace) {
        std::puts("the plane's buffer was not read in place from its import in a reusable build: the depth plane epoch exit is not checked");
        return false;
    }
    Require(resources->Revalidate(shader), "depth plane epoch exit: the buffer build did not prove current");
    const auto reusesBefore = AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum();
    const bool unrelatedExit = resources->Revalidate(shader) && AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum() != reusesBefore;
    const bool unrelatedStale = AgcDriver::Graphics::DepthPlanesStale();
    std::printf("depth plane epoch exit: with a stale plane outside the buffer (%s), an unchanged buffer build %s the exit\n", unrelatedStale ? "still stale" : "stored", unrelatedExit ? "took" : "did not take");
    Require(unrelatedStale, "depth plane epoch exit: proving the buffer build stored a plane outside the buffer");
    Require(unrelatedExit != noFastRevalidate, "depth plane epoch exit: an unchanged buffer build did not take the epoch exit while only a plane outside the buffer was stale, or took it with APS5_NO_FAST_REVALIDATE set");
    DrawDepth(device, address, {128, 128}, VK_FORMAT_D32_SFLOAT, DrawnDepth, AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX), 0, std::nullopt, true);
    const bool stale = AgcDriver::Graphics::DepthPlanesStaleOver(address, SliceBytes);
    Require(stale, "depth plane epoch exit: the draw over the buffer did not leave the buffer's plane stale");
    const auto exitBefore = AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum();
    const bool proved = resources->Revalidate(shader);
    const bool exited = AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum() != exitBefore;
    const bool left = !AgcDriver::Graphics::FlushDepthPlanes(address, SliceBytes).empty();
    std::printf("depth plane epoch exit: a draw over the buffer %s its plane stale; the next proof %s the exit and %s, leaving the plane %s\n", stale ? "left" : "did not leave", exited ? "took" : "did not take", proved ? "proved current" : "refused", left ? "unstored" : "stored");
    Require(!proved || !left, "depth plane epoch exit: a reused buffer build read guest memory a depth surface had not stored to");
    Require(resources->Revalidate(shader), "depth plane epoch exit: the buffer build did not prove current after its plane was stored");
    const auto storedBefore = AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum();
    Require(AgcDriver::Graphics::DepthPlanesStale() && resources->Revalidate(shader) && (AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum() != storedBefore) != noFastRevalidate, "depth plane epoch exit: the stored buffer build did not take the exit while only a plane outside the buffer was stale, or took it with APS5_NO_FAST_REVALIDATE set");
    const auto surfacesBefore = AgcDriver::Graphics::DepthSurfacesSerial();
    DrawDepth(device, address, {128, 128}, VK_FORMAT_D32_SFLOAT, 0.5f, AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX), 0, std::nullopt, true);
    const bool kept = AgcDriver::Graphics::DepthSurfacesSerial() == surfacesBefore;
    Require(kept, "depth plane epoch exit: the second draw over the buffer replaced its depth surface");
    Require(AgcDriver::Graphics::DepthPlanesStaleOver(address, SliceBytes), "depth plane epoch exit: the second draw over the buffer did not leave the buffer's plane stale");
    const auto redrawBefore = AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum();
    const bool reproved = resources->Revalidate(shader);
    const bool reexited = AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum() != redrawBefore;
    const bool releft = !AgcDriver::Graphics::FlushDepthPlanes(address, SliceBytes).empty();
    std::printf("depth plane epoch exit: a second draw over the buffer %s its depth surface; the next proof %s the exit and %s, leaving the plane %s\n", kept ? "kept" : "replaced", reexited ? "took" : "did not take", reproved ? "proved current" : "refused", releft ? "unstored" : "stored");
    Require(!reproved || !releft, "depth plane epoch exit: a reused buffer build read guest memory its kept depth surface had not stored to");
    resources.reset();
    return true;
}

void ImportGuestBlockByUnrelatedLoad(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    Load(device, block.At(ReloadOffset), {Format32Float, 128, 128, Type2D, 0, Swizzle64KbZX}, 0, output);
}

void EpochExitSurfaceCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    using AgcDriver::Graphics::ShaderResources;
    auto* base = block.At(EpochSurfaceOffset);
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(base));
    const Shape shape{Format32Float, 128, 128, Type2D, 0, Swizzle64KbZX};
    FillSlice(base, SliceBytes, Bits(0.75f), 4u);
    const auto program = CompileLoad(device, base, shape, 0, output);
    const AgcDriver::Graphics::CompiledShader shader{ShaderStage::Compute, &program, 0};
    ImportGuestBlockByUnrelatedLoad(device, block, output);
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    AgcDriver::GuestMemory::MarkProofThread();
    Require(ShaderResources::EpochProofs(), "depth surface epoch exit: epoch proofs are off");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    auto resources = std::make_shared<ShaderResources>(context, shader);
    Require(resources->Reusable(), "depth surface epoch exit: the plane sampling build is not reusable");
    Require(resources->Revalidate(shader), "depth surface epoch exit: the sampling build did not prove current");
    const auto reusesBefore = AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum();
    Require(resources->Revalidate(shader) && AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum() != reusesBefore, "depth surface epoch exit: an unchanged sampling build did not take the epoch exit");
    const auto surfacesBefore = AgcDriver::Graphics::DepthSurfacesSerial();
    const auto proofBefore = AgcDriver::GuestMemory::ProofSerial();
    DrawDepth(device, address, {128, 128}, VK_FORMAT_D32_SFLOAT, DrawnDepth, AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX), 0, std::nullopt, true, true, false);
    const bool created = AgcDriver::Graphics::DepthSurfacesSerial() != surfacesBefore;
    const bool broke = AgcDriver::GuestMemory::ProofSerial() != proofBefore;
    const bool stale = AgcDriver::Graphics::DepthPlanesStaleOver(address, SliceBytes);
    const auto exitBefore = AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum();
    const bool proved = resources->Revalidate(shader);
    const bool exited = AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum() != exitBefore;
    AgcDriver::GuestMemory::BreakProofs();
    const bool fullProved = resources->Revalidate(shader);
    std::printf("depth surface epoch exit: a depth-tested draw without depth writes %s a surface over the sampled plane (proof serial %s, planes %s); the next proof %s the exit and %s, the full proof %s\n", created ? "created" : "did not create", broke ? "moved" : "kept", stale ? "stale" : "stored", exited ? "took" : "did not take", proved ? "proved current" : "refused", fullProved ? "proved current" : "refused");
    Require(created, "depth surface epoch exit: the draw did not create a depth surface over the sampled plane");
    Require(!broke && !stale, "depth surface epoch exit: the draw moved an input other than the surface serial, so the case does not isolate it");
    Require(!exited, "depth surface epoch exit: the exit was taken after a depth surface was created over the sampled plane");
    Require(!proved || fullProved, "depth surface epoch exit: the exit reused a sampling build the full proof refuses after a depth surface was created over its plane");
    resources.reset();
    Load(device, base, shape, 0, output);
    Expect(output, Bits(0.75f), "depth surface epoch exit: the plane under a surface no draw wrote");
}

void EpochExitRetiredSurfaceCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    using AgcDriver::Graphics::ShaderResources;
    auto* base = block.At(EpochRetiredOffset);
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(base));
    const Shape shape{Format32Float, 128, 128, Type2D, 0, Swizzle64KbZX};
    FillSlice(base, SliceBytes, Bits(0.75f), 4u);
    DrawDepth(device, address, {128, 128}, VK_FORMAT_D32_SFLOAT, DrawnDepth, AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX), 0, std::nullopt, true, true, false);
    const auto program = CompileLoad(device, base, shape, 0, output);
    const AgcDriver::Graphics::CompiledShader shader{ShaderStage::Compute, &program, 0};
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const auto resource = AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(base, shape));
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    AgcDriver::GuestMemory::MarkProofThread();
    Require(ShaderResources::EpochProofs(), "retired depth surface epoch exit: epoch proofs are off");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    auto resources = std::make_shared<ShaderResources>(context, shader);
    Require(resources->Reusable() && resources->SampledTextures().size() == 1, "retired depth surface epoch exit: the plane sampling build is not reusable");
    const auto bound = resources->SampledTextures().front();
    Require(AgcDriver::Graphics::DepthSurfaceHolds(context, resource, bound.get()), "retired depth surface epoch exit: the sampling build does not sample the depth surface, so the case tests nothing");
    Require(resources->Revalidate(shader), "retired depth surface epoch exit: the sampling build did not prove current");
    const auto reusesBefore = AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum();
    Require(resources->Revalidate(shader) && AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum() != reusesBefore, "retired depth surface epoch exit: an unchanged sampling build did not take the epoch exit");
    const auto epochBefore = AgcDriver::GuestMemory::CollectEpoch();
    const auto proofBefore = AgcDriver::GuestMemory::ProofSerial();
    const auto pendingBefore = AgcDriver::Graphics::StorageTexture::PendingSerial();
    AgcDriver::Graphics::RetireDepthSurfaces(context.device, address, SliceBytes);
    const bool retired = !AgcDriver::Graphics::DepthSurfaceAt(address) && !AgcDriver::Graphics::DepthSurfaceHolds(context, resource, bound.get());
    const bool broke = AgcDriver::GuestMemory::CollectEpoch() != epochBefore || AgcDriver::GuestMemory::ProofSerial() != proofBefore || AgcDriver::Graphics::StorageTexture::PendingSerial() != pendingBefore;
    const auto exitBefore = AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum();
    const bool proved = resources->Revalidate(shader);
    const bool exited = AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum() != exitBefore;
    AgcDriver::GuestMemory::BreakProofs();
    const bool fullProved = resources->Revalidate(shader);
    std::printf("retired depth surface epoch exit: retiring the sampled surface %s it (epoch, proof and pending serials %s); the next proof %s the exit and %s, the full proof %s\n", retired ? "retired" : "did not retire", broke ? "moved" : "kept", exited ? "took" : "did not take", proved ? "proved current" : "refused", fullProved ? "proved current" : "refused");
    Require(retired, "retired depth surface epoch exit: the retire left the surface serving the sampled plane");
    Require(!broke, "retired depth surface epoch exit: the retire moved the epoch, proof or pending serial, so the case tests nothing");
    Require(!fullProved, "retired depth surface epoch exit: the full proof kept a build sampling a retired surface, so the case tests nothing");
    Require(!exited && !proved, "retired depth surface epoch exit: the exit reused a sampling build bound to a depth surface its own thread retired in the same collect epoch");
    resources.reset();
}

void EpochExitRetiringRangeCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    using AgcDriver::Graphics::ShaderResources;
    constexpr std::size_t otherBytes = 65536;
    auto* base = block.At(EpochSurfaceOffset);
    const Shape shape{Format32Float, 128, 128, Type2D, 0, Swizzle64KbZX};
    FillSlice(base, SliceBytes, Bits(0.75f), 4u);
    const auto program = CompileLoad(device, base, shape, 0, output);
    const AgcDriver::Graphics::CompiledShader shader{ShaderStage::Compute, &program, 0};
    ImportGuestBlockByUnrelatedLoad(device, block, output);
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    GuestBlock other(otherBytes, false);
    std::jthread mutation;
    std::atomic<bool> mutationFailed{false};
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    AgcDriver::GuestMemory::MarkProofThread();
    Require(ShaderResources::EpochProofs(), "retiring range epoch exit: epoch proofs are off");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto resources = std::make_shared<ShaderResources>(context, shader);
    Require(resources->Reusable(), "retiring range epoch exit: the sampling build is not reusable");
    Require(resources->Revalidate(shader), "retiring range epoch exit: the sampling build did not prove current");
    const auto exits = [&] {
        const auto before = AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum();
        Require(resources->Revalidate(shader), "retiring range epoch exit: an unchanged sampling build was refused");
        return AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum() != before;
    };
    Require(exits(), "retiring range epoch exit: an unchanged sampling build did not take the epoch exit");
    auto pin = GuestAllocations::GuestAllocationsPinReadable_nid_no_patch(reinterpret_cast<std::uintptr_t>(other.At(0)), otherBytes);
    Require(pin != nullptr, "retiring range epoch exit: cannot pin the range a mutation waits for");
    const auto generation = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
    mutation = std::jthread([&] {
        try {
            GuestAllocations::Mutation().RequireUnpinned(other.At(0), otherBytes);
        } catch (...) {
            mutationFailed.store(true);
        }
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!GuestAllocations::GuestAllocationsRetiring_nid_no_patch() && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    Require(GuestAllocations::GuestAllocationsRetiring_nid_no_patch(), "retiring range epoch exit: a mutation waiting for a pinned range did not mark it retiring");
    const bool exited = exits();
    const bool advanced = GuestAllocations::GuestAllocationsGeneration_nid_postfix() != generation;
    pin.reset();
    gpu.unlock();
    mutation.join();
    gpu.lock();
    Require(!mutationFailed.load(), "retiring range epoch exit: the mutation waiting for a pinned range failed");
    Require(!advanced, "retiring range epoch exit: the allocation generation moved while the range was retiring, so the case tests nothing");
    Require(!exited, "retiring range epoch exit: the exit was taken while a range was retiring");
    Require(resources->Revalidate(shader), "retiring range epoch exit: the sampling build was refused after an unrelated mutation ended");
    Require(exits(), "retiring range epoch exit: the exit was not taken again after a proof that followed the mutation");
}

void EpochExitAuditCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    using AgcDriver::Graphics::ShaderResources;
    auto* base = block.At(EpochSurfaceOffset);
    const Shape shape{Format32Float, 128, 128, Type2D, 0, Swizzle64KbZX};
    FillSlice(base, SliceBytes, Bits(0.75f), 4u);
    const auto program = CompileLoad(device, base, shape, 0, output);
    const AgcDriver::Graphics::CompiledShader shader{ShaderStage::Compute, &program, 0};
    ImportGuestBlockByUnrelatedLoad(device, block, output);
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    AgcDriver::GuestMemory::MarkProofThread();
    Require(ShaderResources::EpochProofs(), "audit epoch exit: epoch proofs are off");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    auto resources = std::make_shared<ShaderResources>(context, shader);
    Require(resources->Reusable(), "audit epoch exit: the sampling build is not reusable");
    Require(resources->Revalidate(shader), "audit epoch exit: the sampling build did not prove current");
    const auto reuses = [] { return AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum(); };
    ShaderResources::ProofReport report{};
    auto reusesBefore = reuses();
    Require(resources->Revalidate(shader, &report) && reuses() != reusesBefore && !report.audited, "audit epoch exit: an unchanged build did not take the exit before its audit was due");
    resources->AgeLastFullWalkForTest(std::chrono::hours(1));
    const auto proofBefore = AgcDriver::GuestMemory::ProofSerial();
    reusesBefore = reuses();
    const bool proved = resources->Revalidate(shader, &report);
    const bool exited = reuses() != reusesBefore;
    std::printf("audit epoch exit: a requested audit past its interval %s the exit; the proof %s and %s\n", exited ? "took" : "did not take", proved ? "held" : "was refused", report.audited ? "counted as the audit" : "did not count as the audit");
    Require(proofBefore == AgcDriver::GuestMemory::ProofSerial(), "audit epoch exit: the audit moved the proof serial, so the case tests nothing");
    Require(proved && !exited && report.path == ShaderResources::ProofPath::Full, "audit epoch exit: a requested audit past its interval was skipped by the epoch exit");
    reusesBefore = reuses();
    Require(resources->Revalidate(shader, &report) && reuses() != reusesBefore && !report.audited, "audit epoch exit: the audit did not refresh the interval, so the next use did not take the exit");
}

void EpochExitPerUseCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    using AgcDriver::Graphics::ShaderResources;
    auto* base = block.At(EpochPerUseOffset);
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(base));
    const Shape shape{Format32Float, 128, 128, Type2DArray, 2, Swizzle64KbZX};
    DrawDepth(device, address, {128, 128}, VK_FORMAT_D32_SFLOAT, DrawnDepth);
    FillSlice(base + SliceBytes, SliceBytes, Bits(0.5f), 4u);
    FillSlice(base + 2u * SliceBytes, SliceBytes, Bits(0.75f), 4u);
    const auto program = CompileLoad(device, base, shape, 0, output);
    const AgcDriver::Graphics::CompiledShader shader{ShaderStage::Compute, &program, 0};
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    AgcDriver::GuestMemory::MarkProofThread();
    Require(ShaderResources::EpochProofs(), "per-use epoch exit: epoch proofs are off");
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(address, 3u * SliceBytes));
    AgcDriver::GuestMemory::BumpCollectEpoch();
    auto resources = std::make_shared<ShaderResources>(context, shader);
    const auto& sampled = resources->SampledTextures();
    const bool perUse = std::any_of(sampled.begin(), sampled.end(), [](const auto& texture) { return texture != nullptr && texture->RefreshedPerUse(); });
    Require(resources->Reusable() && perUse, "per-use epoch exit: the array sampling build is not a reusable build over a texture remade per use, so the case tests nothing");
    Require(resources->Revalidate(shader), "per-use epoch exit: the sampling build did not prove current");
    const auto inputs = [] { return std::array<std::uint64_t, 6>{AgcDriver::GuestMemory::CollectEpoch(), AgcDriver::GuestMemory::ProofSerial(), AgcDriver::Graphics::StorageTexture::PendingSerial(), ShaderResources::TextureReleases(), AgcDriver::GuestMemory::UnwatchSerial(), AgcDriver::Graphics::DepthSurfacesSerial()}; };
    const auto before = inputs();
    const auto reusesBefore = AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum();
    const bool proved = resources->Revalidate(shader);
    const bool exited = AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum() != reusesBefore;
    const bool kept = inputs() == before;
    const bool stale = AgcDriver::Graphics::DepthPlanesStaleOver(address, 3u * SliceBytes);
    std::printf("per-use epoch exit: epoch proofs on, exit inputs %s, planes %s: an unchanged build over a texture remade per use %s the exit (resource proofs reused %llu) and %s\n", kept ? "kept" : "moved", stale ? "stale" : "stored", exited ? "took" : "did not take", static_cast<unsigned long long>(AgcDriver::Graphics::EpochProofCounts().resourceReuses.Sum() - reusesBefore), proved ? "proved current" : "refused");
    Require(kept && !stale, "per-use epoch exit: the second proof saw a moved exit input or a stale plane, so the case tests nothing");
    Require(proved, "per-use epoch exit: the unchanged sampling build did not prove current");
    Require(!exited, "per-use epoch exit: a build over a texture remade per use took the epoch exit, which does not remake it");
    resources.reset();
    Load(device, base, shape, 0, output);
    Expect(output, Bits(DrawnDepth), "per-use epoch exit: the drawn slice sampled after the proofs");
}

void FirstSliceCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    auto* one = block.At(OneSliceOffset);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(one), {128, 128}, VK_FORMAT_D32_SFLOAT, DrawnDepth);
    Load(device, one, {Format32Float, 128, 128, Type2DArray, 0, Swizzle64KbZX}, 0, output, true);
    Expect(output, Bits(DrawnDepth), "one-slice D32 2D array through a 2D shader image");
    auto* base = block.At(FirstSliceOffset);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(base), {128, 128}, VK_FORMAT_D32_SFLOAT, DrawnDepth);
    FillSlice(base + SliceBytes, SliceBytes, Bits(0.5f), 4u);
    FillSlice(base + 2u * SliceBytes, SliceBytes, Bits(0.75f), 4u);
    Load(device, base, {Format32Float, 128, 128, Type2DArray, 2, Swizzle64KbZX}, 0, output, true);
    Expect(output, Bits(DrawnDepth), "3-slice D32 2D array through a 2D shader image");
}

void PaddedCubeCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    auto* base = block.At(PaddedCubeOffset);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(base), {128, 128}, VK_FORMAT_D16_UNORM, DrawnD16Depth);
    for (std::uint32_t face = 1; face < 6u; ++face) FillSlice(base + face * SliceBytes, SliceBytes, 0x1000u + face, 2u);
    const Shape shape{Format16Uint, 128, 128, TypeCube, 0, Swizzle64KbZX};
    for (std::uint32_t face = 0; face < 6u; ++face) {
        Load(device, base, shape, face, output);
        Expect(output, face == 0 ? DrawnD16Bits : 0x1000u + face, "D16 cube with padded rows, face " + std::to_string(face));
    }
}

void SmallD16CubeCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    auto* base = block.At(SmallCubeOffset);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(base), {32, 32}, VK_FORMAT_D16_UNORM, DrawnD16Depth);
    for (std::uint32_t face = 1; face < 6u; ++face) FillSlice(base + face * SliceBytes, SliceBytes, 0x1230u + face, 2u);
    const Shape shape{Format16Uint, 32, 32, TypeCube, 0, Swizzle64KbZX};
    for (std::uint32_t face = 0; face < 6u; ++face) {
        Load(device, base, shape, face, output);
        Expect(output, face == 0 ? DrawnD16Bits : 0x1230u + face, "small D16 cube face " + std::to_string(face));
    }
}

void PaddedD16CubeCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    constexpr std::uint32_t side = 320;
    const auto mips = AgcDriver::Graphics::ComputeElementMipLayout(AgcDriver::Graphics::TextureTileMode::kZ64KBX, 2u, side, side, 1u);
    Require(mips.size() == 1 && mips.front().pitchBytes == 1024 && mips.front().linearSize == 327680 && mips.front().tiledSize == 393216, "the 320 D16 regression must have a padded row pitch and face stride");
    const auto stride = AgcDriver::Graphics::DepthSliceBytes({side, side}, 2u);
    Require(stride == 393216 && LargeCubeOffset + 6u * stride <= BlockBytes, "the 320 D16 cube must fit its actual tiled face stride");
    auto* base = block.At(LargeCubeOffset);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(base), {side, side}, VK_FORMAT_D16_UNORM, DrawnD16Depth);
    for (std::uint32_t face = 1; face < 6; ++face) FillSlice(base + face * stride, stride, 0x1000u + face * 0x1000u, 2u);
    const Shape shape{Format16Unorm, side, side, TypeCube, 5u, Swizzle64KbZX};
    const auto check = [&](std::uint32_t face, std::uint32_t row, bool rewritten) {
        Load(device, base, shape, face, output, false, row);
        const auto bits = face == 0 ? DrawnD16Bits : rewritten && face == 3 ? 0x7000u : 0x1000u + face * 0x1000u;
        const auto expected = static_cast<float>(bits) / 65535.0f;
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            float actual = 0;
            std::memcpy(&actual, &output[tid], sizeof actual);
            char message[160];
            std::snprintf(message, sizeof message, "320 D16 cube face %u row %u texel %u: got %.8f, expected %.8f", face, row, tid, actual, expected);
            Require(std::abs(actual - expected) <= 2.0f / 65535.0f, message);
        }
    };
    for (std::uint32_t face = 0; face < 6; ++face) {
        for (const auto row : {0u, 1u, 127u, 319u}) check(face, row, false);
    }
    FillSlice(base + 3u * stride, stride, 0x7000u, 2u);
    for (std::uint32_t face = 0; face < 6; ++face) check(face, 319u, true);
}

void BaseSliceCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    auto* base = block.At(ArrayOffset);
    Shape shape{Format32Float, 128, 128, Type2DArray, 2, Swizzle64KbZX};
    shape.baseArray = 1;
    Load(device, base, shape, 0, output);
    Expect(output, Bits(0.5f), "D32 2D array from base slice 1, slice 0");
    Load(device, base, shape, 1, output);
    Expect(output, Bits(0.75f), "D32 2D array from base slice 1, slice 1");
    Load(device, base, shape, 0, output, true);
    Expect(output, Bits(0.5f), "D32 2D array from base slice 1 through a 2D shader image");
}

void ReuseCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    auto* base = block.At(ArrayOffset);
    const Shape shape{Format32Float, 128, 128, Type2DArray, 2, Swizzle64KbZX};
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(base), {128, 128}, VK_FORMAT_D32_SFLOAT, 0.375f);
    Load(device, base, shape, 0, output);
    Expect(output, Bits(0.375f), "D32 2D array slice 0 before the repeated lookup");
    const bool reuse = std::getenv("APS5_NO_DEPTH_PLANE_REUSE") == nullptr;
    const auto words = TextureDescriptor(base, shape);
    const auto resource = AgcDriver::Graphics::DecodeTextureResource(words);
    const auto texture = AgcDriver::Graphics::DepthSurfaceTexture(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), words, resource, {});
    Require(texture->HasReuseLookup() == reuse && texture->RefreshedPerUse() != reuse, reuse ? "a depth plane copy's texture carries no lookup to repeat, or is still remade per use" : "APS5_NO_DEPTH_PLANE_REUSE left a depth plane copy's texture reusable");
    if (reuse) {
        AgcDriver::Graphics::Texture::TakeReuseLookupCounts();
        DrawDepth(device, reinterpret_cast<std::uintptr_t>(base), {128, 128}, VK_FORMAT_D32_SFLOAT, 0.625f);
        Require(texture->ReuseLookupHolds(), "the repeated lookup of a depth plane copy returned another texture after its slice was drawn again");
        const auto counts = AgcDriver::Graphics::Texture::TakeReuseLookupCounts();
        Require(counts.held == 1 && counts.changed == 0, "one repeated lookup counted " + std::to_string(counts.held) + " held and " + std::to_string(counts.changed) + " changed, expected 1 and 0");
    } else {
        DrawDepth(device, reinterpret_cast<std::uintptr_t>(base), {128, 128}, VK_FORMAT_D32_SFLOAT, 0.625f);
    }
    Load(device, base, shape, 0, output);
    Expect(output, Bits(0.625f), "D32 2D array slice 0 drawn again after the first lookup");
}

void FrameCopiesCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    constexpr VkExtent2D extent{128, 256};
    constexpr VkDeviceSize budget = 1u << 20u;
    const auto stride = AgcDriver::Graphics::DepthSliceBytes(extent, 4u);
    Require(FrameCopiesOffset + 9u * stride <= BlockBytes, "the three 3-slice 128x256 D32 arrays must fit the guest block");
    const std::array<std::uint8_t*, 3> bases{block.At(FrameCopiesOffset), block.At(FrameCopiesOffset + 3u * stride), block.At(FrameCopiesOffset + 6u * stride)};
    const std::array<float, 3> expected{0.375f, 0.625f, 0.875f};
    for (std::size_t copy = 0; copy < bases.size(); ++copy) {
        DrawDepth(device, reinterpret_cast<std::uintptr_t>(bases[copy]), extent, VK_FORMAT_D32_SFLOAT, DrawnDepth);
        for (std::uint32_t slice = 1; slice < 3u; ++slice) FillSlice(bases[copy] + slice * stride, stride, Bits(expected[copy]), 4u);
    }
    const Shape shape{Format32Float, extent.width, extent.height, Type2DArray, 2, Swizzle64KbZX};
    const auto sample = [&](std::size_t copy) {
        Load(device, bases[copy], shape, 2, output, false, 0, true);
        Expect(output, Bits(expected[copy]), "D32 2D array " + std::to_string(copy) + " slice 2");
    };
    AgcDriver::Graphics::Recorder::CountPresent();
    AgcDriver::Graphics::Recorder::CountPresent();
    sample(0);
    std::weak_ptr<AgcDriver::Graphics::Texture> evictedCopy;
    {
        const auto words = TextureDescriptor(bases[0], shape);
        const auto texture = AgcDriver::Graphics::CachedSampledTexture(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), words);
        Require(texture != nullptr && !texture->Released() && texture.use_count() >= 3, "the sampled depth plane copy is not held by both the copy cache and the resource cache");
        evictedCopy = texture;
    }
    sample(1);
    sample(0);
    sample(1);
    const auto kept = AgcDriver::Graphics::DepthPlaneCopyCount();
    Require(kept == 2, std::to_string(kept) + " depth plane copies were kept after two copies over the 1 MiB budget were sampled in one present, expected both");
    const auto pair = AgcDriver::Graphics::DepthPlaneCopyBytes();
    Require(pair > budget && pair <= 2u * budget, "the two copies sampled in one present hold " + std::to_string(pair) + " bytes, the case needs more than the 1 MiB budget and no more than twice it");
    {
        const auto locked = evictedCopy.lock();
        Require(locked != nullptr && !locked->Released(), "a depth plane copy still within twice the budget was marked released");
    }
    sample(2);
    const auto capped = AgcDriver::Graphics::DepthPlaneCopyBytes();
    Require(capped <= 2u * budget, "the depth plane copies sampled in one present hold " + std::to_string(capped) + " bytes in " + std::to_string(AgcDriver::Graphics::DepthPlaneCopyCount()) + " copies, more than twice the 1 MiB budget");
    Require(AgcDriver::Graphics::DepthPlaneCopyCount() == 2, std::to_string(AgcDriver::Graphics::DepthPlaneCopyCount()) + " depth plane copies were kept after a third copy took the ones sampled in one present past twice the budget, expected the two most recently used");
    Require(evictedCopy.expired(), "an evicted depth plane copy stayed alive in the resource cache instead of releasing its image");
    std::weak_ptr<AgcDriver::Graphics::Texture> hitEvictedCopy;
    {
        const auto words = TextureDescriptor(bases[2], shape);
        const auto texture = AgcDriver::Graphics::CachedSampledTexture(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), words);
        Require(texture != nullptr && !texture->Released() && texture.use_count() >= 3, "the third depth plane copy is not held by both the copy cache and the resource cache");
        hitEvictedCopy = texture;
    }
    AgcDriver::Graphics::Recorder::CountPresent();
    AgcDriver::Graphics::Recorder::CountPresent();
    const auto cachedBeforeHit = AgcDriver::Graphics::SharedResourceCache().Size();
    AgcDriver::Graphics::Texture::TakeReuseLookupCounts();
    sample(1);
    const auto hitCounts = AgcDriver::Graphics::Texture::TakeReuseLookupCounts();
    Require(hitCounts.held == 1 && hitCounts.changed == 0, "the cache-hit depth plane eviction check did not reuse the cached resource set (" + std::to_string(hitCounts.held) + " held, " + std::to_string(hitCounts.changed) + " changed)");
    const auto left = AgcDriver::Graphics::DepthPlaneCopyCount();
    Require(left == 1, std::to_string(left) + " depth plane copies were kept two presents after the other copy was last sampled, expected only the newest");
    Require(hitEvictedCopy.expired(), "a depth plane copy evicted during a resource cache hit stayed alive in the resource cache");
    Require(AgcDriver::Graphics::SharedResourceCache().Size() < cachedBeforeHit, "the resource cache did not drop the entry holding the depth plane copy evicted on a cache hit");
}

bool CopyCanBeSparse(AgcDriver::VulkanDevice& device) {
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    return AgcDriver::Graphics::DepthPlaneCopyCanBeSparse(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), {128, 128}, VK_FORMAT_D32_SFLOAT, TailLastArray + 1u);
}

void UnbackedTailCase(AgcDriver::VulkanDevice& device, GuestBlock& tail, std::span<std::uint32_t> output) {
    auto* base = tail.At(0);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(base), {128, 128}, VK_FORMAT_D32_SFLOAT, DrawnDepth);
    FillSlice(base + SliceBytes, SliceBytes, Bits(0.5f), 4u);
    const Shape shape{Format32Float, 128, 128, Type2DArray, TailLastArray, Swizzle64KbZX};
    const std::array<std::pair<std::uint32_t, float>, 4> expected{{{0u, DrawnDepth}, {1u, 0.5f}, {2u, 0.0f}, {TailLastArray, 0.0f}}};
    for (const auto& [slice, value] : expected) {
        Load(device, base, shape, slice, output);
        Expect(output, Bits(value), "D32 2D array of 256 slices whose last 254 lie past the committed guest memory, slice " + std::to_string(slice));
    }
    const auto held = AgcDriver::Graphics::DepthPlaneCopyBytes();
    const bool sparse = CopyCanBeSparse(device);
    std::printf("depth plane copy of uncommitted slices: %s, %zu bytes\n", sparse ? "sparse" : "every slice bound", static_cast<std::size_t>(held));
    Require(AgcDriver::Graphics::DepthPlaneCopyCount() == 1u && (sparse ? held < 16u * SliceBytes : held >= (TailLastArray + 1u) * SliceBytes), "a D32 2D array of 256 slices with 2 in committed guest memory holds " + std::to_string(held) + " bytes in " + std::to_string(AgcDriver::Graphics::DepthPlaneCopyCount()) + " depth plane copies, expected " + (sparse ? "memory for its 2 committed slices only" : "every slice"));
}

void CommittedAfterGapCase(AgcDriver::VulkanDevice& device, GuestBlock& gapped, std::span<std::uint32_t> output) {
    auto* base = gapped.At(0);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(base), {128, 128}, VK_FORMAT_D32_SFLOAT, DrawnDepth);
    FillSlice(base + SliceBytes, SliceBytes, Bits(0.5f), 4u);
    FillSlice(base + GapCommittedSlice * SliceBytes, SliceBytes, Bits(0.625f), 4u);
    const auto before = AgcDriver::Graphics::DepthPlaneCopyBytes();
    const Shape shape{Format32Float, 128, 128, Type2DArray, TailLastArray, Swizzle64KbZX};
    const std::array<std::pair<std::uint32_t, float>, 6> expected{{{0u, DrawnDepth}, {1u, 0.5f}, {2u, 0.0f}, {GapCommittedSlice - 1u, 0.0f}, {GapCommittedSlice, 0.625f}, {TailLastArray, 0.0f}}};
    for (const auto& [slice, value] : expected) {
        Load(device, base, shape, slice, output);
        Expect(output, Bits(value), "D32 2D array of 256 slices with slice " + std::to_string(GapCommittedSlice) + " committed after uncommitted slices, slice " + std::to_string(slice));
    }
    const auto after = AgcDriver::Graphics::DepthPlaneCopyBytes();
    const bool sparse = CopyCanBeSparse(device);
    std::printf("depth plane copy with committed slices after a gap: %s, %zu bytes held after it\n", sparse ? "sparse" : "every slice bound", static_cast<std::size_t>(after));
    Require(sparse ? after < before + 16u * SliceBytes : after >= (TailLastArray + 1u) * SliceBytes, "a D32 2D array of 256 slices committed up to slice " + std::to_string(GapCommittedSlice) + " grew the depth plane copies from " + std::to_string(before) + " to " + std::to_string(after) + " bytes, expected " + (sparse ? "memory for its first " + std::to_string(GapCommittedSlice + 1u) + " slices only" : "every slice"));
}

void ExpectRefusal(AgcDriver::VulkanDevice& device, GuestBlock& block, std::size_t offset, const Shape& shape, std::uint32_t baseArray, const std::string& expected, const std::string& what) {
    const auto words = TextureDescriptor(block.At(offset), shape);
    auto resource = AgcDriver::Graphics::DecodeTextureResource(words);
    resource.baseArray = baseArray;
    try {
        static_cast<void>(AgcDriver::Graphics::DepthSurfaceTexture(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), words, resource, {}));
    } catch (const std::runtime_error& error) {
        Require(std::string(error.what()).find(expected) != std::string::npos, what + " was refused with an unexpected message: " + error.what());
        return;
    }
    Require(false, what + " was not refused");
}

void StencilArrayCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    constexpr VkExtent2D extent{160, 90};
    const auto depthStride = AgcDriver::Graphics::DepthSliceBytes(extent, 4u);
    const auto stencilStride = AgcDriver::Graphics::DepthSliceBytes(extent, 1u);
    auto* depthBase = block.At(StencilArrayDepthOffset);
    auto* stencilBase = block.At(StencilArrayOffset);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(depthBase), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, DrawnDepth, 0, reinterpret_cast<std::uintptr_t>(stencilBase), 0x5au);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(depthBase + depthStride), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, DrawnDepth, 0, reinterpret_cast<std::uintptr_t>(stencilBase + stencilStride), 0xa5u);
    FillSlice(stencilBase + 2u * stencilStride, stencilStride, 0x3cu, 1u);
    const Shape shape{Format8Uint, extent.width, extent.height, Type2DArray, 2, Swizzle64KbZX};
    const std::array<std::uint32_t, 3> expected{0x5au, 0xa5u, 0x3cu};
    for (std::uint32_t slice = 0; slice < 3u; ++slice) {
        Load(device, stencilBase, shape, slice, output);
        Expect(output, expected[slice], "stencil R8_UINT 2D array slice " + std::to_string(slice));
    }
    Shape shifted = shape;
    shifted.baseArray = 1;
    Load(device, stencilBase, shifted, 0, output);
    Expect(output, 0xa5u, "stencil R8_UINT 2D array from base slice 1, slice 0");
    Load(device, stencilBase, shifted, 1, output);
    Expect(output, 0x3cu, "stencil R8_UINT 2D array from base slice 1, slice 1");
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(depthBase), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, DrawnDepth, 0, reinterpret_cast<std::uintptr_t>(stencilBase), 0x7eu);
    Load(device, stencilBase, shape, 0, output);
    Expect(output, 0x7eu, "stencil R8_UINT 2D array slice 0 after redraw");
    Load(device, stencilBase, shape, 1, output);
    Expect(output, 0xa5u, "stencil R8_UINT 2D array slice 1 after slice 0 redraw");
    Load(device, stencilBase, shape, 2, output);
    Expect(output, 0x3cu, "stencil R8_UINT 2D array slice 2 after slice 0 redraw");
    Load(device, stencilBase, shape, 0, output, true);
    Expect(output, 0x7eu, "3-slice stencil R8_UINT 2D array through a 2D shader image");
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(depthBase + 2u * depthStride), {64, 64}, VK_FORMAT_D32_SFLOAT_S8_UINT, DrawnDepth, 0, reinterpret_cast<std::uintptr_t>(stencilBase + stencilStride), 0x11u);
    FillSlice(stencilBase + stencilStride, stencilStride, 0x44u, 1u);
    Load(device, stencilBase, shape, 1, output);
    Expect(output, 0x44u, "stencil R8_UINT 2D array slice 1 after displacement by another extent");
}

void StencilCubeCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    constexpr VkExtent2D extent{128, 128};
    const auto stencilStride = AgcDriver::Graphics::DepthSliceBytes(extent, 1u);
    auto* depthBase = block.At(StencilCubeDepthOffset);
    auto* stencilBase = block.At(StencilCubeOffset);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(depthBase), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, DrawnDepth, 0, reinterpret_cast<std::uintptr_t>(stencilBase), 0x6bu);
    for (std::uint32_t face = 1; face < 6u; ++face) FillSlice(stencilBase + face * stencilStride, stencilStride, 0x10u + face, 1u);
    const Shape shape{Format8Uint, extent.width, extent.height, TypeCube, 0, Swizzle64KbZX};
    for (std::uint32_t face = 0; face < 6u; ++face) {
        Load(device, stencilBase, shape, face, output);
        Expect(output, face == 0 ? 0x6bu : 0x10u + face, "stencil R8_UINT cube face " + std::to_string(face));
    }
}

void StencilUnormArrayCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    constexpr VkExtent2D extent{128, 128};
    const auto stencilStride = AgcDriver::Graphics::DepthSliceBytes(extent, 1u);
    auto* depthBase = block.At(StencilUnormDepthOffset);
    auto* stencilBase = block.At(StencilUnormOffset);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(depthBase), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, DrawnDepth, 0, reinterpret_cast<std::uintptr_t>(stencilBase), 0x80u);
    FillSlice(stencilBase + stencilStride, stencilStride, 0xffu, 1u);
    const Shape shape{Format8Unorm, extent.width, extent.height, Type2DArray, 1, Swizzle64KbZX};
    const std::array<float, 2> expected{128.0f / 255.0f, 1.0f};
    for (std::uint32_t slice = 0; slice < 2u; ++slice) {
        Load(device, stencilBase, shape, slice, output);
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            float actual = 0;
            std::memcpy(&actual, &output[tid], sizeof actual);
            char message[160];
            std::snprintf(message, sizeof message, "stencil R8_UNORM 2D array slice %u texel %u: got %.8f, expected %.8f", slice, tid, actual, expected[slice]);
            Require(std::abs(actual - expected[slice]) <= 1.0f / 255.0f, message);
        }
    }
}

void RefusalCase(AgcDriver::VulkanDevice& device, GuestBlock& block) {
    ExpectRefusal(device, block, ArrayOffset, {Format32Float, 128, 128, Type2DArray, 2, Swizzle64KbZX}, 3, "base slice 3 is not implemented", "a depth plane array whose base slice is past its last slice");
    ExpectRefusal(device, block, CubeOffset, {Format32Float, 128, 128, TypeCube, 5, Swizzle64KbZX}, 1, "base slice 1 is not implemented", "a depth plane cube from base slice 1");
    ExpectRefusal(device, block, ArrayOffset, {Format32Float, 128, 128, Type2D, 0, Swizzle64KbZX}, 1, "slice 1 is not implemented", "a 2D depth plane view with a base slice");
    ExpectRefusal(device, block, StencilArrayOffset, {Format8Sint, 160, 90, Type2DArray, 2, Swizzle64KbZX}, 0, "sampling the stencil planes", "an R8_SINT 2D array view of a stencil plane");
    ExpectRefusal(device, block, StencilArrayOffset, {Format8Uint, 160, 90, Type2DArray, 2, Swizzle64KbZX}, 3, "base slice 3 is not implemented", "a stencil plane array whose base slice is past its last slice");
}
}

void ParallelAtlasCase(AgcDriver::VulkanDevice& device, GuestBlock& block, std::span<std::uint32_t> output) {
    const char* parallelAtlasSwitch = std::getenv("APS5_PARALLEL_ATLAS");
    const bool parallel = parallelAtlasSwitch != nullptr && parallelAtlasSwitch[0] != '\0' && parallelAtlasSwitch[0] != '0' && std::getenv("APS5_PROFILE_GPU_DRAWS") == nullptr && std::getenv("APS5_GPU_CHECKPOINTS") == nullptr && AgcDriver::VulkanDeviceTestAccess::ContextOf(device).graphicsPipelineLibrary;
    const auto recorded = AgcDriver::Graphics::RecordingPool::RecordedBuffers();
    const Shape shape{Format32Float, 128, 128, Type2D, 0, Swizzle64KbZX};
    auto* atlas = block.At(ParallelAtlasOffset);
    for (int draw = 0; draw < 3; ++draw) DrawDepth(device, reinterpret_cast<std::uintptr_t>(atlas), {128, 128}, VK_FORMAT_D32_SFLOAT, DrawnDepth, 0, 0, std::nullopt, true, false);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(atlas), {128, 128}, VK_FORMAT_D32_SFLOAT, DrawnDepth, 0, 0, std::nullopt, true, true);
    Load(device, atlas, shape, 0, output);
    Expect(output, Bits(DrawnDepth), "parallel atlas depth");
    auto* stenciled = block.At(ParallelStencilOffset);
    const auto stencil = reinterpret_cast<std::uintptr_t>(block.At(ParallelStencilPlaneOffset));
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(stenciled), {128, 128}, VK_FORMAT_D32_SFLOAT_S8_UINT, DrawnDepth, 0, stencil, std::nullopt, true, false);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(stenciled), {128, 128}, VK_FORMAT_D32_SFLOAT_S8_UINT, DrawnDepth, 0, stencil, std::nullopt, true, true);
    Load(device, stenciled, shape, 0, output);
    Expect(output, Bits(DrawnDepth), "parallel atlas D32S8 depth");
    auto* d16 = block.At(ParallelD16Offset);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(d16), {256, 128}, VK_FORMAT_D16_UNORM, DrawnD16Depth, 0, 0, std::nullopt, true, false);
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(d16), {256, 128}, VK_FORMAT_D16_UNORM, DrawnD16Depth, 0, 0, std::nullopt, true, true);
    Load(device, d16, {Format16Uint, 256, 128, Type2D, 0, Swizzle64KbS}, 0, output);
    Expect(output, DrawnD16Bits, "parallel atlas D16 depth");
    const auto pooled = AgcDriver::Graphics::RecordingPool::RecordedBuffers() - recorded;
    std::cout << "parallel atlas: " << pooled << " of 8 depth-only draws recorded on the recording pool\n";
    Require(pooled == (parallel ? 8u : 0u), std::to_string(pooled) + " of the case's 8 depth-only draws were recorded on the recording pool, expected " + (parallel ? "all" : "none"));
}

alignas(256) constexpr std::array<std::uint32_t, 12> SampleSliceCode{
    0x7e000280u, 0x7e020280u, 0x7e04020cu,
    0xf0001128u, 0x00010300u,
    0xbf8c3f70u,
    0xf800180fu, 0x03030303u,
    0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};

std::uint8_t ThinSliceRed(const AgcDriver::Graphics::ColorTarget& target) {
    std::vector<std::byte> pixels(target.bytes);
    AgcDriver::Graphics::ReadColorTarget(target, pixels);
    const auto red = std::to_integer<std::uint8_t>(pixels[0]);
    for (std::size_t pixel = 0; pixel < std::size_t{target.extent.width} * target.extent.height; ++pixel) {
        Require(std::to_integer<std::uint8_t>(pixels[pixel * 4u]) == red, "thin recipe depth slice: the sampling draw left pixel " + std::to_string(pixel) + " different from pixel 0");
    }
    return red;
}

int ThinRecipeSliceCase(AgcDriver::VulkanDevice& device, GuestBlock& block) {
    AgcDriver::GuestMemory::MarkProofThread();
    AgcDriver::GuestMemory::BumpCollectEpoch();
    auto* base = block.At(ThinSliceOffset);
    const Shape shape{Format32Float, 128, 128, Type2DArray, 2, Swizzle64KbZX};
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(base), {128, 128}, VK_FORMAT_D32_SFLOAT, 0.375f);
    const auto target = device.Target();
    const std::array<std::array<float, 4>, 3> corners{{{-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}}};
    const std::span<std::array<float, 4>> vertices(reinterpret_cast<std::array<float, 4>*>(block.At(ThinVertexOffset)), corners.size());
    std::copy(corners.begin(), corners.end(), vertices.begin());
    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto vertexBuffer = BufferDescriptor(vertices.data(), 16u, static_cast<std::uint32_t>(vertices.size()));
    std::copy(vertexBuffer.begin(), vertexBuffer.end(), vertexUserData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertexRequest{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {32, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertexRequest.useCache = false;
    const auto vertex = ShaderRecompiler::Recompile(vertexRequest);
    const auto vertexPush = static_cast<std::uint32_t>(vertex.pushConstants.size());
    ShaderRecompiler::ShaderPixelStageInfo pixelInfo{};
    pixelInfo.wave32 = true;
    pixelInfo.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    pixelInfo.posX = true;
    pixelInfo.posY = true;
    pixelInfo.targetOutputMode[0] = 9u;
    pixelInfo.targetExportMapping.fill(0xe4u);
    std::vector<std::uint32_t> pixelUserData(16, 0u);
    const auto texture = TextureDescriptor(base, shape);
    std::copy(texture.begin(), texture.end(), pixelUserData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(SampleSliceCode.data()), std::as_bytes(std::span(SampleSliceCode))}}};
    ShaderRecompiler::RecompileRequest fragmentRequest{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(SampleSliceCode.data()), SampleSliceCode, 0, {}},
        {32, 0, pixelUserData, std::nullopt, pixelInfo, std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    fragmentRequest.useCache = false;
    const auto pixel = ShaderRecompiler::Recompile(fragmentRequest);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertex, 0},
        {ShaderStage::Fragment, &pixel, PixelPushOffset(vertexPush, target)}
    }};
    constexpr VkExtent2D extent{64, 64};
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 32u, 32u, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(block.At(ThinColorOffset)), extent, VK_FORMAT_R8G8B8A8_UNORM, AgcDriver::Graphics::ColorTargetLayout(extent.width, extent.height, AgcDriver::Graphics::ColorTileMode::Linear).Bytes(), 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = extent;
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(extent.height), static_cast<float>(extent.width), -static_cast<float>(extent.height), 0, 1};
    state.scissor = {{0, 0}, extent};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(vertices.size()), 0, 1, 0, false};
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    std::shared_ptr<const AgcDriver::DrawRecipe> recipe;
    const auto served = [&](const void* address, std::size_t bytes) { return AgcDriver::Graphics::HostImportSerial(context, reinterpret_cast<std::uintptr_t>(address), bytes, false) != 0; };
    const auto imported = [&] { return served(block.At(ThinColorOffset), state.color.bytes) && served(vertices.data(), vertices.size_bytes()); };
    const auto skipsBefore = AgcDriver::Graphics::DrawRecipeSkips();
    const auto drawSampling = [&](const char* what) {
        {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            AgcDriver::Graphics::Draw(context, state, draw, shaders, {}, &recipe);
        }
        device.WaitIdle();
        Require(ThinSliceRed(state.color) == 96u, what);
    };
    drawSampling("thin recipe depth slice: the first draw did not sample depth 0.375 from slice 0");
    if (recipe == nullptr && imported()) drawSampling("thin recipe depth slice: the repeated draw did not sample depth 0.375 from slice 0");
    if (recipe == nullptr) {
        const auto skipsAfter = AgcDriver::Graphics::DrawRecipeSkips();
        std::string reasons;
        for (std::size_t i = 0; i < skipsAfter.size(); ++i) {
            if (skipsAfter[i] != skipsBefore[i]) reasons += std::string(" ") + AgcDriver::Graphics::DrawRecipeSkipName(static_cast<AgcDriver::Graphics::DrawRecipeSkip>(i));
        }
        std::printf("thin recipe depth slice: no recipe (skip:%s), host-pointer import %s, color target and vertex ranges %s\n", reasons.empty() ? " not counted" : reasons.c_str(), context.hostPointerImport ? "on" : "off", imported() ? "imported" : "not imported");
        if (!imported()) return VulkanTestSkipped;
    }
    Require(recipe != nullptr, "thin recipe depth slice: the draw sampling a depth plane copy made no recipe although its color target and vertices are host-imported");
    const AgcDriver::Graphics::ThinDrawWords words{{}, {}, {}, {}};
    const auto thinDraw = [&](const char* what) {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::SetThinDrawWords(&words);
        const auto outcome = AgcDriver::Graphics::DrawWithRecipe(context, state, draw, shaders, {}, *recipe);
        AgcDriver::Graphics::SetThinDrawWords(nullptr);
        Require(outcome.recorded, std::string("thin recipe depth slice: the ") + what + " was not recorded from the recipe");
    };
    thinDraw("first thin draw");
    thinDraw("thin draw that stores the memo");
    DrawDepth(device, reinterpret_cast<std::uintptr_t>(base), {128, 128}, VK_FORMAT_D32_SFLOAT, 0.625f, 0, 0, std::nullopt, true, false);
    thinDraw("thin draw after a depth-only draw of slice 0");
    device.WaitIdle();
    Require(ThinSliceRed(state.color) == 159u, "thin recipe depth slice: a thin draw after a depth-only draw of slice 0 sampled the old slice instead of depth 0.625");
    return 0;
}

constexpr std::size_t TrackedUnits = 4;
constexpr VkExtent2D TrackedExtent{128, 128 * TrackedUnits};
constexpr std::size_t TrackedPlaneBytes = TrackedUnits * SliceBytes;
using TrackedDepths = std::array<float, TrackedUnits>;
using PlaneReads = std::vector<std::pair<std::uint64_t, std::size_t>>;

struct LateStore {
    std::size_t readUnit;
    std::size_t unit;
    float depth;
};

struct PlaneObserver {
    std::uint8_t* plane = nullptr;
    PlaneReads reads;
    std::optional<LateStore> late;
};

PlaneObserver* planeObserver = nullptr;

void StoreTrackedUnit(std::uint8_t* plane, std::size_t unit, float depth) {
    FillSlice(plane + unit * SliceBytes, SliceBytes, Bits(depth), 4u);
    AgcDriver::GuestMemory::BumpCollectEpoch();
}

void ObservePlaneRead(std::uint64_t address, std::size_t bytes) {
    const auto plane = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(planeObserver->plane));
    if (address < plane || address >= plane + TrackedPlaneBytes) return;
    planeObserver->reads.emplace_back(address - plane, bytes);
    if (!planeObserver->late.has_value()) return;
    const auto late = *planeObserver->late;
    const auto awaited = plane + late.readUnit * SliceBytes;
    if (awaited < address || awaited >= address + bytes) return;
    planeObserver->late.reset();
    StoreTrackedUnit(planeObserver->plane, late.unit, late.depth);
}

class TrackedPlane {
public:
    TrackedPlane(AgcDriver::VulkanDevice& device, std::uint8_t* plane, std::span<std::uint32_t> output, std::string name, bool imported) : device(device), plane(plane), output(output), name(std::move(name)) {
        planeObserver = &observer;
        observer.plane = plane;
        AgcDriver::GuestMemory::SetReadGuards(nullptr, &ObservePlaneRead);
        for (std::size_t unit = 0; unit < TrackedUnits; ++unit) loads.push_back(CompileLoad(device, plane, shape, 0, output, false, static_cast<std::uint32_t>(unit * 128u)));
        DrawDepth(device, Address(), TrackedExtent, VK_FORMAT_D32_SFLOAT, DrawnDepth, AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX), 0, std::nullopt, true);
        Require(observer.reads == PlaneReads{{0u, TrackedPlaneBytes}}, this->name + ": the first bind did not take one snapshot of the whole plane");
        static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(Address(), TrackedPlaneBytes));
        device.WaitIdle();
        Require(!imported || AgcDriver::Graphics::HostImportCovers(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), Address(), TrackedPlaneBytes), this->name + ": the drawn plane was not stored through a host import");
        expected.fill(DrawnDepth);
        ExpectMemory(plane, TrackedPlaneBytes, DrawnDepth, this->name + ": the drawn plane");
        ExpectReads({}, "a bind after the drawn plane was stored");
    }

    ~TrackedPlane() {
        AgcDriver::GuestMemory::SetReadGuards(nullptr, nullptr);
        planeObserver = nullptr;
    }

    TrackedPlane(const TrackedPlane&) = delete;
    TrackedPlane& operator=(const TrackedPlane&) = delete;

    std::uint64_t Address() const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(plane)); }

    void Store(std::size_t unit, float depth) {
        StoreTrackedUnit(plane, unit, depth);
        expected[unit] = depth;
    }

    void StoreAtRead(const LateStore& late) {
        observer.late = late;
        expected[late.unit] = late.depth;
    }

    void Bind() {
        AgcDriver::GuestMemory::BumpCollectEpoch();
        AgcDriver::GuestMemory::SetReadGuards(nullptr, &ObservePlaneRead);
        AgcDriver::Graphics::SharedResourceCache().Clear();
        observer.reads.clear();
        DispatchLoad(device, loads.front(), shape, output);
        Require(!observer.late.has_value(), name + ": the late store did not land during the bind");
    }

    void ExpectReads(const std::vector<std::size_t>& units, const std::string& what) {
        Bind();
        PlaneReads reads;
        if (std::getenv("APS5_NO_DEPTH_UNIT_READ") != nullptr) {
            if (!units.empty()) reads.emplace_back(0u, TrackedPlaneBytes);
        } else {
            for (const auto unit : units) reads.emplace_back(unit * SliceBytes, SliceBytes);
        }
        Require(observer.reads == reads, name + ": " + what + " made " + std::to_string(observer.reads.size()) + " reads of the plane, or read other units than the " + std::to_string(units.size()) + " written ones");
    }

    void ExpectSampled(const TrackedDepths& depths, const std::string& what) {
        for (std::size_t unit = 0; unit < TrackedUnits; ++unit) {
            DispatchLoad(device, loads[unit], shape, output);
            Expect(output, Bits(depths[unit]), name + ": " + what + ", unit " + std::to_string(unit));
        }
    }

    void ExpectMemorySampled(const std::string& what) {
        for (std::size_t unit = 0; unit < TrackedUnits; ++unit) ExpectMemory(plane + unit * SliceBytes, SliceBytes, expected[unit], name + ": " + what + ", unit " + std::to_string(unit));
        ExpectSampled(expected, what);
    }

    void ExpectSnapshotIsMemory(const TrackedDepths& depths) {
        AgcDriver::GuestMemory::Unwatch(Address(), TrackedPlaneBytes);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        Require(AgcDriver::GuestMemory::CollectWrites(Address(), TrackedPlaneBytes) == 0u, name + ": the unwatched plane is still answered by the write tracker");
        const auto refreshes = AgcDriver::Graphics::StorageTexture::OwnRefreshWork();
        Bind();
        Require(observer.reads.size() == TrackedUnits, name + ": the unwatched plane was not compared with its snapshot");
        Require(AgcDriver::Graphics::StorageTexture::OwnRefreshWork() == refreshes, name + ": the snapshot differed from guest memory nothing wrote since the last bind");
        ExpectSampled(depths, "the plane after its snapshot was compared");
    }

    void ExpectSnapshotIsMemory() { ExpectSnapshotIsMemory(expected); }

private:
    static constexpr Shape shape{Format32Float, TrackedExtent.width, TrackedExtent.height, Type2D, 0, Swizzle64KbZX};
    AgcDriver::VulkanDevice& device;
    std::uint8_t* plane;
    std::span<std::uint32_t> output;
    std::string name;
    PlaneObserver observer;
    std::vector<ShaderRecompiler::RecompileResult> loads;
    TrackedDepths expected{};
};

bool TrackedUnitsCase(AgcDriver::VulkanDevice& device, GuestBlock& planes, std::span<std::uint32_t> output, bool imported) {
    Require(AgcDriver::Graphics::DepthSliceBytes(TrackedExtent, 4u) == TrackedPlaneBytes, "the tracked depth plane is not four 64 KiB units");
    const auto base = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(planes.At(0)));
    if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(base, 5u * TrackedPlaneBytes)) return false;
    if (imported && !HostImportStoresKeepWriteWatch(AgcDriver::VulkanDeviceTestAccess::ContextOf(device))) return false;
    {
        TrackedPlane plane(device, planes.At(0), output, "written units", imported);
        plane.Store(2, 0.5f);
        plane.ExpectReads({2}, "one written unit");
        plane.ExpectMemorySampled("one written unit");
        plane.Store(1, 0.625f);
        plane.Store(3, 0.75f);
        plane.ExpectReads({1, 3}, "two written units");
        plane.ExpectMemorySampled("two written units");
        plane.ExpectReads({}, "no written unit");
        plane.ExpectMemorySampled("no written unit");
        plane.ExpectSnapshotIsMemory();
    }
    const std::array<std::pair<LateStore, const char*>, 3> lateStores{{
        {{1, 1, 0.875f}, "a store before the read of its written unit"},
        {{3, 1, 0.875f}, "a store behind the read of its written unit"},
        {{1, 0, 0.875f}, "a store into a unit not written before"},
    }};
    for (std::size_t index = 0; index < lateStores.size(); ++index) {
        const auto& [late, what] = lateStores[index];
        TrackedPlane plane(device, planes.At((index + 1u) * TrackedPlaneBytes), output, what, imported);
        plane.Store(1, 0.625f);
        plane.Store(3, 0.75f);
        plane.StoreAtRead(late);
        plane.ExpectReads({1, 3}, "the bind the store lands in");
        plane.Bind();
        plane.ExpectMemorySampled("the bind after the store");
        plane.ExpectSnapshotIsMemory();
    }
    {
        TrackedPlane plane(device, planes.At(4u * TrackedPlaneBytes), output, "written unit under a pending clear", imported);
        plane.Store(2, 0.5f);
        AgcDriver::Graphics::NoteDepthMetadataFill(plane.Address(), TrackedPlaneBytes, Bits(0.75f));
        TrackedDepths cleared{};
        cleared.fill(0.75f);
        plane.ExpectReads({2}, "one written unit under a pending clear");
        plane.ExpectSampled(cleared, "the cleared plane");
        plane.ExpectSnapshotIsMemory(cleared);
    }
    std::puts("tracked depth plane units tests passed");
    return true;
}

int main(int argc, char** argv) {
#ifdef _WIN32
    if (std::getenv("APS5_TEMPLATE_AUDIT_MS") == nullptr) _putenv_s("APS5_TEMPLATE_AUDIT_MS", "0");
#else
    setenv("APS5_TEMPLATE_AUDIT_MS", "0", 0);
#endif
    try {
        const std::vector<std::string> arguments(argv + 1, argv + argc);
        const bool evicting = std::find(arguments.begin(), arguments.end(), "--evicting") != arguments.end();
        const bool requireWriteWatch = std::find(arguments.begin(), arguments.end(), "--require-write-watch") != arguments.end();
        const bool trackedUnits = std::find(arguments.begin(), arguments.end(), "--tracked-units") != arguments.end();
        GuestBlock block;
        GuestBlock tail({{0, 2u * SliceBytes}}, (TailLastArray + 1u) * SliceBytes);
        GuestBlock gapped({{0, 2u * SliceBytes}, {GapCommittedSlice * SliceBytes, SliceBytes}}, (TailLastArray + 1u) * SliceBytes);
        std::optional<GuestBlock> trackedPlanes;
        if (trackedUnits) trackedPlanes.emplace(5u * TrackedPlaneBytes);
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const std::span<std::uint32_t> epochOutput(reinterpret_cast<std::uint32_t*>(block.At(OutputOffset)), Threads);
        if (argc > 1 && std::string(argv[1]) == "--epoch-exit-plane") {
            if (!EpochExitPlaneCase(*device, block)) return VulkanTestSkipped;
            std::puts("depth plane epoch exit tests passed");
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "--epoch-exit") {
            const bool planeChecked = EpochExitPlaneCase(*device, block);
            EpochExitSurfaceCase(*device, block, epochOutput);
            if (AgcDriver::Graphics::EpochProofCountsProfiled()) {
                AgcDriver::Graphics::ReportEpochProofCounts();
                AgcDriver::ProfileOutput_nid_no_patch().Flush();
            }
            if (!planeChecked) return VulkanTestSkipped;
            std::puts("depth plane epoch exit tests passed");
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "--epoch-exit-surface") {
            EpochExitSurfaceCase(*device, block, std::span<std::uint32_t>(reinterpret_cast<std::uint32_t*>(block.At(OutputOffset)), Threads));
            std::puts("depth surface epoch exit tests passed");
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "--epoch-exit-retired") {
            EpochExitRetiredSurfaceCase(*device, block, std::span<std::uint32_t>(reinterpret_cast<std::uint32_t*>(block.At(OutputOffset)), Threads));
            std::puts("retired depth surface epoch exit tests passed");
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "--epoch-exit-retiring") {
            EpochExitRetiringRangeCase(*device, block, epochOutput);
            std::puts("retiring range epoch exit tests passed");
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "--epoch-exit-audit") {
            EpochExitAuditCase(*device, block, epochOutput);
            std::puts("audit epoch exit tests passed");
            return 0;
        }
        if (argc > 1 && std::string(argv[1]) == "--epoch-exit-per-use") {
            EpochExitSurfaceCase(*device, block, epochOutput);
            EpochExitPerUseCase(*device, block, epochOutput);
            std::puts("per-use epoch exit tests passed");
            return 0;
        }
        const std::span<std::uint32_t> output(reinterpret_cast<std::uint32_t*>(block.At(OutputOffset)), Threads);
        if (std::find(arguments.begin(), arguments.end(), "--thin-recipe-slice") != arguments.end()) {
            return ThinRecipeSliceCase(*device, block);
        }
        if (trackedUnits) return TrackedUnitsCase(*device, *trackedPlanes, output, std::find(arguments.begin(), arguments.end(), "--imported") != arguments.end()) ? 0 : VulkanTestSkipped;
        if (std::find(arguments.begin(), arguments.end(), "--sampled-metadata-only") != arguments.end()) {
            SampleExpandedDepthMetadata(*device, block, output);
            return 0;
        }
        if (std::find(arguments.begin(), arguments.end(), "--stored-htile-clear-only") != arguments.end()) {
            SampleStoredDepthClear(*device, block, output);
            SampleDepthBesideHtileReach(*device, block);
            return 0;
        }
        if (std::find(arguments.begin(), arguments.end(), "--unregistered-d16-htile-only") != arguments.end()) {
            SampleClearedDepthMetadataWithoutFill(*device, block, output);
            return 0;
        }
        if (std::find(arguments.begin(), arguments.end(), "--unregistered-htile-pending-only") != arguments.end()) {
            SampleClearedDepthMetadataWithoutFill(*device, block, output);
            SampleClearedR32MetadataWithoutFill(*device, block, output);
            return SamplePendingMetadataWrite(*device, block, output) ? 0 : VulkanTestSkipped;
        }
        const auto present = [&] {
            if (!evicting) return;
            AgcDriver::Graphics::Recorder::CountPresent();
            AgcDriver::Graphics::Recorder::CountPresent();
        };
        UnbackedTailCase(*device, tail, output);
        present();
        CommittedAfterGapCase(*device, gapped, output);
        present();
        ArrayCase(*device, block, output);
        present();
        CubeCase(*device, block, output);
        present();
        ReusedArrayCase(*device, block, output);
        present();
        TableOverBoundCase(*device);
        present();
        IntegerCase(*device, block, output);
        present();
        DepthBitsArrayCase(*device, block, output);
        present();
        DepthBitsBaseSliceCase(*device, block, output);
        present();
        GuestDepthBitsCase(*device, block, output);
        present();
        DepthBitsSelectCase(*device, block, output);
        present();
        const bool guestWriteChecked = GuestWriteAfterDrawCase(*device, block, output);
        present();
        const bool arrayWriteChecked = GuestWriteUnderArrayCase(*device, block, output);
        present();
        const bool aliasedStoreChecked = AliasedStoreAfterDrawCase(*device, block, output);
        present();
        FirstSliceCase(*device, block, output);
        present();
        PaddedCubeCase(*device, block, output);
        present();
        SmallD16CubeCase(*device, block, output);
        present();
        PaddedD16CubeCase(*device, block, output);
        present();
        StencilArrayCase(*device, block, output);
        present();
        StencilCubeCase(*device, block, output);
        present();
        StencilUnormArrayCase(*device, block, output);
        present();
        BaseSliceCase(*device, block, output);
        ReuseCase(*device, block, output);
        RefusalCase(*device, block);
        if (evicting) {
            const auto kept = AgcDriver::Graphics::DepthPlaneCopyCount();
            Require(kept >= 1 && kept < 8, std::to_string(kept) + " depth plane copies were kept with a 1 MiB budget, expected at least the newest and fewer than the 8 an unbounded cache keeps");
            FrameCopiesCase(*device, block, output);
        }
        ParallelAtlasCase(*device, block, output);
        if (requireWriteWatch && !(guestWriteChecked && arrayWriteChecked && aliasedStoreChecked)) {
            std::puts("skipped, the host has no write watch over guest memory, which the guest write, array write and aliased store cases after a draw need");
            return VulkanTestSkipped;
        }
        std::puts("depth plane sampling tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
