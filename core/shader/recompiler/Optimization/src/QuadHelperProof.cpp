#include "Optimization/QuadHelperProof.hpp"
#include "RdnaDecoder/RdnaInstruction.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ShaderRecompiler {
namespace {

constexpr std::size_t StepLimit = 1u << 21u;
constexpr std::size_t PathLimit = 1u << 14u;
constexpr std::uint32_t DenseIdLimit = 8192u;
constexpr int Absent = -1;
constexpr int Console = 0;
constexpr int Lowered = 1;
constexpr std::uint32_t InvalidBlockIndex = std::numeric_limits<std::uint32_t>::max();

struct Refusal {
    std::string text;
};

std::string Describe(const IrValue* value) {
    char text[128];
    std::snprintf(text, sizeof(text), "%%%u (%s) in block $%u", value->Id(), std::string(IrOpcodeName(value->Opcode())).c_str(), value->Parent() == nullptr ? 0u : value->Parent()->Id());
    return text;
}

bool NoOp(IrOpcode opcode) {
    switch (opcode) {
    case IrOpcode::Reference:
    case IrOpcode::ReferenceU32:
    case IrOpcode::Waitcnt:
    case IrOpcode::InstPrefetch:
    case IrOpcode::ControlNop:
    case IrOpcode::Branch:
    case IrOpcode::BranchConditional:
    case IrOpcode::Loop:
    case IrOpcode::LoopMerge:
        return true;
    default:
        return false;
    }
}

bool IsSelect(IrOpcode opcode) {
    return opcode == IrOpcode::SelectU32 || opcode == IrOpcode::SelectU1 || opcode == IrOpcode::SelectF32 || opcode == IrOpcode::Select;
}

bool CrossLane(const IrProgram& program, const IrValue& inst) {
    switch (inst.Opcode()) {
    case IrOpcode::ReadFirstLane:
    case IrOpcode::ReadLane:
    case IrOpcode::WriteLane:
    case IrOpcode::Ballot:
    case IrOpcode::DppMoveU32:
    case IrOpcode::DppUpdateU32:
    case IrOpcode::SwizzleU32:
    case IrOpcode::PermuteU32:
    case IrOpcode::BpermuteU32:
    case IrOpcode::Permlane16U32:
    case IrOpcode::ImageQueryLod:
    case IrOpcode::ImageSampleImplicitLod:
    case IrOpcode::FPInterpolateF32:
    case IrOpcode::FPInterpolateF16:
    case IrOpcode::InterpolateHostP1:
    case IrOpcode::InterpolateHostP2:
    case IrOpcode::GetInterpolationParameter:
    case IrOpcode::GetInterpolationParameterF16:
    case IrOpcode::DataAppend:
    case IrOpcode::DataConsume:
    case IrOpcode::DataOrderedCount:
    case IrOpcode::DataOrderedSwap:
        return true;
    case IrOpcode::ImageSampleRaw:
    case IrOpcode::ImageGatherRaw: {
        const auto index = inst.Flags<MemoryFlags>().index;
        if (index >= program.Resources().memoryInfo.size()) return true;
        return (program.Resources().memoryInfo[index].imageSampleFlags & (RdnaImageSampleFlagDerivative | RdnaImageSampleFlagLod | RdnaImageSampleFlagLevelZero)) == 0u;
    }
    default:
        return false;
    }
}

bool PureUncached(IrOpcode opcode) {
    if (IrOpcodeHasSideEffects(opcode)) return false;
    if (BufferAccessOf(opcode) != BufferAccess::None || SharedAccessOf(opcode) != SharedAccess::None) return false;
    if (AddressOpcodeInfoOf(opcode).access != AddressAccess::None || ImageOpcodeInfoOf(opcode).access != ImageAccess::None) return false;
    switch (opcode) {
    case IrOpcode::GetUserData:
    case IrOpcode::GetBuiltin:
    case IrOpcode::GetBufferResource:
    case IrOpcode::GetImageResource:
    case IrOpcode::GetSamplerResource:
    case IrOpcode::GetAddressResource:
    case IrOpcode::GetShaderBase:
    case IrOpcode::TessellationBase:
    case IrOpcode::LaneId:
    case IrOpcode::MakeImageAddress:
        return true;
    case IrOpcode::Phi:
    case IrOpcode::Identity:
    case IrOpcode::Void:
    case IrOpcode::ShaderClock:
    case IrOpcode::RealtimeClock:
        return false;
    default:
        break;
    }
    const std::string_view name = IrOpcodeName(opcode);
    for (const std::string_view prefix : {"Get", "Set", "Load", "Store", "Read", "Write", "Image", "Data", "Mesh", "Undef", "Buffer", "Shared", "Address", "Interpolate", "Emit"}) {
        if (name.substr(0, prefix.size()) == prefix) return false;
    }
    return true;
}

bool Pure(IrOpcode opcode) {
    struct Cache {
        std::array<std::atomic<std::int8_t>, 1024u> values{};
        Cache() {
            for (auto& cell : values) cell.store(-1, std::memory_order_relaxed);
        }
    };
    static Cache cache;
    const auto index = static_cast<std::size_t>(opcode);
    if (index < cache.values.size()) {
        const std::int8_t cached = cache.values[index].load(std::memory_order_relaxed);
        if (cached >= 0) return cached != 0;
        const bool pure = PureUncached(opcode);
        cache.values[index].store(pure ? 1 : 0, std::memory_order_relaxed);
        return pure;
    }
    return PureUncached(opcode);
}

bool WaveMaskBranch(BranchCondition condition) {
    return condition == BranchCondition::ExecZero || condition == BranchCondition::ExecNonZero || condition == BranchCondition::VccZero || condition == BranchCondition::VccNonZero;
}

struct SmallArgs {
    std::array<int, 8> inlineData{};
    std::vector<int> heapData;
    std::size_t count = 0u;

    void reserve(std::size_t n) {
        if (n > inlineData.size()) heapData.reserve(n);
    }

    void push_back(int v) {
        if (heapData.empty()) {
            if (count < inlineData.size()) {
                inlineData[count++] = v;
                return;
            }
            heapData.assign(inlineData.begin(), inlineData.begin() + static_cast<std::ptrdiff_t>(count));
        }
        heapData.push_back(v);
        ++count;
    }

    std::size_t size() const { return count; }
    bool empty() const { return count == 0u; }
    int* data() { return heapData.empty() ? inlineData.data() : heapData.data(); }
    const int* data() const { return heapData.empty() ? inlineData.data() : heapData.data(); }
    int& operator[](std::size_t i) { return data()[i]; }
    int operator[](std::size_t i) const { return data()[i]; }
    std::span<const int> span() const { return std::span<const int>(data(), count); }
    int* begin() { return data(); }
    int* end() { return data() + count; }
    const int* begin() const { return data(); }
    const int* end() const { return data() + count; }
    bool operator==(const SmallArgs& other) const {
        return count == other.count && std::equal(begin(), end(), other.begin());
    }
};

struct FlatValueMap {
    struct Entry {
        const IrValue* key = nullptr;
        std::array<int, 2> val{Absent, Absent};
    };

    std::vector<Entry> slots;
    std::size_t count = 0u;

    static std::size_t hashPtr(const IrValue* key) {
        std::uintptr_t v = reinterpret_cast<std::uintptr_t>(key) >> 4u;
        v ^= v >> 17u;
        v *= 0xed5ad4bbu;
        v ^= v >> 11u;
        return static_cast<std::size_t>(v);
    }

