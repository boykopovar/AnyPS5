#include "prx/libc/include/HostThreadLocal.hpp"
#include "SpirvBackend/src/SpirvInstructionOperands.hpp"
#include "Recompiler.hpp"
#include "RdnaDecoder/DiagnosticSink.hpp"
#include "StencilReplay.hpp"
#include <deque>
#include <limits>
#include <algorithm>
#include <array>
#include <cstring>
#include <cstddef>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include "BindlessImageAbi.hpp"
#include "CacheKey.hpp"
#include "CompiledVariant.hpp"
#include "VertexInputSpecialization.hpp"
#include "FragmentOutputSpecialization.hpp"
#include "SpirvBackend/SpirvBufferFormat.hpp"
#include "SpirvBackend/SpirvSpecialization.hpp"
#include <spirv/unified1/spirv.hpp>
#include "SpirvBackend/SpirvAnalysis.hpp"
#include "RdnaDecoder/RdnaDescriptorFormat.hpp"
#include "ShaderDiskCache.hpp"
#include "HostMemory.hpp"
#include <deque>
#include <list>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <mutex>
#include <new>
#include <shared_mutex>
#include <tuple>
#include <unordered_map>
#include "ControlFlow/include/ControlFlow/GraphBuilder.hpp"
#include "ControlFlow/include/ControlFlow/Structurizer.hpp"
#include "RdnaDecoder/include/RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "IntermediateRepresentation/include/IntermediateRepresentation/IrProgram.hpp"
#include "Optimization/include/Optimization/BindingAllocator.hpp"
#include "Optimization/include/Optimization/ConstantFolder.hpp"
#include "Optimization/include/Optimization/DeadCodeEliminator.hpp"
#include "Optimization/include/Optimization/DenormalFlushEliminator.hpp"
#include "Optimization/include/Optimization/DescriptorBindingBuilder.hpp"
#include "Optimization/include/Optimization/HostInterpolationChecker.hpp"
#include "Optimization/include/Optimization/ImageOverwriteProof.hpp"
#include "Optimization/include/Optimization/MaskedSelectEliminator.hpp"
#include "Optimization/include/Optimization/NanPayloadEliminator.hpp"
#include "Optimization/include/Optimization/ReadLaneEliminator.hpp"
#include "Optimization/include/Optimization/GotoPhiRefiner.hpp"
#include "Optimization/include/Optimization/RedundantValueEliminator.hpp"
#include "Optimization/include/Optimization/RequestMemoryView.hpp"
#include "Optimization/include/Optimization/ResourceMaterializer.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "Optimization/include/Optimization/NanFlagPruner.hpp"
#include "Optimization/include/Optimization/ResourceTracker.hpp"
#include "Optimization/include/Optimization/VectorWindowIndexNarrower.hpp"
#include "Optimization/include/Optimization/VectorWindowStoreEliminator.hpp"
#include "Optimization/include/Optimization/ShaderInfoCollector.hpp"
#include "Optimization/include/Optimization/SrtWalker.hpp"
#include "Optimization/include/Optimization/SsaBuilder.hpp"
#include "Optimization/include/Optimization/TessellationLowering.hpp"
#include "SpirvBackend/include/SpirvBackend/SpirvEmitter.hpp"
#include "SpirvBackend/include/SpirvBackend/SpirvAnalysis.hpp"
#include "SpirvBackend/include/SpirvBackend/SpirvEmitterHelpers.hpp"
#if ANYPS5_ENABLE_SPIRV_TOOLS
#include "SpirvBackend/SpirvOptimizer.hpp"
#endif
#include "SpirvBackend/SpirvMemory/SpirvInputOutput.hpp"
#include "Translation/include/Translation/InstructionTranslator.hpp"
#include "Translation/include/Translation/ShaderInputInfoBuilder.hpp"
#include <exception>
#include <stdexcept>
#include <string>
#include <ControlFlow/RequestSerializer.hpp>

namespace ShaderRecompiler {

namespace {

ShaderStageKind toShaderStageKind(ShaderStage stage) {
    switch (stage) {
    case ShaderStage::Compute:
        return ShaderStageKind::Compute;
    case ShaderStage::Vertex:
        return ShaderStageKind::Vertex;
    case ShaderStage::TessellationControl:
        return ShaderStageKind::TessellationControl;
    case ShaderStage::TessellationEvaluation:
        return ShaderStageKind::TessellationEvaluation;
    case ShaderStage::Fragment:
        return ShaderStageKind::Pixel;
    case ShaderStage::Local:
        return ShaderStageKind::Local;
    case ShaderStage::Mesh:
        return ShaderStageKind::Mesh;
    case ShaderStage::Geometry:
        break;
    }
    throw std::runtime_error("ShaderRecompiler::Recompile: unsupported shader stage");
}

}

namespace {

bool MergedHullStage(const RecompileRequest& request) {
    const auto stage = request.shader.stage;
    return (stage == ShaderStage::Local || stage == ShaderStage::TessellationControl) && request.graphics && request.graphics->tessellation && request.graphics->tessellation->mergedHull;
}

bool PixelWave32Subgroups(const RecompileRequest& request) {
    return request.shader.stage == ShaderStage::Fragment && request.context.waveSize == 32u && request.target.pixelWave32Subgroups && request.target.subgroupSize > 32u;
}

// The host subgroup width wave64 programs are laid out for. Debug aid: APS5_SINGLE_LANE=<hex code
// addresses, comma separated, or "all"> keeps the listed programs at one guest lane per invocation.
std::uint32_t HostSubgroupSize(const RecompileRequest& request) {
    const bool vertexStage = request.shader.stage == ShaderStage::Vertex || request.shader.stage == ShaderStage::Local;
    if (vertexStage && !request.target.vertexSubgroups) return 1u;
    if (request.shader.stage == ShaderStage::TessellationEvaluation && !request.target.tessellationEvaluationSubgroups && !(request.graphics && request.graphics->mesh)) return 1u;
    if (request.shader.stage == ShaderStage::TessellationControl && MergedHullStage(request)) return 1u;
    static const std::string list = [] { const char* text = std::getenv("APS5_SINGLE_LANE"); return text ? std::string(text) : std::string(); }();
    if (!list.empty()) {
        if (list == "all") return 64u;
        char address[32];
        std::snprintf(address, sizeof(address), "%llx", static_cast<unsigned long long>(request.shader.codeAddress));
        if (list.find(address) != std::string::npos) return 64u;
    }
    if (PixelWave32Subgroups(request)) return 32u;
    return request.target.subgroupSize;
}

bool CapturesGeometryInput(const RecompileRequest& request) {
    return request.shader.stage == ShaderStage::TessellationEvaluation && request.graphics && request.graphics->mesh;
}

RdnaProgram DecodeStageProgram(ShaderStageKind stage, std::span<const std::uint32_t> code, bool mergedHull, bool vertexHalf) {
    static constexpr std::array<std::uint32_t, 1> EndProgram{0xbf810000u};
    if (stage == ShaderStageKind::Local && mergedHull) {
        RdnaProgram program;
        program.code = EndProgram;
        program.instructions.push_back(DecodeRdnaInstruction(0u, EndProgram, 0u));
        return program;
    }
    if (vertexHalf) {
        auto program = RdnaInstructionDecoder{}.Decode(code);
        const auto guard = std::ranges::find_if(program.instructions, [](const RdnaInstruction& instruction) { return instruction.op == RdnaOpcode::SCbranchExecz; });
        if (guard == program.instructions.end()) throw std::runtime_error("the merged domain and geometry program has no s_cbranch_execz around its vertex half");
        const auto end = std::ranges::find_if(program.instructions, [&](const RdnaInstruction& instruction) { return instruction.programCounter == guard->branchTarget; });
        if (end == program.instructions.end() || end <= guard) throw std::runtime_error("the vertex half of the merged domain and geometry program ends outside the program");
        *end = DecodeRdnaInstruction(end->programCounter, EndProgram, 0u);
        program.instructions.erase(std::next(end), program.instructions.end());
        return program;
    }
    if (stage != ShaderStageKind::Local || GcnGuestShaders()) return RdnaInstructionDecoder{}.Decode(code);
    auto program = DecodeRdnaFrontProgram(code);
    program.instructions.back() = DecodeRdnaInstruction(program.instructions.back().programCounter, EndProgram, 0u);
    return program;
}

ShaderStageInputInfo RequestInputInfo(const RecompileRequest& request) {
    const auto* mesh = request.graphics && request.graphics->mesh ? &*request.graphics->mesh : nullptr;
    std::optional<TessellationConfiguration> tessellationCopy;
    if (request.graphics && request.graphics->tessellation) {
        tessellationCopy = *request.graphics->tessellation;
        tessellationCopy->instancePatches = TessellationInstancePatches(request);
        const auto& capabilities = request.target.supportedCapabilities;
        tessellationCopy->drawParameters = std::find(capabilities.begin(), capabilities.end(), static_cast<std::uint32_t>(spv::CapabilityDrawParameters)) != capabilities.end();
    }
    const auto* tessellation = tessellationCopy ? &*tessellationCopy : nullptr;
    return BuildShaderStageInputInfo(toShaderStageKind(request.shader.stage), request.context, HostSubgroupSize(request), mesh, tessellation);
}

void ValidateRequestInputs(const RecompileRequest& request) {
    const auto stage = toShaderStageKind(request.shader.stage);
    const bool vertexFamily = stage == ShaderStageKind::Vertex || stage == ShaderStageKind::Local || stage == ShaderStageKind::TessellationControl || stage == ShaderStageKind::TessellationEvaluation || stage == ShaderStageKind::Mesh;
    if (!vertexFamily) {
        static_cast<void>(RequestInputInfo(request));
        return;
    }
    const auto* mesh = request.graphics && request.graphics->mesh ? &*request.graphics->mesh : nullptr;
    const auto* tessellation = request.graphics && request.graphics->tessellation ? &*request.graphics->tessellation : nullptr;
    ValidateVertexStageInputs(stage, request.context, mesh, tessellation);
}

std::uint32_t DeviceMemoryLdsBytes(const RecompileRequest& request, std::uint32_t reservedWorkgroupBytes = 0u) {
    if (!request.context.compute.has_value()) return 0u;
    const auto bytes = static_cast<std::uint64_t>(request.context.compute->ldsSizeDwords) * 4u;
    const auto lockBytes = request.target.sharedInt64Atomics && request.target.spirvVersion >= 0x00010400u && request.context.compute->ldsSizeDwords >= 2u ? 0u : 4u;
    const auto scratchBytes = request.context.compute->scratchDwords != 0u ? 4u : 0u;
    return bytes + lockBytes + scratchBytes + reservedWorkgroupBytes > request.target.maxWorkgroupSharedMemoryBytes ? static_cast<std::uint32_t>(bytes) : 0u;
}

std::uint64_t WorkgroupInvocations(const IrProgram& program, const ShaderWorkgroupInputInfo& workgroup, bool computeDerivatives) {
    auto size = WorkgroupLocalSize(workgroup, computeDerivatives, false, 1u);
    if (program.Metadata().wholeWaveWorkgroup) size = WholeWaveLocalSize(size, program.WaveSize());
    return static_cast<std::uint64_t>(size[0]) * size[1] * size[2];
}

std::uint32_t NarrowReadFirstLaneExchangeBytes(const RecompileRequest& request, std::uint64_t threads) {
    const auto waveSize = request.context.waveSize;
    if ((waveSize != 32u && waveSize != 64u) || request.target.subgroupSize == 0u || request.target.subgroupSize >= 32u) return 0u;
    if (threads <= request.target.subgroupSize) return 0u;
    const auto waves = (threads + waveSize - 1u) / waveSize;
    return static_cast<std::uint32_t>((threads + waves) * 4u);
}

std::uint32_t NarrowWaveExchangeBytes(const RecompileRequest& request, std::uint64_t threads) {
    const auto waveSize = request.context.waveSize;
    const auto subgroupSize = request.target.subgroupSize;
    if ((waveSize != 32u && waveSize != 64u) || subgroupSize <= 1u || subgroupSize >= 32u) return 0u;
    return threads > subgroupSize && threads <= waveSize ? 64u * 4u : 0u;
}
std::uint32_t OrderedLdsScratchBytes(const RecompileRequest& request, const ShaderWorkgroupInputInfo& workgroup, bool computeDerivatives, bool hasOrderedExchange) {
    if (!hasOrderedExchange || request.shader.stage != ShaderStage::Compute) return 0u;
    const std::uint32_t waveSize = request.context.waveSize;
    const std::uint32_t hostSubgroup = workgroup.hostSubgroupSize;
    const std::uint32_t laneCount = waveSize == 64u && hostSubgroup == 32u ? 2u : 1u;
    return OrderedLdsScratchDwords(workgroup, waveSize, hostSubgroup, laneCount, computeDerivatives, false, true, IrShaderStage::Compute) * 4u;
}

std::uint32_t SpannedWaveWorkgroupBytes(const RecompileRequest& request, const ShaderWorkgroupInputInfo& workgroup, bool computeDerivatives, bool liveSpannedBallot, bool liveSpannedShuffle, bool splitAllowed) {
    if (request.shader.stage != ShaderStage::Compute || request.context.waveSize != 64u || HostSubgroupSize(request) != 32u || !request.target.spannedWaves || computeDerivatives) return 0u;
    const auto threads = static_cast<std::uint64_t>(std::max(workgroup.threadsNum[0], 1u)) * std::max(workgroup.threadsNum[1], 1u) * std::max(workgroup.threadsNum[2], 1u);
    if (threads != 64u && !(splitAllowed && request.target.splitWaveGroups && request.context.splitState.empty() && request.context.compute.has_value() && !request.context.compute->PartialGroups() && request.context.compute->scratchDwords == 0u && threads > 64u && threads % 64u == 0u)) return 0u;
    std::uint32_t bytes = 0u;
    if (liveSpannedBallot && !request.target.spannedAnySubgroup) bytes += 16u;
    if ((liveSpannedBallot && request.target.spannedAnySubgroup) || liveSpannedShuffle) bytes += 256u;
    return bytes;
}

bool BindlessLowering(const RecompileRequest& request) {
    if (!request.target.bindlessImages) return false;
    if (request.shader.stage != ShaderStage::Fragment) return true;
    const auto& capabilities = request.target.supportedCapabilities;
    const auto supports = [&](std::uint32_t capability) { return std::ranges::find(capabilities, capability) != capabilities.end(); };
    if (request.target.bindlessFragmentSubgroups && request.target.subgroupSize >= 4u &&
        supports(spv::CapabilityGroupNonUniformQuad) && supports(spv::CapabilityGroupNonUniformBallot)) return true;
    static std::atomic_flag logged;
    if (!logged.test_and_set(std::memory_order_relaxed)) std::fputs("ShaderRecompiler: bindless fragment sampling falls back to conventional image tables without fragment quad operations\n", stderr);
    return false;
}

bool HardwareFloat32Flush(const RecompileRequest& request) {
    return request.target.float32FlushToZero && (!request.context.floatMode.has_value() || ((request.context.floatMode->floatMode >> 4u) & 3u) == 0u);
}

class ScopedRequestGcnOverride {
public:
    explicit ScopedRequestGcnOverride(std::optional<bool> enabled) : active(enabled.has_value()), previous(enabled ? ExchangeThreadGcnGuestShadersOverride(*enabled) : std::nullopt) {}
    ~ScopedRequestGcnOverride() {
        if (active) ExchangeThreadGcnGuestShadersOverride(previous);
    }
    ScopedRequestGcnOverride(const ScopedRequestGcnOverride&) = delete;
    ScopedRequestGcnOverride& operator=(const ScopedRequestGcnOverride&) = delete;

private:
    bool active;
    std::optional<bool> previous;
};

std::atomic<std::uint64_t> frontEndBuilds{0};

}

SharedVectorRegisters GuestSharedVectorRegisters(const GuestContext& context) {
    if (!context.compute.has_value() || context.compute->sharedVgprBlocks == 0u) return {};
    if (context.waveSize != 64u) throw std::runtime_error("ShaderRecompiler: wave-shared VGPRs in a wave32 program are not modeled");
    const SharedVectorRegisters registers{(context.compute->granulatedVgprCount + 1u) * 4u, context.compute->sharedVgprBlocks * 8u};
    if (registers.base + registers.count > 256u) throw std::runtime_error("ShaderRecompiler: wave-shared VGPRs reach past v255");
    return registers;
}

struct PreparedControlFlow {
    PreparedControlFlow(const RecompileRequest& request, const SwappcInfo& swappcInfo)
        : gcnGuestShaders(request.gcnGuestShaders.value_or(GcnGuestShaders())), stage(request.shader.stage), mergedHull(MergedHullStage(request)), fallbacks(swappcInfo.linkedCallFallbacks.begin(), swappcInfo.linkedCallFallbacks.end()), swappc(WithFallbacks(swappcInfo, fallbacks)), code(request.shader.code.begin(), request.shader.code.end()),
          vertexHalf(CapturesGeometryInput(request)), decoded(DecodeStageProgram(toShaderStageKind(request.shader.stage), code, mergedHull, vertexHalf)), cfg(GraphBuilder{}.Build(decoded, &swappc)) {
        Structurizer{}.Structurize(cfg);
    }

    PreparedControlFlow(const PreparedControlFlow&) = delete;
    PreparedControlFlow& operator=(const PreparedControlFlow&) = delete;

    bool Matches(const RecompileRequest& request, const SwappcInfo& swappcInfo) const {
        return gcnGuestShaders == request.gcnGuestShaders.value_or(GcnGuestShaders()) && stage == request.shader.stage && mergedHull == MergedHullStage(request) && vertexHalf == CapturesGeometryInput(request) && swappc.fetchCallAllowed == swappcInfo.fetchCallAllowed &&
               swappc.userDataBaseRegister == swappcInfo.userDataBaseRegister && swappc.userDataCount == swappcInfo.userDataCount && swappc.waveSize == swappcInfo.waveSize &&
               std::ranges::equal(fallbacks, swappcInfo.linkedCallFallbacks) && std::ranges::equal(code, request.shader.code);
    }

    static SwappcInfo WithFallbacks(SwappcInfo info, const std::vector<std::uint32_t>& fallbacks) {
        info.linkedCallFallbacks = fallbacks;
        return info;
    }

