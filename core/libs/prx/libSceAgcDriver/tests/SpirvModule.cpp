#include "SpirvBackend/SpirvIdTable.hpp"
#include "SpirvBackend/SpirvModule.hpp"
#include "SpirvBackend/SpirvSpecialization.hpp"
#include "Recompiler.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <initializer_list>
#include <iterator>
#include <map>
#include <new>
#include <set>
#include <stdexcept>
#include <string>
#include <spirv/unified1/GLSL.std.450.h>
#include <spirv/unified1/NonSemanticDebugPrintf.h>
#include <spirv/unified1/OpenCLDebugInfo100.h>
#include <spirv/unified1/spirv.hpp>
#include <utility>
#include <vector>

using namespace ShaderRecompiler;

namespace {

int failures = 0;
std::size_t allocations = 0;

void check(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", what);
        ++failures;
    }
}

}

void* operator new(std::size_t bytes) {
    ++allocations;
    if (void* memory = std::malloc(bytes != 0u ? bytes : 1u)) return memory;
    throw std::bad_alloc();
}

void operator delete(void* memory) noexcept { std::free(memory); }

void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }

namespace {

std::map<std::uint32_t, std::size_t> opcodeCounts(const std::vector<std::uint32_t>& words) {
    std::map<std::uint32_t, std::size_t> counts;
    std::size_t offset = 5;
    while (offset < words.size()) {
        const auto header = words[offset];
        const auto wordCount = header >> spv::WordCountShift;
        if (wordCount == 0 || offset + wordCount > words.size()) {
            return counts;
        }
        ++counts[header & 0xffffu];
        offset += wordCount;
    }
    return counts;
}

std::size_t declared(const SpirvModule& module, std::uint32_t opcode) {
    const auto counts = opcodeCounts(module.Finalize());
    const auto found = counts.find(opcode);
    return found == counts.end() ? 0 : found->second;
}

void testIdTableForgetsClearedIds() {
    SpirvIdTable<std::uint32_t> table;
    const auto holds = [&](std::uint32_t id, std::uint32_t value) {
        const auto* found = table.Find(id);
        return found != nullptr && *found == value;
    };
    check(table.Empty() && !table.Contains(7u), "a new id table holds an id");
    check(table.Emplace(7u, 70u), "an id table refused a new id");
    check(!table.Emplace(7u, 71u) && holds(7u, 70u), "an id table replaced a value it already holds");
    table.Set(7u, 72u);
    check(holds(7u, 72u) && !table.Contains(6u) && !table.Contains(8u), "an id table mixed up its ids");
    table.Clear();
    check(table.Empty() && !table.Contains(7u), "a cleared id table still holds an id");
    check(table.Emplace(7u, 73u) && holds(7u, 73u) && !table.Empty(), "a cleared id table refused an id");
}

void testDecorationLookupFollowsItsTarget() {
    SpirvModule module;
    const auto decorationKey = [&](std::uint32_t id) {
        std::vector<std::uint32_t> key;
        module.AppendDecorationKey(id, key);
        return key;
    };
    const auto first = module.AllocateId();
    const auto second = module.AllocateId();
    const auto plain = module.AllocateId();
    module.AddAnnotation(spv::OpDecorate, first, spv::DecorationNonUniform);
    check(module.Decorated(first, spv::DecorationNonUniform), "a decoration was not found on its target");
    check(!module.Decorated(second, spv::DecorationNonUniform), "a decoration was found on another target");
    module.AddAnnotation(spv::OpDecorate, second, spv::DecorationNoContraction);
    module.AddAnnotation(spv::OpDecorate, first, spv::DecorationNoContraction);
    module.AddAnnotation(spv::OpDecorate, second, spv::DecorationNonUniform);
    module.AddAnnotation(spv::OpDecorate, second, spv::DecorationNonUniform);
    check(module.Decorated(first, spv::DecorationNoContraction) && module.Decorated(first, spv::DecorationNonUniform), "a second decoration hid the first one");
    check(decorationKey(first) == decorationKey(second), "the order or a repeat of decorations changed the key");
    check(decorationKey(first) != decorationKey(plain), "a decorated and a plain id share a key");
    const std::array removed{first};
    module.RemoveDecorationsAndNames(removed);
    check(!module.Decorated(first, spv::DecorationNonUniform) && decorationKey(first) == decorationKey(plain), "a removed target kept its decorations");
    check(module.Decorated(second, spv::DecorationNonUniform), "removing one target dropped the decorations of another");
}

void testRepeatedTypesShareOneId() {
    SpirvModule module;
    const auto first = module.Type(spv::OpTypeInt, 32u, 0u);
    const auto second = module.Type(spv::OpTypeInt, 32u, 0u);
    check(first == second, "a repeated OpTypeInt 32 0 returned a different id");
    check(declared(module, spv::OpTypeInt) == 1, "a repeated OpTypeInt 32 0 was declared more than once");
    check(module.Type(spv::OpTypeVoid) == module.Type(spv::OpTypeVoid), "a repeated OpTypeVoid returned a different id");
    check(declared(module, spv::OpTypeVoid) == 1, "OpTypeVoid was not declared exactly once");
    check(module.Type(spv::OpTypeBool) == module.Type(spv::OpTypeBool), "a repeated OpTypeBool returned a different id");
    check(module.Type(spv::OpTypeFloat, 32u) == module.Type(spv::OpTypeFloat, 32u), "a repeated OpTypeFloat 32 returned a different id");
    check(declared(module, spv::OpTypeFloat) == 1, "OpTypeFloat was not declared exactly once");
}

void testOperandShapesDoNotCollide() {
    SpirvModule module;
    const auto oneWord = module.Type(spv::OpTypeInt, 32u);
    const auto twoWords = module.Type(spv::OpTypeInt, 32u, 0u);
    check(oneWord != twoWords, "OpTypeInt with one operand collided with OpTypeInt with two");
    check(declared(module, spv::OpTypeInt) == 2, "the two OpTypeInt shapes were not both declared");
    const auto voidType = module.Type(spv::OpTypeVoid);
    const auto boolType = module.Type(spv::OpTypeBool);
    check(voidType != boolType, "OpTypeVoid collided with OpTypeBool");
    check(module.Type(spv::OpTypeInt, 32u, 0u) != module.Type(spv::OpTypeInt, 32u, 1u), "unsigned and signed OpTypeInt 32 collided");
    check(module.Type(spv::OpTypeInt, 32u, 0u) != module.Type(spv::OpTypeInt, 64u, 0u), "OpTypeInt 32 collided with OpTypeInt 64");
    check(module.Type(spv::OpTypeFloat, 32u) != module.Type(spv::OpTypeFloat, 64u), "OpTypeFloat 32 collided with OpTypeFloat 64");
}

void testOperandKindsAgree() {
    SpirvModule module;
    const auto fromUnsigned = module.Type(spv::OpTypeInt, 32u, 0u);
    const auto fromSigned = module.Type(spv::OpTypeInt, static_cast<std::int32_t>(32), static_cast<std::int32_t>(0));
    check(fromUnsigned == fromSigned, "OpTypeInt disagreed between unsigned and signed operands");
    const auto typeU32 = module.Type(spv::OpTypeInt, 32u, 0u);
    const auto fromEnum = module.Type(spv::OpTypePointer, spv::StorageClassFunction, typeU32);
    const auto fromWord = module.Type(spv::OpTypePointer, static_cast<std::uint32_t>(spv::StorageClassFunction), typeU32);
    check(fromEnum == fromWord, "OpTypePointer disagreed between enum and integer operands");
    check(fromEnum == module.Type(spv::OpTypePointer, spv::StorageClassFunction, typeU32), "a repeated enum-operand OpTypePointer returned a different id");
    check(declared(module, spv::OpTypePointer) == 1, "OpTypePointer was not declared exactly once");
}

void testDecoratedTypesStayDistinct() {
    SpirvModule module;
    const auto typeU32 = module.Type(spv::OpTypeInt, 32u, 0u);
    const auto plain = module.Type(spv::OpTypeRuntimeArray, typeU32);
    const auto decorated = module.DecoratedType(spv::OpTypeRuntimeArray, {{spv::OpDecorate, {spv::DecorationArrayStride, 4u}}}, typeU32);
    check(plain != decorated, "a plain OpTypeRuntimeArray collided with the decorated one");
    check(decorated == module.DecoratedType(spv::OpTypeRuntimeArray, {{spv::OpDecorate, {spv::DecorationArrayStride, 4u}}}, typeU32), "a repeated decorated type returned a different id");
    check(declared(module, spv::OpTypeRuntimeArray) == 2, "the plain and decorated OpTypeRuntimeArray were not both declared");
}

void testConstantsShareOneId() {
    SpirvModule module;
    const auto typeU32 = module.Type(spv::OpTypeInt, 32u, 0u);
    const auto typeBool = module.Type(spv::OpTypeBool);
    check(module.Constant(spv::OpConstant, typeU32, 0u) == module.Constant(spv::OpConstant, typeU32, 0u), "a repeated OpConstant 0 returned a different id");
    check(module.Constant(spv::OpConstant, typeU32, 0u) != module.Constant(spv::OpConstant, typeU32, 1u), "OpConstant 0 collided with OpConstant 1");
    check(module.Constant(spv::OpConstant, typeU32, 1000u) != module.Constant(spv::OpConstant, typeU32, 0u), "OpConstant 1000 collided with OpConstant 0");
    check(module.Constant(spv::OpConstantTrue, typeBool) == module.Constant(spv::OpConstantTrue, typeBool), "a repeated OpConstantTrue returned a different id");
    check(module.Constant(spv::OpConstantTrue, typeBool) != module.Constant(spv::OpConstantFalse, typeBool), "OpConstantTrue collided with OpConstantFalse");
    check(declared(module, spv::OpConstant) == 3, "OpConstant was not declared once per distinct value");
    check(declared(module, spv::OpConstantTrue) == 1, "OpConstantTrue was not declared exactly once");
    const auto signedId = module.Constant(spv::OpConstant, module.Type(spv::OpTypeInt, 32u, 1u), static_cast<std::uint32_t>(-1));
    check(signedId != 0, "a signed OpConstant produced a zero id");
}

void testOperandFreeConstantsShareOneId() {
    SpirvModule module;
    const auto typeBool = module.Type(spv::OpTypeBool);
    const auto typeVoid = module.Type(spv::OpTypeVoid);
    check(module.Constant(spv::OpConstantTrue, typeBool) == module.Constant(spv::OpConstantTrue, typeBool), "a repeated OpConstantTrue returned a different id");
    check(module.Constant(spv::OpConstantTrue, typeBool) != module.Constant(spv::OpConstantFalse, typeBool), "OpConstantTrue collided with OpConstantFalse");
    check(module.Constant(spv::OpConstantTrue, typeVoid) != module.Constant(spv::OpConstantTrue, typeBool), "OpConstantTrue of different types collided");
    check(declared(module, spv::OpConstantTrue) == 2, "OpConstantTrue was not declared once per type");
    check(declared(module, spv::OpConstantFalse) == 1, "OpConstantFalse was not declared exactly once");
    check(module.Type(spv::OpTypeVoid) == typeVoid, "a repeated operand-free type returned a different id");
}

void testIdsSurviveInterleavedAllocation() {
    SpirvModule module;
    const auto typeU32 = module.Type(spv::OpTypeInt, 32u, 0u);
    const auto constant = module.Constant(spv::OpConstant, typeU32, 4u);
    for (int i = 0; i < 8; ++i) {
        check(module.AllocateId() != 0, "AllocateId returned zero");
        check(module.Type(spv::OpTypeInt, 32u, 0u) == typeU32, "a memoized type changed id after AllocateId");
        check(module.Constant(spv::OpConstant, typeU32, 4u) == constant, "a memoized constant changed id after AllocateId");
    }
}

void testModulesAreIndependent() {
    SpirvModule first;
    SpirvModule second;
    const auto firstId = first.Type(spv::OpTypeInt, 32u, 0u);
    const auto secondId = second.Type(spv::OpTypeInt, 32u, 0u);
    check(firstId == 1, "the first id of a fresh module was not 1");
    check(secondId == 1, "a second module did not start its ids from 1");
    first.Type(spv::OpTypeVoid);
    check(second.Type(spv::OpTypeInt, 32u, 0u) == secondId, "a second module's ids moved when the first module was used");
}

void testIdsStayUniqueBeyondCacheCapacity() {
    SpirvModule module;
    const auto typeU32 = module.Type(spv::OpTypeInt, 32u, 0u);
    std::vector<std::uint32_t> ids;
    ids.reserve(4096);
    for (std::uint32_t value = 0; value < 4096; ++value) {
        ids.push_back(module.Constant(spv::OpConstant, typeU32, value));
    }
    const std::set<std::uint32_t> distinct(ids.begin(), ids.end());
    check(distinct.size() == ids.size(), "distinct constants shared an id once the cache was overrun");
    for (std::uint32_t value = 0; value < 4096; ++value) {
        if (module.Constant(spv::OpConstant, typeU32, value) != ids[value]) {
            std::fprintf(stderr, "constant %u changed id after the cache was overrun\n", value);
            ++failures;
            break;
        }
    }
    std::uint32_t largest = 0;
    for (const auto id : distinct) {
        largest = largest < id ? id : largest;
    }
    const auto first = ids.front();
    check(largest - first + 1 == distinct.size(), "the constant ids were not contiguous, so some were never declared");
    check(first > typeU32, "a constant was numbered before the type it uses");
}

void testSelectTreeOverSpecializedFormatFolds() {
    constexpr std::uint32_t Entries = 78u;
    const auto entry = [](std::uint32_t index) { return index < Entries ? 0x100u + (index / 2u) * 7u : 0u; };
    for (std::uint32_t format = 0; format < 128u; ++format) {
        SpirvModule module;
        module.EmitCapability(spv::CapabilityShader);
        const auto typeVoid = module.Type(spv::OpTypeVoid);
        const auto typeBool = module.Type(spv::OpTypeBool);
        const auto typeU32 = module.Type(spv::OpTypeInt, 32u, 0u);
        const auto zero = module.Constant(spv::OpConstant, typeU32, 0u);
        const auto word3 = module.Constant(spv::OpConstant, typeU32, (format << 12u) | 0xfacu);
        const auto typePrivatePtr = module.Type(spv::OpTypePointer, spv::StorageClassPrivate, typeU32);
        const auto typeFunction = module.Type(spv::OpTypeFunction, typeVoid);
        const auto output = module.DefineGlobalVariable(typePrivatePtr, spv::StorageClassPrivate);
        const auto mainId = module.AllocateId();
        module.AddFunction(spv::OpFunction, typeVoid, mainId, spv::FunctionControlMaskNone, typeFunction);
        module.AddFunction(spv::OpLabel, module.AllocateId());
        const auto field = module.AllocateId();
        module.AddFunction(spv::OpBitFieldUExtract, typeU32, field, word3, module.Constant(spv::OpConstant, typeU32, 12u), module.Constant(spv::OpConstant, typeU32, 7u));
        std::vector<std::uint32_t> odd;
        for (std::uint32_t span = 1u; span < Entries; span <<= 1u) {
            const auto masked = module.AllocateId();
            module.AddFunction(spv::OpBitwiseAnd, typeU32, masked, field, module.Constant(spv::OpConstant, typeU32, span));
            const auto set = module.AllocateId();
            module.AddFunction(spv::OpINotEqual, typeBool, set, masked, zero);
            odd.push_back(set);
        }
        std::vector<std::uint32_t> values;
        for (std::uint32_t index = 0; index < (1u << odd.size()); ++index) values.push_back(module.Constant(spv::OpConstant, typeU32, entry(index)));
        for (const auto condition : odd) {
            std::vector<std::uint32_t> halves;
            for (std::size_t pair = 0; pair < values.size(); pair += 2u) {
                if (values[pair] == values[pair + 1u]) {
                    halves.push_back(values[pair]);
                    continue;
                }
                const auto chosen = module.AllocateId();
                module.AddFunction(spv::OpSelect, typeU32, chosen, condition, values[pair + 1u], values[pair]);
                halves.push_back(chosen);
            }
            values = std::move(halves);
        }
        module.AddFunction(spv::OpStore, output, values.front());
        module.AddFunction(spv::OpReturn);
        module.AddFunction(spv::OpFunctionEnd);
        const auto folded = ShaderRecompiler::SpecializeSpirv(module.Finalize());
        const auto counts = opcodeCounts(folded);
        check(!counts.contains(spv::OpSelect), "a select tree over a specialized buffer format kept an OpSelect");
        check(!counts.contains(spv::OpBitFieldUExtract), "a specialized buffer format field was not folded");
        std::map<std::uint32_t, std::uint32_t> constants;
        std::uint32_t stored = 0;
        for (std::size_t cursor = 5; cursor < folded.size(); cursor += folded[cursor] >> 16u) {
            if ((folded[cursor] >> 16u) == 0u) break;
            if ((folded[cursor] & 0xffffu) == spv::OpConstant && (folded[cursor] >> 16u) == 4u) constants[folded[cursor + 2u]] = folded[cursor + 3u];
            if ((folded[cursor] & 0xffffu) == spv::OpStore && folded[cursor + 1u] == output) stored = folded[cursor + 2u];
        }
        check(constants.contains(stored) && constants.at(stored) == entry(format), "a select tree over a specialized buffer format folded to the wrong entry");
    }
}

void testUnusedWideConstantsLeaveWithTheirType() {
    for (const bool used : {false, true}) {
        SpirvModule module;
        module.EmitCapability(spv::CapabilityShader);
        module.EmitCapability(spv::CapabilityInt64);
        const auto typeVoid = module.Type(spv::OpTypeVoid);
        const auto typeU32 = module.Type(spv::OpTypeInt, 32u, 0u);
        const auto typeU64 = module.Type(spv::OpTypeInt, 64u, 0u);
        module.Type(spv::OpTypeInt, 64u, 1u);
        const auto wide = module.Constant(spv::OpConstant, typeU64, 0xffffffffu, 0x7fffffffu);
        const auto typePrivatePtr = module.Type(spv::OpTypePointer, spv::StorageClassPrivate, typeU32);
        const auto typeFunction = module.Type(spv::OpTypeFunction, typeVoid);
        const auto input = module.DefineGlobalVariable(typePrivatePtr, spv::StorageClassPrivate);
        const auto output = module.DefineGlobalVariable(typePrivatePtr, spv::StorageClassPrivate);
        const auto mainId = module.AllocateId();
        module.AddFunction(spv::OpFunction, typeVoid, mainId, spv::FunctionControlMaskNone, typeFunction);
        module.AddFunction(spv::OpLabel, module.AllocateId());
        auto value = module.AllocateId();
        module.AddFunction(spv::OpLoad, typeU32, value, input);
        if (used) {
            const auto widened = module.AllocateId();
            module.AddFunction(spv::OpUConvert, typeU64, widened, value);
            const auto sum = module.AllocateId();
            module.AddFunction(spv::OpIAdd, typeU64, sum, widened, wide);
            value = module.AllocateId();
            module.AddFunction(spv::OpUConvert, typeU32, value, sum);
        }
        module.AddFunction(spv::OpStore, output, value);
        module.AddFunction(spv::OpReturn);
        module.AddFunction(spv::OpFunctionEnd);
        const auto specialized = ShaderRecompiler::SpecializeSpirv(module.Finalize());
        std::set<std::uint32_t> types;
        std::size_t wideTypes = 0;
        std::size_t wideConstants = 0;
        bool capability = false;
        for (std::size_t cursor = 5; cursor < specialized.size(); cursor += specialized[cursor] >> 16u) {
            if ((specialized[cursor] >> 16u) == 0u) break;
            const auto op = specialized[cursor] & 0xffffu;
            if (op == spv::OpCapability && specialized[cursor + 1u] == spv::CapabilityInt64) capability = true;
            if (op == spv::OpTypeInt) {
                types.insert(specialized[cursor + 1u]);
                if (specialized[cursor + 2u] == 64u) ++wideTypes;
            }
            if (op != spv::OpConstant) continue;
            check(types.contains(specialized[cursor + 1u]), "a constant was kept without its type");
            if ((specialized[cursor] >> 16u) == 5u) ++wideConstants;
        }
        check(wideTypes == (used ? 1u : 0u), "the 64-bit integer types do not match their uses");
        check(wideConstants == (used ? 1u : 0u), "the 64-bit constants do not match their uses");
        check(capability == used, "the Int64 capability does not match the 64-bit uses");
    }
}

void testUncalledFunctionsAreRemoved() {
    for (const bool entryPoint : {false, true}) {
        for (const bool called : {false, true}) {
            SpirvModule module;
            module.EmitCapability(spv::CapabilityShader);
            const auto typeVoid = module.Type(spv::OpTypeVoid);
            const auto typeBool = module.Type(spv::OpTypeBool);
            const auto typeU32 = module.Type(spv::OpTypeInt, 32u, 0u);
            const auto typePrivatePtr = module.Type(spv::OpTypePointer, spv::StorageClassPrivate, typeU32);
            const auto typeMain = module.Type(spv::OpTypeFunction, typeVoid);
            const auto typeHelper = module.Type(spv::OpTypeFunction, typeU32, typeU32);
            const auto condition = module.Constant(called ? spv::OpConstantTrue : spv::OpConstantFalse, typeBool);
            const auto output = module.DefineGlobalVariable(typePrivatePtr, spv::StorageClassPrivate);
            const auto mainId = module.AllocateId();
            const auto outer = module.AllocateId();
            const auto inner = module.AllocateId();
            const auto global = module.AllocateId();
            const auto globalCallee = module.AllocateId();
            const std::set<std::uint32_t> helpers{outer, inner};
            module.AddName(outer, "outer");
            module.AddName(inner, "inner");
            if (entryPoint) module.EmitEntryPoint(spv::ExecutionModelGLCompute, mainId, "main", {output});

            const auto call = [&](std::uint32_t function, std::uint32_t argument) {
                const auto result = module.AllocateId();
                module.AddFunction(spv::OpFunctionCall, typeU32, result, function, argument);
                return result;
            };
            const auto helper = [&](std::uint32_t function, auto&& body) {
                module.AddFunction(spv::OpFunction, typeU32, function, spv::FunctionControlMaskNone, typeHelper);
                const auto parameter = module.AllocateId();
                module.AddFunction(spv::OpFunctionParameter, typeU32, parameter);
                module.AddFunction(spv::OpLabel, module.AllocateId());
                module.AddFunction(spv::OpReturnValue, body(parameter));
                module.AddFunction(spv::OpFunctionEnd);
            };
            helper(inner, [&](std::uint32_t parameter) {
                const auto result = module.AllocateId();
                module.AddFunction(spv::OpIAdd, typeU32, result, parameter, parameter);
                return result;
            });
            helper(outer, [&](std::uint32_t parameter) { return call(inner, parameter); });
            helper(globalCallee, [&](std::uint32_t parameter) {
                const auto result = module.AllocateId();
                module.AddFunction(spv::OpISub, typeU32, result, parameter, parameter);
                return result;
            });
            helper(global, [&](std::uint32_t parameter) {
                module.AddFunction(spv::OpStore, output, parameter);
                return call(globalCallee, parameter);
            });

            const auto then = module.AllocateId();
            const auto merge = module.AllocateId();
            module.AddFunction(spv::OpFunction, typeVoid, mainId, spv::FunctionControlMaskNone, typeMain);
            module.AddFunction(spv::OpLabel, module.AllocateId());
            const auto value = module.AllocateId();
            module.AddFunction(spv::OpLoad, typeU32, value, output);
            module.AddFunction(spv::OpSelectionMerge, merge, spv::SelectionControlMaskNone);
            module.AddFunction(spv::OpBranchConditional, condition, then, merge);
            module.AddFunction(spv::OpLabel, then);
            module.AddFunction(spv::OpStore, output, call(outer, value));
            module.AddFunction(spv::OpBranch, merge);
            module.AddFunction(spv::OpLabel, merge);
            module.AddFunction(spv::OpReturn);
            module.AddFunction(spv::OpFunctionEnd);

            const auto specialized = SpecializeSpirv(module.Finalize());
            std::set<std::uint32_t> functions;
            std::set<std::uint32_t> named;
            std::size_t parameters = 0;
            std::size_t ends = 0;
            for (std::size_t cursor = 5; cursor < specialized.size(); cursor += specialized[cursor] >> 16u) {
                if ((specialized[cursor] >> 16u) == 0u) break;
                const auto op = specialized[cursor] & 0xffffu;
                if (op == spv::OpFunction) functions.insert(specialized[cursor + 2u]);
                if (op == spv::OpName && helpers.contains(specialized[cursor + 1u])) named.insert(specialized[cursor + 1u]);
                if (op == spv::OpFunctionParameter) ++parameters;
                if (op == spv::OpFunctionEnd) ++ends;
            }
            const bool kept = called || !entryPoint;
            check(functions.contains(mainId), "the entry function was removed");
            check(functions.contains(outer) == kept, kept ? "a function was removed that is called, or whose module has no entry point" : "a function that nothing calls was kept");
            check(functions.contains(inner) == kept, kept ? "a function that a called function calls was removed, or one whose module has no entry point" : "a function that only an uncalled function calls was kept");
            check(functions.contains(global) && functions.contains(globalCallee), "a function that nothing calls was removed with its use of a global variable");
            check(named == (kept ? helpers : std::set<std::uint32_t>{}), "the names do not match the functions that are left");
            check(ends == functions.size() && parameters + 1u == functions.size(), "a function was removed in part");
            check(SpecializeSpirv(specialized) == specialized, "specializing a module without its uncalled functions changed it again");
        }
    }
}

void testEmittedWordsAreStable() {
    SpirvModule module;
    const auto typeU32 = module.Type(spv::OpTypeInt, 32u, 0u);
    for (int i = 0; i < 32; ++i) {
        module.Type(spv::OpTypeVector, typeU32, 4u);
        module.Type(spv::OpTypePointer, spv::StorageClassFunction, typeU32);
        module.Constant(spv::OpConstant, typeU32, static_cast<std::uint32_t>(i % 8));
        module.AddFunction(spv::OpNop);
    }
    const auto words = module.Finalize();
    check(!words.empty(), "Finalize produced no words");
    const auto counts = opcodeCounts(words);
    check(counts.at(spv::OpTypeVector) == 1, "OpTypeVector was declared more than once");
    check(counts.at(spv::OpTypePointer) == 1, "OpTypePointer was declared more than once");
    check(counts.at(spv::OpConstant) == 8, "OpConstant was not declared once per distinct value");
    check(counts.at(spv::OpNop) == 32, "the function body lost instructions");
}

}

