#include "IntermediateRepresentation/IrProgram.hpp"
#include "IntermediateRepresentation/IrBuilder.hpp"
#include "Optimization/DeadCodeEliminator.hpp"
#include "Optimization/ResourceMaterializer.hpp"
#include "Optimization/ResourceTracker.hpp"
#include "Optimization/SrtWalker.hpp"
#include "Optimization/SrtWalker/SrtEvaluator.hpp"
#include "Optimization/SrtWalker/SrtInstructionPredicates.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace ShaderRecompiler;

namespace {

constexpr std::uint32_t DescriptorDwords = 8u;
constexpr std::uint32_t StrideShift = 5u;
constexpr std::uint32_t KeySlot = 0x40u;
constexpr std::uint32_t SamplerDwords = 4u;
constexpr std::uint32_t SamplerStrideShift = 4u;

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

struct Fixture {
    IrProgram program;
    std::vector<IrBlock*> blocks;
    IrBuilder builder{program};
    std::array<IrValue*, 8> user{};
    IrValue* heap = nullptr;
    IrValue* keys = nullptr;

    explicit Fixture(std::uint32_t count) {
        for (std::uint32_t id = 0; id < count; ++id) {
            auto& block = program.CreateBlock();
            program.BlockOrder().push_back(&block);
            BlockInfo info;
            info.id = id;
            info.terminator.kind = TerminatorKind::Return;
            program.Metadata().blockInfo.push_back(info);
            blocks.push_back(&block);
        }
        program.SetEntryBlock(*blocks[0]);
        program.Resources().stage = IrShaderStage::Compute;
        program.Resources().srtPlanComplete = true;
        program.Resources().userDataCount = 8u;
        builder.SetInsertionPoint(*blocks[0]);
        for (std::uint32_t reg = 0; reg < user.size(); ++reg) user[reg] = &builder.GetUserData(static_cast<ScalarReg>(reg));
        heap = &builder.Emit(IrOpcode::GetBufferResource, IrType::BufferResource, {user[0], user[1], user[2], user[3]});
        keys = &builder.Emit(IrOpcode::GetBufferResource, IrType::BufferResource, {user[4], user[5], user[6], user[7]});
    }

    IrValue& At(std::uint32_t block, IrOpcode opcode, IrType type, std::initializer_list<IrValue*> arguments) {
        builder.SetInsertionPoint(*blocks[block]);
        return builder.Emit(opcode, type, arguments);
    }

    IrValue& Read(std::uint32_t block, IrValue& buffer, IrValue& offset) {
        MemoryInfo memory;
        memory.kind = ResourceKind::ScalarBuffer;
        memory.dataBits = 32u;
        memory.dataDwords = 1u;
        const auto index = static_cast<std::uint32_t>(program.Resources().memoryInfo.size());
        program.Resources().memoryInfo.push_back(memory);
        auto& read = At(block, IrOpcode::ReadConstBuffer, IrType::U32, {&buffer, &offset});
        read.SetFlags(MemoryFlags{index, 0u});
        return read;
    }

    IrValue& Key(std::uint32_t block) {
        return Read(block, *keys, builder.Constant(KeySlot));
    }

    IrValue& Offset(std::uint32_t block, IrValue& base, std::uint32_t dword) {
        return dword == 0u ? base : At(block, IrOpcode::IAdd32, IrType::U32, {&base, &builder.Constant(dword * 4u)});
    }

    IrValue& Phi(std::uint32_t block, std::initializer_list<std::pair<std::uint32_t, IrValue*>> operands) {
        auto& phi = At(block, IrOpcode::Phi, IrType::U32, {});
        for (const auto& [predecessor, value] : operands) phi.AddPhiOperand(blocks[predecessor], value);
        return phi;
    }

    void Branch(std::uint32_t from, std::uint32_t to) {
        blocks[from]->AddBranch(blocks[to]);
        auto& terminator = program.Metadata().blockInfo[from].terminator;
        terminator.kind = TerminatorKind::Branch;
        terminator.trueBlock = to;
    }

    void BranchIf(std::uint32_t from, IrValue& condition, std::uint32_t whenTrue, std::uint32_t whenFalse) {
        blocks[from]->AddBranch(blocks[whenTrue]);
        blocks[from]->AddBranch(blocks[whenFalse]);
        auto& info = program.Metadata().blockInfo[from];
        info.terminator.kind = TerminatorKind::ConditionalBranch;
        info.terminator.trueBlock = whenTrue;
        info.terminator.falseBlock = whenFalse;
        info.condition = &condition;
    }

    IrValue& Condition(std::uint32_t reg) {
        return At(0u, IrOpcode::IEqual32, IrType::Bool, {user[reg], &builder.Constant(0u)});
    }

