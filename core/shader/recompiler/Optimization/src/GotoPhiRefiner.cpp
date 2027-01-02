#include "Optimization/GotoPhiRefiner.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ShaderRecompiler {

namespace {

constexpr std::size_t MaxRefinementDepth = 64;
constexpr std::size_t MaxRefinementRounds = 32;
constexpr std::uint32_t None = static_cast<std::uint32_t>(-1);
constexpr std::uint32_t DenseIdLimit = 8192u;
constexpr std::uint32_t MaxAdjustments = 4u;

struct Fact {
    const IrValue* condition = nullptr;
    bool value = false;
};

bool FactsEqual(const std::vector<Fact>& a, const std::vector<Fact>& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].condition != b[i].condition || a[i].value != b[i].value) return false;
    }
    return true;
}

struct FactVecHash {
    std::size_t operator()(const std::vector<Fact>* vec) const noexcept {
        std::uint64_t h = 14695981039346656037ull;
        for (const auto& fact : *vec) {
            h ^= reinterpret_cast<std::uintptr_t>(fact.condition);
            h *= 1099511628211ull;
            h ^= static_cast<std::uint64_t>(fact.value);
            h *= 1099511628211ull;
        }
        return static_cast<std::size_t>(h);
    }
};

struct FactVecEqual {
    bool operator()(const std::vector<Fact>* a, const std::vector<Fact>* b) const noexcept {
        return a == b || FactsEqual(*a, *b);
    }
};

struct ReliedSet {
    std::vector<std::uint32_t> items;

    void Clear() { items.clear(); }

    void Insert(std::uint32_t block) {
        for (const auto v : items) {
            if (v == block) return;
        }
        items.push_back(block);
    }

    void Merge(const std::uint32_t* begin, std::uint32_t count) {
        for (std::uint32_t i = 0; i < count; ++i) Insert(begin[i]);
    }
};

struct Memo {
    IrValue* result = nullptr;
    std::size_t reliedBegin = 0;
    std::uint32_t reliedCount = 0;
    bool done = false;
};

struct RefinedKey {
    std::size_t factSet = 0;
    const IrValue* value = nullptr;
    bool operator==(const RefinedKey&) const = default;
};

struct RefinedKeyHash {
    std::size_t operator()(const RefinedKey& key) const noexcept {
        std::uint64_t h = 14695981039346656037ull;
        h = (h ^ key.factSet) * 1099511628211ull;
        h = (h ^ reinterpret_cast<std::uintptr_t>(key.value)) * 1099511628211ull;
        return static_cast<std::size_t>(h);
    }
};

struct RestrictedKey {
    std::size_t factSet = 0;
    const IrValue* phi = nullptr;
    const IrValue* guard = nullptr;
    bool expected = false;
    bool operator==(const RestrictedKey&) const = default;
};

struct RestrictedKeyHash {
    std::size_t operator()(const RestrictedKey& key) const noexcept {
        std::uint64_t h = 14695981039346656037ull;
        h = (h ^ key.factSet) * 1099511628211ull;
        h = (h ^ reinterpret_cast<std::uintptr_t>(key.phi)) * 1099511628211ull;
        h = (h ^ reinterpret_cast<std::uintptr_t>(key.guard)) * 1099511628211ull;
        h = (h ^ static_cast<std::uint64_t>(key.expected)) * 1099511628211ull;
        return static_cast<std::size_t>(h);
    }
};

struct BlockNode {
    IrBlock* block = nullptr;
    std::uint32_t dominator = None;
    std::uint32_t enter = 0;
    std::uint32_t leave = 0;
    std::uint32_t domStart = 0;
    std::uint32_t domEnd = 0;
    std::uint32_t predBegin = 0;
    std::uint32_t predEnd = 0;
    std::uint32_t succBegin = 0;
    std::uint32_t succEnd = 0;
    std::uint32_t factSet = 0;
};

IrValue* PhiIncoming(const IrValue& phi, const IrBlock* predecessor, std::size_t hintIndex) {
    const std::size_t count = phi.ArgumentCount();
    if (hintIndex < count && phi.PhiBlock(hintIndex) == predecessor) return phi.Argument(hintIndex);
    for (std::size_t index = 0; index < count; ++index) {
        if (phi.PhiBlock(index) == predecessor) return phi.Argument(index);
    }
    return nullptr;
}

class Refinement {
public:
    explicit Refinement(IrProgram& program) : m_program(program) {}

    bool Init() {
        const auto& programOrder = m_program.BlockOrder();
        const auto& info = m_program.Metadata().blockInfo;
        if (programOrder.empty() || programOrder.size() != info.size()) return false;
        bool hasCandidateBranch = false;
        std::uint32_t maxDenseId = 0u;
        bool hasDense = false;
        for (std::size_t index = 0; index < info.size(); ++index) {
            if (programOrder[index] != nullptr) {
                const auto bid = programOrder[index]->Id();
                if (bid < DenseIdLimit) {
                    hasDense = true;
                    if (bid > maxDenseId) maxDenseId = bid;
                }
            }
            const auto& terminator = info[index].terminator;
            if (terminator.kind != TerminatorKind::ConditionalBranch || terminator.loopHeader || info[index].condition == nullptr || terminator.trueBlock == terminator.falseBlock) continue;
            const IrValue* condition = info[index].condition->Resolve();
            if (condition->IsPhi() && condition->Type() == IrType::Bool) hasCandidateBranch = true;
        }
        if (!hasCandidateBranch) return false;

        BuildGraph(hasDense ? static_cast<std::size_t>(maxDenseId) + 1u : 0u);
        if (!CollectFacts(maxDenseId, hasDense)) return false;
        BuildFactSets();
        m_reachWords = (m_nodes.size() + 63u) >> 6u;
        return true;
    }

