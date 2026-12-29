#include "BdaAbi.hpp"
#include "IntermediateRepresentation/IrProgram.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "Optimization/SrtWalker.hpp"
#include "Optimization/SrtWalker/SrtDescriptorEvaluation.hpp"
#include "Optimization/SrtWalker/SrtEvaluator.hpp"
#include "Optimization/SrtWalker/SrtTape.hpp"
#include "Recompiler.hpp"

#include <spirv/unified1/spirv.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace ShaderRecompiler;

namespace {

constexpr std::uint32_t IndexDword = 20;
constexpr std::uint32_t CountDword = 21;
constexpr std::uint32_t Count = 5;
constexpr std::uint32_t OutputDword = 16;
constexpr std::uint32_t SignalingNan = 0x7f800001u;
constexpr std::uint32_t QuietedNan = 0x7fc00001u;
constexpr std::uint32_t DefaultNan = 0xffc00000u;
constexpr std::uint32_t One = 0x3f800000u;
constexpr std::uint32_t QuietThreeOperands = 1u | (3u << 1u);
constexpr std::uint32_t QuietTwoOperands = 1u | (2u << 1u);

const std::vector<std::uint32_t> LeavesWhenIndexReachesCount{
    0xf4080600u, 0xfa000040u,
    0xf4040400u, 0xfa000050u,
    0xbf8cc07fu,
    0xbf091110u,
    0xbf850008u,
    0xf4080200u, 0xfa000000u,
    0xbf8cc07fu,
    0xe0302000u, 0x80020100u,
    0xbf8c3f70u,
    0xe0700000u, 0x80060100u,
    0xbf810000u};
constexpr const char* InvalidBuffer = "indexed shader buffer addressing is not implemented for this descriptor";

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

struct Operation {
    const char* name;
    IrOpcode opcode;
    std::vector<std::uint32_t> arguments;
    std::uint32_t expected;
};

bool ReadDirect(void*, std::uint64_t address, std::uint32_t* value) {
    std::memcpy(value, reinterpret_cast<const void*>(address), sizeof(*value));
    return true;
}

void FillPlan(IrResourcePlan& plan, const Operation& operation) {
    plan.valueStorage.Reserve(16);
    plan.denseValueIds = true;
    plan.srtPlanComplete = true;
    const auto emit = [&](IrOpcode opcode, IrType type) { return plan.valueStorage.Create(opcode, type, static_cast<std::uint32_t>(plan.valueStorage.Size())); };
    const auto word = [&](std::uint32_t bits) {
        auto* value = emit(IrOpcode::Void, IrType::U32);
        value->SetImmediateU32(bits);
        return value;
    };
    IrValue* result = nullptr;
    if (operation.opcode == IrOpcode::CompositeExtractU32x4) {
        auto* packed = emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4);
        for (std::size_t index = 0; index < 4u; ++index) packed->AddArgument(word(operation.arguments[index]));
        result = emit(operation.opcode, IrType::U32);
        result->AddArgument(packed);
        result->AddArgument(word(operation.arguments[4]));
    } else {
        result = emit(operation.opcode, IrType::U32);
        for (const auto argument : operation.arguments) result->AddArgument(word(argument));
    }
    plan.descriptorSources.resize(1);
    plan.descriptorSources[0].dwordCount = 1u;
    plan.descriptorSources[0].dwords[0] = result;
    plan.materializationSources = {0u};
}

