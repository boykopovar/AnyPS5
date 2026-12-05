#include "prx/libkernel/include/Api.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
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
#include <atomic>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::StorageTexture;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 16;
constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t SettledBytes = 16 * BlockBytes;
constexpr std::size_t ResidentBytes = 32 * BlockBytes;
constexpr std::size_t TargetBytes = std::size_t{Width} * Height * 16u;
constexpr std::size_t RowBytes = std::size_t{Width} * 16u;
constexpr std::uint32_t Rgba32FloatInfo = 0x8738u;
constexpr std::uint32_t LinearAttrib3 = 0x09000000u;
constexpr std::uint32_t Float32AbgrExport = 9;
constexpr VkColorComponentFlags RedGreen = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT;

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};

constexpr std::array<std::array<float, 4>, 3> Triangle{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}
}};

alignas(256) std::array<std::uint32_t, 16> PixelCode{};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t stride, std::uint32_t count) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), count, 0x01016facu};
}

std::span<const std::uint32_t> Program() {
    std::size_t at = 0;
    PixelCode[at++] = 0x36000000u | (20u << 17u) | 0xffu;
    PixelCode[at++] = 0x0000ffffu;
    PixelCode[at++] = 0x2c000000u | (21u << 17u) | 0x90u;
    PixelCode[at++] = 0x7e000c00u | (20u << 17u) | (256u + 20u);
    PixelCode[at++] = 0x7e000c00u | (21u << 17u) | (256u + 21u);
    PixelCode[at++] = 0x7e000280u | (22u << 17u);
    PixelCode[at++] = 0x7e0002f2u | (23u << 17u);
    PixelCode[at++] = 0xf800180fu;
    PixelCode[at++] = 0x17161514u;
    PixelCode[at++] = 0xbf810000u;
    return std::span<const std::uint32_t>(PixelCode.data(), at);
}

struct Block {
    Block(std::size_t bytes, std::uintptr_t at, bool direct = false, std::size_t granule = 0, bool writable = true) : bytes(bytes), arena(AgcDriver::GuestMemory::WriteWatched()) {
#ifdef _WIN32
        if (arena && direct) {
            data = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, 0x200000));
            Require(data != nullptr, "cannot allocate the direct memory of the color target");
            section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE | SEC_RESERVE, 0, static_cast<DWORD>(bytes), nullptr);
            Require(section != nullptr, "cannot reserve the backing of the color target's direct memory");
            GuestArena::GuestArenaMapDirect_nid_postfix(data, bytes, section, 0, PAGE_READWRITE);
        } else if (arena) {
            data = static_cast<std::uint8_t*>(at != 0 ? GuestArena::GuestArenaAllocateAtOrAbove_nid_postfix(at, bytes, BlockBytes) : GuestArena::GuestArenaAllocate_nid_postfix(bytes, BlockBytes));
            GuestArena::GuestArenaCommit_nid_postfix(data, bytes, PAGE_READWRITE, granule != 0 ? granule : bytes);
        } else {
            data = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        }
#else
#ifdef __linux__
        if (direct) {
            Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, bytes, BlockBytes, 0, &physical) == 0, "cannot allocate the Linux color target's direct memory");
            void* mapped = nullptr;
            if (sceKernelMapDirectMemory(&mapped, bytes, 0x33, 0, physical, BlockBytes) != 0) {
                sceKernelReleaseDirectMemory(physical, bytes);
                physical = -1;
                Require(false, "cannot map the Linux color target's direct memory");
            }
            data = static_cast<std::uint8_t*>(mapped);
            return;
        }
#endif
        static_cast<void>(direct);
        static_cast<void>(granule);
        if (arena && at != 0) {
            void* raw = mmap(reinterpret_cast<void*>(at), bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            Require(raw != MAP_FAILED, "cannot map the color target");
            data = static_cast<std::uint8_t*>(raw);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(data, bytes);
        } else if (arena) {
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
        GuestAllocations::Mutation mutation;
        mutation.Add(data, bytes, true, writable, true);
    }
    ~Block() {
        StorageTexture::FlushPending(Address(), bytes, nullptr, "test release");
#ifdef __linux__
        if (physical >= 0) {
            sceKernelMunmap(Address(), bytes);
            sceKernelReleaseDirectMemory(physical, bytes);
            return;
        }
#endif
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(data);
        }
#ifdef _WIN32
        if (arena) {
            GuestArena::GuestArenaReset_nid_postfix(data, bytes);
            GuestArena::GuestArenaRelease_nid_postfix(data, bytes);
        } else {
            VirtualFree(data, 0, MEM_RELEASE);
        }
        if (section != nullptr) {
            GuestArena::GuestArenaForgetSection_nid_postfix(section);
            CloseHandle(section);
        }
#else
        if (arena) {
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
    bool Watched() const { return arena && AgcDriver::GuestMemory::Watched(Address(), bytes); }
    std::size_t bytes;
    bool arena;
    std::uint8_t* data = nullptr;
#ifdef __linux__
    std::int64_t physical = -1;
#endif
#ifdef _WIN32
    HANDLE section = nullptr;
#endif
};

AgcDriver::Graphics::ColorTarget DecodeTarget(const Block& block) {
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(block.Address() >> 8u);
    cx[0x31b] = 0;
    cx[0x31c] = Rgba32FloatInfo;
    cx[0x31d] = 0;
    cx[0x323] = 0;
    cx[0x324] = 0;
    cx[0x3b0] = ((Width - 1u) << 14u) | (Height - 1u);
    cx[0x3b8] = LinearAttrib3;
    cx[0x390] = static_cast<std::uint32_t>(block.Address() >> 40u);
    auto color = AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
    color.exportIndex = 0;
    Require(color.tileMode == AgcDriver::Graphics::ColorTileMode::Linear && color.bytes == TargetBytes, "the target is not a linear R32G32B32A32 target");
    return color;
}

void Draw(AgcDriver::VulkanDevice& device, const Block& block) {
    const auto color = DecodeTarget(block);
    const auto target = device.Target();
    constexpr std::uint32_t waveSize = 64;
    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto vertexBuffer = BufferDescriptor(Triangle.data(), 16u, static_cast<std::uint32_t>(Triangle.size()));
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

    const auto pixelCode = Program();
    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionFixedPoint);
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
    blend.colorWriteMask = RedGreen;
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
    state.blendConstants = {};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Triangle.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
}

