#define SPV_ENABLE_UTILITY_CODE
#include "BdaAbi.hpp"
#include "Recompiler.hpp"
#include "IntermediateRepresentation/IrBuilder.hpp"
#include "SpirvBackend/SpirvEmitter.hpp"
#if ANYPS5_ENABLE_SPIRV_TOOLS
#include <spirv-tools/libspirv.hpp>
#endif
#include "IntermediateRepresentation/IrProgram.hpp"
#include "Optimization/ShaderStageInputInfo.hpp"
#include "SpirvBackend/SpirvOptimizer.hpp"
#include <spirv/unified1/spirv.hpp>
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <initializer_list>

namespace {

using namespace ShaderRecompiler;

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::vector<std::uint32_t> recompile(std::span<const std::uint32_t> code) {
    const std::array<std::uint32_t, 12> userData{0x10000000u, 0x00100000u, 0x40u, 0x00027facu, 0u, 0u, 0u, 0u, 7u, 9u, 0x10002000u, 0u};
    const std::array<std::string_view, 1> extensions{"SPV_KHR_storage_buffer_storage_class"};
    const std::array<std::uint32_t, 2> capabilities{spv::CapabilityShader, spv::CapabilityGroupNonUniform};
    RecompileRequest request{};
    request.shader = {ShaderStage::Compute, 0x20000u, code, 0, {}};
    request.context.waveSize = 64;
    request.context.userDataBaseRegister = 0;
    request.context.userData = userData;
    request.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    request.target.vulkanVersion = 0x00403000u;
    request.target.spirvVersion = 0x00010600u;
    request.target.subgroupSize = 64;
    request.target.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
    request.target.supportedCapabilities = capabilities;
    request.target.supportedExtensions = extensions;
    request.target.maxWorkgroupSize = {1024u, 1024u, 64u};
    request.target.maxWorkgroupInvocations = 1024;
    request.target.maxWorkgroupSharedMemoryBytes = 49152;
    request.layout = {0, 0, 0, 128};
    request.useCache = false;
    auto result = Recompile(request);
    require(!result.spirv.empty(), "the shader did not recompile");
    return result.spirv.Copy();
}

void requirePixelLdsBufferDeclaresVariablesFirst() {
    constexpr std::array<std::uint32_t, 14> code{
        0x7e2202ffu, 32000u, 0x7e2402ffu, 0x11110000u, 0xd8340000u, 0x00001211u, 0xbf8cc07fu,
        0xd8d80000u, 0x0a000011u, 0xbf8cc07fu, 0xf800180fu, 0x0a0a0a0au, 0xbf810000u, 0xbf9f0000u
    };
    const std::array<std::string_view, 1> extensions{"SPV_KHR_storage_buffer_storage_class"};
    const std::array<std::uint32_t, 5> capabilities{spv::CapabilityShader, spv::CapabilityGroupNonUniform, spv::CapabilityGroupNonUniformVote, spv::CapabilityGroupNonUniformBallot, spv::CapabilityGroupNonUniformShuffle};
    for (const std::uint32_t subgroup : {32u, 64u}) {
        ShaderPixelStageInfo pixel{};
        pixel.targetOutputMode[0] = 9;
        pixel.targetExportMapping.fill(0xe4u);
        RecompileRequest request{};
        request.shader = {ShaderStage::Fragment, 0x20000u, code, 0, {}};
        request.context.waveSize = 64;
        request.context.pixel = pixel;
        request.target.vulkanVersion = 0x00403000u;
        request.target.spirvVersion = 0x00010600u;
        request.target.subgroupSize = subgroup;
        request.target.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
        request.target.supportedCapabilities = capabilities;
        request.target.supportedExtensions = extensions;
        request.target.largePixelFunctionLdsBuffer = true;
        request.target.pixelFunctionStorageDwords = 1u;
        request.layout = {0, 0, 0, 128};
        request.useCache = false;
        const auto result = Recompile(request);
        require(result.functionLdsBuffer, "a pixel shader's LDS array over the function storage limit was not backed by a buffer");
        bool instructionSeen = false;
        const auto words = result.spirv.Words();
        for (std::size_t cursor = 5; cursor < words.size();) {
            const auto length = words[cursor] >> spv::WordCountShift;
            require(length != 0u && length <= words.size() - cursor, "truncated SPIR-V instruction");
            const auto op = words[cursor] & spv::OpCodeMask;
            if (op == spv::OpFunction) instructionSeen = false;
            else if (op == spv::OpVariable) require(!instructionSeen, "a function variable follows another instruction");
            else if (op == spv::OpLoad || op == spv::OpGroupNonUniformElect) instructionSeen = true;
            cursor += length;
        }
    }
}

enum class SampleSelection { Plain, Entry, Arithmetic, EntryLoop, Loop };

void requireUniformSampleSelection(SampleSelection shape, bool inlineNanRepairs = false) {
    const bool selected = shape != SampleSelection::Plain;
    const bool arithmetic = shape == SampleSelection::Arithmetic;
    const bool loop = shape == SampleSelection::EntryLoop || shape == SampleSelection::Loop;
    IrProgram program;
    program.SetWaveSize(32u);
    program.Resources().stage = IrShaderStage::Pixel;
    program.Resources().srtPlanComplete = true;
    program.Resources().resourceTrackingComplete = true;
    program.Metadata().shaderInfoComplete = true;
    program.Metadata().bindingLayoutComplete = true;
    auto& entry = program.CreateBlock();
    program.SetEntryBlock(entry);
    program.BlockOrder().push_back(&entry);
    program.Metadata().blockInfo.emplace_back();
    IrBlock* headerBlock = &entry;
    if (shape == SampleSelection::Loop) {
        headerBlock = &program.CreateBlock();
        program.BlockOrder().push_back(headerBlock);
        program.Metadata().blockInfo.emplace_back().id = headerBlock->Id();
        program.Metadata().blockInfo.front().terminator.kind = TerminatorKind::Branch;
        program.Metadata().blockInfo.front().terminator.trueBlock = headerBlock->Id();
        entry.AddBranch(headerBlock);
    }
    IrBuilder builder(program);
    builder.SetInsertionPoint(*headerBlock);
    auto& zero = builder.Constant(0u);
    auto& flag = builder.GetUserData(static_cast<ScalarReg>(0u));
    auto& condition = builder.INotEqual(flag, zero);
    auto& imageHandle = builder.Emit(IrOpcode::GetImageResource, IrType::ImageResource, {&zero, &zero, &zero, &zero, &zero, &zero, &zero, &zero});
    auto& samplerHandle = builder.Emit(IrOpcode::GetSamplerResource, IrType::SamplerResource, {&zero, &zero, &zero, &zero});
    auto& address = builder.Emit(IrOpcode::MakeImageAddress, IrType::ImageAddress, {&zero, &zero, &zero, &zero, &zero, &zero, &zero, &zero, &zero, &zero, &zero, &zero, &zero});
    auto& sample = builder.Emit(IrOpcode::ImageSampleRaw, IrType::U32x4, {&imageHandle, &samplerHandle, &address, &builder.ConstantBool(true)});
    auto& channel = builder.CompositeExtract(sample, 0u);
    const auto repair = [&](IrValue& bits) -> IrValue& {
        auto& magnitude = builder.Emit(IrOpcode::BitwiseAnd32, IrType::U32, {&bits, &builder.Constant(0x7fffffffu)});
        auto& isNan = builder.Emit(IrOpcode::UGreaterThan32, IrType::Bool, {&magnitude, &builder.Constant(0x7f800000u)});
        return builder.Select(isNan, builder.Constant(0x7fc12345u), bits);
    };
    auto& value = arithmetic ? repair(repair(channel)) : channel;
    if (selected) {
        auto& output = builder.Select(condition, value, zero);
        if (arithmetic) static_cast<void>(repair(repair(output)));
    }
    MemoryInfo memory{};
    memory.kind = ResourceKind::Image;
    memory.imageDimension = RdnaImageDimension::Dim2D;
    memory.imageAddressComponents = 3u;
    memory.imageSampleFlags = RdnaImageSampleFlagCompare;
    memory.dmask = 0xfu;
    memory.dataDwords = 4u;
    memory.componentCount = 4u;
    program.Resources().memoryInfo.push_back(memory);
    ImageResource image{};
    image.resourceClass = ImageResourceClass::Sampled;
    image.numericClass = IrTextureNumericClass::Float;
    image.dimension = memory.imageDimension;
    image.read = true;
    image.dimensionQueryOnly = false;
    image.depthCompare = true;
    image.emulatedCompare = EmulatedCompare::Unsupported;
    image.fmaskCompatible = false;
    image.cubeFaceCompatible = false;
    image.flatLineCompatible = false;
    program.Info().images.push_back(image);
    program.Info().samplers.emplace_back().depthCompare = true;
    auto& layout = program.Metadata().bindings;
    layout.userDataRegisters = {0u};
    layout.memoryOffsetDword = 1u;
    layout.pushDataStartDword = 0u;
    layout.descriptors = {{DescriptorBindingForImage(image), {0u}}, {DescriptorBindingKind::Samplers, {0u}}};
    if (loop) {
        auto& continuation = program.CreateBlock();
        auto& exit = program.CreateBlock();
        program.BlockOrder().push_back(&continuation);
        program.BlockOrder().push_back(&exit);
        program.Metadata().blockInfo.resize(program.BlockOrder().size());
        auto& header = program.Metadata().blockInfo[headerBlock->Id()];
        header.condition = &condition;
        header.terminator.kind = TerminatorKind::ConditionalBranch;
        header.terminator.trueBlock = continuation.Id();
        header.terminator.falseBlock = exit.Id();
        header.terminator.mergeBlock = exit.Id();
        header.terminator.continueBlock = continuation.Id();
        header.terminator.loopHeader = true;
        auto& backedge = program.Metadata().blockInfo[continuation.Id()];
        backedge.id = continuation.Id();
        backedge.terminator.kind = TerminatorKind::Branch;
        backedge.terminator.trueBlock = headerBlock->Id();
        program.Metadata().blockInfo[exit.Id()].id = exit.Id();
        headerBlock->AddBranch(&continuation);
        headerBlock->AddBranch(&exit);
        continuation.AddBranch(headerBlock);
    }
    ShaderPixelInputInfo pixel{};
    ShaderStageInputInfo inputs{};
    inputs.pixel = &pixel;
    CompiledBindingLayout bindings{};
    bindings.layout = layout;
    bindings.pushConstantSizeBytes = 4u;
    SpirvTargetOptions target{};
    target.vulkanVersion = 0x00401000u;
    target.spirvVersion = 0x00010300u;
    target.subgroupSize = 32u;
    target.inlineNanRepairs = inlineNanRepairs;
    std::vector<std::uint32_t> words;
    try {
        words = SpirvEmitter().Emit(program, inputs, bindings, target);
    } catch (const std::runtime_error& error) {
        if (shape == SampleSelection::EntryLoop && std::string_view(error.what()) == "value IR entry block has a predecessor") return;
        throw;
    }
    require(shape != SampleSelection::EntryLoop, "uniform sample selection: accepted a backedge to the entry block");
    std::uint32_t label = 0u;
    std::uint32_t loopLabel = 0u;
    std::uint32_t continueLabel = 0u;
    bool backedgeFound = false;
    std::uint32_t selections = 0u;
    for (std::size_t cursor = 5u; cursor < words.size();) {
        const auto count = words[cursor] >> 16u;
        require(count != 0u && count <= words.size() - cursor, "uniform sample selection: truncated SPIR-V instruction");
        const auto opcode = words[cursor] & 0xffffu;
        if (opcode == spv::OpLabel) label = words[cursor + 1u];
        if (opcode == spv::OpLoopMerge) {
            loopLabel = label;
            continueLabel = words[cursor + 2u];
        }
        if (opcode == spv::OpBranch && label == continueLabel) {
            require(words[cursor + 1u] == loopLabel, "uniform sample selection: backedge does not target the loop header");
            backedgeFound = true;
        }
        if (opcode == spv::OpSelectionMerge && words[cursor + 2u] == spv::SelectionControlDontFlattenMask) ++selections;
        cursor += count;
    }
    require(loop ? loopLabel != 0u && backedgeFound : loopLabel == 0u, "uniform sample selection: unexpected loop structure");
    require(selections == (selected && !loop ? 1u : 0u) + (arithmetic && !inlineNanRepairs ? 1u : 0u), "uniform sample selection: unexpected guarded region count");
#if ANYPS5_ENABLE_SPIRV_TOOLS
    std::string diagnostics;
    spvtools::SpirvTools validator(SPV_ENV_VULKAN_1_1);
    validator.SetMessageConsumer([&](spv_message_level_t, const char*, const spv_position_t&, const char* message) {
        if (message != nullptr) diagnostics += std::string(message) + '\n';
    });
    const bool valid = validator.Validate(words.data(), words.size());
    require(valid, "uniform sample selection: invalid SPIR-V:\n" + diagnostics);
#endif
}

void requireDistinctTargets(const char* name, std::span<const std::uint32_t> code) {
    const auto words = recompile(code);
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> 16u;
        require(count != 0 && cursor + count <= words.size(), std::string(name) + ": truncated SPIR-V instruction");
        if ((words[cursor] & 0xffffu) == spv::OpBranchConditional) {
            require(words[cursor + 2] != words[cursor + 3], std::string(name) + ": OpBranchConditional with the same true and false label, invalid in SPIR-V 1.6");
        }
        cursor += count;
    }
}

