#include "Optimization/NanFlagPruner.hpp"
#include "IntermediateRepresentation/IrBuilder.hpp"
#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ShaderRecompiler {
namespace {

constexpr std::uint8_t Low = NanCheckLowHalf;
constexpr std::uint8_t High = NanCheckHighHalf;
constexpr std::uint8_t Word = NanCheckWord;
constexpr std::size_t SearchLimit = 256u;
constexpr std::size_t DenseIdLimit = 8192u;

bool Immediate(const IrValue& value, std::uint32_t& result) {
    const IrValue* resolved = value.Resolve();
    if (!resolved->HasImmediate()) return false;
    result = resolved->ImmediateU32();
    return true;
}

std::uint8_t KeptByMask(std::uint32_t mask) {
    std::uint8_t lanes = 0;
    if ((mask & 0x7fffu) == 0x7fffu) lanes |= Low;
    if (((mask >> 16u) & 0x7fffu) == 0x7fffu) lanes |= High;
    if ((mask & 0x7fffffffu) == 0x7fffffffu) lanes |= Word;
    return lanes;
}

std::uint8_t KeptBySignFlip(std::uint32_t flip) {
    std::uint8_t lanes = 0;
    if ((flip & 0x7fffu) == 0u) lanes |= Low;
    if (((flip >> 16u) & 0x7fffu) == 0u) lanes |= High;
    if ((flip & 0x7fffffffu) == 0u) lanes |= Word;
    return lanes;
}

std::uint8_t ZeroExponentTest(const IrValue& condition, const IrValue& value) {
    const IrValue* test = condition.Resolve();
    if (test->Opcode() != IrOpcode::IEqual32 || test->ArgumentCount() != 2u) return 0u;
    for (std::size_t side = 0; side < 2u; ++side) {
        std::uint32_t zero = 0;
        std::uint32_t mask = 0;
        const IrValue* masked = test->Argument(side)->Resolve();
        if (!Immediate(*test->Argument(1u - side), zero) || zero != 0u || masked->Opcode() != IrOpcode::BitwiseAnd32 || masked->ArgumentCount() != 2u) continue;
        for (std::size_t operand = 0; operand < 2u; ++operand) {
            if (masked->Argument(operand)->Resolve() != &value || !Immediate(*masked->Argument(1u - operand), mask)) continue;
            std::uint8_t lanes = 0;
            if ((mask & 0x7c00u) == 0x7c00u) lanes |= Low;
            if (((mask >> 16u) & 0x7c00u) == 0x7c00u) lanes |= High;
            if ((mask & 0x7f800000u) == 0x7f800000u) lanes |= Word;
            return lanes;
        }
    }
    return 0u;
}

std::uint8_t Propagate(const IrValue& user, std::size_t argument, std::uint8_t lane) {
    std::uint32_t immediate = 0;
    switch (user.Opcode()) {
        case IrOpcode::SelectU32:
        case IrOpcode::SelectF32:
            return argument == 2u && user.ArgumentCount() == 3u ? lane & ZeroExponentTest(*user.Argument(0u), *user.Argument(2u)->Resolve()) : 0u;
        case IrOpcode::FPAdd16x2:
        case IrOpcode::FPMul16x2:
        case IrOpcode::FPFma16x2:
            return lane & (Low | High);
        case IrOpcode::FPAdd32:
        case IrOpcode::FPSub32:
        case IrOpcode::FPMul32:
        case IrOpcode::FPFma32:
        case IrOpcode::FPMad32:
        case IrOpcode::BitCastU32F32:
        case IrOpcode::BitCastF32U32:
            return lane & Word;
        case IrOpcode::BitCastF16U16:
        case IrOpcode::BitCastU16F16:
        case IrOpcode::ConvertU32U16:
        case IrOpcode::ConvertU16U32:
            return lane & Low;
        case IrOpcode::ConvertF32F16:
            return (lane & Low) != 0u ? Word : 0u;
        case IrOpcode::ConvertF16F32:
            return (lane & Word) != 0u ? Low : 0u;
        case IrOpcode::BitwiseOr32:
            return lane;
        case IrOpcode::PackHalf2x16:
            return lane & (Low | High);
        case IrOpcode::CompositeConstructF32x2:
            return (lane & Word) == 0u || argument > 1u ? 0u : argument == 0u ? Low : High;

        case IrOpcode::BitwiseAnd32:
            return user.ArgumentCount() == 2u && Immediate(*user.Argument(1u - argument), immediate) ? lane & KeptByMask(immediate) : 0u;
        case IrOpcode::BitwiseXor32:
            return user.ArgumentCount() == 2u && Immediate(*user.Argument(1u - argument), immediate) ? lane & KeptBySignFlip(immediate) : 0u;
        case IrOpcode::ShiftLeftLogical32:
            return argument == 0u && Immediate(*user.Argument(1u), immediate) && immediate == 16u && (lane & Low) != 0u ? High : 0u;
        case IrOpcode::ShiftRightLogical32:
            return argument == 0u && Immediate(*user.Argument(1u), immediate) && immediate == 16u && (lane & High) != 0u ? Low : 0u;
        case IrOpcode::BitFieldUExtract: {
            std::uint32_t offset = 0;
            std::uint32_t count = 0;
            if (argument != 0u || user.ArgumentCount() != 3u || !Immediate(*user.Argument(1u), offset) || !Immediate(*user.Argument(2u), count) || count != 16u) return 0u;
            if (offset == 0u) return lane & Low;
            if (offset == 16u && (lane & High) != 0u) return Low;
            return 0u;
        }
        default:
            return 0u;
    }
}

struct KeptEntry {
    const IrValue* key = nullptr;
    std::uint8_t lanes = 0;
};

struct SeenEntry {
    const IrValue* key = nullptr;
    std::uint32_t stamp = 0;
    std::uint8_t lanes = 0;
};

class PruneContext {
public:
    PruneContext(std::size_t checkDenseSize, std::size_t seenDenseSize, const std::vector<IrValue*>& writes)
        : keptDense(checkDenseSize), seenDense(seenDenseSize) {
        keptTouched.reserve(32u);
        pending.reserve(64u);
        if (writes.empty()) return;
        std::uint32_t maxWriteId = 0;
        for (const IrValue* w : writes) {
            if (w != nullptr && w->Id() < DenseIdLimit) {
                maxWriteId = std::max(maxWriteId, w->Id());
                hasLaneWrites = true;
            } else if (w != nullptr) {
                hasLaneWrites = true;
            }
        }
        if (!hasLaneWrites) return;
        laneWriteDense.assign(static_cast<std::size_t>(maxWriteId) + 1u, nullptr);
        for (const IrValue* w : writes) {
            if (w == nullptr) continue;
            const std::uint32_t id = w->Id();
            if (id < laneWriteDense.size()) {
                if (laneWriteDense[id] == nullptr || laneWriteDense[id] == w) {
                    laneWriteDense[id] = w;
                    continue;
                }
            }
            laneWriteOverflow.insert(w);
        }
    }

