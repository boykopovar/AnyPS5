#include "StencilReplay.hpp"
#include "Optimization/MaskedSelectEliminator.hpp"
#include "Optimization/SrtWalker/SrtInstructionPredicates.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <functional>
#include <iterator>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <stdexcept>
#include <unordered_map>

namespace ShaderRecompiler {

namespace {

bool Boolean(const IrValue* value, bool expected) {
    if (value == nullptr) return expected;
    value = value->Resolve();
    return value->Type() == IrType::U1 && value->HasImmediate() && value->ImmediateBool() == expected;
}

bool Implies(const IrValue* left, const IrValue* right, unsigned depth = 0) {
    if (depth > 32u) return false;
    if (left) left = left->Resolve();
    if (right) right = right->Resolve();
    if (left == right || Boolean(left, false) || Boolean(right, true)) return true;
    if (!left || !right) return false;
    if (left->Opcode() == IrOpcode::LogicalAnd) return Implies(left->Argument(0), right, depth + 1u) || Implies(left->Argument(1), right, depth + 1u);
    if (right->Opcode() == IrOpcode::LogicalAnd) return Implies(left, right->Argument(0), depth + 1u) && Implies(left, right->Argument(1), depth + 1u);
    if (left->Opcode() == IrOpcode::LogicalOr) return Implies(left->Argument(0), right, depth + 1u) && Implies(left->Argument(1), right, depth + 1u);
    if (right->Opcode() == IrOpcode::LogicalOr) return Implies(left, right->Argument(0), depth + 1u) || Implies(left, right->Argument(1), depth + 1u);
    return false;
}

bool ImpliesNot(const IrValue* left, const IrValue* right) {
    if (left == nullptr || right == nullptr) return false;
    left = left->Resolve();
    right = right->Resolve();
    return (left->Opcode() == IrOpcode::LogicalNot && left->ArgumentCount() == 1u && left->Argument(0)->Resolve() == right) ||
           (right->Opcode() == IrOpcode::LogicalNot && right->ArgumentCount() == 1u && right->Argument(0)->Resolve() == left);
}

struct ReplayMask {
    const IrValue* low = nullptr;
    const IrValue* high = nullptr;
};

bool Immediate(const IrValue* value, std::uint32_t expected) {
    value = value->Resolve();
    return value->HasImmediate() && value->Type() == IrType::U32 && value->ImmediateU32() == expected;
}

bool FaultControlFlowAcyclic(const IrProgram& program) {
    const auto& blocks = program.BlockOrder();
    const auto& metadata = program.Metadata().blockInfo;
    if (blocks.empty() || blocks.size() != metadata.size() || blocks.size() > 4096u) return false;
    std::map<std::uint32_t, std::size_t> indices;
    std::set<const IrBlock*> owned;
    for (std::size_t index = 0; index < blocks.size(); ++index) if (!blocks[index] || !owned.insert(blocks[index]).second || !indices.emplace(metadata[index].id, index).second) return false;
    std::vector<std::vector<std::size_t>> successors(blocks.size());
    for (std::size_t index = 0; index < blocks.size(); ++index) {
        const auto& term = metadata[index].terminator;
        if (term.loopHeader) return false;
        const auto edge = [&](std::uint32_t id) {
            const auto found = indices.find(id);
            if (found == indices.end()) return false;
            successors[index].push_back(found->second);
            return true;
        };
        if (term.kind == TerminatorKind::Branch) { if (!edge(term.trueBlock)) return false; }
        else if (term.kind == TerminatorKind::ConditionalBranch) { if (!metadata[index].condition || !edge(term.trueBlock) || !edge(term.falseBlock)) return false; }
        else if (term.kind != TerminatorKind::Return) return false;
        std::set<const IrBlock*> expected;
        for (const auto next : successors[index]) expected.insert(blocks[next]);
        const std::set<const IrBlock*> actual(blocks[index]->Successors().begin(), blocks[index]->Successors().end());
        if (actual != expected) return false;
    }
    std::vector<unsigned> colors(blocks.size());
    std::vector<std::pair<std::size_t, std::size_t>> pending{{0u, 0u}};
    colors[0u] = 1u;
    while (!pending.empty()) {
        auto& [block, edge] = pending.back();
        if (edge == successors[block].size()) { colors[block] = 2u; pending.pop_back(); continue; }
        const auto next = successors[block][edge++];
        if (colors[next] == 1u) return false;
        if (colors[next] == 2u) continue;
        colors[next] = 1u;
        pending.emplace_back(next, 0u);
    }
    return true;
}

const IrValue* Other(const IrValue* value, std::uint32_t immediate) {
    if (value->ArgumentCount() != 2u) return nullptr;
    const IrValue* left = value->Argument(0)->Resolve();
    const IrValue* right = value->Argument(1)->Resolve();
    if (Immediate(left, immediate)) return right;
    if (Immediate(right, immediate)) return left;
    return nullptr;
}

class WaveUniformValues {
public:
    explicit WaveUniformValues(const IrProgram& program) : program(program) {}

    bool Uniform(const IrValue* value, unsigned depth = 0) {
        if (depth > 128u) return false;
        value = value->Resolve();
        if (value->HasImmediate()) return true;
        if (const auto found = values.find(value); found != values.end()) return found->second == 2u;
        values[value] = 1u;
        const auto opcode = value->Opcode();
        bool accepted = opcode == IrOpcode::GetUserData || opcode == IrOpcode::GetShaderBase || opcode == IrOpcode::GetSrtResource;
        const bool rawRead = (opcode == IrOpcode::ReadConstBuffer || opcode == IrOpcode::LoadAddressU32) && Detail::IsRawRead(program.Resources(), *value);
        const bool transfer = rawRead || Detail::IsRuntimeUniformOp(opcode) || Detail::IsDescriptorHandle(opcode) || opcode == IrOpcode::ReadConst || opcode == IrOpcode::FPOrdLessThan32 || opcode == IrOpcode::FPOrdGreaterThan32 || opcode == IrOpcode::FPRecip32 || opcode == IrOpcode::FPRecipIFlag32;
        if (!accepted && transfer && !value->MayHaveSideEffects() && value->ArgumentCount() != 0u) {
            accepted = std::all_of(value->Arguments().begin(), value->Arguments().end(), [&](const IrValue* argument) { return Uniform(argument, depth + 1u); });
        }
        values[value] = accepted ? 2u : 3u;
        return accepted;
    }

private:
    const IrProgram& program;
    std::unordered_map<const IrValue*, unsigned> values;
};

class MaskReplaySafety {
public:
    explicit MaskReplaySafety(const IrProgram& program) : program(program), waveSize(program.WaveSize()) {}

    bool Check() {
        if (program.Resources().stage != IrShaderStage::Pixel || (waveSize != 32u && waveSize != 64u) || !paths()) return false;
        for (const auto* block : program.BlockOrder()) {
            for (const auto* value : block->Instructions()) {
                if (const auto mask = own(value)) {
                    if (!maskStable(*mask, 0u)) return false;
                    ownMasks.emplace(value, *mask);
                }
            }
        }
        for (const auto& info : program.Metadata().blockInfo) {
            if (info.terminator.kind != TerminatorKind::ConditionalBranch) continue;
            if (!controlProven(info)) return false;
        }
        for (const auto& [value, mask] : ownMasks) if (helperObserved(value)) return false;
        for (const auto* block : program.BlockOrder()) {
            for (const auto* value : block->Instructions()) {
                if ((value->Opcode() == IrOpcode::LaneId || value->Opcode() == IrOpcode::Ballot || value->Opcode() == IrOpcode::WqmU64) && !restricted.contains(value)) return false;
            }
        }
        for (const auto* value : restricted) {
            for (const auto& use : value->OperandUses()) {
                if (restricted.contains(use.user) || ownMasks.contains(use.user) || use.user->Opcode() == IrOpcode::Reference || use.user->Opcode() == IrOpcode::ReferenceU32) continue;
                return false;
            }
        }
        return true;
    }

private:
    enum class HelperMask : unsigned { Visiting, RealOnly, QuadStable, Uncertain };

    void restrict(const IrValue* value) {
        if (value && !value->HasImmediate()) restricted.insert(value);
    }

    void restrictSource(const IrValue* value, unsigned depth) {
        value = value->Resolve();
        if (depth > 64u || value->HasImmediate()) return;
        restrict(value);
        for (const auto* argument : value->Arguments()) restrictSource(argument, depth + 1u);
    }

    bool execEquivalent(const IrValue* left, const IrValue* right) const {
        const IrBlock* block = left->Parent();
        if (block == nullptr || block != right->Parent()) return false;
        bool between = false;
        for (const IrValue* instruction : block->Instructions()) {
            if (instruction == left || instruction == right) {
                if (between) return true;
                between = true;
                continue;
            }
            if (!between) continue;
            switch (instruction->Opcode()) {
                case IrOpcode::SetExec:
                case IrOpcode::SetExecLo:
                case IrOpcode::SetExecHi:
                case IrOpcode::Discard:
                case IrOpcode::Sendmsg:
                case IrOpcode::SetThreadBitScalarRegister:
                case IrOpcode::SetScalarMaskTag:
                    return false;
                default:
                    break;
            }
        }
        return false;
    }

    bool equivalentSource(const IrValue* left, const IrValue* right, unsigned depth) {
        if (depth > 64u) return false;
        left = left->Resolve();
        right = right->Resolve();
        if (left == right || sameValue(left, right)) return true;
        if (left->HasImmediate() || right->HasImmediate()) return left->HasImmediate() && right->HasImmediate() && left->Type() == right->Type() && left->ImmediateU64() == right->ImmediateU64();
        if (left->Opcode() != right->Opcode() || left->ArgumentCount() != right->ArgumentCount()) return false;
        if (left->Opcode() == IrOpcode::Ballot && !execEquivalent(left, right)) return false;
        for (std::size_t index = 0; index < left->ArgumentCount(); ++index) if (!equivalentSource(left->Argument(index), right->Argument(index), depth + 1u)) return false;
        return true;
    }

    bool equivalentWqm(const IrValue* left, const IrValue* right, unsigned depth) {
        left = left->Resolve();
        right = right->Resolve();
        if (left == right) return true;
        if (left->Opcode() != IrOpcode::WqmU64 || right->Opcode() != IrOpcode::WqmU64 || left->ArgumentCount() != 1u || right->ArgumentCount() != 1u) return false;
        return equivalentSource(left->Argument(0), right->Argument(0), depth + 1u);
    }

    struct OwnRecognition {
        ReplayMask mask;
        const IrValue* bit;
        const IrValue* shifted;
        const IrValue* amount;
        const IrValue* lane;
        const IrValue* half = nullptr;
        const IrValue* halfLane = nullptr;
        const IrValue* word = nullptr;
    };

    std::optional<OwnRecognition> recognizeOwn(const IrValue* value) const {
        value = value->Resolve();
        if (value->Opcode() != IrOpcode::INotEqual32) return std::nullopt;
        const IrValue* bit = Other(value, 0u);
        if (!bit || bit->Opcode() != IrOpcode::BitwiseAnd32) return std::nullopt;
        const IrValue* shifted = Other(bit, 1u);
        if (!shifted || shifted->Opcode() != IrOpcode::ShiftRightLogical32 || shifted->ArgumentCount() != 2u) return std::nullopt;
        const IrValue* amount = shifted->Argument(1)->Resolve();
        if (amount->Opcode() != IrOpcode::BitwiseAnd32) return std::nullopt;
        const IrValue* lane = Other(amount, 31u);
        if (!lane || lane->Opcode() != IrOpcode::LaneId) return std::nullopt;
        const IrValue* word = shifted->Argument(0)->Resolve();
        OwnRecognition result{ReplayMask{word, word}, bit, shifted, amount, lane};
        if (word->Opcode() == IrOpcode::SelectU32 && word->ArgumentCount() == 3u) {
            const IrValue* half = word->Argument(0)->Resolve();
            if (half->Opcode() != IrOpcode::ULessThan32 || half->ArgumentCount() != 2u || half->Argument(0)->Resolve()->Opcode() != IrOpcode::LaneId || !Immediate(half->Argument(1), 32u)) return std::nullopt;
            result.half = half;
            result.halfLane = half->Argument(0)->Resolve();
            result.word = word;
            result.mask = ReplayMask{word->Argument(1)->Resolve(), word->Argument(2)->Resolve()};
        } else if (waveSize != 32u && !word->HasImmediate()) return std::nullopt;
        return result;
    }