    void rehash(std::size_t newCap) {
        std::vector<Entry> next(newCap);
        const std::size_t mask = newCap - 1u;
        for (const Entry& e : slots) {
            if (e.key == nullptr) continue;
            std::size_t idx = hashPtr(e.key) & mask;
            while (next[idx].key != nullptr) idx = (idx + 1u) & mask;
            next[idx] = e;
        }
        slots = std::move(next);
    }

    const std::array<int, 2>* find(const IrValue* key) const {
        if (slots.empty()) return nullptr;
        const std::size_t mask = slots.size() - 1u;
        std::size_t idx = hashPtr(key) & mask;
        for (;;) {
            const Entry& e = slots[idx];
            if (e.key == nullptr) return nullptr;
            if (e.key == key) return &e.val;
            idx = (idx + 1u) & mask;
        }
    }

    std::array<int, 2>& getOrInsert(const IrValue* key) {
        if (slots.empty()) {
            slots.resize(8u);
        } else if ((count + 1u) * 4u >= slots.size() * 3u) {
            rehash(slots.size() * 2u);
        }
        const std::size_t mask = slots.size() - 1u;
        std::size_t idx = hashPtr(key) & mask;
        for (;;) {
            Entry& e = slots[idx];
            if (e.key == key) return e.val;
            if (e.key == nullptr) {
                e.key = key;
                e.val = {Absent, Absent};
                ++count;
                return e.val;
            }
            idx = (idx + 1u) & mask;
        }
    }
};

struct FactsMap {
    std::vector<std::pair<int, bool>> entries;

    std::optional<bool> find(int token) const {
        const auto it = std::lower_bound(entries.begin(), entries.end(), token, [](const auto& item, int k) { return item.first < k; });
        if (it != entries.end() && it->first == token) return it->second;
        return std::nullopt;
    }

    bool isTrue(int token) const {
        return find(token).value_or(false);
    }

    void set(int token, bool truth) {
        const auto it = std::lower_bound(entries.begin(), entries.end(), token, [](const auto& item, int k) { return item.first < k; });
        if (it != entries.end() && it->first == token) {
            it->second = truth;
        } else {
            entries.emplace(it, token, truth);
        }
    }

    void clear() {
        entries.clear();
    }
};

enum class TrailKind : std::uint8_t { Together, ConsoleOnly, LoweredOnly };

struct TrailEntry {
    TrailKind kind = TrailKind::Together;
    std::uint32_t blockId = 0u;
};

struct ConstKey {
    std::uint64_t bits = 0u;
    IrType type = IrType::Void;
    bool operator==(const ConstKey&) const = default;
};

struct ConstKeyHash {
    std::size_t operator()(const ConstKey& k) const {
        return static_cast<std::size_t>(k.bits ^ (static_cast<std::uint64_t>(k.type) * 0x9e3779b97f4a7c15ull));
    }
};

struct OpKey {
    IrOpcode opcode = IrOpcode::Void;
    IrType type = IrType::Void;
    std::uint64_t flags = 0u;
    std::uint32_t argCount = 0u;
    std::array<int, 4> inlineArgs{};
    std::vector<int> extraArgs;

    bool operator==(const OpKey& other) const {
        return opcode == other.opcode && type == other.type && flags == other.flags && argCount == other.argCount && inlineArgs == other.inlineArgs && extraArgs == other.extraArgs;
    }
};

struct OpKeyHash {
    std::size_t operator()(const OpKey& k) const {
        std::uint64_t h = k.flags ^ (static_cast<std::uint64_t>(k.opcode) * 0x9e3779b97f4a7c15ull) ^ (static_cast<std::uint64_t>(k.type) << 32u) ^ k.argCount;
        const std::uint32_t nInline = std::min<std::uint32_t>(k.argCount, 4u);
        for (std::uint32_t i = 0u; i < nInline; ++i) {
            h ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(k.inlineArgs[i])) + 0x9e3779b97f4a7c15ull + (h << 6u) + (h >> 2u);
        }
        for (const int arg : k.extraArgs) {
            h ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(arg)) + 0x9e3779b97f4a7c15ull + (h << 6u) + (h >> 2u);
        }
        return static_cast<std::size_t>(h);
    }
};

class Prover {
public:
    Prover(const IrProgram& program, const IrValue& wqm, std::span<IrValue* const> reads, const IrValue& predicate)
        : program(program), wqm(wqm), readSpan(reads), predicate(predicate) {}

    std::string Run() {
        try {
            prepare();
            State start;
            IrBlock* block = wqm.Parent();
            const std::uint32_t blockIdx = blockIndexOf(block);
            if (blockIdx == InvalidBlockIndex) throw Refusal{"the whole-quad mask is not in its block"};
            const auto& instructions = body[blockIdx];
            const auto found = std::find(instructions.begin(), instructions.end(), &wqm);
            if (found == instructions.end()) throw Refusal{"the whole-quad mask is not in its block"};
            const auto next = static_cast<std::size_t>(found - instructions.begin()) + 1u;
            for (auto& at : start.at) at = Position{block, blockIdx, nullptr, next, true, false};
            if (!addFact(start, token(start, &predicate, Console), false)) return {};
            pending.push_back(std::move(start));
            while (!pending.empty()) {
                State state = std::move(pending.back());
                pending.pop_back();
                explore(state);
            }
        } catch (const Refusal& refusal) {
            return refusal.text;
        }
        return {};
    }

private:
    enum class Kind : std::uint8_t { Constant, Leaf, Fresh, Operation };

    struct Node {
        Kind kind = Kind::Constant;
        IrOpcode opcode = IrOpcode::Void;
        IrType type = IrType::Void;
        std::uint64_t bits = 0;
        const IrValue* source = nullptr;
        std::vector<int> arguments;
        std::vector<const IrValue*> sources;
    };

    struct Position {
        IrBlock* block = nullptr;
        std::uint32_t blockIdx = InvalidBlockIndex;
        IrBlock* from = nullptr;
        std::size_t next = 0;
        bool entered = false;
        bool done = false;
    };

    struct State {
        FlatValueMap values;
        FactsMap facts;
        std::array<Position, 2> at;
        std::array<bool, 2> helper{true, true};
        std::vector<TrailEntry> trail;
    };

    struct Choice {
        IrBlock* target = nullptr;
        int token = Absent;
        bool value = false;
    };

    struct Visit {
        std::vector<std::uint32_t> differing;
        std::vector<std::tuple<std::uint32_t, int, int>> constants;
        std::array<bool, 2> helper{};
    };

    std::uint32_t blockIndexOf(const IrBlock* block) const {
        if (block == nullptr) return InvalidBlockIndex;
        const auto id = block->Id();
        return id < blockToIndex.size() ? blockToIndex[id] : InvalidBlockIndex;
    }

    bool isRead(const IrValue* value) const {
        if (value == nullptr) return false;
        const auto id = value->Id();
        if (id < DenseIdLimit) return id < readBits.size() && readBits[id] != 0u;
        return readOverflow.contains(id);
    }

