#include "SpirvInstructionOperands.hpp"
#include "SpirvBackend/SpirvSpannedUniformity.hpp"
#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ShaderRecompiler {
namespace {

using Instruction = std::vector<std::uint32_t>;
using SpirvInstructions::IdOnlyExtInstImports;
using SpirvInstructions::InstructionWordCount;
using SpirvInstructions::Opcode;
using SpirvInstructions::Result;
using SpirvInstructions::VisitIdOperands;

struct Block {
    std::uint32_t label = 0u;
    std::vector<Instruction> body;
};

struct Function {
    std::uint32_t id = 0u;
    std::vector<std::uint32_t> parameters;
    std::vector<Block> blocks;
};

struct Module {
    std::uint32_t bound = 0u;
    IdOnlyExtInstImports extInstImports;
    std::unordered_map<std::uint32_t, std::uint32_t> builtins;
    std::unordered_map<std::uint32_t, std::uint32_t> storageClasses;
    std::unordered_map<std::uint32_t, std::uint32_t> pointerClasses;
    std::unordered_map<std::uint32_t, std::uint32_t> constants;
    std::unordered_set<std::uint32_t> nonWritable;
    std::unordered_set<std::uint32_t> specConstants;
    std::vector<Function> functions;
};

Module Parse(std::span<const std::uint32_t> words) {
    if (words.size() < 5u) throw std::runtime_error("SPIR-V module has no header");
    Module module;
    module.bound = words[3];
    Function* function = nullptr;
    Block* block = nullptr;
    for (std::size_t cursor = 5u; cursor < words.size();) {
        const auto count = InstructionWordCount(words, cursor);
        Instruction instruction(words.begin() + static_cast<std::ptrdiff_t>(cursor), words.begin() + static_cast<std::ptrdiff_t>(cursor + count));
        cursor += count;
        switch (Opcode(instruction)) {
        case spv::OpExtInstImport:
            module.extInstImports.Add(instruction);
            break;
        case spv::OpDecorate:
            if (instruction.size() >= 4u && instruction[2] == spv::DecorationBuiltIn) module.builtins[instruction[1]] = instruction[3];
            if (instruction.size() >= 3u && instruction[2] == spv::DecorationNonWritable) module.nonWritable.insert(instruction[1]);
            break;
        case spv::OpTypePointer:
            if (instruction.size() >= 4u) module.pointerClasses[instruction[1]] = instruction[2];
            break;
        case spv::OpConstant:
            if (instruction.size() >= 4u) module.constants[instruction[2]] = instruction[3];
            break;
        case spv::OpSpecConstant:
            if (instruction.size() >= 3u) module.specConstants.insert(instruction[2]);
            break;
        case spv::OpVariable:
            if (instruction.size() >= 4u) module.storageClasses[instruction[2]] = instruction[3];
            if (block != nullptr) block->body.push_back(std::move(instruction));
            break;
        case spv::OpFunction:
            function = &module.functions.emplace_back();
            function->id = instruction.at(2);
            break;
        case spv::OpFunctionParameter:
            if (function != nullptr) function->parameters.push_back(instruction.at(2));
            break;
        case spv::OpLabel:
            if (function == nullptr) throw std::runtime_error("SPIR-V label outside a function");
            block = &function->blocks.emplace_back();
            block->label = instruction.at(1);
            break;
        case spv::OpFunctionEnd:
            function = nullptr;
            block = nullptr;
            break;
        default:
            if (block != nullptr) block->body.push_back(std::move(instruction));
            break;
        }
    }
    return module;
}

bool Inlinable(const Function& function) {
    if (function.blocks.empty()) return false;
    for (std::size_t index = 0u; index < function.blocks.size(); ++index) {
        const auto& body = function.blocks[index].body;
        if (body.empty()) return false;
        const auto op = Opcode(body.back());
        const bool returns = op == spv::OpReturn || op == spv::OpReturnValue;
        if (returns != (index + 1u == function.blocks.size())) return false;
    }
    return true;
}

template<typename TVisitor>
void VisitIds(const IdOnlyExtInstImports& imports, Instruction& instruction, const TVisitor& visit) {
    std::unordered_set<std::size_t> indices;
    if (!VisitIdOperands(instruction, 1u, imports, [&](std::size_t index) { indices.insert(index); })) throw std::runtime_error("an outlined SPIR-V function holds an instruction whose id operands are not known");
    bool hasResult = false;
    bool hasType = false;
    spv::HasResultAndType(Opcode(instruction), &hasResult, &hasType);
    if (hasResult) indices.insert(hasType ? 2u : 1u);
    for (const auto index : indices) {
        if (index < instruction.size()) visit(instruction[index]);
    }
}

bool InlineInto(Module& module, Function& caller, const std::unordered_map<std::uint32_t, std::size_t>& callees) {
    const auto calls = [&](const Instruction& instruction) { return Opcode(instruction) == spv::OpFunctionCall && instruction.size() > 3u && callees.contains(instruction[3]); };
    if (std::none_of(caller.blocks.begin(), caller.blocks.end(), [&](const Block& block) { return std::any_of(block.body.begin(), block.body.end(), calls); })) return false;
    std::vector<Block> blocks;
    std::vector<std::pair<std::size_t, std::size_t>> callerPhis;
    std::unordered_map<std::uint32_t, std::uint32_t> moved;
    for (auto& block : caller.blocks) {
        blocks.push_back({block.label, {}});
        for (auto& instruction : block.body) {
            if (!calls(instruction)) {
                if (Opcode(instruction) == spv::OpPhi) callerPhis.emplace_back(blocks.size() - 1u, blocks.back().body.size());
                blocks.back().body.push_back(std::move(instruction));
                continue;
            }
            const auto& function = module.functions[callees.at(instruction[3])];
            if (instruction.size() != 4u + function.parameters.size()) throw std::runtime_error("SPIR-V call passes the wrong number of arguments");
            std::unordered_map<std::uint32_t, std::uint32_t> rename;
            for (std::size_t index = 0u; index < function.parameters.size(); ++index) rename[function.parameters[index]] = instruction[4u + index];
            rename[function.blocks.front().label] = blocks.back().label;
            for (std::size_t index = 0u; index < function.blocks.size(); ++index) {
                if (index != 0u) rename[function.blocks[index].label] = module.bound++;
                for (const auto& body : function.blocks[index].body) {
                    if (const auto result = Result(body); result != 0u) rename[result] = module.bound++;
                }
            }
            for (std::size_t index = 0u; index < function.blocks.size(); ++index) {
                if (index != 0u) blocks.push_back({rename.at(function.blocks[index].label), {}});
                for (const auto& body : function.blocks[index].body) {
                    auto copy = body;
                    VisitIds(module.extInstImports, copy, [&](std::uint32_t& id) {
                        if (const auto found = rename.find(id); found != rename.end()) id = found->second;
                    });
                    if (Opcode(copy) == spv::OpReturn) continue;
                    if (Opcode(copy) == spv::OpReturnValue) {
                        blocks.back().body.push_back({(4u << 16u) | spv::OpCopyObject, instruction[1], instruction[2], copy.at(1)});
                        continue;
                    }
                    if (Opcode(copy) == spv::OpVariable && copy.size() >= 4u) module.storageClasses[copy[2]] = copy[3];
                    blocks.back().body.push_back(std::move(copy));
                }
            }
        }
        if (blocks.back().label != block.label) moved[block.label] = blocks.back().label;
    }
    for (const auto [block, position] : callerPhis) {
        auto& phi = blocks[block].body[position];
        for (std::size_t operand = 4u; operand < phi.size(); operand += 2u) {
            if (const auto found = moved.find(phi[operand]); found != moved.end()) phi[operand] = found->second;
        }
    }
    caller.blocks = std::move(blocks);
    return true;
}

void InlineCalls(Module& module, std::span<const std::uint32_t> inlined) {
    std::unordered_map<std::uint32_t, std::size_t> callees;
    for (std::size_t index = 0u; index < module.functions.size(); ++index) {
        const auto& function = module.functions[index];
        if (std::find(inlined.begin(), inlined.end(), function.id) != inlined.end() && Inlinable(function)) callees.emplace(function.id, index);
    }
    if (callees.empty()) return;
    for (std::size_t pass = 0u;; ++pass) {
        if (pass > callees.size()) throw std::runtime_error("SPIR-V functions to inline call each other in a cycle");
        bool changed = false;
        for (auto& function : module.functions) {
            if (!callees.contains(function.id)) changed = InlineInto(module, function, callees) || changed;
        }
        if (!changed) break;
    }
    std::erase_if(module.functions, [&](const Function& function) { return callees.contains(function.id); });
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

std::size_t SubgroupResultOperand(const std::vector<std::uint32_t>& instruction) {
    switch (Opcode(instruction)) {
    case spv::OpGroupNonUniformAll:
    case spv::OpGroupNonUniformAny:
    case spv::OpGroupNonUniformAllEqual:
    case spv::OpGroupNonUniformBroadcastFirst:
    case spv::OpGroupNonUniformBallot:
        return 0u;
    case spv::OpGroupNonUniformBallotFindLSB:
    case spv::OpGroupNonUniformBallotFindMSB:
        return instruction.size() > 4u ? 4u : SIZE_MAX;
    case spv::OpGroupNonUniformBroadcast:
    case spv::OpGroupNonUniformShuffle:
        return instruction.size() > 5u ? 5u : SIZE_MAX;
    case spv::OpGroupNonUniformBallotBitCount:
        return instruction.size() > 5u && instruction[4] == spv::GroupOperationReduce ? 5u : SIZE_MAX;
    case spv::OpGroupNonUniformIAdd:
    case spv::OpGroupNonUniformFAdd:
    case spv::OpGroupNonUniformIMul:
    case spv::OpGroupNonUniformFMul:
    case spv::OpGroupNonUniformSMin:
    case spv::OpGroupNonUniformUMin:
    case spv::OpGroupNonUniformFMin:
    case spv::OpGroupNonUniformSMax:
    case spv::OpGroupNonUniformUMax:
    case spv::OpGroupNonUniformFMax:
    case spv::OpGroupNonUniformBitwiseAnd:
    case spv::OpGroupNonUniformBitwiseOr:
    case spv::OpGroupNonUniformBitwiseXor:
    case spv::OpGroupNonUniformLogicalAnd:
    case spv::OpGroupNonUniformLogicalOr:
    case spv::OpGroupNonUniformLogicalXor:
        return instruction.size() > 4u && instruction[4] == spv::GroupOperationReduce ? 0u : SIZE_MAX;
    default:
        return SIZE_MAX;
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

class Analysis {
public:
    Analysis(const Module& module, bool subgroupCollectives, std::span<const std::uint32_t> snapshotVariables, bool unreachableExits, std::optional<std::uint32_t> barrierScope = std::nullopt) : module(module), subgroupCollectives(subgroupCollectives), unreachableExits(unreachableExits), barrierScope(barrierScope) {
        for (const auto variable : snapshotVariables) {
            if (module.nonWritable.contains(variable)) snapshots.insert(variable);
        }
        for (const auto& function : module.functions) {
            for (const auto& block : function.blocks) {
                for (const auto& instruction : block.body) {
                    const auto op = Opcode(instruction);
                    if (CheckedBarrier(instruction)) barriers.insert(function.id);
                    bool hasResult = false;
                    bool hasType = false;
                    spv::HasResultAndType(op, &hasResult, &hasType);
                    if (hasResult && hasType && instruction.size() > 2u) types[instruction[2]] = instruction[1];
                }
            }
        }
        for (const auto& function : module.functions) {
            for (const auto& block : function.blocks) {
                for (const auto& instruction : block.body) {
                    const auto pointer = WrittenPointer(instruction);
                    if (pointer != 0u) written.insert(ClassOf(pointer));
                    if (Opcode(instruction) == spv::OpImageWrite) written.insert(spv::StorageClassImage);
                }
            }
        }
        for (bool changed = true; changed;) {
            changed = false;
            for (const auto& function : module.functions) {
                if (barriers.contains(function.id)) continue;
                for (const auto& block : function.blocks) {
                    for (const auto& instruction : block.body) {
                        if (Opcode(instruction) == spv::OpFunctionCall && instruction.size() > 3u && barriers.contains(instruction[3]) && barriers.insert(function.id).second) changed = true;
                    }
                }
            }
        }
    }

    std::optional<std::string> Run() {
        if (barriers.empty()) return std::nullopt;
        std::vector<Flow> flows;
        flows.reserve(module.functions.size());
        for (const auto& function : module.functions) flows.push_back(BuildFlow(function));
        for (;;) {
            const auto before = Size();
            report.reset();
            for (std::size_t index = 0u; index < module.functions.size(); ++index) Visit(module.functions[index], flows[index]);
            if (Size() == before) return report;
        }
    }

private:
    struct Flow {
        std::vector<std::uint32_t> order;
        std::unordered_map<std::uint32_t, std::size_t> index;
        std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> successors;
        std::unordered_map<std::uint32_t, std::uint32_t> idom;
        std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> children;
    };

    bool CheckedBarrier(const Instruction& instruction) const {
        if (Opcode(instruction) != spv::OpControlBarrier) return false;
        if (!barrierScope || instruction.size() < 2u) return true;
        const auto scope = module.constants.find(instruction[1]);
        return scope == module.constants.end() || scope->second == *barrierScope;
    }

    static std::uint32_t WrittenPointer(const Instruction& instruction) {
        const auto op = Opcode(instruction);
        if ((op == spv::OpStore || op == spv::OpAtomicStore || op == spv::OpAtomicFlagClear || op == spv::OpCopyMemory) && instruction.size() > 1u) return instruction[1];
        if (AtomicWrite(op) && instruction.size() > 3u) return instruction[3];
        return 0u;
    }

    std::uint32_t ClassOf(std::uint32_t pointer) const {
        if (const auto variable = module.storageClasses.find(pointer); variable != module.storageClasses.end()) return MemoryClass(variable->second);
        const auto type = types.find(pointer);
        if (type == types.end()) return UnknownClass;
        const auto storage = module.pointerClasses.find(type->second);
        return storage == module.pointerClasses.end() ? UnknownClass : MemoryClass(storage->second);
    }

    bool Written(std::uint32_t storageClass) const {
        return written.contains(UnknownClass) || written.contains(storageClass);
    }

    bool Fence(const Instruction& instruction) const {
        if (Opcode(instruction) != spv::OpControlBarrier || instruction.size() < 4u) return false;
        const auto scope = module.constants.find(instruction[1]);
        const auto semantics = module.constants.find(instruction[3]);
        return scope != module.constants.end() && semantics != module.constants.end() && scope->second <= spv::ScopeWorkgroup &&
            (semantics->second & spv::MemorySemanticsWorkgroupMemoryMask) != 0u;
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

    std::unordered_map<std::uint32_t, bool> FencedEntries(const Function& function, const Flow& flow, const std::unordered_map<std::uint32_t, const Block*>& blocks) const {
        std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> predecessors;
        for (const auto node : flow.order) {
            for (const auto successor : flow.successors.at(node)) predecessors[successor].push_back(node);
        }
        std::unordered_map<std::uint32_t, bool> entries;
        std::unordered_map<std::uint32_t, bool> exits;
        for (const auto node : flow.order) exits[node] = true;
        const auto root = function.blocks.front().label;
        for (bool changed = true; changed;) {
            changed = false;
            for (const auto node : flow.order) {
                bool fenced = node != root;
                for (const auto predecessor : predecessors[node]) fenced = fenced && exits.at(predecessor);
                entries[node] = fenced;
                for (const auto& instruction : blocks.at(node)->body) fenced = Fenced(fenced, instruction);
                if (exits[node] != fenced) {
                    exits[node] = fenced;
                    changed = true;
                }
            }
        }
        return entries;
    }

    std::size_t Size() const {
        return nonUniform.size() + storedNonUniform.size() + varyingFunctions.size();
    }

    bool NonUniform(std::uint32_t id) const {
        return nonUniform.contains(id);
    }

    std::string RootOf(std::uint32_t id) const {
        const auto found = roots.find(id);
        return found != roots.end() && !found->second.empty() ? found->second : "a per-invocation value";
    }

    static std::vector<std::uint32_t> Successors(const Block& block) {
        if (block.body.empty()) return {};
        const auto& terminator = block.body.back();
        switch (Opcode(terminator)) {
        case spv::OpBranch: return {terminator.at(1)};
        case spv::OpBranchConditional: return {terminator.at(2), terminator.at(3)};
        case spv::OpSwitch: {
            std::vector<std::uint32_t> targets{terminator.at(2)};
            for (std::size_t operand = 4u; operand < terminator.size(); operand += 2u) targets.push_back(terminator[operand]);
            return targets;
        }
        default: return {};
        }
    }

    static Flow BuildFlow(const Function& function) {
        Flow flow;
        for (const auto& block : function.blocks) flow.successors[block.label] = Successors(block);
        if (function.blocks.empty()) return flow;
        std::vector<std::uint32_t> postorder;
        std::unordered_set<std::uint32_t> seen{function.blocks.front().label};
        std::vector<std::pair<std::uint32_t, std::size_t>> stack{{function.blocks.front().label, 0u}};
        while (!stack.empty()) {
            auto& [node, next] = stack.back();
            const auto& successors = flow.successors[node];
            if (next == successors.size()) {
                postorder.push_back(node);
                stack.pop_back();
                continue;
            }
            const auto successor = successors[next++];
            if (seen.insert(successor).second) stack.emplace_back(successor, 0u);
        }
        flow.order.assign(postorder.rbegin(), postorder.rend());
        for (std::size_t position = 0u; position < flow.order.size(); ++position) flow.index[flow.order[position]] = position;
        std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> predecessors;
        for (const auto node : flow.order) {
            for (const auto successor : flow.successors[node]) predecessors[successor].push_back(node);
        }
        const auto root = flow.order.front();
        flow.idom[root] = root;
        const auto intersect = [&](std::uint32_t left, std::uint32_t right) {
            while (left != right) {
                while (flow.index[left] > flow.index[right]) left = flow.idom[left];
                while (flow.index[right] > flow.index[left]) right = flow.idom[right];
            }
            return left;
        };
        for (bool changed = true; changed;) {
            changed = false;
            for (std::size_t position = 1u; position < flow.order.size(); ++position) {
                const auto node = flow.order[position];
                std::uint32_t dominator = 0u;
                for (const auto predecessor : predecessors[node]) {
                    if (!flow.idom.contains(predecessor)) continue;
                    dominator = dominator == 0u ? predecessor : intersect(predecessor, dominator);
                }
                if (dominator != 0u && flow.idom[node] != dominator) {
                    flow.idom[node] = dominator;
                    changed = true;
                }
            }
        }
        for (const auto node : flow.order) {
            if (node != root) flow.children[flow.idom[node]].push_back(node);
        }
        return flow;
    }

    bool Exits(spv::Op op) const {
        return op == spv::OpReturn || op == spv::OpReturnValue || op == spv::OpKill || op == spv::OpTerminateInvocation || (unreachableExits && op == spv::OpUnreachable);
    }

    static std::vector<std::uint32_t> Reachable(const Flow& flow, std::uint32_t from) {
        std::vector<std::uint32_t> blocks;
        std::unordered_set<std::uint32_t> seen{from};
        std::vector<std::uint32_t> pending{from};
        while (!pending.empty()) {
            const auto node = pending.back();
            pending.pop_back();
            blocks.push_back(node);
            if (const auto found = flow.successors.find(node); found != flow.successors.end()) {
                for (const auto successor : found->second) {
                    if (seen.insert(successor).second) pending.push_back(successor);
                }
            }
        }
        return blocks;
    }

    static std::vector<std::uint32_t> Construct(const Flow& flow, std::uint32_t header, std::uint32_t merge) {
        std::vector<std::uint32_t> blocks;
        std::vector<std::uint32_t> pending;
        if (const auto found = flow.children.find(header); found != flow.children.end()) pending = found->second;
        while (!pending.empty()) {
            const auto node = pending.back();
            pending.pop_back();
            if (node == merge) continue;
            blocks.push_back(node);
            if (const auto found = flow.children.find(node); found != flow.children.end()) pending.insert(pending.end(), found->second.begin(), found->second.end());
        }
        return blocks;
    }

    bool SubgroupUniform(const Instruction& instruction, bool inDivergentFlow) const {
        if (!subgroupCollectives || inDivergentFlow || instruction.size() < 4u) return false;
        const auto scope = module.constants.find(instruction[3]);
        if (scope == module.constants.end() || scope->second != spv::ScopeSubgroup) return false;
        const auto operand = SubgroupResultOperand(instruction);
        return operand == 0u || (operand != SIZE_MAX && !NonUniform(instruction[operand]));
    }

    std::uint32_t BaseVariable(std::uint32_t pointer, const std::unordered_map<std::uint32_t, std::uint32_t>& chains) const {
        for (std::size_t depth = 0u; depth < 64u; ++depth) {
            const auto found = chains.find(pointer);
            if (found == chains.end()) break;
            pointer = found->second;
        }
        return pointer;
    }

    void Visit(const Function& function, const Flow& flow) {
        if (function.blocks.empty()) return;
        std::unordered_map<std::uint32_t, const Block*> blocks;
        std::unordered_map<std::uint32_t, std::uint32_t> chains;
        for (const auto& block : function.blocks) {
            blocks[block.label] = &block;
            for (const auto& instruction : block.body) {
                const auto op = Opcode(instruction);
                if ((op == spv::OpAccessChain || op == spv::OpInBoundsAccessChain || op == spv::OpPtrAccessChain) && instruction.size() > 3u) chains[instruction[2]] = instruction[3];
            }
        }
        const auto fencedEntries = FencedEntries(function, flow, blocks);
        for (const auto parameter : function.parameters) {
            nonUniform.insert(parameter);
            roots.emplace(parameter, "a parameter of function %" + std::to_string(function.id));
        }
        std::unordered_set<std::uint32_t> divergent;
        std::unordered_set<std::uint32_t> divergentMerges;
        for (auto position = flow.order.size(); position-- > 0u;) {
            const auto header = flow.order[position];
            const auto& body = blocks.at(header)->body;
            if (body.size() < 2u) continue;
            const auto& mergeInstruction = body[body.size() - 2u];
            const auto mergeOp = Opcode(mergeInstruction);
            if (mergeOp != spv::OpSelectionMerge && mergeOp != spv::OpLoopMerge) continue;
            const auto merge = mergeInstruction.at(1);
            const auto& terminator = body.back();
            const auto terminatorOp = Opcode(terminator);
            bool split = (terminatorOp == spv::OpBranchConditional || terminatorOp == spv::OpSwitch) && NonUniform(terminator.at(1));
            std::pair<std::uint32_t, std::uint32_t> decider{header, split ? terminator.at(1) : 0u};
            const auto construct = Construct(flow, header, merge);
            if (mergeOp == spv::OpLoopMerge && !split) {
                for (const auto node : construct) {
                    const auto& successors = flow.successors.at(node);
                    if (std::find(successors.begin(), successors.end(), merge) == successors.end()) continue;
                    const auto& exit = blocks.at(node)->body.back();
                    const auto exitOp = Opcode(exit);
                    if (divergent.contains(node) || ((exitOp == spv::OpBranchConditional || exitOp == spv::OpSwitch) && NonUniform(exit.at(1)))) {
                        split = true;
                        decider = {node, (exitOp == spv::OpBranchConditional || exitOp == spv::OpSwitch) && NonUniform(exit.at(1)) ? exit.at(1) : 0u};
                        break;
                    }
                }
            }
            if (!split) {
                const auto continueTarget = mergeOp == spv::OpLoopMerge ? mergeInstruction.at(2) : 0u;
                for (const auto node : construct) {
                    const auto& nodeBody = blocks.at(node)->body;
                    if (nodeBody.empty()) continue;
                    const auto& exit = nodeBody.back();
                    const auto exitOp = Opcode(exit);
                    if ((exitOp != spv::OpBranchConditional && exitOp != spv::OpSwitch) || !NonUniform(exit.at(1))) continue;
                    if (nodeBody.size() >= 2u && (Opcode(nodeBody[nodeBody.size() - 2u]) == spv::OpSelectionMerge || Opcode(nodeBody[nodeBody.size() - 2u]) == spv::OpLoopMerge)) continue;
                    const auto& successors = flow.successors.at(node);
                    if (std::find(successors.begin(), successors.end(), merge) != successors.end() || (continueTarget != 0u && std::find(successors.begin(), successors.end(), continueTarget) != successors.end())) {
                        split = true;
                        decider = {node, exit.at(1)};
                        break;
                    }
                }
            }
            if (!split) continue;
            for (const auto node : construct) decidedBy.try_emplace(node, decider);
            if (mergeOp == spv::OpLoopMerge) decidedBy.try_emplace(header, decider);
            divergent.insert(construct.begin(), construct.end());
            if (mergeOp == spv::OpLoopMerge) divergent.insert(header);
            divergentMerges.insert(merge);
            const std::unordered_set<std::uint32_t> inside(construct.begin(), construct.end());
            bool exits = false;
            bool escapes = false;
            for (const auto node : construct) {
                exits = exits || (!blocks.at(node)->body.empty() && Exits(Opcode(blocks.at(node)->body.back())));
                for (const auto successor : flow.successors.at(node)) escapes = escapes || (successor != merge && successor != header && !inside.contains(successor));
            }
            if (exits) {
                const auto after = Reachable(flow, merge);
                divergent.insert(after.begin(), after.end());
            } else if (escapes) {
                const auto after = Construct(flow, merge, 0u);
                divergent.insert(merge);
                divergent.insert(after.begin(), after.end());
            }
        }
        for (const auto label : flow.order) {
            const bool inDivergentFlow = divergent.contains(label);
            bool fenced = fencedEntries.at(label);
            for (const auto& instruction : blocks.at(label)->body) {
                const auto op = Opcode(instruction);
                const bool fencedBefore = fenced;
                fenced = Fenced(fenced, instruction);
                if (op == spv::OpStore && instruction.size() >= 3u) {
                    const auto variable = BaseVariable(instruction[1], chains);
                    const auto storage = module.storageClasses.find(variable);
                    if (storage != module.storageClasses.end() && PrivateStorage(storage->second) && (inDivergentFlow || NonUniform(instruction[1]) || NonUniform(instruction[2]))) {
                        storedNonUniform.insert(variable);
                        if (NonUniform(instruction[2])) storedWhy.try_emplace(variable, "is stored %" + std::to_string(instruction[2]) + ", which comes from " + RootOf(instruction[2]));
                        else if (NonUniform(instruction[1])) storedWhy.try_emplace(variable, "is stored through a per-invocation pointer");
                        else storedWhy.try_emplace(variable, "is stored in divergent flow in block %" + std::to_string(label));
                    }
                    continue;
                }
                if (inDivergentFlow && !report && (CheckedBarrier(instruction) || (op == spv::OpFunctionCall && instruction.size() > 3u && barriers.contains(instruction[3])))) {
                    report = std::string(op == spv::OpControlBarrier ? "an OpControlBarrier" : "a call reaching an OpControlBarrier") + " in block %" + std::to_string(label) + " of function %" + std::to_string(function.id) + " sits in control flow a per-invocation value decides";
                    if (const auto found = decidedBy.find(label); found != decidedBy.end()) {
                        const auto [branch, condition] = found->second;
                        *report += condition != 0u ? "; the branch at the end of block %" + std::to_string(branch) + " on %" + std::to_string(condition) + " decides it, and %" + std::to_string(condition) + " comes from " + RootOf(condition)
                                                   : "; an exit at the end of block %" + std::to_string(branch) + " leaves from divergent flow";
                    }
                }
                const auto result = Result(instruction);
                if (result == 0u || NonUniform(result)) continue;
                bool varying = false;
                std::string root;
                const auto inherit = [&](std::uint32_t operand) {
                    if (varying || !NonUniform(operand)) return;
                    varying = true;
                    root = RootOf(operand);
                };
                switch (op) {
                case spv::OpLoad: {
                    const auto variable = BaseVariable(instruction.at(3), chains);
                    const auto builtin = module.builtins.find(variable);
                    const auto storage = module.storageClasses.find(variable);
                    inherit(instruction[3]);
                    if (varying) break;
                    if (builtin != module.builtins.end() && VaryingBuiltin(builtin->second)) root = "a load of the " + BuiltinName(builtin->second) + " built-in";
                    else if (storedNonUniform.contains(variable)) {
                        const auto why = storedWhy.find(variable);
                        root = "a load of %" + std::to_string(variable) + ", which " + (why != storedWhy.end() ? why->second : std::string("is stored a per-invocation value or in divergent flow"));
                    }
                    else if (storage != module.storageClasses.end() && storage->second == spv::StorageClassInput && builtin == module.builtins.end()) root = "a load of the Input variable %" + std::to_string(variable);
                    else if (!snapshots.contains(variable) && Racy(instruction[3], fencedBefore)) root = "a load of %" + std::to_string(variable) + ", memory the shader writes, with no barrier before the load";
                    varying = !root.empty();
                    break;
                }
                case spv::OpAtomicLoad:
                    inherit(instruction.at(3));
                    if (!varying && Racy(instruction[3], fencedBefore)) {
                        varying = true;
                        root = "an atomic load of memory the shader writes, with no barrier before it";
                    }
                    break;
                case spv::OpPhi:
                    if (inDivergentFlow || divergentMerges.contains(label)) {
                        varying = true;
                        root = "a phi of block %" + std::to_string(label) + ", where divergent flow merges";
                    }
                    for (std::size_t operand = 3u; operand < instruction.size(); operand += 2u) inherit(instruction[operand]);
                    break;
                case spv::OpFunctionCall:
                    if (instruction.size() > 3u && varyingFunctions.contains(instruction[3])) {
                        varying = true;
                        root = "a call to function %" + std::to_string(instruction[3]) + ", which computes a per-invocation value";
                    }
                    for (std::size_t operand = 4u; operand < instruction.size(); ++operand) inherit(instruction[operand]);
                    break;
                default:
                    if (SubgroupUniform(instruction, inDivergentFlow)) break;
                    if (PerInvocationResult(op)) {
                        varying = true;
                        root = "an atomic or subgroup instruction (opcode " + std::to_string(static_cast<std::uint32_t>(op)) + ")";
                    } else if (ImageRead(op) && Written(spv::StorageClassImage)) {
                        varying = true;
                        root = "a read of an image the shader writes";
                    }
                    if (!varying) {
                        const auto use = [&](std::size_t operand) { inherit(instruction[operand]); };
                        if (!VisitIdOperands(instruction, 1u, module.extInstImports, use)) {
                            for (std::size_t operand = 1u; operand < instruction.size(); ++operand) use(operand);
                        }
                    }
                    break;
                }
                if (!varying) continue;
                nonUniform.insert(result);
                roots.emplace(result, root);
                if (op != spv::OpFunctionCall) varyingFunctions.insert(function.id);
            }
        }
    }

    static constexpr std::uint32_t UnknownClass = 0xffffffffu;

    const Module& module;
    const bool subgroupCollectives;
    bool unreachableExits = true;
    std::optional<std::uint32_t> barrierScope;
    std::unordered_map<std::uint32_t, std::uint32_t> types;
    std::unordered_set<std::uint32_t> written;
    std::unordered_set<std::uint32_t> barriers;
    std::unordered_set<std::uint32_t> nonUniform;
    std::unordered_set<std::uint32_t> storedNonUniform;
    std::unordered_set<std::uint32_t> snapshots;
    std::unordered_set<std::uint32_t> varyingFunctions;
    std::unordered_map<std::uint32_t, std::string> roots;
    std::unordered_map<std::uint32_t, std::string> storedWhy;
    std::unordered_map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>> decidedBy;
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
    return Analysis(module, false, snapshotVariables, unreachableExits).Run();
}

std::optional<std::string> SubgroupBarrierInDivergentFlow(std::span<const std::uint32_t> words, std::uint32_t barrierScope, std::span<const std::uint32_t> snapshotVariables, std::span<const std::uint32_t> inlinedFunctions) {
    auto module = Parse(words);
    InlineCalls(module, inlinedFunctions);
    return Analysis(module, true, snapshotVariables, true, barrierScope).Run();
}

std::optional<std::string> SpannedUnreachableOutsideSpecializedSwitch(std::span<const std::uint32_t> words) {
    const auto module = Parse(words);
    for (const auto& function : module.functions) {
        std::unordered_set<std::uint32_t> defaults;
        std::unordered_set<std::uint32_t> others;
        for (const auto& block : function.blocks) {
            if (block.body.empty()) continue;
            const auto& terminator = block.body.back();
            const auto op = Opcode(terminator);
            if (op == spv::OpBranch && terminator.size() >= 2u) others.insert(terminator[1]);
            if (op == spv::OpBranchConditional && terminator.size() >= 4u) others.insert({terminator[2], terminator[3]});
            if (op != spv::OpSwitch || terminator.size() < 3u) continue;
            (module.specConstants.contains(terminator[1]) ? defaults : others).insert(terminator[2]);
            for (std::size_t operand = 4u; operand < terminator.size(); operand += 2u) others.insert(terminator[operand]);
        }
        for (const auto& block : function.blocks) {
            if (block.body.empty() || Opcode(block.body.back()) != spv::OpUnreachable) continue;
            if (defaults.contains(block.label) && !others.contains(block.label)) continue;
            return "the OpUnreachable in block %" + std::to_string(block.label) + " of function %" + std::to_string(function.id) + " is not the default of a switch on a specialization constant";
        }
    }
    return std::nullopt;
}

}
