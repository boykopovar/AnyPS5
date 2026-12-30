#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BindlessTable.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DescriptorValidation.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Pipeline.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "ControlFlow/RequestSerializer.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "Recompiler.hpp"
#include "PipelineSpecialization.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context Context(const VulkanDevice& device) {
        return device.graphicsContext();
    }
};

}

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Format8888UNorm = 56;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t TextureSide = 4;
constexpr std::uint32_t Float4 = 77;
constexpr std::uint32_t IndexOnly = 1u << 28u;
constexpr std::uint32_t Identity = 0xfacu;
constexpr std::uint32_t OpaqueIdentity = 4u | (5u << 3u) | (6u << 6u) | (1u << 9u);
constexpr std::uint32_t RedOnly = 4u | (1u << 9u);
constexpr std::byte Unwritten{0x40};
constexpr std::array<std::uint8_t, 4> Texel{0x20u, 0x60u, 0xa0u, 0xe0u};
constexpr std::uint32_t FirstValueRegister = 12;
constexpr std::uint32_t MaxValueRegisters = 16;

alignas(256) constexpr std::array<std::uint32_t, 16> VertexSampleCode{
    0xe00c2000u, 0x80020105u, 0x7e0e02f0u, 0x7e1002f0u, 0xf09c0f08u, 0x00a30907u, 0xbf8c3f70u, 0xf80008cfu, 0x0c030201u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 16> UnbasedVertexSampleCode{
    0xe00c2000u, 0x80000105u, 0x7e0e02f0u, 0x7e1002f0u, 0xf09c0f08u, 0x00610907u, 0xbf8c3f70u, 0xf80008cfu, 0x0c030201u, 0xbf810000u,
};
alignas(256) std::array<std::uint32_t, 64> PixelCode{};
alignas(256) std::array<std::uint8_t, 4096> Texels{};
alignas(256) std::array<float, 16> Positions{};
alignas(256) std::array<std::byte, 1024> ColorMemory{};
alignas(256) std::array<std::byte, 1024> SecondColorMemory{};
alignas(256) std::array<std::uint32_t, 12> Records{3u, 1u, 0u, 0u, 3u, 1u, 1u, 0u, 3u, 1u, 2u, 0u};
alignas(256) std::array<std::uint32_t, 8> SelectorRecords{};
constexpr std::uint32_t RecordWord = 16;
constexpr std::uint32_t VertexSelectorWord = 7;

struct Header {
    Shader shader{};
    ShaderUserData userData{};
};

alignas(8) Header VertexHeader{};
alignas(8) Header PixelHeader{};

struct State {
    std::string name;
    std::uint32_t vertexDstSel = Identity;
    std::uint32_t pixelDstSel = Identity;
};

struct Outcome {
    std::string text;
    std::size_t covered = 0;
    std::set<std::array<std::uint8_t, 4>> colors;
};

std::uint64_t Address(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

std::vector<std::uint32_t> PixelProgram(std::uint32_t values) {
    std::vector<std::uint32_t> code{0x7e0402f0u, 0x7e0602f0u, 0xf09c0f08u, 0x00400802u, 0xbf8c3f70u};
    for (std::uint32_t value = 0; value < values; ++value) code.push_back(0x06101000u | (FirstValueRegister + value));
    code.insert(code.end(), {0xf800180fu, 0x0b0a0908u, 0xbf810000u});
    return code;
}

float Value(std::uint32_t index) {
    return static_cast<float>(index + 1u) / 64.0f;
}

std::array<std::uint32_t, 8> TextureDescriptor(std::uint32_t dstSel) {
    const auto address = Address(Texels.data());
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format8888UNorm << 20u) | (((TextureSide - 1u) & 3u) << 30u),
        ((TextureSide - 1u) >> 2u) | ((TextureSide - 1u) << 14u),
        dstSel | (Type2D << 28u),
        0u, 0u, 0u, 0u,
    };
}

constexpr std::array<std::uint32_t, 4> Sampler{2u | (2u << 3u) | (2u << 6u), 0u, 0u, 0u};

std::array<std::uint32_t, 4> PositionDescriptor() {
    const auto address = Address(Positions.data());
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (16u << 16u), 3u, Identity | (Float4 << 12u) | IndexOnly};
}

std::vector<std::uint32_t> VertexUserData(std::uint32_t dstSel) {
    std::vector<std::uint32_t> words(16, 0u);
    const auto position = PositionDescriptor();
    const auto texture = TextureDescriptor(dstSel);
    std::copy(position.begin(), position.end(), words.begin());
    std::copy(texture.begin(), texture.end(), words.begin() + 4);
    std::copy(Sampler.begin(), Sampler.end(), words.begin() + 12);
    return words;
}

std::vector<std::uint32_t> PixelUserData(std::uint32_t dstSel, std::uint32_t values) {
    std::vector<std::uint32_t> words(FirstValueRegister + values, 0u);
    const auto texture = TextureDescriptor(dstSel);
    std::copy(texture.begin(), texture.end(), words.begin());
    std::copy(Sampler.begin(), Sampler.end(), words.begin() + 8);
    for (std::uint32_t value = 0; value < values; ++value) words[FirstValueRegister + value] = std::bit_cast<std::uint32_t>(Value(value));
    return words;
}

struct Layout {
    std::uint32_t values = 0;
    std::uint32_t vertexPush = 0;
    std::uint32_t vertexRuntimePush = 0;
    std::uint32_t pixelPush = 0;
    std::uint32_t setStorageBuffers = 0;
    std::uint32_t stageResources = 0;
    std::uint32_t runtimePixelResources = 0;
    bool pixelSpills = false;
};

std::uint32_t StorageBuffers(const ShaderRecompiler::RecompileResult& result) {
    std::uint32_t count = 0;
    for (const auto& binding : result.bindings) count += binding.kind == ShaderRecompiler::DescriptorKind::StorageBuffer ? binding.count : 0u;
    return count;
}

std::uint32_t Resources(const ShaderRecompiler::RecompileResult& result) {
    std::uint32_t count = 0;
    for (const auto& binding : result.bindings) count += binding.kind == ShaderRecompiler::DescriptorKind::Sampler ? 0u : binding.count;
    return count;
}

bool ShaderData(const ShaderRecompiler::RecompileResult& result) {
    return std::ranges::any_of(result.bindings, [](const ShaderRecompiler::DescriptorBinding& binding) { return binding.role == ShaderRecompiler::DescriptorRole::ShaderData; });
}

