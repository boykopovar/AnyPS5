#include "SpirvInstructionOperands.hpp"
#include "SpirvBackend/SpirvSpannedUniformity.hpp"
#include <algorithm>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ShaderRecompiler {
namespace {

using SpirvInstructions::IdOnlyExtInstImports;
using SpirvInstructions::InstructionWordCount;
using SpirvInstructions::Opcode;
using SpirvInstructions::Result;
using SpirvInstructions::VisitIdOperands;

constexpr std::uint32_t Absent = 0xffffffffu;

class Instruction {
public:
    Instruction(const std::uint32_t* words, std::size_t count) : words(words), count(static_cast<std::uint32_t>(count)) {}

    [[nodiscard]] bool empty() const { return count == 0u; }
    [[nodiscard]] std::size_t size() const { return count; }
    [[nodiscard]] const std::uint32_t* data() const { return words; }
    [[nodiscard]] std::uint32_t operator[](std::size_t index) const { return words[index]; }
    [[nodiscard]] std::uint32_t at(std::size_t index) const {
        if (index >= count) throw std::out_of_range("SPIR-V instruction is missing an operand");
        return words[index];
    }

private:
    const std::uint32_t* words;
    std::uint32_t count;
};

template<typename TValue>
class IdTable {
public:
    explicit IdTable(std::size_t bound, TValue absent = {}) : values(bound, absent), absent(absent) {}

    [[nodiscard]] TValue Get(std::uint32_t id) const {
        return id < values.size() ? values[id] : absent;
    }

    void Set(std::uint32_t id, TValue value) {
        if (id >= values.size()) values.resize(static_cast<std::size_t>(id) + 1u, absent);
        values[id] = value;
    }

private:
    std::vector<TValue> values;
    TValue absent;
};

struct Block {
    std::uint32_t label = 0u;
    std::size_t first = 0u;
    std::size_t count = 0u;
};

struct Function {
    std::uint32_t id = 0u;
    std::vector<std::uint32_t> parameters;
    std::vector<Block> blocks;
    std::vector<Instruction> code;

    [[nodiscard]] std::span<const Instruction> Body(const Block& block) const {
        return std::span<const Instruction>(code).subspan(block.first, block.count);
    }

    void StartBlock(std::uint32_t label) {
        blocks.push_back({label, code.size(), 0u});
    }

    void Append(Instruction instruction) {
        code.push_back(instruction);
        ++blocks.back().count;
    }
};

struct Module {
    explicit Module(std::uint32_t bound) : bound(bound), builtins(bound, Absent), storageClasses(bound, Absent), pointerClasses(bound, Absent), constants(bound), nonWritable(bound), specConstants(bound) {}