    bool gcnGuestShaders;
    ShaderStage stage;
    bool mergedHull;
    std::vector<std::uint32_t> fallbacks;
    SwappcInfo swappc;
    std::vector<std::uint32_t> code;
    bool vertexHalf;
    RdnaProgram decoded;
    ControlFlowGraph cfg;
};

std::shared_ptr<const PreparedControlFlow> ShaderPreparationContext::AcquireFrontend(const RecompileRequest& request) {
    const ScopedRequestGcnOverride gcnOverride(request.gcnGuestShaders);
    const auto inputInfo = RequestInputInfo(request);
    const SwappcInfo swappc{inputInfo.vertex != nullptr, request.context.userDataBaseRegister, static_cast<std::uint32_t>(request.context.userData.size()), request.context.waveSize, request.context.linkedCallFallbacks};
    static const bool reuse = std::getenv("APS5_NO_PERF_FRONTEND_PAIR") == nullptr;
    if (reuse && frontend != nullptr && frontend->Matches(request, swappc)) {
        return frontend;
    }
    auto prepared = std::make_shared<const PreparedControlFlow>(request, swappc);
    if (reuse) {
        frontend = prepared;
    }
    return prepared;
}

std::uint64_t FrontEndBuilds() {
    return frontEndBuilds.load(std::memory_order_relaxed);
}

std::uint32_t ShaderPreparationContext::ResourcePrograms() const {
    return resourcePrograms;
}

IrProgram PrepareResourceProgram(const RecompileRequest& request) {
    return PrepareResourceProgram(request, nullptr);
}

IrProgram BuildResourceProgram(const RecompileRequest& request, ShaderPreparationContext* preparation, bool bufferLoadsIgnorePrevious) {
    const ScopedRequestGcnOverride gcnOverride(request.gcnGuestShaders);
    frontEndBuilds.fetch_add(1, std::memory_order_relaxed);
    ShaderPreparationContext local;
    auto& context = preparation != nullptr ? *preparation : local;
    ++context.resourcePrograms;
    context.interfaceSource.reset();
    context.interfaceProgram.reset();
    const auto frontend = context.AcquireFrontend(request);
    const auto stageKind = toShaderStageKind(request.shader.stage);
    const auto inputInfo = RequestInputInfo(request);
    const auto& decoded = frontend->decoded;
    const auto& cfg = frontend->cfg;
    const bool hasOrderedExchange = stageKind == ShaderStageKind::Compute && std::any_of(decoded.instructions.begin(), decoded.instructions.end(), [](const RdnaInstruction& instruction) {
        return instruction.op == RdnaOpcode::DsCondxchg32RtnB64;
    });

    TranslateOptions translateOptions {};
    translateOptions.stage = stageKind;
    translateOptions.shaderHash = request.shader.codeAddress;
    translateOptions.waveSize = request.context.waveSize;
    translateOptions.userDataBaseRegister = request.context.userDataBaseRegister;
    translateOptions.gcnLegacyVertexInputs = GcnGuestShaders() && request.context.userDataBaseRegister == 0u;
    translateOptions.userDataCount = static_cast<std::uint32_t>(request.context.userData.size());
    translateOptions.scratchDwords = request.context.compute.has_value() ? request.context.compute->scratchDwords : 0u;
    const auto sharedVectors = GuestSharedVectorRegisters(request.context);
    translateOptions.sharedVectorBase = sharedVectors.base;
    translateOptions.sharedVectorCount = sharedVectors.count;
    const auto orderedScratchBytes = inputInfo.compute == nullptr ? 0u : OrderedLdsScratchBytes(request, *inputInfo.compute, false, hasOrderedExchange);
    translateOptions.sharedMemoryBytes = DeviceMemoryLdsBytes(request, orderedScratchBytes);
    const bool hostInterpolationFirst = stageKind == ShaderStageKind::Pixel && request.target.fragmentShaderBarycentricEnabled && request.target.hostInterpolationFirst;
    const bool emulatedBarycentrics = stageKind == ShaderStageKind::Pixel && request.graphics.has_value() && request.graphics->emulateBarycentrics;
    translateOptions.fragmentShaderBarycentricEnabled = emulatedBarycentrics || (request.target.fragmentShaderBarycentricEnabled && !hostInterpolationFirst);
    const auto supports = [&](spv::Capability capability) { return std::ranges::find(request.target.supportedCapabilities, static_cast<std::uint32_t>(capability)) != request.target.supportedCapabilities.end(); };
    translateOptions.nativeFloat16 = supports(spv::CapabilityFloat16) && supports(spv::CapabilityRoundingModeRTE) && supports(spv::CapabilityDenormPreserve);
    translateOptions.interpolationFunctions = supports(spv::CapabilityInterpolationFunction);
    translateOptions.hostInterpolationOffsets = hostInterpolationFirst || !request.target.fragmentBarycentricBuiltins;
    translateOptions.nativeFloat16Fma = translateOptions.nativeFloat16 && ((supports(spv::CapabilityFMAKHR) && request.target.fmaFloat16) || request.target.float16FusedFma);
    translateOptions.float16HostNans = translateOptions.nativeFloat16 && request.target.float16HostNans;
    translateOptions.nativeInteger16 = supports(spv::CapabilityInt16);
    translateOptions.bufferLoadsIgnorePrevious = bufferLoadsIgnorePrevious;
    translateOptions.floatMode = request.context.floatMode;
    translateOptions.float32FlushToZero = HardwareFloat32Flush(request);
    translateOptions.float32FlushDeclared = supports(spv::CapabilityDenormFlushToZero);
    translateOptions.inputInfo = inputInfo;
    translateOptions.float32DenormPreserve = request.target.float32DenormPreserve;
    translateOptions.float64 = supports(spv::CapabilityFloat64);

    constexpr InstructionTranslator translator;

    if (frontend->mergedHull && cfg.hasFetchCall) throw std::runtime_error("a merged hull program that calls a fetch subroutine is unsupported");
    EmbeddedFetchPlan embeddedFetch;
    if ((stageKind == ShaderStageKind::Vertex || stageKind == ShaderStageKind::Local) && !frontend->mergedHull && inputInfo.vertex != nullptr && inputInfo.vertex->fetchEmbedded) {
        embeddedFetch = EmbeddedVertexFetchAnalyzer{}.Analyze(decoded, inputInfo.vertex->fetchAttribReg, inputInfo.vertex->fetchBufferReg, request.context.userDataBaseRegister, static_cast<std::uint32_t>(request.context.userData.size()), request.context.waveSize);
        translateOptions.embeddedFetch = &embeddedFetch;
    }
    SplitStateAbi::DecodedPlan splitState;
    if (!request.context.splitState.empty()) {
        if (stageKind != ShaderStageKind::Compute) throw std::runtime_error("only a compute program can split its state");
        splitState = SplitStateAbi::Decode(request.context.splitState);
        splitState.plan.points = splitState.points;
        splitState.plan.registers = splitState.registers;
        splitState.plan.assumed = splitState.assumed;
        translateOptions.splitState = &splitState.plan;
    }
    if (!request.context.liftedOffsets.empty() && stageKind != ShaderStageKind::Compute) throw LiftedOffsetError("only a compute program lifts load offsets");
    translateOptions.liftedOffsets = request.context.liftedOffsets;
    auto program = translator.Translate(decoded, cfg, translateOptions);
    if (emulatedBarycentrics) program.Metadata().barycentricEmulation = true;
    // Debug aid: APS5_DUMP_IR=<hex code address> (or "all") prints the program after each front-end pass.
    const auto dumpIr = [&](const char* pass) {
        static const std::string list = [] { const char* text = std::getenv("APS5_DUMP_IR"); return text ? std::string(text) : std::string(); }();
        if (list.empty()) return;
        char address[32];
        std::snprintf(address, sizeof(address), "%llx", static_cast<unsigned long long>(request.shader.codeAddress));
        if (list != "all" && list.find(address) == std::string::npos) return;
        std::fprintf(stderr, "==== IR 0x%s after %s\n%s\n", address, pass, ProgramToString(program).c_str());
    };

    constexpr SsaBuilder ssaBuilder;
    constexpr ConstantFolder constantFolder;
    constexpr DeadCodeEliminator deadCodeEliminator;
    constexpr ReadLaneEliminator readLaneEliminator;
    constexpr MaskedSelectEliminator maskedSelectEliminator;
    constexpr VectorWindowIndexNarrower vectorWindowIndexNarrower;
    constexpr VectorWindowStoreEliminator vectorWindowStoreEliminator;
    const bool computeQuads = inputInfo.compute != nullptr && !inputInfo.compute->partialGroups && supports(spv::CapabilityComputeDerivativeGroupLinearKHR) &&
        std::ranges::any_of(request.target.supportedExtensions, [](std::string_view extension) { return extension == "SPV_KHR_compute_shader_derivatives" || extension == "SPV_NV_compute_shader_derivatives"; }) &&
        std::uint64_t{std::max(inputInfo.compute->threadsNum[0], 1u)} * std::max(inputInfo.compute->threadsNum[1], 1u) * std::max(inputInfo.compute->threadsNum[2], 1u) % 4u == 0u;
    const auto simplify = [&] {
        program.Metadata().computeSamplesBaseLevel = stageKind == ShaderStageKind::Compute && !computeQuads;
        dumpIr("translate");
        ssaBuilder.Rewrite(program);
        dumpIr("ssa");

        constantFolder.Fold(program);
        deadCodeEliminator.RemoveIdentities(program);
        deadCodeEliminator.Eliminate(program);
        const auto pruned = NanFlagPruner{}.Prune(program);
        program.Metadata().nanSpeculationPrunedChecks += pruned.removedChecks;
        if (pruned.removedChecks != 0u) {
            constantFolder.Fold(program);
            deadCodeEliminator.RemoveIdentities(program);
            deadCodeEliminator.Eliminate(program);
        }
        dumpIr("fold");

        const auto readLaneStats = readLaneEliminator.Eliminate(program, translateOptions.waveSize, HostSubgroupSize(request));
        if (readLaneStats.rewrittenReads != 0u) {
            constantFolder.Fold(program);
            deadCodeEliminator.RemoveIdentities(program);
            deadCodeEliminator.Eliminate(program);
        }

        if (vectorWindowIndexNarrower.Narrow(program).narrowedLoads != 0u) {
            constantFolder.Fold(program);
            deadCodeEliminator.Eliminate(program);
        }

        if (vectorWindowStoreEliminator.Eliminate(program).removedStores != 0u) {
            deadCodeEliminator.Eliminate(program);
        }

        if (const auto maskedSelects = maskedSelectEliminator.Eliminate(program); maskedSelects.removedSelects != 0u) {
            const bool liveAncillary = std::ranges::any_of(program.Blocks(), [](const auto& block) {
                return std::ranges::any_of(block->Instructions(), [](const IrValue* value) {
                    return value->Opcode() == IrOpcode::GetBuiltin && value->HasUses() && value->Argument(0)->Resolve()->ImmediateU32() == static_cast<std::uint32_t>(StageInputKind::PackedAncillary);
                });
            });
            if (liveAncillary || maskedSelects.immediateSelects != 0u) {
                constantFolder.Fold(program);
                deadCodeEliminator.RemoveIdentities(program);
                deadCodeEliminator.Eliminate(program);
            } else {
                deadCodeEliminator.RemoveIdentities(program);
                deadCodeEliminator.Eliminate(program);
            }
        }
        if (constantFolder.ComposePackedAncillary(program)) {
            deadCodeEliminator.Eliminate(program);
        }
    };
    simplify();
    bool liveReadFirstLane = false;
    bool computeDerivatives = false;
    bool liveSpannedBallot = false;
    bool liveSpannedShuffle = false;
    bool hasSplitBlocker = false;
    for (const IrBlock* block : program.BlockOrder()) {
        for (const IrValue* value : block->Instructions()) {
            const auto opcode = value->Opcode();
            liveReadFirstLane = liveReadFirstLane || opcode == IrOpcode::ReadFirstLane;
            computeDerivatives = computeDerivatives || opcode == IrOpcode::ImageQueryLod;
            hasSplitBlocker = hasSplitBlocker || SharedAccessOf(opcode) != SharedAccess::None || opcode == IrOpcode::Barrier || opcode == IrOpcode::Sendmsg || opcode == IrOpcode::DataAppend || opcode == IrOpcode::DataConsume || opcode == IrOpcode::DataOrderedCount || opcode == IrOpcode::DataOrderedSwap;
            switch (opcode) {
            case IrOpcode::Ballot:
                liveSpannedBallot = true;
                break;
            case IrOpcode::DppUpdateU32: {
                const auto flags = value->Flags<DppMoveFlags>();
                if (!flags.fetchInactive && (flags.control & DppMoveFlags::Lanes8) == 0u) liveSpannedBallot = true;
                break;
            }
            case IrOpcode::ReadLane:
            case IrOpcode::HalfSwapU32:
                liveSpannedShuffle = true;
                break;
            case IrOpcode::ReadFirstLane:
            case IrOpcode::DataAppend:
            case IrOpcode::DataConsume:
            case IrOpcode::DataOrderedCount:
            case IrOpcode::DataOrderedSwap:
                liveSpannedBallot = true;
                liveSpannedShuffle = true;
                break;
            case IrOpcode::DppMoveU32:
                if (!value->Flags<DppMoveFlags>().fetchInactive) liveSpannedBallot = true;
                if (request.target.spannedAnySubgroup || request.target.spannedShuffleThroughMemory) liveSpannedShuffle = true;
                break;
            case IrOpcode::Permlane16U32:
                if (!value->Flags<PermlaneFlags>().fetchInactive) liveSpannedBallot = true;
                if (request.target.spannedAnySubgroup || request.target.spannedShuffleThroughMemory) liveSpannedShuffle = true;
                break;
            case IrOpcode::PermuteU32:
                if (request.target.spannedAnySubgroup || request.target.spannedShuffleThroughMemory) liveSpannedShuffle = true;
                break;
            case IrOpcode::BpermuteU32:
            case IrOpcode::SwizzleU32:
                liveSpannedBallot = true;
                if (request.target.spannedAnySubgroup || request.target.spannedShuffleThroughMemory) liveSpannedShuffle = true;
                break;
            default:
                break;
            }
        }
    }
    for (const auto& info : program.Metadata().blockInfo) {
        if (info.terminator.kind == TerminatorKind::ConditionalBranch && IsWaveMaskBranch(info.terminator.condition)) {
            liveSpannedBallot = true;
        }
    }
    const auto invocations = inputInfo.compute == nullptr ? 0u : WorkgroupInvocations(program, *inputInfo.compute, computeDerivatives);
    const auto exchangeBytes = (liveReadFirstLane ? NarrowReadFirstLaneExchangeBytes(request, invocations) : 0u) + NarrowWaveExchangeBytes(request, invocations) + (inputInfo.compute == nullptr ? 0u : OrderedLdsScratchBytes(request, *inputInfo.compute, computeDerivatives, hasOrderedExchange));
    const auto spannedBytes = inputInfo.compute != nullptr ? SpannedWaveWorkgroupBytes(request, *inputInfo.compute, computeDerivatives, liveSpannedBallot, liveSpannedShuffle, !hasSplitBlocker) : 0u;
    const auto reservedWorkgroupBytes = exchangeBytes + spannedBytes;
    if (translateOptions.sharedMemoryBytes == 0u && reservedWorkgroupBytes != 0u && DeviceMemoryLdsBytes(request, reservedWorkgroupBytes) != 0u) {
        translateOptions.sharedMemoryBytes = DeviceMemoryLdsBytes(request, reservedWorkgroupBytes);
        program = translator.Translate(decoded, cfg, translateOptions);
        if (emulatedBarycentrics) program.Metadata().barycentricEmulation = true;
        simplify();
    }
    if (stageKind == ShaderStageKind::Pixel && !translateOptions.fragmentShaderBarycentricEnabled) program.Metadata().barycentricBuiltinsUnnormalized = request.target.fragmentBarycentricBuiltins && !hostInterpolationFirst;
    const auto hostInputs = stageKind == ShaderStageKind::Pixel && !translateOptions.fragmentShaderBarycentricEnabled && !hostInterpolationFirst ? HostInterpolationChecker{}.HostInputs(program, *inputInfo.pixel) : 0u;
    if (stageKind == ShaderStageKind::Pixel && !translateOptions.fragmentShaderBarycentricEnabled && !HostInterpolationChecker{}.Lower(program, *inputInfo.pixel, request.target.fragmentBarycentricBuiltins && !hostInterpolationFirst, !hostInterpolationFirst)) {
        translateOptions.fragmentShaderBarycentricEnabled = true;
        const auto translatePerVertex = [&](std::uint32_t inputs) {
            translateOptions.hostInterpolatedInputs = inputs;
            program = translator.Translate(decoded, cfg, translateOptions);
            program.Metadata().barycentricEmulation = !hostInterpolationFirst;
            simplify();
        };
        translatePerVertex(hostInputs);
        if (hostInputs != 0u && !HostInterpolationChecker{}.LowerHostInputs(program, *inputInfo.pixel)) translatePerVertex(0u);
    }

    if (NanSpeculation().enabled) {
        const auto& metadata = program.Metadata();
        NoteNanSpeculationProgram(static_cast<std::uint32_t>(request.shader.stage), metadata.nanSpeculationKept != 0u, metadata.nanSpeculationDeclines != 0u);
        std::fprintf(stderr, "[recompile] nan speculation 0x%llx stage=%d candidates=%u speculated=%u clean=%u declined=%u checks_pruned=%u f32_fast_ops=%u f32_repaired_ops=%u\n", static_cast<unsigned long long>(request.shader.codeAddress), static_cast<int>(stageKind), metadata.nanSpeculationCandidates, metadata.nanSpeculationKept, metadata.nanSpeculationClean, metadata.nanSpeculationDeclines, metadata.nanSpeculationPrunedChecks, metadata.nanSpeculationFastOps, metadata.nanSpeculationRepairedOps);
    }
    if (stageKind == ShaderStageKind::Pixel) program.Metadata().barycentricBuiltinsReadFragCoord = request.target.barycentricBuiltinsReadFragCoord && !program.Metadata().barycentricEmulation;

    constexpr DenormalFlushEliminator denormalFlushEliminator;
    if (denormalFlushEliminator.Eliminate(program, translateOptions.float32FlushToZero && translateOptions.float32FlushDeclared).removedFlushes != 0u) {
        deadCodeEliminator.Eliminate(program);
    }

    static const bool nanPayloadElimination = std::getenv("APS5_NO_NAN_PAYLOAD_ELIMINATION") == nullptr;
    if (nanPayloadElimination && ExactF32Arithmetic()) {
        constexpr NanPayloadEliminator nanPayloadEliminator;
        if (nanPayloadEliminator.Eliminate(program).removedSelects != 0u) deadCodeEliminator.Eliminate(program);
    }

    if (inputInfo.vertex != nullptr) {
        constexpr TessellationLowering tessellationLowering;
        tessellationLowering.Lower(program, inputInfo.vertex->tess, request.target.tessellation ? &*request.target.tessellation : nullptr);
    }

    deadCodeEliminator.EliminateUnobservedPhis(program);
    deadCodeEliminator.Eliminate(program);
    constexpr GotoPhiRefiner gotoPhiRefiner;
    if (gotoPhiRefiner.Refine(program).replacedOperands != 0u) {
        deadCodeEliminator.Eliminate(program);
    }
    constexpr SrtWalker srtWalker;
    srtWalker.BuildPlan(program);
    deadCodeEliminator.Eliminate(program);
    dumpIr("srt");

    if (request.target.runtimeBufferDescriptors) {
        for (const IrBlock* block : program.BlockOrder()) {
            for (const IrValue* value : block->Instructions()) {
                if (value->Opcode() == IrOpcode::GetAttribute && value->Flags<std::uint32_t>() == 1u) throw std::runtime_error("run-time buffer descriptors: a vertex attribute is fetched through the host vertex input state, which reads its V# outside the shader");
            }
        }
    }
    constexpr ResourceTracker resourceTracker;
    resourceTracker.Track(program, BindlessLowering(request), request.target.runtimeBufferDescriptors);
    deadCodeEliminator.Eliminate(program);
    dumpIr("resources");
    if (inputInfo.compute != nullptr) ProveImageOverwrites(program, {inputInfo.compute->threadsNum[0], inputInfo.compute->threadsNum[1], inputInfo.compute->threadsNum[2]});
    if (stageKind == ShaderStageKind::Compute) {
        const auto baseLevel = [&](const IrValue* value) {
            if (value->Opcode() != IrOpcode::ImageSampleRaw) return false;
            const auto& memory = program.Resources().memoryInfo.at(value->Flags<MemoryFlags>().index);
            return !ImageSampleExplicitLod(memory.imageSampleFlags, IrShaderStage::Compute) && SampleExplicitLod(program, memory);
        };
        if (std::ranges::any_of(program.BlockOrder(), [&](const IrBlock* block) { return std::ranges::any_of(block->Instructions(), baseLevel); })) {
            std::fprintf(stderr, "[recompile] compute shader 0x%llx samples without a LOD at LOD 0: %s\n", static_cast<unsigned long long>(request.shader.codeAddress), program.Metadata().computeSamplesBaseLevel ? "no complete derivative quads" : "descriptor table");
        }
    }
    program.Resources().srgbDecodeFormats = request.target.srgbDecodeFormats;
    program.Resources().maxImageArrayLayers = request.target.maxImageArrayLayers;
    if (request.context.convertedSamples) {
        for (auto& image : program.Resources().info.images) image.convertedSamples = true;
    }
    if (request.context.layerRowSamples) {
        for (auto& image : program.Resources().info.images) image.maxArrayLayers = request.target.maxImageArrayLayers;
    }
    static const bool narrowImageAtomicsDisabled = std::getenv("APS5_NO_NARROW_IMAGE_ATOMICS") != nullptr;
    ResourceMaterializer::MarkNarrowImageAtomics(program, !narrowImageAtomicsDisabled && supports(spv::CapabilityStorageImageReadWithoutFormat) && supports(spv::CapabilityStorageImageWriteWithoutFormat));

    return program;
}

IrProgram PrepareResourceProgram(const RecompileRequest& request, ShaderPreparationContext* preparation) {
    ShaderPreparationContext local;
    auto& context = preparation != nullptr ? *preparation : local;
    try {
        return BuildResourceProgram(request, &context, false);
    } catch (const TessellationRefusal&) {
        return BuildResourceProgram(request, &context, true);
    }
}

// A materialized result of one variant over one snapshot (Recompile(request, capture)): the
// shared immutable object every later capture that reproduces the snapshot receives, so Populate
// and the per-request copy run once per distinct snapshot.
struct MemoPatch {
    static constexpr std::uint32_t NoBinding = ~0u;
    std::vector<std::pair<std::uint32_t, std::vector<std::uint32_t>>> buffers;
    std::vector<std::pair<std::uint32_t, std::vector<std::uint32_t>>> images;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> imageMetadata;
    std::vector<std::uint32_t> userWords;
    std::uint32_t shaderData = NoBinding;
    std::uint32_t flattenedSrt = NoBinding;
    bool pushData = false;
    bool valid = false;
};

struct ResultMemoEntry {
    std::uint64_t variantId = 0;
    std::uint64_t hash = 0;
    std::shared_ptr<const RecompileResult> result;
    std::uint64_t used = 0;
    std::shared_ptr<const MemoPatch> patch;
    std::uint64_t bytes = 0;
};

struct EmissionFailure {
    std::uint64_t codeAddress;
    BindingLayout layout;
    std::exception_ptr failure;
};

constexpr std::size_t ResultMemoSets = 64;
constexpr std::size_t ResultMemoWays = 16;
std::atomic<std::uint64_t>& resultMemoTableBytes() {
    static std::atomic<std::uint64_t> bytes{0};
    return bytes;
}

struct ResultMemoTable {
    std::vector<ResultMemoEntry> entries = std::vector<ResultMemoEntry>(ResultMemoWays);
    std::size_t sets = 1;
    ResultMemoTable() { resultMemoTableBytes().fetch_add(entries.size() * sizeof(ResultMemoEntry), std::memory_order_relaxed); }
    ResultMemoTable(const ResultMemoTable&) = delete;
    ResultMemoTable& operator=(const ResultMemoTable&) = delete;
    ~ResultMemoTable() { resultMemoTableBytes().fetch_sub(entries.size() * sizeof(ResultMemoEntry), std::memory_order_relaxed); }
    auto begin() { return entries.begin(); }
    auto end() { return entries.end(); }
    auto begin() const { return entries.begin(); }
    auto end() const { return entries.end(); }
};

struct MemoResultRef {
    std::uint32_t count = 0;
    std::uint32_t maskedCount = 0;
    std::uint64_t bytes = 0;
};

struct SourceEntry : std::enable_shared_from_this<SourceEntry> {
    std::mutex mutex;
    // The code the entry was built for: the key carries only a hash of it, so a candidate entry is
    // accepted only when its code matches word for word. Owned here because the request's span
    // points into a registration the driver may replace while the entry lives on.
    std::vector<std::uint32_t> code;
    std::vector<std::uint32_t> linkedCallFallbacks;
    std::vector<std::uint32_t> splitState;
    std::vector<std::uint32_t> liftedOffsets;
    std::shared_ptr<const IrResourcePlan> plan;
    std::vector<std::byte> planKey;
    std::uint64_t planShaderHash = 0;
    std::uint64_t planBytes = 0;
    std::uint64_t planUsed = 0;
    bool nanSpeculated = false;
    bool runtimeCaptured = false;
    // A plan build that threw (an unsupported resource chain or control flow) is remembered and
    // rethrown: the front end ran every pass before failing, ~13 ms per dispatch of a shader the
    // title issues every frame (0x1048947300 at the intro video). APS5_NO_FAILURE_MEMO=1 rebuilds.
    std::exception_ptr planFailure;
    std::unique_ptr<IrProgram> program;
    std::uint16_t mrtExportMask = 0;
    bool mrtExportMaskKnown = false;
    std::vector<std::shared_ptr<const CompiledVariant>> variants;
    std::vector<EmissionFailure> emissionFailures;
    std::unique_ptr<ResultMemoTable> memo;
    std::unique_ptr<ResultMemoTable> maskedMemo;
    std::unordered_map<const RecompileResult*, MemoResultRef> resultRefs;
};

namespace {

class PrimedSharedMutex : public std::shared_mutex {
public:
    PrimedSharedMutex() {
        lock();
        unlock();
    }
};

struct ResourceProgram {
    explicit ResourceProgram(const RecompileRequest& request, ShaderPreparationContext* preparation = nullptr, bool reclaim = true) : program(std::make_unique<IrProgram>(PrepareResourceProgram(request, preparation))) {
        const auto clearRegisterState = [](const auto& storage) {
            for (const auto& block : storage) {
                block->ssaScalarValues.fill(nullptr);
                block->ssaVectorValues.fill(nullptr);
                block->ssaThreadBitScalarValues.fill(nullptr);
                block->ssaScalarMaskTags.fill(nullptr);
            }
        };
        clearRegisterState(program->Blocks());
        clearRegisterState(program->Resources().blockStorage);
        if (reclaim) program->ReclaimUnusedValues();
        auto extracted = ResourceMaterializer{}.ExtractPlan(*program);
        if (std::getenv("APS5_VERIFY_SRT_COMPACT") == nullptr) ResourceMaterializer::DropIrStorage(extracted);
        plan = std::make_shared<const IrResourcePlan>(std::move(extracted));
    }

    std::unique_ptr<IrProgram> program;
    std::shared_ptr<const IrResourcePlan> plan;
};

std::shared_ptr<const IrResourcePlan> makeResourcePlan(const RecompileRequest& request) {
    return ResourceProgram(request, nullptr, false).plan;
}

struct SourceKeyHash {
    std::size_t operator()(const std::vector<std::uint64_t>& key) const {
        std::size_t hash = 0;
        for (const auto value : key) {
            hash ^= static_cast<std::size_t>(value) + static_cast<std::size_t>(0x9e3779b97f4a7c15ull) + (hash << 6u) + (hash >> 2u);
            if constexpr (sizeof(std::size_t) < sizeof(value)) hash ^= static_cast<std::size_t>(value >> 32u);
        }
        return hash;
    }
};

bool FailureMemo() {
    static const bool memo = std::getenv("APS5_NO_FAILURE_MEMO") == nullptr;
    return memo;
}

bool diskPlans() {
    static const bool enabled = [] {
        const char* dumpIr = std::getenv("APS5_DUMP_IR");
        return std::getenv("APS5_NO_PERF_DISK_PLANS") == nullptr && (dumpIr == nullptr || *dumpIr == '\0');
    }();
    return enabled && ShaderDiskCache::Enabled() && !DebugProbeActive();
}

bool sameLayout(const BindingLayout& left, const BindingLayout& right);

struct ResourcePlanState {
    std::atomic<std::uint64_t> heldBytes{0};
    std::atomic<std::uint64_t> heldPlans{0};
    std::atomic<std::uint64_t> evictions{0};
    std::atomic<std::uint64_t> reloads{0};
    std::atomic<std::uint64_t> clock{0};
    std::atomic<std::uint64_t> trimmedTo{0};
    std::mutex registryMutex;
    std::vector<std::weak_ptr<SourceEntry>> sources;
    std::mutex trimMutex;
    std::mutex reportMutex;
    std::uint64_t reportedReloads = 0;
    std::uint64_t reportedEvictions = 0;
    std::function<void()> reportHook;
};

ResourcePlanState& resourcePlans() {
    static ResourcePlanState state;
    return state;
}

bool declaresSpecialization(std::span<const std::uint32_t> words, bool (*selected)(std::uint32_t)) {
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = SpirvInstructions::InstructionWordCount(words, cursor);
        const auto op = static_cast<spv::Op>(words[cursor] & 0xffffu);
        if (op == spv::OpFunction) break;
        if (op == spv::OpDecorate && count == 4u && words[cursor + 2u] == spv::DecorationSpecId && selected(words[cursor + 3u])) return true;
        cursor += count;
    }
    return false;
}

std::atomic<std::uint64_t>& resourcePlanBudgetBytes() {
    static std::atomic<std::uint64_t> budget{[] {
        const char* value = std::getenv("APS5_RESOURCE_PLAN_MB");
        if (value != nullptr && *value != '\0') return static_cast<std::uint64_t>(std::strtoull(value, nullptr, 10)) << 20u;
        return std::uint64_t{0};
    }()};
    return budget;
}

std::uint64_t resourcePlanBytes(const IrResourcePlan& plan) {
    const auto bytes = [](const auto& values) { return static_cast<std::uint64_t>(values.capacity()) * sizeof(values[0]); };
    auto total = static_cast<std::uint64_t>(sizeof(IrResourcePlan)) + static_cast<std::uint64_t>(plan.valueStorage.Size()) * sizeof(IrValue) + static_cast<std::uint64_t>(plan.blockStorage.size()) * sizeof(IrBlock);
    for (const auto& value : plan.valueStorage) {
        if (value.Arguments().capacity() > IrOperands::InlineCapacity) total += static_cast<std::uint64_t>(value.Arguments().capacity()) * sizeof(IrValue*);
        total += bytes(value.OperandUses());
    }
    total += bytes(plan.blockStorage) + bytes(plan.memoryInfo) + bytes(plan.descriptorSources) + bytes(plan.controlFlow) + bytes(plan.materializationSources) + bytes(plan.srtReads) + bytes(plan.guardedSrtSlots) + bytes(plan.cleanFlatSlots) + bytes(plan.pureFlatSlots);
    total += bytes(plan.compact.values) + bytes(plan.compact.arguments) + bytes(plan.compact.phiBlockIds) + bytes(plan.compact.phiBlocks) + bytes(plan.compact.sourceDwords) + bytes(plan.compact.srtReads) + bytes(plan.compact.conditions);
    return total;
}

void holdPlan(SourceEntry& source) {
    auto& plans = resourcePlans();
    source.planBytes = resourcePlanBytes(*source.plan);
    source.planUsed = plans.clock.fetch_add(1, std::memory_order_relaxed) + 1u;
    plans.heldBytes.fetch_add(source.planBytes, std::memory_order_relaxed);
    plans.heldPlans.fetch_add(1, std::memory_order_relaxed);
}

std::shared_ptr<const IrResourcePlan> takePlan(SourceEntry& source) {
    if (source.plan == nullptr) return nullptr;
    auto& plans = resourcePlans();
    plans.heldBytes.fetch_sub(source.planBytes, std::memory_order_relaxed);
    plans.heldPlans.fetch_sub(1, std::memory_order_relaxed);
    source.planBytes = 0;
    return std::exchange(source.plan, nullptr);
}

bool reloadPlan(SourceEntry& source) {
    if (source.planKey.empty() || !diskPlans()) return false;
    source.plan = ShaderDiskCache::LoadSharedPlan(source.planKey, source.planShaderHash);
    if (source.plan == nullptr) return false;
    resourcePlans().reloads.fetch_add(1, std::memory_order_relaxed);
    holdPlan(source);
    return true;
}

bool evictablePlan(const SourceEntry& source) {
    return source.plan != nullptr && !source.planKey.empty();
}

void trimResourcePlans(std::uint64_t budget) {
    auto& plans = resourcePlans();
    if (budget == 0 || plans.heldBytes.load(std::memory_order_relaxed) <= budget || !diskPlans()) return;
    std::unique_lock trim(plans.trimMutex, std::try_to_lock);
    if (!trim.owns_lock()) return;
    std::vector<std::shared_ptr<SourceEntry>> sources;
    {
        std::lock_guard lock(plans.registryMutex);
        std::erase_if(plans.sources, [](const auto& weak) { return weak.expired(); });
        sources.reserve(plans.sources.size());
        for (const auto& weak : plans.sources) {
            if (auto source = weak.lock()) sources.push_back(std::move(source));
        }
    }
    struct Owner {
        SourceEntry* source;
        std::uint64_t used;
    };
    struct Candidate {
        std::uint64_t used = 0;
        const IrResourcePlan* plan = nullptr;
        std::vector<Owner> owners;
    };
    std::vector<Candidate> candidates;
    std::unordered_map<const IrResourcePlan*, std::size_t> candidateOf;
    for (const auto& source : sources) {
        std::unique_lock lock(source->mutex, std::try_to_lock);
        if (!lock.owns_lock() || !evictablePlan(*source)) continue;
        const auto [found, inserted] = candidateOf.try_emplace(source->plan.get(), candidates.size());
        if (inserted) candidates.push_back({0, source->plan.get(), {}});
        auto& candidate = candidates[found->second];
        candidate.used = std::max(candidate.used, source->planUsed);
        candidate.owners.push_back({source.get(), source->planUsed});
    }
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& left, const Candidate& right) { return left.used < right.used; });
    const auto target = budget / 4u * 3u;
    std::vector<std::shared_ptr<const IrResourcePlan>> released;
    for (const auto& candidate : candidates) {
        if (plans.heldBytes.load(std::memory_order_relaxed) <= target) break;
        std::vector<std::unique_lock<std::mutex>> locks;
        locks.reserve(candidate.owners.size());
        for (const auto& owner : candidate.owners) {
            std::unique_lock lock(owner.source->mutex, std::try_to_lock);
            if (!lock.owns_lock() || owner.source->plan.get() != candidate.plan || !evictablePlan(*owner.source) || owner.source->planUsed != owner.used) break;
            locks.push_back(std::move(lock));
        }
        if (locks.size() != candidate.owners.size() || candidate.owners.front().source->plan.use_count() != static_cast<long>(candidate.owners.size())) continue;
        for (const auto& owner : candidate.owners) released.push_back(takePlan(*owner.source));
        plans.evictions.fetch_add(candidate.owners.size(), std::memory_order_relaxed);
    }
    plans.trimmedTo.store(plans.heldBytes.load(std::memory_order_relaxed), std::memory_order_relaxed);
}

void trimResourcePlansOverBudget() {
    const auto budget = resourcePlanBudgetBytes().load(std::memory_order_relaxed);
    if (resourcePlans().heldBytes.load(std::memory_order_relaxed) < resourcePlans().trimmedTo.load(std::memory_order_relaxed) + budget / 8u) return;
    trimResourcePlans(budget);
}

std::shared_ptr<SourceEntry> getSource(const RecompileRequest& request, ShaderPreparationContext* preparation = nullptr, bool reclaim = true, const SourceHandle* preparedHandle = nullptr) {
    static PrimedSharedMutex mutex;
    // Entries whose code hashes alike share a bucket; the code comparison picks the right one.
    static std::unordered_map<std::vector<std::uint64_t>, std::vector<std::shared_ptr<SourceEntry>>, SourceKeyHash> sources;
    struct SourceKeyStorage {};
    auto& key = HostThreadLocal<std::vector<std::uint64_t>, SourceKeyStorage>();
    RecompileCacheKey::Build(request, key);
    key.push_back(HostSubgroupSize(request));
    const auto find = [&]() -> std::shared_ptr<SourceEntry> {
        const auto found = sources.find(key);
        if (found == sources.end()) return nullptr;
        for (const auto& entry : found->second) {
            if (std::equal(entry->code.begin(), entry->code.end(), request.shader.code.begin(), request.shader.code.end())) return entry;
        }
        return nullptr;
    };
    std::shared_ptr<SourceEntry> source;
    {
        std::shared_lock lock(mutex);
        source = find();
    }
    if (source == nullptr) {
        std::unique_lock lock(mutex);
        source = find();
        if (source == nullptr) {
            source = std::make_shared<SourceEntry>();
            source->code.assign(request.shader.code.begin(), request.shader.code.end());
            source->linkedCallFallbacks.assign(request.context.linkedCallFallbacks.begin(), request.context.linkedCallFallbacks.end());
            source->splitState.assign(request.context.splitState.begin(), request.context.splitState.end());
            source->liftedOffsets.assign(request.context.liftedOffsets.begin(), request.context.liftedOffsets.end());
            auto& bucket = sources[key];
            if (!bucket.empty()) {
                // A second entry under one key is a code hash collision (or the unhashed key with
                // identical code, which cannot happen); each is reported under the profile switch.
                static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
                static std::uint64_t collisions = 0;
                ++collisions;
                if (profile) ShaderRecompiler::ProfileLine("[recompile] source key collision %llu: %zu entries share a key (%zu code words)\n", static_cast<unsigned long long>(collisions), bucket.size() + 1, request.shader.code.size());
            }
            bucket.push_back(source);
            auto& plans = resourcePlans();
            std::lock_guard registry(plans.registryMutex);
            plans.sources.push_back(source);
        }
    }
    {
        std::lock_guard lock(source->mutex);
        if (source->plan == nullptr) {
            const bool hasPreparedArtifact = preparedHandle != nullptr && preparedHandle->artifact != nullptr;
            if (hasPreparedArtifact && (preparedHandle->source != source || !MatchesPreparedShader(request, *preparedHandle))) throw std::runtime_error("ShaderRecompiler: prepared artifact does not match the resource plan source");
            if (FailureMemo() && source->planFailure) std::rethrow_exception(source->planFailure);
            const bool disk = diskPlans();
            const bool reload = !source->planKey.empty();
            std::vector<std::byte> planKey;
            if (disk) {
                if (reload) planKey = source->planKey;
                else ShaderDiskCache::BuildPlanKey(request, HostSubgroupSize(request), planKey);
                const auto shaderHash = reload ? source->planShaderHash : request.shader.codeAddress;
                source->plan = ShaderDiskCache::LoadSharedPlan(planKey, shaderHash);
                if (source->plan != nullptr && reload) resourcePlans().reloads.fetch_add(1, std::memory_order_relaxed);
                if (source->plan != nullptr && !reload) {
                    source->planKey = planKey;
                    source->planShaderHash = shaderHash;
                }
            }
            if (source->plan == nullptr) {
                try {
                    ResourceProgram resource(request, preparation, reclaim);
                    source->plan = std::move(resource.plan);
                    if (!hasPreparedArtifact && std::ranges::none_of(source->variants, [&](const auto& variant) { return sameLayout(variant->layout, request.layout); })) {
                        resource.program->PackUseArena();
                        source->program = std::move(resource.program);
                    }
                } catch (...) {
                    if (FailureMemo()) source->planFailure = std::current_exception();
                    throw;
                }
                if (disk) {
                    if (!reload) {
                        source->planKey = planKey;
                        source->planShaderHash = request.shader.codeAddress;
                    }
                    ShaderDiskCache::StorePlan(std::move(planKey), source->plan);
                }
            }
            holdPlan(*source);
        }
    }
    return source;
}

