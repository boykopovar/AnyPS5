#ifndef CORE_SHADER_RECOMPILER_SPIRVINSTRUCTIONOPERANDS_HPP
#define CORE_SHADER_RECOMPILER_SPIRVINSTRUCTIONOPERANDS_HPP

#define SPV_ENABLE_UTILITY_CODE
#include <spirv/unified1/spirv.hpp>
#undef SPV_ENABLE_UTILITY_CODE
#include <bit>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_set>

namespace ShaderRecompiler::SpirvInstructions {

template<typename TInstruction>
spv::Op Opcode(const TInstruction& instruction) {
    return instruction.empty() ? spv::OpNop : static_cast<spv::Op>(instruction[0] & 0xffffu);
}

template<typename TInstruction>
std::uint32_t Result(const TInstruction& instruction) {
    if (instruction.empty()) return 0u;
    bool result = false;
    bool type = false;
    spv::HasResultAndType(Opcode(instruction), &result, &type);
    return result ? instruction.at(type ? 2u : 1u) : 0u;
}

inline std::uint32_t InstructionWordCount(std::span<const std::uint32_t> words, std::size_t cursor) {
    const auto count = words[cursor] >> 16u;
    if (count == 0u || count > words.size() - cursor) throw std::runtime_error("SPIR-V instruction runs past the module");
    return count;
}

class IdOnlyExtInstImports {
public:
    template<typename TInstruction>
    void Add(const TInstruction& instruction) {
        std::string name;
        for (std::size_t index = 2u; index < instruction.size(); ++index) {
            for (std::uint32_t shift = 0u; shift < 32u; shift += 8u) {
                const auto character = static_cast<char>((instruction[index] >> shift) & 0xffu);
                if (character == '\0') {
                    if (name == "GLSL.std.450") glslStd450 = instruction[1];
                    if (name == "GLSL.std.450" || name.starts_with("NonSemantic.")) sets.insert(instruction[1]);
                    return;
                }
                name.push_back(character);
            }
        }
    }

    [[nodiscard]] bool Contains(std::uint32_t id) const {
        return sets.contains(id);
    }

