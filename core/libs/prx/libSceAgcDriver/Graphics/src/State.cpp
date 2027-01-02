#include "prx/libSceAgcDriver/Graphics/include/InlineList.hpp"
#include <cstdio>
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderInputState.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Shaders.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureSwizzleEquations.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Pipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/ResultWarnings.hpp"
#include "prx/libc/include/General.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include <algorithm>
#include <bit>
#include <bitset>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <span>
#include <array>
#include <sstream>
#include <string_view>
#include <spirv/unified1/spirv.hpp>

namespace AgcDriver::Graphics {

void NormalizeUnusedViewportDepth(State& state, const ShaderRecompiler::ShaderPixelStageInfo& pixel) {
    if (state.depth || pixel.posZ) return;
    for (auto& extra : state.extraViewports) {
        if (!std::isfinite(extra.minDepth) || !std::isfinite(extra.maxDepth)) continue;
        extra.minDepth = std::clamp(extra.minDepth, 0.0f, 1.0f);
        extra.maxDepth = std::clamp(extra.maxDepth, 0.0f, 1.0f);
    }
    if (!std::isfinite(state.viewport.minDepth) || !std::isfinite(state.viewport.maxDepth)) return;
    state.viewport.minDepth = std::clamp(state.viewport.minDepth, 0.0f, 1.0f);
    state.viewport.maxDepth = std::clamp(state.viewport.maxDepth, 0.0f, 1.0f);
}

namespace {

bool DepthWithinUnitRange(const State& state) {
    const auto within = [](const VkViewport& viewport) { return viewport.minDepth >= 0 && viewport.minDepth <= 1 && viewport.maxDepth >= 0 && viewport.maxDepth <= 1; };
    return within(state.viewport) && std::ranges::all_of(state.extraViewports, within);
}

void KeepFirstViewport(State& state) {
    if (!state.viewportScissors.empty()) state.scissor = state.viewportScissors.front();
    state.viewportExports = 0u;
    state.stereoViewport = 0u;
    state.extraViewports.clear();
    state.viewportScissors.clear();
}

}

void ApplyViewportIndex(const Context& context, State& state) {
    if (state.viewportExports == 0u && state.stereoViewport == 0u) return;
    const bool vertex = state.stages.path == ShaderPath::Vertex && !state.stages.tessellation && !state.rectList && !state.stages.mesh.has_value();
    const bool triangles = state.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST || state.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP || state.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN;
    if (!context.multiViewport || !context.geometryShader || !vertex || !triangles || !(context.depthRangeUnrestricted || DepthWithinUnitRange(state))) state.stereoViewport = 0u;
    if (state.viewportExports == 0u) {
        if (state.stereoViewport == 0u) KeepFirstViewport(state);
        return;
    }
    const bool direct = (vertex && context.viewportIndexLayer) || state.stages.mesh.has_value();
    if (context.multiViewport && direct) {
        Require(ViewportCount(state) == MaxViewports && state.viewportScissors.size() == MaxViewports, "a viewport index draw must declare all 16 viewports, since the 4-bit index can name any of them");
        return;
    }
    if (NoteResultWarning(ResultWarning::ViewportIndexIgnored) == 0) {
        std::fprintf(stderr, "[gpu] viewport index vertex exports are ignored: %s\n", !context.multiViewport ? "the device has no multiViewport with 16 viewports" : vertex ? "the device has no VK_EXT_shader_viewport_index_layer for vertex draws" : "only vertex and mesh draws select a viewport");
    }
    KeepFirstViewport(state);
}

namespace {

std::uint32_t read(const Registers& registers, std::uint32_t offset, RegisterBank bank = RegisterBank::Context) {
    NoteRegisterRead(bank, offset);
    const auto it = registers.find(offset);
    if (it == registers.end()) {
        std::ostringstream message;
        message << "missing register in " << RegisterBankName(bank) << " bank at DWORD 0x" << std::hex << offset << " (" << std::dec << offset << ')';
        throw std::runtime_error("AGC graphics: " + message.str());
    }
    return it->second;
}

// A register that may be absent (the decoders' find/contains), through the facade.
Registers::const_iterator find(const Registers& registers, std::uint32_t offset, RegisterBank bank = RegisterBank::Context) {
    NoteRegisterRead(bank, offset);
    return registers.find(offset);
}

float readFloat(const Registers& registers, std::uint32_t offset) {
    const auto value = std::bit_cast<float>(read(registers, offset));
    if (!std::isfinite(value)) Require(false, "non-finite register at DWORD " + std::to_string(offset));
    return value;
}

float readDepthBound(const Registers& registers, std::uint32_t offset) {
    const auto value = std::bit_cast<float>(read(registers, offset));
    if (std::isnan(value)) Require(false, "NaN depth bound at DWORD " + std::to_string(offset));
    return value;
}

std::string zeroMessage(std::uint32_t offset, std::uint32_t value, const char* name) {
    char detail[64];
    std::snprintf(detail, sizeof(detail), " (register 0x%x = 0x%08x)", offset, value);
    return std::string(name) + " is unsupported" + detail;
}

VkPolygonMode decodePolygonMode(const Registers& cx, std::uint32_t raster, const State& state, bool pointsOrLines) {
    const auto mode = (raster >> 3u) & 3u;
    if (mode == 0) return VK_POLYGON_MODE_FILL;
    if (mode != 1) throw std::runtime_error("AGC graphics: " + zeroMessage(0x205, raster, "a reserved POLY_MODE"));
    const auto front = (raster >> 5u) & 7u;
    const auto back = (raster >> 8u) & 7u;
    if (front > 2 || back > 2) throw std::runtime_error("AGC graphics: " + zeroMessage(0x205, raster, "a reserved polygon type"));
    if (pointsOrLines && (state.stages.path == ShaderPath::Vertex || state.stages.mesh.has_value())) return VK_POLYGON_MODE_FILL;
    const bool frontDrawn = (state.cullMode & VK_CULL_MODE_FRONT_BIT) == 0;
    const bool backDrawn = (state.cullMode & VK_CULL_MODE_BACK_BIT) == 0;
    if (!frontDrawn && !backDrawn) return VK_POLYGON_MODE_FILL;
    if (frontDrawn && backDrawn && front != back) throw std::runtime_error("AGC graphics: " + zeroMessage(0x205, raster, "different front and back polygon modes"));
    const auto type = frontDrawn ? front : back;
    if (type == 2) return VK_POLYGON_MODE_FILL;
    if (state.rectList) throw std::runtime_error("AGC graphics: " + zeroMessage(0x205, raster, "a point or line polygon mode on a rect list"));
    if ((raster & 0x3800u) != 0 && RasterPrimitiveOf(state) != ShaderRecompiler::RasterPrimitive::Triangle) {
        throw std::runtime_error("AGC graphics: " + zeroMessage(0x205, raster, "depth bias with a point or line polygon mode"));
    }
    if (type == 1) {
        const auto line = find(cx, 0x282);
        if (line == cx.end()) throw std::runtime_error("AGC graphics: a line polygon mode needs PA_SU_LINE_CNTL");
        if ((line->second & 0xffffu) == 0u) throw std::runtime_error("AGC graphics: " + zeroMessage(0x282, line->second, "a line polygon mode with a zero line width"));
        return VK_POLYGON_MODE_LINE;
    }
    const auto size = find(cx, 0x280);
    const auto limits = find(cx, 0x281);
    if (size == cx.end() || limits == cx.end()) throw std::runtime_error("AGC graphics: a point polygon mode needs PA_SU_POINT_SIZE and PA_SU_POINT_MINMAX");
    if (size->second != 0x80008u) throw std::runtime_error("AGC graphics: " + zeroMessage(0x280, size->second, "a point polygon mode with a point size other than one pixel"));
    if ((limits->second & 0xffffu) > 8u || (limits->second >> 16u) < 8u) throw std::runtime_error("AGC graphics: " + zeroMessage(0x281, limits->second, "a point polygon mode whose size limits exclude one pixel"));
    return VK_POLYGON_MODE_POINT;
}

std::string tessellationMessage(std::uint32_t config, std::uint32_t parameters, const ShaderRecompiler::TessellationConfiguration& tess) {
    static constexpr std::array<std::string_view, 3> Types{"TESS_ISOLINE", "TESS_TRIANGLE", "TESS_QUAD"};
    static constexpr std::array<std::string_view, 4> Partitionings{"PART_INTEGER", "PART_POW2", "PART_FRAC_ODD", "PART_FRAC_EVEN"};
    static constexpr std::array<std::string_view, 4> Topologies{"OUTPUT_POINT", "OUTPUT_LINE", "OUTPUT_TRIANGLE_CW", "OUTPUT_TRIANGLE_CCW"};
    std::ostringstream message;
    const auto field = [&](std::string_view name, std::uint32_t value, std::span<const std::string_view> names) {
        message << name << '=' << value;
        if (value < names.size()) message << ' ' << names[value];
    };
    message << "VGT_TF_PARAM=0x" << std::hex << parameters << std::dec << " (";
    field("TYPE", tess.domain, Types);
    message << ", ";
    field("PARTITIONING", tess.partitioning, Partitionings);
    message << ", ";
    field("TOPOLOGY", tess.outputTopology, Topologies);
    message << "), VGT_LS_HS_CONFIG=0x" << std::hex << config << std::dec << " (NUM_PATCHES=" << tess.patchesPerGroup << ", HS_NUM_INPUT_CP=" << tess.inputControlPoints << ", HS_NUM_OUTPUT_CP=" << tess.outputControlPoints << "): only triangle and quad domains with integer, power-of-two, fractional-even or fractional-odd partitioning and triangle output are supported by the reference path";
    return message.str();
}

void zero(const Registers& registers, std::uint32_t offset, std::uint32_t mask, const char* name, RegisterBank bank = RegisterBank::Context) {
    const auto value = read(registers, offset, bank);
    if ((value & mask) != 0) throw std::runtime_error(zeroMessage(offset, value, name));
}

bool viewportProgrammed(const Registers& registers) {
    for (std::uint32_t word = 0; word < 6; ++word) {
        if (read(registers, 0x10f + word) != (word % 2 == 0 ? 0x3f800000u : 0u)) return true;
    }
    return false;
}

std::string vteMessage(std::uint32_t viewportControl) {
    std::ostringstream message;
    message << "AGC graphics: PA_CL_VTE_CNTL=0x" << std::hex << viewportControl << ": expected 0x43f for homogeneous positions and all viewport transforms, or 0 for positions without a viewport transform; other combinations are unsupported";
    return message.str();
}

std::string conservativeMessage(std::uint32_t control) {
    std::ostringstream message;
    message << "AGC graphics: PA_SC_CONSERVATIVE_RASTERIZATION_CNTL=0x" << std::hex << control << ": only off (over- and underestimation disabled, with at most the inner-to-normal overrides, NULL_SQUAD_AA_MASK_ENABLE and the uncertainty-region mode and edge rules set) and 0x6001 (overestimation) are supported";
    return message.str();
}

void requireConservativeTriangles(bool triangles, const char* primitive, const char* source, std::uint32_t value) {
    if (triangles) return;
    std::ostringstream message;
    message << "AGC graphics: conservative rasterization of " << primitive << " is unsupported (" << source << "=0x" << std::hex << value << "): only triangles are overestimated";
    throw std::runtime_error(message.str());
}

VkConservativeRasterizationModeEXT decodeConservativeRasterization(const QueueState& queue) {
    const auto& cx = queue.context;
    const auto control = read(cx, 0x313);
    if ((control & ~0x001f6000u) == 0) return VK_CONSERVATIVE_RASTERIZATION_MODE_DISABLED_EXT;
    if (control != 0x6001u) throw std::runtime_error(conservativeMessage(control));
    const auto stages = read(cx, 0x2d5);
    if ((stages & 0x20u) != 0) {
        const auto output = read(cx, 0x29b);
        const auto type = output & 0x3fu;
        const bool perStream = (output & 0x80000000u) != 0;
        requireConservativeTriangles(!perStream && type == 2u, perStream ? "per-stream primitive types" : type == 0u ? "points" : type == 1u ? "lines" : "other primitive types", "VGT_GS_OUT_PRIM_TYPE", output);
    } else if ((stages & 4u) != 0) {
        const auto parameters = read(cx, 0x2db);
        const auto domain = parameters & 3u;
        const auto topology = (parameters >> 5u) & 7u;
        requireConservativeTriangles((domain == 1u || domain == 2u) && (topology == 2u || topology == 3u), topology == 0u ? "points" : topology == 1u || domain == 0u ? "lines" : "other primitive types", "VGT_TF_PARAM", parameters);
    } else {
        const auto primitive = read(queue.userConfig, 0x242, RegisterBank::UserConfig);
        requireConservativeTriangles(primitive == 4u || primitive == 5u || primitive == 6u || primitive == 21u, primitive == 1u ? "points" : primitive == 2u || primitive == 3u ? "lines" : primitive == 7u || primitive == 17u ? "rectangles" : "other primitive types", "VGT_PRIMITIVE_TYPE", primitive);
    }
    Require((read(cx, 0x1b3) & 0x44u) == 0 || (read(cx, 0x2f8) & 7u) == 0, "conservative rasterization with centroid interpolation of more than one rasterized sample is unsupported");
    return VK_CONSERVATIVE_RASTERIZATION_MODE_OVERESTIMATE_EXT;
}

// The register rules DecodeState and DrawRejection share (the precheck must reject exactly what
// DecodeState would): the masks whose set bits are unsupported, and the depth-control verdict.
constexpr std::uint32_t LayerExports = (1u << 18u) | (1u << 19u) | (1u << 21u) | (1u << 24u);
constexpr std::uint32_t StereoSideBusExports = (1u << 21u) | (1u << 24u);
constexpr std::uint32_t ClipCullExports = 0xffffu | (1u << 22u) | (1u << 23u);

std::uint32_t inactiveVertexPointSize(const QueueState& queue) {
    const auto stages = find(queue.context, 0x2d5);
    const auto primitive = find(queue.userConfig, 0x242, RegisterBank::UserConfig);
    const auto raster = find(queue.context, 0x205);
    if (stages == queue.context.end() || primitive == queue.userConfig.end() || raster == queue.context.end()) return 0;
    if ((stages->second & 0x24u) != 0) return 0;
    if ((raster->second & 8u) != 0 && (raster->second & 0x7e0u) != 0x240u) return 0;
    switch (primitive->second) {
        case 2:
        case 3:
        case 4:
        case 5:
        case 6:
        case 7:
        case 17:
        case 21:
        case 19:
            return 1u << 16u;
        default:
            return 0;
    }
}

bool pointOutput(const QueueState& queue) {
    const auto stages = find(queue.context, 0x2d5);
    const auto primitive = find(queue.userConfig, 0x242, RegisterBank::UserConfig);
    if (stages == queue.context.end()) return false;
    if ((stages->second & 0x24u) == 0) return primitive != queue.userConfig.end() && primitive->second == 1u;
    const auto output = find(queue.context, 0x29b);
    return (stages->second & 0x24u) == 0x20u && output != queue.context.end() && output->second == 0u;
}

void decodePointSize(const QueueState& queue, State& result) {
    const auto& cx = queue.context;
    const auto size = read(cx, 0x280);
    const auto limits = read(cx, 0x281);
    const bool fromVertex = (result.paClVsOutCntl & (1u << 16u)) != 0;
    Require(!fromVertex || (result.paClVsOutCntl & (1u << 21u)) != 0, "USE_VTX_POINT_SIZE without VS_OUT_MISC_VEC_ENA is unsupported");
    Require(fromVertex || (size & 0xffffu) == size >> 16u, "points whose PA_SU_POINT_SIZE width and height differ are unsupported");
    Require(fromVertex || (size & 0xffffu) != 0, "points of size 0 (PA_SU_POINT_SIZE 0) are unsupported");
    Require((limits & 0xffffu) <= limits >> 16u, "PA_SU_POINT_MINMAX with a minimum above its maximum is unsupported");
    Require(!fromVertex || (limits >> 16u) != 0, "a vertex point size clamped to 0 (PA_SU_POINT_MINMAX maximum 0) is unsupported");
    result.pointSize = static_cast<float>(size & 0xffffu) / 8.0f;
    result.pointSizeMin = static_cast<float>(limits & 0xffffu) / 8.0f;
    result.pointSizeMax = static_cast<float>(limits >> 16u) / 8.0f;
    const auto interpolation = find(cx, 0x1b5);
    const auto inputs = find(cx, 0x1b6);
    if (interpolation == cx.end() || (interpolation->second & 2u) == 0 || inputs == cx.end()) return;
    for (std::uint32_t input = 0; input < (inputs->second & 0x3fu); ++input) {
        const auto control = find(cx, 0x191 + input);
        Require(control == cx.end() || (control->second & 0x820000u) == 0, "point sprite texture coordinates (SPI_PS_INPUT_CNTL PT_SPRITE_TEX) are not implemented");
    }
}

constexpr std::uint32_t DepthControlMask = ~0x007007f0u;
// EXEC_ON_HIER_FAIL / EXEC_ON_NOOP / EXEC_IF_OVERLAPPED (bits 9, 10, 17) only force the pixel shader
// to run, which it always does here.
constexpr std::uint32_t ShaderControlMask = ~(0x0000f870u | 0x00020600u | 0x00010000u);
constexpr std::uint32_t PixelStageRunsMask = 0x000207c7u;
constexpr std::uint32_t AlphaToCoverageMask = ~0x0001ff00u;
constexpr std::uint32_t AlphaToCoverageUndithered = 0x0000aa01u;
constexpr std::uint32_t AlphaToCoverageDithered = 0x00018701u;
constexpr std::uint32_t AlphaToCoverageTwoSampleDithered = 0x0000e701u;

bool ditheredAlphaToCoverageWord(std::uint32_t word) {
    return word == AlphaToCoverageDithered || word == AlphaToCoverageTwoSampleDithered;
}

bool alphaToCoverageDisabled(const Registers& cx) {
    const auto control = find(cx, 0x203);
    return control != cx.end() && (control->second & 0x800u) != 0;
}

bool singleSampleDitheredAlphaSupported(const Registers& cx) {
    const auto config = find(cx, 0x2f8);
    const auto eqaa = find(cx, 0x201);
    const auto scan = find(cx, 0x292);
    return config != cx.end() && (config->second & 0x700007u) == 0u && eqaa != cx.end() && (eqaa->second & 0x207777u) == 0u && scan != cx.end() && (scan->second & 1u) == 0u;
}

bool ditheredAlphaSamplesSupported(const Registers& cx) {
    const auto config = find(cx, 0x2f8);
    const auto eqaa = find(cx, 0x201);
    return config != cx.end() && (config->second & 0x700007u) == 0x300003u && eqaa != cx.end() && (eqaa->second & 0x207777u) == 0x3303u;
}

bool twoSampleDitheredAlphaSamplesSupported(const Registers& cx) {
    const auto config = find(cx, 0x2f8);
    const auto eqaa = find(cx, 0x201);
    return config != cx.end() && (config->second & 0x700007u) == 0x100001u && eqaa != cx.end() && (eqaa->second & 0x207077u) == 0x1001u && ((eqaa->second >> 8u) & 7u) <= 1u;
}

bool twoSampleDitheredAlphaLocationsSupported(const Registers& cx) {
    const auto first = find(cx, 0x2fe);
    if (first == cx.end() || (first->second != 0xcc44u && first->second != 0xc44cu)) return false;
    for (std::uint32_t pixel = 1; pixel < 4; ++pixel) {
        const auto locations = find(cx, 0x2fe + pixel * 4u);
        if (locations == cx.end() || locations->second != first->second) return false;
    }
    return true;
}

bool ditheredAlphaLocationsSupported(const Registers& cx) {
    for (std::uint32_t pixel = 0; pixel < 4; ++pixel) {
        const auto first = find(cx, 0x2fe + pixel * 4u);
        const auto second = find(cx, 0x2ff + pixel * 4u);
        if (first == cx.end() || second == cx.end() || first->second != 0xbd153fd1u || second->second != 0x9773f95bu) return false;
    }
    return true;
}
constexpr std::uint32_t ScanModeMask = ~0x22u;
constexpr std::uint32_t ScanControlMask = ~0x76033fffu;
constexpr std::uint32_t PixelShaderIteratesSamples = 0x10000u;
constexpr std::uint32_t PixelSampleCoverageInput = 0x4000u;
constexpr std::uint32_t PixelSampleRateInputs = 0x2011u;
constexpr std::uint32_t ScreenOffsetMask = ~0x01ff01ffu;
constexpr std::uint32_t VertexRoundModeMask = 0x6u;
constexpr std::uint32_t HalfPixelCenterSubpixel256 = 0x29u;

bool vertexControlSupported(std::uint32_t word) {
    return (word & ~VertexRoundModeMask) == HalfPixelCenterSubpixel256;
}
// Bits 26/27 (ZCLIP_NEAR/FAR_DISABLE) become depth clamping; bit 19 selects the [0, 1] clip space;
// bit 16 disables clipping.
constexpr std::uint32_t UcpCullOnlyEnable = 0x20000u;
constexpr std::uint32_t ClipControlMask = ~(0x10000u | 0x80000u | 0x01000000u | 0x0c000000u);

std::uint32_t clipControlMask(const Registers& cx) {
    const auto exports = find(cx, 0x207);
    const bool hasClipDistances = exports != cx.end() && (exports->second & 0xffu) != 0u;
    return hasClipDistances ? ClipControlMask : (ClipControlMask & ~UcpCullOnlyEnable);
}

bool zFormatSupported(std::uint32_t format) {
    return format == 0u || format == 1u || format == 2u || format == 3u || format == 9u;
}

std::uint32_t shaderControlMask(std::uint32_t zFormat) {
    constexpr std::uint32_t zExportEnable = 0x1u;
    constexpr std::uint32_t stencilTestValExportEnable = 0x2u;
    constexpr std::uint32_t stencilOpValExportEnable = 0x4u;
    constexpr std::uint32_t maskExportEnable = 0x100u;
    auto mask = ShaderControlMask;
    if (zFormat != 0u && zFormatSupported(zFormat)) mask &= ~zExportEnable;
    if (zFormat == 2u || zFormat == 9u) mask &= ~(stencilTestValExportEnable | stencilOpValExportEnable);
    if (zFormat == 9u) mask &= ~maskExportEnable;
    return mask;
}

// Debug aid: APS5_IGNORE_DEPTH_TEST=1 renders depth- and stencil-tested draws without a depth
// target as if their tests always passed (wrong occlusion, but the draws run), so stages that
// depth-test everything can exercise the draw paths before depth targets exist.
bool IgnoreDepthTest() {
    static const bool ignore = std::getenv("APS5_IGNORE_DEPTH_TEST") != nullptr;
    return ignore;
}

bool depthSurfaceBound(const Registers& cx) {
    const auto z = find(cx, 0x010);
    const auto stencil = find(cx, 0x011);
    return (z != cx.end() && (z->second & 3u) != 0) || (stencil != cx.end() && (stencil->second & 1u) != 0);
}

std::uint32_t planeTests(const Registers& cx, std::uint32_t depthControl) {
    const auto z = find(cx, 0x010);
    const auto stencil = find(cx, 0x011);
    if (z != cx.end() && (z->second & 3u) == 0) depthControl &= ~2u;
    if (stencil != cx.end() && (stencil->second & 1u) == 0) depthControl &= ~1u;
    return depthControl & 0xbu;
}

bool depthPlanesAbsent(const Registers& cx) {
    const auto z = find(cx, 0x010);
    const auto stencil = find(cx, 0x011);
    return z != cx.end() && stencil != cx.end() && (z->second & 3u) == 0 && (stencil->second & 1u) == 0;
}

VkStencilOpState stencilFace(std::uint32_t compare, std::uint32_t ops, std::uint32_t refMask, bool readOnly, bool testValExport, bool opValExport, bool opValReference) {
    VkStencilOpState face{};
    face.compareOp = static_cast<VkCompareOp>(compare);
    face.compareMask = (refMask >> 8u) & 0xffu;
    face.writeMask = readOnly ? 0u : (refMask >> 16u) & 0xffu;
    const auto test = refMask & 0xffu;
    const auto opValue = refMask >> 24u;
    auto reference = test;
    auto fixed = compare == 0 || compare == 7 ? 0u : face.compareMask;
    std::uint32_t invertMask = 0;
    std::uint32_t inverted = 0;
    std::uint32_t logicMask = 0;
    const auto logic = [](std::uint32_t op) { return op == 10 || op == 11 || op == 12 || op == 15; };
    const auto convert = [&](std::uint32_t op, bool testFailed) {
        if (face.writeMask == 0) return VK_STENCIL_OP_KEEP;
        char detail[128];
        if (opValExport && ((op == 4 && !opValReference) || (op >= 5 && op != 7))) {
            std::snprintf(detail, sizeof(detail), "AGC graphics: stencil operation %u with a pixel shader that exports the stencil operation value is unsupported", op);
            throw std::runtime_error(detail);
        }
        if (logic(op)) {
            const auto bits = (op == 11 || op == 12 ? opValue : ~opValue) & face.writeMask;
            if (bits == 0) return VK_STENCIL_OP_KEEP;
            if (logicMask != 0 && logicMask != bits) {
                std::snprintf(detail, sizeof(detail), "AGC graphics: stencil logic operations on write masks 0x%02x and 0x%02x are unsupported", logicMask, bits);
                throw std::runtime_error(detail);
            }
            logicMask = bits;
            if (op != 11) return op == 10 ? VK_STENCIL_OP_ZERO : VK_STENCIL_OP_INVERT;
            if (testValExport) throw std::runtime_error("AGC graphics: stencil OR is unsupported with a pixel shader that exports the stencil test value");
            if ((~reference & fixed & bits) != 0) {
                std::snprintf(detail, sizeof(detail), "AGC graphics: stencil OR of 0x%02x against test value 0x%02x (masks 0x%02x/0x%02x) is unsupported", opValue, test, face.compareMask, face.writeMask);
                throw std::runtime_error(detail);
            }
            reference |= bits;
            fixed |= bits;
            return VK_STENCIL_OP_REPLACE;
        }
        switch (op) {
            case 0: return VK_STENCIL_OP_KEEP;
            case 1: return VK_STENCIL_OP_ZERO;
            case 2:
            case 3:
            case 4: {
                if (testValExport) {
                    if (op != 3) throw std::runtime_error("AGC graphics: stencil replacement by a value other than the test value is unsupported with a pixel shader that exports the stencil test value");
                    return VK_STENCIL_OP_REPLACE;
                }
                if (opValReference) {
                    if (op != 4) throw std::runtime_error("AGC graphics: stencil replacement by a value other than the operation value is unsupported with a pixel shader that exports the stencil operation value");
                    return VK_STENCIL_OP_REPLACE;
                }
                const auto value = op == 2 ? 0xffu : op == 3 ? test : opValue;
                if (((reference ^ value) & fixed & face.writeMask) != 0) {
                    const auto compared = test & face.compareMask;
                    const bool passKnown = compare == 2 || (compare == 3 && compared == face.compareMask) || (compare == 6 && compared == 0u);
                    const bool failKnown = compare == 5 || (compare == 1 && compared == 0u) || (compare == 4 && compared == face.compareMask);
                    const bool testValueKnown = testFailed ? failKnown : passKnown;
                    const auto flipped = (test ^ value) & face.writeMask;
                    if (testValueKnown && (face.writeMask & ~face.compareMask) == 0 && (invertMask == 0 || invertMask == flipped)) {
                        invertMask = flipped;
                        ++inverted;
                        return VK_STENCIL_OP_INVERT;
                    }
                    std::snprintf(detail, sizeof(detail), "AGC graphics: stencil replacement 0x%02x against test value 0x%02x (masks 0x%02x/0x%02x) is unsupported", value, test, face.compareMask, face.writeMask);
                    throw std::runtime_error(detail);
                }
                reference = (reference & ~face.writeMask) | (value & face.writeMask);
                fixed |= face.writeMask;
                return VK_STENCIL_OP_REPLACE;
            }
            case 5:
            case 6:
            case 8:
            case 9:
                if (opValue != 1) {
                    std::snprintf(detail, sizeof(detail), "AGC graphics: stencil add/subtract of 0x%02x is unsupported", opValue);
                    throw std::runtime_error(detail);
                }
                return op == 5 ? VK_STENCIL_OP_INCREMENT_AND_CLAMP : op == 6 ? VK_STENCIL_OP_DECREMENT_AND_CLAMP : op == 8 ? VK_STENCIL_OP_INCREMENT_AND_WRAP : VK_STENCIL_OP_DECREMENT_AND_WRAP;
            case 7: return VK_STENCIL_OP_INVERT;
            default:
                std::snprintf(detail, sizeof(detail), "AGC graphics: stencil operation %u is unsupported", op);
                throw std::runtime_error(detail);
        }
    };
    face.failOp = convert(ops & 0xfu, true);
    face.passOp = convert((ops >> 4u) & 0xfu, false);
    face.depthFailOp = convert((ops >> 8u) & 0xfu, false);
    if (invertMask != 0) {
        const auto active = ((ops & 0xfu) != 0u) + (((ops >> 4u) & 0xfu) != 0u) + (((ops >> 8u) & 0xfu) != 0u);
        if (inverted != active) throw std::runtime_error("AGC graphics: a stencil replacement drawn as an inversion beside another stencil operation is unsupported");
        face.writeMask = invertMask;
    }
    if (logicMask != 0) {
        const auto other = [&](std::uint32_t op) { return op != 0 && !logic(op); };
        if ((other(ops & 0xfu) || other((ops >> 4u) & 0xfu) || other((ops >> 8u) & 0xfu)) && logicMask != face.writeMask) {
            char detail[128];
            std::snprintf(detail, sizeof(detail), "AGC graphics: stencil operations 0x%03x combine a logic operation on write mask 0x%02x with write mask 0x%02x", ops & 0xfffu, logicMask, face.writeMask);
            throw std::runtime_error(detail);
        }
        face.writeMask = logicMask;
    }
    face.reference = reference;
    Require(!opValReference || compare == 0 || compare == 7 || face.compareMask == 0, "a stencil compare against the test value is unsupported with a pixel shader that exports the stencil operation value");
    return face;
}

DepthTarget decodeDepthPlane(const Registers& cx) {
    const auto viewRegister = find(cx, 0x002);
    const auto view = viewRegister == cx.end() ? 0u : viewRegister->second;
    const auto maxMip = (read(cx, 0x010) >> 16u) & 0xfu;
    const auto viewMip = maxMip == 0 ? 0u : (view >> 26u) & 0xfu;
    const auto zFormat = read(cx, 0x010) & 3u;
    const auto stencilRegister = find(cx, 0x011);
    const auto stencilInfo = stencilRegister == cx.end() ? 0u : stencilRegister->second;
    const bool stencil = (stencilInfo & 1u) != 0;
    const auto base = [&](std::uint32_t low, std::uint32_t highOffset) {
        const auto high = find(cx, highOffset);
        return (high == cx.end() ? 0ull : static_cast<std::uint64_t>(high->second & 0xffu) << 40u) | (static_cast<std::uint64_t>(read(cx, low)) << 8u);
    };
    DepthTarget depth{};
    depth.samples = 1u << ((read(cx, 0x010) >> 2u) & 3u);
    const bool gcn = ShaderRecompiler::GcnGuestShaders();
    depth.gcn = gcn;
    depth.depthSwizzle = gcn ? 0u : (read(cx, 0x010) >> 4u) & 31u;
    depth.iterate256 = !gcn && (read(cx, 0x010) & (1u << 20u)) != 0;
    depth.firstSlice = view & 0x1fffu;
    depth.lastSlice = (view >> 13u) & 0x7ffu;
    depth.address = zFormat != 0 ? base(0x012, 0x01a) : 0;
    depth.stencilAddress = stencil ? base(0x013, 0x01b) : 0;
    if (depth.samples != 1u && !gcn) {
        depth.pipeBankXor = static_cast<std::uint32_t>(depth.address & 65535u);
        depth.address &= ~std::uint64_t{65535u};
        depth.stencilAddress &= ~std::uint64_t{65535u};
        if (const auto surface = find(cx, 0x2af); surface != cx.end()) {
            depth.htilePipeAligned = (surface->second & (1u << 18u)) != 0;
            depth.htileVrsEncoding = (surface->second >> 19u) & 3u;
        }
    }
    if (gcn) {
        const auto size = read(cx, 0x016);
        depth.extent = {((size & 0x7ffu) + 1u) * 8u, (((size >> 11u) & 0x7ffu) + 1u) * 8u};
        if (zFormat != 0) depth.gcnTileMode = GcnTileMode((read(cx, 0x010) >> 20u) & 7u);
        const auto slice = find(cx, 0x017);
        depth.gcnSliceTiles = slice != cx.end() ? (slice->second & 0x3fffffu) + 1u : depth.extent.width / 8u * (depth.extent.height / 8u);
        if (depth.samples == 1u) {
            depth.depthSlicePitch = depth.gcnSliceTiles * 64u * (zFormat == 1 ? 2u : 4u);
            depth.stencilSlicePitch = depth.gcnSliceTiles * 64u;
        }
        depth.gcnDepthTileIndex = (read(cx, 0x010) >> 20u) & 7u;
        depth.gcnStencilTileIndex = (stencilInfo >> 20u) & 7u;
        depth.gcnDepthTileSplit = (read(cx, 0x010) >> 13u) & 7u;
        depth.gcnStencilTileSplit = (stencilInfo >> 13u) & 7u;
    } else {
        const auto size = read(cx, 0x007);
        depth.extent = {(size & 0x3fffu) + 1u, ((size >> 16u) & 0x3fffu) + 1u};
    }
    Require(!gcn || (maxMip == 0 && viewMip == 0), "PS4 depth targets with mip levels are not implemented");
    std::uint64_t htileSliceBytes = 0;
    std::uint64_t htileMipOffset = 0;
    if (maxMip != 0) {
        char message[320];
        std::snprintf(message, sizeof(message), "depth view mip %u of %u at %ux%u (DB_Z_INFO 0x%08x, DB_DEPTH_VIEW 0x%08x)", viewMip, maxMip + 1u, depth.extent.width, depth.extent.height, read(cx, 0x010), view);
        const std::string where(message);
        Require(viewMip <= maxMip, "the " + where + " is beyond the surface's mips");
        Require(depth.samples == 1u, "multisampled " + where + " is unsupported");
        Require(depth.depthSwizzle == XorSwizzleMode(TextureTileMode::kZ64KBX), "the " + where + " uses a swizzle other than 64 KiB Z_X");
        const auto depthMips = ComputeElementMipLayout(TextureTileMode::kZ64KBX, zFormat == 1 ? 2u : 4u, depth.extent.width, depth.extent.height, maxMip + 1u);
        const auto stencilMips = ComputeElementMipLayout(TextureTileMode::kZ64KBX, 1u, depth.extent.width, depth.extent.height, maxMip + 1u);
        Require(zFormat == 0 || !depthMips.at(viewMip).tail, "rendering the " + where + " into the packed mip tail is unsupported");
        Require(!stencil || !stencilMips.at(viewMip).tail, "rendering the stencil of the " + where + " into the packed mip tail is unsupported");
        depth.depthSlicePitch = static_cast<std::uint32_t>(ComputeSurfaceSize(depthMips, 1u));
        depth.stencilSlicePitch = static_cast<std::uint32_t>(ComputeSurfaceSize(stencilMips, 1u));
        if (zFormat != 0 && (read(cx, 0x010) & (1u << 29u)) != 0) {
            std::uint32_t firstTail = maxMip + 1u;
            for (std::uint32_t mip = 0; mip <= maxMip; ++mip) {
                if (depthMips.at(mip).tail) {
                    firstTail = mip;
                    break;
                }
            }
            htileSliceBytes = firstTail == maxMip + 1u ? 0u : HtileMetadataBytes({1u, 1u});
            for (auto mip = firstTail; mip-- > 0u;) {
                const auto mipBytes = HtileMetadataBytes({std::max((depth.extent.width + (1u << mip) - 1u) >> mip, 1u), std::max((depth.extent.height + (1u << mip) - 1u) >> mip, 1u)});
                if (mip == viewMip) {
                    htileMipOffset = htileSliceBytes;
                    Require(mipBytes == HtileMetadataBytes({depthMips.at(mip).width, depthMips.at(mip).height}), "the " + where + " needs more HTILE than its extent covers, which is unsupported");
                }
                htileSliceBytes += mipBytes;
            }
        }
        if (const auto slice = view & 0x1fffu; slice != 0) {
            if (depth.address != 0) depth.address += static_cast<std::uint64_t>(slice) * depth.depthSlicePitch;
            if (depth.stencilAddress != 0) depth.stencilAddress += static_cast<std::uint64_t>(slice) * depth.stencilSlicePitch;
        }
        if (depth.address != 0) depth.address += depthMips.at(viewMip).tiledOffset;
        if (depth.stencilAddress != 0) depth.stencilAddress += stencilMips.at(viewMip).tiledOffset;
        depth.extent = {depthMips.at(viewMip).width, depthMips.at(viewMip).height};
    } else if (const auto slice = view & 0x1fffu; slice != 0) {
        if (depth.address != 0) depth.address += static_cast<std::uint64_t>(slice) * (depth.depthSlicePitch != 0u ? depth.depthSlicePitch : DepthPlaneBytes(depth, zFormat == 1 ? 2u : 4u));
        if (depth.stencilAddress != 0) depth.stencilAddress += static_cast<std::uint64_t>(slice) * (depth.stencilSlicePitch != 0u ? depth.stencilSlicePitch : DepthPlaneBytes(depth, 1u));
    }
    depth.format = zFormat == 1 ? (stencil ? VK_FORMAT_D16_UNORM_S8_UINT : VK_FORMAT_D16_UNORM) : (stencil ? VK_FORMAT_D32_SFLOAT_S8_UINT : VK_FORMAT_D32_SFLOAT);
    depth.htileDepthOnly = (stencilInfo & (1u << 29u)) != 0u;
    depth.depthPartiallyResident = zFormat != 0 && (read(cx, 0x010) & 0x1000u) != 0;
    depth.stencilPartiallyResident = stencil && (stencilInfo & 0x1000u) != 0;
    if (const auto htile = find(cx, 0x005); zFormat != 0 && htile != cx.end() && htile->second != 0 && (read(cx, 0x010) & (1u << 29u)) != 0) {
        const auto sliceBytes = htileSliceBytes != 0u ? htileSliceBytes : DepthHtileBytes(depth);
        depth.htileSlicePitch = sliceBytes;
        depth.htileAddress = base(0x005, 0x01e) + static_cast<std::uint64_t>(view & 0x1fffu) * sliceBytes + htileMipOffset;
        depth.htileStencil = stencil && !depth.htileDepthOnly;
    }
    return depth;
}

void decodeDepth(const Registers& cx, std::uint32_t depthControl, bool testValExport, bool opValExport, State& result) {
    const bool opValReference = opValExport && StencilOperationValueReplaces(cx);
    zero(cx, 0x000, 0x0000101cu, "depth copy, resummarize or decompress draws (DB_RENDER_CONTROL)");
    const bool depthClear = (read(cx, 0x000) & 1u) != 0;
    const auto view = read(cx, 0x002);
    const auto zFormat = read(cx, 0x010) & 3u;
    const bool stencil = (read(cx, 0x011) & 1u) != 0;
    const bool stencilClear = stencil && (read(cx, 0x000) & 2u) != 0;
    Require(zFormat != 2, "Z_24 depth is unsupported");
    if (zFormat == 0) depthControl &= ~6u;
    if (!stencil) depthControl &= ~1u;
    const auto base = [&](std::uint32_t low, std::uint32_t highOffset) {
        const auto high = find(cx, highOffset);
        return (high == cx.end() ? 0ull : static_cast<std::uint64_t>(high->second & 0xffu) << 40u) | (static_cast<std::uint64_t>(read(cx, low)) << 8u);
    };
    const bool depthReadOnly = (view & 0x01000000u) != 0;
    const bool stencilReadOnly = (view & 0x02000000u) != 0;
    Require(!stencilClear || !stencilReadOnly, "stencil clear requires a writable stencil plane");
    Require(!stencilClear || !testValExport, "stencil clear with a pixel shader that exports the stencil test value is unsupported");
    Require(!depthClear || (zFormat != 0 && !depthReadOnly), "depth clear requires a writable depth plane");
    const auto readAddress = zFormat != 0 ? base(0x012, 0x01a) : 0;
    const auto stencilReadAddress = stencil ? base(0x013, 0x01b) : 0;
    const bool depthWritten = zFormat != 0 && !depthReadOnly && (depthClear || (depthControl & 6u) == 6u || (read(cx, 0x000) & 0x60u) != 0);
    Require(!depthWritten || base(0x014, 0x01c) == readAddress, "depth read and written at different addresses is unsupported");
    Require(!stencil || stencilReadOnly || base(0x015, 0x01d) == stencilReadAddress, "stencil read and written at different addresses is unsupported");
    auto depth = decodeDepthPlane(cx);
    depth.clearDepth = readFloat(cx, 0x00b);
    depth.clearStencil = static_cast<std::uint8_t>(read(cx, 0x00a) & 0xffu);
    result.depth = depth;
    result.depthTest = (depthControl & 2u) != 0;
    result.depthWrite = result.depthTest && (depthControl & 4u) != 0 && !depthReadOnly;
    result.depthCompare = static_cast<VkCompareOp>((depthControl >> 4u) & 7u);
    result.depthBoundsTest = (depthControl & 8u) != 0;
    if (result.depthBoundsTest) {
        Require(zFormat != 0, "depth bounds without a depth plane");
        result.minDepthBounds = readDepthBound(cx, 0x008);
        result.maxDepthBounds = readDepthBound(cx, 0x009);
    }
    if (depthClear) {
        result.depthTest = true;
        result.depthWrite = true;
        result.depthCompare = VK_COMPARE_OP_ALWAYS;
        result.depthBoundsTest = false;
    }
    result.stencilTest = (depthControl & 1u) != 0;
    if (stencilClear) {
        VkStencilOpState clear{};
        clear.failOp = VK_STENCIL_OP_REPLACE;
        clear.passOp = VK_STENCIL_OP_REPLACE;
        clear.depthFailOp = VK_STENCIL_OP_REPLACE;
        clear.compareOp = VK_COMPARE_OP_ALWAYS;
        clear.compareMask = 0xffu;
        clear.writeMask = 0xffu;
        clear.reference = depth.clearStencil;
        result.stencilTest = true;
        result.stencilFront = clear;
        result.stencilBack = clear;
    } else if (result.stencilTest) {
        const auto ops = read(cx, 0x10b);
        result.stencilFront = stencilFace((depthControl >> 8u) & 7u, ops, read(cx, 0x10c), stencilReadOnly, testValExport, opValExport, opValReference);
        result.stencilBack = (depthControl & 0x80u) != 0 ? stencilFace((depthControl >> 20u) & 7u, ops >> 12u, read(cx, 0x10d), stencilReadOnly, testValExport, opValExport, opValReference) : result.stencilFront;
    }
}

void decodeDepthBias(const Registers& cx, std::uint32_t raster, State& result) {
    const bool front = (result.cullMode & VK_CULL_MODE_FRONT_BIT) == 0;
    const bool back = (result.cullMode & VK_CULL_MODE_BACK_BIT) == 0;
    const bool frontBias = (raster & 0x800u) != 0;
    const bool backBias = (raster & 0x1000u) != 0;
    if (!(front && frontBias) && !(back && backBias)) return;
    const auto biasWord = [&](bool enabled, std::uint32_t offset) {
        const auto word = enabled ? read(cx, offset) : 0u;
        return word == std::bit_cast<std::uint32_t>(-0.0f) ? 0u : word;
    };
    const bool perFace = front && back && (biasWord(frontBias, 0x2e0) != biasWord(backBias, 0x2e2) || biasWord(frontBias, 0x2e1) != biasWord(backBias, 0x2e3));
    const bool d16 = result.depth->format == VK_FORMAT_D16_UNORM || result.depth->format == VK_FORMAT_D16_UNORM_S8_UINT;
    const auto format = find(cx, 0x2de) == cx.end() ? (d16 ? 0xf0u : 0x1e9u) : read(cx, 0x2de);
    if (format != 0xf0u && format != 0x1e9u) throw std::runtime_error("AGC graphics: " + zeroMessage(0x2de, format, "depth bias in units other than the depth format"));
    const auto scale = front && frontBias ? 0x2e0u : 0x2e2u;
    result.depthBias = true;
    result.depthBiasUnits = format == 0xf0u ? DepthBiasUnits::Unorm16 : DepthBiasUnits::Float;
    result.depthBiasSlope = frontBias || !perFace ? readFloat(cx, scale) / 16.0f : 0.0f;
    result.depthBiasConstant = frontBias || !perFace ? readFloat(cx, scale + 1u) : 0.0f;
    result.depthBiasClamp = readFloat(cx, 0x2df);
    if (!perFace) return;
    result.depthBiasPerFace = true;
    result.backDepthBiasSlope = backBias ? readFloat(cx, 0x2e2) / 16.0f : 0.0f;
    result.backDepthBiasConstant = backBias ? readFloat(cx, 0x2e3) : 0.0f;
}

bool depthPassThrough(std::uint32_t depthControl) {
    const bool stencil = (depthControl & 1u) != 0;
    const bool depth = (depthControl & 2u) != 0;
    const bool depthWrite = (depthControl & 4u) != 0;
    const bool passThroughDepth = !depth || (!depthWrite && ((depthControl >> 4u) & 7u) == 7u);
    const bool passThroughStencil = !stencil || (((depthControl >> 8u) & 7u) == 7u && ((depthControl & 0x80u) == 0 || ((depthControl >> 20u) & 7u) == 7u));
    return (stencil || depth) && passThroughDepth && passThroughStencil;
}

std::uint32_t effectiveDepthControl(std::uint32_t depthControl) {
    return (depthControl & 3u) == 0 ? depthControl & ~4u : depthControl;
}

constexpr std::array<std::array<std::int8_t, 2>, 2> StandardLocations2{{{4, 4}, {-4, -4}}};
constexpr std::array<std::array<std::int8_t, 2>, 4> StandardLocations4{{{-2, -6}, {6, -2}, {-6, 2}, {2, 6}}};
constexpr std::array<std::array<std::int8_t, 2>, 8> StandardLocations8{{{1, -3}, {-1, 3}, {5, 1}, {-3, -5}, {-5, 5}, {-7, -1}, {3, 7}, {7, -7}}};

std::string nonTriangleRejection(const QueueState& queue, const char* message, bool rectangles = false, bool lines = false, bool points = false) {
    const auto word = [](const Registers& registers, std::uint32_t offset, RegisterBank bank = RegisterBank::Context) -> std::optional<std::uint32_t> {
        const auto it = find(registers, offset, bank);
        if (it == registers.end()) return std::nullopt;
        return it->second;
    };
    const auto& cx = queue.context;
    const auto stages = word(cx, 0x2d5);
    if (!stages) return {};
    if ((*stages & 0x20u) != 0) {
        if (const auto output = word(cx, 0x29b); output && ((*output & 0x80000000u) != 0 || (*output & 0x3fu) != 2u)) return zeroMessage(0x29b, *output, message);
    } else if ((*stages & 4u) != 0) {
        if (const auto parameters = word(cx, 0x2db)) {
            const auto domain = *parameters & 3u;
            const auto topology = (*parameters >> 5u) & 7u;
            if ((domain != 1u && domain != 2u) || (topology != 2u && topology != 3u)) return zeroMessage(0x2db, *parameters, message);
        }
    } else if (const auto primitive = word(queue.userConfig, 0x242, RegisterBank::UserConfig); primitive && *primitive != 4u && *primitive != 5u && *primitive != 6u && *primitive != 21u && !(rectangles && (*primitive == 7u || *primitive == 17u)) && !(lines && (*primitive == 2u || *primitive == 3u)) && !(points && *primitive == 1u)) {
        return zeroMessage(0x242, *primitive, message);
    }
    return {};
}

std::string singleSampleMsaaRejection(const QueueState& queue) {
    const auto& cx = queue.context;
    const auto word = [](const Registers& registers, std::uint32_t offset, RegisterBank bank = RegisterBank::Context) -> std::optional<std::uint32_t> {
        const auto it = find(registers, offset, bank);
        if (it == registers.end()) return std::nullopt;
        return it->second;
    };
    for (std::uint32_t pixel = 0; pixel < 4; ++pixel) {
        const auto offset = 0x2feu + pixel * 4u;
        if (const auto locations = word(cx, offset); locations && (*locations & 0xffu) != 0) return zeroMessage(offset, *locations, "MSAA_ENABLE on a single-sample target whose sample is off the pixel center");
    }
    if (const auto alphaToMask = word(cx, 0x2dc); alphaToMask && (*alphaToMask & 1u) != 0 && !(ditheredAlphaToCoverageWord(*alphaToMask) && alphaToCoverageDisabled(cx))) return zeroMessage(0x2dc, *alphaToMask, "MSAA_ENABLE on a single-sample target with alpha-to-coverage");
    if (const auto conservative = word(cx, 0x313); conservative && (*conservative & ~0x001f6000u) != 0) return zeroMessage(0x313, *conservative, "MSAA_ENABLE on a single-sample target with conservative rasterization");
    return nonTriangleRejection(queue, "MSAA_ENABLE on a single-sample target for primitives other than triangles, lines, points and rectangles", true, true, true);
}

std::string singleSampleScanRejection(const QueueState& queue, const char* target) {
    const auto scan = std::string("a single-sample scan into a multisampled ") + target + " target ";
    if (auto reason = nonTriangleRejection(queue, (scan + "for primitives other than triangles and rectangles").c_str(), true); !reason.empty()) return reason;
    const auto& cx = queue.context;
    if (const auto eqaa = find(cx, 0x201); eqaa != cx.end() && (eqaa->second & 0x0f0c0000u) != 0) return zeroMessage(0x201, eqaa->second, (scan + "with Z interpolation or overrasterization (DB_EQAA)").c_str());
    if (PixelProgramSkipped(queue)) return {};
    constexpr std::uint32_t sampleIndex = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::Ancillary);
    const auto ena = find(cx, 0x1b3);
    const auto addr = find(cx, 0x1b4);
    if (ena != cx.end() && addr != cx.end() && (ena->second & addr->second & sampleIndex) != 0) return zeroMessage(0x1b3, ena->second, (scan + "with a pixel program reading the sample index").c_str());
    if (const auto control = find(cx, 0x203); control != cx.end() && (control->second & 0x100u) != 0) return zeroMessage(0x203, control->second, (scan + "with a sample-mask export").c_str());
    return {};
}

constexpr std::uint32_t CoveredCentroidIsCenter = 1u << 29u;
constexpr std::uint32_t SampleZeroRefusedInputs = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PerspectiveCentroid) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::LinearCentroid) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::SampleCoverage);
constexpr std::uint32_t CentroidInputs = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PerspectiveCentroid) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::LinearCentroid);

