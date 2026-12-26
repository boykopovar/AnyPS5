#include "SpirvBackend/SpirvBda.hpp"
#include "SpirvBackend/SpirvEmitterHelpers.hpp"
#include "SpirvBackend/SpirvMemory/SpirvTypes.hpp"
#include "SpirvBackend/SpirvMemory/SpirvConstants.hpp"
#include <spirv/unified1/GLSL.std.450.h>
#include "PipelineSpecialization.hpp"
#include <bit>
#include <stdexcept>
#include <utility>
#include <iterator>
#include <initializer_list>
#include <vector>

namespace ShaderRecompiler {

namespace {

void EmitBdaMarkWritten(SpirvEmitterState& state, std::uint32_t permissions, std::uint32_t written, std::uint32_t begin, std::uint32_t address, std::uint32_t end) {
    if (state.faultBufferVariable == 0) throw std::runtime_error("BDA writes need the fault buffer for the written-page record");
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto boolean = TypeBool(state);
    const auto constant = [&](std::uint32_t value) { return ConstantU32(state, value); };
    const auto binary = [&](std::uint32_t op, std::uint32_t type, std::uint32_t left, std::uint32_t right) { return Binary(state, op, type, left, right); };
    const auto scope = constant(spv::ScopeDevice);
    const auto relaxed = constant(spv::MemorySemanticsMaskNone);
    const auto offset = Unary(state, spv::OpUConvert, u64, binary(spv::OpShiftRightLogical, u32, permissions, constant(BdaAbi::WrittenOffsetShift)));
    const auto pageShift = BdaConstant(state, BdaAbi::WrittenPageShift);
    const auto page = [&](std::uint32_t at) { return binary(spv::OpShiftRightLogical, u64, at, pageShift); };
    const auto firstPage = page(address);
    const auto lastPage = page(binary(spv::OpISub, u64, end, BdaConstant(state, 1u)));
    const auto origin = page(begin);
    const auto bit = [&](std::uint32_t at) { return binary(spv::OpIAdd, u64, offset, binary(spv::OpISub, u64, at, origin)); };
    const auto first = bit(firstPage);
    const auto last = bit(lastPage);
    const auto narrow = [&](std::uint32_t value) { return Unary(state, spv::OpUConvert, u32, value); };
    const auto maskOf = [&](std::uint32_t bit) { return binary(spv::OpShiftLeftLogical, u32, constant(1u), binary(spv::OpBitwiseAnd, u32, bit, constant(31u))); };
    const auto setBits = [&](std::uint32_t firstWord, std::uint32_t first, std::uint32_t lastWord, std::uint32_t last) {
        const auto shared = binary(spv::OpIEqual, boolean, firstWord, lastWord);
        const auto firstMask = binary(spv::OpBitwiseOr, u32, maskOf(first), Select(state, u32, shared, maskOf(last), constant(0u)));
        state.module.AddFunction(spv::OpAtomicOr, u32, state.module.AllocateId(), BdaWord(state, state.faultBufferVariable, firstWord), scope, relaxed, firstMask);
        EmitIfCondition(state, Unary(state, spv::OpLogicalNot, boolean, shared), [&] {
            state.module.AddFunction(spv::OpAtomicOr, u32, state.module.AllocateId(), BdaWord(state, state.faultBufferVariable, lastWord), scope, relaxed, maskOf(last));
        });
    };
    const auto blockWord = [&](std::uint32_t index) { return binary(spv::OpIAdd, u32, written, narrow(binary(spv::OpShiftRightLogical, u64, index, BdaConstant(state, 5u)))); };
    const auto firstMapPage = narrow(firstPage);
    const auto lastMapPage = narrow(lastPage);
    const auto mapWord = [&](std::uint32_t page) {
        return binary(spv::OpIAdd, u32, constant(BdaAbi::WrittenPageMapWord), binary(spv::OpBitwiseAnd, u32, binary(spv::OpShiftRightLogical, u32, page, constant(5u)), constant(BdaAbi::WrittenPageMapWords - 1u)));
    };
    state.module.AddFunction(spv::OpAtomicStore, BdaWord(state, state.faultBufferVariable, constant(BdaAbi::WrittenDirtyWord)), scope, relaxed, constant(1u));
    setBits(blockWord(first), narrow(first), blockWord(last), narrow(last));
    setBits(mapWord(firstMapPage), firstMapPage, mapWord(lastMapPage), lastMapPage);
}

std::uint32_t LoadFaultWord(SpirvEmitterState& state, std::uint32_t index) {
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, TypeU32(state), value, BdaWord(state, state.faultBufferVariable, ConstantU32(state, index)));
    return value;
}

std::uint32_t LoadFaultAddress(SpirvEmitterState& state, std::uint32_t index) {
    const auto u64 = TypeScalarU64(state);
    const auto low = Unary(state, spv::OpUConvert, u64, LoadFaultWord(state, index));
    const auto high = Unary(state, spv::OpUConvert, u64, LoadFaultWord(state, index + 1u));
    return Binary(state, spv::OpBitwiseOr, u64, low, Binary(state, spv::OpShiftLeftLogical, u64, high, BdaConstant(state, 32u)));
}

std::uint32_t StorePagePointer(SpirvEmitterState& state, std::uint32_t pool, std::uint32_t word) {
    const auto u64 = TypeScalarU64(state);
    const auto pointer = state.module.AllocateId();
    state.module.AddFunction(spv::OpConvertUToPtr, TypePhysicalU32Pointer(state), pointer, Binary(state, spv::OpIAdd, u64, pool, Binary(state, spv::OpShiftLeftLogical, u64, word, BdaConstant(state, 2u))));
    return pointer;
}

std::uint32_t StorePageWordOf(SpirvEmitterState& state, std::uint32_t slots, std::uint32_t slot, std::uint32_t first, std::uint32_t stride) {
    const auto u64 = TypeScalarU64(state);
    const auto wide = [&](std::uint32_t value) { return Unary(state, spv::OpUConvert, u64, value); };
    const auto base = Binary(state, spv::OpIMul, u64, wide(slots), BdaConstant(state, first));
    return Binary(state, spv::OpIAdd, u64, base, Binary(state, spv::OpIMul, u64, wide(slot), BdaConstant(state, stride)));
}

std::uint32_t DefineBdaStorePagePointer(SpirvEmitterState& state) {
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto boolean = TypeBool(state);
    const auto constant = [&](std::uint32_t value) { return ConstantU32(state, value); };
    const auto binary = [&](std::uint32_t op, std::uint32_t type, std::uint32_t left, std::uint32_t right) { return Binary(state, op, type, left, right); };
    const auto store = [&](std::uint32_t variable, std::uint32_t value) { state.module.AddFunction(spv::OpStore, variable, value); };
    const auto load = [&](std::uint32_t type, std::uint32_t variable) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, type, value, variable);
        return value;
    };
    const auto function = state.module.AllocateId();
    state.module.AddName(function, "bda_store_page_pointer");
    state.module.AddFunction(spv::OpFunction, u64, function, spv::FunctionControlDontInlineMask, state.module.Type(spv::OpTypeFunction, u64, u64, u32, u64, u32, boolean));
    const auto address = state.module.AllocateId();
    const auto bytes = state.module.AllocateId();
    const auto result = state.module.AllocateId();
    const auto permissions = state.module.AllocateId();
    const auto writes = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionParameter, u64, address);
    state.module.AddFunction(spv::OpFunctionParameter, u32, bytes);
    state.module.AddFunction(spv::OpFunctionParameter, u64, result);
    state.module.AddFunction(spv::OpFunctionParameter, u32, permissions);
    state.module.AddFunction(spv::OpFunctionParameter, boolean, writes);
    EmitLabel(state, state.module.AllocateId());
    const auto found = state.module.AllocateId();
    state.module.AddFunction(spv::OpVariable, TypePointer(state, spv::StorageClassFunction, u32), found, spv::StorageClassFunction);
    const auto counter = state.module.AllocateId();
    state.module.AddFunction(spv::OpVariable, TypePointer(state, spv::StorageClassFunction, u32), counter, spv::StorageClassFunction);
    const auto done = state.module.AllocateId();
    state.module.AddFunction(spv::OpVariable, TypePointer(state, spv::StorageClassFunction, boolean), done, spv::StorageClassFunction);
    store(found, constant(BdaAbi::StorePageNone));
    store(counter, constant(0u));
    store(done, ConstantBool(state, false));
    const auto scope = constant(spv::ScopeDevice);
    const auto relaxed = constant(spv::MemorySemanticsMaskNone);
    const auto flagged = [&](std::uint32_t flags) { return binary(spv::OpINotEqual, boolean, binary(spv::OpBitwiseAnd, u32, permissions, constant(flags)), constant(0u)); };
    const auto pool = LoadFaultAddress(state, BdaAbi::StorePagesWord);
    const auto base = LoadFaultAddress(state, BdaAbi::StorePageBaseWord);
    const auto slots = LoadFaultWord(state, BdaAbi::StorePageSlotsWord);
    const auto offset = Unary(state, spv::OpUConvert, u32, binary(spv::OpBitwiseAnd, u64, address, BdaConstant(state, BdaAbi::StorePageBytes - 1u)));
    const auto fits = binary(spv::OpULessThanEqual, boolean, binary(spv::OpIAdd, u32, offset, bytes), constant(BdaAbi::StorePageBytes));
    auto usable = binary(spv::OpLogicalAnd, boolean, binary(spv::OpINotEqual, boolean, pool, BdaConstant(state, 0u)), binary(spv::OpUGreaterThan, boolean, slots, constant(1u)));
    usable = binary(spv::OpLogicalAnd, boolean, usable, binary(spv::OpLogicalAnd, boolean, fits, binary(spv::OpUGreaterThanEqual, boolean, address, base)));
    EmitIfCondition(state, usable, [&] {
        const auto key = binary(spv::OpIAdd, u32, Unary(state, spv::OpUConvert, u32, binary(spv::OpShiftRightLogical, u64, binary(spv::OpISub, u64, address, base), BdaConstant(state, BdaAbi::StorePageShift))), constant(1u));
        const auto shift = binary(spv::OpISub, u32, constant(32u), EmitGlsl<GLSLstd450FindILsb, IrType::U32>(state, slots));
        const auto hash = binary(spv::OpShiftRightLogical, u32, binary(spv::OpIMul, u32, key, constant(0x9e3779b1u)), shift);
        const auto comparator = Select(state, u32, writes, constant(0u), key);
        const auto header = state.module.AllocateId();
        const auto body = state.module.AllocateId();
        const auto continuation = state.module.AllocateId();
        const auto merge = state.module.AllocateId();
        state.module.AddFunction(spv::OpBranch, header);
        EmitLabel(state, header);
        const auto probe = load(u32, counter);
        const auto searching = binary(spv::OpLogicalAnd, boolean, Unary(state, spv::OpLogicalNot, boolean, load(boolean, done)), binary(spv::OpULessThan, boolean, probe, constant(BdaAbi::StorePageProbes)));
        state.module.AddFunction(spv::OpLoopMerge, merge, continuation, spv::LoopControlMaskNone);
        state.module.AddFunction(spv::OpBranchConditional, searching, body, merge);
        EmitLabel(state, body);
        const auto slot = binary(spv::OpBitwiseAnd, u32, binary(spv::OpIAdd, u32, hash, probe), binary(spv::OpISub, u32, slots, constant(1u)));
        const auto previous = state.module.AllocateId();
        state.module.AddFunction(spv::OpAtomicCompareExchange, u32, previous, StorePagePointer(state, pool, Unary(state, spv::OpUConvert, u64, slot)), scope, relaxed, relaxed, key, comparator);
        const auto empty = binary(spv::OpIEqual, boolean, previous, constant(0u));
        const auto hit = binary(spv::OpLogicalOr, boolean, binary(spv::OpIEqual, boolean, previous, key), binary(spv::OpLogicalAnd, boolean, writes, empty));
        store(found, Select(state, u32, hit, slot, load(u32, found)));
        store(done, binary(spv::OpLogicalOr, boolean, hit, empty));
        state.module.AddFunction(spv::OpBranch, continuation);
        EmitLabel(state, continuation);
        store(counter, binary(spv::OpIAdd, u32, probe, constant(1u)));
        state.module.AddFunction(spv::OpBranch, header);
        EmitLabel(state, merge);
    });
    const auto slot = load(u32, found);
    const auto hit = binary(spv::OpINotEqual, boolean, slot, constant(BdaAbi::StorePageNone));
    EmitIfCondition(state, binary(spv::OpLogicalAnd, boolean, writes, binary(spv::OpLogicalAnd, boolean, fits, Unary(state, spv::OpLogicalNot, boolean, hit))), [&] {
        state.module.AddFunction(spv::OpAtomicStore, BdaWord(state, state.faultBufferVariable, constant(BdaAbi::StorePageOverflowWord)), scope, relaxed, constant(1u));
    });
    EmitIfCondition(state, binary(spv::OpLogicalAnd, boolean, writes, binary(spv::OpLogicalAnd, boolean, hit, flagged(BdaAbi::Masked))), [&] {
        const auto first = binary(spv::OpIAdd, u64, StorePageWordOf(state, slots, slot, 1u, BdaAbi::StoreMaskWords), Unary(state, spv::OpUConvert, u64, binary(spv::OpShiftRightLogical, u32, offset, constant(5u))));
        const auto ones = binary(spv::OpISub, u64, binary(spv::OpShiftLeftLogical, u64, BdaConstant(state, 1u), bytes), BdaConstant(state, 1u));
        const auto bits = binary(spv::OpShiftLeftLogical, u64, ones, binary(spv::OpBitwiseAnd, u32, offset, constant(31u)));
        const auto high = Unary(state, spv::OpUConvert, u32, binary(spv::OpShiftRightLogical, u64, bits, BdaConstant(state, 32u)));
        state.module.AddFunction(spv::OpAtomicOr, u32, state.module.AllocateId(), StorePagePointer(state, pool, first), scope, relaxed, Unary(state, spv::OpUConvert, u32, bits));
        EmitIfCondition(state, binary(spv::OpINotEqual, boolean, high, constant(0u)), [&] {
            state.module.AddFunction(spv::OpAtomicOr, u32, state.module.AllocateId(), StorePagePointer(state, pool, binary(spv::OpIAdd, u64, first, BdaConstant(state, 1u))), scope, relaxed, high);
        });
    });
    const auto page = binary(spv::OpIAdd, u64, pool, binary(spv::OpShiftLeftLogical, u64, StorePageWordOf(state, slots, slot, 1u + BdaAbi::StoreMaskWords, BdaAbi::StorePageWords), BdaConstant(state, 2u)));
    const auto redirected = Select(state, u64, binary(spv::OpLogicalAnd, boolean, hit, flagged(BdaAbi::Spill)), binary(spv::OpIAdd, u64, page, Unary(state, spv::OpUConvert, u64, offset)), result);
    const auto failed = Select(state, boolean, writes, Unary(state, spv::OpLogicalNot, boolean, hit), Unary(state, spv::OpLogicalNot, boolean, fits));
    state.module.AddFunction(spv::OpReturnValue, Select(state, u64, failed, BdaConstant(state, 0u), redirected));
    state.module.AddFunction(spv::OpFunctionEnd);
    return function;
}