    std::uint32_t bound;
    IdOnlyExtInstImports extInstImports;
    IdTable<std::uint32_t> builtins;
    IdTable<std::uint32_t> storageClasses;
    IdTable<std::uint32_t> pointerClasses;
    IdTable<std::optional<std::uint32_t>> constants;
    IdTable<bool> nonWritable;
    IdTable<bool> specConstants;
    std::vector<Function> functions;
    std::vector<std::vector<std::uint32_t>> copiedWords;
};

Module Parse(std::span<const std::uint32_t> words) {
    if (words.size() < 5u) throw std::runtime_error("SPIR-V module has no header");
    Module module(words[3]);
    const auto known = [&](std::uint32_t id) {
        if (id >= module.bound) throw std::runtime_error("SPIR-V id is outside the bound of its module");
        return id;
    };
    Function* function = nullptr;
    bool inBlock = false;
    for (std::size_t cursor = 5u; cursor < words.size();) {
        const auto count = InstructionWordCount(words, cursor);
        const Instruction instruction(words.data() + cursor, count);
        cursor += count;
        switch (Opcode(instruction)) {
        case spv::OpExtInstImport:
            module.extInstImports.Add(instruction);
            break;
        case spv::OpDecorate:
            if (instruction.size() >= 4u && instruction[2] == spv::DecorationBuiltIn) module.builtins.Set(known(instruction[1]), instruction[3]);
            if (instruction.size() >= 3u && instruction[2] == spv::DecorationNonWritable) module.nonWritable.Set(known(instruction[1]), true);
            break;
        case spv::OpTypePointer:
            if (instruction.size() >= 4u) module.pointerClasses.Set(known(instruction[1]), instruction[2]);
            break;
        case spv::OpConstant:
            if (instruction.size() >= 4u) module.constants.Set(known(instruction[2]), instruction[3]);
            break;
        case spv::OpSpecConstant:
            if (instruction.size() >= 3u) module.specConstants.Set(known(instruction[2]), true);
            break;
        case spv::OpVariable:
            if (instruction.size() >= 4u) module.storageClasses.Set(known(instruction[2]), instruction[3]);
            if (inBlock) function->Append(instruction);
            break;
        case spv::OpFunction:
            function = &module.functions.emplace_back();
            function->id = known(instruction.at(2));
            inBlock = false;
            break;
        case spv::OpFunctionParameter:
            if (function != nullptr) function->parameters.push_back(known(instruction.at(2)));
            break;
        case spv::OpLabel:
            if (function == nullptr) throw std::runtime_error("SPIR-V label outside a function");
            function->StartBlock(known(instruction.at(1)));
            inBlock = true;
            break;
        case spv::OpFunctionEnd:
            function = nullptr;
            inBlock = false;
            break;
        default:
            if (!inBlock) break;
            known(Result(instruction));
            function->Append(instruction);
            break;
        }
    }
    return module;
}

bool Inlinable(const Function& function) {
    if (function.blocks.empty()) return false;
    for (std::size_t index = 0u; index < function.blocks.size(); ++index) {
        const auto body = function.Body(function.blocks[index]);
        if (body.empty()) return false;
        const auto op = Opcode(body.back());
        const bool returns = op == spv::OpReturn || op == spv::OpReturnValue;
        if (returns != (index + 1u == function.blocks.size())) return false;
    }
    return true;
}

void RenameIds(const IdOnlyExtInstImports& imports, std::span<std::uint32_t> words, const IdTable<std::uint32_t>& renames) {
    const Instruction instruction(words.data(), words.size());
    const auto rename = [&](std::size_t index) {
        if (index >= words.size()) return;
        if (const auto renamed = renames.Get(words[index]); renamed != 0u) words[index] = renamed;
    };
    bool hasResult = false;
    bool hasType = false;
    spv::HasResultAndType(Opcode(instruction), &hasResult, &hasType);
    if (hasResult) rename(hasType ? 2u : 1u);
    if (!VisitIdOperands(instruction, 1u, imports, rename)) throw std::runtime_error("an outlined SPIR-V function holds an instruction whose id operands are not known");
}

bool InlineInto(Module& module, Function& caller, const IdTable<const Function*>& callees) {
    const auto callee = [&](const Instruction& instruction) -> const Function* { return Opcode(instruction) == spv::OpFunctionCall && instruction.size() > 3u ? callees.Get(instruction[3]) : nullptr; };
    if (std::none_of(caller.code.begin(), caller.code.end(), [&](const Instruction& instruction) { return callee(instruction) != nullptr; })) return false;
    Function inlined;
    inlined.blocks.reserve(caller.blocks.size());
    inlined.code.reserve(caller.code.size());
    std::vector<std::size_t> callerPhis;
    std::unordered_map<std::uint32_t, std::uint32_t> moved;
    IdTable<std::uint32_t> renames(module.bound);
    for (const auto& block : caller.blocks) {
        inlined.StartBlock(block.label);
        for (const auto& instruction : caller.Body(block)) {
            const auto* function = callee(instruction);
            if (function == nullptr) {
                if (Opcode(instruction) == spv::OpPhi) callerPhis.push_back(inlined.code.size());
                inlined.Append(instruction);
                continue;
            }
            if (instruction.size() != 4u + function->parameters.size()) throw std::runtime_error("SPIR-V call passes the wrong number of arguments");
            for (std::size_t index = 0u; index < function->parameters.size(); ++index) renames.Set(function->parameters[index], instruction[4u + index]);
            renames.Set(function->blocks.front().label, inlined.blocks.back().label);
            std::size_t wordCount = 0u;
            for (std::size_t index = 0u; index < function->blocks.size(); ++index) {
                if (index != 0u) renames.Set(function->blocks[index].label, module.bound++);
                for (const auto& body : function->Body(function->blocks[index])) {
                    if (const auto result = Result(body); result != 0u) renames.Set(result, module.bound++);
                    wordCount += std::max<std::size_t>(body.size(), 4u);
                }
            }
            auto* next = module.copiedWords.emplace_back(wordCount).data();
            for (std::size_t index = 0u; index < function->blocks.size(); ++index) {
                if (index != 0u) inlined.StartBlock(renames.Get(function->blocks[index].label));
                for (const auto& body : function->Body(function->blocks[index])) {
                    const Instruction copy(next, body.size());
                    std::copy_n(body.data(), body.size(), next);
                    RenameIds(module.extInstImports, {next, body.size()}, renames);
                    const auto op = Opcode(copy);
                    if (op == spv::OpReturn) continue;
                    if (op == spv::OpReturnValue) {
                        const std::uint32_t value[] = {(4u << 16u) | spv::OpCopyObject, instruction[1], instruction[2], copy.at(1)};
                        std::copy_n(value, 4u, next);
                        inlined.Append({next, 4u});
                        next += 4u;
                        continue;
                    }
                    if (op == spv::OpVariable && copy.size() >= 4u) module.storageClasses.Set(copy[2], copy[3]);
                    inlined.Append(copy);
                    next += copy.size();
                }
            }
        }
        if (inlined.blocks.back().label != block.label) moved[block.label] = inlined.blocks.back().label;
    }
    for (const auto position : callerPhis) {
        const auto phi = inlined.code[position];
        std::vector<std::uint32_t> copy(phi.data(), phi.data() + phi.size());
        bool changed = false;
        for (std::size_t operand = 4u; operand < copy.size(); operand += 2u) {
            const auto found = moved.find(copy[operand]);
            if (found == moved.end()) continue;
            copy[operand] = found->second;
            changed = true;
        }
        if (!changed) continue;
        const auto& stored = module.copiedWords.emplace_back(std::move(copy));
        inlined.code[position] = {stored.data(), stored.size()};
    }
    caller.blocks = std::move(inlined.blocks);
    caller.code = std::move(inlined.code);
    return true;
}

void InlineCalls(Module& module, std::span<const std::uint32_t> inlined) {
    IdTable<const Function*> callees(module.bound);
    std::size_t count = 0u;
    for (const auto& function : module.functions) {
        if (std::find(inlined.begin(), inlined.end(), function.id) == inlined.end() || !Inlinable(function)) continue;
        callees.Set(function.id, &function);
        ++count;
    }
    if (count == 0u) return;
    for (std::size_t pass = 0u;; ++pass) {
        if (pass > count) throw std::runtime_error("SPIR-V functions to inline call each other in a cycle");
        bool changed = false;
        for (auto& function : module.functions) {
            if (callees.Get(function.id) == nullptr) changed = InlineInto(module, function, callees) || changed;
        }
        if (!changed) break;
    }
    std::vector<Function> kept;
    for (auto& function : module.functions) {
        if (callees.Get(function.id) == nullptr) kept.push_back(std::move(function));
    }
    module.functions = std::move(kept);
}

bool VaryingBuiltin(std::uint32_t builtin) {
    switch (builtin) {
    case spv::BuiltInLocalInvocationId:
    case spv::BuiltInGlobalInvocationId:
    case spv::BuiltInLocalInvocationIndex:
    case spv::BuiltInSubgroupId:
    case spv::BuiltInSubgroupLocalInvocationId:
    case spv::BuiltInSubgroupEqMask:
    case spv::BuiltInSubgroupGeMask:
    case spv::BuiltInSubgroupGtMask:
    case spv::BuiltInSubgroupLeMask:
    case spv::BuiltInSubgroupLtMask:
        return true;
    default:
        return false;
    }
}

std::string BuiltinName(std::uint32_t builtin) {
    switch (builtin) {
    case spv::BuiltInLocalInvocationId: return "LocalInvocationId";
    case spv::BuiltInGlobalInvocationId: return "GlobalInvocationId";
    case spv::BuiltInLocalInvocationIndex: return "LocalInvocationIndex";
    case spv::BuiltInSubgroupId: return "SubgroupId";
    case spv::BuiltInSubgroupLocalInvocationId: return "SubgroupLocalInvocationId";
    case spv::BuiltInSubgroupEqMask: return "SubgroupEqMask";
    case spv::BuiltInSubgroupGeMask: return "SubgroupGeMask";
    case spv::BuiltInSubgroupGtMask: return "SubgroupGtMask";
    case spv::BuiltInSubgroupLeMask: return "SubgroupLeMask";
    case spv::BuiltInSubgroupLtMask: return "SubgroupLtMask";
    default: return std::to_string(builtin);
    }
}

bool PerInvocationResult(spv::Op op) {
    const auto raw = static_cast<std::uint32_t>(op);
    if (raw >= spv::OpAtomicExchange && raw <= spv::OpAtomicXor) return true;
    if (raw >= spv::OpGroupAll && raw <= spv::OpGroupSMax) return true;
    if (raw >= spv::OpGroupNonUniformElect && raw <= spv::OpGroupNonUniformQuadSwap) return true;
    switch (op) {
    case spv::OpAtomicFlagTestAndSet:
    case spv::OpAtomicFMinEXT:
    case spv::OpAtomicFMaxEXT:
    case spv::OpAtomicFAddEXT:
    case spv::OpSubgroupBallotKHR:
    case spv::OpSubgroupFirstInvocationKHR:
    case spv::OpSubgroupAllKHR:
    case spv::OpSubgroupAnyKHR:
    case spv::OpSubgroupAllEqualKHR:
    case spv::OpSubgroupReadInvocationKHR:
    case spv::OpGroupNonUniformRotateKHR:
        return true;
    default:
        return false;
    }
}

bool PrivateStorage(std::uint32_t storageClass) {
    return storageClass == spv::StorageClassFunction || storageClass == spv::StorageClassPrivate;
}

std::uint32_t MemoryClass(std::uint32_t storageClass) {
    switch (storageClass) {
    case spv::StorageClassUniform:
    case spv::StorageClassPhysicalStorageBuffer:
        return spv::StorageClassStorageBuffer;
    default:
        return storageClass;
    }
}

bool AtomicWrite(spv::Op op) {
    const auto raw = static_cast<std::uint32_t>(op);
    return (raw >= spv::OpAtomicExchange && raw <= spv::OpAtomicXor) || op == spv::OpAtomicFlagTestAndSet || op == spv::OpAtomicFMinEXT || op == spv::OpAtomicFMaxEXT ||
        op == spv::OpAtomicFAddEXT;
}

bool ImageRead(spv::Op op) {
    return op == spv::OpImageRead || op == spv::OpImageFetch || op == spv::OpImageSparseRead || op == spv::OpImageSparseFetch;
}

constexpr std::uint32_t NoBlock = 0xffffffffu;

struct Flow {
    std::vector<std::size_t> successorStarts;
    std::vector<std::uint32_t> successors;
    std::vector<std::uint32_t> order;
    std::vector<std::uint32_t> tree;
    std::vector<std::uint32_t> treeBegin;
    std::vector<std::uint32_t> treeEnd;
    std::vector<std::uint32_t> merges;
    std::vector<std::uint32_t> continues;
    std::vector<bool> fenced;