#if ANYPS5_ENABLE_SPIRV_TOOLS
enum class EntryFact { None, Saturate, Alias, Product };

void requireCrossRegionNan(bool conjunct, bool certified = false, bool unproved = false, EntryFact entryFact = EntryFact::None) {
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
    const auto constant = [&](std::uint32_t word) {
        auto& value = program.CreateValue(IrOpcode::Void, IrType::U32);
        value.SetImmediateU32(word);
        return &value;
    };
    const auto emit = [&](IrOpcode opcode, IrType type, std::initializer_list<IrValue*> arguments) {
        auto& value = program.CreateValue(opcode, type);
        for (auto* argument : arguments) value.AddArgument(argument);
        block.AppendInstruction(&value);
        return &value;
    };
    MemoryInfo output;
    output.kind = ResourceKind::Buffer;
    program.Resources().memoryInfo.push_back(output);
    program.Info().buffers.emplace_back().written = true;
    auto* zero = constant(0u);
    auto* nan = constant(0x7fc12345u);
    const auto isNan = [&](IrValue* value) {
        auto* magnitude = emit(IrOpcode::BitwiseAnd32, IrType::U32, {value, constant(0x7fffffffu)});
        return emit(IrOpcode::UGreaterThan32, IrType::Bool, {magnitude, constant(0x7f800000u)});
    };
    const auto select = [&](IrValue* condition) { return emit(IrOpcode::SelectU32, IrType::U32, {condition, nan, zero}); };
    auto* entry = certified ? emit(IrOpcode::LaneId, IrType::U32, {}) : nan;
    IrValue* alias = nullptr;
    if (entryFact != EntryFact::None) {
        auto* value = emit(IrOpcode::BitCastF32U32, IrType::F32, {entry});
        if (entryFact == EntryFact::Saturate) value = emit(IrOpcode::FPSaturate32, IrType::F32, {value});
        if (entryFact == EntryFact::Product) value = emit(IrOpcode::FPMul32, IrType::F32, {value, emit(IrOpcode::BitCastF32U32, IrType::F32, {constant(0x7f7fffffu)})});
        alias = emit(IrOpcode::BitCastU32F32, IrType::U32, {value});
        if (entryFact != EntryFact::Alias) entry = alias;
        emit(IrOpcode::ControlNop, IrType::Void, {});
    }
    auto* first = select(isNan(entry));
    auto* second = select(isNan(entryFact == EntryFact::Alias ? alias : first));
    auto* condition = isNan(second);
    if (certified) {
        auto* magnitude = emit(IrOpcode::BitwiseAnd32, IrType::U32, {second, constant(0x7fffffffu)});
        auto* infinity = emit(IrOpcode::IEqual32, IrType::Bool, {magnitude, constant(unproved ? 0x3f800000u : 0x7f800000u)});
        condition = emit(IrOpcode::LogicalOr, IrType::Bool, {condition, infinity});
    } else emit(IrOpcode::ControlNop, IrType::Void, {});
    if (conjunct) condition = emit(IrOpcode::LogicalAnd, IrType::Bool, {condition, condition});
    auto* third = select(condition);
    auto* fourth = select(isNan(third));
    auto& active = program.CreateValue(IrOpcode::Void, IrType::Bool);
    active.SetImmediateBool(true);
    auto* resource = emit(IrOpcode::GetBufferResource, IrType::BufferResource, {constant(0x1000u), zero, constant(4u), constant(0x31016facu)});
    emit(IrOpcode::StoreBufferU32, IrType::Void, {resource, zero, zero, zero, fourth, &active});
    ShaderComputeInputInfo compute;
    compute.threadsNum[0] = 32;
    compute.threadsNum[1] = 1;
    compute.threadsNum[2] = 1;
    compute.hostSubgroupSize = 32;
    compute.waveSize = 32;
    ShaderStageInputInfo inputs;
    inputs.compute = &compute;
    CompiledBindingLayout bindings;
    auto& layout = program.Metadata().bindings;
    layout.memoryOffsetCount = 1u;
    layout.pushDataStartDword = 0u;
    layout.descriptors = {{DescriptorBindingKind::Buffers, {0u}}};
    bindings.layout = layout;
    bindings.pushConstantSizeBytes = 4u;
    SpirvTargetOptions target{};
    target.vulkanVersion = 0x00403000u;
    target.spirvVersion = 0x00010600u;
    target.subgroupSize = 32;
    const auto words = ValidateAndOptimizeSpirv(SpirvEmitter().Emit(program, inputs, bindings, target), target.vulkanVersion, target.spirvVersion, false, !certified, !certified);
    std::unordered_set<std::uint32_t> combinedConditions;
    std::size_t combinedSelects = 0;
    std::unordered_map<std::uint32_t, std::uint32_t> constants;
    bool storedNan = false;
    std::size_t entryChecks = 0u;
    std::unordered_map<std::uint32_t, std::array<std::uint32_t, 2>> magnitudeComparisons;
    for (std::size_t cursor = 5; cursor < words.size(); cursor += words[cursor] >> 16u) {
        const auto opcode = words[cursor] & 0xffffu;
        if (opcode == spv::OpConstant && (words[cursor] >> 16u) == 4u) constants.emplace(words[cursor + 2], words[cursor + 3]);
        if (opcode == spv::OpUGreaterThan) magnitudeComparisons.emplace(words[cursor + 2], std::array{words[cursor + 3], words[cursor + 4]});
        if (opcode == spv::OpSelect) {
            const auto comparison = magnitudeComparisons.find(words[cursor + 3]);
            if (comparison != magnitudeComparisons.end() && comparison->second == std::array{words[cursor + 4], words[cursor + 5]}) ++entryChecks;
        }
        if (opcode == spv::OpLogicalOr) combinedConditions.insert(words[cursor + 2]);
        if (opcode == spv::OpSelect && combinedConditions.contains(words[cursor + 3])) ++combinedSelects;
        if (opcode == spv::OpStore) {
            const auto value = constants.find(words[cursor + 2]);
            storedNan |= value != constants.end() && value->second == 0x7fc12345u;
        }
    }
    if (entryFact != EntryFact::None) require(entryChecks == (entryFact == EntryFact::Saturate ? 0u : 1u), "an entry certificate must reuse magnitude aliases and unconditional bounds without assuming an arithmetic result is bounded");
    if (certified) require(combinedSelects == (unproved ? 2u : 1u), "a certified finite condition must retain only its exact-fallback selection");
    else require(storedNan, "a NaN predicate crossing arithmetic regions lost its exceptional value");
}
#endif

