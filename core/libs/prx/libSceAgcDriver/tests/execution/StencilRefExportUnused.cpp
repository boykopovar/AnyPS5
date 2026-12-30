#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <string>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

constexpr std::byte Kept{0x40};

alignas(256) constexpr std::array<std::uint32_t, 16> VertexCode{
    0x7e000d05u, 0x080200f4u, 0x10020300u, 0x100202f4u, 0x060202f3u, 0x060400f3u, 0x10040500u, 0x060404f3u,
    0x7e060280u, 0x7e0802f2u, 0xf80008cfu, 0x04030201u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 8> PixelCode{0x7e040285u, 0xf8000082u, 0x00000200u, 0x7e000200u, 0x7e020280u, 0xf800180fu, 0x00010100u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 4> WhitePixelCode{0x7e0e02f2u, 0xf800180fu, 0x07070707u, 0xbf810000u};
alignas(256) std::array<std::byte, 1024> ColorMemory{};
alignas(256) std::array<std::byte, 65536> DepthMemory{};
alignas(256) std::array<std::byte, 65536> StencilMemory{};

struct Header {
    Shader shader{};
    ShaderUserData userData{};
    std::array<ShaderRegister, 4> registers{};
};

alignas(8) Header VertexHeader{};
alignas(8) Header PixelHeader{};

void Registered(Header& header, const std::uint32_t* code, std::size_t bytes, std::uint8_t type) {
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18u;
    header.shader.header_size = sizeof(Header);
    header.shader.shader_size = static_cast<std::uint32_t>(bytes);
    header.shader.code = code;
    header.shader.type = type;
    header.shader.user_data = &header.userData;
    if (type == 1) {
        const auto address = reinterpret_cast<std::uintptr_t>(code);
        header.registers = {{{0x008, static_cast<std::uint32_t>(address >> 8u)}, {0x009, static_cast<std::uint32_t>(address >> 40u)}, {0x00b, 1u << 1u}, {0x00c, std::bit_cast<std::uint32_t>(1.0f)}}};
        header.shader.sh_registers = header.registers.data();
        header.shader.num_sh_registers = header.registers.size();
    }
    AgcDriverRegisterShader_nid_postfix(&header.shader);
}

void Append(std::vector<std::uint32_t>& commands, std::uint32_t opcode, std::initializer_list<std::uint32_t> payload) {
    commands.push_back(0xc0000000u | (static_cast<std::uint32_t>(payload.size() - 1) << 16u) | (opcode << 8u));
    commands.insert(commands.end(), payload);
}

constexpr std::array<ShaderRegister, 3> PixelContext{{{0x203, 0x802}, {0x1c4, 9}, {0x1b6, 0}}};

struct DrawOptions {
    bool depth = false;
    std::uint32_t depthControl = 0x701u;
    std::uint32_t operations = 0;
    std::uint32_t front = 0x00ffff25u;
    std::uint32_t back = 0x00ffff25u;
    std::uint32_t shaderControl = 0x802u;
    std::uint32_t pixelInputs = 0;
    std::uint32_t scissorRight = 64;
    std::uint32_t primitive = 4;
    std::uint32_t vertices = 3;
    std::uint32_t instances = 1;
    std::uint32_t raster = 0x240u;
};

std::vector<std::uint32_t> Draw(std::span<const std::uint32_t> pixelCode = PixelCode, const DrawOptions& options = {}) {
    const auto vertex = reinterpret_cast<std::uintptr_t>(VertexCode.data());
    const auto pixel = reinterpret_cast<std::uintptr_t>(pixelCode.data());
    const auto color = reinterpret_cast<std::uintptr_t>(ColorMemory.data());
    std::vector<std::pair<std::uint32_t, std::uint32_t>> context{
        {0x2d5, 0x2000},
        {0x1b3, options.pixelInputs}, {0x1b4, options.pixelInputs}, {0x1b6, 0}, {0x207, 0}, {0x200, options.depth ? options.depthControl : 0}, {0x203, options.shaderControl},
        {0x2dc, 0xaa00}, {0x2f8, 0}, {0x293, 0},
        {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa},
        {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
        {0x206, 0x43f}, {0x204, 0x80000}, {0x205, options.raster}, {0x280, 0x80008}, {0x281, 0x80008}, {0x282, 8},
        {0x8e, 0xf}, {0x8f, 0xf}, {0x202, 0xcc0010},
        {0x1c4, 9}, {0x1c5, 9}, {0x1c3, 4}, {0x31c, 0x28028},
        {0x31b, 0}, {0x31d, 0}, {0x3b0, (63u << 14u) | 3u},
        {0x3b8, 0x9000000}, {0x1e0, 0},
        {0xc, 0}, {0xd, 0x40000u | options.scissorRight},
        {0x81, 0x80000000}, {0x82, 0x40040},
        {0x90, 0x80000000}, {0x91, 0x40040},
        {0x94, 0x80000000}, {0x95, 0x40040},
        {0x10f, std::bit_cast<std::uint32_t>(32.0f)}, {0x110, std::bit_cast<std::uint32_t>(32.0f)},
        {0x111, std::bit_cast<std::uint32_t>(-2.0f)}, {0x112, std::bit_cast<std::uint32_t>(2.0f)},
        {0x113, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0},
        {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)},
        {0x2fe, 0}, {0x302, 0}, {0x306, 0}, {0x30a, 0},
        {0x318, static_cast<std::uint32_t>(color >> 8u)}, {0x390, static_cast<std::uint32_t>(color >> 40u)}, {0x292, 2},
    };
    if (options.depth) {
        const auto depth = reinterpret_cast<std::uintptr_t>(DepthMemory.data());
        const auto stencil = reinterpret_cast<std::uintptr_t>(StencilMemory.data());
        const std::vector<std::pair<std::uint32_t, std::uint32_t>> depthContext{
            {0x000, 0}, {0x002, 0}, {0x007, (3u << 16u) | 63u},
            {0x008, 0}, {0x009, std::bit_cast<std::uint32_t>(1.0f)}, {0x00a, 0}, {0x00b, 0},
            {0x010, 3}, {0x011, 1},
            {0x012, static_cast<std::uint32_t>(depth >> 8u)}, {0x014, static_cast<std::uint32_t>(depth >> 8u)},
            {0x013, static_cast<std::uint32_t>(stencil >> 8u)}, {0x015, static_cast<std::uint32_t>(stencil >> 8u)},
            {0x01a, static_cast<std::uint32_t>(depth >> 40u)}, {0x01c, static_cast<std::uint32_t>(depth >> 40u)},
            {0x01b, static_cast<std::uint32_t>(stencil >> 40u)}, {0x01d, static_cast<std::uint32_t>(stencil >> 40u)},
            {0x10b, options.operations}, {0x10c, options.front}, {0x10d, options.back},
        };
        context.insert(context.end(), depthContext.begin(), depthContext.end());
    }
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> shader{
        {0xc8, static_cast<std::uint32_t>(vertex >> 8u)}, {0xc9, static_cast<std::uint32_t>(vertex >> 40u)}, {0x8b, 1u << 1u}, {0x8c, 0},
        {0x008, static_cast<std::uint32_t>(pixel >> 8u)}, {0x009, static_cast<std::uint32_t>(pixel >> 40u)}, {0x00b, 1u << 1u}, {0x00c, std::bit_cast<std::uint32_t>(1.0f)},
    };
    std::vector<std::uint32_t> commands;
    Append(commands, 0x79, {0x242, options.primitive});
    for (const auto& [offset, value] : context) Append(commands, 0x69, {offset, value});
    for (const auto& [offset, value] : shader) Append(commands, 0x76, {offset, value});
    Append(commands, 0x2f, {options.instances});
    Append(commands, 0x2d, {options.vertices, 2});
    return commands;
}

void UnusedStencilRefExport() {
    ColorMemory.fill(Kept);
    Registered(VertexHeader, VertexCode.data(), sizeof(VertexCode), 2);
    Registered(PixelHeader, PixelCode.data(), sizeof(PixelCode), 1);
    AgcDriverResolveShaderAbi_nid_postfix(&PixelHeader.shader, PixelContext, {});
    auto commands = Draw();
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "the draw submission failed");
    AgcDriverWaitIdle_nid_postfix();
    const auto kept = static_cast<std::size_t>(std::count(ColorMemory.begin(), ColorMemory.end(), Kept));
    Require(kept != ColorMemory.size(), "the draw whose pixel shader exports an unused stencil test value wrote no pixels");
}

void SubmitDraw(std::span<const std::uint32_t> code, const DrawOptions& options, bool registered = false) {
    ColorMemory.fill(Kept);
    if (!registered) {
        Registered(PixelHeader, code.data(), code.size_bytes(), 1);
        const std::array<ShaderRegister, 5> context{{{0x203, options.shaderControl}, {0x1c4, 9}, {0x1b6, 0}, {0x1b3, options.pixelInputs}, {0x1b4, options.pixelInputs}}};
        AgcDriverResolveShaderAbi_nid_postfix(&PixelHeader.shader, context, {});
    }
    auto commands = Draw(code, options);
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "the stencil reference regression submission failed");
    AgcDriverWaitIdle_nid_postfix();
}

