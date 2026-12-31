#include "prx/libSceAgcDriver/Graphics/include/InlineList.hpp"
#include "prx/libSceAgcDriver/Execution/include/HostStall.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceOverlay.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Pipeline.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineLibrary.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineSpecialization.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SampleOrder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SampleZeroColor.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/VertexInput.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RenderOverride.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BindlessTable.hpp"
#include "BindlessImageAbi.hpp"
#include "ShaderDiskCache.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "SpirvBackend/SpirvCullDistances.hpp"
#include "SpirvBackend/SpirvVertexLayer.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <future>
#include <list>
#include <mutex>
#include <set>
#include <spirv/unified1/GLSL.std.450.h>
#include <spirv/unified1/spirv.hpp>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <unordered_set>
#include <vector>

namespace AgcDriver::Graphics {

namespace {

bool LogicOpFormat(VkFormat format) {
    switch (format) {
        case VK_FORMAT_R8_UNORM:
        case VK_FORMAT_R8G8_UNORM:
        case VK_FORMAT_R8G8B8A8_UNORM:
        case VK_FORMAT_B8G8R8A8_UNORM:
        case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
        case VK_FORMAT_A2R10G10B10_UNORM_PACK32:
        case VK_FORMAT_R16_UNORM:
        case VK_FORMAT_R16G16_UNORM:
        case VK_FORMAT_R16G16B16A16_UNORM:
        case VK_FORMAT_R8_UINT:
        case VK_FORMAT_R8G8_UINT:
        case VK_FORMAT_R8G8B8A8_UINT:
        case VK_FORMAT_R16_UINT:
        case VK_FORMAT_R16G16_UINT:
        case VK_FORMAT_R16G16B16A16_UINT:
        case VK_FORMAT_R32_UINT:
        case VK_FORMAT_R32G32_UINT:
        case VK_FORMAT_R32G32B32A32_UINT:
        case VK_FORMAT_R32_SINT:
        case VK_FORMAT_R32G32_SINT:
        case VK_FORMAT_R32G32B32A32_SINT:
        case VK_FORMAT_R8_SINT:
        case VK_FORMAT_R8G8_SINT:
        case VK_FORMAT_R8G8B8A8_SINT:
        case VK_FORMAT_R16_SINT:
        case VK_FORMAT_R16G16_SINT:
        case VK_FORMAT_R16G16B16A16_SINT: return true;
        default: return false;
    }
}

}

bool PipelineBuildStartLogging() {
    static const bool enabled = std::getenv("APS5_LOG_PIPELINE_BUILD_START") != nullptr;
    return enabled && !PipelineJournalReplaying();
}

namespace {

std::string buildStartStage(std::uint32_t stage, const ShaderRecompiler::RecompileResult& shader) {
    const auto words = shader.spirv.Words();
    std::uint64_t fingerprint = 0xcbf29ce484222325ull;
    for (const auto byte : std::as_bytes(std::span<const std::uint32_t>(words))) {
        fingerprint ^= static_cast<std::uint8_t>(byte);
        fingerprint *= 0x100000001b3ull;
    }
    const auto identity = DescribedPipelineIdentity(shader);
    char text[160];
    std::snprintf(text, sizeof(text), " stage %u module %016llx%016llx spirv %zu words fnv %016llx", static_cast<unsigned>(stage), static_cast<unsigned long long>(identity.high), static_cast<unsigned long long>(identity.low), words.size(), static_cast<unsigned long long>(fingerprint));
    return text;
}

std::uint64_t currentThreadHash() {
    return std::hash<std::thread::id>{}(std::this_thread::get_id());
}

std::string buildStartLine(std::uint64_t thread, std::string_view kind, const std::string& stages) {
    char head[128];
    std::snprintf(head, sizeof(head), "[pipecache] build start %.*s on thread %llu:", static_cast<int>(kind.size()), kind.data(), static_cast<unsigned long long>(thread));
    return std::string(head) + stages + "\n";
}

void writeBuildStart(const std::string& line) {
    std::fputs(line.c_str(), stderr);
    std::fflush(stderr);
}

}

std::string PipelineBuildStartLine(std::uint64_t thread, std::string_view kind, std::span<const CompiledShader> shaders) {
    std::string stages;
    for (const auto& shader : shaders) stages += buildStartStage(static_cast<std::uint32_t>(shader.stage), *shader.program);
    return buildStartLine(thread, kind, stages);
}

std::string ComputePipelineBuildStartLine(std::uint64_t thread, const ShaderRecompiler::RecompileResult& shader) {
    return buildStartLine(thread, "compute", buildStartStage(static_cast<std::uint32_t>(ShaderRecompiler::ShaderStage::Compute), shader));
}

void LogPipelineBuildStart(std::string_view kind, std::span<const CompiledShader> shaders) {
    writeBuildStart(PipelineBuildStartLine(currentThreadHash(), kind, shaders));
}

void LogComputePipelineBuildStart(const ShaderRecompiler::RecompileResult& shader) {
    writeBuildStart(ComputePipelineBuildStartLine(currentThreadHash(), shader));
}

void LogPipelineStatistics_nid_no_patch(const Context& context, VkPipeline pipeline, std::span<const CompiledShader> shaders) {
    if (!context.pipelineExecutableInfo) return;
    const auto getProperties = context.Function<PFN_vkGetPipelineExecutablePropertiesKHR>("vkGetPipelineExecutablePropertiesKHR");
    const auto getStatistics = context.Function<PFN_vkGetPipelineExecutableStatisticsKHR>("vkGetPipelineExecutableStatisticsKHR");
    VkPipelineInfoKHR pipelineInfo{VK_STRUCTURE_TYPE_PIPELINE_INFO_KHR};
    pipelineInfo.pipeline = pipeline;
    std::uint32_t count = 0;
    Check(getProperties(context.device, &pipelineInfo, &count, nullptr), "vkGetPipelineExecutablePropertiesKHR count");
    std::vector<VkPipelineExecutablePropertiesKHR> properties(count, {VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_PROPERTIES_KHR});
    Check(getProperties(context.device, &pipelineInfo, &count, properties.data()), "vkGetPipelineExecutablePropertiesKHR");
    properties.resize(count);
    std::string report;
    const auto append = [&report](const char* format, auto... values) {
        std::array<char, 1024> line{};
        std::snprintf(line.data(), line.size(), format, values...);
        report += line.data();
    };
    for (const auto& shader : shaders) {
        if (shader.program == nullptr) continue;
        const auto identity = shader.program->Identity();
        append("[pipeline-source] stage=0x%x variant=0x%llx pipelineVariant=0x%llx identity=%016llx%016llx\n", VulkanStage(shader.stage), static_cast<unsigned long long>(shader.program->variantId), static_cast<unsigned long long>(shader.program->PipelineVariantId()), static_cast<unsigned long long>(identity.high), static_cast<unsigned long long>(identity.low));
    }
    for (std::uint32_t index = 0; index < properties.size(); ++index) {
        VkPipelineExecutableInfoKHR executable{VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_INFO_KHR};
        executable.pipeline = pipeline;
        executable.executableIndex = index;
        count = 0;
        Check(getStatistics(context.device, &executable, &count, nullptr), "vkGetPipelineExecutableStatisticsKHR count");
        std::vector<VkPipelineExecutableStatisticKHR> statistics(count, {VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_STATISTIC_KHR});
        Check(getStatistics(context.device, &executable, &count, statistics.data()), "vkGetPipelineExecutableStatisticsKHR");
        statistics.resize(count);
        const auto& property = properties[index];
        append("[pipeline-stats] executable=%u stages=0x%x subgroup=%u name=%s\n", index, property.stages, property.subgroupSize, property.name);
        for (const auto& statistic : statistics) {
            switch (statistic.format) {
            case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_BOOL32_KHR:
                append("[pipeline-stats] executable=%u %s=%s (%s)\n", index, statistic.name, statistic.value.b32 ? "true" : "false", statistic.description);
                break;
            case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_INT64_KHR:
                append("[pipeline-stats] executable=%u %s=%lld (%s)\n", index, statistic.name, static_cast<long long>(statistic.value.i64), statistic.description);
                break;
            case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_UINT64_KHR:
                append("[pipeline-stats] executable=%u %s=%llu (%s)\n", index, statistic.name, static_cast<unsigned long long>(statistic.value.u64), statistic.description);
                break;
            case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_FLOAT64_KHR:
                append("[pipeline-stats] executable=%u %s=%.17g (%s)\n", index, statistic.name, statistic.value.f64, statistic.description);
                break;
            default:
                throw std::runtime_error("unsupported pipeline statistic format");
            }
        }
    }
    std::fputs(report.c_str(), stderr);
}

bool HasStencil(VkFormat format) {
    return format == VK_FORMAT_D16_UNORM_S8_UINT || format == VK_FORMAT_D24_UNORM_S8_UINT || format == VK_FORMAT_D32_SFLOAT_S8_UINT || format == VK_FORMAT_S8_UINT;
}

Framebuffer::Framebuffer(const Context& context, VkRenderPass renderPass, std::span<const VkImageView> targets, VkExtent2D extent, std::uint32_t layers, std::uint64_t depthReleases) : context(context), depthReleases(depthReleases) {
    // Cached objects outlive their device's teardown; they must not keep its buffer pool alive past it.
    this->context.bufferPool.reset();
    Require(extent.width != 0 && extent.height != 0 && extent.width <= context.limits.maxFramebufferWidth && extent.height <= context.limits.maxFramebufferHeight, "framebuffer extent exceeds device limits");
    Require(layers != 0 && layers <= context.limits.maxFramebufferLayers, "framebuffer layers exceed device limits");
    views.assign(targets.begin(), targets.end());
    if (renderPass == VK_NULL_HANDLE) return;
    VkFramebufferCreateInfo framebufferInfo{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    framebufferInfo.renderPass = renderPass;
    framebufferInfo.attachmentCount = static_cast<std::uint32_t>(targets.size());
    framebufferInfo.pAttachments = targets.empty() ? nullptr : targets.data();
    framebufferInfo.width = extent.width;
    framebufferInfo.height = extent.height;
    framebufferInfo.layers = layers;
    Check(context.Function<PFN_vkCreateFramebuffer>("vkCreateFramebuffer")(context.device, &framebufferInfo, nullptr, &framebuffer), "vkCreateFramebuffer");
}

Framebuffer::~Framebuffer() {
    if (framebuffer) context.Function<PFN_vkDestroyFramebuffer>("vkDestroyFramebuffer")(context.device, framebuffer, nullptr);
}

void ValidateDepthBounds(const Context& context, const State& state) {
    Require(!state.depthBoundsTest || context.depthRangeUnrestricted || (state.minDepthBounds >= 0.0f && state.minDepthBounds <= 1.0f && state.maxDepthBounds >= 0.0f && state.maxDepthBounds <= 1.0f), "depth bounds outside [0, 1] require VK_EXT_depth_range_unrestricted");
}

bool BarycentricPatches(const State& state, std::span<const CompiledShader> shaders) {
    return !state.rectList && state.stages.path == ShaderPath::Vertex && std::any_of(shaders.begin(), shaders.end(), [](const CompiledShader& shader) { return shader.stage == ShaderRecompiler::ShaderStage::TessellationControl; });
}

bool GeneratedAfterVertex(const State& state, std::span<const CompiledShader> shaders) {
    return state.rectList || BarycentricPatches(state, shaders) || (state.stages.path == ShaderPath::Vertex && std::ranges::any_of(shaders, [](const CompiledShader& shader) { return shader.stage == ShaderRecompiler::ShaderStage::Geometry; }));
}

bool StereoGeometryStage(const State& state, std::span<const CompiledShader> shaders) {
    return state.stereoViewport != 0u && state.stages.path == ShaderPath::Vertex && !shaders.empty() && shaders.back().program != nullptr && !shaders.back().program->barycentricEmulation.active;
}

bool FragmentInterlock(std::span<const CompiledShader> shaders) {
    return std::any_of(shaders.begin(), shaders.end(), [](const CompiledShader& shader) {
        if (shader.stage != ShaderRecompiler::ShaderStage::Fragment || shader.program == nullptr) return false;
        const auto words = shader.program->spirv.Words();
        for (std::size_t cursor = 5; cursor + 1 < words.size() && (words[cursor] & 0xffffu) == spv::OpCapability && (words[cursor] >> 16u) == 2u; cursor += 2) {
            const auto capability = words[cursor + 1];
            if (capability == spv::CapabilityFragmentShaderPixelInterlockEXT || capability == spv::CapabilityFragmentShaderSampleInterlockEXT || capability == spv::CapabilityFragmentShaderShadingRateInterlockEXT) return true;
        }
        return false;
    });
}

bool ReadsFrontFacing(std::span<const CompiledShader> shaders) {
    return std::any_of(shaders.begin(), shaders.end(), [](const CompiledShader& shader) {
        if (shader.stage != ShaderRecompiler::ShaderStage::Fragment || shader.program == nullptr) return false;
        const auto words = shader.program->spirv.Words();
        for (std::size_t cursor = 5; cursor < words.size();) {
            const auto count = words[cursor] >> 16u;
            if (count == 0 || count > words.size() - cursor) return true;
            if ((words[cursor] & 0xffffu) == spv::OpDecorate && count >= 4 && words[cursor + 2] == spv::DecorationBuiltIn && words[cursor + 3] == spv::BuiltInFrontFacing) return true;
            cursor += count;
        }
        return false;
    });
}

namespace {

struct ProvokingDecorations {
    std::unordered_map<std::uint64_t, std::uint32_t> builtIns;
    std::vector<std::uint64_t> perVertexValues;
    std::vector<std::uint64_t> perPrimitiveValues;
};

bool ReadProvokingDecorations(const ShaderRecompiler::RecompileResult& program, ProvokingDecorations& decorations) {
    const auto words = program.spirv.Words();
    if (words.size() < 5) return false;
    constexpr std::uint32_t NoMember = 0xffffffffu;
    const auto key = [](std::uint32_t target, std::uint32_t member) { return (static_cast<std::uint64_t>(target) << 32u) | member; };
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> 16u;
        if (count == 0 || count > words.size() - cursor) return false;
        const auto op = static_cast<spv::Op>(words[cursor] & 0xffffu);
        const std::size_t decoration = op == spv::OpDecorate ? 2 : op == spv::OpMemberDecorate ? 3 : 0;
        if (decoration != 0 && count > decoration) {
            const auto target = key(words[cursor + 1], op == spv::OpMemberDecorate ? words[cursor + 2] : NoMember);
            if (words[cursor + decoration] == spv::DecorationFlat || words[cursor + decoration] == spv::DecorationPerVertexKHR) decorations.perVertexValues.push_back(target);
            if (words[cursor + decoration] == spv::DecorationPerPrimitiveEXT) decorations.perPrimitiveValues.push_back(target);
            if (words[cursor + decoration] == spv::DecorationBuiltIn && count > decoration + 1) decorations.builtIns[target] = words[cursor + decoration + 1];
        }
        cursor += count;
    }
    return true;
}

bool ReadsProvokingVertex(const ShaderRecompiler::RecompileResult& program) {
    if (std::any_of(program.fragmentParameters.begin(), program.fragmentParameters.end(), [](const ShaderRecompiler::FragmentParameter& parameter) {
        return parameter.flat || parameter.perVertex || parameter.custom || parameter.flatP10;
    })) return true;
    ProvokingDecorations decorations;
    if (!ReadProvokingDecorations(program, decorations)) return true;
    const auto& builtIns = decorations.builtIns;
    return std::any_of(decorations.perVertexValues.begin(), decorations.perVertexValues.end(), [&](std::uint64_t target) {
        const auto builtIn = builtIns.find(target);
        if (builtIn == builtIns.end()) return true;
        switch (builtIn->second) {
        case spv::BuiltInFragCoord:
        case spv::BuiltInPointCoord:
        case spv::BuiltInFrontFacing:
        case spv::BuiltInSampleId:
        case spv::BuiltInSamplePosition:
        case spv::BuiltInSampleMask:
        case spv::BuiltInHelperInvocation:
        case spv::BuiltInSubgroupSize:
        case spv::BuiltInSubgroupLocalInvocationId:
            return false;
        default:
            return true;
        }
    });
}

bool WritesViewportIndex(const ShaderRecompiler::RecompileResult& program) {
    ProvokingDecorations decorations;
    if (!ReadProvokingDecorations(program, decorations)) return true;
    return std::ranges::any_of(decorations.builtIns, [](const auto& builtIn) { return builtIn.second == spv::BuiltInViewportIndex; });
}

bool WritesProvokingVertexBuiltIn(const ShaderRecompiler::RecompileResult& program) {
    ProvokingDecorations decorations;
    if (!ReadProvokingDecorations(program, decorations)) return true;
    return std::any_of(decorations.builtIns.begin(), decorations.builtIns.end(), [&](const auto& builtIn) {
        return (builtIn.second == spv::BuiltInLayer || builtIn.second == spv::BuiltInViewportIndex) &&
               std::find(decorations.perPrimitiveValues.begin(), decorations.perPrimitiveValues.end(), builtIn.first) == decorations.perPrimitiveValues.end();
    });
}

}

bool BarycentricPatchTopology(const State& state, bool primitiveListRestart, bool indexed) {
    return (state.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST && (!state.primitiveRestart || !primitiveListRestart)) || (state.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP && (!state.primitiveRestart || !indexed));
}

bool LastVertexPatches(const State& state, std::span<const CompiledShader> shaders, bool provokingVertexLast, bool tessellation, bool primitiveListRestart, bool indexed) {
    if (provokingVertexLast || !tessellation || state.provokingVertexMode != VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT) return false;
    if (state.rectList || state.stages.path != ShaderPath::Vertex || state.stages.mesh || state.stages.tessellation) return false;
    if (shaders.size() != 2u || shaders[0].stage != ShaderRecompiler::ShaderStage::Vertex || shaders[1].stage != ShaderRecompiler::ShaderStage::Fragment || shaders[0].program == nullptr || shaders[1].program == nullptr) return false;
    if (!ReadsProvokingVertex(*shaders[1].program) || WritesProvokingVertexBuiltIn(*shaders[0].program)) return false;
    return BarycentricPatchTopology(state, primitiveListRestart, indexed);
}

bool LastVertexPerVertexInputs(const State& state, std::span<const CompiledShader> shaders, bool provokingVertexLast) {
    if (!provokingVertexLast || state.provokingVertexMode != VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT || state.rectList || state.stages.path != ShaderPath::Vertex) return false;
    if (state.topology != VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST && state.topology != VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP && state.topology != VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN) return false;
    if (shaders.size() != 2u || shaders[1].stage != ShaderRecompiler::ShaderStage::Fragment || shaders[0].program == nullptr || shaders[1].program == nullptr) return false;
    return std::ranges::any_of(shaders[1].program->fragmentParameters, [](const ShaderRecompiler::FragmentParameter& parameter) { return parameter.flat && parameter.custom; });
}

bool BarycentricGeometryRoute(const ShaderRecompiler::RecompileResult& vertex, bool lastVertexPatches, bool geometryShaders, bool tessellation) {
    if (lastVertexPatches || (!geometryShaders && tessellation)) return false;
    return !tessellation || !ShaderRecompiler::FindVertexLayerOutput(vertex.spirv.Words());
}

void ValidateProvokingVertex(const Context& context, const State& state, std::span<const CompiledShader> shaders) {
    Require(state.provokingVertexMode == VK_PROVOKING_VERTEX_MODE_FIRST_VERTEX_EXT || state.provokingVertexMode == VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT, "invalid provoking vertex mode");
    if (state.provokingVertexMode == VK_PROVOKING_VERTEX_MODE_FIRST_VERTEX_EXT) {
        for (const auto& shader : shaders) {
            if (shader.stage != ShaderRecompiler::ShaderStage::Fragment || shader.program == nullptr) continue;
            Require(std::none_of(shader.program->fragmentParameters.begin(), shader.program->fragmentParameters.end(), [](const ShaderRecompiler::FragmentParameter& parameter) { return parameter.flatP10; }), "v_interp_mov p10 of a flat input with the first provoking vertex is not measured");
        }
        return;
    }
    for (const auto& shader : shaders) {
        if (shader.stage != ShaderRecompiler::ShaderStage::Fragment || shader.program == nullptr) continue;
        Require(std::none_of(shader.program->fragmentParameters.begin(), shader.program->fragmentParameters.end(), [](const ShaderRecompiler::FragmentParameter& parameter) { return parameter.flatP20; }), "v_interp_mov p20 of a flat input with the last provoking vertex is not measured");
    }
    if (BarycentricPatches(state, shaders)) {
        for (const auto& shader : shaders) {
            if (shader.stage != ShaderRecompiler::ShaderStage::Fragment || shader.program == nullptr) continue;
            Require(std::none_of(shader.program->fragmentParameters.begin(), shader.program->fragmentParameters.end(), [](const ShaderRecompiler::FragmentParameter& parameter) { return parameter.flat && parameter.perVertex; }), "last provoking vertex with explicit per-vertex flat interpolation is unsupported");
        }
        return;
    }
    if (!context.provokingVertexLast) {
        const bool observed = std::any_of(shaders.begin(), shaders.end(), [&](const CompiledShader& shader) {
            if (shader.stage == ShaderRecompiler::ShaderStage::Fragment) return shader.program == nullptr || ReadsProvokingVertex(*shader.program);
            if (shader.stage == ShaderRecompiler::ShaderStage::Geometry && StereoGeometryStage(state, shaders)) return false;
            return shader.program != nullptr && WritesProvokingVertexBuiltIn(*shader.program);
        });
        if (!observed) return;
    }
    Require(context.provokingVertexLast, "last provoking vertex requires VK_EXT_provoking_vertex with provokingVertexLast enabled");
    for (const auto& shader : shaders) {
        if (shader.stage != ShaderRecompiler::ShaderStage::Fragment || shader.program == nullptr) continue;
        Require(std::none_of(shader.program->fragmentParameters.begin(), shader.program->fragmentParameters.end(), [](const ShaderRecompiler::FragmentParameter& parameter) { return parameter.flat && parameter.custom; }), "last provoking vertex is unsupported for a pass-through input read only at P0, which takes the first vertex's value as a flat input");
    }
    const bool meshPrimitives = state.stages.path == ShaderPath::Geometry && state.stages.mesh;
    Require(!state.stages.tessellation && (meshPrimitives || (state.stages.path == ShaderPath::Vertex && !state.stages.mesh)), "last provoking vertex is unsupported for generated primitive pipelines");
    Require(state.rectList || state.topology == VK_PRIMITIVE_TOPOLOGY_POINT_LIST || state.topology == VK_PRIMITIVE_TOPOLOGY_LINE_LIST || state.topology == VK_PRIMITIVE_TOPOLOGY_LINE_STRIP || state.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST || state.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP || state.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN, "last provoking vertex is unsupported for this primitive topology");
    for (const auto& shader : shaders) {
        if (shader.stage != ShaderRecompiler::ShaderStage::Fragment) continue;
        Require(shader.program != nullptr, "missing compiled fragment shader");
        Require(std::none_of(shader.program->fragmentParameters.begin(), shader.program->fragmentParameters.end(), [](const ShaderRecompiler::FragmentParameter& parameter) { return parameter.flat && parameter.perVertex; }), "last provoking vertex with explicit per-vertex flat interpolation is unsupported");
        Require(state.topology != VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP || std::none_of(shader.program->fragmentParameters.begin(), shader.program->fragmentParameters.end(), [](const ShaderRecompiler::FragmentParameter& parameter) { return parameter.vertexOrder; }), "last provoking vertex with explicit per-vertex triangle-strip interpolation is unsupported");
    }
}

bool ValidateSampleLocations(const Context& context, const State& state) {
    const bool extensionSupportsSamples = (context.sampleLocationSampleCounts & state.samples) != 0;
    Require(!state.customSampleLocations || extensionSupportsSamples, "custom sample locations require VK_EXT_sample_locations support for the draw's sample count");
    const bool enabled = extensionSupportsSamples && (state.samples > 1 || state.customSampleLocations) && (!state.depth || SampleLocationsCompatibleDepth(context, HostDepthFormat(context, state.depth->format), state.depthAnchorSamples != 0 ? state.samples : state.depth->samples));
    Require(!state.customSampleLocations || enabled, "custom sample locations require a compatible depth format and sample count");
    return enabled;
}

void ValidateMeshLimits(const Context& context, const ShaderRecompiler::MeshConfiguration& mesh, std::uint32_t invocations) {
    const auto& limits = context.meshLimits;
    if (invocations > limits.maxMeshWorkGroupInvocations || invocations > limits.maxMeshWorkGroupSize[0]) Require(false, "mesh workgroup of " + std::to_string(invocations) + " invocations exceeds device limits (" + std::to_string(limits.maxMeshWorkGroupInvocations) + " invocations, " + std::to_string(limits.maxMeshWorkGroupSize[0]) + " wide)");
    if (mesh.maxVertices > limits.maxMeshOutputVertices) Require(false, "mesh output vertices " + std::to_string(mesh.maxVertices) + " exceed the device limit " + std::to_string(limits.maxMeshOutputVertices));
    if (mesh.maxPrimitives > limits.maxMeshOutputPrimitives) Require(false, "mesh output primitives " + std::to_string(mesh.maxPrimitives) + " exceed the device limit " + std::to_string(limits.maxMeshOutputPrimitives));
    const auto sharedBytes = static_cast<std::uint64_t>(mesh.ldsSizeDwords) * 4;
    if (sharedBytes > limits.maxMeshSharedMemorySize) Require(false, "mesh LDS " + std::to_string(sharedBytes) + " bytes exceeds the device shared memory limit " + std::to_string(limits.maxMeshSharedMemorySize));
}

void ValidateLineWidth(const Context& context, float width) {
    if (width == 1.0f) return;
    Require(context.wideLines, "a line polygon mode wider or narrower than one pixel needs the wideLines feature");
    const auto low = context.limits.lineWidthRange[0];
    const auto high = context.limits.lineWidthRange[1];
    const auto granularity = context.limits.lineWidthGranularity;
    const auto describe = [&] { return "line width " + std::to_string(width) + " against lineWidthRange [" + std::to_string(low) + ", " + std::to_string(high) + "] and lineWidthGranularity " + std::to_string(granularity); };
    Require(width >= low && width <= high, "a line polygon mode needs a width the device supports: " + describe() + " is outside the range");
    const auto steps = granularity > 0.0f ? (width - low) / granularity : 0.0f;
    Require(granularity > 0.0f ? std::abs(steps - std::round(steps)) <= 1.0e-3f : width == low, "a line polygon mode needs a width the device supports: " + describe() + " is not a whole number of granularity steps from the range's low end");
}

float LinePrimitiveWidth(const Context& context, float width) {
    if (width == 1.0f || !context.wideLines) return 1.0f;
    const auto low = context.limits.lineWidthRange[0];
    const auto high = context.limits.lineWidthRange[1];
    const auto granularity = context.limits.lineWidthGranularity;
    if (!(granularity > 0.0f)) return low;
    const auto lastStep = std::floor((high - low) / granularity + 1.0e-3f);
    const auto step = std::min(std::round((std::clamp(width, low, high) - low) / granularity), lastStep);
    return std::min(low + step * granularity, high);
}

void ValidateViewport(const Context& context, const VkViewport& viewport) {
    Require(std::isfinite(viewport.minDepth) && std::isfinite(viewport.maxDepth), "non-finite viewport depth range");
    Require(context.depthRangeUnrestricted || (viewport.minDepth >= 0 && viewport.minDepth <= 1 && viewport.maxDepth >= 0 && viewport.maxDepth <= 1), "viewport depth outside [0, 1] requires VK_EXT_depth_range_unrestricted");
    Require(std::isfinite(viewport.x) && std::isfinite(viewport.y) && std::isfinite(viewport.width) && std::isfinite(viewport.height), "viewport arithmetic overflow");
    Require(viewport.width <= context.limits.maxViewportDimensions[0] && std::abs(viewport.height) <= context.limits.maxViewportDimensions[1], "viewport dimensions exceed device limits");
    Require(viewport.x >= context.limits.viewportBoundsRange[0] && viewport.x + viewport.width <= context.limits.viewportBoundsRange[1], "viewport X exceeds device bounds");
    Require(std::min(viewport.y, viewport.y + viewport.height) >= context.limits.viewportBoundsRange[0] && std::max(viewport.y, viewport.y + viewport.height) <= context.limits.viewportBoundsRange[1], "viewport Y exceeds device bounds");
}

bool ShadersWriteMemory(std::span<const CompiledShader> shaders) {
    const auto any = [](const ShaderRecompiler::ElementFlags& written, std::uint32_t count) { return written.size() < count || std::ranges::any_of(written, [](bool element) { return element; }); };
    for (const auto& shader : shaders) {
        if (shader.program == nullptr) continue;
        for (const auto& binding : shader.program->bindings) {
            switch (binding.role) {
            case ShaderRecompiler::DescriptorRole::GuestBuffers:
                if (binding.kind != ShaderRecompiler::DescriptorKind::UniformBuffer && binding.kind != ShaderRecompiler::DescriptorKind::UniformTexelBuffer && any(binding.bufferWritten, binding.count)) return true;
                break;
            case ShaderRecompiler::DescriptorRole::GuestImages:
                if (binding.kind == ShaderRecompiler::DescriptorKind::StorageImage && any(binding.imageWritten, binding.count)) return true;
                break;
            case ShaderRecompiler::DescriptorRole::ImageStorageTable:
                if (any(binding.imageWritten, binding.count)) return true;
                break;
            case ShaderRecompiler::DescriptorRole::Gds:
                return true;
            case ShaderRecompiler::DescriptorRole::BdaPagetable:
                if (shader.program->bdaWrites) return true;
                break;
            case ShaderRecompiler::DescriptorRole::GuestSamplers:
            case ShaderRecompiler::DescriptorRole::FaultBuffer:
            case ShaderRecompiler::DescriptorRole::FlattenedSrt:
            case ShaderRecompiler::DescriptorRole::ShaderData:
            case ShaderRecompiler::DescriptorRole::ImageTable:
            case ShaderRecompiler::DescriptorRole::SamplerTable:
            case ShaderRecompiler::DescriptorRole::ImageTableMap:
                break;
            }
        }
    }
    return false;
}

bool ShadersObserveVertexIndex(std::span<const CompiledShader> shaders) {
    return std::ranges::any_of(shaders, [](const CompiledShader& shader) {
        return shader.program != nullptr && shader.program->observesVertexIndex;
    });
}

bool SampleMaskAfterEarlyTests(const Context& context, const State& state, std::span<const CompiledShader> shaders) {
    if (!state.pixelEarlyZ || !PartialSampleMask(state) || !DepthStencilTests(state)) return false;
    if (UniformSampleMask(state) && !SampleMaskInShader(state, HostSampleLocationsFor(context, state).order, context.staticSampleMaskStopsShading)) return false;
    return std::ranges::any_of(shaders, [](const CompiledShader& shader) { return shader.stage == ShaderRecompiler::ShaderStage::Fragment && shader.program != nullptr && ShadersWriteMemory(std::span(&shader, 1)); });
}

std::vector<std::uint32_t> WithEarlyFragmentTests(std::span<const std::uint32_t> words) {
    Require(words.size() >= 5 && words[0] == spv::MagicNumber, "invalid fragment SPIR-V header");
    std::vector<std::uint32_t> out;
    out.reserve(words.size() + 3);
    out.insert(out.end(), words.begin(), words.begin() + 5);
    bool declared = false;
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> 16u;
        Require(count != 0 && count <= words.size() - cursor, "truncated fragment SPIR-V instruction");
        const auto op = static_cast<spv::Op>(words[cursor] & 0xffffu);
        out.insert(out.end(), words.begin() + static_cast<std::ptrdiff_t>(cursor), words.begin() + static_cast<std::ptrdiff_t>(cursor + count));
        if (!declared && op == spv::OpEntryPoint && count >= 3 && words[cursor + 1] == spv::ExecutionModelFragment) {
            out.insert(out.end(), {(3u << 16u) | static_cast<std::uint32_t>(spv::OpExecutionMode), words[cursor + 2], static_cast<std::uint32_t>(spv::ExecutionModeEarlyFragmentTests)});
            declared = true;
        }
        cursor += count;
    }
    Require(declared, "fragment SPIR-V has no entry point");
    return out;
}

