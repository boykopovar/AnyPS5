#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "../MeshGeometryFixture.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;
using Rule = AgcDriver::Pm4::DrawParameters::IndirectDraw::Rule;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 16;
constexpr std::uint32_t WaveSize = 64;
constexpr std::uint32_t NoLocation = 0x280u;
constexpr ShaderRecompiler::MeshConfiguration MeshConfig{4u, 4u, 12u, 12u, 4u, 64u, 1024u, 0u, 4u};

alignas(4096) std::array<std::byte, Width * Height * 4> Pixels{};
alignas(4096) std::array<std::uint32_t, 4096> Records{};

alignas(256) constexpr std::array<std::uint32_t, 7> PixelCode{
    0xc8020002, 0xc8060102, 0xc80a0202, 0xc80e0302, 0xf800180f, 0x03020100, 0xbf810000,
};

struct Vertex {
    std::array<float, 4> position;
    std::array<float, 4> color;
};

alignas(256) std::array<Vertex, 12> Vertices{};
constexpr std::uint32_t VerticesPerGroup = 12;

std::array<std::uint32_t, 4> VertexBufferDescriptor(const void* vertices, std::uint32_t count) {
    const auto address = reinterpret_cast<std::uintptr_t>(vertices);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (32u << 16u), count, 0x01016facu};
}

struct Shaders {
    ShaderRecompiler::RecompileResult mesh;
    ShaderRecompiler::RecompileResult pixel;
};

Shaders Compile(AgcDriver::VulkanDevice& device) {
    const auto target = device.Target();
    std::vector<std::uint32_t> userData(12, 0u);
    const auto index = AgcDriver::Graphics::MeshIndexBufferDescriptor({0, VerticesPerGroup, 0, 1, 0, false});
    std::copy(index.begin(), index.end(), userData.begin() + ShaderRecompiler::MeshIndexBufferUserWord);
    const auto vertexBuffer = VertexBufferDescriptor(Vertices.data(), static_cast<std::uint32_t>(Vertices.size()));
    std::copy(vertexBuffer.begin(), vertexBuffer.end(), userData.begin() + 8);
    constexpr auto& code = AgcDriver::Test::MeshGeometryCode;
    const std::array<ShaderRecompiler::MemoryRegion, 1> geometryMemory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(std::span(code))}}};
    ShaderRecompiler::RecompileRequest geometry{
        {ShaderStage::Mesh, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {WaveSize, 0, userData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, geometryMemory},
        target,
        {0, 0, 0, ShaderRecompiler::MeshDrawPushOffsetBytes},
        ShaderRecompiler::GraphicsCompileContext{0, {}, MeshConfig, std::nullopt, {0u, VerticesPerGroup, 0u, 1u}}
    };
    Shaders compiled;
    compiled.mesh = ShaderRecompiler::Recompile(geometry);
    const auto meshPush = static_cast<std::uint32_t>(compiled.mesh.pushConstants.size());
    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.interpolatorCount = 1;
    pixel.interpolatorSettings[0] = 0x400u;
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(PixelCode.data()), std::as_bytes(std::span(PixelCode))}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(PixelCode.data()), PixelCode, 0, {}},
        {64, 0, {}, std::nullopt, pixel, std::nullopt, pixelMemory},
        target,
        target.fixedPushSlots ? PixelPushLayout(meshPush, target) : ShaderRecompiler::BindingLayout{0, 0, meshPush, ShaderRecompiler::MeshDrawPushOffsetBytes - meshPush},
        std::nullopt
    };
    compiled.pixel = ShaderRecompiler::Recompile(fragment);
    return compiled;
}

std::array<AgcDriver::Graphics::CompiledShader, 2> Stages(AgcDriver::VulkanDevice& device, const Shaders& compiled) {
    return {{
        {ShaderStage::Mesh, &compiled.mesh, 0},
        {ShaderStage::Fragment, &compiled.pixel, PixelPushOffset(static_cast<std::uint32_t>(compiled.mesh.pushConstants.size()), device.Target())}
    }};
}

AgcDriver::Graphics::State MeshState() {
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Geometry, 0x20u, WaveSize, 64, MeshConfig, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {Width, Height}, VK_FORMAT_R8G8B8A8_UNORM, Pixels.size(), 0xe4u};
    state.color.surfaceAddress = state.color.address;
    state.color.samples = 1;
    state.color.tileMode = AgcDriver::Graphics::ColorTileMode::RenderTarget;
    state.samples = 1;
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

AgcDriver::Pm4::DrawParameters MeshDraw(bool indirect) {
    AgcDriver::Pm4::DrawParameters draw{0, VerticesPerGroup, 0, 1, 0, false};
    if (!indirect) return draw;
    AgcDriver::Pm4::DrawParameters::IndirectDraw args{reinterpret_cast<std::uintptr_t>(Records.data()), 0x24u, 16u, 16u, 1u, false, 0u, NoLocation, NoLocation, NoLocation, false, 0u};
    args.vertexRule = Rule::InPlace;
    args.instanceRule = Rule::InPlace;
    draw.indirect = args;
    return draw;
}