std::array<std::byte, 1024> InitializeStencil(std::uint32_t value = 0x25u) {
    Registered(VertexHeader, VertexCode.data(), sizeof(VertexCode), 2);
    SubmitDraw(PixelCode, {.depth = true, .operations = 0x30u, .front = 0x00ffff00u | value, .back = 0x00ffff00u | value, .shaderControl = 0x800u});
    const auto coverage = ColorMemory;
    Require(std::count(coverage.begin(), coverage.end(), Kept) != coverage.size(), "the stencil fixture has no covered pixels");
    return coverage;
}

template<class TPredicate>
void CheckWhitePixels(const std::array<std::byte, 1024>& coverage, TPredicate selected, const char* message) {
    std::size_t selectedPixels = 0;
    for (std::uint32_t y = 0; y < 4u; ++y) {
        for (std::uint32_t x = 0; x < 64u; ++x) {
            const auto pixel = (y * 64u + x) * 4u;
            const bool drawn = coverage[pixel] != Kept && selected(x, y);
            selectedPixels += drawn;
            for (std::uint32_t channel = 0; channel < 4u; ++channel) Require(ColorMemory[pixel + channel] == (drawn ? std::byte{255} : Kept), message);
        }
    }
    Require(selectedPixels != 0, "the stencil readback probe selected no covered pixels");
}