void ValidateSampleMask(const Context& context, const State& state, std::span<const CompiledShader> shaders) {
    if (!PartialSampleMask(state)) return;
    const bool uniform = UniformSampleMask(state) && !SampleMaskInShader(state, HostSampleLocationsFor(context, state).order, context.staticSampleMaskStopsShading);
    for (const auto& shader : shaders) {
        if (shader.stage != ShaderRecompiler::ShaderStage::Fragment) continue;
        Require(shader.program != nullptr, "missing compiled fragment shader");
        if (uniform) Require(context.earlyFragmentSampleMaskTestBeforeSampleCounting || !DeclaresEarlyFragmentTests(*shader.program), "a sample mask with early fragment tests needs VkPhysicalDeviceMaintenance5Properties::earlyFragmentSampleMaskTestBeforeSampleCounting, which the device lacks");
    }
    if (!SampleMaskAfterEarlyTests(context, state, shaders)) return;
    const auto full = (1u << state.samples) - 1u;
    Require(std::ranges::all_of(state.quadSampleMask, [&](std::uint16_t mask) { return (mask & full) == 0u || (mask & full) == full; }), "a sample mask applied in the pixel shader, from a pixel program with early depth or stencil tests that writes memory, is unsupported when it removes some but not all samples of a pixel: the early tests would run the program for a pixel whose kept samples all fail them");
    if (!DepthStencilWrites(state)) return;
    const auto refusal = MaskedDepthRestoreRefusal(context, state);
    Require(refusal.empty(), "a sample mask applied in the pixel shader, from a pixel program with early depth or stencil tests that writes memory, is unsupported for this draw that writes depth or stencil: the early tests write them for the masked pixels, and " + refusal);
}

void ValidateLeadingSamples(const State& state, std::span<const CompiledShader> shaders) {
    if (!state.leadingSamples) return;
    for (const auto& shader : shaders) {
        if (shader.stage == ShaderRecompiler::ShaderStage::Fragment) Require(!ShadersWriteMemory(std::span(&shader, 1)), "a draw rasterized at the leading samples of a target with fewer samples than the rasterizer is unsupported when its pixel shader writes memory: pixels covered only by the dropped samples would run no pixel shader");
    }
}