void requireNanPropagateAndRegionBudget() {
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
    const auto constantU32 = [&](std::uint32_t word) {
        auto& value = program.CreateValue(IrOpcode::Void, IrType::U32);
        value.SetImmediateU32(word);
        return &value;
    };
    const auto constantBool = [&](bool flag) {
        auto& value = program.CreateValue(IrOpcode::Void, IrType::Bool);
        value.SetImmediateBool(flag);
        return &value;
    };
    const auto emit = [&](IrOpcode opcode, IrType type, std::initializer_list<IrValue*> arguments) {
        auto& value = program.CreateValue(opcode, type);
        for (auto* argument : arguments) value.AddArgument(argument);
        block.AppendInstruction(&value);
        return &value;
    };
    MemoryInfo lds;
    lds.kind = ResourceKind::Lds;
    program.Resources().memoryInfo.push_back(lds);
    auto* zero = constantU32(0u);
    auto* lane = emit(IrOpcode::LaneId, IrType::U32, {});
    auto* acc = emit(IrOpcode::BitCastF32U32, IrType::F32, {lane});
    auto* mask = constantU32(4u);
    auto* quiet = constantBool(false);
    for (std::size_t i = 0; i < 20u; ++i) {
        auto* next = emit(IrOpcode::FPAdd32, IrType::F32, {acc, acc});
        acc = emit(IrOpcode::NanPropagateF32, IrType::F32, {next, mask, quiet, acc, next, acc});
    }
    auto* bits = emit(IrOpcode::BitCastU32F32, IrType::U32, {acc});
    emit(IrOpcode::WriteSharedU32, IrType::Void, {zero, bits, constantBool(true)});
    ShaderComputeInputInfo compute;
    compute.threadsNum[0] = 32;
    compute.threadsNum[1] = 1;
    compute.threadsNum[2] = 1;
    compute.hostSubgroupSize = 32;
    compute.waveSize = 32;
    compute.ldsSizeDwords = 1;
    ShaderStageInputInfo inputs;
    inputs.compute = &compute;
    CompiledBindingLayout bindings;
    bindings.layout = program.Metadata().bindings;
    SpirvTargetOptions target{};
    target.vulkanVersion = 0x00403000u;
    target.spirvVersion = 0x00010600u;
    target.subgroupSize = 32;
    const auto words = SpirvEmitter().Emit(program, inputs, bindings, target);
    std::size_t functions = 0u;
    std::size_t calls = 0u;
    for (std::size_t cursor = 5; cursor < words.size(); cursor += words[cursor] >> 16u) {
        const auto opcode = words[cursor] & 0xffffu;
        if (opcode == spv::OpFunction) ++functions;
        if (opcode == spv::OpFunctionCall) ++calls;
    }
    require(functions == 1u && calls == 0u, "NanPropagateF32 should emit inline without helper call barriers");
#if ANYPS5_ENABLE_SPIRV_TOOLS
    std::string diagnostics;
    spvtools::SpirvTools validator(SPV_ENV_VULKAN_1_3);
    validator.SetMessageConsumer([&](spv_message_level_t, const char*, const spv_position_t&, const char* message) {
        if (message != nullptr) diagnostics += std::string(message) + '\n';
    });
    require(validator.Validate(words.data(), words.size()), "inline NanPropagateF32 module failed SPIR-V validation:\n" + diagnostics);
#endif
}

