#include "Translation/TranslationContext.hpp"
#include <algorithm>
#include <array>
#include <stdexcept>

namespace ShaderRecompiler {

namespace {

MemoryInfo scalarMemoryInfoFromInstruction(const RdnaInstruction& inst, bool raw) {
    if (inst.family != RdnaInstructionFamily::SMEM) {
        throw std::runtime_error("scalarMemoryInfoFromInstruction requires an SMEM instruction");
    }
    // Raw address loads may take their 64-bit base from VCC; descriptor loads need four SGPRs.
    if (inst.source0.kind != RdnaOperandKind::ScalarRegister && !(raw && inst.source0.kind == RdnaOperandKind::VccLo)) {
        throw std::runtime_error("scalar memory base must be a scalar register");
    }
    MemoryInfo memory;
    memory.kind = raw ? ResourceKind::ScalarAddress : ResourceKind::ScalarBuffer;
    memory.offset = inst.memoryOffset;
    memory.dataDwords = inst.dataDwordCount;
    memory.componentCount = inst.dataDwordCount;
    memory.coherent = inst.glc || inst.dlc;
    if (!raw) {
        memory.resource = inst.source0.reg / 4u;
    }
    return memory;
}

bool scalarAtomicCompares(IrOpcode opcode) {
    switch (opcode) {
    case IrOpcode::AddressAtomicCmpSwap32:
    case IrOpcode::AddressAtomicCmpSwap64:
    case IrOpcode::BufferAtomicCmpSwap32:
    case IrOpcode::BufferAtomicCmpSwap64:
        return true;
    default:
        return false;
    }
}

IrValue& scalarMemoryCandidate(IrBuilder& ir, IrShaderStage stage) {
    if (stage != IrShaderStage::Pixel) return ir.ConstantBool(true);
    IrValue& zero = ir.Constant(0u);
    IrValue& helper = ir.Emit(IrOpcode::GetBuiltin, IrOpcodeType(IrOpcode::GetBuiltin),
                              {&ir.Constant(static_cast<std::uint32_t>(StageInputKind::HelperInvocation)), &zero});
    return ir.IEqual(helper, zero);
}

}

bool TranslationContext::sLoad(const RdnaInstruction& inst, bool raw) {
    MemoryInfo memory = scalarMemoryInfoFromInstruction(inst, raw);
    if (auto& lifted = program.Metadata().liftedOffsets; !raw && !lifted.empty()) {
        const auto found = std::ranges::lower_bound(lifted, inst.programCounter);
        if (found != lifted.end() && *found == inst.programCounter) {
            memory.liftedOffsetSlot = static_cast<std::uint32_t>(found - lifted.begin());
            program.Metadata().liftedOffsetValues[memory.liftedOffsetSlot] = inst.memoryOffset;
        }
    }
    const std::uint32_t baseCode = inst.source0.kind == RdnaOperandKind::VccLo ? 106u : inst.source0.reg;
    IrValue* resource = raw ? getScalarAddressResource(baseCode) : getBufferResource(memory);
    const IrU32 offset = readU32(inst.source1);
    std::array<IrValue*, 16u> loaded{};
    for (std::uint32_t component = 0u; component < memory.dataDwords; ++component) {
        MemoryInfo scalar = memory;
        scalar.offset += component * 4u;
        scalar.dataDwords = 1u;
        scalar.componentIndex = component;
        const MemoryFlags flags = addMemoryInfo(scalar, inst.programCounter);
        if (raw) {
            loaded[component] = &ir.Emit(IrOpcode::LoadAddressU32, IrOpcodeType(IrOpcode::LoadAddressU32), {resource, &offset.Value(), &ir.Constant(0u), &ir.ConstantBool(true)}, flags);
        } else {
            loaded[component] = &ir.Emit(IrOpcode::ReadConstBuffer, IrOpcodeType(IrOpcode::ReadConstBuffer), {resource, &offset.Value()}, flags);
        }
    }
    for (std::uint32_t component = 0u; component < memory.dataDwords; ++component) {
        writeOperand(scalarDestinationOperand(inst.destination, component), loaded[component]);
    }
    return true;
}

bool TranslationContext::sStore(const RdnaInstruction& inst, bool raw) {
    const MemoryInfo memory = scalarMemoryInfoFromInstruction(inst, raw);
    const std::uint32_t baseCode = inst.source0.kind == RdnaOperandKind::VccLo ? 106u : inst.source0.reg;
    IrValue* resource = raw ? getScalarAddressResource(baseCode) : getBufferResource(memory);
    const IrU32 offset = readU32(inst.source1);
    const IrU32 data = readU32(inst.destination);
    IrValue* value = &data.Value();
    IrOpcode opcode;
    if (raw) {
        opcode = memory.dataDwords == 1u ? IrOpcode::StoreAddressU32
               : memory.dataDwords == 2u ? IrOpcode::StoreAddressU32x2
                                        : IrOpcode::StoreAddressU32x4;
    } else {
        opcode = memory.dataDwords == 1u ? IrOpcode::StoreBufferU32
               : memory.dataDwords == 2u ? IrOpcode::StoreBufferU32x2
                                        : IrOpcode::StoreBufferU32x4;
    }
    if (memory.dataDwords != 1u) {
        const IrU32 second = readU32(scalarDestinationOperand(inst.destination, 1u));
        if (memory.dataDwords == 2u) {
            value = &ir.Emit(IrOpcode::CompositeConstructU32x2, IrType::U32x2, {&data.Value(), &second.Value()});
        } else {
            const IrU32 third = readU32(scalarDestinationOperand(inst.destination, 2u));
            const IrU32 fourth = readU32(scalarDestinationOperand(inst.destination, 3u));
            value = &ir.Emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4,
                             {&data.Value(), &second.Value(), &third.Value(), &fourth.Value()});
        }
    }
    IrValue& uniform = ir.ConstantBool(true);
    if (raw) {
        (void)ir.Emit(opcode, IrType::Void, {resource, &offset.Value(), &ir.Constant(0u), value, &uniform},
                      addMemoryInfo(memory, inst.programCounter));
    } else {
        (void)ir.Emit(opcode, IrType::Void,
                      {resource, &ir.Constant(0u), &offset.Value(), &ir.Constant(0u), value, &uniform},
                      addMemoryInfo(memory, inst.programCounter));
    }
    return true;
}

