#include "SpirvBackend/SpirvBda.hpp"
#include "SpirvBackend/SpirvMemory/SpirvTypes.hpp"
#include "SpirvBackend/SpirvMemory/SpirvConstants.hpp"
#include "SpirvBackend/SpirvEmitterInstructions.hpp"
#include "DeviceImageTableAbi.hpp"
#include <spirv/unified1/GLSL.std.450.h>
#include <algorithm>
#include <bit>
#include <cstdlib>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace ShaderRecompiler {

std::uint32_t BdaReadAddress(SpirvEmitterState& state, std::uint32_t address, std::uint32_t readable) {
    if (state.bindlessHeaderVariable == 0u) return address;
    const auto word = [&](std::uint32_t index) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, TypeU32(state), value, BdaWord(state, state.bindlessHeaderVariable, ConstantU32(state, index)));
        return Unary(state, spv::OpUConvert, TypeScalarU64(state), value);
    };
    const auto low = word(DeviceImageTableAbi::HeaderTableLow);
    const auto high = word(DeviceImageTableAbi::HeaderTableHigh);
    const auto fallback = Binary(state, spv::OpBitwiseOr, TypeScalarU64(state), low, Binary(state, spv::OpShiftLeftLogical, TypeScalarU64(state), high, BdaConstant(state, 32u)));
    return Select(state, TypeScalarU64(state), readable, address, fallback);
}

namespace {

void EmitBdaOverflowCheck(SpirvEmitterState& state, std::uint32_t address, std::uint32_t bytes, std::uint32_t instruction) {
    const auto overflow = Binary(state, spv::OpUGreaterThan, TypeBool(state), address, BdaConstant(state, std::numeric_limits<std::uint64_t>::max() - bytes));
    EmitIfCondition(state, overflow, [&] { RecordBdaFault(state, address, ConstantU32(state, bytes), instruction, BdaAbi::FaultReason::Overflow); });
    StopBdaInvocationIf(state, overflow);
}

bool BdaCoherent(const SpirvEmitterState& state, const IrValue& inst) {
    const auto index = inst.Flags<MemoryFlags>().index;
    const auto& memory = state.program.Resources().memoryInfo;
    if (index >= memory.size()) return false;
    if (memory[index].coherent) return true;
    return !memory[index].planningOnly && state.program.Metadata().invalidatesCaches &&
           (state.requirements.coherentAddresses || state.requirements.coherentBuffers);
}

enum BdaReadKind : std::uint32_t { BdaReadPlain, BdaReadCoherent, BdaReadCoherentInLoop };
constexpr std::array<BdaReadKind, 3> BdaReadKinds{BdaReadPlain, BdaReadCoherent, BdaReadCoherentInLoop};

BdaReadKind ReadKind(SpirvEmitterState& state, const IrValue& inst) {
    if (!BdaCoherent(state, inst)) return BdaReadPlain;
    return CoherentLoadNeedsBarrier(state) ? BdaReadCoherentInLoop : BdaReadCoherent;
}

bool BdaCoherentAccesses(const SpirvEmitterState& state) {
    const auto& memory = state.program.Resources().memoryInfo;
    if (std::any_of(memory.begin(), memory.end(), [](const MemoryInfo& info) { return info.coherent; })) return true;
    return state.program.Metadata().invalidatesCaches && (state.requirements.coherentAddresses || state.requirements.coherentBuffers);
}

std::uint32_t BdaAccessMask(bool coherent) {
    return spv::MemoryAccessAlignedMask | (coherent ? spv::MemoryAccessVolatileMask : 0u);
}

std::uint32_t BdaAccessMask(const SpirvEmitterState& state, const IrValue& inst) {
    return BdaAccessMask(BdaCoherent(state, inst));
}

bool BdaBytePointers(const SpirvEmitterState& state) {
    return std::ranges::find(state.supportedCapabilities, static_cast<std::uint32_t>(spv::CapabilityStorageBuffer8BitAccess)) != state.supportedCapabilities.end();
}

std::uint32_t TypePhysicalBytePointer(SpirvEmitterState& state) {
    state.module.EmitCapability(spv::CapabilityStorageBuffer8BitAccess);
    state.module.EmitExtension("SPV_KHR_8bit_storage");
    return TypePointer(state, spv::StorageClassPhysicalStorageBuffer, TypeU8(state));
}

bool BdaStorage16Available(const SpirvEmitterState& state) {
    const auto capability = static_cast<std::uint32_t>(spv::CapabilityStorageBuffer16BitAccess);
    return std::find(state.supportedCapabilities.begin(), state.supportedCapabilities.end(), capability) != state.supportedCapabilities.end() &&
           std::find(state.supportedExtensions.begin(), state.supportedExtensions.end(), "SPV_KHR_16bit_storage") != state.supportedExtensions.end();
}

void EnableBdaStorage16(SpirvEmitterState& state) {
    state.module.EmitCapability(spv::CapabilityStorageBuffer16BitAccess);
    state.module.EmitExtension("SPV_KHR_16bit_storage");
}

std::uint32_t BdaHalfwordType(SpirvEmitterState& state) {
    return state.module.Type(spv::OpTypeInt, 16u, 0u);
}

std::uint32_t BdaHalfwordPointer(SpirvEmitterState& state) {
    return TypePointer(state, spv::StorageClassPhysicalStorageBuffer, BdaHalfwordType(state));
}

std::uint32_t BdaAddressHalfwordUnaligned(SpirvEmitterState& state, std::uint32_t address) {
    return Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, TypeScalarU64(state), address, BdaConstant(state, 1u)), BdaConstant(state, 0u));
}

std::uint32_t BdaAddressTwoAligned(SpirvEmitterState& state, std::uint32_t address) {
    return Binary(state, spv::OpIEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, TypeScalarU64(state), address, BdaConstant(state, 3u)), BdaConstant(state, 2u));
}

std::uint32_t BdaPhysicalHalfwordAligned(SpirvEmitterState& state, std::uint32_t physical) {
    const auto mapped = Binary(state, spv::OpINotEqual, TypeBool(state), physical, BdaConstant(state, 0u));
    const auto aligned = Unary(state, spv::OpLogicalNot, TypeBool(state), BdaAddressHalfwordUnaligned(state, physical));
    return Binary(state, spv::OpLogicalAnd, TypeBool(state), mapped, aligned);
}

std::uint32_t BdaPhysicalOdd(SpirvEmitterState& state, std::uint32_t physical) {
    const auto mapped = Binary(state, spv::OpINotEqual, TypeBool(state), physical, BdaConstant(state, 0u));
    return Binary(state, spv::OpLogicalAnd, TypeBool(state), mapped, BdaAddressHalfwordUnaligned(state, physical));
}

std::uint32_t EmitBdaHalfwordLoad(SpirvEmitterState& state, std::uint32_t physical, std::uint32_t accessMask) {
    EnableBdaStorage16(state);
    const auto pointer = state.module.AllocateId();
    state.module.AddFunction(spv::OpConvertUToPtr, BdaHalfwordPointer(state), pointer, physical);
    const auto loaded = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, BdaHalfwordType(state), loaded, pointer, accessMask, 2u);
    return Unary(state, spv::OpUConvert, TypeU32(state), loaded);
}

void EmitBdaHalfwordStore(SpirvEmitterState& state, std::uint32_t physical, std::uint32_t value, std::uint32_t accessMask) {
    EnableBdaStorage16(state);
    const auto pointer = state.module.AllocateId();
    state.module.AddFunction(spv::OpConvertUToPtr, BdaHalfwordPointer(state), pointer, physical);
    const auto half = state.module.AllocateId();
    state.module.AddFunction(spv::OpUConvert, BdaHalfwordType(state), half, value);
    state.module.AddFunction(spv::OpStore, pointer, half, accessMask, 2u);
}

void EmitBdaByteStore(SpirvEmitterState& state, std::uint32_t physical, std::uint32_t value, std::uint32_t accessMask) {
    const auto pointer = state.module.AllocateId();
    state.module.AddFunction(spv::OpConvertUToPtr, TypePhysicalBytePointer(state), pointer, physical);
    const auto byte = state.module.AllocateId();
    state.module.AddFunction(spv::OpUConvert, TypeU8(state), byte, value);
    state.module.AddFunction(spv::OpStore, pointer, byte, accessMask, 1u);
}

void EmitBdaDwordAsHalfwords(SpirvEmitterState& state, std::uint32_t physical, std::uint32_t value, std::uint32_t accessMask) {
    EmitBdaHalfwordStore(state, physical, value, accessMask);
    const auto high = Binary(state, spv::OpShiftRightLogical, TypeU32(state), value, ConstantU32(state, 16u));
    EmitBdaHalfwordStore(state, Binary(state, spv::OpIAdd, TypeScalarU64(state), physical, BdaConstant(state, 2u)), high, accessMask);
}

void EmitBdaDwordAsByteHalfwordByte(SpirvEmitterState& state, std::uint32_t physical, std::uint32_t value, std::uint32_t accessMask) {
    EmitBdaByteStore(state, physical, value, accessMask);
    const auto middle = Binary(state, spv::OpShiftRightLogical, TypeU32(state), value, ConstantU32(state, 8u));
    EmitBdaHalfwordStore(state, Binary(state, spv::OpIAdd, TypeScalarU64(state), physical, BdaConstant(state, 1u)), middle, accessMask);
    const auto high = Binary(state, spv::OpShiftRightLogical, TypeU32(state), value, ConstantU32(state, 24u));
    EmitBdaByteStore(state, Binary(state, spv::OpIAdd, TypeScalarU64(state), physical, BdaConstant(state, 3u)), high, accessMask);
}

void EmitBdaHalfwordAsBytes(SpirvEmitterState& state, std::uint32_t physical, std::uint32_t value, std::uint32_t accessMask) {
    EmitBdaByteStore(state, physical, value, accessMask);
    const auto high = Binary(state, spv::OpShiftRightLogical, TypeU32(state), value, ConstantU32(state, 8u));
    EmitBdaByteStore(state, Binary(state, spv::OpIAdd, TypeScalarU64(state), physical, BdaConstant(state, 1u)), high, accessMask);
}

std::uint32_t EmitBdaProbePhysical(SpirvEmitterState& state, std::uint32_t function, std::uint32_t address, std::uint32_t bytes, std::uint32_t instruction) {
    const auto physical = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionCall, TypeScalarU64(state), physical, function, address, ConstantU32(state, bytes), instruction);
    return physical;
}

