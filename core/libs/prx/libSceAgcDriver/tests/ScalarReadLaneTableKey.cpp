#include "IntermediateRepresentation/IrProgram.hpp"
#include "IntermediateRepresentation/IrBuilder.hpp"
#include "Optimization/ResourceTracker.hpp"
#include "Optimization/SrtWalker.hpp"
#include "Optimization/SrtWalker/SrtDiagnostics.hpp"
#include "Optimization/SrtWalker/SrtInstructionPredicates.hpp"

#include <array>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <string_view>

using namespace ShaderRecompiler;

namespace {

[[noreturn]] void Fail(const char* message) {
    throw std::runtime_error(message);
}

IrValue& Emit(IrProgram& program, IrBlock& block, IrOpcode opcode, IrType type, std::initializer_list<IrValue*> arguments, std::uint64_t flags = 0) {
    auto& value = program.CreateValue(opcode, type, flags);
    for (auto* argument : arguments) value.AddArgument(argument);
    block.AppendInstruction(&value);
    return value;
}

IrValue& ImmU32(IrProgram& program, std::uint32_t word) {
    auto& value = program.CreateValue(IrOpcode::Void, IrType::U32);
    value.SetImmediateU32(word);
    return value;
}

IrValue& ImmBool(IrProgram& program, bool bit) {
    auto& value = program.CreateValue(IrOpcode::Void, IrType::Bool);
    value.SetImmediateBool(bit);
    return value;
}

IrValue& UserData(IrProgram& program, IrBlock& block, std::uint32_t index) {
    auto& reg = program.CreateValue(IrOpcode::Void, IrType::ScalarReg);
    reg.SetRegister({RegisterBank::Scalar, index});
    return Emit(program, block, IrOpcode::GetUserData, IrType::U32, {&reg});
}

IrValue& ScalarLane(IrProgram& program, IrBlock& block) {
    auto& exec = Emit(program, block, IrOpcode::GetExec, IrType::U1, {});
    auto& ballot = Emit(program, block, IrOpcode::Ballot, IrType::U32x4, {&exec});
    auto& word = Emit(program, block, IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballot, &ImmU32(program, 0u)});
    return Emit(program, block, IrOpcode::FindILsb32, IrType::U32, {&word});
}

void CheckSelector() {
    IrProgram program;
    auto& block = program.CreateBlock();
    program.SetEntryBlock(block);
    program.BlockOrder().push_back(&block);
    auto& selector = ScalarLane(program, block);
    if (!Detail::ScalarLaneSelector(&selector)) Fail("scalar lane selector: FindILsb of a ballot word was refused");
    auto& lane = Emit(program, block, IrOpcode::LaneId, IrType::U32, {});
    if (Detail::ScalarLaneSelector(&lane)) Fail("scalar lane selector: LaneId was accepted");
    if (!Detail::StageHasHelperLanes(IrShaderStage::Pixel) || Detail::StageHasHelperLanes(IrShaderStage::Compute) || Detail::StageHasHelperLanes(IrShaderStage::Mesh)) {
        Fail("helper-lane stages: only Pixel must report helpers");
    }
}

void CheckValidate(IrShaderStage stage, bool accept) {
    IrProgram program;
    program.Resources().stage = stage;
    program.Resources().userDataCount = 8u;
    auto& block = program.CreateBlock();
    program.SetEntryBlock(block);
    program.BlockOrder().push_back(&block);
    auto& value = UserData(program, block, 0u);
    auto& read = Emit(program, block, IrOpcode::ReadLane, IrType::U32, {&value, &ScalarLane(program, block)});
    const bool valid = SrtWalker{}.ValidateRuntimeValue(program.Resources(), &read);
    if (valid != accept) {
        Fail((std::string("runtime ReadLane: stage ") + Detail::StageName(stage) + (accept ? " refused a scalar selector" : " accepted a scalar selector")).c_str());
    }
}

