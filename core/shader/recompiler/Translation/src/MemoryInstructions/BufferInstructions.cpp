#include "Translation/TranslationContext.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include <array>
#include <stdexcept>

namespace ShaderRecompiler {

namespace {

MemoryInfo bufferMemoryInfoFromInstruction(const RdnaInstruction& inst) {
    if (inst.family != RdnaInstructionFamily::MUBUF && inst.family != RdnaInstructionFamily::MTBUF) {
        throw std::runtime_error("bufferMemoryInfoFromInstruction requires a MUBUF or MTBUF instruction");
    }
    if (inst.source1.kind != RdnaOperandKind::ScalarRegister) {
        throw std::runtime_error("buffer resource descriptor must be a scalar register");
    }
    MemoryInfo memory;
    memory.kind = ResourceKind::Buffer;
    memory.resource = inst.source1.reg / 4u;
    memory.offset = inst.memoryOffset;
    memory.dataDwords = inst.dataDwordCount;
    memory.dataBits = inst.dataBits;
    memory.componentCount = inst.dataDwordCount;
    memory.dataFormat = inst.dataFormat;
    memory.numberFormat = inst.numberFormat;
    memory.dataSigned = inst.dataSigned;
    memory.typed = inst.typed;
    memory.formatted = inst.formatted;
    memory.idxen = inst.idxen;
    memory.offen = inst.offen;
    return memory;
}

}

void TranslationContext::bufferLoadToLds(const RdnaInstruction& inst, const MemoryInfo& memory, IrOpcode opcode, IrValue* resource, const BufferAddress& address) {
    if (bufferLdsBytes == 0u) throw std::runtime_error("MUBUF LDS load requires a workgroup LDS allocation");
    RdnaOperand m0{};
    m0.kind = RdnaOperandKind::M0;
    IrValue& base = ir.BitwiseAnd(readU32(m0).Value(), ir.Constant(0xffffu));
    IrValue& lane = ir.Emit(IrOpcode::LaneId, IrType::U32, {});
    IrValue& target = ir.IAdd(ir.IAdd(base, ir.ShiftLeftLogical(lane, ir.Constant(2u))), ir.Constant(inst.memoryOffset));
    IrValue& active = ir.LogicalAnd(ir.GetExec(), ir.ULessThan(target, ir.Constant(bufferLdsBytes)));
    MemoryInfo ldsMemory = memory;
    ldsMemory.ignoresPrevious = true;
    IrValue* previous = &ir.Constant(0u);
    IrValue& loaded = ir.Emit(opcode, IrOpcodeType(opcode), {resource, &address.index.Value(), &address.offset.Value(), &address.soffset.Value(), previous, &active}, addMemoryInfo(ldsMemory, inst.programCounter));
    IrValue& dword = memory.dataBits == 32u ? loaded : widenSubdword(&loaded, memory.dataBits, memory.dataSigned).Value();
    MemoryInfo shared;
    shared.kind = ResourceKind::Lds;
    shared.dataDwords = 1u;
    shared.dataBits = 32u;
    shared.componentCount = 1u;
    IrValue& aligned = ir.BitwiseAnd(target, ir.Constant(~3u));
    (void)ir.Emit(IrOpcode::WriteSharedU32, IrType::Void, {&aligned, &dword, &active}, addMemoryInfo(shared, inst.programCounter));
}

bool TranslationContext::bufferLoad(const RdnaInstruction& inst) {
    if (inst.addr64) return flatLoad(inst);
    MemoryInfo memory = bufferMemoryInfoFromInstruction(inst);
    memory.coherent = inst.glc || inst.dlc;
    memory.ignoresPrevious = bufferLoadsIgnorePrevious;
    IrOpcode opcode;
    switch (memory.dataBits) {
    case 8u:
        opcode = IrOpcode::LoadBufferU8;
        break;
    case 16u:
        opcode = IrOpcode::LoadBufferU16;
        break;
    case 32u:
        switch (memory.dataDwords) {
        case 1u:
            opcode = IrOpcode::LoadBufferU32;
            break;
        case 2u:
            opcode = IrOpcode::LoadBufferU32x2;
            break;
        case 3u:
            opcode = IrOpcode::LoadBufferU32x3;
            break;
        case 4u:
            opcode = IrOpcode::LoadBufferU32x4;
            break;
        default:
            return false;
        }
        break;
    default:
        return false;
    }
    IrValue* resource = getBufferResource(memory);
    const BufferAddress address = readBufferAddress(inst);
    IrValue& exec = ir.GetExec();
    if (inst.lds) {
        bufferLoadToLds(inst, memory, opcode, resource, address);
        return true;
    }
    IrValue* previous = bufferPreviousValue(inst, memory);
    IrValue& loaded = ir.Emit(opcode, IrOpcodeType(opcode), {resource, &address.index.Value(), &address.offset.Value(), &address.soffset.Value(), previous, &exec}, addMemoryInfo(memory, inst.programCounter));
    if (memory.dataBits != 32u) {
        IrU32 widened = widenSubdword(&loaded, memory.dataBits, memory.dataSigned);
        if (!memory.ignoresPrevious && !GcnGuestShaders()) {
            IrValue& type = ir.BitwiseAnd(ir.ShiftRightLogical(*resource->Argument(3u), ir.Constant(30u)), ir.Constant(3u));
            widened = IrU32(ir.Select(ir.UGreaterThan(type, ir.Constant(1u)), *previous, widened.Value()));
        }
        writeOperand(inst.destination, &widened.Value());
    } else if (memory.dataDwords == 1u) {
        writeOperand(inst.destination, &loaded);
    } else {
        for (std::uint32_t component = 0u; component < memory.dataDwords; ++component) {
            writeOperand(offsetOperand(inst.destination, component), &ir.CompositeExtract(loaded, component));
        }
    }
    return true;
}

bool TranslationContext::bufferLoadFormatD16(const RdnaInstruction& inst) {
    MemoryInfo memory = bufferMemoryInfoFromInstruction(inst);
    memory.coherent = inst.glc || inst.dlc;
    memory.d16 = true;
    memory.ignoresPrevious = bufferLoadsIgnorePrevious;
    static constexpr std::array<IrOpcode, 4> opcodes{IrOpcode::LoadBufferU32, IrOpcode::LoadBufferU32x2, IrOpcode::LoadBufferU32x3, IrOpcode::LoadBufferU32x4};
    const std::uint32_t count = memory.dataDwords;
    if (count == 0u || count > opcodes.size()) {
        return false;
    }
    const IrOpcode opcode = opcodes[count - 1u];
    IrValue* resource = getBufferResource(memory);
    const BufferAddress address = readBufferAddress(inst);
    IrValue& exec = ir.GetExec();
    IrValue* previous = bufferPreviousValue(inst, memory);
    IrValue& loaded = ir.Emit(opcode, IrOpcodeType(opcode), {resource, &address.index.Value(), &address.offset.Value(), &address.soffset.Value(), previous, &exec}, addMemoryInfo(memory, inst.programCounter));
    if (count == 1u) {
        writeRawU32(inst.destination, IrU32(loaded));
        return true;
    }
    std::array<IrValue*, 4> halves{};
    for (std::uint32_t component = 0u; component < count; ++component) {
        halves[component] = &ir.CompositeExtract(loaded, component);
    }
    for (std::uint32_t component = 0u; component < count; component += 2u) {
        RdnaOperand target = offsetOperand(inst.destination, component / 2u);
        if (component + 1u == count) {
            target.sdwaSel = 4u;
            writeRawU32(target, IrU32(*halves[component]));
        } else {
            writeRawU32(target, IrU32(ir.BitwiseOr(*halves[component], ir.ShiftLeftLogical(*halves[component + 1u], ir.Constant(16u)))));
        }
    }
    return true;
}

IrValue* TranslationContext::bufferPreviousValue(const RdnaInstruction& inst, const MemoryInfo& memory) {
    const auto previousWord = [&](const RdnaOperand& operand) { return memory.ignoresPrevious ? &ir.Constant(0u) : readOperand(operand, IrType::U32); };
    if (!memory.d16) {
        if (memory.dataDwords <= 1u) return previousWord(inst.destination);
        std::array<IrValue*, 4> previous{};
        for (std::uint32_t component = 0u; component < memory.dataDwords; ++component) {
            previous[component] = previousWord(offsetOperand(inst.destination, component));
        }
        switch (memory.dataDwords) {
        case 2u:
            return &ir.Emit(IrOpcode::CompositeConstructU32x2, IrType::U32x2, {previous[0], previous[1]});
        case 3u:
            return &ir.Emit(IrOpcode::CompositeConstructU32x3, IrType::U32x3, {previous[0], previous[1], previous[2]});
        default:
            return &ir.Emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {previous[0], previous[1], previous[2], previous[3]});
        }
    }
    if (memory.dataDwords <= 1u) return previousWord(inst.destination);
    std::array<IrValue*, 4> halves{};
    for (std::uint32_t half = 0u; half < memory.dataDwords; ++half) {
        IrValue& word = *previousWord(plainOperand(offsetOperand(inst.destination, half / 2u)));
        halves[half] = half % 2u == 0u
            ? &ir.BitwiseAnd(word, ir.Constant(0xffffu))
            : &ir.ShiftRightLogical(word, ir.Constant(16u));
    }
    switch (memory.dataDwords) {
    case 2u:
        return &ir.Emit(IrOpcode::CompositeConstructU32x2, IrType::U32x2, {halves[0], halves[1]});
    case 3u:
        return &ir.Emit(IrOpcode::CompositeConstructU32x3, IrType::U32x3, {halves[0], halves[1], halves[2]});
    default:
        return &ir.Emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {halves[0], halves[1], halves[2], halves[3]});
    }
}