    [[nodiscard]] bool IsGlslStd450(std::uint32_t id) const {
        return id != 0u && id == glslStd450;
    }

private:
    std::uint32_t glslStd450 = 0u;
    std::unordered_set<std::uint32_t> sets;
};

inline IdOnlyExtInstImports ExtInstImportsOf(std::span<const std::uint32_t> words) {
    IdOnlyExtInstImports imports;
    for (std::size_t cursor = 0u; cursor < words.size();) {
        const auto count = InstructionWordCount(words, cursor);
        if ((words[cursor] & 0xffffu) == spv::OpExtInstImport) imports.Add(words.subspan(cursor, count));
        cursor += count;
    }
    return imports;
}

inline bool SpecConstantIdOperation(spv::Op op) {
    switch (op) {
    case spv::OpSConvert:
    case spv::OpUConvert:
    case spv::OpFConvert:
    case spv::OpSNegate:
    case spv::OpNot:
    case spv::OpIAdd:
    case spv::OpISub:
    case spv::OpIMul:
    case spv::OpUDiv:
    case spv::OpSDiv:
    case spv::OpUMod:
    case spv::OpSRem:
    case spv::OpSMod:
    case spv::OpShiftRightLogical:
    case spv::OpShiftRightArithmetic:
    case spv::OpShiftLeftLogical:
    case spv::OpBitwiseOr:
    case spv::OpBitwiseXor:
    case spv::OpBitwiseAnd:
    case spv::OpLogicalOr:
    case spv::OpLogicalAnd:
    case spv::OpLogicalNot:
    case spv::OpLogicalEqual:
    case spv::OpLogicalNotEqual:
    case spv::OpSelect:
    case spv::OpIEqual:
    case spv::OpINotEqual:
    case spv::OpULessThan:
    case spv::OpSLessThan:
    case spv::OpUGreaterThan:
    case spv::OpSGreaterThan:
    case spv::OpULessThanEqual:
    case spv::OpSLessThanEqual:
    case spv::OpUGreaterThanEqual:
    case spv::OpSGreaterThanEqual:
    case spv::OpQuantizeToF16:
    case spv::OpConvertFToS:
    case spv::OpConvertSToF:
    case spv::OpConvertFToU:
    case spv::OpConvertUToF:
    case spv::OpConvertPtrToU:
    case spv::OpConvertUToPtr:
    case spv::OpGenericCastToPtr:
    case spv::OpPtrCastToGeneric:
    case spv::OpBitcast:
    case spv::OpFNegate:
    case spv::OpFAdd:
    case spv::OpFSub:
    case spv::OpFMul:
    case spv::OpFDiv:
    case spv::OpFRem:
    case spv::OpFMod:
    case spv::OpAccessChain:
    case spv::OpInBoundsAccessChain:
    case spv::OpPtrAccessChain:
    case spv::OpInBoundsPtrAccessChain:
        return true;
    default:
        return false;
    }
}

template<typename TInstruction, typename TVisitor>
bool VisitIdOperands(const TInstruction& instruction, std::uint32_t switchLiteralWords, const IdOnlyExtInstImports& extInstImports, const TVisitor& visit) {
    const auto size = instruction.size();
    const auto from = [&](std::size_t first) {
        for (auto index = first; index < size; ++index) visit(index);
    };
    const auto only = [&](std::initializer_list<std::size_t> indices) {
        for (const auto index : indices) {
            if (index < size) visit(index);
        }
    };
    constexpr std::uint32_t knownMemoryAccess = static_cast<std::uint32_t>(spv::MemoryAccessVolatileMask) | static_cast<std::uint32_t>(spv::MemoryAccessAlignedMask) |
        static_cast<std::uint32_t>(spv::MemoryAccessNontemporalMask) | static_cast<std::uint32_t>(spv::MemoryAccessMakePointerAvailableMask) |
        static_cast<std::uint32_t>(spv::MemoryAccessMakePointerVisibleMask) | static_cast<std::uint32_t>(spv::MemoryAccessNonPrivatePointerMask);
    constexpr std::uint32_t operandMemoryAccess = static_cast<std::uint32_t>(spv::MemoryAccessAlignedMask) | static_cast<std::uint32_t>(spv::MemoryAccessMakePointerAvailableMask) |
        static_cast<std::uint32_t>(spv::MemoryAccessMakePointerVisibleMask);
    const auto memoryOperands = [&](std::initializer_list<std::size_t> ids, std::size_t first) {
        for (auto index = first; index < size;) {
            const auto mask = instruction[index++];
            if ((mask & ~knownMemoryAccess) != 0u) return false;
            const auto operands = static_cast<std::size_t>(std::popcount(mask & operandMemoryAccess));
            if (operands > size - index) return false;
            index += operands;
        }
        only(ids);
        for (auto index = first; index < size;) {
            const auto mask = instruction[index++];
            if ((mask & static_cast<std::uint32_t>(spv::MemoryAccessAlignedMask)) != 0u) ++index;
            if ((mask & static_cast<std::uint32_t>(spv::MemoryAccessMakePointerAvailableMask)) != 0u && index < size) visit(index++);
            if ((mask & static_cast<std::uint32_t>(spv::MemoryAccessMakePointerVisibleMask)) != 0u && index < size) visit(index++);
        }
        return true;
    };
    const auto decorationOperands = [&](std::size_t kindIndex) {
        if (kindIndex >= size) return false;
        switch (static_cast<spv::Decoration>(instruction[kindIndex])) {
        case spv::DecorationRelaxedPrecision:
        case spv::DecorationSpecId:
        case spv::DecorationBlock:
        case spv::DecorationBufferBlock:
        case spv::DecorationRowMajor:
        case spv::DecorationColMajor:
        case spv::DecorationArrayStride:
        case spv::DecorationMatrixStride:
        case spv::DecorationGLSLShared:
        case spv::DecorationGLSLPacked:
        case spv::DecorationCPacked:
        case spv::DecorationBuiltIn:
        case spv::DecorationNoPerspective:
        case spv::DecorationFlat:
        case spv::DecorationPatch:
        case spv::DecorationCentroid:
        case spv::DecorationSample:
        case spv::DecorationInvariant:
        case spv::DecorationRestrict:
        case spv::DecorationAliased:
        case spv::DecorationVolatile:
        case spv::DecorationConstant:
        case spv::DecorationCoherent:
        case spv::DecorationNonWritable:
        case spv::DecorationNonReadable:
        case spv::DecorationUniform:
        case spv::DecorationSaturatedConversion:
        case spv::DecorationStream:
        case spv::DecorationLocation:
        case spv::DecorationComponent:
        case spv::DecorationIndex:
        case spv::DecorationBinding:
        case spv::DecorationDescriptorSet:
        case spv::DecorationOffset:
        case spv::DecorationXfbBuffer:
        case spv::DecorationXfbStride:
        case spv::DecorationFuncParamAttr:
        case spv::DecorationFPRoundingMode:
        case spv::DecorationFPFastMathMode:
        case spv::DecorationLinkageAttributes:
        case spv::DecorationNoContraction:
        case spv::DecorationInputAttachmentIndex:
        case spv::DecorationAlignment:
        case spv::DecorationMaxByteOffset:
        case spv::DecorationPerPrimitiveEXT:
        case spv::DecorationPerVertexKHR:
        case spv::DecorationNonUniform:
        case spv::DecorationUserSemantic:
        case spv::DecorationUserTypeGOOGLE:
            only({1});
            return true;
        case spv::DecorationUniformId:
        case spv::DecorationAlignmentId:
        case spv::DecorationMaxByteOffsetId:
        case spv::DecorationNodeSharesPayloadLimitsWithAMDX:
        case spv::DecorationNodeMaxPayloadsAMDX:
        case spv::DecorationPayloadNodeNameAMDX:
        case spv::DecorationPayloadNodeBaseIndexAMDX:
        case spv::DecorationPayloadNodeArraySizeAMDX:
        case spv::DecorationCounterBuffer:
        case spv::DecorationAliasScopeINTEL:
        case spv::DecorationNoAliasINTEL:
        case spv::DecorationConditionalINTEL:
            if (size != kindIndex + 2u) return false;
            only({1});
            from(kindIndex + 1u);
            return true;
        default:
            return false;
        }
    };
    const auto executionModeOperands = [&](std::size_t kindIndex) {
        if (kindIndex >= size) return false;
        switch (static_cast<spv::ExecutionMode>(instruction[kindIndex])) {
        case spv::ExecutionModeInvocations:
        case spv::ExecutionModeSpacingEqual:
        case spv::ExecutionModeSpacingFractionalEven:
        case spv::ExecutionModeSpacingFractionalOdd:
        case spv::ExecutionModeVertexOrderCw:
        case spv::ExecutionModeVertexOrderCcw:
        case spv::ExecutionModePixelCenterInteger:
        case spv::ExecutionModeOriginUpperLeft:
        case spv::ExecutionModeOriginLowerLeft:
        case spv::ExecutionModeEarlyFragmentTests:
        case spv::ExecutionModePointMode:
        case spv::ExecutionModeXfb:
        case spv::ExecutionModeDepthReplacing:
        case spv::ExecutionModeDepthGreater:
        case spv::ExecutionModeDepthLess:
        case spv::ExecutionModeDepthUnchanged:
        case spv::ExecutionModeLocalSize:
        case spv::ExecutionModeLocalSizeHint:
        case spv::ExecutionModeInputPoints:
        case spv::ExecutionModeInputLines:
        case spv::ExecutionModeInputLinesAdjacency:
        case spv::ExecutionModeTriangles:
        case spv::ExecutionModeInputTrianglesAdjacency:
        case spv::ExecutionModeQuads:
        case spv::ExecutionModeIsolines:
        case spv::ExecutionModeOutputVertices:
        case spv::ExecutionModeOutputPoints:
        case spv::ExecutionModeOutputLineStrip:
        case spv::ExecutionModeOutputTriangleStrip:
        case spv::ExecutionModeVecTypeHint:
        case spv::ExecutionModeContractionOff:
        case spv::ExecutionModeInitializer:
        case spv::ExecutionModeFinalizer:
        case spv::ExecutionModeSubgroupSize:
        case spv::ExecutionModeSubgroupsPerWorkgroup:
        case spv::ExecutionModeDenormPreserve:
        case spv::ExecutionModeDenormFlushToZero:
        case spv::ExecutionModeSignedZeroInfNanPreserve:
        case spv::ExecutionModeRoundingModeRTE:
        case spv::ExecutionModeStencilRefReplacingEXT:
        case spv::ExecutionModeOutputLinesEXT:
        case spv::ExecutionModeOutputPrimitivesEXT:
        case spv::ExecutionModeDerivativeGroupLinearKHR:
        case spv::ExecutionModeOutputTrianglesEXT:
        case spv::ExecutionModePixelInterlockOrderedEXT:
        case spv::ExecutionModeMaximallyReconvergesKHR:
            only({1});
            return true;
        case spv::ExecutionModeSubgroupsPerWorkgroupId:
        case spv::ExecutionModeIsApiEntryAMDX:
        case spv::ExecutionModeMaxNodeRecursionAMDX:
        case spv::ExecutionModeShaderIndexAMDX:
        case spv::ExecutionModeMaximumRegistersIdINTEL:
            if (size != kindIndex + 2u) return false;
            only({1});
            from(kindIndex + 1u);
            return true;
        case spv::ExecutionModeSharesInputWithAMDX:
        case spv::ExecutionModeFPFastMathDefault:
            if (size != kindIndex + 3u) return false;
            only({1});
            from(kindIndex + 1u);
            return true;
        case spv::ExecutionModeLocalSizeId:
        case spv::ExecutionModeLocalSizeHintId:
        case spv::ExecutionModeStaticNumWorkgroupsAMDX:
        case spv::ExecutionModeMaxNumWorkgroupsAMDX:
            if (size != kindIndex + 4u) return false;
            only({1});
            from(kindIndex + 1u);
            return true;
        default:
            return false;
        }
    };
    const auto imageOperands = [&](std::initializer_list<std::size_t> ids, std::size_t maskIndex) {
        constexpr std::uint32_t knownImageOperands = static_cast<std::uint32_t>(spv::ImageOperandsBiasMask) | spv::ImageOperandsLodMask | spv::ImageOperandsGradMask |
            spv::ImageOperandsConstOffsetMask | spv::ImageOperandsOffsetMask | spv::ImageOperandsConstOffsetsMask | spv::ImageOperandsSampleMask |
            spv::ImageOperandsMinLodMask | spv::ImageOperandsMakeTexelAvailableMask | spv::ImageOperandsMakeTexelVisibleMask |
            spv::ImageOperandsNonPrivateTexelMask | spv::ImageOperandsVolatileTexelMask | spv::ImageOperandsSignExtendMask |
            spv::ImageOperandsZeroExtendMask | spv::ImageOperandsNontemporalMask | spv::ImageOperandsOffsetsMask;
        if (maskIndex < size && (instruction[maskIndex] & ~knownImageOperands) != 0u) return false;
        only(ids);
        from(maskIndex + 1u);
        return true;
    };
    switch (Opcode(instruction)) {
    case spv::OpNop:
    case spv::OpCapability:
    case spv::OpExtension:
    case spv::OpExtInstImport:
    case spv::OpMemoryModel:
    case spv::OpSourceContinued:
    case spv::OpSourceExtension:
    case spv::OpString:
    case spv::OpName:
    case spv::OpMemberName:
    case spv::OpModuleProcessed:
    case spv::OpTypeVoid:
    case spv::OpTypeBool:
    case spv::OpTypeInt:
    case spv::OpTypeFloat:
    case spv::OpTypeOpaque:
    case spv::OpTypePipe:
    case spv::OpTypeSampler:
    case spv::OpConstantTrue:
    case spv::OpConstantFalse:
    case spv::OpConstant:
    case spv::OpConstantSampler:
    case spv::OpConstantNull:
    case spv::OpConstantPipeStorage:
    case spv::OpSpecConstantTrue:
    case spv::OpSpecConstantFalse:
    case spv::OpSpecConstant:
    case spv::OpLabel:
    case spv::OpNoLine:
    case spv::OpReturn:
    case spv::OpUnreachable:
    case spv::OpKill:
    case spv::OpFunctionEnd:
    case spv::OpTerminateInvocation:
    case spv::OpBeginInvocationInterlockEXT:
    case spv::OpEndInvocationInterlockEXT:
    case spv::OpDemoteToHelperInvocation:
        return true;
    case spv::OpSource:
        only({3});
        return true;
    case spv::OpTypeVector:
    case spv::OpTypeMatrix:
    case spv::OpTypeImage:
        only({2});
        return true;
    case spv::OpTypePointer:
        only({3});
        return true;
    case spv::OpTypeForwardPointer:
    case spv::OpLine:
    case spv::OpSelectionMerge:
    case spv::OpLifetimeStart:
    case spv::OpLifetimeStop:
        only({1});
        return true;
    case spv::OpSpecConstantOp: {
        if (size < 4u) return false;
        const auto nested = static_cast<spv::Op>(instruction[3]);
        if (nested == spv::OpCompositeExtract) {
            only({1, 4});
            return true;
        }
        if (nested == spv::OpCompositeInsert || nested == spv::OpVectorShuffle) {
            only({1, 4, 5});
            return true;
        }
        if (!SpecConstantIdOperation(nested)) return false;
        only({1});
        from(4);
        return true;
    }
    case spv::OpVariable:
    case spv::OpFunction:
        only({1, 4});
        return true;
    case spv::OpLoad:
        return memoryOperands({1, 3}, 4);
    case spv::OpStore:
    case spv::OpCopyMemory:
        return memoryOperands({1, 2}, 3);
    case spv::OpCopyMemorySized:
        return memoryOperands({1, 2, 3}, 4);
    case spv::OpArrayLength:
    case spv::OpCompositeExtract:
    case spv::OpGenericCastToPtrExplicit:
        only({1, 3});
        return true;
    case spv::OpCompositeInsert:
    case spv::OpVectorShuffle:
        only({1, 3, 4});
        return true;
    case spv::OpExtInst:
    case spv::OpExtInstWithForwardRefsKHR:
        if (size < 5u || !extInstImports.Contains(instruction[3])) return false;
        only({1, 3});
        from(5);
        return true;
    case spv::OpEntryPoint: {
        only({2});
        std::size_t index = 3;
        while (index < size) {
            const auto word = instruction[index++];
            if ((word & 0xffu) == 0u || (word & 0xff00u) == 0u || (word & 0xff0000u) == 0u || (word & 0xff000000u) == 0u) break;
        }
        from(index);
        return true;
    }
    case spv::OpExecutionMode:
    case spv::OpExecutionModeId:
        return executionModeOperands(2);
    case spv::OpDecorate:
    case spv::OpDecorateId:
    case spv::OpDecorateString:
        return decorationOperands(2);
    case spv::OpMemberDecorate:
    case spv::OpMemberDecorateString:
        return decorationOperands(3);
    case spv::OpGroupMemberDecorate:
        only({1});
        for (std::size_t index = 2; index < size; index += 2u) visit(index);
        return true;
    case spv::OpLoopMerge: {
        constexpr std::uint32_t coreLoopControl = static_cast<std::uint32_t>(spv::LoopControlUnrollMask) | spv::LoopControlDontUnrollMask |
            spv::LoopControlDependencyInfiniteMask | spv::LoopControlDependencyLengthMask | spv::LoopControlMinIterationsMask |
            spv::LoopControlMaxIterationsMask | spv::LoopControlIterationMultipleMask | spv::LoopControlPeelCountMask |
            spv::LoopControlPartialCountMask;
        if (size < 4u || (instruction[3] & ~coreLoopControl) != 0u) return false;
        only({1, 2});
        return true;
    }
    case spv::OpBranchConditional:
        only({1, 2, 3});
        return true;
    case spv::OpSwitch: {
        const auto caseWords = static_cast<std::size_t>(switchLiteralWords) + 1u;
        if (size < 3u || (size - 3u) % caseWords != 0u) return false;
        only({1, 2});
        for (std::size_t index = 3; index < size; index += caseWords) visit(index + switchLiteralWords);
        return true;
    }
    case spv::OpImageSampleImplicitLod:
    case spv::OpImageSampleExplicitLod:
    case spv::OpImageSampleProjImplicitLod:
    case spv::OpImageSampleProjExplicitLod:
    case spv::OpImageFetch:
    case spv::OpImageRead:
    case spv::OpImageSparseSampleImplicitLod:
    case spv::OpImageSparseSampleExplicitLod:
    case spv::OpImageSparseSampleProjImplicitLod:
    case spv::OpImageSparseSampleProjExplicitLod:
    case spv::OpImageSparseFetch:
    case spv::OpImageSparseRead:
        return imageOperands({1, 3, 4}, 5);
    case spv::OpImageSampleDrefImplicitLod:
    case spv::OpImageSampleDrefExplicitLod:
    case spv::OpImageSampleProjDrefImplicitLod:
    case spv::OpImageSampleProjDrefExplicitLod:
    case spv::OpImageGather:
    case spv::OpImageDrefGather:
    case spv::OpImageSparseSampleDrefImplicitLod:
    case spv::OpImageSparseSampleDrefExplicitLod:
    case spv::OpImageSparseSampleProjDrefImplicitLod:
    case spv::OpImageSparseSampleProjDrefExplicitLod:
    case spv::OpImageSparseGather:
    case spv::OpImageSparseDrefGather:
        return imageOperands({1, 3, 4, 5}, 6);
    case spv::OpImageWrite:
        return imageOperands({1, 2, 3}, 4);
    case spv::OpGroupIAdd:
    case spv::OpGroupFAdd:
    case spv::OpGroupFMin:
    case spv::OpGroupUMin:
    case spv::OpGroupSMin:
    case spv::OpGroupFMax:
    case spv::OpGroupUMax:
    case spv::OpGroupSMax:
    case spv::OpGroupNonUniformBallotBitCount:
    case spv::OpGroupNonUniformIAdd:
    case spv::OpGroupNonUniformFAdd:
    case spv::OpGroupNonUniformIMul:
    case spv::OpGroupNonUniformFMul:
    case spv::OpGroupNonUniformSMin:
    case spv::OpGroupNonUniformUMin:
    case spv::OpGroupNonUniformFMin:
    case spv::OpGroupNonUniformSMax:
    case spv::OpGroupNonUniformUMax:
    case spv::OpGroupNonUniformFMax:
    case spv::OpGroupNonUniformBitwiseAnd:
    case spv::OpGroupNonUniformBitwiseOr:
    case spv::OpGroupNonUniformBitwiseXor:
    case spv::OpGroupNonUniformLogicalAnd:
    case spv::OpGroupNonUniformLogicalOr:
    case spv::OpGroupNonUniformLogicalXor:
        only({1, 3});
        from(5);
        return true;
    case spv::OpUndef:
    case spv::OpTypeSampledImage:
    case spv::OpTypeArray:
    case spv::OpTypeRuntimeArray:
    case spv::OpTypeStruct:
    case spv::OpTypeFunction:
    case spv::OpTypeEvent:
    case spv::OpTypeDeviceEvent:
    case spv::OpTypeReserveId:
    case spv::OpTypeQueue:
    case spv::OpConstantComposite:
    case spv::OpSpecConstantComposite:
    case spv::OpFunctionParameter:
    case spv::OpFunctionCall:
    case spv::OpImageTexelPointer:
    case spv::OpAccessChain:
    case spv::OpInBoundsAccessChain:
    case spv::OpPtrAccessChain:
    case spv::OpGenericPtrMemSemantics:
    case spv::OpInBoundsPtrAccessChain:
    case spv::OpDecorationGroup:
    case spv::OpGroupDecorate:
    case spv::OpVectorExtractDynamic:
    case spv::OpVectorInsertDynamic:
    case spv::OpCompositeConstruct:
    case spv::OpCopyObject:
    case spv::OpTranspose:
    case spv::OpSampledImage:
    case spv::OpImage:
    case spv::OpImageQueryFormat:
    case spv::OpImageQueryOrder:
    case spv::OpImageQuerySizeLod:
    case spv::OpImageQuerySize:
    case spv::OpImageQueryLod:
    case spv::OpImageQueryLevels:
    case spv::OpImageQuerySamples:
    case spv::OpConvertFToU:
    case spv::OpConvertFToS:
    case spv::OpConvertSToF:
    case spv::OpConvertUToF:
    case spv::OpUConvert:
    case spv::OpSConvert:
    case spv::OpFConvert:
    case spv::OpQuantizeToF16:
    case spv::OpConvertPtrToU:
    case spv::OpSatConvertSToU:
    case spv::OpSatConvertUToS:
    case spv::OpConvertUToPtr:
    case spv::OpPtrCastToGeneric:
    case spv::OpGenericCastToPtr:
    case spv::OpBitcast:
    case spv::OpSNegate:
    case spv::OpFNegate:
    case spv::OpIAdd:
    case spv::OpFAdd:
    case spv::OpISub:
    case spv::OpFSub:
    case spv::OpIMul:
    case spv::OpFMul:
    case spv::OpUDiv:
    case spv::OpSDiv:
    case spv::OpFDiv:
    case spv::OpUMod:
    case spv::OpSRem:
    case spv::OpSMod:
    case spv::OpFRem:
    case spv::OpFMod:
    case spv::OpVectorTimesScalar:
    case spv::OpMatrixTimesScalar:
    case spv::OpVectorTimesMatrix:
    case spv::OpMatrixTimesVector:
    case spv::OpMatrixTimesMatrix:
    case spv::OpOuterProduct:
    case spv::OpDot:
    case spv::OpIAddCarry:
    case spv::OpISubBorrow:
    case spv::OpUMulExtended:
    case spv::OpSMulExtended:
    case spv::OpAny:
    case spv::OpAll:
    case spv::OpIsNan:
    case spv::OpIsInf:
    case spv::OpIsFinite:
    case spv::OpIsNormal:
    case spv::OpSignBitSet:
    case spv::OpLessOrGreater:
    case spv::OpOrdered:
    case spv::OpUnordered:
    case spv::OpLogicalEqual:
    case spv::OpLogicalNotEqual:
    case spv::OpLogicalOr:
    case spv::OpLogicalAnd:
    case spv::OpLogicalNot:
    case spv::OpSelect:
    case spv::OpIEqual:
    case spv::OpINotEqual:
    case spv::OpUGreaterThan:
    case spv::OpSGreaterThan:
    case spv::OpUGreaterThanEqual:
    case spv::OpSGreaterThanEqual:
    case spv::OpULessThan:
    case spv::OpSLessThan:
    case spv::OpULessThanEqual:
    case spv::OpSLessThanEqual:
    case spv::OpFOrdEqual:
    case spv::OpFUnordEqual:
    case spv::OpFOrdNotEqual:
    case spv::OpFUnordNotEqual:
    case spv::OpFOrdLessThan:
    case spv::OpFUnordLessThan:
    case spv::OpFOrdGreaterThan:
    case spv::OpFUnordGreaterThan:
    case spv::OpFOrdLessThanEqual:
    case spv::OpFUnordLessThanEqual:
    case spv::OpFOrdGreaterThanEqual:
    case spv::OpFUnordGreaterThanEqual:
    case spv::OpShiftRightLogical:
    case spv::OpShiftRightArithmetic:
    case spv::OpShiftLeftLogical:
    case spv::OpBitwiseOr:
    case spv::OpBitwiseXor:
    case spv::OpBitwiseAnd:
    case spv::OpNot:
    case spv::OpBitFieldInsert:
    case spv::OpBitFieldSExtract:
    case spv::OpBitFieldUExtract:
    case spv::OpBitReverse:
    case spv::OpBitCount:
    case spv::OpDPdx:
    case spv::OpDPdy:
    case spv::OpFwidth:
    case spv::OpDPdxFine:
    case spv::OpDPdyFine:
    case spv::OpFwidthFine:
    case spv::OpDPdxCoarse:
    case spv::OpDPdyCoarse:
    case spv::OpFwidthCoarse:
    case spv::OpEmitVertex:
    case spv::OpEndPrimitive:
    case spv::OpEmitStreamVertex:
    case spv::OpEndStreamPrimitive:
    case spv::OpControlBarrier:
    case spv::OpMemoryBarrier:
    case spv::OpAtomicLoad:
    case spv::OpAtomicStore:
    case spv::OpAtomicExchange:
    case spv::OpAtomicCompareExchange:
    case spv::OpAtomicCompareExchangeWeak:
    case spv::OpAtomicIIncrement:
    case spv::OpAtomicIDecrement:
    case spv::OpAtomicIAdd:
    case spv::OpAtomicISub:
    case spv::OpAtomicSMin:
    case spv::OpAtomicUMin:
    case spv::OpAtomicSMax:
    case spv::OpAtomicUMax:
    case spv::OpAtomicAnd:
    case spv::OpAtomicOr:
    case spv::OpAtomicXor:
    case spv::OpPhi:
    case spv::OpBranch:
    case spv::OpReturnValue:
    case spv::OpGroupAsyncCopy:
    case spv::OpGroupWaitEvents:
    case spv::OpGroupAll:
    case spv::OpGroupAny:
    case spv::OpGroupBroadcast:
    case spv::OpReadPipe:
    case spv::OpWritePipe:
    case spv::OpReservedReadPipe:
    case spv::OpReservedWritePipe:
    case spv::OpReserveReadPipePackets:
    case spv::OpReserveWritePipePackets:
    case spv::OpCommitReadPipe:
    case spv::OpCommitWritePipe:
    case spv::OpIsValidReserveId:
    case spv::OpGetNumPipePackets:
    case spv::OpGetMaxPipePackets:
    case spv::OpGroupReserveReadPipePackets:
    case spv::OpGroupReserveWritePipePackets:
    case spv::OpGroupCommitReadPipe:
    case spv::OpGroupCommitWritePipe:
    case spv::OpEnqueueMarker:
    case spv::OpEnqueueKernel:
    case spv::OpGetKernelNDrangeSubGroupCount:
    case spv::OpGetKernelNDrangeMaxSubGroupSize:
    case spv::OpGetKernelWorkGroupSize:
    case spv::OpGetKernelPreferredWorkGroupSizeMultiple:
    case spv::OpRetainEvent:
    case spv::OpReleaseEvent:
    case spv::OpCreateUserEvent:
    case spv::OpIsValidEvent:
    case spv::OpSetUserEventStatus:
    case spv::OpCaptureEventProfilingInfo:
    case spv::OpGetDefaultQueue:
    case spv::OpBuildNDRange:
    case spv::OpImageSparseTexelsResident:
    case spv::OpAtomicFlagTestAndSet:
    case spv::OpAtomicFlagClear:
    case spv::OpSizeOf:
    case spv::OpTypePipeStorage:
    case spv::OpCreatePipeFromPipeStorage:
    case spv::OpGetKernelLocalSizeForSubgroupCount:
    case spv::OpGetKernelMaxNumSubgroups:
    case spv::OpTypeNamedBarrier:
    case spv::OpNamedBarrierInitialize:
    case spv::OpMemoryNamedBarrier:
    case spv::OpGroupNonUniformElect:
    case spv::OpGroupNonUniformAll:
    case spv::OpGroupNonUniformAny:
    case spv::OpGroupNonUniformAllEqual:
    case spv::OpGroupNonUniformBroadcast:
    case spv::OpGroupNonUniformBroadcastFirst:
    case spv::OpGroupNonUniformBallot:
    case spv::OpGroupNonUniformInverseBallot:
    case spv::OpGroupNonUniformBallotBitExtract:
    case spv::OpGroupNonUniformBallotFindLSB:
    case spv::OpGroupNonUniformBallotFindMSB:
    case spv::OpGroupNonUniformShuffle:
    case spv::OpGroupNonUniformShuffleXor:
    case spv::OpGroupNonUniformShuffleUp:
    case spv::OpGroupNonUniformShuffleDown:
    case spv::OpGroupNonUniformQuadBroadcast:
    case spv::OpGroupNonUniformQuadSwap:
    case spv::OpCopyLogical:
    case spv::OpPtrEqual:
    case spv::OpPtrNotEqual:
    case spv::OpPtrDiff:
    case spv::OpSubgroupBallotKHR:
    case spv::OpSubgroupFirstInvocationKHR:
    case spv::OpSubgroupAllKHR:
    case spv::OpSubgroupAnyKHR:
    case spv::OpSubgroupAllEqualKHR:
    case spv::OpSubgroupReadInvocationKHR:
    case spv::OpGroupNonUniformRotateKHR:
    case spv::OpFmaKHR:
    case spv::OpReadClockKHR:
    case spv::OpSetMeshOutputsEXT:
    case spv::OpAtomicFMinEXT:
    case spv::OpAtomicFMaxEXT:
    case spv::OpAtomicFAddEXT:
        from(1);
        return true;
    default:
        return false;
    }
}

}

#endif
