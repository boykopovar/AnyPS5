#include "SpirvBackend/SpirvAnalysis.hpp"
#include "SpirvBackend/SpirvEmitterHelpers.hpp"
#include "SpirvBackend/SpirvEmitterInstructions.hpp"
#include <functional>
#include <span>
#include <stdexcept>
#include <vector>

namespace ShaderRecompiler {

void EmitGetThreadBitScalarRegister(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitSetThreadBitScalarRegister(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitGetScalarMaskTag(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitSetScalarMaskTag(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitGetScalarRegister(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitSetScalarRegister(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitGetVectorRegister(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitSetVectorRegister(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

namespace {

std::uint32_t VectorWindowElement(SpirvEmitterState& state, std::uint32_t index, const IrValue* slot = nullptr) {
    const auto pointer = state.module.AllocateId();
    if (state.meshWindowBuffer) {
        const auto invocations = MeshWindowInvocations(state);
        const auto base = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, TypeU32(state), base, state.meshWindowBaseVariable);
        const auto lane = state.laneHalf * invocations;
        const auto stride = state.laneCount * invocations;
        const auto element = slot != nullptr && slot->HasImmediate() ? Binary(state, spv::OpIAdd, TypeU32(state), base, ConstantU32(state, lane + slot->ImmediateU32() * stride)) : Binary(state, spv::OpIAdd, TypeU32(state), Binary(state, spv::OpIAdd, TypeU32(state), base, ConstantU32(state, lane)), Binary(state, spv::OpIMul, TypeU32(state), index, ConstantU32(state, stride)));
        state.module.AddFunction(spv::OpAccessChain, TypeStorageBufferElementPointer(state), pointer, state.meshWindowBufferVariable, ConstantU32(state, 0u), element);
        return pointer;
    }
    state.module.AddFunction(spv::OpAccessChain, TypePointer(state, spv::StorageClassFunction, TypeU32(state)), pointer, state.vectorWindowVariable.at(state.laneHalf), index);
    return pointer;
}

std::uint32_t AccessNarrowedWindow(SpirvEmitterState& state, std::uint32_t index, const std::function<std::uint32_t(std::uint32_t)>& access) {
    const auto& slots = state.vectorWindowSlots.at(state.laneHalf);
    const auto arrayLabel = state.module.AllocateId();
    const auto slotsLabel = state.module.AllocateId();
    const auto slotsMerge = state.module.AllocateId();
    const auto merge = state.module.AllocateId();
    const auto inArray = Binary(state, spv::OpULessThan, TypeBool(state), index, ConstantU32(state, state.vectorWindowIndexed));
    state.module.AddFunction(spv::OpSelectionMerge, merge, spv::SelectionControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, inArray, arrayLabel, slotsLabel);
    EmitLabel(state, arrayLabel);
    const auto fromArray = access(VectorWindowElement(state, index));
    const auto arrayExit = state.currentLabel;
    state.module.AddFunction(spv::OpBranch, merge);
    EmitLabel(state, slotsLabel);
    std::vector<std::uint32_t> labels(slots.size());
    std::vector<std::uint32_t> words{spv::OpSwitch, index, slotsMerge};
    for (std::size_t slot = 0; slot < slots.size(); ++slot) {
        labels[slot] = state.module.AllocateId();
        words.push_back(state.vectorWindowIndexed + static_cast<std::uint32_t>(slot));
        words.push_back(labels[slot]);
    }
    state.module.AddFunction(spv::OpSelectionMerge, slotsMerge, spv::SelectionControlMaskNone);
    state.module.AddFunction(std::span<const std::uint32_t>(words));
    std::vector<std::uint32_t> incoming;
    for (std::size_t slot = 0; slot < slots.size(); ++slot) {
        EmitLabel(state, labels[slot]);
        incoming.push_back(access(slots[slot]));
        incoming.push_back(labels[slot]);
        state.module.AddFunction(spv::OpBranch, slotsMerge);
    }
    incoming.push_back(ConstantU32(state, 0u));
    incoming.push_back(slotsLabel);
    EmitLabel(state, slotsMerge);
    const auto fromSlots = state.module.AllocateId();
    std::vector<std::uint32_t> phi{spv::OpPhi, TypeU32(state), fromSlots};
    phi.insert(phi.end(), incoming.begin(), incoming.end());
    state.module.AddFunction(std::span<const std::uint32_t>(phi));
    state.module.AddFunction(spv::OpBranch, merge);
    EmitLabel(state, merge);
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpPhi, TypeU32(state), value, fromArray, arrayExit, fromSlots, slotsMerge);
    return value;
}

std::uint32_t SelectedWindowLoad(SpirvEmitterState& state, std::uint32_t index) {
    const auto& slots = state.vectorWindowSlots.at(state.laneHalf);
    auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, TypeU32(state), value, slots.at(0));
    for (std::size_t slot = 1; slot < slots.size(); ++slot) {
        const auto loaded = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, TypeU32(state), loaded, slots[slot]);
        const auto hit = Binary(state, spv::OpIEqual, TypeBool(state), index, ConstantU32(state, static_cast<std::uint32_t>(slot)));
        const auto selected = state.module.AllocateId();
        state.module.AddFunction(spv::OpSelect, TypeU32(state), selected, hit, loaded, value);
        value = selected;
    }
    return value;
}

void SelectedWindowStore(SpirvEmitterState& state, std::uint32_t index, std::uint32_t value) {
    const auto& slots = state.vectorWindowSlots.at(state.laneHalf);
    for (std::size_t slot = 0; slot < slots.size(); ++slot) {
        const auto old = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, TypeU32(state), old, slots[slot]);
        const auto hit = Binary(state, spv::OpIEqual, TypeBool(state), index, ConstantU32(state, static_cast<std::uint32_t>(slot)));
        const auto merged = state.module.AllocateId();
        state.module.AddFunction(spv::OpSelect, TypeU32(state), merged, hit, value, old);
        state.module.AddFunction(spv::OpStore, slots[slot], merged);
    }
}

std::uint32_t DirectWindowElement(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    const IrValue* index = inst.Argument(0)->Resolve();
    if (state.vectorWindowSelects) return index->HasImmediate() ? state.vectorWindowSlots.at(state.laneHalf).at(index->ImmediateU32()) : 0u;
    if (state.vectorWindowIndexed == 0u) return VectorWindowElement(state, ctx.Arg(inst, 0u), index);
    if (!index->HasImmediate()) return 0u;
    if (index->ImmediateU32() < state.vectorWindowIndexed) return VectorWindowElement(state, ctx.Arg(inst, 0u), index);
    return state.vectorWindowSlots.at(state.laneHalf).at(index->ImmediateU32() - state.vectorWindowIndexed);
}

}

std::uint32_t SplitStateWord(SpirvEmitterState& state, std::uint32_t element) {
    const auto pointer = state.module.AllocateId();
    state.module.AddFunction(spv::OpAccessChain, TypeStorageBufferElementPointer(state), pointer, state.splitStateVariable, ConstantU32(state, 0u), element);
    return pointer;
}

std::uint32_t LoadSplitStateWord(SpirvEmitterState& state, std::uint32_t element) {
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, TypeU32(state), value, SplitStateWord(state, element));
    return value;
}

std::uint32_t SplitSliceGroup(SpirvEmitterState& state) {
    const auto launched = EmitInputComponentU32(state, StageInputKind::WorkgroupId, 0u);
    const auto listed = EmitINotEqual32(state, LoadSplitStateWord(state, ConstantU32(state, SplitStateGroupListDword)), ConstantU32(state, 0u));
    const auto entry = LoadSplitStateWord(state, EmitAddU32(state, LoadSplitStateWord(state, ConstantU32(state, SplitStateGroupListOffsetDword)), launched));
    return EmitSelectU32(state, listed, entry, launched);
}

std::uint32_t SplitStateElement(SpirvEmitterState& state, std::uint32_t slot) {
    if (!state.splitState) throw std::runtime_error("split state is accessed in a program that has no split state buffer");
    const auto capacity = LoadSplitStateWord(state, ConstantU32(state, SplitStateCapacityDword));
    const auto group = SplitSliceGroup(state);
    const auto index = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, TypeU32(state), index, InputVariableForKind(state, StageInputKind::LocalInvocationIndex));
    const auto invocation = EmitAddU32(state, EmitBinaryU32(state, spv::OpIMul, group, ConstantU32(state, MeshWindowInvocations(state))), index);
    const auto lane = EmitAddU32(state, EmitBinaryU32(state, spv::OpIMul, invocation, ConstantU32(state, state.laneCount)), ConstantU32(state, state.laneHalf));
    return EmitAddU32(state, EmitAddU32(state, EmitBinaryU32(state, spv::OpIMul, slot, capacity), lane), ConstantU32(state, SplitStateHeaderDwords));
}

void EmitLoadSplitState(SpirvValueEmitContext& ctx, const IrValue& inst) {
    if (const IrValue* slot = inst.Argument(0)->Resolve(); slot->HasImmediate() && (slot->ImmediateU32() & SplitStateAbi::HeaderSlotFlag) != 0u) {
        ctx.Define(inst, LoadSplitStateWord(ctx.state, ConstantU32(ctx.state, slot->ImmediateU32() & ~SplitStateAbi::HeaderSlotFlag)));
        return;
    }
    ctx.Define(inst, LoadSplitStateWord(ctx.state, SplitStateElement(ctx.state, ctx.Arg(inst, 0u))));
}

void EmitStoreSplitState(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    const auto slot = ctx.Arg(inst, 0u);
    const auto value = ctx.Arg(inst, 1u);
    EmitIfCondition(state, ctx.Arg(inst, 2u), [&] { state.module.AddFunction(spv::OpStore, SplitStateWord(state, SplitStateElement(state, slot)), value); });
}

void EmitLoadVectorWindow(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    const auto load = [&state](std::uint32_t pointer) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, TypeU32(state), value, pointer);
        return value;
    };
    if (state.meshWindowBuffer) {
        const IrValue* index = inst.Argument(0)->Resolve();
        const auto& slots = state.vectorWindowSlots.at(state.laneHalf);
        const bool direct = index->HasImmediate() && index->ImmediateU32() < slots.size();
        if (direct && !state.meshWindowBufferLoads.contains(&inst)) {
            ctx.Define(inst, load(slots.at(index->ImmediateU32())));
            return;
        }
        const auto value = load(VectorWindowElement(state, ctx.Arg(inst, 0u), index));
        if (direct) state.module.AddFunction(spv::OpStore, slots.at(index->ImmediateU32()), value);
        ctx.Define(inst, value);
        return;
    }
    const auto pointer = DirectWindowElement(ctx, inst);
    if (pointer == 0u && state.vectorWindowSelects) {
        ctx.Define(inst, SelectedWindowLoad(state, ctx.Arg(inst, 0u)));
        return;
    }
    ctx.Define(inst, pointer != 0u ? load(pointer) : AccessNarrowedWindow(state, ctx.Arg(inst, 0u), load));
}