void testValueRoundsDoNotRebuildTheControlFlow() {
    constexpr std::uint32_t Selections = 64u;
    constexpr std::uint32_t FewSteps = 2u;
    constexpr std::uint32_t ManySteps = 12u;
    const auto allocationsFor = [](std::uint32_t steps) {
        const auto op = [](std::uint32_t count, spv::Op code) { return (count << 16u) | static_cast<std::uint32_t>(code); };
        std::uint32_t next = 64u;
        std::vector<std::uint32_t> words{
            spv::MagicNumber, 0x00010300u, 0u, 0u, 0u,
            op(2, spv::OpCapability), spv::CapabilityShader,
            op(3, spv::OpMemoryModel), spv::AddressingModelLogical, spv::MemoryModelGLSL450,
            op(5, spv::OpEntryPoint), spv::ExecutionModelGLCompute, 6u, 0x6e69616du, 0u,
            op(6, spv::OpExecutionMode), 6u, spv::ExecutionModeLocalSize, 1u, 1u, 1u,
            op(2, spv::OpTypeVoid), 1u,
            op(4, spv::OpTypeInt), 2u, 32u, 0u,
            op(2, spv::OpTypeBool), 3u,
            op(4, spv::OpTypePointer), 4u, spv::StorageClassPrivate, 2u,
            op(3, spv::OpTypeFunction), 5u, 1u,
            op(4, spv::OpConstant), 2u, 7u, 0u,
            op(4, spv::OpVariable), 4u, 8u, spv::StorageClassPrivate,
            op(5, spv::OpFunction), 1u, 6u, 0u, 5u,
            op(2, spv::OpLabel), 9u,
            op(4, spv::OpLoad), 2u, 10u, 8u,
            op(5, spv::OpUGreaterThan), 3u, 11u, 10u, 7u,
            op(5, spv::OpBitwiseOr), 2u, 12u, 10u, 7u,
        };
        auto value = 12u;
        for (std::uint32_t step = 0; step < steps; ++step) {
            words.insert(words.end(), {op(6, spv::OpSelect), 2u, next, 11u, value, 10u});
            value = next++;
        }
        words.insert(words.end(), {op(3, spv::OpStore), 8u, value});
        for (std::uint32_t selection = 0; selection < Selections; ++selection) {
            const auto taken = next++;
            const auto merge = next++;
            words.insert(words.end(), {op(3, spv::OpSelectionMerge), merge, 0u, op(4, spv::OpBranchConditional), 11u, taken, merge, op(2, spv::OpLabel), taken,
                op(3, spv::OpStore), 8u, 10u, op(2, spv::OpBranch), merge, op(2, spv::OpLabel), merge});
        }
        words.insert(words.end(), {op(1, spv::OpReturn), op(1, spv::OpFunctionEnd)});
        words[3] = next;
        const auto before = allocations;
        const auto specialized = ShaderRecompiler::SpecializeSpirv(words);
        const auto made = allocations - before;
        const auto counts = opcodeCounts(specialized);
        check(!counts.contains(spv::OpSelect) && !counts.contains(spv::OpBitwiseOr) && !counts.contains(spv::OpCopyObject), "a chain of selects between equal values was not folded");
        check(counts.at(spv::OpLabel) == 2u * Selections + 1u && counts.at(spv::OpBranchConditional) == Selections, "folding values changed undecided selections");
        return made;
    };
    const auto few = allocationsFor(FewSteps);
    const auto many = allocationsFor(ManySteps);
    check(many < few + (ManySteps - FewSteps) * Selections, "every round that only folded values rebuilt the blocks of the module");
}

void testStructExtractsAreNotShuffled() {
    const auto op = [](std::uint32_t count, spv::Op code) { return (count << 16u) | static_cast<std::uint32_t>(code); };
    for (const bool vectorSource : {false, true}) {
        const std::vector<std::uint32_t> words{
            spv::MagicNumber, 0x00010300u, 0u, 20u, 0u,
            op(2, spv::OpCapability), spv::CapabilityShader,
            op(3, spv::OpMemoryModel), spv::AddressingModelLogical, spv::MemoryModelGLSL450,
            op(6, spv::OpEntryPoint), spv::ExecutionModelGLCompute, 10u, 0x6e69616du, 0u, 9u,
            op(6, spv::OpExecutionMode), 10u, spv::ExecutionModeLocalSize, 1u, 1u, 1u,
            op(2, spv::OpTypeVoid), 1u,
            op(4, spv::OpTypeInt), 2u, 32u, 0u,
            vectorSource ? op(4, spv::OpTypeVector) : op(4, spv::OpTypeStruct), 3u, 2u, 2u,
            op(4, spv::OpTypeVector), 4u, 2u, 4u,
            op(4, spv::OpTypePointer), 5u, spv::StorageClassPrivate, 4u,
            op(3, spv::OpTypeFunction), 6u, 1u,
            op(4, spv::OpConstant), 2u, 7u, 1u,
            op(4, spv::OpConstant), 2u, 8u, 2u,
            op(4, spv::OpVariable), 5u, 9u, spv::StorageClassPrivate,
            op(5, spv::OpFunction), 1u, 10u, 0u, 6u,
            op(2, spv::OpLabel), 11u,
            op(5, spv::OpCompositeConstruct), 3u, 12u, 7u, 8u,
            op(5, spv::OpCompositeExtract), 2u, 13u, 12u, 0u,
            op(5, spv::OpCompositeExtract), 2u, 14u, 12u, 1u,
            op(7, spv::OpCompositeConstruct), 4u, 15u, 13u, 14u, 13u, 13u,
            op(3, spv::OpStore), 9u, 15u,
            op(1, spv::OpReturn),
            op(1, spv::OpFunctionEnd),
        };
        const auto specialized = ShaderRecompiler::SpecializeSpirv(words);
        bool shuffled = false;
        for (std::size_t cursor = 5; cursor < specialized.size(); cursor += specialized[cursor] >> 16u) {
            if ((specialized[cursor] >> 16u) == 0u) break;
            if ((specialized[cursor] & 0xffffu) == spv::OpVectorShuffle) shuffled = true;
        }
        check(shuffled == vectorSource, vectorSource ? "extracts of one vector were not folded into a shuffle" : "extracts of a struct were folded into a vector shuffle");
    }
}