void ProbeStencil(std::uint32_t reference, std::uint32_t primitive = 4) {
    SubmitDraw(WhitePixelCode, {.depth = true, .depthControl = 0x201u, .front = 0x0000ff00u | reference, .back = 0x0000ff00u | reference, .shaderControl = 0x800u, .primitive = primitive});
}

void IndependentReference(bool invert) {
    const auto coverage = InitializeStencil();
    const auto operations = invert ? 0x00070070u : 0u;
    SubmitDraw(PixelCode, {.depth = true, .depthControl = 0x007007e7u, .operations = operations, .shaderControl = 0x800u});
    const auto expected = ColorMemory;
    Require(expected == coverage, "the reference-independent baseline changed color coverage");
    static_cast<void>(InitializeStencil());
    SubmitDraw(PixelCode, {.depth = true, .depthControl = 0x007007e7u, .operations = operations});
    Require(ColorMemory == expected, "dropping an unused reference changed the full color readback");
    ProbeStencil(invert ? (37u ^ 255u) : 37u);
    CheckWhitePixels(coverage, [](auto, auto) { return true; }, "dropping an unused reference changed the stencil readback");
}

void StencilAttachmentExport(std::string_view name) {
    const auto coverage = InitializeStencil();
    constexpr std::uint32_t ThreadTraceData = 0xbf960000u;
    alignas(256) constexpr std::array<std::uint32_t, 12> positionStencil{
        0x7e0e1100u, 0xd7650001u, 0x000100c1u, 0x34020282u, 0xdacc0000u, 0x07000701u, 0xbf8cc07fu,
        ThreadTraceData, 0x340e0e88u, 0xf8001882u, 0x700u, 0xbf810000u,
    };
    alignas(256) constexpr std::array<std::uint32_t, 13> depthPositionStencil{
        0x7e0e1100u, 0xd7650001u, 0x000100c1u, 0x34020282u, 0xdacc0000u, 0x07000701u, 0xbf8cc07fu,
        ThreadTraceData, 0x340e0e88u, 0x7e0002f0u, 0xf8001883u, 0x700u, 0xbf810000u,
    };
    DrawOptions options{.depth = true, .operations = 0x40040u, .shaderControl = 0x44u, .pixelInputs = 0x100u};
    const bool depthFail = name == "attachment-depth-fail";
    const bool scissor = name == "attachment-scissor";
    const bool partial = name == "attachment-partial-mask";
    const bool featureRefusal = name == "attachment-feature-refusal";
    const std::string_view expectedError = featureRefusal ? "requires enabled independentBlend" : "full-byte pass replacement";
    const auto stencil = StencilMemory;
    if (depthFail) { options.depthControl = 0x717u; options.shaderControl = 0x45u; }
    if (scissor) options.scissorRight = 32u;
    if (partial) options.front = options.back = 0x007fff25u;
    bool refused = false;
    try { SubmitDraw(depthFail ? std::span<const std::uint32_t>(depthPositionStencil) : std::span<const std::uint32_t>(positionStencil), options); }
    catch (const std::exception& error) {
        if ((!partial && !featureRefusal) || std::string_view(error.what()).find(expectedError) == std::string_view::npos) throw;
        refused = true;
    }
    if (featureRefusal) {
        Require(refused, "a stencil attachment draw without enabled independentBlend was admitted");
        Require(std::all_of(ColorMemory.begin(), ColorMemory.end(), [](auto value) { return value == Kept; }), "a draw refused for missing independentBlend wrote color");
        Require(StencilMemory == stencil, "a draw refused for missing independentBlend changed stencil memory");
    } else if (partial) {
        Require(refused, "a partial stencil mask was admitted to attachment export");
        Require(std::all_of(ColorMemory.begin(), ColorMemory.end(), [](auto value) { return value == Kept; }), "a refused attachment draw changed color");
    } else if (depthFail) {
        ProbeStencil(37u);
        CheckWhitePixels(coverage, [](auto, auto) { return true; }, "a depth-failed attachment fragment changed stencil");
    } else {
        std::vector<std::uint32_t> covered;
        for (std::uint32_t x = 0; x < 64u; ++x) {
            for (std::uint32_t y = 0; y < 4u; ++y) {
                if (coverage[(y * 64u + x) * 4u] != Kept) { covered.push_back(x); break; }
            }
        }
        Require(covered.size() > 2u, "the dynamic stencil fixture covers too few values");
        const std::array<std::uint32_t, 3> references = scissor ? std::array<std::uint32_t, 3>{0u, 20u, 37u} : std::array<std::uint32_t, 3>{covered.front(), covered[covered.size() / 2u], covered.back()};
        for (const auto reference : references) {
            ProbeStencil(reference);
            CheckWhitePixels(coverage, [=](auto x, auto) { return scissor && x >= 32u ? reference == 37u : x == reference; }, "the dynamic stencil value or untouched stencil pixels differ");
        }
    }
    try { AgcDriverShutdown_nid_postfix(); }
    catch (const std::exception& error) {
        if ((!partial && !featureRefusal) || std::string_view(error.what()).find(expectedError) == std::string_view::npos) throw;
    }
    std::puts(featureRefusal ? "missing independentBlend refused attachment export before color or stencil writes" : partial ? "partial stencil masks retain an explicit refusal" : depthFail ? "depth-failed fragments preserve the original stencil readback" : scissor ? "dynamic stencil readback preserves pixels outside the scissor" : "dynamic stencil attachment readback passed");
}