    std::optional<ReplayMask> own(const IrValue* value) {
        const auto recognized = recognizeOwn(value);
        if (!recognized) return std::nullopt;
        restrict(recognized->bit);
        restrict(recognized->shifted);
        restrict(recognized->amount);
        restrict(recognized->lane);
        if (recognized->half) {
            restrict(recognized->half);
            restrict(recognized->halfLane);
            restrict(recognized->word);
        }
        return recognized->mask;
    }

    const IrValue* ballotWord(const IrValue* word, std::uint32_t half) const {
        if (word->Opcode() != IrOpcode::CompositeExtractU32x4 || word->ArgumentCount() != 2u || !Immediate(word->Argument(1), half)) return nullptr;
        const IrValue* ballot = word->Argument(0)->Resolve();
        return ballot->Opcode() == IrOpcode::Ballot && ballot->ArgumentCount() == 1u ? ballot : nullptr;
    }

    bool everyLaneWord(const IrValue* word, std::uint32_t half) const {
        word = word->Resolve();
        if (const IrValue* ballot = ballotWord(word, half)) return Boolean(ballot->Argument(0), true);
        if (word->Opcode() != IrOpcode::CompositeExtractU64 || word->ArgumentCount() != 2u || !Immediate(word->Argument(1), half)) return false;
        const IrValue* wqm = word->Argument(0)->Resolve();
        if (wqm->Opcode() != IrOpcode::WqmU64 || wqm->ArgumentCount() != 1u) return false;
        const IrValue* source = wqm->Argument(0)->Resolve();
        return source->Opcode() == IrOpcode::CompositeConstructU64 && source->ArgumentCount() == 2u && everyLaneWord(source->Argument(0), 0u) && everyLaneWord(source->Argument(1), 1u);
    }

    bool ballotOfLanes(const IrValue* word, const IrValue* lanes, std::uint32_t half) const {
        word = word->Resolve();
        if (const IrValue* ballot = ballotWord(word, half)) return ballot->Argument(0)->Resolve() == lanes;
        if (word->Opcode() != IrOpcode::BitwiseAnd32 || word->ArgumentCount() != 2u) return false;
        return (ballotOfLanes(word->Argument(0), lanes, half) && everyLaneWord(word->Argument(1), half)) || (ballotOfLanes(word->Argument(1), lanes, half) && everyLaneWord(word->Argument(0), half));
    }

    bool maskStable(ReplayMask mask, unsigned depth) {
        if (depth > 128u) return false;
        mask = ReplayMask{mask.low->Resolve(), mask.high->Resolve()};
        const auto key = std::pair{mask.low->Id(), waveSize == 32u ? mask.low->Id() : mask.high->Id()};
        if (const auto found = masks.find(key); found != masks.end()) return found->second == 2u;
        masks[key] = 1u;
        bool valid = false;
        const auto finish = [&](bool accepted) {
            masks[key] = accepted ? 2u : 3u;
            if (accepted) { restrict(mask.low); if (waveSize != 32u) restrict(mask.high); }
            return accepted;
        };
        if ((Immediate(mask.low, 0u) && (waveSize == 32u || Immediate(mask.high, 0u))) || (Immediate(mask.low, 0xffffffffu) && (waveSize == 32u || Immediate(mask.high, 0xffffffffu)))) return finish(true);
        const IrValue* lowBallot = ballotWord(mask.low, 0u);
        const IrValue* highBallot = waveSize == 32u ? lowBallot : ballotWord(mask.high, 1u);
        if (lowBallot && highBallot) {
            valid = stable(lowBallot->Argument(0), depth + 1u) && stable(highBallot->Argument(0), depth + 1u);
            if (valid) { restrict(lowBallot); restrict(highBallot); }
        } else if (mask.low->Opcode() == IrOpcode::BitwiseAnd32 && (waveSize == 32u || mask.high->Opcode() == IrOpcode::BitwiseAnd32)) {
            const auto pair = [&](unsigned low, unsigned high) { return ReplayMask{mask.low->Argument(low)->Resolve(), waveSize == 32u ? mask.low->Argument(low)->Resolve() : mask.high->Argument(high)->Resolve()}; };
            valid = (maskStable(pair(0u, 0u), depth + 1u) && maskStable(pair(1u, 1u), depth + 1u)) || (waveSize != 32u && maskStable(pair(0u, 1u), depth + 1u) && maskStable(pair(1u, 0u), depth + 1u));
        } else if (mask.low->Opcode() == IrOpcode::CompositeExtractU64 && mask.low->ArgumentCount() == 2u && Immediate(mask.low->Argument(1), 0u)) {
            const IrValue* wqm = mask.low->Argument(0)->Resolve();
            const IrValue* highWqm = mask.high->Opcode() == IrOpcode::CompositeExtractU64 && mask.high->ArgumentCount() == 2u ? mask.high->Argument(0)->Resolve() : nullptr;
            const bool paired = waveSize == 32u || (highWqm != nullptr && Immediate(mask.high->Argument(1), 1u) && equivalentWqm(wqm, highWqm, depth));
            if (paired && wqm->Opcode() == IrOpcode::WqmU64 && wqm->ArgumentCount() == 1u) {
                const IrValue* source = wqm->Argument(0)->Resolve();
                valid = source->Opcode() == IrOpcode::CompositeConstructU64 && source->ArgumentCount() == 2u && maskStable(ReplayMask{source->Argument(0)->Resolve(), source->Argument(1)->Resolve()}, depth + 1u);
                if (valid) {
                    const auto provenance = helpers(ReplayMask{source->Argument(0)->Resolve(), source->Argument(1)->Resolve()}, depth + 1u);
                    valid = provenance == HelperMask::RealOnly || provenance == HelperMask::QuadStable;
                }
                if (valid) {
                    restrict(wqm);
                    restrict(source);
                    if (highWqm != wqm) restrictSource(highWqm, 0u);
                }
            }
        } else if (mask.low->IsPhi() && mask.low->ArgumentCount() != 0u && mask.low->ArgumentCount() == mask.low->PhiBlockCount() && (waveSize == 32u || (mask.high->IsPhi() && mask.high->Parent() == mask.low->Parent() && mask.high->ArgumentCount() == mask.high->PhiBlockCount()))) {
            valid = true;
            for (std::size_t index = 0; index < mask.low->PhiBlockCount(); ++index) {
                const IrValue* high = mask.low->Argument(index)->Resolve();
                if (waveSize != 32u) {
                    high = nullptr;
                    for (std::size_t highIndex = 0; highIndex < mask.high->PhiBlockCount(); ++highIndex) if (mask.high->PhiBlock(highIndex) == mask.low->PhiBlock(index)) high = mask.high->Argument(highIndex)->Resolve();
                }
                if (!high || !maskStable(ReplayMask{mask.low->Argument(index)->Resolve(), high}, depth + 1u)) { valid = false; break; }
            }
        }
        return finish(valid);
    }

    std::optional<std::uint32_t> onHelper(const IrValue* value, unsigned depth) {
        if (depth > 128u) return std::nullopt;
        value = value->Resolve();
        if (value->HasImmediate()) {
            if (value->Type() == IrType::Bool) return value->ImmediateBool() ? 1u : 0u;
            if (value->Type() == IrType::U32) return value->ImmediateU32();
            return std::nullopt;
        }
        if (const auto found = helperValues.find(value); found != helperValues.end()) return found->second;
        helperValues.emplace(value, std::nullopt);
        std::optional<std::uint32_t> result;
        const auto argument = [&](unsigned index) { return onHelper(value->Argument(index), depth + 1u); };
        if (value->Opcode() == IrOpcode::GetBuiltin && value->ArgumentCount() == 2u && Immediate(value->Argument(0), static_cast<std::uint32_t>(StageInputKind::HelperInvocation)) && Immediate(value->Argument(1), 0u)) result = 1u;
        else if (const auto mask = own(value)) {
            if (helpers(*mask, depth + 1u) == HelperMask::RealOnly) result = 0u;
        } else if (value->Opcode() == IrOpcode::LogicalNot && value->ArgumentCount() == 1u) {
            if (const auto source = argument(0u)) result = *source == 0u ? 1u : 0u;
        } else if (value->Opcode() == IrOpcode::LogicalAnd && value->ArgumentCount() == 2u) {
            const auto left = argument(0u), right = argument(1u);
            if ((left && *left == 0u) || (right && *right == 0u)) result = 0u;
            else if (left && right) result = 1u;
        } else if (value->Opcode() == IrOpcode::LogicalOr && value->ArgumentCount() == 2u) {
            const auto left = argument(0u), right = argument(1u);
            if ((left && *left != 0u) || (right && *right != 0u)) result = 1u;
            else if (left && right) result = 0u;
        } else if ((value->Opcode() == IrOpcode::IEqual32 || value->Opcode() == IrOpcode::INotEqual32) && value->ArgumentCount() == 2u) {
            const auto left = argument(0u), right = argument(1u);
            if (left && right) result = (*left == *right) == (value->Opcode() == IrOpcode::IEqual32) ? 1u : 0u;
        } else if ((value->Opcode() == IrOpcode::SelectU1 || value->Opcode() == IrOpcode::SelectU32) && value->ArgumentCount() == 3u) {
            if (const auto condition = argument(0u)) result = argument(*condition != 0u ? 1u : 2u);
            else {
                const auto left = argument(1u), right = argument(2u);
                if (left && right && left == right) result = left;
            }
        } else if (value->IsPhi() && value->ArgumentCount() != 0u && value->ArgumentCount() == value->PhiBlockCount()) {
            result = argument(0u);
            for (unsigned index = 1u; result && index < value->ArgumentCount(); ++index) if (argument(index) != result) result = std::nullopt;
        }
        helperValues[value] = result;
        return result;
    }