struct WaveLdsHost {
    std::uint32_t waveSize = 64u;
    std::uint32_t reportedSubgroup = 0u;
    bool memoryBarriers = false;
};

std::vector<std::uint32_t> emitWaveWorkgroup(std::uint32_t threads, std::uint32_t hostSubgroup, bool spanned, std::uint32_t ldsDwords, std::uint32_t invocations, std::uint32_t sharedBytes, const WaveLdsHost& host = {}) {
    IrProgram program;
    program.SetWaveSize(host.waveSize);
    program.Resources().stage = IrShaderStage::Compute;
    program.Resources().srtPlanComplete = true;
    program.Resources().resourceTrackingComplete = true;
    program.Metadata().shaderInfoComplete = true;
    program.Metadata().bindingLayoutComplete = true;
    auto& block = program.CreateBlock();
    program.SetEntryBlock(block);
    program.BlockOrder().push_back(&block);
    program.Metadata().blockInfo.emplace_back();
    auto& zero = program.CreateValue(IrOpcode::Void, IrType::U32);
    zero.SetImmediateU32(0u);
    auto& truth = program.CreateValue(IrOpcode::Void, IrType::Bool);
    truth.SetImmediateBool(true);
    auto& lane = program.CreateValue(IrOpcode::LaneId, IrType::U32);
    block.AppendInstruction(&lane);
    auto& store = program.CreateValue(IrOpcode::WriteSharedU32, IrType::Void);
    store.AddArgument(&zero);
    store.AddArgument(&lane);
    store.AddArgument(&truth);
    block.AppendInstruction(&store);
    MemoryInfo lds;
    lds.kind = ResourceKind::Lds;
    program.Resources().memoryInfo.push_back(lds);
    ShaderComputeInputInfo compute;
    compute.threadsNum[0] = threads;
    compute.threadsNum[1] = 1;
    compute.threadsNum[2] = 1;
    compute.hostSubgroupSize = host.reportedSubgroup != 0u ? host.reportedSubgroup : hostSubgroup;
    compute.waveSize = host.waveSize;
    compute.ldsSizeDwords = ldsDwords;
    ShaderStageInputInfo inputs;
    inputs.compute = &compute;
    CompiledBindingLayout bindings;
    bindings.layout = program.Metadata().bindings;
    static constexpr std::array<std::uint32_t, 5> capabilities{spv::CapabilityShader, spv::CapabilityGroupNonUniform, spv::CapabilityGroupNonUniformBallot, spv::CapabilityGroupNonUniformShuffle, spv::CapabilityGroupNonUniformVote};
    SpirvTargetOptions target{};
    target.vulkanVersion = 0x00403000u;
    target.spirvVersion = 0x00010600u;
    target.subgroupSize = hostSubgroup;
    target.supportedCapabilities = capabilities;
    target.spannedWaves = spanned;
    target.waveLdsMemoryBarriers = host.memoryBarriers;
    target.maxWorkgroupSize = {invocations, invocations, 64u};
    target.maxWorkgroupInvocations = invocations;
    target.maxWorkgroupSharedMemoryBytes = sharedBytes;
    return SpirvEmitter().Emit(program, inputs, bindings, target);
}

