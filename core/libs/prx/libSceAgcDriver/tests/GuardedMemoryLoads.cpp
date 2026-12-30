#define SPV_ENABLE_UTILITY_CODE
#include <spirv/unified1/spirv.hpp>
#undef SPV_ENABLE_UTILITY_CODE
#include <spirv/unified1/GLSL.std.450.h>
#include "ControlFlow/GraphBuilder.hpp"
#include "ControlFlow/Structurizer.hpp"
#include "RuntimeAbi.hpp"
#include "IntermediateRepresentation/IrProgram.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "Translation/InstructionTranslator.hpp"
#include "Translation/ShaderInputInfoBuilder.hpp"
#include "Optimization/ShaderStageInputInfo.hpp"
#include "SpirvBackend/SpirvEmitter.hpp"
#include "SpirvBackend/SpirvAnalysis.hpp"
#include "SpirvBackend/SpirvBda.hpp"
#include "SpirvBackend/SpirvEmitterState.hpp"
#include "PipelineSpecialization.hpp"
#include "Recompiler.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr std::uint32_t PoolDwords = 514u;
constexpr std::uint32_t SplitLoadDwords = 2048u;
constexpr std::uint32_t PoolHeader = 2u;
constexpr std::uint32_t BufferDwords = 16u;

using namespace ShaderRecompiler;

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

struct LoadCase {
    ResourceKind kind;
    IrOpcode opcode;
    IrType type;
    std::uint32_t bits = 32;
    std::uint32_t components = 1;
    IrShaderStage stage = IrShaderStage::Compute;
    bool coherent = true;
    bool written = false;
    bool store = false;
    bool atomic = false;
    std::optional<std::uint32_t> liftedComponent = std::nullopt;
    bool atomicLoads = false;
};

constexpr std::uint32_t LiftedOffsetDword = 1u;
constexpr std::uint32_t FixtureBufferWord3 = 0x30001000u;

using Coordinates = std::array<std::uint32_t, 3>;

struct SplitWaveLoad {
    Coordinates threads;
    std::uint32_t axis;
};

struct Invocation {
    Coordinates chunkBase;
    Coordinates hostGroup;
    std::uint32_t lane;
};

std::vector<std::uint32_t> emitLoad(const LoadCase& test, bool active, std::uint32_t offset, std::uint32_t records, bool robust, bool exact = false, bool valid = true, std::uint32_t misalignment = 0, const SplitWaveLoad* split = nullptr) {
    IrProgram program;
    program.SetWaveSize(split ? 64u : 32u);
    program.Resources().stage = test.stage;
    program.Resources().srtPlanComplete = true;
    program.Resources().resourceTrackingComplete = true;
    program.Metadata().shaderInfoComplete = true;
    program.Metadata().bindingLayoutComplete = true;
    auto& block = program.CreateBlock();
    program.SetEntryBlock(block);
    program.BlockOrder().push_back(&block);
    program.Metadata().blockInfo.emplace_back();
    const auto constant = [&](std::uint32_t number) -> IrValue& {
        auto& value = program.CreateValue(IrOpcode::Void, IrType::U32);
        value.SetImmediateU32(number);
        return value;
    };
    const auto emit = [&](IrOpcode opcode, IrType type, std::initializer_list<IrValue*> arguments) -> IrValue& {
        auto& value = program.CreateValue(opcode, type);
        for (auto* argument : arguments) value.AddArgument(argument);
        block.AppendInstruction(&value);
        return value;
    };
    auto& enabled = program.CreateValue(IrOpcode::Void, IrType::Bool);
    enabled.SetImmediateBool(active);
    auto& zero = constant(0);
    auto& address = constant(offset);
    MemoryInfo memory;
    memory.kind = test.kind;
    memory.dataBits = test.bits;
    memory.dataDwords = test.components;
    memory.componentCount = test.components;
    if (test.liftedComponent) {
        memory.liftedOffsetSlot = 0;
        memory.componentIndex = *test.liftedComponent;
        memory.componentCount = 2;
        memory.offset = 0x1000u;
    }
    program.Resources().memoryInfo.push_back(memory);
    if (test.kind == ResourceKind::Scratch) {
        program.Info().scratchDwords = 16;
        auto& handle = emit(IrOpcode::GetScratchResource, IrType::AddressResource, {});
        emit(test.opcode, test.type, {&handle, &address, &zero, &enabled});
    } else if (test.kind == ResourceKind::Buffer || test.kind == ResourceKind::ScalarBuffer) {
        program.Resources().memoryInfo.front().coherent = test.coherent;
        program.Info().buffers.emplace_back().read = true;
        program.Info().buffers.front().written = test.written;
        program.Info().buffers.front().atomic = test.atomic;
        program.Metadata().bindings.descriptors.push_back({DescriptorBindingKind::Buffers, {0}});
        program.Metadata().bindings.pushDataStartDword = 0;
        program.Metadata().bindings.memoryOffsetCount = 1;
        program.Metadata().bindings.liftedOffsetCount = test.liftedComponent ? 1u : 0u;
        require(program.Metadata().bindings.LiftedOffsetDword() == LiftedOffsetDword, "the lifted offset is not the second shader data word");
        auto& size = constant(records);
        auto& base = constant(valid ? 0x100u + misalignment : 0u);
        auto& format = constant(FixtureBufferWord3);
        auto& handle = emit(IrOpcode::GetBufferResource, IrType::BufferResource, {&base, &zero, &size, &format});
        auto* byteOffset = &address;
        if (split) {
            auto& global = emit(IrOpcode::GetBuiltin, IrType::U32, {&constant(static_cast<std::uint32_t>(StageInputKind::GlobalInvocationId)), &constant(split->axis)});
            byteOffset = &emit(IrOpcode::IMul32, IrType::U32, {&global, &constant(4u)});
        }
        if (test.kind == ResourceKind::ScalarBuffer) emit(test.opcode, test.type, {&handle, byteOffset});
        else if (test.store || test.atomic) emit(test.opcode, test.type, {&handle, &zero, byteOffset, &zero, &constant(0x12345678u), &enabled});
        else emit(test.opcode, test.type, {&handle, &zero, byteOffset, &zero, &zero, &enabled});
    } else {
        if (test.kind == ResourceKind::Gds) program.Metadata().bindings.descriptors.push_back({DescriptorBindingKind::Gds, {0}});
        emit(test.opcode, test.type, {&address, &enabled});
    }
    ShaderComputeInputInfo compute;
    std::ranges::copy(split ? split->threads : Coordinates{32, 1, 1}, compute.threadsNum);
    compute.ldsSizeDwords = split ? 0u : 16u;
    compute.scratchSizeDwords = split ? 0u : 16u;
    compute.hostSubgroupSize = 32;
    compute.waveSize = program.WaveSize();
    ShaderStageInputInfo inputs;
    ShaderPixelInputInfo pixel;
    if (test.stage == IrShaderStage::Pixel) inputs.pixel = &pixel;
    else inputs.compute = &compute;
    CompiledBindingLayout bindings;
    bindings.layout = program.Metadata().bindings;
    SpirvTargetOptions target{};
    target.vulkanVersion = 0x00401000;
    target.spirvVersion = 0x00010300;
    target.subgroupSize = 32;
    target.robustBufferAccess2 = robust;
    target.exactRobustLoads = exact;
    target.coherentBufferAtomics = test.atomicLoads;
    constexpr std::array<std::uint32_t, 1> wideCapabilities{spv::CapabilityInt64};
    if (test.atomic || test.kind == ResourceKind::ScalarBuffer) target.supportedCapabilities = wideCapabilities;
    target.spannedWaves = split != nullptr;
    target.splitWaveGroups = split != nullptr;
    SpirvEmitInfo info;
    auto module = SpirvEmitter().Emit(program, inputs, bindings, target, &info);
    if (split) require(info.groupMultiplier == split->threads[0] * split->threads[1] * split->threads[2] / 64u, "expected a split-wave load");
    return module;
}

class AccessTrace {
public:
    AccessTrace(const std::vector<std::uint32_t>& module, std::uint32_t misalignment = 0, const Invocation* invocation = nullptr, std::uint32_t bufferLength = BufferDwords, std::uint32_t descriptorOffset = 0, std::optional<std::uint32_t> liftedOffset = std::nullopt)
        : words(module), misalignment(misalignment), invocation(invocation), bufferLength(bufferLength), descriptorOffset(descriptorOffset), liftedOffset(liftedOffset) {
        require(words.size() >= 5, "SPIR-V module header is missing");
        for (std::size_t offset = 5; offset < words.size();) {
            const auto count = words[offset] >> 16;
            require(count != 0 && count <= words.size() - offset, "SPIR-V instruction is truncated");
            const auto instruction = std::span(words).subspan(offset, count);
            const auto opcode = static_cast<spv::Op>(instruction[0] & 0xffff);
            bool result = false;
            bool type = false;
            spv::HasResultAndType(opcode, &result, &type);
            if (result) definitions.emplace(instruction[type ? 2 : 1], instruction);
            if (opcode == spv::OpName) names.emplace(instruction[1], std::string(reinterpret_cast<const char*>(instruction.data() + 2)));
            if (opcode == spv::OpDecorate && instruction[2] == spv::DecorationSpecId) specializations.emplace(instruction[1], instruction[3]);
            if (invocation && opcode == spv::OpDecorate && instruction[2] == spv::DecorationBuiltIn)
                require(instruction[3] != spv::BuiltInGlobalInvocationId, "split-wave load declared the host global invocation ID");
            if (opcode == spv::OpLabel) labels.emplace(instruction[1], offset);
            if (opcode == spv::OpEntryPoint) entryFunction = instruction[2];
            offset += count;
        }
    }