    void prepare() {
        const auto& blocks = program.BlockOrder();
        if (blocks.empty()) throw Refusal{"the program has no blocks"};
        blockCount = static_cast<std::uint32_t>(blocks.size());
        std::uint32_t maxBlockId = 0u;
        for (const IrBlock* block : blocks) {
            if (block->Id() > maxBlockId) maxBlockId = block->Id();
        }
        blockToIndex.assign(static_cast<std::size_t>(maxBlockId) + 1u, InvalidBlockIndex);
        body.resize(blockCount);
        phiCount.assign(blockCount, 0u);
        infoIndex.assign(blockCount, std::numeric_limits<std::size_t>::max());

        const auto& infos = program.Metadata().blockInfo;
        std::uint32_t maxInfoId = 0u;
        if (infos.size() == blocks.size()) {
            for (const auto& info : infos) {
                if (info.id < 65536u && info.id > maxInfoId) maxInfoId = info.id;
            }
            byId.assign(static_cast<std::size_t>(maxInfoId) + 1u, nullptr);
        }

        for (std::uint32_t index = 0u; index < blockCount; ++index) {
            IrBlock* block = blocks[index];
            blockToIndex[block->Id()] = index;
            auto& instructions = body[index];
            std::size_t phis = 0;
            for (IrValue* inst : block->Instructions()) {
                if (inst->IsIdentity()) continue;
                instructions.push_back(inst);
                if (inst->IsPhi()) {
                    if (phis != instructions.size() - 1u) throw Refusal{"a phi follows another instruction in block $" + std::to_string(block->Id())};
                    ++phis;
                }
            }
            phiCount[index] = phis;
            if (infos.size() == blocks.size()) {
                infoIndex[index] = index;
                const std::uint32_t infoId = infos[index].id;
                if (infoId < byId.size()) byId[infoId] = block;
                else byIdOverflow[infoId] = block;
            }
        }

        std::uint32_t maxReadId = 0u;
        bool hasDenseRead = false;
        readsInBlock.assign(blockCount, 0u);
        for (const IrValue* read : readSpan) {
            if (read != nullptr) {
                if (read->Id() < DenseIdLimit) {
                    hasDenseRead = true;
                    if (read->Id() > maxReadId) maxReadId = read->Id();
                }
                const auto bIdx = blockIndexOf(read->Parent());
                if (bIdx != InvalidBlockIndex) readsInBlock[bIdx] = 1u;
            }
        }
        readBits.assign(hasDenseRead ? static_cast<std::size_t>(maxReadId) + 1u : 0u, 0u);
        for (const IrValue* read : readSpan) {
            if (read == nullptr) continue;
            const auto id = read->Id();
            if (id < readBits.size()) readBits[id] = 1u;
            else readOverflow.insert(id);
        }

        entry = blocks.front();
        entryIdx = 0u;
        wqmBlockIdx = blockIndexOf(wqm.Parent());

        std::vector<std::uint32_t> postorder;
        postorder.reserve(blockCount);
        std::vector<std::uint8_t> seen(blockCount, 0u);
        seen[entryIdx] = 1u;
        std::vector<std::pair<std::uint32_t, std::size_t>> stack{{entryIdx, 0u}};
        while (!stack.empty()) {
            auto& [bIdx, next] = stack.back();
            const auto& succs = blocks[bIdx]->Successors();
            if (next == succs.size()) {
                postorder.push_back(bIdx);
                stack.pop_back();
                continue;
            }
            const std::uint32_t succIdx = blockIndexOf(succs[next++]);
            if (succIdx != InvalidBlockIndex && !seen[succIdx]) {
                seen[succIdx] = 1u;
                stack.emplace_back(succIdx, 0u);
            }
        }
        std::vector<std::uint32_t> order(postorder.rbegin(), postorder.rend());
        rpo.assign(blockCount, std::numeric_limits<std::size_t>::max());
        for (std::size_t index = 0; index < order.size(); ++index) rpo[order[index]] = index;

        idom.assign(blockCount, InvalidBlockIndex);
        idom[entryIdx] = entryIdx;
        for (bool changed = true; changed;) {
            changed = false;
            for (const std::uint32_t bIdx : order) {
                if (bIdx == entryIdx) continue;
                std::uint32_t chosen = InvalidBlockIndex;
                for (const IrBlock* predecessor : blocks[bIdx]->Predecessors()) {
                    const std::uint32_t predIdx = blockIndexOf(predecessor);
                    if (predIdx == InvalidBlockIndex || idom[predIdx] == InvalidBlockIndex) continue;
                    chosen = chosen == InvalidBlockIndex ? predIdx : intersectIdx(chosen, predIdx);
                }
                if (chosen != InvalidBlockIndex && idom[bIdx] != chosen) {
                    idom[bIdx] = chosen;
                    changed = true;
                }
            }
        }

        std::vector<std::uint32_t> firstChild(blockCount, InvalidBlockIndex);
        std::vector<std::uint32_t> nextSibling(blockCount, InvalidBlockIndex);
        for (std::uint32_t bIdx = 0u; bIdx < blockCount; ++bIdx) {
            if (bIdx == entryIdx || idom[bIdx] == InvalidBlockIndex) continue;
            const std::uint32_t parent = idom[bIdx];
            nextSibling[bIdx] = firstChild[parent];
            firstChild[parent] = bIdx;
        }
        domTin.assign(blockCount, 0u);
        domTout.assign(blockCount, 0u);
        std::uint32_t timer = 0u;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> tourStack;
        tourStack.reserve(blockCount);
        domTin[entryIdx] = timer++;
        tourStack.emplace_back(entryIdx, firstChild[entryIdx]);
        while (!tourStack.empty()) {
            auto& [node, child] = tourStack.back();
            if (child != InvalidBlockIndex) {
                const std::uint32_t cur = child;
                child = nextSibling[cur];
                domTin[cur] = timer++;
                tourStack.emplace_back(cur, firstChild[cur]);
            } else {
                domTout[node] = timer;
                tourStack.pop_back();
            }
        }

        aheadState.assign(blockCount, -1);
        visits.resize(blockCount);
        blockUseStamp.assign(blockCount, 0u);
        liveSeenStamp.assign(blockCount, 0u);

        falseToken = constant(IrType::Bool, 0u);
        trueToken = constant(IrType::Bool, 1u);
    }

    std::uint32_t intersectIdx(std::uint32_t left, std::uint32_t right) const {
        while (left != right) {
            while (rpo[left] > rpo[right]) left = idom[left];
            while (rpo[right] > rpo[left]) right = idom[right];
        }
        return left;
    }

    bool strictlyDominates(const IrBlock* dominator, const IrBlock* block) const {
        if (dominator == nullptr || block == nullptr || dominator == block) return false;
        const std::uint32_t domIdx = blockIndexOf(dominator);
        const std::uint32_t blkIdx = blockIndexOf(block);
        if (domIdx == InvalidBlockIndex || blkIdx == InvalidBlockIndex || idom[domIdx] == InvalidBlockIndex || idom[blkIdx] == InvalidBlockIndex) return false;
        return domTin[domIdx] < domTin[blkIdx] && domTout[blkIdx] <= domTout[domIdx];
    }

    int constant(IrType type, std::uint64_t bits) {
        if (type == IrType::Bool) bits = bits != 0u ? 1u : 0u;
        const ConstKey key{bits, type};
        const auto [found, inserted] = internedConstants.try_emplace(key, static_cast<int>(nodes.size()));
        if (inserted) {
            Node node;
            node.kind = Kind::Constant;
            node.type = type;
            node.bits = bits;
            nodes.push_back(std::move(node));
        }
        return found->second;
    }

    int boolean(bool value) const {
        return value ? trueToken : falseToken;
    }

    int leaf(const IrValue* value) {
        const auto id = value->Id();
        if (id < DenseIdLimit) {
            if (id < leafTokens.size() && leafTokens[id] != Absent) return leafTokens[id];
        } else if (const auto found = leafOverflow.find(id); found != leafOverflow.end()) {
            return found->second;
        }
        const int token = static_cast<int>(nodes.size());
        Node node;
        node.kind = Kind::Leaf;
        node.type = value->Type();
        node.source = value;
        nodes.push_back(std::move(node));
        if (id < DenseIdLimit) {
            if (id >= leafTokens.size()) leafTokens.resize(static_cast<std::size_t>(id) + 1u, Absent);
            leafTokens[id] = token;
        } else {
            leafOverflow.emplace(id, token);
        }
        return token;
    }

