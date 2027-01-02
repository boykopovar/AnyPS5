#include "SpirvBackend/SpirvBda.hpp"
#include "SpirvBackend/SpirvRuntimeBuffer.hpp"
#include "SpirvBackend/SpirvEmitterInstructions.hpp"
#include "SpirvBackend/SpirvMemory/SpirvSubgroup.hpp"
#include "SpirvBackend/SpirvBufferFormat.hpp"
#include "SpirvBackend/SpirvMemory/SpirvBufferAccess.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "RdnaDecoder/DiagnosticSink.hpp"
#include <spirv/unified1/GLSL.std.450.h>
#include <spirv/unified1/spirv.hpp>
#include <spirv/unified1/GLSL.std.450.h>
#include <algorithm>
#include <array>
#include <optional>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <unordered_set>
#include <span>
#include <utility>
#include <vector>

namespace ShaderRecompiler {
namespace {

std::uint32_t AndCondition(SpirvEmitterState& state, std::uint32_t lhs, std::uint32_t rhs) {
    return Binary(state, spv::OpLogicalAnd, TypeBool(state), lhs, rhs);
}

struct WordPair {
    std::uint32_t low = 0;
    std::uint32_t high = 0;
};

WordPair AddWordPair(SpirvEmitterState& state, const WordPair& value, const WordPair& addend) {
    const auto low = Binary(state, spv::OpIAdd, TypeU32(state), value.low, addend.low);
    const auto carry = Binary(state, spv::OpULessThan, TypeBool(state), low, value.low);
    const auto carryValue = Select(state, TypeU32(state), carry, ConstantU32(state, 1u), ConstantU32(state, 0u));
    const auto high = Binary(state, spv::OpIAdd, TypeU32(state), Binary(state, spv::OpIAdd, TypeU32(state), value.high, addend.high), carryValue);
    return {low, high};
}

std::uint32_t ScratchByteAddress(SpirvValueEmitContext& ctx, const MemoryInfo& mem, std::uint32_t low, std::uint32_t high) {
    auto& state = ctx.state;
    const auto immediate = static_cast<std::int32_t>(mem.offset);
    const WordPair addend{ConstantU32(state, static_cast<std::uint32_t>(immediate)), ConstantU32(state, immediate < 0 ? 0xffffffffu : 0u)};
    const auto sum = AddWordPair(state, {low, high}, addend);
    const auto valid = Binary(state, spv::OpIEqual, TypeBool(state), sum.high, ConstantU32(state, 0u));
    return Select(state, TypeU32(state), valid, sum.low, ConstantU32(state, 0xffffffffu));
}

struct SharedAtomicOverride {
    std::uint32_t address = 0;
    std::uint32_t value = 0;
    std::uint32_t active = 0;
};

std::uint32_t ByteAddress(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem, std::uint32_t addressOverride = 0) {
    auto& state = ctx.state;
    switch (mem.kind) {
    case ResourceKind::Lds:
    case ResourceKind::Gds:
        if (mem.kind == ResourceKind::Lds && addressOverride == 0u) {
            if (const auto found = state.requirements.functionLdsAddresses.find(&inst); found != state.requirements.functionLdsAddresses.end()) {
                return ConstantU32(state, found->second + mem.offset);
            }
        }
        {
            const auto base = addressOverride != 0u ? addressOverride : ctx.Arg(inst, 0);
            if (mem.offset == 0u) {
                return base;
            }
            return Binary(state, spv::OpIAdd, TypeU32(state), base, ConstantU32(state, mem.offset));
        }
    case ResourceKind::Scratch:
        return ScratchByteAddress(ctx, mem, ctx.Arg(inst, 1), ctx.Arg(inst, 2));
    default:
        ctx.Fail(inst, "has a memory kind without a dword-addressed emitter");
    }
}

std::uint32_t DwordIndex(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem, std::uint32_t addressOverride = 0) {
    return Binary(ctx.state, spv::OpShiftRightLogical, TypeU32(ctx.state), ByteAddress(ctx, inst, mem, addressOverride), ConstantU32(ctx.state, 2u));
}

std::uint32_t ActiveArgument(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return ctx.Arg(inst, inst.ArgumentCount() - 1u);
}

std::uint32_t LdsSharedLoad32(SpirvEmitterState& state, std::uint32_t index, std::uint32_t semantics = spv::MemorySemanticsMaskNone, std::uint32_t scope = spv::ScopeWorkgroup) {
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto highHalf = Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, u32, index, ConstantU32(state, 1u)), ConstantU32(state, 0u));
    const auto shift = state.module.Constant(spv::OpConstant, u64, 32u, 0u);
    const auto word64 = state.module.AllocateId();
    state.module.AddFunction(spv::OpAtomicLoad, u64, word64, EmitLdsSharedU64Pointer(state, index), ConstantU32(state, scope), ConstantU32(state, semantics));
    const auto low = Unary(state, spv::OpUConvert, u32, word64);
    const auto high = Unary(state, spv::OpUConvert, u32, Binary(state, spv::OpShiftRightLogical, u64, word64, shift));
    return Select(state, u32, highHalf, high, low);
}

template<typename TFallback>
std::uint32_t LdsSharedLoad32OrFallback(SpirvEmitterState& state, std::uint32_t index, TFallback&& fallback, std::uint32_t semantics = spv::MemorySemanticsMaskNone, std::uint32_t scope = spv::ScopeWorkgroup) {
    const auto dwords = LdsDwordCount(state);
    if ((dwords & 1u) == 0u) return LdsSharedLoad32(state, index, semantics, scope);
    const auto inPaired = Binary(state, spv::OpULessThan, TypeBool(state), index, ConstantU32(state, dwords & ~1u));
    return EmitValueIfElse(state, inPaired, TypeU32(state), [&] { return LdsSharedLoad32(state, index, semantics, scope); }, std::forward<TFallback>(fallback));
}

template<typename TNext>
std::uint32_t LdsSharedAtomic32(SpirvEmitterState& state, std::uint32_t index, TNext&& next) {
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto highHalf = Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, u32, index, ConstantU32(state, 1u)), ConstantU32(state, 0u));
    const auto shift = state.module.Constant(spv::OpConstant, u64, 32u, 0u);
    const auto lowMask = state.module.Constant(spv::OpConstant, u64, 0xffffffffu, 0u);
    const auto highMask = state.module.Constant(spv::OpConstant, u64, 0u, 0xffffffffu);
    const auto old64 = AtomicUpdateTyped(state, EmitLdsSharedU64Pointer(state, index), ResourceKind::Lds, u64, [&](std::uint32_t current64) {
        const auto currentLow = Unary(state, spv::OpUConvert, u32, current64);
        const auto currentHigh = Unary(state, spv::OpUConvert, u32, Binary(state, spv::OpShiftRightLogical, u64, current64, shift));
        const auto current32 = Select(state, u32, highHalf, currentHigh, currentLow);
        const auto updated32 = next(current32);
        const auto updated64 = Unary(state, spv::OpUConvert, u64, updated32);
        const auto keepMask = Select(state, u64, highHalf, lowMask, highMask);
        const auto inserted = Select(state, u64, highHalf, Binary(state, spv::OpShiftLeftLogical, u64, updated64, shift), updated64);
        return Binary(state, spv::OpBitwiseOr, u64, Binary(state, spv::OpBitwiseAnd, u64, current64, keepMask), inserted);
    });
    const auto oldLow = Unary(state, spv::OpUConvert, u32, old64);
    const auto oldHigh = Unary(state, spv::OpUConvert, u32, Binary(state, spv::OpShiftRightLogical, u64, old64, shift));
    return Select(state, u32, highHalf, oldHigh, oldLow);
}

template<typename TNext, typename TFallback>
std::uint32_t LdsSharedAtomic32OrFallback(SpirvEmitterState& state, std::uint32_t index, TNext&& next, TFallback&& fallback) {
    const auto dwords = LdsDwordCount(state);
    if ((dwords & 1u) == 0u) return LdsSharedAtomic32(state, index, std::forward<TNext>(next));
    const auto inPaired = Binary(state, spv::OpULessThan, TypeBool(state), index, ConstantU32(state, dwords & ~1u));
    return EmitValueIfElse(state, inPaired, TypeU32(state), [&] { return LdsSharedAtomic32(state, index, next); }, std::forward<TFallback>(fallback));
}

std::uint32_t LoadWordInBounds(SpirvValueEmitContext& ctx, const MemoryResourceAccess& resource, std::uint32_t index) {
    auto& state = ctx.state;
    const auto load = [&](std::uint32_t element) {
        const auto pointer = EmitMemoryElementPointer(state, resource, element);
        const auto value = state.module.AllocateId();
        if (resource.memoryAccess != 0u) EmitCoherentLoad(state, value, pointer, resource.memoryAccess);
        else state.module.AddFunction(spv::OpLoad, TypeU32(state), value, pointer);
        return value;
    };
    if (resource.kind == ResourceKind::Lds && state.requirements.ldsSharedInt64Atomics && !InFunctionStorage(state, ResourceKind::Lds)) {
        return LdsSharedLoad32OrFallback(state, index, [&] { return load(index); });
    }
    if (resource.misalignment == 0u) return load(index);
    const auto shift = resource.misalignment * 8u;
    const auto low = Binary(state, spv::OpShiftRightLogical, TypeU32(state), load(index), ConstantU32(state, shift));
    const auto high = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), load(EmitAddU32(state, index, ConstantU32(state, 1u))), ConstantU32(state, 32u - shift));
    return Binary(state, spv::OpBitwiseOr, TypeU32(state), low, high);
}

void StoreMisalignedBits(SpirvValueEmitContext& ctx, const MemoryResourceAccess& resource, std::uint32_t index, std::uint32_t mask, std::uint32_t value) {
    auto& state = ctx.state;
    const auto shift = resource.misalignment * 8u;
    const auto merge = [&](std::uint32_t element, spv::Op direction, std::uint32_t amount) {
        const auto partMask = Binary(state, direction, TypeU32(state), mask, ConstantU32(state, amount));
        const auto partValue = Binary(state, direction, TypeU32(state), value, ConstantU32(state, amount));
        AtomicUpdate(state, EmitMemoryElementPointer(state, resource, element), resource.kind, [&](std::uint32_t old) {
            return Binary(state, spv::OpBitwiseOr, TypeU32(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), old, Unary(state, spv::OpNot, TypeU32(state), partMask)), partValue);
        });
    };
    merge(index, spv::OpShiftLeftLogical, shift);
    merge(EmitAddU32(state, index, ConstantU32(state, 1u)), spv::OpShiftRightLogical, 32u - shift);
}

void StoreMisalignedSubword(SpirvValueEmitContext& ctx, const MemoryResourceAccess& resource, std::uint32_t address, std::uint32_t index, std::uint32_t bits, std::uint32_t data) {
    auto& state = ctx.state;
    if (bits != 8u && bits != 16u) {
        ctx.Fail("subword store has an unsupported width");
    }
    const auto shift = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), address, ConstantU32(state, 3u)), ConstantU32(state, 3u));
    const auto fieldMask = ConstantU32(state, bits == 8u ? 0xffu : 0xffffu);
    const auto mask = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), fieldMask, shift);
    StoreMisalignedBits(ctx, resource, index, mask, Binary(state, spv::OpShiftLeftLogical, TypeU32(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), data, fieldMask), shift));
}

void RequireAlignedAtomic(SpirvValueEmitContext& ctx, const MemoryResourceAccess& resource) {
    if (resource.misalignment != 0u) ctx.Fail("buffer atomic on a V# whose base is not DWORD aligned");
}

std::uint32_t LoadSubwordInBounds(SpirvValueEmitContext& ctx, const MemoryResourceAccess& resource, std::uint32_t address, std::uint32_t index, std::uint32_t bits, bool signExtend) {
    auto& state = ctx.state;
    if (bits != 8u && bits != 16u) {
        ctx.Fail("subword load has an unsupported width");
    }
    const auto word = LoadWordInBounds(ctx, resource, index);
    const auto byte = Binary(state, spv::OpBitwiseAnd, TypeU32(state), address, ConstantU32(state, 3u));
    const auto shift = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), byte, ConstantU32(state, 3u));
    const auto value = Binary(state, spv::OpBitwiseAnd, TypeU32(state), Binary(state, spv::OpShiftRightLogical, TypeU32(state), word, shift), ConstantU32(state, bits == 8u ? 0xffu : 0xffffu));
    if (!signExtend) {
        return value;
    }
    const auto left = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), value, ConstantU32(state, 32u - bits));
    return Binary(state, spv::OpShiftRightArithmetic, TypeU32(state), left, ConstantU32(state, 32u - bits));
}

std::uint32_t LoadEnable(SpirvEmitterState& state, const MemoryResourceAccess& resource, std::uint32_t index, std::uint32_t active) {
    const auto inBounds = EmitMemoryElementInBounds(state, resource, index);
    return active == 0u ? inBounds : Binary(state, spv::OpLogicalAnd, TypeBool(state), active, inBounds);
}

std::uint32_t LoadWordPrepared(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem, const MemoryResourceAccess& resource, std::uint32_t active) {
    auto& state = ctx.state;
    const auto index = EmitMemoryElementIndex(state, resource, DwordIndex(ctx, inst, mem));
    const auto enable = LoadEnable(state, resource, index, active);
    if (!LoadsSelectable(state, resource)) return EmitValueOrZeroIfCondition(state, enable, [&] { return LoadWordInBounds(ctx, resource, index); });
    return EmitValueOrZero(state, enable, LoadWordInBounds(ctx, resource, GuardedElementIndex(state, resource, enable, index)));
}

std::uint32_t LoadWord(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem) {
    return LoadWordPrepared(ctx, inst, mem, PrepareMemoryResourceAccess(ctx.state, mem), ActiveArgument(ctx, inst));
}

std::uint32_t LoadSubwordPrepared(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem, const MemoryResourceAccess& resource, std::uint32_t bits, bool signExtend, std::uint32_t active) {
    auto& state = ctx.state;
    const auto address = ByteAddress(ctx, inst, mem);
    const auto rawIndex = Binary(state, spv::OpShiftRightLogical, TypeU32(state), address, ConstantU32(state, 2u));
    const auto index = EmitMemoryElementIndex(state, resource, rawIndex);
    const auto enable = LoadEnable(state, resource, index, active);
    if (!LoadsSelectable(state, resource)) return EmitValueOrZeroIfCondition(state, enable, [&] { return LoadSubwordInBounds(ctx, resource, address, index, bits, signExtend); });
    return EmitValueOrZero(state, enable, LoadSubwordInBounds(ctx, resource, address, GuardedElementIndex(state, resource, enable, index), bits, signExtend));
}

std::uint32_t LoadSubword(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem, std::uint32_t bits) {
    return LoadSubwordPrepared(ctx, inst, mem, PrepareMemoryResourceAccess(ctx.state, mem), bits, false, ActiveArgument(ctx, inst));
}

std::uint32_t ConstantDeviceAddress(SpirvEmitterState& state, std::uint64_t value) {
    return state.module.Constant(spv::OpConstant, TypeScalarU64(state), static_cast<std::uint32_t>(value), static_cast<std::uint32_t>(value >> 32u));
}

std::uint32_t DeviceAddressFromWords(SpirvEmitterState& state, std::uint32_t low, std::uint32_t high) {
    const auto low64 = Unary(state, spv::OpUConvert, TypeScalarU64(state), low);
    const auto high64 = Binary(state, spv::OpShiftLeftLogical, TypeScalarU64(state), Unary(state, spv::OpUConvert, TypeScalarU64(state), high), ConstantDeviceAddress(state, 32u));
    return Binary(state, spv::OpBitwiseOr, TypeScalarU64(state), low64, high64);
}

std::uint32_t GuestAddressBase(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem) {
    auto& state = ctx.state;
    auto low = ctx.Arg(inst, 1);
    if (mem.kind == ResourceKind::ScalarAddress) {
        low = Binary(state, spv::OpBitwiseAnd, TypeU32(state), low, ConstantU32(state, ~3u));
    }
    if (mem.addressIsFull) {
        return DeviceAddressFromWords(state, low, ctx.Arg(inst, 2));
    }
    const IrValue* argument = inst.Argument(0);
    const IrValue* handle = argument != nullptr ? argument->Resolve() : nullptr;
    if (handle == nullptr || handle->Opcode() != IrOpcode::GetAddressResource || handle->ArgumentCount() != 2u) {
        ctx.Fail(inst, "has no address base pair");
    }
    auto baseLow = ctx.Arg(*handle, 0);
    if (mem.kind == ResourceKind::ScalarAddress) {
        baseLow = Binary(state, spv::OpBitwiseAnd, TypeU32(state), baseLow, ConstantU32(state, ~3u));
    }
    const auto base = DeviceAddressFromWords(state, baseLow, ctx.Arg(*handle, 1));
    return AddBdaAddress(ctx, inst, base, Unary(state, spv::OpUConvert, TypeScalarU64(state), low), false);
}

std::uint32_t GuestAddress(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem) {
    const auto address = GuestAddressBase(ctx, inst, mem);
    auto immediate = static_cast<std::int32_t>(mem.offset);
    if (mem.kind == ResourceKind::ScalarAddress) {
        immediate = static_cast<std::int32_t>(static_cast<std::uint32_t>(immediate) & ~3u);
    }
    return AddBdaImmediate(ctx, inst, address, immediate);
}

std::uint32_t GuestAddressLow(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem) {
    const auto low = ctx.Arg(inst, 1);
    if (mem.kind != ResourceKind::ScalarAddress) return low;
    return Binary(ctx.state, spv::OpBitwiseAnd, TypeU32(ctx.state), low, ConstantU32(ctx.state, ~3u));
}

std::array<std::uint32_t, 4> ReadBdaDwords(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem, std::uint32_t dwords, std::uint32_t used) {
    const auto lookup = [&] { return EmitBdaDwordReads(ctx, inst, GuestAddressBase(ctx, inst, mem), mem.offset, dwords, false, used); };
    const auto* anchor = FindBdaAnchor(ctx.state, inst);
    if (anchor == nullptr) return lookup();
    return EmitAnchoredBdaRead(ctx.state, inst, *anchor, GuestAddressLow(ctx, inst, mem), static_cast<std::int32_t>(mem.offset), 32u, dwords, used, lookup);
}

std::uint32_t ReadBda(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem, std::uint32_t bits) {
    const auto lookup = [&] { return std::array<std::uint32_t, 4>{EmitBdaRead(ctx, inst, GuestAddress(ctx, inst, mem), bits)}; };
    const auto* anchor = FindBdaAnchor(ctx.state, inst);
    if (anchor == nullptr) return lookup()[0];
    auto immediate = mem.offset;
    if (mem.kind == ResourceKind::ScalarAddress) immediate &= ~3u;
    return EmitAnchoredBdaRead(ctx.state, inst, *anchor, GuestAddressLow(ctx, inst, mem), static_cast<std::int32_t>(immediate), bits, 1u, 1u, lookup)[0];
}

bool SameAddressValue(const IrValue* left, const IrValue* right, std::uint32_t depth = 0u) {
    if (left == right) return true;
    if (left == nullptr || right == nullptr || depth > 3u || left->Opcode() != right->Opcode() || left->ArgumentCount() != right->ArgumentCount()) return false;
    if (left->HasImmediate() || right->HasImmediate()) return left->HasImmediate() && right->HasImmediate() && left->ArgumentCount() == 0u && left->ImmediateU32() == right->ImmediateU32();
    if (left->Opcode() != IrOpcode::GetAddressResource && left->Opcode() != IrOpcode::SelectU32) return false;
    for (std::size_t index = 0; index < left->ArgumentCount(); ++index) {
        const IrValue* first = left->Argument(index);
        const IrValue* second = right->Argument(index);
        if (first == nullptr || second == nullptr || !SameAddressValue(first->Resolve(), second->Resolve(), depth + 1u)) return false;
    }
    return true;
}

bool WritesMemory(IrOpcode opcode) {
    const auto buffer = BufferAccessOf(opcode);
    const auto shared = SharedAccessOf(opcode);
    const auto address = AddressOpcodeInfoOf(opcode).access;
    const auto image = ImageOpcodeInfoOf(opcode).access;
    return buffer == BufferAccess::Write || buffer == BufferAccess::Atomic || (shared != SharedAccess::None && shared != SharedAccess::Read) || address == AddressAccess::Write || address == AddressAccess::Atomic ||
        image == ImageAccess::Write || image == ImageAccess::Atomic || opcode == IrOpcode::Barrier || opcode == IrOpcode::StoreVectorWindow || opcode == IrOpcode::StoreSplitState;
}

std::vector<std::pair<const IrValue*, std::uint32_t>> AdjacentBdaLoads(const SpirvEmitterState& state, const IrValue& inst, const MemoryInfo& mem) {
    std::vector<std::pair<const IrValue*, std::uint32_t>> members;
    const IrBlock* block = inst.Parent();
    if (block == nullptr || state.laneCount != 1u || (mem.offset & 3u) != 0u) return members;
    const auto& instructions = block->Instructions();
    auto next = std::find(instructions.begin(), instructions.end(), &inst);
    if (next == instructions.end()) return members;
    std::uint32_t taken = 1u;
    for (++next; next != instructions.end(); ++next) {
        const IrValue* other = *next;
        if (other->Opcode() != inst.Opcode()) {
            if (WritesMemory(other->Opcode()) || (state.waveStoreBarriers && other->Opcode() == IrOpcode::Waitcnt)) break;
            continue;
        }
        const auto& otherMemory = state.program.Resources().memoryInfo.at(other->Flags<MemoryFlags>().index);
        if (otherMemory.planningOnly || otherMemory.kind != mem.kind || otherMemory.addressIsFull != mem.addressIsFull || otherMemory.coherent != mem.coherent || other->ArgumentCount() != inst.ArgumentCount()) continue;
        bool sameArguments = true;
        for (std::size_t index = 0; index < inst.ArgumentCount(); ++index) {
            const IrValue* left = inst.Argument(index);
            const IrValue* right = other->Argument(index);
            if (left == nullptr || right == nullptr || !SameAddressValue(left->Resolve(), right->Resolve())) sameArguments = false;
        }
        const auto delta = otherMemory.offset - mem.offset;
        if (!sameArguments || delta == 0u || delta > 12u || (delta & 3u) != 0u || (taken & (1u << (delta / 4u))) != 0u) continue;
        taken |= 1u << (delta / 4u);
        members.emplace_back(other, delta / 4u);
    }
    return members;
}

std::vector<const IrValue*> LoopGroupBdaLoads(const SpirvEmitterState& state, const IrValue& inst, const MemoryInfo& mem, std::uint32_t components, std::size_t limit = 7u) {
    std::vector<const IrValue*> members;
    const IrBlock* block = inst.Parent();
    if (block == nullptr || state.laneCount != 1u || state.bdaProbeFunction == 0 || !state.bdaStopsInvocations) return members;
    if (FindBdaAnchor(state, inst) != nullptr) return members;
    const auto& instructions = block->Instructions();
    auto next = std::find(instructions.begin(), instructions.end(), &inst);
    if (next == instructions.end()) return members;
    for (++next; next != instructions.end() && members.size() < limit; ++next) {
        const IrValue* other = *next;
        if (WritesMemory(other->Opcode())) break;
        if (other->Opcode() != inst.Opcode() || other->ArgumentCount() != inst.ArgumentCount() || state.bdaLoopGroupedLoads.contains(other)) continue;
        const auto& otherMemory = state.program.Resources().memoryInfo.at(other->Flags<MemoryFlags>().index);
        if (otherMemory.planningOnly || otherMemory.kind != mem.kind || otherMemory.addressIsFull != mem.addressIsFull || otherMemory.coherent != mem.coherent || RoutesApertures(state, otherMemory)) continue;
        bool sameArguments = true;
        for (std::size_t index = 0; index < inst.ArgumentCount() && sameArguments; ++index) {
            const IrValue* left = inst.Argument(index);
            const IrValue* right = other->Argument(index);
            sameArguments = left != nullptr && right != nullptr && SameAddressValue(left->Resolve(), right->Resolve());
        }
        if (!sameArguments || FindBdaAnchor(state, *other) != nullptr || (components != 0u && UsedBdaDwords(*other, components) == 0u) || (components == 0u && (otherMemory.offset & 3u) != 0u)) continue;
        members.push_back(other);
    }
    return members;
}

std::uint32_t LoadBda(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem, std::uint32_t bits) {
    auto& state = ctx.state;
    if (bits == 32u) {
        if (const auto grouped = state.bdaLoopGroupedLoads.find(&inst); grouped != state.bdaLoopGroupedLoads.end()) {
            const auto value = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), value, grouped->second.first, grouped->second.second / 4u, grouped->second.second % 4u);
            return value;
        }
        if (state.sharesReadSites && (mem.offset & 3u) == 0u && mem.offset < 0x80000000u && !state.bdaGroupedLoads.contains(&inst)) {
            auto loads = LoopGroupBdaLoads(state, inst, mem, 0u, 31u);
            loads.insert(loads.begin(), &inst);
            const auto offsetOf = [&](const IrValue* load) { return state.program.Resources().memoryInfo.at(load->Flags<MemoryFlags>().index).offset; };
            std::erase_if(loads, [&](const IrValue* load) { return offsetOf(load) >= 0x80000000u; });
            std::vector<std::uint32_t> offsets;
            for (const auto* load : loads) offsets.push_back(offsetOf(load));
            std::sort(offsets.begin(), offsets.end());
            offsets.erase(std::unique(offsets.begin(), offsets.end()), offsets.end());
            std::vector<std::uint32_t> starts;
            for (const auto offset : offsets) if (starts.empty() || offset >= starts.back() + 16u) starts.push_back(offset);
            if (starts.size() >= 2u && starts.size() <= 8u) {
                std::vector<BdaLoopRead> reads(starts.size());
                for (std::size_t window = 0; window < starts.size(); ++window) reads[window].offset = starts[window];
                std::vector<std::pair<const IrValue*, std::uint32_t>> places;
                for (const auto* load : loads) {
                    const auto offset = offsetOf(load);
                    const auto window = static_cast<std::uint32_t>(std::upper_bound(starts.begin(), starts.end(), offset) - starts.begin() - 1);
                    const auto dword = (offset - starts[window]) / 4u;
                    if (reads[window].inst == nullptr) reads[window].inst = load;
                    reads[window].used |= 1u << dword;
                    places.emplace_back(load, window * 4u + dword);
                }
                const auto vector = TypeU32Vector(state, 4);
                const auto arrayType = state.module.Type(spv::OpTypeArray, vector, ConstantU32(state, static_cast<std::uint32_t>(reads.size())));
                const auto all = EmitValueOrDefaultIfCondition(state, ActiveArgument(ctx, inst), arrayType, state.module.Constant(spv::OpConstantNull, arrayType), [&]() {
                    const auto results = EmitBdaDwordReadLoop(ctx, GuestAddressBase(ctx, inst, mem), reads);
                    std::vector<std::uint32_t> words{spv::OpCompositeConstruct, arrayType, 0u};
                    for (const auto& result : results) {
                        const auto part = state.module.AllocateId();
                        state.module.AddFunction(spv::OpCompositeConstruct, vector, part, result[0], result[1], result[2], result[3]);
                        words.push_back(part);
                    }
                    words[2] = state.module.AllocateId();
                    state.module.AddFunction(std::span<const std::uint32_t>(words));
                    return words[2];
                });
                for (const auto& [load, place] : places) state.bdaLoopGroupedLoads[load] = {all, place};
                const auto place = state.bdaLoopGroupedLoads.at(&inst).second;
                const auto value = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), value, all, place / 4u, place % 4u);
                return value;
            }
        }
        if (const auto grouped = state.bdaGroupedLoads.find(&inst); grouped != state.bdaGroupedLoads.end()) {
            const auto value = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), value, grouped->second.first, grouped->second.second);
            return value;
        }
        const auto members = AdjacentBdaLoads(state, inst, mem);
        if (!members.empty()) {
            std::uint32_t used = 1u;
            for (const auto& member : members) used |= 1u << member.second;
            const auto vector = TypeU32Vector(state, 4);
            const auto zero = ConstantU32(state, 0u);
            const auto none = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeConstruct, vector, none, zero, zero, zero, zero);
            const auto all = EmitValueOrDefaultIfCondition(state, ActiveArgument(ctx, inst), vector, none, [&]() {
                const auto values = ReadBdaDwords(ctx, inst, mem, 4u, used);
                const auto read = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeConstruct, vector, read, values[0], values[1], values[2], values[3]);
                return read;
            });
            for (const auto& member : members) state.bdaGroupedLoads[member.first] = {all, member.second};
            const auto value = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), value, all, 0u);
            return value;
        }
    }
    return EmitValueOrZeroIfCondition(ctx.state, ActiveArgument(ctx, inst), [&]() {
        return ReadBda(ctx, inst, mem, bits);
    });
}