    std::uint32_t RunRound(bool resetMemo) {
        if (resetMemo) {
            m_refined.clear();
            m_restricted.clear();
            m_memos.clear();
            m_reliedArena.clear();
        }
        std::uint32_t replaced = 0;
        const std::size_t n = m_nodes.size();
        for (std::size_t position = 0; position < n; ++position) {
            const auto& blockFacts = m_facts[position];
            if (blockFacts.empty()) continue;
            const std::size_t factSet = m_nodes[position].factSet;
            for (IrValue* inst : m_nodes[position].block->Instructions()) {
                if (inst->IsPhi()) continue;
                for (std::size_t operand = 0; operand < inst->ArgumentCount(); ++operand) {
                    IrValue* argument = inst->Argument(operand);
                    if (argument == nullptr) continue;
                    IrValue* value = argument->Resolve();
                    if (!value->IsPhi() || value->Type() == IrType::Bool) continue;
                    if (IrValue* refined = Refined(value, static_cast<std::uint32_t>(position), blockFacts, factSet); refined != nullptr && refined != value) {
                        inst->ReplaceArgument(operand, refined);
                        ++replaced;
                    }
                }
            }
        }
        return replaced;
    }

    std::uint32_t RestrictDescriptors() {
        if (!HasDescriptorPhi()) return 0u;
        BuildGraph(0u);
        return RestrictDescriptorPhis();
    }

private:
    void BuildGraph(std::size_t initialDenseCap) {
        if (!m_nodes.empty()) return;
        BuildReversePostOrder(*m_program.BlockOrder().front(), initialDenseCap);
        BuildGraphArrays();
        ComputeDominators();
    }

    bool HasDescriptorPhi() const {
        for (const IrBlock* block : m_program.BlockOrder()) {
            if (block == nullptr) continue;
            for (const IrValue* inst : block->Instructions()) {
                if (inst->HasImmediate() || !DescriptorHandle(*inst)) continue;
                for (std::size_t operand = 0; operand < inst->ArgumentCount(); ++operand) {
                    if (inst->Argument(operand) != nullptr && inst->Argument(operand)->Resolve()->IsPhi()) return true;
                }
            }
        }
        return false;
    }

    enum class Lattice : std::uint8_t { Unknown, False, True, Over };

    static bool DescriptorHandle(const IrValue& inst) {
        const auto opcode = inst.Opcode();
        return opcode == IrOpcode::GetImageResource || opcode == IrOpcode::GetSamplerResource || opcode == IrOpcode::GetBufferResource;
    }

    std::uint32_t RestrictDescriptorPhis() {
        std::uint32_t replaced = 0;
        for (std::size_t position = 0; position < m_nodes.size(); ++position) {
            std::vector<IrValue*> handles;
            std::ranges::copy_if(m_nodes[position].block->Instructions(), std::back_inserter(handles), [](const IrValue* inst) { return !inst->HasImmediate() && DescriptorHandle(*inst); });
            for (IrValue* inst : handles) {
                for (std::size_t operand = 0; operand < inst->ArgumentCount(); ++operand) {
                    if (inst->Argument(operand) == nullptr) continue;
                    IrValue* value = inst->Argument(operand)->Resolve();
                    const bool adjustable = inst->Opcode() == IrOpcode::GetSamplerResource && operand == 3u;
                    if (IrValue* restricted = RestrictedWord(*value, *inst, static_cast<std::uint32_t>(position), adjustable ? MaxAdjustments : 0u)) {
                        inst->ReplaceArgument(operand, restricted);
                        ++replaced;
                    }
                }
            }
        }
        return replaced;
    }

    IrValue* RestrictedWord(IrValue& value, IrValue& handle, std::uint32_t use, std::uint32_t adjustments) {
        if (value.HasImmediate()) return nullptr;
        if (adjustments == 0u || value.Opcode() != IrOpcode::BitwiseOr32) return Restricted(value, use);
        std::array<IrValue*, 2> operands{value.Argument(0)->Resolve(), value.Argument(1)->Resolve()};
        bool changed = false;
        for (IrValue*& operand : operands) {
            if (IrValue* restricted = RestrictedWord(*operand, handle, use, adjustments - 1u)) {
                operand = restricted;
                changed = true;
            }
        }
        if (!changed) return nullptr;
        IrValue& word = m_program.CreateValue(IrOpcode::BitwiseOr32, IrType::U32);
        for (IrValue* operand : operands) word.AddArgument(operand);
        handle.Parent()->InsertInstructionBefore(&handle, &word);
        return &word;
    }