std::uint32_t BdaWordAddress(SpirvEmitterState& state, std::uint32_t physical) {
    return Binary(state, spv::OpBitwiseAnd, TypeScalarU64(state), physical, BdaConstant(state, ~std::uint64_t {3u}));
}

std::uint32_t BdaByteShift(SpirvEmitterState& state, std::uint32_t physical) {
    const auto u32 = TypeU32(state);
    const auto lane = Unary(state, spv::OpUConvert, u32, Binary(state, spv::OpBitwiseAnd, TypeScalarU64(state), physical, BdaConstant(state, 3u)));
    return Binary(state, spv::OpShiftLeftLogical, u32, lane, ConstantU32(state, 3u));
}

std::uint32_t LoadPhysicalByte(SpirvEmitterState& state, std::uint32_t physical, std::uint32_t accessMask) {
    const auto u32 = TypeU32(state);
    const auto pointer = state.module.AllocateId();
    const auto loaded = state.module.AllocateId();
    if (BdaBytePointers(state)) {
        state.module.AddFunction(spv::OpConvertUToPtr, TypePhysicalBytePointer(state), pointer, physical);
        state.module.AddFunction(spv::OpLoad, TypeU8(state), loaded, pointer, accessMask, 1u);
        return Unary(state, spv::OpUConvert, u32, loaded);
    }
    state.module.AddFunction(spv::OpConvertUToPtr, TypePhysicalU32Pointer(state), pointer, BdaWordAddress(state, physical));
    state.module.AddFunction(spv::OpAtomicLoad, u32, loaded, pointer, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone));
    return Binary(state, spv::OpBitwiseAnd, u32, Binary(state, spv::OpShiftRightLogical, u32, loaded, BdaByteShift(state, physical)), ConstantU32(state, 0xffu));
}

std::uint32_t EmitBdaByte(SpirvEmitterState& state, std::uint32_t guest, std::uint32_t instruction, std::uint32_t accessMask) {
    const auto physical = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionCall, TypeScalarU64(state), physical, state.bdaPointerFunction, guest, ConstantU32(state, 1u), instruction);
    StopBdaInvocationIf(state, Binary(state, spv::OpIEqual, TypeBool(state), physical, BdaConstant(state, 0u)));
    if (state.bindlessHeaderVariable != 0u) {
        const auto mapped = Binary(state, spv::OpINotEqual, TypeBool(state), physical, BdaConstant(state, 0u));
        return Select(state, TypeU32(state), mapped, LoadPhysicalByte(state, BdaReadAddress(state, physical, mapped), accessMask), ConstantU32(state, 0u));
    }
    if (state.bdaStopsInvocations && (!state.bdaFaultMasksWrites || state.bdaStopValue != 0)) {
        return LoadPhysicalByte(state, physical, accessMask);
    }
    // Unmapped bytes read as zero; the fault is recorded and every invocation reaches the
    // program's barriers.
    const auto mapped = Binary(state, spv::OpINotEqual, TypeBool(state), physical, BdaConstant(state, 0u));
    const auto before = state.currentLabel;
    const auto loadLabel = state.module.AllocateId();
    const auto merge = state.module.AllocateId();
    state.module.AddFunction(spv::OpSelectionMerge, merge, spv::SelectionControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, mapped, loadLabel, merge);
    EmitLabel(state, loadLabel);
    const auto widened = LoadPhysicalByte(state, physical, accessMask);
    state.module.AddFunction(spv::OpBranch, merge);
    EmitLabel(state, merge);
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpPhi, TypeU32(state), value, widened, loadLabel, ConstantU32(state, 0u), before);
    return value;
}

std::uint32_t EmitBdaByteLoop(SpirvEmitterState& state, std::uint32_t address, std::uint32_t count, std::uint32_t instruction, std::uint32_t accessMask) {
    const auto u32 = TypeU32(state);
    const auto entry = state.currentLabel;
    const auto header = state.module.AllocateId();
    const auto body = state.module.AllocateId();
    const auto continuation = state.module.AllocateId();
    const auto merge = state.module.AllocateId();
    const auto byte = state.module.AllocateId();
    const auto result = state.module.AllocateId();
    const auto nextByte = state.module.AllocateId();
    const auto nextResult = state.module.AllocateId();
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, header);
    state.module.AddFunction(spv::OpPhi, u32, byte, ConstantU32(state, 0u), entry, nextByte, continuation);
    state.module.AddFunction(spv::OpPhi, u32, result, ConstantU32(state, 0u), entry, nextResult, continuation);
    const auto more = Binary(state, spv::OpULessThan, TypeBool(state), byte, count);
    state.module.AddFunction(spv::OpLoopMerge, merge, continuation, spv::LoopControlDontUnrollMask);
    state.module.AddFunction(spv::OpBranchConditional, more, body, merge);
    EmitLabel(state, body);
    const auto guest = Binary(state, spv::OpIAdd, TypeScalarU64(state), address, Unary(state, spv::OpUConvert, TypeScalarU64(state), byte));
    const auto value = EmitBdaByte(state, guest, instruction, accessMask);
    state.module.AddFunction(spv::OpBitwiseOr, u32, nextResult, result, Binary(state, spv::OpShiftLeftLogical, u32, value, Binary(state, spv::OpShiftLeftLogical, u32, byte, ConstantU32(state, 3u))));
    state.module.AddFunction(spv::OpBranch, continuation);
    EmitLabel(state, continuation);
    state.module.AddFunction(spv::OpIAdd, u32, nextByte, byte, ConstantU32(state, 1u));
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, merge);
    return result;
}

std::uint32_t EmitBdaBytes(SpirvEmitterState& state, std::uint32_t address, std::uint32_t bytes, std::uint32_t instruction, std::uint32_t accessMask) {
    if (bytes == 1u) return EmitBdaByte(state, address, instruction, accessMask);
    return EmitBdaByteLoop(state, address, ConstantU32(state, bytes), instruction, accessMask);
}

std::uint32_t EmitBdaHalfword(SpirvEmitterState& state, std::uint32_t address, std::uint32_t instruction, std::uint32_t accessMask) {
    if (!BdaStorage16Available(state) || !BdaBytePointers(state) || state.bdaProbeFunction == 0u) return EmitBdaBytes(state, address, 2u, instruction, accessMask);
    const auto aligned = Unary(state, spv::OpLogicalNot, TypeBool(state), BdaAddressHalfwordUnaligned(state, address));
    const auto physical = EmitValueOrDefaultIfCondition(state, aligned, TypeScalarU64(state), BdaConstant(state, 0u), [&] {
        return EmitBdaProbePhysical(state, state.bdaProbeFunction, address, 2u, instruction);
    });
    const auto usable = BdaPhysicalHalfwordAligned(state, physical);
    return EmitValueIfElse(state, usable, TypeU32(state), [&] {
        return EmitBdaHalfwordLoad(state, BdaReadAddress(state, physical, usable), accessMask);
    }, [&] {
        return EmitBdaBytes(state, address, 2u, instruction, accessMask);
    });
}

template<typename TStore>
void EmitBdaWriteAt(SpirvEmitterState& state, std::uint32_t address, std::uint32_t bytes, std::uint32_t instruction, TStore&& store) {
    const auto physical = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionCall, TypeScalarU64(state), physical, state.bdaWritePointerFunction, address, ConstantU32(state, bytes), instruction);
    EmitIfCondition(state, Binary(state, spv::OpINotEqual, TypeBool(state), physical, BdaConstant(state, 0u)), [&] {
        store(physical);
    });
}

void EmitBdaStoreAt(SpirvEmitterState& state, std::uint32_t address, std::uint32_t bytes, std::uint32_t pointerType, std::uint32_t value, std::uint32_t instruction, std::uint32_t accessMask) {
    EmitBdaWriteAt(state, address, bytes, instruction, [&](std::uint32_t physical) {
        const auto pointer = state.module.AllocateId();
        state.module.AddFunction(spv::OpConvertUToPtr, pointerType, pointer, physical);
        state.module.AddFunction(spv::OpStore, pointer, value, accessMask, bytes);
    });
}

void EmitBdaByteStoreAt(SpirvEmitterState& state, std::uint32_t address, std::uint32_t value, std::uint32_t instruction, std::uint32_t accessMask) {
    if (BdaBytePointers(state)) {
        EmitBdaStoreAt(state, address, 1u, TypePhysicalBytePointer(state), Unary(state, spv::OpUConvert, TypeU8(state), value), instruction, accessMask);
        return;
    }
    EmitBdaWriteAt(state, address, 1u, instruction, [&](std::uint32_t physical) {
        const auto u32 = TypeU32(state);
        const auto pointer = state.module.AllocateId();
        state.module.AddFunction(spv::OpConvertUToPtr, TypePhysicalU32Pointer(state), pointer, BdaWordAddress(state, physical));
        const auto shift = BdaByteShift(state, physical);
        const auto placed = Binary(state, spv::OpShiftLeftLogical, u32, Binary(state, spv::OpBitwiseAnd, u32, value, ConstantU32(state, 0xffu)), shift);
        const auto kept = Unary(state, spv::OpNot, u32, Binary(state, spv::OpShiftLeftLogical, u32, ConstantU32(state, 0xffu), shift));
        AtomicUpdate(state, pointer, ResourceKind::Buffer, [&](std::uint32_t current) { return Binary(state, spv::OpBitwiseOr, u32, Binary(state, spv::OpBitwiseAnd, u32, current, kept), placed); });
    });
}

std::uint32_t BdaAddressUnaligned(SpirvEmitterState& state, std::uint32_t address) {
    return Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, TypeScalarU64(state), address, BdaConstant(state, 3u)), BdaConstant(state, 0u));
}

std::uint32_t AddBdaSignedOffset(SpirvEmitterState& state, std::uint32_t address, std::uint32_t offset, std::uint32_t instruction) {
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto boolean = TypeBool(state);
    const auto negative = Binary(state, spv::OpSLessThan, boolean, offset, ConstantU32(state, 0u));
    const auto magnitude = Unary(state, spv::OpUConvert, u64, Select(state, u32, negative, Binary(state, spv::OpISub, u32, ConstantU32(state, 0u), offset), offset));
    const auto sum = Binary(state, spv::OpIAdd, u64, address, magnitude);
    const auto result = Select(state, u64, negative, Binary(state, spv::OpISub, u64, address, magnitude), sum);
    const auto overflow = Select(state, boolean, negative, Binary(state, spv::OpUGreaterThan, boolean, magnitude, address), Binary(state, spv::OpULessThan, boolean, sum, address));
    EmitIfCondition(state, overflow, [&] { RecordBdaFault(state, address, ConstantU32(state, 0u), instruction, BdaAbi::FaultReason::Overflow); });
    StopBdaInvocationIf(state, overflow);
    return result;
}