struct CombineCase {
    std::string_view name;
    std::uint32_t operations;
    std::uint32_t initial;
    std::uint32_t (*combined)(std::uint32_t value, std::uint32_t operand);
    std::uint32_t draws = 1;
    std::string_view refusal = {};
};

constexpr std::uint32_t AddWrap(std::uint32_t value, std::uint32_t operand) { return (value + operand) & 0xffu; }
constexpr std::uint32_t AddClamp(std::uint32_t value, std::uint32_t operand) { return std::min(value + operand, 0xffu); }
constexpr std::uint32_t SubtractWrap(std::uint32_t value, std::uint32_t operand) { return (value - operand) & 0xffu; }
constexpr std::uint32_t SubtractClamp(std::uint32_t value, std::uint32_t operand) { return value - std::min(value, operand); }

constexpr std::array<CombineCase, 16> CombineCases{{
    {"combine-add-wrap", 0x80080u, 240u, AddWrap},
    {"combine-add-clamp", 0x50050u, 240u, AddClamp},
    {"combine-subtract-wrap", 0x90090u, 20u, SubtractWrap},
    {"combine-subtract-clamp", 0x60060u, 20u, SubtractClamp},
    {"combine-twice", 0x80080u, 200u, AddWrap, 2u},
    {"combine-after-replace", 0x80080u, 240u, AddWrap},
    {"combine-constant-after-replace", 0x80080u, 240u, AddWrap},
    {"combine-rectangle", 0x80080u, 240u, AddWrap},
    {"combine-scissor", 0x80080u, 240u, AddWrap},
    {"combine-depth-fail", 0x80080u, 240u, AddWrap},
    {"combine-two-instances", 0x80080u, 240u, AddWrap, 1u, "needs a direct draw of one filled triangle or rectangle"},
    {"combine-two-triangles", 0x80080u, 240u, AddWrap, 1u, "needs a direct draw of one filled triangle or rectangle"},
    {"combine-line-polygon", 0x80080u, 240u, AddWrap, 1u, "needs a direct draw of one filled triangle or rectangle"},
    {"combine-point-polygon", 0x80080u, 240u, AddWrap, 1u, "needs a direct draw of one filled triangle or rectangle"},
    {"combine-partial-mask", 0x80080u, 240u, AddWrap, 1u, "the same full-byte pass operation"},
    {"combine-split-faces", 0x90080u, 240u, AddWrap, 1u, "the same full-byte pass operation"},
}};