std::vector<std::uint32_t> foldedSwitchModule(std::uint32_t deadSum, std::array<std::uint32_t, 3> localSize) {
    const auto op = [](std::uint32_t count, spv::Op code) { return (count << 16u) | static_cast<std::uint32_t>(code); };
    return {
        spv::MagicNumber, 0x00010300u, 0u, 40u, 0u,
        op(2, spv::OpCapability), spv::CapabilityShader,
        op(3, spv::OpMemoryModel), spv::AddressingModelLogical, spv::MemoryModelGLSL450,
        op(6, spv::OpEntryPoint), spv::ExecutionModelGLCompute, 11u, 0x6e69616du, 0u, 10u,
        op(6, spv::OpExecutionMode), 11u, spv::ExecutionModeLocalSize, localSize[0], localSize[1], localSize[2],
        op(2, spv::OpTypeVoid), 1u,
        op(4, spv::OpTypeInt), 2u, 32u, 0u,
        op(4, spv::OpTypePointer), 4u, spv::StorageClassPrivate, 2u,
        op(3, spv::OpTypeFunction), 5u, 1u,
        op(4, spv::OpConstant), 2u, 6u, 2u,
        op(4, spv::OpConstant), 2u, 7u, 10u,
        op(4, spv::OpConstant), 2u, 8u, 20u,
        op(4, spv::OpVariable), 4u, 10u, spv::StorageClassPrivate,
        op(5, spv::OpFunction), 1u, 11u, 0u, 5u,
        op(2, spv::OpLabel), 12u,
        op(5, spv::OpIAdd), 2u, deadSum, 6u, 7u,
        op(5, spv::OpIMul), 2u, 14u, deadSum, 7u,
        op(3, spv::OpSelectionMerge), 20u, spv::SelectionControlMaskNone,
        op(7, spv::OpSwitch), 6u, 15u, 1u, 16u, 2u, 17u,
        op(2, spv::OpLabel), 15u,
        op(3, spv::OpStore), 10u, 7u,
        op(2, spv::OpBranch), 20u,
        op(2, spv::OpLabel), 16u,
        op(3, spv::OpStore), 10u, 8u,
        op(2, spv::OpBranch), 20u,
        op(2, spv::OpLabel), 17u,
        op(3, spv::OpStore), 10u, 14u,
        op(2, spv::OpBranch), 20u,
        op(2, spv::OpLabel), 20u,
        op(1, spv::OpReturn),
        op(1, spv::OpFunctionEnd),
    };
}

void checkFoldedSwitch(const std::vector<std::uint32_t>& words, std::uint32_t deadSum, const char* what) {
    const auto specialized = ShaderRecompiler::SpecializeSpirv(words);
    const auto counts = opcodeCounts(specialized);
    std::set<std::uint32_t> constants;
    bool storesFolded = false;
    for (std::size_t cursor = 5; cursor < specialized.size(); cursor += specialized[cursor] >> 16u) {
        if ((specialized[cursor] >> 16u) == 0u) break;
        const auto opcode = specialized[cursor] & 0xffffu;
        if (opcode == spv::OpConstant) constants.insert(specialized[cursor + 2u]);
        if (opcode == spv::OpStore && specialized[cursor + 2u] == 14u) storesFolded = true;
    }
    const std::string context = std::string(" (") + what + ")";
    check(!counts.contains(spv::OpUnreachable), ("blocks the folded switch left unreachable were kept" + context).c_str());
    check(counts.at(spv::OpLabel) == 1u && !counts.contains(spv::OpBranch),
          ("the folded switch did not collapse into one straight-line block" + context).c_str());
    check(storesFolded && constants.contains(14u), ("the folded product the live case stores is missing" + context).c_str());
    check(!constants.contains(deadSum), ("a folded constant without uses was kept" + context).c_str());
}

void testFoldingLeavesNoDeadBlocksOrConstants() {
    checkFoldedSwitch(foldedSwitchModule(13u, {1u, 1u, 1u}), 13u, "no literal names a dead id");
    checkFoldedSwitch(foldedSwitchModule(32u, {15u, 16u, 1u}), 32u, "the OpTypeInt width and the LocalSize literals equal the dead ids");
}

void testEarlyReturnNestedSelectionKeepsOuterMerge() {
    const auto op = [](std::uint32_t count, spv::Op code) { return (count << 16u) | static_cast<std::uint32_t>(code); };
    const std::vector<std::uint32_t> words{
        spv::MagicNumber, 0x00010300u, 0u, 30u, 0u,
        op(2, spv::OpCapability), spv::CapabilityShader,
        op(3, spv::OpMemoryModel), spv::AddressingModelLogical, spv::MemoryModelGLSL450,
        op(6, spv::OpEntryPoint), spv::ExecutionModelGLCompute, 11u, 0x6e69616du, 0u, 9u,
        op(6, spv::OpExecutionMode), 11u, spv::ExecutionModeLocalSize, 8u, 1u, 1u,
        op(4, spv::OpDecorate), 9u, spv::DecorationBuiltIn, spv::BuiltInLocalInvocationIndex,
        op(2, spv::OpTypeVoid), 1u,
        op(2, spv::OpTypeBool), 2u,
        op(4, spv::OpTypeInt), 3u, 32u, 0u,
        op(4, spv::OpTypePointer), 4u, spv::StorageClassInput, 3u,
        op(4, spv::OpTypePointer), 5u, spv::StorageClassPrivate, 3u,
        op(3, spv::OpTypeFunction), 6u, 1u,
        op(4, spv::OpConstant), 3u, 7u, 0u,
        op(4, spv::OpVariable), 4u, 9u, spv::StorageClassInput,
        op(4, spv::OpVariable), 5u, 10u, spv::StorageClassPrivate,
        op(5, spv::OpFunction), 1u, 11u, 0u, 6u,
        op(2, spv::OpLabel), 12u,
        op(4, spv::OpLoad), 3u, 13u, 9u,
        op(5, spv::OpIEqual), 2u, 14u, 13u, 7u,
        op(3, spv::OpSelectionMerge), 20u, spv::SelectionControlMaskNone,
        op(5, spv::OpSwitch), 7u, 15u, 1u, 19u,
        op(2, spv::OpLabel), 15u,
        op(3, spv::OpSelectionMerge), 17u, spv::SelectionControlMaskNone,
        op(4, spv::OpBranchConditional), 14u, 16u, 17u,
        op(2, spv::OpLabel), 16u,
        op(3, spv::OpStore), 10u, 13u,
        op(1, spv::OpReturn),
        op(2, spv::OpLabel), 17u,
        op(2, spv::OpBranch), 20u,
        op(2, spv::OpLabel), 19u,
        op(3, spv::OpStore), 10u, 7u,
        op(2, spv::OpBranch), 20u,
        op(2, spv::OpLabel), 20u,
        op(1, spv::OpReturn),
        op(1, spv::OpFunctionEnd),
    };
    const auto specialized = ShaderRecompiler::SpecializeSpirv(words);
    const auto counts = opcodeCounts(specialized);
    check(!counts.contains(spv::OpUnreachable), "dead switch arm left an unreachable block");
    check(counts.contains(spv::OpSelectionMerge) && counts.at(spv::OpSelectionMerge) == 2u, "early-returning nested selection dropped the outer selection merge");
    check(counts.contains(spv::OpSwitch) && counts.at(spv::OpSwitch) == 1u, "early-returning nested selection dropped the outer switch");
    check(counts.contains(spv::OpStore) && counts.at(spv::OpStore) == 1u, "dead switch arm store was kept");
    check(counts.contains(spv::OpLabel) && counts.at(spv::OpLabel) == 5u, "unexpected block count for early-returning nested selection");
    check(counts.contains(spv::OpReturn) && counts.at(spv::OpReturn) == 2u, "early return was not preserved");
    check(ShaderRecompiler::SpecializeSpirv(specialized) == specialized, "early-returning nested selection specialization is not stable");
}

void testIdsBeyondTheBoundAreRejected() {
    auto words = foldedSwitchModule(13u, {1u, 1u, 1u});
    words[3] = 12u;
    bool rejected = false;
    try {
        static_cast<void>(ShaderRecompiler::SpecializeSpirv(words));
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, "a module whose ids reach its bound was specialized");
}

void testPrivateCompositeTableLoadFolding() {
    for (const auto storageClass : {spv::StorageClassPrivate, spv::StorageClassFunction}) {
        for (const auto accessOp : {spv::OpAccessChain, spv::OpInBoundsAccessChain}) {
            const auto build = [&](bool dynamicIndex, bool storeThroughChain) {
                SpirvModule module;
                module.EmitCapability(spv::CapabilityShader);
                const auto typeVoid = module.Type(spv::OpTypeVoid);
                const auto typeBool = module.Type(spv::OpTypeBool);
                const auto typeU32 = module.Type(spv::OpTypeInt, 32u, 0u);
                const auto falseVal = module.Constant(spv::OpConstantFalse, typeBool);
                const auto zero = module.Constant(spv::OpConstant, typeU32, 0u);
                const auto one = module.Constant(spv::OpConstant, typeU32, 1u);
                const auto three = module.Constant(spv::OpConstant, typeU32, 3u);
                const auto sixteen = module.Constant(spv::OpConstant, typeU32, 16u);
                const auto twenty = module.Constant(spv::OpConstant, typeU32, 20u);
                const auto thirty = module.Constant(spv::OpConstant, typeU32, 30u);
                const auto typeArray = module.Type(spv::OpTypeArray, typeU32, three);
                const auto initial = module.Constant(spv::OpConstantComposite, typeArray, std::vector<std::uint32_t>{sixteen, twenty, thirty});
                const auto typeInputPtr = module.Type(spv::OpTypePointer, spv::StorageClassInput, typeU32);
                const auto typeTablePtr = module.Type(spv::OpTypePointer, storageClass, typeArray);
                const auto typeElementPtr = module.Type(spv::OpTypePointer, storageClass, typeU32);
                const auto typePrivatePtr = module.Type(spv::OpTypePointer, spv::StorageClassPrivate, typeU32);
                const auto typeFunction = module.Type(spv::OpTypeFunction, typeVoid);
                const auto input = module.DefineGlobalVariable(typeInputPtr, spv::StorageClassInput);
                const auto table = storageClass == spv::StorageClassPrivate
                    ? module.DefineInitializedGlobalVariable(typeTablePtr, spv::StorageClassPrivate, initial)
                    : module.AllocateId();
                const auto output = module.DefineGlobalVariable(typePrivatePtr, spv::StorageClassPrivate);
                const auto mainId = module.AllocateId();
                const auto lane = module.AllocateId();
                const auto rawCond = module.AllocateId();
                const auto cond = module.AllocateId();
                const auto baseIndex = module.AllocateId();
                const auto index = module.AllocateId();
                const auto element = module.AllocateId();
                const auto loaded = module.AllocateId();
                const auto sum = module.AllocateId();
                module.AddFunction(spv::OpFunction, typeVoid, mainId, spv::FunctionControlMaskNone, typeFunction);
                module.AddFunction(spv::OpLabel, module.AllocateId());
                if (storageClass == spv::StorageClassFunction) module.AddFunction(spv::OpVariable, typeTablePtr, table, spv::StorageClassFunction, initial);
                module.AddFunction(spv::OpLoad, typeU32, lane, input);
                if (storeThroughChain) {
                    const auto writePtr = module.AllocateId();
                    module.AddFunction(accessOp, typeElementPtr, writePtr, table, zero);
                    module.AddFunction(spv::OpStore, writePtr, lane);
                }
                module.AddFunction(spv::OpUGreaterThan, typeBool, rawCond, lane, zero);
                module.AddFunction(spv::OpLogicalOr, typeBool, cond, rawCond, falseVal);
                module.AddFunction(spv::OpIAdd, typeU32, baseIndex, one, one);
                module.AddFunction(spv::OpSelect, typeU32, index, cond, baseIndex, baseIndex);
                module.AddFunction(accessOp, typeElementPtr, element, table, dynamicIndex ? lane : index);
                module.AddFunction(spv::OpLoad, typeU32, loaded, element);
                module.AddFunction(spv::OpIAdd, typeU32, sum, lane, loaded);
                module.AddFunction(spv::OpStore, output, sum);
                module.AddFunction(spv::OpReturn);
                module.AddFunction(spv::OpFunctionEnd);
                return std::pair{ShaderRecompiler::SpecializeSpirv(module.Finalize()), thirty};
            };
            const auto [folded, expectedConstant] = build(false, false);
            const auto foldedCounts = opcodeCounts(folded);
            check(!foldedCounts.contains(accessOp), "a constant-index composite table access chain was not removed");
            check(!foldedCounts.contains(spv::OpLogicalOr), "a right-false OpLogicalOr was not simplified");
            check(!foldedCounts.contains(spv::OpSelect), "an identical-arm OpSelect was not simplified");
            check(foldedCounts.contains(spv::OpLoad) && foldedCounts.at(spv::OpLoad) == 1u, "a constant-index composite table load was not folded");
            bool addedThirty = false;
            for (std::size_t cursor = 5; cursor < folded.size(); cursor += folded[cursor] >> 16u) {
                if ((folded[cursor] >> 16u) == 0u) break;
                if ((folded[cursor] & 0xffffu) == spv::OpIAdd && folded[cursor + 4u] == expectedConstant) addedThirty = true;
            }
            check(addedThirty, "a constant-index composite table load did not fold to its element constant");

            const auto [dynamic, unusedDynamic] = build(true, false);
            static_cast<void>(unusedDynamic);
            const auto dynamicCounts = opcodeCounts(dynamic);
            check(dynamicCounts.contains(accessOp) && dynamicCounts.at(accessOp) == 1u, "a dynamic-index composite table access chain was removed");
            check(dynamicCounts.contains(spv::OpLoad) && dynamicCounts.at(spv::OpLoad) == 2u, "a dynamic-index composite table load was folded");

            const auto [mutated, unusedMutated] = build(false, true);
            static_cast<void>(unusedMutated);
            const auto mutatedCounts = opcodeCounts(mutated);
            check(mutatedCounts.contains(accessOp) && mutatedCounts.at(accessOp) == 2u, "a mutated composite table access chain was removed");
            check(mutatedCounts.contains(spv::OpLoad) && mutatedCounts.at(spv::OpLoad) == 2u, "a mutated composite table load was folded despite a store through an access chain");
        }
    }
}

void testLogicOfOneKnownOperandDecidesABranch() {
    for (const auto op : {spv::OpLogicalAnd, spv::OpLogicalOr}) {
        for (const bool known : {false, true}) {
            for (const bool knownFirst : {false, true}) {
                SpirvModule module;
                module.EmitCapability(spv::CapabilityShader);
                const auto typeVoid = module.Type(spv::OpTypeVoid);
                const auto typeBool = module.Type(spv::OpTypeBool);
                const auto typeU32 = module.Type(spv::OpTypeInt, 32u, 0u);
                const auto knownValue = module.Constant(known ? spv::OpConstantTrue : spv::OpConstantFalse, typeBool);
                const auto zero = module.Constant(spv::OpConstant, typeU32, 0u);
                const auto typeInputPtr = module.Type(spv::OpTypePointer, spv::StorageClassInput, typeU32);
                const auto typePrivatePtr = module.Type(spv::OpTypePointer, spv::StorageClassPrivate, typeU32);
                const auto typeFunction = module.Type(spv::OpTypeFunction, typeVoid);
                const auto input = module.DefineGlobalVariable(typeInputPtr, spv::StorageClassInput);
                const auto output = module.DefineGlobalVariable(typePrivatePtr, spv::StorageClassPrivate);
                const auto lane = module.AllocateId();
                const auto unknown = module.AllocateId();
                const auto condition = module.AllocateId();
                const auto taken = module.AllocateId();
                const auto merge = module.AllocateId();
                module.AddFunction(spv::OpFunction, typeVoid, module.AllocateId(), spv::FunctionControlMaskNone, typeFunction);
                module.AddFunction(spv::OpLabel, module.AllocateId());
                module.AddFunction(spv::OpLoad, typeU32, lane, input);
                module.AddFunction(spv::OpUGreaterThan, typeBool, unknown, lane, zero);
                module.AddFunction(op, typeBool, condition, knownFirst ? knownValue : unknown, knownFirst ? unknown : knownValue);
                module.AddFunction(spv::OpSelectionMerge, merge, spv::SelectionControlMaskNone);
                module.AddFunction(spv::OpBranchConditional, condition, taken, merge);
                module.AddFunction(spv::OpLabel, taken);
                module.AddFunction(spv::OpStore, output, lane);
                module.AddFunction(spv::OpBranch, merge);
                module.AddFunction(spv::OpLabel, merge);
                module.AddFunction(spv::OpReturn);
                module.AddFunction(spv::OpFunctionEnd);
                const auto counts = opcodeCounts(ShaderRecompiler::SpecializeSpirv(module.Finalize()));
                const bool decided = known == (op == spv::OpLogicalOr);
                const std::string label = std::string(op == spv::OpLogicalOr ? "OpLogicalOr" : "OpLogicalAnd") + (known ? " with true " : " with false ") + (knownFirst ? "first" : "second");
                check(!counts.contains(op), (label + " was not simplified").c_str());
                check(counts.contains(spv::OpBranchConditional) != decided, (label + " did not decide its branch").c_str());
                check(counts.contains(spv::OpStore) == (!decided || known), (label + " kept or lost the store behind its branch").c_str());
            }
        }
    }
}