std::uint32_t BdaSpanReadResultType(SpirvEmitterState& state, bool reportsFault) {
    const auto values = TypeU32Vector(state, 4);
    return reportsFault ? state.module.Type(spv::OpTypeStruct, values, TypeU32(state)) : values;
}

std::uint32_t DefineBdaSpanLoadFunction(SpirvEmitterState& state, bool coherent) {
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto values = TypeU32Vector(state, 4);
    const auto function = state.module.AllocateId();
    state.module.AddName(function, std::string("load_bda_span") + (coherent ? "_coherent" : ""));
    state.module.AddFunction(spv::OpFunction, values, function, spv::FunctionControlDontInlineMask, state.module.Type(spv::OpTypeFunction, values, u64, u32, u32));
    const auto physical = state.module.AllocateId();
    const auto firstBytes = state.module.AllocateId();
    const auto used = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionParameter, u64, physical);
    state.module.AddFunction(spv::OpFunctionParameter, u32, firstBytes);
    state.module.AddFunction(spv::OpFunctionParameter, u32, used);
    EmitLabel(state, state.module.AllocateId());
    std::array<std::uint32_t, 4> loaded{};
    for (std::uint32_t dword = 0; dword < 4u; ++dword) {
        const auto isUsed = Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, u32, used, ConstantU32(state, 1u << dword)), ConstantU32(state, 0u));
        const auto load = [&] {
            const auto delta = Unary(state, spv::OpUConvert, u64, Binary(state, spv::OpISub, u32, ConstantU32(state, dword * 4u), firstBytes));
            const auto pointer = state.module.AllocateId();
            state.module.AddFunction(spv::OpConvertUToPtr, TypePhysicalU32Pointer(state), pointer, BdaReadAddress(state, Binary(state, spv::OpIAdd, u64, physical, delta), isUsed));
            const auto value = state.module.AllocateId();
            if (coherent) state.module.AddFunction(spv::OpAtomicLoad, u32, value, pointer, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, 0u));
            else state.module.AddFunction(spv::OpLoad, u32, value, pointer, BdaAccessMask(coherent), 4u);
            return value;
        };
        loaded[dword] = state.bindlessHeaderVariable != 0u ? Select(state, u32, isUsed, load(), ConstantU32(state, 0u)) : EmitValueOrZeroIfCondition(state, isUsed, load);
    }
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, values, result, loaded[0], loaded[1], loaded[2], loaded[3]);
    state.module.AddFunction(spv::OpReturnValue, result);
    state.module.AddFunction(spv::OpFunctionEnd);
    return function;
}

std::uint32_t DefineBdaSpanReadFunction(SpirvEmitterState& state, BdaReadKind kind, std::uint32_t loader) {
    const bool coherent = kind != BdaReadPlain;
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto boolean = TypeBool(state);
    const auto values = TypeU32Vector(state, 4);
    const auto zero = ConstantU32(state, 0u);
    const bool stops = state.bdaStopsInvocations;
    const auto result = BdaSpanReadResultType(state, stops);
    const auto reader = state.bdaDwordReadFunctions[stops][kind];
    const auto function = state.module.AllocateId();
    state.module.AddName(function, std::string("read_bda_span") + (stops ? "_stop" : "") + (coherent ? "_coherent" : "") + (kind == BdaReadCoherentInLoop ? "_loop" : ""));
    state.module.AddFunction(spv::OpFunction, result, function, state.bdaSpanReadInline ? spv::FunctionControlInlineMask : spv::FunctionControlDontInlineMask, state.module.Type(spv::OpTypeFunction, result, u64, u32, u32, u32));
    const auto address = state.module.AllocateId();
    const auto offset = state.module.AllocateId();
    const auto used = state.module.AllocateId();
    const auto instruction = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionParameter, u64, address);
    state.module.AddFunction(spv::OpFunctionParameter, u32, offset);
    state.module.AddFunction(spv::OpFunctionParameter, u32, used);
    state.module.AddFunction(spv::OpFunctionParameter, u32, instruction);
    EmitLabel(state, state.module.AllocateId());
    const auto first = Select(state, u32, Binary(state, spv::OpIEqual, boolean, used, zero), zero, EmitGlsl<GLSLstd450FindILsb, IrType::U32>(state, used));
    const auto last = EmitGlsl<GLSLstd450FindUMsb, IrType::U32>(state, used);
    const auto firstBytes = Binary(state, spv::OpShiftLeftLogical, u32, first, ConstantU32(state, 2u));
    const auto firstAddress = AddBdaSignedOffset(state, address, Binary(state, spv::OpIAdd, u32, offset, firstBytes), instruction);
    const auto span = Binary(state, spv::OpISub, u32, Binary(state, spv::OpShiftLeftLogical, u32, Binary(state, spv::OpIAdd, u32, last, ConstantU32(state, 1u)), ConstantU32(state, 2u)), firstBytes);
    const auto physical = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionCall, u64, physical, state.bdaProbeFunction, firstAddress, span, instruction);
    const auto mapped = Binary(state, spv::OpINotEqual, boolean, physical, BdaConstant(state, 0u));
    const auto wide = Binary(state, spv::OpLogicalAnd, boolean, mapped, Unary(state, spv::OpLogicalNot, boolean, BdaAddressUnaligned(state, physical)));
    const auto isUsed = [&](std::uint32_t dword) {
        return Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, used, ConstantU32(state, 1u << dword)), zero);
    };
    const auto composite = [&](const std::array<std::uint32_t, 4>& parts) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, values, value, parts[0], parts[1], parts[2], parts[3]);
        return value;
    };
    const auto loaded = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionCall, values, loaded, loader, physical, firstBytes, Select(state, u32, wide, used, zero));
    const auto read = EmitValueIfElse(state, wide, values, [&] { return loaded; }, [&] {
        const auto entry = state.currentLabel;
        const auto header = state.module.AllocateId();
        const auto body = state.module.AllocateId();
        const auto continuation = state.module.AllocateId();
        const auto merge = state.module.AllocateId();
        const auto dword = state.module.AllocateId();
        const auto gathered = state.module.AllocateId();
        const auto nextDword = state.module.AllocateId();
        const auto nextGathered = state.module.AllocateId();
        const auto zeros = state.module.Constant(spv::OpConstantComposite, values, zero, zero, zero, zero);
        state.module.AddFunction(spv::OpBranch, header);
        EmitLabel(state, header);
        state.module.AddFunction(spv::OpPhi, u32, dword, zero, entry, nextDword, continuation);
        state.module.AddFunction(spv::OpPhi, values, gathered, zeros, entry, nextGathered, continuation);
        const auto more = Binary(state, spv::OpULessThan, boolean, dword, ConstantU32(state, 4u));
        state.module.AddFunction(spv::OpLoopMerge, merge, continuation, spv::LoopControlMaskNone);
        state.module.AddFunction(spv::OpBranchConditional, more, body, merge);
        EmitLabel(state, body);
        const auto used32 = Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, used, Binary(state, spv::OpShiftLeftLogical, u32, ConstantU32(state, 1u), dword)), zero);
        const auto value = EmitValueOrZeroIfCondition(state, used32, [&] {
            const auto isFirst = Binary(state, spv::OpIEqual, boolean, first, dword);
            const auto dwordAddress = EmitValueIfElse(state, isFirst, u64, [&] { return firstAddress; }, [&] {
                return AddBdaSignedOffset(state, address, Binary(state, spv::OpIAdd, u32, offset, Binary(state, spv::OpShiftLeftLogical, u32, dword, ConstantU32(state, 2u))), instruction);
            });
            const auto pair = state.module.AllocateId();
            state.module.AddFunction(spv::OpFunctionCall, TypeU32Vector(state, 2), pair, reader, dwordAddress, instruction);
            if (stops) {
                const auto stopped = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeExtract, u32, stopped, pair, 1u);
                StopBdaInvocationIf(state, Binary(state, spv::OpINotEqual, boolean, stopped, zero));
            }
            const auto loaded = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, u32, loaded, pair, 0u);
            return loaded;
        });
        state.module.AddFunction(spv::OpVectorInsertDynamic, values, nextGathered, gathered, value, dword);
        state.module.AddFunction(spv::OpBranch, continuation);
        EmitLabel(state, continuation);
        state.module.AddFunction(spv::OpIAdd, u32, nextDword, dword, ConstantU32(state, 1u));
        state.module.AddFunction(spv::OpBranch, header);
        EmitLabel(state, merge);
        return gathered;
    });
    auto returned = read;
    if (stops) {
        returned = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, result, returned, read, zero);
    }
    state.module.AddFunction(spv::OpReturnValue, returned);
    state.module.AddFunction(spv::OpFunctionEnd);
    return function;
}

}

