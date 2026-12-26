#include "ControlFlow/Structurizer.hpp"
#include "ControlFlow/ControlFlowHelpers.hpp"
#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <iterator>
#include <optional>
#include <queue>
#include <stdexcept>

namespace ShaderRecompiler {

namespace {

std::vector<std::uint32_t> allBlockIds(std::uint32_t count) {
    std::vector<std::uint32_t> ids;
    ids.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        ids.push_back(i);
    }
    return ids;
}

std::vector<std::uint32_t> reversePostOrder(const ControlFlowGraph& graph);

std::vector<std::uint32_t> analysisOrder(const ControlFlowGraph& graph, bool successorsFirst) {
    const auto count = static_cast<std::uint32_t>(graph.blocks.size());
    std::vector<std::uint32_t> order;
    std::vector<std::uint8_t> placed(count, 0u);
    if (graph.entryBlock < count) {
        order = reversePostOrder(graph);
        if (successorsFirst) {
            std::reverse(order.begin(), order.end());
        }
        order.reserve(count);
        for (const auto id : order) {
            placed[id] = 1u;
        }
    }
    for (std::uint32_t id = 0; id < count; ++id) {
        if (!placed[id]) {
            order.push_back(id);
        }
    }
    return order;
}

bool inPlaceIntersections() {
    static const bool enabled = std::getenv("APS5_NO_PERF_DOM_INTERSECTION") == nullptr;
    return enabled;
}

bool dominatorTrees() {
    static const bool enabled = std::getenv("APS5_NO_PERF_DOMINATOR_TREE") == nullptr;
    return enabled;
}

template <typename IncomingOf>
bool assignTreeDominators(std::vector<BasicBlock>& blocks, const std::vector<std::uint32_t>& roots, IncomingOf incomingOf, std::vector<std::uint32_t> BasicBlock::*sets, std::uint32_t BasicBlock::*parent = nullptr) {
    const auto count = static_cast<std::uint32_t>(blocks.size());
    const auto virtualRoot = count;
    std::vector<std::uint8_t> isRoot(count, 0u);
    std::vector<std::uint32_t> offsets(count + 2u, 0u);
    for (const auto root : roots) {
        isRoot[root] = 1u;
        ++offsets[virtualRoot + 1u];
    }
    for (std::uint32_t id = 0; id < count; ++id) {
        if (isRoot[id]) continue;
        for (const auto from : incomingOf(id)) ++offsets[from + 1u];
    }
    for (std::uint32_t id = 0; id <= virtualRoot; ++id) {
        offsets[id + 1u] += offsets[id];
    }
    std::vector<std::uint32_t> cursor = offsets;
    std::vector<std::uint32_t> edges(offsets[virtualRoot + 1u]);
    for (const auto root : roots) {
        edges[cursor[virtualRoot]++] = root;
    }
    for (std::uint32_t id = 0; id < count; ++id) {
        if (isRoot[id]) continue;
        for (const auto from : incomingOf(id)) edges[cursor[from]++] = id;
    }
    std::vector<std::uint32_t> postOrder(count + 1u, InvalidControlFlowId);
    std::vector<std::uint32_t> order;
    order.reserve(count + 1u);
    std::vector<std::pair<std::uint32_t, std::uint32_t>> stack;
    stack.reserve(count + 1u);
    stack.emplace_back(virtualRoot, offsets[virtualRoot]);
    postOrder[virtualRoot] = 0u;
    while (!stack.empty()) {
        auto& [node, next] = stack.back();
        if (next < offsets[node + 1u]) {
            const auto target = edges[next++];
            if (postOrder[target] == InvalidControlFlowId) {
                postOrder[target] = 0u;
                stack.emplace_back(target, offsets[target]);
            }
            continue;
        }
        postOrder[node] = static_cast<std::uint32_t>(order.size());
        order.push_back(node);
        stack.pop_back();
    }
    if (order.size() != count + 1u) {
        return false;
    }
    std::vector<std::uint32_t> immediate(count + 1u, InvalidControlFlowId);
    immediate[virtualRoot] = virtualRoot;
    const auto intersect = [&](std::uint32_t first, std::uint32_t second) {
        while (first != second) {
            while (postOrder[first] < postOrder[second]) first = immediate[first];
            while (postOrder[second] < postOrder[first]) second = immediate[second];
        }
        return first;
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (auto position = order.size() - 1u; position-- > 0u;) {
            const auto node = order[position];
            auto next = isRoot[node] ? virtualRoot : InvalidControlFlowId;
            if (!isRoot[node]) {
                for (const auto from : incomingOf(node)) {
                    if (immediate[from] != InvalidControlFlowId) next = next == InvalidControlFlowId ? from : intersect(from, next);
                }
            }
            if (immediate[node] != next) {
                immediate[node] = next;
                changed = true;
            }
        }
    }
    for (auto position = order.size() - 1u; position-- > 0u;) {
        const auto node = order[position];
        auto& set = blocks[node].*sets;
        if (immediate[node] == virtualRoot) {
            set.assign(1u, node);
        } else {
            const auto& parentSet = blocks[immediate[node]].*sets;
            const auto insertPos = std::upper_bound(parentSet.begin(), parentSet.end(), node);
            const auto prefix = static_cast<std::size_t>(insertPos - parentSet.begin());
            set.resize(parentSet.size() + 1u);
            std::copy(parentSet.begin(), insertPos, set.begin());
            set[prefix] = node;
            std::copy(insertPos, parentSet.end(), set.begin() + prefix + 1u);
        }
        if (parent != nullptr) blocks[node].*parent = immediate[node] == virtualRoot ? node : immediate[node];
    }
    return true;
}

struct FlatBitsets {
    std::uint32_t count = 0;
    std::size_t words = 0;
    std::uint64_t tailMask = ~std::uint64_t{0};
    std::vector<std::uint64_t> data;

    explicit FlatBitsets(std::uint32_t blockCount, std::uint64_t fill = 0u)
        : count(blockCount), words((static_cast<std::size_t>(blockCount) + 63u) / 64u) {
        if (const auto tail = blockCount % 64u) {
            tailMask = (std::uint64_t{1} << tail) - 1u;
        }
        data.assign(static_cast<std::size_t>(blockCount) * words, fill);
        if (fill != 0u && words > 0u && tailMask != ~std::uint64_t{0}) {
            for (std::uint32_t id = 0; id < count; ++id) {
                row(id)[words - 1u] &= tailMask;
            }
        }
    }

    std::uint64_t* row(std::uint32_t id) {
        return data.data() + static_cast<std::size_t>(id) * words;
    }

    const std::uint64_t* row(std::uint32_t id) const {
        return data.data() + static_cast<std::size_t>(id) * words;
    }

    void setOnly(std::uint32_t rowId, std::uint32_t bitId) {
        auto* dst = row(rowId);
        std::memset(dst, 0, words * sizeof(std::uint64_t));
        addBit(dst, bitId);
    }

    void copyRowFrom(std::uint32_t rowId, const std::uint64_t* src) {
        std::memcpy(row(rowId), src, words * sizeof(std::uint64_t));
    }

    static void addBit(std::uint64_t* dst, std::uint32_t id) {
        dst[static_cast<std::size_t>(id) / 64u] |= std::uint64_t{1} << (id % 64u);
    }

    void intersectSlice(std::uint64_t* dst, const std::uint64_t* src) const {
        for (std::size_t i = 0; i < words; ++i) {
            dst[i] &= src[i];
        }
    }

    bool replaceRow(std::uint32_t rowId, const std::uint64_t* next) {
        auto* dst = row(rowId);
        if (std::memcmp(dst, next, words * sizeof(std::uint64_t)) == 0) {
            return false;
        }
        std::memcpy(dst, next, words * sizeof(std::uint64_t));
        return true;
    }

    void extractIds(std::uint32_t rowId, std::vector<std::uint32_t>& out) const {
        out.clear();
        const auto* src = row(rowId);
        for (std::size_t word = 0; word < words; ++word) {
            auto bits = src[word];
            while (bits != 0u) {
                const auto bit = static_cast<std::uint32_t>(std::countr_zero(bits));
                out.push_back(static_cast<std::uint32_t>(word * 64u) + bit);
                bits &= bits - 1u;
            }
        }
    }

    std::uint32_t nearestCommon(std::uint32_t first, std::uint32_t second) const {
        if (words == 0u) {
            return InvalidControlFlowId;
        }
        std::vector<std::uint64_t> common(words);
        const auto* firstRow = row(first);
        const auto* secondRow = row(second);
        for (std::size_t i = 0; i < words; ++i) {
            common[i] = firstRow[i] & secondRow[i];
        }
        for (std::size_t word = 0; word < words; ++word) {
            auto bits = common[word];
            while (bits != 0u) {
                const auto bit = static_cast<std::uint32_t>(std::countr_zero(bits));
                const auto candidate = static_cast<std::uint32_t>(word * 64u) + bit;
                const auto* candidateRow = row(candidate);
                bool containsAll = true;
                for (std::size_t k = 0; k < words; ++k) {
                    if ((common[k] & ~candidateRow[k]) != 0u) {
                        containsAll = false;
                        break;
                    }
                }
                if (containsAll) {
                    return candidate;
                }
                bits &= bits - 1u;
            }
        }
        return InvalidControlFlowId;
    }
};

void intersectAnalysisSet(std::vector<std::uint32_t>& values, const std::vector<std::uint32_t>& other) {
    if (!inPlaceIntersections()) {
        values = intersectSorted(values, other);
        return;
    }
    std::size_t left = 0;
    std::size_t right = 0;
    std::size_t count = 0;
    while (left < values.size() && right < other.size()) {
        if (values[left] < other[right]) {
            ++left;
        } else if (other[right] < values[left]) {
            ++right;
        } else {
            values[count++] = values[left++];
            ++right;
        }
    }
    values.resize(count);
}

void replaceAnalysisSet(std::vector<std::uint32_t>& destination, std::vector<std::uint32_t>&& values) {
    if (inPlaceIntersections() && values.capacity() - values.size() > values.size()) {
        std::vector<std::uint32_t>(values).swap(values);
    }
    destination = std::move(values);
}

void addSortedUnique(std::vector<std::uint32_t>& values, std::uint32_t value) {
    const auto position = std::lower_bound(values.begin(), values.end(), value);
    if (position == values.end() || *position != value) {
        values.insert(position, value);
    }
}

bool containsSorted(const std::vector<std::uint32_t>& values, std::uint32_t value) {
    return std::binary_search(values.begin(), values.end(), value);
}

bool replaceValue(std::vector<std::uint32_t>& values, std::uint32_t oldValue, std::uint32_t newValue) {
    bool changed = false;
    for (auto& value : values) {
        if (value == oldValue) {
            value = newValue;
            changed = true;
        }
    }
    if (changed) {
        sortUnique(values);
    }
    return changed;
}

bool removeValue(std::vector<std::uint32_t>& values, std::uint32_t value) {
    const auto oldSize = values.size();
    values.erase(std::remove(values.begin(), values.end(), value), values.end());
    return values.size() != oldSize;
}

bool replaceTerminatorTarget(Terminator& terminator, std::uint32_t oldValue, std::uint32_t newValue) {
    bool changed = false;
    if (terminator.trueBlock == oldValue) {
        terminator.trueBlock = newValue;
        changed = true;
    }
    if (terminator.falseBlock == oldValue) {
        terminator.falseBlock = newValue;
        changed = true;
    }
    return changed;
}

std::vector<std::uint32_t> applyBlockOrder(ControlFlowGraph& graph, std::vector<BasicBlock> blocks, bool remapDominance = false) {
    std::vector<std::uint32_t> idMap(blocks.size(), InvalidControlFlowId);
    for (std::uint32_t i = 0; i < blocks.size(); ++i) {
        idMap[blocks[i].id] = i;
    }

    graph.blocks = std::move(blocks);
    graph.entryBlock = remapId(graph.entryBlock, idMap);
    for (auto& block : graph.blocks) {
        block.id = remapId(block.id, idMap);
        if (remapDominance) {
            block.immediatePostDominator = remapId(block.immediatePostDominator, idMap);
            remapIds(block.dominators, idMap);
            remapIds(block.postDominators, idMap);
        }
        remapIds(block.predecessors, idMap);
        remapIds(block.successors, idMap);
        block.terminator.trueBlock = remapId(block.terminator.trueBlock, idMap);
        block.terminator.falseBlock = remapId(block.terminator.falseBlock, idMap);
        block.terminator.mergeBlock = remapId(block.terminator.mergeBlock, idMap);
        block.terminator.continueBlock = remapId(block.terminator.continueBlock, idMap);
        for (auto& target : block.terminator.indirectTargets) {
            target = remapId(target, idMap);
        }
        for (auto& target : block.terminator.indirectSelectorTargets) {
            target = remapId(target, idMap);
        }
    }

    return idMap;
}

std::uint32_t moveBlockBefore(ControlFlowGraph& graph, std::uint32_t blockId, std::uint32_t beforeId) {
    if (blockId == beforeId || blockId >= graph.blocks.size() || beforeId >= graph.blocks.size()) {
        return blockId;
    }

    const auto blockPos = blockId;
    const auto beforePos = beforeId;
    std::vector<BasicBlock> oldBlocks = std::move(graph.blocks);
    std::vector<BasicBlock> newBlocks;
    newBlocks.reserve(oldBlocks.size());

    for (std::uint32_t i = 0; i < oldBlocks.size(); ++i) {
        if (i == beforePos) {
            newBlocks.push_back(std::move(oldBlocks[blockPos]));
        }
        if (i != blockPos) {
            newBlocks.push_back(std::move(oldBlocks[i]));
        }
    }

    const auto idMap = applyBlockOrder(graph, std::move(newBlocks));
    return remapId(blockId, idMap);
}

std::vector<std::uint32_t> dominatedBlocks(const ControlFlowGraph& graph, std::uint32_t headerBlock, std::uint32_t stopBlock = InvalidControlFlowId) {
    std::vector<std::uint32_t> blocks;
    if (headerBlock == stopBlock || !graph.Dominates(headerBlock, headerBlock)) {
        return blocks;
    }
    std::vector<std::uint32_t> stack = {headerBlock};
    std::vector<bool> visited(graph.blocks.size());

    while (!stack.empty()) {
        const auto blockId = stack.back();
        stack.pop_back();
        if (blockId >= visited.size()) {
            visited.resize(blockId + 1);
        }
        if (visited[blockId]) {
            continue;
        }

        const auto& block = graph.FindBlock(blockId);
        visited[blockId] = true;
        blocks.push_back(blockId);
        for (const auto successor : block.successors) {
            if (successor != stopBlock && (successor >= visited.size() || !visited[successor]) && graph.Dominates(headerBlock, successor)) {
                stack.push_back(successor);
            }
        }
    }

    sortUnique(blocks);
    return blocks;
}

std::uint32_t appendSyntheticBranchBlock(ControlFlowGraph& graph, std::uint32_t target) {
    const auto& targetBlock = graph.FindBlock(target);

    BasicBlock block;
    block.id = static_cast<std::uint32_t>(graph.blocks.size());
    block.startProgramCounter = targetBlock.startProgramCounter;
    block.endProgramCounter = block.startProgramCounter;
    block.instructionBegin = targetBlock.instructionBegin;
    block.instructionEnd = block.instructionBegin;
    block.successors = {target};
    block.terminator.kind = TerminatorKind::Branch;
    block.terminator.condition = BranchCondition::Always;
    block.terminator.trueBlock = target;
    graph.blocks.push_back(std::move(block));
    return graph.blocks.back().id;
}

bool isolateSemanticLoopHeader(ControlFlowGraph& graph, std::uint32_t oldHeader, const std::function<void(ControlFlowGraph&)>& recompute) {
    const auto& header = graph.FindBlock(oldHeader);
    if (header.instructionBegin == header.instructionEnd) {
        return false;
    }

    const auto predecessors = header.predecessors;
    const auto newHeader = appendSyntheticBranchBlock(graph, oldHeader);
    for (const auto predecessor : predecessors) {
        auto& block = graph.FindBlock(predecessor);
        replaceValue(block.successors, oldHeader, newHeader);
        replaceTerminatorTarget(block.terminator, oldHeader, newHeader);
    }
    if (graph.entryBlock == oldHeader) {
        graph.entryBlock = newHeader;
    }
    moveBlockBefore(graph, newHeader, oldHeader);
    rebuildPredecessors(graph);
    recompute(graph);
    return true;
}

const NaturalLoop* findInnermostContainingLoop(const ControlFlowGraph& graph, std::uint32_t blockId) {
    const NaturalLoop* innermost = nullptr;
    for (const auto& loop : graph.naturalLoops) {
        if (containsSorted(loop.blocks, blockId) && (innermost == nullptr || loop.blocks.size() < innermost->blocks.size())) {
            innermost = &loop;
        }
    }
    return innermost;
}

bool isInsideLoopConstruct(const ControlFlowGraph& graph, const NaturalLoop& loop, std::uint32_t blockId) {
    return blockId != InvalidControlFlowId && blockId != loop.mergeBlock && blockId != loop.continueBlock && graph.Dominates(loop.headerBlock, blockId) && !graph.Dominates(loop.mergeBlock, blockId);
}

bool isLoopControlGateway(const ControlFlowGraph& graph, const NaturalLoop& loop, std::uint32_t blockId) {
    const auto& block = graph.FindBlock(blockId);
    if (block.terminator.kind != TerminatorKind::ConditionalBranch) {
        return false;
    }
    const auto isControlTarget = [&](std::uint32_t target) {
        return target == loop.mergeBlock || target == loop.continueBlock;
    };
    return isControlTarget(block.terminator.trueBlock) && isControlTarget(block.terminator.falseBlock);
}

bool hasLinearPathToTerminal(const ControlFlowGraph& graph, std::uint32_t start) {
    std::vector<bool> visited(graph.blocks.size(), false);
    for (auto blockId = start;;) {
        if (visited[blockId]) {
            return false;
        }
        const auto& block = graph.FindBlock(blockId);
        if (block.successors.empty()) {
            return true;
        }
        if (block.successors.size() != 1) {
            return false;
        }
        visited[blockId] = true;
        blockId = block.successors.front();
    }
}

bool isEnclosingLinearExit(const ControlFlowGraph& graph, std::uint32_t header, std::uint32_t blockId) {
    if (!hasLinearPathToTerminal(graph, blockId)) {
        return false;
    }
    const BasicBlock* block = &graph.FindBlock(blockId);
    while (graph.Dominates(header, block->id) && block->successors.size() == 1u) {
        block = &graph.FindBlock(block->successors.front());
    }
    if (graph.Dominates(header, block->id) || block->predecessors.empty()) {
        return false;
    }
    return std::all_of(block->predecessors.begin(), block->predecessors.end(), [&](std::uint32_t predecessor) {
        return graph.Dominates(header, predecessor) || graph.Dominates(predecessor, header);
    });
}

bool canReachBefore(const ControlFlowGraph& graph, std::uint32_t start, std::uint32_t target, std::uint32_t stop) {
    std::vector<std::uint32_t> pending = {start};
    std::vector<bool> visited(graph.blocks.size(), false);
    while (!pending.empty()) {
        const auto blockId = pending.back();
        pending.pop_back();
        if (blockId == target) {
            return true;
        }
        if (blockId == stop || visited[blockId]) {
            continue;
        }
        visited[blockId] = true;
        const auto& block = graph.FindBlock(blockId);
        pending.insert(pending.end(), block.successors.begin(), block.successors.end());
    }
    return false;
}

bool reachesWithinIteration(const ControlFlowGraph& graph, const NaturalLoop& loop, std::uint32_t start, std::uint32_t target) {
    if (start == target) return true;
    if (start == loop.continueBlock || start == loop.mergeBlock) return false;
    std::vector<std::uint32_t> pending = {start};
    std::vector<bool> visited(graph.blocks.size(), false);
    while (!pending.empty()) {
        const auto blockId = pending.back();
        pending.pop_back();
        if (blockId == target) {
            return true;
        }
        if (blockId == loop.continueBlock || blockId == loop.mergeBlock || visited[blockId]) {
            continue;
        }
        visited[blockId] = true;
        const auto& block = graph.FindBlock(blockId);
        pending.insert(pending.end(), block.successors.begin(), block.successors.end());
    }
    return false;
}

std::uint32_t joinWithinIteration(const ControlFlowGraph& graph, const NaturalLoop& loop, std::uint32_t trueTarget, std::uint32_t falseTarget, std::uint32_t globalMerge) {
    const auto count = static_cast<std::uint32_t>(graph.blocks.size());
    std::vector<std::uint8_t> reached(count, 0u);
    std::vector<std::uint32_t> pending = {trueTarget, falseTarget};
    while (!pending.empty()) {
        const auto blockId = pending.back();
        pending.pop_back();
        if (blockId == globalMerge || reached[blockId] || !isInsideLoopConstruct(graph, loop, blockId)) {
            continue;
        }
        reached[blockId] = 1u;
        const auto& successors = graph.FindBlock(blockId).successors;
        pending.insert(pending.end(), successors.begin(), successors.end());
    }
    std::vector<std::uint8_t> joins(count, 0u);
    std::vector<std::uint32_t> joining = {globalMerge};
    joins[globalMerge] = 1u;
    for (std::size_t index = 0; index < joining.size(); ++index) {
        for (const auto predecessor : graph.FindBlock(joining[index]).predecessors) {
            if (reached[predecessor] && !joins[predecessor]) {
                joins[predecessor] = 1u;
                joining.push_back(predecessor);
            }
        }
    }
    sortUnique(joining);
    if (!joins[trueTarget] || !joins[falseTarget]) {
        return globalMerge;
    }
    const auto order = analysisOrder(graph, true);
    if (inPlaceIntersections()) {
        FlatBitsets sets(count);
        std::vector<std::uint64_t> universe(sets.words, 0u);
        for (const auto blockId : joining) {
            FlatBitsets::addBit(universe.data(), blockId);
        }
        for (const auto blockId : joining) {
            if (blockId == globalMerge) {
                sets.setOnly(blockId, globalMerge);
            } else {
                sets.copyRowFrom(blockId, universe.data());
            }
        }
        std::vector<std::uint64_t> next(sets.words);
        for (bool changed = true; changed;) {
            changed = false;
            for (const auto blockId : order) {
                if (!joins[blockId] || blockId == globalMerge) continue;
                std::memcpy(next.data(), universe.data(), sets.words * sizeof(std::uint64_t));
                for (const auto successor : graph.FindBlock(blockId).successors) {
                    if (joins[successor]) sets.intersectSlice(next.data(), sets.row(successor));
                }
                FlatBitsets::addBit(next.data(), blockId);
                changed = sets.replaceRow(blockId, next.data()) || changed;
            }
        }
        const auto merge = sets.nearestCommon(trueTarget, falseTarget);
        return merge == InvalidControlFlowId ? globalMerge : merge;
    }
    std::vector<std::vector<std::uint32_t>> postDominators(count);
    for (const auto blockId : joining) postDominators[blockId] = blockId == globalMerge ? std::vector<std::uint32_t>{globalMerge} : joining;
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto blockId : order) {
            if (!joins[blockId] || blockId == globalMerge) continue;
            auto next = joining;
            for (const auto successor : graph.FindBlock(blockId).successors) {
                if (joins[successor]) next = intersectSorted(next, postDominators[successor]);
            }
            addSortedUnique(next, blockId);
            if (next != postDominators[blockId]) {
                postDominators[blockId] = std::move(next);
                changed = true;
            }
        }
    }
    const auto common = intersectSorted(postDominators[trueTarget], postDominators[falseTarget]);
    const auto merge = std::find_if(common.begin(), common.end(), [&](std::uint32_t candidate) {
        return std::all_of(common.begin(), common.end(), [&](std::uint32_t other) { return contains(postDominators[candidate], other); });
    });
    return merge == common.end() ? globalMerge : *merge;
}

