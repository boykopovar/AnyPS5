#ifndef CORE_SHADER_RECOMPILIER_TRANSLATION_INCLUDE_TRANSLATION_TRANSLATIONCONTEXT_HPP
#define CORE_SHADER_RECOMPILIER_TRANSLATION_INCLUDE_TRANSLATION_TRANSLATIONCONTEXT_HPP

#include "Translation/InstructionTranslator.hpp"
#include "Translation/RoundingMode.hpp"
#include <array>
#include <bitset>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <utility>

namespace ShaderRecompiler {

class TranslationContext {
public:
    TranslationContext(IrProgram& program, IrBlock& block, std::uint32_t vectorLimit);

    void TranslateEmbeddedFetch(const RdnaInstruction& instruction, std::uint32_t attribute, std::uint32_t components);
    void TranslateInstruction(const RdnaInstruction& instruction);
    void SetSmallComputeSubgroup(bool enabled) { smallComputeSubgroup = enabled; }
    void SetBufferLdsSize(std::uint32_t bytes) { bufferLdsBytes = bytes; }
    void SetBufferLoadsIgnorePrevious(bool enabled) { bufferLoadsIgnorePrevious = enabled; }
    void SetPixelInput(const ShaderPixelInputInfo* info, bool barycentricEnabled, std::uint32_t hostInputs) {
        pixelInput = info;
        fragmentShaderBarycentricEnabled = barycentricEnabled;
        hostInterpolatedInputs = hostInputs;
    }
    void SetFloatMode(const std::optional<ShaderFloatMode>& mode) {
        declaredFloatMode = mode;
        floatMode = mode;
        ieeeMode = mode.has_value() && mode->ieeeMode;
        rounding = RoundingState{static_cast<std::uint8_t>(mode.has_value() ? mode->floatMode & ModeTrackedBits : ModeUndeclaredSeed), 0u};
    }
    void SetEntryRounding(const RoundingState& state) { setRounding(state); }
    void SetNativeFloat16(bool enabled, bool fma, bool hostNans) { nativeFloat16 = enabled; nativeFloat16Fma = enabled && fma; float16HostNans = enabled && hostNans; }
    void SetNativeInteger16(bool enabled) { nativeInteger16 = enabled; }
    void SetNanFast(bool enabled) { nanFast = enabled; }
    [[nodiscard]] IrValue* TakeNanSeen() {
        IrValue* seen = nanSeen;
        nanSeen = nullptr;
        ++nanRegion;
        return seen;
    }
    void SwitchBlock(IrBlock& next) { ir.SetInsertionPoint(next); }
    struct SpeculationState {
        bool execLowInactive = false;
        bool execHighInactive = false;
    };
    [[nodiscard]] SpeculationState SaveSpeculationState() const { return {execLowInactive, execHighInactive}; }
    void RestoreSpeculationState(const SpeculationState& state) {
        execLowInactive = state.execLowInactive;
        execHighInactive = state.execHighInactive;
    }
    [[nodiscard]] IrValue& WaveAny(IrValue& flag);
    void SetFloat32DenormPreserve(bool enabled) { float32DenormPreserve = enabled; }
    void SetFloat32FlushToZero(bool enabled) { float32FlushToZero = enabled; }
    void SetFloat32FlushDeclared(bool enabled) { float32FlushDeclared = enabled; }
    void SetFloat64(bool enabled) { float64 = enabled; }
    void SetSharedVectorRegisters(std::uint32_t base, std::uint32_t count) { sharedVectorBase = base; sharedVectorCount = count; }
    void AddBranchCondition(const BasicBlock& source, BlockInfo& info);
    void SetVectorWindowActive(bool active) { ir.SetVectorWindowActive(active); }
    void SyncVectorWindow(bool toWindow) { ir.SyncVectorWindow(toWindow); }
    void TranslateCodeTableLoad(const RdnaInstruction& instruction, const ControlFlowGraph::CodeTableLoad& table);
    void TranslateUnlinkedCall(const RdnaInstruction& instruction);
    bool TranslateSelectedTargetLiteral(const RdnaInstruction& instruction, const SplitStateAbi::Plan& plan);
    void TranslateSplitState(const SplitStateAbi::Plan& plan, const SplitStateAbi::Point& point);
    IrValue* ReadOperand(const RdnaOperand& operand, IrType type) { return readOperand(operand, type); }
    void WriteOperand(const RdnaOperand& operand, IrValue* value) { writeOperand(operand, value); }

private:
    std::map<std::uint32_t, std::uint32_t> selectedTargetOffsets;
    struct AddressOperands {
        IrValue* resource = nullptr;
        IrValue* low = nullptr;
        IrValue* high = nullptr;
    };

    struct BufferAddress {
        IrU32 index;
        IrU32 offset;
        IrU32 soffset;
    };

