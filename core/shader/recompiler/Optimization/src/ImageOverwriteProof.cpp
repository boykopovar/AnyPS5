#include "Optimization/ImageOverwriteProof.hpp"
#include "IntermediateRepresentation/IrMetadata.hpp"
#include "RdnaDecoder/RdnaImageOpDecoder.hpp"
#include <algorithm>
#include <bit>
#include <limits>
#include <optional>
#include <unordered_map>
#include <vector>

namespace ShaderRecompiler {

namespace {

constexpr std::uint32_t NoRegister = NoOverwriteRegister;
constexpr std::size_t MaxLanes = 1024;
constexpr std::size_t MaxTileCells = 1u << 16u;
constexpr std::uint32_t DenseIdLimit = 8192u;
constexpr std::uint32_t InvalidIndex = std::numeric_limits<std::uint32_t>::max();
constexpr int MemoUnset = -1;
constexpr int MemoNull = -2;

struct LaneValues {
    bool uniform = true;
    std::int64_t scalar = 0;
    std::size_t offset = 0;
};

struct BoolMask {
    bool uniform = true;
    bool scalar = false;
    std::size_t offset = 0;
};

struct Form {
    std::array<std::int64_t, 3> group{};
    std::uint32_t uniform = NoRegister;
    LaneValues values;

    [[nodiscard]] bool HasGroup() const { return group[0] != 0 || group[1] != 0 || group[2] != 0; }
    [[nodiscard]] bool LaneOnly() const { return !HasGroup() && uniform == NoRegister; }
    [[nodiscard]] std::optional<std::uint32_t> GroupAxis() const {
        std::optional<std::uint32_t> axis;
        for (std::uint32_t index = 0; index < 3; ++index) {
            if (group[index] == 0) continue;
            if (axis.has_value()) return std::nullopt;
            axis = index;
        }
        return axis;
    }
};

std::uint32_t U32(std::int64_t value) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(value));
}

bool ImmediateOperand(const IrValue* value, std::uint32_t& result) {
    const auto* resolved = value->Resolve();
    if (!resolved->HasImmediate()) return false;
    result = resolved->ImmediateU32();
    return true;
}

struct Bound {
    std::uint32_t axis = 0;
    std::int64_t scale = 0;
    LaneValues values;
    std::uint32_t reg = NoRegister;
    std::uint32_t immediate = 0;
};

struct Atoms {
    std::uint32_t fullGroups = 0;
    bool allActive = true;
    std::vector<std::uint8_t> active;
    std::vector<Bound> bounds;

    void MaterializeActive(std::size_t count) {
        if (!allActive) return;
        active.assign(count, 1u);
        allActive = false;
    }
};

class Prover {
public:
    std::vector<ImageOverwriteRange> ranges;
    std::vector<std::uint8_t> covered;

    void Reset(const std::array<std::uint32_t, 3>& groupThreads) {
        threads = groupThreads;
        lanes = static_cast<std::size_t>(groupThreads[0]) * groupThreads[1] * groupThreads[2];
        ranges.clear();
        forms.clear();
        laneArena.clear();
        boolArena.clear();
        for (const auto id : memoTouched) memoDense[id] = MemoUnset;
        memoTouched.clear();
        memoOverflow.clear();
        for (const auto key : halfTouched) halfDense[key] = MemoUnset;
        halfTouched.clear();
        halfOverflow.clear();
        clearBoolMemo();
    }

    [[nodiscard]] std::size_t Lanes() const { return lanes; }
    [[nodiscard]] const Form& GetForm(int idx) const { return forms[static_cast<std::size_t>(idx)]; }
    [[nodiscard]] const std::int64_t* LanePtr(std::size_t offset) const { return laneArena.data() + offset; }
    [[nodiscard]] std::size_t BoolMark() const { return boolArena.size(); }
    void ReleaseBools(std::size_t mark) {
        boolArena.resize(mark);
        clearBoolMemo();
    }

    int EvaluateIdx(const IrValue* value) {
        value = value->Resolve();
        const auto id = value->Id();
        int slot = MemoUnset;
        if (id < DenseIdLimit) {
            if (id < memoDense.size()) slot = memoDense[id];
        } else if (const auto found = memoOverflow.find(id); found != memoOverflow.end()) {
            slot = found->second;
        }
        if (slot != MemoUnset) return slot;

        auto computed = compute(value);
        int nextSlot = MemoNull;
        if (computed) {
            nextSlot = static_cast<int>(forms.size());
            forms.push_back(*computed);
        }
        if (id < DenseIdLimit) {
            if (id >= memoDense.size()) memoDense.resize(static_cast<std::size_t>(id) + 1u, MemoUnset);
            memoDense[id] = nextSlot;
            memoTouched.push_back(id);
        } else {
            memoOverflow.emplace(id, nextSlot);
        }
        return nextSlot;
    }

    std::optional<Form> Half(const IrValue* value, std::uint32_t shift) {
        value = value->Resolve();
        const auto id = value->Id();
        const bool useDense = id < DenseIdLimit && (shift == 0u || shift == 16u);
        const std::uint32_t denseKey = (id << 1u) | (shift == 16u ? 1u : 0u);
        const std::uint64_t overflowKey = (static_cast<std::uint64_t>(id) << 32u) | shift;
        int slot = MemoUnset;
        if (useDense) {
            if (denseKey < halfDense.size()) slot = halfDense[denseKey];
        } else if (const auto found = halfOverflow.find(overflowKey); found != halfOverflow.end()) {
            slot = found->second;
        }
        if (slot != MemoUnset) {
            if (slot == MemoNull) return std::nullopt;
            return forms[static_cast<std::size_t>(slot)];
        }
        auto computed = computeHalf(value, shift);
        int nextSlot = MemoNull;
        if (computed) {
            nextSlot = static_cast<int>(forms.size());
            forms.push_back(*computed);
        }
        if (useDense) {
            if (denseKey >= halfDense.size()) halfDense.resize(static_cast<std::size_t>(denseKey) + 1u, MemoUnset);
            if (halfDense[denseKey] == MemoUnset) halfTouched.push_back(denseKey);
            halfDense[denseKey] = nextSlot;
        } else {
            halfOverflow.emplace(overflowKey, nextSlot);
        }
        return computed;
    }