std::vector<std::uint32_t> linearTail(const ControlFlowGraph& graph, std::uint32_t start) {
    std::vector<std::uint32_t> tail;
    std::vector<std::uint8_t> seen(graph.blocks.size(), 0u);
    for (auto blockId = start; !seen[blockId];) {
        seen[blockId] = 1u;
        tail.push_back(blockId);
        const auto& block = graph.FindBlock(blockId);
        if (block.successors.size() != 1u) {
            break;
        }
        blockId = block.successors.front();
    }
    return tail;
}

std::uint32_t mergeBesideReturns(const ControlFlowGraph& graph, const BasicBlock& header) {
    const auto count = static_cast<std::uint32_t>(graph.blocks.size());
    std::vector<std::uint8_t> trueVisited(count, 0u);
    std::vector<std::uint8_t> falseVisited(count, 0u);
    const auto reach = [&](std::uint32_t start, std::vector<std::uint8_t>& visited, const std::vector<std::uint8_t>* checkOverlap, bool& disjoint) {
        std::vector<std::uint32_t> reached;
        std::vector<std::uint32_t> pending = {start};
        while (!pending.empty()) {
            const auto blockId = pending.back();
            pending.pop_back();
            if (blockId == header.id || visited[blockId]) {
                continue;
            }
            visited[blockId] = 1u;
            if (checkOverlap != nullptr && (*checkOverlap)[blockId]) {
                disjoint = false;
            }
            reached.push_back(blockId);
            const auto& successors = graph.FindBlock(blockId).successors;
            pending.insert(pending.end(), successors.begin(), successors.end());
        }
        return reached;
    };
    bool reachesDisjoint = true;
    const auto trueReach = reach(header.terminator.trueBlock, trueVisited, nullptr, reachesDisjoint);
    const auto falseReach = reach(header.terminator.falseBlock, falseVisited, &trueVisited, reachesDisjoint);
    if (reachesDisjoint) {
        const auto returnsWithin = [&](const std::vector<std::uint32_t>& reached) {
            return std::all_of(reached.begin(), reached.end(), [&](std::uint32_t blockId) { return graph.Dominates(header.id, blockId); });
        };
        if (returnsWithin(trueReach) && graph.Dominates(header.id, header.terminator.falseBlock)) {
            return header.terminator.falseBlock;
        }
        if (returnsWithin(falseReach) && graph.Dominates(header.id, header.terminator.trueBlock)) {
            return header.terminator.trueBlock;
        }
    }
    enum class Returning : std::uint8_t { Unknown, Visiting, No, Yes };
    std::vector<Returning> returning(count, Returning::Unknown);
    const auto returns = [&](std::uint32_t start) {
        std::vector<std::uint32_t> pending{start};
        while (!pending.empty()) {
            const auto blockId = pending.back();
            const auto& block = graph.FindBlock(blockId);
            if (returning[blockId] == Returning::Unknown) {
                if (block.predecessors.size() == 1u && graph.Dominates(header.id, blockId)) {
                    returning[blockId] = Returning::Visiting;
                    std::copy_if(block.successors.begin(), block.successors.end(), std::back_inserter(pending), [&](std::uint32_t successor) { return returning[successor] == Returning::Unknown; });
                    continue;
                }
                returning[blockId] = Returning::No;
            } else if (returning[blockId] == Returning::Visiting) {
                const bool privateReturn = std::all_of(block.successors.begin(), block.successors.end(), [&](std::uint32_t successor) { return returning[successor] == Returning::Yes; });
                returning[blockId] = privateReturn ? Returning::Yes : Returning::No;
            }
            pending.pop_back();
        }
        return returning[start] == Returning::Yes;
    };
    std::vector<std::uint32_t> keptOffsets(count + 1u, 0u);
    std::vector<std::uint32_t> keptEdges;
    for (std::uint32_t id = 0; id < count; ++id) {
        const auto& block = graph.blocks[id];
        for (const auto successor : block.successors) {
            if (!returns(successor)) {
                keptEdges.push_back(successor);
            }
        }
        keptOffsets[id + 1u] = static_cast<std::uint32_t>(keptEdges.size());
    }
    const auto order = analysisOrder(graph, true);
    std::uint32_t mergeBlock = InvalidControlFlowId;
    if (inPlaceIntersections()) {
        FlatBitsets sets(count, ~std::uint64_t{0});
        for (std::uint32_t id = 0; id < count; ++id) {
            if (keptOffsets[id] == keptOffsets[id + 1u]) {
                sets.setOnly(id, id);
            }
        }
        std::vector<std::uint64_t> next(sets.words);
        for (bool changed = true; changed;) {
            changed = false;
            for (const auto blockId : order) {
                const auto begin = keptOffsets[blockId];
                const auto end = keptOffsets[blockId + 1u];
                if (begin == end) continue;
                std::memcpy(next.data(), sets.row(keptEdges[begin]), sets.words * sizeof(std::uint64_t));
                for (auto pos = begin + 1u; pos < end; ++pos) {
                    sets.intersectSlice(next.data(), sets.row(keptEdges[pos]));
                }
                FlatBitsets::addBit(next.data(), blockId);
                changed = sets.replaceRow(blockId, next.data()) || changed;
            }
        }
        mergeBlock = sets.nearestCommon(header.terminator.trueBlock, header.terminator.falseBlock);
    } else {
        std::vector<std::vector<std::uint32_t>> postDominators(count, allBlockIds(count));
        for (const auto& block : graph.blocks) {
            if (keptOffsets[block.id] == keptOffsets[block.id + 1u]) postDominators[block.id] = {block.id};
        }
        for (bool changed = true; changed;) {
            changed = false;
            for (const auto blockId : order) {
                const auto& block = graph.blocks[blockId];
                const auto begin = keptOffsets[block.id];
                const auto end = keptOffsets[block.id + 1u];
                if (begin == end) continue;
                auto next = postDominators[keptEdges[begin]];
                for (auto pos = begin + 1u; pos < end; ++pos) intersectAnalysisSet(next, postDominators[keptEdges[pos]]);
                addSortedUnique(next, block.id);
                if (next != postDominators[block.id]) {
                    replaceAnalysisSet(postDominators[block.id], std::move(next));
                    changed = true;
                }
            }
        }
        const auto common = intersectSorted(postDominators[header.terminator.trueBlock], postDominators[header.terminator.falseBlock]);
        const auto merge = std::find_if(common.begin(), common.end(), [&](std::uint32_t candidate) {
            return std::all_of(common.begin(), common.end(), [&](std::uint32_t other) { return contains(postDominators[candidate], other); });
        });
        if (merge != common.end()) {
            mergeBlock = *merge;
        }
    }
    if (mergeBlock == InvalidControlFlowId || mergeBlock == header.id) {
        return InvalidControlFlowId;
    }
    const auto inConstruct = [&](std::uint32_t blockId) {
        return blockId != mergeBlock && graph.Dominates(header.id, blockId) && !graph.Dominates(mergeBlock, blockId);
    };
    for (const auto& block : graph.blocks) {
        if (block.id == header.id || !inConstruct(block.id)) {
            continue;
        }
        for (const auto successor : block.successors) {
            if (successor != mergeBlock && !inConstruct(successor)) {
                return InvalidControlFlowId;
            }
        }
    }
    std::vector<std::uint8_t> reachedFromMerge(count, 0u);
    std::vector<std::uint32_t> reachPending = {mergeBlock};
    while (!reachPending.empty()) {
        const auto blockId = reachPending.back();
        reachPending.pop_back();
        if (reachedFromMerge[blockId]) {
            continue;
        }
        reachedFromMerge[blockId] = 1u;
        if (blockId == header.id) {
            return InvalidControlFlowId;
        }
        for (const auto successor : graph.FindBlock(blockId).successors) {
            if (!reachedFromMerge[successor]) {
                reachPending.push_back(successor);
            }
        }
    }
    for (const auto& block : graph.blocks) {
        if (block.id != header.id && reachedFromMerge[block.id] && inConstruct(block.id)) {
            return InvalidControlFlowId;
        }
    }
    return mergeBlock;
}

std::uint32_t iterationSelectionMerge(const ControlFlowGraph& graph, const NaturalLoop& loop, const BasicBlock& header, std::uint32_t join) {
    const auto count = static_cast<std::uint32_t>(graph.blocks.size());
    static const bool reuse = std::getenv("APS5_NO_PERF_ITERATION_SELECTION") == nullptr;
    const auto escapes = [&](std::uint32_t blockId) { return blockId == loop.continueBlock || blockId == loop.mergeBlock; };
    std::vector<std::uint8_t> joins(count, 0u);
    std::vector<std::uint32_t> pending = {join};
    joins[join] = 1u;
    while (!pending.empty()) {
        const auto blockId = pending.back();
        pending.pop_back();
        for (const auto predecessor : graph.FindBlock(blockId).predecessors) {
            if (!joins[predecessor] && !escapes(predecessor)) {
                joins[predecessor] = 1u;
                pending.push_back(predecessor);
            }
        }
    }
    const auto trueTarget = header.terminator.trueBlock;
    const auto falseTarget = header.terminator.falseBlock;
    if (!joins[trueTarget] || !joins[falseTarget]) {
        return InvalidControlFlowId;
    }
    const auto order = analysisOrder(graph, true);
    std::uint32_t mergeBlock = InvalidControlFlowId;
    if (reuse && inPlaceIntersections()) {
        FlatBitsets sets(count, ~std::uint64_t{0});
        sets.setOnly(join, join);
        std::vector<std::uint64_t> next(sets.words);
        for (bool changed = true; changed;) {
            changed = false;
            for (const auto blockId : order) {
                const auto& block = graph.blocks[blockId];
                if (!joins[block.id] || block.id == join) continue;
                bool seeded = false;
                for (const auto successor : block.successors) {
                    if (!joins[successor]) continue;
                    if (!seeded) {
                        std::memcpy(next.data(), sets.row(successor), sets.words * sizeof(std::uint64_t));
                        seeded = true;
                    } else {
                        sets.intersectSlice(next.data(), sets.row(successor));
                    }
                }
                if (!seeded) {
                    std::memset(next.data(), 0xff, sets.words * sizeof(std::uint64_t));
                    if (sets.words > 0u) next[sets.words - 1u] &= sets.tailMask;
                }
                FlatBitsets::addBit(next.data(), block.id);
                changed = sets.replaceRow(block.id, next.data()) || changed;
            }
        }
        mergeBlock = sets.nearestCommon(trueTarget, falseTarget);
    } else {
        std::vector<std::vector<std::uint32_t>> postDominators(count, allBlockIds(count));
        postDominators[join] = {join};
        for (bool changed = true; changed;) {
            changed = false;
            for (const auto blockId : order) {
                const auto& block = graph.blocks[blockId];
                if (!joins[block.id] || block.id == join) continue;
                bool seeded = !reuse;
                auto next = seeded ? allBlockIds(count) : std::vector<std::uint32_t>{};
                for (const auto successor : block.successors) {
                    if (joins[successor]) {
                        if (!seeded) {
                            next = postDominators[successor];
                            seeded = true;
                        } else if (reuse) {
                            intersectAnalysisSet(next, postDominators[successor]);
                        } else {
                            next = intersectSorted(next, postDominators[successor]);
                        }
                    }
                }
                if (!seeded) next = allBlockIds(count);
                if (reuse) addSortedUnique(next, block.id);
                else {
                    addUnique(next, block.id);
                    sortUnique(next);
                }
                if (next != postDominators[block.id]) {
                    if (reuse) replaceAnalysisSet(postDominators[block.id], std::move(next));
                    else postDominators[block.id] = std::move(next);
                    changed = true;
                }
            }
        }
        const auto common = intersectSorted(postDominators[trueTarget], postDominators[falseTarget]);
        const auto merge = std::find_if(common.begin(), common.end(), [&](std::uint32_t candidate) {
            return std::all_of(common.begin(), common.end(), [&](std::uint32_t other) { return contains(postDominators[candidate], other); });
        });
        if (merge != common.end()) {
            mergeBlock = *merge;
        }
    }
    if (mergeBlock == InvalidControlFlowId || mergeBlock == join || mergeBlock == header.id || !graph.Dominates(header.id, mergeBlock) || !isInsideLoopConstruct(graph, loop, mergeBlock)) {
        return InvalidControlFlowId;
    }
    return mergeBlock;
}