bool TranslationContext::bufferStoreFormatD16(const RdnaInstruction& inst) {
    MemoryInfo memory = bufferMemoryInfoFromInstruction(inst);
    memory.coherent = inst.glc || inst.dlc;
    memory.d16 = true;
    static constexpr std::array<IrOpcode, 4> opcodes{IrOpcode::StoreBufferU32, IrOpcode::StoreBufferU32x2, IrOpcode::StoreBufferU32x3, IrOpcode::StoreBufferU32x4};
    const std::uint32_t count = memory.dataDwords;
    if (count == 0u || count > opcodes.size()) {
        return false;
    }
    IrValue* resource = getBufferResource(memory);
    const BufferAddress address = readBufferAddress(inst);
    const bool high = inst.op == RdnaOpcode::BufferStoreFormatD16HiX;
    std::array<IrValue*, 4> halves{};
    for (std::uint32_t component = 0u; component < count; ++component) {
        const IrU32 word = readRawU32(plainOperand(offsetOperand(inst.destination, component / 2u)));
        const bool upper = high || (component & 1u) != 0u;
        halves[component] = upper ? &ir.ShiftRightLogical(word.Value(), ir.Constant(16u)) : &ir.BitwiseAnd(word.Value(), ir.Constant(0xffffu));
    }
    IrValue* value = halves[0];
    if (count == 2u) {
        value = &ir.Emit(IrOpcode::CompositeConstructU32x2, IrType::U32x2, {halves[0], halves[1]});
    } else if (count == 3u) {
        value = &ir.Emit(IrOpcode::CompositeConstructU32x3, IrType::U32x3, {halves[0], halves[1], halves[2]});
    } else if (count == 4u) {
        value = &ir.Emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {halves[0], halves[1], halves[2], halves[3]});
    }
    IrValue& exec = ir.GetExec();
    (void)ir.Emit(opcodes[count - 1u], IrType::Void, {resource, &address.index.Value(), &address.offset.Value(), &address.soffset.Value(), value, &exec}, addMemoryInfo(memory, inst.programCounter));
    return true;
}

