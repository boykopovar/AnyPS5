#include "SpirvBackend/SpirvSpannedUniformity.hpp"
#include <spirv/unified1/spirv.hpp>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

enum Id : std::uint32_t {
    Void = 1u,
    Bool,
    Uint,
    FunctionType,
    InputPointer,
    Index,
    Two,
    Three,
    Semantics,
    WorkgroupPointer,
    WorkgroupArrayType,
    WorkgroupArrayPointer,
    Exchange,
    FunctionPointer,
    True,
    Main,
    Helper,
    StoragePointer,
    Storage,
    PhysicalPointer,
    Uint4,
    Snapshot,
    Writable,
    PrivatePointer,
    Parity,
    Selector,
    UintFunctionType,
    Outlined,
    First = 100u,
};

class Module {
public:
    Module() {
        words = {spv::MagicNumber, 0x00010300u, 0u, 1000u, 0u};
        emit(spv::OpCapability, {spv::CapabilityShader});
        emit(spv::OpMemoryModel, {spv::AddressingModelLogical, spv::MemoryModelGLSL450});
        emit(spv::OpEntryPoint, {spv::ExecutionModelGLCompute, Main, 0x6e69616du, 0u, Index});
        emit(spv::OpExecutionMode, {Main, spv::ExecutionModeLocalSize, 64u, 1u, 1u});
        emit(spv::OpDecorate, {Index, spv::DecorationBuiltIn, spv::BuiltInLocalInvocationIndex});
        emit(spv::OpTypeVoid, {Void});
        emit(spv::OpTypeBool, {Bool});
        emit(spv::OpTypeInt, {Uint, 32u, 0u});
        emit(spv::OpTypeFunction, {FunctionType, Void});
        emit(spv::OpTypePointer, {InputPointer, spv::StorageClassInput, Uint});
        emit(spv::OpVariable, {InputPointer, Index, spv::StorageClassInput});
        emit(spv::OpConstant, {Uint, Two, 2u});
        emit(spv::OpConstant, {Uint, Three, 3u});
        emit(spv::OpConstant, {Uint, Semantics, 264u});
        emit(spv::OpConstantTrue, {Bool, True});
        emit(spv::OpTypePointer, {WorkgroupPointer, spv::StorageClassWorkgroup, Uint});
        emit(spv::OpTypeArray, {WorkgroupArrayType, Uint, Three});
        emit(spv::OpTypePointer, {WorkgroupArrayPointer, spv::StorageClassWorkgroup, WorkgroupArrayType});
        emit(spv::OpVariable, {WorkgroupArrayPointer, Exchange, spv::StorageClassWorkgroup});
        emit(spv::OpTypePointer, {FunctionPointer, spv::StorageClassFunction, Uint});
        emit(spv::OpTypePointer, {StoragePointer, spv::StorageClassStorageBuffer, Uint});
        emit(spv::OpVariable, {StoragePointer, Storage, spv::StorageClassStorageBuffer});
        emit(spv::OpTypePointer, {PhysicalPointer, spv::StorageClassPhysicalStorageBuffer, Uint});
        emit(spv::OpTypeVector, {Uint4, Uint, 4u});
        emit(spv::OpVariable, {StoragePointer, Snapshot, spv::StorageClassStorageBuffer});
        emit(spv::OpDecorate, {Snapshot, spv::DecorationNonWritable});
        emit(spv::OpVariable, {StoragePointer, Writable, spv::StorageClassStorageBuffer});
    }

    void emit(spv::Op op, std::initializer_list<std::uint32_t> operands) {
        words.push_back((static_cast<std::uint32_t>(operands.size() + 1u) << 16u) | op);
        words.insert(words.end(), operands);
    }

    void function(std::uint32_t id) {
        emit(spv::OpFunction, {Void, id, spv::FunctionControlMaskNone, FunctionType});
    }

    void barrier() {
        emit(spv::OpControlBarrier, {Two, Two, Semantics});
    }

    void lane(std::uint32_t result) {
        emit(spv::OpLoad, {Uint, result, Index});
    }

    void end() {
        emit(spv::OpReturn, {});
        emit(spv::OpFunctionEnd, {});
    }

    std::vector<std::uint32_t> words;
};

bool failed = false;

void expect(const char* name, const Module& module, bool rejected, std::span<const std::uint32_t> snapshots = {}, bool unreachableExits = true, std::span<const std::uint32_t> inlined = {}) {
    const auto reason = ShaderRecompiler::SpannedBarrierInDivergentFlow(module.words, snapshots, unreachableExits, inlined);
    if (reason.has_value() == rejected) return;
    std::fprintf(stderr, "%s: expected %s, got %s\n", name, rejected ? "a rejection" : "no rejection", reason ? reason->c_str() : "none");
    failed = true;
}