std::uint32_t emittedSpannedLocalSize(std::uint32_t ldsDwords, std::uint32_t invocations, std::uint32_t sharedBytes) {
    const auto words = emitWaveWorkgroup(256u, 32u, true, ldsDwords, invocations, sharedBytes);
    for (std::size_t cursor = 5; cursor < words.size() && (words[cursor] >> 16u) != 0u; cursor += words[cursor] >> 16u) {
        if ((words[cursor] & 0xffffu) == spv::OpExecutionMode && (words[cursor] >> 16u) == 6u && words[cursor + 2u] == spv::ExecutionModeLocalSize) return words[cursor + 3u] * words[cursor + 4u] * words[cursor + 5u];
    }
    throw std::runtime_error("spanned workgroup limits: the module has no LocalSize");
}

void requireSpannedWorkgroupLimits() {
    require(emittedSpannedLocalSize(256u, 1024u, 32768u) == 256u, "spanned workgroup limits: a 256-thread Wave64 workgroup within the device limits did not span its waves");
    require(emittedSpannedLocalSize(256u, 128u, 32768u) == 128u, "spanned workgroup limits: a 256-thread Wave64 workgroup spanned its waves on a device limited to 128 invocations");
    require(emittedSpannedLocalSize(3968u, 1024u, 16384u) == 128u, "spanned workgroup limits: a Wave64 workgroup spanned its waves although its LDS and wave exchange exceed the shared memory limit");
    require(emittedSpannedLocalSize(3968u, 1024u, 32768u) == 256u, "spanned workgroup limits: a Wave64 workgroup whose LDS and wave exchange fit the shared memory limit did not span its waves");
    const auto narrow = emitWaveWorkgroup(128u, 8u, false, 256u, 1024u, 32768u);
    std::size_t barriers = 0;
    for (std::size_t cursor = 5; cursor < narrow.size() && (narrow[cursor] >> 16u) != 0u; cursor += narrow[cursor] >> 16u) {
        if ((narrow[cursor] & 0xffffu) == spv::OpControlBarrier) ++barriers;
    }
    require(barriers == 0u, "spanned workgroup limits: a two-wave workgroup on an 8-lane host that does not span its waves got a workgroup barrier for wave LDS ordering");
}

