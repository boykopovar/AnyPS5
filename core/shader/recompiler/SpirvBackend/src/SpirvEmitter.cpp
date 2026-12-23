#include "SpirvBackend/SpirvBda.hpp"
#include "SpirvBackend/SpirvEmitter.hpp"
#include "SpirvBackend/SpirvSpannedUniformity.hpp"
#include "SpirvBackend/SpirvEmitterHelpers.hpp"
#include "SpirvBackend/SpirvEmitterState.hpp"
#include "SpirvBackend/SpirvFlowEmitter.hpp"
#include "SpirvBackend/SpirvMemory/SpirvModuleSetup.hpp"
#include "SpirvBackend/SpirvMemory/SpirvSubgroup.hpp"
#include "Optimization/ResourceMaterializer.hpp"
#include <spirv/unified1/GLSL.std.450.h>
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <SpirvBackend/SpirvEmitterInstructions.hpp>

namespace ShaderRecompiler {

namespace {

constexpr std::uint32_t SplitLoopGuardLimit = 1u << 12u;

std::string FailureText(const IrProgram& program) {
    char hash[24];
    std::snprintf(hash, sizeof(hash), "%llx", static_cast<unsigned long long>(program.Resources().shaderHash));
    return std::string("SPIR-V emission failed: hash=0x") + hash + " stage=" + std::to_string(static_cast<unsigned>(program.Resources().stage));
}

[[noreturn]] void FailProgram(const IrProgram& program, const char* reason) {
    throw std::runtime_error(FailureText(program) + " reason=" + reason);
}

const ShaderWorkgroupInputInfo* ShaderWorkgroupInputFor(const SpirvEmitterState& state) {
    switch (state.program.Resources().stage) {
    case IrShaderStage::Compute:
        if (state.inputInfo.compute == nullptr) {
            FailProgram(state.program, "compute input info is missing");
        }
        return state.inputInfo.compute;
    case IrShaderStage::Mesh:
        if (state.inputInfo.vertex == nullptr) {
            FailProgram(state.program, "vertex input info is missing");
        }
        return &state.inputInfo.vertex->mesh;
    default:
        return nullptr;
    }
}

bool MeshSpannedWaveEligible(const SpirvEmitterState& state, const ShaderWorkgroupInputInfo& workgroup, const SpirvTargetOptions& target) {
    if (state.program.Resources().stage != IrShaderStage::Mesh || !target.meshSpannedWaves || state.requirements.computeDerivatives) return false;
    const std::uint32_t guestThreads = std::max(workgroup.threadsNum[0], 1u) * std::max(workgroup.threadsNum[1], 1u) * std::max(workgroup.threadsNum[2], 1u);
    const std::uint32_t spannedThreads = ((guestThreads + 63u) / 64u) * 64u;
    const std::uint32_t waves = spannedThreads / 64u;
    if (target.meshMaxWorkgroupInvocations != 0u && spannedThreads > target.meshMaxWorkgroupInvocations) return false;
    if (target.meshMaxWorkgroupSizeX != 0u && spannedThreads > target.meshMaxWorkgroupSizeX) return false;
    if (target.meshMaxSharedMemoryBytes != 0u) {
        std::uint64_t sharedBytes = std::max<std::uint64_t>(static_cast<std::uint64_t>(workgroup.ldsSizeDwords) * 4u, state.program.Info().sharedMemoryBytes);
        sharedBytes += state.requirements.ldsLock ? 4ull : 0ull;
        sharedBytes += 8ull;
        sharedBytes += target.meshWindowBuffer && state.program.Metadata().vectorWindowSize != 0u ? 4ull : 0ull;
        sharedBytes += state.program.Info().scratchDwords != 0u ? 4ull : 0ull;
        if (state.inputInfo.vertex != nullptr) {
            const auto& mesh = state.inputInfo.vertex->mesh;
            if (target.meshBarycentricVertex) {
                sharedBytes += 16ull * mesh.maxVertices * (1u + target.meshPerVertexLocations.size());
            }
            for (const auto& output : state.program.Info().outputs) {
                if (output.kind == StageOutputKind::ViewportIndex || output.kind == StageOutputKind::Layer) {
                    sharedBytes += 4ull * mesh.maxVertices;
                }
            }
        }
        sharedBytes += static_cast<std::uint64_t>(waves) * (64u + 4u) * 4u;
        if (sharedBytes > target.meshMaxSharedMemoryBytes) return false;
    }
    return true;
}

std::uint32_t SplitWaveCount(const SpirvEmitterState& state, const ShaderWorkgroupInputInfo& workgroup) {
    const auto& program = state.program;
    if (program.Resources().stage != IrShaderStage::Compute || program.Metadata().splitState || state.inputInfo.compute == nullptr || state.inputInfo.compute->partialGroups) return 1u;
    const auto threads = std::max(workgroup.threadsNum[0], 1u) * std::max(workgroup.threadsNum[1], 1u) * std::max(workgroup.threadsNum[2], 1u);
    if (threads <= 64u || threads % 64u != 0u) return 1u;
    if (program.Info().sharedMemoryBytes != 0u || program.Info().scratchDwords != 0u) return 1u;
    const auto& requirements = state.requirements;
    if (requirements.functionLds || requirements.ldsLock || requirements.ldsBufferInt64Atomics || requirements.functionScratch || requirements.gdsInt64Atomics || requirements.sharedInt64Atomics) return 1u;
    for (const auto* block : program.BlockOrder()) {
        for (const auto* instruction : block->Instructions()) {
            const auto opcode = instruction->Opcode();
            if (SharedAccessOf(opcode) != SharedAccess::None) return 1u;
            if (opcode == IrOpcode::Barrier || opcode == IrOpcode::Sendmsg || opcode == IrOpcode::DataAppend || opcode == IrOpcode::DataConsume || opcode == IrOpcode::DataOrderedCount || opcode == IrOpcode::DataOrderedSwap) return 1u;
        }
    }
    return threads / 64u;
}

// Lanes of one guest wave run in lockstep, so a lane reads LDS another lane of its wave wrote without a
// barrier. Host invocations need one; it can be issued wherever the guest wave's control flow is
// uniform across the barrier's scope: the host subgroup when it holds exactly one guest wave, or the
// workgroup when the workgroup is a single wave.
std::uint32_t WaveLdsScope(const IrProgram& program, const ShaderWorkgroupInputInfo* workgroup, std::uint32_t laneCount, bool spannedWave) {
    if (workgroup == nullptr || (program.Resources().stage != IrShaderStage::Compute && !(program.Resources().stage == IrShaderStage::Mesh && spannedWave))) return 0;
    bool writes = false;
    for (const auto* block : program.BlockOrder()) {
        for (const auto* instruction : block->Instructions()) {
            const auto access = SharedAccessOf(instruction->Opcode());
            writes |= access != SharedAccess::None && access != SharedAccess::Read;
        }
    }
    if (!writes) return 0;
    if (program.Resources().stage == IrShaderStage::Mesh) return spv::ScopeWorkgroup;
    const auto threads = std::max(workgroup->threadsNum[0], 1u) * std::max(workgroup->threadsNum[1], 1u) * std::max(workgroup->threadsNum[2], 1u);
    // A single-wave workgroup gets workgroup-scope barriers: on NVIDIA a subgroup-scope
    // OpControlBarrier did not make one lane's LDS writes visible to the others (Bink's decode
    // shaders read half their block as zeros), while the workgroup scope does. Debug aid:
    // APS5_WAVE_LDS_SUBGROUP=1 restores the subgroup scope for comparison.
    static const bool preferSubgroup = std::getenv("APS5_WAVE_LDS_SUBGROUP") != nullptr;
    if (!preferSubgroup && threads <= program.WaveSize()) return spv::ScopeWorkgroup;
    // A wave64 program kept at one lane per invocation (APS5_SINGLE_LANE reports a 64-wide host) spans
    // two real subgroups, so only the workgroup scope covers it; hosts wider than 32 lanes are not
    // distinguished from that case and get the same, still correct, scope.
    if (laneCount == 2u || (program.WaveSize() == workgroup->hostSubgroupSize && workgroup->hostSubgroupSize <= 32u)) return spv::ScopeSubgroup;
    return threads <= program.WaveSize() ? spv::ScopeWorkgroup : 0u;
}

}

SpirvEmitterState::SpirvEmitterState(const IrProgram& program, const ShaderStageInputInfo& inputInfo) : module(program.Resources().stage == IrShaderStage::Mesh ? 0x00010400u : 0x00010300u), program(program), inputInfo(inputInfo), requirements(AnalyzeProgramRequirements(program)) {
}

SpirvValueEmitContext::SpirvValueEmitContext(SpirvEmitterState& state) : state(state) {
}

std::uint32_t SpirvValueEmitContext::Def(const IrValue* value) {
    if (value == nullptr) {
        Fail("direct SPIR-V emitter received a null value");
    }
    IrValue* resolved = value->Resolve();
    if (resolved == nullptr) {
        Fail("direct SPIR-V emitter received a non-value argument");
    }
    if (resolved->HasImmediate()) {
        switch (resolved->Type()) {
        case IrType::Bool:
            return ConstantBool(state, resolved->ImmediateBool());
        case IrType::U8:
            return ConstantU32(state, resolved->ImmediateU8());
        case IrType::U16:
            return ConstantU32(state, resolved->ImmediateU16());
        case IrType::U32:
            return ConstantU32(state, resolved->ImmediateU32());
        case IrType::U64:
            return ConstantU64(state, resolved->ImmediateU64());
        case IrType::F16:
            return ConstantU32(state, resolved->ImmediateF16Bits());
        case IrType::F32:
            return ConstantF32(state, std::bit_cast<std::uint32_t>(resolved->ImmediateF32()));
        default:
            break;
        }
    }
    return Result(*resolved);
}

std::uint32_t SpirvValueEmitContext::Arg(const IrValue& inst, std::size_t index) {
    return Def(inst.Argument(index));
}

std::uint32_t SpirvValueEmitContext::HalfArg(const IrValue& inst, std::size_t index, std::uint32_t half) {
    return half == this->half ? Arg(inst, index) : otherHalf->Arg(inst, index);
}

std::uint32_t SpirvValueEmitContext::Ballot(const IrValue* predicate) {
    const auto ballotType = TypeU32Vector(state, 4u);
    const auto scope = ConstantU32(state, spv::ScopeSubgroup);
    const auto low = state.module.AllocateId();
    EmitSubgroupBallot(state, low, otherHalf == nullptr || half == 0u ? Def(predicate) : otherHalf->Def(predicate));
    if (otherHalf == nullptr) {
        return EmitWaveBallot(state, low);
    }
    const auto high = state.module.AllocateId();
    const auto lowWord = state.module.AllocateId();
    const auto highWord = state.module.AllocateId();
    const auto ballot = state.module.AllocateId();
    state.module.AddSubgroupBallot(ballotType, high, scope, half == 1u ? Def(predicate) : otherHalf->Def(predicate));
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), lowWord, low, 0u);
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), highWord, high, 0u);
    state.module.AddFunction(spv::OpCompositeConstruct, ballotType, ballot, lowWord, highWord, ConstantU32(state, 0u), ConstantU32(state, 0u));
    return ballot;
}