void StoreWordInBounds(SpirvValueEmitContext& ctx, const MemoryResourceAccess& resource, std::uint32_t index, std::uint32_t data) {
    auto& state = ctx.state;
    if (resource.kind == ResourceKind::Lds && state.requirements.ldsSharedInt64Atomics && !InFunctionStorage(state, ResourceKind::Lds)) {
        static_cast<void>(LdsSharedAtomic32OrFallback(state, index, [&](std::uint32_t) { return data; }, [&] {
            if (resource.memoryAccess != 0u) state.module.AddFunction(spv::OpStore, EmitMemoryElementPointer(state, resource, index), data, resource.memoryAccess);
            else state.module.AddFunction(spv::OpStore, EmitMemoryElementPointer(state, resource, index), data);
            return ConstantU32(state, 0u);
        }));
        return;
    }
    if (resource.misalignment != 0u) {
        StoreMisalignedBits(ctx, resource, index, ConstantU32(state, 0xffffffffu), data);
        return;
    }
    if (resource.memoryAccess != 0u) state.module.AddFunction(spv::OpStore, EmitMemoryElementPointer(state, resource, index), data, resource.memoryAccess);
    else state.module.AddFunction(spv::OpStore, EmitMemoryElementPointer(state, resource, index), data);
}

void StoreSubwordInBounds(SpirvValueEmitContext& ctx, const MemoryInfo& mem, const MemoryResourceAccess& resource, std::uint32_t address, std::uint32_t index, std::uint32_t bits, std::uint32_t data) {
    auto& state = ctx.state;
    if (bits != 8u && bits != 16u) {
        ctx.Fail("subword store has an unsupported width");
    }
    const auto shift = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), address, ConstantU32(state, 3u)), ConstantU32(state, 3u));
    const auto fieldMask = ConstantU32(state, bits == 8u ? 0xffu : 0xffffu);
    const auto mask = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), fieldMask, shift);
    const auto value = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), data, fieldMask), shift);
    const auto merge = [&](std::uint32_t old) {
        return Binary(state, spv::OpBitwiseOr, TypeU32(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), old, Unary(state, spv::OpNot, TypeU32(state), mask)), value);
    };
    if (InFunctionStorage(state, mem.kind)) {
        const auto pointer = EmitMemoryElementPointer(state, resource, index);
        const auto old = state.module.AllocateId();
        if (resource.memoryAccess != 0u) {
            state.module.AddFunction(spv::OpLoad, TypeU32(state), old, pointer, resource.memoryAccess);
            state.module.AddFunction(spv::OpStore, pointer, merge(old), resource.memoryAccess);
        } else {
            state.module.AddFunction(spv::OpLoad, TypeU32(state), old, pointer);
            state.module.AddFunction(spv::OpStore, pointer, merge(old));
        }
    } else if (mem.kind == ResourceKind::Lds && state.requirements.ldsSharedInt64Atomics) {
        LdsSharedAtomic32OrFallback(state, index, merge, [&] { return AtomicUpdate(state, EmitMemoryElementPointer(state, resource, index), mem.kind, merge); });
    } else {
        AtomicUpdate(state, EmitMemoryElementPointer(state, resource, index), mem.kind, merge);
    }
}

void StoreSubwordPrepared(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem, const MemoryResourceAccess& resource, std::uint32_t bits, std::uint32_t data) {
    auto& state = ctx.state;
    const auto address = ByteAddress(ctx, inst, mem);
    const auto rawIndex = Binary(state, spv::OpShiftRightLogical, TypeU32(state), address, ConstantU32(state, 2u));
    const auto index = EmitMemoryElementIndex(state, resource, rawIndex);
    EmitIfCondition(state, EmitMemoryElementInBounds(state, resource, index), [&]() {
        if (resource.misalignment != 0u) StoreMisalignedSubword(ctx, resource, address, index, bits, data);
        else StoreSubwordInBounds(ctx, mem, resource, address, index, bits, data);
    });
}

void StoreSubword(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem, std::uint32_t bits) {
    EmitIfCondition(ctx.state, ActiveArgument(ctx, inst), [&]() {
        const auto resource = PrepareMemoryResourceAccess(ctx.state, mem);
        StoreSubwordPrepared(ctx, inst, mem, resource, bits, ctx.Arg(inst, inst.ArgumentCount() - 2u));
    });
}

void StoreWordPrepared(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem, const MemoryResourceAccess& resource, std::uint32_t data) {
    auto& state = ctx.state;
    const auto index = EmitMemoryElementIndex(state, resource, DwordIndex(ctx, inst, mem));
    EmitIfCondition(state, EmitMemoryElementInBounds(state, resource, index), [&]() {
        StoreWordInBounds(ctx, resource, index, data);
    });
}

void StoreWord(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem) {
    EmitIfCondition(ctx.state, ActiveArgument(ctx, inst), [&]() {
        const auto resource = PrepareMemoryResourceAccess(ctx.state, mem);
        StoreWordPrepared(ctx, inst, mem, resource, ctx.Arg(inst, inst.ArgumentCount() - 2u));
    });
}

std::uint32_t ConstructU32Composite(SpirvEmitterState& state, std::uint32_t components, const std::array<std::uint32_t, 4>& values) {
    const auto result = state.module.AllocateId();
    std::vector<std::uint32_t> words{spv::OpCompositeConstruct, TypeU32Composite(state, components), result};
    words.insert(words.end(), values.begin(), values.begin() + components);
    state.module.AddFunction(words);
    return result;
}

std::uint32_t LoadWideShared(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem, std::uint32_t components) {
    auto& state = ctx.state;
    const auto active = ActiveArgument(ctx, inst);
    const auto resource = PrepareMemoryResourceAccess(state, mem);
    const auto base = ByteAddress(ctx, inst, mem);
    std::array<std::uint32_t, 4> values{};
    for (std::uint32_t component = 0; component < components; component++) {
        const auto address = component == 0u ? base : Binary(state, spv::OpIAdd, TypeU32(state), base, ConstantU32(state, component * 4u));
        const auto rawIndex = Binary(state, spv::OpShiftRightLogical, TypeU32(state), address, ConstantU32(state, 2u));
        const auto index = EmitMemoryElementIndex(state, resource, rawIndex);
        const auto enable = LoadEnable(state, resource, index, active);
        values.at(component) = LoadsSelectable(state, resource) ? EmitValueOrZero(state, enable, LoadWordInBounds(ctx, resource, GuardedElementIndex(state, resource, enable, index)))
                                                                : EmitValueOrZeroIfCondition(state, enable, [&] { return LoadWordInBounds(ctx, resource, index); });
    }
    return ConstructU32Composite(state, components, values);
}

void StoreWideShared(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem, std::uint32_t components) {
    auto& state = ctx.state;
    EmitIfCondition(state, ActiveArgument(ctx, inst), [&]() {
        const auto resource = PrepareMemoryResourceAccess(state, mem);
        const auto base = ByteAddress(ctx, inst, mem);
        for (std::uint32_t component = 0; component < components; component++) {
            const auto address = component == 0u ? base : Binary(state, spv::OpIAdd, TypeU32(state), base, ConstantU32(state, component * 4u));
            const auto rawIndex = Binary(state, spv::OpShiftRightLogical, TypeU32(state), address, ConstantU32(state, 2u));
            const auto index = EmitMemoryElementIndex(state, resource, rawIndex);
            EmitIfCondition(state, EmitMemoryElementInBounds(state, resource, index), [&]() {
                StoreWordInBounds(ctx, resource, index, ctx.Arg(inst, component + 1u));
            });
        }
    });
}

const MemoryInfo& BufferMemory(SpirvValueEmitContext& ctx, const IrValue& inst) {
    const auto& mem = ctx.Memory(inst);
    if (mem.kind != ResourceKind::Buffer && mem.kind != ResourceKind::ScalarBuffer) {
        ctx.Fail(inst, "must access a buffer resource");
    }
    return mem;
}

const MemoryInfo& SharedMemory(SpirvValueEmitContext& ctx, const IrValue& inst) {
    const auto& mem = ctx.Memory(inst);
    if (mem.kind != ResourceKind::Lds && mem.kind != ResourceKind::Gds) {
        ctx.Fail(inst, "must access LDS or GDS");
    }
    return mem;
}


}

std::vector<const IrValue*> BdaReadSites(const SpirvEmitterState& state) {
    std::vector<const IrValue*> sites;
    std::unordered_set<const IrValue*> grouped;
    const auto& memory = state.program.Resources().memoryInfo;
    for (const IrBlock* block : state.program.BlockOrder()) {
        for (const IrValue* inst : block->Instructions()) {
            const auto info = AddressOpcodeInfoOf(inst->Opcode());
            const auto index = inst->Flags<MemoryFlags>().index;
            if (info.access != AddressAccess::Read || index >= memory.size() || grouped.contains(inst)) continue;
            const auto& mem = memory[index];
            if (mem.planningOnly || RoutesApertures(state, mem)) continue;
            if (mem.kind != ResourceKind::ScalarAddress && mem.kind != ResourceKind::Flat && mem.kind != ResourceKind::Global) continue;
            if (info.dataBits == 32u && info.components == 1u) {
                for (const auto& member : AdjacentBdaLoads(state, *inst, mem)) grouped.insert(member.first);
            } else if (info.components > 1u && UsedBdaDwords(*inst, info.components) == 0u) {
                continue;
            }
            sites.push_back(inst);
        }
    }
    return sites;
}

namespace {

struct ApertureAddress {
    std::uint32_t low = 0;
    std::uint32_t shared = 0;
    std::uint32_t priv = 0;
};

ApertureAddress SplitAperture(SpirvEmitterState& state, std::uint32_t address) {
    const auto u32 = TypeU32(state);
    const auto high = Unary(state, spv::OpUConvert, u32, Binary(state, spv::OpShiftRightLogical, TypeScalarU64(state), address, BdaConstant(state, 32u)));
    return {Unary(state, spv::OpUConvert, u32, address), Binary(state, spv::OpIEqual, TypeBool(state), high, ConstantU32(state, SharedApertureHigh)), Binary(state, spv::OpIEqual, TypeBool(state), high, ConstantU32(state, PrivateApertureHigh))};
}

std::uint32_t ApertureByteInBounds(SpirvEmitterState& state, const MemoryResourceAccess& resource, std::uint32_t byteOffset, std::uint32_t offset, std::uint32_t index) {
    const auto noWrap = Binary(state, spv::OpULessThanEqual, TypeBool(state), byteOffset, ConstantU32(state, 0xffffffffu - offset));
    return AndCondition(state, noWrap, EmitMemoryElementInBounds(state, resource, index));
}

std::uint32_t ApertureContained(SpirvEmitterState& state, std::uint32_t byteOffset, std::uint32_t bits) {
    const auto inDword = Binary(state, spv::OpBitwiseAnd, TypeU32(state), byteOffset, ConstantU32(state, 3u));
    return Binary(state, spv::OpULessThanEqual, TypeBool(state), EmitAddU32(state, inDword, ConstantU32(state, bits / 8u)), ConstantU32(state, 4u));
}

std::uint32_t LoadApertureDword(SpirvValueEmitContext& ctx, ResourceKind kind, std::uint32_t byteOffset, std::uint32_t bits) {
    auto& state = ctx.state;
    if (kind == ResourceKind::Scratch && state.program.Info().scratchDwords == 0u) return ConstantU32(state, 0u);
    MemoryInfo storage{};
    storage.kind = kind;
    const auto resource = PrepareMemoryResourceAccess(state, storage);
    const auto index = Binary(state, spv::OpShiftRightLogical, TypeU32(state), byteOffset, ConstantU32(state, 2u));
    return EmitValueOrZeroIfCondition(state, EmitMemoryElementInBounds(state, resource, index), [&] {
        return bits == 32u ? LoadWordInBounds(ctx, resource, index) : LoadSubwordInBounds(ctx, resource, byteOffset, index, bits, false);
    });
}

std::uint32_t LoadApertureByte(SpirvValueEmitContext& ctx, ResourceKind kind, std::uint32_t byteOffset, std::uint32_t offset) {
    auto& state = ctx.state;
    if (kind == ResourceKind::Scratch && state.program.Info().scratchDwords == 0u) return ConstantU32(state, 0u);
    MemoryInfo storage{};
    storage.kind = kind;
    const auto resource = PrepareMemoryResourceAccess(state, storage);
    const auto address = EmitAddU32(state, byteOffset, ConstantU32(state, offset));
    const auto index = Binary(state, spv::OpShiftRightLogical, TypeU32(state), address, ConstantU32(state, 2u));
    return EmitValueOrZeroIfCondition(state, ApertureByteInBounds(state, resource, byteOffset, offset, index), [&] {
        return LoadSubwordInBounds(ctx, resource, address, index, 8u, false);
    });
}

std::uint32_t ApertureElementInBounds(SpirvValueEmitContext& ctx, ResourceKind kind, std::uint32_t byteOffset, std::uint32_t bits) {
    auto& state = ctx.state;
    MemoryInfo storage{};
    storage.kind = kind;
    const auto resource = PrepareMemoryResourceAccess(state, storage);
    const auto last = bits / 8u - 1u;
    const auto address = EmitAddU32(state, byteOffset, ConstantU32(state, last));
    const auto index = Binary(state, spv::OpShiftRightLogical, TypeU32(state), address, ConstantU32(state, 2u));
    return ApertureByteInBounds(state, resource, byteOffset, last, index);
}

std::uint32_t LoadApertureElement(SpirvValueEmitContext& ctx, ResourceKind kind, std::uint32_t byteOffset, std::uint32_t bits) {
    auto& state = ctx.state;
    if (bits == 8u) return LoadApertureByte(ctx, kind, byteOffset, 0u);
    if (kind == ResourceKind::Scratch && state.program.Info().scratchDwords == 0u) return ConstantU32(state, 0u);
    return EmitValueOrZeroIfCondition(state, ApertureElementInBounds(ctx, kind, byteOffset, bits), [&] {
        return EmitValueIfElse(state, ApertureContained(state, byteOffset, bits), TypeU32(state), [&] {
            return LoadApertureDword(ctx, kind, byteOffset, bits);
        }, [&] {
            std::uint32_t value = ConstantU32(state, 0u);
            for (std::uint32_t byte = 0; byte < bits / 8u; ++byte) {
                const auto part = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), LoadApertureByte(ctx, kind, byteOffset, byte), ConstantU32(state, byte * 8u));
                value = Binary(state, spv::OpBitwiseOr, TypeU32(state), value, part);
            }
            return value;
        });
    });
}

void StoreApertureByte(SpirvValueEmitContext& ctx, ResourceKind kind, std::uint32_t byteOffset, std::uint32_t offset, std::uint32_t data) {
    auto& state = ctx.state;
    if (kind == ResourceKind::Scratch && state.program.Info().scratchDwords == 0u) return;
    MemoryInfo storage{};
    storage.kind = kind;
    const auto resource = PrepareMemoryResourceAccess(state, storage);
    const auto address = EmitAddU32(state, byteOffset, ConstantU32(state, offset));
    const auto index = Binary(state, spv::OpShiftRightLogical, TypeU32(state), address, ConstantU32(state, 2u));
    EmitIfCondition(state, ApertureByteInBounds(state, resource, byteOffset, offset, index), [&] { StoreSubwordInBounds(ctx, storage, resource, address, index, 8u, data); });
}

void StoreApertureDword(SpirvValueEmitContext& ctx, ResourceKind kind, std::uint32_t byteOffset, std::uint32_t bits, std::uint32_t data) {
    auto& state = ctx.state;
    if (kind == ResourceKind::Scratch && state.program.Info().scratchDwords == 0u) return;
    MemoryInfo storage{};
    storage.kind = kind;
    const auto resource = PrepareMemoryResourceAccess(state, storage);
    const auto index = Binary(state, spv::OpShiftRightLogical, TypeU32(state), byteOffset, ConstantU32(state, 2u));
    EmitIfCondition(state, EmitMemoryElementInBounds(state, resource, index), [&] {
        if (bits == 32u) {
            StoreWordInBounds(ctx, resource, index, data);
        } else {
            StoreSubwordInBounds(ctx, storage, resource, byteOffset, index, bits, data);
        }
    });
}

void StoreApertureElement(SpirvValueEmitContext& ctx, ResourceKind kind, std::uint32_t byteOffset, std::uint32_t bits, std::uint32_t data) {
    auto& state = ctx.state;
    if (bits == 8u) {
        StoreApertureByte(ctx, kind, byteOffset, 0u, data);
        return;
    }
    if (kind == ResourceKind::Scratch && state.program.Info().scratchDwords == 0u) return;
    EmitIfCondition(state, ApertureElementInBounds(ctx, kind, byteOffset, bits), [&] {
        const auto contained = ApertureContained(state, byteOffset, bits);
        EmitIfCondition(state, contained, [&] { StoreApertureDword(ctx, kind, byteOffset, bits, data); });
        EmitIfCondition(state, Unary(state, spv::OpLogicalNot, TypeBool(state), contained), [&] {
            for (std::uint32_t byte = 0; byte < bits / 8u; ++byte) {
                StoreApertureByte(ctx, kind, byteOffset, byte, Binary(state, spv::OpShiftRightLogical, TypeU32(state), data, ConstantU32(state, byte * 8u)));
            }
        });
    });
}

std::uint32_t ApertureComponentOffset(SpirvEmitterState& state, std::uint32_t low, std::uint32_t component) {
    const auto offset = component * 4u;
    const auto noWrap = Binary(state, spv::OpULessThanEqual, TypeBool(state), low, ConstantU32(state, 0xffffffffu - offset));
    return Select(state, TypeU32(state), noWrap, EmitAddU32(state, low, ConstantU32(state, offset)), ConstantU32(state, 0xffffffffu));
}

template<typename TAperture, typename TGlobal>
std::uint32_t RouteFlatAccess(SpirvEmitterState& state, std::uint32_t address, std::uint32_t type, TAperture&& aperture, TGlobal&& global) {
    const auto split = SplitAperture(state, address);
    return EmitValueIfElse(state, split.shared, type, [&] { return aperture(ResourceKind::Lds, split.low); }, [&] {
        return EmitValueIfElse(state, split.priv, type, [&] { return aperture(ResourceKind::Scratch, split.low); }, global);
    });
}

void LoadAddress(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t bits) {
    const auto& mem = ctx.Memory(inst);
    if (bits == 32u && mem.planningOnly) {
        return;
    }
    if (RoutesApertures(ctx.state, mem)) {
        ctx.Define(inst, EmitValueOrZeroIfCondition(ctx.state, ActiveArgument(ctx, inst), [&] {
            const auto address = GuestAddress(ctx, inst, mem);
            return RouteFlatAccess(ctx.state, address, TypeU32(ctx.state), [&](ResourceKind kind, std::uint32_t low) { return LoadApertureElement(ctx, kind, low, bits); }, [&] { return EmitBdaRead(ctx, inst, address, bits); });
        }));
        return;
    }
    switch (mem.kind) {
    case ResourceKind::Scratch:
        ctx.Define(inst, bits == 32u ? LoadWord(ctx, inst, mem) : LoadSubword(ctx, inst, mem, bits));
        return;
    case ResourceKind::ScalarAddress:
    case ResourceKind::Flat:
    case ResourceKind::Global:
        ctx.Define(inst, LoadBda(ctx, inst, mem, bits));
        return;
    default:
        ctx.Fail(inst, "must read a scratch or physical address resource");
    }
}

std::uint32_t LoadBdaWide(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem, std::uint32_t components) {
    auto& state = ctx.state;
    const auto fromGroup = [&](std::uint32_t all, std::uint32_t item) {
        std::array<std::uint32_t, 4> values{};
        for (std::uint32_t component = 0; component < components; ++component) {
            values[component] = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), values[component], all, item, component);
        }
        return ConstructU32Composite(state, components, values);
    };
    if (const auto grouped = state.bdaLoopGroupedLoads.find(&inst); grouped != state.bdaLoopGroupedLoads.end()) return fromGroup(grouped->second.first, grouped->second.second);
    const auto used = state.sharesReadSites ? UsedBdaDwords(inst, components) : 0u;
    if (used != 0u) {
        const auto members = LoopGroupBdaLoads(state, inst, mem, components);
        if (!members.empty()) {
            std::vector<BdaLoopRead> reads{{&inst, mem.offset, used}};
            for (const auto* member : members) reads.push_back({member, state.program.Resources().memoryInfo.at(member->Flags<MemoryFlags>().index).offset, UsedBdaDwords(*member, components)});
            const auto vector = TypeU32Vector(state, 4);
            const auto arrayType = state.module.Type(spv::OpTypeArray, vector, ConstantU32(state, static_cast<std::uint32_t>(reads.size())));
            const auto all = EmitValueOrDefaultIfCondition(state, ActiveArgument(ctx, inst), arrayType, state.module.Constant(spv::OpConstantNull, arrayType), [&]() {
                const auto results = EmitBdaDwordReadLoop(ctx, GuestAddressBase(ctx, inst, mem), reads);
                std::vector<std::uint32_t> parts;
                for (const auto& result : results) {
                    const auto part = state.module.AllocateId();
                    state.module.AddFunction(spv::OpCompositeConstruct, vector, part, result[0], result[1], result[2], result[3]);
                    parts.push_back(part);
                }
                const auto gathered = state.module.AllocateId();
                std::vector<std::uint32_t> words{spv::OpCompositeConstruct, arrayType, gathered};
                words.insert(words.end(), parts.begin(), parts.end());
                state.module.AddFunction(std::span<const std::uint32_t>(words));
                return gathered;
            });
            for (std::uint32_t item = 1; item < reads.size(); ++item) state.bdaLoopGroupedLoads[reads[item].inst] = {all, item};
            return fromGroup(all, 0u);
        }
    }
    return EmitValueOrDefaultIfCondition(state, ActiveArgument(ctx, inst), TypeU32Composite(state, components), ConstantU32CompositeZero(state, components), [&]() {
        return ConstructU32Composite(state, components, ReadBdaDwords(ctx, inst, mem, components, 0u));
    });
}

void LoadAddressWide(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t components) {
    const auto& mem = ctx.Memory(inst);
    if (mem.planningOnly) {
        return;
    }
    if (RoutesApertures(ctx.state, mem)) {
        auto& state = ctx.state;
        const auto type = TypeU32Composite(state, components);
        ctx.Define(inst, EmitValueOrDefaultIfCondition(state, ActiveArgument(ctx, inst), type, ConstantU32CompositeZero(state, components), [&] {
            const auto base = GuestAddressBase(ctx, inst, mem);
            const auto address = AddBdaImmediate(ctx, inst, base, static_cast<std::int32_t>(mem.offset));
            return RouteFlatAccess(state, address, type, [&](ResourceKind kind, std::uint32_t low) {
                std::array<std::uint32_t, 4> values{};
                for (std::uint32_t component = 0; component < components; component++) {
                    values[component] = LoadApertureElement(ctx, kind, ApertureComponentOffset(state, low, component), 32u);
                }
                return ConstructU32Composite(state, components, values);
            }, [&] { return ConstructU32Composite(state, components, EmitBdaDwordReads(ctx, inst, base, mem.offset, components)); });
        }));
        return;
    }
    switch (mem.kind) {
    case ResourceKind::ScalarAddress:
    case ResourceKind::Flat:
    case ResourceKind::Global:
        ctx.Define(inst, LoadBdaWide(ctx, inst, mem, components));
        return;
    default:
        ctx.Fail(inst, "must read a physical address resource");
    }
}

void StoreAddress(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t bits) {
    const auto& mem = ctx.Memory(inst);
    switch (mem.kind) {
    case ResourceKind::Scratch:
        if (bits == 32u) {
            StoreWord(ctx, inst, mem);
        } else {
            StoreSubword(ctx, inst, mem, bits);
        }
        return;
    case ResourceKind::ScalarAddress:
    case ResourceKind::Flat:
    case ResourceKind::Global:
        EmitIfCondition(ctx.state, ActiveArgument(ctx, inst), [&]() {
            auto& state = ctx.state;
            const auto address = GuestAddress(ctx, inst, mem);
            const auto data = ctx.Arg(inst, inst.ArgumentCount() - 2u);
            if (!RoutesApertures(state, mem)) {
                EmitBdaStore(ctx, inst, address, data, bits);
                EmitBdaStoreBarrier(state);
                return;
            }
            const auto split = SplitAperture(state, address);
            EmitIfCondition(state, split.shared, [&] { StoreApertureElement(ctx, ResourceKind::Lds, split.low, bits, data); });
            EmitIfCondition(state, split.priv, [&] { StoreApertureElement(ctx, ResourceKind::Scratch, split.low, bits, data); });
            const auto global = Unary(state, spv::OpLogicalNot, TypeBool(state), Binary(state, spv::OpLogicalOr, TypeBool(state), split.shared, split.priv));
            EmitIfCondition(state, global, [&] {
                EmitBdaStore(ctx, inst, address, data, bits);
                EmitBdaStoreBarrier(state);
            });
        });
        return;
    default:
        ctx.Fail(inst, "must write a scratch or physical address resource");
    }
}

