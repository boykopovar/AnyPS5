#include "BdaShader.hpp"
#include "SpirvBackend/SpirvBda.hpp"
#include "SpirvBackend/SpirvMemory/SpirvTypes.hpp"
#include "SpirvBackend/SpirvMemory/SpirvConstants.hpp"
#include "IntermediateRepresentation/IrBuilder.hpp"
#include <array>
#include <span>
#if ANYPS5_ENABLE_SPIRV_TOOLS
#include "SpirvBackend/SpirvOptimizer.hpp"
#endif

namespace {

constexpr std::array<std::uint32_t, 1> BytePointerCapabilities{spv::CapabilityStorageBuffer8BitAccess};
bool bytePointers = true;

void UseTestTarget(ShaderRecompiler::SpirvEmitterState& state) {
    if (bytePointers) state.supportedCapabilities = BytePointerCapabilities;
}

template<typename TEmit>
std::vector<std::uint32_t> MakeShader(std::uint64_t address, bool coherent, bool stops, const TEmit& emit, std::uint32_t extracted = 0, bool writes = false) {
    using namespace ShaderRecompiler;
    IrProgram program;
    program.Resources().stage = IrShaderStage::Compute;
    program.Info().usesDma = true;
    program.Info().bdaWrites = writes;
    if (coherent) {
        MemoryInfo memory;
        memory.coherent = true;
        program.Resources().memoryInfo = {memory};
    }
    SpirvEmitterState state(program, {});
    UseTestTarget(state);
    EmitBaseHeader(state.module, program);
    const auto define = [&](std::uint32_t binding) {
        const auto variable = state.module.DefineGlobalVariable(TypeStorageBufferPointer(state), spv::StorageClassStorageBuffer);
        state.module.AddAnnotation(spv::OpDecorate, variable, spv::DecorationDescriptorSet, 0u);
        state.module.AddAnnotation(spv::OpDecorate, variable, spv::DecorationBinding, binding);
        return variable;
    };
    state.bdaPagetableVariable = define(0);
    state.faultBufferVariable = define(1);
    const auto output = define(2);
    std::vector<std::uint32_t> interfaceVariables;
    if (!stops) {
        interfaceVariables.push_back(state.module.DefineGlobalVariable(TypePointer(state, spv::StorageClassInput, TypeU32(state)), spv::StorageClassInput));
        state.module.AddAnnotation(spv::OpDecorate, interfaceVariables[0], spv::DecorationBuiltIn, spv::BuiltInLocalInvocationIndex);
    }
    state.bdaStopsInvocations = stops;
    DefineGetBdaPointer(state);
    const auto main = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunction, TypeVoid(state), main, spv::FunctionControlMaskNone, TypeFunction(state));
    EmitLabel(state, state.module.AllocateId());
    SpirvValueEmitContext ctx(state);
    auto& instruction = writes ? program.CreateValue(IrOpcode::StoreAddressU32, IrType::Void) : extracted != 0u ? program.CreateValue(IrOpcode::LoadAddressU32x4, IrType::U32x4) : program.CreateValue(IrOpcode::LoadAddressU32, IrType::U32);
    IrBuilder ir(program);
    for (std::uint32_t dword = 0; dword < 4u; ++dword) {
        if ((extracted & (1u << dword)) == 0u) continue;
        auto& extract = program.CreateValue(IrOpcode::CompositeExtractU32x4, IrType::U32);
        extract.AddArgument(&instruction);
        extract.AddArgument(&ir.Constant(dword));
    }
    MemoryFlags flags{};
    flags.pc = 0x1234;
    instruction.SetFlags(flags);
    auto base = BdaConstant(state, address);
    if (!stops) {
        const auto index = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, TypeU32(state), index, interfaceVariables[0]);
        base = Binary(state, spv::OpIAdd, TypeScalarU64(state), base, Unary(state, spv::OpUConvert, TypeScalarU64(state), index));
    }
    const auto values = emit(ctx, instruction, base);
    for (std::uint32_t index = 0; index < values.size(); ++index) state.module.AddFunction(spv::OpStore, BdaWord(state, output, ConstantU32(state, index)), values[index]);
    state.module.AddFunction(spv::OpReturn);
    state.module.AddFunction(spv::OpFunctionEnd);
    state.module.AddExecutionMode(main, spv::ExecutionModeLocalSize, 1u, 1u, 1u);
    state.module.EmitEntryPoint(spv::ExecutionModelGLCompute, main, "main", interfaceVariables);
    return state.module.Finalize();
}

}