std::uint32_t SpirvValueEmitContext::FirstLane(std::uint32_t ballot) {
    if (otherHalf == nullptr) {
        const auto result = state.module.AllocateId();
        EmitSubgroupBallotFindLsb(state, result, ballot);
        return result;
    }
    const auto low = state.module.AllocateId();
    const auto high = state.module.AllocateId();
    const auto lowFirst = state.module.AllocateId();
    const auto highFirst = state.module.AllocateId();
    const auto lowActive = state.module.AllocateId();
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), low, ballot, 0u);
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), high, ballot, 1u);
    state.module.AddFunction(spv::OpExtInst, TypeU32(state), lowFirst, GlslStd450(state), GLSLstd450FindILsb, low);
    state.module.AddFunction(spv::OpExtInst, TypeU32(state), highFirst, GlslStd450(state), GLSLstd450FindILsb, high);
    state.module.AddFunction(spv::OpINotEqual, TypeBool(state), lowActive, low, ConstantU32(state, 0u));
    state.module.AddFunction(spv::OpSelect, TypeU32(state), result, lowActive, lowFirst, EmitAddU32(state, highFirst, ConstantU32(state, 32u)));
    return result;
}

std::uint32_t SpirvValueEmitContext::Shuffle(const IrValue& inst, std::size_t index, std::uint32_t lane) {
    const auto type = TypeId(state, inst.Argument(index)->Type());
    const auto scope = ConstantU32(state, spv::ScopeSubgroup);
    const auto low = state.module.AllocateId();
    if (otherHalf == nullptr) {
        EmitSubgroupShuffle(state, type, low, Arg(inst, index), EmitHostSubgroupLane(state, lane));
        return low;
    }
    const auto physicalLane = EmitBinaryU32(state, spv::OpBitwiseAnd, lane, ConstantU32(state, 31u));
    const auto high = state.module.AllocateId();
    const auto inHigh = state.module.AllocateId();
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpGroupNonUniformShuffle, type, low, scope, HalfArg(inst, index, 0u), physicalLane);
    state.module.AddFunction(spv::OpGroupNonUniformShuffle, type, high, scope, HalfArg(inst, index, 1u), physicalLane);
    state.module.AddFunction(spv::OpINotEqual, TypeBool(state), inHigh, EmitBinaryU32(state, spv::OpBitwiseAnd, lane, ConstantU32(state, 32u)), ConstantU32(state, 0u));
    state.module.AddFunction(spv::OpSelect, type, value, inHigh, high, low);
    return value;
}

