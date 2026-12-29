#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::RasterDepthClamp;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 16;
constexpr std::uint32_t WaveSize = 64;
constexpr std::byte Kept{0x40};
constexpr float SurfaceDepth = 0.5f;
constexpr float Bias = 1048576.0f;
alignas(256) std::array<std::byte, Width * Height * 4> Pixels{};
alignas(256) std::array<float, Width * Height> DepthMemory{};

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 4> PixelCode{
    0x7e0e02f2, 0xf800180f, 0x07070707, 0xbf810000,
};

constexpr std::array<std::array<float, 2>, 6> Corners{{
    {1.0f, 1.0f}, {1.0f, 15.0f}, {15.0f, 1.0f},
    {17.0f, 1.0f}, {31.0f, 1.0f}, {17.0f, 15.0f},
}};

alignas(256) std::array<std::array<float, 4>, Corners.size()> Vertices{};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t stride, std::uint32_t count) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), count, 0x01016facu};
}

struct StateTrace {
    PFN_vkCmdSetViewport viewport = nullptr;
    PFN_vkCmdSetScissor scissor = nullptr;
    std::uint32_t viewports = 0;
    std::uint32_t scissors = 0;
    AgcDriver::Graphics::DeviceFunctions functions;
};

StateTrace Trace;
bool Counting = false;

VKAPI_ATTR void VKAPI_CALL SetViewport(VkCommandBuffer commands, std::uint32_t first, std::uint32_t count, const VkViewport* viewports) {
    if (Counting) ++Trace.viewports;
    Trace.viewport(commands, first, count, viewports);
}

VKAPI_ATTR void VKAPI_CALL SetScissor(VkCommandBuffer commands, std::uint32_t first, std::uint32_t count, const VkRect2D* scissors) {
    if (Counting) ++Trace.scissors;
    Trace.scissor(commands, first, count, scissors);
}

AgcDriver::Graphics::Context TracedContext(const AgcDriver::VulkanDevice& device) {
    auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    Trace.viewport = reinterpret_cast<PFN_vkCmdSetViewport>(AgcDriver::Graphics::CommandThunk("vkCmdSetViewport", context.deviceProc(context.device, "vkCmdSetViewport"), context.device));
    Trace.scissor = reinterpret_cast<PFN_vkCmdSetScissor>(AgcDriver::Graphics::CommandThunk("vkCmdSetScissor", context.deviceProc(context.device, "vkCmdSetScissor"), context.device));
    Trace.functions = context.functions != nullptr ? *context.functions : AgcDriver::Graphics::DeviceFunctions{};
    Trace.functions.cmdSetViewport = SetViewport;
    Trace.functions.cmdSetScissor = SetScissor;
    Trace.viewports = 0;
    Trace.scissors = 0;
    context.functions = &Trace.functions;
    return context;
}

struct DepthCase {
    float z = SurfaceDepth;
    float viewportFar = 1.0f;
    VkCompareOp compare = VK_COMPARE_OP_LESS;
    bool clampBias = false;
    VkPolygonMode polygonMode = VK_POLYGON_MODE_FILL;
};

void CheckClampSelection() {
    AgcDriver::Graphics::Context context{};
    context.depthClamp = true;
    context.depthClipEnable = true;
    AgcDriver::Graphics::State state{};
    state.depthBias = true;
    state.viewport = {0, 0, 8, 8, 1.0f, 0.0f};
    state.extraViewports.push_back({0, 0, 8, 8, 0.25f, 0.75f});
    state.viewportScissors.assign(2, {{0, 0}, {8, 8}});
    AgcDriver::Registers registers;
    registers[0x003] = 0;
    registers[0x0b4] = 0;
    registers[0x0b5] = std::bit_cast<std::uint32_t>(1.0f);
    registers[0x0b6] = std::bit_cast<std::uint32_t>(0.25f);
    registers[0x0b7] = std::bit_cast<std::uint32_t>(0.75f);
    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    const auto check = [&](bool expected, const char* message) {
        AgcDriver::Graphics::ApplyNativeRasterDepthClamp(context, registers, state, pixel);
        Require((state.depthClamp == RasterDepthClamp::WithClip) == expected, message);
    };
    check(true, "each viewport has its own matching interval including reversed depth");
    registers[0x0b7] = std::bit_cast<std::uint32_t>(0.5f);
    check(false, "a different guest clamp in a live viewport needs a separate path");
    state.viewportScissors[1].extent.width = 0;
    check(true, "an empty scissor cannot contribute depth");
    registers[0x003] = 1u << 16u;
    check(false, "the guest explicitly disables viewport clamping");
    registers[0x003] = 0;
    pixel.depthExportEnable = true;
    check(false, "fragment depth exports keep their existing handling");
    pixel.depthExportEnable = false;
    context.depthClipEnable = false;
    check(false, "the host must support independent primitive clipping");
}