void testBlockBallotsOfOnePredicateShareOneBallot() {
    SpirvModule module;
    const auto typeBool = module.Type(spv::OpTypeBool);
    const auto typeU32 = module.Type(spv::OpTypeInt, 32u, 0u);
    const auto typeBallot = module.Type(spv::OpTypeVector, typeU32, 4u);
    const auto typeVoid = module.Type(spv::OpTypeVoid);
    const auto typeFunction = module.Type(spv::OpTypeFunction, typeVoid);
    const auto scope = module.Constant(spv::OpConstant, typeU32, static_cast<std::uint32_t>(spv::ScopeSubgroup));
    const auto truth = module.Constant(spv::OpConstantTrue, typeBool);
    const auto other = module.Constant(spv::OpConstantFalse, typeBool);
    const auto helper = module.AllocateId();
    const auto main = module.AllocateId();
    const auto first = module.AllocateId();
    const auto repeated = module.AllocateId();
    const auto distinct = module.AllocateId();
    const auto inHelper = module.AllocateId();
    const auto afterHelper = module.AllocateId();
    const auto afterCall = module.AllocateId();
    const auto afterLabel = module.AllocateId();
    const auto next = module.AllocateId();
    module.AddFunction(spv::OpFunction, typeVoid, main, spv::FunctionControlMaskNone, typeFunction);
    module.AddFunction(spv::OpLabel, module.AllocateId());
    module.AddSubgroupBallot(typeBallot, first, scope, truth);
    module.AddSubgroupBallot(typeBallot, repeated, scope, truth);
    module.AddSubgroupBallot(typeBallot, distinct, scope, other);
    module.BeginHelperFunction();
    module.AddFunction(spv::OpFunction, typeVoid, helper, spv::FunctionControlMaskNone, typeFunction);
    module.AddFunction(spv::OpLabel, module.AllocateId());
    module.AddSubgroupBallot(typeBallot, inHelper, scope, truth);
    module.AddFunction(spv::OpReturn);
    module.AddFunction(spv::OpFunctionEnd);
    module.EndHelperFunction();
    module.AddSubgroupBallot(typeBallot, afterHelper, scope, truth);
    module.AddFunction(spv::OpFunctionCall, typeVoid, module.AllocateId(), helper);
    module.AddSubgroupBallot(typeBallot, afterCall, scope, truth);
    module.AddFunction(spv::OpBranch, next);
    module.AddFunction(spv::OpLabel, next);
    module.AddSubgroupBallot(typeBallot, afterLabel, scope, truth);
    module.AddFunction(spv::OpReturn);
    module.AddFunction(spv::OpFunctionEnd);
    const auto words = module.Finalize();
    std::map<std::uint32_t, std::uint32_t> ballotSources;
    std::map<std::uint32_t, std::uint32_t> copySources;
    for (std::size_t offset = 5; offset < words.size(); offset += words[offset] >> spv::WordCountShift) {
        if ((words[offset] >> spv::WordCountShift) == 0u) break;
        const auto opcode = words[offset] & 0xffffu;
        if (opcode == spv::OpGroupNonUniformBallot) ballotSources[words[offset + 2u]] = words[offset + 4u];
        if (opcode == spv::OpCopyObject) copySources[words[offset + 2u]] = words[offset + 3u];
    }
    check(ballotSources.size() == 5u, "a block did not ballot each predicate exactly once");
    check(copySources.size() == 2u && copySources.contains(repeated) && copySources.contains(afterHelper), "a repeated ballot in one block was not a copy of the first");
    check(copySources[repeated] == first && copySources[afterHelper] == first, "a repeated ballot did not copy the block's first ballot");
    check(ballotSources[distinct] == other, "a ballot of another predicate was reused");
    check(ballotSources.contains(inHelper), "a helper function reused a ballot of the function it interrupted");
    check(ballotSources.contains(afterCall), "a ballot after a function call reused one from before the call");
    check(ballotSources.contains(afterLabel), "a ballot in a later block reused one from an earlier block");
}

void testInternedSpirvSharesEqualWords() {
    const std::vector<std::uint32_t> words{spv::MagicNumber, 0x00010400u, 0u, 7u, 0u, (2u << 16u) | spv::OpCapability, spv::CapabilityShader};
    auto changed = words;
    changed.back() = spv::CapabilityInt64;
    const auto first = InternSpirv(words);
    const auto second = InternSpirv(words);
    const auto other = InternSpirv(changed);
    const auto firstWords = first.Words();
    const auto secondWords = second.Words();
    const auto otherWords = other.Words();
    check(std::ranges::equal(firstWords, words) && std::ranges::equal(otherWords, changed), "interned SPIR-V changed its words");
    check(firstWords.data() == secondWords.data(), "two equal specialized modules kept separate copies of their words");
    check(firstWords.data() != otherWords.data(), "different SPIR-V was interned into one copy");
    auto edited = second;
    edited[6] = spv::CapabilityFloat64;
    const auto again = InternSpirv(words);
    const auto againWords = again.Words();
    check(edited[6] == spv::CapabilityFloat64 && firstWords[6] == spv::CapabilityShader && againWords.data() == firstWords.data(), "a write to one holder of interned SPIR-V changed the others");
}

void testInternedSpirvReleasesUnusedWords() {
    const std::vector<std::uint32_t> words{spv::MagicNumber, 0x00010400u, 0u, 7u, 0u, (2u << 16u) | spv::OpCapability, spv::CapabilityGeometry};
    SharedSpirv::Weak released;
    {
        const auto first = InternSpirv(words);
        const auto second = InternSpirv(words);
        const auto firstWords = first.Words();
        const auto secondWords = second.Words();
        check(firstWords.data() == secondWords.data(), "two equal specialized modules kept separate copies of their words");
        released = first.Weaken();
    }
    check(released.Expired(), "the SPIR-V interning table kept words no holder uses");
    const auto again = InternSpirv(words);
    check(std::ranges::equal(again.Words(), words) && released.Lock().empty(), "SPIR-V interned again after its release changed its words");
}

struct SpecializerFixture {
    SpirvModule module;
    std::uint32_t voidType = 0u;
    std::uint32_t boolType = 0u;
    std::uint32_t wordType = 0u;
    std::uint32_t floatType = 0u;
    std::uint32_t input = 0u;
    std::uint32_t output = 0u;
    std::uint32_t floatOutput = 0u;

    SpecializerFixture() {
        module.EmitCapability(spv::CapabilityShader);
        module.AddMemoryModel(spv::AddressingModelLogical, spv::MemoryModelGLSL450);
        voidType = module.Type(spv::OpTypeVoid);
        boolType = module.Type(spv::OpTypeBool);
        wordType = module.Type(spv::OpTypeInt, 32u, 0u);
        floatType = module.Type(spv::OpTypeFloat, 32u);
        input = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassInput, wordType), spv::StorageClassInput);
        output = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassPrivate, wordType), spv::StorageClassPrivate);
        floatOutput = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassPrivate, floatType), spv::StorageClassPrivate);
        module.AddAnnotation(spv::OpDecorate, input, spv::DecorationBuiltIn, spv::BuiltInLocalInvocationIndex);
        const auto mainId = module.AllocateId();
        module.EmitEntryPoint(spv::ExecutionModelGLCompute, mainId, "main", {input});
        module.AddExecutionMode(mainId, spv::ExecutionModeLocalSize, 1u, 1u, 1u);
        module.AddFunction(spv::OpFunction, voidType, mainId, spv::FunctionControlMaskNone, module.Type(spv::OpTypeFunction, voidType));
        module.AddFunction(spv::OpLabel, module.AllocateId());
    }

    std::uint32_t Word(std::uint32_t value) {
        return module.Constant(spv::OpConstant, wordType, value);
    }

    template<typename... TOperands>
    std::uint32_t Value(spv::Op op, std::uint32_t type, const TOperands&... operands) {
        const auto id = module.AllocateId();
        module.AddFunction(op, type, id, operands...);
        return id;
    }

    void Store(std::uint32_t value) {
        module.AddFunction(spv::OpStore, output, value);
    }

    std::map<std::uint32_t, std::size_t> Specialize() {
        module.AddFunction(spv::OpReturn);
        module.AddFunction(spv::OpFunctionEnd);
        const auto specialized = SpecializeSpirv(module.Finalize());
        check(SpecializeSpirv(specialized) == specialized, "specializing a specialized module changed it");
        return opcodeCounts(specialized);
    }
};

void testUnusedExtendedInstructionsAreRemoved() {
    SpecializerFixture fixture;
    auto& module = fixture.module;
    const auto glsl = module.Import("GLSL.std.450");
    const auto loaded = fixture.Value(spv::OpLoad, fixture.wordType, fixture.input);
    const auto reversed = fixture.Value(spv::OpBitReverse, fixture.wordType, loaded);
    static_cast<void>(fixture.Value(spv::OpExtInst, fixture.wordType, glsl, static_cast<std::uint32_t>(GLSLstd450UMin), reversed, fixture.Word(7u)));
    fixture.Store(fixture.Value(spv::OpExtInst, fixture.wordType, glsl, static_cast<std::uint32_t>(GLSLstd450UMax), loaded, fixture.Word(7u)));
    const auto value = fixture.Value(spv::OpConvertUToF, fixture.floatType, loaded);
    static_cast<void>(fixture.Value(spv::OpExtInst, fixture.floatType, glsl, static_cast<std::uint32_t>(GLSLstd450Modf), value, fixture.floatOutput));
    auto counts = fixture.Specialize();
    check(counts[spv::OpBitReverse] == 0u, "an unused GLSL instruction kept its operands alive");
    check(counts[spv::OpExtInst] == 2u, "specialization kept an unused GLSL instruction, or removed a used one or one that writes through a pointer");
    check(counts[spv::OpConvertUToF] == 1u, "specialization removed the operand of a GLSL instruction that writes through a pointer");
}

void testFullMasksAreFolded() {
    for (const bool maskFirst : {false, true}) {
        for (const auto mask : {0xffffffffu, 0x7fffffffu}) {
            SpecializerFixture fixture;
            const auto loaded = fixture.Value(spv::OpLoad, fixture.wordType, fixture.input);
            const auto maskValue = fixture.Word(mask);
            fixture.Store(fixture.Value(spv::OpBitwiseAnd, fixture.wordType, maskFirst ? maskValue : loaded, maskFirst ? loaded : maskValue));
            check(fixture.Specialize()[spv::OpBitwiseAnd] == (mask == 0xffffffffu ? 0u : 1u), "a mask of all bits was kept, or a narrower mask was removed");
        }
    }
}

void testDominatingValuesAreReused() {
    SpecializerFixture fixture;
    auto& module = fixture.module;
    const auto three = fixture.Word(3u);
    const auto loaded = fixture.Value(spv::OpLoad, fixture.wordType, fixture.input);
    const auto emit = [&](spv::Op op) {
        const auto value = fixture.Value(op, fixture.wordType, loaded, three);
        fixture.Store(value);
        return value;
    };
    static_cast<void>(emit(spv::OpIMul));
    static_cast<void>(emit(spv::OpIMul));
    module.AddAnnotation(spv::OpDecorate, emit(spv::OpIAdd), spv::DecorationRelaxedPrecision);
    static_cast<void>(emit(spv::OpIAdd));
    fixture.Store(fixture.Value(spv::OpLoad, fixture.wordType, fixture.output));
    fixture.Store(fixture.Value(spv::OpLoad, fixture.wordType, fixture.output));
    const auto condition = fixture.Value(spv::OpULessThan, fixture.boolType, loaded, three);
    const std::array arms{module.AllocateId(), module.AllocateId()};
    const auto merge = module.AllocateId();
    module.AddFunction(spv::OpSelectionMerge, merge, spv::SelectionControlMaskNone);
    module.AddFunction(spv::OpBranchConditional, condition, arms[0], arms[1]);
    for (const auto arm : arms) {
        module.AddFunction(spv::OpLabel, arm);
        static_cast<void>(emit(spv::OpIMul));
        static_cast<void>(emit(spv::OpISub));
        module.AddFunction(spv::OpBranch, merge);
    }
    module.AddFunction(spv::OpLabel, merge);
    static_cast<void>(emit(spv::OpIMul));
    static_cast<void>(emit(spv::OpISub));
    const auto header = module.AllocateId();
    const auto body = module.AllocateId();
    const auto next = module.AllocateId();
    const auto exit = module.AllocateId();
    module.AddFunction(spv::OpBranch, header);
    module.AddFunction(spv::OpLabel, header);
    const auto current = fixture.Value(spv::OpLoad, fixture.wordType, fixture.output);
    const auto again = fixture.Value(spv::OpUGreaterThan, fixture.boolType, current, three);
    module.AddFunction(spv::OpLoopMerge, exit, next, spv::LoopControlMaskNone);
    module.AddFunction(spv::OpBranchConditional, again, body, exit);
    module.AddFunction(spv::OpLabel, body);
    static_cast<void>(emit(spv::OpIMul));
    static_cast<void>(emit(spv::OpUDiv));
    module.AddFunction(spv::OpBranch, next);
    module.AddFunction(spv::OpLabel, next);
    static_cast<void>(emit(spv::OpUDiv));
    module.AddFunction(spv::OpBranch, header);
    module.AddFunction(spv::OpLabel, exit);
    static_cast<void>(emit(spv::OpIMul));
    static_cast<void>(emit(spv::OpUDiv));
    auto counts = fixture.Specialize();
    check(counts[spv::OpIMul] == 1u, "a value was computed again in its own block, a branch, a merge block or a loop it dominates");
    check(counts[spv::OpISub] == 3u, "a value of one branch was reused in the other branch or after the merge");
    check(counts[spv::OpUDiv] == 2u, "a loop value was not reused in the loop, or was reused after it");
    check(counts[spv::OpIAdd] == 2u, "a decorated value was merged with an undecorated one");
    check(counts[spv::OpLoad] == 4u, "loads around stores were merged");
}

void testUnreachableMergeBlockBeforeItsHeader() {
    SpecializerFixture fixture;
    auto& module = fixture.module;
    const auto loaded = fixture.Value(spv::OpLoad, fixture.wordType, fixture.input);
    const auto condition = fixture.Value(spv::OpULessThan, fixture.boolType, loaded, fixture.Word(3u));
    const auto emit = [&] { fixture.Store(fixture.Value(spv::OpIMul, fixture.wordType, loaded, fixture.Word(3u))); };
    const auto select = [&](std::uint32_t merge, std::uint32_t taken, std::uint32_t other) {
        module.AddFunction(spv::OpSelectionMerge, merge, spv::SelectionControlMaskNone);
        module.AddFunction(spv::OpBranchConditional, condition, taken, other);
    };
    const auto left = module.AllocateId();
    const auto right = module.AllocateId();
    const auto end = module.AllocateId();
    const auto closed = module.AllocateId();
    const auto open = module.AllocateId();
    const auto joined = module.AllocateId();
    const auto unreachable = module.AllocateId();
    const std::array returns{module.AllocateId(), module.AllocateId()};
    select(end, left, right);
    module.AddFunction(spv::OpLabel, left);
    select(joined, closed, open);
    module.AddFunction(spv::OpLabel, unreachable);
    module.AddFunction(spv::OpUnreachable);
    module.AddFunction(spv::OpLabel, closed);
    select(unreachable, returns[0], returns[1]);
    for (const auto label : returns) {
        module.AddFunction(spv::OpLabel, label);
        module.AddFunction(spv::OpReturn);
    }
    module.AddFunction(spv::OpLabel, open);
    module.AddFunction(spv::OpBranch, joined);
    module.AddFunction(spv::OpLabel, joined);
    emit();
    module.AddFunction(spv::OpBranch, end);
    module.AddFunction(spv::OpLabel, right);
    emit();
    module.AddFunction(spv::OpBranch, end);
    module.AddFunction(spv::OpLabel, end);
    check(fixture.Specialize()[spv::OpIMul] == 2u, "an unreachable merge block before its header let a value of one branch reach the other branch");
}