    void Sample(std::uint32_t block, const std::array<IrValue*, DescriptorDwords>& dwords) {
        auto& image = At(block, IrOpcode::GetImageResource, IrType::ImageResource, {dwords[0], dwords[1], dwords[2], dwords[3], dwords[4], dwords[5], dwords[6], dwords[7]});
        auto& address = program.CreateValue(IrOpcode::MakeImageAddress, IrType::ImageAddress);
        for (std::uint32_t argument = 0; argument < 13u; ++argument) address.AddArgument(&builder.Constant(0u));
        blocks[block]->AppendInstruction(&address);
        MemoryInfo texel;
        texel.kind = ResourceKind::Image;
        texel.imageDimension = RdnaImageDimension::Dim2D;
        texel.imageAddressComponents = 2u;
        texel.dmask = 0xfu;
        texel.dataBits = 32u;
        texel.dataDwords = 4u;
        texel.componentCount = 4u;
        const auto index = static_cast<std::uint32_t>(program.Resources().memoryInfo.size());
        program.Resources().memoryInfo.push_back(texel);
        auto& zero = builder.Constant(0u);
        auto& previous = At(block, IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&zero, &zero, &zero, &zero});
        auto& sample = At(block, IrOpcode::ImageRead, IrType::U32x4, {&image, &address, &previous, &builder.ConstantBool(true)});
        sample.SetFlags(MemoryFlags{index, 0u});
        At(block, IrOpcode::ReferenceU32, IrType::Void, {&At(block, IrOpcode::CompositeExtractU32x4, IrType::U32, {&sample, &builder.Constant(0u)})});
    }

    void SampleThrough(std::uint32_t block, const std::array<IrValue*, SamplerDwords>& dwords, bool adjusted) {
        auto& image = At(block, IrOpcode::GetImageResource, IrType::ImageResource, {user[0], user[1], user[2], user[3], user[4], user[5], user[6], user[7]});
        auto& sampler = At(block, IrOpcode::GetSamplerResource, IrType::SamplerResource, {dwords[0], dwords[1], dwords[2], dwords[3]});
        auto& address = program.CreateValue(IrOpcode::MakeImageAddress, IrType::ImageAddress);
        for (std::uint32_t argument = 0; argument < 13u; ++argument) address.AddArgument(&builder.Constant(0u));
        blocks[block]->AppendInstruction(&address);
        MemoryInfo texel;
        texel.kind = ResourceKind::Image;
        texel.imageDimension = RdnaImageDimension::Dim2D;
        texel.imageAddressComponents = 2u;
        texel.imageSampleFlags = adjusted ? RdnaImageSampleFlagAdjust : 0u;
        texel.dmask = 0xfu;
        texel.dataBits = 32u;
        texel.dataDwords = 4u;
        texel.componentCount = 4u;
        const auto index = static_cast<std::uint32_t>(program.Resources().memoryInfo.size());
        program.Resources().memoryInfo.push_back(texel);
        auto& sample = At(block, IrOpcode::ImageSampleRaw, IrType::U32x4, {&image, &sampler, &address, &builder.ConstantBool(true)});
        sample.SetFlags(MemoryFlags{index, 0u});
        At(block, IrOpcode::ReferenceU32, IrType::Void, {&At(block, IrOpcode::CompositeExtractU32x4, IrType::U32, {&sample, &builder.Constant(0u)})});
    }

    IrValue& Lane(std::uint32_t block) {
        return At(block, IrOpcode::GetBuiltin, IrType::U32, {&builder.Constant(static_cast<std::uint32_t>(StageInputKind::LocalInvocationIndex)), &builder.Constant(0u)});
    }

    IrValue& LaneOffset(std::uint32_t block) {
        auto& key = At(block, IrOpcode::BitwiseXor32, IrType::U32, {&Lane(block), user[6]});
        auto& scaled = At(block, IrOpcode::ShiftLeftLogical32, IrType::U32, {&key, &builder.Constant(SamplerStrideShift)});
        return At(block, IrOpcode::ReadFirstLane, IrType::U32, {&scaled, &builder.ConstantBool(true)});
    }

    IrValue& Adjusted(std::uint32_t block, IrValue& word) {
        auto& bits = At(block, IrOpcode::BitwiseAnd32, IrType::U32, {&Lane(block), &builder.Constant(0xffu)});
        auto& reserved = At(block, IrOpcode::ShiftLeftLogical32, IrType::U32, {&bits, &builder.Constant(12u)});
        return At(block, IrOpcode::BitwiseOr32, IrType::U32, {&word, &reserved});
    }

    bool PlanningOnly(const IrValue& read) const {
        return program.Resources().memoryInfo[read.Flags<MemoryFlags>().index].planningOnly;
    }

    std::optional<std::size_t> TrackSamplers() {
        try {
            ResourceTracker{}.Track(program);
        } catch (const std::runtime_error& error) {
            require(std::string(error.what()).find("is not a valid runtime value") != std::string::npos, std::string("tracking failed with an unexpected error: ") + error.what());
            return std::nullopt;
        }
        std::size_t tables = 0;
        for (const auto& sampler : program.Resources().info.samplers) {
            const auto& column = program.Resources().descriptorSources.at(sampler.source).tableColumn;
            if (column && column->sampler && column->dwordCount == SamplerDwords && column->stride == 1u << SamplerStrideShift) ++tables;
        }
        return tables;
    }

    void RequireNoPlanningReads() {
        DeadCodeEliminator{}.Eliminate(program);
        for (const IrBlock* block : program.BlockOrder()) {
            for (const IrValue* inst : block->Instructions()) {
                require(inst->Opcode() != IrOpcode::ReadConstBuffer || !PlanningOnly(*inst), "an S# load that is only kept for planning is still read after table planning");
            }
        }
    }

