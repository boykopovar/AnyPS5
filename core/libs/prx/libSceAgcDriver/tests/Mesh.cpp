#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "Recompiler.hpp"
#include "MeshGeometryFixture.hpp"
#include "execution/VulkanTestDevice.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <new>
#include <span>
#include <string>
#include <tuple>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 192;
constexpr std::uint32_t Height = 128;
constexpr std::array<std::uint8_t, 4> Background{16, 24, 40, 255};
alignas(256) std::array<std::byte, Width * Height * 4> Pixels{};

constexpr auto& GeometryCode = AgcDriver::Test::MeshGeometryCode;

alignas(256) constexpr auto Wave32GeometryCode = [] {
    auto code = GeometryCode;
    code[10] = 0x04190a6bu;
    code[28] = 0x04250a02u;
    return code;
}();

alignas(256) constexpr std::array<std::uint32_t, 25> FastLaunchCode{
    0xd7650000, 0x000100c1, 0x7e000505, 0x93018300, 0x4a020001, 0xe0382000, 0x80020201, 0xe0382010,
    0x80020601, 0xb07c1003, 0xbf900009, 0xbf8c3f70, 0x7d880083, 0xbefe036a, 0xf80008cf, 0x05040302,
    0xf800020f, 0x09080706, 0x7d840080, 0xbefe036a, 0x7e1402ff, 0x00200400, 0xf8000941, 0x0000000a,
    0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 27> LineStripCode{
    0xd7650000, 0x000100c1, 0x7e000505, 0x93018300, 0x4a020001, 0xe0382000, 0x80020201, 0xe0382010,
    0x80020601, 0xb07c2003, 0xbf900009, 0xbf8c3f70, 0x7d880083, 0xbefe036a, 0xf80008cf, 0x05040302,
    0xf800020f, 0x09080706, 0x7d880082, 0xbefe036a, 0x161400ff, 0x00000401, 0x4a1414ff, 0x00000400,
    0xf8000941, 0x0000000a, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 7> PixelCode{
    0xc8020002, 0xc8060102, 0xc80a0202, 0xc80e0302, 0xf800180f, 0x03020100, 0xbf810000,
};

struct Vertex {
    std::array<float, 4> position;
    std::array<float, 4> color;
};

constexpr std::uint32_t Columns = 8;
constexpr std::uint32_t Rows = 5;
constexpr std::uint32_t Triangles = Columns * Rows;

std::array<std::uint8_t, 4> TriangleColor(std::uint32_t triangle) {
    return {static_cast<std::uint8_t>(40u + 29u * triangle), static_cast<std::uint8_t>(200u + 53u * triangle), static_cast<std::uint8_t>(triangle % 2u == 0u ? 60u : 200u), 255};
}

std::array<Vertex, 3> TriangleVertices(std::uint32_t triangle) {
    const float cellWidth = 2.0f / Columns;
    const float cellHeight = 2.0f / Rows;
    const float x = -1.0f + cellWidth * static_cast<float>(triangle % Columns);
    const float y = -1.0f + cellHeight * static_cast<float>(triangle / Columns);
    const auto color = TriangleColor(triangle);
    const std::array<float, 4> rgba{color[0] / 255.0f, color[1] / 255.0f, color[2] / 255.0f, 1.0f};
    return {{
        {{x + 0.1f * cellWidth, y + 0.1f * cellHeight, 0.5f, 1.0f}, rgba},
        {{x + 0.9f * cellWidth, y + 0.1f * cellHeight, 0.5f, 1.0f}, rgba},
        {{x + 0.5f * cellWidth, y + 0.9f * cellHeight, 0.5f, 1.0f}, rgba},
    }};
}

std::size_t CellPixel(std::uint32_t triangle) {
    const auto column = triangle % Columns;
    const auto row = triangle / Columns;
    const auto x = (column * Width + Width / 2u) / Columns;
    const auto y = Height - 1u - (row * Height + (Height * 4u) / 10u) / Rows;
    return (static_cast<std::size_t>(y) * Width + x) * 4u;
}

alignas(256) std::array<Vertex, 3 * Triangles> Scrambled{};
alignas(256) std::array<std::uint16_t, 3 * Triangles> Indices{};
alignas(256) std::array<std::uint16_t, 3 * Triangles + 1> OddIndices{};
alignas(256) std::array<Vertex, 3 * Triangles> Ordered{};
constexpr std::uint32_t WideFastLaunchSkipped = 65535;
alignas(256) std::array<Vertex, 3 * (WideFastLaunchSkipped + Triangles)> WideFastLaunch{};
alignas(256) std::array<Vertex, 2 * Columns + 2> Strip{};

constexpr std::uint32_t LineStrips = 4;
alignas(256) std::array<Vertex, 3 * LineStrips> LineStripVertices{};

std::uint32_t LineStripRow(std::uint32_t strip) {
    return 16u + 28u * strip;
}

constexpr std::uint32_t FanRim = 8;
constexpr float FanStep = 6.28318530718f / FanRim;
alignas(256) std::array<Vertex, FanRim + 1> Fan{};
alignas(256) std::array<Vertex, FanRim + 1> FanScrambled{};
alignas(256) std::array<std::uint16_t, FanRim + 1> FanIndices{};
alignas(256) std::array<std::uint16_t, FanRim + 2> FanRestart{};
alignas(256) std::array<Vertex, 4 * Columns> Quads{};
alignas(256) std::array<std::uint16_t, 5 * Columns> QuadStrips{};
alignas(256) std::array<std::uint32_t, 5 * Columns> QuadStrips32{};
alignas(256) std::array<std::uint16_t, 5 * Columns> QuadFans{};
alignas(256) std::array<std::uint32_t, 5 * Columns> QuadFans32{};

std::array<std::uint32_t, 4> VertexBufferDescriptor(const void* vertices, std::uint32_t count) {
    const auto address = reinterpret_cast<std::uintptr_t>(vertices);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (32u << 16u), count, 0x01016facu};
}

void ClearPixels() {
    for (std::size_t i = 0; i < Pixels.size(); i += 4) {
        for (std::size_t c = 0; c < 4; ++c) Pixels[i + c] = std::byte{Background[c]};
    }
}

bool PixelIs(std::size_t offset, const std::array<std::uint8_t, 4>& color) {
    for (std::size_t c = 0; c < 4; ++c) {
        if (std::to_integer<std::uint8_t>(Pixels[offset + c]) != color[c]) return false;
    }
    return true;
}

std::string PixelText(std::size_t offset) {
    char text[64];
    std::snprintf(text, sizeof(text), "(%u, %u, %u, %u)", std::to_integer<unsigned>(Pixels[offset]), std::to_integer<unsigned>(Pixels[offset + 1]), std::to_integer<unsigned>(Pixels[offset + 2]), std::to_integer<unsigned>(Pixels[offset + 3]));
    return text;
}

struct MeshDraw {
    ShaderRecompiler::MeshConfiguration mesh;
    AgcDriver::Pm4::DrawParameters draw;
    std::array<std::uint32_t, 4> vertexBuffer;
    std::uint32_t geometryPushBytes = ShaderRecompiler::MeshDrawPushOffsetBytes;
    bool restart = false;
    std::uint32_t waveSize = 64u;
    VkCullModeFlags cull = VK_CULL_MODE_NONE;
    std::span<const std::uint32_t> code = {};
    std::uint32_t stagesRegister = 0x20u;
    ShaderRecompiler::ShaderVertexStageInfo vertex{};
    const AgcDriver::Graphics::State* decoded = nullptr;
};

bool ReadsNumWorkgroups(std::span<const std::uint32_t> words) {
    constexpr std::uint32_t OpDecorate = 71;
    constexpr std::uint32_t OpAccessChain = 65;
    constexpr std::uint32_t OpLoad = 61;
    constexpr std::uint32_t DecorationBuiltIn = 11;
    constexpr std::uint32_t BuiltInNumWorkgroups = 24;
    std::uint32_t variable = 0;
    std::vector<std::uint32_t> pointers;
    for (std::size_t at = 5; at < words.size();) {
        const auto length = words[at] >> 16u;
        const auto opcode = words[at] & 0xffffu;
        if (length == 0 || at + length > words.size()) return false;
        if (opcode == OpDecorate && length == 4 && words[at + 2] == DecorationBuiltIn && words[at + 3] == BuiltInNumWorkgroups) variable = words[at + 1];
        if (opcode == OpAccessChain && length >= 4 && variable != 0 && words[at + 3] == variable) pointers.push_back(words[at + 2]);
        if (opcode == OpLoad && length >= 4 && variable != 0 && (words[at + 3] == variable || std::find(pointers.begin(), pointers.end(), words[at + 3]) != pointers.end())) return true;
        at += length;
    }
    return false;
}

void DrawMesh(AgcDriver::VulkanDevice& device, const MeshDraw& setup) {
    const auto target = device.Target();
    std::vector<std::uint32_t> userData(12, 0u);
    const auto index = AgcDriver::Graphics::MeshIndexBufferDescriptor(setup.draw);
    std::copy(index.begin(), index.end(), userData.begin() + ShaderRecompiler::MeshIndexBufferUserWord);
    std::copy(setup.vertexBuffer.begin(), setup.vertexBuffer.end(), userData.begin() + 8);
    const std::span<const std::uint32_t> code = !setup.code.empty() ? setup.code : setup.waveSize == 32u ? std::span<const std::uint32_t>(Wave32GeometryCode) : std::span<const std::uint32_t>(GeometryCode);
    const std::array<ShaderRecompiler::MemoryRegion, 1> geometryMemory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(std::span(code))}}};
    ShaderRecompiler::RecompileRequest geometry{
        {ShaderStage::Mesh, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {setup.waveSize, 0, userData, std::nullopt, std::nullopt, setup.vertex, geometryMemory},
        target,
        {0, 0, 0, setup.geometryPushBytes},
        ShaderRecompiler::GraphicsCompileContext{0, {}, setup.mesh, std::nullopt, {setup.draw.indexAddress, setup.draw.indexCount, setup.draw.indexSize, setup.draw.instanceCount}}
    };
    const auto meshResult = ShaderRecompiler::Recompile(geometry);
    Require(ReadsNumWorkgroups(meshResult.spirv.Words()), "the mesh program does not read NumWorkgroups, so RADV can keep a previous vertex pipeline's user SGPR count for its dispatch");
    const auto meshPush = static_cast<std::uint32_t>(meshResult.pushConstants.size());
    Require((meshPush == 0) == (setup.geometryPushBytes == 0), "the geometry program's push data does not follow its layout");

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
    const auto pixelResult = ShaderRecompiler::Recompile(fragment);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Mesh, &meshResult, 0},
        {ShaderStage::Fragment, &pixelResult, PixelPushOffset(meshPush, target)}
    }};

    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Geometry, setup.stagesRegister, setup.waveSize, 64, setup.mesh, std::nullopt};
    state.pointSize = setup.vertex.pointSize;
    state.pointSizeMin = setup.vertex.pointSizeMin;
    state.pointSizeMax = setup.vertex.pointSizeMax;
    state.paClVsOutCntl = setup.vertex.paClVsOutCntl;
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {Width, Height}, VK_FORMAT_R8G8B8A8_UNORM, Pixels.size(), 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {Width, Height};
    state.topology = setup.mesh.inputPrimitive == 6u ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP : setup.mesh.inputPrimitive == 5u ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.primitiveRestart = setup.restart;
    if (setup.decoded != nullptr) {
        state.stages = setup.decoded->stages;
        state.topology = setup.decoded->topology;
        state.primitiveRestart = setup.decoded->primitiveRestart;
        state.rectList = setup.decoded->rectList;
    }
    state.viewport = {0, static_cast<float>(Height), static_cast<float>(Width), -static_cast<float>(Height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {Width, Height}};
    state.cullMode = setup.cull;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    state.blendConstants = {};
    device.Draw(state, setup.draw, shaders);
    device.WaitIdle();
}

