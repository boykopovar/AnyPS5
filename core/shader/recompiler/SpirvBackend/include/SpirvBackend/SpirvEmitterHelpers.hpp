#ifndef CORE_SHADER_RECOMPILIER_SPIRVBACKEND_INCLUDE_SPIRVBACKEND_SPIRVEMITTERHELPERS_HPP
#define CORE_SHADER_RECOMPILIER_SPIRVBACKEND_INCLUDE_SPIRVBACKEND_SPIRVEMITTERHELPERS_HPP

#include "SpirvBackend/SpirvEmitterState.hpp"
#include "SpirvBackend/SpirvMemory/SpirvSubgroup.hpp"
#include "Optimization/BindingAllocator.hpp"
#include <array>
#include <string>

namespace ShaderRecompiler {

[[noreturn]] void FailEmit(const std::string& reason);
IrShaderStage StageOf(const SpirvEmitterState& state);
const ShaderVertexInputInfo& VertexInfo(const SpirvEmitterState& state);
const ShaderPixelInputInfo& PixelInfo(const SpirvEmitterState& state);
const ShaderWorkgroupInputInfo* ShaderWorkgroupInput(const SpirvEmitterState& state);
std::array<std::uint32_t, 3> WorkgroupLocalSize(const ShaderWorkgroupInputInfo& workgroup, bool computeDerivatives, bool spannedWave, std::uint32_t laneCount, std::uint32_t splitWaves = 1u);
std::array<std::uint32_t, 3> WholeWaveLocalSize(const std::array<std::uint32_t, 3>& size, std::uint32_t waveSize);
std::array<std::uint32_t, 3> WorkgroupLocalSize(const SpirvEmitterState& state, const ShaderWorkgroupInputInfo& workgroup);
bool OrderedLdsLanesActive(std::uint32_t waveSize, std::uint32_t hostSubgroupSize, std::uint32_t laneCount);
bool OrderedLdsLanesActive(const SpirvEmitterState& state);
bool OrderedWriteExchangeActive(const SpirvEmitterState& state);
std::uint32_t OrderedLdsScratchDwords(const ShaderWorkgroupInputInfo& workgroup, std::uint32_t waveSize, std::uint32_t hostSubgroupSize, std::uint32_t laneCount, bool computeDerivatives, bool spannedWave, bool hasOrderedExchange, IrShaderStage stage);
std::uint32_t MeshWindowInvocations(const SpirvEmitterState& state);
const RdnaImageDimensionInfo& RdnaImageDimensionInfoFor(RdnaImageDimension dimension);
std::uint32_t TypeVoid(SpirvEmitterState& state);
std::uint32_t TypeBool(SpirvEmitterState& state);
std::uint32_t TypeBoolVector(SpirvEmitterState& state, std::uint32_t components);
std::uint32_t TypeU8(SpirvEmitterState& state);
std::uint32_t TypeU32(SpirvEmitterState& state);
std::uint32_t TypeU64(SpirvEmitterState& state);
std::uint32_t TypeScalarU64(SpirvEmitterState& state);
std::uint32_t TypeU32Pair(SpirvEmitterState& state);
std::uint32_t TypeI32(SpirvEmitterState& state);
std::uint32_t TypeI32Pair(SpirvEmitterState& state);
std::uint32_t TypeF32(SpirvEmitterState& state);
std::uint32_t TypeU32Vector(SpirvEmitterState& state, std::uint32_t components);
std::uint32_t TypeU32Composite(SpirvEmitterState& state, std::uint32_t components);
std::uint32_t TypeI32Vector(SpirvEmitterState& state, std::uint32_t components);
std::uint32_t TypeF32Vector(SpirvEmitterState& state, std::uint32_t components);
std::uint32_t TypePointer(SpirvEmitterState& state, std::uint32_t storageClass, std::uint32_t pointee);
std::uint32_t TypeFunction(SpirvEmitterState& state);
std::uint32_t TypeStorageBufferPointer(SpirvEmitterState& state);
std::uint32_t TypeStorageBufferElementPointer(SpirvEmitterState& state);
std::uint32_t TypeStorageBufferU64Pointer(SpirvEmitterState& state);
std::uint32_t TypeStorageBufferU64ElementPointer(SpirvEmitterState& state);
std::uint32_t TypeStorageBufferU8Block(SpirvEmitterState& state);
std::uint32_t TypeStorageBufferU8Pointer(SpirvEmitterState& state);
std::uint32_t TypeStorageBufferU8ElementPointer(SpirvEmitterState& state);
std::uint32_t TypePhysicalU32Pointer(SpirvEmitterState& state);
std::uint32_t TypePushConstantElementPointer(SpirvEmitterState& state);
std::uint32_t TypeU32ArrayPointer(SpirvEmitterState& state, std::uint32_t storageClass, std::uint32_t dwords);
std::uint32_t TypeU32ElementPointer(SpirvEmitterState& state, std::uint32_t storageClass);
std::uint32_t TypeId(SpirvEmitterState& state, IrType type);
std::uint32_t GlslStd450(SpirvEmitterState& state);
std::uint32_t PixelParameterLocation(const SpirvEmitterState& state, std::uint32_t attr);
bool PixelParameterIsFlat(const SpirvEmitterState& state, std::uint32_t attr);
bool PixelParameterIsCustom(const SpirvEmitterState& state, std::uint32_t attr);
bool PixelParameterIsDefault(const SpirvEmitterState& state, std::uint32_t attr);
bool PixelParameterIsLinear(const SpirvEmitterState& state, std::uint32_t attr);
VertexInputScalarKind VertexParameterScalarKind(const SpirvEmitterState& state, std::uint32_t location);
std::uint32_t VertexParameterComponentCount(const SpirvInputBinding& input);
std::uint32_t VertexParameterScalarType(SpirvEmitterState& state, VertexInputScalarKind kind);
std::uint32_t OutputVariableForExport(const SpirvEmitterState& state, const ExportInfo& exp);
std::uint32_t ConstantU32(SpirvEmitterState& state, std::uint32_t value);
std::uint32_t EmitSubgroupLocalInvocationId(SpirvEmitterState& state);
[[noreturn]] void ExitDescriptorBindingFailure(const SpirvEmitterState& state, DescriptorBindingKind kind, std::uint32_t resource, const char* reason);
std::uint32_t ResourceForDescriptor(const SpirvEmitterState& state, DescriptorBindingKind kind, std::uint32_t resource);
std::uint32_t DescriptorElementPointer(SpirvEmitterState& state, std::uint32_t resultPtrType, std::uint32_t variableId, std::uint32_t arrayIndex, DescriptorBindingKind kind, std::uint32_t resource, const char* variableName);
std::uint32_t ImageScalarType(SpirvEmitterState& state, IrTextureNumericClass numericClass);
std::uint32_t ImageVectorType(SpirvEmitterState& state, IrTextureNumericClass numericClass, std::uint32_t components);
std::uint32_t ImageType(SpirvEmitterState& state, const ImageResource& image);
std::uint32_t ImageViewSizeType(SpirvEmitterState& state, RdnaImageDimension dimension);
std::uint32_t LoadSampledImageDescriptor(SpirvEmitterState& state, std::uint32_t resource);
std::uint32_t LoadSamplerDescriptor(SpirvEmitterState& state, std::uint32_t sampler);
std::uint32_t MakeSampledImage(SpirvEmitterState& state, std::uint32_t resource, std::uint32_t sampler);
void DecorateTableNonUniform(SpirvEmitterState& state, std::uint32_t id);
bool TablePointSampled(const ImageResource& image);
bool TableModeEmitted(const ImageResource& mode);
std::uint32_t StorageImageDescriptorPointer(SpirvEmitterState& state, std::uint32_t resource);
std::uint32_t EmitStorageImageRead(SpirvEmitterState& state, std::uint32_t resource, std::uint32_t coord, std::uint32_t sample);
void EmitStorageImageWrite(SpirvEmitterState& state, std::uint32_t resource, std::uint32_t mipLod, std::uint32_t coord, std::uint32_t texel, std::uint32_t sample);
std::uint32_t ExecutionModelForStage(IrShaderStage stage);
std::uint32_t ConstantI32(SpirvEmitterState& state, std::int32_t value);
std::uint32_t ConstantF32(SpirvEmitterState& state, std::uint32_t bits);
std::uint32_t FloatBits(float value);
std::uint32_t ConstantF32Value(SpirvEmitterState& state, float value);
std::uint32_t ConstantBool(SpirvEmitterState& state, bool value);
std::uint32_t ConstantU64(SpirvEmitterState& state, std::uint64_t value);
std::uint32_t ConstantU32CompositeZero(SpirvEmitterState& state, std::uint32_t components);
std::uint32_t DefineInterfaceVariable(SpirvEmitterState& state, std::uint32_t type, std::uint32_t storage, const char* name);
void CheckBindings(const IrProgram& program, const CompiledBindingLayout& bindings);
void EmitBaseHeader(SpirvModule& module, const IrProgram& program, bool deviceAddressStore = false);
void DefineInputs(SpirvEmitterState& state);
void DefineOutputs(SpirvEmitterState& state);
void DefineDescriptors(SpirvEmitterState& state);
void DefineModule(SpirvEmitterState& state);
void DefineTessellationInterfaces(SpirvEmitterState& state);
void DefineTessellationExecutionModes(SpirvEmitterState& state);
void DefineMeshOutputs(SpirvEmitterState& state);
void EmitMeshEntryPoint(SpirvEmitterState& state);
void EmitMeshAllocate(SpirvValueEmitContext& ctx, const IrValue& inst);
std::uint32_t MeshOutputPointer(SpirvEmitterState& state, StageOutputKind kind, std::uint32_t index = 0);
std::uint32_t MeshPrimitivePointer(SpirvEmitterState& state);
DppTargetLane EmitDppGroupPermTargetLane(SpirvEmitterState& state, std::uint32_t subid, std::uint32_t control, std::uint32_t laneBits);
DppTargetLane EmitDppRowShiftTargetLane(SpirvEmitterState& state, std::uint32_t subid, std::uint32_t amount, bool left);
DppTargetLane EmitDppRowRotateRightTargetLane(SpirvEmitterState& state, std::uint32_t subid, std::uint32_t amount);
DppTargetLane EmitDppMirrorTargetLane(SpirvEmitterState& state, std::uint32_t subid, bool halfRow);
DppTargetLane EmitDppTargetLane(SpirvEmitterState& state, std::uint32_t control);
std::uint32_t InputVariableForKind(const SpirvEmitterState& state, StageInputKind kind);
bool OrderedPixelShader(const SpirvEmitterState& state);
void FlushColorTargetMerge(SpirvEmitterState& state);
bool CountsSurvivingSamples(const SpirvEmitterState& state);
void EmitSurvivingSampleCount(SpirvEmitterState& state);
const SpirvInputBinding* SpirvInputBindingForParameter(const SpirvEmitterState& state, std::uint32_t location);
std::uint32_t EmitVertexParameterComponentU32(SpirvEmitterState& state, const SpirvInputBinding& input, std::uint32_t component);
std::uint32_t EmitInputComponentU32(SpirvEmitterState& state, StageInputKind kind, std::uint32_t component);
std::uint32_t EmitLocalInvocationIndex(SpirvEmitterState& state);
std::uint32_t EmitBallotLaneActiveBool(SpirvEmitterState& state, std::uint32_t ballot, std::uint32_t lane);
std::uint32_t EmitSubgroupLaneActiveBool(SpirvEmitterState& state, std::uint32_t lane);
std::uint32_t EmitBinaryU32(SpirvEmitterState& state, std::uint32_t opcode, std::uint32_t lhs, std::uint32_t rhs);
std::uint32_t EmitShaderDataDwordLoad(SpirvEmitterState& state, std::uint32_t dwordIndex);
void EmitMemoryOffsets(SpirvEmitterState& state);
std::uint32_t LdsDwordCount(const SpirvEmitterState& state);
bool LdsInDeviceMemory(const SpirvEmitterState& state);
std::uint32_t LdsMemorySemantics(const SpirvEmitterState& state);
std::uint32_t LdsMemoryBarrierScope(const SpirvEmitterState& state);
void EmitLdsBufferBase(SpirvEmitterState& state);
bool ScratchPoolActive(const SpirvEmitterState& state);
bool ScratchInBuffer(const SpirvEmitterState& state);
std::uint32_t SplitMemoryDwords(const SpirvEmitterState& state);
void EmitSplitMemoryBases(SpirvEmitterState& state);
std::uint32_t ScratchPoolSlotDwords(const SpirvEmitterState& state);
void DefineScratchPool(SpirvEmitterState& state);
void EmitScratchPoolAcquire(SpirvEmitterState& state);
std::uint32_t EmitScratchPoolElementPointer(SpirvEmitterState& state, std::uint32_t index);
void EmitReturnReleasingScratch(SpirvEmitterState& state);
void VerifyScratchPoolReturns(const SpirvEmitterState& state, const std::vector<std::uint32_t>& words);
std::uint32_t EmitLdsLockPointer(SpirvEmitterState& state);
std::uint32_t EmitAtomicLockPointer(SpirvEmitterState& state, std::uint32_t index);
bool DemoteToHelperAvailable(const SpirvEmitterState& state);
std::uint32_t EmitLockSkipsInvocation(SpirvEmitterState& state);
std::uint32_t EmitGdsAtomicLockPointer(SpirvEmitterState& state);
std::uint32_t EmitQwordAtomicLockPointer(SpirvEmitterState& state, std::uint32_t guest);
std::uint32_t EmitLdsBufferU64Pointer(SpirvEmitterState& state, std::uint32_t index);
MemoryResourceAccess PrepareMemoryResourceAccess(SpirvEmitterState& state, const MemoryInfo& mem);
std::uint32_t EmitMemoryElementIndex(SpirvEmitterState& state, const MemoryResourceAccess& access, std::uint32_t rawIndex);
std::uint32_t EmitMemoryElementInBounds(SpirvEmitterState& state, const MemoryResourceAccess& access, std::uint32_t index);
bool InFunctionStorage(const SpirvEmitterState& state, ResourceKind kind);
std::uint32_t EmitMemoryElementPointer(SpirvEmitterState& state, const MemoryResourceAccess& access, std::uint32_t index);
std::uint32_t EmitValueOrZero(SpirvEmitterState& state, std::uint32_t condition, std::uint32_t value);
std::uint32_t LdsStorageDwords(const SpirvEmitterState& state);
bool LoadsSelectable(const SpirvEmitterState& state, const MemoryResourceAccess& access);
bool CoherentLoadNeedsBarrier(SpirvEmitterState& state);
void EmitCoherentLoadBarrier(SpirvEmitterState& state);
void EmitCoherentLoad(SpirvEmitterState& state, std::uint32_t value, std::uint32_t pointer, std::uint32_t memoryAccess);
std::uint32_t GuardedElementIndex(SpirvEmitterState& state, const MemoryResourceAccess& access, std::uint32_t condition, std::uint32_t index);
std::uint32_t EmitStorageBufferElementPointer(SpirvEmitterState& state, const MemoryResourceAccess& access, std::uint32_t index, std::uint32_t pointerType);
std::uint32_t EmitTBufferBitcastU32ToI32(SpirvEmitterState& state, std::uint32_t value);
bool IsSignedFormatComponent(SpirvFormatComponentType type);
std::uint32_t EmitUFloatToF32Bits(SpirvEmitterState& state, std::uint32_t raw, std::uint32_t bits);
std::uint32_t NormalizeFormatComponent(SpirvEmitterState& state, const SpirvBufferFormatInfo& info, std::uint32_t component, std::uint32_t raw);
std::uint32_t NormalizeFormatComponentWidth(SpirvEmitterState& state, SpirvFormatComponentType type, std::uint32_t bits, std::uint32_t raw);
std::uint32_t EmitD16FormatComponent(SpirvEmitterState& state, const SpirvBufferFormatInfo& info, std::uint32_t component, std::uint32_t raw);
std::uint32_t EmitFormatStoreComponent(SpirvEmitterState& state, const SpirvBufferFormatInfo& info, std::uint32_t component, std::uint32_t data, bool unormTiesUp = false);
std::uint32_t EmitTruncatedUnormStoreComponent(SpirvEmitterState& state, std::uint32_t data, std::uint32_t maximum);
std::uint32_t EmitD16StoreComponent(SpirvEmitterState& state, const SpirvBufferFormatInfo& info, std::uint32_t component, std::uint32_t half);
void EmitMemoryFence(SpirvEmitterState& state, std::uint32_t scope, std::uint32_t memorySemantics);
void EmitDeviceAtomicMemoryBarrier(SpirvEmitterState& state);
void EmitDeviceAtomicMemoryBarrier(SpirvEmitterState& state, std::uint32_t memorySemantics);
std::uint32_t EmitDsSwizzleTargetLane(SpirvEmitterState& state, std::uint32_t subid, std::uint32_t control);
std::uint32_t EmitAndConstant(SpirvEmitterState& state, std::uint32_t value, std::uint32_t mask);
std::uint32_t EmitShiftRightConstant(SpirvEmitterState& state, std::uint32_t value, std::uint32_t shift);
std::uint32_t EmitCompareU32Constant(SpirvEmitterState& state, std::uint32_t opcode, std::uint32_t value, std::uint32_t constant);
std::uint32_t EmitF32ToF16RtzBits(SpirvEmitterState& state, std::uint32_t f32);
std::uint32_t EmitMinMaxU32Value(SpirvEmitterState& state, std::uint32_t lhs, std::uint32_t rhs, bool maxValue);
std::uint32_t EmitMinMaxI32Value(SpirvEmitterState& state, std::uint32_t lhs, std::uint32_t rhs, bool maxValue);
F32NanSource& EmitF32NanSource(SpirvEmitterState& state, std::uint32_t value, bool fromFloat);
std::uint32_t EmitF32NanPredicate(SpirvEmitterState& state, F32NanSource& source);
std::uint32_t EmitF32NanDefaultPayload(SpirvEmitterState& state, F32NanSource& source);
F32Class EmitClassifyF32Bits(SpirvEmitterState& state, std::uint32_t bits);
F32Class EmitClassifyF32(SpirvEmitterState& state, std::uint32_t value);
std::uint32_t EmitClassMaskBitMatch(SpirvEmitterState& state, std::uint32_t mask, std::uint32_t bit, std::uint32_t classMatch);
std::uint32_t EmitClassMaskF32(SpirvEmitterState& state, std::uint32_t value, std::uint32_t mask);
std::uint32_t EmitMinMaxF32Value(SpirvEmitterState& state, std::uint32_t lhs, std::uint32_t rhs, bool maxValue);
std::uint32_t EmitTrigCycleF32(SpirvEmitterState& state, std::uint32_t src, bool preserveSignedZero);
void EmitF16DenormPreserve(SpirvEmitterState& state);
void EmitF64DenormPreserve(SpirvEmitterState& state);
std::uint32_t EmitF16BitsToF32(SpirvEmitterState& state, std::uint32_t bits);
std::uint32_t EmitF16BitsToF32AnyNan(SpirvEmitterState& state, std::uint32_t bits);
std::uint32_t EmitF16BitsToF32Decoded(SpirvEmitterState& state, std::uint32_t bits);
bool SignExtendedU32(const IrValue& root);
void EmitProgram(SpirvEmitterState& state);
void DefineGetBdaPointer(SpirvEmitterState& state);
void DefineDot2F32F16Function(SpirvEmitterState& state);
void DefineIntegerFloat64Functions(SpirvEmitterState& state);
void DefineTranscendentalFunctions(SpirvEmitterState& state);
std::uint32_t HardwareTranscendental32(SpirvEmitterState& state, IrOpcode opcode, std::uint32_t value);
bool ExactReciprocal();
std::uint32_t HardwareReciprocal32(SpirvEmitterState& state, std::uint32_t value, std::uint32_t fallback);
std::uint32_t HardwareRootReciprocal32(SpirvEmitterState& state, std::uint32_t value, std::uint32_t fallback);
std::uint32_t HardwareRoot32(SpirvEmitterState& state, std::uint32_t value, std::uint32_t fallback);
void EmitLabel(SpirvEmitterState& state, std::uint32_t label);
std::uint32_t Unary(SpirvEmitterState& state, std::uint32_t opcode, std::uint32_t type, std::uint32_t value);
std::uint32_t Binary(SpirvEmitterState& state, std::uint32_t opcode, std::uint32_t type, std::uint32_t lhs, std::uint32_t rhs);
std::uint32_t Select(SpirvEmitterState& state, std::uint32_t type, std::uint32_t condition, std::uint32_t trueValue, std::uint32_t falseValue);
bool IsOrderedConditionalExchange(const SpirvEmitterState& state, const IrValue& inst);
bool IsOrderedWriteExchangePair(const SpirvEmitterState& state, const IrValue& first, const IrValue& second);
void EmitOrderedWriteExchangePair(SpirvValueEmitContext& ctx, const IrValue& first, const IrValue& second);
std::uint32_t AtomicIncrement(SpirvEmitterState& state, std::uint32_t old, std::uint32_t limit);
std::uint32_t AtomicDecrement(SpirvEmitterState& state, std::uint32_t old, std::uint32_t limit);
std::uint32_t AtomicUSubSat(SpirvEmitterState& state, std::uint32_t old, std::uint32_t value);
std::uint32_t AtomicFloatMinMax(SpirvEmitterState& state, std::uint32_t old, std::uint32_t source, bool maxValue, bool flush);
std::uint32_t AtomicFloatCompareSwap(SpirvEmitterState& state, std::uint32_t old, std::uint32_t desired, std::uint32_t comparator, bool flush);

template<std::uint32_t TOpcode, IrType TValueType, typename... TArguments>
std::uint32_t EmitNative(SpirvEmitterState& state, TArguments... arguments) {
    const auto result = state.module.AllocateId();
    state.module.AddFunction(TOpcode, TypeId(state, TValueType), result, arguments...);
    return result;
}

template<std::uint32_t TOpcode, IrType TValueType, typename... TArguments>
std::uint32_t EmitGlsl(SpirvEmitterState& state, TArguments... arguments) {
    return EmitNative<spv::OpExtInst, TValueType>(state, GlslStd450(state), TOpcode, arguments...);
}

struct NestedRegionGuard {
    explicit NestedRegionGuard(SpirvEmitterState& state) : state(state) { ++state.nestedRegionDepth; }
    ~NestedRegionGuard() { --state.nestedRegionDepth; }
    NestedRegionGuard(const NestedRegionGuard&) = delete;
    NestedRegionGuard& operator=(const NestedRegionGuard&) = delete;
    SpirvEmitterState& state;
};

template<typename TFunction>
void EmitIfCondition(SpirvEmitterState& state, std::uint32_t condition, TFunction&& function) {
    const auto thenLabel = state.module.AllocateId();
    const auto mergeLabel = state.module.AllocateId();
    state.module.AddFunction(spv::OpSelectionMerge, mergeLabel, spv::SelectionControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, condition, thenLabel, mergeLabel);
    EmitLabel(state, thenLabel);
    {
        const NestedRegionGuard nested(state);
        function();
    }
    state.module.AddFunction(spv::OpBranch, mergeLabel);
    EmitLabel(state, mergeLabel);
}

template<typename TFunction>
std::uint32_t EmitValueOrDefaultIfCondition(SpirvEmitterState& state, std::uint32_t condition, std::uint32_t type, std::uint32_t defaultValue, TFunction&& function) {
    const auto entryLabel = state.currentLabel;
    const auto thenLabel = state.module.AllocateId();
    const auto mergeLabel = state.module.AllocateId();
    state.module.AddFunction(spv::OpSelectionMerge, mergeLabel, spv::SelectionControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, condition, thenLabel, mergeLabel);
    EmitLabel(state, thenLabel);
    std::uint32_t thenValue = 0u;
    {
        const NestedRegionGuard nested(state);
        thenValue = function();
    }
    const auto thenEnd = state.currentLabel;
    state.module.AddFunction(spv::OpBranch, mergeLabel);
    EmitLabel(state, mergeLabel);
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpPhi, type, value, thenValue, thenEnd, defaultValue, entryLabel);
    return value;
}

