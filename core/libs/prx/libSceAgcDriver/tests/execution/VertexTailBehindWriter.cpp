#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "../WatchedBlock.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::GuestMemory::GpuMutex;
using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 32;
constexpr std::uint32_t Vertices = 15;
constexpr std::uint32_t Records = 16;
constexpr std::uint32_t Stride = 32;
constexpr std::uint32_t Format = 77;
constexpr std::uint32_t Unwritten = 0xdeadbeefu;
constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t VertexOffset = 4096;
constexpr std::size_t ElementBytes = 4u * sizeof(float);
constexpr std::size_t FetchedBytes = (Vertices - 1u) * Stride + ElementBytes;
constexpr std::size_t BindingBytes = Vertices * Stride;

alignas(256) std::array<std::byte, Width * Height * 4> Pixels{};
alignas(256) std::array<std::uint32_t, Records * 4u> Output{};

alignas(256) constexpr std::array<std::uint32_t, 7> VertexCode{
    0xbe822100, 0x34020a84, 0xe0781000, 0x80010801, 0xf80008cf, 0x0b0a0908, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 4> PixelCode{
    0x7e0e02f2, 0xf800180f, 0x07070707, 0xbf810000,
};

constexpr std::array<float, 4> CpuElement{-0.5f, 0.25f, 0.5f, 1.0f};
constexpr std::array<float, 4> GpuElement{0.75f, -0.125f, 0.5f, 2.0f};
constexpr std::array<std::byte, 4> TailStore{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}};

struct Program {
    ShaderRecompiler::RecompileResult vertex;
    ShaderRecompiler::RecompileResult pixel;
    std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{};
};

std::unique_ptr<Program> Compile(AgcDriver::VulkanDevice& device, std::uint64_t vertices) {
    const auto output = reinterpret_cast<std::uintptr_t>(Output.data());
    std::vector<std::uint32_t> userData(12, 0u);
    userData[0] = 0x10000000u;
    userData[1] = 0x00000001u;
    userData[4] = static_cast<std::uint32_t>(output);
    userData[5] = static_cast<std::uint32_t>((output >> 32u) & 0xffffu);
    userData[6] = static_cast<std::uint32_t>(sizeof(Output));
    userData[7] = 0x31016facu;
    ShaderRecompiler::ShaderVertexStageInfo info{};
    info.resourcesNum = 1;
    info.resources[0].fields = {static_cast<std::uint32_t>(vertices), static_cast<std::uint32_t>((vertices >> 32u) & 0xffffu) | (Stride << 16u), Records, (0x0104dfacu & ~0x7ffffu) | (Format << 12u) | 0xfacu};
    info.resourcesDst[0] = {8, 4, 0, 0};
    info.fetchAttribReg = 8;
    info.fetchBufferReg = 10;
    info.fetchEmbedded = true;
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertexRequest{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {64u, 0, userData, std::nullopt, std::nullopt, info, vertexMemory},
        device.Target(),
        {0, 0, 0, 64}
    };
    vertexRequest.useCache = false;
    auto program = std::make_unique<Program>();
    program->vertex = ShaderRecompiler::Recompile(vertexRequest);
    Require(program->vertex.vertexAttributes.size() == 1u, "the vertex fetch did not become a fixed vertex attribute");
    const auto vertexPush = static_cast<std::uint32_t>(program->vertex.pushConstants.size());
    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    pixel.posX = true;
    pixel.posY = true;
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    const std::vector<std::uint32_t> pixelUserData(8, 0u);
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(PixelCode.data()), std::as_bytes(std::span(PixelCode))}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(PixelCode.data()), PixelCode, 0, {}},
        {64u, 0, pixelUserData, std::nullopt, pixel, std::nullopt, pixelMemory},
        device.Target(),
        PixelPushLayout(vertexPush, device.Target())
    };
    fragment.useCache = false;
    program->pixel = ShaderRecompiler::Recompile(fragment);
    program->shaders = {{{ShaderStage::Vertex, &program->vertex, 0}, {ShaderStage::Fragment, &program->pixel, PixelPushOffset(vertexPush, device.Target())}}};
    return program;
}

AgcDriver::Graphics::State DrawState() {
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 64u, 64u, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {Width, Height}, VK_FORMAT_R8G8B8A8_UNORM, Pixels.size(), 0xe4u};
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
    return state;
}

struct Case {
    const char* name;
    std::size_t begin;
    std::size_t end;
    bool storeInTail;
};