    int fresh(const IrValue* value) {
        Node node;
        node.kind = Kind::Fresh;
        node.type = value->Type();
        node.source = value;
        nodes.push_back(std::move(node));
        return static_cast<int>(nodes.size()) - 1;
    }

    int operation(IrOpcode opcode, IrType type, std::uint64_t flags, std::span<const int> arguments) {
        OpKey key;
        key.opcode = opcode;
        key.type = type;
        key.flags = flags;
        key.argCount = static_cast<std::uint32_t>(arguments.size());
        const std::uint32_t nInline = std::min<std::uint32_t>(key.argCount, 4u);
        for (std::uint32_t i = 0u; i < nInline; ++i) key.inlineArgs[i] = arguments[i];
        if (key.argCount > 4u) {
            key.extraArgs.assign(arguments.begin() + 4, arguments.end());
        }
        const auto [found, inserted] = internedOps.try_emplace(std::move(key), static_cast<int>(nodes.size()));
        if (inserted) {
            Node node;
            node.kind = Kind::Operation;
            node.opcode = opcode;
            node.type = type;
            node.bits = flags;
            node.arguments.assign(arguments.begin(), arguments.end());
            nodes.push_back(std::move(node));
        }
        return found->second;
    }

    std::optional<std::uint64_t> constantOf(int token) const {
        const Node& node = nodes[token];
        if (node.kind != Kind::Constant) return std::nullopt;
        return node.bits;
    }

    bool isOperation(int token, IrOpcode opcode) const {
        return nodes[token].kind == Kind::Operation && nodes[token].opcode == opcode;
    }

    void name(int token, const IrValue* value) {
        auto& sources = nodes[token].sources;
        if (std::find(sources.begin(), sources.end(), value) == sources.end()) sources.push_back(value);
    }

    int immediate(const IrValue* value) {
        if (value->Type() == IrType::Bool) return boolean(value->ImmediateBool());
        return constant(value->Type(), value->ImmediateU64());
    }

    int before(const IrValue* raw, std::uint32_t depth = 0) {
        const IrValue* value = raw->Resolve();
        if (value->HasImmediate()) return immediate(value);
        const auto vid = value->Id();
        if (vid < DenseIdLimit) {
            if (vid < prefix.size() && prefix[vid] != Absent) return prefix[vid];
        } else if (const auto found = prefixOverflow.find(vid); found != prefixOverflow.end()) {
            return found->second;
        }
        int result = Absent;
        if (Pure(value->Opcode()) && depth < 256u) {
            SmallArgs arguments;
            arguments.reserve(value->ArgumentCount());
            for (std::size_t index = 0; index < value->ArgumentCount(); ++index) arguments.push_back(before(value->Argument(index), depth + 1u));
            const auto folded = fold(value->Opcode(), value->Type(), arguments.span());
            result = folded ? *folded : operation(value->Opcode(), value->Type(), value->Flags<std::uint64_t>(), arguments.span());
        } else {
            result = leaf(value);
        }
        if (vid < DenseIdLimit) {
            if (vid >= prefix.size()) prefix.resize(static_cast<std::size_t>(vid) + 1u, Absent);
            prefix[vid] = result;
        } else {
            prefixOverflow.emplace(vid, result);
        }
        name(result, value);
        return result;
    }

    std::optional<int> current(const State& state, const IrValue* raw, int world) {
        const IrValue* value = raw->Resolve();
        if (value->HasImmediate()) return immediate(value);
        if (const auto* found = state.values.find(value); found != nullptr) {
            if ((*found)[world] == Absent) return std::nullopt;
            return (*found)[world];
        }
        return before(value);
    }

    int token(const State& state, const IrValue* raw, int world) {
        const auto result = current(state, raw, world);
        if (!result) throw Refusal{Describe(raw->Resolve()) + " is read on a path where only the other run computed it"};
        return *result;
    }

    void assign(State& state, const IrValue* value, int world, int token) {
        state.values.getOrInsert(value)[world] = token;
        name(token, value);
    }

    std::optional<int> fold(IrOpcode opcode, IrType type, std::span<const int> arguments) {
        const auto value = [&](std::size_t index) { return constantOf(arguments[index]); };
        const auto both = [&]() -> std::optional<std::pair<std::uint64_t, std::uint64_t>> {
            const auto left = value(0), right = value(1);
            if (!left || !right) return std::nullopt;
            return std::pair{*left, *right};
        };
        const auto u32 = [&](std::uint64_t bits) { return constant(IrType::U32, bits & 0xffffffffu); };
        if (arguments.size() == 1u) {
            switch (opcode) {
            case IrOpcode::LogicalNot:
                if (const auto known = value(0)) return boolean(*known == 0u);
                if (isOperation(arguments[0], IrOpcode::LogicalNot)) return nodes[arguments[0]].arguments[0];
                return std::nullopt;
            case IrOpcode::BitwiseNot32:
                if (const auto known = value(0)) return u32(~*known);
                return std::nullopt;
            default:
                return std::nullopt;
            }
        }
        if (arguments.size() == 3u && IsSelect(opcode)) {
            if (const auto condition = value(0)) return *condition != 0u ? arguments[1] : arguments[2];
            if (arguments[1] == arguments[2]) return arguments[1];
            if (opcode == IrOpcode::SelectU1 && value(1) == std::optional<std::uint64_t>{1u} && value(2) == std::optional<std::uint64_t>{0u}) return arguments[0];
            return std::nullopt;
        }
        if (arguments.size() != 2u) return std::nullopt;
        switch (opcode) {
        case IrOpcode::LogicalAnd:
            for (const auto [fixed, other] : {std::pair{0u, 1u}, std::pair{1u, 0u}}) {
                if (const auto known = value(fixed)) return *known != 0u ? arguments[other] : falseToken;
            }
            if (arguments[0] == arguments[1]) return arguments[0];
            return std::nullopt;
        case IrOpcode::LogicalOr:
            for (const auto [fixed, other] : {std::pair{0u, 1u}, std::pair{1u, 0u}}) {
                if (const auto known = value(fixed)) return *known != 0u ? trueToken : arguments[other];
            }
            if (arguments[0] == arguments[1]) return arguments[0];
            return std::nullopt;
        case IrOpcode::LogicalXor:
            if (const auto known = both()) return boolean((known->first != 0u) != (known->second != 0u));
            if (arguments[0] == arguments[1]) return falseToken;
            return std::nullopt;
        case IrOpcode::IEqual32:
        case IrOpcode::IEqual64:
            if (const auto known = both()) return boolean(known->first == known->second);
            if (arguments[0] == arguments[1]) return trueToken;
            return std::nullopt;
        case IrOpcode::INotEqual32:
        case IrOpcode::INotEqual64:
            if (const auto known = both()) return boolean(known->first != known->second);
            if (arguments[0] == arguments[1]) return falseToken;
            return std::nullopt;
        case IrOpcode::ULessThan32:
            if (const auto known = both()) return boolean(static_cast<std::uint32_t>(known->first) < static_cast<std::uint32_t>(known->second));
            return std::nullopt;
        case IrOpcode::UGreaterThan32:
            if (const auto known = both()) return boolean(static_cast<std::uint32_t>(known->first) > static_cast<std::uint32_t>(known->second));
            return std::nullopt;
        case IrOpcode::ULessThanEqual32:
            if (const auto known = both()) return boolean(static_cast<std::uint32_t>(known->first) <= static_cast<std::uint32_t>(known->second));
            return std::nullopt;
        case IrOpcode::UGreaterThanEqual32:
            if (const auto known = both()) return boolean(static_cast<std::uint32_t>(known->first) >= static_cast<std::uint32_t>(known->second));
            return std::nullopt;
        case IrOpcode::BitwiseAnd32:
            if (const auto known = both()) return u32(known->first & known->second);
            return std::nullopt;
        case IrOpcode::BitwiseOr32:
            if (const auto known = both()) return u32(known->first | known->second);
            return std::nullopt;
        case IrOpcode::BitwiseXor32:
            if (const auto known = both()) return u32(known->first ^ known->second);
            return std::nullopt;
        case IrOpcode::IAdd32:
            if (const auto known = both()) return u32(known->first + known->second);
            return std::nullopt;
        case IrOpcode::ISub32:
            if (const auto known = both()) return u32(known->first - known->second);
            return std::nullopt;
        case IrOpcode::ShiftLeftLogical32:
            if (const auto known = both()) return u32(static_cast<std::uint32_t>(known->first) << (known->second & 31u));
            return std::nullopt;
        case IrOpcode::ShiftRightLogical32:
            if (const auto known = both()) return u32(static_cast<std::uint32_t>(known->first) >> (known->second & 31u));
            return std::nullopt;
        case IrOpcode::CompositeExtractU64:
            if (isOperation(arguments[0], IrOpcode::CompositeConstructU64) && value(1)) {
                const auto& parts = nodes[arguments[0]].arguments;
                if (*value(1) < parts.size()) return parts[*value(1)];
            }
            return std::nullopt;
        default:
            break;
        }
        (void)type;
        return std::nullopt;
    }