bool staticAnchors(const Registers& cx, std::uint32_t depthSamples) {
    const auto eqaa = find(cx, 0x201);
    return eqaa != cx.end() && (eqaa->second & 7u) == static_cast<std::uint32_t>(std::countr_zero(depthSamples)) && (eqaa->second & 0x100000u) != 0;
}

bool overrasterized(const Registers& cx, std::uint32_t samples) {
    const auto eqaa = find(cx, 0x201);
    const auto mode = find(cx, 0x292);
    return samples > 1u && eqaa != cx.end() && mode != cx.end() && (mode->second & 1u) != 0 && ((eqaa->second >> 24u) & 7u) == static_cast<std::uint32_t>(std::countr_zero(samples));
}

bool sampleCoverageSupported(const QueueState& queue, std::uint32_t samples, bool perSampleShading) {
    if (samples == 1u || PixelProgramSkipped(queue)) return true;
    const auto ena = find(queue.context, 0x1b3);
    const auto addr = find(queue.context, 0x1b4);
    if (ena == queue.context.end() || addr == queue.context.end()) return true;
    const auto inputs = ena->second & addr->second;
    return (inputs & PixelSampleCoverageInput) == 0u || (!perSampleShading && (inputs & PixelSampleRateInputs) == 0u);
}

void requireSampleCoverage(const QueueState& queue, const State& result) {
    Require(sampleCoverageSupported(queue, result.samples, result.perSampleShading), "SAMPLE_COVERAGE in a multisampled pixel shader that runs per sample, or reads sample-rate or ancillary inputs, is unsupported (the input holds the whole pixel's coverage, gl_SampleMaskIn only the invocation's samples)");
}

bool coveredCentroidSupported(const QueueState& queue) {
    const auto config = find(queue.context, 0x2f8);
    if (config == queue.context.end() || (config->second & CoveredCentroidIsCenter) == 0 || PixelProgramSkipped(queue)) return true;
    const auto ena = find(queue.context, 0x1b3);
    const auto addr = find(queue.context, 0x1b4);
    return ena != queue.context.end() && addr != queue.context.end() && (ena->second & addr->second & CentroidInputs) == 0;
}

std::array<std::uint32_t, 4> sampleMaskFields(std::uint32_t top, std::uint32_t bottom) {
    return {top & 0xffffu, top >> 16u, bottom & 0xffffu, bottom >> 16u};
}

std::string sampleMaskRejection(const QueueState& queue, std::uint32_t config, std::uint32_t top, std::uint32_t bottom) {
    const auto log2 = config & 7u;
    if (log2 > 3u) return {};
    const auto full = (1u << (1u << log2)) - 1u;
    auto masks = sampleMaskFields(top, bottom);
    for (auto& mask : masks) mask &= full;
    if (std::ranges::all_of(masks, [&](std::uint32_t mask) { return mask == full; })) return {};
    const bool uniform = std::ranges::all_of(masks, [&](std::uint32_t mask) { return mask == masks[0]; });
    const bool wholePixels = std::ranges::all_of(masks, [&](std::uint32_t mask) { return mask == 0u || mask == full; });
    char detail[96];
    std::snprintf(detail, sizeof(detail), " (PA_SC_AA_MASK_X0Y0_X1Y0=0x%08x, PA_SC_AA_MASK_X0Y1_X1Y1=0x%08x)", top, bottom);
    const auto conservative = find(queue.context, 0x313);
    if (conservative != queue.context.end() && (conservative->second & ~0x001f6000u) != 0) return std::string("AGC graphics: sample masks with conservative rasterization are unsupported") + detail;
    if (!wholePixels && uniform && !PixelProgramSkipped(queue)) {
        const auto ena = find(queue.context, 0x1b3);
        const auto addr = find(queue.context, 0x1b4);
        if (ena != queue.context.end() && addr != queue.context.end() && (ena->second & addr->second & CentroidInputs) != 0) return std::string("AGC graphics: sample masks that remove some samples of a pixel with centroid interpolation are unsupported") + detail;
    }
    return {};
}

std::array<std::uint16_t, 4> decodeQuadSampleMask(const Registers& cx, std::uint32_t samples) {
    const bool singleSample = (read(cx, 0x2f8) & 7u) == 0u;
    const auto full = (1u << samples) - 1u;
    const auto fields = sampleMaskFields(read(cx, 0x30e), read(cx, 0x30f));
    std::array<std::uint16_t, 4> masks{};
    for (std::size_t pixel = 0; pixel < masks.size(); ++pixel) masks[pixel] = static_cast<std::uint16_t>(singleSample ? ((fields[pixel] & 1u) != 0u ? full : 0u) : fields[pixel] & full);
    return masks;
}

std::uint32_t decodeSamples(const Registers& cx) {
    const auto config = read(cx, 0x2f8);
    zero(cx, 0x2f8, ~(0x7u | 0x1e000u | 0x700000u | CoveredCentroidIsCenter), "coverage conversion or nonstandard multisampling");
    const auto log2 = config & 7u;
    if (log2 == 0) {
        Require(((config >> 20u) & 7u) == 0, "exposed samples without multisampling are unsupported");
        return 1;
    }
    Require(log2 <= 3u, "more than eight samples are unsupported");
    Require(((config >> 20u) & 7u) == log2, "exposing fewer samples than are rasterized is unsupported");
    return 1u << log2;
}

void decodeSampleLocations(const Registers& cx, State& state) {
    const auto samples = state.samples;
    if (samples == 1) return;
    const std::span<const std::array<std::int8_t, 2>> standard = samples == 2 ? std::span<const std::array<std::int8_t, 2>>(StandardLocations2) : samples == 4 ? std::span<const std::array<std::int8_t, 2>>(StandardLocations4) : std::span<const std::array<std::int8_t, 2>>(StandardLocations8);
    for (std::uint32_t pixel = 0; pixel < 4; ++pixel) {
        for (std::uint32_t sample = 0; sample < samples; ++sample) {
            const auto word = read(cx, 0x2fe + pixel * 4u + sample / 4u);
            const auto bits = (word >> (8u * (sample % 4u))) & 0xffu;
            const auto x = static_cast<std::int8_t>(static_cast<std::uint8_t>(bits << 4u)) >> 4;
            const auto y = static_cast<std::int8_t>(static_cast<std::uint8_t>(bits & 0xf0u)) >> 4;
            state.sampleLocations[pixel * 8u + sample] = static_cast<std::uint8_t>(bits);
            state.customSampleLocations |= x != standard[sample][0] || y != standard[sample][1];
            state.sampleLocationGrid |= bits != state.sampleLocations[sample];
        }
    }
}

bool rasterizesSampleZeroOnly(const Registers& cx, const State& state) {
    if (state.samples <= 1 || state.alphaToCoverage || (read(cx, 0x292) & 1u) == 0) return false;
    const auto inputs = read(cx, 0x1b3) & read(cx, 0x1b4);
    const auto refused = state.perSampleShading ? ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::SampleCoverage) : SampleZeroRefusedInputs;
    return (inputs & refused) == 0;
}

std::uint8_t standardLocationBits(std::uint32_t samples, std::uint32_t sample) {
    if (samples == 1) return 0;
    const auto& standard = samples == 2 ? StandardLocations2[sample] : samples == 4 ? StandardLocations4[sample] : StandardLocations8[sample];
    return static_cast<std::uint8_t>((standard[0] & 0xf) | ((standard[1] & 0xf) << 4u));
}

void rasterizeLeadingSamples(State& state, std::uint32_t samples) {
    std::array<std::uint8_t, 32> leading{};
    bool custom = false;
    bool grid = false;
    for (std::uint32_t pixel = 0; pixel < 4; ++pixel) {
        for (std::uint32_t sample = 0; sample < samples; ++sample) {
            const auto bits = state.sampleLocations[pixel * 8u + sample];
            leading[pixel * 8u + sample] = bits;
            custom |= bits != standardLocationBits(samples, sample);
            grid |= bits != state.sampleLocations[sample];
        }
    }
    state.samples = samples;
    state.leadingSamples = true;
    state.perSampleShading = false;
    state.sampleLocations = leading;
    state.customSampleLocations = custom;
    state.sampleLocationGrid = grid;
}

void requireLeadingSamples(const QueueState& queue, const State& state) {
    const auto& cx = queue.context;
    Require(!state.alphaToCoverage, "a target with fewer samples than the rasterizer is unsupported with alpha-to-coverage");
    Require(!state.perSampleShading, "a target with fewer samples than the rasterizer is unsupported with PS_ITER_SAMPLE");
    if (!PixelProgramSkipped(queue)) {
        const auto inputs = read(cx, 0x1b3) & read(cx, 0x1b4);
        if ((inputs & (SampleZeroRefusedInputs | PixelSampleRateInputs)) != 0) throw std::runtime_error("AGC graphics: " + zeroMessage(0x1b3, inputs, "a target with fewer samples than the rasterizer with a centroid, sample, ancillary or coverage pixel input"));
        if (const auto control = read(cx, 0x203); (control & 0x101u) != 0) throw std::runtime_error("AGC graphics: " + zeroMessage(0x203, control, "a target with fewer samples than the rasterizer with a depth or sample-mask export"));
    }
    const auto eqaaEntry = find(cx, 0x201);
    const auto eqaa = eqaaEntry == cx.end() ? 0u : eqaaEntry->second;
    if ((eqaa & 0x0f000000u) != 0) throw std::runtime_error("AGC graphics: " + zeroMessage(0x201, eqaa, "a target with fewer samples than the rasterizer with overrasterization (DB_EQAA)"));
    if ((eqaa & 0x00080000u) != 0 && (read(cx, 0x200) & 2u) != 0) throw std::runtime_error("AGC graphics: " + zeroMessage(0x201, eqaa, "a target with fewer samples than the rasterizer with a depth test and source Z interpolation (DB_EQAA)"));
}

std::array<int, 2> locationOf(std::uint8_t bits) {
    return {static_cast<int>(bits & 7u) - static_cast<int>(bits & 8u), static_cast<int>((bits >> 4u) & 7u) - static_cast<int>((bits >> 4u) & 8u)};
}

std::array<std::uint32_t, 4> anchorMapOf(const State& state, std::uint32_t storedSamples) {
    std::array<std::uint32_t, 4> map{};
    for (std::uint32_t pixel = 0; pixel < map.size(); ++pixel) {
        auto word = KeptSampleOrder;
        for (std::uint32_t sample = storedSamples; sample < state.samples; ++sample) {
            const auto at = locationOf(state.sampleLocations[pixel * 8u + sample]);
            std::uint32_t nearest = 0;
            int best = std::numeric_limits<int>::max();
            for (std::uint32_t stored = 0; stored < storedSamples; ++stored) {
                const auto anchor = locationOf(state.sampleLocations[pixel * 8u + stored]);
                const auto distance = (at[0] - anchor[0]) * (at[0] - anchor[0]) + (at[1] - anchor[1]) * (at[1] - anchor[1]);
                if (distance < best) {
                    best = distance;
                    nearest = stored;
                }
            }
            word = (word & ~(0xfu << (4u * sample))) | (nearest << (4u * sample));
        }
        map[pixel] = word;
    }
    return map;
}

void requireAnchoredDepthSamples(const QueueState& queue, const State& state) {
    const auto& cx = queue.context;
    Require(!state.depthWrite, "a depth target with fewer samples than the rasterizer is unsupported for color-writing draws that write or clear depth");
    Require(!state.depthTest && !state.depthBoundsTest, "a depth target with fewer samples than the rasterizer is unsupported for color-writing draws with a depth or depth-bounds test");
    Require(!state.alphaToCoverage, "a depth target with fewer samples than the rasterizer is unsupported for color-writing draws with alpha-to-coverage");
    Require(!state.perSampleShading, "a depth target with fewer samples than the rasterizer is unsupported for color-writing draws with PS_ITER_SAMPLE");
    if (!PixelProgramSkipped(queue)) {
        const auto inputs = read(cx, 0x1b3) & read(cx, 0x1b4);
        if ((inputs & (SampleZeroRefusedInputs | PixelSampleRateInputs)) != 0) throw std::runtime_error("AGC graphics: " + zeroMessage(0x1b3, inputs, "a depth target with fewer samples than the rasterizer in a color-writing draw with a centroid, sample, ancillary or coverage pixel input"));
        if (const auto control = read(cx, 0x203); (control & 0x101u) != 0) throw std::runtime_error("AGC graphics: " + zeroMessage(0x203, control, "a depth target with fewer samples than the rasterizer in a color-writing draw with a depth or sample-mask export"));
    }
    const auto eqaaEntry = find(cx, 0x201);
    const auto eqaa = eqaaEntry == cx.end() ? 0u : eqaaEntry->second;
    if ((eqaa & 0x0f000000u) != 0) throw std::runtime_error("AGC graphics: " + zeroMessage(0x201, eqaa, "a depth target with fewer samples than the rasterizer in a color-writing draw with overrasterization (DB_EQAA)"));
    if ((eqaa & 7u) < static_cast<std::uint32_t>(std::countr_zero(state.depth->samples))) throw std::runtime_error("AGC graphics: " + zeroMessage(0x201, eqaa, "a depth target with fewer samples than the rasterizer in a color-writing draw with fewer anchor samples than the depth target's samples (DB_EQAA.MAX_ANCHOR_SAMPLES)"));
}

bool documentedRop(std::uint32_t rop) {
    return (rop >> 4u) == (rop & 0xfu) || ((rop >> 2u) & 0x33u) == (rop & 0x33u);
}

bool colorControlSupported(std::uint32_t colorControl, bool hasColorTarget) {
    colorControl &= ~1u;
    return ((colorControl & ~0xff0000u) == 0x10u && documentedRop((colorControl >> 16u) & 0xffu)) || ((colorControl >> 4u) & 7u) == 0u || (!hasColorTarget && (colorControl & ~0x70u) == 0xcc0000u);
}

std::string colorControlMessage(std::uint32_t colorControl) {
    static constexpr const char* modes[8] = {"disable", "normal", "eliminate fast clear", "resolve", "decompress", "FMASK decompress", "DCC decompress", "reserved"};
    char text[160];
    std::snprintf(text, sizeof(text), "AGC graphics: only normal color rendering with a ROP3 code of the source or brush form is supported (CB_COLOR_CONTROL 0x%08x, mode %s)", colorControl, modes[(colorControl >> 4u) & 7u]);
    return text;
}

VkBlendFactor blendFactor(std::uint32_t value) {
    switch (value) {
        case 0: return VK_BLEND_FACTOR_ZERO;
        case 1: return VK_BLEND_FACTOR_ONE;
        case 2: return VK_BLEND_FACTOR_SRC_COLOR;
        case 3: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        case 4: return VK_BLEND_FACTOR_SRC_ALPHA;
        case 5: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        case 6: return VK_BLEND_FACTOR_DST_ALPHA;
        case 7: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
        case 8: return VK_BLEND_FACTOR_DST_COLOR;
        case 9: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
        case 10: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
        case 13: return VK_BLEND_FACTOR_CONSTANT_COLOR;
        case 14: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
        case 15: return VK_BLEND_FACTOR_SRC1_COLOR;
        case 16: return VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR;
        case 17: return VK_BLEND_FACTOR_SRC1_ALPHA;
        case 18: return VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA;
        case 19: return VK_BLEND_FACTOR_CONSTANT_ALPHA;
        case 20: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
        default: throw std::runtime_error("AGC graphics: unsupported blend factor " + std::to_string(value));
    }
}

VkBlendFactor colorFactorWithOpaqueDestination(VkBlendFactor factor) {
    switch (factor) {
        case VK_BLEND_FACTOR_DST_ALPHA: return VK_BLEND_FACTOR_ONE;
        case VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA: return VK_BLEND_FACTOR_ZERO;
        case VK_BLEND_FACTOR_SRC_ALPHA_SATURATE: return VK_BLEND_FACTOR_ZERO;
        default: return factor;
    }
}

VkBlendFactor alphaFactorWithOpaqueDestination(VkBlendFactor factor) {
    switch (factor) {
        case VK_BLEND_FACTOR_DST_ALPHA: case VK_BLEND_FACTOR_DST_COLOR: return VK_BLEND_FACTOR_ONE;
        case VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA: case VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR: return VK_BLEND_FACTOR_ZERO;
        default: return factor;
    }
}

VkBlendFactor alphaFactorOnRedChannel(VkBlendFactor factor) {
    switch (factor) {
        case VK_BLEND_FACTOR_DST_ALPHA: return VK_BLEND_FACTOR_DST_COLOR;
        case VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
        case VK_BLEND_FACTOR_SRC_ALPHA_SATURATE: return VK_BLEND_FACTOR_ONE;
        case VK_BLEND_FACTOR_CONSTANT_COLOR: return VK_BLEND_FACTOR_CONSTANT_ALPHA;
        case VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
        default: return factor;
    }
}

bool secondSource(VkBlendFactor factor) {
    return factor == VK_BLEND_FACTOR_SRC1_COLOR || factor == VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR || factor == VK_BLEND_FACTOR_SRC1_ALPHA || factor == VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA;
}