struct PreparedMemoryElement {
    MemoryResourceAccess resource;
    std::uint32_t index = 0;
};

PreparedMemoryElement PrepareMemoryElement(SpirvValueEmitContext& ctx, const MemoryInfo& mem, std::uint32_t rawIndex) {
    const auto resource = PrepareMemoryResourceAccess(ctx.state, mem);
    RequireAlignedAtomic(ctx, resource);
    return {resource, EmitMemoryElementIndex(ctx.state, resource, rawIndex)};
}

std::uint32_t SpirvAtomicOpcode(IrOpcode opcode) {
    switch (opcode) {
    case IrOpcode::BufferAtomicCmpSwap32:
        return spv::OpAtomicCompareExchange;
    case IrOpcode::BufferAtomicSwap32:
    case IrOpcode::BufferAtomicSwap64:
    case IrOpcode::SharedAtomicSwap32:
        return spv::OpAtomicExchange;
    case IrOpcode::BufferAtomicIAdd32:
    case IrOpcode::SharedAtomicIAdd32:
    case IrOpcode::BufferAtomicIAdd64:
        return spv::OpAtomicIAdd;
    case IrOpcode::BufferAtomicISub32:
    case IrOpcode::SharedAtomicISub32:
    case IrOpcode::BufferAtomicISub64:
        return spv::OpAtomicISub;
    case IrOpcode::BufferAtomicSMin32:
    case IrOpcode::SharedAtomicSMin32:
    case IrOpcode::BufferAtomicSMin64:
        return spv::OpAtomicSMin;
    case IrOpcode::BufferAtomicUMin32:
    case IrOpcode::SharedAtomicUMin32:
    case IrOpcode::BufferAtomicUMin64:
        return spv::OpAtomicUMin;
    case IrOpcode::BufferAtomicSMax32:
    case IrOpcode::SharedAtomicSMax32:
    case IrOpcode::BufferAtomicSMax64:
        return spv::OpAtomicSMax;
    case IrOpcode::BufferAtomicUMax32:
    case IrOpcode::SharedAtomicUMax32:
    case IrOpcode::BufferAtomicUMax64:
        return spv::OpAtomicUMax;
    case IrOpcode::BufferAtomicAnd32:
    case IrOpcode::SharedAtomicAnd32:
    case IrOpcode::BufferAtomicAnd64:
        return spv::OpAtomicAnd;
    case IrOpcode::BufferAtomicOr32:
    case IrOpcode::BufferAtomicOr64:
    case IrOpcode::SharedAtomicOr32:
        return spv::OpAtomicOr;
    case IrOpcode::BufferAtomicXor32:
    case IrOpcode::SharedAtomicXor32:
    case IrOpcode::BufferAtomicXor64:
        return spv::OpAtomicXor;
    default:
        throw std::runtime_error("SpirvAtomicOpcode: opcode has no SPIR-V atomic instruction");
    }
}

std::uint32_t EmitAtomicOperation(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t pointer, std::uint32_t scope, std::uint32_t valueOverride = 0) {
    auto& state = ctx.state;
    const auto old = state.module.AllocateId();
    if (inst.Opcode() == IrOpcode::BufferAtomicCmpSwap32) {
        const auto desired = ctx.Arg(inst, inst.ArgumentCount() - 3u);
        const auto comparator = ctx.Arg(inst, inst.ArgumentCount() - 2u);
        state.module.AddFunction(spv::OpAtomicCompareExchange, TypeU32(state), old, pointer, ConstantU32(state, scope), ConstantU32(state, spv::MemorySemanticsMaskNone), ConstantU32(state, spv::MemorySemanticsMaskNone), desired, comparator);
    } else {
        const auto value = valueOverride != 0u ? valueOverride : ctx.Arg(inst, inst.ArgumentCount() - 2u);
        state.module.AddFunction(SpirvAtomicOpcode(inst.Opcode()), TypeU32(state), old, pointer, ConstantU32(state, scope), ConstantU32(state, spv::MemorySemanticsMaskNone), value);
    }
    return old;
}

std::uint32_t AtomicNext32(SpirvEmitterState& state, std::uint32_t opcode, std::uint32_t old, std::uint32_t value, std::uint32_t comparator) {
    const auto u32 = TypeU32(state);
    const auto winner = [&](spv::Op compare) {
        return Select(state, u32, Binary(state, compare, TypeBool(state), old, value), old, value);
    };
    switch (opcode) {
    case spv::OpAtomicExchange:
        return value;
    case spv::OpAtomicCompareExchange:
        return Select(state, u32, Binary(state, spv::OpIEqual, TypeBool(state), old, comparator), value, old);
    case spv::OpAtomicIAdd:
        return Binary(state, spv::OpIAdd, u32, old, value);
    case spv::OpAtomicISub:
        return Binary(state, spv::OpISub, u32, old, value);
    case spv::OpAtomicSMin:
        return winner(spv::OpSLessThan);
    case spv::OpAtomicUMin:
        return winner(spv::OpULessThan);
    case spv::OpAtomicSMax:
        return winner(spv::OpSGreaterThan);
    case spv::OpAtomicUMax:
        return winner(spv::OpUGreaterThan);
    case spv::OpAtomicAnd:
        return Binary(state, spv::OpBitwiseAnd, u32, old, value);
    case spv::OpAtomicOr:
        return Binary(state, spv::OpBitwiseOr, u32, old, value);
    case spv::OpAtomicXor:
        return Binary(state, spv::OpBitwiseXor, u32, old, value);
    default:
        throw std::runtime_error("AtomicNext32: opcode has no 32-bit replacement");
    }
}

template<typename TReplacement>
std::uint32_t UpdateFunctionElement(SpirvEmitterState& state, std::uint32_t pointer, TReplacement&& replacement) {
    const auto old = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, TypeU32(state), old, pointer);
    state.module.AddFunction(spv::OpStore, pointer, replacement(old));
    return old;
}

template<typename TUpdate>
std::uint32_t LockedLdsUpdate(SpirvEmitterState& state, std::uint32_t type, std::uint32_t zero, TUpdate&& update);

template<typename TNext>
std::uint32_t LdsBufferAtomic64(SpirvEmitterState& state, std::uint32_t low, TNext&& next) {
    return Unary(state, spv::OpBitcast, TypeU64(state), AtomicUpdateTyped(state, EmitLdsBufferU64Pointer(state, low), ResourceKind::Lds, TypeScalarU64(state), next));
}

template<typename TNext>
std::uint32_t LdsSharedAtomic64(SpirvEmitterState& state, std::uint32_t low, TNext&& next) {
    return Unary(state, spv::OpBitcast, TypeU64(state), AtomicUpdateTyped(state, EmitLdsSharedU64Pointer(state, low), ResourceKind::Lds, TypeScalarU64(state), next));
}

template<typename TOperation>
std::uint32_t EmitLdsAtomic32(SpirvEmitterState& state, const MemoryInfo& mem, TOperation&& operation) {
    if (mem.kind == ResourceKind::Gds && state.requirements.gdsAtomicLocks) return LockedDeviceUpdate(state, EmitGdsAtomicLockPointer(state), TypeU32(state), ConstantU32(state, 0u), operation);
    if (mem.kind != ResourceKind::Lds || !state.requirements.ldsLock) return operation();
    return LockedLdsUpdate(state, TypeU32(state), ConstantU32(state, 0u), operation);
}

template<typename TOperation>
std::uint32_t EmitAtomicAccess(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem, TOperation&& operation) {
    if (mem.kind == ResourceKind::Buffer || mem.kind == ResourceKind::ScalarBuffer) return EmitRuntimeBufferAtomic(ctx, inst, 32u, ActiveArgument(ctx, inst), operation);
    auto& state = ctx.state;
    return EmitValueOrZeroIfCondition(state, ActiveArgument(ctx, inst), [&]() {
        const auto access = PrepareMemoryElement(ctx, mem, DwordIndex(ctx, inst, mem));
        return EmitValueOrZeroIfCondition(state, EmitMemoryElementInBounds(state, access.resource, access.index), [&]() {
            return EmitLdsAtomic32(state, mem, [&]() { return operation(EmitMemoryElementPointer(state, access.resource, access.index)); });
        });
    });
}

template<typename TReplacement>
std::uint32_t EmitAtomicUpdate(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem, TReplacement&& replacement) {
    const auto value = ctx.Arg(inst, inst.ArgumentCount() - 2u);
    if (mem.kind == ResourceKind::Lds && ctx.state.requirements.ldsSharedInt64Atomics && !InFunctionStorage(ctx.state, mem.kind)) {
        auto& state = ctx.state;
        return EmitValueOrZeroIfCondition(state, ActiveArgument(ctx, inst), [&]() {
            const auto access = PrepareMemoryElement(ctx, mem, DwordIndex(ctx, inst, mem));
            return EmitValueOrZeroIfCondition(state, EmitMemoryElementInBounds(state, access.resource, access.index), [&]() {
                const auto next = [&](std::uint32_t old) { return replacement(state, old, value); };
                return LdsSharedAtomic32OrFallback(state, access.index, next, [&]() { return AtomicUpdate(state, EmitMemoryElementPointer(state, access.resource, access.index), mem.kind, next); });
            });
        });
    }
    return EmitAtomicAccess(ctx, inst, mem, [&](std::uint32_t pointer) {
        const auto next = [&](std::uint32_t old) {
            return replacement(ctx.state, old, value);
        };
        if (InFunctionStorage(ctx.state, mem.kind)) return UpdateFunctionElement(ctx.state, pointer, next);
        return AtomicUpdate(ctx.state, pointer, mem.kind, next);
    });
}

// Buffer atomics whose operand is the identity element (add, sub, or, xor of 0) leave memory
// unchanged. Tile-classification kernels issue one such atomic per bin per wave with a mostly zero
// count, and every atomic on a host-imported range is a serialized PCIe round trip (Demon's Souls
// 0x…88aa800 / 0x…88ab300: 24 + 29 ms of GPU per frame for ~60K atomics each). An unused result
// skips the operation; a used one takes a relaxed atomic load of the current value instead, which is
// what the no-op update would have returned. APS5_NO_ATOMIC_ZERO_SKIP=1 restores the plain atomics.
bool HasZeroIdentity(IrOpcode opcode) {
    switch (opcode) {
    case IrOpcode::BufferAtomicIAdd32:
    case IrOpcode::BufferAtomicISub32:
    case IrOpcode::BufferAtomicOr32:
    case IrOpcode::BufferAtomicXor32:
        return true;
    default:
        return false;
    }
}

bool AtomicZeroSkipEnabled() {
    static const bool disabled = std::getenv("APS5_NO_ATOMIC_ZERO_SKIP") != nullptr;
    return !disabled;
}

// Emission sites by kind under APS5_PROFILE_DRAW (a two-lane wave64 program counts each site twice).
// Printing is emission-driven: the line appears with the first site compiled at least 10 s after the
// previous line (the first line 10 s after the first site), so it lags the true totals until the
// next compile that emits a buffer atomic; the last sites of a run may never be printed.
void NoteBufferAtomicSite(bool zeroSkip, bool zeroLoad) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!profile) return;
    static std::atomic<std::uint64_t> plain{0}, skipped{0}, loads{0};
    static std::atomic<std::int64_t> lastReport{0};
    (zeroSkip ? skipped : zeroLoad ? loads : plain).fetch_add(1, std::memory_order_relaxed);
    const auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto last = lastReport.load(std::memory_order_relaxed);
    if (last == 0) {
        // First site: start the 10 s window instead of printing a one-site line.
        lastReport.compare_exchange_strong(last, now);
        return;
    }
    if (now - last < 10 || !lastReport.compare_exchange_strong(last, now)) return;
    ShaderRecompiler::ProfileLine("[recompile] buffer atomic sites: %llu plain, %llu zero-skipped (unused result), %llu zero-load\n", static_cast<unsigned long long>(plain.load()), static_cast<unsigned long long>(skipped.load()), static_cast<unsigned long long>(loads.load()));
}

std::uint32_t Atomic32(SpirvValueEmitContext& ctx, const IrValue& inst, const MemoryInfo& mem, const SharedAtomicOverride& overrides = {}) {
    auto& state = ctx.state;
    const bool lds = mem.kind == ResourceKind::Lds;
    const std::uint32_t scope = lds ? spv::ScopeWorkgroup : spv::ScopeDevice;
    // Buffer atomic arguments are {resource, index, offset, soffset, value, exec}. A non-zero
    // immediate operand (counters bumped by 1) can never take the zero path, so it keeps the plain
    // atomic instead of a compare and a dead branch the main build has no optimizer to fold.
    const auto nonZeroImmediateOperand = [&]() {
        if (overrides.value != 0u) return false;
        const IrValue* operand = inst.Argument(inst.ArgumentCount() - 2u)->Resolve();
        return operand->HasImmediate() && operand->Type() == IrType::U32 && operand->ImmediateU32() != 0u;
    };
    const bool zeroIdentity = !lds && AtomicZeroSkipEnabled() && HasZeroIdentity(inst.Opcode()) && !nonZeroImmediateOperand();
    const bool zeroSkip = zeroIdentity && !inst.HasUses();
    std::uint32_t active = overrides.active != 0u ? overrides.active : ActiveArgument(ctx, inst);
    std::uint32_t nonZero = 0;
    if (zeroIdentity) {
        const auto operand = overrides.value != 0u ? overrides.value : ctx.Arg(inst, inst.ArgumentCount() - 2u);
        nonZero = Binary(state, spv::OpINotEqual, TypeBool(state), operand, ConstantU32(state, 0u));
        if (zeroSkip) active = AndCondition(state, active, nonZero);
    }
    if (mem.kind == ResourceKind::Buffer) NoteBufferAtomicSite(zeroSkip, zeroIdentity && !zeroSkip);
    const auto apply = [&](std::uint32_t pointer) {
        if (InFunctionStorage(state, mem.kind)) {
            const auto value = overrides.value != 0u ? overrides.value : ctx.Arg(inst, inst.ArgumentCount() - 2u);
            return UpdateFunctionElement(state, pointer, [&](std::uint32_t old) { return AtomicNext32(state, SpirvAtomicOpcode(inst.Opcode()), old, value, 0u); });
        }
        const auto operation = [&]() {
            const auto old = EmitAtomicOperation(ctx, inst, pointer, scope, overrides.value);
            if (lds) {
                if (!state.insideLdsLock) EmitMemoryFence(state, LdsMemoryBarrierScope(state), LdsMemorySemantics(state));
            } else {
                EmitDeviceAtomicMemoryBarrier(state);
            }
            return old;
        };
        if (!zeroIdentity || zeroSkip) return operation();
        return EmitValueIfElse(state, nonZero, TypeU32(state), operation, [&]() {
            const auto current = state.module.AllocateId();
            state.module.AddFunction(spv::OpAtomicLoad, TypeU32(state), current, pointer, ConstantU32(state, scope), ConstantU32(state, spv::MemorySemanticsMaskNone));
            EmitDeviceAtomicMemoryBarrier(state);
            return current;
        });
    };
    if (mem.kind == ResourceKind::Buffer || mem.kind == ResourceKind::ScalarBuffer) return EmitRuntimeBufferAtomic(ctx, inst, 32u, active, apply);
    return EmitValueOrZeroIfCondition(state, active, [&] {
        const auto access = PrepareMemoryElement(ctx, mem, DwordIndex(ctx, inst, mem, overrides.address));
        return EmitValueOrZeroIfCondition(state, EmitMemoryElementInBounds(state, access.resource, access.index), [&] {
            if (lds && state.requirements.ldsSharedInt64Atomics && !InFunctionStorage(state, mem.kind)) {
                const auto value = overrides.value != 0u ? overrides.value : ctx.Arg(inst, inst.ArgumentCount() - 2u);
                const auto next = [&](std::uint32_t old) { return AtomicNext32(state, SpirvAtomicOpcode(inst.Opcode()), old, value, 0u); };
                return LdsSharedAtomic32OrFallback(state, access.index, next, [&] { return apply(EmitMemoryElementPointer(state, access.resource, access.index)); });
            }
            return EmitLdsAtomic32(state, mem, [&] { return apply(EmitMemoryElementPointer(state, access.resource, access.index)); });
        });
    });
}

template<typename TReplacement>
std::uint32_t LockedBufferAtomic64(SpirvValueEmitContext& ctx, const IrValue& inst, TReplacement&& replacement) {
    auto& state = ctx.state;
    static_cast<void>(BufferMemory(ctx, inst));
    return EmitRuntimeBufferAtomicPair(ctx, inst, ActiveArgument(ctx, inst), [&](std::uint32_t low, std::uint32_t high) {
        const auto load = [&](std::uint32_t pointer) {
            const auto word = state.module.AllocateId();
            state.module.AddFunction(spv::OpAtomicLoad, TypeU32(state), word, pointer, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone));
            return word;
        };
        const auto lowWord = load(low);
        const auto highWord = load(high);
        const auto old = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, TypeU64(state), old, lowWord, highWord);
        const auto next = Unary(state, spv::OpBitcast, TypeU64(state), replacement(Unary(state, spv::OpBitcast, TypeScalarU64(state), old)));
        for (const auto [pointer, component] : {std::pair{low, 0u}, std::pair{high, 1u}}) {
            const auto word = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), word, next, component);
            state.module.AddFunction(spv::OpAtomicStore, pointer, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone), word);
        }
        return old;
    });
}

std::uint32_t AtomicNext64(SpirvEmitterState& state, std::uint32_t opcode, std::uint32_t old, std::uint32_t value) {
    const auto u64 = TypeScalarU64(state);
    const auto pick = [&](spv::Op compare) { return Select(state, u64, Binary(state, compare, TypeBool(state), value, old), value, old); };
    switch (opcode) {
    case spv::OpAtomicExchange: return value;
    case spv::OpAtomicIAdd: return Binary(state, spv::OpIAdd, u64, old, value);
    case spv::OpAtomicISub: return Binary(state, spv::OpISub, u64, old, value);
    case spv::OpAtomicSMin: return pick(spv::OpSLessThan);
    case spv::OpAtomicUMin: return pick(spv::OpULessThan);
    case spv::OpAtomicSMax: return pick(spv::OpSGreaterThan);
    case spv::OpAtomicUMax: return pick(spv::OpUGreaterThan);
    case spv::OpAtomicAnd: return Binary(state, spv::OpBitwiseAnd, u64, old, value);
    case spv::OpAtomicOr: return Binary(state, spv::OpBitwiseOr, u64, old, value);
    case spv::OpAtomicXor: return Binary(state, spv::OpBitwiseXor, u64, old, value);
    default: throw std::runtime_error("AtomicNext64: opcode has no 64-bit replacement");
    }
}

std::uint32_t BufferAtomic64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    if (state.requirements.bufferAtomicLocks) {
        const auto value = Unary(state, spv::OpBitcast, TypeScalarU64(state), ctx.Arg(inst, inst.ArgumentCount() - 2u));
        if (inst.Opcode() == IrOpcode::BufferAtomicCmpSwap64) {
            const auto desired = Unary(state, spv::OpBitcast, TypeScalarU64(state), ctx.Arg(inst, inst.ArgumentCount() - 3u));
            return LockedBufferAtomic64(ctx, inst, [&](std::uint32_t old) { return Select(state, TypeScalarU64(state), Binary(state, spv::OpIEqual, TypeBool(state), old, value), desired, old); });
        }
        return LockedBufferAtomic64(ctx, inst, [&](std::uint32_t old) { return AtomicNext64(state, SpirvAtomicOpcode(inst.Opcode()), old, value); });
    }
    static_cast<void>(BufferMemory(ctx, inst));
    if (state.requirements.bufferInt64AtomicsSplit) {
        if (!IsSplittableBufferAtomic64(&inst)) ctx.Fail(inst, "64-bit buffer atomic needs shaderBufferInt64Atomics");
        const auto data = Unary(state, spv::OpBitcast, TypeScalarU64(state), ctx.Arg(inst, inst.ArgumentCount() - 2u));
        const auto low = Unary(state, spv::OpUConvert, TypeU32(state), data);
        const auto high = Unary(state, spv::OpUConvert, TypeU32(state), Binary(state, spv::OpShiftRightLogical, TypeScalarU64(state), data, BdaConstant(state, 32u)));
        std::uint32_t index = 0u;
        EmitRuntimeBufferAtomicHalves(ctx, inst, ActiveArgument(ctx, inst), [&](std::uint32_t pointer) {
            state.module.AddFunction(SpirvAtomicOpcode(inst.Opcode()), TypeU32(state), state.module.AllocateId(), pointer, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone), index++ == 0u ? low : high);
        });
        EmitDeviceAtomicMemoryBarrier(state);
        return ConstantU64(state, 0u);
    }
    return EmitRuntimeBufferAtomic(ctx, inst, 64u, ActiveArgument(ctx, inst), [&](std::uint32_t pointer) {
        const auto value = Unary(state, spv::OpBitcast, TypeScalarU64(state), ctx.Arg(inst, inst.ArgumentCount() - 2u));
        const auto old = state.module.AllocateId();
        if (inst.Opcode() == IrOpcode::BufferAtomicCmpSwap64) {
            const auto desired = Unary(state, spv::OpBitcast, TypeScalarU64(state), ctx.Arg(inst, inst.ArgumentCount() - 3u));
            state.module.AddFunction(spv::OpAtomicCompareExchange, TypeScalarU64(state), old, pointer, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone), ConstantU32(state, spv::MemorySemanticsMaskNone), desired, value);
        } else {
            state.module.AddFunction(SpirvAtomicOpcode(inst.Opcode()), TypeScalarU64(state), old, pointer, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone), value);
        }
        EmitDeviceAtomicMemoryBarrier(state);
        return Unary(state, spv::OpBitcast, TypeU64(state), old);
    });
}

struct AtomicFloatBits {
    SpirvEmitterState& state;
    bool wide;
    bool flushInputs = false;
    std::uint32_t type() const { return wide ? TypeScalarU64(state) : TypeU32(state); }
    std::uint32_t constant(std::uint64_t value) const {
        return wide ? state.module.Constant(spv::OpConstant, TypeScalarU64(state), static_cast<std::uint32_t>(value), static_cast<std::uint32_t>(value >> 32u)) : ConstantU32(state, static_cast<std::uint32_t>(value));
    }
    std::uint64_t sign() const { return wide ? 0x8000000000000000ull : 0x80000000ull; }
    std::uint64_t quiet() const { return wide ? 0x0008000000000000ull : 0x00400000ull; }
    std::uint64_t infinity() const { return wide ? 0x7ff0000000000000ull : 0x7f800000ull; }
    std::uint64_t minNormal() const { return wide ? 0x0010000000000000ull : 0x00800000ull; }
    std::uint32_t op(spv::Op opcode, std::uint32_t lhs, std::uint32_t rhs) const { return Binary(state, opcode, type(), lhs, rhs); }
    std::uint32_t test(spv::Op opcode, std::uint32_t lhs, std::uint32_t rhs) const { return Binary(state, opcode, TypeBool(state), lhs, rhs); }
    std::uint32_t select(std::uint32_t condition, std::uint32_t lhs, std::uint32_t rhs) const { return Select(state, type(), condition, lhs, rhs); }
    std::uint32_t magnitude(std::uint32_t value) const { return op(spv::OpBitwiseAnd, value, constant(sign() - 1u)); }
    std::uint32_t nan(std::uint32_t value) const { return test(spv::OpUGreaterThan, magnitude(value), constant(infinity())); }
    std::uint32_t flush(std::uint32_t value, bool enabled) const {
        return enabled ? select(test(spv::OpULessThan, magnitude(value), constant(minNormal())), op(spv::OpBitwiseAnd, value, constant(sign())), value) : value;
    }
    std::uint32_t signalingNan(std::uint32_t value) const {
        return Binary(state, spv::OpLogicalAnd, TypeBool(state), nan(value), test(spv::OpIEqual, op(spv::OpBitwiseAnd, value, constant(quiet())), constant(0u)));
    }
    std::uint32_t orderKey(std::uint32_t value) const {
        const auto negative = test(spv::OpINotEqual, op(spv::OpBitwiseAnd, value, constant(sign())), constant(0u));
        return select(negative, Unary(state, spv::OpNot, type(), value), op(spv::OpBitwiseOr, value, constant(sign())));
    }
    std::uint32_t equal(std::uint32_t lhs, std::uint32_t rhs) const {
        const auto same = Binary(state, spv::OpLogicalAnd, TypeBool(state), test(spv::OpIEqual, lhs, rhs), Unary(state, spv::OpLogicalNot, TypeBool(state), nan(lhs)));
        const auto zeros = test(spv::OpIEqual, magnitude(op(spv::OpBitwiseOr, lhs, rhs)), constant(0u));
        return Binary(state, spv::OpLogicalOr, TypeBool(state), same, zeros);
    }
    std::uint32_t minMax(std::uint32_t old, std::uint32_t source, bool maxValue) const {
        old = flush(old, flushInputs);
        source = flush(source, flushInputs);
        const auto better = test(maxValue ? spv::OpUGreaterThan : spv::OpULessThan, orderKey(source), orderKey(old));
        auto result = select(better, source, old);
        result = select(nan(old), source, result);
        result = select(nan(source), old, result);
        result = select(Binary(state, spv::OpLogicalAnd, TypeBool(state), nan(source), nan(old)), source, result);
        result = select(signalingNan(old), op(spv::OpBitwiseOr, old, constant(quiet())), result);
        return select(signalingNan(source), op(spv::OpBitwiseOr, source, constant(quiet())), result);
    }
    std::uint32_t compareSwap(std::uint32_t old, std::uint32_t comparator, std::uint32_t desired) const {
        return select(equal(flush(old, flushInputs), flush(comparator, flushInputs)), desired, old);
    }
    std::uint32_t increment(std::uint32_t old, std::uint32_t limit) const {
        return select(test(spv::OpUGreaterThanEqual, old, limit), constant(0u), op(spv::OpIAdd, old, constant(1u)));
    }
    std::uint32_t decrement(std::uint32_t old, std::uint32_t limit) const {
        const auto wrap = Binary(state, spv::OpLogicalOr, TypeBool(state), test(spv::OpIEqual, old, constant(0u)), test(spv::OpUGreaterThan, old, limit));
        return select(wrap, limit, op(spv::OpISub, old, constant(1u)));
    }
};

std::uint32_t BufferFloatAtomic(SpirvValueEmitContext& ctx, const IrValue& inst, bool maxValue) {
    const auto& mem = BufferMemory(ctx, inst);
    return EmitAtomicUpdate(ctx, inst, mem, [maxValue, flush = mem.flushDenormals](SpirvEmitterState& state, std::uint32_t old, std::uint32_t value) {
        return AtomicFloatBits{state, false, flush}.minMax(old, value, maxValue);
    });
}