std::uint32_t findSelectionMergeWithLoop(const ControlFlowGraph& graph, const BasicBlock& block, const NaturalLoop* loop, bool routeLeavingExits, bool routeSharedExits) {
    const auto globalMerge = graph.FindNearestCommonPostDominator(block.terminator.trueBlock, block.terminator.falseBlock);
    const auto trueTarget = block.terminator.trueBlock;
    const auto falseTarget = block.terminator.falseBlock;
    if (loop == nullptr) {
        const bool globalMergeIsExit = globalMerge == InvalidControlFlowId || graph.FindBlock(globalMerge).successors.empty();
        if (globalMergeIsExit) {
            const bool falseReachesTrue = canReachBefore(graph, falseTarget, trueTarget, globalMerge);
            const bool trueReachesFalse = canReachBefore(graph, trueTarget, falseTarget, globalMerge);
            if (falseReachesTrue != trueReachesFalse) {
                return falseReachesTrue ? trueTarget : falseTarget;
            }
            if (globalMerge == InvalidControlFlowId) {
                if (isEnclosingLinearExit(graph, block.id, trueTarget)) {
                    return trueTarget;
                }
                if (isEnclosingLinearExit(graph, block.id, falseTarget)) {
                    return falseTarget;
                }
                if (graph.Dominates(block.id, falseTarget) && hasLinearPathToTerminal(graph, trueTarget)) {
                    return falseTarget;
                }
                if (graph.Dominates(block.id, trueTarget) && hasLinearPathToTerminal(graph, falseTarget)) {
                    return trueTarget;
                }
                return mergeBesideReturns(graph, block);
            }
        }
        return globalMerge;
    }

    if (routeSharedExits && reachesWithinIteration(graph, *loop, trueTarget, loop->continueBlock) && reachesWithinIteration(graph, *loop, falseTarget, loop->continueBlock)) {
        return joinWithinIteration(graph, *loop, trueTarget, falseTarget, loop->continueBlock);
    }
    if (isLoopControlGateway(graph, *loop, trueTarget) && graph.Dominates(block.id, trueTarget) && isInsideLoopConstruct(graph, *loop, falseTarget)) {
        return trueTarget;
    }
    if (isLoopControlGateway(graph, *loop, falseTarget) && graph.Dominates(block.id, falseTarget) && isInsideLoopConstruct(graph, *loop, trueTarget)) {
        return falseTarget;
    }
    const auto joinsAt = [&](std::uint32_t join, std::uint32_t other) {
        const auto& arm = graph.FindBlock(other);
        const bool armLeavesOrJoins = arm.terminator.kind == TerminatorKind::ConditionalBranch && arm.predecessors.size() == 1u && std::all_of(arm.successors.begin(), arm.successors.end(), [&](std::uint32_t successor) {
            return successor == join || successor == loop->continueBlock || successor == loop->mergeBlock;
        });
        return armLeavesOrJoins && isInsideLoopConstruct(graph, *loop, other) && isInsideLoopConstruct(graph, *loop, join) && graph.Dominates(block.id, join);
    };
    if (joinsAt(trueTarget, falseTarget)) {
        return trueTarget;
    }
    if (joinsAt(falseTarget, trueTarget)) {
        return falseTarget;
    }
    if (globalMerge != InvalidControlFlowId) {
        const bool trueJoins = reachesWithinIteration(graph, *loop, trueTarget, globalMerge);
        const bool falseJoins = reachesWithinIteration(graph, *loop, falseTarget, globalMerge);
        if (trueJoins != falseJoins) {
            return trueJoins ? trueTarget : falseTarget;
        }
        const auto escapesAround = [&](std::uint32_t arm) {
            return canReachBefore(graph, arm, loop->continueBlock, globalMerge) || canReachBefore(graph, arm, loop->mergeBlock, globalMerge);
        };
        if (trueJoins && !graph.Dominates(block.id, globalMerge) && (escapesAround(trueTarget) || escapesAround(falseTarget))) {
            if (const auto merge = iterationSelectionMerge(graph, *loop, block, globalMerge); merge != InvalidControlFlowId) {
                return merge;
            }
        }
    }
    return globalMerge;
}

std::uint32_t findSelectionMerge(const ControlFlowGraph& graph, const BasicBlock& block, bool routeLeavingExits = false, bool routeSharedExits = false) {
    return findSelectionMergeWithLoop(graph, block, findInnermostContainingLoop(graph, block.id), routeLeavingExits, routeSharedExits);
}

bool isInnermostLoopControlConditionalWithLoop(const ControlFlowGraph& graph, const BasicBlock& block, const NaturalLoop* loop) {
    if (block.terminator.kind != TerminatorKind::ConditionalBranch) {
        return false;
    }
    if (loop == nullptr || loop->mergeBlock == InvalidControlFlowId || loop->continueBlock == InvalidControlFlowId) {
        return false;
    }
    const auto trueTarget = block.terminator.trueBlock;
    const auto falseTarget = block.terminator.falseBlock;
    if (block.id == loop->continueBlock) {
        const auto isRepeatTarget = [&](std::uint32_t target) {
            return target == loop->headerBlock || target == loop->mergeBlock;
        };
        return isRepeatTarget(trueTarget) && isRepeatTarget(falseTarget);
    }
    const bool trueInBody = containsSorted(loop->blocks, trueTarget);
    const bool falseInBody = containsSorted(loop->blocks, falseTarget);
    if (trueInBody != falseInBody) {
        return true;
    }
    const auto isControlTarget = [&](std::uint32_t target) {
        return target == loop->mergeBlock || target == loop->continueBlock;
    };
    return (isControlTarget(trueTarget) && (isControlTarget(falseTarget) || isInsideLoopConstruct(graph, *loop, falseTarget))) || (isControlTarget(falseTarget) && isInsideLoopConstruct(graph, *loop, trueTarget));
}

std::uint32_t exitTailSelectionMergeWithLoop(const ControlFlowGraph& graph, const BasicBlock& block, const NaturalLoop* loop, bool privateTail) {
    if (block.terminator.kind != TerminatorKind::ConditionalBranch) {
        return InvalidControlFlowId;
    }
    if (loop == nullptr || loop->mergeBlock == InvalidControlFlowId || loop->continueBlock == InvalidControlFlowId || block.id == loop->continueBlock) {
        return InvalidControlFlowId;
    }
    const auto trueTarget = block.terminator.trueBlock;
    const auto falseTarget = block.terminator.falseBlock;
    const bool trueInBody = containsSorted(loop->blocks, trueTarget);
    if (trueInBody == containsSorted(loop->blocks, falseTarget)) {
        return InvalidControlFlowId;
    }
    const auto body = trueInBody ? trueTarget : falseTarget;
    const auto tail = trueInBody ? falseTarget : trueTarget;
    if (tail == loop->mergeBlock || tail == loop->continueBlock || body == loop->continueBlock || !isInsideLoopConstruct(graph, *loop, tail) || !graph.Dominates(block.id, body) || !graph.Dominates(block.id, tail) || (privateTail && reachesWithinIteration(graph, *loop, body, tail))) {
        return InvalidControlFlowId;
    }
    std::vector<std::uint32_t> pending{tail};
    std::vector<std::uint8_t> seen(graph.blocks.size(), 0u);
    while (!pending.empty()) {
        const auto blockId = pending.back();
        pending.pop_back();
        if (seen[blockId]) {
            continue;
        }
        seen[blockId] = 1u;
        for (const auto successor : graph.FindBlock(blockId).successors) {
            if (successor == loop->mergeBlock) {
                continue;
            }
            if (containsSorted(loop->blocks, successor) || !graph.Dominates(tail, successor) || !isInsideLoopConstruct(graph, *loop, successor)) {
                return InvalidControlFlowId;
            }
            pending.push_back(successor);
        }
    }
    return body;
}

bool isStructuredLoopExitWithLoop(const ControlFlowGraph& graph, const BasicBlock& block, const NaturalLoop* loop, bool privateTail) {
    if (!isInnermostLoopControlConditionalWithLoop(graph, block, loop)) {
        return false;
    }
    if (!privateTail) {
        return true;
    }
    const auto isControlTarget = [&](std::uint32_t target) {
        return target == loop->mergeBlock || target == loop->continueBlock || (block.id == loop->continueBlock && target == loop->headerBlock);
    };
    return isControlTarget(block.terminator.trueBlock) || isControlTarget(block.terminator.falseBlock) || exitTailSelectionMergeWithLoop(graph, block, loop, true) != InvalidControlFlowId;
}

bool isStructuredLoopExit(const ControlFlowGraph& graph, const BasicBlock& block, bool privateTail) {
    return isStructuredLoopExitWithLoop(graph, block, findInnermostContainingLoop(graph, block.id), privateTail);
}

bool mergeLeavesContainingLoop(const ControlFlowGraph& graph, std::uint32_t header, std::uint32_t merge) {
    for (const auto& loop : graph.naturalLoops) {
        if (loop.headerBlock != header && isInsideLoopConstruct(graph, loop, header) && !isInsideLoopConstruct(graph, loop, merge)) {
            return true;
        }
    }
    return false;
}

template <typename InConstruct>
bool splitSharedMergeBlock(ControlFlowGraph& graph, std::uint32_t merge, InConstruct inConstruct, bool forceSplit = false) {
    if (merge == InvalidControlFlowId || merge >= graph.blocks.size() || inConstruct(merge)) {
        return false;
    }

    const auto& mergeBlock = graph.FindBlock(merge);
    std::vector<std::uint32_t> constructPredecessors;
    bool hasExternalPredecessor = false;
    for (const auto predecessor : mergeBlock.predecessors) {
        if (inConstruct(predecessor)) {
            addUnique(constructPredecessors, predecessor);
        } else {
            hasExternalPredecessor = true;
        }
    }

    if (constructPredecessors.empty() || (!forceSplit && !hasExternalPredecessor)) {
        return false;
    }

    const auto syntheticMerge = appendSyntheticBranchBlock(graph, merge);
    auto& syntheticBlock = graph.FindBlock(syntheticMerge);
    syntheticBlock.predecessors = constructPredecessors;
    sortUnique(syntheticBlock.predecessors);

    for (const auto predecessor : constructPredecessors) {
        auto& block = graph.FindBlock(predecessor);
        replaceValue(block.successors, merge, syntheticMerge);
        replaceTerminatorTarget(block.terminator, merge, syntheticMerge);
    }

    auto& oldMerge = graph.FindBlock(merge);
    for (const auto predecessor : constructPredecessors) {
        removeValue(oldMerge.predecessors, predecessor);
    }
    addUnique(oldMerge.predecessors, syntheticMerge);
    sortUnique(oldMerge.predecessors);

    moveBlockBefore(graph, syntheticMerge, merge);
    return true;
}

bool splitSharedMergeBlock(ControlFlowGraph& graph, std::uint32_t merge, const std::vector<std::uint32_t>& constructBlocks, bool forceSplit = false) {
    return splitSharedMergeBlock(graph, merge, [&](std::uint32_t blockId) { return containsSorted(constructBlocks, blockId); }, forceSplit);
}

bool constructsFollowDominance(const ControlFlowGraph& graph) {
    if (!inPlaceIntersections() || !dominatorTrees() || graph.entryBlock >= graph.blocks.size() || reversePostOrder(graph).size() != graph.blocks.size()) {
        return false;
    }
    for (const auto& block : graph.blocks) {
        for (const auto successor : block.successors) {
            if (!containsSorted(graph.blocks[successor].predecessors, block.id)) {
                return false;
            }
        }
        for (const auto predecessor : block.predecessors) {
            if (!contains(graph.blocks[predecessor].successors, block.id)) {
                return false;
            }
        }
    }
    return true;
}

bool splitOneReturnJoin(ControlFlowGraph& graph, bool relaxReturnJoins) {
    const auto count = static_cast<std::uint32_t>(graph.blocks.size());
    std::vector<const NaturalLoop*> innermostLoop(count, nullptr);
    for (const auto& loop : graph.naturalLoops) {
        for (const auto id : loop.blocks) {
            if (id < count && (innermostLoop[id] == nullptr || loop.blocks.size() < innermostLoop[id]->blocks.size())) {
                innermostLoop[id] = &loop;
            }
        }
    }
    for (const auto& block : graph.blocks) {
        if (block.terminator.kind != TerminatorKind::ConditionalBranch || innermostLoop[block.id] != nullptr || findSelectionMergeWithLoop(graph, block, nullptr, false, false) != InvalidControlFlowId) {
            continue;
        }
        const auto returns = [&](std::uint32_t target) { return graph.Dominates(block.id, target) && hasLinearPathToTerminal(graph, target); };
        const auto joinsEnclosing = [&](std::uint32_t target) {
            const auto& predecessors = graph.FindBlock(target).predecessors;
            return !graph.Dominates(block.id, target) && (relaxReturnJoins || std::all_of(predecessors.begin(), predecessors.end(), [&](std::uint32_t predecessor) {
                return graph.Dominates(block.id, predecessor) || graph.Dominates(predecessor, block.id);
            }));
        };
        const auto trueTarget = block.terminator.trueBlock;
        const auto falseTarget = block.terminator.falseBlock;
        const auto join = returns(trueTarget) && joinsEnclosing(falseTarget) ? falseTarget : returns(falseTarget) && joinsEnclosing(trueTarget) ? trueTarget : InvalidControlFlowId;
        if (join != InvalidControlFlowId && splitSharedMergeBlock(graph, join, dominatedBlocks(graph, block.id, join))) {
            return true;
        }
    }
    return false;
}

bool splitOneLoopMerge(ControlFlowGraph& graph) {
    for (const auto& loop : graph.naturalLoops) {
        const auto constructBlocks = dominatedBlocks(graph, loop.headerBlock, loop.mergeBlock);
        const auto forceSplit = mergeLeavesContainingLoop(graph, loop.headerBlock, loop.mergeBlock);
        if (splitSharedMergeBlock(graph, loop.mergeBlock, constructBlocks, forceSplit)) {
            return true;
        }
    }
    return false;
}

constexpr std::uint32_t CloneWordLimit = 1024u;
constexpr std::uint32_t CloneWordFloor = 256u;
constexpr std::uint32_t CloneShareDivisor = 8u;
constexpr std::uint32_t CloneBudgetDivisor = 4u;
constexpr std::uint32_t SplitGrowthFactor = 16u;
constexpr std::uint32_t SplitGrowthFloor = 64u;

struct SplitBudget {
    std::uint32_t programWords = 0;
    std::uint32_t remainingCloneWords = 0;
    std::uint32_t remainingFallbackWords = 0;
    std::uint32_t nextGotoVariable = 0;
};

void redirectEdge(BasicBlock& block, std::uint32_t oldTarget, std::uint32_t newTarget) {
    replaceValue(block.successors, oldTarget, newTarget);
    replaceTerminatorTarget(block.terminator, oldTarget, newTarget);
    for (auto& target : block.terminator.indirectTargets) {
        if (target == oldTarget) {
            target = newTarget;
        }
    }
    for (auto& target : block.terminator.indirectSelectorTargets) {
        if (target == oldTarget) {
            target = newTarget;
        }
    }
}

std::vector<std::uint32_t> reversePostOrder(const ControlFlowGraph& graph) {
    const auto count = graph.blocks.size();
    std::vector<std::uint32_t> postOrder;
    postOrder.reserve(count);
    std::vector<std::uint8_t> visited(count, 0u);
    std::vector<std::pair<std::uint32_t, std::size_t>> stack;
    stack.reserve(std::min<std::size_t>(count, 64u));
    stack.emplace_back(graph.entryBlock, 0u);
    visited[graph.entryBlock] = 1u;
    while (!stack.empty()) {
        auto& [blockId, next] = stack.back();
        const auto& successors = graph.FindBlock(blockId).successors;
        if (next < successors.size()) {
            const auto successor = successors[next++];
            if (!visited[successor]) {
                visited[successor] = 1u;
                stack.emplace_back(successor, 0u);
            }
            continue;
        }
        postOrder.push_back(blockId);
        stack.pop_back();
    }
    std::reverse(postOrder.begin(), postOrder.end());
    return postOrder;
}

using Edge = std::pair<std::uint32_t, std::uint32_t>;

std::vector<std::uint32_t> reachableWithin(const ControlFlowGraph& graph, const std::vector<Edge>& entryEdges, const std::vector<std::uint8_t>& inRegionMark, std::uint32_t regionStamp) {
    const auto count = graph.blocks.size();
    std::vector<std::uint32_t> reached;
    std::vector<std::uint8_t> isReached(count, 0u);
    std::vector<std::uint32_t> pending;
    pending.reserve(entryEdges.size());
    for (const auto& edge : entryEdges) {
        pending.push_back(edge.second);
    }
    while (!pending.empty()) {
        const auto blockId = pending.back();
        pending.pop_back();
        if (isReached[blockId]) {
            continue;
        }
        isReached[blockId] = 1u;
        reached.push_back(blockId);
        for (const auto successor : graph.FindBlock(blockId).successors) {
            if (successor < count && inRegionMark[successor] == regionStamp) {
                pending.push_back(successor);
            }
        }
    }
    sortUnique(reached);
    return reached;
}