namespace {

thread_local bool prebuilding = false;
thread_local bool prebuilt = false;

VkShaderStageFlags pushStagesOf(const Context& context) {
    return PreRasterizationPushStages(context.meshShader, context.tessellationShader, context.geometryShader);
}

constexpr std::size_t MaxColorWriteMasks = 8;

constexpr VkPipelineShaderStageRequiredSubgroupSizeCreateInfoEXT PixelWave32Subgroup{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO_EXT, nullptr, 32u};
constexpr VkPipelineShaderStageRequiredSubgroupSizeCreateInfoEXT MeshWave32Subgroup{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO_EXT, nullptr, 32u};

using ColorWriteMasks = std::array<VkColorComponentFlags, MaxColorWriteMasks>;

bool blendsAlternateTarget(const State& state, std::size_t exportIndex) {
    return state.blends[exportIndex].blendEnable && std::any_of(state.colors.begin(), state.colors.end(), [&](const ColorTarget& color) { return color.exportIndex == exportIndex && color.componentMapping == 0xecu; });
}

ColorWriteMasks channelWriteMasks(const State& state, std::span<const VkPipelineColorBlendAttachmentState> blends, bool secondChannel) {
    Require(blends.size() == state.blends.size() && blends.size() <= MaxColorWriteMasks, "color write masks disagree with the color attachments");
    ColorWriteMasks masks{};
    const bool alternateAlpha = SplitsAlternateAlpha(state);
    for (std::size_t index = 0; index < blends.size(); ++index) {
        auto mask = blends[index].colorWriteMask;
        if (alternateAlpha) {
            const bool split = blendsAlternateTarget(state, index);
            const VkColorComponentFlags green = VK_COLOR_COMPONENT_G_BIT;
            if (!split) mask = secondChannel ? 0u : mask;
            else mask &= secondChannel ? green : ~green;
        }
        masks[index] = mask;
    }
    for (const auto& merged : state.colors) {
        if (!merged.UnclampedBlend()) continue;
        Require(merged.exportIndex < state.blends.size(), "color export without a blend attachment");
        masks[merged.exportIndex] = 0;
    }
    return masks;
}

VkPipelineColorBlendAttachmentState keyedBlend(bool dynamicColorWriteMask, VkPipelineColorBlendAttachmentState blend) {
    if (dynamicColorWriteMask) blend.colorWriteMask = 0;
    return blend;
}

bool AvoidsInterlockEpilog(const Context& context, std::span<const CompiledShader> shaders) {
    return !context.orderedInterlockEpilogs && FragmentInterlock(shaders);
}

template<typename TValue>
void appendKey(std::vector<std::byte>& key, const TValue& value) {
    static_assert(std::is_trivially_copyable_v<TValue>);
    const auto bytes = std::as_bytes(std::span(&value, 1));
    key.insert(key.end(), bytes.begin(), bytes.end());
}

bool FallbackDepth16(const Context& context, const State& state) {
    return state.depth.has_value() && state.depth->format == VK_FORMAT_D16_UNORM_S8_UINT && HostDepthFormat(context, state.depth->format) != VK_FORMAT_D16_UNORM_S8_UINT;
}

bool QuantizesDepth16(const Context& context, const State& state) {
    return FallbackDepth16(context, state) && (state.depthTest || state.depthWrite);
}

RasterDepthClamp EffectiveDepthClamp(const Context& context, const State& state) {
    if (!context.depthClamp) return RasterDepthClamp::Disabled;
    if (state.depthClamp == RasterDepthClamp::WithClip && (!context.depthClipEnable || QuantizesDepth16(context, state))) return RasterDepthClamp::Disabled;
    return state.depthClamp;
}

std::uint32_t QuantizeDepth16Step(float value) {
    if (!(value > 0.0f)) return 0u;
    if (value >= 1.0f) return 65535u;
    return static_cast<std::uint32_t>(std::rint(value * 65535.0f));
}

std::pair<float, float> HostDepthBounds(const Context& context, const State& state) {
    if (!FallbackDepth16(context, state)) return {state.minDepthBounds, state.maxDepthBounds};
    const std::uint32_t minStep = QuantizeDepth16Step(state.minDepthBounds);
    const std::uint32_t maxStep = QuantizeDepth16Step(state.maxDepthBounds);
    if (minStep > maxStep) {
        return {static_cast<float>(minStep) * (1.0f / 65535.0f), static_cast<float>(maxStep) * (1.0f / 65535.0f)};
    }
    const float minBound = minStep == 0u ? 0.0f : (static_cast<float>(minStep) - 0.25f) * (1.0f / 65535.0f);
    const float maxBound = maxStep == 65535u ? 1.0f : (static_cast<float>(maxStep) + 0.25f) * (1.0f / 65535.0f);
    return {minBound, maxBound};
}

std::vector<std::uint32_t> QuantizeFragmentDepth16(const CompiledShader& shader, std::span<const std::uint32_t> words) {
    Require(words.size() >= 5 && words[0] == spv::MagicNumber && words[3] != 0, "invalid fragment SPIR-V header");
    std::uint32_t glslStd450Id = 0;
    std::uint32_t entryPointId = 0;
    bool earlyFragmentTests = false;
    bool depthReplacing = false;
    std::uint32_t fragDepthVar = 0;
    std::uint32_t fragCoordVar = 0;
    std::uint32_t f32Type = 0;
    std::uint32_t u32Type = 0;
    std::uint32_t v4f32Type = 0;
    std::uint32_t ptrInputV4F32 = 0;
    std::uint32_t ptrInputF32 = 0;
    std::uint32_t ptrOutputF32 = 0;
    std::uint32_t constU32_2 = 0;
    std::uint32_t const0 = 0;
    std::uint32_t const1 = 0;
    std::uint32_t const65535 = 0;
    std::uint32_t constInv65535 = 0;
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> 16u;
        Require(count != 0 && count <= words.size() - cursor, "truncated fragment SPIR-V instruction");
        const auto op = static_cast<spv::Op>(words[cursor] & 0xffffu);
        if (op == spv::OpFunction) break;
        if (op == spv::OpExtInstImport && count == 6 && words[cursor + 2] == 0x4c534c47u && words[cursor + 3] == 0x6474732eu && words[cursor + 4] == 0x3035342eu && words[cursor + 5] == 0u) glslStd450Id = words[cursor + 1];
        else if (op == spv::OpEntryPoint && count >= 3 && words[cursor + 1] == spv::ExecutionModelFragment) entryPointId = words[cursor + 2];
        else if (op == spv::OpExecutionMode && count >= 3) {
            if (words[cursor + 2] == spv::ExecutionModeEarlyFragmentTests) earlyFragmentTests = true;
            else if (words[cursor + 2] == spv::ExecutionModeDepthReplacing) depthReplacing = true;
        } else if (op == spv::OpDecorate && count == 4 && words[cursor + 2] == spv::DecorationBuiltIn) {
            if (words[cursor + 3] == spv::BuiltInFragDepth) fragDepthVar = words[cursor + 1];
            else if (words[cursor + 3] == spv::BuiltInFragCoord) fragCoordVar = words[cursor + 1];
        } else if (op == spv::OpTypeFloat && count == 3 && words[cursor + 2] == 32u) f32Type = words[cursor + 1];
        else if (op == spv::OpTypeInt && count == 4 && words[cursor + 2] == 32u && words[cursor + 3] == 0u) u32Type = words[cursor + 1];
        else if (op == spv::OpTypeVector && count == 4 && f32Type != 0 && words[cursor + 2] == f32Type && words[cursor + 3] == 4u) v4f32Type = words[cursor + 1];
        else if (op == spv::OpTypePointer && count == 4) {
            if (words[cursor + 2] == spv::StorageClassInput && v4f32Type != 0 && words[cursor + 3] == v4f32Type) ptrInputV4F32 = words[cursor + 1];
            else if (words[cursor + 2] == spv::StorageClassInput && f32Type != 0 && words[cursor + 3] == f32Type) ptrInputF32 = words[cursor + 1];
            else if (words[cursor + 2] == spv::StorageClassOutput && f32Type != 0 && words[cursor + 3] == f32Type) ptrOutputF32 = words[cursor + 1];
        } else if (op == spv::OpConstant && count == 4) {
            if (u32Type != 0 && words[cursor + 1] == u32Type && words[cursor + 3] == 2u) constU32_2 = words[cursor + 2];
            else if (f32Type != 0 && words[cursor + 1] == f32Type) {
                if (words[cursor + 3] == 0x00000000u) const0 = words[cursor + 2];
                else if (words[cursor + 3] == 0x3f800000u) const1 = words[cursor + 2];
                else if (words[cursor + 3] == 0x477fff00u) const65535 = words[cursor + 2];
                else if (words[cursor + 3] == 0x37800080u) constInv65535 = words[cursor + 2];
            }
        }
        cursor += count;
    }
    Require(entryPointId != 0, "fragment SPIR-V has no entry point");
    Require(!earlyFragmentTests || !ShadersWriteMemory(std::span(&shader, 1)), "early fragment tests with memory writes on a 16-bit depth target with stencil that the device stores in another depth format are not implemented");
    std::uint32_t nextId = words[3];
    const bool needGlslStd450 = glslStd450Id == 0;
    if (needGlslStd450) glslStd450Id = nextId++;
    const bool needF32Type = f32Type == 0;
    if (needF32Type) f32Type = nextId++;
    const bool needFragCoord = fragDepthVar == 0;
    bool needU32Type = false;
    bool needV4F32Type = false;
    bool needPtrInputV4F32 = false;
    bool needPtrInputF32 = false;
    bool needPtrOutputF32 = false;
    bool needConstU32_2 = false;
    bool createFragCoordVar = false;
    bool createFragDepthVar = false;
    if (needFragCoord) {
        if (u32Type == 0) {
            u32Type = nextId++;
            needU32Type = true;
        }
        if (v4f32Type == 0) {
            v4f32Type = nextId++;
            needV4F32Type = true;
        }
        if (ptrInputV4F32 == 0) {
            ptrInputV4F32 = nextId++;
            needPtrInputV4F32 = true;
        }
        if (ptrInputF32 == 0) {
            ptrInputF32 = nextId++;
            needPtrInputF32 = true;
        }
        if (ptrOutputF32 == 0) {
            ptrOutputF32 = nextId++;
            needPtrOutputF32 = true;
        }
        if (constU32_2 == 0) {
            constU32_2 = nextId++;
            needConstU32_2 = true;
        }
        if (fragCoordVar == 0) {
            fragCoordVar = nextId++;
            createFragCoordVar = true;
        }
        fragDepthVar = nextId++;
        createFragDepthVar = true;
    }
    const bool needConst0 = const0 == 0;
    if (needConst0) const0 = nextId++;
    const bool needConst1 = const1 == 0;
    if (needConst1) const1 = nextId++;
    const bool needConst65535 = const65535 == 0;
    if (needConst65535) const65535 = nextId++;
    const bool needConstInv65535 = constInv65535 == 0;
    if (needConstInv65535) constInv65535 = nextId++;
    const auto isPostAnnotation = [](spv::Op op) {
        switch (op) {
        case spv::OpCapability:
        case spv::OpExtension:
        case spv::OpExtInstImport:
        case spv::OpMemoryModel:
        case spv::OpEntryPoint:
        case spv::OpExecutionMode:
        case spv::OpExecutionModeId:
        case spv::OpString:
        case spv::OpSourceExtension:
        case spv::OpSource:
        case spv::OpSourceContinued:
        case spv::OpName:
        case spv::OpMemberName:
        case spv::OpModuleProcessed:
        case spv::OpDecorate:
        case spv::OpMemberDecorate:
        case spv::OpDecorationGroup:
        case spv::OpGroupDecorate:
        case spv::OpGroupMemberDecorate:
        case spv::OpDecorateId:
        case spv::OpDecorateString:
            return false;
        default:
            return true;
        }
    };
    std::vector<std::uint32_t> out;
    out.reserve(words.size() + 64);
    out.insert(out.end(), words.begin(), words.begin() + 5);
    std::size_t copied = 5;
    const auto flushTo = [&](std::size_t limit) {
        if (copied < limit) {
            out.insert(out.end(), words.begin() + static_cast<std::ptrdiff_t>(copied), words.begin() + static_cast<std::ptrdiff_t>(limit));
            copied = limit;
        }
    };
    const auto emitQuantizedStore = [&](std::uint32_t valueId, std::span<const std::uint32_t> storeTail) {
        const auto clamped = nextId++;
        const auto scaled = nextId++;
        const auto rounded = nextId++;
        const auto quantized = nextId++;
        out.insert(out.end(), {
            (8u << 16u) | static_cast<std::uint32_t>(spv::OpExtInst), f32Type, clamped, glslStd450Id, static_cast<std::uint32_t>(GLSLstd450FClamp), valueId, const0, const1,
            (5u << 16u) | static_cast<std::uint32_t>(spv::OpFMul), f32Type, scaled, clamped, const65535,
            (6u << 16u) | static_cast<std::uint32_t>(spv::OpExtInst), f32Type, rounded, glslStd450Id, static_cast<std::uint32_t>(GLSLstd450RoundEven), scaled,
            (5u << 16u) | static_cast<std::uint32_t>(spv::OpFMul), f32Type, quantized, rounded, constInv65535,
            ((3u + static_cast<std::uint32_t>(storeTail.size())) << 16u) | static_cast<std::uint32_t>(spv::OpStore), fragDepthVar, quantized
        });
        out.insert(out.end(), storeTail.begin(), storeTail.end());
    };
    bool emittedDecorations = !createFragCoordVar && !createFragDepthVar;
    bool emittedDeclarations = false;
    bool inEntryFunction = false;
    bool waitingForEntryInsert = false;
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> 16u;
        Require(count != 0 && count <= words.size() - cursor, "truncated fragment SPIR-V instruction");
        const auto op = static_cast<spv::Op>(words[cursor] & 0xffffu);
        if (op == spv::OpMemoryModel && needGlslStd450) {
            flushTo(cursor);
            out.insert(out.end(), {(6u << 16u) | static_cast<std::uint32_t>(spv::OpExtInstImport), glslStd450Id, 0x4c534c47u, 0x6474732eu, 0x3035342eu, 0u});
        }
        if (!emittedDecorations && isPostAnnotation(op)) {
            flushTo(cursor);
            emittedDecorations = true;
            if (createFragCoordVar) out.insert(out.end(), {(4u << 16u) | static_cast<std::uint32_t>(spv::OpDecorate), fragCoordVar, static_cast<std::uint32_t>(spv::DecorationBuiltIn), static_cast<std::uint32_t>(spv::BuiltInFragCoord)});
            if (createFragDepthVar) out.insert(out.end(), {(4u << 16u) | static_cast<std::uint32_t>(spv::OpDecorate), fragDepthVar, static_cast<std::uint32_t>(spv::DecorationBuiltIn), static_cast<std::uint32_t>(spv::BuiltInFragDepth)});
        }
        if (!emittedDeclarations && op == spv::OpFunction) {
            flushTo(cursor);
            emittedDeclarations = true;
            if (needF32Type) out.insert(out.end(), {(3u << 16u) | static_cast<std::uint32_t>(spv::OpTypeFloat), f32Type, 32u});
            if (needU32Type) out.insert(out.end(), {(4u << 16u) | static_cast<std::uint32_t>(spv::OpTypeInt), u32Type, 32u, 0u});
            if (needV4F32Type) out.insert(out.end(), {(4u << 16u) | static_cast<std::uint32_t>(spv::OpTypeVector), v4f32Type, f32Type, 4u});
            if (needPtrInputV4F32) out.insert(out.end(), {(4u << 16u) | static_cast<std::uint32_t>(spv::OpTypePointer), ptrInputV4F32, static_cast<std::uint32_t>(spv::StorageClassInput), v4f32Type});
            if (needPtrInputF32) out.insert(out.end(), {(4u << 16u) | static_cast<std::uint32_t>(spv::OpTypePointer), ptrInputF32, static_cast<std::uint32_t>(spv::StorageClassInput), f32Type});
            if (needPtrOutputF32) out.insert(out.end(), {(4u << 16u) | static_cast<std::uint32_t>(spv::OpTypePointer), ptrOutputF32, static_cast<std::uint32_t>(spv::StorageClassOutput), f32Type});
            if (needConstU32_2) out.insert(out.end(), {(4u << 16u) | static_cast<std::uint32_t>(spv::OpConstant), u32Type, constU32_2, 2u});
            if (needConst0) out.insert(out.end(), {(4u << 16u) | static_cast<std::uint32_t>(spv::OpConstant), f32Type, const0, 0x00000000u});
            if (needConst1) out.insert(out.end(), {(4u << 16u) | static_cast<std::uint32_t>(spv::OpConstant), f32Type, const1, 0x3f800000u});
            if (needConst65535) out.insert(out.end(), {(4u << 16u) | static_cast<std::uint32_t>(spv::OpConstant), f32Type, const65535, 0x477fff00u});
            if (needConstInv65535) out.insert(out.end(), {(4u << 16u) | static_cast<std::uint32_t>(spv::OpConstant), f32Type, constInv65535, 0x37800080u});
            if (createFragCoordVar) out.insert(out.end(), {(4u << 16u) | static_cast<std::uint32_t>(spv::OpVariable), ptrInputV4F32, fragCoordVar, static_cast<std::uint32_t>(spv::StorageClassInput)});
            if (createFragDepthVar) out.insert(out.end(), {(4u << 16u) | static_cast<std::uint32_t>(spv::OpVariable), ptrOutputF32, fragDepthVar, static_cast<std::uint32_t>(spv::StorageClassOutput)});
        }
        if (op == spv::OpEntryPoint) {
            if (needFragCoord) {
                const auto entrySpan = words.subspan(cursor, count);
                const bool addCoord = createFragCoordVar || std::find(entrySpan.begin() + 5, entrySpan.end(), fragCoordVar) == entrySpan.end();
                const bool addDepth = createFragDepthVar || std::find(entrySpan.begin() + 5, entrySpan.end(), fragDepthVar) == entrySpan.end();
                const std::uint32_t extra = (addCoord ? 1u : 0u) + (addDepth ? 1u : 0u);
                flushTo(cursor);
                out.push_back(((count + extra) << 16u) | static_cast<std::uint32_t>(spv::OpEntryPoint));
                out.insert(out.end(), words.begin() + static_cast<std::ptrdiff_t>(cursor + 1), words.begin() + static_cast<std::ptrdiff_t>(cursor + count));
                if (addCoord) out.push_back(fragCoordVar);
                if (addDepth) out.push_back(fragDepthVar);
                copied = cursor + count;
            }
            if (!depthReplacing) {
                flushTo(cursor + count);
                out.insert(out.end(), {(3u << 16u) | static_cast<std::uint32_t>(spv::OpExecutionMode), entryPointId, static_cast<std::uint32_t>(spv::ExecutionModeDepthReplacing)});
            }
            cursor += count;
            continue;
        }
        if (op == spv::OpExecutionMode && count >= 3 && (words[cursor + 2] == spv::ExecutionModeEarlyFragmentTests || words[cursor + 2] == spv::ExecutionModeDepthLess || words[cursor + 2] == spv::ExecutionModeDepthGreater)) {
            flushTo(cursor);
            copied = cursor + count;
            cursor += count;
            continue;
        }
        if (needFragCoord) {
            if (op == spv::OpFunction && count >= 3 && words[cursor + 2] == entryPointId) inEntryFunction = true;
            else if (op == spv::OpFunctionEnd) {
                inEntryFunction = false;
                waitingForEntryInsert = false;
            } else if (inEntryFunction && op == spv::OpLabel) {
                inEntryFunction = false;
                waitingForEntryInsert = true;
            } else if (waitingForEntryInsert && op != spv::OpVariable && op != spv::OpLine && op != spv::OpNoLine) {
                flushTo(cursor);
                const auto zPtr = nextId++;
                const auto zValue = nextId++;
                out.insert(out.end(), {
                    (5u << 16u) | static_cast<std::uint32_t>(spv::OpAccessChain), ptrInputF32, zPtr, fragCoordVar, constU32_2,
                    (4u << 16u) | static_cast<std::uint32_t>(spv::OpLoad), f32Type, zValue, zPtr
                });
                emitQuantizedStore(zValue, {});
                break;
            }
        } else if (op == spv::OpStore && count >= 3 && words[cursor + 1] == fragDepthVar) {
            flushTo(cursor);
            emitQuantizedStore(words[cursor + 2], words.subspan(cursor + 3, count - 3));
            copied = cursor + count;
            cursor += count;
            continue;
        }
        cursor += count;
    }
    flushTo(words.size());
    out[3] = nextId;
    return out;
}

bool narrowLibraryKeysNow() {
    return !RuntimeSwitches::Set(RuntimeSwitch::WideLibraryKeys);
}

bool shadesPerSample(const ShaderRecompiler::RecompileResult& program) {
    const auto words = program.spirv.Words();
    if (words.size() < 5) return true;
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> 16u;
        if (count == 0 || count > words.size() - cursor) return true;
        if (static_cast<spv::Op>(words[cursor] & 0xffffu) == spv::OpDecorate && count >= 3) {
            const auto decoration = words[cursor + 2];
            if (decoration == spv::DecorationSample) return true;
            if (decoration == spv::DecorationBuiltIn && count >= 4 && (words[cursor + 3] == spv::BuiltInSampleId || words[cursor + 3] == spv::BuiltInSamplePosition)) return true;
        }
        cursor += count;
    }
    return false;
}

PipelineLibraryPath libraryRefusal(const Context& context, const State& state, std::span<const CompiledShader> shaders) {
    using Path = PipelineLibraryPath;
    if (!context.graphicsPipelineLibrary) return Path::Unsupported;
    if (state.rasterizerDiscard) return Path::RasterizerDiscard;
    if (context.pipelineExecutableInfo) return Path::ExecutableInfo;
    if (state.stages.tessellation && !context.tessellationPipelineCache) return Path::TessellationWithoutCache;
    if (state.depthBiasPerFace) return Path::DepthBiasPerFace;
    if (state.rectList) return Path::RectList;
    if (DrawsLinePrimitives(state)) return Path::LinePrimitives;
    if (BarycentricPatches(state, shaders)) return Path::BarycentricPatches;
    if (SplitsAlternateAlpha(state)) return Path::AlternateAlpha;
    if (std::ranges::any_of(shaders, [](const CompiledShader& shader) { return shader.program != nullptr && shader.program->functionLdsBuffer; })) return Path::FunctionLdsBuffer;
    if (UsesMeshWindow(shaders)) return Path::MeshWindow;
    if (AvoidsInterlockEpilog(context, shaders)) return Path::InterlockEpilog;
    return Path::Library;
}

PipelineLibraryPath libraryKeys(PipelineLibraryKeys& keys, const Context& context, const State& state, const VertexInputLayout& input, const PipelineSetLayouts& resources, std::span<const CompiledShader> shaders, bool narrow) {
    using Stage = ShaderRecompiler::ShaderStage;
    if (const auto refusal = libraryRefusal(context, state, shaders); refusal != PipelineLibraryPath::Library) return refusal;
    keys = {};
    constexpr auto heapSets = ((1u << (ShaderRecompiler::BindlessImageAbi::HeapDescriptorSet + 1u)) - 1u) & ~3u;
    const auto heapStages = BindlessHeapStages(shaders);
    const auto heapKey = [&](std::vector<std::byte>& key) {
        const auto& heap = context.bindlessTable->Heap();
        appendKey(key, heapStages);
        appendKey(key, heap.Capacity(DescriptorHeap::Array::Samplers));
        appendKey(key, heap.Capacity(DescriptorHeap::Array::SampledImages));
        appendKey(key, heap.Capacity(DescriptorHeap::Array::StorageImages));
    };
    for (const auto& shader : shaders) {
        const auto identity = shader.program->Identity();
        if (shader.stage == Stage::Geometry) return PipelineLibraryPath::GeometryStage;
        if (shader.stage == Stage::Compute) return PipelineLibraryPath::Unsupported;
        if (identity.Empty()) return PipelineLibraryPath::EmptyIdentity;
        auto& key = shader.stage == Stage::Fragment ? keys.fragmentShader : keys.preRasterization;
        appendKey(key, shader.stage);
        appendKey(key, identity.low);
        appendKey(key, identity.high);
        appendKey(key, KeyedPushOffset(shader));
        appendKey(key, state.meshLayerBase);
        appendKey(key, state.meshLayerCount);
        if (shader.stage == Stage::Fragment) appendKey(key, !state.countsSamples && ShadersCountSamples(std::span<const CompiledShader>(&shader, 1u)));
        if (resources.split) {
            auto& sets = shader.stage == Stage::Fragment ? keys.fragmentSets : keys.preRasterizationSets;
            for (const auto& binding : shader.program->bindings) {
                Require(binding.descriptorSet < 2u, "split pipeline library descriptor set exceeds two slots");
                sets |= 1u << binding.descriptorSet;
            }
        }
    }
    if (resources.split) {
        const auto unused = 3u & ~(keys.preRasterizationSets | keys.fragmentSets);
        keys.preRasterizationSets |= unused & 1u;
        keys.fragmentSets |= unused & 2u;
        if (heapStages != 0u) {
            keys.preRasterizationSets |= heapSets;
            keys.fragmentSets |= heapSets;
        }
    }
    for (const auto& binding : input.bindings) {
        appendKey(keys.vertexInput, binding.binding);
        appendKey(keys.vertexInput, binding.stride);
        appendKey(keys.vertexInput, binding.inputRate);
    }
    appendKey(keys.vertexInput, input.attributes.size());
    for (const auto& attribute : input.attributes) {
        appendKey(keys.vertexInput, attribute.location);
        appendKey(keys.vertexInput, attribute.binding);
        appendKey(keys.vertexInput, attribute.format);
        appendKey(keys.vertexInput, attribute.offset);
    }
    appendKey(keys.vertexInput, state.topology);
    appendKey(keys.vertexInput, state.primitiveRestart);
    appendKey(keys.preRasterization, state.provokingVertexMode);
    appendKey(keys.preRasterization, ViewportCount(state));
    appendKey(keys.preRasterization, state.polygonMode);
    appendKey(keys.preRasterization, state.lineWidth);
    appendKey(keys.preRasterization, state.negativeOneToOne);
    appendKey(keys.preRasterization, EffectiveDepthClamp(context, state));
    appendKey(keys.preRasterization, state.conservativeRasterization);
    if (!narrow || !context.dynamicDepthBiasEnable) appendKey(keys.preRasterization, state.depth.has_value() && state.depthBias);
    appendKey(keys.preRasterization, state.stages.tessellation.has_value());
    if (state.stages.tessellation) appendKey(keys.preRasterization, state.stages.tessellation->inputControlPoints);
    keys.narrow = narrow;
    keys.fragmentPerSample = state.perSampleShading || std::ranges::any_of(shaders, [](const CompiledShader& shader) { return shader.stage == Stage::Fragment && shadesPerSample(*shader.program); });
    appendKey(keys.preRasterization, narrow);
    appendKey(keys.fragmentShader, narrow);
    const bool fragmentSamples = !narrow || keys.fragmentPerSample;
    appendKey(keys.fragmentShader, fragmentSamples);
    const auto sampleKey = [&](const auto& value) {
        if (fragmentSamples) appendKey(keys.fragmentShader, value);
        appendKey(keys.fragmentOutput, value);
    };
    sampleKey(state.samples);
    sampleKey(state.perSampleShading);
    sampleKey(state.mergedCoverage);
    sampleKey(state.truncatedCoverage);
    const auto sampleLocationsEnabled = ValidateSampleLocations(context, state);
    sampleKey(sampleLocationsEnabled);
    sampleKey(state.customSampleLocations);
    if (state.customSampleLocations) {
        sampleKey(state.sampleLocationGrid);
        const auto grid = SampleLocationGrid(state);
        for (std::uint32_t pixel = 0; pixel < grid.width * grid.height; ++pixel) {
            for (std::uint32_t sample = 0; sample < state.samples; ++sample) sampleKey(state.sampleLocations[pixel * 8u + sample]);
        }
    }
    for (const auto& blend : state.blends) appendKey(keys.fragmentOutput, keyedBlend(context.dynamicColorWriteMask, blend));
    appendKey(keys.fragmentOutput, state.colorRop);
    for (const auto value : state.blendConstants) appendKey(keys.fragmentOutput, value);
    appendKey(keys.renderPass, state.blends.size());
    for (const auto& color : state.colors) {
        appendKey(keys.renderPass, color.format);
        appendKey(keys.renderPass, color.exportIndex);
        appendKey(keys.renderPass, color.partialWriteMask != 0u);
    }
    appendKey(keys.renderPass, state.depth.has_value());
    if (state.depth) {
        appendKey(keys.renderPass, state.depth->format);
        appendKey(keys.renderPass, HostDepthFormat(context, state.depth->format));
    }
    appendKey(keys.fragmentShader, QuantizesDepth16(context, state));
    appendKey(keys.fragmentShader, SampleMaskAfterEarlyTests(context, state, shaders));
    sampleKey(HostSampleMask(state));
    for (auto* key : {&keys.fragmentShader, &keys.fragmentOutput}) {
        appendKey(*key, context.sampleLocationSampleCounts);
        appendKey(*key, context.sampleLocationGridSampleCounts);
        appendKey(*key, context.storageImageMultisample);
        appendKey(*key, context.shaderStencilExport);
    }
    if (!resources.split) {
        appendKey(keys.layout, pushStagesOf(context));
        for (const auto word : resources.mainKey) appendKey(keys.layout, word);
        if (heapStages != 0u) heapKey(keys.layout);
        keys.preRasterizationLayout = keys.fragmentLayout = keys.layout;
        return PipelineLibraryPath::Library;
    }
    const auto splitKey = [&](std::vector<std::byte>& key, std::uint32_t sets) {
        appendKey(key, ~0u);
        appendKey(key, sets);
        appendKey(key, pushStagesOf(context));
        if ((sets & 1u) != 0u) {
            appendKey(key, resources.mainKey.size());
            for (const auto word : resources.mainKey) appendKey(key, word);
        }
        if ((sets & 2u) != 0u) {
            appendKey(key, resources.fragmentKey.size());
            for (const auto word : resources.fragmentKey) appendKey(key, word);
        }
        if ((sets & heapSets) != 0u) heapKey(key);
    };
    splitKey(keys.layout, heapStages != 0u ? 3u | heapSets : 3u);
    splitKey(keys.preRasterizationLayout, keys.preRasterizationSets);
    splitKey(keys.fragmentLayout, keys.fragmentSets);
    return PipelineLibraryPath::Library;
}

thread_local bool buildingRequest = false;
thread_local const void* requestClaim = nullptr;
std::atomic<void (*)()> handoverRunningHookForTest{nullptr};
std::atomic<std::uint64_t> pipelinesConstructed{0};
std::atomic<std::uint64_t> pipelinesConstructedForRequests{0};

}

