#include "Optimization/ReadLaneEliminator.hpp"
#include <algorithm>
#include <list>
#include <map>
#include <set>
#include <queue>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ShaderRecompiler {
namespace {

struct ChainResult {
    IrValue* value = nullptr;
    IrValue* write = nullptr;
    IrValue* scalar = nullptr;
    bool cycle = false;
};

ChainResult searchChain(IrValue* value, std::uint32_t lane, std::uint32_t waveSize);

bool isImmediateU32(const IrValue& value) {
    return value.HasImmediate() && value.Type() == IrType::U32;
}

struct WindowLane {
    IrValue* value = nullptr;
    bool known = false;
};

struct LaneState {
    enum class Kind : std::uint8_t { Unreached, Known, Unknown };
    Kind kind = Kind::Unreached;
    IrValue* value = nullptr;

    bool operator==(const LaneState& other) const {
        return kind == other.kind && (kind != Kind::Known || value->Resolve() == other.value->Resolve());
    }
};

LaneState meetLanes(const LaneState& left, const LaneState& right) {
    if (left.kind == LaneState::Kind::Unreached) return right;
    if (right.kind == LaneState::Kind::Unreached) return left;
    if (left.kind == LaneState::Kind::Unknown || right.kind == LaneState::Kind::Unknown) return {LaneState::Kind::Unknown, nullptr};
    return left.value->Resolve() == right.value->Resolve() ? left : LaneState{LaneState::Kind::Unknown, nullptr};
}

struct LaneFlow {
    std::unordered_map<const IrBlock*, LaneState> exits;
    std::unordered_map<const IrValue*, LaneState> loads;
};

struct WindowFlows {
    const IrProgram* program = nullptr;
    std::unordered_map<std::uint64_t, LaneFlow> flows;
    std::unordered_set<std::uint64_t> computing;
    std::vector<std::pair<IrValue*, std::uint32_t>>* folded = nullptr;
};

thread_local WindowFlows* windowFlows = nullptr;

LaneState windowLoadLane(const IrValue* load, std::uint32_t lane, std::uint32_t waveSize);

LaneState storedLane(IrValue* value, std::uint32_t slot, std::uint32_t lane, std::uint32_t waveSize, const LaneFlow& flow) {
    for (;;) {
        value = value->Resolve();
        if (value->Opcode() == IrOpcode::WriteLane) {
            IrValue* selector = value->Argument(1)->Resolve();
            if (!isImmediateU32(*selector)) return {LaneState::Kind::Unknown, nullptr};
            if (selector->ImmediateU32() % waveSize == lane) return {LaneState::Kind::Known, value->Argument(0)};
            value = value->Argument(2);
            continue;
        }
        if (value->Opcode() != IrOpcode::LoadVectorWindow) return {LaneState::Kind::Unknown, nullptr};
        const IrValue* index = value->Argument(0)->Resolve();
        if (!isImmediateU32(*index)) return {LaneState::Kind::Unknown, nullptr};
        if (index->ImmediateU32() != slot) return windowLoadLane(value, lane, waveSize);
        const auto found = flow.loads.find(value);
        return found == flow.loads.end() ? LaneState{} : found->second;
    }
}

const LaneFlow* laneFlow(std::uint32_t slot, std::uint32_t lane, std::uint32_t waveSize) {
    auto& flows = *windowFlows;
    const auto key = (static_cast<std::uint64_t>(slot) << 32u) | lane;
    if (const auto found = flows.flows.find(key); found != flows.flows.end()) return &found->second;
    if (!flows.computing.insert(key).second) return nullptr;
    LaneFlow flow;
    const auto& blocks = flows.program->Blocks();
    constexpr int MaxPasses = 64;
    bool settled = false;
    for (int pass = 0; pass < MaxPasses && !settled; ++pass) {
        settled = true;
        for (const auto& block : blocks) {
            LaneState running{};
            if (block->Predecessors().empty()) {
                running = {LaneState::Kind::Unknown, nullptr};
            } else {
                for (const IrBlock* predecessor : block->Predecessors()) {
                    const auto exit = flow.exits.find(predecessor);
                    running = meetLanes(running, exit == flow.exits.end() ? LaneState{} : exit->second);
                }
            }
            for (IrValue* inst : block->Instructions()) {
                if (inst->Opcode() == IrOpcode::LoadVectorWindow) {
                    const IrValue* index = inst->Argument(0)->Resolve();
                    if (!isImmediateU32(*index) || index->ImmediateU32() != slot) continue;
                    auto& seen = flow.loads[inst];
                    if (!(seen == running)) {
                        seen = running;
                        settled = false;
                    }
                } else if (inst->Opcode() == IrOpcode::StoreVectorWindow) {
                    const IrValue* index = inst->Argument(0)->Resolve();
                    if (!isImmediateU32(*index) || index->ImmediateU32() != slot) continue;
                    running = storedLane(inst->Argument(1), slot, lane, waveSize, flow);
                }
            }
            auto& exit = flow.exits[block.get()];
            if (!(exit == running)) {
                exit = running;
                settled = false;
            }
        }
    }
    flows.computing.erase(key);
    if (!settled) {
        for (auto& [load, state] : flow.loads) state = {LaneState::Kind::Unknown, nullptr};
    }
    return &(flows.flows[key] = std::move(flow));
}

LaneState windowLoadLane(const IrValue* load, std::uint32_t lane, std::uint32_t waveSize) {
    const IrValue* index = load->Argument(0)->Resolve();
    if (windowFlows == nullptr || !isImmediateU32(*index) || load->Parent() == nullptr) return {LaneState::Kind::Unknown, nullptr};
    const LaneFlow* flow = laneFlow(index->ImmediateU32(), lane, waveSize);
    if (flow == nullptr) return {LaneState::Kind::Unknown, nullptr};
    const auto found = flow->loads.find(load);
    return found == flow->loads.end() ? LaneState{LaneState::Kind::Unknown, nullptr} : found->second;
}

WindowLane windowLane(IrValue* load, std::uint32_t lane, std::uint32_t waveSize) {
    const LaneState state = windowLoadLane(load, lane, waveSize);
    if (state.kind != LaneState::Kind::Known) return {};
    if (windowFlows != nullptr && windowFlows->folded != nullptr) windowFlows->folded->emplace_back(load, lane);
    return {state.value, true};
}

IrValue* laneSource(IrValue* value, std::uint32_t lane, std::uint32_t waveSize) {
    for (;;) {
        value = value->Resolve();
        if (value->Opcode() == IrOpcode::WriteLane) {
            const IrValue* selector = value->Argument(1)->Resolve();
            if (!isImmediateU32(*selector) || selector->ImmediateU32() % waveSize == lane) return nullptr;
            value = value->Argument(2);
            continue;
        }
        if (value->Opcode() != IrOpcode::LoadVectorWindow || !isImmediateU32(*value->Argument(0)->Resolve())) return nullptr;
        return value;
    }
}

IrValue& immediate(IrProgram& program, std::uint32_t value) {
    IrValue& constant = program.CreateValue(IrOpcode::Void, IrType::U32);
    constant.SetImmediateU32(value);
    return constant;
}

std::size_t guardSpilledLanes(IrProgram& program, const std::vector<std::pair<IrValue*, std::uint32_t>>& folded, std::uint32_t waveSize) {
    const auto keyOf = [](std::uint32_t slot, std::uint32_t lane) { return (static_cast<std::uint64_t>(slot) << 32u) | lane; };
    std::map<std::uint64_t, std::unordered_set<const IrValue*>> used;
    std::vector<std::uint64_t> work;
    const auto use = [&](IrValue* load, std::uint32_t lane) {
        const auto key = keyOf(load->Argument(0)->Resolve()->ImmediateU32(), lane);
        if (!used[key].insert(load).second) return false;
        work.push_back(key);
        return true;
    };
    for (const auto& [load, lane] : folded) use(load, lane);
    std::unordered_map<const IrValue*, std::set<std::uint64_t>> guarded;
    while (!work.empty()) {
        const auto key = work.back();
        work.pop_back();
        const auto slot = static_cast<std::uint32_t>(key >> 32u);
        const auto lane = static_cast<std::uint32_t>(key);
        const auto& usedLoads = used[key];
        std::unordered_map<const IrBlock*, bool> liveIn;
        for (bool changed = true; changed;) {
            changed = false;
            for (auto block = program.Blocks().rbegin(); block != program.Blocks().rend(); ++block) {
                bool live = false;
                for (const IrBlock* successor : (*block)->Successors()) live = live || liveIn[successor];
                for (auto inst = (*block)->Instructions().rbegin(); inst != (*block)->Instructions().rend(); ++inst) {
                    IrValue* value = *inst;
                    if (value->Opcode() == IrOpcode::LoadVectorWindow) {
                        live = live || usedLoads.contains(value);
                        continue;
                    }
                    if (value->Opcode() != IrOpcode::StoreVectorWindow) continue;
                    const IrValue* index = value->Argument(0)->Resolve();
                    if (!isImmediateU32(*index)) {
                        if (live) guarded[value].insert(key);
                        continue;
                    }
                    if (index->ImmediateU32() != slot) continue;
                    if (live) {
                        if (IrValue* source = laneSource(value->Argument(1), lane, waveSize); source != nullptr && use(source, lane)) changed = true;
                    }
                    live = false;
                }
                if (const auto found = liveIn.find(block->get()); found == liveIn.end() || found->second != live) {
                    changed = changed || live || found != liveIn.end();
                    liveIn[block->get()] = live;
                }
            }
        }
    }
    std::size_t guards = 0;
    for (const auto& block : program.Blocks()) {
        for (IrValue* store : std::vector<IrValue*>(block->Instructions().begin(), block->Instructions().end())) {
            const auto found = guarded.find(store);
            if (found == guarded.end()) continue;
            IrValue& current = program.CreateValue(IrOpcode::LoadVectorWindow, IrType::U32);
            current.AddArgument(store->Argument(0));
            block->InsertInstructionBefore(store, &current);
            for (const auto key : found->second) {
                IrValue& guard = program.CreateValue(IrOpcode::WindowLaneGuard, IrType::Void);
                for (IrValue* argument : {store->Argument(0), store->Argument(1), &current, &immediate(program, static_cast<std::uint32_t>(key >> 32u)), &immediate(program, static_cast<std::uint32_t>(key))}) guard.AddArgument(argument);
                block->InsertInstructionBefore(store, &guard);
                ++guards;
            }
        }
    }
    if (guards != 0u) program.Info().usesFaultBuffer = true;
    return guards;
}

ChainResult searchChain(IrValue* value, std::uint32_t lane, std::uint32_t waveSize) {
    for (;;) {
        value = value->Resolve();
        if (value->Opcode() == IrOpcode::LoadVectorWindow) {
            const WindowLane found = windowLane(value, lane, waveSize);
            if (found.known && found.value != nullptr) {
                return ChainResult {value, value, found.value};
            }
            return ChainResult {value, nullptr, nullptr, found.known};
        }
        if (value->Opcode() != IrOpcode::WriteLane) {
            return ChainResult {value, nullptr};
        }
        IrValue* selector = value->Argument(1)->Resolve();
        if (!isImmediateU32(*selector)) {
            return ChainResult {value, nullptr};
        }
        if (selector->ImmediateU32() % waveSize == lane) {
            return ChainResult {value, value, value->Argument(0)};
        }
        value = value->Argument(2);
    }
}

bool isPossibleToEliminate(IrValue* source, std::uint32_t lane, std::uint32_t waveSize) {
    std::queue<IrValue*> queue;
    std::unordered_set<IrValue*> visited;
    queue.push(source);

    while (!queue.empty()) {
        const ChainResult chain = searchChain(queue.front(), lane, waveSize);
        queue.pop();
        if (chain.write != nullptr) {
            continue;
        }
        IrValue* inst = chain.value;
        if (!inst->IsPhi() || inst->ArgumentCount() == 0u) {
            return false;
        }
        if (!visited.insert(inst).second) {
            continue;
        }
        for (std::size_t index = inst->ArgumentCount(); index-- > 0;) {
            queue.push(inst->Argument(index));
        }
    }
    return true;
}

using PhiMap = std::unordered_map<IrValue*, IrValue*>;

IrValue* getRealValue(IrProgram& program, PhiMap& phiMap, IrValue* source, std::uint32_t lane, std::uint32_t waveSize) {
    const ChainResult chain = searchChain(source, lane, waveSize);
    if (chain.write != nullptr) {
        return chain.scalar;
    }

    IrValue* inst = chain.value;
    if (!inst->IsPhi()) {
        throw std::runtime_error("ReadLaneEliminator::Eliminate reached a non-phi value while rewriting a lane chain");
    }
    const auto [entry, isNew] = phiMap.try_emplace(inst);
    if (!isNew) {
        return entry->second;
    }

    IrBlock* block = inst->Parent();
    IrValue& phi = program.CreateValue(IrOpcode::Phi, IrType::U32);
    block->InsertInstructionBefore(inst, &phi);
    entry->second = &phi;

    std::vector<IrValue*> arguments;
    arguments.reserve(inst->ArgumentCount());
    for (std::size_t index = 0; index < inst->ArgumentCount(); index++) {
        arguments.push_back(getRealValue(program, phiMap, inst->Argument(index), lane, waveSize));
    }
    IrValue* first = arguments.front()->Resolve();
    if (std::ranges::all_of(arguments, [first](IrValue* argument) { return argument->Resolve() == first; })) {
        phi.ReplaceUsesWith(first, true);
    } else {
        for (std::size_t index = 0; index < arguments.size(); index++) {
            phi.AddPhiOperand(inst->PhiBlock(index), arguments[index]);
        }
    }
    return &phi;
}

struct LaneValues {
    std::unordered_set<IrValue*> values;
    std::unordered_set<IrValue*> visited;
    bool failed = false;
};

// Spilled SGPRs written with v_writelane inside divergent control flow reach their v_readlane through
// per-lane exec selects and loop phis. Lane `lane` of such a vector can only hold what some WriteLane
// stored to that lane, so the read is collected as the set of those stored values; operands that
// enter through a phi without any lane write (the spill slot's initial contents) are never read back.
// A stored value computed from the read itself (a spilled loop counter) is not a fixed value.
// A scalar phi whose operands are all `read` itself or members of `candidates` adds nothing new.
void collectLaneValues(IrValue* value, std::uint32_t lane, std::uint32_t waveSize, bool throughPhi, LaneValues& out) {
    if (out.failed) return;
    value = value->Resolve();
    if (!out.visited.insert(value).second) return;
    if (out.visited.size() > 4096u) {
        out.failed = true;
        return;
    }
    switch (value->Opcode()) {
    case IrOpcode::WriteLane: {
        IrValue* selector = value->Argument(1)->Resolve();
        if (!isImmediateU32(*selector)) {
            out.failed = true;
            return;
        }
        if (selector->ImmediateU32() % waveSize == lane) {
            out.values.insert(value->Argument(0)->Resolve());
            return;
        }
        collectLaneValues(value->Argument(2), lane, waveSize, throughPhi, out);
        return;
    }
    case IrOpcode::SelectU32:
        collectLaneValues(value->Argument(1), lane, waveSize, throughPhi, out);
        collectLaneValues(value->Argument(2), lane, waveSize, throughPhi, out);
        return;
    default:
        if (value->IsPhi()) {
            for (std::size_t index = 0; index < value->ArgumentCount(); index++) collectLaneValues(value->Argument(index), lane, waveSize, true, out);
            return;
        }
        if (!throughPhi) out.failed = true;
        return;
    }
}

bool dependsOn(IrValue* value, IrValue* target) {
    std::vector<IrValue*> pending{value};
    std::unordered_set<IrValue*> visited;
    while (!pending.empty()) {
        IrValue* current = pending.back()->Resolve();
        pending.pop_back();
        if (current == target) return true;
        if (!visited.insert(current).second || visited.size() > 65536u) continue;
        for (std::size_t index = 0; index < current->ArgumentCount(); index++) pending.push_back(current->Argument(index));
    }
    return false;
}

IrValue* uniqueLaneValue(IrValue* read, std::unordered_set<IrValue*> candidates) {
    std::unordered_set<IrValue*> expanded;
    for (bool changed = true; changed;) {
        changed = false;
        for (IrValue* candidate : std::vector<IrValue*>(candidates.begin(), candidates.end())) {
            if (!candidate->IsPhi() || !expanded.insert(candidate).second) continue;
            std::vector<IrValue*> operands;
            bool closed = true;
            for (std::size_t index = 0; index < candidate->ArgumentCount(); index++) {
                IrValue* operand = candidate->Argument(index)->Resolve();
                if (operand == read || operand == candidate || expanded.contains(operand)) continue;
                operands.push_back(operand);
            }
            if (operands.empty()) closed = false;
            if (!closed) continue;
            candidates.erase(candidate);
            for (IrValue* operand : operands) candidates.insert(operand);
            changed = true;
        }
    }
    candidates.erase(read);
    return candidates.size() == 1u ? *candidates.begin() : nullptr;
}

bool dominates(IrProgram& program, const IrBlock* dominator, const IrBlock* block) {
    if (dominator == nullptr || dominator == block) return true;
    if (program.BlockOrder().empty()) return true;
    IrBlock* entry = program.BlockOrder().front();
    if (entry == dominator) return true;
    std::vector<IrBlock*> pending{entry};
    std::unordered_set<const IrBlock*> visited{entry, dominator};
    while (!pending.empty()) {
        IrBlock* current = pending.back();
        pending.pop_back();
        if (current == block) return false;
        for (IrBlock* successor : current->Successors()) {
            if (visited.insert(successor).second) pending.push_back(successor);
        }
    }
    return true;
}

class LaneValueAtBlocks {
public:
    LaneValueAtBlocks(IrProgram& program, IrValue* value) : program(program), value(value) {}

