#include "Translation/TranslationContext.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace ShaderRecompiler {

void TranslationContext::sSubvectorLoop(const RdnaInstruction& inst, bool begin) {
    if (inst.destination.kind != RdnaOperandKind::ScalarRegister) {
        throw std::runtime_error(std::string(begin ? "s_subvector_loop_begin" : "s_subvector_loop_end") + " with a destination that is not an SGPR is not measured");
    }
    const IrU32 execLo(ir.GetExecLo());
    const IrU32 execHi(ir.GetExecHi());
    const IrU32 counter = readRawU32(inst.destination);
    const IrU32 zero(ir.Constant(0u));
    IrU32 newExecLo = execLo;
    IrU32 newExecHi = execHi;
    IrU32 newCounter = counter;
    if (begin) {
        const IrU1 lowZero(ir.IEqual(execLo.Value(), zero.Value()));
        const IrU1 execZero(ir.IEqual(ir.Emit(IrOpcode::BitwiseOr32, IrType::U32, {&execLo.Value(), &execHi.Value()}), zero.Value()));
        const IrU32 entered(ir.Select(lowZero.Value(), execLo.Value(), execHi.Value()));
        newCounter = IrU32(ir.Select(execZero.Value(), counter.Value(), entered.Value()));
        newExecHi = IrU32(ir.Select(ir.LogicalOr(execZero.Value(), lowZero.Value()), execHi.Value(), zero.Value()));
        instructionBranchCondition = execZero;
    } else {
        const IrU1 highSet(ir.INotEqual(execHi.Value(), zero.Value()));
        const IrU1 counterZero(ir.IEqual(counter.Value(), zero.Value()));
        const IrU1 stay(ir.LogicalOr(highSet.Value(), counterZero.Value()));
        newExecLo = IrU32(ir.Select(highSet.Value(), counter.Value(), ir.Select(counterZero.Value(), execLo.Value(), zero.Value())));
        newExecHi = IrU32(ir.Select(stay.Value(), execHi.Value(), counter.Value()));
        newCounter = IrU32(ir.Select(stay.Value(), counter.Value(), execLo.Value()));
        instructionBranchCondition = IrU1(ir.LogicalNot(stay.Value()));
    }
    writeRawU32(inst.destination, newCounter);
    ir.SetExecLo(newExecLo.Value());
    ir.SetExecHi(newExecHi.Value());
    ir.SetExec(threadBit({newExecLo, newExecHi}).Value());
}

// s_*_saveexec reads its source before it writes the old exec into the destination, so
// `s_and_saveexec_b64 vcc, vcc` (the Bink 2 decoder kernels gate every sparse coefficient load with
// it) masks exec by the old vcc. Reading the source after the destination write turned that form into
// exec = exec & exec. APS5_SAVEEXEC_WRITE_FIRST=1 restores the old order.
bool SaveexecWritesDestinationFirst() {
    static const bool writeFirst = std::getenv("APS5_SAVEEXEC_WRITE_FIRST") != nullptr;
    return writeFirst;
}