std::uint32_t estimatedSpirvWords(const ControlFlowGraph& graph, const std::vector<std::uint32_t>& blocks) {
    std::uint32_t words = 0;
    for (const auto blockId : blocks) {
        words += graph.FindBlock(blockId).estimatedSpirvWords;
    }
    return words;
}

std::string cloneCostRefusal(const SplitBudget& budget, std::uint32_t words) {
    const auto shareLimit = std::max(CloneWordFloor, budget.programWords / CloneShareDivisor);
    const auto prefix = "cloning an estimated " + std::to_string(words) + " SPIR-V words exceeds ";
    if (words > CloneWordLimit) {
        return prefix + "the clone limit of " + std::to_string(CloneWordLimit);
    }
    if (words > shareLimit) {
        return prefix + std::to_string(shareLimit) + ", the share of the program's " + std::to_string(budget.programWords) + " a clone may take";
    }
    if (words > budget.remainingCloneWords) {
        return prefix + "the remaining clone budget of " + std::to_string(budget.remainingCloneWords);
    }
    return {};
}

std::string cloneRefusal(const ControlFlowGraph& graph, std::uint32_t header, const std::vector<std::uint32_t>& blocks) {
    const auto count = graph.blocks.size();
    std::vector<std::uint8_t> inBlocks(count, 0u);
    for (const auto blockId : blocks) {
        const auto& block = graph.FindBlock(blockId);
        if (blockId < count) {
            inBlocks[blockId] = 1u;
        }
        if (graph.Dominates(blockId, header)) {
            return "the region wraps around to dominating block " + std::to_string(blockId);
        }
        if (block.terminator.kind == TerminatorKind::IndirectBranch || block.terminator.kind == TerminatorKind::Unsupported) {
            return "block " + std::to_string(blockId) + " ends in an indirect or unsupported branch";
        }
    }
    for (const auto& loop : graph.naturalLoops) {
        const bool headerCloned = loop.headerBlock < count && inBlocks[loop.headerBlock] != 0u;
        for (const auto member : loop.blocks) {
            if (headerCloned && (member >= count || inBlocks[member] == 0u)) {
                return "loop " + std::to_string(loop.headerBlock) + " would be cloned without its body block " + std::to_string(member);
            }
        }
        if (!headerCloned && loop.continueBlock < count && inBlocks[loop.continueBlock] != 0u) {
            return "the continue block " + std::to_string(loop.continueBlock) + " of loop " + std::to_string(loop.headerBlock) + " would be cloned without its header";
        }
    }
    return {};
}

void cloneBlocks(ControlFlowGraph& graph, const std::vector<std::uint32_t>& blocks, const std::vector<Edge>& entryEdges) {
    const auto origCount = static_cast<std::uint32_t>(graph.blocks.size());
    std::vector<std::uint32_t> cloneOf(origCount, InvalidControlFlowId);
    std::uint32_t nextCloneId = origCount;
    for (const auto blockId : blocks) {
        if (blockId < origCount && cloneOf[blockId] == InvalidControlFlowId) {
            cloneOf[blockId] = nextCloneId++;
        }
    }
    const auto remapTarget = [&](std::uint32_t target) {
        return target < origCount && cloneOf[target] != InvalidControlFlowId ? cloneOf[target] : target;
    };
    std::vector<BasicBlock> clones;
    clones.reserve(blocks.size());
    for (const auto blockId : blocks) {
        BasicBlock copy = graph.FindBlock(blockId);
        copy.id = cloneOf[blockId];
        copy.predecessors.clear();
        copy.dominators.clear();
        copy.postDominators.clear();
        copy.immediatePostDominator = InvalidControlFlowId;
        bool succChanged = false;
        for (auto& successor : copy.successors) {
            const auto mapped = remapTarget(successor);
            if (mapped != successor) {
                successor = mapped;
                succChanged = true;
            }
        }
        if (succChanged) {
            sortUnique(copy.successors);
        }
        copy.terminator.trueBlock = remapTarget(copy.terminator.trueBlock);
        copy.terminator.falseBlock = remapTarget(copy.terminator.falseBlock);
        for (auto& target : copy.terminator.indirectTargets) {
            target = remapTarget(target);
        }
        for (auto& target : copy.terminator.indirectSelectorTargets) {
            target = remapTarget(target);
        }
        clones.push_back(std::move(copy));
    }
    for (auto& clone : clones) {
        graph.blocks.push_back(std::move(clone));
    }
    for (const auto& [predecessor, entry] : entryEdges) {
        redirectEdge(graph.FindBlock(predecessor), entry, cloneOf[entry]);
    }
    rebuildPredecessors(graph);

    const auto firstClone = origCount;
    const auto rpo = reversePostOrder(graph);
    std::vector<std::uint32_t> order;
    order.reserve(graph.blocks.size());
    for (std::uint32_t blockId = 0; blockId < firstClone; ++blockId) {
        order.push_back(blockId);
    }
    for (const auto blockId : rpo) {
        if (blockId >= firstClone) {
            order.push_back(blockId);
        }
    }
    if (order.size() != graph.blocks.size()) {
        throw std::runtime_error("a cloned control flow block is unreachable");
    }
    std::vector<BasicBlock> ordered;
    ordered.reserve(order.size());
    for (const auto blockId : order) {
        ordered.push_back(std::move(graph.blocks[blockId]));
    }
    applyBlockOrder(graph, std::move(ordered));
}

bool privatizeOneSharedReturn(ControlFlowGraph& graph) {
    for (const auto& block : graph.blocks) {
        if (!block.successors.empty() || block.terminator.kind != TerminatorKind::Return || block.predecessors.size() < 2u || block.estimatedSpirvWords > CloneWordFloor) {
            continue;
        }
        for (const auto predecessor : block.predecessors) {
            const auto& from = graph.FindBlock(predecessor);
            if (from.terminator.kind != TerminatorKind::ConditionalBranch || findInnermostContainingLoop(graph, predecessor) != nullptr) {
                continue;
            }
            const auto shared = block.id;
            cloneBlocks(graph, {shared}, {{predecessor, shared}});
            return true;
        }
    }
    return false;
}

std::optional<ControlFlowGraph> privatizeMergeTail(const ControlFlowGraph& graph, std::uint32_t header, std::uint32_t merge, std::uint32_t& cost, const std::function<void(ControlFlowGraph&)>& recompute) {
    const auto& headerBlock = graph.FindBlock(header);
    if ((headerBlock.terminator.trueBlock != merge && headerBlock.terminator.falseBlock != merge) || graph.FindBlock(merge).predecessors.size() < 2u || !hasLinearPathToTerminal(graph, merge)) {
        return std::nullopt;
    }
    const auto tail = linearTail(graph, merge);
    if (!cloneRefusal(graph, header, tail).empty()) {
        return std::nullopt;
    }
    auto candidate = graph;
    cloneBlocks(candidate, tail, {{header, merge}});
    recompute(candidate);
    if (candidate.irreducible || findSelectionMerge(candidate, candidate.FindBlock(header)) == InvalidControlFlowId) {
        return std::nullopt;
    }
    cost = estimatedSpirvWords(graph, tail);
    return candidate;
}

std::vector<Edge> loopEdges(const ControlFlowGraph& graph) {
    std::vector<Edge> edges;
    for (const auto& loop : graph.naturalLoops) {
        edges.emplace_back(loop.headerBlock, loop.latchBlock);
    }
    std::sort(edges.begin(), edges.end());
    return edges;
}

std::string junctionRefusal(const ControlFlowGraph& graph, std::uint32_t header, const std::vector<std::uint32_t>& entered, const std::vector<Edge>& routed) {
    for (const auto blockId : entered) {
        if (graph.Dominates(blockId, header)) {
            return "the region wraps around to dominating block " + std::to_string(blockId);
        }
    }
    for (const auto& [source, target] : routed) {
        const auto kind = graph.FindBlock(source).terminator.kind;
        if (kind != TerminatorKind::Branch && kind != TerminatorKind::ConditionalBranch) {
            return "block " + std::to_string(source) + " ends in an indirect or unsupported branch";
        }
        if (graph.Dominates(target, source)) {
            return "the edge from block " + std::to_string(source) + " to block " + std::to_string(target) + " is a back edge";
        }
    }
    return {};
}

std::uint32_t appendRouteBlock(ControlFlowGraph& graph, std::uint32_t positionBlock) {
    const auto& position = graph.FindBlock(positionBlock);
    BasicBlock block;
    block.id = static_cast<std::uint32_t>(graph.blocks.size());
    block.startProgramCounter = position.startProgramCounter;
    block.endProgramCounter = position.startProgramCounter;
    block.instructionBegin = position.instructionBegin;
    block.instructionEnd = position.instructionBegin;
    graph.blocks.push_back(std::move(block));
    return graph.blocks.back().id;
}

void setBranch(BasicBlock& block, std::uint32_t target) {
    block.successors = {target};
    block.terminator.kind = TerminatorKind::Branch;
    block.terminator.condition = BranchCondition::Always;
    block.terminator.trueBlock = target;
}

std::uint32_t appendAssignmentBlock(ControlFlowGraph& graph, std::uint32_t positionBlock, std::uint32_t target, std::uint32_t variable, std::int32_t value) {
    const auto assignment = appendRouteBlock(graph, positionBlock);
    auto& block = graph.FindBlock(assignment);
    setBranch(block, target);
    block.terminator.gotoVariable = variable;
    block.terminator.gotoValue = value;
    return assignment;
}

std::uint32_t appendJunction(ControlFlowGraph& graph, const std::vector<std::uint32_t>& targets, std::uint32_t firstVariable) {
    auto next = targets.back();
    for (auto index = static_cast<std::uint32_t>(targets.size() - 1u); index-- > 0u;) {
        const auto dispatch = appendRouteBlock(graph, targets[index]);
        auto& block = graph.FindBlock(dispatch);
        block.successors = {targets[index], next};
        block.terminator.kind = TerminatorKind::ConditionalBranch;
        block.terminator.condition = BranchCondition::GotoVariable;
        block.terminator.trueBlock = targets[index];
        block.terminator.falseBlock = next;
        block.terminator.gotoVariable = firstVariable + index;
        next = dispatch;
    }
    const auto junction = appendRouteBlock(graph, targets.front());
    setBranch(graph.FindBlock(junction), next);
    return junction;
}

std::optional<ControlFlowGraph> routeThroughJunction(const ControlFlowGraph& graph, std::uint32_t header, std::uint32_t merge, const std::vector<std::uint32_t>& region, const std::vector<std::uint32_t>& entered, const std::vector<Edge>& entryEdges, SplitBudget& budget, const std::function<void(ControlFlowGraph&)>& recompute, std::string& refusal) {
    const auto count = graph.blocks.size();
    std::vector<std::uint8_t> inEntered(count, 0u);
    for (const auto id : entered) {
        if (id < count) {
            inEntered[id] = 1u;
        }
    }
    std::vector<Edge> routed = entryEdges;
    std::vector<std::uint32_t> sources = {header};
    for (const auto member : region) {
        if (member >= count || !inEntered[member]) {
            sources.push_back(member);
        }
    }
    for (const auto source : sources) {
        for (const auto successor : graph.FindBlock(source).successors) {
            if (successor == merge || (successor < count && inEntered[successor])) {
                routed.emplace_back(source, successor);
            }
        }
    }
    refusal = junctionRefusal(graph, header, entered, routed);
    if (!refusal.empty()) {
        return std::nullopt;
    }

    const auto order = reversePostOrder(graph);
    std::vector<std::uint32_t> rpoRank(count, InvalidControlFlowId);
    for (std::uint32_t i = 0; i < order.size(); ++i) {
        rpoRank[order[i]] = i;
    }
    std::vector<std::uint32_t> targets;
    bool reachesMerge = false;
    for (const auto& edge : routed) {
        if (edge.second == merge) {
            reachesMerge = true;
        } else {
            addUnique(targets, edge.second);
        }
    }
    std::sort(targets.begin(), targets.end(), [&](std::uint32_t lhs, std::uint32_t rhs) { return rpoRank[lhs] < rpoRank[rhs]; });
    if (reachesMerge) {
        targets.push_back(merge);
    }

    auto candidate = graph;
    const auto variableCount = static_cast<std::uint32_t>(targets.size() - 1u);
    const auto firstVariable = budget.nextGotoVariable;
    const auto junction = appendJunction(candidate, targets, firstVariable);
    for (const auto& [source, target] : routed) {
        const auto targetIndex = static_cast<std::uint32_t>(std::distance(targets.begin(), std::find(targets.begin(), targets.end(), target)));
        auto entry = junction;
        for (auto index = std::min(targetIndex + 1u, variableCount); index-- > 0u;) {
            entry = appendAssignmentBlock(candidate, target, entry, firstVariable + index, index == targetIndex ? 1 : 0);
        }
        redirectEdge(candidate.FindBlock(source), target, entry);
    }
    rebuildPredecessors(candidate);
    recompute(candidate);
    if (candidate.irreducible || candidate.unsupported) {
        refusal = "routing through a junction would make the graph irreducible";
        return std::nullopt;
    }
    if (loopEdges(candidate) != loopEdges(graph)) {
        refusal = "routing through a junction would change the natural loops";
        return std::nullopt;
    }
    budget.nextGotoVariable += variableCount;
    return candidate;
}

std::uint32_t nextGotoVariable(const ControlFlowGraph& graph) {
    std::uint32_t next = 0;
    for (const auto& block : graph.blocks) {
        if (block.terminator.gotoVariable != InvalidControlFlowId) {
            next = std::max(next, block.terminator.gotoVariable + 1u);
        }
    }
    return next;
}

bool hasSharedExitSelection(const ControlFlowGraph& graph, const NaturalLoop& loop) {
    for (const auto id : loop.blocks) {
        const auto& block = graph.FindBlock(id);
        if (block.terminator.kind != TerminatorKind::ConditionalBranch) continue;
        const auto globalMerge = graph.FindNearestCommonPostDominator(block.terminator.trueBlock, block.terminator.falseBlock);
        if (globalMerge != InvalidControlFlowId && isInsideLoopConstruct(graph, loop, globalMerge)) continue;
        for (const auto exit : loop.exitBlocks) {
            const auto& forwarder = graph.FindBlock(exit);
            if (forwarder.instructionBegin == forwarder.instructionEnd && forwarder.terminator.kind == TerminatorKind::Branch && forwarder.terminator.gotoVariable != InvalidControlFlowId && forwarder.terminator.trueBlock == loop.mergeBlock) continue;
            if (exit != loop.mergeBlock && graph.Dominates(block.id, exit) && reachesWithinIteration(graph, loop, block.terminator.trueBlock, exit) && reachesWithinIteration(graph, loop, block.terminator.falseBlock, exit)) return true;
        }
    }
    return false;
}

bool exitsLeaveConstruct(const ControlFlowGraph& graph, const NaturalLoop& loop) {
    std::vector<bool> visited(graph.blocks.size(), false);
    std::vector<std::uint32_t> pending;
    pending.insert(pending.end(), loop.exitBlocks.begin(), loop.exitBlocks.end());
    while (!pending.empty()) {
        const auto blockId = pending.back();
        pending.pop_back();
        if (blockId == loop.mergeBlock || visited[blockId]) {
            continue;
        }
        if (!graph.Dominates(loop.headerBlock, blockId)) {
            return true;
        }
        visited[blockId] = true;
        const auto& successors = graph.FindBlock(blockId).successors;
        pending.insert(pending.end(), successors.begin(), successors.end());
    }
    return false;
}