std::shared_ptr<const IrResourcePlan> acquirePlan(const RecompileRequest& request, const std::shared_ptr<SourceEntry>& source, bool runtimeCapture, const SourceHandle* preparedHandle = nullptr) {
    for (;;) {
        {
            std::lock_guard lock(source->mutex);
            if (source->plan != nullptr || reloadPlan(*source)) {
                if (runtimeCapture) source->runtimeCaptured = true;
                source->planUsed = resourcePlans().clock.fetch_add(1, std::memory_order_relaxed) + 1u;
                return source->plan;
            }
        }
        if (getSource(request, nullptr, true, preparedHandle) != source) throw std::runtime_error("ShaderRecompiler: resource plan source changed while reloading");
    }
}

void releaseUndrawnPlan(const SourceHandle& handle) {
    if (handle.source == nullptr || !diskPlans()) return;
    std::shared_ptr<const IrResourcePlan> released;
    std::lock_guard lock(handle.source->mutex);
    if (!handle.source->runtimeCaptured) released = takePlan(*handle.source);
}

std::array<std::uint32_t, 3> partialThreads(const RecompileRequest& request) {
    return request.context.compute ? request.context.compute->partialThreads : std::array<std::uint32_t, 3>{};
}

std::uint64_t nextVariantId() {
    static std::atomic<std::uint64_t> variants{0};
    return variants.fetch_add(1, std::memory_order_relaxed) + 1;
}

template<typename TStep>
auto recordEmissionFailure(std::exception_ptr* emissionFailure, TStep&& step) -> decltype(step()) {
    try {
        return step();
    } catch (const std::bad_alloc&) {
        throw;
    } catch (...) {
        if (emissionFailure != nullptr) *emissionFailure = std::current_exception();
        throw;
    }
}

void prepareInterface(const RecompileRequest& request, IrProgram& program) {
    const auto inputInfo = RequestInputInfo(request);
    constexpr DeadCodeEliminator deadCodeEliminator;
    constexpr ResourceMaterializer resourceMaterializer;
    const bool nativeSampleOffsets = request.target.nonConstantImageOffsets && std::find(request.target.supportedCapabilities.begin(), request.target.supportedCapabilities.end(), spv::CapabilityImageGatherExtended) != request.target.supportedCapabilities.end();
    resourceMaterializer.ApplyStaticInterface(program, nativeSampleOffsets);
    const auto& resources = program.Resources();
    const auto dynamic = [&](std::uint32_t source) {
        return source < resources.descriptorSources.size() && resources.descriptorSources[source].tableColumn &&
            resources.descriptorSources[source].tableColumn->dynamic;
    };
    for (std::uint32_t image = 0; image < resources.info.images.size(); ++image) {
        if (dynamic(resources.info.images[image].source) && !ResourceMaterializer::BindlessImage(resources.info, resources.stage, image)) {
            throw std::runtime_error("ShaderRecompiler: a runtime image address has no supported bindless image mode");
        }
    }
    for (const auto& pair : resources.info.sampledPairs) {
        if (dynamic(resources.info.samplers.at(pair.sampler).source) && !ResourceMaterializer::BindlessImage(resources.info, resources.stage, pair.image)) {
            throw std::runtime_error("ShaderRecompiler: a runtime sampler address has no supported bindless image mode");
        }
    }

    constexpr ConstantFolder constantFolder;
    if (request.shader.stage == ShaderStage::Vertex && constantFolder.FoldVertexLaneBounds(program, HostSubgroupSize(request), request.target.spirvVersion)) {
        constantFolder.Fold(program);
    }

    deadCodeEliminator.RemoveIdentities(program);
    constexpr RedundantValueEliminator redundantValueEliminator;
    static_cast<void>(redundantValueEliminator.Eliminate(program));
    deadCodeEliminator.Eliminate(program);

    constexpr ShaderInfoCollector shaderInfoCollector;
    shaderInfoCollector.Collect(program, inputInfo);
    if (BindlessLowering(request) && ResourceMaterializer::UsesBindlessImages(program.Info(), program.Resources().stage)) {
        program.Info().usesDma = true;
        program.Info().usesFaultBuffer = true;
    }
}

bool ObservesVertexIndex(const IrProgram& program) {
    for (const auto& block : program.Blocks()) {
        for (const IrValue* value : block->Instructions()) {
            if (value->Opcode() != IrOpcode::GetBuiltin || !value->HasUses()) continue;
            const auto* kind = value->Argument(0)->Resolve();
            if (kind != nullptr && kind->HasImmediate() && kind->ImmediateU32() == static_cast<std::uint32_t>(StageInputKind::VertexIndex)) return true;
        }
    }
    return false;
}

bool incoherentReadOnlyLoads() {
    static const bool enabled = std::getenv("APS5_INCOHERENT_READ_ONLY_LOADS") != nullptr;
    return enabled;
}

CompiledVariant emitVariant(const RecompileRequest& request, IrProgram& program) {
    const bool vertexIndexObserved = ObservesVertexIndex(program);
    const auto inputInfo = RequestInputInfo(request);
    constexpr BindingAllocator bindingAllocator;
    bool registration = request.target.registrationModules && request.shader.stage == ShaderStage::Fragment;
    program.Metadata().bindingLayoutComplete = false;
    const auto stencilMode = SelectStencilExportMode(program, request.target.supportedCapabilities, inputInfo.pixel != nullptr && inputInfo.pixel->psStencilOperationValueExport, inputInfo.pixel != nullptr && inputInfo.pixel->psEarlyZ, inputInfo.pixel != nullptr && inputInfo.pixel->psOrderedPixelShader);
    const bool stencilReplay = stencilMode == StencilExportMode::Replay;
    const bool imageState = !request.graphics || !request.graphics->specializedImageSelectors;
    const bool quadPixelMask = request.shader.stage == ShaderStage::Fragment && request.context.pixel && request.context.pixel->RuntimeQuadPixelMask();
    const bool bindlessTables = BindlessLowering(request) && ResourceMaterializer::AllBindlessImageTables(program.Info(), program.Resources().stage);
    auto bindings = bindingAllocator.Allocate(program, request.layout, registration, stencilReplay, true, quadPixelMask, imageState, bindlessTables);
    const bool usesBindlessHeap = BindlessLowering(request) && ResourceMaterializer::UsesBindlessImages(program.Info(), program.Resources().stage);
    const auto fitsDescriptorLimits = [&] {
        const bool compute = program.Resources().stage == IrShaderStage::Compute;
        const auto buffers = DriverStorageBufferCount(program.Info().sharedMemoryBytes != 0u, compute && AnalyzeProgramRequirements(program).functionScratch, compute && program.Metadata().splitState, usesBindlessHeap);
        const bool meshWindow = request.target.meshWindowBuffer && program.Resources().stage == IrShaderStage::Mesh && program.Metadata().vectorWindowSize != 0u;
        return FitsDescriptorLimits(bindings.layout, *request.target.descriptorLimits, buffers + (meshWindow ? 1u : 0u), usesBindlessHeap);
    };
    const auto runtimeLayoutRefusal = [&]() -> const char* {
        const auto& limits = *request.target.descriptorLimits;
        if (!fitsDescriptorLimits()) return "the run-time layout exceeds a descriptor limit of the device";
        if (!ProvidesInactiveImages(bindings.layout, limits)) return "the run-time layout has an image heap whose inactive elements the device can fill with neither a null descriptor nor a placeholder image";
        return nullptr;
    };
    const auto specializeUnfitLayout = [&] {
        if (const char* refusal = !registration && bindings.layout.runtimeImageCount != 0u && request.target.descriptorLimits.has_value() ? runtimeLayoutRefusal() : nullptr; refusal != nullptr) {
            static std::mutex mutex;
            static std::set<std::uint64_t> logged;
            if (std::lock_guard lock(mutex); logged.insert(request.shader.codeAddress).second) std::fprintf(stderr, "[runtime-descriptor-fields] 0x%llx specializes its image and sampler heaps: %s\n", static_cast<unsigned long long>(request.shader.codeAddress), refusal);
            program.Metadata().bindingLayoutComplete = false;
            bindings = bindingAllocator.Allocate(program, request.layout, false, stencilReplay, false, quadPixelMask, imageState, bindlessTables);
        }
        if (usesBindlessHeap && request.target.descriptorLimits && !fitsDescriptorLimits()) {
            throw std::runtime_error("the bindless heap layout exceeds a descriptor limit of the device");
        }
    };
    specializeUnfitLayout();

    SpirvTargetOptions targetOptions {};
    targetOptions.vulkanVersion = request.target.vulkanVersion;
    targetOptions.spirvVersion = request.target.spirvVersion;
    targetOptions.subgroupSize = HostSubgroupSize(request) == 1u ? 1u : PixelWave32Subgroups(request) ? 32u : request.target.subgroupSize;
    targetOptions.bdaAbiVersion = request.target.bdaAbiVersion;
    targetOptions.supportedCapabilities = request.target.supportedCapabilities;
    targetOptions.supportedExtensions = request.target.supportedExtensions;
    targetOptions.nonConstantImageOffsets = request.target.nonConstantImageOffsets;
    targetOptions.texelOffsetLimits = request.target.texelOffsetLimits;
    targetOptions.shaderImageMinLod = request.target.shaderImageMinLod;
    targetOptions.narrowSubgroupClock = request.target.narrowSubgroupClock;
    targetOptions.float64DenormPreserve = request.target.float64DenormPreserve;
    targetOptions.depthRangeRemap = request.target.depthRangeRemap;
    targetOptions.registrationModules = registration;
    targetOptions.fragmentDescriptorSet = request.target.registrationModules;
    targetOptions.float16DenormPreserve = request.target.float16DenormPreserve;
    targetOptions.coupledF16F64Denorms = request.target.coupledF16F64Denorms;
    targetOptions.spannedWaves = request.target.spannedWaves;
    targetOptions.maxWorkgroupSize = request.target.maxWorkgroupSize;
    targetOptions.maxWorkgroupInvocations = request.target.maxWorkgroupInvocations;
    targetOptions.maxWorkgroupSharedMemoryBytes = request.shader.stage == ShaderStage::Mesh && request.target.mesh.has_value() ? request.target.mesh->maxSharedMemoryBytes : request.target.maxWorkgroupSharedMemoryBytes;
    targetOptions.spannedAnySubgroup = request.target.spannedAnySubgroup;
    targetOptions.windowSelects = request.target.windowSelects;
    targetOptions.splitWaveGroups = request.target.splitWaveGroups;
    targetOptions.robustBufferAccess2 = request.target.robustBufferAccess2;
    targetOptions.exactRobustLoads = request.target.exactRobustLoads;
    targetOptions.float32FlushToZero = HardwareFloat32Flush(request);
    targetOptions.float32DenormPreserve = request.target.float32DenormPreserve;
    targetOptions.fusedExactArithmetic = request.target.fusedExactArithmetic;
    targetOptions.fmaFloat16 = request.target.fmaFloat16;
    targetOptions.fmaFloat32 = request.target.fmaFloat32;
    targetOptions.largePixelFunctionLdsBuffer = request.target.largePixelFunctionLdsBuffer;
    targetOptions.pixelFunctionStorageDwords = request.target.pixelFunctionStorageDwords;
    targetOptions.meshBarycentricPixel = request.shader.stage == ShaderStage::Fragment && request.graphics && request.graphics->mesh;
    if (request.shader.stage == ShaderStage::Mesh && request.graphics) targetOptions.meshLayerLocation = request.graphics->meshLayerLocation;
    if (request.shader.stage == ShaderStage::Mesh && request.graphics && request.graphics->meshBarycentrics) {
        const auto& paired = *request.graphics->meshBarycentrics;
        const auto emulated = DescribeEmulatedInterface(paired.parameters, paired.emulation, true);
        const auto& layout = emulated.layout;
        targetOptions.meshBarycentricVertex = true;
        targetOptions.barycentricSmoothLocation = layout.smoothLocation;
        targetOptions.barycentricLinearLocation = layout.linearLocation;
        targetOptions.barycentricPositionsLocation = layout.positionsLocation;
        targetOptions.meshExportedLocations = emulated.passed;
        for (const auto& parameter : emulated.perVertex) targetOptions.meshPerVertexLocations.emplace_back(parameter.sourceLocation, parameter.location);
        if (!request.graphics->mesh || !request.target.mesh) throw std::runtime_error("barycentric emulation on the mesh path needs a mesh configuration and a device with mesh shaders");
        const auto& config = *request.graphics->mesh;
        const auto& limits = *request.target.mesh;
        if (config.provokingVertex != 0u) throw std::runtime_error("barycentric emulation on the mesh path is only measured with the first provoking vertex");
        const std::uint64_t perVertexParameters = emulated.perVertex.size();
        const std::uint64_t stagedPositions = layout.positionsLocation != BarycentricEmulationLayout::NoLocation ? 1u : 0u;
        const std::uint64_t sharedBytes = 16ull * config.maxVertices * (stagedPositions + perVertexParameters) + DeviceMemoryLdsBytes(request);
        if (sharedBytes > limits.maxSharedMemoryBytes) throw std::runtime_error("barycentric emulation on the mesh path needs " + std::to_string(sharedBytes) + " bytes of mesh shared memory for " + std::to_string(config.maxVertices) + " vertices, the device allows " + std::to_string(limits.maxSharedMemoryBytes));
        MeshOutputUse use;
        std::set<std::uint32_t> flatLocations;
        for (const auto& output : program.Info().outputs) {
            if (output.kind == StageOutputKind::Parameter && std::ranges::find(targetOptions.meshExportedLocations, output.location) != targetOptions.meshExportedLocations.end()) flatLocations.insert(output.location);
            if (output.kind == StageOutputKind::ClipDistance) use.clipDistances = std::max(use.clipDistances, output.index + 1u);
            if (output.kind == StageOutputKind::CullDistance) use.cullDistances = std::max(use.cullDistances, output.index + 1u);
            if (output.kind == StageOutputKind::Layer) use.layer = true;
        }
        use.layerLocation = request.graphics->meshLayerLocation != BarycentricEmulationLayout::NoLocation;
        flatLocations.erase(request.graphics->meshLayerLocation);
        use.flatParameters = static_cast<std::uint32_t>(flatLocations.size());
        use.perVertexParameters = static_cast<std::uint32_t>(perVertexParameters);
        use.clipVaryings = emulated.barycentrics;
        const auto budget = MeshBarycentricOutputBudget(config, limits, use);
        if (budget.components > limits.maxOutputComponents) throw std::runtime_error("barycentric emulation on the mesh path needs " + std::to_string(budget.components) + " mesh output components (" + std::to_string(budget.vertexLocations) + " per-vertex and " + std::to_string(budget.primitiveLocations) + " per-primitive locations), the device allows " + std::to_string(limits.maxOutputComponents));
        if (budget.bytes > limits.maxOutputMemoryBytes) throw std::runtime_error("barycentric emulation on the mesh path needs " + std::to_string(budget.bytes) + " bytes of mesh output memory, the device allows " + std::to_string(limits.maxOutputMemoryBytes));
    }
    if (request.shader.stage == ShaderStage::Mesh && request.graphics && !request.graphics->meshBarycentrics && request.graphics->meshLayerLocation != BarycentricEmulationLayout::NoLocation && request.graphics->mesh && request.target.mesh) {
        MeshOutputUse use;
        std::set<std::uint32_t> flatLocations;
        for (const auto& output : program.Info().outputs) {
            if (output.kind == StageOutputKind::Parameter) flatLocations.insert(output.location);
            if (output.kind == StageOutputKind::ClipDistance) use.clipDistances = std::max(use.clipDistances, output.index + 1u);
            if (output.kind == StageOutputKind::CullDistance) use.cullDistances = std::max(use.cullDistances, output.index + 1u);
            if (output.kind == StageOutputKind::Layer) use.layer = true;
            if (output.kind == StageOutputKind::PointSize) use.pointSize = true;
            if (output.kind == StageOutputKind::ViewportIndex) use.viewportIndex = true;
        }
        flatLocations.erase(request.graphics->meshLayerLocation);
        use.flatParameters = static_cast<std::uint32_t>(flatLocations.size());
        use.layerLocation = true;
        const auto& limits = *request.target.mesh;
        const auto budget = MeshBarycentricOutputBudget(*request.graphics->mesh, limits, use);
        if (budget.components > limits.maxOutputComponents) throw std::runtime_error("passing Layer to the pixel shader at a per-primitive location needs " + std::to_string(budget.components) + " mesh output components, the device allows " + std::to_string(limits.maxOutputComponents));
        if (budget.bytes > limits.maxOutputMemoryBytes) throw std::runtime_error("passing Layer to the pixel shader at a per-primitive location needs " + std::to_string(budget.bytes) + " bytes of mesh output memory, the device allows " + std::to_string(limits.maxOutputMemoryBytes));
    }
    targetOptions.waveLdsMemoryBarriers = request.target.waveLdsMemoryBarriers;
    targetOptions.deviceScopeLdsMemoryBarriers = request.target.deviceScopeLdsMemoryBarriers;
    targetOptions.ldsLockFences = request.target.ldsLockFences;
    targetOptions.laneOrderedLdsAtomics = request.target.laneOrderedLdsAtomics;
    targetOptions.deviceAtomicWorkgroupMemoryBarriers = request.target.deviceAtomicWorkgroupMemoryBarriers;
    targetOptions.coherentLoopLoadBarriers = request.target.coherentLoopLoadBarriers;
    targetOptions.meshWindowBuffer = request.target.meshWindowBuffer;
    targetOptions.float16WidenNans = request.target.float16WidenNans;
    targetOptions.float16NarrowNans = request.target.float16NarrowNans;
    targetOptions.meshInlineFunctions = request.target.meshInlineFunctions;
    targetOptions.spannedShuffleThroughMemory = request.target.spannedShuffleThroughMemory;
    targetOptions.spannedUnreachableStays = request.target.spannedUnreachableStays || request.target.spannedUnreachableVerify;
    targetOptions.spannedUnreachableVerify = request.target.spannedUnreachableVerify;
    targetOptions.bindlessImages = BindlessLowering(request);
    targetOptions.bindlessFragmentSubgroups = request.target.bindlessFragmentSubgroups;
    targetOptions.twoLaneSpanReadInline = request.target.twoLaneSpanReadInline;
    targetOptions.laneReadShuffle = request.target.laneReadShuffle;
    targetOptions.allowBdaLookupUnroll = request.target.allowBdaLookupUnroll;
    targetOptions.inlineNanRepairs = request.target.inlineNanRepairs;
    targetOptions.float16FusedFma = request.target.float16FusedFma;
    targetOptions.sharedInt64Atomics = request.target.sharedInt64Atomics;

    constexpr SpirvEmitter spirvEmitter;
    CompiledShaderArtifact result;
    result.variantId = nextVariantId();
    SpirvEmitInfo emitted;
    const auto codeAddress = static_cast<unsigned long long>(request.shader.codeAddress);
    const auto emit = [&] {
        for (;;) {
            try {
                return spirvEmitter.Emit(program, inputInfo, bindings, targetOptions, &emitted);
            } catch (const NarrowWaveExchangeUnsupported& error) {
                if (!targetOptions.narrowWaveExchange) throw;
                std::fprintf(stderr, "[wave-exchange] 0x%llx keeps ballots and lane reads in the host subgroup: %s\n", codeAddress, error.what());
                targetOptions.narrowWaveExchange = false;
            } catch (const NarrowReadFirstLaneUnsupported& error) {
                if (!targetOptions.narrowReadFirstLaneExchange) throw;
                std::fprintf(stderr, "[wave-readfirstlane] 0x%llx falls back to subgroup-local shuffle: %s\n", codeAddress, error.what());
                targetOptions.narrowReadFirstLaneExchange = false;
            } catch (const SpannedWaveUnsupported& error) {
                if (!targetOptions.spannedWaves) throw;
                std::fprintf(stderr, "[spanned-wave] 0x%llx falls back to two lanes per invocation: %s\n", codeAddress, error.what());
                targetOptions.spannedWaves = false;
            } catch (const LaneOrderedLdsAtomicsUnsupported& error) {
                if (!targetOptions.laneOrderedLdsAtomics) throw;
                std::fprintf(stderr, "[lds-lane-order] 0x%llx keeps the host's order for LDS atomic returns: %s\n", codeAddress, error.what());
                targetOptions.laneOrderedLdsAtomics = false;
            }
        }
    };
    result.spirv = emit();
    if (registration && result.spirv.size() > request.target.registrationWordLimit) {
        registration = false;
        program.Metadata().bindingLayoutComplete = false;
        bindings = bindingAllocator.Allocate(program, request.layout, false, stencilReplay, true, quadPixelMask, imageState, bindlessTables);
        specializeUnfitLayout();
        targetOptions.registrationModules = false;
        result.spirv = emit();
    }
    if (!emitted.keptPastUnreachable.empty()) std::fprintf(stderr, "[spanned-wave] 0x%llx keeps spanned waves past an OpUnreachable (APS5_SPANNED_UNREACHABLE_STAYS%s); counting it as an exit would refuse: %s\n", static_cast<unsigned long long>(request.shader.codeAddress), targetOptions.spannedUnreachableVerify ? ", verified as specialization-switch defaults" : "", emitted.keptPastUnreachable.c_str());
    result.registrationModule = registration;
    if (request.shader.stage == ShaderStage::Mesh && request.graphics) result.meshBarycentrics = request.graphics->meshBarycentrics;
    result.layerReplaySafe = LayerReplaySafe(program);
    result.stencilAttachmentExport = stencilMode == StencilExportMode::Attachment;
    result.bindlessHeap = BindlessLowering(request) && ResourceMaterializer::UsesBindlessImages(program.Info(), program.Resources().stage);
    if (result.bindlessHeap) ResourceMaterializer::RegisterBindlessInterfaces(program.Info(), program.Resources().stage);
    result.stencilReplaySafe = (request.shader.stage == ShaderStage::Vertex || stencilReplay) && StencilReplaySafe(program, stencilReplay && StencilReplayNeedsStore(program, request.target.supportedCapabilities));
    result.bdaWrites = program.Info().bdaWrites;
    if (stencilReplay) {
        result.stencilReferences = StencilReferenceValues(program, request.context.pixel.has_value() && request.context.pixel->stencilOperationValueExport ? 8u : 0u);
        result.stencilReferenceDword = bindings.layout.stencilReferenceDword;
    }

    result.bdaAbiVersion = program.Info().usesDma || program.Info().usesFaultBuffer ? request.target.bdaAbiVersion : 0u;
    result.windowLaneGuards = 0;
    for (const auto& block : program.Blocks()) result.windowLaneGuards += static_cast<std::uint32_t>(std::ranges::count_if(block->Instructions(), [](const IrValue* value) { return value->Opcode() == IrOpcode::WindowLaneGuard; }));
    result.descriptorFaults = 0;
    for (const auto& block : program.Blocks()) result.descriptorFaults += static_cast<std::uint32_t>(std::ranges::count_if(block->Instructions(), [](const IrValue* value) { return value->Opcode() == IrOpcode::DescriptorFault; }));    result.memoryOffsetDword = bindings.layout.memoryOffsetDword;
    result.shaderDataDwords = bindings.layout.ShaderDataDwords();
    result.liftedOffsetValues = program.Metadata().liftedOffsetValues;
    result.imageMetadataDword = bindings.layout.ImageMetadataDword();
    result.runtimeImageCount = bindings.layout.runtimeImageCount;
    result.hostSubgroupSize = emitted.anySubgroupSize ? 0u : HostSubgroupSize(request);
    result.fullSubgroups = emitted.fullSubgroups;
    result.windowSelects = emitted.windowSelects;
    result.groupMultiplier = emitted.groupMultiplier;
    result.functionLdsBuffer = emitted.functionLdsBuffer;
    result.meshWindowBuffer = emitted.meshWindowBuffer;
    result.dispatchThreadLimit = bindings.layout.dispatchThreadLimit;
    result.splitStateLanes = emitted.splitStateLanes;
    result.scratchPoolSlotDwords = emitted.scratchPoolSlotDwords;
    result.meshLayerLocation = emitted.meshLayerLocation;
    result.orderedAppend = emitted.orderedAppend;
    result.geometryItemDwords = program.Metadata().tessellationGeometryItemDwords;
    result.vertexOffsetSgpr = program.Info().vertexOffsetSgpr;
    result.instanceOffsetSgpr = program.Info().instanceOffsetSgpr;
    result.vertexOffsetShared = program.Info().vertexOffsetShared;
    result.instanceOffsetShared = program.Info().instanceOffsetShared;
    result.observesVertexIndex = vertexIndexObserved;
    result.vertexOffsetConflict = program.Info().vertexOffsetConflict;
    result.instanceOffsetConflict = program.Info().instanceOffsetConflict;
    for (const auto& output : program.Info().outputs) {
        if (output.kind == StageOutputKind::Parameter) result.parameterExports.push_back(output.location);
    }
    if (request.shader.stage == ShaderStage::Fragment) {
        result.fragmentParameters = DescribeFragmentParameters(program, inputInfo);
        const auto& inputs = program.Info().inputs;
        const auto reads = [&](StageInputKind kind) { return std::any_of(inputs.begin(), inputs.end(), [&](const auto& input) { return input.kind == kind; }); };
        if (program.Metadata().barycentricEmulation) result.barycentricEmulation = {true, reads(StageInputKind::BaryCoordSmooth), reads(StageInputKind::BaryCoordNoPerspective), program.Info().smoothOffsetBarycentrics};
    }
    if (request.shader.stage == ShaderStage::Vertex || request.shader.stage == ShaderStage::Local) {
        if (inputInfo.vertex == nullptr) throw std::runtime_error("vertex input metadata is missing");
        for (const auto& input : program.Info().inputs) {
            if (input.kind != StageInputKind::Parameter) continue;
            if (input.location >= static_cast<std::uint32_t>(inputInfo.vertex->resourcesNum)) throw std::runtime_error("vertex attribute location exceeds resource count");
            result.vertexInputs.push_back({input.location, input.componentCount, inputInfo.vertex->resourcesDst[input.location].fetchIndex});
            if (inputInfo.vertex->fetchEmbedded) {
                for (const auto& block : program.Blocks()) {
                    for (const auto* instruction : block->Instructions()) {
                        if (instruction->Opcode() == IrOpcode::GetAttribute && instruction->Argument(0)->Resolve()->ImmediateU32() == input.location) result.vertexInputs.back().outputMask |= 1u << instruction->Argument(1)->Resolve()->ImmediateU32();
                    }
                }
            }
        }
    }

    if (incoherentReadOnlyLoads()) result.spirv = UseIncoherentReadOnlyLoads(result.spirv.Words());
    const bool embedded = !result.vertexInputs.empty() && inputInfo.vertex != nullptr && inputInfo.vertex->fetchEmbedded;
    if (embedded) PrepareVertexInputSpecialization(result);
#if ANYPS5_ENABLE_SPIRV_TOOLS
    result.spirv = ValidateAndOptimizeSpirv(result.spirv.Words(), request.target.vulkanVersion, request.target.spirvVersion, request.target.nonConstantImageOffsets, !embedded);
    if (embedded) {
        std::array<std::uint32_t, ShaderVertexStageInfo::MaxResources> classes{};
        for (std::uint32_t kind = 1u; kind < 3u; ++kind) {
            classes.fill(kind);
            const auto specialized = SpecializeVertexInputTypes(result, classes);
            static_cast<void>(ValidateAndOptimizeSpirv(specialized.Words(), request.target.vulkanVersion, request.target.spirvVersion, request.target.nonConstantImageOffsets, false));
        }
    }
#endif

    const bool atomicLockTable = DeclaresAtomicLockTable(result.spirv.Words());
    return {request.layout, {}, std::move(static_cast<CompiledBindingLayout&>(bindings)), std::move(result), atomicLockTable};
}

struct InjectedNanFailures {
    std::atomic<std::uint32_t> remaining{0};
    std::atomic<bool> includingExact{false};
};

InjectedNanFailures& injectedNanFailures() {
    static InjectedNanFailures failures;
    return failures;
}

void throwInjectedNanFailure(const RecompileRequest& request) {
    auto& injected = injectedNanFailures();
    if (injected.remaining.load(std::memory_order_relaxed) == 0u || !NanSpeculationApplied(request.shader.codeAddress)) return;
    if (!injected.includingExact.load(std::memory_order_relaxed) && NanSpeculationSuppressed(request.shader.codeAddress)) return;
    auto left = injected.remaining.load(std::memory_order_relaxed);
    while (left != 0u && !injected.remaining.compare_exchange_weak(left, left - 1u, std::memory_order_relaxed)) {}
    if (left != 0u) throw std::runtime_error("injected NaN speculation failure");
}

CompiledVariant compileVariant(const RecompileRequest& request, IrProgram program, std::exception_ptr* emissionFailure = nullptr) {
    return recordEmissionFailure(emissionFailure, [&] {
        prepareInterface(request, program);
        auto variant = emitVariant(request, program);
        throwInjectedNanFailure(request);
        variant.info = std::move(program).TakeCompiledInfo();
        return variant;
    });
}

struct SpecializedModule {
    std::uint64_t specializationId = 0;
    std::vector<PipelineSpecializationConstant> specialization;
    std::shared_ptr<const SpecializationTrace> trace;
    std::vector<std::uint32_t> bindings;
    bool pushData = false;
    SpirvContentHash hash;
    std::size_t words = 0;
    mutable std::mutex mutex;
    mutable SharedSpirv::Weak spirv;
};

struct SpecializedSpirv {
    std::shared_ptr<const SpecializedModule> module;
    SharedSpirv spirv;
};

struct InjectedSpecializedFault {
    std::atomic<std::uint32_t> remaining{0};
};

InjectedSpecializedFault& injectedSpecializedFault() {
    static InjectedSpecializedFault fault;
    return fault;
}