void DefineBdaDwordReadFunctions(SpirvEmitterState& state) {
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto pair = TypeU32Vector(state, 2);
    const auto type = state.module.Type(spv::OpTypeFunction, pair, u64, u32);
    const bool coherentAccesses = BdaCoherentAccesses(state);
    const bool stops = state.bdaStopsInvocations;
    const bool masksWrites = state.bdaFaultMasksWrites;
    const bool reportsFault = stops || masksWrites;
    state.bdaFaultMasksWrites = false;
    if (reportsFault) state.bdaStopValue = state.module.Constant(spv::OpConstantComposite, pair, ConstantU32(state, 0u), ConstantU32(state, 1u));
    for (const bool stop : {false, true}) {
        for (const auto kind : BdaReadKinds) {
            const bool coherent = kind != BdaReadPlain;
            if ((stop && !reportsFault) || (coherent && !coherentAccesses) || (kind == BdaReadCoherentInLoop && !state.coherentLoopLoadBarriers)) continue;
            const auto function = state.module.AllocateId();
            state.module.AddName(function, std::string("read_bda_dword_bytes") + (stop ? "_stop" : "") + (coherent ? "_coherent" : "") + (kind == BdaReadCoherentInLoop ? "_loop" : ""));
            state.module.AddFunction(spv::OpFunction, pair, function, spv::FunctionControlDontInlineMask, type);
            const auto address = state.module.AllocateId();
            const auto instruction = state.module.AllocateId();
            state.module.AddFunction(spv::OpFunctionParameter, u64, address);
            state.module.AddFunction(spv::OpFunctionParameter, u32, instruction);
            EmitLabel(state, state.module.AllocateId());
            state.bdaStopsInvocations = stop;
            EmitBdaOverflowCheck(state, address, 4u, instruction);
            std::uint32_t value = 0;
            if (coherent && state.bdaProbeFunction != 0) {
                const auto u64t = TypeScalarU64(state);
                const auto physical = state.module.AllocateId();
                state.module.AddFunction(spv::OpFunctionCall, u64t, physical, state.bdaProbeFunction, address, ConstantU32(state, 4u), instruction);
                const auto usable = Binary(state, spv::OpLogicalAnd, TypeBool(state), Binary(state, spv::OpINotEqual, TypeBool(state), physical, BdaConstant(state, 0u)), Binary(state, spv::OpIEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, u64t, physical, BdaConstant(state, 3u)), BdaConstant(state, 0u)));
                const auto atomicLabel = state.module.AllocateId();
                const auto byteLabel = state.module.AllocateId();
                const auto byteExit = state.module.AllocateId();
                const auto merge = state.module.AllocateId();
                state.module.AddFunction(spv::OpSelectionMerge, merge, spv::SelectionControlMaskNone);
                state.module.AddFunction(spv::OpBranchConditional, usable, atomicLabel, byteLabel);
                EmitLabel(state, atomicLabel);
                const auto pointer = state.module.AllocateId();
                state.module.AddFunction(spv::OpConvertUToPtr, TypePhysicalU32Pointer(state), pointer, physical);
                const auto atomicValue = state.module.AllocateId();
                state.module.AddFunction(spv::OpAtomicLoad, u32, atomicValue, pointer, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, 0u));
                state.module.AddFunction(spv::OpBranch, merge);
                EmitLabel(state, byteLabel);
                if (kind == BdaReadCoherentInLoop) EmitCoherentLoadBarrier(state);
                const auto byteValue = EmitBdaBytes(state, address, 4u, instruction, BdaAccessMask(coherent));
                state.module.AddFunction(spv::OpBranch, byteExit);
                EmitLabel(state, byteExit);
                state.module.AddFunction(spv::OpBranch, merge);
                EmitLabel(state, merge);
                value = state.module.AllocateId();
                state.module.AddFunction(spv::OpPhi, u32, value, atomicValue, atomicLabel, byteValue, byteExit);
            } else {
                if (kind == BdaReadCoherentInLoop) EmitCoherentLoadBarrier(state);
                value = EmitBdaBytes(state, address, 4u, instruction, BdaAccessMask(coherent));
            }
            const auto result = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeConstruct, pair, result, value, ConstantU32(state, 0u));
            state.module.AddFunction(spv::OpReturnValue, result);
            state.module.AddFunction(spv::OpFunctionEnd);
            state.bdaDwordReadFunctions[stop][kind] = function;
        }
    }
    state.bdaStopsInvocations = stops;
    state.bdaFaultMasksWrites = masksWrites;
    state.bdaStopValue = 0;
}

void DefineBdaSpanReadFunctions(SpirvEmitterState& state) {
    if (state.bdaProbeFunction == 0) return;
    const bool coherentAccesses = BdaCoherentAccesses(state);
    const bool stops = state.bdaStopsInvocations;
    const bool masksWrites = state.bdaFaultMasksWrites;
    const bool reportsFault = stops || masksWrites;
    state.bdaFaultMasksWrites = false;
    const auto zero = ConstantU32(state, 0u);
    std::array<std::uint32_t, 2> loaders{};
    for (const bool coherent : {false, true}) {
        if (!coherent || coherentAccesses) loaders[coherent] = DefineBdaSpanLoadFunction(state, coherent);
    }
    for (const bool stop : {false, true}) {
        if (stop && !reportsFault) continue;
        state.bdaStopsInvocations = stop;
        state.bdaStopValue = stop ? state.module.Constant(spv::OpConstantComposite, BdaSpanReadResultType(state, stop), state.module.Constant(spv::OpConstantComposite, TypeU32Vector(state, 4), zero, zero, zero, zero), ConstantU32(state, 1u)) : 0u;
        for (const auto kind : BdaReadKinds) {
            const bool coherent = kind != BdaReadPlain;
            if ((coherent && !coherentAccesses) || (kind == BdaReadCoherentInLoop && !state.coherentLoopLoadBarriers)) continue;
            state.bdaSpanReadFunctions[stop][kind] = DefineBdaSpanReadFunction(state, kind, loaders[coherent]);
        }
    }
    state.bdaStopsInvocations = stops;
    state.bdaFaultMasksWrites = masksWrites;
    state.bdaStopValue = 0;
}

std::uint32_t EmitBdaGuardedDwordRead(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t address, std::uint32_t enable) {
    auto& state = ctx.state;
    if (state.bdaProbeFunction == 0) return EmitValueOrZeroIfCondition(state, enable, [&] { return EmitBdaRead(ctx, inst, address, 32u); });
    const bool reportsFault = state.bdaStopsInvocations || state.bdaFaultMasksWrites;
    const auto function = state.bdaSpanReadFunctions[reportsFault][ReadKind(state, inst)];
    if (function == 0) ctx.Fail(inst, "BDA span read function is missing");
    const auto u32 = TypeU32(state);
    const auto used = Select(state, u32, enable, ConstantU32(state, 1u), ConstantU32(state, 0u));
    const auto read = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionCall, BdaSpanReadResultType(state, reportsFault), read, function, address, ConstantU32(state, 0u), used, BdaInstructionPc(state, inst));
    const auto value = state.module.AllocateId();
    if (!reportsFault) {
        state.module.AddFunction(spv::OpCompositeExtract, u32, value, read, 0u);
        return value;
    }
    const auto stopped = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, u32, stopped, read, 1u);
    StopBdaInvocationIf(state, Binary(state, spv::OpINotEqual, TypeBool(state), stopped, ConstantU32(state, 0u)));
    state.module.AddFunction(spv::OpCompositeExtract, u32, value, read, 0u, 0u);
    return value;
}

// APS5_BDA_BYTE_READS=1 restores one lookup and one byte load per byte for every read.
bool BdaByteReadsForced() {
    static const bool forced = std::getenv("APS5_BDA_BYTE_READS") != nullptr;
    return forced;
}

std::uint32_t UsedBdaDwords(const IrValue& inst, std::uint32_t dwords) {
    const auto all = (1u << dwords) - 1u;
    if (dwords == 1u) return all;
    std::uint32_t used = 0;
    for (const IrValue* user : inst.Uses()) {
        const auto opcode = user->Opcode();
        if (opcode != IrOpcode::CompositeExtractU32x2 && opcode != IrOpcode::CompositeExtractU32x3 && opcode != IrOpcode::CompositeExtractU32x4) return all;
        const IrValue* index = user->ArgumentCount() > 1u ? user->Argument(1) : nullptr;
        if (index == nullptr || !index->HasImmediate() || index->ImmediateU32() >= dwords) return all;
        used |= 1u << index->ImmediateU32();
    }
    return used;
}

bool RoutesApertures(const SpirvEmitterState& state, const MemoryInfo& mem) {
    return mem.kind == ResourceKind::Flat && state.program.Resources().stage == IrShaderStage::Compute;
}

std::uint32_t BdaInstructionPc(SpirvEmitterState& state, const IrValue& inst) {
    return state.bdaPcOverride != 0u ? state.bdaPcOverride : ConstantU32(state, inst.Flags<MemoryFlags>().pc);
}

std::uint32_t AddBdaAddress(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t address, std::uint32_t offset, bool subtract) {
    auto& state = ctx.state;
    const auto result = Binary(state, subtract ? spv::OpISub : spv::OpIAdd, TypeScalarU64(state), address, offset);
    const auto overflow = subtract ? Binary(state, spv::OpUGreaterThan, TypeBool(state), offset, address) : Binary(state, spv::OpULessThan, TypeBool(state), result, address);
    EmitIfCondition(state, overflow, [&] { RecordBdaFault(state, address, ConstantU32(state, 0u), BdaInstructionPc(state, inst), BdaAbi::FaultReason::Overflow); });
    StopBdaInvocationIf(state, overflow);
    return result;
}

std::uint32_t AddBdaImmediate(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t address, std::int32_t immediate) {
    if (immediate == 0) {
        return address;
    }
    const auto magnitude = immediate < 0 ? -static_cast<std::int64_t>(immediate) : static_cast<std::int64_t>(immediate);
    return AddBdaAddress(ctx, inst, address, BdaConstant(ctx.state, static_cast<std::uint64_t>(magnitude)), immediate < 0);
}

void ValidateBdaTarget(const IrProgram& program, const SpirvTargetOptions& target) {
    if (program.Info().usesFaultBuffer && target.bdaAbiVersion != BdaAbi::Version) throw std::runtime_error("the fault buffer needs the BDA fault ABI, which the target lacks");
    if (!program.Info().usesDma) return;
    if (target.bdaAbiVersion != BdaAbi::Version) throw std::runtime_error("unsupported BDA ABI version");
    for (const auto capability : {spv::CapabilityInt64, spv::CapabilityPhysicalStorageBufferAddresses}) {
        if (std::find(target.supportedCapabilities.begin(), target.supportedCapabilities.end(), static_cast<std::uint32_t>(capability)) == target.supportedCapabilities.end()) throw std::runtime_error("BDA requires unsupported SPIR-V capability " + std::to_string(capability));
    }
    if (std::find(target.supportedExtensions.begin(), target.supportedExtensions.end(), "SPV_KHR_physical_storage_buffer") == target.supportedExtensions.end()) throw std::runtime_error("BDA requires unsupported extension SPV_KHR_physical_storage_buffer");
}

bool BdaInvocationsMayStop(const IrProgram& program) {
    const bool pixel = program.Resources().stage == IrShaderStage::Pixel;
    for (const auto* block : program.BlockOrder()) {
        for (const auto* instruction : block->Instructions()) {
            const auto opcode = instruction->Opcode();
            if (opcode == IrOpcode::Barrier) return false;
            if (pixel && (opcode == IrOpcode::ReadLane || opcode == IrOpcode::WriteLane)) return false;
        }
    }
    return true;
}