void CheckTrack(IrShaderStage stage, bool accept) {
    IrProgram program;
    program.Resources().stage = stage;
    program.Resources().srtPlanComplete = true;
    program.Resources().userDataCount = 8u;
    auto& block = program.CreateBlock();
    program.SetEntryBlock(block);
    program.BlockOrder().push_back(&block);
    auto& heap = Emit(program, block, IrOpcode::GetBufferResource, IrType::BufferResource, {&UserData(program, block, 0u), &UserData(program, block, 1u), &UserData(program, block, 2u), &UserData(program, block, 3u)});
    auto& key = UserData(program, block, 4u);
    auto& scaled = Emit(program, block, IrOpcode::ShiftLeftLogical32, IrType::U32, {&key, &ImmU32(program, 4u)});
    auto& selector = ScalarLane(program, block);
    MemoryInfo scalar{};
    scalar.kind = ResourceKind::ScalarBuffer;
    scalar.dataBits = 32u;
    scalar.dataDwords = 1u;
    std::array<IrValue*, 4> dwords{};
    for (std::uint32_t dword = 0; dword < 4u; ++dword) {
        scalar.offset = dword * 4u;
        const auto memoryIndex = static_cast<std::uint32_t>(program.Resources().memoryInfo.size());
        program.Resources().memoryInfo.push_back(scalar);
        auto& offset = Emit(program, block, IrOpcode::IAdd32, IrType::U32, {&scaled, &ImmU32(program, dword * 4u)});
        MemoryFlags flags{memoryIndex, 0u};
        std::uint64_t bits = 0;
        std::memcpy(&bits, &flags, sizeof(flags));
        auto& load = Emit(program, block, IrOpcode::ReadConstBuffer, IrType::U32, {&heap, &offset}, bits);
        dwords[dword] = &Emit(program, block, IrOpcode::ReadLane, IrType::U32, {&load, &selector});
    }
    auto& sampler = Emit(program, block, IrOpcode::GetSamplerResource, IrType::SamplerResource, {dwords[0], dwords[1], dwords[2], dwords[3]});
    auto& image = Emit(program, block, IrOpcode::GetImageResource, IrType::ImageResource, {&ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u)});
    auto& address = Emit(program, block, IrOpcode::MakeImageAddress, IrType::ImageAddress, {&ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u)});
    MemoryInfo imageMemory{};
    imageMemory.kind = ResourceKind::Image;
    imageMemory.imageDimension = RdnaImageDimension::Dim2D;
    imageMemory.imageAddressComponents = 2u;
    imageMemory.dmask = 0xfu;
    imageMemory.dataDwords = 4u;
    imageMemory.componentCount = 4u;
    const auto imageIndex = static_cast<std::uint32_t>(program.Resources().memoryInfo.size());
    program.Resources().memoryInfo.push_back(imageMemory);
    MemoryFlags imageFlags{imageIndex, 0u};
    std::uint64_t imageBits = 0;
    std::memcpy(&imageBits, &imageFlags, sizeof(imageFlags));
    Emit(program, block, IrOpcode::ImageSampleRaw, IrType::U32x4, {&image, &sampler, &address, &ImmBool(program, true)}, imageBits);
    try {
        ResourceTracker{}.Track(program);
        if (!accept) Fail((std::string("track ReadLane sampler: stage ") + Detail::StageName(stage) + " accepted a helper-lane ReadLane").c_str());
        if (program.Info().samplers.empty()) Fail("track ReadLane sampler: no sampler was recorded");
    } catch (const std::exception& error) {
        if (accept) Fail((std::string("track ReadLane sampler: stage ") + Detail::StageName(stage) + " refused: " + error.what()).c_str());
        if (std::string_view(error.what()).find("GetSamplerResource dword 0 is not a valid runtime value") == std::string_view::npos) {
            Fail((std::string("track ReadLane sampler: stage ") + Detail::StageName(stage) + " failed with the wrong reason: " + error.what()).c_str());
        }
    }
}