void StencilCombineExport(const CombineCase& selected) {
    alignas(256) static constexpr std::array<std::uint32_t, 15> positionStencil{
        0x7e0e1100u, 0xd7650001u, 0x000100c1u, 0xd7660001u, 0x000202c1u, 0x34020282u, 0xdacc0000u, 0x07000701u, 0xbf8cc07fu,
        0xbf960000u, 0x340e0e88u, 0xf8001882u, 0x700u, 0xbf810000u, 0xbf810000u,
    };
    alignas(256) static constexpr std::array<std::uint32_t, 15> depthPositionStencil{
        0x7e0e1100u, 0xd7650001u, 0x000100c1u, 0xd7660001u, 0x000202c1u, 0x34020282u, 0xdacc0000u, 0x07000701u, 0xbf8cc07fu,
        0xbf960000u, 0x340e0e88u, 0x7e0002f0u, 0xf8001883u, 0x700u, 0xbf810000u,
    };
    constexpr std::uint32_t Constant = 5u;
    alignas(256) static constexpr std::array<std::uint32_t, 5> constantStencil{0x7e0e02ffu, Constant << 8u, 0xf8001882u, 0x700u, 0xbf810000u};
    const bool rectangle = selected.name == "combine-rectangle";
    const bool depthFail = selected.name == "combine-depth-fail";
    const bool constant = selected.name == "combine-constant-after-replace";
    const bool afterReplace = constant || selected.name == "combine-after-replace";
    const std::span<const std::uint32_t> code = constant ? std::span<const std::uint32_t>(constantStencil) : depthFail ? std::span<const std::uint32_t>(depthPositionStencil) : std::span<const std::uint32_t>(positionStencil);
    const auto coverage = InitializeStencil(selected.initial);
    DrawOptions options{.depth = true, .operations = selected.operations, .shaderControl = 0x14u, .pixelInputs = 0x100u};
    if (rectangle) options.primitive = 7u;
    if (depthFail) {
        options.depthControl = 0x717u;
        options.shaderControl = 0x45u;
    }
    if (selected.name == "combine-scissor") options.scissorRight = 32u;
    if (selected.name == "combine-two-instances") options.instances = 2u;
    if (selected.name == "combine-two-triangles") options.vertices = 6u;
    if (selected.name == "combine-line-polygon") options.raster = 0x128u;
    if (selected.name == "combine-point-polygon") options.raster = 0x8u;
    if (selected.name == "combine-partial-mask") options.front = options.back = 0x007fff25u;
    if (selected.name == "combine-split-faces") options.depthControl |= 0x700080u;
    if (afterReplace) {
        auto replace = options;
        replace.operations = 0x40040u;
        for (std::uint32_t draw = 0; draw < 3u; ++draw) SubmitDraw(code, replace, draw != 0u);
    }
    const auto stencil = StencilMemory;
    bool refused = false;
    try {
        for (std::uint32_t draw = 0; draw < selected.draws; ++draw) SubmitDraw(code, options, afterReplace || draw != 0u);
    } catch (const std::exception& error) {
        if (selected.refusal.empty() || std::string_view(error.what()).find(selected.refusal) == std::string_view::npos) throw;
        refused = true;
    }
    if (!selected.refusal.empty()) {
        Require(refused, "a stencil operand draw that cannot be combined in one step was admitted");
        Require(std::all_of(ColorMemory.begin(), ColorMemory.end(), [](auto value) { return value == Kept; }) && StencilMemory == stencil, "a refused stencil operand draw wrote color or stencil");
        try { AgcDriverShutdown_nid_postfix(); }
        catch (const std::exception& error) {
            if (std::string_view(error.what()).find(selected.refusal) == std::string_view::npos) throw;
        }
        return;
    }
    const auto expected = [&](std::uint32_t x, std::uint32_t y) {
        auto value = coverage[(y * 64u + x) * 4u] != Kept ? selected.initial : 0u;
        if (depthFail || x >= options.scissorRight) return value;
        const auto operand = constant ? Constant : x;
        if (afterReplace) value = operand;
        for (std::uint32_t draw = 0; draw < selected.draws; ++draw) value = selected.combined(value, operand);
        return value;
    };
    std::array<std::byte, 1024> drawn = coverage;
    if (rectangle) drawn.fill(std::byte{255});
    std::array<bool, 256> values{};
    for (std::uint32_t y = 0; y < 4u; ++y) {
        for (std::uint32_t x = 0; x < 64u; ++x) {
            if (drawn[(y * 64u + x) * 4u] != Kept) values[expected(x, y)] = true;
        }
    }
    for (std::uint32_t value = 0; value < values.size(); ++value) {
        if (!values[value]) continue;
        ProbeStencil(value, options.primitive);
        CheckWhitePixels(drawn, [&](auto x, auto y) { return expected(x, y) == value; }, "the stencil values an exported operand was combined with differ");
    }
    AgcDriverShutdown_nid_postfix();
}