void OneOperandCanDecide() {
    struct Comparison {
        const char* name;
        IrOpcode opcode;
        std::uint32_t known;
        bool knownFirst;
        bool decided;
        std::uint32_t expected;
    };
    const std::vector<Comparison> comparisons{
        {"ULessThan32", IrOpcode::ULessThan32, 0xffffffffu, true, true, 0u},
        {"ULessThan32", IrOpcode::ULessThan32, 0u, false, true, 0u},
        {"ULessThan32", IrOpcode::ULessThan32, 0u, true, false, 0u},
        {"ULessThan32", IrOpcode::ULessThan32, 0xffffffffu, false, false, 0u},
        {"UGreaterThan32", IrOpcode::UGreaterThan32, 0u, true, true, 0u},
        {"UGreaterThan32", IrOpcode::UGreaterThan32, 0xffffffffu, false, true, 0u},
        {"UGreaterThan32", IrOpcode::UGreaterThan32, 0xffffffffu, true, false, 0u},
        {"UGreaterThan32", IrOpcode::UGreaterThan32, 0u, false, false, 0u},
        {"LogicalAnd", IrOpcode::LogicalAnd, 0u, true, true, 0u},
        {"LogicalAnd", IrOpcode::LogicalAnd, 0u, false, true, 0u},
        {"LogicalAnd", IrOpcode::LogicalAnd, 1u, true, false, 0u},
        {"LogicalOr", IrOpcode::LogicalOr, 1u, true, true, 1u},
        {"LogicalOr", IrOpcode::LogicalOr, 1u, false, true, 1u},
        {"LogicalOr", IrOpcode::LogicalOr, 0u, false, false, 0u},
        {"UGreaterThanEqual32", IrOpcode::UGreaterThanEqual32, 0u, false, false, 0u},
    };
    for (const auto& comparison : comparisons) {
        const auto name = std::string(comparison.name) + " of " + std::to_string(comparison.known) + (comparison.knownFirst ? " and an unknown value" : " after an unknown value");
        IrResourcePlan plan;
        plan.valueStorage.Reserve(16);
        plan.denseValueIds = true;
        plan.srtPlanComplete = true;
        const auto emit = [&](IrOpcode opcode) { return plan.valueStorage.Create(opcode, IrType::U32, static_cast<std::uint32_t>(plan.valueStorage.Size())); };
        auto* known = emit(IrOpcode::Void);
        known->SetImmediateU32(comparison.known);
        auto* unknown = emit(IrOpcode::FPSqrt);
        unknown->AddArgument(known);
        auto* result = emit(comparison.opcode);
        result->AddArgument(comparison.knownFirst ? known : unknown);
        result->AddArgument(comparison.knownFirst ? unknown : known);
        plan.descriptorSources.resize(1);
        plan.descriptorSources[0].dwordCount = 1u;
        plan.descriptorSources[0].dwords[0] = result;
        plan.materializationSources = {0u};
        const auto* tape = Detail::SrtTape::For(plan);
        Require(tape != nullptr, name + ": the plan has no tape");
        std::vector<DescriptorValue> results;
        std::vector<std::uint32_t> flat;
        std::vector<std::uint8_t> active;
        Require(tape->Run(plan, SrtRuntime{}, results, flat, active) == comparison.decided, name + ": the compiled walk did not decide as expected");
        Require(!comparison.decided || results.at(0).dwords[0] == comparison.expected, name + ": the compiled walk returned a wrong value");
        results.clear();
        Require(tape->RunFlat(plan, {}, 0, true, results, flat, active) == comparison.decided, name + ": the flat walk did not decide as the compiled walk does");
        Require(!comparison.decided || results.at(0).dwords[0] == comparison.expected, name + ": the flat walk returned a wrong value");
    }
}