[[maybe_unused]] void consumeSpecializedModuleFault(std::vector<std::uint32_t>& words) {
    auto& injected = injectedSpecializedFault();
    auto left = injected.remaining.load(std::memory_order_relaxed);
    while (left != 0u && !injected.remaining.compare_exchange_weak(left, left - 1u, std::memory_order_relaxed)) {}
    if (left == 0u) return;
    std::set<std::uint32_t> descriptorIds;
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = SpirvInstructions::InstructionWordCount(words, cursor);
        const auto op = static_cast<spv::Op>(words[cursor] & 0xffffu);
        if (op == spv::OpDecorate && count == 4u && words[cursor + 2u] == spv::DecorationBinding) descriptorIds.insert(words[cursor + 1u]);
        cursor += count;
    }
    if (descriptorIds.empty()) return;
    std::uint32_t victim = 0;
    for (std::size_t cursor = 5; cursor < words.size() && victim == 0u;) {
        const auto count = SpirvInstructions::InstructionWordCount(words, cursor);
        const auto op = static_cast<spv::Op>(words[cursor] & 0xffffu);
        if ((op == spv::OpAccessChain || op == spv::OpInBoundsAccessChain || op == spv::OpPtrAccessChain || op == spv::OpInBoundsPtrAccessChain) && count >= 4u && descriptorIds.contains(words[cursor + 3u])) victim = words[cursor + 3u];
        cursor += count;
    }
    if (victim == 0u) return;
    std::vector<std::uint32_t> compact(words.begin(), words.begin() + 5);
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = SpirvInstructions::InstructionWordCount(words, cursor);
        const auto op = static_cast<spv::Op>(words[cursor] & 0xffffu);
        if (!(op == spv::OpVariable && words[cursor + 2u] == victim)) compact.insert(compact.end(), words.begin() + cursor, words.begin() + cursor + count);
        cursor += count;
    }
    words.swap(compact);
}

std::vector<std::uint32_t> specializeWords(const CompiledShaderArtifact& artifact, std::span<const std::uint32_t> classes, std::span<const PipelineSpecializationConstant> constants, const SpirvTarget& target) {
    auto source = SpecializeVertexInputTypes(artifact, classes);
    std::map<std::uint32_t, std::uint32_t> supplied;
    for (const auto& constant : constants) {
        if (!supplied.emplace(constant.id, constant.value).second) throw std::runtime_error("duplicate prepared specialization ID");
    }
    std::map<std::uint32_t, std::uint32_t> values;
    std::set<std::uint32_t> retained;
    std::set<std::uint32_t> specializedIds;
    std::set<std::uint32_t> pushTypes;
    std::optional<std::uint32_t> replaySlotBytes;
    const auto& words = source.Words();
    if (words.size() < 5u || words[0] != spv::MagicNumber) throw std::runtime_error("invalid prepared specialization module");
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = SpirvInstructions::InstructionWordCount(words, cursor);
        const auto op = static_cast<spv::Op>(words[cursor] & 0xffffu);
        if (!artifact.stencilReferences.empty() && op == spv::OpTypePointer && count == 4u && words[cursor + 2u] == spv::StorageClassPushConstant) pushTypes.insert(words[cursor + 3u]);
        if (op == spv::OpDecorate && count == 4u && words[cursor + 2u] == spv::DecorationSpecId) {
            if (PipelineSpecialization::IsDispatchSupplied(words[cursor + 3u])) {
                if (supplied.contains(words[cursor + 3u])) throw std::runtime_error("a dispatch specialization value is supplied at dispatch, not prepared");
                if (!retained.insert(words[cursor + 1u]).second) throw std::runtime_error("duplicate dispatch specialization");
                cursor += count;
                continue;
            }
            if (PipelineSpecialization::IsPipelineAddress(words[cursor + 3u])) {
                if (supplied.contains(words[cursor + 3u])) throw std::runtime_error("the atomic lock table and the sample counter are supplied with the pipeline, not prepared");
                if (!retained.insert(words[cursor + 1u]).second) throw std::runtime_error("duplicate pipeline address specialization");
                cursor += count;
                continue;
            }
            const auto found = supplied.find(words[cursor + 3u]);
            if (found == supplied.end()) throw std::runtime_error("missing prepared specialization value");
            if (found->first == PipelineSpecialization::MeshLayerBase || found->first == PipelineSpecialization::MeshLayerCount) {
                retained.insert(words[cursor + 1u]);
                cursor += count;
                continue;
            }
            auto value = found->second;
            if (!artifact.stencilReferences.empty()) {
                if (found->first == PipelineSpecialization::StencilReferenceOffset) replaySlotBytes = value / PushData::DwordCount * NativePushSlotSize;
                if (found->first == PipelineSpecialization::StencilReferenceOffset || found->first == PipelineSpecialization::PushDataOffset) value %= PushData::DwordCount;
            }
            if (!values.emplace(words[cursor + 1u], value).second) throw std::runtime_error("duplicate prepared specialization value");
            specializedIds.insert(found->first);
        }
        cursor += count;
    }
    std::vector<std::uint32_t> materialized(words.begin(), words.begin() + 5);
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = SpirvInstructions::InstructionWordCount(words, cursor);
        const auto op = static_cast<spv::Op>(words[cursor] & 0xffffu);
        if ((op == spv::OpSpecConstant && count == 4u && retained.contains(words[cursor + 2u])) || (op == spv::OpDecorate && count == 4u && words[cursor + 2u] == spv::DecorationSpecId && retained.contains(words[cursor + 1u]))) {
            materialized.insert(materialized.end(), words.begin() + cursor, words.begin() + cursor + count);
        } else if (op == spv::OpSpecConstant) {
            const auto found = count == 4u ? values.find(words[cursor + 2u]) : values.end();
            if (found == values.end()) throw std::runtime_error("invalid prepared specialization constant");
            materialized.insert(materialized.end(), {(4u << 16u) | spv::OpConstant, words[cursor + 1u], words[cursor + 2u], found->second});
        } else if (op == spv::OpMemberDecorate && count == 5u && words[cursor + 3u] == spv::DecorationOffset && pushTypes.contains(words[cursor + 1u])) {
            if (!replaySlotBytes || words[cursor + 2u] != 0u || *replaySlotBytes >= NativePushConstantSize) throw std::runtime_error("invalid stencil replay push constant slot");
            materialized.insert(materialized.end(), words.begin() + cursor, words.begin() + cursor + count - 1u);
            materialized.push_back(*replaySlotBytes);
        } else if (!(op == spv::OpDecorate && count == 4u && words[cursor + 2u] == spv::DecorationSpecId)) {
            materialized.insert(materialized.end(), words.begin() + cursor, words.begin() + cursor + count);
        }
        cursor += count;
    }
    materialized = SpecializeFragmentOutputs(SpecializeSpirv(materialized), constants, specializedIds);
    if (incoherentReadOnlyLoads()) materialized = UseIncoherentReadOnlyLoads(materialized);
#if ANYPS5_ENABLE_SPIRV_TOOLS
    materialized = ValidateAndOptimizeSpirv(materialized, target.vulkanVersion, target.spirvVersion, target.nonConstantImageOffsets, true, retained.empty(), true);
#endif
    std::map<std::uint32_t, std::uint32_t> descriptorVariables;
    std::set<std::uint32_t> usedDescriptors;
    for (std::size_t cursor = 5; cursor < materialized.size();) {
        const auto count = SpirvInstructions::InstructionWordCount(materialized, cursor);
        const auto op = static_cast<spv::Op>(materialized[cursor] & 0xffffu);
        if (op == spv::OpDecorate && count == 4u && materialized[cursor + 2u] == spv::DecorationBinding) descriptorVariables.emplace(materialized[cursor + 1u], materialized[cursor + 3u]);
        if ((op == spv::OpAccessChain || op == spv::OpInBoundsAccessChain || op == spv::OpPtrAccessChain || op == spv::OpInBoundsPtrAccessChain || op == spv::OpLoad || op == spv::OpCopyObject || op == spv::OpArrayLength) && count >= 4u) usedDescriptors.insert(materialized[cursor + 3u]);
        cursor += count;
    }
    const auto unused = [&](std::uint32_t id) { return descriptorVariables.contains(id) && !usedDescriptors.contains(id); };
    std::vector<std::uint32_t> compact(materialized.begin(), materialized.begin() + 5);
    for (std::size_t cursor = 5; cursor < materialized.size();) {
        const auto count = SpirvInstructions::InstructionWordCount(materialized, cursor);
        const auto op = static_cast<spv::Op>(materialized[cursor] & 0xffffu);
        if (op == spv::OpEntryPoint) {
            const auto start = compact.size();
            std::size_t interfaceIndex = 3u;
            for (; interfaceIndex < count; ++interfaceIndex) {
                const auto word = materialized[cursor + interfaceIndex];
                if ((word & 0xffu) == 0u || (word & 0xff00u) == 0u || (word & 0xff0000u) == 0u || (word & 0xff000000u) == 0u) { ++interfaceIndex; break; }
            }
            compact.insert(compact.end(), materialized.begin() + cursor, materialized.begin() + cursor + interfaceIndex);
            for (auto index = interfaceIndex; index < count; ++index) if (!unused(materialized[cursor + index])) compact.push_back(materialized[cursor + index]);
            compact[start] = (static_cast<std::uint32_t>(compact.size() - start) << 16u) | spv::OpEntryPoint;
        } else if (!((op == spv::OpVariable && unused(materialized[cursor + 2u])) || ((op == spv::OpDecorate || op == spv::OpName) && unused(materialized[cursor + 1u])))) {
            compact.insert(compact.end(), materialized.begin() + cursor, materialized.begin() + cursor + count);
        }
        cursor += count;
    }
    materialized = NormalizeSpirvConstants(compact);
#if ANYPS5_ENABLE_SPIRV_TOOLS
    consumeSpecializedModuleFault(materialized);
    materialized = ValidateAndOptimizeSpirv(materialized, target.vulkanVersion, target.spirvVersion, target.nonConstantImageOffsets, false);
#endif
    return materialized;
}

std::shared_ptr<const std::vector<std::uint32_t>> artifactDeclaredSpecIds(const CompiledShaderArtifact& artifact) {
    static PrimedSharedMutex mutex;
    static std::unordered_map<std::uint64_t, std::shared_ptr<const std::vector<std::uint32_t>>> cache;
    if (artifact.variantId != 0u) {
        std::shared_lock lock(mutex);
        if (const auto found = cache.find(artifact.variantId); found != cache.end()) return found->second;
    }
    std::vector<std::uint32_t> ids;
    const auto words = artifact.spirv.Words();
    if (words.size() >= 5u && words[0] == spv::MagicNumber) {
        for (std::size_t cursor = 5; cursor < words.size();) {
            const auto count = SpirvInstructions::InstructionWordCount(words, cursor);
            const auto op = static_cast<spv::Op>(words[cursor] & 0xffffu);
            if (op == spv::OpFunction) break;
            if (op == spv::OpDecorate && count == 4u && words[cursor + 2u] == spv::DecorationSpecId) ids.push_back(words[cursor + 3u]);
            cursor += count;
        }
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    auto entry = std::make_shared<const std::vector<std::uint32_t>>(std::move(ids));
    if (artifact.variantId != 0u) {
        std::unique_lock lock(mutex);
        return cache.try_emplace(artifact.variantId, std::move(entry)).first->second;
    }
    return entry;
}

bool isRelevantSpecializationConstant(std::span<const std::uint32_t> declaredSpecIds, std::uint32_t id) {
    if (id == PipelineSpecialization::DualSourceBlend || id == PipelineSpecialization::ReversedBlend || (id >= PipelineSpecialization::ExportPackingBase && id < PipelineSpecialization::ExportPackingBase + 8u)) return true;
    return std::binary_search(declaredSpecIds.begin(), declaredSpecIds.end(), id);
}

std::vector<std::byte> specializedCacheKey(const CompiledShaderArtifact& artifact, std::span<const std::uint32_t> classes, std::span<const PipelineSpecializationConstant> constants, const SpirvTarget& target) {
    constexpr std::string_view tag = "specialized-spirv";
    std::vector<std::byte> key(tag.size());
    std::memcpy(key.data(), tag.data(), tag.size());
    const auto put = [&key](std::uint64_t value) {
        const auto offset = key.size();
        key.resize(offset + sizeof(value));
        std::memcpy(key.data() + offset, &value, sizeof(value));
    };
    const auto content = artifact.spirv.ContentHash();
    put(content.low);
    put(content.high);
    put(artifact.vertexInputPatches.size());
    for (const auto& patch : artifact.vertexInputPatches) {
        put((static_cast<std::uint64_t>(patch.location) << 32u) | patch.word);
        for (const auto value : patch.values) put(value);
    }
    put(artifact.stencilReferences.size());
    for (const auto value : artifact.stencilReferences) put(value);
    put(artifact.vertexInputs.size());
    put(artifact.hostSubgroupSize);
    put(artifact.bdaAbiVersion);
    put(artifact.runtimeAbiVersion);
    put(classes.size());
    for (const auto value : classes) put(value);
    const auto declaredSpecIds = artifactDeclaredSpecIds(artifact);
    std::vector<PipelineSpecializationConstant> relevant;
    relevant.reserve(constants.size());
    for (const auto& constant : constants) {
        if (isRelevantSpecializationConstant(*declaredSpecIds, constant.id)) relevant.push_back(constant);
    }
    put(relevant.size());
    for (const auto& constant : relevant) put((static_cast<std::uint64_t>(constant.id) << 32u) | constant.value);
    put(target.vulkanVersion);
    put(target.spirvVersion);
    put(target.subgroupSize);
    put(target.bdaAbiVersion);
    put(target.fragmentShaderBarycentricEnabled);
    for (const auto value : target.maxWorkgroupSize) put(value);
    put(target.maxWorkgroupInvocations);
    put(target.maxWorkgroupSharedMemoryBytes);
    put(target.nonConstantImageOffsets);
    if (target.texelOffsetLimits != TexelOffsetLimits{}) {
        for (const auto limit : {target.texelOffsetLimits.minSample, target.texelOffsetLimits.maxSample, target.texelOffsetLimits.minGather, target.texelOffsetLimits.maxGather}) put(static_cast<std::uint32_t>(limit));
        put(std::bit_cast<std::uint32_t>(target.texelOffsetLimits.maxLodBias));
    }
    const auto features = RecompileCacheKey::FeatureDigest(target);
    put(features[0]);
    put(features[1]);
    put(target.mesh.has_value());
    if (const auto& mesh = target.mesh) {
        for (const auto value : mesh->maxWorkgroupSize) put(value);
        for (const auto value : {mesh->maxWorkgroupInvocations, mesh->maxSharedMemoryBytes, mesh->maxOutputVertices, mesh->maxOutputPrimitives, mesh->maxOutputComponents, mesh->maxOutputMemoryBytes, mesh->outputPerVertexGranularity, mesh->outputPerPrimitiveGranularity}) put(value);
    }
    put(target.tessellation.has_value());
    if (const auto& tessellation = target.tessellation) {
        for (const auto value : {tessellation->maxPatchSize, tessellation->maxControlPerVertexInputComponents, tessellation->maxControlPerVertexOutputComponents, tessellation->maxControlPerPatchOutputComponents, tessellation->maxControlTotalOutputComponents, tessellation->maxEvaluationInputComponents, tessellation->maxEvaluationOutputComponents}) put(value);
    }
    return key;
}

bool specializedCacheEnabled() {
    static const bool enabled = std::getenv("APS5_NO_SPECIALIZED_CACHE") == nullptr && ShaderDiskCache::Enabled();
    return enabled;
}

SharedSpirv cachedSpecializeWords(const CompiledShaderArtifact& artifact, std::span<const std::uint32_t> classes, std::span<const PipelineSpecializationConstant> constants, const SpirvTarget& target) {
    if (!specializedCacheEnabled()) return specializeWords(artifact, classes, constants, target);
    auto key = specializedCacheKey(artifact, classes, constants, target);
    SharedSpirv loaded;
    if (ShaderDiskCache::LoadSpecialized(key, loaded)) return loaded;
    auto words = specializeWords(artifact, classes, constants, target);
    ShaderDiskCache::StoreSpecialized(std::move(key), words);
    return words;
}

void keepSpecializedWords(const SharedSpirv& spirv) {
    static const std::uint64_t budget = [] {
        const char* text = std::getenv("APS5_KEEP_SPECIALIZED_MIB");
        if (text == nullptr) return std::uint64_t{0};
        char* end = nullptr;
        const auto mib = std::strtoull(text, &end, 0);
        if (end == text || *end != '\0') throw std::runtime_error("ShaderRecompiler: APS5_KEEP_SPECIALIZED_MIB must be a whole number of MiB");
        return std::min<std::uint64_t>(mib, std::numeric_limits<std::uint64_t>::max() >> 20u) << 20u;
    }();
    if (budget == 0u || spirv.empty()) return;
    static std::mutex mutex;
    static std::deque<SharedSpirv> kept;
    static std::uint64_t bytes = 0;
    std::lock_guard lock(mutex);
    kept.push_back(spirv);
    bytes += spirv.size() * sizeof(std::uint32_t);
    while (bytes > budget && !kept.empty()) {
        bytes -= kept.front().size() * sizeof(std::uint32_t);
        kept.pop_front();
    }
}

bool traceSpecializationVariants() {
    static const bool trace = std::getenv("APS5_TRACE_SPECIALIZATION_VARIANTS") != nullptr;
    return trace;
}

struct ImageModeSwitches {
    std::uint32_t sites = 0;
    std::uint32_t bodies = 0;
    std::size_t words = 0;
};

std::unordered_map<std::uint32_t, ImageModeSwitches> imageModeSwitches(std::span<const std::uint32_t> words) {
    std::unordered_map<std::uint32_t, std::uint32_t> selectors;
    std::unordered_map<std::uint32_t, std::pair<std::uint32_t, std::size_t>> open;
    std::unordered_map<std::uint32_t, ImageModeSwitches> switches;
    std::uint32_t merge = 0;
    std::size_t mergeAt = 0;
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> 16u;
        if (count == 0u || count > words.size() - cursor) break;
        const auto op = static_cast<spv::Op>(words[cursor] & 0xffffu);
        if (op == spv::OpDecorate && count == 4u && words[cursor + 2u] == spv::DecorationSpecId) {
            const auto id = words[cursor + 3u];
            if (id >= PipelineSpecialization::ImageBase && id < PipelineSpecialization::VertexBase && (id - PipelineSpecialization::ImageBase) % PipelineSpecialization::ImageWords == 0u) selectors.emplace(words[cursor + 1u], (id - PipelineSpecialization::ImageBase) / PipelineSpecialization::ImageWords);
        } else if (op == spv::OpSwitch && count >= 3u) {
            if (const auto found = selectors.find(words[cursor + 1u]); found != selectors.end()) {
                auto& entry = switches[found->second];
                ++entry.sites;
                std::set<std::uint32_t> targets;
                for (std::size_t operand = cursor + 4u; operand < cursor + count; operand += 2u) targets.insert(words[operand]);
                entry.bodies += static_cast<std::uint32_t>(targets.size());
                if (merge != 0u && mergeAt + 3u == cursor) open.emplace(merge, std::pair{found->second, mergeAt});
            }
        } else if (op == spv::OpLabel && count == 2u) {
            if (const auto found = open.find(words[cursor + 1u]); found != open.end()) {
                switches[found->second.first].words += cursor - found->second.second;
                open.erase(found);
            }
        }
        if (op == spv::OpSelectionMerge && count == 3u) {
            merge = words[cursor + 1u];
            mergeAt = cursor;
        }
        cursor += count;
    }
    return switches;
}

std::shared_ptr<const SpecializationTrace> specializationTrace(const CompiledShaderArtifact& artifact, const ShaderInfo& info, std::span<const PipelineSpecializationConstant> constants) try {
    auto trace = std::make_shared<SpecializationTrace>();
    trace->constants.assign(constants.begin(), constants.end());
    trace->unfoldedWords = artifact.spirv.size();
    const auto switches = imageModeSwitches(artifact.spirv.Words());
    for (std::uint32_t image = 0; image < info.images.size() && image < info.runtimeImageModes.size(); ++image) {
        if (info.images[image].table != NoTable) continue;
        const auto& modes = info.runtimeImageModes[image];
        const auto supplied = std::ranges::find(constants, PipelineSpecialization::ImageBase + image * PipelineSpecialization::ImageWords, &PipelineSpecializationConstant::id);
        const auto mode = supplied != constants.end() ? supplied->value : 0u;
        auto& entry = trace->images.emplace_back();
        entry.image = image;
        entry.modes = static_cast<std::uint32_t>(modes.size());
        entry.modeName = mode < modes.size() ? ResourceMaterializer::RuntimeImageModeName(modes[mode]) : "past the mode list";
        if (const auto found = switches.find(image); found != switches.end()) {
            entry.sites = found->second.sites;
            entry.bodies = found->second.bodies;
            entry.switchWords = found->second.words;
        }
    }
    return trace;
} catch (const std::bad_alloc&) {
    return nullptr;
}

std::shared_ptr<const SpecializationTrace> tracedDescriptors(const SpecializationTrace& module, const ShaderInfo& info, const ResourceSnapshot& snapshot) try {
    auto trace = std::make_shared<SpecializationTrace>(module);
    trace->descriptors.clear();
    const auto keep = [&](bool image, std::uint32_t slot, bool null, const DescriptorValue& descriptor) {
        auto& entry = trace->descriptors.emplace_back();
        entry.image = image;
        entry.slot = slot;
        entry.null = null;
        entry.dwordCount = std::min<std::uint32_t>(descriptor.dwordCount, static_cast<std::uint32_t>(entry.dwords.size()));
        std::copy_n(descriptor.dwords.begin(), entry.dwordCount, entry.dwords.begin());
    };
    for (std::uint32_t buffer = 0; buffer < info.buffers.size() && buffer < snapshot.buffers.size(); ++buffer) keep(false, buffer, !BufferDescriptorPresent(snapshot.buffers[buffer]), snapshot.buffers[buffer]);
    for (std::uint32_t image = 0; image < info.images.size() && image < snapshot.images.size(); ++image) {
        if (info.images[image].table == NoTable) keep(true, image, ResourceMaterializer::NullImageDescriptor(info.images[image], snapshot.images[image]), snapshot.images[image]);
    }
    return trace;
} catch (const std::bad_alloc&) {
    return nullptr;
}

SpecializedSpirv buildSpecializedModule(const CompiledShaderArtifact& artifact, std::span<const std::uint32_t> classes, std::span<const PipelineSpecializationConstant> constants, const SpirvTarget& target, const ShaderInfo& info) {
    auto specialized = cachedSpecializeWords(artifact, classes, constants, target);
    const auto materialized = specialized.Words();
    auto module = std::make_shared<SpecializedModule>();
    std::map<std::uint32_t, std::uint32_t> supplied;
    for (const auto& constant : constants) supplied.emplace(constant.id, constant.value);
    std::map<std::uint32_t, std::uint32_t> bindingNumbers;
    std::unordered_set<std::uint32_t> ldsBuffers;
    bool compute = false;
    for (std::size_t cursor = 5; cursor < materialized.size();) {
        const auto count = SpirvInstructions::InstructionWordCount(materialized, cursor);
        const auto op = static_cast<spv::Op>(materialized[cursor] & 0xffffu);
        if (op == spv::OpEntryPoint && count >= 2u) compute = materialized[cursor + 1u] == spv::ExecutionModelGLCompute;
        if (op == spv::OpDecorate && count == 4u && materialized[cursor + 2u] == spv::DecorationBinding) bindingNumbers.emplace(materialized[cursor + 1u], materialized[cursor + 3u]);
        if (op == spv::OpDecorate && count == 4u && materialized[cursor + 2u] == spv::DecorationDescriptorSet && (materialized[cursor + 3u] == PixelFunctionLdsDescriptorSet || materialized[cursor + 3u] == MeshWindowDescriptorSet || materialized[cursor + 3u] == BindlessImageAbi::HeapDescriptorSet || (compute && materialized[cursor + 3u] == WorkgroupMemoryDescriptorSet))) ldsBuffers.insert(materialized[cursor + 1u]);
        if (op == spv::OpDecorate && count == 4u && materialized[cursor + 2u] == spv::DecorationSpecId) {
            const auto id = materialized[cursor + 3u];
            if (!PipelineSpecialization::IsDispatchSupplied(id) && !PipelineSpecialization::IsPipelineAddress(id)) module->specialization.push_back({id, supplied.at(id)});
        }
        if (op == spv::OpVariable && count >= 4u && !ldsBuffers.contains(materialized[cursor + 2u])) {
            if (const auto found = bindingNumbers.find(materialized[cursor + 2u]); found != bindingNumbers.end()) module->bindings.push_back(found->second);
            module->pushData |= materialized[cursor + 3u] == spv::StorageClassPushConstant;
        }
        cursor += count;
    }
    if (compute && traceSpecializationVariants()) module->trace = specializationTrace(artifact, info, constants);
    auto spirv = InternSpirv(std::move(specialized));
    module->hash = spirv.ContentHash();
    module->words = spirv.size();
    module->spirv = spirv.Weaken();
    module->specializationId = constants.empty() ? 0u : nextVariantId();
    ShaderDiskCache::ReleaseRead(spirv);
    ShaderDiskCache::ReleaseRead(artifact.spirv);
    keepSpecializedWords(spirv);
    return {std::move(module), std::move(spirv)};
}

struct SpecializedWordsCounts {
    std::atomic<std::uint64_t> rebuilt{0}, reloadedFile{0}, reloadedPending{0}, reloadedBytes{0}, diskMisses{0}, mismatches{0};
};

SpecializedWordsCounts& specializedWordsCounts() {
    static SpecializedWordsCounts counts;
    return counts;
}

SharedSpirv specializedWords(const SpecializedModule& module, const CompiledShaderArtifact& artifact, std::span<const std::uint32_t> classes, std::span<const PipelineSpecializationConstant> constants, const SpirvTarget& target) {
    std::lock_guard lock(module.mutex);
    if (auto spirv = module.spirv.Lock(); !spirv.empty()) return spirv;
    auto& counts = specializedWordsCounts();
    std::vector<std::byte> key;
    if (specializedCacheEnabled()) {
        SharedSpirv loaded;
        bool pending = false;
        try {
            key = specializedCacheKey(artifact, classes, constants, target);
            SharedSpirv words;
            if (ShaderDiskCache::LoadSpecialized(key, words, &pending, module.words)) loaded = InternSpirv(std::move(words));
        } catch (const std::bad_alloc&) {
            loaded = SharedSpirv{};
        }
        if (loaded.empty()) {
            counts.diskMisses.fetch_add(1, std::memory_order_relaxed);
        } else if (loaded.ContentHash() != module.hash) {
            counts.mismatches.fetch_add(1, std::memory_order_relaxed);
        } else {
            (pending ? counts.reloadedPending : counts.reloadedFile).fetch_add(1, std::memory_order_relaxed);
            counts.reloadedBytes.fetch_add(loaded.size() * sizeof(std::uint32_t), std::memory_order_relaxed);
            module.spirv = loaded.Weaken();
            ShaderDiskCache::ReleaseRead(loaded);
            ShaderDiskCache::ReleaseRead(artifact.spirv);
            keepSpecializedWords(loaded);
            return loaded;
        }
    }
    auto spirv = InternSpirv(specializeWords(artifact, classes, constants, target));
    if (spirv.ContentHash() != module.hash) throw std::runtime_error("ShaderRecompiler: a specialized module built again from its key differs from its first build");
    counts.rebuilt.fetch_add(1, std::memory_order_relaxed);
    if (!key.empty()) {
        try {
            ShaderDiskCache::StoreSpecialized(std::move(key), spirv.Copy());
        } catch (const std::bad_alloc&) {
        }
    }
    module.spirv = spirv.Weaken();
    keepSpecializedWords(spirv);
    return spirv;
}

template <typename Entry, typename Function>
void runOnce(Entry& entry, Function&& function) {
    if (entry.done.load(std::memory_order_acquire)) return;
    std::call_once(entry.ready, [&] {
        function();
        entry.done.store(true, std::memory_order_release);
    });
}

struct SpecializedModuleEntry {
    std::once_flag ready;
    std::atomic<bool> done{false};
    std::exception_ptr failure;
    std::shared_ptr<const SpecializedModule> module;
};

struct PreparedModuleEntry {
    std::once_flag ready;
    std::atomic<bool> done{false};
    std::exception_ptr failure;
    std::shared_ptr<const SpecializedModule> module;
    DescriptorBindingPlan bindings;
};

struct PreparedBindingPlan {
    std::once_flag ready;
    std::atomic<bool> done{false};
    std::exception_ptr failure;
    DescriptorBindingPlan bindings;
    PrimedSharedMutex mutex;
    std::map<std::vector<std::uint32_t>, std::shared_ptr<PreparedModuleEntry>> modules;
};

struct RegistrationModuleEntry {
    std::once_flag ready;
    std::atomic<bool> done{false};
    std::exception_ptr failure;
    std::shared_ptr<const SpecializedModule> module;
};

SharedSpirv lockedWords(const SpecializedModule& module) {
    std::lock_guard lock(module.mutex);
    return module.spirv.Lock();
}