struct WaveLdsBarriers {
    std::size_t subgroupControl = 0;
    std::size_t workgroupControl = 0;
    std::size_t subgroupMemory = 0;
    bool operator==(const WaveLdsBarriers&) const = default;
};

WaveLdsBarriers waveLdsBarriers(std::uint32_t threads, std::uint32_t hostSubgroup, const WaveLdsHost& host) {
    const auto words = emitWaveWorkgroup(threads, hostSubgroup, false, 256u, 1024u, 32768u, host);
    std::unordered_map<std::uint32_t, std::uint32_t> constants;
    WaveLdsBarriers result;
    for (std::size_t cursor = 5; cursor < words.size() && (words[cursor] >> 16u) != 0u; cursor += words[cursor] >> 16u) {
        const auto opcode = words[cursor] & 0xffffu;
        if (opcode == spv::OpConstant) constants[words[cursor + 2u]] = words[cursor + 3u];
        if (opcode == spv::OpControlBarrier && constants.at(words[cursor + 1u]) == spv::ScopeSubgroup) ++result.subgroupControl;
        if (opcode == spv::OpControlBarrier && constants.at(words[cursor + 1u]) == spv::ScopeWorkgroup) ++result.workgroupControl;
        if (opcode == spv::OpMemoryBarrier && constants.at(words[cursor + 1u]) == spv::ScopeSubgroup) ++result.subgroupMemory;
    }
    return result;
}

void requireWaveLdsOrderOnWideHosts() {
    constexpr WaveLdsBarriers none{};
    constexpr WaveLdsBarriers subgroupControl{1u, 0u, 0u};
    constexpr WaveLdsBarriers workgroupControl{0u, 1u, 0u};
    constexpr WaveLdsBarriers subgroupMemory{0u, 0u, 1u};
    require(waveLdsBarriers(128u, 64u, {}) == subgroupControl, "wave LDS order: a two-wave Wave64 workgroup on a 64-lane host has no subgroup barrier");
    require(waveLdsBarriers(128u, 64u, {.memoryBarriers = true}) == subgroupMemory, "wave LDS order: a two-wave Wave64 workgroup on a 64-lane host that orders with memory barriers has no subgroup memory barrier");
    require(waveLdsBarriers(64u, 64u, {.waveSize = 32u}) == subgroupMemory, "wave LDS order: two Wave32 waves in one 64-lane host subgroup are not ordered by a memory barrier alone");
    require(waveLdsBarriers(256u, 128u, {}) == subgroupMemory, "wave LDS order: two Wave64 waves in one 128-lane host subgroup are not ordered by a memory barrier alone");
    require(waveLdsBarriers(64u, 64u, {}) == workgroupControl, "wave LDS order: a one-wave Wave64 workgroup on a 64-lane host lost its workgroup barrier");
    require(waveLdsBarriers(64u, 32u, {.waveSize = 32u}) == subgroupControl, "wave LDS order: a two-wave Wave32 workgroup on a 32-lane host lost its subgroup barrier");
    require(waveLdsBarriers(128u, 32u, {.reportedSubgroup = 64u}) == none, "wave LDS order: a Wave64 program kept at one lane per invocation on a 32-lane host got a barrier that covers half its wave");
}