void Seed(Block& block, const std::array<float, 4>& texel) {
    for (std::size_t offset = 0; offset < TargetBytes; offset += sizeof(texel)) std::memcpy(block.data + offset, texel.data(), sizeof(texel));
}

void Check(const Block& block, const std::array<float, 4>& seed, const std::string& what) {
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            std::array<float, 4> texel{};
            std::memcpy(texel.data(), block.data + static_cast<std::size_t>(y) * RowBytes + static_cast<std::size_t>(x) * 16u, sizeof(texel));
            const std::array<float, 4> expected{static_cast<float>(x), static_cast<float>(y), seed[2], seed[3]};
            Require(texel == expected, what + ": pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") holds (" + std::to_string(texel[0]) + ", " + std::to_string(texel[1]) + ", " + std::to_string(texel[2]) + ", " + std::to_string(texel[3]) + ")");
        }
    }
}

void ExpectRecorded(const AgcDriver::Graphics::Context& context, const Block& block, const std::string& what) {
    const auto* recorder = AgcDriver::Graphics::Recorder::Active();
    Require(recorder != nullptr && !recorder->Idle(), what + ": the draw into a linear target in registered, write-watched memory without a host import waited for the GPU instead of being recorded");
    Require(StorageTexture::FindPending(block.Address(), TargetBytes) != nullptr, what + ": the drawn linear target has no pending resident image");
    Require(AgcDriver::Graphics::ExistingHostImportFor(context, block.Address(), TargetBytes) != nullptr, what + ": the draw made no host import of the linear target");
    Require(block.Watched(), what + ": the linear target's host import took its memory out of the write watch");
}

void Created(AgcDriver::VulkanDevice& device) {
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    constexpr std::array<float, 4> seed{100.0f, 200.0f, 300.0f, 400.0f};
    Block block(SettledBytes, 0);
    Seed(block, seed);
    Require(block.Watched(), "import created: the color target is not write-watched");
    Require(AgcDriver::Graphics::ExistingHostImportFor(context, block.Address(), TargetBytes) == nullptr, "import created: the color target has a host import before the draw");
    Draw(device, block);
    ExpectRecorded(context, block, "import created");
    device.WaitIdle();
    Require(block.Watched(), "import created: the color target left the write watch after its store");
    Check(block, seed, "import created, after the device wait");
}

bool Reused(AgcDriver::VulkanDevice& device) {
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    constexpr std::array<float, 4> first{100.0f, 200.0f, 300.0f, 400.0f};
    constexpr std::array<float, 4> second{500.0f, 600.0f, 700.0f, 800.0f};
    std::uint64_t address = 0;
    {
        Block block(SettledBytes, 0);
        address = block.Address();
        Seed(block, first);
        Draw(device, block);
        ExpectRecorded(context, block, "reuse, first block");
        device.WaitIdle();
        Check(block, first, "reuse, first block");
    }
    Block block(SettledBytes, static_cast<std::uintptr_t>(address));
    if (block.Address() != address) {
        std::puts("linear target import reuse skipped: the second block was not mapped at the first one's address");
        return false;
    }
    Require(block.Watched(), "reuse: the block allocated at the freed block's address is not write-watched");
    Seed(block, second);
    Require(block.Watched(), "reuse: the CPU's store took the second block out of the write watch");
    Draw(device, block);
    ExpectRecorded(context, block, "reuse, second block");
    device.WaitIdle();
    Check(block, second, "reuse, the draw into the second block did not start from the CPU's bytes");
    return true;
}

#ifdef _WIN32
AgcDriver::Graphics::HostImportRequesterCounts ColorTargetCounts() {
    return AgcDriver::Graphics::HostImportCounters().requesters[static_cast<std::size_t>(AgcDriver::Graphics::ImportRequester::ColorTarget)];
}

void Direct(AgcDriver::VulkanDevice& device) {
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    constexpr std::array<float, 4> seed{1300.0f, 1400.0f, 1500.0f, 1600.0f};
    Block block(ResidentBytes, 0, true);
    Seed(block, seed);
    Require(block.Watched(), "direct memory: the color target is not write-watched");
    Require(AgcDriver::Graphics::ExistingHostImportFor(context, block.Address(), TargetBytes) == nullptr, "direct memory: the color target has a host import before the draw");
    Draw(device, block);
    ExpectRecorded(context, block, "direct memory");
    device.WaitIdle();
    Require(block.Watched(), "direct memory: the color target left the write watch after its store");
    Check(block, seed, "direct memory, after the device wait");
}