constexpr ShaderRecompiler::MeshConfiguration SmallSubgroup{4u, 4u, 12u, 12u, 4u, 64u, 1024u, 0u, 4u};
constexpr ShaderRecompiler::MeshConfiguration WideSubgroup{4u, 32u, 96u, 96u, 32u, 128u, 2048u, 0u, 4u};
constexpr ShaderRecompiler::MeshConfiguration FastLaunchSubgroup{1u, 1u, 1u, 3u, 1u, 32u, 128u, 0u, 4u};
AgcDriver::Graphics::State DecodeRectListState(std::uint32_t primitivesPerGroup, std::uint32_t verticesPerGroup) {
    AgcDriver::QueueState queue;
    queue.userConfig[0x242] = 17;
    queue.userConfig[0x25b] = (verticesPerGroup << 9u) | primitivesPerGroup;
    queue.context = {
        {0x2d5, 0x2030}, {0x1ff, verticesPerGroup}, {0x2ce, 3}, {0x29b, 2}, {0x2ab, 4},
        {0x1b3, 2}, {0x1b4, 2}, {0x1b6, 0}, {0x1b8, 0}, {0x207, 0}, {0x200, 0}, {0x203, 0x800},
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
        {0x94, 0x80000000}, {0x95, 0x40040},
        {0x3, 0}, {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)},
        {0x10f, std::bit_cast<std::uint32_t>(32.0f)}, {0x110, std::bit_cast<std::uint32_t>(32.0f)},
        {0x111, std::bit_cast<std::uint32_t>(-2.0f)}, {0x112, std::bit_cast<std::uint32_t>(2.0f)},
        {0x113, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0}
    };
    const auto address = reinterpret_cast<std::uintptr_t>(Pixels.data());
    queue.context[0x318] = static_cast<std::uint32_t>(address >> 8u);
    queue.context[0x390] = static_cast<std::uint32_t>(address >> 40u);
    queue.shader[0x008] = 0x100;
    queue.shader[0x009] = 0;
    queue.shader[0x8b] = (8u << 19u) | (3u << 16u);
    return AgcDriver::Graphics::DecodeState(queue);
}