void requireOrderedWriteExchange() {
    constexpr std::array<std::uint32_t, 3> wrxchgB32{0xd8b80100u, 0x0a070602u, 0xbf810000u};
    constexpr std::array<std::uint32_t, 3> wrxchgSt64B32{0xd8bc0100u, 0x0a070602u, 0xbf810000u};
    constexpr std::array<std::uint32_t, 3> wrxchgB64{0xd9b80100u, 0x0a080602u, 0xbf810000u};
    const std::array<std::string_view, 1> extensions{"SPV_KHR_storage_buffer_storage_class"};
    const std::array<std::uint32_t, 5> capabilities{spv::CapabilityShader, spv::CapabilityGroupNonUniform, spv::CapabilityGroupNonUniformBallot, spv::CapabilityGroupNonUniformShuffle, spv::CapabilityGroupNonUniformVote};
    const auto compile = [&](std::span<const std::uint32_t> code, std::uint32_t threads, std::uint32_t waveSize, std::uint32_t hostSubgroup, bool memoryBarriers) {
        RecompileRequest request{};
        request.shader = {ShaderStage::Compute, 0x20000u, code, 0, {}};
        request.context.waveSize = waveSize;
        request.context.compute = ShaderComputeStageInfo{{threads, 1u, 1u}, 256u, {false, false, false}, false, 1u};
        request.target.vulkanVersion = 0x00403000u;
        request.target.spirvVersion = 0x00010600u;
        request.target.subgroupSize = hostSubgroup;
        request.target.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
        request.target.supportedCapabilities = capabilities;
        request.target.supportedExtensions = extensions;
        request.target.waveLdsMemoryBarriers = memoryBarriers;
        request.target.maxWorkgroupSize = {1024u, 1024u, 64u};
        request.target.maxWorkgroupInvocations = 1024u;
        request.target.maxWorkgroupSharedMemoryBytes = 49152u;
        request.layout = {0, 0, 0, 128};
        request.useCache = false;
        const auto result = Recompile(request);
        require(!result.spirv.empty(), "ds_wrxchg2 shader did not recompile");
        const auto words = result.spirv.Copy();
        std::unordered_map<std::uint32_t, std::uint32_t> constants;
        std::size_t subgroupControl = 0;
        std::size_t workgroupControl = 0;
        std::size_t ballots = 0;
        std::size_t shuffles = 0;
        std::size_t exchanges = 0;
        for (std::size_t cursor = 5; cursor < words.size() && (words[cursor] >> 16u) != 0u; cursor += words[cursor] >> 16u) {
            const auto opcode = words[cursor] & 0xffffu;
            if (opcode == spv::OpConstant) constants[words[cursor + 2u]] = words[cursor + 3u];
            if (opcode == spv::OpControlBarrier) {
                const auto scope = constants.at(words[cursor + 1u]);
                if (scope == spv::ScopeSubgroup) ++subgroupControl;
                if (scope == spv::ScopeWorkgroup) ++workgroupControl;
            }
            if (opcode == spv::OpGroupNonUniformBallot) ++ballots;
            if (opcode == spv::OpGroupNonUniformShuffle) ++shuffles;
            if (opcode == spv::OpAtomicExchange) ++exchanges;
        }
        return std::array<std::size_t, 5>{subgroupControl, workgroupControl, ballots, shuffles, exchanges};
    };
    const auto singleWave = compile(wrxchgB32, 32u, 32u, 32u, false);
    require(singleWave[1] >= 1u && singleWave[3] == 0u, "ds_wrxchg2: single-wave workgroup must use workgroup control barrier without shuffle serialization");
    const auto twoWaves = compile(wrxchgB32, 64u, 32u, 32u, false);
    require(twoWaves[0] >= 1u && twoWaves[3] == 0u, "ds_wrxchg2: two-wave workgroup with subgroup control barriers must use subgroup barrier without shuffle serialization");
    for (const auto& [name, code, expectedWg] : std::array<std::tuple<const char*, std::span<const std::uint32_t>, std::size_t>, 3>{{{"b32", wrxchgB32, 0u}, {"st64-b32", wrxchgSt64B32, 0u}, {"b64", wrxchgB64, 1u}}}) {
        const auto fmt = [](const std::array<std::size_t, 5>& c) {
            return " (sg=" + std::to_string(c[0]) + " wg=" + std::to_string(c[1]) + " ballot=" + std::to_string(c[2]) + " shuffle=" + std::to_string(c[3]) + " xchg=" + std::to_string(c[4]) + ")";
        };
        const auto memBar = compile(code, 64u, 32u, 32u, true);
        require(memBar[0] == 0u && memBar[1] == expectedWg && memBar[2] >= 1u && memBar[3] >= 2u, std::string("ds_wrxchg2 ") + name + ": waveLdsMemoryBarriers path must serialize phases without control barriers" + fmt(memBar));
        const auto wide = compile(code, 64u, 32u, 64u, false);
        require(wide[0] == 0u && wide[1] == expectedWg && wide[2] >= 1u && wide[3] >= 2u, std::string("ds_wrxchg2 ") + name + ": wave32 on 64-lane host must serialize phases without control barriers" + fmt(wide));
        const auto twoLane = compile(code, 128u, 64u, 32u, true);
        require(twoLane[0] == 0u && twoLane[1] == expectedWg && twoLane[2] >= 1u && twoLane[3] >= 4u, std::string("ds_wrxchg2 ") + name + ": two-lane wave64 with waveLdsMemoryBarriers must serialize phases without control barriers" + fmt(twoLane));
    }
    const auto narrow = compile(wrxchgB32, 64u, 32u, 8u, false);
    require(narrow[0] == 0u && narrow[1] == 0u && narrow[3] == 0u, "ds_wrxchg2: narrow non-spanned multi-wave workgroup must not emit control barriers or subgroup shuffle");
}

void requireVertexClassesInModuleKey() {
    CompiledShaderArtifact artifact{};
    artifact.variantId = 0x7665727465780001ull;
    const auto first = PipelineSpecialization::VertexBase;
    const std::array<std::uint32_t, 2> floatClasses{0u, 0u};
    const std::array<std::uint32_t, 2> sintClasses{1u, 0u};
    const std::array<std::uint32_t, 2> uintClasses{2u, 0u};
    const std::array<PipelineSpecializationConstant, 2> floatConstants{{{first + 4u, 0x3f800000u}, {first + 5u, 0u}}};
    const std::array<PipelineSpecializationConstant, 2> sintConstants{{{first + 4u, 1u}, {first + 5u, 1u}}};
    const std::array<PipelineSpecializationConstant, 2> uintConstants{{{first + 4u, 1u}, {first + 5u, 2u}}};
    const auto sint = SpecializedModuleKey(artifact, sintClasses, sintConstants);
    require(sint == SpecializedModuleKey(artifact, sintClasses, sintConstants), "specialized module key: the same vertex classes gave two keys");
    require(sint != SpecializedModuleKey(artifact, uintClasses, uintConstants), "specialized module key: signed and unsigned vertex classes share a key when the module declares no vertex kind constant");
    require(sint != SpecializedModuleKey(artifact, floatClasses, floatConstants), "specialized module key: signed and float vertex classes share a key when the module declares no vertex kind constant");
}