    bool Collect(const IrValue* predicate, Atoms& atoms) {
        predicate = predicate->Resolve();
        if (predicate->HasImmediate()) return predicate->ImmediateBool();
        if (predicate->Opcode() == IrOpcode::LogicalAnd && predicate->ArgumentCount() == 2) {
            return Collect(predicate->Argument(0), atoms) && Collect(predicate->Argument(1), atoms);
        }
        if (predicate->Opcode() == IrOpcode::LogicalOr && predicate->ArgumentCount() == 2) {
            const auto isFullGroups = [](const IrValue* value) {
                if (value->Opcode() != IrOpcode::IEqual32 || value->ArgumentCount() != 2) return false;
                for (std::size_t side = 0; side < 2; ++side) {
                    std::uint32_t immediate = 0;
                    std::uint32_t kind = 0;
                    std::uint32_t component = 0;
                    const auto* other = value->Argument(1 - side)->Resolve();
                    if (ImmediateOperand(value->Argument(side), immediate) && immediate == 0u && other->Opcode() == IrOpcode::GetBuiltin && other->ArgumentCount() == 2
                        && ImmediateOperand(other->Argument(0), kind) && ImmediateOperand(other->Argument(1), component)
                        && static_cast<StageInputKind>(kind) == StageInputKind::PartialGroups && component == 0u) {
                        return true;
                    }
                }
                return false;
            };
            const auto* left = predicate->Argument(0)->Resolve();
            const auto* right = predicate->Argument(1)->Resolve();
            const IrValue* guarded = isFullGroups(left) ? right : isFullGroups(right) ? left : nullptr;
            if (guarded != nullptr) {
                Atoms branch;
                if (Collect(guarded, branch) && branch.bounds.empty() && (branch.allActive || std::all_of(branch.active.begin(), branch.active.end(), [](std::uint8_t lane) { return lane != 0u; }))) {
                    atoms.fullGroups |= branch.fullGroups;
                    return true;
                }
            }
        }
        if ((predicate->Opcode() == IrOpcode::ULessThan32 || predicate->Opcode() == IrOpcode::UGreaterThan32) && predicate->ArgumentCount() == 2) {
            const bool less = predicate->Opcode() == IrOpcode::ULessThan32;
            if (less32(predicate->Argument(less ? 0 : 1), predicate->Argument(less ? 1 : 0), atoms)) return true;
        }
        const auto local = localBool(predicate);
        if (!local) return false;
        if (local->uniform) {
            if (!local->scalar) {
                atoms.MaterializeActive(lanes);
                std::fill(atoms.active.begin(), atoms.active.end(), std::uint8_t{0});
            }
            return true;
        }
        atoms.MaterializeActive(lanes);
        const std::uint8_t* src = boolArena.data() + local->offset;
        std::uint8_t* dst = atoms.active.data();
        for (std::size_t index = 0; index < lanes; ++index) {
            dst[index] = static_cast<std::uint8_t>(dst[index] & src[index]);
        }
        return true;
    }

private:
    std::array<std::uint32_t, 3> threads{};
    std::size_t lanes = 0;
    std::vector<Form> forms;
    std::vector<std::int64_t> laneArena;
    std::vector<std::uint8_t> boolArena;
    std::vector<int> memoDense;
    std::vector<std::uint32_t> memoTouched;
    std::unordered_map<std::uint32_t, int> memoOverflow;
    std::vector<int> halfDense;
    std::vector<std::uint32_t> halfTouched;
    std::unordered_map<std::uint64_t, int> halfOverflow;
    std::vector<BoolMask> boolMasks;
    std::vector<int> boolMemoDense;
    std::vector<std::uint32_t> boolMemoTouched;
    std::unordered_map<std::uint32_t, int> boolMemoOverflow;

    void clearBoolMemo() {
        boolMasks.clear();
        for (const auto id : boolMemoTouched) boolMemoDense[id] = MemoUnset;
        boolMemoTouched.clear();
        boolMemoOverflow.clear();
    }

    std::size_t allocLanes() {
        const std::size_t offset = laneArena.size();
        laneArena.resize(offset + lanes);
        return offset;
    }

    std::size_t allocBools() {
        const std::size_t offset = boolArena.size();
        boolArena.resize(offset + lanes);
        return offset;
    }

    template <typename Fn>
    LaneValues mapUnary(const LaneValues& src, Fn&& fn) {
        if (src.uniform) return LaneValues{true, fn(src.scalar), 0u};
        const std::size_t dstOff = allocLanes();
        const std::int64_t* s = laneArena.data() + src.offset;
        std::int64_t* d = laneArena.data() + dstOff;
        for (std::size_t i = 0; i < lanes; ++i) d[i] = fn(s[i]);
        return LaneValues{false, 0, dstOff};
    }

    template <typename Fn>
    LaneValues mapBinary(const LaneValues& left, const LaneValues& right, Fn&& fn) {
        if (left.uniform && right.uniform) return LaneValues{true, fn(left.scalar, right.scalar), 0u};
        const std::size_t dstOff = allocLanes();
        std::int64_t* d = laneArena.data() + dstOff;
        if (left.uniform) {
            const std::int64_t s = left.scalar;
            const std::int64_t* r = laneArena.data() + right.offset;
            for (std::size_t i = 0; i < lanes; ++i) d[i] = fn(s, r[i]);
        } else if (right.uniform) {
            const std::int64_t* l = laneArena.data() + left.offset;
            const std::int64_t s = right.scalar;
            for (std::size_t i = 0; i < lanes; ++i) d[i] = fn(l[i], s);
        } else {
            const std::int64_t* l = laneArena.data() + left.offset;
            const std::int64_t* r = laneArena.data() + right.offset;
            for (std::size_t i = 0; i < lanes; ++i) d[i] = fn(l[i], r[i]);
        }
        return LaneValues{false, 0, dstOff};
    }

    template <typename Fn>
    BoolMask mapBoolBinary(const BoolMask& left, const BoolMask& right, Fn&& fn) {
        if (left.uniform && right.uniform) return BoolMask{true, fn(left.scalar, right.scalar), 0u};
        const std::size_t dstOff = allocBools();
        std::uint8_t* d = boolArena.data() + dstOff;
        if (left.uniform) {
            const bool s = left.scalar;
            const std::uint8_t* r = boolArena.data() + right.offset;
            for (std::size_t i = 0; i < lanes; ++i) d[i] = fn(s, r[i] != 0u) ? 1u : 0u;
        } else if (right.uniform) {
            const std::uint8_t* l = boolArena.data() + left.offset;
            const bool s = right.scalar;
            for (std::size_t i = 0; i < lanes; ++i) d[i] = fn(l[i] != 0u, s) ? 1u : 0u;
        } else {
            const std::uint8_t* l = boolArena.data() + left.offset;
            const std::uint8_t* r = boolArena.data() + right.offset;
            for (std::size_t i = 0; i < lanes; ++i) d[i] = fn(l[i] != 0u, r[i] != 0u) ? 1u : 0u;
        }
        return BoolMask{false, false, dstOff};
    }

    [[nodiscard]] bool allEqual(const LaneValues& v) const {
        if (v.uniform) return true;
        const std::int64_t* p = laneArena.data() + v.offset;
        const std::int64_t front = p[0];
        for (std::size_t i = 1; i < lanes; ++i) {
            if (p[i] != front) return false;
        }
        return true;
    }

    [[nodiscard]] std::int64_t frontLane(const LaneValues& v) const {
        return v.uniform ? v.scalar : laneArena[v.offset];
    }

    [[nodiscard]] static Form constant(std::int64_t value) {
        Form form;
        form.values = LaneValues{true, value, 0u};
        return form;
    }

    [[nodiscard]] bool zero(const Form& form) const {
        if (!form.LaneOnly()) return false;
        if (form.values.uniform) return U32(form.values.scalar) == 0u;
        const std::int64_t* p = laneArena.data() + form.values.offset;
        for (std::size_t i = 0; i < lanes; ++i) {
            if (U32(p[i]) != 0u) return false;
        }
        return true;
    }

    LaneValues fillLocalAxis(std::uint32_t component) {
        if (threads[component] == 1u) return LaneValues{true, 0, 0u};
        const std::size_t dstOff = allocLanes();
        std::int64_t* d = laneArena.data() + dstOff;
        if (component == 0u) {
            const std::uint32_t tx = threads[0];
            std::uint32_t x = 0;
            for (std::size_t i = 0; i < lanes; ++i) {
                d[i] = static_cast<std::int64_t>(x);
                if (++x == tx) x = 0u;
            }
        } else if (component == 1u) {
            const std::uint32_t tx = threads[0];
            const std::uint32_t ty = threads[1];
            std::uint32_t x = 0;
            std::uint32_t y = 0;
            for (std::size_t i = 0; i < lanes; ++i) {
                d[i] = static_cast<std::int64_t>(y);
                if (++x == tx) {
                    x = 0u;
                    if (++y == ty) y = 0u;
                }
            }
        } else {
            const std::size_t xy = static_cast<std::size_t>(threads[0]) * threads[1];
            std::size_t c = 0;
            std::uint32_t z = 0;
            for (std::size_t i = 0; i < lanes; ++i) {
                d[i] = static_cast<std::int64_t>(z);
                if (++c == xy) {
                    c = 0u;
                    ++z;
                }
            }
        }
        return LaneValues{false, 0, dstOff};
    }