Module withBarrierScope(Module module, std::uint32_t scope) {
    for (std::size_t cursor = 5u; cursor < module.words.size(); cursor += module.words[cursor] >> 16u) {
        if ((module.words[cursor] & 0xffffu) == spv::OpControlBarrier) module.words[cursor + 1u] = module.words[cursor + 2u] = scope;
    }
    return module;
}

void expectSubgroup(const char* name, const Module& module, bool rejected, std::uint32_t barrier = Three, spv::Scope checked = spv::ScopeSubgroup, std::span<const std::uint32_t> snapshots = {}, std::span<const std::uint32_t> inlined = {}) {
    const auto reason = ShaderRecompiler::SubgroupBarrierInDivergentFlow(withBarrierScope(module, barrier).words, checked, snapshots, inlined);
    if (reason.has_value() == rejected) return;
    std::fprintf(stderr, "%s (subgroup collectives): expected %s, got %s\n", name, rejected ? "a rejection" : "no rejection", reason ? reason->c_str() : "none");
    failed = true;
}

void expectMalformedInstruction(std::uint32_t count) {
    Module module;
    module.words.push_back((count << 16u) | spv::OpNop);
    try {
        static_cast<void>(ShaderRecompiler::SpannedBarrierInDivergentFlow(module.words, {}));
    } catch (const std::runtime_error&) {
        return;
    }
    std::fprintf(stderr, "expected the barrier pre-scan to reject an instruction with word count %u\n", count);
    failed = true;
}

void expectReason(const char* name, const Module& module, const char* part) {
    const auto reason = ShaderRecompiler::SpannedBarrierInDivergentFlow(module.words, {});
    if (reason.has_value() && reason->find(part) != std::string::npos) return;
    std::fprintf(stderr, "%s: expected a rejection naming \"%s\", got %s\n", name, part, reason ? reason->c_str() : "none");
    failed = true;
}

void expectStray(const char* name, const Module& module, bool stray) {
    const auto reason = ShaderRecompiler::SpannedUnreachableOutsideSpecializedSwitch(module.words);
    if (reason.has_value() == stray) return;
    std::fprintf(stderr, "%s: expected %s, got %s\n", name, stray ? "a stray OpUnreachable" : "none", reason ? reason->c_str() : "none");
    failed = true;
}

Module guardedUnreachable(spv::Op selector, bool branchedTo) {
    Module module;
    module.emit(spv::OpTypePointer, {PrivatePointer, spv::StorageClassPrivate, Uint});
    module.emit(spv::OpVariable, {PrivatePointer, Parity, spv::StorageClassPrivate});
    module.emit(selector, {Uint, Selector, 0u});
    module.function(Main);
    module.emit(spv::OpLabel, {First});
    module.lane(First + 1u);
    module.emit(spv::OpULessThan, {Bool, First + 2u, First + 1u, Three});
    module.emit(spv::OpSelectionMerge, {First + 4u, spv::SelectionControlMaskNone});
    module.emit(spv::OpBranchConditional, {First + 2u, First + 3u, First + 4u});
    module.emit(spv::OpLabel, {First + 3u});
    module.emit(spv::OpSelectionMerge, {First + 6u, spv::SelectionControlMaskNone});
    module.emit(spv::OpSwitch, {Selector, First + 5u, 0u, First + 6u, 1u, branchedTo ? First + 5u : First + 6u});
    module.emit(spv::OpLabel, {First + 5u});
    module.emit(spv::OpUnreachable, {});
    module.emit(spv::OpLabel, {First + 6u});
    module.emit(spv::OpBranch, {First + 4u});
    module.emit(spv::OpLabel, {First + 4u});
    module.emit(spv::OpStore, {Parity, Two});
    module.emit(spv::OpBranch, {First + 7u});
    module.emit(spv::OpLabel, {First + 7u});
    module.emit(spv::OpLoopMerge, {First + 10u, First + 9u, spv::LoopControlMaskNone});
    module.emit(spv::OpBranch, {First + 8u});
    module.emit(spv::OpLabel, {First + 8u});
    module.barrier();
    module.emit(spv::OpBranch, {First + 9u});
    module.emit(spv::OpLabel, {First + 9u});
    module.emit(spv::OpLoad, {Uint, First + 11u, Parity});
    module.emit(spv::OpIEqual, {Bool, First + 12u, First + 11u, Two});
    module.emit(spv::OpBranchConditional, {First + 12u, First + 10u, First + 7u});
    module.emit(spv::OpLabel, {First + 10u});
    module.end();
    return module;
}