    std::vector<std::uint32_t> Run() {
        std::size_t cursor = 0;
        bool entry = false;
        for (std::size_t offset = 5; offset < words.size(); offset += words[offset] >> 16) {
            const auto opcode = static_cast<spv::Op>(words[offset] & 0xffff);
            if (opcode == spv::OpFunction) entry = words[offset + 2] == entryFunction;
            if (entry && opcode == spv::OpLabel) { cursor = offset; break; }
        }
        require(cursor != 0, "SPIR-V entry block is missing");
        std::vector<std::uint32_t> reads;
        std::uint32_t previous = 0;
        std::uint32_t current = 0;
        const bool pooled = std::ranges::any_of(names, [](const auto& entry) { return entry.second == "scratch_pool"; });
        if (pooled) {
            std::size_t scan = cursor;
            for (; scan < words.size() && (words[scan] & 0xffff) != spv::OpControlBarrier; scan += words[scan] >> 16) {
                if ((words[scan] & 0xffff) == spv::OpLabel) current = words[scan + 1];
            }
            require(scan < words.size(), "scratch pool slot acquisition has no workgroup barrier");
            cursor = scan + (words[scan] >> 16);
        }
        for (std::size_t steps = 0; steps < 4096; ++steps) {
            const auto instruction = std::span(words).subspan(cursor, words[cursor] >> 16);
            const auto opcode = static_cast<spv::Op>(instruction[0] & 0xffff);
            if (opcode == spv::OpLabel) current = instruction[1];
            if (opcode == spv::OpPhi) {
                bool found = false;
                for (std::size_t index = 3; index + 1 < instruction.size(); index += 2) {
                    if (instruction[index + 1] == previous) { phiValues[instruction[2]] = instruction[index]; found = true; }
                }
                require(found, "SPIR-V phi has no incoming edge for the executed path");
            }
            if ((opcode == spv::OpLoad || opcode == spv::OpAtomicLoad) && isGuestPointer(instruction[3])) {
                const auto pointer = definition(instruction[3]);
                require((pointer[0] & 0xffff) == spv::OpAccessChain, "guest read is not an indexed access");
                reads.push_back(value(pointer.back()));
                if (rootName(instruction[3]) == "scratch_dwords") require(pointerStorage(instruction[3]) == spv::StorageClassFunction, "scratch selection accessed non-private storage");
                if (rootName(instruction[3]) == "scratch_pool") require(pointerStorage(instruction[3]) == spv::StorageClassStorageBuffer, "scratch pool accessed outside a storage buffer");
                if (opcode == spv::OpAtomicLoad) {
                    require(rootName(instruction[3]).starts_with("buffers"), "atomic guest read is not a buffer read");
                    require(instruction.size() == 6 && value(instruction[4]) == spv::ScopeDevice && value(instruction[5]) == spv::MemorySemanticsMaskNone, "atomic buffer read is not a relaxed device-scope load");
                    ++atomicReads;
                } else if (rootName(instruction[3]).starts_with("buffers")) {
                    require(instruction.size() == 5 && (instruction[4] & spv::MemoryAccessVolatileMask), "coherent buffer read lost its volatile access");
                    ++volatileReads;
                }
            }
            if (opcode == spv::OpAtomicIAdd && isGuestPointer(instruction[3])) reads.push_back(value(definition(instruction[3]).back()));
            if (opcode == spv::OpStore && isGuestPointer(instruction[1])) reads.push_back(value(definition(instruction[1]).back()));
            if (opcode == spv::OpBranch || opcode == spv::OpBranchConditional) {
                const auto destination = opcode == spv::OpBranch ? instruction[1] : instruction[value(instruction[1]) ? 2 : 3];
                previous = current;
                cursor = labels.at(destination);
                continue;
            }
            if (opcode == spv::OpReturn) return reads;
            require(opcode != spv::OpFunctionCall && opcode != spv::OpSwitch && opcode != spv::OpLoopMerge, "access fixture unexpectedly requires a call, switch or loop");
            cursor += instruction.size();
            require(cursor < words.size(), "SPIR-V execution fell outside the function");
        }
        throw std::runtime_error("SPIR-V access trace exceeded its bounded instruction budget");
    }

    std::size_t volatileReads = 0;
    std::size_t atomicReads = 0;

private:
    std::span<const std::uint32_t> definition(std::uint32_t id) const {
        const auto found = definitions.find(id);
        require(found != definitions.end(), "SPIR-V access condition refers to an undefined value");
        return found->second;
    }

    std::string rootName(std::uint32_t id) const {
        const auto instruction = definition(id);
        if ((instruction[0] & 0xffff) == spv::OpAccessChain) return rootName(instruction[3]);
        const auto found = names.find(id);
        return found == names.end() ? std::string() : found->second;
    }

    std::uint32_t pointerStorage(std::uint32_t id) const {
        const auto instruction = definition(id);
        if ((instruction[0] & 0xffff) == spv::OpAccessChain) return pointerStorage(instruction[3]);
        require((instruction[0] & 0xffff) == spv::OpVariable, "access pointer has no variable root");
        return instruction[3];
    }

    bool isGuestPointer(std::uint32_t id) const {
        const auto name = rootName(id);
        return name == "lds_dwords" || name == "gds" || name == "scratch_dwords" || name == "scratch_pool" || name.starts_with("buffers");
    }

    std::uint32_t value(std::uint32_t id) const { return static_cast<std::uint32_t>(wideValue(id)); }

    std::uint64_t wideValue(std::uint32_t id) const {
        const auto type = definition(definition(id)[1]);
        const auto result = untruncated(id);
        return (type[0] & 0xffff) == spv::OpTypeInt && type[2] == 32u ? static_cast<std::uint32_t>(result) : result;
    }

    std::uint64_t untruncated(std::uint32_t id) const {
        const auto instruction = definition(id);
        const auto opcode = static_cast<spv::Op>(instruction[0] & 0xffff);
        const auto argument = [&](std::size_t index) { return wideValue(instruction[index]); };
        switch (opcode) {
        case spv::OpConstantTrue: return 1;
        case spv::OpConstantFalse: case spv::OpConstantNull: return 0;
        case spv::OpConstant: return instruction[3] | (instruction.size() > 4 ? static_cast<std::uint64_t>(instruction[4]) << 32u : 0u);
        case spv::OpUConvert: return argument(3);
        case spv::OpSpecConstant: {
            const auto spec = specializations.at(id);
            if (invocation && PipelineSpecialization::IsWorkgroupOffset(spec))
                return invocation->chunkBase.at(spec - PipelineSpecialization::WorkgroupOffsetBase);
            if (spec == PipelineSpecialization::BufferBase) return 0;
            if (spec == PipelineSpecialization::BufferBase + 1) return FixtureBufferWord3;
            if (spec == PipelineSpecialization::BufferBase + 2) return 0;
            if (spec == PipelineSpecialization::BufferBase + 3) return misalignment;
            if (spec == PipelineSpecialization::PushDataOffset) return 0;
            throw std::runtime_error("unexpected specialization in access fixture");
        }
        case spv::OpSelect: return argument(3) ? argument(4) : argument(5);
        case spv::OpPhi: return value(phiValues.at(id));
        case spv::OpIAdd: return argument(3) + argument(4);
        case spv::OpISub: return argument(3) - argument(4);
        case spv::OpExtInst:
            require(instruction[4] == GLSLstd450UMin, "unsupported extended instruction in access condition");
            return std::min(argument(5), argument(6));
        case spv::OpIMul: return argument(3) * argument(4);
        case spv::OpShiftLeftLogical:
            require(argument(4) < 32, "undefined shift in access condition");
            return argument(3) << argument(4);
        case spv::OpShiftRightLogical:
            require(argument(4) < 32, "undefined shift in access condition");
            return argument(3) >> argument(4);
        case spv::OpBitwiseAnd: return argument(3) & argument(4);
        case spv::OpBitwiseOr: return argument(3) | argument(4);
        case spv::OpBitFieldUExtract: {
            const auto count = argument(5);
            require(count <= 32 && argument(4) <= 32 - count, "invalid bitfield in access condition");
            return (argument(3) >> argument(4)) & (count == 32 ? 0xffffffffu : (1u << count) - 1);
        }
        case spv::OpIEqual: return argument(3) == argument(4);
        case spv::OpINotEqual: return argument(3) != argument(4);
        case spv::OpULessThan: return argument(3) < argument(4);
        case spv::OpULessThanEqual: return argument(3) <= argument(4);
        case spv::OpUGreaterThanEqual: return argument(3) >= argument(4);
        case spv::OpLogicalAnd: return argument(3) && argument(4);
        case spv::OpLogicalOr: return argument(3) || argument(4);
        case spv::OpLogicalNot: return !argument(3);
        case spv::OpArrayLength:
            require(isGuestPointer(instruction[3]), "unknown array length in access fixture");
            if (invocation && rootName(instruction[3]).starts_with("buffers")) return SplitLoadDwords;
            if (rootName(instruction[3]).starts_with("buffers")) return bufferLength;
            return rootName(instruction[3]) == "scratch_pool" ? PoolDwords : rootName(instruction[3]) == "gds" ? 16 + RuntimeAbi::GdsMetadataDwords : 16;
        case spv::OpUMod: return argument(3) % argument(4);
        case spv::OpUDiv: return argument(3) / argument(4);
        case spv::OpAtomicIDecrement: return 0;
        case spv::OpLoad:
            if (invocation) {
                const auto name = rootName(instruction[3]);
                if (name == "gl_WorkGroupID") return invocation->hostGroup.at(value(definition(instruction[3]).back()));
                if (name == "gl_LocalInvocationIndex") return invocation->lane;
                if (name == "gl_SubgroupID") return invocation->lane / 32u;
                if (name == "gl_SubgroupInvocationID") return invocation->lane % 32u;
            }
            require(!isGuestPointer(instruction[3]), "guest data unexpectedly controls a fixture access");
            require(rootName(instruction[3]) == "vsharp" || rootName(instruction[3]) == "scratch_pool_slot" || rootName(instruction[3]) == "gl_LocalInvocationIndex" || rootName(instruction[3]).find("subgroup") != std::string::npos, "unknown input to access condition");
            if (rootName(instruction[3]) == "vsharp") return liftedOffset && value(definition(instruction[3]).back()) == LiftedOffsetDword ? *liftedOffset : descriptorOffset;
            return 0;
        default: throw std::runtime_error("unsupported opcode in access condition: " + std::to_string(opcode));
        }
    }