Layout Measure(AgcDriver::VulkanDevice& device) {
    auto target = device.Target();
    target.registrationModules = false;
    const auto vertexWords = VertexUserData(Identity);
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{Address(UnbasedVertexSampleCode.data()), std::as_bytes(std::span(UnbasedVertexSampleCode))}}};
    const auto vertex = [&](bool specialized) {
        ShaderRecompiler::RecompileRequest request{
            {ShaderStage::Vertex, Address(UnbasedVertexSampleCode.data()), UnbasedVertexSampleCode, 0, {}},
            {64, 0, vertexWords, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
            target,
            {0, 0, 0, 124}
        };
        request.graphics = ShaderRecompiler::GraphicsCompileContext{0u, {}, std::nullopt, std::nullopt, {}};
        request.graphics->specializedImageSelectors = specialized;
        request.useCache = false;
        return ShaderRecompiler::Recompile(request);
    };
    const auto pixel = [&](std::uint32_t values, std::uint32_t pushBytes) {
        const auto code = PixelProgram(values);
        const auto words = PixelUserData(Identity, values);
        const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{0x7000000u, std::as_bytes(std::span(code))}}};
        ShaderRecompiler::ShaderPixelStageInfo info{};
        info.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PerspectiveCenter);
        info.hasPerspectiveCenterVgpr = true;
        info.targetOutputMode[0] = 9u;
        info.targetExportMapping.fill(0xe4u);
        ShaderRecompiler::RecompileRequest request{
            {ShaderStage::Fragment, 0x7000000u, code, 0, {}},
            {64, 0, words, std::nullopt, info, std::nullopt, memory},
            target,
            {0, 0, 0, pushBytes}
        };
        request.graphics = ShaderRecompiler::GraphicsCompileContext{0u, {}, std::nullopt, std::nullopt, {}};
        request.graphics->specializedImageSelectors = true;
        request.useCache = false;
        return ShaderRecompiler::Recompile(request);
    };
    Layout layout;
    const auto specializedVertex = vertex(true);
    const auto runtimeVertex = vertex(false);
    layout.vertexPush = static_cast<std::uint32_t>(specializedVertex.pushConstants.size());
    layout.vertexRuntimePush = static_cast<std::uint32_t>(runtimeVertex.pushConstants.size());
    const auto base = static_cast<std::uint32_t>(pixel(0u, 128u).pushConstants.size()) / 4u;
    const auto room = (128u - layout.vertexPush) / 4u;
    Require(room > base && room - base <= MaxValueRegisters, "the pixel program cannot be sized to fill the push constants the vertex program leaves: " + std::to_string(room) + " dwords of room, " + std::to_string(base) + " used without values");
    layout.values = room - base;
    const auto fitted = pixel(layout.values, 128u - layout.vertexPush);
    Require(fitted.pushConstants.size() == 128u - layout.vertexPush && !ShaderData(fitted), "the sized pixel program does not exactly fill the push constants the specialized vertex program leaves");
    layout.pixelPush = static_cast<std::uint32_t>(fitted.pushConstants.size());
    const auto runtimePixel = pixel(layout.values, 128u - layout.vertexRuntimePush);
    layout.pixelSpills = layout.vertexRuntimePush > layout.vertexPush && ShaderData(runtimePixel);
    layout.setStorageBuffers = StorageBuffers(specializedVertex) + StorageBuffers(fitted);
    layout.stageResources = std::max(Resources(specializedVertex), Resources(fitted) + 1u);
    layout.runtimePixelResources = Resources(runtimePixel);
    return layout;
}

void Registered(Header& header, const std::uint32_t* code, std::size_t bytes, std::uint8_t type) {
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18u;
    header.shader.header_size = sizeof(Header);
    header.shader.shader_size = static_cast<std::uint32_t>(bytes);
    header.shader.code = code;
    header.shader.type = type;
    header.shader.user_data = &header.userData;
    AgcDriverRegisterShader_nid_postfix(&header.shader);
}

void Append(std::vector<std::uint32_t>& commands, std::uint32_t opcode, std::initializer_list<std::uint32_t> payload) {
    commands.push_back(0xc0000000u | (static_cast<std::uint32_t>(payload.size() - 1) << 16u) | (opcode << 8u));
    commands.insert(commands.end(), payload);
}

struct DrawShape {
    bool secondColorTarget = false;
    bool indirectRecords = false;
    std::uint32_t records = 2;
    bool vertexSelectorRecords = false;
};

std::vector<std::uint32_t> DrawCommands(const State& state, std::uint32_t values, const DrawShape& shape) {
    const auto color = reinterpret_cast<std::uintptr_t>(ColorMemory.data());
    const auto vertex = reinterpret_cast<std::uintptr_t>(VertexSampleCode.data());
    const auto pixel = reinterpret_cast<std::uintptr_t>(PixelCode.data());
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> context{
        {0x2d5, 0x2000},
        {0x1b6, 0}, {0x207, 0}, {0x200, 0}, {0x203, 0x800},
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
        {0x318, static_cast<std::uint32_t>(color >> 8u)}, {0x390, static_cast<std::uint32_t>(color >> 40u)},
        {0x10f, std::bit_cast<std::uint32_t>(32.0f)}, {0x110, std::bit_cast<std::uint32_t>(32.0f)},
        {0x111, std::bit_cast<std::uint32_t>(-2.0f)}, {0x112, std::bit_cast<std::uint32_t>(2.0f)},
        {0x113, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0},
        {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)},
        {0x2fe, 0}, {0x302, 0}, {0x306, 0}, {0x30a, 0},
    };
    std::vector<std::uint32_t> commands;
    Append(commands, 0x79, {0x242, 4});
    for (const auto& [offset, value] : context) Append(commands, 0x69, {offset, value});
    if (shape.secondColorTarget) {
        const auto second = reinterpret_cast<std::uintptr_t>(SecondColorMemory.data());
        for (const auto& [offset, value] : std::initializer_list<std::pair<std::uint32_t, std::uint32_t>>{
                 {0x8e, 0xff}, {0x8f, 0xff}, {0x1c5, 9u | (9u << 4u)}, {0x32b, 0x28028}, {0x32a, 0}, {0x32c, 0},
                 {0x3b1, (63u << 14u) | 3u}, {0x3b9, 0x9000000}, {0x1e1, 0},
                 {0x327, static_cast<std::uint32_t>(second >> 8u)}, {0x391, static_cast<std::uint32_t>(second >> 40u)}}) {
            Append(commands, 0x69, {offset, value});
        }
    }
    auto vertexWords = VertexUserData(state.vertexDstSel);
    if (shape.indirectRecords) vertexWords.resize(RecordWord + 1u, 0u);
    const auto pixelWords = PixelUserData(state.pixelDstSel, values);
    for (const auto& [offset, value] : std::initializer_list<std::pair<std::uint32_t, std::uint32_t>>{
             {0xc8, static_cast<std::uint32_t>(vertex >> 8u)}, {0xc9, static_cast<std::uint32_t>(vertex >> 40u)}, {0x8b, static_cast<std::uint32_t>(vertexWords.size()) << 1u},
             {0x008, static_cast<std::uint32_t>(pixel >> 8u)}, {0x009, static_cast<std::uint32_t>(pixel >> 40u)}, {0x00b, static_cast<std::uint32_t>(pixelWords.size()) << 1u}}) {
        Append(commands, 0x76, {offset, value});
    }
    for (std::uint32_t k = 0; k < vertexWords.size(); ++k) Append(commands, 0x76, {0x08c + k, vertexWords[k]});
    for (std::uint32_t k = 0; k < pixelWords.size(); ++k) Append(commands, 0x76, {0x00c + k, pixelWords[k]});
    if (!shape.indirectRecords) {
        Append(commands, 0x2d, {3, 2});
        return commands;
    }
    const auto records = reinterpret_cast<std::uintptr_t>(shape.vertexSelectorRecords ? SelectorRecords.data() : Records.data());
    Append(commands, 0x11, {1, static_cast<std::uint32_t>(records), static_cast<std::uint32_t>(records >> 32u)});
    Append(commands, 0x2c, {0, 0x08c + (shape.vertexSelectorRecords ? VertexSelectorWord : RecordWord), 0x280, 0x280, shape.records, 0, 0, 16, 2});
    return commands;
}

std::array<float, 4> Corner(std::uint32_t vertex) {
    return vertex == 0u ? std::array<float, 4>{-1.0f, -1.0f, 0.0f, 1.0f} : vertex == 1u ? std::array<float, 4>{-0.5f, -1.0f, 0.0f, 1.0f} : std::array<float, 4>{-1.0f, -0.5f, 0.0f, 1.0f};
}