std::uint32_t SpirvValueEmitContext::ShuffleInHalf(const IrValue& inst, std::size_t index, std::uint32_t lane) {
    if (!state.spannedWave) return Shuffle(inst, index, lane);
    const auto result = state.module.AllocateId();
    EmitSubgroupShuffleInHalf(state, TypeId(state, inst.Argument(index)->Type()), result, Arg(inst, index), lane);
    return result;
}

std::uint32_t SpirvValueEmitContext::Result(const IrValue& inst) {
    if (const auto* found = definitions.Find(&inst)) {
        return *found;
    }
    const auto id = state.module.AllocateId();
    definitions.Emplace(&inst, id);
    return id;
}

std::uint32_t SpirvValueEmitContext::Define(const IrValue& inst, std::uint32_t value) {
    if (const auto* found = definitions.Find(&inst)) {
        if (*found != value) {
            state.module.AddFunction(spv::OpCopyObject, TypeId(state, inst.Type()), *found, value);
        }
        return *found;
    }
    definitions.Emplace(&inst, value);
    return value;
}

std::uint32_t SpirvValueEmitContext::ResourceIndex(const IrValue* value, IrOpcode opcode) {
    const IrValue* resolved = value != nullptr ? value->Resolve() : nullptr;
    if (resolved == nullptr || resolved->Opcode() != opcode) {
        Fail("typed resource handle has the wrong producer");
    }
    return resolved->Flags<std::uint32_t>();
}