template<typename TReplacement>
std::uint32_t BufferAtomic64Update(SpirvValueEmitContext& ctx, const IrValue& inst, TReplacement&& replacement) {
    auto& state = ctx.state;
    if (state.requirements.bufferAtomicLocks) return LockedBufferAtomic64(ctx, inst, [&](std::uint32_t observed) { return replacement(observed); });
    static_cast<void>(BufferMemory(ctx, inst));
    return EmitRuntimeBufferAtomic(ctx, inst, 64u, ActiveArgument(ctx, inst), [&](std::uint32_t pointer) {
        const auto old = AtomicUpdateTyped(state, pointer, ResourceKind::Buffer, TypeScalarU64(state), [&](std::uint32_t observed) { return replacement(observed); });
        return Unary(state, spv::OpBitcast, TypeU64(state), old);
    });
}

std::uint32_t ScalarU64Argument(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t fromEnd) {
    return Unary(ctx.state, spv::OpBitcast, TypeScalarU64(ctx.state), ctx.Arg(inst, inst.ArgumentCount() - fromEnd));
}

template<typename TReplacement>
std::uint32_t SharedAtomicUpdate(SpirvValueEmitContext& ctx, const IrValue& inst, TReplacement&& replacement) {
    auto& state = ctx.state;
    const auto& mem = SharedMemory(ctx, inst);
    if (mem.kind == ResourceKind::Lds && state.requirements.ldsSharedInt64Atomics && !InFunctionStorage(state, mem.kind)) {
        return EmitValueOrZeroIfCondition(state, ActiveArgument(ctx, inst), [&]() {
            const auto access = PrepareMemoryElement(ctx, mem, DwordIndex(ctx, inst, mem));
            return EmitValueOrZeroIfCondition(state, EmitMemoryElementInBounds(state, access.resource, access.index), [&]() {
                const auto next = [&](std::uint32_t current) { return replacement(state, current); };
                return LdsSharedAtomic32OrFallback(state, access.index, next, [&]() { return AtomicUpdate(state, EmitMemoryElementPointer(state, access.resource, access.index), mem.kind, next); });
            });
        });
    }
    return EmitAtomicAccess(ctx, inst, mem, [&](std::uint32_t pointer) {
        const auto next = [&](std::uint32_t current) { return replacement(state, current); };
        if (InFunctionStorage(state, mem.kind)) return UpdateFunctionElement(state, pointer, next);
        return AtomicUpdate(state, pointer, mem.kind, next);
    });
}

std::uint32_t SharedFloatMinMax(SpirvValueEmitContext& ctx, const IrValue& inst, bool maxValue) {
    const auto data = ctx.Arg(inst, 1);
    const bool flush = SharedMemory(ctx, inst).flushDenormals;
    return SharedAtomicUpdate(ctx, inst, [&](SpirvEmitterState& state, std::uint32_t old) {
        return AtomicFloatBits{state, false, flush}.minMax(old, data, maxValue);
    });
}

std::uint32_t AddressAtomicOpcode(IrOpcode opcode) {
    switch (opcode) {
    case IrOpcode::AddressAtomicSwap32:
    case IrOpcode::AddressAtomicSwap64:
        return spv::OpAtomicExchange;
    case IrOpcode::AddressAtomicCmpSwap32:
    case IrOpcode::AddressAtomicCmpSwap64:
        return spv::OpAtomicCompareExchange;
    case IrOpcode::AddressAtomicIAdd32:
    case IrOpcode::AddressAtomicIAdd64:
        return spv::OpAtomicIAdd;
    case IrOpcode::AddressAtomicISub32:
    case IrOpcode::AddressAtomicISub64:
        return spv::OpAtomicISub;
    case IrOpcode::AddressAtomicSMin32:
    case IrOpcode::AddressAtomicSMin64:
        return spv::OpAtomicSMin;
    case IrOpcode::AddressAtomicUMin32:
    case IrOpcode::AddressAtomicUMin64:
        return spv::OpAtomicUMin;
    case IrOpcode::AddressAtomicSMax32:
    case IrOpcode::AddressAtomicSMax64:
        return spv::OpAtomicSMax;
    case IrOpcode::AddressAtomicUMax32:
    case IrOpcode::AddressAtomicUMax64:
        return spv::OpAtomicUMax;
    case IrOpcode::AddressAtomicAnd32:
    case IrOpcode::AddressAtomicAnd64:
        return spv::OpAtomicAnd;
    case IrOpcode::AddressAtomicOr32:
    case IrOpcode::AddressAtomicOr64:
        return spv::OpAtomicOr;
    case IrOpcode::AddressAtomicXor32:
    case IrOpcode::AddressAtomicXor64:
        return spv::OpAtomicXor;
    default:
        throw std::runtime_error("AddressAtomicOpcode: opcode has no SPIR-V atomic instruction");
    }
}

std::uint32_t FlatAtomicNext32(SpirvEmitterState& state, IrOpcode opcode, std::uint32_t old, std::uint32_t value, std::uint32_t comparator, bool flush) {
    switch (opcode) {
    case IrOpcode::AddressAtomicSwap32:
    case IrOpcode::AddressAtomicCmpSwap32:
    case IrOpcode::AddressAtomicIAdd32:
    case IrOpcode::AddressAtomicISub32:
    case IrOpcode::AddressAtomicSMin32:
    case IrOpcode::AddressAtomicUMin32:
    case IrOpcode::AddressAtomicSMax32:
    case IrOpcode::AddressAtomicUMax32:
    case IrOpcode::AddressAtomicAnd32:
    case IrOpcode::AddressAtomicOr32:
    case IrOpcode::AddressAtomicXor32:
        return AtomicNext32(state, AddressAtomicOpcode(opcode), old, value, comparator);
    case IrOpcode::AddressAtomicInc32:
        return AtomicIncrement(state, old, value);
    case IrOpcode::AddressAtomicDec32:
        return AtomicDecrement(state, old, value);
    case IrOpcode::AddressAtomicUSubSat32:
        return AtomicUSubSat(state, old, value);
    case IrOpcode::AddressAtomicFMin32:
        return AtomicFloatBits{state, false, flush}.minMax(old, value, false);
    case IrOpcode::AddressAtomicFMax32:
        return AtomicFloatBits{state, false, flush}.minMax(old, value, true);
    case IrOpcode::AddressAtomicFCmpSwap32:
        return AtomicFloatBits{state, false, flush}.compareSwap(old, comparator, value);
    default:
        throw std::runtime_error("FlatAtomicNext32: opcode has no aperture lowering");
    }
}

std::uint32_t ApertureAtomic32(SpirvValueEmitContext& ctx, const IrValue& inst, ResourceKind kind, std::uint32_t address, std::uint32_t byteOffset, std::uint32_t value, std::uint32_t comparator) {
    auto& state = ctx.state;
    const bool flush = ctx.Memory(inst).flushDenormals;
    const auto instruction = ConstantU32(state, inst.Flags<MemoryFlags>().pc);
    const auto unaligned = Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), byteOffset, ConstantU32(state, 3u)), ConstantU32(state, 0u));
    EmitIfCondition(state, unaligned, [&] { RecordBdaFault(state, address, ConstantU32(state, 4u), instruction, BdaAbi::FaultReason::Unaligned); });
    if (kind == ResourceKind::Scratch && state.program.Info().scratchDwords == 0u) return ConstantU32(state, 0u);
    MemoryInfo storage{};
    storage.kind = kind;
    const auto resource = PrepareMemoryResourceAccess(state, storage);
    const auto index = Binary(state, spv::OpShiftRightLogical, TypeU32(state), byteOffset, ConstantU32(state, 2u));
    const auto aligned = Unary(state, spv::OpLogicalNot, TypeBool(state), unaligned);
    const auto opcode = inst.Opcode();
    return EmitValueOrZeroIfCondition(state, aligned, [&] {
        return EmitValueOrZeroIfCondition(state, EmitMemoryElementInBounds(state, resource, index), [&] {
            if (kind == ResourceKind::Lds) {
                const auto next = [&](std::uint32_t current) { return FlatAtomicNext32(state, opcode, current, value, comparator, flush); };
                if (state.requirements.ldsSharedInt64Atomics && !InFunctionStorage(state, kind)) {
                    return LdsSharedAtomic32OrFallback(state, index, next, [&] { return AtomicUpdate(state, EmitMemoryElementPointer(state, resource, index), kind, next); });
                }
                const auto pointer = EmitMemoryElementPointer(state, resource, index);
                const auto update = [&]() { return AtomicUpdate(state, pointer, kind, next); };
                return state.requirements.ldsLock ? LockedLdsUpdate(state, TypeU32(state), ConstantU32(state, 0u), update) : update();
            }
            const auto pointer = EmitMemoryElementPointer(state, resource, index);
            const auto old = state.module.AllocateId();
            state.module.AddFunction(spv::OpLoad, TypeU32(state), old, pointer);
            state.module.AddFunction(spv::OpStore, pointer, FlatAtomicNext32(state, opcode, old, value, comparator, flush));
            return old;
        });
    });
}

std::uint32_t FlatAtomicNext64(SpirvEmitterState& state, IrOpcode opcode, std::uint32_t old, std::uint32_t value, std::uint32_t comparator, bool flush) {
    const auto u64 = TypeScalarU64(state);
    const AtomicFloatBits bits{state, true, flush};
    const auto winner = [&](spv::Op compare) {
        return Select(state, u64, Binary(state, compare, TypeBool(state), old, value), old, value);
    };
    switch (opcode) {
    case IrOpcode::AddressAtomicSwap64:
        return value;
    case IrOpcode::AddressAtomicCmpSwap64:
        return Select(state, u64, Binary(state, spv::OpIEqual, TypeBool(state), old, comparator), value, old);
    case IrOpcode::AddressAtomicIAdd64:
        return Binary(state, spv::OpIAdd, u64, old, value);
    case IrOpcode::AddressAtomicISub64:
        return Binary(state, spv::OpISub, u64, old, value);
    case IrOpcode::AddressAtomicSMin64:
        return winner(spv::OpSLessThan);
    case IrOpcode::AddressAtomicUMin64:
        return winner(spv::OpULessThan);
    case IrOpcode::AddressAtomicSMax64:
        return winner(spv::OpSGreaterThan);
    case IrOpcode::AddressAtomicUMax64:
        return winner(spv::OpUGreaterThan);
    case IrOpcode::AddressAtomicAnd64:
        return Binary(state, spv::OpBitwiseAnd, u64, old, value);
    case IrOpcode::AddressAtomicOr64:
        return Binary(state, spv::OpBitwiseOr, u64, old, value);
    case IrOpcode::AddressAtomicXor64:
        return Binary(state, spv::OpBitwiseXor, u64, old, value);
    case IrOpcode::AddressAtomicInc64:
        return bits.increment(old, value);
    case IrOpcode::AddressAtomicDec64:
        return bits.decrement(old, value);
    case IrOpcode::AddressAtomicFMin64:
        return bits.minMax(old, value, false);
    case IrOpcode::AddressAtomicFMax64:
        return bits.minMax(old, value, true);
    case IrOpcode::AddressAtomicFCmpSwap64:
        return bits.compareSwap(old, comparator, value);
    default:
        throw std::runtime_error("FlatAtomicNext64: opcode has no aperture lowering");
    }
}

std::uint32_t ApertureAtomic64(SpirvValueEmitContext& ctx, const IrValue& inst, ResourceKind kind, std::uint32_t address, std::uint32_t byteOffset, std::uint32_t value, std::uint32_t comparator) {
    auto& state = ctx.state;
    const bool flush = ctx.Memory(inst).flushDenormals;
    const auto instruction = ConstantU32(state, inst.Flags<MemoryFlags>().pc);
    const auto unaligned = Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), byteOffset, ConstantU32(state, 7u)), ConstantU32(state, 0u));
    EmitIfCondition(state, unaligned, [&] { RecordBdaFault(state, address, ConstantU32(state, 8u), instruction, BdaAbi::FaultReason::Unaligned); });
    if (kind == ResourceKind::Scratch && state.program.Info().scratchDwords == 0u) return ConstantU64(state, 0u);
    if (kind == ResourceKind::Lds && !state.requirements.ldsLock && !state.requirements.ldsBufferInt64Atomics && !state.requirements.ldsSharedInt64Atomics) ctx.Fail(inst, "64-bit LDS atomic reached through a flat address without the workgroup lock");
    MemoryInfo storage{};
    storage.kind = kind;
    const auto resource = PrepareMemoryResourceAccess(state, storage);
    const auto low = Binary(state, spv::OpShiftRightLogical, TypeU32(state), byteOffset, ConstantU32(state, 2u));
    const auto high = EmitAddU32(state, low, ConstantU32(state, 1u));
    const auto aligned = Unary(state, spv::OpLogicalNot, TypeBool(state), unaligned);
    const auto opcode = inst.Opcode();
    return EmitValueOrDefaultIfCondition(state, aligned, TypeU64(state), ConstantU64(state, 0u), [&] {
        return EmitValueOrDefaultIfCondition(state, EmitMemoryElementInBounds(state, resource, high), TypeU64(state), ConstantU64(state, 0u), [&] {
            if (kind == ResourceKind::Lds && state.requirements.ldsBufferInt64Atomics) return LdsBufferAtomic64(state, low, [&](std::uint32_t old) { return FlatAtomicNext64(state, opcode, old, value, comparator, flush); });
            if (kind == ResourceKind::Lds && state.requirements.ldsSharedInt64Atomics) return LdsSharedAtomic64(state, low, [&](std::uint32_t old) { return FlatAtomicNext64(state, opcode, old, value, comparator, flush); });
            const auto update = [&]() {
                const auto lowPointer = EmitMemoryElementPointer(state, resource, low);
                const auto highPointer = EmitMemoryElementPointer(state, resource, high);
                const auto lowValue = state.module.AllocateId();
                const auto highValue = state.module.AllocateId();
                state.module.AddFunction(spv::OpLoad, TypeU32(state), lowValue, lowPointer);
                state.module.AddFunction(spv::OpLoad, TypeU32(state), highValue, highPointer);
                const auto old = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeConstruct, TypeU64(state), old, lowValue, highValue);
                const auto next = Unary(state, spv::OpBitcast, TypeU64(state), FlatAtomicNext64(state, opcode, Unary(state, spv::OpBitcast, TypeScalarU64(state), old), value, comparator, flush));
                const auto nextLow = state.module.AllocateId();
                const auto nextHigh = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), nextLow, next, 0u);
                state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), nextHigh, next, 1u);
                state.module.AddFunction(spv::OpStore, lowPointer, nextLow);
                state.module.AddFunction(spv::OpStore, highPointer, nextHigh);
                return old;
            };
            return kind == ResourceKind::Lds ? LockedLdsUpdate(state, TypeU64(state), ConstantU64(state, 0u), update) : update();
        });
    });
}

std::uint32_t AddressAtomic(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    const auto& mem = ctx.Memory(inst);
    if (mem.kind != ResourceKind::ScalarAddress && mem.kind != ResourceKind::Flat && mem.kind != ResourceKind::Global) {
        ctx.Fail(inst, "must access a physical address resource");
    }
    const bool wide = inst.Type() == IrType::U64;
    const auto type = wide ? TypeU64(state) : TypeU32(state);
    const auto zero = wide ? ConstantU64(state, 0u) : ConstantU32(state, 0u);
    return EmitValueOrDefaultIfCondition(state, ActiveArgument(ctx, inst), type, zero, [&]() {
        const auto scalarType = wide ? TypeScalarU64(state) : TypeU32(state);
        const auto scalar = [&](std::uint32_t value) { return wide ? Unary(state, spv::OpBitcast, scalarType, value) : value; };
        const auto value = scalar(ctx.Arg(inst, 3));
        const auto operation = [&](std::uint32_t pointer) {
            if (inst.Opcode() == IrOpcode::AddressAtomicInc32 || inst.Opcode() == IrOpcode::AddressAtomicDec32) {
                const bool increment = inst.Opcode() == IrOpcode::AddressAtomicInc32;
                return AtomicUpdate(state, pointer, mem.kind, [&](std::uint32_t current) {
                    return increment ? AtomicIncrement(state, current, value) : AtomicDecrement(state, current, value);
                });
            }
            if (inst.Opcode() == IrOpcode::AddressAtomicUSubSat32) {
                return AtomicUpdate(state, pointer, mem.kind, [&](std::uint32_t current) { return AtomicUSubSat(state, current, value); });
            }
            const AtomicFloatBits bits{state, wide, mem.flushDenormals};
            const auto update = [&](auto&& replacement) { return AtomicUpdateTyped(state, pointer, mem.kind, scalarType, replacement); };
            switch (inst.Opcode()) {
            case IrOpcode::AddressAtomicFCmpSwap32:
            case IrOpcode::AddressAtomicFCmpSwap64: {
                const auto comparator = scalar(ctx.Arg(inst, 4));
                return update([&](std::uint32_t current) { return bits.compareSwap(current, comparator, value); });
            }
            case IrOpcode::AddressAtomicFMin32:
            case IrOpcode::AddressAtomicFMin64:
                return update([&](std::uint32_t current) { return bits.minMax(current, value, false); });
            case IrOpcode::AddressAtomicFMax32:
            case IrOpcode::AddressAtomicFMax64:
                return update([&](std::uint32_t current) { return bits.minMax(current, value, true); });
            case IrOpcode::AddressAtomicInc64:
                return update([&](std::uint32_t current) { return bits.increment(current, value); });
            case IrOpcode::AddressAtomicDec64:
                return update([&](std::uint32_t current) { return bits.decrement(current, value); });
            default:
                break;
            }
            const auto scope = ConstantU32(state, spv::ScopeDevice);
            const auto semantics = ConstantU32(state, spv::MemorySemanticsMaskNone);
            const auto opcode = AddressAtomicOpcode(inst.Opcode());
            const auto result = state.module.AllocateId();
            if (opcode == spv::OpAtomicCompareExchange) {
                state.module.AddFunction(opcode, scalarType, result, pointer, scope, semantics, semantics, value, scalar(ctx.Arg(inst, 4)));
            } else {
                state.module.AddFunction(opcode, scalarType, result, pointer, scope, semantics, value);
            }
            EmitDeviceAtomicMemoryBarrier(state);
            return result;
        };
        const bool hasComparator = inst.Opcode() == IrOpcode::AddressAtomicCmpSwap32 || inst.Opcode() == IrOpcode::AddressAtomicFCmpSwap32 || inst.Opcode() == IrOpcode::AddressAtomicCmpSwap64 || inst.Opcode() == IrOpcode::AddressAtomicFCmpSwap64;
        const auto bdaAtomic = [&](std::uint32_t address) {
            if (!state.requirements.bufferAtomicLocks) return EmitBdaAtomic(ctx, inst, address, wide ? 8u : 4u, operation);
            const auto zeroScalar = wide ? BdaConstant(state, 0u) : ConstantU32(state, 0u);
            if (!wide) return EmitBdaAtomic(ctx, inst, address, 4u, [&](std::uint32_t pointer) { return LockedDeviceUpdate(state, EmitQwordAtomicLockPointer(state, address), scalarType, zeroScalar, [&] { return operation(pointer); }); });
            const auto comparator = hasComparator ? scalar(ctx.Arg(inst, 4)) : 0u;
            return EmitBdaAtomic(ctx, inst, address, 8u, [&](std::uint32_t pointer) {
                const auto physical = Unary(state, spv::OpConvertPtrToU, TypeScalarU64(state), pointer);
                return LockedDeviceUpdate(state, EmitQwordAtomicLockPointer(state, address), scalarType, zeroScalar, [&] {
                    std::array<std::uint32_t, 2> words{};
                    std::array<std::uint32_t, 2> halves{};
                    for (std::uint32_t half = 0; half < 2u; ++half) {
                        words[half] = state.module.AllocateId();
                        state.module.AddFunction(spv::OpConvertUToPtr, TypePhysicalU32Pointer(state), words[half], half == 0u ? physical : Binary(state, spv::OpIAdd, TypeScalarU64(state), physical, BdaConstant(state, 4u)));
                        halves[half] = state.module.AllocateId();
                        state.module.AddFunction(spv::OpAtomicLoad, TypeU32(state), halves[half], words[half], ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone));
                    }
                    const auto old = state.module.AllocateId();
                    state.module.AddFunction(spv::OpCompositeConstruct, TypeU64(state), old, halves[0], halves[1]);
                    const auto observed = Unary(state, spv::OpBitcast, TypeScalarU64(state), old);
                    const auto next = Unary(state, spv::OpBitcast, TypeU64(state), FlatAtomicNext64(state, inst.Opcode(), observed, value, comparator, mem.flushDenormals));
                    for (std::uint32_t half = 0; half < 2u; ++half) {
                        const auto word = state.module.AllocateId();
                        state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), word, next, half);
                        state.module.AddFunction(spv::OpAtomicStore, words[half], ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone), word);
                    }
                    return observed;
                });
            });
        };
        if (RoutesApertures(state, mem)) {
            const auto address = GuestAddress(ctx, inst, mem);
            const auto comparator = hasComparator ? scalar(ctx.Arg(inst, 4)) : 0u;
            if (wide) {
                return RouteFlatAccess(state, address, type, [&](ResourceKind kind, std::uint32_t low) { return ApertureAtomic64(ctx, inst, kind, address, low, value, comparator); }, [&] { return Unary(state, spv::OpBitcast, type, bdaAtomic(address)); });
            }
            return RouteFlatAccess(state, address, TypeU32(state), [&](ResourceKind kind, std::uint32_t low) { return ApertureAtomic32(ctx, inst, kind, address, low, value, comparator); }, [&] { return bdaAtomic(address); });
        }
        const auto old = bdaAtomic(GuestAddress(ctx, inst, mem));
        return wide ? Unary(state, spv::OpBitcast, type, old) : old;
    });
}

std::uint32_t OrderedFlags(const IrValue& inst) {
    const auto* flags = inst.Arguments().size() > 5u ? inst.Argument(5) : nullptr;
    return flags != nullptr && flags->HasImmediate() ? flags->ImmediateU32() : 0u;
}

constexpr std::uint32_t OrderedTurnWaitLimit = 1u << 20u;
constexpr std::uint32_t OrderedTurnAbandoned = 0xffffffffu;

struct OrderedTurn {
    std::uint32_t pointer;
    std::uint32_t timeouts;
    std::uint32_t launch;
    std::uint32_t wrapped;
    bool release;
};

template<typename TAtomic>
std::uint32_t EmitOrderedTurn(SpirvEmitterState& state, const OrderedTurn& turn, std::uint32_t actor, std::uint32_t condition, TAtomic&& atomic) {
    const auto entry = state.currentLabel;
    const auto header = state.module.AllocateId();
    const auto body = state.module.AllocateId();
    const auto cont = state.module.AllocateId();
    const auto merge = state.module.AllocateId();
    const auto tries = state.module.AllocateId();
    const auto triesNext = state.module.AllocateId();
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, header);
    state.module.AddFunction(spv::OpPhi, TypeU32(state), tries, ConstantU32(state, 0u), entry, triesNext, cont);
    state.module.AddFunction(spv::OpLoopMerge, merge, cont, spv::LoopControlMaskNone);
    state.module.AddFunction(spv::OpBranch, body);
    EmitLabel(state, body);
    const auto loaded = state.module.AllocateId();
    state.module.AddFunction(spv::OpAtomicLoad, TypeU32(state), loaded, turn.pointer, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsAcquireMask | spv::MemorySemanticsUniformMemoryMask));
    state.module.AddFunction(spv::OpIAdd, TypeU32(state), triesNext, tries, ConstantU32(state, 1u));
    const auto ready = AndCondition(state, actor, Binary(state, spv::OpIEqual, TypeBool(state), loaded, turn.launch));
    const auto abandoned = Binary(state, spv::OpIEqual, TypeBool(state), loaded, ConstantU32(state, OrderedTurnAbandoned));
    const auto exhausted = AndCondition(state, actor, Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), triesNext, ConstantU32(state, OrderedTurnWaitLimit)));
    const auto unordered = AndCondition(state, Unary(state, spv::OpLogicalNot, TypeBool(state), ready), Binary(state, spv::OpLogicalOr, TypeBool(state), exhausted, AndCondition(state, actor, abandoned)));
    const auto finish = Binary(state, spv::OpLogicalOr, TypeBool(state), ready, unordered);
    const auto value = EmitValueOrZeroIfCondition(state, AndCondition(state, finish, condition), atomic);
    EmitIfCondition(state, unordered, [&] {
        const auto counted = state.module.AllocateId();
        state.module.AddFunction(spv::OpAtomicIAdd, TypeU32(state), counted, turn.timeouts, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone), ConstantU32(state, 1u));
        EmitIfCondition(state, Unary(state, spv::OpLogicalNot, TypeBool(state), abandoned), [&] {
            state.module.AddFunction(spv::OpAtomicStore, turn.pointer, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone), ConstantU32(state, OrderedTurnAbandoned));
        });
    });
    if (turn.release) {
        EmitIfCondition(state, ready, [&] {
            const auto previous = state.module.AllocateId();
            state.module.AddFunction(spv::OpAtomicCompareExchange, TypeU32(state), previous, turn.pointer, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsReleaseMask | spv::MemorySemanticsUniformMemoryMask), ConstantU32(state, spv::MemorySemanticsMaskNone), turn.wrapped, turn.launch);
        });
    }
    const auto done = Binary(state, spv::OpLogicalOr, TypeBool(state), finish, Unary(state, spv::OpLogicalNot, TypeBool(state), actor));
    state.module.AddFunction(spv::OpBranchConditional, done, merge, cont);
    EmitLabel(state, cont);
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, merge);
    return value;
}

std::uint32_t LoadEndedWave(SpirvEmitterState& state) {
    if (!state.endedWavesStay) return 0u;
    const auto ended = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, TypeBool(state), ended, state.endedWaveVariable);
    return ended;
}

std::uint32_t WithoutSkippedLanes(SpirvEmitterState& state, std::uint32_t predicate, std::uint32_t half, std::uint32_t ended) {
    auto result = predicate;
    if (state.bdaFaultMasksWrites) {
        const auto savedHalf = state.laneHalf;
        state.laneHalf = half;
        const auto faulted = BdaInvocationFaulted(state);
        state.laneHalf = savedHalf;
        result = Binary(state, spv::OpLogicalAnd, TypeBool(state), result, Unary(state, spv::OpLogicalNot, TypeBool(state), faulted));
    }
    if (ended != 0u) result = Binary(state, spv::OpLogicalAnd, TypeBool(state), result, Unary(state, spv::OpLogicalNot, TypeBool(state), ended));
    return result;
}