void TranslationContext::sSaveexec(const RdnaInstruction& inst, IrOpcode operation, bool negateExec, bool negateSource, bool write64, bool negateResult, bool writeResult) {
    // Callers name the lane-wise operation; the exec mask words themselves combine bitwise.
    const IrOpcode laneOperation = operation;
    if (operation == IrOpcode::LogicalAnd) operation = IrOpcode::BitwiseAnd32;
    else if (operation == IrOpcode::LogicalOr) operation = IrOpcode::BitwiseOr32;
    else if (operation == IrOpcode::LogicalXor) operation = IrOpcode::BitwiseXor32;
    const bool writeFirst = SaveexecWritesDestinationFirst() && !writeResult;
    const bool execSource = sourceAt(inst, 0u).kind == RdnaOperandKind::ExecLo;
    const bool pixel = program.Resources().stage == IrShaderStage::Pixel;
    if (write64) {
        const std::array<IrU32, 2> oldExec{IrU32(ir.GetExecLo()), IrU32(ir.GetExecHi())};
        const IrU1 oldLane(ir.GetExec());
        const std::array<IrU32, 2> savedExec{hostExecWord(0u), hostExecWord(1u)};
        const auto writeSaved = [&](const std::array<IrU32, 2>& words, IrU1 lane) {
            writeU32Pair(inst.destination, words);
            if (pixel) writeMaskLanes(inst.destination, lane, IrU1(ir.ConstantBool(true)));
        };
        if (writeFirst) writeSaved(savedExec, oldLane);
        const std::array<IrU32, 2> source = execSource ? oldExec : readU32Pair(sourceAt(inst, 0u));
        if (!writeFirst && !writeResult) writeSaved(savedExec, oldLane);
        IrValue& lowExecOperand = negateExec ? ir.BitwiseNot(oldExec[0].Value()) : oldExec[0].Value();
        IrValue& lowSourceOperand = negateSource ? ir.BitwiseNot(source[0].Value()) : source[0].Value();
        IrValue& highExecOperand = negateExec ? ir.BitwiseNot(oldExec[1].Value()) : oldExec[1].Value();
        IrValue& highSourceOperand = negateSource ? ir.BitwiseNot(source[1].Value()) : source[1].Value();
        IrValue& lowCombined = ir.Emit(operation, IrType::U32, {&lowExecOperand, &lowSourceOperand});
        IrValue& highCombined = ir.Emit(operation, IrType::U32, {&highExecOperand, &highSourceOperand});
        const IrU32 newExecLo(negateResult ? ir.BitwiseNot(lowCombined) : lowCombined);
        const IrU32 newExecHi(negateResult ? ir.BitwiseNot(highCombined) : highCombined);
        ir.SetExecLo(newExecLo.Value());
        ir.SetExecHi(newExecHi.Value());
        const IrU1 newLane = threadBit({newExecLo, newExecHi});
        if (writeResult) writeSaved({hostExecWord(0u), hostExecWord(1u)}, newLane);
        const IrU1 nonZero(ir.LogicalOr(ir.INotEqual(newExecLo.Value(), ir.Constant(0u)), ir.INotEqual(newExecHi.Value(), ir.Constant(0u))));
        ir.SetScc(nonZero.Value());
        ir.SetExec(newLane.Value());
        return;
    }
    const IrU32 oldExec(ir.GetExecLo());
    const IrU1 oldLane(ir.GetExec());
    const IrU32 savedExec = hostExecWord(0u);
    const bool lanes = program.WaveSize() == 32u && (execSource || maskLanesExact(sourceAt(inst, 0u)));
    const auto writeSaved = [&](IrU32 word, IrU1 lane) {
        writeRawU32(inst.destination, word);
        if (pixel || (lanes && inst.destination.kind == RdnaOperandKind::ScalarRegister)) writeMaskLanes(inst.destination, lane, IrU1(ir.ConstantBool(true)));
    };
    if (writeFirst) writeSaved(savedExec, oldLane);
    const IrU32 source = execSource ? oldExec : readU32(sourceAt(inst, 0u));
    IrU1 sourceLane;
    if (lanes) sourceLane = execSource ? oldLane : readMask(sourceAt(inst, 0u));
    if (!writeFirst && !writeResult) writeSaved(savedExec, oldLane);
    IrValue& execOperand = negateExec ? ir.BitwiseNot(oldExec.Value()) : oldExec.Value();
    IrValue& sourceOperand = negateSource ? ir.BitwiseNot(source.Value()) : source.Value();
    IrValue& combined = ir.Emit(operation, IrType::U32, {&execOperand, &sourceOperand});
    const IrU32 newExec(negateResult ? ir.BitwiseNot(combined) : combined);
    ir.SetExecLo(newExec.Value());
    IrU1 newLane;
    if (lanes) {
        IrValue& execLane = negateExec ? ir.LogicalNot(oldLane.Value()) : oldLane.Value();
        IrValue& sourceLaneOperand = negateSource ? ir.LogicalNot(sourceLane.Value()) : sourceLane.Value();
        IrValue& combinedLane = ir.Emit(laneOperation, IrType::U1, {&execLane, &sourceLaneOperand});
        newLane = IrU1(negateResult ? ir.LogicalNot(combinedLane) : combinedLane);
    } else {
        newLane = threadBit({newExec, IrU32(ir.GetExecHi())});
    }
    if (writeResult) writeSaved(hostExecWord(0u), newLane);
    const IrU1 nonZero(ir.INotEqual(newExec.Value(), ir.Constant(0u)));
    ir.SetScc(nonZero.Value());
    ir.SetExec(newLane.Value());
}

void TranslationContext::addU32(const RdnaInstruction& inst, bool vector, bool useCarryIn) {
    const IrU32 lhs = readU32(sourceAt(inst, 0u));
    const IrU32 rhs = readU32(sourceAt(inst, 1u));
    IrValue& firstAdd = ir.Emit(IrOpcode::IAddCarry32, IrType::U32x2, {&lhs.Value(), &rhs.Value()});
    const IrU32 sum(ir.Emit(IrOpcode::CompositeExtractU32x2, IrType::U32, {&firstAdd, &ir.Constant(0u)}));
    const IrU32 firstCarry(ir.Emit(IrOpcode::CompositeExtractU32x2, IrType::U32, {&firstAdd, &ir.Constant(1u)}));
    if (!useCarryIn) {
        const IrU1 carryOut(ir.INotEqual(firstCarry.Value(), ir.Constant(0u)));
        writeRawU32(inst.destination, inst.destination.clamp ? IrU32(ir.Select(carryOut.Value(), ir.Constant(0xffffffffu), sum.Value())) : sum);
        if (vector) {
            writeCompareResult(inst.destination2, carryOut);
            return;
        }
        ir.SetScc(carryOut.Value());
        return;
    }
    const IrU1 carryIn = !vector ? IrU1(ir.GetScc()) : inst.sourceCount >= 3u ? readMask(sourceAt(inst, 2u)) : IrU1(ir.GetVcc());
    const IrU32 carryInU32(ir.Select(carryIn.Value(), ir.Constant(1u), ir.Constant(0u)));
    IrValue& secondAdd = ir.Emit(IrOpcode::IAddCarry32, IrType::U32x2, {&sum.Value(), &carryInU32.Value()});
    const IrU32 result(ir.Emit(IrOpcode::CompositeExtractU32x2, IrType::U32, {&secondAdd, &ir.Constant(0u)}));
    const IrU32 secondCarry(ir.Emit(IrOpcode::CompositeExtractU32x2, IrType::U32, {&secondAdd, &ir.Constant(1u)}));
    const IrU1 carryOut(ir.LogicalOr(ir.INotEqual(firstCarry.Value(), ir.Constant(0u)), ir.INotEqual(secondCarry.Value(), ir.Constant(0u))));
    writeRawU32(inst.destination, inst.destination.clamp ? IrU32(ir.Select(carryOut.Value(), ir.Constant(0xffffffffu), result.Value())) : result);
    if (vector) {
        writeCompareResult(inst.destination2, carryOut);
        return;
    }
    ir.SetScc(carryOut.Value());
}

