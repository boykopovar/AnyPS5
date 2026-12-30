#define SPV_ENABLE_UTILITY_CODE
#include <spirv/unified1/spirv.hpp>
#undef SPV_ENABLE_UTILITY_CODE
#include <spirv/unified1/GLSL.std.450.h>
#include "RuntimeAbi.hpp"
#include "IntermediateRepresentation/IrProgram.hpp"
#include "Optimization/ShaderStageInputInfo.hpp"
#include "SpirvBackend/SpirvEmitter.hpp"
#include "SpirvBackend/SpirvAnalysis.hpp"
#include "PipelineSpecialization.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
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
                if (rootName(instruction[3]).starts_with("buffers")) require(opcode == spv::OpAtomicLoad ? instruction.size() == 6 : instruction.size() == 5 && (instruction[4] & spv::MemoryAccessVolatileMask), "coherent buffer read lost its volatile access");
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
