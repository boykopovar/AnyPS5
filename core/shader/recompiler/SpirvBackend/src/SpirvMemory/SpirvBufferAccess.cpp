#include "PipelineSpecialization.hpp"
#include "RuntimeAbi.hpp"
#include "SpirvBackend/SpirvMemory/SpirvBufferAccess.hpp"
#include "SpirvBackend/SpirvEmitterHelpers.hpp"
#include "SpirvBackend/SpirvMemory/SpirvTypes.hpp"
#include "SpirvBackend/SpirvMemory/SpirvDescriptors.hpp"
#include <spirv/unified1/spirv.hpp>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>
#include <SpirvBackend/SpirvEmitterInstructions.hpp>
#include <SpirvBackend/SpirvMemory/SpirvConstants.hpp>

namespace ShaderRecompiler
{
namespace {

    std::uint32_t DefineWorkgroupBlockArray(SpirvEmitterState& state, const char* name, std::uint32_t elementType, std::uint32_t count, std::uint32_t stride, std::uint32_t offset) {
        const auto array = state.module.DecoratedType(spv::OpTypeArray, {{spv::OpDecorate, {spv::DecorationArrayStride, stride}}}, elementType, ConstantU32(state, std::max(count, 1u)));
        const auto block = state.module.DecoratedType(spv::OpTypeStruct,
            {{spv::OpDecorate, {spv::DecorationBlock}},
             {spv::OpMemberDecorate, {0u, spv::DecorationOffset, offset}}},
            array);
        const auto variable = state.module.DefineGlobalVariable(TypePointer(state, spv::StorageClassWorkgroup, block), spv::StorageClassWorkgroup);
        state.module.AddAnnotation(spv::OpDecorate, variable, spv::DecorationAliased);
        state.module.AddName(variable, name);
        return variable;
    }

    void EnsureLdsStorage(SpirvEmitterState& state) {
        if (state.ldsVariable != 0) {
            return;
        }
        if (ShaderWorkgroupInput(state) == nullptr) {
            FailEmit("function LDS was not prepared before function emission");
        }
        if (state.requirements.ldsSharedInt64Atomics) {
            const auto dwords = LdsDwordCount(state);
            state.ldsVariable = DefineWorkgroupBlockArray(state, "lds_dwords", TypeU32(state), dwords, 4u, 0u);
            state.ldsU64Variable = DefineWorkgroupBlockArray(state, "lds_u64", TypeScalarU64(state), dwords / 2u, 8u, 0u);
            state.nextWorkgroupOffset = std::max(state.nextWorkgroupOffset, dwords * 4u);
            return;
        }
        state.ldsVariable = state.module.DefineGlobalVariable(TypeU32ArrayPointer(state, spv::StorageClassWorkgroup, LdsStorageDwords(state)), spv::StorageClassWorkgroup);
        state.module.AddName(state.ldsVariable, "lds_dwords");
    }

    bool InLoop(SpirvEmitterState& state) {
        const auto* block = state.currentBlock;
        if (block == nullptr) return true;
        const auto [entry, added] = state.loopBlocks.try_emplace(block, false);
        if (!added) return entry->second;
        std::vector<const IrBlock*> pending(block->Successors().begin(), block->Successors().end());
        std::unordered_set<const IrBlock*> seen;
        while (!pending.empty()) {
            const auto* next = pending.back();
            pending.pop_back();
            if (next == block) {
                entry->second = true;
                break;
            }
            if (seen.insert(next).second) pending.insert(pending.end(), next->Successors().begin(), next->Successors().end());
        }
        return entry->second;
    }

}

std::uint32_t EmitBinaryU32(SpirvEmitterState& state, std::uint32_t opcode, std::uint32_t lhs, std::uint32_t rhs) {
    const auto result = state.module.AllocateId();
    state.module.AddFunction(opcode, TypeU32(state), result, lhs, rhs);
    return result;
}

std::uint32_t EmitShaderDataDwordLoad(SpirvEmitterState& state, std::uint32_t dwordIndex) {
    const IrBindingLayout& layout = state.program.Metadata().bindings;
    const auto pointer = state.module.AllocateId();
    const auto value = state.module.AllocateId();
    if (layout.UsesPushData()) {
        const auto base = state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::PushDataOffset, state.stencilReplay ? layout.pushDataStartDword % PushData::DwordCount : layout.pushDataStartDword);
        const auto index = Binary(state, spv::OpIAdd, TypeU32(state), Binary(state, spv::OpISub, TypeU32(state), base, ConstantU32(state, state.stencilReplay ? 0u : layout.PushSlotDword())), ConstantU32(state, dwordIndex));
        state.module.AddFunction(spv::OpAccessChain, TypePushConstantElementPointer(state), pointer, state.pushConstantVariable, ConstantU32(state, 0), index);
    } else if (state.shaderDataStorageVariable != 0) {
        state.module.AddFunction(spv::OpAccessChain, TypeStorageBufferElementPointer(state), pointer, state.shaderDataStorageVariable, ConstantU32(state, 0), ConstantU32(state, dwordIndex));
    } else {
        FailEmit("shader data is neither in push constants nor in a storage buffer");
    }
    state.module.AddFunction(spv::OpLoad, TypeU32(state), value, pointer);
    return value;
}

