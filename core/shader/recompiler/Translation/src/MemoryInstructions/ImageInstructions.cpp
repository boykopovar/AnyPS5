#include "Translation/TranslationContext.hpp"
#include "Recompiler.hpp"
#include <array>
#include <stdexcept>

namespace ShaderRecompiler {

namespace {

MemoryInfo imageMemoryInfoFromInstruction(const RdnaInstruction& inst) {
    if (inst.family != RdnaInstructionFamily::MIMG) {
        throw std::runtime_error("imageMemoryInfoFromInstruction requires a MIMG instruction");
    }
    if (inst.destination.kind != RdnaOperandKind::VectorRegister) {
        throw std::runtime_error("image data operand must be a vector register");
    }
    if (inst.source0.kind != RdnaOperandKind::VectorRegister) {
        throw std::runtime_error("image address operand must be a vector register");
    }
    if (inst.source1.kind != RdnaOperandKind::ScalarRegister) {
        throw std::runtime_error("image resource descriptor must be a scalar register");
    }
    if (inst.source2.kind != RdnaOperandKind::ScalarRegister) {
        throw std::runtime_error("image sampler descriptor must be a scalar register");
    }
    MemoryInfo memory;
    memory.kind = ResourceKind::Image;
    memory.resource = inst.source1.reg / 4u;
    memory.sampler = inst.source2.reg / 4u;
    memory.dmask = inst.imageDmask;
    memory.dataDwords = inst.dataDwordCount;
    memory.dataBits = inst.dataBits;
    memory.componentCount = inst.dataComponents;
    memory.imageSampleFlags = inst.imageSampleFlags;
    memory.imageDimension = inst.imageDimension;
    memory.imageAddressComponents = inst.imageAddressComponents;
    memory.imageHasMip = inst.op == RdnaOpcode::ImageLoadMip || inst.op == RdnaOpcode::ImageStoreMip || inst.op == RdnaOpcode::ImageLoadMipPck || inst.op == RdnaOpcode::ImageLoadMipPckSgn || inst.op == RdnaOpcode::ImageStoreMipPck;
    memory.imagePacked = inst.op == RdnaOpcode::ImageLoadPck || inst.op == RdnaOpcode::ImageLoadPckSgn || inst.op == RdnaOpcode::ImageLoadMipPck || inst.op == RdnaOpcode::ImageLoadMipPckSgn || inst.op == RdnaOpcode::ImageStorePck || inst.op == RdnaOpcode::ImageStoreMipPck || inst.op == RdnaOpcode::ImageGather4hPck || inst.op == RdnaOpcode::ImageGather8hPck;
    memory.dataSigned = inst.op == RdnaOpcode::ImageLoadPckSgn || inst.op == RdnaOpcode::ImageLoadMipPckSgn;
    memory.imageR128 = inst.imageR128;
    return memory;
}

IrOpcode imageAtomic64Opcode(IrOpcode opcode) {
    switch (opcode) {
    case IrOpcode::ImageAtomicSwap32: return IrOpcode::ImageAtomicSwap64;
    case IrOpcode::ImageAtomicIAdd32: return IrOpcode::ImageAtomicIAdd64;
    case IrOpcode::ImageAtomicISub32: return IrOpcode::ImageAtomicISub64;
    case IrOpcode::ImageAtomicUMin32: return IrOpcode::ImageAtomicUMin64;
    case IrOpcode::ImageAtomicUMax32: return IrOpcode::ImageAtomicUMax64;
    case IrOpcode::ImageAtomicSMin32: return IrOpcode::ImageAtomicSMin64;
    case IrOpcode::ImageAtomicSMax32: return IrOpcode::ImageAtomicSMax64;
    case IrOpcode::ImageAtomicAnd32: return IrOpcode::ImageAtomicAnd64;
    case IrOpcode::ImageAtomicOr32: return IrOpcode::ImageAtomicOr64;
    case IrOpcode::ImageAtomicXor32: return IrOpcode::ImageAtomicXor64;
    case IrOpcode::ImageAtomicInc32: return IrOpcode::ImageAtomicInc64;
    case IrOpcode::ImageAtomicDec32: return IrOpcode::ImageAtomicDec64;
    case IrOpcode::ImageAtomicCmpSwap32: return IrOpcode::ImageAtomicCmpSwap64;
    default: throw std::runtime_error("64-bit " + std::string(IrOpcodeName(opcode)) + " is not implemented");
    }
}

}

bool TranslationContext::imageBvhIntersectRay(const RdnaInstruction& inst) {
    if (RayTracingStrict()) {
        throw std::runtime_error("ray tracing is not implemented");
    }
    if (RayTracingMiss()) {
        IrValue& miss = ir.Constant(0xffffffffu);
        for (std::uint32_t i = 0u; i < inst.dataDwordCount; ++i) {
            writeOperand(offsetOperand(inst.destination, i), &miss);
        }
        return true;
    }
    if (inst.dataDwordCount != 4u || inst.imageD16) {
        throw std::runtime_error("image_bvh_intersect_ray returns four dwords");
    }
    MemoryInfo memory;
    memory.kind = ResourceKind::Global;
    memory.dataDwords = 4u;
    memory.imageSampleFlags = inst.imageA16 ? RdnaImageSampleFlagA16 : 0u;
    memory.addressIsFull = inst.op == RdnaOpcode::ImageBvh64IntersectRay;
    IrValue* descriptor = constructU32x4(inst.source1, 4u);
    IrValue* address = makeImageAddress(inst, inst.source0);
    IrValue& result = ir.Emit(IrOpcode::ImageBvhIntersectRay, IrOpcodeType(IrOpcode::ImageBvhIntersectRay), {descriptor, address, &ir.GetExec()}, addMemoryInfo(memory, inst.programCounter));
    for (std::uint32_t i = 0u; i < 4u; ++i) {
        writeOperand(offsetOperand(inst.destination, i), &ir.CompositeExtract(result, i));
    }
    return true;
}

bool TranslationContext::imageAtomic(const RdnaInstruction& inst, IrOpcode opcode) {
    if (inst.dataBits == 64u) {
        opcode = imageAtomic64Opcode(opcode);
    }
    MemoryInfo memory = imageMemoryInfoFromInstruction(inst);
    memory.flushDenormals = floatAtomicFlush(opcode);
    IrValue* resource = getImageResource(memory);
    IrValue* address = makeImageAddress(inst, inst.source0);
    const MemoryFlags flags = addMemoryInfo(memory, inst.programCounter);
    IrValue& exec = ir.GetExec();
    IrValue* result;
    if (opcode == IrOpcode::ImageAtomicCmpSwap64) {
        const IrU64 value = readU64(inst.destination);
        const IrU64 comparator = readU64(offsetOperand(inst.destination, 2u));
        result = &ir.Emit(opcode, IrOpcodeType(opcode), {resource, address, &value.Value(), &comparator.Value(), &exec}, flags);
    } else if (IsImageAtomic64Opcode(opcode)) {
        const IrU64 value = readU64(inst.destination);
        result = &ir.Emit(opcode, IrOpcodeType(opcode), {resource, address, &value.Value(), &exec}, flags);
    } else if (opcode == IrOpcode::ImageAtomicCmpSwap32 || opcode == IrOpcode::ImageAtomicFCmpSwap32) {
        const IrU32 value = readU32(inst.destination);
        const IrU32 comparator = readU32(offsetOperand(inst.destination, 1u));
        result = &ir.Emit(opcode, IrOpcodeType(opcode), {resource, address, &value.Value(), &comparator.Value(), &exec}, flags);
    } else {
        const IrU32 value = readU32(inst.destination);
        result = &ir.Emit(opcode, IrOpcodeType(opcode), {resource, address, &value.Value(), &exec}, flags);
    }
    if (inst.glc) {
        writeOperand(inst.destination, result);
    }
    return true;
}

bool TranslationContext::imageGetResinfo(const RdnaInstruction& inst) {
    const MemoryInfo memory = imageMemoryInfoFromInstruction(inst);
    IrValue* resource = getImageResource(memory);
    IrValue* address = makeImageAddress(inst, inst.source0);
    IrValue& result = ir.Emit(IrOpcode::ImageQueryDimensions, IrOpcodeType(IrOpcode::ImageQueryDimensions), {resource, address, &ir.GetExec()}, addMemoryInfo(memory, inst.programCounter));
    writeImageComponents(inst.destination, &result, memory, 4u);
    return true;
}

bool TranslationContext::imageGetLod(const RdnaInstruction& inst) {
    const MemoryInfo memory = imageMemoryInfoFromInstruction(inst);
    IrValue* resource = getImageResource(memory);
    IrValue* sampler = getSamplerResource(memory);
    IrValue* address = makeImageAddress(inst, inst.source0);
    IrValue& result = ir.Emit(IrOpcode::ImageQueryLod, IrOpcodeType(IrOpcode::ImageQueryLod), {resource, sampler, address, &ir.GetExec()}, addMemoryInfo(memory, inst.programCounter));
    writeImageComponents(inst.destination, &result, memory, 2u);
    return true;
}

bool TranslationContext::imageBy(const RdnaInstruction& inst) {
    const auto id = inst.imageOpcodeId;
    const bool packed = id >= 0x70u;
    const bool store = packed ? id >= 0x76u : (id & 0x10u) != 0u;
    MemoryInfo memory = imageMemoryInfoFromInstruction(inst);
    memory.imageHasMip = packed ? id == 0x73u || id == 0x74u || id == 0x79u || id == 0x7au : (id & 8u) != 0u;
    memory.imagePacked = packed;
    memory.imageByElements = packed ? (id == 0x71u || id == 0x74u || id == 0x77u || id == 0x7au ? 4u : 2u) : (id & 1u) != 0u ? 4u : 2u;
    const bool covered = packed ? store || memory.dmask == 1u : memory.dmask == 15u || (memory.dmask == 3u && memory.imageByElements == 2u);
    if (!covered) {
        if (store) return true;
        for (std::uint32_t index = 0u; index < memory.dataDwords; ++index) writeOperand(offsetOperand(inst.destination, index), &ir.Constant(0u));
        return true;
    }
    IrValue* resource = getImageResource(memory);
    IrValue* address = makeImageAddress(inst, inst.source0);
    IrValue& exec = ir.GetExec();
    if (store) {
        IrValue* data = constructU32x4(inst.destination, memory.dataDwords);
        (void)ir.Emit(IrOpcode::ImageWrite, IrOpcodeType(IrOpcode::ImageWrite), {resource, address, data, &exec}, addMemoryInfo(memory, inst.programCounter));
        return true;
    }
    IrValue* zero = &ir.Constant(0u);
    IrValue& empty = ir.Emit(IrOpcode::CompositeConstructU32x4, IrOpcodeType(IrOpcode::CompositeConstructU32x4), {zero, zero, zero, zero});
    IrValue& result = ir.Emit(IrOpcode::ImageRead, IrOpcodeType(IrOpcode::ImageRead), {resource, address, &empty, &exec}, addMemoryInfo(memory, inst.programCounter));
    writeImageComponents(inst.destination, &result, memory, 4u);
    return true;
}

bool TranslationContext::imageLoad(const RdnaInstruction& inst) {
    const MemoryInfo memory = imageMemoryInfoFromInstruction(inst);
    IrValue* resource = getImageResource(memory);
    IrValue* address = makeImageAddress(inst, inst.source0);
    std::array<IrValue*, 4> previous{&ir.Constant(0u), &ir.Constant(0u), &ir.Constant(0u), &ir.Constant(0u)};
    if (!memory.imagePacked && memory.imageByElements == 0u) {
        if (memory.dataBits == 16u) {
            for (std::uint32_t index = 0; index < memory.dataDwords && index < 4u; ++index) {
                previous[index] = &readRawU32(offsetOperand(inst.destination, index)).Value();
            }
        } else {
            const std::uint32_t mask = memory.dmask != 0u ? memory.dmask : 1u;
            std::uint32_t dstIndex = 0;
            for (std::uint32_t component = 0; component < 4u; ++component) {
                if (((mask >> component) & 1u) != 0u) {
                    previous[component] = &readRawU32(offsetOperand(inst.destination, dstIndex++)).Value();
                }
            }
        }
    }
    IrValue& old = ir.Emit(IrOpcode::CompositeConstructU32x4, IrOpcodeType(IrOpcode::CompositeConstructU32x4), {previous[0], previous[1], previous[2], previous[3]});
    IrValue& exec = ir.GetExec();
    IrValue& result = ir.Emit(IrOpcode::ImageRead, IrOpcodeType(IrOpcode::ImageRead), {resource, address, &old, &exec}, addMemoryInfo(memory, inst.programCounter));
    writeImageComponents(inst.destination, &result, memory, 4u);
    return true;
}

bool TranslationContext::imageMsaaLoad(const RdnaInstruction& inst) {
    MemoryInfo memory = imageMemoryInfoFromInstruction(inst);
    memory.dmask = 1u;
    memory.dataDwords = 1u;
    memory.componentCount = 1u;
    IrValue* resource = getImageResource(memory);
    IrValue& exec = ir.GetExec();
    std::array<IrValue*, 4> data{};
    std::uint32_t count = 0u;
    for (std::uint32_t fragment = 0u; fragment < 4u; ++fragment) {
        if (((inst.imageDmask >> fragment) & 1u) == 0u) {
            continue;
        }
        IrValue* address = makeImageAddress(inst, inst.source0, fragment);
        IrValue* zero = &ir.Constant(0u);
        IrValue& empty = ir.Emit(IrOpcode::CompositeConstructU32x4, IrOpcodeType(IrOpcode::CompositeConstructU32x4), {zero, zero, zero, zero});
        IrValue& result = ir.Emit(IrOpcode::ImageRead, IrOpcodeType(IrOpcode::ImageRead), {resource, address, &empty, &exec}, addMemoryInfo(memory, inst.programCounter));
        IrValue& value = ir.CompositeExtract(result, 0u);
        if (!inst.imageD16) {
            data[count] = &value;
        } else if (count % 2u == 0u) {
            data[count / 2u] = &value;
        } else {
            data[count / 2u] = &ir.BitwiseOr(*data[count / 2u], ir.ShiftLeftLogical(value, ir.Constant(16u)));
        }
        ++count;
    }
    if (inst.imageD16 && count % 2u != 0u) {
        IrValue& previous = readRawU32(offsetOperand(inst.destination, count / 2u)).Value();
        data[count / 2u] = &ir.BitwiseOr(*data[count / 2u], ir.BitwiseAnd(previous, ir.Constant(0xffff0000u)));
    }
    for (std::uint32_t index = 0u; index < inst.dataDwordCount; ++index) {
        writeOperand(offsetOperand(inst.destination, index), data[index]);
    }
    return true;
}

bool TranslationContext::imageStore(const RdnaInstruction& inst) {
    const MemoryInfo memory = imageMemoryInfoFromInstruction(inst);
    IrValue* resource = getImageResource(memory);
    IrValue* address = makeImageAddress(inst, inst.source0);
    IrValue* data = constructU32x4(inst.destination, memory.dataDwords);
    if (const DebugProbe probe = DebugProbeConfig(); probe.enabled) {
        RdnaOperand probeReg{};
        probeReg.kind = RdnaOperandKind::VectorRegister;
        probeReg.reg = 255u;
        IrValue& probed = ir.ShiftRightLogical(readRawU32(probeReg).Value(), ir.Constant(probe.shift));
        IrValue& zero = ir.Constant(0u);
        data = &ir.Emit(IrOpcode::CompositeConstructU32x4, IrOpcodeType(IrOpcode::CompositeConstructU32x4), {&probed, &zero, &zero, &zero});
    }
    IrValue& exec = ir.GetExec();
    (void)ir.Emit(IrOpcode::ImageWrite, IrOpcodeType(IrOpcode::ImageWrite), {resource, address, data, &exec}, addMemoryInfo(memory, inst.programCounter));
    return true;
}

bool TranslationContext::imageSample(const RdnaInstruction& inst) {
    const MemoryInfo memory = imageMemoryInfoFromInstruction(inst);
    IrValue* resource = getImageResource(memory);
    IrValue* sampler = getSamplerResource(memory);
    IrValue* address = makeImageAddress(inst, inst.source0);
    IrValue& result = ir.Emit(IrOpcode::ImageSampleRaw, IrOpcodeType(IrOpcode::ImageSampleRaw), {resource, sampler, address, &ir.GetExec()}, addMemoryInfo(memory, inst.programCounter));
    writeImageComponents(inst.destination, &result, memory, 4u);
    return true;
}

bool TranslationContext::imageGather(const RdnaInstruction& inst) {
    if ((inst.op == RdnaOpcode::ImageGather4hPck || inst.op == RdnaOpcode::ImageGather8hPck) && inst.dataBits != 32u) {
        throw std::runtime_error("packed horizontal gather with D16 data is not measured");
    }
    const MemoryInfo memory = imageMemoryInfoFromInstruction(inst);
    IrValue* resource = getImageResource(memory);
    IrValue* sampler = getSamplerResource(memory);
    IrValue* address = makeImageAddress(inst, inst.source0);
    IrValue& result = ir.Emit(IrOpcode::ImageGatherRaw, IrOpcodeType(IrOpcode::ImageGatherRaw), {resource, sampler, address, &ir.GetExec()}, addMemoryInfo(memory, inst.programCounter));
    for (std::uint32_t index = 0; index < memory.dataDwords; ++index) {
        writeOperand(offsetOperand(inst.destination, index), &ir.CompositeExtract(result, index));
    }
    return true;
}

}