    bool require(const Form& form, std::uint32_t bits) {
        if (form.uniform != NoRegister || bits == 0u || bits >= 32u) return false;
        const auto axis = form.GroupAxis();
        if (!axis.has_value() || form.group[*axis] <= 0) return false;
        std::int64_t low = form.values.scalar;
        std::int64_t high = form.values.scalar;
        if (!form.values.uniform) {
            const std::int64_t* p = laneArena.data() + form.values.offset;
            const auto [minIt, maxIt] = std::minmax_element(p, p + lanes);
            low = *minIt;
            high = *maxIt;
        }
        if (low < 0 || high > std::numeric_limits<std::int32_t>::max()) return false;
        const auto scale = static_cast<std::uint32_t>(form.group[*axis]);
        for (auto& range : ranges) {
            if (range.groupAxis != *axis || range.scale != scale || range.bits != bits) continue;
            range.minLane = std::min(range.minLane, static_cast<std::int32_t>(low));
            range.maxLane = std::max(range.maxLane, static_cast<std::int32_t>(high));
            return true;
        }
        if (ranges.size() >= 4u) return false;
        ranges.push_back({*axis, scale, static_cast<std::int32_t>(low), static_cast<std::int32_t>(high), bits});
        return true;
    }

    std::optional<Form> truncated(const IrValue* value, std::uint32_t bits) {
        const int idx = EvaluateIdx(value);
        if (idx == MemoNull) return std::nullopt;
        Form result = forms[static_cast<std::size_t>(idx)];
        if (result.LaneOnly()) {
            const auto mask = bits >= 32u ? 0xffffffffu : (1u << bits) - 1u;
            result.values = mapUnary(result.values, [mask](std::int64_t v) { return static_cast<std::int64_t>(U32(v) & mask); });
            return result;
        }
        if (!require(result, bits)) return std::nullopt;
        return result;
    }

    std::optional<Form> computeHalf(const IrValue* value, std::uint32_t shift) {
        const auto op = value->Opcode();
        std::uint32_t immediate = 0;
        if ((op == IrOpcode::BitwiseOr32 || op == IrOpcode::BitwiseXor32) && value->ArgumentCount() == 2) {
            auto left = Half(value->Argument(0), shift);
            auto right = Half(value->Argument(1), shift);
            if (!left || !right) return std::nullopt;
            if (zero(*left)) return right;
            if (zero(*right)) return left;
            if (!left->LaneOnly() || !right->LaneOnly()) return std::nullopt;
            if (op == IrOpcode::BitwiseOr32) {
                left->values = mapBinary(left->values, right->values, [](std::int64_t a, std::int64_t b) { return static_cast<std::int64_t>(U32(a) | U32(b)); });
            } else {
                left->values = mapBinary(left->values, right->values, [](std::int64_t a, std::int64_t b) { return static_cast<std::int64_t>(U32(a) ^ U32(b)); });
            }
            return left;
        }
        if (op == IrOpcode::ShiftLeftLogical32 && value->ArgumentCount() == 2 && ImmediateOperand(value->Argument(1), immediate) && immediate == 16u) {
            if (shift == 0u) return constant(0);
            return truncated(value->Argument(0), 16u);
        }
        if (op == IrOpcode::BitwiseAnd32 && value->ArgumentCount() == 2) {
            for (std::size_t side = 0; side < 2; ++side) {
                if (ImmediateOperand(value->Argument(side), immediate) && immediate == 0xffffu) {
                    if (shift != 0u) return constant(0);
                    return truncated(value->Argument(1 - side), 16u);
                }
            }
        }
        if (op == IrOpcode::BitFieldUExtract && value->ArgumentCount() == 3) {
            std::uint32_t offset = 0;
            std::uint32_t count = 0;
            if (ImmediateOperand(value->Argument(1), offset) && ImmediateOperand(value->Argument(2), count) && offset == 0u && count != 0u && count <= 16u) {
                if (shift != 0u) return constant(0);
                return truncated(value->Argument(0), count);
            }
        }
        const int idx = EvaluateIdx(value);
        if (idx == MemoNull) return std::nullopt;
        Form result = forms[static_cast<std::size_t>(idx)];
        if (result.LaneOnly()) {
            result.values = mapUnary(result.values, [shift](std::int64_t v) { return static_cast<std::int64_t>((U32(v) >> shift) & 0xffffu); });
            return result;
        }
        if (!require(result, 16u)) return std::nullopt;
        if (shift != 0u) return constant(0);
        return result;
    }