void EmitMemoryOffsets(SpirvEmitterState& state) {
    const IrBindingLayout& layout = state.program.Metadata().bindings;
    state.memoryByteOffsets.assign(layout.memoryOffsetCount, 0u);
    for (std::uint32_t i = 0; i < layout.memoryOffsetCount; i++) {
        const auto word = EmitShaderDataDwordLoad(state, layout.memoryOffsetDword + i / 4u);
        const auto shift = ConstantU32(state, (i % 4u) * 8u);
        state.memoryByteOffsets[i] = EmitBinaryU32(state, spv::OpBitwiseAnd, EmitBinaryU32(state, spv::OpShiftRightLogical, word, shift), ConstantU32(state, 0xffu));
    }
}

std::uint32_t LdsDwordCount(const SpirvEmitterState& state) {
    const auto* workgroup = ShaderWorkgroupInput(state);
    if (workgroup != nullptr) return workgroup->ldsSizeDwords;
    return state.requirements.functionLdsDwords != 0u ? state.requirements.functionLdsDwords : FunctionLdsDwordLimit;
}

bool LdsInDeviceMemory(const SpirvEmitterState& state) {
    return state.program.Info().sharedMemoryBytes != 0u;
}

std::uint32_t LdsMemorySemantics(const SpirvEmitterState& state) {
    return spv::MemorySemanticsWorkgroupMemoryMask | (LdsInDeviceMemory(state) || state.pixelFunctionLdsBuffer ? spv::MemorySemanticsUniformMemoryMask : 0u);
}

void EmitPixelFunctionLdsBase(SpirvEmitterState& state) {
    if (!state.pixelFunctionLdsBuffer) return;
    if (state.ldsBufferVariable == 0u || state.hostSubgroupSize == 0u) FailEmit("pixel function LDS buffer was not declared");
    const auto element = [&](std::uint32_t dword) {
        const auto pointer = state.module.AllocateId();
        state.module.AddFunction(spv::OpAccessChain, TypeStorageBufferElementPointer(state), pointer, state.ldsBufferVariable, ConstantU32(state, 0u), ConstantU32(state, dword));
        return pointer;
    };
    const auto slotVar = state.module.AllocateId();
    state.module.AddFunction(spv::OpVariable, TypePointer(state, spv::StorageClassFunction, TypeU32(state)), slotVar, spv::StorageClassFunction, ConstantU32(state, 0u));
    const auto elected = state.module.AllocateId();
    state.module.AddFunction(spv::OpGroupNonUniformElect, TypeBool(state), elected, ConstantU32(state, spv::ScopeSubgroup));
    EmitIfCondition(state, elected, [&] {
        const auto acquired = state.module.AllocateId();
        state.module.AddFunction(spv::OpAtomicIAdd, TypeU32(state), acquired, element(0u), ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsAcquireReleaseMask | spv::MemorySemanticsUniformMemoryMask), ConstantU32(state, 1u));
        const auto capacity = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, TypeU32(state), capacity, element(2u));
        const auto exhausted = state.module.AllocateId();
        state.module.AddFunction(spv::OpUGreaterThanEqual, TypeBool(state), exhausted, acquired, capacity);
        EmitIfCondition(state, exhausted, [&] {
            state.module.AddFunction(spv::OpAtomicStore, element(1u), ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsReleaseMask | spv::MemorySemanticsUniformMemoryMask), ConstantU32(state, 1u));
        });
        const auto claimed = state.module.AllocateId();
        state.module.AddFunction(spv::OpSelect, TypeU32(state), claimed, exhausted, ConstantU32(state, 0u), acquired);
        state.module.AddFunction(spv::OpStore, slotVar, claimed);
    });
    const auto local = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, TypeU32(state), local, slotVar);
    const auto slot = state.module.AllocateId();
    state.module.AddFunction(spv::OpGroupNonUniformBroadcastFirst, TypeU32(state), slot, ConstantU32(state, spv::ScopeSubgroup), local);
    std::uint32_t lane;
    if (state.splitSubgroup) {
        if (state.subgroupLocalInvocationIdVariable == 0) FailEmit("pixel function LDS lane was not declared");
        lane = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, TypeU32(state), lane, state.subgroupLocalInvocationIdVariable);
    } else lane = EmitSubgroupLocalInvocationId(state);
    const auto within = EmitAddU32(state, EmitBinaryU32(state, spv::OpIMul, slot, ConstantU32(state, state.hostSubgroupSize)), lane);
    state.ldsBufferBase = EmitAddU32(state, EmitBinaryU32(state, spv::OpIMul, within, ConstantU32(state, FunctionLdsDwordLimit)), ConstantU32(state, 3u));
}