namespace {

constexpr std::size_t MaxBdaAnchors = 4;
constexpr std::uint64_t BdaAnchorAddressLimit = ~std::uint64_t{0} << 32u;
constexpr std::uint64_t BdaAnchorSpanLimit = std::uint64_t{1} << 62u;

std::optional<std::pair<std::uint32_t, std::uint32_t>> UserDataBase(const SpirvEmitterState& state, const IrValue& inst) {
    if (AddressOpcodeInfoOf(inst.Opcode()).access != AddressAccess::Read || inst.ArgumentCount() < 2u) return std::nullopt;
    const auto index = inst.Flags<MemoryFlags>().index;
    const auto& memory = state.program.Resources().memoryInfo;
    if (index >= memory.size()) return std::nullopt;
    const auto& info = memory[index];
    if (info.kind != ResourceKind::ScalarAddress && info.kind != ResourceKind::Flat && info.kind != ResourceKind::Global) return std::nullopt;
    if (info.planningOnly || info.addressIsFull || RoutesApertures(state, info)) return std::nullopt;
    const IrValue* handle = inst.Argument(0) != nullptr ? inst.Argument(0)->Resolve() : nullptr;
    if (handle == nullptr || handle->Opcode() != IrOpcode::GetAddressResource || handle->ArgumentCount() != 2u) return std::nullopt;
    const auto userData = [](const IrValue* value) -> std::optional<std::uint32_t> {
        value = value != nullptr ? value->Resolve() : nullptr;
        if (value == nullptr || value->Opcode() != IrOpcode::GetUserData || value->ArgumentCount() == 0u || value->Argument(0) == nullptr) return std::nullopt;
        return value->Argument(0)->Register().index;
    };
    const auto low = userData(handle->Argument(0));
    const auto high = userData(handle->Argument(1));
    if (!low || !high) return std::nullopt;
    return std::pair{*low, *high};
}

std::uint32_t EmitElectedBdaRange(SpirvEmitterState& state, std::uint32_t type, std::uint32_t zero, const std::function<std::uint32_t()>& search) {
    const auto elected = state.module.AllocateId();
    state.module.AddFunction(spv::OpGroupNonUniformElect, TypeBool(state), elected, ConstantU32(state, spv::ScopeSubgroup));
    const auto before = state.currentLabel;
    const auto electedLabel = state.module.AllocateId();
    const auto merge = state.module.AllocateId();
    state.module.AddFunction(spv::OpSelectionMerge, merge, spv::SelectionControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, elected, electedLabel, merge);
    EmitLabel(state, electedLabel);
    const auto found = search();
    const auto electedExit = state.currentLabel;
    state.module.AddFunction(spv::OpBranch, merge);
    EmitLabel(state, merge);
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpPhi, type, value, found, electedExit, zero, before);
    const auto u64 = TypeScalarU64(state);
    const auto pair = TypeU32Vector(state, 2);
    std::array<std::uint32_t, 3> parts{};
    for (std::uint32_t component = 0; component < parts.size(); ++component) {
        const auto part = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u64, part, value, component);
        const auto shared = state.module.AllocateId();
        state.module.AddFunction(spv::OpGroupNonUniformBroadcastFirst, pair, shared, ConstantU32(state, spv::ScopeSubgroup), Unary(state, spv::OpBitcast, pair, part));
        parts[component] = Unary(state, spv::OpBitcast, u64, shared);
    }
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, type, result, parts[0], parts[1], parts[2]);
    return result;
}

bool ScalarAddressRead(const SpirvEmitterState& state, const IrValue& inst) {
    const auto index = inst.Flags<MemoryFlags>().index;
    const auto& memory = state.program.Resources().memoryInfo;
    return index < memory.size() && memory[index].kind == ResourceKind::ScalarAddress;
}

std::uint32_t BdaAnchorHolds(SpirvEmitterState& state, const SpirvEmitterState::BdaAnchor& anchor, std::uint32_t anchorOffset, std::uint32_t low, std::int32_t immediate, std::uint32_t bytes, std::uint32_t& translated) {
    const auto u64 = TypeScalarU64(state);
    const auto boolean = TypeBool(state);
    auto offset = Binary(state, spv::OpIAdd, u64, anchorOffset, Unary(state, spv::OpUConvert, u64, low));
    if (immediate != 0) offset = Binary(state, spv::OpIAdd, u64, offset, BdaConstant(state, static_cast<std::uint64_t>(static_cast<std::int64_t>(immediate))));
    const auto width = BdaConstant(state, bytes);
    const auto fits = Binary(state, spv::OpUGreaterThanEqual, boolean, anchor.size, width);
    const auto inside = Binary(state, spv::OpULessThanEqual, boolean, offset, Binary(state, spv::OpISub, u64, anchor.size, width));
    translated = Binary(state, spv::OpIAdd, u64, anchor.device, offset);
    return Binary(state, spv::OpLogicalAnd, boolean, fits, inside);
}

}

void CollectBdaAnchors(SpirvEmitterState& state) {
    state.bdaAnchors.clear();
    if (!state.program.Info().usesDma || state.bdaProbeFunction == 0) return;
    std::vector<std::pair<std::pair<std::uint32_t, std::uint32_t>, std::size_t>> bases;
    for (const IrValue* inst : BdaReadSites(state)) {
        const auto base = UserDataBase(state, *inst);
        if (!base) continue;
        const auto found = std::find_if(bases.begin(), bases.end(), [&](const auto& entry) { return entry.first == *base; });
        if (found != bases.end()) ++found->second;
        else bases.push_back({*base, 1u});
    }
    std::stable_sort(bases.begin(), bases.end(), [](const auto& left, const auto& right) { return left.second > right.second; });
    for (const auto& [base, reads] : bases) {
        if (reads < 2u || state.bdaAnchors.size() == MaxBdaAnchors) break;
        state.bdaAnchors.push_back({base.first, base.second});
    }
}

void EmitBdaAnchorRange(SpirvEmitterState& state, SpirvEmitterState::BdaAnchor& anchor, std::uint32_t base) {
    if (state.bdaAnchorFunction == 0) throw std::runtime_error("the BDA anchor search function is missing");
    const auto u64 = TypeScalarU64(state);
    const auto boolean = TypeBool(state);
    const auto rangeType = state.module.Type(spv::OpTypeVector, u64, 3u);
    const auto search = [&] {
        const auto range = state.module.AllocateId();
        state.module.AddFunction(spv::OpFunctionCall, rangeType, range, state.bdaAnchorFunction, base, ConstantU32(state, 1u), ConstantU32(state, 0u));
        return range;
    };
    const auto zero = state.module.Constant(spv::OpConstantComposite, rangeType, BdaConstant(state, 0u), BdaConstant(state, 0u), BdaConstant(state, 0u));
    const auto range = state.requirements.subgroupBallot ? EmitElectedBdaRange(state, rangeType, zero, search) : search();
    const auto extract = [&](std::uint32_t component) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u64, value, range, component);
        return value;
    };
    const auto begin = extract(0u);
    const auto end = extract(1u);
    anchor.device = extract(2u);
    anchor.offset = Binary(state, spv::OpISub, u64, base, begin);
    anchor.dwordOffset = Binary(state, spv::OpISub, u64, Binary(state, spv::OpBitwiseAnd, u64, base, BdaConstant(state, ~std::uint64_t{3})), begin);
    const auto span = Binary(state, spv::OpISub, u64, end, begin);
    const auto deviceEnd = Binary(state, spv::OpIAdd, u64, anchor.device, span);
    auto usable = Binary(state, spv::OpLogicalAnd, boolean, Binary(state, spv::OpINotEqual, boolean, anchor.device, BdaConstant(state, 0u)), Binary(state, spv::OpUGreaterThan, boolean, deviceEnd, anchor.device));
    usable = Binary(state, spv::OpLogicalAnd, boolean, usable, Binary(state, spv::OpULessThanEqual, boolean, end, BdaConstant(state, BdaAnchorAddressLimit)));
    usable = Binary(state, spv::OpLogicalAnd, boolean, usable, Binary(state, spv::OpULessThanEqual, boolean, span, BdaConstant(state, BdaAnchorSpanLimit)));
    anchor.size = Select(state, u64, usable, span, BdaConstant(state, 0u));
}

void EmitBdaAnchors(SpirvEmitterState& state) {
    if (state.bdaAnchors.empty()) return;
    const auto u64 = TypeScalarU64(state);
    for (auto& anchor : state.bdaAnchors) {
        const auto low = Unary(state, spv::OpUConvert, u64, EmitGetUserData(state, static_cast<ScalarReg>(anchor.lowRegister)));
        const auto high = Unary(state, spv::OpUConvert, u64, EmitGetUserData(state, static_cast<ScalarReg>(anchor.highRegister)));
        EmitBdaAnchorRange(state, anchor, Binary(state, spv::OpBitwiseOr, u64, low, Binary(state, spv::OpShiftLeftLogical, u64, high, BdaConstant(state, 32u))));
    }
}

const SpirvEmitterState::BdaAnchor* FindBdaAnchor(const SpirvEmitterState& state, const IrValue& inst) {
    if (state.bdaAnchors.empty()) return nullptr;
    const auto base = UserDataBase(state, inst);
    if (!base) return nullptr;
    for (const auto& anchor : state.bdaAnchors) {
        const bool emitted = anchor.size != 0u;
        if (emitted && anchor.lowRegister == base->first && anchor.highRegister == base->second) return &anchor;
    }
    return nullptr;
}