std::uint32_t DefineBdaResident(SpirvEmitterState& state) {
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto boolean = TypeBool(state);
    const auto constant = [&](std::uint32_t value) { return ConstantU32(state, value); };
    const auto binary = [&](std::uint32_t op, std::uint32_t type, std::uint32_t left, std::uint32_t right) { return Binary(state, op, type, left, right); };
    const auto none = BdaConstant(state, 0u);
    const auto function = state.module.AllocateId();
    state.module.AddName(function, "bda_resident_pointer");
    state.module.AddFunction(spv::OpFunction, u64, function, spv::FunctionControlDontInlineMask, state.module.Type(spv::OpTypeFunction, u64, u64, u32));
    const auto address = state.module.AllocateId();
    const auto bytes = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionParameter, u64, address);
    state.module.AddFunction(spv::OpFunctionParameter, u32, bytes);
    const auto entry = state.module.AllocateId();
    EmitLabel(state, entry);
    const auto table = LoadFaultAddress(state, BdaAbi::MirrorTableWord);
    const auto mirrorBase = LoadFaultAddress(state, BdaAbi::MirrorBaseWord);
    const auto mirrorBlocks = Unary(state, spv::OpUConvert, u64, LoadFaultWord(state, BdaAbi::MirrorBlocksWord));
    const auto relative = binary(spv::OpISub, u64, address, mirrorBase);
    const auto block = binary(spv::OpShiftRightLogical, u64, relative, BdaConstant(state, BdaAbi::MirrorBlockShift));
    const auto room = binary(spv::OpISub, u32, constant(BdaAbi::MirrorBlockBytes), Unary(state, spv::OpUConvert, u32, binary(spv::OpBitwiseAnd, u64, relative, BdaConstant(state, BdaAbi::MirrorBlockBytes - 1u))));
    auto inWindow = binary(spv::OpLogicalAnd, boolean, binary(spv::OpINotEqual, boolean, table, none), binary(spv::OpUGreaterThanEqual, boolean, address, mirrorBase));
    inWindow = binary(spv::OpLogicalAnd, boolean, inWindow, binary(spv::OpULessThan, boolean, block, mirrorBlocks));
    inWindow = binary(spv::OpLogicalAnd, boolean, inWindow, binary(spv::OpULessThanEqual, boolean, bytes, room));
    const auto lookup = state.module.AllocateId();
    const auto done = state.module.AllocateId();
    state.module.AddFunction(spv::OpSelectionMerge, done, spv::SelectionControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, inWindow, lookup, done);
    EmitLabel(state, lookup);
    const auto pointer = state.module.AllocateId();
    state.module.AddFunction(spv::OpConvertUToPtr, TypePhysicalU32Pointer(state), pointer, binary(spv::OpIAdd, u64, table, binary(spv::OpShiftLeftLogical, u64, block, BdaConstant(state, 2u))));
    const auto entryValue = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, u32, entryValue, pointer, spv::MemoryAccessAlignedMask, 4u);
    const auto resident = binary(spv::OpLogicalAnd, boolean, binary(spv::OpINotEqual, boolean, entryValue, constant(BdaAbi::MirrorNotResident)), binary(spv::OpINotEqual, boolean, entryValue, constant(BdaAbi::MirrorRefused)));
    const auto hit = state.module.AllocateId();
    const auto missed = state.module.AllocateId();
    const auto resolved = state.module.AllocateId();
    state.module.AddFunction(spv::OpSelectionMerge, resolved, spv::SelectionControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, resident, hit, missed);
    EmitLabel(state, hit);
    {
        const auto scope = constant(spv::ScopeDevice);
        const auto relaxed = constant(spv::MemorySemanticsMaskNone);
        const auto used = binary(spv::OpIAdd, u32, Unary(state, spv::OpUConvert, u32, block), constant(1u));
        const auto slot = binary(spv::OpBitwiseAnd, u32, used, constant(BdaAbi::MirrorHitSlots - 1u));
        for (std::uint32_t index = 0; index < BdaAbi::MirrorHitSlots; ++index) {
            EmitIfCondition(state, binary(spv::OpIEqual, boolean, slot, constant(index)), [&] {
                const auto seen = state.module.AllocateId();
                state.module.AddFunction(spv::OpAtomicLoad, u32, seen, BdaWord(state, state.faultBufferVariable, constant(BdaAbi::MirrorHitWord + index)), scope, relaxed);
                EmitIfCondition(state, binary(spv::OpIEqual, boolean, seen, constant(0u)), [&] {
                    state.module.AddFunction(spv::OpAtomicStore, BdaWord(state, state.faultBufferVariable, constant(BdaAbi::MirrorHitWord + index)), scope, relaxed, used);
                });
            });
        }
    }
    const auto served = binary(spv::OpIAdd, u64, LoadFaultAddress(state, BdaAbi::MirrorAddressWord), relative);
    const auto hitEnd = state.currentLabel;
    state.module.AddFunction(spv::OpBranch, resolved);
    EmitLabel(state, missed);
    EmitIfCondition(state, binary(spv::OpIEqual, boolean, entryValue, constant(BdaAbi::MirrorNotResident)), [&] {
        const auto scope = constant(spv::ScopeDevice);
        const auto relaxed = constant(spv::MemorySemanticsMaskNone);
        const auto missedBlock = binary(spv::OpIAdd, u32, Unary(state, spv::OpUConvert, u32, block), constant(1u));
        const auto slot = binary(spv::OpBitwiseAnd, u32, missedBlock, constant(BdaAbi::MirrorMissSlots - 1u));
        for (std::uint32_t index = 0; index < BdaAbi::MirrorMissSlots; ++index) {
            EmitIfCondition(state, binary(spv::OpIEqual, boolean, slot, constant(index)), [&] {
                const auto seen = state.module.AllocateId();
                state.module.AddFunction(spv::OpAtomicLoad, u32, seen, BdaWord(state, state.faultBufferVariable, constant(BdaAbi::MirrorMissWord + index)), scope, relaxed);
                EmitIfCondition(state, binary(spv::OpIEqual, boolean, seen, constant(0u)), [&] {
                    state.module.AddFunction(spv::OpAtomicStore, BdaWord(state, state.faultBufferVariable, constant(BdaAbi::MirrorMissWord + index)), scope, relaxed, missedBlock);
                });
            });
        }
    });
    const auto missedEnd = state.currentLabel;
    state.module.AddFunction(spv::OpBranch, resolved);
    EmitLabel(state, resolved);
    const auto found = state.module.AllocateId();
    state.module.AddFunction(spv::OpPhi, u64, found, served, hitEnd, none, missedEnd);
    state.module.AddFunction(spv::OpBranch, done);
    EmitLabel(state, done);
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpPhi, u64, result, found, resolved, none, entry);
    state.module.AddFunction(spv::OpReturnValue, result);
    state.module.AddFunction(spv::OpFunctionEnd);
    return function;
}