    IrValue* Restricted(IrValue& value, std::uint32_t use) {
        const auto undefined = UndefinedOpcode(value.Type());
        const auto junction = value.IsPhi() && value.Parent() != nullptr ? IndexOf(value.Parent()) : None;
        if (!undefined || junction == None || junction == use || !SpendFeasibilityWork(value.ArgumentCount())) return nullptr;
        std::vector<bool> dead(value.ArgumentCount(), false);
        bool changed = false;
        for (std::size_t index = 0; index < value.ArgumentCount(); ++index) {
            const auto* feasible = Feasible(junction, value.PhiBlock(index));
            if (m_feasibilityWork == 0) return nullptr;
            dead[index] = feasible != nullptr && !(*feasible)[use];
            const IrValue* arm = value.Argument(index)->Resolve();
            changed = changed || (dead[index] && (arm->HasImmediate() || arm->Opcode() != *undefined));
        }
        if (!changed || std::ranges::all_of(dead, std::identity{})) return nullptr;
        const auto key = std::make_pair(static_cast<const IrValue*>(&value), dead);
        if (const auto known = m_restrictedPhis.find(key); known != m_restrictedPhis.end()) return known->second;
        IrValue& restricted = m_program.CreateValue(IrOpcode::Phi, value.Type());
        for (std::size_t index = 0; index < value.ArgumentCount(); ++index) restricted.AddPhiOperand(value.PhiBlock(index), dead[index] ? Undefined(*undefined, value.Type()) : value.Argument(index));
        value.Parent()->InsertInstructionBefore(nullptr, &restricted);
        m_restrictedPhis.emplace(key, &restricted);
        return &restricted;
    }

    bool SpendFeasibilityWork(std::size_t steps) {
        if (steps > m_feasibilityWork) {
            m_feasibilityWork = 0;
            return false;
        }
        m_feasibilityWork -= steps;
        return true;
    }