void TranslationContext::subU32(const RdnaInstruction& inst, bool vector, bool reverse) {
    const IrU32 first = readU32(sourceAt(inst, 0u));
    const IrU32 second = readU32(sourceAt(inst, 1u));
    const IrU32& lhs = reverse ? second : first;
    const IrU32& rhs = reverse ? first : second;
    const IrU32 result(ir.ISub(lhs.Value(), rhs.Value()));
    const IrU1 borrow(ir.ULessThan(lhs.Value(), rhs.Value()));
    writeRawU32(inst.destination, inst.destination.clamp ? IrU32(ir.Select(borrow.Value(), ir.Constant(0u), result.Value())) : result);
    if (vector) {
        writeCompareResult(inst.destination2, borrow);
        return;
    }
    ir.SetScc(borrow.Value());
}

void TranslationContext::subbU32(const RdnaInstruction& inst, bool vector, bool reverse) {
    const IrU32 first = readU32(sourceAt(inst, 0u));
    const IrU32 second = readU32(sourceAt(inst, 1u));
    const IrU32& lhs = reverse ? second : first;
    const IrU32& rhs = reverse ? first : second;
    const IrU1 borrowIn = !vector ? IrU1(ir.GetScc()) : inst.sourceCount >= 3u ? readMask(sourceAt(inst, 2u)) : IrU1(ir.GetVcc());
    const IrU32 borrowInU32(ir.Select(borrowIn.Value(), ir.Constant(1u), ir.Constant(0u)));
    const IrU32 partial(ir.ISub(lhs.Value(), rhs.Value()));
    const IrU1 firstBorrow(ir.ULessThan(lhs.Value(), rhs.Value()));
    const IrU32 result(ir.ISub(partial.Value(), borrowInU32.Value()));
    const IrU1 secondBorrow(ir.ULessThan(partial.Value(), borrowInU32.Value()));
    const IrU1 borrowOut(ir.LogicalOr(firstBorrow.Value(), secondBorrow.Value()));
    writeRawU32(inst.destination, inst.destination.clamp ? IrU32(ir.Select(borrowOut.Value(), ir.Constant(0u), result.Value())) : result);
    if (vector) {
        writeCompareResult(inst.destination2, borrowOut);
        return;
    }
    ir.SetScc(borrowOut.Value());
}

bool TranslationContext::vAddSubNcU32(const RdnaInstruction& inst, bool subtract, bool reverse) {
    const IrU32 first = readU32(sourceAt(inst, 0u));
    const IrU32 second = readU32(sourceAt(inst, 1u));
    const IrU32& lhs = reverse ? second : first;
    const IrU32& rhs = reverse ? first : second;
    IrU32 result(subtract ? ir.ISub(lhs.Value(), rhs.Value()) : ir.IAdd(lhs.Value(), rhs.Value()));
    if (inst.destination.clamp) {
        const IrU1 carry(subtract ? ir.ULessThan(lhs.Value(), rhs.Value()) : ir.ULessThan(result.Value(), lhs.Value()));
        result = IrU32(ir.Select(carry.Value(), ir.Constant(subtract ? 0u : 0xffffffffu), result.Value()));
    }
    writeOperand(inst.destination, &result.Value());
    return true;
}

void TranslationContext::sAbsdiffI32(const RdnaInstruction& inst) {
    const IrU32 lhs = readU32(sourceAt(inst, 0u));
    const IrU32 rhs = readU32(sourceAt(inst, 1u));
    const IrU32 difference(ir.ISub(lhs.Value(), rhs.Value()));
    const IrU32 result(ir.Emit(IrOpcode::IAbs32, IrType::U32, {&difference.Value()}));
    ir.SetScc(ir.INotEqual(result.Value(), ir.Constant(0u)));
    writeRawU32(inst.destination, result);
}

void TranslationContext::sAddSubI32(const RdnaInstruction& inst, bool subtract) {
    const IrU32 lhs = readU32(sourceAt(inst, 0u));
    const IrU32 rhs = readU32(sourceAt(inst, 1u));
    const IrU32 result(subtract ? ir.ISub(lhs.Value(), rhs.Value()) : ir.IAdd(lhs.Value(), rhs.Value()));
    const IrU32 signCheck(subtract ? ir.BitwiseAnd(ir.BitwiseXor(lhs.Value(), rhs.Value()), ir.BitwiseXor(lhs.Value(), result.Value()))
                                    : ir.BitwiseAnd(ir.BitwiseXor(lhs.Value(), result.Value()), ir.BitwiseXor(rhs.Value(), result.Value())));
    ir.SetScc(ir.INotEqual(ir.BitwiseAnd(signCheck.Value(), ir.Constant(0x80000000u)), ir.Constant(0u)));
    writeRawU32(inst.destination, result);
}

void TranslationContext::sLshlAddU32(const RdnaInstruction& inst, std::uint32_t shiftAmount) {
    const IrU32 lhs = readU32(sourceAt(inst, 0u));
    const IrU32 rhs = readU32(sourceAt(inst, 1u));
    const IrU32 shifted(ir.ShiftLeftLogical(lhs.Value(), ir.Constant(shiftAmount)));
    const IrU32 result(ir.IAdd(shifted.Value(), rhs.Value()));
    const IrU1 shiftedOut(ir.INotEqual(ir.ShiftRightLogical(lhs.Value(), ir.Constant(32u - shiftAmount)), ir.Constant(0u)));
    ir.SetScc(ir.LogicalOr(shiftedOut.Value(), ir.ULessThan(result.Value(), shifted.Value())));
    writeRawU32(inst.destination, result);
}

void TranslationContext::scalarMinMax32(const RdnaInstruction& inst, IrOpcode valueOpcode, IrOpcode compareOpcode) {
    const IrU32 lhs = readU32(sourceAt(inst, 0u));
    const IrU32 rhs = readU32(sourceAt(inst, 1u));
    const IrU32 result(ir.Emit(valueOpcode, IrType::U32, {&lhs.Value(), &rhs.Value()}));
    const IrU1 selected(ir.Emit(compareOpcode, IrType::U1, {&lhs.Value(), &rhs.Value()}));
    ir.SetScc(selected.Value());
    writeRawU32(inst.destination, result);
}