struct Counts {
    AgcDriver::Graphics::DrawPassCounts passes;
    std::array<std::uint64_t, AgcDriver::Graphics::PassBreakCount> breaks;
};

Counts Snapshot() {
    const auto totals = AgcDriver::Graphics::DrawPassTotals();
    AgcDriver::Graphics::DrawPassCounts combined;
    for (const auto& total : totals) {
        combined.draws += total.draws;
        combined.passesBegun += total.passesBegun;
        combined.passesContinued += total.passesContinued;
    }
    return {combined, AgcDriver::Graphics::DrawPassBreaks()};
}

std::string Describe(const Counts& before, const Counts& after) {
    using namespace AgcDriver::Graphics;
    std::string text = std::to_string(after.passes.passesBegun - before.passes.passesBegun) + " begun, " + std::to_string(after.passes.passesContinued - before.passes.passesContinued) + " continued";
    for (std::size_t index = 0; index < PassBreakCount; ++index) {
        if (after.breaks[index] != before.breaks[index]) text += ", " + std::string(PassBreakNames[index]) + " " + std::to_string(after.breaks[index] - before.breaks[index]);
    }
    return text;
}

void ExpectContinued(const Counts& before, const Counts& after, const std::string& what) {
    Require(after.passes.passesBegun == before.passes.passesBegun && after.passes.passesContinued == before.passes.passesContinued + 1u && after.breaks == before.breaks, what + " did not continue the open pass: " + Describe(before, after));
}

void ExpectForced(const Counts& before, const Counts& after, const std::string& what) {
    using namespace AgcDriver::Graphics;
    const auto forced = static_cast<std::size_t>(PassBreak::Forced);
    Require(after.passes.passesBegun == before.passes.passesBegun + 1u && after.passes.passesContinued == before.passes.passesContinued && after.breaks[forced] == before.breaks[forced] + 1u, what + " did not force a new pass: " + Describe(before, after));
}

}

int main() {
    try {
#ifdef _WIN32
        _putenv_s("APS5_PROFILE_DRAW", "1");
        _putenv_s("APS5_NO_SETTLED_INDIRECT_READ", "1");
#else
        setenv("APS5_PROFILE_DRAW", "1", 1);
        setenv("APS5_NO_SETTLED_INDIRECT_READ", "1", 1);
#endif
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto& target = device->Target();
        if (!target.mesh.has_value()) {
            std::puts("skipped, the device has no VK_EXT_mesh_shader");
            return VulkanTestSkipped;
        }
        if (device->DeviceName().starts_with("llvmpipe")) {
            std::puts("skipped, the device has no mesh shader compiler that handles these programs (llvmpipe)");
            return VulkanTestSkipped;
        }
        for (std::uint32_t i = 0; i < Vertices.size(); ++i) {
            const float x = -0.6f + 1.2f * static_cast<float>(i % 3u) / 3.0f;
            const float y = -0.6f + 1.2f * static_cast<float>(i / 3u) / 4.0f;
            Vertices[i] = {{x, y, 0.5f, 1.0f}, {1.0f, 0.5f, 0.25f, 1.0f}};
        }
        Records[0] = VerticesPerGroup;
        Records[1] = 1;
        Records[2] = 0;
        Records[3] = 0;
        {
            GuestAllocations::Mutation mutation;
            mutation.Add(Records.data(), Records.size() * sizeof(std::uint32_t), true, true, true);
        }
        const auto compiled = Compile(*device);
        const auto shaders = Stages(*device, compiled);
        device->WaitIdle();
        const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::Recorder recorder(device->graphicsContext());
        recorder.Activate();
        auto captured = std::make_shared<std::vector<AgcDriver::Pm4::DrawArguments>>();
        captured->push_back({VerticesPerGroup, 1u, 0u, 0u, 0u});
        auto cpuDraw = MeshDraw(true);
        cpuDraw.indirect->capturedRecords = captured;
        AgcDriver::Graphics::Draw(device->graphicsContext(), MeshState(), cpuDraw, shaders);
        auto before = Snapshot();
        AgcDriver::Graphics::Draw(device->graphicsContext(), MeshState(), cpuDraw, shaders);
        auto after = Snapshot();
        if (target.meshAsCompute) {
            ExpectForced(before, after, "a mesh indirect draw whose arguments are resolved on the CPU");
        } else {
            ExpectContinued(before, after, "a mesh indirect draw whose arguments are resolved on the CPU");
        }
        before = after;
        AgcDriver::Graphics::Draw(device->graphicsContext(), MeshState(), MeshDraw(true), shaders);
        after = Snapshot();
        ExpectForced(before, after, "a GPU-side mesh indirect draw whose arguments need a compute dispatch");
        recorder.Submit();
        recorder.Sync();
        std::puts("mesh indirect pass continue tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