void Run(const std::shared_ptr<AgcDriver::VulkanDevice>& device, const Program& program, std::uint64_t vertices, const Case& test) {
    const std::string name = test.name;
    auto* memory = reinterpret_cast<std::byte*>(vertices);
    for (std::size_t at = 0; at < BindingBytes; at += ElementBytes) std::memcpy(memory + at, CpuElement.data(), ElementBytes);
    Pixels.fill(std::byte{0x40});
    Output.fill(Unwritten);
    std::array<std::uint32_t, 4> pattern{};
    std::memcpy(pattern.data(), GpuElement.data(), sizeof(pattern));
    const auto written = vertices + test.begin;
    const auto writtenBytes = test.end - test.begin;
    {
        std::lock_guard gpu(GpuMutex());
        Require(device->FillBuffer(written, writtenBytes, pattern), name + ": the vertex producer was not recorded on the GPU");
        Require(device->OpenWriteOverlaps(written, writtenBytes), name + ": the vertex producer is not a pending write in the open batch");
        if (test.storeInTail) {
            const auto context = device->graphicsContext();
            const auto* import = AgcDriver::Graphics::HostImportFor(context, vertices, BindingBytes);
            Require(import != nullptr, name + ": the vertices have no host import");
            context.recorder->RecordStore(import->buffer, AgcDriver::Graphics::HostImportOffset(*import, vertices + FetchedBytes), TailStore, vertices + FetchedBytes);
            Require(context.recorder->QueuedStoreOverlaps(vertices + FetchedBytes, TailStore.size()), name + ": the store into the stride tail was not queued");
        }
        const AgcDriver::Pm4::DrawParameters draw{0, Vertices, 0, 1, 0, false, 0, 0};
        const auto waits = AgcDriver::Graphics::Recorder::ThreadHookWaits();
        device->Draw(DrawState(), draw, program.shaders);
        Require(AgcDriver::Graphics::Recorder::ThreadHookWaits() == waits, name + ": the draw waited for the vertex producer");
    }
    device->WaitIdle();
    Require(!test.storeInTail || std::memcmp(memory + FetchedBytes, TailStore.data(), TailStore.size()) == 0, name + ": the store into the stride tail was lost");
    for (std::uint32_t vertex = 0; vertex < Records; ++vertex) {
        const auto at = static_cast<std::size_t>(vertex) * Stride;
        const auto& element = at >= test.begin && at < test.end ? GpuElement : CpuElement;
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const auto expected = vertex < Vertices ? std::bit_cast<std::uint32_t>(element[component]) : Unwritten;
            const auto found = Output[vertex * 4u + component];
            Require(found == expected, name + ": vertex " + std::to_string(vertex) + " component " + std::to_string(component) + " is " + std::to_string(found) + ", expected " + std::to_string(expected));
        }
    }
}

int Test(const std::shared_ptr<AgcDriver::VulkanDevice>& device) {
    const auto context = device->graphicsContext();
    if (context.recorder == nullptr || context.hostImportAlignment == 0 || !context.hostPointerImport) {
        std::puts("skipped, host-pointer imports are unavailable: vertices behind a pending GPU writer are read in place from one");
        return VulkanTestSkipped;
    }
    void* block = AllocateWatched(BlockBytes, BlockBytes);
    if (block == nullptr) {
        std::puts("skipped, guest write watching is unavailable");
        return VulkanTestSkipped;
    }
    struct Release {
        void* block;
        ~Release() { ReleaseWatched(block, BlockBytes); }
    } release{block};
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(block, BlockBytes, true, true, true);
    }
    struct Unregister {
        AgcDriver::VulkanDevice& device;
        void* block;
        ~Unregister() {
            device.WaitIdle();
            {
                GuestAllocations::Mutation mutation;
                mutation.Remove(block);
            }
            AgcDriver::Graphics::HostImportFor(device.graphicsContext(), reinterpret_cast<std::uint64_t>(block), BlockBytes);
        }
    } unregister{*device, block};
    const auto vertices = reinterpret_cast<std::uint64_t>(block) + VertexOffset;
    const auto program = Compile(*device, vertices);
    Run(device, *program, vertices, {"fetched bytes behind the writer", 0, FetchedBytes, false});
    Run(device, *program, vertices, {"fetched bytes and stride tail behind the writer", 0, BindingBytes, false});
    Run(device, *program, vertices, {"fetched bytes behind the writer, stride tail under a queued store", 0, FetchedBytes, true});
    Run(device, *program, vertices, {"stride tail alone behind the writer", FetchedBytes, BindingBytes, false});
    return 0;
}

}

int main() {
    try {
        const std::shared_ptr<AgcDriver::VulkanDevice> device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto result = Test(device);
        if (result == 0) std::puts("vertex tail behind writer tests passed");
        return result;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