void DependentReference(std::string_view name) {
    static_cast<void>(InitializeStencil());
    DrawOptions options{.depth = true};
    if (name == "compare") options.depthControl = 0x201u;
    else if (name == "back-compare") options.depthControl = 0x200781u;
    else if (name == "replace") options.operations = 0x30u;
    else if (name == "fail-replace") { options.depthControl = 1u; options.operations = 3u; }
    else if (name == "depth-fail-replace") { options.depthControl = 0x703u; options.operations = 0x300u; }
    else if (name == "partial-replace") { options.operations = 0x30u; options.front = options.back = 0x0080ff25u; }
    else throw std::runtime_error("unknown dependent stencil reference case");
    const auto stencil = StencilMemory;
    bool refused = false;
    try { SubmitDraw(PixelCode, options); }
    catch (const std::exception& error) {
        refused = std::string_view(error.what()).find("a pixel shader that exports the stencil reference needs VK_EXT_shader_stencil_export, which the device lacks") != std::string_view::npos;
        if (!refused) throw;
    }
    Require(refused, "a dependent reference without native stencil export was admitted");
    Require(std::all_of(ColorMemory.begin(), ColorMemory.end(), [](auto value) { return value == Kept; }), "a refused stencil draw wrote color");
    Require(StencilMemory == stencil, "a refused stencil draw changed its guest stencil memory");
}

}