    const std::vector<std::uint32_t>& words;
    std::uint32_t misalignment;
    const Invocation* invocation;
    std::uint32_t bufferLength;
    std::uint32_t descriptorOffset;
    std::optional<std::uint32_t> liftedOffset;
    std::uint32_t entryFunction = 0;
    std::map<std::uint32_t, std::span<const std::uint32_t>> definitions;
    std::map<std::uint32_t, std::string> names;
    std::map<std::uint32_t, std::uint32_t> specializations;
    std::map<std::uint32_t, std::size_t> labels;
    std::map<std::uint32_t, std::uint32_t> phiValues;
};

constexpr std::uint32_t Unreachable = 0xffffffffu;

std::uint32_t ldsLength(const std::vector<std::uint32_t>& words) {
    std::map<std::uint32_t, std::span<const std::uint32_t>> definitions;
    std::uint32_t variable = 0;
    for (std::size_t offset = 5; offset < words.size(); offset += words[offset] >> 16) {
        const auto instruction = std::span(words).subspan(offset, words[offset] >> 16);
        const auto opcode = static_cast<spv::Op>(instruction[0] & 0xffff);
        if (opcode == spv::OpName && std::string(reinterpret_cast<const char*>(instruction.data() + 2)) == "lds_dwords") variable = instruction[1];
        bool result = false;
        bool type = false;
        spv::HasResultAndType(opcode, &result, &type);
        if (result) definitions.emplace(instruction[type ? 2 : 1], instruction);
    }
    require(variable != 0, "LDS array is missing");
    const auto pointer = definitions.at(definitions.at(variable)[1]);
    const auto array = definitions.at(pointer[3]);
    require((array[0] & 0xffff) == spv::OpTypeArray, "LDS variable is not an array");
    return definitions.at(array[3])[3];
}

void expectReads(const LoadCase& test, bool robust, bool active, std::uint32_t offset, std::vector<std::uint32_t> expected, std::uint32_t records = 64, std::uint32_t misalignment = 0, bool valid = true) {
    const auto module = emitLoad(test, active, offset, records, robust, false, valid, misalignment);
    const auto actual = AccessTrace(module, misalignment).Run();
    if (actual != expected) {
        std::string detail = std::string(robust ? "robust" : "plain") + " guest reads:";
        for (const auto index : actual) detail += " " + std::to_string(index);
        detail += "; expected:";
        for (const auto index : expected) detail += " " + std::to_string(index);
        throw std::runtime_error(detail);
    }
}

void splitWaveGlobalIds() {
    const LoadCase test{ResourceKind::Buffer, IrOpcode::LoadBufferU32, IrType::U32};
    for (const Coordinates threads : {Coordinates{256, 1, 1}, Coordinates{16, 16, 1}, Coordinates{8, 8, 4}}) {
        const auto waves = threads[0] * threads[1] * threads[2] / 64u;
        for (std::uint32_t axis = 0; axis < 3u; ++axis) {
            const SplitWaveLoad split{threads, axis};
            const auto module = emitLoad(test, true, 0, SplitLoadDwords * 4u, false, false, true, 0, &split);
            for (const Coordinates base : {Coordinates{}, Coordinates{3, 5, 7}}) {
                for (std::uint32_t linear : {0u, 63u, 64u, 127u, 149u, 192u, 255u}) {
                    const Invocation invocation{base, {waves + linear / 64u, 2u, 3u}, linear % 64u};
                    const Coordinates local{linear % threads[0], linear / threads[0] % threads[1], linear / (threads[0] * threads[1])};
                    const Coordinates group{base[0] + 1u, base[1] + 2u, base[2] + 3u};
                    const auto expected = group[axis] * threads[axis] + local[axis];
                    require(AccessTrace(module, 0, &invocation).Run() == std::vector<std::uint32_t>{expected}, "split-wave global invocation ID addressed the wrong buffer word on axis " + std::to_string(axis));
                }
            }
        }
    }
}

void ldsLoads(IrOpcode opcode, IrType type, std::uint32_t bits, std::uint32_t components) {
    const LoadCase test{ResourceKind::Lds, opcode, type, bits, components};
    require(ldsLength(emitLoad(test, true, 8, 64, false)) == 16u, "LDS array declares more than the program's dwords");
    for (const bool robust : {false, true}) {
        expectReads(test, robust, false, 8, {});
        expectReads(test, robust, true, 84, {});
        std::vector<std::uint32_t> indices;
        for (std::uint32_t index = 0; index < components; ++index) indices.push_back(2 + index);
        expectReads(test, robust, true, 8, indices);
        expectReads(test, robust, true, 60, {15});
    }
}

}