SpecializedSpirv registrationModule(std::uint64_t variantId, std::span<const std::uint32_t> moduleKey, const std::function<SpecializedSpirv()>& specialize) {
    std::vector<std::uint64_t> key{variantId};
    key.insert(key.end(), moduleKey.begin(), moduleKey.end());
    static PrimedSharedMutex mutex;
    static std::map<std::vector<std::uint64_t>, std::shared_ptr<RegistrationModuleEntry>> modules;
    std::shared_ptr<RegistrationModuleEntry> entry;
    {
        std::shared_lock lock(mutex);
        if (const auto found = modules.find(key); found != modules.end()) entry = found->second;
    }
    if (entry == nullptr) {
        std::unique_lock lock(mutex);
        const auto found = modules.find(key);
        entry = found != modules.end() ? found->second : modules.emplace(key, std::make_shared<RegistrationModuleEntry>()).first->second;
    }
    SharedSpirv built;
    runOnce(*entry, [&] {
        try {
            auto specialized = specialize();
            entry->module = std::move(specialized.module);
            built = std::move(specialized.spirv);
        } catch (...) {
            entry->failure = std::current_exception();
        }
    });
    if (entry->failure) std::rethrow_exception(entry->failure);
    if (built.empty()) built = lockedWords(*entry->module);
    if (built.empty()) built = specialize().spirv;
    return {entry->module, std::move(built)};
}

std::shared_ptr<PreparedBindingPlan> preparedBindingPlan(const CompiledVariant& variant, const ResourceSnapshot& snapshot, std::span<const std::uint8_t> exports, std::optional<std::uint8_t> quadPixelMask, bool fragmentDescriptorSet, bool shaderImageMinLod, std::span<const std::uint64_t> storageReadFormats, bool nullDescriptor) {
    struct BindingPlanKeyStorage {};
    auto& key = HostThreadLocal<std::vector<std::uint64_t>, BindingPlanKeyStorage>();
    key.clear();
    key.push_back(variant.artifact.variantId);
    for (std::size_t index = 0; index < variant.info.info.buffers.size(); ++index) {
        const auto& descriptor = snapshot.buffers.at(index);
        key.push_back(descriptor.dwordCount);
        const auto fields = BufferSpecializationFields(descriptor);
        key.push_back(fields.word1);
        key.push_back(fields.word3);
        key.push_back((fields.present ? 4u : 0u) | fields.misalignment | fields.tail << 3u);
        key.push_back(BaseFormattedReadExtent(variant.info.info.buffers[index], fields.word3, snapshot));
    }
    for (std::size_t index = 0; index < variant.info.info.images.size(); ++index) {
        const auto& descriptor = snapshot.images.at(index);
        key.push_back(descriptor.dwordCount);
        key.push_back(descriptor.dwords[0] != 0u || (descriptor.dwords[1] & 0xffu) != 0u);
        key.push_back(descriptor.dwords[1] & ~0xffu);
        for (std::size_t word = 2; word < 8; ++word) key.push_back(BindlessImageAbi::MaskedDescriptorWord(static_cast<std::uint32_t>(word), descriptor.dwords[word]));
    }
    for (std::uint32_t index = 0; index < variant.info.info.images.size(); ++index) {
        const auto storage = ResourceMaterializer::StorageReadImage(variant.info.info, index);
        if (storage != NoTable) key.push_back(snapshot.images.at(index) == snapshot.images.at(storage));
    }
    for (std::size_t index = 0; index < variant.info.info.samplers.size(); ++index) {
        const auto& descriptor = snapshot.samplers.at(index);
        key.push_back(descriptor.dwordCount);
        for (std::size_t word = 0; word < 4; ++word) key.push_back(descriptor.dwords[word]);
    }
    key.push_back(exports.size());
    for (const auto mapping : exports) key.push_back(mapping);
    key.push_back(quadPixelMask.value_or(0xffu));
    static PrimedSharedMutex mutex;
    static std::map<std::vector<std::uint64_t>, std::shared_ptr<PreparedBindingPlan>> plans;
    std::shared_ptr<PreparedBindingPlan> plan;
    {
        std::shared_lock lock(mutex);
        if (const auto found = plans.find(key); found != plans.end()) plan = found->second;
    }
    if (plan == nullptr) {
        std::unique_lock lock(mutex);
        const auto found = plans.find(key);
        plan = found != plans.end() ? found->second : plans.emplace(key, std::make_shared<PreparedBindingPlan>()).first->second;
    }
    runOnce(*plan, [&] {
        try {
            plan->bindings = DescriptorBindingBuilder{}.Prepare(variant.bindings.layout, variant.info.info, variant.info.stage, snapshot, exports, variant.artifact.registrationModule, fragmentDescriptorSet, shaderImageMinLod, storageReadFormats, nullDescriptor, quadPixelMask);
        } catch (...) {
            plan->failure = std::current_exception();
        }
    });
    if (plan->failure) std::rethrow_exception(plan->failure);
    return plan;
}

}

std::string SpecializationConstantName(std::uint32_t id) {
    using namespace PipelineSpecialization;
    struct Range {
        std::uint32_t first;
        const char* name;
        bool single;
    };
    static constexpr Range ranges[] = {
        {BufferBase, "buffer", false}, {ImageBase, "image", false}, {VertexBase, "vertex", false}, {PushDataOffset, "push-data-offset", true}, {ExportBase, "export", false},
        {ExportPackingBase, "export-packing", false}, {DualSourceBlend, "dual-source-blend", true}, {PipelineSpecialization::RasterPrimitive, "raster-primitive", true}, {LayerExported, "layer-exported", true},
        {StencilReferenceOffset, "stencil-reference-offset", true}, {ReversedBlend, "reversed-blend", true}, {MeshLayerBase, "mesh-layer-base", true}, {MeshLayerCount, "mesh-layer-count", true},
        {StorePages, "store-pages", true}, {DepthRemapBase, "depth-remap", false}, {WorkgroupOffsetBase, "workgroup-offset", false}, {AtomicLockTableBase, "atomic-lock-table", false}, {SampleCounterBase, "sample-counter", false}, {HeapCountBase, "heap-count", false},
        {MipCountBase, "mip-count", false}, {CubeFaceLimitBase, "cube-face-limit", false}, {DescriptorQueryBase, "descriptor-query", false}, {StoreQuantizeBase, "store-quantize", false}, {StoreChannelsBase, "store-channels", false}, {DescriptorIndexBase, "descriptor-index", false}, {CompareBase, "compare", false},
        {UnnormalizedBaseLevelBase, "unnormalized-base-level", false}, {MinLodBase, "min-lod", false}, {GatherLodBase, "gather-lod", false}, {GatherImageMinLodBase, "gather-image-min-lod", false},
        {FmaskFormatBase, "fmask-format", false}, {VolumeGatherBase, "volume-gather", false}, {GatherImageShapeBase, "gather-image-shape", false}, {StorageReadBase, "storage-read", false},
        {PointRoundCoordBase, "point-round-coord", false}, {ScaleUnnormalizedBase, "scale-unnormalized", false}, {VolumeFilterBase, "volume-filter", false}, {GatherBorderBase, "gather-border", false},
        {FoldOffsetBase, "fold-offset", false}, {MirrorUnnormalizedBase, "mirror-unnormalized", false}, {SamplerLodBiasBase, "sampler-lod-bias", false}, {GatherLodBiasBase, "gather-lod-bias", false},
        {HalfBorderUnnormalizedBase, "half-border-unnormalized", false}, {UnnormalizedScaledBase, "unnormalized-scaled", false}, {PackedGatherClampBase, "packed-gather-clamp", false}, {PipelineSpecialization::RectListCullNan, "rect-list-cull-nan", true}, {PackedStoreSwizzleModeBase, "packed-store-swizzle-mode", false}, {ImageComponentBase, "image-component", false}, {NormalizedImageBase, "normalized-image", false}, {D16TowardZeroBase, "d16-toward-zero", false},
        {CompareReferenceFormatBase, "compare-reference-format", false}};
    static_assert(std::ranges::is_sorted(ranges, {}, &Range::first), "SpecializationConstantName's ranges must stay in numeric order");
    static constexpr const char* bufferWords[] = {"word1", "word3", "tail", "misalignment"};
    static constexpr const char* imageWords[] = {"mode", "x", "y", "z", "w"};
    auto range = std::ranges::begin(ranges);
    for (auto next = range; next != std::ranges::end(ranges) && next->first <= id; ++next) range = next;
    const auto offset = id - range->first;
    if (range->first == BufferBase) return std::string(range->name) + "[" + std::to_string(offset / BufferWords) + "]." + bufferWords[offset % BufferWords];
    if (range->first == ImageBase) return std::string(range->name) + "[" + std::to_string(offset / ImageWords) + "]." + imageWords[offset % ImageWords];
    if (range->single && offset == 0u) return range->name;
    return std::string(range->name) + "[" + std::to_string(offset) + "]";
}

std::uint64_t NextVariantId() {
    return nextVariantId();
}

namespace {

std::map<std::uint32_t, std::pair<std::optional<std::uint32_t>, std::optional<std::uint32_t>>> specializationValues(std::span<const std::uint64_t> key, std::span<const std::uint64_t> neighbourKey) {
    std::map<std::uint32_t, std::pair<std::optional<std::uint32_t>, std::optional<std::uint32_t>>> values;
    for (const auto word : neighbourKey.subspan(1)) values[static_cast<std::uint32_t>(word >> 32u)].first = static_cast<std::uint32_t>(word);
    for (const auto word : key.subspan(1)) values[static_cast<std::uint32_t>(word >> 32u)].second = static_cast<std::uint32_t>(word);
    return values;
}

std::size_t specializationDifferences(std::span<const std::uint64_t> key, std::span<const std::uint64_t> neighbourKey) {
    return static_cast<std::size_t>(std::ranges::count_if(specializationValues(key, neighbourKey), [](const auto& value) { return value.second.first != value.second.second; }));
}

void traceSpecializationVariant(std::span<const std::uint64_t> key, std::span<const std::uint64_t> neighbourKey, const SpecializedModule* module, const SpecializedModule* neighbour) {
    const auto values = specializationValues(key, neighbourKey);
    std::string changes;
    std::size_t count = 0;
    const auto text = [](const std::optional<std::uint32_t>& value) {
        char hex[16];
        std::snprintf(hex, sizeof(hex), "%#x", value.value_or(0u));
        return value ? std::string(hex) : std::string("absent");
    };
    for (const auto& [id, pair] : values) {
        if (pair.first == pair.second) continue;
        if (++count <= 48u) changes += " " + SpecializationConstantName(id) + " " + text(pair.first) + "->" + text(pair.second);
    }
    if (count > 48u) changes += " ...";
    const auto sameSpirv = module == nullptr || neighbour == nullptr ? "unknown" : module->hash == neighbour->hash ? "same" : "different";
    std::fprintf(stderr, "[specialization-variant] compiled variant %016llx: a new specialization differs from the nearest one in %zu of %zu values (%s SPIR-V):%s\n", static_cast<unsigned long long>(key[0]), count, values.size(), sameSpirv, changes.c_str());
}

void fillSpecializedModuleKey(std::vector<std::uint64_t>& key, const CompiledShaderArtifact& artifact, std::span<const std::uint32_t> classes, std::span<const PipelineSpecializationConstant> constants) {
    const auto declaredSpecIds = artifactDeclaredSpecIds(artifact);
    key.clear();
    key.push_back(artifact.variantId);
    for (const auto& constant : constants) {
        if (isRelevantSpecializationConstant(*declaredSpecIds, constant.id)) key.push_back((static_cast<std::uint64_t>(constant.id) << 32u) | constant.value);
    }
    for (std::size_t location = 0; location < classes.size(); ++location) {
        if (classes[location] == 0u) continue;
        const auto id = PipelineSpecialization::VertexBase + static_cast<std::uint32_t>(location) * PipelineSpecialization::VertexWords + 5u;
        key.push_back((static_cast<std::uint64_t>(id) << 32u) | classes[location]);
    }
}

SpecializedSpirv specializeModule(const CompiledShaderArtifact& artifact, std::span<const std::uint32_t> classes, std::span<const PipelineSpecializationConstant> constants, const SpirvTarget& target, const ShaderInfo& info) {
    const bool trace = traceSpecializationVariants();
    struct ModuleKeyStorage {};
    auto& key = HostThreadLocal<std::vector<std::uint64_t>, ModuleKeyStorage>();
    fillSpecializedModuleKey(key, artifact, classes, constants);
    static PrimedSharedMutex mutex;
    static std::map<std::vector<std::uint64_t>, std::shared_ptr<SpecializedModuleEntry>> modules;
    std::shared_ptr<SpecializedModuleEntry> entry;
    std::vector<std::uint64_t> neighbourKey;
    std::shared_ptr<SpecializedModuleEntry> neighbour;
    {
        std::shared_lock lock(mutex);
        if (const auto found = modules.find(key); found != modules.end()) entry = found->second;
    }
    if (entry == nullptr) {
        auto fresh = std::make_shared<SpecializedModuleEntry>();
        std::unique_lock lock(mutex);
        const auto [found, created] = modules.try_emplace(key, std::move(fresh));
        if (created && trace) {
            auto fewest = std::numeric_limits<std::size_t>::max();
            for (auto other = modules.lower_bound(std::vector<std::uint64_t>{key.front()}); other != modules.end() && other->first.front() == key.front(); ++other) {
                if (other == found) continue;
                if (const auto differences = specializationDifferences(key, other->first); differences < fewest) {
                    fewest = differences;
                    neighbourKey = other->first;
                    neighbour = other->second;
                }
            }
        }
        entry = found->second;
    }
    SharedSpirv built;
    runOnce(*entry, [&] {
        try {
            auto specialized = buildSpecializedModule(artifact, classes, constants, target, info);
            entry->module = std::move(specialized.module);
            built = std::move(specialized.spirv);
        } catch (...) {
            entry->failure = std::current_exception();
        }
    });
    if (neighbour != nullptr) traceSpecializationVariant(key, neighbourKey, entry->module.get(), neighbour->done.load(std::memory_order_acquire) ? neighbour->module.get() : nullptr);
    if (entry->failure) std::rethrow_exception(entry->failure);
    if (built.empty()) built = specializedWords(*entry->module, artifact, classes, constants, target);
    return {entry->module, std::move(built)};
}

const ResourceSnapshot& mergeTargetImage(const CompiledVariant& variant, const RecompileRequest& request, const ResourceSnapshot& snapshot, bool registrationDefaults, ResourceSnapshot& merged) {
    const auto& images = variant.info.info.images;
    const auto mergeImage = [](const ImageResource& candidate) { return candidate.targetMerge; };
    const auto image = std::ranges::find_if(images, mergeImage);
    if (image == images.end() || registrationDefaults) return snapshot;
    if (!request.context.pixel || request.context.pixel->targetMerges.empty()) throw std::runtime_error("ShaderRecompiler: a color target merge variant was materialized without the merged target");
    const auto& merges = request.context.pixel->targetMerges;
    if (static_cast<std::size_t>(image - images.begin()) != snapshot.images.size() || snapshot.images.size() + merges.size() != images.size() || !std::all_of(image, images.end(), mergeImage)) throw std::runtime_error("ShaderRecompiler: the captured images do not precede the color target merge images");
    merged = snapshot;
    for (const auto& merge : merges) {
        DescriptorValue descriptor;
        std::ranges::copy(merge.descriptor, descriptor.dwords.begin());
        descriptor.dwordCount = 8u;
        descriptor.availableDwordMask = 0xffu;
        merged.images.push_back(descriptor);
    }
    return merged;
}

void recordMemoPatch(MemoPatch& patch, const DescriptorBindingPlan& plan, const CompiledVariant& variant) {
    const auto& layout = variant.bindings.layout;
    patch = {};
    for (std::size_t index = 0; index < plan.bindings.size(); ++index) {
        const auto& binding = plan.bindings[index];
        const auto position = static_cast<std::uint32_t>(index);
        if (binding.descriptor.role == DescriptorRole::GuestBuffers) {
            patch.buffers.push_back({position, binding.resources});
        } else if (binding.descriptor.role == DescriptorRole::GuestImages) {
            auto resources = binding.resources;
            for (std::size_t element = 0; element < resources.size(); ++element) {
                if (!binding.inactive.empty() && binding.inactive[element]) resources[element] = MemoPatch::NoBinding;
            }
            patch.images.push_back({position, std::move(resources)});
        } else if (binding.descriptor.role == DescriptorRole::FlattenedSrt) {
            patch.flattenedSrt = position;
        } else if (binding.descriptor.role == DescriptorRole::ShaderData) {
            patch.shaderData = position;
        }
    }
    patch.pushData = layout.UsesPushData();
    if (patch.pushData || plan.storageData) {
        for (const auto reg : layout.userDataRegisters) patch.userWords.push_back(reg - variant.info.userDataBase);
        constexpr auto descriptorDword = static_cast<std::uint32_t>(offsetof(RuntimeAbi::ResourceMetadata, descriptor) / sizeof(std::uint32_t));
        for (const auto& entry : plan.imageMetadata) patch.imageMetadata.push_back({entry.resource, entry.offset + descriptorDword});
    }
    patch.valid = layout.userDataRegisters.size() <= layout.DispatchThreadLimitDword() && ((patch.userWords.empty() && patch.imageMetadata.empty()) || patch.pushData || patch.shaderData != MemoPatch::NoBinding);
}

void dumpFinalSpirv(const RecompileRequest& request, const RecompileResult& result) {
    static const std::string list = [] { const char* text = std::getenv("APS5_DUMP_SPIRV"); return text ? std::string(text) : std::string(); }();
    if (list.empty() || result.spirv.empty()) return;
    char address[32];
    std::snprintf(address, sizeof(address), "%llx", static_cast<unsigned long long>(request.shader.codeAddress));
    if (list != "all" && list.find(address) == std::string::npos) return;
    const auto words = result.spirv.Words();
    if (words.empty()) return;
    char path[128];
    std::snprintf(path, sizeof(path), "spirv-%d-%s.spv", static_cast<int>(request.shader.stage), address);
    static std::mutex mutex;
    std::lock_guard lock(mutex);
    auto* file = std::fopen(path, "wb");
    if (file == nullptr) throw std::runtime_error("cannot open SPIR-V dump " + std::string(path));
    const auto written = std::fwrite(words.data(), sizeof(std::uint32_t), words.size(), file);
    const auto closed = std::fclose(file);
    if (written != words.size() || closed != 0) throw std::runtime_error("cannot write SPIR-V dump " + std::string(path));
    std::fprintf(stderr, "==== SPIR-V 0x%s written to %s\n", address, path);
}

RecompileResult materializeResult(const CompiledVariant& variant, const RecompileRequest& request, const ResourceSnapshot& captured, bool registrationDefaults = false, MemoPatch* patch = nullptr) {
    ResourceSnapshot merged;
    const auto& snapshot = mergeTargetImage(variant, request, captured, registrationDefaults, merged);
    RecompileResult result;
    const auto& artifact = variant.artifact;
    static_cast<CompiledShaderArtifact&>(result) = {
        .memoryOffsetDword = artifact.memoryOffsetDword,
        .shaderDataDwords = artifact.shaderDataDwords,
        .imageMetadataDword = artifact.imageMetadataDword,
        .runtimeImageCount = artifact.runtimeImageCount,
        .runtimeImageResources = artifact.runtimeImageResources,
        .registrationModule = artifact.registrationModule,
        .observesVertexIndex = artifact.observesVertexIndex,
        .bdaAbiVersion = artifact.bdaAbiVersion,
        .windowLaneGuards = artifact.windowLaneGuards,
        .descriptorFaults = artifact.descriptorFaults,
        .runtimeAbiVersion = artifact.runtimeAbiVersion,
        .vertexInputs = artifact.vertexInputs,
        .vertexOffsetSgpr = artifact.vertexOffsetSgpr,
        .instanceOffsetSgpr = artifact.instanceOffsetSgpr,
        .vertexOffsetShared = artifact.vertexOffsetShared,
        .instanceOffsetShared = artifact.instanceOffsetShared,
        .vertexOffsetConflict = artifact.vertexOffsetConflict,
        .instanceOffsetConflict = artifact.instanceOffsetConflict,
        .hostSubgroupSize = artifact.hostSubgroupSize,
        .fullSubgroups = artifact.fullSubgroups,
        .windowSelects = artifact.windowSelects,
        .groupMultiplier = artifact.groupMultiplier,
        .functionLdsBuffer = artifact.functionLdsBuffer,
        .meshWindowBuffer = artifact.meshWindowBuffer,
        .orderedAppend = artifact.orderedAppend,
        .dispatchThreadLimit = artifact.dispatchThreadLimit,
        .splitStateLanes = artifact.splitStateLanes,
        .scratchPoolSlotDwords = artifact.scratchPoolSlotDwords,
        .geometryItemDwords = artifact.geometryItemDwords,
        .parameterExports = artifact.parameterExports,
        .fragmentParameters = artifact.fragmentParameters,
        .barycentricEmulation = artifact.barycentricEmulation,
        .meshBarycentrics = artifact.meshBarycentrics,
        .meshLayerLocation = artifact.meshLayerLocation,
        .stencilReferences = artifact.stencilReferences,
        .stencilReplaySafe = artifact.stencilReplaySafe,
        .stencilAttachmentExport = artifact.stencilAttachmentExport,
        .bdaWrites = artifact.bdaWrites,
        .layerReplaySafe = artifact.layerReplaySafe,
        .stencilReferenceDword = artifact.stencilReferenceDword,
        .bindlessHeap = artifact.bindlessHeap,
        .variantId = artifact.variantId,
        .liftedOffsetValues = artifact.liftedOffsetValues
    };
    for (const auto reg : variant.bindings.layout.userDataRegisters) {
        const auto index = reg - request.context.userDataBaseRegister;
        result.userDataRegisterReads |= reg >= request.context.userDataBaseRegister && index < 64u ? std::uint64_t{1} << index : ~std::uint64_t{0};
    }
    const auto plan = preparedBindingPlan(variant, snapshot, request.context.pixel ? std::span<const std::uint8_t>(request.context.pixel->targetExportMapping) : std::span<const std::uint8_t>{}, request.context.pixel ? request.context.pixel->RuntimeQuadPixelMask() : std::nullopt, request.target.registrationModules, request.target.shaderImageMinLod, request.target.storageReadFormats, request.target.nullDescriptor);
    const DescriptorBindingPlan* bindingPlan = &plan->bindings;
    std::shared_ptr<PreparedModuleEntry> entry;
    struct LocalModuleKeyStorage {};
    auto& moduleKey = HostThreadLocal<std::vector<std::uint32_t>, LocalModuleKeyStorage>();
    moduleKey.clear();
    if (variant.bindings.layout.UsesPushData()) moduleKey.push_back(request.layout.pushConstantOffsetBytes / 4u);
    if (!artifact.stencilReferences.empty()) moduleKey.push_back(request.layout.pushConstantOffsetBytes / 4u + artifact.stencilReferenceDword);
    if (request.context.pixel) {
        for (const auto packing : request.context.pixel->targetExportPacking) moduleKey.push_back(static_cast<std::uint32_t>(packing));
        moduleKey.push_back(request.context.pixel->dualSourceBlend ? 1u : 0u);
        moduleKey.push_back(request.context.pixel->reversedBlend);
        if (variant.info.info.rasterPrimitive) moduleKey.push_back(static_cast<std::uint32_t>(request.context.pixel->rasterPrimitive));
        if (variant.info.info.layerExported) moduleKey.push_back(request.context.pixel->layerExported ? 1u : 0u);
    }
    const bool depthRemap = request.target.depthRangeRemap && (request.shader.stage == ShaderStage::Vertex || request.shader.stage == ShaderStage::TessellationEvaluation) && request.context.vertex.has_value();
    if (depthRemap) {
        if (request.context.vertex->depthRemapMode != 0u && request.layout.pushConstantOffsetBytes % (RuntimeAbi::PushConstantDwords * 4u) + request.layout.pushConstantSizeBytes > DepthRemapPushOffsetBytes) {
            throw std::runtime_error("a remapped raster shader's push data must end before the depth remap words");
        }
        moduleKey.push_back(request.context.vertex->depthRemapMode);
    }
    result.vertexAttributes.reserve(result.vertexInputs.size());
    std::array<std::uint32_t, ShaderVertexStageInfo::MaxResources> vertexClasses{};
    std::array<std::uint32_t, ShaderVertexStageInfo::MaxResources / RuntimeAbi::VertexSelectorsPerDword> runtimeSelectors{};
    for (const auto& input : result.vertexInputs) {
        if (!request.context.vertex || input.location >= request.context.vertex->resourcesNum || input.location >= request.context.vertex->resources.size()) throw std::runtime_error("Shader cache: invalid vertex attribute metadata");
        const auto& vertex = *request.context.vertex;
        const auto& resource = vertex.resources[input.location];
        const auto fetchIndex = vertex.fetchEmbedded ? vertex.resourcesDst[input.location].fetchIndex : input.fetchIndex;
        result.vertexAttributes.push_back({input.location, input.components, resource, fetchIndex});
        if (!artifact.vertexInputPatches.empty()) {
            const auto format = static_cast<IrBufferFormat>((resource.fields[3] >> 12u) & 0x7fu);
            const auto numeric = registrationDefaults && format == IrBufferFormat::Invalid ? IrTextureNumericClass::Float : VertexInputNumericClass(format);
            if (numeric == IrTextureNumericClass::Unsupported) throw std::runtime_error("unsupported prepared vertex format");
            const auto kind = numeric == IrTextureNumericClass::Float ? 0u : numeric == IrTextureNumericClass::Sint ? 1u : 2u;
            vertexClasses.at(input.location) = kind;
            std::uint32_t selectors = kind << 12u;
            auto& formatComponents = result.vertexAttributes.back().formatComponents;
            formatComponents = 1u;
            for (std::uint32_t component = 0; component < 4u; ++component) {
                const auto selector = (input.outputMask & (1u << component)) != 0u ? FormattedSelector(format, component, (resource.fields[3] >> (component * 3u)) & 7u) : 0u;
                if (selector == 2u || selector == 3u) {
                    const auto& fields = resource.fields;
                    char message[192];
                    std::snprintf(message, sizeof(message), "reserved prepared vertex component selector %u at location %u component %u (V#=[%08x %08x %08x %08x])",
                        selector, input.location, component, fields[0], fields[1], fields[2], fields[3]);
                    throw std::runtime_error(message);
                }
                if (selector >= 4u) formatComponents = std::max(formatComponents, selector - 3u);
                selectors |= selector << (component * 3u);
            }
            moduleKey.push_back(artifact.registrationModule ? selectors & ~0xfffu : selectors);
            if (artifact.registrationModule) runtimeSelectors.at(input.location / RuntimeAbi::VertexSelectorsPerDword) |= (selectors & 0xfffu) << (input.location % RuntimeAbi::VertexSelectorsPerDword * 16u);
        }
    }
    if (!plan->bindings.specialization.empty() || variant.bindings.layout.UsesPushData() || !artifact.vertexInputPatches.empty() || request.context.pixel || depthRemap || request.shader.stage == ShaderStage::Mesh || artifact.bindlessHeap) {
        {
            std::shared_lock lock(plan->mutex);
            if (const auto found = plan->modules.find(moduleKey); found != plan->modules.end()) entry = found->second;
        }
        if (entry == nullptr) {
            std::unique_lock lock(plan->mutex);
            const auto found = plan->modules.find(moduleKey);
            entry = found != plan->modules.end() ? found->second : plan->modules.emplace(moduleKey, std::make_shared<PreparedModuleEntry>()).first->second;
        }
        const auto specialize = [&] {
            auto constants = plan->bindings.specialization;
            constants.push_back({PipelineSpecialization::MeshLayerBase, 0u});
            constants.push_back({PipelineSpecialization::MeshLayerCount, 0xffffffffu});
            std::size_t index = 0;
            if (variant.bindings.layout.UsesPushData()) constants.push_back({PipelineSpecialization::PushDataOffset, moduleKey[index++]});
            if (!artifact.stencilReferences.empty()) constants.push_back({PipelineSpecialization::StencilReferenceOffset, moduleKey[index++]});
            if (request.context.pixel) {
                for (std::uint32_t target = 0; target < request.context.pixel->targetExportPacking.size(); ++target) constants.push_back({PipelineSpecialization::ExportPackingBase + target, moduleKey[index++]});
                constants.push_back({PipelineSpecialization::DualSourceBlend, moduleKey[index++]});
                constants.push_back({PipelineSpecialization::ReversedBlend, moduleKey[index++]});
                if (variant.info.info.rasterPrimitive) constants.push_back({PipelineSpecialization::RasterPrimitive, moduleKey[index++]});
                if (variant.info.info.layerExported) constants.push_back({PipelineSpecialization::LayerExported, moduleKey[index++]});
            }
            if (depthRemap) {
                for (std::uint32_t word = 0; word < PipelineSpecialization::DepthRemapWords; ++word) constants.push_back({PipelineSpecialization::DepthRemapBase + word, moduleKey[index++]});
            }
            if (!artifact.vertexInputPatches.empty()) {
                for (const auto& input : result.vertexInputs) {
                    const auto selectors = moduleKey[index++];
                    const auto first = PipelineSpecialization::VertexBase + input.location * PipelineSpecialization::VertexWords;
                    for (std::uint32_t component = 0; component < 4u; ++component) constants.push_back({first + component, (selectors >> (component * 3u)) & 7u});
                    const auto kind = selectors >> 12u;
                    constants.push_back({first + 4u, kind == 0u ? 0x3f800000u : 1u});
                    constants.push_back({first + 5u, kind});
                }
            }
            return artifact.registrationModule && plan->bindings.specialization.empty() ? registrationModule(artifact.variantId, moduleKey, [&] { return specializeModule(variant.artifact, vertexClasses, constants, request.target, variant.info.info); }) : specializeModule(variant.artifact, vertexClasses, constants, request.target, variant.info.info);
        };
        SharedSpirv built;
        const auto prepare = [&] {
            auto specialized = specialize();
            const auto& module = specialized.module;
            if (variant.bindings.layout.UsesPushData() && !module->pushData) throw std::runtime_error("specialization removed the prepared push constant interface");
            auto selected = DescriptorBindingBuilder{}.Select(plan->bindings, module->bindings);
            entry->bindings = std::move(selected);
            entry->module = module;
            built = std::move(specialized.spirv);
        };
        runOnce(*entry, [&] {
            try {
                prepare();
            } catch (...) {
                entry->failure = std::current_exception();
            }
        });
        if (entry->failure) std::rethrow_exception(entry->failure);
        const auto& module = entry->module;
        if (built.empty()) built = lockedWords(*module);
        if (built.empty()) built = specialize().spirv;
        result.specializationId = module->specializationId;
        result.spirv = std::move(built);
        result.specialization = module->specialization;
        result.specializationTrace = module->trace != nullptr ? tracedDescriptors(*module->trace, variant.info.info, snapshot) : nullptr;
        bindingPlan = &entry->bindings;
    } else {
        result.spirv = artifact.spirv;
    }
    static const bool resolvesUnbound = std::getenv("APS5_RESOLVE_UNBOUND_IMAGE_TABLES") != nullptr;
    const bool bindsTables = resolvesUnbound || std::ranges::any_of(bindingPlan->bindings, [](const auto& binding) {
        const auto role = binding.descriptor.role;
        return role == DescriptorRole::ImageTable || role == DescriptorRole::ImageStorageTable || role == DescriptorRole::SamplerTable || role == DescriptorRole::ImageTableMap;
    });
    const auto resolved = bindsTables ? ResourceMaterializer::ResolveImageTablesShared(variant.info.info, snapshot, artifact.variantId) : ResourceMaterializer::UnboundImageTables(variant.info.info, snapshot);
    const auto& tables = *resolved;
    BindingAllocationResult bindings;
    DescriptorBindingBuilder{}.Populate(bindings, variant.bindings, *bindingPlan, variant.info.userDataBase, snapshot, partialThreads(request), &tables);
    if (patch != nullptr) recordMemoPatch(*patch, *bindingPlan, variant);
    result.workgroupMemoryDwords = WorkgroupMemoryStrideDwords(variant.info.info);
    result.bindings = std::move(bindings.bindings);
    static const bool reporting = [] {
        const auto* sink = Diagnostics();
        return sink != nullptr && sink->descriptor != nullptr && (sink->enabled == nullptr || sink->enabled());
    }();
    if (const auto* sink = Diagnostics(); reporting && sink != nullptr) {
        for (const auto& binding : result.bindings) {
            if (binding.role != DescriptorRole::GuestBuffers && binding.role != DescriptorRole::GuestImages && binding.role != DescriptorRole::GuestSamplers) continue;
            const bool atomic = std::ranges::any_of(binding.bufferAtomic, [](bool value) { return value; }) || std::ranges::any_of(binding.imageAtomic, [](bool value) { return value; });
            const bool written = std::ranges::any_of(binding.imageWritten, [](bool value) { return value; }) || std::ranges::any_of(binding.bufferWritten, [](bool value) { return value; });
            sink->descriptor(static_cast<int>(binding.kind), 0, atomic ? 2 : written ? 1 : binding.readOnly ? 0 : 3);
        }
    }
    if (std::ranges::none_of(result.bindings, [](const DescriptorBinding& binding) { return binding.role == DescriptorRole::BdaPagetable || binding.role == DescriptorRole::FaultBuffer; })) result.bdaAbiVersion = 0u;
    result.pushConstants = std::move(bindings.pushConstants);
    result.readsDepthRemapPush = depthRemap;
    if (request.shader.stage == ShaderStage::Compute) {
        for (std::uint32_t component = 0; component < PipelineSpecialization::WorkgroupOffsetWords; ++component) result.specialization.push_back({PipelineSpecialization::WorkgroupOffsetBase + component, 0u});
        result.specialization.push_back({PipelineSpecialization::StorePages, 0u});
    }
    if (variant.atomicLockTable.value_or(false) || (!variant.atomicLockTable.has_value() && DeclaresAtomicLockTable(artifact.spirv.Words()))) {
        for (std::uint32_t word = 0; word < PipelineSpecialization::AtomicLockTableWords; ++word) result.specialization.push_back({PipelineSpecialization::AtomicLockTableBase + word, 0u});
    }
    if (request.shader.stage == ShaderStage::Fragment && request.context.pixel && !request.context.pixel->targetMerges.empty() && declaresSpecialization(artifact.spirv.Words(), PipelineSpecialization::IsSampleCounter)) {
        for (std::uint32_t word = 0; word < PipelineSpecialization::SampleCounterWords; ++word) result.specialization.push_back({PipelineSpecialization::SampleCounterBase + word, 0u});
    }
    if (!artifact.stencilReferences.empty()) {
        if (artifact.stencilReferenceDword * sizeof(std::uint32_t) != result.pushConstants.size() || result.pushConstants.size() + sizeof(std::uint32_t) > request.layout.pushConstantSizeBytes) throw std::runtime_error("stencil replay push constant lies outside the stage range");
        result.pushConstants.resize(result.pushConstants.size() + sizeof(std::uint32_t));
    }
    const auto& layout = variant.bindings.layout;
    if (artifact.registrationModule && request.shader.stage != ShaderStage::Fragment && layout.runtimeStateDwords != 0u) {
        const auto first = layout.RuntimeStateDword() + RuntimeAbi::StateVertexSelectors;
        if (layout.runtimeStateDwords > runtimeSelectors.size()) throw std::runtime_error("vertex selector state exceeds its capacity");
        if (layout.UsesPushData()) {
            if ((first + layout.runtimeStateDwords) * sizeof(std::uint32_t) > result.pushConstants.size()) throw std::runtime_error("vertex selector state lies outside the push data");
            std::memcpy(result.pushConstants.data() + first * sizeof(std::uint32_t), runtimeSelectors.data(), layout.runtimeStateDwords * sizeof(std::uint32_t));
        } else {
            const auto data = std::ranges::find_if(result.bindings, [](const DescriptorBinding& binding) { return binding.role == DescriptorRole::ShaderData; });
            if (data == result.bindings.end() || first + layout.runtimeStateDwords > data->guestDescriptor.size()) throw std::runtime_error("vertex selector state lies outside the shader data");
            std::copy_n(runtimeSelectors.begin(), layout.runtimeStateDwords, data->guestDescriptor.begin() + first);
        }
    }
    if (layout.liftedOffsetCount != 0u) {
        const auto& values = artifact.liftedOffsetValues;
        const auto first = layout.LiftedOffsetDword();
        if (values.size() != layout.liftedOffsetCount) throw LiftedOffsetError("lifted load offsets do not match their layout");
        if (layout.UsesPushData()) {
            if ((first + layout.liftedOffsetCount) * sizeof(std::uint32_t) > result.pushConstants.size()) throw LiftedOffsetError("lifted load offsets lie outside the push data");
            std::memcpy(result.pushConstants.data() + first * sizeof(std::uint32_t), values.data(), values.size() * sizeof(std::uint32_t));
        } else {
            const auto data = std::ranges::find_if(result.bindings, [](const DescriptorBinding& binding) { return binding.role == DescriptorRole::ShaderData; });
            if (data == result.bindings.end() || first + layout.liftedOffsetCount > data->guestDescriptor.size()) throw LiftedOffsetError("lifted load offsets lie outside the shader data");
            std::ranges::copy(values, data->guestDescriptor.begin() + first);
        }
    }
    result.shaderDataUserWords = std::move(bindings.shaderDataUserWords);
    result.poisonedSrtReads = static_cast<std::uint32_t>(snapshot.srtPoison.size()) + snapshot.nullRootReads;
    if (!tables.poison.empty()) {
        result.imageTablePoison.reserve(tables.poison.size());
        for (const auto& poison : tables.poison) result.imageTablePoison.push_back({poison.words, poison.dwordCount, poison.resource, static_cast<std::uint32_t>(poison.reason)});
        auto ranges = snapshot.tables.ranges;
        ResourceMaterializer::MergeRanges(ranges);
        result.imageTableRanges = {ranges.begin(), ranges.end()};
        result.imageTableReadRanges.reserve(snapshot.tables.tables.size());
        for (const auto& table : snapshot.tables.tables) result.imageTableReadRanges.push_back(table.readRanges.Copy());
        result.imageTableRecords.reserve(snapshot.tables.tables.size());
        for (const auto& table : snapshot.tables.tables) result.imageTableRecords.push_back({table.recordStart, table.recordStride, table.recordBytes});
        result.imageTableShader = snapshot.tables.shader;
        result.imageTableFaults = tables.faults;
    }
    dumpFinalSpirv(request, result);
    if (artifact.bindlessHeap) result.bindlessTables = ResourceMaterializer::BindlessTables(variant.info.info, variant.info.stage, snapshot);
    return result;
}

bool sameLayout(const BindingLayout& left, const BindingLayout& right) {
    return left.descriptorSet == right.descriptorSet && left.firstBinding == right.firstBinding && left.pushConstantOffsetBytes == right.pushConstantOffsetBytes && left.pushConstantSizeBytes == right.pushConstantSizeBytes;
}

}