void CheckOffsetKey(IrShaderStage stage) {
    IrProgram program;
    program.Resources().stage = stage;
    program.Resources().srtPlanComplete = true;
    program.Resources().userDataCount = 8u;
    auto& block = program.CreateBlock();
    program.SetEntryBlock(block);
    program.BlockOrder().push_back(&block);
    auto& heap = Emit(program, block, IrOpcode::GetBufferResource, IrType::BufferResource, {&UserData(program, block, 0u), &UserData(program, block, 1u), &UserData(program, block, 2u), &UserData(program, block, 3u)});
    auto& key = Emit(program, block, IrOpcode::LaneId, IrType::U32, {});
    auto& scaled = Emit(program, block, IrOpcode::ShiftLeftLogical32, IrType::U32, {&key, &ImmU32(program, 4u)});
    auto& selector = ScalarLane(program, block);
    MemoryInfo scalar{};
    scalar.kind = ResourceKind::ScalarBuffer;
    scalar.dataBits = 32u;
    scalar.dataDwords = 1u;
    std::array<IrValue*, 4> dwords{};
    scalar.offset = 0u;
    for (std::uint32_t dword = 0; dword < 4u; ++dword) {
        const auto memoryIndex = static_cast<std::uint32_t>(program.Resources().memoryInfo.size());
        program.Resources().memoryInfo.push_back(scalar);
        auto& offset = Emit(program, block, IrOpcode::ReadLane, IrType::U32, {&Emit(program, block, IrOpcode::IAdd32, IrType::U32, {&scaled, &ImmU32(program, dword * 4u)}), &selector});
        MemoryFlags flags{memoryIndex, 0u};
        std::uint64_t bits = 0;
        std::memcpy(&bits, &flags, sizeof(flags));
        dwords[dword] = &Emit(program, block, IrOpcode::ReadConstBuffer, IrType::U32, {&heap, &offset}, bits);
    }
    auto& sampler = Emit(program, block, IrOpcode::GetSamplerResource, IrType::SamplerResource, {dwords[0], dwords[1], dwords[2], dwords[3]});
    auto& image = Emit(program, block, IrOpcode::GetImageResource, IrType::ImageResource, {&ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u)});
    auto& address = Emit(program, block, IrOpcode::MakeImageAddress, IrType::ImageAddress, {&ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u), &ImmU32(program, 0u)});
    MemoryInfo imageMemory{};
    imageMemory.kind = ResourceKind::Image;
    imageMemory.imageDimension = RdnaImageDimension::Dim2D;
    imageMemory.imageAddressComponents = 2u;
    imageMemory.dmask = 0xfu;
    imageMemory.dataDwords = 4u;
    imageMemory.componentCount = 4u;
    const auto imageIndex = static_cast<std::uint32_t>(program.Resources().memoryInfo.size());
    program.Resources().memoryInfo.push_back(imageMemory);
    MemoryFlags imageFlags{imageIndex, 0u};
    std::uint64_t imageBits = 0;
    std::memcpy(&imageBits, &imageFlags, sizeof(imageFlags));
    Emit(program, block, IrOpcode::ImageSampleRaw, IrType::U32x4, {&image, &sampler, &address, &ImmBool(program, true)}, imageBits);
    ResourceTracker{}.Track(program);
    if (program.Info().samplers.empty()) Fail("ReadLane offset key: no sampler was recorded");
    const auto source = program.Info().samplers.front().source;
    if (source >= program.Resources().descriptorSources.size() || !program.Resources().descriptorSources[source].tableColumn.has_value()) {
        Fail("ReadLane offset key: the S# was not planned as a table");
    }
    const auto& column = *program.Resources().descriptorSources[source].tableColumn;
    if (column.stride != 16u || column.dwordCount != 4u) Fail("ReadLane offset key: the column stride or width is wrong");
}

}

int main() {
    try {
        CheckSelector();
        CheckValidate(IrShaderStage::Compute, true);
        CheckValidate(IrShaderStage::Mesh, true);
        CheckValidate(IrShaderStage::Pixel, false);
        CheckTrack(IrShaderStage::Compute, true);
        CheckTrack(IrShaderStage::Mesh, true);
        CheckTrack(IrShaderStage::Pixel, false);
        CheckOffsetKey(IrShaderStage::Compute);
        CheckOffsetKey(IrShaderStage::Mesh);
        std::puts("scalar ReadLane table-key tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