std::uint32_t LdsMemoryBarrierScope(const SpirvEmitterState& state) {
    return state.deviceScopeLdsMemoryBarriers ? spv::ScopeDevice : spv::ScopeWorkgroup;
}

void EmitLdsBufferBase(SpirvEmitterState& state) {
    EmitPixelFunctionLdsBase(state);
    if (!LdsInDeviceMemory(state) || state.splitMemorySlot != 0u) {
        return;
    }
    if (state.ldsBufferVariable == 0u || state.numWorkgroupsVariable == 0u) {
        FailEmit("device memory LDS was not declared before function emission");
    }
    if (ShaderWorkgroupInput(state) == nullptr || state.program.Resources().stage != IrShaderStage::Compute || state.program.Info().sharedMemoryBytes != LdsDwordCount(state) * 4u) {
        FailEmit("device memory LDS does not match the compute program's LDS size");
    }
    const auto groups = [&](std::uint32_t component) {
        const auto pointer = state.module.AllocateId();
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpAccessChain, TypePointer(state, spv::StorageClassInput, TypeU32(state)), pointer, state.numWorkgroupsVariable, ConstantU32(state, component));
        state.module.AddFunction(spv::OpLoad, TypeU32(state), value, pointer);
        return value;
    };
    const auto group = [&](std::uint32_t component) { return EmitInputComponentU32(state, StageInputKind::WorkgroupId, component); };
    const auto plane = EmitAddU32(state, EmitBinaryU32(state, spv::OpIMul, group(2u), groups(1u)), group(1u));
    const auto linear = EmitAddU32(state, EmitBinaryU32(state, spv::OpIMul, plane, groups(0u)), group(0u));
    state.ldsBufferBase = EmitBinaryU32(state, spv::OpIMul, linear, ConstantU32(state, WorkgroupMemoryStrideDwords(state.program.Info())));
}

std::uint32_t EmitLdsLockPointer(SpirvEmitterState& state) {
    if (!state.requirements.ldsLock) {
        FailEmit("LDS lock was not requested by the program analysis");
    }
    if (LdsInDeviceMemory(state)) {
        const auto pointer = state.module.AllocateId();
        state.module.AddFunction(spv::OpAccessChain, TypeStorageBufferElementPointer(state), pointer, state.ldsBufferVariable, ConstantU32(state, 0u), EmitAddU32(state, state.ldsBufferBase, ConstantU32(state, LdsDwordCount(state))));
        return pointer;
    }
    EnsureLdsStorage(state);
    const auto pointer = state.module.AllocateId();
    state.module.AddFunction(spv::OpAccessChain, TypeU32ElementPointer(state, spv::StorageClassWorkgroup), pointer, state.ldsVariable, ConstantU32(state, LdsDwordCount(state)));
    return pointer;
}