int main(int argc, char** argv) {
    try {
        bool nativeStencilExport = false;
        bool independentBlend = false;
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            nativeStencilExport = TargetHasCapability(device->Target(), spv::CapabilityStencilExportEXT);
            independentBlend = device->graphicsContext().independentBlend;
        }
        bool expectedRefusal = false;
        if (argc == 3 && std::string_view(argv[1]) == "--case") {
            const std::string_view name = argv[2];
            if (const auto combine = std::ranges::find(CombineCases, name, &CombineCase::name); combine != CombineCases.end()) {
                if (!independentBlend) {
                    std::puts("skipped, the device lacks independentBlend: a stencil operand cannot be exported to an attachment");
                    return VulkanTestSkipped;
                }
                StencilCombineExport(*combine);
                std::printf("%.*s: %s\n", static_cast<int>(name.size()), name.data(), combine->refusal.empty() ? "every covered stencil byte holds the combined value" : "the draw is refused before it writes");
                return 0;
            }
            if (name.starts_with("attachment")) {
                if (nativeStencilExport) {
                    std::puts("skipped, the device reports native stencil export: the stencil attachment fallback is not tested");
                    return VulkanTestSkipped;
                }
                if (name == "attachment-feature-refusal") {
                    if (independentBlend) {
                        std::puts("skipped, the device reports independentBlend: the feature refusal is not tested");
                        return VulkanTestSkipped;
                    }
                } else if (!independentBlend) {
                    std::puts("skipped, the device lacks independentBlend: stencil attachment export is not tested (prerequisite #6782)");
                    return VulkanTestSkipped;
                }
                StencilAttachmentExport(name);
                return 0;
            }
            if (name == "keep" || name == "invert") IndependentReference(name == "invert");
            else {
                if (nativeStencilExport) {
                    std::puts("skipped, the device reports native stencil export: a dependent reference refusal is not tested");
                    return VulkanTestSkipped;
                }
                DependentReference(name);
                expectedRefusal = true;
            }
        } else {
            Require(argc == 1, "expected --case keep, invert, compare, back-compare, replace, fail-replace, depth-fail-replace, or partial-replace");
            UnusedStencilRefExport();
            IndependentReference(false);
            IndependentReference(true);
        }
        try { AgcDriverShutdown_nid_postfix(); }
        catch (const std::exception& error) {
            if (!expectedRefusal || std::string_view(error.what()).find("a pixel shader that exports the stencil reference needs VK_EXT_shader_stencil_export, which the device lacks") == std::string_view::npos) throw;
        }
        std::puts(expectedRefusal ? "a dependent stencil reference retained the native extension refusal" : "unused stencil reference draws and full color/stencil readbacks passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try { AgcDriverShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