GraphicsStageCreateInfos GraphicsStageInfos(const Context& context, const State& state, std::span<const CompiledShader> shaders) {
    GraphicsStageCreateInfos infos;
    infos.specializations.reserve(shaders.size());
    for (const auto& shader : shaders) {
        Require(shader.program != nullptr, "a graphics stage has no compiled program");
        const bool counts = context.shaderSampleCounter != nullptr && (state.countsSamples || shader.stage != ShaderRecompiler::ShaderStage::Fragment);
        infos.specializations.emplace_back(*shader.program, context.atomicLockTable, counts ? context.shaderSampleCounter->DeviceAddress() : 0u, state.meshLayerBase, state.meshLayerCount);
    }
    for (std::size_t i = 0; i < shaders.size(); ++i) {
        if (state.rasterizerDiscard && shaders[i].stage == ShaderRecompiler::ShaderStage::Fragment) continue;
        const auto& shader = *shaders[i].program;
        VkPipelineShaderStageCreateInfo stage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        stage.stage = VulkanStage(shaders[i].stage);
        stage.pName = "main";
        if (shaders[i].stage == ShaderRecompiler::ShaderStage::Mesh && context.meshWave32 && shader.hostSubgroupSize == 32u) stage.pNext = &MeshWave32Subgroup;
        if (shaders[i].stage == ShaderRecompiler::ShaderStage::Fragment && context.pixelWave32 && shader.hostSubgroupSize == 32u) stage.pNext = &PixelWave32Subgroup;
        stage.pSpecializationInfo = infos.specializations[i].Info();
        infos.stages.push_back(stage);
        infos.shaders.push_back(i);
    }
    return infos;
}

Pipeline::Pipeline(const Context& context, const State& state, const VertexInputLayout& vertexInput, const ShaderResources& resources, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout) : Pipeline(context, state, vertexInput, resources.SetLayouts(), shaders, attachmentLayout) {}