void SetBdaTestBytePointers(bool enabled) {
    bytePointers = enabled;
}

std::vector<std::uint32_t> MakeBdaTestShader(std::uint64_t address, std::uint32_t bits, std::int64_t offset) {
    using namespace ShaderRecompiler;
    return MakeShader(address, false, true, [&](SpirvValueEmitContext& ctx, const IrValue& instruction, std::uint32_t base) {
        if (offset != 0) base = AddBdaAddress(ctx, instruction, base, BdaConstant(ctx.state, offset < 0 ? std::uint64_t{0} - static_cast<std::uint64_t>(offset) : static_cast<std::uint64_t>(offset)), offset < 0);
        return std::vector<std::uint32_t>{EmitBdaRead(ctx, instruction, base, bits)};
    });
}

std::vector<std::uint32_t> MakeBdaSpanReadTestShader(std::uint64_t address, std::uint32_t offset, std::uint32_t extracted, bool coherent, bool stops) {
    using namespace ShaderRecompiler;
    return MakeShader(address, coherent, stops, [&](SpirvValueEmitContext& ctx, const IrValue& instruction, std::uint32_t base) {
        const auto values = EmitBdaDwordReads(ctx, instruction, base, offset, 4u);
        return std::vector<std::uint32_t>(values.begin(), values.end());
    }, extracted);
}

std::vector<std::uint32_t> MakeBdaDwordWriteTestShader(std::uint64_t address, std::uint32_t dwords, const std::uint32_t* values) {
    using namespace ShaderRecompiler;
    return MakeShader(address, false, true, [&](SpirvValueEmitContext& ctx, const IrValue& instruction, std::uint32_t base) {
        auto& state = ctx.state;
        std::vector<std::uint32_t> parts;
        for (std::uint32_t dword = 0; dword < dwords; ++dword) parts.push_back(ConstantU32(state, values[dword]));
        const auto composite = state.module.AllocateId();
        if (dwords == 2u) state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 2u), composite, parts[0], parts[1]);
        else if (dwords == 3u) state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 3u), composite, parts[0], parts[1], parts[2]);
        else state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4u), composite, parts[0], parts[1], parts[2], parts[3]);
        EmitBdaDwordWrites(ctx, instruction, base, 0u, dwords, composite);
        return std::vector<std::uint32_t>{ConstantU32(state, 1u)};
    }, 0u, true);
}

std::vector<std::uint32_t> MakeBdaDwordReadTestShader(std::uint64_t address, std::uint32_t dwords, bool coherent, bool stops) {
    using namespace ShaderRecompiler;
    return MakeShader(address, coherent, stops, [&](SpirvValueEmitContext& ctx, const IrValue& instruction, std::uint32_t base) {
        const auto values = EmitBdaDwordReads(ctx, instruction, base, 0u, dwords, true);
        return std::vector<std::uint32_t>(values.begin(), values.begin() + dwords);
    });
}

std::vector<std::uint32_t> MakeBdaStoreTestShader(std::uint64_t address, std::uint32_t value, std::uint32_t bits, bool coherent) {
    using namespace ShaderRecompiler;
    auto shader = MakeShader(address, coherent, true, [&](SpirvValueEmitContext& ctx, const IrValue& instruction, std::uint32_t base) {
        EmitBdaStore(ctx, instruction, base, ConstantU32(ctx.state, value), bits);
        return std::vector<std::uint32_t>{ConstantU32(ctx.state, 1u)};
    }, 0u, true);
#if ANYPS5_ENABLE_SPIRV_TOOLS
    shader = ValidateAndOptimizeSpirv(shader, VK_API_VERSION_1_1, shader[1], false, false);
#endif
    return shader;
}