bool TranslationContext::bufferStore(const RdnaInstruction& inst) {
    if (inst.addr64) return flatStore(inst);
    MemoryInfo memory = bufferMemoryInfoFromInstruction(inst);
    memory.coherent = inst.glc || inst.dlc;
    IrValue* resource = getBufferResource(memory);
    const BufferAddress address = readBufferAddress(inst);
    const IrU32 data = readU32(inst.destination);
    IrOpcode opcode;
    IrValue* value;
    switch (memory.dataBits) {
    case 8u:
        opcode = IrOpcode::StoreBufferU8;
        value = narrowSubdword(data, 8u);
        break;
    case 16u:
        opcode = IrOpcode::StoreBufferU16;
        value = narrowSubdword(data, 16u);
        break;
    case 32u:
        switch (memory.dataDwords) {
        case 1u:
            opcode = IrOpcode::StoreBufferU32;
            value = &data.Value();
            break;
        case 2u: {
            opcode = IrOpcode::StoreBufferU32x2;
            const IrU32 second = readU32(offsetOperand(inst.destination, 1u));
            value = &ir.Emit(IrOpcode::CompositeConstructU32x2, IrType::U32x2, {&data.Value(), &second.Value()});
            break;
        }
        case 3u: {
            opcode = IrOpcode::StoreBufferU32x3;
            const IrU32 second = readU32(offsetOperand(inst.destination, 1u));
            const IrU32 third = readU32(offsetOperand(inst.destination, 2u));
            value = &ir.Emit(IrOpcode::CompositeConstructU32x3, IrType::U32x3, {&data.Value(), &second.Value(), &third.Value()});
            break;
        }
        case 4u: {
            opcode = IrOpcode::StoreBufferU32x4;
            const IrU32 second = readU32(offsetOperand(inst.destination, 1u));
            const IrU32 third = readU32(offsetOperand(inst.destination, 2u));
            const IrU32 fourth = readU32(offsetOperand(inst.destination, 3u));
            value = &ir.Emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&data.Value(), &second.Value(), &third.Value(), &fourth.Value()});
            break;
        }
        default:
            return false;
        }
        break;
    default:
        return false;
    }
    IrValue& exec = ir.GetExec();
    (void)ir.Emit(opcode, IrType::Void, {resource, &address.index.Value(), &address.offset.Value(), &address.soffset.Value(), value, &exec}, addMemoryInfo(memory, inst.programCounter));
    return true;
}