void TranslationContext::emitControlNop() {
    (void)ir.Emit(IrOpcode::ControlNop, IrType::Void, {});
}

void TranslationContext::emitWaitcnt(bool stores) {
    (void)ir.Emit(IrOpcode::Waitcnt, IrType::Void, {}, WaitcntFlags{stores});
}

void TranslationContext::sBarrier() {
    (void)ir.Emit(IrOpcode::Barrier, IrType::Void, {});
}

void TranslationContext::sSendmsg(const RdnaInstruction& inst) {
    constexpr std::uint32_t GsAllocReq = 9u;
    if (program.Resources().stage == IrShaderStage::Mesh && (inst.rawWords[0] & 0xfu) == GsAllocReq) {
        (void)ir.Emit(IrOpcode::MeshAllocate, IrType::Void, {&ir.GetM0()});
        return;
    }
    (void)ir.Emit(IrOpcode::Sendmsg, IrType::Void, {});
}

void TranslationContext::sTtracedata() {
    (void)ir.Emit(IrOpcode::TtraceData, IrType::Void, {});
}

void TranslationContext::sInstPrefetch() {
    (void)ir.Emit(IrOpcode::InstPrefetch, IrType::Void, {});
}

void TranslationContext::sGetpcB64(const RdnaInstruction& inst) {
    IrValue& base = ir.Emit(IrOpcode::GetShaderBase, IrType::U64, {});
    const IrU64 pc(ir.Emit(IrOpcode::IAdd64, IrType::U64, {&base, &ir.ConstantU64(static_cast<std::uint64_t>(currentProgramCounter) + 4u)}));
    writeU32Pair(inst.destination, extractU64(pc));
}

void TranslationContext::sSwappcB64(const RdnaInstruction& inst) {
    IrValue& base = ir.Emit(IrOpcode::GetShaderBase, IrType::U64, {});
    const IrU64 link(ir.Emit(IrOpcode::IAdd64, IrType::U64, {&base, &ir.ConstantU64(static_cast<std::uint64_t>(currentProgramCounter) + 4u)}));
    writeU32Pair(inst.destination, extractU64(link));
}

void TranslationContext::TranslateUnlinkedCall(const RdnaInstruction& inst) {
    const std::array<IrU32, 2> target = readU32Pair(inst.source0);
    (void)ir.Emit(IrOpcode::UnlinkedCall, IrType::Void, {&target[0].Value(), &target[1].Value(), &ir.Constant(inst.programCounter)});
    program.Info().usesFaultBuffer = true;
    sSwappcB64(inst);
}

void TranslationContext::sCselectB32(const RdnaInstruction& inst) {
    const IrU32 trueValue = readU32(sourceAt(inst, 0u));
    const IrU32 falseValue = readU32(sourceAt(inst, 1u));
    const IrU32 result(ir.Select(ir.GetScc(), trueValue.Value(), falseValue.Value()));
    writeRawU32(inst.destination, result);
}

void TranslationContext::scalarSelect64(const RdnaInstruction& inst, const RdnaOperand& falseSource) {
    const std::array<IrU32, 2> trueValue = readU32Pair(sourceAt(inst, 0u));
    const std::array<IrU32, 2> falseValue = readU32Pair(falseSource);
    IrValue& condition = ir.GetScc();
    const IrU32 low(ir.Select(condition, trueValue[0].Value(), falseValue[0].Value()));
    const IrU32 high(ir.Select(condition, trueValue[1].Value(), falseValue[1].Value()));
    writeU32Pair(inst.destination, {low, high});
}

void TranslationContext::scalarSelectMask64(const RdnaInstruction& inst) {
    if (inst.destination.kind != RdnaOperandKind::ScalarRegister) {
        scalarSelect64(inst, sourceAt(inst, 1u));
        return;
    }
    const RdnaOperand& trueSource = sourceAt(inst, 0u);
    const RdnaOperand& falseSource = sourceAt(inst, 1u);
    IrValue& valid = ir.LogicalAnd(readMaskValid(trueSource).Value(), readMaskValid(falseSource).Value());
    IrValue& bit = ir.Emit(IrOpcode::SelectU1, IrType::U1, {&ir.GetScc(), &readMask(trueSource, true).Value(), &readMask(falseSource, true).Value()});
    scalarSelect64(inst, falseSource);
    const auto dst = static_cast<ScalarReg>(inst.destination.reg);
    ir.SetThreadBitScalarReg(dst, bit);
    ir.SetScalarMaskTag(dst, valid);
}

void TranslationContext::movB32(const RdnaInstruction& inst, bool applyFloatModifiers) {
    if (applyFloatModifiers) {
        IrF32 value(*readOperand(sourceAt(inst, 0u), IrType::F32));
        value = applyF32ResultModifiers(inst.destination, value);
        writeOperand(inst.destination, &value.Value());
        return;
    }
    IrValue* value = readOperand(sourceAt(inst, 0u), IrType::U32);
    writeOperand(inst.destination, value);
}

void TranslationContext::sMovB64(const RdnaInstruction& inst) {
    const RdnaOperand& source = sourceAt(inst, 0u);
    const std::array<IrU32, 2> value = readU32Pair(source);
    if (program.Resources().stage != IrShaderStage::Pixel || !maskLanesExact(source)) {
        writeU32Pair(inst.destination, value);
        return;
    }
    const IrU1 lane = readMask(source, true);
    const IrU1 valid = readMaskValid(source);
    writeU32Pair(inst.destination, value);
    writeMaskLanes(inst.destination, lane, valid);
}