    std::optional<Form> compute(const IrValue* value) {
        if (value->HasImmediate()) return constant(static_cast<std::int32_t>(value->ImmediateU32()));
        const auto op = value->Opcode();
        std::uint32_t immediate = 0;
        switch (op) {
        case IrOpcode::GetBuiltin: {
            std::uint32_t kind = 0;
            std::uint32_t component = 0;
            if (value->ArgumentCount() != 2 || !ImmediateOperand(value->Argument(0), kind) || !ImmediateOperand(value->Argument(1), component) || component >= 3u) return std::nullopt;
            Form form = constant(0);
            switch (static_cast<StageInputKind>(kind)) {
            case StageInputKind::WorkgroupId: form.group[component] = 1; return form;
            case StageInputKind::LocalInvocationId:
                form.values = fillLocalAxis(component);
                return form;
            case StageInputKind::LocalInvocationIndex:
                if (component != 0u) return std::nullopt;
                if (lanes > 1u) {
                    const std::size_t dstOff = allocLanes();
                    std::int64_t* d = laneArena.data() + dstOff;
                    for (std::size_t lane = 0; lane < lanes; ++lane) d[lane] = static_cast<std::int64_t>(lane);
                    form.values = LaneValues{false, 0, dstOff};
                }
                return form;
            case StageInputKind::GlobalInvocationId:
                form.group[component] = threads[component];
                form.values = fillLocalAxis(component);
                return form;
            default: return std::nullopt;
            }
        }
        case IrOpcode::GetUserData: {
            if (value->ArgumentCount() != 1 || value->Argument(0)->Type() != IrType::ScalarReg) return std::nullopt;
            const auto index = value->Argument(0)->Register().index;
            if (index >= 16u) return std::nullopt;
            Form form = constant(0);
            form.uniform = index;
            return form;
        }
        case IrOpcode::IAdd32:
        case IrOpcode::ISub32: {
            if (value->ArgumentCount() != 2) return std::nullopt;
            const int leftIdx = EvaluateIdx(value->Argument(0));
            const int rightIdx = EvaluateIdx(value->Argument(1));
            if (leftIdx == MemoNull || rightIdx == MemoNull) return std::nullopt;
            const Form left = forms[static_cast<std::size_t>(leftIdx)];
            const Form right = forms[static_cast<std::size_t>(rightIdx)];
            const std::int64_t sign = op == IrOpcode::IAdd32 ? 1 : -1;
            if (right.uniform != NoRegister && (sign < 0 || left.uniform != NoRegister)) return std::nullopt;
            Form result = left;
            if (right.uniform != NoRegister) result.uniform = right.uniform;
            for (std::size_t axis = 0; axis < 3; ++axis) result.group[axis] += sign * right.group[axis];
            result.values = mapBinary(left.values, right.values, [sign](std::int64_t a, std::int64_t b) { return a + sign * b; });
            return result;
        }
        case IrOpcode::IMul32: {
            if (value->ArgumentCount() != 2) return std::nullopt;
            int leftIdx = EvaluateIdx(value->Argument(0));
            int rightIdx = EvaluateIdx(value->Argument(1));
            if (leftIdx == MemoNull || rightIdx == MemoNull) return std::nullopt;
            if (!(forms[rightIdx].LaneOnly() && allEqual(forms[rightIdx].values))) std::swap(leftIdx, rightIdx);
            const Form left = forms[static_cast<std::size_t>(leftIdx)];
            const Form right = forms[static_cast<std::size_t>(rightIdx)];
            if (!(right.LaneOnly() && allEqual(right.values)) || left.uniform != NoRegister) return std::nullopt;
            const auto factor = static_cast<std::int64_t>(static_cast<std::int32_t>(U32(frontLane(right.values))));
            if (factor < 0 || factor > 0xffff) return std::nullopt;
            Form result = left;
            for (auto& coefficient : result.group) coefficient *= factor;
            result.values = mapUnary(left.values, [factor](std::int64_t v) { return v * factor; });
            return result;
        }
        case IrOpcode::ShiftLeftLogical32: {
            if (value->ArgumentCount() != 2 || !ImmediateOperand(value->Argument(1), immediate) || immediate >= 24u) return std::nullopt;
            const int idx = EvaluateIdx(value->Argument(0));
            if (idx == MemoNull || forms[idx].uniform != NoRegister) return std::nullopt;
            Form result = forms[static_cast<std::size_t>(idx)];
            for (auto& coefficient : result.group) coefficient <<= immediate;
            const bool laneOnly = result.LaneOnly();
            const std::int64_t scale = std::int64_t{1} << immediate;
            result.values = laneOnly
                ? mapUnary(result.values, [immediate](std::int64_t v) { return static_cast<std::int64_t>(U32(v) << immediate); })
                : mapUnary(result.values, [scale](std::int64_t v) { return v * scale; });
            return result;
        }
        case IrOpcode::ShiftRightLogical32: {
            if (value->ArgumentCount() != 2 || !ImmediateOperand(value->Argument(1), immediate) || immediate >= 32u) return std::nullopt;
            const int idx = EvaluateIdx(value->Argument(0));
            if (idx == MemoNull || !forms[idx].LaneOnly()) return std::nullopt;
            Form result = forms[static_cast<std::size_t>(idx)];
            result.values = mapUnary(result.values, [immediate](std::int64_t v) { return static_cast<std::int64_t>(U32(v) >> immediate); });
            return result;
        }
        case IrOpcode::BitwiseAnd32: {
            if (value->ArgumentCount() != 2) return std::nullopt;
            for (std::size_t side = 0; side < 2; ++side) {
                if (!ImmediateOperand(value->Argument(side), immediate)) continue;
                const int otherIdx = EvaluateIdx(value->Argument(1 - side));
                if (otherIdx == MemoNull) return std::nullopt;
                Form result = forms[static_cast<std::size_t>(otherIdx)];
                if (result.LaneOnly()) {
                    result.values = mapUnary(result.values, [immediate](std::int64_t v) { return static_cast<std::int64_t>(U32(v) & immediate); });
                    return result;
                }
                if (immediate == 0xffffffffu) return result;
                if (immediate == 0u || (immediate & (immediate + 1u)) != 0u) return std::nullopt;
                return truncated(value->Argument(1 - side), static_cast<std::uint32_t>(std::popcount(immediate)));
            }
            const int leftIdx = EvaluateIdx(value->Argument(0));
            const int rightIdx = EvaluateIdx(value->Argument(1));
            if (leftIdx == MemoNull || rightIdx == MemoNull) return std::nullopt;
            const Form left = forms[static_cast<std::size_t>(leftIdx)];
            const Form right = forms[static_cast<std::size_t>(rightIdx)];
            if (!left.LaneOnly() || !right.LaneOnly()) return std::nullopt;
            Form result = left;
            result.values = mapBinary(left.values, right.values, [](std::int64_t a, std::int64_t b) { return static_cast<std::int64_t>(U32(a) & U32(b)); });
            return result;
        }
        case IrOpcode::BitwiseOr32:
        case IrOpcode::BitwiseXor32: {
            if (value->ArgumentCount() != 2) return std::nullopt;
            int leftIdx = EvaluateIdx(value->Argument(0));
            int rightIdx = EvaluateIdx(value->Argument(1));
            if (leftIdx == MemoNull || rightIdx == MemoNull) return std::nullopt;
            if (forms[leftIdx].LaneOnly() && forms[rightIdx].LaneOnly()) {
                const Form left = forms[static_cast<std::size_t>(leftIdx)];
                const Form right = forms[static_cast<std::size_t>(rightIdx)];
                Form result = left;
                result.values = op == IrOpcode::BitwiseOr32
                    ? mapBinary(left.values, right.values, [](std::int64_t a, std::int64_t b) { return static_cast<std::int64_t>(U32(a) | U32(b)); })
                    : mapBinary(left.values, right.values, [](std::int64_t a, std::int64_t b) { return static_cast<std::int64_t>(U32(a) ^ U32(b)); });
                return result;
            }
            if (forms[leftIdx].LaneOnly()) std::swap(leftIdx, rightIdx);
            const Form left = forms[static_cast<std::size_t>(leftIdx)];
            const Form right = forms[static_cast<std::size_t>(rightIdx)];
            if (!right.LaneOnly() || left.uniform != NoRegister) return std::nullopt;
            int zeros = 32;
            for (const auto coefficient : left.group) {
                if (coefficient != 0) zeros = std::min(zeros, std::countr_zero(static_cast<std::uint64_t>(coefficient < 0 ? -coefficient : coefficient)));
            }
            if (left.values.uniform) {
                if (left.values.scalar < 0) return std::nullopt;
                if (U32(left.values.scalar) != 0u) zeros = std::min(zeros, std::countr_zero(U32(left.values.scalar)));
            } else {
                const std::int64_t* lp = laneArena.data() + left.values.offset;
                for (std::size_t i = 0; i < lanes; ++i) {
                    const auto lane = lp[i];
                    if (lane < 0) return std::nullopt;
                    if (U32(lane) != 0u) zeros = std::min(zeros, std::countr_zero(U32(lane)));
                }
            }
            if (right.values.uniform) {
                if (zeros < 32 && U32(right.values.scalar) >= (1u << zeros)) return std::nullopt;
            } else {
                const std::int64_t* rp = laneArena.data() + right.values.offset;
                for (std::size_t i = 0; i < lanes; ++i) {
                    if (zeros < 32 && U32(rp[i]) >= (1u << zeros)) return std::nullopt;
                }
            }
            Form result = left;
            result.values = mapBinary(left.values, right.values, [](std::int64_t a, std::int64_t b) { return a + static_cast<std::int64_t>(U32(b)); });
            return result;
        }
        case IrOpcode::BitFieldUExtract: {
            std::uint32_t offset = 0;
            std::uint32_t count = 0;
            if (value->ArgumentCount() != 3 || !ImmediateOperand(value->Argument(1), offset) || !ImmediateOperand(value->Argument(2), count) || offset >= 32u || count == 0u || offset + count > 32u) return std::nullopt;
            const int idx = EvaluateIdx(value->Argument(0));
            if (idx == MemoNull) return std::nullopt;
            Form result = forms[static_cast<std::size_t>(idx)];
            if (result.LaneOnly()) {
                const auto mask = count >= 32u ? 0xffffffffu : (1u << count) - 1u;
                result.values = mapUnary(result.values, [offset, mask](std::int64_t v) { return static_cast<std::int64_t>((U32(v) >> offset) & mask); });
                return result;
            }
            if (offset != 0u) return std::nullopt;
            return truncated(value->Argument(0), count);
        }
        default: return std::nullopt;
        }
    }