    HelperMask helpers(ReplayMask mask, unsigned depth) {
        if (depth > 128u) return HelperMask::Uncertain;
        mask = ReplayMask{mask.low->Resolve(), mask.high->Resolve()};
        const auto key = std::pair{mask.low->Id(), waveSize == 32u ? mask.low->Id() : mask.high->Id()};
        if (const auto found = helperMasks.find(key); found != helperMasks.end()) return found->second;
        helperMasks[key] = HelperMask::Visiting;
        HelperMask result = HelperMask::Uncertain;
        if (Immediate(mask.low, 0u) && (waveSize == 32u || Immediate(mask.high, 0u))) result = HelperMask::RealOnly;
        else if (Immediate(mask.low, 0xffffffffu) && (waveSize == 32u || Immediate(mask.high, 0xffffffffu))) result = HelperMask::QuadStable;
        else {
            const IrValue* lowBallot = ballotWord(mask.low, 0u);
            const IrValue* highBallot = waveSize == 32u ? lowBallot : ballotWord(mask.high, 1u);
            if (lowBallot && highBallot) {
                const auto low = onHelper(lowBallot->Argument(0), depth + 1u), high = onHelper(highBallot->Argument(0), depth + 1u);
                if (low && high && *low == 0u && *high == 0u) result = HelperMask::RealOnly;
                else if (Boolean(lowBallot->Argument(0), true) && Boolean(highBallot->Argument(0), true)) result = HelperMask::QuadStable;
            } else if (mask.low->Opcode() == IrOpcode::BitwiseAnd32 && (waveSize == 32u || mask.high->Opcode() == IrOpcode::BitwiseAnd32)) {
                const auto pair = [&](unsigned low, unsigned high) { return ReplayMask{mask.low->Argument(low)->Resolve(), waveSize == 32u ? mask.low->Argument(low)->Resolve() : mask.high->Argument(high)->Resolve()}; };
                const auto combine = [&](unsigned firstHigh, unsigned secondHigh) {
                    const auto first = pair(0u, firstHigh), second = pair(1u, secondHigh);
                    if (!maskStable(first, depth + 1u) || !maskStable(second, depth + 1u)) return HelperMask::Uncertain;
                    const auto left = helpers(first, depth + 1u), right = helpers(second, depth + 1u);
                    if (left == HelperMask::RealOnly || right == HelperMask::RealOnly) return HelperMask::RealOnly;
                    if (left == HelperMask::QuadStable && right == HelperMask::QuadStable) return HelperMask::QuadStable;
                    return HelperMask::Uncertain;
                };
                result = combine(0u, 1u);
                if (waveSize != 32u && result != HelperMask::RealOnly) {
                    const auto swapped = combine(1u, 0u);
                    if (swapped == HelperMask::RealOnly || (swapped == HelperMask::QuadStable && result == HelperMask::Uncertain)) result = swapped;
                }
            } else if (mask.low->Opcode() == IrOpcode::CompositeExtractU64 && mask.low->ArgumentCount() == 2u && Immediate(mask.low->Argument(1), 0u)) {
                const IrValue* wqm = mask.low->Argument(0)->Resolve();
                const IrValue* highWqm = mask.high->Opcode() == IrOpcode::CompositeExtractU64 && mask.high->ArgumentCount() == 2u ? mask.high->Argument(0)->Resolve() : nullptr;
                const bool paired = waveSize == 32u || (highWqm != nullptr && Immediate(mask.high->Argument(1), 1u) && equivalentWqm(wqm, highWqm, depth));
                if (paired && wqm->Opcode() == IrOpcode::WqmU64 && wqm->ArgumentCount() == 1u) {
                    const IrValue* source = wqm->Argument(0)->Resolve();
                    if (source->Opcode() == IrOpcode::CompositeConstructU64 && source->ArgumentCount() == 2u) {
                        const auto input = helpers(ReplayMask{source->Argument(0)->Resolve(), source->Argument(1)->Resolve()}, depth + 1u);
                        if (input == HelperMask::RealOnly || input == HelperMask::QuadStable) result = HelperMask::QuadStable;
                    }
                }
            } else if (mask.low->IsPhi() && mask.low->ArgumentCount() != 0u && mask.low->ArgumentCount() == mask.low->PhiBlockCount() && (waveSize == 32u || (mask.high->IsPhi() && mask.high->Parent() == mask.low->Parent() && mask.high->ArgumentCount() == mask.high->PhiBlockCount()))) {
                result = HelperMask::RealOnly;
                for (std::size_t index = 0; index < mask.low->PhiBlockCount(); ++index) {
                    const IrValue* high = mask.low->Argument(index)->Resolve();
                    if (waveSize != 32u) {
                        high = nullptr;
                        for (std::size_t highIndex = 0; highIndex < mask.high->PhiBlockCount(); ++highIndex) if (mask.high->PhiBlock(highIndex) == mask.low->PhiBlock(index)) high = mask.high->Argument(highIndex)->Resolve();
                    }
                    const auto incoming = high ? helpers(ReplayMask{mask.low->Argument(index)->Resolve(), high}, depth + 1u) : HelperMask::Uncertain;
                    if (incoming == HelperMask::Uncertain || incoming == HelperMask::Visiting) { result = HelperMask::Uncertain; break; }
                    if (incoming == HelperMask::QuadStable) result = HelperMask::QuadStable;
                }
            }
        }
        helperMasks[key] = result;
        return result;
    }

    bool stable(const IrValue* value, unsigned depth) {
        if (depth > 512u) return false;
        value = value->Resolve();
        if (value->HasImmediate()) return true;
        if (const auto found = stableValues.find(value); found != stableValues.end()) return found->second == 2u;
        stableValues[value] = 1u;
        bool accepted = false;
        if (const auto mask = own(value)) {
            accepted = maskStable(*mask, depth + 1u);
            if (accepted) ownMasks.emplace(value, *mask);
        } else if (value->Opcode() != IrOpcode::Ballot && value->Opcode() != IrOpcode::LaneId && value->Opcode() != IrOpcode::WqmU64) {
            accepted = std::all_of(value->Arguments().begin(), value->Arguments().end(), [&](const IrValue* argument) { return stable(argument, depth + 1u); });
        }
        stableValues[value] = accepted ? 2u : 3u;
        return accepted;
    }

    bool uniform(const IrValue* value) {
        return waveUniform.Uniform(value);
    }

    bool paths() {
        const auto& blocks = program.BlockOrder();
        const auto& metadata = program.Metadata().blockInfo;
        if (blocks.empty() || blocks.size() != metadata.size()) return false;
        for (std::size_t index = 0; index < blocks.size(); ++index) {
            if (!indices.emplace(metadata[index].id, index).second) return false;
            blockIndices.emplace(blocks[index], index);
        }
        for (std::size_t index = 0; index < blocks.size(); ++index) {
            const auto& term = metadata[index].terminator;
            if (term.loopHeader) return false;
            std::set<const IrBlock*> expected;
            const auto target = [&](std::uint32_t id) {
                const auto found = indices.find(id);
                if (found == indices.end()) return false;
                expected.insert(blocks[found->second]);
                return true;
            };
            if (term.kind == TerminatorKind::Branch) { if (!target(term.trueBlock)) return false; }
            else if (term.kind == TerminatorKind::ConditionalBranch) { if (!metadata[index].condition || !target(term.trueBlock) || !target(term.falseBlock)) return false; }
            else if (term.kind != TerminatorKind::Return) return false;
            const std::set<const IrBlock*> actual(blocks[index]->Successors().begin(), blocks[index]->Successors().end());
            if (actual != expected) return false;
        }
        std::vector<const IrBlock*> path;
        std::set<const IrBlock*> visiting;
        std::function<bool(std::size_t)> visit = [&](std::size_t index) {
            if (path.size() >= 128u || allPaths.size() >= 256u || !visiting.insert(blocks[index]).second) return false;
            path.push_back(blocks[index]);
            const auto& term = metadata[index].terminator;
            bool valid = !term.loopHeader;
            const auto edge = [&](std::uint32_t id) { const auto found = indices.find(id); return found != indices.end() && visit(found->second); };
            if (term.kind == TerminatorKind::Return) allPaths.push_back(path);
            else if (term.kind == TerminatorKind::Branch) valid = valid && edge(term.trueBlock);
            else if (term.kind == TerminatorKind::ConditionalBranch) valid = valid && metadata[index].condition && edge(term.trueBlock) && edge(term.falseBlock);
            else valid = false;
            path.pop_back();
            visiting.erase(blocks[index]);
            return valid;
        };
        return visit(0u);
    }

    const IrValue* live(const std::vector<const IrBlock*>& path) const {
        const IrValue* result = nullptr;
        for (const auto* block : path) {
            for (const auto* instruction : block->Instructions()) {
                if (instruction->Opcode() != IrOpcode::SetAttribute) continue;
                const auto& info = program.Metadata().exportInfo.at(instruction->Flags<ExportFlags>().index);
                if (info.vm) result = instruction->Argument(1)->Resolve();
            }
        }
        return result;
    }

    bool guaranteed(const IrBlock* branch, ReplayMask mask, std::optional<const IrBlock*> continuing = {}) {
        for (const auto& path : allPaths) {
            const auto found = std::find(path.begin(), path.end(), branch);
            if (found == path.end()) continue;
            const IrValue* kept = live(path);
            if (Boolean(kept, false)) continue;
            if (!kept || (continuing && (found + 1 == path.end() || *(found + 1) != *continuing)) || !GuardImpliesMaskOnPath(program, kept, mask.low, mask.high, path)) return false;
        }
        return true;
    }

    std::optional<ReplayMask> any(const IrValue* value) {
        value = value->Resolve();
        if (value->Opcode() != IrOpcode::INotEqual32) return std::nullopt;
        const IrValue* words = Other(value, 0u);
        if (!words || words->Opcode() != IrOpcode::BitwiseOr32 || words->ArgumentCount() != 2u) return std::nullopt;
        ReplayMask mask{words->Argument(0)->Resolve(), words->Argument(1)->Resolve()};
        if (!maskStable(mask, 0u)) {
            mask = ReplayMask{mask.high, mask.low};
            if (!maskStable(mask, 0u)) return std::nullopt;
        }
        restrict(words);
        restrict(value);
        return mask;
    }

    bool sameValue(const IrValue* left, const IrValue* right) const {
        left = left->Resolve();
        right = right->Resolve();
        return left == right || (left->HasImmediate() && right->HasImmediate() && left->Type() == right->Type() && left->ImmediateU64() == right->ImmediateU64());
    }

    const IrValue* withoutPredicateFactor(const IrValue* value, const IrValue* predicate) const {
        value = value->Resolve();
        if (value->Opcode() != IrOpcode::LogicalAnd || value->ArgumentCount() != 2u) return value;
        if (value->Argument(0)->Resolve() == predicate->Resolve()) return value->Argument(1)->Resolve();
        if (value->Argument(1)->Resolve() == predicate->Resolve()) return value->Argument(0)->Resolve();
        return value;
    }

    bool equalOnActiveLanes(const IrValue* left, const IrValue* right, const IrValue* predicate, const std::set<const IrBlock*>& region, const std::map<const IrBlock*, const IrBlock*>& skipEntries, unsigned depth = 0, bool allowBodyDrop = false) {
        if (depth > 24u) return false;
        left = left->Resolve();
        right = right->Resolve();
        if (sameValue(left, right)) return true;
        if (right->IsPhi()) {
            if (const IrBlock* skipPred = skipEntryPred(right, skipEntries)) {
                for (std::size_t index = 0; index < right->PhiBlockCount(); ++index) {
                    if (right->PhiBlock(index) == skipPred) return equalOnActiveLanes(left, right->Argument(index), predicate, region, skipEntries, depth + 1u, allowBodyDrop);
                }
                return false;
            }
        }
        const IrValue* leftRest = withoutPredicateFactor(left, predicate);
        if (allowBodyDrop && leftRest == left) leftRest = bodyExclusionLanes(left, predicate, region);
        const IrValue* rightRest = withoutPredicateFactor(right, predicate);
        if (leftRest != left || rightRest != right) return equalOnActiveLanes(leftRest, rightRest, predicate, region, skipEntries, depth + 1u, allowBodyDrop);
        if (const IrValue* leftLanes = ownBallotLanes(left)) {
            if (equalOnActiveLanes(leftLanes, right, predicate, region, skipEntries, depth + 1u, allowBodyDrop)) return true;
        }
        if (const IrValue* rightLanes = ownBallotLanes(right)) {
            if (equalOnActiveLanes(left, rightLanes, predicate, region, skipEntries, depth + 1u, allowBodyDrop)) return true;
        }
        if (const auto leftOwn = recognizeOwn(left)) {
            if (const auto rightOwn = recognizeOwn(right)) {
                if (relatedMaskWord(leftOwn->mask.low, rightOwn->mask.low, predicate, region, skipEntries, 0u, depth + 1u, true, allowBodyDrop) && (waveSize == 32u || relatedMaskWord(leftOwn->mask.high, rightOwn->mask.high, predicate, region, skipEntries, 1u, depth + 1u, true, allowBodyDrop))) return true;
            }
        }
        if (left->MayHaveSideEffects() || right->MayHaveSideEffects()) return false;
        if (left->Opcode() != right->Opcode() || left->Type() != right->Type() || left->ArgumentCount() != right->ArgumentCount() || left->Flags<std::uint64_t>() != right->Flags<std::uint64_t>()) return false;
        if (left->ArgumentCount() == 0u) return left->Opcode() == IrOpcode::LaneId;
        if (left->Opcode() == IrOpcode::Ballot && !execEquivalent(left, right)) return false;
        if (left->Opcode() != IrOpcode::Ballot && lateralValue(left->Opcode())) return false;
        for (std::size_t index = 0; index < left->ArgumentCount(); ++index) {
            if (!equalOnActiveLanes(left->Argument(index), right->Argument(index), predicate, region, skipEntries, depth + 1u, allowBodyDrop)) return false;
        }
        return true;
    }