std::optional<ControlFlowGraph> routeLoopExits(const ControlFlowGraph& graph, const NaturalLoop& loop, const std::function<void(ControlFlowGraph&)>& recompute, std::string& refusal) {
    std::vector<Edge> exits;
    for (const auto member : loop.blocks) {
        const auto& block = graph.FindBlock(member);
        for (const auto successor : block.successors) {
            if (containsSorted(loop.blocks, successor)) {
                continue;
            }
            if (block.terminator.kind != TerminatorKind::Branch && block.terminator.kind != TerminatorKind::ConditionalBranch) {
                refusal = "block " + std::to_string(member) + " ends in an indirect or unsupported branch";
                return std::nullopt;
            }
            exits.emplace_back(member, successor);
        }
    }

    const auto order = reversePostOrder(graph);
    std::vector<std::uint32_t> rpoRank(graph.blocks.size(), InvalidControlFlowId);
    for (std::uint32_t i = 0; i < order.size(); ++i) {
        rpoRank[order[i]] = i;
    }
    std::vector<std::uint32_t> targets;
    for (const auto& edge : exits) {
        addUnique(targets, edge.second);
    }
    std::sort(targets.begin(), targets.end(), [&](std::uint32_t lhs, std::uint32_t rhs) { return rpoRank[lhs] < rpoRank[rhs]; });
    const auto latchExit = std::find_if(exits.begin(), exits.end(), [&](const Edge& edge) { return edge.first == loop.latchBlock; });
    const auto fallback = latchExit != exits.end() ? latchExit->second : targets.back();
    targets.erase(std::find(targets.begin(), targets.end(), fallback));
    targets.push_back(fallback);

    auto candidate = graph;
    const auto firstVariable = nextGotoVariable(graph);
    const auto variableCount = static_cast<std::uint32_t>(targets.size() - 1u);
    const auto junction = appendJunction(candidate, targets, firstVariable);

    auto entry = loop.headerBlock;
    for (auto index = variableCount; index-- > 0u;) {
        entry = appendAssignmentBlock(candidate, loop.headerBlock, entry, firstVariable + index, 0);
    }
    for (const auto predecessor : graph.FindBlock(loop.headerBlock).predecessors) {
        if (!containsSorted(loop.blocks, predecessor)) {
            redirectEdge(candidate.FindBlock(predecessor), loop.headerBlock, entry);
        }
    }
    if (candidate.entryBlock == loop.headerBlock) {
        candidate.entryBlock = entry;
    }

    for (const auto& [source, target] : exits) {
        const auto index = static_cast<std::uint32_t>(std::distance(targets.begin(), std::find(targets.begin(), targets.end(), target)));
        const auto exit = index == variableCount ? junction : appendAssignmentBlock(candidate, target, junction, firstVariable + index, 1);
        redirectEdge(candidate.FindBlock(source), target, exit);
    }
    rebuildPredecessors(candidate);
    recompute(candidate);
    if (candidate.irreducible || candidate.unsupported) {
        refusal = "routing its exits through one block would make the graph irreducible";
        return std::nullopt;
    }
    if (loopEdges(candidate) != loopEdges(graph)) {
        refusal = "routing its exits through one block would change the natural loops";
        return std::nullopt;
    }
    const auto routed = std::find_if(candidate.naturalLoops.begin(), candidate.naturalLoops.end(), [&](const NaturalLoop& value) { return value.headerBlock == loop.headerBlock; });
    if (routed == candidate.naturalLoops.end() || routed->mergeBlock != junction) {
        refusal = "routing its exits through one block does not make that block its merge";
        return std::nullopt;
    }
    return candidate;
}

bool structurizeEnteredRegion(ControlFlowGraph& graph, std::uint32_t header, std::uint32_t merge, const std::vector<std::uint32_t>& region, const std::vector<Edge>& entryEdges, const std::vector<std::uint8_t>& regionMark, std::uint32_t regionStamp, SplitBudget& budget, const std::function<void(ControlFlowGraph&)>& recompute) {
    if (entryEdges.empty()) {
        return false;
    }
    const auto entered = reachableWithin(graph, entryEdges, regionMark, regionStamp);
    const auto enteredWords = estimatedSpirvWords(graph, entered);
    const auto structuralReason = cloneRefusal(graph, header, entered);
    auto cloneReason = structuralReason.empty() ? cloneCostRefusal(budget, enteredWords) : structuralReason;

    std::uint32_t tailWords = 0;
    if (auto privatized = privatizeMergeTail(graph, header, merge, tailWords, recompute); privatized && cloneCostRefusal(budget, tailWords).empty() && (!cloneReason.empty() || tailWords <= enteredWords)) {
        budget.remainingCloneWords -= tailWords;
        budget.remainingFallbackWords -= std::min(tailWords, budget.remainingFallbackWords);
        graph = std::move(*privatized);
        return true;
    }
    if (cloneReason.empty()) {
        budget.remainingCloneWords -= enteredWords;
        budget.remainingFallbackWords -= std::min(enteredWords, budget.remainingFallbackWords);
        cloneBlocks(graph, entered, entryEdges);
        return true;
    }
    std::string junctionReason;
    if (auto routed = routeThroughJunction(graph, header, merge, region, entered, entryEdges, budget, recompute, junctionReason)) {
        graph = std::move(*routed);
        return true;
    }
    if (structuralReason.empty() && enteredWords <= budget.remainingFallbackWords) {
        budget.remainingFallbackWords -= enteredWords;
        cloneBlocks(graph, entered, entryEdges);
        return true;
    }
    if (structuralReason.empty()) {
        cloneReason += " and the fallback budget of " + std::to_string(budget.remainingFallbackWords);
    }
    throw std::runtime_error("selection header block " + std::to_string(header) + " has externally entered region block " + std::to_string(entryEdges.front().second) + " (from block " + std::to_string(entryEdges.front().first) + "): " + cloneReason + "; " + junctionReason);
}

bool splitOneSelectionMerge(ControlFlowGraph& graph, SplitBudget& budget, const std::function<void(ControlFlowGraph&)>& recompute, bool routeLeavingExits, bool routeSharedExits) {
    const auto count = static_cast<std::uint32_t>(graph.blocks.size());
    std::vector<std::uint8_t> isLoopHeader(count, 0u);
    std::vector<const NaturalLoop*> innermostLoop(count, nullptr);
    for (const auto& loop : graph.naturalLoops) {
        if (loop.headerBlock < count) {
            isLoopHeader[loop.headerBlock] = 1u;
        }
        for (const auto id : loop.blocks) {
            if (id < count && (innermostLoop[id] == nullptr || loop.blocks.size() < innermostLoop[id]->blocks.size())) {
                innermostLoop[id] = &loop;
            }
        }
    }

    std::vector<std::uint32_t> selectionHeaders;
    selectionHeaders.reserve(count);
    for (const auto& block : graph.blocks) {
        if (block.terminator.kind == TerminatorKind::ConditionalBranch && !isLoopHeader[block.id]) {
            selectionHeaders.push_back(block.id);
        }
    }
    const bool dominanceConstructs = constructsFollowDominance(graph);
    std::sort(selectionHeaders.begin(), selectionHeaders.end(), [&](std::uint32_t lhs, std::uint32_t rhs) {
        const auto lhsDepth = graph.FindBlock(lhs).dominators.size();
        const auto rhsDepth = graph.FindBlock(rhs).dominators.size();
        return lhsDepth != rhsDepth ? lhsDepth > rhsDepth : lhs < rhs;
    });

    std::vector<std::uint32_t> regionMark(count, 0u);
    std::uint32_t stamp = 0u;
    std::vector<std::uint32_t> pending;
    std::vector<std::uint32_t> region;
    std::vector<Edge> entryEdges;
    std::vector<std::uint8_t> regionBytes;

    for (const auto blockId : selectionHeaders) {
        const auto& block = graph.FindBlock(blockId);
        const auto* loop = innermostLoop[blockId];
        if (isStructuredLoopExitWithLoop(graph, block, loop, routeLeavingExits)) {
            continue;
        }

        const auto merge = findSelectionMergeWithLoop(graph, block, loop, routeLeavingExits, routeSharedExits);
        if (merge == InvalidControlFlowId) {
            continue;
        }

        ++stamp;
        if (stamp == 0u) {
            std::fill(regionMark.begin(), regionMark.end(), 0u);
            stamp = 1u;
        }
        region.clear();
        pending.clear();
        pending.push_back(block.terminator.trueBlock);
        pending.push_back(block.terminator.falseBlock);
        while (!pending.empty()) {
            const auto memberId = pending.back();
            pending.pop_back();
            if (memberId == merge || (memberId < count && regionMark[memberId] == stamp) || (loop != nullptr && (memberId == loop->mergeBlock || memberId == loop->continueBlock))) {
                continue;
            }
            const auto& memberBlock = graph.FindBlock(memberId);
            regionMark[memberId] = stamp;
            region.push_back(memberId);
            pending.insert(pending.end(), memberBlock.successors.begin(), memberBlock.successors.end());
        }

        bool hasExternalEntry = false;
        for (const auto member : region) {
            for (const auto predecessor : graph.FindBlock(member).predecessors) {
                if (predecessor != blockId && (predecessor >= count || regionMark[predecessor] != stamp)) {
                    hasExternalEntry = true;
                    break;
                }
            }
            if (hasExternalEntry) {
                break;
            }
        }
        if (hasExternalEntry) {
            std::sort(region.begin(), region.end());
            entryEdges.clear();
            regionBytes.assign(count, 0u);
            for (const auto member : region) {
                if (member < count) {
                    regionBytes[member] = 1u;
                }
                for (const auto predecessor : graph.FindBlock(member).predecessors) {
                    if (predecessor == blockId || (predecessor < count && regionMark[predecessor] == stamp)) {
                        continue;
                    }
                    if (graph.Dominates(member, predecessor)) {
                        throw std::runtime_error("selection header block " + std::to_string(blockId) + " region block " + std::to_string(member) + " is entered by a back edge from block " + std::to_string(predecessor));
                    }
                    entryEdges.emplace_back(predecessor, member);
                }
            }
            if (structurizeEnteredRegion(graph, blockId, merge, region, entryEdges, regionBytes, 1u, budget, recompute)) {
                return true;
            }
        }

        if (dominanceConstructs && merge != blockId && graph.Dominates(blockId, blockId) && !graph.Dominates(merge, blockId)) {
            const auto inConstruct = [&](std::uint32_t member) { return member != merge && graph.Dominates(blockId, member) && !graph.Dominates(merge, member); };
            if (splitSharedMergeBlock(graph, merge, inConstruct, mergeLeavesContainingLoop(graph, blockId, merge))) {
                return true;
            }
            continue;
        }
        const auto constructBlocks = dominatedBlocks(graph, blockId, merge);
        const auto forceSplit = mergeLeavesContainingLoop(graph, blockId, merge);
        if (splitSharedMergeBlock(graph, merge, constructBlocks, forceSplit)) {
            return true;
        }
    }
    return false;
}

std::vector<std::uint32_t> naturalLoopBody(const ControlFlowGraph& graph, std::uint32_t headerBlock, std::uint32_t latchBlock, bool& natural) {
    std::vector<std::uint32_t> body;
    std::vector<bool> inBody(graph.blocks.size(), false);
    std::vector<std::uint32_t> stack;
    natural = true;
    addUnique(body, headerBlock);
    addUnique(body, latchBlock);
    inBody[headerBlock] = true;
    inBody[latchBlock] = true;
    if (latchBlock != headerBlock) {
        stack.push_back(latchBlock);
    }

    while (!stack.empty()) {
        const auto blockId = stack.back();
        stack.pop_back();
        const auto& block = graph.FindBlock(blockId);
        for (const auto predecessor : block.predecessors) {
            if (!graph.Dominates(headerBlock, predecessor)) {
                natural = false;
            }
            if (!inBody[predecessor]) {
                inBody[predecessor] = true;
                body.push_back(predecessor);
                if (predecessor != headerBlock) {
                    stack.push_back(predecessor);
                }
            }
        }
    }

    sortUnique(body);
    return body;
}

struct TarjanState {
    const ControlFlowGraph* graph = nullptr;
    std::uint32_t nextIndex = 0;
    std::vector<std::uint32_t> index;
    std::vector<std::uint32_t> lowlink;
    std::vector<std::uint8_t> onStack;
    std::vector<std::uint32_t> componentMark;
    std::uint32_t markStamp = 0;
    std::vector<std::uint32_t> stack;
    std::vector<StronglyConnectedComponent> components;
};

void emitComponent(TarjanState& state, std::uint32_t blockId) {
    StronglyConnectedComponent component;
    for (;;) {
        const auto member = state.stack.back();
        state.stack.pop_back();
        state.onStack[member] = 0u;
        component.blocks.push_back(member);
        if (member == blockId) {
            break;
        }
    }
    if (component.blocks.size() == 1u) {
        const auto member = component.blocks.front();
        const auto& memberBlock = state.graph->FindBlock(member);
        const bool cyclic = contains(memberBlock.successors, member);
        for (const auto predecessor : memberBlock.predecessors) {
            if (predecessor != member) {
                component.entryBlocks.push_back(member);
                break;
            }
        }
        component.irreducible = cyclic && component.entryBlocks.size() > 1u;
        state.components.push_back(std::move(component));
        return;
    }
    sortUnique(component.blocks);
    ++state.markStamp;
    for (const auto member : component.blocks) {
        state.componentMark[member] = state.markStamp;
    }
    for (const auto member : component.blocks) {
        const auto& memberBlock = state.graph->FindBlock(member);
        for (const auto predecessor : memberBlock.predecessors) {
            if (predecessor >= state.componentMark.size() || state.componentMark[predecessor] != state.markStamp) {
                component.entryBlocks.push_back(member);
                break;
            }
        }
    }
    component.irreducible = component.entryBlocks.size() > 1u;
    state.components.push_back(std::move(component));
}

void tarjanVisit(TarjanState& state, std::uint32_t root) {
    struct Frame {
        std::uint32_t blockId;
        const std::vector<std::uint32_t>* successors;
        std::size_t next;
    };
    std::vector<Frame> work;
    work.reserve(32u);
    const auto enter = [&](std::uint32_t blockId) {
        state.index[blockId] = state.nextIndex;
        state.lowlink[blockId] = state.nextIndex;
        ++state.nextIndex;
        state.stack.push_back(blockId);
        state.onStack[blockId] = 1u;
        work.push_back({blockId, &state.graph->FindBlock(blockId).successors, 0u});
    };
    enter(root);
    while (!work.empty()) {
        auto& frame = work.back();
        const auto blockId = frame.blockId;
        if (frame.next < frame.successors->size()) {
            const auto successor = (*frame.successors)[frame.next++];
            if (state.index[successor] == InvalidControlFlowId) {
                enter(successor);
            } else if (state.onStack[successor]) {
                state.lowlink[blockId] = std::min(state.lowlink[blockId], state.index[successor]);
            }
            continue;
        }
        work.pop_back();
        if (!work.empty()) {
            auto& parent = state.lowlink[work.back().blockId];
            parent = std::min(parent, state.lowlink[blockId]);
        }
        if (state.lowlink[blockId] == state.index[blockId]) {
            emitComponent(state, blockId);
        }
    }
}

bool forcedFlagStructurization() {
    static const bool forced = std::getenv("APS5_FORCE_STRUCTURIZER_FALLBACK") != nullptr;
    return forced;
}

std::vector<std::uint32_t> terminatorTargets(const Terminator& terminator) {
    if (terminator.kind == TerminatorKind::Branch) {
        return {terminator.trueBlock};
    }
    if (terminator.kind == TerminatorKind::ConditionalBranch) {
        return {terminator.trueBlock, terminator.falseBlock};
    }
    return {};
}

bool supportsFlagStructurization(const ControlFlowGraph& graph) {
    const auto count = graph.blocks.size();
    if (graph.unsupported || graph.entryBlock >= count) {
        return false;
    }
    for (std::uint32_t id = 0; id < count; ++id) {
        const auto& block = graph.blocks[id];
        const auto kind = block.terminator.kind;
        if (block.id != id || (kind != TerminatorKind::Branch && kind != TerminatorKind::ConditionalBranch && kind != TerminatorKind::Return)) {
            return false;
        }
        const auto targets = terminatorTargets(block.terminator);
        if (std::any_of(targets.begin(), targets.end(), [&](std::uint32_t target) { return target >= count; })) {
            return false;
        }
    }
    return true;
}

struct FlagEmission {
    ControlFlowGraph* graph = nullptr;
    std::uint32_t entryBlock = InvalidControlFlowId;
    std::uint32_t firstVariable = 0;
    std::uint32_t nextVariable = 0;
    std::vector<std::vector<std::uint32_t>> targets;
    std::vector<std::vector<std::uint32_t>> successors;
    std::vector<std::vector<std::uint32_t>> predecessors;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> openLoops;
    std::vector<std::uint32_t> order;
    std::vector<std::uint32_t> fallthroughs;
};

std::vector<std::vector<std::uint32_t>> orderedComponents(const FlagEmission& emission, const std::vector<std::uint32_t>& members) {
    const auto count = emission.successors.size();
    std::vector<bool> inside(count, false);
    for (const auto member : members) {
        inside[member] = true;
    }
    std::vector<std::uint32_t> index(count, InvalidControlFlowId);
    std::vector<std::uint32_t> lowlink(count, InvalidControlFlowId);
    std::vector<std::uint32_t> componentOf(count, InvalidControlFlowId);
    std::vector<bool> onStack(count, false);
    std::vector<std::uint32_t> stack;
    std::vector<std::pair<std::uint32_t, std::size_t>> work;
    std::vector<std::vector<std::uint32_t>> components;
    std::uint32_t nextIndex = 0;
    const auto visit = [&](std::uint32_t blockId) {
        index[blockId] = nextIndex;
        lowlink[blockId] = nextIndex;
        ++nextIndex;
        stack.push_back(blockId);
        onStack[blockId] = true;
        work.emplace_back(blockId, 0u);
    };
    for (const auto root : members) {
        if (index[root] != InvalidControlFlowId) {
            continue;
        }
        visit(root);
        while (!work.empty()) {
            const auto blockId = work.back().first;
            const auto& successors = emission.successors[blockId];
            if (work.back().second < successors.size()) {
                const auto successor = successors[work.back().second++];
                if (!inside[successor]) {
                    continue;
                }
                if (index[successor] == InvalidControlFlowId) {
                    visit(successor);
                } else if (onStack[successor]) {
                    lowlink[blockId] = std::min(lowlink[blockId], index[successor]);
                }
                continue;
            }
            work.pop_back();
            if (!work.empty()) {
                auto& parent = lowlink[work.back().first];
                parent = std::min(parent, lowlink[blockId]);
            }
            if (lowlink[blockId] != index[blockId]) {
                continue;
            }
            std::vector<std::uint32_t> component;
            for (;;) {
                const auto member = stack.back();
                stack.pop_back();
                onStack[member] = false;
                componentOf[member] = static_cast<std::uint32_t>(components.size());
                component.push_back(member);
                if (member == blockId) {
                    break;
                }
            }
            sortUnique(component);
            components.push_back(std::move(component));
        }
    }

    std::vector<std::uint32_t> incoming(components.size(), 0u);
    std::vector<std::vector<std::uint32_t>> following(components.size());
    for (const auto member : members) {
        for (const auto successor : emission.successors[member]) {
            if (inside[successor] && componentOf[successor] != componentOf[member]) {
                following[componentOf[member]].push_back(componentOf[successor]);
            }
        }
    }
    for (auto& next : following) {
        sortUnique(next);
        for (const auto component : next) {
            ++incoming[component];
        }
    }
    using ReadyEntry = std::pair<std::uint32_t, std::uint32_t>;
    std::priority_queue<ReadyEntry, std::vector<ReadyEntry>, std::greater<ReadyEntry>> ready;
    for (std::uint32_t component = 0; component < components.size(); ++component) {
        if (incoming[component] == 0u) {
            ready.emplace(components[component].front(), component);
        }
    }
    std::vector<std::vector<std::uint32_t>> ordered;
    ordered.reserve(components.size());
    while (!ready.empty()) {
        const auto component = ready.top().second;
        ready.pop();
        for (const auto next : following[component]) {
            if (--incoming[next] == 0u) {
                ready.emplace(components[next].front(), next);
            }
        }
        ordered.push_back(std::move(components[component]));
    }
    return ordered;
}