Module selection(bool perLane) {
    Module module;
    module.function(Main);
    module.emit(spv::OpLabel, {First});
    module.lane(First + 1u);
    module.emit(spv::OpULessThan, {Bool, First + 2u, perLane ? First + 1u : Two, Three});
    module.emit(spv::OpSelectionMerge, {First + 4u, spv::SelectionControlMaskNone});
    module.emit(spv::OpBranchConditional, {First + 2u, First + 3u, First + 4u});
    module.emit(spv::OpLabel, {First + 3u});
    module.barrier();
    module.emit(spv::OpBranch, {First + 4u});
    module.emit(spv::OpLabel, {First + 4u});
    module.barrier();
    module.end();
    return module;
}

Module loop(bool laneExit, bool barrierInSelection) {
    Module module;
    module.function(Main);
    module.emit(spv::OpLabel, {First});
    module.lane(First + 1u);
    module.emit(spv::OpULessThan, {Bool, First + 2u, First + 1u, Three});
    module.emit(spv::OpBranch, {First + 3u});
    module.emit(spv::OpLabel, {First + 3u});
    module.emit(spv::OpLoopMerge, {First + 6u, First + 5u, spv::LoopControlMaskNone});
    module.emit(spv::OpBranch, {First + 4u});
    module.emit(spv::OpLabel, {First + 4u});
    if (barrierInSelection) {
        module.emit(spv::OpSelectionMerge, {First + 8u, spv::SelectionControlMaskNone});
        module.emit(spv::OpBranchConditional, {First + 2u, First + 7u, First + 8u});
        module.emit(spv::OpLabel, {First + 7u});
        module.emit(spv::OpBranch, {First + 8u});
        module.emit(spv::OpLabel, {First + 8u});
    }
    module.barrier();
    module.emit(spv::OpBranch, {First + 5u});
    module.emit(spv::OpLabel, {First + 5u});
    module.emit(spv::OpBranchConditional, {laneExit ? First + 2u : True, First + 3u, First + 6u});
    module.emit(spv::OpLabel, {First + 6u});
    module.end();
    return module;
}

Module call(bool perLane) {
    Module module;
    module.function(Helper);
    module.emit(spv::OpLabel, {First + 10u});
    module.barrier();
    module.end();
    module.function(Main);
    module.emit(spv::OpLabel, {First});
    module.lane(First + 1u);
    module.emit(spv::OpULessThan, {Bool, First + 2u, perLane ? First + 1u : Two, Three});
    module.emit(spv::OpSelectionMerge, {First + 4u, spv::SelectionControlMaskNone});
    module.emit(spv::OpBranchConditional, {First + 2u, First + 3u, First + 4u});
    module.emit(spv::OpLabel, {First + 3u});
    module.emit(spv::OpFunctionCall, {Void, First + 5u, Helper});
    module.emit(spv::OpBranch, {First + 4u});
    module.emit(spv::OpLabel, {First + 4u});
    module.end();
    return module;
}

Module early(bool perLane, spv::Op exit) {
    Module module;
    module.function(Main);
    module.emit(spv::OpLabel, {First});
    module.lane(First + 1u);
    module.emit(spv::OpULessThan, {Bool, First + 2u, perLane ? First + 1u : Two, Three});
    module.emit(spv::OpBranch, {First + 10u});
    module.emit(spv::OpLabel, {First + 10u});
    module.emit(spv::OpLoopMerge, {First + 13u, First + 12u, spv::LoopControlMaskNone});
    module.emit(spv::OpBranch, {First + 11u});
    module.emit(spv::OpLabel, {First + 11u});
    module.emit(spv::OpSelectionMerge, {First + 4u, spv::SelectionControlMaskNone});
    module.emit(spv::OpBranchConditional, {First + 2u, First + 3u, First + 4u});
    module.emit(spv::OpLabel, {First + 3u});
    if (exit == spv::OpReturn) module.emit(spv::OpReturn, {});
    else module.emit(spv::OpBranch, {First + 12u});
    module.emit(spv::OpLabel, {First + 4u});
    module.barrier();
    module.emit(spv::OpBranch, {First + 12u});
    module.emit(spv::OpLabel, {First + 12u});
    module.emit(spv::OpBranchConditional, {True, First + 10u, First + 13u});
    module.emit(spv::OpLabel, {First + 13u});
    module.end();
    return module;
}