    IrValue* At(IrBlock* block, IrValue* before = nullptr) {
        bool available = false;
        if (value->Parent() == block) {
            if (before == nullptr) {
                available = true;
            } else {
                for (const IrValue* instruction : block->Instructions()) {
                    if (instruction == before) break;
                    if (instruction == value) { available = true; break; }
                }
            }
        } else {
            available = dominates(program, value->Parent(), block);
        }
        if (available) return value;
        if (const auto found = values.find(block); found != values.end()) return found->second;
        if (block->Predecessors().empty()) return values[block] = Undefined();
        IrValue& phi = program.CreateValue(IrOpcode::Phi, IrType::U32);
        const auto firstNonPhi = std::ranges::find_if(block->Instructions(), [](const IrValue* instruction) { return !instruction->IsPhi(); });
        if (firstNonPhi == block->Instructions().end()) block->AppendInstruction(&phi);
        else block->InsertInstructionBefore(*firstNonPhi, &phi);
        values[block] = &phi;
        const std::vector<IrBlock*> predecessors = block->Predecessors();
        for (IrBlock* predecessor : predecessors) phi.AddPhiOperand(predecessor, At(predecessor));
        return &phi;
    }

private:
    IrValue* Undefined() {
        if (undefined != nullptr) return undefined;
        IrBlock* entry = program.BlockOrder().front();
        undefined = &program.CreateValue(IrOpcode::UndefU32, IrType::U32);
        auto& instructions = entry->Instructions();
        const auto position = std::ranges::find_if(instructions, [](const IrValue* instruction) { return !instruction->IsPhi(); });
        if (position == instructions.end()) entry->AppendInstruction(undefined);
        else entry->InsertInstructionBefore(*position, undefined);
        return undefined;
    }