std::uint32_t AppendConsume(SpirvValueEmitContext& ctx, const IrValue& inst, bool append, bool ordered = false, bool swap = false) {
    auto& state = ctx.state;
    if (ctx.half == 1u) {
        if (ctx.otherHalf == nullptr) {
            ctx.Fail(inst, "has no first lane half to read the result from");
        }
        return ctx.otherHalf->Def(&inst);
    }
    const auto& mem = SharedMemory(ctx, inst);
    const bool wave64 = state.laneCount == 2u;
    const bool gds = mem.kind == ResourceKind::Gds;
    const bool m0Address = gds && !ordered;
    std::uint32_t rawIndex = ConstantU32(state, mem.offset >> 2u);
    std::uint32_t m0Bounds = 0;
    if (m0Address) {
        const auto m0 = ctx.Arg(inst, 0);
        const auto base = Binary(state, spv::OpShiftRightLogical, TypeU32(state), m0, ConstantU32(state, 16u));
        const auto size = Binary(state, spv::OpBitwiseAnd, TypeU32(state), m0, ConstantU32(state, 0xffffu));
        const auto address = Binary(state, spv::OpIAdd, TypeU32(state), base, ConstantU32(state, mem.offset));
        rawIndex = Binary(state, spv::OpShiftRightLogical, TypeU32(state), address, ConstantU32(state, 2u));
        m0Bounds = Binary(state, spv::OpINotEqual, TypeBool(state), size, ConstantU32(state, 0u));
    }
    const auto access = PrepareMemoryResourceAccess(state, mem);
    const auto index = EmitMemoryElementIndex(state, access, rawIndex);
    const auto exec = ctx.Arg(inst, 1);
    const bool maskCollective = state.bdaFaultMasksWrites || state.endedWavesStay;
    std::uint32_t ballot = 0;
    if (!maskCollective) {
        ballot = ctx.Ballot(inst.Argument(1));
    } else {
        const auto ended = LoadEndedWave(state);
        const auto low = state.module.AllocateId();
        EmitSubgroupBallot(state, low, WithoutSkippedLanes(state, ctx.Arg(inst, 1), 0u, ended));
        if (ctx.otherHalf == nullptr) {
            ballot = EmitWaveBallot(state, low);
        } else {
            const auto ballotType = TypeU32Vector(state, 4u);
            const auto high = state.module.AllocateId();
            const auto lowWord = state.module.AllocateId();
            const auto highWord = state.module.AllocateId();
            state.module.AddSubgroupBallot(ballotType, high, ConstantU32(state, spv::ScopeSubgroup), WithoutSkippedLanes(state, ctx.otherHalf->Arg(inst, 1), 1u, ended));
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), lowWord, low, 0u);
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), highWord, high, 0u);
            ballot = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeConstruct, ballotType, ballot, lowWord, highWord, ConstantU32(state, 0u), ConstantU32(state, 0u));
        }
    }
    const auto low = state.module.AllocateId();
    const auto high = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), low, ballot, 0u);
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), high, ballot, 1u);
    const auto count = Binary(state, spv::OpIAdd, TypeU32(state), Unary(state, spv::OpBitCount, TypeU32(state), low), Unary(state, spv::OpBitCount, TypeU32(state), high));
    const auto first = ctx.FirstLane(ballot);
    const auto sourceLane = wave64 ? Binary(state, spv::OpBitwiseAnd, TypeU32(state), first, ConstantU32(state, 31u)) : first;
    const auto amount = ordered ? ctx.Shuffle(inst, 4, first) : count;
    const auto isFirst = Binary(state, spv::OpIEqual, TypeBool(state), EmitSubgroupLocalInvocationId(state), sourceLane);
    const auto storageBounds = EmitMemoryElementInBounds(state, access, index);
    const auto bounds = m0Address ? AndCondition(state, storageBounds, m0Bounds) : storageBounds;
    const auto lanesActive = (wave64 || maskCollective) ? Binary(state, spv::OpINotEqual, TypeBool(state), count, ConstantU32(state, 0u)) : exec;
    const auto condition = AndCondition(state, isFirst, AndCondition(state, lanesActive, bounds));
    const bool turn = ordered && gds && state.requirements.orderedAppend && !InFunctionStorage(state, mem.kind);
    std::optional<OrderedTurn> orderedTurn;
    if (turn) {
        const auto* workgroup = ShaderWorkgroupInput(state);
        if (workgroup == nullptr) {
            ctx.Fail(inst, "orders its waves without the compute workgroup size");
        }
        std::uint32_t threads = 1u;
        for (const auto count : workgroup->threadsNum) threads *= std::max(count, 1u);
        const std::uint32_t guestWave = state.program.WaveSize();
        const std::uint32_t wavesPerGroup = (threads + guestWave - 1u) / guestWave;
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
        const auto waveInGroup = EmitBinaryU32(state, spv::OpUDiv, EmitLocalInvocationIndex(state), ConstantU32(state, guestWave));
        const auto launch = EmitAddU32(state, EmitBinaryU32(state, spv::OpIMul, linear, ConstantU32(state, wavesPerGroup)), waveInGroup);
        const auto waves = EmitBinaryU32(state, spv::OpIMul, EmitBinaryU32(state, spv::OpIMul, EmitBinaryU32(state, spv::OpIMul, groups(0u), groups(1u)), groups(2u)), ConstantU32(state, wavesPerGroup));
        const auto element = [&](std::uint32_t metadata) { return EmitMemoryElementPointer(state, access, EmitMemoryElementIndex(state, access, EmitAddU32(state, access.length, ConstantU32(state, metadata)))); };
        const auto next = EmitAddU32(state, launch, ConstantU32(state, 1u));
        orderedTurn = OrderedTurn{element(0u), element(1u), launch, Select(state, TypeU32(state), Binary(state, spv::OpIEqual, TypeBool(state), next, waves), ConstantU32(state, 0u), next), (OrderedFlags(inst) & 2u) != 0u};
    }
    const auto update = [&]() {
        if (InFunctionStorage(state, mem.kind)) {
            return UpdateFunctionElement(state, EmitMemoryElementPointer(state, access, index), [&](std::uint32_t old) { return swap ? amount : Binary(state, append ? spv::OpIAdd : spv::OpISub, TypeU32(state), old, count); });
        }
        const auto emit = [&]() {
            const auto value = state.module.AllocateId();
            state.module.AddFunction(swap ? spv::OpAtomicExchange : append ? spv::OpAtomicIAdd : spv::OpAtomicISub, TypeU32(state), value, EmitMemoryElementPointer(state, access, index), ConstantU32(state, gds ? spv::ScopeDevice : spv::ScopeWorkgroup), ConstantU32(state, spv::MemorySemanticsMaskNone), amount);
            return value;
        };
        if (!gds && !InFunctionStorage(state, mem.kind) && state.requirements.ldsSharedInt64Atomics) {
            return LdsSharedAtomic32OrFallback(state, index, [&](std::uint32_t old) { return swap ? amount : Binary(state, append ? spv::OpIAdd : spv::OpISub, TypeU32(state), old, amount); }, emit);
        }
        if (gds && state.requirements.gdsAtomicLocks) return LockedDeviceUpdate(state, EmitGdsAtomicLockPointer(state), TypeU32(state), ConstantU32(state, 0u), emit);
        return emit();
    };
    std::uint32_t atomic = 0;
    if (orderedTurn.has_value()) {
        const auto anyActive = Binary(state, spv::OpINotEqual, TypeBool(state), count, ConstantU32(state, 0u));
        const auto waveLeader = Binary(state, spv::OpIEqual, TypeBool(state), EmitSubgroupLocalInvocationId(state), ConstantU32(state, 0u));
        atomic = EmitOrderedTurn(state, *orderedTurn, Select(state, TypeBool(state), anyActive, isFirst, waveLeader), condition, update);
    } else {
        atomic = EmitValueOrZeroIfCondition(state, condition, update);
    }
    const auto result = state.module.AllocateId();
    if (!EmitWaveSum(state, result, atomic)) EmitSubgroupShuffle(state, TypeU32(state), result, atomic, EmitHostSubgroupLane(state, sourceLane));
    return result;
}

template<typename TUpdate>
std::uint32_t LockedLdsUpdate(SpirvEmitterState& state, std::uint32_t type, std::uint32_t zero, TUpdate&& update) {
    const auto lock = EmitLdsLockPointer(state);
    const bool fencedLock = state.deviceAtomicWorkgroupMemoryBarriers && LdsInDeviceMemory(state);
    const auto lockSemantics = [&](std::uint32_t order) { return ConstantU32(state, fencedLock ? static_cast<std::uint32_t>(spv::MemorySemanticsMaskNone) : order | LdsMemorySemantics(state)); };
    const auto entry = state.currentLabel;
    const auto header = state.module.AllocateId();
    const auto body = state.module.AllocateId();
    const auto pending = state.module.AllocateId();
    const auto attempt = state.module.AllocateId();
    const auto attemptMerge = state.module.AllocateId();
    const auto critical = state.module.AllocateId();
    const auto servedMerge = state.module.AllocateId();
    const auto pendingMerge = state.module.AllocateId();
    const auto cont = state.module.AllocateId();
    const auto merge = state.module.AllocateId();
    const auto done = state.module.AllocateId();
    const auto result = state.module.AllocateId();
    const auto doneNext = state.module.AllocateId();
    const auto resultNext = state.module.AllocateId();
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, header);
    state.module.AddFunction(spv::OpPhi, TypeBool(state), done, ConstantBool(state, false), entry, doneNext, cont);
    state.module.AddFunction(spv::OpPhi, type, result, zero, entry, resultNext, cont);
    state.module.AddFunction(spv::OpLoopMerge, merge, cont, spv::LoopControlMaskNone);
    state.module.AddFunction(spv::OpBranch, body);
    EmitLabel(state, body);
    state.module.AddFunction(spv::OpSelectionMerge, pendingMerge, spv::SelectionControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, done, pendingMerge, pending);
    EmitLabel(state, pending);
    const auto elected = state.module.AllocateId();
    EmitSubgroupElect(state, elected);
    state.module.AddFunction(spv::OpSelectionMerge, servedMerge, spv::SelectionControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, elected, attempt, servedMerge);
    EmitLabel(state, attempt);
    const auto previous = state.module.AllocateId();
    state.module.AddFunction(spv::OpAtomicCompareExchange, TypeU32(state), previous, lock, ConstantU32(state, spv::ScopeWorkgroup), lockSemantics(spv::MemorySemanticsAcquireMask), ConstantU32(state, spv::MemorySemanticsMaskNone), ConstantU32(state, 1u), ConstantU32(state, 0u));
    const auto acquired = Binary(state, spv::OpIEqual, TypeBool(state), previous, ConstantU32(state, 0u));
    state.module.AddFunction(spv::OpSelectionMerge, attemptMerge, spv::SelectionControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, acquired, critical, attemptMerge);
    EmitLabel(state, critical);
    if (state.ldsLockFences) state.module.AddFunction(spv::OpMemoryBarrier, ConstantU32(state, spv::ScopeWorkgroup), ConstantU32(state, spv::MemorySemanticsAcquireMask | LdsMemorySemantics(state)));
    if (fencedLock) EmitMemoryFence(state, spv::ScopeDevice, LdsMemorySemantics(state));
    state.insideLdsLock = true;
    const auto old = update();
    state.insideLdsLock = false;
    if (fencedLock) EmitMemoryFence(state, spv::ScopeDevice, LdsMemorySemantics(state));
    if (state.ldsLockFences) state.module.AddFunction(spv::OpMemoryBarrier, ConstantU32(state, spv::ScopeWorkgroup), ConstantU32(state, spv::MemorySemanticsReleaseMask | LdsMemorySemantics(state)));
    const auto released = state.module.AllocateId();
    state.module.AddFunction(spv::OpAtomicExchange, TypeU32(state), released, lock, ConstantU32(state, spv::ScopeWorkgroup), lockSemantics(spv::MemorySemanticsReleaseMask), ConstantU32(state, 0u));
    const auto criticalExit = state.currentLabel;
    state.module.AddFunction(spv::OpBranch, attemptMerge);
    EmitLabel(state, attemptMerge);
    const auto attempted = state.module.AllocateId();
    const auto attemptedResult = state.module.AllocateId();
    state.module.AddFunction(spv::OpPhi, TypeBool(state), attempted, ConstantBool(state, true), criticalExit, ConstantBool(state, false), attempt);
    state.module.AddFunction(spv::OpPhi, type, attemptedResult, old, criticalExit, result, attempt);
    state.module.AddFunction(spv::OpBranch, servedMerge);
    EmitLabel(state, servedMerge);
    const auto served = state.module.AllocateId();
    const auto servedResult = state.module.AllocateId();
    state.module.AddFunction(spv::OpPhi, TypeBool(state), served, attempted, attemptMerge, ConstantBool(state, false), pending);
    state.module.AddFunction(spv::OpPhi, type, servedResult, attemptedResult, attemptMerge, result, pending);
    state.module.AddFunction(spv::OpBranch, pendingMerge);
    EmitLabel(state, pendingMerge);
    state.module.AddFunction(spv::OpPhi, TypeBool(state), doneNext, served, servedMerge, done, body);
    state.module.AddFunction(spv::OpPhi, type, resultNext, servedResult, servedMerge, result, body);
    const auto ballot = state.module.AllocateId();
    EmitHostSubgroupBallot(state, ballot, Unary(state, spv::OpLogicalNot, TypeBool(state), doneNext));
    std::uint32_t remaining = ConstantU32(state, 0u);
    for (std::uint32_t component = 0; component < 4u; ++component) {
        const auto word = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), word, ballot, component);
        remaining = Binary(state, spv::OpBitwiseOr, TypeU32(state), remaining, word);
    }
    state.module.AddFunction(spv::OpBranchConditional, Binary(state, spv::OpINotEqual, TypeBool(state), remaining, ConstantU32(state, 0u)), cont, merge);
    EmitLabel(state, cont);
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, merge);
    return resultNext;
}

std::optional<spv::Op> GdsNativeAtomic64(IrOpcode opcode) {
    switch (opcode) {
    case IrOpcode::SharedAtomicSwap64: return spv::OpAtomicExchange;
    case IrOpcode::SharedAtomicIAdd64: return spv::OpAtomicIAdd;
    case IrOpcode::SharedAtomicISub64: return spv::OpAtomicISub;
    case IrOpcode::SharedAtomicSMin64: return spv::OpAtomicSMin;
    case IrOpcode::SharedAtomicSMax64: return spv::OpAtomicSMax;
    case IrOpcode::SharedAtomicUMin64: return spv::OpAtomicUMin;
    case IrOpcode::SharedAtomicUMax64: return spv::OpAtomicUMax;
    case IrOpcode::SharedAtomicAnd64: return spv::OpAtomicAnd;
    case IrOpcode::SharedAtomicOr64: return spv::OpAtomicOr;
    case IrOpcode::SharedAtomicXor64: return spv::OpAtomicXor;
    default: return std::nullopt;
    }
}

template<typename TReplacement>
std::uint32_t GdsAtomic64(SpirvValueEmitContext& ctx, const IrValue& inst, TReplacement&& replacement, const SharedAtomicOverride& overrides = {}) {
    auto& state = ctx.state;
    if (!state.requirements.gdsInt64Atomics || (state.gdsU64Variable == 0u && !state.requirements.gdsAtomicLocks)) {
        ctx.Fail(inst, "64-bit GDS atomic requires its storage-buffer atomic view");
    }
    const auto& mem = SharedMemory(ctx, inst);
    const auto type = TypeScalarU64(state);
    const auto active = overrides.active != 0u ? overrides.active : ActiveArgument(ctx, inst);
    const auto operand = overrides.value != 0u ? Unary(state, spv::OpBitcast, type, overrides.value) : 0u;
    return EmitValueOrDefaultIfCondition(state, active, TypeU64(state), ConstantU64(state, 0u), [&]() {
        const auto address = ByteAddress(ctx, inst, mem, overrides.address);
        const auto index = Binary(state, spv::OpShiftRightLogical, TypeU32(state), address, ConstantU32(state, 2u));
        const auto high = Binary(state, spv::OpIAdd, TypeU32(state), index, ConstantU32(state, 1u));
        const auto resource = PrepareMemoryResourceAccess(state, mem);
        const auto guestBounds = Binary(state, spv::OpULessThanEqual, TypeBool(state), address, ConstantU32(state, 0xfff8u));
        const auto bounds = AndCondition(state, guestBounds, EmitMemoryElementInBounds(state, resource, high));
        return EmitValueOrDefaultIfCondition(state, bounds, TypeU64(state), ConstantU64(state, 0u), [&]() {
            const auto unaligned = Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), address, ConstantU32(state, 7u)), ConstantU32(state, 0u));
            EmitIfCondition(state, unaligned, [&] { RecordBdaFaultWords(state, address, ConstantU32(state, 0u), ConstantU32(state, 8u), ConstantU32(state, inst.Flags<MemoryFlags>().pc), BdaAbi::FaultReason::Unaligned); });
            return EmitValueOrDefaultIfCondition(state, Unary(state, spv::OpLogicalNot, TypeBool(state), unaligned), TypeU64(state), ConstantU64(state, 0u), [&]() {
                if (state.requirements.gdsAtomicLocks) {
                    const std::array<std::uint32_t, 2> words{EmitMemoryElementPointer(state, resource, index), EmitMemoryElementPointer(state, resource, high)};
                    const auto native = GdsNativeAtomic64(inst.Opcode());
                    const auto value = native ? (operand != 0u ? operand : ScalarU64Argument(ctx, inst, 2u)) : 0u;
                    return Unary(state, spv::OpBitcast, TypeU64(state), LockedDeviceUpdate(state, EmitGdsAtomicLockPointer(state), type, BdaConstant(state, 0u), [&] {
                        std::array<std::uint32_t, 2> halves{};
                        for (std::uint32_t half = 0; half < 2u; ++half) {
                            halves[half] = state.module.AllocateId();
                            state.module.AddFunction(spv::OpAtomicLoad, TypeU32(state), halves[half], words[half], ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone));
                        }
                        const auto pair = state.module.AllocateId();
                        state.module.AddFunction(spv::OpCompositeConstruct, TypeU64(state), pair, halves[0], halves[1]);
                        const auto observed = Unary(state, spv::OpBitcast, type, pair);
                        const auto next = Unary(state, spv::OpBitcast, TypeU64(state), native ? AtomicNext64(state, *native, observed, value) : replacement(state, observed));
                        for (std::uint32_t half = 0; half < 2u; ++half) {
                            const auto word = state.module.AllocateId();
                            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), word, next, half);
                            state.module.AddFunction(spv::OpAtomicStore, words[half], ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone), word);
                        }
                        return observed;
                    }));
                }
                const auto pointer = state.module.AllocateId();
                state.module.AddFunction(spv::OpAccessChain, TypePointer(state, spv::StorageClassStorageBuffer, type), pointer, state.gdsU64Variable, ConstantU32(state, 0u), Binary(state, spv::OpShiftRightLogical, TypeU32(state), address, ConstantU32(state, 3u)));
                spv::Op opcode;
                switch (inst.Opcode()) {
                case IrOpcode::SharedAtomicSwap64:
                    opcode = spv::OpAtomicExchange;
                    break;
                case IrOpcode::SharedAtomicIAdd64:
                    opcode = spv::OpAtomicIAdd;
                    break;
                case IrOpcode::SharedAtomicISub64:
                    opcode = spv::OpAtomicISub;
                    break;
                case IrOpcode::SharedAtomicSMin64:
                    opcode = spv::OpAtomicSMin;
                    break;
                case IrOpcode::SharedAtomicSMax64:
                    opcode = spv::OpAtomicSMax;
                    break;
                case IrOpcode::SharedAtomicUMin64:
                    opcode = spv::OpAtomicUMin;
                    break;
                case IrOpcode::SharedAtomicUMax64:
                    opcode = spv::OpAtomicUMax;
                    break;
                case IrOpcode::SharedAtomicAnd64:
                    opcode = spv::OpAtomicAnd;
                    break;
                case IrOpcode::SharedAtomicOr64:
                    opcode = spv::OpAtomicOr;
                    break;
                case IrOpcode::SharedAtomicXor64:
                    opcode = spv::OpAtomicXor;
                    break;
                case IrOpcode::SharedAtomicRsub64:
                case IrOpcode::SharedAtomicInc64:
                case IrOpcode::SharedAtomicDec64:
                case IrOpcode::SharedAtomicCmpst64:
                case IrOpcode::SharedAtomicMskor64:
                    return Unary(state, spv::OpBitcast, TypeU64(state), AtomicUpdateTyped(state, pointer, ResourceKind::Gds, type, [&](std::uint32_t old) { return replacement(state, old); }));
                default: ctx.Fail(inst, "unsupported 64-bit GDS atomic operation");
                }
                const auto old = state.module.AllocateId();
                state.module.AddFunction(opcode, type, old, pointer, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone), operand != 0u ? operand : ScalarU64Argument(ctx, inst, 2u));
                EmitDeviceAtomicMemoryBarrier(state);
                return Unary(state, spv::OpBitcast, TypeU64(state), old);
            });
        });
    });
}

template<typename TReplacement>
std::uint32_t SharedAtomic64(SpirvValueEmitContext& ctx, const IrValue& inst, TReplacement&& replacement, const SharedAtomicOverride& overrides = {}) {
    if (SharedMemory(ctx, inst).kind == ResourceKind::Gds) return GdsAtomic64(ctx, inst, std::forward<TReplacement>(replacement), overrides);
    auto& state = ctx.state;
    const auto& mem = SharedMemory(ctx, inst);
    const auto active = overrides.active != 0u ? overrides.active : ActiveArgument(ctx, inst);
    return EmitValueOrDefaultIfCondition(state, active, TypeU64(state), ConstantU64(state, 0u), [&]() {
        const auto resource = PrepareMemoryResourceAccess(state, mem);
        const auto rawIndex = DwordIndex(ctx, inst, mem, overrides.address);
        const auto low = EmitMemoryElementIndex(state, resource, rawIndex);
        const auto high = EmitMemoryElementIndex(state, resource, Binary(state, spv::OpIAdd, TypeU32(state), rawIndex, ConstantU32(state, 1u)));
        return EmitValueOrDefaultIfCondition(state, EmitMemoryElementInBounds(state, resource, high), TypeU64(state), ConstantU64(state, 0u), [&]() {
            const auto unaligned = Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, TypeU32(state), rawIndex, ConstantU32(state, 1u)), ConstantU32(state, 0u));
            EmitIfCondition(state, unaligned, [&] { RecordBdaFaultWords(state, Binary(state, spv::OpShiftLeftLogical, TypeU32(state), rawIndex, ConstantU32(state, 2u)), ConstantU32(state, 0u), ConstantU32(state, 8u), ConstantU32(state, inst.Flags<MemoryFlags>().pc), BdaAbi::FaultReason::Unaligned); });
            const auto aligned = Unary(state, spv::OpLogicalNot, TypeBool(state), unaligned);
            return EmitValueOrDefaultIfCondition(state, aligned, TypeU64(state), ConstantU64(state, 0u), [&]() {
                if (state.requirements.ldsBufferInt64Atomics) return LdsBufferAtomic64(state, low, [&](std::uint32_t old) { return replacement(state, old); });
                if (state.requirements.ldsSharedInt64Atomics) return LdsSharedAtomic64(state, low, [&](std::uint32_t old) { return replacement(state, old); });
                const auto update = [&]() {
                    const auto lowPointer = EmitMemoryElementPointer(state, resource, low);
                    const auto highPointer = EmitMemoryElementPointer(state, resource, high);
                    const auto lowValue = state.module.AllocateId();
                    const auto highValue = state.module.AllocateId();
                    state.module.AddFunction(spv::OpLoad, TypeU32(state), lowValue, lowPointer);
                    state.module.AddFunction(spv::OpLoad, TypeU32(state), highValue, highPointer);
                    const auto old = state.module.AllocateId();
                    state.module.AddFunction(spv::OpCompositeConstruct, TypeU64(state), old, lowValue, highValue);
                    const auto next = Unary(state, spv::OpBitcast, TypeU64(state), replacement(state, Unary(state, spv::OpBitcast, TypeScalarU64(state), old)));
                    const auto nextLow = state.module.AllocateId();
                    const auto nextHigh = state.module.AllocateId();
                    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), nextLow, next, 0u);
                    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), nextHigh, next, 1u);
                    state.module.AddFunction(spv::OpStore, lowPointer, nextLow);
                    state.module.AddFunction(spv::OpStore, highPointer, nextHigh);
                    return old;
                };
                return state.requirements.ldsLock ? LockedLdsUpdate(state, TypeU64(state), ConstantU64(state, 0u), update) : update();
            });
        });
    });
}

template<typename TOperation>
std::uint32_t SharedAtomic64Binary(SpirvValueEmitContext& ctx, const IrValue& inst, TOperation&& operation) {
    const auto data = ScalarU64Argument(ctx, inst, 2u);
    return SharedAtomic64(ctx, inst, [&](SpirvEmitterState& state, std::uint32_t old) {
        return operation(state, old, data);
    });
}

std::uint32_t SharedAtomic64Op(SpirvValueEmitContext& ctx, const IrValue& inst, spv::Op opcode, bool dataFirst) {
    return SharedAtomic64Binary(ctx, inst, [&](SpirvEmitterState& state, std::uint32_t old, std::uint32_t data) {
        return dataFirst ? Binary(state, opcode, TypeScalarU64(state), data, old) : Binary(state, opcode, TypeScalarU64(state), old, data);
    });
}

std::uint32_t SharedAtomic64Select(SpirvValueEmitContext& ctx, const IrValue& inst, spv::Op compare) {
    return SharedAtomic64Binary(ctx, inst, [&](SpirvEmitterState& state, std::uint32_t old, std::uint32_t data) {
        return Select(state, TypeScalarU64(state), Binary(state, compare, TypeBool(state), data, old), data, old);
    });
}

std::uint32_t SharedFloatMinMax64(SpirvValueEmitContext& ctx, const IrValue& inst, bool maxValue) {
    const bool flush = SharedMemory(ctx, inst).flushDenormals;
    return SharedAtomic64Binary(ctx, inst, [&](SpirvEmitterState& state, std::uint32_t old, std::uint32_t data) {
        return AtomicFloatBits{state, true, flush}.minMax(old, data, maxValue);
    });
}

std::uint32_t ScalarU64Constant(SpirvEmitterState& state, std::uint32_t value) {
    return state.module.Constant(spv::OpConstant, TypeScalarU64(state), value, 0u);
}

struct LaneOrderedReduction {
    spv::Op atomic;
    spv::Op scan;
    std::uint32_t identity;
};