void PrivateGate(AgcDriver::VulkanDevice& device) {
    using AgcDriver::Graphics::ImportRequester;
    using AgcDriver::Graphics::ImportWatch;
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    Block direct(BlockBytes, 0, true);
    Block flexible(2 * BlockBytes, 0);
    GuestArena::GuestArenaCommit_nid_postfix(flexible.data + BlockBytes, BlockBytes, PAGE_READONLY, BlockBytes);
    const auto decided = AgcDriver::Graphics::PrepareImportWatch(context);
    const auto before = ColorTargetCounts();
    AgcDriver::Graphics::SetImportWatch(context, ImportWatch::Unwatch);
    const auto* compared = AgcDriver::Graphics::HostImportFor(context, direct.Address(), TargetBytes, ImportRequester::ColorTarget);
    AgcDriver::Graphics::SetImportWatch(context, ImportWatch::Watch);
    const auto* readOnly = AgcDriver::Graphics::HostImportFor(context, flexible.Address(), TargetBytes, ImportRequester::ColorTarget);
    const auto refused = ColorTargetCounts();
    const auto* watched = AgcDriver::Graphics::HostImportFor(context, direct.Address(), TargetBytes, ImportRequester::ColorTarget);
    const auto made = ColorTargetCounts();
    AgcDriver::Graphics::SetImportWatch(context, decided);
    Require(compared == nullptr, "private gate: a color target's import of direct memory under the settle floor was made where it would be compared");
    Require(readOnly == nullptr && refused.made == before.made && refused.refused == before.refused && refused.failed == before.failed, "private gate: a color target's import was made of private memory committed read-only while registered writable, or a refused color target import was counted");
    Require(watched != nullptr && made.made == before.made + 1 && made.failed == before.failed, "private gate: a color target's import of direct memory registered writable was not made where imports stay watched");
}
#endif

void OutsideWatch(AgcDriver::VulkanDevice& device) {
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    constexpr std::array<float, 4> seed{1700.0f, 1800.0f, 1900.0f, 2000.0f};
    Block block(SettledBytes, 0);
    Seed(block, seed);
    AgcDriver::GuestMemory::Unwatch(block.Address() + SettledBytes - BlockBytes, BlockBytes);
    Require(AgcDriver::GuestMemory::Watched(block.Address(), TargetBytes) && !block.Watched(), "run outside the write watch: the target is not watched, or the rest of its block still is");
    Draw(device, block);
    const auto* recorder = AgcDriver::Graphics::Recorder::Active();
    Require(recorder == nullptr || recorder->Idle(), "run outside the write watch: a linear target whose import run has a block outside the write watch was drawn into a resident image");
    Require(AgcDriver::Graphics::ExistingHostImportFor(context, block.Address(), TargetBytes) == nullptr, "run outside the write watch: the draw made a host import over a block outside the write watch");
    Require(AgcDriver::GuestMemory::Watched(block.Address(), TargetBytes), "run outside the write watch: the draw took the target out of the write watch");
    device.WaitIdle();
    Check(block, seed, "run outside the write watch, after the device wait");
}

void ReadOnlyRegistry(AgcDriver::VulkanDevice& device) {
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    constexpr std::array<float, 4> seed{2500.0f, 2600.0f, 2700.0f, 2800.0f};
    Block block(SettledBytes, 0, false, 0, false);
    Seed(block, seed);
    Require(block.Watched(), "range registered read-only: the color target is not write-watched");
    Draw(device, block);
    const auto* recorder = AgcDriver::Graphics::Recorder::Active();
    Require(recorder == nullptr || recorder->Idle(), "range registered read-only: a linear target in memory the guest registered read-only was drawn into a resident image");
    Require(AgcDriver::Graphics::ExistingHostImportFor(context, block.Address(), TargetBytes) == nullptr, "range registered read-only: the draw made a host import of memory the guest registered read-only");
    device.WaitIdle();
    Check(block, seed, "range registered read-only, after the device wait");
}

#ifdef _WIN32
void Rewatched(AgcDriver::VulkanDevice& device) {
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    constexpr std::array<float, 4> seed{2100.0f, 2200.0f, 2300.0f, 2400.0f};
    Block block(SettledBytes, 0, false, BlockBytes);
    Seed(block, seed);
    auto* last = block.data + SettledBytes - BlockBytes;
    AgcDriver::GuestMemory::Unwatch(block.Address() + SettledBytes - BlockBytes, BlockBytes);
    Draw(device, block);
    const auto* recorder = AgcDriver::Graphics::Recorder::Active();
    Require(recorder == nullptr || recorder->Idle(), "run back in the write watch: the draw before the block came back was drawn into a resident image");
    device.WaitIdle();
    GuestArena::GuestArenaReset_nid_postfix(last, BlockBytes);
    GuestArena::GuestArenaCommit_nid_postfix(last, BlockBytes, PAGE_READWRITE, BlockBytes);
    Require(block.Watched(), "run back in the write watch: committing the block again did not bring it back into the write watch");
    Draw(device, block);
    ExpectRecorded(context, block, "run back in the write watch, a refused run whose block came back");
    device.WaitIdle();
    Check(block, seed, "run back in the write watch, after the device wait");
}
#endif

void Compared(AgcDriver::VulkanDevice& device) {
    using AgcDriver::Graphics::ImportWatch;
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    constexpr std::array<float, 4> seed{900.0f, 1000.0f, 1100.0f, 1200.0f};
    const auto decided = AgcDriver::Graphics::PrepareImportWatch(context);
    AgcDriver::Graphics::SetImportWatch(context, ImportWatch::Unwatch);
    Block block(BlockBytes, 0);
    Seed(block, seed);
    Require(block.Watched(), "compared import: the color target is not write-watched");
    Draw(device, block);
    const auto* recorder = AgcDriver::Graphics::Recorder::Active();
    Require(recorder == nullptr || recorder->Idle(), "compared import: a linear target whose host import would be compared was drawn into a resident image");
    Require(AgcDriver::Graphics::ExistingHostImportFor(context, block.Address(), TargetBytes) == nullptr, "compared import: the draw made a host import that leaves the target's memory compared");
    Require(StorageTexture::FindPending(block.Address(), TargetBytes) == nullptr, "compared import: the drawn linear target has a pending resident image");
    Require(block.Watched(), "compared import: the draw took the color target out of the write watch");
    device.WaitIdle();
    Check(block, seed, "compared import, after the device wait");
    AgcDriver::Graphics::SetImportWatch(context, decided);
}

}