VkBlendOp blendOp(std::uint32_t value) {
    switch (value) {
        case 0: return VK_BLEND_OP_ADD;
        case 1: return VK_BLEND_OP_SUBTRACT;
        case 2: return VK_BLEND_OP_MIN;
        case 3: return VK_BLEND_OP_MAX;
        case 4: return VK_BLEND_OP_REVERSE_SUBTRACT;
        default: throw std::runtime_error("AGC graphics: unsupported blend operation " + std::to_string(value));
    }
}

constexpr std::uint8_t TermComplement = 0x80u;
constexpr std::uint8_t TermUnsupported = 0xffu;

std::uint8_t exportTerm(std::uint32_t component) {
    return static_cast<std::uint8_t>(1u + component);
}

std::uint8_t destinationTerm(std::uint32_t component) {
    return static_cast<std::uint8_t>(5u + component);
}

std::uint8_t guestBlendTerm(VkBlendFactor factor, std::uint32_t component) {
    switch (factor) {
        case VK_BLEND_FACTOR_ZERO: return 0u;
        case VK_BLEND_FACTOR_ONE: return TermComplement;
        case VK_BLEND_FACTOR_SRC_COLOR: return exportTerm(component);
        case VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR: return TermComplement | exportTerm(component);
        case VK_BLEND_FACTOR_SRC_ALPHA: return exportTerm(0u);
        case VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA: return TermComplement | exportTerm(0u);
        case VK_BLEND_FACTOR_DST_COLOR: return destinationTerm(component);
        case VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR: return TermComplement | destinationTerm(component);
        case VK_BLEND_FACTOR_DST_ALPHA: return destinationTerm(0u);
        case VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA: return TermComplement | destinationTerm(0u);
        case VK_BLEND_FACTOR_SRC_ALPHA_SATURATE: return component == 0u ? TermComplement : TermUnsupported;
        default: return TermUnsupported;
    }
}

std::uint8_t routedTerm(std::uint32_t route, std::uint32_t component) {
    namespace Code = ShaderRecompiler::ReversedBlendCode;
    switch (route) {
        case Code::Own: return exportTerm(component);
        case Code::Component0: return exportTerm(0u);
        case Code::Zero: return 0u;
        default: return TermComplement;
    }
}

std::uint8_t hostBlendTerm(VkBlendFactor factor, std::uint32_t component, const std::array<std::uint32_t, 4>& color, const std::array<std::uint32_t, 4>& second) {
    switch (factor) {
        case VK_BLEND_FACTOR_ZERO: return 0u;
        case VK_BLEND_FACTOR_ONE: return TermComplement;
        case VK_BLEND_FACTOR_SRC_COLOR: return routedTerm(color[component], component);
        case VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR: return TermComplement ^ routedTerm(color[component], component);
        case VK_BLEND_FACTOR_SRC_ALPHA: return routedTerm(color[3], 3u);
        case VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA: return TermComplement ^ routedTerm(color[3], 3u);
        case VK_BLEND_FACTOR_DST_COLOR: return destinationTerm(component);
        case VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR: return TermComplement | destinationTerm(component);
        case VK_BLEND_FACTOR_DST_ALPHA: return destinationTerm(3u);
        case VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA: return TermComplement | destinationTerm(3u);
        case VK_BLEND_FACTOR_SRC1_COLOR: return routedTerm(second[component], component);
        case VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR: return TermComplement ^ routedTerm(second[component], component);
        case VK_BLEND_FACTOR_SRC1_ALPHA: return routedTerm(second[3], 3u);
        case VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA: return TermComplement ^ routedTerm(second[3], 3u);
        default: return TermUnsupported;
    }
}

struct BlendRouting {
    std::array<VkBlendFactor, 4> factors;
    std::uint32_t code;
};

std::optional<BlendRouting> routeReversedBlend(const std::array<VkBlendFactor, 2>& color, const std::array<VkBlendFactor, 2>& alpha) {
    namespace Code = ShaderRecompiler::ReversedBlendCode;
    static constexpr std::array<VkBlendFactor, 14> colorFactors{
        VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_SRC_COLOR, VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_FACTOR_DST_COLOR,
        VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR, VK_BLEND_FACTOR_DST_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA, VK_BLEND_FACTOR_SRC1_COLOR, VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR, VK_BLEND_FACTOR_SRC1_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA};
    static constexpr std::array<VkBlendFactor, 8> alphaFactors{
        VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_FACTOR_DST_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA, VK_BLEND_FACTOR_SRC1_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA};
    std::array<std::array<std::uint8_t, 2>, 4> wanted{};
    std::uint32_t replaceable = 0;
    for (std::uint32_t component = 0; component < 4; ++component) {
        for (std::size_t position = 0; position < 2; ++position) {
            wanted[component][position] = guestBlendTerm(component == 0u ? alpha[position] : color[position], component);
            if (wanted[component][position] == TermUnsupported) return std::nullopt;
        }
        if (wanted[component][0] == TermComplement) replaceable |= 1u << component;
    }
    const auto search = [&](bool routed) -> std::optional<BlendRouting> {
        const auto usable = [&](VkBlendFactor factor) { return routed || !secondSource(factor); };
        const std::uint32_t routeCount = routed ? 4u : 1u;
        std::uint32_t ones = 0;
        do {
            std::array<std::uint32_t, 4> colorRoutes{};
            for (std::uint32_t component = 0; component < 4; ++component) colorRoutes[component] = ((ones >> component) & 1u) != 0 ? Code::One : Code::Own;
            const auto matches = [&](VkBlendFactor factor, std::size_t position, std::uint32_t component, const std::array<std::uint32_t, 4>& second) {
                const auto term = hostBlendTerm(factor, component, colorRoutes, second);
                if (position == 1 || colorRoutes[component] == Code::Own) return term == wanted[component][position];
                return term == exportTerm(component);
            };
            for (std::uint32_t secondAlpha = 0; secondAlpha < routeCount; ++secondAlpha) {
                const std::array<std::uint32_t, 4> second{Code::Own, Code::Own, Code::Own, secondAlpha};
                std::array<std::optional<VkBlendFactor>, 2> alphaFactor{};
                for (std::size_t position = 0; position < 2; ++position) {
                    const auto found = std::find_if(alphaFactors.begin(), alphaFactors.end(), [&](VkBlendFactor factor) { return usable(factor) && matches(factor, position, 3u, second); });
                    if (found != alphaFactors.end()) alphaFactor[position] = *found;
                }
                if (!alphaFactor[0] || !alphaFactor[1]) continue;
                std::array<std::array<std::array<std::uint8_t, 3>, colorFactors.size()>, 2> masks{};
                for (std::size_t position = 0; position < 2; ++position) {
                    for (std::size_t index = 0; index < colorFactors.size(); ++index) {
                        if (!usable(colorFactors[index])) continue;
                        for (std::uint32_t component = 0; component < 3; ++component) {
                            auto routes = second;
                            for (std::uint32_t route = 0; route < routeCount; ++route) {
                                routes[component] = route;
                                if (matches(colorFactors[index], position, component, routes)) masks[position][index][component] |= static_cast<std::uint8_t>(1u << route);
                            }
                        }
                    }
                }
                for (std::size_t source = 0; source < colorFactors.size(); ++source) {
                    for (std::size_t destination = 0; destination < colorFactors.size(); ++destination) {
                        std::uint32_t code = Code::Enable;
                        for (std::uint32_t component = 0; component < 4; ++component) {
                            const auto shared = component == 3u ? 1u << secondAlpha : static_cast<std::uint32_t>(masks[0][source][component] & masks[1][destination][component]);
                            if (shared == 0u) {
                                code = 0u;
                                break;
                            }
                            const auto route = static_cast<std::uint32_t>(std::countr_zero(shared));
                            code |= (colorRoutes[component] << (Code::ColorShift + Code::RouteBits * component)) | (route << (Code::SecondShift + Code::RouteBits * component));
                        }
                        if (code != 0u) return BlendRouting{{colorFactors[source], colorFactors[destination], *alphaFactor[0], *alphaFactor[1]}, routed ? code : 0u};
                    }
                }
            }
            ones = (ones - replaceable) & replaceable;
        } while (routed && ones != 0u);
        return std::nullopt;
    };
    if (auto native = search(false)) return native;
    return search(true);
}

struct DecodedColorFormat {
    VkFormat format;
    std::uint32_t elementBytes;
    std::uint8_t componentMapping = 0xe4u;
    ShaderRecompiler::ColorExportPacking packing = ShaderRecompiler::ColorExportPacking::None;
};

bool UintPacked(ShaderRecompiler::ColorExportPacking packing) {
    return packing == ShaderRecompiler::ColorExportPacking::Uint || packing == ShaderRecompiler::ColorExportPacking::UintClamp8 || packing == ShaderRecompiler::ColorExportPacking::UintClamp16 || packing == ShaderRecompiler::ColorExportPacking::UintMask8 || packing == ShaderRecompiler::ColorExportPacking::UintMask16 || packing == ShaderRecompiler::ColorExportPacking::UintClamp10_10_10_2 || packing == ShaderRecompiler::ColorExportPacking::UintMask10_10_10_2;
}

bool NibblePacked(ShaderRecompiler::ColorExportPacking packing) {
    return packing == ShaderRecompiler::ColorExportPacking::Unorm4_4_4_4 || packing == ShaderRecompiler::ColorExportPacking::Unorm4_4_4_4Truncated;
}

bool AlphaPacked(ShaderRecompiler::ColorExportPacking packing) {
    return NibblePacked(packing) || packing == ShaderRecompiler::ColorExportPacking::Unorm10_10_10_2;
}

const char* PackedColorTargetName(ShaderRecompiler::ColorExportPacking packing) {
    if (NibblePacked(packing)) return "4_4_4_4 unorm";
    if (packing == ShaderRecompiler::ColorExportPacking::Unorm10_10_10_2) return "10_10_10_2 unorm";
    if (UintPacked(packing)) return "unsigned integer";
    return packing == ShaderRecompiler::ColorExportPacking::Float11_11_10 ? "11_11_10 float" : "10_11_11 unorm";
}

ShaderRecompiler::ColorExportPacking NarrowUintPacking(VkFormat format, ShaderRecompiler::ColorExportPacking eight, ShaderRecompiler::ColorExportPacking sixteen, ShaderRecompiler::ColorExportPacking ten) {
    if (format == VK_FORMAT_R8_UINT || format == VK_FORMAT_R8G8_UINT || format == VK_FORMAT_R8G8B8A8_UINT) return eight;
    if (format == VK_FORMAT_R16_UINT || format == VK_FORMAT_R16G16_UINT || format == VK_FORMAT_R16G16B16A16_UINT) return sixteen;
    if (format == VK_FORMAT_A2B10G10R10_UINT_PACK32) return ten;
    return ShaderRecompiler::ColorExportPacking::Uint;
}

bool NarrowSintFormat(VkFormat format) {
    return format == VK_FORMAT_R8_SINT || format == VK_FORMAT_R8G8_SINT || format == VK_FORMAT_R8G8B8A8_SINT || format == VK_FORMAT_R16_SINT || format == VK_FORMAT_R16G16_SINT || format == VK_FORMAT_R16G16B16A16_SINT;
}

ShaderRecompiler::ColorExportPacking UnormTruncation(VkFormat format) {
    switch (format) {
        case VK_FORMAT_R8_UNORM:
        case VK_FORMAT_R8G8_UNORM:
        case VK_FORMAT_R8G8B8A8_UNORM:
        case VK_FORMAT_B8G8R8A8_UNORM:
            return ShaderRecompiler::ColorExportPacking::UnormTruncated8;
        case VK_FORMAT_R16_UNORM:
        case VK_FORMAT_R16G16_UNORM:
        case VK_FORMAT_R16G16B16A16_UNORM:
            return ShaderRecompiler::ColorExportPacking::UnormTruncated16;
        case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
        case VK_FORMAT_A2R10G10B10_UNORM_PACK32:
            return ShaderRecompiler::ColorExportPacking::UnormTruncated10_10_10_2;
        case VK_FORMAT_R5G6B5_UNORM_PACK16:
            return ShaderRecompiler::ColorExportPacking::UnormTruncated5_6_5;
        case VK_FORMAT_A1R5G5B5_UNORM_PACK16:
            return ShaderRecompiler::ColorExportPacking::UnormTruncated5_5_5_1;
        default:
            return ShaderRecompiler::ColorExportPacking::None;
    }
}

void ApplyRoundMode(ColorTarget& color, std::uint32_t info) {
    constexpr std::uint32_t RoundModeTruncate = 0x00040000u;
    if ((info & RoundModeTruncate) == 0) return;
    Require(color.packing != ShaderRecompiler::ColorExportPacking::Unorm10_10_10_2, "truncating (ROUND_MODE) 10_10_10_2 unorm color targets are unsupported");
    if (color.packing == ShaderRecompiler::ColorExportPacking::Unorm4_4_4_4) color.packing = ShaderRecompiler::ColorExportPacking::Unorm4_4_4_4Truncated;
    if (color.packing == ShaderRecompiler::ColorExportPacking::Unorm10_11_11) color.packing = ShaderRecompiler::ColorExportPacking::Unorm10_11_11Truncated;
    color.truncation = UnormTruncation(color.format);
}

bool WordPacked(ShaderRecompiler::ColorExportPacking packing) {
    return packing == ShaderRecompiler::ColorExportPacking::Unorm10_11_11 || packing == ShaderRecompiler::ColorExportPacking::Unorm10_11_11Truncated || packing == ShaderRecompiler::ColorExportPacking::Float11_11_10 || AlphaPacked(packing);
}

// CB_COLOR_INFO FORMAT / NUMBER_TYPE / COMP_SWAP to a Vulkan attachment format. AMD formats list
// components from the least significant bits, as Vulkan's non-packed formats do.
DecodedColorFormat DecodeColorFormatRaw(std::uint32_t format, std::uint32_t number, std::uint32_t swap) {
    constexpr std::uint32_t unorm = 0, snorm = 1, sint = 5, srgb = 6, floating = 7;
    constexpr std::uint32_t uint = 4;
    const auto fail = [&]() -> DecodedColorFormat {
        throw std::runtime_error("AGC graphics: unsupported color format " + std::to_string(format) + " number type " + std::to_string(number) + " component swap " + std::to_string(swap));
    };
    const bool alternate = swap == 1;
    const auto rgbaMapping = static_cast<std::uint8_t>(alternate ? 0xc6u : swap == 2 ? 0x1bu : swap == 3 ? 0x93u : 0xe4u);
    const auto pairMapping = static_cast<std::uint8_t>(alternate ? 0xecu : swap == 2 ? 0xe1u : swap == 3 ? 0xe3u : 0xe4u);
    const auto single = [&](VkFormat vkFormat, std::uint32_t bytes) { return DecodedColorFormat{vkFormat, bytes, static_cast<std::uint8_t>((0xe4u & ~3u) | swap)}; };
    if (swap > 1 && format != 1 && format != 2 && format != 3 && format != 4 && format != 5 && format != 6 && format != 7 && format != 8 && format != 10 && format != 11 && format != 12 && format != 14 && format != 16 && format != 17 && format != 19) return fail();
    switch (format) {
        case 1:
            if (number == unorm) return single(VK_FORMAT_R8_UNORM, 1);
            if (number == snorm) return single(VK_FORMAT_R8_SNORM, 1);
            if (number == uint) return single(VK_FORMAT_R8_UINT, 1);
            if (number == sint) return single(VK_FORMAT_R8_SINT, 1);
            if (number == srgb && swap == 0) return single(VK_FORMAT_R8_SRGB, 1);
            return fail();
        case 2:
            if (number == unorm) return single(VK_FORMAT_R16_UNORM, 2);
            if (number == snorm) return single(VK_FORMAT_R16_SNORM, 2);
            if (number == floating) return single(VK_FORMAT_R16_SFLOAT, 2);
            if (number == uint) return single(VK_FORMAT_R16_UINT, 2);
            if (number == sint) return single(VK_FORMAT_R16_SINT, 2);
            return fail();
        case 3:
            if (number == unorm) return {VK_FORMAT_R8G8_UNORM, 2, pairMapping};
            if (number == snorm) return {VK_FORMAT_R8G8_SNORM, 2, pairMapping};
            if (number == uint) return {VK_FORMAT_R8G8_UINT, 2, pairMapping};
            if (number == sint) return {VK_FORMAT_R8G8_SINT, 2, pairMapping};
            return fail();
        case 4:
            if (number == floating) return single(VK_FORMAT_R32_SFLOAT, 4);
            if (number == uint) return single(VK_FORMAT_R32_UINT, 4);
            if (number == sint) return single(VK_FORMAT_R32_SINT, 4);
            return fail();
        case 5:
            if (number == floating) return {VK_FORMAT_R16G16_SFLOAT, 4, pairMapping};
            if (number == unorm) return {VK_FORMAT_R16G16_UNORM, 4, pairMapping};
            if (number == snorm) return {VK_FORMAT_R16G16_SNORM, 4, pairMapping};
            if (number == uint) return {VK_FORMAT_R16G16_UINT, 4, pairMapping};
            if (number == sint) return {VK_FORMAT_R16G16_SINT, 4, pairMapping};
            return fail();
        case 6:
            // COLOR_10_11_11: red in the low 11 bits, the Vulkan B10G11R11 packing.
            if ((swap != 0 && swap != 2) || (number != floating && number != unorm)) return fail();
            if (number == unorm) return {VK_FORMAT_R32_UINT, 4, static_cast<std::uint8_t>(swap == 2 ? 0xc6u : 0xe4u), ShaderRecompiler::ColorExportPacking::Unorm10_11_11};
            return {VK_FORMAT_B10G11R11_UFLOAT_PACK32, 4, static_cast<std::uint8_t>(swap == 2 ? 0xc6u : 0xe4u)};
        case 7:
            if ((swap != 0 && swap != 2) || number != floating) return fail();
            return {VK_FORMAT_R32_UINT, 4, static_cast<std::uint8_t>(swap == 2 ? 0xc6u : 0xe4u), ShaderRecompiler::ColorExportPacking::Float11_11_10};
        case 8:
            if (number != unorm) return fail();
            return {VK_FORMAT_R32_UINT, 4, rgbaMapping, ShaderRecompiler::ColorExportPacking::Unorm10_10_10_2};
        case 9:
            // COLOR_2_10_10_10 keeps red in the low bits, the Vulkan A2B10G10R10 packing.
            if (number == uint && !alternate) return {VK_FORMAT_A2B10G10R10_UINT_PACK32, 4};
            if (number != unorm) return fail();
            return {alternate ? VK_FORMAT_A2R10G10B10_UNORM_PACK32 : VK_FORMAT_A2B10G10R10_UNORM_PACK32, 4};
        case 10: {
            const auto reversed = static_cast<std::uint8_t>(swap == 2 ? 0x1bu : swap == 3 ? 0x93u : 0xe4u);
            if (number == unorm) return {alternate ? VK_FORMAT_B8G8R8A8_UNORM : VK_FORMAT_R8G8B8A8_UNORM, 4, reversed};
            if (number == snorm) return {alternate ? VK_FORMAT_B8G8R8A8_SNORM : VK_FORMAT_R8G8B8A8_SNORM, 4, reversed};
            if (number == srgb) return {alternate ? VK_FORMAT_B8G8R8A8_SRGB : VK_FORMAT_R8G8B8A8_SRGB, 4, reversed};
            if (number == uint) return {VK_FORMAT_R8G8B8A8_UINT, 4, rgbaMapping};
            if (number == sint && !alternate) return {VK_FORMAT_R8G8B8A8_SINT, 4, reversed};
            return fail();
        }
        case 11:
            if (number == floating) return {VK_FORMAT_R32G32_SFLOAT, 8, pairMapping};
            if (number == uint) return {VK_FORMAT_R32G32_UINT, 8, pairMapping};
            if (number == sint) return {VK_FORMAT_R32G32_SINT, 8, pairMapping};
            return fail();
        case 12:
            if (number == floating) return {VK_FORMAT_R16G16B16A16_SFLOAT, 8, rgbaMapping};
            if (number == unorm) return {VK_FORMAT_R16G16B16A16_UNORM, 8, rgbaMapping};
            if (number == snorm) return {VK_FORMAT_R16G16B16A16_SNORM, 8, rgbaMapping};
            if (number == uint) return {VK_FORMAT_R16G16B16A16_UINT, 8, rgbaMapping};
            if (number == sint) return {VK_FORMAT_R16G16B16A16_SINT, 8, rgbaMapping};
            return fail();
        case 14:
            if (number == floating) return {VK_FORMAT_R32G32B32A32_SFLOAT, 16, rgbaMapping};
            if (number == uint) return {VK_FORMAT_R32G32B32A32_UINT, 16, rgbaMapping};
            if (number == sint) return {VK_FORMAT_R32G32B32A32_SINT, 16, rgbaMapping};
            return fail();
        case 16:
            if ((swap != 0 && swap != 2) || number != unorm) return fail();
            return {VK_FORMAT_R5G6B5_UNORM_PACK16, 2, static_cast<std::uint8_t>(swap == 2 ? 0xe4u : 0xc6u)};
        case 17: {
            if (number != unorm) return fail();
            constexpr std::array<std::uint8_t, 4> mappings{0xc6u, 0xe4u, 0x39u, 0xb1u};
            return {VK_FORMAT_A1R5G5B5_UNORM_PACK16, 2, mappings[swap]};
        }
        case 19:
            if (swap > 3 || number != unorm) return fail();
            return {VK_FORMAT_R16_UINT, 2, rgbaMapping, ShaderRecompiler::ColorExportPacking::Unorm4_4_4_4};
        default:
            return fail();
    }
}

bool intersectViewportScissor(VkRect2D& result, const Registers& registers, std::uint32_t offset) {
    const auto tl = read(registers, offset);
    const auto br = read(registers, offset + 1);
    if ((tl & 0x8000u) != 0 || (br & 0x80008000u) != 0) return false;
    const auto x = tl & 0xffffu;
    const auto y = (tl >> 16u) & 0x7fffu;
    const auto right = br & 0xffffu;
    const auto bottom = br >> 16u;
    const auto oldRight = static_cast<std::uint32_t>(result.offset.x) + result.extent.width;
    const auto oldBottom = static_cast<std::uint32_t>(result.offset.y) + result.extent.height;
    const auto left = std::max(static_cast<std::uint32_t>(result.offset.x), x);
    const auto top = std::max(static_cast<std::uint32_t>(result.offset.y), y);
    result.offset = {static_cast<std::int32_t>(left), static_cast<std::int32_t>(top)};
    result.extent = {std::min(oldRight, right) > left ? std::min(oldRight, right) - left : 0, std::min(oldBottom, bottom) > top ? std::min(oldBottom, bottom) - top : 0};
    return true;
}

void unite(VkRect2D& bounds, const VkRect2D& rect) {
    if (rect.extent.width == 0 || rect.extent.height == 0) return;
    if (bounds.extent.width == 0 || bounds.extent.height == 0) {
        bounds = rect;
        return;
    }
    const auto left = std::min(bounds.offset.x, rect.offset.x);
    const auto top = std::min(bounds.offset.y, rect.offset.y);
    const auto right = std::max(static_cast<std::int64_t>(bounds.offset.x) + bounds.extent.width, static_cast<std::int64_t>(rect.offset.x) + rect.extent.width);
    const auto bottom = std::max(static_cast<std::int64_t>(bounds.offset.y) + bounds.extent.height, static_cast<std::int64_t>(rect.offset.y) + rect.extent.height);
    bounds = {{left, top}, {static_cast<std::uint32_t>(right - left), static_cast<std::uint32_t>(bottom - top)}};
}

void intersect(VkRect2D& result, const Registers& registers, std::uint32_t offset, bool screen) {
    const auto tl = read(registers, offset);
    const auto br = read(registers, offset + 1);
    if (!screen) Require((tl & 0x8000u) == 0 && (br & 0x80008000u) == 0, "scissor reserved bits are unsupported");
    const auto x = tl & 0xffffu;
    const auto y = (tl >> 16u) & (screen ? 0xffffu : 0x7fffu);
    const auto right = br & 0xffffu;
    const auto bottom = br >> 16u;
    const auto oldRight = static_cast<std::uint32_t>(result.offset.x) + result.extent.width;
    const auto oldBottom = static_cast<std::uint32_t>(result.offset.y) + result.extent.height;
    const auto left = std::max(static_cast<std::uint32_t>(result.offset.x), x);
    const auto top = std::max(static_cast<std::uint32_t>(result.offset.y), y);
    result.offset = {static_cast<std::int32_t>(left), static_cast<std::int32_t>(top)};
    result.extent = {std::min(oldRight, right) > left ? std::min(oldRight, right) - left : 0, std::min(oldBottom, bottom) > top ? std::min(oldBottom, bottom) - top : 0};
}

struct ExpandedPlanes {
    bool depth = false;
    bool stencil = false;
};

ExpandedPlanes outOfPlacePlanes(const Registers& cx) {
    const auto control = find(cx, 0x000);
    if (control == cx.end() || (control->second & 0x60u) == 0) return {};
    const auto value = [&](std::uint32_t offset) {
        const auto found = find(cx, offset);
        return found == cx.end() ? 0u : found->second;
    };
    const auto base = [&](std::uint32_t low, std::uint32_t high) { return (static_cast<std::uint64_t>(value(high) & 0xffu) << 40u) | (static_cast<std::uint64_t>(value(low)) << 8u); };
    const auto view = value(0x002);
    return {(value(0x010) & 3u) != 0 && (view & 0x01000000u) == 0 && base(0x012, 0x01a) != base(0x014, 0x01c), (value(0x011) & 1u) != 0 && (view & 0x02000000u) == 0 && base(0x013, 0x01b) != base(0x015, 0x01d)};
}

}

VkExtent2D SampleLocationGrid(const State& state) {
    return state.sampleLocationGrid ? VkExtent2D{2, 2} : VkExtent2D{1, 1};
}

std::optional<SampleOrder> SameSetSampleOrder(const State& state) {
    if (!state.customSampleLocations || !state.sampleLocationGrid || state.samples < 2u || state.samples > 8u) return std::nullopt;
    SampleOrder order{};
    for (std::uint32_t pixel = 0; pixel < order.size(); ++pixel) {
        std::uint32_t word = KeptSampleOrder;
        std::uint32_t taken = 0;
        for (std::uint32_t sample = 0; sample < state.samples; ++sample) {
            std::uint32_t guest = 0;
            while (guest < state.samples && (((taken >> guest) & 1u) != 0u || state.sampleLocations[pixel * 8u + guest] != state.sampleLocations[sample])) ++guest;
            if (guest == state.samples) return std::nullopt;
            taken |= 1u << guest;
            word = (word & ~(0xfu << (sample * 4u))) | (guest << (sample * 4u));
        }
        order[pixel] = word;
    }
    return order;
}

bool ReordersSamples(const SampleOrder& order) {
    return std::ranges::any_of(order, [](std::uint32_t word) { return word != 0u && word != KeptSampleOrder; });
}

std::uint32_t InvertSampleOrder(std::uint32_t order) {
    std::uint32_t inverse = 0;
    for (std::uint32_t sample = 0; sample < 8u; ++sample) inverse |= sample << (((order >> (sample * 4u)) & 0x7u) * 4u);
    return inverse;
}

std::uint32_t HostSampleBits(std::uint32_t guestBits, std::uint32_t order) {
    std::uint32_t host = 0;
    for (std::uint32_t sample = 0; sample < 8u; ++sample) host |= ((guestBits >> ((order >> (sample * 4u)) & 0x7u)) & 1u) << sample;
    return host | (guestBits & ~0xffu);
}

bool SampleMaskFollowsOrder(const State& state, const SampleOrder& order) {
    if (!ReordersSamples(order) || !PartialSampleMask(state) || !UniformSampleMask(state)) return false;
    const auto full = (1u << state.samples) - 1u;
    const auto mask = state.quadSampleMask[0] & full;
    return std::ranges::any_of(order, [&](std::uint32_t word) { return (HostSampleBits(mask, word) & full) != mask; });
}

bool SampleMaskInShader(const State& state, const SampleOrder& order, bool staticMaskStopsShading) {
    if (SampleMaskFollowsOrder(state, order)) return true;
    return !staticMaskStopsShading && state.perSampleShading && PartialSampleMask(state) && UniformSampleMask(state);
}

std::array<std::uint16_t, 4> QuadSampleMasks(const State& state, const SampleOrder& order, bool staticMaskStopsShading) {
    if (!SampleMaskInShader(state, order, staticMaskStopsShading)) return QuadSampleMasks(state);
    const auto mask = static_cast<std::uint16_t>(state.quadSampleMask[0] & ((1u << state.samples) - 1u));
    return {mask, mask, mask, mask};
}

VkLogicOp LogicOpFromRop(std::uint8_t rop) {
    if (!documentedRop(rop)) {
        char text[96];
        std::snprintf(text, sizeof(text), "AGC graphics: ROP3 code 0x%02x combines source and brush, which is not implemented", rop);
        throw std::runtime_error(text);
    }
    static constexpr std::array<VkLogicOp, 16> operations{
        VK_LOGIC_OP_CLEAR, VK_LOGIC_OP_NOR, VK_LOGIC_OP_AND_INVERTED, VK_LOGIC_OP_COPY_INVERTED,
        VK_LOGIC_OP_AND_REVERSE, VK_LOGIC_OP_INVERT, VK_LOGIC_OP_XOR, VK_LOGIC_OP_NAND,
        VK_LOGIC_OP_AND, VK_LOGIC_OP_EQUIVALENT, VK_LOGIC_OP_NO_OP, VK_LOGIC_OP_OR_INVERTED,
        VK_LOGIC_OP_COPY, VK_LOGIC_OP_OR_REVERSE, VK_LOGIC_OP_OR, VK_LOGIC_OP_SET};
    const std::uint32_t index = (rop & 3u) | ((rop >> 4u) & 4u) | ((rop >> 4u) & 8u);
    return operations[index];
}

std::array<VkSampleLocationEXT, 32> SampleLocations(const State& state) {
    Require(state.samples == 1 || state.samples == 2 || state.samples == 4 || state.samples == 8, "invalid sample count");
    std::array<VkSampleLocationEXT, 32> locations{};
    const auto grid = SampleLocationGrid(state);
    for (std::uint32_t pixel = 0; pixel < grid.width * grid.height; ++pixel) {
        for (std::uint32_t sample = 0; sample < state.samples; ++sample) {
            std::array<int, 2> position{};
            if (state.customSampleLocations) {
                const auto bits = state.sampleLocations[pixel * 8u + sample];
                position = {static_cast<int>(bits & 7u) - static_cast<int>(bits & 8u), static_cast<int>((bits >> 4u) & 7u) - static_cast<int>((bits >> 4u) & 8u)};
            } else if (state.samples != 1) {
                const auto& standard = state.samples == 2 ? StandardLocations2[sample] : state.samples == 4 ? StandardLocations4[sample] : StandardLocations8[sample];
                position = {standard[0], standard[1]};
            }
            locations[pixel * state.samples + sample] = {0.5f + position[0] / 16.0f, 0.5f + position[1] / 16.0f};
        }
    }
    return locations;
}

std::array<std::uint8_t, 32> PixelSampleLocations(const State& state, const ShaderRecompiler::ShaderPixelStageInfo& pixel) {
    using ShaderRecompiler::PixelInput;
    using ShaderRecompiler::PixelInputBit;
    std::array<std::uint8_t, 32> locations{};
    const bool sampleBarycentrics = (pixel.inputAddr & (PixelInputBit(PixelInput::PerspectiveSample) | PixelInputBit(PixelInput::LinearSample))) != 0u;
    const bool samplePosition = !state.perSampleShading && (pixel.posX || pixel.posY) && pixel.positionLocation == ShaderRecompiler::PixelPositionLocation::Sample;
    const bool mergedCentres = !pixel.targetMerges.empty() && pixel.targetMerges.front().samples > 1u && (pixel.inputAddr & (PixelInputBit(PixelInput::PerspectiveCenter) | PixelInputBit(PixelInput::LinearCenter))) != 0u;
    if (!sampleBarycentrics && !samplePosition && !mergedCentres) return locations;
    const auto samples = state.perSampleShading ? state.samples : 1u;
    for (std::uint32_t pixelIndex = 0; pixelIndex < 4u; ++pixelIndex) {
        for (std::uint32_t sample = 0; sample < samples; ++sample) {
            if (state.customSampleLocations) {
                locations[pixelIndex * 8u + sample] = state.sampleLocations[pixelIndex * 8u + sample];
            } else if (state.samples != 1) {
                const auto& standard = state.samples == 2 ? StandardLocations2[sample] : state.samples == 4 ? StandardLocations4[sample] : StandardLocations8[sample];
                locations[pixelIndex * 8u + sample] = static_cast<std::uint8_t>((standard[0] & 0xf) | ((standard[1] & 0xf) << 4u));
            }
        }
    }
    return locations;
}

void ApplyInstanceStepRate(const State& state, ShaderRecompiler::ShaderVertexStageInfo& vertex) {
    vertex.instanceStepRate = state.stages.legacyVertex ? state.stages.instanceStepRate : 1u;
}

void ApplyPointSize(const State& state, ShaderRecompiler::ShaderVertexStageInfo& vertex) {
    if (!state.vertexPoints && !(state.stages.mesh.has_value() && state.stages.mesh->outputPrimitiveSize == 1u)) return;
    vertex.paClVsOutCntl |= state.paClVsOutCntl & (1u << 16u);
    vertex.pointList = true;
    vertex.pointSize = state.pointSize;
    vertex.pointSizeMin = state.pointSizeMin;
    vertex.pointSizeMax = state.pointSizeMax;
}