bool DeclaresAtomicLockTable(std::span<const std::uint32_t> words) {
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> 16u;
        const auto op = static_cast<spv::Op>(words[cursor] & 0xffffu);
        if (count == 0u || op == spv::OpFunction) break;
        if (op == spv::OpDecorate && count == 4u && cursor + 3u < words.size() && words[cursor + 2u] == spv::DecorationSpecId && PipelineSpecialization::IsAtomicLockTable(words[cursor + 3u])) return true;
        cursor += count;
    }
    return false;
}

std::vector<std::uint64_t> SpecializedModuleKey(const CompiledShaderArtifact& artifact, std::span<const std::uint32_t> classes, std::span<const PipelineSpecializationConstant> constants) {
    std::vector<std::uint64_t> key;
    fillSpecializedModuleKey(key, artifact, classes, constants);
    return key;
}

SharedSpirv InternSpirv(SharedSpirv spirv) {
    const auto hash = spirv.ContentHash();
    static std::mutex mutex;
    static std::unordered_map<std::uint64_t, std::vector<SharedSpirv::Weak>> interned;
    std::lock_guard lock(mutex);
    const auto bucket = hash.low ^ (hash.high * 0x9e3779b97f4a7c15ull);
    auto& candidates = interned[bucket];
    std::erase_if(candidates, [](const SharedSpirv::Weak& candidate) { return candidate.Expired(); });
    for (const auto& weak : candidates) {
        const auto candidate = weak.Lock();
        if (candidate.ContentHash() == hash && candidate == spirv) return candidate;
    }
    candidates.push_back(spirv.Weaken());
    return spirv;
}

MeshOutputBudget MeshBarycentricOutputBudget(const MeshConfiguration& mesh, const MeshTargetLimits& limits, const MeshOutputUse& use) {
    const auto alignUp = [](std::uint64_t value, std::uint64_t granularity) { return granularity <= 1u ? value : (value + granularity - 1u) / granularity * granularity; };
    MeshOutputBudget budget;
    budget.vertexLocations = 1u + use.flatParameters + use.clipVaryings + (use.clipDistances + 3u) / 4u + (use.cullDistances + 3u) / 4u + (use.pointSize ? 1u : 0u);
    budget.primitiveLocations = (use.clipVaryings != 0u ? 3u : 0u) + 3u * use.perVertexParameters + 1u + (use.layer ? 1u : 0u) + (use.layerLocation ? 1u : 0u) + (use.viewportIndex ? 1u : 0u);
    budget.components = 4ull * (budget.vertexLocations + budget.primitiveLocations);
    budget.bytes = 16ull * (budget.vertexLocations * alignUp(mesh.maxVertices, limits.outputPerVertexGranularity) + budget.primitiveLocations * alignUp(mesh.maxPrimitives, limits.outputPerPrimitiveGranularity));
    return budget;
}

std::optional<MeshBarycentricLayout> MeshBarycentricLayoutOf(const RecompileResult& fragment) {
    if (!fragment.barycentricEmulation.active) return std::nullopt;
    MeshBarycentricLayout layout;
    layout.emulation = fragment.barycentricEmulation;
    for (const auto& parameter : fragment.fragmentParameters) {
        layout.parameters.push_back({parameter.location, parameter.sourceLocation, false, parameter.perVertex});
    }
    return layout;
}

struct PreparedInterface {
    static CompiledVariant Compile(SourceEntry& source, const RecompileRequest& request, ShaderPreparationContext& preparation, std::exception_ptr* emissionFailure) {
        if (preparation.interfaceSource.get() != &source || preparation.interfaceProgram->Resources().shaderHash != request.shader.codeAddress) {
            preparation.interfaceSource.reset();
            preparation.interfaceProgram.reset();
            auto program = source.program != nullptr ? std::move(source.program) : std::make_unique<IrProgram>(PrepareResourceProgram(request, &preparation));
            recordEmissionFailure(emissionFailure, [&] { prepareInterface(request, *program); });
            preparation.interfaceSource = source.shared_from_this();
            preparation.interfaceProgram = std::move(program);
        }
        auto& program = *preparation.interfaceProgram;
        return recordEmissionFailure(emissionFailure, [&] {
            auto variant = emitVariant(request, program);
            variant.info = program.CompiledInfo();
            return variant;
        });
    }
};