#ifdef __linux__
namespace {

bool CachedCompared(AgcDriver::VulkanDevice& device) {
    using namespace AgcDriver::Graphics;
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    SetHostImportRangeWindow(0);
    SetImportWatch(context, ImportWatch::Unwatch);
    constexpr std::array<float, 4> seed{1300.0f, 1400.0f, 1500.0f, 1600.0f};
    Block block(BlockBytes, 0);
    Seed(block, seed);
    Require(block.Watched(), "cached compared import: the range did not start watched");
    bool rejectedForColor = false;
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        const auto* imported = HostImportFor(context, block.Address(), block.bytes);
        if (imported == nullptr) {
            std::puts("skipped, a host-pointer import is unavailable for the compared cache fixture");
            return false;
        }
        Require(imported->unwatched && !imported->dmaBuf && !block.Watched(), "cached compared import: the access did not cache a compared host pointer");
        rejectedForColor = HostImportFor(context, block.Address(), TargetBytes, ImportRequester::ColorTarget) == nullptr;
    }
    Draw(device, block);
    const bool resident = StorageTexture::FindPending(block.Address(), TargetBytes) != nullptr;
    device.WaitIdle();
    Require(rejectedForColor && !resident, "cached compared import: the color lookup or draw accepted a compared host pointer");
    Require(ExistingHostImportFor(context, block.Address(), TargetBytes) != nullptr, "cached compared import: the access import was unnecessarily evicted");
    Check(block, seed, "cached compared import, after the device wait");
    std::puts("cached compared host pointers are rejected for color residency and retained for access");
    return true;
}

PFN_vkGetDeviceProcAddr DmaBufOriginalDeviceProc = nullptr;
std::atomic<std::uint32_t> DmaBufHostPointerQueries{0};

PFN_vkVoidFunction ResolveDmaBufRefusal(VkDevice device, const char* name) {
    if (std::strcmp(name, "vkGetMemoryHostPointerPropertiesEXT") == 0) DmaBufHostPointerQueries.fetch_add(1, std::memory_order_relaxed);
    return DmaBufOriginalDeviceProc(device, name);
}

std::atomic<std::uintptr_t> FallbackAddress{0};
std::atomic<std::uint32_t> FallbackRefusals{0};
VkQueue RefusedSettleQueue = VK_NULL_HANDLE;

bool FallbackRange(std::uintptr_t address, std::size_t bytes) {
    return address == FallbackAddress.load(std::memory_order_relaxed) && bytes == ResidentBytes;
}

bool RefuseBackingDuplicate(std::uintptr_t address, std::size_t bytes, int*, GuestArena::SharedBackingRun*, std::size_t, std::size_t*) {
    if (!FallbackRange(address, bytes)) return false;
    FallbackRefusals.fetch_add(1, std::memory_order_relaxed);
    throw std::system_error(std::make_error_code(std::errc::too_many_files_open), "duplicate test backing");
}

VKAPI_ATTR VkResult VKAPI_CALL RefuseSettle(VkQueue queue, std::uint32_t, const VkSubmitInfo*, VkFence) {
    Require(queue == RefusedSettleQueue, "the injected refusal was not on the settle queue");
    FallbackRefusals.fetch_add(1, std::memory_order_relaxed);
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
}

PFN_vkVoidFunction ResolveSettleRefusal(VkDevice device, const char* name) {
    if (std::strcmp(name, "vkQueueSubmit") == 0) return reinterpret_cast<PFN_vkVoidFunction>(RefuseSettle);
    return ResolveDmaBufRefusal(device, name);
}

bool DmaBufHostFallback(AgcDriver::VulkanDevice& device, bool settle) {
    using namespace AgcDriver::Graphics;
    auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    if (!DmaBufImportSelected(context) || !context.hostPointerImport || (settle && (context.settleQueue == VK_NULL_HANDLE || context.settleQueueMutex == nullptr))) {
        std::puts("skipped, the device does not support selected dma-buf imports with this host-pointer fallback fixture");
        return false;
    }
    SetHostImportRangeWindow(0);
    DmaBufOriginalDeviceProc = context.deviceProc;
    RefusedSettleQueue = context.settleQueue;
    context.deviceProc = settle ? ResolveSettleRefusal : ResolveDmaBufRefusal;
    for (const auto requester : {ImportRequester::Access, ImportRequester::ColorTarget}) {
        Block block(ResidentBytes, 0, true);
        GuestArena::GuestArenaSetSharedBackingHostFallback_nid_no_patch(FallbackRange);
        if (!settle) GuestArena::GuestArenaSetSharedBackingRuns_nid_postfix(RefuseBackingDuplicate);
        struct ResetFallback {
            ~ResetFallback() { FallbackAddress.store(0, std::memory_order_relaxed); }
        } reset;
        Require(block.Watched(), "the fallback fixture did not start watched");
        FallbackAddress.store(block.Address(), std::memory_order_relaxed);
        FallbackRefusals.store(0, std::memory_order_relaxed);
        DmaBufHostPointerQueries.store(0, std::memory_order_relaxed);
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        const auto* imported = HostImportFor(context, block.Address(), block.bytes, requester);
        Require(FallbackRefusals.load(std::memory_order_relaxed) == 1, "the injected dma-buf refusal was not reached exactly once");
        if (requester == ImportRequester::ColorTarget) {
            Require(imported == nullptr && block.Watched(), "color target fallback accepted an import or dropped tracking");
            Require(DmaBufHostPointerQueries.load(std::memory_order_relaxed) == 0, "the color target attempted an unwatched host-pointer import");
        } else {
            Require(DmaBufHostPointerQueries.load(std::memory_order_relaxed) == 1, "access did not attempt one host-pointer import");
            if (imported != nullptr) {
                Require(!imported->dmaBuf && imported->unwatched, "access did not use the host-pointer import it accepted");
            } else {
                Require(block.Watched() && ExistingHostImportFor(context, block.Address(), block.bytes) == nullptr, "access could not fall back to copies with tracking intact");
            }
        }
    }
    std::puts(settle ? "settle refusal uses the host fallback policy" : "descriptor refusal uses the host fallback policy");
    return true;
}