Pipeline::Pipeline(const Context& context, const State& state, const VertexInputLayout& vertexInput, const PipelineSetLayouts& resources, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout) : context(context), _modules(shaders.size()), attachments(state.colors.size() + (state.depth ? 1u : 0u)), colorAttachments(state.colors.size()), depthBounds(state.depth.has_value() && state.depthBoundsTest && !state.rasterizerDiscard), depthBias(state.depth.has_value() && state.depthBias), dynamicColorWriteMask(context.dynamicColorWriteMask && !AvoidsInterlockEpilog(context, shaders) && !state.rasterizerDiscard), staticDiscard(state.rasterizerDiscard), dynamicRendering(context.graphicsPipelineLibrary) {
    const HostStall::Scope stall;
    const auto renderOverride = CurrentRenderOverride();
    overrideNoCull = renderOverride.disableCull;
    overrideNoDepthTest = renderOverride.disableDepthTest;
    overrideDepthWrite = renderOverride.forceDepthWrite;
    PerformanceTimer timing("Vulkan.GraphicsPipeline");
    if (!prebuilding) pipelinesConstructed.fetch_add(1, std::memory_order_relaxed);
    if (!prebuilding && buildingRequest) pipelinesConstructedForRequests.fetch_add(1, std::memory_order_relaxed);
    for (const auto& color : state.colors) boundAttachments.push_back(color.partialWriteMask == 0u);
    if (state.depth) boundAttachments.push_back(true);
    sampleLocationsEnabled = ValidateSampleLocations(context, state);
    const auto host = HostSampleLocationsFor(context, state);
    sampleLocationGrid = host.grid;
    sampleOrder = host.order;
    // A cached pipeline may outlive its device's teardown (see ClearCachedPipelines); it must not keep
    // the buffer pool, which is reset with the device, alive past it.
    this->context.bufferPool.reset();
    Require(state.blends.size() == (state.colors.empty() ? 0u : state.colors.back().exportIndex + 1u) && state.colors.size() <= state.blends.size(), "blend states do not match decoded color state");
    Require(state.blends.size() <= context.limits.maxColorAttachments, "color targets exceed device attachment limits");
    const bool boundColor = std::ranges::any_of(state.colors, [](const ColorTarget& color) { return color.partialWriteMask == 0u; });
    Require((state.hasColorTarget && (boundColor || state.colors.empty() || state.depth.has_value())) || (context.limits.framebufferNoAttachmentsSampleCounts & static_cast<VkSampleCountFlagBits>(state.samples)) != 0, "device does not support rendering without attachments at the draw's sample count");
    Require(state.samples == 1 || !state.depth.has_value() || (context.limits.framebufferDepthSampleCounts & static_cast<VkSampleCountFlagBits>(state.samples)) != 0, "device does not support depth targets with the draw's sample count");
    Require(!depthBounds || context.depthBounds, "device does not support the depth bounds test");
    Require(!depthBias || state.depthBiasClamp == 0.0f || context.depthBiasClamp, "device does not support depth bias clamping");
    Require(!state.dualSourceBlend || (context.dualSrcBlend && state.blends.size() <= context.limits.maxFragmentDualSrcAttachments), "device does not support dual-source blending into this many attachments");
    Require(state.reversedBlend == 0 || (context.dualSrcBlend && state.blends.size() <= context.limits.maxFragmentDualSrcAttachments), "blending into a color target with a reversed component order through a second source color needs dual-source blending, which the device does not support");
    Require(LogicOpFromRop(state.colorRop) == VK_LOGIC_OP_COPY || context.logicOp, "device does not support color logic operations");
    Require(LogicOpFromRop(state.colorRop) == VK_LOGIC_OP_COPY || std::ranges::all_of(state.colors, [](const ColorTarget& color) { return LogicOpFormat(color.format); }), "color logic operations on a color target that is not a normalized or integer format are not implemented");
    Require(!state.negativeOneToOne || context.depthClipControl, "negative-one-to-one depth clipping requires VK_EXT_depth_clip_control with depthClipControl enabled");
    Require(!state.perSampleShading || context.sampleRateShading, "per-sample pixel shading requires the sampleRateShading device feature");
    Require(!state.mergedCoverage || (context.mergedCoverageSampleCounts & state.samples) != 0, "an overrasterized draw (a multisampled rasterizer into one-sample color targets) requires VK_NV_framebuffer_mixed_samples with merged coverage reduction");
    Require(!(state.vertexPoints || (state.stages.mesh.has_value() && state.stages.mesh->outputPrimitiveSize == 1u)) || context.largePoints || (state.pointSize == 1.0f && ((state.paClVsOutCntl & (1u << 16u)) == 0 || (state.pointSizeMin == 1.0f && state.pointSizeMax == 1.0f))), "points of a size other than one pixel require the largePoints device feature");
    const bool sampleZeroColor = DrawsSampleZeroColor(context, state);
    const bool truncatedAttachments = state.truncatedCoverage && !sampleZeroColor;
    if (sampleZeroColor) {
        if (const auto refusal = SampleZeroColorRefusal(context, state); !refusal.empty()) RefuseSampleZeroColor(refusal);
    }
    Require(state.conservativeRasterization == VK_CONSERVATIVE_RASTERIZATION_MODE_DISABLED_EXT || context.conservativeRasterization, "conservative rasterization requires VK_EXT_conservative_rasterization with at most 1/256 pixel of overestimation and degenerate triangles rasterized");
    ValidateProvokingVertex(context, state, shaders);
    if (state.rectList) Require(context.tessellationShader && context.limits.maxTessellationPatchSize >= 4, "rect-list requires tessellation with four output control points");
    const bool barycentricPatches = BarycentricPatches(state, shaders);
    const bool generatedAfterVertex = GeneratedAfterVertex(state, shaders);
    if (barycentricPatches) Require(context.tessellationShader && ((state.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST && (!state.primitiveRestart || !context.primitiveListRestart)) || state.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP), "emulated barycentrics through tessellation require a triangle list or strip, with primitive restart in a list only on a device without VK_EXT_primitive_topology_list_restart");
    if (std::any_of(shaders.begin(), shaders.end(), [](const CompiledShader& shader) { return shader.stage == ShaderRecompiler::ShaderStage::Geometry; })) Require(context.geometryShader, "device does not support geometry shaders");
    if (state.stages.tessellation) {
        Require(context.tessellationShader, "device does not support tessellation shaders");
        Require(state.stages.tessellation->inputControlPoints <= context.limits.maxTessellationPatchSize && state.stages.tessellation->outputControlPoints <= context.limits.maxTessellationPatchSize, "tessellation patch exceeds device limits");
    }
    const bool meshCompute = MeshDrawRunsAsCompute(context, state);
    if (meshCompute) {
        Require(std::ranges::none_of(shaders, [](const CompiledShader& shader) { return shader.stage == ShaderRecompiler::ShaderStage::Mesh; }), "a mesh program compiled for the compute fallback reached a graphics pipeline as a mesh stage");
        const auto& mesh = *state.stages.mesh;
        const auto invocations = state.stages.vertexWaveSize == 64u && context.subgroup.subgroupSize == 32u ? mesh.threadsPerGroup / 2u : mesh.threadsPerGroup;
        const auto& meshProgram = shaders.empty() ? nullptr : shaders.front().program;
        const auto emitsLayer = meshProgram != nullptr && ShaderRecompiler::MeshRecordLayer(meshProgram->meshRecordLayout);
        const auto emittedWorkgroupBytes = 8ull + (emitsLayer ? 4ull * mesh.maxVertices : 0ull) + (meshProgram != nullptr && meshProgram->ldsLock ? 4ull : 0ull);
        Require(invocations <= context.limits.maxComputeWorkGroupInvocations && invocations <= context.limits.maxComputeWorkGroupSize[0] && static_cast<std::uint64_t>(mesh.ldsSizeDwords) * 4 + emittedWorkgroupBytes <= context.limits.maxComputeSharedMemorySize, "mesh workgroup run as compute exceeds device limits");
    } else if (state.stages.mesh) {
        const auto& mesh = *state.stages.mesh;
        const auto invocations = state.stages.vertexWaveSize == 64u && context.subgroup.subgroupSize == 32u ? mesh.threadsPerGroup / 2u : mesh.threadsPerGroup;
        ValidateMeshLimits(context, mesh, invocations);
    }
    const auto pushStages = DrawPushStages(PushConstantStages(shaders), state.tessellationCapture != nullptr && !state.stages.mesh) | (meshCompute ? VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_VERTEX_BIT : 0u);
    Require(pushStages == 0 || context.limits.maxPushConstantsSize >= PushBlockBytes(dynamicRendering), "graphics push constant range exceeds device limit");
    if (dynamicRendering) {
        for (const auto& shader : shaders) Require(shader.program->pushConstants.empty() || (shader.pushConstantOffset >= PipelinePushSlotBytes) == (shader.stage == ShaderRecompiler::ShaderStage::Fragment), "a stage's push constants lie outside its push constant slot");
    }
    try {
        PipelineLibraryShaderBytes shaderBytes;
        std::vector<ShaderRecompiler::SharedSpirv::Lease> leases;
        leases.reserve(shaders.size());
        const bool quantizeDepth16 = QuantizesDepth16(context, state);
        const bool maskAfterEarlyTests = SampleMaskAfterEarlyTests(context, state, shaders);
        Require(!quantizeDepth16 || !maskAfterEarlyTests, "a sample mask applied in the pixel shader, from a pixel program with early depth or stencil tests that writes memory, is not implemented on a 16-bit depth target with stencil that the device stores in another depth format");
        for (std::uint32_t i = 0; i < shaders.size(); ++i) {
            const auto& shader = *shaders[i].program;
            const bool fragment = shaders[i].stage == ShaderRecompiler::ShaderStage::Fragment;
            const auto& leased = leases.emplace_back(shader.spirv.Words());
            const auto patched = generatedAfterVertex && shaders[i].stage == ShaderRecompiler::ShaderStage::Vertex ? ShaderRecompiler::RelocateVertexOutputs(leased) : quantizeDepth16 && fragment ? QuantizeFragmentDepth16(shaders[i], leased) : maskAfterEarlyTests && fragment && !DeclaresEarlyFragmentTests(shader) ? WithEarlyFragmentTests(leased) : std::vector<std::uint32_t>{};
            const std::span<const std::uint32_t> words = patched.empty() ? std::span<const std::uint32_t>(leased) : std::span<const std::uint32_t>(patched);
            _modules[i] = CreateShaderModule(context, words.data(), words.size_bytes(), "vkCreateShaderModule graphics");
            (fragment ? shaderBytes.fragment : shaderBytes.preRasterization) += words.size_bytes();
        }
        auto stageInfos = GraphicsStageInfos(context, state, shaders);
        auto& stages = stageInfos.stages;
        for (std::size_t index = 0; index < stages.size(); ++index) stages[index].module = _modules[stageInfos.shaders[index]];
        std::optional<VkPipelineShaderStageCreateInfo> computeStage;
        VkPipelineShaderStageRequiredSubgroupSizeCreateInfoEXT computeSubgroup{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO_EXT};
        for (std::size_t index = 0; index < stages.size(); ++index) {
            if (shaders[stageInfos.shaders[index]].stage != ShaderRecompiler::ShaderStage::Compute) continue;
            Require(meshCompute, "a compute stage in a graphics pipeline runs only a mesh program");
            Require(!computeStage.has_value(), "a graphics pipeline has more than one compute stage");
            computeStage = stages[index];
            const auto subgroupSize = shaders[stageInfos.shaders[index]].program->hostSubgroupSize;
            if (context.computeWave32 && (subgroupSize == 32u || subgroupSize > context.maxComputeSubgroupSize)) computeSubgroup.requiredSubgroupSize = std::min(subgroupSize, context.maxComputeSubgroupSize);
            if (computeSubgroup.requiredSubgroupSize != 0u) computeStage->pNext = &computeSubgroup;
            stages.erase(stages.begin() + index);
            stageInfos.shaders.erase(stageInfos.shaders.begin() + index);
            break;
        }
        if (std::ranges::any_of(shaders, [](const CompiledShader& shader) { return shader.program != nullptr && !shader.program->stencilReferences.empty(); })) {
            for (std::size_t index = 0; index < stages.size(); ++index) {
                if (shaders[stageInfos.shaders[index]].stage != ShaderRecompiler::ShaderStage::Vertex) continue;
                Require(stages[index].flags == 0u && stages[index].pNext == nullptr, "stencil replay vertex stage allows varying subgroup size");
            }
        }
        // A descriptor set layout with the same bindings as this one is compatible with the pipeline
        // layout, so later draws bind their own ShaderResources' set under it.
        const bool pixelLds = std::ranges::any_of(shaders, [](const CompiledShader& shader) { return shader.program != nullptr && shader.program->functionLdsBuffer; });
        const bool meshWindow = UsesMeshWindow(shaders);
        const auto pixelLdsLayouts = pixelLds || meshWindow ? PixelFunctionLdsSetLayouts(context) : PixelFunctionLdsLayouts{};
        std::array<VkDescriptorSetLayout, ShaderRecompiler::BindlessImageAbi::HeapDescriptorSet + 1u> setLayouts{resources.main, (pixelLds || meshWindow) && !resources.split ? pixelLdsLayouts.empty : resources.fragment, pixelLds ? pixelLdsLayouts.buffer : pixelLdsLayouts.empty, meshWindow ? MeshWindowSetLayout(context) : VK_NULL_HANDLE};
        const VkPushConstantRange push{pushStages, 0, PipelinePushSlotBytes};
        const std::array<VkPushConstantRange, 2> slots{{{pushStagesOf(context), 0, PipelinePushSlotBytes}, {VK_SHADER_STAGE_FRAGMENT_BIT, PipelinePushSlotBytes, PipelinePushSlotBytes}}};
        VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layoutInfo.flags = pixelLds || meshWindow || !resources.split ? 0 : VK_PIPELINE_LAYOUT_CREATE_INDEPENDENT_SETS_BIT_EXT;
        layoutInfo.setLayoutCount = meshWindow ? 4u : pixelLds ? 3u : resources.split ? 2u : 1u;
        heapStages = BindlessHeapStages(shaders);
        if (heapStages != 0u) {
            Require(context.bindlessTable != nullptr, "a bindless image draw needs the device's descriptor heap (APS5_BINDLESS_IMAGES=1 on a device that supports it)");
            auto& heap = context.bindlessTable->Heap();
            for (std::uint32_t set = 0; set < ShaderRecompiler::BindlessImageAbi::HeapDescriptorSet; ++set) {
                if (setLayouts[set] == VK_NULL_HANDLE || set >= layoutInfo.setLayoutCount) setLayouts[set] = heap.EmptyLayout();
            }
            setLayouts[ShaderRecompiler::BindlessImageAbi::HeapDescriptorSet] = heap.Layout(heapStages);
            layoutInfo.setLayoutCount = ShaderRecompiler::BindlessImageAbi::HeapDescriptorSet + 1u;
        }
        layoutInfo.pSetLayouts = setLayouts.data();
        layoutInfo.pushConstantRangeCount = dynamicRendering ? static_cast<std::uint32_t>(slots.size()) : pushStages != 0 ? 1 : 0;
        layoutInfo.pPushConstantRanges = dynamicRendering ? slots.data() : pushStages != 0 ? &push : nullptr;
        Check(context.Function<PFN_vkCreatePipelineLayout>("vkCreatePipelineLayout")(context.device, &layoutInfo, nullptr, &layout), "vkCreatePipelineLayout graphics");
        std::vector<VkAttachmentDescription> colors;
        std::vector<VkAttachmentReference> references(state.blends.size(), VkAttachmentReference{VK_ATTACHMENT_UNUSED, attachmentLayout});
        for (std::uint32_t index = 0; index < state.colors.size(); ++index) {
            if (state.colors[index].partialWriteMask != 0u) continue;
            VkAttachmentDescription color{};
            color.format = state.colors[index].format;
            color.samples = state.mergedCoverage || truncatedAttachments ? VK_SAMPLE_COUNT_1_BIT : static_cast<VkSampleCountFlagBits>(state.samples);
            color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            color.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            color.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            color.initialLayout = attachmentLayout;
            color.finalLayout = attachmentLayout;
            references.at(state.colors[index].exportIndex) = {static_cast<std::uint32_t>(colors.size()), attachmentLayout};
            colors.push_back(color);
        }
        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = static_cast<std::uint32_t>(references.size());
        subpass.pColorAttachments = references.empty() ? nullptr : references.data();
        const VkAttachmentReference depthReference{static_cast<std::uint32_t>(colors.size()), VK_IMAGE_LAYOUT_GENERAL};
        if (state.depth) {
            VkAttachmentDescription depth{};
            depth.format = HostDepthFormat(context, state.depth->format);
            depth.samples = static_cast<VkSampleCountFlagBits>(state.samples);
            depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            depth.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            depth.stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE;
            depth.initialLayout = VK_IMAGE_LAYOUT_GENERAL;
            depth.finalLayout = VK_IMAGE_LAYOUT_GENERAL;
            colors.push_back(depth);
            subpass.pDepthStencilAttachment = &depthReference;
        }
        std::vector<VkFormat> renderingColors(state.blends.size(), VK_FORMAT_UNDEFINED);
        for (const auto& color : state.colors) {
            if (color.partialWriteMask == 0u) renderingColors.at(color.exportIndex) = color.format;
        }
        VkPipelineRenderingCreateInfoKHR rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR};
        rendering.colorAttachmentCount = static_cast<std::uint32_t>(renderingColors.size());
        rendering.pColorAttachmentFormats = renderingColors.empty() ? nullptr : renderingColors.data();
        const std::vector<VkSampleCountFlagBits> mergedColorSamples(renderingColors.size(), VK_SAMPLE_COUNT_1_BIT);
        VkAttachmentSampleCountInfoNV attachmentSamples{VK_STRUCTURE_TYPE_ATTACHMENT_SAMPLE_COUNT_INFO_NV};
        attachmentSamples.colorAttachmentCount = static_cast<std::uint32_t>(mergedColorSamples.size());
        attachmentSamples.pColorAttachmentSamples = mergedColorSamples.empty() ? nullptr : mergedColorSamples.data();
        if (truncatedAttachments) attachmentSamples.depthStencilAttachmentSamples = static_cast<VkSampleCountFlagBits>(state.samples);
        if (state.mergedCoverage || truncatedAttachments) rendering.pNext = &attachmentSamples;
        if (state.depth) {
            rendering.depthAttachmentFormat = HostDepthFormat(context, state.depth->format);
            if (HasStencil(state.depth->format)) rendering.stencilAttachmentFormat = rendering.depthAttachmentFormat;
        }
        if (dynamicRendering) {
            depthFormat = state.depth ? HostDepthFormat(context, state.depth->format) : VK_FORMAT_UNDEFINED;
            colorSlots.assign(state.blends.size(), ~0u);
            for (std::uint32_t index = 0; index < state.colors.size(); ++index) {
                if (state.colors[index].partialWriteMask == 0u) colorSlots.at(state.colors[index].exportIndex) = index;
            }
        }
        VkRenderPassCreateInfo passInfo{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        passInfo.attachmentCount = static_cast<std::uint32_t>(colors.size());
        passInfo.pAttachments = colors.empty() ? nullptr : colors.data();
        passInfo.subpassCount = 1;
        passInfo.pSubpasses = &subpass;
        if (!dynamicRendering) Check(context.Function<PFN_vkCreateRenderPass>("vkCreateRenderPass")(context.device, &passInfo, nullptr, &renderPass), "vkCreateRenderPass");
        VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        input.vertexBindingDescriptionCount = static_cast<std::uint32_t>(vertexInput.bindings.size());
        input.pVertexBindingDescriptions = vertexInput.bindings.data();
        input.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(vertexInput.attributes.size());
        input.pVertexAttributeDescriptions = vertexInput.attributes.data();
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        const bool patches = BarycentricPatches(state, shaders);
        assembly.topology = patches ? VK_PRIMITIVE_TOPOLOGY_PATCH_LIST : state.topology;
        const bool listTopology = state.topology == VK_PRIMITIVE_TOPOLOGY_POINT_LIST || state.topology == VK_PRIMITIVE_TOPOLOGY_LINE_LIST || state.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        assembly.primitiveRestartEnable = !patches && state.primitiveRestart && (!listTopology || context.primitiveListRestart) ? VK_TRUE : VK_FALSE;
        if (meshCompute) {
            assembly.topology = state.stages.mesh->outputPrimitiveSize == 2u ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            assembly.primitiveRestartEnable = VK_FALSE;
        }
        // Viewport and scissor are set per draw (Begin), so they do not multiply pipelines; the depth
        // clip control stays baked in.
        VkPipelineViewportStateCreateInfo viewports{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        VkPipelineViewportDepthClipControlCreateInfoEXT depthClip{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_DEPTH_CLIP_CONTROL_CREATE_INFO_EXT};
        depthClip.negativeOneToOne = state.negativeOneToOne;
        if (state.negativeOneToOne) viewports.pNext = &depthClip;
        Require(!patches || state.extraViewports.empty() || !WritesViewportIndex(*shaders.front().program), "a viewport index through the barycentric patch stages is unsupported");
        viewports.viewportCount = ViewportCount(state);
        viewports.scissorCount = ViewportCount(state);
        PipelineLibraryKeys keys;
        narrowLibraryKeys = narrowLibraryKeysNow();
        const auto libraryPath = libraryKeys(keys, context, state, vertexInput, resources, shaders, narrowLibraryKeys);
        libraries = libraryPath == PipelineLibraryPath::Library;
        std::vector<VkDynamicState> dynamicStates{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        if (state.stencilReplayReference && !staticDiscard) dynamicStates.push_back(VK_DYNAMIC_STATE_STENCIL_REFERENCE);
        if (state.stencilReplayReference && state.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP && context.graphicsPipelineLibrary) dynamicStates.push_back(VK_DYNAMIC_STATE_FRONT_FACE_EXT);
        if (depthBounds) dynamicStates.push_back(VK_DYNAMIC_STATE_DEPTH_BOUNDS);
        if (depthBias) dynamicStates.push_back(VK_DYNAMIC_STATE_DEPTH_BIAS);
        if (libraries) dynamicStates.assign(PipelineLibraryDynamicStates().begin(), PipelineLibraryDynamicStates().end());
        dynamicDepthBiasEnable = libraries && narrowLibraryKeys && context.dynamicDepthBiasEnable;
        if (dynamicDepthBiasEnable) dynamicStates.push_back(VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE);
        if (dynamicColorWriteMask) dynamicStates.push_back(VK_DYNAMIC_STATE_COLOR_WRITE_MASK_EXT);
        dynamicSlots = CommandState::DynamicSlots(dynamicStates);
        VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dynamic.dynamicStateCount = static_cast<std::uint32_t>(dynamicStates.size());
        dynamic.pDynamicStates = dynamicStates.data();
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        Require(state.polygonMode == VK_POLYGON_MODE_FILL || context.fillModeNonSolid, "a point or line polygon mode needs the fillModeNonSolid feature");
        Require(state.polygonMode != VK_POLYGON_MODE_POINT || context.maintenance5, "a point polygon mode needs VK_KHR_maintenance5 for its one-pixel point size");
        const bool linePrimitives = DrawsLinePrimitives(state);
        const auto lineWidth = linePrimitives ? LinePrimitiveWidth(context, state.lineWidth) : state.lineWidth;
        if (!linePrimitives) ValidateLineWidth(context, state.lineWidth);
        if (std::abs(lineWidth - state.lineWidth) > 1.0e-3f) {
            static std::atomic<bool> reported{false};
            if (!reported.exchange(true)) std::fprintf(stderr, "[gpu] lines of %g pixels are drawn %g pixels wide, the nearest width the device supports\n", state.lineWidth, lineWidth);
        }
        raster.polygonMode = state.polygonMode;
        raster.rasterizerDiscardEnable = state.rasterizerDiscard ? VK_TRUE : VK_FALSE;
        if (renderOverride.forceWireframe) {
            if (context.fillModeNonSolid) raster.polygonMode = VK_POLYGON_MODE_LINE;
            else {
                static std::atomic<bool> reported{false};
                if (!reported.exchange(true)) std::fprintf(stderr, "[HOT-RELOAD] force_wireframe ignored: fillModeNonSolid is unavailable\n");
            }
        }
        const auto clamp = EffectiveDepthClamp(context, state);
        raster.depthClampEnable = clamp != RasterDepthClamp::Disabled;
        VkPipelineRasterizationDepthClipStateCreateInfoEXT primitiveClip{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_DEPTH_CLIP_STATE_CREATE_INFO_EXT};
        if (clamp == RasterDepthClamp::WithClip) {
            primitiveClip.depthClipEnable = VK_TRUE;
            raster.pNext = &primitiveClip;
        }
        Require(!state.depthBiasPerFace || (depthBias && state.cullMode == VK_CULL_MODE_NONE), "per-face depth bias needs both faces rasterized");
        raster.cullMode = renderOverride.disableCull ? VK_CULL_MODE_NONE : (state.depthBiasPerFace ? VK_CULL_MODE_BACK_BIT : state.cullMode);
        raster.frontFace = state.frontFace;
        raster.depthBiasEnable = depthBias;
        raster.lineWidth = lineWidth;
        VkPipelineRasterizationConservativeStateCreateInfoEXT conservative{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_CONSERVATIVE_STATE_CREATE_INFO_EXT};
        conservative.conservativeRasterizationMode = state.conservativeRasterization;
        if (state.conservativeRasterization != VK_CONSERVATIVE_RASTERIZATION_MODE_DISABLED_EXT) {
            conservative.pNext = raster.pNext;
            raster.pNext = &conservative;
        }
        VkPipelineRasterizationProvokingVertexStateCreateInfoEXT provoking{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_PROVOKING_VERTEX_STATE_CREATE_INFO_EXT};
        provoking.provokingVertexMode = state.provokingVertexMode;
        if (context.provokingVertexLast) {
            provoking.pNext = raster.pNext;
            raster.pNext = &provoking;
        }
        VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        samples.rasterizationSamples = static_cast<VkSampleCountFlagBits>(state.samples);
        samples.sampleShadingEnable = state.perSampleShading ? VK_TRUE : VK_FALSE;
        samples.minSampleShading = state.perSampleShading ? 1.0f : 0.0f;
        const auto locations = SampleLocations(state);
        VkPipelineSampleLocationsStateCreateInfoEXT sampleLocations{VK_STRUCTURE_TYPE_PIPELINE_SAMPLE_LOCATIONS_STATE_CREATE_INFO_EXT};
        sampleLocations.sampleLocationsEnable = VK_TRUE;
        const auto grid = sampleLocationGrid;
        sampleLocations.sampleLocationsInfo = {VK_STRUCTURE_TYPE_SAMPLE_LOCATIONS_INFO_EXT, nullptr, samples.rasterizationSamples, grid, state.samples * grid.width * grid.height, locations.data()};
        if (sampleLocationsEnabled) samples.pNext = &sampleLocations;
        VkPipelineCoverageReductionStateCreateInfoNV coverageReduction{VK_STRUCTURE_TYPE_PIPELINE_COVERAGE_REDUCTION_STATE_CREATE_INFO_NV};
        coverageReduction.coverageReductionMode = truncatedAttachments ? VK_COVERAGE_REDUCTION_MODE_TRUNCATE_NV : VK_COVERAGE_REDUCTION_MODE_MERGE_NV;
        if (state.mergedCoverage || (truncatedAttachments && !context.mixedAttachmentSamples)) {
            coverageReduction.pNext = samples.pNext;
            samples.pNext = &coverageReduction;
        }
        VkPipelineDepthStencilStateCreateInfo depthStencil{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        depthStencil.depthTestEnable = renderOverride.disableDepthTest ? VK_FALSE : state.depthTest;
        depthStencil.depthWriteEnable = renderOverride.forceDepthWrite ? VK_TRUE : state.depthWrite;
        depthStencil.depthCompareOp = state.depthCompare;
        depthStencil.depthBoundsTestEnable = depthBounds;
        depthStencil.stencilTestEnable = state.stencilTest;
        depthStencil.front = state.stencilFront;
        depthStencil.back = state.stencilBack;
        const VkSampleMask sampleMask = HostSampleMask(state);
        if (PartialSampleMask(state) && UniformSampleMask(state) && !SampleMaskInShader(state, sampleOrder, context.staticSampleMaskStopsShading)) samples.pSampleMask = &sampleMask;
        VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        const bool alternateAlpha = SplitsAlternateAlpha(state);
        std::vector<VkPipelineColorBlendAttachmentState> firstChannels(state.blends.begin(), state.blends.end());
        std::vector<VkPipelineColorBlendAttachmentState> secondChannels(state.blends.begin(), state.blends.end());
        for (const auto& merged : state.colors) {
            if (!merged.UnclampedBlend()) continue;
            for (auto* channels : {&firstChannels, &secondChannels}) channels->at(merged.exportIndex) = {};
        }
        if (alternateAlpha) {
            const auto keepsStencil = [](const VkStencilOpState& face) { return face.writeMask == 0 || (face.failOp == VK_STENCIL_OP_KEEP && face.passOp == VK_STENCIL_OP_KEEP && face.depthFailOp == VK_STENCIL_OP_KEEP); };
            Require(!(state.depth && (state.depthWrite || (state.stencilTest && (!keepsStencil(state.stencilFront) || !keepsStencil(state.stencilBack))))) && !state.depthBiasPerFace, "blending into a two-channel color target with the alternate component order and a separate alpha blend from a draw that writes depth or stencil is not implemented");
            Require(!ShadersWriteMemory(shaders), "blending into a two-channel color target with the alternate component order and a separate alpha blend from a draw whose shaders write memory is not implemented");
            for (std::size_t index = 0; index < secondChannels.size(); ++index) {
                if (!blendsAlternateTarget(state, index)) continue;
                secondChannels[index].srcColorBlendFactor = state.blends[index].srcAlphaBlendFactor;
                secondChannels[index].dstColorBlendFactor = state.blends[index].dstAlphaBlendFactor;
                secondChannels[index].colorBlendOp = state.blends[index].alphaBlendOp;
            }
        }
        const auto firstMasks = channelWriteMasks(state, state.blends, false);
        const auto secondMasks = channelWriteMasks(state, state.blends, true);
        for (std::size_t index = 0; index < firstChannels.size(); ++index) {
            firstChannels[index].colorWriteMask = dynamicColorWriteMask ? 0u : firstMasks[index];
            secondChannels[index].colorWriteMask = dynamicColorWriteMask ? 0u : secondMasks[index];
        }
        if (const auto logicOp = LogicOpFromRop(state.colorRop); logicOp != VK_LOGIC_OP_COPY) {
            blend.logicOpEnable = VK_TRUE;
            blend.logicOp = logicOp;
        }
        blend.attachmentCount = static_cast<std::uint32_t>(firstChannels.size());
        blend.pAttachments = firstChannels.empty() ? nullptr : firstChannels.data();
        std::copy(state.blendConstants.begin(), state.blendConstants.end(), blend.blendConstants);
        VkGraphicsPipelineCreateInfo pipelineInfo{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        pipelineInfo.flags = context.pipelineExecutableInfo ? VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR : 0;
        pipelineInfo.stageCount = static_cast<std::uint32_t>(stages.size());
        pipelineInfo.pStages = stages.data();
        VkPipelineTessellationStateCreateInfo tessellation{VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO};
        if (state.rectList || state.stages.tessellation || barycentricPatches) {
            tessellation.patchControlPoints = state.stages.tessellation ? state.stages.tessellation->inputControlPoints : 3u;
            pipelineInfo.pTessellationState = &tessellation;
        }
        pipelineInfo.pVertexInputState = state.stages.mesh && !meshCompute ? nullptr : &input;
        pipelineInfo.pInputAssemblyState = state.stages.mesh && !meshCompute ? nullptr : &assembly;
        pipelineInfo.pViewportState = &viewports;
        pipelineInfo.pRasterizationState = &raster;
        pipelineInfo.pMultisampleState = &samples;
        pipelineInfo.pDepthStencilState = state.depth ? &depthStencil : nullptr;
        pipelineInfo.pColorBlendState = &blend;
        pipelineInfo.pDynamicState = &dynamic;
        pipelineInfo.layout = layout;
        pipelineInfo.renderPass = renderPass;
        if (staticDiscard) {
            rendering.pNext = nullptr;
            rendering.colorAttachmentCount = 0;
            rendering.pColorAttachmentFormats = nullptr;
            rendering.depthAttachmentFormat = VK_FORMAT_UNDEFINED;
            rendering.stencilAttachmentFormat = VK_FORMAT_UNDEFINED;
        }
        if (dynamicRendering) pipelineInfo.pNext = &rendering;
        for (const auto& shader : shaders) ShaderRecompiler::ShaderDiskCache::ReleaseRead(shader.program->spirv);
        timing.Mark("modules_and_state");
        if (prebuilding && !libraries) {
            for (const auto module : _modules) context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, module, nullptr);
            _modules.clear();
            return;
        }
        const PerformanceCounters::PipelineBuild building;
        if (prebuilding) {
            if (PipelineBuildStartLogging()) LogPipelineBuildStart("graphics prebuild libraries", shaders);
            static_cast<void>(LinkPipelineFromLibraries(context, pipelineInfo, rendering, layoutInfo, keys, shaderBytes, &optimized, true, _modules));
            for (const auto module : _modules) context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, module, nullptr);
            _modules.clear();
            prebuilt = true;
            return;
        }
        const VkPipelineCache pipelineCache = (state.stages.tessellation || barycentricPatches || state.rectList) && !context.tessellationPipelineCache ? VK_NULL_HANDLE : context.pipelineCache;
        if (PipelineBuildStartLogging()) LogPipelineBuildStart(libraries ? std::string("graphics libraries") : "graphics, libraries refused: " + std::string(PipelineLibraryPathName(libraryPath)), shaders);
        const auto spirvBytes = shaderBytes.preRasterization + (staticDiscard ? 0u : shaderBytes.fragment);
        const auto create = [&](VkPipeline* created) {
            Check(PipelineCompileMemory(context.compileMemory).Compile(spirvBytes, "vkCreateGraphicsPipelines", [&] {
                auto pipelineCacheLock = context.LockPipelineCacheForUse();
                return context.Function<PFN_vkCreateGraphicsPipelines>("vkCreateGraphicsPipelines")(context.device, pipelineCache, 1, &pipelineInfo, nullptr, created);
            }), "vkCreateGraphicsPipelines");
        };
        if (libraries) pipeline = LinkPipelineFromLibraries(context, pipelineInfo, rendering, layoutInfo, keys, shaderBytes, &optimized, false, _modules);
        else create(&pipeline);
        if (alternateAlpha) {
            blend.pAttachments = secondChannels.data();
            create(&secondChannel);
        }
        if (state.depthBiasPerFace) {
            raster.cullMode = VK_CULL_MODE_FRONT_BIT;
            create(&backFaces);
        }
        if (computeStage) {
            VkComputePipelineCreateInfo computeInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
            computeInfo.stage = *computeStage;
            const VkPushConstantRange computePush{VK_SHADER_STAGE_COMPUTE_BIT, 0, PipelinePushSlotBytes};
            VkPipelineLayoutCreateInfo computeLayoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            computeLayoutInfo.setLayoutCount = layoutInfo.setLayoutCount;
            computeLayoutInfo.pSetLayouts = layoutInfo.pSetLayouts;
            computeLayoutInfo.pushConstantRangeCount = 1;
            computeLayoutInfo.pPushConstantRanges = &computePush;
            Check(context.Function<PFN_vkCreatePipelineLayout>("vkCreatePipelineLayout")(context.device, &computeLayoutInfo, nullptr, &meshComputeLayout), "vkCreatePipelineLayout mesh compute");
            computeInfo.layout = meshComputeLayout;
            auto pipelineCacheLock = context.LockPipelineCacheForUse();
            Check(context.Function<PFN_vkCreateComputePipelines>("vkCreateComputePipelines")(context.device, context.pipelineCache, 1, &computeInfo, nullptr, &this->meshCompute), "vkCreateComputePipelines mesh");
        }
        for (const auto module : _modules) context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, module, nullptr);
        _modules.clear();
        timing.Mark("create");
        PerformanceCounters::CountPipeline();
        LogPipelineStatistics_nid_no_patch(context, pipeline, shaders);
        CountPipelineLibraryPath(context.device, libraryPath);
    } catch (...) {
        release();
        throw;
    }
}

bool Pipeline::Prebuild(const Context& context, const State& state, const VertexInputLayout& vertexInput, const PipelineSetLayouts& resources, std::span<const CompiledShader> shaders) {
    if (MeshDrawRunsAsCompute(context, state)) return false;
    if (std::ranges::any_of(shaders, [](const CompiledShader& shader) { return !shader.program->stencilReferences.empty() || shader.program->stencilAttachmentExport; })) return false;
    struct Scope {
        Scope() { prebuilding = true; prebuilt = false; }
        ~Scope() { prebuilding = false; }
    } scope;
    const Pipeline pipeline(context, state, vertexInput, resources, shaders);
    return prebuilt;
}

Pipeline::~Pipeline() {
    release();
}

void Pipeline::release() noexcept {
    framebuffers.clear();
    if (optimized != nullptr) optimized->Release();
    optimized.reset();
    if (pipeline) context.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline")(context.device, pipeline, nullptr);
    if (backFaces) context.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline")(context.device, backFaces, nullptr);
    if (secondChannel) context.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline")(context.device, secondChannel, nullptr);
    if (meshCompute) context.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline")(context.device, meshCompute, nullptr);
    if (meshComputeLayout) context.Function<PFN_vkDestroyPipelineLayout>("vkDestroyPipelineLayout")(context.device, meshComputeLayout, nullptr);
    if (renderPass) context.Function<PFN_vkDestroyRenderPass>("vkDestroyRenderPass")(context.device, renderPass, nullptr);
    if (layout) context.Function<PFN_vkDestroyPipelineLayout>("vkDestroyPipelineLayout")(context.device, layout, nullptr);
    for (auto module : _modules) {
        if (module) context.Function<PFN_vkDestroyShaderModule>("vkDestroyShaderModule")(context.device, module, nullptr);
    }
    pipeline = VK_NULL_HANDLE;
    backFaces = VK_NULL_HANDLE;
    secondChannel = VK_NULL_HANDLE;
    meshCompute = VK_NULL_HANDLE;
    meshComputeLayout = VK_NULL_HANDLE;
    renderPass = VK_NULL_HANDLE;
    layout = VK_NULL_HANDLE;
    _modules.clear();
}

void Pipeline::Abandon() noexcept {
    if (optimized != nullptr) optimized->released.store(true);
    optimized.reset();
    for (auto& entry : framebuffers) entry.framebuffer->Abandon();
    framebuffers.clear();
    pipeline = VK_NULL_HANDLE;
    backFaces = VK_NULL_HANDLE;
    secondChannel = VK_NULL_HANDLE;
    meshCompute = VK_NULL_HANDLE;
    meshComputeLayout = VK_NULL_HANDLE;
    renderPass = VK_NULL_HANDLE;
    layout = VK_NULL_HANDLE;
    _modules.clear();
}

void Framebuffer::Abandon() noexcept {
    framebuffer = VK_NULL_HANDLE;
}

VkPipelineLayout Pipeline::Layout() const {
    return layout;
}

std::shared_ptr<Framebuffer> Pipeline::AcquireFramebuffer(std::span<const VkImageView> targets, std::span<const std::shared_ptr<void>> owners, VkExtent2D extent, std::uint32_t layers) {
    Require(targets.size() == attachments && owners.size() == colorAttachments, "render targets do not match the pipeline's attachments");
    bool resident = true;
    for (const auto& owner : owners) resident = resident && owner != nullptr;
    const auto depthReleases = attachments > colorAttachments ? DepthSurfacesReleased() : 0u;
    if (resident) {
        std::erase_if(framebuffers, [&](const CachedFramebuffer& entry) {
            if (entry.framebuffer.use_count() != 1) return false;
            if (entry.framebuffer->DepthReleases() != depthReleases) return true;
            for (std::size_t i = 0; i < entry.owners.size(); ++i) {
                if (entry.owned[i] && entry.owners[i].expired()) return true;
            }
            return false;
        });
        for (auto it = framebuffers.begin(); it != framebuffers.end(); ++it) {
            if (it->extent.width != extent.width || it->extent.height != extent.height || it->layers != layers || it->framebuffer->DepthReleases() != depthReleases || !std::equal(it->views.begin(), it->views.end(), targets.begin(), targets.end())) continue;
            // View handles are recycled once a StorageTexture is destroyed, so the owners must be the
            // very objects the views were made for.
            bool same = true;
            for (std::size_t i = 0; i < owners.size() && same; ++i) same = it->owned[i] == (owners[i] != nullptr) && it->ownerPointers[i] == owners[i].get() && !it->owners[i].owner_before(owners[i]) && !owners[i].owner_before(it->owners[i]);
            if (!same) continue;
            std::rotate(it, std::next(it), framebuffers.end());
            return framebuffers.back().framebuffer;
        }
    }
    std::vector<VkImageView> boundViews;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        if (boundAttachments[i]) boundViews.push_back(targets[i]);
    }
    auto framebuffer = std::make_shared<Framebuffer>(context, renderPass, renderPass == VK_NULL_HANDLE ? targets : std::span<const VkImageView>(boundViews), extent, layers, depthReleases);
    if (!resident) return framebuffer;
    // Beyond the bound the least recently used unreferenced entry goes.
    constexpr std::size_t bound = 8;
    while (framebuffers.size() >= bound) {
        const auto victim = std::find_if(framebuffers.begin(), framebuffers.end(), [](const CachedFramebuffer& entry) { return entry.framebuffer.use_count() == 1; });
        if (victim == framebuffers.end()) break;
        framebuffers.erase(victim);
    }
    CachedFramebuffer entry;
    entry.views.assign(targets.begin(), targets.end());
    entry.owners.assign(owners.begin(), owners.end());
    for (const auto& owner : owners) {
        entry.owned.push_back(owner != nullptr);
        entry.ownerPointers.push_back(owner.get());
    }
    entry.extent = extent;
    entry.layers = layers;
    entry.framebuffer = framebuffer;
    framebuffers.push_back(std::move(entry));
    return framebuffer;
}

