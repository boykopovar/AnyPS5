#include "Optimization/SrtWalker/SrtInstructionPredicates.hpp"

#include <algorithm>
#include <unordered_set>
#include <vector>

namespace ShaderRecompiler::Detail {

bool IsRawRead(const IrResourcePlan& program, const IrValue& inst) {
    return IsRawRead(program, inst.Opcode(), inst.Flags<MemoryFlags>().index);
}

bool IsRawRead(const IrResourcePlan& program, IrOpcode op, std::uint32_t index) {
    if (op != IrOpcode::LoadAddressU32 && op != IrOpcode::ReadConstBuffer) {
        return false;
    }
    if (index >= program.memoryInfo.size()) {
        return false;
    }
    const auto kind = program.memoryInfo[index].kind;
    return (op == IrOpcode::LoadAddressU32 && kind == ResourceKind::ScalarAddress) || (op == IrOpcode::ReadConstBuffer && kind == ResourceKind::ScalarBuffer);
}

bool IsMemoryRead(IrOpcode opcode) {
    return opcode == IrOpcode::ReadConst || opcode == IrOpcode::LoadAddressU32 || opcode == IrOpcode::ReadConstBuffer;
}

bool LoadedFromMemory(const IrValue& handle) {
    std::vector<const IrValue*> pending;
    std::vector<const IrValue*> visited;
    for (std::size_t index = 0; index < handle.ArgumentCount(); ++index) pending.push_back(handle.Argument(index));
    while (!pending.empty()) {
        const IrValue* value = pending.back();
        pending.pop_back();
        if (value == nullptr) continue;
        value = value->Resolve();
        if (value->HasImmediate() || std::find(visited.begin(), visited.end(), value) != visited.end()) continue;
        visited.push_back(value);
        if (IsMemoryRead(value->Opcode())) return true;
        for (std::size_t index = 0; index < value->ArgumentCount(); ++index) pending.push_back(value->Argument(index));
    }
    return false;
}

bool IsDescriptorHandle(IrOpcode opcode) {
    switch (opcode) {
        case IrOpcode::GetBufferResource:
        case IrOpcode::GetAddressResource:
        case IrOpcode::GetImageResource:
        case IrOpcode::GetSamplerResource: return true;
        default: return false;
    }
}

bool IsRuntimeSelect(IrOpcode opcode) {
    return opcode == IrOpcode::SelectU1 || opcode == IrOpcode::SelectU32 || opcode == IrOpcode::SelectF32;
}

bool ActiveMaskImplies(const IrResourcePlan& program, const IrValue* mask, const IrValue* condition) {
    if (mask == nullptr || condition == nullptr) return false;
    mask = mask->Resolve();
    condition = condition->Resolve();
    if (mask == condition) return true;
    if (EquivalentValue(program, mask, condition)) return true;
    if (mask->Opcode() == IrOpcode::LogicalAnd && mask->ArgumentCount() == 2) {
        return ActiveMaskImplies(program, mask->Argument(0), condition) || ActiveMaskImplies(program, mask->Argument(1), condition);
    }
    return false;
}

bool IsRuntimeUniformOp(IrOpcode opcode) {
    switch (opcode) {
        case IrOpcode::BitCastU32F32:
        case IrOpcode::BitCastF32U32:
        case IrOpcode::ConvertU32F32:
        case IrOpcode::ConvertS32F32:
        case IrOpcode::ConvertF32U32:
        case IrOpcode::CompositeConstructU64:
        case IrOpcode::CompositeExtractU64:
        case IrOpcode::CompositeConstructU32x2:
        case IrOpcode::CompositeExtractU32x2:
        case IrOpcode::BitFieldInsert:
        case IrOpcode::BitFieldUExtract:
        case IrOpcode::BitFieldSExtract:
        case IrOpcode::IAdd32:
        case IrOpcode::IAdd64:
        case IrOpcode::IAddCarry32:
        case IrOpcode::ISub32:
        case IrOpcode::ISub64:
        case IrOpcode::IMul32:
        case IrOpcode::IMul64:
        case IrOpcode::SMin32:
        case IrOpcode::UMin32:
        case IrOpcode::ShiftLeftLogical32:
        case IrOpcode::ShiftLeftLogical64:
        case IrOpcode::ShiftRightLogical32:
        case IrOpcode::ShiftRightLogical64:
        case IrOpcode::ShiftRightArithmetic32:
        case IrOpcode::ShiftRightArithmetic64:
        case IrOpcode::BitwiseAnd32:
        case IrOpcode::BitwiseAnd64:
        case IrOpcode::BitwiseOr32:
        case IrOpcode::BitwiseXor32:
        case IrOpcode::BitwiseNot32:
        case IrOpcode::BitCount32:
        case IrOpcode::FindILsb32:
        case IrOpcode::FindUMsb32:
        case IrOpcode::SelectU1:
        case IrOpcode::SelectU32:
        case IrOpcode::SelectF32:
        case IrOpcode::SLessThan32:
        case IrOpcode::ULessThan32:
        case IrOpcode::IEqual32:
        case IrOpcode::UGreaterThan32:
        case IrOpcode::UGreaterThanEqual32:
        case IrOpcode::INotEqual32:
        case IrOpcode::LogicalOr:
        case IrOpcode::LogicalAnd:
        case IrOpcode::LogicalXor:
        case IrOpcode::LogicalNot:
        case IrOpcode::FPOrdLessThanEqual32:
        case IrOpcode::FPOrdGreaterThanEqual32:
        case IrOpcode::FPIsNan32:
        case IrOpcode::FPMul32:
        case IrOpcode::NanPropagateF32:
        case IrOpcode::FPTrunc32: return true;
        default: return false;
    }
}

namespace {

bool holdsFoldableValue(IrValue* value, std::uint32_t depth, std::vector<const IrValue*>& seen) {
    value = value->Resolve();
    if (value->HasImmediate()) {
        return false;
    }
    switch (value->Opcode()) {
        case IrOpcode::GetShaderBase:
        case IrOpcode::GetExec:
        case IrOpcode::GetExecLo:
        case IrOpcode::GetExecHi:
        case IrOpcode::Ballot:
        case IrOpcode::LaneId:
        case IrOpcode::ImageRead:
        case IrOpcode::ImageSampleExplicitLod:
        case IrOpcode::ImageSampleImplicitLod:
        case IrOpcode::ImageSampleRaw: return true;
        default: break;
    }
    if (depth == 0u) {
        return false;
    }
    if (value->IsPhi()) {
        if (std::ranges::find(seen, value) != seen.end()) {
            return false;
        }
        seen.push_back(value);
    } else if (!IsRuntimeUniformOp(value->Opcode()) && value->Opcode() != IrOpcode::CompositeExtractU32x4 && value->Opcode() != IrOpcode::WqmU64) {
        return false;
    }
    for (std::size_t index = 0; index < value->ArgumentCount(); index++) {
        if (holdsFoldableValue(value->Argument(index), depth - 1u, seen)) {
            return true;
        }
    }
    return false;
}

}

bool HoldsFoldableValue(IrValue* value, std::uint32_t depth) {
    std::vector<const IrValue*> seen;
    return holdsFoldableValue(value, depth, seen);
}

bool StageHasHelperLanes(IrShaderStage stage) {
    return stage == IrShaderStage::Pixel;
}

bool ScalarLaneSelector(const IrValue* value) {
    std::vector<const IrValue*> pending{value};
    std::unordered_set<const IrValue*> seen;
    while (!pending.empty()) {
        const IrValue* current = pending.back()->Resolve();
        pending.pop_back();
        if (!seen.insert(current).second) continue;
        if (current->HasImmediate() && current->Type() == IrType::U32) continue;
        switch (current->Opcode()) {
            case IrOpcode::Ballot:
            case IrOpcode::GetExec:
            case IrOpcode::GetExecLo:
            case IrOpcode::GetExecHi:
                continue;
            case IrOpcode::CompositeExtractU32x4: {
                const IrValue* ballot = current->ArgumentCount() == 2u ? current->Argument(0)->Resolve() : nullptr;
                const IrValue* index = current->ArgumentCount() == 2u ? current->Argument(1)->Resolve() : nullptr;
                if (ballot == nullptr || ballot->Opcode() != IrOpcode::Ballot || index == nullptr || !index->HasImmediate() || index->Type() != IrType::U32) return false;
                continue;
            }
            case IrOpcode::FindILsb32:
            case IrOpcode::FindUMsb32:
                if (current->ArgumentCount() != 1u) return false;
                pending.push_back(current->Argument(0));
                continue;
            case IrOpcode::SelectU32:
                if (current->ArgumentCount() != 3u) return false;
                pending.push_back(current->Argument(1));
                pending.push_back(current->Argument(2));
                continue;
            case IrOpcode::BitwiseAnd32:
            case IrOpcode::BitwiseOr32:
            case IrOpcode::IAdd32:
            case IrOpcode::ISub32:
            case IrOpcode::ShiftLeftLogical32:
            case IrOpcode::ShiftRightLogical32:
                if (current->ArgumentCount() != 2u) return false;
                pending.push_back(current->Argument(0));
                pending.push_back(current->Argument(1));
                continue;
            case IrOpcode::Phi:
                for (std::size_t index = 0; index < current->ArgumentCount(); ++index) pending.push_back(current->Argument(index));
                continue;
            default:
                return false;
        }
    }
    return true;
}

}