std::vector<std::uint32_t> MakeBdaWriteTestShader(std::uint64_t address, std::uint32_t value, std::uint32_t bits, bool coherent) {
    using namespace ShaderRecompiler;
    auto shader = MakeShader(address, coherent, true, [&](SpirvValueEmitContext& ctx, const IrValue& instruction, std::uint32_t base) {
        EmitBdaWrite(ctx, instruction, base, ConstantU32(ctx.state, value), bits);
        return std::vector<std::uint32_t>{ConstantU32(ctx.state, 1u)};
    }, 0u, true);
#if ANYPS5_ENABLE_SPIRV_TOOLS
    shader = ValidateAndOptimizeSpirv(shader, VK_API_VERSION_1_1, shader[1], false, false);
#endif
    return shader;
}

std::vector<std::uint32_t> MakeBdaStoreLoadTestShader(std::uint64_t store, std::uint64_t load, std::uint32_t value, std::uint32_t bits) {
    using namespace ShaderRecompiler;
    auto shader = MakeShader(store, false, true, [&](SpirvValueEmitContext& ctx, const IrValue& instruction, std::uint32_t base) {
        EmitBdaStore(ctx, instruction, base, ConstantU32(ctx.state, value), bits);
        return std::vector<std::uint32_t>{EmitBdaRead(ctx, instruction, BdaConstant(ctx.state, load), 32u)};
    }, 0u, true);
#if ANYPS5_ENABLE_SPIRV_TOOLS
    shader = ValidateAndOptimizeSpirv(shader, VK_API_VERSION_1_1, shader[1], false, false);
#endif
    return shader;
}

std::vector<std::uint32_t> MakeBdaFaultSequenceTestShader(std::initializer_list<ShaderRecompiler::BdaAbi::FaultReason> reasons, std::uint64_t address) {
    using namespace ShaderRecompiler;
    return MakeShader(address, false, true, [&](SpirvValueEmitContext& ctx, const IrValue&, std::uint32_t base) {
        for (const auto reason : reasons) RecordBdaFault(ctx.state, base, ConstantU32(ctx.state, 4u), ConstantU32(ctx.state, 0x1234u), reason);
        return std::vector<std::uint32_t>{ConstantU32(ctx.state, 1u)};
    });
}