void Draw(AgcDriver::VulkanDevice& device, float frontBias, float backBias, DepthCase depth = {}) {
    Pixels.fill(Kept);
    for (std::size_t index = 0; index < Corners.size(); ++index) {
        Vertices[index] = {Corners[index][0] * 2.0f / Width - 1.0f, 1.0f - Corners[index][1] * 2.0f / Height, depth.z, 1.0f};
    }
    const auto target = device.Target();

    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto vertexBuffer = BufferDescriptor(Vertices.data(), 16u, static_cast<std::uint32_t>(Vertices.size()));
    std::copy(vertexBuffer.begin(), vertexBuffer.end(), vertexUserData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {WaveSize, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertex.useCache = false;
    const auto vertexResult = ShaderRecompiler::Recompile(vertex);
    const auto vertexPush = static_cast<std::uint32_t>(vertexResult.pushConstants.size());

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
        PixelPushLayout(vertexPush, target)
    };
    fragment.useCache = false;
    const auto pixelResult = ShaderRecompiler::Recompile(fragment);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertexResult, 0},
        {ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)}
    }};

    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, WaveSize, WaveSize, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {Width, Height}, VK_FORMAT_R8G8B8A8_UNORM, Pixels.size(), 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.depth = AgcDriver::Graphics::DepthTarget{reinterpret_cast<std::uintptr_t>(DepthMemory.data()), 0, {Width, Height}, VK_FORMAT_D32_SFLOAT, SurfaceDepth, 0};
    state.depthTest = true;
    state.depthWrite = false;
    state.depthCompare = depth.compare;
    state.polygonMode = depth.polygonMode;
    state.depthClamp = depth.clampBias ? RasterDepthClamp::WithClip : RasterDepthClamp::Disabled;
    state.depthBias = true;
    state.depthBiasConstant = frontBias;
    state.depthBiasPerFace = frontBias != backBias;
    state.backDepthBiasConstant = backBias;
    state.renderExtent = {Width, Height};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(Height), static_cast<float>(Width), -static_cast<float>(Height), 0, depth.viewportFar};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {Width, Height}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    state.blendConstants = {};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Vertices.size()), 0, 1, 0, false};
    const auto context = TracedContext(device);
    Counting = true;
    AgcDriver::Graphics::Draw(context, state, draw, shaders);
    device.WaitIdle();
    Counting = false;
    const std::uint32_t expected = state.depthBiasPerFace ? 2u : 1u;
    Require(Trace.viewports == expected && Trace.scissors == expected, "the synchronous draw set the viewport " + std::to_string(Trace.viewports) + " times and the scissor " + std::to_string(Trace.scissors) + " times, expected " + std::to_string(expected) + " since only recorded draws skip commands");
}

void Check(bool frontDrawn, bool backDrawn, std::string_view what) {
    for (const auto& [x, y, front] : std::array<std::tuple<std::uint32_t, std::uint32_t, bool>, 2>{{{4, 4, true}, {20, 4, false}}}) {
        const bool drawn = front ? frontDrawn : backDrawn;
        const auto expected = drawn ? std::byte{255} : Kept;
        const auto actual = Pixels[(y * Width + x) * 4u];
        Require(actual == expected, std::string(what) + ": the " + (front ? "front" : "back") + "-facing triangle at (" + std::to_string(x) + ", " + std::to_string(y) + ") is " + std::to_string(static_cast<unsigned>(actual)) + ", expected " + (drawn ? "drawn" : "depth-rejected"));
    }
}