    bool less32(const IrValue* left, const IrValue* right, Atoms& atoms) {
        const auto* small = left->Resolve();
        const auto* large = right->Resolve();
        std::uint32_t kind = 0;
        std::uint32_t component = 0;
        std::uint32_t limitKind = 0;
        std::uint32_t limitComponent = 0;
        if (small->Opcode() == IrOpcode::GetBuiltin && large->Opcode() == IrOpcode::GetBuiltin && small->ArgumentCount() == 2 && large->ArgumentCount() == 2
            && ImmediateOperand(small->Argument(0), kind) && ImmediateOperand(small->Argument(1), component) && ImmediateOperand(large->Argument(0), limitKind) && ImmediateOperand(large->Argument(1), limitComponent)
            && static_cast<StageInputKind>(kind) == StageInputKind::GlobalInvocationId && static_cast<StageInputKind>(limitKind) == StageInputKind::DispatchThreadLimit && component == limitComponent && component < 3u) {
            atoms.fullGroups |= 1u << component;
            return true;
        }
        const int valIdx = EvaluateIdx(small);
        const int bndIdx = EvaluateIdx(large);
        if (valIdx == MemoNull || bndIdx == MemoNull) return false;
        const Form& value = forms[static_cast<std::size_t>(valIdx)];
        const Form& bound = forms[static_cast<std::size_t>(bndIdx)];
        if (value.LaneOnly() && bound.LaneOnly()) {
            if (value.values.uniform && bound.values.uniform) {
                if (!(U32(value.values.scalar) < U32(bound.values.scalar))) {
                    atoms.MaterializeActive(lanes);
                    std::fill(atoms.active.begin(), atoms.active.end(), std::uint8_t{0});
                }
                return true;
            }
            atoms.MaterializeActive(lanes);
            std::uint8_t* dst = atoms.active.data();
            if (value.values.uniform) {
                const std::uint32_t sv = U32(value.values.scalar);
                const std::int64_t* bp = laneArena.data() + bound.values.offset;
                for (std::size_t lane = 0; lane < lanes; ++lane) {
                    if (!(sv < U32(bp[lane]))) dst[lane] = 0u;
                }
            } else if (bound.values.uniform) {
                const std::int64_t* vp = laneArena.data() + value.values.offset;
                const std::uint32_t sb = U32(bound.values.scalar);
                for (std::size_t lane = 0; lane < lanes; ++lane) {
                    if (!(U32(vp[lane]) < sb)) dst[lane] = 0u;
                }
            } else {
                const std::int64_t* vp = laneArena.data() + value.values.offset;
                const std::int64_t* bp = laneArena.data() + bound.values.offset;
                for (std::size_t lane = 0; lane < lanes; ++lane) {
                    if (!(U32(vp[lane]) < U32(bp[lane]))) dst[lane] = 0u;
                }
            }
            return true;
        }
        const auto axis = value.GroupAxis();
        if (!axis.has_value() || value.uniform != NoRegister || bound.HasGroup() || !allEqual(bound.values)) return false;
        Bound entry{*axis, value.group[*axis], value.values};
        const auto front = frontLane(bound.values);
        if (bound.uniform != NoRegister) {
            if (U32(front) != 0u) return false;
            entry.reg = bound.uniform;
        } else {
            entry.immediate = U32(front);
            if (entry.immediate == 0u) return false;
        }
        atoms.bounds.push_back(entry);
        return true;
    }

    template <typename Cmp>
    BoolMask evalCompareMask(const LaneValues& left, const LaneValues& right, Cmp&& cmp) {
        if (left.uniform && right.uniform) {
            return BoolMask{true, cmp(U32(left.scalar), U32(right.scalar)), 0u};
        }
        const std::size_t dstOff = allocBools();
        std::uint8_t* dst = boolArena.data() + dstOff;
        if (left.uniform) {
            const std::uint32_t sv = U32(left.scalar);
            const std::int64_t* rp = laneArena.data() + right.offset;
            for (std::size_t i = 0; i < lanes; ++i) dst[i] = cmp(sv, U32(rp[i])) ? 1u : 0u;
        } else if (right.uniform) {
            const std::int64_t* lp = laneArena.data() + left.offset;
            const std::uint32_t sv = U32(right.scalar);
            for (std::size_t i = 0; i < lanes; ++i) dst[i] = cmp(U32(lp[i]), sv) ? 1u : 0u;
        } else {
            const std::int64_t* lp = laneArena.data() + left.offset;
            const std::int64_t* rp = laneArena.data() + right.offset;
            for (std::size_t i = 0; i < lanes; ++i) dst[i] = cmp(U32(lp[i]), U32(rp[i])) ? 1u : 0u;
        }
        return BoolMask{false, false, dstOff};
    }

    std::optional<BoolMask> localBool(const IrValue* value) {
        value = value->Resolve();
        if (value->HasImmediate()) return BoolMask{true, value->ImmediateBool(), 0u};
        const auto id = value->Id();
        int slot = MemoUnset;
        if (id < DenseIdLimit) {
            if (id < boolMemoDense.size()) slot = boolMemoDense[id];
        } else if (const auto found = boolMemoOverflow.find(id); found != boolMemoOverflow.end()) {
            slot = found->second;
        }
        if (slot != MemoUnset) {
            if (slot == MemoNull) return std::nullopt;
            return boolMasks[static_cast<std::size_t>(slot)];
        }
        auto computed = computeLocalBool(value);
        int nextSlot = MemoNull;
        if (computed) {
            nextSlot = static_cast<int>(boolMasks.size());
            boolMasks.push_back(*computed);
        }
        if (id < DenseIdLimit) {
            if (id >= boolMemoDense.size()) boolMemoDense.resize(static_cast<std::size_t>(id) + 1u, MemoUnset);
            if (boolMemoDense[id] == MemoUnset) boolMemoTouched.push_back(id);
            boolMemoDense[id] = nextSlot;
        } else {
            boolMemoOverflow.emplace(id, nextSlot);
        }
        return computed;
    }

    std::optional<BoolMask> computeLocalBool(const IrValue* value) {
        const auto op = value->Opcode();
        if ((op == IrOpcode::LogicalAnd || op == IrOpcode::LogicalOr) && value->ArgumentCount() == 2) {
            const auto left = localBool(value->Argument(0));
            const auto right = localBool(value->Argument(1));
            if (!left || !right) return std::nullopt;
            return op == IrOpcode::LogicalAnd
                ? mapBoolBinary(*left, *right, [](bool a, bool b) { return a && b; })
                : mapBoolBinary(*left, *right, [](bool a, bool b) { return a || b; });
        }
        if (op == IrOpcode::LogicalNot && value->ArgumentCount() == 1) {
            const auto inner = localBool(value->Argument(0));
            if (!inner) return std::nullopt;
            if (inner->uniform) return BoolMask{true, !inner->scalar, 0u};
            const std::size_t dstOff = allocBools();
            const std::uint8_t* src = boolArena.data() + inner->offset;
            std::uint8_t* dst = boolArena.data() + dstOff;
            for (std::size_t i = 0; i < lanes; ++i) dst[i] = src[i] == 0u ? 1u : 0u;
            return BoolMask{false, false, dstOff};
        }
        const bool compare = op == IrOpcode::ULessThan32 || op == IrOpcode::UGreaterThan32 || op == IrOpcode::ULessThanEqual32 || op == IrOpcode::UGreaterThanEqual32 || op == IrOpcode::IEqual32 || op == IrOpcode::INotEqual32;
        if (!compare || value->ArgumentCount() != 2) return std::nullopt;
        const int leftIdx = EvaluateIdx(value->Argument(0));
        const int rightIdx = EvaluateIdx(value->Argument(1));
        if (leftIdx == MemoNull || rightIdx == MemoNull) return std::nullopt;
        const Form& left = forms[static_cast<std::size_t>(leftIdx)];
        const Form& right = forms[static_cast<std::size_t>(rightIdx)];
        if (!left.LaneOnly() || !right.LaneOnly()) return std::nullopt;
        switch (op) {
        case IrOpcode::ULessThan32: return evalCompareMask(left.values, right.values, [](std::uint32_t a, std::uint32_t b) { return a < b; });
        case IrOpcode::UGreaterThan32: return evalCompareMask(left.values, right.values, [](std::uint32_t a, std::uint32_t b) { return a > b; });
        case IrOpcode::ULessThanEqual32: return evalCompareMask(left.values, right.values, [](std::uint32_t a, std::uint32_t b) { return a <= b; });
        case IrOpcode::UGreaterThanEqual32: return evalCompareMask(left.values, right.values, [](std::uint32_t a, std::uint32_t b) { return a >= b; });
        case IrOpcode::IEqual32: return evalCompareMask(left.values, right.values, [](std::uint32_t a, std::uint32_t b) { return a == b; });
        default: return evalCompareMask(left.values, right.values, [](std::uint32_t a, std::uint32_t b) { return a != b; });
        }
    }
};