std::array<std::uint32_t, 4> EmitAnchoredBdaRead(SpirvEmitterState& state, const IrValue& inst, const SpirvEmitterState::BdaAnchor& anchor, std::uint32_t low, std::int32_t immediate, std::uint32_t bits, std::uint32_t dwords, std::uint32_t usedDwords, const std::function<std::array<std::uint32_t, 4>()>& lookup) {
    if (bits != 8u && bits != 16u && bits != 32u) throw std::runtime_error("unsupported anchored BDA read width");
    if (bits == 32u && (dwords == 0u || dwords > 4u)) throw std::runtime_error("unsupported anchored BDA read dword count");
    const auto used = bits != 32u ? 1u : usedDwords != 0u ? usedDwords : UsedBdaDwords(inst, dwords);
    if (used == 0u) return lookup();
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto boolean = TypeBool(state);
    std::uint32_t first = 0;
    std::uint32_t last = 0;
    std::uint32_t bytes = bits / 8u;
    if (bits == 32u) {
        first = static_cast<std::uint32_t>(std::countr_zero(used));
        last = 31u - static_cast<std::uint32_t>(std::countl_zero(used));
        bytes = (last - first + 1u) * 4u;
    }
    std::uint32_t translated = 0;
    const auto anchorOffset = ScalarAddressRead(state, inst) ? anchor.dwordOffset : anchor.offset;
    const bool nativeHalf = bits == 16u && BdaStorage16Available(state) && BdaBytePointers(state);
    auto direct = BdaAnchorHolds(state, anchor, anchorOffset, low, static_cast<std::int32_t>(static_cast<std::uint32_t>(immediate) + first * 4u), bytes, translated);
    if (bits == 32u) direct = Binary(state, spv::OpLogicalAnd, boolean, direct, Unary(state, spv::OpLogicalNot, boolean, BdaAddressUnaligned(state, translated)));
    const auto directLabel = state.module.AllocateId();
    const auto lookupLabel = state.module.AllocateId();
    const auto merge = state.module.AllocateId();
    state.module.AddFunction(spv::OpSelectionMerge, merge, spv::SelectionControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, direct, directLabel, lookupLabel);
    EmitLabel(state, directLabel);
    std::array<std::uint32_t, 4> directValues{};
    const bool coherent = BdaCoherent(state, inst);
    if (bits == 32u) {
        for (std::uint32_t dword = first; dword <= last; ++dword) {
            if ((used & (1u << dword)) == 0u) continue;
            const auto element = dword == first ? translated : Binary(state, spv::OpIAdd, u64, translated, BdaConstant(state, (dword - first) * 4u));
            const auto pointer = state.module.AllocateId();
            state.module.AddFunction(spv::OpConvertUToPtr, TypePhysicalU32Pointer(state), pointer, element);
            directValues[dword] = state.module.AllocateId();
            if (coherent) state.module.AddFunction(spv::OpAtomicLoad, u32, directValues[dword], pointer, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, 0u));
            else state.module.AddFunction(spv::OpLoad, u32, directValues[dword], pointer, BdaAccessMask(false), 4u);
        }
    } else {
        if (coherent) EmitCoherentLoadBarrier(state);
        const auto byteLoads = [&] {
            auto value = ConstantU32(state, 0u);
            for (std::uint32_t byte = 0; byte < bytes; ++byte) {
                const auto element = byte == 0u ? translated : Binary(state, spv::OpIAdd, u64, translated, BdaConstant(state, byte));
                const auto loaded = LoadPhysicalByte(state, element, BdaAccessMask(coherent || bits == 16u));
                value = Binary(state, spv::OpBitwiseOr, u32, value, Binary(state, spv::OpShiftLeftLogical, u32, loaded, ConstantU32(state, byte * 8u)));
            }
            return value;
        };
        if (nativeHalf) {
            const auto aligned = Unary(state, spv::OpLogicalNot, boolean, BdaAddressHalfwordUnaligned(state, translated));
            directValues[0] = EmitValueIfElse(state, aligned, u32, [&] {
                return EmitBdaHalfwordLoad(state, translated, BdaAccessMask(coherent));
            }, byteLoads);
        } else {
            directValues[0] = byteLoads();
        }
    }
    const auto directExit = state.currentLabel;
    state.module.AddFunction(spv::OpBranch, merge);
    EmitLabel(state, lookupLabel);
    const auto lookupValues = lookup();
    const auto lookupExit = state.currentLabel;
    state.module.AddFunction(spv::OpBranch, merge);
    EmitLabel(state, merge);
    std::array<std::uint32_t, 4> values{};
    for (std::uint32_t dword = 0; dword < (bits == 32u ? dwords : 1u); ++dword) {
        if ((used & (1u << dword)) == 0u) {
            values[dword] = ConstantU32(state, 0u);
            continue;
        }
        values[dword] = state.module.AllocateId();
        state.module.AddFunction(spv::OpPhi, u32, values[dword], directValues[dword], directExit, lookupValues[dword], lookupExit);
    }
    return values;
}

std::uint32_t EmitBdaRead(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t address, std::uint32_t bits) {
    auto& state = ctx.state;
    if (bits != 8u && bits != 16u && bits != 32u) ctx.Fail(inst, "unsupported BDA read width");
    if (state.bdaPointerFunction == 0) ctx.Fail(inst, "BDA lookup function is missing");
    if (bits == 32u) return EmitBdaDwordReads(ctx, inst, address, 0u, 1u)[0];
    const auto instruction = BdaInstructionPc(state, inst);
    EmitBdaOverflowCheck(state, address, bits / 8u, instruction);
    if (BdaCoherent(state, inst)) EmitCoherentLoadBarrier(state);
    if (bits == 16u) return EmitBdaHalfword(state, address, instruction, BdaAccessMask(state, inst));
    return EmitBdaBytes(state, address, bits / 8u, instruction, BdaAccessMask(state, inst));
}

std::uint32_t EmitBdaReadBytes(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t address, std::uint32_t bytes) {
    auto& state = ctx.state;
    if (state.bdaPointerFunction == 0) ctx.Fail(inst, "BDA lookup function is missing");
    const auto instruction = BdaInstructionPc(state, inst);
    const auto u64 = TypeScalarU64(state);
    const auto overflow = Binary(state, spv::OpUGreaterThan, TypeBool(state), address, Binary(state, spv::OpISub, u64, BdaConstant(state, std::numeric_limits<std::uint64_t>::max()), Unary(state, spv::OpUConvert, u64, bytes)));
    EmitIfCondition(state, overflow, [&] { RecordBdaFault(state, address, bytes, instruction, BdaAbi::FaultReason::Overflow); });
    StopBdaInvocationIf(state, overflow);
    if (BdaCoherent(state, inst)) EmitCoherentLoadBarrier(state);
    return EmitBdaByteLoop(state, address, bytes, instruction, BdaAccessMask(state, inst));
}

void EmitBdaStoreBarrier(SpirvEmitterState& state) {
    if (state.deviceAtomicWorkgroupMemoryBarriers && state.storageBufferVariable != 0u && state.program.Resources().stage == IrShaderStage::Compute) EmitDeviceAtomicMemoryBarrier(state);
}

namespace {

template<typename TFallback>
void EmitBdaStoreValue(SpirvEmitterState& state, const IrValue& inst, std::uint32_t address, std::uint32_t value, std::uint32_t bits, std::uint32_t instruction, TFallback&& storeBytes) {
    if (bits == 8u) {
        storeBytes();
        return;
    }
    const bool nativeHalf = BdaStorage16Available(state) && BdaBytePointers(state) && state.bdaWriteProbeFunction != 0u;
    const auto accessMask = BdaAccessMask(state, inst);
    if (bits == 16u) {
        if (!nativeHalf) {
            storeBytes();
            return;
        }
        const auto aligned = Unary(state, spv::OpLogicalNot, TypeBool(state), BdaAddressHalfwordUnaligned(state, address));
        const auto physical = EmitBdaProbePhysical(state, state.bdaWriteProbeFunction, address, 2u, instruction);
        const auto usable = Binary(state, spv::OpLogicalAnd, TypeBool(state), aligned, BdaPhysicalHalfwordAligned(state, physical));
        EmitIfCondition(state, usable, [&] { EmitBdaHalfwordStore(state, physical, value, accessMask); });
        const auto mapped = Binary(state, spv::OpINotEqual, TypeBool(state), physical, BdaConstant(state, 0u));
        const auto bytes = Binary(state, spv::OpLogicalAnd, TypeBool(state), mapped, Unary(state, spv::OpLogicalNot, TypeBool(state), usable));
        EmitIfCondition(state, bytes, [&] { EmitBdaHalfwordAsBytes(state, physical, value, accessMask); });
        EmitIfCondition(state, Unary(state, spv::OpLogicalNot, TypeBool(state), mapped), storeBytes);
        return;
    }
    if (nativeHalf) {
        const auto unaligned = BdaAddressUnaligned(state, address);
        const auto twoAligned = BdaAddressTwoAligned(state, address);
        const auto odd = Binary(state, spv::OpLogicalAnd, TypeBool(state), unaligned, Unary(state, spv::OpLogicalNot, TypeBool(state), twoAligned));
        const auto handled = EmitValueOrDefaultIfCondition(state, unaligned, TypeBool(state), ConstantBool(state, false), [&] {
            const auto physical = EmitBdaProbePhysical(state, state.bdaWriteProbeFunction, address, 4u, instruction);
            const auto usableTwo = Binary(state, spv::OpLogicalAnd, TypeBool(state), twoAligned, BdaPhysicalHalfwordAligned(state, physical));
            EmitIfCondition(state, usableTwo, [&] { EmitBdaDwordAsHalfwords(state, physical, value, accessMask); });
            const auto usableOdd = Binary(state, spv::OpLogicalAnd, TypeBool(state), odd, BdaPhysicalOdd(state, physical));
            EmitIfCondition(state, usableOdd, [&] { EmitBdaDwordAsByteHalfwordByte(state, physical, value, accessMask); });
            return Binary(state, spv::OpLogicalOr, TypeBool(state), usableTwo, usableOdd);
        });
        const auto fallback = Binary(state, spv::OpLogicalAnd, TypeBool(state), unaligned, Unary(state, spv::OpLogicalNot, TypeBool(state), handled));
        EmitIfCondition(state, fallback, storeBytes);
        EmitIfCondition(state, Unary(state, spv::OpLogicalNot, TypeBool(state), unaligned), [&] {
            EmitBdaStoreAt(state, address, 4u, TypePhysicalU32Pointer(state), value, instruction, accessMask);
        });
        return;
    }
    const auto unaligned = BdaAddressUnaligned(state, address);
    EmitIfCondition(state, unaligned, storeBytes);
    EmitIfCondition(state, Unary(state, spv::OpLogicalNot, TypeBool(state), unaligned), [&] {
        EmitBdaStoreAt(state, address, 4u, TypePhysicalU32Pointer(state), value, instruction, accessMask);
    });
}

}

void EmitBdaWrite(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t address, std::uint32_t value, std::uint32_t bits) {
    auto& state = ctx.state;
    if (state.bdaWritePointerFunction == 0) ctx.Fail(inst, "BDA write functions are missing");
    const auto instruction = BdaInstructionPc(state, inst);
    if (bits != 8u && bits != 16u && bits != 32u) ctx.Fail(inst, "unsupported BDA write width");
    const auto storeBytes = [&] {
        EmitBdaOverflowCheck(state, address, bits / 8u, instruction);
        const auto function = state.bdaByteWriteFunctions[BdaCoherent(state, inst)];
        if (function == 0) ctx.Fail(inst, "BDA byte write function is missing");
        state.module.AddFunction(spv::OpFunctionCall, state.module.Type(spv::OpTypeVoid), state.module.AllocateId(), function, address, value, ConstantU32(state, bits / 8u), instruction);
    };
    EmitBdaStoreValue(state, inst, address, value, bits, instruction, storeBytes);
}

