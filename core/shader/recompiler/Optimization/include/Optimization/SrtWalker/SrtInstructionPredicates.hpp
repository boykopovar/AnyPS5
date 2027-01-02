#ifndef CORE_SHADER_RECOMPILIER_OPTIMIZATION_SRTWALKER_SRTINSTRUCTIONPREDICATES_HPP
#define CORE_SHADER_RECOMPILIER_OPTIMIZATION_SRTWALKER_SRTINSTRUCTIONPREDICATES_HPP

#include "IntermediateRepresentation/IrProgram.hpp"

#include <algorithm>
#include <array>
#include <concepts>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ShaderRecompiler::Detail {

bool IsRawRead(const IrResourcePlan& program, const IrValue& inst);
bool IsRawRead(const IrResourcePlan& program, IrOpcode op, std::uint32_t memoryIndex);
bool IsMemoryRead(IrOpcode opcode);
bool LoadedFromMemory(const IrValue& handle);
bool IsDescriptorHandle(IrOpcode opcode);
bool IsRuntimeSelect(IrOpcode opcode);
bool IsRuntimeUniformOp(IrOpcode opcode);
bool HoldsFoldableValue(IrValue* value, std::uint32_t depth);

bool ActiveMaskImplies(const IrResourcePlan& program, const IrValue* mask, const IrValue* condition, RuntimeReadComparison reads = RuntimeReadComparison::ByOperands);

inline bool ActiveMaskImplies(const IrResourcePlan& program, IrValue* mask, IrValue* condition) {
    return ActiveMaskImplies(program, static_cast<const IrValue*>(mask), static_cast<const IrValue*>(condition));
}

inline bool ActiveMaskImplies(const IrResourcePlan& program, const IrValue* mask, IrValue* condition) {
    return ActiveMaskImplies(program, mask, static_cast<const IrValue*>(condition));
}

inline bool ActiveMaskImplies(const IrResourcePlan& program, IrValue* mask, const IrValue* condition) {
    return ActiveMaskImplies(program, static_cast<const IrValue*>(mask), condition);
}

template<typename TNode>
requires (!std::is_pointer_v<std::decay_t<TNode>>)
bool LoadedFromMemoryNode(const TNode& handle) {
    if (!handle.Valid()) return false;
    std::vector<TNode> pending;
    std::vector<const void*> visited;
    for (std::size_t index = 0; index < handle.ArgumentCount(); ++index) pending.push_back(handle.Argument(index));
    while (!pending.empty()) {
        const TNode value = pending.back();
        pending.pop_back();
        if (!value.Valid()) continue;
        if (value.HasImmediate() || std::find(visited.begin(), visited.end(), value.Identity()) != visited.end()) continue;
        visited.push_back(value.Identity());
        if (IsMemoryRead(value.Opcode())) return true;
        for (std::size_t index = 0; index < value.ArgumentCount(); ++index) pending.push_back(value.Argument(index));
    }
    return false;
}

template<typename TNode>
requires (!std::is_pointer_v<std::decay_t<TNode>>)
bool EquivalentNodeImpl(const IrResourcePlan& program, const TNode& left, const TNode& right, std::vector<std::pair<const void*, const void*>>& visited) {
    if (left.Identity() == right.Identity()) return true;
    if (!left.Valid() || !right.Valid()) return false;
    if (left.HasImmediate() && right.HasImmediate()) {
        return left.Type() == right.Type() && left.ImmediateBits() == right.ImmediateBits();
    }
    if (left.HasImmediate() || right.HasImmediate() || left.Type() != right.Type()) return false;
    if (left.Type() == IrType::ScalarReg || left.Type() == IrType::VectorReg) {
        return left.RegisterBank() == right.RegisterBank() && left.RegisterIndex() == right.RegisterIndex();
    }
    if (left.Opcode() != right.Opcode() || left.ArgumentCount() != right.ArgumentCount()) return false;
    const auto entry = std::make_pair(left.Identity(), right.Identity());
    if (std::find(visited.begin(), visited.end(), entry) != visited.end()) return true;
    visited.push_back(entry);
    const bool runtimeRead = left.Opcode() == IrOpcode::ReadConstBuffer || AddressOpcodeInfoOf(left.Opcode()).access == AddressAccess::Read;
    if (runtimeRead) {
        const auto leftIndex = left.template Flags<MemoryFlags>().index;
        const auto rightIndex = right.template Flags<MemoryFlags>().index;
        if (leftIndex >= program.memoryInfo.size() || rightIndex >= program.memoryInfo.size() || !(program.memoryInfo[leftIndex] == program.memoryInfo[rightIndex])) return false;
    } else if (left.template Flags<std::uint64_t>() != right.template Flags<std::uint64_t>()) {
        return false;
    }
    for (std::size_t index = 0; index < left.ArgumentCount(); ++index) {
        if (left.Opcode() == IrOpcode::Phi && left.PhiBlockKey(index) != right.PhiBlockKey(index)) return false;
        if (!EquivalentNodeImpl(program, left.Argument(index), right.Argument(index), visited)) return false;
    }
    return true;
}

template<typename TNode>
requires (!std::is_pointer_v<std::decay_t<TNode>>)
bool EquivalentNode(const IrResourcePlan& program, const TNode& left, const TNode& right) {
    std::vector<std::pair<const void*, const void*>> visited;
    return EquivalentNodeImpl(program, left, right, visited);
}

template<typename TNode>
requires (!std::is_pointer_v<std::decay_t<TNode>>)
bool ResolveInvariantPhiNode(const IrResourcePlan& program, const TNode& value, TNode& invariant) {
    if (!value.Valid()) return false;
    if (!value.IsPhi()) {
        invariant = value;
        return true;
    }
    bool found = false;
    TNode undefined;
    std::vector<TNode> pending{value};
    std::unordered_set<const void*> visited;
    while (!pending.empty()) {
        const TNode current = pending.back();
        pending.pop_back();
        if (!current.Valid()) return false;
        if (current.IsPhi()) {
            if (!visited.insert(current.Identity()).second) continue;
            for (std::size_t index = 0; index < current.ArgumentCount(); ++index) pending.push_back(current.Argument(index));
            continue;
        }
        if (!current.HasImmediate() && IsUndefinedOpcode(current.Opcode())) {
            if (!undefined.Valid()) undefined = current;
            continue;
        }
        if (!found) {
            invariant = current;
            found = true;
        } else if (!EquivalentNode(program, invariant, current)) {
            return false;
        }
    }
    if (!found) invariant = undefined;
    return invariant.Valid();
}

template<typename TNode>
requires (!std::is_pointer_v<std::decay_t<TNode>>)
bool ActiveMaskImplies(const IrResourcePlan& program, const TNode& mask, const TNode& condition) {
    if (!mask.Valid() || !condition.Valid()) return false;
    if (mask.Identity() == condition.Identity()) return true;
    if (EquivalentNode(program, mask, condition)) return true;
    if (mask.Opcode() == IrOpcode::LogicalAnd && mask.ArgumentCount() == 2) {
        return ActiveMaskImplies(program, mask.Argument(0), condition) || ActiveMaskImplies(program, mask.Argument(1), condition);
    }
    return false;
}

}

#endif