void CollectConjuncts(const IrValue* predicate, std::vector<const IrValue*>& result, std::vector<const IrValue*>& pending) {
    result.clear();
    pending.clear();
    pending.push_back(predicate->Resolve());
    while (!pending.empty()) {
        const auto* value = pending.back();
        pending.pop_back();
        result.push_back(value);
        if (value->Opcode() == IrOpcode::LogicalAnd && value->ArgumentCount() == 2) {
            pending.push_back(value->Argument(0)->Resolve());
            pending.push_back(value->Argument(1)->Resolve());
        }
    }
}

const IrValue* TerminatorCondition(const IrBlock& block) {
    const auto& instructions = block.Instructions();
    for (auto it = instructions.rbegin(); it != instructions.rend(); ++it) {
        if ((*it)->Opcode() == IrOpcode::Reference && (*it)->ArgumentCount() == 1) return (*it)->Argument(0)->Resolve();
    }
    return nullptr;
}

struct BlockGraph {
    std::uint32_t orderCount = 0u;
    std::vector<const IrBlock*> nodes;
    std::vector<std::uint32_t> blockToNodeDense;
    std::unordered_map<std::uint32_t, std::uint32_t> blockToNodeOverflow;
    std::vector<std::uint32_t> harmlessTarget;
    std::vector<const IrValue*> harmlessMask;
    bool reachabilityReady = false;
    bool disallowReachability = false;
    std::vector<std::uint8_t> dfsState;
    std::vector<std::pair<std::uint32_t, std::size_t>> stack;
    std::vector<const IrValue*> conjuncts;
    std::vector<const IrValue*> conjunctPending;

    void InitNodes(const IrProgram& program) {
        const auto& order = program.BlockOrder();
        orderCount = static_cast<std::uint32_t>(order.size());
        nodes.assign(order.begin(), order.end());
        std::uint32_t maxDenseId = 0u;
        bool hasDense = false;
        for (const IrBlock* block : order) {
            if (block != nullptr && block->Id() < DenseIdLimit) {
                hasDense = true;
                if (block->Id() > maxDenseId) maxDenseId = block->Id();
            }
        }
        blockToNodeDense.assign(hasDense ? static_cast<std::size_t>(maxDenseId) + 1u : 0u, InvalidIndex);
        for (std::uint32_t pos = 0; pos < orderCount; ++pos) {
            const IrBlock* block = order[pos];
            if (block == nullptr) continue;
            const auto bid = block->Id();
            if (bid < blockToNodeDense.size()) blockToNodeDense[bid] = pos;
            else blockToNodeOverflow[bid] = pos;
        }
    }

    void EnsureReachability(const IrProgram& program) {
        if (reachabilityReady) return;
        reachabilityReady = true;
        const auto& order = program.BlockOrder();
        const auto& infos = program.Metadata().blockInfo;
        if (order.size() != infos.size()) {
            disallowReachability = true;
            return;
        }
        std::vector<std::uint32_t> idToPosDense;
        std::unordered_map<std::uint32_t, std::uint32_t> idToPosOverflow;
        std::uint32_t maxInfoId = 0u;
        bool hasDenseInfo = false;
        for (std::uint32_t pos = 0; pos < orderCount; ++pos) {
            if (order[pos] == nullptr) {
                disallowReachability = true;
                return;
            }
            const auto& term = infos[pos].terminator;
            if (term.loopHeader || term.kind == TerminatorKind::IndirectBranch || term.kind == TerminatorKind::Unsupported) {
                disallowReachability = true;
                return;
            }
            if (infos[pos].id < DenseIdLimit) {
                hasDenseInfo = true;
                if (infos[pos].id > maxInfoId) maxInfoId = infos[pos].id;
            }
        }
        idToPosDense.assign(hasDenseInfo ? static_cast<std::size_t>(maxInfoId) + 1u : 0u, InvalidIndex);
        for (std::uint32_t pos = 0; pos < orderCount; ++pos) {
            const auto iid = infos[pos].id;
            if (iid < idToPosDense.size()) idToPosDense[iid] = pos;
            else idToPosOverflow[iid] = pos;
        }
        harmlessTarget.assign(orderCount, InvalidIndex);
        harmlessMask.assign(orderCount, nullptr);
        for (std::uint32_t pos = 0; pos < orderCount; ++pos) {
            const auto& term = infos[pos].terminator;
            if (term.kind != TerminatorKind::ConditionalBranch) continue;
            if (term.condition != BranchCondition::ExecZero && term.condition != BranchCondition::VccZero) continue;
            const auto tid = term.trueBlock;
            std::uint32_t targetIdx = InvalidIndex;
            if (tid < idToPosDense.size()) targetIdx = idToPosDense[tid];
            else if (const auto found = idToPosOverflow.find(tid); found != idToPosOverflow.end()) targetIdx = found->second;
            if (targetIdx == InvalidIndex) continue;
            const auto* condition = TerminatorCondition(*order[pos]);
            if (condition == nullptr || condition->Opcode() != IrOpcode::LogicalNot || condition->ArgumentCount() != 1) continue;
            harmlessTarget[pos] = targetIdx;
            harmlessMask[pos] = condition->Argument(0)->Resolve();
        }
    }

    std::uint32_t EnsureNode(const IrBlock* block) {
        const auto bid = block->Id();
        if (bid < blockToNodeDense.size()) {
            const auto existing = blockToNodeDense[bid];
            if (existing != InvalidIndex) return existing;
            const auto next = static_cast<std::uint32_t>(nodes.size());
            nodes.push_back(block);
            blockToNodeDense[bid] = next;
            return next;
        }
        const auto [it, inserted] = blockToNodeOverflow.try_emplace(bid, static_cast<std::uint32_t>(nodes.size()));
        if (inserted) nodes.push_back(block);
        return it->second;
    }

    bool AnyCycle() {
        dfsState.assign(nodes.size(), 0u);
        stack.clear();
        stack.emplace_back(0u, 0u);
        dfsState[0] = 1u;
        while (!stack.empty()) {
            auto& [blockIdx, next] = stack.back();
            const auto& successors = nodes[blockIdx]->Successors();
            if (next >= successors.size()) {
                dfsState[blockIdx] = 2u;
                stack.pop_back();
                continue;
            }
            const std::uint32_t succIdx = EnsureNode(successors[next++]);
            if (succIdx >= dfsState.size()) dfsState.resize(nodes.size(), 0u);
            const auto seen = dfsState[succIdx];
            if (seen == 1u) return true;
            if (seen == 0u) {
                dfsState[succIdx] = 1u;
                stack.emplace_back(succIdx, 0u);
            }
        }
        return false;
    }