Module unmergedContinue(bool perLane) {
    Module module;
    module.function(Main);
    module.emit(spv::OpLabel, {First});
    module.lane(First + 1u);
    module.emit(spv::OpULessThan, {Bool, First + 2u, perLane ? First + 1u : Two, Three});
    module.emit(spv::OpBranch, {First + 10u});
    module.emit(spv::OpLabel, {First + 10u});
    module.emit(spv::OpLoopMerge, {First + 13u, First + 12u, spv::LoopControlMaskNone});
    module.emit(spv::OpBranch, {First + 11u});
    module.emit(spv::OpLabel, {First + 11u});
    module.emit(spv::OpBranchConditional, {First + 2u, First + 12u, First + 14u});
    module.emit(spv::OpLabel, {First + 14u});
    module.barrier();
    module.emit(spv::OpBranch, {First + 12u});
    module.emit(spv::OpLabel, {First + 12u});
    module.emit(spv::OpBranchConditional, {True, First + 10u, First + 13u});
    module.emit(spv::OpLabel, {First + 13u});
    module.end();
    return module;
}

Module joined(const std::function<void(Module&)>& condition) {
    Module module;
    module.function(Main);
    module.emit(spv::OpLabel, {First});
    module.emit(spv::OpVariable, {FunctionPointer, First + 20u, spv::StorageClassFunction});
    module.lane(First + 1u);
    condition(module);
    module.emit(spv::OpSelectionMerge, {First + 9u, spv::SelectionControlMaskNone});
    module.emit(spv::OpBranchConditional, {First + 8u, First + 7u, First + 9u});
    module.emit(spv::OpLabel, {First + 7u});
    module.barrier();
    module.emit(spv::OpBranch, {First + 9u});
    module.emit(spv::OpLabel, {First + 9u});
    module.end();
    return module;
}

void laneSplit(Module& module, std::uint32_t merge) {
    module.emit(spv::OpULessThan, {Bool, First + 2u, First + 1u, Three});
    module.emit(spv::OpSelectionMerge, {merge, spv::SelectionControlMaskNone});
    module.emit(spv::OpBranchConditional, {First + 2u, First + 3u, merge});
    module.emit(spv::OpLabel, {First + 3u});
}

enum class Region { Add, Switch };
enum class After { GuardOnResult, GuardOnWorkgroupLoad, Barrier };

void region(Module& module, Region kind, std::uint32_t value, std::uint32_t result, std::uint32_t blocks) {
    if (kind == Region::Add) {
        module.emit(spv::OpIAdd, {Uint, result, value, Three});
        return;
    }
    module.emit(spv::OpSelectionMerge, {blocks + 2u, spv::SelectionControlMaskNone});
    module.emit(spv::OpSwitch, {value, blocks, 0u, blocks + 1u});
    module.emit(spv::OpLabel, {blocks});
    module.emit(spv::OpUnreachable, {});
    module.emit(spv::OpLabel, {blocks + 1u});
    module.emit(spv::OpBranch, {blocks + 2u});
    module.emit(spv::OpLabel, {blocks + 2u});
    module.emit(spv::OpPhi, {Uint, result, Three, blocks + 1u});
}

Module outlining(bool outlined, bool perLane, Region kind, After after) {
    Module module;
    if (outlined) {
        module.emit(spv::OpTypeFunction, {UintFunctionType, Uint, Uint});
        module.emit(spv::OpFunction, {Uint, Outlined, spv::FunctionControlDontInlineMask, UintFunctionType});
        module.emit(spv::OpFunctionParameter, {Uint, First + 50u});
        module.emit(spv::OpLabel, {First + 51u});
        region(module, kind, First + 50u, First + 55u, First + 52u);
        module.emit(spv::OpReturnValue, {First + 55u});
        module.emit(spv::OpFunctionEnd, {});
    }
    module.function(Main);
    module.emit(spv::OpLabel, {First});
    module.lane(First + 1u);
    module.emit(spv::OpIAdd, {Uint, First + 30u, Two, Three});
    if (after == After::GuardOnWorkgroupLoad) {
        module.emit(spv::OpAccessChain, {WorkgroupPointer, First + 70u, Exchange, Two});
        module.emit(spv::OpStore, {First + 70u, Three});
        module.barrier();
    }
    const auto value = perLane ? First + 1u : First + 30u;
    if (outlined) module.emit(spv::OpFunctionCall, {Uint, First + 40u, Outlined, value});
    else region(module, kind, value, First + 40u, First + 41u);
    if (after == After::Barrier) {
        module.barrier();
        module.end();
        return module;
    }
    auto guard = First + 40u;
    if (after == After::GuardOnWorkgroupLoad) {
        module.emit(spv::OpLoad, {Uint, First + 71u, First + 70u});
        guard = First + 71u;
    }
    module.emit(spv::OpULessThan, {Bool, First + 60u, guard, Three});
    module.emit(spv::OpSelectionMerge, {First + 62u, spv::SelectionControlMaskNone});
    module.emit(spv::OpBranchConditional, {First + 60u, First + 61u, First + 62u});
    module.emit(spv::OpLabel, {First + 61u});
    module.barrier();
    module.emit(spv::OpBranch, {First + 62u});
    module.emit(spv::OpLabel, {First + 62u});
    module.end();
    return module;
}

