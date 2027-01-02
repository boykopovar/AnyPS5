#define SPV_ENABLE_UTILITY_CODE
#include <spirv/unified1/spirv.hpp>
#include "prx/libSceAgcDriver/Graphics/include/SpirvStoreReach.hpp"
#include <algorithm>

namespace AgcDriver::Graphics {

namespace {

constexpr std::uint64_t GuestAddressEnd = std::uint64_t{1} << 48u;
constexpr std::uint32_t RangeBudget = 4096;
constexpr std::uint32_t ConditionDepth = 64;
constexpr std::uint32_t SumDepth = 4;
constexpr std::uint32_t ClampDepth = 2;

std::uint64_t widest(std::uint32_t width) {
    return width >= 64u ? std::numeric_limits<std::uint64_t>::max() : (std::uint64_t{1} << width) - 1u;
}

}

SpirvStoreReach::SpirvStoreReach(std::span<const std::uint32_t> module) : words(module) {
    if (words.size() < 5 || words[0] != spv::MagicNumber || words[3] > words.size()) {
        valid = false;
        return;
    }
    offsets.resize(words[3]);
    blocks.resize(words[3]);
    types.resize(words[3]);
    read();
}

void SpirvStoreReach::enter(std::uint32_t target, std::uint32_t condition, bool taken) {
    if (target >= offsets.size()) {
        valid = false;
        return;
    }
    auto& entry = entries[target];
    if (offsets[target] != 0) {
        ++entry.later;
        return;
    }
    ++entry.forward;
    entry.from = block;
    entry.condition = condition;
    entry.taken = taken;
}

void SpirvStoreReach::read() {
    std::uint32_t function = 0;
    std::uint32_t parameter = 0;
    for (std::size_t at = 5; at < words.size() && valid;) {
        const auto count = words[at] >> 16u;
        const auto opcode = words[at] & 0xffffu;
        if (count == 0 || at + count > words.size()) {
            valid = false;
            return;
        }
        const auto operands = words.subspan(at, count);
        bool hasResult = false;
        bool hasType = false;
        spv::HasResultAndType(static_cast<spv::Op>(opcode), &hasResult, &hasType);
        const std::size_t resultAt = hasType ? 2u : 1u;
        if (hasResult) {
            if (count <= resultAt || operands[resultAt] >= offsets.size()) {
                valid = false;
                return;
            }
            const auto id = operands[resultAt];
            if (opcode == spv::OpLabel) block = id;
            offsets[id] = static_cast<std::uint32_t>(at);
            blocks[id] = block;
            if (hasType) types[id] = operands[1];
            if (opcode == spv::OpFunction) {
                function = id;
                parameter = 0;
                block = 0;
            }
            if (opcode == spv::OpFunctionParameter) parameters[id] = {function, parameter++};
            if (opcode == spv::OpFunctionCall && count > 3) calls[operands[3]].push_back(id);
        }
        if ((opcode == spv::OpSelectionMerge || opcode == spv::OpLoopMerge) && count > 1) headers[operands[1]] = block;
        if (opcode == spv::OpLoopMerge) loops.insert(block);
        if (opcode == spv::OpBranch && count == 2) enter(operands[1], 0, false);
        if (opcode == spv::OpBranchConditional && count >= 4) {
            enter(operands[2], operands[1], true);
            enter(operands[3], operands[1], false);
        }
        if (opcode == spv::OpSwitch && count > 2) {
            enter(operands[2], 0, false);
            const auto selector = operands[1] < types.size() ? width(operands[1]) : 0u;
            const std::size_t literal = selector > 32u ? 2u : 1u;
            for (std::size_t target = 3u + literal; target < count; target += literal + 1u) enter(operands[target], 0, false);
        }
        at += count;
    }
}

std::span<const std::uint32_t> SpirvStoreReach::instruction(std::uint32_t id) const {
    if (id >= offsets.size() || offsets[id] == 0) return {};
    return words.subspan(offsets[id], words[offsets[id]] >> 16u);
}

std::span<const std::uint32_t> SpirvStoreReach::instruction(std::uint32_t id, std::uint32_t opcode, std::size_t size) const {
    const auto found = instruction(id);
    if (found.size() != size || (found[0] & 0xffffu) != opcode) return {};
    return found;
}

std::uint32_t SpirvStoreReach::width(std::uint32_t id) const {
    const auto type = id < types.size() ? instruction(types[id], spv::OpTypeInt, 4u) : std::span<const std::uint32_t>{};
    return type.empty() ? 64u : type[2];
}

std::optional<std::uint64_t> SpirvStoreReach::constant(std::uint32_t id) const {
    const auto found = instruction(id);
    if (found.size() < 4 || (found[0] & 0xffffu) != spv::OpConstant || instruction(types[id], spv::OpTypeInt, 4u).empty()) return std::nullopt;
    const auto bits = width(id);
    if (bits == 32u && found.size() == 4) return found[3];
    if (bits == 64u && found.size() == 5) return found[3] | static_cast<std::uint64_t>(found[4]) << 32u;
    return std::nullopt;
}

std::span<const std::uint32_t> SpirvStoreReach::addressLookup(std::uint32_t pointer) const {
    const auto converted = instruction(pointer, spv::OpConvertUToPtr, 4u);
    if (converted.empty()) return {};
    const auto lookup = [&](std::uint32_t id) -> std::span<const std::uint32_t> {
        const auto call = instruction(id, spv::OpFunctionCall, 7u);
        if (call.empty() || width(id) != 64u || width(call[4]) != 64u || width(call[5]) != 32u || width(call[6]) != 32u) return {};
        return call;
    };
    if (const auto call = lookup(converted[3]); !call.empty()) return call;
    const auto offset = instruction(converted[3], spv::OpIAdd, 5u);
    if (offset.empty()) return {};
    if (constant(offset[4])) return lookup(offset[3]);
    return constant(offset[3]) ? lookup(offset[4]) : std::span<const std::uint32_t>{};
}

void SpirvStoreReach::learn(Facts& facts, std::uint32_t condition, bool value, std::uint32_t depth) const {
    if (condition == 0 || depth == 0 || !facts.emplace(condition, value).second) return;
    if (const auto inverted = instruction(condition, spv::OpLogicalNot, 4u); !inverted.empty()) learn(facts, inverted[3], !value, depth - 1u);
    const auto joined = instruction(condition, value ? spv::OpLogicalAnd : spv::OpLogicalOr, 5u);
    if (joined.empty()) return;
    learn(facts, joined[3], value, depth - 1u);
    learn(facts, joined[4], value, depth - 1u);
}

SpirvStoreReach::Facts SpirvStoreReach::factsIn(std::uint32_t inside) const {
    Facts facts;
    for (auto current = inside; current != 0;) {
        std::uint32_t before = 0;
        if (const auto header = headers.find(current); header != headers.end()) {
            before = header->second;
        } else {
            const auto entry = entries.find(current);
            if (entry == entries.end() || entry->second.forward != 1 || (entry->second.later != 0 && !loops.contains(current))) break;
            learn(facts, entry->second.condition, entry->second.taken, ConditionDepth);
            before = entry->second.from;
        }
        if (before == 0 || offsets[before] >= offsets[current]) break;
        current = before;
    }
    return facts;
}

std::optional<SpirvStoreReach::Clamp> SpirvStoreReach::clamp(std::uint32_t id, std::uint32_t depth) const {
    const auto selected = instruction(id, spv::OpSelect, 6u);
    if (depth == 0 || selected.empty() || width(id) != 32u) return std::nullopt;
    const auto compared = instruction(selected[3]);
    if (compared.size() != 5 || compared[3] != selected[4] || compared[4] != selected[5]) return std::nullopt;
    const auto opcode = compared[0] & 0xffffu;
    if (opcode != spv::OpULessThan && opcode != spv::OpUGreaterThan) return std::nullopt;
    const auto first = constant(selected[4]);
    const auto bound = first ? first : constant(selected[5]);
    if (!bound) return std::nullopt;
    const bool minimum = opcode == spv::OpULessThan;
    Clamp found{static_cast<std::uint32_t>(*bound), first ? selected[5] : selected[4], minimum};
    if (const auto inner = clamp(found.value, depth - 1u); inner && inner->minimum == minimum) {
        found.bound = minimum ? std::min(found.bound, inner->bound) : std::max(found.bound, inner->bound);
        found.value = inner->value;
    }
    return found;
}

void SpirvStoreReach::sum(std::uint32_t id, bool added, std::uint32_t depth, std::vector<Term>& terms) const {
    const auto plus = instruction(id, spv::OpIAdd, 5u);
    const auto minus = instruction(id, spv::OpISub, 5u);
    if (depth == 0 || (plus.empty() && minus.empty())) {
        terms.push_back({id, added});
        return;
    }
    const auto operands = plus.empty() ? minus : plus;
    sum(operands[3], added, depth - 1u, terms);
    sum(operands[4], plus.empty() ? !added : added, depth - 1u, terms);
}

std::optional<SpirvStoreReach::Range> SpirvStoreReach::median(std::uint32_t id) const {
    if (width(id) != 32u) return std::nullopt;
    std::vector<Term> terms;
    sum(id, true, SumDepth, terms);
    std::uint32_t bounds = 0;
    std::uint32_t value = 0;
    std::optional<Clamp> minimum;
    std::optional<Clamp> maximum;
    for (const auto& term : terms) {
        if (const auto known = constant(term.id)) {
            bounds += term.added ? static_cast<std::uint32_t>(*known) : 0u - static_cast<std::uint32_t>(*known);
            continue;
        }
        if (term.added) {
            if (value != 0) return std::nullopt;
            value = term.id;
            continue;
        }
        const auto clamped = clamp(term.id, ClampDepth);
        if (!clamped) return std::nullopt;
        auto& side = clamped->minimum ? minimum : maximum;
        if (side) return std::nullopt;
        side = clamped;
    }
    if (value == 0 || !minimum || !maximum || minimum->value != value || maximum->value != value) return std::nullopt;
    if (minimum->bound > maximum->bound || bounds != minimum->bound + maximum->bound) return std::nullopt;
    return Range{minimum->bound, maximum->bound};
}

SpirvStoreReach::Range SpirvStoreReach::range(std::uint32_t id, const Facts& facts, std::uint32_t& budget) const {
    const Range any{0, widest(width(id))};
    const auto found = instruction(id);
    if (budget == 0 || found.empty()) return any;
    --budget;
    if (const auto known = constant(id)) return {*known, *known};
    switch (found[0] & 0xffffu) {
        case spv::OpUConvert: {
            const auto source = range(found[3], facts, budget);
            return source.high <= any.high ? source : any;
        }
        case spv::OpSelect: {
            if (const auto fact = facts.find(found[3]); fact != facts.end()) return range(found[fact->second ? 4 : 5], facts, budget);
            const auto first = range(found[4], facts, budget);
            const auto second = range(found[5], facts, budget);
            return {std::min(first.low, second.low), std::max(first.high, second.high)};
        }
        case spv::OpISub: return median(id).value_or(any);
        case spv::OpIAdd: {
            if (const auto between = median(id)) return *between;
            const auto first = range(found[3], facts, budget);
            const auto second = range(found[4], facts, budget);
            return first.high <= any.high - second.high ? Range{first.low + second.low, first.high + second.high} : any;
        }
        case spv::OpShiftLeftLogical: {
            const auto shift = constant(found[4]);
            if (!shift || *shift >= width(id)) return any;
            const auto source = range(found[3], facts, budget);
            return source.high <= any.high >> *shift ? Range{source.low << *shift, source.high << *shift} : any;
        }
        case spv::OpBitwiseOr: {
            const auto first = range(found[3], facts, budget);
            const auto second = range(found[4], facts, budget);
            const auto disjoint = [&](std::uint32_t shifted, const Range& below) {
                const auto high = instruction(shifted, spv::OpShiftLeftLogical, 5u);
                const auto shift = high.empty() ? std::nullopt : constant(high[4]);
                return shift && *shift < 64u && below.high >> *shift == 0;
            };
            if ((disjoint(found[3], second) || disjoint(found[4], first)) && first.high <= any.high - second.high) return {first.low + second.low, first.high + second.high};
            return {std::max(first.low, second.low), any.high};
        }
        case spv::OpFunctionParameter: {
            const auto parameter = parameters.find(id);
            const auto callers = parameter == parameters.end() ? calls.end() : calls.find(parameter->second.function);
            if (callers == calls.end()) return any;
            Range passed{any.high, 0};
            for (const auto call : callers->second) {
                const auto arguments = instruction(call);
                if (arguments.size() <= 4u + parameter->second.index) return any;
                const auto argument = range(arguments[4u + parameter->second.index], factsIn(blocks[call]), budget);
                passed = {std::min(passed.low, argument.low), std::max(passed.high, argument.high)};
            }
            return passed;
        }
        default: return any;
    }
}

bool SpirvStoreReach::LeavesGuestMemory(std::uint32_t pointer) const {
    if (!valid) return false;
    const auto lookup = addressLookup(pointer);
    if (lookup.empty()) return false;
    auto budget = RangeBudget;
    return range(lookup[4], factsIn(blocks[lookup[2]]), budget).low >= GuestAddressEnd;
}

}