    IrProgram& program;
    IrValue* value;
    IrValue* undefined = nullptr;
    std::unordered_map<const IrBlock*, IrValue*> values;
};

}



namespace {

struct ElectionMatch {
    bool matched = false;
    IrValue* maskLo = nullptr;
    IrValue* maskHi = nullptr;
};

bool isNonzeroTestOf(IrValue* condition, IrValue* mask) {
    condition = condition->Resolve();
    if (condition->Opcode() != IrOpcode::INotEqual32 && condition->Opcode() != IrOpcode::IEqual32) return false;
    IrValue* left = condition->Argument(0)->Resolve();
    IrValue* right = condition->Argument(1)->Resolve();
    const auto zero = [](IrValue* value) { return value->HasImmediate() && value->Type() == IrType::U32 && value->ImmediateU32() == 0u; };
    if (condition->Opcode() == IrOpcode::IEqual32) return false;
    return (left == mask && zero(right)) || (right == mask && zero(left));
}

IrValue* findLsbOf(IrValue* value, IrValue*& mask) {
    value = value->Resolve();
    if (value->Opcode() != IrOpcode::FindILsb32) return nullptr;
    mask = value->Argument(0)->Resolve();
    return value;
}

ElectionMatch matchElection(IrValue* selector) {
    ElectionMatch result;
    selector = selector->Resolve();
    if (selector->Opcode() != IrOpcode::SelectU32 || selector->ArgumentCount() != 3u) return result;
    IrValue* maskLo = nullptr;
    if (findLsbOf(selector->Argument(1), maskLo) == nullptr) return result;
    if (!isNonzeroTestOf(selector->Argument(0)->Resolve(), maskLo)) return result;
    IrValue* fallback = selector->Argument(2)->Resolve();
    result.maskLo = maskLo;
    if (fallback->HasImmediate() && fallback->Type() == IrType::U32 && fallback->ImmediateU32() == 0xffffffffu) {
        result.matched = true;
        return result;
    }
    if (fallback->Opcode() == IrOpcode::SelectU32 && fallback->ArgumentCount() == 3u) {
        IrValue* hiBranch = fallback->Argument(1)->Resolve();
        IrValue* maskHi = nullptr;
        if (hiBranch->Opcode() == IrOpcode::IAdd32) {
            IrValue* addLeft = hiBranch->Argument(0)->Resolve();
            IrValue* addRight = hiBranch->Argument(1)->Resolve();
            IrValue* lsb = nullptr;
            IrValue* offset = nullptr;
            if (findLsbOf(addLeft, maskHi) != nullptr) {
                lsb = addLeft;
                offset = addRight;
            } else if (findLsbOf(addRight, maskHi) != nullptr) {
                lsb = addRight;
                offset = addLeft;
            }
            if (lsb != nullptr && offset != nullptr && offset->HasImmediate() && offset->Type() == IrType::U32 && offset->ImmediateU32() == 32u
                && isNonzeroTestOf(fallback->Argument(0)->Resolve(), maskHi) && fallback->Argument(2)->Resolve()->HasImmediate()
                && fallback->Argument(2)->Resolve()->ImmediateU32() == 0xffffffffu) {
                result.maskHi = maskHi;
                result.matched = true;
                return result;
            }
        }
        return result;
    }
    return result;
}

bool singleBallotMask(IrValue* value, IrValue*& ballot) {
    std::vector<IrValue*> pending{value};
    std::unordered_set<IrValue*> visited;
    ballot = nullptr;
    while (!pending.empty()) {
        IrValue* current = pending.back()->Resolve();
        pending.pop_back();
        if (!visited.insert(current).second) continue;
        if (visited.size() > 256u) return false;
        switch (current->Opcode()) {
        case IrOpcode::Ballot:
            if (ballot != nullptr && ballot != current) return false;
            ballot = current;
            continue;
        case IrOpcode::WqmU64:
        case IrOpcode::CompositeExtractU32x4:
        case IrOpcode::CompositeExtractU64:
        case IrOpcode::CompositeConstructU64:
            for (std::size_t index = 0; index < current->ArgumentCount(); index++) {
                IrValue* argument = current->Argument(index)->Resolve();
                if (!argument->HasImmediate()) pending.push_back(argument);
            }
            continue;
        default:
            if (current->IsPhi()) {
                for (std::size_t index = 0; index < current->ArgumentCount(); index++) pending.push_back(current->Argument(index));
                continue;
            }
            return false;
        }
    }
    return ballot != nullptr;
}

IrValue& electionBitTest(IrProgram& program, IrBlock* block, IrValue* before, IrValue* mask, IrValue* laneBit) {
    IrValue& shifted = program.CreateValue(IrOpcode::ShiftRightLogical32, IrType::U32);
    block->InsertInstructionBefore(before, &shifted);
    shifted.AddArgument(mask);
    shifted.AddArgument(laneBit);
    IrValue& bit = program.CreateValue(IrOpcode::BitwiseAnd32, IrType::U32);
    block->InsertInstructionBefore(before, &bit);
    bit.AddArgument(&shifted);
    bit.AddArgument(&immediate(program, 1u));
    return bit;
}

IrValue& buildElectionReadFirstLane(IrProgram& program, IrBlock* block, IrValue* inst, const ElectionMatch& election, std::uint32_t waveSize) {
    IrValue& laneId = program.CreateValue(IrOpcode::LaneId, IrType::U32);
    block->InsertInstructionBefore(inst, &laneId);
    IrValue& laneBit = program.CreateValue(IrOpcode::BitwiseAnd32, IrType::U32);
    block->InsertInstructionBefore(inst, &laneBit);
    laneBit.AddArgument(&laneId);
    laneBit.AddArgument(&immediate(program, 0x1fu));
    IrValue& bitLo = electionBitTest(program, block, inst, election.maskLo, &laneBit);
    IrValue* participation = &bitLo;
    if (election.maskHi != nullptr) {
        IrValue& inLow = program.CreateValue(IrOpcode::ULessThan32, IrType::Bool);
        block->InsertInstructionBefore(inst, &inLow);
        inLow.AddArgument(&laneId);
        inLow.AddArgument(&immediate(program, 32u));
        IrValue& bitHi = electionBitTest(program, block, inst, election.maskHi, &laneBit);
        IrValue& selected = program.CreateValue(IrOpcode::SelectU32, IrType::U32);
        block->InsertInstructionBefore(inst, &selected);
        selected.AddArgument(&inLow);
        selected.AddArgument(&bitLo);
        selected.AddArgument(&bitHi);
        participation = &selected;
    }
    IrValue* maskAny = election.maskLo;
    if (election.maskHi != nullptr) {
        IrValue& either = program.CreateValue(IrOpcode::BitwiseOr32, IrType::U32);
        block->InsertInstructionBefore(inst, &either);
        either.AddArgument(election.maskLo);
        either.AddArgument(election.maskHi);
        maskAny = &either;
    }
    IrValue& maskEmpty = program.CreateValue(IrOpcode::IEqual32, IrType::Bool);
    block->InsertInstructionBefore(inst, &maskEmpty);
    maskEmpty.AddArgument(maskAny);
    maskEmpty.AddArgument(&immediate(program, 0u));
    IrValue& isLastLane = program.CreateValue(IrOpcode::IEqual32, IrType::Bool);
    block->InsertInstructionBefore(inst, &isLastLane);
    isLastLane.AddArgument(&laneId);
    isLastLane.AddArgument(&immediate(program, waveSize - 1u));
    IrValue& sentinelBit = program.CreateValue(IrOpcode::SelectU32, IrType::U32);
    block->InsertInstructionBefore(inst, &sentinelBit);
    sentinelBit.AddArgument(&isLastLane);
    sentinelBit.AddArgument(&immediate(program, 1u));
    sentinelBit.AddArgument(&immediate(program, 0u));
    IrValue& sentinelOnEmpty = program.CreateValue(IrOpcode::SelectU32, IrType::U32);
    block->InsertInstructionBefore(inst, &sentinelOnEmpty);
    sentinelOnEmpty.AddArgument(&maskEmpty);
    sentinelOnEmpty.AddArgument(&sentinelBit);
    sentinelOnEmpty.AddArgument(&immediate(program, 0u));
    IrValue& combined = program.CreateValue(IrOpcode::BitwiseOr32, IrType::U32);
    block->InsertInstructionBefore(inst, &combined);
    combined.AddArgument(participation);
    combined.AddArgument(&sentinelOnEmpty);
    IrValue& nonzero = program.CreateValue(IrOpcode::INotEqual32, IrType::Bool);
    block->InsertInstructionBefore(inst, &nonzero);
    nonzero.AddArgument(&combined);
    nonzero.AddArgument(&immediate(program, 0u));
    IrValue& rfl = program.CreateValue(IrOpcode::ReadFirstLane, IrType::U32);
    block->InsertInstructionBefore(inst, &rfl);
    rfl.AddArgument(inst->Argument(0)->Resolve());
    rfl.AddArgument(&nonzero);
    return rfl;
}

}

