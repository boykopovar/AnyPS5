#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Groups = 128;
constexpr std::uint32_t MaxThreads = 256;
constexpr std::uint32_t Planes = 4;
constexpr std::uint32_t PlaneDwords = MaxThreads;
constexpr std::uint32_t GroupDwords = Planes * PlaneDwords;
constexpr std::uint32_t Inactive = 0x80000000u;
constexpr std::uint32_t Untouched = 0xdeadbeefu;
constexpr std::uint32_t WorkgroupLdsDwords = MaxThreads;
constexpr std::uint32_t DeviceMemoryLdsDwords = 16384;

alignas(256) std::array<std::uint32_t, Groups * GroupDwords> Input{};
alignas(256) std::array<std::uint32_t, Groups * GroupDwords> Output{};

struct alignas(256) Program {
    std::array<std::uint32_t, 64> words{};
};

struct Operation {
    const char* name;
    std::uint32_t opcode;
    bool wide;
    std::uint32_t offset1 = 0;
    std::uint32_t secondDwords = 0;
};

constexpr std::array<Operation, 19> Operations{{
    {"ds_add_rtn_u32", 0x20u, false},
    {"ds_sub_rtn_u32", 0x21u, false},
    {"ds_rsub_rtn_u32", 0x22u, false},
    {"ds_inc_rtn_u32", 0x23u, false},
    {"ds_dec_rtn_u32", 0x24u, false},
    {"ds_min_rtn_i32", 0x25u, false},
    {"ds_max_rtn_i32", 0x26u, false},
    {"ds_min_rtn_u32", 0x27u, false},
    {"ds_max_rtn_u32", 0x28u, false},
    {"ds_and_rtn_b32", 0x29u, false},
    {"ds_or_rtn_b32", 0x2au, false},
    {"ds_xor_rtn_b32", 0x2bu, false},
    {"ds_mskor_rtn_b32", 0x2cu, false},
    {"ds_wrxchg_rtn_b32", 0x2du, false},
    {"ds_wrxchg2_rtn_b32", 0x2eu, false, 8u, 8u},
    {"ds_wrxchg2st64_rtn_b32", 0x2fu, false, 1u, 64u},
    {"ds_cmpst_rtn_b32", 0x30u, false},
    {"ds_wrap_rtn_b32", 0x34u, false},
    {"ds_add_rtn_u64", 0x60u, true},
}};

constexpr Program AtomicProgram(std::uint32_t opcode, std::uint32_t offset1, std::uint32_t waveSize, bool masked) {
    const bool wave64 = waveSize == 64u;
    constexpr std::uint32_t Nop = 0xbf800000u;
    const std::array<std::uint32_t, 37> body{
        0x340a0082u,
        0x8f098c08u,
        0xe0301000u, 0x09000105u,
        0xe0301400u, 0x09000205u,
        0xe0301800u, 0x09000305u,
        0xe0301c00u, 0x09000405u,
        0x7e0c02ffu, Untouched,
        0x7e0e0280u,
        0xbf8c3f70u,
        0xd8340000u, 0x00000405u,
        0xbf8cc07fu,
        0xbf8a0000u,
        masked ? 0x7d060280u : Nop,
        !masked ? Nop : wave64 ? 0xbe8a246au : 0xbe8a3c6au,
        0x34020282u,
        0xd8000000u | (opcode << 18u) | (offset1 << 8u), 0x06030201u,
        !masked ? Nop : wave64 ? 0xbefe040au : 0xbefe030au,
        0xbf8cc07fu,
        0xbf8a0000u,
        0xd8d80000u, 0x08000005u,
        0xbf8cc07fu,
        0xe0701000u, 0x09010605u,
        0xe0701400u, 0x09010805u,
        0xe0701800u, 0x09010705u,
        0xbf810000u,
    };
    Program program;
    for (std::size_t index = 0; index < body.size(); ++index) program.words[index] = body[index];
    for (std::size_t index = body.size(); index < program.words.size(); ++index) program.words[index] = 0xbf810000u;
    return program;
}

constexpr std::array<std::uint32_t, 2> WaveSizes{64u, 32u};

constexpr std::size_t ProgramsPerWave = Operations.size() + 1u;

constexpr std::array<Program, ProgramsPerWave * WaveSizes.size()> BuildPrograms() {
    std::array<Program, ProgramsPerWave * WaveSizes.size()> programs{};
    for (std::size_t wave = 0; wave < WaveSizes.size(); ++wave) {
        for (std::size_t operation = 0; operation < Operations.size(); ++operation) programs[wave * ProgramsPerWave + operation] = AtomicProgram(Operations[operation].opcode, Operations[operation].offset1, WaveSizes[wave], true);
        programs[wave * ProgramsPerWave + Operations.size()] = AtomicProgram(Operations[0].opcode, 0u, WaveSizes[wave], false);
    }
    return programs;
}

alignas(256) constexpr std::array<Program, ProgramsPerWave * WaveSizes.size()> Programs = BuildPrograms();

const Program& ProgramFor(std::size_t operation, std::uint32_t waveSize) {
    return Programs[(waveSize == 64u ? 0u : 1u) * ProgramsPerWave + operation];
}

const Program& UnmaskedAdd(std::uint32_t waveSize) {
    return ProgramFor(Operations.size(), waveSize);
}

std::uint32_t Mix(std::uint32_t value) {
    value ^= value >> 16u;
    value *= 0x7feb352du;
    value ^= value >> 15u;
    value *= 0x846ca68bu;
    value ^= value >> 16u;
    return value;
}

