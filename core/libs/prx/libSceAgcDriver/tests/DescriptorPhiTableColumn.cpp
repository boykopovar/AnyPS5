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
        auto& sample = At(block, IrOpcode::ImageRead, IrType::U32x4, {&image, &address, &builder.ConstantBool(true)});
        sample.SetFlags(MemoryFlags{index, 0u});
        At(block, IrOpcode::ReferenceU32, IrType::Void, {&At(block, IrOpcode::CompositeExtractU32x4, IrType::U32, {&sample, &builder.Constant(0u)})});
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

struct MaskedLoop {
    static constexpr std::uint32_t Header = 1u;
    static constexpr std::uint32_t Body = 2u;
    static constexpr std::uint32_t Latch = 3u;
    Fixture fixture{5u};
    IrValue* entry = nullptr;
    IrValue* mask = nullptr;

    MaskedLoop() {
        fixture.Branch(0u, Header);
        fixture.Branch(Header, Body);
        fixture.Branch(Body, Latch);
        fixture.BranchIf(Latch, fixture.Condition(7u), Header, 4u);
        auto& loop = fixture.program.Metadata().blockInfo[Header].terminator;
        loop.loopHeader = true;
        loop.mergeBlock = 4u;
        loop.continueBlock = Latch;
        auto& lane = fixture.At(0u, IrOpcode::GetBuiltin, IrType::U32, {&fixture.builder.Constant(static_cast<std::uint32_t>(StageInputKind::LocalInvocationIndex)), &fixture.builder.Constant(0u)});
        entry = &fixture.At(0u, IrOpcode::ULessThan32, IrType::Bool, {&lane, fixture.user[5]});
        auto& inner = fixture.At(Body, IrOpcode::IEqual32, IrType::Bool, {&fixture.Key(Body), &fixture.builder.Constant(0u)});
        mask = &fixture.At(Body, IrOpcode::LogicalAnd, IrType::Bool, {entry, &inner});
    }

    IrValue& Scaled(std::uint32_t reg, std::uint32_t bits, std::uint32_t shift) {
        auto& low = fixture.At(0u, IrOpcode::BitwiseAnd32, IrType::U32, {fixture.user[reg], &fixture.builder.Constant(bits)});
        return fixture.At(0u, IrOpcode::ShiftLeftLogical32, IrType::U32, {&low, &fixture.builder.Constant(shift)});
    }

    IrValue& FirstLane(IrValue& before, IrValue& guard, IrValue& written, IrValue& kept) {
        auto& carried = fixture.Phi(Header, {{0u, &before}});
        carried.AddPhiOperand(fixture.blocks[Latch], &fixture.At(Latch, IrOpcode::SelectU32, IrType::U32, {&guard, &written, &kept}));
        return fixture.At(Body, IrOpcode::ReadFirstLane, IrType::U32, {&carried, mask});
    }
};

bool CarriedWordKeepsSelect(bool entryGuard) {
    MaskedLoop loop;
    auto& fixture = loop.fixture;
    auto& guard = entryGuard ? *loop.entry : *loop.mask;
    std::array<IrValue*, DescriptorDwords> dwords{};
    dwords.fill(fixture.user[3]);
    dwords[0] = &loop.FirstLane(*fixture.user[0], guard, *fixture.user[1], *fixture.user[2]);
    fixture.Sample(MaskedLoop::Body, dwords);
    ResourceTracker{}.Track(fixture.program);
    DeadCodeEliminator{}.Eliminate(fixture.program);
    bool split = false;
    bool kept = false;
    for (const IrBlock* block : fixture.program.BlockOrder()) {
        for (const IrValue* inst : block->Instructions()) {
            if (inst->IsPhi() && block == fixture.blocks[MaskedLoop::Header]) split = true;
            if (inst->Opcode() != IrOpcode::SelectU32 || inst->Argument(0)->Resolve() != &guard) continue;
            kept = kept || (inst->Argument(1)->Resolve()->HasImmediate() && inst->Argument(2)->Resolve()->HasImmediate());
        }
    }
    require(split, "a T# word carried around a loop was not selected by a Phi in the loop header");
    return kept;
}

void CheckLoopMaskSelector() {
    require(CarriedWordKeepsSelect(false), "a T# word a lane kept because the previous iteration's mask excluded it was dropped, so the lane reads the word other lanes wrote");
}

void CheckLoopEntryGuardSelector() {
    require(!CarriedWordKeepsSelect(true), "a T# word written under the entry mask in the previous iteration still selects the word of lanes the entry mask excludes");
}

std::optional<TableColumn> PlanLoopOffset(std::uint32_t keptBits, std::uint32_t keptShift) {
    MaskedLoop loop;
    auto& fixture = loop.fixture;
    auto& offset = loop.FirstLane(loop.Scaled(5u, 1u, StrideShift), *loop.mask, loop.Scaled(6u, 1u, StrideShift), loop.Scaled(7u, keptBits, keptShift));
    std::array<IrValue*, DescriptorDwords> dwords{};
    for (std::uint32_t dword = 0; dword < DescriptorDwords; ++dword) dwords[dword] = &fixture.Read(MaskedLoop::Body, *fixture.heap, fixture.Offset(MaskedLoop::Body, offset, dword));
    fixture.Sample(MaskedLoop::Body, dwords);
    return fixture.Track();
}

void CheckLoopMaskBound() {
    constexpr std::uint32_t KeptRecord = 15u;
    const auto column = PlanLoopOffset(KeptRecord, StrideShift);
    require(column.has_value() && column->stride == 1u << StrideShift, "a T# read at a first-lane offset carried around a loop was not planned as a table");
    require(column->maxKey >= KeptRecord << StrideShift, "a table ends before the record of a lane the previous iteration's mask excluded");
}

void CheckLoopMaskStride() {
    constexpr std::uint32_t KeptShift = 2u;
    const auto column = PlanLoopOffset(3u, KeptShift);
    require(column.has_value(), "a T# read at a dword-aligned first-lane offset carried around a loop was not planned as a table");
    require(column->stride == 1u << KeptShift, "a table's stride skips the offset of a lane the previous iteration's mask excluded");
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
    const std::array<std::pair<const char*, std::function<void()>>, 14> checks{{
        {"second key on a live Phi arm", CheckLiveArmKeys},
        {"first-lane select guard", CheckSelectGuard},
        {"carried first-lane select guards", CheckCarriedSelectGuards},
        {"run-time offset on the bindless heap", CheckRuntimeOffset},
        {"first-lane lane guard", CheckLaneGuard},
        {"dead descriptor Phi cycle", CheckDeadPhiCycle},
        {"descriptor Phi read as a branch selector", CheckSelectorPhiCycle},
        {"loop mask on a carried T# word", CheckLoopMaskSelector},
        {"entry guard on a carried T# word", CheckLoopEntryGuardSelector},
        {"loop mask on a carried table offset", CheckLoopMaskBound},
        {"loop mask on a carried table stride", CheckLoopMaskStride},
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