std::uint32_t EmitLdsBufferU64Pointer(SpirvEmitterState& state, std::uint32_t index) {
    if (!state.requirements.ldsBufferInt64Atomics || state.ldsBufferU64Variable == 0u || state.ldsBufferBase == 0u) {
        FailEmit("64-bit device memory LDS atomics were not prepared at function entry");
    }
    const auto pointer = state.module.AllocateId();
    state.module.AddFunction(spv::OpAccessChain, TypePointer(state, spv::StorageClassStorageBuffer, TypeScalarU64(state)), pointer, state.ldsBufferU64Variable, ConstantU32(state, 0u), EmitBinaryU32(state, spv::OpShiftRightLogical, EmitAddU32(state, state.ldsBufferBase, index), ConstantU32(state, 1u)));
    return pointer;
}

std::uint32_t EmitLdsSharedU64Pointer(SpirvEmitterState& state, std::uint32_t index) {
    if (!state.requirements.ldsSharedInt64Atomics) {
        FailEmit("64-bit shared memory LDS atomics were not requested");
    }
    EnsureLdsStorage(state);
    const auto pointer = state.module.AllocateId();
    state.module.AddFunction(spv::OpAccessChain, TypePointer(state, spv::StorageClassWorkgroup, TypeScalarU64(state)), pointer, state.ldsU64Variable, ConstantU32(state, 0u), EmitBinaryU32(state, spv::OpShiftRightLogical, index, ConstantU32(state, 1u)));
    return pointer;
}

std::uint32_t DefineWorkgroupU32Array(SpirvEmitterState& state, const char* name, std::uint32_t count) {
    const auto elements = std::max(count, 1u);
    state.workgroupArrayBytes += static_cast<std::uint64_t>(elements) * 4u;
    if (state.requirements.ldsSharedInt64Atomics) {
        const auto offset = state.nextWorkgroupOffset;
        state.nextWorkgroupOffset += elements * 4u;
        return DefineWorkgroupBlockArray(state, name, TypeU32(state), elements, 4u, offset);
    }
    const auto variable = state.module.DefineGlobalVariable(TypeU32ArrayPointer(state, spv::StorageClassWorkgroup, elements), spv::StorageClassWorkgroup);
    state.module.AddName(variable, name);
    return variable;
}

std::uint32_t EmitWorkgroupU32ElementPointer(SpirvEmitterState& state, std::uint32_t variable, std::uint32_t index) {
    const auto pointer = state.module.AllocateId();
    if (state.requirements.ldsSharedInt64Atomics) {
        state.module.AddFunction(spv::OpAccessChain, TypeU32ElementPointer(state, spv::StorageClassWorkgroup), pointer, variable, ConstantU32(state, 0u), index);
    } else {
        state.module.AddFunction(spv::OpAccessChain, TypeU32ElementPointer(state, spv::StorageClassWorkgroup), pointer, variable, index);
    }
    return pointer;
}

std::uint32_t EmitAtomicLockPointer(SpirvEmitterState& state, std::uint32_t index) {
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto widen = [&](std::uint32_t value) { return Unary(state, spv::OpUConvert, u64, value); };
    const auto low = state.module.SpecializationConstant(u32, PipelineSpecialization::AtomicLockTableBase, 0u);
    const auto high = state.module.SpecializationConstant(u32, PipelineSpecialization::AtomicLockTableBase + 1u, 0u);
    const auto base = Binary(state, spv::OpBitwiseOr, u64, widen(low), Binary(state, spv::OpShiftLeftLogical, u64, widen(high), ConstantU32(state, 32u)));
    const auto slot = Binary(state, spv::OpBitwiseAnd, u32, index, ConstantU32(state, RuntimeAbi::AtomicLockCount - 1u));
    const auto address = Binary(state, spv::OpIAdd, u64, base, Binary(state, spv::OpShiftLeftLogical, u64, widen(slot), ConstantU32(state, 2u)));
    const auto pointer = state.module.AllocateId();
    state.module.AddFunction(spv::OpConvertUToPtr, TypePhysicalU32Pointer(state), pointer, address);
    return pointer;
}

std::uint32_t EmitGdsAtomicLockPointer(SpirvEmitterState& state) {
    return EmitAtomicLockPointer(state, ConstantU32(state, 0u));
}