const IrValue* SpirvValueEmitContext::ImageAddress(const IrValue* value) {
    const IrValue* resolved = value != nullptr ? value->Resolve() : nullptr;
    if (resolved == nullptr || resolved->Opcode() != IrOpcode::MakeImageAddress) {
        Fail("typed image address was not constructed by MakeImageAddress");
    }
    return resolved;
}

const MemoryInfo& SpirvValueEmitContext::Memory(const IrValue& inst) const {
    return state.program.Resources().memoryInfo.at(inst.Flags<MemoryFlags>().index);
}

const ExportInfo& SpirvValueEmitContext::Export(const IrValue& inst) const {
    return state.program.Metadata().exportInfo.at(inst.Flags<ExportFlags>().index);
}

std::uint32_t SpirvValueEmitContext::Label(const IrBlock* block) const {
    return state.labels.at(block);
}

[[noreturn]] void SpirvValueEmitContext::Fail(const char* reason) const {
    FailProgram(state.program, reason);
}

[[noreturn]] void SpirvValueEmitContext::Fail(const IrValue& inst, const char* reason) const {
    throw std::runtime_error(FailureText(state.program) + " opcode=" + std::string(IrOpcodeName(inst.Opcode())) + " reason=" + reason);
}

std::vector<std::uint32_t> SpirvEmitter::Emit(const IrProgram& program, const CompiledBindingLayout& bindings, const SpirvTargetOptions& target) const {
    return Emit(program, ShaderStageInputInfo {}, bindings, target);
}