Outcome Draw(const State& state, std::uint32_t values, const DrawShape& shape = {}) {
    for (std::uint32_t vertex = 0; vertex < 3u; ++vertex) {
        const auto corner = Corner(vertex);
        std::copy(corner.begin(), corner.end(), Positions.begin() + vertex * 4u);
    }
    ColorMemory.fill(Unwritten);
    SecondColorMemory.fill(Unwritten);
    auto commands = DrawCommands(state, values, shape);
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, state.name + ": the draw submission failed");
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(ColorMemory.data()), ColorMemory.size());
    Outcome outcome;
    std::ostringstream text;
    text << state.name << ':';
    for (std::size_t at = 0; at < ColorMemory.size(); at += 4u) {
        const std::array<std::uint8_t, 4> pixel{std::to_integer<std::uint8_t>(ColorMemory[at]), std::to_integer<std::uint8_t>(ColorMemory[at + 1u]), std::to_integer<std::uint8_t>(ColorMemory[at + 2u]), std::to_integer<std::uint8_t>(ColorMemory[at + 3u])};
        char word[10];
        std::snprintf(word, sizeof(word), " %02x%02x%02x%02x", pixel[0], pixel[1], pixel[2], pixel[3]);
        text << word;
        if (pixel == std::array<std::uint8_t, 4>{0x40u, 0x40u, 0x40u, 0x40u}) continue;
        ++outcome.covered;
        outcome.colors.insert(pixel);
    }
    outcome.text = text.str();
    return outcome;
}

std::vector<State> States() {
    return {
        {"vertex T# XYZW, pixel T# XYZW"},
        {"vertex T# X001, pixel T# XYZW", RedOnly},
        {"vertex T# XYZ1, pixel T# XYZW", OpaqueIdentity},
        {"vertex T# XYZW, pixel T# X001", Identity, RedOnly},
        {"vertex T# X001, pixel T# X001", RedOnly, RedOnly},
    };
}

void Expect(const Outcome& outcome, const std::string& name, const std::array<std::uint8_t, 4>& color) {
    Require(outcome.covered != 0u, name + ": the draw wrote no pixels");
    for (const auto& pixel : outcome.colors) {
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const auto difference = static_cast<int>(pixel[component]) - static_cast<int>(color[component]);
            Require(difference >= -1 && difference <= 1, name + ": component " + std::to_string(component) + " is " + std::to_string(pixel[component]) + ", expected " + std::to_string(color[component]));
        }
    }
}

void RequireColors(const std::map<std::string, Outcome>& outcomes, std::uint32_t values) {
    float added = 0.0f;
    for (std::uint32_t value = 0; value < values; ++value) added += Value(value);
    const auto red = [&](float base) { return static_cast<std::uint8_t>(std::min(255.0f, (base + added) * 255.0f + 0.5f)); };
    const std::array<std::uint8_t, 4> full{red(Texel[0] / 255.0f), Texel[1], Texel[2], Texel[3]};
    const std::array<std::uint8_t, 4> redOnly{red(Texel[0] / 255.0f), 0u, 0u, 0xffu};
    for (const auto& state : States()) Expect(outcomes.at(state.name), state.name, state.pixelDstSel == RedOnly ? redOnly : full);
    const auto& base = outcomes.at("vertex T# XYZW, pixel T# XYZW");
    const auto& constant = outcomes.at("vertex T# X001, pixel T# XYZW");
    const auto& opaque = outcomes.at("vertex T# XYZ1, pixel T# XYZW");
    Require(base.covered < constant.covered && opaque.covered == constant.covered, "the vertex T#'s alpha did not scale the triangle: " + std::to_string(constant.covered) + " pixels with X001, " + std::to_string(opaque.covered) + " with XYZ1, " + std::to_string(base.covered) + " with XYZW and alpha 0xe0");
    Require(outcomes.at("vertex T# X001, pixel T# X001").covered == constant.covered && outcomes.at("vertex T# XYZW, pixel T# X001").covered == base.covered, "the pixel T# changed the coverage");
}

struct Restarts {
    std::uint64_t draws = 0;
    std::uint64_t records = 0;
    std::uint64_t inserted = 0;
    std::uint64_t recordChecks = 0;
    std::uint64_t overLimit = 0;
};

Restarts TakeRestarts() {
    const auto counters = AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
    return {counters.selectorRestarts, counters.recordSelectorRebuilds, counters.variantsInserted, counters.recordDescriptorChecks, counters.recordsOverLimit};
}

Restarts Since(const Restarts& before) {
    const auto now = TakeRestarts();
    return {now.draws - before.draws, now.records - before.records, now.inserted - before.inserted, now.recordChecks - before.recordChecks, now.overLimit - before.overLimit};
}

ShaderRecompiler::DescriptorBinding StorageBinding(std::uint32_t binding, std::uint32_t count, ShaderRecompiler::DescriptorRole role) {
    return {ShaderRecompiler::DescriptorKind::StorageBuffer, role, ShaderRecompiler::RuntimeAbi::DescriptorSet, binding, count, {}};
}

ShaderRecompiler::DescriptorBinding ImageBinding(ShaderRecompiler::DescriptorKind kind, std::uint32_t binding, std::uint32_t count) {
    const auto role = kind == ShaderRecompiler::DescriptorKind::Sampler ? ShaderRecompiler::DescriptorRole::GuestSamplers : ShaderRecompiler::DescriptorRole::GuestImages;
    return {kind, role, ShaderRecompiler::RuntimeAbi::DescriptorSet, binding, count, {}};
}