    bool inactiveEquals(const IrValue* value, const IrValue* other, const IrValue* predicate, const std::set<const IrBlock*>& region, unsigned depth = 0) {
        if (depth > 32u) return false;
        value = value->Resolve();
        if (sameValue(value, other)) return true;
        if (value->Type() == IrType::Bool && other->Resolve() == predicate->Resolve() && GuardImplies(program, value, predicate)) return true;
        for (std::uint32_t half = 0; half < (waveSize == 32u ? 1u : 2u); ++half) {
            const IrValue* ballot = ballotWord(value, half);
            if (!ballot) continue;
            const IrValue* lanes = ballot->Argument(0)->Resolve();
            if (lanes->Opcode() == IrOpcode::LogicalAnd && lanes->ArgumentCount() == 2u) {
                const IrValue* stripped = exclusionLanes(lanes, predicate);
                if (stripped == lanes) continue;
                lanes = stripped;
            }
            if (const auto mask = own(lanes); mask && sameValue(half == 0u ? mask->low : mask->high, other)) return true;
            if (ballotOfLanes(other, lanes, half)) return true;
        }
        if ((value->Opcode() == IrOpcode::SelectU32 || value->Opcode() == IrOpcode::SelectF32 || value->Opcode() == IrOpcode::SelectU1) && value->ArgumentCount() == 3u && (value->Argument(0)->Resolve() == predicate->Resolve() || GuardImplies(program, value->Argument(0), predicate))) return inactiveEquals(value->Argument(2), other, predicate, region, depth + 1u);
        if (value->IsPhi() && region.contains(value->Parent()) && value->ArgumentCount() != 0u && value->ArgumentCount() == value->PhiBlockCount()) {
            return std::all_of(value->Arguments().begin(), value->Arguments().end(), [&](const IrValue* argument) { return inactiveEquals(argument, other, predicate, region, depth + 1u); });
        }
        return false;
    }

    bool explicitLodSample(const IrValue* value) const {
        if (value->Opcode() == IrOpcode::ImageSampleExplicitLod) return true;
        if (value->Opcode() != IrOpcode::ImageSampleRaw && value->Opcode() != IrOpcode::ImageGatherRaw) return false;
        const auto index = value->Flags<MemoryFlags>().index;
        return index < program.Resources().memoryInfo.size() && SampleExplicitLod(program, program.Resources().memoryInfo[index]);
    }

    bool ownBitShifted(const IrValue* user, std::size_t operand, std::vector<const IrValue*>& terminals) const {
        if (user->Opcode() != IrOpcode::ShiftRightLogical32 || user->ArgumentCount() != 2u || operand != 0u) return false;
        const IrValue* amount = user->Argument(1)->Resolve();
        if (amount->Opcode() != IrOpcode::BitwiseAnd32) return false;
        const IrValue* lane = Other(amount, 31u);
        if (lane == nullptr || lane->Opcode() != IrOpcode::LaneId) return false;
        for (const auto& use : user->OperandUses()) {
            const IrValue* isolated = use.user;
            if (isolated->Opcode() != IrOpcode::BitwiseAnd32 || Other(isolated, 1u) != user) return false;
            terminals.push_back(isolated);
        }
        return true;
    }

    bool ownBitSelected(const IrValue* user, std::size_t operand, unsigned half, std::vector<const IrValue*>& terminals) const {
        if (user->Opcode() != IrOpcode::SelectU32 || user->ArgumentCount() != 3u || operand != half + 1u) return false;
        const IrValue* condition = user->Argument(0)->Resolve();
        if (condition->Opcode() != IrOpcode::ULessThan32 || condition->ArgumentCount() != 2u || condition->Argument(0)->Resolve()->Opcode() != IrOpcode::LaneId || !Immediate(condition->Argument(1), 32u)) return false;
        for (const auto& use : user->OperandUses()) if (!ownBitShifted(use.user, use.operand, terminals)) return false;
        return true;
    }

    bool ownBitBallot(const IrValue* ballot, std::vector<const IrValue*>& terminals) const {
        if (ballot->Opcode() != IrOpcode::Ballot || ballot->ArgumentCount() != 1u) return false;
        for (const auto& use : ballot->OperandUses()) {
            const IrValue* extract = use.user;
            if (extract->Opcode() != IrOpcode::CompositeExtractU32x4 || extract->ArgumentCount() != 2u || extract->Argument(0)->Resolve() != ballot) return false;
            const IrValue* index = extract->Argument(1)->Resolve();
            if (!index->HasImmediate() || index->ImmediateU32() >= (waveSize == 32u ? 1u : 2u)) return false;
            const auto half = index->ImmediateU32();
            for (const auto& euse : extract->OperandUses()) {
                const IrValue* word = euse.user;
                if (word->Opcode() == IrOpcode::BitwiseAnd32) {
                    for (const auto& muse : word->OperandUses()) {
                        const bool read = waveSize == 64u ? ownBitSelected(muse.user, muse.operand, half, terminals) : ownBitShifted(muse.user, muse.operand, terminals);
                        if (!read) return false;
                    }
                } else {
                    const bool read = waveSize == 64u ? ownBitSelected(word, euse.operand, half, terminals) : ownBitShifted(word, euse.operand, terminals);
                    if (!read) return false;
                }
            }
        }
        return true;
    }

    bool quadObserved(const IrValue* value) {
        std::set<const IrValue*> visited;
        std::vector<const IrValue*> pending{value};
        while (!pending.empty()) {
            const IrValue* current = pending.back();
            pending.pop_back();
            if (!visited.insert(current).second) continue;
            for (const auto& info : program.Metadata().blockInfo) if (info.condition && info.condition->Resolve() == current && !controlProven(info)) return true;
            for (const auto& use : current->OperandUses()) {
                const auto opcode = use.user->Opcode();
                if (opcode == IrOpcode::Ballot && restricted.contains(use.user) && use.user->ArgumentCount() == 1u && onHelper(use.user->Argument(0), 0u) == std::optional<std::uint32_t>{0u}) continue;
                if (opcode == IrOpcode::Ballot) {
                    std::vector<const IrValue*> terminals;
                    if (ownBitBallot(use.user, terminals)) {
                        pending.insert(pending.end(), terminals.begin(), terminals.end());
                        continue;
                    }
                }
                if (ImageOpcodeInfoOf(opcode).needsSampler && explicitLodSample(use.user)) { pending.push_back(use.user); continue; }
                if (opcode == IrOpcode::ReadFirstLane && use.operand == 1u && use.user->ArgumentCount() == 2u && uniform(use.user->Argument(0))) continue;
                if (ImageOpcodeInfoOf(opcode).needsSampler || opcode == IrOpcode::Ballot || opcode == IrOpcode::WqmU64 || opcode == IrOpcode::ReadLane || opcode == IrOpcode::ReadFirstLane || opcode == IrOpcode::DppMoveU32 || opcode == IrOpcode::DppUpdateU32 || opcode == IrOpcode::SwizzleU32 || opcode == IrOpcode::PermuteU32 || opcode == IrOpcode::BpermuteU32 || opcode == IrOpcode::HalfSwapU32 || opcode == IrOpcode::Permlane16U32 || opcode == IrOpcode::WriteLane || SharedAccessOf(opcode) != SharedAccess::None) return true;
                if (opcode == IrOpcode::SetAttribute || opcode == IrOpcode::Reference || opcode == IrOpcode::ReferenceU32) continue;
                pending.push_back(use.user);
            }
        }
        return false;
    }

    bool helperObserved(const IrValue* value) const {
        std::set<const IrValue*> visited;
        std::vector<const IrValue*> pending{value};
        while (!pending.empty()) {
            const IrValue* current = pending.back();
            pending.pop_back();
            if (!visited.insert(current).second) continue;
            for (const auto& info : program.Metadata().blockInfo) {
                if (!info.condition || info.condition->Resolve() != current) continue;
                const auto kind = info.terminator.condition;
                if (kind != BranchCondition::ExecZero && kind != BranchCondition::ExecNonZero && kind != BranchCondition::VccZero && kind != BranchCondition::VccNonZero) return true;
            }
            for (const auto& use : current->OperandUses()) {
                const auto opcode = use.user->Opcode();
                if (ImageOpcodeInfoOf(opcode).needsSampler && explicitLodSample(use.user)) { pending.push_back(use.user); continue; }
                if (ImageOpcodeInfoOf(opcode).needsSampler) return true;
                if (restricted.contains(use.user) || opcode == IrOpcode::SetAttribute || opcode == IrOpcode::Reference || opcode == IrOpcode::ReferenceU32) continue;
                pending.push_back(use.user);
            }
        }
        return false;
    }

    bool keepsNothing(const IrBlock* block) const {
        return std::ranges::none_of(block->Instructions(), [](const IrValue* instruction) {
            return instruction->Opcode() == IrOpcode::Discard || (instruction->Opcode() == IrOpcode::SetAttribute && !Boolean(instruction->Argument(1), false));
        });
    }

    static std::optional<std::pair<std::uint32_t, std::uint32_t>> pcRange(const BlockInfo& info) {
        if (info.endPc <= info.startPc) return std::nullopt;
        return std::pair{info.startPc, info.endPc};
    }

    static bool lateralValue(IrOpcode opcode) {
        if (ImageOpcodeInfoOf(opcode).needsSampler || SharedAccessOf(opcode) != SharedAccess::None) return true;
        switch (opcode) {
            case IrOpcode::Ballot:
            case IrOpcode::WqmU64:
            case IrOpcode::ReadLane:
            case IrOpcode::ReadFirstLane:
            case IrOpcode::DppMoveU32:
            case IrOpcode::DppUpdateU32:
            case IrOpcode::SwizzleU32:
            case IrOpcode::PermuteU32:
            case IrOpcode::BpermuteU32:
            case IrOpcode::HalfSwapU32:
            case IrOpcode::Permlane16U32:
            case IrOpcode::WriteLane:
                return true;
            default:
                return false;
        }
    }

    const IrValue* ballotLanes(const IrValue* word, std::uint32_t half) const {
        word = word->Resolve();
        if (const IrValue* ballot = ballotWord(word, half)) return ballot->Argument(0)->Resolve();
        if (word->Opcode() != IrOpcode::BitwiseAnd32 || word->ArgumentCount() != 2u) return nullptr;
        if (everyLaneWord(word->Argument(1), half)) return ballotLanes(word->Argument(0), half);
        if (everyLaneWord(word->Argument(0), half)) return ballotLanes(word->Argument(1), half);
        return nullptr;
    }

    const IrValue* ownBallotLanes(const IrValue* value) const {
        const auto recognized = recognizeOwn(value);
        if (!recognized) return nullptr;
        const IrValue* low = ballotLanes(recognized->mask.low, 0u);
        if (!low) return nullptr;
        if (waveSize == 32u) return low;
        const IrValue* high = ballotLanes(recognized->mask.high, 1u);
        return high && sameValue(low, high) ? low : nullptr;
    }

    bool laneImplies(const IrValue* left, const IrValue* right, unsigned depth = 0) const {
        if (depth > 16u || !left || !right) return false;
        left = left->Resolve();
        right = right->Resolve();
        if (sameValue(left, right) || Implies(left, right)) return true;
        if (const IrValue* leftLanes = ownBallotLanes(left)) {
            if (laneImplies(leftLanes, right, depth + 1u)) return true;
        }
        if (const IrValue* rightLanes = ownBallotLanes(right)) {
            if (laneImplies(left, rightLanes, depth + 1u)) return true;
        }
        if (left->Opcode() == IrOpcode::LogicalAnd && left->ArgumentCount() == 2u) {
            if (laneImplies(left->Argument(0), right, depth + 1u) || laneImplies(left->Argument(1), right, depth + 1u)) return true;
        }
        if (right->Opcode() == IrOpcode::LogicalAnd && right->ArgumentCount() == 2u) {
            return laneImplies(left, right->Argument(0), depth + 1u) && laneImplies(left, right->Argument(1), depth + 1u);
        }
        return false;
    }

