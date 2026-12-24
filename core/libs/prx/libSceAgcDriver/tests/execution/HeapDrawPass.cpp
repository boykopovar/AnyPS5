#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "DepthFastClearHarness.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::ColorTargetLayout;
using AgcDriver::Graphics::ColorTileMode;
using AgcDriver::Graphics::PassAccess;
using AgcDriver::Graphics::PassBreak;
using DepthFastClearHarness::BufferDescriptor;
using DepthFastClearHarness::Height;
using DepthFastClearHarness::Require;
using DepthFastClearHarness::Triangles;
using DepthFastClearHarness::VertexCode;
using DepthFastClearHarness::Width;
using ShaderRecompiler::ShaderStage;

constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t Materials = 64;
const ColorTargetLayout TargetLayout(Width, Height, ColorTileMode::RenderTarget, 4);

alignas(256) constexpr std::array<std::uint32_t, 4> CoverCode{0x7e0002f2, 0xf800180f, 0x00000000, 0xbf810000};
alignas(256) constexpr std::array<std::uint32_t, 21> HeapCode{
    0xf4080100, 0xfa000000, 0xf4080200, 0xfa000010, 0xf4080300, 0xfa000020, 0x7e000f00, 0x7e200500, 0x93109010, 0xf4200406, 0x20000004,
    0x8f108510, 0xf42c0502, 0x20000000, 0x7e0002f0, 0x7e0202f0, 0xf09c0f08, 0x00450000, 0xf800180f, 0x03020100, 0xbf810000
};

struct alignas(4096) GuestTables {
    std::array<std::array<std::uint32_t, 8>, 2> heap{};
    std::array<std::uint32_t, Materials * 4u> material{};
    std::array<std::uint32_t, 12> srt{};
};

GuestTables tables;
struct Block {
    explicit Block(std::size_t size) : bytes((size + BlockBytes - 1) & ~(BlockBytes - 1)) {
#ifdef _WIN32
        data = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        data = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, bytes));
#endif
        Require(data != nullptr, "heap draw pass: cannot allocate a block");
        std::memset(data, 0, bytes);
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
        VirtualFree(data, 0, MEM_RELEASE);
#else
        std::free(data);
#endif
    }

    Block(const Block&) = delete;
    Block& operator=(const Block&) = delete;

    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(data); }

    std::size_t bytes;
    std::uint8_t* data = nullptr;
};

struct Program {
    ShaderRecompiler::RecompileResult vertex;
    ShaderRecompiler::RecompileResult pixel;
    std::uint32_t vertexPush = 0;
};

Program Compile(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> pixelCode) {
    const auto target = device.Target();
    Program program;
    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto vertexBuffer = BufferDescriptor(Triangles().data(), 16u, static_cast<std::uint32_t>(Triangles().size()));
    std::copy(vertexBuffer.begin(), vertexBuffer.end(), vertexUserData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {32, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertex.useCache = false;
    program.vertex = ShaderRecompiler::Recompile(vertex);
    program.vertexPush = static_cast<std::uint32_t>(program.vertex.pushConstants.size());

    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.wave32 = true;
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    pixel.posX = true;
    pixel.posY = true;
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    const auto srt = reinterpret_cast<std::uintptr_t>(tables.srt.data());
    const std::array<std::uint32_t, 2> pixelUserData{static_cast<std::uint32_t>(srt), static_cast<std::uint32_t>(srt >> 32u)};
    const std::array<ShaderRecompiler::MemoryRegion, 2> pixelMemory{{
        {reinterpret_cast<std::uintptr_t>(pixelCode.data()), std::as_bytes(pixelCode)},
        {reinterpret_cast<std::uintptr_t>(&tables), std::as_bytes(std::span(&tables, 1u))}
    }};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(pixelCode.data()), pixelCode, 0, {}},
        {32, 0, pixelUserData, std::nullopt, pixel, std::nullopt, pixelMemory},
        target,
        PixelPushLayout(program.vertexPush, target)
    };
    fragment.useCache = false;
    program.pixel = ShaderRecompiler::Recompile(fragment);
    return program;
}

void Draw(AgcDriver::VulkanDevice& device, const Program& program, const Block& target) {
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &program.vertex, 0},
        {ShaderStage::Fragment, &program.pixel, PixelPushOffset(program.vertexPush, device.Target())}
    }};
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 32u, 32u, std::nullopt, std::nullopt};
    state.color = {target.Address(), {Width, Height}, VK_FORMAT_R8G8B8A8_UNORM, TargetLayout.Bytes(), 0xe4u, ColorTileMode::RenderTarget};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {Width, Height};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(Height), static_cast<float>(Width), -static_cast<float>(Height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {Width, Height}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    state.blendConstants = {};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Triangles().size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
}

std::array<std::uint32_t, 8> TargetDescriptor(const Block& target) {
    constexpr std::uint32_t Format = 56u;
    const auto address = target.Address();
    return {static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>(address >> 40u) | (Format << 20u) | (((Width - 1u) & 3u) << 30u), ((Width - 1u) >> 2u) | ((Height - 1u) << 14u), 0x90000facu | (static_cast<std::uint32_t>(ColorTileMode::RenderTarget) << 20u), 0u, 0u, 0u, 0u};
}