template<typename TFunction>
std::uint32_t EmitValueOrZeroIfCondition(SpirvEmitterState& state, std::uint32_t condition, TFunction&& function) {
    return EmitValueOrDefaultIfCondition(state, condition, TypeU32(state), ConstantU32(state, 0u), std::forward<TFunction>(function));
}

template<typename TThen, typename TElse>
std::uint32_t EmitValueIfElse(SpirvEmitterState& state, std::uint32_t condition, std::uint32_t type, TThen&& thenFunction, TElse&& elseFunction) {
    const auto thenLabel = state.module.AllocateId();
    const auto elseLabel = state.module.AllocateId();
    const auto mergeLabel = state.module.AllocateId();
    state.module.AddFunction(spv::OpSelectionMerge, mergeLabel, spv::SelectionControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, condition, thenLabel, elseLabel);
    EmitLabel(state, thenLabel);
    std::uint32_t thenValue = 0u;
    {
        const NestedRegionGuard nested(state);
        thenValue = thenFunction();
    }
    const auto thenEnd = state.currentLabel;
    state.module.AddFunction(spv::OpBranch, mergeLabel);
    EmitLabel(state, elseLabel);
    std::uint32_t elseValue = 0u;
    {
        const NestedRegionGuard nested(state);
        elseValue = elseFunction();
    }
    const auto elseEnd = state.currentLabel;
    state.module.AddFunction(spv::OpBranch, mergeLabel);
    EmitLabel(state, mergeLabel);
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpPhi, type, value, thenValue, thenEnd, elseValue, elseEnd);
    return value;
}