    bool zeroOnInactiveLanes(const IrValue* value, const IrValue* predicate, unsigned depth = 0) const {
        if (depth > 16u) return false;
        value = value->Resolve();
        predicate = predicate->Resolve();
        if (value == predicate || laneImplies(value, predicate)) return true;
        if (const IrValue* lanes = ownBallotLanes(value)) {
            return zeroOnInactiveLanes(lanes, predicate, depth + 1u);
        }
        if (const auto recognized = recognizeOwn(value)) {
            return ballotOfLanes(recognized->mask.low, predicate, 0u) && (waveSize == 32u || ballotOfLanes(recognized->mask.high, predicate, 1u));
        }
        if (value->IsPhi() && value->ArgumentCount() != 0u && value->ArgumentCount() == value->PhiBlockCount()) {
            return std::all_of(value->Arguments().begin(), value->Arguments().end(), [&](const IrValue* argument) {
                return zeroOnInactiveLanes(argument, predicate, depth + 1u);
            });
        }
        if (value->Opcode() == IrOpcode::LogicalAnd && value->ArgumentCount() == 2u) {
            const IrValue* left = value->Argument(0)->Resolve();
            const IrValue* right = value->Argument(1)->Resolve();
            if (zeroOnInactiveLanes(left, predicate, depth + 1u) || zeroOnInactiveLanes(right, predicate, depth + 1u)) return true;
            const auto clearedComplement = [&](const IrValue* base, const IrValue* mask) {
                if (mask->Opcode() != IrOpcode::LogicalNot || mask->ArgumentCount() != 1u) return false;
                const IrValue* excluded = mask->Argument(0)->Resolve();
                if (excluded->Opcode() != IrOpcode::LogicalAnd || excluded->ArgumentCount() != 2u) return false;
                const auto inactiveCleared = [&](const IrValue* side) {
                    side = side->Resolve();
                    return side->Opcode() == IrOpcode::LogicalNot && side->ArgumentCount() == 1u && zeroOnInactiveLanes(side->Argument(0), predicate, depth + 1u);
                };
                return (inactiveCleared(excluded->Argument(1)) && laneImplies(base, excluded->Argument(0))) ||
                       (inactiveCleared(excluded->Argument(0)) && laneImplies(base, excluded->Argument(1)));
            };
            return clearedComplement(left, right) || clearedComplement(right, left);
        }
        return false;
    }

    const IrValue* bodyExclusionLanes(const IrValue* lanes, const IrValue* predicate, const std::set<const IrBlock*>& region) const {
        lanes = lanes->Resolve();
        if (lanes->Opcode() != IrOpcode::LogicalAnd || lanes->ArgumentCount() != 2u) return lanes;
        const auto bodyCleared = [&](const IrValue* side) {
            side = side->Resolve();
            if (side->Opcode() != IrOpcode::LogicalNot || side->ArgumentCount() != 1u) return false;
            const IrValue* cleared = side->Argument(0)->Resolve();
            return region.contains(cleared->Parent()) && zeroOnInactiveLanes(cleared, predicate);
        };
        if (bodyCleared(lanes->Argument(1))) return lanes->Argument(0)->Resolve();
        if (bodyCleared(lanes->Argument(0))) return lanes->Argument(1)->Resolve();
        return lanes;
    }

    bool anyLaneCondition(const IrValue* value) const {
        value = value->Resolve();
        if (value->Opcode() == IrOpcode::LogicalNot && value->ArgumentCount() == 1u) value = value->Argument(0)->Resolve();
        if (value->Opcode() != IrOpcode::INotEqual32 && value->Opcode() != IrOpcode::IEqual32) return false;
        const IrValue* words = Other(value, 0u);
        if (!words) return false;
        if (waveSize == 32u) return true;
        return words->Opcode() == IrOpcode::BitwiseOr32 && words->ArgumentCount() == 2u;
    }

    const IrValue* exclusionLanes(const IrValue* lanes, const IrValue* predicate) const {
        lanes = lanes->Resolve();
        if (lanes->Opcode() != IrOpcode::LogicalAnd || lanes->ArgumentCount() != 2u) return lanes;
        const auto inactiveOnly = [&](const IrValue* side) { side = side->Resolve(); return side->Opcode() == IrOpcode::LogicalNot && side->ArgumentCount() == 1u && zeroOnInactiveLanes(side->Argument(0), predicate); };
        if (inactiveOnly(lanes->Argument(1))) return lanes->Argument(0)->Resolve();
        if (inactiveOnly(lanes->Argument(0))) return lanes->Argument(1)->Resolve();
        return lanes;
    }

    bool relatedLanes(const IrValue* left, const IrValue* right, const IrValue* predicate, const std::set<const IrBlock*>& region) {
        left = left->Resolve();
        right = right->Resolve();
        if (sameValue(exclusionLanes(left, predicate), exclusionLanes(right, predicate))) return true;
        return inactiveEquals(left, right, predicate, region) || inactiveEquals(right, left, predicate, region);
    }

    bool clearedOnActiveLanes(const IrValue* word, std::uint32_t half, const IrValue* predicate, unsigned depth = 0) const {
        if (depth > 8u) return false;
        word = word->Resolve();
        if (Immediate(word, 0u)) return true;
        if (const IrValue* ballot = ballotWord(word, half)) {
            const IrValue* lanes = ballot->Argument(0)->Resolve();
            if (exclusionLanes(lanes, predicate) != lanes) return true;
            return lanes->Opcode() == IrOpcode::LogicalNot && lanes->ArgumentCount() == 1u && lanes->Argument(0)->Resolve() == predicate->Resolve();
        }
        if (word->Opcode() == IrOpcode::BitwiseAnd32 && word->ArgumentCount() == 2u) {
            return clearedOnActiveLanes(word->Argument(0), half, predicate, depth + 1u) || clearedOnActiveLanes(word->Argument(1), half, predicate, depth + 1u);
        }
        return false;
    }

    bool setOnActiveLanes(const IrValue* word, std::uint32_t half, const IrValue* predicate) const {
        word = word->Resolve();
        if (Immediate(word, 0xffffffffu)) return true;
        const IrValue* ballot = ballotWord(word, half);
        if (!ballot) return false;
        const IrValue* lanes = ballot->Argument(0)->Resolve();
        return lanes == predicate->Resolve() || GuardImplies(program, predicate, lanes);
    }

    const IrBlock* skipEntryPred(const IrValue* phi, const std::map<const IrBlock*, const IrBlock*>& skipEntries) const {
        const auto found = skipEntries.find(phi->Parent());
        return found == skipEntries.end() ? nullptr : found->second;
    }

    bool relatedMaskWord(const IrValue* left, const IrValue* right, const IrValue* predicate, const std::set<const IrBlock*>& region, const std::map<const IrBlock*, const IrBlock*>& skipEntries, std::uint32_t half, unsigned depth, bool exactBallots = false, bool allowBodyDrop = false) {
        if (depth > 24u) return false;
        left = left->Resolve();
        right = right->Resolve();
        if (sameValue(left, right)) return true;
        if (right->IsPhi()) {
            if (const IrBlock* skipPred = skipEntryPred(right, skipEntries)) {
                for (std::size_t index = 0; index < right->PhiBlockCount(); ++index) {
                    if (right->PhiBlock(index) == skipPred) return relatedMaskWord(left, right->Argument(index), predicate, region, skipEntries, half, depth + 1u, exactBallots, allowBodyDrop);
                }
                return false;
            }
        }
        const IrValue* leftBallot = ballotWord(left, half);
        const IrValue* rightBallot = ballotWord(right, half);
        if (leftBallot && rightBallot) {
            const IrValue* leftArg = leftBallot->Argument(0)->Resolve();
            const IrValue* rightArg = rightBallot->Argument(0)->Resolve();
            if (exactBallots) {
                if (zeroOnInactiveLanes(leftArg, predicate) && zeroOnInactiveLanes(rightArg, predicate) && equalOnActiveLanes(leftArg, rightArg, predicate, region, skipEntries, 0u, allowBodyDrop)) return true;
            } else if (relatedLanes(leftArg, rightArg, predicate, region) || relatedValue(leftArg, rightArg, predicate, region, skipEntries, depth + 1u, exactBallots, allowBodyDrop)) {
                return true;
            }
        }
        if (exactBallots) return false;
        if (clearedOnActiveLanes(left, half, predicate) && clearedOnActiveLanes(right, half, predicate)) return true;
        if (left->Opcode() == IrOpcode::BitwiseAnd32 && left->ArgumentCount() == 2u) {
            if ((setOnActiveLanes(left->Argument(1), half, predicate) && relatedMaskWord(left->Argument(0), right, predicate, region, skipEntries, half, depth + 1u, exactBallots, allowBodyDrop)) ||
                (setOnActiveLanes(left->Argument(0), half, predicate) && relatedMaskWord(left->Argument(1), right, predicate, region, skipEntries, half, depth + 1u, exactBallots, allowBodyDrop))) return true;
        }
        if (right->Opcode() == IrOpcode::BitwiseAnd32 && right->ArgumentCount() == 2u) {
            if ((setOnActiveLanes(right->Argument(1), half, predicate) && relatedMaskWord(left, right->Argument(0), predicate, region, skipEntries, half, depth + 1u, exactBallots, allowBodyDrop)) ||
                (setOnActiveLanes(right->Argument(0), half, predicate) && relatedMaskWord(left, right->Argument(1), predicate, region, skipEntries, half, depth + 1u, exactBallots, allowBodyDrop))) return true;
        }
        if (left->Opcode() == IrOpcode::BitwiseAnd32 && left->ArgumentCount() == 2u) {
            if ((everyLaneWord(left->Argument(1), half) && relatedMaskWord(left->Argument(0), right, predicate, region, skipEntries, half, depth + 1u, exactBallots, allowBodyDrop)) ||
                (everyLaneWord(left->Argument(0), half) && relatedMaskWord(left->Argument(1), right, predicate, region, skipEntries, half, depth + 1u, exactBallots, allowBodyDrop))) return true;
        }
        if (right->Opcode() == IrOpcode::BitwiseAnd32 && right->ArgumentCount() == 2u) {
            if ((everyLaneWord(right->Argument(1), half) && relatedMaskWord(left, right->Argument(0), predicate, region, skipEntries, half, depth + 1u, exactBallots, allowBodyDrop)) ||
                (everyLaneWord(right->Argument(0), half) && relatedMaskWord(left, right->Argument(1), predicate, region, skipEntries, half, depth + 1u, exactBallots, allowBodyDrop))) return true;
        }
        return false;
    }

    bool relatedMaskWords(const IrValue* left, const IrValue* right, const IrValue* predicate, const std::set<const IrBlock*>& region, const std::map<const IrBlock*, const IrBlock*>& skipEntries, unsigned depth, bool exactBallots = false, bool allowBodyDrop = false) {
        if (relatedMaskWord(left, right, predicate, region, skipEntries, 0u, depth, exactBallots, allowBodyDrop)) return true;
        return waveSize != 32u && relatedMaskWord(left, right, predicate, region, skipEntries, 1u, depth, exactBallots, allowBodyDrop);
    }