int main() {
    unsigned failures = 0;
    const auto run = [&](std::string_view name, const auto& test) {
        try {
            test();
            std::cout << "guarded memory loads: " << name << " passed\n";
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "guarded memory loads: " << name << ": " << error.what() << '\n';
        }
    };
    run("split-wave global invocation ID", splitWaveGlobalIds);
    run("LDS word keeps its branch", [] { ldsLoads(IrOpcode::LoadSharedU32, IrType::U32, 32, 1); });
    run("LDS subword keeps its branch", [] {
        ldsLoads(IrOpcode::LoadSharedU8, IrType::U8, 8, 1);
        ldsLoads(IrOpcode::LoadSharedU16, IrType::U16, 16, 1);
    });
    run("LDS wide keeps its branch", [] { ldsLoads(IrOpcode::LoadSharedU32x4, IrType::U32x4, 32, 4); });
    run("GDS word", [] {
        const LoadCase test{ResourceKind::Gds, IrOpcode::LoadSharedU32, IrType::U32, 32, 1};
        expectReads(test, false, false, 8, {});
        expectReads(test, false, true, 64, {});
        expectReads(test, false, true, 8, {2});
        expectReads(test, true, false, 8, {Unreachable});
        expectReads(test, true, true, 64, {Unreachable});
        expectReads(test, true, true, 8, {2});
        expectReads(test, true, true, 60, {15});
    });
    run("coherent buffer bounds", [] {
        const LoadCase test{ResourceKind::Buffer, IrOpcode::LoadBufferU32, IrType::U32};
        for (const bool robust : {false, true}) expectReads(test, robust, false, 8, {});
        expectReads(test, false, true, 64, {}, 128);
        expectReads(test, false, true, 60, {}, 32);
        expectReads(test, false, true, 8, {}, 64, 0, false);
        expectReads(test, true, true, 64, {Unreachable}, 128);
        expectReads(test, true, true, 60, {Unreachable}, 32);
        expectReads(test, true, true, 8, {Unreachable}, 64, 0, false);
    });
    run("scalar buffer bounds", [] {
        const LoadCase test{ResourceKind::ScalarBuffer, IrOpcode::ReadConstBuffer, IrType::U32};
        constexpr std::uint32_t records = 32u;
        const auto expectRead = [&](bool robust, bool exact, std::uint32_t offset, std::uint32_t misalignment, std::uint32_t length, std::uint32_t viewOffset, std::uint32_t expected) {
            const auto module = emitLoad(test, true, offset, records, robust, exact, true, misalignment);
            const auto actual = AccessTrace(module, misalignment, nullptr, length, viewOffset).Run();
            const auto reads = expected == Unreachable && !robust ? std::vector<std::uint32_t>{} : std::vector<std::uint32_t>{expected};
            require(actual == reads, "scalar read at offset " + std::to_string(offset) + " of " + std::to_string(records) + " bytes, base " + std::to_string(misalignment) + " modulo 4, binding of " + std::to_string(length) + " dwords from " + std::to_string(viewOffset) + ", robust " + std::to_string(robust) + ", exact " + std::to_string(exact) + ": read " + (actual.empty() ? "nothing" : std::to_string(actual.front())));
        };
        for (const auto& [robust, exact] : {std::pair{false, false}, std::pair{true, false}, std::pair{true, true}}) {
            for (const std::uint32_t viewOffset : {0u, 16u}) {
                expectRead(robust, exact, 28, 1, BufferDwords, viewOffset, viewOffset / 4u + 7u);
                expectRead(robust, exact, 32, 1, BufferDwords, viewOffset, Unreachable);
            }
        }
        for (const bool robust : {false, true}) {
            expectRead(robust, false, 28, 0, 8, 0, 7);
            expectRead(robust, false, 32, 0, 8, 0, Unreachable);
            expectRead(robust, false, 16, 1, 4, 0, Unreachable);
        }
    });
    run("scalar buffer bounds with a lifted offset", [] {
        constexpr std::uint32_t records = 32u;
        const auto expectRead = [&](bool robust, bool exact, std::uint32_t offset, std::uint32_t lifted, std::uint32_t component, std::uint32_t misalignment, std::uint32_t length, std::uint32_t viewOffset, std::uint32_t expected) {
            LoadCase test{ResourceKind::ScalarBuffer, IrOpcode::ReadConstBuffer, IrType::U32};
            test.liftedComponent = component;
            const auto module = emitLoad(test, true, offset, records, robust, exact, true, misalignment);
            const auto actual = AccessTrace(module, misalignment, nullptr, length, viewOffset, lifted).Run();
            const auto reads = expected == Unreachable && !robust ? std::vector<std::uint32_t>{} : std::vector<std::uint32_t>{expected};
            require(actual == reads, "scalar read at offset " + std::to_string(offset) + " plus lifted " + std::to_string(lifted) + ", component " + std::to_string(component) + " of " + std::to_string(records) + " bytes, base " + std::to_string(misalignment) + " modulo 4, binding of " + std::to_string(length) + " dwords from " + std::to_string(viewOffset) + ", robust " + std::to_string(robust) + ", exact " + std::to_string(exact) + ": read " + (actual.empty() ? "nothing" : std::to_string(actual.front())));
        };
        for (const auto& [robust, exact] : {std::pair{false, false}, std::pair{true, false}, std::pair{true, true}}) {
            for (const std::uint32_t viewOffset : {0u, 16u}) {
                const auto first = viewOffset / 4u;
                expectRead(robust, exact, 12, 16, 0, 1, BufferDwords, viewOffset, first + 7u);
                expectRead(robust, exact, 12, 12, 1, 1, BufferDwords, viewOffset, first + 7u);
                expectRead(robust, exact, 12, 20, 0, 1, BufferDwords, viewOffset, Unreachable);
                expectRead(robust, exact, 12, 16, 1, 1, BufferDwords, viewOffset, Unreachable);
                expectRead(robust, exact, 12, 0xfffffffcu, 0, 1, BufferDwords, viewOffset, Unreachable);
                expectRead(robust, exact, 4, 0xfffffffcu, 1, 1, BufferDwords, viewOffset, first + 1u);
            }
        }
        for (const bool robust : {false, true}) {
            expectRead(robust, false, 12, 16, 0, 0, 8, 0, 7);
            expectRead(robust, false, 12, 16, 1, 0, 8, 0, Unreachable);
            expectRead(robust, false, 12, 4, 0, 1, 4, 0, Unreachable);
        }
    });
    run("coherent buffer high word", [] {
        const LoadCase test{ResourceKind::Buffer, IrOpcode::LoadBufferU32, IrType::U32};
        expectReads(test, false, true, 8, {2});
        expectReads(test, false, true, 8, {2}, 64, 1);
        expectReads(test, false, true, 60, {15}, 64, 1);
        expectReads(test, true, true, 8, {2});
        expectReads(test, true, true, 8, {2}, 64, 1);
        expectReads(test, true, true, 60, {15}, 64, 1);
    });
    run("coherent buffer atomic loads", [] {
        const LoadCase coherent{ResourceKind::Buffer, IrOpcode::LoadBufferU32, IrType::U32};
        const bool atomicWithoutFlag = std::getenv("APS5_COHERENT_ATOMIC_LOADS") != nullptr;
        auto atomic = coherent;
        atomic.atomicLoads = true;
        const auto count = [](const std::vector<std::uint32_t>& module, spv::Op op) {
            unsigned found = 0;
            for (std::size_t offset = 5; offset < module.size(); offset += module[offset] >> 16u) found += (module[offset] & 0xffffu) == op;
            return found;
        };
        const auto volatileLoads = [](const std::vector<std::uint32_t>& module) {
            unsigned found = 0;
            for (std::size_t offset = 5; offset < module.size(); offset += module[offset] >> 16u) {
                found += (module[offset] & 0xffffu) == spv::OpLoad && (module[offset] >> 16u) >= 5u && (module[offset + 4] & spv::MemoryAccessVolatileMask) != 0u;
            }
            return found;
        };
        unsigned compared = 0;
        for (const bool robust : {false, true}) {
            for (const bool exact : {false, true}) {
                for (const bool active : {false, true}) {
                    for (const std::uint32_t offset : {8u, 60u, 64u}) {
                        for (const std::uint32_t misalignment : {0u, 1u}) {
                            for (const bool valid : {false, true}) {
                                const auto reference = emitLoad(coherent, active, offset, 64, false, false, valid);
                                const auto module = emitLoad(atomic, active, offset, 64, robust, exact, valid);
                                AccessTrace referenceTrace(reference, misalignment);
                                AccessTrace trace(module, misalignment);
                                const auto expected = referenceTrace.Run();
                                const auto actual = trace.Run();
                                if (actual != expected) {
                                    std::string detail = "atomic coherent reads differ at offset " + std::to_string(offset) + " misalignment " + std::to_string(misalignment) + " active " + std::to_string(active) + " valid " + std::to_string(valid) + " robust " + std::to_string(robust) + " exact " + std::to_string(exact) + ":";
                                    for (const auto index : actual) detail += " " + std::to_string(index);
                                    detail += "; bounds-checked volatile reads:";
                                    for (const auto index : expected) detail += " " + std::to_string(index);
                                    throw std::runtime_error(detail);
                                }
                                require(trace.atomicReads == actual.size() && trace.volatileReads == 0, "a coherent buffer read is not an atomic load with the flag");
                                require(count(module, spv::OpAtomicLoad) != 0 && volatileLoads(module) == 0, "the flag left a volatile buffer load in the module");
                                require(atomicWithoutFlag ? referenceTrace.volatileReads == 0 && count(reference, spv::OpAtomicLoad) != 0 && volatileLoads(reference) == 0 : referenceTrace.atomicReads == 0 && count(reference, spv::OpAtomicLoad) == 0 && volatileLoads(reference) != 0, "without the flag, a coherent buffer read does not follow APS5_COHERENT_ATOMIC_LOADS");
                                ++compared;
                            }
                        }
                    }
                }
            }
        }
        require(compared == 2u * 2u * 2u * 3u * 2u * 2u, "coherent buffer atomic loads: the comparison grid shrank");
        auto plain = coherent;
        plain.coherent = false;
        auto plainAtomic = plain;
        plainAtomic.atomicLoads = true;
        for (const bool robust : {false, true}) {
            for (const bool exact : {false, true}) {
                require(emitLoad(plainAtomic, true, 8, 64, robust, exact) == emitLoad(plain, true, 8, 64, robust, exact), "the flag changed a buffer load without GLC or DLC");
                require((count(emitLoad(coherent, true, 8, 64, robust, exact), spv::OpAtomicLoad) != 0) == atomicWithoutFlag, "without the flag, a coherent buffer load does not follow APS5_COHERENT_ATOMIC_LOADS");
            }
        }
    });
    run("coherent buffer publication", [] {
        const auto emitPublication = [](bool flag, bool fences) {
            IrProgram program;
            program.SetWaveSize(32);
            program.Resources().stage = IrShaderStage::Compute;
            program.Resources().srtPlanComplete = true;
            program.Resources().resourceTrackingComplete = true;
            program.Metadata().shaderInfoComplete = true;
            program.Metadata().bindingLayoutComplete = true;
            auto& block = program.CreateBlock();
            program.SetEntryBlock(block);
            program.BlockOrder().push_back(&block);
            program.Metadata().blockInfo.emplace_back();
            const auto constant = [&](std::uint32_t number) -> IrValue& {
                auto& value = program.CreateValue(IrOpcode::Void, IrType::U32);
                value.SetImmediateU32(number);
                return value;
            };
            const auto emit = [&](IrOpcode opcode, IrType type, std::initializer_list<IrValue*> arguments) -> IrValue& {
                auto& value = program.CreateValue(opcode, type);
                for (auto* argument : arguments) value.AddArgument(argument);
                block.AppendInstruction(&value);
                return value;
            };
            auto& enabled = program.CreateValue(IrOpcode::Void, IrType::Bool);
            enabled.SetImmediateBool(true);
            auto& zero = constant(0);
            MemoryInfo memory;
            memory.kind = ResourceKind::Buffer;
            memory.dataBits = 32;
            memory.dataDwords = 1;
            memory.componentCount = 1;
            memory.coherent = true;
            program.Resources().memoryInfo.push_back(memory);
            program.Info().buffers.emplace_back().read = true;
            program.Info().buffers.front().written = true;
            program.Metadata().bindings.descriptors.push_back({DescriptorBindingKind::Buffers, {0}});
            program.Metadata().bindings.pushDataStartDword = 0;
            program.Metadata().bindings.memoryOffsetCount = 1;
            auto& handle = emit(IrOpcode::GetBufferResource, IrType::BufferResource, {&constant(0x100u), &zero, &constant(64u), &zero});
            emit(IrOpcode::StoreBufferU32, IrType::Void, {&handle, &zero, &constant(0u), &zero, &constant(7u), &enabled});
            if (fences) emit(IrOpcode::GuestRelease, IrType::Void, {});
            emit(IrOpcode::StoreBufferU32, IrType::Void, {&handle, &zero, &constant(16u), &zero, &constant(1u), &enabled});
            auto& token = emit(IrOpcode::LoadBufferU32, IrType::U32, {&handle, &zero, &constant(16u), &zero, &zero, &enabled});
            if (fences) emit(IrOpcode::GuestAcquire, IrType::Void, {});
            auto& payload = emit(IrOpcode::LoadBufferU32, IrType::U32, {&handle, &zero, &constant(0u), &zero, &zero, &enabled});
            emit(IrOpcode::StoreBufferU32, IrType::Void, {&handle, &zero, &constant(32u), &zero, &emit(IrOpcode::IAdd32, IrType::U32, {&token, &payload}), &enabled});
            ShaderComputeInputInfo compute;
            compute.threadsNum[0] = 32;
            compute.threadsNum[1] = 1;
            compute.threadsNum[2] = 1;
            compute.ldsSizeDwords = 16;
            compute.scratchSizeDwords = 16;
            compute.hostSubgroupSize = 32;
            compute.waveSize = 32;
            ShaderStageInputInfo inputs;
            inputs.compute = &compute;
            CompiledBindingLayout bindings;
            bindings.layout = program.Metadata().bindings;
            SpirvTargetOptions target{};
            target.vulkanVersion = 0x00401000;
            target.spirvVersion = 0x00010300;
            target.subgroupSize = 32;
            target.coherentBufferAtomics = flag;
            return SpirvEmitter().Emit(program, inputs, bindings, target);
        };
        struct Counts {
            unsigned atomicStores = 0, atomicLoads = 0, volatileStores = 0, volatileLoads = 0, deviceFences = 0, otherFences = 0;
            std::string order;
        };
        const auto counts = [](const std::vector<std::uint32_t>& module) {
            std::map<std::uint32_t, std::uint32_t> constants;
            Counts found;
            std::uint32_t entry = 0;
            std::uint32_t function = 0;
            for (std::size_t offset = 5; offset < module.size(); offset += module[offset] >> 16u) {
                const auto opcode = static_cast<spv::Op>(module[offset] & 0xffffu);
                const auto words = module[offset] >> 16u;
                if (opcode == spv::OpConstant && words == 4u) constants.emplace(module[offset + 2], module[offset + 3]);
                if (opcode == spv::OpEntryPoint) entry = module[offset + 2];
                if (opcode == spv::OpFunction) function = module[offset + 2];
                const char access = opcode == spv::OpAtomicStore ? 'S' : opcode == spv::OpAtomicLoad ? 'L' : opcode == spv::OpAtomicCompareExchange ? 'C' : opcode == spv::OpMemoryBarrier ? 'F' : '\0';
                if (access != '\0' && function == entry) found.order += access;
                found.atomicStores += opcode == spv::OpAtomicStore;
                found.atomicLoads += opcode == spv::OpAtomicLoad;
                found.volatileStores += opcode == spv::OpStore && words >= 4u && (module[offset + 3] & spv::MemoryAccessVolatileMask) != 0u;
                found.volatileLoads += opcode == spv::OpLoad && words >= 5u && (module[offset + 4] & spv::MemoryAccessVolatileMask) != 0u;
                if (opcode == spv::OpMemoryBarrier) {
                    const auto value = [&](std::uint32_t id) { return constants.contains(id) ? constants.at(id) : ~0u; };
                    const bool device = value(module[offset + 1]) == spv::ScopeDevice && value(module[offset + 2]) == (spv::MemorySemanticsAcquireReleaseMask | spv::MemorySemanticsUniformMemoryMask);
                    found.deviceFences += device;
                    found.otherFences += !device;
                }
            }
            for (auto exchange = found.order.find("LCF"); exchange != std::string::npos; exchange = found.order.find("LCF")) found.order.erase(exchange, 3u);
            for (auto run = found.order.find("LL"); run != std::string::npos; run = found.order.find("LL")) found.order.erase(run, 1u);
            return found;
        };
        const auto fenced = counts(emitPublication(true, true));
        const auto unfenced = counts(emitPublication(true, false));
        require(fenced.atomicStores == 3u && fenced.volatileStores == 0u && fenced.volatileLoads == 0u && fenced.atomicLoads == unfenced.atomicLoads, "with the flag, coherent dword stores and loads are not all atomic");
        require(fenced.deviceFences == unfenced.deviceFences + 2u && fenced.otherFences == unfenced.otherFences, "with the flag, the guest's release and acquire did not each become one device-scope acquire-release fence on uniform memory");
        require(fenced.order == "SFSLFLS" && unfenced.order == "SSLS", "with the flag, the entry function does not store the payload, fence, store the token, load the token, fence and load the payload in that order (atomic stores S, fences F, runs of atomic loads L, with each compare-and-swap of a misaligned store left out: " + fenced.order + ", without the fences " + unfenced.order + ")");
        require(emitPublication(false, true) == emitPublication(false, false), "without the flag, the guest's release or acquire changed the module");
        const auto plain = counts(emitPublication(false, true));
        const bool atomicWithoutFlag = std::getenv("APS5_COHERENT_ATOMIC_LOADS") != nullptr;
        require(plain.atomicStores == 0u && plain.volatileStores == 3u && (atomicWithoutFlag ? plain.volatileLoads == 0u && plain.atomicLoads != 0u : plain.volatileLoads != 0u) && plain.atomicLoads + plain.volatileLoads == fenced.atomicLoads, "without the flag, the coherent stores of a publication are not volatile or its loads do not follow APS5_COHERENT_ATOMIC_LOADS");
    });
    run("a coherent dword pair is read and written with the dword atomics of the coherent buffer atomics target", [] {
        static constexpr std::array<std::uint32_t, 3> capabilities{spv::CapabilityShader, spv::CapabilityInt64, spv::CapabilityInt64Atomics};
        const auto emitPair = [](bool flag) {
            IrProgram program;
            program.SetWaveSize(32);
            program.Resources().stage = IrShaderStage::Compute;
            program.Resources().srtPlanComplete = true;
            program.Resources().resourceTrackingComplete = true;
            program.Metadata().shaderInfoComplete = true;
            program.Metadata().bindingLayoutComplete = true;
            auto& block = program.CreateBlock();
            program.SetEntryBlock(block);
            program.BlockOrder().push_back(&block);
            program.Metadata().blockInfo.emplace_back();
            const auto constant = [&](std::uint32_t number) -> IrValue& {
                auto& value = program.CreateValue(IrOpcode::Void, IrType::U32);
                value.SetImmediateU32(number);
                return value;
            };
            const auto emit = [&](IrOpcode opcode, IrType type, std::initializer_list<IrValue*> arguments) -> IrValue& {
                auto& value = program.CreateValue(opcode, type);
                for (auto* argument : arguments) value.AddArgument(argument);
                block.AppendInstruction(&value);
                return value;
            };
            auto& enabled = program.CreateValue(IrOpcode::Void, IrType::Bool);
            enabled.SetImmediateBool(true);
            auto& zero = constant(0);
            MemoryInfo pair;
            pair.kind = ResourceKind::Buffer;
            pair.dataBits = 32;
            pair.dataDwords = 2;
            pair.componentCount = 2;
            pair.coherent = true;
            auto single = pair;
            single.dataDwords = 1;
            single.componentCount = 1;
            program.Resources().memoryInfo = {pair, single};
            program.Info().buffers.emplace_back().read = true;
            program.Info().buffers.front().written = true;
            program.Metadata().bindings.descriptors.push_back({DescriptorBindingKind::Buffers, {0}});
            program.Metadata().bindings.pushDataStartDword = 0;
            program.Metadata().bindings.memoryOffsetCount = 1;
            auto& handle = emit(IrOpcode::GetBufferResource, IrType::BufferResource, {&constant(0x100u), &zero, &constant(64u), &zero});
            auto& data = emit(IrOpcode::CompositeConstructU32x2, IrType::U32x2, {&constant(1u), &constant(2u)});
            emit(IrOpcode::StoreBufferU32x2, IrType::Void, {&handle, &zero, &constant(0u), &zero, &data, &enabled});
            emit(IrOpcode::StoreBufferU32, IrType::Void, {&handle, &zero, &constant(4u), &zero, &constant(3u), &enabled}).SetFlags(MemoryFlags{1u, 0u});
            auto& loaded = emit(IrOpcode::LoadBufferU32x2, IrType::U32x2, {&handle, &zero, &constant(0u), &zero, &data, &enabled});
            auto& sum = emit(IrOpcode::IAdd32, IrType::U32, {&emit(IrOpcode::CompositeExtractU32x2, IrType::U32, {&loaded, &constant(0u)}), &emit(IrOpcode::CompositeExtractU32x2, IrType::U32, {&loaded, &constant(1u)})});
            emit(IrOpcode::StoreBufferU32, IrType::Void, {&handle, &zero, &constant(16u), &zero, &sum, &enabled}).SetFlags(MemoryFlags{1u, 0u});
            ShaderComputeInputInfo compute;
            compute.threadsNum[0] = 32;
            compute.threadsNum[1] = 1;
            compute.threadsNum[2] = 1;
            compute.ldsSizeDwords = 16;
            compute.scratchSizeDwords = 16;
            compute.hostSubgroupSize = 32;
            compute.waveSize = 32;
            ShaderStageInputInfo inputs;
            inputs.compute = &compute;
            CompiledBindingLayout bindings;
            bindings.layout = program.Metadata().bindings;
            SpirvTargetOptions target{};
            target.vulkanVersion = 0x00401000;
            target.spirvVersion = 0x00010300;
            target.subgroupSize = 32;
            target.supportedCapabilities = capabilities;
            target.coherentBufferAtomics = flag;
            return SpirvEmitter().Emit(program, inputs, bindings, target);
        };
        struct Access {
            spv::Op opcode;
            std::string root;
            std::uint32_t width;
        };
        const auto accesses = [](const std::vector<std::uint32_t>& module) {
            std::map<std::uint32_t, std::span<const std::uint32_t>> definitions;
            std::map<std::uint32_t, std::string> names;
            for (std::size_t offset = 5; offset < module.size(); offset += module[offset] >> 16u) {
                const auto instruction = std::span(module).subspan(offset, module[offset] >> 16u);
                const auto opcode = static_cast<spv::Op>(instruction[0] & 0xffffu);
                bool result = false;
                bool type = false;
                spv::HasResultAndType(opcode, &result, &type);
                if (result) definitions.emplace(instruction[type ? 2 : 1], instruction);
                if (opcode == spv::OpName) names.emplace(instruction[1], std::string(reinterpret_cast<const char*>(instruction.data() + 2)));
            }
            std::vector<Access> found;
            for (std::size_t offset = 5; offset < module.size(); offset += module[offset] >> 16u) {
                const auto instruction = std::span(module).subspan(offset, module[offset] >> 16u);
                const auto opcode = static_cast<spv::Op>(instruction[0] & 0xffffu);
                if (opcode != spv::OpAtomicLoad && opcode != spv::OpAtomicStore && opcode != spv::OpAtomicCompareExchange) continue;
                const auto pointer = instruction[opcode == spv::OpAtomicStore ? 1 : 3];
                auto root = pointer;
                while (definitions.contains(root) && ((definitions.at(root)[0] & 0xffffu) == spv::OpAccessChain || (definitions.at(root)[0] & 0xffffu) == spv::OpInBoundsAccessChain)) root = definitions.at(root)[3];
                const auto pointee = definitions.at(definitions.at(definitions.at(pointer)[1])[3]);
                found.push_back({opcode, names.contains(root) ? names.at(root) : std::string{}, (pointee[0] & 0xffffu) == spv::OpTypeInt ? pointee[2] : 0u});
            }
            return found;
        };
        const auto wide = [](const Access& access) { return access.root == "buffers_u64" || access.width != 32u; };
        const auto control = accesses(emitPair(false));
        require(std::ranges::any_of(control, [&](const Access& access) { return access.opcode == spv::OpAtomicLoad && wide(access); }) && std::ranges::any_of(control, [&](const Access& access) { return access.opcode == spv::OpAtomicStore && wide(access); }), "control: without the flag and with Int64Atomics, the coherent dword pair is not one 64-bit atomic load and store, so this case cannot show the flag");
        const auto flagged = accesses(emitPair(true));
        require(std::ranges::none_of(flagged, wide), "with the flag, a coherent dword pair used a 64-bit atomic or the buffers_u64 view, which the dword atomics of the same target do not synchronize with");
        require(std::ranges::count(flagged, spv::OpAtomicLoad, &Access::opcode) != 0u && std::ranges::count(flagged, spv::OpAtomicStore, &Access::opcode) != 0u, "with the flag, the coherent dword pair and dword stores have no dword atomic loads or stores");
        require(std::ranges::all_of(flagged, [&](const Access& access) { return access.root == flagged.front().root; }), "with the flag, the dword pair and the dword stores do not use the same buffer view");
    });
    run("coherent loads either side of a guest fence are read as one vector only without the coherent buffer atomics target", [] {
        const auto readSites = [](std::initializer_list<IrOpcode> between, bool flag) {
            IrProgram program;
            program.Resources().stage = IrShaderStage::Compute;
            program.Info().usesDma = true;
            MemoryInfo first;
            first.kind = ResourceKind::ScalarAddress;
            first.dataBits = 32;
            first.dataDwords = 1;
            first.componentCount = 1;
            first.coherent = true;
            auto second = first;
            second.offset = 4u;
            program.Resources().memoryInfo = {first, second};
            auto& block = program.CreateBlock();
            program.SetEntryBlock(block);
            program.BlockOrder().push_back(&block);
            const auto constant = [&](std::uint32_t number) -> IrValue& {
                auto& value = program.CreateValue(IrOpcode::Void, IrType::U32);
                value.SetImmediateU32(number);
                return value;
            };
            auto& enabled = program.CreateValue(IrOpcode::Void, IrType::Bool);
            enabled.SetImmediateBool(true);
            auto& address = program.CreateValue(IrOpcode::GetAddressResource, IrType::AddressResource);
            address.AddArgument(&constant(0x1000u));
            address.AddArgument(&constant(0u));
            block.AppendInstruction(&address);
            const auto load = [&](std::uint32_t index) {
                auto& value = program.CreateValue(IrOpcode::LoadAddressU32, IrType::U32);
                for (auto* argument : {&address, &constant(0u), &constant(0u), &enabled}) value.AddArgument(argument);
                value.SetFlags(MemoryFlags{index, 0u});
                block.AppendInstruction(&value);
            };
            load(0u);
            for (const auto opcode : between) {
                auto& fence = program.CreateValue(opcode, IrType::Void);
                block.AppendInstruction(&fence);
            }
            load(1u);
            SpirvEmitterState state(program, {});
            state.coherentBufferAtomics = flag;
            return BdaReadSites(state).size();
        };
        for (const bool flag : {false, true}) {
            require(readSites({}, flag) == 1u, "control: two coherent loads 4 bytes apart with nothing between them were not read as one vector, so this case cannot show the fence");
            require(readSites({IrOpcode::Barrier}, flag) == 2u, "a barrier between two coherent loads must keep them apart");
            require(readSites({IrOpcode::Waitcnt}, flag) == 1u, "a waitcnt between two coherent loads split them");
            require(readSites({IrOpcode::GuestAcquire}, flag) == (flag ? 2u : 1u), flag ? "a guest acquire between two coherent loads must keep them apart" : "without the coherent buffer atomics target, a guest acquire split two coherent loads");
            require(readSites({IrOpcode::GuestRelease}, flag) == (flag ? 2u : 1u), flag ? "a guest release between two coherent loads must keep them apart" : "without the coherent buffer atomics target, a guest release split two coherent loads");
        }
    });
    run("s_waitcnt_vscnt and buffer_gl0_inv/gl1_inv translate to Waitcnt and ControlNop without the coherent buffer atomics target", [] {
        const auto opcodes = [](std::initializer_list<std::uint32_t> body, bool flag) {
            std::vector<std::uint32_t> code(body);
            code.push_back(0xbf810000u);
            const auto decoded = RdnaInstructionDecoder{}.Decode(code);
            auto cfg = GraphBuilder{}.Build(decoded);
            Structurizer{}.Structurize(cfg);
            GuestContext context{};
            context.waveSize = 32;
            context.compute = ShaderComputeStageInfo{{32u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
            TranslateOptions options{};
            options.stage = ShaderStageKind::Compute;
            options.waveSize = 32;
            options.userDataCount = 0;
            options.inputInfo = BuildShaderStageInputInfo(ShaderStageKind::Compute, context, 32);
            options.coherentBufferAtomics = flag;
            const auto program = InstructionTranslator{}.Translate(decoded, cfg, options);
            std::map<IrOpcode, unsigned> found;
            for (const IrBlock* block : program.BlockOrder()) {
                for (const IrValue* inst : block->Instructions()) ++found[inst->Opcode()];
            }
            return found;
        };
        for (const bool flag : {false, true}) {
            auto base = opcodes({}, flag);
            auto fenced = opcodes({0xbbfd0000u, 0xe1c40000u, 0u, 0xe1c80000u, 0u}, flag);
            const auto added = [&](IrOpcode opcode) { return fenced[opcode] - base[opcode]; };
            if (flag) require(added(IrOpcode::GuestRelease) == 1u && added(IrOpcode::GuestAcquire) == 2u && added(IrOpcode::Waitcnt) == 1u && added(IrOpcode::ControlNop) == 0u, "with the coherent buffer atomics target, s_waitcnt_vscnt is not one GuestRelease and one Waitcnt or buffer_gl0_inv and buffer_gl1_inv are not two GuestAcquire");
            else require(added(IrOpcode::GuestRelease) == 0u && added(IrOpcode::GuestAcquire) == 0u && added(IrOpcode::Waitcnt) == 1u && added(IrOpcode::ControlNop) == 2u, "without the coherent buffer atomics target, s_waitcnt_vscnt is not one Waitcnt or buffer_gl0_inv and buffer_gl1_inv are not two ControlNop");
        }
        require(!IrOpcodeHasSideEffects(IrOpcode::ControlNop), "ControlNop has side effects, so dead-code elimination keeps buffer_gl0_inv and buffer_gl1_inv");
    });
    run("s_waitcnt_vscnt and buffer_gl0_inv/gl1_inv change the module only on the coherent buffer atomics target", [] {
        constexpr std::uint32_t Wait = 0xbf8c3f70u;
        constexpr std::uint32_t Release = 0xbbfd0000u;
        constexpr std::uint32_t Dcache = 0xf4800000u;
        constexpr std::uint32_t Gl0 = 0xe1c40000u;
        constexpr std::uint32_t Gl1 = 0xe1c80000u;
        const auto compile = [](std::initializer_list<std::uint32_t> between, bool flag, bool spanned = false) {
            std::vector<std::uint32_t> code{0x7e040280u, 0xdc308000u, 0x00000002u};
            code.insert(code.end(), between);
            code.insert(code.end(), {0xdc308004u, 0x01000002u, Wait, 0x4a000300u, 0xdc708010u, 0x00000002u, 0xbf810000u});
            static constexpr std::array<std::uint32_t, 7> capabilities{spv::CapabilityShader, spv::CapabilityGroupNonUniform, spv::CapabilityGroupNonUniformBallot, spv::CapabilityGroupNonUniformShuffle, spv::CapabilityInt64, spv::CapabilityPhysicalStorageBufferAddresses, spv::CapabilityStorageBuffer8BitAccess};
            static constexpr std::array<std::string_view, 2> extensions{"SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage"};
            static constexpr std::array<std::uint32_t, 4> userData{0x10000u, 0u, 0u, 0u};
            RecompileRequest request{};
            request.shader = {ShaderStage::Compute, 0x20000u, code, 0, {}};
            request.context.waveSize = spanned ? 64 : 32;
            request.context.userData = userData;
            request.context.compute = ShaderComputeStageInfo{{spanned ? 64u : 32u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
            request.target.vulkanVersion = 0x00403000u;
            request.target.spirvVersion = 0x00010600u;
            request.target.subgroupSize = 32;
            request.target.bdaAbiVersion = BdaAbi::Version;
            request.target.supportedCapabilities = capabilities;
            request.target.supportedExtensions = extensions;
            request.target.maxWorkgroupSize = {1024u, 1024u, 64u};
            request.target.maxWorkgroupInvocations = 1024;
            request.target.maxWorkgroupSharedMemoryBytes = 32768;
            request.target.coherentBufferAtomics = flag;
            request.target.spannedWaves = spanned;
            request.layout = {0, 0, 0, 128};
            request.useCache = false;
            const auto result = Recompile(request);
            require(result.fullSubgroups == spanned, spanned ? "the wave64 program does not span two host subgroups" : "the wave32 program asks for full subgroups");
            const auto words = result.spirv.Words();
            return std::vector<std::uint32_t>(words.begin(), words.end());
        };
        const auto count = [](const std::vector<std::uint32_t>& module, spv::Op op, std::string_view callee) {
            std::uint32_t function = 0;
            unsigned found = 0;
            for (std::size_t offset = 5; offset < module.size(); offset += module[offset] >> 16u) {
                const auto opcode = module[offset] & 0xffffu;
                if (opcode == spv::OpName && std::string_view(reinterpret_cast<const char*>(module.data() + offset + 2)) == callee) function = module[offset + 1];
                found += opcode == op && (op != spv::OpFunctionCall || module[offset + 3] == function);
            }
            return found;
        };
        const auto reads = [&](const std::vector<std::uint32_t>& module) { return count(module, spv::OpFunctionCall, "read_bda_span_stop"); };
        const auto fences = [&](const std::vector<std::uint32_t>& module) { return count(module, spv::OpMemoryBarrier, {}); };
        const auto order = [](const std::vector<std::uint32_t>& module) {
            std::uint32_t entry = 0;
            std::uint32_t function = 0;
            std::uint32_t callee = 0;
            std::string found;
            for (std::size_t offset = 5; offset < module.size(); offset += module[offset] >> 16u) {
                const auto opcode = module[offset] & 0xffffu;
                if (opcode == spv::OpEntryPoint) entry = module[offset + 2];
                if (opcode == spv::OpName && std::string_view(reinterpret_cast<const char*>(module.data() + offset + 2)) == "read_bda_span_stop") callee = module[offset + 1];
                if (opcode == spv::OpFunction) function = module[offset + 2];
                if (function != entry) continue;
                if (opcode == spv::OpFunctionCall && module[offset + 3] == callee) found += 'R';
                if (opcode == spv::OpMemoryBarrier) found += 'F';
            }
            return found;
        };
        for (const bool flag : {false, true}) {
            const auto none = compile({}, flag);
            const auto wait = compile({Wait}, flag);
            const auto release = compile({Release}, flag);
            const auto dcache = compile({Dcache, 0u}, flag);
            require(reads(none) == 1u && reads(wait) == 1u && reads(dcache) == 1u && fences(none) == 0u && fences(wait) == 0u && fences(dcache) == 0u, "control: two global_load_dword 4 bytes apart, alone or with s_waitcnt or s_dcache_inv between them, were not one BDA read without a fence");
            require(reads(release) == (flag ? 2u : 1u) && fences(release) == (flag ? 1u : 0u), flag ? "with the coherent buffer atomics target, s_waitcnt_vscnt null, 0 between two global_load_dword 4 bytes apart did not make two BDA reads with a fence between them" : "without the coherent buffer atomics target, s_waitcnt_vscnt null, 0 between two global_load_dword 4 bytes apart split them or added a fence");
            if (flag) require(order(release) == "RFR", "with the coherent buffer atomics target, the entry function does not read, fence and read around s_waitcnt_vscnt null, 0 in that order: " + order(release));
            if (!flag) require(release == wait, "without the coherent buffer atomics target, s_waitcnt_vscnt null, 0 compiled differently from s_waitcnt");
            for (const auto invalidate : {Gl0, Gl1}) {
                const auto module = compile({invalidate, 0u}, flag);
                require(reads(module) == (flag ? 2u : 1u) && fences(module) == (flag ? 1u : 0u), flag ? "with the coherent buffer atomics target, buffer_gl0_inv or buffer_gl1_inv between two global_load_dword 4 bytes apart did not make two BDA reads with a fence between them" : "without the coherent buffer atomics target, buffer_gl0_inv or buffer_gl1_inv between two global_load_dword 4 bytes apart split them or added a fence");
                if (flag) require(order(module) == "RFR", "with the coherent buffer atomics target, the entry function does not read, fence and read around buffer_gl0_inv or buffer_gl1_inv in that order: " + order(module));
                if (!flag) require(module == dcache, "without the coherent buffer atomics target, buffer_gl0_inv or buffer_gl1_inv compiled differently from s_dcache_inv");
            }
            const auto spannedWait = compile({Wait}, flag, true);
            const auto spannedRelease = compile({Release}, flag, true);
            const auto barriers = [&](const std::vector<std::uint32_t>& module) { return count(module, spv::OpControlBarrier, {}); };
            require(barriers(spannedRelease) == barriers(spannedWait) + 1u, flag ? "with the coherent buffer atomics target, s_waitcnt_vscnt null, 0 in a wave64 that spans two host subgroups lost the control barrier between them" : "control: s_waitcnt_vscnt null, 0 in a wave64 that spans two host subgroups did not add one control barrier");
            require(fences(spannedRelease) == fences(spannedWait) + (flag ? 1u : 0u), flag ? "with the coherent buffer atomics target, s_waitcnt_vscnt null, 0 in a wave64 that spans two host subgroups did not add one device-scope fence" : "without the coherent buffer atomics target, s_waitcnt_vscnt null, 0 in a wave64 that spans two host subgroups added a fence");
        }
    });
    run("exact robust loads read what the checked variant reads", [] {
        const LoadCase test{ResourceKind::Buffer, IrOpcode::LoadBufferU32, IrType::U32};
        const auto effective = [](std::vector<std::uint32_t> reads) {
            for (auto& index : reads) if (index >= 16u) index = Unreachable;
            return reads;
        };
        unsigned compared = 0;
        for (const bool active : {false, true}) {
            for (const std::uint32_t offset : {0u, 4u, 8u, 52u, 56u, 60u, 64u, 68u, 4092u}) {
                for (const std::uint32_t records : {32u, 64u, 128u}) {
                    for (const std::uint32_t misalignment : {0u, 1u, 2u, 3u}) {
                        for (const bool valid : {false, true}) {
                            const auto checked = emitLoad(test, active, offset, records, true, false, valid, misalignment);
                            const auto exact = emitLoad(test, active, offset, records, true, true, valid, misalignment);
                            const auto expected = effective(AccessTrace(checked, misalignment).Run());
                            const auto actual = effective(AccessTrace(exact, misalignment).Run());
                            if (actual != expected) {
                                std::string detail = "exact reads differ at offset " + std::to_string(offset) + " records " + std::to_string(records) + " misalignment " + std::to_string(misalignment) + " active " + std::to_string(active) + " valid " + std::to_string(valid) + ":";
                                for (const auto index : actual) detail += " " + std::to_string(index);
                                detail += "; checked:";
                                for (const auto index : expected) detail += " " + std::to_string(index);
                                throw std::runtime_error(detail);
                            }
                            ++compared;
                        }
                    }
                }
            }
        }
        require(compared == 2u * 9u * 3u * 4u * 2u, "exact robust loads: the comparison grid shrank");
        const auto plain = emitLoad(test, true, 8, 64, false, true);
        require(AccessTrace(plain, 0).Run() == std::vector<std::uint32_t>({2}), "exact request without robustBufferAccess2 changed the plain variant");
    });
    run("buffer stores where the device reports no length", [] {
        const LoadCase test{ResourceKind::Buffer, IrOpcode::StoreBufferU32, IrType::Void, 32, 1, IrShaderStage::Compute, false, true, true};
        const auto expectStore = [&](bool exact, std::uint32_t length, bool active, std::uint32_t offset, std::uint32_t records, std::uint32_t expected) {
            const auto module = emitLoad(test, active, offset, records, true, exact);
            const auto actual = AccessTrace(module, 0, nullptr, length).Run();
            require(actual == std::vector<std::uint32_t>{expected}, "store at offset " + std::to_string(offset) + " of " + std::to_string(records) + " bytes, length " + std::to_string(length) + ", exact " + std::to_string(exact) + ", active " + std::to_string(active) + " reached " + (actual.empty() ? std::string("nothing") : std::to_string(actual.front())) + ", expected " + std::to_string(expected));
        };
        for (const bool exact : {false, true}) {
            expectStore(exact, BufferDwords, true, 8, 64, 2);
            expectStore(exact, BufferDwords, true, 64, 128, Unreachable);
            expectStore(exact, BufferDwords, false, 8, 64, Unreachable);
        }
        expectStore(false, 0, true, 8, 0xffffffffu, Unreachable);
        expectStore(true, 0, true, 8, 0xffffffffu, 2);
        expectStore(true, 0, true, 0x80000000u, 0xffffffffu, 0x20000000u);
        expectStore(true, 0, true, 0xfffffff8u, 0xffffffffu, 0x3ffffffeu);
        expectStore(true, 0, true, 64, 64, Unreachable);
        expectStore(true, 0, false, 8, 0xffffffffu, Unreachable);
    });
    run("a buffer bound selects nothing on the length, which crashes NVIDIA's compute compiler", [] {
        const auto selectsLength = [](const std::vector<std::uint32_t>& module) {
            std::set<std::uint32_t> lengths;
            bool selected = false;
            for (std::size_t offset = 5; offset < module.size(); offset += module[offset] >> 16u) {
                const auto opcode = module[offset] & 0xffffu;
                if (opcode == spv::OpArrayLength) lengths.insert(module[offset + 2]);
                if (opcode == spv::OpSelect) selected |= lengths.contains(module[offset + 4]) || lengths.contains(module[offset + 5]);
            }
            require(!lengths.empty(), "the access reads no buffer length");
            return selected;
        };
        const LoadCase store{ResourceKind::Buffer, IrOpcode::StoreBufferU32, IrType::Void, 32, 1, IrShaderStage::Compute, false, true, true};
        const LoadCase atomic{ResourceKind::Buffer, IrOpcode::BufferAtomicIAdd32, IrType::U32, 32, 1, IrShaderStage::Compute, false, true, false, true};
        for (const auto& test : {store, atomic}) require(!selectsLength(emitLoad(test, true, 8, 0xffffffffu, true, true)), "the bound is an OpSelect of OpArrayLength");
        for (const std::uint32_t length : {1u, 2u, 3u, BufferDwords, 0x3fffffffu, 0x40000000u}) {
            const auto expected = length > 2u ? 2u : Unreachable;
            require(AccessTrace(emitLoad(store, true, 8, 0xffffffffu, true, true), 0, nullptr, length).Run() == std::vector<std::uint32_t>{expected}, "a store of word 2 ignored the length " + std::to_string(length));
        }
    });
    run("a descriptor offset does not wrap an access to the start of its view", [] {
        const LoadCase store{ResourceKind::Buffer, IrOpcode::StoreBufferU32, IrType::Void, 32, 1, IrShaderStage::Compute, false, true, true};
        const LoadCase atomic{ResourceKind::Buffer, IrOpcode::BufferAtomicIAdd32, IrType::U32, 32, 1, IrShaderStage::Compute, false, true, false, true};
        const auto trace = [](const LoadCase& test, std::uint32_t offset) { return AccessTrace(emitLoad(test, true, offset, 0xffffffffu, true, true), 0, nullptr, 0, 16).Run(); };
        require(trace(store, 8) == std::vector<std::uint32_t>{6}, "a store lost its descriptor offset");
        require(trace(atomic, 8) == std::vector<std::uint32_t>{6}, "an atomic lost its descriptor offset");
        require(trace(store, 0xfffffff8u) == std::vector<std::uint32_t>{Unreachable}, "a store past the largest view reached it");
        require(trace(atomic, 0xfffffff8u).empty(), "an atomic past the largest view reached it");
    });
    run("a masked access stays out of the largest view", [] {
        constexpr std::uint32_t largestRange = 0xffffffffu & ~3u;
        const LoadCase test{ResourceKind::Buffer, IrOpcode::StoreBufferU32, IrType::Void, 32, 1, IrShaderStage::Compute, false, true, true};
        const auto indices = AccessTrace(emitLoad(test, false, 8, 0xffffffffu, true, true), 0, nullptr, largestRange / 4u).Run();
        require(indices.size() == 1u && indices.front() * 4u >= largestRange, "a masked store wraps to a byte offset inside a 4 GiB view");
    });
    run("read-only pixel robust buffer result", [] {
        const auto selections = [](const std::vector<std::uint32_t>& module) {
            unsigned count = 0;
            for (std::size_t offset = 5; offset < module.size(); offset += module[offset] >> 16u) count += (module[offset] & 0xffffu) == spv::OpSelect;
            return count;
        };
        LoadCase test{ResourceKind::Buffer, IrOpcode::LoadBufferU32, IrType::U32, 32, 1, IrShaderStage::Pixel, false};
        for (const bool robust : {false, true}) {
            for (const bool exact : {false, true}) {
                const auto readOnly = selections(emitLoad(test, true, 8, 64, robust, exact));
                test.written = true;
                const auto writing = selections(emitLoad(test, true, 8, 64, robust, exact));
                require(writing == readOnly + (robust && !exact ? 1u : 0u), "only read-only robust pixel loads may omit the result selection");
                test.written = false;
                test.coherent = true;
                require(selections(emitLoad(test, true, 8, 64, robust, exact)) == readOnly, "coherent loads must retain the upstream volatile result folding");
                test.coherent = false;
            }
        }
    });
    run("storage writers keep guarded results", [] {
        IrProgram program;
        program.Resources().stage = IrShaderStage::Pixel;
        require(AnalyzeProgramRequirements(program).readOnlyStorage, "read-only pixel program lost its storage proof");
        program.Resources().stage = IrShaderStage::Compute;
        require(!AnalyzeProgramRequirements(program).readOnlyStorage, "compute entry bookkeeping must keep result guards");
        program.Resources().stage = IrShaderStage::Pixel;
        program.Info().usesFaultBuffer = true;
        require(!AnalyzeProgramRequirements(program).readOnlyStorage, "fault-buffer writes must keep result guards");
        program.Info().usesFaultBuffer = false;
        ImageResource merge;
        merge.targetMerge = true;
        program.Info().runtimeImageModes.push_back(std::vector<ImageResource>{merge});
        require(!AnalyzeProgramRequirements(program).readOnlyStorage, "runtime target merge writes must keep result guards");
        program.Info().runtimeImageModes.clear();
        auto& block = program.CreateBlock();
        program.BlockOrder().push_back(&block);
        program.Resources().memoryInfo.emplace_back().kind = ResourceKind::Lds;
        auto& address = program.CreateValue(IrOpcode::Void, IrType::U32);
        address.SetImmediateU32(0u);
        auto& active = program.CreateValue(IrOpcode::Void, IrType::Bool);
        active.SetImmediateBool(true);
        auto& load = program.CreateValue(IrOpcode::LoadSharedU32, IrType::U32);
        load.AddArgument(&address);
        load.AddArgument(&active);
        block.AppendInstruction(&load);
        require(!AnalyzeProgramRequirements(program).readOnlyStorage, "read-only LDS may allocate storage and must keep result guards");
    });
    run("volatile robust buffer omits repeated zero selection", [] {
        const LoadCase test{ResourceKind::Buffer, IrOpcode::LoadBufferU32, IrType::U32};
        const auto selections = [](const std::vector<std::uint32_t>& module) {
            unsigned count = 0;
            for (std::size_t offset = 5; offset < module.size(); offset += module[offset] >> 16u) {
                count += (module[offset] & 0xffffu) == spv::OpSelect;
            }
            return count;
        };
        for (const bool robust : {false, true}) {
            for (const bool exact : {false, true}) {
                auto plainTest = test;
                plainTest.coherent = false;
                const auto plain = emitLoad(plainTest, true, 8, 64, robust, exact);
                const auto coherent = emitLoad(test, true, 8, 64, robust, exact);
                require(selections(plain) == selections(coherent) + (robust && !exact ? 1u : 0u), "only volatile guarded robust loads may omit the repeated zero selection");
            }
        }
    });
    run("private scratch selection", [] {
        const LoadCase test{ResourceKind::Scratch, IrOpcode::LoadAddressU32, IrType::U32};
        for (const bool robust : {false, true}) {
            expectReads(test, robust, false, 8, {PoolHeader});
            expectReads(test, robust, true, 64, {PoolHeader});
            expectReads(test, robust, true, 8, {PoolHeader + 2u});
        }
    });
    if (failures != 0) {
        std::cerr << "guarded memory loads: a guest load reached a location the guarded program could not\n";
        return 1;
    }
    std::cout << "Guarded memory load tests passed\n";
    return 0;
}