enum class SettleFault { None, AllocateCommands, CreateFence, DrainLost, DrainPending };
enum class SettleRecovery { None, Import, Unpin };
SettleFault lateSettleFault = SettleFault::None;
VkDevice lateSettleDevice = VK_NULL_HANDLE;
VkFence lateSettleFence = VK_NULL_HANDLE;
VkBuffer lateSettleSource = VK_NULL_HANDLE;
unsigned lateSettleSourceDestroys = 0;
bool lateSettleHoldFenceStatus = false;

bool isDrainFault() {
    return lateSettleFault == SettleFault::DrainLost || lateSettleFault == SettleFault::DrainPending;
}

VKAPI_ATTR VkResult VKAPI_CALL CheckSettleSubmit(VkQueue queue, std::uint32_t count, const VkSubmitInfo* info, VkFence fence) {
    const auto submit = reinterpret_cast<PFN_vkQueueSubmit>(DmaBufOriginalDeviceProc(lateSettleDevice, "vkQueueSubmit"));
    const auto result = submit(queue, count, info, fence);
    if (result == VK_SUCCESS && queue == RefusedSettleQueue) lateSettleFence = fence;
    return result;
}

VKAPI_ATTR VkResult VKAPI_CALL CheckSettleFenceWait(VkDevice device, std::uint32_t count, const VkFence* fences, VkBool32 all, std::uint64_t timeout) {
    if (isDrainFault() && count == 1 && fences[0] == lateSettleFence) return VK_TIMEOUT;
    const auto wait = reinterpret_cast<PFN_vkWaitForFences>(DmaBufOriginalDeviceProc(device, "vkWaitForFences"));
    return wait(device, count, fences, all, timeout);
}

VKAPI_ATTR VkResult VKAPI_CALL CheckSettleFenceStatus(VkDevice device, VkFence fence) {
    if (lateSettleHoldFenceStatus && fence == lateSettleFence) return VK_NOT_READY;
    const auto status = reinterpret_cast<PFN_vkGetFenceStatus>(DmaBufOriginalDeviceProc(device, "vkGetFenceStatus"));
    return status(device, fence);
}