void TypedFitCheck() {
    using Kind = ShaderRecompiler::DescriptorKind;
    using Role = ShaderRecompiler::DescriptorRole;
    using AgcDriver::Graphics::CompiledShader;
    AgcDriver::Graphics::Context context{};
    context.limits.maxPerStageDescriptorStorageBuffers = 8u;
    context.limits.maxPerStageResources = 64u;
    context.limits.maxDescriptorSetStorageBuffers = 8u;
    context.limits.maxPerStageDescriptorSamplers = 4u;
    context.limits.maxPerStageDescriptorSampledImages = 4u;
    context.limits.maxPerStageDescriptorStorageImages = 8u;
    context.limits.maxDescriptorSetSamplers = 6u;
    context.limits.maxDescriptorSetSampledImages = 6u;
    context.limits.maxDescriptorSetStorageImages = 12u;
    context.storageBufferUpdateAfterBind = true;
    const auto fits = [&](const ShaderRecompiler::RecompileResult& vertex, const ShaderRecompiler::RecompileResult& pixel) {
        const std::array<CompiledShader, 2> stages{{{ShaderStage::Vertex, &vertex, 0u}, {ShaderStage::Fragment, &pixel, 0u}}};
        return AgcDriver::Graphics::DrawDescriptorsFit(context, stages, 1u);
    };
    const auto stage = [](std::initializer_list<ShaderRecompiler::DescriptorBinding> bindings) {
        ShaderRecompiler::RecompileResult result;
        result.bindings = bindings;
        return result;
    };
    const auto empty = stage({});
    Require(fits(empty, stage({ImageBinding(Kind::StorageImage, 0u, 8u)})), "eight storage images at a per-stage limit of eight did not fit");
    Require(!fits(empty, stage({ImageBinding(Kind::StorageImage, 0u, 9u)})), "nine storage images over a per-stage storage image limit of eight fitted");
    Require(fits(empty, stage({ImageBinding(Kind::SampledImage, 0u, 4u), ImageBinding(Kind::Sampler, 1u, 4u)})), "four sampled images and four samplers at per-stage limits of four did not fit");
    Require(!fits(empty, stage({ImageBinding(Kind::SampledImage, 0u, 5u)})), "five sampled images over a per-stage sampled image limit of four fitted");
    Require(!fits(empty, stage({ImageBinding(Kind::Sampler, 0u, 5u)})), "five samplers over a per-stage sampler limit of four fitted");
    Require(!fits(stage({ImageBinding(Kind::SampledImage, 0u, 4u)}), stage({ImageBinding(Kind::SampledImage, 1u, 3u)})), "seven sampled images over a layout limit of six fitted");
    Require(!fits(stage({ImageBinding(Kind::Sampler, 0u, 4u)}), stage({ImageBinding(Kind::Sampler, 1u, 3u)})), "seven samplers over a layout limit of six fitted");
    Require(!fits(stage({ImageBinding(Kind::StorageImage, 0u, 6u)}), stage({ImageBinding(Kind::StorageImage, 1u, 7u)})), "thirteen storage images over a layout limit of twelve fitted");
    Require(fits(stage({ImageBinding(Kind::StorageImage, 0u, 6u)}), stage({ImageBinding(Kind::StorageImage, 1u, 6u)})), "twelve storage images at a layout limit of twelve did not fit");
    context.samplerTableCapacity = 2u;
    context.samplerTableUpdateAfterBind = true;
    context.descriptorIndexingLimits.maxPerStageDescriptorUpdateAfterBindSamplers = 4u;
    context.descriptorIndexingLimits.maxPerStageDescriptorUpdateAfterBindStorageBuffers = 8u;
    context.descriptorIndexingLimits.maxPerStageDescriptorUpdateAfterBindStorageImages = 16u;
    context.descriptorIndexingLimits.maxPerStageUpdateAfterBindResources = 64u;
    context.descriptorIndexingLimits.maxDescriptorSetUpdateAfterBindSamplers = 6u;
    context.descriptorIndexingLimits.maxDescriptorSetUpdateAfterBindStorageBuffers = 2u;
    context.descriptorIndexingLimits.maxDescriptorSetUpdateAfterBindStorageImages = 16u;
    const ShaderRecompiler::DescriptorBinding table{Kind::Sampler, Role::SamplerTable, ShaderRecompiler::RuntimeAbi::DescriptorSet, 40u, 1u, {}};
    const auto pooled = stage({table, StorageBinding(0u, 1u, Role::GuestBuffers)});
    Require(fits(pooled, stage({StorageBinding(8u, 2u, Role::GuestBuffers), ImageBinding(Kind::StorageImage, 9u, 8u), ImageBinding(Kind::StorageImage, 10u, 1u)})), "nine storage images in an update-after-bind pool fitted neither the per-stage update-after-bind limit of sixteen nor three storage buffers the larger of the layout limits of eight and two");
    context.descriptorIndexingLimits.maxPerStageDescriptorUpdateAfterBindStorageImages = 4u;
    Require(!fits(pooled, stage({StorageBinding(8u, 2u, Role::GuestBuffers), ImageBinding(Kind::StorageImage, 9u, 8u), ImageBinding(Kind::StorageImage, 10u, 1u)})), "nine storage images in an update-after-bind pool fitted over the larger of the per-stage limits of eight and four");
    context.descriptorIndexingLimits.maxPerStageDescriptorUpdateAfterBindStorageImages = 16u;
    Require(!fits(pooled, stage({StorageBinding(8u, 8u, Role::GuestBuffers)})), "nine storage buffers in an update-after-bind pool fitted over the larger of the layout limits of eight and two");
}