template<typename TFunction>
std::uint32_t AtomicUpdateTyped(SpirvEmitterState& state, std::uint32_t pointer, ResourceKind kind, std::uint32_t type, TFunction&& function) {
    if (kind == ResourceKind::Scratch && ScratchInBuffer(state)) {
        const auto previous = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, type, previous, pointer);
        state.module.AddFunction(spv::OpStore, pointer, function(previous));
        return previous;
    }
    const auto scope = kind == ResourceKind::Lds ? spv::ScopeWorkgroup : spv::ScopeDevice;
    const auto memory = [&]() -> std::uint32_t {
        switch (kind) {
        case ResourceKind::Lds:
            return LdsMemorySemantics(state);
        case ResourceKind::Image:
            return spv::MemorySemanticsImageMemoryMask;
        default:
            return spv::MemorySemanticsUniformMemoryMask;
        }
    }();
    const auto preheader = state.module.AllocateId();
    const auto header = state.module.AllocateId();
    const auto cont = state.module.AllocateId();
    const auto merge = state.module.AllocateId();
    const auto initial = state.module.AllocateId();
    const auto observed = state.module.AllocateId();
    const auto exchanged = state.module.AllocateId();
    state.module.AddFunction(spv::OpBranch, preheader);
    EmitLabel(state, preheader);
    if (kind == ResourceKind::Image && type != TypeU32(state)) {
        state.module.AddFunction(spv::OpAtomicIAdd, type, initial, pointer, ConstantU32(state, scope), ConstantU32(state, spv::MemorySemanticsMaskNone), state.module.Constant(spv::OpConstant, type, 0u, 0u));
    } else {
        state.module.AddFunction(spv::OpAtomicLoad, type, initial, pointer, ConstantU32(state, scope), ConstantU32(state, spv::MemorySemanticsMaskNone));
    }
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, header);
    state.module.AddFunction(spv::OpPhi, type, observed, initial, preheader, exchanged, cont);
    std::uint32_t next = 0u;
    {
        const NestedRegionGuard nested(state);
        next = function(observed);
    }
    state.module.AddFunction(spv::OpAtomicCompareExchange, type, exchanged, pointer, ConstantU32(state, scope), ConstantU32(state, spv::MemorySemanticsMaskNone), ConstantU32(state, spv::MemorySemanticsMaskNone), next, observed);
    const auto success = state.module.AllocateId();
    state.module.AddFunction(spv::OpIEqual, TypeBool(state), success, exchanged, observed);
    state.module.AddFunction(spv::OpLoopMerge, merge, cont, spv::LoopControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, success, merge, cont);
    EmitLabel(state, cont);
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, merge);
    if (kind == ResourceKind::Lds) {
        if (!state.insideLdsLock) EmitMemoryFence(state, LdsMemoryBarrierScope(state), memory);
    } else {
        EmitDeviceAtomicMemoryBarrier(state, memory);
    }
    return observed;
}