    [[nodiscard]] std::span<const std::uint32_t> Successors(std::uint32_t block) const {
        return std::span<const std::uint32_t>(successors).subspan(successorStarts[block], successorStarts[block + 1u] - successorStarts[block]);
    }

    [[nodiscard]] bool Branches(std::uint32_t block, std::uint32_t target) const {
        const auto targets = Successors(block);
        return std::find(targets.begin(), targets.end(), target) != targets.end();
    }
};

class Construct {
public:
    Construct(const Flow& flow, std::uint32_t header, std::uint32_t merge) : flow(flow) {
        if (flow.treeBegin[header] == NoBlock) return;
        begin = flow.treeBegin[header] + 1u;
        end = flow.treeEnd[header];
        skipBegin = end;
        skipEnd = end;
        if (merge == NoBlock || flow.treeBegin[merge] < begin || flow.treeBegin[merge] >= end) return;
        skipBegin = flow.treeBegin[merge];
        skipEnd = flow.treeEnd[merge];
    }

    [[nodiscard]] bool Contains(std::uint32_t block) const {
        const auto position = flow.treeBegin[block];
        return (position >= begin && position < skipBegin) || (position >= skipEnd && position < end);
    }

    template<typename TPredicate>
    bool Any(const TPredicate& predicate) const {
        const auto tree = std::span<const std::uint32_t>(flow.tree);
        const auto before = tree.subspan(begin, skipBegin - begin);
        const auto after = tree.subspan(skipEnd, end - skipEnd);
        return std::any_of(before.begin(), before.end(), predicate) || std::any_of(after.begin(), after.end(), predicate);
    }