std::vector<std::uint32_t> foldedBitcasts(bool separateBlocks, bool differentInput, bool differentType, std::uint32_t nanOpcode, std::uint32_t decorationMask = 0u) {
    SpirvModule module;
    module.EmitCapability(spv::CapabilityShader);
    module.AddMemoryModel(spv::AddressingModelLogical, spv::MemoryModelGLSL450);
    const auto voidType = module.Type(spv::OpTypeVoid);
    const auto boolType = module.Type(spv::OpTypeBool);
    const auto wordType = module.Type(spv::OpTypeInt, 32u, 0u);
    const auto floatType = module.Type(spv::OpTypeFloat, 32u);
    const auto otherType = differentType ? module.Type(spv::OpTypeInt, 32u, 1u) : floatType;
    const auto vectorType = module.Type(spv::OpTypeVector, wordType, 3u);
    const auto input = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassInput, vectorType), spv::StorageClassInput);
    module.AddAnnotation(spv::OpDecorate, input, spv::DecorationBuiltIn, spv::BuiltInGlobalInvocationId);
    const auto firstOutputType = nanOpcode != 0u ? boolType : floatType;
    const auto secondOutputType = nanOpcode != 0u ? boolType : otherType;
    const std::array outputs{
        module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassPrivate, firstOutputType), spv::StorageClassPrivate),
        module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassPrivate, secondOutputType), spv::StorageClassPrivate)};
    const auto mainId = module.AllocateId();
    const auto functionType = module.Type(spv::OpTypeFunction, voidType);
    const auto zero = module.Constant(spv::OpConstant, wordType, 0u);
    const auto trueValue = module.Constant(spv::OpConstantTrue, boolType);
    module.EmitEntryPoint(spv::ExecutionModelGLCompute, mainId, "main", {input});
    module.AddExecutionMode(mainId, spv::ExecutionModeLocalSize, 1u, 1u, 1u);
    module.AddFunction(spv::OpFunction, voidType, mainId, spv::FunctionControlMaskNone, functionType);
    module.AddFunction(spv::OpLabel, module.AllocateId());
    const auto loaded = module.AllocateId();
    const auto first = module.AllocateId();
    const auto second = module.AllocateId();
    const auto alias = module.AllocateId();
    module.AddFunction(spv::OpLoad, vectorType, loaded, input);
    module.AddFunction(spv::OpCompositeExtract, wordType, first, loaded, 0u);
    module.AddFunction(spv::OpCompositeExtract, wordType, second, loaded, 1u);
    module.AddFunction(spv::OpSelect, wordType, alias, trueValue, first, second);
    const auto emit = [&](bool other) {
        const auto cast = module.AllocateId();
        module.AddFunction(spv::OpBitcast, other ? otherType : floatType, cast, other ? (differentInput ? second : alias) : first);
        if ((decorationMask & (other ? 2u : 1u)) != 0u) module.AddAnnotation(spv::OpDecorate, cast, spv::DecorationRelaxedPrecision);
        if ((decorationMask & (other ? 8u : 4u)) != 0u) {
            const auto group = module.AllocateId();
            module.AddAnnotation(spv::OpDecorationGroup, group);
            module.AddAnnotation(spv::OpDecorate, group, spv::DecorationRelaxedPrecision);
            module.AddAnnotation(spv::OpGroupDecorate, group, cast);
        }
        auto result = cast;
        if (nanOpcode != 0u) {
            result = module.AllocateId();
            if (nanOpcode == spv::OpIsNan) module.AddFunction(nanOpcode, boolType, result, cast);
            else module.AddFunction(nanOpcode, boolType, result, cast, cast);
        }
        module.AddFunction(spv::OpStore, outputs[other ? 1u : 0u], result);
    };
    if (separateBlocks) {
        const auto condition = module.AllocateId();
        const auto left = module.AllocateId();
        const auto right = module.AllocateId();
        const auto merge = module.AllocateId();
        module.AddFunction(spv::OpINotEqual, boolType, condition, first, zero);
        module.AddFunction(spv::OpSelectionMerge, merge, spv::SelectionControlMaskNone);
        module.AddFunction(spv::OpBranchConditional, condition, left, right);
        module.AddFunction(spv::OpLabel, left);
        emit(false);
        module.AddFunction(spv::OpBranch, merge);
        module.AddFunction(spv::OpLabel, right);
        emit(true);
        module.AddFunction(spv::OpBranch, merge);
        module.AddFunction(spv::OpLabel, merge);
    } else {
        emit(false);
        emit(true);
    }
    module.AddFunction(spv::OpReturn);
    module.AddFunction(spv::OpFunctionEnd);
    return SpecializeSpirv(module.Finalize());
}

void testFoldedBitcastsAndNanTests() {
    for (const auto nanOpcode : std::array<std::uint32_t, 3>{0u, spv::OpIsNan, spv::OpFUnordNotEqual}) {
        const auto same = opcodeCounts(foldedBitcasts(false, false, false, nanOpcode));
        const auto other = opcodeCounts(foldedBitcasts(false, true, false, nanOpcode));
        const auto branches = opcodeCounts(foldedBitcasts(true, false, false, nanOpcode));
        const auto count = [](const auto& counts, std::uint32_t op) {
            const auto found = counts.find(op);
            return found == counts.end() ? 0u : found->second;
        };
        check(count(same, spv::OpBitcast) == 1u, "folding a select left repeated bitcasts of one value in a block");
        check(count(other, spv::OpBitcast) == 2u, "folding merged bitcasts of different input values");
        check(count(branches, spv::OpBitcast) == 2u, "folding reused a bitcast from a sibling branch");
        if (nanOpcode != 0u) {
            check(count(same, nanOpcode) == 1u, "folding left repeated NaN tests of one value in a block");
            check(count(other, nanOpcode) == 2u, "folding merged NaN tests of different input values");
            check(count(branches, nanOpcode) == 2u, "folding reused a NaN test from a sibling branch");
        }
    }
    check(opcodeCounts(foldedBitcasts(false, false, true, 0u))[spv::OpBitcast] == 2u, "folding merged bitcasts to different result types");
    for (const auto decorations : {1u, 2u, 3u, 4u, 8u}) {
        check(opcodeCounts(foldedBitcasts(false, false, false, 0u, decorations))[spv::OpBitcast] == 2u, "folding merged a decorated bitcast with another value");
    }
}

std::vector<std::uint32_t> foldedBitNanTests(bool separateBlocks, bool differentInput, std::uint32_t mask = 0x7fffffffu, std::uint32_t limit = 0x7f800000u, std::uint32_t fallback = 0xffc00000u) {
    SpirvModule module;
    module.EmitCapability(spv::CapabilityShader);
    module.AddMemoryModel(spv::AddressingModelLogical, spv::MemoryModelGLSL450);
    const auto voidType = module.Type(spv::OpTypeVoid);
    const auto boolType = module.Type(spv::OpTypeBool);
    const auto wordType = module.Type(spv::OpTypeInt, 32u, 0u);
    const auto vectorType = module.Type(spv::OpTypeVector, wordType, 3u);
    const auto input = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassInput, vectorType), spv::StorageClassInput);
    module.AddAnnotation(spv::OpDecorate, input, spv::DecorationBuiltIn, spv::BuiltInGlobalInvocationId);
    const std::array outputs{
        module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassPrivate, wordType), spv::StorageClassPrivate),
        module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassPrivate, wordType), spv::StorageClassPrivate)};
    const auto mainId = module.AllocateId();
    const auto functionType = module.Type(spv::OpTypeFunction, voidType);
    const auto zero = module.Constant(spv::OpConstant, wordType, 0u);
    const auto fallbackValue = module.Constant(spv::OpConstant, wordType, fallback);
    const auto maskValue = module.Constant(spv::OpConstant, wordType, mask);
    const auto limitValue = module.Constant(spv::OpConstant, wordType, limit);
    module.EmitEntryPoint(spv::ExecutionModelGLCompute, mainId, "main", {input});
    module.AddExecutionMode(mainId, spv::ExecutionModeLocalSize, 1u, 1u, 1u);
    module.AddFunction(spv::OpFunction, voidType, mainId, spv::FunctionControlMaskNone, functionType);
    module.AddFunction(spv::OpLabel, module.AllocateId());
    const auto loaded = module.AllocateId();
    const auto first = module.AllocateId();
    const auto second = module.AllocateId();
    module.AddFunction(spv::OpLoad, vectorType, loaded, input);
    module.AddFunction(spv::OpCompositeExtract, wordType, first, loaded, 0u);
    module.AddFunction(spv::OpCompositeExtract, wordType, second, loaded, 1u);
    const auto emit = [&](bool other) {
        const auto source = other && differentInput ? second : first;
        const auto magnitude = module.AllocateId();
        const auto nan = module.AllocateId();
        const auto result = module.AllocateId();
        module.AddFunction(spv::OpBitwiseAnd, wordType, magnitude, source, maskValue);
        module.AddFunction(spv::OpUGreaterThan, boolType, nan, magnitude, limitValue);
        module.AddFunction(spv::OpSelect, wordType, result, nan, source, fallbackValue);
        module.AddFunction(spv::OpStore, outputs[other ? 1u : 0u], result);
    };
    if (separateBlocks) {
        const auto condition = module.AllocateId();
        const auto left = module.AllocateId();
        const auto right = module.AllocateId();
        const auto merge = module.AllocateId();
        module.AddFunction(spv::OpINotEqual, boolType, condition, first, zero);
        module.AddFunction(spv::OpSelectionMerge, merge, spv::SelectionControlMaskNone);
        module.AddFunction(spv::OpBranchConditional, condition, left, right);
        module.AddFunction(spv::OpLabel, left);
        emit(false);
        module.AddFunction(spv::OpBranch, merge);
        module.AddFunction(spv::OpLabel, right);
        emit(true);
        module.AddFunction(spv::OpBranch, merge);
        module.AddFunction(spv::OpLabel, merge);
    } else {
        emit(false);
        emit(true);
    }
    module.AddFunction(spv::OpReturn);
    module.AddFunction(spv::OpFunctionEnd);
    return SpecializeSpirv(module.Finalize());
}

void testFoldedBitNanTests() {
    using Counts = std::array<std::size_t, 3>;
    const auto tests = [](const std::vector<std::uint32_t>& words) {
        auto counts = opcodeCounts(words);
        return Counts{counts[spv::OpBitwiseAnd], counts[spv::OpUGreaterThan], counts[spv::OpSelect]};
    };
    check(tests(foldedBitNanTests(false, false)) == Counts{1u, 1u, 1u}, "folding left a repeated NaN bit test or NaN source select of one value in a block");
    check(tests(foldedBitNanTests(false, true)) == Counts{2u, 2u, 2u}, "folding merged NaN bit tests of different input values");
    check(tests(foldedBitNanTests(true, false)) == Counts{2u, 2u, 2u}, "folding reused a NaN bit test from a sibling branch");
    check(tests(foldedBitNanTests(false, false, 0x7ffffffeu, 0x7f800001u)) == Counts{1u, 1u, 1u}, "folding left a repeated mask, compare or select of one value in a block");
}