std::uint32_t flagLoopHead(const FlagEmission& emission, const std::vector<std::uint32_t>& component) {
    for (const auto member : component) {
        const auto& predecessors = emission.predecessors[member];
        if (member == emission.entryBlock || std::any_of(predecessors.begin(), predecessors.end(), [&](std::uint32_t predecessor) { return !std::binary_search(component.begin(), component.end(), predecessor); })) {
            return member;
        }
    }
    return component.front();
}

std::uint32_t appendFlagBlock(FlagEmission& emission, std::uint32_t positionBlock) {
    const auto block = appendRouteBlock(*emission.graph, positionBlock);
    emission.order.push_back(block);
    return block;
}

std::uint32_t appendFlagAssignment(FlagEmission& emission, std::uint32_t positionBlock, std::uint32_t variable, std::int32_t value) {
    const auto assignment = appendAssignmentBlock(*emission.graph, positionBlock, positionBlock, variable, value);
    emission.order.push_back(assignment);
    return assignment;
}

void setDispatch(BasicBlock& block, std::uint32_t variable, std::uint32_t trueTarget, std::uint32_t falseTarget) {
    block.successors = {trueTarget, falseTarget};
    block.terminator.kind = TerminatorKind::ConditionalBranch;
    block.terminator.condition = BranchCondition::GotoVariable;
    block.terminator.trueBlock = trueTarget;
    block.terminator.falseBlock = falseTarget;
    block.terminator.gotoVariable = variable;
}

std::vector<bool> alwaysNextComponents(const FlagEmission& emission, const std::vector<std::vector<std::uint32_t>>& components, const std::vector<std::uint32_t>& firsts) {
    const auto count = static_cast<std::uint32_t>(components.size());
    std::vector<std::uint32_t> componentOf(emission.successors.size(), InvalidControlFlowId);
    for (std::uint32_t component = 0; component < count; ++component) {
        for (const auto member : components[component]) {
            componentOf[member] = component;
        }
    }
    std::vector<bool> next(count, true);
    std::vector<std::int64_t> skipped(count + 1u, 0);
    for (std::uint32_t component = 0; component < count; ++component) {
        for (const auto member : components[component]) {
            for (const auto successor : emission.successors[member]) {
                const auto target = componentOf[successor];
                if (target <= component) {
                    continue;
                }
                ++skipped[component + 1u];
                --skipped[target];
                if (successor != firsts[target]) {
                    next[target] = false;
                }
            }
        }
    }
    const auto entryComponent = componentOf[emission.entryBlock];
    std::int64_t crossing = 0;
    for (std::uint32_t component = 0; component < count; ++component) {
        crossing += skipped[component];
        if (crossing > 0 || component < entryComponent || (component == entryComponent && firsts[component] != emission.entryBlock)) {
            next[component] = false;
        }
    }
    return next;
}

void emitFlagBlock(FlagEmission& emission, std::uint32_t original, bool guarded) {
    auto& graph = *emission.graph;
    const auto reach = emission.firstVariable + original;
    const auto guard = guarded ? appendFlagBlock(emission, original) : InvalidControlFlowId;
    const auto clear = appendFlagAssignment(emission, original, reach, 0);
    emission.fallthroughs.push_back(clear);
    emission.order.push_back(original);

    std::vector<std::uint32_t> edges;
    std::vector<std::uint32_t> ends;
    for (const auto target : emission.targets[original]) {
        const auto edge = appendFlagAssignment(emission, original, emission.firstVariable + target, 1);
        edges.push_back(edge);
        const auto loop = std::find_if(emission.openLoops.begin(), emission.openLoops.end(), [&](const std::pair<std::uint32_t, std::uint32_t>& open) { return open.first == target; });
        if (loop == emission.openLoops.end()) {
            ends.push_back(edge);
            continue;
        }
        emission.fallthroughs.push_back(edge);
        ends.push_back(appendFlagAssignment(emission, original, loop->second, 1));
    }

    const bool conditional = graph.blocks[original].terminator.kind == TerminatorKind::ConditionalBranch;
    const auto join = conditional ? appendFlagBlock(emission, original) : InvalidControlFlowId;
    const auto merge = guarded ? appendFlagBlock(emission, original) : InvalidControlFlowId;
    const auto exit = conditional ? join : merge;
    for (const auto end : ends) {
        if (exit == InvalidControlFlowId) {
            emission.fallthroughs.push_back(end);
        } else {
            setBranch(graph.blocks[end], exit);
        }
    }
    if (conditional) {
        emission.fallthroughs.push_back(join);
    }
    if (guarded) {
        emission.fallthroughs.push_back(merge);
        setDispatch(graph.blocks[guard], reach, clear, merge);
        graph.blocks[guard].terminator.mergeBlock = merge;
    }

    auto& block = graph.blocks[original];
    block.successors = edges;
    block.terminator.mergeBlock = join;
    block.terminator.continueBlock = InvalidControlFlowId;
    block.terminator.loopHeader = false;
    if (!edges.empty()) {
        block.terminator.trueBlock = edges.front();
    }
    if (conditional) {
        block.terminator.falseBlock = edges.back();
    }
}

void emitFlagRegion(FlagEmission& emission, const std::vector<std::uint32_t>& members);

void emitFlagLoop(FlagEmission& emission, std::vector<std::uint32_t> component, std::uint32_t head, bool guarded) {
    auto& graph = *emission.graph;
    const auto again = emission.nextVariable++;
    const auto header = appendFlagBlock(emission, head);
    emission.fallthroughs.push_back(header);
    emission.fallthroughs.push_back(appendFlagAssignment(emission, head, again, 0));
    emission.openLoops.emplace_back(head, again);
    emitFlagBlock(emission, head, guarded);
    component.erase(std::find(component.begin(), component.end(), head));
    emitFlagRegion(emission, component);
    emission.openLoops.pop_back();
    const auto latch = appendFlagBlock(emission, head);
    const auto merge = appendFlagBlock(emission, head);
    emission.fallthroughs.push_back(merge);
    setDispatch(graph.blocks[latch], again, header, merge);
    auto& terminator = graph.blocks[header].terminator;
    terminator.loopHeader = true;
    terminator.mergeBlock = merge;
    terminator.continueBlock = latch;
}

void emitFlagRegion(FlagEmission& emission, const std::vector<std::uint32_t>& members) {
    const auto components = orderedComponents(emission, members);
    std::vector<bool> loops;
    std::vector<std::uint32_t> firsts;
    for (const auto& component : components) {
        const auto first = component.front();
        loops.push_back(component.size() != 1u || contains(emission.successors[first], first));
        firsts.push_back(loops.back() ? flagLoopHead(emission, component) : first);
    }
    const auto next = emission.openLoops.empty() ? alwaysNextComponents(emission, components, firsts) : std::vector<bool>(components.size(), false);
    for (std::size_t index = 0; index < components.size(); ++index) {
        if (loops[index]) {
            emitFlagLoop(emission, components[index], firsts[index], !next[index]);
        } else {
            emitFlagBlock(emission, firsts[index], !next[index] || emission.graph->blocks[firsts[index]].terminator.kind == TerminatorKind::Return);
        }
    }
}

struct EulerTree {
    std::vector<std::uint32_t> tin;
    std::vector<std::uint32_t> tout;

    bool ancestor(std::uint32_t ancestorId, std::uint32_t nodeId) const {
        return ancestorId < tin.size() && nodeId < tin.size() && tin[ancestorId] <= tin[nodeId] && tout[nodeId] <= tout[ancestorId];
    }
};

bool computeEulerTree(std::uint32_t count, const std::vector<std::uint32_t>& roots, const std::vector<std::uint32_t>& fwdOffsets, const std::vector<std::uint32_t>& fwdEdges, const std::vector<std::uint32_t>& revOffsets, const std::vector<std::uint32_t>& revEdges, EulerTree& tree) {
    const auto virtualRoot = count;
    std::vector<std::uint8_t> isRoot(count, 0u);
    for (const auto root : roots) {
        if (root >= count) {
            return false;
        }
        isRoot[root] = 1u;
    }
    std::vector<std::uint32_t> postOrder(count + 1u, InvalidControlFlowId);
    std::vector<std::uint32_t> order;
    order.reserve(count + 1u);
    std::vector<std::pair<std::uint32_t, std::size_t>> stack;
    stack.reserve(count + 1u);
    postOrder[virtualRoot] = 0u;
    stack.emplace_back(virtualRoot, 0u);
    while (!stack.empty()) {
        auto& [node, next] = stack.back();
        if (node == virtualRoot) {
            if (next < roots.size()) {
                const auto target = roots[next++];
                if (postOrder[target] == InvalidControlFlowId) {
                    postOrder[target] = 0u;
                    stack.emplace_back(target, 0u);
                }
                continue;
            }
        } else {
            const auto begin = fwdOffsets[node];
            const auto end = fwdOffsets[node + 1u];
            if (next < end - begin) {
                const auto target = fwdEdges[begin + next++];
                if (postOrder[target] == InvalidControlFlowId) {
                    postOrder[target] = 0u;
                    stack.emplace_back(target, 0u);
                }
                continue;
            }
        }
        postOrder[node] = static_cast<std::uint32_t>(order.size());
        order.push_back(node);
        stack.pop_back();
    }
    if (order.size() != count + 1u) {
        return false;
    }
    std::vector<std::uint32_t> immediate(count + 1u, InvalidControlFlowId);
    immediate[virtualRoot] = virtualRoot;
    const auto intersect = [&](std::uint32_t first, std::uint32_t second) {
        while (first != second) {
            while (postOrder[first] < postOrder[second]) first = immediate[first];
            while (postOrder[second] < postOrder[first]) second = immediate[second];
        }
        return first;
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (auto position = order.size() - 1u; position-- > 0u;) {
            const auto node = order[position];
            auto next = isRoot[node] ? virtualRoot : InvalidControlFlowId;
            if (!isRoot[node]) {
                const auto begin = revOffsets[node];
                const auto end = revOffsets[node + 1u];
                for (auto pos = begin; pos < end; ++pos) {
                    const auto from = revEdges[pos];
                    if (immediate[from] != InvalidControlFlowId) {
                        next = next == InvalidControlFlowId ? from : intersect(from, next);
                    }
                }
            }
            if (immediate[node] != next) {
                immediate[node] = next;
                changed = true;
            }
        }
    }
    std::vector<std::uint32_t> firstChild(count + 1u, InvalidControlFlowId);
    std::vector<std::uint32_t> nextSibling(count, InvalidControlFlowId);
    for (std::uint32_t node = 0; node < count; ++node) {
        const auto parent = immediate[node];
        nextSibling[node] = firstChild[parent];
        firstChild[parent] = node;
    }
    tree.tin.assign(count, 0u);
    tree.tout.assign(count, 0u);
    std::uint32_t timer = 0u;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> tourStack;
    tourStack.reserve(count + 1u);
    tourStack.emplace_back(virtualRoot, firstChild[virtualRoot]);
    while (!tourStack.empty()) {
        auto& [node, child] = tourStack.back();
        if (child != InvalidControlFlowId) {
            const auto cur = child;
            child = nextSibling[cur];
            if (cur < count) {
                tree.tin[cur] = timer++;
            }
            tourStack.emplace_back(cur, firstChild[cur]);
        } else {
            if (node < count) {
                tree.tout[node] = timer;
            }
            tourStack.pop_back();
        }
    }
    return true;
}

}

void Structurizer::Structurize(ControlFlowGraph& graph) const {
    const auto original = graph;
    const bool flagsSupported = supportsFlagStructurization(original);
    if (flagsSupported && forcedFlagStructurization()) {
        structurizeWithFlags(graph);
        return;
    }
    try {
        structurizeAttempts(graph, false);
    } catch (const std::runtime_error&) {
        const auto error = std::current_exception();
        graph = original;
        try {
            structurizeAttempts(graph, true);
        } catch (const std::runtime_error&) {
            if (!flagsSupported) {
                std::rethrow_exception(error);
            }
            graph = original;
            try {
                structurizeWithFlags(graph);
            } catch (const std::runtime_error&) {
                std::rethrow_exception(error);
            }
        }
    }
}

void Structurizer::structurizeWithFlags(ControlFlowGraph& graph) const {
    if (!supportsFlagStructurization(graph)) {
        throw std::runtime_error("CFG flag structurization supports only branch, conditional branch and return blocks");
    }
    const auto count = static_cast<std::uint32_t>(graph.blocks.size());
    const auto entry = graph.entryBlock;
    FlagEmission emission;
    emission.graph = &graph;
    emission.entryBlock = entry;
    emission.firstVariable = nextGotoVariable(graph);
    emission.nextVariable = emission.firstVariable + count;
    emission.targets.resize(count);
    emission.successors.resize(count);
    emission.predecessors.resize(count);
    for (const auto& block : graph.blocks) {
        emission.targets[block.id] = terminatorTargets(block.terminator);
        emission.successors[block.id] = emission.targets[block.id];
        sortUnique(emission.successors[block.id]);
        for (const auto successor : emission.successors[block.id]) {
            emission.predecessors[successor].push_back(block.id);
        }
    }

    emitFlagRegion(emission, allBlockIds(count));
    const auto body = std::move(emission.order);
    emission.order.clear();
    for (auto variable = emission.firstVariable; variable < emission.nextVariable; ++variable) {
        emission.fallthroughs.push_back(appendFlagAssignment(emission, entry, variable, variable == emission.firstVariable + entry ? 1 : 0));
    }
    emission.order.insert(emission.order.end(), body.begin(), body.end());
    appendFlagBlock(emission, entry);

    const auto& order = emission.order;
    std::vector<bool> placed(graph.blocks.size(), false);
    for (const auto blockId : order) {
        if (blockId >= placed.size() || placed[blockId]) {
            throw std::runtime_error("CFG flag structurization placed a block twice");
        }
        placed[blockId] = true;
    }
    if (order.size() != graph.blocks.size()) {
        throw std::runtime_error("CFG flag structurization did not place every block");
    }
    std::vector<bool> fallthrough(graph.blocks.size(), false);
    for (const auto blockId : emission.fallthroughs) {
        fallthrough[blockId] = true;
    }
    for (std::size_t position = 0; position + 1u < order.size(); ++position) {
        if (fallthrough[order[position]]) {
            setBranch(graph.blocks[order[position]], order[position + 1u]);
        }
    }

    graph.entryBlock = order.front();
    std::vector<BasicBlock> blocks;
    blocks.reserve(order.size());
    for (const auto blockId : order) {
        blocks.push_back(std::move(graph.blocks[blockId]));
    }
    applyBlockOrder(graph, std::move(blocks));
    rebuildPredecessors(graph);
    recomputeAnalyses(graph);
    orderByDominance(graph);
    if (graph.irreducible || !hasStructuredConstructs(graph)) {
        throw std::runtime_error("CFG flag structurization did not produce structured constructs");
    }
}

void Structurizer::structurizeAttempts(ControlFlowGraph& graph, bool relaxReturnJoins) const {
    const auto original = graph;
    try {
        structurize(graph, false, false, false, relaxReturnJoins);
        if (!hasStructuredConstructs(graph)) throw std::runtime_error("CFG does not have structured constructs");
    } catch (const std::runtime_error&) {
        graph = original;
        try {
            structurize(graph, true, false, false, relaxReturnJoins);
            if (!hasStructuredConstructs(graph)) throw std::runtime_error("CFG does not have structured constructs");
        } catch (const std::runtime_error&) {
            const auto error = std::current_exception();
            graph = original;
            try {
                structurize(graph, false, true, false, relaxReturnJoins);
                if (hasStructuredConstructs(graph)) return;
            } catch (const std::runtime_error&) {
            }
            graph = original;
            try {
                structurize(graph, false, true, true, relaxReturnJoins);
            } catch (const std::runtime_error&) {
                std::rethrow_exception(error);
            }
            if (!hasStructuredConstructs(graph)) {
                std::rethrow_exception(error);
            }
        }
    }
}

void Structurizer::privatizeSharedReturns(ControlFlowGraph& graph) const {
    const auto budget = std::max<std::size_t>(16u, graph.blocks.size() * 4u);
    for (std::size_t clones = 0; privatizeOneSharedReturn(graph); ++clones) {
        if (clones == budget) {
            throw std::runtime_error("CFG shared return privatization exceeded budget");
        }
        rebuildPredecessors(graph);
        recomputeAnalyses(graph);
    }
}

