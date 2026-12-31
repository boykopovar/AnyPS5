#include "Translation/InstructionTranslator.hpp"
#include "Recompiler.hpp"
#include "Translation/TranslationContext.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ShaderRecompiler {

namespace {

bool UsesTessellationLanes(ShaderStageKind stage) {
    return stage == ShaderStageKind::Local || stage == ShaderStageKind::TessellationControl || stage == ShaderStageKind::TessellationEvaluation;
}

std::optional<IrOpcode> SpeculationReader(IrOpcode write) {
    switch (write) {
        case IrOpcode::SetRegister: return IrOpcode::GetRegister;
        case IrOpcode::SetThreadBitScalarRegister: return IrOpcode::GetThreadBitScalarRegister;
        case IrOpcode::SetScalarMaskTag: return IrOpcode::GetScalarMaskTag;
        case IrOpcode::SetScalarRegister: return IrOpcode::GetScalarRegister;
        case IrOpcode::SetVectorRegister: return IrOpcode::GetVectorRegister;
        case IrOpcode::SetScc: return IrOpcode::GetScc;
        case IrOpcode::SetExec: return IrOpcode::GetExec;
        case IrOpcode::SetExecLo: return IrOpcode::GetExecLo;
        case IrOpcode::SetExecHi: return IrOpcode::GetExecHi;
        case IrOpcode::SetVcc: return IrOpcode::GetVcc;
        case IrOpcode::SetVccLo: return IrOpcode::GetVccLo;
        case IrOpcode::SetVccHi: return IrOpcode::GetVccHi;
        case IrOpcode::SetM0: return IrOpcode::GetM0;
        default: return std::nullopt;
    }
}

bool WritesSpeculationState(IrOpcode opcode) {
    switch (opcode) {
        case IrOpcode::SetGotoVariable:
        case IrOpcode::SetTessellationAttribute:
        case IrOpcode::SetAttribute:
            return true;
        default:
            return IrOpcodeName(opcode).starts_with("Store") || IrOpcodeName(opcode).starts_with("Image") || IrOpcodeName(opcode).starts_with("Atomic") || IrOpcodeName(opcode).starts_with("Export");
    }
}

std::uint64_t SpeculationKey(const IrValue& write) {
    std::uint64_t key = static_cast<std::uint64_t>(write.Opcode()) << 40u;
    if (write.ArgumentCount() > 1u) {
        const GuestRegister target = write.Argument(0)->Register();
        key |= (static_cast<std::uint64_t>(target.bank) << 32u) | target.index;
    }
    return key;
}

IrShaderStage toIrShaderStage(ShaderStageKind stage) {
    switch (stage) {
    case ShaderStageKind::Unknown:
        return IrShaderStage::Unknown;
    case ShaderStageKind::Vertex:
        return IrShaderStage::Vertex;
    case ShaderStageKind::Pixel:
        return IrShaderStage::Pixel;
    case ShaderStageKind::Fetch:
        return IrShaderStage::Fetch;
    case ShaderStageKind::Compute:
        return IrShaderStage::Compute;
    case ShaderStageKind::Mesh:
        return IrShaderStage::Mesh;
    case ShaderStageKind::Local:
        return IrShaderStage::Local;
    case ShaderStageKind::TessellationControl:
        return IrShaderStage::TessellationControl;
    case ShaderStageKind::TessellationEvaluation:
        return IrShaderStage::TessellationEvaluation;
    case ShaderStageKind::Geometry:
        return IrShaderStage::Geometry;
    }
    throw std::runtime_error("InstructionTranslator::Translate unknown shader stage kind");
}

void validateTranslateOptions(const TranslateOptions& options) {
    if (options.embeddedFetch != nullptr && options.stage != ShaderStageKind::Vertex && options.stage != ShaderStageKind::Local) throw std::runtime_error("embedded vertex fetch requires a vertex or local shader");
    if (options.userDataBaseRegister >= NumScalarRegs || options.userDataCount > NumScalarRegs - options.userDataBaseRegister) {
        throw std::runtime_error("shader user data exceeds the scalar register bank");
    }
    if (options.waveSize != 32u && options.waveSize != 64u) {
        throw std::runtime_error("shader translation requires wave32 or wave64, got " + std::to_string(options.waveSize));
    }
    switch (options.stage) {
    case ShaderStageKind::Vertex:
    case ShaderStageKind::Local:
    case ShaderStageKind::TessellationControl:
    case ShaderStageKind::TessellationEvaluation:
    case ShaderStageKind::Mesh:
        if (options.inputInfo.vertex == nullptr) {
            throw std::runtime_error("vertex shader translation has no vertex input metadata");
        }
        return;
    case ShaderStageKind::Geometry:
        if (options.inputInfo.vertex == nullptr || !options.inputInfo.vertex->geometry.active) {
            throw std::runtime_error("geometry shader translation has no geometry input metadata");
        }
        if (!options.gcnLegacyVertexInputs) {
            throw std::runtime_error("a geometry program outside a GCN guest's ES-GS-VS routing is unsupported");
        }
        return;
    case ShaderStageKind::Pixel:
        if (options.inputInfo.pixel == nullptr) {
            throw std::runtime_error("pixel shader translation has no pixel input metadata");
        }
        return;
    case ShaderStageKind::Compute:
        if (options.inputInfo.compute == nullptr) {
            throw std::runtime_error("compute shader translation has no compute input metadata");
        }
        return;
    case ShaderStageKind::Unknown:
    case ShaderStageKind::Fetch:
        break;
    }
    throw std::runtime_error(
        "shader translation has an unsupported stage: options.stage=" +
        std::to_string(static_cast<int>(options.stage))
    );
}

const ShaderWorkgroupInputInfo* shaderWorkgroupInput(ShaderStageKind stage, const ShaderStageInputInfo& inputInfo) {
    switch (stage) {
    case ShaderStageKind::Compute:
        return inputInfo.compute;
    case ShaderStageKind::Mesh:
        return inputInfo.vertex != nullptr ? &inputInfo.vertex->mesh : nullptr;
    default:
        return nullptr;
    }
}

bool isUnlinkedCall(const ControlFlowGraph& cfg, std::uint32_t programCounter) {
    return std::find(cfg.unlinkedCallProgramCounters.begin(), cfg.unlinkedCallProgramCounters.end(), programCounter) != cfg.unlinkedCallProgramCounters.end();
}

bool isCodeTableLoad(const ControlFlowGraph& cfg, std::uint32_t programCounter) {
    return std::find(cfg.codeTableLoadProgramCounters.begin(), cfg.codeTableLoadProgramCounters.end(), programCounter) != cfg.codeTableLoadProgramCounters.end();
}

void validateLiftedOffsets(const RdnaProgram& decoded, const ControlFlowGraph& cfg, const TranslateOptions& options) {
    constexpr std::uint32_t NullScalarOffset = 0x7du;
    if (options.stage != ShaderStageKind::Compute) throw LiftedOffsetError("only a compute program lifts load offsets");
    if (options.liftedOffsets.size() > LiftedOffsetCapacity) throw LiftedOffsetError("a program lifts more load offsets than " + std::to_string(LiftedOffsetCapacity));
    for (std::size_t index = 0; index < options.liftedOffsets.size(); ++index) {
        const auto programCounter = options.liftedOffsets[index];
        if (index != 0u && programCounter <= options.liftedOffsets[index - 1u]) throw LiftedOffsetError("lifted load offsets are not in ascending order");
        const auto found = std::ranges::find_if(decoded.instructions, [&](const RdnaInstruction& instruction) { return instruction.programCounter == programCounter; });
        const bool load = found != decoded.instructions.end() && found->family == RdnaInstructionFamily::SMEM && (found->op == RdnaOpcode::SBufferLoadDword || found->op == RdnaOpcode::SBufferLoadDwordx2);
        if (!load || ((found->rawWords[1] >> 25u) & 0x7fu) == NullScalarOffset || isCodeTableLoad(cfg, programCounter)) {
            char reason[128];
            std::snprintf(reason, sizeof(reason), "a lifted load offset at pc 0x%x is not an s_buffer_load_dword or _dwordx2 with an SGPR offset", programCounter);
            throw LiftedOffsetError(reason);
        }
    }
}

template<typename TAction>
void forEachExternalFetchLoad(const RdnaInstruction& call, const ShaderVertexInputInfo* input, TAction action) {
    if (input == nullptr || input->resourcesNum <= 0) {
        throw std::runtime_error("s_swappc_b64 fetch-shader call at program counter " + std::to_string(call.programCounter) + " has no parsed fetch-shader plan to inline");
    }
    for (int index = 0; index < input->resourcesNum && index < ShaderVertexInputInfo::MaxResources; ++index) {
        const auto& destination = input->resourcesDst[index];
        if (destination.attrId < 0 || destination.registersNum <= 0) {
            continue;
        }
        if (destination.registersNum > 4 || destination.registerStart < 0) {
            throw std::runtime_error("external fetch-shader attribute " + std::to_string(destination.attrId) + " writes " + std::to_string(destination.registersNum) +
                " registers starting at " + std::to_string(destination.registerStart) + "; the inline model supports one to four");
        }
        RdnaInstruction fetch{};
        fetch.op = RdnaOpcode::BufferLoadFormatXyzw;
        fetch.programCounter = call.programCounter;
        fetch.destination.kind = RdnaOperandKind::VectorRegister;
        fetch.destination.reg = static_cast<std::uint32_t>(destination.registerStart);
        fetch.dataDwordCount = static_cast<std::uint32_t>(destination.registersNum);
        fetch.formatted = true;
        action(static_cast<std::uint32_t>(index), fetch);
    }
}

void includeInstructionVectorRegisters(const RdnaInstruction& instruction, std::uint32_t& vectorLimit) {
    const auto includeVector = [&vectorLimit](const RdnaOperand& operand, std::uint32_t count = 1u) {
        if (operand.kind == RdnaOperandKind::VectorRegister) {
            vectorLimit = std::min(NumVectorRegs, std::max(vectorLimit, operand.reg + count));
        }
    };
    const bool memoryFamily = instruction.family == RdnaInstructionFamily::MUBUF || instruction.family == RdnaInstructionFamily::MTBUF || instruction.family == RdnaInstructionFamily::FLAT || instruction.family == RdnaInstructionFamily::DS || instruction.family == RdnaInstructionFamily::MIMG;
    includeVector(instruction.destination, memoryFamily ? std::max(instruction.dataDwordCount, 1u) : 1u);
    includeVector(instruction.destination2);
    includeVector(instruction.source0, instruction.addr64 ? 2u : 1u);
    includeVector(instruction.source1);
    includeVector(instruction.source2);
    includeVector(instruction.source3);
    if (instruction.family == RdnaInstructionFamily::FLAT) {
        const bool compare = instruction.op == RdnaOpcode::FlatAtomicCmpswap || instruction.op == RdnaOpcode::FlatAtomicCmpswapX2 || instruction.op == RdnaOpcode::FlatAtomicFcmpswap || instruction.op == RdnaOpcode::FlatAtomicFcmpswapX2;
        includeVector(instruction.source2, std::max(instruction.dataDwordCount, 1u) * (compare ? 2u : 1u));
    }
    if (instruction.family == RdnaInstructionFamily::DS) {
        switch (instruction.op) {
        case RdnaOpcode::DsWriteB64:
        case RdnaOpcode::DsWriteB96:
        case RdnaOpcode::DsWriteB128:
            includeVector(instruction.source1, instruction.dataDwordCount);
            break;
        case RdnaOpcode::DsAddSrc2U64:
        case RdnaOpcode::DsSubSrc2U64:
        case RdnaOpcode::DsRsubSrc2U64:
        case RdnaOpcode::DsIncSrc2U64:
        case RdnaOpcode::DsDecSrc2U64:
        case RdnaOpcode::DsMinSrc2I64:
        case RdnaOpcode::DsMaxSrc2I64:
        case RdnaOpcode::DsMinSrc2U64:
        case RdnaOpcode::DsMaxSrc2U64:
        case RdnaOpcode::DsAndSrc2B64:
        case RdnaOpcode::DsOrSrc2B64:
        case RdnaOpcode::DsXorSrc2B64:
        case RdnaOpcode::DsWriteSrc2B64:
        case RdnaOpcode::DsMinSrc2F64:
        case RdnaOpcode::DsMaxSrc2F64:
        case RdnaOpcode::DsWrite2B32:
        case RdnaOpcode::DsWrite2st64B32:
        case RdnaOpcode::DsWrite2B64:
        case RdnaOpcode::DsWrite2st64B64:
        case RdnaOpcode::DsWrxchg2RtnB64:
        case RdnaOpcode::DsWrxchg2st64RtnB64: {
            const std::uint32_t width = std::max(instruction.dataDwordCount / 2u, 1u);
            includeVector(instruction.source1, width);
            includeVector(instruction.source2, width);
            break;
        }
        default:
            break;
        }
    }
    for (std::uint32_t index = 0; index + 1u < instruction.imageAddressComponents && index < MaxRdnaImageNsaAddressComponents; index++) {
        vectorLimit = std::min(NumVectorRegs, std::max(vectorLimit, instruction.imageNsaVectorRegisters[index] + 1u));
    }
}

bool readsOtherLanes(const RdnaInstruction& instruction) {
    switch (instruction.op) {
        case RdnaOpcode::VReadlaneB32:
        case RdnaOpcode::VPermlane16B32:
        case RdnaOpcode::VPermlanex16B32:
        case RdnaOpcode::DsSwizzleB32:
        case RdnaOpcode::DsBpermuteB32:
        case RdnaOpcode::DsPermuteB32: return true;
        default: return instruction.source0.dpp || instruction.source1.dpp;
    }
}

using BlockPredecessors = std::unordered_map<std::uint32_t, std::vector<std::uint32_t>>;

BlockPredecessors blockPredecessors(const ControlFlowGraph& cfg) {
    BlockPredecessors predecessors;
    for (const auto& block : cfg.blocks) {
        for (const auto successor : block.successors) predecessors[successor].push_back(block.id);
    }
    return predecessors;
}

std::unordered_set<std::uint32_t> vectorWindowRegion(const ControlFlowGraph& cfg, const BlockPredecessors& predecessors, const std::unordered_set<std::uint32_t>& relative) {
    std::unordered_map<std::uint32_t, const BasicBlock*> byId;
    for (const auto& block : cfg.blocks) byId.emplace(block.id, &block);
    const auto closure = [&](bool forward) {
        std::unordered_set<std::uint32_t> seen(relative.begin(), relative.end());
        std::vector<std::uint32_t> pending(relative.begin(), relative.end());
        while (!pending.empty()) {
            const auto id = pending.back();
            pending.pop_back();
            const auto found = predecessors.find(id);
            const auto* next = forward ? &byId.at(id)->successors : found != predecessors.end() ? &found->second : nullptr;
            if (next == nullptr) continue;
            for (const auto other : *next) {
                if (seen.insert(other).second) pending.push_back(other);
            }
        }
        return seen;
    };
    const auto reached = closure(true);
    const auto reaching = closure(false);
    std::unordered_set<std::uint32_t> region;
    for (const auto id : reached) {
        if (reaching.contains(id)) region.insert(id);
    }
    return region;
}

void emitEntryPrologue(IrProgram& program, IrBlock& entryBlock, const TranslateOptions& options, bool vectorWindowActive, bool laneReads) {
    IrBuilder entryIr(program);
    entryIr.SetInsertionPoint(entryBlock);
    entryIr.SetVectorWindowActive(vectorWindowActive);

    const auto setVector = [&entryIr, &program](VectorReg reg, IrValue& value) {
        auto& metadata = program.Metadata();
        const auto index = RegIndex(reg);
        if (metadata.vectorWindowSize != 0u && index >= metadata.vectorWindowBase) {
            metadata.vectorWindowSize = std::max(metadata.vectorWindowSize, index - metadata.vectorWindowBase + 1u);
        }
        entryIr.SetVectorReg(reg, value);
    };

    const auto builtin = [&entryIr](StageInputKind kind, std::uint32_t component = 0u) -> IrValue& {
        return entryIr.Emit(IrOpcode::GetBuiltin, IrOpcodeType(IrOpcode::GetBuiltin), {&entryIr.Constant(static_cast<std::uint32_t>(kind)), &entryIr.Constant(component)});
    };
    const auto drawIndex = [&entryIr, &options, &builtin](StageInputKind kind) -> IrValue& {
        const auto* fetch = options.embeddedFetch;
        const std::int32_t folded = fetch == nullptr ? -1 : kind == StageInputKind::VertexIndex ? fetch->vertexOffsetSgpr : fetch->instanceOffsetSgpr;
        IrValue& index = builtin(kind);
        return folded < 0 ? index : entryIr.ISub(index, entryIr.GetUserData(static_cast<ScalarReg>(folded)));
    };
    const auto tessellationBase = [&entryIr](TessellationBaseKind kind) -> IrValue& {
        return entryIr.Emit(IrOpcode::TessellationBase, IrOpcodeType(IrOpcode::TessellationBase), {&entryIr.Constant(static_cast<std::uint32_t>(kind))});
    };
    constexpr std::uint32_t MergedHullRecordBytes = 16u;
    const auto mergedHullRecord = [&entryIr](IrValue& address) -> IrValue& {
        return entryIr.Emit(IrOpcode::GetTessellationAttribute, IrOpcodeType(IrOpcode::GetTessellationAttribute), {&entryIr.Constant(static_cast<std::uint32_t>(TessellationAttribute::ControlInput)), &address, &entryIr.ConstantBool(true)});
    };

    for (std::uint32_t index = 0; index < options.userDataCount; index++) {
        const auto reg = static_cast<ScalarReg>(options.userDataBaseRegister + index);
        IrValue& value = entryIr.GetUserData(reg);
        entryIr.SetScalarReg(reg, value);
        entryIr.SetScalarMaskTag(reg, entryIr.ConstantBool(false));
    }

    IrValue* initialExec = &entryIr.ConstantBool(true);
    if (options.stage == ShaderStageKind::Pixel) {
        initialExec = &entryIr.IEqual(builtin(StageInputKind::HelperInvocation), entryIr.Constant(0u));
    }
    std::uint32_t totalThreads = 0;
    const auto* workgroup = shaderWorkgroupInput(options.stage, options.inputInfo);
    if (workgroup != nullptr) {
        totalThreads = std::max(workgroup->threadsNum[0], 1u) * std::max(workgroup->threadsNum[1], 1u) * std::max(workgroup->threadsNum[2], 1u);
        const bool splitWave = options.waveSize == 64u && workgroup->hostSubgroupSize == 32u;
        program.Metadata().wholeWaveWorkgroup = options.stage == ShaderStageKind::Compute && options.splitState == nullptr && totalThreads % options.waveSize != 0u && !splitWave && laneReads;
        if (program.Metadata().wholeWaveWorkgroup || (splitWave && totalThreads % 64u != 0u)) {
            initialExec = &entryIr.ULessThan(builtin(StageInputKind::LocalInvocationIndex), entryIr.Constant(totalThreads));
        }
    }
    if (options.stage == ShaderStageKind::Compute && options.inputInfo.compute->partialGroups) {
        for (std::uint32_t axis = 0; axis < 3u; axis++) {
            initialExec = &entryIr.LogicalAnd(*initialExec, entryIr.ULessThan(builtin(StageInputKind::GlobalInvocationId, axis), builtin(StageInputKind::DispatchThreadLimit, axis)));
        }
    }
    entryIr.SetExec(*initialExec);
    IrValue& initialMask = entryIr.Emit(IrOpcode::Ballot, IrOpcodeType(IrOpcode::Ballot), {initialExec});
    entryIr.SetExecLo(entryIr.CompositeExtract(initialMask, 0u));
    entryIr.SetExecHi(options.waveSize == 64u ? entryIr.CompositeExtract(initialMask, 1u) : entryIr.Constant(0u));

    if (options.stage == ShaderStageKind::Compute) {
        const auto* cs = options.inputInfo.compute;
        const std::uint32_t threadIds = cs->threadIdsNum > 0 ? std::min<std::uint32_t>(static_cast<std::uint32_t>(cs->threadIdsNum), 3u) : 0u;
        for (std::uint32_t index = 0; index < threadIds; index++) {
            setVector(static_cast<VectorReg>(index), builtin(StageInputKind::LocalInvocationId, index));
        }
        std::uint32_t regOffset = 0;
        for (std::uint32_t index = 0; index < 3u; index++) {
            if (cs->groupId[index]) {
                entryIr.SetScalarReg(static_cast<ScalarReg>(cs->workgroupRegister + regOffset++), builtin(StageInputKind::WorkgroupId, index));
            }
        }
        if (cs->tgSizeEn) {
            const std::uint32_t waveSize = cs->waveSize != 0u ? cs->waveSize : 64u;
            const std::uint32_t waves = std::min((totalThreads + waveSize - 1u) / waveSize, 0x3fu);
            IrValue& localIndex = builtin(StageInputKind::LocalInvocationIndex);
            IrValue& waveId = entryIr.Emit(IrOpcode::UDiv32, IrOpcodeType(IrOpcode::UDiv32), {&localIndex, &entryIr.Constant(waveSize)});
            IrValue& waveBits = entryIr.BitwiseOr(entryIr.ShiftLeftLogical(waveId, entryIr.Constant(6u)), entryIr.ShiftLeftLogical(waveId, entryIr.Constant(20u)));
            IrValue& firstBit = entryIr.Select(entryIr.IEqual(waveId, entryIr.Constant(0u)), entryIr.Constant(0x80000000u), entryIr.Constant(0u));
            entryIr.SetScalarReg(static_cast<ScalarReg>(cs->workgroupRegister + regOffset), entryIr.BitwiseOr(entryIr.BitwiseOr(waveBits, entryIr.Constant(waves)), firstBit));
        }
    } else if (options.stage == ShaderStageKind::Mesh) {
        const auto& mesh = options.inputInfo.vertex->mesh;
        const std::uint32_t size = mesh.InputPrimitiveSize();
        const std::uint32_t stepCount = mesh.InputPrimitiveStep();
        if (mesh.primitivesPerGroup == 0u || mesh.verticesPerGroup != mesh.InputVertexCount(mesh.primitivesPerGroup) || mesh.verticesPerGroup > totalThreads || mesh.primitivesPerGroup > totalThreads || totalThreads % options.waveSize != 0u || totalThreads / options.waveSize > 15u || mesh.esgsItemSize == 0u || mesh.esgsItemSize * mesh.verticesPerGroup > 0xffffu) {
            throw std::runtime_error("mesh shader translation configuration is not supported (wave " + std::to_string(options.waveSize) + ", primitives per group " + std::to_string(mesh.primitivesPerGroup) + ", vertices per group " + std::to_string(mesh.verticesPerGroup) + ", threads " + std::to_string(totalThreads) + ", ESGS item size " + std::to_string(mesh.esgsItemSize) + ")");
        }
        constexpr std::uint32_t kLineStripPrimitiveType = 3u;
        constexpr std::uint32_t kTriFanPrimitiveType = 5u;
        constexpr std::uint32_t kTriStripPrimitiveType = 6u;
        const bool fan = mesh.inputPrimitive == kTriFanPrimitiveType;
        const auto u32 = [&entryIr](std::uint32_t value) -> IrValue& {
            return entryIr.Constant(value);
        };
        const auto draw = [&entryIr](std::uint32_t index) -> IrValue& {
            return entryIr.Emit(IrOpcode::MeshDrawParameter, IrOpcodeType(IrOpcode::MeshDrawParameter), {&entryIr.Constant(index)});
        };
        const auto argument = [&entryIr](std::uint32_t index) -> IrValue& {
            return entryIr.Emit(IrOpcode::MeshArgument, IrOpcodeType(IrOpcode::MeshArgument), {&entryIr.Constant(index)});
        };
        const auto minimum = [&entryIr](IrValue& lhs, IrValue& rhs) -> IrValue& {
            return entryIr.Emit(IrOpcode::UMin32, IrOpcodeType(IrOpcode::UMin32), {&lhs, &rhs});
        };
        const auto subtractSaturate = [&entryIr, &minimum](IrValue& lhs, IrValue& rhs) -> IrValue& {
            return entryIr.ISub(lhs, minimum(lhs, rhs));
        };
        IrValue& local = builtin(StageInputKind::LocalInvocationIndex);
        IrValue& indexWord = draw(3u);
        IrValue& group = entryIr.IAdd(builtin(StageInputKind::WorkgroupId, 0u), entryIr.IMul(builtin(StageInputKind::WorkgroupId, 2u), entryIr.ShiftRightLogical(indexWord, u32(MeshLayerStrideShift))));
        IrValue& firstPrimitive = entryIr.IMul(group, u32(mesh.primitivesPerGroup));
        IrValue& step = u32(stepCount);
        IrValue& firstVertex = entryIr.IMul(firstPrimitive, step);
        IrValue& indirect = entryIr.INotEqual(entryIr.BitwiseOr(draw(MeshArgumentAddressDword), draw(MeshArgumentAddressDword + 1u)), u32(0u));
        IrValue& indexCount = entryIr.Select(indirect, argument(MeshArgumentIndexCountDword), draw(0u));
        IrValue& firstIndex = argument(MeshArgumentFirstIndexDword);
        IrValue& vertices = minimum(subtractSaturate(indexCount, firstVertex), u32(mesh.verticesPerGroup));
        IrValue& primitives = entryIr.Select(entryIr.ULessThan(vertices, u32(size)), u32(0u), entryIr.IAdd(entryIr.Emit(IrOpcode::UDiv32, IrOpcodeType(IrOpcode::UDiv32), {&subtractSaturate(vertices, u32(size)), &step}), u32(1u)));
        IrValue& groupVertices = minimum(entryIr.IMul(primitives, u32(mesh.verticesPerPrimitive != 0u ? mesh.verticesPerPrimitive : mesh.outputPrimitiveSize)), u32(mesh.maxVertices));
        entryIr.SetScalarReg(static_cast<ScalarReg>(2), entryIr.BitwiseOr(entryIr.ShiftLeftLogical(groupVertices, u32(12u)), entryIr.ShiftLeftLogical(primitives, u32(22u))));
        IrValue& wave = entryIr.ShiftRightLogical(local, u32(options.waveSize == 32u ? 5u : 6u));
        IrValue& waveBase = entryIr.BitwiseAnd(local, u32(~(options.waveSize - 1u)));
        IrValue& vertexCount = mesh.capturedInput ? u32(0u) : minimum(subtractSaturate(vertices, waveBase), u32(options.waveSize));
        IrValue& primitiveCount = minimum(subtractSaturate(primitives, waveBase), u32(options.waveSize));
        IrValue& waveInfo = entryIr.BitwiseOr(entryIr.ShiftLeftLogical(wave, u32(24u)), u32((totalThreads / options.waveSize) << 28u));
        entryIr.SetScalarReg(static_cast<ScalarReg>(3), entryIr.BitwiseOr(waveInfo, entryIr.BitwiseOr(entryIr.ShiftLeftLogical(primitiveCount, u32(8u)), vertexCount)));
        const bool strip = mesh.inputPrimitive == kTriStripPrimitiveType;
        const bool restartable = mesh.inputPrimitive == kLineStripPrimitiveType || strip || fan;
        IrValue& stripPosition = entryIr.IAdd(entryIr.IAdd(firstPrimitive, local), firstIndex);
        IrValue& restartTable = entryIr.INotEqual(entryIr.BitwiseAnd(indexWord, u32(MeshIndexRestartTable)), u32(0u));
        const auto restartWord = [&](IrValue& position, std::uint32_t column) -> IrValue& {
            return entryIr.Emit(IrOpcode::MeshRestartWord, IrOpcodeType(IrOpcode::MeshRestartWord), {&position, &restartTable, &u32(column)});
        };
        const auto restartStart = [&](IrValue& position) -> IrValue& {
            return restartWord(position, MeshRestartPositionColumn);
        };
        const auto atLeastFirstIndex = [&](IrValue& position) -> IrValue& {
            return entryIr.Emit(IrOpcode::UMax32, IrOpcodeType(IrOpcode::UMax32), {&position, &firstIndex});
        };
        IrValue& stripStart = restartable ? restartStart(entryIr.IAdd(stripPosition, u32(size - 1u))) : u32(0u);
        IrValue& parity = strip ? entryIr.BitwiseAnd(entryIr.ISub(stripPosition, atLeastFirstIndex(stripStart)), u32(1u)) : u32(0u);
        IrValue& groupPosition = entryIr.IAdd(firstPrimitive, firstIndex);
        IrValue& fanCenter = fan ? atLeastFirstIndex(restartStart(groupPosition)) : u32(0u);
        IrValue& segmentCenter = fan ? atLeastFirstIndex(stripStart) : u32(0u);
        IrValue& centerSlot = fan ? entryIr.Select(entryIr.ULessThan(groupPosition, segmentCenter), entryIr.ISub(segmentCenter, groupPosition), u32(0u)) : u32(0u);
        IrValue& vertex = entryIr.IMul(local, step);
        IrValue& item = u32(mesh.esgsItemSize);
        const auto unlessRestarted = [&](IrValue& offset) -> IrValue& {
            return restartable ? entryIr.Select(entryIr.ULessThan(stripPosition, stripStart), entryIr.IMul(vertex, item), offset) : offset;
        };
        const bool last = mesh.provokingVertex != 0u;
        IrValue& fanSecond = unlessRestarted(entryIr.IMul(entryIr.IAdd(vertex, u32(1u)), item));
        IrValue& fanThird = unlessRestarted(entryIr.IMul(entryIr.IAdd(vertex, u32(2u)), item));
        IrValue& fanCenterSlot = unlessRestarted(entryIr.IMul(centerSlot, item));
        IrValue& first = fan ? (last ? fanCenterSlot : fanSecond) : unlessRestarted(entryIr.IMul(last ? entryIr.IAdd(vertex, parity) : vertex, item));
        IrValue& second = fan ? (last ? fanSecond : fanThird) : size >= 2u ? unlessRestarted(entryIr.IMul(last ? entryIr.ISub(entryIr.IAdd(vertex, u32(1u)), parity) : entryIr.IAdd(entryIr.IAdd(vertex, u32(1u)), parity), item)) : u32(0u);
        IrValue& third = fan ? (last ? fanThird : fanCenterSlot) : size == 3u ? unlessRestarted(entryIr.IMul(last ? entryIr.IAdd(vertex, u32(2u)) : entryIr.ISub(entryIr.IAdd(vertex, u32(2u)), parity), item)) : u32(0u);
        setVector(static_cast<VectorReg>(0), entryIr.BitwiseOr(entryIr.BitwiseAnd(first, u32(0xffffu)), entryIr.ShiftLeftLogical(second, u32(16u))));
        setVector(static_cast<VectorReg>(1), entryIr.BitwiseAnd(third, u32(0xffffu)));
        IrValue& primitivePosition = entryIr.IAdd(firstPrimitive, local);
        setVector(static_cast<VectorReg>(2), restartable ? entryIr.Select(restartTable, entryIr.ISub(restartWord(stripPosition, MeshRestartPrimitiveColumn), restartWord(firstIndex, MeshRestartPrimitiveColumn)), primitivePosition) : primitivePosition);
        setVector(static_cast<VectorReg>(3), u32(0u));
        setVector(static_cast<VectorReg>(4), u32(0u));
        if (options.userDataBaseRegister != 0u || options.userDataCount < 8u) {
            throw std::runtime_error("mesh shader translation requires the merged program's eight hidden user words");
        }
        if (mesh.capturedInput) {
            IrValue& active = entryIr.ULessThan(local, vertices);
            IrValue& captured = entryIr.IMul(entryIr.IAdd(firstVertex, local), item);
            IrValue& slot = entryIr.IMul(local, item);
            for (std::uint32_t dword = 0; dword < mesh.esgsItemSize; dword++) {
                IrValue& word = entryIr.Emit(IrOpcode::MeshCapturedWord, IrOpcodeType(IrOpcode::MeshCapturedWord), {&entryIr.IAdd(captured, u32(dword)), &active});
                const std::uint32_t memoryIndex = static_cast<std::uint32_t>(program.Resources().memoryInfo.size());
                program.Resources().memoryInfo.push_back(MemoryInfo{.kind = ResourceKind::Lds, .dataDwords = 1u, .dataBits = 32u, .componentCount = 1u});
                (void)entryIr.Emit(IrOpcode::WriteSharedU32, IrType::Void, {&entryIr.ShiftLeftLogical(entryIr.IAdd(slot, u32(dword)), u32(2u)), &word, &active}, MemoryFlags{.index = memoryIndex});
            }
            (void)entryIr.Emit(IrOpcode::Barrier, IrType::Void, {});
            for (std::uint32_t reg = 4u; reg < 8u; reg++) {
                entryIr.SetScalarReg(static_cast<ScalarReg>(reg), u32(0u));
            }
            for (std::uint32_t reg = 5u; reg < 8u; reg++) {
                setVector(static_cast<VectorReg>(reg), u32(0u));
            }
            setVector(static_cast<VectorReg>(8), builtin(StageInputKind::WorkgroupId, 1u));
            return;
        }
        IrValue& groupVertex = entryIr.IAdd(firstVertex, local);
        IrValue& inputVertex = fan ? entryIr.Select(entryIr.IEqual(local, u32(0u)), entryIr.ISub(fanCenter, firstIndex), groupVertex) : restartable ? groupVertex : entryIr.Select(restartTable, restartWord(groupVertex, MeshRestartPositionColumn), groupVertex);
        IrValue& indexBytes = entryIr.BitwiseAnd(indexWord, u32(0xffu));
        IrValue& indexed = entryIr.INotEqual(indexBytes, u32(0u));
        IrValue& startByte = entryIr.BitwiseAnd(entryIr.ShiftRightLogical(indexWord, u32(MeshIndexStartByteShift)), u32(3u));
        IrValue& byteOffset = entryIr.IAdd(entryIr.IMul(entryIr.IAdd(inputVertex, firstIndex), indexBytes), startByte);
        IrValue& indexResource = entryIr.Emit(IrOpcode::GetBufferResource, IrOpcodeType(IrOpcode::GetBufferResource), {&entryIr.GetUserData(static_cast<ScalarReg>(4)), &entryIr.GetUserData(static_cast<ScalarReg>(5)), &entryIr.GetUserData(static_cast<ScalarReg>(6)), &entryIr.GetUserData(static_cast<ScalarReg>(7))});
        const std::uint32_t memoryIndex = static_cast<std::uint32_t>(program.Resources().memoryInfo.size());
        program.Resources().memoryInfo.push_back(MemoryInfo{.kind = ResourceKind::Buffer, .resource = 1u, .offen = true});
        IrValue& packedIndex = entryIr.Emit(IrOpcode::LoadBufferU32, IrOpcodeType(IrOpcode::LoadBufferU32), {&indexResource, &u32(0u), &entryIr.BitwiseAnd(byteOffset, u32(~3u)), &u32(0u), &u32(0u), &entryIr.LogicalAnd(indexed, entryIr.ULessThan(local, vertices))}, MemoryFlags{.index = memoryIndex});
        IrValue& index = entryIr.Emit(IrOpcode::BitFieldUExtract, IrOpcodeType(IrOpcode::BitFieldUExtract), {&packedIndex, &entryIr.IMul(entryIr.BitwiseAnd(byteOffset, u32(3u)), u32(8u)), &entryIr.IMul(indexBytes, u32(8u))});
        for (std::uint32_t reg = 4u; reg < 8u; reg++) {
            entryIr.SetScalarReg(static_cast<ScalarReg>(reg), u32(0u));
        }
        IrValue& restartIndex = entryIr.Select(entryIr.IEqual(indexBytes, u32(2u)), u32(0xffffu), u32(0xffffffffu));
        IrValue& fetchedIndex = entryIr.Select(entryIr.LogicalAnd(restartTable, entryIr.IEqual(index, restartIndex)), u32(0u), index);
        setVector(static_cast<VectorReg>(5), entryIr.IAdd(draw(1u), entryIr.Select(indexed, fetchedIndex, inputVertex)));
        setVector(static_cast<VectorReg>(6), u32(0u));
        setVector(static_cast<VectorReg>(7), u32(0u));
        setVector(static_cast<VectorReg>(8), entryIr.IAdd(draw(2u), builtin(StageInputKind::WorkgroupId, 1u)));
    } else if (options.stage == ShaderStageKind::Local && options.gcnLegacyVertexInputs) {
        setVector(static_cast<VectorReg>(0), drawIndex(StageInputKind::VertexIndex));
        setVector(static_cast<VectorReg>(1), tessellationBase(TessellationBaseKind::RelativeIndex));
        setVector(static_cast<VectorReg>(2), drawIndex(StageInputKind::InstanceIndex));
        setVector(static_cast<VectorReg>(3), drawIndex(StageInputKind::InstanceIndex));
    } else if (options.stage == ShaderStageKind::TessellationControl && options.gcnLegacyVertexInputs) {
        auto reg = options.userDataBaseRegister + options.userDataCount;
        if (!options.inputInfo.vertex->tess.onChip) entryIr.SetScalarReg(static_cast<ScalarReg>(reg++), tessellationBase(TessellationBaseKind::OffChip));
        entryIr.SetScalarReg(static_cast<ScalarReg>(reg), tessellationBase(TessellationBaseKind::Factor));
        setVector(static_cast<VectorReg>(0), builtin(StageInputKind::PrimitiveId));
        setVector(static_cast<VectorReg>(1), entryIr.BitwiseOr(entryIr.ShiftLeftLogical(builtin(StageInputKind::InvocationId), entryIr.Constant(8u)), tessellationBase(TessellationBaseKind::RelativeIndex)));
    } else if (options.stage == ShaderStageKind::TessellationEvaluation && options.gcnLegacyVertexInputs) {
        if (!options.inputInfo.vertex->tess.onChip) entryIr.SetScalarReg(static_cast<ScalarReg>(options.userDataBaseRegister + options.userDataCount), tessellationBase(TessellationBaseKind::OffChip));
        setVector(static_cast<VectorReg>(0), builtin(StageInputKind::TessCoord, 0u));
        setVector(static_cast<VectorReg>(1), builtin(StageInputKind::TessCoord, 1u));
        setVector(static_cast<VectorReg>(2), tessellationBase(TessellationBaseKind::RelativeIndex));
        setVector(static_cast<VectorReg>(3), builtin(StageInputKind::PrimitiveId));
    } else if (options.stage == ShaderStageKind::Local) {
        entryIr.SetScalarReg(static_cast<ScalarReg>(3), entryIr.Constant(64u));
        setVector(static_cast<VectorReg>(2), drawIndex(StageInputKind::VertexIndex));
        setVector(static_cast<VectorReg>(3), tessellationBase(TessellationBaseKind::RelativeIndex));
        setVector(static_cast<VectorReg>(5), drawIndex(StageInputKind::InstanceIndex));
        if (options.inputInfo.vertex->tess.mergedHull) {
            const auto kind = static_cast<std::uint32_t>(TessellationAttribute::LocalOutput);
            for (const auto [offset, index] : {std::pair{0u, StageInputKind::VertexIndex}, std::pair{4u, StageInputKind::InstanceIndex}}) {
                static_cast<void>(entryIr.Emit(IrOpcode::SetTessellationAttribute, IrType::Void, {&entryIr.Constant(kind), &entryIr.Constant(offset), &builtin(index), &entryIr.ConstantBool(true)}));
            }
            program.Metadata().tessellationLocalStride = MergedHullRecordBytes;
        }
    } else if (options.stage == ShaderStageKind::TessellationControl) {
        const auto& tess = options.inputInfo.vertex->tess;
        entryIr.SetScalarReg(static_cast<ScalarReg>(2), tessellationBase(TessellationBaseKind::OffChip));
        entryIr.SetScalarReg(static_cast<ScalarReg>(4), tessellationBase(TessellationBaseKind::Factor));
        entryIr.SetScalarReg(static_cast<ScalarReg>(3), entryIr.Constant(0x81010000u | tess.inputControlPoints | (tess.outputControlPoints << 8u)));
        setVector(static_cast<VectorReg>(0), builtin(StageInputKind::PrimitiveId));
        setVector(static_cast<VectorReg>(1), entryIr.BitwiseOr(entryIr.ShiftLeftLogical(builtin(StageInputKind::InvocationId), entryIr.Constant(8u)), tessellationBase(TessellationBaseKind::RelativeIndex)));
        if (tess.mergedHull) {
            IrValue& point = entryIr.Emit(IrOpcode::UMin32, IrOpcodeType(IrOpcode::UMin32), {&builtin(StageInputKind::InvocationId), &entryIr.Constant(tess.inputControlPoints - 1u)});
            IrValue& record = entryIr.IMul(point, entryIr.Constant(MergedHullRecordBytes));
            setVector(static_cast<VectorReg>(2), mergedHullRecord(record));
            setVector(static_cast<VectorReg>(3), entryIr.IAdd(entryIr.IMul(tessellationBase(TessellationBaseKind::RelativeIndex), entryIr.Constant(tess.inputControlPoints)), builtin(StageInputKind::InvocationId)));
            setVector(static_cast<VectorReg>(5), mergedHullRecord(entryIr.IAdd(record, entryIr.Constant(4u))));
            program.Metadata().tessellationLocalStride = MergedHullRecordBytes;
        }
    } else if (options.stage == ShaderStageKind::TessellationEvaluation) {
        entryIr.SetScalarReg(static_cast<ScalarReg>(3), entryIr.Constant(64u));
        entryIr.SetScalarReg(static_cast<ScalarReg>(4), tessellationBase(TessellationBaseKind::OffChip));
        setVector(static_cast<VectorReg>(0), tessellationBase(TessellationBaseKind::PassthroughPrimitive));
        setVector(static_cast<VectorReg>(5), builtin(StageInputKind::TessCoord, 0u));
        setVector(static_cast<VectorReg>(6), builtin(StageInputKind::TessCoord, 1u));
        setVector(static_cast<VectorReg>(7), tessellationBase(TessellationBaseKind::RelativeIndex));
        setVector(static_cast<VectorReg>(8), builtin(StageInputKind::PrimitiveId));
    } else if (options.stage == ShaderStageKind::Pixel) {
        const auto* ps = options.inputInfo.pixel;
        const auto vgpr = [&](PixelInput input) { return ps->psInputVgpr[static_cast<std::uint32_t>(input)]; };
        const auto loaded = [&](PixelInput input) { return vgpr(input) != ShaderPixelInputInfo::NoPixelInputVgpr; };
        const bool iterated = ps->psIteratesSamples;
        program.Metadata().pixelIteratesSamples = iterated;
        const bool offsets = options.interpolationFunctions && (options.fragmentShaderBarycentricEnabled || options.hostInterpolationOffsets);
        const bool centers = iterated && offsets;
        if (ps->mergeSamples > 1u && !offsets && ps->SampleLocationsOffCenter() && (loaded(PixelInput::PerspectiveCenter) || loaded(PixelInput::LinearCenter))) {
            throw std::runtime_error("a partial write of a multisampled packed color target runs the pixel shader once per sample, and without interpolation functions and fragment shader barycentrics its centre-located barycentrics would follow the sample");
        }
        const bool sampleOffsets = offsets && ps->SampleLocationsOffCenter();
        const auto smoothSample = sampleOffsets ? StageInputKind::BaryCoordSmoothSample : StageInputKind::BaryCoordSmooth;
        const auto linearSample = sampleOffsets ? StageInputKind::BaryCoordNoPerspectiveSample : StageInputKind::BaryCoordNoPerspective;
        const auto smoothCenter = centers ? StageInputKind::BaryCoordSmoothCenter : StageInputKind::BaryCoordSmooth;
        const auto linearCenter = centers ? StageInputKind::BaryCoordNoPerspectiveCenter : StageInputKind::BaryCoordNoPerspective;
        for (const auto [input, kind] : {std::pair{PixelInput::PerspectiveSample, smoothSample}, std::pair{PixelInput::PerspectiveCenter, smoothCenter},
                                         std::pair{PixelInput::PerspectiveCentroid, StageInputKind::BaryCoordSmooth}, std::pair{PixelInput::LinearSample, linearSample},
                                         std::pair{PixelInput::LinearCenter, linearCenter}, std::pair{PixelInput::LinearCentroid, StageInputKind::BaryCoordNoPerspective}}) {
            if (!loaded(input)) continue;
            setVector(static_cast<VectorReg>(vgpr(input)), builtin(kind, 0u));
            setVector(static_cast<VectorReg>(vgpr(input) + 1u), builtin(kind, 1u));
        }
        const auto firstSampleOffset = [&](std::uint32_t component) -> IrValue& {
            const auto& locations = ps->sampleLocations;
            if (!ps->SampleLocationsVary()) return entryIr.ConstantF32(SampleLocationOffset(locations[0], component));
            IrValue& x = entryIr.Emit(IrOpcode::ConvertU32F32, IrType::U32, {&entryIr.BitCastF32(builtin(StageInputKind::FragCoord, 0u))});
            IrValue& y = entryIr.Emit(IrOpcode::ConvertU32F32, IrType::U32, {&entryIr.BitCastF32(builtin(StageInputKind::FragCoord, 1u))});
            IrValue& quadPixel = entryIr.BitwiseOr(entryIr.BitwiseAnd(x, entryIr.Constant(1u)), entryIr.ShiftLeftLogical(entryIr.BitwiseAnd(y, entryIr.Constant(1u)), entryIr.Constant(1u)));
            IrValue* offset = &entryIr.ConstantF32(SampleLocationOffset(locations[24], component));
            for (std::uint32_t pixel = 3u; pixel-- > 0u;) {
                offset = &entryIr.Select(entryIr.IEqual(quadPixel, entryIr.Constant(pixel)), entryIr.ConstantF32(SampleLocationOffset(locations[pixel * 8u], component)), *offset);
            }
            return *offset;
        };
        const auto position = [&](std::uint32_t component) -> IrValue& {
            IrValue& coordinate = builtin(StageInputKind::FragCoord, component);
            const auto location = ps->psPositionLocation;
            if (location == PixelPositionLocation::Centroid || (location == PixelPositionLocation::Center && !iterated) || (location == PixelPositionLocation::Sample && (iterated || !ps->SampleLocationsOffCenter()))) {
                return coordinate;
            }
            IrValue& value = entryIr.BitCastF32(coordinate);
            if (location == PixelPositionLocation::Sample) {
                return entryIr.BitCastU32(entryIr.Emit(IrOpcode::FPAdd32, IrOpcodeType(IrOpcode::FPAdd32), {&value, &firstSampleOffset(component)}));
            }
            IrValue& corner = entryIr.Emit(IrOpcode::FPFloor32, IrOpcodeType(IrOpcode::FPFloor32), {&value});
            if (location == PixelPositionLocation::UpperLeft) return entryIr.BitCastU32(corner);
            return entryIr.BitCastU32(entryIr.Emit(IrOpcode::FPAdd32, IrOpcodeType(IrOpcode::FPAdd32), {&corner, &entryIr.ConstantF32(0.5f)}));
        };
        if (loaded(PixelInput::PositionX)) {
            setVector(static_cast<VectorReg>(vgpr(PixelInput::PositionX)), position(0u));
        }
        if (loaded(PixelInput::PositionY)) {
            setVector(static_cast<VectorReg>(vgpr(PixelInput::PositionY)), position(1u));
        }
        if (loaded(PixelInput::PositionZ)) {
            setVector(static_cast<VectorReg>(vgpr(PixelInput::PositionZ)), builtin(StageInputKind::FragCoord, 2u));
        }
        if (loaded(PixelInput::PositionW)) {
            IrValue& reciprocalBits = builtin(StageInputKind::FragCoord, 3u);
            IrValue& flushed = entryIr.Select(entryIr.IEqual(entryIr.BitwiseAnd(reciprocalBits, entryIr.Constant(0x7f800000u)), entryIr.Constant(0u)), entryIr.BitwiseAnd(reciprocalBits, entryIr.Constant(0x80000000u)), reciprocalBits);
            IrValue& w = entryIr.Emit(IrOpcode::FPRecip32, IrOpcodeType(IrOpcode::FPRecip32), {&entryIr.BitCastF32(flushed)});
            setVector(static_cast<VectorReg>(vgpr(PixelInput::PositionW)), entryIr.BitCastU32(w));
        }
        if (loaded(PixelInput::FrontFace)) {
            // The front value under FRONT_FACE_ALL_BITS is not measured (docs/dev/debt/shader.md).
            IrValue& facing = builtin(StageInputKind::FrontFacing);
            setVector(static_cast<VectorReg>(vgpr(PixelInput::FrontFace)), ps->psFrontFaceAllBits ? entryIr.Select(entryIr.IEqual(facing, entryIr.Constant(0x3f800000u)), entryIr.Constant(0xffffffffu), entryIr.Constant(0u)) : facing);
        }
        if (loaded(PixelInput::Ancillary)) {
            setVector(static_cast<VectorReg>(vgpr(PixelInput::Ancillary)), builtin(StageInputKind::PackedAncillary));
        }
        if (loaded(PixelInput::SampleCoverage)) {
            setVector(static_cast<VectorReg>(vgpr(PixelInput::SampleCoverage)), builtin(StageInputKind::SampleMask));
        }
        if (loaded(PixelInput::LineStipple)) {
            setVector(static_cast<VectorReg>(vgpr(PixelInput::LineStipple)), entryIr.Constant(0u));
        }
        if (loaded(PixelInput::PositionFixedPoint)) {
            IrValue& x = entryIr.Emit(IrOpcode::ConvertU32F32, IrType::U32, {&entryIr.BitCastF32(builtin(StageInputKind::FragCoord, 0u))});
            IrValue& y = entryIr.Emit(IrOpcode::ConvertU32F32, IrType::U32, {&entryIr.BitCastF32(builtin(StageInputKind::FragCoord, 1u))});
            setVector(static_cast<VectorReg>(vgpr(PixelInput::PositionFixedPoint)), entryIr.BitwiseOr(entryIr.BitwiseAnd(x, entryIr.Constant(0xffffu)), entryIr.ShiftLeftLogical(y, entryIr.Constant(16u))));
        }
    } else if (options.stage == ShaderStageKind::Vertex) {
        if (options.userDataBaseRegister >= 8u) {
            const auto hostLanes = options.inputInfo.vertex->hostSubgroupSize;
            const std::uint32_t lanes = hostLanes == 1u ? 1u : options.waveSize == 64u && hostLanes == 32u ? 32u : options.waveSize;
            entryIr.SetScalarReg(static_cast<ScalarReg>(2), entryIr.Constant((lanes << 12u) | (lanes << 22u)));
            entryIr.SetScalarReg(static_cast<ScalarReg>(3), entryIr.Constant(lanes | (lanes << 8u)));
        }
        if (options.gcnLegacyVertexInputs) {
            setVector(static_cast<VectorReg>(0), drawIndex(StageInputKind::VertexIndex));
            const auto stepRate = options.inputInfo.vertex != nullptr ? options.inputInfo.vertex->instanceStepRate : 1u;
            if (stepRate == 0u) throw std::invalid_argument("GCN vertex instance step rate 0 is not implemented");
            IrValue& instance = drawIndex(StageInputKind::InstanceIndex);
            setVector(static_cast<VectorReg>(1), stepRate == 1u ? instance : entryIr.Emit(IrOpcode::UDiv32, IrOpcodeType(IrOpcode::UDiv32), {&instance, &entryIr.Constant(stepRate)}));
            for (std::uint32_t reg = 2u; reg <= 3u; reg++) setVector(static_cast<VectorReg>(reg), instance);
            if (options.inputInfo.vertex->geometry.active) entryIr.SetScalarReg(static_cast<ScalarReg>(options.userDataBaseRegister + options.userDataCount), tessellationBase(TessellationBaseKind::EsGsOffset));
        } else {
            setVector(static_cast<VectorReg>(5), drawIndex(StageInputKind::VertexIndex));
            setVector(static_cast<VectorReg>(8), drawIndex(StageInputKind::InstanceIndex));
        }
    } else if (options.stage == ShaderStageKind::Geometry) {
        const auto& geometry = options.inputInfo.vertex->geometry;
        const auto reg = options.userDataBaseRegister + options.userDataCount;
        entryIr.SetScalarReg(static_cast<ScalarReg>(reg), tessellationBase(TessellationBaseKind::GsVsOffset));
        entryIr.SetScalarReg(static_cast<ScalarReg>(reg + 1u), entryIr.Constant(0u));
        constexpr std::array<std::uint32_t, 6> vertexRegisters{0u, 1u, 3u, 4u, 5u, 6u};
        for (std::uint32_t vertex = 0; vertex < vertexRegisters.size(); ++vertex) {
            IrValue& offset = vertex < geometry.inputVertices ? tessellationBase(static_cast<TessellationBaseKind>(static_cast<std::uint32_t>(TessellationBaseKind::GeometryVertex) + vertex)) : entryIr.Constant(0u);
            setVector(static_cast<VectorReg>(vertexRegisters[vertex]), offset);
        }
        setVector(static_cast<VectorReg>(2), builtin(StageInputKind::PrimitiveId));
        setVector(static_cast<VectorReg>(7), builtin(StageInputKind::InvocationId));
    }
}

}