    bool relatedValue(const IrValue* left, const IrValue* right, const IrValue* predicate, const std::set<const IrBlock*>& region, const std::map<const IrBlock*, const IrBlock*>& skipEntries, unsigned depth = 0, bool exactBallots = false, bool allowBodyDrop = false) {
        if (depth > 24u) return false;
        left = left->Resolve();
        right = right->Resolve();
        if (sameValue(left, right)) return true;
        if (!exactBallots) {
            if (inactiveEquals(left, right, predicate, region) || inactiveEquals(right, left, predicate, region)) return true;
            if (left->Type() == IrType::Bool && right->Type() == IrType::Bool) {
                const IrValue* strippedLeft = exclusionLanes(left, predicate);
                const IrValue* strippedRight = exclusionLanes(right, predicate);
                if ((strippedLeft != left || strippedRight != right) && relatedValue(strippedLeft, strippedRight, predicate, region, skipEntries, depth + 1u, exactBallots, allowBodyDrop)) return true;
            }
        }
        if (left->Type() == IrType::U32 && right->Type() == IrType::U32 && relatedMaskWords(left, right, predicate, region, skipEntries, depth + 1u, exactBallots, allowBodyDrop)) return true;
        if (left->Opcode() == IrOpcode::Ballot && right->Opcode() == IrOpcode::Ballot && left->ArgumentCount() == 1u && right->ArgumentCount() == 1u) {
            const IrValue* leftLanes = left->Argument(0)->Resolve();
            const IrValue* rightLanes = right->Argument(0)->Resolve();
            if (exactBallots) {
                if (zeroOnInactiveLanes(leftLanes, predicate) && zeroOnInactiveLanes(rightLanes, predicate) && equalOnActiveLanes(leftLanes, rightLanes, predicate, region, skipEntries, 0u, allowBodyDrop)) return true;
            } else if (relatedLanes(leftLanes, rightLanes, predicate, region) || relatedValue(leftLanes, rightLanes, predicate, region, skipEntries, depth + 1u, exactBallots, allowBodyDrop)) {
                return true;
            }
        }
        if (left->Type() == IrType::U32 && right->Type() == IrType::U32) {
            if (left->Opcode() == IrOpcode::BitwiseAnd32 && left->ArgumentCount() == 2u) {
                for (std::uint32_t half = 0; half < 2u; ++half) {
                    if ((everyLaneWord(left->Argument(1), half) && relatedValue(left->Argument(0), right, predicate, region, skipEntries, depth + 1u, exactBallots, allowBodyDrop)) ||
                        (everyLaneWord(left->Argument(0), half) && relatedValue(left->Argument(1), right, predicate, region, skipEntries, depth + 1u, exactBallots, allowBodyDrop))) return true;
                }
            }
            if (right->Opcode() == IrOpcode::BitwiseAnd32 && right->ArgumentCount() == 2u) {
                for (std::uint32_t half = 0; half < 2u; ++half) {
                    if ((everyLaneWord(right->Argument(1), half) && relatedValue(left, right->Argument(0), predicate, region, skipEntries, depth + 1u, exactBallots, allowBodyDrop)) ||
                        (everyLaneWord(right->Argument(0), half) && relatedValue(left, right->Argument(1), predicate, region, skipEntries, depth + 1u, exactBallots, allowBodyDrop))) return true;
                }
            }
        }
        if (const auto leftOwn = recognizeOwn(left)) {
            if (const auto rightOwn = recognizeOwn(right)) {
                if (relatedMaskWord(leftOwn->mask.low, rightOwn->mask.low, predicate, region, skipEntries, 0u, 0u, exactBallots, allowBodyDrop) && (waveSize == 32u || relatedMaskWord(leftOwn->mask.high, rightOwn->mask.high, predicate, region, skipEntries, 1u, 0u, exactBallots, allowBodyDrop))) return true;
            }
        }
        if (right->IsPhi()) {
            if (const IrBlock* skipPred = skipEntryPred(right, skipEntries)) {
                for (std::size_t index = 0; index < right->PhiBlockCount(); ++index) {
                    if (right->PhiBlock(index) == skipPred) return relatedValue(left, right->Argument(index), predicate, region, skipEntries, depth + 1u, exactBallots, allowBodyDrop);
                }
                return false;
            }
        }
        if (left->MayHaveSideEffects() || right->MayHaveSideEffects()) return false;
        if (left->Opcode() != right->Opcode() || left->Type() != right->Type() || left->ArgumentCount() != right->ArgumentCount() || left->Flags<std::uint64_t>() != right->Flags<std::uint64_t>()) return false;
        if (left->ArgumentCount() == 0u) return left->Opcode() == IrOpcode::LaneId;
        if (lateralValue(left->Opcode())) return false;
        for (std::size_t operand = 0; operand < left->ArgumentCount(); ++operand) {
            if (!relatedValue(left->Argument(operand), right->Argument(operand), predicate, region, skipEntries, depth + 1u, exactBallots, allowBodyDrop)) return false;
        }
        return true;
    }

    const IrBlock* followBody(const IrBlock* block) const {
        for (unsigned guard = 0; guard < 64u; ++guard) {
            const auto& info = program.Metadata().blockInfo[blockIndices.at(block)];
            if (info.terminator.kind != TerminatorKind::Branch) return block;
            if (std::ranges::any_of(block->Instructions(), [](const IrValue* instruction) { return !instruction->IsPhi(); })) return block;
            block = program.BlockOrder()[indices.at(info.terminator.trueBlock)];
        }
        return block;
    }

    const IrBlock* followSkip(const IrBlock* block, std::map<const IrBlock*, const IrBlock*>& skipEntries) const {
        for (unsigned guard = 0; guard < 64u; ++guard) {
            const auto& info = program.Metadata().blockInfo[blockIndices.at(block)];
            if (info.terminator.kind != TerminatorKind::Branch) return block;
            if (std::ranges::any_of(block->Instructions(), [](const IrValue* instruction) { return !instruction->IsPhi(); })) return block;
            const IrBlock* next = program.BlockOrder()[indices.at(info.terminator.trueBlock)];
            skipEntries.emplace(next, block);
            block = next;
        }
        return block;
    }

    bool tailPairs(const IrBlock* bodyBlock, const IrBlock* skipBlock, const IrValue* predicate, const std::set<const IrBlock*>& region, std::map<const IrBlock*, std::pair<const IrBlock*, const IrBlock*>>& touched, std::map<const IrBlock*, const IrBlock*> skipEntries, const IrBlock* skipPred, unsigned depth = 0) {
        if (depth > 32u) return false;
        const IrBlock* forwardedBody = followBody(bodyBlock);
        const IrBlock* forwardedSkip = followSkip(skipBlock, skipEntries);
        skipEntries.emplace(skipBlock, skipPred);
        if (forwardedBody != bodyBlock || forwardedSkip != skipBlock) {
            return tailPairs(forwardedBody, forwardedSkip, predicate, region, touched, skipEntries, skipBlock, depth + 1u);
        }
        if (const auto found = touched.find(bodyBlock); found != touched.end()) return found->second.first == skipBlock && found->second.second == skipPred;
        touched.emplace(bodyBlock, std::pair{skipBlock, skipPred});
        const auto& bodyInstructions = bodyBlock->Instructions();
        const auto& skipInstructions = skipBlock->Instructions();
        auto bodyIt = bodyInstructions.begin();
        auto skipIt = skipInstructions.begin();
        while (bodyIt != bodyInstructions.end() && (*bodyIt)->IsPhi()) ++bodyIt;
        while (skipIt != skipInstructions.end() && (*skipIt)->IsPhi()) ++skipIt;
        if (std::distance(bodyIt, bodyInstructions.end()) != std::distance(skipIt, skipInstructions.end())) return false;
        for (; bodyIt != bodyInstructions.end(); ++bodyIt, ++skipIt) {
            const IrValue* bodyInstruction = *bodyIt;
            const IrValue* skipInstruction = *skipIt;
            if (bodyInstruction->Opcode() == IrOpcode::Discard || skipInstruction->Opcode() == IrOpcode::Discard) return false;
            if (bodyInstruction->Opcode() != skipInstruction->Opcode() || bodyInstruction->ArgumentCount() != skipInstruction->ArgumentCount()) return false;
            if (bodyInstruction->Opcode() == IrOpcode::SetAttribute) {
                const auto& bodyExport = program.Metadata().exportInfo.at(bodyInstruction->Flags<ExportFlags>().index);
                const auto& skipExport = program.Metadata().exportInfo.at(skipInstruction->Flags<ExportFlags>().index);
                if (!(bodyExport == skipExport)) return false;
            }
            for (std::size_t operand = 0; operand < bodyInstruction->ArgumentCount(); ++operand) {
                if (!relatedValue(bodyInstruction->Argument(operand), skipInstruction->Argument(operand), predicate, region, skipEntries)) return false;
            }
        }
        const auto& bodyInfo = program.Metadata().blockInfo[blockIndices.at(bodyBlock)];
        const auto& skipInfo = program.Metadata().blockInfo[blockIndices.at(skipBlock)];
        if (bodyInfo.terminator.kind != skipInfo.terminator.kind) return false;
        if (bodyInfo.terminator.kind == TerminatorKind::Return) return true;
        if (bodyInfo.terminator.kind == TerminatorKind::Branch) {
            return tailPairs(program.BlockOrder()[indices.at(bodyInfo.terminator.trueBlock)], program.BlockOrder()[indices.at(skipInfo.terminator.trueBlock)], predicate, region, touched, skipEntries, skipBlock, depth + 1u);
        }
        if (bodyInfo.terminator.kind != TerminatorKind::ConditionalBranch) return false;
        if (bodyInfo.terminator.condition != skipInfo.terminator.condition || !bodyInfo.condition || !skipInfo.condition) return false;
        const bool anyLane = anyLaneCondition(bodyInfo.condition) && anyLaneCondition(skipInfo.condition);
        if (!relatedValue(bodyInfo.condition, skipInfo.condition, predicate, region, skipEntries, 0u, true, anyLane)) return false;
        return tailPairs(program.BlockOrder()[indices.at(bodyInfo.terminator.trueBlock)], program.BlockOrder()[indices.at(skipInfo.terminator.trueBlock)], predicate, region, touched, skipEntries, skipBlock, depth + 1u)
            && tailPairs(program.BlockOrder()[indices.at(bodyInfo.terminator.falseBlock)], program.BlockOrder()[indices.at(skipInfo.terminator.falseBlock)], predicate, region, touched, skipEntries, skipBlock, depth + 1u);
    }