std::vector<std::uint32_t> SpirvEmitter::Emit(const IrProgram& program, const ShaderStageInputInfo& inputInfo, const CompiledBindingLayout& bindings, const SpirvTargetOptions& target, SpirvEmitInfo* info) const {
    if (program.Resources().stage != IrShaderStage::Compute && program.Resources().stage != IrShaderStage::Vertex && program.Resources().stage != IrShaderStage::Pixel && program.Resources().stage != IrShaderStage::Mesh && program.Resources().stage != IrShaderStage::Local && program.Resources().stage != IrShaderStage::TessellationControl && program.Resources().stage != IrShaderStage::TessellationEvaluation) {
        FailProgram(program, "binary SPIR-V emitter received an unsupported shader stage");
    }
    if (!program.Resources().srtPlanComplete || !program.Resources().resourceTrackingComplete || !program.Metadata().shaderInfoComplete || !program.Metadata().bindingLayoutComplete) {
        FailProgram(program, "SPIR-V emitter requires a fully planned native shader program");
    }
    ValidateProgram(program, true);
    ValidateBdaTarget(program, target);
    SpirvEmitterState state(program, inputInfo);
    state.module.RequireVersion(target.spirvVersion);
    state.spirvVersion = target.spirvVersion;
    state.supportedCapabilities = target.supportedCapabilities;
    state.supportedExtensions = target.supportedExtensions;
    state.nonConstantImageOffsets = target.nonConstantImageOffsets;
    state.shaderImageMinLod = target.shaderImageMinLod;
    state.narrowSubgroupClock = target.narrowSubgroupClock;
    state.float64DenormPreserve = target.float64DenormPreserve;
    state.depthRangeRemap = target.depthRangeRemap;
    state.registrationModules = target.registrationModules;
    state.fragmentDescriptorSet = target.fragmentDescriptorSet;
    state.meshBarycentricPixel = target.meshBarycentricPixel;
    state.meshBarycentricVertex = target.meshBarycentricVertex;
    state.barycentricSmoothLocation = target.barycentricSmoothLocation;
    state.barycentricLinearLocation = target.barycentricLinearLocation;
    state.barycentricPositionsLocation = target.barycentricPositionsLocation;
    state.meshExportedLocations = target.meshExportedLocations;
    state.meshPerVertexLocations = target.meshPerVertexLocations;
    state.float16DenormPreserve = target.float16DenormPreserve;
    state.robustBufferAccess2 = target.robustBufferAccess2;
    state.exactRobustLoads = target.robustBufferAccess2 && target.exactRobustLoads;
    state.float32FlushToZero = target.float32FlushToZero;
    state.waveLdsMemoryBarriers = target.waveLdsMemoryBarriers;
    state.float32DenormPreserve = target.float32DenormPreserve;
    state.fusedExactArithmetic = target.fusedExactArithmetic;
    state.deviceScopeLdsMemoryBarriers = target.deviceScopeLdsMemoryBarriers;
    state.ldsLockFences = target.ldsLockFences;
    state.deviceAtomicWorkgroupMemoryBarriers = target.deviceAtomicWorkgroupMemoryBarriers;
    state.float16WidenNans = target.float16WidenNans;
    state.float16NarrowNans = target.float16NarrowNans;
    state.hostSubgroupSize = target.subgroupSize;
    state.windowSelectsRequested = target.windowSelects;
    if (target.largePixelFunctionLdsBuffer && program.Resources().stage == IrShaderStage::Pixel && state.requirements.functionLds && state.requirements.functionLdsDwords > target.pixelFunctionStorageDwords) {
        state.pixelFunctionLdsBuffer = true;
        state.requirements.subgroupLocalInvocationId = true;
        state.requirements.subgroupBallot = true;
    }
    if (state.requirements.ldsLock && LdsInDeviceMemory(state) && std::find(target.supportedCapabilities.begin(), target.supportedCapabilities.end(), static_cast<std::uint32_t>(spv::CapabilityInt64Atomics)) != target.supportedCapabilities.end()) {
        state.requirements.ldsLock = false;
        state.requirements.ldsBufferInt64Atomics = true;
    }
    const bool int64Atomics = std::ranges::find(state.supportedCapabilities, static_cast<std::uint32_t>(spv::CapabilityInt64Atomics)) != state.supportedCapabilities.end();
    if (!int64Atomics && state.requirements.bufferInt64Atomics && !state.requirements.bufferInt64AtomicsExact) {
        state.requirements.bufferInt64Atomics = false;
        state.requirements.bufferInt64AtomicsSplit = true;
    }
    state.requirements.bufferAtomicLocks = state.requirements.bufferInt64Atomics && !int64Atomics;
    state.requirements.bufferU64View = (state.requirements.bufferInt64Atomics && !state.requirements.bufferAtomicLocks) || (state.requirements.coherentBufferPairs && int64Atomics);
    state.requirements.imageAtomicLocks = state.requirements.imageInt64Atomics && std::ranges::find(state.supportedCapabilities, static_cast<std::uint32_t>(spv::CapabilityInt64ImageEXT)) == state.supportedCapabilities.end();
    state.requirements.narrowImageAtomicLocks = std::ranges::any_of(program.Info().images, [](const ImageResource& image) { return image.narrowAtomicCompatible; });
    state.requirements.gdsAtomicLocks = state.requirements.gdsAtomics && !int64Atomics;
    if (state.requirements.imageAtomicLocks || state.requirements.bufferAtomicLocks || state.requirements.narrowImageAtomicLocks || state.requirements.gdsAtomicLocks) state.requirements.subgroupBallot = true;
    state.bindlessImages = target.bindlessImages && ResourceMaterializer::UsesBindlessImages(program.Info(), program.Resources().stage);
    const auto supports = [&](spv::Capability capability) { return std::ranges::find(target.supportedCapabilities, static_cast<std::uint32_t>(capability)) != target.supportedCapabilities.end(); };
    state.bindlessWaveUniform = state.bindlessImages && program.Resources().stage == IrShaderStage::Compute && !HostSubgroupSingleLane(state) && supports(spv::CapabilityGroupNonUniformBallot);
    state.bindlessQuadUniform = state.bindlessImages && program.Resources().stage == IrShaderStage::Pixel && !HostSubgroupSingleLane(state) && supports(spv::CapabilityGroupNonUniformQuad) && supports(spv::CapabilityGroupNonUniformBallot);
    if (state.bindlessQuadUniform) {
        state.requirements.subgroupBallot = true;
        state.requirements.subgroupLocalInvocationId = true;
    }
    if (HostSubgroupSingleLane(state)) {
        state.requirements.subgroupBallot = false;
        state.requirements.subgroupShuffle = false;
        state.requirements.subgroupLocalInvocationId = false;
    }
    state.splitSubgroup = program.WaveSize() == 32u && target.subgroupSize > 32u;
    if (state.splitSubgroup && (state.requirements.subgroupBallot || state.requirements.subgroupShuffle)) state.requirements.subgroupLocalInvocationId = true;
    const auto* workgroup = ShaderWorkgroupInputFor(state);
    const bool halfHost = workgroup != nullptr && program.WaveSize() == 64u && workgroup->hostSubgroupSize == 32u;
    state.splitWaves = halfHost && target.spannedWaves && target.splitWaveGroups && !state.requirements.computeDerivatives ? SplitWaveCount(state, *workgroup) : 1u;
    const bool computeSpanned = halfHost && target.spannedWaves && program.Resources().stage == IrShaderStage::Compute && !state.requirements.computeDerivatives && (std::max(workgroup->threadsNum[0], 1u) * std::max(workgroup->threadsNum[1], 1u) * std::max(workgroup->threadsNum[2], 1u) == 64u || state.splitWaves > 1u);
    const bool meshSpanned = halfHost && MeshSpannedWaveEligible(state, *workgroup, target);
    state.spannedWave = computeSpanned || meshSpanned;
    state.laneCount = halfHost && !state.spannedWave ? 2u : 1u;
    state.spannedAnySubgroup = state.spannedWave && target.spannedAnySubgroup;
    state.spannedShuffleThroughMemory = state.spannedWave && target.spannedShuffleThroughMemory;
    const auto workgroupThreads = workgroup != nullptr ? [&] {
        const auto size = WorkgroupLocalSize(state, *workgroup);
        return size[0] * size[1] * size[2];
    }() : 0u;
    state.spannedWavesPerGroup = state.spannedWave ? std::max(1u, workgroupThreads / 64u) : 1u;
    const bool faults = program.Info().usesDma || program.Info().usesFaultBuffer;
    state.narrowReadFirstLaneExchange = target.narrowReadFirstLaneExchange && state.requirements.readFirstLane && !faults &&
        program.Resources().stage == IrShaderStage::Compute && (program.WaveSize() == 32u || program.WaveSize() == 64u) &&
        target.subgroupSize > 0u && target.subgroupSize < 32u && workgroupThreads > target.subgroupSize;
    state.narrowWave = program.Resources().stage == IrShaderStage::Compute && workgroup != nullptr && !state.spannedWave && state.laneCount == 1u && !state.requirements.computeDerivatives && !HostSubgroupSingleLane(state) && state.hostSubgroupSize < program.WaveSize() && (!state.requirements.readFirstLane || state.narrowReadFirstLaneExchange);
    if (state.narrowWave) state.requirements.subgroupLocalInvocationId = true;
    state.narrowWaveExchange = state.narrowWave && target.narrowWaveExchange && !faults && workgroupThreads > state.hostSubgroupSize && workgroupThreads <= program.WaveSize();
    state.bdaSpanReadInline = state.laneCount == 2u && target.twoLaneSpanReadInline;
    state.allowBdaLookupUnroll = target.allowBdaLookupUnroll;
    if (state.spannedWave) {
        state.requirements.subgroupLocalInvocationId = true;
        state.requirements.subgroupBallot = true;
        state.requirements.subgroupShuffle = true;
    }
    if (state.laneCount == 2u) state.sharedLaneValues = WaveUniformValues(program);
    if (program.Resources().stage == IrShaderStage::Compute && workgroup != nullptr) {
        // The key comes from a subgroup ballot (ReadFirstLane), so the slot is uniform over the
        // workgroup only when the workgroup is one wave held by one host subgroup; a wave64 program
        // kept at one lane per invocation spans two subgroups (see WaveLdsScope).
        const auto threads = std::max(workgroup->threadsNum[0], 1u) * std::max(workgroup->threadsNum[1], 1u) * std::max(workgroup->threadsNum[2], 1u);
        const bool oneSubgroup = state.laneCount == 2u || state.spannedWave || (program.WaveSize() == workgroup->hostSubgroupSize && workgroup->hostSubgroupSize <= 32u);
        state.tableIndexNonUniform = threads > program.WaveSize() || !oneSubgroup;
    }
    state.waveLdsScope = WaveLdsScope(program, workgroup, state.laneCount, state.spannedWave);
    if (const char* guard = std::getenv("APS5_LOOP_GUARD")) state.loopGuardLimit = static_cast<std::uint32_t>(std::strtoul(guard, nullptr, 0));
    // Stopped invocations would leave the wave LDS barriers incomplete.
    state.bdaStopsInvocations = state.waveLdsScope == 0 && !state.narrowReadFirstLaneExchange && !state.narrowWaveExchange && BdaInvocationsMayStop(program) && program.Resources().stage != IrShaderStage::Mesh;
    state.meshWindowBuffer = target.meshWindowBuffer && program.Resources().stage == IrShaderStage::Mesh && program.Metadata().vectorWindowSize != 0u && state.laneCount * MeshWindowInvocations(state) * program.Metadata().vectorWindowSize <= MeshWindowSlotDwords;
    if (target.meshInlineFunctions && program.Resources().stage == IrShaderStage::Mesh) state.module.InlineFunctions();
    state.splitState = program.Metadata().splitState && program.Resources().stage == IrShaderStage::Compute;
    if (state.splitState && state.loopGuardLimit == 0) state.loopGuardLimit = SplitLoopGuardLimit;
    const bool waveOperations = state.laneCount != 1u || state.requirements.subgroupBallot || state.requirements.subgroupShuffle;
    const bool barrierCompute = !state.bdaStopsInvocations && program.Resources().stage == IrShaderStage::Compute;
    state.bdaFaultMasksWrites = faults && (barrierCompute || (state.bdaStopsInvocations && (waveOperations || state.spannedWave) && program.Resources().stage != IrShaderStage::Pixel));
    if (program.Resources().stage == IrShaderStage::Compute && workgroup != nullptr && !state.spannedWave) {
        const auto threads = std::max(workgroup->threadsNum[0], 1u) * std::max(workgroup->threadsNum[1], 1u) * std::max(workgroup->threadsNum[2], 1u);
        state.endedWavesStay = threads > program.WaveSize() && EndedWavesMayStay(program);
    }
    if (state.endedWavesStay) {
        state.endedWaveVariable = state.module.DefineInitializedGlobalVariable(TypePointer(state, spv::StorageClassPrivate, TypeBool(state)), spv::StorageClassPrivate, ConstantBool(state, false));
        state.module.AddName(state.endedWaveVariable, "ended_wave");
    }
    EmitModuleHeader(state, bindings);
    EmitProgram(state);
    state.module.EmitEntryPoint(ExecutionModelForStage(state.program.Resources().stage), state.mainFunc, "main", state.interfaceVariables);
    std::vector<std::uint32_t> outlined;
    state.module.ApplyFunctionReplacements();
    for (const auto& [body, region] : state.outlinedRegions) {
        if (region.function != 0u) outlined.push_back(region.function);
    }
    state.module.AllowInliningSingleCalls(outlined);
    auto words = state.module.Finalize();
    if (info != nullptr) info->keptPastUnreachable.clear();
    if (state.spannedWave) {
        static const bool snapshotLoads = SpannedSnapshotLoadsEnabled(std::getenv("APS5_NO_SPANNED_SNAPSHOT_LOADS"));
        const std::uint32_t snapshotVariables[] = {state.flattenedSrtVariable};
        const auto snapshots = snapshotLoads && state.flattenedSrtVariable != 0u ? std::span<const std::uint32_t>(snapshotVariables) : std::span<const std::uint32_t>();
        if (auto reason = SpannedBarrierInDivergentFlow(words, snapshots, !target.spannedUnreachableStays, outlined)) throw SpannedWaveUnsupported(*reason);
        if (target.spannedUnreachableStays) {
            if (auto exits = SpannedBarrierInDivergentFlow(words, snapshots, true, outlined)) {
                if (target.spannedUnreachableVerify) {
                    if (auto stray = SpannedUnreachableOutsideSpecializedSwitch(words)) throw std::runtime_error("APS5_VERIFY_SPANNED_UNREACHABLE_STAYS: a spanned wave kept past an OpUnreachable, but " + *stray);
                }
                if (info != nullptr) info->keptPastUnreachable = *exits;
            }
        }
    } else if (state.usedNarrowWaveExchange) {
        if (auto reason = SpannedBarrierInDivergentFlow(words, {}, true, outlined)) throw NarrowWaveExchangeUnsupported(*reason);
    } else if (state.usedNarrowReadFirstLaneExchange) {
        if (auto reason = SpannedBarrierInDivergentFlow(words)) throw NarrowReadFirstLaneUnsupported(*reason);
    }
    if (state.splitWaves > 1u && state.numWorkgroupsVariable != 0u) throw SpannedWaveUnsupported(std::string("a workgroup split into its waves reads the number of workgroups, which the split changes"));
    if (info != nullptr) {
        info->fullSubgroups = state.spannedWave;
        info->groupMultiplier = state.splitWaves;
        info->windowSelects = state.vectorWindowSelects;
        info->functionLdsBuffer = state.pixelFunctionLdsBuffer;
        info->meshWindowBuffer = state.meshWindowBuffer;
        info->splitStateLanes = state.splitState ? state.laneCount * MeshWindowInvocations(state) : 0u;
        info->scratchPoolSlotDwords = ScratchPoolActive(state) ? ScratchPoolSlotDwords(state) : 0u;
        info->anySubgroupSize = state.spannedAnySubgroup;
    }
    VerifyScratchPoolReturns(state, words);
    return words;
}

}