bool TranslationContext::sAtomic(const RdnaInstruction& inst, bool raw, IrOpcode opcode) {
    if (program.Resources().stage == IrShaderStage::TessellationControl) {
        throw std::runtime_error("scalar memory atomics in a hull shader cannot elect one invocation per guest wave");
    }
    const bool wide = IrOpcodeType(opcode) == IrType::U64;
    program.Metadata().scalarMemoryAtomics = true;
    program.Metadata().scalarMemoryAtomics64 |= wide;
    MemoryInfo memory = scalarMemoryInfoFromInstruction(inst, raw);
    memory.dataDwords = wide ? 2u : 1u;
    memory.componentCount = memory.dataDwords;
    const std::uint32_t baseCode = inst.source0.kind == RdnaOperandKind::VccLo ? 106u : inst.source0.reg;
    IrValue* resource = raw ? getScalarAddressResource(baseCode) : getBufferResource(memory);
    const IrU32 offset = readU32(inst.source1);
    IrValue* value = nullptr;
    IrValue* comparator = nullptr;
    if (wide) {
        const IrU32 low = readU32(scalarDestinationOperand(inst.destination, 0u));
        const IrU32 high = readU32(scalarDestinationOperand(inst.destination, 1u));
        value = &ir.ConstructU64(low.Value(), high.Value());
        if (scalarAtomicCompares(opcode)) {
            const IrU32 otherLow = readU32(scalarDestinationOperand(inst.destination, 2u));
            const IrU32 otherHigh = readU32(scalarDestinationOperand(inst.destination, 3u));
            comparator = &ir.ConstructU64(otherLow.Value(), otherHigh.Value());
        }
    } else {
        const IrU32 data = readU32(inst.destination);
        value = &data.Value();
        if (scalarAtomicCompares(opcode)) {
            const IrU32 other = readU32(scalarDestinationOperand(inst.destination, 1u));
            comparator = &other.Value();
        }
    }
    IrValue& candidate = scalarMemoryCandidate(ir, program.Resources().stage);
    const IrU32 lane(ir.Emit(IrOpcode::LaneId, IrType::U32, {}));
    const IrU32 first(ir.Emit(IrOpcode::ReadFirstLane, IrType::U32, {&lane.Value(), &candidate}));
    IrValue& elected = ir.IEqual(lane.Value(), first.Value());
    IrValue& uniform = program.Resources().stage == IrShaderStage::Pixel ? ir.LogicalAnd(candidate, elected) : elected;
    const MemoryFlags flags = addMemoryInfo(memory, inst.programCounter);
    IrValue* result = nullptr;
    if (raw) {
        if (comparator != nullptr) {
            result = &ir.Emit(opcode, IrOpcodeType(opcode), {resource, &offset.Value(), &ir.Constant(0u), value, comparator, &uniform}, flags);
        } else {
            result = &ir.Emit(opcode, IrOpcodeType(opcode), {resource, &offset.Value(), &ir.Constant(0u), value, &uniform}, flags);
        }
    } else {
        if (comparator != nullptr) {
            result = &ir.Emit(opcode, IrOpcodeType(opcode), {resource, &ir.Constant(0u), &offset.Value(), &ir.Constant(0u), value, comparator, &uniform}, flags);
        } else {
            result = &ir.Emit(opcode, IrOpcodeType(opcode), {resource, &ir.Constant(0u), &offset.Value(), &ir.Constant(0u), value, &uniform}, flags);
        }
    }
    if (inst.glc) {
        IrValue& active = candidate;
        if (wide) {
            IrValue& low = ir.CompositeExtract(*result, 0u);
            IrValue& high = ir.CompositeExtract(*result, 1u);
            IrValue& lowBroadcast = ir.Emit(IrOpcode::ReadFirstLane, IrType::U32, {&low, &active});
            IrValue& highBroadcast = ir.Emit(IrOpcode::ReadFirstLane, IrType::U32, {&high, &active});
            writeOperand(inst.destination, &ir.ConstructU64(lowBroadcast, highBroadcast));
        } else {
            IrValue& broadcast = ir.Emit(IrOpcode::ReadFirstLane, IrType::U32, {result, &active});
            writeOperand(inst.destination, &broadcast);
        }
    }
    return true;
}