    bool ReachedOnce(const IrProgram& program, std::uint32_t storeIdx, const IrValue* predicate) {
        EnsureReachability(program);
        if (disallowReachability) return false;
        CollectConjuncts(predicate, conjuncts, conjunctPending);
        dfsState.assign(nodes.size(), 0u);
        stack.clear();
        bool cyclic = false;
        bool escapes = false;
        stack.emplace_back(0u, 0u);
        dfsState[0] = 1u;
        while (!stack.empty() && !cyclic) {
            auto& [blockIdx, next] = stack.back();
            const auto& successors = nodes[blockIdx]->Successors();
            if (next == 0u && successors.empty() && blockIdx != storeIdx) escapes = true;
            if (next >= successors.size()) {
                dfsState[blockIdx] = 2u;
                stack.pop_back();
                continue;
            }
            const std::uint32_t succIdx = EnsureNode(successors[next++]);
            if (succIdx >= dfsState.size()) dfsState.resize(nodes.size(), 0u);
            if (blockIdx == storeIdx) continue;
            if (blockIdx < orderCount && harmlessTarget[blockIdx] == succIdx) {
                const auto* mask = harmlessMask[blockIdx];
                if (std::find(conjuncts.begin(), conjuncts.end(), mask) != conjuncts.end()) continue;
            }
            const auto seen = dfsState[succIdx];
            if (seen == 1u) cyclic = true;
            else if (seen == 0u) {
                dfsState[succIdx] = 1u;
                stack.emplace_back(succIdx, 0u);
            }
        }
        return !cyclic && !escapes && dfsState[storeIdx] != 0u;
    }
};

struct Store {
    std::array<Form, 2> coordinate;
    Atoms atoms;
};

struct CandidateWrite {
    std::uint32_t blockIdx = 0u;
    const IrValue* inst = nullptr;
};

bool IsCandidateImage(const ShaderInfo& info, std::uint32_t image) {
    const auto& resource = info.images[image];
    if (resource.resourceClass != ImageResourceClass::Storage || !resource.written || resource.read || resource.atomic || resource.table != NoTable || resource.optionalDescriptor || resource.byElements != 0u || resource.packed || resource.r128 || resource.dimension != RdnaImageDimension::Dim2D || resource.mipMode != ImageMipMode::None) {
        return false;
    }
    for (std::uint32_t other = 0; other < info.images.size(); ++other) {
        if (other == image || info.images[other].source != resource.source) continue;
        const auto& alias = info.images[other];
        if (alias.dimensionQueryOnly) continue;
        if (alias.resourceClass != ImageResourceClass::Storage || alias.read || alias.atomic) return false;
    }
    return true;
}

bool CheckBoundAxis(const Prover& prover, const Store& store, const Bound& bound, std::size_t index) {
    if (bound.values.uniform && store.coordinate[index].values.uniform) {
        const auto bVal = bound.values.scalar;
        const auto cVal = store.coordinate[index].values.scalar;
        if (bVal < 0 || cVal < 0 || cVal >= (std::int64_t{1} << 30) || bVal > cVal) {
            if (store.atoms.allActive || std::any_of(store.atoms.active.begin(), store.atoms.active.end(), [](std::uint8_t a) { return a != 0u; })) {
                return false;
            }
        }
        return true;
    }
    const std::size_t lanes = prover.Lanes();
    const bool allActive = store.atoms.allActive;
    const std::uint8_t* active = allActive ? nullptr : store.atoms.active.data();
    const auto checkLoop = [&](auto getB, auto getC) {
        if (allActive) {
            for (std::size_t lane = 0; lane < lanes; ++lane) {
                const auto bVal = getB(lane);
                const auto cVal = getC(lane);
                if (bVal < 0 || cVal < 0 || cVal >= (std::int64_t{1} << 30) || bVal > cVal) return false;
            }
            return true;
        }
        for (std::size_t lane = 0; lane < lanes; ++lane) {
            if (active[lane] == 0u) continue;
            const auto bVal = getB(lane);
            const auto cVal = getC(lane);
            if (bVal < 0 || cVal < 0 || cVal >= (std::int64_t{1} << 30) || bVal > cVal) return false;
        }
        return true;
    };
    if (bound.values.uniform) {
        const auto bScalar = bound.values.scalar;
        const auto* cp = prover.LanePtr(store.coordinate[index].values.offset);
        return checkLoop([bScalar](std::size_t) { return bScalar; }, [cp](std::size_t lane) { return cp[lane]; });
    }
    if (store.coordinate[index].values.uniform) {
        const auto* bp = prover.LanePtr(bound.values.offset);
        const auto cScalar = store.coordinate[index].values.scalar;
        return checkLoop([bp](std::size_t lane) { return bp[lane]; }, [cScalar](std::size_t) { return cScalar; });
    }
    const auto* bp = prover.LanePtr(bound.values.offset);
    const auto* cp = prover.LanePtr(store.coordinate[index].values.offset);
    return checkLoop([bp](std::size_t lane) { return bp[lane]; }, [cp](std::size_t lane) { return cp[lane]; });
}