void requireRegionSourceFromEarlierRegion() {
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
    const auto constantU32 = [&](std::uint32_t word) {
        auto& value = program.CreateValue(IrOpcode::Void, IrType::U32);
        value.SetImmediateU32(word);
        return &value;
    };
    const auto constantBool = [&](bool flag) {
        auto& value = program.CreateValue(IrOpcode::Void, IrType::Bool);
        value.SetImmediateBool(flag);
        return &value;
    };
    const auto emit = [&](IrOpcode opcode, IrType type, std::initializer_list<IrValue*> arguments) {
        auto& value = program.CreateValue(opcode, type);
        for (auto* argument : arguments) value.AddArgument(argument);
        block.AppendInstruction(&value);
        return &value;
    };
    MemoryInfo lds;
    lds.kind = ResourceKind::Lds;
    program.Resources().memoryInfo.push_back(lds);
    auto* zero = constantU32(0u);
    auto* nan = constantU32(0x7fc12345u);
    auto* lane = emit(IrOpcode::LaneId, IrType::U32, {});
    const auto isNan = [&](IrValue* value) {
        auto* magnitude = emit(IrOpcode::BitwiseAnd32, IrType::U32, {value, constantU32(0x7fffffffu)});
        return emit(IrOpcode::UGreaterThan32, IrType::Bool, {magnitude, constantU32(0x7f800000u)});
    };
    const auto select = [&](IrValue* condition) { return emit(IrOpcode::SelectU32, IrType::U32, {condition, nan, zero}); };
    auto* a = select(isNan(lane));
    auto* b = select(isNan(a));
    auto* magB = emit(IrOpcode::BitwiseAnd32, IrType::U32, {b, constantU32(0x7fffffffu)});
    emit(IrOpcode::ControlNop, IrType::Void, {});
    auto* c = select(emit(IrOpcode::UGreaterThan32, IrType::Bool, {magB, constantU32(0x7f800000u)}));
    auto* d = select(isNan(c));
    emit(IrOpcode::WriteSharedU32, IrType::Void, {zero, d, constantBool(true)});
    ShaderComputeInputInfo compute;
    compute.threadsNum[0] = 32;
    compute.threadsNum[1] = 1;
    compute.threadsNum[2] = 1;
    compute.hostSubgroupSize = 32;
    compute.waveSize = 32;
    compute.ldsSizeDwords = 1;
    ShaderStageInputInfo inputs;
    inputs.compute = &compute;
    CompiledBindingLayout bindings;
    bindings.layout = program.Metadata().bindings;
    SpirvTargetOptions target{};
    target.vulkanVersion = 0x00403000u;
    target.spirvVersion = 0x00010600u;
    target.subgroupSize = 32;
    const auto words = SpirvEmitter().Emit(program, inputs, bindings, target);
    std::unordered_set<std::uint32_t> defined;
    for (std::size_t cursor = 5; cursor < words.size(); cursor += words[cursor] >> 16u) {
        const auto opcode = static_cast<spv::Op>(words[cursor] & 0xffffu);
        bool hasResult = false;
        bool hasType = false;
        spv::HasResultAndType(opcode, &hasResult, &hasType);
        if (hasResult) defined.insert(words[cursor + (hasType ? 2u : 1u)]);
    }
    for (std::size_t cursor = 5; cursor < words.size(); cursor += words[cursor] >> 16u) {
        const auto count = words[cursor] >> 16u;
        const auto opcode = static_cast<spv::Op>(words[cursor] & 0xffffu);
        if (opcode == spv::OpBitwiseAnd || opcode == spv::OpUGreaterThan || opcode == spv::OpSelect || opcode == spv::OpBitcast) {
            for (std::size_t op = 3u; op < count; ++op) {
                require(defined.contains(words[cursor + op]), "a NaN region source from an earlier region referenced an undefined SPIR-V id");
            }
        }
    }
#if ANYPS5_ENABLE_SPIRV_TOOLS
    std::string diagnostics;
    spvtools::SpirvTools validator(SPV_ENV_VULKAN_1_3);
    validator.SetMessageConsumer([&](spv_message_level_t, const char*, const spv_position_t&, const char* message) {
        if (message != nullptr) diagnostics += std::string(message) + '\n';
    });
    require(validator.Validate(words.data(), words.size()), "cross-region NaN source module failed SPIR-V validation:\n" + diagnostics);
#endif
}

}

int main() {
    try {
        requireUniformSampleSelection(SampleSelection::Plain);
        requireUniformSampleSelection(SampleSelection::Entry);
        requireUniformSampleSelection(SampleSelection::Arithmetic);
        requireUniformSampleSelection(SampleSelection::Arithmetic, true);
        requireUniformSampleSelection(SampleSelection::EntryLoop);
        requireUniformSampleSelection(SampleSelection::Loop);
        requireNanPropagateAndRegionBudget();
        requireRegionSourceFromEarlierRegion();
        requireSpannedWorkgroupLimits();
        requireWaveLdsOrderOnWideHosts();
        requireOrderedWriteExchange();
        requireVertexClassesInModuleKey();
        requirePixelLdsBufferDeclaresVariablesFirst();
        constexpr std::array<std::uint32_t, 2> zeroOffsetBranch{0xbf840000u, 0xbf810000u};
        requireDistinctTargets("s_cbranch_scc0 to the next instruction", zeroOffsetBranch);
        constexpr std::array<std::uint32_t, 4> unalignedStore{0x7e020281u, 0xe0700000u, 0x80020100u, 0xbf810000u};
        requireDistinctTargets("store through a descriptor with an unaligned base", unalignedStore);
#if ANYPS5_ENABLE_SPIRV_TOOLS
        requireCrossRegionNan(false);
        requireCrossRegionNan(true);
        requireCrossRegionNan(false, true);
        requireCrossRegionNan(false, true, true);
        requireCrossRegionNan(false, true, false, EntryFact::Saturate);
        requireCrossRegionNan(false, true, false, EntryFact::Alias);
        requireCrossRegionNan(false, true, false, EntryFact::Product);
#endif
    } catch (const std::exception& error) {
        std::fprintf(stderr, "SpirvBranchTargets: %s\n", error.what());
        return 1;
    }
    std::puts("SpirvBranchTargets: branch targets and uniform sample selections preserve structure");
    return 0;
}
