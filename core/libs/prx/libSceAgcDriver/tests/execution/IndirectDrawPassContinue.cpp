#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <span>
#include <string>
#include <stdexcept>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;
using Rule = AgcDriver::Pm4::DrawParameters::IndirectDraw::Rule;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 16;
constexpr std::uint32_t WaveSize = 64;
constexpr std::uint32_t Samples = 4;
constexpr std::uint32_t NoLocation = 0x280u;

alignas(4096) std::array<std::byte, 65536> RecordedPixels{};
alignas(65536) std::array<std::uint32_t, 4096> Records{};

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};
alignas(256) constexpr std::array<std::uint32_t, 11> PixelCode{
    0x7e0802ff, 0x3e4ccccd, 0x7e0a02ff, 0x3ecccccd, 0x7e0c02ff, 0x3f19999a, 0x7e0e02ff, 0x3f4ccccd,
    0xf800180f, 0x07060504, 0xbf810000,
};

constexpr std::array<std::array<float, 4>, 3> Vertices{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}
}};
alignas(256) std::array<std::array<float, 4>, 3> VertexStorage = Vertices;

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t stride, std::uint32_t count) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), count, 0x01016facu};
}

struct Shaders {
    ShaderRecompiler::RecompileResult vertex;
    ShaderRecompiler::RecompileResult pixel;
    std::uint32_t vertexPush = 0;
};

Shaders Compile(AgcDriver::VulkanDevice& device) {
    const auto target = device.Target();
    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto vertexBuffer = BufferDescriptor(VertexStorage.data(), 16u, static_cast<std::uint32_t>(VertexStorage.size()));
    std::copy(vertexBuffer.begin(), vertexBuffer.end(), vertexUserData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {WaveSize, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertex.useCache = false;
    Shaders compiled;
    compiled.vertex = ShaderRecompiler::Recompile(vertex);
    compiled.vertexPush = static_cast<std::uint32_t>(compiled.vertex.pushConstants.size());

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
        {WaveSize, 0, pixelUserData, std::nullopt, pixel, std::nullopt, pixelMemory},
        target,
        PixelPushLayout(compiled.vertexPush, target)
    };
    fragment.useCache = false;
    compiled.pixel = ShaderRecompiler::Recompile(fragment);
    return compiled;
}

std::array<AgcDriver::Graphics::CompiledShader, 2> Stages(AgcDriver::VulkanDevice& device, const Shaders& compiled) {
    return {{
        {ShaderStage::Vertex, &compiled.vertex, 0},
        {ShaderStage::Fragment, &compiled.pixel, PixelPushOffset(compiled.vertexPush, device.Target())}
    }};
}

AgcDriver::Graphics::State RecordedState() {
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, WaveSize, WaveSize, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(RecordedPixels.data()), {Width, Height}, VK_FORMAT_R8G8B8A8_UNORM, RecordedPixels.size(), 0xe4u};
    state.color.surfaceAddress = state.color.address;
    state.color.samples = Samples;
    state.color.tileMode = AgcDriver::Graphics::ColorTileMode::RenderTarget;
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.samples = Samples;
    state.renderExtent = {Width, Height};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(Height), static_cast<float>(Width), -static_cast<float>(Height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {Width, Height}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.blendEnable = VK_FALSE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    return state;
}

AgcDriver::Pm4::DrawParameters IndirectDraw(bool countIndirect, Rule rule) {
    AgcDriver::Pm4::DrawParameters draw{0, 0, 0, 0, 0, false, 0, 0};
    AgcDriver::Pm4::DrawParameters::IndirectDraw indirect{reinterpret_cast<std::uintptr_t>(Records.data()), 0x24u, 16u, 16u, 1u, countIndirect, countIndirect ? reinterpret_cast<std::uintptr_t>(Records.data() + 16) : 0u, NoLocation, NoLocation, NoLocation, false, 0u};
    indirect.vertexRule = rule;
    indirect.instanceRule = rule;
    indirect.vertexConstant = 0;
    indirect.instanceConstant = 0;
    draw.indirect = indirect;
    return draw;
}

struct Counts {
    AgcDriver::Graphics::DrawPassCounts passes;
    std::array<std::uint64_t, AgcDriver::Graphics::PassBreakCount> breaks;
};

Counts Snapshot() {
    return {AgcDriver::Graphics::DrawPassTotals()[0], AgcDriver::Graphics::DrawPassBreaks()};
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
        const auto context = device->graphicsContext();
        if ((context.limits.framebufferColorSampleCounts & Samples) == 0) {
            std::puts("skipped, the device does not support four-sample color targets");
            return VulkanTestSkipped;
        }
        {
            GuestAllocations::Mutation mutation;
            mutation.Add(Records.data(), Records.size() * sizeof(std::uint32_t), true, true, true);
        }
        Records[0] = 3;
        Records[1] = 1;
        Records[2] = 0;
        Records[3] = 0;
        Records[16] = 1;
        const auto compiled = Compile(*device);
        const auto shaders = Stages(*device, compiled);
        const AgcDriver::Pm4::DrawParameters fullScreen{0, static_cast<std::uint32_t>(VertexStorage.size()), 0, 1, 0, false};
        device->WaitIdle();
        const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::Recorder recorder(context);
        recorder.Activate();
        AgcDriver::Graphics::Draw(context, RecordedState(), fullScreen, shaders);
        auto before = Snapshot();
        AgcDriver::Graphics::Draw(context, RecordedState(), IndirectDraw(false, Rule::InPlace), shaders);
        auto after = Snapshot();
        ExpectContinued(before, after, "a GPU-side indirect draw reading its host snapshot");
        before = after;
        AgcDriver::Graphics::Draw(context, RecordedState(), IndirectDraw(false, Rule::InPlace), shaders);
        after = Snapshot();
        ExpectContinued(before, after, "a second GPU-side indirect draw reading its host snapshot");
        before = after;
        AgcDriver::Graphics::Draw(context, RecordedState(), IndirectDraw(false, Rule::Constant), shaders);
        after = Snapshot();
        ExpectContinued(before, after, "a GPU-side indirect draw whose constants are patched in the host snapshot");
        if (context.drawIndirectCount) {
            before = after;
            AgcDriver::Graphics::Draw(context, RecordedState(), IndirectDraw(true, Rule::InPlace), shaders);
            after = Snapshot();
            ExpectContinued(before, after, "a GPU-side indirect draw reading its records and count in place");
            before = after;
            AgcDriver::Graphics::Draw(context, RecordedState(), IndirectDraw(true, Rule::Constant), shaders);
            after = Snapshot();
            ExpectForced(before, after, "a GPU-side indirect draw whose in-place records need a scratch rewrite");
        }
        recorder.Submit();
        recorder.Sync();
        std::puts("indirect draw pass continue tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