void testInstructionLengthBounds() {
    SpirvModule module;
    std::vector<std::uint32_t> large(65536, 0u);
    bool threw = false;
    try {
        module.EmitFunctionInstruction(large);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    check(threw, "an instruction exceeding 65535 words did not throw");
}

void testDeferredPhiValidation() {
    SpirvModule module;
    module.AddFunction(spv::OpNop);
    bool threwNop = false;
    try {
        module.PatchDeferredPhi({0}, 0, 1u, 2u);
    } catch (const std::runtime_error&) {
        threwNop = true;
    }
    check(threwNop, "PatchDeferredPhi on OpNop did not throw");

    bool threwOutOfBounds = false;
    try {
        module.PatchDeferredPhi({100}, 0, 1u, 2u);
    } catch (const std::runtime_error&) {
        threwOutOfBounds = true;
    }
    check(threwOutOfBounds, "PatchDeferredPhi with out-of-bounds offset did not throw");

    SpirvModule moduleNonDeferred;
    moduleNonDeferred.EmitFunctionInstruction({spv::OpPhi, 11u, 12u, 0u, 0u});
    bool threwNonDeferred = false;
    try {
        moduleNonDeferred.PatchDeferredPhi({0}, 0, 21u, 22u);
    } catch (const std::runtime_error&) {
        threwNonDeferred = true;
    }
    check(threwNonDeferred, "PatchDeferredPhi on non-deferred OpPhi offset did not throw");

    SpirvModule moduleCount;
    const auto deferred = moduleCount.AddDeferredPhi(1u, 2u, 1);
    moduleCount.PatchDeferredPhi(deferred, 0, 10u, 20u);
    bool threwExcess = false;
    try {
        moduleCount.PatchDeferredPhi(deferred, 0, 10u, 20u);
    } catch (const std::runtime_error&) {
        threwExcess = true;
    }
    check(threwExcess, "PatchDeferredPhi beyond registered incoming count did not throw");
}

std::vector<std::uint32_t> constantUseModule(std::uint32_t dead, std::uint32_t firstLive, std::uint32_t secondLive, bool reverse = false) {
    const auto op = [](std::uint32_t count, spv::Op code) { return (count << 16u) | static_cast<std::uint32_t>(code); };
    std::array declarations{std::pair{7u, firstLive}, std::pair{8u, secondLive}};
    if (reverse) std::swap(declarations[0], declarations[1]);
    return {
        spv::MagicNumber, 0x00010300u, 0u, 14u, 0u,
        op(2, spv::OpCapability), spv::CapabilityShader,
        op(3, spv::OpMemoryModel), spv::AddressingModelLogical, spv::MemoryModelGLSL450,
        op(5, spv::OpEntryPoint), spv::ExecutionModelGLCompute, 10u, 0x6e69616du, 0u,
        op(6, spv::OpExecutionMode), 10u, spv::ExecutionModeLocalSize, 1u, 1u, 1u,
        op(3, spv::OpName), 5u, 0x78u,
        op(2, spv::OpTypeVoid), 1u,
        op(4, spv::OpTypeInt), 2u, 32u, 0u,
        op(4, spv::OpTypePointer), 3u, spv::StorageClassPrivate, 2u,
        op(3, spv::OpTypeFunction), 4u, 1u,
        op(4, spv::OpConstant), 2u, 5u, dead,
        op(4, spv::OpConstant), 2u, 6u, 3u,
        op(4, spv::OpConstant), 2u, declarations[0].first, declarations[0].second,
        op(4, spv::OpConstant), 2u, declarations[1].first, declarations[1].second,
        op(4, spv::OpTypeArray), 13u, 2u, 6u,
        op(4, spv::OpVariable), 3u, 9u, spv::StorageClassPrivate,
        op(5, spv::OpFunction), 1u, 10u, 0u, 4u,
        op(2, spv::OpLabel), 11u,
        op(5, spv::OpIAdd), 2u, 12u, 7u, 8u,
        op(3, spv::OpStore), 9u, 12u,
        op(1, spv::OpReturn),
        op(1, spv::OpFunctionEnd),
    };
}

void testNormalizedConstantsIgnoreDeadValuesAndDeclarationOrder() {
    const auto first = NormalizeSpirvConstants(constantUseModule(7u, 4u, 9u));
    const auto second = NormalizeSpirvConstants(constantUseModule(1u, 4u, 9u, true));
    check(first == second, "modules with the same live code and different constant declarations were not normalized to the same words");
    check(NormalizeSpirvConstants(constantUseModule(7u, 4u, 10u)) != first, "modules whose live constants differ were normalized to the same words");
    std::map<std::uint32_t, std::uint32_t> constants;
    std::vector<std::uint32_t> addends;
    bool named = false;
    bool arrayKept = false;
    for (std::size_t cursor = 5; cursor < first.size(); cursor += first[cursor] >> 16u) {
        const auto opcode = first[cursor] & 0xffffu;
        if (opcode == spv::OpConstant) constants.emplace(first[cursor + 2u], first[cursor + 3u]);
        if (opcode == spv::OpName) named = true;
        if (opcode == spv::OpIAdd) addends = {first[cursor + 3u], first[cursor + 4u]};
        if (opcode == spv::OpTypeArray) arrayKept = first[cursor + 3u] == 6u;
    }
    check(first[3] == 14u, "the normalized bound is not one past the highest id the module defines");
    check(constants == std::map<std::uint32_t, std::uint32_t>{{5u, 4u}, {6u, 3u}, {7u, 9u}}, "the normalized module does not hold the pinned constant and one canonical constant per used value in the lowest free id");
    check(addends == std::vector<std::uint32_t>{5u, 7u}, "a function use was not moved to its canonical constant");
    check(arrayKept, "a constant used outside a function lost its id");
    check(!named, "the name of a dropped constant was kept");
}

constexpr std::uint32_t spirvOp(std::uint32_t count, spv::Op code) {
    return (count << 16u) | static_cast<std::uint32_t>(code);
}

void testNormalizedConstantsDeclineTruncatedMemoryOperands() {
    auto words = constantUseModule(7u, 4u, 9u);
    words[3] = 15u;
    words.insert(words.end() - 2, {spirvOp(5, spv::OpLoad), 2u, 14u, 9u, spv::MemoryAccessAlignedMask});
    check(NormalizeSpirvConstants(words) == words, "normalization rewrote a module with a truncated memory operand");
    words[words.size() - 7u] = spirvOp(6, spv::OpLoad);
    words.insert(words.end() - 2, 4u);
    check(NormalizeSpirvConstants(words) != words, "normalization declined a complete aligned load");
}

void testNormalizedConstantsDeclineIncompleteSwitchCases() {
    auto words = constantUseModule(7u, 4u, 9u);
    words[3] = 15u;
    words.insert(words.end() - 2, {spirvOp(3, spv::OpSelectionMerge), 14u, spv::SelectionControlMaskNone,
                                  spirvOp(3, spv::OpSwitch), 7u, 14u, spirvOp(2, spv::OpLabel), 14u});
    check(NormalizeSpirvConstants(words) != words, "normalization declined a switch with no cases");
    words[words.size() - 7u] = spirvOp(4, spv::OpSwitch);
    words.insert(words.end() - 4, 0u);
    check(NormalizeSpirvConstants(words) == words, "normalization rewrote a module with an incomplete switch case");
}

void testSpecializedIdentitiesFold() {
    SpirvModule module;
    module.EmitCapability(spv::CapabilityShader);
    const auto typeVoid = module.Type(spv::OpTypeVoid);
    const auto typeU32 = module.Type(spv::OpTypeInt, 32u, 0u);
    const auto typeI32 = module.Type(spv::OpTypeInt, 32u, 1u);
    const auto zero = module.Constant(spv::OpConstant, typeU32, 0u);
    const auto one = module.Constant(spv::OpConstant, typeU32, 1u);
    const auto two = module.Constant(spv::OpConstant, typeU32, 2u);
    const auto typePrivatePtr = module.Type(spv::OpTypePointer, spv::StorageClassPrivate, typeU32);
    const auto typeSignedPtr = module.Type(spv::OpTypePointer, spv::StorageClassPrivate, typeI32);
    const auto typeFunction = module.Type(spv::OpTypeFunction, typeVoid);
    const auto input = module.DefineGlobalVariable(typePrivatePtr, spv::StorageClassPrivate);
    struct Case {
        spv::Op op;
        bool constantFirst;
        std::uint32_t constant;
        bool keepsInput;
        bool folds;
    };
    constexpr Case cases[] = {
        {spv::OpIMul, false, 0u, false, true}, {spv::OpIMul, true, 0u, false, true}, {spv::OpIMul, true, 1u, true, true}, {spv::OpIMul, false, 1u, true, true},
        {spv::OpIAdd, false, 0u, true, true}, {spv::OpIAdd, true, 0u, true, true}, {spv::OpISub, false, 0u, true, true}, {spv::OpBitwiseOr, true, 0u, true, true},
        {spv::OpBitwiseXor, false, 0u, true, true}, {spv::OpBitwiseAnd, false, 0u, false, true}, {spv::OpShiftLeftLogical, false, 0u, true, true},
        {spv::OpShiftRightLogical, false, 0u, true, true}, {spv::OpIMul, false, 2u, true, false}, {spv::OpISub, true, 0u, true, false},
    };
    std::vector<std::uint32_t> outputs;
    for (std::size_t index = 0; index < std::size(cases) + 1u; ++index) outputs.push_back(module.DefineGlobalVariable(index < std::size(cases) ? typePrivatePtr : typeSignedPtr, spv::StorageClassPrivate));
    const auto mainId = module.AllocateId();
    module.AddFunction(spv::OpFunction, typeVoid, mainId, spv::FunctionControlMaskNone, typeFunction);
    module.AddFunction(spv::OpLabel, module.AllocateId());
    const auto loaded = module.AllocateId();
    module.AddFunction(spv::OpLoad, typeU32, loaded, input);
    const auto constantOf = [&](std::uint32_t value) { return value == 0u ? zero : value == 1u ? one : two; };
    for (std::size_t index = 0; index < std::size(cases); ++index) {
        const auto& item = cases[index];
        const auto result = module.AllocateId();
        if (item.constantFirst) module.AddFunction(item.op, typeU32, result, constantOf(item.constant), loaded);
        else module.AddFunction(item.op, typeU32, result, loaded, constantOf(item.constant));
        module.AddFunction(spv::OpStore, outputs[index], result);
    }
    const auto signedSum = module.AllocateId();
    module.AddFunction(spv::OpIAdd, typeI32, signedSum, loaded, zero);
    module.AddFunction(spv::OpStore, outputs.back(), signedSum);
    module.AddFunction(spv::OpReturn);
    module.AddFunction(spv::OpFunctionEnd);
    const auto folded = ShaderRecompiler::SpecializeSpirv(module.Finalize());
    std::map<std::uint32_t, std::uint32_t> stored;
    std::map<std::uint32_t, std::uint32_t> producers;
    std::map<std::uint32_t, std::uint32_t> constants;
    std::map<std::uint32_t, std::uint32_t> copies;
    bool body = false;
    for (std::size_t cursor = 5; cursor < folded.size() && (folded[cursor] >> 16u) != 0u; cursor += folded[cursor] >> 16u) {
        const auto op = folded[cursor] & 0xffffu;
        const auto count = folded[cursor] >> 16u;
        if (op == spv::OpFunction) body = true;
        if (op == spv::OpStore) stored[folded[cursor + 1u]] = folded[cursor + 2u];
        if (op == spv::OpConstant && count == 4u) constants[folded[cursor + 2u]] = folded[cursor + 3u];
        if (op == spv::OpCopyObject && count == 4u) copies[folded[cursor + 2u]] = folded[cursor + 3u];
        if (body && count >= 3u && op != spv::OpStore) producers[folded[cursor + 2u]] = op;
    }
    const auto loadId = std::ranges::find_if(producers, [](const auto& entry) { return entry.second == spv::OpLoad; });
    check(loadId != producers.end(), "the identity fold module lost its input load");
    for (std::size_t index = 0; index < std::size(cases) && loadId != producers.end(); ++index) {
        const auto& item = cases[index];
        const auto value = stored.at(outputs[index]);
        if (!item.folds) {
            check(producers.contains(value) && producers.at(value) == static_cast<std::uint32_t>(item.op), "a specialized operation that is not an identity was folded");
        } else if (item.keepsInput) {
            check((copies.contains(value) ? copies.at(value) : value) == loadId->first, "a specialized identity did not fold to its other operand");
        } else {
            check(constants.contains(value) && constants.at(value) == 0u, "a specialized multiply or and by zero did not fold to zero");
        }
    }
    const auto signedValue = stored.at(outputs.back());
    check(producers.contains(signedValue) && producers.at(signedValue) == spv::OpIAdd, "an addition of zero whose operand type differs from its result type was replaced by the operand");
}

std::vector<std::uint32_t> computeModule(std::uint32_t bound, std::initializer_list<std::uint32_t> globals, std::initializer_list<std::uint32_t> body, std::uint32_t voidType = 1u) {
    std::vector<std::uint32_t> words{
        spv::MagicNumber, 0x00010300u, 0u, bound, 0u,
        spirvOp(2, spv::OpCapability), spv::CapabilityShader,
        spirvOp(3, spv::OpMemoryModel), spv::AddressingModelLogical, spv::MemoryModelGLSL450,
        spirvOp(5, spv::OpEntryPoint), spv::ExecutionModelGLCompute, 10u, 0x6e69616du, 0u,
        spirvOp(6, spv::OpExecutionMode), 10u, spv::ExecutionModeLocalSize, 1u, 1u, 1u,
        spirvOp(2, spv::OpTypeVoid), voidType,
        spirvOp(4, spv::OpTypeInt), 2u, 32u, 0u,
        spirvOp(4, spv::OpTypePointer), 3u, spv::StorageClassPrivate, 2u,
        spirvOp(3, spv::OpTypeFunction), 4u, voidType,
    };
    words.insert(words.end(), globals);
    for (const auto word : {spirvOp(4, spv::OpVariable), 3u, 9u, static_cast<std::uint32_t>(spv::StorageClassPrivate), spirvOp(5, spv::OpFunction), voidType, 10u, 0u, 4u, spirvOp(2, spv::OpLabel), 11u}) words.push_back(word);
    words.insert(words.end(), body);
    words.push_back(spirvOp(1, spv::OpReturn));
    words.push_back(spirvOp(1, spv::OpFunctionEnd));
    return words;
}

std::vector<std::vector<std::uint32_t>> instructionsOf(const std::vector<std::uint32_t>& words, spv::Op code) {
    std::vector<std::vector<std::uint32_t>> found;
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> 16u;
        if (count == 0u || count > words.size() - cursor) throw std::runtime_error("truncated test SPIR-V instruction");
        if ((words[cursor] & 0xffffu) == static_cast<std::uint32_t>(code)) found.emplace_back(words.begin() + static_cast<std::ptrdiff_t>(cursor), words.begin() + static_cast<std::ptrdiff_t>(cursor + count));
        cursor += count;
    }
    return found;
}

std::map<std::uint32_t, std::vector<std::uint32_t>> constantsOf(const std::vector<std::uint32_t>& words) {
    std::map<std::uint32_t, std::vector<std::uint32_t>> constants;
    for (const auto& constant : instructionsOf(words, spv::OpConstant)) constants.emplace(constant[2], std::vector<std::uint32_t>(constant.begin() + 3, constant.end()));
    return constants;
}

std::vector<std::uint32_t> normalizedOrEmpty(const std::vector<std::uint32_t>& words, const char* what) {
    try {
        return NormalizeSpirvConstants(words);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s: %s\n", what, error.what());
        ++failures;
        return {};
    }
}

void testNormalizedIdsStayBelowTheInputBound() {
    constexpr std::uint32_t limit = 0x3fffffu;
    const auto module = computeModule(limit, {spirvOp(4, spv::OpConstant), 2u, limit - 1u, 9u}, {spirvOp(5, spv::OpIAdd), 2u, 12u, limit - 1u, limit - 1u, spirvOp(3, spv::OpStore), 9u, 12u});
    const auto normalized = normalizedOrEmpty(module, "a module at the id limit was not normalized");
    check(!normalized.empty() && normalized[3] <= limit, "normalizing a module at the SPIR-V id limit raised its bound past the limit");
}

void testNormalizedWordsIgnoreTheInputBoundAndAreIdempotent() {
    const auto low = computeModule(20u, {spirvOp(4, spv::OpConstant), 2u, 14u, 7u, spirvOp(4, spv::OpConstant), 2u, 15u, 9u}, {spirvOp(5, spv::OpIAdd), 2u, 12u, 15u, 15u, spirvOp(3, spv::OpStore), 9u, 12u});
    const auto high = computeModule(40u, {spirvOp(4, spv::OpConstant), 2u, 31u, 9u, spirvOp(4, spv::OpConstant), 2u, 30u, 8u}, {spirvOp(5, spv::OpIAdd), 2u, 12u, 31u, 31u, spirvOp(3, spv::OpStore), 9u, 12u});
    const auto first = normalizedOrEmpty(low, "the low-bound module was not normalized");
    const auto second = normalizedOrEmpty(high, "the high-bound module was not normalized");
    check(!first.empty() && first == second, "modules with the same live code and different input bounds were normalized to different words");
    for (const auto& module : {low, high, constantUseModule(7u, 4u, 9u), constantUseModule(1u, 4u, 9u)}) {
        const auto once = normalizedOrEmpty(module, "a module was not normalized");
        check(!once.empty() && normalizedOrEmpty(once, "a normalized module was not normalized again") == once, "normalizing a normalized module changed its words");
    }
}

void testNormalizationKeepsDecoratedConstants() {
    const auto module = computeModule(20u, {
        spirvOp(3, spv::OpDecorate), 5u, spv::DecorationRelaxedPrecision,
        spirvOp(3, spv::OpDecorate), 7u, spv::DecorationRelaxedPrecision,
        spirvOp(4, spv::OpConstant), 2u, 5u, 3u,
        spirvOp(4, spv::OpConstant), 2u, 6u, 3u,
        spirvOp(4, spv::OpConstant), 2u, 7u, 4u,
    }, {spirvOp(5, spv::OpIAdd), 2u, 12u, 5u, 6u, spirvOp(3, spv::OpStore), 9u, 12u});
    const auto normalized = normalizedOrEmpty(module, "a module with decorated constants was not normalized");
    const auto constants = constantsOf(normalized);
    const auto adds = instructionsOf(normalized, spv::OpIAdd);
    check(constants.contains(5u) && constants.at(5u) == std::vector<std::uint32_t>{3u}, "a decorated constant used in a function lost its id or value");
    check(constants.contains(7u) && constants.at(7u) == std::vector<std::uint32_t>{4u}, "an unused decorated constant was dropped");
    check(adds.size() == 1u && adds[0][3] == 5u && adds[0][4] != 5u && constants.contains(adds[0][4]) && constants.at(adds[0][4]) == std::vector<std::uint32_t>{3u}, "a RelaxedPrecision constant was merged with an undecorated constant of the same value");
}

void testNormalizationDropsDeadCompositeChains() {
    constexpr std::uint32_t depth = 200u;
    std::vector<std::uint32_t> globals{spirvOp(4, spv::OpConstant), 2u, 2000u, 5u};
    for (std::uint32_t level = 1; level <= depth; ++level) {
        for (const auto word : {spirvOp(3, spv::OpTypeStruct), 1000u + level, level == 1u ? 2u : 999u + level}) globals.push_back(word);
        for (const auto word : {spirvOp(4, spv::OpConstantComposite), 1000u + level, 2000u + level, 1999u + level}) globals.push_back(word);
    }
    for (const auto word : {spirvOp(4, spv::OpConstant), 2u, 3000u, 6u, spirvOp(4, spv::OpTypeStruct), 3001u, 2u, 2u, spirvOp(5, spv::OpConstantComposite), 3001u, 3002u, 3000u, 3000u}) globals.push_back(word);
    auto module = computeModule(3100u, {}, {spirvOp(5, spv::OpCompositeExtract), 2u, 12u, 3002u, 1u, spirvOp(3, spv::OpStore), 9u, 12u});
    const auto at = static_cast<std::ptrdiff_t>(std::distance(module.begin(), std::find(module.begin() + 5, module.end(), spirvOp(4, spv::OpVariable))));
    module.insert(module.begin() + at, globals.begin(), globals.end());
    const auto normalized = normalizedOrEmpty(module, "a module with a dead composite chain was not normalized");
    const auto composites = instructionsOf(normalized, spv::OpConstantComposite);
    const auto constants = constantsOf(normalized);
    check(composites.size() == 1u && composites[0][2] == 3002u && composites[0][3] == 3000u && composites[0][4] == 3000u, "the live composite was not kept with its pinned constituent, or a dead composite chain survived");
    check(constants.size() == 1u && constants.contains(3000u), "the dead chain's scalar survived or the live composite's constituent moved");
    check(instructionsOf(normalized, spv::OpTypeStruct).size() == depth + 1u, "dropping dead constants dropped a type");
}

void testNormalizationKeepsFloatBitPatternsApart() {
    const std::array<std::uint32_t, 4> bits{0x00000000u, 0x80000000u, 0x7fc00000u, 0x7fc00001u};
    std::vector<std::uint32_t> globals{spirvOp(3, spv::OpTypeFloat), 20u, 32u, spirvOp(4, spv::OpTypePointer), 21u, spv::StorageClassPrivate, 20u, spirvOp(4, spv::OpVariable), 21u, 22u, spv::StorageClassPrivate};
    for (std::uint32_t index = 0; index < bits.size(); ++index) {
        for (const auto word : {spirvOp(4, spv::OpConstant), 20u, 30u + index, bits[index]}) globals.push_back(word);
    }
    auto module = computeModule(60u, {}, {
        spirvOp(5, spv::OpFAdd), 20u, 40u, 30u, 31u,
        spirvOp(5, spv::OpFAdd), 20u, 41u, 32u, 33u,
        spirvOp(5, spv::OpFAdd), 20u, 42u, 40u, 41u,
        spirvOp(3, spv::OpStore), 22u, 42u,
    });
    const auto at = static_cast<std::ptrdiff_t>(std::distance(module.begin(), std::find(module.begin() + 5, module.end(), spirvOp(4, spv::OpVariable))));
    module.insert(module.begin() + at, globals.begin(), globals.end());
    const auto normalized = normalizedOrEmpty(module, "a module with float constants was not normalized");
    const auto constants = constantsOf(normalized);
    const auto adds = instructionsOf(normalized, spv::OpFAdd);
    const auto valueOf = [&](std::uint32_t id) { return constants.contains(id) ? constants.at(id).front() : 0xdeadbeefu; };
    check(adds.size() == 3u && valueOf(adds[0][3]) == bits[0] && valueOf(adds[0][4]) == bits[1] && valueOf(adds[1][3]) == bits[2] && valueOf(adds[1][4]) == bits[3], "normalizing merged +0.0 with -0.0 or two NaN payloads");
    check(constants.size() == bits.size(), "normalizing changed the number of distinct float constants");
}