    std::optional<TableColumn> Track(bool bindlessHandles = false) {
        try {
            ResourceTracker{}.Track(program, bindlessHandles);
        } catch (const std::runtime_error& error) {
            require(std::string(error.what()).find("is not a valid runtime value") != std::string::npos, std::string("tracking failed with an unexpected error: ") + error.what());
            return std::nullopt;
        }
        DeadCodeEliminator{}.Eliminate(program);
        for (const auto& source : program.Resources().descriptorSources) {
            if (source.tableColumn && !source.tableColumn->sampler && !source.tableColumn->buffer && source.tableColumn->dwordCount == DescriptorDwords) return source.tableColumn;
        }
        return std::nullopt;
    }
};

std::optional<TableColumn> PlanLiveArmKeys(bool secondKey) {
    Fixture fixture(6u);
    auto& first = fixture.Key(0u);
    auto& second = secondKey ? fixture.Key(0u) : first;
    auto& firstBase = fixture.At(0u, IrOpcode::ShiftLeftLogical32, IrType::U32, {&first, &fixture.builder.Constant(StrideShift)});
    auto& secondBase = fixture.At(0u, IrOpcode::ShiftLeftLogical32, IrType::U32, {&second, &fixture.builder.Constant(StrideShift)});
    std::array<IrValue*, DescriptorDwords> firstOffsets{};
    std::array<IrValue*, DescriptorDwords> secondOffsets{};
    for (std::uint32_t dword = 0; dword < DescriptorDwords; ++dword) {
        firstOffsets[dword] = &fixture.Offset(0u, firstBase, dword);
        secondOffsets[dword] = &fixture.Offset(0u, secondBase, dword);
    }
    auto& undefined = fixture.At(0u, IrOpcode::UndefU32, IrType::U32, {});
    std::array<IrValue*, DescriptorDwords> dwords{};
    dwords[0] = &fixture.Read(0u, *fixture.heap, *firstOffsets[0]);
    fixture.BranchIf(0u, fixture.Condition(5u), 1u, 5u);
    fixture.BranchIf(5u, fixture.Condition(6u), 2u, 3u);
    fixture.Branch(1u, 4u);
    fixture.Branch(2u, 4u);
    fixture.Branch(3u, 4u);
    for (std::uint32_t dword = 1; dword < DescriptorDwords; ++dword) {
        auto& onFirst = fixture.Read(1u, *fixture.heap, *firstOffsets[dword]);
        auto& onSecond = fixture.Read(2u, *fixture.heap, *secondOffsets[dword]);
        dwords[dword] = &fixture.Phi(4u, {{2u, &onSecond}, {1u, &onFirst}, {3u, &undefined}});
    }
    fixture.Sample(4u, dwords);
    return fixture.Track();
}

void CheckLiveArmKeys() {
    require(PlanLiveArmKeys(false).has_value(), "a T# whose Phi arms all read at the dword 0 key was not planned as a table");
    require(!PlanLiveArmKeys(true).has_value(), "a T# whose second Phi arm reads at a key loaded again was looked up at the dword 0 key");
}

std::optional<TableColumn> PlanSelectGuard(bool separateGuard) {
    Fixture fixture(1u);
    auto& mask = fixture.At(0u, IrOpcode::IEqual32, IrType::Bool, {&fixture.Key(0u), &fixture.builder.Constant(0u)});
    auto& guard = separateGuard ? fixture.At(0u, IrOpcode::IEqual32, IrType::Bool, {&fixture.Key(0u), &fixture.builder.Constant(0u)}) : mask;
    auto& low = fixture.At(0u, IrOpcode::BitwiseAnd32, IrType::U32, {fixture.user[6], &fixture.builder.Constant(1u)});
    auto& scaled = fixture.At(0u, IrOpcode::ShiftLeftLogical32, IrType::U32, {&low, &fixture.builder.Constant(StrideShift)});
    auto& selected = fixture.At(0u, IrOpcode::SelectU32, IrType::U32, {&guard, &scaled, &fixture.builder.Constant(64u)});
    auto& offset = fixture.At(0u, IrOpcode::ReadFirstLane, IrType::U32, {&selected, &mask});
    std::array<IrValue*, DescriptorDwords> dwords{};
    for (std::uint32_t dword = 0; dword < DescriptorDwords; ++dword) dwords[dword] = &fixture.Read(0u, *fixture.heap, fixture.Offset(0u, offset, dword));
    fixture.Sample(0u, dwords);
    return fixture.Track();
}

void CheckSelectGuard() {
    const auto guarded = PlanSelectGuard(false);
    require(guarded.has_value() && guarded->maxKey == 1u && guarded->stride == 1u << StrideShift, "a first-lane select guarded by the lane mask itself was not narrowed to its scaled arm");
    const auto separate = PlanSelectGuard(true);
    if (!separate) return;
    const bool reachesRecordTwo = separate->maxKey == std::numeric_limits<std::uint32_t>::max() || static_cast<std::uint64_t>(separate->maxKey) * separate->stride + separate->addend >= 64u;
    require(reachesRecordTwo, "a first-lane select guarded by a second read of the mask's value was narrowed to its scaled arm, so the table stops before the record at byte 64");
}