namespace {

void NoteShader(int what) {
    if (const auto* sink = Diagnostics(); sink != nullptr && sink->shader != nullptr) sink->shader(what);
}

void NoteFailureOnce() {
    struct CountedStorage {};
    auto& counted = HostThreadLocal<std::exception_ptr, CountedStorage>();
    const auto current = std::current_exception();
    if (current == nullptr || current == counted) return;
    counted = current;
    NoteShader(1);
    try {
        std::rethrow_exception(current);
    } catch (const UnsupportedInstructionError& error) {
        if (const auto* sink = Diagnostics(); sink != nullptr && sink->unsupportedInstruction != nullptr) sink->unsupportedInstruction(error.encoding, nullptr, error.opcodeValue, error.file, error.line);
    } catch (...) {
    }
}

struct CompileTimer {
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    CompileTimer() = default;
    CompileTimer(const CompileTimer&) = delete;
    CompileTimer& operator=(const CompileTimer&) = delete;
    ~CompileTimer() {
        if (const auto* sink = Diagnostics(); sink != nullptr && sink->compileTime != nullptr) {
            sink->compileTime(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count());
        }
    }
};

template <typename Compile>
auto CountedCompile(Compile&& compile) {
    const CompileTimer timer;
    try {
        auto result = compile();
        NoteShader(0);
        return result;
    } catch (const ConvertedSampleRequired&) {
        throw;
    } catch (const std::exception&) {
        NoteFailureOnce();
        throw;
    }
}

unsigned mrtExportMask(SourceEntry& source, const RecompileRequest& request) {
    if (source.mrtExportMaskKnown) return source.mrtExportMask;
    const auto derive = [](const IrProgram& program) {
        unsigned mask = 0;
        for (const auto& exp : program.Metadata().exportInfo) {
            if (exp.kind == ExportTargetKind::Mrt && exp.en != 0u && exp.index < 8u) mask |= 1u << (exp.index + (exp.compr ? 0u : 8u));
        }
        return mask;
    };
    unsigned mask = 0;
    if (source.program != nullptr) {
        mask = derive(*source.program);
    } else {
        const auto program = PrepareResourceProgram(request);
        mask = derive(program);
    }
    source.mrtExportMask = static_cast<std::uint16_t>(mask);
    source.mrtExportMaskKnown = true;
    return mask;
}

void validateSIntExports(SourceEntry& source, const RecompileRequest& request) {
    if (!request.context.pixel) return;
    const auto& packings = request.context.pixel->targetExportPacking;
    if (std::ranges::none_of(packings, [](ColorExportPacking packing) { return packing == ColorExportPacking::Sint; })) return;
    const auto mask = mrtExportMask(source, request);
    for (std::uint32_t i = 0; i < packings.size(); ++i) {
        const auto wrong = request.context.pixel->targetOutputMode[i] == 8u ? mask >> 8u : mask;
        if (((wrong >> i) & 1u) != 0u && packings[i] == ColorExportPacking::Sint) {
            throw std::runtime_error("ShaderRecompiler: a signed integer color target takes a compressed SINT16_ABGR export or a raw 32-bit one");
        }
    }
}

void validateSIntExportsUnlocked(SourceEntry& source, const RecompileRequest& request) {
    if (!request.context.pixel) return;
    const auto& packings = request.context.pixel->targetExportPacking;
    if (std::ranges::none_of(packings, [](ColorExportPacking packing) { return packing == ColorExportPacking::Sint; })) return;
    std::lock_guard lock(source.mutex);
    validateSIntExports(source, request);
}

bool validateSIntExportsIfMemoized(SourceEntry& source, const RecompileRequest& request, bool* contended) {
    if (!request.context.pixel) return true;
    const auto& packings = request.context.pixel->targetExportPacking;
    if (std::ranges::none_of(packings, [](ColorExportPacking packing) { return packing == ColorExportPacking::Sint; })) return true;
    std::unique_lock lock(source.mutex, std::try_to_lock);
    if (!lock.owns_lock()) {
        if (contended != nullptr) *contended = true;
        return false;
    }
    validateSIntExports(source, request);
    return true;
}

std::shared_ptr<const CompiledVariant> findOrCompileVariant(SourceEntry& source, const RecompileRequest& request, bool& cacheHit, ShaderPreparationContext* preparation = nullptr) {
    validateSIntExports(source, request);
    if (source.nanSpeculated) MarkNanSpeculationApplied(request.shader.codeAddress);
    for (const auto& candidate : source.variants) {
        if (sameLayout(candidate->layout, request.layout)) {
            cacheHit = true;
            NoteShader(2);
            return candidate;
        }
    }
    for (const auto& failure : source.emissionFailures) {
        if (failure.codeAddress == request.shader.codeAddress && sameLayout(failure.layout, request.layout)) std::rethrow_exception(failure.failure);
    }
    cacheHit = false;
    const bool disk = ShaderDiskCache::Enabled() && !DebugProbeActive();
    std::vector<std::byte> diskKey;
    std::shared_ptr<const CompiledVariant> variant;
    if (disk) {
        ShaderDiskCache::BuildKey(request, HostSubgroupSize(request), diskKey);
        CompiledVariant loaded;
        if (ShaderDiskCache::Load(diskKey, loaded, request.target.nonConstantImageOffsets)) {
            loaded.layout = request.layout;
            if (loaded.artifact.bindlessHeap) ResourceMaterializer::RegisterBindlessInterfaces(loaded.info.info, loaded.info.stage);
            loaded.artifact.variantId = nextVariantId();
            ShaderDiskCache::ReleaseMapped(loaded.artifact.spirv);
            variant = std::make_shared<const CompiledVariant>(std::move(loaded));
            NoteShader(2);
            if (NanSpeculation().enabled) {
                source.nanSpeculated = true;
                MarkNanSpeculationApplied(request.shader.codeAddress);
            }
        }
    }
    if (variant == nullptr) {
        static const bool layoutPair = std::getenv("APS5_NO_PERF_LAYOUT_PAIR") == nullptr;
        std::exception_ptr emissionFailure;
        try {
            auto compiled = [&] {
                if (layoutPair && preparation != nullptr) return CountedCompile([&] { return PreparedInterface::Compile(source, request, *preparation, &emissionFailure); });
                auto program = source.program != nullptr ? std::move(*source.program) : PrepareResourceProgram(request, preparation);
                source.program.reset();
                return CountedCompile([&] { return compileVariant(request, std::move(program), &emissionFailure); });
            }();
            variant = std::make_shared<const CompiledVariant>(std::move(compiled));
        } catch (...) {
            if (emissionFailure != nullptr && FailureMemo()) source.emissionFailures.push_back({request.shader.codeAddress, request.layout, emissionFailure});
            throw;
        }
        if (NanSpeculationApplied(request.shader.codeAddress)) source.nanSpeculated = true;
        if (disk) {
            if (auto persisted = ShaderDiskCache::Persist(diskKey, *variant)) variant = std::move(persisted);
            else ShaderDiskCache::Store(std::move(diskKey), variant);
        }
    }
    source.program.reset();
    source.variants.push_back(variant);
    return variant;
}

RecompileResult materializeVariant(SourceEntry& source, const RecompileRequest& request, const ResourceSnapshot& snapshot) {
    std::shared_ptr<const CompiledVariant> variant;
    bool cacheHit = false;
    {
        std::lock_guard lock(source.mutex);
        variant = findOrCompileVariant(source, request, cacheHit);
    }
    auto result = materializeResult(*variant, request, snapshot);
    result.cacheHit = cacheHit;
    return result;
}

bool BindlessBorderFallback(const RecompileRequest& request, const IrResourcePlan& plan, const ResourceSnapshot& snapshot) {
    if (!BindlessLowering(request)) return false;
    const bool usesCustomBorder = std::ranges::any_of(plan.info.sampledPairs, [&](const auto& pair) {
        if (plan.info.samplers.at(pair.sampler).table != NoTable) return false;
        const auto& sampler = snapshot.samplers.at(pair.sampler);
        return sampler.dwordCount == 4u && SamplerUsesBorderColorTable(sampler.dwords[0], sampler.dwords[3]) &&
            ResourceMaterializer::BindlessImage(plan.info, plan.stage, pair.image);
    });
    return usesCustomBorder && std::ranges::none_of(plan.descriptorSources, [](const DescriptorSource& source) {
        return source.tableColumn && source.tableColumn->dynamic;
    });
}

RecompileRequest WithoutBindlessImages(const RecompileRequest& request) {
    auto fallback = request;
    fallback.target.bindlessImages = false;
    return fallback;
}

RecompileResult recompileOnce(const RecompileRequest& request) {
    static_cast<void>(RequestInputInfo(request));
    RequestMemoryView memory(request.context.memory);
    auto runtime = memory.MakeRuntime(request.context.userData, request.shader.codeAddress);
    runtime.bindlessImages = BindlessLowering(request);
    ResourceSnapshot snapshot;
    constexpr ResourceMaterializer materializer;
    if (!request.useCache) {
        auto program = PrepareResourceProgram(request);
        const auto plan = materializer.ExtractPlan(program);
        materializer.Materialize(plan, runtime, snapshot);
        if (BindlessBorderFallback(request, plan, snapshot)) return recompileOnce(WithoutBindlessImages(request));
        const auto variant = CountedCompile([&] { return compileVariant(request, std::move(program)); });
        return materializeResult(variant, request, snapshot);
    }
    const auto source = getSource(request);
    std::shared_ptr<const IrResourcePlan> plan;
    try {
        plan = acquirePlan(request, source, true);
        materializer.Materialize(*plan, runtime, snapshot);
    } catch (...) {
        std::lock_guard lock(source->mutex);
        source->program.reset();
        throw;
    }
    if (BindlessBorderFallback(request, *plan, snapshot)) return recompileOnce(WithoutBindlessImages(request));
    return materializeVariant(*source, request, snapshot);
}

RecompileResult RecompileImpl(const RecompileRequest& request) {
    auto current = request;
    while (true) {
        try {
            return recompileOnce(current);
        } catch (const ConvertedSampleRequired&) {
            if (current.context.convertedSamples) throw;
            current.context.convertedSamples = true;
        } catch (const LayerRowSamplesRequired&) {
            if (current.context.layerRowSamples) throw;
            current.context.layerRowSamples = true;
        }
    }
}

// APS5_NO_RESULT_MEMO=1: every Recompile(request, capture) materializes its own result as before.
bool ResultMemo() {
    static const bool resultMemo = std::getenv("APS5_NO_RESULT_MEMO") == nullptr;
    return resultMemo;
}

bool MaskedResultMemo() {
    static const bool masked = std::getenv("APS5_NO_MASKED_RESULT_MEMO") == nullptr;
    return masked;
}

bool VerifyMaskedResultMemo() {
    static const bool verify = std::getenv("APS5_VERIFY_MASKED_RESULT_MEMO") != nullptr;
    return verify;
}

std::size_t memoSetOf(std::uint64_t index, std::size_t sets) {
    return static_cast<std::size_t>((index ^ (index >> 32u)) % sets);
}

ResultMemoEntry* memoSet(const std::unique_ptr<ResultMemoTable>& table, std::uint64_t index) {
    if (table == nullptr) return nullptr;
    return table->entries.data() + memoSetOf(index, table->sets) * ResultMemoWays;
}

void growMemoTable(ResultMemoTable& table) {
    const auto sets = table.sets * 2u;
    std::vector<ResultMemoEntry> entries(sets * ResultMemoWays);
    for (auto& entry : table.entries) {
        if (entry.result == nullptr) continue;
        auto* set = entries.data() + memoSetOf((entry.variantId * 0x9e3779b97f4a7c15ull) ^ entry.hash, sets) * ResultMemoWays;
        auto* slot = std::find_if(set, set + ResultMemoWays, [](const ResultMemoEntry& candidate) { return candidate.result == nullptr; });
        *slot = std::move(entry);
    }
    resultMemoTableBytes().fetch_add((entries.size() - table.entries.size()) * sizeof(ResultMemoEntry), std::memory_order_relaxed);
    table.entries = std::move(entries);
    table.sets = sets;
}

struct ResultMemoCounters {
    std::atomic<std::uint64_t> hits{0}, patched{0}, misses{0}, evictions{0}, trimmed{0}, populateNanoseconds{0}, patchNanoseconds{0}, mismatches{0}, ghostHits{0}, growths{0};
    std::atomic<std::int64_t> lastReport{0};
    std::atomic<std::uint64_t> clock{0}, heldBytes{0}, heldEntries{0};
};

void applyMemoPatch(RecompileResult& result, const MemoPatch& patch, const ResourceSnapshot& snapshot) {
    for (const auto& [binding, resources] : patch.buffers) {
        auto& words = result.bindings.at(binding).guestDescriptor;
        if (words.size() != resources.size() * 4u) throw std::runtime_error("a patched guest buffer binding changed its width");
        for (std::size_t element = 0; element < resources.size(); ++element) std::copy_n(snapshot.buffers.at(resources[element]).dwords.begin(), 4u, words.begin() + element * 4u);
    }
    for (const auto& [binding, resources] : patch.images) {
        const auto held = [&]() -> const auto& { return std::as_const(result.bindings).at(binding).guestDescriptor; };
        if (held().size() != resources.size() * 8u) throw std::runtime_error("a patched guest image binding changed its width");
        for (std::size_t element = 0; element < resources.size(); ++element) {
            if (resources[element] == MemoPatch::NoBinding || resources[element] >= snapshot.images.size()) continue;
            const auto address = std::span(snapshot.images[resources[element]].dwords).first(2u);
            if (std::ranges::equal(address, std::span(held()).subspan(element * 8u, 2u))) continue;
            std::ranges::copy(address, result.bindings.at(binding).guestDescriptor.begin() + static_cast<std::ptrdiff_t>(element * 8u));
        }
    }
    for (const auto& [resource, dword] : patch.imageMetadata) {
        if (resource >= snapshot.images.size()) continue;
        const auto& descriptor = snapshot.images[resource].dwords;
        if (patch.pushData) {
            if ((dword + 2u) * sizeof(std::uint32_t) > result.pushConstants.size()) throw std::runtime_error("patched image metadata lies outside the push data");
            std::memcpy(result.pushConstants.data() + dword * sizeof(std::uint32_t), descriptor.data(), 2u * sizeof(std::uint32_t));
        } else {
            const auto& held = std::as_const(result.bindings).at(patch.shaderData).guestDescriptor;
            if (dword + 2u > held.size()) throw std::runtime_error("patched image metadata lies outside the shader data");
            if (std::equal(descriptor.begin(), descriptor.begin() + 2, held.begin() + dword)) continue;
            std::copy_n(descriptor.begin(), 2u, result.bindings.at(patch.shaderData).guestDescriptor.begin() + dword);
        }
    }
    if (!patch.userWords.empty()) {
        if (patch.pushData) {
            if (patch.userWords.size() * sizeof(std::uint32_t) > result.pushConstants.size()) throw std::runtime_error("patched user data lies outside the push data");
            for (std::size_t word = 0; word < patch.userWords.size(); ++word) std::memcpy(result.pushConstants.data() + word * sizeof(std::uint32_t), &snapshot.userData.at(patch.userWords[word]), sizeof(std::uint32_t));
        } else {
            auto& words = result.bindings.at(patch.shaderData).guestDescriptor;
            if (patch.userWords.size() > words.size()) throw std::runtime_error("patched user data lies outside the shader data");
            for (std::size_t word = 0; word < patch.userWords.size(); ++word) words[word] = snapshot.userData.at(patch.userWords[word]);
        }
    }
    if (patch.flattenedSrt != MemoPatch::NoBinding) result.bindings.at(patch.flattenedSrt).guestDescriptor = snapshot.flattenedSrt;
    result.poisonedSrtReads = static_cast<std::uint32_t>(snapshot.srtPoison.size()) + snapshot.nullRootReads;
}

const char* patchedResultDifference(const RecompileResult& patched, const RecompileResult& full) {
    if (patched.bindings.size() != full.bindings.size()) return "binding count";
    if (patched.pushConstants != full.pushConstants) return "push constants";
    if (patched.specializationId != full.specializationId || patched.spirv.ContentHash() != full.spirv.ContentHash()) return "module";
    if (patched.poisonedSrtReads != full.poisonedSrtReads) return "poisoned SRT reads";
    if (patched.shaderDataUserWords != full.shaderDataUserWords) return "shader data user words";
    if (patched.specialization.size() != full.specialization.size()) return "specialization";
    for (std::size_t index = 0; index < patched.specialization.size(); ++index) {
        if (patched.specialization[index].id != full.specialization[index].id || patched.specialization[index].value != full.specialization[index].value) return "specialization";
    }
    for (std::size_t index = 0; index < patched.bindings.size(); ++index) {
        const auto& left = patched.bindings[index];
        const auto& right = full.bindings[index];
        if (left.role != right.role || left.binding != right.binding || left.count != right.count) return "binding shape";
        if (left.guestDescriptor != right.guestDescriptor) return "binding words";
        if (left.bufferReadExtent != right.bufferReadExtent) return "buffer read extent";
    }
    if (patched.vertexAttributes.size() != full.vertexAttributes.size()) return "vertex attribute count";
    for (std::size_t index = 0; index < patched.vertexAttributes.size(); ++index) {
        const auto& left = patched.vertexAttributes[index];
        const auto& right = full.vertexAttributes[index];
        if (left.location != right.location || left.components != right.components || left.resource.fields != right.resource.fields || left.fetchIndex != right.fetchIndex || left.formatComponents != right.formatComponents) return "vertex attributes";
    }
    return nullptr;
}

ResultMemoCounters& resultMemoCounters() {
    static ResultMemoCounters counters;
    return counters;
}

std::uint64_t nextMemoUse() {
    return resultMemoCounters().clock.fetch_add(1, std::memory_order_relaxed) + 1u;
}

template <typename T>
std::uint64_t vectorBytes(const std::vector<T>& values) {
    return static_cast<std::uint64_t>(values.capacity()) * sizeof(T);
}

std::uint64_t vectorBytes(const std::vector<bool>& values) {
    return static_cast<std::uint64_t>(values.capacity() + 7u) / 8u;
}

std::uint64_t vectorBytes(const ElementFlags& values) {
    return values.size() > 64u ? (static_cast<std::uint64_t>(values.size()) + 7u) / 8u : 0u;
}

std::uint64_t vectorBytes(const SharedList<DescriptorBinding>& values) {
    return values.Bytes();
}

std::uint64_t descriptorBindingBytes(const DescriptorBinding& binding) {
    return vectorBytes(binding.guestDescriptor) + vectorBytes(binding.imageShapes) + vectorBytes(binding.imageSamplers) + vectorBytes(binding.bufferExtent) + vectorBytes(binding.bufferReadBound) + vectorBytes(binding.bufferReadExtent) + vectorBytes(binding.samplerDepthCompare) + vectorBytes(binding.imageWritten) + vectorBytes(binding.imageDepthCompare) + vectorBytes(binding.imageAtomic) + vectorBytes(binding.imageAtomic64) + vectorBytes(binding.imageUintStorage) + vectorBytes(binding.bufferAtomic) + vectorBytes(binding.bufferWritten) + vectorBytes(binding.samplerUnnormalized) + vectorBytes(binding.samplerScaledUnnormalized) + vectorBytes(binding.samplerIntegerBorder) + vectorBytes(binding.samplerCoordinatesIgnored) + vectorBytes(binding.samplerAnisotropyScaled) + vectorBytes(binding.imageUnnormalized) + vectorBytes(binding.imageUnnormalizedBaseLevel) + vectorBytes(binding.imageUnnormalizedScaled) + vectorBytes(binding.bufferRead) + vectorBytes(binding.imageOverwrites) + vectorBytes(binding.imageMips);
}

std::uint64_t traceBytes(const SpecializationTrace& trace) {
    auto total = static_cast<std::uint64_t>(sizeof(SpecializationTrace)) + vectorBytes(trace.constants) + vectorBytes(trace.images) + vectorBytes(trace.descriptors);
    for (const auto& image : trace.images) {
        if (image.modeName.capacity() > std::string().capacity()) total += image.modeName.capacity() + 1u;
    }
    return total;
}

std::uint64_t resultBytes(const RecompileResult& result) {
    const auto bytes = [](const auto& values) { return vectorBytes(values); };
    auto total = static_cast<std::uint64_t>(sizeof(RecompileResult)) + bytes(result.vertexInputPatches) + bytes(result.runtimeImageResources) + bytes(result.vertexInputs) + bytes(result.parameterExports) + bytes(result.fragmentParameters) + bytes(result.stencilReferences) + bytes(result.shaderDataUserWords) + bytes(result.specialization) + bytes(result.bindings) + bytes(result.pushConstants) + bytes(result.vertexAttributes) + bytes(result.imageTablePoison) + bytes(result.imageTableRanges) + bytes(result.imageTableReadRanges) + bytes(result.imageTableRecords) + bytes(result.bindlessTables);
    for (const auto& ranges : result.imageTableReadRanges) total += bytes(ranges);
    for (const auto& table : result.bindlessTables) total += bytes(table.uses.Values());
    for (const auto& binding : result.bindings) total += descriptorBindingBytes(binding);
    if (result.specializationTrace != nullptr) total += traceBytes(*result.specializationTrace);
    return total;
}

std::uint64_t patchBytes(const MemoPatch& patch) {
    auto total = static_cast<std::uint64_t>(sizeof(MemoPatch)) + vectorBytes(patch.buffers) + vectorBytes(patch.images) + vectorBytes(patch.imageMetadata) + vectorBytes(patch.userWords);
    for (const auto& buffer : patch.buffers) total += vectorBytes(buffer.second);
    for (const auto& image : patch.images) total += vectorBytes(image.second);
    return total;
}

std::atomic<std::uint64_t>& resultMemoBudgetBytes() {
    static std::atomic<std::uint64_t> budget{[] {
        const char* value = std::getenv("APS5_RESULT_MEMO_MB");
        const std::uint64_t megabytes = value == nullptr || *value == '\0' ? 256u : std::strtoull(value, nullptr, 10);
        return megabytes << 20u;
    }()};
    return budget;
}

std::uint64_t resultMemoBudget() {
    return resultMemoBudgetBytes().load(std::memory_order_relaxed);
}

std::atomic<std::uint64_t>& resultMemoConfiguredBytes() {
    static std::atomic<std::uint64_t> configured{resultMemoBudgetBytes().load(std::memory_order_relaxed)};
    return configured;
}

std::atomic<bool>& resultMemoGrowthEnabled() {
    static std::atomic<bool> enabled{std::getenv("APS5_NO_RESULT_MEMO_GROWTH") == nullptr};
    return enabled;
}

std::atomic<std::uint64_t>& resultMemoGrowthCapBytes() {
    static std::atomic<std::uint64_t> cap{0};
    return cap;
}

std::uint64_t resultMemoGrowthCap() {
    const auto configured = resultMemoConfiguredBytes().load(std::memory_order_relaxed);
    auto cap = resultMemoGrowthCapBytes().load(std::memory_order_relaxed);
    if (cap == 0) {
        static const std::uint64_t physical = HostPhysicalMemoryBytes();
        cap = physical != 0 ? physical / 16u : configured * 8u;
    }
    return std::max(cap, configured);
}

constexpr std::uint64_t ResultMemoGrowthWindow = 32;
constexpr std::size_t ResultMemoGhostKeys = 16384;

struct ResultMemoGhostKey {
    std::uint64_t variantId = 0;
    std::uint64_t hash = 0;
    bool masked = false;
    bool operator==(const ResultMemoGhostKey&) const = default;
};

struct ResultMemoGhostKeyHash {
    std::size_t operator()(const ResultMemoGhostKey& key) const {
        return static_cast<std::size_t>((key.variantId * 0x9e3779b97f4a7c15ull) ^ key.hash ^ (key.masked ? 0xd6e8feb86659fd93ull : 0u));
    }
};

struct ResultMemoGhosts {
    std::mutex mutex;
    std::unordered_map<ResultMemoGhostKey, std::uint64_t, ResultMemoGhostKeyHash> keys;
    std::deque<std::pair<ResultMemoGhostKey, std::uint64_t>> order;
    std::uint64_t sequence = 0;
    std::uint64_t windowMisses = 0;
    std::uint64_t windowGhosts = 0;
};

ResultMemoGhosts& resultMemoGhosts() {
    static ResultMemoGhosts ghosts;
    return ghosts;
}

void rememberTrimmedResult(const ResultMemoGhostKey& key) {
    auto& ghosts = resultMemoGhosts();
    std::lock_guard lock(ghosts.mutex);
    const auto sequence = ++ghosts.sequence;
    ghosts.keys[key] = sequence;
    ghosts.order.emplace_back(key, sequence);
    while (ghosts.order.size() > ResultMemoGhostKeys) {
        const auto [oldest, stamp] = ghosts.order.front();
        ghosts.order.pop_front();
        if (const auto found = ghosts.keys.find(oldest); found != ghosts.keys.end() && found->second == stamp) ghosts.keys.erase(found);
    }
}

void growResultMemoBudget() {
    auto& budget = resultMemoBudgetBytes();
    const auto cap = resultMemoGrowthCap();
    auto current = budget.load(std::memory_order_relaxed);
    while (current != 0 && current < cap) {
        const auto next = current > cap / 2u ? cap : current * 2u;
        if (budget.compare_exchange_weak(current, next, std::memory_order_relaxed)) {
            resultMemoCounters().growths.fetch_add(1, std::memory_order_relaxed);
            return;
        }
    }
}

void forgetTrimmedResult(const ResultMemoGhostKey& key) {
    auto& ghosts = resultMemoGhosts();
    std::lock_guard lock(ghosts.mutex);
    ghosts.keys.erase(key);
}

void noteResultMemoMiss(std::span<const ResultMemoGhostKey> keys) {
    auto& ghosts = resultMemoGhosts();
    bool ghost = false;
    bool grow = false;
    {
        std::lock_guard lock(ghosts.mutex);
        for (const auto key : keys) {
            if (const auto found = ghosts.keys.find(key); found != ghosts.keys.end()) {
                ghosts.keys.erase(found);
                ghost = true;
            }
        }
        ++ghosts.windowMisses;
        if (ghost) ++ghosts.windowGhosts;
        if (ghosts.windowMisses >= ResultMemoGrowthWindow) {
            grow = ghosts.windowGhosts * 2u >= ghosts.windowMisses;
            ghosts.windowMisses = 0;
            ghosts.windowGhosts = 0;
        }
    }
    if (ghost) resultMemoCounters().ghostHits.fetch_add(1, std::memory_order_relaxed);
    if (grow && resultMemoGrowthEnabled().load(std::memory_order_relaxed)) growResultMemoBudget();
}

struct ResultMemoRegistry {
    std::mutex mutex;
    std::vector<std::weak_ptr<SourceEntry>> sources;
};

ResultMemoRegistry& resultMemoRegistry() {
    static ResultMemoRegistry registry;
    return registry;
}

std::mutex& resultMemoTrimMutex() {
    static std::mutex mutex;
    return mutex;
}

std::function<void()>& resultMemoTrimHook() {
    static std::function<void()> hook;
    return hook;
}

void attachMemoEntry(SourceEntry& source, ResultMemoEntry& slot, std::uint64_t variantId, std::uint64_t key, std::shared_ptr<const RecompileResult> shared, std::shared_ptr<const MemoPatch> recipe, std::uint64_t resultByteCount, ResultMemoCounters& counters) {
    const auto patchByteCount = recipe != nullptr ? patchBytes(*recipe) : 0u;
    auto& ref = source.resultRefs[shared.get()];
    if (ref.count == 0u) {
        ref.bytes = resultByteCount;
        counters.heldBytes.fetch_add(resultByteCount, std::memory_order_relaxed);
    }
    ++ref.count;
    if (recipe != nullptr) ++ref.maskedCount;
    if (patchByteCount != 0u) counters.heldBytes.fetch_add(patchByteCount, std::memory_order_relaxed);
    counters.heldEntries.fetch_add(1, std::memory_order_relaxed);
    slot = {variantId, key, std::move(shared), nextMemoUse(), std::move(recipe), patchByteCount};
}

void detachMemoEntry(SourceEntry& source, ResultMemoEntry& slot, ResultMemoCounters& counters) {
    if (slot.result == nullptr) return;
    if (slot.bytes != 0u) counters.heldBytes.fetch_sub(slot.bytes, std::memory_order_relaxed);
    if (const auto found = source.resultRefs.find(slot.result.get()); found != source.resultRefs.end()) {
        if (slot.patch != nullptr) --found->second.maskedCount;
        if (--found->second.count == 0u) {
            counters.heldBytes.fetch_sub(found->second.bytes, std::memory_order_relaxed);
            source.resultRefs.erase(found);
        }
    }
    counters.heldEntries.fetch_sub(1, std::memory_order_relaxed);
    slot = {};
}

bool pinnedByMaskedDonor(const SourceEntry& source, const ResultMemoEntry& entry) {
    if (entry.patch != nullptr) return false;
    const auto found = source.resultRefs.find(entry.result.get());
    return found != source.resultRefs.end() && found->second.maskedCount != 0u;
}

std::uint64_t freeableEntryBytes(const SourceEntry& source, const ResultMemoEntry& entry, bool masked) {
    auto total = entry.bytes;
    if (const auto found = source.resultRefs.find(entry.result.get()); found != source.resultRefs.end()) {
        const auto holders = masked ? found->second.maskedCount : found->second.count;
        if (holders != 0u) total += found->second.bytes / holders;
    }
    return total;
}

void trimResultMemo() {
    std::lock_guard trim(resultMemoTrimMutex());
    auto& counters = resultMemoCounters();
    for (;;) {
        const auto budget = resultMemoBudget();
        const auto held = counters.heldBytes.load(std::memory_order_relaxed);
        if (budget == 0 || held <= budget) return;
        if (auto hook = std::exchange(resultMemoTrimHook(), nullptr)) hook();
        std::vector<std::shared_ptr<SourceEntry>> sources;
        {
            auto& registry = resultMemoRegistry();
            std::lock_guard lock(registry.mutex);
            sources.reserve(registry.sources.size());
            for (const auto& weak : registry.sources) {
                if (auto source = weak.lock()) sources.push_back(std::move(source));
            }
        }
        const auto trimPass = [&](bool masked) {
            const auto currentHeld = counters.heldBytes.load(std::memory_order_relaxed);
            if (currentHeld <= budget) return std::uint64_t{0};
            std::vector<std::pair<std::uint64_t, std::uint64_t>> stamps;
            std::uint64_t totalFreeable = 0;
            for (const auto& source : sources) {
                std::lock_guard lock(source->mutex);
                const auto* table = masked ? source->maskedMemo.get() : source->memo.get();
                if (table == nullptr) continue;
                for (const auto& entry : *table) {
                    if (entry.result == nullptr || pinnedByMaskedDonor(*source, entry)) continue;
                    const auto freeable = freeableEntryBytes(*source, entry, masked);
                    stamps.emplace_back(entry.used, freeable);
                    totalFreeable += freeable;
                }
            }
            if (stamps.empty()) return std::uint64_t{0};
            const auto excess = currentHeld - budget / 4u * 3u;
            std::uint64_t threshold = std::numeric_limits<std::uint64_t>::max();
            if (totalFreeable >= excess) {
                std::sort(stamps.begin(), stamps.end());
                std::uint64_t freed = 0;
                threshold = 0;
                for (const auto& [used, bytes] : stamps) {
                    threshold = used;
                    freed += bytes;
                    if (freed >= excess) break;
                }
            }
            std::uint64_t dropped = 0;
            for (const auto& source : sources) {
                std::lock_guard lock(source->mutex);
                auto* table = masked ? source->maskedMemo.get() : source->memo.get();
                if (table == nullptr) continue;
                for (auto& entry : *table) {
                    if (entry.result == nullptr || entry.used > threshold || pinnedByMaskedDonor(*source, entry)) continue;
                    rememberTrimmedResult({entry.variantId, entry.hash, masked});
                    detachMemoEntry(*source, entry, counters);
                    counters.trimmed.fetch_add(1, std::memory_order_relaxed);
                    ++dropped;
                }
            }
            return dropped;
        };
        const auto droppedUnmasked = trimPass(false);
        const auto droppedMasked = counters.heldBytes.load(std::memory_order_relaxed) > budget ? trimPass(true) : std::uint64_t{0};
        if (droppedUnmasked == 0 && droppedMasked == 0) return;
    }
}

void verifyPatchedResult(const RecompileResult& patched, const RecompileResult& full, std::uint64_t variantId) {
    const auto* difference = patchedResultDifference(patched, full);
    if (difference == nullptr) return;
    resultMemoCounters().mismatches.fetch_add(1, std::memory_order_relaxed);
    static std::atomic<std::uint32_t> printed{0};
    if (const auto index = printed.fetch_add(1, std::memory_order_relaxed); index < 20u) std::fprintf(stderr, "[recompile] masked result memo mismatch %u: variant %016llx differs in its %s\n", index + 1u, static_cast<unsigned long long>(variantId), difference);
}

void reportResultMemo() {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!profile) return;
    auto& counters = resultMemoCounters();
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto last = counters.lastReport.load(std::memory_order_relaxed);
    if (last == 0) {
        counters.lastReport.compare_exchange_strong(last, now, std::memory_order_relaxed);
        return;
    }
    if (now - last < 10'000'000'000ll || !counters.lastReport.compare_exchange_strong(last, now, std::memory_order_relaxed)) return;
    const auto hits = counters.hits.exchange(0, std::memory_order_relaxed);
    const auto patched = counters.patched.exchange(0, std::memory_order_relaxed);
    const auto misses = counters.misses.exchange(0, std::memory_order_relaxed);
    const auto evictions = counters.evictions.exchange(0, std::memory_order_relaxed);
    const auto trimmed = counters.trimmed.exchange(0, std::memory_order_relaxed);
    const auto populate = counters.populateNanoseconds.exchange(0, std::memory_order_relaxed);
    const auto patching = counters.patchNanoseconds.exchange(0, std::memory_order_relaxed);
    const auto mismatches = counters.mismatches.exchange(0, std::memory_order_relaxed);
    const auto ghostHits = counters.ghostHits.exchange(0, std::memory_order_relaxed);
    const auto total = static_cast<double>(hits + patched + misses);
    ProfileLine("[recompile] result memo (10 s): %llu hits, %llu patched, %llu misses (%.1f%% hits, %.1f%% patched), Populate %.1f us per miss / %.1f ms in total, patch %.1f us each / %.1f ms in total, %llu evictions, %llu patch mismatches, %llu trimmed, %llu misses of trimmed results; %llu results held, %.1f MiB of a %.1f MiB budget (%llu growths)\n", static_cast<unsigned long long>(hits), static_cast<unsigned long long>(patched), static_cast<unsigned long long>(misses), total != 0.0 ? 100.0 * static_cast<double>(hits) / total : 0.0, total != 0.0 ? 100.0 * static_cast<double>(patched) / total : 0.0, misses != 0 ? static_cast<double>(populate) / 1000.0 / static_cast<double>(misses) : 0.0, static_cast<double>(populate) / 1e6, patched != 0 ? static_cast<double>(patching) / 1000.0 / static_cast<double>(patched) : 0.0, static_cast<double>(patching) / 1e6, static_cast<unsigned long long>(evictions), static_cast<unsigned long long>(mismatches), static_cast<unsigned long long>(trimmed), static_cast<unsigned long long>(ghostHits), static_cast<unsigned long long>(counters.heldEntries.load(std::memory_order_relaxed)), static_cast<double>(counters.heldBytes.load(std::memory_order_relaxed)) / 1048576.0, static_cast<double>(resultMemoBudget()) / 1048576.0, static_cast<unsigned long long>(counters.growths.load(std::memory_order_relaxed)));
    auto& plans = resourcePlans();
    const auto interval = TakeResourcePlanInterval();
    ProfileLine("[recompile] resource plans (10 s): %llu reloaded, %llu evicted; %llu plans held, %.1f MiB of a %.1f MiB budget\n", static_cast<unsigned long long>(interval.reloads), static_cast<unsigned long long>(interval.evictions), static_cast<unsigned long long>(plans.heldPlans.load(std::memory_order_relaxed)), static_cast<double>(plans.heldBytes.load(std::memory_order_relaxed)) / 1048576.0, static_cast<double>(resourcePlanBudgetBytes().load(std::memory_order_relaxed)) / 1048576.0);
}

// Everything materializeResult reads besides the variant: the snapshot (the descriptor words, the
// flattened SRT, the user data, the uniform fill) and, for the vertex family, the V# table the
// attributes are resolved from.
std::uint64_t snapshotHash(const RecompileRequest& request, const ResourceSnapshot& snapshot, const ShaderInfo& info, bool masked) {
    std::uint64_t hash = 0xcbf29ce484222325ull;
    const auto mix = [&](std::uint64_t value) {
        hash ^= value;
        hash *= 0x100000001b3ull;
    };
    const auto mixWords = [&](std::span<const std::uint32_t> words) {
        mix(words.size());
        for (const auto word : words) mix(word);
    };
    const auto mixDescriptors = [&](const std::vector<DescriptorValue>& values) {
        mix(values.size());
        for (const auto& value : values) {
            mix(value.dwordCount);
            mix(value.availableDwordMask);
            for (std::uint32_t i = 0; i < value.dwordCount && i < value.dwords.size(); ++i) mix(value.dwords[i]);
        }
    };
    if (masked) {
        mix(snapshot.buffers.size());
        for (std::size_t index = 0; index < snapshot.buffers.size(); ++index) {
            const auto& value = snapshot.buffers[index];
            mix(value.dwordCount);
            mix(value.availableDwordMask);
            const auto fields = BufferSpecializationFields(value);
            mix((fields.present ? 4u : 0u) | fields.misalignment | fields.tail << 3u);
            mix(fields.word1);
            if (value.dwordCount > 3u) mix(fields.word3);
            for (std::uint32_t i = 4; i < value.dwordCount && i < value.dwords.size(); ++i) mix(value.dwords[i]);
        }
    } else {
        mixDescriptors(snapshot.buffers);
    }
    for (std::size_t index = 0; index < info.buffers.size(); ++index) {
        const auto& buffer = info.buffers[index];
        if (!buffer.baseFormattedReads) continue;
        const auto fields = BufferSpecializationFields(snapshot.buffers.at(index));
        mix(BaseFormattedReadExtent(buffer, fields.word3, snapshot));
    }
    if (masked) {
        mix(snapshot.images.size());
        for (const auto& value : snapshot.images) {
            mix(value.dwordCount);
            mix(value.availableDwordMask);
            mix(value.dwords[0] != 0u || (value.dwords[1] & 0xffu) != 0u);
            if (value.dwordCount > 1u) mix(value.dwords[1] & ~0xffu);
            for (std::uint32_t i = 2; i < value.dwordCount && i < value.dwords.size(); ++i) mix(value.dwords[i]);
        }
    } else {
        mixDescriptors(snapshot.images);
    }
    mixDescriptors(snapshot.samplers);
    mix(snapshot.registeredImages.size());
    for (const auto& view : masked ? std::span<const RegisteredImageView>{} : std::span<const RegisteredImageView>(snapshot.registeredImages)) {
        mix(view.resource);
        mix(view.record);
        mix(view.address);
        mix(view.rangeAddress);
        mix(view.rangeBytes);
        mix(view.allocationAddress);
        mix(view.allocationBytes);
        mix(view.backingSerial);
        mix(view.hasRange);
        mix(view.readable);
        mix(view.writable);
        mix(view.gpu);
        for (const auto word : view.provenance.dwords) mix(word);
        for (const auto word : view.effective.dwords) mix(word);
    }
    if (masked) {
        mix(snapshot.flattenedSrt.size());
        mix(snapshot.userData.size());
    } else {
        mixWords(snapshot.flattenedSrt);
        mixWords(snapshot.userData);
    }
    mix(static_cast<std::uint64_t>(snapshot.uniformFill.kind));
    mix(snapshot.uniformFill.resource);
    for (const auto stride : snapshot.uniformFill.groupStride) mix(stride);
    mix(snapshot.uniformFill.words);
    mix(snapshot.uniformFill.value);
    const auto& tables = snapshot.tables;
    mix(tables.shader);
    const auto mixTable = [&](const ImageTableColumnSnapshot& table) {
        mix(table.base);
        mix(table.size);
        mix(table.records);
        mix(table.keys);
        mix(table.fault);
        mix(table.outside ? 1u : 0u);
        mix(table.nested ? 1u : 0u);
        mix(table.sharedMode ? 1u : 0u);
        mix(table.pointerKeyed ? 1u : 0u);
        mix(table.pointers.Hash());
        mix(table.codes.Hash());
        mix(table.words.Hash());
        mix(table.readRanges.Hash());
        mix(table.resourceViews.size());
        for (const auto& view : table.resourceViews) {
            mix(view.resource);
            mix(view.words.Hash());
        }
    };
    mix(tables.tables.size());
    for (const auto& table : tables.tables) mixTable(table);
    mix(tables.nested.size());
    for (const auto& table : tables.nested) mixTable(table);
    mix(tables.ranges.size());
    for (const auto& [base, size] : tables.ranges) {
        mix(base);
        mix(size);
    }
    for (const auto threads : partialThreads(request)) mix(threads);
    mix(request.layout.pushConstantOffsetBytes);
    if (request.context.pixel) {
        for (const auto mapping : request.context.pixel->targetExportMapping) mix(mapping);
        if (const auto mask = request.context.pixel->RuntimeQuadPixelMask()) mix(*mask);
        for (const auto packing : request.context.pixel->targetExportPacking) mix(static_cast<std::uint64_t>(packing));
        mix(request.context.pixel->dualSourceBlend);
        mix(request.context.pixel->reversedBlend);
        mix(static_cast<std::uint64_t>(request.context.pixel->rasterPrimitive));
        mix(request.context.pixel->layerExported);
        mix(request.context.pixel->targetMerges.size());
        for (const auto& merge : request.context.pixel->targetMerges) {
            mix(merge.target);
            mix(merge.mask);
            mix(merge.samples);
            mix(static_cast<std::uint64_t>(merge.packing));
            mix(merge.blendControl);
            mix(merge.layered);
            mix(merge.firstSlice);
            mix(merge.lastSlice);
            for (const auto word : merge.descriptor) mix(word);
            if (!merge.blend.enabled) continue;
            mix(merge.blend.snorm);
            mix(merge.blend.colorSource);
            mix(merge.blend.colorDestination);
            mix(merge.blend.colorOperation);
            mix(merge.blend.alphaSource);
            mix(merge.blend.alphaDestination);
            mix(merge.blend.alphaOperation);
            mix(merge.blend.writeMask);
            for (const auto word : merge.blend.constants) mix(word);
        }
    }
    if (request.context.vertex) {
        const auto& vertex = *request.context.vertex;
        const auto count = std::min<std::uint32_t>(vertex.resourcesNum, ShaderVertexStageInfo::MaxResources);
        mix(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            for (const auto field : vertex.resources[i].fields) mix(field);
            mix(vertex.resourcesDst[i].fetchIndex);
        }
    } else {
        mix(1ull << 32u);
    }
    return hash;
}

// The memo'd result of `source`'s variant for the snapshot (design13 R5): a hit returns the shared
// object, a miss materializes outside the source mutex and inserts (a concurrent miss's object is
// as good). `memoHit` reports the hit.
std::shared_ptr<const RecompileResult> materializePreparedMemoized(SourceEntry& source, const std::shared_ptr<const CompiledVariant>& variant, const RecompileRequest& request, const ResourceSnapshot& snapshot, bool cacheHit, bool* memoHit, bool memoOnly = false, bool* contended = nullptr) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    const auto variantId = variant->artifact.variantId;
    const auto hash = snapshotHash(request, snapshot, variant->info.info, false);
    const auto index = (variantId * 0x9e3779b97f4a7c15ull) ^ hash;
    auto& counters = resultMemoCounters();
    const auto acquire = [&](std::unique_lock<std::mutex>& lock) {
        if (!memoOnly) {
            lock.lock();
            return true;
        }
        if (lock.try_lock()) return true;
        if (contended != nullptr) *contended = true;
        return false;
    };
    {
        std::unique_lock lock(source.mutex, std::defer_lock);
        if (!acquire(lock)) return nullptr;
        if (auto* set = memoSet(source.memo, index)) {
            for (std::size_t way = 0; way < ResultMemoWays; ++way) {
                auto& entry = set[way];
                if (entry.result == nullptr || entry.variantId != variantId || entry.hash != hash) continue;
                entry.used = nextMemoUse();
                counters.hits.fetch_add(1, std::memory_order_relaxed);
                if (memoHit != nullptr) *memoHit = true;
                reportResultMemo();
                return entry.result;
            }
        }
    }
    const bool masking = MaskedResultMemo();
    const auto maskedHash = masking ? snapshotHash(request, snapshot, variant->info.info, true) : 0u;
    const auto maskedIndex = (variantId * 0x9e3779b97f4a7c15ull) ^ maskedHash;
    std::shared_ptr<const RecompileResult> donor;
    std::shared_ptr<const MemoPatch> donorPatch;
    if (masking) {
        std::unique_lock lock(source.mutex, std::defer_lock);
        if (!acquire(lock)) return nullptr;
        if (auto* set = memoSet(source.maskedMemo, maskedIndex)) {
            for (std::size_t way = 0; way < ResultMemoWays; ++way) {
                auto& entry = set[way];
                if (entry.result == nullptr || entry.variantId != variantId || entry.hash != maskedHash) continue;
                entry.used = nextMemoUse();
                donor = entry.result;
                donorPatch = entry.patch;
                break;
            }
        }
    }
    if (memoOnly && donor == nullptr) return nullptr;
    const auto started = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    std::shared_ptr<RecompileResult> result;
    std::shared_ptr<MemoPatch> patch;
    if (donor != nullptr) {
        result = std::make_shared<RecompileResult>(*donor);
        applyMemoPatch(*result, *donorPatch, snapshot);
        if (result->specializationTrace != nullptr) result->specializationTrace = tracedDescriptors(*result->specializationTrace, variant->info.info, snapshot);
        if (VerifyMaskedResultMemo()) verifyPatchedResult(*result, materializeResult(*variant, request, snapshot, false, nullptr), variantId);
        if (profile) counters.patchNanoseconds.fetch_add(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count()), std::memory_order_relaxed);
        counters.patched.fetch_add(1, std::memory_order_relaxed);
    } else {
        if (masking) patch = std::make_shared<MemoPatch>();
        result = std::make_shared<RecompileResult>(materializeResult(*variant, request, snapshot, false, patch.get()));
        if (profile) counters.populateNanoseconds.fetch_add(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count()), std::memory_order_relaxed);
        counters.misses.fetch_add(1, std::memory_order_relaxed);
        const std::array<ResultMemoGhostKey, 2> trimmedKeys{{{variantId, hash, false}, {variantId, maskedHash, true}}};
        noteResultMemoMiss(std::span<const ResultMemoGhostKey>(trimmedKeys.data(), masking ? 2u : 1u));
    }
    result->cacheHit = cacheHit;
    result->bindings.Share();
    std::shared_ptr<const RecompileResult> shared = std::move(result);
    if (donor != nullptr) {
        reportResultMemo();
        return shared;
    }
    const auto bytes = resultBytes(*shared);
    const auto insert = [&](std::unique_ptr<ResultMemoTable>& table, std::uint64_t at, std::uint64_t key, std::shared_ptr<const MemoPatch> recipe, bool count) {
        if (table == nullptr) {
            table = std::make_unique<ResultMemoTable>();
            if (source.memo == nullptr || source.maskedMemo == nullptr) {
                auto& registry = resultMemoRegistry();
                std::lock_guard registryLock(registry.mutex);
                registry.sources.push_back(source.weak_from_this());
            }
        }
        auto* set = memoSet(table, at);
        auto* victim = set;
        for (;;) {
            victim = set;
            for (std::size_t way = 0; way < ResultMemoWays; ++way) {
                auto& entry = set[way];
                if (entry.result != nullptr && entry.variantId == variantId && entry.hash == key) {
                    entry.used = nextMemoUse();
                    return entry.result;
                }
                if (entry.used < victim->used) victim = &entry;
            }
            if (victim->result == nullptr || table->sets >= ResultMemoSets) break;
            growMemoTable(*table);
            set = memoSet(table, at);
        }
        if (victim->result != nullptr) {
            if (count) counters.evictions.fetch_add(1, std::memory_order_relaxed);
            detachMemoEntry(source, *victim, counters);
        }
        attachMemoEntry(source, *victim, variantId, key, shared, std::move(recipe), bytes, counters);
        return shared;
    };
    {
        std::lock_guard lock(source.mutex);
        shared = insert(source.memo, index, hash, nullptr, true);
        if (patch != nullptr && patch->valid) static_cast<void>(insert(source.maskedMemo, maskedIndex, maskedHash, patch, false));
    }
    forgetTrimmedResult({variantId, hash, false});
    if (patch != nullptr && patch->valid) forgetTrimmedResult({variantId, maskedHash, true});
    if (const auto budget = resultMemoBudget(); budget != 0 && counters.heldBytes.load(std::memory_order_relaxed) > budget) trimResultMemo();
    reportResultMemo();
    return shared;
}