bool TranslationContext::sScratch(const RdnaInstruction& inst, bool store) {
    const std::uint32_t components = inst.dataDwordCount == 0u ? 1u : inst.dataDwordCount;
    const IrU32 lane(ir.Emit(IrOpcode::LaneId, IrOpcodeType(IrOpcode::LaneId), {}));
    const IrU32 laneBytes(ir.IMul(lane.Value(), ir.Constant(program.Info().scratchDwords * 4u)));
    const std::array<IrU32, 2> base = readU32Pair(inst.source0);
    const IrU32 soffset = readU32(inst.source1);
    const IrU32 scaledLow(ir.ShiftLeftLogical(soffset.Value(), ir.Constant(6u)));
    const IrU32 scaledHigh(ir.ShiftRightLogical(soffset.Value(), ir.Constant(26u)));
    IrValue& baseAdd = ir.Emit(IrOpcode::IAddCarry32, IrType::U32x2, {&base[0].Value(), &scaledLow.Value()});
    const IrU32 sumLow(ir.Emit(IrOpcode::CompositeExtractU32x2, IrType::U32, {&baseAdd, &ir.Constant(0u)}));
    const IrU32 carry(ir.Emit(IrOpcode::CompositeExtractU32x2, IrType::U32, {&baseAdd, &ir.Constant(1u)}));
    const IrU32 sumHigh(ir.IAdd(ir.IAdd(base[1].Value(), carry.Value()), scaledHigh.Value()));
    const IrU32 offset(ir.ISub(sumLow.Value(), laneBytes.Value()));
    IrValue* resource = &ir.Emit(IrOpcode::GetScratchResource, IrOpcodeType(IrOpcode::GetScratchResource), {});
    IrValue& uniform = ir.ConstantBool(true);
    for (std::uint32_t component = 0u; component < components; ++component) {
        MemoryInfo memory{};
        memory.kind = ResourceKind::Scratch;
        memory.offset = inst.memoryOffset + component * 4u;
        memory.dataDwords = 1u;
        memory.componentCount = components;
        memory.componentIndex = component;
        const MemoryFlags flags = addMemoryInfo(memory, inst.programCounter);
        if (store) {
            const IrU32 data = readU32(scalarDestinationOperand(inst.destination, component));
            (void)ir.Emit(IrOpcode::StoreAddressU32, IrOpcodeType(IrOpcode::StoreAddressU32), {resource, &offset.Value(), &sumHigh.Value(), &data.Value(), &uniform}, flags);
            continue;
        }
        IrValue& loaded = ir.Emit(IrOpcode::LoadAddressU32, IrOpcodeType(IrOpcode::LoadAddressU32), {resource, &offset.Value(), &sumHigh.Value(), &uniform}, flags);
        IrValue& value = ir.Emit(IrOpcode::ReadFirstLane, IrType::U32, {&loaded, &uniform});
        writeOperand(scalarDestinationOperand(inst.destination, component), &value);
    }
    return true;
}

bool TranslationContext::sScratchStore(const RdnaInstruction& inst) {
    return sScratch(inst, true);
}

bool TranslationContext::sScratchLoad(const RdnaInstruction& inst) {
    return sScratch(inst, false);
}


void TranslationContext::TranslateCodeTableLoad(const RdnaInstruction& instruction, const ControlFlowGraph::CodeTableLoad& table) {
    if (table.values.empty()) throw std::runtime_error("empty shader code table");
    const IrU32 index = readRawU32(instruction.source1);
    IrU32 low(ir.Constant(static_cast<std::uint32_t>(table.values.back())));
    IrU32 high(ir.Constant(static_cast<std::uint32_t>(table.values.back() >> 32u)));
    for (std::size_t entry = table.values.size() - 1u; entry-- > 0u;) {
        auto& matches = ir.IEqual(index.Value(), ir.Constant(static_cast<std::uint32_t>(entry * instruction.dataDwordCount * 4u)));
        low = IrU32(ir.Select(matches, ir.Constant(static_cast<std::uint32_t>(table.values[entry])), low.Value()));
        if (instruction.dataDwordCount == 2u) high = IrU32(ir.Select(matches, ir.Constant(static_cast<std::uint32_t>(table.values[entry] >> 32u)), high.Value()));
    }
    if (instruction.dataDwordCount == 1u) {
        writeRawU32(instruction.destination, low);
        return;
    }
    writeU32Pair(instruction.destination, {low, high});
}

}