    template<typename TVisitor>
    void Each(const TVisitor& visit) const {
        static_cast<void>(Any([&](std::uint32_t block) {
            visit(block);
            return false;
        }));
    }

private:
    const Flow& flow;
    std::uint32_t begin = 0u;
    std::uint32_t end = 0u;
    std::uint32_t skipBegin = 0u;
    std::uint32_t skipEnd = 0u;
};

std::vector<std::vector<std::uint32_t>> OrderBlocks(Flow& flow, std::uint32_t count) {
    std::vector<bool> seen(count);
    seen[0] = true;
    std::vector<std::pair<std::uint32_t, std::size_t>> stack{{0u, 0u}};
    while (!stack.empty()) {
        auto& [node, next] = stack.back();
        const auto successors = flow.Successors(node);
        if (next == successors.size()) {
            flow.order.push_back(node);
            stack.pop_back();
            continue;
        }
        const auto successor = successors[next++];
        if (seen[successor]) continue;
        seen[successor] = true;
        stack.emplace_back(successor, 0u);
    }
    std::reverse(flow.order.begin(), flow.order.end());
    std::vector<std::vector<std::uint32_t>> predecessors(count);
    for (const auto node : flow.order) {
        for (const auto successor : flow.Successors(node)) predecessors[successor].push_back(node);
    }
    return predecessors;
}

void BuildDominatorTree(Flow& flow, const std::vector<std::vector<std::uint32_t>>& predecessors) {
    const auto count = predecessors.size();
    std::vector<std::uint32_t> ranks(count, NoBlock);
    for (std::uint32_t rank = 0u; rank < flow.order.size(); ++rank) ranks[flow.order[rank]] = rank;
    std::vector<std::uint32_t> dominators(count, NoBlock);
    dominators[0] = 0u;
    const auto intersect = [&](std::uint32_t left, std::uint32_t right) {
        while (left != right) {
            while (ranks[left] > ranks[right]) left = dominators[left];
            while (ranks[right] > ranks[left]) right = dominators[right];
        }
        return left;
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto node : std::span(flow.order).subspan(1u)) {
            auto dominator = NoBlock;
            for (const auto predecessor : predecessors[node]) {
                if (dominators[predecessor] == NoBlock) continue;
                dominator = dominator == NoBlock ? predecessor : intersect(predecessor, dominator);
            }
            if (dominators[node] == dominator) continue;
            dominators[node] = dominator;
            changed = true;
        }
    }
    std::vector<std::vector<std::uint32_t>> children(count);
    for (const auto node : std::span(flow.order).subspan(1u)) children[dominators[node]].push_back(node);
    std::vector<std::uint32_t> sizes(count, 1u);
    for (auto position = flow.order.size(); position-- > 1u;) sizes[dominators[flow.order[position]]] += sizes[flow.order[position]];
    flow.treeBegin.assign(count, NoBlock);
    flow.treeEnd.assign(count, NoBlock);
    std::vector<std::uint32_t> pending{0u};
    while (!pending.empty()) {
        const auto node = pending.back();
        pending.pop_back();
        flow.treeBegin[node] = static_cast<std::uint32_t>(flow.tree.size());
        flow.treeEnd[node] = flow.treeBegin[node] + sizes[node];
        flow.tree.push_back(node);
        pending.insert(pending.end(), children[node].begin(), children[node].end());
    }
}