    const std::vector<bool>* Feasible(std::uint32_t junction, const IrBlock* entered) {
        const auto key = std::make_pair(junction, entered);
        if (const auto found = m_feasible.find(key); found != m_feasible.end()) return found->second.empty() ? nullptr : &found->second;
        if (m_feasibilityWork == 0) return nullptr;
        if (m_info.empty()) {
            const auto& programOrder = m_program.BlockOrder();
            const auto& info = m_program.Metadata().blockInfo;
            for (std::size_t index = 0; programOrder.size() == info.size() && index < info.size(); ++index) {
                m_info.emplace(programOrder[index], &info[index]);
                m_byId.emplace(info[index].id, programOrder[index]);
                if (info[index].terminator.loopHeader) m_loopMerges.insert(info[index].terminator.mergeBlock);
            }
        }
        const IrBlock* start = m_nodes[junction].block;
        if (!SpendFeasibilityWork(start->Instructions().size())) return nullptr;
        const auto constantArm = [&](const IrValue* inst) {
            if (inst->HasImmediate() || !inst->IsPhi() || inst->Type() != IrType::Bool) return false;
            if (!SpendFeasibilityWork(inst->ArgumentCount())) return false;
            const IrValue* arm = PhiIncoming(*inst, entered, 0u);
            return arm != nullptr && arm->Resolve()->HasImmediate();
        };
        if (std::ranges::none_of(start->Instructions(), constantArm)) {
            if (m_feasibilityWork != 0) m_feasible.try_emplace(key);
            return nullptr;
        }
        if (!SpendFeasibilityWork(m_nodes.size())) return nullptr;
        std::vector<bool> executable(m_nodes.size(), false);
        std::set<std::pair<const IrBlock*, const IrBlock*>> edges;
        std::unordered_map<const IrValue*, Lattice> state;
        const auto lookup = [&](const IrValue* value) {
            value = value->Resolve();
            if (value->HasImmediate()) return value->Type() == IrType::Bool ? (value->ImmediateBool() ? Lattice::True : Lattice::False) : Lattice::Over;
            const auto defined = value->Parent() != nullptr ? IndexOf(value->Parent()) : None;
            if (defined == None || (defined != junction && Dominates(defined, junction))) return Lattice::Over;
            const auto found = state.find(value);
            return found == state.end() ? Lattice::Unknown : found->second;
        };
        const auto meet = [](Lattice left, Lattice right) {
            if (left == Lattice::Unknown) return right;
            if (right == Lattice::Unknown || left == right) return left;
            return Lattice::Over;
        };
        const auto evaluate = [&](const IrValue& inst) {
            if (inst.Type() != IrType::Bool) return Lattice::Over;
            if (inst.IsPhi()) {
                if (inst.Parent() == start) {
                    for (std::size_t index = 0; index < inst.ArgumentCount(); ++index) {
                        const IrValue* arm = inst.Argument(index)->Resolve();
                        if (inst.PhiBlock(index) == entered) return arm->HasImmediate() ? (arm->ImmediateBool() ? Lattice::True : Lattice::False) : Lattice::Over;
                    }
                    return Lattice::Over;
                }
                Lattice result = Lattice::Unknown;
                for (std::size_t index = 0; index < inst.ArgumentCount(); ++index) {
                    if (edges.contains({inst.PhiBlock(index), inst.Parent()})) result = meet(result, lookup(inst.Argument(index)));
                }
                return result;
            }
            const auto argument = [&](std::size_t index) { return lookup(inst.Argument(index)); };
            const auto known = [](Lattice value) { return value == Lattice::True || value == Lattice::False; };
            switch (inst.Opcode()) {
                case IrOpcode::LogicalNot: {
                    const auto value = argument(0);
                    return known(value) ? (value == Lattice::True ? Lattice::False : Lattice::True) : value;
                }
                case IrOpcode::LogicalAnd:
                case IrOpcode::LogicalOr: {
                    const auto absorbing = inst.Opcode() == IrOpcode::LogicalAnd ? Lattice::False : Lattice::True;
                    const auto left = argument(0);
                    const auto right = argument(1);
                    if (left == absorbing || right == absorbing) return absorbing;
                    if (left == Lattice::Unknown || right == Lattice::Unknown) return Lattice::Unknown;
                    return known(left) && known(right) ? left : Lattice::Over;
                }
                case IrOpcode::LogicalXor: {
                    const auto left = argument(0);
                    const auto right = argument(1);
                    if (left == Lattice::Unknown || right == Lattice::Unknown) return Lattice::Unknown;
                    return known(left) && known(right) ? (left == right ? Lattice::False : Lattice::True) : Lattice::Over;
                }
                case IrOpcode::SelectU1: {
                    const auto condition = argument(0);
                    if (condition == Lattice::True) return argument(1);
                    if (condition == Lattice::False) return argument(2);
                    return condition == Lattice::Unknown ? Lattice::Unknown : meet(argument(1), argument(2));
                }
                default: return Lattice::Over;
            }
        };
        const auto follow = [&](const IrBlock* from, const IrBlock* to, bool& changed) {
            if (to == start || !edges.insert({from, to}).second) return;
            changed = true;
            if (const auto found = IndexOf(to); found != None) executable[found] = true;
        };
        executable[junction] = true;
        for (bool changed = true; changed;) {
            if (!SpendFeasibilityWork(m_nodes.size())) return nullptr;
            changed = false;
            for (std::size_t position = 0; position < m_nodes.size(); ++position) {
                if (!executable[position]) continue;
                const IrBlock* block = m_nodes[position].block;
                if (!SpendFeasibilityWork(block->Successors().size())) return nullptr;
                for (const IrValue* inst : block->Instructions()) {
                    if (!SpendFeasibilityWork(1)) return nullptr;
                    if (inst->HasImmediate() || inst->Type() != IrType::Bool) continue;
                    if (!SpendFeasibilityWork(inst->ArgumentCount())) return nullptr;
                    auto& current = state.try_emplace(inst, Lattice::Unknown).first->second;
                    const auto next = meet(current, evaluate(*inst));
                    if (next != current) {
                        current = next;
                        changed = true;
                    }
                }
                const auto info = m_info.find(block);
                const bool conditional = info != m_info.end() && info->second->terminator.kind == TerminatorKind::ConditionalBranch && info->second->condition != nullptr;
                if (!conditional) {
                    for (const IrBlock* successor : block->Successors()) follow(block, successor, changed);
                    continue;
                }
                const auto condition = lookup(info->second->condition);
                for (const auto& [target, taken] : {std::pair{info->second->terminator.trueBlock, Lattice::True}, std::pair{info->second->terminator.falseBlock, Lattice::False}}) {
                    const auto successor = m_byId.find(target);
                    if (successor == m_byId.end()) {
                        for (const IrBlock* any : block->Successors()) follow(block, any, changed);
                    } else if (condition == Lattice::Over || condition == taken || m_loopMerges.contains(target)) {
                        follow(block, successor->second, changed);
                    }
                }
            }
        }
        return &m_feasible.emplace(key, std::move(executable)).first->second;
    }

    static std::optional<IrOpcode> UndefinedOpcode(IrType type) {
        switch (type) {
            case IrType::U8: return IrOpcode::UndefU8;
            case IrType::U16: return IrOpcode::UndefU16;
            case IrType::U32: return IrOpcode::UndefU32;
            case IrType::U64: return IrOpcode::UndefU64;
            default: return std::nullopt;
        }
    }

    IrValue* Undefined(IrOpcode opcode, IrType type) {
        if (const auto found = m_undefined.find(opcode); found != m_undefined.end()) return found->second;
        IrBlock* entry = m_program.BlockOrder().front();
        IrValue& undefined = m_program.CreateValue(opcode, type);
        auto& instructions = entry->Instructions();
        const auto position = std::ranges::find_if(instructions, [](const IrValue* instruction) { return !instruction->IsPhi(); });
        if (position == instructions.end()) entry->AppendInstruction(&undefined);
        else entry->InsertInstructionBefore(*position, &undefined);
        m_undefined.emplace(opcode, &undefined);
        return &undefined;
    }

    std::uint32_t IndexOf(const IrBlock* block) const {
        if (block == nullptr) return None;
        const auto bid = block->Id();
        if (bid < m_indexBlocks.size() && m_indexBlocks[bid] == block) return m_indexDense[bid];
        const auto found = m_indexOverflow.find(block);
        return found != m_indexOverflow.end() ? found->second : None;
    }