constexpr std::uint32_t BdaTableInvalid = 0xffffffffu;

std::uint32_t DefineBdaTableCountFunction(SpirvEmitterState& state) {
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto pointer = TypePointer(state, spv::StorageClassPrivate, u32);
    if (state.bdaTableStateVariable == 0) state.bdaTableStateVariable = state.module.DefineInitializedGlobalVariable(pointer, spv::StorageClassPrivate, ConstantU32(state, 0u));
    if (state.bdaTableCountVariable == 0) state.bdaTableCountVariable = state.module.DefineInitializedGlobalVariable(pointer, spv::StorageClassPrivate, ConstantU32(state, 0u));
    const auto function = state.module.AllocateId();
    state.module.AddName(function, "bda_table_count");
    state.module.AddFunction(spv::OpFunction, u32, function, spv::FunctionControlDontInlineMask, state.module.Type(spv::OpTypeFunction, u32));
    EmitLabel(state, state.module.AllocateId());
    const auto load = [&](std::uint32_t variable) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, u32, value, variable);
        return value;
    };
    const auto store = [&](std::uint32_t variable, std::uint32_t value) { state.module.AddFunction(spv::OpStore, variable, value); };
    const auto cached = load(state.bdaTableStateVariable);
    const auto result = EmitValueIfElse(state, Binary(state, spv::OpINotEqual, boolean, cached, ConstantU32(state, 0u)), u32, [&] {
        return Select(state, u32, Binary(state, spv::OpIEqual, boolean, cached, ConstantU32(state, 1u)), load(state.bdaTableCountVariable), ConstantU32(state, BdaTableInvalid));
    }, [&] {
        const auto length = state.module.AllocateId();
        state.module.AddFunction(spv::OpArrayLength, u32, length, state.bdaPagetableVariable, 0u);
        const auto enough = Binary(state, spv::OpUGreaterThanEqual, boolean, length, ConstantU32(state, 4u));
        const auto loadHeader = [&](std::uint32_t index) {
            return EmitValueOrDefaultIfCondition(state, enough, u32, ConstantU32(state, 0u), [&] { return BdaLoadWord(state, ConstantU32(state, index)); });
        };
        const auto version = loadHeader(0u);
        const auto count = loadHeader(1u);
        const auto rangeSize = loadHeader(2u);
        const auto reserved = loadHeader(3u);
        const auto available = Binary(state, spv::OpISub, u32, length, ConstantU32(state, 4u));
        auto valid = Binary(state, spv::OpLogicalAnd, boolean, enough, Binary(state, spv::OpIEqual, boolean, version, ConstantU32(state, BdaAbi::Version)));
        valid = Binary(state, spv::OpLogicalAnd, boolean, valid, Binary(state, spv::OpIEqual, boolean, rangeSize, ConstantU32(state, sizeof(BdaAbi::Range))));
        valid = Binary(state, spv::OpLogicalAnd, boolean, valid, Binary(state, spv::OpIEqual, boolean, reserved, ConstantU32(state, 0u)));
        valid = Binary(state, spv::OpLogicalAnd, boolean, valid, Binary(state, spv::OpIEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, available, ConstantU32(state, 7u)), ConstantU32(state, 0u)));
        valid = Binary(state, spv::OpLogicalAnd, boolean, valid, Binary(state, spv::OpIEqual, boolean, count, Binary(state, spv::OpShiftRightLogical, u32, available, ConstantU32(state, 3u))));
        store(state.bdaTableStateVariable, Select(state, u32, valid, ConstantU32(state, 1u), ConstantU32(state, 2u)));
        store(state.bdaTableCountVariable, count);
        return Select(state, u32, valid, count, ConstantU32(state, BdaTableInvalid));
    });
    state.module.AddFunction(spv::OpReturnValue, result);
    state.module.AddFunction(spv::OpFunctionEnd);
    return function;
}