std::size_t FanPixel(float angle, float radius) {
    const auto x = static_cast<std::uint32_t>((radius * std::cos(angle) + 1.0f) * 0.5f * Width);
    const auto y = static_cast<std::uint32_t>(Height - (radius * std::sin(angle) + 1.0f) * 0.5f * Height);
    return (static_cast<std::size_t>(y) * Width + x) * 4u;
}

void CheckFan(const char* what) {
    for (std::uint32_t triangle = 0; triangle + 1u < FanRim; ++triangle) {
        const auto offset = FanPixel((static_cast<float>(triangle) + 0.5f) * FanStep, 0.5f);
        Require(PixelIs(offset, TriangleColor(triangle + 1u)), std::string(what) + ": fan triangle " + std::to_string(triangle) + " was not rendered in its first vertex's color, pixel " + PixelText(offset));
    }
    Require(PixelIs(FanPixel((static_cast<float>(FanRim) - 0.5f) * FanStep, 0.5f), Background), std::string(what) + ": the fan was closed");
    Require(PixelIs(0, Background) && PixelIs(Pixels.size() - 4u, Background), std::string(what) + ": the corners changed");
}

std::size_t QuadPixel(std::uint32_t quad, float across) {
    const auto x = static_cast<std::uint32_t>((static_cast<float>(quad) + across * 0.8f) * Width / Columns);
    return (static_cast<std::size_t>(Height * 3u / 4u) * Width + x) * 4u;
}

void CheckQuads(const char* what, std::uint32_t first, std::uint32_t count) {
    for (std::uint32_t quad = 0; quad < Columns; ++quad) {
        const bool drawn = quad >= first && quad < first + count;
        for (const float across : {0.25f, 0.75f}) {
            const auto offset = QuadPixel(quad, across);
            Require(PixelIs(offset, drawn ? TriangleColor(quad) : Background), std::string(what) + ": quad " + std::to_string(quad) + (across < 0.5f ? " left" : " right") + " half pixel " + PixelText(offset));
        }
        const auto gap = QuadPixel(quad, 1.12f);
        Require(PixelIs(gap, Background), std::string(what) + ": a triangle crossed the restart after quad " + std::to_string(quad) + ", pixel " + PixelText(gap));
    }
    Require(PixelIs((static_cast<std::size_t>(Height / 4u) * Width + Width / 2u) * 4u, Background), std::string(what) + ": the upper half changed");
}

void CheckTriangles(const char* what) {
    for (std::uint32_t triangle = 0; triangle < Triangles; ++triangle) {
        const auto offset = CellPixel(triangle);
        Require(PixelIs(offset, TriangleColor(triangle)), std::string(what) + ": triangle " + std::to_string(triangle) + " was not rendered in its color, pixel " + PixelText(offset));
    }
    Require(PixelIs(0, Background) && PixelIs(Pixels.size() - 4u, Background), std::string(what) + ": the corners changed");
}

}