    void BuildReversePostOrder(IrBlock& entry, std::size_t initialDenseCap) {
        std::vector<IrBlock*> postOrder;
        postOrder.reserve(std::max<std::size_t>(initialDenseCap, 16u));
        std::vector<const IrBlock*> seenDense(initialDenseCap, nullptr);
        std::unordered_set<const IrBlock*> seenOverflow;
        const auto markVisited = [&](const IrBlock* b) -> bool {
            const auto bid = b->Id();
            if (bid < DenseIdLimit) {
                if (bid >= seenDense.size()) seenDense.resize(static_cast<std::size_t>(bid) + 1u, nullptr);
                if (seenDense[bid] == nullptr) {
                    seenDense[bid] = b;
                    return true;
                }
                if (seenDense[bid] == b) return false;
            }
            return seenOverflow.insert(b).second;
        };
        std::vector<std::pair<IrBlock*, std::size_t>> stack;
        stack.reserve(std::max<std::size_t>(initialDenseCap, 16u));
        stack.emplace_back(&entry, 0u);
        markVisited(&entry);
        while (!stack.empty()) {
            auto& [block, next] = stack.back();
            const auto& succs = block->Successors();
            if (next < succs.size()) {
                IrBlock* successor = succs[next++];
                if (markVisited(successor)) stack.emplace_back(successor, 0u);
                continue;
            }
            postOrder.push_back(block);
            stack.pop_back();
        }
        const std::size_t n = postOrder.size();
        m_nodes.resize(n);
        std::uint32_t maxReachableId = 0u;
        bool anyDense = false;
        for (std::size_t pos = 0; pos < n; ++pos) {
            IrBlock* b = postOrder[n - 1u - pos];
            m_nodes[pos].block = b;
            const auto bid = b->Id();
            if (bid < DenseIdLimit) {
                anyDense = true;
                if (bid > maxReachableId) maxReachableId = bid;
            }
        }
        if (anyDense) {
            m_indexBlocks.assign(static_cast<std::size_t>(maxReachableId) + 1u, nullptr);
            m_indexDense.assign(static_cast<std::size_t>(maxReachableId) + 1u, None);
        }
        for (std::size_t pos = 0; pos < n; ++pos) {
            const IrBlock* b = m_nodes[pos].block;
            const auto bid = b->Id();
            if (bid < m_indexBlocks.size() && m_indexBlocks[bid] == nullptr) {
                m_indexBlocks[bid] = b;
                m_indexDense[bid] = static_cast<std::uint32_t>(pos);
            } else {
                m_indexOverflow.emplace(b, static_cast<std::uint32_t>(pos));
            }
        }
    }

    void BuildGraphArrays() {
        const std::size_t n = m_nodes.size();
        std::size_t totalPreds = 0;
        std::size_t totalSuccs = 0;
        for (std::size_t pos = 0; pos < n; ++pos) {
            totalPreds += m_nodes[pos].block->Predecessors().size();
            totalSuccs += m_nodes[pos].block->Successors().size();
        }
        m_preds.reserve(totalPreds);
        m_succs.reserve(totalSuccs);
        for (std::size_t pos = 0; pos < n; ++pos) {
            BlockNode& node = m_nodes[pos];
            node.predBegin = static_cast<std::uint32_t>(m_preds.size());
            for (const IrBlock* pred : node.block->Predecessors()) {
                const std::uint32_t idx = IndexOf(pred);
                if (idx != None) m_preds.push_back(idx);
            }
            node.predEnd = static_cast<std::uint32_t>(m_preds.size());
            node.succBegin = static_cast<std::uint32_t>(m_succs.size());
            for (const IrBlock* succ : node.block->Successors()) {
                const std::uint32_t idx = IndexOf(succ);
                if (idx != None) m_succs.push_back(idx);
            }
            node.succEnd = static_cast<std::uint32_t>(m_succs.size());
        }
    }

    void ComputeDominators() {
        const std::size_t n = m_nodes.size();
        m_nodes[0].dominator = 0u;
        const auto intersect = [&](std::uint32_t left, std::uint32_t right) {
            while (left != right) {
                while (left > right) left = m_nodes[left].dominator;
                while (right > left) right = m_nodes[right].dominator;
            }
            return left;
        };
        for (bool changed = true; changed;) {
            changed = false;
            for (std::size_t position = 1; position < n; ++position) {
                std::uint32_t candidate = None;
                const std::uint32_t end = m_nodes[position].predEnd;
                for (std::uint32_t e = m_nodes[position].predBegin; e < end; ++e) {
                    const std::uint32_t predIdx = m_preds[e];
                    if (m_nodes[predIdx].dominator == None) continue;
                    candidate = candidate == None ? predIdx : intersect(candidate, predIdx);
                }
                if (candidate != m_nodes[position].dominator) {
                    m_nodes[position].dominator = candidate;
                    changed = true;
                }
            }
        }
        std::vector<std::uint32_t> childHead(n, None);
        std::vector<std::uint32_t> childNext(n, None);
        for (std::size_t position = n; position-- > 1u;) {
            const std::uint32_t dom = m_nodes[position].dominator;
            if (dom != None) {
                childNext[position] = childHead[dom];
                childHead[dom] = static_cast<std::uint32_t>(position);
            }
        }

        m_domOrder.clear();
        m_domOrder.reserve(n);
        std::uint32_t clock = 0u;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> stack;
        stack.reserve(n);
        m_nodes[0].enter = clock++;
        m_nodes[0].domStart = 0u;
        m_domOrder.push_back(0u);
        stack.emplace_back(0u, childHead[0]);
        while (!stack.empty()) {
            auto& [block, nextChild] = stack.back();
            if (nextChild != None) {
                const std::uint32_t child = nextChild;
                nextChild = childNext[child];
                m_nodes[child].enter = clock++;
                m_nodes[child].domStart = static_cast<std::uint32_t>(m_domOrder.size());
                m_domOrder.push_back(child);
                stack.emplace_back(child, childHead[child]);
                continue;
            }
            m_nodes[block].leave = clock++;
            m_nodes[block].domEnd = static_cast<std::uint32_t>(m_domOrder.size());
            stack.pop_back();
        }
    }