void DefineBdaByteWriteFunctions(SpirvEmitterState& state) {
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto voidType = state.module.Type(spv::OpTypeVoid);
    const auto type = state.module.Type(spv::OpTypeFunction, voidType, u64, u32, u32, u32);
    const bool coherentAccesses = BdaCoherentAccesses(state);
    for (const bool coherent : {false, true}) {
        if (coherent && !coherentAccesses) continue;
        const auto function = state.module.AllocateId();
        state.module.AddName(function, std::string("write_bda_bytes") + (coherent ? "_coherent" : ""));
        state.module.AddFunction(spv::OpFunction, voidType, function, spv::FunctionControlDontInlineMask, type);
        const auto address = state.module.AllocateId();
        const auto value = state.module.AllocateId();
        const auto bytes = state.module.AllocateId();
        const auto instruction = state.module.AllocateId();
        state.module.AddFunction(spv::OpFunctionParameter, u64, address);
        state.module.AddFunction(spv::OpFunctionParameter, u32, value);
        state.module.AddFunction(spv::OpFunctionParameter, u32, bytes);
        state.module.AddFunction(spv::OpFunctionParameter, u32, instruction);
        EmitLabel(state, state.module.AllocateId());
        const auto counter = state.module.AllocateId();
        state.module.AddFunction(spv::OpVariable, TypePointer(state, spv::StorageClassFunction, u32), counter, spv::StorageClassFunction);
        state.module.AddFunction(spv::OpStore, counter, ConstantU32(state, 0u));
        const auto header = state.module.AllocateId();
        const auto body = state.module.AllocateId();
        const auto continuation = state.module.AllocateId();
        const auto merge = state.module.AllocateId();
        state.module.AddFunction(spv::OpBranch, header);
        EmitLabel(state, header);
        const auto byte = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, u32, byte, counter);
        const auto pending = Binary(state, spv::OpULessThan, TypeBool(state), byte, bytes);
        state.module.AddFunction(spv::OpLoopMerge, merge, continuation, spv::LoopControlDontUnrollMask);
        state.module.AddFunction(spv::OpBranchConditional, pending, body, merge);
        EmitLabel(state, body);
        const auto guest = Binary(state, spv::OpIAdd, u64, address, Unary(state, spv::OpUConvert, u64, byte));
        const auto shifted = Binary(state, spv::OpShiftRightLogical, u32, value, Binary(state, spv::OpShiftLeftLogical, u32, byte, ConstantU32(state, 3u)));
        EmitBdaByteStoreAt(state, guest, shifted, instruction, BdaAccessMask(coherent));
        state.module.AddFunction(spv::OpBranch, continuation);
        EmitLabel(state, continuation);
        state.module.AddFunction(spv::OpStore, counter, Binary(state, spv::OpIAdd, u32, byte, ConstantU32(state, 1u)));
        state.module.AddFunction(spv::OpBranch, header);
        EmitLabel(state, merge);
        state.module.AddFunction(spv::OpReturn);
        state.module.AddFunction(spv::OpFunctionEnd);
        state.bdaByteWriteFunctions[coherent] = function;
    }
}

void EmitBdaStore(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t address, std::uint32_t value, std::uint32_t bits) {
    auto& state = ctx.state;
    if (bits != 8u && bits != 16u && bits != 32u) ctx.Fail(inst, "unsupported BDA store width");
    if (state.bdaWritePointerFunction == 0) ctx.Fail(inst, "BDA write functions are missing");
    const auto instruction = BdaInstructionPc(state, inst);
    const auto storeBytes = [&] {
        const auto function = state.bdaByteWriteFunctions[BdaCoherent(state, inst)];
        if (function == 0) ctx.Fail(inst, "BDA byte write function is missing");
        state.module.AddFunction(spv::OpFunctionCall, state.module.Type(spv::OpTypeVoid), state.module.AllocateId(), function, address, value, ConstantU32(state, bits / 8u), instruction);
    };
    EmitBdaStoreValue(state, inst, address, value, bits, instruction, storeBytes);
}

void EmitBdaDwordWrites(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t address, std::uint32_t offset, std::uint32_t dwords, std::uint32_t value) {
    auto& state = ctx.state;
    if (dwords < 2u || dwords > 4u) ctx.Fail(inst, "unsupported BDA dword store count");
    if (state.bdaWritePointerFunction == 0) ctx.Fail(inst, "BDA write functions are missing");
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto boolean = TypeBool(state);
    std::array<std::uint32_t, 4> values{};
    std::array<std::uint32_t, 4> addresses{};
    for (std::uint32_t dword = 0; dword < dwords; ++dword) {
        values[dword] = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, values[dword], value, dword);
        addresses[dword] = AddBdaImmediate(ctx, inst, address, static_cast<std::int32_t>(offset + dword * 4u));
    }
    const auto storeDwords = [&] {
        for (std::uint32_t dword = 0; dword < dwords; ++dword) EmitBdaStore(ctx, inst, addresses[dword], values[dword], 32u);
    };
    if (state.bdaWriteProbeFunction == 0) {
        storeDwords();
        return;
    }
    const auto instruction = BdaInstructionPc(state, inst);
    const auto accessMask = BdaAccessMask(state, inst);
    const auto physical = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionCall, u64, physical, state.bdaWriteProbeFunction, addresses[0], ConstantU32(state, dwords * 4u), instruction);
    const auto mapped = Binary(state, spv::OpINotEqual, boolean, physical, BdaConstant(state, 0u));
    const auto aligned = Binary(state, spv::OpLogicalAnd, boolean, Unary(state, spv::OpLogicalNot, boolean, BdaAddressUnaligned(state, addresses[0])), Unary(state, spv::OpLogicalNot, boolean, BdaAddressUnaligned(state, physical)));
    const auto wide = Binary(state, spv::OpLogicalAnd, boolean, mapped, aligned);
    const auto wideLabel = state.module.AllocateId();
    const auto dwordLabel = state.module.AllocateId();
    const auto merge = state.module.AllocateId();
    state.module.AddFunction(spv::OpSelectionMerge, merge, spv::SelectionControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, wide, wideLabel, dwordLabel);
    EmitLabel(state, wideLabel);
    const auto vectorBytes = dwords == 3u ? 4u : dwords * 4u;
    const auto separate = [&] {
        for (std::uint32_t dword = 0; dword < dwords; ++dword) {
            const auto element = dword == 0u ? physical : Binary(state, spv::OpIAdd, u64, physical, BdaConstant(state, dword * 4u));
            const auto pointer = state.module.AllocateId();
            state.module.AddFunction(spv::OpConvertUToPtr, TypePhysicalU32Pointer(state), pointer, element);
            state.module.AddFunction(spv::OpStore, pointer, values[dword], accessMask, 4u);
        }
    };
    if (dwords == 3u) {
        separate();
    } else {
        const auto vectorAligned = Binary(state, spv::OpIEqual, boolean, Binary(state, spv::OpBitwiseAnd, u64, physical, BdaConstant(state, vectorBytes - 1u)), BdaConstant(state, 0u));
        const auto vectorType = TypeU32Vector(state, dwords);
        const auto vector = state.module.AllocateId();
        if (dwords == 2u) state.module.AddFunction(spv::OpCompositeConstruct, vectorType, vector, values[0], values[1]);
        else state.module.AddFunction(spv::OpCompositeConstruct, vectorType, vector, values[0], values[1], values[2], values[3]);
        EmitIfCondition(state, vectorAligned, [&] {
            const auto pointer = state.module.AllocateId();
            state.module.AddFunction(spv::OpConvertUToPtr, TypePointer(state, spv::StorageClassPhysicalStorageBuffer, vectorType), pointer, physical);
            state.module.AddFunction(spv::OpStore, pointer, vector, accessMask, vectorBytes);
        });
        EmitIfCondition(state, Unary(state, spv::OpLogicalNot, boolean, vectorAligned), separate);
    }
    state.module.AddFunction(spv::OpBranch, merge);
    EmitLabel(state, dwordLabel);
    const auto entry = state.currentLabel;
    const auto header = state.module.AllocateId();
    const auto body = state.module.AllocateId();
    const auto continuation = state.module.AllocateId();
    const auto loopMerge = state.module.AllocateId();
    const auto index = state.module.AllocateId();
    const auto next = state.module.AllocateId();
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, header);
    state.module.AddFunction(spv::OpPhi, u32, index, ConstantU32(state, 0u), entry, next, continuation);
    const auto pending = Binary(state, spv::OpULessThan, boolean, index, ConstantU32(state, dwords));
    state.module.AddFunction(spv::OpLoopMerge, loopMerge, continuation, spv::LoopControlDontUnrollMask);
    state.module.AddFunction(spv::OpBranchConditional, pending, body, loopMerge);
    EmitLabel(state, body);
    auto dwordAddress = addresses[0];
    auto dwordValue = values[0];
    for (std::uint32_t dword = 1; dword < dwords; ++dword) {
        const auto chosen = Binary(state, spv::OpIEqual, boolean, index, ConstantU32(state, dword));
        dwordAddress = Select(state, u64, chosen, addresses[dword], dwordAddress);
        dwordValue = Select(state, u32, chosen, values[dword], dwordValue);
    }
    EmitBdaStore(ctx, inst, dwordAddress, dwordValue, 32u);
    state.module.AddFunction(spv::OpBranch, continuation);
    EmitLabel(state, continuation);
    state.module.AddFunction(spv::OpIAdd, u32, next, index, ConstantU32(state, 1u));
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, loopMerge);
    state.module.AddFunction(spv::OpBranch, merge);
    EmitLabel(state, merge);
}

std::uint32_t EmitBdaAtomic(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t address, std::uint32_t bytes, const std::function<std::uint32_t(std::uint32_t)>& operation) {
    auto& state = ctx.state;
    if (bytes != 4u && bytes != 8u) ctx.Fail(inst, "unsupported BDA atomic width");
    if (state.bdaWritePointerFunction == 0) ctx.Fail(inst, "BDA write functions are missing");
    const auto instruction = BdaInstructionPc(state, inst);
    const auto type = bytes == 8u ? TypeScalarU64(state) : TypeU32(state);
    const auto zero = bytes == 8u ? BdaConstant(state, 0u) : ConstantU32(state, 0u);
    const auto unaligned = Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, TypeScalarU64(state), address, BdaConstant(state, bytes - 1u)), BdaConstant(state, 0u));
    EmitIfCondition(state, unaligned, [&] { RecordBdaFault(state, address, ConstantU32(state, bytes), instruction, BdaAbi::FaultReason::Unaligned); });
    return EmitValueOrDefaultIfCondition(state, Unary(state, spv::OpLogicalNot, TypeBool(state), unaligned), type, zero, [&] {
        const auto physical = state.module.AllocateId();
        state.module.AddFunction(spv::OpFunctionCall, TypeScalarU64(state), physical, state.bdaWritePointerFunction, address, ConstantU32(state, bytes), instruction);
        return EmitValueOrDefaultIfCondition(state, Binary(state, spv::OpINotEqual, TypeBool(state), physical, BdaConstant(state, 0u)), type, zero, [&] {
            const auto pointer = state.module.AllocateId();
            state.module.AddFunction(spv::OpConvertUToPtr, TypePointer(state, spv::StorageClassPhysicalStorageBuffer, type), pointer, physical);
            const auto old = operation(pointer);
            return old;
        });
    });
}