void TranslationContext::sWqm(const RdnaInstruction& inst, bool wide) {
    if (wide) {
        const std::array<IrU32, 2> source = readU32Pair(sourceAt(inst, 0u));
        const IrU64 wide64(ir.ConstructU64(source[0].Value(), source[1].Value()));
        const IrU64 result(ir.Emit(IrOpcode::WqmU64, IrType::U64, {&wide64.Value()}));
        const std::array<IrU32, 2> words = extractU64(result);
        writeU32Pair(inst.destination, words);
        ir.SetScc(ir.LogicalOr(ir.INotEqual(words[0].Value(), ir.Constant(0u)), ir.INotEqual(words[1].Value(), ir.Constant(0u))));
        return;
    }
    const IrU32 source = readU32(sourceAt(inst, 0u));
    const IrU64 wide64(ir.ConstructU64(source.Value(), ir.Constant(0u)));
    const IrU64 result(ir.Emit(IrOpcode::WqmU64, IrType::U64, {&wide64.Value()}));
    const IrU32 low = extractU64(result)[0];
    writeRawU32(inst.destination, low);
    ir.SetScc(ir.INotEqual(low.Value(), ir.Constant(0u)));
}

struct RelativeWindowAccess {
    IrValue* index = nullptr;
    IrValue* inRange = nullptr;
};

RelativeWindowAccess relativeWindowAccess(IrBuilder& ir, const IrProgram& program, std::uint32_t reg, IrValue& offset, const char* name, std::uint32_t vectorLimit) {
    const auto& metadata = program.Metadata();
    if (metadata.vectorWindowSize == 0u) {
        if (reg >= vectorLimit) throw std::runtime_error(std::string(name) + " addresses a register outside the relative-addressing span");
        return {nullptr, &ir.ULessThan(offset, ir.Constant(vectorLimit - reg))};
    }
    if (metadata.vectorWindowSize == 0u || reg < metadata.vectorWindowBase) throw std::runtime_error(std::string(name) + " addresses a register outside the relative-addressing window");
    const auto first = reg - metadata.vectorWindowBase;
    IrValue& index = ir.Emit(IrOpcode::UMin32, IrType::U32, {&ir.IAdd(ir.Constant(first), offset), &ir.Constant(metadata.vectorWindowSize - 1u)});
    return {&index, &ir.ULessThan(offset, ir.Constant(metadata.vectorWindowSize - first))};
}

IrU32 TranslationContext::readRelativeVector(const RdnaOperand& base, IrValue& offset, const char* name) {
    if (base.kind != RdnaOperandKind::VectorRegister) {
        throw std::runtime_error(std::string(name) + " source is not a vector register");
    }
    const auto access = relativeWindowAccess(ir, program, base.reg, offset, name, currentVectorLimit);
    relativeVectorRead = true;
    if (access.index == nullptr) {
        IrU32 result(ir.GetVectorReg(static_cast<VectorReg>(0)));
        for (std::uint32_t reg = base.reg; reg < currentVectorLimit; ++reg) {
            IrValue& hit = ir.IEqual(offset, ir.Constant(reg - base.reg));
            result = IrU32(ir.Select(hit, ir.GetVectorReg(static_cast<VectorReg>(reg)), result.Value()));
        }
        return applyBitSourceModifiers(base, result);
    }
    IrValue& loaded = ir.Emit(IrOpcode::LoadVectorWindow, IrType::U32, {access.index});
    return applyBitSourceModifiers(base, IrU32(ir.Select(*access.inRange, loaded, ir.GetVectorReg(static_cast<VectorReg>(0)))));
}

void TranslationContext::writeRelativeVector(const RdnaOperand& base, IrValue& offset, IrU32 value, const char* name, IrValue* enable) {
    if (sharedVectorCount != 0u) throw std::runtime_error(std::string(name) + " in a program with wave-shared VGPRs is not modeled");
    const RdnaOperand& destination = base;
    if (destination.kind != RdnaOperandKind::VectorRegister) {
        throw std::runtime_error(std::string(name) + " destination is not a vector register");
    }
    const auto access = relativeWindowAccess(ir, program, destination.reg, offset, name, currentVectorLimit);
    if (access.index == nullptr) {
        for (std::uint32_t reg = destination.reg; reg < currentVectorLimit; ++reg) {
            IrValue& previous = ir.GetVectorReg(static_cast<VectorReg>(reg));
            IrValue* merged = nullptr;
            if (destination.dpp) {
                const DppMoveFlags flags{destination.dpp8 ? DppMoveFlags::Lanes8 | destination.dppCtrl : destination.dppCtrl, static_cast<std::uint8_t>(destination.dppRowMask), static_cast<std::uint8_t>(destination.dppBankMask), destination.dppFetchInactive, destination.dppBoundCtrl};
                merged = &ir.Emit(IrOpcode::DppUpdateU32, IrType::U32, {&value.Value(), &previous, &ir.GetExec()}, flags);
            } else merged = &ir.Select(ir.GetExec(), value.Value(), previous);
            IrValue* written = &ir.IEqual(offset, ir.Constant(reg - destination.reg));
            if (enable != nullptr) written = &ir.LogicalAnd(*written, *enable);
            ir.SetVectorReg(static_cast<VectorReg>(reg), ir.Select(*written, *merged, previous));
        }
        return;
    }
    IrValue& previous = ir.Emit(IrOpcode::LoadVectorWindow, IrType::U32, {access.index});
    IrValue* merged = nullptr;
    if (destination.dpp) {
        const DppMoveFlags flags{destination.dpp8 ? DppMoveFlags::Lanes8 | destination.dppCtrl : destination.dppCtrl, static_cast<std::uint8_t>(destination.dppRowMask), static_cast<std::uint8_t>(destination.dppBankMask), destination.dppFetchInactive, destination.dppBoundCtrl};
        merged = &ir.Emit(IrOpcode::DppUpdateU32, IrType::U32, {&value.Value(), &previous, &ir.GetExec()}, flags);
    } else {
        merged = &ir.Select(ir.GetExec(), value.Value(), previous);
    }
    IrValue* written = access.inRange;
    if (enable != nullptr) written = &ir.LogicalAnd(*written, *enable);
    (void)ir.Emit(IrOpcode::StoreVectorWindow, IrType::Void, {access.index, &ir.Select(*written, *merged, previous)});
}