bool LayoutAccepted(const AgcDriver::Graphics::Context& context, std::span<const VkDescriptorSetLayoutBinding> layout) {
    try {
        AgcDriver::Graphics::ValidateDescriptorLayout(context, layout, true);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

void UpdateAfterBindPoolLimits() {
    using Kind = ShaderRecompiler::DescriptorKind;
    using Role = ShaderRecompiler::DescriptorRole;
    AgcDriver::Graphics::Context context{};
    context.limits.maxPerStageDescriptorStorageBuffers = 8u;
    context.limits.maxPerStageResources = 4u;
    context.limits.maxDescriptorSetStorageBuffers = 8u;
    context.limits.maxPerStageDescriptorSamplers = 8u;
    context.limits.maxPerStageDescriptorSampledImages = 8u;
    context.limits.maxPerStageDescriptorStorageImages = 8u;
    context.limits.maxDescriptorSetSamplers = 8u;
    context.limits.maxDescriptorSetSampledImages = 8u;
    context.limits.maxDescriptorSetStorageImages = 32u;
    auto& indexed = context.descriptorIndexingLimits;
    indexed.maxPerStageDescriptorUpdateAfterBindStorageBuffers = 8u;
    indexed.maxPerStageUpdateAfterBindResources = 64u;
    indexed.maxDescriptorSetUpdateAfterBindStorageBuffers = 2u;
    indexed.maxPerStageDescriptorUpdateAfterBindSamplers = 8u;
    indexed.maxPerStageDescriptorUpdateAfterBindSampledImages = 8u;
    indexed.maxPerStageDescriptorUpdateAfterBindStorageImages = 16u;
    indexed.maxDescriptorSetUpdateAfterBindSamplers = 8u;
    indexed.maxDescriptorSetUpdateAfterBindSampledImages = 8u;
    indexed.maxDescriptorSetUpdateAfterBindStorageImages = 32u;
    context.storageBufferUpdateAfterBind = true;
    ShaderRecompiler::RecompileResult pixel;
    pixel.bindings = {StorageBinding(32u, 3u, Role::GuestBuffers), ImageBinding(Kind::SampledImage, 33u, 2u)};
    const std::array<AgcDriver::Graphics::CompiledShader, 1> stages{{{ShaderStage::Fragment, &pixel, 0u}}};
    const auto fits = [&] { return AgcDriver::Graphics::DrawDescriptorsFit(context, stages, 0u); };
    std::vector<VkDescriptorSetLayoutBinding> layout{{32u, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3u, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}, {33u, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 2u, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
    Require(fits(), "three storage buffers in an update-after-bind pool that their stage's five resources start did not fit the larger of the layout limits of eight and two");
    Require(LayoutAccepted(context, layout), "the descriptor layout validator rejected three storage buffers in an update-after-bind pool under the larger of the layout limits of eight and two");
    context.storageBufferUpdateAfterBind = false;
    Require(fits(), "aggregate overflow alone rejected storage buffers without the update-after-bind feature");
    context.storageBufferUpdateAfterBind = true;
    context.limits.maxPerStageResources = 64u;
    context.samplerTableCapacity = 1u;
    context.samplerTableUpdateAfterBind = true;
    pixel.bindings.push_back({Kind::Sampler, Role::SamplerTable, ShaderRecompiler::RuntimeAbi::DescriptorSet, 34u, 1u, {}});
    layout.push_back({34u, VK_DESCRIPTOR_TYPE_SAMPLER, 1u, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr});
    Require(fits(), "three storage buffers in an update-after-bind pool that a sampler table starts did not fit the larger of the layout limits of eight and two");
    Require(LayoutAccepted(context, layout), "the descriptor layout validator rejected three storage buffers in an update-after-bind pool that a sampler table starts, under the larger of the layout limits of eight and two");
    pixel.bindings.push_back(ImageBinding(Kind::StorageImage, 35u, 9u));
    layout.push_back({35u, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 9u, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr});
    Require(!fits(), "a single binding of nine storage images fitted over the builder's regular per-binding limit of eight");
    pixel.bindings.back().count = 8u;
    layout.back().descriptorCount = 8u;
    pixel.bindings.push_back(ImageBinding(Kind::StorageImage, 37u, 1u));
    layout.push_back({37u, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1u, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr});
    Require(fits(), "nine storage images in an update-after-bind pool did not fit the larger of the per-stage limits of eight and sixteen");
    Require(LayoutAccepted(context, layout), "the descriptor layout validator rejected nine storage images in an update-after-bind pool under the larger of the per-stage limits of eight and sixteen");
    pixel.bindings.back().count = 9u;
    layout.back().descriptorCount = 9u;
    Require(!fits() && !LayoutAccepted(context, layout), "seventeen storage images in an update-after-bind pool were accepted over the larger of the per-stage limits of eight and sixteen");
    pixel.bindings.back().count = 1u;
    layout.back().descriptorCount = 1u;
    pixel.bindings.push_back(StorageBinding(36u, 6u, Role::GuestBuffers));
    layout.push_back({36u, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 6u, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr});
    Require(!fits() && !LayoutAccepted(context, layout), "nine storage buffers in an update-after-bind pool were accepted over the larger of the per-stage limits of eight and eight");
}

int FitCheck() {
    using Role = ShaderRecompiler::DescriptorRole;
    using AgcDriver::Graphics::CompiledShader;
    AgcDriver::Graphics::Context context{};
    context.limits.maxPerStageDescriptorStorageBuffers = 3u;
    context.limits.maxPerStageResources = 16u;
    context.limits.maxDescriptorSetStorageBuffers = 64u;
    context.descriptorIndexingLimits.maxPerStageDescriptorUpdateAfterBindStorageBuffers = 8u;
    context.descriptorIndexingLimits.maxPerStageUpdateAfterBindResources = 32u;
    context.descriptorIndexingLimits.maxDescriptorSetUpdateAfterBindStorageBuffers = 64u;
    context.storageBufferUpdateAfterBind = true;
    ShaderRecompiler::RecompileResult vertex;
    vertex.bindings = {StorageBinding(0u, 1u, Role::GuestBuffers)};
    ShaderRecompiler::RecompileResult pixel;
    pixel.bindings = {StorageBinding(8u, 2u, Role::GuestBuffers)};
    pixel.functionLdsBuffer = true;
    auto spilledPixel = pixel;
    spilledPixel.bindings.push_back(StorageBinding(9u, 1u, Role::ShaderData));
    const auto fits = [&](std::initializer_list<CompiledShader> stages, std::uint32_t colors = 1u) { return AgcDriver::Graphics::DrawDescriptorsFit(context, std::span<const CompiledShader>(stages.begin(), stages.size()), colors); };
    Require(fits({{ShaderStage::Vertex, &vertex, 0u}, {ShaderStage::Fragment, &pixel, 0u}}), "a pixel stage at the per-stage storage buffer limit with its function LDS buffer did not fit");
    Require(!fits({{ShaderStage::Vertex, &vertex, 0u}, {ShaderStage::Fragment, &spilledPixel, 0u}}), "a pixel stage one storage buffer over the per-stage limit, counting its function LDS buffer, fitted");
    auto noLds = spilledPixel;
    noLds.functionLdsBuffer = false;
    Require(fits({{ShaderStage::Vertex, &vertex, 0u}, {ShaderStage::Fragment, &noLds, 0u}}), "a pixel stage at the per-stage storage buffer limit without a function LDS buffer did not fit");
    ShaderRecompiler::RecompileResult mesh;
    mesh.bindings = {StorageBinding(0u, 2u, Role::GuestBuffers)};
    mesh.meshWindowBuffer = true;
    auto spilledMesh = mesh;
    spilledMesh.bindings.push_back(StorageBinding(1u, 1u, Role::ShaderData));
    Require(fits({{ShaderStage::Mesh, &mesh, 0u}, {ShaderStage::Fragment, &noLds, 0u}}), "a mesh stage at the per-stage storage buffer limit with its window buffer did not fit");
    Require(!fits({{ShaderStage::Mesh, &spilledMesh, 0u}, {ShaderStage::Fragment, &noLds, 0u}}), "a mesh stage one storage buffer over the per-stage limit, counting its window buffer, fitted");
    ShaderRecompiler::RecompileResult control;
    control.bindings = {StorageBinding(2u, 3u, Role::GuestBuffers)};
    ShaderRecompiler::RecompileResult evaluation;
    evaluation.bindings = {StorageBinding(4u, 3u, Role::GuestBuffers)};
    auto spilledEvaluation = evaluation;
    spilledEvaluation.bindings.push_back(StorageBinding(5u, 1u, Role::ShaderData));
    const auto tessellation = [&](const ShaderRecompiler::RecompileResult& domain) { return fits({{ShaderStage::Vertex, &vertex, 0u}, {ShaderStage::TessellationControl, &control, 0u}, {ShaderStage::TessellationEvaluation, &domain, 0u}, {ShaderStage::Fragment, &noLds, 0u}}); };
    Require(tessellation(evaluation), "tessellation stages at the direct per-stage storage buffer limit did not fit");
    Require(tessellation(spilledEvaluation), "a tessellation evaluation stage over the direct limit did not take the update-after-bind limits on a device with storage buffer update-after-bind");
    auto fourBuffers = noLds;
    fourBuffers.bindings.push_back(StorageBinding(10u, 1u, Role::GuestBuffers));
    Require(fits({{ShaderStage::Vertex, &vertex, 0u}, {ShaderStage::Fragment, &fourBuffers, 0u}}), "a pixel stage over the direct per-stage limit and under the update-after-bind limit did not fit on a device with storage buffer update-after-bind");
    context.storageBufferUpdateAfterBind = false;
    Require(!tessellation(spilledEvaluation), "a tessellation evaluation stage whose spilled data crosses the direct per-stage limit fitted on a device without storage buffer update-after-bind");
    Require(!fits({{ShaderStage::Vertex, &vertex, 0u}, {ShaderStage::Fragment, &fourBuffers, 0u}}), "a pixel stage over the direct per-stage limit and under the update-after-bind limit fitted on a device without storage buffer update-after-bind");
    Require(fits({{ShaderStage::Vertex, &vertex, 0u}, {ShaderStage::Fragment, &noLds, 0u}}) && tessellation(evaluation), "a layout within the direct limits did not fit on a device without storage buffer update-after-bind");
    TypedFitCheck();
    UpdateAfterBindPoolLimits();
    std::puts("runtime graphics fit check passed");
    return 0;
}

int TessellationGeometryFit() {
    const auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    using Role = ShaderRecompiler::DescriptorRole;
    const auto limits = AgcDriver::VulkanDeviceTestAccess::Context(*device).limits;
    if (limits.maxDescriptorSetStorageBuffers < 13u || limits.maxPerStageDescriptorStorageBuffers < 6u) {
        std::printf("runtime graphics tessellation geometry fit skipped, the capture pass needs 13 storage buffers and the mesh and pixel stages 6 each, and the device allows %u and %u per stage\n", limits.maxDescriptorSetStorageBuffers, limits.maxPerStageDescriptorStorageBuffers);
        return VulkanTestSkipped;
    }
    AgcDriver::VulkanDevice::ClampDescriptorLimitsForTest({0u, 0u, 24u, 0u, 0u, false});
    const auto buffers = [](std::uint32_t binding, std::uint32_t count) {
        ShaderRecompiler::RecompileResult result;
        result.bindings = {StorageBinding(binding, count, Role::GuestBuffers)};
        return result;
    };
    AgcDriver::Graphics::State state{};
    state.stages.path = AgcDriver::Graphics::ShaderPath::TessellationGeometry;
    state.stages.tessellation = ShaderRecompiler::TessellationConfiguration{};
    state.stages.tessellationGeometry = ShaderRecompiler::MeshConfiguration{};
    state.colors.resize(1u);
    const auto local = buffers(0u, 4u);
    const auto hull = buffers(4u, 4u);
    const auto domain = buffers(8u, 4u);
    const auto capture = buffers(12u, 1u);
    const auto mesh = buffers(16u, 6u);
    const auto pixel = buffers(24u, 6u);
    const auto fits = [&](const ShaderRecompiler::RecompileResult& geometry, const ShaderRecompiler::RecompileResult& meshStage) {
        const std::array<AgcDriver::Graphics::CompiledShader, 6> stages{{{ShaderStage::Vertex, &local, 0u}, {ShaderStage::TessellationControl, &hull, 0u}, {ShaderStage::TessellationEvaluation, &domain, 0u}, {ShaderStage::Geometry, &geometry, 0u}, {ShaderStage::Mesh, &meshStage, 0u}, {ShaderStage::Fragment, &pixel, 0u}}};
        return device->DrawDescriptorsFit(state, stages);
    };
    Require(fits(capture, mesh), "tessellation followed by a geometry stage, with 13 storage buffers in its capture pass and 12 in its mesh pass, did not fit a layout limit of 24 storage buffers on a device without storage buffer update-after-bind");
    const auto wideCapture = buffers(12u, 13u);
    Require(!fits(wideCapture, mesh), "a tessellation capture pass with 25 storage buffers fitted a layout limit of 24");
    const auto wideMesh = buffers(16u, 19u);
    Require(!fits(capture, wideMesh), "a mesh pass with 25 storage buffers fitted a layout limit of 24");
    std::puts("runtime graphics tessellation geometry fit passed");
    return 0;
}

int HeapFit() {
    Require(AgcDriver::Graphics::BindlessImagesRequested(), "--heap-fit needs APS5_BINDLESS_IMAGES=1");
    const auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    using Role = ShaderRecompiler::DescriptorRole;
    auto context = AgcDriver::VulkanDeviceTestAccess::Context(*device);
    if (context.bindlessTable == nullptr) {
        const auto& reason = device->BindlessUnsupportedReason();
        Require(!reason.empty(), "APS5_BINDLESS_IMAGES=1 did not create the descriptor heap on a device that supports it");
        if (std::getenv("ANYPS5_REQUIRE_VULKAN") != nullptr) throw std::runtime_error("the device lacks " + reason + " for the descriptor heap");
        std::printf("runtime graphics heap fit skipped, the device lacks %s for the descriptor heap\n", reason.c_str());
        return VulkanTestSkipped;
    }
    ShaderRecompiler::RecompileResult vertex;
    vertex.bindings = {StorageBinding(0u, 1u, Role::GuestBuffers)};
    ShaderRecompiler::RecompileResult pixel;
    pixel.bindings = {StorageBinding(32u, 1u, Role::GuestBuffers)};
    const std::array<AgcDriver::Graphics::CompiledShader, 2> stages{{{ShaderStage::Vertex, &vertex, 0u}, {ShaderStage::Fragment, &pixel, 0u}}};
    context.limits.maxDescriptorSetStorageBuffers = 2u;
    context.descriptorIndexingLimits.maxDescriptorSetUpdateAfterBindStorageBuffers = 2u;
    Require(AgcDriver::Graphics::DrawDescriptorsFit(context, stages, 1u), "two storage buffers without the descriptor heap did not fit a layout limit of two");
    pixel.bindlessHeap = true;
    const std::array<AgcDriver::Graphics::CompiledShader, 2> meshStages{{{ShaderStage::Mesh, &vertex, 0u}, {ShaderStage::Fragment, &pixel, 0u}}};
    Require(AgcDriver::Graphics::BindlessHeapStages(meshStages) == VK_SHADER_STAGE_FRAGMENT_BIT, "the heap was exposed to a mesh stage that does not read it");
    Require(!AgcDriver::Graphics::DrawDescriptorsFit(context, stages, 1u), "two storage buffers and the descriptor heap's header buffer fitted a layout limit of two");
    context.limits.maxDescriptorSetStorageBuffers = 3u;
    context.descriptorIndexingLimits.maxDescriptorSetUpdateAfterBindStorageBuffers = 3u;
    Require(AgcDriver::Graphics::DrawDescriptorsFit(context, stages, 1u), "two storage buffers and the descriptor heap's header buffer did not fit a layout limit of three");
    std::puts("runtime graphics heap fit passed");
    return 0;
}

const AgcDriver::VulkanDevice::DescriptorLimitsForTest* RecordLimits = nullptr;
const AgcDriver::VulkanDevice::DescriptorLimitsForTest* TightenedLimits = nullptr;

struct RecordSeen {
    std::vector<bool> fits;
    bool spills = false;
};

RecordSeen SeenRecords;

void ObserveRecord(const AgcDriver::VulkanDevice& device, const AgcDriver::Graphics::State& graphics, std::span<const AgcDriver::Graphics::CompiledShader> stages, std::uint32_t record) {
    if (record == 0u) {
        if (RecordLimits != nullptr) AgcDriver::VulkanDevice::ClampDescriptorLimitsForTest(*RecordLimits);
        return;
    }
    SeenRecords.fits.push_back(device.DrawDescriptorsFit(graphics, stages));
    SeenRecords.spills = SeenRecords.spills || std::ranges::any_of(stages, [](const AgcDriver::Graphics::CompiledShader& stage) { return stage.program != nullptr && ShaderData(*stage.program); });
    if (TightenedLimits != nullptr && record == 1u) AgcDriver::VulkanDevice::ClampDescriptorLimitsForTest(*TightenedLimits);
}

void CompareLines(const std::vector<std::string>& lines, const std::optional<std::string>& record, const std::optional<std::string>& compare) {
    if (record) {
        std::ofstream file(*record, std::ios::trunc);
        for (const auto& line : lines) file << line << '\n';
        Require(static_cast<bool>(file), "cannot write " + *record);
    } else if (compare) {
        std::ifstream file(*compare);
        Require(static_cast<bool>(file), "cannot read " + *compare);
        std::string line;
        std::size_t index = 0;
        std::size_t mismatches = 0;
        while (std::getline(file, line)) {
            Require(index < lines.size(), "the recorded results hold more states than this run");
            if (line != lines[index] && ++mismatches <= 4u) std::cerr << "recorded: " << line.substr(0, 200) << "\nthis run: " << lines[index].substr(0, 200) << '\n';
            ++index;
        }
        Require(index == lines.size(), "the recorded results hold fewer states than this run");
        Require(mismatches == 0u, std::to_string(mismatches) + " of " + std::to_string(lines.size()) + " states differ from the recorded results");
    }
}

}

int main(int argc, char** argv) {
    struct CacheDirectory {
        std::filesystem::path path;
        ~CacheDirectory() {
            if (path.empty()) return;
            std::error_code error;
            std::filesystem::remove_all(path, error);
        }
    } inputCache;
    try {
        const bool runtime = ShaderRecompiler::PipelineSpecialization::RuntimeGraphicsFields(false);
        std::vector<std::string_view> arguments(argv + 1, argv + argc);
        const auto option = [&](std::string_view name) { return std::ranges::find(arguments, name) != arguments.end(); };
        const auto value = [&](std::string_view name) -> std::optional<std::string> {
            const auto found = std::ranges::find(arguments, name);
            if (found == arguments.end() || found + 1 == arguments.end()) return std::nullopt;
            return std::string(*(found + 1));
        };
        if (option("--fit-check")) return FitCheck();
        if (option("--tessellation-geometry-fit")) return TessellationGeometryFit();
        if (option("--heap-fit")) return HeapFit();
        const auto record = value("--record");
        const auto compare = value("--compare");
        Require(!option("--record") || (record && !record->starts_with("--")), "--record needs a path");
        Require(!option("--compare") || (compare && !compare->starts_with("--")), "--compare needs a path");
        const auto clamp = value("--clamp").value_or("none");
        const auto scene = value("--scene").value_or("states");
        Require(!record || !runtime, "--record runs with specialized graphics fields, but APS5_RUNTIME_GRAPHICS_FIELDS is on");
        Require(!compare || runtime, "--compare runs with run-time graphics fields, but APS5_RUNTIME_GRAPHICS_FIELDS is off");
        Require(clamp == "none" || clamp == "set-storage-buffers" || clamp == "stage-resources" || clamp == "stage-resources-without-update-after-bind", "--clamp takes none, set-storage-buffers, stage-resources or stage-resources-without-update-after-bind");
        Require(scene == "states" || scene == "indirect-records" || scene == "indirect-records-over-limit" || scene == "indirect-records-tightened" || scene == "indirect-records-vertex-selector" || scene == "indirect-records-forwarded" || scene == "warm-then-clamp" || scene == "second-color-target", "--scene takes states, indirect-records, indirect-records-over-limit, indirect-records-tightened, indirect-records-vertex-selector, indirect-records-forwarded, warm-then-clamp or second-color-target");
        Require((!record && !compare) || scene == "states" || scene == "indirect-records", "--record and --compare apply only to --scene states and indirect-records");
        if (scene == "indirect-records-vertex-selector" || std::getenv("APS5_PIPELINE_INPUTS") != nullptr) {
            const auto directory = std::filesystem::temp_directory_path() /
                ("runtime-graphics-inputs-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            Require(std::filesystem::create_directory(directory), "cannot create the indirect-record input store");
            inputCache.path = directory;
#ifdef _WIN32
            const bool configured = _putenv_s("ANYPS5_SHADER_CACHE_DIR", directory.string().c_str()) == 0;
#else
            const bool configured = setenv("ANYPS5_SHADER_CACHE_DIR", directory.string().c_str(), 1) == 0;
#endif
            Require(configured, "cannot set the indirect-record input store directory");
        }
        Layout layout;
        bool libraries = false;
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            layout = Measure(*device);
            libraries = device->GraphicsPipelineLibraries() && std::getenv("APS5_NO_GPL") == nullptr;
        }
        if (runtime) Require(layout.vertexRuntimePush > layout.vertexPush, "with run-time graphics fields, the sampling vertex program kept no sampled image state in its push constants");
        if (runtime && !libraries) Require(layout.pixelSpills, "with run-time graphics fields and one push constant block, the vertex program's image state did not push the pixel program's shader data into a buffer");
        const auto code = PixelProgram(layout.values);
        std::copy(code.begin(), code.end(), PixelCode.begin());
        for (std::size_t texel = 0; texel < Texels.size(); ++texel) Texels[texel] = Texel[texel % 4u];
        Registered(VertexHeader, VertexSampleCode.data(), sizeof(VertexSampleCode), 2);
        Registered(PixelHeader, PixelCode.data(), code.size() * sizeof(std::uint32_t), 1);
        if (clamp == "set-storage-buffers") AgcDriver::VulkanDevice::ClampDescriptorLimitsForTest(0u, 0u, layout.setStorageBuffers);
        if (clamp == "stage-resources") AgcDriver::VulkanDevice::ClampDescriptorLimitsForTest(0u, layout.stageResources, 0u);
        if (clamp == "stage-resources-without-update-after-bind") AgcDriver::VulkanDevice::ClampDescriptorLimitsForTest({0u, layout.stageResources, 0u, 0u, layout.stageResources, false});
        std::vector<std::string> lines;
        const bool spills = runtime && !libraries;
        if (scene == "indirect-records-vertex-selector") {
            using namespace AgcDriver::Graphics;
            Require(!runtime && PipelineInputsEnabled(), "the indirect-record input test needs specialized selectors and recording");
            Require(std::getenv("APS5_DRAW_CACHE_PUSH_WORD") == nullptr, "the indirect-record input test needs to rematerialize the vertex stage");
            const auto narrow = States().front();
            const auto wide = States()[1];
            const auto firstSelector = TextureDescriptor(narrow.vertexDstSel)[3];
            const auto secondSelector = TextureDescriptor(wide.vertexDstSel)[3];
            Require(firstSelector != secondSelector, "both records have the same vertex selector");
            SelectorRecords = {3u, 1u, firstSelector, 0u, 3u, 1u, secondSelector, 0u};
            const auto outcome = Draw(narrow, layout.values, {false, true, 2u, true});
            const auto first = Draw(narrow, layout.values);
            Require(first.covered != 0u && outcome.covered > first.covered && outcome.colors == first.colors,
                    "the second indirect record did not draw the shape of its vertex selector");
            FlushPipelineInputs();
            const auto contents = ReadPipelineInputs(PipelineInputsPath());
            Require(contents.headerValid, "the indirect records did not produce an input store");
            std::vector<PipelineInputId> rebuilt;
            for (const auto& request : contents.requests) {
                Require(std::ranges::none_of(request.switches, [](const auto& setting) {
                    return setting.first == ShaderRecompiler::PipelineSpecialization::RuntimeGraphicsFieldsSwitch;
                }), "the disabled graphics switch entered the recorded switch set");
                if (request.stage != ShaderStage::Vertex) continue;
                const auto decoded = ShaderRecompiler::RequestSerializer{}.Deserialize(request.request);
                if (decoded.userData.size() > VertexSelectorWord && decoded.userData[VertexSelectorWord] == secondSelector) {
                    Require(request.id == PipelineRequestInputId(request), "the rebuilt vertex request id differs from its stored content");
                    rebuilt.push_back(request.id);
                }
            }
            Require(rebuilt.size() == 1u, "the store needs one vertex request for the second selector");
            const auto recorded = std::ranges::count_if(contents.graphics, [&](const PipelineInputGraphics& graphics) {
                return std::ranges::any_of(graphics.stages, [&](const PipelineInputStage& stage) {
                    return stage.stage == ShaderStage::Vertex && !stage.Substituted() && stage.request == rebuilt.front();
                });
            });
            Require(recorded == 1, "the second record's graphics recipe did not name the rebuilt vertex input");
            AgcDriverShutdown_nid_postfix();
            std::puts("runtime graphics indirect record input passed");
            return 0;
        }
        if (scene.starts_with("indirect-records")) {
            const bool over = scene == "indirect-records-over-limit";
            const bool tightened = scene == "indirect-records-tightened";
            const bool forwarded = scene == "indirect-records-forwarded";
            Require(!forwarded || std::getenv("APS5_DRAW_CACHE_PUSH_WORD") != nullptr, "--scene indirect-records-forwarded needs APS5_DRAW_CACHE_PUSH_WORD=1");
            Require((!over && !tightened) || spills, "--scene " + scene + " needs run-time graphics fields without libraries");
            const AgcDriver::VulkanDevice::DescriptorLimitsForTest fitting{0u, layout.stageResources, 0u};
            const AgcDriver::VulkanDevice::DescriptorLimitsForTest beyond{0u, layout.stageResources - 1u, 0u, 0u, layout.stageResources - 1u, false};
            AgcDriver::DriverDetail::Driver::SetIndirectRecordHook(ObserveRecord);
            const auto direct = Draw(States().front(), layout.values);
            if (!forwarded) RecordLimits = over ? &beyond : &fitting;
            if (tightened) TightenedLimits = &beyond;
            const auto before = TakeRestarts();
            const auto outcome = Draw(States().front(), layout.values, {false, true, tightened ? 3u : 2u});
            const auto restarts = Since(before);
            AgcDriver::DriverDetail::Driver::SetIndirectRecordHook(nullptr);
            RecordLimits = nullptr;
            TightenedLimits = nullptr;
            Require(outcome.covered != 0u && outcome.text.substr(outcome.text.find(':')) == direct.text.substr(direct.text.find(':')), "the indirect records drew other pixels than the direct draw of the same state");
            const std::size_t recordedAfterFirst = over ? 0u : 1u;
            Require(SeenRecords.fits.size() == recordedAfterFirst, "the indirect record hook saw " + std::to_string(SeenRecords.fits.size()) + " records after the first; expected " + std::to_string(recordedAfterFirst));
            Require(forwarded || !SeenRecords.spills, "an indirect record after the first was drawn with a pixel or vertex stage whose shader data spilled into a buffer");
            if (over || tightened) {
                Require(!tightened || SeenRecords.fits.front(), "the second indirect record, rebuilt with specialized selectors, did not fit the limits lowered after the first");
                const std::uint64_t checks = tightened ? 4u : 3u;
                Require(restarts.records == 1u && restarts.draws == 0u && restarts.recordChecks == checks && restarts.overLimit == 1u, "indirect records over the lowered limits rebuilt " + std::to_string(restarts.records) + " records, restarted " + std::to_string(restarts.draws) + " draws, checked " + std::to_string(restarts.recordChecks) + " record layouts and refused " + std::to_string(restarts.overLimit) + " records over a limit; expected one rebuild, no restart, " + std::to_string(checks) + " checks and one record over a limit");
                if (over) {
                    AgcDriver::VulkanDevice::ClampDescriptorLimitsForTest(fitting);
                    const auto mark = TakeRestarts();
                    const auto clamped = Draw(States().front(), layout.values);
                    Require(Since(mark).draws == 1u && clamped.text == direct.text, "the direct draw at the specialized layout limit did not restart once and draw the pixels of the unclamped draw");
                }
                AgcDriverShutdown_nid_postfix();
                std::printf("runtime graphics indirect records over the limit passed (%s, record checks %llu)\n", scene.c_str(), static_cast<unsigned long long>(restarts.recordChecks));
                return 0;
            }
            Require(std::ranges::all_of(SeenRecords.fits, std::identity{}), "an indirect record after the first was drawn with a layout over the device's descriptor limits");
            if (forwarded) {
                Require(restarts.records == 0u && restarts.draws == 0u && restarts.recordChecks == 0u, "indirect records that only forwarded user words rebuilt " + std::to_string(restarts.records) + " records, restarted " + std::to_string(restarts.draws) + " draws and checked " + std::to_string(restarts.recordChecks) + " record layouts; expected none");
                AgcDriverShutdown_nid_postfix();
                std::printf("runtime graphics forwarded indirect records passed (runtime fields %d, libraries %d)\n", runtime ? 1 : 0, libraries ? 1 : 0);
                return 0;
            }
            lines.push_back(outcome.text);
            CompareLines(lines, record, compare);
            if (spills) Require(restarts.records == 1u && restarts.draws == 0u && restarts.overLimit == 0u, "the second indirect record, whose layout no longer fits, rebuilt " + std::to_string(restarts.records) + " records with specialized selectors, restarted " + std::to_string(restarts.draws) + " draws and refused " + std::to_string(restarts.overLimit) + " records over a limit; expected one record rebuild and nothing else");
            if (!runtime) Require(restarts.records == 0u && restarts.draws == 0u && restarts.recordChecks == 0u, "without run-time graphics fields, an indirect draw checked, rebuilt or restarted with specialized selectors");
            if (runtime && libraries) Require(restarts.records == 0u && restarts.draws == 0u && restarts.recordChecks == 2u, "with graphics pipeline libraries, whose stages keep their own push constant slots, the indirect records rebuilt " + std::to_string(restarts.records) + " records, restarted " + std::to_string(restarts.draws) + " draws and checked " + std::to_string(restarts.recordChecks) + " record layouts; expected no rebuild and one check per record");
            AgcDriverShutdown_nid_postfix();
            std::printf("runtime graphics indirect records passed (record rebuilds %llu, draw restarts %llu, record checks %llu, runtime fields %d, libraries %d)\n", static_cast<unsigned long long>(restarts.records), static_cast<unsigned long long>(restarts.draws), static_cast<unsigned long long>(restarts.recordChecks), runtime ? 1 : 0, libraries ? 1 : 0);
            return 0;
        }
        if (scene == "warm-then-clamp") {
            Require(spills, "--scene warm-then-clamp needs run-time graphics fields without libraries");
            const auto state = States().front();
            for (int draw = 0; draw < 3; ++draw) Draw(state, layout.values);
            const auto warm = TakeRestarts();
            Require(warm.draws == 0u, "a warm draw within the device limits restarted with specialized selectors");
            AgcDriver::VulkanDevice::ClampDescriptorLimitsForTest(0u, layout.stageResources, 0u);
            const auto first = TakeRestarts();
            auto outcome = Draw(state, layout.values);
            const auto clamped = Since(first);
            Require(clamped.draws == 1u && clamped.inserted > 0u, "the first draw over the lowered limit restarted " + std::to_string(clamped.draws) + " times and inserted " + std::to_string(clamped.inserted) + " variants; expected one restart that inserts its specialized variants");
            lines.push_back(outcome.text);
            for (int draw = 0; draw < 3; ++draw) {
                const auto before = TakeRestarts();
                outcome = Draw(state, layout.values);
                Require(Since(before).draws == 0u, "a draw of a key whose specialized variant is cached restarted again");
                Require(outcome.text == lines.front(), "a draw that reused the specialized variant drew other pixels");
            }
            AgcDriverShutdown_nid_postfix();
            std::printf("runtime graphics warm-then-clamp passed (inserted %llu)\n", static_cast<unsigned long long>(clamped.inserted));
            return 0;
        }
        if (scene == "second-color-target") {
            Require(spills, "--scene second-color-target needs run-time graphics fields without libraries");
            AgcDriver::VulkanDevice::ClampDescriptorLimitsForTest(0u, std::max(layout.stageResources, layout.runtimePixelResources + 1u), 0u);
            const auto state = States().front();
            const auto before = TakeRestarts();
            const auto one = Draw(state, layout.values);
            Require(Since(before).draws == 0u, "a draw with one color target at the lowered per-stage resource limit restarted");
            const auto middle = TakeRestarts();
            const auto two = Draw(state, layout.values, {true, false});
            const auto restarts = Since(middle);
            Require(restarts.draws == 1u, "the same draw with a second color target, one resource over the limit, restarted " + std::to_string(restarts.draws) + " times; expected once");
            Require(one.covered != 0u && one.text == two.text, "the restarted draw with a second color target drew no pixels or other pixels into the first target");
            AgcDriverShutdown_nid_postfix();
            std::printf("runtime graphics second color target passed\n");
            return 0;
        }
        std::map<std::string, Outcome> outcomes;
        std::uint64_t misses = 0;
        const auto restartsBefore = TakeRestarts();
        for (const auto& state : States()) {
            const auto before = AgcDriver::Graphics::PipelineStoreTotals().misses;
            auto outcome = Draw(state, layout.values);
            misses += AgcDriver::Graphics::PipelineStoreTotals().misses - before;
            lines.push_back(outcome.text);
            outcomes.emplace(state.name, std::move(outcome));
        }
        RequireColors(outcomes, layout.values);
        if (runtime && libraries && clamp == "none") Require(misses == 1u, "with run-time graphics fields, the vertex and pixel T# states built " + std::to_string(misses) + " graphics pipelines, expected one");
        if (!runtime) Require(misses > 1u, "without run-time graphics fields, the vertex and pixel T# states shared one graphics pipeline");
        const auto restarts = Since(restartsBefore);
        const bool clamped = clamp != "none";
        if (runtime && clamped && spills) Require(restarts.draws >= 1u && restarts.draws <= States().size(), "with run-time graphics fields over the lowered limit, " + std::to_string(restarts.draws) + " of " + std::to_string(States().size()) + " draws restarted with specialized selectors");
        if (!runtime || !clamped) Require(restarts.draws == 0u, std::to_string(restarts.draws) + " draws restarted with specialized selectors " + (runtime ? "within the device limits" : "without run-time graphics fields"));
        CompareLines(lines, record, compare);
        AgcDriverShutdown_nid_postfix();
        std::printf("runtime graphics draws passed (%zu states, %llu pipelines, %u values, vertex push %u/%u, pixel push %u, pixel spills %d, clamp %s, restarts %llu, libraries %d, runtime fields %d)\n", lines.size(), static_cast<unsigned long long>(misses), layout.values, layout.vertexPush, layout.vertexRuntimePush, layout.pixelPush, layout.pixelSpills ? 1 : 0, clamp.c_str(), static_cast<unsigned long long>(restarts.draws), libraries ? 1 : 0, runtime ? 1 : 0);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