    bool optionalBody(const IrBlock* branch, const IrBlock* body, const IrBlock* merge, const IrValue* predicate) {
        if (body == merge) return false;
        std::set<const IrBlock*> region;
        std::vector<const IrBlock*> regionOrder;
        std::set<const IrBlock*> copiedExits;
        std::vector<const IrBlock*> copiedExitOrder;
        std::vector<const IrBlock*> pending{body};
        while (!pending.empty()) {
            const IrBlock* block = pending.back();
            pending.pop_back();
            if (block == merge || !region.insert(block).second) continue;
            if (block == branch || region.size() > 64u) return false;
            regionOrder.push_back(block);
            if (program.Metadata().blockInfo[blockIndices.at(block)].terminator.kind == TerminatorKind::Return) {
                if (!keepsNothing(block) && copiedExits.insert(block).second) copiedExitOrder.push_back(block);
                continue;
            }
            for (const auto* successor : block->Successors()) pending.push_back(successor);
        }
        for (const auto* block : regionOrder) {
            for (const auto* predecessor : block->Predecessors()) {
                if (block == body ? predecessor != branch : !region.contains(predecessor)) return false;
            }
        }
        std::set<const IrValue*> merged;
        for (const auto* instruction : merge->Instructions()) {
            if (!instruction->IsPhi()) continue;
            if (instruction->ArgumentCount() < 2u || instruction->ArgumentCount() != instruction->PhiBlockCount()) return false;
            const IrValue* skipped = nullptr;
            std::vector<const IrValue*> taken;
            for (std::size_t index = 0; index < instruction->PhiBlockCount(); ++index) {
                if (instruction->PhiBlock(index) == branch) skipped = instruction->Argument(index)->Resolve();
                else if (region.contains(instruction->PhiBlock(index))) taken.push_back(instruction->Argument(index)->Resolve());
                else return false;
            }
            if (!skipped || taken.empty()) return false;
            if (quadObserved(instruction)) return false;
            for (const auto* value : taken) if (!inactiveEquals(value, skipped, predicate, region)) return false;
            merged.insert(instruction);
        }
        std::set<const IrBlock*> paired;
        if (!copiedExitOrder.empty()) {
            std::set<const IrBlock*> skipGraph;
            std::vector<const IrBlock*> skipOrder;
            std::vector<const IrBlock*> skipPending{merge};
            while (!skipPending.empty()) {
                const IrBlock* block = skipPending.back();
                skipPending.pop_back();
                if (region.contains(block) || !skipGraph.insert(block).second) continue;
                if (skipGraph.size() > 64u) return false;
                skipOrder.push_back(block);
                for (const auto* successor : block->Successors()) skipPending.push_back(successor);
            }
            std::map<std::pair<std::uint32_t, std::uint32_t>, const IrBlock*> skipRanges;
            for (const auto* block : skipOrder) {
                if (const auto range = pcRange(program.Metadata().blockInfo[blockIndices.at(block)])) skipRanges.try_emplace(*range, block);
            }
            for (const auto* block : regionOrder) {
                if (paired.contains(block)) continue;
                const auto range = pcRange(program.Metadata().blockInfo[blockIndices.at(block)]);
                if (!range) continue;
                const auto found = skipRanges.find(*range);
                if (found == skipRanges.end()) continue;
                std::vector<const IrBlock*> candidates;
                for (const auto* predecessor : found->second->Predecessors()) {
                    if (skipGraph.contains(predecessor) || predecessor == merge) candidates.push_back(predecessor);
                }
                for (const auto* predecessor : found->second->Predecessors()) {
                    if (!region.contains(predecessor)) continue;
                    const auto predecessorRange = pcRange(program.Metadata().blockInfo[blockIndices.at(predecessor)]);
                    if (!predecessorRange) continue;
                    for (const auto* copyPredecessor : block->Predecessors()) {
                        const auto copyRange = pcRange(program.Metadata().blockInfo[blockIndices.at(copyPredecessor)]);
                        if (copyRange && copyRange == predecessorRange) { candidates.push_back(predecessor); break; }
                    }
                }
                if (candidates.empty()) candidates.push_back(nullptr);
                for (const auto* skipPred : candidates) {
                    std::map<const IrBlock*, std::pair<const IrBlock*, const IrBlock*>> touched;
                    std::map<const IrBlock*, const IrBlock*> skipEntries;
                    if (tailPairs(block, found->second, predicate, region, touched, skipEntries, skipPred)) {
                        for (const auto& [pairedBlock, skipBlock] : touched) paired.insert(pairedBlock);
                        break;
                    }
                }
            }
            for (const auto* block : copiedExitOrder) if (!paired.contains(block)) return false;
        }
        for (const auto* block : regionOrder) {
            for (const auto* instruction : block->Instructions()) {
                if (instruction->Opcode() == IrOpcode::Discard) return false;
                if (instruction->Opcode() == IrOpcode::SetAttribute && !Boolean(instruction->Argument(1), false) && !paired.contains(block)) return false;
                for (const auto& use : instruction->OperandUses()) {
                    if (region.contains(use.user->Parent()) || merged.contains(use.user) || use.user->Opcode() == IrOpcode::Reference || use.user->Opcode() == IrOpcode::ReferenceU32) continue;
                    return false;
                }
            }
        }
        return !merged.empty() || !copiedExits.empty();
    }

    bool controlProven(const BlockInfo& info) {
        if (const auto found = controlResults.find(info.id); found != controlResults.end()) return found->second;
        if (!controlVisiting.insert(info.id).second) return false;
        const bool result = control(info);
        controlVisiting.erase(info.id);
        controlResults[info.id] = result;
        return result;
    }

    bool control(const BlockInfo& info) {
        const auto* branch = program.BlockOrder()[indices.at(info.id)];
        const auto* trueBlock = program.BlockOrder()[indices.at(info.terminator.trueBlock)];
        const auto* falseBlock = program.BlockOrder()[indices.at(info.terminator.falseBlock)];
        const IrValue* condition = info.condition->Resolve();
        const bool waveZero = info.terminator.condition == BranchCondition::ExecZero || info.terminator.condition == BranchCondition::VccZero;
        const bool waveNonZero = info.terminator.condition == BranchCondition::ExecNonZero || info.terminator.condition == BranchCondition::VccNonZero;
        if (waveZero || waveNonZero) {
            const IrValue* predicate = condition;
            if (waveZero) {
                if (condition->Opcode() != IrOpcode::LogicalNot || condition->ArgumentCount() != 1u) return false;
                predicate = condition->Argument(0)->Resolve();
            }
            if (!stable(predicate, 0u)) return false;
            if (uniform(predicate)) return true;
            if (predicate->Opcode() == IrOpcode::LogicalAnd && predicate->ArgumentCount() == 2u) {
                for (unsigned index = 0; index < 2u; ++index) {
                    const auto mask = own(predicate->Argument(index));
                    if (mask && uniform(predicate->Argument(1u - index)) && guaranteed(branch, *mask)) return true;
                }
            }
            const auto* body = waveZero ? falseBlock : trueBlock;
            const auto* merge = waveZero ? trueBlock : falseBlock;
            return optionalBody(branch, body, merge, predicate);
        }
        bool inverted = false;
        if (condition->Opcode() == IrOpcode::LogicalNot && condition->ArgumentCount() == 1u) { condition = condition->Argument(0)->Resolve(); inverted = true; }
        if (const auto mask = any(condition)) {
            if (inverted) restrict(info.condition->Resolve());
            const bool g = guaranteed(branch, *mask, inverted ? falseBlock : trueBlock);
            return g;
        }
        const bool s = stable(info.condition, 0u);
        return s;
    }