std::optional<LaneOrderedReduction> AggregatedLdsReduction(IrOpcode opcode) {
    switch (opcode) {
    case IrOpcode::SharedAtomicIAdd32: return LaneOrderedReduction{spv::OpAtomicIAdd, spv::OpGroupNonUniformIAdd, 0u};
    case IrOpcode::SharedAtomicISub32: return LaneOrderedReduction{spv::OpAtomicISub, spv::OpGroupNonUniformIAdd, 0u};
    case IrOpcode::SharedAtomicSMin32: return LaneOrderedReduction{spv::OpAtomicSMin, spv::OpGroupNonUniformSMin, 0x7fffffffu};
    case IrOpcode::SharedAtomicUMin32: return LaneOrderedReduction{spv::OpAtomicUMin, spv::OpGroupNonUniformUMin, 0xffffffffu};
    case IrOpcode::SharedAtomicSMax32: return LaneOrderedReduction{spv::OpAtomicSMax, spv::OpGroupNonUniformSMax, 0x80000000u};
    case IrOpcode::SharedAtomicUMax32: return LaneOrderedReduction{spv::OpAtomicUMax, spv::OpGroupNonUniformUMax, 0u};
    case IrOpcode::SharedAtomicAnd32: return LaneOrderedReduction{spv::OpAtomicAnd, spv::OpGroupNonUniformBitwiseAnd, 0xffffffffu};
    case IrOpcode::SharedAtomicOr32: return LaneOrderedReduction{spv::OpAtomicOr, spv::OpGroupNonUniformBitwiseOr, 0u};
    case IrOpcode::SharedAtomicXor32: return LaneOrderedReduction{spv::OpAtomicXor, spv::OpGroupNonUniformBitwiseXor, 0u};
    default: return std::nullopt;
    }
}

std::uint32_t CombineReduction(SpirvEmitterState& state, spv::Op scan, std::uint32_t left, std::uint32_t right) {
    const auto u32 = TypeU32(state);
    const auto pick = [&](spv::Op compare) { return Select(state, u32, Binary(state, compare, TypeBool(state), left, right), left, right); };
    switch (scan) {
    case spv::OpGroupNonUniformIAdd: return Binary(state, spv::OpIAdd, u32, left, right);
    case spv::OpGroupNonUniformSMin: return pick(spv::OpSLessThan);
    case spv::OpGroupNonUniformUMin: return pick(spv::OpULessThan);
    case spv::OpGroupNonUniformSMax: return pick(spv::OpSGreaterThan);
    case spv::OpGroupNonUniformUMax: return pick(spv::OpUGreaterThan);
    case spv::OpGroupNonUniformBitwiseAnd: return Binary(state, spv::OpBitwiseAnd, u32, left, right);
    case spv::OpGroupNonUniformBitwiseOr: return Binary(state, spv::OpBitwiseOr, u32, left, right);
    case spv::OpGroupNonUniformBitwiseXor: return Binary(state, spv::OpBitwiseXor, u32, left, right);
    default: FailEmit("lane-ordered LDS atomic has no reduction");
    }
}

std::uint32_t SubgroupReduction(SpirvEmitterState& state, spv::Op scan, spv::GroupOperation operation, std::uint32_t value) {
    const auto result = state.module.AllocateId();
    state.module.AddFunction(scan, TypeU32(state), result, ConstantU32(state, spv::ScopeSubgroup), static_cast<std::uint32_t>(operation), value);
    return result;
}

std::uint32_t BallotWord(SpirvEmitterState& state, std::uint32_t ballot, std::uint32_t component) {
    const auto word = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), word, ballot, component);
    return word;
}

std::uint32_t BallotAny(SpirvEmitterState& state, std::uint32_t ballot) {
    std::uint32_t bits = ConstantU32(state, 0u);
    for (std::uint32_t component = 0; component < 4u; ++component) bits = Binary(state, spv::OpBitwiseOr, TypeU32(state), bits, BallotWord(state, ballot, component));
    return Binary(state, spv::OpINotEqual, TypeBool(state), bits, ConstantU32(state, 0u));
}

std::uint32_t HostBallot(SpirvEmitterState& state, std::uint32_t predicate) {
    const auto ballot = state.module.AllocateId();
    EmitHostSubgroupBallot(state, ballot, predicate);
    return ballot;
}

std::uint32_t WaveBallotOf(SpirvEmitterState& state, std::uint32_t predicate) {
    const auto ballot = state.module.AllocateId();
    EmitSubgroupBallot(state, ballot, predicate);
    return EmitWaveBallot(state, ballot);
}

std::uint32_t FindLowestBit(SpirvEmitterState& state, std::uint32_t word) {
    const auto lowest = state.module.AllocateId();
    state.module.AddFunction(spv::OpExtInst, TypeU32(state), lowest, GlslStd450(state), GLSLstd450FindILsb, word);
    return lowest;
}

std::uint32_t HostLane(SpirvEmitterState& state) {
    if (state.subgroupLocalInvocationIdVariable == 0u) FailEmit("lane-ordered LDS atomics need SubgroupLocalInvocationId");
    const auto lane = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, TypeU32(state), lane, state.subgroupLocalInvocationIdVariable);
    return lane;
}

std::uint32_t HostShuffle(SpirvEmitterState& state, std::uint32_t type, std::uint32_t value, std::uint32_t lane) {
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpGroupNonUniformShuffle, type, result, ConstantU32(state, spv::ScopeSubgroup), value, lane);
    return result;
}

std::uint32_t ExclusiveScanByShuffle(SpirvEmitterState& state, spv::Op scan, std::uint32_t identity, std::uint32_t key, std::uint32_t lane) {
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    auto inclusive = key;
    for (std::uint32_t distance = 1; distance < state.hostSubgroupSize; distance <<= 1u) {
        const auto reaches = Binary(state, spv::OpUGreaterThanEqual, boolean, lane, ConstantU32(state, distance));
        const auto source = Select(state, u32, reaches, Binary(state, spv::OpISub, u32, lane, ConstantU32(state, distance)), lane);
        inclusive = Select(state, u32, reaches, CombineReduction(state, scan, HostShuffle(state, u32, inclusive, source), inclusive), inclusive);
    }
    const auto first = Binary(state, spv::OpIEqual, boolean, lane, ConstantU32(state, 0u));
    const auto previous = Select(state, u32, first, lane, Binary(state, spv::OpISub, u32, lane, ConstantU32(state, 1u)));
    return Select(state, u32, first, identity, HostShuffle(state, u32, inclusive, previous));
}

struct LaneOrderedValues {
    std::array<std::uint32_t, 2> pending{};
    std::array<std::uint32_t, 2> results{};
};

template<typename TRound, typename TRemaining>
LaneOrderedValues EmitLaneOrderedLoop(SpirvEmitterState& state, std::uint32_t halves, std::uint32_t type, std::uint32_t zero, const std::array<std::uint32_t, 2>& participating, TRound&& round, TRemaining&& remaining) {
    const auto entry = state.currentLabel;
    const auto header = state.module.AllocateId();
    const auto body = state.module.AllocateId();
    const auto cont = state.module.AllocateId();
    const auto merge = state.module.AllocateId();
    LaneOrderedValues current;
    LaneOrderedValues next;
    for (std::uint32_t half = 0; half < halves; ++half) {
        current.pending[half] = state.module.AllocateId();
        current.results[half] = state.module.AllocateId();
        next.pending[half] = state.module.AllocateId();
        next.results[half] = state.module.AllocateId();
    }
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, header);
    for (std::uint32_t half = 0; half < halves; ++half) {
        state.module.AddFunction(spv::OpPhi, TypeBool(state), current.pending[half], participating[half], entry, next.pending[half], cont);
        state.module.AddFunction(spv::OpPhi, type, current.results[half], zero, entry, next.results[half], cont);
    }
    state.module.AddFunction(spv::OpLoopMerge, merge, cont, spv::LoopControlMaskNone);
    state.module.AddFunction(spv::OpBranch, body);
    EmitLabel(state, body);
    const LaneOrderedValues served = round(current);
    for (std::uint32_t half = 0; half < halves; ++half) {
        state.module.AddFunction(spv::OpCopyObject, TypeBool(state), next.pending[half], served.pending[half]);
        state.module.AddFunction(spv::OpCopyObject, type, next.results[half], served.results[half]);
    }
    state.module.AddFunction(spv::OpBranchConditional, remaining(next), cont, merge);
    EmitLabel(state, cont);
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, merge);
    return next;
}

std::uint32_t AggregatedLdsAtomic(SpirvValueEmitContext& ctx, const IrValue& inst, const LaneOrderedReduction& reduction) {
    auto& state = ctx.state;
    const auto& mem = SharedMemory(ctx, inst);
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const std::uint32_t halves = state.laneCount;
    const auto resource = PrepareMemoryResourceAccess(state, mem);
    RequireAlignedAtomic(ctx, resource);
    std::array<std::uint32_t, 2> index{};
    std::array<std::uint32_t, 2> value{};
    std::array<std::uint32_t, 2> participating{};
    const auto ended = LoadEndedWave(state);
    for (std::uint32_t half = 0; half < halves; ++half) {
        auto& lane = half == ctx.half ? ctx : *ctx.otherHalf;
        index[half] = EmitMemoryElementIndex(state, resource, DwordIndex(lane, inst, mem));
        value[half] = lane.Arg(inst, inst.ArgumentCount() - 2u);
        participating[half] = AndCondition(state, WithoutSkippedLanes(state, ActiveArgument(lane, inst), half, ended), EmitMemoryElementInBounds(state, resource, index[half]));
    }
    state.module.EmitCapability(spv::CapabilityGroupNonUniformArithmetic);
    const auto identity = ConstantU32(state, reduction.identity);
    const auto hostLane = HostLane(state);
    const auto served = EmitLaneOrderedLoop(state, halves, u32, ConstantU32(state, 0u), participating, [&](const LaneOrderedValues& current) {
        const auto low = BallotWord(state, HostBallot(state, current.pending[0]), 0u);
        std::uint32_t leader = 0;
        std::uint32_t leaderHigh = ConstantBool(state, false);
        if (halves == 2u) {
            const auto high = BallotWord(state, HostBallot(state, current.pending[1]), 0u);
            leaderHigh = Binary(state, spv::OpIEqual, boolean, low, ConstantU32(state, 0u));
            leader = Select(state, u32, leaderHigh, FindLowestBit(state, high), FindLowestBit(state, low));
        } else {
            leader = state.module.AllocateId();
            state.module.AddFunction(spv::OpGroupNonUniformBallotFindLSB, u32, leader, ConstantU32(state, spv::ScopeSubgroup), HostBallot(state, current.pending[0]));
        }
        leader = Binary(state, spv::OpBitwiseAnd, u32, leader, ConstantU32(state, state.hostSubgroupSize - 1u));
        std::uint32_t address = HostShuffle(state, u32, index[0], leader);
        if (halves == 2u) address = Select(state, u32, leaderHigh, HostShuffle(state, u32, index[1], leader), address);
        std::array<std::uint32_t, 2> match{};
        std::array<std::uint32_t, 2> exclusive{};
        std::array<std::uint32_t, 2> total{};
        for (std::uint32_t half = 0; half < halves; ++half) {
            match[half] = AndCondition(state, current.pending[half], Binary(state, spv::OpIEqual, boolean, index[half], address));
            const auto key = Select(state, u32, match[half], value[half], identity);
            exclusive[half] = reduction.scan == spv::OpGroupNonUniformIAdd ? SubgroupReduction(state, reduction.scan, spv::GroupOperationExclusiveScan, key) : ExclusiveScanByShuffle(state, reduction.scan, identity, key, hostLane);
            total[half] = SubgroupReduction(state, reduction.scan, spv::GroupOperationReduce, key);
        }
        const auto sum = halves == 2u ? CombineReduction(state, reduction.scan, total[0], total[1]) : total[0];
        const auto leaderPending = halves == 2u ? Select(state, boolean, leaderHigh, current.pending[1], current.pending[0]) : current.pending[0];
        const auto leads = AndCondition(state, leaderPending, Binary(state, spv::OpIEqual, boolean, hostLane, leader));
        const auto own = EmitValueIfElse(state, leads, u32, [&] {
            const auto update = [&] {
                const auto old = state.module.AllocateId();
                state.module.AddFunction(reduction.atomic, u32, old, EmitMemoryElementPointer(state, resource, address), ConstantU32(state, spv::ScopeWorkgroup), ConstantU32(state, spv::MemorySemanticsMaskNone), sum);
                return old;
            };
            if (!state.requirements.ldsSharedInt64Atomics) return update();
            return LdsSharedAtomic32OrFallback(state, address, [&](std::uint32_t old) { return reduction.atomic == spv::OpAtomicISub ? Binary(state, spv::OpISub, u32, old, sum) : CombineReduction(state, reduction.scan, old, sum); }, update);
        }, [&] { return ConstantU32(state, 0u); });
        const auto old = HostShuffle(state, u32, own, leader);
        LaneOrderedValues next;
        for (std::uint32_t half = 0; half < halves; ++half) {
            const auto prefix = half == 0u ? exclusive[0] : CombineReduction(state, reduction.scan, total[0], exclusive[1]);
            const auto returned = reduction.atomic == spv::OpAtomicISub ? Binary(state, spv::OpISub, u32, old, prefix) : CombineReduction(state, reduction.scan, old, prefix);
            next.results[half] = Select(state, u32, match[half], returned, current.results[half]);
            next.pending[half] = AndCondition(state, current.pending[half], Unary(state, spv::OpLogicalNot, boolean, match[half]));
        }
        return next;
    }, [&](const LaneOrderedValues& next) {
        auto pending = next.pending[0];
        if (halves == 2u) pending = Binary(state, spv::OpLogicalOr, boolean, pending, next.pending[1]);
        return BallotAny(state, HostBallot(state, pending));
    });
    state.module.AddFunction(spv::OpMemoryBarrier, ConstantU32(state, LdsMemoryBarrierScope(state)), ConstantU32(state, spv::MemorySemanticsAcquireReleaseMask | LdsMemorySemantics(state)));
    if (halves == 2u) ctx.otherHalf->Define(inst, served.results[1]);
    return served.results[0];
}

std::uint32_t SerializedLdsAtomic(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t (*emit)(SpirvValueEmitContext&, const IrValue&)) {
    auto& state = ctx.state;
    const auto boolean = TypeBool(state);
    const std::uint32_t halves = state.laneCount;
    const bool wide = inst.Type() == IrType::U64;
    const auto type = TypeId(state, inst.Type());
    const auto zero = wide ? ConstantU64(state, 0u) : ConstantU32(state, 0u);
    std::array<std::uint32_t, 2> participating{};
    std::array<std::uint32_t, 2> lanes{};
    const auto ended = LoadEndedWave(state);
    for (std::uint32_t half = 0; half < halves; ++half) participating[half] = WithoutSkippedLanes(state, ActiveArgument(half == ctx.half ? ctx : *ctx.otherHalf, inst), half, ended);
    lanes[0] = EmitSubgroupLocalInvocationId(state);
    if (halves == 2u) lanes[1] = EmitAddU32(state, lanes[0], ConstantU32(state, 32u));
    const auto served = EmitLaneOrderedLoop(state, halves, type, zero, participating, [&](const LaneOrderedValues& current) {
        std::uint32_t leader = 0;
        if (halves == 2u) {
            const auto low = BallotWord(state, WaveBallotOf(state, current.pending[0]), 0u);
            const auto high = BallotWord(state, WaveBallotOf(state, current.pending[1]), 0u);
            const auto lowActive = Binary(state, spv::OpINotEqual, boolean, low, ConstantU32(state, 0u));
            leader = Select(state, TypeU32(state), lowActive, FindLowestBit(state, low), EmitAddU32(state, FindLowestBit(state, high), ConstantU32(state, 32u)));
        } else {
            leader = state.module.AllocateId();
            EmitSubgroupBallotFindLsb(state, leader, WaveBallotOf(state, current.pending[0]));
        }
        LaneOrderedValues next;
        for (std::uint32_t half = 0; half < halves; ++half) {
            const auto leads = AndCondition(state, current.pending[half], Binary(state, spv::OpIEqual, boolean, lanes[half], leader));
            next.results[half] = EmitValueIfElse(state, leads, type, [&] {
                auto& lane = half == ctx.half ? ctx : *ctx.otherHalf;
                state.laneHalf = half;
                const auto old = emit(lane, inst);
                state.laneHalf = 0;
                return old;
            }, [&] { return current.results[half]; });
            next.pending[half] = AndCondition(state, current.pending[half], Unary(state, spv::OpLogicalNot, boolean, leads));
        }
        const auto scope = ConstantU32(state, state.waveLdsScope);
        state.laneOrderRounds = true;
        state.module.AddFunction(spv::OpControlBarrier, scope, scope, ConstantU32(state, spv::MemorySemanticsAcquireReleaseMask | LdsMemorySemantics(state)));
        return next;
    }, [&](const LaneOrderedValues& next) {
        auto any = BallotAny(state, WaveBallotOf(state, next.pending[0]));
        if (halves == 2u) any = Binary(state, spv::OpLogicalOr, boolean, any, BallotAny(state, WaveBallotOf(state, next.pending[1])));
        return any;
    });
    if (halves == 2u) ctx.otherHalf->Define(inst, served.results[1]);
    return served.results[0];
}

}

std::uint32_t AtomicIncrement(SpirvEmitterState& state, std::uint32_t old, std::uint32_t limit) {
    const auto wrap = Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), old, limit);
    const auto next = Binary(state, spv::OpIAdd, TypeU32(state), old, ConstantU32(state, 1u));
    return Select(state, TypeU32(state), wrap, ConstantU32(state, 0u), next);
}

std::uint32_t AtomicDecrement(SpirvEmitterState& state, std::uint32_t old, std::uint32_t limit) {
    const auto zero = Binary(state, spv::OpIEqual, TypeBool(state), old, ConstantU32(state, 0u));
    const auto above = Binary(state, spv::OpUGreaterThan, TypeBool(state), old, limit);
    const auto wrap = Binary(state, spv::OpLogicalOr, TypeBool(state), zero, above);
    const auto next = Binary(state, spv::OpISub, TypeU32(state), old, ConstantU32(state, 1u));
    return Select(state, TypeU32(state), wrap, limit, next);
}

std::uint32_t AtomicUSubSat(SpirvEmitterState& state, std::uint32_t old, std::uint32_t value) {
    const auto fits = Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), old, value);
    const auto difference = Binary(state, spv::OpISub, TypeU32(state), old, value);
    return Select(state, TypeU32(state), fits, difference, ConstantU32(state, 0u));
}

std::uint32_t AtomicFloatMinMax(SpirvEmitterState& state, std::uint32_t old, std::uint32_t source, bool maxValue, bool flush) {
    return AtomicFloatBits{state, false, flush}.minMax(old, source, maxValue);
}

std::uint32_t AtomicFloatCompareSwap(SpirvEmitterState& state, std::uint32_t old, std::uint32_t desired, std::uint32_t comparator, bool flush) {
    return AtomicFloatBits{state, false, flush}.compareSwap(old, comparator, desired);
}

bool srtGuardChecked(SpirvEmitterState& state, std::uint32_t guard) {
    if (state.bdaStopsInvocations || !state.faultCheckDedup || state.currentBlock == nullptr || state.module.InHelperFunction()) return false;
    auto& blocks = state.checkedSrtGuards[guard];
    if (!blocks.empty()) {
        constexpr std::size_t MaxDominatorDepth = 256u;
        std::array<const IrBlock*, MaxDominatorDepth> path{};
        std::size_t depth = 0u;
        const IrBlock* cursor = state.currentBlock;
        while (cursor != nullptr && depth < MaxDominatorDepth) {
            if (blocks.contains(cursor)) {
                blocks.insert(path.begin(), path.begin() + depth);
                return true;
            }
            path[depth++] = cursor;
            const auto found = state.faultDominators.find(cursor);
            if (found == state.faultDominators.end() || found->second == cursor) break;
            cursor = found->second;
        }
    }
    blocks.insert(state.currentBlock);
    return false;
}

std::uint32_t EmitReadConst(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    if (state.flattenedSrtVariable == 0) {
        ctx.Fail(inst, "requires the flattened SRT descriptor");
    }
    const auto& resources = state.program.Resources();
    const auto& guarded = resources.guardedSrtSlots;
    if (!guarded.empty()) {
        const IrValue* slot = inst.Argument(1)->Resolve();
        if (!slot->HasImmediate()) {
            ctx.Fail(inst, "reads the flattened SRT at a runtime slot while some slots are guarded");
        }
        const auto found = std::lower_bound(guarded.begin(), guarded.end(), slot->ImmediateU32());
        if (found != guarded.end() && *found == slot->ImmediateU32()) {
            if (state.faultBufferVariable == 0) {
                ctx.Fail(inst, "reads a guarded SRT slot without a fault buffer");
            }
            const auto guard = static_cast<std::uint32_t>(found - guarded.begin());
            const auto records = resources.srtGuardOffset + static_cast<std::uint32_t>(guarded.size());
            if (records + 3u * guarded.size() >= (1u << BdaAbi::SrtGuardStageShift)) {
                ctx.Fail(inst, "has more guarded SRT records than the fault buffer's guard word can name");
            }
            if (!srtGuardChecked(state, guard)) {
                const auto u32 = TypeU32(state);
                const auto load = [&](std::uint32_t index) {
                    const auto pointer = state.module.AllocateId();
                    state.module.AddFunction(spv::OpAccessChain, TypeStorageBufferElementPointer(state), pointer, state.flattenedSrtVariable, ConstantU32(state, 0u), index);
                    const auto value = state.module.AllocateId();
                    state.module.AddFunction(spv::OpLoad, u32, value, pointer);
                    return value;
                };
                const auto flag = load(ConstantU32(state, resources.srtGuardOffset + guard));
                auto poisoned = Binary(state, spv::OpINotEqual, TypeBool(state), flag, ConstantU32(state, 0u));
                if (state.endedWavesStay) {
                    const auto ended = state.module.AllocateId();
                    state.module.AddFunction(spv::OpLoad, TypeBool(state), ended, state.endedWaveVariable);
                    poisoned = Binary(state, spv::OpLogicalAnd, TypeBool(state), poisoned, Unary(state, spv::OpLogicalNot, TypeBool(state), ended));
                }
                EmitIfCondition(state, poisoned, [&] {
                    const auto record = Binary(state, spv::OpIAdd, u32, ConstantU32(state, records), Binary(state, spv::OpIMul, u32, Binary(state, spv::OpISub, u32, flag, ConstantU32(state, 1u)), ConstantU32(state, 3u)));
                    const auto stage = ConstantU32(state, static_cast<std::uint32_t>(resources.stage) << BdaAbi::SrtGuardStageShift);
                    const auto word = BdaWord(state, state.faultBufferVariable, ConstantU32(state, BdaAbi::SrtGuardWord));
                    const auto scope = ConstantU32(state, spv::ScopeDevice);
                    const auto relaxed = ConstantU32(state, spv::MemorySemanticsMaskNone);
                    const auto value = Binary(state, spv::OpBitwiseOr, u32, record, stage);
                    if (state.bdaStopsInvocations && !state.bdaFaultMasksWrites) {
                        state.module.AddFunction(spv::OpAtomicStore, word, scope, relaxed, value);
                    } else {
                        state.module.AddFunction(spv::OpAtomicCompareExchange, u32, state.module.AllocateId(), word, scope, relaxed, relaxed, value, ConstantU32(state, 0u));
                    }
                });
                StopBdaInvocationIf(state, poisoned);
            }
        }
    }
    const auto index = ctx.Arg(inst, 1);
    const bool canCache = state.nestedRegionDepth == 0u && state.currentBlock != nullptr && !state.module.InHelperFunction();
    if (canCache) {
        const IrBlock* block = state.currentBlock;
        for (std::size_t depth = 0u; block != nullptr && depth <= state.faultDominators.size(); ++depth) {
            if (const auto foundBlock = state.flattenedSrtLoads.find(block); foundBlock != state.flattenedSrtLoads.end()) {
                if (const auto foundValue = foundBlock->second.find(index); foundValue != foundBlock->second.end()) {
                    return foundValue->second;
                }
            }
            const auto dom = state.faultDominators.find(block);
            if (dom == state.faultDominators.end() || dom->second == block) break;
            block = dom->second;
        }
    }
    const auto pointer = state.module.AllocateId();
    state.module.AddFunction(spv::OpAccessChain, TypeStorageBufferElementPointer(state), pointer, state.flattenedSrtVariable, ConstantU32(state, 0u), index);
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, TypeU32(state), value, pointer);
    if (canCache) {
        state.flattenedSrtLoads[state.currentBlock].emplace(index, value);
    }
    return value;
}

void EmitReadConstBuffer(SpirvValueEmitContext& ctx, const IrValue& inst) {
    const auto& mem = ctx.Memory(inst);
    if (mem.planningOnly) return;
    if (mem.kind != ResourceKind::ScalarBuffer) ctx.Fail(inst, "must read a scalar buffer resource");
    ctx.Define(inst, EmitRuntimeScalarBufferLoad(ctx, inst));
}

void EmitGetSrtResource(SpirvValueEmitContext& context) {
    EmitVoid(context);
}

void EmitGetBufferResource(SpirvValueEmitContext& context, const IrValue& instruction) {
    PrepareRuntimeBufferFields(context, instruction);
    EmitVoid(context);
}

void EmitGetAddressResource(SpirvValueEmitContext& context) {
    EmitVoid(context);
}

void EmitGetScratchResource(SpirvValueEmitContext& context) {
    EmitVoid(context);
}

void EmitLoadAddressU8(SpirvValueEmitContext& ctx, const IrValue& inst) {
    LoadAddress(ctx, inst, 8u);
}

void EmitLoadAddressU16(SpirvValueEmitContext& ctx, const IrValue& inst) {
    LoadAddress(ctx, inst, 16u);
}

void EmitLoadAddressU32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    LoadAddress(ctx, inst, 32u);
}

void EmitLoadAddressU32x2(SpirvValueEmitContext& ctx, const IrValue& inst) {
    LoadAddressWide(ctx, inst, 2u);
}

void EmitLoadAddressU32x3(SpirvValueEmitContext& ctx, const IrValue& inst) {
    LoadAddressWide(ctx, inst, 3u);
}

void EmitLoadAddressU32x4(SpirvValueEmitContext& ctx, const IrValue& inst) {
    LoadAddressWide(ctx, inst, 4u);
}

void EmitStoreAddressU8(SpirvValueEmitContext& ctx, const IrValue& inst) {
    StoreAddress(ctx, inst, 8u);
}

void EmitStoreAddressU16(SpirvValueEmitContext& ctx, const IrValue& inst) {
    StoreAddress(ctx, inst, 16u);
}

void EmitStoreAddressU32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    StoreAddress(ctx, inst, 32u);
}