    const RdnaOperand& sourceAt(const RdnaInstruction& inst, std::uint32_t index);
    RdnaOperand destinationOperand(const RdnaInstruction& inst);
    RdnaOperand accumulatorOperand(const RdnaInstruction& inst);
    RdnaOperand offsetOperand(const RdnaOperand& operand, std::uint32_t offset);
    RdnaOperand scalarDestinationOperand(const RdnaOperand& operand, std::uint32_t offset);
    RdnaOperand plainOperand(const RdnaOperand& operand);
    std::array<IrU32, 2> ballotMask(IrU1 value);
    IrU32 hostExecWord(std::uint32_t half);
    IrU32 readRawU32(const RdnaOperand& operand);
    IrU32 readScalarCode(std::uint32_t code);
    IrU32 applyBitSourceModifiers(const RdnaOperand& operand, IrU32 value);
    IrValue* readOperand(const RdnaOperand& operand, IrType type);
    IrU1 threadBit(const std::array<IrU32, 2>& mask);
    void writeRawU32(const RdnaOperand& operand, IrU32 value);
    bool sharedVectorRegister(std::uint32_t reg) const { return reg >= sharedVectorBase && reg - sharedVectorBase < sharedVectorCount; }
    IrU32 shareVectorWrite(const RdnaOperand& operand, IrU32 merged, IrU32 written, bool readByInstruction);
    void trackInactiveExecHalves(const RdnaInstruction& inst);
    IrF32 applyF32ResultModifiers(const RdnaOperand& operand, IrF32 value);
    IrValue& f32OverflowBits(IrValue& sign);
    IrF32 scaleF32Result(std::uint32_t omod, IrF32 value, bool followsRoundMode);
    IrU32 scaleF16Bits(std::uint32_t omod, IrU32 bits, bool followsRoundMode);
    IrValue& scaleF64Result(std::uint32_t omod, IrValue& value);
    bool outputModifierApplies(std::uint32_t denormalShift) const;
    bool dx10Clamp() const { return !floatMode.has_value() || floatMode->dx10Clamp; }
    bool fp16Overflow() const { return floatMode.has_value() && floatMode->fp16Overflow; }
    bool nativeFloat16Mode() const { return nativeFloat16 && (!floatMode.has_value() || (floatMode->floatMode & 0xccu) == 0xc0u); }
    bool hostFloat16Nans(const RdnaInstruction& inst, std::uint32_t count, bool accumulator);
    IrF32 clampF16Overflow(IrF32 value, std::initializer_list<IrValue*> sources);
    IrU32 clampF16Bits(const RdnaOperand& operand, IrU32 bits, bool followsRoundMode = true);
    void writeOperand(const RdnaOperand& operand, IrValue* value);
    IrU32 packHalf2x16(IrF32 low, IrF32 high, bool nanPayloadUnused = false);
    void write16Bits(const RdnaOperand& operand, IrU32 value);
    void writeF16(const RdnaOperand& operand, IrF32 value, std::initializer_list<IrValue*> sources, IrValue* invalid = nullptr);
    IrU32 f16ResultBits(IrF32 value, std::initializer_list<IrValue*> sources, IrValue* invalid = nullptr);
    bool directedF16Rounding() const;
    std::uint32_t floatRoundMode(std::uint32_t roundShift) const;
    bool keepsDenormalResults(std::uint32_t keepBit) const;
    IrValue& roundedLimit(std::uint32_t rounding, IrU32 sign, IrValue& away, IrValue& towardZero);
    IrU32 roundFractF32(IrU32 argument, IrU32 result, std::uint32_t rounding);
    std::array<IrU32, 2> roundFractF64(const std::array<IrU32, 2>& argument, std::array<IrU32, 2> result, std::uint32_t rounding);
    IrU32 flushF16Bits(IrU32 bits, std::uint32_t keepBit);
    IrU32 flushF16Input(IrU32 bits);
    IrU32 flushF16Result(IrU32 bits);
    IrF32 flushF16InputValue(IrF32 value);
    IrF32 flushTinyF16Value(IrF32 value, std::uint32_t threshold);
    IrU32 convertF32ToF16Bits(IrF32 value, std::initializer_list<IrValue*> sources);
    IrU32 flushTinyF16Conversion(IrF32 value, IrU32 bits);
    void writeF16Conversion(const RdnaOperand& operand, IrF32 value, std::initializer_list<IrValue*> sources);
    IrU32 readU32(const RdnaOperand& operand);
    IrU32 flushF32Denormal(IrU32 bits, std::uint32_t flushBit = 1u);
    IrF32 flushTinyProduct(IrValue* lhs, IrValue* rhs, IrValue* product, IrValue* addend = nullptr, bool afterRounding = true);
    IrU32 quietNan32(IrU32 bits);
    IrU32 quietNan16(IrU32 bits);
    IrU32 nanResultF16(IrU32 result, std::initializer_list<IrU32> sources);
    void noteNan(IrValue& condition, IrValue& value, std::uint8_t lanes);
    IrU1 anyHalfNan(IrU32 word);
    IrValue* nanResultF32(std::initializer_list<IrValue*> sources, IrValue* result, IrValue* invalidProduct = nullptr, bool multiplication = false);
    IrValue* propagatedNanResultF32(std::initializer_list<IrValue*> sources, IrValue* result);
    IrValue& invalidProductF32(IrValue* lhs, IrValue* rhs, bool flushInputs = false);
    IrValue& invalidOperationF32(std::initializer_list<IrValue*> sources, IrValue& invalidProduct);
    std::array<IrU32, 2> quietNan64(const std::array<IrU32, 2>& bits);
    IrValue& ldexpF64(const std::array<IrU32, 2>& argument, IrValue& exponent);
    std::array<IrU32, 2> flushTinyLdexpF64(const std::array<IrU32, 2>& argument, IrValue& exponent, std::array<IrU32, 2> result);
    std::array<IrU32, 2> readU32Pair(const RdnaOperand& operand);
    IrU64 readU64(const RdnaOperand& operand);
    IrU64 readSignModifiedU64(const RdnaOperand& operand);
    std::array<IrU32, 2> readF64Bits(const RdnaOperand& operand);
    std::array<IrU32, 2> flushF64Bits(const std::array<IrU32, 2>& bits, std::uint32_t keepBit);
    IrValue& flushTinyF64Result(IrOpcode opcode, IrValue& lhs, IrValue& rhs, IrValue* addend, IrValue& result, std::uint32_t rounding);
    IrValue& nanResultF64(IrValue& lhs, IrValue& rhs, IrValue* addend, IrValue& result);
    IrU64 readF64(const RdnaOperand& operand);
    IrF32 readF16LaneAsF32(const RdnaOperand& operand, bool highLane, bool packed = false, bool nanPayloadUnused = false);
    IrF32 readF16AsF32(const RdnaOperand& operand, bool nanPayloadUnused = false);
    IrU32 readF16SourceBits(const RdnaOperand& operand);
    IrF32 readMixF32(const RdnaOperand& operand, bool nanPayloadUnused = false);
    IrF32 mixNanSourceF32(const RdnaOperand& operand, IrF32 value);
    IrU32 readU16LaneRaw(const RdnaOperand& operand, bool highLane);
    IrU32 readU16LaneAsU32(const RdnaOperand& operand, bool highLane, bool signExtend);
    IrU32 readU16AsU32(const RdnaOperand& operand, bool signExtend);
    IrU32 readF16LaneBits(const RdnaOperand& operand, bool highLane);
    std::array<IrU32, 2> extractU64(IrU64 value);
    void writeU32Pair(const RdnaOperand& operand, const std::array<IrU32, 2>& value);
    IrU32 conditionBit(const RdnaOperand& operand);
    IrU1 readMask(const RdnaOperand& operand, bool wide = false);
    IrU1 readMaskValid(const RdnaOperand& operand);
    static bool maskLanesExact(const RdnaOperand& operand);
    std::array<IrU32, 2> writeMask(const RdnaOperand& operand, IrU1 value, bool write64 = false);
    void writeMaskLanes(const RdnaOperand& operand, IrU1 lane, IrU1 valid);
    void writeCompareResult(const RdnaOperand& operand, IrU1 value);
    MemoryFlags addMemoryInfo(const MemoryInfo& memory, std::uint32_t pc);
    bool floatAtomicFlush(IrOpcode opcode) const;
    ExportFlags addExportInfo(const RdnaInstruction& inst);
    AddressOperands readBufferAddr64(const RdnaInstruction& inst);
    AddressOperands readAddressOperands(const RdnaInstruction& inst, std::uint32_t firstSource);
    IrU32 getResourceDword(std::uint32_t index, std::uint32_t dword);
    IrValue* getBufferResource(const MemoryInfo& memory);
    IrValue* getAddressResource(IrValue* low, IrValue* high);
    IrValue* getScalarAddressResource(std::uint32_t base);
    IrValue* getImageResource(const MemoryInfo& memory);
    IrValue* getSamplerResource(const MemoryInfo& memory);
    IrValue* makeImageAddress(const RdnaInstruction& inst, const RdnaOperand& base, std::uint32_t groupFragment = 0u);
    IrValue* constructU32x4(const RdnaOperand& base, std::uint32_t count);
    void writeImageComponents(const RdnaOperand& dst, IrValue* value, const MemoryInfo& memory, std::uint32_t componentLimit);
    BufferAddress readBufferAddress(const RdnaInstruction& inst);
    IrU32 widenSubdword(IrValue* value, std::uint32_t bits, bool sign);
    IrValue* narrowSubdword(IrU32 value, std::uint32_t bits);
    bool sLoad(const RdnaInstruction& inst, bool raw);
    bool sStore(const RdnaInstruction& inst, bool raw);
    bool sAtomic(const RdnaInstruction& inst, bool raw, IrOpcode opcode);
    bool sScratch(const RdnaInstruction& inst, bool store);
    bool sScratchLoad(const RdnaInstruction& inst);
    bool sScratchStore(const RdnaInstruction& inst);
    bool bufferLoad(const RdnaInstruction& inst);
    void bufferLoadToLds(const RdnaInstruction& inst, const MemoryInfo& memory, IrOpcode opcode, IrValue* resource, const BufferAddress& address);
    bool bufferLoadFormatD16(const RdnaInstruction& inst);
    IrValue* bufferPreviousValue(const RdnaInstruction& inst, const MemoryInfo& memory);
    bool bufferStoreFormatD16(const RdnaInstruction& inst);
    bool bufferStore(const RdnaInstruction& inst);
    bool bufferAtomic(const RdnaInstruction& inst, IrOpcode opcode);
    bool imageAtomic(const RdnaInstruction& inst, IrOpcode opcode);
    bool dsAtomic(const RdnaInstruction& inst, IrOpcode opcode, bool returnsValue);
    bool dsSrc264(const RdnaInstruction& inst, IrOpcode opcode);
    bool dsWrxchg2(const RdnaInstruction& inst);
    bool flatLoad(const RdnaInstruction& inst);
    bool flatStore(const RdnaInstruction& inst);
    bool flatAtomic(const RdnaInstruction& inst, IrOpcode opcode);
    bool imageGetResinfo(const RdnaInstruction& inst);
    bool imageGetLod(const RdnaInstruction& inst);
    bool imageLoad(const RdnaInstruction& inst);
    bool imageBy(const RdnaInstruction& inst);
    bool imageMsaaLoad(const RdnaInstruction& inst);
    bool imageStore(const RdnaInstruction& inst);
    bool imageSample(const RdnaInstruction& inst);
    bool imageGather(const RdnaInstruction& inst);
    bool imageBvhIntersectRay(const RdnaInstruction& inst);
    IrValue* loadSharedU32(std::uint32_t width, IrU32 address, const MemoryInfo& memory, std::uint32_t pc);
    IrValue* extractSharedU32(IrValue* value, std::uint32_t width, std::uint32_t index);
    void writeSharedU32(std::uint32_t width, IrU32 address, const std::array<IrValue*, 4>& values, const MemoryInfo& memory, std::uint32_t pc);
    IrU32 dsAddress(const RdnaInstruction& inst);
    bool dsRead(const RdnaInstruction& inst);
    bool dsRead2(const RdnaInstruction& inst);
    bool dsWrite(const RdnaInstruction& inst);
    bool dsWrite2(const RdnaInstruction& inst);
    bool dsSrc2(const RdnaInstruction& inst, IrOpcode opcode);
    bool dsAtomic2(const RdnaInstruction& inst, IrOpcode opcode, bool returnsValue);
    bool dsAtomic64(const RdnaInstruction& inst, IrOpcode opcode, bool returnsValue);
    bool dsCondxchg32(const RdnaInstruction& inst);
    bool dsAppendConsume(const RdnaInstruction& inst, IrOpcode opcode);
    bool dsOrderedCount(const RdnaInstruction& inst);
    bool dsAddtid(const RdnaInstruction& inst, bool write);
    bool globalAddtid(const RdnaInstruction& inst, bool write);
    bool dsSwizzleB32(const RdnaInstruction& inst);
    bool dsBpermuteB32(const RdnaInstruction& inst);
    bool dsPermuteB32(const RdnaInstruction& inst);
    IrF32 selectF32(IrU1 condition, IrF32 trueValue, IrF32 falseValue);
    IrU32 orderF16Bits(const IrU32& bits);
    IrU32 minKeyF16Bits(const IrU32& bits);
    IrU32 maxKeyF16Bits(const IrU32& bits);
    IrU32 minMaxF16Pair(bool maxValue, const IrU32& lhs, const IrU32& rhs);
    IrU32 convertF32ToU32Saturated(IrF32 value, float upperBound, float safeUpper, std::uint32_t highResult);
    IrU32 convertF32ToI32Saturated(IrF32 value, float lowerBound, float upperBound, float safeUpper, std::uint32_t lowerResult, std::uint32_t upperResult);
    IrU32 convertFlooredF32ToI32(IrF32 source, IrF32 floored);
    bool directedF32Rounding() const;
    IrF32 convertMagnitudeToF32Directed(IrU32 magnitude, IrU32 signBits, std::uint32_t rounding, IrF32 native);
    IrF32 convertU32ToF32(IrU32 source);
    IrF32 convertS32ToF32(IrU32 source);
    IrU32 packU16Lanes(IrU32 low, IrU32 high);
    void emitCompareResult(const RdnaInstruction& inst, IrU1 value, bool scalar, bool cmpx);
    void emitCompareConstant(const RdnaInstruction& inst, bool value, bool scalar, bool cmpx);
    void emitIntegerCompare(const RdnaInstruction& inst, IrOpcode opcode, IrType type, bool scalar, bool cmpx);
    void emitInteger16Compare(const RdnaInstruction& inst, IrOpcode opcode, bool signedValue, bool cmpx);
    void emitFloatCompare(const RdnaInstruction& inst, IrOpcode opcode, bool half, bool cmpx, bool swap = false);
    IrU1 floatCompareWithConstant(IrOpcode opcode, IrU32 variableBits, std::uint32_t constant);
    IrU1 floatCompareKeepingDenormals(IrOpcode opcode, IrU32 lhsBits, IrU32 rhsBits);
    void emitInteger64Order(const RdnaInstruction& inst, bool signedValue, bool swap, bool negate, bool cmpx);
    void emitFloatOrderedCompare(const RdnaInstruction& inst, bool ordered, bool half, bool cmpx);
    void emitFloatClassCompare(const RdnaInstruction& inst, bool cmpx);
    IrU1 float64IsNan(const std::array<IrU32, 2>& bits);
    IrU64 float64OrderKey(const std::array<IrU32, 2>& bits);
    void emitFloat64Compare(const RdnaInstruction& inst, bool less, bool equal, bool greater, bool unordered, bool cmpx);
    void emitFloat64ClassCompare(const RdnaInstruction& inst, bool cmpx);
    void vCvtF32Ubyte(const RdnaInstruction& inst, std::uint32_t byteIndex);
    void vCvtF32U32(const RdnaInstruction& inst);
    void vCvtF32I32(const RdnaInstruction& inst);
    void vCvtU32F32(const RdnaInstruction& inst);
    void vCvtI32F32(const RdnaInstruction& inst);
    void vCvtF16F32(const RdnaInstruction& inst);
    void vCvtF32F16(const RdnaInstruction& inst);
    void vCvtF1616(const RdnaInstruction& inst, bool signedValue);
    void vCvt16F16(const RdnaInstruction& inst, bool signedValue);
    void vCvtRpiI32F32(const RdnaInstruction& inst);
    void vCvtFlrI32F32(const RdnaInstruction& inst);
    void vFrexpExpI32F32(const RdnaInstruction& inst);
    void vCvtOffF32I4(const RdnaInstruction& inst);
    void vCvtPkrtzF16F32(const RdnaInstruction& inst);
    void vCvtPknormF32(const RdnaInstruction& inst, bool signedValue);
    void vCvtPkU8F32(const RdnaInstruction& inst);
    void vPackB32F16(const RdnaInstruction& inst);
    bool packedFloat16(const RdnaInstruction& inst, IrOpcode opcode, bool accumulator, bool quietSnan);
    bool float16Unary(const RdnaInstruction& inst, IrOpcode opcode);
    std::pair<IrF32, IrU1> unaryFloatSpecials(IrOpcode opcode, IrF32 argument, IrF32 result);
    bool vDivFixupF16(const RdnaInstruction& inst);
    bool float16Binary(const RdnaInstruction& inst, IrOpcode opcode, bool reverse);
    bool float16Ternary(const RdnaInstruction& inst, IrOpcode opcode, bool accumulator, bool mix);
    bool float16Native(const RdnaInstruction& inst, IrOpcode opcode, const RdnaOperand& lhsOperand, const RdnaOperand& rhsOperand);
    IrU32 float16BinaryNan(const RdnaInstruction& inst, IrOpcode opcode, bool reverse, IrU32 result);
    bool float16NativeFma(const RdnaInstruction& inst, bool accumulator);
    IrU32 fmaF16NanBits(const std::array<IrU32, 3>& sources, bool flushInputs);
    IrF32 fmaF16RoundedToOdd(IrF32 lhs, IrF32 rhs, IrF32 addend);
    IrF32 directedF16Result(IrOpcode opcode, const IrF32& lhs, const IrF32& rhs, const IrF32* addend);
    IrF32 floatUnaryValue(const RdnaInstruction& inst, IrOpcode opcode);
    bool floatUnary(const RdnaInstruction& inst, IrOpcode opcode);
    bool floatUnaryClampInfinity(const RdnaInstruction& inst, IrOpcode opcode);
    bool floatUnaryZeroInfinity(const RdnaInstruction& inst, IrOpcode opcode);
    bool legacyMinMaxF32(const RdnaInstruction& inst, IrOpcode compare);
    bool floatBinary(const RdnaInstruction& inst, IrOpcode opcode, bool reverse);
    bool floatTernary(const RdnaInstruction& inst, IrOpcode opcode, bool accumulator, bool mix);
    IrValue* directedF32(IrValue& delta, IrValue& coordinate, IrValue& base, bool productZeroSign = false);
    IrValue& mulF32(IrValue& lhs, IrValue& rhs);
    void interpolateF32(const RdnaInstruction& inst, std::uint32_t deltaParameter, IrValue& addend);
    void writeInterpolatedF32(const RdnaInstruction& inst, IrValue& result);
    bool ieeeMinMaxF32(const RdnaInstruction& inst, IrOpcode opcode);
    bool minMaxF16(const RdnaInstruction& inst, IrOpcode opcode);
    bool vDivScaleF32(const RdnaInstruction& inst);
    bool vDivFmasF32(const RdnaInstruction& inst);
    bool vDivFixupF32(const RdnaInstruction& inst);
    bool vFrexpMantF32(const RdnaInstruction& inst);
    bool vFmaLegacyF32(const RdnaInstruction& inst, bool accumulate);
    bool vLdexpF32(const RdnaInstruction& inst);
    IrU32 readF16Bits(const RdnaOperand& operand);
    IrU32 normF16(IrU32 bits, bool signedValue);
    IrU32 normF32(IrU32 bits, bool signedValue);
    bool vLdexpF16(const RdnaInstruction& inst);
    bool vFrexpF16(const RdnaInstruction& inst, bool exponent);
    bool vCvtNormF16(const RdnaInstruction& inst, bool signedValue);
    bool vCvtPknormF16(const RdnaInstruction& inst, bool signedValue);
    bool vSatPkU8I16(const RdnaInstruction& inst);
    bool vMulLegacyF32(const RdnaInstruction& inst);
    bool vMullitF32(const RdnaInstruction& inst);
    void emitFloat16ClassCompare(const RdnaInstruction& inst, bool cmpx);
    bool float64Operation(const RdnaInstruction& inst, IrOpcode opcode);
    bool minMaxF64(const RdnaInstruction& inst, IrOpcode opcode);
    bool float64Unary(const RdnaInstruction& inst, IrOpcode opcode, bool clampInfinity = false);
    bool vCvtF64F32(const RdnaInstruction& inst);
    void writeF64Result(const RdnaOperand& operand, IrValue& value);
    bool vDivScaleF64(const RdnaInstruction& inst);
    bool vDivFmasF64(const RdnaInstruction& inst);
    bool vDivFixupF64(const RdnaInstruction& inst);
    bool vDot2cF32F16(const RdnaInstruction& inst);
    bool vDot2F32F16(const RdnaInstruction& inst);
    bool float16Dot2(const RdnaInstruction& inst, const RdnaOperand& lhs, const RdnaOperand& rhs, IrU32 accumulator);
    bool vCubeidF32(const RdnaInstruction& inst);
    bool vCubescF32(const RdnaInstruction& inst);
    bool vCubetcF32(const RdnaInstruction& inst);
    bool vCubemaF32(const RdnaInstruction& inst);
    bool floatCube(const RdnaInstruction& inst, std::uint32_t resultKind);
    bool integer16Shift(const RdnaInstruction& inst, IrOpcode opcode, bool arithmetic);
    bool integer16Binary(const RdnaInstruction& inst, IrOpcode opcode, bool sign);
    IrU32 readU16Factor(const RdnaOperand& operand, bool highHalf, bool negate);
    bool vMulLoU16(const RdnaInstruction& inst);
    bool vPkMulLoU16(const RdnaInstruction& inst);
    bool integer16Mad(const RdnaInstruction& inst, bool sign, bool wide);
    IrU32 saturateU16Result(const RdnaInstruction& inst, const IrU32& value, bool sign);
    IrU32 wideAdd(const RdnaInstruction& inst, const IrU32& low, const IrU32& high, const IrU32& addend, bool sign);
    bool vAddSubNcI32(const RdnaInstruction& inst, bool subtract);
    bool integer16Ternary(const RdnaInstruction& inst, IrOpcode opcode, bool sign);
    bool vMed3I16(const RdnaInstruction& inst);
    bool packedInteger16Shift(const RdnaInstruction& inst, IrOpcode opcode, bool arithmetic);
    bool packedInteger16Binary(const RdnaInstruction& inst, IrOpcode opcode, bool sign);
    IrU32 saturateInteger16(const RdnaOperand& destination, IrU32 value, bool sign);
    bool packedInteger16Mad(const RdnaInstruction& inst, bool sign);
    bool packedInteger16MinMax(const RdnaInstruction& inst, IrOpcode opcode, bool sign);
    IrU32 readPackedU16Source(const RdnaOperand& operand);
    bool packedInteger16Native(const RdnaInstruction& inst, IrOpcode opcode, std::uint32_t first, std::uint32_t second);
    bool sU64Mask(const RdnaInstruction& inst, IrOpcode logicalOpcode, IrOpcode bitOpcode, bool negateRhs, bool negateResult, bool unary);
    IrU1 maskBinary(const RdnaInstruction& inst, IrOpcode opcode, bool negateRhs, bool negateResult, bool wide);
    template <typename TWord>
    bool sU32Mask(const RdnaInstruction& inst, IrOpcode logicalOpcode, bool binary, bool negateRhs, bool negateResult, TWord&& word);
    bool simpleInteger(const RdnaInstruction& inst, IrOpcode opcode, IrType type, bool reverse, bool maskShiftCount, bool updateScc);
    bool composedIntegerBinary(const RdnaInstruction& inst, IrOpcode opcode, bool negateRhs, bool negateResult, bool updateScc);
    bool vAndOrB32(const RdnaInstruction& inst);
    bool vOr3B32(const RdnaInstruction& inst);
    bool vXor3B32(const RdnaInstruction& inst);
    bool sFfI32B64(const RdnaInstruction& inst, bool zero);
    bool vFfbh32(const RdnaInstruction& inst, bool sign);
    bool sFlbitI32B64(const RdnaInstruction& inst, bool sign);
    bool integer24(const RdnaInstruction& inst, bool sign, bool addend, bool high = false);
    bool vMad64x32(const RdnaInstruction& inst, bool sign);
    bool vSadU32(const RdnaInstruction& inst);
    IrU32 byteSad(const IrU32& lhs, const IrU32& rhs, std::uint32_t fieldBits, bool masked);
    bool subwordSad(const RdnaInstruction& inst, std::uint32_t fieldBits, std::uint32_t sumShift, bool masked);
    bool vQsadU8(const RdnaInstruction& inst, bool masked, bool wide);
    bool vAdd3U32(const RdnaInstruction& inst);
    bool sBitsetB32(const RdnaInstruction& inst, bool set);
    bool sBitsetB64(const RdnaInstruction& inst, bool set);
    bool vBcntU32B32(const RdnaInstruction& inst);
    bool vMbcntU32B32(const RdnaInstruction& inst, bool low);
    bool sBitreplicateB64B32(const RdnaInstruction& inst);
    bool sQuadmask(const RdnaInstruction& inst, bool wide);
    bool sMovrel(const RdnaInstruction& inst);
    IrU32 readRelativeScalar(std::uint32_t base, IrValue& offset);
    void writeRelativeScalar(std::uint32_t base, IrValue& offset, IrU32 value);
    bool bfmB32(const RdnaInstruction& inst);
    IrU32 rightMask32(IrU32 count);
    IrU64 rightMask64(IrU32 count);
    IrU32 extractBits32(IrU32 source, IrU32 offset, IrU32 rawCount, bool sign);
    bool sBfmB64(const RdnaInstruction& inst);
    bool sBfeU32(const RdnaInstruction& inst, bool sign);
    bool sBfeU64(const RdnaInstruction& inst, bool sign);
    bool vBfeU32(const RdnaInstruction& inst, bool sign);
    bool vBfiB32(const RdnaInstruction& inst);
    bool sBitcmpB32(const RdnaInstruction& inst, bool expected);
    bool sBitcmpB64(const RdnaInstruction& inst, bool expected);
    bool vAlignbitB32(const RdnaInstruction& inst);
    bool vAlignbyteB32(const RdnaInstruction& inst);
    bool vLshlAddU32(const RdnaInstruction& inst);
    bool vAddLshlU32(const RdnaInstruction& inst);
    bool vPermB32(const RdnaInstruction& inst);
    bool vLerpU8(const RdnaInstruction& inst);
    bool vXadU32(const RdnaInstruction& inst);
    bool vLshlOrB32(const RdnaInstruction& inst);
    bool integerDot(const RdnaInstruction& inst, std::uint32_t elementBits, bool sign, bool accumulator);
    bool vCndmaskB32(const RdnaInstruction& inst);
    bool packB16(const RdnaInstruction& inst, bool high0, bool high1);
    bool vCvtPk16I32(const RdnaInstruction& inst, bool sign);
    void sSubvectorLoop(const RdnaInstruction& inst, bool begin);
    void sSaveexec(const RdnaInstruction& inst, IrOpcode operation, bool negateExec, bool negateSource, bool write64, bool negateResult = false, bool writeResult = false);
    void addU32(const RdnaInstruction& inst, bool vector, bool useCarryIn);
    void subU32(const RdnaInstruction& inst, bool vector, bool reverse);
    void subbU32(const RdnaInstruction& inst, bool vector, bool reverse);
    bool vAddSubNcU32(const RdnaInstruction& inst, bool subtract, bool reverse);
    void sAbsdiffI32(const RdnaInstruction& inst);
    void sAddSubI32(const RdnaInstruction& inst, bool subtract);
    void sLshlAddU32(const RdnaInstruction& inst, std::uint32_t shiftAmount);
    void scalarMinMax32(const RdnaInstruction& inst, IrOpcode valueOpcode, IrOpcode compareOpcode);
    void emitControlNop();
    void emitWaitcnt(bool stores = false);
    void sBarrier();
    void sSendmsg(const RdnaInstruction& inst);
    void sTtracedata();
    void sInstPrefetch();
    void sGetpcB64(const RdnaInstruction& inst);
    void sSwappcB64(const RdnaInstruction& inst);
    void sCselectB32(const RdnaInstruction& inst);
    void scalarSelect64(const RdnaInstruction& inst, const RdnaOperand& falseSource);
    void scalarSelectMask64(const RdnaInstruction& inst);
    void movB32(const RdnaInstruction& inst, bool applyFloatModifiers);
    void sMovB64(const RdnaInstruction& inst);
    void sWqm(const RdnaInstruction& inst, bool wide);
    void vMovrelsB32(const RdnaInstruction& inst);
    void vMovreldB32(const RdnaInstruction& inst);
    void vMovrelsdB32(const RdnaInstruction& inst, bool split, bool swap);
    void vSwapB32(const RdnaInstruction& inst);
    IrU32 readRelativeVector(const RdnaOperand& base, IrValue& offset, const char* name);
    void writeRelativeVector(const RdnaOperand& base, IrValue& offset, IrU32 value, const char* name, IrValue* enable = nullptr);
    void vReadfirstlaneB32(const RdnaInstruction& inst);
    void vReadlaneB32(const RdnaInstruction& inst);
    void vWritelaneB32(const RdnaInstruction& inst);
    void vPermlane16B32(const RdnaInstruction& inst, bool x16);
    void vInterpP1F32(const RdnaInstruction& inst);
    void vInterpP2F32(const RdnaInstruction& inst);
    void vInterpMovF32(const RdnaInstruction& inst);
    std::uint32_t interpolationModeF16(const RdnaInstruction& inst) const;
    IrF32 interpolationParameterF16(const RdnaInstruction& inst, std::uint32_t mode);
    void vInterpP1F16(const RdnaInstruction& inst);
    void vInterpP2F16(const RdnaInstruction& inst);
    void eXP(const RdnaInstruction& inst);
    bool emitScalar(const RdnaInstruction& inst);
    void setRounding(const RoundingState& state);
    void writeRounding(const RdnaInstruction& inst);
    void checkRoundingUse(const RdnaInstruction& inst) const;
    bool emitVector(const RdnaInstruction& inst);
    std::uint32_t f32DenormalFlushFor(const RdnaInstruction& inst) const;
    bool flushesInHardware(const RdnaInstruction& inst) const;
    bool emitInterpolation(const RdnaInstruction& inst);
    bool emitMemory(const RdnaInstruction& inst);
    [[nodiscard]] bool hostInterpolated(std::uint32_t input) const { return !fragmentShaderBarycentricEnabled || (input < 32u && (hostInterpolatedInputs >> input & 1u) != 0u); }

