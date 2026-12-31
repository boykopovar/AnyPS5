#include "Translation/TranslationContext.hpp"
#include <array>
#include <stdexcept>

namespace ShaderRecompiler {

namespace {

RdnaOperand makeM0Operand() {
    RdnaOperand operand{};
    operand.kind = RdnaOperandKind::M0;
    return operand;
}

MemoryInfo sharedMemoryInfoFromInstruction(const RdnaInstruction& inst) {
    if (inst.family != RdnaInstructionFamily::DS) {
        throw std::runtime_error("sharedMemoryInfoFromInstruction requires a DS instruction");
    }
    MemoryInfo memory;
    memory.kind = inst.gds ? ResourceKind::Gds : ResourceKind::Lds;
    memory.offset = inst.memoryOffset;
    memory.secondaryOffset = inst.secondaryOffset;
    memory.dataDwords = inst.dataDwordCount;
    memory.dataBits = inst.dataBits;
    memory.componentCount = inst.dataDwordCount;
    memory.dataSigned = inst.dataSigned;
    return memory;
}

}

IrU32 TranslationContext::dsAddress(const RdnaInstruction& inst) {
    const IrU32 address = readU32(inst.source0);
    if (!inst.gds) return address;
    IrValue& base = ir.ShiftRightLogical(readU32(makeM0Operand()).Value(), ir.Constant(16u));
    return IrU32(ir.IAdd(address.Value(), base));
}

bool TranslationContext::dsAtomic(const RdnaInstruction& inst, IrOpcode opcode, bool returnsValue) {
    MemoryInfo memory = sharedMemoryInfoFromInstruction(inst);
    memory.flushDenormals = floatAtomicFlush(opcode);
    memory.flushDenormalResults = opcode == IrOpcode::SharedAtomicFAdd32 && (!floatMode.has_value() || ((floatMode->floatMode >> 5u) & 1u) == 0u);
    const IrU32 address = dsAddress(inst);
    const IrU32 value = readU32(inst.source1);
    IrValue& active = ir.GetExec();
    IrValue& result = ir.Emit(opcode, IrOpcodeType(opcode), {&address.Value(), &value.Value(), &active}, addMemoryInfo(memory, inst.programCounter));
    if (returnsValue) {
        writeOperand(inst.destination, &result);
    }
    return true;
}

bool TranslationContext::dsWrxchg2(const RdnaInstruction& inst) {
    MemoryInfo first = sharedMemoryInfoFromInstruction(inst);
    const std::uint32_t width = first.dataDwords / 2u;
    first.dataDwords = width;
    first.componentCount = width;
    first.orderedWriteExchange = true;
    MemoryInfo second = first;
    second.offset = first.secondaryOffset;
    const IrU32 address = dsAddress(inst);
    const auto data = [&](const RdnaOperand& operand) { return width == 2u ? &readU64(operand).Value() : &readU32(operand).Value(); };
    IrValue* firstValue = data(inst.source1);
    IrValue* secondValue = data(inst.source2);
    IrValue& active = ir.GetExec();
    const IrOpcode opcode = width == 2u ? IrOpcode::SharedAtomicSwap64 : IrOpcode::SharedAtomicSwap32;
    IrValue& firstOld = ir.Emit(opcode, IrOpcodeType(opcode), {&address.Value(), firstValue, &active}, addMemoryInfo(first, inst.programCounter));
    IrValue& secondOld = ir.Emit(opcode, IrOpcodeType(opcode), {&address.Value(), secondValue, &active}, addMemoryInfo(second, inst.programCounter));
    writeOperand(inst.destination, &firstOld);
    writeOperand(offsetOperand(inst.destination, width), &secondOld);
    return true;
}

IrValue* TranslationContext::loadSharedU32(std::uint32_t width, IrU32 address, const MemoryInfo& memory, std::uint32_t pc) {
    IrOpcode opcode;
    switch (width) {
    case 1u:
        opcode = IrOpcode::LoadSharedU32;
        break;
    case 2u:
        opcode = IrOpcode::LoadSharedU32x2;
        break;
    case 3u:
        opcode = IrOpcode::LoadSharedU32x3;
        break;
    case 4u:
        opcode = IrOpcode::LoadSharedU32x4;
        break;
    default:
        throw std::runtime_error("loadSharedU32 does not support the requested width");
    }
    IrValue& active = ir.GetExec();
    return &ir.Emit(opcode, IrOpcodeType(opcode), {&address.Value(), &active}, addMemoryInfo(memory, pc));
}

IrValue* TranslationContext::extractSharedU32(IrValue* value, std::uint32_t width, std::uint32_t index) {
    if (width == 1u) {
        return value;
    }
    return &ir.CompositeExtract(*value, index);
}

void TranslationContext::writeSharedU32(std::uint32_t width, IrU32 address, const std::array<IrValue*, 4>& values, const MemoryInfo& memory, std::uint32_t pc) {
    IrValue& active = ir.GetExec();
    switch (width) {
    case 1u:
        (void)ir.Emit(IrOpcode::WriteSharedU32, IrType::Void, {&address.Value(), values[0], &active}, addMemoryInfo(memory, pc));
        break;
    case 2u:
        (void)ir.Emit(IrOpcode::WriteSharedU32x2, IrType::Void, {&address.Value(), values[0], values[1], &active}, addMemoryInfo(memory, pc));
        break;
    case 3u:
        (void)ir.Emit(IrOpcode::WriteSharedU32x3, IrType::Void, {&address.Value(), values[0], values[1], values[2], &active}, addMemoryInfo(memory, pc));
        break;
    case 4u:
        (void)ir.Emit(IrOpcode::WriteSharedU32x4, IrType::Void, {&address.Value(), values[0], values[1], values[2], values[3], &active}, addMemoryInfo(memory, pc));
        break;
    default:
        throw std::runtime_error("writeSharedU32 does not support the requested width");
    }
}

bool TranslationContext::dsRead(const RdnaInstruction& inst) {
    const MemoryInfo memory = sharedMemoryInfoFromInstruction(inst);
    const IrU32 address = dsAddress(inst);
    if (memory.dataBits == 32u) {
        const std::uint32_t width = memory.dataDwords;
        IrValue* loaded = loadSharedU32(width, address, memory, inst.programCounter);
        for (std::uint32_t index = 0u; index < width; ++index) {
            writeOperand(offsetOperand(inst.destination, index), extractSharedU32(loaded, width, index));
        }
        return true;
    }
    const IrOpcode opcode = memory.dataBits == 8u ? IrOpcode::LoadSharedU8 : IrOpcode::LoadSharedU16;
    IrValue& active = ir.GetExec();
    IrValue& loaded = ir.Emit(opcode, IrOpcodeType(opcode), {&address.Value(), &active}, addMemoryInfo(memory, inst.programCounter));
    writeOperand(inst.destination, &widenSubdword(&loaded, memory.dataBits, memory.dataSigned).Value());
    return true;
}

bool TranslationContext::dsRead2(const RdnaInstruction& inst) {
    const MemoryInfo memory = sharedMemoryInfoFromInstruction(inst);
    const std::uint32_t width = memory.dataDwords / 2u;
    const IrU32 address = dsAddress(inst);
    MemoryInfo first = memory;
    first.dataDwords = width;
    first.componentCount = width;
    IrValue* firstValue = loadSharedU32(width, address, first, inst.programCounter);
    IrValue* secondValue = firstValue;
    if (memory.secondaryOffset != memory.offset) {
        MemoryInfo second = first;
        second.offset = memory.secondaryOffset;
        secondValue = loadSharedU32(width, address, second, inst.programCounter);
    }
    for (std::uint32_t index = 0u; index < width; ++index) {
        writeOperand(offsetOperand(inst.destination, index), extractSharedU32(firstValue, width, index));
        writeOperand(offsetOperand(inst.destination, width + index), extractSharedU32(secondValue, width, index));
    }
    return true;
}

bool TranslationContext::dsWrite(const RdnaInstruction& inst) {
    const MemoryInfo memory = sharedMemoryInfoFromInstruction(inst);
    const std::uint32_t width = memory.dataDwords;
    std::array<IrValue*, 4> values{};
    for (std::uint32_t index = 0u; index < width; ++index) {
        values[index] = &readU32(offsetOperand(inst.source1, index)).Value();
    }
    const IrU32 address = dsAddress(inst);
    if (memory.dataBits == 32u) {
        writeSharedU32(width, address, values, memory, inst.programCounter);
        return true;
    }
    const IrOpcode opcode = memory.dataBits == 8u ? IrOpcode::WriteSharedU8 : IrOpcode::WriteSharedU16;
    IrValue* narrowed = narrowSubdword(IrU32(*values[0]), memory.dataBits);
    IrValue& active = ir.GetExec();
    (void)ir.Emit(opcode, IrType::Void, {&address.Value(), narrowed, &active}, addMemoryInfo(memory, inst.programCounter));
    return true;
}

bool TranslationContext::dsWrite2(const RdnaInstruction& inst) {
    const MemoryInfo memory = sharedMemoryInfoFromInstruction(inst);
    const std::uint32_t width = memory.dataDwords / 2u;
    const IrU32 address = dsAddress(inst);
    std::array<IrValue*, 4> firstValues{};
    std::array<IrValue*, 4> secondValues{};
    for (std::uint32_t index = 0u; index < width; ++index) {
        firstValues[index] = &readU32(offsetOperand(inst.source1, index)).Value();
        secondValues[index] = &readU32(offsetOperand(inst.source2, index)).Value();
    }
    MemoryInfo target = memory;
    target.dataDwords = width;
    target.componentCount = width;
    if (memory.secondaryOffset != memory.offset) writeSharedU32(width, address, firstValues, target, inst.programCounter);
    target.offset = memory.secondaryOffset;
    writeSharedU32(width, address, secondValues, target, inst.programCounter);
    return true;
}

bool TranslationContext::dsSrc2(const RdnaInstruction& inst, IrOpcode opcode) {
    if (inst.gds) {
        throw std::runtime_error("GDS src2 operations are not supported");
    }
    const MemoryInfo memory = sharedMemoryInfoFromInstruction(inst);
    const IrU32 rawAddress = readU32(inst.source0);
    const std::uint32_t alignment = memory.dataDwords * 4u - 1u;
    const IrU32 address = inst.offsetFromAddress ? IrU32(ir.BitwiseAnd(rawAddress.Value(), ir.Constant(0xffffu))) : rawAddress;
    const std::uint32_t validMask = inst.offsetFromAddress ? (0x30000u | alignment) : alignment;
    IrValue& active = ir.LogicalAnd(ir.GetExec(), ir.IEqual(ir.BitwiseAnd(rawAddress.Value(), ir.Constant(validMask)), ir.Constant(0u)));
    IrU32 sourceAddress = address;
    MemoryInfo source = memory;
    if (inst.offsetFromAddress) {
        IrValue& hasHigh = ir.UGreaterThan(rawAddress.Value(), ir.Constant(0xffffu));
        IrValue& extra = ir.BitwiseOr(ir.ShiftRightLogical(ir.BitwiseAnd(rawAddress.Value(), ir.Constant(0xfff00000u)), ir.Constant(15u)), ir.Constant(8u));
        sourceAddress = IrU32(ir.IAdd(address.Value(), ir.Select(hasHigh, extra, ir.Constant(0u))));
        source.offset = 0u;
    } else {
        source.offset = memory.secondaryOffset;
    }
    source.secondaryOffset = 0u;
    IrValue* value = loadSharedU32(1u, sourceAddress, source, inst.programCounter);
    MemoryInfo target = memory;
    target.secondaryOffset = 0u;
    target.flushDenormals = floatAtomicFlush(opcode);
    target.flushDenormalResults = opcode == IrOpcode::SharedAtomicFAdd32 && (!floatMode.has_value() || ((floatMode->floatMode >> 5u) & 1u) == 0u);
    (void)ir.Emit(opcode, IrOpcodeType(opcode), {&address.Value(), value, &active}, addMemoryInfo(target, inst.programCounter));
    return true;
}

bool TranslationContext::dsSrc264(const RdnaInstruction& inst, IrOpcode opcode) {
    if (inst.gds) {
        throw std::runtime_error("GDS src2 operations are not supported");
    }
    const MemoryInfo memory = sharedMemoryInfoFromInstruction(inst);
    const IrU32 address = readU32(inst.source0);
    const IrU32 sourceAddress(ir.BitwiseAnd(ir.IAdd(address.Value(), ir.Constant(memory.secondaryOffset)), ir.Constant(0xfffffff8u)));
    MemoryInfo source = memory;
    source.offset = 0u;
    source.secondaryOffset = 0u;
    IrValue* loaded = loadSharedU32(2u, sourceAddress, source, inst.programCounter);
    IrValue& low = ir.CompositeExtract(*loaded, 0u);
    IrValue& high = ir.CompositeExtract(*loaded, 1u);
    MemoryInfo target = memory;
    target.secondaryOffset = 0u;
    target.flushDenormals = floatAtomicFlush(opcode);
    IrValue& active = ir.GetExec();
    if (opcode == IrOpcode::WriteSharedU32x2) {
        (void)ir.Emit(opcode, IrType::Void, {&address.Value(), &low, &high, &active}, addMemoryInfo(target, inst.programCounter));
        return true;
    }
    IrValue& value = ir.ConstructU64(low, high);
    (void)ir.Emit(opcode, IrOpcodeType(opcode), {&address.Value(), &value, &active}, addMemoryInfo(target, inst.programCounter));
    return true;
}

bool TranslationContext::dsAtomic2(const RdnaInstruction& inst, IrOpcode opcode, bool returnsValue) {
    MemoryInfo memory = sharedMemoryInfoFromInstruction(inst);
    memory.flushDenormals = floatAtomicFlush(opcode);
    const IrU32 address = dsAddress(inst);
    const IrU32 data0 = readU32(inst.source1);
    const IrU32 data1 = readU32(inst.source2);
    IrValue& active = ir.GetExec();
    IrValue* old;
    if (opcode == IrOpcode::SharedAtomicMskor32) {
        old = &ir.Emit(opcode, IrOpcodeType(opcode), {&address.Value(), &data0.Value(), &data1.Value(), &active, &active}, addMemoryInfo(memory, inst.programCounter));
    } else {
        old = &ir.Emit(opcode, IrOpcodeType(opcode), {&address.Value(), &data0.Value(), &data1.Value(), &active}, addMemoryInfo(memory, inst.programCounter));
    }
    if (returnsValue) writeOperand(inst.destination, old);
    return true;
}

bool TranslationContext::dsAtomic64(const RdnaInstruction& inst, IrOpcode opcode, bool returnsValue) {
    if (inst.gds && (opcode == IrOpcode::SharedAtomicFMin64 || opcode == IrOpcode::SharedAtomicFMax64 || opcode == IrOpcode::SharedAtomicCmpstF64)) {
        throw std::runtime_error("64-bit floating-point GDS atomics are not supported");
    }
    MemoryInfo memory = sharedMemoryInfoFromInstruction(inst);
    memory.flushDenormals = floatAtomicFlush(opcode);
    const IrU32 address = dsAddress(inst);
    const IrU64 data0 = readU64(inst.source1);
    IrValue& active = ir.GetExec();
    IrValue* old;
    if (IrOpcodeOperandCount(opcode) == 4u) {
        const IrU64 data1 = readU64(inst.source2);
        old = &ir.Emit(opcode, IrOpcodeType(opcode), {&address.Value(), &data0.Value(), &data1.Value(), &active}, addMemoryInfo(memory, inst.programCounter));
    } else {
        old = &ir.Emit(opcode, IrOpcodeType(opcode), {&address.Value(), &data0.Value(), &active}, addMemoryInfo(memory, inst.programCounter));
    }
    if (returnsValue) writeOperand(inst.destination, old);
    return true;
}

bool TranslationContext::dsCondxchg32(const RdnaInstruction& inst) {
    MemoryInfo memory = sharedMemoryInfoFromInstruction(inst);
    memory.dataDwords = 1u;
    memory.componentCount = 1u;
    memory.orderedConditionalExchange = true;
    const auto data = readU32Pair(inst.source1);
    const IrU32 address = dsAddress(inst);
    IrValue& active = ir.GetExec();
    std::array<IrValue*, 2> enabled{};
    std::array<IrValue*, 2> mask{};
    std::array<IrValue*, 2> value{};
    for (std::uint32_t index = 0u; index < 2u; ++index) {
        enabled[index] = &ir.UGreaterThan(data[index].Value(), ir.Constant(0x7fffffffu));
        mask[index] = &ir.Select(*enabled[index], ir.Constant(0xffffffffu), ir.Constant(0u));
        value[index] = &ir.Select(*enabled[index], ir.BitwiseAnd(data[index].Value(), ir.Constant(0x7fffffffu)), ir.Constant(0u));
    }
    IrValue& anyEnabled = ir.LogicalOr(*enabled[0], *enabled[1]);
    std::array<IrValue*, 2> old{};
    for (std::uint32_t index = 0u; index < 2u; ++index) {
        memory.offset = inst.memoryOffset + index * 4u;
        old[index] = &ir.Emit(IrOpcode::SharedAtomicMskor32, IrType::U32, {&address.Value(), mask[index], value[index], &anyEnabled, &active}, addMemoryInfo(memory, inst.programCounter));
    }
    writeOperand(inst.destination, old[0]);
    writeOperand(offsetOperand(inst.destination, 1u), old[1]);
    return true;
}

bool TranslationContext::dsAppendConsume(const RdnaInstruction& inst, IrOpcode opcode) {
    const MemoryInfo memory = sharedMemoryInfoFromInstruction(inst);
    const IrU32 address = readU32(makeM0Operand());
    IrValue& active = ir.GetExec();
    IrValue& activeLo = ir.GetExecLo();
    IrValue& activeHi = ir.GetExecHi();
    IrValue& result = ir.Emit(opcode, IrOpcodeType(opcode), {&address.Value(), &active, &activeLo, &activeHi}, addMemoryInfo(memory, inst.programCounter));
    writeOperand(inst.destination, &result);
    return true;
}

bool TranslationContext::dsOrderedCount(const RdnaInstruction& inst) {
    const std::uint32_t flags = (inst.memoryOffset >> 8u) & 0xffu;
    const auto location = "ds_ordered_count at pc " + std::to_string(inst.programCounter);
    if (!inst.gds) throw std::runtime_error(location + " without GDS is not modeled");
    if (((flags >> 6u) & 3u) != 0u) throw std::runtime_error(location + ": counting more than one dword is not modeled");
    MemoryInfo memory = sharedMemoryInfoFromInstruction(inst);
    memory.offset = inst.memoryOffset & 0xffu;
    IrValue& address = ir.Constant(0u);
    const IrU32 amount = readU32(inst.source0);
    IrValue& active = ir.GetExec();
    IrValue& activeLo = ir.GetExecLo();
    IrValue& activeHi = ir.GetExecHi();
    const auto opcode = (flags & 0x10u) != 0u ? IrOpcode::DataOrderedSwap : IrOpcode::DataOrderedCount;
    IrValue& result = ir.Emit(opcode, IrOpcodeType(opcode), {&address, &active, &activeLo, &activeHi, &amount.Value(), &ir.Constant(flags)}, addMemoryInfo(memory, inst.programCounter));
    writeOperand(inst.destination, &result);
    return true;
}

bool TranslationContext::dsAddtid(const RdnaInstruction& inst, bool write) {
    const MemoryInfo memory = sharedMemoryInfoFromInstruction(inst);
    IrValue& base = ir.BitwiseAnd(readU32(makeM0Operand()).Value(), ir.Constant(0xffffu));
    IrValue& lane = ir.Emit(IrOpcode::LaneId, IrOpcodeType(IrOpcode::LaneId), {});
    IrValue& address = ir.IAdd(base, ir.ShiftLeftLogical(lane, ir.Constant(2u)));
    IrValue& active = ir.GetExec();
    if (write) {
        const IrU32 value = readU32(inst.source1);
        (void)ir.Emit(IrOpcode::WriteSharedU32, IrType::Void, {&address, &value.Value(), &active}, addMemoryInfo(memory, inst.programCounter));
        return true;
    }
    IrValue& loaded = ir.Emit(IrOpcode::LoadSharedU32, IrOpcodeType(IrOpcode::LoadSharedU32), {&address, &active}, addMemoryInfo(memory, inst.programCounter));
    writeOperand(inst.destination, &loaded);
    return true;
}

bool TranslationContext::dsSwizzleB32(const RdnaInstruction& inst) {
    const IrU32 value = readU32(inst.source0);
    IrValue& pattern = ir.Constant(inst.memoryOffset & 0xffffu);
    IrValue& active = ir.GetExec();
    IrValue& result = ir.Emit(IrOpcode::SwizzleU32, IrOpcodeType(IrOpcode::SwizzleU32), {&value.Value(), &pattern, &active});
    writeOperand(inst.destination, &result);
    return true;
}

bool TranslationContext::dsBpermuteB32(const RdnaInstruction& inst) {
    const IrU32 index = readU32(inst.source0);
    IrValue& address = ir.IAdd(index.Value(), ir.Constant(inst.memoryOffset));
    const IrU32 value = readU32(inst.source1);
    IrValue& active = ir.GetExec();
    IrValue& result = ir.Emit(IrOpcode::BpermuteU32, IrOpcodeType(IrOpcode::BpermuteU32), {&value.Value(), &address, &active});
    writeOperand(inst.destination, &result);
    return true;
}

bool TranslationContext::dsPermuteB32(const RdnaInstruction& inst) {
    const IrU32 index = readU32(inst.source0);
    IrValue& address = ir.IAdd(index.Value(), ir.Constant(inst.memoryOffset));
    const IrU32 value = readU32(inst.source1);
    IrValue& active = ir.GetExec();
    IrValue& result = ir.Emit(IrOpcode::PermuteU32, IrOpcodeType(IrOpcode::PermuteU32), {&value.Value(), &address, &active});
    writeOperand(inst.destination, &result);
    return true;
}

}