// (u64 address, u32 bytes, u32 instruction) -> u64 device address of the range holding all the bytes,
std::uint32_t DefineBdaLookup(SpirvEmitterState& state, const char* name, bool recordFaults, std::uint32_t permission = BdaAbi::Read, bool rangeResult = false) {
    if (state.bdaPagetableVariable == 0) throw std::runtime_error("BDA lookup needs a page table");
    if (state.bdaTableCountFunction == 0) state.bdaTableCountFunction = DefineBdaTableCountFunction(state);
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto boolean = TypeBool(state);
    const auto constant = [&](std::uint32_t value) { return ConstantU32(state, value); };
    const auto binary = [&](std::uint32_t op, std::uint32_t type, std::uint32_t left, std::uint32_t right) { return Binary(state, op, type, left, right); };
    const auto function = state.module.AllocateId();
    state.module.AddName(function, name);
    const auto rangeType = rangeResult ? state.module.Type(spv::OpTypeVector, u64, 3u) : 0u;
    const auto resultType = rangeResult ? rangeType : u64;
    const auto zero = rangeResult ? state.module.Constant(spv::OpConstantComposite, rangeType, BdaConstant(state, 0u), BdaConstant(state, 0u), BdaConstant(state, 0u)) : BdaConstant(state, 0u);
    state.module.AddFunction(spv::OpFunction, resultType, function, rangeResult ? spv::FunctionControlMaskNone : spv::FunctionControlDontInlineMask, state.module.Type(spv::OpTypeFunction, resultType, u64, u32, u32));
    const auto address = state.module.AllocateId();
    const auto bytes = state.module.AllocateId();
    const auto instruction = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionParameter, u64, address);
    state.module.AddFunction(spv::OpFunctionParameter, u32, bytes);
    state.module.AddFunction(spv::OpFunctionParameter, u32, instruction);
    EmitLabel(state, state.module.AllocateId());
    const auto outer = state.module.AllocateId();
    const auto outerBody = state.module.AllocateId();
    const auto outerContinue = state.module.AllocateId();
    const auto outerMerge = state.module.AllocateId();
    state.module.AddFunction(spv::OpBranch, outer);
    EmitLabel(state, outer);
    state.module.AddFunction(spv::OpLoopMerge, outerMerge, outerContinue, state.allowBdaLookupUnroll ? spv::LoopControlMaskNone : spv::LoopControlDontUnrollMask);
    state.module.AddFunction(spv::OpBranch, outerBody);
    EmitLabel(state, outerBody);
    std::vector<std::uint32_t> exits{spv::OpPhi, resultType, state.module.AllocateId()};
    const auto leave = [&](std::uint32_t value) {
        exits.push_back(value);
        exits.push_back(state.currentLabel);
        state.module.AddFunction(spv::OpBranch, outerMerge);
    };
    const auto leaveIf = [&](std::uint32_t condition, std::uint32_t reason) {
        const auto failed = state.module.AllocateId();
        const auto next = state.module.AllocateId();
        state.module.AddFunction(spv::OpSelectionMerge, next, spv::SelectionControlMaskNone);
        state.module.AddFunction(spv::OpBranchConditional, condition, failed, next);
        EmitLabel(state, failed);
        if (recordFaults) RecordBdaFaultReason(state, address, bytes, instruction, reason);
        leave(zero);
        EmitLabel(state, next);
    };
    const auto fail = [&](std::uint32_t condition, BdaAbi::FaultReason reason) { leaveIf(condition, recordFaults ? constant(static_cast<std::uint32_t>(reason)) : 0u); };
    const auto failFirst = [&](std::initializer_list<std::pair<std::uint32_t, BdaAbi::FaultReason>> checks) {
        auto reason = constant(0u);
        for (auto check = std::rbegin(checks); check != std::rend(checks); ++check) {
            reason = Select(state, u32, check->first, constant(static_cast<std::uint32_t>(check->second)), reason);
        }
        leaveIf(binary(spv::OpINotEqual, boolean, reason, constant(0u)), reason);
    };
    const auto count = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionCall, u32, count, state.bdaTableCountFunction);
    const auto end = binary(spv::OpIAdd, u64, address, Unary(state, spv::OpUConvert, u64, bytes));
    fail(binary(spv::OpIEqual, boolean, count, constant(BdaTableInvalid)), BdaAbi::FaultReason::InvalidTable);
    failFirst({
        {binary(spv::OpIEqual, boolean, bytes, constant(0)), BdaAbi::FaultReason::Overflow},
        {binary(spv::OpULessThanEqual, boolean, end, address), BdaAbi::FaultReason::Overflow},
    });
    if (permission == BdaAbi::Read && !rangeResult && state.bdaResidentFunction != 0) {
        const auto served = state.module.AllocateId();
        state.module.AddFunction(spv::OpFunctionCall, u64, served, state.bdaResidentFunction, address, bytes);
        const auto isServed = binary(spv::OpINotEqual, boolean, served, BdaConstant(state, 0u));
        const auto hit = state.module.AllocateId();
        const auto searched = state.module.AllocateId();
        state.module.AddFunction(spv::OpSelectionMerge, searched, spv::SelectionControlMaskNone);
        state.module.AddFunction(spv::OpBranchConditional, isServed, hit, searched);
        EmitLabel(state, hit);
        leave(served);
        EmitLabel(state, searched);
    }
    const auto header = state.module.AllocateId();
    const auto body = state.module.AllocateId();
    const auto continuation = state.module.AllocateId();
    const auto merge = state.module.AllocateId();
    const auto entryLabel = state.currentLabel;
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, header);
    const auto lower = state.module.AllocateId();
    const auto upper = state.module.AllocateId();
    const auto newLow = state.module.AllocateId();
    const auto newHigh = state.module.AllocateId();
    state.module.AddFunction(spv::OpPhi, u32, lower, constant(0), entryLabel, newLow, continuation);
    state.module.AddFunction(spv::OpPhi, u32, upper, count, entryLabel, newHigh, continuation);
    const auto search = binary(spv::OpULessThan, boolean, lower, upper);
    state.module.AddFunction(spv::OpLoopMerge, merge, continuation, spv::LoopControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, search, body, merge);
    EmitLabel(state, body);
    const auto midpoint = binary(spv::OpIAdd, u32, lower, binary(spv::OpShiftRightLogical, u32, binary(spv::OpISub, u32, upper, lower), constant(1)));
    const auto entry = binary(spv::OpIAdd, u32, constant(4), binary(spv::OpIMul, u32, midpoint, constant(8)));
    const auto before = binary(spv::OpULessThan, boolean, address, BdaLoadAddress(state, entry));
    state.module.AddFunction(spv::OpSelect, u32, newLow, before, lower, binary(spv::OpIAdd, u32, midpoint, constant(1)));
    state.module.AddFunction(spv::OpSelect, u32, newHigh, before, midpoint, upper);
    state.module.AddFunction(spv::OpBranch, continuation);
    EmitLabel(state, continuation);
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, merge);
    const auto index = lower;
    fail(binary(spv::OpIEqual, boolean, index, constant(0)), BdaAbi::FaultReason::Unmapped);
    const auto selected = binary(spv::OpIAdd, u32, constant(4), binary(spv::OpIMul, u32, binary(spv::OpISub, u32, index, constant(1)), constant(8)));
    const auto at = [&](std::uint32_t offset) { return binary(spv::OpIAdd, u32, selected, constant(offset)); };
    const auto begin = BdaLoadAddress(state, selected);
    const auto finish = BdaLoadAddress(state, at(2));
    const auto base = BdaLoadAddress(state, at(4));
    const auto permissions = BdaLoadWord(state, at(6));
    const auto offset = binary(spv::OpISub, u64, address, begin);
    const auto result = binary(spv::OpIAdd, u64, base, offset);
    const auto deviceEnd = binary(spv::OpIAdd, u64, result, Unary(state, spv::OpUConvert, u64, bytes));
    const bool tracksWrites = (permission & BdaAbi::Write) != 0;
    const auto written = BdaLoadWord(state, at(7));
    failFirst({
        {tracksWrites ? ConstantBool(state, false) : binary(spv::OpIEqual, boolean, written, constant(BdaAbi::WrittenInvalid)), BdaAbi::FaultReason::InvalidTable},
        {binary(spv::OpUGreaterThanEqual, boolean, begin, finish), BdaAbi::FaultReason::InvalidTable},
        {binary(spv::OpUGreaterThan, boolean, end, finish), BdaAbi::FaultReason::Unmapped},
        {binary(spv::OpINotEqual, boolean, binary(spv::OpBitwiseAnd, u32, permissions, constant(permission)), constant(permission)), BdaAbi::FaultReason::Permission},
        {tracksWrites ? binary(spv::OpIEqual, boolean, written, constant(0)) : ConstantBool(state, false), BdaAbi::FaultReason::InvalidTable},
        {binary(spv::OpIEqual, boolean, base, BdaConstant(state, 0)), BdaAbi::FaultReason::InvalidTable},
        {binary(spv::OpULessThan, boolean, result, base), BdaAbi::FaultReason::Overflow},
        {binary(spv::OpULessThanEqual, boolean, deviceEnd, result), BdaAbi::FaultReason::Overflow},
    });
    const bool storePages = state.bdaStorePageFunction != 0;
    const auto flagged = [&](std::uint32_t flags) { return binary(spv::OpINotEqual, boolean, binary(spv::OpBitwiseAnd, u32, permissions, constant(flags)), constant(0u)); };
    if (rangeResult && storePages) fail(flagged(BdaAbi::Spill), BdaAbi::FaultReason::StorePages);
    if (rangeResult) {
        const auto last = binary(spv::OpUGreaterThanEqual, boolean, index, count);
        const auto next = BdaLoadAddress(state, binary(spv::OpIAdd, u32, constant(4), binary(spv::OpIMul, u32, Select(state, u32, last, binary(spv::OpISub, u32, index, constant(1)), index), constant(8))));
        const auto bound = Select(state, u64, binary(spv::OpLogicalOr, boolean, last, binary(spv::OpULessThan, boolean, finish, next)), finish, next);
        const auto range = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, rangeType, range, begin, bound, base);
        leave(range);
    } else if (storePages) {
        const bool writes = (permission & BdaAbi::Write) != 0u;
        const auto paged = flagged(writes ? BdaAbi::Spill | BdaAbi::Masked : BdaAbi::Spill);
        const auto enabled = state.bdaStorePageSpecialization != 0 ? binary(spv::OpINotEqual, boolean, state.bdaStorePageSpecialization, constant(0u)) : ConstantBool(state, true);
        const auto pointer = EmitValueOrDefaultIfCondition(state, binary(spv::OpLogicalAnd, boolean, paged, enabled), u64, result, [&] {
            const auto value = state.module.AllocateId();
            state.module.AddFunction(spv::OpFunctionCall, u64, value, state.bdaStorePageFunction, address, bytes, result, permissions, ConstantBool(state, writes));
            return value;
        });
        const auto unpaged = binary(spv::OpLogicalAnd, boolean, paged, Unary(state, spv::OpLogicalNot, boolean, enabled));
        fail(binary(spv::OpLogicalOr, boolean, binary(spv::OpIEqual, boolean, pointer, BdaConstant(state, 0u)), unpaged), BdaAbi::FaultReason::StorePages);
        if (tracksWrites) EmitBdaMarkWritten(state, permissions, written, begin, address, end);
        leave(pointer);
    } else {
        if (tracksWrites) EmitBdaMarkWritten(state, permissions, written, begin, address, end);
        leave(result);
    }
    EmitLabel(state, outerContinue);
    state.module.AddFunction(spv::OpBranch, outer);
    EmitLabel(state, outerMerge);
    state.module.AddFunction(exits);
    state.module.AddFunction(spv::OpReturnValue, exits[2]);
    state.module.AddFunction(spv::OpFunctionEnd);
    return function;
}

}