VkImage TargetImage(const Block& target) {
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto image = AgcDriver::Graphics::StorageTexture::FindLive(target.Address(), TargetLayout.Bytes());
    Require(image != nullptr, "heap draw pass: a rendered target has no live image");
    return image->Image();
}

AgcDriver::Graphics::Recorder::DrawPassStart NextPass(const PassAccess& access) {
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    auto* recorder = AgcDriver::Graphics::Recorder::Active();
    Require(recorder != nullptr && recorder->RenderPassOpen(), "heap draw pass: the draw left no render pass open");
    return recorder->StartDrawPass(0x5eed, false, false, access);
}

std::size_t Covered(AgcDriver::VulkanDevice& device, const Block& target) {
    AgcDriver::Graphics::StorageTexture::FlushPending(target.Address(), target.bytes, nullptr, "test read-back");
    device.WaitIdle();
    std::vector<std::uint8_t> stored(TargetLayout.Bytes());
    AgcDriver::GuestMemory::Read(target.Address(), std::as_writable_bytes(std::span(stored)), 1);
    return static_cast<std::size_t>(std::count(stored.begin(), stored.end(), std::uint8_t{0xff}));
}

std::uint64_t Breaks(PassBreak reason) {
    return AgcDriver::Graphics::DrawPassBreaks()[static_cast<std::size_t>(reason)];
}

std::uint64_t PassesBegun() {
    std::uint64_t begun = 0;
    for (const auto count : AgcDriver::Graphics::DrawPassBreaks()) begun += count;
    return begun;
}

void Run(AgcDriver::VulkanDevice& device) {
    const Block sampled(TargetLayout.Bytes());
    const Block unrelated(TargetLayout.Bytes());
    const Block output(TargetLayout.Bytes());
    tables.heap.fill(TargetDescriptor(sampled));
    for (std::uint32_t index = 0; index < Materials; ++index) tables.material[index * 4u + 1u] = index % 2u;
    const auto heap = BufferDescriptor(tables.heap.data(), 32u, static_cast<std::uint32_t>(tables.heap.size()));
    const auto material = BufferDescriptor(tables.material.data(), 16u, Materials);
    std::copy(heap.begin(), heap.end(), tables.srt.begin());
    std::copy(material.begin(), material.end(), tables.srt.begin() + 8u);
    const auto cover = Compile(device, CoverCode);
    const auto reader = Compile(device, HeapCode);
    Require(reader.pixel.bindlessHeap, "heap draw pass: the pixel shader does not read the bindless heap");
    constexpr std::size_t all = std::size_t{Width} * Height * 4u;

    Draw(device, cover, unrelated);
    Draw(device, cover, sampled);
    auto begun = PassesBegun();
    Draw(device, reader, output);
    Require(PassesBegun() == begun + 1u, "heap draw pass: a draw reading a target through the heap continued the pass that renders it");
    const auto forced = Breaks(PassBreak::Forced);
    begun = PassesBegun();
    Draw(device, reader, output);
    Draw(device, reader, output);
    Require(Breaks(PassBreak::Forced) == forced, "heap draw pass: reading the bindless heap forced the open pass closed");
    Require(PassesBegun() == begun, "heap draw pass: a repeated heap draw did not continue the open pass");

    const std::array<AgcDriver::Graphics::PassAttachment, 1> rendersSampled{{{TargetImage(sampled), true, 0u, 0u, 1u}}};
    const std::array<AgcDriver::Graphics::PassAttachment, 1> rendersUnrelated{{{TargetImage(unrelated), true, 0u, 0u, 1u}}};
    const std::array<std::pair<VkImage, bool>, 1> storesSampled{{{TargetImage(sampled), true}}};
    const std::array<std::pair<VkImage, bool>, 1> readsSampled{{{TargetImage(sampled), false}}};
    Require(!NextPass(PassAccess{{}, {}, {}, rendersUnrelated}).barrier, "heap draw pass: a pass rendering an image outside the heap took a barrier");
    Draw(device, reader, output);
    Require(!NextPass(PassAccess{{}, {}, readsSampled, {}}).barrier, "heap draw pass: a pass reading an image the heap draw only read took a barrier");
    Draw(device, reader, output);
    Require(NextPass(PassAccess{{}, {}, {}, rendersSampled}).reason == PassBreak::Image, "heap draw pass: a pass rendering an image an earlier draw read through the heap took no barrier");
    Draw(device, reader, output);
    Require(NextPass(PassAccess{{}, {}, storesSampled, {}}).reason == PassBreak::Image, "heap draw pass: a pass storing to an image an earlier draw read through the heap took no barrier");

    Draw(device, reader, sampled);
    begun = PassesBegun();
    Draw(device, reader, sampled);
    Draw(device, reader, sampled);
    Require(PassesBegun() == begun + 2u, "heap draw pass: a draw continued a pass whose own target it reads through the heap");
    Require(Covered(device, output) == all, "heap draw pass: the heap draw did not read the rendered texels");
    Require(Covered(device, sampled) == all, "heap draw pass: the draw reading its own target lost its texels");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!device->BindlessImagesEnabled()) {
            std::puts("heap draw pass: skipped, the device lacks the descriptor indexing features for the bindless descriptor heap");
            return VulkanTestSkipped;
        }
        if (SkipOnLlvmpipe(*device, "bindless heap reads (issue #29543)")) return VulkanTestSkipped;
        Run(*device);
        std::puts("heap draw pass tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