std::uint32_t Random(std::uint32_t group, std::uint32_t thread, std::uint32_t salt) {
    return Mix(group * 0x9e3779b9u + thread * 0x85ebca6bu + salt * 0xc2b2ae35u + 0x27d4eb2fu);
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::uint32_t& At(std::array<std::uint32_t, Groups * GroupDwords>& data, std::uint32_t group, std::uint32_t plane, std::uint32_t thread) {
    return data[group * GroupDwords + plane * PlaneDwords + thread];
}

struct Lane {
    std::uint32_t address = 0;
    std::uint32_t data0 = 0;
    std::uint32_t data1 = 0;
    std::uint32_t init = 0;
    bool active = true;
};

ShaderRecompiler::SharedSpirv Dispatch(AgcDriver::VulkanDevice& device, const Program& program, std::uint32_t waveSize, std::uint32_t threads, const ShaderRecompiler::SpirvTarget& target, std::uint32_t ldsDwords, const std::function<Lane(std::uint32_t, std::uint32_t)>& lane) {
    Input.fill(0u);
    Output.fill(0xfeedfaceu);
    for (std::uint32_t group = 0; group < Groups; ++group) {
        for (std::uint32_t thread = 0; thread < threads; ++thread) {
            const auto values = lane(group, thread);
            At(Input, group, 0, thread) = values.address | (values.active ? 0u : Inactive);
            At(Input, group, 1, thread) = values.data0;
            At(Input, group, 2, thread) = values.data1;
            At(Input, group, 3, thread) = values.init;
        }
    }
    std::vector<std::uint32_t> userData(8, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const std::span<const std::uint32_t> code(program.words);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{threads, 1, 1}, ldsDwords, {true, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {waveSize, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, Groups, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    return result.spirv;
}

std::string Join(std::span<const std::uint32_t> values) {
    std::string text;
    for (std::size_t index = 0; index < values.size(); ++index) text += std::to_string(values[index]) + (index + 1 < values.size() ? "," : "");
    return text;
}

std::uint32_t MeasureOrder(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, std::uint32_t waveSize, std::uint32_t threads, bool masked, const char* label) {
    Dispatch(device, masked ? ProgramFor(0, waveSize) : UnmaskedAdd(waveSize), waveSize, threads, target, WorkgroupLdsDwords, [&](std::uint32_t, std::uint32_t thread) {
        return Lane{(thread / waveSize) * waveSize, 1u, 0u, 0u, true};
    });
    std::uint32_t waves = 0;
    std::uint32_t ordered = 0;
    std::uint32_t halves = 0;
    std::map<std::vector<std::uint32_t>, std::uint32_t> maps;
    for (std::uint32_t group = 0; group < Groups; ++group) {
        for (std::uint32_t wave = 0; wave < threads / waveSize; ++wave) {
            std::vector<std::uint32_t> ranks(waveSize);
            for (std::uint32_t lane = 0; lane < waveSize; ++lane) ranks[lane] = At(Output, group, 0, wave * waveSize + lane);
            ++waves;
            bool inOrder = true;
            bool halfOrder = true;
            for (std::uint32_t lane = 0; lane < waveSize; ++lane) {
                inOrder = inOrder && ranks[lane] == lane;
                halfOrder = halfOrder && (ranks[lane] < 32u) == (lane < 32u);
            }
            ordered += inOrder ? 1u : 0u;
            halves += halfOrder ? 1u : 0u;
            ++maps[ranks];
        }
    }
    std::printf("%s: same-address ds_add_rtn_u32%s, wave%u, %u threads: %u waves, %u in lane order", label, masked ? " under an EXEC mask" : "", waveSize, threads, waves, ordered);
    if (waveSize == 64u) std::printf(", %u with lanes 0-31 ranked before lanes 32-63", halves);
    std::printf(", %zu distinct lane-to-rank maps\n", maps.size());
    std::vector<std::pair<std::uint32_t, const std::vector<std::uint32_t>*>> common;
    for (const auto& [ranks, count] : maps) common.emplace_back(count, &ranks);
    std::sort(common.begin(), common.end(), [](const auto& left, const auto& right) { return left.first > right.first; });
    for (std::size_t index = 0; index < std::min<std::size_t>(common.size(), 3u); ++index) std::printf("  %u waves: %s\n", common[index].first, Join(*common[index].second).c_str());
    return waves - ordered;
}

std::uint32_t CheckRanks(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, const char* label) {
    constexpr std::uint32_t Digits = 16;
    const auto digit = [](std::uint32_t group, std::uint32_t thread) { return Random(group, thread, 1u) % Digits; };
    Dispatch(device, UnmaskedAdd(64u), 64u, MaxThreads, target, WorkgroupLdsDwords, [&](std::uint32_t group, std::uint32_t thread) {
        return Lane{digit(group, thread), 1u << (8u * (thread / 64u)), 0u, 0u, true};
    });
    std::uint32_t wrong = 0;
    std::uint32_t wrongTotals = 0;
    for (std::uint32_t group = 0; group < Groups; ++group) {
        std::array<std::array<std::uint32_t, Digits>, 4> counts{};
        for (std::uint32_t thread = 0; thread < MaxThreads; ++thread) {
            const auto wave = thread / 64u;
            const auto key = digit(group, thread);
            const auto rank = (At(Output, group, 0, thread) >> (8u * wave)) & 0xffu;
            wrong += rank == counts[wave][key] ? 0u : 1u;
            ++counts[wave][key];
        }
        for (std::uint32_t key = 0; key < Digits; ++key) {
            std::uint32_t total = 0;
            for (std::uint32_t wave = 0; wave < 4u; ++wave) total |= counts[wave][key] << (8u * wave);
            wrongTotals += At(Output, group, 1, key) == total ? 0u : 1u;
        }
    }
    std::printf("%s: byte-packed per-wave ranks, wave64, %u threads, %u digits: %u of %u lanes ranked out of lane order, %u of %u digit totals wrong\n", label, MaxThreads, Digits, wrong, Groups * MaxThreads, wrongTotals, Groups * Digits);
    return wrong + wrongTotals;
}

std::uint64_t Apply(std::uint32_t opcode, std::uint64_t old, std::uint32_t data0, std::uint32_t data1) {
    const auto low = static_cast<std::uint32_t>(old);
    const auto signedLow = static_cast<std::int32_t>(low);
    const auto signedData = static_cast<std::int32_t>(data0);
    switch (opcode) {
    case 0x20u: return low + data0;
    case 0x21u: return low - data0;
    case 0x22u: return data0 - low;
    case 0x23u: return low >= data0 ? 0u : low + 1u;
    case 0x24u: return low == 0u || low > data0 ? data0 : low - 1u;
    case 0x25u: return static_cast<std::uint32_t>(std::min(signedLow, signedData));
    case 0x26u: return static_cast<std::uint32_t>(std::max(signedLow, signedData));
    case 0x27u: return std::min(low, data0);
    case 0x28u: return std::max(low, data0);
    case 0x29u: return low & data0;
    case 0x2au: return low | data0;
    case 0x2bu: return low ^ data0;
    case 0x2cu: return (low & ~data0) | data1;
    case 0x2du: return data0;
    case 0x30u: return low == data0 ? data1 : low;
    case 0x34u: return low >= data0 ? low - data0 : low + data1;
    case 0x60u: return old + ((static_cast<std::uint64_t>(data1) << 32u) | data0);
    default: throw std::runtime_error("lds atomic lane order: no reference for opcode " + std::to_string(opcode));
    }
}

Lane OperationLane(const Operation& operation, std::uint32_t waveSize, std::uint32_t group, std::uint32_t thread) {
    const auto wave = thread / waveSize;
    const auto pick = Random(group, thread, 2u);
    Lane lane;
    lane.address = (operation.secondDwords == 64u ? wave * 8u : wave * waveSize) + (operation.wide ? 2u * (pick % 4u) : pick % 8u);
    lane.active = Random(group, thread, 3u) % 8u != 0u;
    lane.data0 = Random(group, thread, 4u);
    lane.data1 = Random(group, thread, 5u);
    lane.init = Random(group, thread, 6u);
    switch (operation.opcode) {
    case 0x23u:
    case 0x24u:
        lane.init %= 24u;
        lane.data0 %= 28u;
        break;
    case 0x29u:
        lane.init = 0xffffffffu;
        lane.data0 = ~(1u << (lane.data0 % 32u));
        break;
    case 0x2au:
        lane.init = 0u;
        lane.data0 = 1u << (lane.data0 % 32u);
        break;
    case 0x30u:
        lane.init = 0u;
        lane.data0 %= 4u;
        lane.data1 = lane.data0 + 1u;
        break;
    case 0x34u:
        lane.init %= 32u;
        lane.data0 = 1u + lane.data0 % 40u;
        lane.data1 %= 8u;
        break;
    default:
        break;
    }
    return lane;
}

struct Mismatches {
    std::uint32_t order = 0;
    std::uint32_t broken = 0;

    std::uint32_t Total() const { return order + broken; }
};

bool FinalValueIgnoresOrder(std::uint32_t opcode) {
    return opcode == 0x20u || opcode == 0x21u || (opcode >= 0x25u && opcode <= 0x2bu) || opcode == 0x60u;
}

Mismatches CheckOperation(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, std::size_t index, std::uint32_t waveSize, std::uint32_t ldsDwords, const std::string& label) {
    const auto& operation = Operations[index];
    Dispatch(device, ProgramFor(index, waveSize), waveSize, MaxThreads, target, ldsDwords, [&](std::uint32_t group, std::uint32_t thread) { return OperationLane(operation, waveSize, group, thread); });
    std::uint32_t wrongReturns = 0;
    std::uint32_t wrongValues = 0;
    std::uint32_t wrongMemory = 0;
    std::string example;
    for (std::uint32_t group = 0; group < Groups; ++group) {
        std::array<std::uint32_t, MaxThreads> memory{};
        for (std::uint32_t thread = 0; thread < MaxThreads; ++thread) memory[thread] = OperationLane(operation, waveSize, group, thread).init;
        for (std::uint32_t thread = 0; thread < MaxThreads; ++thread) {
            const auto lane = OperationLane(operation, waveSize, group, thread);
            std::uint32_t expectedLow = Untouched;
            std::uint32_t expectedHigh = 0u;
            if (lane.active && operation.secondDwords != 0u) {
                expectedLow = std::exchange(memory[lane.address], lane.data0);
                expectedHigh = std::exchange(memory[lane.address + operation.secondDwords], lane.data1);
            } else if (lane.active) {
                const std::uint64_t old = memory[lane.address] | (operation.wide ? static_cast<std::uint64_t>(memory[lane.address + 1u]) << 32u : 0u);
                const auto next = Apply(operation.opcode, old, lane.data0, lane.data1);
                memory[lane.address] = static_cast<std::uint32_t>(next);
                if (operation.wide) memory[lane.address + 1u] = static_cast<std::uint32_t>(next >> 32u);
                expectedLow = static_cast<std::uint32_t>(old);
                expectedHigh = static_cast<std::uint32_t>(old >> 32u);
            }
            const bool second = operation.wide || operation.secondDwords != 0u;
            const bool same = At(Output, group, 0, thread) == expectedLow && (!second || !lane.active || At(Output, group, 2, thread) == expectedHigh);
            if (!same && example.empty()) {
                char text[160];
                std::snprintf(text, sizeof(text), " (group %u lane %u returned 0x%08x, expected 0x%08x)", group, thread, At(Output, group, 0, thread), expectedLow);
                example = text;
            }
            if (!same) ++(lane.active ? wrongReturns : wrongValues);
        }
        for (std::uint32_t thread = 0; thread < MaxThreads; ++thread) wrongMemory += At(Output, group, 1, thread) == memory[thread] ? 0u : 1u;
    }
    std::printf("%s: %s, wave%u, %u threads: %u of %u returns and %u of %u final LDS dwords differ from lane order%s\n", label.c_str(), operation.name, waveSize, MaxThreads, wrongReturns + wrongValues, Groups * MaxThreads, wrongMemory, Groups * MaxThreads, example.c_str());
    if (FinalValueIgnoresOrder(operation.opcode)) return {wrongReturns, wrongValues + wrongMemory};
    return {wrongReturns + wrongMemory, wrongValues};
}

constexpr std::uint32_t WrxchgRtnB32 = 0x2du;

constexpr Program SwapPairProgram(std::uint32_t waveSize) {
    auto program = AtomicProgram(WrxchgRtnB32, 0u, waveSize, true);
    for (std::size_t index = program.words.size() - 1u; index >= 25u; --index) program.words[index] = program.words[index - 2u];
    program.words[23] = 0xd8000000u | (WrxchgRtnB32 << 18u);
    program.words[24] = 0x07000301u;
    return program;
}

constexpr Program BranchedSwapPairProgram(std::uint32_t waveSize) {
    auto program = SwapPairProgram(waveSize);
    for (std::size_t index = program.words.size() - 1u; index > 20u; --index) program.words[index] = program.words[index - 1u];
    program.words[20] = 0xbf880005u;
    return program;
}

alignas(256) constexpr std::array<Program, 4> SwapPairPrograms{SwapPairProgram(64u), SwapPairProgram(32u), BranchedSwapPairProgram(64u), BranchedSwapPairProgram(32u)};

std::uint32_t SwapPatterns(std::uint32_t waveSize) {
    return waveSize == 64u ? 13u : 9u;
}

bool SwapActive(std::uint32_t pattern, std::uint32_t waveSize, std::uint32_t group, std::uint32_t thread) {
    const auto lane = thread % waveSize;
    switch (pattern) {
    case 0: return true;
    case 1: return lane % 2u == 0u;
    case 2: return lane % 2u == 1u;
    case 3: return lane == 0u || lane == waveSize - 1u;
    case 4: return lane == waveSize - 1u;
    case 5: return lane >= 8u && lane < 16u;
    case 6: return Random(group, thread, 7u) % 2u == 0u;
    case 7: return Random(group, thread, 7u) % 8u == 0u;
    case 8: return lane % 3u == 0u;
    case 9: return lane < 32u;
    case 10: return lane >= 32u;
    case 11: return lane == 31u || lane == 32u;
    default: return lane == 0u || lane == 63u;
    }
}

Lane SwapLane(std::uint32_t waveSize, std::uint32_t threads, std::uint32_t repeat, std::uint32_t group, std::uint32_t thread) {
    const auto wave = thread / waveSize;
    const auto pattern = (group * (threads / waveSize) + wave + repeat) % SwapPatterns(waveSize);
    const auto data0 = 0x80000000u | (group << 12u) | (thread << 1u);
    return Lane{wave * waveSize, data0, data0 | 1u, 0x7f000000u | (group << 12u) | thread, SwapActive(pattern, waveSize, group, thread)};
}

struct SwapWave {
    std::vector<bool> active;
    std::vector<std::uint32_t> data0;
    std::vector<std::uint32_t> data1;
    std::vector<std::uint32_t> first;
    std::vector<std::uint32_t> second;
    std::uint32_t init = 0;
    std::uint32_t final = 0;
};

enum class SwapChain { InOrder, Reordered, Broken };

std::pair<SwapChain, std::vector<std::uint32_t>> ClassifySwapChain(const SwapWave& wave) {
    std::vector<std::uint32_t> lanes;
    for (std::uint32_t lane = 0; lane < wave.active.size(); ++lane) {
        if (wave.active[lane]) lanes.push_back(lane);
        else if (wave.first[lane] != Untouched || wave.second[lane] != 0u) return {SwapChain::Broken, {}};
    }
    std::vector<std::uint32_t> order;
    std::vector<std::uint32_t> served(wave.active.size(), 0u);
    auto value = wave.init;
    for (std::size_t step = 0; step < 2u * lanes.size(); ++step) {
        std::uint32_t next = 0;
        std::uint32_t matches = 0;
        for (const auto lane : lanes) {
            if (served[lane] < 2u && (served[lane] == 0u ? wave.first : wave.second)[lane] == value) {
                next = lane;
                ++matches;
            }
        }
        if (matches != 1u) return {SwapChain::Broken, {}};
        value = (served[next]++ == 0u ? wave.data0 : wave.data1)[next];
        order.push_back(next);
    }
    if (wave.final != value) return {SwapChain::Broken, {}};
    auto ascending = lanes;
    ascending.insert(ascending.end(), lanes.begin(), lanes.end());
    return {order == ascending ? SwapChain::InOrder : SwapChain::Reordered, order};
}

SwapWave SimulatedSwapWave(std::uint32_t size, const std::vector<std::uint32_t>& order) {
    SwapWave wave;
    wave.init = 100u;
    wave.active.assign(size, false);
    wave.first.assign(size, Untouched);
    wave.second.assign(size, 0u);
    for (std::uint32_t lane = 0; lane < size; ++lane) {
        wave.data0.push_back(0x1000u + 2u * lane);
        wave.data1.push_back(0x1001u + 2u * lane);
    }
    auto value = wave.init;
    for (const auto lane : order) {
        wave.active[lane] = true;
        wave.first[lane] = std::exchange(value, wave.data0[lane]);
    }
    for (const auto lane : order) wave.second[lane] = std::exchange(value, wave.data1[lane]);
    wave.final = value;
    return wave;
}

void CheckSwapChainClassifier() {
    Require(ClassifySwapChain(SimulatedSwapWave(8u, {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u})).first == SwapChain::InOrder, "lds atomic lane order: the swap chain check rejects a chain in lane order");
    Require(ClassifySwapChain(SimulatedSwapWave(8u, {1u, 4u, 6u})).first == SwapChain::InOrder, "lds atomic lane order: the swap chain check rejects a masked chain in lane order");
    Require(ClassifySwapChain(SimulatedSwapWave(8u, {})).first == SwapChain::InOrder, "lds atomic lane order: the swap chain check rejects a wave with no active lane");
    Require(ClassifySwapChain(SimulatedSwapWave(8u, {7u, 6u, 5u, 4u, 3u, 2u, 1u, 0u})).first == SwapChain::Reordered, "lds atomic lane order: the swap chain check accepts a descending chain");
    Require(ClassifySwapChain(SimulatedSwapWave(8u, {0u, 2u, 1u, 3u})).first == SwapChain::Reordered, "lds atomic lane order: the swap chain check accepts two swapped rounds");
    auto interleaved = SimulatedSwapWave(8u, {0u, 1u});
    interleaved.second[0] = interleaved.data0[0];
    interleaved.first[1] = interleaved.data1[0];
    interleaved.second[1] = interleaved.data0[1];
    Require(ClassifySwapChain(interleaved).first == SwapChain::Reordered, "lds atomic lane order: the swap chain check does not report a lane that ran both of its swaps first as another order");
    auto duplicated = SimulatedSwapWave(8u, {0u, 1u, 2u, 3u});
    duplicated.first[1] = duplicated.first[0];
    Require(ClassifySwapChain(duplicated).first == SwapChain::Broken, "lds atomic lane order: the swap chain check accepts a duplicated return");
    auto lost = SimulatedSwapWave(8u, {0u, 1u, 2u, 3u});
    lost.final = lost.data1[2];
    Require(ClassifySwapChain(lost).first == SwapChain::Broken, "lds atomic lane order: the swap chain check accepts a lost final update");
}

Mismatches CheckSwapChain(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, std::uint32_t waveSize, std::uint32_t threads, std::uint32_t ldsDwords, bool branched, const std::string& label) {
    constexpr std::uint32_t Repeats = 8;
    const auto& program = SwapPairPrograms[(branched ? 2u : 0u) + (waveSize == 64u ? 0u : 1u)];
    std::uint32_t skipped = 0;
    std::uint32_t waves = 0;
    std::uint32_t inOrder = 0;
    std::uint32_t reordered = 0;
    std::uint32_t broken = 0;
    std::uint32_t rounds = 0;
    std::string example;
    for (std::uint32_t repeat = 0; repeat < Repeats; ++repeat) {
        Dispatch(device, program, waveSize, threads, target, ldsDwords, [&](std::uint32_t group, std::uint32_t thread) { return SwapLane(waveSize, threads, repeat, group, thread); });
        for (std::uint32_t group = 0; group < Groups; ++group) {
            for (std::uint32_t base = 0; base < threads; base += waveSize) {
                SwapWave wave;
                wave.init = SwapLane(waveSize, threads, repeat, group, base).init;
                wave.final = At(Output, group, 1, base);
                bool others = true;
                for (std::uint32_t lane = 0; lane < waveSize; ++lane) {
                    const auto values = SwapLane(waveSize, threads, repeat, group, base + lane);
                    wave.active.push_back(values.active);
                    wave.data0.push_back(values.data0);
                    wave.data1.push_back(values.data1);
                    wave.first.push_back(At(Output, group, 0, base + lane));
                    wave.second.push_back(At(Output, group, 2, base + lane));
                    rounds += values.active ? 2u : 0u;
                    others = others && (lane == 0u || At(Output, group, 1, base + lane) == values.init);
                }
                const auto [chain, order] = ClassifySwapChain(wave);
                ++waves;
                skipped += std::find(wave.active.begin(), wave.active.end(), true) == wave.active.end() ? 1u : 0u;
                if (!others || chain == SwapChain::Broken) {
                    ++broken;
                    if (example.empty()) example = " (first broken chain: group " + std::to_string(group) + " wave " + std::to_string(base / waveSize) + ")";
                } else if (chain == SwapChain::Reordered) {
                    ++reordered;
                    if (example.empty()) example = " (first reordered chain: group " + std::to_string(group) + " wave " + std::to_string(base / waveSize) + " ran lanes " + Join(order) + ")";
                } else {
                    ++inOrder;
                }
            }
        }
    }
    std::printf("%s: two ds_wrxchg_rtn_b32 on one dword per wave under %u EXEC patterns%s, wave%u, %u threads, %u dispatches: %u waves (%u same-address swaps, %u waves with no active lane), %u chains in lane order, %u valid chains in another order, %u broken chains%s\n", label.c_str(), SwapPatterns(waveSize), branched ? " behind s_and_saveexec and s_cbranch_execz" : "", waveSize, threads, Repeats, waves, rounds, skipped, inOrder, reordered, broken, example.c_str());
    return {reordered, broken};
}

bool OrdersLanes(std::uint32_t opcode, std::uint32_t waveSize, const ShaderRecompiler::SpirvTarget& target) {
    if (waveSize != 32u || target.subgroupSize <= 32u) return true;
    const bool arithmetic = std::ranges::find(target.supportedCapabilities, static_cast<std::uint32_t>(spv::CapabilityGroupNonUniformArithmetic)) != target.supportedCapabilities.end();
    return arithmetic && (opcode == 0x20u || opcode == 0x21u);
}

struct Tally {
    std::uint32_t failures = 0;
    std::uint32_t split = 0;

    void Count(const Mismatches& mismatches, bool ordered) {
        if (mismatches.broken != 0u || (ordered && mismatches.order != 0u)) ++failures;
        else if (mismatches.order != 0u) ++split;
    }
};

void CheckTally() {
    const std::array<std::uint32_t, 1> arithmetic{spv::CapabilityGroupNonUniformArithmetic};
    ShaderRecompiler::SpirvTarget narrow{};
    narrow.subgroupSize = 32u;
    ShaderRecompiler::SpirvTarget wide{};
    wide.subgroupSize = 64u;
    Require(OrdersLanes(WrxchgRtnB32, 32u, narrow) && OrdersLanes(WrxchgRtnB32, 64u, wide), "lds atomic lane order: lane order is not required where one subgroup holds no other wave");
    Require(!OrdersLanes(0x20u, 32u, wide), "lds atomic lane order: wave32 ds_add_rtn_u32 must be ordered on 64-lane subgroups without subgroup arithmetic");
    wide.supportedCapabilities = arithmetic;
    Require(OrdersLanes(0x20u, 32u, wide) && OrdersLanes(0x21u, 32u, wide), "lds atomic lane order: an aggregated wave32 add or subtract out of lane order on 64-lane subgroups is not a failure");
    Require(!OrdersLanes(WrxchgRtnB32, 32u, wide) && !OrdersLanes(0x27u, 32u, wide), "lds atomic lane order: a per-lane wave32 atomic must be ordered on 64-lane subgroups");
    Tally tally;
    tally.Count({1u, 0u}, false);
    Require(tally.failures == 0u && tally.split == 1u, "lds atomic lane order: a permitted host order counts as a failure");
    tally.Count({1u, 0u}, true);
    tally.Count({0u, 1u}, false);
    tally.Count({0u, 0u}, true);
    Require(tally.failures == 2u && tally.split == 1u, "lds atomic lane order: a required order or a broken chain does not count as a failure");
}

void ReportSplit(std::uint32_t split, const ShaderRecompiler::SpirvTarget& wave32, const char* label) {
    if (wave32.subgroupSize > 32u) std::printf("%s: %u wave32 cases out of lane order on %u-lane subgroups, where per-lane forms keep the host order (reported, not a failure)\n", label, split, wave32.subgroupSize);
}

struct SkipShape {
    const char* name;
    std::size_t operation;
    bool ended;
};

constexpr std::array<SkipShape, 8> SkipShapes{{
    {"ds_add_rtn_u32", 0u, false},
    {"ds_min_rtn_u32", 7u, false},
    {"ds_wrxchg_rtn_b32", 13u, false},
    {"ds_add_rtn_u64", 18u, false},
    {"ds_add_rtn_u32", 0u, true},
    {"ds_min_rtn_u32", 7u, true},
    {"ds_wrxchg_rtn_b32", 13u, true},
    {"ds_add_rtn_u64", 18u, true},
}};

constexpr std::uint32_t Unwritten = 0xfeedfaceu;
constexpr std::uint32_t LoadedValue = 0x5a5a5a5au;

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint32_t*>(VirtualAlloc(nullptr, 2u * MappedBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint32_t*>(std::aligned_alloc(2u * MappedBytes, 2u * MappedBytes));
#endif
        Require(block != nullptr, "lds atomic lane order: cannot allocate the guest block");
        Require(High(StoreBytes) == High(MappedBytes), "lds atomic lane order: the guest block crosses a 4 GiB boundary");
        block[StoreBytes / 4u] = LoadedValue;
        GuestAllocations::Mutation().Add(block, MappedBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(block, 0, MEM_RELEASE);
#else
        std::free(block);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    void Clear() { std::fill_n(block, StoreBytes / 4u, Unwritten); }
    std::uint32_t Stored(std::uint32_t group, std::uint32_t plane, std::uint32_t thread) const { return block[group * GroupDwords + plane * PlaneDwords + thread]; }
    std::uint32_t Low(std::size_t offset) const { return static_cast<std::uint32_t>(Address(offset)); }
    std::uint32_t High(std::size_t offset) const { return static_cast<std::uint32_t>(Address(offset) >> 32u); }

    static constexpr std::size_t StoreBytes = std::size_t{Groups} * GroupDwords * 4u;
    static constexpr std::size_t MappedBytes = 2u * StoreBytes;

private:
    std::uint64_t Address(std::size_t offset) const { return reinterpret_cast<std::uintptr_t>(block) + offset; }

    std::uint32_t* block = nullptr;
};

alignas(256) std::array<Program, SkipShapes.size() * WaveSizes.size()> SkipPrograms{};

const Program& SkipProgram(std::size_t shape, std::uint32_t waveSize, const GuestBlock& guest) {
    const bool wave64 = waveSize == 64u;
    const auto& skip = SkipShapes[shape];
    std::vector<std::uint32_t> words{
        0x340a0082u,
        0x8f098c08u,
        0xe0301000u, 0x09000105u,
        0xe0301400u, 0x09000205u,
        0xe0301800u, 0x09000305u,
        0xe0301c00u, 0x09000405u,
        0x7e0c02ffu, Untouched,
        0x7e0e0280u,
        0x7e120280u,
        0xbf8c3f70u,
        0xd8340000u, 0x00000405u,
        0xbf8cc07fu,
        0x7d060280u,
        0xbf8a0000u,
    };
    std::vector<std::uint32_t> tail;
    if (!skip.ended) tail.insert(tail.end(), {0x7e0802ffu, guest.High(GuestBlock::StoreBytes), 0xdc308000u, 0x097d0003u, 0xbf8c0000u, wave64 ? 0xbe8a246au : 0xbe8a3c6au});
    tail.insert(tail.end(), {0x34020282u, 0xd8000000u | (Operations[skip.operation].opcode << 18u), 0x06030201u});
    if (!skip.ended) tail.push_back(wave64 ? 0xbefe040au : 0xbefe030au);
    tail.insert(tail.end(), {
        0xbf8cc07fu,
        0xbf8a0000u,
        0xd8d80000u, 0x08000005u,
        0xbf8cc07fu,
        0xbe8a03ffu, guest.Low(GroupDwords * 2u),
        0xbe8b03ffu, guest.High(GroupDwords * 2u),
        0x4a140a09u,
        0xdc708800u, 0x000a060au,
        0xdc708c00u, 0x000a080au,
        0xdc708000u, 0x000a070au,
        0xdc708400u, 0x000a090au,
    });
    if (skip.ended) words.push_back(0xbf860000u | static_cast<std::uint32_t>(tail.size()));
    words.insert(words.end(), tail.begin(), tail.end());
    auto& program = SkipPrograms[shape * WaveSizes.size() + (wave64 ? 0u : 1u)];
    Require(words.size() < program.words.size(), "lds atomic lane order: a program with skipped lanes is too long");
    program.words.fill(0xbf810000u);
    std::ranges::copy(words, program.words.begin());
    return program;
}

struct SkippedLane {
    Lane lane;
    bool skipped = false;
};

SkippedLane LaneBesideSkipped(const SkipShape& shape, std::uint32_t waveSize, const GuestBlock& guest, std::uint32_t group, std::uint32_t thread) {
    const auto wave = thread / waveSize;
    SkippedLane result;
    result.skipped = shape.ended ? wave % 2u != 0u : thread % 2u != 0u && Random(group, thread, 8u) % 4u != 0u;
    auto target = wave;
    if (shape.ended && result.skipped) target = wave - 1u;
    result.lane.address = target * waveSize + 2u * (Random(group, thread, 9u) % 3u);
    result.lane.active = shape.ended ? !result.skipped : result.skipped || Random(group, thread, 3u) % 8u != 0u;
    result.lane.data0 = Random(group, thread, 4u);
    result.lane.data1 = shape.ended ? Random(group, thread, 5u) : guest.Low(result.skipped ? GuestBlock::MappedBytes : GuestBlock::StoreBytes);
    result.lane.init = Random(group, thread, 6u);
    return result;
}

Mismatches CheckSkippedLanes(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, std::size_t index, std::uint32_t waveSize, std::uint32_t ldsDwords, GuestBlock& guest, const std::string& label) {
    const auto& shape = SkipShapes[index];
    const auto& operation = Operations[shape.operation];
    const auto lane = [&](std::uint32_t group, std::uint32_t thread) { return LaneBesideSkipped(shape, waveSize, guest, group, thread); };
    guest.Clear();
    const auto spirv = Dispatch(device, SkipProgram(index, waveSize, guest), waveSize, MaxThreads, target, ldsDwords, [&](std::uint32_t group, std::uint32_t thread) { return lane(group, thread).lane; });
    const auto words = spirv.Words();
    const std::string_view text(reinterpret_cast<const char*>(words.data()), words.size_bytes());
    Require((text.find("ended_wave") != std::string_view::npos) == shape.ended, "lds atomic lane order: " + std::string(shape.name) + (shape.ended ? " does not keep its ended waves" : " keeps ended waves although no wave ends early"));
    std::uint32_t skipped = 0;
    std::uint32_t stored = 0;
    std::uint32_t wrongReturns = 0;
    std::uint32_t wrongValues = 0;
    std::uint32_t wrongMemory = 0;
    std::string example;
    for (std::uint32_t group = 0; group < Groups; ++group) {
        std::array<std::uint32_t, MaxThreads> memory{};
        for (std::uint32_t thread = 0; thread < MaxThreads; ++thread) memory[thread] = lane(group, thread).lane.init;
        for (std::uint32_t thread = 0; thread < MaxThreads; ++thread) {
            const auto [values, skip] = lane(group, thread);
            if (skip) {
                ++skipped;
                for (std::uint32_t plane = 0; plane < Planes; ++plane) stored += guest.Stored(group, plane, thread) == Unwritten ? 0u : 1u;
                continue;
            }
            std::uint32_t expectedLow = Untouched;
            std::uint32_t expectedHigh = 0u;
            if (values.active) {
                const std::uint64_t old = memory[values.address] | (operation.wide ? static_cast<std::uint64_t>(memory[values.address + 1u]) << 32u : 0u);
                const auto next = Apply(operation.opcode, old, values.data0, values.data1);
                memory[values.address] = static_cast<std::uint32_t>(next);
                if (operation.wide) memory[values.address + 1u] = static_cast<std::uint32_t>(next >> 32u);
                expectedLow = static_cast<std::uint32_t>(old);
                expectedHigh = static_cast<std::uint32_t>(old >> 32u);
            }
            const bool loaded = guest.Stored(group, 3, thread) == (shape.ended ? 0u : LoadedValue);
            const bool same = loaded && guest.Stored(group, 0, thread) == expectedLow && (!operation.wide || guest.Stored(group, 2, thread) == expectedHigh);
            if (!same && example.empty()) {
                char text[160];
                std::snprintf(text, sizeof(text), " (group %u lane %u returned 0x%08x, expected 0x%08x)", group, thread, guest.Stored(group, 0, thread), expectedLow);
                example = text;
            }
            if (!same) ++(loaded && values.active ? wrongReturns : wrongValues);
        }
        for (std::uint32_t thread = 0; thread < MaxThreads; ++thread) {
            if (!lane(group, thread).skipped) wrongMemory += guest.Stored(group, 1, thread) == memory[thread] ? 0u : 1u;
        }
    }
    std::printf("%s: %s beside %u lanes %s, wave%u, %u threads: %u of %u returns and %u final LDS dwords differ from lane order, %u stores by those lanes%s\n", label.c_str(), shape.name, skipped, shape.ended ? "of ended waves" : "whose load faulted", waveSize, MaxThreads, wrongReturns + wrongValues, Groups * MaxThreads - skipped, wrongMemory, stored, example.c_str());
    if (FinalValueIgnoresOrder(operation.opcode)) return {wrongReturns, wrongValues + wrongMemory + stored};
    return {wrongReturns + wrongMemory, wrongValues + stored};
}

std::uint32_t RunSkippedLanes(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& wave64, const ShaderRecompiler::SpirvTarget& wave32, GuestBlock& guest, const char* label) {
    Tally tally;
    for (const std::uint32_t ldsDwords : {WorkgroupLdsDwords, DeviceMemoryLdsDwords}) {
        const std::string place = std::string(label) + (ldsDwords == WorkgroupLdsDwords ? "" : ", LDS in device memory");
        for (const std::uint32_t waveSize : WaveSizes) {
            const auto& target = waveSize == 64u ? wave64 : wave32;
            for (std::size_t index = 0; index < SkipShapes.size(); ++index) tally.Count(CheckSkippedLanes(device, target, index, waveSize, ldsDwords, guest, place), OrdersLanes(Operations[SkipShapes[index].operation].opcode, waveSize, target));
        }
    }
    ReportSplit(tally.split, wave32, label);
    return tally.failures;
}

Tally RunSwapChains(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& wave64, const ShaderRecompiler::SpirvTarget& wave32, bool branched, bool laneOrdered, const char* label) {
    Tally tally;
    for (const std::uint32_t ldsDwords : {WorkgroupLdsDwords, DeviceMemoryLdsDwords}) {
        const std::string place = std::string(label) + (ldsDwords == WorkgroupLdsDwords ? "" : ", LDS in device memory");
        for (const std::uint32_t waveSize : WaveSizes) {
            const auto& target = waveSize == 64u ? wave64 : wave32;
            for (const std::uint32_t threads : {MaxThreads, waveSize}) tally.Count(CheckSwapChain(device, target, waveSize, threads, ldsDwords, branched, place), laneOrdered && OrdersLanes(WrxchgRtnB32, waveSize, target));
        }
    }
    if (laneOrdered) ReportSplit(tally.split, wave32, label);
    return tally;
}

std::uint32_t RunAll(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& wave64, const ShaderRecompiler::SpirvTarget& wave32, const char* label) {
    Tally tally;
    for (const bool masked : {false, true}) {
        for (const std::uint32_t threads : {64u, 128u, 256u}) tally.Count({MeasureOrder(device, wave64, 64u, threads, masked, label), 0u}, true);
        for (const std::uint32_t threads : {32u, 64u, 128u, 256u}) tally.Count({MeasureOrder(device, wave32, 32u, threads, masked, label), 0u}, OrdersLanes(0x20u, 32u, wave32));
    }
    tally.Count({CheckRanks(device, wave64, label), 0u}, true);
    for (const std::uint32_t ldsDwords : {WorkgroupLdsDwords, DeviceMemoryLdsDwords}) {
        const std::string place = std::string(label) + (ldsDwords == WorkgroupLdsDwords ? "" : ", LDS in device memory");
        for (const std::uint32_t waveSize : WaveSizes) {
            const auto& target = waveSize == 64u ? wave64 : wave32;
            for (std::size_t index = 0; index < Operations.size(); ++index) tally.Count(CheckOperation(device, target, index, waveSize, ldsDwords, place), OrdersLanes(Operations[index].opcode, waveSize, target));
        }
    }
    ReportSplit(tally.split, wave32, label);
    return tally.failures;
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (device->Target().subgroupSize < 32u) {
            std::printf("skipped, the device's subgroups are narrower than a wave (%u lanes)\n", device->Target().subgroupSize);
            return VulkanTestSkipped;
        }
        std::printf("device: %s, driver %s, subgroup %u\n", device->DeviceName().c_str(), device->DriverInfo().c_str(), device->ComputeTarget(64).subgroupSize);
        CheckSwapChainClassifier();
        CheckTally();
        GuestBlock guest;
        const auto device64 = device->ComputeTarget(64);
        const auto deviceFailures = RunAll(*device, device64, device->ComputeTarget(32), "device target");
        std::uint32_t failures = 0;
        if (device64.laneOrderedLdsAtomics) failures += deviceFailures;
        else std::printf("device target: %u cases out of lane order (the target does not order LDS atomics; reported, not a failure)\n", deviceFailures);
        auto unordered64 = device->ComputeTarget(64);
        auto unordered32 = device->ComputeTarget(32);
        unordered64.laneOrderedLdsAtomics = false;
        unordered32.laneOrderedLdsAtomics = false;
        const auto unorderedSwaps = RunSwapChains(*device, unordered64, unordered32, false, false, "unordered target");
        std::printf("unordered target: %u swap chain cases out of lane order (reported, not a failure)\n", unorderedSwaps.split);
        failures += unorderedSwaps.failures;
        auto ordered64 = device->ComputeTarget(64);
        auto ordered32 = device->ComputeTarget(32);
        ordered64.laneOrderedLdsAtomics = true;
        ordered32.laneOrderedLdsAtomics = true;
        failures += RunAll(*device, ordered64, ordered32, "lane-ordered target");
        failures += RunSkippedLanes(*device, ordered64, ordered32, guest, "lane-ordered target");
        failures += RunSwapChains(*device, ordered64, ordered32, false, true, "lane-ordered target").failures;
        failures += RunSwapChains(*device, ordered64, ordered32, true, true, "lane-ordered target").failures;
        std::vector<std::uint32_t> capabilities(ordered64.supportedCapabilities.begin(), ordered64.supportedCapabilities.end());
        std::erase(capabilities, static_cast<std::uint32_t>(spv::CapabilityGroupNonUniformArithmetic));
        ordered64.supportedCapabilities = capabilities;
        ordered32.supportedCapabilities = capabilities;
        failures += RunAll(*device, ordered64, ordered32, "lane-ordered target without subgroup arithmetic");
        failures += RunSkippedLanes(*device, ordered64, ordered32, guest, "lane-ordered target without subgroup arithmetic");
        Require(failures == 0, "lds atomic lane order: " + std::to_string(failures) + " cases returned values out of lane order or broke an atomic");
        std::puts("lds atomic lane order tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