std::shared_ptr<const RecompileResult> materializeMemoized(SourceEntry& source, const RecompileRequest& request, const ResourceSnapshot& snapshot, bool* memoHit) {
    std::shared_ptr<const CompiledVariant> variant;
    bool cacheHit = false;
    {
        std::lock_guard lock(source.mutex);
        variant = findOrCompileVariant(source, request, cacheHit);
    }
    return materializePreparedMemoized(source, variant, request, snapshot, cacheHit, memoHit);
}

// The capture already resolved the source entry (stage input validation included) and materialized
// the request over exactly the words the driver captured, so neither is repeated here.
void requireCaptureLowering(const RecompileRequest& request, const ResourceCapture& capture) {
    if (capture.snapshot.tables.layoutOnly && !BindlessLowering(request)) throw std::runtime_error("ShaderRecompiler: resource capture keeps only the layout of a bindless image table, but the request does not lower images to the bindless heap");
}

std::shared_ptr<const RecompileResult> RecompileImpl(const RecompileRequest& request, const ResourceCapture& capture, bool* memoHit) {
    if (capture.runtimeBufferDescriptors != request.target.runtimeBufferDescriptors) throw std::runtime_error("ShaderRecompiler: resource capture was made with the other buffer descriptor mode");
    if (!request.useCache || capture.source == nullptr) {
        auto program = PrepareResourceProgram(request);
        const auto variant = CountedCompile([&] { return compileVariant(request, std::move(program)); });
        return std::make_shared<const RecompileResult>(materializeResult(variant, request, capture.snapshot));
    }
    if (!ResultMemo()) return std::make_shared<const RecompileResult>(materializeVariant(*capture.source, request, capture.snapshot));
    return materializeMemoized(*capture.source, request, capture.snapshot, memoHit);
}

template <typename Impl, typename Retry>
auto withNanSpeculationFallback(const RecompileRequest& request, Impl&& impl, Retry&& retry) -> decltype(impl()) {
    if (!NanSpeculation().enabled || NanSpeculationSuppressed(request.shader.codeAddress)) return impl();
    try {
        return impl();
    } catch (const ConvertedSampleRequired&) {
        throw;
    } catch (const LayerRowSamplesRequired&) {
        throw;
    } catch (const std::bad_alloc&) {
        throw;
    } catch (const std::exception& error) {
        if (!NanSpeculationApplied(request.shader.codeAddress) || !SuppressNanSpeculation(request.shader.codeAddress)) throw;
        const std::string_view reason(error.what());
        std::fprintf(stderr, "[recompile] nan speculation failed for 0x%llx (%u programs fell back): %.200s; recompiling without it\n", static_cast<unsigned long long>(request.shader.codeAddress), NanSpeculationFallbacks(), std::string(reason.substr(0u, reason.find('\n'))).c_str());
        try {
            auto result = retry();
            NoteNanSpeculationFallback(static_cast<std::uint32_t>(request.shader.stage));
            return result;
        } catch (...) {
            RestoreNanSpeculation(request.shader.codeAddress);
            throw;
        }
    }
}

template <typename Impl>
auto withNanSpeculationFallback(const RecompileRequest& request, Impl&& impl) -> decltype(impl()) {
    return withNanSpeculationFallback(request, impl, impl);
}

template <typename Impl>
auto retryWithoutNanSpeculation(const RecompileRequest& request, Impl&& impl) -> decltype(impl()) {
    if (!NanSpeculation().enabled || NanSpeculationSuppressed(request.shader.codeAddress)) return impl();
    try {
        return impl();
    } catch (const ConvertedSampleRequired&) {
        throw;
    } catch (const LayerRowSamplesRequired&) {
        throw;
    } catch (const std::bad_alloc&) {
        throw;
    } catch (const std::exception& error) {
        if (!NanSpeculationApplied(request.shader.codeAddress) || !SuppressNanSpeculation(request.shader.codeAddress)) throw;
        const std::string_view reason(error.what());
        const std::string text(reason.substr(0u, reason.find('\n')));
        std::fprintf(stderr, "[recompile] nan speculation failed for 0x%llx (%u programs fell back): %.200s; preparing again without it\n", static_cast<unsigned long long>(request.shader.codeAddress), NanSpeculationFallbacks(), text.c_str());
        throw NanSpeculationRetry(text);
    }
}

template <typename Impl>
auto recompileReporting(const RecompileRequest& request, Impl&& impl) -> decltype(impl()) {
    try {
        return impl();
    } catch (const ConvertedSampleRequired&) {
        throw;
    } catch (const std::exception& e) {
        NoteFailureOnce();
        constexpr auto requestSerializer = RequestSerializer{};
        const char* requestHeader = request.target.runtimeBufferDescriptors ? "\nRecompileRequest (without SpirvTarget::runtimeBufferDescriptors, which it does not record: a replay compiles specialized buffers):\n" : "\nRecompileRequest:\n";
        RethrowWithText(e, std::string("ShaderRecompiler::Recompile: ") + e.what() + requestHeader + requestSerializer.Serialize(request));
    } catch (...) {
        throw std::runtime_error("ShaderRecompiler::Recompile: unknown exception");
    }
}

}

std::uint64_t MetadataBytes(const RecompileResult& result) {
    return resultBytes(result);
}

std::shared_ptr<const IrResourcePlan> GetResourcePlan(const RecompileRequest& request) {
    const ScopedRequestGcnOverride gcnOverride(request.gcnGuestShaders);
    static_cast<void>(RequestInputInfo(request));
    if (request.useCache) {
        const auto source = getSource(request);
        auto plan = acquirePlan(request, source, false);
        trimResourcePlansOverBudget();
        return plan;
    }
    return makeResourcePlan(request);
}

void ReleaseUndrawnResourcePlan(const SourceHandle& handle) {
    releaseUndrawnPlan(handle);
}

namespace {

// The capture's materialization; with pure flat slots in the plan the walk's read addresses are
// traced into the capture (ResourceCapture::readTrace).
void materializeCapture(ResourceCapture& capture, const SrtRuntime& runtime, bool bindlessImages) {
    const auto& plan = *capture.plan;
    SrtRuntime traced = runtime;
    traced.userDataUse = &capture.userDataUse;
    traced.bindlessImages = bindlessImages;
    if (std::none_of(plan.pureFlatSlots.begin(), plan.pureFlatSlots.end(), [](std::uint8_t pure) { return pure != 0u; })) {
        ResourceMaterializer{}.Materialize(plan, traced, capture.snapshot);
        return;
    }
    traced.readTrace = &capture.readTrace;
    ResourceMaterializer{}.Materialize(plan, traced, capture.snapshot);
    auto& other = capture.readTrace.otherReads;
    if (other.size() > 1) {
        std::sort(other.begin(), other.end());
        other.erase(std::unique(other.begin(), other.end()), other.end());
    }
}

}

static std::shared_ptr<ResourceCapture> captureResources(const RecompileRequest& request, const SrtRuntime& runtime);

static std::shared_ptr<ResourceCapture> captureBindlessBorder(const RecompileRequest& request, const SrtRuntime& runtime, std::shared_ptr<ResourceCapture> capture) {
    materializeCapture(*capture, runtime, BindlessLowering(request));
    if (!BindlessBorderFallback(request, *capture->plan, capture->snapshot)) return capture;
    auto fallback = captureResources(WithoutBindlessImages(request), runtime);
    fallback->bindlessBorderSource = std::move(capture->source);
    return fallback;
}

std::shared_ptr<const ResourceCapture> CaptureResources(const RecompileRequest& request, const SrtRuntime& runtime) {
    const ScopedRequestGcnOverride gcnOverride(request.gcnGuestShaders);
    return withNanSpeculationFallback(request, [&] { return captureResources(request, runtime); });
}

static std::shared_ptr<ResourceCapture> captureResources(const RecompileRequest& request, const SrtRuntime& runtime) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    const auto started = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    // Validates the stage inputs once per request, as GetResourcePlan and Recompile(request) do.
    static_cast<void>(RequestInputInfo(request));
    auto capture = std::make_shared<ResourceCapture>();
    capture->runtimeBufferDescriptors = request.target.runtimeBufferDescriptors;
    if (request.useCache) {
        capture->source = getSource(request);
        capture->plan = acquirePlan(request, capture->source, true);
        trimResourcePlansOverBudget();
    } else {
        capture->plan = makeResourcePlan(request);
    }
    if (profile) capture->sourceNanoseconds = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count());
    return captureBindlessBorder(request, runtime, std::move(capture));
}

std::shared_ptr<const SourceHandle> ResolveSource(const RecompileRequest& request) {
    const ScopedRequestGcnOverride gcnOverride(request.gcnGuestShaders);
    if (!request.useCache) return nullptr;
    static_cast<void>(RequestInputInfo(request));
    return std::make_shared<const SourceHandle>(SourceHandle{getSource(request), nullptr, {}, request.gcnGuestShaders.value_or(GcnGuestShaders())});
}

std::shared_ptr<const SourceHandle> PrepareShader(const RecompileRequest& request) {
    return PrepareShader(request, nullptr);
}

std::shared_ptr<const SourceHandle> PrepareShader(const RecompileRequest& request, ShaderPreparationContext* preparation) {
    const ScopedRequestGcnOverride gcnOverride(request.gcnGuestShaders);
    auto prepared = recompileReporting(request, [&] { return withNanSpeculationFallback(request, [&]() -> std::shared_ptr<const SourceHandle> {
        static_cast<void>(RequestInputInfo(request));
        auto handle = std::make_shared<SourceHandle>();
        handle->source = getSource(request, preparation, false);
        handle->gcnGuestShaders = request.gcnGuestShaders.value_or(GcnGuestShaders());
        RecompileCacheKey::BuildInterface(request, handle->staticKey);
        handle->staticKey.push_back(HostSubgroupSize(request));
        bool cacheHit = false;
        std::lock_guard lock(handle->source->mutex);
        handle->artifact = findOrCompileVariant(*handle->source, request, cacheHit, preparation);
        return handle;
    }); });
    trimResourcePlansOverBudget();
    return prepared;
}

bool MatchesPreparedShader(const RecompileRequest& request, const SourceHandle& handle) {
    struct PreparedKeyStorage {};
    auto& key = HostThreadLocal<std::vector<std::uint64_t>, PreparedKeyStorage>();
    BuildPreparedShaderKey(request, key);
    return MatchesPreparedShader(request, handle, key);
}

void BuildPreparedShaderKey(const RecompileRequest& request, std::vector<std::uint64_t>& key) {
    RecompileCacheKey::BuildInterface(request, key);
    key.push_back(HostSubgroupSize(request));
}

bool MatchesPreparedShader(const RecompileRequest& request, const SourceHandle& handle, std::span<const std::uint64_t> key) {
    if (handle.source == nullptr || handle.artifact == nullptr) return false;
    const auto& layout = request.layout;
    const auto& prepared = handle.artifact->bindings.layout;
    if (layout.descriptorSet != handle.artifact->layout.descriptorSet || layout.firstBinding != handle.artifact->layout.firstBinding) return false;
    if (layout.pushConstantOffsetBytes % 4u != 0u || layout.pushConstantSizeBytes % 4u != 0u || layout.pushConstantOffsetBytes > NativePushConstantSize || layout.pushConstantSizeBytes > NativePushConstantSize - layout.pushConstantOffsetBytes) return false;
    const auto words = prepared.ShaderDataDwords();
    const auto pushSize = layout.pushConstantSizeBytes / 4u;
    const auto dataSize = !handle.artifact->artifact.stencilReferences.empty() && pushSize != 0u ? pushSize - 1u : pushSize;
    const bool usesPush = words != 0u && words <= dataSize;
    if (prepared.UsesPushData() != usesPush) return false;
    if (!handle.artifact->artifact.stencilReferences.empty() && (prepared.stencilReferenceDword >= layout.pushConstantSizeBytes / 4u || prepared.stencilReferenceDword != (usesPush ? words : 0u))) return false;
    if (!std::ranges::equal(key, handle.staticKey) || handle.source->code.size() != request.shader.code.size()) return false;
    return handle.source->code.data() == request.shader.code.data() || std::ranges::equal(handle.source->code, request.shader.code);
}

std::span<const std::uint32_t> GetPreparedCode(const SourceHandle& handle) {
    if (handle.source == nullptr || handle.artifact == nullptr) throw std::runtime_error("ShaderRecompiler: prepared artifact is missing");
    return handle.source->code;
}

PreparedShaderInvocation::PreparedShaderInvocation(const RecompileRequest& request, const std::shared_ptr<const SourceHandle>& handle) : request(request), handle(handle) {
    this->request.context.linkedCallFallbacks = handle->source->linkedCallFallbacks;
    this->request.context.splitState = handle->source->splitState;
    this->request.context.liftedOffsets = handle->source->liftedOffsets;
}

std::optional<PreparedShaderInvocation> PreparedShaderInvocation::TryCreate(const RecompileRequest& request, const std::shared_ptr<const SourceHandle>& handle) {
    struct PreparedKeyStorage {};
    auto& key = HostThreadLocal<std::vector<std::uint64_t>, PreparedKeyStorage>();
    BuildPreparedShaderKey(request, key);
    return TryCreate(request, handle, key);
}

std::optional<PreparedShaderInvocation> PreparedShaderInvocation::TryCreate(const RecompileRequest& request, const std::shared_ptr<const SourceHandle>& handle, std::span<const std::uint64_t> key) {
    if (handle == nullptr || !MatchesPreparedShader(request, *handle, key)) return std::nullopt;
    if (request.shader.stage != ShaderStage::Compute && request.shader.stage != ShaderStage::Fragment) ValidateRequestInputs(request);
    return PreparedShaderInvocation(request, handle);
}

std::shared_ptr<const ResourceCapture> PreparedShaderInvocation::Capture(const SrtRuntime& runtime) const {
    const ScopedGcnGuestShadersOverride gcnOverride(handle->gcnGuestShaders);
    return retryWithoutNanSpeculation(request, [&] {
        throwInjectedNanFailure(request);
        auto capture = std::make_shared<ResourceCapture>();
        capture->runtimeBufferDescriptors = request.target.runtimeBufferDescriptors;
        capture->source = handle->source;
        capture->plan = acquirePlan(request, handle->source, true, handle.get());
        trimResourcePlansOverBudget();
        return captureBindlessBorder(request, runtime, std::move(capture));
    });
}

std::shared_ptr<const RecompileResult> PreparedShaderInvocation::Materialize(const ResourceCapture& capture) const {
    const ScopedGcnGuestShadersOverride gcnOverride(handle->gcnGuestShaders);
    if (capture.bindlessBorderSource.value_or(capture.source) != handle->source) throw std::runtime_error("ShaderRecompiler: resource capture belongs to another prepared shader");
    if (capture.bindlessBorderSource) return Recompile(request, capture);
    validateSIntExportsUnlocked(*handle->source, request);
    requireCaptureLowering(request, capture);
    if (request.useCache && ResultMemo()) return materializePreparedMemoized(*handle->source, handle->artifact, request, capture.snapshot, true, nullptr);
    auto result = std::make_shared<RecompileResult>(materializeResult(*handle->artifact, request, capture.snapshot));
    result->cacheHit = true;
    return result;
}

std::shared_ptr<const RecompileResult> PreparedShaderInvocation::MaterializeIfMemoized(const ResourceCapture& capture, bool* contended) const {
    const ScopedGcnGuestShadersOverride gcnOverride(handle->gcnGuestShaders);
    if (capture.bindlessBorderSource.value_or(capture.source) != handle->source) throw std::runtime_error("ShaderRecompiler: resource capture belongs to another prepared shader");
    if (capture.bindlessBorderSource) return nullptr;
    requireCaptureLowering(request, capture);
    if (!request.useCache || !ResultMemo()) return nullptr;
    if (!validateSIntExportsIfMemoized(*handle->source, request, contended)) return nullptr;
    return materializePreparedMemoized(*handle->source, handle->artifact, request, capture.snapshot, true, nullptr, true, contended);
}

PreparedShaderInvocation PreparedShaderInvocation::Rebound(const RecompileRequest& request) const {
    return PreparedShaderInvocation(request, handle);
}

std::uint64_t PreparedShaderInvocation::SnapshotKey(const ResourceCapture& capture) const {
    if (capture.bindlessBorderSource.value_or(capture.source) != handle->source) throw std::runtime_error("ShaderRecompiler: resource capture belongs to another prepared shader");
    std::uint64_t key = snapshotHash(request, capture.snapshot, handle->artifact->info.info, false);
    if (capture.bindlessBorderSource) key ^= 1u;
    for (const std::uint64_t value : {static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(handle.get())), static_cast<std::uint64_t>(handle->artifact->artifact.variantId), static_cast<std::uint64_t>(request.layout.descriptorSet), static_cast<std::uint64_t>(request.layout.pushConstantSizeBytes)}) {
        key ^= value;
        key *= 0x100000001b3ull;
    }
    return key;
}

const CompiledShaderArtifact& GetPreparedArtifact(const SourceHandle& handle) {
    if (handle.artifact == nullptr) throw std::runtime_error("ShaderRecompiler: prepared artifact is missing");
    return handle.artifact->artifact;
}

std::shared_ptr<const RecompileResult> RegistrationResult(const RecompileRequest& request, const SourceHandle& handle) {
    const ScopedRequestGcnOverride gcnOverride(request.gcnGuestShaders);
    if (handle.artifact == nullptr || !MatchesPreparedShader(request, handle)) throw std::runtime_error("ShaderRecompiler: prepared artifact does not match the static ABI");
    if (!request.target.registrationModules || !handle.artifact->artifact.registrationModule) return nullptr;
    const auto& info = handle.artifact->info.info;
    if (std::ranges::any_of(info.buffers, [](const BufferResource& buffer) { return buffer.descriptorFormatted; }) || std::ranges::any_of(info.samplers, [](const SamplerResource& sampler) { return FoldsTexelOffsets(sampler) || (sampler.uses & (SamplerUseGatherLod | SamplerUsePackedGather)) != 0u; })) return nullptr;
    validateSIntExportsUnlocked(*handle.source, request);
    ResourceSnapshot snapshot;
    snapshot.buffers.assign(info.buffers.size(), {{}, 4u});
    snapshot.images.assign(info.images.size(), {{}, 8u});
    snapshot.samplers.assign(info.samplers.size(), {{}, 4u});
    snapshot.userData.assign(RuntimeAbi::UserDataCapacity, 0u);
    snapshot.flattenedSrt.assign(1u, 0u);
    snapshot.tables.tables.resize(ResourceMaterializer::ImageTableCount(info));
    return std::make_shared<RecompileResult>(materializeResult(*handle.artifact, request, snapshot, true));
}

std::shared_ptr<const RecompileResult> MaterializeShader(const RecompileRequest& request, const ResourceCapture& capture, const SourceHandle& handle) {
    const ScopedRequestGcnOverride gcnOverride(request.gcnGuestShaders);
    if (!MatchesPreparedShader(request, handle)) throw std::runtime_error("ShaderRecompiler: prepared artifact does not match the static ABI");
    if (capture.bindlessBorderSource.value_or(capture.source) != handle.source) throw std::runtime_error("ShaderRecompiler: resource capture belongs to another prepared shader");
    if (capture.bindlessBorderSource) return Recompile(request, capture);
    validateSIntExportsUnlocked(*handle.source, request);
    requireCaptureLowering(request, capture);
    if (request.useCache && ResultMemo()) return materializePreparedMemoized(*handle.source, handle.artifact, request, capture.snapshot, true, nullptr);
    auto result = std::make_shared<RecompileResult>(materializeResult(*handle.artifact, request, capture.snapshot));
    result->cacheHit = true;
    return result;
}

std::shared_ptr<const ResourceCapture> CaptureResources(const RecompileRequest& request, const SrtRuntime& runtime, const SourceHandle& handle) {
    const ScopedRequestGcnOverride gcnOverride(request.gcnGuestShaders);
    if (handle.source == nullptr) throw std::runtime_error("ShaderRecompiler: source handle is missing");
    if (handle.artifact != nullptr && !MatchesPreparedShader(request, handle)) throw std::runtime_error("ShaderRecompiler: prepared artifact does not match the static ABI");
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    const auto started = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    // The whole vertex family (Vertex, Local, TC, TE, Mesh) validates V# fields the memo key does not cover.
    if (request.shader.stage != ShaderStage::Compute && request.shader.stage != ShaderStage::Fragment) ValidateRequestInputs(request);
    return retryWithoutNanSpeculation(request, [&] {
        throwInjectedNanFailure(request);
        auto capture = std::make_shared<ResourceCapture>();
        capture->runtimeBufferDescriptors = request.target.runtimeBufferDescriptors;
        capture->source = handle.source;
        capture->plan = acquirePlan(request, handle.source, true, &handle);
        trimResourcePlansOverBudget();
        if (profile) capture->sourceNanoseconds = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count());
        return captureBindlessBorder(request, runtime, std::move(capture));
    });
}

RecompileResult Recompile(const RecompileRequest& request) {
    const ScopedRequestGcnOverride gcnOverride(request.gcnGuestShaders);
    return recompileReporting(request, [&] { return withNanSpeculationFallback(request, [&] { return RecompileImpl(request); }); });
}

std::shared_ptr<const RecompileResult> Recompile(const RecompileRequest& request, const ResourceCapture& capture, bool* memoHit) {
    const ScopedRequestGcnOverride gcnOverride(request.gcnGuestShaders);
    if (memoHit != nullptr) *memoHit = false;
    if (capture.bindlessBorderSource && request.target.bindlessImages) return Recompile(WithoutBindlessImages(request), capture, memoHit);
    requireCaptureLowering(request, capture);
    return recompileReporting(request, [&] {
        return withNanSpeculationFallback(
            request, [&] { return RecompileImpl(request, capture, memoHit); },
            [&] {
                auto program = PrepareResourceProgram(request);
                const auto variant = CountedCompile([&] { return compileVariant(request, std::move(program)); });
                return std::make_shared<const RecompileResult>(materializeResult(variant, request, capture.snapshot));
            });
    });
}

void InjectNanSpeculationFailures(std::uint32_t count, bool includingExact) {
    auto& injected = injectedNanFailures();
    injected.includingExact.store(includingExact, std::memory_order_relaxed);
    injected.remaining.store(count, std::memory_order_relaxed);
}

void InjectSpecializedModuleFault() {
    injectedSpecializedFault().remaining.store(1u, std::memory_order_relaxed);
}

void SetResultMemoBudget(std::uint64_t bytes) {
    resultMemoConfiguredBytes().store(bytes, std::memory_order_relaxed);
    resultMemoBudgetBytes().store(bytes, std::memory_order_relaxed);
    {
        auto& ghosts = resultMemoGhosts();
        std::lock_guard lock(ghosts.mutex);
        ghosts.windowMisses = 0;
        ghosts.windowGhosts = 0;
    }
    if (bytes != 0 && resultMemoCounters().heldBytes.load(std::memory_order_relaxed) > bytes) trimResultMemo();
}

std::uint64_t MaskedResultMemoKey(const RecompileRequest& request, const ResourceSnapshot& snapshot, const ShaderInfo& info) {
    return snapshotHash(request, snapshot, info, true);
}

void SetResultMemoTrimHook(std::function<void()> hook) {
    std::lock_guard lock(resultMemoTrimMutex());
    resultMemoTrimHook() = std::move(hook);
}

std::uint64_t ResultMemoBytes() {
    return resultMemoCounters().heldBytes.load(std::memory_order_relaxed);
}

std::uint64_t ResultMemoTableBytes() {
    return resultMemoTableBytes().load(std::memory_order_relaxed);
}

std::uint64_t ResultMemoBudget() {
    return resultMemoBudget();
}

void SetResultMemoGrowth(bool enabled) {
    resultMemoGrowthEnabled().store(enabled, std::memory_order_relaxed);
}

void SetResultMemoGrowthCap(std::uint64_t bytes) {
    resultMemoGrowthCapBytes().store(bytes, std::memory_order_relaxed);
}

void SetResourcePlanBudget(std::uint64_t bytes) {
    resourcePlanBudgetBytes().store(bytes, std::memory_order_relaxed);
    resourcePlans().trimmedTo.store(0, std::memory_order_relaxed);
    trimResourcePlans(bytes);
}

ResourcePlanInterval TakeResourcePlanInterval() {
    auto& plans = resourcePlans();
    std::lock_guard lock(plans.reportMutex);
    const auto reloads = plans.reloads.load(std::memory_order_relaxed);
    const auto evictions = plans.evictions.load(std::memory_order_relaxed);
    if (auto hook = std::exchange(plans.reportHook, nullptr)) hook();
    return {reloads - std::exchange(plans.reportedReloads, reloads), evictions - std::exchange(plans.reportedEvictions, evictions)};
}

void SetResourcePlanReportHook(std::function<void()> hook) {
    auto& plans = resourcePlans();
    std::lock_guard lock(plans.reportMutex);
    plans.reportHook = std::move(hook);
}

SpecializedWordsCounters SpecializedWordsTotals() {
    auto& counts = specializedWordsCounts();
    const auto pending = counts.reloadedPending.load(std::memory_order_relaxed);
    return {counts.rebuilt.load(std::memory_order_relaxed), counts.reloadedFile.load(std::memory_order_relaxed) + pending, counts.reloadedBytes.load(std::memory_order_relaxed), pending, counts.diskMisses.load(std::memory_order_relaxed), counts.mismatches.load(std::memory_order_relaxed)};
}

ResourcePlanCounters ResourcePlanTotals() {
    auto& plans = resourcePlans();
    return {plans.heldBytes.load(std::memory_order_relaxed), plans.heldPlans.load(std::memory_order_relaxed), plans.evictions.load(std::memory_order_relaxed), plans.reloads.load(std::memory_order_relaxed)};
}

}