std::uint32_t EmitQwordAtomicLockPointer(SpirvEmitterState& state, std::uint32_t guest) {
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto qword = Binary(state, spv::OpShiftRightLogical, u64, guest, ConstantU32(state, 3u));
    const auto low = Unary(state, spv::OpUConvert, u32, qword);
    const auto high = Unary(state, spv::OpUConvert, u32, Binary(state, spv::OpShiftRightLogical, u64, qword, ConstantU32(state, 32u)));
    const auto mixed = Binary(state, spv::OpBitwiseXor, u32, Binary(state, spv::OpIMul, u32, low, ConstantU32(state, 0x9e3779b1u)), Binary(state, spv::OpIMul, u32, high, ConstantU32(state, 0x85ebca77u)));
    return EmitAtomicLockPointer(state, Binary(state, spv::OpBitwiseXor, u32, mixed, Binary(state, spv::OpShiftRightLogical, u32, mixed, ConstantU32(state, 16u))));
}

MemoryResourceAccess PrepareMemoryResourceAccess(SpirvEmitterState& state, const MemoryInfo& mem) {
    MemoryResourceAccess access;
    access.kind = mem.kind;
    switch (mem.kind) {
    case ResourceKind::Lds:
        if (state.pixelFunctionLdsBuffer) {
            if (state.ldsBufferVariable == 0u || state.ldsBufferBase == 0u) FailEmit("pixel function LDS buffer was not prepared at function entry");
            access.objectPointer = state.ldsBufferVariable;
            access.length = ConstantU32(state, LdsDwordCount(state));
            return access;
        }
        if (LdsInDeviceMemory(state)) {
            if (state.ldsBufferVariable == 0u || state.ldsBufferBase == 0u) {
                FailEmit("device memory LDS was not prepared at function entry");
            }
            access.objectPointer = state.ldsBufferVariable;
            access.length = ConstantU32(state, LdsDwordCount(state));
            return access;
        }
        EnsureLdsStorage(state);
        access.objectPointer = state.ldsVariable;
        access.length = ConstantU32(state, LdsDwordCount(state));
        return access;
    case ResourceKind::Gds:
        if (state.gdsVariable == 0) {
            ExitDescriptorBindingFailure(state, DescriptorBindingKind::Gds, mem.resource, "GDS binding was not emitted");
        }
        if (state.gdsLength == 0) {
            FailEmit("GDS length was not prepared at function entry");
        }
        access.objectPointer = state.gdsVariable;
        access.length = state.gdsGuestLength;
        return access;
    case ResourceKind::Scratch:
        if (ScratchInBuffer(state)) {
            access.objectPointer = state.scratchPoolVariable;
            access.length = ConstantU32(state, state.program.Info().scratchDwords);
            return access;
        }
        if (state.scratchVariable.at(state.laneHalf) == 0) {
            FailEmit("scratch storage was not prepared before function emission");
        }
        access.objectPointer = state.scratchVariable.at(state.laneHalf);
        access.length = ConstantU32(state, state.program.Info().scratchDwords);
        return access;
    case ResourceKind::ScalarAddress:
    case ResourceKind::Flat:
    case ResourceKind::Global:
        FailEmit("physical address memory must use the BDA emitter");
    case ResourceKind::ScalarBuffer:
    case ResourceKind::Buffer:
        FailEmit("buffer memory must use the runtime V# emitter");
    default:
        FailEmit("unsupported memory resource kind " + std::to_string(static_cast<std::uint32_t>(mem.kind)));
    }
}

std::uint32_t EmitMemoryElementIndex(SpirvEmitterState& state, const MemoryResourceAccess& access, std::uint32_t rawIndex) {
    return access.addIndexOffset ? EmitAddU32(state, rawIndex, access.indexOffset) : rawIndex;
}

std::uint32_t EmitMemoryElementInBounds(SpirvEmitterState& state, const MemoryResourceAccess& access, std::uint32_t index) {
    const auto last = access.misalignment != 0u ? EmitAddU32(state, index, ConstantU32(state, 1u)) : index;
    const auto inBounds = state.module.AllocateId();
    state.module.AddFunction(spv::OpULessThan, TypeBool(state), inBounds, last, access.length);
    return inBounds;
}

bool InFunctionStorage(const SpirvEmitterState& state, ResourceKind kind) {
    if (kind == ResourceKind::Scratch) return true;
    return kind == ResourceKind::Lds && !LdsInDeviceMemory(state) && ShaderWorkgroupInput(state) == nullptr;
}