void EmitStoreVectorWindow(SpirvValueEmitContext& ctx, const IrValue& inst) {
    auto& state = ctx.state;
    const auto value = ctx.Arg(inst, 1u);
    const auto store = [&state, value](std::uint32_t pointer) {
        state.module.AddFunction(spv::OpStore, pointer, value);
        return ConstantU32(state, 0u);
    };
    if (state.meshWindowBuffer) {
        const IrValue* index = inst.Argument(0)->Resolve();
        const auto& slots = state.vectorWindowSlots.at(state.laneHalf);
        if (index->HasImmediate() && index->ImmediateU32() < slots.size()) {
            (void)store(slots.at(index->ImmediateU32()));
            if (state.meshWindowBufferStores.contains(&inst)) (void)store(VectorWindowElement(state, ctx.Arg(inst, 0u), index));
            return;
        }
        (void)store(VectorWindowElement(state, ctx.Arg(inst, 0u), index));
        return;
    }
    if (const auto pointer = DirectWindowElement(ctx, inst); pointer != 0u) (void)store(pointer);
    else if (state.vectorWindowSelects) SelectedWindowStore(state, ctx.Arg(inst, 0u), value);
    else (void)AccessNarrowedWindow(state, ctx.Arg(inst, 0u), store);
}

void EmitGetGotoVariable(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitSetGotoVariable(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitGetScc(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitSetScc(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitGetExec(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitSetExec(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitGetExecLo(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitSetExecLo(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitGetExecHi(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitSetExecHi(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitGetVcc(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitSetVcc(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitGetVccLo(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitSetVccLo(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitGetVccHi(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitSetVccHi(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitGetM0(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

void EmitSetM0(SpirvValueEmitContext& ctx, const IrValue& inst) {
    EmitUnreachable(ctx, inst);
}

}