ShaderStages DecodeShaderStages(const QueueState& queue, bool vertexWorkgroup) {
    const auto value = read(queue.context, 0x2d5);
    const auto validate = [&](bool condition, const char* reason) {
        if (condition) return;
        std::ostringstream prefix;
        prefix << "VGT_SHADER_STAGES_EN=0x" << std::hex << value << ": " << reason;
        Require(false, prefix.str());
    };
    validate((value & 0xfc000000u) == 0, "reserved stage bits are set");
    validate((value & 3u) != 3u && ((value >> 3u) & 3u) != 3u && ((value >> 6u) & 3u) != 3u, "reserved LS_EN, ES_EN or VS_EN encoding");
    const auto primitive = read(queue.userConfig, 0x242, RegisterBank::UserConfig);
    const bool tessellation = primitive == 9;
    validate(!vertexWorkgroup || ((value & 0x02002020u) == 0x2000u && !tessellation), "a vertex program that needs a workgroup requires PRIMGEN_EN without GS_EN, PRIMGEN_PASSTHRU_EN or tessellation");
    const bool geometry = (value & 0x20u) != 0 || vertexWorkgroup;
    validate(tessellation == ((value & 4u) != 0), "Patch topology and HS_EN disagree");
    const auto path = tessellation ? geometry ? ShaderPath::TessellationGeometry : ShaderPath::Tessellation : geometry ? ShaderPath::Geometry : ShaderPath::Vertex;
    ShaderStages result{path, value, (value & 0x00400000u) != 0 ? 32u : 64u, (read(queue.context, 0x1b6) & 0x8000u) != 0 ? 32u : 64u, {}, {}};
    result.hullWaveSize = (value & 0x00200000u) != 0 ? 32u : 64u;
    APS5_LOG_OUT_DEBUG("DecodeShaderStages value=0x%x primitive=%u path=%u vertexWave=%u", value, primitive, static_cast<unsigned>(result.path), result.vertexWaveSize);
    const auto meshConfiguration = [&](std::uint32_t inputPrimitive, bool fastLaunch) {
        const auto group = read(queue.userConfig, 0x25b, RegisterBank::UserConfig);
        const auto vertices = (group >> 9u) & 0x1ffu;
        const auto primitives = group & 0x1ffu;
        validate(!fastLaunch || (!vertexWorkgroup && vertices == 1 && primitives == 1), "fast launch other than one vertex and one primitive per subgroup is unsupported");
        const auto maxVertices = read(queue.context, 0x1ff);
        const auto outputType = read(queue.context, 0x29b);
        validate(outputType == 2 || (outputType == 1 && (!vertexWorkgroup || inputPrimitive == 2)) || (outputType == 0 && !vertexWorkgroup), "VGT_GS_OUT_PRIM_TYPE other than a triangle strip, a line strip from a geometry program or a line list, or a point list from a geometry program, is unsupported");
        const auto outputSize = outputType == 0 ? 1u : outputType == 1 ? 2u : 3u;
        const auto verticesPerPrimitive = vertexWorkgroup ? outputSize : read(queue.context, 0x2ce);
        if (!((inputPrimitive == 1 || inputPrimitive == 2 || inputPrimitive == 4 || inputPrimitive == 5 || inputPrimitive == 6 || inputPrimitive == 7 || (!vertexWorkgroup && (inputPrimitive == 3 || inputPrimitive == 17))) && verticesPerPrimitive >= outputSize)) {
            std::ostringstream assembly;
            assembly << "unsupported geometry input or output assembly (VGT_PRIMITIVE_TYPE=" << std::dec << inputPrimitive << " VGT_GS_OUT_PRIM_TYPE=0x" << std::hex << outputType << " VGT_GS_MAX_VERT_OUT=" << std::dec << verticesPerPrimitive << ")";
            validate(false, assembly.str().c_str());
        }
        const auto inputSize = inputPrimitive == 1 ? 1u : inputPrimitive == 2 || inputPrimitive == 3 ? 2u : 3u;
        validate(vertices >= inputSize && maxVertices != 0 && (!vertexWorkgroup || maxVertices >= inputSize) && maxVertices <= 256 && verticesPerPrimitive <= 256, "invalid geometry subgroup output");
        const auto inputStep = inputPrimitive == 3 || inputPrimitive == 5 || inputPrimitive == 6 ? 1u : inputSize;
        const auto outputLimit = vertexWorkgroup ? (maxVertices - inputSize) / inputStep + 1u : maxVertices / verticesPerPrimitive;
        const auto groupPrimitives = std::min({primitives, (vertices - inputSize) / inputStep + 1u, outputLimit});
        validate(groupPrimitives != 0, "geometry subgroup contains no primitives");
        const auto resources = read(queue.shader, 0x8b, RegisterBank::Shader);
        const auto esgsItemSize = read(queue.context, 0x2ab);
        validate(esgsItemSize != 0 && esgsItemSize * vertices <= 0xffffu, "invalid VGT_ESGS_RING_ITEMSIZE");
        const auto amplification = fastLaunch ? read(queue.context, 0x2d3) & 0x1ffu : verticesPerPrimitive - outputSize + 1u;
        validate(amplification != 0, "fast launch subgroup amplifies to no primitives");
        const auto maxPrimitives = outputSize <= 2u && !fastLaunch ? std::max(primitives * amplification, maxVertices) : primitives * amplification;
        const auto threads = std::max({(groupPrimitives - 1u) * inputStep + inputSize, primitives, maxVertices, maxPrimitives});
        const auto raster = find(queue.context, 0x205);
        const auto provokingVertex = raster != queue.context.end() && (raster->second & (1u << 19u)) != 0 ? outputSize - 1u : 0u;
        return ShaderRecompiler::MeshConfiguration{inputPrimitive, groupPrimitives, (groupPrimitives - 1u) * inputStep + inputSize, maxVertices, maxPrimitives, ((threads + result.vertexWaveSize - 1u) / result.vertexWaveSize) * result.vertexWaveSize, ((resources >> 19u) & 0xffu) * 128u, provokingVertex, esgsItemSize, outputSize, verticesPerPrimitive};
    };
    if (path == ShaderPath::Vertex && ShaderRecompiler::GcnGuestShaders() && (value & 0x2000u) == 0) {
        validate(value == 0, "GCN vertex routing other than a plain VS is unsupported");
        const auto stepRate = [&](std::uint32_t offset) {
            const auto rate = find(queue.context, offset);
            return rate == queue.context.end() ? 1u : rate->second;
        };
        const auto components = (read(queue.shader, 0x4a, RegisterBank::Shader) >> 24u) & 3u;
        if (components != 0) {
            result.instanceStepRate = stepRate(0x2a8);
            validate(result.instanceStepRate != 0, "GCN vertex instance step rate 0 of VGT_INSTANCE_STEP_RATE_0 is not implemented");
        }
        validate(components < 2 || stepRate(0x2a9) == 1u, "GCN vertex instance step rates other than 1 in VGT_INSTANCE_STEP_RATE_1 are not implemented");
        result.legacyVertex = true;
    } else if (path == ShaderPath::Vertex) {
        validate((value & 0x2000u) != 0, "legacy vertex routing without PRIMGEN_EN is unsupported");
        validate((value & ~0x0247a010u) == 0 || value == 0x02002008u, "unsupported vertex routing, scheduling or wave-ID state");
    } else if (path == ShaderPath::Tessellation || path == ShaderPath::TessellationGeometry) {
        const bool legacy = ShaderRecompiler::GcnGuestShaders() && (value & 0x2000u) == 0;
        if (legacy) validate(path == ShaderPath::Tessellation && (value & ~0x100u) == 0x45u, "GCN tessellation routing other than LS, HS and a domain shader on the VS stage is unsupported");
        else if (path == ShaderPath::Tessellation) validate((value & ~0x0267ed0du) == 0 && (value & 0x02002000u) == 0x02002000u && (value & 3u) == 1u && ((value >> 3u) & 3u) == 1u, "unsupported tessellation routing");
        else validate((value & ~0x0067ed3du) == 0 && (value & 0x02002000u) == 0x2000u && (value & 3u) == 1u && (((value >> 3u) & 3u) == 1u || ((value >> 3u) & 3u) == 2u), "unsupported tessellation and geometry routing");
        const auto config = read(queue.context, 0x2d6);
        const auto parameters = read(queue.context, 0x2db);
        const auto primitiveGroup = find(queue.userConfig, 0x25b, RegisterBank::UserConfig);
        ShaderRecompiler::TessellationConfiguration tess{(config >> 8u) & 0x3fu, (config >> 14u) & 0x3fu, parameters & 3u, (parameters >> 2u) & 7u, (parameters >> 5u) & 7u, config & 0xffu, primitiveGroup == queue.userConfig.end() ? 0u : primitiveGroup->second & 0x1ffu, primitiveGroup != queue.userConfig.end() && (primitiveGroup->second & 0x40000u) != 0u};
        validate(tess.inputControlPoints != 0 && tess.inputControlPoints <= 32 && tess.outputControlPoints != 0 && tess.outputControlPoints <= 32, "invalid tessellation control-point counts");
        validate(tess.patchesPerGroup != 0, "VGT_LS_HS_CONFIG.NUM_PATCHES is zero");
        if ((parameters & ~(legacy ? 0x0001bcffu : 0x000600ffu)) != 0) Require(false, zeroMessage(0x2db, parameters, "VGT_TF_PARAM donut, factor detection, memory type or reserved state"));
        if (!((tess.domain == 1 || tess.domain == 2) && (tess.partitioning == 0 || tess.partitioning == 1 || tess.partitioning == 2 || tess.partitioning == 3) && (tess.outputTopology == 2 || tess.outputTopology == 3))) validate(false, tessellationMessage(config, parameters, tess).c_str());
        result.minTessellationLevel = readFloat(queue.context, 0x287);
        result.maxTessellationLevel = readFloat(queue.context, 0x286);
        Require(result.minTessellationLevel >= 0.0f && result.minTessellationLevel <= 63.0f && result.minTessellationLevel <= result.maxTessellationLevel && result.maxTessellationLevel >= 1.0f, "tessellation level clamps need 0 <= VGT_HOS_MIN_TESS_LEVEL <= 63, VGT_HOS_MAX_TESS_LEVEL >= 1 and the minimum at most the maximum");
        if (legacy) {
            const auto hull = read(queue.shader, 0x10b, RegisterBank::Shader);
            const auto domain = read(queue.shader, 0x4b, RegisterBank::Shader);
            validate((hull & 0x100u) == 0, "SPI_SHADER_PGM_RSRC2_HS.TG_SIZE_EN on a GCN hull shader is not implemented");
            validate((domain & 0x1f00u) == 0, "stream-out from a GCN domain shader (SPI_SHADER_PGM_RSRC2_VS.SO_EN or SO_BASE*_EN) is not implemented");
            validate(((hull ^ domain) & 0x80u) == 0, "the GCN hull and domain shaders disagree on SPI_SHADER_PGM_RSRC2.OC_LDS_EN");
            const auto unitStepRate = [&](std::uint32_t offset) {
                const auto rate = find(queue.context, offset);
                return rate == queue.context.end() || rate->second == 1u;
            };
            const auto components = (read(queue.shader, 0x14a, RegisterBank::Shader) >> 24u) & 3u;
            validate(components < 2u || (unitStepRate(0x2a8) && (components < 3u || unitStepRate(0x2a9))), "GCN local shader instance step rates other than 1 are not implemented");
            tess.onChip = (hull & 0x80u) == 0;
            result.legacyTessellation = true;
        }
        result.tessellation = tess;
        if (path == ShaderPath::TessellationGeometry) result.tessellationGeometry = meshConfiguration(4u, false);
    } else {
        const bool fastLaunch = ((value >> 19u) & 3u) == 1u;
        validate((value & ~(fastLaunch ? 0x004fec30u : 0x0047ec30u)) == 0, "unsupported geometry routing, fast launch or wave-ID state");
        result.mesh = meshConfiguration(fastLaunch ? 1u : primitive, fastLaunch);
    }
    return result;
}

std::uint32_t StageWaveSize(const ShaderStages& stages, ShaderRecompiler::ShaderStage stage) {
    if (stage == ShaderRecompiler::ShaderStage::Fragment) return stages.fragmentWaveSize;
    if (stage == ShaderRecompiler::ShaderStage::Local || stage == ShaderRecompiler::ShaderStage::TessellationControl) return stages.hullWaveSize;
    return stages.vertexWaveSize;
}

std::optional<ShaderRecompiler::MeshConfiguration> StageMeshConfiguration(const ShaderStages& stages, ShaderRecompiler::ShaderStage stage) {
    if (stages.mesh) return stages.mesh;
    if (stage == ShaderRecompiler::ShaderStage::TessellationEvaluation || stage == ShaderRecompiler::ShaderStage::Mesh) return stages.tessellationGeometry;
    return std::nullopt;
}

std::uint32_t StagePushLimit(const ShaderStages& stages, std::uint32_t pushOffset, bool depthRemap) {
    const bool preRasterization = pushOffset < PipelinePushSlotBytes;
    auto limit = PipelinePushSlotBytes;
    if (stages.mesh || (stages.tessellationGeometry && preRasterization)) limit = ShaderRecompiler::MeshDrawPushOffsetBytes;
    else if (stages.tessellation && preRasterization) limit = ShaderRecompiler::TessellationLevelPushOffsetBytes;
    return depthRemap ? std::min(limit, ShaderRecompiler::DepthRemapPushOffsetBytes) : limit;
}

bool DepthResummarizeDrawsNothing(const QueueState& queue) {
    const auto& cx = queue.context;
    const auto control = find(cx, 0x000);
    const auto depthControl = find(cx, 0x200);
    const auto zInfo = find(cx, 0x010);
    const auto stencilInfo = find(cx, 0x011);
    const auto targetMask = find(cx, 0x8e);
    const auto shaderMask = find(cx, 0x8f);
    if (control == cx.end() || control->second != 0x10u || depthControl == cx.end() || zInfo == cx.end() || stencilInfo == cx.end() || targetMask == cx.end() || shaderMask == cx.end()) return false;
    const auto depth = depthControl->second;
    const auto format = zInfo->second & 3u;
    return (depth & 2u) != 0 && (depth & 0xc000000cu) == 0 && depthPassThrough(depth) && (format == 1u || format == 3u) && (stencilInfo->second & 1u) == 0 && ColorWriteMask(cx) == 0 && PixelProgramSkipped(queue);
}

std::string DepthMaintenanceRejection(const QueueState& queue) {
    if (DepthResummarizeDrawsNothing(queue)) return {};
    const auto control = find(queue.context, 0x000);
    if (control == queue.context.end()) return {};
    if (const auto planes = outOfPlacePlanes(queue.context); planes.depth || planes.stencil) {
        char text[192];
        std::snprintf(text, sizeof(text), "AGC graphics: an out-of-place DB expand (DB_RENDER_CONTROL 0x%08x) is run by the draw precheck, in order, and is not drawn", control->second);
        return text;
    }
    constexpr std::uint32_t maintenance = 0x0000101cu;
    if ((control->second & maintenance) == 0) return {};
    const auto depthControl = find(queue.context, 0x200);
    const auto colorControl = find(queue.context, 0x202);
    const bool colorDisabled = colorControl != queue.context.end() && ((colorControl->second >> 4u) & 7u) == 0u;
    const bool colorMasks = find(queue.context, 0x8e) != queue.context.end() && find(queue.context, 0x8f) != queue.context.end();
    if ((control->second & (maintenance & ~0x10u)) == 0 && depthControl != queue.context.end() && (depthControl->second & 3u) == 0 && (colorDisabled || (colorMasks && ColorWriteMask(queue.context) == 0))) return {};
    return zeroMessage(0x000, control->second, "DB_RENDER_CONTROL depth copy, resummarize or decompress");
}

std::optional<DepthRenderControl> DecodeDepthRenderControl(const QueueState& queue) {
    const auto& cx = queue.context;
    const auto control = find(cx, 0x000);
    const auto zInfo = find(cx, 0x010);
    if (control == cx.end() || (control->second & 0x63u) == 0u || zInfo == cx.end() || (zInfo->second & 3u) == 0u) return std::nullopt;
    const auto high = find(cx, 0x01a);
    const auto address = (high == cx.end() ? 0ull : static_cast<std::uint64_t>(high->second & 0xffu) << 40u) | (static_cast<std::uint64_t>(read(cx, 0x012)) << 8u);
    return DepthRenderControl{address & ~std::uint64_t{65535u}, 1u << ((zInfo->second >> 2u) & 3u), control->second};
}

namespace {

template <typename TReadConstant>
ReversedBlend translateReversedBlendWith(std::uint32_t blendControl, std::uint8_t componentMapping, VkFormat format, bool forceDestinationAlphaOne, TReadConstant&& readConstant) {
    const auto refuse = [&](const char* reason) {
        char text[320];
        std::snprintf(text, sizeof(text), "AGC graphics: blending into a color target with a reversed component order %s (CB_BLEND_CONTROL 0x%08x, component mapping 0x%02x, VkFormat %d)", reason, blendControl, componentMapping, static_cast<int>(format));
        throw std::runtime_error(text);
    };
    Require(componentMapping == 0x1bu || componentMapping == 0x93u, "a reversed-order blend needs the component mapping 0x1b or 0x93");
    if (format == VK_FORMAT_R32G32B32A32_SFLOAT) refuse("is not implemented for 32-bit float targets");
    if (format == VK_FORMAT_R8G8B8A8_SRGB) refuse("is not implemented for sRGB targets");
    if (format == VK_FORMAT_R8G8B8A8_SNORM || format == VK_FORMAT_R16G16B16A16_SNORM) refuse("is not implemented for signed normalized targets");
    if (format != VK_FORMAT_R8G8B8A8_UNORM && format != VK_FORMAT_R16G16B16A16_UNORM && format != VK_FORMAT_R16G16B16A16_SFLOAT) refuse("is not implemented for integer targets");
    const auto alphaControl = (blendControl & 0x20000000u) != 0 ? blendControl >> 16u : blendControl;
    std::array<VkBlendFactor, 2> color{blendFactor(blendControl & 0x1fu), blendFactor((blendControl >> 8u) & 0x1fu)};
    std::array<VkBlendFactor, 2> alpha{blendFactor(alphaControl & 0x1fu), blendFactor((alphaControl >> 8u) & 0x1fu)};
    const auto operation = blendOp((blendControl >> 5u) & 7u);
    const auto alphaOperation = blendOp((alphaControl >> 5u) & 7u);
    const auto any = [&](auto predicate) { return predicate(color[0]) || predicate(color[1]) || predicate(alpha[0]) || predicate(alpha[1]); };
    const auto constant = [](VkBlendFactor factor) { return factor == VK_BLEND_FACTOR_CONSTANT_COLOR || factor == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR || factor == VK_BLEND_FACTOR_CONSTANT_ALPHA || factor == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA; };
    if (any(secondSource)) refuse("with a second-source factor is not implemented");
    if (operation != alphaOperation) refuse("with different color and alpha operations is not implemented");
    if (forceDestinationAlphaOne) {
        for (auto& factor : color) factor = colorFactorWithOpaqueDestination(factor);
        for (auto& factor : alpha) factor = alphaFactorWithOpaqueDestination(factor);
    }
    VkPipelineColorBlendAttachmentState blend{};
    blend.blendEnable = VK_TRUE;
    blend.colorBlendOp = operation;
    blend.alphaBlendOp = operation;
    if (operation == VK_BLEND_OP_MIN || operation == VK_BLEND_OP_MAX) {
        if (any([](VkBlendFactor factor) { return factor != VK_BLEND_FACTOR_ONE; })) refuse("with a MIN or MAX operation whose factors are not ONE is not implemented");
        blend.srcColorBlendFactor = blend.dstColorBlendFactor = blend.srcAlphaBlendFactor = blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        return {blend, 0u};
    }
    for (const auto factor : color) {
        if (factor == VK_BLEND_FACTOR_DST_ALPHA || factor == VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA || factor == VK_BLEND_FACTOR_SRC_ALPHA_SATURATE) refuse("with a factor of the destination alpha in the color equation, which the target keeps in its first channel, is not implemented");
    }
    const auto guestConstant = [&](std::uint32_t component) {
        const float value = readConstant(component);
        return format == VK_FORMAT_R16G16B16A16_SFLOAT ? value : std::clamp(value, 0.0f, 1.0f);
    };
    const auto fixedValue = [&](VkBlendFactor factor, std::uint32_t component) -> std::optional<float> {
        switch (factor) {
            case VK_BLEND_FACTOR_ZERO: return 0.0f;
            case VK_BLEND_FACTOR_ONE: return 1.0f;
            case VK_BLEND_FACTOR_CONSTANT_COLOR: return guestConstant(component);
            case VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR: return 1.0f - guestConstant(component);
            case VK_BLEND_FACTOR_CONSTANT_ALPHA: return guestConstant(3u);
            case VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA: return 1.0f - guestConstant(3u);
            default: return std::nullopt;
        }
    };
    std::array<std::optional<std::array<float, 4>>, 2> fixedValues;
    auto routedColor = color;
    auto routedAlpha = alpha;
    for (std::size_t position = 0; position < 2; ++position) {
        if (!constant(color[position]) && !constant(alpha[position])) continue;
        std::array<float, 4> values{};
        for (std::uint32_t component = 0; component < 4; ++component) {
            const auto value = fixedValue(component == 0u ? alpha[position] : color[position], (componentMapping >> (2u * component)) & 3u);
            if (!value) refuse("with a constant blend factor beside a factor of the export or the destination in the same operand is not implemented");
            values[component] = *value;
        }
        fixedValues[position] = values;
        routedColor[position] = VK_BLEND_FACTOR_ZERO;
        routedAlpha[position] = VK_BLEND_FACTOR_ZERO;
    }
    const auto routing = routeReversedBlend(routedColor, routedAlpha);
    if (!routing) refuse("with factors the host blend cannot form from copies of the export is not implemented");
    auto factors = routing->factors;
    ReversedBlend result{blend, routing->code};
    const auto fixedFactor = [&](const std::array<float, 4>& values, std::uint32_t first, std::uint32_t last, VkBlendFactor same, VkBlendFactor complement) {
        const auto all = [&](auto predicate) {
            bool matches = true;
            for (std::uint32_t component = first; component <= last; ++component) matches = matches && predicate(component);
            return matches;
        };
        if (all([&](std::uint32_t component) { return values[component] == 0.0f; })) return VK_BLEND_FACTOR_ZERO;
        if (all([&](std::uint32_t component) { return values[component] == 1.0f; })) return VK_BLEND_FACTOR_ONE;
        const std::uint32_t mask = ((2u << last) - 1u) & ~((1u << first) - 1u);
        if ((result.constantMask & mask) == 0u) {
            for (std::uint32_t component = first; component <= last; ++component) result.constants[component] = values[component];
            result.constantMask |= mask;
            return same;
        }
        if (all([&](std::uint32_t component) { return values[component] == result.constants[component]; })) return same;
        if (all([&](std::uint32_t component) { return values[component] == 1.0f - result.constants[component]; })) return complement;
        refuse("with two constant blend factors that one set of host blend constants cannot form is not implemented");
        return VK_BLEND_FACTOR_ZERO;
    };
    for (std::size_t position = 0; position < 2; ++position) {
        if (!fixedValues[position]) continue;
        if (routing->code != 0u) refuse("with a constant blend factor and factors the host blend forms through a changed export is not implemented");
        factors[position] = fixedFactor(*fixedValues[position], 0u, 2u, VK_BLEND_FACTOR_CONSTANT_COLOR, VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR);
        factors[2u + position] = fixedFactor(*fixedValues[position], 3u, 3u, VK_BLEND_FACTOR_CONSTANT_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA);
    }
    result.blend.srcColorBlendFactor = factors[0];
    result.blend.dstColorBlendFactor = factors[1];
    result.blend.srcAlphaBlendFactor = factors[2];
    result.blend.dstAlphaBlendFactor = factors[3];
    return result;
}

}

ReversedBlend TranslateReversedBlend(std::uint32_t blendControl, std::uint8_t componentMapping, VkFormat format, bool forceDestinationAlphaOne, const std::array<float, 4>& constants) {
    return translateReversedBlendWith(blendControl, componentMapping, format, forceDestinationAlphaOne, [&](std::uint32_t component) { return constants[component]; });
}

void ApplyReadOnlyDepthBoundsComparison(State& state, const ShaderRecompiler::ShaderPixelStageInfo& pixel, bool enabled) {
    if (!enabled || !state.depthBoundsTest || !state.depth || state.depth->format != VK_FORMAT_D32_SFLOAT_S8_UINT) return;
    if (state.depthTest || state.depthWrite || state.stencilTest || state.depthBias || state.depthBiasPerFace || state.depthRemap.mode != 0) return;
    if (state.samples != 1 || state.depth->samples != 1 || state.customSampleLocations || state.sampleLocationGrid) return;
    if (pixel.posZ || pixel.depthExportEnable) return;
    if (!std::isfinite(state.minDepthBounds) || !std::isfinite(state.maxDepthBounds) || state.minDepthBounds < 0.0f || state.maxDepthBounds > 1.0f || state.minDepthBounds > state.maxDepthBounds) return;
    if (!std::isfinite(state.viewport.minDepth) || !std::isfinite(state.viewport.maxDepth) || state.viewport.minDepth < 0.0f || state.viewport.minDepth > 1.0f || state.viewport.maxDepth < 0.0f || state.viewport.maxDepth > 1.0f) return;
    if (state.depthClamp != RasterDepthClamp::Disabled && (!std::isfinite(state.depthClampMin) || !std::isfinite(state.depthClampMax) || state.depthClampMin > 1.0f || state.depthClampMax < 1.0f)) return;
    state.depthTest = true;
    state.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;
    state.viewport.minDepth = 1.0f;
    state.viewport.maxDepth = 1.0f;
    for (auto& extra : state.extraViewports) {
        extra.minDepth = 1.0f;
        extra.maxDepth = 1.0f;
    }
}

void ApplyDepthBoundsEmulation(const Context& context, State& state, const ShaderRecompiler::ShaderPixelStageInfo& pixel) {
    if (!state.depthBoundsTest || !state.depth || context.depthBounds) return;
    ValidateDepthBounds(context, state);
    Require(!context.depthRangeUnrestricted, "the depth bounds test without the depthBounds feature is emulated only where stored depth stays in [0, 1]");
    Require(state.depth->format == VK_FORMAT_D32_SFLOAT || state.depth->format == VK_FORMAT_D32_SFLOAT_S8_UINT, "the depth bounds test on a normalized depth target needs the depthBounds feature");
    Require(!state.depthTest && !state.depthWrite, "the depth bounds test with depth testing needs the depthBounds feature");
    Require(!pixel.posZ && !pixel.depthExportEnable, "the depth bounds test from a pixel program that reads or exports depth needs the depthBounds feature");
    const auto keepsOnFail = [](const VkStencilOpState& face) { return (face.writeMask & 0xffu) == 0 || (face.failOp == VK_STENCIL_OP_KEEP && face.depthFailOp == VK_STENCIL_OP_KEEP); };
    Require(!state.stencilTest || (keepsOnFail(state.stencilFront) && keepsOnFail(state.stencilBack)), "the depth bounds test with a stencil test that writes on a failed test needs the depthBounds feature");
    const bool upper = state.minDepthBounds <= 0.0f;
    Require(upper || state.maxDepthBounds >= 1.0f, "the depth bounds test with both bounds inside (0, 1) needs the depthBounds feature");
    const float bound = upper ? state.maxDepthBounds : state.minDepthBounds;
    state.depthBoundsTest = false;
    state.depthTest = true;
    state.depthCompare = upper ? VK_COMPARE_OP_GREATER_OR_EQUAL : VK_COMPARE_OP_LESS_OR_EQUAL;
    state.depthBias = false;
    state.depthBiasPerFace = false;
    state.viewport.minDepth = bound;
    state.viewport.maxDepth = bound;
    for (auto& extra : state.extraViewports) {
        extra.minDepth = bound;
        extra.maxDepth = bound;
    }
}

void ApplyNativeRasterDepthClamp(const Context& context, const Registers& registers, State& state, const ShaderRecompiler::ShaderPixelStageInfo& pixel) {
    if (state.depthClamp == RasterDepthClamp::WithoutClip) return;
    state.depthClamp = RasterDepthClamp::Disabled;
    if (!state.depthBias || pixel.depthExportEnable || !context.depthClamp || !context.depthClipEnable) return;
    const auto overrideControl = find(registers, 0x003);
    if (overrideControl == registers.end() || (overrideControl->second & (1u << 16u)) != 0) return;
    for (std::uint32_t index = 0; index < ViewportCount(state); ++index) {
        const auto& scissor = state.viewportScissors.empty() ? state.scissor : state.viewportScissors[index];
        if (scissor.extent.width == 0 || scissor.extent.height == 0) continue;
        const auto& viewport = index == 0 ? state.viewport : state.extraViewports[index - 1];
        const auto zmin = find(registers, 0x0b4 + index * 2);
        const auto zmax = find(registers, 0x0b5 + index * 2);
        if (zmin == registers.end() || zmax == registers.end()) return;
        const auto [low, high] = std::minmax(viewport.minDepth, viewport.maxDepth);
        if (std::bit_cast<float>(zmin->second) != low || std::bit_cast<float>(zmax->second) != high) return;
    }
    state.depthClamp = RasterDepthClamp::WithClip;
}

void ApplyDepthRemap(const Context& context, State& state) {
    if (context.depthRangeUnrestricted || DepthWithinUnitRange(state)) return;
    Require(state.extraViewports.empty(), "viewport depth outside [0, 1] is remapped for a single viewport only");
    const bool vertex = state.stages.path == ShaderPath::Vertex && !state.stages.tessellation;
    const bool tessellation = state.stages.path == ShaderPath::Tessellation && state.stages.tessellation.has_value();
    Require((vertex || tessellation) && !state.stages.mesh, "viewport depth outside [0, 1] is remapped on the vertex and tessellation paths only");
    Require(context.depthClamp, "viewport depth outside [0, 1] needs depth clamping to stand in for the console's clamp");
    const float clampMin = std::clamp(state.depthClampMin, 0.0f, 1.0f);
    const float clampMax = std::clamp(state.depthClampMax, 0.0f, 1.0f);
    const bool floatDepth = state.depth.has_value() && (state.depth->format == VK_FORMAT_D32_SFLOAT || state.depth->format == VK_FORMAT_D32_SFLOAT_S8_UINT);
    if ((clampMin != state.depthClampMin || clampMax != state.depthClampMax) && floatDepth && (state.depthWrite || state.depthTest)) {
        static bool reported = false;
        if (!reported) {
            reported = true;
            std::fprintf(stderr, "[gpu] viewport depth clamp bounds [%g, %g] on a float depth target are clipped to [0, 1]: the device has no VK_EXT_depth_range_unrestricted\n", state.depthClampMin, state.depthClampMax);
        }
    }
    const float range = clampMax - clampMin;
    const float scale = range > 0.0f ? state.depthScale / range : state.depthScale;
    const float offset = range > 0.0f ? (state.depthOffset - clampMin) / range : state.depthOffset;
    state.depthRemap = {state.negativeOneToOne ? 2u : 1u, scale, offset};
    state.viewport.minDepth = clampMin;
    state.viewport.maxDepth = clampMax;
    state.negativeOneToOne = false;
    state.depthClamp = RasterDepthClamp::WithoutClip;
}

std::optional<std::uint64_t> BorderColorTableBase(const Registers& registers, std::uint32_t low) {
    const auto address = registers.find(low);
    if (address == registers.end()) return std::nullopt;
    const auto high = registers.find(low + 1u);
    const auto upper = high == registers.end() ? 0u : high->second & 0xffu;
    return (static_cast<std::uint64_t>(address->second) << 8u) | (static_cast<std::uint64_t>(upper) << 40u);
}

static bool SignedNormalizedFormat(VkFormat format) {
    return format == VK_FORMAT_R8_SNORM || format == VK_FORMAT_R16_SNORM || format == VK_FORMAT_R8G8_SNORM || format == VK_FORMAT_R16G16_SNORM || format == VK_FORMAT_R8G8B8A8_SNORM || format == VK_FORMAT_B8G8R8A8_SNORM || format == VK_FORMAT_R16G16B16A16_SNORM;
}

static std::uint32_t NormalizedChannelMask(VkFormat format) {
    switch (format) {
        case VK_FORMAT_R8_SNORM:
        case VK_FORMAT_R16_SNORM: return 0x1u;
        case VK_FORMAT_R8G8_SNORM:
        case VK_FORMAT_R16G16_SNORM: return 0x3u;
        default: return 0xfu;
    }
}

namespace {

struct FragmentStorage {
    std::uint32_t samples;
    std::uint32_t stored;
};

FragmentStorage storedFragmentsOf(const Registers& cx, std::uint32_t slot) {
    const auto attrib = read(cx, 0x31d + slot * 0xfu);
    const auto samples = 1u << ((attrib >> 12u) & 7u);
    const auto fragments = 1u << ((attrib >> 15u) & 3u);
    const bool plain = (read(cx, 0x31c + slot * 0xfu) & 0x10006000u) == 0;
    return {samples, plain && fragments > 1u && fragments < samples ? fragments : 0u};
}

InlineList<std::uint32_t, 8> ColorExportSlots(std::uint32_t shaderMask) {
    InlineList<std::uint32_t, 8> slots;
    for (std::uint32_t slot = 0; slot < 8; ++slot) {
        if (((shaderMask >> (4u * slot)) & 0xfu) != 0) slots.EmplaceBack(slot);
    }
    return slots;
}

std::uint32_t ColorExportCount(const Registers& context, std::uint32_t written, std::span<const std::uint32_t> slots) {
    const auto formatEntry = find(context, 0x1c5);
    const auto format = formatEntry == context.end() ? 0u : formatEntry->second;
    std::uint32_t count = 0;
    for (std::uint32_t index = 0; index < slots.size(); ++index) {
        if (((written >> (4u * slots[index])) & 0xfu) == 0) continue;
        if (((format >> (4u * index)) & 0xfu) == 0) continue;
        count = index + 1;
    }
    if (((read(context, 0x202) >> 4u) & 7u) == 0u) count = 0;
    return count;
}

std::uint32_t storedFragmentSamples(const Registers& cx, std::uint32_t samples) {
    if (samples <= 2 || ShaderRecompiler::GcnGuestShaders()) return 0;
    const auto written = ColorWriteMask(cx);
    const auto slots = ColorExportSlots(read(cx, 0x8f));
    const auto exports = slots.Span();
    const auto count = ColorExportCount(cx, written, exports);
    std::uint32_t stored = 0;
    for (std::uint32_t index = 0; index < count; ++index) {
        const auto slot = exports[index];
        if (((written >> (4u * slot)) & 0xfu) == 0 || ((read(cx, 0x1c5) >> (4u * index)) & 0xfu) == 0) continue;
        const auto fragments = storedFragmentsOf(cx, slot);
        if (fragments.samples != samples || fragments.stored == 0 || (stored != 0 && stored != fragments.stored)) return 0;
        stored = fragments.stored;
    }
    return stored;
}

}

