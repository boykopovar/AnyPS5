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

bool LaneOrdersLdsAtomics(const SpirvEmitterState& state) {
    const auto stage = state.program.Resources().stage;
    if (!state.laneOrderedLdsAtomics || state.requirements.ldsLock || (stage != IrShaderStage::Compute && stage != IrShaderStage::Mesh)) return false;
    for (const auto* block : state.program.BlockOrder()) {
        for (const auto* instruction : block->Instructions()) {
            if (SharedAccessOf(instruction->Opcode()) == SharedAccess::Atomic && LaneOrderedLdsAtomic(state, *instruction)) return true;
        }
    }
    return false;
}

std::uint32_t SplitWaveCount(const SpirvEmitterState& state, const ShaderWorkgroupInputInfo& workgroup) {
    const auto& program = state.program;
    if (program.Resources().stage != IrShaderStage::Compute || program.Metadata().splitState || state.inputInfo.compute == nullptr || state.inputInfo.compute->partialGroups) return 1u;
    const auto threads = std::max(workgroup.threadsNum[0], 1u) * std::max(workgroup.threadsNum[1], 1u) * std::max(workgroup.threadsNum[2], 1u);
    if (threads <= 64u || threads % 64u != 0u) return 1u;
    if (program.Info().sharedMemoryBytes != 0u || program.Info().scratchDwords != 0u) return 1u;
    const auto& requirements = state.requirements;
    if (requirements.functionLds || requirements.ldsLock || requirements.ldsBufferInt64Atomics || requirements.ldsSharedInt64Atomics || requirements.functionScratch || requirements.gdsInt64Atomics || requirements.sharedInt64Atomics || (requirements.orderedLdsLanes && OrderedLdsLanesActive(state))) return 1u;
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
std::uint32_t WaveLdsScope(const IrProgram& program, const ShaderWorkgroupInputInfo* workgroup, std::uint32_t hostSubgroupSize, std::uint32_t laneCount, bool spannedWave) {
    if (program.Resources().stage != IrShaderStage::Compute || workgroup == nullptr) return 0;
    bool writes = false;
    for (const auto* block : program.BlockOrder()) {
        for (const auto* instruction : block->Instructions()) {
            const auto access = SharedAccessOf(instruction->Opcode());
            writes |= access != SharedAccess::None && access != SharedAccess::Read;
        }
    }
    if (!writes) return 0;
    const auto threads = std::max(workgroup->threadsNum[0], 1u) * std::max(workgroup->threadsNum[1], 1u) * std::max(workgroup->threadsNum[2], 1u);
    // A single-wave workgroup gets workgroup-scope barriers: on NVIDIA a subgroup-scope
    // OpControlBarrier did not make one lane's LDS writes visible to the others (Bink's decode
    // shaders read half their block as zeros), while the workgroup scope does. Debug aid:
    // APS5_WAVE_LDS_SUBGROUP=1 restores the subgroup scope for comparison.
    static const bool preferSubgroup = std::getenv("APS5_WAVE_LDS_SUBGROUP") != nullptr;
    if (!preferSubgroup && threads <= program.WaveSize()) return spv::ScopeWorkgroup;
    if (laneCount == 2u || program.WaveSize() <= hostSubgroupSize) return spv::ScopeSubgroup;
    if (spannedWave) return spv::ScopeWorkgroup;
    return threads <= program.WaveSize() ? spv::ScopeWorkgroup : 0u;
}

bool WaitsForWaveStores(const IrProgram& program) {
    bool reads = false;
    bool writes = false;
    bool waits = false;
    for (const auto* block : program.BlockOrder()) {
        for (const auto* instruction : block->Instructions()) {
            const auto opcode = instruction->Opcode();
            const auto buffer = BufferAccessOf(opcode);
            const auto address = AddressOpcodeInfoOf(opcode).access;
            const auto image = ImageOpcodeInfoOf(opcode).access;
            reads |= buffer == BufferAccess::Read || address == AddressAccess::Read || image == ImageAccess::Read;
            writes |= buffer == BufferAccess::Write || buffer == BufferAccess::Atomic || address == AddressAccess::Write || address == AddressAccess::Atomic || image == ImageAccess::Write || image == ImageAccess::Atomic;
            waits |= opcode == IrOpcode::Waitcnt && instruction->Flags<WaitcntFlags>().stores;
        }
    }
    return reads && writes && waits;
}

bool ReleasesStoresWithAtomics(const IrProgram& program) {
    bool stores = false;
    bool atomics = false;
    bool waits = false;
    for (const auto* block : program.BlockOrder()) {
        for (const auto* instruction : block->Instructions()) {
            const auto opcode = instruction->Opcode();
            const auto buffer = BufferAccessOf(opcode);
            const auto address = AddressOpcodeInfoOf(opcode).access;
            const auto image = ImageOpcodeInfoOf(opcode).access;
            stores |= buffer == BufferAccess::Write || address == AddressAccess::Write || image == ImageAccess::Write;
            atomics |= buffer == BufferAccess::Atomic || address == AddressAccess::Atomic || image == ImageAccess::Atomic;
            waits |= opcode == IrOpcode::Waitcnt && instruction->Flags<WaitcntFlags>().stores;
        }
    }
    return stores && atomics && waits;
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

static bool ReadsLaneWithoutSubgroupOperation(std::span<const std::uint32_t> words) {
    bool lane = false;
    for (std::size_t cursor = 5; cursor < words.size(); cursor += words[cursor] >> 16u) {
        const auto op = words[cursor] & 0xffffu;
        if (op >= spv::OpGroupNonUniformElect && op <= spv::OpGroupNonUniformQuadSwap) return false;
        lane = lane || (op == spv::OpDecorate && words[cursor + 2u] == spv::DecorationBuiltIn && words[cursor + 3u] == spv::BuiltInSubgroupLocalInvocationId);
    }
    return lane;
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
    state.texelOffsetLimits = target.texelOffsetLimits;
    state.shaderImageMinLod = target.shaderImageMinLod;
    state.narrowSubgroupClock = target.narrowSubgroupClock;
    state.float64DenormPreserve = target.float64DenormPreserve;
    state.depthRangeRemap = target.depthRangeRemap;
    state.registrationModules = target.registrationModules;
    state.runtimeImageHeaps = target.registrationModules || (program.Resources().stage == IrShaderStage::Compute && program.Metadata().bindings.runtimeImageCount != 0u);
    state.fragmentDescriptorSet = target.fragmentDescriptorSet;
    state.meshBarycentricPixel = target.meshBarycentricPixel;
    state.meshBarycentricVertex = target.meshBarycentricVertex;
    state.barycentricSmoothLocation = target.barycentricSmoothLocation;
    state.barycentricLinearLocation = target.barycentricLinearLocation;
    state.barycentricPositionsLocation = target.barycentricPositionsLocation;
    state.meshExportedLocations = target.meshExportedLocations;
    state.meshLayerLocation = target.meshLayerLocation;
    state.meshPerVertexLocations = target.meshPerVertexLocations;
    state.float16DenormPreserve = target.float16DenormPreserve;
    state.coupledF16F64Denorms = target.coupledF16F64Denorms;
    state.robustBufferAccess2 = target.robustBufferAccess2;
    state.exactRobustLoads = target.robustBufferAccess2 && target.exactRobustLoads;
    state.float32FlushToZero = target.float32FlushToZero;
    state.waveLdsMemoryBarriers = target.waveLdsMemoryBarriers;
    state.float32DenormPreserve = target.float32DenormPreserve;
    state.fusedExactArithmetic = target.fusedExactArithmetic;
    state.fmaFloat16 = target.fmaFloat16;
    state.fmaFloat32 = target.fmaFloat32;
    state.deviceScopeLdsMemoryBarriers = target.deviceScopeLdsMemoryBarriers;
    state.ldsLockFences = target.ldsLockFences;
    state.laneOrderedLdsAtomics = target.laneOrderedLdsAtomics;
    state.deviceAtomicWorkgroupMemoryBarriers = target.deviceAtomicWorkgroupMemoryBarriers;
    state.coherentLoopLoadBarriers = target.coherentLoopLoadBarriers;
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
    if (state.requirements.ldsLock && program.Resources().stage == IrShaderStage::Compute && !LdsInDeviceMemory(state) && target.sharedInt64Atomics && target.spirvVersion >= 0x00010400u && state.inputInfo.compute != nullptr && LdsDwordCount(state) >= 2u) {
        state.requirements.ldsLock = false;
        state.requirements.ldsSharedInt64Atomics = true;
        state.nextWorkgroupOffset = LdsDwordCount(state) * 4u;
    }
    if (LaneOrdersLdsAtomics(state)) {
        state.requirements.subgroupBallot = true;
        state.requirements.subgroupShuffle = true;
        state.requirements.subgroupLocalInvocationId = true;
    }
    const bool int64Atomics = std::ranges::find(state.supportedCapabilities, static_cast<std::uint32_t>(spv::CapabilityInt64Atomics)) != state.supportedCapabilities.end();
    if (program.Metadata().scalarMemoryAtomics64 && !int64Atomics) {
        FailProgram(program, "64-bit scalar memory atomics require shaderBufferInt64Atomics");
    }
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
    const auto& shader = program.Info();
    state.reuseBindlessProbes = state.bindlessImages && !shader.bdaWrites &&
        std::ranges::none_of(shader.buffers, [](const auto& buffer) { return buffer.written || buffer.atomic; }) &&
        std::ranges::none_of(shader.images, [](const auto& image) { return image.written || image.atomic; });
    const auto supports = [&](spv::Capability capability) { return std::ranges::find(target.supportedCapabilities, static_cast<std::uint32_t>(capability)) != target.supportedCapabilities.end(); };
    state.bindlessQuadUniform = state.bindlessImages && target.bindlessFragmentSubgroups && program.Resources().stage == IrShaderStage::Pixel && !HostSubgroupSingleLane(state) && supports(spv::CapabilityGroupNonUniformQuad) && supports(spv::CapabilityGroupNonUniformBallot);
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
    const auto spannedThreads = workgroup != nullptr ? std::max(workgroup->threadsNum[0], 1u) * std::max(workgroup->threadsNum[1], 1u) * std::max(workgroup->threadsNum[2], 1u) : 0u;
    const auto spannedWorkgroupBytes = workgroup != nullptr ? static_cast<std::uint64_t>(workgroup->ldsSizeDwords) * 4u + 8u + static_cast<std::uint64_t>(spannedThreads) * 4u + (spannedThreads / 64u) * 16u : 0u;
    const bool spannedLdsFits = spannedThreads == 64u || state.splitWaves > 1u || (spannedThreads <= target.maxWorkgroupInvocations && spannedThreads <= target.maxWorkgroupSize[0] && spannedWorkgroupBytes <= target.maxWorkgroupSharedMemoryBytes);
    state.spannedWave = halfHost && target.spannedWaves && program.Resources().stage == IrShaderStage::Compute && !state.requirements.computeDerivatives &&
        (state.splitWaves > 1u || (spannedThreads >= 64u && (spannedThreads % 64u) == 0u && spannedThreads <= 1024u && spannedLdsFits));
    state.laneCount = halfHost && !state.spannedWave ? 2u : 1u;
    state.wholeWaveWorkgroup = program.Metadata().wholeWaveWorkgroup && state.laneCount == 1u && !state.spannedWave;
    state.spannedAnySubgroup = state.spannedWave && target.spannedAnySubgroup;
    state.spannedShuffleThroughMemory = state.spannedWave && target.spannedShuffleThroughMemory;
    const auto workgroupThreads = workgroup != nullptr ? [&] {
        const auto size = WorkgroupLocalSize(state, *workgroup);
        return size[0] * size[1] * size[2];
    }() : 0u;
    const bool faults = program.Info().usesDma || program.Info().usesFaultBuffer;
    const bool meshStage = program.Resources().stage == IrShaderStage::Mesh;
    const bool workgroupStage = meshStage || program.Resources().stage == IrShaderStage::Compute;
    state.narrowReadFirstLaneExchange = target.narrowReadFirstLaneExchange && state.requirements.readFirstLane &&
        workgroupStage && (program.WaveSize() == 32u || program.WaveSize() == 64u) &&
        target.subgroupSize > 0u && target.subgroupSize < 32u && workgroupThreads > target.subgroupSize;
    state.narrowWave = workgroupStage && workgroup != nullptr && !state.spannedWave && state.laneCount == 1u && !HostSubgroupSingleLane(state) && state.hostSubgroupSize < program.WaveSize() && (!state.requirements.readFirstLane || state.narrowReadFirstLaneExchange);
    if (program.Metadata().scalarMemoryAtomics && !state.spannedWave && !state.narrowWave) {
        std::uint32_t guestLanes = program.WaveSize();
        if (program.Resources().stage == IrShaderStage::Compute && workgroup != nullptr) {
            const auto threads = std::max(workgroup->threadsNum[0], 1u) * std::max(workgroup->threadsNum[1], 1u) * std::max(workgroup->threadsNum[2], 1u);
            guestLanes = std::min(guestLanes, threads);
        }
        if (guestLanes > state.hostSubgroupSize * state.laneCount) {
            FailProgram(program, "scalar memory atomics cannot elect one invocation across this guest wave");
        }
    }
    if (state.narrowWave) state.requirements.subgroupLocalInvocationId = true;
    state.narrowWaveExchange = state.narrowWave && target.narrowWaveExchange && (meshStage || (!faults && workgroupThreads <= program.WaveSize())) && workgroupThreads > state.hostSubgroupSize;
    state.bdaSpanReadInline = state.laneCount == 2u && target.twoLaneSpanReadInline;
    state.laneReadShuffle = target.laneReadShuffle;
    state.allowBdaLookupUnroll = target.allowBdaLookupUnroll;
    state.inlineNanRepairs = target.inlineNanRepairs;
    state.float16FusedFma = target.float16FusedFma;
    if (state.spannedWave) {
        state.requirements.subgroupLocalInvocationId = true;
        state.requirements.subgroupBallot = true;
        state.requirements.subgroupShuffle = true;
    }
    state.laneFromInvocationIndex = target.laneFromInvocationIndex;
    if (state.laneFromInvocationIndex) state.requirements.subgroupLocalInvocationId = false;
    if (state.laneCount == 2u) state.sharedLaneValues = WaveUniformValues(program);
    if (program.Resources().stage == IrShaderStage::Compute && workgroup != nullptr) {
        // The key comes from a subgroup ballot (ReadFirstLane), so the slot is uniform over the
        // workgroup only when the workgroup is one wave held by one host subgroup; a wave64 program
        // kept at one lane per invocation spans two subgroups (see WaveLdsScope).
        const auto threads = std::max(workgroup->threadsNum[0], 1u) * std::max(workgroup->threadsNum[1], 1u) * std::max(workgroup->threadsNum[2], 1u);
        const bool oneSubgroup = state.laneCount == 2u || state.spannedWave || (program.WaveSize() == workgroup->hostSubgroupSize && workgroup->hostSubgroupSize <= 32u);
        state.tableIndexNonUniform = threads > program.WaveSize() || !oneSubgroup;
    }
    if (std::ranges::any_of(program.Resources().descriptorSources, [](const DescriptorSource& source) { return source.tableColumn.has_value() && source.tableColumn->laneKey; })) state.tableIndexNonUniform = true;
    state.waveLdsScope = WaveLdsScope(program, workgroup, state.hostSubgroupSize, state.laneCount, state.spannedWave);
    if (state.requirements.orderedWriteExchange && OrderedWriteExchangeActive(state)) {
        state.requirements.subgroupBallot = true;
        state.requirements.subgroupShuffle = true;
        state.requirements.subgroupLocalInvocationId = true;
    }
    state.waveStoreBarriers = state.spannedWave && (state.splitWaves > 1u || spannedThreads == 64u) && WaitsForWaveStores(program);
    state.atomicReleaseFences = !state.waveStoreBarriers && ReleasesStoresWithAtomics(program);
    if (const char* guard = std::getenv("APS5_LOOP_GUARD")) state.loopGuardLimit = static_cast<std::uint32_t>(std::strtoul(guard, nullptr, 0));
    // Stopped invocations would leave the wave LDS barriers incomplete.
    state.bdaStopsInvocations = state.waveLdsScope == 0 && !state.waveStoreBarriers && !state.narrowReadFirstLaneExchange && !state.narrowWaveExchange && !(state.requirements.orderedLdsLanes && OrderedLdsLanesActive(state)) && BdaInvocationsMayStop(program) && program.Resources().stage != IrShaderStage::Mesh;
    state.meshWindowBuffer = target.meshWindowBuffer && program.Resources().stage == IrShaderStage::Mesh && program.Metadata().vectorWindowSize != 0u && state.laneCount * MeshWindowInvocations(state) * program.Metadata().vectorWindowSize <= MeshWindowSlotDwords;
    if (target.meshInlineFunctions && program.Resources().stage == IrShaderStage::Mesh) state.module.InlineFunctions();
    state.splitState = program.Metadata().splitState && program.Resources().stage == IrShaderStage::Compute;
    static const bool separateReadSites = std::getenv("APS5_NO_SPLIT_READ_SHARING") != nullptr;
    state.sharesReadSites = state.splitState && !separateReadSites;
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
    if (program.Resources().stage == IrShaderStage::Compute && !target.laneFromInvocationIndex && std::has_single_bit(state.hostSubgroupSize) && ReadsLaneWithoutSubgroupOperation(words)) {
        auto indexed = target;
        indexed.laneFromInvocationIndex = true;
        return Emit(program, inputInfo, bindings, indexed, info);
    }
    if (info != nullptr) info->keptPastUnreachable.clear();
    static const bool snapshotLoads = SpannedSnapshotLoadsEnabled(std::getenv("APS5_NO_SPANNED_SNAPSHOT_LOADS"));
    const std::uint32_t snapshotVariables[] = {state.flattenedSrtVariable};
    const auto snapshots = snapshotLoads && state.flattenedSrtVariable != 0u ? std::span<const std::uint32_t>(snapshotVariables) : std::span<const std::uint32_t>();
    if (state.spannedWave) {
        const bool safeUnreachable = target.spannedUnreachableStays || !SpannedUnreachableOutsideSpecializedSwitch(words).has_value();
        if (auto reason = SpannedBarrierInDivergentFlow(words, snapshots, !safeUnreachable, outlined)) throw SpannedWaveUnsupported(*reason);
        if (target.spannedUnreachableStays) {
            if (auto exits = SpannedBarrierInDivergentFlow(words, snapshots, true, outlined)) {
                if (target.spannedUnreachableVerify) {
                    if (auto stray = SpannedUnreachableOutsideSpecializedSwitch(words)) throw std::runtime_error("APS5_VERIFY_SPANNED_UNREACHABLE_STAYS: a spanned wave kept past an OpUnreachable, but " + *stray);
                }
                if (info != nullptr) info->keptPastUnreachable = *exits;
            }
        }
    } else {
        if (state.laneOrderRounds && !state.narrowWave) {
            if (auto reason = SubgroupBarrierInDivergentFlow(words, state.waveLdsScope, snapshots, outlined)) throw LaneOrderedLdsAtomicsUnsupported(*reason);
        }
        if (state.usedNarrowWaveExchange) {
            if (auto reason = SpannedBarrierInDivergentFlow(words, {}, true, outlined)) throw NarrowWaveExchangeUnsupported(*reason);
        } else if (state.usedNarrowReadFirstLaneExchange) {
            if (auto reason = SpannedBarrierInDivergentFlow(words)) throw NarrowReadFirstLaneUnsupported(*reason);
        }
    }
    if (meshStage && state.workgroupArrayBytes != 0u) {
        const auto slots = (state.meshWindowSlotVariable != 0u ? 1u : 0u) + (state.scratchPoolSlotVariable != 0u ? 1u : 0u);
        const auto besideBytes = state.meshWorkgroupBytes + 4ull * ((state.ldsVariable != 0u ? LdsStorageDwords(state) : 0u) + slots);
        if (besideBytes + state.workgroupArrayBytes > target.maxWorkgroupSharedMemoryBytes) {
            const auto reason = "a mesh workgroup needs " + std::to_string(state.workgroupArrayBytes) + " bytes to exchange lanes beside " + std::to_string(besideBytes) + " bytes for its outputs and LDS, more than the " + std::to_string(target.maxWorkgroupSharedMemoryBytes) + " bytes of shared memory the device has";
            FailProgram(program, reason.c_str());
        }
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
        info->orderedAppend = state.requirements.orderedAppend;
        info->anySubgroupSize = state.spannedAnySubgroup;
        info->meshLayerLocation = state.meshLayerVariable != 0u ? state.meshLayerLocation : 0xffffffffu;
    }
    VerifyScratchPoolReturns(state, words);
    return words;
}

}