void testNormalizationDecodesSpecConstantOperations() {
    const auto module = computeModule(40u, {
        spirvOp(4, spv::OpTypeVector), 20u, 2u, 2u,
        spirvOp(4, spv::OpConstant), 2u, 22u, 1u,
        spirvOp(5, spv::OpConstantComposite), 20u, 21u, 22u, 22u,
        spirvOp(8, spv::OpSpecConstantOp), 20u, 23u, spv::OpVectorShuffle, 21u, 21u, 0xffffffffu, 0u,
        spirvOp(6, spv::OpSpecConstantOp), 2u, 24u, spv::OpCompositeExtract, 23u, 1u,
        spirvOp(4, spv::OpConstant), 2u, 1u, 1u,
    }, {spirvOp(5, spv::OpIAdd), 2u, 12u, 24u, 1u, spirvOp(3, spv::OpStore), 9u, 12u}, 25u);
    const auto normalized = normalizedOrEmpty(module, "a module with spec constant operations was not normalized");
    const auto operations = instructionsOf(normalized, spv::OpSpecConstantOp);
    check(operations.size() == 2u && operations[0][6] == 0xffffffffu && operations[1][5] == 1u, "a literal of a spec constant operation was rewritten");
    const auto adds = instructionsOf(normalized, spv::OpIAdd);
    check(adds.size() == 1u && adds[0][4] == 22u, "a constant named only by a spec constant operation's literal index was pinned instead of merged");
    check(!constantsOf(normalized).contains(1u), "the duplicate constant whose id matches the extract index was kept");
    try {
        static_cast<void>(ShaderRecompiler::SpecializeSpirv(module));
    } catch (const std::exception& error) {
        std::fprintf(stderr, "specializing an undefined shuffle component threw: %s\n", error.what());
        ++failures;
    }
}

void testNormalizationKeepsUnclassifiedExtendedInstructions() {
    SpirvModule module;
    module.EmitCapability(spv::CapabilityShader);
    const auto debug = module.Import("OpenCL.DebugInfo.100");
    module.AddMemoryModel(spv::AddressingModelLogical, spv::MemoryModelGLSL450);
    const auto file = module.AllocateId();
    module.EmitTypeDeclaration({spirvOp(3, spv::OpString), file, 0x78u});
    const auto typeVoid = module.Type(spv::OpTypeVoid);
    const auto typeU32 = module.Type(spv::OpTypeInt, 32u, 0u);
    const auto typeFunction = module.Type(spv::OpTypeFunction, typeVoid);
    static_cast<void>(module.Constant(spv::OpConstant, typeU32, 7u));
    const auto source = module.AllocateId();
    const auto scope = module.AllocateId();
    const auto inlined = module.AllocateId();
    module.EmitGlobalVariable({spirvOp(6, spv::OpExtInst), typeVoid, source, debug, OpenCLDebugInfo100DebugSource, file});
    module.EmitGlobalVariable({spirvOp(9, spv::OpExtInst), typeVoid, scope, debug, OpenCLDebugInfo100DebugCompilationUnit, 2u, 4u, source, spv::SourceLanguageGLSL});
    module.EmitGlobalVariable({spirvOp(7, spv::OpExtInst), typeVoid, inlined, debug, OpenCLDebugInfo100DebugInlinedAt, 1000u, scope});
    const auto entry = module.AllocateId();
    module.EmitEntryPoint(spv::ExecutionModelGLCompute, entry, "main", {});
    module.AddExecutionMode(entry, spv::ExecutionModeLocalSize, 1u, 1u, 1u);
    module.AddFunction(spv::OpFunction, typeVoid, entry, spv::FunctionControlMaskNone, typeFunction);
    module.AddFunction(spv::OpLabel, module.AllocateId());
    module.AddFunction(spv::OpReturn);
    module.AddFunction(spv::OpFunctionEnd);
    const auto words = module.Finalize();
    check(normalizedOrEmpty(words, "an OpenCL.DebugInfo.100 literal was treated as an id") == words, "a module with an unclassified extended instruction was normalized");
}

void testNormalizationDecodesKnownExtendedInstructions() {
    SpirvModule module;
    module.EmitCapability(spv::CapabilityShader);
    module.EmitExtension("SPV_KHR_non_semantic_info");
    const auto glsl = module.Import("GLSL.std.450");
    const auto debug = module.Import("NonSemantic.DebugPrintf");
    module.AddMemoryModel(spv::AddressingModelLogical, spv::MemoryModelGLSL450);
    const auto format = module.AllocateId();
    module.EmitTypeDeclaration({spirvOp(3, spv::OpString), format, 0x7525u});
    const auto typeVoid = module.Type(spv::OpTypeVoid);
    const auto typeU32 = module.Type(spv::OpTypeInt, 32u, 0u);
    const auto typeFunction = module.Type(spv::OpTypeFunction, typeVoid);
    const auto dead = module.Constant(spv::OpConstant, typeU32, 7u);
    const auto live = module.Constant(spv::OpConstant, typeU32, 9u);
    const auto entry = module.AllocateId();
    module.EmitEntryPoint(spv::ExecutionModelGLCompute, entry, "main", {});
    module.AddExecutionMode(entry, spv::ExecutionModeLocalSize, 1u, 1u, 1u);
    module.AddFunction(spv::OpFunction, typeVoid, entry, spv::FunctionControlMaskNone, typeFunction);
    module.AddFunction(spv::OpLabel, module.AllocateId());
    module.AddFunction(spv::OpExtInst, typeU32, module.AllocateId(), glsl, GLSLstd450UMin, live, live);
    module.AddFunction(spv::OpExtInst, typeVoid, module.AllocateId(), debug, NonSemanticDebugPrintfDebugPrintf, format, live);
    module.AddFunction(spv::OpReturn);
    module.AddFunction(spv::OpFunctionEnd);
    const auto normalized = normalizedOrEmpty(module.Finalize(), "a module with id-only extended instructions was not normalized");
    const auto constants = constantsOf(normalized);
    const auto instructions = instructionsOf(normalized, spv::OpExtInst);
    check(constants.size() == 1u && constants.contains(dead) && constants.at(dead) == std::vector<std::uint32_t>{9u}, "an id-only extended instruction's constant was not renumbered");
    check(instructions.size() == 2u && instructions[0][5] == dead && instructions[0][6] == dead && instructions[1][5] == format && instructions[1][6] == dead, "GLSL or NonSemantic extended instruction operands were not rewritten");
}

void testNormalizationKeepsConditionalDecorationOperands() {
    const auto module = [](spv::Op condition) {
        SpirvModule spirv;
        spirv.EmitCapability(spv::CapabilityShader);
        spirv.EmitCapability(spv::CapabilitySpecConditionalINTEL);
        spirv.EmitExtension("SPV_INTEL_function_variants");
        spirv.AddMemoryModel(spv::AddressingModelLogical, spv::MemoryModelGLSL450);
        const auto voidType = spirv.Type(spv::OpTypeVoid);
        const auto uintType = spirv.Type(spv::OpTypeInt, 32u, 0u);
        const auto boolType = spirv.Type(spv::OpTypeBool);
        const auto ptrType = spirv.Type(spv::OpTypePointer, spv::StorageClassPrivate, uintType);
        const auto conditionId = spirv.Constant(condition, boolType);
        const auto value = spirv.Constant(spv::OpConstant, uintType, 9u);
        const auto functionType = spirv.Type(spv::OpTypeFunction, voidType);
        const auto output = spirv.DefineGlobalVariable(ptrType, spv::StorageClassPrivate);
        const auto main = spirv.AllocateId();
        spirv.EmitEntryPoint(spv::ExecutionModelGLCompute, main, "main", {});
        spirv.AddExecutionMode(main, spv::ExecutionModeLocalSize, 1u, 1u, 1u);
        spirv.AddAnnotation(spv::OpDecorate, main, spv::DecorationConditionalINTEL, conditionId);
        spirv.AddFunction(spv::OpFunction, voidType, main, spv::FunctionControlMaskNone, functionType);
        spirv.AddFunction(spv::OpLabel, spirv.AllocateId());
        spirv.AddFunction(spv::OpStore, output, value);
        spirv.AddFunction(spv::OpReturn);
        spirv.AddFunction(spv::OpFunctionEnd);
        return spirv.Finalize();
    };
    const auto normalize = [&](spv::Op condition) {
        const auto normalized = normalizedOrEmpty(module(condition), "a module with a conditional decoration was not normalized");
        const auto decorations = instructionsOf(normalized, spv::OpDecorate);
        const auto definitions = instructionsOf(normalized, condition);
        check(decorations.size() == 1u && definitions.size() == 1u && decorations[0][3] == definitions[0][2], "normalization lost the constant named by ConditionalINTEL");
        return normalized;
    };
    check(normalize(spv::OpConstantTrue) != normalize(spv::OpConstantFalse), "modules with different decoration conditions normalized to the same words");
}

void testNormalizationKeepsUnclassifiedOperands() {
    const auto module = [](std::initializer_list<std::uint32_t> instruction) {
        auto words = computeModule(40u, {
            spirvOp(4, spv::OpConstant), 2u, 30u, 3u,
            spirvOp(4, spv::OpConstant), 2u, 31u, 4u,
        }, {
            spirvOp(5, spv::OpIAdd), 2u, 12u, 30u, 31u,
            spirvOp(3, spv::OpStore), 9u, 12u,
        });
        words.insert(words.begin() + 21, instruction);
        return words;
    };
    constexpr std::uint32_t unknownDecoration = 0xfffeu;
    for (const auto& words : {
        module({spirvOp(4, spv::OpDecorate), 9u, unknownDecoration, 30u}),
        module({spirvOp(4, spv::OpDecorateId), 9u, unknownDecoration, 30u}),
        module({spirvOp(5, spv::OpMemberDecorate), 9u, 0u, unknownDecoration, 30u}),
        module({spirvOp(6, spv::OpCooperativeMatrixMulAddKHR), 2u, 13u, 30u, 30u, 31u}),
    }) {
        check(normalizedOrEmpty(words, "an unclassified instruction or decoration was rejected") == words, "a module with unclassified operand kinds was normalized");
    }
}

void testNormalizationKeepsIdOperands() {
    constexpr std::array<std::uint32_t, 4> values{spv::ScopeWorkgroup, 4u, 8u, 16u};
    const auto normalize = [&](const std::array<std::uint32_t, 4>& operands, std::uint32_t copy) {
        auto words = computeModule(60u, {
            spirvOp(4, spv::OpConstant), 2u, 20u, operands[0],
            spirvOp(4, spv::OpConstant), 2u, 21u, operands[1],
            spirvOp(4, spv::OpConstant), 2u, 22u, operands[2],
            spirvOp(4, spv::OpConstant), 2u, 23u, operands[3],
            spirvOp(4, spv::OpConstant), 2u, copy, values[0],
            spirvOp(4, spv::OpConstant), 2u, copy + 1u, values[1],
            spirvOp(4, spv::OpConstant), 2u, copy + 2u, values[2],
            spirvOp(4, spv::OpConstant), 2u, copy + 3u, values[3],
        }, {
            spirvOp(5, spv::OpIAdd), 2u, 12u, copy, copy + 1u,
            spirvOp(5, spv::OpIAdd), 2u, 13u, copy + 2u, copy + 3u,
            spirvOp(3, spv::OpStore), 9u, 12u,
            spirvOp(3, spv::OpStore), 9u, 13u,
        });
        const auto mode = std::ranges::find(words, spirvOp(6, spv::OpExecutionMode));
        const std::array modeId{spirvOp(6, spv::OpExecutionModeId), 10u, static_cast<std::uint32_t>(spv::ExecutionModeLocalSizeId), 21u, 22u, 23u};
        std::ranges::copy(modeId, mode);
        words.insert(mode + modeId.size(), {spirvOp(4, spv::OpDecorateId), 9u, spv::DecorationUniformId, 20u});
        words.insert(words.begin() + 7, {spirvOp(2, spv::OpCapability), spv::CapabilityUniformDecoration});
        return normalizedOrEmpty(words, "a module with OpDecorateId and OpExecutionModeId was rejected");
    };
    const auto normalized = normalize(values, 30u);
    check(!normalized.empty() && normalized == normalize(values, 40u), "renumbering function constants changed a module with annotation and execution mode IDs");
    const auto decorations = instructionsOf(normalized, spv::OpDecorateId);
    const auto modes = instructionsOf(normalized, spv::OpExecutionModeId);
    const auto adds = instructionsOf(normalized, spv::OpIAdd);
    const auto constants = constantsOf(normalized);
    check(decorations.size() == 1u && modes.size() == 1u && adds.size() == 2u, "normalization lost an ID-bearing instruction");
    if (decorations.size() == 1u && modes.size() == 1u && adds.size() == 2u) {
        const std::array ids{decorations[0][3], modes[0][3], modes[0][4], modes[0][5]};
        check(ids == std::array{adds[0][3], adds[0][4], adds[1][3], adds[1][4]}, "function operands did not remap to the constants used by UniformId and LocalSizeId");
        check(constants.size() == ids.size(), "normalization retained duplicate constants or lost ID operands");
        for (std::size_t index = 0; index < ids.size(); ++index) {
            const auto found = constants.find(ids[index]);
            check(found != constants.end() && found->second == std::vector<std::uint32_t>{values[index]}, "an annotation or execution mode ID lost its constant");
        }
    }
    for (std::size_t index = 0; index < values.size(); ++index) {
        auto changed = values;
        ++changed[index];
        const auto distinct = normalize(changed, 30u);
        check(!distinct.empty() && distinct != normalized, "changing an annotation or execution mode constant did not change the normalized module");
    }
}

void testNormalizationDecodesEmittedExtensionOpcodes() {
    const auto module = [](std::uint32_t addend, std::uint32_t scope) {
        auto words = computeModule(60u, {
            spirvOp(3, spv::OpTypeFloat), 20u, 32u,
            spirvOp(4, spv::OpTypeInt), 21u, 64u, 0u,
            spirvOp(4, spv::OpConstant), 20u, addend, 0x3f800000u,
            spirvOp(4, spv::OpConstant), 2u, scope, static_cast<std::uint32_t>(spv::ScopeSubgroup),
        }, {
            spirvOp(6, spv::OpFmaKHR), 20u, 40u, addend, addend, addend,
            spirvOp(4, spv::OpReadClockKHR), 21u, 41u, scope,
        });
        return words;
    };
    const auto first = normalizedOrEmpty(module(30u, 31u), "a module with extension opcodes was not normalized");
    const auto second = normalizedOrEmpty(module(35u, 36u), "a module with extension opcodes was not normalized");
    check(!first.empty() && first == second, "modules that differ only in the ids of constants used by OpFmaKHR and OpReadClockKHR were normalized to different words");
}

void testNormalizationReadsSixtyFourBitSwitchLiterals() {
    const auto module = computeModule(60u, {
        spirvOp(4, spv::OpTypeInt), 30u, 64u, 0u,
        spirvOp(5, spv::OpConstant), 30u, 31u, 5u, 0u,
        spirvOp(4, spv::OpConstant), 2u, 32u, 3u,
        spirvOp(4, spv::OpConstant), 2u, 33u, 3u,
    }, {
        spirvOp(3, spv::OpSelectionMerge), 40u, 0u,
        spirvOp(6, spv::OpSwitch), 31u, 40u, 0u, 32u, 41u,
        spirvOp(2, spv::OpLabel), 41u,
        spirvOp(5, spv::OpIAdd), 2u, 12u, 33u, 32u,
        spirvOp(3, spv::OpStore), 9u, 12u,
        spirvOp(2, spv::OpBranch), 40u,
        spirvOp(2, spv::OpLabel), 40u,
    });
    const auto normalized = normalizedOrEmpty(module, "a module with a 64-bit switch was not normalized");
    const auto constants = constantsOf(normalized);
    const auto switches = instructionsOf(normalized, spv::OpSwitch);
    const auto adds = instructionsOf(normalized, spv::OpIAdd);
    check(adds.size() == 1u && adds[0][3] == adds[0][4] && adds[0][3] != 32u, "the constant named by the 64-bit switch literal's high word was not renumbered");
    check(switches.size() == 1u && switches[0][3] == 0u && switches[0][4] == 32u && switches[0][5] == 41u, "a 64-bit OpSwitch case literal or target was rewritten");
    check(switches.size() == 1u && constants.contains(switches[0][1]) && constants.at(switches[0][1]) == std::vector<std::uint32_t>{5u, 0u}, "the 64-bit switch selector does not name its canonical constant");
}

