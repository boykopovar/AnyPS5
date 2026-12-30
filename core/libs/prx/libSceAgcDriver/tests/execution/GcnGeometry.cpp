#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawCache.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "Recompiler.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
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
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::GeometryConfiguration;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 128;
constexpr std::uint32_t Height = 64;
constexpr std::array<std::uint8_t, 4> Background{16, 24, 40, 255};
alignas(256) std::array<std::byte, Width * Height * 4> Pixels{};

alignas(256) constexpr std::array<std::uint32_t, 9> GcnExport{
    0x7e020d00, 0x060402f1, 0x100602f1, 0x060606f2, 0xe0704000, 0x04400200, 0xe0704004, 0x04400300,
    0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 9> GcnExportInstance = [] {
    auto code = GcnExport;
    code[0] = 0x7e020d01u;
    return code;
}();

alignas(256) constexpr std::array<std::uint32_t, 63> GcnGeometry{
    0x34100082, 0xe0305000, 0x80400908, 0xb0140100, 0xe0305000, 0x14400a08, 0xbf8c0000, 0x061612ff,
    0xbe800000, 0x061812ff, 0x3e800000, 0x7e1a02ff, 0xbe800000, 0x7e1c02ff, 0x3e800000, 0x7e1e0280,
    0x7e2002f2, 0xe0704000, 0x08410b00, 0xe0704010, 0x08410d00, 0xe0704020, 0x08410f00, 0xe0704030,
    0x08411000, 0xe0704040, 0x08410a00, 0xbf900022, 0xe0704004, 0x08410c00, 0xe0704014, 0x08410d00,
    0xe0704024, 0x08410f00, 0xe0704034, 0x08411000, 0xe0704044, 0x08410a00, 0xbf900022, 0xe0704008,
    0x08410b00, 0xe0704018, 0x08410e00, 0xe0704028, 0x08410f00, 0xe0704038, 0x08411000, 0xe0704048,
    0x08410a00, 0xbf900022, 0xe070400c, 0x08410c00, 0xe070401c, 0x08410e00, 0xe070402c, 0x08410f00,
    0xe070403c, 0x08411000, 0xe070404c, 0x08410a00, 0xbf900022, 0xbf900012, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 63> GcnGeometryDone = [] {
    auto code = GcnGeometry;
    code[60] = 0xbf800000u;
    code[61] = 0xbf900033u;
    return code;
}();

alignas(256) constexpr std::array<std::uint32_t, 67> GcnGeometryLoadOverVertexOffset = [] {
    constexpr std::size_t RingReadWords = 7u;
    std::array<std::uint32_t, 67> code{};
    std::copy_n(GcnGeometry.begin(), RingReadWords, code.begin());
    code[7] = 0xe0300000u;
    code[8] = 0x80020000u;
    code[9] = 0xbf8c0000u;
    code[10] = 0x10141500u;
    std::transform(GcnGeometry.begin() + RingReadWords, GcnGeometry.end(), code.begin() + 11, [](std::uint32_t word) { return (word & 0xffff0000u) == 0x08410000u ? word + 0x04000000u : word; });
    return code;
}();

alignas(256) constexpr std::array<std::uint32_t, 64> GcnGeometryBarrier = [] {
    std::array<std::uint32_t, 64> code{};
    code[0] = 0xbf8a0000u;
    for (std::size_t i = 0; i < GcnGeometry.size(); ++i) code[i + 1u] = GcnGeometry[i];
    return code;
}();

alignas(256) constexpr std::array<std::uint32_t, 20> GcnCopy{
    0x34020082, 0xe0305000, 0x80400201, 0xe0305100, 0x80400301, 0xe0305200, 0x80400401, 0xb0040300,
    0xe0305000, 0x04400501, 0xe0305400, 0x80400601, 0xbf8c0000, 0x7e0e0280, 0x7e1002f2, 0xf80008cf,
    0x05040302, 0xf800020f, 0x08070706, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 15> GcnCopyFolded{
    0x34020082, 0xb0040200, 0xb7840100, 0x8f058881, 0x92068a81, 0xe0305000, 0x04400201, 0xe0305000,
    0x05400301, 0xe0305000, 0x06400401, 0xbf8c0000, 0xf80008cf, 0x02040302, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 8> GcnCopyBranch{
    0x34020082, 0xe0305000, 0x80400201, 0xbf880001, 0xbf8c0000, 0xf80008cf, 0x02020202, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 8> GcnCopyExec{
    0x34020082, 0xe0305000, 0x80400201, 0xbefe04c1, 0xbf8c0000, 0xf80008cf, 0x02020202, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 8> GcnCopyMovedIndex{
    0x4a000081, 0x34020082, 0xe0305000, 0x80400201, 0xbf8c0000, 0xf80008cf, 0x02020202, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 10> GcnCopyStreams{
    0x34000082, 0x900a9802, 0xb48a0000, 0xbf840005, 0xe0305000, 0x80400200, 0xbf8c0000, 0xf80008cf, 0x02020202, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 12> GcnCopySkip{
    0x34000082, 0xb00a0001, 0xb48a0000, 0xbf840002, 0xf80008cf, 0x00000000, 0xe0305000, 0x80400200, 0xbf8c0000, 0xf80008cf, 0x02020202, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 11> GcnCopySccClobbered{
    0x34000082, 0x900a9802, 0xb48a0000, 0x80058105, 0xbf840005, 0xe0305000, 0x80400200, 0xbf8c0000, 0xf80008cf, 0x02020202, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 7> GcnCopyAliasedLoad{
    0x34020082, 0xe0305000, 0x80400101, 0xbf8c0000, 0xf80008cf, 0x01010101, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 9> GcnCopyStore{
    0x34020082, 0xe0305000, 0x80400201, 0xbf8c0000, 0xf80008cf, 0x02020202, 0xe0705000, 0x80400201, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 9> GcnCopyLds{
    0x34020082, 0xe0315000, 0x80400301, 0xe0305000, 0x80400201, 0xbf8c0000, 0xf80008cf, 0x02020202, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 9> GcnCopyTwoDescriptors{
    0x34020082, 0xe0305000, 0x80400201, 0xe0305000, 0x80410301, 0xbf8c0000, 0xf80008cf, 0x02020302, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 10> GcnCopyDescriptorReloaded{
    0x34020082, 0xe0305000, 0x80400201, 0xbe800380, 0xe0305000, 0x80400301, 0xbf8c0000, 0xf80008cf, 0x02020302, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 8> GcnCopyComputed{
    0x34020082, 0xe0305000, 0x80400201, 0xbf8c0000, 0x060604f2, 0xf80008cf, 0x02020302, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 7> PixelCode{
    0xc8020002, 0xc8060102, 0xc80a0202, 0xc80e0302, 0xf800180f, 0x03020100, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint16_t, 2> Indices{0u, 1u};

constexpr std::array<std::uint32_t, 4> RingUserData{0x1000u, 0u, 0u, 0u};
constexpr std::array<std::uint32_t, 8> GeometryUserData{0x1000u, 0u, 0u, 0u, 0x2000u, 0u, 0u, 0u};

GeometryConfiguration Points() {
    GeometryConfiguration geometry;
    geometry.inputVertices = 1u;
    geometry.outputTopology = 2u;
    geometry.maxVertices = 4u;
    geometry.instances = 1u;
    geometry.esgsItemDwords = 2u;
    geometry.vertexDwords = 5u;
    geometry.exports = ShaderRecompiler::ParseGeometryCopyProgram(GcnCopy, geometry.maxVertices, geometry.vertexDwords, std::nullopt);
    return geometry;
}

ShaderRecompiler::RecompileResult Compile(const ShaderRecompiler::SpirvTarget& target, ShaderStage stage, std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, std::uint32_t& pushCursor, const GeometryConfiguration& geometry, const ShaderRecompiler::ShaderVertexStageInfo& vertexInfo = {}) {
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    std::optional<ShaderRecompiler::ShaderPixelStageInfo> pixel;
    std::optional<ShaderRecompiler::ShaderVertexStageInfo> vertex;
    std::optional<ShaderRecompiler::GraphicsCompileContext> graphics;
    if (stage == ShaderStage::Fragment) {
        ShaderRecompiler::ShaderPixelStageInfo info{};
        info.interpolatorCount = 1;
        info.interpolatorSettings[0] = 0x400u;
        info.targetOutputMode[0] = 9;
        info.targetExportMapping.fill(0xe4u);
        pixel = info;
    } else {
        vertex = vertexInfo;
        graphics = ShaderRecompiler::GraphicsCompileContext{0u, {}, std::nullopt, std::nullopt, {reinterpret_cast<std::uintptr_t>(Indices.data()), static_cast<std::uint32_t>(Indices.size()), 2, 1}, std::nullopt, false, ShaderRecompiler::BarycentricEmulationLayout::NoLocation, false, std::nullopt, geometry};
    }
    const auto layout = stage == ShaderStage::Fragment ? PixelPushLayout(pushCursor, target) : ShaderRecompiler::BindingLayout{0, 0, pushCursor, AgcDriver::Graphics::PipelinePushSlotBytes - pushCursor};
    ShaderRecompiler::RecompileRequest request{
        {stage, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {64, 0u, userData, std::nullopt, pixel, vertex, memory},
        target,
        layout,
        graphics
    };
    request.useCache = false;
    auto result = ShaderRecompiler::Recompile(request);
    pushCursor += static_cast<std::uint32_t>(result.pushConstants.size());
    return result;
}

std::size_t CountOpcode(const ShaderRecompiler::RecompileResult& result, std::uint32_t opcode) {
    const auto words = result.spirv.Words();
    std::size_t count = 0;
    for (std::size_t i = 5; i < words.size();) {
        const auto length = words[i] >> 16u;
        if ((words[i] & 0xffffu) == opcode) ++count;
        if (length == 0u) break;
        i += length;
    }
    return count;
}

void RequireGeometryMessages(const ShaderRecompiler::SpirvTarget& target) {
    constexpr std::uint32_t OpEmitVertex = 218u;
    constexpr std::uint32_t OpEndPrimitive = 219u;
    constexpr std::uint32_t OpControlBarrier = 224u;
    const auto geometry = Points();
    std::uint32_t cursor = 0;
    const auto plain = Compile(target, ShaderStage::Geometry, GcnGeometry, GeometryUserData, cursor, geometry);
    cursor = 0;
    const auto done = Compile(target, ShaderStage::Geometry, GcnGeometryDone, GeometryUserData, cursor, geometry);
    Require(CountOpcode(plain, OpEmitVertex) == 4u && CountOpcode(plain, OpEndPrimitive) == 1u, "the GCN geometry program did not emit four vertices and one cut");
    Require(CountOpcode(done, OpEmitVertex) == CountOpcode(plain, OpEmitVertex) && CountOpcode(done, OpEndPrimitive) == CountOpcode(plain, OpEndPrimitive), "MSG_GS_DONE with GS_OP_EMIT_CUT did not emit the final vertex and end the strip");
    cursor = 0;
    const auto barrier = Compile(target, ShaderStage::Geometry, GcnGeometryBarrier, GeometryUserData, cursor, geometry);
    Require(CountOpcode(barrier, OpControlBarrier) == 0u && CountOpcode(barrier, OpEmitVertex) == 4u, "s_barrier in a GCN geometry program emitted a workgroup control barrier");
}

std::array<std::uint8_t, 4> PixelAt(float x, float y) {
    const auto column = static_cast<std::uint32_t>((x + 1.0f) * 0.5f * Width);
    const auto row = static_cast<std::uint32_t>((1.0f - y) * 0.5f * Height);
    const auto offset = (static_cast<std::size_t>(row) * Width + column) * 4u;
    return {std::to_integer<std::uint8_t>(Pixels[offset]), std::to_integer<std::uint8_t>(Pixels[offset + 1]), std::to_integer<std::uint8_t>(Pixels[offset + 2]), std::to_integer<std::uint8_t>(Pixels[offset + 3])};
}

std::string PixelText(const std::array<std::uint8_t, 4>& pixel) {
    char text[64];
    std::snprintf(text, sizeof(text), "(%u, %u, %u, %u)", pixel[0], pixel[1], pixel[2], pixel[3]);
    return text;
}

void ClearPixels() {
    for (std::size_t i = 0; i < Pixels.size(); i += 4) {
        for (std::size_t c = 0; c < 4; ++c) Pixels[i + c] = std::byte{Background[c]};
    }
}

AgcDriver::Graphics::State QuadState(const AgcDriver::Graphics::ShaderStages& stages) {
    AgcDriver::Graphics::State state{};
    state.stages = stages;
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {Width, Height}, VK_FORMAT_R8G8B8A8_UNORM, Pixels.size(), 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {Width, Height};
    state.topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    state.viewport = {0, static_cast<float>(Height), static_cast<float>(Width), -static_cast<float>(Height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {Width, Height}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.blendEnable = VK_TRUE;
    state.blend.srcColorBlendFactor = VK_BLEND_FACTOR_CONSTANT_COLOR;
    state.blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
    state.blend.colorBlendOp = VK_BLEND_OP_ADD;
    state.blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    state.blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    state.blend.alphaBlendOp = VK_BLEND_OP_ADD;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    state.blendConstants = {0.25f, 0.25f, 0.25f, 0.25f};
    return state;
}

void RequireQuads(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> geometryCode, std::span<const std::uint32_t> geometryUserData, const std::array<std::uint32_t, 2>& reds) {
    const auto target = device.Target();
    const auto geometry = Points();
    std::uint32_t cursor = 0;
    auto exporter = Compile(target, ShaderStage::Vertex, GcnExport, RingUserData, cursor, geometry);
    auto rerouted = geometry;
    rerouted.exports[1].target = 0x21u;
    auto reroutedCursor = cursor;
    auto reroutedProgram = Compile(target, ShaderStage::Geometry, geometryCode, geometryUserData, reroutedCursor, rerouted);
    auto program = Compile(target, ShaderStage::Geometry, geometryCode, geometryUserData, cursor, geometry);
    Require(reroutedCursor == cursor, "the rerouted geometry program takes other push constants");
    auto fragment = Compile(target, ShaderStage::Fragment, PixelCode, {}, cursor, geometry);
    ClearPixels();
    std::uint32_t offset = 0;
    const auto push = [&](const ShaderRecompiler::RecompileResult& result) {
        const auto at = result.pushConstants.empty() ? 0u : offset;
        offset += static_cast<std::uint32_t>(result.pushConstants.size());
        return at;
    };
    const std::array<AgcDriver::Graphics::CompiledShader, 3> shaders{{
        {ShaderStage::Vertex, &exporter, push(exporter)},
        {ShaderStage::Geometry, &program, push(program)},
        {ShaderStage::Fragment, &fragment, PixelPushOffset(offset, target)},
    }};
    AgcDriver::Graphics::ShaderStages stages{AgcDriver::Graphics::ShaderPath::Vertex, 0xb0u, 64, 64, std::nullopt, std::nullopt, 1.0f, 64.0f};
    stages.legacyGeometry = geometry;
    const auto state = QuadState(stages);
    auto reroutedShaders = shaders;
    reroutedShaders[1].program = &reroutedProgram;
    const auto draw = [&](std::span<const AgcDriver::Graphics::CompiledShader> programs) {
        device.Draw(state, {reinterpret_cast<std::uintptr_t>(Indices.data()), static_cast<std::uint32_t>(Indices.size()), 2, 1, 0, true, 0, 0}, programs);
    };
    const auto requireRefused = [&](const std::string& when) {
        std::string reason;
        try {
            draw(reroutedShaders);
        } catch (const std::exception& error) {
            reason = error.what();
        }
        Require(reason.find("graphics interfaces disagree at location 0") != std::string::npos, "a geometry program without the pixel program's input was not refused for it " + when + ": " + reason);
        Require(device.KnownDrawRejection(state, reroutedShaders).has_value(), "the refused geometry program was not remembered " + when);
        Require(!device.KnownDrawRejection(state, shaders).has_value(), "a geometry program took the refusal of another one with the same export and pixel programs " + when);
    };
    requireRefused("before the valid draw");
    draw(shaders);
    device.WaitIdle();
    requireRefused("after the valid draw");
    for (const auto [centre, red, name] : {std::tuple{-0.5f, reds[0], "first"}, std::tuple{0.5f, reds[1], "second"}}) {
        for (const auto [dx, dy] : {std::pair{0.0f, 0.0f}, std::pair{-0.15f, 0.0f}, std::pair{0.15f, 0.0f}, std::pair{0.0f, -0.15f}, std::pair{0.0f, 0.15f}}) {
            const auto pixel = PixelAt(centre + dx, dy);
            Require(pixel[0] + 1u >= red && pixel[0] <= red + 1u && pixel[1] == Background[1] && pixel[2] == Background[2] && pixel[3] == 255u, std::string("the ") + name + " point's quad at (" + std::to_string(centre + dx) + ", " + std::to_string(dy) + ") is " + PixelText(pixel) + ", expected red " + std::to_string(red) + " from one quarter-weight quad over the clear colour: a missing or duplicated primitive, or a strip in the wrong vertex order");
        }
    }
    for (const auto [x, y] : {std::pair{0.0f, 0.0f}, std::pair{-0.5f, 0.4f}, std::pair{0.5f, -0.4f}, std::pair{-0.9f, 0.0f}}) {
        const auto outside = PixelAt(x, y);
        Require(outside == Background, "a pixel outside both quads at (" + std::to_string(x) + ", " + std::to_string(y) + ") is " + PixelText(outside));
    }
}

class LowBlock {
public:
    LowBlock() {
#if defined(_WIN32) || defined(__APPLE__)
        data = GuestArena::GuestArenaAllocate_nid_postfix(Bytes, Bytes);
#ifdef _WIN32
        constexpr std::uint32_t protection = PAGE_READWRITE;
#else
        constexpr std::uint32_t protection = 0x04;
#endif
        if (data != nullptr) GuestArena::GuestArenaCommit_nid_postfix(data, Bytes, protection, Bytes);
#else
        for (std::uintptr_t hint = std::uintptr_t{1} << 32u; data == nullptr && hint < AddressLimit; hint += std::uintptr_t{1} << 32u) {
            void* mapped = mmap(reinterpret_cast<void*>(hint), Bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
            if (mapped != MAP_FAILED) data = mapped;
        }
#endif
        Require(data != nullptr && reinterpret_cast<std::uintptr_t>(data) + Bytes <= AddressLimit, "cannot allocate a block a GCN buffer descriptor can address");
        GuestAllocations::Mutation().Add(data, Bytes, true, true, true);
    }

    ~LowBlock() {
        GuestAllocations::Mutation().Remove(data);
#if defined(_WIN32) || defined(__APPLE__)
        GuestArena::GuestArenaReset_nid_postfix(data, Bytes);
        GuestArena::GuestArenaRelease_nid_postfix(data, Bytes);
#else
        munmap(data, Bytes);
#endif
    }

    LowBlock(const LowBlock&) = delete;
    LowBlock& operator=(const LowBlock&) = delete;

    static constexpr std::size_t Bytes = 0x10000;
    static constexpr std::uintptr_t AddressLimit = std::uintptr_t{1} << 40u;
    void* data = nullptr;
};

void RequireLoadOverVertexOffset(AgcDriver::VulkanDevice& device) {
    const LowBlock block;
    constexpr float scale = 0.5f;
    std::memcpy(block.data, &scale, sizeof(scale));
    const auto address = reinterpret_cast<std::uintptr_t>(block.data);
    std::array<std::uint32_t, 12> userData{};
    std::copy(GeometryUserData.begin(), GeometryUserData.end(), userData.begin());
    userData[8] = static_cast<std::uint32_t>(address);
    userData[9] = static_cast<std::uint32_t>(address >> 32u);
    userData[10] = 256u;
    userData[11] = 0x00077facu;
    RequireQuads(device, GcnGeometryLoadOverVertexOffset, userData, {48u, 32u});
}

void RequireCopyLayout() {
    const auto exports = ShaderRecompiler::ParseGeometryCopyProgram(GcnCopy, 4u, 5u, std::nullopt);
    Require(exports.size() == 2u, "the copy program did not yield a position and a parameter export");
    Require(exports[0].target == 0x0cu && exports[0].enable == 0xfu && exports[0].done && exports[0].constants == 0u && exports[0].values == std::array<std::uint32_t, 4>{0u, 1u, 2u, 3u}, "the position export did not read GSVS dwords 0-3");
    Require(exports[1].target == 0x20u && exports[1].constants == 0xeu && exports[1].values == std::array<std::uint32_t, 4>{4u, 0u, 0u, 0x3f800000u}, "the parameter export did not read GSVS dword 4 beside the constants 0, 0 and 1.0");
    const auto folded = ShaderRecompiler::ParseGeometryCopyProgram(GcnCopyFolded, 4u, 5u, std::nullopt);
    Require(folded.size() == 1u && folded[0].constants == 0u && folded[0].values == std::array<std::uint32_t, 4>{3u, 1u, 4u, 3u}, "scalar offsets built by s_addk_i32, s_lshl_b32 and s_bfm_b32 did not select GSVS dwords 3, 1 and 4");
    bool refused = false;
    try {
        static_cast<void>(ShaderRecompiler::ParseGeometryCopyProgram(GcnCopyComputed, 4u, 5u, std::nullopt));
    } catch (const std::exception& error) {
        refused = std::string(error.what()).find("an exported value other than a GSVS ring dword or a constant") != std::string::npos;
    }
    Require(refused, "a copy program that exports a computed value was accepted");
    refused = false;
    try {
        static_cast<void>(ShaderRecompiler::ParseGeometryCopyProgram(GcnCopy, 3u, 5u, std::nullopt));
    } catch (const std::exception& error) {
        refused = std::string(error.what()).find("which is not one of the 5 vertex dwords") != std::string::npos;
    }
    Require(refused, "a copy program read at a slot stride other than VGT_GS_MAX_VERT_OUT times 64 bytes was accepted");
    const auto streams = ShaderRecompiler::ParseGeometryCopyProgram(GcnCopyStreams, 4u, 5u, 2u);
    Require(streams.size() == 1u && streams[0].constants == 0u && streams[0].values == std::array<std::uint32_t, 4>{0u, 0u, 0u, 0u}, "the stream 0 block of a copy program that selects its stream from the stream-out configuration SGPR was not read");
    const auto aliased = ShaderRecompiler::ParseGeometryCopyProgram(GcnCopyAliasedLoad, 4u, 5u, std::nullopt);
    Require(aliased.size() == 1u && aliased[0].constants == 0u && aliased[0].values == std::array<std::uint32_t, 4>{0u, 0u, 0u, 0u}, "a GSVS ring read that loads into its own address register was refused");
    const auto skipped = ShaderRecompiler::ParseGeometryCopyProgram(GcnCopySkip, 4u, 5u, std::nullopt);
    Require(skipped.size() == 1u && skipped[0].values == std::array<std::uint32_t, 4>{0u, 0u, 0u, 0u}, "a taken s_cbranch_scc0 did not skip the export it jumps over");
    refused = false;
    try {
        static_cast<void>(ShaderRecompiler::ParseGeometryCopyProgram(GcnCopySccClobbered, 4u, 5u, 2u));
    } catch (const std::exception& error) {
        refused = std::string(error.what()).find("a copy program branch on a condition not known at draw time") != std::string::npos;
    }
    Require(refused, "a branch was followed on an SCC that s_add_u32 overwrote after the compare");
    refused = false;
    try {
        static_cast<void>(ShaderRecompiler::ParseGeometryCopyProgram(GcnCopyStreams, 4u, 5u, std::nullopt));
    } catch (const std::exception& error) {
        refused = std::string(error.what()).find("a copy program branch on a condition not known at draw time") != std::string::npos;
    }
    Require(refused, "a copy program branch on the stream ID was followed without the stream-out configuration SGPR");
    for (const auto& [code, reason] : {std::pair{std::span<const std::uint32_t>(GcnCopyBranch), "control flow other than a scalar condition in a copy program"}, std::pair{std::span<const std::uint32_t>(GcnCopyExec), "a copy program that writes EXEC"}, std::pair{std::span<const std::uint32_t>(GcnCopyMovedIndex), "not addressed by the vertex index times 4"}, std::pair{std::span<const std::uint32_t>(GcnCopyStore), "a memory access other than a GSVS ring read in a copy program"}, std::pair{std::span<const std::uint32_t>(GcnCopyLds), "a GSVS ring read into LDS"}, std::pair{std::span<const std::uint32_t>(GcnCopyTwoDescriptors), "GSVS ring reads through more than one buffer descriptor"}, std::pair{std::span<const std::uint32_t>(GcnCopyDescriptorReloaded), "GSVS ring reads through more than one buffer descriptor"}}) {
        refused = false;
        try {
            static_cast<void>(ShaderRecompiler::ParseGeometryCopyProgram(code, 4u, 5u, std::nullopt));
        } catch (const std::exception& error) {
            refused = std::string(error.what()).find(reason) != std::string::npos;
        }
        Require(refused, std::string("a copy program was accepted that should fail with: ") + reason);
    }
}

void Bind(AgcDriver::QueueState& queue, const void* code, std::uint32_t program, std::uint32_t resources, std::span<const std::uint32_t> users) {
    const auto address = reinterpret_cast<std::uintptr_t>(code);
    queue.shader[program] = static_cast<std::uint32_t>(address >> 8u);
    queue.shader[program + 1u] = static_cast<std::uint32_t>(address >> 40u);
    queue.shader[resources] = static_cast<std::uint32_t>(users.size()) << 1u;
    for (std::size_t i = 0; i < users.size(); ++i) queue.shader[resources + 1u + static_cast<std::uint32_t>(i)] = users[i];
}

AgcDriver::QueueState GeometryQueue() {
    AgcDriver::QueueState queue{};
    queue.context[0x2d5] = 0xb0u;
    queue.context[0x1b6] = 0u;
    queue.context[0x290] = 0x00180033u;
    queue.context[0x29b] = 2u;
    queue.context[0x2ab] = 2u;
    queue.context[0x2ac] = 20u;
    queue.context[0x2ce] = 4u;
    queue.context[0x2d7] = 5u;
    queue.context[0x2e4] = 0u;
    queue.userConfig[0x242] = 1u;
    queue.shader[0xca] = 0u;
    return queue;
}

AgcDriver::QueueState InstancedGeometryQueue(std::uint32_t components, std::uint32_t stepRate) {
    auto queue = GeometryQueue();
    queue.shader[0xca] = components << 24u;
    queue.context[0x2a8] = stepRate;
    return queue;
}

void RequireStepRateDecode() {
    using AgcDriver::Graphics::DecodeShaderStages;
    Require(DecodeShaderStages(GeometryQueue()).instanceStepRate == 1u, "a GCN export program without VGT_INSTANCE_STEP_RATE_0 does not step once per instance");
    for (const std::uint32_t rate : {1u, 2u, 3u, 0xffffffffu}) {
        for (const std::uint32_t components : {1u, 2u, 3u}) {
            AgcDriver::Graphics::State state{};
            state.stages = DecodeShaderStages(InstancedGeometryQueue(components, rate));
            Require(state.stages.legacyGeometry.has_value() && state.stages.instanceStepRate == rate, "a GCN export program that reads its instance does not take VGT_INSTANCE_STEP_RATE_0");
            ShaderRecompiler::ShaderVertexStageInfo vertex{};
            AgcDriver::Graphics::ApplyInstanceStepRate(state, vertex);
            Require(vertex.instanceStepRate == rate, "the export stage info does not carry VGT_INSTANCE_STEP_RATE_0");
        }
    }
    auto unread = InstancedGeometryQueue(0u, 0u);
    unread.shader[0x4a] = 3u << 24u;
    unread.context[0x2a9] = 5u;
    Require(DecodeShaderStages(unread).instanceStepRate == 1u, "a GCN export program that reads no instance takes the instance step rates");
    const auto refuses = [](const AgcDriver::QueueState& queue, const std::string& reason) {
        std::string refusal;
        try {
            static_cast<void>(DecodeShaderStages(queue));
        } catch (const std::exception& error) {
            refusal = error.what();
        }
        Require(refusal.find(reason) != std::string::npos, "a GCN export program's instance step rate was not refused with \"" + reason + "\": " + refusal);
    };
    refuses(InstancedGeometryQueue(1u, 0u), "GCN vertex instance step rate 0 of VGT_INSTANCE_STEP_RATE_0 is not implemented");
    for (const std::uint32_t components : {2u, 3u}) {
        auto queue = InstancedGeometryQueue(components, 2u);
        queue.context[0x2a9] = 4u;
        refuses(queue, "GCN vertex instance step rates other than 1 in VGT_INSTANCE_STEP_RATE_1 are not implemented");
    }
}

void RequireInstanceStepRate(AgcDriver::VulkanDevice& device, std::uint32_t stepRate, std::uint32_t firstRed, std::uint32_t secondRed) {
    constexpr std::uint32_t Instances = 4u;
    const auto target = device.Target();
    auto stages = AgcDriver::Graphics::DecodeShaderStages(InstancedGeometryQueue(1u, stepRate));
    stages.legacyGeometry->exports = Points().exports;
    const auto& geometry = *stages.legacyGeometry;
    const auto state = QuadState(stages);
    ShaderRecompiler::ShaderVertexStageInfo vertexInfo{};
    AgcDriver::Graphics::ApplyInstanceStepRate(state, vertexInfo);
    std::uint32_t cursor = 0;
    const auto exporter = Compile(target, ShaderStage::Vertex, GcnExportInstance, RingUserData, cursor, geometry, vertexInfo);
    const auto geometryPush = cursor;
    const auto program = Compile(target, ShaderStage::Geometry, GcnGeometry, GeometryUserData, cursor, geometry, vertexInfo);
    const auto pixelPush = PixelPushOffset(cursor, target);
    const auto fragment = Compile(target, ShaderStage::Fragment, PixelCode, {}, cursor, geometry);
    const std::array<AgcDriver::Graphics::CompiledShader, 3> shaders{{
        {ShaderStage::Vertex, &exporter, 0u},
        {ShaderStage::Geometry, &program, program.pushConstants.empty() ? 0u : geometryPush},
        {ShaderStage::Fragment, &fragment, pixelPush},
    }};
    ClearPixels();
    device.Draw(state, {reinterpret_cast<std::uintptr_t>(Indices.data()), 1u, 2, Instances, 0, true, 0, 0}, shaders);
    device.WaitIdle();
    for (const auto [centre, red] : {std::pair{-0.5f, firstRed}, std::pair{0.5f, secondRed}}) {
        const auto pixel = PixelAt(centre, 0.0f);
        Require(pixel[0] + 1u >= red && pixel[0] <= red + 1u, "with VGT_INSTANCE_STEP_RATE_0 " + std::to_string(stepRate) + " the quad at " + std::to_string(centre) + " is " + PixelText(pixel) + ", expected red " + std::to_string(red) + ": the export program's v1 is not the instance divided by the step rate");
    }
}

void RequireStageDecode() {
    auto queue = GeometryQueue();
    std::vector<AgcDriver::Graphics::RegisterRead> log;
    const auto stages = [&] {
        const AgcDriver::Graphics::RegisterReadLogScope scope(&log);
        return AgcDriver::Graphics::DecodeShaderStages(queue);
    }();
    Require(!log.empty(), "the GCN geometry stage decode recorded no register reads");
    for (const auto read : log) Require(AgcDriver::Graphics::DrawKeyCovers(read), "DrawKeyRegisters lacks a register the GCN geometry decode reads: " + std::string(AgcDriver::Graphics::RegisterBankName(read.bank)) + " " + std::to_string(read.offset));
    Require(stages.path == AgcDriver::Graphics::ShaderPath::Vertex && stages.legacyGeometry.has_value() && !stages.legacyVertex && !stages.mesh, "VGT_SHADER_STAGES_EN 0xb0 did not decode as GCN ES-GS-VS routing");
    const auto& geometry = *stages.legacyGeometry;
    Require(geometry.inputVertices == 1u && geometry.outputTopology == 2u && geometry.maxVertices == 4u && geometry.instances == 1u && geometry.esgsItemDwords == 2u && geometry.vertexDwords == 5u, "the GCN geometry registers decoded to another configuration");
    const auto refuses = [&](std::uint32_t offset, std::uint32_t value, const std::string& reason) {
        auto refused = GeometryQueue();
        refused.context[offset] = value;
        try {
            static_cast<void>(AgcDriver::Graphics::DecodeShaderStages(refused));
        } catch (const std::exception& error) {
            Require(std::string(error.what()).find(reason) != std::string::npos, "the refusal named another reason: " + std::string(error.what()));
            return;
        }
        Require(false, "a GCN geometry draw was accepted with register 0x" + std::to_string(offset) + " = " + std::to_string(value));
    };
    AgcDriver::Graphics::State points{};
    points.topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    Require(AgcDriver::Graphics::RasterizesPointsOrLines(points), "a plain point list draw was not rasterized as points");
    points.stages.legacyGeometry = Points();
    Require(!AgcDriver::Graphics::RasterizesPointsOrLines(points), "triangle strips a GCN geometry program makes from points were classified as points or lines, so a line polygon mode would draw them filled");
    points.stages.legacyGeometry->outputTopology = 1u;
    Require(AgcDriver::Graphics::RasterizesPointsOrLines(points), "line strips from a GCN geometry program were not classified as lines");
    AgcDriver::Graphics::State triangles{};
    triangles.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    Require(AgcDriver::Graphics::CollapsedViewportDrawsNothing(triangles), "a zero-width viewport no longer collapses a plain triangle list draw");
    triangles.stages.legacyGeometry = Points();
    Require(AgcDriver::Graphics::CollapsedViewportDrawsNothing(triangles), "a zero-width viewport no longer collapses triangle strips from a GCN geometry program");
    triangles.stages.legacyGeometry->outputTopology = 1u;
    Require(!AgcDriver::Graphics::CollapsedViewportDrawsNothing(triangles), "a zero-width viewport was taken as drawing nothing for line strips a GCN geometry program makes from triangles, which still cover pixels");
    triangles.stages.legacyGeometry->outputTopology = 0u;
    Require(!AgcDriver::Graphics::CollapsedViewportDrawsNothing(triangles), "a zero-width viewport was taken as drawing nothing for points a GCN geometry program makes from triangles");
    refuses(0x2e5, 1u, "stream-out");
    refuses(0x290, 0x00200033u, "VGT_GS_MODE");
    refuses(0x2d8, 4u, "vertex streams 1-3");
    refuses(0x29b, 0u, "VGT_GS_OUT_PRIM_TYPE");
    refuses(0x2ac, 19u, "VGT_GSVS_RING_ITEMSIZE");
}

void RequireProgramDecode() {
    using namespace AgcDriver::DriverDetail;
    using ShaderRecompiler::ProgramRole;
    constexpr std::array<std::uint32_t, 4> exportUsers{0x11110001u, 0x11110002u, 0x11110003u, 0x11110004u};
    constexpr std::array<std::uint32_t, 8> geometryUsers{0x22220001u, 0x22220002u, 0x22220003u, 0x22220004u, 0x22220005u, 0x22220006u, 0x22220007u, 0x22220008u};
    constexpr std::array<std::uint32_t, 4> copyUsers{0x33330001u, 0x33330002u, 0x33330003u, 0x33330004u};
    AgcDriver::QueueState queue{};
    queue.context[0x31c] = 10u << 2u;
    queue.context[0x8e] = 0xfu;
    queue.context[0x8f] = 0xfu;
    Bind(queue, GcnExport.data(), 0x0c8u, 0x0cbu, exportUsers);
    Bind(queue, GcnGeometry.data(), 0x088u, 0x08bu, geometryUsers);
    Bind(queue, GcnCopy.data(), 0x048u, 0x04bu, copyUsers);
    Bind(queue, PixelCode.data(), 0x008u, 0x00bu, {});
    DrawDecode draw{};
    draw.state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0xb0u, 64u, 64u, std::nullopt, std::nullopt, 1.0f, 64.0f};
    auto geometry = Points();
    geometry.exports.clear();
    draw.state.stages.legacyGeometry = geometry;
    draw.pixel.interpolatorCount = 1;
    draw.pixel.interpolatorSettings[0] = 0x400u;
    draw.pixel.targetOutputMode[0] = 9;
    draw.pixel.targetExportMapping.fill(0xe4u);
    const ShaderRegistry registry;
    DecodeGraphicsPrograms(draw, queue, registry, false, true);
    const std::vector<ProgramRole> roles{ProgramRole::Main, ProgramRole::Geometry, ProgramRole::Copy, ProgramRole::Fragment};
    Require(draw.roles == roles, "the GCN ES, GS, copy VS and PS programs did not decode as the export, geometry, copy and fragment roles");
    const std::array<ShaderStage, 4> stages{ShaderStage::Vertex, ShaderStage::Geometry, ShaderStage::Vertex, ShaderStage::Fragment};
    const std::array<const void*, 4> codes{GcnExport.data(), GcnGeometry.data(), GcnCopy.data(), PixelCode.data()};
    const std::array<std::span<const std::uint32_t>, 4> users{exportUsers, geometryUsers, copyUsers, {}};
    for (std::size_t index = 0; index < draw.programs.size(); ++index) {
        const auto& program = draw.programs[index];
        const auto name = "GCN program " + std::to_string(index);
        Require(program.binary.stage == stages[index] && program.binary.codeAddress == reinterpret_cast<std::uintptr_t>(codes[index]), name + " was read from another program register");
        Require(program.firstUserSgpr == 0u && program.hiddenUserWords == 0u, name + " places its user data after hidden words");
        Require(std::ranges::equal(program.userData, users[index]), name + " did not read its own stage's user data");
    }
    Require(draw.state.stages.legacyGeometry->exports == Points().exports, "the copy program's exports were not read into the geometry configuration");
    Require(UserDataWords(draw.programs, draw.roles, 0x0ccu) == std::vector<std::pair<std::size_t, std::size_t>>{{0u, 0u}} && UserDataWords(draw.programs, draw.roles, 0x08du) == std::vector<std::pair<std::size_t, std::size_t>>{{1u, 1u}}, "a GCN program's first user SGPR register did not map to its first user data word");
    Require(GeometryCopyExports(draw, draw.programs) == Points().exports, "the copy exports of the decoded programs differ from the decode's");
    auto refreshed = draw.programs;
    refreshed[2].binary.code = std::span<const std::uint32_t>(GcnCopyFolded);
    Require(GeometryCopyExports(draw, refreshed) == ShaderRecompiler::ParseGeometryCopyProgram(GcnCopyFolded, 4u, 5u, std::nullopt), "a refreshed copy program's exports were not read from its new code");
    const auto key = GeometryConfigurationKey(draw.state.stages.legacyGeometry);
    Require(key == GeometryConfigurationKey(Points()), "equal geometry configurations produced different draw keys");
    auto taller = Points();
    ++taller.maxVertices;
    auto rerouted = Points();
    rerouted.exports[1].values[0] = 3u;
    for (const auto& [other, name] : {std::pair{std::optional<GeometryConfiguration>(taller), "VGT_GS_MAX_VERT_OUT"}, std::pair{std::optional<GeometryConfiguration>(rerouted), "a copy export"}, std::pair{std::optional<GeometryConfiguration>(), "no geometry configuration"}}) {
        Require(GeometryConfigurationKey(other) != key, std::string("a geometry configuration differing in ") + name + " produced the same draw key");
    }
    Require(&PositionExportProgram(draw.programs, draw.roles, 1u) == &draw.programs[2], "the GS position export layout was not read from the copy program that exports the GS vertices");
    Require(&PositionExportProgram(draw.programs, draw.roles, 0u) == &draw.programs[0], "the ES position export layout was not read from the ES program");
    Require(&PositionExportProgram(draw.programs, draw.roles, 2u) == &draw.programs[2], "the copy program's position export layout was not read from itself");
    const std::vector<DrawProgram> alone{draw.programs[0], draw.programs[1]};
    const std::vector<ProgramRole> aloneRoles{ProgramRole::Main, ProgramRole::Geometry};
    Require(&PositionExportProgram(alone, aloneRoles, 1u) == &alone[1], "a geometry program without a following copy program read its position export layout from another program");
}

}

int main() {
    try {
        ShaderRecompiler::SetGcnGuestShaders(true);
        RequireCopyLayout();
        RequireStageDecode();
        RequireStepRateDecode();
        RequireProgramDecode();
        ShaderRecompiler::SetGcnGuestShaders(false);
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!device->GeometryLimits()) {
            std::puts("GCN geometry: skipped, the device has no geometry shaders");
            return VulkanTestSkipped;
        }
        ShaderRecompiler::SetGcnGuestShaders(true);
        RequireGeometryMessages(device->Target());
        RequireQuads(*device, GcnGeometry, GeometryUserData, {80u, 48u});
        RequireLoadOverVertexOffset(*device);
        RequireInstanceStepRate(*device, 1u, 80u, 48u);
        RequireInstanceStepRate(*device, 2u, 144u, 80u);
        RequireInstanceStepRate(*device, 3u, 208u, 48u);
        ShaderRecompiler::SetGcnGuestShaders(false);
        device.reset();
        std::puts("GCN geometry tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