bool NanSpeculationRestorable(const IrBlock& block, std::size_t firstInstruction) {
    const auto& instructions = block.Instructions();
    return std::none_of(std::next(instructions.begin(), static_cast<std::ptrdiff_t>(firstInstruction)), instructions.end(), [](const IrValue* write) { return !SpeculationReader(write->Opcode()).has_value() && WritesSpeculationState(write->Opcode()); });
}

bool NanSpeculationLaneLocal(const IrBlock& block, std::size_t firstInstruction) {
    const auto& instructions = block.Instructions();
    return std::none_of(std::next(instructions.begin(), static_cast<std::ptrdiff_t>(firstInstruction)), instructions.end(), [](const IrValue* value) {
        switch (value->Opcode()) {
            case IrOpcode::ReadFirstLane:
            case IrOpcode::ReadLane:
            case IrOpcode::Ballot:
            case IrOpcode::DppMoveU32:
            case IrOpcode::DppUpdateU32:
            case IrOpcode::WqmU64:
            case IrOpcode::Permlane16U32:
            case IrOpcode::SwizzleU32:
            case IrOpcode::WindowLaneGuard:
            case IrOpcode::FPInterpolateF32:
            case IrOpcode::FPInterpolateF16:
            case IrOpcode::InterpolateHostP1:
            case IrOpcode::InterpolateHostP2:
                return true;
            default:
                return false;
        }
    });
}