void testNormalizationKeepsUnclassifiedSwitchSelectors() {
    SpirvModule declarations;
    declarations.EmitCapability(spv::CapabilityArbitraryPrecisionIntegersINTEL);
    declarations.EmitExtension("SPV_INTEL_arbitrary_precision_integers");
    const auto preamble = declarations.Finalize();
    const auto module = [&](std::uint32_t middle) {
        auto words = computeModule(60u, {
            spirvOp(4, spv::OpTypeInt), 30u, 96u, 0u,
            spirvOp(6, spv::OpConstant), 30u, 31u, 0u, 32u, 0u,
            spirvOp(4, spv::OpConstant), 2u, middle, 3u,
        }, {
            spirvOp(3, spv::OpSelectionMerge), 40u, 0u,
            spirvOp(7, spv::OpSwitch), 31u, 40u, 0u, middle, 0u, 41u,
            spirvOp(2, spv::OpLabel), 41u,
            spirvOp(3, spv::OpStore), 9u, middle,
            spirvOp(2, spv::OpBranch), 40u,
            spirvOp(2, spv::OpLabel), 40u,
        });
        words.insert(words.begin() + 7, preamble.begin() + 5, preamble.end());
        return words;
    };
    const auto first = module(32u);
    const auto second = module(33u);
    const auto normalizedFirst = normalizedOrEmpty(first, "a module with a 96-bit switch was rejected");
    const auto normalizedSecond = normalizedOrEmpty(second, "a module with a 96-bit switch was rejected");
    check(normalizedFirst != normalizedSecond, "96-bit switch cases with different middle literal words normalized to the same words");
    check(normalizedFirst == first && normalizedSecond == second, "normalization rewrote a module with a 96-bit switch");
}

void testTruncatedNamesAreRejected() {
    const auto module = computeModule(20u, {spirvOp(1, spv::OpName), spirvOp(4, spv::OpConstant), 2u, 5u, 1u}, {spirvOp(5, spv::OpIAdd), 2u, 12u, 5u, 5u, spirvOp(3, spv::OpStore), 9u, 12u});
    bool rejected = false;
    try {
        static_cast<void>(NormalizeSpirvConstants(module));
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, "an OpName without a target was normalized");
}

void testUntypedResultsAtTheBoundAreRejected() {
    auto module = computeModule(20u, {}, {spirvOp(3, spv::OpStore), 9u, 9u});
    const auto at = static_cast<std::size_t>(std::distance(module.begin(), std::find(module.begin() + 5, module.end(), spirvOp(2, spv::OpTypeVoid))));
    bool rejected = false;
    try {
        module[at + 1u] = 20u;
        static_cast<void>(NormalizeSpirvConstants(module));
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    check(rejected, "an OpTypeVoid whose result reaches the bound was normalized");
    module[at + 1u] = 19u;
    check(!normalizedOrEmpty(module, "an OpTypeVoid at bound - 1 was not normalized").empty(), "an OpTypeVoid at bound - 1 was rejected");
}

enum class CoherentLoadCase { NoStore, DeadStore, LiveStore, DeadIndexStore, LiveIndexStore, PhysicalStore, LoopLoad, NestedLoopLoad };

std::vector<std::uint32_t> coherentLoadModule(CoherentLoadCase shape, std::uint32_t& plain, std::uint32_t& coherent) {
    SpirvModule module;
    module.EmitCapability(spv::CapabilityShader);
    module.AddMemoryModel(spv::AddressingModelLogical, spv::MemoryModelGLSL450);
    const auto voidType = module.Type(spv::OpTypeVoid);
    const auto boolType = module.Type(spv::OpTypeBool);
    const auto wordType = module.Type(spv::OpTypeInt, 32u, 0u);
    const auto longType = module.Type(spv::OpTypeInt, 64u, 0u);
    const auto runtimeArray = module.Type(spv::OpTypeRuntimeArray, wordType);
    const auto block = module.Type(spv::OpTypeStruct, runtimeArray);
    module.AddAnnotation(spv::OpDecorate, block, spv::DecorationBlock);
    module.AddAnnotation(spv::OpMemberDecorate, block, 0u, spv::DecorationOffset, 0u);
    const auto two = module.Constant(spv::OpConstant, wordType, 2u);
    const auto blocks = module.Type(spv::OpTypeArray, block, two);
    const auto blocksPointer = module.Type(spv::OpTypePointer, spv::StorageClassStorageBuffer, blocks);
    const auto blockPointer = module.Type(spv::OpTypePointer, spv::StorageClassStorageBuffer, block);
    const auto wordPointer = module.Type(spv::OpTypePointer, spv::StorageClassStorageBuffer, wordType);
    const auto physicalPointer = module.Type(spv::OpTypePointer, spv::StorageClassPhysicalStorageBuffer, wordType);
    const auto privateWord = module.Type(spv::OpTypePointer, spv::StorageClassPrivate, wordType);
    const auto privateBool = module.Type(spv::OpTypePointer, spv::StorageClassPrivate, boolType);
    plain = module.DefineGlobalVariable(blocksPointer, spv::StorageClassStorageBuffer);
    coherent = module.DefineGlobalVariable(blocksPointer, spv::StorageClassStorageBuffer);
    for (const auto variable : {plain, coherent}) {
        module.AddAnnotation(spv::OpDecorate, variable, spv::DecorationDescriptorSet, 1u);
        module.AddAnnotation(spv::OpDecorate, variable, spv::DecorationBinding, 65u);
        module.AddAnnotation(spv::OpDecorate, variable, spv::DecorationAliased);
    }
    module.AddAnnotation(spv::OpDecorate, coherent, spv::DecorationCoherent);
    const auto output = module.DefineGlobalVariable(privateWord, spv::StorageClassPrivate);
    const auto flag = module.DefineGlobalVariable(privateBool, spv::StorageClassPrivate);
    const auto zero = module.Constant(spv::OpConstant, wordType, 0u);
    const auto one = module.Constant(spv::OpConstant, wordType, 1u);
    const auto outside = module.Constant(spv::OpConstant, wordType, 0xffffffffu);
    const auto falseValue = module.Constant(spv::OpConstantFalse, boolType);
    const auto address = module.Constant(spv::OpConstant, longType, 0x10000u, 0u);
    const auto mainId = module.AllocateId();
    module.EmitEntryPoint(spv::ExecutionModelGLCompute, mainId, "main", {});
    module.AddExecutionMode(mainId, spv::ExecutionModeLocalSize, 1u, 1u, 1u);
    module.AddFunction(spv::OpFunction, voidType, mainId, spv::FunctionControlMaskNone, module.Type(spv::OpTypeFunction, voidType));
    module.AddFunction(spv::OpLabel, module.AllocateId());
    const auto unknown = module.AllocateId();
    module.AddFunction(spv::OpLoad, boolType, unknown, flag);
    const auto element = [&](std::uint32_t slot, std::uint32_t index) {
        const auto chain = module.AllocateId();
        module.AddFunction(spv::OpAccessChain, blockPointer, chain, coherent, slot);
        const auto word = module.AllocateId();
        module.AddFunction(spv::OpAccessChain, wordPointer, word, chain, zero, index);
        return word;
    };
    const auto load = [&] {
        const auto value = module.AllocateId();
        module.AddFunction(spv::OpLoad, wordType, value, element(zero, zero), spv::MemoryAccessVolatileMask);
        module.AddFunction(spv::OpStore, output, value);
    };
    if (shape == CoherentLoadCase::LoopLoad) {
        const auto header = module.AllocateId();
        const auto body = module.AllocateId();
        const auto next = module.AllocateId();
        const auto merge = module.AllocateId();
        module.AddFunction(spv::OpBranch, header);
        module.AddFunction(spv::OpLabel, header);
        module.AddFunction(spv::OpLoopMerge, merge, next, spv::LoopControlMaskNone);
        module.AddFunction(spv::OpBranch, body);
        module.AddFunction(spv::OpLabel, body);
        load();
        module.AddFunction(spv::OpBranch, next);
        module.AddFunction(spv::OpLabel, next);
        module.AddFunction(spv::OpBranchConditional, unknown, header, merge);
        module.AddFunction(spv::OpLabel, merge);
    } else if (shape == CoherentLoadCase::NestedLoopLoad) {
        const auto innerHeader = module.AllocateId();
        const auto innerNext = module.AllocateId();
        const auto innerMerge = module.AllocateId();
        const auto outerHeader = module.AllocateId();
        const auto outerNext = module.AllocateId();
        const auto outerMerge = module.AllocateId();
        module.AddFunction(spv::OpBranch, outerHeader);
        module.AddFunction(spv::OpLabel, outerHeader);
        module.AddFunction(spv::OpLoopMerge, outerMerge, outerNext, spv::LoopControlMaskNone);
        module.AddFunction(spv::OpBranch, innerHeader);
        module.AddFunction(spv::OpLabel, innerHeader);
        module.AddFunction(spv::OpLoopMerge, innerMerge, innerNext, spv::LoopControlMaskNone);
        module.AddFunction(spv::OpBranch, innerNext);
        module.AddFunction(spv::OpLabel, innerNext);
        module.AddFunction(spv::OpBranchConditional, unknown, innerHeader, innerMerge);
        module.AddFunction(spv::OpLabel, innerMerge);
        load();
        module.AddFunction(spv::OpBranch, outerNext);
        module.AddFunction(spv::OpLabel, outerNext);
        module.AddFunction(spv::OpBranchConditional, unknown, outerHeader, outerMerge);
        module.AddFunction(spv::OpLabel, outerMerge);
    } else {
        load();
    }
    if (shape == CoherentLoadCase::DeadStore || shape == CoherentLoadCase::LiveStore) {
        auto guard = unknown;
        if (shape == CoherentLoadCase::DeadStore) {
            guard = module.AllocateId();
            module.AddFunction(spv::OpLogicalAnd, boolType, guard, unknown, falseValue);
        }
        const auto store = module.AllocateId();
        const auto merge = module.AllocateId();
        module.AddFunction(spv::OpSelectionMerge, merge, spv::SelectionControlMaskNone);
        module.AddFunction(spv::OpBranchConditional, guard, store, merge);
        module.AddFunction(spv::OpLabel, store);
        module.AddFunction(spv::OpStore, element(one, zero), one, spv::MemoryAccessVolatileMask);
        module.AddFunction(spv::OpBranch, merge);
        module.AddFunction(spv::OpLabel, merge);
    }
    if (shape == CoherentLoadCase::DeadIndexStore || shape == CoherentLoadCase::LiveIndexStore) {
        auto guard = unknown;
        if (shape == CoherentLoadCase::DeadIndexStore) {
            guard = module.AllocateId();
            module.AddFunction(spv::OpLogicalAnd, boolType, guard, unknown, falseValue);
        }
        const auto index = module.AllocateId();
        module.AddFunction(spv::OpSelect, wordType, index, guard, zero, outside);
        module.AddFunction(spv::OpStore, element(one, index), one, spv::MemoryAccessVolatileMask);
    }
    if (shape == CoherentLoadCase::PhysicalStore) {
        const auto pointer = module.AllocateId();
        module.AddFunction(spv::OpConvertUToPtr, physicalPointer, pointer, address);
        module.AddFunction(spv::OpStore, pointer, one, spv::MemoryAccessAlignedMask, 4u);
    }
    module.AddFunction(spv::OpReturn);
    module.AddFunction(spv::OpFunctionEnd);
    return module.Finalize();
}

void testIncoherentReadOnlyLoads() {
    struct Shape {
        CoherentLoadCase shape;
        bool incoherent;
        const char* what;
    };
    const std::array shapes{
        Shape{CoherentLoadCase::NoStore, true, "a coherent load in a program without stores stayed coherent"},
        Shape{CoherentLoadCase::DeadStore, true, "a coherent load stayed coherent although the only store is behind a false guard"},
        Shape{CoherentLoadCase::LiveStore, false, "a coherent load became incoherent in a program that stores to a buffer"},
        Shape{CoherentLoadCase::DeadIndexStore, true, "a coherent load stayed coherent although a false guard puts the only store at the index past every buffer"},
        Shape{CoherentLoadCase::LiveIndexStore, false, "a coherent load became incoherent in a program whose store index has a live guard"},
        Shape{CoherentLoadCase::PhysicalStore, false, "a coherent load became incoherent in a program that stores through a buffer address"},
        Shape{CoherentLoadCase::LoopLoad, false, "a coherent load inside a loop became incoherent"},
        Shape{CoherentLoadCase::NestedLoopLoad, false, "a coherent load after an inner loop whose header has the lower id became incoherent inside the outer loop"}};
    for (const auto& shape : shapes) {
        std::uint32_t plain = 0;
        std::uint32_t coherent = 0;
        const auto words = coherentLoadModule(shape.shape, plain, coherent);
        const auto rewritten = UseIncoherentReadOnlyLoads(words);
        if (!shape.incoherent) {
            check(rewritten == words, shape.what);
            continue;
        }
        bool coherentChain = false;
        bool volatileLoad = false;
        bool plainChain = false;
        std::set<std::uint32_t> loadPointers;
        std::map<std::uint32_t, std::uint32_t> chainBase;
        for (std::size_t cursor = 5; cursor < rewritten.size(); cursor += rewritten[cursor] >> 16u) {
            const auto op = rewritten[cursor] & 0xffffu;
            if (op == spv::OpAccessChain) {
                const auto base = chainBase.contains(rewritten[cursor + 3u]) ? chainBase.at(rewritten[cursor + 3u]) : rewritten[cursor + 3u];
                chainBase[rewritten[cursor + 2u]] = base;
                coherentChain = coherentChain || base == coherent;
                plainChain = plainChain || base == plain;
            }
            if (op == spv::OpLoad && (rewritten[cursor] >> 16u) > 4u && chainBase.contains(rewritten[cursor + 3u])) volatileLoad = volatileLoad || (rewritten[cursor + 4u] & spv::MemoryAccessVolatileMask) != 0u;
        }
        check(plainChain && !coherentChain && !volatileLoad, shape.what);
        check(rewritten.size() == words.size(), "making coherent loads incoherent changed the module size");
    }
}

int main() {
    testNormalizedConstantsIgnoreDeadValuesAndDeclarationOrder();
    testNormalizedConstantsDeclineIncompleteSwitchCases();
    testNormalizedConstantsDeclineTruncatedMemoryOperands();
    testNormalizedIdsStayBelowTheInputBound();
    testNormalizedWordsIgnoreTheInputBoundAndAreIdempotent();
    testNormalizationKeepsDecoratedConstants();
    testNormalizationDropsDeadCompositeChains();
    testNormalizationKeepsFloatBitPatternsApart();
    testNormalizationDecodesSpecConstantOperations();
    testNormalizationKeepsUnclassifiedExtendedInstructions();
    testNormalizationDecodesKnownExtendedInstructions();
    testNormalizationKeepsConditionalDecorationOperands();
    testNormalizationKeepsUnclassifiedOperands();
    testNormalizationKeepsIdOperands();
    testNormalizationDecodesEmittedExtensionOpcodes();
    testNormalizationReadsSixtyFourBitSwitchLiterals();
    testNormalizationKeepsUnclassifiedSwitchSelectors();
    testTruncatedNamesAreRejected();
    testUntypedResultsAtTheBoundAreRejected();
    testFoldedBitcastsAndNanTests();
    testUnusedExtendedInstructionsAreRemoved();
    testFullMasksAreFolded();
    testDominatingValuesAreReused();
    testUnreachableMergeBlockBeforeItsHeader();
    testFoldedBitNanTests();
    testFoldingLeavesNoDeadBlocksOrConstants();
    testEarlyReturnNestedSelectionKeepsOuterMerge();
    testIdsBeyondTheBoundAreRejected();
    testStructExtractsAreNotShuffled();
    testValueRoundsDoNotRebuildTheControlFlow();
    testPrivateCompositeTableLoadFolding();
    testSelectTreeOverSpecializedFormatFolds();
    testSpecializedIdentitiesFold();
    testIdTableForgetsClearedIds();
    testDecorationLookupFollowsItsTarget();
    testRepeatedTypesShareOneId();
    testOperandShapesDoNotCollide();
    testOperandKindsAgree();
    testDecoratedTypesStayDistinct();
    testConstantsShareOneId();
    testOperandFreeConstantsShareOneId();
    testIdsSurviveInterleavedAllocation();
    testModulesAreIndependent();
    testIdsStayUniqueBeyondCacheCapacity();
    testUnusedWideConstantsLeaveWithTheirType();
    testUncalledFunctionsAreRemoved();
    testEmittedWordsAreStable();
    testLogicOfOneKnownOperandDecidesABranch();
    testBlockBallotsOfOnePredicateShareOneBallot();
    testInternedSpirvSharesEqualWords();
    testInternedSpirvReleasesUnusedWords();
    testInstructionLengthBounds();
    testDeferredPhiValidation();
    testIncoherentReadOnlyLoads();
    if (failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    return 0;
}