std::optional<TableColumn> PlanCarriedSelectGuards(bool separateGuards) {
    Fixture fixture(4u);
    auto& mask = fixture.At(0u, IrOpcode::IEqual32, IrType::Bool, {&fixture.Key(0u), &fixture.builder.Constant(0u)});
    auto& guard = separateGuards ? fixture.At(0u, IrOpcode::IEqual32, IrType::Bool, {&fixture.Key(0u), &fixture.builder.Constant(0u)}) : mask;
    auto& laneMask = separateGuards ? fixture.At(0u, IrOpcode::IEqual32, IrType::Bool, {&fixture.Key(0u), &fixture.builder.Constant(0u)}) : mask;
    auto& low = fixture.At(0u, IrOpcode::BitwiseAnd32, IrType::U32, {fixture.user[6], &fixture.builder.Constant(1u)});
    auto& scaled = fixture.At(0u, IrOpcode::ShiftLeftLogical32, IrType::U32, {&low, &fixture.builder.Constant(StrideShift)});
    fixture.BranchIf(0u, fixture.Condition(5u), 1u, 2u);
    fixture.Branch(1u, 3u);
    fixture.Branch(2u, 3u);
    const auto arm = [&](std::uint32_t block, IrValue& select, IrValue& active) {
        auto& selected = fixture.At(block, IrOpcode::SelectU32, IrType::U32, {&select, &scaled, &fixture.builder.Constant(64u)});
        auto& offset = fixture.At(block, IrOpcode::ReadFirstLane, IrType::U32, {&selected, &active});
        std::array<IrValue*, DescriptorDwords> reads{};
        for (std::uint32_t dword = 0; dword < DescriptorDwords; ++dword) reads[dword] = &fixture.Read(block, *fixture.heap, fixture.Offset(block, offset, dword));
        return reads;
    };
    const auto first = arm(1u, mask, mask);
    const auto second = arm(2u, guard, laneMask);
    std::array<IrValue*, DescriptorDwords> dwords{};
    for (std::uint32_t dword = 0; dword < DescriptorDwords; ++dword) dwords[dword] = &fixture.Phi(3u, {{1u, first[dword]}, {2u, second[dword]}});
    fixture.Sample(3u, dwords);
    return fixture.Track();
}

void CheckCarriedSelectGuards() {
    const auto guarded = PlanCarriedSelectGuards(false);
    require(guarded.has_value() && guarded->maxKey == 1u && guarded->stride == 1u << StrideShift, "a T# carried from two arms whose first-lane selects the lane mask guards was not planned as a table over records 0 and 1");
    const auto separate = PlanCarriedSelectGuards(true);
    if (!separate) return;
    const bool reachesRecordTwo = separate->maxKey == std::numeric_limits<std::uint32_t>::max() || static_cast<std::uint64_t>(separate->maxKey) * separate->stride + separate->addend >= 64u;
    require(reachesRecordTwo, "a T# carried from two arms was bounded by the arm whose select the lane mask guards, so the table stops before the record at byte 64 that the other arm, guarded by a second read of the mask's value, can select");
}

std::optional<TableColumn> PlanRuntimeOffset(bool carried) {
    Fixture fixture(4u);
    fixture.BranchIf(0u, fixture.Condition(5u), 1u, 2u);
    fixture.Branch(1u, 3u);
    fixture.Branch(2u, 3u);
    const auto reads = [&](std::uint32_t block) {
        auto& lane = fixture.At(block, IrOpcode::GetBuiltin, IrType::U32, {&fixture.builder.Constant(static_cast<std::uint32_t>(StageInputKind::LocalInvocationIndex)), &fixture.builder.Constant(0u)});
        auto& mixed = fixture.At(block, IrOpcode::BitwiseXor32, IrType::U32, {&lane, &fixture.Key(block)});
        auto& offset = fixture.At(block, IrOpcode::ReadFirstLane, IrType::U32, {&mixed, &fixture.builder.ConstantBool(true)});
        std::array<IrValue*, DescriptorDwords> values{};
        for (std::uint32_t dword = 0; dword < DescriptorDwords; ++dword) values[dword] = &fixture.Read(block, *fixture.heap, fixture.Offset(block, offset, dword));
        return values;
    };
    if (!carried) {
        fixture.Sample(3u, reads(3u));
        return fixture.Track(true);
    }
    const auto first = reads(1u);
    const auto second = reads(2u);
    std::array<IrValue*, DescriptorDwords> dwords{};
    for (std::uint32_t dword = 0; dword < DescriptorDwords; ++dword) dwords[dword] = &fixture.Phi(3u, {{1u, first[dword]}, {2u, second[dword]}});
    fixture.Sample(3u, dwords);
    return fixture.Track(true);
}

void CheckRuntimeOffset() {
    const auto reachable = PlanRuntimeOffset(false);
    require(reachable.has_value() && reachable->dynamic, "a T# read at a run-time offset in the block that samples it was not planned for the bindless heap");
    require(!PlanRuntimeOffset(true).has_value(), "a T# carried from two arms was looked up through the bindless heap at the run-time offset of one arm");
}