State DecodeState(const QueueState& queue, bool vertexWorkgroup) {
    if (auto reason = DepthMaintenanceRejection(queue); !reason.empty()) throw std::runtime_error(reason);
    const auto& cx = queue.context;
    State result{};
    result.conservativeRasterization = decodeConservativeRasterization(queue);
    result.stages = DecodeShaderStages(queue, vertexWorkgroup);
    const auto primitive = read(queue.userConfig, 0x242, RegisterBank::UserConfig);
    APS5_LOG_OUT_DEBUG("DecodeState primitive=%u path=%u vertexWave=%u", primitive, static_cast<unsigned>(result.stages.path), result.stages.vertexWaveSize);
    switch (primitive) {
        case 1:
            Require(result.stages.mesh.has_value() || result.stages.path == ShaderPath::Vertex, "point lists are only drawn through the vertex and geometry paths");
            result.topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
            result.vertexPoints = result.stages.path == ShaderPath::Vertex;
            break;
        case 2: result.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST; break;
        case 3: result.topology = VK_PRIMITIVE_TOPOLOGY_LINE_STRIP; break;
        case 7:
        case 17:
            if (result.stages.mesh.has_value()) {
                result.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
                break;
            }
            Require(result.stages.path == ShaderPath::Vertex, "rect-list requires vertex routing");
            result.rectList = true;
            result.topology = VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;
            break;
        case 9: result.topology = VK_PRIMITIVE_TOPOLOGY_PATCH_LIST; break;
        case 4: result.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST; break;
        case 5:
        case 21:
            result.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN;
            break;
        case 6: result.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP; break;
        case 19:
            Require(result.stages.path == ShaderPath::Vertex, "quad-list requires vertex routing");
            result.quadList = true;
            result.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            break;
        default: throw std::runtime_error("AGC graphics: unsupported primitive type " + std::to_string(primitive));
    }
    APS5_LOG_OUT_DEBUG("Topology=%u", static_cast<unsigned>(result.topology));
    result.primitiveRestart = (read(queue.userConfig, 0x24b, RegisterBank::UserConfig) & 1u) != 0 && !result.rectList && !result.quadList && primitive != 7 && primitive != 17 && result.topology != VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;
    zero(cx, 0x207, ~(LayerExports | ClipCullExports | ((result.vertexPoints || (result.stages.mesh.has_value() && result.stages.mesh->outputPrimitiveSize == 1u)) ? 1u << 16u : inactiveVertexPointSize(queue))), "layer, viewport or auxiliary vertex exports");
    Require(std::popcount(read(cx, 0x207) & 0xffffu) <= 8, "more than eight clip and cull distances are unsupported");
    result.paClVsOutCntl = read(cx, 0x207);
    if (result.vertexPoints || (result.stages.mesh.has_value() && result.stages.mesh->outputPrimitiveSize == 1u)) decodePointSize(queue, result);
    result.samples = decodeSamples(cx);
    Require(coveredCentroidSupported(queue), "COVERED_CENTROID_IS_CENTER with active or unspecified centroid inputs is not implemented");
    decodeSampleLocations(cx, result);
    {
        const auto depthControl = read(cx, 0x200);
        const auto renderControl = find(cx, 0x000);
        const bool clear = renderControl != cx.end() && (renderControl->second & 3u) != 0;
        const auto tests = planeTests(cx, depthControl);
        if ((clear || tests != 0) && depthSurfaceBound(cx)) {
            decodeDepth(cx, depthControl, (read(cx, 0x203) & 2u) != 0 && !PixelProgramSkipped(queue), (read(cx, 0x203) & 4u) != 0 && !PixelProgramSkipped(queue), result);
        } else if (depthPassThrough(depthControl) || ((depthControl & 0xbu) != 0 && (tests == 0 || depthPlanesAbsent(cx)))) {
            static bool reported = false;
            if (!reported) {
                reported = true;
                std::fprintf(stderr, "[gpu] always-pass depth/stencil state is rendered without a depth target (DB_DEPTH_CONTROL=0x%08x)\n", depthControl);
            }
        } else if (IgnoreDepthTest()) {
            static bool reported = false;
            if (!reported) {
                reported = true;
                std::fprintf(stderr, "[gpu] depth/stencil tests are ignored (APS5_IGNORE_DEPTH_TEST; DB_DEPTH_CONTROL=0x%08x)\n", depthControl);
            }
        } else {
            if ((effectiveDepthControl(depthControl) & DepthControlMask) != 0) zero(cx, 0x200, DepthControlMask, "depth, stencil or conditional color writes");
        }
        Require((depthControl & 8u) == 0 || result.depth.has_value() || depthPlanesAbsent(cx), "depth bounds without a depth surface");
        Require((depthControl & 0xc0000000u) == 0, "depth-conditional color writes are unsupported");
    }
    zero(cx, 0x203, shaderControlMask(read(cx, 0x1c4)), "depth export, shader coverage or ordered fragment execution");
    const auto alpha = read(cx, 0x2dc);
    const bool alphaDisabled = ditheredAlphaToCoverageWord(alpha) && alphaToCoverageDisabled(cx);
    result.alphaToCoverage = alpha == AlphaToCoverageUndithered || (!alphaDisabled && ditheredAlphaToCoverageWord(alpha));
    result.ditheredAlphaToCoverage = result.alphaToCoverage && ditheredAlphaToCoverageWord(alpha);
    if (!result.alphaToCoverage) zero(cx, 0x2dc, alphaDisabled ? AlphaToCoverageMask & ~1u : AlphaToCoverageMask, "dithered or rounded alpha-to-coverage");
    const bool singleSampleDither = result.ditheredAlphaToCoverage && singleSampleDitheredAlphaSupported(cx);
    if (singleSampleDither) {
        result.ditheredAlphaSamples = 1;
        result.singleSampleDither = alpha == AlphaToCoverageTwoSampleDithered ? ShaderRecompiler::SingleSampleDither::E701 : ShaderRecompiler::SingleSampleDither::Rounded18701;
    }
    if (result.ditheredAlphaToCoverage && !singleSampleDither && alpha == AlphaToCoverageDithered) {
        Require(ditheredAlphaSamplesSupported(cx), "dithered alpha-to-coverage requires eight matched raster/DB_EQAA samples and one pixel iteration");
        Require(!result.customSampleLocations, "dithered alpha-to-coverage with custom sample locations is unsupported");
    }
    if (result.ditheredAlphaToCoverage && !singleSampleDither && alpha == AlphaToCoverageTwoSampleDithered) {
        Require(twoSampleDitheredAlphaSamplesSupported(cx), "DB_ALPHA_TO_MASK 0xe701 requires two matched raster/DB_EQAA samples and one pixel iteration");
        Require(twoSampleDitheredAlphaLocationsSupported(cx), "DB_ALPHA_TO_MASK 0xe701 is supported only with the two-sample locations (4,4),(-4,-4) or (-4,4),(4,-4) in every pixel");
        result.ditheredAlphaSamples = 2;
    }
    const bool depthKeepsSampleZero = result.depth && result.depth->samples == 1 && result.samples > 1;
    zero(cx, 0x292, ScanModeMask & ~1u, "scan conversion mode");
    if (depthKeepsSampleZero && (read(cx, 0x292) & 1u) == 0) {
        const auto rasterized = RasterPrimitiveOf(result);
        const bool filled = rasterized == ShaderRecompiler::RasterPrimitive::Triangle || rasterized == ShaderRecompiler::RasterPrimitive::Rectangle;
        const auto coverageInput = read(cx, 0x1b3) & read(cx, 0x1b4) & ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::SampleCoverage);
        Require(filled && !result.alphaToCoverage && (PixelProgramSkipped(queue) || coverageInput == 0) && (read(cx, 0x203) & 0x100u) == 0 && (read(cx, 0x201) & 0x0f080000u) == 0, "a one-sample depth target under a multisampled rasterizer without MSAA_ENABLE is unsupported for points or lines and with alpha-to-coverage, a coverage input, a sample-mask export, or DB_EQAA source Z interpolation or overrasterization");
        result.samples = 1;
        result.customSampleLocations = false;
        result.sampleLocations.fill(0);
        result.sampleLocationGrid = false;
    }
    if (result.samples > 1 && (read(cx, 0x292) & 1u) == 0) {
        Require(RasterPrimitiveOf(result) != ShaderRecompiler::RasterPrimitive::Point && !result.alphaToCoverage, "multisampled targets rasterized without MSAA_ENABLE are unsupported for points or alpha-to-coverage");
        if (const auto eqaa = find(cx, 0x201); result.depth && eqaa != cx.end() && (eqaa->second & 0x0f0c0000u) != 0) throw std::runtime_error(zeroMessage(0x201, eqaa->second, "a multisampled depth target rasterized without MSAA_ENABLE with Z interpolation or overrasterization (DB_EQAA)"));
        if (const auto control = find(cx, 0x203); result.depth && control != cx.end() && (control->second & 0x100u) != 0) throw std::runtime_error(zeroMessage(0x203, control->second, "a multisampled depth target rasterized without MSAA_ENABLE with a sample-mask export"));
        result.customSampleLocations = true;
        result.sampleLocations.fill(0);
        result.sampleLocationGrid = false;
    }
    if (result.samples == 1 && (read(cx, 0x292) & 1u) != 0) {
        for (std::uint32_t pixel = 0; pixel < 4; ++pixel) static_cast<void>(read(cx, 0x2feu + pixel * 4u));
        if (auto reason = singleSampleMsaaRejection(queue); !reason.empty()) throw std::runtime_error(reason);
    }
    zero(cx, 0x293, ScanControlMask, "primitive discard or out-of-order rasterization");
    result.perSampleShading = result.samples > 1 && (read(cx, 0x293) & PixelShaderIteratesSamples) != 0;
    requireSampleCoverage(queue, result);
    if (depthKeepsSampleZero && result.samples > 1) {
        Require(rasterizesSampleZeroOnly(cx, result), "the depth target's sample count differs from the rasterizer's");
        rasterizeLeadingSamples(result, 1);
    }
    const auto scannedSamples = result.samples;
    const auto storedFragments = storedFragmentSamples(cx, scannedSamples);
    if (storedFragments != 0 && (read(cx, 0x292) & 1u) != 0 && (!result.depth || result.depth->samples == storedFragments)) {
        requireLeadingSamples(queue, result);
        rasterizeLeadingSamples(result, storedFragments);
    }
    if (result.depth && result.depth->samples > 1 && result.depth->samples < result.samples && (read(cx, 0x292) & 1u) != 0) {
        if (ColorExportCount(cx, ColorWriteMask(cx), ColorExportSlots(read(cx, 0x8f)).Span()) != 0) {
            requireAnchoredDepthSamples(queue, result);
            result.depthAnchorSamples = result.depth->samples;
            result.depthAnchorMap = anchorMapOf(result, result.depth->samples);
        } else {
            requireLeadingSamples(queue, result);
            rasterizeLeadingSamples(result, result.depth->samples);
        }
    }
    if (result.depth && result.depth->samples > 1 && result.samples == 1) {
        Require(!result.alphaToCoverage, "a single-sample scan into a multisampled depth target with alpha-to-coverage is unsupported");
        if (auto reason = singleSampleScanRejection(queue, "depth"); !reason.empty()) throw std::runtime_error(reason);
        result.samples = result.depth->samples;
        requireSampleCoverage(queue, result);
        result.customSampleLocations = true;
        result.sampleLocations.fill(0);
    }
    Require(!result.depth || depthKeepsSampleZero || result.depth->samples == result.samples || result.depthAnchorSamples != 0, "the depth target's sample count differs from the rasterizer's");
    zero(cx, 0x80, ~0u, "window offset");
    zero(cx, 0x8d, ScreenOffsetMask, "reserved PA_SU_HARDWARE_SCREEN_OFFSET bits");
    Require(read(cx, 0x83) == 0xffffu, "clip rectangles are unsupported");
    Require((read(cx, 0x8c) & 0xfu) == 0xau, "nonstandard triangle edge rules are unsupported");
    Require(vertexControlSupported(read(cx, 0x2f9)), "nonstandard pixel center or vertex quantization is unsupported");
    if (auto reason = sampleMaskRejection(queue, read(cx, 0x2f8), read(cx, 0x30e), read(cx, 0x30f)); !reason.empty()) throw std::runtime_error(reason);
    const auto viewportControl = read(cx, 0x206);
    if (viewportControl != 0x43fu && viewportControl != 0u) throw std::runtime_error(vteMessage(viewportControl));
    zero(cx, 0x204, clipControlMask(cx), "a PA_CL_CLIP_CNTL flag");
    result.depthClamp = (read(cx, 0x204) & 0x0c000000u) != 0 ? RasterDepthClamp::WithoutClip : RasterDepthClamp::Disabled;
    result.negativeOneToOne = (read(cx, 0x204) & 0x80000u) == 0;
    const auto raster = read(cx, 0x205);
    // Bits 5-10 give the front/back polygon type (2 = filled triangles), which POLY_MODE (bit 3) turns on
    // explicitly; KEEP_TOGETHER_ENABLE (bit 24) only affects primitive distribution across the chip.
    const bool pointsOrLines = result.topology == VK_PRIMITIVE_TOPOLOGY_POINT_LIST || result.topology == VK_PRIMITIVE_TOPOLOGY_LINE_LIST || result.topology == VK_PRIMITIVE_TOPOLOGY_LINE_STRIP || (result.stages.mesh.has_value() && result.stages.mesh->outputPrimitiveSize <= 2u);
    const auto lineOffset = (raster & 0x1800u) != 0 && !pointsOrLines ? 0x2000u : 0u;
    const auto rasterMode = raster & ~0x7u & ~0x7f8u & ~(1u << 24u) & ~0x1800u & ~lineOffset & ~(1u << 19u) & ~(1u << 16u);
    if (rasterMode != 0) throw std::runtime_error("AGC graphics: " + zeroMessage(0x205, raster, "depth bias or nonstandard rasterization"));
    result.cullMode = ((raster & 1u) != 0 ? VK_CULL_MODE_FRONT_BIT : 0u) | ((raster & 2u) != 0 ? VK_CULL_MODE_BACK_BIT : 0u);
    if (result.rectList) result.cullMode = VK_CULL_MODE_NONE;
    result.polygonMode = decodePolygonMode(cx, raster, result, pointsOrLines);
    if (result.polygonMode == VK_POLYGON_MODE_LINE || DrawsLinePrimitives(result)) {
        if (const auto line = find(cx, 0x282); line != cx.end()) result.lineWidth = static_cast<float>(line->second & 0xffffu) / 8.0f;
    }
    if ((raster & 0x1800u) != 0 && result.depth) decodeDepthBias(cx, raster, result);
    result.frontFace = (raster & 4u) != 0 ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
    result.provokingVertexMode = (raster & (1u << 19u)) != 0 ? VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT : VK_PROVOKING_VERTEX_MODE_FIRST_VERTEX_EXT;
    APS5_LOG_OUT_DEBUG("Raster=0x%x cullMode=0x%x frontFace=%u negativeOneToOne=%u", raster, static_cast<unsigned>(result.cullMode), static_cast<unsigned>(result.frontFace), result.negativeOneToOne ? 1u : 0u);
    const auto shaderMask = read(cx, 0x8f);
    // Channels of targets the pixel shader does not export are never written, so the target mask only
    // matters where the shader exports.
    const auto targetMask = ColorWriteMask(cx);
    APS5_LOG_OUT_DEBUG("CB_TARGET_MASK=0x%x CB_SHADER_MASK=0x%x", targetMask, shaderMask);
    const auto exportFormatEntry = find(cx, 0x1c5);
    const auto exportFormat = exportFormatEntry == cx.end() ? 0u : exportFormatEntry->second;
    const auto exportStorage = ColorExportSlots(shaderMask);
    const auto exportSlots = exportStorage.Span();
    const auto exportCount = ColorExportCount(cx, targetMask, exportSlots);
    result.hasColorTarget = exportCount != 0;
    APS5_LOG_OUT_DEBUG("hasColorTarget=%u exports=%u", result.hasColorTarget ? 1u : 0u, exportCount);

    // CB_COLOR_CONTROL mode 0 disables color writes, which only matters when a target is written.
    if (const auto colorControl = read(cx, 0x202); !colorControlSupported(colorControl, result.hasColorTarget)) throw std::runtime_error(colorControlMessage(colorControl));
    if (const auto colorControl = read(cx, 0x202); ((colorControl >> 4u) & 7u) == 1u) result.colorRop = static_cast<std::uint8_t>(colorControl >> 16u);
    zero(cx, 0x1c4, zFormatSupported(read(cx, 0x1c4)) ? 0u : ~0u, "depth or sample-mask export");
    APS5_LOG_OUT_DEBUG("Export format=%u", exportFormat);
    // SPI_SHADER_POS_FORMAT: POS0 must be a 4-component position; later vectors carry the misc/clip
    // exports that PA_CL_VS_OUT_CNTL validation above already limits to ignored layer/viewport data.
    const auto positionFormat = read(cx, 0x1c3) & 0xfu;
    if (positionFormat == 0u) {
        result.rasterizerDiscard = true;
    } else {
        if (positionFormat != 4u) Require(false, "position export format " + std::to_string(positionFormat) + " is unsupported");
    }
    for (std::uint32_t index = 0; index < exportCount; ++index) {
        const auto slot = exportSlots[index];
        if (((targetMask >> (4u * slot)) & 0xfu) == 0) continue;
        // Export formats only matter for the targets the draw writes.
        const auto slotExport = (exportFormat >> (4u * index)) & 0xfu;
        if (slotExport == 0) continue;
        if (slotExport > 9) throw std::runtime_error("AGC graphics: color export format " + std::to_string(slotExport) + " is unsupported");
        auto color = DecodeColorBuffer(cx, slot);
        Require(storedFragments != 0 || scannedSamples == 1 || ShaderRecompiler::GcnGuestShaders() || storedFragmentsOf(cx, slot).stored == 0, "a color target's sample count differs from the rasterizer's");
        if (slotExport == 8 && !NarrowSintFormat(color.format)) throw std::runtime_error("AGC graphics: color export format 8 (SINT16_ABGR) into a target that is not an 8- or 16-bit signed integer is unsupported");
        if (slotExport == 7 && ((read(cx, 0x31c + slot * 0xfu) >> 8u) & 7u) != 4u) {
            const auto alias = Uint16ExportAlias(color.format);
            if (alias == VK_FORMAT_UNDEFINED) throw std::runtime_error("AGC graphics: color export format 7 (UINT16_ABGR) into a target that is not unsigned integer is unsupported");
            color.format = alias;
        }
        color.exportIndex = index;
        color.uintExport = slotExport == 7;
        if (color.uintExport && color.packing == ShaderRecompiler::ColorExportPacking::Uint) color.packing = ShaderRecompiler::ColorExportPacking::None;
        if (color.samples == 1 && result.samples > 1 && result.colors.empty() && !result.depth && (read(cx, 0x292) & 1u) == 0) {
            const auto coverageInput = read(cx, 0x1b3) & read(cx, 0x1b4) & ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::SampleCoverage);
            Require(coverageInput == 0 && (read(cx, 0x203) & 0x100u) == 0, "a one-sample color target under a multisampled rasterizer without MSAA_ENABLE is unsupported with a coverage input or a sample-mask export");
            result.samples = 1;
            result.customSampleLocations = false;
            result.perSampleShading = false;
        }
        if (color.samples > 1 && result.samples == 1 && result.colors.empty() && !result.depth && !result.alphaToCoverage) {
            if (auto reason = (read(cx, 0x292) & 1u) != 0 ? singleSampleScanRejection(queue, "color") : std::string(); !reason.empty()) throw std::runtime_error(reason);
            Require(result.conservativeRasterization == VK_CONSERVATIVE_RASTERIZATION_MODE_DISABLED_EXT || (read(cx, 0x1b3) & 0x44u) == 0, "conservative rasterization with centroid interpolation of a draw raised to a multisampled target is unsupported");
            result.samples = color.samples;
            requireSampleCoverage(queue, result);
            result.customSampleLocations = true;
            result.sampleLocations.fill(0);
        }
        const bool merged = color.samples == 1u && color.coverageSamples == 1u && !result.depth && !result.perSampleShading && (result.colors.empty() || result.mergedCoverage) && overrasterized(cx, result.samples);
        Require(color.coverageSamples == color.samples || color.coverageSamples == result.samples || (result.samples == 1u && (read(cx, 0x292) & 1u) == 0), "a one-fragment color target's sample count differs from the rasterizer's");
        if (!merged && color.samples == 1 && result.colors.empty() && !result.depth && rasterizesSampleZeroOnly(cx, result)) rasterizeLeadingSamples(result, 1);
        const bool truncated = color.samples == 1u && result.samples > 1u && result.depth && result.depth->samples == result.samples && (result.colors.empty() || result.truncatedCoverage) && !overrasterized(cx, result.samples);
        Require((color.samples == result.samples && !result.mergedCoverage && !result.truncatedCoverage) || merged || truncated, "a color target's sample count differs from the rasterizer's");
        Require(color.coverageSamples == color.samples || result.samples == 1u || staticAnchors(cx, result.depth->samples), "a one-fragment color target is supported only with static DB_EQAA anchors at the depth target's sample count");
        result.mergedCoverage = merged;
        result.truncatedCoverage = truncated;
        APS5_LOG_OUT_DEBUG("Color %u address=0x%llx extent=%ux%u bytes=%llu VkFormat=%u", slot, static_cast<unsigned long long>(color.address), color.extent.width, color.extent.height, static_cast<unsigned long long>(color.bytes), static_cast<unsigned>(color.format));
        if (result.colors.empty()) {
            result.renderExtent = color.extent;
        } else {
            result.renderExtent = {std::min(result.renderExtent.width, color.extent.width), std::min(result.renderExtent.height, color.extent.height)};
        }
        result.colors.push_back(color);
    }
    if (result.hasColorTarget) {
        result.color = result.colors.front();
        result.renderLayers = result.color.layers;
        for (const auto& color : result.colors) Require(color.layers == result.renderLayers, "color targets with different layer counts are unsupported");
        if (result.renderLayers > 1) {
            result.layerExports = read(cx, 0x207) & (1u << 18u);
            if (result.depth) {
                Require(result.depth->lastSlice >= result.depth->firstSlice && result.depth->lastSlice - result.depth->firstSlice + 1u == result.renderLayers, "layered rendering with a depth view of another slice count than its color views is unsupported");
                result.depth->layers = result.renderLayers;
            }
        }
        if (result.depth) result.renderExtent = {std::min(result.renderExtent.width, result.depth->extent.width), std::min(result.renderExtent.height, result.depth->extent.height)};
    } else if (result.depth) {
        result.renderExtent = result.depth->extent;
        if ((read(cx, 0x207) & (1u << 18u)) != 0 && result.depth->lastSlice > result.depth->firstSlice) {
            result.renderLayers = result.depth->lastSlice - result.depth->firstSlice + 1u;
            result.layerExports = 1u << 18u;
            result.depth->layers = result.renderLayers;
        }
    } else {
        const auto screenBottomRight = read(cx, 0xd);
        APS5_LOG_OUT_DEBUG("No color target, screen BR register=0x%x", screenBottomRight);
        result.renderExtent = {std::max(screenBottomRight & 0xffffu, 1u), std::max(screenBottomRight >> 16u, 1u)};
        APS5_LOG_OUT_DEBUG("Render extent from screen=%ux%u", result.renderExtent.width, result.renderExtent.height);
    }
    if (const auto& split = queue.splitRenderExtent) {
        Require((result.hasColorTarget || result.depth) && (*split)[0] <= result.renderExtent.width && (*split)[1] <= result.renderExtent.height, "a pass of a late-test merge split whose targets do not cover the unsplit draw's render extent");
        result.renderExtent = {(*split)[0], (*split)[1]};
    }
    result.quadSampleMask = decodeQuadSampleMask(cx, result.samples);
    result.pixelEarlyZ = !PixelProgramSkipped(queue) && PixelEarlyZ(read(cx, 0x203));
    if (const auto countControl = find(cx, 0x001); countControl != cx.end()) {
        result.countsSamples = (countControl->second & 1u) == 0u && (countControl->second & 0xf00u) != 0u;
    }
    result.pixelKill = !PixelProgramSkipped(queue) && (read(cx, 0x203) & 0x40u) != 0;
    result.viewportExports = read(cx, 0x207) & ViewportIndexExport;
    if (const auto stereo = find(cx, 0x210); stereo != cx.end() && (read(cx, 0x207) & StereoSideBusExports) == StereoSideBusExports) result.stereoViewport = (stereo->second >> 19u) & 0xfu;
    if ((read(cx, 0x207) & LayerExports & ~result.layerExports & ~result.viewportExports & ~(1u << 21u) & ~(result.stereoViewport != 0u ? 1u << 24u : 0u)) != 0) {
        if (NoteResultWarning(ResultWarning::LayerExportIgnored) == 0) {
            std::fprintf(stderr, "[gpu] layer/viewport index vertex exports are ignored (PA_CL_VS_OUT_CNTL=0x%08x)\n", read(cx, 0x207));
        }
    }
    const bool areaFree = result.stages.path == ShaderPath::Vertex && (result.rectList || result.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST || result.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN || result.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP);
    bool collapsed = false;
    if (viewportControl == 0u && !viewportProgrammed(cx)) {
        result.viewport = VkViewport{0.0f, 0.0f, static_cast<float>(result.renderExtent.width), static_cast<float>(result.renderExtent.height), result.negativeOneToOne ? -1.0f : 0.0f, 1.0f};
    } else {
        const auto xs = readFloat(cx, 0x10f);
        const auto xo = readFloat(cx, 0x110);
        const auto ys = readFloat(cx, 0x111);
        const auto yo = readFloat(cx, 0x112);
        const auto zs = readFloat(cx, 0x113);
        const auto zo = readFloat(cx, 0x114);
        const auto minDepth = result.negativeOneToOne ? zo - zs : zo;
        const auto maxDepth = zo + zs;
        APS5_LOG_OUT_DEBUG("Viewport transform scale=(%f,%f,%f) offset=(%f,%f,%f) depth=(%f,%f)", xs, ys, zs, xo, yo, zo, minDepth, maxDepth);
        collapsed = (xs == 0 || ys == 0) && xs >= 0 && areaFree && std::isfinite(xo) && std::isfinite(yo) && std::isfinite(minDepth) && std::isfinite(maxDepth);
        if (!collapsed && !(xs > 0 && ys != 0 && std::isfinite(minDepth) && std::isfinite(maxDepth))) {
            std::ostringstream message;
            message << "AGC graphics: unsupported viewport transform: scale=(" << xs << ", " << ys << ", " << zs << "), offset=(" << xo << ", " << yo << ", " << zo << "), depth=(" << minDepth << ", " << maxDepth << "), negativeOneToOne=" << result.negativeOneToOne;
            throw std::runtime_error(message.str());
        }
        Require(readFloat(cx, 0xb4) <= readFloat(cx, 0xb5), "inverted viewport depth clamp bounds");
        result.depthScale = zs;
        result.depthOffset = zo;
        result.depthClampMin = readFloat(cx, 0xb4);
        result.depthClampMax = readFloat(cx, 0xb5);
        result.viewport = collapsed ? VkViewport{xo, yo, 1, 1, minDepth, maxDepth} : VkViewport{xo - xs, yo - ys, 2 * xs, 2 * ys, minDepth, maxDepth};
    }
    if (const auto renderControl = find(cx, 0x000); result.depth && renderControl != cx.end() && (renderControl->second & 1u) != 0) {
        result.viewport.minDepth = result.depth->clearDepth;
        result.viewport.maxDepth = result.depth->clearDepth;
        result.depthBias = false;
        result.depthBiasPerFace = false;
    }
    if (result.polygonMode != VK_POLYGON_MODE_FILL && result.depthBiasPerFace) {
        const auto* mode = result.polygonMode == VK_POLYGON_MODE_LINE ? "per-face depth bias in line polygon mode" : "per-face depth bias in point polygon mode";
        throw std::runtime_error("AGC graphics: " + zeroMessage(0x205, raster, mode));
    }
    APS5_LOG_OUT_DEBUG("Viewport x=%f y=%f w=%f h=%f minDepth=%f maxDepth=%f", result.viewport.x, result.viewport.y, result.viewport.width, result.viewport.height, result.viewport.minDepth, result.viewport.maxDepth);
    result.scissor = {{0, 0}, result.renderExtent};
    intersect(result.scissor, cx, 0xc, true);
    intersect(result.scissor, cx, 0x81, false);
    intersect(result.scissor, cx, 0x90, false);
    if ((read(cx, 0x292) & 2u) != 0) intersect(result.scissor, cx, 0x94, false);
    if (collapsed) result.scissor.extent = {0, 0};
    APS5_LOG_OUT_DEBUG("Scissor offset=(%d,%d) extent=%ux%u", result.scissor.offset.x, result.scissor.offset.y, result.scissor.extent.width, result.scissor.extent.height);
    if (result.viewportExports != 0u || result.stereoViewport != 0u) {
        const auto clearControl = find(cx, 0x000);
        const bool depthClear = result.depth && clearControl != cx.end() && (clearControl->second & 1u) != 0;
        result.viewportScissors.assign(1, result.scissor);
        auto bounds = result.scissor;
        for (std::uint32_t index = 1; index < MaxViewports; ++index) {
            const auto base = 0x10fu + 6u * index;
            const auto optionalFloat = [&](std::uint32_t offset) {
                const auto it = find(cx, offset);
                return it == cx.end() ? std::numeric_limits<float>::quiet_NaN() : std::bit_cast<float>(it->second);
            };
            const auto vxs = optionalFloat(base);
            const auto vxo = optionalFloat(base + 1u);
            const auto vys = optionalFloat(base + 2u);
            const auto vyo = optionalFloat(base + 3u);
            const auto vzs = optionalFloat(base + 4u);
            const auto vzo = optionalFloat(base + 5u);
            const auto vMinDepth = result.negativeOneToOne ? vzo - vzs : vzo;
            const auto vMaxDepth = vzo + vzs;
            const bool vCollapsed = (vxs == 0 || vys == 0) && vxs >= 0 && areaFree && std::isfinite(vxo) && std::isfinite(vyo) && std::isfinite(vMinDepth) && std::isfinite(vMaxDepth);
            bool usable = vCollapsed || (vxs > 0 && std::isfinite(vxs) && vys != 0 && std::isfinite(vys) && std::isfinite(vxo) && std::isfinite(vyo) && std::isfinite(vMinDepth) && std::isfinite(vMaxDepth));
            auto viewport = vCollapsed ? VkViewport{vxo, vyo, 1, 1, vMinDepth, vMaxDepth} : VkViewport{vxo - vxs, vyo - vys, 2 * vxs, 2 * vys, vMinDepth, vMaxDepth};
            if (depthClear) {
                viewport.minDepth = result.depth->clearDepth;
                viewport.maxDepth = result.depth->clearDepth;
            }
            VkRect2D scissor{{0, 0}, result.renderExtent};
            intersect(scissor, cx, 0xc, true);
            intersect(scissor, cx, 0x81, false);
            intersect(scissor, cx, 0x90, false);
            const auto vportScissor = 0x94u + 2u * index;
            if ((read(cx, 0x292) & 2u) != 0 && (find(cx, vportScissor) == cx.end() || find(cx, vportScissor + 1u) == cx.end() || !intersectViewportScissor(scissor, cx, vportScissor))) usable = false;
            if (!usable) viewport = VkViewport{0, 0, 1, 1, 0, 1};
            if (!usable || vCollapsed) scissor.extent = {0, 0};
            result.extraViewports.push_back(viewport);
            result.viewportScissors.push_back(scissor);
            unite(bounds, scissor);
        }
        result.scissor = bounds;
    }
    result.blends.assign(exportCount, VkPipelineColorBlendAttachmentState{});
    std::array<float, 4> requiredBlendConstants{};
    std::uint32_t requiredBlendMask = 0;
    for (auto& color : result.colors) {
        const auto slot = color.slot;
        const auto blend = read(cx, 0x1e0 + slot);
        APS5_LOG_OUT_DEBUG("Blend %u control=0x%x", slot, blend);
        Require((blend & 0x0000e000u) == 0, "reserved blend control bits");
        VkPipelineColorBlendAttachmentState state{};
        const auto mapping = color.componentMapping;
        const auto exportedMask = (targetMask >> (4u * slot)) & 0xfu;
        for (std::uint32_t component = 0; component < 4; ++component) {
            if (((exportedMask >> ((mapping >> (2u * component)) & 3u)) & 1u) != 0) state.colorWriteMask |= 1u << component;
        }
        const auto info = read(cx, 0x31c + slot * 0xfu);
        state.blendEnable = ((blend >> 30u) & 1u) != 0 && (info & 0x10000u) == 0;
        if (color.packing == ShaderRecompiler::ColorExportPacking::Sint) state.blendEnable = VK_FALSE;
        Require(!state.blendEnable || !color.uintExport, "blending into an unsigned integer target is unsupported");
        const bool nibbles = NibblePacked(color.packing);
        const bool alphaPacked = AlphaPacked(color.packing);
        const bool opaqueDestination = state.blendEnable && (read(cx, 0x31d + slot * 0xfu) & 0x20000u) != 0;
        const auto alpha = (blend & 0x20000000u) != 0 ? blend >> 16u : blend;
        if (state.blendEnable && alphaPacked) {
            const auto replaces = [opaqueDestination](std::uint32_t equation, auto opaqueFactor) {
                auto source = blendFactor(equation & 0x1fu);
                auto destination = blendFactor((equation >> 8u) & 0x1fu);
                if (opaqueDestination) {
                    source = opaqueFactor(source);
                    destination = opaqueFactor(destination);
                }
                return source == VK_BLEND_FACTOR_ONE && destination == VK_BLEND_FACTOR_ZERO && blendOp((equation >> 5u) & 7u) == VK_BLEND_OP_ADD;
            };
            const bool replacesColor = (exportedMask & 7u) == 0u || replaces(blend, colorFactorWithOpaqueDestination);
            const bool replacesAlpha = (exportedMask & 8u) == 0u || replaces(alpha, alphaFactorWithOpaqueDestination);
            if (replacesColor && replacesAlpha) state.blendEnable = VK_FALSE;
            if (state.blendEnable && !nibbles) Require(false, std::string("blending into a ") + PackedColorTargetName(color.packing) + " color target is unsupported");
        }
        const auto where = [&] {
            char detail[80];
            std::snprintf(detail, sizeof(detail), " (CB_COLOR_INFO 0x%08x, CB_BLEND%u_CONTROL 0x%08x)", info, slot, blend);
            return std::string(detail);
        };
        if (state.blendEnable && nibbles) {
            namespace Packing = ShaderRecompiler::Packed4444Blend;
            if ((info & 0x8000u) == 0) Require(false, "blending unclamped color into a 4_4_4_4 unorm target is not implemented" + where());
            if (color.samples != 1u || LogicOpFromRop(result.colorRop) != VK_LOGIC_OP_COPY) Require(false, "blending into a multisampled 4_4_4_4 unorm target or under a color logic operation is not implemented" + where());
            const auto equation = [&](std::uint32_t control, bool writes, auto opaqueFactor) {
                if (!writes) return 1u;
                const auto operation = blendOp((control >> 5u) & 7u);
                auto source = blendFactor(control & 0x1fu);
                auto destination = blendFactor((control >> 8u) & 0x1fu);
                if (opaqueDestination) {
                    source = opaqueFactor(source);
                    destination = opaqueFactor(destination);
                }
                if (!Packing::SupportsFactor(source) || !Packing::SupportsFactor(destination)) Require(false, "blending into a 4_4_4_4 unorm target with a constant or dual-source factor is not implemented" + where());
                return Packing::EncodeEquation(source, destination, operation);
            };
            const auto rgbEquation = equation(blend, (exportedMask & 7u) != 0u, colorFactorWithOpaqueDestination);
            const auto alphaEquation = equation(alpha, (exportedMask & 8u) != 0u, alphaFactorWithOpaqueDestination);
            color.mergeBlend = Packing::Encode(mapping, rgbEquation, alphaEquation);
            state.blendEnable = VK_FALSE;
        }
        const bool reversed = mapping == 0x1bu || mapping == 0x93u;
        if (state.blendEnable && !reversed && ((mapping >> 6u) & 3u) != 3u) {
            const auto copies = [](std::uint32_t control) { return blendFactor(control & 0x1fu) == VK_BLEND_FACTOR_ONE && blendFactor((control >> 8u) & 0x1fu) == VK_BLEND_FACTOR_ZERO && blendOp((control >> 5u) & 7u) == VK_BLEND_OP_ADD; };
            if (!copies(blend) || !copies((blend & 0x20000000u) != 0 ? blend >> 16u : blend)) {
                char text[288];
                std::snprintf(text, sizeof(text), "AGC graphics: blending into color target slot %u (CB_BLEND%u_CONTROL 0x%08x), whose component swap stores the export alpha outside the alpha channel (component mapping 0x%02x, VkFormat %d), is not implemented", slot, slot, blend, mapping, static_cast<int>(color.format));
                throw std::runtime_error(text);
            }
            state.blendEnable = VK_FALSE;
        }
        if (state.blendEnable) {
            const auto recordBlendConstant = [&](std::uint32_t channel, float value) {
                Require((requiredBlendMask & (1u << channel)) == 0 || requiredBlendConstants[channel] == value, "color targets require conflicting blend constants after component swap");
                requiredBlendConstants[channel] = value;
                requiredBlendMask |= 1u << channel;
            };
            const auto mergesReversed = [&] {
                if (!reversed || (color.format != VK_FORMAT_R8G8B8A8_UNORM && color.format != VK_FORMAT_R16G16B16A16_UNORM && color.format != VK_FORMAT_R16G16B16A16_SFLOAT)) return false;
                const auto destinationAlpha = [](VkBlendFactor factor) { return factor == VK_BLEND_FACTOR_DST_ALPHA || factor == VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA || factor == VK_BLEND_FACTOR_SRC_ALPHA_SATURATE; };
                const auto operation = blendOp((blend >> 5u) & 7u);
                const auto alphaOperation = blendOp((((blend & 0x20000000u) != 0 ? blend >> 16u : blend) >> 5u) & 7u);
                if (operation == VK_BLEND_OP_MIN || operation == VK_BLEND_OP_MAX || alphaOperation == VK_BLEND_OP_MIN || alphaOperation == VK_BLEND_OP_MAX) return false;
                auto source = blendFactor(blend & 0x1fu);
                auto destination = blendFactor((blend >> 8u) & 0x1fu);
                if (opaqueDestination) {
                    source = colorFactorWithOpaqueDestination(source);
                    destination = colorFactorWithOpaqueDestination(destination);
                }
                return destinationAlpha(source) || destinationAlpha(destination);
            }();
            if (mergesReversed) {
                const auto where = [&] {
                    char detail[96];
                    std::snprintf(detail, sizeof(detail), " (CB_BLEND%u_CONTROL 0x%08x, component mapping 0x%02x)", slot, blend, mapping);
                    return std::string(detail);
                };
                const auto alpha = (blend & 0x20000000u) != 0 ? blend >> 16u : blend;
                state.srcColorBlendFactor = blendFactor(blend & 0x1fu);
                state.dstColorBlendFactor = blendFactor((blend >> 8u) & 0x1fu);
                state.colorBlendOp = blendOp((blend >> 5u) & 7u);
                state.srcAlphaBlendFactor = blendFactor(alpha & 0x1fu);
                state.dstAlphaBlendFactor = blendFactor((alpha >> 8u) & 0x1fu);
                state.alphaBlendOp = blendOp((alpha >> 5u) & 7u);
                if (opaqueDestination) {
                    state.srcColorBlendFactor = colorFactorWithOpaqueDestination(state.srcColorBlendFactor);
                    state.dstColorBlendFactor = colorFactorWithOpaqueDestination(state.dstColorBlendFactor);
                    state.srcAlphaBlendFactor = alphaFactorWithOpaqueDestination(state.srcAlphaBlendFactor);
                    state.dstAlphaBlendFactor = alphaFactorWithOpaqueDestination(state.dstAlphaBlendFactor);
                }
                const auto constant = [](VkBlendFactor factor) { return factor == VK_BLEND_FACTOR_CONSTANT_COLOR || factor == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR || factor == VK_BLEND_FACTOR_CONSTANT_ALPHA || factor == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA; };
                if (!(!secondSource(state.srcColorBlendFactor) && !secondSource(state.dstColorBlendFactor) && !secondSource(state.srcAlphaBlendFactor) && !secondSource(state.dstAlphaBlendFactor))) Require(false, "blending a destination alpha factor into a color target with a reversed component order through a second source color is not implemented" + where());
                if (!(!constant(state.srcColorBlendFactor) && !constant(state.dstColorBlendFactor) && !constant(state.srcAlphaBlendFactor) && !constant(state.dstAlphaBlendFactor))) Require(false, "blending a destination alpha factor and a constant into a color target with a reversed component order is not implemented" + where());
                if (!(color.samples == 1u && color.packing == ShaderRecompiler::ColorExportPacking::None && !color.volume)) Require(false, "blending a destination alpha factor into a multisampled, packed or volume color target with a reversed component order is not implemented" + where());
                if (!(std::ranges::none_of(result.colors, [&](const ColorTarget& other) { return &other != &color && other.partialWriteMask != 0 && other.partialWriteMask != UnclampedBlendMask; }))) Require(false, "blending a destination alpha factor into a color target with a reversed component order cannot join a partial write of a packed color target in one draw" + where());
                color.partialWriteMask = UnclampedBlendMask;
                color.mergeClampsSource = (read(cx, 0x31c + slot * 0xfu) & 0x8000u) != 0;
            } else if (reversed) {
                const auto translated = translateReversedBlendWith(blend, mapping, color.format, opaqueDestination, [&](std::uint32_t component) { return readFloat(cx, 0x105 + component); });
                state.srcColorBlendFactor = translated.blend.srcColorBlendFactor;
                state.dstColorBlendFactor = translated.blend.dstColorBlendFactor;
                state.colorBlendOp = translated.blend.colorBlendOp;
                state.srcAlphaBlendFactor = translated.blend.srcAlphaBlendFactor;
                state.dstAlphaBlendFactor = translated.blend.dstAlphaBlendFactor;
                state.alphaBlendOp = translated.blend.alphaBlendOp;
                if (translated.shaderCode != 0u) result.reversedBlend = translated.shaderCode;
                for (std::uint32_t i = 0; i < 4; ++i) {
                    if ((translated.constantMask & (1u << i)) == 0u || (state.colorWriteMask & (1u << i)) == 0u) continue;
                    recordBlendConstant(i, translated.constants[i]);
                }
            } else {
                state.srcColorBlendFactor = blendFactor(blend & 0x1fu);
                state.dstColorBlendFactor = blendFactor((blend >> 8u) & 0x1fu);
                state.colorBlendOp = blendOp((blend >> 5u) & 7u);
                state.srcAlphaBlendFactor = blendFactor(alpha & 0x1fu);
                state.dstAlphaBlendFactor = blendFactor((alpha >> 8u) & 0x1fu);
                state.alphaBlendOp = blendOp((alpha >> 5u) & 7u);
                if (opaqueDestination) {
                    state.srcColorBlendFactor = colorFactorWithOpaqueDestination(state.srcColorBlendFactor);
                    state.dstColorBlendFactor = colorFactorWithOpaqueDestination(state.dstColorBlendFactor);
                    state.srcAlphaBlendFactor = alphaFactorWithOpaqueDestination(state.srcAlphaBlendFactor);
                    state.dstAlphaBlendFactor = alphaFactorWithOpaqueDestination(state.dstAlphaBlendFactor);
                }
                if ((mapping & 3u) == 3u && mapping != 0xe3u) {
                    state.srcColorBlendFactor = alphaFactorOnRedChannel(state.srcAlphaBlendFactor);
                    state.dstColorBlendFactor = alphaFactorOnRedChannel(state.dstAlphaBlendFactor);
                    state.colorBlendOp = state.alphaBlendOp;
                }
                const auto constantAlpha = [](VkBlendFactor factor) { return factor == VK_BLEND_FACTOR_CONSTANT_ALPHA || factor == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA; };
                const auto anyConstant = [&](VkBlendFactor factor) { return constantAlpha(factor) || factor == VK_BLEND_FACTOR_CONSTANT_COLOR || factor == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR; };
                const auto factorsCount = [](VkBlendOp op) { return op != VK_BLEND_OP_MIN && op != VK_BLEND_OP_MAX; };
                const bool colorReadsAlpha = (state.colorWriteMask & 7u) != 0 && factorsCount(state.colorBlendOp) && (constantAlpha(state.srcColorBlendFactor) || constantAlpha(state.dstColorBlendFactor));
                const bool alphaReadsAlpha = (state.colorWriteMask & 8u) != 0 && factorsCount(state.alphaBlendOp) && (anyConstant(state.srcAlphaBlendFactor) || anyConstant(state.dstAlphaBlendFactor));
                if (colorReadsAlpha || alphaReadsAlpha) recordBlendConstant(3u, readFloat(cx, 0x105 + 3u));
            }
            const auto constantColor = [](VkBlendFactor factor) { return factor == VK_BLEND_FACTOR_CONSTANT_COLOR || factor == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR; };
            if (!reversed && mapping != 0xecu && state.colorBlendOp != VK_BLEND_OP_MIN && state.colorBlendOp != VK_BLEND_OP_MAX && (constantColor(state.srcColorBlendFactor) || constantColor(state.dstColorBlendFactor))) {
                for (std::uint32_t i = 0; i < 3; ++i) {
                    if ((state.colorWriteMask & (1u << i)) == 0) continue;
                    recordBlendConstant(i, readFloat(cx, 0x105 + ((mapping >> (2u * i)) & 3u)));
                }
            }
            if (mapping == 0xecu || mapping == 0xe3u) {
                if (mapping == 0xe3u && (alpha & 0x1fffu) != (blend & 0x1fffu)) throw std::runtime_error("AGC graphics: a separate alpha blend into a two-channel color target with the reversed alternate component order is not implemented");
                const auto destinationAlpha = [](VkBlendFactor factor) { return factor == VK_BLEND_FACTOR_DST_ALPHA || factor == VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA || factor == VK_BLEND_FACTOR_SRC_ALPHA_SATURATE; };
                if (destinationAlpha(state.srcColorBlendFactor) || destinationAlpha(state.dstColorBlendFactor) || destinationAlpha(state.srcAlphaBlendFactor) || destinationAlpha(state.dstAlphaBlendFactor)) throw std::runtime_error("AGC graphics: blending into a two-channel color target with the alternate component order with a factor of the destination alpha, which the target keeps in a color channel, is not implemented");
                const auto weighted = [](VkBlendOp operation) { return operation != VK_BLEND_OP_MIN && operation != VK_BLEND_OP_MAX; };
                const auto destinationColor = [](VkBlendFactor factor) { return factor == VK_BLEND_FACTOR_DST_COLOR || factor == VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR; };
                if (mapping == 0xe3u && opaqueDestination && weighted(state.colorBlendOp) && (destinationColor(state.srcColorBlendFactor) || destinationColor(state.dstColorBlendFactor))) throw std::runtime_error("AGC graphics: blending into a two-channel color target with the reversed alternate component order with a destination color factor and a forced destination alpha, whose channel holds the stored alpha, is not implemented");
                if ((weighted(state.colorBlendOp) && (constantColor(state.srcColorBlendFactor) || constantColor(state.dstColorBlendFactor))) || (weighted(state.alphaBlendOp) && (constantColor(state.srcAlphaBlendFactor) || constantColor(state.dstAlphaBlendFactor)))) throw std::runtime_error("AGC graphics: blending into a two-channel color target with the alternate component order with a constant color factor, which Vulkan applies to the second channel with the green blend constant instead of the alpha one, is not implemented");
            }
        }
        if (UintPacked(color.packing)) state.blendEnable = VK_FALSE;
        if (WordPacked(color.packing)) {
            const auto packed = [&] { return std::string(color.packing == ShaderRecompiler::ColorExportPacking::Float11_11_10 ? "an " : "a ") + PackedColorTargetName(color.packing); };
            const auto slotExport = (exportFormat >> (4u * color.exportIndex)) & 0xfu;
            if (slotExport == 5 || slotExport == 6) throw std::runtime_error("AGC graphics: color export format " + std::to_string(slotExport) + " into " + packed() + " target is unsupported");
            if (!alphaPacked && state.srcColorBlendFactor == VK_BLEND_FACTOR_ONE && state.dstColorBlendFactor == VK_BLEND_FACTOR_ZERO && state.colorBlendOp == VK_BLEND_OP_ADD) state.blendEnable = VK_FALSE;
            const bool wide = color.packing == ShaderRecompiler::ColorExportPacking::Float11_11_10 || color.packing == ShaderRecompiler::ColorExportPacking::Unorm10_11_11 || color.packing == ShaderRecompiler::ColorExportPacking::Unorm10_11_11Truncated;
            if (wide && state.blendEnable && color.packing != ShaderRecompiler::ColorExportPacking::Unorm10_11_11Truncated) {
                Require(color.packing != ShaderRecompiler::ColorExportPacking::Unorm10_11_11 || (info & 0x8000u) != 0, "blending unclamped normalized color into a 10_11_11 unorm color target is not implemented");
                color.mergeBlend = PackedBlendControl(color.packing, blend);
                state.blendEnable = VK_FALSE;
            }
            const std::uint32_t packedMask = alphaPacked ? 0xfu : 7u;
            if ((exportedMask & packedMask) != packedMask || color.mergeBlend != 0u) {
                const char* merged = color.mergeBlend != 0u ? "blending into " : "partial writes of ";
                if (color.depth != 1u || (color.samples > 1u && (color.mipCount != 1u || color.layers != 1u || color.arrayLastSlice != 0u))) {
                    char detail[160];
                    std::snprintf(detail, sizeof(detail), " (%ux%u, %u samples, mip %u of %u%s, depth %u slice %u, layers %u, last slice %u)", color.extent.width, color.extent.height, color.samples, color.mip, color.mipCount, color.mipTail ? " in the tail" : "", color.depth, color.depthSlice, color.layers, color.arrayLastSlice);
                    Require(false, std::string(merged) + "a volume " + PackedColorTargetName(color.packing) + " color target, or a mipmapped or array multisampled one, are not implemented" + detail);
                }
                if (!std::ranges::none_of(result.colors, [](const ColorTarget& other) { return other.partialWriteMask != 0 || other.staged; })) Require(false, std::string(color.mergeBlend != 0u ? "blending into a packed color target merges into its target alone" : "partial writes of a packed color target merge into their target alone") + " and cannot join another merged color target of the draw");
                const auto written = PackedWriteMask(color.packing, mapping, exportedMask & packedMask);
                if (written == 0u) Require(false, std::string(merged) + packed() + " color target that writes none of its channels is not implemented");
                if (!nibbles && color.samples != 1u) Require(false, std::string(merged) + "a multisampled " + PackedColorTargetName(color.packing) + " color target are not implemented");
                if (alphaPacked && LogicOpFromRop(result.colorRop) != VK_LOGIC_OP_COPY) Require(false, "a partial write of " + packed() + " color target under a color logic operation is not implemented");
                if (color.samples > 1u) {
                    color.staged = true;
                    color.stagedMask = static_cast<std::uint16_t>(written);
                    color.stagedFormat = color.format;
                    color.format = VK_FORMAT_R32_UINT;
                    state.colorWriteMask = VK_COLOR_COMPONENT_R_BIT;
                } else {
                    color.partialWriteMask = written;
                    state.colorWriteMask = 0;
                }
            }
        }
        if (color.packing == ShaderRecompiler::ColorExportPacking::Uint) {
            const auto slotExport = (exportFormat >> (4u * color.exportIndex)) & 0xfu;
            if (slotExport == 2 || slotExport == 4 || slotExport == 9) color.packing = NarrowUintPacking(color.format, ShaderRecompiler::ColorExportPacking::UintClamp8, ShaderRecompiler::ColorExportPacking::UintClamp16, ShaderRecompiler::ColorExportPacking::UintClamp10_10_10_2);
            else if (slotExport == 1) color.packing = NarrowUintPacking(color.format, ShaderRecompiler::ColorExportPacking::UintMask8, ShaderRecompiler::ColorExportPacking::UintMask16, ShaderRecompiler::ColorExportPacking::UintMask10_10_10_2);
            else if (slotExport != 3) throw std::runtime_error("AGC graphics: color export format " + std::to_string(slotExport) + " into an unsigned integer target is unsupported");
        }
        if (color.packing == ShaderRecompiler::ColorExportPacking::Sint) {
            const auto slotExport = (exportFormat >> (4u * color.exportIndex)) & 0xfu;
            const bool accepted = NarrowSintFormat(color.format) ? slotExport == 8u : slotExport == 1u || slotExport == 2u || slotExport == 3u || slotExport == 9u;
            if (!accepted) throw std::runtime_error("AGC graphics: color export format " + std::to_string(slotExport) + " into a signed integer target is unsupported");
        }
        if (state.blendEnable && !reversed && (secondSource(state.srcColorBlendFactor) || secondSource(state.dstColorBlendFactor) || secondSource(state.srcAlphaBlendFactor) || secondSource(state.dstAlphaBlendFactor))) {
            const auto supported = [](VkBlendOp op, VkBlendFactor source, VkBlendFactor destination) {
                return (op != VK_BLEND_OP_MIN && op != VK_BLEND_OP_MAX) || (source == VK_BLEND_FACTOR_ONE && destination == VK_BLEND_FACTOR_ONE);
            };
            Require(supported(state.colorBlendOp, state.srcColorBlendFactor, state.dstColorBlendFactor) && supported(state.alphaBlendOp, state.srcAlphaBlendFactor, state.dstAlphaBlendFactor), "dual-source blending with a MIN or MAX operation whose factors are not ONE is unsupported");
            result.dualSourceBlend = true;
        }
        if (state.blendEnable && (info & 0x8000u) == 0 && ((info >> 8u) & 7u) <= 1u) {
            const auto where = [&] {
                char detail[80];
                std::snprintf(detail, sizeof(detail), " (CB_COLOR_INFO 0x%08x, CB_BLEND%u_CONTROL 0x%08x)", info, slot, blend);
                return std::string(detail);
            };
            if (!(color.samples == 1u && color.packing == ShaderRecompiler::ColorExportPacking::None)) Require(false, "blending unclamped normalized color into a multisampled or packed color target is not implemented" + where());
            if (PackedStorageViewFormat(color.format) != VK_FORMAT_UNDEFINED) Require(false, "blending unclamped normalized color into a packed 16-bit color target, whose merge reads and writes float texels through the target's 16-bit unsigned integer storage view, is not implemented" + where());
            if ((reversed && color.partialWriteMask != UnclampedBlendMask) || mapping == 0xecu || mapping == 0xe1u || mapping == 0xe3u) Require(false, "blending unclamped normalized color into a color target with a reversed or alternate component order is not implemented" + where());
            if (secondSource(state.srcColorBlendFactor) || secondSource(state.dstColorBlendFactor) || secondSource(state.srcAlphaBlendFactor) || secondSource(state.dstAlphaBlendFactor)) Require(false, "dual-source blending of unclamped normalized color is not implemented" + where());
            if (!std::ranges::none_of(result.colors, [&](const ColorTarget& other) { return &other != &color && other.partialWriteMask != 0 && !other.UnclampedBlend(); })) Require(false, "blending unclamped normalized color cannot join a partial write of a packed color target in one draw" + where());
            if (SignedNormalizedFormat(color.format) && (state.colorWriteMask & NormalizedChannelMask(color.format)) != NormalizedChannelMask(color.format)) Require(false, "blending unclamped signed normalized color with a write mask that skips a component is not implemented, since the shader rewrites the skipped component through a float and the code -128 would become -127" + where());
            color.partialWriteMask = UnclampedBlendMask;
        }
        result.blends[color.exportIndex] = state;
    }
    for (std::uint32_t i = 0; i < 4; ++i) {
        if ((requiredBlendMask & (1u << i)) != 0) result.blendConstants[i] = requiredBlendConstants[i];
    }
    Require((!result.mergedCoverage && !result.truncatedCoverage) || std::ranges::none_of(result.colors, [](const ColorTarget& color) { return color.partialWriteMask != 0 || color.staged; }), "partial writes of a packed color target under merged or truncated coverage (a one-sample target under a multisampled rasterizer) are not implemented");
    if (!result.colors.empty()) {
        result.color = result.colors.front();
        result.blend = result.blends[result.colors.front().exportIndex];
    }
    if (LogicOpFromRop(result.colorRop) != VK_LOGIC_OP_COPY) {
        for (const auto& blend : result.blends) Require(blend.blendEnable == VK_FALSE, "a color logic operation together with blending is not implemented");
    }
    Require(result.reversedBlend == 0 || exportCount == 1, "blending into a color target with a reversed component order through a second source color needs that target to be the draw's only written color target");
    if (result.dualSourceBlend) {
        Require(exportSlots.size() == 2 && exportSlots[0] == 0 && exportSlots[1] == 1 && exportCount == 1, "dual-source blending needs pixel exports to MRT slots 0 and 1 and color writes to slot 0 alone");
        Require(result.colors.front().componentMapping == 0xe4u || result.colors.front().componentMapping == 0xc6u, "dual-source blending into a component-swapped color target is unsupported unless the swap only exchanges red and blue");
        Require(((exportFormat >> 4u) & 0xfu) == (exportFormat & 0xfu), "dual-source blending needs the MRT1 export in the MRT0 export format");
        Require(((shaderMask >> 4u) & 0xfu) == (shaderMask & 0xfu), "dual-source blending needs the MRT1 export with the MRT0 shader mask");
    }
    if (result.alphaToCoverage) {
        const auto mrt0 = std::find_if(result.colors.begin(), result.colors.end(), [](const ColorTarget& color) { return color.exportIndex == 0; });
        const auto format = read(cx, 0x1c5) & 0xfu;
        Require(format == 3u || format == 4u || format == 5u || format == 6u || format == 9u, "alpha-to-coverage needs an MRT0 export format with a floating-point alpha");
        Require(!result.ditheredAlphaToCoverage || format == 4u || format == 9u, "dithered alpha-to-coverage needs an FP16_ABGR or 32_ABGR export");
        Require(mrt0 == result.colors.end() || !UintPacked(mrt0->packing), "alpha-to-coverage into an unsigned integer MRT0 target is unsupported");
        Require(mrt0 == result.colors.end() || mrt0->packing != ShaderRecompiler::ColorExportPacking::Sint, "alpha-to-coverage into a signed integer MRT0 target is unsupported");
        Require(mrt0 == result.colors.end() || !WordPacked(mrt0->packing) || (mrt0->partialWriteMask == 0 && !mrt0->staged), "alpha-to-coverage with blending into or a partial write of a packed MRT0 target is not implemented");
    }
    APS5_LOG_OUT_DEBUG("DecodeState done colorTarget=%u render=%ux%u topology=%u", result.hasColorTarget ? 1u : 0u, result.renderExtent.width, result.renderExtent.height, static_cast<unsigned>(result.topology));
    return result;
}