    bool Dominates(std::uint32_t dominator, std::uint32_t block) const {
        return m_nodes[dominator].enter <= m_nodes[block].enter && m_nodes[block].leave <= m_nodes[dominator].leave;
    }

    const std::uint64_t* ReachableAvoiding(std::uint32_t from, std::uint32_t barrier) {
        const std::uint64_t key = (static_cast<std::uint64_t>(from) << 32u) | static_cast<std::uint64_t>(barrier);
        if (m_reachSmall.size() < 16u && m_reachOffsets.empty()) {
            for (const auto& [k, off] : m_reachSmall) {
                if (k == key) return m_reachBits.data() + off;
            }
        } else if (!m_reachOffsets.empty()) {
            if (const auto found = m_reachOffsets.find(key); found != m_reachOffsets.end()) return m_reachBits.data() + found->second;
        }
        const std::size_t base = m_reachBits.size();
        m_reachBits.resize(base + m_reachWords, 0u);
        m_reachPending.clear();
        m_reachPending.push_back(from);
        while (!m_reachPending.empty()) {
            const std::uint32_t current = m_reachPending.back();
            m_reachPending.pop_back();
            const std::uint32_t end = m_nodes[current].succEnd;
            for (std::uint32_t e = m_nodes[current].succBegin; e < end; ++e) {
                const std::uint32_t succ = m_succs[e];
                if (succ == barrier || succ == from) continue;
                std::uint64_t& word = m_reachBits[base + (succ >> 6u)];
                const std::uint64_t mask = std::uint64_t{1} << (succ & 63u);
                if ((word & mask) != 0u) continue;
                word |= mask;
                m_reachPending.push_back(succ);
            }
        }
        if (m_reachOffsets.empty()) {
            if (m_reachSmall.size() < 15u) {
                m_reachSmall.emplace_back(key, base);
            } else {
                for (const auto& [k, off] : m_reachSmall) m_reachOffsets.emplace(k, off);
                m_reachSmall.clear();
                m_reachOffsets.emplace(key, base);
            }
        } else {
            m_reachOffsets.emplace(key, base);
        }
        return m_reachBits.data() + base;
    }

    bool CollectFacts(std::uint32_t maxBlockDenseId, bool hasBlockDense) {
        const std::size_t n = m_nodes.size();
        m_facts.resize(n);
        const auto& programOrder = m_program.BlockOrder();
        const auto& info = m_program.Metadata().blockInfo;
        std::uint32_t maxInfoDenseId = maxBlockDenseId;
        bool hasInfoDense = hasBlockDense;
        for (std::size_t index = 0; index < info.size(); ++index) {
            if (info[index].id < DenseIdLimit) {
                hasInfoDense = true;
                if (info[index].id > maxInfoDenseId) maxInfoDenseId = info[index].id;
            }
        }
        std::vector<IrBlock*> byIdDense(hasInfoDense ? static_cast<std::size_t>(maxInfoDenseId) + 1u : 0u, nullptr);
        std::unordered_map<std::uint32_t, IrBlock*> byIdOverflow;
        for (std::size_t index = 0; index < programOrder.size(); ++index) {
            if (info[index].terminator.loopHeader) m_loopMerges.insert(info[index].terminator.mergeBlock);
            const auto iid = info[index].id;
            if (iid < byIdDense.size()) {
                if (byIdDense[iid] == nullptr) byIdDense[iid] = programOrder[index];
            } else {
                byIdOverflow.emplace(iid, programOrder[index]);
            }
        }
        const auto findById = [&](std::uint32_t iid) -> IrBlock* {
            if (iid < byIdDense.size()) return byIdDense[iid];
            const auto found = byIdOverflow.find(iid);
            return found != byIdOverflow.end() ? found->second : nullptr;
        };
        bool anyFact = false;
        for (std::size_t index = 0; index < programOrder.size(); ++index) {
            const auto& terminator = info[index].terminator;
            if (terminator.kind != TerminatorKind::ConditionalBranch || terminator.loopHeader || info[index].condition == nullptr || terminator.trueBlock == terminator.falseBlock) continue;
            const IrValue* condition = info[index].condition->Resolve();
            if (!condition->IsPhi() || condition->Type() != IrType::Bool) continue;
            for (const auto& [target, value] : {std::pair{terminator.trueBlock, true}, std::pair{terminator.falseBlock, false}}) {
                IrBlock* block = findById(target);
                if (block == nullptr || m_loopMerges.contains(target) || block->Predecessors().size() != 1u || block->Predecessors().front() != programOrder[index]) continue;
                const std::uint32_t edge = IndexOf(block);
                if (edge == None) continue;
                anyFact = true;
                const std::uint32_t end = m_nodes[edge].domEnd;
                for (std::uint32_t d = m_nodes[edge].domStart; d < end; ++d) {
                    m_facts[m_domOrder[d]].push_back(Fact{condition, value});
                }
            }
        }
        return anyFact;
    }