    bool factTrue(const State& state, int token) const {
        return state.facts.isTrue(token);
    }

    bool implies(const State& state, int x, int y, std::uint32_t depth) {
        if (x == y) return true;
        if (depth > 24u) return false;
        const Node& left = nodes[x];
        const Node& right = nodes[y];
        if (left.kind == Kind::Constant) return left.bits == 0u;
        if (right.kind == Kind::Constant) return right.bits != 0u;
        if (right.kind == Kind::Operation && right.opcode == IrOpcode::LogicalAnd) {
            if (std::all_of(right.arguments.begin(), right.arguments.end(), [&](int part) { return factTrue(state, part) || implies(state, x, part, depth + 1u); })) return true;
        }
        if (right.kind == Kind::Operation && right.opcode == IrOpcode::LogicalOr) {
            if (std::any_of(right.arguments.begin(), right.arguments.end(), [&](int part) { return implies(state, x, part, depth + 1u); })) return true;
        }
        if (left.kind == Kind::Operation) {
            const auto& arguments = left.arguments;
            switch (left.opcode) {
            case IrOpcode::LogicalAnd:
                return std::any_of(arguments.begin(), arguments.end(), [&](int part) { return implies(state, part, y, depth + 1u); });
            case IrOpcode::LogicalOr:
                return std::all_of(arguments.begin(), arguments.end(), [&](int part) { return implies(state, part, y, depth + 1u); });
            case IrOpcode::SelectU1:
                if (constantOf(arguments[2]) == std::optional<std::uint64_t>{0u}) return implies(state, arguments[0], y, depth + 1u) || implies(state, arguments[1], y, depth + 1u);
                return implies(state, arguments[1], y, depth + 1u) && implies(state, arguments[2], y, depth + 1u);
            default:
                return false;
            }
        }
        if (left.source != nullptr && left.source->IsPhi()) return phiImplies(state, left.source, y);
        return false;
    }

    bool phiImplies(const State& state, const IrValue* phi, int y) {
        const std::size_t sourceCount = nodes[y].sources.size();
        for (std::size_t index = 0u; index < sourceCount; ++index) {
            const IrValue* value = nodes[y].sources[index];
            const auto now = current(state, value, Console);
            const auto other = current(state, value, Lowered);
            if (now != std::optional<int>{y} && other != std::optional<int>{y}) continue;
            if (!strictlyDominates(value->Parent(), phi->Parent())) continue;
            staticImpliesVisiting.clear();
            if (staticImplies(phi, value, staticImpliesVisiting, 0u)) return true;
        }
        return false;
    }

    bool staticImplies(const IrValue* raw, const IrValue* target, std::vector<const IrValue*>& visiting, std::uint32_t depth) {
        const IrValue* value = raw->Resolve();
        if (value == target) return true;
        if (depth > 64u) return false;
        if (value->HasImmediate()) return value->Type() == IrType::Bool && !value->ImmediateBool();
        switch (value->Opcode()) {
        case IrOpcode::LogicalAnd:
            return staticImplies(value->Argument(0), target, visiting, depth + 1u) || staticImplies(value->Argument(1), target, visiting, depth + 1u);
        case IrOpcode::LogicalOr:
            return staticImplies(value->Argument(0), target, visiting, depth + 1u) && staticImplies(value->Argument(1), target, visiting, depth + 1u);
        case IrOpcode::SelectU1: {
            const IrValue* otherwise = value->Argument(2)->Resolve();
            if (otherwise->HasImmediate() && otherwise->Type() == IrType::Bool && !otherwise->ImmediateBool()) {
                return staticImplies(value->Argument(0), target, visiting, depth + 1u) || staticImplies(value->Argument(1), target, visiting, depth + 1u);
            }
            return staticImplies(value->Argument(1), target, visiting, depth + 1u) && staticImplies(value->Argument(2), target, visiting, depth + 1u);
        }
        case IrOpcode::Phi: {
            if (!strictlyDominates(target->Parent(), value->Parent())) return false;
            if (std::find(visiting.begin(), visiting.end(), value) != visiting.end()) return true;
            visiting.push_back(value);
            bool ok = true;
            for (std::size_t index = 0; index < value->ArgumentCount(); ++index) {
                if (!staticImplies(value->Argument(index), target, visiting, depth + 1u)) {
                    ok = false;
                    break;
                }
            }
            visiting.pop_back();
            return ok;
        }
        default:
            return false;
        }
    }

    std::optional<bool> known(const State& state, int token) {
        if (const auto bits = constantOf(token)) return *bits != 0u;
        if (const auto found = state.facts.find(token)) return found;
        for (const auto& [fact, truth] : state.facts.entries) {
            if (truth && implies(state, fact, token, 0u)) return true;
            if (!truth && implies(state, token, fact, 0u)) return false;
        }
        return std::nullopt;
    }

    bool record(State& state, int token, bool truth) {
        if (const auto already = known(state, token)) return *already == truth;
        state.facts.set(token, truth);
        const Node& node = nodes[token];
        if (node.kind != Kind::Operation) return true;
        switch (node.opcode) {
        case IrOpcode::LogicalNot:
            return record(state, node.arguments[0], !truth);
        case IrOpcode::LogicalAnd:
            return !truth || (record(state, node.arguments[0], true) && record(state, node.arguments[1], true));
        case IrOpcode::LogicalOr:
            return truth || (record(state, node.arguments[0], false) && record(state, node.arguments[1], false));
        case IrOpcode::SelectU1:
            if (truth && constantOf(node.arguments[2]) == std::optional<std::uint64_t>{0u}) return record(state, node.arguments[0], true) && record(state, node.arguments[1], true);
            return true;
        default:
            return true;
        }
    }

    bool addFact(State& state, int token, bool truth) {
        if (!record(state, token, truth)) return false;
        for (const auto& [fact, value] : state.facts.entries) {
            if (value) continue;
            for (const auto& [other, otherValue] : state.facts.entries) {
                if (otherValue && implies(state, other, fact, 0u)) return false;
            }
        }
        return true;
    }