void StoreAddressWide(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t components) {
    const auto& mem = ctx.Memory(inst);
    if (mem.kind != ResourceKind::ScalarAddress && mem.kind != ResourceKind::Flat && mem.kind != ResourceKind::Global) ctx.Fail(inst, "must write a physical address resource");
    EmitIfCondition(ctx.state, ActiveArgument(ctx, inst), [&]() {
        auto& state = ctx.state;
        const auto base = GuestAddressBase(ctx, inst, mem);
        const auto data = ctx.Arg(inst, inst.ArgumentCount() - 2u);
        std::uint32_t offset = mem.offset;
        if (mem.kind == ResourceKind::ScalarAddress) offset &= ~3u;
        if (!RoutesApertures(state, mem)) {
            EmitBdaDwordWrites(ctx, inst, base, offset, components, data);
            EmitBdaStoreBarrier(state);
            return;
        }
        const auto split = SplitAperture(state, AddBdaImmediate(ctx, inst, base, static_cast<std::int32_t>(offset)));
        const auto storeAperture = [&](ResourceKind kind) {
            for (std::uint32_t component = 0; component < components; component++) {
                const auto value = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), value, data, component);
                StoreApertureElement(ctx, kind, ApertureComponentOffset(state, split.low, component), 32u, value);
            }
        };
        EmitIfCondition(state, split.shared, [&] { storeAperture(ResourceKind::Lds); });
        EmitIfCondition(state, split.priv, [&] { storeAperture(ResourceKind::Scratch); });
        const auto global = Unary(state, spv::OpLogicalNot, TypeBool(state), Binary(state, spv::OpLogicalOr, TypeBool(state), split.shared, split.priv));
        EmitIfCondition(state, global, [&] {
            EmitBdaDwordWrites(ctx, inst, base, offset, components, data);
            EmitBdaStoreBarrier(state);
        });
    });
}

void EmitStoreAddressU32x2(SpirvValueEmitContext& ctx, const IrValue& inst) {
    StoreAddressWide(ctx, inst, 2u);
}

void EmitStoreAddressU32x3(SpirvValueEmitContext& ctx, const IrValue& inst) {
    StoreAddressWide(ctx, inst, 3u);
}

void EmitStoreAddressU32x4(SpirvValueEmitContext& ctx, const IrValue& inst) {
    StoreAddressWide(ctx, inst, 4u);
}

std::uint32_t EmitAddressAtomic(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return AddressAtomic(ctx, inst);
}

void EmitLoadBufferU8(SpirvValueEmitContext& ctx, const IrValue& inst) {
    ctx.Define(inst, EmitRuntimeBufferLoad(ctx, inst, 1u));
}

void EmitLoadBufferU16(SpirvValueEmitContext& ctx, const IrValue& inst) {
    ctx.Define(inst, EmitRuntimeBufferLoad(ctx, inst, 1u));
}

void EmitLoadBufferU32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    ctx.Define(inst, EmitRuntimeBufferLoad(ctx, inst, 1u));
}

void EmitLoadBufferU32x2(SpirvValueEmitContext& ctx, const IrValue& inst) {
    ctx.Define(inst, EmitRuntimeBufferLoad(ctx, inst, 2u));
}

void EmitLoadBufferU32x3(SpirvValueEmitContext& ctx, const IrValue& inst) {
    ctx.Define(inst, EmitRuntimeBufferLoad(ctx, inst, 3u));
}

void EmitLoadBufferU32x4(SpirvValueEmitContext& ctx, const IrValue& inst) {
    ctx.Define(inst, EmitRuntimeBufferLoad(ctx, inst, 4u));
}

void EmitStoreBufferU8(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitRuntimeBufferStore(ctx, inst, 1u);
}

void EmitStoreBufferU16(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitRuntimeBufferStore(ctx, inst, 1u);
}

void EmitStoreBufferU32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitRuntimeBufferStore(ctx, inst, 1u);
}

void EmitStoreBufferU32x2(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitRuntimeBufferStore(ctx, inst, 2u);
}

void EmitStoreBufferU32x3(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitRuntimeBufferStore(ctx, inst, 3u);
}

void EmitStoreBufferU32x4(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitRuntimeBufferStore(ctx, inst, 4u);
}

std::uint32_t EmitBufferAtomicSwap32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, BufferMemory(ctx, inst));
}

std::uint32_t EmitBufferAtomicCmpSwap32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, BufferMemory(ctx, inst));
}

std::uint32_t EmitBufferAtomicIAdd32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, BufferMemory(ctx, inst));
}

std::uint32_t EmitBufferAtomicISub32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, BufferMemory(ctx, inst));
}

std::uint32_t EmitBufferAtomicSMin32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, BufferMemory(ctx, inst));
}

std::uint32_t EmitBufferAtomicUMin32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, BufferMemory(ctx, inst));
}

std::uint32_t EmitBufferAtomicSMax32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, BufferMemory(ctx, inst));
}

std::uint32_t EmitBufferAtomicUMax32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, BufferMemory(ctx, inst));
}

std::uint32_t EmitBufferAtomicAnd32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, BufferMemory(ctx, inst));
}

std::uint32_t EmitBufferAtomicOr32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, BufferMemory(ctx, inst));
}

std::uint32_t EmitBufferAtomicXor32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, BufferMemory(ctx, inst));
}

std::uint32_t EmitBufferAtomicSwap64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return BufferAtomic64(ctx, inst);
}

std::uint32_t EmitBufferAtomicOr64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return BufferAtomic64(ctx, inst);
}

std::uint32_t EmitBufferAtomicFMin32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return BufferFloatAtomic(ctx, inst, false);
}

std::uint32_t EmitBufferAtomicFMax32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return BufferFloatAtomic(ctx, inst, true);
}

void EmitLoadSharedU8(SpirvValueEmitContext& ctx, const IrValue& inst) {
    ctx.Define(inst, LoadSubword(ctx, inst, SharedMemory(ctx, inst), 8u));
}

void EmitLoadSharedU16(SpirvValueEmitContext& ctx, const IrValue& inst) {
    ctx.Define(inst, LoadSubword(ctx, inst, SharedMemory(ctx, inst), 16u));
}

void EmitLoadSharedU32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    ctx.Define(inst, LoadWord(ctx, inst, SharedMemory(ctx, inst)));
}

void EmitLoadSharedU32x2(SpirvValueEmitContext& ctx, const IrValue& inst) {
    ctx.Define(inst, LoadWideShared(ctx, inst, SharedMemory(ctx, inst), 2u));
}

void EmitLoadSharedU32x3(SpirvValueEmitContext& ctx, const IrValue& inst) {
    ctx.Define(inst, LoadWideShared(ctx, inst, SharedMemory(ctx, inst), 3u));
}

void EmitLoadSharedU32x4(SpirvValueEmitContext& ctx, const IrValue& inst) {
    ctx.Define(inst, LoadWideShared(ctx, inst, SharedMemory(ctx, inst), 4u));
}

void EmitWriteSharedU8(SpirvValueEmitContext& ctx, const IrValue& inst) {
    StoreSubword(ctx, inst, SharedMemory(ctx, inst), 8u);
}

void EmitWriteSharedU16(SpirvValueEmitContext& ctx, const IrValue& inst) {
    StoreSubword(ctx, inst, SharedMemory(ctx, inst), 16u);
}

void EmitWriteSharedU32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    StoreWord(ctx, inst, SharedMemory(ctx, inst));
}

void EmitWriteSharedU32x2(SpirvValueEmitContext& ctx, const IrValue& inst) {
    StoreWideShared(ctx, inst, SharedMemory(ctx, inst), 2u);
}

void EmitWriteSharedU32x3(SpirvValueEmitContext& ctx, const IrValue& inst) {
    StoreWideShared(ctx, inst, SharedMemory(ctx, inst), 3u);
}

void EmitWriteSharedU32x4(SpirvValueEmitContext& ctx, const IrValue& inst) {
    StoreWideShared(ctx, inst, SharedMemory(ctx, inst), 4u);
}

std::uint32_t EmitSharedAtomicFMin32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return SharedFloatMinMax(ctx, inst, false);
}

std::uint32_t EmitSharedAtomicFMax32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return SharedFloatMinMax(ctx, inst, true);
}

std::uint32_t EmitSharedAtomicSwap32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, SharedMemory(ctx, inst));
}

std::uint32_t EmitSharedAtomicIAdd32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, SharedMemory(ctx, inst));
}

std::uint32_t EmitSharedAtomicISub32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, SharedMemory(ctx, inst));
}

std::uint32_t EmitSharedAtomicSMin32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, SharedMemory(ctx, inst));
}

std::uint32_t EmitSharedAtomicUMin32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, SharedMemory(ctx, inst));
}

std::uint32_t EmitSharedAtomicSMax32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, SharedMemory(ctx, inst));
}

std::uint32_t EmitSharedAtomicUMax32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, SharedMemory(ctx, inst));
}

std::uint32_t EmitSharedAtomicAnd32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, SharedMemory(ctx, inst));
}

std::uint32_t EmitSharedAtomicOr32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, SharedMemory(ctx, inst));
}

std::uint32_t EmitSharedAtomicXor32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return Atomic32(ctx, inst, SharedMemory(ctx, inst));
}

std::uint32_t EmitSharedAtomicInc32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return EmitAtomicUpdate(ctx, inst, SharedMemory(ctx, inst), AtomicIncrement);
}

std::uint32_t EmitSharedAtomicDec32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return EmitAtomicUpdate(ctx, inst, SharedMemory(ctx, inst), AtomicDecrement);
}

std::uint32_t EmitDataAppend(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return AppendConsume(ctx, inst, true);
}

std::uint32_t EmitDataConsume(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return AppendConsume(ctx, inst, false);
}

std::uint32_t EmitDataOrderedCount(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return AppendConsume(ctx, inst, true, true);
}

std::uint32_t EmitDataOrderedSwap(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return AppendConsume(ctx, inst, true, true, true);
}


std::uint32_t EmitSharedAtomicRsub32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    const auto data = ctx.Arg(inst, 1);
    return SharedAtomicUpdate(ctx, inst, [&](SpirvEmitterState& state, std::uint32_t old) {
        return Binary(state, spv::OpISub, TypeU32(state), data, old);
    });
}

std::uint32_t EmitSharedAtomicFAdd32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    const auto data = ctx.Arg(inst, 1);
    const auto& mem = SharedMemory(ctx, inst);
    const bool flushInputs = mem.flushDenormals;
    const bool flushResult = mem.flushDenormalResults;
    const AtomicFloatBits dataBits{ctx.state, false};
    const auto dataOperand = Unary(ctx.state, spv::OpBitcast, TypeF32(ctx.state), dataBits.flush(data, flushInputs));
    const auto dataNan = dataBits.nan(data);
    const auto quietData = dataBits.op(spv::OpBitwiseOr, data, dataBits.constant(dataBits.quiet()));
    return SharedAtomicUpdate(ctx, inst, [&](SpirvEmitterState& state, std::uint32_t old) {
        const AtomicFloatBits bits{state, false};
        const auto sum = Binary(state, spv::OpFAdd, TypeF32(state), Unary(state, spv::OpBitcast, TypeF32(state), bits.flush(old, flushInputs)), dataOperand);
        state.module.AddAnnotation(spv::OpDecorate, sum, spv::DecorationNoContraction);
        auto result = bits.flush(Unary(state, spv::OpBitcast, TypeU32(state), sum), flushResult);
        result = bits.select(bits.nan(result), bits.constant(0xffc00000u), result);
        result = bits.select(bits.nan(old), bits.op(spv::OpBitwiseOr, old, bits.constant(bits.quiet())), result);
        return bits.select(dataNan, quietData, result);
    });
}

std::uint32_t EmitSharedAtomicCmpst32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    const auto compare = ctx.Arg(inst, 1);
    const auto source = ctx.Arg(inst, 2);
    return SharedAtomicUpdate(ctx, inst, [&](SpirvEmitterState& state, std::uint32_t old) {
        return Select(state, TypeU32(state), Binary(state, spv::OpIEqual, TypeBool(state), old, compare), source, old);
    });
}

std::uint32_t EmitSharedAtomicCmpstF32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    const auto compare = ctx.Arg(inst, 1);
    const auto source = ctx.Arg(inst, 2);
    const bool flush = SharedMemory(ctx, inst).flushDenormals;
    return SharedAtomicUpdate(ctx, inst, [&](SpirvEmitterState& state, std::uint32_t old) {
        return AtomicFloatBits{state, false, flush}.compareSwap(old, compare, source);
    });
}

bool IsOrderedConditionalExchange(const SpirvEmitterState& state, const IrValue& inst) {
    if (!OrderedLdsLanesActive(state)) return false;
    if (state.program.Resources().stage != IrShaderStage::Compute || inst.Opcode() != IrOpcode::SharedAtomicMskor32) return false;
    const auto index = inst.Flags<MemoryFlags>().index;
    const auto& memory = state.program.Resources().memoryInfo;
    return index < memory.size() && memory[index].orderedConditionalExchange;
}

bool IsOrderedWriteExchangePair(const SpirvEmitterState& state, const IrValue& first, const IrValue& second) {
    if (!OrderedWriteExchangeActive(state)) return false;
    const auto opcode = first.Opcode();
    if (opcode != IrOpcode::SharedAtomicSwap32 && opcode != IrOpcode::SharedAtomicSwap64) return false;
    if (second.Opcode() != opcode) return false;
    const auto& memory = state.program.Resources().memoryInfo;
    const auto firstIndex = first.Flags<MemoryFlags>().index;
    const auto secondIndex = second.Flags<MemoryFlags>().index;
    if (firstIndex >= memory.size() || secondIndex >= memory.size()) return false;
    const auto& firstMem = memory[firstIndex];
    const auto& secondMem = memory[secondIndex];
    if (!firstMem.orderedWriteExchange || !secondMem.orderedWriteExchange || firstMem.kind != secondMem.kind) return false;
    return first.Argument(0)->Resolve() == second.Argument(0)->Resolve() && first.Argument(2)->Resolve() == second.Argument(2)->Resolve();
}

void EmitOrderedWriteExchangePair(SpirvValueEmitContext& ctx, const IrValue& first, const IrValue& second) {
    auto& state = ctx.state;
    const bool is64 = first.Opcode() == IrOpcode::SharedAtomicSwap64;
    const auto u32 = TypeU32(state);
    const auto boolType = TypeBool(state);
    const auto dataType = is64 ? TypeU64(state) : u32;
    const auto zero = ConstantU32(state, 0u);
    const auto one = ConstantU32(state, 1u);
    const auto zeroData = is64 ? ConstantU64(state, 0u) : zero;
    const auto waveSize = state.program.WaveSize();
    const auto hostSubgroup = state.hostSubgroupSize;
    const auto hostPerWave = std::max(1u, waveSize / state.laneCount);
    const auto definePrivate = [&](std::uint32_t& slot, const char* name) {
        if (slot != 0u) return slot;
        slot = state.module.DefineInitializedGlobalVariable(TypePointer(state, spv::StorageClassPrivate, dataType), spv::StorageClassPrivate, zeroData);
        if (state.spirvVersion >= 0x00010400u) state.interfaceVariables.push_back(slot);
        state.module.AddName(slot, name);
        return slot;
    };
    const auto tmpVar = definePrivate(state.wrxchgTmpVariables[is64 ? 1u : 0u], is64 ? "wrxchg_tmp64" : "wrxchg_tmp32");
    std::array<std::array<std::uint32_t, 2>, 2> resVars{};
    for (std::uint32_t half = 0u; half < state.laneCount; ++half) {
        auto& slots = is64 ? state.wrxchgRes64Variables[half] : state.wrxchgRes32Variables[half];
        resVars[half][0] = definePrivate(slots[0], is64 ? "wrxchg_res64_0" : "wrxchg_res32_0");
        resVars[half][1] = definePrivate(slots[1], is64 ? "wrxchg_res64_1" : "wrxchg_res32_1");
    }
    std::uint32_t ended = 0u;
    if (state.endedWavesStay) {
        ended = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, boolType, ended, state.endedWaveVariable);
    }
    std::array<std::uint32_t, 2> effActive{};
    std::array<std::uint32_t, 2> addresses{};
    std::array<std::uint32_t, 2> firstValues{};
    std::array<std::uint32_t, 2> secondValues{};
    for (std::uint32_t half = 0u; half < state.laneCount; ++half) {
        SpirvValueEmitContext& lane = half == 0u ? ctx : *ctx.otherHalf;
        state.laneHalf = half;
        const auto rawActive = ActiveArgument(lane, first);
        auto skipWrites = ended;
        if (state.bdaFaultMasksWrites) {
            const auto faulted = BdaInvocationFaulted(state);
            skipWrites = ended == 0u ? faulted : Binary(state, spv::OpLogicalOr, boolType, faulted, ended);
        }
        effActive[half] = skipWrites == 0u ? rawActive : Binary(state, spv::OpLogicalAnd, boolType, rawActive, Unary(state, spv::OpLogicalNot, boolType, skipWrites));
        addresses[half] = lane.Arg(first, 0u);
        firstValues[half] = lane.Arg(first, 1u);
        secondValues[half] = lane.Arg(second, 1u);
        state.module.AddFunction(spv::OpStore, resVars[half][0], zeroData);
        state.module.AddFunction(spv::OpStore, resVars[half][1], zeroData);
    }
    state.laneHalf = 0u;
    state.module.EmitCapability(spv::CapabilityGroupNonUniform);
    state.module.EmitCapability(spv::CapabilityGroupNonUniformBallot);
    state.module.EmitCapability(spv::CapabilityGroupNonUniformShuffle);
    const auto subgroupId = EmitHostSubgroupLane(state, EmitSubgroupLocalInvocationId(state));
    const auto ballot = [&](std::uint32_t predicate) {
        const auto id = state.module.AllocateId();
        state.module.AddSubgroupBallot(TypeU32Vector(state, 4u), id, ConstantU32(state, spv::ScopeSubgroup), predicate);
        return id;
    };
    const auto ballot0 = ballot(effActive[0]);
    const auto ballot1 = state.laneCount == 2u ? ballot(effActive[1]) : 0u;
    const bool singleWord = hostPerWave <= 32u;
    const bool multiWaveSubgroup = hostSubgroup > hostPerWave;
    const std::uint32_t groupIndex = multiWaveSubgroup ? Binary(state, spv::OpUDiv, u32, subgroupId, ConstantU32(state, hostPerWave)) : zero;
    const std::uint32_t waveBase = multiWaveSubgroup ? Binary(state, spv::OpIMul, u32, groupIndex, ConstantU32(state, hostPerWave)) : zero;
    const auto extractWord = [&](std::uint32_t sourceBallot, std::uint32_t add) {
        const auto value = state.module.AllocateId();
        if (!multiWaveSubgroup) {
            state.module.AddFunction(spv::OpCompositeExtract, u32, value, sourceBallot, add);
        } else {
            const auto wordOffset = (state.laneCount == 1u && !singleWord) ? Binary(state, spv::OpIMul, u32, groupIndex, ConstantU32(state, 2u)) : groupIndex;
            const auto index = add == 0u ? wordOffset : Binary(state, spv::OpIAdd, u32, wordOffset, ConstantU32(state, add));
            state.module.AddFunction(spv::OpVectorExtractDynamic, u32, value, sourceBallot, index);
        }
        return value;
    };
    const auto needLo = extractWord(ballot0, 0u);
    const auto needHi = state.laneCount == 2u ? extractWord(ballot1, 0u) : (singleWord ? zero : extractWord(ballot0, 1u));
    const auto hasLo = Binary(state, spv::OpINotEqual, boolType, needLo, zero);
    const auto hasHi = (state.laneCount == 2u || !singleWord) ? Binary(state, spv::OpINotEqual, boolType, needHi, zero) : ConstantBool(state, false);
    const auto hasAny = (state.laneCount == 2u || !singleWord) ? Binary(state, spv::OpLogicalOr, boolType, hasLo, hasHi) : hasLo;
    const auto shuffleU32 = [&](std::uint32_t value, std::uint32_t lane) {
        const auto result = state.module.AllocateId();
        state.module.AddFunction(spv::OpGroupNonUniformShuffle, u32, result, ConstantU32(state, spv::ScopeSubgroup), value, lane);
        return result;
    };
    const auto shuffleData = [&](std::uint32_t value, std::uint32_t lane) {
        if (!is64) return shuffleU32(value, lane);
        const auto lo = state.module.AllocateId();
        const auto hi = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, lo, value, 0u);
        state.module.AddFunction(spv::OpCompositeExtract, u32, hi, value, 1u);
        const auto pair = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, dataType, pair, shuffleU32(lo, lane), shuffleU32(hi, lane));
        return pair;
    };
    EmitIfCondition(state, hasAny, [&] {
        const auto lowLo = EmitGlsl<GLSLstd450FindILsb, IrType::U32>(state, needLo);
        std::uint32_t electedOffset = lowLo;
        if (state.laneCount == 2u || !singleWord) {
            const auto lowHiRaw = EmitGlsl<GLSLstd450FindILsb, IrType::U32>(state, needHi);
            const auto lowHi = state.laneCount == 2u ? lowHiRaw : Binary(state, spv::OpIAdd, u32, ConstantU32(state, 32u), lowHiRaw);
            electedOffset = Select(state, u32, hasLo, lowLo, lowHi);
        }
        const auto electedHost = multiWaveSubgroup ? Binary(state, spv::OpIAdd, u32, waveBase, electedOffset) : electedOffset;
        const auto isElected = Binary(state, spv::OpIEqual, boolType, subgroupId, electedHost);
        const auto emitPhase = [&](const IrValue& opInst, std::size_t phaseIndex) {
            const auto& mem = SharedMemory(ctx, opInst);
            const std::uint32_t wordCount = (state.laneCount == 2u || !singleWord) ? 2u : 1u;
            for (std::uint32_t wordIdx = 0u; wordIdx < wordCount; ++wordIdx) {
                const auto mask = wordIdx == 0u ? needLo : needHi;
                const std::uint32_t half = state.laneCount == 2u ? wordIdx : 0u;
                const std::uint32_t bitBase = (state.laneCount == 1u && wordIdx == 1u) ? 32u : 0u;
                const auto hasWord = wordIdx == 0u ? hasLo : hasHi;
                EmitIfCondition(state, hasWord, [&] {
                    const auto low = EmitGlsl<GLSLstd450FindILsb, IrType::U32>(state, mask);
                    const auto high = EmitGlsl<GLSLstd450FindUMsb, IrType::U32>(state, mask);
                    const auto loopHeader = state.module.AllocateId();
                    const auto loopBody = state.module.AllocateId();
                    const auto loopCont = state.module.AllocateId();
                    const auto loopMerge = state.module.AllocateId();
                    const auto loopEntry = state.currentLabel;
                    const auto bitPhi = state.module.AllocateId();
                    const auto bitNext = state.module.AllocateId();
                    state.module.AddFunction(spv::OpBranch, loopHeader);
                    EmitLabel(state, loopHeader);
                    state.module.AddFunction(spv::OpPhi, u32, bitPhi, low, loopEntry, bitNext, loopCont);
                    const auto more = Binary(state, spv::OpULessThanEqual, boolType, bitPhi, high);
                    state.module.AddFunction(spv::OpLoopMerge, loopMerge, loopCont, spv::LoopControlMaskNone);
                    state.module.AddFunction(spv::OpBranchConditional, more, loopBody, loopMerge);
                    EmitLabel(state, loopBody);
                    const auto bitActive = Binary(state, spv::OpINotEqual, boolType, Binary(state, spv::OpBitwiseAnd, u32, mask, Binary(state, spv::OpShiftLeftLogical, u32, one, bitPhi)), zero);
                    EmitIfCondition(state, bitActive, [&] {
                        const auto srcOffset = bitBase == 0u ? bitPhi : Binary(state, spv::OpIAdd, u32, bitPhi, ConstantU32(state, bitBase));
                        const auto srcHost = multiWaveSubgroup ? Binary(state, spv::OpIAdd, u32, waveBase, srcOffset) : srcOffset;
                        const auto laneAddr = shuffleU32(addresses[half], srcHost);
                        const auto laneVal = shuffleData(phaseIndex == 0u ? firstValues[half] : secondValues[half], srcHost);
                        EmitIfCondition(state, isElected, [&] {
                            const SharedAtomicOverride overrides{laneAddr, laneVal, ConstantBool(state, true)};
                            std::uint32_t old = 0u;
                            if (is64) {
                                const auto dataScalar = Unary(state, spv::OpBitcast, TypeScalarU64(state), laneVal);
                                old = SharedAtomic64(ctx, opInst, [&](SpirvEmitterState&, std::uint32_t) { return dataScalar; }, overrides);
                            } else {
                                old = Atomic32(ctx, opInst, mem, overrides);
                            }
                            state.module.AddFunction(spv::OpStore, tmpVar, old);
                        });
                        const auto loaded = state.module.AllocateId();
                        state.module.AddFunction(spv::OpLoad, dataType, loaded, tmpVar);
                        const auto returned = shuffleData(loaded, electedHost);
                        const auto isSrc = Binary(state, spv::OpIEqual, boolType, subgroupId, srcHost);
                        EmitIfCondition(state, isSrc, [&] {
                            state.module.AddFunction(spv::OpStore, resVars[half][phaseIndex], returned);
                        });
                    });
                    state.module.AddFunction(spv::OpBranch, loopCont);
                    EmitLabel(state, loopCont);
                    state.module.AddFunction(spv::OpIAdd, u32, bitNext, bitPhi, one);
                    state.module.AddFunction(spv::OpBranch, loopHeader);
                    EmitLabel(state, loopMerge);
                });
            }
        };
        emitPhase(first, 0u);
        emitPhase(second, 1u);
    });
    for (std::uint32_t half = 0u; half < state.laneCount; ++half) {
        SpirvValueEmitContext& lane = half == 0u ? ctx : *ctx.otherHalf;
        const auto firstLoaded = state.module.AllocateId();
        const auto secondLoaded = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, dataType, firstLoaded, resVars[half][0]);
        state.module.AddFunction(spv::OpLoad, dataType, secondLoaded, resVars[half][1]);
        lane.Define(first, firstLoaded);
        lane.Define(second, secondLoaded);
    }
}