void DefineBdaAnchorFunction(SpirvEmitterState& state) {
    if (state.bdaAnchorFunction == 0) state.bdaAnchorFunction = DefineBdaLookup(state, "bda_anchor_range", false, BdaAbi::Read, true);
}

void DefineGetBdaPointer(SpirvEmitterState& state) {
    if (state.faultBufferVariable != 0) DefineBdaFaultFunction(state);
    if (!state.program.Info().usesDma) return;
    if (state.program.Info().bdaWrites && state.faultBufferVariable != 0) {
        state.bdaStorePageFunction = DefineBdaStorePagePointer(state);
        if (StageOf(state) == IrShaderStage::Compute) state.bdaStorePageSpecialization = state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::StorePages, 0u);
    }
    if (state.faultBufferVariable != 0 && state.bdaResidentFunction == 0) state.bdaResidentFunction = DefineBdaResident(state);
    state.bdaPointerFunction = DefineBdaLookup(state, "get_bda_pointer", true);
    if (!BdaByteReadsForced()) state.bdaProbeFunction = DefineBdaLookup(state, "probe_bda_pointer", false);
    DefineBdaDwordReadFunctions(state);
    DefineBdaSpanReadFunctions(state);
    CollectBdaAnchors(state);
    if (!state.bdaAnchors.empty()) DefineBdaAnchorFunction(state);
    if (state.program.Info().bdaWrites) {
        state.bdaWritePointerFunction = DefineBdaLookup(state, "get_bda_write_pointer", true, BdaAbi::Write);
        if (!BdaByteReadsForced()) state.bdaWriteProbeFunction = DefineBdaLookup(state, "probe_bda_write_pointer", false, BdaAbi::Write);
        state.bdaAtomicPointerFunction = DefineBdaLookup(state, "get_bda_atomic_pointer", true, BdaAbi::Read | BdaAbi::Write);
        DefineBdaByteWriteFunctions(state);
    }
}

}