void Pipeline::Begin(CommandState& recording, const Framebuffer& framebuffer, VkExtent2D extent, const State& state, const State* masked, bool secondaryContents, VkImageLayout colorLayout, bool samplesDepth) const {
    const auto commands = recording.Commands();
    Require(!samplesDepth || dynamicRendering, "sampling an attached depth target requires dynamic rendering");
    if (dynamicRendering) {
        const auto views = framebuffer.Views();
        Require(views.size() == attachments, "render targets do not match the pipeline's attachments");
        InlineList<VkRenderingAttachmentInfoKHR, 8> colorStorage;
        for (std::size_t slot = 0; slot < colorSlots.size(); ++slot) colorStorage.EmplaceBack(VkRenderingAttachmentInfoKHR{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR});
        auto colors = colorStorage.Span();
        for (std::size_t slot = 0; slot < colorSlots.size(); ++slot) {
            if (colorSlots[slot] == ~0u) continue;
            colors[slot].imageView = views[colorSlots[slot]];
            colors[slot].imageLayout = colorLayout;
            colors[slot].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            colors[slot].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        }
        VkRenderingAttachmentInfoKHR depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR};
        if (depthFormat != VK_FORMAT_UNDEFINED) {
            depth.imageView = views.back();
            depth.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            depth.storeOp = samplesDepth ? VK_ATTACHMENT_STORE_OP_NONE_KHR : VK_ATTACHMENT_STORE_OP_STORE;
        }
        VkRenderingInfoKHR rendering{VK_STRUCTURE_TYPE_RENDERING_INFO_KHR};
        rendering.renderArea = {{0, 0}, extent};
        rendering.layerCount = state.renderLayers;
        if (secondaryContents) rendering.flags = VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT;
        const bool outputs = !state.rasterizerDiscard;
        rendering.colorAttachmentCount = outputs ? static_cast<std::uint32_t>(colors.size()) : 0u;
        rendering.pColorAttachments = outputs && !colors.empty() ? colors.data() : nullptr;
        if (outputs && depthFormat != VK_FORMAT_UNDEFINED) rendering.pDepthAttachment = &depth;
        if (outputs && depthFormat != VK_FORMAT_UNDEFINED && HasStencil(depthFormat)) rendering.pStencilAttachment = &depth;
        context.Resolved(&DeviceFunctions::cmdBeginRendering, "vkCmdBeginRenderingKHR")(commands, &rendering);
        if (!secondaryContents) Continue(recording, state, masked);
        return;
    }
    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass = renderPass;
    begin.framebuffer = framebuffer.Handle();
    begin.renderArea = {{0, 0}, extent};
    context.Resolved(&DeviceFunctions::cmdBeginRenderPass, "vkCmdBeginRenderPass")(commands, &begin, VK_SUBPASS_CONTENTS_INLINE);
    Continue(recording, state, masked);
}

void Pipeline::setViewports(CommandState& recording, const State& state) const {
    if (state.extraViewports.empty()) {
        recording.SetViewport(context, state.viewport);
        recording.SetScissor(context, state.scissor);
        return;
    }
    Require(state.viewportScissors.size() == ViewportCount(state), "every viewport needs a scissor");
    std::array<VkViewport, MaxViewports> viewports{};
    viewports[0] = state.viewport;
    std::copy(state.extraViewports.begin(), state.extraViewports.end(), viewports.begin() + 1);
    recording.SetViewports(context, std::span(viewports.data(), ViewportCount(state)), state.viewportScissors);
}

void Pipeline::Continue(CommandState& recording, const State& state, const State* masked) const {
    if (optimized != nullptr) optimized->Schedule();
    const auto best = optimized != nullptr ? optimized->handle.load() : VK_NULL_HANDLE;
    recording.BindPipeline(context, best != VK_NULL_HANDLE ? best : pipeline, dynamicSlots);
    setViewports(recording, state);
    setColorWriteMasks(recording, state, masked, false);
    if (state.stencilReplayReference && !staticDiscard) recording.SetStencilReference(context, VK_STENCIL_FACE_FRONT_AND_BACK, *state.stencilReplayReference);
    if (libraries) {
        setLibraryState(recording, state);
        return;
    }
    if (depthBias) {
        const auto constant = HostDepthBiasConstant(context, state.depth->format, state.depthBiasUnits, state.depthBiasConstant);
        recording.SetDepthBias(context, constant.value, state.depthBiasClamp, state.depthBiasSlope, constant.representation);
    }
    if (!depthBounds) return;
    const auto [minDepthBounds, maxDepthBounds] = HostDepthBounds(context, state);
    recording.SetDepthBounds(context, minDepthBounds, maxDepthBounds);
}

void Pipeline::setLibraryState(CommandState& recording, const State& state) const {
    const bool depth = state.depth.has_value();
    const auto [minDepthBounds, maxDepthBounds] = depthBounds ? HostDepthBounds(context, state) : std::pair{0.0f, 1.0f};
    recording.SetCullMode(context, overrideNoCull ? VK_CULL_MODE_NONE : state.cullMode);
    recording.SetFrontFace(context, state.frontFace);
    const auto constant = depthBias ? HostDepthBiasConstant(context, state.depth->format, state.depthBiasUnits, state.depthBiasConstant) : DepthBiasConstant{0.0f, VK_DEPTH_BIAS_REPRESENTATION_LEAST_REPRESENTABLE_VALUE_FORMAT_EXT};
    recording.SetDepthBias(context, constant.value, depthBias ? state.depthBiasClamp : 0.0f, depthBias ? state.depthBiasSlope : 0.0f, constant.representation);
    if (dynamicDepthBiasEnable) recording.SetDepthBiasEnable(context, depthBias);
    recording.SetDepthBounds(context, minDepthBounds, maxDepthBounds);
    recording.SetDepthTestEnable(context, depth && state.depthTest && !overrideNoDepthTest);
    recording.SetDepthWriteEnable(context, depth && (state.depthWrite || overrideDepthWrite));
    recording.SetDepthCompareOp(context, depth ? state.depthCompare : VK_COMPARE_OP_ALWAYS);
    recording.SetDepthBoundsTestEnable(context, depthBounds);
    recording.SetStencilTestEnable(context, depth && state.stencilTest);
    const auto stencil = [&](VkStencilFaceFlags face, const VkStencilOpState& op) {
        recording.SetStencilOp(context, face, op.failOp, op.passOp, op.depthFailOp, op.compareOp);
        recording.SetStencilCompareMask(context, face, op.compareMask);
        recording.SetStencilWriteMask(context, face, op.writeMask);
        recording.SetStencilReference(context, face, op.reference);
    };
    const auto front = depth ? state.stencilFront : VkStencilOpState{};
    const auto back = depth ? state.stencilBack : VkStencilOpState{};
    if (std::memcmp(&front, &back, sizeof(front)) == 0) {
        stencil(VK_STENCIL_FACE_FRONT_AND_BACK, front);
        return;
    }
    stencil(VK_STENCIL_FACE_FRONT_BIT, front);
    stencil(VK_STENCIL_FACE_BACK_BIT, back);
}

void Pipeline::ContinueSecondChannel(CommandState& recording, const State& state, const State* masked) const {
    Require(secondChannel != VK_NULL_HANDLE, "the pipeline blends every channel in one pass");
    recording.BindPipeline(context, secondChannel, dynamicSlots);
    setColorWriteMasks(recording, state, masked, true);
}

bool Pipeline::MasksStencilReplayPasses(const State& state) const {
    return libraries && (dynamicColorWriteMask || std::ranges::all_of(state.blends, [](const VkPipelineColorBlendAttachmentState& blend) { return blend.colorWriteMask == 0u; }));
}

void Pipeline::SetStencilReplayMasks(CommandState& recording, const State& state, const State* masked, bool colorAndDepth, std::uint32_t stencilBits) const {
    Require(MasksStencilReplayPasses(state) && state.depth.has_value(), "stencil replay passes need dynamic depth, stencil and color write masks");
    recording.SetDepthWriteEnable(context, colorAndDepth && (state.depthWrite || overrideDepthWrite));
    if (colorAndDepth) setColorWriteMasks(recording, state, masked, false);
    else if (dynamicColorWriteMask && !state.blends.empty()) {
        const std::vector<VkColorComponentFlags> none(state.blends.size(), 0u);
        recording.SetColorWriteMasks(context, none);
    }
    const auto front = state.stencilFront.writeMask & stencilBits;
    const auto back = state.stencilBack.writeMask & stencilBits;
    if (front == back) {
        recording.SetStencilWriteMask(context, VK_STENCIL_FACE_FRONT_AND_BACK, front);
        return;
    }
    recording.SetStencilWriteMask(context, VK_STENCIL_FACE_FRONT_BIT, front);
    recording.SetStencilWriteMask(context, VK_STENCIL_FACE_BACK_BIT, back);
}

void Pipeline::setColorWriteMasks(CommandState& recording, const State& state, const State* masked, bool secondChannel) const {
    if (!dynamicColorWriteMask || state.blends.empty()) return;
    const auto masks = channelWriteMasks(state, masked != nullptr ? std::span(masked->blends) : std::span(state.blends), secondChannel);
    recording.SetColorWriteMasks(context, std::span(masks).first(state.blends.size()));
}

void Pipeline::ContinueBackFaces(CommandState& recording, const State& state, const State* masked) const {
    Require(backFaces != VK_NULL_HANDLE, "the pipeline draws both faces in one pass");
    recording.BindPipeline(context, backFaces, dynamicSlots);
    setColorWriteMasks(recording, state, masked, false);
    setViewports(recording, state);
    const auto constant = HostDepthBiasConstant(context, state.depth->format, state.depthBiasUnits, state.backDepthBiasConstant);
    recording.SetDepthBias(context, constant.value, state.depthBiasClamp, state.backDepthBiasSlope, constant.representation);
    if (depthBounds) {
        const auto [minDepthBounds, maxDepthBounds] = HostDepthBounds(context, state);
        recording.SetDepthBounds(context, minDepthBounds, maxDepthBounds);
    }
}

void Pipeline::PushMeshCompute(VkCommandBuffer commands, std::span<const std::byte, PipelinePushConstantBytes> bytes) const {
    context.Resolved(&DeviceFunctions::cmdPushConstants, "vkCmdPushConstants")(commands, meshComputeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, PipelinePushSlotBytes, bytes.data());
}

void Pipeline::PushConstants(VkCommandBuffer commands, VkShaderStageFlags stages, std::span<const std::byte, PipelinePushConstantBytes> bytes) const {
    if (stages == 0) return;
    if (dynamicRendering) {
        context.Resolved(&DeviceFunctions::cmdPushConstants, "vkCmdPushConstants")(commands, layout, pushStagesOf(context), 0, PipelinePushSlotBytes, bytes.data());
        context.Resolved(&DeviceFunctions::cmdPushConstants, "vkCmdPushConstants")(commands, layout, VK_SHADER_STAGE_FRAGMENT_BIT, PipelinePushSlotBytes, PipelinePushSlotBytes, bytes.data() + PipelinePushSlotBytes);
        return;
    }
    context.Resolved(&DeviceFunctions::cmdPushConstants, "vkCmdPushConstants")(commands, layout, stages, 0, PipelinePushSlotBytes, bytes.data());
}

namespace {

class KeyWriter {
public:
    KeyWriter(std::vector<std::byte>& storage, std::size_t capacity) {
        if (storage.size() < capacity) storage.resize(capacity);
        begin = out = storage.data();
        end = begin + capacity;
    }

    template<typename TValue>
    void Put(const TValue& value) {
        static_assert(std::is_trivially_copyable_v<TValue>);
        reserve(sizeof(TValue));
        std::memcpy(out, &value, sizeof(TValue));
        out += sizeof(TValue);
    }

    void PutBytes(const void* data, std::size_t bytes) {
        if (bytes == 0) return;
        reserve(bytes);
        std::memcpy(out, data, bytes);
        out += bytes;
    }

    std::size_t Length() const { return static_cast<std::size_t>(out - begin); }

private:
    void reserve(std::size_t bytes) const {
        if (bytes > static_cast<std::size_t>(end - out)) [[unlikely]] throw std::length_error("pipeline key larger than its buffer");
    }

    std::byte* begin;
    std::byte* out;
    std::byte* end;
};

template<typename TValue>
void append(KeyWriter& key, const TValue& value) {
    key.Put(value);
}

// Everything the Pipeline objects are built from, or empty when a stage's result has no module
// (nothing else may share its pipeline). The stage identities and the state fields are the same on
// every run (CanonicalPipelineState keeps exactly the fields read here), which lets the journal's
// replay insert an entry a later draw finds; a generated stage (rect-list pair, geometry) is keyed
// by its identity like the others, so a replayed pipeline built from another device's generated
// module is missed rather than used.
std::size_t pipelineKey(std::vector<std::byte>& storage, const Context& context, const State& state, const VertexInputLayout& input, const PipelineSetLayouts& resources, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout, bool narrowLibraryKeys) {
    const auto capacity = 512 + sizeof(State) + sizeof(Context) + shaders.size() * 64 + input.bindings.size() * sizeof(VkVertexInputBindingDescription) + input.attributes.size() * sizeof(VkVertexInputAttributeDescription) + resources.mainKey.size_bytes() + resources.fragmentKey.size_bytes() + state.blends.size() * sizeof(VkPipelineColorBlendAttachmentState) + state.colors.size() * 64;
    KeyWriter key(storage, capacity);
    append(key, context.device);
    append(key, context.graphicsPipelineLibrary ? VK_IMAGE_LAYOUT_UNDEFINED : attachmentLayout);
    append(key, context.graphicsPipelineLibrary && context.pipelineLinkTimeOptimization);
    append(key, shaders.size());
    for (const auto& shader : shaders) {
        Require(shader.program != nullptr, "missing compiled shader");
        const auto identity = shader.program->Identity();
        if (identity.Empty()) return 0;
        append(key, shader.stage);
        append(key, identity.low);
        append(key, identity.high);
        // Where the stage's push constants sit in the block (AssemblePushConstants).
        append(key, KeyedPushOffset(shader));
    }
    append(key, state.meshLayerBase);
    append(key, state.meshLayerCount);
    append(key, !state.countsSamples && ShadersCountSamples(shaders));
    append(key, DrawPushStages(PushConstantStages(shaders), state.tessellationCapture != nullptr && !state.stages.mesh));
    append(key, BindlessHeapStages(shaders));
    append(key, input.bindings.size());
    static_assert(sizeof(VkVertexInputBindingDescription) == 3 * sizeof(std::uint32_t) && offsetof(VkVertexInputBindingDescription, binding) == 0 && offsetof(VkVertexInputBindingDescription, stride) == 4 && offsetof(VkVertexInputBindingDescription, inputRate) == 8 && sizeof(VkVertexInputRate) == sizeof(std::uint32_t));
    key.PutBytes(input.bindings.data(), input.bindings.size() * sizeof(VkVertexInputBindingDescription));
    append(key, input.attributes.size());
    static_assert(sizeof(VkVertexInputAttributeDescription) == 4 * sizeof(std::uint32_t) && offsetof(VkVertexInputAttributeDescription, location) == 0 && offsetof(VkVertexInputAttributeDescription, binding) == 4 && offsetof(VkVertexInputAttributeDescription, format) == 8 && offsetof(VkVertexInputAttributeDescription, offset) == 12 && sizeof(VkFormat) == sizeof(std::uint32_t));
    key.PutBytes(input.attributes.data(), input.attributes.size() * sizeof(VkVertexInputAttributeDescription));
    append(key, resources.mainKey.size());
    key.PutBytes(resources.mainKey.data(), resources.mainKey.size_bytes());
    append(key, resources.fragmentKey.size());
    key.PutBytes(resources.fragmentKey.data(), resources.fragmentKey.size_bytes());
    append(key, state.hasColorTarget);
    append(key, state.rectList);
    append(key, state.topology);
    append(key, state.primitiveRestart);
    append(key, state.cullMode);
    append(key, state.polygonMode);
    append(key, state.lineWidth);
    append(key, state.frontFace);
    append(key, state.provokingVertexMode);
    append(key, ViewportCount(state));
    append(key, state.negativeOneToOne);
    append(key, EffectiveDepthClamp(context, state));
    append(key, state.conservativeRasterization);
    append(key, state.blends.size());
    const bool dynamicColorWriteMask = context.dynamicColorWriteMask && !AvoidsInterlockEpilog(context, shaders);
    for (const auto& blend : state.blends) append(key, keyedBlend(dynamicColorWriteMask, blend));
    key.Put(state.colorRop);
    append(key, narrowLibraryKeys);
    key.PutBytes(state.blendConstants.data(), sizeof(state.blendConstants));
    append(key, state.samples);
    append(key, state.perSampleShading);
    append(key, state.mergedCoverage);
    append(key, state.truncatedCoverage);
    append(key, state.customSampleLocations);
    if (state.customSampleLocations) {
        append(key, state.sampleLocationGrid);
        append(key, state.sampleLocations);
    }
    append(key, state.colors.size());
    for (const auto& color : state.colors) {
        append(key, color.format);
        append(key, color.componentMapping);
        append(key, color.partialWriteMask != 0u);
    }
    if (state.blends.size() != state.colors.size()) {
        for (const auto& color : state.colors) append(key, color.exportIndex);
    }
    append(key, state.depth.has_value());
    if (state.depth) {
        append(key, state.depth->format);
        append(key, HostDepthFormat(context, state.depth->format));
        append(key, state.depth->samples);
        append(key, state.depthTest);
        append(key, state.depthWrite);
        append(key, state.depthCompare);
        append(key, state.depthBoundsTest);
        append(key, state.depthBias);
        append(key, state.depthBias && state.depthBiasClamp != 0.0f);
        append(key, state.depthBiasPerFace);
        append(key, state.stencilTest);
        auto front = state.stencilFront;
        auto back = state.stencilBack;
        if (state.stencilReplayReference) front.reference = back.reference = 0u;
        append(key, state.stencilReplayReference.has_value());
        append(key, front);
        append(key, back);
    }
    append(key, state.rasterizerDiscard);
    append(key, state.stages.mesh.has_value());
    if (state.stages.mesh) {
        const auto& mesh = *state.stages.mesh;
        append(key, mesh.inputPrimitive);
        append(key, mesh.primitivesPerGroup);
        append(key, mesh.verticesPerGroup);
        append(key, mesh.maxVertices);
        append(key, mesh.maxPrimitives);
        append(key, mesh.threadsPerGroup);
        append(key, mesh.ldsSizeDwords);
        append(key, mesh.provokingVertex);
        append(key, mesh.outputPrimitiveSize);
        append(key, mesh.verticesPerPrimitive);
    }
    append(key, state.stages.tessellation.has_value());
    if (state.stages.tessellation) {
        const auto& tessellation = *state.stages.tessellation;
        append(key, tessellation.inputControlPoints);
        append(key, tessellation.outputControlPoints);
        append(key, tessellation.domain);
        append(key, tessellation.partitioning);
        append(key, tessellation.outputTopology);
        append(key, tessellation.patchesPerGroup);
        append(key, tessellation.primitiveGroupSize);
        append(key, tessellation.breakAtInstance);
    }
    append(key, HostSampleMask(state));
    append(key, SampleMaskAfterEarlyTests(context, state, shaders));
    append(key, context.sampleLocationSampleCounts);
    append(key, context.sampleLocationGridSampleCounts);
    append(key, context.storageImageMultisample);
    append(key, context.shaderStencilExport);
    return key.Length();
}

std::uint64_t hashKey(std::span<const std::byte> key) {
    return std::hash<std::string_view>{}(std::string_view(reinterpret_cast<const char*>(key.data()), key.size()));
}

struct PipelineStore {
    struct Entry {
        VkDevice device;
        // The device's buffer pool at insertion: it is made and reset with the device, so it tells
        // the device instance apart from a later one the loader gave the same handle value.
        std::weak_ptr<BufferPool> pool;
        bool tracksPool;
        std::uint64_t hash;
        std::vector<std::byte> key;
        std::shared_ptr<Pipeline> pipeline;
        PipelineIdText id{};
        bool firstUseTraced = false;
        bool unrecorded = false;
    };
    AgcDriver::Mutex mutex;
    // Least recently used first.
    std::list<Entry> entries;
    std::unordered_map<std::uint64_t, std::list<Entry>::iterator> index;
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
    std::uint64_t uncached = 0;
    std::uint64_t evicted = 0;
    PipelineStoreCounters totals;
    std::chrono::steady_clock::time_point lastReport = std::chrono::steady_clock::now();
    std::size_t capacity = 0;
    bool fixedCapacity = false;
    std::list<std::uint64_t> evictedOrder;
    std::unordered_map<std::uint64_t, std::list<std::uint64_t>::iterator> evictedKeys;
    std::size_t evictionsSinceCheck = 0;
    std::size_t returnsSinceCheck = 0;
    struct Build {
        std::vector<std::byte> key;
        VkDevice device = VK_NULL_HANDLE;
        PipelineIdText id{};
        PipelineStoreDisposition disposition = PipelineStoreDisposition::Private;
        bool queued = false;
        bool settled = false;
        std::stop_source stop;
        std::promise<std::shared_ptr<Pipeline>> promise;
        std::shared_future<std::shared_ptr<Pipeline>> result = promise.get_future().share();
    };
    std::unordered_map<std::uint64_t, std::shared_ptr<Build>> building;
    std::set<VkDevice> retired;
    std::size_t queuedBuilds = 0;
    std::unordered_map<VkDevice, std::size_t> runningRequests;
    std::unordered_map<VkDevice, std::size_t> submittingRequests;
    std::condition_variable_any requestsSettled;
    HandoverPipelineCounters handover;
    static constexpr std::size_t BaseEntries = 1024;
    static constexpr std::size_t MaximumEntries = 4096;
};

// Never destroyed: the pipelines belong to a device that may already be gone when statics die, and
// the device's teardown (ClearCachedPipelines) is the place to destroy them.
PipelineStore& Pipelines() {
    static auto* store = new PipelineStore();
    return *store;
}

// Whether the entry's objects belong to the device the context names. A context without a buffer
// pool (tests) is identified by the handle alone.
bool alive(PipelineStore::Entry& entry, const Context& context) {
    if (entry.device != context.device) return false;
    if (!entry.tracksPool && context.bufferPool != nullptr) {
        entry.pool = context.bufferPool;
        entry.tracksPool = true;
    }
    return context.bufferPool == nullptr || entry.pool.lock() == context.bufferPool;
}

// Drops an entry of a device that is gone: its objects went with the device, so they are forgotten,
// not destroyed.
std::list<PipelineStore::Entry>::iterator abandon(PipelineStore& store, std::list<PipelineStore::Entry>::iterator it) {
    it->pipeline->Abandon();
    store.index.erase(it->hash);
    return store.entries.erase(it);
}

std::size_t storeBound(PipelineStore& store) {
    if (store.capacity == 0) {
        const auto set = PipelineSwitch("APS5_PIPELINE_STORE_ENTRIES", 0u);
        store.fixedCapacity = set != 0;
        store.capacity = store.fixedCapacity ? static_cast<std::size_t>(set) : PipelineStore::BaseEntries;
    }
    return store.capacity;
}

void noteStoreEviction(PipelineStore& store, std::uint64_t hash) {
    if (store.fixedCapacity) return;
    if (const auto found = store.evictedKeys.find(hash); found != store.evictedKeys.end()) store.evictedOrder.erase(found->second);
    store.evictedOrder.push_front(hash);
    store.evictedKeys[hash] = store.evictedOrder.begin();
    while (store.evictedOrder.size() > store.capacity) {
        store.evictedKeys.erase(store.evictedOrder.back());
        store.evictedOrder.pop_back();
    }
    if (++store.evictionsSinceCheck < store.capacity / 32u) return;
    const bool churning = store.returnsSinceCheck * 2u > store.evictionsSinceCheck;
    store.evictionsSinceCheck = 0;
    store.returnsSinceCheck = 0;
    if (!churning || store.capacity >= PipelineStore::MaximumEntries) return;
    const auto previous = store.capacity;
    store.capacity = std::min(store.capacity * 2u, PipelineStore::MaximumEntries);
    std::fprintf(stderr, "[pipecache] bound %zu -> %zu pipelines: pipelines it evicted keep coming back\n", previous, store.capacity);
}

void noteStoreReturn(PipelineStore& store, std::uint64_t hash) {
    if (store.fixedCapacity) return;
    const auto found = store.evictedKeys.find(hash);
    if (found == store.evictedKeys.end()) return;
    store.evictedOrder.erase(found->second);
    store.evictedKeys.erase(found);
    ++store.returnsSinceCheck;
}

void reportPipelines(PipelineStore& store) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!profile) return;
    const auto now = std::chrono::steady_clock::now();
    if (now - store.lastReport < std::chrono::seconds(10)) return;
    store.lastReport = now;
    const auto lookups = store.hits + store.misses + store.uncached;
    AgcDriver::ProfilePrint_nid_no_patch( "[pipecache] %llu lookups over 10 s: %llu hits (%.0f%%), %llu misses, %llu private (no variant id), %llu evicted, %zu cached\n", static_cast<unsigned long long>(lookups), static_cast<unsigned long long>(store.hits), lookups != 0 ? 100.0 * static_cast<double>(store.hits) / static_cast<double>(lookups) : 0.0, static_cast<unsigned long long>(store.misses), static_cast<unsigned long long>(store.uncached), static_cast<unsigned long long>(store.evicted), store.entries.size());
    store.hits = store.misses = store.uncached = store.evicted = 0;
    const auto& handover = store.handover;
    AgcDriver::ProfilePrint_nid_no_patch("[pipecache] hand-over since start: %llu requested, %llu prebuilt, %llu joined (%llu of them built again at use after the joined build failed), %llu taken over, %llu created at use, %llu saturated, %llu refused (host memory), %llu failed\n", static_cast<unsigned long long>(handover.requested), static_cast<unsigned long long>(handover.prebuilt), static_cast<unsigned long long>(handover.joined), static_cast<unsigned long long>(handover.joinFailed), static_cast<unsigned long long>(handover.takenOver), static_cast<unsigned long long>(handover.createdAtUse), static_cast<unsigned long long>(handover.saturated), static_cast<unsigned long long>(handover.memoryRefused), static_cast<unsigned long long>(handover.failed));
}