std::optional<TableColumn> PlanLaneGuard(bool separateGuard) {
    Fixture fixture(1u);
    auto& mask = fixture.At(0u, IrOpcode::IEqual32, IrType::Bool, {&fixture.Key(0u), &fixture.builder.Constant(0u)});
    auto& scaled = fixture.At(0u, IrOpcode::ShiftLeftLogical32, IrType::U32, {fixture.user[6], &fixture.builder.Constant(StrideShift)});
    std::array<IrValue*, DescriptorDwords> dwords{};
    for (std::uint32_t dword = 0; dword < DescriptorDwords; ++dword) {
        auto& guard = dword != 0u && separateGuard ? fixture.At(0u, IrOpcode::IEqual32, IrType::Bool, {&fixture.Key(0u), &fixture.builder.Constant(0u)}) : mask;
        auto& selected = fixture.At(0u, IrOpcode::SelectU32, IrType::U32, {&guard, &scaled, &fixture.builder.Constant(32u)});
        auto& offset = fixture.At(0u, IrOpcode::ReadFirstLane, IrType::U32, {&selected, &mask});
        dwords[dword] = &fixture.Read(0u, *fixture.heap, fixture.Offset(0u, offset, dword));
    }
    fixture.Sample(0u, dwords);
    return fixture.Track();
}

void CheckLaneGuard() {
    require(PlanLaneGuard(false).has_value(), "first-lane T# reads whose selects the lane mask guards were not planned as a table");
    require(!PlanLaneGuard(true).has_value(), "first-lane T# reads whose selects a second read of the mask's value guards were looked up at the dword 0 record");
}

void RunDescriptorPhiCycle(bool selector) {
    Fixture fixture(6u);
    auto& base = fixture.At(0u, IrOpcode::ShiftLeftLogical32, IrType::U32, {fixture.user[6], &fixture.builder.Constant(StrideShift)});
    std::array<IrValue*, DescriptorDwords> offsets{};
    std::array<IrValue*, DescriptorDwords> header{};
    std::array<IrValue*, DescriptorDwords> latch{};
    std::array<IrValue*, DescriptorDwords> before{};
    for (std::uint32_t dword = 0; dword < DescriptorDwords; ++dword) {
        offsets[dword] = &fixture.Offset(0u, base, dword);
        before[dword] = &fixture.Read(0u, *fixture.heap, *offsets[dword]);
    }
    auto& reload = fixture.Condition(5u);
    auto& stay = fixture.Condition(7u);
    fixture.Branch(0u, 1u);
    fixture.Branch(1u, 2u);
    fixture.BranchIf(2u, reload, 3u, 4u);
    fixture.Branch(3u, 4u);
    fixture.BranchIf(4u, stay, 1u, 5u);
    auto& loop = fixture.program.Metadata().blockInfo[1].terminator;
    loop.loopHeader = true;
    loop.mergeBlock = 5u;
    loop.continueBlock = 4u;
    for (std::uint32_t dword = 0; dword < DescriptorDwords; ++dword) header[dword] = &fixture.Phi(1u, {{0u, before[dword]}});
    fixture.Sample(2u, header);
    for (std::uint32_t dword = 0; dword < DescriptorDwords; ++dword) {
        auto& again = fixture.Read(3u, *fixture.heap, *offsets[dword]);
        latch[dword] = &fixture.Phi(4u, {{3u, &again}, {2u, header[dword]}});
        header[dword]->AddPhiOperand(fixture.blocks[4], latch[dword]);
    }
    if (selector) fixture.program.Metadata().blockInfo[5].indirectTarget = header[0];
    require(fixture.Track().has_value(), "a T# carried around a loop and read again in it was not planned as a table");
    for (const IrBlock* block : fixture.program.BlockOrder()) {
        for (const IrValue* inst : block->Instructions()) {
            if (!inst->IsPhi()) continue;
            for (std::size_t index = 0; index < inst->ArgumentCount(); ++index) {
                const IrValue* argument = inst->Argument(index)->Resolve();
                if (argument->HasImmediate() || argument->Opcode() != IrOpcode::ReadConstBuffer) continue;
                const auto& memory = fixture.program.Resources().memoryInfo[argument->Flags<MemoryFlags>().index];
                require(!memory.planningOnly, "a Phi left after table planning still reads a T# load that is only kept for planning");
            }
        }
    }
}

void CheckDeadPhiCycle() {
    RunDescriptorPhiCycle(false);
}

void CheckSelectorPhiCycle() {
    RunDescriptorPhiCycle(true);
}

enum class AdjustedAt { Nowhere, OverPhi, EveryArm, OneArm, Both };
enum class JoinedSamples { Adjusted, Plain, AdjustedThenPlain, PlainThenAdjusted };

struct JoinedSampler {
    Fixture fixture{4u};
    std::vector<IrValue*> reads;
    std::vector<IrValue*> fourthReads;
    IrValue* joined = nullptr;
    IrValue* adjusted = nullptr;