class GuestBlock {
public:
    static constexpr std::size_t BlockBytes = 65536;

    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "cannot allocate a guest block");
        std::memset(block, 0, BlockBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(block, 0, MEM_RELEASE);
#else
        std::free(block);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* Data() const { return block; }
    std::uint64_t Address() const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block)); }

private:
    std::uint8_t* block = nullptr;
};

void DepthDrawRecipe(AgcDriver::VulkanDevice& device, bool perFace) {
    constexpr std::uint32_t TargetWidth = 128;
    constexpr std::uint32_t TargetHeight = 128;
    const AgcDriver::Graphics::ColorTargetLayout colorLayout(TargetWidth, TargetHeight, AgcDriver::Graphics::ColorTileMode::RenderTarget, 4);

    const GuestBlock guestVertices;
    const GuestBlock guestTarget;
    alignas(256) static std::array<float, TargetWidth * TargetHeight> RecipeDepthMemory{};
    alignas(256) static std::array<float, TargetWidth * TargetHeight> RecipeAlternateDepthMemory{};

    std::memset(guestTarget.Data(), static_cast<int>(Kept), GuestBlock::BlockBytes);
    RecipeDepthMemory.fill(1.0f);
    RecipeAlternateDepthMemory.fill(1.0f);

    auto* targetVertices = reinterpret_cast<std::array<float, 4>*>(guestVertices.Data());
    for (std::size_t index = 0; index < Corners.size(); ++index) {
        targetVertices[index] = {Corners[index][0] * 2.0f / TargetWidth - 1.0f, 1.0f - Corners[index][1] * 2.0f / TargetHeight, SurfaceDepth, 1.0f};
    }
    const auto target = device.Target();

    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto vertexBuffer = BufferDescriptor(targetVertices, 16u, static_cast<std::uint32_t>(Corners.size()));
    std::copy(vertexBuffer.begin(), vertexBuffer.end(), vertexUserData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {WaveSize, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertex.useCache = false;
    const auto vertexResult = ShaderRecompiler::Recompile(vertex);
    const auto vertexPush = static_cast<std::uint32_t>(vertexResult.pushConstants.size());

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
        PixelPushLayout(vertexPush, target)
    };
    fragment.useCache = false;
    const auto pixelResult = ShaderRecompiler::Recompile(fragment);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertexResult, 0},
        {ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)}
    }};

    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, WaveSize, WaveSize, std::nullopt, std::nullopt};
    state.color = {guestTarget.Address(), {TargetWidth, TargetHeight}, VK_FORMAT_R8G8B8A8_UNORM, colorLayout.Bytes(), 0xe4u, AgcDriver::Graphics::ColorTileMode::RenderTarget};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.depth = AgcDriver::Graphics::DepthTarget{reinterpret_cast<std::uintptr_t>(RecipeDepthMemory.data()), 0, {TargetWidth, TargetHeight}, VK_FORMAT_D32_SFLOAT, SurfaceDepth, 0};
    state.depthTest = true;
    state.depthWrite = false;
    state.depthCompare = VK_COMPARE_OP_LESS;
    state.depthBias = true;
    state.depthBiasConstant = -Bias;
    state.depthBiasPerFace = perFace;
    state.backDepthBiasConstant = perFace ? Bias : -Bias;
    state.renderExtent = {TargetWidth, TargetHeight};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(TargetHeight), static_cast<float>(TargetWidth), -static_cast<float>(TargetHeight), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {TargetWidth, TargetHeight}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    state.blendConstants = {};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Corners.size()), 0, 1, 0, false};

    std::shared_ptr<const AgcDriver::DrawRecipe> recipe;
    const auto context = TracedContext(device);
    Counting = true;
    AgcDriver::Graphics::Draw(context, state, draw, shaders, {}, &recipe);
    device.WaitIdle();
    Counting = false;
    const bool suppressing = std::getenv("APS5_NO_STATE_SUPPRESSION") == nullptr;
    const std::uint32_t expected = perFace && !suppressing ? 2u : 1u;
    Require(Trace.viewports == expected && Trace.scissors == expected, std::string("the recorded draw set the viewport ") + std::to_string(Trace.viewports) + " times and the scissor " + std::to_string(Trace.scissors) + " times, expected " + std::to_string(expected) + (perFace ? " for a draw of both faces " : " for a draw of one pass ") + (suppressing ? "with" : "without") + " state suppression");
    if (perFace) return;
    Require(recipe != nullptr, "a direct draw with depth target must produce a recipe");
    Require(recipe->hasDepth, "the recipe must record depth target presence");
    Require(recipe->targetViews.size() == 2, "the recipe must record color and depth views");

    const auto outcome = device.DrawFromRecipe(state, draw, shaders, {}, recipe);
    device.WaitIdle();
    Require(outcome == AgcDriver::RecipeOutcome::Recorded, "drawing with depth from recipe must record successfully");

    auto mutatedAddressState = state;
    mutatedAddressState.depth = AgcDriver::Graphics::DepthTarget{reinterpret_cast<std::uintptr_t>(RecipeAlternateDepthMemory.data()), 0, {TargetWidth, TargetHeight}, VK_FORMAT_D32_SFLOAT, SurfaceDepth, 0};
    const auto rejectedAddressOutcome = device.DrawFromRecipe(mutatedAddressState, draw, shaders, {}, recipe);
    Require(rejectedAddressOutcome == AgcDriver::RecipeOutcome::Rebuild, "a recipe with depth must be rejected when depth target address changes");

    auto removedDepthState = state;
    removedDepthState.depth.reset();
    const auto rejectedDepthOutcome = device.DrawFromRecipe(removedDepthState, draw, shaders, {}, recipe);
    Require(rejectedDepthOutcome == AgcDriver::RecipeOutcome::Rebuild, "a recipe with depth must be rejected when depth target is removed");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Draw(*device, -Bias, Bias);
        Check(true, false, "front faces pulled closer, back faces pushed away");
        Draw(*device, Bias, -Bias);
        Check(false, true, "front faces pushed away, back faces pulled closer");
        Draw(*device, -Bias, -Bias);
        Check(true, true, "both faces pulled closer");
        Draw(*device, -Bias, 0.0f);
        Check(true, false, "only front faces biased");
        CheckClampSelection();
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        for (const auto mode : {VK_POLYGON_MODE_LINE, VK_POLYGON_MODE_POINT}) {
            if (!context.fillModeNonSolid || (mode == VK_POLYGON_MODE_POINT && !context.maintenance5)) continue;
            DepthCase wireframe{.compare = VK_COMPARE_OP_ALWAYS, .polygonMode = mode};
            Draw(*device, 0.0f, 0.0f, wireframe);
            const auto edges = Pixels;
            Require(std::ranges::find(edges, std::byte{255}) != edges.end(), "wireframe reference drew no edges");
            Check(false, false, "wireframe interiors");
            wireframe.compare = VK_COMPARE_OP_LESS;
            Draw(*device, -Bias, -Bias, wireframe);
            Require(Pixels == edges, "negative depth bias did not expose the triangle edges");
            Draw(*device, Bias, Bias, wireframe);
            Require(std::ranges::all_of(Pixels, [](auto byte) { return byte == Kept; }), "positive depth bias did not reject the triangle edges");
        }
        if (context.depthClamp && context.depthClipEnable) {
            const float farBias = 134217728.0f;
            Draw(*device, farBias, farBias, {1.0f, SurfaceDepth, VK_COMPARE_OP_EQUAL, false});
            Check(false, false, "bias exceeds the viewport with clamping disabled");
            Draw(*device, farBias, farBias, {1.0f, SurfaceDepth, VK_COMPARE_OP_EQUAL, true});
            Check(true, true, "bias clamps to the viewport before the depth comparison");
            Draw(*device, farBias, farBias, {2.0f, SurfaceDepth, VK_COMPARE_OP_EQUAL, true});
            Check(false, false, "triangles beyond the far clip plane remain clipped");
            Draw(*device, farBias, farBias, {-1.0f, SurfaceDepth, VK_COMPARE_OP_EQUAL, true});
            Check(false, false, "triangles beyond the near clip plane remain clipped");
        }
        if (std::getenv("APS5_DRAW_TRANSITIONS") == nullptr) DepthDrawRecipe(*device, false);
        DepthDrawRecipe(*device, true);
        std::puts("per-face depth bias tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