void TranslationContext::vMovrelsB32(const RdnaInstruction& inst) {
    writeRawU32(inst.destination, readRelativeVector(sourceAt(inst, 0u), ir.GetM0(), "v_movrels_b32"));
}

void TranslationContext::vMovreldB32(const RdnaInstruction& inst) {
    const IrU32 value = readU32(sourceAt(inst, 0u));
    writeRelativeVector(inst.destination, ir.GetM0(), value, "v_movreld_b32");
}

void TranslationContext::vMovrelsdB32(const RdnaInstruction& inst, bool split, bool swap) {
    const char* name = swap ? "v_swaprel_b32" : split ? "v_movrelsd_2_b32" : "v_movrelsd_b32";
    IrValue& m0 = ir.GetM0();
    IrValue& sourceOffset = split ? ir.BitwiseAnd(m0, ir.Constant(0x3ffu)) : m0;
    IrValue& destinationOffset = split ? ir.BitwiseAnd(ir.ShiftRightLogical(m0, ir.Constant(16u)), ir.Constant(0x3ffu)) : m0;
    const IrU32 value = readRelativeVector(sourceAt(inst, 0u), sourceOffset, name);
    if (!swap) {
        writeRelativeVector(inst.destination, destinationOffset, value, name);
        return;
    }
    const IrU32 previous = readRelativeVector(plainOperand(inst.destination), destinationOffset, name);
    IrValue& bothInRange = ir.LogicalAnd(*relativeWindowAccess(ir, program, sourceAt(inst, 0u).reg, sourceOffset, name, currentVectorLimit).inRange, *relativeWindowAccess(ir, program, inst.destination.reg, destinationOffset, name, currentVectorLimit).inRange);
    writeRelativeVector(inst.destination, destinationOffset, value, name, &bothInRange);
    writeRelativeVector(sourceAt(inst, 0u), sourceOffset, previous, name, &bothInRange);
}

void TranslationContext::vSwapB32(const RdnaInstruction& inst) {
    const RdnaOperand& source = sourceAt(inst, 0u);
    if (source.kind != RdnaOperandKind::VectorRegister) {
        throw std::runtime_error("v_swap_b32 source is not a vector register");
    }
    const IrU32 value = readU32(source);
    const IrU32 previous = readU32(plainOperand(inst.destination));
    writeRawU32(inst.destination, value);
    writeRawU32(plainOperand(source), previous);
}

void TranslationContext::vReadfirstlaneB32(const RdnaInstruction& inst) {
    const IrU32 value = readU32(sourceAt(inst, 0u));
    const IrU32 result(ir.Emit(IrOpcode::ReadFirstLane, IrType::U32, {&value.Value(), &ir.GetExec()}));
    writeRawU32(inst.destination, result);
}

void TranslationContext::vReadlaneB32(const RdnaInstruction& inst) {
    const IrU32 value = readU32(sourceAt(inst, 0u));
    const IrU32 lane = readU32(sourceAt(inst, 1u));
    const IrU32 result(ir.Emit(IrOpcode::ReadLane, IrType::U32, {&value.Value(), &lane.Value()}));
    writeRawU32(inst.destination, result);
}

void TranslationContext::vWritelaneB32(const RdnaInstruction& inst) {
    const IrU32 value = readU32(sourceAt(inst, 0u));
    const IrU32 lane = readU32(sourceAt(inst, 1u));
    if (sharedVectorRegister(inst.destination.reg)) throw std::runtime_error("v_writelane_b32 to wave-shared VGPR v" + std::to_string(inst.destination.reg) + " is not modeled");
    const IrU32 previous = readRawU32(plainOperand(inst.destination));
    const IrU32 result(ir.Emit(IrOpcode::WriteLane, IrType::U32, {&value.Value(), &lane.Value(), &previous.Value()}));
    ir.SetVectorReg(static_cast<VectorReg>(inst.destination.reg), result.Value());
}

void TranslationContext::vPermlane16B32(const RdnaInstruction& inst, bool x16) {
    const IrU32 value = readU32(sourceAt(inst, 0u));
    const IrU32 selectLow = readU32(sourceAt(inst, 1u));
    const IrU32 selectHigh = readU32(sourceAt(inst, 2u));
    const IrU32 previous = readRawU32(plainOperand(inst.destination));
    const PermlaneFlags flags{x16, inst.destination.opSel, inst.destination.opSelHi};
    const IrU32 result(ir.Emit(IrOpcode::Permlane16U32, IrType::U32, {&value.Value(), &selectLow.Value(), &selectHigh.Value(), &ir.GetExec(), &previous.Value()}, flags));
    writeRawU32(inst.destination, result);
}