std::array<ShaderRecompiler::ColorExportPacking, 8> ExportPackings(const State& state) {
    std::array<ShaderRecompiler::ColorExportPacking, 8> packings{};
    for (const auto& color : state.colors) {
        if (color.exportIndex >= packings.size()) continue;
        const bool blended = color.exportIndex < state.blends.size() && state.blends[color.exportIndex].blendEnable != VK_FALSE;
        packings[color.exportIndex] = blended || color.packing != ShaderRecompiler::ColorExportPacking::None ? color.packing : color.truncation;
    }
    return packings;
}

std::uint32_t PackedWriteMask(std::uint8_t componentMapping, std::uint32_t exportedMask) {
    return PackedWriteMask(ShaderRecompiler::ColorExportPacking::Unorm4_4_4_4, componentMapping, exportedMask);
}

std::uint32_t PackedWriteMask(ShaderRecompiler::ColorExportPacking packing, std::uint8_t componentMapping, std::uint32_t exportedMask) {
    constexpr std::array<std::uint32_t, 4> nibbles{0x000fu, 0x00f0u, 0x0f00u, 0xf000u};
    constexpr std::array<std::uint32_t, 4> floats{0x000003ffu, 0x001ffc00u, 0xffe00000u, 0u};
    constexpr std::array<std::uint32_t, 4> unorms{0x000007ffu, 0x003ff800u, 0xffc00000u, 0u};
    constexpr std::array<std::uint32_t, 4> tens{0x00000003u, 0x00000ffcu, 0x003ff000u, 0xffc00000u};
    Require(AlphaPacked(packing) || packing == ShaderRecompiler::ColorExportPacking::Float11_11_10 || packing == ShaderRecompiler::ColorExportPacking::Unorm10_11_11 || packing == ShaderRecompiler::ColorExportPacking::Unorm10_11_11Truncated, "a write mask of a packed color target that is not 4_4_4_4 unorm, 10_10_10_2 unorm, 11_11_10 float or 10_11_11 unorm");
    const auto& fields = NibblePacked(packing) ? nibbles : packing == ShaderRecompiler::ColorExportPacking::Unorm10_10_10_2 ? tens : packing == ShaderRecompiler::ColorExportPacking::Float11_11_10 ? floats : unorms;
    std::uint32_t mask = 0;
    for (std::uint32_t component = 0; component < 4; ++component) {
        if (((exportedMask >> ((componentMapping >> (2u * component)) & 3u)) & 1u) != 0) mask |= fields[component];
    }
    return mask;
}

std::uint32_t PackedBlendControl(std::uint32_t blendControl) {
    return PackedBlendControl(ShaderRecompiler::ColorExportPacking::Float11_11_10, blendControl);
}

std::uint32_t PackedBlendControl(ShaderRecompiler::ColorExportPacking packing, std::uint32_t blendControl) {
    const auto target = [&] { return std::string(packing == ShaderRecompiler::ColorExportPacking::Float11_11_10 ? "an " : "a ") + PackedColorTargetName(packing) + " color target"; };
    const auto source = blendControl & 0x1fu;
    const auto combine = (blendControl >> 5u) & 7u;
    const auto destination = (blendControl >> 8u) & 0x1fu;
    const auto detail = [&] {
        char text[96];
        std::snprintf(text, sizeof(text), " (CB_BLEND_CONTROL 0x%08x)", blendControl);
        return std::string(text);
    };
    if (combine > 4u) Require(false, "blending into " + target() + " with an unknown combine function is not implemented" + detail());
    const auto factor = [&](std::uint32_t value) {
        if (value >= 15u && value <= 18u) Require(false, "dual-source blending into " + target() + " is not implemented" + detail());
        if (value == 13u || value == 14u || value == 19u || value == 20u) Require(false, "blending into " + target() + " with a constant color factor is not implemented" + detail());
        if (value > 10u) Require(false, "blending into " + target() + " with an unknown blend factor is not implemented" + detail());
    };
    factor(source);
    factor(destination);
    return 0x40000000u | (destination << 8u) | (combine << 5u) | source;
}

ColorTarget StagedMergeTarget(const ColorTarget& staged) {
    Require(staged.staged, "only a staged color target has a merge target");
    auto target = staged;
    target.format = staged.stagedFormat;
    target.staged = false;
    target.stagedMask = 0;
    target.stagedFormat = VK_FORMAT_UNDEFINED;
    target.partialWriteMask = staged.stagedMask;
    return target;
}

GuestTextureResource TargetMergeSurface(const ColorTarget& color) {
    Require(color.arrayLastSlice == 0u || color.dccAddress == 0u, "a merge into a 2D array color target with DCC keys is not implemented: the merge surface starts at the array, the keys at the viewed slice");
    auto surface = color.arrayLastSlice != 0u ? ArraySurfaceForTarget(color) : SurfaceForTarget(color);
    if (color.samples > 1u) {
        Require(surface.baseAddress == color.surfaceAddress && surface.dimension == TextureDimension::k2D && surface.mipCount == 1u, "a merged multisampled color target does not start at its single-level surface");
        surface.dimension = TextureDimension::k2DMsaa;
        surface.samples = color.samples;
    }
    surface.baseLevel = color.mip;
    surface.lastLevel = color.mip;
    return surface;
}

bool StencilWrites(const State& state) {
    const auto writes = [](const VkStencilOpState& face) { return (face.writeMask & 0xffu) != 0 && (face.failOp != VK_STENCIL_OP_KEEP || face.passOp != VK_STENCIL_OP_KEEP || face.depthFailOp != VK_STENCIL_OP_KEEP); };
    return state.stencilTest && (writes(state.stencilFront) || writes(state.stencilBack));
}

bool DepthStencilWrites(const State& state) {
    if (!state.depth) return false;
    return state.depthWrite || StencilWrites(state);
}

std::uint32_t LateTestMergeSplitTargets(const Registers& context, const State& state, const ShaderRecompiler::ShaderPixelStageInfo& pixel, std::span<const std::uint32_t> capabilities) {
    if (std::ranges::find(capabilities, static_cast<std::uint32_t>(spv::CapabilityFragmentShaderPixelInterlockEXT)) == capabilities.end() || std::ranges::find(capabilities, static_cast<std::uint32_t>(spv::CapabilityStorageImageReadWithoutFormat)) == capabilities.end()) return 0;
    if (const auto renderControl = find(context, 0x000); renderControl != context.end() && (renderControl->second & 1u) != 0) return 0;
    if (!state.pixelKill || state.pixelEarlyZ || !state.depth || !state.depthWrite || StencilWrites(state) || (state.depthCompare != VK_COMPARE_OP_EQUAL && state.depthCompare != VK_COMPARE_OP_LESS_OR_EQUAL && state.depthCompare != VK_COMPARE_OP_GREATER_OR_EQUAL && state.depthCompare != VK_COMPARE_OP_ALWAYS) || state.depthBoundsTest || state.alphaToCoverage) return 0;
    if (pixel.depthExportEnable || pixel.stencilRefExportEnable || pixel.sampleMaskExportEnable || pixel.quadPixelMask != 0xfu || std::ranges::any_of(pixel.quadSampleMask, [](std::uint16_t mask) { return mask != 0xffffu; })) return 0;
    std::uint32_t targets = 0;
    for (const auto& color : state.colors) {
        if (color.partialWriteMask == 0) continue;
        if (targets != 0 || color.samples != 1u || color.slot >= 8u) return 0;
        targets = 0xfu << (color.slot * 4u);
    }
    const auto* recorder = Recorder::Active();
    return recorder != nullptr && recorder->CountsDraw(state.countsSamples) ? 0u : targets;
}

bool DepthStencilTests(const State& state) {
    return state.depth.has_value() && (state.depthTest || state.stencilTest || state.depthBoundsTest);
}

void DropUnwrittenExports(const State& state, ShaderRecompiler::ShaderPixelStageInfo& pixel) {
    if (state.reversedBlend != 0u) std::fill(pixel.targetOutputMode.begin() + 1, pixel.targetOutputMode.end(), std::uint8_t{0});
}