    const IrProgram& program;
    std::uint32_t waveSize;
    std::set<const IrValue*> restricted;
    std::map<const IrValue*, ReplayMask> ownMasks;
    std::map<std::pair<std::uint32_t, std::uint32_t>, unsigned> masks;
    std::map<std::pair<std::uint32_t, std::uint32_t>, HelperMask> helperMasks;
    std::unordered_map<const IrValue*, std::optional<std::uint32_t>> helperValues;
    std::unordered_map<const IrValue*, unsigned> stableValues;
    WaveUniformValues waveUniform{program};
    std::map<std::uint32_t, std::size_t> indices;
    std::map<const IrBlock*, std::size_t> blockIndices;
    std::vector<std::vector<const IrBlock*>> allPaths;
    std::map<std::uint32_t, bool> controlResults;
    std::set<std::uint32_t> controlVisiting;
};

std::optional<std::set<std::uint32_t>> Values(const IrProgram& program, const IrValue* value, std::set<const IrValue*>& visiting, unsigned depth, std::uint32_t shift, std::optional<unsigned> component = {}, const IrValue* active = nullptr) {
    if (value == nullptr || depth > 64u || shift >= 32u) return std::nullopt;
    value = value->Resolve();
    if (!visiting.insert(value).second) return std::nullopt;
    const auto finish = [&](std::optional<std::set<std::uint32_t>> result) {
        visiting.erase(value);
        if (result && result->size() > 16u) return std::optional<std::set<std::uint32_t>>{};
        return result;
    };
    const auto child = [&](const IrValue* next, std::optional<unsigned> part = {}) { return Values(program, next, visiting, depth + 1u, shift, part, active); };
    if (component) {
        if (value->Opcode() == IrOpcode::CompositeConstructU32x4 && *component < value->ArgumentCount()) return finish(child(value->Argument(*component)));
        if (value->Opcode() == IrOpcode::Select && value->ArgumentCount() == 3u) {
            if (active != nullptr && (Implies(active, value->Argument(0)) || GuardImplies(program, active, value->Argument(0)))) return finish(child(value->Argument(1), component));
            if (active != nullptr && ImpliesNot(active, value->Argument(0))) return finish(child(value->Argument(2), component));
            auto left = child(value->Argument(1), component);
            auto right = child(value->Argument(2), component);
            if (!left || !right) return finish(std::nullopt);
            left->insert(right->begin(), right->end());
            return finish(std::move(left));
        }
        return finish(std::nullopt);
    }
    if (value->HasImmediate() && value->Type() == IrType::U32) return finish(std::set<std::uint32_t>{(value->ImmediateU32() >> shift) & 0xffu});
    if (value->Opcode() == IrOpcode::CompositeExtractU32x4 && value->ArgumentCount() == 2u && value->Argument(1)->Resolve()->HasImmediate()) return finish(child(value->Argument(0), value->Argument(1)->Resolve()->ImmediateU32()));
    if (value->Opcode() == IrOpcode::SelectU32 || value->Opcode() == IrOpcode::Select) {
        if (value->ArgumentCount() != 3u) return finish(std::nullopt);
        if (active != nullptr && (Implies(active, value->Argument(0)) || GuardImplies(program, active, value->Argument(0)))) return finish(child(value->Argument(1)));
        if (active != nullptr && ImpliesNot(active, value->Argument(0))) return finish(child(value->Argument(2)));
        auto left = child(value->Argument(1));
        auto right = child(value->Argument(2));
        if (!left || !right) return finish(std::nullopt);
        left->insert(right->begin(), right->end());
        return finish(std::move(left));
    }
    if (value->Opcode() == IrOpcode::Phi) {
        std::set<std::uint32_t> result;
        for (const auto* argument : value->Arguments()) {
            const auto values = child(argument);
            if (!values) return finish(std::nullopt);
            result.insert(values->begin(), values->end());
        }
        return finish(std::move(result));
    }
    return finish(std::nullopt);
}

}

StencilExportMode SelectStencilExportMode(const IrProgram& program, std::span<const std::uint32_t> capabilities, bool operationValue, bool earlyTests, bool ordered) {
    const bool exports = program.Resources().stage == IrShaderStage::Pixel && std::ranges::any_of(program.Info().outputs, [](const StageOutput& output) { return output.kind == StageOutputKind::StencilRef; });
    if (!exports) return StencilExportMode::None;
    if (std::ranges::find(capabilities, static_cast<std::uint32_t>(spv::CapabilityStencilExportEXT)) != capabilities.end()) return StencilExportMode::Native;
    const auto values = StencilReferenceValues(program, operationValue ? 8u : 0u);
    if (values.empty() && !operationValue) throw std::runtime_error("stencil reference export emulation found no stencil export");
    if (!StencilReferenceDefinedForKeptInvocations(program)) throw std::runtime_error("stencil reference export emulation requires a stencil export on every kept path");
    if (earlyTests || ordered) throw std::runtime_error("stencil reference export emulation requires a replay-safe pixel shader with late tests");
    if (!values.empty() && StencilReplaySafe(program, StencilReplayLanesFixed(capabilities))) return StencilExportMode::Replay;
    if (!operationValue) throw std::runtime_error("stencil reference export emulation requires a replay-safe pixel shader with late tests");
    if (std::ranges::any_of(program.Info().outputs, [](const StageOutput& output) { return output.kind == StageOutputKind::Mrt && output.location == StencilAttachmentLocation; })) throw std::runtime_error("stencil operation value attachment export requires unused color output location 7");
    return StencilExportMode::Attachment;
}

std::vector<std::uint32_t> StencilReferenceValues(const IrProgram& program) {
    return StencilReferenceValues(program, 0u);
}

std::vector<std::uint32_t> StencilReferenceValues(const IrProgram& program, std::uint32_t shift) {
    std::set<std::uint32_t> result;
    for (const auto& block : program.Blocks()) {
        for (const auto* instruction : block->Instructions()) {
            if (instruction->Opcode() != IrOpcode::SetAttribute) continue;
            const auto& info = program.Metadata().exportInfo.at(instruction->Flags<ExportFlags>().index);
            if (info.kind != ExportTargetKind::MrtZ || (info.en & 2u) == 0u) continue;
            std::set<const IrValue*> visiting;
            const auto values = Values(program, instruction->Argument(0), visiting, 0u, shift, 1u, instruction->Argument(1));
            if (!values) {
                std::vector<std::uint32_t> all(256u);
                std::iota(all.begin(), all.end(), 0u);
                return all;
            }
            result.insert(values->begin(), values->end());
        }
    }
    return {result.begin(), result.end()};
}

bool StencilReferenceDefinedForKeptInvocations(const IrProgram& program) {
    const auto& blocks = program.BlockOrder();
    const auto& metadata = program.Metadata().blockInfo;
    if (blocks.empty() || blocks.size() != metadata.size()) return false;
    std::map<std::uint32_t, std::size_t> indices;
    for (std::size_t index = 0; index < metadata.size(); ++index) if (!indices.emplace(metadata[index].id, index).second) return false;
    std::vector<std::vector<std::size_t>> successors(blocks.size()), predecessors(blocks.size());
    for (std::size_t index = 0; index < metadata.size(); ++index) {
        const auto& term = metadata[index].terminator;
        if (term.loopHeader || (term.kind != TerminatorKind::Branch && term.kind != TerminatorKind::ConditionalBranch && term.kind != TerminatorKind::Return)) return false;
        const auto edge = [&](std::uint32_t id) {
            const auto found = indices.find(id);
            if (found == indices.end()) return false;
            successors[index].push_back(found->second);
            predecessors[found->second].push_back(index);
            return true;
        };
        if (term.kind == TerminatorKind::Branch && !edge(term.trueBlock)) return false;
        if (term.kind == TerminatorKind::ConditionalBranch && (!edge(term.trueBlock) || !edge(term.falseBlock))) return false;
    }
    std::vector<unsigned> reached(blocks.size());
    std::function<bool(std::size_t)> visit = [&](std::size_t index) {
        if (reached[index] == 1u) return false;
        if (reached[index] == 2u) return true;
        reached[index] = 1u;
        for (const auto next : successors[index]) if (!visit(next)) return false;
        reached[index] = 2u;
        return true;
    };
    if (!visit(0u)) return false;
    struct State {
        std::set<const IrValue*> written;
        const IrValue* live = nullptr;
        bool liveKnown = true;
    };
    std::vector<std::optional<State>> states(blocks.size());
    bool valid = true;
    std::function<const State&(std::size_t)> resolve = [&](std::size_t index) -> const State& {
        if (states[index]) return *states[index];
        State state;
        bool first = true;
        for (const auto previous : predecessors[index]) {
            if (reached[previous] != 2u) continue;
            const auto& incoming = resolve(previous);
            if (first) { state = incoming; first = false; }
            else {
                std::set<const IrValue*> common;
                std::set_intersection(state.written.begin(), state.written.end(), incoming.written.begin(), incoming.written.end(), std::inserter(common, common.begin()));
                state.written = std::move(common);
                state.liveKnown = state.liveKnown && incoming.liveKnown && state.live == incoming.live;
            }
        }
        for (const auto* instruction : blocks[index]->Instructions()) {
            if (instruction->Opcode() != IrOpcode::SetAttribute) continue;
            const auto& info = program.Metadata().exportInfo.at(instruction->Flags<ExportFlags>().index);
            const auto* active = instruction->Argument(1)->Resolve();
            if (info.kind == ExportTargetKind::MrtZ && (info.en & 2u) != 0u && !Boolean(active, false)) state.written.insert(Boolean(active, true) ? nullptr : active);
            if (info.vm) {
                state.live = Boolean(active, true) ? nullptr : active;
                state.liveKnown = true;
            }
        }
        if (metadata[index].terminator.kind == TerminatorKind::Return) {
            const bool killed = state.liveKnown && Boolean(state.live, false);
            const bool written = state.written.contains(nullptr) || (state.liveKnown && std::ranges::any_of(state.written, [&](const IrValue* guard) { return Implies(state.live, guard) || GuardImplies(program, state.live, guard); }));
            if (!killed && !written) valid = false;
        }
        states[index] = std::move(state);
        return *states[index];
    };
    for (std::size_t index = 0; index < blocks.size(); ++index) if (reached[index] == 2u) resolve(index);
    return valid;
}

bool LayerReplaySafe(const IrProgram& program) {
    if (program.Info().bdaWrites) return false;
    for (const auto& block : program.Blocks()) {
        for (const auto* instruction : block->Instructions()) {
            const auto opcode = instruction->Opcode();
            if (opcode == IrOpcode::ImageBvhIntersectRay || (BufferAccessOf(opcode) == BufferAccess::Write || BufferAccessOf(opcode) == BufferAccess::Atomic) || AddressOpcodeInfoOf(opcode).access == AddressAccess::Write || AddressOpcodeInfoOf(opcode).access == AddressAccess::Atomic || ImageOpcodeInfoOf(opcode).access == ImageAccess::Write || ImageOpcodeInfoOf(opcode).access == ImageAccess::Atomic) return false;
            if (opcode == IrOpcode::UndefU1 || opcode == IrOpcode::UndefU8 || opcode == IrOpcode::UndefU16 || opcode == IrOpcode::UndefU32 || opcode == IrOpcode::UndefU64) return false;
            if (opcode == IrOpcode::ShaderClock || opcode == IrOpcode::RealtimeClock) return false;
            if (SharedAccessOf(opcode) != SharedAccess::None) {
                const auto memory = instruction->Flags<MemoryFlags>().index;
                if (memory >= program.Resources().memoryInfo.size() || program.Resources().memoryInfo[memory].kind != ResourceKind::Lds) return false;
                continue;
            }
            if (!instruction->MayHaveSideEffects()) continue;
            switch (opcode) {
                case IrOpcode::Barrier:
                case IrOpcode::MeshAllocate:
                case IrOpcode::Branch:
                case IrOpcode::BranchConditional:
                case IrOpcode::Return:
                case IrOpcode::Unreachable:
                case IrOpcode::Discard:
                case IrOpcode::Reference:
                case IrOpcode::ReferenceU32:
                case IrOpcode::SetAttribute:
                case IrOpcode::InterpolateHostP2:
                case IrOpcode::SetRegister:
                case IrOpcode::SetThreadBitScalarRegister:
                case IrOpcode::SetScalarMaskTag:
                case IrOpcode::SetScalarRegister:
                case IrOpcode::SetVectorRegister:
                case IrOpcode::StoreVectorWindow:
                case IrOpcode::SetGotoVariable:
                case IrOpcode::SetScc:
                case IrOpcode::SetExec:
                case IrOpcode::SetExecLo:
                case IrOpcode::SetExecHi:
                case IrOpcode::SetVcc:
                case IrOpcode::SetVccLo:
                case IrOpcode::SetVccHi:
                case IrOpcode::SetM0:
                case IrOpcode::Waitcnt:
                case IrOpcode::InstPrefetch:
                    break;
                case IrOpcode::Sendmsg:
                    if (instruction->ArgumentCount() != 0u) return false;
                    break;
                default:
                    return false;
            }
        }
    }
    return true;
}

bool StencilReplayLanesFixed(std::span<const std::uint32_t> capabilities) {
    const auto has = [&](spv::Capability capability) { return std::ranges::find(capabilities, static_cast<std::uint32_t>(capability)) != capabilities.end(); };
    return has(spv::CapabilityPhysicalStorageBufferAddresses) && has(spv::CapabilityInt64);
}

bool StencilReplayNeedsStore(const IrProgram& program, std::span<const std::uint32_t> capabilities) {
    return StencilReplayLanesFixed(capabilities) && !StencilReplaySafe(program, false);
}

bool StencilReplaySafe(const IrProgram& program, bool lanesFixed) {
    if (program.Info().sharedMemoryBytes != 0u || program.Info().bdaWrites || (program.Info().usesFaultBuffer && program.Resources().guardedSrtSlots.empty())) return false;
    if (program.Info().usesFaultBuffer && !FaultControlFlowAcyclic(program)) return false;
    for (const auto& input : program.Info().inputs) if (input.kind == StageInputKind::PrimitiveId) return false;
    bool masks = false;
    WaveUniformValues uniform(program);
    for (const auto& info : program.Metadata().blockInfo) {
        if (info.terminator.loopHeader) return false;
        if (info.terminator.kind != TerminatorKind::ConditionalBranch) continue;
        const auto kind = info.terminator.condition;
        masks = masks || kind == BranchCondition::ExecZero || kind == BranchCondition::ExecNonZero || kind == BranchCondition::VccZero || kind == BranchCondition::VccNonZero;
    }
    for (const auto& block : program.Blocks()) {
        for (const auto* instruction : block->Instructions()) {
            const auto opcode = instruction->Opcode();
            if (opcode == IrOpcode::Loop || opcode == IrOpcode::LoopMerge || opcode == IrOpcode::ImageBvhIntersectRay || BufferAccessOf(opcode) == BufferAccess::Atomic || AddressOpcodeInfoOf(opcode).access == AddressAccess::Write || AddressOpcodeInfoOf(opcode).access == AddressAccess::Atomic || SharedAccessOf(opcode) != SharedAccess::None || ImageOpcodeInfoOf(opcode).access == ImageAccess::Write || ImageOpcodeInfoOf(opcode).access == ImageAccess::Atomic) return false;
            if (opcode == IrOpcode::UndefU1 || opcode == IrOpcode::UndefU8 || opcode == IrOpcode::UndefU16 || opcode == IrOpcode::UndefU32 || opcode == IrOpcode::UndefU64) return false;
            if (opcode == IrOpcode::ShaderClock || opcode == IrOpcode::RealtimeClock) return false;
            if (!lanesFixed && ((opcode == IrOpcode::ReadFirstLane && (instruction->ArgumentCount() == 0u || !uniform.Uniform(instruction->Argument(0)))) || opcode == IrOpcode::ReadLane || opcode == IrOpcode::WriteLane || opcode == IrOpcode::DppMoveU32 || opcode == IrOpcode::DppUpdateU32 || opcode == IrOpcode::Permlane16U32 || opcode == IrOpcode::PermuteU32 || opcode == IrOpcode::BpermuteU32 || opcode == IrOpcode::HalfSwapU32 || opcode == IrOpcode::SwizzleU32)) return false;
            masks = masks || opcode == IrOpcode::Ballot || opcode == IrOpcode::LaneId || opcode == IrOpcode::WqmU64;
            if (!instruction->MayHaveSideEffects()) continue;
            switch (opcode) {
                case IrOpcode::Branch:
                case IrOpcode::BranchConditional:
                case IrOpcode::Return:
                case IrOpcode::Unreachable:
                case IrOpcode::Discard:
                case IrOpcode::Reference:
                case IrOpcode::ReferenceU32:
                case IrOpcode::SetAttribute:
                case IrOpcode::InterpolateHostP2:
                case IrOpcode::SetRegister:
                case IrOpcode::SetThreadBitScalarRegister:
                case IrOpcode::SetScalarMaskTag:
                case IrOpcode::SetScalarRegister:
                case IrOpcode::SetVectorRegister:
                case IrOpcode::StoreVectorWindow:
                case IrOpcode::SetGotoVariable:
                case IrOpcode::SetScc:
                case IrOpcode::SetExec:
                case IrOpcode::SetExecLo:
                case IrOpcode::SetExecHi:
                case IrOpcode::SetVcc:
                case IrOpcode::SetVccLo:
                case IrOpcode::SetVccHi:
                case IrOpcode::SetM0:
                case IrOpcode::Waitcnt:
                case IrOpcode::InstPrefetch:
                    break;
                case IrOpcode::Sendmsg:
                    if (program.Resources().stage != IrShaderStage::Vertex || instruction->ArgumentCount() != 0u) return false;
                    break;
                default:
                    return false;
            }
        }
    }
    return lanesFixed || !masks || MaskReplaySafety(program).Check();
}

}