bool TranslationContext::TranslateSelectedTargetLiteral(const RdnaInstruction& decoded, const SplitStateAbi::Plan& plan) {
    using namespace SplitStateAbi;
    static const bool enabled = std::getenv("APS5_NO_SPLIT_RUNTIME_TARGET") == nullptr;
    if (!enabled || plan.selectedTarget == 0u || (decoded.wordCount != 2u && decoded.wordCount != 3u)) return false;
    const auto recorded = std::ranges::find_if(plan.targetLiterals, [&](std::uint32_t literal) { return (literal & ~TargetLiteralKindMask) == decoded.programCounter; });
    if (recorded == plan.targetLiterals.end()) return false;
    const auto kind = *recorded & TargetLiteralKindMask;
    RdnaInstruction inst = decoded;
    inst.destination = destinationOperand(decoded);
    currentOpcode = inst.op;
    currentProgramCounter = inst.programCounter;
    currentInstruction = &inst;
    const auto word = inst.rawWords[0];
    const auto literal = inst.rawWords[1];
    const auto targetLow = static_cast<std::uint32_t>(plan.selectedTarget);
    const auto targetHigh = static_cast<std::uint32_t>(plan.selectedTarget >> 32u);
    const auto header = [&](std::uint32_t dword) -> IrValue& { return ir.Emit(IrOpcode::LoadSplitState, IrType::U32, {&ir.Constant(HeaderSlotFlag | dword)}); };
    const auto compare = [&](std::uint32_t reg, std::uint32_t dword) {
        IrValue& value = ir.GetScalarReg(static_cast<ScalarReg>(reg));
        emitCompareResult(inst, IrU1(ir.INotEqual(value, header(dword))), true, false);
        return true;
    };
    const auto mismatch = [&] { return std::runtime_error("the split part's target literal at program counter " + std::to_string(decoded.programCounter) + " is not the instruction the builder recorded"); };
    if (inst.wordCount == 3u) {
        const auto half = kind == TargetCompareLow ? 0u : 1u;
        if (kind > TargetCompareHigh || word != 0xd4d2007eu || literal != (0x0201fe00u | (plan.targetRegister + half)) || inst.rawWords[2] != (half == 0u ? targetLow : targetHigh)) throw mismatch();
        IrValue& value = ir.GetScalarReg(static_cast<ScalarReg>(plan.targetRegister + half));
        emitCompareResult(inst, IrU1(ir.IEqual(value, header(SelectedTargetDword + half))), false, true);
        return true;
    }
    if (kind == TargetCompareLow) {
        if (word != (0xbf07ff00u | plan.targetRegister) || literal != targetLow) throw mismatch();
        return compare(plan.targetRegister, SelectedTargetDword);
    }
    if (kind == TargetCompareHigh) {
        if (word != (0xbf07ff00u | (plan.targetRegister + 1u)) || literal != targetHigh) throw mismatch();
        return compare(plan.targetRegister + 1u, SelectedTargetDword + 1u);
    }
    if ((word & 0xff80ffffu) != 0xbe8003ffu) throw mismatch();
    const auto reg = (word >> 16u) & 0x7fu;
    if (kind == TargetAddressLow) {
        const auto offset = literal - targetLow;
        selectedTargetOffsets[reg + 1u] = offset;
        IrValue& low = ir.IAdd(header(SelectedTargetDword), ir.Constant(offset));
        writeOperand(inst.destination, &low);
        return true;
    }
    const auto pending = selectedTargetOffsets.find(reg);
    if (pending == selectedTargetOffsets.end()) throw mismatch();
    const auto offset = pending->second;
    selectedTargetOffsets.erase(pending);
    if (literal != static_cast<std::uint32_t>((plan.selectedTarget + offset) >> 32u)) throw mismatch();
    IrValue& baseLow = header(SelectedTargetDword);
    IrValue& carry = ir.Select(ir.ULessThan(ir.IAdd(baseLow, ir.Constant(offset)), baseLow), ir.Constant(1u), ir.Constant(0u));
    IrValue& high = ir.IAdd(header(SelectedTargetDword + 1u), carry);
    writeOperand(inst.destination, &high);
    return true;
}

