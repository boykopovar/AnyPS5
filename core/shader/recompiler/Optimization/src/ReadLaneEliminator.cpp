#include "Optimization/ReadLaneEliminator.hpp"
#include "Optimization/SrtWalker/SrtInstructionPredicates.hpp"
#include <algorithm>
#include <cstdint>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace ShaderRecompiler {
namespace {

struct ChainResult {
    IrValue* value = nullptr;
    IrValue* write = nullptr;
    IrValue* scalar = nullptr;
};

ChainResult searchChain(IrValue* value, std::uint32_t lane, std::uint32_t waveSize);

bool isImmediateU32(const IrValue& value) {
    return value.HasImmediate() && value.Type() == IrType::U32;
}

struct LaneState {
    enum class Kind : std::uint8_t { Unreached, Known, Merged, Unknown };
    Kind kind = Kind::Unreached;
    IrValue* value = nullptr;

    bool operator==(const LaneState& other) const {
        return kind == other.kind && (value == nullptr || value->Resolve() == other.value->Resolve());
    }
};

LaneState meetLanes(const LaneState& left, const LaneState& right) {
    if (left.kind == LaneState::Kind::Unreached) return right;
    if (right.kind == LaneState::Kind::Unreached) return left;
    if (left.kind == LaneState::Kind::Unknown || right.kind == LaneState::Kind::Unknown) return {LaneState::Kind::Unknown, nullptr};
    return left == right ? left : LaneState{LaneState::Kind::Unknown, nullptr};
}

bool markVisited(std::vector<std::uint8_t>& visited, std::uint32_t id) {
    const auto index = static_cast<std::size_t>(id);
    if (index >= visited.size()) visited.resize(index + 1u, 0u);
    if (visited[index] != 0u) return false;
    visited[index] = 1u;
    return true;
}

constexpr std::uint32_t DynamicSlot = std::numeric_limits<std::uint32_t>::max();
constexpr std::uint32_t InvalidLoadIndex = std::numeric_limits<std::uint32_t>::max();

struct WindowOp {
    IrValue* inst = nullptr;
    std::uint32_t slot = DynamicSlot;
    std::uint32_t loadIndex = InvalidLoadIndex;
    bool isStore = false;
};

struct LaneFlow {
    std::vector<LaneState> exits;
    std::vector<LaneState> loads;
};

struct WindowFlows {
    const IrProgram* program = nullptr;
    bool indexed = false;
    bool dirty = false;
    std::size_t blockCount = 0;
    std::unordered_map<std::uint32_t, std::uint32_t> slotLoadCounts;
    std::vector<std::vector<WindowOp>> blockOps;
    std::vector<std::uint32_t> valueToLoadIdx;
    std::vector<const IrValue*> dynamicOps;
    std::unordered_map<std::uint64_t, LaneFlow> flows;
    std::vector<std::uint64_t> computing;
    std::vector<std::pair<IrValue*, std::uint32_t>>* folded = nullptr;

    void MarkMutated() {
        if (!dynamicOps.empty()) dirty = true;
    }

    void EnsureIndexed() {
        if (indexed) {
            if (!dirty) return;
            dirty = false;
            const bool resolvedAny = std::any_of(dynamicOps.begin(), dynamicOps.end(), [](const IrValue* op) {
                return isImmediateU32(*op->Argument(0)->Resolve());
            });
            if (!resolvedAny) return;
            indexed = false;
            blockCount = 0;
            slotLoadCounts.clear();
            blockOps.clear();
            valueToLoadIdx.clear();
            dynamicOps.clear();
            flows.clear();
        }
        indexed = true;
        const auto& blocks = program->Blocks();
        for (const auto& block : blocks) {
            const auto id = static_cast<std::size_t>(block->Id()) + 1u;
            if (id > blockCount) blockCount = id;
        }
        blockOps.resize(blockCount);
        for (const auto& block : blocks) {
            auto& ops = blockOps[block->Id()];
            for (IrValue* inst : block->Instructions()) {
                const auto opcode = inst->Opcode();
                if (opcode != IrOpcode::LoadVectorWindow && opcode != IrOpcode::StoreVectorWindow) continue;
                const IrValue* index = inst->Argument(0)->Resolve();
                const std::uint32_t slot = isImmediateU32(*index) ? index->ImmediateU32() : DynamicSlot;
                if (slot == DynamicSlot) dynamicOps.push_back(inst);
                std::uint32_t loadIdx = InvalidLoadIndex;
                if (opcode == IrOpcode::LoadVectorWindow && slot != DynamicSlot) {
                    loadIdx = slotLoadCounts[slot]++;
                    const auto vid = static_cast<std::size_t>(inst->Id());
                    if (vid >= valueToLoadIdx.size()) valueToLoadIdx.resize(vid + 1u, InvalidLoadIndex);
                    valueToLoadIdx[vid] = loadIdx;
                }
                ops.push_back(WindowOp{inst, slot, loadIdx, opcode == IrOpcode::StoreVectorWindow});
            }
        }
    }