void TapeKnowsEveryOperation() {
    const std::vector<Operation> operations{
        {"UGreaterThanEqual32", IrOpcode::UGreaterThanEqual32, {5u, 5u}, 1u},
        {"UGreaterThanEqual32", IrOpcode::UGreaterThanEqual32, {4u, 5u}, 0u},
        {"UGreaterThanEqual32", IrOpcode::UGreaterThanEqual32, {0x80000000u, 1u}, 1u},
        {"SMax32", IrOpcode::SMax32, {4u, 8u}, 8u},
        {"SMax32", IrOpcode::SMax32, {0xffffffffu, 1u}, 1u},
        {"SMax32", IrOpcode::SMax32, {0x80000000u, 0xffffffffu}, 0xffffffffu},
        {"UMax32", IrOpcode::UMax32, {4u, 8u}, 8u},
        {"UMax32", IrOpcode::UMax32, {0xffffffffu, 1u}, 0xffffffffu},
        {"UMax32", IrOpcode::UMax32, {0x7fffffffu, 0x80000000u}, 0x80000000u},
        {"BitCount32", IrOpcode::BitCount32, {0xf00000ffu}, 12u},
        {"BitCount32", IrOpcode::BitCount32, {0u}, 0u},
        {"FindILsb32", IrOpcode::FindILsb32, {0x80000100u}, 8u},
        {"FindILsb32", IrOpcode::FindILsb32, {0u}, 0xffffffffu},
        {"FindUMsb32", IrOpcode::FindUMsb32, {0x00000100u}, 8u},
        {"FindUMsb32", IrOpcode::FindUMsb32, {0xffffffffu}, 31u},
        {"FindUMsb32", IrOpcode::FindUMsb32, {0u}, 0xffffffffu},
        {"NanPropagateF32", IrOpcode::NanPropagateF32, {One, QuietTwoOperands, 0u, One, One, One}, One},
        {"NanPropagateF32", IrOpcode::NanPropagateF32, {SignalingNan, QuietTwoOperands, 0u, One, SignalingNan, One}, QuietedNan},
        {"NanPropagateF32", IrOpcode::NanPropagateF32, {SignalingNan, QuietThreeOperands, 1u, One, One, SignalingNan}, DefaultNan},
        {"BitFieldUExtract", IrOpcode::BitFieldUExtract, {0xabcd1234u, 8u, 12u}, 0xd12u},
        {"BitFieldUExtract", IrOpcode::BitFieldUExtract, {0xabcd1234u, 0u, 32u}, 0xabcd1234u},
        {"BitFieldUExtract", IrOpcode::BitFieldUExtract, {0xabcd1234u, 32u, 0u}, 0u},
        {"BitFieldSExtract", IrOpcode::BitFieldSExtract, {0x00000f00u, 8u, 4u}, 0xffffffffu},
        {"BitFieldInsert", IrOpcode::BitFieldInsert, {0xffffffffu, 0x5u, 4u, 4u}, 0xffffff5fu},
        {"BitwiseXor32", IrOpcode::BitwiseXor32, {0xf0f0f0f0u, 0xffffffffu}, 0x0f0f0f0fu},
        {"BitwiseNot32", IrOpcode::BitwiseNot32, {0xf0f0f0f0u}, 0x0f0f0f0fu},
        {"ShiftRightArithmetic32", IrOpcode::ShiftRightArithmetic32, {0x80000000u, 4u}, 0xf8000000u},
        {"ULessThan32", IrOpcode::ULessThan32, {4u, 5u}, 1u},
        {"ULessThan32", IrOpcode::ULessThan32, {5u, 5u}, 0u},
        {"UGreaterThan32", IrOpcode::UGreaterThan32, {5u, 4u}, 1u},
        {"UGreaterThan32", IrOpcode::UGreaterThan32, {5u, 5u}, 0u},
        {"CompositeExtractU32x4", IrOpcode::CompositeExtractU32x4, {10u, 11u, 12u, 13u, 2u}, 12u},
    };
    for (const auto& operation : operations) {
        IrResourcePlan plan;
        FillPlan(plan, operation);
        auto* result = plan.descriptorSources[0].dwords[0];
        Require(SrtWalker().ValidateRuntimeValue(plan, result), std::string(operation.name) + ": the runtime validator refused the operation");
        Require(Detail::Evaluator::MayEvaluate(plan, result), std::string(operation.name) + ": MayEvaluate refused the operation");
        const auto* tape = Detail::SrtTape::For(plan);
        Require(tape != nullptr, std::string(operation.name) + ": the plan has no tape");
        const SrtRuntime runtime{};
        std::vector<DescriptorValue> results;
        std::vector<std::uint32_t> flat;
        std::vector<std::uint8_t> active;
        const std::vector<std::uint32_t> sources{0u};
        Require(Detail::EvaluateRuntimeSourcesImpl(plan, sources, runtime, results, flat, true, {}, active), std::string(operation.name) + ": the Evaluator refused the operation");
        Require(results.at(0).dwords[0] == operation.expected, std::string(operation.name) + ": the Evaluator returned " + std::to_string(results.at(0).dwords[0]));
        results.clear();
        Require(tape->Run(plan, runtime, results, flat, active), std::string(operation.name) + ": the compiled walk refused the operation");
        Require(results.at(0).dwords[0] == operation.expected, std::string(operation.name) + ": the compiled walk returned " + std::to_string(results.at(0).dwords[0]));
        results.clear();
        Require(tape->RunFlat(plan, {}, 0, true, results, flat, active), std::string(operation.name) + ": the flat walk refused the operation");
        Require(results.at(0).dwords[0] == operation.expected, std::string(operation.name) + ": the flat walk returned " + std::to_string(results.at(0).dwords[0]));
    }
}