    bool live(const IrValue* value, std::uint32_t atIdx) {
        if (atIdx == InvalidBlockIndex) return false;
        const auto key = (static_cast<std::uint64_t>(value->Id()) << 32u) | atIdx;
        if (const auto found = liveness.find(key); found != liveness.end()) return found->second;
        const IrBlock* definition = value->Parent();
        const IrBlock* at = program.BlockOrder()[atIdx];
        bool result = false;
        if (definition != at || value->IsPhi()) {
            ++liveStamp;
            if (liveStamp == 0u) {
                std::fill(blockUseStamp.begin(), blockUseStamp.end(), 0u);
                std::fill(liveSeenStamp.begin(), liveSeenStamp.end(), 0u);
                liveStamp = 1u;
            }
            liveEdgeUses.clear();
            for (const IrValue* user : value->Uses()) {
                if (user->IsPhi()) {
                    for (std::size_t index = 0; index < user->ArgumentCount(); ++index) {
                        if (user->Argument(index)->Resolve() == value) liveEdgeUses.emplace_back(user->PhiBlock(index), user->Parent());
                    }
                } else {
                    const std::uint32_t useIdx = blockIndexOf(user->Parent());
                    if (useIdx != InvalidBlockIndex) blockUseStamp[useIdx] = liveStamp;
                }
            }
            liveStack.clear();
            liveStack.push_back(atIdx);
            liveSeenStamp[atIdx] = liveStamp;
            while (!liveStack.empty() && !result) {
                const std::uint32_t curIdx = liveStack.back();
                liveStack.pop_back();
                if (blockUseStamp[curIdx] == liveStamp) {
                    result = true;
                    break;
                }
                const IrBlock* block = program.BlockOrder()[curIdx];
                for (const IrBlock* successor : block->Successors()) {
                    if (!liveEdgeUses.empty() && std::find(liveEdgeUses.begin(), liveEdgeUses.end(), std::pair{block, successor}) != liveEdgeUses.end()) {
                        result = true;
                        break;
                    }
                    if (successor == definition) continue;
                    const std::uint32_t succIdx = blockIndexOf(successor);
                    if (succIdx != InvalidBlockIndex && liveSeenStamp[succIdx] != liveStamp) {
                        liveSeenStamp[succIdx] = liveStamp;
                        liveStack.push_back(succIdx);
                    }
                }
            }
        }
        liveness.emplace(key, result);
        return result;
    }

    bool readsAhead(std::uint32_t atIdx) {
        if (atIdx == InvalidBlockIndex) return false;
        if (aheadState[atIdx] >= 0) return aheadState[atIdx] != 0;
        bool result = false;
        ++liveStamp;
        if (liveStamp == 0u) {
            std::fill(blockUseStamp.begin(), blockUseStamp.end(), 0u);
            std::fill(liveSeenStamp.begin(), liveSeenStamp.end(), 0u);
            liveStamp = 1u;
        }
        liveStack.clear();
        liveStack.push_back(atIdx);
        liveSeenStamp[atIdx] = liveStamp;
        while (!liveStack.empty() && !result) {
            const std::uint32_t curIdx = liveStack.back();
            liveStack.pop_back();
            if (curIdx == wqmBlockIdx) continue;
            if (readsInBlock[curIdx] != 0u) {
                result = true;
                break;
            }
            for (const IrBlock* successor : program.BlockOrder()[curIdx]->Successors()) {
                const std::uint32_t succIdx = blockIndexOf(successor);
                if (succIdx != InvalidBlockIndex && liveSeenStamp[succIdx] != liveStamp) {
                    liveSeenStamp[succIdx] = liveStamp;
                    liveStack.push_back(succIdx);
                }
            }
        }
        aheadState[atIdx] = result ? 1 : 0;
        return result;
    }

    bool header(std::uint32_t blockIdx) const {
        if (blockIdx == InvalidBlockIndex || rpo[blockIdx] == std::numeric_limits<std::size_t>::max()) return false;
        const std::size_t blockRpo = rpo[blockIdx];
        for (const IrBlock* predecessor : program.BlockOrder()[blockIdx]->Predecessors()) {
            const std::uint32_t predIdx = blockIndexOf(predecessor);
            if (predIdx != InvalidBlockIndex && rpo[predIdx] != std::numeric_limits<std::size_t>::max() && rpo[predIdx] >= blockRpo) return true;
        }
        return false;
    }

    bool backEdge(const IrBlock* from, const IrBlock* to) const {
        const std::uint32_t fromIdx = blockIndexOf(from);
        const std::uint32_t toIdx = blockIndexOf(to);
        return fromIdx != InvalidBlockIndex && toIdx != InvalidBlockIndex && rpo[fromIdx] != std::numeric_limits<std::size_t>::max() && rpo[toIdx] != std::numeric_limits<std::size_t>::max() && rpo[toIdx] <= rpo[fromIdx];
    }

    void enter(State& state, int world) {
        Position& at = state.at[world];
        const auto& instructions = body[at.blockIdx];
        const std::size_t phis = phiCount[at.blockIdx];
        std::vector<std::pair<const IrValue*, int>> incoming;
        if (phis != 0u) incoming.reserve(phis);
        for (std::size_t index = 0; index < phis; ++index) {
            const IrValue* phi = instructions[index];
            std::optional<int> chosen;
            for (std::size_t operand = 0; operand < phi->ArgumentCount(); ++operand) {
                if (phi->PhiBlock(operand) == at.from) {
                    chosen = token(state, phi->Argument(operand), world);
                    break;
                }
            }
            if (!chosen) throw Refusal{Describe(phi) + " has no value for the edge from block $" + std::to_string(at.from == nullptr ? 0u : at.from->Id())};
            incoming.emplace_back(phi, *chosen);
        }
        for (const auto& [phi, chosen] : incoming) assign(state, phi, world, chosen);
        at.entered = true;
        at.next = phis;
    }

    bool settled(State& state, std::uint32_t blockIdx) {
        if ((state.helper[Console] || state.helper[Lowered]) && readsAhead(blockIdx)) return false;
        for (const auto& entry : state.values.slots) {
            if (entry.key == nullptr) continue;
            if (entry.val[Console] != entry.val[Lowered] && live(entry.key, blockIdx)) return false;
        }
        return true;
    }

    bool widen(State& state, std::uint32_t blockIdx) {
        Visit visit;
        visit.helper = state.helper;
        FlatValueMap compacted;
        for (const auto& slot : state.values.slots) {
            if (slot.key == nullptr) continue;
            const IrValue* value = slot.key;
            if (!live(value, blockIdx)) continue;
            std::array<int, 2> pair = slot.val;
            if (pair[Console] == pair[Lowered]) {
                if (!constantOf(pair[Console])) {
                    const int shared = fresh(value);
                    pair = {shared, shared};
                }
            } else {
                for (int& side : pair) {
                    if (side != Absent && !constantOf(side)) side = fresh(value);
                }
                visit.differing.push_back(value->Id());
            }
            if (constantOf(pair[Console]) || (pair[Lowered] != Absent && constantOf(pair[Lowered]))) visit.constants.emplace_back(value->Id(), pair[Console], pair[Lowered]);
            compacted.getOrInsert(value) = pair;
        }
        state.values = std::move(compacted);
        state.facts.clear();
        std::sort(visit.differing.begin(), visit.differing.end());
        std::sort(visit.constants.begin(), visit.constants.end());
        auto& earlier = visits[blockIdx];
        for (const Visit& old : earlier) {
            if (old.helper != visit.helper) continue;
            if (!std::includes(old.differing.begin(), old.differing.end(), visit.differing.begin(), visit.differing.end())) continue;
            const bool constants = std::all_of(old.constants.begin(), old.constants.end(), [&](const auto& constant) { return std::binary_search(visit.constants.begin(), visit.constants.end(), constant); });
            if (constants) return false;
        }
        earlier.push_back(std::move(visit));
        return true;
    }