    std::uint32_t SlotLoadCount(std::uint32_t slot) const {
        const auto it = slotLoadCounts.find(slot);
        return it != slotLoadCounts.end() ? it->second : 0u;
    }

    std::uint32_t LoadIndexOf(const IrValue* load) const {
        const auto vid = static_cast<std::size_t>(load->Id());
        return vid < valueToLoadIdx.size() ? valueToLoadIdx[vid] : InvalidLoadIndex;
    }
};

thread_local WindowFlows* windowFlows = nullptr;

LaneState windowLoadLane(const IrValue* load, std::uint32_t lane, std::uint32_t waveSize);

LaneState mergedLane(IrValue* phi, std::uint32_t lane, std::uint32_t waveSize) {
    LaneState merged;
    std::vector<IrValue*> pending{phi};
    std::vector<std::uint8_t> visited;
    while (!pending.empty()) {
        IrValue* value = pending.back()->Resolve();
        pending.pop_back();
        if (value->IsPhi() && value->ArgumentCount() != 0u) {
            if (!markVisited(visited, value->Id())) continue;
            for (std::size_t index = 0; index < value->ArgumentCount(); index++) pending.push_back(value->Argument(index));
            continue;
        }
        if (value->Opcode() != IrOpcode::WriteLane || !isImmediateU32(*value->Argument(1)->Resolve())) return {LaneState::Kind::Unknown, nullptr};
        if (value->Argument(1)->Resolve()->ImmediateU32() % waveSize != lane) {
            pending.push_back(value->Argument(2));
            continue;
        }
        const LaneState written{LaneState::Kind::Known, value->Argument(0)};
        if (merged.kind == LaneState::Kind::Unreached) merged = written;
        else if (!(merged == written)) merged = {LaneState::Kind::Merged, phi};
    }
    return merged;
}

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
        if (value->IsPhi()) return mergedLane(value, lane, waveSize);
        if (value->Opcode() != IrOpcode::LoadVectorWindow) return {LaneState::Kind::Unknown, nullptr};
        const IrValue* index = value->Argument(0)->Resolve();
        if (!isImmediateU32(*index)) return {LaneState::Kind::Unknown, nullptr};
        if (index->ImmediateU32() != slot) return windowLoadLane(value, lane, waveSize);
        const auto loadIdx = windowFlows->LoadIndexOf(value);
        return loadIdx < flow.loads.size() ? flow.loads[loadIdx] : LaneState{};
    }
}

const LaneFlow* laneFlow(std::uint32_t slot, std::uint32_t lane, std::uint32_t waveSize) {
    auto& flows = *windowFlows;
    flows.EnsureIndexed();
    const auto key = (static_cast<std::uint64_t>(slot) << 32u) | lane;
    if (const auto found = flows.flows.find(key); found != flows.flows.end()) return &found->second;
    if (std::find(flows.computing.begin(), flows.computing.end(), key) != flows.computing.end()) return nullptr;
    flows.computing.push_back(key);
    LaneFlow flow;
    flow.exits.resize(flows.blockCount);
    flow.loads.resize(flows.SlotLoadCount(slot));
    const auto& blocks = flows.program->Blocks();
    constexpr int MaxPasses = 64;
    bool settled = false;
    for (int pass = 0; pass < MaxPasses && !settled; ++pass) {
        settled = true;
        for (const auto& block : blocks) {
            const auto bid = block->Id();
            LaneState running{};
            if (block->Predecessors().empty()) {
                running = {LaneState::Kind::Unknown, nullptr};
            } else {
                for (const IrBlock* predecessor : block->Predecessors()) {
                    running = meetLanes(running, flow.exits[predecessor->Id()]);
                }
            }
            for (const auto& op : flows.blockOps[bid]) {
                if (op.slot != slot) continue;
                if (!op.isStore) {
                    auto& seen = flow.loads[op.loadIndex];
                    if (!(seen == running)) {
                        seen = running;
                        settled = false;
                    }
                } else {
                    running = storedLane(op.inst->Argument(1), slot, lane, waveSize, flow);
                }
            }
            auto& exit = flow.exits[bid];
            if (!(exit == running)) {
                exit = running;
                settled = false;
            }
        }
    }
    flows.computing.pop_back();
    if (!settled) {
        for (auto& state : flow.loads) state = {LaneState::Kind::Unknown, nullptr};
    }
    return &(flows.flows[key] = std::move(flow));
}