void TranslationContext::TranslateSplitState(const SplitStateAbi::Plan& plan, const SplitStateAbi::Point& point) {
    using namespace SplitStateAbi;
    const auto base = AreaBase(point.area, plan.vectorCount);
    const auto target = TargetSlot(plan.vectorCount);
    IrValue& always = ir.ConstantBool(true);
    const auto store = [&](std::uint32_t slot, IrValue& value, IrValue& enabled) { (void)ir.Emit(IrOpcode::StoreSplitState, IrType::Void, {&ir.Constant(slot), &value, &enabled}); };
    const auto load = [&](std::uint32_t slot) -> IrValue& { return ir.Emit(IrOpcode::LoadSplitState, IrType::U32, {&ir.Constant(slot)}); };
    const auto saveVectors = [&](IrValue& enabled) {
        for (std::uint32_t slot = 0; slot < plan.vectorCount; ++slot) store(base + slot, ir.GetVectorReg(static_cast<VectorReg>(plan.registers[slot])), enabled);
    };
    switch (point.action) {
    case Action::ClearTarget:
        store(target, ir.Constant(0u), always);
        store(target + 1u, ir.Constant(0u), always);
        return;
    case Action::StoreTarget:
        store(target, ir.GetScalarReg(static_cast<ScalarReg>(plan.targetRegister)), always);
        store(target + 1u, ir.GetScalarReg(static_cast<ScalarReg>(plan.targetRegister + 1u)), always);
        return;
    case Action::SaveTarget: {
        IrValue& exec = ir.GetExec();
        store(target, ir.GetScalarReg(static_cast<ScalarReg>(plan.targetRegister)), exec);
        store(target + 1u, ir.GetScalarReg(static_cast<ScalarReg>(plan.targetRegister + 1u)), exec);
        return;
    }
    case Action::SaveSelected: {
        static const bool enabled = std::getenv("APS5_NO_SPLIT_RUNTIME_TARGET") == nullptr;
        const bool runtimeTarget = enabled && !plan.targetLiterals.empty();
        IrValue& low = ir.IEqual(load(target), runtimeTarget ? load(HeaderSlotFlag | SelectedTargetDword) : ir.Constant(static_cast<std::uint32_t>(plan.selectedTarget)));
        IrValue& high = ir.IEqual(load(target + 1u), runtimeTarget ? load(HeaderSlotFlag | (SelectedTargetDword + 1u)) : ir.Constant(static_cast<std::uint32_t>(plan.selectedTarget >> 32u)));
        saveVectors(ir.LogicalAnd(low, high));
        return;
    }
    case Action::Save:
        saveVectors(always);
        return;
    case Action::Load:
        for (std::uint32_t slot = 0; slot < plan.vectorCount; ++slot) ir.SetVectorReg(static_cast<VectorReg>(plan.registers[slot]), load(base + slot));
        return;
    case Action::SaveState: {
        store(target, ir.GetScalarReg(static_cast<ScalarReg>(plan.targetRegister)), always);
        store(target + 1u, ir.GetScalarReg(static_cast<ScalarReg>(plan.targetRegister + 1u)), always);
        const auto bit = [&](IrValue& value) -> IrValue& { return ir.Select(value, ir.Constant(1u), ir.Constant(0u)); };
        auto slot = base;
        for (const auto reg : plan.registers) {
            if (reg < VectorRegisters) {
                store(slot, ir.GetVectorReg(static_cast<VectorReg>(reg)), always);
            } else if (reg < ExecRegister) {
                const auto scalar = static_cast<ScalarReg>(reg - ScalarBase);
                store(slot, ir.GetScalarReg(scalar), always);
                store(slot + 1u, ir.BitwiseOr(bit(ir.GetThreadBitScalarReg(scalar)), ir.ShiftLeftLogical(bit(ir.GetScalarMaskTag(scalar)), ir.Constant(1u))), always);
            } else if (reg == ExecRegister) {
                store(slot, bit(ir.GetExec()), always);
                store(slot + 1u, ir.GetExecLo(), always);
                store(slot + 2u, ir.GetExecHi(), always);
            } else if (reg == VccRegister) {
                store(slot, bit(ir.GetVcc()), always);
                store(slot + 1u, ir.GetVccLo(), always);
                store(slot + 2u, ir.GetVccHi(), always);
            } else if (reg == SccRegister) {
                store(slot, bit(ir.GetScc()), always);
            } else {
                store(slot, ir.GetM0(), always);
            }
            slot += RegisterSlots(reg);
        }
        return;
    }
    case Action::SavePick:
        store(PickSlot(), ir.GetVectorReg(static_cast<VectorReg>(plan.pickRegister)), ir.GetExec());
        return;
    case Action::LoadPick:
        ir.SetVectorReg(static_cast<VectorReg>(plan.pickRegister), load(PickSlot()));
        return;
    case Action::SaveMarker:
        store(MarkerSlot(), ir.Constant(plan.markerSlot), always);
        return;
    case Action::Repeat: {
        IrValue& calling = ir.INotEqual(ir.BitwiseOr(load(target), load(target + 1u)), ir.Constant(0u));
        IrValue& slot = load(MarkerSlot());
        IrValue& marker = ir.Emit(IrOpcode::LoadSplitState, IrType::U32, {&slot});
        IrValue& again = ir.LogicalAnd(calling, ir.INotEqual(marker, ir.Constant(0u)));
        (void)ir.Emit(IrOpcode::StoreSplitState, IrType::Void, {&slot, &ir.Constant(0u), &again});
        IrValue& done = ir.LogicalNot(again);
        store(target, ir.Constant(0u), done);
        store(target + 1u, ir.Constant(0u), done);
        return;
    }
    case Action::LoadTarget:
        ir.SetScalarReg(static_cast<ScalarReg>(plan.targetRegister), load(target));
        ir.SetScalarReg(static_cast<ScalarReg>(plan.targetRegister + 1u), load(target + 1u));
        return;
    case Action::LoadState: {
        const auto set = [&](std::uint32_t slot, std::uint32_t mask) -> IrValue& { return ir.INotEqual(ir.BitwiseAnd(load(slot), ir.Constant(mask)), ir.Constant(0u)); };
        auto slot = base;
        for (const auto reg : plan.registers) {
            if (reg < VectorRegisters) {
                ir.SetVectorReg(static_cast<VectorReg>(reg), load(slot));
            } else if (reg < ExecRegister) {
                const auto scalar = static_cast<ScalarReg>(reg - ScalarBase);
                if (std::ranges::find(plan.assumed, reg) != plan.assumed.end()) {
                    IrValue& saved = load(slot);
                    IrValue& current = ir.GetScalarReg(scalar);
                    (void)ir.Emit(IrOpcode::SplitStateGuard, IrType::Void, {&ir.INotEqual(saved, current), &saved, &current, &ir.Constant(reg - ScalarBase)});
                    slot += RegisterSlots(reg);
                    continue;
                }
                ir.SetScalarReg(scalar, load(slot));
                ir.SetThreadBitScalarReg(scalar, set(slot + 1u, 1u));
                ir.SetScalarMaskTag(scalar, set(slot + 1u, 2u));
            } else if (reg == ExecRegister) {
                ir.SetExec(set(slot, 1u));
                ir.SetExecLo(load(slot + 1u));
                ir.SetExecHi(load(slot + 2u));
            } else if (reg == VccRegister) {
                ir.SetVcc(set(slot, 1u));
                ir.SetVccLo(load(slot + 1u));
                ir.SetVccHi(load(slot + 2u));
            } else if (reg == SccRegister) {
                ir.SetScc(set(slot, 1u));
            } else {
                ir.SetM0(load(slot));
            }
            slot += RegisterSlots(reg);
        }
        return;
    }
    }
    throw std::invalid_argument("unknown split state action");
}

}