void settleBuild(PipelineStore& store, std::uint64_t hash, const std::shared_ptr<PipelineStore::Build>& claim, const std::shared_ptr<Pipeline>& pipeline, std::exception_ptr error) {
    if (claim == nullptr) return;
    if (const auto found = store.building.find(hash); found != store.building.end() && found->second == claim) store.building.erase(found);
    if (claim->settled) return;
    claim->settled = true;
    if (error != nullptr) claim->promise.set_exception(error);
    else claim->promise.set_value(pipeline);
}

constexpr std::size_t TracedFirstUses = 65536;

struct PipelineIdUses {
    std::mutex mutex;
    std::unordered_set<std::string> ids;
    bool full = false;
};

thread_local bool deferredBuildWorker = false;
std::atomic<PipelineIdUses*> createdPipelineIdUses{nullptr};

PipelineIdUses& pipelineIdUses() {
    static auto* uses = [] {
        auto* created = new PipelineIdUses;
        createdPipelineIdUses.store(created, std::memory_order_release);
        return created;
    }();
    return *uses;
}

void traceFirstGraphicsUse(const PipelineIdText& id, const char* result) noexcept {
    if (deferredBuildWorker || buildingRequest) return;
    try {
        auto& uses = pipelineIdUses();
        std::lock_guard lock(uses.mutex);
        if (uses.ids.size() >= TracedFirstUses) {
            if (uses.full) return;
            uses.full = true;
            char detail[96];
            std::snprintf(detail, sizeof(detail), "(%zu graphics IDs tracked; later first uses are not traced)", TracedFirstUses);
            TracePipelineId("first-use", "unknown", "untracked", detail);
            return;
        }
        if (uses.ids.insert(std::string(id.data())).second) TracePipelineId("first-use", id.data(), result);
    } catch (...) {
    }
}

const char* tracedStageName(ShaderRecompiler::ShaderStage stage) noexcept {
    switch (stage) {
        case ShaderRecompiler::ShaderStage::Vertex: return "vs";
        case ShaderRecompiler::ShaderStage::Local: return "ls";
        case ShaderRecompiler::ShaderStage::TessellationControl: return "tcs";
        case ShaderRecompiler::ShaderStage::TessellationEvaluation: return "tes";
        case ShaderRecompiler::ShaderStage::Geometry: return "gs";
        case ShaderRecompiler::ShaderStage::Mesh: return "ms";
        case ShaderRecompiler::ShaderStage::Fragment: return "ps";
        case ShaderRecompiler::ShaderStage::Compute: return "cs";
    }
    return "unknown";
}

std::uint64_t tracedSpecialization(const VkSpecializationInfo* info) {
    if (info == nullptr) return 0;
    std::uint64_t hash = 0xcbf29ce484222325ull;
    const auto* data = static_cast<const std::byte*>(info->pData);
    bool counts = false;
    for (std::uint32_t index = 0; index < info->mapEntryCount; ++index) {
        const auto& entry = info->pMapEntries[index];
        std::uint32_t value = 0;
        if (!ShaderRecompiler::PipelineSpecialization::IsAtomicLockTable(entry.constantID)) std::memcpy(&value, data + entry.offset, std::min<std::size_t>(entry.size, sizeof(value)));
        if (ShaderRecompiler::PipelineSpecialization::IsSampleCounter(entry.constantID)) {
            counts |= value != 0u;
            continue;
        }
        for (const std::uint64_t word : {std::uint64_t{entry.constantID}, std::uint64_t{value}}) hash = (hash ^ word) * 0x100000001b3ull;
    }
    if (counts) hash = (hash ^ ShaderRecompiler::PipelineSpecialization::SampleCounterBase) * 0x100000001b3ull;
    return hash;
}

}

std::string TracedGraphicsStages(const Context& context, const State& state, std::span<const CompiledShader> shaders) {
    std::string text;
    const auto infos = GraphicsStageInfos(context, state, shaders);
    for (std::size_t index = 0; index < infos.stages.size(); ++index) {
        const auto& shader = shaders[infos.shaders[index]];
        const auto module = shader.program->spirv.ContentHash();
        char stage[64];
        std::snprintf(stage, sizeof(stage), " %s=m%016llx/s%016llx", tracedStageName(shader.stage), static_cast<unsigned long long>(module.low), static_cast<unsigned long long>(tracedSpecialization(infos.stages[index].pSpecializationInfo)));
        text += stage;
    }
    return text.empty() ? text : " stages" + text;
}

std::shared_ptr<Pipeline> CachedPipeline(const Context& context, const State& state, const VertexInputLayout& vertexInput, const ShaderResources& resources, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout) {
    return CachedPipeline(context, state, vertexInput, resources.SetLayouts(), shaders, attachmentLayout);
}

std::shared_ptr<Pipeline> CachedPipeline(const Context& context, const State& state, const VertexInputLayout& vertexInput, const PipelineSetLayouts& resources, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout, bool* created, std::uint64_t* storeHash, PipelineStoreDisposition* disposition) {
    ValidateProvokingVertex(context, state, shaders);
    static const bool disabled = std::getenv("APS5_NO_PIPELINE_CACHE") != nullptr;
    if (created != nullptr) *created = false;
    if (storeHash != nullptr) *storeHash = 0;
    if (disposition != nullptr) *disposition = PipelineStoreDisposition::Private;
    const auto report = [&](PipelineStoreDisposition value) {
        if (disposition != nullptr) *disposition = value;
    };
    const bool traced = PipelineIdsTraced() && !PipelineJournalReplaying();
    std::optional<GraphicsPipelineRecipe> recipe;
    const auto recipeId = [&]() noexcept {
        try {
            if (!recipe.has_value()) recipe = MakeGraphicsPipelineRecipe(state, vertexInput, resources, shaders, attachmentLayout);
            return GraphicsPipelineId(*recipe);
        } catch (...) {
            return PipelineIdText{};
        }
    };
    const auto traceUse = [&](const char* firstUse, const char* how, double milliseconds) noexcept {
        try {
            const auto id = recipeId();
            if (id[0] == '\0') return;
            if (firstUse != nullptr) traceFirstGraphicsUse(id, firstUse);
            if (how == nullptr) return;
            char detail[96];
            std::snprintf(detail, sizeof(detail), "(in game, %s%s, %.0f ms)", deferredBuildWorker ? "deferred worker, " : buildingRequest ? "hand-over, " : "", how, milliseconds);
            TracePipelineId("create", id.data(), "built", (detail + TracedGraphicsStages(context, state, shaders)).c_str());
        } catch (...) {
        }
    };
    const auto since = [](std::chrono::steady_clock::time_point started) {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    };
    if (disabled) {
        if (traced) traceUse("create", nullptr, 0.0);
        const auto started = std::chrono::steady_clock::now();
        auto pipeline = std::make_shared<Pipeline>(context, state, vertexInput, resources, shaders, attachmentLayout);
        if (traced) traceUse(nullptr, "store off", since(started));
        return pipeline;
    }
    auto& store = Pipelines();
    struct PipelineKeyStorage {};
    auto& storage = HostThreadLocal<std::vector<std::byte>, PipelineKeyStorage>();
    const auto buildPrivate = [&](const char* how) {
        if (traced) traceUse("create", nullptr, 0.0);
        const auto started = std::chrono::steady_clock::now();
        auto pipeline = std::make_shared<Pipeline>(context, state, vertexInput, resources, shaders, attachmentLayout);
        if (traced) traceUse(nullptr, how, since(started));
        return pipeline;
    };
    const bool narrowLibraryKeys = narrowLibraryKeysNow();
    const auto length = pipelineKey(storage, context, state, vertexInput, resources, shaders, attachmentLayout, narrowLibraryKeys);
    const std::span<const std::byte> key(storage.data(), length);
    if (key.empty()) {
        {
            std::lock_guard lock(store.mutex);
            ++store.uncached;
            ++store.totals.uncached;
        }
        return buildPrivate("uncached");
    }
    const auto hash = hashKey(key);
    const bool tracesUse = traced && !deferredBuildWorker && !buildingRequest;
    PipelineIdText residentId{};
    bool unrecorded = false;
    // The store's entry of the key, or nullptr with `found` telling a miss (the key is new) from a
    // collision (another configuration owns the hash, so this one stays private).
    const auto lookup = [&](bool& collision) -> std::shared_ptr<Pipeline> {
        collision = false;
        const auto found = store.index.find(hash);
        if (found == store.index.end()) return nullptr;
        const auto it = found->second;
        if (it->key.size() != key.size() || std::memcmp(it->key.data(), key.data(), key.size()) != 0) {
            collision = true;
            return nullptr;
        }
        // The key names the device handle, which the loader may reuse for a device created after
        // this one was destroyed without ClearCachedPipelines: such an entry is a miss.
        if (alive(*it, context)) {
            store.entries.splice(store.entries.end(), store.entries, it);
            if (tracesUse && !it->firstUseTraced) {
                it->firstUseTraced = true;
                residentId = it->id;
            }
            if (!buildingRequest && it->unrecorded) {
                it->unrecorded = false;
                unrecorded = true;
            }
            return it->pipeline;
        }
        abandon(store, it);
        return nullptr;
    };
    const auto record = [&] {
        if (PipelineJournalEnabled() && !PipelineJournalReplaying() && state.tessellationCapture == nullptr) RecordGraphicsPipeline(MakeGraphicsPipelineRecipe(state, vertexInput, resources, shaders, attachmentLayout), shaders);
    };
    std::shared_ptr<Pipeline> resident;
    const auto serveResident = [&] {
        if (residentId[0] != '\0') traceFirstGraphicsUse(residentId, "hit");
        if (unrecorded) record();
        return resident;
    };
    std::shared_ptr<PipelineStore::Build> claim;
    std::shared_ptr<PipelineStore::Build> joined;
    bool prebuilt = false;
    bool collision = false;
    {
        std::lock_guard lock(store.mutex);
        reportPipelines(store);
        if (!buildingRequest && !store.retired.empty()) store.retired.erase(context.device);
        if (buildingRequest && store.retired.contains(context.device)) return nullptr;
        if (auto pipeline = lookup(collision)) {
            ++store.hits;
            ++store.totals.hits;
            if (storeHash != nullptr) *storeHash = hash;
            resident = std::move(pipeline);
        } else if (!collision) {
            const auto found = store.building.find(hash);
            const bool requested = found != store.building.end() && buildingRequest && found->second.get() == requestClaim;
            if (found != store.building.end() && !std::ranges::equal(found->second->key, key)) {
                collision = true;
            } else if (found != store.building.end() && !requested && !found->second->queued) {
                joined = found->second;
                ++store.handover.joined;
            } else {
                ++store.misses;
                ++store.totals.misses;
                noteStoreReturn(store, hash);
                if (found == store.building.end()) {
                    claim = std::make_shared<PipelineStore::Build>();
                    claim->key.assign(key.begin(), key.end());
                    claim->device = context.device;
                    if (PipelineIdsTraced()) claim->id = recipeId();
                    store.building.emplace(hash, claim);
                } else {
                    claim = found->second;
                    prebuilt = buildingRequest;
                    if (!requested) {
                        claim->queued = false;
                        claim->stop.request_stop();
                        if (PipelineIdsTraced()) claim->id = recipeId();
                        if (!buildingRequest) ++store.handover.takenOver;
                    }
                }
            }
        }
        if (collision) {
            // A different configuration with the same hash keeps the resident entry; this one stays private.
            ++store.uncached;
            ++store.totals.uncached;
        }
    }
    if (collision) return buildPrivate("private");
    if (resident != nullptr) {
        report(PipelineStoreDisposition::Resident);
        return serveResident();
    }
    if (joined != nullptr) {
        if (tracesUse) {
            const auto waited = joined->id[0] != '\0' ? joined->id : recipeId();
            if (waited[0] != '\0') traceFirstGraphicsUse(waited, "wait");
        }
        try {
            resident = joined->result.get();
        } catch (...) {
            if (buildingRequest) throw;
            {
                std::lock_guard lock(store.mutex);
                ++store.handover.joinFailed;
            }
            return CachedPipeline(context, state, vertexInput, resources, shaders, attachmentLayout, created, storeHash, disposition);
        }
        {
            std::lock_guard lock(store.mutex);
            ++store.hits;
            ++store.totals.hits;
            if (lookup(collision) != nullptr && storeHash != nullptr) *storeHash = hash;
        }
        report(joined->disposition == PipelineStoreDisposition::Created ? PipelineStoreDisposition::Resident : joined->disposition);
        return serveResident();
    }
    const auto settle = [&](PipelineStoreDisposition value, const std::shared_ptr<Pipeline>& result) {
        claim->disposition = value;
        settleBuild(store, hash, claim, result, nullptr);
        report(value);
    };
    // Built outside the mutex: a draw that finds its pipeline resident is not held behind another
    // thread's build (the journal replay builds here too), and a device's driver compiles in
    // parallel when several threads build at once.
    if (traced) traceUse("create", nullptr, 0.0);
    const auto started = std::chrono::steady_clock::now();
    std::shared_ptr<Pipeline> pipeline;
    try {
        pipeline = std::make_shared<Pipeline>(context, state, vertexInput, resources, shaders, attachmentLayout);
    } catch (...) {
        std::lock_guard lock(store.mutex);
        settleBuild(store, hash, claim, nullptr, std::current_exception());
        throw;
    }
    if (traced) traceUse(nullptr, "store miss", since(started));
    const auto createdId = PipelineIdsTraced() ? recipeId() : PipelineIdText{};
    const bool replaying = PipelineJournalReplaying();
    {
        std::lock_guard lock(store.mutex);
        if (buildingRequest && store.retired.contains(context.device)) {
            settleBuild(store, hash, claim, nullptr, std::make_exception_ptr(std::runtime_error("AGC graphics: the device of a handed-over pipeline build was retired during the build")));
            return nullptr;
        }
        if (prebuilt) ++store.handover.prebuilt;
        if (!buildingRequest) ++store.handover.createdAtUse;
        if (GuestMemory::GpuMutex().HeldByThisThread()) ++store.handover.createdLocked;
        if (pipeline->NarrowLibraryKeys() != narrowLibraryKeys) {
            ++store.uncached;
            ++store.totals.uncached;
            settle(PipelineStoreDisposition::Private, pipeline);
            return pipeline;
        }
        if (auto raced = lookup(collision)) {
            resident = std::move(raced);
            if (storeHash != nullptr) *storeHash = hash;
            settle(PipelineStoreDisposition::Resident, resident);
            return serveResident();
        }
        if (collision) {
            ++store.uncached;
            ++store.totals.uncached;
            settle(PipelineStoreDisposition::Private, pipeline);
            return pipeline;
        }
        // Entries of another device belong to one the driver replaced (it does so under the GpuMutex
        // before any draw reaches the new device), whose objects went with it: forget them.
        for (auto it = store.entries.begin(); it != store.entries.end();) {
            it = alive(*it, context) ? std::next(it) : abandon(store, it);
        }
        // A replayed pipeline enters at the least recently used end and never displaces a draw's:
        // the title's own pipelines evict it first, and a full store takes none.
        if (replaying && store.entries.size() >= storeBound(store)) {
            if (store.fixedCapacity || store.capacity >= PipelineStore::MaximumEntries) {
                settle(PipelineStoreDisposition::Full, pipeline);
                return pipeline;
            }
            store.capacity = std::min(store.capacity * 2u, PipelineStore::MaximumEntries);
        }
        settle(PipelineStoreDisposition::Created, pipeline);
        if (replaying) {
            store.entries.push_front({context.device, context.bufferPool, context.bufferPool != nullptr, hash, std::vector<std::byte>(key.begin(), key.end()), pipeline, createdId, false, buildingRequest});
            store.index[hash] = store.entries.begin();
        } else {
            store.entries.push_back({context.device, context.bufferPool, context.bufferPool != nullptr, hash, std::vector<std::byte>(key.begin(), key.end()), pipeline, createdId, false, buildingRequest});
            store.index[hash] = std::prev(store.entries.end());
        }
        while (store.entries.size() > storeBound(store)) {
            const auto victim = std::find_if(store.entries.begin(), store.entries.end(), [](const PipelineStore::Entry& entry) { return entry.pipeline.use_count() == 1; });
            if (victim == store.entries.end()) break;
            const auto evictedHash = victim->hash;
            store.index.erase(victim->hash);
            store.entries.erase(victim);
            noteStoreEviction(store, evictedHash);
            ++store.evicted;
            ++store.totals.evicted;
        }
        if (storeHash != nullptr && store.index.contains(hash)) *storeHash = hash;
    }
    if (created != nullptr) *created = true;
    if (!buildingRequest) record();
    return pipeline;
}

std::shared_ptr<Pipeline> PrebuildCachedPipeline(const Context& context, const State& state, const VertexInputLayout& vertexInput, const PipelineSetLayouts& resources, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout) {
    static const bool disabled = std::getenv("APS5_NO_PIPELINE_CACHE") != nullptr;
    if (disabled) return {};
    struct PrebuildKeyStorage {};
    auto& storage = HostThreadLocal<std::vector<std::byte>, PrebuildKeyStorage>();
    const auto length = pipelineKey(storage, context, state, vertexInput, resources, shaders, attachmentLayout, narrowLibraryKeysNow());
    if (length == 0) return {};
    const std::span<const std::byte> key(storage.data(), length);
    auto& store = Pipelines();
    {
        std::lock_guard lock(store.mutex);
        const auto found = store.index.find(hashKey(key));
        if (found != store.index.end()) {
            if (!std::ranges::equal(found->second->key, key)) return {};
            if (alive(*found->second, context)) return found->second->pipeline;
        }
    }
    return CachedPipeline(context, state, vertexInput, resources, shaders, attachmentLayout);
}