LaneState windowLoadLane(const IrValue* load, std::uint32_t lane, std::uint32_t waveSize) {
    const IrValue* index = load->Argument(0)->Resolve();
    if (windowFlows == nullptr || !isImmediateU32(*index) || load->Parent() == nullptr) return {LaneState::Kind::Unknown, nullptr};
    const LaneFlow* flow = laneFlow(index->ImmediateU32(), lane, waveSize);
    if (flow == nullptr) return {LaneState::Kind::Unknown, nullptr};
    const auto loadIdx = windowFlows->LoadIndexOf(load);
    return loadIdx < flow->loads.size() ? flow->loads[loadIdx] : LaneState{LaneState::Kind::Unknown, nullptr};
}

LaneState windowLane(IrValue* load, std::uint32_t lane, std::uint32_t waveSize) {
    const LaneState state = windowLoadLane(load, lane, waveSize);
    if (state.value != nullptr && windowFlows != nullptr && windowFlows->folded != nullptr) windowFlows->folded->emplace_back(load, lane);
    return state;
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

std::size_t guardSpilledLanes(IrProgram& program, WindowFlows& flows, const std::vector<std::pair<IrValue*, std::uint32_t>>& folded, std::uint32_t waveSize) {
    if (folded.empty()) return 0u;
    flows.EnsureIndexed();
    const auto keyOf = [](std::uint32_t slot, std::uint32_t lane) { return (static_cast<std::uint64_t>(slot) << 32u) | lane; };
    std::map<std::uint64_t, std::size_t> keyToIndex;
    std::vector<std::vector<std::uint8_t>> usedBits;
    std::vector<std::uint64_t> work;
    const auto use = [&](IrValue* load, std::uint32_t lane) {
        const auto loadIdx = flows.LoadIndexOf(load);
        if (loadIdx == InvalidLoadIndex) return false;
        const auto loadSlot = load->Argument(0)->Resolve()->ImmediateU32();
        const auto key = keyOf(loadSlot, lane);
        auto [it, inserted] = keyToIndex.try_emplace(key, usedBits.size());
        if (inserted) usedBits.emplace_back(flows.SlotLoadCount(loadSlot), 0u);
        auto& bits = usedBits[it->second];
        if (bits[loadIdx] != 0u) return false;
        bits[loadIdx] = 1u;
        work.push_back(key);
        return true;
    };
    for (const auto& [load, lane] : folded) use(load, lane);
    std::unordered_map<const IrValue*, std::set<std::uint64_t>> guarded;
    std::vector<std::uint8_t> guardedBlocks(flows.blockCount, 0u);
    std::vector<std::uint8_t> liveIn(flows.blockCount, 0u);
    while (!work.empty()) {
        const auto key = work.back();
        work.pop_back();
        const auto slot = static_cast<std::uint32_t>(key >> 32u);
        const auto lane = static_cast<std::uint32_t>(key);
        const auto keyIndex = keyToIndex.at(key);
        std::fill(liveIn.begin(), liveIn.end(), 0u);
        for (bool changed = true; changed;) {
            changed = false;
            for (auto block = program.Blocks().rbegin(); block != program.Blocks().rend(); ++block) {
                const auto bid = (*block)->Id();
                bool live = false;
                for (const IrBlock* successor : (*block)->Successors()) live = live || liveIn[successor->Id()] != 0u;
                const auto& ops = flows.blockOps[bid];
                for (auto opIt = ops.rbegin(); opIt != ops.rend(); ++opIt) {
                    if (!opIt->isStore) {
                        if (opIt->slot == slot) live = live || usedBits[keyIndex][opIt->loadIndex] != 0u;
                        continue;
                    }
                    if (opIt->slot == DynamicSlot) {
                        if (live) {
                            guarded[opIt->inst].insert(key);
                            guardedBlocks[bid] = 1u;
                        }
                        continue;
                    }
                    if (opIt->slot != slot) continue;
                    if (live) {
                        if (IrValue* source = laneSource(opIt->inst->Argument(1), lane, waveSize); source != nullptr && use(source, lane)) changed = true;
                    }
                    live = false;
                }
                const std::uint8_t nextLive = live ? 1u : 0u;
                if (liveIn[bid] != nextLive) {
                    liveIn[bid] = nextLive;
                    changed = true;
                }
            }
        }
    }
    if (guarded.empty()) return 0u;
    std::size_t guards = 0;
    std::vector<IrValue*> snapshot;
    for (const auto& block : program.Blocks()) {
        if (guardedBlocks[block->Id()] == 0u) continue;
        snapshot.assign(block->Instructions().begin(), block->Instructions().end());
        for (IrValue* store : snapshot) {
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

bool isVisited(const std::vector<std::uint8_t>& visited, std::uint32_t id) {
    const auto index = static_cast<std::size_t>(id);
    return index < visited.size() && visited[index] != 0u;
}

ChainResult searchChain(IrValue* value, std::uint32_t lane, std::uint32_t waveSize) {
    for (;;) {
        value = value->Resolve();
        if (value->Opcode() == IrOpcode::LoadVectorWindow) {
            const LaneState found = windowLane(value, lane, waveSize);
            if (found.kind == LaneState::Kind::Known) {
                return ChainResult {value, value, found.value};
            }
            if (found.kind != LaneState::Kind::Merged) {
                return ChainResult {value, nullptr};
            }
            value = found.value;
            continue;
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

bool isPossibleToEliminate(IrValue* source, std::uint32_t lane, std::uint32_t waveSize, bool acceptImmediates = false) {
    std::vector<IrValue*> queue{source};
    std::vector<std::uint8_t> visited;

    for (std::size_t head = 0; head < queue.size(); ++head) {
        const ChainResult chain = searchChain(queue[head], lane, waveSize);
        if (chain.write != nullptr) {
            continue;
        }
        IrValue* inst = chain.value;
        if (acceptImmediates && isImmediateU32(*inst)) {
            continue;
        }
        if (!inst->IsPhi() || inst->ArgumentCount() == 0u) {
            return false;
        }
        if (!markVisited(visited, inst->Id())) {
            continue;
        }
        for (std::size_t index = inst->ArgumentCount(); index-- > 0;) {
            queue.push_back(inst->Argument(index));
        }
    }
    return true;
}

using PhiMap = std::vector<IrValue*>;

IrValue* getRealValue(IrProgram& program, PhiMap& phiMap, IrValue* source, std::uint32_t lane, std::uint32_t waveSize) {
    const ChainResult chain = searchChain(source, lane, waveSize);
    if (chain.write != nullptr) {
        return chain.scalar;
    }

    IrValue* inst = chain.value;
    if (isImmediateU32(*inst)) {
        return inst;
    }
    if (!inst->IsPhi()) {
        throw std::runtime_error("ReadLaneEliminator::Eliminate reached a non-phi value while rewriting a lane chain");
    }
    const auto id = static_cast<std::size_t>(inst->Id());
    if (id < phiMap.size() && phiMap[id] != nullptr) {
        return phiMap[id];
    }

    IrBlock* block = inst->Parent();
    IrValue& phi = program.CreateValue(IrOpcode::Phi, IrType::U32);
    block->InsertInstructionBefore(inst, &phi);
    if (id >= phiMap.size()) phiMap.resize(id + 1u, nullptr);
    phiMap[id] = &phi;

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

constexpr std::size_t MaxVisitedValues = 65536u;

struct LaneValues {
    std::vector<IrValue*> writes;
    std::vector<IrValue*> values;
    std::vector<std::uint8_t> inValues;
    std::vector<std::uint8_t> visited;
    std::size_t visitedCount = 0;
    bool failed = false;
};

// Spilled SGPRs written with v_writelane inside divergent control flow reach their v_readlane through
// per-lane exec selects and loop phis. Lane `lane` of such a vector can only hold what some WriteLane
// stored to that lane, so the read is collected as the set of those stored values; operands that
// enter through a phi without any lane write (the spill slot's initial contents) are never read back,
// unless an earlier split part saved them.
// A stored value computed from the read itself (a spilled loop counter) is not a fixed value.
// A scalar phi whose operands are all `read` itself or members of `candidates` adds nothing new.
void collectLaneValues(IrValue* source, std::uint32_t lane, std::uint32_t waveSize, LaneValues& out) {
    struct Step {
        IrValue* value;
        bool throughPhi;
    };
    std::vector<Step> pending{{source, false}};
    while (!pending.empty() && !out.failed) {
        const auto [entry, throughPhi] = pending.back();
        pending.pop_back();
        IrValue* value = entry->Resolve();
        if (!markVisited(out.visited, value->Id())) continue;
        ++out.visitedCount;
        if (out.visitedCount > MaxVisitedValues) {
            out.failed = true;
            continue;
        }
        if (value->Opcode() == IrOpcode::WriteLane) {
            IrValue* selector = value->Argument(1)->Resolve();
            if (!isImmediateU32(*selector)) {
                out.failed = true;
            } else if (selector->ImmediateU32() % waveSize == lane) {
                IrValue* stored = value->Argument(0)->Resolve();
                out.writes.push_back(value);
                if (markVisited(out.inValues, stored->Id())) out.values.push_back(stored);
            } else {
                pending.push_back({value->Argument(2), throughPhi});
            }
        } else if (value->Opcode() == IrOpcode::SelectU32) {
            pending.push_back({value->Argument(2), throughPhi});
            pending.push_back({value->Argument(1), throughPhi});
        } else if (value->IsPhi()) {
            for (std::size_t index = value->ArgumentCount(); index-- > 0;) pending.push_back({value->Argument(index), true});
        } else if (!throughPhi || value->Opcode() == IrOpcode::LoadSplitState) {
            out.failed = true;
        }
    }
}

bool dependsOn(IrValue* value, IrValue* target) {
    std::vector<IrValue*> pending{value};
    std::vector<std::uint8_t> visited;
    std::size_t visitedCount = 0;
    while (!pending.empty()) {
        IrValue* current = pending.back()->Resolve();
        pending.pop_back();
        if (current == target) return true;
        if (!markVisited(visited, current->Id())) continue;
        ++visitedCount;
        if (visitedCount > MaxVisitedValues) continue;
        for (std::size_t index = 0; index < current->ArgumentCount(); index++) pending.push_back(current->Argument(index));
    }
    return false;
}

IrValue* uniqueLaneValue(IrValue* read, std::vector<IrValue*> candidates, std::vector<std::uint8_t> inCandidates) {
    std::vector<std::uint8_t> expanded;
    std::vector<IrValue*> operands;
    for (bool changed = true; changed;) {
        changed = false;
        const std::size_t snapshotSize = candidates.size();
        for (std::size_t pos = 0; pos < snapshotSize; ++pos) {
            IrValue* candidate = candidates[pos];
            if (candidate == nullptr || !candidate->IsPhi() || !markVisited(expanded, candidate->Id())) continue;
            operands.clear();
            for (std::size_t index = 0; index < candidate->ArgumentCount(); index++) {
                IrValue* operand = candidate->Argument(index)->Resolve();
                if (operand == read || operand == candidate || isVisited(expanded, operand->Id())) continue;
                operands.push_back(operand);
            }
            if (operands.empty()) continue;
            candidates[pos] = nullptr;
            const auto cid = static_cast<std::size_t>(candidate->Id());
            if (cid < inCandidates.size()) inCandidates[cid] = 0u;
            for (IrValue* operand : operands) {
                if (markVisited(inCandidates, operand->Id())) candidates.push_back(operand);
            }
            changed = true;
        }
    }
    IrValue* unique = nullptr;
    for (IrValue* candidate : candidates) {
        if (candidate == nullptr || candidate == read) continue;
        if (unique != nullptr) return nullptr;
        unique = candidate;
    }
    return unique;
}

bool dominates(IrProgram& program, const IrBlock* dominator, const IrBlock* block) {
    if (dominator == nullptr || dominator == block) return true;
    if (program.BlockOrder().empty()) return true;
    IrBlock* entry = program.BlockOrder().front();
    if (entry == dominator) return true;
    std::vector<IrBlock*> pending{entry};
    std::vector<std::uint8_t> visited;
    markVisited(visited, entry->Id());
    markVisited(visited, dominator->Id());
    while (!pending.empty()) {
        IrBlock* current = pending.back();
        pending.pop_back();
        if (current == block) return false;
        for (IrBlock* successor : current->Successors()) {
            if (markVisited(visited, successor->Id())) pending.push_back(successor);
        }
    }
    return true;
}

bool reaches(const IrValue* from, const IrValue* target, const std::vector<IrValue*>& barriers) {
    std::vector<const IrBlock*> pending;
    std::vector<std::uint8_t> visited;
    const auto scan = [&](const IrBlock* block, bool started) {
        for (const IrValue* instruction : block->Instructions()) {
            if (!started) {
                started = instruction == from;
                continue;
            }
            if (instruction == target) return true;
            if (std::ranges::find(barriers, instruction) != barriers.end()) return false;
        }
        for (const IrBlock* successor : block->Successors()) {
            if (markVisited(visited, successor->Id())) pending.push_back(successor);
        }
        return false;
    };
    if (scan(from->Parent(), false)) return true;
    while (!pending.empty()) {
        const IrBlock* block = pending.back();
        pending.pop_back();
        if (scan(block, true)) return true;
    }
    return false;
}

bool isLoadedFromUserData(const IrValue* value) {
    std::vector<const IrValue*> pending{value};
    std::vector<std::uint8_t> visited;
    while (!pending.empty()) {
        const IrValue* current = pending.back()->Resolve();
        pending.pop_back();
        if (current->HasImmediate() || current->Opcode() == IrOpcode::GetUserData || !markVisited(visited, current->Id())) continue;
        if (current->Opcode() != IrOpcode::LoadAddressU32 && !Detail::IsDescriptorHandle(current->Opcode()) && !Detail::IsRuntimeUniformOp(current->Opcode())) return false;
        for (std::size_t index = 0; index < current->ArgumentCount(); index++) pending.push_back(current->Argument(index));
    }
    return true;
}

bool isRecomputedAfterWrite(IrValue* stored, const IrValue* read, const std::vector<IrValue*>& writes) {
    if (stored->Parent() == nullptr || isLoadedFromUserData(stored)) return false;
    if (std::ranges::none_of(writes, [&](const IrValue* write) { return reaches(write, stored, {}); })) return false;
    std::vector<IrValue*> barriers{stored};
    std::ranges::copy_if(writes, std::back_inserter(barriers), [&](const IrValue* write) { return write->Argument(0)->Resolve() == stored; });
    return reaches(stored, read, barriers);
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
        const auto bid = static_cast<std::size_t>(block->Id());
        if (bid < values.size() && values[bid] != nullptr) return values[bid];
        if (bid >= values.size()) values.resize(bid + 1u, nullptr);
        if (block->Predecessors().empty()) return values[bid] = Undefined();
        IrValue& phi = program.CreateValue(IrOpcode::Phi, IrType::U32);
        const auto firstNonPhi = std::ranges::find_if(block->Instructions(), [](const IrValue* instruction) { return !instruction->IsPhi(); });
        if (firstNonPhi == block->Instructions().end()) block->AppendInstruction(&phi);
        else block->InsertInstructionBefore(*firstNonPhi, &phi);
        values[bid] = &phi;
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
    std::vector<IrValue*> values;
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
    std::vector<std::uint8_t> visited;
    std::size_t visitedCount = 0;
    ballot = nullptr;
    while (!pending.empty()) {
        IrValue* current = pending.back()->Resolve();
        pending.pop_back();
        if (!markVisited(visited, current->Id())) continue;
        ++visitedCount;
        if (visitedCount > 256u) return false;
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
                        flows.MarkMutated();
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
                flows.MarkMutated();
                stats.rewrittenReads++;
                continue;
            }
            if (!chain.value->IsPhi() || !isPossibleToEliminate(chain.value, lane, waveSize)) {
                LaneValues values;
                collectLaneValues(inst->Argument(0), lane, waveSize, values);
                if (values.failed || values.values.empty()) continue;
                IrValue* unique = uniqueLaneValue(inst, std::move(values.values), std::move(values.inValues));
                if (unique == nullptr || dependsOn(unique, inst)) continue;
                if (!isRecomputedAfterWrite(unique, inst, values.writes)) {
                    inst->ReplaceUsesWith(LaneValueAtBlocks(program, unique).At(inst->Parent(), inst), true);
                    flows.MarkMutated();
                    stats.rewrittenReads++;
                    continue;
                }
                if (!isPossibleToEliminate(chain.value, lane, waveSize, true)) continue;
            }

            PhiMap phiMap;
            flows.folded = &folded;
            IrValue* real = getRealValue(program, phiMap, inst->Argument(0), lane, waveSize);
            flows.folded = nullptr;
            inst->ReplaceUsesWith(real, true);
            flows.MarkMutated();
            stats.rewrittenReads++;
        }
    }
    stats.guardedStores = static_cast<std::uint32_t>(guardSpilledLanes(program, flows, folded, waveSize));
    return stats;
}

}