VKAPI_ATTR VkResult VKAPI_CALL CheckSettleDrain(VkQueue queue) {
    const auto wait = reinterpret_cast<PFN_vkQueueWaitIdle>(DmaBufOriginalDeviceProc(lateSettleDevice, "vkQueueWaitIdle"));
    const auto result = wait(queue);
    if (result == VK_SUCCESS && isDrainFault() && queue == RefusedSettleQueue) {
        FallbackRefusals.fetch_add(1, std::memory_order_relaxed);
        return lateSettleFault == SettleFault::DrainLost ? VK_ERROR_DEVICE_LOST : VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    return result;
}

VKAPI_ATTR void VKAPI_CALL ObserveSettleCopy(VkCommandBuffer commands, VkBuffer source, VkBuffer destination, std::uint32_t count, const VkBufferCopy* regions) {
    if (isDrainFault()) lateSettleSource = source;
    const auto copy = reinterpret_cast<PFN_vkCmdCopyBuffer>(DmaBufOriginalDeviceProc(lateSettleDevice, "vkCmdCopyBuffer"));
    copy(commands, source, destination, count, regions);
}

VKAPI_ATTR void VKAPI_CALL ObserveSettleSourceDestroy(VkDevice device, VkBuffer buffer, const VkAllocationCallbacks* allocator) {
    if (lateSettleSource != VK_NULL_HANDLE && buffer == lateSettleSource) ++lateSettleSourceDestroys;
    const auto destroy = reinterpret_cast<PFN_vkDestroyBuffer>(DmaBufOriginalDeviceProc(device, "vkDestroyBuffer"));
    destroy(device, buffer, allocator);
}

VKAPI_ATTR VkResult VKAPI_CALL CheckSettleCommandAllocation(VkDevice device, const VkCommandBufferAllocateInfo* info, VkCommandBuffer* buffer) {
    if (lateSettleFault == SettleFault::AllocateCommands) {
        FallbackRefusals.fetch_add(1, std::memory_order_relaxed);
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    const auto allocate = reinterpret_cast<PFN_vkAllocateCommandBuffers>(DmaBufOriginalDeviceProc(device, "vkAllocateCommandBuffers"));
    return allocate(device, info, buffer);
}

VKAPI_ATTR VkResult VKAPI_CALL CheckSettleFenceCreation(VkDevice device, const VkFenceCreateInfo* info, const VkAllocationCallbacks* allocator, VkFence* fence) {
    if (lateSettleFault == SettleFault::CreateFence) {
        FallbackRefusals.fetch_add(1, std::memory_order_relaxed);
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    const auto create = reinterpret_cast<PFN_vkCreateFence>(DmaBufOriginalDeviceProc(device, "vkCreateFence"));
    return create(device, info, allocator, fence);
}

PFN_vkVoidFunction ResolveLateSettleFault(VkDevice device, const char* name) {
    if (std::strcmp(name, "vkQueueSubmit") == 0) return reinterpret_cast<PFN_vkVoidFunction>(CheckSettleSubmit);
    if (std::strcmp(name, "vkWaitForFences") == 0) return reinterpret_cast<PFN_vkVoidFunction>(CheckSettleFenceWait);
    if (std::strcmp(name, "vkGetFenceStatus") == 0) return reinterpret_cast<PFN_vkVoidFunction>(CheckSettleFenceStatus);
    if (std::strcmp(name, "vkQueueWaitIdle") == 0) return reinterpret_cast<PFN_vkVoidFunction>(CheckSettleDrain);
    if (std::strcmp(name, "vkCmdCopyBuffer") == 0) return reinterpret_cast<PFN_vkVoidFunction>(ObserveSettleCopy);
    if (std::strcmp(name, "vkDestroyBuffer") == 0) return reinterpret_cast<PFN_vkVoidFunction>(ObserveSettleSourceDestroy);
    if (std::strcmp(name, "vkAllocateCommandBuffers") == 0) return reinterpret_cast<PFN_vkVoidFunction>(CheckSettleCommandAllocation);
    if (std::strcmp(name, "vkCreateFence") == 0) return reinterpret_cast<PFN_vkVoidFunction>(CheckSettleFenceCreation);
    return ResolveDmaBufRefusal(device, name);
}

bool DmaBufLateSettleFault(AgcDriver::VulkanDevice& device, SettleFault fault, SettleRecovery recovery = SettleRecovery::None) {
    using namespace AgcDriver::Graphics;
    auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    if (!DmaBufImportSelected(context) || !context.hostPointerImport || context.settleQueue == VK_NULL_HANDLE || context.settleQueueMutex == nullptr) {
        std::puts("skipped, the device does not support dma-buf settling and host-pointer fallback");
        return false;
    }
    SetHostImportRangeWindow(0);
    DmaBufOriginalDeviceProc = context.deviceProc;
    RefusedSettleQueue = context.settleQueue;
    lateSettleDevice = context.device;
    context.deviceProc = ResolveLateSettleFault;
    const auto configure = [](const Block& block, SettleFault next) {
        GuestArena::GuestArenaSetSharedBackingHostFallback_nid_no_patch(FallbackRange);
        FallbackAddress.store(block.Address(), std::memory_order_relaxed);
        FallbackRefusals.store(0, std::memory_order_relaxed);
        DmaBufHostPointerQueries.store(0, std::memory_order_relaxed);
        lateSettleFault = next;
    };
    if (fault == SettleFault::DrainLost || fault == SettleFault::DrainPending) {
        Block block(ResidentBytes, 0, true);
        configure(block, fault);
        bool refused = false;
        {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            try {
                HostImportFor(context, block.Address(), block.bytes);
            } catch (const std::runtime_error& error) {
                refused = std::string_view(error.what()).find("vkQueueWaitIdle (settle)") != std::string_view::npos;
            }
        }
        Require(FallbackRefusals.load(std::memory_order_relaxed) == 1 && refused, "a failed drain did not fail the settled import");
        Require(DmaBufHostPointerQueries.load(std::memory_order_relaxed) == 0 && block.Watched(), "a failed drain retried on the same device");
        Require(lateSettleSource != VK_NULL_HANDLE, "the test did not capture the source of the submitted settle copy");
        Require(lateSettleSourceDestroys == (fault == SettleFault::DrainLost ? 1u : 0u), "the source lifetime did not reflect the failed drain result");
        if (recovery != SettleRecovery::None) {
            Block next(ResidentBytes, 0, true);
            configure(next, SettleFault::None);
            lateSettleHoldFenceStatus = true;
            try {
                bool blocked = false;
                {
                    std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
                    try {
                        HostImportFor(context, next.Address(), next.bytes);
                    } catch (const std::runtime_error& error) {
                        blocked = std::string_view(error.what()).find("vkQueueWaitIdle") != std::string_view::npos;
                    }
                }
                Require(blocked && lateSettleSourceDestroys == 0, "the settle queue reused a source whose fence was still pending");
                lateSettleHoldFenceStatus = false;
                if (recovery == SettleRecovery::Unpin) {
                    GuestAllocations::Mutation mutation;
                    mutation.RequireUnpinned(block.data, block.bytes);
                    Require(lateSettleSourceDestroys == 1, "the pin waiter did not release the completed settle source");
                }
                std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
                const auto* imported = HostImportFor(context, next.Address(), next.bytes);
                Require(imported && imported->dmaBuf && next.Watched(), "watched dma-buf import did not resume after the prior settle completed");
                Require(lateSettleSourceDestroys == 1, "settle recovery did not release the completed source exactly once");
            } catch (...) {
                lateSettleHoldFenceStatus = false;
                device.WaitIdle();
                ClearHostImports(context.device);
                throw;
            }
            lateSettleSource = VK_NULL_HANDLE;
            std::puts("settle fence completion releases the source and allows later watched imports");
            return true;
        }
        device.WaitIdle();
        ClearHostImports(context.device);
        Require(lateSettleSourceDestroys == 1, "device cleanup did not release the settle source exactly once");
        std::puts("failed settle drain propagates without a host-pointer retry");
        return true;
    }
    for (auto step : {SettleFault::AllocateCommands, SettleFault::CreateFence, SettleFault::None}) {
        Block block(ResidentBytes, 0, true);
        configure(block, step);
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        const auto* imported = HostImportFor(context, block.Address(), block.bytes);
        if (step == SettleFault::None) {
            Require(imported && imported->dmaBuf && block.Watched(), "a successful import did not recover after transient settle setup failure");
        } else {
            Require(FallbackRefusals.load(std::memory_order_relaxed) == 1, "the settle setup did not retry the missing resource");
            Require(DmaBufHostPointerQueries.load(std::memory_order_relaxed) == 1, "the transient setup failure did not try the host pointer");
        }
    }
    std::puts("settle setup retries preserve watched dma-buf imports");
    return true;
}

PFN_vkCreateBuffer SparseOriginalCreate = nullptr;
std::atomic<std::uint32_t> SparseRefusals{0};

VKAPI_ATTR VkResult VKAPI_CALL RefuseSparseBuffer(VkDevice device, const VkBufferCreateInfo* info, const VkAllocationCallbacks* allocator, VkBuffer* buffer) {
    if ((info->flags & VK_BUFFER_CREATE_SPARSE_BINDING_BIT) != 0) {
        SparseRefusals.fetch_add(1, std::memory_order_relaxed);
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    return SparseOriginalCreate(device, info, allocator, buffer);
}

PFN_vkVoidFunction ResolveSparseRefusal(VkDevice device, const char* name) {
    if (std::strcmp(name, "vkCreateBuffer") == 0) return reinterpret_cast<PFN_vkVoidFunction>(RefuseSparseBuffer);
    return ResolveDmaBufRefusal(device, name);
}

bool DmaBufSparseFailure(AgcDriver::VulkanDevice& device) {
    using namespace AgcDriver::Graphics;
    auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    if (!DmaBufImportSelected(context) || !context.sparseBinding) {
        std::puts("skipped, the device does not select watched sparse dma-buf imports");
        return false;
    }
    SetHostImportRangeWindow(0);
    Block block(std::size_t{65} << 20u, 0, true);
    Require(ExistingHostImportFor(context, block.Address(), block.bytes) == nullptr, "sparse failure: direct memory already has an import");
    DmaBufOriginalDeviceProc = context.deviceProc;
    SparseOriginalCreate = context.Function<PFN_vkCreateBuffer>("vkCreateBuffer");
    context.deviceProc = ResolveSparseRefusal;
    GuestAllocations::Mapped mapped;
    const auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
    for (const auto& range : lease) if (range->address == block.Address()) mapped.emplace_back(range);
    Require(mapped.size() == 1, "sparse failure: direct allocation not registered");
    bool propagated = false;
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        try {
            ImportMappedRanges(context, mapped, GuestAllocations::GuestAllocationsGeneration_nid_postfix(), true);
        } catch (const std::runtime_error& error) {
            propagated = std::string(error.what()).find("sparse dma-buf import") != std::string::npos;
        }
    }
    Require(SparseRefusals.load(std::memory_order_relaxed) == 1, "sparse failure: the injected sparse buffer refusal was not reached exactly once");
    Require(propagated, "sparse failure: a selected dma-buf failure was swallowed by ImportMappedRanges");
    Require(ExistingHostImportFor(context, block.Address(), block.bytes) == nullptr, "sparse failure: the failed import left an entry cached");
    Require(block.Watched(), "sparse failure: the failed import dropped write tracking");
    std::puts("selected sparse dma-buf import failure propagates through mapped-range import");
    return true;
}

bool DmaBufWatchLoss(AgcDriver::VulkanDevice& device, int walk) {
    using namespace AgcDriver::Graphics;
    auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    if (!DmaBufImportSelected(context)) {
        std::puts("skipped, the device does not select watched dma-buf imports");
        return false;
    }
    SetHostImportRangeWindow(0);
    constexpr std::array<float, 4> seed{1300.0f, 1400.0f, 1500.0f, 1600.0f};
    Block block(ResidentBytes, 0, true);
    Seed(block, seed);
    Require(block.Watched(), "dma-buf watch loss: direct memory starts outside the write watch");
    struct Reset {
        ~Reset() { AgcDriver::GuestMemory::SetImportWalkFailureForTest(0); }
    } reset;
    AgcDriver::GuestMemory::SetImportWalkFailureForTest(walk, block.Address());
    const HostImport* imported = nullptr;
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        imported = HostImportFor(context, block.Address(), block.bytes, ImportRequester::ColorTarget);
    }
    AgcDriver::GuestMemory::SetImportWalkFailureForTest(0);
    Require(!block.Watched(), "dma-buf watch loss: the injected page walk failure did not remove write tracking");
    Require(imported == nullptr, "dma-buf watch loss: a color target accepted an import after losing write tracking");
    Require(ExistingHostImportFor(context, block.Address(), block.bytes) == nullptr, "dma-buf watch loss: the rejected import was cached");
    Draw(device, block);
    device.WaitIdle();
    Check(block, seed, "dma-buf watch loss, copied draw");
    std::puts("color target falls back to a copied draw after import loses write tracking");
    return true;
}

bool DmaBufColorTarget(AgcDriver::VulkanDevice& device, bool refused) {
    using namespace AgcDriver::Graphics;
    auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    if (!DmaBufImportSelected(context)) {
        std::puts("skipped, the device does not select watched dma-buf imports");
        return false;
    }
    if (refused) {
        std::uint64_t limit = 0;
        std::ifstream settings("/sys/module/udmabuf/parameters/size_limit_mb");
        if (!(settings >> limit) || limit == 0 || limit > 128) {
            std::puts("skipped, the udmabuf limit is unavailable or too large for the refusal fixture");
            return false;
        }
        const auto bytes = static_cast<std::size_t>(std::max<std::uint64_t>(65, limit + 1) << 20u);
        Block block(bytes, 0, true);
        context.sparseBinding = false;
        Require(block.Watched(), "refused dma-buf: direct memory is not watched before the import");
        Require(ExistingHostImportFor(context, block.Address(), block.bytes) == nullptr, "refused dma-buf: direct memory already has an import");
        DmaBufHostPointerQueries.store(0, std::memory_order_relaxed);
        DmaBufOriginalDeviceProc = context.deviceProc;
        context.deviceProc = ResolveDmaBufRefusal;
        const auto* imported = HostImportFor(context, block.Address(), block.bytes, ImportRequester::ColorTarget);
        Require(DmaBufHostPointerQueries.load(std::memory_order_relaxed) == 0, "refused dma-buf: a color target attempted an unwatched host-pointer import");
        Require(imported == nullptr, "refused dma-buf: a color target fell back to an unwatched host-pointer import");
        Require(block.Watched(), "refused dma-buf: the failed color target import dropped write tracking");
        Require(ExistingHostImportFor(context, block.Address(), block.bytes) == nullptr, "refused dma-buf: the failed color target left an import cached");
        std::puts("color target dma-buf refusal preserves write tracking");
        return true;
    }
    constexpr std::array<float, 4> first{1300.0f, 1400.0f, 1500.0f, 1600.0f};
    constexpr std::array<float, 4> second{1700.0f, 1800.0f, 1900.0f, 2000.0f};
    Block block(ResidentBytes, 0, true);
    Seed(block, first);
    Require(ExistingHostImportFor(context, block.Address(), TargetBytes) == nullptr, "dma-buf color target already has an import before its first draw");
    Draw(device, block);
    ExpectRecorded(context, block, "dma-buf color target");
    const auto* imported = ExistingHostImportFor(context, block.Address(), TargetBytes);
    Require(imported != nullptr && imported->dmaBuf && !imported->unwatched, "the color target did not choose a watched dma-buf import");
    device.WaitIdle();
    Check(block, first, "dma-buf color target, first draw");
    Seed(block, second);
    Draw(device, block);
    ExpectRecorded(context, block, "dma-buf color target after CPU writes");
    device.WaitIdle();
    Check(block, second, "dma-buf color target after CPU writes");
    std::puts("dma-buf color target creation, GPU draws and later CPU writes verified");
    return true;
}

}
#endif

int main(int argc, char** argv) {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!AgcDriver::GuestMemory::WriteWatched()) {
            std::puts("skipped, guest memory is not write-watched");
            return VulkanTestSkipped;
        }
        const std::string_view only = argc > 1 ? argv[1] : "";
#ifdef __linux__
        if (only == "--cached-compared") return CachedCompared(*device) ? 0 : VulkanTestSkipped;
        if (only == "--dma-buf-watch-loss-before" || only == "--dma-buf-watch-loss-after") return DmaBufWatchLoss(*device, only == "--dma-buf-watch-loss-before" ? 1 : 2) ? 0 : VulkanTestSkipped;
        if (only == "--dma-buf-settle-fallback" || only == "--dma-buf-descriptor-fallback") return DmaBufHostFallback(*device, only == "--dma-buf-settle-fallback") ? 0 : VulkanTestSkipped;
        if (only == "--dma-buf-settle-drain-lost") return DmaBufLateSettleFault(*device, SettleFault::DrainLost) ? 0 : VulkanTestSkipped;
        if (only == "--dma-buf-settle-drain-pending") return DmaBufLateSettleFault(*device, SettleFault::DrainPending) ? 0 : VulkanTestSkipped;
        if (only == "--dma-buf-settle-reap-on-import") return DmaBufLateSettleFault(*device, SettleFault::DrainPending, SettleRecovery::Import) ? 0 : VulkanTestSkipped;
        if (only == "--dma-buf-settle-reap-on-unpin") return DmaBufLateSettleFault(*device, SettleFault::DrainPending, SettleRecovery::Unpin) ? 0 : VulkanTestSkipped;
        if (only == "--dma-buf-settle-setup-retry") return DmaBufLateSettleFault(*device, SettleFault::None) ? 0 : VulkanTestSkipped;
        if (only == "--dma-buf-sparse-failure") return DmaBufSparseFailure(*device) ? 0 : VulkanTestSkipped;
        if (only == "--dma-buf-created" || only == "--dma-buf-refused") return DmaBufColorTarget(*device, only == "--dma-buf-refused") ? 0 : VulkanTestSkipped;
#endif
#ifndef _WIN32
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        const auto decided = AgcDriver::Graphics::PrepareImportWatch(context);
        AgcDriver::Graphics::SetImportWatch(context, AgcDriver::Graphics::ImportWatch::Watch);
        struct Restore {
            const AgcDriver::Graphics::Context& context;
            AgcDriver::Graphics::ImportWatch decided;
            ~Restore() { AgcDriver::Graphics::SetImportWatch(context, decided); }
        } restore{context, decided};
#endif
        Block probe(SettledBytes, 0);
        if (AgcDriver::Graphics::HostImportFor(AgcDriver::VulkanDeviceTestAccess::ContextOf(*device), probe.Address(), probe.bytes) == nullptr) {
            std::puts("skipped, host imports are unavailable");
            return VulkanTestSkipped;
        }
        const bool watched = probe.Watched();
#ifndef _WIN32
        Require(watched, "a host import of write-watched memory left the write watch although imports are set to stay watched");
#endif
        if (!watched) std::puts("linear target import creation: a host import of write-watched memory does not stay watched on this device; only the compared cases run");
        if (watched && (only.empty() || only == "--created")) Created(*device);
        if (watched && (only.empty() || only == "--reused") && Reused(*device)) std::puts("linear target import reuse passed");
#ifdef _WIN32
        if (watched && (only.empty() || only == "--direct")) Direct(*device);
        if (only.empty() || only == "--private-gate") PrivateGate(*device);
#endif
        if (watched && (only.empty() || only == "--outside-watch")) OutsideWatch(*device);
        if (watched && (only.empty() || only == "--read-only-registry")) ReadOnlyRegistry(*device);
#ifdef _WIN32
        if (watched && (only.empty() || only == "--rewatched")) Rewatched(*device);
#endif
        if (only.empty() || only == "--compared") Compared(*device);
        std::puts("linear target import creation tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