    std::uint32_t bufferLdsBytes = 0u;
    bool bufferLoadsIgnorePrevious = false;
    IrProgram& program;
    const ShaderPixelInputInfo* pixelInput = nullptr;
    bool smallComputeSubgroup = false;
    bool fragmentShaderBarycentricEnabled = false;
    std::uint32_t hostInterpolatedInputs = 0;
    std::optional<ShaderFloatMode> floatMode;
    std::optional<ShaderFloatMode> declaredFloatMode;
    RoundingState rounding;
    bool ieeeMode = false;
    bool nativeFloat16 = false;
    bool nativeFloat16Fma = false;
    bool float16HostNans = false;
    bool nativeInteger16 = false;
    IrBuilder ir;
    IrBlock& block;
    IrU1 instructionBranchCondition;
    RdnaOpcode currentOpcode = RdnaOpcode::Unknown;
    std::uint32_t f32DenormalFlush = 0u;
    bool float32FlushToZero = false;
    bool float32FlushDeclared = false;
    bool float32DenormPreserve = false;
    bool float64 = false;
    std::uint32_t currentProgramCounter = 0;
    std::uint32_t currentVectorLimit = 1;
    std::uint32_t sharedVectorBase = 0;
    std::uint32_t sharedVectorCount = 0;
    const RdnaInstruction* currentInstruction = nullptr;
    std::bitset<256> vectorsRead;
    bool relativeVectorRead = false;
    bool execLowInactive = false;
    bool execHighInactive = false;
    bool nanFast = false;
    IrValue* nanSeen = nullptr;
    std::uint32_t nanRegion = 0;
};

// Debug aid: APS5_PROBE=<pc hex>:<vgpr>[:<shift>] copies VGPR <vgpr> into v255 right after the
// instruction at <pc> is translated, and every image store then writes (v255 >> shift) instead of its
// data, so a dumped output image is a per-lane trace of that register.
struct DebugProbe {
    bool enabled = false;
    std::uint32_t programCounter = 0;
    std::uint32_t vgpr = 0;
    std::uint32_t shift = 0;
};
[[nodiscard]] DebugProbe DebugProbeConfig();

}

#endif