std::vector<ShaderRecompiler::TargetMerge> ExportTargetMerges(const State& state) {
    static_assert(VK_BLEND_FACTOR_ZERO == 0 && VK_BLEND_FACTOR_SRC_ALPHA_SATURATE == 14 && VK_BLEND_OP_ADD == 0 && VK_BLEND_OP_MAX == 4);
    std::vector<ShaderRecompiler::TargetMerge> merges;
    for (const auto& color : state.colors) {
        if (color.partialWriteMask == 0) continue;
        Require(color.exportIndex < 8u && color.samples <= 8u, "a merged color target needs an MRT slot below 8 and at most 8 samples");
        Require(color.gcnBaseSwizzle == 0u, "merging shader output into a PS4 color target with a pipe or bank swizzle in its base address is not implemented");
        Require(std::ranges::none_of(state.colors, [&](const ColorTarget& other) { return &other != &color && other.partialWriteMask != 0 && other.address < color.address + color.bytes && color.address < other.address + other.bytes; }), "two merged color targets of one draw share memory");
        auto& merge = merges.emplace_back();
        Require(color.samples == 1u || state.perSampleShading, "a merged multisampled color target needs per-sample shading");
        merge.target = static_cast<std::uint8_t>(color.exportIndex);
        merge.mask = color.partialWriteMask;
        merge.samples = static_cast<std::uint8_t>(color.samples);
        merge.packing = color.packing;
        merge.blendControl = color.mergeBlend;
        merge.layered = color.arrayLastSlice != 0u;
        merge.firstSlice = merge.layered ? color.arraySlice : 0u;
        merge.lastSlice = merge.layered ? color.arraySlice + color.layers - 1u : 0u;
        merge.descriptor = EncodeTextureResource(TargetMergeSurface(color));
        merge.depthStencilWrites = DepthStencilWrites(state);
        merge.depthStencilTests = DepthStencilTests(state);
        if (!color.UnclampedBlend()) continue;
        const auto& attachment = state.blends.at(color.exportIndex);
        auto& blend = merge.blend;
        blend.enabled = true;
        blend.snorm = SignedNormalizedFormat(color.format);
        blend.floating = color.format == VK_FORMAT_R16G16B16A16_SFLOAT;
        blend.clampSource = color.mergeClampsSource && !blend.floating;
        for (std::uint8_t channel = 0; channel < 4u; ++channel) {
            if (((color.componentMapping >> (2u * channel)) & 3u) == 3u) blend.alphaChannel = channel;
        }
        blend.colorSource = static_cast<std::uint8_t>(attachment.srcColorBlendFactor);
        blend.colorDestination = static_cast<std::uint8_t>(attachment.dstColorBlendFactor);
        blend.colorOperation = static_cast<std::uint8_t>(attachment.colorBlendOp);
        blend.alphaSource = static_cast<std::uint8_t>(attachment.srcAlphaBlendFactor);
        blend.alphaDestination = static_cast<std::uint8_t>(attachment.dstAlphaBlendFactor);
        blend.alphaOperation = static_cast<std::uint8_t>(attachment.alphaBlendOp);
        blend.writeMask = static_cast<std::uint8_t>(attachment.colorWriteMask & 0xfu);
        for (std::size_t i = 0; i < 4; ++i) blend.constants[i] = std::bit_cast<std::uint32_t>(state.blendConstants[i]);
    }
    return merges;
}

bool PartialSampleMask(const State& state) {
    const auto full = (1u << state.samples) - 1u;
    return std::ranges::any_of(state.quadSampleMask, [&](std::uint16_t mask) { return (mask & full) != full; });
}

bool UniformSampleMask(const State& state) {
    const auto full = (1u << state.samples) - 1u;
    return std::ranges::all_of(state.quadSampleMask, [&](std::uint16_t mask) { return (mask & full) == (state.quadSampleMask[0] & full); });
}

VkSampleMask HostSampleMask(const State& state) {
    const auto full = (1u << state.samples) - 1u;
    return UniformSampleMask(state) ? state.quadSampleMask[0] & full : full;
}

std::uint8_t QuadPixelMask(const State& state) {
    if (!PartialSampleMask(state) || UniformSampleMask(state)) return 0xfu;
    const auto full = (1u << state.samples) - 1u;
    std::uint8_t pixels = 0;
    for (std::uint32_t pixel = 0; pixel < state.quadSampleMask.size(); ++pixel) {
        if ((state.quadSampleMask[pixel] & full) != 0u) pixels = static_cast<std::uint8_t>(pixels | (1u << pixel));
    }
    return pixels;
}

std::array<std::uint16_t, 4> QuadSampleMasks(const State& state) {
    std::array<std::uint16_t, 4> masks{0xffffu, 0xffffu, 0xffffu, 0xffffu};
    if (!PartialSampleMask(state) || UniformSampleMask(state)) return masks;
    const auto full = (1u << state.samples) - 1u;
    if (std::ranges::all_of(state.quadSampleMask, [&](std::uint16_t mask) { return (mask & full) == 0u || (mask & full) == full; })) return masks;
    for (std::size_t pixel = 0; pixel < masks.size(); ++pixel) {
        const auto mask = state.quadSampleMask[pixel] & full;
        masks[pixel] = static_cast<std::uint16_t>(mask == full ? 0xffffu : mask);
    }
    return masks;
}

ShaderRecompiler::RasterPrimitive RasterPrimitiveOf(const State& state) {
    if (state.rectList) return ShaderRecompiler::RasterPrimitive::Rectangle;
    if (state.stages.mesh.has_value() && state.stages.mesh->outputPrimitiveSize == 1u) return ShaderRecompiler::RasterPrimitive::Point;
    if (state.stages.mesh.has_value() && state.stages.mesh->outputPrimitiveSize == 2u) return ShaderRecompiler::RasterPrimitive::Line;
    if (state.stages.tessellationGeometry.has_value() && state.stages.tessellationGeometry->outputPrimitiveSize == 1u) return ShaderRecompiler::RasterPrimitive::Point;
    if (state.stages.tessellationGeometry.has_value() && state.stages.tessellationGeometry->outputPrimitiveSize == 2u) return ShaderRecompiler::RasterPrimitive::Line;
    if (state.stages.mesh.has_value() || state.stages.tessellation.has_value()) return ShaderRecompiler::RasterPrimitive::Triangle;
    switch (state.topology) {
        case VK_PRIMITIVE_TOPOLOGY_POINT_LIST: return ShaderRecompiler::RasterPrimitive::Point;
        case VK_PRIMITIVE_TOPOLOGY_LINE_LIST:
        case VK_PRIMITIVE_TOPOLOGY_LINE_STRIP: return ShaderRecompiler::RasterPrimitive::Line;
        default: return ShaderRecompiler::RasterPrimitive::Triangle;
    }
}

bool DrawsLinePrimitives(const State& state) {
    return RasterPrimitiveOf(state) == ShaderRecompiler::RasterPrimitive::Line;
}

State TessellationCapturePass(const State& state) {
    auto pass = state;
    pass.stages.path = ShaderPath::Tessellation;
    pass.stages.tessellationGeometry.reset();
    pass.rasterizerDiscard = true;
    pass.lineWidth = 1.0f;
    return pass;
}

std::array<std::uint8_t, 8> ExportMappings(const State& state) {
    std::array<std::uint8_t, 8> mappings{};
    mappings.fill(0xe4u);
    for (const auto& color : state.colors) {
        if (color.exportIndex < mappings.size()) mappings[color.exportIndex] = color.componentMapping;
    }
    if (state.dualSourceBlend) mappings[1] = mappings[0];
    return mappings;
}

std::size_t CmaskBytes(std::uint32_t width, std::uint32_t height) {
    return CmaskLayout(width, height).Bytes();
}

std::uint32_t ColorWriteMask(const Registers& context) {
    auto mask = read(context, 0x8e) & read(context, 0x8f);
    for (std::uint32_t slot = 0; slot < 8; ++slot) {
        const auto channels = 0xfu << (slot * 4u);
        if ((mask & channels) == 0) continue;
        const auto info = find(context, 0x31c + slot * 0xfu);
        if (info != context.end() && ((info->second >> 2u) & 0x1fu) == 0) mask &= ~channels;
    }
    return mask;
}

namespace {

std::uint32_t GuestFormatFor(VkFormat format, std::uint32_t elementBytes) {
    if (const auto guest = FindGuestColorTargetFormat(format, elementBytes)) return *guest;
    throw std::runtime_error("AGC graphics: no guest texture format matches the color buffer format " + std::to_string(static_cast<int>(format)));
}

}

VkFormat ColorTargetDccClearFormat(const ColorTarget& color) {
    return NibblePacked(color.packing) ? VK_FORMAT_R4G4B4A4_UNORM_PACK16 : color.format;
}

GuestTextureResource SurfaceForTarget(const ColorTarget& color) {
    static const bool residentLinear = std::getenv("APS5_NO_RESIDENT_LINEAR") == nullptr;
    Require((residentLinear && color.tileMode == ColorTileMode::Linear) || !ColorTileModeIsLinear(color.tileMode), "linear color targets are not resident");
    const bool chain = color.mipCount > 1;
    GuestTextureResource surface{};
    surface.baseAddress = chain ? color.surfaceAddress : color.address;
    surface.pipeBankXor = color.pipeBankXor;
    surface.width = chain ? color.surfaceExtent.width : color.extent.width;
    surface.height = chain ? color.surfaceExtent.height : color.extent.height;
    surface.depthOrLastArray = color.depth - 1u;
    surface.baseArray = 0;
    surface.mipCount = color.mipCount;
    surface.baseLevel = 0;
    surface.lastLevel = color.mipCount - 1;
    surface.tileMode = ColorTextureTileMode(color.tileMode);
    surface.dimension = color.volume || color.depth > 1 ? TextureDimension::k3D : TextureDimension::k2D;
    surface.format = GuestFormatFor(color.format, color.elementBytes);
    surface.dstSelX = 4;
    surface.dstSelY = 5;
    surface.dstSelZ = 6;
    surface.dstSelW = 7;
    surface.dccAddress = color.chainDccAddress != 0 ? color.chainDccAddress : color.dccAddress;
    surface.dccAlphaOnMsb = color.dccAlphaOnMsb;
    surface.dccPipeAligned = color.dccPipeAligned;
    if (ColorTileModeIsGcn(color.tileMode)) surface.gcnPitch = surface.width;
    return surface;
}
DecodedColorFormat DecodeColorFormat(std::uint32_t format, std::uint32_t number, std::uint32_t swap) {
    auto decoded = DecodeColorFormatRaw(format, number, swap);
    if (number == 4u && decoded.packing == ShaderRecompiler::ColorExportPacking::None) decoded.packing = ShaderRecompiler::ColorExportPacking::Uint;
    if (number == 5u && decoded.packing == ShaderRecompiler::ColorExportPacking::None) decoded.packing = ShaderRecompiler::ColorExportPacking::Sint;
    return decoded;
}


ColorTarget DecodeGcnColorBuffer(const Registers& cx, std::uint32_t slot) {
    const auto stride = slot * 0xfu;
    ColorTarget color{};
    color.slot = slot;
    const auto info = read(cx, 0x31c + stride);
    color.fmaskCompression = (info & 0x4000u) != 0u;
    const auto number = (info >> 8u) & 7u;
    const auto swap = (info >> 11u) & 3u;
    const auto decoded = DecodeColorFormat((info >> 2u) & 0x1fu, number, swap);
    const auto attrib = read(cx, 0x31d + stride);
    color.coverageSamples = 1u << ((attrib >> 12u) & 7u);
    Require(color.coverageSamples <= 8u, "GCN color targets with more than eight samples are not implemented");
    const auto fragments = 1u << ((attrib >> 15u) & 3u);
    Require(fragments <= color.coverageSamples, "GCN color targets with more fragments than samples are not implemented");
    color.samples = fragments == 1u ? 1u : color.coverageSamples;
    if (fragments > 1u && fragments < color.coverageSamples) color.eqaaFragments = fragments;
    Require((info & 0x3u) == 0, "endian-swapped GCN color targets are not implemented");
    const bool linearGeneral = (info & 0x80u) != 0;
    Require(!linearGeneral || color.coverageSamples == 1u, "multisampled linear-general GCN color targets are not implemented");
    Require((info & 0x8000u) != 0 || number == 7 || number == 4 || number == 5, "unclamped normalized color is unsupported");
    const auto view = read(cx, 0x31b + stride);
    Require(!linearGeneral || (view & 0x700u) == 0, "a linear-general GCN color view with SLICE_START bits above its low address byte is not implemented");
    const auto slice = linearGeneral ? 0u : view & 0x7ffu;
    const auto lastSlice = (view >> 13u) & 0x7ffu;
    Require(lastSlice >= slice, "the color view ends before its first slice");
    const auto exports = find(cx, 0x207);
    const bool layered = lastSlice != slice && exports != cx.end() && (exports->second & (1u << 18u)) != 0;
    Require(!layered || color.coverageSamples == 1u, "GCN layered rendering into several slices of a multisampled color array through the vertex render target index is not implemented");
    const auto pitch = ((read(cx, 0x319 + stride) & 0x7ffu) + 1u) * 8u;
    const auto sliceElements = ((read(cx, 0x31a + stride) & 0x3fffffu) + 1u) * 64u;
    color.extent = {pitch, sliceElements / pitch};
    color.surfaceExtent = color.extent;
    color.elementBytes = decoded.elementBytes;
    if (linearGeneral) color.tileMode = ColorTileMode::GcnLinearGeneral;
    else switch (attrib & 0x1fu) {
        case 8u: color.tileMode = ColorTileMode::GcnLinear; break;
        case 5u: case 13u: color.tileMode = ColorTileMode::GcnThin1D; break;
        case 9u: color.tileMode = ColorTileMode::GcnDisplay1D; break;
        case 10u: color.tileMode = ColorTileMode::GcnDisplay2D; break;
        case 14u: color.tileMode = ColorTileMode::GcnThin2D; break;
        case 11u: color.tileMode = ColorTileMode::GcnDisplayPrt; break;
        case 12u: color.tileMode = ColorTileMode::GcnDisplay2DPrt; break;
        case 16u: color.tileMode = ColorTileMode::GcnThinPrt; break;
        case 17u: color.tileMode = ColorTileMode::GcnThin2DPrt; break;
        case 19u: color.tileMode = ColorTileMode::GcnThick1D; break;
        default: throw std::runtime_error("AGC graphics: PS4 color target tile mode index " + std::to_string(attrib & 0x1fu) + " is not implemented");
    }
    const bool thick = color.tileMode == ColorTileMode::GcnThick1D;
    Require(!thick || (color.coverageSamples == 1u && fragments == 1u), "a multisampled PS4 thick color target is not implemented");
    Require(!thick || slice == 0u, "a PS4 thick color view that starts past slice 0 is not implemented");
    Require(!thick || (info & 0x6000u) == 0u, "a fast-cleared or compressed PS4 thick color target (CMASK or FMASK) is not implemented");
    const bool macroTiled = IsGcnMacroTiled(ColorTextureTileMode(color.tileMode));
    Require(slice == 0 || !macroTiled || color.samples == 1u, "GCN multisampled color views of a later slice of a 2D-tiled array are not implemented");
    auto base = static_cast<std::uint64_t>(read(cx, 0x318 + stride)) << 8u;
    if (macroTiled) {
        const auto geometry = GcnTiling(ColorTextureTileMode(color.tileMode), color.elementBytes);
        color.gcnBaseSwizzle = GcnBaseSwizzle(geometry, base);
        Require(color.gcnBaseSwizzle == 0u || color.samples == 1u, "a multisampled PS4 color target with a pipe or bank swizzle in its base address is not implemented");
        base -= color.gcnBaseSwizzle;
        color.pipeBankXor = GcnLayerBankXor(geometry, slice, color.gcnBaseSwizzle);
    }
    color.mipCount = 1;
    const ColorTargetLayout layout(color.extent.width, color.extent.height, color.tileMode, color.elementBytes, color.pipeBankXor);
    Require(layout.Bytes() == static_cast<std::size_t>(pitch) * color.extent.height * color.elementBytes, "PS4 color target pitch or slice is not padded the way its tile mode pads them");
    color.surfaceAddress = base + (linearGeneral ? view & 0xffu : static_cast<std::uint64_t>(slice) * layout.Bytes() * fragments);
    color.address = color.surfaceAddress;
    color.bytes = layout.Bytes();
    if (layered && !thick) {
        color.arrayAddress = base;
        color.arraySlice = slice;
        color.arrayLastSlice = lastSlice;
        color.layers = lastSlice + 1u - slice;
    }
    color.format = decoded.format;
    color.componentMapping = decoded.componentMapping;
    color.packing = decoded.packing;
    ApplyRoundMode(color, info);
    if (thick) {
        color.volume = true;
        color.depth = lastSlice + 1u;
        color.layers = layered ? color.depth : 1u;
        color.bytes = SurfaceGuestBytes(SurfaceForTarget(color));
    }
    for (std::uint32_t word = 0; word < 2; ++word) {
        const auto clear = find(cx, 0x323 + word + stride);
        color.clearWords[word] = clear == cx.end() ? 0u : clear->second;
    }
    if ((info & 0x2000u) != 0 || (color.samples > 1u && (info & 0x4000u) != 0)) {
        color.cmaskAddress = static_cast<std::uint64_t>(read(cx, 0x31f + stride)) << 8u;
        Require(color.cmaskAddress != 0, "a GCN color target with fast clear or FMASK compression has no CMASK address");
        color.cmaskBytes = (static_cast<std::size_t>(read(cx, 0x320 + stride) & 0x3fffu) + 1u) * 128u;
        color.cmaskAddress += static_cast<std::uint64_t>(slice) * color.cmaskBytes;
        color.cmaskFastClear = (info & 0x2000u) != 0;
        color.cmaskLinear = (info & 0x80000u) != 0;
    }
    if (fragments < color.coverageSamples && (info & 0x4000u) != 0) {
        color.fmaskAddress = static_cast<std::uint64_t>(read(cx, 0x321 + stride)) << 8u;
        Require(color.fmaskAddress != 0, "a compressed GCN color target with fewer fragments than samples has no FMASK address");
        const auto fmaskBitsPerPixel = fragments * (fragments == 1u ? 8u : color.coverageSamples);
        color.gcnFmaskBytes = ((read(cx, 0x322 + stride) & 0x3fffffu) + 1u) * 8u * fmaskBitsPerPixel;
        color.fmaskAddress += static_cast<std::uint64_t>(slice) * color.gcnFmaskBytes;
    }
    Require(color.eqaaFragments == 0 || color.fmaskAddress != 0, "GCN color targets with fewer fragments than samples (EQAA) are supported only with FMASK (CB_COLOR_INFO COMPRESSION and a CB_COLOR_FMASK base)");
    GuestMemory::CheckRange(reinterpret_cast<const void*>(color.address), color.bytes, layout.Alignment(), true);
    return color;
}

std::uint32_t ColorSliceXor(const ColorTarget& color, std::uint32_t slice) {
    const auto* equation = FindTextureSwizzleEquation(static_cast<std::uint32_t>(color.tileMode), color.elementBytes);
    Require(equation != nullptr, "a sliced color target has no swizzle equation");
    return SwizzleSliceXor(*equation, slice);
}

std::uint64_t ColorSliceBytes(const ColorTarget& color) {
    if (color.samples > 1u) return MultisampledColorBytes(color);
    if (ColorTileModeIsGcn(color.tileMode)) return color.bytes;
    return ComputeSurfaceSize(ComputeElementMipLayout(ColorTextureTileMode(color.tileMode), color.elementBytes, color.surfaceExtent.width, color.surfaceExtent.height, color.mipCount), 1);
}

GuestTextureResource ArraySurfaceForTarget(const ColorTarget& color) {
    Require(color.arrayLastSlice != 0, "the color target is not a view of a 2D array");
    auto surface = SurfaceForTarget(color);
    surface.baseAddress = color.arrayAddress;
    surface.width = color.surfaceExtent.width;
    surface.height = color.surfaceExtent.height;
    surface.depthOrLastArray = color.arrayLastSlice;
    surface.dimension = TextureDimension::k2DArray;
    if (ColorTileModeIsGcn(color.tileMode)) surface.pipeBankXor = color.gcnBaseSwizzle;
    return surface;
}

ColorTarget DecodeColorBuffer(const Registers& cx, std::uint32_t slot, bool allowMultisampleDcc) {
    if (ShaderRecompiler::GcnGuestShaders()) return DecodeGcnColorBuffer(cx, slot);
    const auto stride = slot * 0xfu;
    ColorTarget color{};
    color.slot = slot;
    const auto info = read(cx, 0x31c + stride);
    color.fmaskCompression = (info & 0x4000u) != 0u;
    const auto number = (info >> 8u) & 7u;
    const auto swap = (info >> 11u) & 3u;
    APS5_LOG_OUT_DEBUG("Color %u info=0x%x number=%u swap=%u", slot, info, number, swap);
    const auto format = (info >> 2u) & 0x1fu;
    const auto decoded = DecodeColorFormat(format, number, swap);
    const auto attrib = read(cx, 0x31d + stride);
    zero(cx, 0x31d + stride, ~0x3f000u, "color destination alpha override or other CB_COLOR_ATTRIB modes");
    color.coverageSamples = 1u << ((attrib >> 12u) & 7u);
    Require(color.coverageSamples <= 8u, "color targets with more than eight samples are unsupported");
    const auto fragments = 1u << ((attrib >> 15u) & 3u);
    Require(fragments <= color.coverageSamples, "color targets with more fragments than samples are unsupported");
    if (storedFragmentsOf(cx, slot).stored != 0) color.coverageSamples = fragments;
    color.samples = fragments == 1u ? 1u : color.coverageSamples;
    if (fragments > 1u && fragments < color.coverageSamples) color.eqaaFragments = fragments;
    const auto multisampleInfo = color.coverageSamples > 1 ? 0x0c006000u : 0u;
    // ROUND_MODE (bit 18) only affects unorm rounding and packed float truncation. With DCC_ENABLE (bit 28) the target is written
    if ((info & ~(0x00039f7cu | 0x00040000u | 0x10000000u | 0x00002000u | multisampleInfo)) != 0) throw std::runtime_error("AGC graphics: color compression, DCC, endian conversion, nonstandard rounding or color optimization is unsupported (CB_COLOR_INFO 0x" + [&] { char text[16]; std::snprintf(text, sizeof(text), "%08x", info); return std::string(text); }() + ")");
    Require((info & 0x8000u) != 0 || number <= 1u || number == 7 || number == 4 || number == 5, "unclamped normalized color is unsupported");
    const auto view = read(cx, 0x31b + stride);
    Require((view & ~0x3fffffffu) == 0, "reserved CB_COLOR_VIEW bits are set");
    const auto slice = view & 0x1fffu;
    const auto lastSlice = (view >> 13u) & 0x1fffu;
    Require(lastSlice >= slice, "the color view ends before its first slice");
    const auto viewMip = (view >> 26u) & 0xfu;
    const auto attrib2 = read(cx, 0x3b0 + slot);
    const auto maxMip = attrib2 >> 28u;
    Require(color.samples == 1 || maxMip == 0, "multisampled color mips are unsupported");
    Require(viewMip <= maxMip, "color view mip exceeds the surface");
    const auto attrib3 = read(cx, 0x3b8 + slot);
    color.tileMode = DecodeColorTileMode(attrib3);
    const bool volume = ((attrib3 >> 24u) & 3u) == 2u;
    color.volume = volume;
    Require(((attrib3 >> 24u) & 3u) != 0u || (attrib2 & 0x3fffu) == 0u, "1D color targets taller than one row are unsupported");
    if (volume) {
        Require(maxMip == 0 || (info & 0x10000000u) == 0, "DCC of mipmapped 3D color targets is unsupported");
        Require(maxMip == 0 || (info & 0x2000u) == 0, "CMASK fast clears of mipmapped 3D color targets are unsupported");
        color.depth = (attrib3 & 0x1fffu) + 1u;
        const auto viewDepth = std::max(color.depth >> viewMip, 1u);
        Require(slice < viewDepth && lastSlice >= slice, "the color view slices are outside the 3D surface");
        color.depthSlice = slice;
        color.layers = std::min(lastSlice + 1u, viewDepth) - slice;
    } else if ((attrib3 & 0x1fffu) != 0) {
        Require(lastSlice <= (attrib3 & 0x1fffu), "the color view slice is beyond the array surface");
        color.arrayLastSlice = attrib3 & 0x1fffu;
        color.arraySlice = slice;
    }
    if (!volume && lastSlice != slice) {
        const auto exports = find(cx, 0x207);
        if (exports != cx.end() && (exports->second & (1u << 18u)) != 0) {
            if (color.arrayLastSlice == 0) {
                color.arrayLastSlice = lastSlice;
                color.arraySlice = slice;
            }
            color.layers = lastSlice + 1u - slice;
        }
    }
    color.extent = {((attrib2 >> 14u) & 0x3fffu) + 1u, (attrib2 & 0x3fffu) + 1u};
    color.elementBytes = decoded.elementBytes;
    std::uint64_t mipOffset = 0;
    color.surfaceExtent = color.extent;
    color.mipCount = maxMip + 1u;
    color.mip = viewMip;
    std::uint32_t firstTailLevel = maxMip + 1u;
    if (maxMip != 0) {
        const auto mips = [&] {
            if (!volume) return ComputeElementMipLayout(ColorTextureTileMode(color.tileMode), color.elementBytes, color.extent.width, color.extent.height, maxMip + 1u);
            GuestTextureResource surface{};
            surface.width = color.extent.width;
            surface.height = color.extent.height;
            surface.depthOrLastArray = color.depth - 1u;
            surface.mipCount = maxMip + 1u;
            surface.tileMode = ColorTextureTileMode(color.tileMode);
            surface.dimension = TextureDimension::k3D;
            surface.format = GuestFormatFor(decoded.format, color.elementBytes);
            return DescribeSurface(surface).mips;
        }();
        const auto& mip = mips.at(viewMip);
        mipOffset = mip.tiledOffset;
        color.mipTail = mip.tail;
        color.extent = {mip.width, mip.height};
        for (std::uint32_t level = 0; level < mips.size(); ++level) {
            if (mips[level].tail) {
                firstTailLevel = level;
                break;
            }
        }
    }
    const ColorTargetLayout colorLayout(color.extent.width, color.extent.height, color.tileMode, color.elementBytes);
    const auto high = read(cx, 0x390 + slot);
    Require((high & ~0xffu) == 0, "invalid color address extension");
    color.surfaceAddress = (static_cast<std::uint64_t>(high) << 40u) | (static_cast<std::uint64_t>(read(cx, 0x318 + stride)) << 8u);
    if (ColorTileModeIsXor(color.tileMode)) {
        color.pipeBankXor = static_cast<std::uint32_t>(color.surfaceAddress & (ColorTileModeBlockBytes(color.tileMode) - 1u));
        color.surfaceAddress -= color.pipeBankXor;
    }
    Require(color.tileMode != ColorTileMode::D64KBX || (color.pipeBankXor & ~0xcf00u) == 0, "unsupported display color pipe/bank XOR column bits");
    color.arrayAddress = color.arrayLastSlice != 0 ? color.surfaceAddress : 0;
    std::uint64_t sliceBytes = 0;
    if (slice != 0 && !volume) {
        sliceBytes = ColorSliceBytes(color);
        Require(sliceBytes != 0u, "a later slice of a multisampled color array in a tile mode without a known slice size is not implemented");
        color.surfaceAddress += slice * sliceBytes;
        if (color.arrayLastSlice == 0 && ColorTileModeIsXor(color.tileMode)) color.pipeBankXor ^= ColorSliceXor(color, slice);
    }
    color.address = color.surfaceAddress + mipOffset;
    color.bytes = colorLayout.Bytes();
    GuestMemory::CheckRange(reinterpret_cast<const void*>(color.address), color.bytes, colorLayout.Alignment(), true);
    color.format = decoded.format;
    color.componentMapping = decoded.componentMapping;
    color.packing = decoded.packing;
    if (WordPacked(color.packing) && (info & 0x10000000u) != 0 && (color.packing != ShaderRecompiler::ColorExportPacking::Unorm4_4_4_4 || color.samples > 1u || color.mipCount > 1u)) {
        char detail[192];
        std::snprintf(detail, sizeof(detail), " (CB_COLOR_INFO 0x%08x, CB_COLOR_ATTRIB 0x%08x, CB_COLOR_ATTRIB3 0x%08x, %ux%u, %u mips, %u samples)", info, attrib, attrib3, color.surfaceExtent.width, color.surfaceExtent.height, color.mipCount, color.samples);
        const char* kind = color.packing != ShaderRecompiler::ColorExportPacking::Unorm4_4_4_4 ? "" : color.samples > 1u ? "multisampled " : "mipmapped ";
        throw std::runtime_error("AGC graphics: DCC-compressed " + std::string(kind) + PackedColorTargetName(color.packing) + " color targets are unsupported" + detail);
    }
    if (WordPacked(color.packing) && (info & 0x10000000u) != 0) {
        static bool reported = false;
        if (!reported) {
            reported = true;
            std::fprintf(stderr, "[gpu] first DCC %s color target 0x%llx: CB_COLOR_INFO 0x%08x, CB_COLOR_ATTRIB 0x%08x, CB_COLOR_ATTRIB3 0x%08x, %ux%u, %u mips, view mip %u, slices %u-%u\n", PackedColorTargetName(color.packing), static_cast<unsigned long long>(color.address), info, attrib, attrib3, color.surfaceExtent.width, color.surfaceExtent.height, color.mipCount, viewMip, slice, lastSlice);
        }
    }
    ApplyRoundMode(color, info);
    for (std::uint32_t word = 0; word < 2; ++word) {
        const auto clear = find(cx, 0x323 + word + stride);
        color.clearWords[word] = clear == cx.end() ? 0u : clear->second;
    }
    if (((info & 0x2000u) != 0 || (color.samples > 1 && (info & 0x4000u) != 0)) && (color.samples > 1 || viewMip == 0)) {
        Require(color.samples > 1 || !volume, "CMASK fast clears of a 3D color target are unsupported");
        Require(((attrib3 >> 19u) & 0x1fu) == 0x18u && (attrib3 & 0x4000000u) != 0, "CMASK fast clears need pipe-aligned SW_64KB_Z_X metadata (CB_COLOR_ATTRIB3 FMASK_SW_MODE 24, CMASK_PIPE_ALIGNED)");
        if (color.samples == 1) {
            Require(color.elementBytes <= 8, "CMASK fast clears of texels over 64 bits are unsupported");
            if (maxMip != 0) Require(color.elementBytes > 2, "CMASK fast clears of mipmapped color targets with 8 or 16 bpp are unsupported");
            if (maxMip != 0 && (slice != 0 || color.arrayLastSlice != 0)) {
                Require((info & 0x10000000u) == 0, "CMASK fast clears of a slice or array of a mipmapped DCC color target are unsupported");
                Require(((attrib3 >> 24u) & 3u) == 1u, "CMASK fast clears of a slice or array of a mipmapped 1D color target are unsupported");
                Require(!color.mipTail, "CMASK fast clears of a slice or array of a mipmapped color target whose mip 0 is in the packed mip tail are unsupported");
                Require(color.layers == 1, "CMASK fast clears of a layered view of a mipmapped color target are unsupported");
            }
        }
        const auto cmaskHigh = find(cx, 0x398 + slot);
        const auto cmask = ((cmaskHigh == cx.end() ? 0ull : static_cast<std::uint64_t>(cmaskHigh->second & 0xffu)) << 40u) | (static_cast<std::uint64_t>(read(cx, 0x31f + stride)) << 8u);
        Require((info & 0x2000u) == 0 || cmask != 0, "CMASK fast clears without a CMASK address are unsupported");
        if (cmask != 0) {
            std::size_t precedingBlocks = 0;
            std::size_t totalBlocks = static_cast<std::size_t>((color.surfaceExtent.width + 1023u) / 1024u) * ((color.surfaceExtent.height + 511u) / 512u);
            if (maxMip != 0) {
                if (firstTailLevel > 0) {
                    precedingBlocks = firstTailLevel < color.mipCount ? 1u : 0u;
                    for (auto level = firstTailLevel; level-- > 1u;) {
                        const auto w = std::max((color.surfaceExtent.width + (1u << level) - 1u) >> level, 1u);
                        const auto h = std::max((color.surfaceExtent.height + (1u << level) - 1u) >> level, 1u);
                        precedingBlocks += static_cast<std::size_t>((w + 1023u) / 1024u) * ((h + 511u) / 512u);
                    }
                    totalBlocks += precedingBlocks;
                } else {
                    totalBlocks = 1u;
                }
            }
            const auto cmaskMip0Offset = precedingBlocks * CmaskLayout::Alignment;
            const auto totalCmaskBytes = totalBlocks * CmaskLayout::Alignment;
            const std::uint64_t cmaskSliceOffset = color.samples == 1 ? static_cast<std::uint64_t>(slice) * totalCmaskBytes : 0u;
            color.cmaskAddress = cmask + cmaskSliceOffset + cmaskMip0Offset;
            color.cmaskBytes = CmaskBytes(color.extent.width, color.extent.height);
            color.cmaskSlice = color.samples == 1 ? slice : 0u;
            color.cmaskSliceBytes = totalCmaskBytes;
            if (color.samples == 1) GuestMemory::CheckRange(reinterpret_cast<const void*>(cmask + cmaskSliceOffset), static_cast<std::size_t>(totalCmaskBytes) * color.layers, CmaskLayout::Alignment, true);
        }
        color.cmaskFastClear = (info & 0x2000u) != 0;
        if (const auto fmask = find(cx, 0x321 + stride); color.samples > 1u && fmask != cx.end()) {
            const auto high = find(cx, 0x3a0 + slot);
            const auto fmaskHigh = high == cx.end() ? 0u : high->second;
            Require((fmaskHigh & ~0xffu) == 0u, "invalid FMASK address extension");
            const auto address = (static_cast<std::uint64_t>(fmaskHigh) << 40u) | (static_cast<std::uint64_t>(fmask->second) << 8u);
            color.fmaskPipeBankXor = static_cast<std::uint32_t>(address & 0xffffu);
            color.fmaskAddress = address - color.fmaskPipeBankXor;
        }
    }
    Require(color.eqaaFragments == 0 || ((info & 0x4000u) != 0 && color.fmaskAddress != 0 && (info & 0x10000000u) == 0), "color targets with fewer fragments than samples (EQAA) are supported only with FMASK (CB_COLOR_INFO COMPRESSION and an FMASK base) and without DCC, or without COMPRESSION, FAST_CLEAR and DCC");
    if (color.coverageSamples > color.samples && (info & 0x4000u) != 0) {
        const auto fmaskHigh = find(cx, 0x3a0 + slot);
        color.fmaskAddress = (((fmaskHigh == cx.end() ? 0ull : static_cast<std::uint64_t>(fmaskHigh->second & 0xffu)) << 40u) | (static_cast<std::uint64_t>(read(cx, 0x321 + stride)) << 8u)) & ~0xffffull;
        Require(color.fmaskAddress != 0, "a compressed one-fragment color target without an FMASK address is unsupported");
    }
    if ((info & 0x10000000u) != 0) {
        const auto dccHigh = find(cx, 0x3a8 + slot);
        const auto dccBase = ((dccHigh == cx.end() ? 0ull : static_cast<std::uint64_t>(dccHigh->second & 0xffu)) << 40u) | (static_cast<std::uint64_t>(read(cx, 0x325 + stride)) << 8u);
        if (maxMip == 0) {
            color.dccAddress = dccBase;
            color.dccAlphaOnMsb = DccAlphaOnMsb(ColorTargetDccClearFormat(color), swap);
            color.dccPipeAligned = ((attrib3 >> 30u) & 1u) != 0;
            if (sliceBytes != 0) color.dccAddress += slice * (color.dccPipeAligned ? DccKeyCount(ColorTextureTileMode(color.tileMode), color.elementBytes, color.surfaceExtent.width, color.surfaceExtent.height, sliceBytes) : DccKeyBytes(sliceBytes));
            if (color.samples > 1) {
                if (!allowMultisampleDcc) Require(color.tileMode == ColorTileMode::RenderTarget && color.dccAddress != 0 && color.dccPipeAligned && !volume && color.arrayLastSlice == 0 && slice == 0, "multisampled DCC targets require pipe-aligned single-layer SW_64KB_R_X");
                color.dccControl = read(cx, 0x31e + stride);
                if (!allowMultisampleDcc) Require((color.dccControl & 0x3ff80u) == 0, "multisampled DCC color transforms or lossy modes are not implemented");
            }
        } else if (!volume && color.arrayLastSlice == 0 && slice == 0) {
            color.chainDccAddress = dccBase;
            color.dccAlphaOnMsb = DccAlphaOnMsb(ColorTargetDccClearFormat(color), swap);
            color.dccPipeAligned = ((attrib3 >> 30u) & 1u) != 0;
            if (color.dccPipeAligned && ColorTextureTileMode(color.tileMode) == TextureTileMode::kR64KBX && !RuntimeSwitches::Set(RuntimeSwitch::NoDccMipFastClear)) {
                if (const auto offset = DccMipKeyOffset(color.surfaceExtent.width, color.surfaceExtent.height, color.elementBytes, color.mipCount, std::min(firstTailLevel, color.mipCount), color.mip)) color.dccAddress = dccBase + *offset;
            }
        } else {
            if (NoteResultWarning(ResultWarning::MipDccKeysIgnored) == 0) {
                std::fprintf(stderr, "[gpu] DCC keys of mipmapped array and 3D color targets are ignored\n");
            }
        }
    }
    if (volume && color.tileMode != ColorTileMode::Linear) {
        color.bytes = SurfaceGuestBytes(SurfaceForTarget(color));
        GuestMemory::CheckRange(reinterpret_cast<const void*>(color.surfaceAddress), color.bytes, colorLayout.Alignment(), true);
    }
    return color;
}