class Analysis {
public:
    Analysis(const Module& module, std::span<const std::uint32_t> snapshotVariables, bool unreachableExits)
        : module(module), unreachableExits(unreachableExits), types(module.bound, Absent), chains(module.bound), barriers(module.bound), snapshots(module.bound), varyingFunctions(module.bound), origins(module.bound), stores(module.bound), deciders(module.bound) {
        for (const auto variable : snapshotVariables) {
            if (module.nonWritable.Get(variable)) snapshots.Set(variable, true);
        }
        for (const auto& function : module.functions) {
            for (const auto& instruction : function.code) {
                const auto op = Opcode(instruction);
                if (op == spv::OpControlBarrier) {
                    barriers.Set(function.id, true);
                    hasBarrier = true;
                }
                bool hasResult = false;
                bool hasType = false;
                spv::HasResultAndType(op, &hasResult, &hasType);
                if (hasResult && hasType && instruction.size() > 2u) types.Set(instruction[2], instruction[1]);
                if ((op == spv::OpAccessChain || op == spv::OpInBoundsAccessChain || op == spv::OpPtrAccessChain) && instruction.size() > 3u) chains.Set(instruction[2], instruction[3]);
            }
        }
        const auto write = [&](std::uint32_t storageClass) {
            if (std::find(written.begin(), written.end(), storageClass) == written.end()) written.push_back(storageClass);
        };
        for (const auto& function : module.functions) {
            for (const auto& instruction : function.code) {
                if (const auto pointer = WrittenPointer(instruction); pointer != 0u) write(ClassOf(pointer));
                if (Opcode(instruction) == spv::OpImageWrite) write(spv::StorageClassImage);
            }
        }
        for (bool changed = true; changed;) {
            changed = false;
            for (const auto& function : module.functions) {
                if (barriers.Get(function.id)) continue;
                if (std::none_of(function.code.begin(), function.code.end(), [&](const Instruction& instruction) { return CallsBarrier(instruction); })) continue;
                barriers.Set(function.id, true);
                changed = true;
            }
        }
    }

    std::optional<std::string> Run() {
        if (!hasBarrier) return std::nullopt;
        std::vector<Flow> flows;
        flows.reserve(module.functions.size());
        for (const auto& function : module.functions) flows.push_back(BuildFlow(function));
        do {
            grew = false;
            report.reset();
            for (std::size_t index = 0u; index < module.functions.size(); ++index) Visit(module.functions[index], flows[index]);
        } while (grew);
        return report;
    }

private:
    enum class OriginKind : std::uint32_t { None, Parameter, Builtin, StoredVariable, InputVariable, WrittenMemory, AtomicLoad, Phi, Call, Operation, WrittenImage };

    struct Origin {
        OriginKind kind = OriginKind::None;
        std::uint32_t value = 0u;
    };

    enum class StoreKind : std::uint32_t { None, Value, Pointer, Flow };

    struct StoreOrigin {
        StoreKind kind = StoreKind::None;
        std::uint32_t value = 0u;
    };

    struct Decider {
        std::uint32_t branch = 0u;
        std::uint32_t condition = 0u;
    };

    static std::uint32_t WrittenPointer(const Instruction& instruction) {
        const auto op = Opcode(instruction);
        if ((op == spv::OpStore || op == spv::OpAtomicStore || op == spv::OpAtomicFlagClear || op == spv::OpCopyMemory) && instruction.size() > 1u) return instruction[1];
        if (AtomicWrite(op) && instruction.size() > 3u) return instruction[3];
        return 0u;
    }

    bool CallsBarrier(const Instruction& instruction) const {
        return Opcode(instruction) == spv::OpFunctionCall && instruction.size() > 3u && barriers.Get(instruction[3]);
    }

    std::uint32_t ClassOf(std::uint32_t pointer) const {
        const auto variable = module.storageClasses.Get(pointer);
        return MemoryClass(variable != Absent ? variable : module.pointerClasses.Get(types.Get(pointer)));
    }

    bool Written(std::uint32_t storageClass) const {
        return std::any_of(written.begin(), written.end(), [&](std::uint32_t entry) { return entry == UnknownClass || entry == storageClass; });
    }

    bool Fence(const Instruction& instruction) const {
        if (Opcode(instruction) != spv::OpControlBarrier || instruction.size() < 4u) return false;
        const auto scope = module.constants.Get(instruction[1]);
        const auto semantics = module.constants.Get(instruction[3]);
        return scope && semantics && *scope <= spv::ScopeWorkgroup && (*semantics & spv::MemorySemanticsWorkgroupMemoryMask) != 0u;
    }

    bool Fenced(bool fenced, const Instruction& instruction) const {
        if (Fence(instruction)) return true;
        if (Opcode(instruction) == spv::OpFunctionCall) return false;
        const auto pointer = WrittenPointer(instruction);
        if (pointer == 0u) return fenced;
        const auto storageClass = ClassOf(pointer);
        return fenced && storageClass != spv::StorageClassWorkgroup && storageClass != UnknownClass;
    }

    bool Racy(std::uint32_t pointer, bool fenced) const {
        const auto storageClass = ClassOf(pointer);
        if (storageClass != UnknownClass && (PrivateStorage(storageClass) || storageClass == spv::StorageClassInput)) return false;
        if (!Written(storageClass)) return false;
        return !fenced || storageClass != spv::StorageClassWorkgroup;
    }

    bool NonUniform(std::uint32_t id) const {
        return origins.Get(id).kind != OriginKind::None;
    }