void Structurizer::structurize(ControlFlowGraph& graph, bool privatizeReturns, bool routeLeavingExits, bool routeSharedExits, bool relaxReturnJoins) const {
    recomputeAnalyses(graph);
    verifyReducibility(graph);
    if (privatizeReturns) {
        privatizeSharedReturns(graph);
    }
    canonicalizeNaturalLoops(graph, routeLeavingExits, routeSharedExits);
    splitSharedMergeBlocks(graph, routeLeavingExits, routeSharedExits, relaxReturnJoins);
    isolateSemanticLoopHeaders(graph);
    orderByDominance(graph);
    clearStructuredTerminators(graph);

    const auto count = static_cast<std::uint32_t>(graph.blocks.size());
    std::vector<const NaturalLoop*> innermostLoop(count, nullptr);
    for (const auto& loop : graph.naturalLoops) {
        for (const auto id : loop.blocks) {
            if (id < count && (innermostLoop[id] == nullptr || loop.blocks.size() < innermostLoop[id]->blocks.size())) {
                innermostLoop[id] = &loop;
            }
        }
    }

    std::vector<std::uint32_t> mergeHeaders(count, InvalidControlFlowId);
    const auto reserveMergeBlock = [&](std::uint32_t header, std::uint32_t merge) {
        if (merge >= mergeHeaders.size()) {
            mergeHeaders.resize(merge + 1u, InvalidControlFlowId);
        }
        if (mergeHeaders[merge] == InvalidControlFlowId) {
            mergeHeaders[merge] = header;
            return;
        }
        if (mergeHeaders[merge] != header) {
            throw std::runtime_error("duplicate structured merge block " + std::to_string(merge) + " for header " + std::to_string(header) + " (already used by header " + std::to_string(mergeHeaders[merge]) + ")");
        }
    };

    for (const auto& loop : graph.naturalLoops) {
        auto& header = graph.FindBlock(loop.headerBlock);
        if (loop.mergeBlock == InvalidControlFlowId || loop.continueBlock == InvalidControlFlowId) {
            throw std::runtime_error("loop at block " + std::to_string(loop.headerBlock) + " has no structured merge/continue");
        }
        if (header.instructionBegin != header.instructionEnd || header.terminator.kind != TerminatorKind::Branch) {
            throw std::runtime_error("loop header " + std::to_string(loop.headerBlock) + " is not a dedicated empty control block");
        }
        reserveMergeBlock(loop.headerBlock, loop.mergeBlock);
        header.terminator.loopHeader = true;
        header.terminator.mergeBlock = loop.mergeBlock;
        header.terminator.continueBlock = loop.continueBlock;
    }

    std::vector<std::pair<std::uint32_t, std::uint32_t>> exitTails;
    for (auto& block : graph.blocks) {
        if (block.terminator.kind != TerminatorKind::ConditionalBranch || block.terminator.loopHeader) {
            continue;
        }
        const auto* loop = innermostLoop[block.id];
        if (isStructuredLoopExitWithLoop(graph, block, loop, routeLeavingExits)) {
            if (const auto merge = exitTailSelectionMergeWithLoop(graph, block, loop, routeLeavingExits); merge != InvalidControlFlowId) {
                exitTails.emplace_back(block.id, merge);
            }
            continue;
        }

        const auto merge = findSelectionMergeWithLoop(graph, block, loop, routeLeavingExits, routeSharedExits);
        if (merge == InvalidControlFlowId) {
            throw std::runtime_error("conditional block " + std::to_string(block.id) + " has no structured merge");
        }

        reserveMergeBlock(block.id, merge);
        block.terminator.mergeBlock = merge;
    }
    for (const auto& [header, merge] : exitTails) {
        if (merge < mergeHeaders.size() && mergeHeaders[merge] != InvalidControlFlowId) {
            continue;
        }
        reserveMergeBlock(header, merge);
        graph.FindBlock(header).terminator.mergeBlock = merge;
    }
}

void Structurizer::computeDominatorTree(ControlFlowGraph& graph) const {
    const auto count = static_cast<std::uint32_t>(graph.blocks.size());
    if (inPlaceIntersections() && dominatorTrees() && graph.entryBlock < count && assignTreeDominators(graph.blocks, {graph.entryBlock}, [&](std::uint32_t id) -> const std::vector<std::uint32_t>& { return graph.blocks[id].predecessors; }, &BasicBlock::dominators)) {
        return;
    }
    const auto order = analysisOrder(graph, false);
    if (inPlaceIntersections()) {
        FlatBitsets sets(count, ~std::uint64_t{0});
        for (const auto& block : graph.blocks) {
            if (block.id == graph.entryBlock) sets.setOnly(block.id, block.id);
        }
        std::vector<std::uint64_t> next(sets.words);
        for (bool changed = true; changed;) {
            changed = false;
            for (const auto id : order) {
                auto& block = graph.blocks[id];
                if (block.id == graph.entryBlock) continue;
                if (block.predecessors.empty()) {
                    std::memset(next.data(), 0, sets.words * sizeof(std::uint64_t));
                    FlatBitsets::addBit(next.data(), block.id);
                } else {
                    std::memcpy(next.data(), sets.row(block.predecessors.front()), sets.words * sizeof(std::uint64_t));
                    for (std::size_t i = 1; i < block.predecessors.size(); ++i) {
                        sets.intersectSlice(next.data(), sets.row(block.predecessors[i]));
                    }
                    FlatBitsets::addBit(next.data(), block.id);
                }
                changed = sets.replaceRow(id, next.data()) || changed;
            }
        }
        for (std::uint32_t id = 0; id < count; ++id) {
            sets.extractIds(id, graph.blocks[id].dominators);
        }
        return;
    }

    const auto all = allBlockIds(count);
    for (auto& block : graph.blocks) block.dominators = block.id == graph.entryBlock ? std::vector<std::uint32_t>{block.id} : all;
    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto id : order) {
            auto& block = graph.blocks[id];
            if (block.id == graph.entryBlock) continue;
            std::vector<std::uint32_t> next;
            if (block.predecessors.empty()) {
                next = {block.id};
            } else {
                next = graph.blocks[block.predecessors.front()].dominators;
                for (std::size_t i = 1; i < block.predecessors.size(); ++i) intersectAnalysisSet(next, graph.blocks[block.predecessors[i]].dominators);
                addSortedUnique(next, block.id);
            }
            if (next != block.dominators) {
                replaceAnalysisSet(block.dominators, std::move(next));
                changed = true;
            }
        }
    }
}

void Structurizer::detectNaturalLoops(ControlFlowGraph& graph) const {
    graph.naturalLoops.clear();
    for (auto& edge : graph.backEdges) {
        bool natural = true;
        auto body = naturalLoopBody(graph, edge.targetBlock, edge.sourceBlock, natural);
        edge.natural = natural;

        NaturalLoop loop;
        loop.headerBlock = edge.targetBlock;
        loop.latchBlock = edge.sourceBlock;
        loop.continueBlock = edge.sourceBlock;
        loop.blocks = std::move(body);

        for (const auto blockId : loop.blocks) {
            const auto& block = graph.FindBlock(blockId);
            for (const auto successor : block.successors) {
                if (!containsSorted(loop.blocks, successor)) {
                    addUnique(loop.exitBlocks, successor);
                }
            }
        }
        sortUnique(loop.exitBlocks);

        if (!loop.exitBlocks.empty()) {
            std::uint32_t merge = loop.exitBlocks.front();
            for (std::size_t i = 1; i < loop.exitBlocks.size() && merge != InvalidControlFlowId; ++i) {
                merge = graph.FindNearestCommonPostDominator(merge, loop.exitBlocks[i]);
            }
            loop.mergeBlock = merge;
        }

        graph.naturalLoops.push_back(std::move(loop));
    }
}

void Structurizer::computePostDominators(ControlFlowGraph& graph) const {
    const auto count = static_cast<std::uint32_t>(graph.blocks.size());
    if (inPlaceIntersections() && dominatorTrees()) {
        std::vector<std::uint32_t> exits;
        for (const auto& block : graph.blocks) {
            if (block.successors.empty()) exits.push_back(block.id);
        }
        if (assignTreeDominators(graph.blocks, exits, [&](std::uint32_t id) -> const std::vector<std::uint32_t>& { return graph.blocks[id].successors; }, &BasicBlock::postDominators, &BasicBlock::immediatePostDominator)) {
            return;
        }
    }
    for (auto& block : graph.blocks) block.immediatePostDominator = InvalidControlFlowId;
    const auto order = analysisOrder(graph, true);
    if (inPlaceIntersections()) {
        FlatBitsets sets(count, ~std::uint64_t{0});
        for (const auto& block : graph.blocks) {
            if (block.successors.empty()) sets.setOnly(block.id, block.id);
        }
        std::vector<std::uint64_t> next(sets.words);
        for (bool changed = true; changed;) {
            changed = false;
            for (const auto id : order) {
                auto& block = graph.blocks[id];
                if (block.successors.empty()) {
                    std::memset(next.data(), 0, sets.words * sizeof(std::uint64_t));
                    FlatBitsets::addBit(next.data(), block.id);
                } else {
                    std::memcpy(next.data(), sets.row(block.successors.front()), sets.words * sizeof(std::uint64_t));
                    for (std::size_t i = 1; i < block.successors.size(); ++i) {
                        sets.intersectSlice(next.data(), sets.row(block.successors[i]));
                    }
                    FlatBitsets::addBit(next.data(), block.id);
                }
                changed = sets.replaceRow(id, next.data()) || changed;
            }
        }
        for (std::uint32_t id = 0; id < count; ++id) {
            sets.extractIds(id, graph.blocks[id].postDominators);
        }
        return;
    }

    const auto all = allBlockIds(count);
    for (auto& block : graph.blocks) block.postDominators = block.successors.empty() ? std::vector<std::uint32_t>{block.id} : all;
    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto id : order) {
            auto& block = graph.blocks[id];
            std::vector<std::uint32_t> next;
            if (block.successors.empty()) {
                next = {block.id};
            } else {
                next = graph.blocks[block.successors.front()].postDominators;
                for (std::size_t i = 1; i < block.successors.size(); ++i) intersectAnalysisSet(next, graph.blocks[block.successors[i]].postDominators);
                addSortedUnique(next, block.id);
            }
            if (next != block.postDominators) {
                replaceAnalysisSet(block.postDominators, std::move(next));
                changed = true;
            }
        }
    }
}

void Structurizer::computeBackEdges(ControlFlowGraph& graph) const {
    graph.backEdges.clear();
    for (const auto& block : graph.blocks) {
        for (const auto successor : block.successors) {
            if (graph.Dominates(successor, block.id)) {
                graph.backEdges.push_back({block.id, successor, true});
            }
        }
    }
}

void Structurizer::computeStronglyConnectedComponents(ControlFlowGraph& graph) const {
    TarjanState state;
    state.graph = &graph;
    state.index.assign(graph.blocks.size(), InvalidControlFlowId);
    state.lowlink.assign(graph.blocks.size(), InvalidControlFlowId);
    state.onStack.assign(graph.blocks.size(), 0u);
    state.componentMark.assign(graph.blocks.size(), 0u);
    state.stack.reserve(graph.blocks.size());
    state.components.reserve(graph.blocks.size());

    for (const auto& block : graph.blocks) {
        if (state.index[block.id] == InvalidControlFlowId) {
            tarjanVisit(state, block.id);
        }
    }

    graph.components = std::move(state.components);
    graph.irreducible = false;
    for (const auto& component : graph.components) {
        if (component.irreducible) {
            graph.irreducible = true;
            graph.failureKind = FailureKind::IrreducibleControlFlow;
            graph.failureBlock = component.entryBlocks.empty() ? component.blocks.front() : component.entryBlocks.front();
            graph.unsupportedReason = "irreducible CFG: cyclic component has multiple entries";
            break;
        }
    }
}

void Structurizer::recomputeAnalyses(ControlFlowGraph& graph) const {
    computeDominatorTree(graph);
    computePostDominators(graph);
    computeBackEdges(graph);
    detectNaturalLoops(graph);
    computeStronglyConnectedComponents(graph);
}

void Structurizer::canonicalizeNaturalLoops(ControlFlowGraph& graph, bool routeLeavingExits, bool routeSharedExits) const {
    const auto rewriteBudget = graph.blocks.size() * 2u + 16u;
    for (std::size_t rewrite = 0; rewrite < rewriteBudget; ++rewrite) {
        bool changed = false;
        for (const auto& loop : graph.naturalLoops) {
            std::vector<std::uint32_t> latches;
            for (const auto& edge : graph.backEdges) {
                if (edge.targetBlock == loop.headerBlock) {
                    addUnique(latches, edge.sourceBlock);
                }
            }
            const bool latchInInnerLoop = routeSharedExits && latches.size() == 1u && std::any_of(graph.naturalLoops.begin(), graph.naturalLoops.end(), [&](const NaturalLoop& inner) {
                return inner.headerBlock != loop.headerBlock && containsSorted(loop.blocks, inner.headerBlock) && containsSorted(inner.blocks, latches.front());
            });
            const auto& header = graph.FindBlock(loop.headerBlock);
            const bool semanticSelfLoop = latches.size() == 1u && latches.front() == header.id && header.instructionBegin != header.instructionEnd;
            const bool semanticLatch = latches.size() == 1u && graph.FindBlock(latches.front()).instructionBegin != graph.FindBlock(latches.front()).instructionEnd && graph.FindBlock(latches.front()).predecessors.size() == 1u;
            if (latches.size() <= 1u && !latchInInnerLoop && !semanticSelfLoop && !semanticLatch) {
                continue;
            }

            const auto continueBlock = appendSyntheticBranchBlock(graph, loop.headerBlock);
            for (const auto latch : latches) {
                auto& block = graph.FindBlock(latch);
                replaceValue(block.successors, loop.headerBlock, continueBlock);
                replaceTerminatorTarget(block.terminator, loop.headerBlock, continueBlock);
            }
            rebuildPredecessors(graph);
            recomputeAnalyses(graph);
            changed = true;
            break;
        }
        if (changed) {
            continue;
        }

        for (const auto& loop : graph.naturalLoops) {
            const auto& header = graph.FindBlock(loop.headerBlock);
            const auto isLoopControlTarget = [&](std::uint32_t target) {
                return target == loop.mergeBlock || target == loop.continueBlock;
            };
            if (header.terminator.kind != TerminatorKind::ConditionalBranch || isLoopControlTarget(header.terminator.trueBlock) || isLoopControlTarget(header.terminator.falseBlock) || !containsSorted(loop.blocks, header.terminator.trueBlock) || !containsSorted(loop.blocks, header.terminator.falseBlock)) {
                continue;
            }

            if (!isolateSemanticLoopHeader(graph, loop.headerBlock, [this](ControlFlowGraph& innerGraph) { recomputeAnalyses(innerGraph); })) {
                throw std::runtime_error("failed to isolate semantic loop header " + std::to_string(loop.headerBlock));
            }
            changed = true;
            break;
        }
        if (changed) {
            continue;
        }

        const NaturalLoop* unmerged = nullptr;
        for (const auto& loop : graph.naturalLoops) {
            if (loop.exitBlocks.size() > 1u && (loop.mergeBlock == InvalidControlFlowId || (routeLeavingExits && (exitsLeaveConstruct(graph, loop) || (routeSharedExits && hasSharedExitSelection(graph, loop))))) && (unmerged == nullptr || loop.blocks.size() < unmerged->blocks.size())) {
                unmerged = &loop;
            }
        }
        if (unmerged == nullptr) {
            return;
        }
        std::string refusal;
        auto routed = routeLoopExits(graph, *unmerged, [this](ControlFlowGraph& candidate) { recomputeAnalyses(candidate); }, refusal);
        if (!routed) {
            const auto exits = unmerged->mergeBlock == InvalidControlFlowId ? std::string("with no common post-dominator") : "that leave the loop before its merge block " + std::to_string(unmerged->mergeBlock);
            throw std::runtime_error("loop at block " + std::to_string(unmerged->headerBlock) + " has exits " + exits + ": " + refusal);
        }
        graph = std::move(*routed);
    }

    throw std::runtime_error("CFG loop canonicalization exceeded rewrite budget");
}

void Structurizer::splitSharedMergeBlocks(ControlFlowGraph& graph, bool routeLeavingExits, bool routeSharedExits, bool relaxReturnJoins) const {
    const auto originalBlockCount = static_cast<std::uint32_t>(graph.blocks.size());
    const auto splitBudget = std::max<std::uint32_t>(16u, originalBlockCount * 4u);
    const auto growthBudget = std::max<std::uint32_t>(SplitGrowthFloor, originalBlockCount * SplitGrowthFactor);
    const auto programWords = estimatedSpirvWords(graph, allBlockIds(originalBlockCount));
    SplitBudget budget{programWords, std::max(CloneWordLimit, programWords / CloneBudgetDivisor), std::max(CloneWordLimit, programWords), nextGotoVariable(graph)};
    for (std::uint32_t splits = 0; splits < splitBudget; ++splits) {
        if (!splitOneLoopMerge(graph) && !splitOneSelectionMerge(graph, budget, [this](ControlFlowGraph& candidate) { recomputeAnalyses(candidate); }, routeLeavingExits, routeSharedExits) && !splitOneReturnJoin(graph, relaxReturnJoins)) {
            return;
        }
        if (graph.blocks.size() > growthBudget) {
            throw std::runtime_error("CFG shared merge splitting exceeded growth budget: originalBlocks=" + std::to_string(originalBlockCount) + " currentBlocks=" + std::to_string(graph.blocks.size()) + " growthBudget=" + std::to_string(growthBudget));
        }
        rebuildPredecessors(graph);
        recomputeAnalyses(graph);
        verifyReducibility(graph);
    }

    throw std::runtime_error("CFG shared merge splitting exceeded budget: originalBlocks=" + std::to_string(originalBlockCount) + " currentBlocks=" + std::to_string(graph.blocks.size()) + " splitBudget=" + std::to_string(splitBudget));
}