std::array<std::uint32_t, 4> EmitBdaSpanRead(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t address, std::uint32_t used) {
    auto& state = ctx.state;
    const bool reportsFault = state.bdaStopsInvocations || state.bdaFaultMasksWrites;
    const auto function = state.bdaSpanReadFunctions[reportsFault][ReadKind(state, inst)];
    if (function == 0 || state.bdaProbeFunction == 0) ctx.Fail(inst, "BDA span read function is missing");
    const auto u32 = TypeU32(state);
    const auto read = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionCall, BdaSpanReadResultType(state, reportsFault), read, function, address, ConstantU32(state, 0u), used, BdaInstructionPc(state, inst));
    if (reportsFault) {
        const auto stopped = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, stopped, read, 1u);
        StopBdaInvocationIf(state, Binary(state, spv::OpINotEqual, TypeBool(state), stopped, ConstantU32(state, 0u)));
    }
    std::array<std::uint32_t, 4> values{};
    for (std::uint32_t dword = 0; dword < 4u; ++dword) {
        values[dword] = state.module.AllocateId();
        if (reportsFault) state.module.AddFunction(spv::OpCompositeExtract, u32, values[dword], read, 0u, dword);
        else state.module.AddFunction(spv::OpCompositeExtract, u32, values[dword], read, dword);
    }
    return values;
}

std::vector<std::array<std::uint32_t, 4>> EmitBdaDwordReadLoop(SpirvValueEmitContext& ctx, std::uint32_t address, const std::vector<BdaLoopRead>& reads) {
    auto& state = ctx.state;
    const auto& head = *reads.front().inst;
    const bool reportsFault = state.bdaStopsInvocations || state.bdaFaultMasksWrites;
    const auto function = state.bdaSpanReadFunctions[reportsFault][ReadKind(state, head)];
    if (function == 0 || state.bdaProbeFunction == 0) ctx.Fail(head, "BDA span read function is missing");
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto vector = TypeU32Vector(state, 4);
    const auto zero = ConstantU32(state, 0u);
    const auto zeros = state.module.Constant(spv::OpConstantComposite, vector, zero, zero, zero, zero);
    const auto count = static_cast<std::uint32_t>(reads.size());
    std::vector<std::uint32_t> pcs;
    for (const auto& read : reads) pcs.push_back(BdaInstructionPc(state, *read.inst));
    const auto entry = state.currentLabel;
    const auto header = state.module.AllocateId();
    const auto body = state.module.AllocateId();
    const auto continuation = state.module.AllocateId();
    const auto merge = state.module.AllocateId();
    const auto index = state.module.AllocateId();
    const auto nextIndex = state.module.AllocateId();
    std::vector<std::uint32_t> gathered(count), nextGathered(count);
    for (std::uint32_t item = 0; item < count; ++item) {
        gathered[item] = state.module.AllocateId();
        nextGathered[item] = state.module.AllocateId();
    }
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, header);
    state.module.AddFunction(spv::OpPhi, u32, index, zero, entry, nextIndex, continuation);
    for (std::uint32_t item = 0; item < count; ++item) state.module.AddFunction(spv::OpPhi, vector, gathered[item], zeros, entry, nextGathered[item], continuation);
    const auto more = Binary(state, spv::OpULessThan, boolean, index, ConstantU32(state, count));
    state.module.AddFunction(spv::OpLoopMerge, merge, continuation, spv::LoopControlDontUnrollMask);
    state.module.AddFunction(spv::OpBranchConditional, more, body, merge);
    EmitLabel(state, body);
    std::vector<std::uint32_t> isItem(count);
    for (std::uint32_t item = 0; item < count; ++item) isItem[item] = Binary(state, spv::OpIEqual, boolean, index, ConstantU32(state, item));
    const auto pick = [&](const auto& value) {
        auto picked = value(count - 1u);
        for (std::uint32_t item = count - 1u; item-- > 0u;) picked = Select(state, u32, isItem[item], value(item), picked);
        return picked;
    };
    const auto offset = pick([&](std::uint32_t item) { return ConstantU32(state, reads[item].offset); });
    const auto used = pick([&](std::uint32_t item) { return ConstantU32(state, reads[item].used); });
    const auto instruction = pick([&](std::uint32_t item) { return pcs[item]; });
    const auto read = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionCall, BdaSpanReadResultType(state, reportsFault), read, function, address, offset, used, instruction);
    auto values = read;
    if (reportsFault) {
        const auto stopped = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, stopped, read, 1u);
        StopBdaInvocationIf(state, Binary(state, spv::OpINotEqual, boolean, stopped, zero));
        values = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, vector, values, read, 0u);
    }
    std::array<std::uint32_t, 4> fresh{};
    for (std::uint32_t dword = 0; dword < 4u; ++dword) {
        fresh[dword] = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, fresh[dword], values, dword);
    }
    for (std::uint32_t item = 0; item < count; ++item) {
        std::array<std::uint32_t, 4> kept{};
        for (std::uint32_t dword = 0; dword < 4u; ++dword) {
            const auto old = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, u32, old, gathered[item], dword);
            kept[dword] = Select(state, u32, isItem[item], fresh[dword], old);
        }
        state.module.AddFunction(spv::OpCompositeConstruct, vector, nextGathered[item], kept[0], kept[1], kept[2], kept[3]);
    }
    state.module.AddFunction(spv::OpBranch, continuation);
    EmitLabel(state, continuation);
    state.module.AddFunction(spv::OpIAdd, u32, nextIndex, index, ConstantU32(state, 1u));
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, merge);
    std::vector<std::array<std::uint32_t, 4>> results(count);
    for (std::uint32_t item = 0; item < count; ++item) {
        for (std::uint32_t dword = 0; dword < 4u; ++dword) {
            if ((reads[item].used & (1u << dword)) == 0u) {
                results[item][dword] = zero;
                continue;
            }
            results[item][dword] = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, u32, results[item][dword], gathered[item], dword);
        }
    }
    return results;
}

// One probe of the span from the first to the last extracted dword replaces 4 lookups per dword (a
// Bink DC pass spent ~450 dependent table levels per iteration on them). The span is loaded
// dword-wise from the returned device address when it lies in one range and that address is
// 4-aligned; a span crossing ranges (the table is byte-granular, see tests/BdaExecution.cpp), an
// unaligned mirror or a wrapping span falls back to the byte path. That path repeats, per extracted
// dword in order, the address, overflow check and byte lookups of a separate dword load, so every
// fault is recorded exactly as one; the probe records none, and a span it accepts cannot fault.
std::array<std::uint32_t, 4> EmitBdaDwordReads(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t address, std::uint32_t offset, std::uint32_t dwords, bool everyDword, std::uint32_t usedDwords) {
    auto& state = ctx.state;
    if (dwords == 0u || dwords > 4u) ctx.Fail(inst, "unsupported BDA read width");
    if (state.bdaPointerFunction == 0) ctx.Fail(inst, "BDA lookup function is missing");
    const auto instruction = BdaInstructionPc(state, inst);
    const auto used = usedDwords != 0u ? usedDwords : everyDword ? (1u << dwords) - 1u : UsedBdaDwords(inst, dwords);
    const bool reportsFault = state.bdaStopsInvocations || state.bdaFaultMasksWrites;
    const auto isUsed = [&](std::uint32_t dword) { return (used & (1u << dword)) != 0u; };
    std::array<std::uint32_t, 4> values{};
    std::uint32_t first = dwords;
    std::uint32_t last = 0;
    for (std::uint32_t dword = 0; dword < dwords; ++dword) {
        if (!isUsed(dword)) {
            values[dword] = ConstantU32(state, 0u);
            continue;
        }
        first = std::min(first, dword);
        last = dword;
    }
    if (used == 0u) return values;
    std::array<std::uint32_t, 4> addresses{};
    const auto dwordAddress = [&](std::uint32_t dword) { return AddBdaImmediate(ctx, inst, address, static_cast<std::int32_t>(offset + dword * 4u)); };
    const auto readBytes = [&](std::array<std::uint32_t, 4>& into) {
        const auto function = state.bdaDwordReadFunctions[reportsFault][ReadKind(state, inst)];
        if (function == 0) ctx.Fail(inst, "BDA dword read function is missing");
        for (std::uint32_t dword = first; dword <= last; ++dword) {
            if (!isUsed(dword)) continue;
            if (dword != first) addresses[dword] = dwordAddress(dword);
            const auto read = state.module.AllocateId();
            state.module.AddFunction(spv::OpFunctionCall, TypeU32Vector(state, 2), read, function, addresses[dword], instruction);
            into[dword] = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), into[dword], read, 0u);
            if (!reportsFault) continue;
            const auto stopped = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), stopped, read, 1u);
            StopBdaInvocationIf(state, Binary(state, spv::OpINotEqual, TypeBool(state), stopped, ConstantU32(state, 0u)));
        }
    };
    if (state.bdaProbeFunction == 0) {
        addresses[first] = dwordAddress(first);
        readBytes(values);
        return values;
    }
    const auto function = state.bdaSpanReadFunctions[reportsFault][ReadKind(state, inst)];
    if (function == 0) ctx.Fail(inst, "BDA span read function is missing");
    const auto read = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionCall, BdaSpanReadResultType(state, reportsFault), read, function, address, ConstantU32(state, offset), ConstantU32(state, used), instruction);
    if (reportsFault) {
        const auto stopped = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), stopped, read, 1u);
        StopBdaInvocationIf(state, Binary(state, spv::OpINotEqual, TypeBool(state), stopped, ConstantU32(state, 0u)));
    }
    for (std::uint32_t dword = first; dword <= last; ++dword) {
        if (!isUsed(dword)) continue;
        values[dword] = state.module.AllocateId();
        if (reportsFault) state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), values[dword], read, 0u, dword);
        else state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), values[dword], read, dword);
    }
    return values;
}

}