void ScalarBufferReadAlignsOffsetAndImmediate() {
    static constexpr std::array<std::uint32_t, 4> data{10u, 11u, 12u, 13u};
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data.data()));
    IrResourcePlan plan;
    plan.valueStorage.Reserve(16);
    plan.denseValueIds = true;
    plan.srtPlanComplete = true;
    plan.memoryInfo.resize(1);
    plan.memoryInfo[0].kind = ResourceKind::ScalarBuffer;
    plan.memoryInfo[0].offset = 1u;
    const auto emit = [&](IrOpcode opcode, IrType type, std::vector<IrValue*> arguments) {
        auto* value = plan.valueStorage.Create(opcode, type, static_cast<std::uint32_t>(plan.valueStorage.Size()));
        for (auto* argument : arguments) value->AddArgument(argument);
        return value;
    };
    const auto word = [&](std::uint32_t bits) {
        auto* value = emit(IrOpcode::Void, IrType::U32, {});
        value->SetImmediateU32(bits);
        return value;
    };
    auto* handle = emit(IrOpcode::GetBufferResource, IrType::U32x4, {word(static_cast<std::uint32_t>(address)), word(static_cast<std::uint32_t>(address >> 32u)), word(sizeof(data)), word(0x31016facu)});
    auto* read = emit(IrOpcode::ReadConstBuffer, IrType::U32, {handle, word(3u)});
    read->SetFlags(MemoryFlags{0u, 0u});
    plan.descriptorSources.resize(1);
    plan.descriptorSources[0].dwordCount = 1u;
    plan.descriptorSources[0].dwords[0] = read;
    plan.materializationSources = {0u};
    SrtRuntime runtime{};
    runtime.readMemory = &ReadDirect;
    std::vector<DescriptorValue> results;
    std::vector<std::uint32_t> flat;
    std::vector<std::uint8_t> active;
    const std::vector<std::uint32_t> sources{0u};
    Require(Detail::EvaluateRuntimeSourcesImpl(plan, sources, runtime, results, flat, true, {}, active), "the Evaluator refused the scalar buffer read");
    Require(results.at(0).dwords[0] == data[0], "the Evaluator read " + std::to_string(results.at(0).dwords[0]));
    const auto* tape = Detail::SrtTape::For(plan);
    Require(tape != nullptr, "the scalar buffer read has no tape");
    results.clear();
    Require(tape->Run(plan, runtime, results, flat, active), "the compiled walk refused the scalar buffer read");
    Require(results.at(0).dwords[0] == data[0], "the compiled walk read " + std::to_string(results.at(0).dwords[0]));
}

std::string BuildError(std::uint32_t index) {
    static constexpr std::array<std::uint32_t, 5> capabilities{29u, spv::CapabilityInt64, spv::CapabilityPhysicalStorageBufferAddresses, spv::CapabilityStorageBuffer8BitAccess, spv::CapabilityStorageImageWriteWithoutFormat};
    static constexpr std::array<std::string_view, 2> extensions{"SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage"};
    std::array<std::uint32_t, 4> output{};
    const auto outputAddress = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(output.data()));
    alignas(16) std::array<std::uint32_t, 36> srt{0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu};
    srt[OutputDword] = static_cast<std::uint32_t>(outputAddress);
    srt[OutputDword + 1u] = static_cast<std::uint32_t>((outputAddress >> 32u) & 0xffffu);
    srt[OutputDword + 2u] = static_cast<std::uint32_t>(sizeof(output));
    srt[OutputDword + 3u] = 0xfacu;
    srt[IndexDword] = index;
    srt[CountDword] = Count;
    const auto srtAddress = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(srt.data()));
    const std::array<std::uint32_t, 2> userData{static_cast<std::uint32_t>(srtAddress), static_cast<std::uint32_t>(srtAddress >> 32u)};
    RecompileRequest request{};
    request.shader = {ShaderStage::Compute, 0x24000u, LeavesWhenIndexReachesCount, 0, {}};
    request.context.waveSize = 32;
    request.context.userData = userData;
    request.context.compute = ShaderComputeStageInfo{{32u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    request.target.vulkanVersion = 0x00401000u;
    request.target.spirvVersion = 0x00010300u;
    request.target.subgroupSize = 32;
    request.target.supportedCapabilities = capabilities;
    request.target.supportedExtensions = extensions;
    request.target.bdaAbiVersion = BdaAbi::Version;
    request.target.fragmentShaderBarycentricEnabled = false;
    request.layout.pushConstantSizeBytes = 128;
    request.useCache = false;
    SrtRuntime runtime{userData};
    runtime.readSpecializationMemory = &ReadDirect;
    const auto handle = PrepareShader(request);
    try {
        const auto capture = CaptureResources(request, runtime, *handle);
        Require(!MaterializeShader(request, *capture, *handle)->spirv.empty(), "the shader has no module");
    } catch (const std::exception& error) {
        return error.what();
    }
    return {};
}

void SkippedBufferIsNotRead() {
    const auto taken = BuildError(Count - 1u);
    Require(taken.find(InvalidBuffer) != std::string::npos, "the invalid buffer of the path that is taken was accepted: " + taken);
    for (const auto index : {Count, Count + 1u}) {
        const auto skipped = BuildError(index);
        Require(skipped.empty(), "the invalid buffer of the path that is skipped was read: " + skipped);
    }
}

}

int main() {
    try {
        SkippedBufferIsNotRead();
        OneOperandCanDecide();
        TapeKnowsEveryOperation();
        ScalarBufferReadAlignsOffsetAndImmediate();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%.400s\n", error.what());
        return 1;
    }
    std::puts("the compiled SRT walk evaluates what the Evaluator evaluates, and skips the buffer of a branch that is not taken");
    return 0;
}