    JoinedSampler(bool carried, bool undefinedArm, AdjustedAt place, JoinedSamples samples) {
        std::array<IrValue*, SamplerDwords> shared{};
        IrValue* sharedBase = carried ? nullptr : &fixture.LaneOffset(0u);
        for (std::uint32_t dword = 0; !carried && dword < SamplerDwords; ++dword) shared[dword] = &fixture.Offset(0u, *sharedBase, dword);
        IrValue* undefined = &fixture.At(0u, IrOpcode::UndefU32, IrType::U32, {});
        fixture.BranchIf(0u, fixture.Condition(5u), 1u, 2u);
        fixture.Branch(1u, 3u);
        fixture.Branch(2u, 3u);
        std::array<std::array<IrValue*, SamplerDwords>, 2> arms{};
        for (std::uint32_t arm = 0; arm < arms.size(); ++arm) {
            const auto block = arm + 1u;
            if (undefinedArm && arm == 1u) {
                arms[arm].fill(undefined);
                continue;
            }
            IrValue* base = carried ? &fixture.LaneOffset(block) : nullptr;
            for (std::uint32_t dword = 0; dword < SamplerDwords; ++dword) {
                arms[arm][dword] = &fixture.Read(block, *fixture.heap, carried ? fixture.Offset(block, *base, dword) : *shared[dword]);
                reads.push_back(arms[arm][dword]);
            }
            fourthReads.push_back(arms[arm][3]);
            if (place == AdjustedAt::EveryArm || place == AdjustedAt::Both || (place == AdjustedAt::OneArm && arm == 0u)) arms[arm][3] = &fixture.Adjusted(block, *arms[arm][3]);
        }
        std::array<IrValue*, SamplerDwords> dwords{};
        for (std::uint32_t dword = 0; dword < SamplerDwords; ++dword) dwords[dword] = &fixture.Phi(3u, {{1u, arms[0][dword]}, {2u, arms[1][dword]}});
        joined = dwords[3];
        auto adjustedDwords = dwords;
        if (place == AdjustedAt::OverPhi || place == AdjustedAt::Both) adjustedDwords[3] = &fixture.Adjusted(3u, *joined);
        adjusted = adjustedDwords[3];
        if (samples == JoinedSamples::PlainThenAdjusted) fixture.SampleThrough(3u, dwords, false);
        fixture.SampleThrough(3u, adjustedDwords, samples != JoinedSamples::Plain);
        if (samples == JoinedSamples::AdjustedThenPlain) fixture.SampleThrough(3u, dwords, false);
    }

    void RequirePlanning(const std::vector<IrValue*>& values, bool planning, const std::string& name) {
        for (const IrValue* read : values) require(fixture.PlanningOnly(*read) == planning, name + (planning ? ": an S# load that only feeds the sampler table stayed a GPU memory access" : ": an S# load with a use outside the sampler table was kept for planning only"));
    }
};

void ForEachJoinedSampler(const std::function<void(bool, bool, AdjustedAt, const std::string&)>& check) {
    constexpr std::array<std::pair<AdjustedAt, const char*>, 4> places{{{AdjustedAt::OverPhi, "adjusted after the join"}, {AdjustedAt::EveryArm, "adjusted in both arms"}, {AdjustedAt::OneArm, "adjusted in one arm"}, {AdjustedAt::Both, "adjusted in both arms and after the join"}}};
    for (const bool carried : {false, true}) {
        for (const bool undefinedArm : {false, true}) {
            for (const auto& [place, text] : places) check(carried, undefinedArm, place, std::string("an S# read ") + (carried ? "at each arm's own offset" : "at a shared offset") + (undefinedArm ? " in one of two arms, " : " in two arms, ") + text);
        }
    }
}

void CheckAdjustedSamplerJoins() {
    ForEachJoinedSampler([](bool carried, bool undefinedArm, AdjustedAt place, const std::string& name) {
        JoinedSampler unadjusted(carried, undefinedArm, AdjustedAt::Nowhere, JoinedSamples::Plain);
        require(unadjusted.fixture.TrackSamplers() == std::optional<std::size_t>{1u}, name + ": the same S# without the adjustment was not planned as a sampler table");
        JoinedSampler plan(carried, undefinedArm, place, JoinedSamples::Adjusted);
        const auto tables = plan.fixture.TrackSamplers();
        require(tables == std::optional<std::size_t>{1u} && plan.fixture.program.Resources().info.samplers.size() == 1u, name + " was not planned as a sampler table");
        plan.RequirePlanning(plan.reads, true, name);
        plan.fixture.RequireNoPlanningReads();
        JoinedSampler plain(carried, undefinedArm, place, JoinedSamples::Plain);
        require(!plain.fixture.TrackSamplers().has_value(), name + " was accepted for a sample that does not ignore the reserved bits");
    });
}

void CheckAdjustedSamplerOutsideUses() {
    for (const bool carried : {false, true}) {
        const std::string name = carried ? "an adjusted S# word read at each arm's own offset" : "an adjusted S# word read at a shared offset";
        for (const bool afterAdjustment : {false, true}) {
            JoinedSampler stored(carried, false, AdjustedAt::OverPhi, JoinedSamples::Adjusted);
            stored.fixture.At(3u, IrOpcode::ReferenceU32, IrType::Void, {afterAdjustment ? stored.adjusted : stored.joined});
            require(stored.fixture.TrackSamplers().has_value(), name + " and used again was not planned as a sampler table");
            stored.RequirePlanning(stored.fourthReads, false, name);
            stored.fixture.RequireNoPlanningReads();
            JoinedSampler selector(carried, false, AdjustedAt::OverPhi, JoinedSamples::Adjusted);
            selector.fixture.program.Metadata().blockInfo[3].indirectTarget = afterAdjustment ? selector.adjusted : selector.joined;
            require(selector.fixture.TrackSamplers().has_value(), name + " that also selects a branch was not planned as a sampler table");
            selector.RequirePlanning(selector.fourthReads, false, name + " that also selects a branch");
        }
        for (const auto samples : {JoinedSamples::AdjustedThenPlain, JoinedSamples::PlainThenAdjusted}) {
            JoinedSampler shared(carried, false, AdjustedAt::OverPhi, samples);
            const auto tables = shared.fixture.TrackSamplers();
            require(tables.has_value() && *tables != 0u && *tables == shared.fixture.program.Resources().info.samplers.size(), name + " that a plain sample uses without the adjustment was not planned as sampler tables");
            shared.RequirePlanning(shared.reads, true, name + " that a plain sample uses without the adjustment");
            shared.fixture.RequireNoPlanningReads();
        }
    }
}