std::uint32_t EmitValueOrZero(SpirvEmitterState& state, std::uint32_t condition, std::uint32_t value) {
    return Select(state, TypeU32(state), condition, value, ConstantU32(state, 0u));
}

std::uint32_t LdsStorageDwords(const SpirvEmitterState& state) {
    return LdsDwordCount(state) + (state.requirements.ldsLock ? 1u : 0u);
}

bool LoadsSelectable(const SpirvEmitterState& state, const MemoryResourceAccess& access) {
    if (access.kind == ResourceKind::Scratch) return true;
    if (access.kind == ResourceKind::Lds) return false;
    return state.robustBufferAccess2;
}

bool CoherentLoadNeedsBarrier(SpirvEmitterState& state) {
    return state.coherentLoopLoadBarriers && InLoop(state);
}

void EmitCoherentLoadBarrier(SpirvEmitterState& state) {
    if (!CoherentLoadNeedsBarrier(state)) return;
    const auto semantics = static_cast<std::uint32_t>(spv::MemorySemanticsAcquireReleaseMask) | static_cast<std::uint32_t>(spv::MemorySemanticsWorkgroupMemoryMask);
    state.module.AddFunction(spv::OpMemoryBarrier, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, semantics));
}

void EmitCoherentLoad(SpirvEmitterState& state, std::uint32_t value, std::uint32_t pointer, std::uint32_t memoryAccess) {
    static const bool atomicLoads = std::getenv("APS5_COHERENT_ATOMIC_LOADS") != nullptr;
    if (atomicLoads) {
        state.module.AddFunction(spv::OpAtomicLoad, TypeU32(state), value, pointer, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, 0u));
        return;
    }
    EmitCoherentLoadBarrier(state);
    state.module.AddFunction(spv::OpLoad, TypeU32(state), value, pointer, memoryAccess);
}

std::uint32_t GuardedElementIndex(SpirvEmitterState& state, const MemoryResourceAccess& access, std::uint32_t condition, std::uint32_t index) {
    if (access.kind == ResourceKind::Lds) FailEmit("LDS loads keep their branch and have no guarded element");
    const auto fallback = access.kind == ResourceKind::Scratch ? 0u : 0xffffffffu;
    return Select(state, TypeU32(state), condition, index, ConstantU32(state, fallback));
}

std::uint32_t EmitMemoryElementPointer(SpirvEmitterState& state, const MemoryResourceAccess& access, std::uint32_t index) {
    if (access.kind == ResourceKind::Lds && state.pixelFunctionLdsBuffer) {
        return EmitStorageBufferElementPointer(state, access, EmitAddU32(state, state.ldsBufferBase, index), TypeStorageBufferElementPointer(state));
    }
    if (access.kind == ResourceKind::Lds && LdsInDeviceMemory(state)) {
        return EmitStorageBufferElementPointer(state, access, EmitAddU32(state, state.ldsBufferBase, index), TypeStorageBufferElementPointer(state));
    }
    if (access.kind == ResourceKind::Scratch && ScratchInBuffer(state)) {
        return EmitScratchPoolElementPointer(state, index);
    }
    if (access.kind == ResourceKind::Lds || access.kind == ResourceKind::Scratch) {
        if (access.kind == ResourceKind::Lds && state.requirements.ldsSharedInt64Atomics && !InFunctionStorage(state, access.kind)) {
            return EmitWorkgroupU32ElementPointer(state, access.objectPointer, index);
        }
        const auto pointer = state.module.AllocateId();
        const std::uint32_t storageClass = InFunctionStorage(state, access.kind) ? spv::StorageClassFunction : spv::StorageClassWorkgroup;
        state.module.AddFunction(spv::OpAccessChain, TypeU32ElementPointer(state, storageClass), pointer, access.objectPointer, index);
        return pointer;
    }
    return EmitStorageBufferElementPointer(state, access, index, TypeStorageBufferElementPointer(state));
}

std::uint32_t EmitStorageBufferElementPointer(SpirvEmitterState& state, const MemoryResourceAccess& access, std::uint32_t index, std::uint32_t pointerType) {
    const auto pointer = state.module.AllocateId();
    state.module.AddFunction(spv::OpAccessChain, pointerType, pointer, access.objectPointer, ConstantU32(state, 0), index);
    return pointer;
}
}