std::optional<ImageOverwrite> ProveImage(const IrProgram& program, BlockGraph& graph, Prover& prover,
                                         const std::vector<CandidateWrite>& writes,
                                         const std::array<std::uint32_t, 3>& threads) {
    if (writes.empty()) return std::nullopt;
    prover.Reset(threads);
    if (prover.Lanes() == 0u || prover.Lanes() > MaxLanes) return std::nullopt;
    const auto& memoryInfo = program.Resources().memoryInfo;
    std::vector<Store> stores;
    stores.reserve(writes.size());
    for (const auto& candidate : writes) {
        const auto* inst = candidate.inst;
        const auto flags = inst->Flags<MemoryFlags>();
        const auto& memory = memoryInfo[flags.index];
        if (memory.imageDimension != RdnaImageDimension::Dim2D || memory.imageHasMip || memory.imageByElements != 0u || memory.imagePacked || memory.imageR128 || inst->ArgumentCount() != 4) return std::nullopt;
        const auto* address = inst->Argument(1)->Resolve();
        if (address->Opcode() != IrOpcode::MakeImageAddress) return std::nullopt;
        Store store;
        for (std::uint32_t component = 0; component < 2; ++component) {
            const auto layout = GetRdnaImageAddressComponentLayout(memory.imageSampleFlags, component);
            const auto operand = layout.bitOffset / 32u;
            if (operand >= address->ArgumentCount()) return std::nullopt;
            std::optional<Form> form;
            if (layout.bitWidth == 16u) {
                form = prover.Half(address->Argument(operand), layout.bitOffset & 31u);
            } else if (layout.bitWidth == 32u && (layout.bitOffset & 31u) == 0u) {
                const int idx = prover.EvaluateIdx(address->Argument(operand));
                if (idx != MemoNull) form = prover.GetForm(idx);
            }
            if (!form) return std::nullopt;
            store.coordinate[component] = *form;
        }
        const std::size_t boolMark = prover.BoolMark();
        const bool collected = prover.Collect(inst->Argument(3), store.atoms);
        prover.ReleaseBools(boolMark);
        if (!collected) return std::nullopt;
        if (!graph.ReachedOnce(program, candidate.blockIdx, inst->Argument(3))) return std::nullopt;
        stores.push_back(std::move(store));
    }
    ImageOverwrite proof;
    const auto& first = stores.front();
    for (std::size_t index = 0; index < 2; ++index) {
        const auto axis = first.coordinate[index].GroupAxis();
        if (!axis.has_value() || first.coordinate[index].group[*axis] <= 0 || first.coordinate[index].group[*axis] > 4096) return std::nullopt;
        proof.axes[index].groupAxis = *axis;
        proof.axes[index].tile = static_cast<std::uint32_t>(first.coordinate[index].group[*axis]);
        proof.axes[index].offsetRegister = first.coordinate[index].uniform;
    }
    if (proof.axes[0].groupAxis == proof.axes[1].groupAxis) return std::nullopt;
    const auto tileX = proof.axes[0].tile;
    const auto tileY = proof.axes[1].tile;
    const std::size_t tileCells = std::size_t{tileX} * tileY;
    if (tileCells > MaxTileCells) return std::nullopt;
    prover.covered.assign(tileCells, 0u);
    std::uint8_t* covered = prover.covered.data();
    bool boundsSet = false;
    for (const auto& store : stores) {
        for (std::size_t index = 0; index < 2; ++index) {
            const auto& coordinate = store.coordinate[index];
            if (coordinate.group != first.coordinate[index].group || coordinate.uniform != first.coordinate[index].uniform) return std::nullopt;
        }
        proof.fullGroups |= store.atoms.fullGroups;
        std::array<std::uint32_t, 2> reg{NoRegister, NoRegister};
        std::array<std::uint32_t, 2> immediate{0u, 0u};
        for (const auto& bound : store.atoms.bounds) {
            std::size_t index = 2;
            for (std::size_t candidate = 0; candidate < 2; ++candidate) {
                if (proof.axes[candidate].groupAxis == bound.axis) index = candidate;
            }
            if (index == 2 || bound.scale != static_cast<std::int64_t>(proof.axes[index].tile)) return std::nullopt;
            if (!CheckBoundAxis(prover, store, bound, index)) return std::nullopt;
            if (bound.reg != NoRegister) {
                if (reg[index] != NoRegister && reg[index] != bound.reg) return std::nullopt;
                reg[index] = bound.reg;
            } else {
                immediate[index] = immediate[index] == 0u ? bound.immediate : std::min(immediate[index], bound.immediate);
            }
        }
        for (std::size_t index = 0; index < 2; ++index) {
            if (!boundsSet) {
                proof.axes[index].boundRegister = reg[index];
                proof.axes[index].boundImmediate = immediate[index];
            } else if (proof.axes[index].boundRegister != reg[index] || proof.axes[index].boundImmediate != immediate[index]) {
                return std::nullopt;
            }
        }
        boundsSet = true;
        const auto recordCoords = [&](auto getX, auto getY) {
            const std::size_t lanes = prover.Lanes();
            if (store.atoms.allActive) {
                for (std::size_t lane = 0; lane < lanes; ++lane) {
                    const auto x = getX(lane);
                    const auto y = getY(lane);
                    if (x < 0 || y < 0 || x >= (std::int64_t{1} << 30) || y >= (std::int64_t{1} << 30)) return false;
                    proof.axes[0].maxLane = std::max(proof.axes[0].maxLane, static_cast<std::uint32_t>(x));
                    proof.axes[1].maxLane = std::max(proof.axes[1].maxLane, static_cast<std::uint32_t>(y));
                    if (x < tileX && y < tileY) covered[static_cast<std::size_t>(y) * tileX + static_cast<std::size_t>(x)] = 1u;
                }
                return true;
            }
            const std::uint8_t* active = store.atoms.active.data();
            for (std::size_t lane = 0; lane < lanes; ++lane) {
                if (active[lane] == 0u) continue;
                const auto x = getX(lane);
                const auto y = getY(lane);
                if (x < 0 || y < 0 || x >= (std::int64_t{1} << 30) || y >= (std::int64_t{1} << 30)) return false;
                proof.axes[0].maxLane = std::max(proof.axes[0].maxLane, static_cast<std::uint32_t>(x));
                proof.axes[1].maxLane = std::max(proof.axes[1].maxLane, static_cast<std::uint32_t>(y));
                if (x < tileX && y < tileY) covered[static_cast<std::size_t>(y) * tileX + static_cast<std::size_t>(x)] = 1u;
            }
            return true;
        };
        const auto& xv = store.coordinate[0].values;
        const auto& yv = store.coordinate[1].values;
        bool ok = false;
        if (xv.uniform && yv.uniform) {
            const auto sx = xv.scalar;
            const auto sy = yv.scalar;
            if (!store.atoms.allActive && std::none_of(store.atoms.active.begin(), store.atoms.active.end(), [](std::uint8_t a) { return a != 0u; })) {
                ok = true;
            } else if (sx >= 0 && sy >= 0 && sx < (std::int64_t{1} << 30) && sy < (std::int64_t{1} << 30)) {
                proof.axes[0].maxLane = std::max(proof.axes[0].maxLane, static_cast<std::uint32_t>(sx));
                proof.axes[1].maxLane = std::max(proof.axes[1].maxLane, static_cast<std::uint32_t>(sy));
                if (sx < tileX && sy < tileY) covered[static_cast<std::size_t>(sy) * tileX + static_cast<std::size_t>(sx)] = 1u;
                ok = true;
            }
        } else if (xv.uniform) {
            const auto sx = xv.scalar;
            const auto* yp = prover.LanePtr(yv.offset);
            ok = recordCoords([sx](std::size_t) { return sx; }, [yp](std::size_t lane) { return yp[lane]; });
        } else if (yv.uniform) {
            const auto* xp = prover.LanePtr(xv.offset);
            const auto sy = yv.scalar;
            ok = recordCoords([xp](std::size_t lane) { return xp[lane]; }, [sy](std::size_t) { return sy; });
        } else {
            const auto* xp = prover.LanePtr(xv.offset);
            const auto* yp = prover.LanePtr(yv.offset);
            ok = recordCoords([xp](std::size_t lane) { return xp[lane]; }, [yp](std::size_t lane) { return yp[lane]; });
        }
        if (!ok) return std::nullopt;
    }
    if (std::find(covered, covered + tileCells, std::uint8_t{0}) != covered + tileCells) return std::nullopt;
    if (prover.ranges.size() > proof.ranges.size()) return std::nullopt;
    std::copy(prover.ranges.begin(), prover.ranges.end(), proof.ranges.begin());
    proof.proved = true;
    return proof;
}

}

void ProveImageOverwrites(IrProgram& program, const std::array<std::uint32_t, 3>& threads) {
    auto& info = program.Resources().info;
    for (auto& image : info.images) image.overwrite = {};
    if (info.usesDma || program.BlockOrder().empty() || program.BlockOrder().front() == nullptr) return;

    const auto imageCount = static_cast<std::uint32_t>(info.images.size());
    std::vector<std::uint32_t> candidateIndex(imageCount, InvalidIndex);
    std::vector<std::uint32_t> candidates;
    for (std::uint32_t image = 0; image < imageCount; ++image) {
        if (!IsCandidateImage(info, image)) continue;
        candidateIndex[image] = static_cast<std::uint32_t>(candidates.size());
        candidates.push_back(image);
    }
    if (candidates.empty()) return;

    BlockGraph graph;
    graph.InitNodes(program);
    if (graph.AnyCycle()) return;

    const auto& memoryInfo = program.Resources().memoryInfo;
    std::vector<std::vector<CandidateWrite>> writesByCandidate(candidates.size());
    const auto& order = program.BlockOrder();
    for (std::uint32_t blockIdx = 0; blockIdx < order.size(); ++blockIdx) {
        for (const auto* inst : order[blockIdx]->Instructions()) {
            if (inst->Opcode() != IrOpcode::ImageWrite) continue;
            const auto flags = inst->Flags<MemoryFlags>();
            if (flags.index >= memoryInfo.size()) return;
            const auto& memory = memoryInfo[flags.index];
            if (memory.kind != ResourceKind::Image || memory.planningOnly) continue;
            if (memory.resource >= imageCount) continue;
            const auto cIdx = candidateIndex[memory.resource];
            if (cIdx != InvalidIndex) writesByCandidate[cIdx].push_back({blockIdx, inst});
        }
    }

    Prover prover;
    for (std::size_t cIdx = 0; cIdx < candidates.size(); ++cIdx) {
        if (const auto proof = ProveImage(program, graph, prover, writesByCandidate[cIdx], threads)) {
            info.images[candidates[cIdx]].overwrite = *proof;
        }
    }
}

}