    void BuildFactSets() {
        const std::size_t n = m_nodes.size();
        std::vector<const std::vector<Fact>*> smallSets;
        std::unordered_map<const std::vector<Fact>*, std::uint32_t, FactVecHash, FactVecEqual> factSets;
        for (std::size_t pos = 0; pos < n; ++pos) {
            if (m_facts[pos].empty()) continue;
            const std::vector<Fact>* ptr = &m_facts[pos];
            if (factSets.empty()) {
                std::uint32_t foundId = None;
                for (std::size_t i = 0; i < smallSets.size(); ++i) {
                    if (FactsEqual(*smallSets[i], *ptr)) {
                        foundId = static_cast<std::uint32_t>(i);
                        break;
                    }
                }
                if (foundId != None) {
                    m_nodes[pos].factSet = foundId;
                    continue;
                }
                if (smallSets.size() < 16u) {
                    m_nodes[pos].factSet = static_cast<std::uint32_t>(smallSets.size());
                    smallSets.push_back(ptr);
                    continue;
                }
                factSets.reserve(n);
                for (std::size_t i = 0; i < smallSets.size(); ++i) factSets.emplace(smallSets[i], static_cast<std::uint32_t>(i));
                smallSets.clear();
            }
            const auto [it, inserted] = factSets.try_emplace(ptr, static_cast<std::uint32_t>(factSets.size()));
            m_nodes[pos].factSet = it->second;
        }
    }

    IrValue* Reuse(const Memo& memo, ReliedSet& relied, IrValue* pending) {
        if (!memo.done) return pending;
        if (memo.reliedCount != 0u) relied.Merge(m_reliedArena.data() + memo.reliedBegin, memo.reliedCount);
        return memo.result;
    }

    std::size_t CommitRelied(const ReliedSet& own, ReliedSet& relied) {
        if (own.items.empty()) return 0u;
        const std::size_t begin = m_reliedArena.size();
        m_reliedArena.insert(m_reliedArena.end(), own.items.begin(), own.items.end());
        relied.Merge(own.items.data(), static_cast<std::uint32_t>(own.items.size()));
        return begin;
    }

    IrValue* Refined(IrValue* value, std::uint32_t use, const std::vector<Fact>& facts, std::size_t factSet) {
        ReliedSet relied;
        IrValue* refined = RefineValue(value, facts, factSet, relied, 0u);
        if (refined == nullptr || refined == value) return nullptr;
        refined = refined->Resolve();
        if (refined->Type() != value->Type()) return nullptr;
        if (!refined->HasImmediate() && refined->Parent() != nullptr) {
            const std::uint32_t defined = IndexOf(refined->Parent());
            if (defined == None || defined == use || !Dominates(defined, use)) return nullptr;
            relied.Insert(defined);
        }
        const std::uint32_t junction = IndexOf(value->Parent());
        if (junction == None) return nullptr;
        const std::size_t wordIdx = use >> 6u;
        const std::uint64_t bitMask = std::uint64_t{1} << (use & 63u);
        for (const std::uint32_t block : relied.items) {
            if (block != junction) {
                const std::uint64_t* reached = ReachableAvoiding(block, junction);
                if ((reached[wordIdx] & bitMask) != 0u) return nullptr;
            }
        }
        return refined;
    }

    IrValue* RefineValue(IrValue* value, const std::vector<Fact>& facts, std::size_t factSet, ReliedSet& relied, std::size_t depth) {
        value = value->Resolve();
        if (!value->IsPhi() || depth > MaxRefinementDepth) return value;
        const auto [it, inserted] = m_refined.try_emplace(RefinedKey{factSet, value}, m_memos.size());
        const std::size_t memoIdx = it->second;
        if (!inserted) return Reuse(m_memos[memoIdx], relied, value);
        m_memos.emplace_back();

        IrValue* result = value;
        ReliedSet own;
        if (const std::uint32_t block = IndexOf(value->Parent()); block != None) {
            ReliedSet attempt;
            for (const auto& fact : facts) {
                if (fact.condition == value || fact.condition->Parent() != value->Parent()) continue;
                attempt.Clear();
                if (IrValue* restricted = Restrict(*value, *fact.condition, fact.value, facts, factSet, attempt, depth + 1u)) {
                    attempt.Insert(block);
                    result = RefineValue(restricted, facts, factSet, attempt, depth + 1u);
                    own = std::move(attempt);
                    break;
                }
            }
        }
        const std::size_t reliedBegin = CommitRelied(own, relied);
        m_memos[memoIdx] = Memo{result, reliedBegin, static_cast<std::uint32_t>(own.items.size()), true};
        return result;
    }