    std::string Describe(std::uint32_t id) const {
        std::string text;
        for (;;) {
            const auto origin = origins.Get(id);
            const auto number = std::to_string(origin.value);
            switch (origin.kind) {
            case OriginKind::Parameter: return text + "a parameter of function %" + number;
            case OriginKind::Builtin: return text + "a load of the " + BuiltinName(origin.value) + " built-in";
            case OriginKind::InputVariable: return text + "a load of the Input variable %" + number;
            case OriginKind::WrittenMemory: return text + "a load of %" + number + ", memory the shader writes, with no barrier before the load";
            case OriginKind::AtomicLoad: return text + "an atomic load of memory the shader writes, with no barrier before it";
            case OriginKind::Phi: return text + "a phi of block %" + number + ", where divergent flow merges";
            case OriginKind::Call: return text + "a call to function %" + number + ", which computes a per-invocation value";
            case OriginKind::Operation: return text + "an atomic or subgroup instruction (opcode " + number + ")";
            case OriginKind::WrittenImage: return text + "a read of an image the shader writes";
            case OriginKind::StoredVariable: break;
            case OriginKind::None: return text + "a per-invocation value";
            }
            text += "a load of %" + number + ", which ";
            const auto store = stores.Get(origin.value);
            if (store.kind == StoreKind::Pointer) return text + "is stored through a per-invocation pointer";
            if (store.kind == StoreKind::Flow) return text + "is stored in divergent flow in block %" + std::to_string(store.value);
            text += "is stored %" + std::to_string(store.value) + ", which comes from ";
            id = store.value;
        }
    }

    Flow BuildFlow(const Function& function) const {
        Flow flow;
        const auto count = static_cast<std::uint32_t>(function.blocks.size());
        if (count == 0u) return flow;
        std::unordered_map<std::uint32_t, std::uint32_t> positions;
        positions.reserve(count);
        for (std::uint32_t block = 0u; block < count; ++block) positions[function.blocks[block].label] = block;
        const auto target = [&](std::uint32_t label) {
            const auto found = positions.find(label);
            if (found == positions.end()) throw std::runtime_error("SPIR-V block names a label outside its function");
            return found->second;
        };
        flow.merges.assign(count, NoBlock);
        flow.continues.assign(count, NoBlock);
        for (std::uint32_t block = 0u; block < count; ++block) {
            flow.successorStarts.push_back(flow.successors.size());
            const auto body = function.Body(function.blocks[block]);
            if (body.empty()) continue;
            const auto& terminator = body.back();
            const auto op = Opcode(terminator);
            if (op == spv::OpBranch) flow.successors.push_back(target(terminator.at(1)));
            if (op == spv::OpBranchConditional || op == spv::OpSwitch) flow.successors.push_back(target(terminator.at(2)));
            if (op == spv::OpBranchConditional) flow.successors.push_back(target(terminator.at(3)));
            if (op == spv::OpSwitch) {
                for (std::size_t operand = 4u; operand < terminator.size(); operand += 2u) flow.successors.push_back(target(terminator[operand]));
            }
            if (body.size() < 2u) continue;
            const auto& merge = body[body.size() - 2u];
            if (Opcode(merge) == spv::OpSelectionMerge || Opcode(merge) == spv::OpLoopMerge) flow.merges[block] = target(merge.at(1));
            if (Opcode(merge) == spv::OpLoopMerge) flow.continues[block] = target(merge.at(2));
        }
        flow.successorStarts.push_back(flow.successors.size());
        const auto predecessors = OrderBlocks(flow, count);
        BuildDominatorTree(flow, predecessors);
        FindFencedEntries(function, flow, predecessors);
        return flow;
    }

    void FindFencedEntries(const Function& function, Flow& flow, const std::vector<std::vector<std::uint32_t>>& predecessors) const {
        std::vector<bool> keepsFence(predecessors.size());
        std::vector<bool> setsFence(predecessors.size());
        for (const auto node : flow.order) {
            bool entered = true;
            bool unentered = false;
            for (const auto& instruction : function.Body(function.blocks[node])) {
                entered = Fenced(entered, instruction);
                unentered = Fenced(unentered, instruction);
            }
            keepsFence[node] = entered;
            setsFence[node] = unentered;
        }
        flow.fenced.assign(predecessors.size(), true);
        flow.fenced[0] = false;
        for (bool changed = true; changed;) {
            changed = false;
            for (const auto node : flow.order) {
                if (!flow.fenced[node]) continue;
                if (std::all_of(predecessors[node].begin(), predecessors[node].end(), [&](std::uint32_t predecessor) { return flow.fenced[predecessor] ? keepsFence[predecessor] : setsFence[predecessor]; })) continue;
                flow.fenced[node] = false;
                changed = true;
            }
        }
    }

    bool Exits(spv::Op op) const {
        return op == spv::OpReturn || op == spv::OpReturnValue || op == spv::OpKill || op == spv::OpTerminateInvocation || (unreachableExits && op == spv::OpUnreachable);
    }

    std::uint32_t BaseVariable(std::uint32_t pointer) const {
        for (std::size_t depth = 0u; depth < 64u; ++depth) {
            const auto base = chains.Get(pointer);
            if (base == 0u) break;
            pointer = base;
        }
        return pointer;
    }

    void Vary(std::uint32_t id, Origin origin) {
        origins.Set(id, origin);
        grew = true;
    }

    void StoreVarying(std::uint32_t variable, StoreOrigin origin) {
        if (stores.Get(variable).kind != StoreKind::None) return;
        stores.Set(variable, origin);
        grew = true;
    }