template<typename TFunction>
std::uint32_t AtomicUpdate(SpirvEmitterState& state, std::uint32_t pointer, ResourceKind kind, TFunction&& function) {
    return AtomicUpdateTyped(state, pointer, kind, TypeU32(state), std::forward<TFunction>(function));
}

template<typename TUpdate>
std::uint32_t LockedDeviceUpdate(SpirvEmitterState& state, std::uint32_t lock, std::uint32_t type, std::uint32_t zero, TUpdate&& update) {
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
    const auto fence = [&] { EmitMemoryFence(state, spv::ScopeDevice, spv::MemorySemanticsUniformMemoryMask | spv::MemorySemanticsImageMemoryMask); };
    const auto skipped = EmitLockSkipsInvocation(state);
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, header);
    state.module.AddFunction(spv::OpPhi, TypeBool(state), done, skipped, entry, doneNext, cont);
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
    state.module.AddFunction(spv::OpAtomicCompareExchange, TypeU32(state), previous, lock, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone), ConstantU32(state, spv::MemorySemanticsMaskNone), ConstantU32(state, 1u), ConstantU32(state, 0u));
    const auto acquired = state.module.AllocateId();
    state.module.AddFunction(spv::OpIEqual, TypeBool(state), acquired, previous, ConstantU32(state, 0u));
    state.module.AddFunction(spv::OpSelectionMerge, attemptMerge, spv::SelectionControlMaskNone);
    state.module.AddFunction(spv::OpBranchConditional, acquired, critical, attemptMerge);
    EmitLabel(state, critical);
    fence();
    std::uint32_t old = 0u;
    {
        const NestedRegionGuard nested(state);
        old = update();
    }
    fence();
    const auto released = state.module.AllocateId();
    state.module.AddFunction(spv::OpAtomicExchange, TypeU32(state), released, lock, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone), ConstantU32(state, 0u));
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
    const auto waiting = state.module.AllocateId();
    state.module.AddFunction(spv::OpLogicalNot, TypeBool(state), waiting, doneNext);
    const auto ballot = state.module.AllocateId();
    EmitHostSubgroupBallot(state, ballot, waiting);
    std::uint32_t remaining = ConstantU32(state, 0u);
    for (std::uint32_t component = 0; component < 4u; ++component) {
        const auto word = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), word, ballot, component);
        const auto combined = state.module.AllocateId();
        state.module.AddFunction(spv::OpBitwiseOr, TypeU32(state), combined, remaining, word);
        remaining = combined;
    }
    const auto again = state.module.AllocateId();
    state.module.AddFunction(spv::OpINotEqual, TypeBool(state), again, remaining, ConstantU32(state, 0u));
    state.module.AddFunction(spv::OpBranchConditional, again, cont, merge);
    EmitLabel(state, cont);
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, merge);
    return resultNext;
}

}

#endif