IrProgram InstructionTranslator::Translate(const RdnaProgram& decoded, const ControlFlowGraph& cfg, const TranslateOptions& options) const {
    validateTranslateOptions(options);
    if (cfg.linkEscapeWaveSize == options.waveSize) {
        throw std::invalid_argument(cfg.linkEscapeReason);
    }
    if (cfg.blocks.empty()) {
        throw std::runtime_error("cannot translate an empty control flow graph");
    }

    std::uint32_t vectorLimit = 1u;
    bool laneReads = false;
    for (const auto& cfgBlock : cfg.blocks) {
        for (std::uint32_t index = cfgBlock.instructionBegin; index < cfgBlock.instructionEnd; index++) {
            if (index >= decoded.instructions.size()) {
                throw std::runtime_error("control flow graph block " + std::to_string(cfgBlock.id) + " references instruction " + std::to_string(index) + " outside decoded program of size " + std::to_string(decoded.instructions.size()));
            }
            const auto& instruction = decoded.instructions[index];
            if (isCodeTableLoad(cfg, instruction.programCounter)) {
                continue;
            }
            includeInstructionVectorRegisters(instruction, vectorLimit);
            laneReads = laneReads || readsOtherLanes(instruction);
            if (cfg.hasFetchCall && instruction.programCounter == cfg.fetchCallProgramCounter) {
                forEachExternalFetchLoad(instruction, options.inputInfo.vertex, [&](std::uint32_t, const RdnaInstruction& fetch) {
                    vectorLimit = std::min(NumVectorRegs, std::max(vectorLimit, fetch.destination.reg + fetch.dataDwordCount));
                });
            }
        }
    }

    IrProgram program;
    program.SetWaveSize(options.waveSize);
    if (!options.liftedOffsets.empty()) {
        validateLiftedOffsets(decoded, cfg, options);
        program.Metadata().liftedOffsets.assign(options.liftedOffsets.begin(), options.liftedOffsets.end());
        program.Metadata().liftedOffsetValues.assign(options.liftedOffsets.size(), 0u);
    }
    std::uint32_t windowBase = NumVectorRegs;
    std::uint32_t indexedReadBase = NumVectorRegs;
    std::uint32_t indexedWriteBase = NumVectorRegs;
    bool indexedWrites = false;
    std::unordered_set<std::uint32_t> relativeBlocks;
    for (const auto& cfgBlock : cfg.blocks) {
        for (std::uint32_t index = cfgBlock.instructionBegin; index < cfgBlock.instructionEnd; index++) {
            const auto& instruction = decoded.instructions[index];
            if (isCodeTableLoad(cfg, instruction.programCounter)) continue;
            switch (instruction.op) {
                case RdnaOpcode::VMovrelsB32:
                    windowBase = std::min(windowBase, instruction.source0.reg);
                    indexedReadBase = std::min(indexedReadBase, instruction.source0.reg);
                    relativeBlocks.insert(cfgBlock.id);
                    break;
                case RdnaOpcode::VMovreldB32:
                    windowBase = std::min(windowBase, instruction.destination.reg);
                    indexedWriteBase = std::min(indexedWriteBase, instruction.destination.reg);
                    indexedWrites = true;
                    relativeBlocks.insert(cfgBlock.id);
                    break;
                case RdnaOpcode::VMovrelsdB32:
                case RdnaOpcode::VMovrelsd2B32:
                    windowBase = std::min({windowBase, instruction.source0.reg, instruction.destination.reg});
                    indexedReadBase = std::min(indexedReadBase, instruction.source0.reg);
                    indexedWriteBase = std::min(indexedWriteBase, instruction.destination.reg);
                    indexedWrites = true;
                    relativeBlocks.insert(cfgBlock.id);
                    break;
                case RdnaOpcode::VSwaprelB32:
                    windowBase = std::min({windowBase, instruction.source0.reg, instruction.destination.reg});
                    indexedReadBase = std::min({indexedReadBase, instruction.source0.reg, instruction.destination.reg});
                    indexedWriteBase = std::min({indexedWriteBase, instruction.source0.reg, instruction.destination.reg});
                    indexedWrites = true;
                    relativeBlocks.insert(cfgBlock.id);
                    break;
                default:
                    break;
            }
        }
    }
    const bool ancillaryWindow = options.stage == ShaderStageKind::Pixel && options.inputInfo.pixel != nullptr && options.inputInfo.pixel->psAncillary && options.inputInfo.pixel->psInputVgpr[static_cast<std::uint32_t>(PixelInput::Ancillary)] >= windowBase;
    if (windowBase < vectorLimit && !ancillaryWindow) {
        program.Metadata().vectorWindowBase = windowBase;
        program.Metadata().vectorWindowSize = vectorLimit - windowBase;
        program.Metadata().vectorWindowIndexedWrites = indexedWrites;
        program.Metadata().vectorWindowIndexedReadSlot = indexedReadBase - windowBase;
        program.Metadata().vectorWindowIndexedWriteSlot = indexedWriteBase - windowBase;
    }
    static const bool unscopedWindow = std::getenv("APS5_NO_SCOPED_VECTOR_WINDOW") != nullptr;
    const auto predecessors = blockPredecessors(cfg);
    const auto windowRegion = program.Metadata().vectorWindowSize != 0u && !unscopedWindow ? vectorWindowRegion(cfg, predecessors, relativeBlocks) : std::unordered_set<std::uint32_t>{};
    const bool scopedWindow = !windowRegion.empty() && windowRegion.size() < cfg.blocks.size();
    const auto syncsWindow = [&](bool toWindow) { return scopedWindow && (toWindow || program.Metadata().vectorWindowIndexedWrites); };
    const auto syncedOnEntry = [&](std::uint32_t id) {
        const auto found = predecessors.find(id);
        return found != predecessors.end() && std::ranges::none_of(found->second, [&](std::uint32_t predecessor) { return windowRegion.contains(predecessor) == windowRegion.contains(id); });
    };
    program.Resources().stage = toIrShaderStage(options.stage);
    program.Resources().shaderHash = options.shaderHash;
    program.Resources().userDataBase = options.userDataBaseRegister;
    program.Resources().userDataCount = options.userDataCount;
    program.Info().scratchDwords = options.scratchDwords;
    program.Info().sharedMemoryBytes = options.sharedMemoryBytes;
    if (options.embeddedFetch != nullptr) {
        program.Info().vertexOffsetSgpr = options.embeddedFetch->vertexOffsetSgpr;
        program.Info().instanceOffsetSgpr = options.embeddedFetch->instanceOffsetSgpr;
        program.Info().vertexOffsetShared = options.embeddedFetch->vertexOffsetShared || options.embeddedFetch->vertexIndexObserved;
        program.Info().instanceOffsetShared = options.embeddedFetch->instanceOffsetShared || options.embeddedFetch->instanceIndexObserved;
        program.Info().vertexOffsetConflict = options.embeddedFetch->vertexOffsetConflict;
        program.Info().instanceOffsetConflict = options.embeddedFetch->instanceOffsetConflict;
    }
    program.Metadata().cfgFailureKind = cfg.failureKind;
    program.Metadata().failureReason = cfg.unsupportedReason;

    const auto maxIdIterator = std::max_element(cfg.blocks.begin(), cfg.blocks.end(), [](const BasicBlock& lhs, const BasicBlock& rhs) {
        return lhs.id < rhs.id;
    });
    if (maxIdIterator == cfg.blocks.end() || maxIdIterator->id == InvalidControlFlowId) {
        throw std::runtime_error("cannot allocate a synthetic entry block id");
    }
    const std::uint32_t entryBlockId = maxIdIterator->id + 1u;

    std::vector<IrBlock*> blocks;
    std::vector<BlockInfo> blockInfos;
    blocks.reserve(cfg.blocks.size() + 1u);
    blockInfos.reserve(cfg.blocks.size() + 1u);

    Terminator entryTerminator;
    entryTerminator.kind = TerminatorKind::Branch;
    entryTerminator.trueBlock = cfg.blocks.front().id;
    blocks.push_back(&program.CreateBlock());
    blockInfos.push_back(BlockInfo{entryBlockId, cfg.blocks.front().startProgramCounter, cfg.blocks.front().startProgramCounter, entryTerminator});

    struct SpeculationRegion {
        std::uint32_t begin = 0;
        std::uint32_t end = 0;
        std::size_t exactIndex = 0;
        std::size_t mergeIndex = 0;
    };
    const auto& speculation = NanSpeculation();
    const auto pureVector = [&](const RdnaInstruction& instruction) {
        switch (GetRdnaInstructionFamily(instruction.rawWords[0])) {
            case RdnaInstructionFamily::VOP1:
            case RdnaInstructionFamily::VOP2:
            case RdnaInstructionFamily::VOP3:
            case RdnaInstructionFamily::VOP3P:
            case RdnaInstructionFamily::VOPC:
                break;
            default:
                return false;
        }
        if (instruction.destination.kind == RdnaOperandKind::ScalarRegister) return false;
        switch (instruction.op) {
            case RdnaOpcode::VReadfirstlaneB32:
            case RdnaOpcode::VReadlaneB32:
            case RdnaOpcode::VMovreldB32:
            case RdnaOpcode::VMovrelsB32:
            case RdnaOpcode::VMovrelsdB32:
            case RdnaOpcode::VMovrelsd2B32:
            case RdnaOpcode::VSwaprelB32:
            case RdnaOpcode::VPermlane16B32:
            case RdnaOpcode::VPermlanex16B32:
                return false;
            default:
                break;
        }
        if (isCodeTableLoad(cfg, instruction.programCounter) || isUnlinkedCall(cfg, instruction.programCounter)) return false;
        if (cfg.hasFetchCall && instruction.programCounter == cfg.fetchCallProgramCounter) return false;
        return options.embeddedFetch == nullptr || std::ranges::find(options.embeddedFetch->loads, instruction.programCounter, &EmbeddedFetchLoad::programCounter) == options.embeddedFetch->loads.end();
    };
    const auto regionsOf = [&](const BasicBlock& source) {
        std::vector<SpeculationRegion> regions;
        if (!speculation.enabled || NanSpeculationSuppressed(options.shaderHash) || UsesTessellationLanes(options.stage) || ((speculation.stageMask >> static_cast<std::uint32_t>(options.stage)) & 1u) == 0u || source.terminator.loopHeader || relativeBlocks.contains(source.id)) return regions;
        std::uint32_t index = source.instructionBegin;
        while (index < source.instructionEnd) {
            if (!pureVector(decoded.instructions[index])) {
                ++index;
                continue;
            }
            std::uint32_t end = index;
            while (end < source.instructionEnd && end - index < speculation.maximumVectorInstructions && pureVector(decoded.instructions[end])) ++end;
            if (end - index >= speculation.stageMinimum[static_cast<std::size_t>(options.stage)]) regions.push_back({index, end});
            index = end;
        }
        return regions;
    };

    std::unordered_map<std::uint32_t, std::size_t> blockIndices;
    std::unordered_map<std::uint32_t, std::size_t> lastIndices;
    std::unordered_map<std::uint32_t, std::vector<SpeculationRegion>> regionsByBlock;
    blockIndices.reserve(cfg.blocks.size());
    std::uint32_t nextBlockId = entryBlockId + 1u;
    for (const auto& sourceBlock : cfg.blocks) {
        if (!blockIndices.emplace(sourceBlock.id, blocks.size()).second) {
            throw std::runtime_error("control flow graph contains duplicate block id " + std::to_string(sourceBlock.id));
        }
        auto regions = regionsOf(sourceBlock);
        program.Metadata().nanSpeculationCandidates += static_cast<std::uint32_t>(regions.size());
        std::size_t current = blocks.size();
        blocks.push_back(&program.CreateBlock());
        blockInfos.push_back(BlockInfo{sourceBlock.id, sourceBlock.startProgramCounter, sourceBlock.endProgramCounter, sourceBlock.terminator});
        for (auto& region : regions) {
            const std::uint32_t exactId = nextBlockId++;
            const std::uint32_t mergeId = nextBlockId++;
            const std::uint32_t regionStart = decoded.instructions[region.begin].programCounter;
            const std::uint32_t regionEnd = decoded.instructions[region.end - 1u].programCounter;
            const Terminator original = blockInfos[current].terminator;
            Terminator speculative;
            speculative.kind = TerminatorKind::ConditionalBranch;
            speculative.condition = BranchCondition::ScalarInstruction;
            speculative.trueBlock = exactId;
            speculative.falseBlock = mergeId;
            speculative.mergeBlock = mergeId;
            blockInfos[current].terminator = speculative;
            Terminator rejoin;
            rejoin.kind = TerminatorKind::Branch;
            rejoin.trueBlock = mergeId;
            region.exactIndex = blocks.size();
            blocks.push_back(&program.CreateBlock());
            blockInfos.push_back(BlockInfo{exactId, regionStart, regionEnd, rejoin});
            region.mergeIndex = blocks.size();
            blocks.push_back(&program.CreateBlock());
            blockInfos.push_back(BlockInfo{mergeId, regionEnd, sourceBlock.endProgramCounter, original});
            blocks[current]->AddBranch(blocks[region.exactIndex]);
            blocks[current]->AddBranch(blocks[region.mergeIndex]);
            blocks[region.exactIndex]->AddBranch(blocks[region.mergeIndex]);
            current = region.mergeIndex;
        }
        lastIndices.emplace(sourceBlock.id, current);
        regionsByBlock.emplace(sourceBlock.id, std::move(regions));
    }

    for (const auto& sourceBlock : cfg.blocks) {
        const auto sourceIndex = lastIndices.at(sourceBlock.id);
        for (const auto successor : sourceBlock.successors) {
            const auto target = blockIndices.find(successor);
            if (target == blockIndices.end()) {
                throw std::runtime_error("control flow graph block " + std::to_string(sourceBlock.id) + " has unknown successor " + std::to_string(successor));
            }
            blocks[sourceIndex]->AddBranch(blocks[target->second]);
        }
    }
    blocks.front()->AddBranch(blocks[blockIndices.at(cfg.blocks.front().id)]);

    emitEntryPrologue(program, *blocks.front(), options, !scopedWindow, laneReads);
    if (program.Metadata().vectorWindowSize != 0u) {
        vectorLimit = program.Metadata().vectorWindowBase + program.Metadata().vectorWindowSize;
    }
    if (scopedWindow && windowRegion.contains(cfg.blocks.front().id)) {
        IrBuilder entryIr(program);
        entryIr.SetInsertionPoint(*blocks.front());
        entryIr.SyncVectorWindow(true);
    }
    if (ancillaryWindow) {
        for (const IrValue* instruction : blocks.front()->Instructions()) {
            if (instruction->Opcode() == IrOpcode::SetVectorRegister) {
                vectorLimit = std::max(vectorLimit, instruction->Argument(0)->Register().index + 1u);
            }
        }
    }

    const auto* compute = options.inputInfo.compute;
    const bool smallComputeSubgroup = options.stage == ShaderStageKind::Compute && compute != nullptr &&
        compute->hostSubgroupSize > 0u && compute->hostSubgroupSize < 32u;
    const auto entryRounding = ComputeEntryRounding(cfg, decoded, options.floatMode.has_value() ? options.floatMode->floatMode : ModeUndeclaredSeed);
    for (const auto& cfgBlock : cfg.blocks) {
        const auto typedIndex = blockIndices.at(cfgBlock.id);
        TranslationContext context(program, *blocks[typedIndex], vectorLimit);
        if (const auto* workgroup = shaderWorkgroupInput(options.stage, options.inputInfo)) context.SetBufferLdsSize(workgroup->ldsSizeDwords * 4u);
        context.SetBufferLoadsIgnorePrevious(options.bufferLoadsIgnorePrevious);
        context.SetSmallComputeSubgroup(smallComputeSubgroup);
        context.SetPixelInput(options.inputInfo.pixel, options.fragmentShaderBarycentricEnabled, options.hostInterpolatedInputs);
        context.SetFloatMode(options.floatMode);
        context.SetNativeFloat16(options.nativeFloat16, options.nativeFloat16Fma, options.float16HostNans);
        context.SetNativeInteger16(options.nativeInteger16);
        context.SetFloat32DenormPreserve(options.float32DenormPreserve);
        context.SetFloat32FlushToZero(options.float32FlushToZero);
        context.SetFloat32FlushDeclared(options.float32FlushDeclared);
        context.SetFloat64(options.float64);
        context.SetSharedVectorRegisters(options.sharedVectorBase, options.sharedVectorCount);
        context.SetEntryRounding(entryRounding.at(cfgBlock.id));
        const bool insideWindow = !scopedWindow || windowRegion.contains(cfgBlock.id);
        context.SetVectorWindowActive(insideWindow);
        if (syncsWindow(insideWindow) && syncedOnEntry(cfgBlock.id)) context.SyncVectorWindow(insideWindow);
        const auto splitPoints = [&](std::uint32_t programCounter, bool afterInstruction) {
            if (options.splitState == nullptr) return;
            for (const auto& point : options.splitState->points) {
                if (point.programCounter == programCounter && point.afterInstruction == afterInstruction) context.TranslateSplitState(*options.splitState, point);
            }
        };
        const auto translateOne = [&](std::uint32_t index) {
            const auto& instruction = decoded.instructions[index];
            if (index != cfgBlock.instructionBegin) splitPoints(decoded.instructions[index - 1u].programCounter, true);
            splitPoints(instruction.programCounter, false);
            if (isCodeTableLoad(cfg, instruction.programCounter)) {
                const auto table = std::find_if(cfg.codeTableLoads.begin(), cfg.codeTableLoads.end(), [&](const auto& entry) { return entry.programCounter == instruction.programCounter; });
                if (table == cfg.codeTableLoads.end()) throw std::runtime_error("missing shader code table values");
                context.TranslateCodeTableLoad(instruction, *table);
                return;
            }
            if (isUnlinkedCall(cfg, instruction.programCounter)) {
                context.TranslateUnlinkedCall(instruction);
                return;
            }
            if (options.embeddedFetch != nullptr) {
                const auto load = std::ranges::find(options.embeddedFetch->loads, instruction.programCounter, &EmbeddedFetchLoad::programCounter);
                if (load != options.embeddedFetch->loads.end()) {
                    if (options.inputInfo.vertex == nullptr || instruction.destination.kind != RdnaOperandKind::VectorRegister || instruction.dataDwordCount != load->componentCount) throw std::runtime_error("prepared vertex fetch does not match its instruction");
                    const auto& vertex = *options.inputInfo.vertex;
                    std::uint32_t attribute = 0;
                    while (attribute < static_cast<std::uint32_t>(vertex.resourcesNum) && vertex.resourcesDst[attribute].attrId != load->attributeId) ++attribute;
                    if (attribute == static_cast<std::uint32_t>(vertex.resourcesNum)) throw std::runtime_error("prepared vertex fetch has no matching semantic");
                    context.TranslateEmbeddedFetch(instruction, attribute, load->componentCount);
                    return;
                }
            }
            context.TranslateInstruction(instruction);
            if (cfg.hasFetchCall && instruction.programCounter == cfg.fetchCallProgramCounter) {
                forEachExternalFetchLoad(instruction, options.inputInfo.vertex, [&](std::uint32_t attribute, const RdnaInstruction& fetch) {
                    context.TranslateEmbeddedFetch(fetch, attribute, fetch.dataDwordCount);
                });
            }
        };
        std::size_t currentIndex = typedIndex;
        const auto& regions = regionsByBlock.at(cfgBlock.id);
        auto region = regions.begin();
        for (std::uint32_t index = cfgBlock.instructionBegin; index < cfgBlock.instructionEnd;) {
            if (region == regions.end() || index != region->begin) {
                translateOne(index++);
                continue;
            }
            IrBlock& fast = *blocks[currentIndex];
            auto& instructions = fast.Instructions();
            const auto before = instructions.size();
            const auto state = context.SaveSpeculationState();
            const auto checksBefore = program.Metadata().nanSpeculationChecks.size();
            const auto laneWritesBefore = program.Metadata().nanSpeculationLaneWrites.size();
            const auto fastOpsBefore = program.Metadata().nanSpeculationFastOps;
            context.SetNanFast(true);
            for (std::uint32_t inner = region->begin; inner < region->end; ++inner) translateOne(inner);
            context.SetNanFast(false);
            IrValue* seen = context.TakeNanSeen();
            const auto fastOps = program.Metadata().nanSpeculationFastOps - fastOpsBefore;
            const auto emitted = static_cast<std::uint64_t>(instructions.size() - before);
            const bool cheap = seen != nullptr && (fastOps < speculation.minimumFastOps || static_cast<std::uint64_t>(fastOps) * 100u < emitted * speculation.minimumDensityPercent);
            const bool declined = seen != nullptr && (cheap || !NanSpeculationRestorable(fast, before) || (options.stage == ShaderStageKind::Pixel && !NanSpeculationLaneLocal(fast, before)));
            if (declined) {
                while (instructions.size() > before) {
                    IrValue* dropped = instructions.back();
                    fast.RemoveInstruction(dropped);
                    dropped->Invalidate();
                }
                program.Metadata().nanSpeculationChecks.resize(checksBefore);
                program.Metadata().nanSpeculationLaneWrites.resize(laneWritesBefore);
                program.Metadata().nanSpeculationFastOps = fastOpsBefore;
                context.RestoreSpeculationState(state);
                for (std::uint32_t inner = region->begin; inner < region->end; ++inner) translateOne(inner);
                ++program.Metadata().nanSpeculationDeclines;
            }
            if (seen == nullptr && !declined) ++program.Metadata().nanSpeculationClean;
            if (seen == nullptr || declined) {
                IrBlock& merge = *blocks[region->mergeIndex];
                std::erase(fast.Successors(), &merge);
                std::erase(merge.Predecessors(), &fast);
                Terminator straight;
                straight.kind = TerminatorKind::Branch;
                straight.trueBlock = blockInfos[region->exactIndex].id;
                blockInfos[currentIndex].terminator = straight;
                currentIndex = region->mergeIndex;
                context.SwitchBlock(merge);
                index = region->end;
                ++region;
                continue;
            }
            ++program.Metadata().nanSpeculationKept;
            MarkNanSpeculationApplied(options.shaderHash);
            IrValue* first = before < instructions.size() ? *std::next(instructions.begin(), static_cast<std::ptrdiff_t>(before)) : nullptr;
            std::vector<std::pair<IrValue*, IrValue*>> restores;
            std::unordered_set<std::uint64_t> restored;
            for (auto position = std::next(instructions.begin(), static_cast<std::ptrdiff_t>(before)); position != instructions.end(); ++position) {
                IrValue* write = *position;
                const auto reader = SpeculationReader(write->Opcode());
                if (!reader.has_value()) continue;
                if (!restored.insert(SpeculationKey(*write)).second) continue;
                IrValue& snapshot = program.CreateValue(*reader, IrOpcodeType(*reader));
                for (std::size_t argument = 0; argument + 1u < write->ArgumentCount(); ++argument) snapshot.AddArgument(write->Argument(argument));
                fast.InsertInstructionBefore(first, &snapshot);
                restores.emplace_back(write, &snapshot);
            }
            IrBuilder fastIr(program);
            fastIr.SetInsertionPoint(fast);
            IrValue& condition = options.stage == ShaderStageKind::Pixel ? *seen : context.WaveAny(*seen);
            (void)fastIr.Emit(IrOpcode::Reference, IrType::Void, {&condition});
            blockInfos[currentIndex].condition = &condition;
            IrBlock& exact = *blocks[region->exactIndex];
            IrBuilder exactIr(program);
            exactIr.SetInsertionPoint(exact);
            for (const auto& [write, snapshot] : restores) {
                std::vector<IrValue*> arguments;
                for (std::size_t argument = 0; argument + 1u < write->ArgumentCount(); ++argument) arguments.push_back(write->Argument(argument));
                arguments.push_back(snapshot);
                IrValue& set = program.CreateValue(write->Opcode(), IrType::Void);
                for (IrValue* argument : arguments) set.AddArgument(argument);
                exact.AppendInstruction(&set);
            }
            context.RestoreSpeculationState(state);
            context.SwitchBlock(exact);
            for (std::uint32_t inner = region->begin; inner < region->end; ++inner) translateOne(inner);
            currentIndex = region->mergeIndex;
            context.SwitchBlock(*blocks[currentIndex]);
            index = region->end;
            ++region;
        }
        if (cfgBlock.instructionEnd != cfgBlock.instructionBegin) splitPoints(decoded.instructions[cfgBlock.instructionEnd - 1u].programCounter, true);
        if (syncsWindow(!insideWindow) && std::ranges::any_of(cfgBlock.successors, [&](std::uint32_t successor) { return windowRegion.contains(successor) != insideWindow && !syncedOnEntry(successor); })) {
            context.SyncVectorWindow(!insideWindow);
        }
        context.AddBranchCondition(cfgBlock, blockInfos[currentIndex]);
    }

    program.Metadata().blockInfo = std::move(blockInfos);
    program.Metadata().splitState = options.splitState != nullptr;
    program.BlockOrder() = blocks;

    ValidateProgram(program, false);
    return program;
}

TranslationContext::TranslationContext(IrProgram& program, IrBlock& block, std::uint32_t vectorLimit) : program(program), ir(program), block(block), instructionBranchCondition(IrU1(program.CreateValue(IrOpcode::Void, IrType::Bool))), currentVectorLimit(vectorLimit) {
    ir.SetInsertionPoint(block);
}

}