void CheckAdjustedSamplerCycle() {
    for (const bool adjustedInLoop : {false, true}) {
        Fixture fixture(6u);
        auto& base = fixture.LaneOffset(0u);
        std::array<IrValue*, SamplerDwords> offsets{};
        std::array<IrValue*, SamplerDwords> header{};
        std::array<IrValue*, SamplerDwords> before{};
        for (std::uint32_t dword = 0; dword < SamplerDwords; ++dword) {
            offsets[dword] = &fixture.Offset(0u, base, dword);
            before[dword] = &fixture.Read(0u, *fixture.heap, *offsets[dword]);
        }
        auto& reload = fixture.Condition(5u);
        auto& stay = fixture.Condition(7u);
        fixture.Branch(0u, 1u);
        fixture.Branch(1u, 2u);
        fixture.BranchIf(2u, reload, 3u, 4u);
        fixture.Branch(3u, 4u);
        fixture.BranchIf(4u, stay, 1u, 5u);
        auto& loop = fixture.program.Metadata().blockInfo[1].terminator;
        loop.loopHeader = true;
        loop.mergeBlock = 5u;
        loop.continueBlock = 4u;
        for (std::uint32_t dword = 0; dword < SamplerDwords; ++dword) header[dword] = &fixture.Phi(1u, {{0u, before[dword]}});
        auto sampled = header;
        sampled[3] = &fixture.Adjusted(2u, *header[3]);
        fixture.SampleThrough(2u, sampled, true);
        for (std::uint32_t dword = 0; dword < SamplerDwords; ++dword) {
            auto& again = fixture.Read(3u, *fixture.heap, *offsets[dword]);
            header[dword]->AddPhiOperand(fixture.blocks[4], &fixture.Phi(4u, {{3u, &again}, {2u, adjustedInLoop ? sampled[dword] : header[dword]}}));
        }
        const auto tables = fixture.TrackSamplers();
        require(tables.has_value() && *tables == 1u, "an adjusted S# carried around a loop and read again in it was not planned as a sampler table");
        fixture.RequireNoPlanningReads();
    }
}

constexpr std::uint32_t PointerSlot = 0x10u;
constexpr std::uint32_t PointerWord = 0x00345600u;

bool ReadPointerWord(void*, std::uint64_t address, std::uint32_t* value) {
    *value = address == 0x10000u + PointerSlot ? PointerWord : 0u;
    return true;
}

void CheckUndefinedArmSource(bool undefinedFirst) {
    Fixture fixture(4u);
    auto& undefined = fixture.At(0u, IrOpcode::UndefU32, IrType::U32, {});
    fixture.BranchIf(0u, fixture.Condition(5u), 1u, 2u);
    auto& loaded = fixture.Read(1u, *fixture.heap, fixture.builder.Constant(PointerSlot));
    fixture.Branch(1u, 3u);
    fixture.Branch(2u, 3u);
    auto& word = undefinedFirst ? fixture.Phi(3u, {{2u, &undefined}, {1u, &loaded}}) : fixture.Phi(3u, {{1u, &loaded}, {2u, &undefined}});
    auto& zero = fixture.builder.Constant(0u);
    auto& buffer = fixture.At(3u, IrOpcode::GetBufferResource, IrType::BufferResource, {&word, &fixture.builder.Constant(16u << 16u), &fixture.builder.Constant(4u), &fixture.builder.Constant(0x00005204u)});
    MemoryInfo memory;
    memory.kind = ResourceKind::Buffer;
    const auto index = static_cast<std::uint32_t>(fixture.program.Resources().memoryInfo.size());
    fixture.program.Resources().memoryInfo.push_back(memory);
    auto& load = fixture.At(3u, IrOpcode::LoadBufferU32, IrType::U32, {&buffer, &zero, &zero, &zero, &zero, &fixture.builder.ConstantBool(true)});
    load.SetFlags(MemoryFlags{index, 0u});
    fixture.At(3u, IrOpcode::ReferenceU32, IrType::Void, {&load});
    ResourceTracker{}.Track(fixture.program);
    const auto& tracked = fixture.program.Resources();
    const auto resource = tracked.memoryInfo[index].resource;
    require(resource < tracked.info.buffers.size(), "the buffer behind an undefined Phi arm was not tracked");
    const auto source = tracked.info.buffers[resource].source;
    require(!tracked.descriptorSources.at(source).tableColumn.has_value() && SrtWalker{}.ValidateRuntimeValue(tracked, &word), "the V# word with an undefined Phi arm did not pass source validation");
    const std::array<std::uint32_t, 8> userData{0x10000u, 16u << 16u, 0x100u, 0x00005204u, 0u, 0u, 0u, 0u};
    SrtRuntime runtime;
    runtime.userData = userData;
    runtime.readMemory = &ReadPointerWord;
    runtime.readSpecializationMemory = &ReadPointerWord;
    const auto evaluated = [&](const char* how, const std::function<std::uint32_t()>& run) {
        std::uint32_t value = 0;
        try {
            value = run();
        } catch (const std::exception& error) {
            throw std::runtime_error(std::string("source validation accepted a V# word with an undefined Phi arm, but ") + how + " refused it: " + error.what());
        }
        require(value == PointerWord, std::string(how) + " read " + std::to_string(value) + " for a V# word with an undefined Phi arm");
    };
    evaluated("the evaluator", [&] {
        DescriptorValue value;
        SrtWalker{}.EvaluateDescriptorSource(tracked, source, runtime, value);
        return value.dwords[0];
    });
    const auto plan = ResourceMaterializer{}.ExtractPlan(fixture.program);
    evaluated("the compact evaluator", [&] {
        const auto sources = plan.materializationSources;
        std::vector<DescriptorValue> values;
        std::vector<std::uint32_t> flat;
        std::vector<std::uint8_t> active;
        SrtWalker{}.EvaluateRuntimeSources(plan, sources, runtime, values, flat, plan.cleanFlatSlots, active);
        return values.at(resource).dwords[0];
    });
    evaluated("the tape", [&] {
        std::vector<DescriptorValue> values;
        std::vector<std::uint32_t> flat;
        std::vector<std::uint8_t> active;
        SrtWalker{}.EvaluateRuntimeSources(plan, plan.materializationSources, runtime, values, flat, plan.cleanFlatSlots, active);
        return values.at(resource).dwords[0];
    });
    evaluated("materialization", [&] {
        ResourceSnapshot snapshot;
        ResourceMaterializer{}.Materialize(plan, runtime, snapshot);
        return snapshot.buffers.at(resource).dwords[0];
    });
}