int main() {
    try {
#ifdef _WIN32
        _putenv_s("ANYPS5_NO_SHADER_CACHE", "1");
#else
        setenv("ANYPS5_NO_SHADER_CACHE", "1", 1);
#endif
        for (std::uint32_t triangle = 0; triangle < Triangles; ++triangle) {
            const auto vertices = TriangleVertices(triangle);
            for (std::uint32_t k = 0; k < 3; ++k) {
                Ordered[3 * triangle + k] = vertices[k];
                const auto slot = 3 * (Triangles - 1 - triangle) + (k + 1) % 3;
                Scrambled[slot] = vertices[k];
                Indices[3 * triangle + k] = static_cast<std::uint16_t>(slot);
                OddIndices[3 * triangle + k + 1] = static_cast<std::uint16_t>(slot);
            }
        }
        const std::array<float, 4> stripColor{128.0f / 255.0f, 1.0f, 64.0f / 255.0f, 1.0f};
        for (std::uint32_t i = 0; i < Strip.size(); ++i) {
            const float x = -1.0f + 2.0f * static_cast<float>(i / 2u) / Columns;
            const float y = i % 2u == 0u ? -1.0f : 0.0f;
            Strip[i] = {{x, y, 0.5f, 1.0f}, stripColor};
        }
        for (std::uint32_t strip = 0; strip < LineStrips; ++strip) {
            const auto color = TriangleColor(strip);
            const std::array<float, 4> rgba{color[0] / 255.0f, color[1] / 255.0f, color[2] / 255.0f, 1.0f};
            const float top = 1.0f - (static_cast<float>(LineStripRow(strip)) + 0.5f) / (Height / 2.0f);
            const float bottom = top - 20.0f / (Height / 2.0f);
            const float left = 24.5f / (Width / 2.0f) - 1.0f;
            const float right = 168.5f / (Width / 2.0f) - 1.0f;
            LineStripVertices[3 * strip] = {{left, top, 0.5f, 1.0f}, rgba};
            LineStripVertices[3 * strip + 1] = {{right, top, 0.5f, 1.0f}, rgba};
            LineStripVertices[3 * strip + 2] = {{right, bottom, 0.5f, 1.0f}, rgba};
        }
        Fan[0] = {{0.0f, 0.0f, 0.5f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}};
        for (std::uint32_t k = 1; k <= FanRim; ++k) {
            const auto color = TriangleColor(k);
            const float angle = static_cast<float>(k - 1u) * FanStep;
            Fan[k] = {{0.9f * std::cos(angle), 0.9f * std::sin(angle), 0.5f, 1.0f}, {color[0] / 255.0f, color[1] / 255.0f, color[2] / 255.0f, 1.0f}};
        }
        for (std::uint32_t k = 0; k <= FanRim; ++k) {
            FanScrambled[FanRim - k] = Fan[k];
            FanIndices[k] = static_cast<std::uint16_t>(FanRim - k);
            FanRestart[k] = FanIndices[k];
        }
        FanRestart[FanRim + 1] = 0xffffu;
        for (std::uint32_t quad = 0; quad < Columns; ++quad) {
            const auto color = TriangleColor(quad);
            const std::array<float, 4> rgba{color[0] / 255.0f, color[1] / 255.0f, color[2] / 255.0f, 1.0f};
            const float left = -1.0f + 2.0f * static_cast<float>(quad) / Columns;
            const float right = left + 1.6f / Columns;
            Quads[4 * quad] = {{left, -1.0f, 0.5f, 1.0f}, rgba};
            Quads[4 * quad + 1] = {{left, 0.0f, 0.5f, 1.0f}, rgba};
            Quads[4 * quad + 2] = {{right, -1.0f, 0.5f, 1.0f}, rgba};
            Quads[4 * quad + 3] = {{right, 0.0f, 0.5f, 1.0f}, rgba};
            for (std::uint32_t k = 0; k < 4; ++k) {
                QuadStrips[5 * quad + k] = static_cast<std::uint16_t>(4 * quad + k);
                QuadStrips32[5 * quad + k] = 4 * quad + k;
            }
            QuadStrips[5 * quad + 4] = 0xffffu;
            QuadStrips32[5 * quad + 4] = 0xffffffffu;
            constexpr std::array<std::uint32_t, 4> fanOrder{0u, 1u, 3u, 2u};
            for (std::uint32_t k = 0; k < 4; ++k) {
                QuadFans[5 * quad + k] = static_cast<std::uint16_t>(4 * quad + fanOrder[k]);
                QuadFans32[5 * quad + k] = 4 * quad + fanOrder[k];
            }
            QuadFans[5 * quad + 4] = 0xffffu;
            QuadFans32[5 * quad + 4] = 0xffffffffu;
        }

        const auto testDevice = OpenVulkanTestDevice();
        if (!testDevice) return VulkanTestSkipped;
        auto& device = *testDevice;
        const auto target = device.Target();
        if (!target.mesh.has_value()) {
            std::puts("skipped, the device has no VK_EXT_mesh_shader");
            return VulkanTestSkipped;
        }

        for (const auto& [name, subgroup] : {std::pair{"one-wave subgroups", SmallSubgroup}, std::pair{"two-wave subgroups", WideSubgroup}}) {
            ClearPixels();
            DrawMesh(device, {subgroup, {reinterpret_cast<std::uintptr_t>(Indices.data()), static_cast<std::uint32_t>(Indices.size()), 2, 1, 0, true}, VertexBufferDescriptor(Scrambled.data(), static_cast<std::uint32_t>(Scrambled.size()))});
            CheckTriangles((std::string("indexed triangle list, ") + name).c_str());

            ClearPixels();
            DrawMesh(device, {subgroup, {reinterpret_cast<std::uintptr_t>(OddIndices.data() + 1), static_cast<std::uint32_t>(Indices.size()), 2, 1, 0, true}, VertexBufferDescriptor(Scrambled.data(), static_cast<std::uint32_t>(Scrambled.size()))});
            CheckTriangles((std::string("indexed triangle list from an odd 16-bit index, ") + name).c_str());

            ClearPixels();
            DrawMesh(device, {subgroup, {0, static_cast<std::uint32_t>(Ordered.size()), 0, 1, 0, false}, VertexBufferDescriptor(Ordered.data(), static_cast<std::uint32_t>(Ordered.size()))});
            CheckTriangles((std::string("non-indexed triangle list, ") + name).c_str());
        }

        auto wave32Subgroup = SmallSubgroup;
        wave32Subgroup.threadsPerGroup = 32u;
        for (const auto& subgroup : {wave32Subgroup, SmallSubgroup, WideSubgroup}) {
            ClearPixels();
            DrawMesh(device, {subgroup, {reinterpret_cast<std::uintptr_t>(Indices.data()), static_cast<std::uint32_t>(Indices.size()), 2, 1, 0, true}, VertexBufferDescriptor(Scrambled.data(), static_cast<std::uint32_t>(Scrambled.size())), ShaderRecompiler::MeshDrawPushOffsetBytes, false, 32u});
            CheckTriangles("indexed wave32 triangle list");
            ClearPixels();
            DrawMesh(device, {subgroup, {0, static_cast<std::uint32_t>(Ordered.size()), 0, 1, 0, false}, VertexBufferDescriptor(Ordered.data(), static_cast<std::uint32_t>(Ordered.size())), ShaderRecompiler::MeshDrawPushOffsetBytes, false, 32u});
            CheckTriangles("non-indexed wave32 triangle list");
        }

        for (const auto& [name, primitivesPerGroup, verticesPerGroup] : {std::tuple{"one subgroup", 4u, 12u}, std::tuple{"one rectangle per subgroup", 1u, 3u}}) {
            const auto decoded = DecodeRectListState(primitivesPerGroup, verticesPerGroup);
            Require(decoded.stages.mesh.has_value() && decoded.stages.mesh->primitivesPerGroup == primitivesPerGroup, std::string("rect list geometry draw, ") + name + ": the decoded subgroup changed");
            ClearPixels();
            DrawMesh(device, {*decoded.stages.mesh, {reinterpret_cast<std::uintptr_t>(Indices.data()), 6u, 2, 1, 0, true}, VertexBufferDescriptor(Scrambled.data(), static_cast<std::uint32_t>(Scrambled.size())), ShaderRecompiler::MeshDrawPushOffsetBytes, false, 64u, VK_CULL_MODE_NONE, {}, decoded.stages.registerValue, {}, &decoded});
            for (std::uint32_t triangle = 0; triangle < Triangles; ++triangle) {
                const auto offset = CellPixel(triangle);
                Require(PixelIs(offset, triangle < 2u ? TriangleColor(triangle) : Background), std::string("indexed rect list of two rectangles, ") + name + ": triangle " + std::to_string(triangle) + " pixel " + PixelText(offset));
            }
        }

        ClearPixels();
        DrawMesh(device, {FastLaunchSubgroup, {0, Triangles, 0, 1, 0, false}, VertexBufferDescriptor(Ordered.data(), static_cast<std::uint32_t>(Ordered.size())), ShaderRecompiler::MeshDrawPushOffsetBytes, false, 32u, VK_CULL_MODE_NONE, FastLaunchCode, 0x482030u});
        CheckTriangles("fast-launch subgroups");
        ClearPixels();
        DrawMesh(device, {FastLaunchSubgroup, {0, Triangles / 2u, 0, 1, 0, false, Triangles / 4u}, VertexBufferDescriptor(Ordered.data(), static_cast<std::uint32_t>(Ordered.size())), ShaderRecompiler::MeshDrawPushOffsetBytes, false, 32u, VK_CULL_MODE_NONE, FastLaunchCode, 0x482030u});
        for (std::uint32_t triangle = 0; triangle < Triangles; ++triangle) {
            const bool drawn = triangle >= Triangles / 4u && triangle < Triangles / 4u + Triangles / 2u;
            Require(PixelIs(CellPixel(triangle), drawn ? TriangleColor(triangle) : Background), "fast-launch subgroups from a start vertex: triangle " + std::to_string(triangle) + " pixel " + PixelText(CellPixel(triangle)));
        }
        std::copy(Ordered.begin(), Ordered.end(), WideFastLaunch.begin() + 3u * WideFastLaunchSkipped);
        ClearPixels();
        DrawMesh(device, {FastLaunchSubgroup, {0, WideFastLaunchSkipped + Triangles, 0, 1, 0, false}, VertexBufferDescriptor(WideFastLaunch.data(), static_cast<std::uint32_t>(WideFastLaunch.size())), ShaderRecompiler::MeshDrawPushOffsetBytes, false, 32u, VK_CULL_MODE_NONE, FastLaunchCode, 0x482030u});
        CheckTriangles("fast-launch draw of 65,575 one-primitive groups");
        bool fastLaunchIndexedRefused = false;
        try {
            DrawMesh(device, {FastLaunchSubgroup, {reinterpret_cast<std::uintptr_t>(Indices.data()), Triangles, 2, 1, 0, true}, VertexBufferDescriptor(Ordered.data(), static_cast<std::uint32_t>(Ordered.size())), ShaderRecompiler::MeshDrawPushOffsetBytes, false, 32u, VK_CULL_MODE_NONE, FastLaunchCode, 0x482030u});
        } catch (const std::runtime_error& error) {
            fastLaunchIndexedRefused = std::string(error.what()).find("indexed fast-launch draws are unsupported") != std::string::npos;
            if (!fastLaunchIndexedRefused) throw;
        }
        Require(fastLaunchIndexedRefused, "an indexed fast-launch draw was drawn");

        for (const bool indexed : {true, false}) {
            ClearPixels();
            DrawMesh(device, {SmallSubgroup, {indexed ? reinterpret_cast<std::uintptr_t>(Indices.data()) : 0u, 2u, indexed ? 2u : 0u, 1, 0, indexed}, VertexBufferDescriptor(indexed ? Scrambled.data() : Ordered.data(), static_cast<std::uint32_t>(Ordered.size()))});
            for (std::uint32_t triangle = 0; triangle < Triangles; ++triangle) {
                Require(PixelIs(CellPixel(triangle), Background), std::string(indexed ? "indexed" : "non-indexed") + " triangle-list draw of two vertices drew triangle " + std::to_string(triangle) + ", pixel " + PixelText(CellPixel(triangle)));
            }
        }

        ClearPixels();
        auto pointSubgroup = SmallSubgroup;
        pointSubgroup.outputPrimitiveSize = 1u;
        for (const auto pointWave : {32u, 64u}) {
            ClearPixels();
            DrawMesh(device, {pointSubgroup, {0, static_cast<std::uint32_t>(Ordered.size()), 0, 1, 0, false}, VertexBufferDescriptor(Ordered.data(), static_cast<std::uint32_t>(Ordered.size())), ShaderRecompiler::MeshDrawPushOffsetBytes, false, pointWave});
            for (std::uint32_t triangle = 0; triangle < Triangles; ++triangle) {
                const auto& position = Ordered[3u * triangle].position;
                const auto x = static_cast<std::uint32_t>((position[0] + 1.0f) * 0.5f * Width);
                const auto y = static_cast<std::uint32_t>((1.0f - position[1]) * 0.5f * Height);
                const auto offset = (static_cast<std::size_t>(y) * Width + x) * 4u;
                Require(PixelIs(offset, TriangleColor(triangle)), "mesh point missing at first exported index for primitive " + std::to_string(triangle));
                Require(PixelIs(CellPixel(triangle), Background), "mesh point output filled the interior of its packed triangle");
            }
        }

        for (const auto pointWave : {32u, 64u}) {
            for (const auto size : {3.0f, 4.0f}) {
                ClearPixels();
                MeshDraw points{pointSubgroup, {0, static_cast<std::uint32_t>(Ordered.size()), 0, 1, 0, false}, VertexBufferDescriptor(Ordered.data(), static_cast<std::uint32_t>(Ordered.size()))};
                points.waveSize = pointWave;
                points.vertex.pointSize = size;
                DrawMesh(device, points);
                for (std::uint32_t primitive = 0; primitive < Triangles; ++primitive) {
                    std::uint32_t covered = 0;
                    for (std::size_t pixel = 0; pixel < Pixels.size(); pixel += 4u) covered += PixelIs(pixel, TriangleColor(primitive));
                    Require(covered == static_cast<std::uint32_t>(size * size), "mesh point did not cover its register-sized square");
                }
            }
            for (const auto exportedSize : {6.0f, -3.0f}) {
                ClearPixels();
                const auto& baseCode = pointWave == 32u ? Wave32GeometryCode : GeometryCode;
                std::array<std::uint32_t, GeometryCode.size() + 4u> sizedCode{};
                std::copy_n(baseCode.begin(), 101u, sizedCode.begin());
                sizedCode[92] = 0xbf88000eu;
                sizedCode[99] = 0xf80000cfu;
                sizedCode[101] = 0x7e6802ffu;
                sizedCode[102] = std::bit_cast<std::uint32_t>(exportedSize);
                sizedCode[103] = 0xf80008d1u;
                sizedCode[104] = 0x00000034u;
                std::copy(baseCode.begin() + 101u, baseCode.end(), sizedCode.begin() + 105u);
                MeshDraw exported{pointSubgroup, {0, static_cast<std::uint32_t>(Ordered.size()), 0, 1, 0, false}, VertexBufferDescriptor(Ordered.data(), static_cast<std::uint32_t>(Ordered.size()))};
                exported.waveSize = pointWave;
                exported.code = sizedCode;
                exported.vertex.paClVsOutCntl = (1u << 16u) | (1u << 21u);
                exported.vertex.pointSizeMin = 3.0f;
                exported.vertex.pointSizeMax = 4.0f;
                DrawMesh(device, exported);
                for (std::uint32_t primitive = 0; primitive < Triangles; ++primitive) {
                    std::uint32_t covered = 0;
                    for (std::size_t pixel = 0; pixel < Pixels.size(); pixel += 4u) covered += PixelIs(pixel, TriangleColor(primitive));
                    const auto side = exportedSize < 3.0f ? 3u : 4u;
                    Require(covered == side * side, "mesh point ignored its exported size or clamp");
                }
            }
        }

        ClearPixels();
        auto lineSubgroup = FastLaunchSubgroup;
        lineSubgroup.maxPrimitives = 2u;
        lineSubgroup.outputPrimitiveSize = 2u;
        DrawMesh(device, {lineSubgroup, {0, LineStrips, 0, 1, 0, false}, VertexBufferDescriptor(LineStripVertices.data(), static_cast<std::uint32_t>(LineStripVertices.size())), ShaderRecompiler::MeshDrawPushOffsetBytes, false, 32u, VK_CULL_MODE_NONE, LineStripCode, 0x482030u});
        const auto linePixel = [](std::uint32_t x, std::uint32_t y) { return (static_cast<std::size_t>(y) * Width + x) * 4u; };
        for (std::uint32_t strip = 0; strip < LineStrips; ++strip) {
            const auto row = LineStripRow(strip);
            const auto color = TriangleColor(strip);
            const auto where = "line strip " + std::to_string(strip) + ": ";
            for (std::uint32_t x = 32; x <= 160; x += 8) Require(PixelIs(linePixel(x, row), color), where + "horizontal line pixel (" + std::to_string(x) + ", " + std::to_string(row) + ") is " + PixelText(linePixel(x, row)));
            for (std::uint32_t y = row + 4u; y <= row + 16u; y += 4) Require(PixelIs(linePixel(168, y), color), where + "vertical line pixel (168, " + std::to_string(y) + ") is " + PixelText(linePixel(168, y)));
            for (const auto& [x, y, what] : {std::tuple{96u, row - 3u, "above the horizontal line"}, std::tuple{96u, row + 3u, "below the horizontal line"}, std::tuple{150u, row + 5u, "inside the triangle of the strip's three vertices"}, std::tuple{96u, row + 10u, "on the edge closing the strip"}, std::tuple{96u, row + 24u, "between this strip and the next"}, std::tuple{8u, row, "left of the strip"}, std::tuple{184u, row + 10u, "right of the strip"}}) {
                Require(PixelIs(linePixel(x, y), Background), where + "pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") " + what + " is " + PixelText(linePixel(x, y)));
            }
        }
        Require(PixelIs(0, Background) && PixelIs(Pixels.size() - 4u, Background), "line strips: the corners changed");

        constexpr std::size_t recordBlockBytes = 65536;
        auto* record = static_cast<std::uint32_t*>(::operator new(recordBlockBytes, std::align_val_t{65536}));
        {
            GuestAllocations::Mutation mutation;
            mutation.Add(record, recordBlockBytes, true, true, true);
        }
        const auto drawIndirect = [&](std::uint32_t count, std::uint32_t instances, std::uint32_t first) {
            const std::array<std::uint32_t, 5> words{count, instances, first, 0u, 0u};
            std::copy(words.begin(), words.end(), record);
            AgcDriver::Pm4::DrawParameters draw{reinterpret_cast<std::uintptr_t>(Indices.data()), static_cast<std::uint32_t>(Indices.size()), 2, 1, 0, true};
            draw.indirect = AgcDriver::Pm4::DrawParameters::IndirectDraw{reinterpret_cast<std::uintptr_t>(record), 0x25u, 20u, 20u, 1u, false, 0u, 0x280u, 0x280u, 0x280u, false, 0u};
            ClearPixels();
            DrawMesh(device, {WideSubgroup, draw, VertexBufferDescriptor(Scrambled.data(), static_cast<std::uint32_t>(Scrambled.size()))});
        };
        drawIndirect(static_cast<std::uint32_t>(Indices.size()), 1, 0);
        CheckTriangles("indirect indexed triangle list");
        drawIndirect(3u * 10u, 1, 3u * 5u);
        for (std::uint32_t triangle = 0; triangle < Triangles; ++triangle) {
            const auto offset = CellPixel(triangle);
            const bool drawn = triangle >= 5u && triangle < 15u;
            Require(drawn ? PixelIs(offset, TriangleColor(triangle)) : PixelIs(offset, Background), "indirect index range: triangle " + std::to_string(triangle) + " pixel " + PixelText(offset));
        }
        drawIndirect(1000u, 1, 3u * (Triangles - 2u));
        for (std::uint32_t triangle = 0; triangle < Triangles; ++triangle) {
            const auto offset = CellPixel(triangle);
            Require(triangle >= Triangles - 2u ? PixelIs(offset, TriangleColor(triangle)) : PixelIs(offset, Background), "indirect index count past the buffer: triangle " + std::to_string(triangle) + " pixel " + PixelText(offset));
        }
        for (const auto& [count, instances, first] : {std::array<std::uint32_t, 3>{static_cast<std::uint32_t>(Indices.size()), 0u, 0u}, std::array<std::uint32_t, 3>{0u, 1u, 0u}, std::array<std::uint32_t, 3>{3u, 1u, static_cast<std::uint32_t>(Indices.size())}}) {
            drawIndirect(count, instances, first);
            for (std::uint32_t triangle = 0; triangle < Triangles; ++triangle) Require(PixelIs(CellPixel(triangle), Background), "an empty indirect record drew triangle " + std::to_string(triangle));
        }
        const auto drawIndirectAuto = [&](std::uint32_t count, std::uint32_t instances, std::uint32_t first, std::uint32_t base) {
            const std::array<std::uint32_t, 4> words{count, instances, first, 0u};
            std::copy(words.begin(), words.end(), record);
            AgcDriver::Pm4::DrawParameters draw{0, 0, 0, 1, 0, false};
            draw.firstVertex = base;
            draw.indirect = AgcDriver::Pm4::DrawParameters::IndirectDraw{reinterpret_cast<std::uintptr_t>(record), 0x24u, 16u, 16u, 1u, false, 0u, 0x280u, 0x280u, 0x280u, false, base};
            draw.indirect->vertexConstant = base;
            ClearPixels();
            DrawMesh(device, {WideSubgroup, draw, VertexBufferDescriptor(Ordered.data(), static_cast<std::uint32_t>(Ordered.size()))});
        };
        const auto checkRange = [&](std::uint32_t from, std::uint32_t to, const std::string& name) {
            for (std::uint32_t triangle = 0; triangle < Triangles; ++triangle) {
                const auto offset = CellPixel(triangle);
                const bool drawn = triangle >= from && triangle < to;
                Require(drawn ? PixelIs(offset, TriangleColor(triangle)) : PixelIs(offset, Background), name + ": triangle " + std::to_string(triangle) + " pixel " + PixelText(offset));
            }
        };
        drawIndirectAuto(static_cast<std::uint32_t>(Ordered.size()), 1, 0, 0);
        CheckTriangles("indirect non-indexed triangle list");
        drawIndirectAuto(3u * 10u, 1, 0, 0);
        checkRange(0, 10, "indirect non-indexed vertex count");
        drawIndirectAuto(static_cast<std::uint32_t>(Ordered.size()), 1, 0xfffffff0u, 0);
        CheckTriangles("indirect non-indexed record start vertex ignored");
        drawIndirectAuto(3u * 10u, 1, 0, 3u * 5u);
        checkRange(5, 15, "indirect non-indexed GE_INDX_OFFSET");
        for (const auto& [count, instances] : {std::array<std::uint32_t, 2>{static_cast<std::uint32_t>(Ordered.size()), 0u}, std::array<std::uint32_t, 2>{0u, 1u}, std::array<std::uint32_t, 2>{2u, 1u}}) {
            drawIndirectAuto(count, instances, 0, 0);
            for (std::uint32_t triangle = 0; triangle < Triangles; ++triangle) Require(PixelIs(CellPixel(triangle), Background), "an empty non-indexed indirect record drew triangle " + std::to_string(triangle));
        }
        const std::array<std::uint32_t, 4> wideFastLaunchWords{WideFastLaunchSkipped + Triangles, 1u, 0u, 0u};
        std::copy(wideFastLaunchWords.begin(), wideFastLaunchWords.end(), record);
        AgcDriver::Pm4::DrawParameters wideFastLaunchDraw{0, 0, 0, 1, 0, false};
        wideFastLaunchDraw.indirect = AgcDriver::Pm4::DrawParameters::IndirectDraw{reinterpret_cast<std::uintptr_t>(record), 0x24u, 16u, 16u, 1u, false, 0u, 0x280u, 0x280u, 0x280u, false, 0u};
        ClearPixels();
        DrawMesh(device, {FastLaunchSubgroup, wideFastLaunchDraw, VertexBufferDescriptor(WideFastLaunch.data(), static_cast<std::uint32_t>(WideFastLaunch.size())), ShaderRecompiler::MeshDrawPushOffsetBytes, false, 32u, VK_CULL_MODE_NONE, FastLaunchCode, 0x482030u});
        CheckTriangles("indirect fast-launch draw of 65,575 one-primitive groups");

        alignas(4) static std::array<std::uint16_t, Indices.size() + 6u> oddList{};
        alignas(4) static std::array<std::uint16_t, Indices.size() + 6u> evenList{};
        std::size_t listEnd = 1;
        for (std::uint32_t triangle = 0; triangle < Triangles; ++triangle) {
            const std::uint32_t unfinished = triangle == 5u ? 1u : triangle == 11u ? 2u : 0u;
            for (std::uint32_t corner = 0; corner < unfinished; ++corner) oddList[listEnd++] = Indices[corner];
            if (unfinished != 0u) oddList[listEnd++] = 0xffffu;
            for (std::uint32_t corner = 0; corner < 3u; ++corner) oddList[listEnd++] = Indices[3u * triangle + corner];
        }
        std::copy(oddList.begin() + 1, oddList.end(), evenList.begin());
        const auto listLength = static_cast<std::uint32_t>(listEnd - 1u);
        for (const bool odd : {false, true}) {
            const auto* list = odd ? oddList.data() + 1 : evenList.data();
            const std::string name = std::string("triangle list with restarts from an ") + (odd ? "odd" : "even") + " 16-bit index";
            AgcDriver::Pm4::DrawParameters draw{reinterpret_cast<std::uintptr_t>(list), listLength, 2, 1, 0, true};
            const auto drawList = [&] {
                ClearPixels();
                DrawMesh(device, {WideSubgroup, draw, VertexBufferDescriptor(Scrambled.data(), static_cast<std::uint32_t>(Scrambled.size())), ShaderRecompiler::MeshDrawPushOffsetBytes, true});
            };
            drawList();
            checkRange(0, Triangles, name);
            draw.indirect = AgcDriver::Pm4::DrawParameters::IndirectDraw{reinterpret_cast<std::uintptr_t>(record), 0x25u, 20u, 20u, 1u, false, 0u, 0x280u, 0x280u, 0x280u, false, 0u};
            for (const std::uint32_t first : {0u, 15u}) {
                const std::array<std::uint32_t, 5> words{listLength - first, 1u, first, 0u, 0u};
                std::copy(words.begin(), words.end(), record);
                drawList();
                checkRange(first / 3u, Triangles, "indirect " + name + ", first index " + std::to_string(first));
            }
        }

        ClearPixels();
        DrawMesh(device, {SmallSubgroup, {0, static_cast<std::uint32_t>(Ordered.size()), 0, 1, 0, false}, VertexBufferDescriptor(Ordered.data(), static_cast<std::uint32_t>(Ordered.size())), 0});
        CheckTriangles("mesh program without push data");

        ClearPixels();
        const ShaderRecompiler::MeshConfiguration strip{6u, 3u, 5u, 9u, 3u, 64u, 1024u, 0u, 4u};
        DrawMesh(device, {strip, {0, static_cast<std::uint32_t>(Strip.size()), 0, 1, 0, false}, VertexBufferDescriptor(Strip.data(), static_cast<std::uint32_t>(Strip.size()))});
        const std::array<std::uint8_t, 4> stripPixel{128, 255, 64, 255};
        for (std::uint32_t y = Height / 2u + 2u; y < Height - 2u; y += 5u) {
            for (std::uint32_t x = 2u; x < Width - 2u; x += 5u) {
                const auto offset = (static_cast<std::size_t>(y) * Width + x) * 4u;
                Require(PixelIs(offset, stripPixel), "triangle strip: pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") is " + PixelText(offset));
            }
        }
        Require(PixelIs((static_cast<std::size_t>(Height / 4u) * Width + Width / 2u) * 4u, Background), "triangle strip: the upper half changed");

        const auto quadBuffer = VertexBufferDescriptor(Quads.data(), static_cast<std::uint32_t>(Quads.size()));
        ClearPixels();
        DrawMesh(device, {strip, {reinterpret_cast<std::uintptr_t>(QuadStrips.data()), static_cast<std::uint32_t>(QuadStrips.size()), 2, 1, 0, true}, quadBuffer, ShaderRecompiler::MeshDrawPushOffsetBytes, true, 64u, VK_CULL_MODE_FRONT_BIT});
        CheckQuads("16-bit triangle strips with restarts", 0, Columns);
        ClearPixels();
        DrawMesh(device, {strip, {reinterpret_cast<std::uintptr_t>(QuadStrips32.data()), static_cast<std::uint32_t>(QuadStrips32.size()), 4, 1, 0, true}, quadBuffer, ShaderRecompiler::MeshDrawPushOffsetBytes, true, 64u, VK_CULL_MODE_FRONT_BIT});
        CheckQuads("32-bit triangle strips with restarts", 0, Columns);
        const std::array<std::uint32_t, 5> quadWords{15u, 1u, 5u, 0u, 0u};
        std::copy(quadWords.begin(), quadWords.end(), record);
        AgcDriver::Pm4::DrawParameters quadDraw{reinterpret_cast<std::uintptr_t>(QuadStrips.data()), static_cast<std::uint32_t>(QuadStrips.size()), 2, 1, 0, true};
        quadDraw.indirect = AgcDriver::Pm4::DrawParameters::IndirectDraw{reinterpret_cast<std::uintptr_t>(record), 0x25u, 20u, 20u, 1u, false, 0u, 0x280u, 0x280u, 0x280u, false, 0u};
        ClearPixels();
        DrawMesh(device, {strip, quadDraw, quadBuffer, ShaderRecompiler::MeshDrawPushOffsetBytes, true, 64u, VK_CULL_MODE_FRONT_BIT});
        CheckQuads("indirect triangle strips with restarts", 1, 3);

        const ShaderRecompiler::MeshConfiguration fan{5u, 3u, 5u, 9u, 3u, 64u, 1024u, 0u, 4u};
        ClearPixels();
        DrawMesh(device, {fan, {0, static_cast<std::uint32_t>(Fan.size()), 0, 1, 0, false}, VertexBufferDescriptor(Fan.data(), static_cast<std::uint32_t>(Fan.size()))});
        CheckFan("non-indexed triangle fan");
        ClearPixels();
        DrawMesh(device, {fan, {reinterpret_cast<std::uintptr_t>(FanIndices.data()), static_cast<std::uint32_t>(FanIndices.size()), 2, 1, 0, true}, VertexBufferDescriptor(FanScrambled.data(), static_cast<std::uint32_t>(FanScrambled.size()))});
        CheckFan("indexed triangle fan");
        ClearPixels();
        DrawMesh(device, {fan, {reinterpret_cast<std::uintptr_t>(FanIndices.data()), static_cast<std::uint32_t>(FanIndices.size()), 2, 1, 0, true}, VertexBufferDescriptor(FanScrambled.data(), static_cast<std::uint32_t>(FanScrambled.size())), ShaderRecompiler::MeshDrawPushOffsetBytes, true});
        CheckFan("indexed triangle fan with restart enabled and no restart index");
        ClearPixels();
        DrawMesh(device, {fan, {reinterpret_cast<std::uintptr_t>(FanRestart.data()), static_cast<std::uint32_t>(FanRestart.size()), 2, 1, 0, true}, VertexBufferDescriptor(FanScrambled.data(), static_cast<std::uint32_t>(FanScrambled.size())), ShaderRecompiler::MeshDrawPushOffsetBytes, true});
        CheckFan("indexed triangle fan ending in a restart index");
        ClearPixels();
        DrawMesh(device, {fan, {reinterpret_cast<std::uintptr_t>(QuadFans.data()), static_cast<std::uint32_t>(QuadFans.size()), 2, 1, 0, true}, quadBuffer, ShaderRecompiler::MeshDrawPushOffsetBytes, true, 64u, VK_CULL_MODE_FRONT_BIT});
        CheckQuads("16-bit triangle fans with restarts", 0, Columns);
        ClearPixels();
        DrawMesh(device, {fan, {reinterpret_cast<std::uintptr_t>(QuadFans32.data()), static_cast<std::uint32_t>(QuadFans32.size()), 4, 1, 0, true}, quadBuffer, ShaderRecompiler::MeshDrawPushOffsetBytes, true, 64u, VK_CULL_MODE_FRONT_BIT});
        CheckQuads("32-bit triangle fans with restarts", 0, Columns);
        std::copy(quadWords.begin(), quadWords.end(), record);
        AgcDriver::Pm4::DrawParameters quadFanDraw{reinterpret_cast<std::uintptr_t>(QuadFans.data()), static_cast<std::uint32_t>(QuadFans.size()), 2, 1, 0, true};
        quadFanDraw.indirect = AgcDriver::Pm4::DrawParameters::IndirectDraw{reinterpret_cast<std::uintptr_t>(record), 0x25u, 20u, 20u, 1u, false, 0u, 0x280u, 0x280u, 0x280u, false, 0u};
        ClearPixels();
        DrawMesh(device, {fan, quadFanDraw, quadBuffer, ShaderRecompiler::MeshDrawPushOffsetBytes, true, 64u, VK_CULL_MODE_FRONT_BIT});
        CheckQuads("indirect triangle fans with restarts", 1, 3);
        const std::array<std::uint32_t, 5> fanWords{static_cast<std::uint32_t>(FanIndices.size()), 1u, 0u, 0u, 0u};
        std::copy(fanWords.begin(), fanWords.end(), record);
        AgcDriver::Pm4::DrawParameters fanDraw{reinterpret_cast<std::uintptr_t>(FanIndices.data()), static_cast<std::uint32_t>(FanIndices.size()), 2, 1, 0, true};
        fanDraw.indirect = AgcDriver::Pm4::DrawParameters::IndirectDraw{reinterpret_cast<std::uintptr_t>(record), 0x25u, 20u, 20u, 1u, false, 0u, 0x280u, 0x280u, 0x280u, false, 0u};
        ClearPixels();
        DrawMesh(device, {fan, fanDraw, VertexBufferDescriptor(FanScrambled.data(), static_cast<std::uint32_t>(FanScrambled.size()))});
        CheckFan("indirect indexed triangle fan");

        std::puts("Mesh tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