namespace {

bool drawCovers(const Registers& cx, VkExtent2D extent, const ColorTarget* gcnTarget = nullptr) {
    const auto viewportControl = read(cx, 0x206);
    if (viewportControl != 0x43fu && viewportControl != 0u) throw std::runtime_error(vteMessage(viewportControl));
    const auto xs = std::fabs(readFloat(cx, 0x10f));
    const auto xo = readFloat(cx, 0x110);
    const auto ys = std::fabs(readFloat(cx, 0x111));
    const auto yo = readFloat(cx, 0x112);
    VkRect2D covered{{0, 0}, {0x7fffu, 0x7fffu}};
    intersect(covered, cx, 0xc, true);
    intersect(covered, cx, 0x81, false);
    intersect(covered, cx, 0x90, false);
    if ((read(cx, 0x292) & 2u) != 0) intersect(covered, cx, 0x94, false);
    if (gcnTarget != nullptr && covered.offset.x == 0 && covered.offset.y == 0 && xo - xs <= 0.0f && yo - ys <= 0.0f) {
        const VkExtent2D visible{std::min({extent.width, covered.extent.width, static_cast<std::uint32_t>(std::max(0.0f, xo + xs))}), std::min({extent.height, covered.extent.height, static_cast<std::uint32_t>(std::max(0.0f, yo + ys))})};
        if (visible.width != 0 && visible.height != 0 && ColorTargetLayout(visible.width, visible.height, gcnTarget->tileMode, gcnTarget->elementBytes).Bytes() == gcnTarget->bytes) extent = visible;
    }
    const auto width = static_cast<float>(extent.width);
    const auto height = static_cast<float>(extent.height);
    const bool viewportCovers = (viewportControl == 0u && !viewportProgrammed(cx)) || (xo - xs <= 0.0f && xo + xs >= width && yo - ys <= 0.0f && yo + ys >= height);
    const bool scissorCovers = covered.offset.x == 0 && covered.offset.y == 0 && covered.extent.width >= extent.width && covered.extent.height >= extent.height;
    return viewportCovers && scissorCovers;
}

}

std::optional<DepthCopyPass> DecodeDepthCopyPass(const QueueState& queue) {
    const auto& cx = queue.context;
    const auto control = find(cx, 0x000);
    if (control == cx.end() || (control->second & 0xcu) == 0) return std::nullopt;
    const bool stencil = (control->second & 8u) != 0;
    Require((control->second & ~(stencil ? 0xf88u : 0xf84u)) == 0, "DB depth copy combined with a stencil copy, clear, resummarize or decompress");
    Require((read(cx, 0x200) & 0xfu) == 0, "DB depth copy with depth or stencil tests");
    Require(stencil ? (read(cx, 0x011) & 1u) != 0 : (read(cx, 0x010) & 3u) == 3u, stencil ? "DB stencil copy without a stencil plane" : "DB depth copy from a depth plane that is not Z_32_FLOAT");
    const auto viewRegister = find(cx, 0x002);
    Require((read(cx, 0x010) & 0x000f1000u) == 0 && ((viewRegister == cx.end() ? 0u : viewRegister->second) & 0x3c000000u) == 0, "DB depth copy from a mipmapped or partially resident depth plane");
    Require(stencil ? ColorWriteMask(cx) != 0u : ColorWriteMask(cx) == 1u, "DB depth copy into anything but the red channel of color target 0");
    Require((read(cx, 0x1e0) & (1u << 30u)) == 0, "DB depth copy with color target 0 blending is unsupported");
    DepthCopyPass pass{};
    pass.source = decodeDepthPlane(cx);
    pass.stencil = stencil;
    const auto maskLow = find(cx, 0x30e);
    const auto maskHigh = find(cx, 0x30f);
    Require((maskLow == cx.end() || maskLow->second == 0xffffffffu) && (maskHigh == cx.end() || maskHigh->second == 0xffffffffu), "DB depth copy with a sample mask is unsupported");
    pass.sample = (control->second & 0x80u) != 0 ? 0u : (control->second >> 8u) & 0xfu;
    Require(pass.sample < pass.source.samples, "DB depth copy of a sample the depth plane does not have");
    pass.color = DecodeColorBuffer(cx, 0);
    Require(pass.color.format == (stencil ? VK_FORMAT_R8_UINT : VK_FORMAT_R32_SFLOAT) && pass.color.samples == 1 && pass.color.mip == 0 && pass.color.layers == 1, stencil ? "DB stencil copy into a color target that is not a single-sample R8 uint" : "DB depth copy into a color target that is not a single-sample R32 float");
    Require(pass.color.extent.width == pass.source.extent.width && pass.color.extent.height == pass.source.extent.height, "DB depth copy into a color target of another size");
    return pass;
}

std::optional<ColorMetadataPass> DecodeColorMetadataPass(const QueueState& queue) {
    const auto& cx = queue.context;
    const auto control = find(cx, 0x202);
    if (control == cx.end()) return std::nullopt;
    const auto mode = (control->second >> 4u) & 7u;
    const auto aaConfig = find(cx, 0x2f8);
    const bool rasterizerSamples = aaConfig != cx.end() && (aaConfig->second & 7u) != 0;
    const auto sourceAttrib = find(cx, 0x31d);
    const bool sourceSamples = sourceAttrib != cx.end() && ((sourceAttrib->second >> 12u) & 7u) != 0;
    const bool resolve = mode == 3u && (rasterizerSamples || sourceSamples);
    const bool fmaskDecompress = mode == 5u;
    if (mode != 2u && mode != 6u && !resolve && !fmaskDecompress) return std::nullopt;
    ColorMetadataPass pass{resolve ? ColorMetadataPass::Mode::Resolve : fmaskDecompress ? ColorMetadataPass::Mode::FmaskDecompress : mode == 2u ? ColorMetadataPass::Mode::EliminateFastClear : ColorMetadataPass::Mode::DccDecompress, {}, std::nullopt};
    Require((control->second & ~0x70u) == 0xcc0000u, "CB metadata pass with a nonstandard ROP, dual quads disabled or degamma");
    const auto value = [&](std::uint32_t offset) {
        const auto found = find(cx, offset);
        return found == cx.end() ? 0u : found->second;
    };
    const bool planes = !depthPlanesAbsent(cx);
    const auto depthControl = planes ? read(cx, 0x200) : 0u;
    const bool depthWork = (depthControl & 0xfu) != 0 && ((depthControl & 8u) != 0 || !depthPassThrough(depthControl));
    if (depthWork || (planes && (read(cx, 0x0) & 0xfu) != 0)) {
        char text[192];
        std::snprintf(text, sizeof(text), "CB metadata pass with depth or stencil work (DB_DEPTH_CONTROL 0x%08x, DB_RENDER_CONTROL 0x%08x, DB_Z_INFO 0x%08x, DB_STENCIL_INFO 0x%08x)", value(0x200), value(0x0), value(0x010), value(0x011));
        throw std::runtime_error(text);
    }
    const auto modeControl = find(cx, 0x292);
    const bool multisampleRaster = modeControl != cx.end() && (modeControl->second & 1u) != 0;
    const auto samples = rasterizerSamples && (!resolve || multisampleRaster) ? decodeSamples(cx) : 1u;
    if (!resolve && samples == 1) zero(cx, 0x2f8, ~0u, "multisampling or coverage conversion");
    if (!resolve && samples != 1) {
        for (const auto offset : {0x30eu, 0x30fu}) {
            const auto mask = find(cx, offset);
            Require(mask == cx.end() || mask->second == ~0u, "CB metadata pass with a sample mask is unsupported");
        }
    }
    zero(cx, 0x80, ~0u, "window offset");
    const auto requireCovered = [&](const ColorTarget& target) { Require(drawCovers(cx, target.extent, ColorTileModeIsGcn(target.tileMode) ? &target : nullptr), "CB metadata pass over part of a color target"); };
    if (resolve) {
        const auto source = DecodeColorBuffer(cx, 0);
        const auto destination = DecodeColorBuffer(cx, 1);
        const auto fragments = ShaderRecompiler::GcnGuestShaders() ? FragmentStorage{} : storedFragmentsOf(cx, 0);
        Require(samples == 1 || (fragments.stored != 0 ? fragments.samples : source.samples) == samples, "CB resolve from a target whose sample count differs from the rasterizer's");
        Require(destination.samples == 1, "CB resolve into a multisampled target is unsupported");
        Require(destination.cmaskAddress == 0, "CB resolve into a fast-clear color target is unsupported (the resolve does not update its CMASK)");
        Require(source.format == destination.format && source.extent.width == destination.extent.width && source.extent.height == destination.extent.height, "CB resolve between different formats or extents is unsupported");
        if (source.packing == ShaderRecompiler::ColorExportPacking::Float11_11_10 || destination.packing == ShaderRecompiler::ColorExportPacking::Float11_11_10) Require(source.packing == destination.packing && source.componentMapping == destination.componentMapping, "CB resolve between 11_11_10 float color targets of different layouts is unsupported");
        if (NibblePacked(source.packing) || NibblePacked(destination.packing)) Require(source.packing == destination.packing && source.componentMapping == destination.componentMapping, "CB resolve between 4_4_4_4 unorm color targets of different layouts or ROUND_MODE is unsupported");
        Require(!NibblePacked(source.packing) || source.samples > 1u, "CB resolve of a 4_4_4_4 unorm color target that stores one sample is not implemented");
        Require(source.format != VK_FORMAT_R8G8B8A8_UINT || source.componentMapping == destination.componentMapping, "CB resolve between 8_8_8_8 UINT color targets of different component orders is unsupported");
        if (source.format == VK_FORMAT_A1R5G5B5_UNORM_PACK16) Require(source.componentMapping == destination.componentMapping, "CB resolve between 1_5_5_5 color targets with different component swaps is unsupported");
        if (WordPacked(source.packing) && source.packing != ShaderRecompiler::ColorExportPacking::Float11_11_10 && !NibblePacked(source.packing)) throw std::runtime_error("AGC graphics: CB resolves of " + std::string(PackedColorTargetName(source.packing)) + " color targets are unsupported");
        requireCovered(destination);
        pass.source = source;
        pass.targets.push_back(destination);
        return pass;
    }
    const auto targetMask = read(cx, 0x8e);
    for (std::uint32_t slot = 0; slot < 8; ++slot) {
        if (((targetMask >> (4u * slot)) & 0xfu) == 0 || ((read(cx, 0x31c + slot * 0xfu) >> 2u) & 0x1fu) == 0) continue;
        const auto target = DecodeColorBuffer(cx, slot, fmaskDecompress);
        if (fmaskDecompress) {
            Require(target.samples > 1, "CB metadata pass over a single-sample target");
            Require(target.cmaskAddress != 0, "FMASK decompress of a target without a CMASK address");
        } else if (target.samples != 1) {
            if (pass.mode == ColorMetadataPass::Mode::DccDecompress) Require(target.dccAddress != 0, "DCC decompress of a multisampled target without a DCC address");
            else Require(target.cmaskAddress != 0, "fast-clear eliminate of a multisampled target without a CMASK address");
        }
        Require(samples == 1 || target.coverageSamples == samples, "CB metadata pass over a target whose sample count differs from the rasterizer's");
        Require((read(cx, 0x31c + slot * 0xfu) & 0x10000000u) == 0 || target.dccAddress != 0, "CB metadata pass over a mipmapped DCC color target, whose keys are not modeled");
        if (target.dccAddress != 0 || (target.cmaskAddress != 0 && pass.mode != ColorMetadataPass::Mode::EliminateFastClear)) requireCovered(target);
        pass.targets.push_back(target);
    }
    return pass;
}

std::optional<DepthExpandPass> DecodeDepthExpandPass(const QueueState& queue) {
    const auto& cx = queue.context;
    const auto planes = outOfPlacePlanes(cx);
    if (!planes.depth && !planes.stencil) return std::nullopt;
    const auto control = read(cx, 0x000);
    const auto value = [&](std::uint32_t offset) {
        const auto found = find(cx, offset);
        return found == cx.end() ? 0u : found->second;
    };
    const auto base = [&](std::uint32_t low, std::uint32_t high) { return (static_cast<std::uint64_t>(value(high) & 0xffu) << 40u) | (static_cast<std::uint64_t>(value(low)) << 8u); };
    const auto zInfo = value(0x010);
    const auto view = value(0x002);
    const auto source = base(0x012, 0x01a);
    const auto destination = base(0x014, 0x01c);
    const auto reject = [&](const char* what) {
        char text[320];
        std::snprintf(text, sizeof(text), "AGC graphics: an out-of-place DB expand (DB_RENDER_CONTROL 0x%08x, DB_Z_INFO 0x%08x, DB_Z_READ_BASE 0x%llx, DB_Z_WRITE_BASE 0x%llx) %s is not implemented", control, zInfo, static_cast<unsigned long long>(source), static_cast<unsigned long long>(destination), what);
        throw std::runtime_error(text);
    };
    const auto copySelection = (control & 0xcu) == 0 ? 0xf80u : 0u;
    if ((control & ~(0x60u | 0x2000u | copySelection)) != 0) reject("with clear, copy, resummarize or decompress bits");
    if ((control & 0x40u) == 0) reject("without DEPTH_COMPRESS_DISABLE");
    if ((value(0x200) & 0xc000000fu) != 0) reject("with depth, stencil or depth bounds tests");
    const bool colorMasks = find(cx, 0x8e) != cx.end() && find(cx, 0x8f) != cx.end();
    if (((value(0x202) >> 4u) & 7u) != 0 && colorMasks && ColorWriteMask(cx) != 0) reject("with color writes");
    if ((zInfo & 3u) == 0u) reject("of a surface without a depth plane");
    if ((zInfo & 3u) == 2u) reject("of a Z_24 depth plane");
    if (((zInfo >> 2u) & 3u) != 0) reject("of a multisampled depth surface");
    if (((zInfo >> 4u) & 0x1fu) != 24u) reject("of a depth surface in a swizzle mode other than SW_64KB_Z_X");
    if ((zInfo & 0x000f1000u) != 0) reject("of a partially resident or mipmapped depth surface");
    if ((view & 0x3c000000u) != 0) reject("of a depth view with a mip level");
    if (((source | destination | (planes.stencil ? base(0x013, 0x01b) | base(0x015, 0x01d) : 0u)) & 0xffffu) != 0) reject("between bases that are not 64 KiB aligned");
    zero(cx, 0x80, ~0u, "window offset");
    if (const auto viewportControl = read(cx, 0x206); viewportControl != 0x43fu) throw std::runtime_error(vteMessage(viewportControl));
    auto target = decodeDepthPlane(cx);
    target.clearDepth = readFloat(cx, 0x00b);
    target.clearStencil = static_cast<std::uint8_t>(read(cx, 0x00a) & 0xffu);
    if (!drawCovers(cx, target.extent)) reject("over part of the depth surface");
    const auto slice = static_cast<std::uint64_t>(target.firstSlice);
    DepthExpandPass pass{target, planes.depth ? destination + slice * DepthSliceBytes(target.extent, (zInfo & 3u) == 1u ? 2u : 4u) : 0u};
    if (planes.stencil) pass.stencilDestination = base(0x015, 0x01d) + slice * DepthSliceBytes(target.extent, 1u);
    return pass;
}

std::string DrawRejection(const QueueState& queue, bool indexed) {
    if (auto reason = DepthMaintenanceRejection(queue); !reason.empty()) return reason;
    const auto& cx = queue.context;
    // A register a rule needs that is absent gives no verdict here: DecodeState reports it.
    const auto value = [&](const Registers& registers, std::uint32_t offset, std::uint32_t& out) {
        const auto it = find(registers, offset, &registers == &queue.userConfig ? RegisterBank::UserConfig : RegisterBank::Context);
        if (it == registers.end()) return false;
        out = it->second;
        return true;
    };
    std::uint32_t word = 0;
    const auto nonzero = [&](const Registers& registers, std::uint32_t offset, std::uint32_t mask, const char* name) {
        return value(registers, offset, word) && (word & mask) != 0 ? zeroMessage(offset, word, name) : std::string();
    };
    const auto require = [&](bool condition, const char* reason) {
        return condition ? std::string() : "AGC graphics: " + std::string(reason);
    };
    if (indexed && value(queue.userConfig, 0x24b, word) && (word & 1u) != 0) {
        std::uint32_t primitive = 0;
        std::uint32_t resetIndex = 0;
        if (value(queue.userConfig, 0x242, primitive) && (primitive & 0x3fu) != 1 && (primitive & 0x3fu) != 2 && (primitive & 0x3fu) != 3 && (primitive & 0x3fu) != 4 && (primitive & 0x3fu) != 5 && (primitive & 0x3fu) != 6 && (primitive & 0x3fu) != 21) return "AGC graphics: primitive restart is only supported for point, line and triangle topologies";
        if (value(cx, 0x103, resetIndex) && (resetIndex & 0xffffu) != 0xffffu) return "AGC graphics: primitive restart index other than all ones is unsupported";
    }
    if (auto reason = nonzero(cx, 0x207, ~(LayerExports | ClipCullExports | (pointOutput(queue) ? 1u << 16u : inactiveVertexPointSize(queue))), "layer, viewport or auxiliary vertex exports"); !reason.empty()) return reason;
    if (value(cx, 0x207, word) && std::popcount(word & 0xffffu) > 8) return require(false, "more than eight clip and cull distances are unsupported");
    if (value(cx, 0x200, word)) {
        const auto renderControl = find(cx, 0x000);
        const bool depthClear = renderControl != cx.end() && (renderControl->second & 1u) != 0;
        std::uint32_t stencilInfo = 0;
        const bool stencilClear = renderControl != cx.end() && (renderControl->second & 2u) != 0 && !(value(cx, 0x011, stencilInfo) && (stencilInfo & 1u) == 0);
        if (stencilClear && !depthPlanesAbsent(cx)) {
            std::uint32_t view = 0;
            if (value(cx, 0x002, view) && (view & 0x02000000u) != 0) return require(false, "stencil clear requires a writable stencil plane");
        }
        if (depthClear && !depthPlanesAbsent(cx)) {
            std::uint32_t z = 0, view = 0;
            if ((value(cx, 0x010, z) && (z & 3u) == 0) || (value(cx, 0x002, view) && (view & 0x01000000u) != 0)) return require(false, "depth clear requires a writable depth plane");
        }
        const auto tests = planeTests(cx, word);
        const bool surface = (tests != 0 || depthClear || stencilClear) && depthSurfaceBound(cx);
        if (!surface && !((word & 0xbu) != 0 && (tests == 0 || depthPlanesAbsent(cx))) && !depthPassThrough(word) && !IgnoreDepthTest() && (effectiveDepthControl(word) & DepthControlMask) != 0) return zeroMessage(0x200, word, "depth, stencil or conditional color writes");
        if (auto reason = require((word & 8u) == 0 || surface || depthPlanesAbsent(cx), "depth bounds without a depth surface"); !reason.empty()) return reason;
        if (auto reason = require((word & 0xc0000000u) == 0, "depth-conditional color writes are unsupported"); !reason.empty()) return reason;
    }
    std::uint32_t zFormat = 0;
    static_cast<void>(value(cx, 0x1c4, zFormat));
    if (auto reason = nonzero(cx, 0x203, shaderControlMask(zFormat), "depth export, shader coverage or ordered fragment execution"); !reason.empty()) return reason;
    if (value(cx, 0x2dc, word)) {
        const bool alphaDisabled = ditheredAlphaToCoverageWord(word) && alphaToCoverageDisabled(cx);
        if ((word != AlphaToCoverageUndithered && !ditheredAlphaToCoverageWord(word)) || alphaDisabled) {
            if (auto reason = nonzero(cx, 0x2dc, alphaDisabled ? AlphaToCoverageMask & ~1u : AlphaToCoverageMask, "dithered or rounded alpha-to-coverage"); !reason.empty()) return reason;
        }
        const bool singleSampleDither = singleSampleDitheredAlphaSupported(cx);
        if (!alphaDisabled && !singleSampleDither && word == AlphaToCoverageDithered && !ditheredAlphaSamplesSupported(cx)) return "AGC graphics: dithered alpha-to-coverage requires eight matched raster/DB_EQAA samples and one pixel iteration";
        if (!alphaDisabled && !singleSampleDither && word == AlphaToCoverageTwoSampleDithered && !twoSampleDitheredAlphaSamplesSupported(cx)) return "AGC graphics: DB_ALPHA_TO_MASK 0xe701 requires two matched raster/DB_EQAA samples and one pixel iteration";
        if (!alphaDisabled && ditheredAlphaToCoverageWord(word)) {
            if (!singleSampleDither && word == AlphaToCoverageDithered && !ditheredAlphaLocationsSupported(cx)) return "AGC graphics: dithered alpha-to-coverage with custom sample locations is unsupported";
            if (!singleSampleDither && word == AlphaToCoverageTwoSampleDithered && !twoSampleDitheredAlphaLocationsSupported(cx)) return "AGC graphics: DB_ALPHA_TO_MASK 0xe701 is supported only with the two-sample locations (4,4),(-4,-4) or (-4,4),(4,-4) in every pixel";
            std::uint32_t format = 0;
            if (value(cx, 0x1c5, format)) {
                format &= 0xfu;
                if (format != 3u && format != 4u && format != 5u && format != 6u && format != 9u) return "AGC graphics: alpha-to-coverage needs an MRT0 export format with a floating-point alpha";
                if (format != 4u && format != 9u) return "AGC graphics: dithered alpha-to-coverage needs an FP16_ABGR or 32_ABGR export";
            }
        }
    }
    if (auto reason = nonzero(cx, 0x2f8, ~(0x7u | 0x1e000u | 0x700000u | CoveredCentroidIsCenter), "coverage conversion or nonstandard multisampling"); !reason.empty()) return reason;
    if (!coveredCentroidSupported(queue)) return "AGC graphics: COVERED_CENTROID_IS_CENTER with active or unspecified centroid inputs is not implemented";
    const bool multisampled = value(cx, 0x2f8, word) && (word & 7u) != 0;
    if (auto reason = nonzero(cx, 0x292, ScanModeMask & ~1u, "scan conversion mode"); !reason.empty()) return reason;
    if (!multisampled && value(cx, 0x292, word) && (word & 1u) != 0) {
        if (auto reason = singleSampleMsaaRejection(queue); !reason.empty()) return reason;
    }
    if (auto reason = nonzero(cx, 0x293, ScanControlMask, "primitive discard or out-of-order rasterization"); !reason.empty()) return reason;
    if (auto reason = nonzero(cx, 0x80, ~0u, "window offset"); !reason.empty()) return reason;
    if (auto reason = nonzero(cx, 0x8d, ScreenOffsetMask, "reserved PA_SU_HARDWARE_SCREEN_OFFSET bits"); !reason.empty()) return reason;
    if (value(cx, 0x83, word) && word != 0xffffu) return require(false, "clip rectangles are unsupported");
    if (value(cx, 0x8c, word) && (word & 0xfu) != 0xau) return require(false, "nonstandard triangle edge rules are unsupported");
    if (value(cx, 0x2f9, word) && !vertexControlSupported(word)) return require(false, "nonstandard pixel center or vertex quantization is unsupported");
    if (value(cx, 0x313, word) && (word & ~0x001f6000u) != 0 && word != 0x6001u) return conservativeMessage(word);
    std::uint32_t config = 0, other = 0;
    if (value(cx, 0x2f8, config) && value(cx, 0x30e, word) && value(cx, 0x30f, other)) {
        if (auto reason = sampleMaskRejection(queue, config, word, other); !reason.empty()) return reason;
    }
    if (value(cx, 0x206, word) && word != 0x43fu && word != 0u) return vteMessage(word);
    if (auto reason = nonzero(cx, 0x204, clipControlMask(cx), "a PA_CL_CLIP_CNTL flag"); !reason.empty()) return reason;
    std::uint32_t targetMask = 0, shaderMask = 0;
    if (value(cx, 0x8e, targetMask) && value(cx, 0x8f, shaderMask) && value(cx, 0x202, word)) {
        const auto slots = ColorExportSlots(shaderMask);
        if (!colorControlSupported(word, ColorExportCount(cx, ColorWriteMask(cx), slots.Span()) != 0)) return colorControlMessage(word);
    }
    if (auto reason = nonzero(cx, 0x1c4, zFormatSupported(zFormat) ? 0u : ~0u, "depth or sample-mask export"); !reason.empty()) return reason;
    if (PixelProgramSkipped(queue)) return NullPixelProgramRejection(queue);
    for (const auto offset : {0x1b3u, 0x1b4u, 0x1c5u}) {
        if (find(cx, offset) != cx.end()) continue;
        char text[64];
        std::snprintf(text, sizeof(text), "AGC graphics: missing register at DWORD 0x%x", offset);
        return text;
    }
    return {};
}

bool PixelProgramSkipped(const QueueState& queue) {
    const auto low = find(queue.shader, 0x008, RegisterBank::Shader);
    const auto high = find(queue.shader, 0x009, RegisterBank::Shader);
    if ((low == queue.shader.end() || low->second == 0) && (high == queue.shader.end() || high->second == 0)) return true;
    const auto& cx = queue.context;
    const auto targetMask = find(cx, 0x8e);
    const auto shaderMask = find(cx, 0x8f);
    const auto shaderControl = find(cx, 0x203);
    if (targetMask == cx.end() || shaderMask == cx.end() || shaderControl == cx.end()) return false;
    const auto alphaToMask = find(cx, 0x2dc);
    if (alphaToMask != cx.end() && (alphaToMask->second & 1u) != 0) return false;
    return ColorWriteMask(cx) == 0 && (shaderControl->second & PixelStageRunsMask) == 0;
}

std::string NullPixelProgramRejection(const QueueState& queue) {
    const auto targetMask = find(queue.context, 0x8e);
    const auto shaderMask = find(queue.context, 0x8f);
    if (targetMask == queue.context.end() || shaderMask == queue.context.end()) return "AGC graphics: a draw without a pixel program needs CB_TARGET_MASK and CB_SHADER_MASK";
    const auto colorControl = find(queue.context, 0x202);
    const bool colorDisabled = colorControl != queue.context.end() && ((colorControl->second >> 4u) & 7u) == 0u;
    if (!colorDisabled && ColorWriteMask(queue.context) != 0) return "AGC graphics: a draw without a pixel program writes color";
    return {};
}

std::vector<RegisterRead>*& RegisterReadLog() {
    static thread_local std::vector<RegisterRead>* log = nullptr;
    return log;
}

std::atomic<std::uint32_t>& RegisterReadLogsOpen() {
    static std::atomic<std::uint32_t> open{0};
    return open;
}

bool SplitsAlternateAlpha(const State& state) {
    for (const auto& color : state.colors) {
        if (color.componentMapping != 0xecu || color.exportIndex >= state.blends.size()) continue;
        const auto& blend = state.blends[color.exportIndex];
        if (!blend.blendEnable) continue;
        if (blend.srcColorBlendFactor != blend.srcAlphaBlendFactor || blend.dstColorBlendFactor != blend.dstAlphaBlendFactor || blend.colorBlendOp != blend.alphaBlendOp) return true;
    }
    return false;
}

bool StencilOperationValueReplaces(const Registers& context) {
    const auto value = [&](std::uint32_t offset) {
        const auto found = find(context, offset);
        return found == context.end() ? 0u : found->second;
    };
    if ((value(0x203) & 6u) != 4u) return false;
    const auto depthControl = value(0x200);
    if ((depthControl & 1u) == 0 || (value(0x011) & 1u) == 0 || (value(0x002) & 0x02000000u) != 0 || (value(0x000) & 2u) != 0) return false;
    const auto replaces = [](std::uint32_t ops, std::uint32_t refMask) {
        if (((refMask >> 16u) & 0xffu) == 0) return false;
        return (ops & 0xfu) == 4u || ((ops >> 4u) & 0xfu) == 4u || ((ops >> 8u) & 0xfu) == 4u;
    };
    const auto ops = value(0x10b);
    return replaces(ops, value(0x10c)) || ((depthControl & 0x80u) != 0 && replaces(ops >> 12u, value(0x10d)));
}

bool StencilReferenceUnused(const State& state) {
    if (!state.depth || !state.stencilTest) return true;
    if (state.depthTest && (state.depthCompare < VK_COMPARE_OP_NEVER || state.depthCompare > VK_COMPARE_OP_ALWAYS)) return false;
    const auto faceUnused = [&](const VkStencilOpState& face) {
        if (face.compareOp < VK_COMPARE_OP_NEVER || face.compareOp > VK_COMPARE_OP_ALWAYS) return false;
        for (const auto op : {face.failOp, face.passOp, face.depthFailOp}) {
            if (op < VK_STENCIL_OP_KEEP || op > VK_STENCIL_OP_DECREMENT_AND_WRAP) return false;
        }
        if (face.compareOp != VK_COMPARE_OP_ALWAYS && face.compareOp != VK_COMPARE_OP_NEVER && (face.compareMask & 0xffu) != 0) return false;
        if ((face.writeMask & 0xffu) == 0) return true;
        if (state.depthBoundsTest) return face.failOp != VK_STENCIL_OP_REPLACE && face.passOp != VK_STENCIL_OP_REPLACE && face.depthFailOp != VK_STENCIL_OP_REPLACE;
        const bool passes = face.compareOp == VK_COMPARE_OP_ALWAYS || face.compareOp == VK_COMPARE_OP_EQUAL || face.compareOp == VK_COMPARE_OP_LESS_OR_EQUAL || face.compareOp == VK_COMPARE_OP_GREATER_OR_EQUAL;
        if (!passes) return face.failOp != VK_STENCIL_OP_REPLACE;
        const bool depthPass = !state.depthTest || state.depthCompare != VK_COMPARE_OP_NEVER;
        const bool depthFail = state.depthTest && state.depthCompare != VK_COMPARE_OP_ALWAYS;
        return (!depthPass || face.passOp != VK_STENCIL_OP_REPLACE) && (!depthFail || face.depthFailOp != VK_STENCIL_OP_REPLACE);
    };
    return faceUnused(state.stencilFront) && faceUnused(state.stencilBack);
}

bool DrawKeyCovers(RegisterRead read) {
    // One bit per register offset of each bank, set from the table once.
    static const auto covered = [] {
        std::array<std::bitset<1024>, static_cast<std::size_t>(RegisterBank::Count)> bits{};
        for (const auto& range : DrawKeyRegisters) {
            for (std::uint32_t i = 0; i < range.count; ++i) bits[static_cast<std::size_t>(range.bank)].set(range.first + i);
        }
        return bits;
    }();
    return read.bank < RegisterBank::Count && read.offset < 1024 && covered[static_cast<std::size_t>(read.bank)].test(read.offset);
}

}
