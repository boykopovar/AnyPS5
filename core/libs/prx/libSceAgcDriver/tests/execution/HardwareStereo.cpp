#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::PixelInput;
using ShaderRecompiler::PixelInputBit;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 32;
constexpr std::uint32_t Height = 16;
constexpr float Unwritten = -7.0f;
constexpr std::uint32_t StereoExport = (1u << 21u) | (1u << 24u);
constexpr std::uint32_t CullDistanceExport = (1u << 8u) | (1u << 22u);
constexpr std::uint32_t StereoControl = 0x04080000u;

alignas(256) std::array<std::byte, 1024> ColorMemory{};
alignas(256) std::array<float, Width * Height * 4> Pixels{};

alignas(256) constexpr std::array<std::uint32_t, 12> VertexCode{
    0xe0382000, 0x80000005, 0xe0302010, 0x80000405, 0xbf8c3f70, 0xf800020f, 0x03020100, 0xf80000cf, 0x03020100, 0xf80008d8, 0x04000000, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 14> CullDistanceVertexCode{
    0xe0382000, 0x80000005, 0xe0302010, 0x80000405, 0xbf8c3f70, 0xf800020f, 0x03020100, 0xf80000cf, 0x03020100, 0xf80000d8, 0x04000000, 0xf80008e1, 0x00000003, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 5> PixelCode{
    0xc8080000, 0xc8090001, 0xf800180f, 0x02020202, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 4> ConstantPixelCode{
    0x7e0e02f2, 0xf800180f, 0x07070707, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 6> BarycentricPixelCode{
    0xc80a0000, 0xc80e0001, 0xc8120002, 0xf800180f, 0x04040302, 0xbf810000,
};

enum class Generated {
    StereoGeometry,
    BarycentricGeometry,
    BarycentricPatches,
};

struct Vertex {
    std::array<float, 4> position;
    float secondX;
};

alignas(256) constexpr std::array<Vertex, 6> Vertices{{
    {{-1.0f, -1.0f, 0.5f, 1.0f}, 0.0f}, {{0.0f, -1.0f, 0.5f, 1.0f}, 1.0f}, {{-1.0f, 1.0f, 0.5f, 1.0f}, 0.0f},
    {{0.0f, -1.0f, 0.5f, 1.0f}, 1.0f}, {{0.0f, 1.0f, 0.5f, 1.0f}, 1.0f}, {{-1.0f, 1.0f, 0.5f, 1.0f}, 0.0f},
}};

AgcDriver::QueueState DecodableQueue() {
    AgcDriver::QueueState queue;
    queue.userConfig[0x242] = 4;
    queue.context = {
        {0x2d5, 0x2000},
        {0x1b6, 0}, {0x1b8, 0}, {0x207, 0}, {0x200, 0}, {0x203, 0x800},
        {0x2dc, 0xaa00}, {0x2f8, 0}, {0x292, 2}, {0x293, 0},
        {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa},
        {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
        {0x206, 0x43f}, {0x204, 0x80000}, {0x205, 0x240},
        {0x8e, 0xf}, {0x8f, 0xf}, {0x202, 0xcc0010},
        {0x1c4, 0}, {0x1c5, 9}, {0x1c3, 4}, {0x31c, 0x28028},
        {0x31b, 0}, {0x31d, 0}, {0x3b0, (63u << 14u) | 3u},
        {0x3b8, 0x9000000}, {0x1e0, 0},
        {0xc, 0}, {0xd, 0x40040},
        {0x81, 0x80000000}, {0x82, 0x40040},
        {0x90, 0x80000000}, {0x91, 0x40040},
        {0x94, 0x80000000}, {0x95, 0x40040}
    };
    const auto address = reinterpret_cast<std::uintptr_t>(ColorMemory.data());
    queue.context[0x318] = static_cast<std::uint32_t>(address >> 8u);
    queue.context[0x390] = static_cast<std::uint32_t>(address >> 40u);
    queue.context[0x10f] = std::bit_cast<std::uint32_t>(32.0f);
    queue.context[0x110] = std::bit_cast<std::uint32_t>(32.0f);
    queue.context[0x111] = std::bit_cast<std::uint32_t>(-2.0f);
    queue.context[0x112] = std::bit_cast<std::uint32_t>(2.0f);
    queue.context[0x113] = std::bit_cast<std::uint32_t>(1.0f);
    queue.context[0x114] = 0;
    queue.context[0xb4] = 0;
    queue.context[0xb5] = std::bit_cast<std::uint32_t>(1.0f);
    queue.context[0x3] = 0;
    queue.shader[0x008] = 0x100;
    queue.shader[0x009] = 0;
    return queue;
}

void SetViewport(AgcDriver::QueueState& queue, std::uint32_t index, float xScale, float xOffset, float yScale, float yOffset, float zScale, float zOffset) {
    const auto base = 0x10fu + 6u * index;
    const std::array<float, 6> values{xScale, xOffset, yScale, yOffset, zScale, zOffset};
    for (std::uint32_t i = 0; i < values.size(); ++i) queue.context[base + i] = std::bit_cast<std::uint32_t>(values[i]);
}

void DecodeTests() {
    auto queue = DecodableQueue();
    queue.context[0x207] = StereoExport;
    Require(AgcDriver::Graphics::DecodeState(queue).stereoViewport == 0u, "a draw without PA_STEREO_CNTL decoded a second eye");
    queue.context[0x210] = StereoControl;
    SetViewport(queue, 1, 8.0f, 48.0f, 1.0f, 2.0f, 0.5f, 0.5f);
    queue.context[0x96] = 40u;
    queue.context[0x97] = (3u << 16u) | 60u;
    std::vector<AgcDriver::Graphics::RegisterRead> log;
    const auto state = [&] {
        const AgcDriver::Graphics::RegisterReadLogScope logScope(&log);
        return AgcDriver::Graphics::DecodeState(queue);
    }();
    for (const auto read : log) Require(AgcDriver::Graphics::DrawKeyCovers(read), "DrawKeyRegisters lacks a register the stereo decode reads: " + std::string(AgcDriver::Graphics::RegisterBankName(read.bank)) + " " + std::to_string(read.offset));
    Require(state.stereoViewport == 1u, "the second eye's viewport offset is not 1");
    Require(AgcDriver::Graphics::ViewportCount(state) == AgcDriver::Graphics::MaxViewports && state.extraViewports[0].x == 40.0f && state.extraViewports[0].width == 16.0f, "the second eye's viewport does not follow its PA_CL_VPORT registers");

    queue.context[0x207] = 1u << 21u;
    Require(AgcDriver::Graphics::DecodeState(queue).stereoViewport == 0u, "a draw without the stereo export decoded a second eye");

    AgcDriver::Graphics::Context context{};
    context.multiViewport = true;
    auto single = state;
    AgcDriver::Graphics::ApplyViewportIndex(context, single);
    Require(single.stereoViewport == 0u && single.extraViewports.empty() && single.viewportScissors.empty(), "a device without geometryShader kept the second eye");
    context.geometryShader = true;
    auto kept = state;
    AgcDriver::Graphics::ApplyViewportIndex(context, kept);
    Require(kept.stereoViewport == 1u && AgcDriver::Graphics::ViewportCount(kept) == AgcDriver::Graphics::MaxViewports, "a device with multiViewport and geometryShader dropped the second eye");

    auto lines = state;
    lines.viewportExports = 1u << 19u;
    lines.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    AgcDriver::Graphics::ApplyViewportIndex(context, lines);
    Require(lines.stereoViewport == 0u && lines.viewportExports == 0u && lines.extraViewports.empty(), "a line list that also exports a viewport index kept the second eye");

    context.depthClamp = true;
    auto remapped = state;
    remapped.negativeOneToOne = true;
    remapped.viewport.minDepth = -1.0f;
    AgcDriver::Graphics::ApplyViewportIndex(context, remapped);
    Require(remapped.stereoViewport == 0u && remapped.extraViewports.empty(), "a device without depthRangeUnrestricted kept the second eye of a draw whose depth is remapped");
    AgcDriver::Graphics::ApplyDepthRemap(context, remapped);
    context.depthRangeUnrestricted = true;
    auto unrestricted = state;
    unrestricted.viewport.minDepth = -1.0f;
    AgcDriver::Graphics::ApplyViewportIndex(context, unrestricted);
    Require(unrestricted.stereoViewport == 1u, "a device with depthRangeUnrestricted dropped the second eye");

    auto bounds = state;
    bounds.depth.emplace();
    bounds.depth->format = VK_FORMAT_D32_SFLOAT_S8_UINT;
    bounds.depth->samples = 1;
    bounds.samples = 1;
    bounds.depthBoundsTest = true;
    bounds.minDepthBounds = 0.0f;
    bounds.maxDepthBounds = 1.0f;
    AgcDriver::Graphics::ApplyReadOnlyDepthBoundsComparison(bounds, {}, true);
    Require(bounds.depthTest && bounds.viewport.minDepth == 1.0f && bounds.extraViewports[0].minDepth == 1.0f && bounds.extraViewports[0].maxDepth == 1.0f, "the read-only depth bounds comparison leaves the second eye's depth range");
}

ShaderRecompiler::RecompileResult RecompileVertex(const ShaderRecompiler::SpirvTarget& target, std::uint32_t outputControl, std::span<const std::uint32_t> code = VertexCode) {
    const auto address = reinterpret_cast<std::uintptr_t>(Vertices.data());
    const std::vector<std::uint32_t> userData{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (static_cast<std::uint32_t>(sizeof(Vertex)) << 16u), static_cast<std::uint32_t>(Vertices.size()), 0x01016facu};
    ShaderRecompiler::ShaderVertexStageInfo info{};
    info.paClVsOutCntl = outputControl;
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {64, 0, userData, std::nullopt, std::nullopt, info, memory},
        target,
        {0, 0, 0, 64}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

ShaderRecompiler::RecompileResult RecompilePixel(const ShaderRecompiler::SpirvTarget& target, std::uint32_t vertexPush, std::span<const std::uint32_t> code) {
    ShaderRecompiler::ShaderPixelStageInfo info{};
    info.interpolatorCount = 1;
    info.inputAddr = PixelInputBit(PixelInput::PerspectiveCenter);
    info.hasPerspectiveCenterVgpr = true;
    info.targetOutputMode[0] = 9;
    info.targetExportMapping.fill(0xe4u);
    const std::vector<std::uint32_t> userData;
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {64, 0, userData, std::nullopt, info, std::nullopt, memory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void Draw(AgcDriver::VulkanDevice& device, Generated generated) {
    Pixels.fill(Unwritten);
    auto target = device.Target();
    const bool stereo = generated == Generated::StereoGeometry;
    if (!stereo) {
        target.fragmentShaderBarycentricEnabled = false;
        target.hostInterpolationFirst = false;
        target.fragmentBarycentricBuiltins = false;
    }
    const auto vertex = RecompileVertex(target, StereoExport);
    Require(ShaderRecompiler::StereoGeometryRoute(vertex, target, device.GeometryLimits()), "the stereo vertex program has no geometry route");
    Require(!ShaderRecompiler::StereoGeometryRoute(RecompileVertex(target, 1u << 21u), target, device.GeometryLimits()), "a vertex program without the stereo export has a geometry route");
    Require(!ShaderRecompiler::StereoGeometryRoute(RecompileVertex(target, StereoExport | CullDistanceExport, CullDistanceVertexCode), target, device.GeometryLimits()), "a vertex program that writes cull distances has a geometry route");
    const auto shared = ShaderRecompiler::SharedStereoGeometryShader(vertex, 1u, target, device.GeometryLimits());
    Require(shared != nullptr && shared->PipelineVariantId() != 0u && shared == ShaderRecompiler::SharedStereoGeometryShader(vertex, 1u, target, device.GeometryLimits()), "draws of one vertex program do not share a stereo geometry stage with a variant id");
    const auto vertexPush = static_cast<std::uint32_t>(vertex.pushConstants.size());
    const auto pixel = RecompilePixel(target, vertexPush, stereo ? std::span<const std::uint32_t>(PixelCode) : std::span<const std::uint32_t>(BarycentricPixelCode));
    Require(pixel.barycentricEmulation.active != stereo, "the pixel program does not take the expected barycentric route");
    std::vector<AgcDriver::Graphics::CompiledShader> shaders{{ShaderStage::Vertex, &vertex, 0}};
    ShaderRecompiler::RecompileResult geometry;
    ShaderRecompiler::BarycentricTessellationShaders patches;
    if (generated == Generated::BarycentricPatches) {
        patches = ShaderRecompiler::BuildBarycentricTessellationShaders(vertex, pixel, target, device.MaxFragmentInputComponents(), 0u);
        shaders.push_back({ShaderStage::TessellationControl, &patches.control, 0});
        shaders.push_back({ShaderStage::TessellationEvaluation, &patches.evaluation, 0});
    } else {
        geometry = stereo ? ShaderRecompiler::BuildStereoGeometryShader(vertex, 1u, target, device.GeometryLimits()) : ShaderRecompiler::BuildBarycentricGeometryShader(vertex, pixel, target, device.GeometryLimits());
        shaders.push_back({ShaderStage::Geometry, &geometry, 0});
    }
    shaders.push_back({ShaderStage::Fragment, &pixel, PixelPushOffset(vertexPush, target)});

    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 64u, 64u, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {Width, Height}, VK_FORMAT_R32G32B32A32_SFLOAT, sizeof(Pixels), 0xe4u, AgcDriver::Graphics::ColorTileMode::Linear, 16u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {Width, Height};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.negativeOneToOne = false;
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    state.blendConstants = {};
    state.stereoViewport = generated == Generated::BarycentricPatches ? 0u : 1u;
    const auto eye = [](float x) { return VkViewport{x, static_cast<float>(Height), Width / 2.0f, -static_cast<float>(Height), 0, 1}; };
    state.viewport = eye(0.0f);
    state.extraViewports.assign(AgcDriver::Graphics::MaxViewports - 1u, VkViewport{0, 0, 1, 1, 0, 1});
    state.extraViewports[0] = eye(Width / 2.0f);
    state.viewportScissors.assign(AgcDriver::Graphics::MaxViewports, VkRect2D{{0, 0}, {0, 0}});
    state.viewportScissors[0] = {{0, 0}, {Width / 2u, Height}};
    state.viewportScissors[1] = {{static_cast<std::int32_t>(Width / 2u), 0}, {Width / 2u, Height}};
    state.scissor = {{0, 0}, {Width, Height}};
    if (stereo) {
        auto last = state;
        last.provokingVertexMode = VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT;
        const auto constant = RecompilePixel(target, vertexPush, ConstantPixelCode);
        auto unobserved = shaders;
        unobserved.back().program = &constant;
        AgcDriver::Graphics::ValidateProvokingVertex(AgcDriver::Graphics::Context{}, last, unobserved);
    }
    device.Draw(state, {0, static_cast<std::uint32_t>(Vertices.size()), 0, 1, 0, false}, shaders);
    device.WaitIdle();

    constexpr std::uint32_t Quarter = Width / 4u;
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto actual = Pixels[(y * Width + x) * 4u];
            if (!stereo) {
                Require((actual != Unwritten) == (x < Quarter), "emulated barycentrics with a second eye: pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") is " + std::to_string(actual) + ", expected only the first eye");
                continue;
            }
            const bool drawn = x < Quarter || x >= 3u * Quarter;
            const float expected = drawn ? (static_cast<float>(x % Quarter) + 0.5f) / Quarter - 1.0f : Unwritten;
            Require(std::fabs(actual - expected) <= 1e-4f, "pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") is " + std::to_string(actual) + ", expected " + std::to_string(expected));
        }
    }
}

}

int main() {
    try {
        DecodeTests();
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto capabilities = device->Target().supportedCapabilities;
        if (!device->GeometryLimits().has_value() || std::ranges::find(capabilities, spv::CapabilityMultiViewport) == capabilities.end()) {
            std::puts("hardware stereo decode tests passed; draws skipped, the device has no geometryShader or multiViewport");
            return VulkanTestSkipped;
        }
        Draw(*device, Generated::StereoGeometry);
        Draw(*device, Generated::BarycentricGeometry);
        if (device->Target().tessellation.has_value()) Draw(*device, Generated::BarycentricPatches);
        else std::puts("barycentric patches skipped, the device lacks tessellationShader");
        std::puts("hardware stereo tests passed: one draw reaches both eyes' viewports with the second eye's X, and one with emulated barycentrics the first eye alone");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