namespace {

std::uint32_t OrderedSharedAtomicMskor32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    const auto u32 = TypeU32(state);
    const auto boolType = TypeBool(state);
    const auto zero = ConstantU32(state, 0u);
    const auto one = ConstantU32(state, 1u);
    const auto waveSize = state.program.WaveSize();
    const std::uint32_t hostSubgroup = state.hostSubgroupSize == 0u ? waveSize : state.hostSubgroupSize;
    const std::uint32_t hostPerWave = std::max(1u, waveSize / state.laneCount);
    const auto* workgroup = ShaderWorkgroupInput(state);
    if (workgroup == nullptr) FailEmit("ordered shared atomic needs a compute workgroup");
    if (state.condxchgScratchVariable == 0u) FailEmit("ordered shared atomic scratch was not declared at entry");
    const auto localSize = WorkgroupLocalSize(state, *workgroup);
    const std::uint32_t hostInvocations = std::max(1u, localSize[0]) * std::max(1u, localSize[1]) * std::max(1u, localSize[2]);
    const bool partialWave = hostInvocations % hostPerWave != 0u;
    if (state.condxchgBaseVariable == 0u) {
        state.condxchgBaseVariable = state.module.DefineInitializedGlobalVariable(TypePointer(state, spv::StorageClassPrivate, u32), spv::StorageClassPrivate, zero);
        state.module.AddName(state.condxchgBaseVariable, "condxchg_base");
    }
    if (state.condxchgResultVariable == 0u) {
        state.condxchgResultVariable = state.module.DefineInitializedGlobalVariable(TypePointer(state, spv::StorageClassPrivate, u32), spv::StorageClassPrivate, zero);
        state.module.AddName(state.condxchgResultVariable, "condxchg_result");
    }
    const auto localInvocation = EmitLocalInvocationIndex(state);
    const auto guestLane = Binary(state, spv::OpUMod, u32, localInvocation, ConstantU32(state, waveSize));
    const auto localLane = Binary(state, spv::OpUMod, u32, guestLane, ConstantU32(state, hostPerWave));
    const auto waveIndex = state.spannedWave ? zero : Binary(state, spv::OpUDiv, u32, localInvocation, ConstantU32(state, waveSize));
    std::uint32_t presentHostLanes = ConstantU32(state, hostPerWave);
    if (partialWave) {
        const auto remaining = Binary(state, spv::OpISub, u32, ConstantU32(state, hostInvocations), Binary(state, spv::OpIMul, u32, waveIndex, ConstantU32(state, hostPerWave)));
        presentHostLanes = EmitMinMaxU32Value(state, remaining, ConstantU32(state, hostPerWave), false);
    }
    const auto active = ActiveArgument(ctx, inst);
    const auto anyEnabled = ctx.Arg(inst, 3u);
    const auto mask = ctx.Arg(inst, 1u);
    const auto source = ctx.Arg(inst, 2u);
    std::uint32_t skipWrites = 0u;
    if (state.bdaFaultMasksWrites) skipWrites = BdaInvocationFaulted(state);
    if (state.endedWavesStay) {
        const auto ended = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, boolType, ended, state.endedWaveVariable);
        skipWrites = skipWrites == 0u ? ended : Binary(state, spv::OpLogicalOr, boolType, skipWrites, ended);
    }
    const std::uint32_t notSkipped = skipWrites == 0u ? 0u : Unary(state, spv::OpLogicalNot, boolType, skipWrites);
    const auto progressPointer = EmitWorkgroupU32ElementPointer(state, state.condxchgScratchVariable, Binary(state, spv::OpIMul, u32, waveIndex, ConstantU32(state, CondxchgScratchStride)));
    const auto scope = ConstantU32(state, LdsMemoryBarrierScope(state));
    const bool fencedAtomics = state.deviceAtomicWorkgroupMemoryBarriers;
    const std::uint32_t acquireSemantics = fencedAtomics ? static_cast<std::uint32_t>(spv::MemorySemanticsMaskNone) : spv::MemorySemanticsAcquireMask | LdsMemorySemantics(state);
    const auto acquire = ConstantU32(state, acquireSemantics);
    const auto release = ConstantU32(state, fencedAtomics ? static_cast<std::uint32_t>(spv::MemorySemanticsMaskNone) : spv::MemorySemanticsReleaseMask | LdsMemorySemantics(state));
    const auto orderWaveLanes = [&] {
        if (fencedAtomics) EmitMemoryFence(state, spv::ScopeSubgroup, LdsMemorySemantics(state));
    };
    const auto waitFor = [&](std::uint32_t base, std::uint32_t expectedOffset) {
        const auto expected = Binary(state, spv::OpIAdd, u32, base, expectedOffset);
        const auto header = state.module.AllocateId();
        const auto body = state.module.AllocateId();
        const auto cont = state.module.AllocateId();
        const auto merge = state.module.AllocateId();
        state.module.AddFunction(spv::OpBranch, header);
        EmitLabel(state, header);
        const auto current = state.module.AllocateId();
        state.module.AddFunction(spv::OpAtomicLoad, u32, current, progressPointer, scope, acquire);
        const auto difference = Binary(state, spv::OpISub, u32, current, expected);
        const auto pending = Binary(state, spv::OpINotEqual, boolType, Binary(state, spv::OpBitwiseAnd, u32, difference, ConstantU32(state, 0x80000000u)), zero);
        state.module.AddFunction(spv::OpLoopMerge, merge, cont, spv::LoopControlMaskNone);
        state.module.AddFunction(spv::OpBranchConditional, pending, body, merge);
        EmitLabel(state, body);
        state.module.AddFunction(spv::OpBranch, cont);
        EmitLabel(state, cont);
        state.module.AddFunction(spv::OpBranch, header);
        EmitLabel(state, merge);
        orderWaveLanes();
    };
    state.module.AddFunction(spv::OpStore, state.condxchgResultVariable, zero);
    const auto update = [&] {
        const auto old = SharedAtomicUpdate(ctx, inst, [&](SpirvEmitterState& inner, std::uint32_t current) {
            const auto kept = Binary(inner, spv::OpBitwiseAnd, TypeU32(inner), current, Unary(inner, spv::OpNot, TypeU32(inner), mask));
            return Binary(inner, spv::OpBitwiseOr, TypeU32(inner), kept, source);
        });
        state.module.AddFunction(spv::OpStore, state.condxchgResultVariable, old);
    };
    const auto& mem = SharedMemory(ctx, inst);
    const auto loadOld = [&]() -> std::uint32_t {
        if (mem.kind == ResourceKind::Lds && state.requirements.ldsSharedInt64Atomics && !InFunctionStorage(state, mem.kind)) {
            const auto access = PrepareMemoryElement(ctx, mem, DwordIndex(ctx, inst, mem));
            return EmitValueOrZeroIfCondition(state, EmitMemoryElementInBounds(state, access.resource, access.index), [&] {
                return LdsSharedLoad32OrFallback(state, access.index, [&] {
                    const auto old = state.module.AllocateId();
                    state.module.AddFunction(spv::OpAtomicLoad, u32, old, EmitMemoryElementPointer(state, access.resource, access.index), scope, acquire);
                    return old;
                }, acquireSemantics, LdsMemoryBarrierScope(state));
            });
        }
        return EmitAtomicAccess(ctx, inst, mem, [&](std::uint32_t pointer) {
            const auto old = state.module.AllocateId();
            state.module.AddFunction(spv::OpAtomicLoad, u32, old, pointer, scope, acquire);
            orderWaveLanes();
            return old;
        });
    };
    std::uint32_t maybeDisabled = Binary(state, spv::OpLogicalAnd, boolType, active, Unary(state, spv::OpLogicalNot, boolType, anyEnabled));
    if (skipWrites != 0u) maybeDisabled = Binary(state, spv::OpLogicalAnd, boolType, maybeDisabled, notSkipped);
    const auto initialOld = EmitValueOrDefaultIfCondition(state, maybeDisabled, u32, zero, loadOld);
    state.module.EmitCapability(spv::CapabilityGroupNonUniform);
    state.module.EmitCapability(spv::CapabilityGroupNonUniformBallot);
    const auto ballot = state.module.AllocateId();
    state.module.AddSubgroupBallot(TypeU32Vector(state, 4u), ballot, ConstantU32(state, spv::ScopeSubgroup), Binary(state, spv::OpLogicalAnd, boolType, active, anyEnabled));
    const bool singleWord = hostPerWave <= 32u;
    std::uint32_t wordOffset = 0u;
    if (hostSubgroup > hostPerWave) {
        const auto withinSubgroup = Binary(state, spv::OpUMod, u32, localInvocation, ConstantU32(state, hostSubgroup));
        const auto groupIndex = Binary(state, spv::OpUDiv, u32, withinSubgroup, ConstantU32(state, hostPerWave));
        wordOffset = singleWord ? groupIndex : Binary(state, spv::OpIMul, u32, groupIndex, ConstantU32(state, 2u));
    }
    const auto extractWord = [&](std::uint32_t add) {
        const auto value = state.module.AllocateId();
        if (wordOffset == 0u) {
            state.module.AddFunction(spv::OpCompositeExtract, u32, value, ballot, add);
        } else {
            const auto index = add == 0u ? wordOffset : Binary(state, spv::OpIAdd, u32, wordOffset, ConstantU32(state, add));
            state.module.AddFunction(spv::OpVectorExtractDynamic, u32, value, ballot, index);
        }
        return value;
    };
    std::uint32_t needLo = extractWord(0u);
    std::uint32_t needHi = singleWord ? zero : extractWord(1u);
    if (partialWave) {
        const auto countLow = EmitMinMaxU32Value(state, presentHostLanes, ConstantU32(state, 32u), false);
        const auto shiftLow = Binary(state, spv::OpISub, u32, ConstantU32(state, 32u), countLow);
        needLo = Binary(state, spv::OpBitwiseAnd, u32, needLo, Binary(state, spv::OpShiftRightLogical, u32, ConstantU32(state, 0xffffffffu), shiftLow));
        if (!singleWord) {
            const auto countHigh = Select(state, u32, Binary(state, spv::OpUGreaterThan, boolType, presentHostLanes, ConstantU32(state, 32u)), Binary(state, spv::OpISub, u32, presentHostLanes, ConstantU32(state, 32u)), zero);
            const auto clampedHigh = EmitMinMaxU32Value(state, countHigh, one, true);
            const auto shiftHigh = Binary(state, spv::OpISub, u32, ConstantU32(state, 32u), clampedHigh);
            const auto shiftedHigh = Binary(state, spv::OpShiftRightLogical, u32, ConstantU32(state, 0xffffffffu), shiftHigh);
            const auto maskHigh = Select(state, u32, Binary(state, spv::OpIEqual, boolType, countHigh, zero), zero, shiftedHigh);
            needHi = Binary(state, spv::OpBitwiseAnd, u32, needHi, maskHigh);
        }
    }
    std::uint32_t hasAny;
    std::uint32_t low;
    std::uint32_t high;
    if (singleWord) {
        hasAny = Binary(state, spv::OpINotEqual, boolType, needLo, zero);
        low = EmitGlsl<GLSLstd450FindILsb, IrType::U32>(state, needLo);
        high = EmitGlsl<GLSLstd450FindUMsb, IrType::U32>(state, needLo);
    } else {
        const auto hasLo = Binary(state, spv::OpINotEqual, boolType, needLo, zero);
        const auto hasHi = Binary(state, spv::OpINotEqual, boolType, needHi, zero);
        hasAny = Binary(state, spv::OpLogicalOr, boolType, hasLo, hasHi);
        const auto lowLo = EmitGlsl<GLSLstd450FindILsb, IrType::U32>(state, needLo);
        const auto lowHi = Binary(state, spv::OpIAdd, u32, ConstantU32(state, 32u), EmitGlsl<GLSLstd450FindILsb, IrType::U32>(state, needHi));
        low = Select(state, u32, hasLo, lowLo, lowHi);
        const auto highLo = EmitGlsl<GLSLstd450FindUMsb, IrType::U32>(state, needLo);
        const auto highHi = Binary(state, spv::OpIAdd, u32, ConstantU32(state, 32u), EmitGlsl<GLSLstd450FindUMsb, IrType::U32>(state, needHi));
        high = Select(state, u32, hasHi, highHi, highLo);
    }
    const auto base = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, u32, base, state.condxchgBaseVariable);
    return EmitValueOrDefaultIfCondition(state, hasAny, u32, initialOld, [&]() -> std::uint32_t {
        const auto turnCount = Binary(state, spv::OpIAdd, u32, Binary(state, spv::OpISub, u32, high, low), one);
        state.module.AddFunction(spv::OpStore, state.condxchgBaseVariable, Binary(state, spv::OpIAdd, u32, base, turnCount));
        const auto turnHeader = state.module.AllocateId();
        const auto turnBody = state.module.AllocateId();
        const auto turnCont = state.module.AllocateId();
        const auto turnMerge = state.module.AllocateId();
        const auto turnEntry = state.currentLabel;
        const auto turnPhi = state.module.AllocateId();
        const auto turnNext = state.module.AllocateId();
        state.module.AddFunction(spv::OpBranch, turnHeader);
        EmitLabel(state, turnHeader);
        state.module.AddFunction(spv::OpPhi, u32, turnPhi, low, turnEntry, turnNext, turnCont);
        const auto moreTurns = Binary(state, spv::OpULessThanEqual, boolType, turnPhi, high);
        state.module.AddFunction(spv::OpLoopMerge, turnMerge, turnCont, spv::LoopControlMaskNone);
        state.module.AddFunction(spv::OpBranchConditional, moreTurns, turnBody, turnMerge);
        EmitLabel(state, turnBody);
        const auto isTurn = Binary(state, spv::OpIEqual, boolType, localLane, turnPhi);
        EmitIfCondition(state, isTurn, [&] {
            if (skipWrites != 0u) EmitIfCondition(state, notSkipped, update);
            else update();
            orderWaveLanes();
            const auto added = state.module.AllocateId();
            state.module.AddFunction(spv::OpAtomicIAdd, u32, added, progressPointer, scope, release, one);
        });
        waitFor(base, Binary(state, spv::OpIAdd, u32, Binary(state, spv::OpISub, u32, turnPhi, low), one));
        state.module.AddFunction(spv::OpBranch, turnCont);
        EmitLabel(state, turnCont);
        state.module.AddFunction(spv::OpIAdd, u32, turnNext, turnPhi, one);
        state.module.AddFunction(spv::OpBranch, turnHeader);
        EmitLabel(state, turnMerge);
        const auto stored = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, u32, stored, state.condxchgResultVariable);
        const auto leading = Binary(state, spv::OpLogicalAnd, boolType, maybeDisabled, Binary(state, spv::OpULessThan, boolType, localLane, low));
        const auto trailing = Binary(state, spv::OpLogicalAnd, boolType, maybeDisabled, Binary(state, spv::OpUGreaterThan, boolType, localLane, high));
        const auto finalOld = EmitValueOrDefaultIfCondition(state, trailing, u32, zero, loadOld);
        auto value = Select(state, u32, leading, initialOld, stored);
        value = Select(state, u32, trailing, finalOld, value);
        return value;
    });
}

}

std::uint32_t EmitSharedAtomicMskor32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    if (IsOrderedConditionalExchange(ctx.state, inst)) {
        return OrderedSharedAtomicMskor32(ctx, inst);
    }
    const auto mask = ctx.Arg(inst, 1);
    const auto source = ctx.Arg(inst, 2);
    return SharedAtomicUpdate(ctx, inst, [&](SpirvEmitterState& state, std::uint32_t old) {
        const auto kept = Binary(state, spv::OpBitwiseAnd, TypeU32(state), old, Unary(state, spv::OpNot, TypeU32(state), mask));
        return Binary(state, spv::OpBitwiseOr, TypeU32(state), kept, source);
    });
}

std::uint32_t EmitSharedAtomicWrap32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    const auto limit = ctx.Arg(inst, 1);
    const auto step = ctx.Arg(inst, 2);
    return SharedAtomicUpdate(ctx, inst, [&](SpirvEmitterState& state, std::uint32_t old) {
        const auto wraps = Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), old, limit);
        return Select(state, TypeU32(state), wraps, Binary(state, spv::OpISub, TypeU32(state), old, limit), Binary(state, spv::OpIAdd, TypeU32(state), old, step));
    });
}

std::uint32_t EmitSharedAtomicSwap64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return SharedAtomic64Binary(ctx, inst, [](SpirvEmitterState&, std::uint32_t, std::uint32_t data) { return data; });
}

std::uint32_t EmitSharedAtomicIAdd64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return SharedAtomic64Op(ctx, inst, spv::OpIAdd, false);
}

std::uint32_t EmitSharedAtomicISub64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return SharedAtomic64Op(ctx, inst, spv::OpISub, false);
}

std::uint32_t EmitSharedAtomicRsub64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return SharedAtomic64Op(ctx, inst, spv::OpISub, true);
}

namespace {

std::uint32_t SplitU64Above(SpirvEmitterState& state, std::uint32_t value, std::uint32_t limit, bool orEqual) {
    const auto u64 = TypeScalarU64(state);
    const auto u32 = TypeU32(state);
    const auto shift = ScalarU64Constant(state, 32u);
    const auto valueLow = Unary(state, spv::OpUConvert, u32, value);
    const auto valueHigh = Unary(state, spv::OpUConvert, u32, Binary(state, spv::OpShiftRightLogical, u64, value, shift));
    const auto limitLow = Unary(state, spv::OpUConvert, u32, limit);
    const auto limitHigh = Unary(state, spv::OpUConvert, u32, Binary(state, spv::OpShiftRightLogical, u64, limit, shift));
    const auto highAbove = Binary(state, spv::OpUGreaterThan, TypeBool(state), valueHigh, limitHigh);
    const auto highEqual = Binary(state, spv::OpIEqual, TypeBool(state), valueHigh, limitHigh);
    const auto lowAbove = Binary(state, orEqual ? spv::OpUGreaterThanEqual : spv::OpUGreaterThan, TypeBool(state), valueLow, limitLow);
    return Binary(state, spv::OpLogicalOr, TypeBool(state), highAbove, Binary(state, spv::OpLogicalAnd, TypeBool(state), highEqual, lowAbove));
}

}

std::uint32_t EmitSharedAtomicInc64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return SharedAtomic64Binary(ctx, inst, [](SpirvEmitterState& state, std::uint32_t old, std::uint32_t limit) {
        const auto wrap = SplitU64Above(state, old, limit, true);
        return Select(state, TypeScalarU64(state), wrap, ScalarU64Constant(state, 0u), Binary(state, spv::OpIAdd, TypeScalarU64(state), old, ScalarU64Constant(state, 1u)));
    });
}

std::uint32_t EmitSharedAtomicDec64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return SharedAtomic64Binary(ctx, inst, [](SpirvEmitterState& state, std::uint32_t old, std::uint32_t limit) {
        const auto zero = Binary(state, spv::OpIEqual, TypeBool(state), old, ScalarU64Constant(state, 0u));
        const auto wrap = Binary(state, spv::OpLogicalOr, TypeBool(state), zero, SplitU64Above(state, old, limit, false));
        return Select(state, TypeScalarU64(state), wrap, limit, Binary(state, spv::OpISub, TypeScalarU64(state), old, ScalarU64Constant(state, 1u)));
    });
}

std::uint32_t EmitSharedAtomicSMin64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return SharedAtomic64Select(ctx, inst, spv::OpSLessThan);
}

std::uint32_t EmitSharedAtomicUMin64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return SharedAtomic64Select(ctx, inst, spv::OpULessThan);
}

std::uint32_t EmitSharedAtomicSMax64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return SharedAtomic64Select(ctx, inst, spv::OpSGreaterThan);
}

std::uint32_t EmitSharedAtomicUMax64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return SharedAtomic64Select(ctx, inst, spv::OpUGreaterThan);
}

std::uint32_t EmitSharedAtomicAnd64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return SharedAtomic64Op(ctx, inst, spv::OpBitwiseAnd, false);
}

std::uint32_t EmitSharedAtomicOr64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return SharedAtomic64Op(ctx, inst, spv::OpBitwiseOr, false);
}

std::uint32_t EmitSharedAtomicXor64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return SharedAtomic64Op(ctx, inst, spv::OpBitwiseXor, false);
}

std::uint32_t EmitSharedAtomicFMin64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return SharedFloatMinMax64(ctx, inst, false);
}

std::uint32_t EmitSharedAtomicFMax64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return SharedFloatMinMax64(ctx, inst, true);
}

std::uint32_t EmitSharedAtomicCmpst64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    const auto compare = ScalarU64Argument(ctx, inst, 3u);
    const auto source = ScalarU64Argument(ctx, inst, 2u);
    return SharedAtomic64(ctx, inst, [&](SpirvEmitterState& state, std::uint32_t old) {
        return Select(state, TypeScalarU64(state), Binary(state, spv::OpIEqual, TypeBool(state), old, compare), source, old);
    });
}

std::uint32_t EmitSharedAtomicCmpstF64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    const auto compare = ScalarU64Argument(ctx, inst, 3u);
    const auto source = ScalarU64Argument(ctx, inst, 2u);
    const bool flush = SharedMemory(ctx, inst).flushDenormals;
    return SharedAtomic64(ctx, inst, [&](SpirvEmitterState& state, std::uint32_t old) {
        return AtomicFloatBits{state, true, flush}.compareSwap(old, compare, source);
    });
}

std::uint32_t EmitSharedAtomicMskor64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    const auto mask = ScalarU64Argument(ctx, inst, 3u);
    const auto source = ScalarU64Argument(ctx, inst, 2u);
    return SharedAtomic64(ctx, inst, [&](SpirvEmitterState& state, std::uint32_t old) {
        const auto kept = Binary(state, spv::OpBitwiseAnd, TypeScalarU64(state), old, Unary(state, spv::OpNot, TypeScalarU64(state), mask));
        return Binary(state, spv::OpBitwiseOr, TypeScalarU64(state), kept, source);
    });
}

bool LaneOrderedLdsAtomic(const SpirvEmitterState& state, const IrValue& inst) {
    if (!state.laneOrderedLdsAtomics || !inst.HasUses() || state.requirements.ldsLock || state.pixelFunctionLdsBuffer || HostSubgroupSingleLane(state)) return false;
    const auto& memory = state.program.Resources().memoryInfo.at(inst.Flags<MemoryFlags>().index);
    return memory.kind == ResourceKind::Lds && !InFunctionStorage(state, memory.kind);
}

LaneOrder LdsAtomicLaneOrder(const SpirvEmitterState& state, const IrValue& inst) {
    if (SharedAccessOf(inst.Opcode()) != SharedAccess::Atomic || !LaneOrderedLdsAtomic(state, inst)) return LaneOrder::Host;
    const auto& capabilities = state.supportedCapabilities;
    const bool arithmetic = std::find(capabilities.begin(), capabilities.end(), static_cast<std::uint32_t>(spv::CapabilityGroupNonUniformArithmetic)) != capabilities.end();
    const auto reduction = AggregatedLdsReduction(inst.Opcode());
    if (reduction && arithmetic && !state.spannedWave && !state.narrowWave && (reduction->scan == spv::OpGroupNonUniformIAdd || !state.splitSubgroup)) return LaneOrder::Aggregated;
    if (state.waveLdsScope == 0u || state.splitSubgroup || (state.narrowWave && !state.narrowWaveExchange)) return LaneOrder::Host;
    return LaneOrder::Serialized;
}

std::uint32_t EmitLaneOrderedSharedAtomic(SpirvValueEmitContext& ctx, const IrValue& inst, std::uint32_t (*emit)(SpirvValueEmitContext&, const IrValue&)) {
    const auto order = LdsAtomicLaneOrder(ctx.state, inst);
    if (order == LaneOrder::Host) return emit(ctx, inst);
    if (ctx.half != 0u) {
        const auto* found = ctx.definitions.Find(&inst);
        if (found == nullptr) ctx.Fail(inst, "has no second half result from its lane-ordered loop");
        return *found;
    }
    if (order == LaneOrder::Aggregated) return AggregatedLdsAtomic(ctx, inst, *AggregatedLdsReduction(inst.Opcode()));
    return SerializedLdsAtomic(ctx, inst, emit);
}

std::uint32_t EmitBufferAtomicInc32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return EmitAtomicUpdate(ctx, inst, BufferMemory(ctx, inst), AtomicIncrement);
}

std::uint32_t EmitBufferAtomicDec32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return EmitAtomicUpdate(ctx, inst, BufferMemory(ctx, inst), AtomicDecrement);
}

std::uint32_t EmitBufferAtomicUSubSat32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return EmitAtomicUpdate(ctx, inst, BufferMemory(ctx, inst), AtomicUSubSat);
}

std::uint32_t EmitBufferAtomicIAdd64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return BufferAtomic64(ctx, inst);
}

std::uint32_t EmitBufferAtomicISub64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return BufferAtomic64(ctx, inst);
}

std::uint32_t EmitBufferAtomicSMin64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return BufferAtomic64(ctx, inst);
}

std::uint32_t EmitBufferAtomicUMin64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return BufferAtomic64(ctx, inst);
}

std::uint32_t EmitBufferAtomicSMax64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return BufferAtomic64(ctx, inst);
}

std::uint32_t EmitBufferAtomicUMax64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return BufferAtomic64(ctx, inst);
}

std::uint32_t EmitBufferAtomicAnd64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return BufferAtomic64(ctx, inst);
}

std::uint32_t EmitBufferAtomicXor64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return BufferAtomic64(ctx, inst);
}

std::uint32_t EmitBufferAtomicCmpSwap64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    return BufferAtomic64(ctx, inst);
}

std::uint32_t EmitBufferAtomicFCmpSwap32(SpirvValueEmitContext& ctx, const IrValue& inst) {
    const auto desired = ctx.Arg(inst, inst.ArgumentCount() - 3u);
    const auto comparator = ctx.Arg(inst, inst.ArgumentCount() - 2u);
    const auto& mem = BufferMemory(ctx, inst);
    return EmitAtomicAccess(ctx, inst, mem, [&](std::uint32_t pointer) {
        return AtomicUpdate(ctx.state, pointer, mem.kind, [&](std::uint32_t old) { return AtomicFloatBits{ctx.state, false, mem.flushDenormals}.compareSwap(old, comparator, desired); });
    });
}

std::uint32_t EmitBufferAtomicFCmpSwap64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    const auto desired = ScalarU64Argument(ctx, inst, 3u);
    const auto comparator = ScalarU64Argument(ctx, inst, 2u);
    const bool flush = BufferMemory(ctx, inst).flushDenormals;
    return BufferAtomic64Update(ctx, inst, [&](std::uint32_t old) { return AtomicFloatBits{ctx.state, true, flush}.compareSwap(old, comparator, desired); });
}

std::uint32_t EmitBufferAtomicFMin64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    const auto value = ScalarU64Argument(ctx, inst, 2u);
    const bool flush = BufferMemory(ctx, inst).flushDenormals;
    return BufferAtomic64Update(ctx, inst, [&](std::uint32_t old) { return AtomicFloatBits{ctx.state, true, flush}.minMax(old, value, false); });
}

std::uint32_t EmitBufferAtomicFMax64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    const auto value = ScalarU64Argument(ctx, inst, 2u);
    const bool flush = BufferMemory(ctx, inst).flushDenormals;
    return BufferAtomic64Update(ctx, inst, [&](std::uint32_t old) { return AtomicFloatBits{ctx.state, true, flush}.minMax(old, value, true); });
}

std::uint32_t EmitBufferAtomicInc64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    const auto limit = ScalarU64Argument(ctx, inst, 2u);
    return BufferAtomic64Update(ctx, inst, [&](std::uint32_t old) { return AtomicFloatBits{ctx.state, true}.increment(old, limit); });
}

std::uint32_t EmitBufferAtomicDec64(SpirvValueEmitContext& ctx, const IrValue& inst) {
    const auto limit = ScalarU64Argument(ctx, inst, 2u);
    return BufferAtomic64Update(ctx, inst, [&](std::uint32_t old) { return AtomicFloatBits{ctx.state, true}.decrement(old, limit); });
}

}