void expectOutlined(const std::string& name, bool perLane, Region kind, After after, bool rejected, bool unreachableExits = true) {
    const std::uint32_t inlined[] = {Outlined};
    expect((name + ", inline").c_str(), outlining(false, perLane, kind, after), rejected, {}, unreachableExits);
    expect((name + ", outlined").c_str(), outlining(true, perLane, kind, after), rejected, {}, unreachableExits, inlined);
}

}

int main() {
    expectMalformedInstruction(0u);
    expectMalformedInstruction(2u);
    expect("a barrier under a lane comparison", selection(true), true);
    expectReason("a barrier under a lane comparison names the built-in", selection(true), "the branch at the end of block %100 on %102 decides it, and %102 comes from a load of the LocalInvocationIndex built-in");
    expectReason("a barrier under a phi joining a per-lane selection names the phi", joined([](Module& module) {
        laneSplit(module, First + 4u);
        module.emit(spv::OpBranch, {First + 4u});
        module.emit(spv::OpLabel, {First + 4u});
        module.emit(spv::OpPhi, {Bool, First + 8u, True, First + 3u, True, First});
    }), "comes from a phi of block %104, where divergent flow merges");
    expectReason("a barrier under a variable stored on one side of a per-lane selection names the store's block", joined([](Module& module) {
        module.emit(spv::OpStore, {First + 20u, Two});
        laneSplit(module, First + 4u);
        module.emit(spv::OpStore, {First + 20u, Three});
        module.emit(spv::OpBranch, {First + 4u});
        module.emit(spv::OpLabel, {First + 4u});
        module.emit(spv::OpLoad, {Uint, First + 5u, First + 20u});
        module.emit(spv::OpIEqual, {Bool, First + 8u, First + 5u, Two});
    }), "comes from a load of %120, which is stored in divergent flow in block %103");
    expectReason("a barrier under a variable stored a lane value names the value's root", joined([](Module& module) {
        module.emit(spv::OpStore, {First + 20u, First + 1u});
        module.emit(spv::OpLoad, {Uint, First + 5u, First + 20u});
        module.emit(spv::OpIEqual, {Bool, First + 8u, First + 5u, Two});
    }), "comes from a load of %120, which is stored %101, which comes from a load of the LocalInvocationIndex built-in");
    expectReason("a barrier under an atomic result names the atomic", joined([](Module& module) {
        module.emit(spv::OpAccessChain, {WorkgroupPointer, First + 5u, Exchange, Two});
        module.emit(spv::OpAtomicIAdd, {Uint, First + 6u, First + 5u, Two, Semantics, Three});
        module.emit(spv::OpIEqual, {Bool, First + 8u, First + 6u, Two});
    }), "comes from an atomic or subgroup instruction");
    expectReason("a barrier under a workgroup word read after a store names the unfenced load", joined([](Module& module) {
        module.emit(spv::OpAccessChain, {WorkgroupPointer, First + 5u, Exchange, Two});
        module.emit(spv::OpStore, {First + 5u, Three});
        module.emit(spv::OpLoad, {Uint, First + 6u, First + 5u});
        module.emit(spv::OpIEqual, {Bool, First + 8u, First + 6u, Two});
    }), "with no barrier before the load");
    expect("a barrier under a constant comparison", selection(false), false);
    expect("a barrier in a loop a lane value leaves", loop(true, false), true);
    expect("a barrier in a uniform loop after a per-lane selection", loop(false, true), false);
    expect("a call reaching a barrier under a lane comparison", call(true), true);
    expect("a barrier after a per-lane return", early(true, spv::OpReturn), true);
    expect("a barrier after a per-lane continue", early(true, spv::OpBranch), true);
    expect("a barrier after a uniform return", early(false, spv::OpReturn), false);
    expect("a barrier after a per-lane continue without a selection merge", unmergedContinue(true), true);
    expect("a barrier after a uniform continue without a selection merge", unmergedContinue(false), false);
    expect("a call reaching a barrier under a constant comparison", call(false), false);
    expect("a barrier under a phi joining a per-lane selection", joined([](Module& module) {
        laneSplit(module, First + 4u);
        module.emit(spv::OpBranch, {First + 4u});
        module.emit(spv::OpLabel, {First + 4u});
        module.emit(spv::OpPhi, {Bool, First + 8u, True, First + 3u, True, First});
    }), true);
    expect("a barrier under a variable stored on one side of a per-lane selection", joined([](Module& module) {
        module.emit(spv::OpStore, {First + 20u, Two});
        laneSplit(module, First + 4u);
        module.emit(spv::OpStore, {First + 20u, Three});
        module.emit(spv::OpBranch, {First + 4u});
        module.emit(spv::OpLabel, {First + 4u});
        module.emit(spv::OpLoad, {Uint, First + 5u, First + 20u});
        module.emit(spv::OpIEqual, {Bool, First + 8u, First + 5u, Two});
    }), true);
    expect("a barrier under an atomic result", joined([](Module& module) {
        module.emit(spv::OpAccessChain, {WorkgroupPointer, First + 5u, Exchange, Two});
        module.emit(spv::OpAtomicIAdd, {Uint, First + 6u, First + 5u, Two, Semantics, Three});
        module.emit(spv::OpIEqual, {Bool, First + 8u, First + 6u, Two});
    }), true);
    expect("a barrier under a workgroup word read at a uniform index", joined([](Module& module) {
        module.emit(spv::OpAccessChain, {WorkgroupPointer, First + 5u, Exchange, Two});
        module.emit(spv::OpLoad, {Uint, First + 6u, First + 5u});
        module.emit(spv::OpIEqual, {Bool, First + 8u, First + 6u, Two});
    }), false);
    expect("a barrier under a workgroup word read at a uniform index after a store", joined([](Module& module) {
        module.emit(spv::OpAccessChain, {WorkgroupPointer, First + 5u, Exchange, Two});
        module.emit(spv::OpStore, {First + 5u, Three});
        module.emit(spv::OpLoad, {Uint, First + 6u, First + 5u});
        module.emit(spv::OpIEqual, {Bool, First + 8u, First + 6u, Two});
    }), true);
    expect("a barrier under a workgroup word read at a uniform index after a store and a barrier", joined([](Module& module) {
        module.emit(spv::OpAccessChain, {WorkgroupPointer, First + 5u, Exchange, Two});
        module.emit(spv::OpStore, {First + 5u, Three});
        module.barrier();
        module.emit(spv::OpLoad, {Uint, First + 6u, First + 5u});
        module.emit(spv::OpIEqual, {Bool, First + 8u, First + 6u, Two});
    }), false);
    expect("a barrier under a workgroup word read at a uniform index after a store on one path past the barrier", joined([](Module& module) {
        module.emit(spv::OpAccessChain, {WorkgroupPointer, First + 5u, Exchange, Two});
        module.barrier();
        module.emit(spv::OpSelectionMerge, {First + 4u, spv::SelectionControlMaskNone});
        module.emit(spv::OpBranchConditional, {True, First + 3u, First + 4u});
        module.emit(spv::OpLabel, {First + 3u});
        module.emit(spv::OpStore, {First + 5u, Three});
        module.emit(spv::OpBranch, {First + 4u});
        module.emit(spv::OpLabel, {First + 4u});
        module.emit(spv::OpLoad, {Uint, First + 6u, First + 5u});
        module.emit(spv::OpIEqual, {Bool, First + 8u, First + 6u, Two});
    }), true);
    expect("a barrier under a buffer word read at a uniform index", joined([](Module& module) {
        module.emit(spv::OpLoad, {Uint, First + 6u, Storage});
        module.emit(spv::OpIEqual, {Bool, First + 8u, First + 6u, Two});
    }), false);
    expect("a barrier under a buffer word read at a uniform index after a store through a device address", joined([](Module& module) {
        module.emit(spv::OpConvertUToPtr, {PhysicalPointer, First + 10u, Two});
        module.emit(spv::OpStore, {First + 10u, Three});
        module.emit(spv::OpLoad, {Uint, First + 6u, Storage});
        module.emit(spv::OpIEqual, {Bool, First + 8u, First + 6u, Two});
    }), true);
    expect("a barrier under a workgroup word read at a lane index", joined([](Module& module) {
        module.emit(spv::OpAccessChain, {WorkgroupPointer, First + 5u, Exchange, First + 1u});
        module.emit(spv::OpLoad, {Uint, First + 6u, First + 5u});
        module.emit(spv::OpIEqual, {Bool, First + 8u, First + 6u, Two});
    }), true);
    const auto ballotAny = [](std::uint32_t scope) {
        return joined([scope](Module& module) {
            module.emit(spv::OpULessThan, {Bool, First + 2u, First + 1u, Three});
            module.emit(spv::OpGroupNonUniformBallot, {Uint4, First + 5u, scope, First + 2u});
            module.emit(spv::OpCompositeExtract, {Uint, First + 6u, First + 5u, 0u});
            module.emit(spv::OpINotEqual, {Bool, First + 8u, First + 6u, Two});
        });
    };
    expect("a barrier under a subgroup ballot of a lane comparison", ballotAny(Three), true);
    expectSubgroup("a barrier under a subgroup ballot of a lane comparison", ballotAny(Three), false);
    expectSubgroup("a barrier under a workgroup-scope ballot of a lane comparison", ballotAny(Two), true);
    expectSubgroup("a barrier under a lane comparison", selection(true), true);
    expectSubgroup("a barrier in a loop a lane value leaves", loop(true, false), true);
    const auto shuffled = [](std::uint32_t index) {
        return joined([index](Module& module) {
            module.emit(spv::OpGroupNonUniformShuffle, {Uint, First + 6u, Three, First + 1u, index});
            module.emit(spv::OpIEqual, {Bool, First + 8u, First + 6u, Two});
        });
    };
    expectSubgroup("a barrier under a shuffle from a uniform invocation", shuffled(Two), false);
    expectSubgroup("a barrier under a shuffle from a per-lane invocation", shuffled(First + 1u), true);
    const auto lowestBit = [](bool perLane) {
        return joined([perLane](Module& module) {
            const auto word = perLane ? First + 1u : Two;
            module.emit(spv::OpCompositeConstruct, {Uint4, First + 5u, word, word, word, word});
            module.emit(spv::OpGroupNonUniformBallotFindLSB, {Uint, First + 6u, Three, First + 5u});
            module.emit(spv::OpIEqual, {Bool, First + 8u, First + 6u, Two});
        });
    };
    expectSubgroup("a barrier under the lowest bit of a uniform mask", lowestBit(false), false);
    expectSubgroup("a barrier under the lowest bit of a per-lane mask", lowestBit(true), true);
    const auto counted = [](bool perLane) {
        return joined([perLane](Module& module) {
            const auto word = perLane ? First + 1u : Two;
            module.emit(spv::OpCompositeConstruct, {Uint4, First + 5u, word, word, word, word});
            module.emit(spv::OpGroupNonUniformBallotBitCount, {Uint, First + 6u, Three, spv::GroupOperationReduce, First + 5u});
            module.emit(spv::OpIEqual, {Bool, First + 8u, First + 6u, Two});
        });
    };
    expectSubgroup("a barrier under the bit count of a uniform mask", counted(false), false);
    expectSubgroup("a barrier under the bit count of a per-lane mask", counted(true), true);
    const auto summed = [](spv::GroupOperation operation) {
        return joined([operation](Module& module) {
            module.emit(spv::OpGroupNonUniformIAdd, {Uint, First + 6u, Three, static_cast<std::uint32_t>(operation), First + 1u});
            module.emit(spv::OpIEqual, {Bool, First + 8u, First + 6u, Two});
        });
    };
    expectSubgroup("a barrier under a subgroup sum", summed(spv::GroupOperationReduce), false);
    expectSubgroup("a barrier under a subgroup prefix sum", summed(spv::GroupOperationExclusiveScan), true);
    expectSubgroup("a workgroup barrier under a lane comparison, checking subgroup barriers", selection(true), false, Two);
    expectSubgroup("a workgroup barrier under a lane comparison, checking workgroup barriers", selection(true), true, Two, spv::ScopeWorkgroup);
    expectSubgroup("a call reaching a workgroup barrier under a lane comparison, checking subgroup barriers", call(true), false, Two);
    expectSubgroup("a call reaching a subgroup barrier under a lane comparison", call(true), true);
    expectSubgroup("a workgroup barrier under a subgroup ballot in a workgroup of one subgroup", ballotAny(Three), false, Two, spv::ScopeWorkgroup);
    const std::uint32_t listedSnapshot[] = {Snapshot};
    const std::uint32_t listedWritable[] = {Writable};
    const auto snapshotRead = [](std::uint32_t variable) {
        return [variable](Module& module) {
            module.emit(spv::OpConvertUToPtr, {PhysicalPointer, First + 10u, Two});
            module.emit(spv::OpStore, {First + 10u, Three});
            module.emit(spv::OpLoad, {Uint, First + 6u, variable});
            module.emit(spv::OpIEqual, {Bool, First + 8u, First + 6u, Two});
        };
    };
    expect("a barrier under a listed snapshot word read at a uniform index after a device-address store", joined(snapshotRead(Snapshot)), false, listedSnapshot);
    expect("a barrier under an unlisted snapshot word read at a uniform index after a device-address store", joined(snapshotRead(Snapshot)), true);
    expect("a barrier under a listed word of a writable buffer", joined(snapshotRead(Writable)), true, listedWritable);
    expect("a barrier under a snapshot list naming another buffer", joined(snapshotRead(Writable)), true, listedSnapshot);
    expect("a barrier under a listed snapshot word read at a lane index", joined([](Module& module) {
        module.emit(spv::OpConvertUToPtr, {PhysicalPointer, First + 10u, Two});
        module.emit(spv::OpStore, {First + 10u, Three});
        module.emit(spv::OpAccessChain, {StoragePointer, First + 5u, Snapshot, First + 1u});
        module.emit(spv::OpLoad, {Uint, First + 6u, First + 5u});
        module.emit(spv::OpIEqual, {Bool, First + 8u, First + 6u, Two});
    }), true, listedSnapshot);
    const auto snapshotsFor = [&](const char* optOut) {
        return ShaderRecompiler::SpannedSnapshotLoadsEnabled(optOut) ? std::span<const std::uint32_t>(listedSnapshot) : std::span<const std::uint32_t>();
    };
    expect("a barrier under a snapshot word read at a uniform index with the default", joined(snapshotRead(Snapshot)), false, snapshotsFor(nullptr));
    expect("a barrier under a snapshot word read at a uniform index with the opt-out set", joined(snapshotRead(Snapshot)), true, snapshotsFor("1"));
    expectSubgroup("a barrier under a listed snapshot word read at a uniform index after a device-address store", joined(snapshotRead(Snapshot)), false, Three, spv::ScopeSubgroup, listedSnapshot);
    expectSubgroup("a barrier under an unlisted snapshot word read at a uniform index after a device-address store", joined(snapshotRead(Snapshot)), true);
    expectSubgroup("a barrier under a listed word of a writable buffer", joined(snapshotRead(Writable)), true, Three, spv::ScopeSubgroup, listedWritable);
    const auto guarded = guardedUnreachable(spv::OpSpecConstant, false);
    expect("a barrier in a loop on a private word stored after a per-lane guard holding an OpUnreachable, counted as an exit", guarded, true);
    expect("a barrier in a loop on a private word stored after a per-lane guard holding an OpUnreachable, not counted as an exit", guarded, false, {}, false);
    expect("a barrier after a per-lane return with OpUnreachable not counted as an exit", early(true, spv::OpReturn), true, {}, false);
    expectStray("an OpUnreachable only reached as the default of a specialization-constant switch", guarded, false);
    expectStray("an OpUnreachable reached as the default of a constant switch", guardedUnreachable(spv::OpConstant, false), true);
    expectStray("an OpUnreachable also reached as a case of a specialization-constant switch", guardedUnreachable(spv::OpSpecConstant, true), true);
    expectOutlined("a barrier under a uniform value computed by a region", false, Region::Add, After::GuardOnResult, false);
    expectOutlined("a barrier under a per-lane value computed by a region", true, Region::Add, After::GuardOnResult, true);
    expectOutlined("a barrier under a uniform switch region whose default is an OpUnreachable", false, Region::Switch, After::GuardOnResult, false);
    expectOutlined("a barrier after a per-lane switch region whose default is an OpUnreachable, counted as an exit", true, Region::Switch, After::Barrier, true);
    expectOutlined("a barrier after a per-lane switch region whose default is an OpUnreachable, not counted as an exit", true, Region::Switch, After::Barrier, false, false);
    expectOutlined("a barrier under a workgroup word stored, fenced, and read after a region", false, Region::Add, After::GuardOnWorkgroupLoad, false);
    expect("a barrier under a uniform value computed by a helper the check does not inline", outlining(true, false, Region::Add, After::GuardOnResult), true);
    expect("a barrier after a per-lane switch helper the check does not inline", outlining(true, true, Region::Switch, After::Barrier), false);
    expect("a barrier under a fenced workgroup word read after a helper the check does not inline", outlining(true, false, Region::Add, After::GuardOnWorkgroupLoad), true);
    return failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