    int compute(const State& state, const IrValue* inst, const SmallArgs& rawArguments) {
        SmallArgs arguments = rawArguments;
        for (int& argument : arguments) {
            if (nodes[argument].type != IrType::Bool || constantOf(argument)) continue;
            if (const auto truth = known(state, argument)) argument = boolean(*truth);
        }
        int result = Absent;
        if (const auto folded = fold(inst->Opcode(), inst->Type(), arguments.span())) {
            result = *folded;
        } else if (Pure(inst->Opcode())) {
            result = operation(inst->Opcode(), inst->Type(), inst->Flags<std::uint64_t>(), arguments.span());
        } else {
            result = fresh(inst);
        }
        if (inst->Type() == IrType::Bool && !constantOf(result)) {
            if (const auto truth = known(state, result)) result = boolean(*truth);
        }
        return result;
    }

    SmallArgs operands(const State& state, const IrValue* inst, int world) {
        SmallArgs result;
        result.reserve(inst->ArgumentCount());
        for (std::size_t index = 0; index < inst->ArgumentCount(); ++index) result.push_back(token(state, inst->Argument(index), world));
        return result;
    }

    void fork(State& state, std::span<const std::pair<int, std::vector<bool>>> splits) {
        std::vector<State> children{state};
        for (const auto& [condition, truths] : splits) {
            std::vector<State> next;
            for (const State& child : children) {
                for (const bool truth : truths) {
                    State copy = child;
                    if (addFact(copy, condition, truth)) next.push_back(std::move(copy));
                }
            }
            children = std::move(next);
        }
        for (State& child : children) start(std::move(child));
    }

    static std::string trace(const State& state) {
        std::string text = "; path from the mask:";
        const std::size_t first = state.trail.size() > 24u ? state.trail.size() - 24u : 0u;
        if (first != 0u) text += " ...";
        for (std::size_t index = first; index < state.trail.size(); ++index) {
            const auto& entry = state.trail[index];
            const char* prefixText = entry.kind == TrailKind::Together ? "$" : entry.kind == TrailKind::ConsoleOnly ? "c$" : "l$";
            text += " ";
            text += prefixText;
            text += std::to_string(entry.blockId);
        }
        return text;
    }

    void start(State state) {
        if (++paths > PathLimit) throw Refusal{"the proof needs more than " + std::to_string(PathLimit) + " paths"};
        pending.push_back(std::move(state));
    }

    bool stepTogether(State& state, const IrValue* inst) {
        const IrOpcode opcode = inst->Opcode();
        if (NoOp(opcode)) return true;
        if (inst == &wqm) state.helper = {false, false};
        if (isRead(inst) && (state.helper[Console] || state.helper[Lowered])) {
            for (const int world : {Console, Lowered}) {
                if (state.helper[world]) {
                    assign(state, inst, world, boolean(world == Console));
                } else {
                    auto args = operands(state, inst, world);
                    assign(state, inst, world, compute(state, inst, args));
                }
            }
            return true;
        }
        auto console = operands(state, inst, Console);
        auto lowered = operands(state, inst, Lowered);
        if (IrOpcodeHasSideEffects(opcode) || CrossLane(program, *inst)) {
            if (!(console == lowered)) {
                const bool effect = IrOpcodeHasSideEffects(opcode);
                std::size_t operand = 0;
                while (console[operand] == lowered[operand]) ++operand;
                throw Refusal{Describe(inst) + (effect ? " writes, exports or orders memory with a value that differs on a quad-helper lane" : " hands another lane a value that differs on a quad-helper lane") + " (operand " + std::to_string(operand) + ", " + Describe(inst->Argument(operand)->Resolve()) + ")" + trace(state)};
            }
            if (inst->Type() != IrType::Void) {
                const int shared = fresh(inst);
                assign(state, inst, Console, shared);
                assign(state, inst, Lowered, shared);
            }
            return true;
        }
        const bool sameOperands = console == lowered;
        const int first = compute(state, inst, console);
        const int second = sameOperands ? first : compute(state, inst, lowered);
        if (first != second) {
            if (IsSelect(opcode) && console[0] == lowered[0] && (console[1] == lowered[1] || console[2] == lowered[2]) && !known(state, console[0])) {
                const std::array<std::pair<int, std::vector<bool>>, 1> splits{{{console[0], {true, false}}}};
                fork(state, splits);
                return false;
            }
        }
        assign(state, inst, Console, first);
        assign(state, inst, Lowered, second);
        return true;
    }

    void stepAlone(State& state, const IrValue* inst, int world) {
        const IrOpcode opcode = inst->Opcode();
        if (NoOp(opcode)) return;
        if (inst == &wqm) state.helper[world] = false;
        if (isRead(inst) && state.helper[world]) {
            assign(state, inst, world, boolean(world == Console));
            return;
        }
        if (IrOpcodeHasSideEffects(opcode) || CrossLane(program, *inst)) {
            throw Refusal{Describe(inst) + " runs on a quad-helper lane in only one of the two programs"};
        }
        auto args = operands(state, inst, world);
        assign(state, inst, world, compute(state, inst, args));
    }

    std::pair<std::vector<Choice>, int> choices(const State& state, IrBlock* block, std::uint32_t blockIdx, int world) {
        const auto& successors = block->Successors();
        const auto member = [&](IrBlock* target) {
            if (std::find(successors.begin(), successors.end(), target) == successors.end()) throw Refusal{"block $" + std::to_string(block->Id()) + " branches to a block that is not its successor"};
            return target;
        };
        const auto target = [&](std::uint32_t id) -> IrBlock* {
            if (id < byId.size()) return byId[id];
            const auto found = byIdOverflow.find(id);
            return found == byIdOverflow.end() ? nullptr : found->second;
        };
        const BlockInfo* info = infoIndex[blockIdx] < program.Metadata().blockInfo.size() ? &program.Metadata().blockInfo[infoIndex[blockIdx]] : nullptr;
        const auto branch = [&](IrBlock* taken, IrBlock* other, int condition, BranchCondition kind) -> std::pair<std::vector<Choice>, int> {
            const auto truth = known(state, condition);
            if (WaveMaskBranch(kind)) {
                if (kind == BranchCondition::ExecZero || kind == BranchCondition::VccZero) {
                    if (!truth) return {{Choice{taken, condition, true}, Choice{other}}, condition};
                    if (*truth) return {{Choice{taken}, Choice{other}}, condition};
                    return {{Choice{other}}, condition};
                }
                if (!truth) return {{Choice{taken}, Choice{other, condition, false}}, condition};
                if (*truth) return {{Choice{taken}}, condition};
                return {{Choice{taken}, Choice{other}}, condition};
            }
            if (!truth) return {{Choice{taken, condition, true}, Choice{other, condition, false}}, condition};
            return {{Choice{*truth ? taken : other}}, condition};
        };
        if (info != nullptr && info->terminator.kind == TerminatorKind::ConditionalBranch && info->condition != nullptr) {
            IrBlock* taken = target(info->terminator.trueBlock);
            IrBlock* other = target(info->terminator.falseBlock);
            if (taken == nullptr || other == nullptr) return {{Choice{}}, Absent};
            if (taken == other) return {{Choice{member(taken)}}, Absent};
            return branch(member(taken), member(other), token(state, info->condition, world), info->terminator.condition);
        }
        if (info != nullptr && info->terminator.kind == TerminatorKind::Branch) {
            IrBlock* taken = target(info->terminator.trueBlock);
            if (taken == nullptr) return {{Choice{}}, Absent};
            return {{Choice{member(taken)}}, Absent};
        }
        const auto& instructions = body[blockIdx];
        if (!instructions.empty() && instructions.back()->Opcode() == IrOpcode::BranchConditional && successors.size() == 2u) {
            return branch(successors[0], successors[1], token(state, instructions.back()->Argument(0), world), BranchCondition::ScalarInstruction);
        }
        if (successors.empty()) return {{Choice{}}, Absent};
        std::vector<Choice> all;
        all.reserve(successors.size());
        for (IrBlock* successor : successors) all.push_back(Choice{successor});
        return {std::move(all), Absent};
    }