    [[nodiscard]] bool HasKept() const {
        return hasKept;
    }

    void ClearKept() {
        for (const std::uint32_t idx : keptTouched) {
            keptDense[idx] = {};
        }
        keptTouched.clear();
        if (!keptOverflow.empty()) keptOverflow.clear();
        hasKept = false;
    }

    void AddKept(const IrValue* value, std::uint8_t lanes) {
        hasKept = true;
        const std::uint32_t id = value->Id();
        if (id < keptDense.size()) {
            auto& entry = keptDense[id];
            if (entry.key == nullptr) {
                entry.key = value;
                entry.lanes = lanes;
                keptTouched.push_back(id);
                return;
            }
            if (entry.key == value) {
                entry.lanes |= lanes;
                return;
            }
        }
        keptOverflow[value] |= lanes;
    }

    [[nodiscard]] std::uint8_t LookupKept(const IrValue* value) const {
        const std::uint32_t id = value->Id();
        if (id < keptDense.size() && keptDense[id].key == value) {
            return keptDense[id].lanes;
        }
        if (!keptOverflow.empty()) {
            if (const auto found = keptOverflow.find(value); found != keptOverflow.end()) {
                return found->second;
            }
        }
        return 0u;
    }

    [[nodiscard]] bool ContainsLaneWrite(const IrValue* user) const {
        const std::uint32_t id = user->Id();
        if (id < laneWriteDense.size() && laneWriteDense[id] == user) {
            return true;
        }
        return !laneWriteOverflow.empty() && laneWriteOverflow.contains(user);
    }