std::vector<std::uint32_t> MakeBdaAnchoredReadTestShader(const BdaAnchoredReadProgram& reads, bool anchored) {
    using namespace ShaderRecompiler;
    IrProgram program;
    program.Resources().stage = IrShaderStage::Compute;
    program.Info().usesDma = true;
    if (reads.coherent) {
        MemoryInfo memory;
        memory.coherent = true;
        program.Resources().memoryInfo = {memory};
    }
    SpirvEmitterState state(program, {});
    UseTestTarget(state);
    EmitBaseHeader(state.module, program);
    if (reads.elect) {
        state.module.EmitCapability(spv::CapabilityGroupNonUniform);
        state.module.EmitCapability(spv::CapabilityGroupNonUniformBallot);
        state.requirements.subgroupBallot = true;
    }
    const auto define = [&](std::uint32_t binding) {
        const auto variable = state.module.DefineGlobalVariable(TypeStorageBufferPointer(state), spv::StorageClassStorageBuffer);
        state.module.AddAnnotation(spv::OpDecorate, variable, spv::DecorationDescriptorSet, 0u);
        state.module.AddAnnotation(spv::OpDecorate, variable, spv::DecorationBinding, binding);
        return variable;
    };
    state.bdaPagetableVariable = define(0);
    state.faultBufferVariable = define(1);
    const auto output = define(2);
    std::vector<std::uint32_t> interfaceVariables{state.module.DefineGlobalVariable(TypePointer(state, spv::StorageClassInput, TypeU32(state)), spv::StorageClassInput)};
    state.module.AddAnnotation(spv::OpDecorate, interfaceVariables[0], spv::DecorationBuiltIn, spv::BuiltInLocalInvocationIndex);
    state.bdaStopsInvocations = reads.stops;
    DefineGetBdaPointer(state);
    if (anchored) DefineBdaAnchorFunction(state);
    const auto main = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunction, TypeVoid(state), main, spv::FunctionControlMaskNone, TypeFunction(state));
    EmitLabel(state, state.module.AllocateId());
    SpirvValueEmitContext ctx(state);
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto input = [&](std::uint32_t word) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, u32, value, BdaWord(state, output, word));
        return value;
    };
    const auto base = Binary(state, spv::OpBitwiseOr, u64, Unary(state, spv::OpUConvert, u64, input(ConstantU32(state, BdaAnchoredReadInputWord))), Binary(state, spv::OpShiftLeftLogical, u64, Unary(state, spv::OpUConvert, u64, input(ConstantU32(state, BdaAnchoredReadInputWord + 1u))), BdaConstant(state, 32u)));
    SpirvEmitterState::BdaAnchor anchor{};
    if (anchored) EmitBdaAnchorRange(state, anchor, base);
    const auto selector = input(ConstantU32(state, BdaAnchoredReadInputWord + 2u));
    const auto laneIndex = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, u32, laneIndex, interfaceVariables[0]);
    const auto low = input(Binary(state, spv::OpIAdd, u32, laneIndex, ConstantU32(state, BdaAnchoredReadInputWord + 3u)));
    const auto slot = Binary(state, spv::OpIMul, u32, laneIndex, ConstantU32(state, 4u));
    IrBuilder ir(program);
    for (std::uint32_t index = 0; index < reads.reads.size(); ++index) {
        const auto& read = reads.reads[index];
        const auto opcode = read.bits == 8u ? IrOpcode::LoadAddressU8 : read.bits == 16u ? IrOpcode::LoadAddressU16 : read.dwords == 2u ? IrOpcode::LoadAddressU32x2 : read.dwords == 3u ? IrOpcode::LoadAddressU32x3 : read.dwords == 4u ? IrOpcode::LoadAddressU32x4 : IrOpcode::LoadAddressU32;
        const auto type = read.bits != 32u || read.dwords == 1u ? IrType::U32 : read.dwords == 2u ? IrType::U32x2 : read.dwords == 3u ? IrType::U32x3 : IrType::U32x4;
        auto& instruction = program.CreateValue(opcode, type);
        MemoryFlags flags{};
        flags.pc = 0x1234;
        instruction.SetFlags(flags);
        if (read.bits == 32u && read.dwords > 1u) {
            const auto extract = read.dwords == 2u ? IrOpcode::CompositeExtractU32x2 : read.dwords == 3u ? IrOpcode::CompositeExtractU32x3 : IrOpcode::CompositeExtractU32x4;
            for (std::uint32_t dword = 0; dword < read.dwords; ++dword) {
                if ((read.used & (1u << dword)) == 0u) continue;
                auto& user = program.CreateValue(extract, IrType::U32);
                user.AddArgument(&instruction);
                user.AddArgument(&ir.Constant(dword));
            }
        }
        EmitIfCondition(state, Binary(state, spv::OpIEqual, TypeBool(state), selector, ConstantU32(state, index)), [&] {
            const auto lookup = [&] {
                if (reads.sentinel) {
                    const auto sentinel = ConstantU32(state, BdaAnchoredReadSentinel);
                    return std::array<std::uint32_t, 4>{sentinel, sentinel, sentinel, sentinel};
                }
                const auto address = AddBdaAddress(ctx, instruction, base, Unary(state, spv::OpUConvert, u64, low), false);
                if (read.bits == 32u) return EmitBdaDwordReads(ctx, instruction, address, static_cast<std::uint32_t>(read.immediate), read.dwords);
                return std::array<std::uint32_t, 4>{EmitBdaRead(ctx, instruction, AddBdaImmediate(ctx, instruction, address, read.immediate), read.bits)};
            };
            const auto values = anchored ? EmitAnchoredBdaRead(state, instruction, anchor, low, read.immediate, read.bits, read.dwords, 0u, lookup) : lookup();
            for (std::uint32_t dword = 0; dword < (read.bits == 32u ? read.dwords : 1u); ++dword) {
                state.module.AddFunction(spv::OpStore, BdaWord(state, output, Binary(state, spv::OpIAdd, u32, slot, ConstantU32(state, dword))), values[dword]);
            }
        });
    }
    state.module.AddFunction(spv::OpReturn);
    state.module.AddFunction(spv::OpFunctionEnd);
    state.module.AddExecutionMode(main, spv::ExecutionModeLocalSize, reads.lanes, 1u, 1u);
    state.module.EmitEntryPoint(spv::ExecutionModelGLCompute, main, "main", interfaceVariables);
    return state.module.Finalize();
}

