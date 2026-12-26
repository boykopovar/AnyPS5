#include "SpirvInstructionOperands.hpp"
#include "SpirvBackend/SpirvOutline.hpp"
#include "SpirvBackend/SpirvEmitterHelpers.hpp"
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace ShaderRecompiler {
namespace {

using SpirvInstructions::ExtInstImportsOf;
using SpirvInstructions::IdOnlyExtInstImports;
using SpirvInstructions::Opcode;
using SpirvInstructions::Result;
using SpirvInstructions::VisitIdOperands;

bool Outlinable(spv::Op opcode) {
    switch (opcode) {
    case spv::OpUndef:
    case spv::OpLabel:
    case spv::OpBranch:
    case spv::OpBranchConditional:
    case spv::OpSwitch:
    case spv::OpSelectionMerge:
    case spv::OpLoopMerge:
    case spv::OpPhi:
    case spv::OpUnreachable:
    case spv::OpFunctionCall:
    case spv::OpCopyObject:
    case spv::OpAccessChain:
    case spv::OpInBoundsAccessChain:
    case spv::OpLoad:
    case spv::OpStore:
    case spv::OpArrayLength:
    case spv::OpSampledImage:
    case spv::OpImage:
    case spv::OpImageFetch:
    case spv::OpImageRead:
    case spv::OpImageWrite:
    case spv::OpImageSampleImplicitLod:
    case spv::OpImageSampleExplicitLod:
    case spv::OpImageSampleDrefImplicitLod:
    case spv::OpImageSampleDrefExplicitLod:
    case spv::OpImageGather:
    case spv::OpImageDrefGather:
    case spv::OpImageQuerySizeLod:
    case spv::OpImageQuerySize:
    case spv::OpImageQueryLevels:
    case spv::OpImageQuerySamples:
    case spv::OpImageQueryLod:
    case spv::OpCompositeConstruct:
    case spv::OpCompositeExtract:
    case spv::OpCompositeInsert:
    case spv::OpVectorExtractDynamic:
    case spv::OpVectorInsertDynamic:
    case spv::OpVectorShuffle:
    case spv::OpExtInst:
    case spv::OpConvertFToU:
    case spv::OpConvertFToS:
    case spv::OpConvertSToF:
    case spv::OpConvertUToF:
    case spv::OpUConvert:
    case spv::OpSConvert:
    case spv::OpFConvert:
    case spv::OpQuantizeToF16:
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
    case spv::OpIAddCarry:
    case spv::OpISubBorrow:
    case spv::OpUMulExtended:
    case spv::OpSMulExtended:
    case spv::OpDot:
    case spv::OpAny:
    case spv::OpAll:
    case spv::OpIsNan:
    case spv::OpIsInf:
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
        return true;
    default:
        return false;
    }
}

void Parse(std::span<const std::uint32_t> words, std::vector<std::size_t>& instructions) {
    instructions.clear();
    for (std::size_t offset = 0; offset < words.size();) {
        const auto count = words[offset] >> spv::WordCountShift;
        if (count == 0u || count > words.size() - offset) throw std::runtime_error("outlined SPIR-V region is malformed");
        instructions.push_back(offset);
        offset += count;
    }
}

std::span<const std::uint32_t> At(std::span<const std::uint32_t> words, std::size_t offset) {
    return words.subspan(offset, words[offset] >> spv::WordCountShift);
}

std::optional<std::size_t> ResultIndex(std::span<const std::uint32_t> instruction) {
    if (Opcode(instruction) == spv::OpLabel) return 1u;
    bool hasResult = false;
    bool hasType = false;
    spv::HasResultAndType(Opcode(instruction), &hasResult, &hasType);
    if (!hasResult) return std::nullopt;
    return hasType ? 2u : 1u;
}

template<typename TVisitor>
bool VisitIds(std::span<const std::uint32_t> instruction, const IdOnlyExtInstImports& imports, const TVisitor& visit) {
    bool hasResult = false;
    bool hasType = false;
    spv::HasResultAndType(Opcode(instruction), &hasResult, &hasType);
    const auto result = ResultIndex(instruction);
    bool typeVisited = !hasType;
    bool resultVisited = !result.has_value();
    const bool known = VisitIdOperands(instruction, 1u, imports, [&](std::size_t index) {
        if (index >= instruction.size()) return;
        typeVisited = typeVisited || index == 1u;
        resultVisited = resultVisited || index == *result;
        visit(index);
    });
    if (!known) return false;
    if (!typeVisited && 1u < instruction.size()) visit(1u);
    if (!resultVisited && *result < instruction.size() && (*result != 1u || !hasType)) visit(*result);
    return true;
}

}

SpirvOutline::SpirvOutline(SpirvEmitterState& state) : state(state) {
    if (state.module.InHelperFunction() || state.module.Capturing() || state.currentLabel == 0u) return;
    label = state.currentLabel;
    deferredPhis = state.module.PendingDeferredPhis();
    state.module.BeginCapture();
    active = true;
}

SpirvOutline::~SpirvOutline() {
    if (active) state.module.AbandonCapture();
}

bool SpirvOutline::End(std::uint32_t resultType, std::uint32_t result) {
    if (!active) return false;
    active = false;
    auto& scratch = state.outlineScratch;
    auto& captured = scratch.words;
    auto& instructions = scratch.instructions;
    auto& idWords = scratch.idWords;
    auto& results = scratch.results;
    auto& order = scratch.arguments;
    auto& parameterTypes = scratch.parameterTypes;
    auto& key = scratch.key;
    auto& defined = scratch.defined;
    auto& canonical = scratch.numbers;
    auto& rename = scratch.renames;
    state.module.EndCapture(captured);
    if (state.module.PendingDeferredPhis() != deferredPhis) throw std::logic_error("an outlined SPIR-V region changed the deferred phis of its function");
    const auto keepInline = [&] {
        state.module.AppendCaptured(captured);
        return false;
    };
    const std::span<const std::uint32_t> words(captured);
    Parse(words, instructions);
    if (instructions.empty()) return keepInline();
    const auto imports = ExtInstImportsOf(state.module.ExtInstImportWords());
    defined.Clear();
    results.clear();
    idWords.clear();
    std::size_t resultDefinitions = 0;
    for (const auto offset : instructions) {
        const auto body = At(words, offset);
        if (!Outlinable(Opcode(body)) || !VisitIds(body, imports, [&](std::size_t index) { idWords.push_back(offset + index); })) return keepInline();
        if (const auto index = ResultIndex(body)) {
            if (!defined.Emplace(body[*index], true)) return keepInline();
            results.push_back(body[*index]);
            if (body[*index] == result) ++resultDefinitions;
        }
    }
    if (result != 0u && resultDefinitions != 1u) return keepInline();
    if (Opcode(At(words, instructions.back())) != spv::OpPhi && Opcode(At(words, instructions.back())) != spv::OpLabel) return keepInline();
    const auto& moduleScope = state.module.ModuleScopeResults();
    std::erase_if(idWords, [&](std::size_t index) { return words[index] == 0u || moduleScope.at(words[index]); });
    canonical.Clear();
    std::uint32_t numbered = 0;
    const auto number = [&](std::uint32_t id) {
        if (const auto* found = canonical.Find(id)) return *found;
        const auto value = 0x80000000u | numbered++;
        canonical.Set(id, value);
        return value;
    };
    order.clear();
    for (const auto index : idWords) {
        const auto id = words[index];
        if (defined.Contains(id) || id == label || !canonical.Emplace(id, 0x80000000u | numbered)) continue;
        ++numbered;
        order.push_back(id);
    }
    parameterTypes.clear();
    for (const auto id : order) {
        const auto type = state.module.FunctionResultType(id);
        if (!type.has_value() || !state.module.ValueType(*type)) return keepInline();
        parameterTypes.push_back(*type);
    }
    key.clear();
    key.push_back(resultType);
    key.insert(key.end(), parameterTypes.begin(), parameterTypes.end());
    for (const auto id : order) key.push_back(state.module.Decorated(id, spv::DecorationNonUniform) ? 1u : 0u);
    number(label);
    const auto keyStart = key.size();
    key.insert(key.end(), words.begin(), words.end());
    for (const auto index : idWords) key[keyStart + index] = number(words[index]);
    for (const auto id : results) state.module.AppendDecorationKey(id, key);
    key.push_back(result != 0u ? number(result) : 0u);
    auto& region = state.outlinedRegions.try_emplace(key).first->second;
    if (region.function != 0u) {
        state.module.RemoveDecorationsAndNames(results);
    } else {
        const auto sites = region.sites.size() + 1u;
        const auto parameters = order.size();
        const bool shared = (sites - 1u) * words.size() > 10u + 3u * parameters + sites * (4u + parameters) + (sites - 1u) * 4u;
        if (!shared) {
            std::size_t merge = instructions.size();
            for (std::size_t index = instructions.size(); index-- > 0u;) {
                if (Opcode(At(words, instructions[index])) == spv::OpLabel) {
                    merge = index;
                    break;
                }
            }
            const std::size_t tail = result != 0u ? 1u : 0u;
            if (merge < instructions.size() && instructions.size() - 1u - merge == tail && (result == 0u || At(words, instructions.back())[2] == result)) {
                region.sites.push_back({state.module.FunctionSize(), words.size(), result, At(words, instructions[merge])[1], order, results});
            }
            return keepInline();
        }
        const auto id = state.module.AllocateId();
        rename.Clear();
        std::vector<std::uint32_t> helper;
        helper.reserve(words.size() + 8u + 3u * order.size());
        const auto append = [&](std::initializer_list<std::uint32_t> instruction) {
            helper.push_back((static_cast<std::uint32_t>(instruction.size()) << spv::WordCountShift) | *instruction.begin());
            helper.insert(helper.end(), instruction.begin() + 1, instruction.end());
        };
        const auto functionType = state.module.Type(spv::OpTypeFunction, resultType, std::span<const std::uint32_t>(parameterTypes));
        append({spv::OpFunction, resultType, id, spv::FunctionControlDontInlineMask, functionType});
        for (std::size_t index = 0; index < order.size(); ++index) {
            const auto parameter = state.module.AllocateId();
            rename.Emplace(order[index], parameter);
            append({spv::OpFunctionParameter, parameterTypes[index], parameter});
            if (state.module.Decorated(order[index], spv::DecorationNonUniform)) state.module.AddAnnotation(spv::OpDecorate, parameter, spv::DecorationNonUniform);
        }
        const auto entry = state.module.AllocateId();
        rename.Emplace(label, entry);
        const auto returned = result != 0u ? state.module.AllocateId() : 0u;
        if (result != 0u) rename.Emplace(result, returned);
        append({spv::OpLabel, entry});
        const auto helperStart = helper.size();
        helper.insert(helper.end(), words.begin(), words.end());
        for (const auto index : idWords) {
            if (const auto* renamed = rename.Find(words[index])) helper[helperStart + index] = *renamed;
        }
        if (result != 0u) append({spv::OpReturnValue, returned});
        else append({spv::OpReturn});
        append({spv::OpFunctionEnd});
        state.module.AppendHelperFunction(helper);
        region.function = id;
        for (auto& site : region.sites) {
            std::vector<std::uint32_t> replacement{(static_cast<std::uint32_t>(4u + site.arguments.size()) << spv::WordCountShift) | spv::OpFunctionCall, resultType, site.result != 0u ? site.result : state.module.AllocateId(), id};
            replacement.insert(replacement.end(), site.arguments.begin(), site.arguments.end());
            replacement.insert(replacement.end(), {(2u << spv::WordCountShift) | spv::OpBranch, site.merge, (2u << spv::WordCountShift) | spv::OpLabel, site.merge});
            std::erase_if(site.defined, [&](std::uint32_t id) { return id == site.result || id == site.merge; });
            state.module.ReplaceFunctionRange(site.offset, site.words, std::move(replacement), std::move(site.defined));
        }
        region.sites = {};
    }
    std::vector<std::uint32_t> call{spv::OpFunctionCall, resultType, result != 0u ? result : state.module.AllocateId(), region.function};
    call.insert(call.end(), order.begin(), order.end());
    state.module.AddFunction(std::span<const std::uint32_t>(call));
    state.currentLabel = label;
    return true;
}

}