bool TranslationContext::bufferAtomic(const RdnaInstruction& inst, IrOpcode opcode) {
    MemoryInfo memory = bufferMemoryInfoFromInstruction(inst);
    memory.flushDenormals = floatAtomicFlush(opcode);
    IrValue* resource = getBufferResource(memory);
    const BufferAddress address = readBufferAddress(inst);
    const MemoryFlags flags = addMemoryInfo(memory, inst.programCounter);
    IrValue& exec = ir.GetExec();
    IrValue* result;
    if (opcode == IrOpcode::BufferAtomicCmpSwap32 || opcode == IrOpcode::BufferAtomicFCmpSwap32) {
        const IrU32 desired = readU32(inst.destination);
        const IrU32 comparator = readU32(offsetOperand(inst.destination, 1u));
        result = &ir.Emit(opcode, IrOpcodeType(opcode), {resource, &address.index.Value(), &address.offset.Value(), &address.soffset.Value(), &desired.Value(), &comparator.Value(), &exec}, flags);
    } else if (opcode == IrOpcode::BufferAtomicCmpSwap64 || opcode == IrOpcode::BufferAtomicFCmpSwap64) {
        const IrU64 desired = readU64(inst.destination);
        const IrU64 comparator = readU64(offsetOperand(inst.destination, 2u));
        result = &ir.Emit(opcode, IrOpcodeType(opcode), {resource, &address.index.Value(), &address.offset.Value(), &address.soffset.Value(), &desired.Value(), &comparator.Value(), &exec}, flags);
    } else if (IrOpcodeType(opcode) == IrType::U64) {
        const IrU64 value = readU64(inst.destination);
        result = &ir.Emit(opcode, IrOpcodeType(opcode), {resource, &address.index.Value(), &address.offset.Value(), &address.soffset.Value(), &value.Value(), &exec}, flags);
    } else {
        const IrU32 value = readU32(inst.destination);
        result = &ir.Emit(opcode, IrOpcodeType(opcode), {resource, &address.index.Value(), &address.offset.Value(), &address.soffset.Value(), &value.Value(), &exec}, flags);
    }
    if (inst.glc) {
        writeOperand(inst.destination, result);
    }
    return true;
}

}