    IrValue* Restrict(const IrValue& phi, const IrValue& guardPhi, bool expected, const std::vector<Fact>& facts, std::size_t factSet, ReliedSet& relied, std::size_t depth) {
        if (depth > MaxRefinementDepth) return nullptr;
        const auto [it, inserted] = m_restricted.try_emplace(RestrictedKey{factSet, &phi, &guardPhi, expected}, m_memos.size());
        const std::size_t memoIdx = it->second;
        if (!inserted) return Reuse(m_memos[memoIdx], relied, nullptr);
        m_memos.emplace_back();

        ReliedSet own;
        IrValue* single = RestrictArms(phi, guardPhi, expected, facts, factSet, own, depth);
        std::size_t reliedBegin = 0;
        std::uint32_t reliedCount = 0;
        if (single != nullptr && !own.items.empty()) {
            reliedBegin = CommitRelied(own, relied);
            reliedCount = static_cast<std::uint32_t>(own.items.size());
        }
        m_memos[memoIdx] = Memo{single, reliedBegin, reliedCount, true};
        return single;
    }

    IrValue* RestrictArms(const IrValue& phi, const IrValue& guardPhi, bool expected, const std::vector<Fact>& facts, std::size_t factSet, ReliedSet& relied, std::size_t depth) {
        IrValue* single = nullptr;
        const std::size_t argCount = phi.ArgumentCount();
        for (std::size_t index = 0; index < argCount; ++index) {
            const IrBlock* predecessor = phi.PhiBlock(index);
            IrValue* guard = PhiIncoming(guardPhi, predecessor, index);
            if (guard == nullptr) return nullptr;
            guard = guard->Resolve();
            IrValue* arm = phi.Argument(index)->Resolve();
            IrValue* kept = nullptr;
            if (guard->HasImmediate()) {
                if (guard->ImmediateBool() != expected) continue;
                kept = RefineValue(arm, facts, factSet, relied, depth + 1u);
            } else if (guard->IsPhi() && arm->IsPhi() && guard->Parent() == arm->Parent()) {
                const std::uint32_t block = IndexOf(arm->Parent());
                if (block == None) return nullptr;
                kept = Restrict(*arm, *guard, expected, facts, factSet, relied, depth + 1u);
                if (kept == nullptr) return nullptr;
                kept = kept->Resolve();
                if (!kept->HasImmediate() && kept->Parent() != nullptr) {
                    const std::uint32_t defined = IndexOf(kept->Parent());
                    if (defined == None || defined == block || !Dominates(defined, block)) return nullptr;
                }
                relied.Insert(block);
            } else {
                kept = RefineValue(arm, facts, factSet, relied, depth + 1u);
            }
            if (kept == nullptr) return nullptr;
            kept = kept->Resolve();
            if (single == nullptr) {
                single = kept;
            } else if (single != kept) {
                return nullptr;
            }
        }
        return single;
    }

    IrProgram& m_program;
    std::vector<BlockNode> m_nodes;
    std::vector<const IrBlock*> m_indexBlocks;
    std::vector<std::uint32_t> m_indexDense;
    std::unordered_map<const IrBlock*, std::uint32_t> m_indexOverflow;
    std::vector<std::uint32_t> m_preds;
    std::vector<std::uint32_t> m_succs;
    std::vector<std::uint32_t> m_domOrder;
    std::vector<std::vector<Fact>> m_facts;
    std::size_t m_reachWords = 0;
    std::vector<std::pair<std::uint64_t, std::size_t>> m_reachSmall;
    std::unordered_map<std::uint64_t, std::size_t> m_reachOffsets;
    std::vector<std::uint64_t> m_reachBits;
    std::vector<std::uint32_t> m_reachPending;
    std::vector<Memo> m_memos;
    std::vector<std::uint32_t> m_reliedArena;
    std::unordered_map<RefinedKey, std::size_t, RefinedKeyHash> m_refined;
    std::unordered_map<RestrictedKey, std::size_t, RestrictedKeyHash> m_restricted;
    std::map<std::pair<std::uint32_t, const IrBlock*>, std::vector<bool>> m_feasible;
    std::size_t m_feasibilityWork = std::size_t{1} << 20u;
    std::map<std::pair<const IrValue*, std::vector<bool>>, IrValue*> m_restrictedPhis;
    std::unordered_map<const IrBlock*, const BlockInfo*> m_info;
    std::unordered_map<std::uint32_t, IrBlock*> m_byId;
    std::set<std::uint32_t> m_loopMerges;
    std::map<IrOpcode, IrValue*> m_undefined;
};

}

GotoPhiRefinementStats GotoPhiRefiner::Refine(IrProgram& program) const {
    GotoPhiRefinementStats stats;
    Refinement refinement(program);
    if (refinement.Init()) {
        for (std::size_t round = 0; round < MaxRefinementRounds; ++round) {
            const std::uint32_t replaced = refinement.RunRound(round > 0u);
            if (replaced == 0u) break;
            stats.replacedOperands += replaced;
        }
    }
    stats.replacedOperands += refinement.RestrictDescriptors();
    return stats;
}

}