    void FindDivergence(const Function& function, const Flow& flow, std::vector<bool>& divergent, std::vector<bool>& divergentMerges) {
        const auto varyingCondition = [&](std::uint32_t block) {
            const auto body = function.Body(function.blocks[block]);
            if (body.empty()) return 0u;
            const auto op = Opcode(body.back());
            return (op == spv::OpBranchConditional || op == spv::OpSwitch) && NonUniform(body.back().at(1)) ? body.back()[1] : 0u;
        };
        std::vector<bool> afterExit(function.blocks.size());
        for (auto position = flow.order.size(); position-- > 0u;) {
            const auto header = flow.order[position];
            const auto merge = flow.merges[header];
            if (merge == NoBlock) continue;
            const auto continueTarget = flow.continues[header];
            const bool loop = continueTarget != NoBlock;
            const Construct construct(flow, header, merge);
            auto branch = header;
            auto condition = varyingCondition(header);
            bool split = condition != 0u;
            if (loop && !split) {
                split = construct.Any([&](std::uint32_t node) {
                    if (!flow.Branches(node, merge)) return false;
                    branch = node;
                    condition = varyingCondition(node);
                    return divergent[node] || condition != 0u;
                });
            }
            if (!split) {
                split = construct.Any([&](std::uint32_t node) {
                    if (flow.merges[node] != NoBlock) return false;
                    branch = node;
                    condition = varyingCondition(node);
                    return condition != 0u && (flow.Branches(node, merge) || (loop && flow.Branches(node, continueTarget)));
                });
            }
            if (!split) continue;
            const Decider decider{function.blocks[branch].label, condition};
            const auto diverge = [&](std::uint32_t node) {
                const auto label = function.blocks[node].label;
                if (deciders.Get(label).branch == 0u) deciders.Set(label, decider);
                divergent[node] = true;
            };
            bool exits = false;
            bool escapes = false;
            construct.Each([&](std::uint32_t node) {
                diverge(node);
                const auto body = function.Body(function.blocks[node]);
                exits = exits || (!body.empty() && Exits(Opcode(body.back())));
                for (const auto successor : flow.Successors(node)) escapes = escapes || (successor != merge && successor != header && !construct.Contains(successor));
            });
            if (loop) diverge(header);
            divergentMerges[merge] = true;
            if (exits) {
                std::vector<std::uint32_t> pending{merge};
                while (!pending.empty()) {
                    const auto node = pending.back();
                    pending.pop_back();
                    if (afterExit[node]) continue;
                    afterExit[node] = true;
                    divergent[node] = true;
                    const auto successors = flow.Successors(node);
                    pending.insert(pending.end(), successors.begin(), successors.end());
                }
            } else if (escapes) {
                divergent[merge] = true;
                Construct(flow, merge, NoBlock).Each([&](std::uint32_t node) { divergent[node] = true; });
            }
        }
    }

    std::string Report(const Function& function, std::uint32_t label, spv::Op op) const {
        auto text = std::string(op == spv::OpControlBarrier ? "an OpControlBarrier" : "a call reaching an OpControlBarrier") + " in block %" + std::to_string(label) + " of function %" + std::to_string(function.id) + " sits in control flow a per-invocation value decides";
        const auto [branch, condition] = deciders.Get(label);
        if (branch == 0u) return text;
        return text + (condition != 0u ? "; the branch at the end of block %" + std::to_string(branch) + " on %" + std::to_string(condition) + " decides it, and %" + std::to_string(condition) + " comes from " + Describe(condition)
                                       : "; an exit at the end of block %" + std::to_string(branch) + " leaves from divergent flow");
    }

    Origin LoadOrigin(std::uint32_t pointer, bool fenced) const {
        if (NonUniform(pointer)) return origins.Get(pointer);
        const auto variable = BaseVariable(pointer);
        const auto builtin = module.builtins.Get(variable);
        if (builtin != Absent && VaryingBuiltin(builtin)) return {OriginKind::Builtin, builtin};
        if (stores.Get(variable).kind != StoreKind::None) return {OriginKind::StoredVariable, variable};
        if (module.storageClasses.Get(variable) == spv::StorageClassInput && builtin == Absent) return {OriginKind::InputVariable, variable};
        if (!snapshots.Get(variable) && Racy(pointer, fenced)) return {OriginKind::WrittenMemory, variable};
        return {};
    }

    Origin ResultOrigin(const Instruction& instruction, std::uint32_t label, bool fenced, bool divergentPhis) const {
        Origin origin;
        const auto inherit = [&](std::uint32_t operand) {
            if (origin.kind == OriginKind::None) origin = origins.Get(operand);
        };
        const auto op = Opcode(instruction);
        switch (op) {
        case spv::OpLoad:
            return LoadOrigin(instruction.at(3), fenced);
        case spv::OpAtomicLoad:
            if (NonUniform(instruction.at(3))) return origins.Get(instruction[3]);
            return Racy(instruction[3], fenced) ? Origin{OriginKind::AtomicLoad} : Origin{};
        case spv::OpPhi:
            if (divergentPhis) return {OriginKind::Phi, label};
            for (std::size_t operand = 3u; operand < instruction.size(); operand += 2u) inherit(instruction[operand]);
            return origin;
        case spv::OpFunctionCall:
            if (instruction.size() > 3u && varyingFunctions.Get(instruction[3])) return {OriginKind::Call, instruction[3]};
            for (std::size_t operand = 4u; operand < instruction.size(); ++operand) inherit(instruction[operand]);
            return origin;
        default:
            break;
        }
        if (PerInvocationResult(op)) return {OriginKind::Operation, static_cast<std::uint32_t>(op)};
        if (ImageRead(op) && Written(spv::StorageClassImage)) return {OriginKind::WrittenImage};
        const auto use = [&](std::size_t operand) { inherit(instruction[operand]); };
        if (!VisitIdOperands(instruction, 1u, module.extInstImports, use)) {
            for (std::size_t operand = 1u; operand < instruction.size(); ++operand) use(operand);
        }
        return origin;
    }

