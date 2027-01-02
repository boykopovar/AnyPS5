#include "SpirvBackend/SpirvEmitter.hpp"
#include "SpirvBackend/SpirvEmitterHelpers.hpp"
#include "SpirvBackend/SpirvEmitterInstructions.hpp"
#include "SpirvBackend/SpirvMemory/SpirvSubgroup.hpp"
#include "SpirvBackend/SpirvMemory/SpirvConstants.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <stdexcept>
#include <span>
#include <spirv/unified1/GLSL.std.450.h>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace ShaderRecompiler;

namespace {

using Value = std::array<std::uint32_t, 4>;
using Lanes = std::vector<Value>;

void Require(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(reason);
}

class Subgroup {
public:
    explicit Subgroup(std::uint32_t size) : size(size) {}

    void Set(std::uint32_t id, Lanes lanes) {
        values[id] = std::move(lanes);
    }

    const Lanes& Get(std::uint32_t id) const {
        return values.at(id);
    }

    void SetShared(std::uint32_t id, std::vector<std::uint32_t> words) {
        shared[id] = std::move(words);
    }

    const std::vector<std::uint32_t>& GetShared(std::uint32_t id) const {
        return shared.at(id);
    }

    void Execute(std::span<const std::uint32_t> code) {
        std::unordered_map<std::uint32_t, std::size_t> labels;
        for (std::size_t offset = 5; offset < code.size(); offset += code[offset] >> 16u) {
            Require(code[offset] >> 16u != 0 && code[offset] >> 16u <= code.size() - offset, "malformed SPIR-V instruction");
            if ((code[offset] & 0xffffu) == spv::OpLabel) labels[code[offset + 1u]] = offset;
        }
        std::vector<std::size_t> next(size, 5u);
        std::vector<std::uint32_t> blocks(size, 0u);
        std::vector<std::uint32_t> previous(size, 0u);
        std::unordered_map<std::uint32_t, std::uint32_t> pointers;
        for (std::size_t offset = 5; offset < code.size(); offset = *std::ranges::min_element(next)) {
            const auto count = code[offset] >> 16u;
            const auto words = code.subspan(offset, count);
            const auto op = static_cast<spv::Op>(words[0] & 0xffffu);
            std::vector<bool> running(size);
            for (std::uint32_t lane = 0; lane < size; ++lane) {
                running[lane] = next[lane] == offset;
                if (running[lane]) next[lane] += count;
            }
            switch (op) {
            case spv::OpCapability:
            case spv::OpExtInstImport:
            case spv::OpName:
            case spv::OpTypeInt:
            case spv::OpTypeBool:
            case spv::OpTypeVector:
            case spv::OpTypeArray:
            case spv::OpTypePointer:
            case spv::OpDecorate:
            case spv::OpSelectionMerge:
            case spv::OpLoopMerge:
            case spv::OpMemoryBarrier:
                continue;
            case spv::OpVariable:
                if (count > 4u) values[words[2]] = values.at(words[4]);
                continue;
            case spv::OpAccessChain:
                pointers[words[2]] = words[3];
                break;
            case spv::OpStore: {
                const auto source = values.at(words[2]);
                auto& target = values[words[1]];
                target.resize(size);
                for (std::uint32_t lane = 0; lane < size; ++lane) if (running[lane]) target[lane] = source[lane];
                continue;
            }
            case spv::OpLabel:
                for (std::uint32_t lane = 0; lane < size; ++lane) if (running[lane]) previous[lane] = std::exchange(blocks[lane], words[1]);
                continue;
            case spv::OpBranch:
                for (std::uint32_t lane = 0; lane < size; ++lane) if (running[lane]) next[lane] = labels.at(words[1]);
                continue;
            case spv::OpBranchConditional:
                for (std::uint32_t lane = 0; lane < size; ++lane) if (running[lane]) next[lane] = labels.at(values.at(words[1])[lane][0] ? words[2] : words[3]);
                continue;
            default:
                break;
            }
            auto& result = values[words[2]];
            result.resize(size);
            for (std::uint32_t lane = 0; lane < size; ++lane) {
                if (!running[lane]) continue;
                const auto arg = [&](std::size_t index) -> const Value& { return values.at(words[index]).at(lane); };
                auto& value = result[lane];
                switch (op) {
                case spv::OpConstant: value[0] = words[3]; break;
                case spv::OpConstantTrue: value[0] = 1; break;
                case spv::OpConstantFalse: value[0] = 0; break;
                case spv::OpLoad: value = arg(3); break;
                case spv::OpCopyObject: value = arg(3); break;
                case spv::OpBitwiseAnd: value[0] = arg(3)[0] & arg(4)[0]; break;
                case spv::OpBitwiseOr: value[0] = arg(3)[0] | arg(4)[0]; break;
                case spv::OpBitwiseXor: value[0] = arg(3)[0] ^ arg(4)[0]; break;
                case spv::OpIAdd: value[0] = arg(3)[0] + arg(4)[0]; break;
                case spv::OpIMul: value[0] = arg(3)[0] * arg(4)[0]; break;
                case spv::OpShiftRightLogical: value[0] = arg(3)[0] >> arg(4)[0]; break;
                case spv::OpShiftLeftLogical: value[0] = arg(3)[0] << arg(4)[0]; break;
                case spv::OpINotEqual: value[0] = arg(3)[0] != arg(4)[0]; break;
                case spv::OpIEqual: value[0] = arg(3)[0] == arg(4)[0]; break;
                case spv::OpUDiv: value[0] = arg(3)[0] / arg(4)[0]; break;
                case spv::OpULessThanEqual: value[0] = arg(3)[0] <= arg(4)[0]; break;
                case spv::OpAccessChain: value = arg(4); break;
                case spv::OpAtomicExchange: value[0] = std::exchange(shared.at(pointers.at(words[3])).at(arg(3)[0]), arg(6)[0]); break;
                case spv::OpExtInst:
                    Require(words[4] == GLSLstd450FindILsb || words[4] == GLSLstd450FindUMsb, "unexpected extended instruction in subgroup test");
                    if (arg(5)[0] == 0u) value[0] = 0xffffffffu;
                    else value[0] = words[4] == GLSLstd450FindILsb ? std::countr_zero(arg(5)[0]) : std::bit_width(arg(5)[0]) - 1u;
                    break;
                case spv::OpPhi:
                    for (std::size_t word = 3; word < count; word += 2u) {
                        if (words[word + 1u] == previous[lane]) value = arg(word);
                    }
                    break;
                case spv::OpULessThan: value[0] = arg(3)[0] < arg(4)[0]; break;
                case spv::OpLogicalAnd: value[0] = arg(3)[0] && arg(4)[0]; break;
                case spv::OpLogicalOr: value[0] = arg(3)[0] || arg(4)[0]; break;
                case spv::OpLogicalNot: value[0] = !arg(3)[0]; break;
                case spv::OpSelect: value = arg(3)[0] ? arg(4) : arg(5); break;
                case spv::OpCompositeExtract: value[0] = arg(3).at(words[4]); break;
                case spv::OpVectorExtractDynamic: value[0] = arg(3).at(arg(4)[0]); break;
                case spv::OpCompositeConstruct:
                    for (std::size_t component = 0; component < count - 3u; ++component) value.at(component) = arg(3u + component)[0];
                    break;
                case spv::OpGroupNonUniformBallot:
                    value.fill(0);
                    for (std::uint32_t source = 0; source < size; ++source) {
                        if (running[source] && values.at(words[4])[source][0]) value[source / 32u] |= 1u << (source % 32u);
                    }
                    break;
                case spv::OpGroupNonUniformBallotFindLSB:
                    value[0] = 0xffffffffu;
                    for (std::uint32_t component = 0; component < 4; ++component) {
                        if (arg(4)[component] != 0) {
                            value[0] = component * 32u + std::countr_zero(arg(4)[component]);
                            break;
                        }
                    }
                    break;
                case spv::OpGroupNonUniformShuffle:
                    Require(arg(5)[0] < size, "shuffle escaped the host subgroup");
                    Require(running[arg(5)[0]], "shuffle read a lane that does not execute it");
                    value = values.at(words[4]).at(arg(5)[0]);
                    break;
                default:
                    throw std::runtime_error("unexpected opcode in subgroup test: " + std::to_string(op));
                }
            }
        }
    }

private:
    std::uint32_t size;
    std::unordered_map<std::uint32_t, Lanes> values;
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> shared;
};

void Check(std::uint32_t size, const Value& masks) {
    IrProgram program;
    program.SetWaveSize(32);
    SpirvEmitterState state(program, {});
    state.splitSubgroup = size > 32;
    state.subgroupLocalInvocationIdVariable = state.module.AllocateId();
    SpirvValueEmitContext context(state);
    context.scratchU32Variable = state.module.AllocateId();
    IrValue source(IrOpcode::GetAttribute, IrType::U32, 1);
    IrValue predicate(IrOpcode::GetExec, IrType::Bool, 2);
    IrValue requestedLane(IrOpcode::GetAttribute, IrType::U32, 3);
    IrValue first(IrOpcode::ReadFirstLane, IrType::U32, 4);
    first.AddArgument(&source);
    first.AddArgument(&predicate);
    IrValue read(IrOpcode::ReadLane, IrType::U32, 5);
    read.AddArgument(&source);
    read.AddArgument(&requestedLane);
    IrValue control(IrOpcode::Void, IrType::U32, 6);
    control.SetImmediateU32(0x7c1fu);
    IrValue swizzle(IrOpcode::SwizzleU32, IrType::U32, 7);
    swizzle.AddArgument(&source);
    swizzle.AddArgument(&control);
    swizzle.AddArgument(&predicate);
    IrValue replacement(IrOpcode::Void, IrType::U32, 8);
    replacement.SetImmediateU32(0x12345678u);
    IrValue writeTarget(IrOpcode::Void, IrType::U32, 9);
    writeTarget.SetImmediateU32(7u);
    IrValue write(IrOpcode::WriteLane, IrType::U32, 10);
    write.AddArgument(&replacement);
    write.AddArgument(&writeTarget);
    write.AddArgument(&source);
    const auto sourceId = context.Def(&source);
    const auto predicateId = context.Def(&predicate);
    const auto requestedId = context.Def(&requestedLane);
    const auto logicalId = EmitSubgroupLocalInvocationId(state);
    const auto ballot = context.Ballot(&predicate);
    const auto readFirst = EmitReadFirstLane(context, first);
    const auto readLane = EmitReadLane(context, read);
    const auto active = EmitBallotLaneActiveBool(state, ballot, requestedId);
    const auto quad = EmitDppGroupPermTargetLane(state, logicalId, 0x1bu, 2u);
    const auto quadValue = context.Shuffle(read, 0, quad.lane);
    const auto hardwareActive = EmitSubgroupLaneActiveBool(state, requestedId);
    const auto swizzled = EmitSwizzleU32(context, swizzle);
    const auto written = EmitWriteLane(context, write);
    Subgroup subgroup(size);
    Lanes host(size), sources(size), predicates(size), requested(size);
    for (std::uint32_t lane = 0; lane < size; ++lane) {
        host[lane][0] = lane;
        sources[lane][0] = 0x1000u + lane;
        predicates[lane][0] = (masks[lane / 32u] >> (lane % 32u)) & 1u;
        requested[lane][0] = 31u - lane % 32u;
    }
    subgroup.Set(state.subgroupLocalInvocationIdVariable, host);
    subgroup.Set(sourceId, sources);
    subgroup.Set(predicateId, predicates);
    subgroup.Set(requestedId, requested);
    subgroup.Execute(state.module.Finalize());
    for (std::uint32_t lane = 0; lane < size; ++lane) {
        const auto mask = masks[lane / 32u];
        const auto base = lane / 32u * 32u;
        Require(subgroup.Get(logicalId)[lane][0] == lane % 32u, "lane id escaped its wave32");
        Require(subgroup.Get(ballot)[lane] == Value{mask, 0, 0, 0}, "ballot mixed independent wave32s");
        Require(subgroup.Get(readFirst)[lane][0] == 0x1000u + base + (mask == 0 ? 0u : std::countr_zero(mask)), "readfirstlane read a different wave32");
        Require(subgroup.Get(readLane)[lane][0] == 0x1000u + base + requested[lane][0], "readlane read a different wave32");
        Require(subgroup.Get(active)[lane][0] == ((mask >> requested[lane][0]) & 1u), "source lane activity came from another wave32");
        Require(subgroup.Get(quadValue)[lane][0] == 0x1000u + (lane & ~3u) + 3u - lane % 4u, "DPP quad permutation crossed waves");
        Require(subgroup.Get(hardwareActive)[lane][0] == 1u, "upper wave32 lanes were treated as inactive");
        Require(subgroup.Get(swizzled)[lane][0] == (((mask >> requested[lane][0]) & 1u) != 0 ? 0x1000u + base + requested[lane][0] : 0u), "DS swizzle read another wave32 or ignored source EXEC");
        Require(subgroup.Get(written)[lane][0] == (lane % 32u == 7u ? 0x12345678u : 0x1000u + lane), "writelane missed the upper wave32");
    }
}

void CheckOrderedWriteExchange(std::uint32_t size, const Value& masks) {
    constexpr std::uint32_t WaveDwords = 40;
    const std::uint32_t dwords = size / 32u * WaveDwords;
    IrProgram program;
    program.SetWaveSize(32);
    program.Resources().stage = IrShaderStage::Compute;
    MemoryInfo memory;
    memory.kind = ResourceKind::Lds;
    memory.orderedWriteExchange = true;
    program.Resources().memoryInfo = {memory, memory};
    program.Resources().memoryInfo[1].offset = 4u;
    ShaderComputeInputInfo compute;
    compute.threadsNum[0] = size;
    compute.threadsNum[1] = 1u;
    compute.threadsNum[2] = 1u;
    compute.ldsSizeDwords = dwords;
    compute.hostSubgroupSize = size;
    compute.waveSize = 32u;
    ShaderStageInputInfo input;
    input.compute = &compute;
    SpirvEmitterState state(program, input);
    state.hostSubgroupSize = size;
    state.splitSubgroup = size > 32u;
    state.waveLdsScope = spv::ScopeSubgroup;
    state.waveLdsMemoryBarriers = true;
    state.subgroupLocalInvocationIdVariable = state.module.AllocateId();
    SpirvValueEmitContext context(state);
    IrValue address(IrOpcode::GetAttribute, IrType::U32, 1);
    IrValue firstData(IrOpcode::GetAttribute, IrType::U32, 2);
    IrValue secondData(IrOpcode::GetAttribute, IrType::U32, 3);
    IrValue predicate(IrOpcode::GetExec, IrType::Bool, 4);
    IrValue first(IrOpcode::SharedAtomicSwap32, IrType::U32, 5);
    IrValue second(IrOpcode::SharedAtomicSwap32, IrType::U32, 6);
    for (auto* exchange : {&first, &second}) {
        exchange->AddArgument(&address);
        exchange->AddArgument(exchange == &first ? &firstData : &secondData);
        exchange->AddArgument(&predicate);
        exchange->SetFlags(MemoryFlags{exchange == &first ? 0u : 1u, 0u});
    }
    const auto addressId = context.Def(&address);
    const auto firstDataId = context.Def(&firstData);
    const auto secondDataId = context.Def(&secondData);
    const auto predicateId = context.Def(&predicate);
    EmitLabel(state, state.module.AllocateId());
    Require(IsOrderedWriteExchangePair(state, first, second), "the write exchange pair is not ordered");
    EmitOrderedWriteExchangePair(context, first, second);
    Subgroup subgroup(size);
    Lanes host(size), addresses(size), firstValues(size), secondValues(size), predicates(size);
    std::vector<std::uint32_t> initial(dwords);
    for (std::uint32_t dword = 0; dword < dwords; ++dword) initial[dword] = 0x4000u + dword;
    for (std::uint32_t lane = 0; lane < size; ++lane) {
        host[lane][0] = lane;
        addresses[lane][0] = (lane / 32u * WaveDwords + lane % 32u) * 4u;
        firstValues[lane][0] = 0x1000u + lane;
        secondValues[lane][0] = 0x2000u + lane;
        predicates[lane][0] = (masks[lane / 32u] >> (lane % 32u)) & 1u;
    }
    subgroup.Set(state.subgroupLocalInvocationIdVariable, host);
    subgroup.Set(addressId, addresses);
    subgroup.Set(firstDataId, firstValues);
    subgroup.Set(secondDataId, secondValues);
    subgroup.Set(predicateId, predicates);
    subgroup.SetShared(state.ldsVariable, initial);
    subgroup.Execute(state.module.Finalize());
    auto expected = initial;
    Lanes firstOld(size), secondOld(size);
    for (std::uint32_t lane = 0; lane < size; ++lane) if (predicates[lane][0]) firstOld[lane][0] = std::exchange(expected[addresses[lane][0] / 4u], firstValues[lane][0]);
    for (std::uint32_t lane = 0; lane < size; ++lane) if (predicates[lane][0]) secondOld[lane][0] = std::exchange(expected[addresses[lane][0] / 4u + 1u], secondValues[lane][0]);
    const std::string where = " in a " + std::to_string(size) + "-lane subgroup, lane ";
    for (std::uint32_t lane = 0; lane < size; ++lane) {
        Require(subgroup.Get(context.Def(&first))[lane][0] == firstOld[lane][0], ("the first write exchange returned a wrong value" + where + std::to_string(lane)).c_str());
        Require(subgroup.Get(context.Def(&second))[lane][0] == secondOld[lane][0], ("the second write exchange returned a wrong value" + where + std::to_string(lane)).c_str());
    }
    Require(subgroup.GetShared(state.ldsVariable) == expected, "the write exchanges of independent wave32s left wrong LDS contents");
}

void CheckOrderedWriteExchangeFaults(const std::array<std::uint32_t, 2>& masks, const std::array<std::uint32_t, 2>& faults) {
    constexpr std::uint32_t HostLanes = 32;
    constexpr std::uint32_t Dwords = 80;
    IrProgram program;
    program.SetWaveSize(64);
    program.Resources().stage = IrShaderStage::Compute;
    MemoryInfo memory;
    memory.kind = ResourceKind::Lds;
    memory.orderedWriteExchange = true;
    program.Resources().memoryInfo = {memory, memory};
    program.Resources().memoryInfo[1].offset = 4u;
    ShaderComputeInputInfo compute;
    compute.threadsNum[0] = 128u;
    compute.threadsNum[1] = 1u;
    compute.threadsNum[2] = 1u;
    compute.ldsSizeDwords = Dwords;
    compute.hostSubgroupSize = HostLanes;
    compute.waveSize = 64u;
    ShaderStageInputInfo input;
    input.compute = &compute;
    SpirvEmitterState state(program, input);
    state.hostSubgroupSize = HostLanes;
    state.laneCount = 2u;
    state.waveLdsScope = spv::ScopeSubgroup;
    state.waveLdsMemoryBarriers = true;
    state.bdaFaultMasksWrites = true;
    state.subgroupLocalInvocationIdVariable = state.module.AllocateId();
    for (auto& variable : state.bdaFaultedVariables) variable = state.module.AllocateId();
    SpirvValueEmitContext lower(state);
    SpirvValueEmitContext upper(state);
    lower.otherHalf = &upper;
    upper.otherHalf = &lower;
    IrValue address(IrOpcode::GetAttribute, IrType::U32, 1);
    IrValue firstData(IrOpcode::GetAttribute, IrType::U32, 2);
    IrValue secondData(IrOpcode::GetAttribute, IrType::U32, 3);
    IrValue predicate(IrOpcode::GetExec, IrType::Bool, 4);
    IrValue first(IrOpcode::SharedAtomicSwap32, IrType::U32, 5);
    IrValue second(IrOpcode::SharedAtomicSwap32, IrType::U32, 6);
    for (auto* exchange : {&first, &second}) {
        exchange->AddArgument(&address);
        exchange->AddArgument(exchange == &first ? &firstData : &secondData);
        exchange->AddArgument(&predicate);
        exchange->SetFlags(MemoryFlags{exchange == &first ? 0u : 1u, 0u});
    }
    const std::array<SpirvValueEmitContext*, 2> halves{&lower, &upper};
    Subgroup subgroup(HostLanes);
    std::vector<std::uint32_t> initial(Dwords);
    for (std::uint32_t dword = 0; dword < Dwords; ++dword) initial[dword] = 0x4000u + dword;
    auto expected = initial;
    std::array<Lanes, 2> firstOld{Lanes(HostLanes), Lanes(HostLanes)};
    auto secondOld = firstOld;
    const auto swaps = [&](std::uint32_t half, std::uint32_t lane) { return ((masks[half] & ~faults[half]) >> lane & 1u) != 0u; };
    Lanes host(HostLanes);
    for (std::uint32_t lane = 0; lane < HostLanes; ++lane) host[lane][0] = lane;
    subgroup.Set(state.subgroupLocalInvocationIdVariable, host);
    for (std::uint32_t half = 0; half < 2u; ++half) {
        Lanes addresses(HostLanes), firstValues(HostLanes), secondValues(HostLanes), predicates(HostLanes), faulted(HostLanes);
        for (std::uint32_t lane = 0; lane < HostLanes; ++lane) {
            const auto guestLane = half * HostLanes + lane;
            addresses[lane][0] = guestLane * 4u;
            firstValues[lane][0] = 0x1000u + guestLane;
            secondValues[lane][0] = 0x2000u + guestLane;
            predicates[lane][0] = (masks[half] >> lane) & 1u;
            faulted[lane][0] = (faults[half] >> lane) & 1u;
            if (swaps(half, lane)) firstOld[half][lane][0] = std::exchange(expected[guestLane], firstValues[lane][0]);
        }
        subgroup.Set(halves[half]->Def(&address), addresses);
        subgroup.Set(halves[half]->Def(&firstData), firstValues);
        subgroup.Set(halves[half]->Def(&secondData), secondValues);
        subgroup.Set(halves[half]->Def(&predicate), predicates);
        subgroup.Set(state.bdaFaultedVariables[half], faulted);
    }
    for (std::uint32_t half = 0; half < 2u; ++half) {
        for (std::uint32_t lane = 0; lane < HostLanes; ++lane) {
            const auto guestLane = half * HostLanes + lane;
            if (swaps(half, lane)) secondOld[half][lane][0] = std::exchange(expected[guestLane + 1u], 0x2000u + guestLane);
        }
    }
    EmitLabel(state, state.module.AllocateId());
    Require(IsOrderedWriteExchangePair(state, first, second), "the split wave64 write exchange pair is not ordered");
    EmitOrderedWriteExchangePair(lower, first, second);
    subgroup.SetShared(state.ldsVariable, initial);
    subgroup.Execute(state.module.Finalize());
    for (std::uint32_t half = 0; half < 2u; ++half) {
        for (std::uint32_t lane = 0; lane < HostLanes; ++lane) {
            const std::string where = " with a faulted wave64 half, lane " + std::to_string(half * HostLanes + lane);
            Require(subgroup.Get(halves[half]->Def(&first))[lane][0] == firstOld[half][lane][0], ("the first write exchange returned a wrong value" + where).c_str());
            Require(subgroup.Get(halves[half]->Def(&second))[lane][0] == secondOld[half][lane][0], ("the second write exchange returned a wrong value" + where).c_str());
        }
    }
    Require(subgroup.GetShared(state.ldsVariable) == expected, "the write exchanges with a faulted wave64 half left wrong LDS contents");
}

}

int main() {
    try {
        for (std::uint32_t size : {32u, 64u, 128u}) {
            for (const Value& masks : {Value{0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu}, Value{1, 0x80000000u, 0x100, 0x4000}, Value{0x55555555u, 0xaaaaaaaau, 0x12345678u, 0xfedcba98u}, Value{0, 1, 0, 0x80000000u}, Value{1, 0, 0x80000000u, 0}, Value{0, 0, 0, 0}}) {
                Check(size, masks);
                CheckOrderedWriteExchange(size, masks);
            }
        }
        for (const auto& faults : {std::array{0u, 0u}, std::array{0xffffffffu, 0u}, std::array{0u, 0xffffffffu}, std::array{0x0000ff01u, 0x80f00000u}, std::array{0xffffffffu, 0xffffffffu}}) {
            CheckOrderedWriteExchangeFaults({0xffffffffu, 0xffffffffu}, faults);
            CheckOrderedWriteExchangeFaults({0x55555555u, 0xfedcba98u}, faults);
        }
        std::puts("wave32 wide subgroup tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