std::vector<std::uint32_t> MakeBdaAnchoredWriteTestShader(std::uint32_t lanes, bool elect) {
    using namespace ShaderRecompiler;
    IrProgram program;
    program.Resources().stage = IrShaderStage::Compute;
    program.Info().usesDma = true;
    program.Info().bdaWrites = true;
    SpirvEmitterState state(program, {});
    const std::array<std::uint32_t, 5> capabilities{
        spv::CapabilityInt64,
        spv::CapabilityPhysicalStorageBufferAddresses,
        spv::CapabilityGroupNonUniform,
        spv::CapabilityGroupNonUniformBallot,
        spv::CapabilityStorageBuffer8BitAccess,
    };
    state.supportedCapabilities = std::span(capabilities).first(capabilities.size() - (bytePointers ? 0u : 1u));
    EmitBaseHeader(state.module, program);
    if (elect) {
        state.module.EmitCapability(spv::CapabilityGroupNonUniform);
        state.module.EmitCapability(spv::CapabilityGroupNonUniformBallot);
        state.requirements.subgroupBallot = true;
        state.bdaSubgroupCoalesce = true;
    }
    const auto define = [&](std::uint32_t binding) {
        const auto variable = state.module.DefineGlobalVariable(TypeStorageBufferPointer(state), spv::StorageClassStorageBuffer);
        state.module.AddAnnotation(spv::OpDecorate, variable, spv::DecorationDescriptorSet, 0u);
        state.module.AddAnnotation(spv::OpDecorate, variable, spv::DecorationBinding, binding);
        return variable;
    };
    state.bdaPagetableVariable = define(0);
    state.faultBufferVariable = define(1);
    const auto control = define(2);
    std::vector<std::uint32_t> interfaceVariables{state.module.DefineGlobalVariable(TypePointer(state, spv::StorageClassInput, TypeU32(state)), spv::StorageClassInput)};
    state.module.AddAnnotation(spv::OpDecorate, interfaceVariables[0], spv::DecorationBuiltIn, spv::BuiltInLocalInvocationIndex);
    state.bdaStopsInvocations = false;
    DefineGetBdaPointer(state);
    DefineBdaAnchorFunction(state);
    const auto main = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunction, TypeVoid(state), main, spv::FunctionControlMaskNone, TypeFunction(state));
    EmitLabel(state, state.module.AllocateId());
    SpirvValueEmitContext ctx(state);
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto boolean = TypeBool(state);
    const auto loadWord = [&](std::uint32_t word) {
        const auto value = state.module.AllocateId();
        state.module.AddFunction(spv::OpLoad, u32, value, BdaWord(state, control, word));
        return value;
    };
    const auto base = Binary(state, spv::OpBitwiseOr, u64, Unary(state, spv::OpUConvert, u64, loadWord(ConstantU32(state, 0u))), Binary(state, spv::OpShiftLeftLogical, u64, Unary(state, spv::OpUConvert, u64, loadWord(ConstantU32(state, 1u))), BdaConstant(state, 32u)));
    const auto mode = loadWord(ConstantU32(state, 2u));
    const auto value = loadWord(ConstantU32(state, 3u));
    const auto stride = loadWord(ConstantU32(state, 4u));
    const auto secondBase = loadWord(ConstantU32(state, 5u));
    const auto lane = state.module.AllocateId();
    state.module.AddFunction(spv::OpLoad, u32, lane, interfaceVariables[0]);
    const auto low = Binary(state, spv::OpIMul, u32, lane, stride);
    SpirvEmitterState::BdaAnchor anchor{};
    EmitBdaAnchorRange(state, anchor, base);
    auto& instruction = program.CreateValue(IrOpcode::StoreAddressU32, IrType::Void);
    MemoryFlags flags{};
    flags.pc = 0x2468;
    instruction.SetFlags(flags);
    const auto runMode = [&](std::uint32_t id, const auto& body) {
        EmitIfCondition(state, Binary(state, spv::OpIEqual, boolean, mode, ConstantU32(state, id)), body);
    };
    const auto doStore = [&](std::uint32_t bits) {
        const auto lookup = [&] { EmitBdaStore(ctx, instruction, AddBdaAddress(ctx, instruction, base, Unary(state, spv::OpUConvert, u64, low), false), value, bits); };
        EmitAnchoredBdaStore(state, instruction, anchor, low, 0, bits, value, lookup);
    };
    const auto doWide = [&](std::uint32_t dwords) {
        const auto vectorType = TypeU32Vector(state, dwords);
        const auto vec = state.module.AllocateId();
        const auto v1 = Binary(state, spv::OpIAdd, u32, value, ConstantU32(state, 1u));
        const auto v2 = Binary(state, spv::OpIAdd, u32, value, ConstantU32(state, 2u));
        const auto v3 = Binary(state, spv::OpIAdd, u32, value, ConstantU32(state, 3u));
        if (dwords == 2u) state.module.AddFunction(spv::OpCompositeConstruct, vectorType, vec, value, v1);
        else if (dwords == 3u) state.module.AddFunction(spv::OpCompositeConstruct, vectorType, vec, value, v1, v2);
        else state.module.AddFunction(spv::OpCompositeConstruct, vectorType, vec, value, v1, v2, v3);
        const auto lookup = [&] { EmitBdaDwordWrites(ctx, instruction, AddBdaAddress(ctx, instruction, base, Unary(state, spv::OpUConvert, u64, low), false), 0u, dwords, vec); };
        EmitAnchoredBdaDwordWrites(state, instruction, anchor, low, 0, dwords, vec, lookup);
    };
    runMode(0u, [&] { doStore(8u); });
    runMode(1u, [&] { doStore(16u); });
    runMode(2u, [&] { doStore(32u); });
    runMode(3u, [&] { doWide(2u); });
    runMode(4u, [&] { doWide(3u); });
    runMode(5u, [&] { doWide(4u); });
    runMode(6u, [&] {
        const auto scope = ConstantU32(state, spv::ScopeDevice);
        const auto relaxed = ConstantU32(state, spv::MemorySemanticsMaskNone);
        const auto op = [&](std::uint32_t pointer, std::uint32_t) {
            const auto old = state.module.AllocateId();
            state.module.AddFunction(spv::OpAtomicIAdd, u32, old, pointer, scope, relaxed, value);
            return old;
        };
        const auto lookup = [&] {
            return EmitBdaAtomic(ctx, instruction, AddBdaAddress(ctx, instruction, base, Unary(state, spv::OpUConvert, u64, low), false), 4u, [&](std::uint32_t pointer) { return op(pointer, 0u); });
        };
        const auto old = EmitAnchoredBdaAtomic(state, instruction, anchor, low, 0, 4u, op, lookup);
        state.module.AddFunction(spv::OpStore, BdaWord(state, control, Binary(state, spv::OpIAdd, u32, ConstantU32(state, 16u), lane)), old);
    });
    runMode(7u, [&] {
        const auto firstLookup = [&] { EmitBdaStore(ctx, instruction, AddBdaAddress(ctx, instruction, base, Unary(state, spv::OpUConvert, u64, low), false), value, 32u); };
        EmitAnchoredBdaStore(state, instruction, anchor, low, 0, 32u, value, firstLookup);
        EmitBdaStore(ctx, instruction, AddBdaAddress(ctx, instruction, base, Unary(state, spv::OpUConvert, u64, Binary(state, spv::OpIAdd, u32, low, secondBase)), false), Binary(state, spv::OpIAdd, u32, value, ConstantU32(state, 0x1111u)), 32u);
    });
    state.module.AddFunction(spv::OpReturn);
    state.module.AddFunction(spv::OpFunctionEnd);
    state.module.AddExecutionMode(main, spv::ExecutionModeLocalSize, lanes, 1u, 1u);
    state.module.EmitEntryPoint(spv::ExecutionModelGLCompute, main, "main", interfaceVariables);
    return state.module.Finalize();
}