    void Visit(const Function& function, const Flow& flow) {
        if (function.blocks.empty()) return;
        for (const auto parameter : function.parameters) {
            if (!NonUniform(parameter)) Vary(parameter, {OriginKind::Parameter, function.id});
        }
        std::vector<bool> divergent(function.blocks.size());
        std::vector<bool> divergentMerges(function.blocks.size());
        FindDivergence(function, flow, divergent, divergentMerges);
        for (const auto block : flow.order) {
            const auto label = function.blocks[block].label;
            const bool inDivergentFlow = divergent[block];
            bool fenced = flow.fenced[block];
            for (const auto& instruction : function.Body(function.blocks[block])) {
                const auto op = Opcode(instruction);
                const bool fencedBefore = fenced;
                fenced = Fenced(fenced, instruction);
                if (op == spv::OpStore && instruction.size() >= 3u) {
                    const auto variable = BaseVariable(instruction[1]);
                    if (!PrivateStorage(module.storageClasses.Get(variable))) continue;
                    if (NonUniform(instruction[2])) StoreVarying(variable, {StoreKind::Value, instruction[2]});
                    else if (NonUniform(instruction[1])) StoreVarying(variable, {StoreKind::Pointer});
                    else if (inDivergentFlow) StoreVarying(variable, {StoreKind::Flow, label});
                    continue;
                }
                if (inDivergentFlow && !report && (op == spv::OpControlBarrier || CallsBarrier(instruction))) report = Report(function, label, op);
                const auto result = Result(instruction);
                if (result == 0u || NonUniform(result)) continue;
                const auto origin = ResultOrigin(instruction, label, fencedBefore, inDivergentFlow || divergentMerges[block]);
                if (origin.kind == OriginKind::None) continue;
                Vary(result, origin);
                if (op != spv::OpFunctionCall) varyingFunctions.Set(function.id, true);
            }
        }
    }

    static constexpr std::uint32_t UnknownClass = Absent;

    const Module& module;
    bool unreachableExits = true;
    bool hasBarrier = false;
    bool grew = false;
    std::vector<std::uint32_t> written;
    IdTable<std::uint32_t> types;
    IdTable<std::uint32_t> chains;
    IdTable<bool> barriers;
    IdTable<bool> snapshots;
    IdTable<bool> varyingFunctions;
    IdTable<Origin> origins;
    IdTable<StoreOrigin> stores;
    IdTable<Decider> deciders;
    std::optional<std::string> report;
};

}

bool SpannedSnapshotLoadsEnabled(const char* optOut) {
    return optOut == nullptr;
}

std::optional<std::string> SpannedBarrierInDivergentFlow(std::span<const std::uint32_t> words, std::span<const std::uint32_t> snapshotVariables, bool unreachableExits, std::span<const std::uint32_t> inlinedFunctions) {
    bool barrier = false;
    for (std::size_t cursor = 5u; !barrier && cursor < words.size();) {
        const auto count = InstructionWordCount(words, cursor);
        barrier = (words[cursor] & 0xffffu) == spv::OpControlBarrier;
        cursor += count;
    }
    if (!barrier) return std::nullopt;
    auto module = Parse(words);
    InlineCalls(module, inlinedFunctions);
    return Analysis(module, snapshotVariables, unreachableExits).Run();
}

std::optional<std::string> SpannedUnreachableOutsideSpecializedSwitch(std::span<const std::uint32_t> words) {
    const auto module = Parse(words);
    for (const auto& function : module.functions) {
        std::unordered_set<std::uint32_t> defaults;
        std::unordered_set<std::uint32_t> others;
        for (const auto& block : function.blocks) {
            const auto body = function.Body(block);
            if (body.empty()) continue;
            const auto& terminator = body.back();
            const auto op = Opcode(terminator);
            if (op == spv::OpBranch && terminator.size() >= 2u) others.insert(terminator[1]);
            if (op == spv::OpBranchConditional && terminator.size() >= 4u) others.insert({terminator[2], terminator[3]});
            if (op != spv::OpSwitch || terminator.size() < 3u) continue;
            (module.specConstants.Get(terminator[1]) ? defaults : others).insert(terminator[2]);
            for (std::size_t operand = 4u; operand < terminator.size(); operand += 2u) others.insert(terminator[operand]);
        }
        for (const auto& block : function.blocks) {
            const auto body = function.Body(block);
            if (body.empty() || Opcode(body.back()) != spv::OpUnreachable) continue;
            if (defaults.contains(block.label) && !others.contains(block.label)) continue;
            return "the OpUnreachable in block %" + std::to_string(block.label) + " of function %" + std::to_string(function.id) + " is not the default of a switch on a specialization constant";
        }
    }
    return std::nullopt;
}

}