void Structurizer::isolateSemanticLoopHeaders(ControlFlowGraph& graph) const {
    const auto isolationBudget = graph.naturalLoops.size() + 1u;
    for (std::size_t isolation = 0; isolation < isolationBudget; ++isolation) {
        const auto loop = std::find_if(graph.naturalLoops.begin(), graph.naturalLoops.end(), [&](const NaturalLoop& value) {
            const auto& header = graph.FindBlock(value.headerBlock);
            return header.instructionBegin != header.instructionEnd;
        });
        if (loop == graph.naturalLoops.end()) {
            return;
        }

        if (!isolateSemanticLoopHeader(graph, loop->headerBlock, [this](ControlFlowGraph& innerGraph) { recomputeAnalyses(innerGraph); })) {
            throw std::runtime_error("failed to isolate semantic loop header " + std::to_string(loop->headerBlock));
        }
    }

    throw std::runtime_error("CFG semantic loop-header isolation exceeded rewrite budget");
}

void Structurizer::orderByDominance(ControlFlowGraph& graph) const {
    const bool ordered = std::all_of(graph.blocks.begin(), graph.blocks.end(), [](const BasicBlock& block) {
        return std::all_of(block.dominators.begin(), block.dominators.end(), [&](std::uint32_t dominator) { return dominator <= block.id; });
    });
    if (ordered) {
        return;
    }
    const auto order = reversePostOrder(graph);
    if (order.size() != graph.blocks.size()) {
        throw std::runtime_error("control flow graph has unreachable blocks");
    }
    std::vector<BasicBlock> blocks;
    blocks.reserve(order.size());
    for (const auto blockId : order) {
        blocks.push_back(std::move(graph.blocks[blockId]));
    }
    applyBlockOrder(graph, std::move(blocks));
    recomputeAnalyses(graph);
}

void Structurizer::clearStructuredTerminators(ControlFlowGraph& graph) const {
    for (auto& block : graph.blocks) {
        block.terminator.mergeBlock = InvalidControlFlowId;
        block.terminator.continueBlock = InvalidControlFlowId;
        block.terminator.loopHeader = false;
    }
}

void Structurizer::verifyReducibility(const ControlFlowGraph& graph) const {
    if (graph.unsupported || graph.irreducible) {
        throw std::runtime_error(graph.unsupportedReason.empty() ? std::string("unsupported CFG") : graph.unsupportedReason);
    }
}

bool Structurizer::hasStructuredConstructs(const ControlFlowGraph& graph) const {
    std::vector<const BasicBlock*> loopHeaders;
    for (const auto& block : graph.blocks) {
        if (block.terminator.loopHeader) loopHeaders.push_back(&block);
    }
    const auto innermostLoop = [&](const ControlFlowGraph& analysis, std::uint32_t blockId) {
        const BasicBlock* innermost = nullptr;
        for (const auto* header : loopHeaders) {
            if (analysis.Dominates(header->id, blockId) && !analysis.Dominates(header->terminator.mergeBlock, blockId) && (innermost == nullptr || analysis.Dominates(innermost->id, header->id))) innermost = header;
        }
        return innermost;
    };
    for (const auto& block : graph.blocks) {
        const auto& terminator = block.terminator;
        if (terminator.kind != TerminatorKind::ConditionalBranch || terminator.loopHeader || terminator.mergeBlock != InvalidControlFlowId || terminator.trueBlock == terminator.falseBlock) continue;
        const auto* loop = innermostLoop(graph, block.id);
        if (loop == nullptr || (terminator.trueBlock != loop->terminator.mergeBlock && terminator.trueBlock != loop->terminator.continueBlock && terminator.falseBlock != loop->terminator.mergeBlock && terminator.falseBlock != loop->terminator.continueBlock)) return false;
    }

    const auto count = static_cast<std::uint32_t>(graph.blocks.size());
    bool canFastCheck = inPlaceIntersections() && dominatorTrees() && graph.entryBlock < count;
    if (canFastCheck) {
        for (std::uint32_t i = 0; i < count; ++i) {
            const auto& block = graph.blocks[i];
            if (block.id != i || (block.terminator.mergeBlock != InvalidControlFlowId && block.terminator.mergeBlock >= count) || (block.terminator.loopHeader && block.terminator.continueBlock >= count)) {
                canFastCheck = false;
                break;
            }
            for (const auto successor : block.successors) {
                if (successor >= count) {
                    canFastCheck = false;
                    break;
                }
            }
            if (!canFastCheck) {
                break;
            }
        }
    }
    if (canFastCheck) {
        std::vector<std::uint32_t> sSuccOffsets(count + 1u, 0u);
        std::vector<std::uint32_t> sSuccEdges;
        sSuccEdges.reserve(static_cast<std::size_t>(count) * 3u);
        std::vector<std::uint32_t> sPredCounts(count, 0u);
        std::vector<std::uint32_t> exits;
        for (std::uint32_t id = 0; id < count; ++id) {
            const auto& block = graph.blocks[id];
            const auto begin = sSuccEdges.size();
            sSuccEdges.insert(sSuccEdges.end(), block.successors.begin(), block.successors.end());
            if (block.terminator.mergeBlock != InvalidControlFlowId) {
                sSuccEdges.push_back(block.terminator.mergeBlock);
            }
            if (block.terminator.loopHeader) {
                sSuccEdges.push_back(block.terminator.continueBlock);
            }
            const auto itBegin = sSuccEdges.begin() + static_cast<std::ptrdiff_t>(begin);
            if (sSuccEdges.end() - itBegin > 1) {
                std::sort(itBegin, sSuccEdges.end());
                sSuccEdges.erase(std::unique(itBegin, sSuccEdges.end()), sSuccEdges.end());
            }
            sSuccOffsets[id + 1u] = static_cast<std::uint32_t>(sSuccEdges.size());
            if (sSuccOffsets[id + 1u] == sSuccOffsets[id]) {
                exits.push_back(id);
            } else {
                for (auto pos = sSuccOffsets[id]; pos < sSuccOffsets[id + 1u]; ++pos) {
                    ++sPredCounts[sSuccEdges[pos]];
                }
            }
        }
        std::vector<std::uint32_t> sPredOffsets(count + 1u, 0u);
        for (std::uint32_t id = 0; id < count; ++id) {
            sPredOffsets[id + 1u] = sPredOffsets[id] + sPredCounts[id];
        }
        std::vector<std::uint32_t> sPredCursor = sPredOffsets;
        std::vector<std::uint32_t> sPredEdges(sPredOffsets[count]);
        for (std::uint32_t id = 0; id < count; ++id) {
            for (auto pos = sSuccOffsets[id]; pos < sSuccOffsets[id + 1u]; ++pos) {
                sPredEdges[sPredCursor[sSuccEdges[pos]]++] = id;
            }
        }
        EulerTree domTree;
        EulerTree pdomTree;
        if (computeEulerTree(count, {graph.entryBlock}, sSuccOffsets, sSuccEdges, sPredOffsets, sPredEdges, domTree) &&
            computeEulerTree(count, exits, sPredOffsets, sPredEdges, sSuccOffsets, sSuccEdges, pdomTree)) {
            const auto innermostTreeLoop = [&](std::uint32_t blockId) {
                const BasicBlock* innermost = nullptr;
                for (const auto* header : loopHeaders) {
                    if (domTree.ancestor(header->id, blockId) && !domTree.ancestor(header->terminator.mergeBlock, blockId) && (innermost == nullptr || domTree.ancestor(innermost->id, header->id))) {
                        innermost = header;
                    }
                }
                return innermost;
            };
            const auto inRegion = [&](const BasicBlock& header, std::uint32_t blockId) {
                return domTree.ancestor(header.id, blockId) && !domTree.ancestor(header.terminator.mergeBlock, blockId);
            };
            const auto inContinue = [&](const BasicBlock& header, std::uint32_t blockId) {
                return domTree.ancestor(header.terminator.continueBlock, blockId) && pdomTree.ancestor(header.terminator.continueBlock, blockId);
            };
            const auto inConstruct = [&](const BasicBlock& header, std::uint32_t blockId) {
                return inRegion(header, blockId) && !(header.terminator.loopHeader && inContinue(header, blockId));
            };
            const auto exitsLoop = [](const BasicBlock* loop, std::uint32_t target) {
                return loop != nullptr && (target == loop->terminator.mergeBlock || target == loop->terminator.continueBlock);
            };
            std::vector<std::uint32_t> memberMark(count, 0u);
            std::uint32_t memberStamp = 0u;
            std::vector<std::uint32_t> walkStack;
            walkStack.reserve(64u);
            for (const auto& block : graph.blocks) {
                const auto& terminator = block.terminator;
                for (const auto successor : block.successors) {
                    const auto& target = graph.FindBlock(successor);
                    if (domTree.ancestor(successor, block.id) && (!target.terminator.loopHeader || target.terminator.continueBlock != block.id)) {
                        return false;
                    }
                }
                if (terminator.kind == TerminatorKind::ConditionalBranch && !terminator.loopHeader && terminator.mergeBlock == InvalidControlFlowId && terminator.trueBlock != terminator.falseBlock) {
                    const auto* loop = innermostTreeLoop(block.id);
                    if (!exitsLoop(loop, terminator.trueBlock) && !exitsLoop(loop, terminator.falseBlock)) {
                        return false;
                    }
                }
                if (terminator.mergeBlock == InvalidControlFlowId) {
                    continue;
                }
                if (terminator.mergeBlock == block.id || !domTree.ancestor(block.id, terminator.mergeBlock)) {
                    return false;
                }
                if (terminator.loopHeader && (terminator.continueBlock == terminator.mergeBlock || !domTree.ancestor(block.id, terminator.continueBlock))) {
                    return false;
                }
                const auto* loop = terminator.loopHeader ? &block : innermostTreeLoop(block.id);
                const auto memberFits = [&](const BasicBlock& member) {
                    if (inConstruct(block, member.id)) {
                        if (member.id != block.id && member.terminator.mergeBlock != InvalidControlFlowId && !inConstruct(block, member.terminator.mergeBlock)) {
                            return false;
                        }
                        if (member.id != block.id && !std::all_of(member.predecessors.begin(), member.predecessors.end(), [&](std::uint32_t predecessor) { return inConstruct(block, predecessor); })) {
                            return false;
                        }
                        if (!std::all_of(member.successors.begin(), member.successors.end(), [&](std::uint32_t successor) { return inConstruct(block, successor) || successor == terminator.mergeBlock || exitsLoop(loop, successor); })) {
                            return false;
                        }
                    } else if (terminator.loopHeader && inContinue(block, member.id)) {
                        if (!std::all_of(member.successors.begin(), member.successors.end(), [&](std::uint32_t successor) { return inContinue(block, successor) || successor == block.id || successor == terminator.mergeBlock; })) {
                            return false;
                        }
                    }
                    return true;
                };
                ++memberStamp;
                if (memberStamp == 0u) {
                    std::fill(memberMark.begin(), memberMark.end(), 0u);
                    memberStamp = 1u;
                }
                if (block.id != terminator.mergeBlock && domTree.ancestor(block.id, block.id)) {
                    walkStack.clear();
                    walkStack.push_back(block.id);
                    while (!walkStack.empty()) {
                        const auto memberId = walkStack.back();
                        walkStack.pop_back();
                        if (memberMark[memberId] == memberStamp) {
                            continue;
                        }
                        memberMark[memberId] = memberStamp;
                        if (!memberFits(graph.blocks[memberId])) {
                            return false;
                        }
                        for (auto pos = sSuccOffsets[memberId]; pos < sSuccOffsets[memberId + 1u]; ++pos) {
                            const auto successor = sSuccEdges[pos];
                            if (successor != terminator.mergeBlock && memberMark[successor] != memberStamp && domTree.ancestor(block.id, successor)) {
                                walkStack.push_back(successor);
                            }
                        }
                    }
                }
                if (terminator.loopHeader && domTree.ancestor(terminator.continueBlock, terminator.continueBlock)) {
                    walkStack.clear();
                    walkStack.push_back(terminator.continueBlock);
                    while (!walkStack.empty()) {
                        const auto memberId = walkStack.back();
                        walkStack.pop_back();
                        if (memberMark[memberId] == memberStamp) {
                            continue;
                        }
                        memberMark[memberId] = memberStamp;
                        if (!memberFits(graph.blocks[memberId])) {
                            return false;
                        }
                        for (auto pos = sSuccOffsets[memberId]; pos < sSuccOffsets[memberId + 1u]; ++pos) {
                            const auto successor = sSuccEdges[pos];
                            if (memberMark[successor] != memberStamp && domTree.ancestor(terminator.continueBlock, successor)) {
                                walkStack.push_back(successor);
                            }
                        }
                    }
                }
                if (terminator.loopHeader) {
                    const auto& predecessors = graph.FindBlock(terminator.continueBlock).predecessors;
                    if (!std::all_of(predecessors.begin(), predecessors.end(), [&](std::uint32_t predecessor) { return inConstruct(block, predecessor) || inContinue(block, predecessor); })) {
                        return false;
                    }
                }
            }
            return true;
        }
    }

    auto structural = graph;
    for (auto& block : structural.blocks) {
        if (block.terminator.mergeBlock != InvalidControlFlowId) {
            block.successors.push_back(block.terminator.mergeBlock);
        }
        if (block.terminator.loopHeader) {
            block.successors.push_back(block.terminator.continueBlock);
        }
    }
    rebuildPredecessors(structural);
    computeDominatorTree(structural);
    computePostDominators(structural);
    const auto inRegion = [&](const BasicBlock& header, std::uint32_t blockId) {
        return structural.Dominates(header.id, blockId) && !structural.Dominates(header.terminator.mergeBlock, blockId);
    };
    const auto inContinue = [&](const BasicBlock& header, std::uint32_t blockId) {
        return structural.Dominates(header.terminator.continueBlock, blockId) && structural.PostDominates(header.terminator.continueBlock, blockId);
    };
    const auto inConstruct = [&](const BasicBlock& header, std::uint32_t blockId) {
        return inRegion(header, blockId) && !(header.terminator.loopHeader && inContinue(header, blockId));
    };
    const auto exitsLoop = [](const BasicBlock* loop, std::uint32_t target) {
        return loop != nullptr && (target == loop->terminator.mergeBlock || target == loop->terminator.continueBlock);
    };
    const bool walkConstructs = constructsFollowDominance(structural);
    for (const auto& block : graph.blocks) {
        const auto& terminator = block.terminator;
        for (const auto successor : block.successors) {
            const auto& target = graph.FindBlock(successor);
            if (structural.Dominates(successor, block.id) && (!target.terminator.loopHeader || target.terminator.continueBlock != block.id)) {
                return false;
            }
        }
        if (terminator.kind == TerminatorKind::ConditionalBranch && !terminator.loopHeader && terminator.mergeBlock == InvalidControlFlowId && terminator.trueBlock != terminator.falseBlock) {
            const auto* loop = innermostLoop(structural, block.id);
            if (!exitsLoop(loop, terminator.trueBlock) && !exitsLoop(loop, terminator.falseBlock)) {
                return false;
            }
        }
        if (terminator.mergeBlock == InvalidControlFlowId) {
            continue;
        }
        if (terminator.mergeBlock == block.id || !structural.Dominates(block.id, terminator.mergeBlock)) {
            return false;
        }
        if (terminator.loopHeader && (terminator.continueBlock == terminator.mergeBlock || !structural.Dominates(block.id, terminator.continueBlock))) {
            return false;
        }
        const auto* loop = terminator.loopHeader ? &block : innermostLoop(structural, block.id);
        const auto memberFits = [&](const BasicBlock& member) {
            if (inConstruct(block, member.id)) {
                if (member.id != block.id && member.terminator.mergeBlock != InvalidControlFlowId && !inConstruct(block, member.terminator.mergeBlock)) {
                    return false;
                }
                if (member.id != block.id && !std::all_of(member.predecessors.begin(), member.predecessors.end(), [&](std::uint32_t predecessor) { return inConstruct(block, predecessor); })) {
                    return false;
                }
                if (!std::all_of(member.successors.begin(), member.successors.end(), [&](std::uint32_t successor) { return inConstruct(block, successor) || successor == terminator.mergeBlock || exitsLoop(loop, successor); })) {
                    return false;
                }
            } else if (terminator.loopHeader && inContinue(block, member.id)) {
                if (!std::all_of(member.successors.begin(), member.successors.end(), [&](std::uint32_t successor) { return inContinue(block, successor) || successor == block.id || successor == terminator.mergeBlock; })) {
                    return false;
                }
            }
            return true;
        };
        if (walkConstructs) {
            auto members = dominatedBlocks(structural, block.id, terminator.mergeBlock);
            if (terminator.loopHeader) {
                const auto continueMembers = dominatedBlocks(structural, terminator.continueBlock);
                members.insert(members.end(), continueMembers.begin(), continueMembers.end());
                sortUnique(members);
            }
            if (!std::all_of(members.begin(), members.end(), [&](std::uint32_t memberId) { return memberFits(graph.FindBlock(memberId)); })) {
                return false;
            }
        } else if (!std::all_of(graph.blocks.begin(), graph.blocks.end(), memberFits)) {
            return false;
        }
        if (terminator.loopHeader) {
            const auto& predecessors = graph.FindBlock(terminator.continueBlock).predecessors;
            if (!std::all_of(predecessors.begin(), predecessors.end(), [&](std::uint32_t predecessor) { return inConstruct(block, predecessor) || inContinue(block, predecessor); })) {
                return false;
            }
        }
    }
    return true;
}

}