    void move(State& state, int world, IrBlock* from, IrBlock* target) {
        state.at[world] = target == nullptr ? Position{nullptr, InvalidBlockIndex, nullptr, 0u, false, true} : Position{target, blockIndexOf(target), from, 0u, false, false};
    }

    bool leaveTogether(State& state) {
        IrBlock* block = state.at[Console].block;
        const std::uint32_t blockIdx = state.at[Console].blockIdx;
        const auto [console, consoleCondition] = choices(state, block, blockIdx, Console);
        const auto [lowered, loweredCondition] = choices(state, block, blockIdx, Lowered);
        std::vector<std::pair<Choice, Choice>> combinations;
        if (consoleCondition == loweredCondition) {
            combinations.reserve(console.size());
            for (const Choice& choice : console) combinations.emplace_back(choice, choice);
        } else {
            combinations.reserve(console.size() * lowered.size());
            for (const Choice& left : console) {
                for (const Choice& right : lowered) combinations.emplace_back(left, right);
            }
        }
        std::vector<State> children;
        for (const auto& [left, right] : combinations) {
            if (left.target != right.target) {
                for (IrBlock* target : {left.target, right.target}) {
                    if (target != nullptr && backEdge(block, target)) throw Refusal{"the two programs leave block $" + std::to_string(block->Id()) + " for different blocks and one of them repeats a loop before they meet again"};
                }
            }
            State child;
            if (combinations.size() == 1u) child = std::move(state);
            else child = state;
            bool feasible = true;
            for (const Choice& choice : {left, right}) {
                if (choice.token != Absent && feasible) feasible = addFact(child, choice.token, choice.value);
            }
            if (!feasible) continue;
            move(child, Console, block, left.target);
            move(child, Lowered, block, right.target);
            children.push_back(std::move(child));
        }
        if (children.size() == 1u) {
            state = std::move(children.front());
            return true;
        }
        for (State& child : children) start(std::move(child));
        return false;
    }

    bool leaveAlone(State& state, int world) {
        IrBlock* block = state.at[world].block;
        const auto [options, condition] = choices(state, block, state.at[world].blockIdx, world);
        (void)condition;
        std::vector<State> children;
        for (const Choice& choice : options) {
            if (choice.target != nullptr && backEdge(block, choice.target)) throw Refusal{"one program repeats the loop at block $" + std::to_string(choice.target->Id()) + " while the other is still on another path"};
            State child;
            if (options.size() == 1u) child = std::move(state);
            else child = state;
            if (choice.token != Absent && !addFact(child, choice.token, choice.value)) continue;
            move(child, world, block, choice.target);
            children.push_back(std::move(child));
        }
        if (children.size() == 1u) {
            state = std::move(children.front());
            return true;
        }
        for (State& child : children) start(std::move(child));
        return false;
    }

    void explore(State& state) {
        for (;;) {
            if (++steps > StepLimit) throw Refusal{"the proof needs more than " + std::to_string(StepLimit) + " steps"};
            Position& console = state.at[Console];
            Position& lowered = state.at[Lowered];
            if (console.done && lowered.done) return;
            const bool together = !console.done && !lowered.done && console.block == lowered.block && console.entered == lowered.entered && (!console.entered || console.next == lowered.next);
            if (together) {
                IrBlock* block = console.block;
                const std::uint32_t blockIdx = console.blockIdx;
                if (!console.entered) {
                    state.trail.push_back({TrailKind::Together, block->Id()});
                    enter(state, Console);
                    enter(state, Lowered);
                    if (header(blockIdx) && backEdge(console.from, block) && backEdge(lowered.from, block) && !widen(state, blockIdx)) return;
                    if (settled(state, blockIdx)) return;
                    continue;
                }
                const auto& instructions = body[blockIdx];
                if (console.next < instructions.size()) {
                    if (!stepTogether(state, instructions[console.next])) return;
                    ++console.next;
                    ++lowered.next;
                    continue;
                }
                if (!leaveTogether(state)) return;
                continue;
            }
            int world = Console;
            if (console.done) world = Lowered;
            else if (lowered.done) world = Console;
            else if (console.entered) world = Console;
            else if (lowered.entered) world = Lowered;
            else world = rpo[console.blockIdx] <= rpo[lowered.blockIdx] ? Console : Lowered;
            Position& at = state.at[world];
            if (!at.entered) {
                state.trail.push_back({world == Console ? TrailKind::ConsoleOnly : TrailKind::LoweredOnly, at.block->Id()});
                enter(state, world);
                continue;
            }
            const auto& instructions = body[at.blockIdx];
            if (at.next < instructions.size()) {
                stepAlone(state, instructions[at.next], world);
                ++at.next;
                continue;
            }
            if (!leaveAlone(state, world)) return;
        }
    }

    const IrProgram& program;
    const IrValue& wqm;
    std::span<IrValue* const> readSpan;
    const IrValue& predicate;

    std::uint32_t blockCount = 0u;
    std::vector<std::uint32_t> blockToIndex;
    std::vector<std::vector<IrValue*>> body;
    std::vector<std::size_t> phiCount;
    std::vector<std::size_t> infoIndex;
    std::vector<IrBlock*> byId;
    std::unordered_map<std::uint32_t, IrBlock*> byIdOverflow;
    std::vector<std::uint8_t> readBits;
    std::unordered_set<std::uint32_t> readOverflow;
    std::vector<std::uint8_t> readsInBlock;
    IrBlock* entry = nullptr;
    std::uint32_t entryIdx = 0u;
    std::uint32_t wqmBlockIdx = InvalidBlockIndex;
    std::vector<std::size_t> rpo;
    std::vector<std::uint32_t> idom;
    std::vector<std::uint32_t> domTin;
    std::vector<std::uint32_t> domTout;

    std::deque<Node> nodes;
    std::unordered_map<ConstKey, int, ConstKeyHash> internedConstants;
    std::unordered_map<OpKey, int, OpKeyHash> internedOps;
    std::vector<int> leafTokens;
    std::unordered_map<std::uint32_t, int> leafOverflow;
    std::vector<int> prefix;
    std::unordered_map<std::uint32_t, int> prefixOverflow;
    int falseToken = Absent;
    int trueToken = Absent;

    std::unordered_map<std::uint64_t, bool> liveness;
    std::vector<std::int8_t> aheadState;
    std::vector<std::vector<Visit>> visits;
    std::vector<std::uint32_t> blockUseStamp;
    std::vector<std::uint32_t> liveSeenStamp;
    std::uint32_t liveStamp = 0u;
    std::vector<std::pair<const IrBlock*, const IrBlock*>> liveEdgeUses;
    std::vector<std::uint32_t> liveStack;
    std::vector<const IrValue*> staticImpliesVisiting;

    std::vector<State> pending;
    std::size_t steps = 0;
    std::size_t paths = 0;
};

}

std::string ProveQuadHelpersUnobserved(const IrProgram& program, const IrValue& wqm, std::span<IrValue* const> reads, const IrValue& predicate) {
    return Prover(program, wqm, reads, predicate).Run();
}

}