ReadLaneEliminationStats ReadLaneEliminator::Eliminate(IrProgram& program, std::uint32_t waveSize, std::uint32_t hostSubgroupSize) const {
    ReadLaneEliminationStats stats;
    if (waveSize != 32u && waveSize != 64u) {
        return stats;
    }
    WindowFlows flows;
    flows.program = &program;
    std::vector<std::pair<IrValue*, std::uint32_t>> folded;
    struct FlowScope {
        ~FlowScope() { windowFlows = nullptr; }
    } flowScope;
    windowFlows = &flows;

    for (const auto& block : program.Blocks()) {
        for (IrValue* inst : block->Instructions()) {
            if (inst->Opcode() != IrOpcode::ReadLane) {
                continue;
            }
            IrValue* selector = inst->Argument(1)->Resolve();
            if (!isImmediateU32(*selector)) {
                if (inst->Argument(0)->Resolve()->Type() == IrType::U32) {
                    ElectionMatch election = matchElection(selector);
                    if (election.matched && waveSize == hostSubgroupSize) {
                    IrValue* ballotLo = nullptr;
                    IrValue* ballotHi = nullptr;
                    if (singleBallotMask(election.maskLo, ballotLo) && ballotLo->Parent() == inst->Parent() && (election.maskHi == nullptr || (singleBallotMask(election.maskHi, ballotHi) && ballotHi == ballotLo))) {
                        IrValue& rfl = buildElectionReadFirstLane(program, block.get(), inst, election, waveSize);
                        inst->ReplaceUsesWith(&rfl, true);
                        stats.rewrittenReads++;
                    }
                    }
                }
                continue;
            }

            const std::uint32_t lane = selector->ImmediateU32() % waveSize;
            const ChainResult chain = searchChain(inst->Argument(0), lane, waveSize);
            if (chain.write != nullptr) {
                if (chain.value->Opcode() == IrOpcode::LoadVectorWindow) folded.emplace_back(chain.value, lane);
                inst->ReplaceUsesWith(chain.scalar, true);
                stats.rewrittenReads++;
                continue;
            }
            if (!chain.value->IsPhi() || !isPossibleToEliminate(chain.value, lane, waveSize)) {
                LaneValues values;
                collectLaneValues(inst->Argument(0), lane, waveSize, false, values);
                if (values.failed || values.values.empty()) continue;
                if (IrValue* unique = uniqueLaneValue(inst, values.values); unique != nullptr && !dependsOn(unique, inst)) {
                    inst->ReplaceUsesWith(LaneValueAtBlocks(program, unique).At(inst->Parent(), inst), true);
                    stats.rewrittenReads++;
                }
                continue;
            }

            PhiMap phiMap;
            flows.folded = &folded;
            IrValue* real = getRealValue(program, phiMap, chain.value, lane, waveSize);
            flows.folded = nullptr;
            inst->ReplaceUsesWith(real, true);
            stats.rewrittenReads++;
        }
    }
    stats.guardedStores = static_cast<std::uint32_t>(guardSpilledLanes(program, folded, waveSize));
    return stats;
}

}