void CheckInvariantPhiVersionsAgree() {
    Fixture fixture(4u);
    fixture.BranchIf(0u, fixture.Condition(5u), 1u, 2u);
    fixture.Branch(1u, 3u);
    fixture.Branch(2u, 3u);
    auto& undefined = fixture.At(0u, IrOpcode::UndefU32, IrType::U32, {});
    auto& other = fixture.At(0u, IrOpcode::UndefU32, IrType::U32, {});
    IrValue* defined = fixture.user[0];
    auto& nested = fixture.Phi(3u, {{1u, &undefined}, {2u, defined}});
    const auto check = [&](const char* shape, IrValue& phi, bool resolves, bool definedValue) {
        const auto& plan = fixture.program.Resources();
        IrValue* resolved = ResolveInvariantPhi(plan, &phi);
        Detail::IrNode node;
        const bool found = Detail::ResolveInvariantPhiNode(plan, Detail::IrNode(&phi), node);
        require(found == (resolved != nullptr) && (!found || node.Value() == resolved), std::string("the value and node resolvers disagree on a Phi of ") + shape);
        require(found == resolves, std::string("a Phi of ") + shape + (resolves ? " was not invariant" : " was invariant"));
        if (resolves) require((resolved == defined) == definedValue && (definedValue || resolved->Opcode() == IrOpcode::UndefU32), std::string("a Phi of ") + shape + " resolved to the wrong arm");
    };
    check("a value and an undefined arm", fixture.Phi(3u, {{1u, defined}, {2u, &undefined}}), true, true);
    check("an undefined arm and a value", fixture.Phi(3u, {{1u, &undefined}, {2u, defined}}), true, true);
    check("a value and a Phi with an undefined arm", fixture.Phi(3u, {{1u, defined}, {2u, &nested}}), true, true);
    check("two undefined arms", fixture.Phi(3u, {{1u, &undefined}, {2u, &other}}), true, false);
    check("two values", fixture.Phi(3u, {{1u, defined}, {2u, fixture.user[1]}}), false, false);
}

}

int main() {
    const std::array<std::pair<const char*, std::function<void()>>, 13> checks{{
        {"second key on a live Phi arm", CheckLiveArmKeys},
        {"first-lane select guard", CheckSelectGuard},
        {"carried first-lane select guards", CheckCarriedSelectGuards},
        {"run-time offset on the bindless heap", CheckRuntimeOffset},
        {"first-lane lane guard", CheckLaneGuard},
        {"dead descriptor Phi cycle", CheckDeadPhiCycle},
        {"descriptor Phi read as a branch selector", CheckSelectorPhiCycle},
        {"adjusted sampler joined from two arms", CheckAdjustedSamplerJoins},
        {"adjusted sampler word with other uses", CheckAdjustedSamplerOutsideUses},
        {"adjusted sampler Phi cycle", CheckAdjustedSamplerCycle},
        {"V# word with an undefined last arm", [] { CheckUndefinedArmSource(false); }},
        {"V# word with an undefined first arm", [] { CheckUndefinedArmSource(true); }},
        {"invariant Phi versions", CheckInvariantPhiVersionsAgree},
    }};
    int failures = 0;
    for (const auto& [name, check] : checks) {
        try {
            check();
        } catch (const std::exception& error) {
            std::fprintf(stderr, "%s: %s\n", name, error.what());
            ++failures;
        }
    }
    if (failures != 0) return 1;
    std::puts("descriptor Phi table column tests passed");
    return 0;
}