    bool Reaches(IrValue& start, std::uint8_t lane) {
        if (++currentStamp == 0u) {
            for (auto& entry : seenDense) {
                entry.stamp = 0u;
            }
            currentStamp = 1u;
        }
        if (!seenOverflow.empty()) seenOverflow.clear();
        pending.clear();
        pending.emplace_back(&start, lane);
        std::size_t steps = 0;
        while (!pending.empty() && steps++ < SearchLimit) {
            const auto [value, lanes] = pending.back();
            pending.pop_back();
            if (MarkVisited(value, lanes)) continue;
            if ((LookupKept(value) & lanes) != 0u) return true;
            for (IrValue* user : value->Uses()) {
                if (user == nullptr || user->Parent() == nullptr) continue;
                if (user->IsIdentity()) {
                    pending.emplace_back(user, lanes);
                    continue;
                }
                const std::size_t argCount = user->ArgumentCount();
                const bool canBeLaneWrite = hasLaneWrites && argCount == 3u;
                for (std::size_t argument = 0; argument < argCount; ++argument) {
                    if (user->Argument(argument) != value) continue;
                    const bool laneWrite = argument == 1u && canBeLaneWrite && ContainsLaneWrite(user);
                    const std::uint8_t next = laneWrite ? lanes : Propagate(*user, argument, lanes);
                    if (next != 0u) pending.emplace_back(user, next);
                }
            }
        }
        return false;
    }

private:
    bool MarkVisited(const IrValue* value, std::uint8_t lanes) {
        const std::uint32_t id = value->Id();
        if (id < seenDense.size()) {
            auto& entry = seenDense[id];
            if (entry.stamp != currentStamp) {
                entry.stamp = currentStamp;
                entry.key = value;
                entry.lanes = lanes;
                return false;
            }
            if (entry.key == value) {
                if ((entry.lanes & lanes) == lanes) return true;
                entry.lanes |= lanes;
                return false;
            }
        }
        auto& visited = seenOverflow[value];
        if ((visited & lanes) == lanes) return true;
        visited |= lanes;
        return false;
    }

    std::vector<KeptEntry> keptDense;
    std::vector<std::uint32_t> keptTouched;
    std::unordered_map<const IrValue*, std::uint8_t> keptOverflow;
    std::vector<SeenEntry> seenDense;
    std::unordered_map<const IrValue*, std::uint8_t> seenOverflow;
    std::vector<const IrValue*> laneWriteDense;
    std::unordered_set<const IrValue*> laneWriteOverflow;
    std::vector<std::pair<IrValue*, std::uint8_t>> pending;
    std::uint32_t currentStamp = 0;
    bool hasKept = false;
    bool hasLaneWrites = false;
};

}

NanFlagPruneStats NanFlagPruner::Prune(IrProgram& program) const {
    NanFlagPruneStats stats;
    auto& checks = program.Metadata().nanSpeculationChecks;
    if (checks.empty()) {
        program.Metadata().nanSpeculationLaneWrites.clear();
        return stats;
    }
    bool needsPrune = false;
    std::uint32_t maxCheckId = 0;
    std::uint32_t prevRegion = checks.front().region;
    std::uint32_t prevEpoch = checks.front().execEpoch;
    for (std::size_t i = 0; i < checks.size(); ++i) {
        const auto& c = checks[i];
        if ((c.lanes & (Low | High | Word)) == 0u || (i > 0u && c.region == prevRegion && c.execEpoch == prevEpoch)) {
            needsPrune = true;
        }
        prevRegion = c.region;
        prevEpoch = c.execEpoch;
        if (c.value != nullptr) {
            const std::uint32_t id = c.value->Resolve()->Id();
            if (id < DenseIdLimit) maxCheckId = std::max(maxCheckId, id);
        }
    }
    if (!needsPrune) {
        checks.clear();
        program.Metadata().nanSpeculationLaneWrites.clear();
        return stats;
    }
    IrBuilder builder(program);
    const std::size_t checkDenseSize = static_cast<std::size_t>(maxCheckId) + 1u;
    const std::size_t seenDenseSize = std::min<std::size_t>(DenseIdLimit, std::max<std::size_t>(512u, checkDenseSize * 2u + 256u));
    PruneContext context(checkDenseSize, seenDenseSize, program.Metadata().nanSpeculationLaneWrites);
    IrValue* falseConst = nullptr;
    std::uint32_t region = checks.back().region;
    std::uint32_t epoch = checks.back().execEpoch;
    for (auto check = checks.rbegin(); check != checks.rend(); ++check) {
        if (check->region != region || check->execEpoch != epoch) {
            context.ClearKept();
            region = check->region;
            epoch = check->execEpoch;
        }
        IrValue* value = check->value->Resolve();
        IrValue* condition = check->condition;
        if (condition == nullptr || condition->Parent() == nullptr || !condition->HasUses()) continue;
        const std::uint8_t activeLanes = check->lanes & (Low | High | Word);
        bool covered = activeLanes == 0u;
        if (!covered && context.HasKept()) {
            covered = true;
            for (const std::uint8_t lane : {Low, High, Word}) {
                if ((activeLanes & lane) != 0u && !context.Reaches(*value, lane)) {
                    covered = false;
                    break;
                }
            }
        }
        if (covered) {
            if (falseConst == nullptr) falseConst = &builder.ConstantBool(false);
            condition->ReplaceAllUsesWith(falseConst);
            ++stats.removedChecks;
            continue;
        }
        context.AddKept(value, check->lanes);
    }
    checks.clear();
    program.Metadata().nanSpeculationLaneWrites.clear();
    return stats;
}

}