std::shared_ptr<Pipeline> TouchCachedPipeline(const Context& context, std::uint64_t hash, const std::weak_ptr<Pipeline>& expected) {
    auto& store = Pipelines();
    std::lock_guard lock(store.mutex);
    reportPipelines(store);
    const auto found = store.index.find(hash);
    if (found == store.index.end()) return nullptr;
    const auto it = found->second;
    if (it->pipeline.owner_before(expected) || expected.owner_before(it->pipeline) || !alive(*it, context)) return nullptr;
    store.entries.splice(store.entries.end(), store.entries, it);
    ++store.hits;
    ++store.totals.hits;
    return it->pipeline;
}

namespace {

struct DeferredPipelineBuild {
    Context context;
    State state;
    VertexInputLayout vertexInput;
    VkDescriptorSetLayout mainLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout fragmentLayout = VK_NULL_HANDLE;
    bool split = false;
    std::vector<std::uint32_t> mainKey;
    std::vector<std::uint32_t> fragmentKey;
    std::deque<ShaderRecompiler::RecompileResult> programs;
    std::deque<std::vector<ShaderRecompiler::RegisteredImageView>> views;
    std::vector<CompiledShader> shaders;
    VkImageLayout attachmentLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    std::uint64_t hash = 0;
};

struct DeferredPipelineBuilds {
    std::mutex mutex;
    std::condition_variable wake;
    std::condition_variable idle;
    std::deque<std::unique_ptr<DeferredPipelineBuild>> queue;
    std::unordered_map<std::uint64_t, PipelineIdText> pending;
    std::unordered_set<std::uint64_t> failed;
    unsigned running = 0;
    bool started = false;
};

DeferredPipelineBuilds& deferredBuilds() {
    static auto* builds = new DeferredPipelineBuilds();
    return *builds;
}

bool profileDeferredBuilds() {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    return profile;
}

bool pipelineCacheDisabled() {
    static const bool disabled = std::getenv("APS5_NO_PIPELINE_CACHE") != nullptr;
    return disabled;
}

std::size_t deferredPipelineWords() {
    static const std::size_t words = [] {
        const char* value = std::getenv("APS5_ASYNC_PIPELINE_WORDS");
        return value != nullptr ? static_cast<std::size_t>(std::strtoull(value, nullptr, 10)) : std::size_t{0};
    }();
    return words;
}

std::unique_ptr<DeferredPipelineBuild> copyBuild(const Context& context, const State& state, const VertexInputLayout& vertexInput, const PipelineSetLayouts& resources, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout, std::uint64_t hash) {
    auto job = std::make_unique<DeferredPipelineBuild>();
    job->context = context;
    job->state = state;
    job->vertexInput = vertexInput;
    job->mainLayout = resources.main;
    job->fragmentLayout = resources.fragment;
    job->split = resources.split;
    job->mainKey.assign(resources.mainKey.begin(), resources.mainKey.end());
    job->fragmentKey.assign(resources.fragmentKey.begin(), resources.fragmentKey.end());
    job->attachmentLayout = attachmentLayout;
    job->hash = hash;
    for (const auto& shader : shaders) {
        auto copy = shader;
        if (shader.program != nullptr) copy.program = &job->programs.emplace_back(*shader.program);
        if (shader.registeredImageViews != nullptr) copy.registeredImageViews = &job->views.emplace_back(*shader.registeredImageViews);
        job->shaders.push_back(copy);
    }
    return job;
}

void runDeferredBuilds() {
    deferredBuildWorker = true;
    const CompileMemory::Batch batch;
    auto& builds = deferredBuilds();
    for (;;) {
        std::unique_ptr<DeferredPipelineBuild> job;
        {
            std::unique_lock lock(builds.mutex);
            builds.wake.wait(lock, [&] { return !builds.queue.empty(); });
            job = std::move(builds.queue.front());
            builds.queue.pop_front();
            ++builds.running;
        }
        bool failed = false;
        const auto started = std::chrono::steady_clock::now();
        try {
            const PipelineSetLayouts layouts{job->mainLayout, job->fragmentLayout, job->split, job->mainKey, job->fragmentKey};
            static_cast<void>(CachedPipeline(job->context, job->state, job->vertexInput, layouts, job->shaders, job->attachmentLayout));
        } catch (const std::exception& error) {
            failed = true;
            if (profileDeferredBuilds()) AgcDriver::ProfilePrint_nid_no_patch("[pipecache] deferred build 0x%016llx failed: %s\n", static_cast<unsigned long long>(job->hash), error.what());
        }
        const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        if (profileDeferredBuilds()) AgcDriver::ProfilePrint_nid_no_patch("[pipecache] deferred build 0x%016llx finished in %.0f ms\n", static_cast<unsigned long long>(job->hash), elapsed);
        {
            std::lock_guard lock(builds.mutex);
            builds.pending.erase(job->hash);
            if (failed) builds.failed.insert(job->hash);
            job.reset();
            --builds.running;
        }
        builds.idle.notify_all();
    }
}

void awaitDeferredBuilds(VkDevice device) {
    auto& builds = deferredBuilds();
    std::unique_lock lock(builds.mutex);
    for (auto it = builds.queue.begin(); it != builds.queue.end();) {
        if ((*it)->context.device != device) {
            ++it;
            continue;
        }
        builds.pending.erase((*it)->hash);
        it = builds.queue.erase(it);
    }
    builds.idle.wait(lock, [&] { return builds.running == 0; });
    builds.failed.clear();
}

}

bool DefersPipelineBuild(std::span<const CompiledShader> shaders) {
    const auto threshold = deferredPipelineWords();
    if (threshold == 0 || pipelineCacheDisabled()) return false;
    std::size_t words = 0;
    for (const auto& shader : shaders) {
        if (shader.program == nullptr || shader.program->Identity().Empty()) return false;
        words += shader.program->spirv.size();
    }
    return words >= threshold;
}

bool DefersDrawPipelineBuild(const Context& context, const State& state, std::span<const CompiledShader> shaders) {
    return DefersPipelineBuild(shaders) && !(DepthStencilWrites(state) && SampleMaskAfterEarlyTests(context, state, shaders));
}

std::shared_ptr<Pipeline> ResidentPipelineOrDeferredBuild(const Context& context, const State& state, const VertexInputLayout& vertexInput, const PipelineSetLayouts& resources, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout, std::uint64_t* storeHash) {
    if (storeHash != nullptr) *storeHash = 0;
    const bool disabled = pipelineCacheDisabled();
    struct DeferredKeyStorage {};
    auto& storage = HostThreadLocal<std::vector<std::byte>, DeferredKeyStorage>();
    const auto length = disabled ? std::size_t{0} : pipelineKey(storage, context, state, vertexInput, resources, shaders, attachmentLayout, narrowLibraryKeysNow());
    const std::span<const std::byte> key(storage.data(), length);
    if (disabled || key.empty()) return CachedPipeline(context, state, vertexInput, resources, shaders, attachmentLayout, nullptr, storeHash);
    const auto hash = hashKey(key);
    bool synchronous = false;
    {
        auto& store = Pipelines();
        std::lock_guard lock(store.mutex);
        const auto found = store.index.find(hash);
        synchronous = found != store.index.end() && (found->second->key.size() != key.size() || std::memcmp(found->second->key.data(), key.data(), key.size()) != 0 || alive(*found->second, context));
    }
    const bool tracedDeferred = PipelineIdsTraced() && !PipelineJournalReplaying() && !deferredBuildWorker;
    const auto requestedId = [&]() noexcept {
        try {
            return GraphicsPipelineId(MakeGraphicsPipelineRecipe(state, vertexInput, resources, shaders, attachmentLayout));
        } catch (...) {
            return PipelineIdText{};
        }
    };
    const auto traceDeferredUse = [&](const PipelineIdText& id, const char* result) noexcept {
        if (tracedDeferred && id[0] != '\0') traceFirstGraphicsUse(id, result);
    };
    const auto traceQueuedWait = [&](const PipelineIdText& queued) noexcept {
        if (tracedDeferred) traceDeferredUse(queued[0] != '\0' ? queued : requestedId(), "wait");
    };
    auto& builds = deferredBuilds();
    if (!synchronous) {
        std::lock_guard lock(builds.mutex);
        if (const auto queued = builds.pending.find(hash); queued != builds.pending.end()) {
            traceQueuedWait(queued->second);
            return nullptr;
        }
        synchronous = builds.failed.erase(hash) != 0;
    }
    if (synchronous) return CachedPipeline(context, state, vertexInput, resources, shaders, attachmentLayout, nullptr, storeHash);
    auto job = copyBuild(context, state, vertexInput, resources, shaders, attachmentLayout, hash);
    const auto queuedId = PipelineIdsTraced() ? requestedId() : PipelineIdText{};
    {
        std::lock_guard lock(builds.mutex);
        if (const auto [queued, inserted] = builds.pending.try_emplace(hash, queuedId); !inserted) {
            traceQueuedWait(queued->second);
            return nullptr;
        }
        builds.queue.push_back(std::move(job));
        traceDeferredUse(queuedId, "create");
        if (!builds.started) {
            builds.started = true;
            const auto workers = std::max(2u, std::thread::hardware_concurrency() / 4u);
            for (unsigned worker = 0; worker < workers; ++worker) std::thread(runDeferredBuilds).detach();
        }
    }
    builds.wake.notify_one();
    if (profileDeferredBuilds()) AgcDriver::ProfilePrint_nid_no_patch("[pipecache] deferred build 0x%016llx queued, its draws are skipped until it is resident\n", static_cast<unsigned long long>(hash));
    return nullptr;
}

namespace {

struct RequestedPipeline {
    std::unique_ptr<DeferredPipelineBuild> build;
    std::weak_ptr<PipelineStore::Build> claim;
    bool reserved = false;

    RequestedPipeline() = default;
    RequestedPipeline(const RequestedPipeline&) = delete;
    RequestedPipeline& operator=(const RequestedPipeline&) = delete;
    ~RequestedPipeline() {
        if (!reserved) return;
        auto& store = Pipelines();
        std::lock_guard lock(store.mutex);
        --store.queuedBuilds;
    }
};

constexpr std::size_t MaximumQueuedRequests = 32;

void dropRequest(PipelineStore& store, std::uint64_t hash, const std::shared_ptr<PipelineStore::Build>& claim) {
    std::lock_guard lock(store.mutex);
    const auto found = store.building.find(hash);
    if (found == store.building.end() || found->second != claim || !claim->queued) return;
    store.building.erase(found);
    ++store.handover.dropped;
}

void buildRequested(RequestedPipeline& job) {
    auto& store = Pipelines();
    const auto hash = job.build->hash;
    std::shared_ptr<PipelineStore::Build> claim;
    {
        std::lock_guard lock(store.mutex);
        claim = job.claim.lock();
        const auto found = store.building.find(hash);
        if (claim == nullptr || found == store.building.end() || found->second != claim || !claim->queued || store.retired.contains(claim->device)) {
            if (claim != nullptr && found != store.building.end() && found->second == claim && claim->queued) store.building.erase(found);
            ++store.handover.dropped;
            return;
        }
        try {
            ++store.runningRequests[claim->device];
        } catch (const std::exception&) {
            store.building.erase(found);
            ++store.handover.dropped;
            return;
        }
    }
    struct Running {
        PipelineStore& store;
        RequestedPipeline& job;
        std::shared_ptr<PipelineStore::Build>& claim;
        const VkDevice device;
        ~Running() {
            claim.reset();
            job.build.reset();
            std::lock_guard lock(store.mutex);
            if (const auto found = store.runningRequests.find(device); found != store.runningRequests.end() && --found->second == 0) store.runningRequests.erase(found);
            store.requestsSettled.notify_all();
        }
    } running{store, job, claim, claim->device};
    std::uint64_t spirvBytes = 0;
    for (const auto& program : job.build->programs) spirvBytes += program.spirv.size() * sizeof(std::uint32_t);
    const auto stop = claim->stop.get_token();
    std::optional<CompileBudget::Hold> hold;
    std::optional<CompileMemory::Background> admission;
    try {
        hold.emplace(BackgroundCompileBudget(job.build->context.driverId), spirvBytes, stop);
        if (hold->Admitted()) admission.emplace(PipelineCompileMemory(job.build->context.compileMemory), spirvBytes, stop);
    } catch (const std::exception&) {
    }
    {
        std::lock_guard lock(store.mutex);
        const auto found = store.building.find(hash);
        const bool waiting = found != store.building.end() && found->second == claim && claim->queued;
        const bool admitted = admission.has_value() && admission->Admitted();
        if (!waiting || !admitted || store.retired.contains(claim->device)) {
            if (waiting && !admitted && !stop.stop_requested()) ++store.handover.memoryRefused;
            if (waiting) store.building.erase(found);
            ++store.handover.dropped;
            return;
        }
        claim->queued = false;
    }
    if (const auto hook = handoverRunningHookForTest.load(std::memory_order_acquire)) hook();
    struct Scope {
        explicit Scope(const void* claim) {
            buildingRequest = true;
            requestClaim = claim;
        }
        ~Scope() {
            buildingRequest = false;
            requestClaim = nullptr;
        }
    };
    std::shared_ptr<Pipeline> pipeline;
    std::exception_ptr failure;
    {
        const Scope scope(claim.get());
        try {
            const auto& build = *job.build;
            const PipelineSetLayouts layouts{build.mainLayout, build.fragmentLayout, build.split, build.mainKey, build.fragmentKey};
            pipeline = CachedPipeline(build.context, build.state, build.vertexInput, layouts, build.shaders, build.attachmentLayout);
        } catch (const std::exception& error) {
            failure = std::current_exception();
            std::lock_guard lock(store.mutex);
            ++store.handover.failed;
            if (std::getenv("APS5_PROFILE_DRAW") != nullptr) AgcDriver::ProfilePrint_nid_no_patch("[pipecache] hand-over build 0x%016llx failed: %s\n", static_cast<unsigned long long>(hash), error.what());
        }
    }
    std::lock_guard lock(store.mutex);
    if (pipeline == nullptr && failure == nullptr) {
        ++store.handover.dropped;
        failure = std::make_exception_ptr(std::runtime_error("AGC graphics: the device of a handed-over pipeline build was retired before the build"));
    }
    settleBuild(store, hash, claim, pipeline, failure);
}

}

bool RequestCachedPipeline(const Context& context, const State& state, const VertexInputLayout& vertexInput, const PipelineSetLayouts& resources, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout, const std::function<bool(std::function<void()>)>& submit) {
    const bool disabled = pipelineCacheDisabled();
    auto& store = Pipelines();
    struct RequestKeyStorage {};
    auto& storage = HostThreadLocal<std::vector<std::byte>, RequestKeyStorage>();
    const bool narrowLibraryKeys = narrowLibraryKeysNow();
    const auto length = disabled ? std::size_t{0} : pipelineKey(storage, context, state, vertexInput, resources, shaders, attachmentLayout, narrowLibraryKeys);
    const std::span<const std::byte> key(storage.data(), length);
    const auto hash = hashKey(key);
    enum class Known { Missing, Covered, Refused };
    const auto known = [&] {
        auto& refused = store.handover.refused[static_cast<std::size_t>(HandoverRefusal::Unkeyed)];
        if (key.empty()) {
            ++refused;
            return Known::Refused;
        }
        if (store.retired.contains(context.device)) {
            ++store.handover.refused[static_cast<std::size_t>(HandoverRefusal::Retired)];
            return Known::Refused;
        }
        if (const auto found = store.index.find(hash); found != store.index.end()) {
            if (!std::ranges::equal(found->second->key, key)) {
                ++refused;
                return Known::Refused;
            }
            if (alive(*found->second, context)) {
                ++store.handover.resident;
                return Known::Covered;
            }
        }
        if (const auto found = store.building.find(hash); found != store.building.end()) {
            if (!std::ranges::equal(found->second->key, key)) {
                ++refused;
                return Known::Refused;
            }
            ++store.handover.inFlight;
            return Known::Covered;
        }
        if (store.queuedBuilds < MaximumQueuedRequests) return Known::Missing;
        ++store.handover.saturated;
        return Known::Refused;
    };
    {
        std::lock_guard lock(store.mutex);
        if (const auto outcome = known(); outcome != Known::Missing) return outcome == Known::Covered;
    }
    auto job = std::make_shared<RequestedPipeline>();
    std::shared_ptr<PipelineStore::Build> claim;
    job->build = copyBuild(context, state, vertexInput, resources, shaders, attachmentLayout, hash);
    PipelineIdText id{};
    if (PipelineIdsTraced()) id = GraphicsPipelineId(MakeGraphicsPipelineRecipe(state, vertexInput, resources, shaders, attachmentLayout));
    {
        std::lock_guard lock(store.mutex);
        if (const auto outcome = known(); outcome != Known::Missing) return outcome == Known::Covered;
        claim = std::make_shared<PipelineStore::Build>();
        claim->key.assign(key.begin(), key.end());
        claim->device = context.device;
        claim->id = id;
        claim->queued = true;
        const auto submissions = store.submittingRequests.try_emplace(context.device).first;
        try {
            store.building.emplace(hash, claim);
        } catch (...) {
            if (submissions->second == 0) store.submittingRequests.erase(submissions);
            throw;
        }
        ++submissions->second;
        job->claim = claim;
        ++store.queuedBuilds;
        job->reserved = true;
        ++store.handover.requested;
    }
    struct Submitting {
        PipelineStore& store;
        const VkDevice device;
        ~Submitting() {
            std::lock_guard lock(store.mutex);
            if (const auto found = store.submittingRequests.find(device); found != store.submittingRequests.end() && --found->second == 0) store.submittingRequests.erase(found);
            store.requestsSettled.notify_all();
        }
    } submitting{store, context.device};
    try {
        if (submit([job] { buildRequested(*job); })) return true;
    } catch (...) {
        dropRequest(store, hash, claim);
        throw;
    }
    dropRequest(store, hash, claim);
    return false;
}

void RetireHandoverRequests(VkDevice device) {
    auto& store = Pipelines();
    std::unique_lock lock(store.mutex);
    store.retired.insert(device);
    store.requestsSettled.wait(lock, [&] { return !store.submittingRequests.contains(device); });
    for (auto it = store.building.begin(); it != store.building.end();) {
        if (it->second->device == device && it->second->queued) {
            it->second->stop.request_stop();
            it = store.building.erase(it);
        } else {
            ++it;
        }
    }
}

void SetHandoverRunningHookForTest(void (*hook)()) {
    handoverRunningHookForTest.store(hook, std::memory_order_release);
}

void NoteHandoverRefusal(HandoverRefusal reason) {
    auto& store = Pipelines();
    std::lock_guard lock(store.mutex);
    ++store.handover.refused[static_cast<std::size_t>(reason)];
}

HandoverPipelineCounters HandoverPipelineTotals() {
    auto& store = Pipelines();
    std::lock_guard lock(store.mutex);
    auto totals = store.handover;
    totals.constructed = pipelinesConstructed.load(std::memory_order_relaxed);
    totals.constructedForRequests = pipelinesConstructedForRequests.load(std::memory_order_relaxed);
    return totals;
}

void BuildPipelineStoreKey(std::vector<std::byte>& key, const Context& context, const State& state, const VertexInputLayout& vertexInput, const PipelineSetLayouts& resources, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout) {
    struct PipelineScratchStorage {};
    auto& storage = HostThreadLocal<std::vector<std::byte>, PipelineScratchStorage>();
    const auto length = pipelineKey(storage, context, state, vertexInput, resources, shaders, attachmentLayout, narrowLibraryKeysNow());
    key.assign(storage.begin(), storage.begin() + static_cast<std::ptrdiff_t>(length));
}

PipelineStoreCounters PipelineStoreTotals() {
    auto& store = Pipelines();
    std::lock_guard lock(store.mutex);
    auto totals = store.totals;
    totals.cached = store.entries.size();
    totals.bound = storeBound(store);
    return totals;
}

bool PipelineStoreCanGrow() {
    auto& store = Pipelines();
    std::lock_guard lock(store.mutex);
    return storeBound(store) < PipelineStore::MaximumEntries && !store.fixedCapacity;
}

void ClearCachedPipelines(VkDevice device) {
    awaitDeferredBuilds(device);
    auto& store = Pipelines();
    std::vector<std::shared_future<std::shared_ptr<Pipeline>>> running;
    {
        std::lock_guard lock(store.mutex);
        store.retired.insert(device);
        for (auto it = store.building.begin(); it != store.building.end();) {
            if (it->second->device != device) {
                ++it;
                continue;
            }
            if (it->second->queued) it->second->stop.request_stop();
            else running.push_back(it->second->result);
            it = store.building.erase(it);
        }
    }
    for (const auto& build : running) build.wait();
    std::unique_lock lock(store.mutex);
    store.requestsSettled.wait(lock, [&] { return !store.runningRequests.contains(device); });
    for (auto it = store.entries.begin(); it != store.entries.end();) {
        if (it->device != device) {
            ++it;
            continue;
        }
        store.index.erase(it->hash);
        it = store.entries.erase(it);
    }
    if (store.entries.empty() && !store.fixedCapacity) {
        store.capacity = 0;
        store.evictedOrder.clear();
        store.evictedKeys.clear();
        store.evictionsSinceCheck = 0;
        store.returnsSinceCheck = 0;
    }
    ClearPipelineLibraries(device);
    ReleasePixelFunctionLds(device);
    ReleaseMeshWindow(device);
    if (auto* uses = createdPipelineIdUses.load(std::memory_order_acquire)) {
        std::lock_guard usesLock(uses->mutex);
        uses->ids.clear();
        uses->full = false;
    }
}

}
