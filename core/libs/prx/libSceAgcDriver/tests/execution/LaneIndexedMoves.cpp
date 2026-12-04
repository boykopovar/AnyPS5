#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "ControlFlow/GraphBuilder.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <initializer_list>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t MaxThreads = 128;
constexpr std::uint32_t Inputs = 4;
constexpr std::uint32_t Slots = 64;
constexpr std::uint32_t Results = 128;
constexpr std::uint32_t ArrayBase = 8;
constexpr std::uint32_t Index = 4;
constexpr std::uint32_t Value = 5;
constexpr std::uint32_t Active = 6;
constexpr std::uint32_t Gathered = 80;
constexpr std::uint32_t Scattered = 81;
constexpr std::uint32_t Extra = 82;
constexpr std::uint32_t Extras = 5;
constexpr std::uint32_t Compared = Slots + 1u + Extras;
alignas(256) std::array<std::uint32_t, MaxThreads * Inputs> Input{};
alignas(256) std::array<std::uint32_t, MaxThreads * Results> Output{};
alignas(256) std::array<std::uint32_t, 2048> Code{};
std::uint32_t CodeWords = 0;

constexpr std::uint32_t Vector(std::uint32_t reg) { return 0x100u + reg; }
constexpr std::uint32_t Inline(std::uint32_t value) { return 128u + value; }
constexpr std::uint32_t Vop1(std::uint32_t op, std::uint32_t dst, std::uint32_t src) { return (0x3fu << 25u) | (dst << 17u) | (op << 9u) | src; }
constexpr std::uint32_t Vop2(std::uint32_t op, std::uint32_t dst, std::uint32_t src0, std::uint32_t vsrc1) { return (op << 25u) | (dst << 17u) | (vsrc1 << 9u) | src0; }
constexpr std::uint32_t Vopc(std::uint32_t op, std::uint32_t src0, std::uint32_t vsrc1) { return (0x3eu << 25u) | (op << 17u) | (vsrc1 << 9u) | src0; }
constexpr std::uint32_t Sop1(std::uint32_t op, std::uint32_t dst, std::uint32_t src) { return 0xbe800000u | (dst << 16u) | (op << 8u) | src; }
constexpr std::uint32_t Sop2(std::uint32_t op, std::uint32_t dst, std::uint32_t src0, std::uint32_t src1) { return 0x80000000u | (op << 23u) | (dst << 16u) | (src1 << 8u) | src0; }

constexpr std::uint32_t ExecLo = 126;
constexpr std::uint32_t M0 = 124;
constexpr std::uint32_t MinusOne = 0xc1;
constexpr std::uint32_t MaskReg = 18;
constexpr std::uint32_t FirstReg = 20;

void Emit(std::uint32_t word) {
    Require(CodeWords < Code.size(), "lane indexed moves: the test program is too long");
    Code[CodeWords++] = word;
}

void EmitLoad(std::uint32_t dst, std::uint32_t offset) {
    Emit(0xe0301000u | offset);
    Emit(0x80000000u | (dst << 8u) | 1u);
}

void EmitStore(std::uint32_t src, std::uint32_t offset) {
    Emit(0xe0701000u | offset);
    Emit(0x80010000u | (src << 8u) | 3u);
}

void EmitLoopHead() {
    Emit(Vopc(0xd5u, Inline(0u), Active));
    Emit(Sop1(4u, MaskReg, ExecLo));
    Emit(Vop1(2u, FirstReg, Vector(Index)));
    Emit(Vopc(0xd2u, FirstReg, Index));
    Emit(Sop1(3u, M0, FirstReg));
}

void EmitLoopTail(std::uint32_t moves) {
    Emit(Sop2(0x15u, MaskReg, MaskReg, ExecLo));
    Emit(Sop1(4u, ExecLo, MaskReg));
    Emit(0xbf850000u | ((0x10000u - 6u - moves) & 0xffffu));
    Emit(Sop1(4u, ExecLo, MinusOne));
}

void EmitLoop(bool store) {
    EmitLoopHead();
    if (store) {
        Emit(Vop1(0x42u, ArrayBase, Vector(Scattered)));
    } else {
        Emit(Vop1(0x43u, Gathered, Vector(ArrayBase)));
    }
    EmitLoopTail(1u);
}

void EmitGathers(std::initializer_list<std::pair<std::uint32_t, std::uint32_t>> moves) {
    EmitLoopHead();
    for (const auto& [destination, base] : moves) Emit(Vop1(0x43u, destination, Vector(base)));
    EmitLoopTail(static_cast<std::uint32_t>(moves.size()));
}

void Assemble(std::uint32_t gathers, std::uint32_t scatters, bool several) {
    CodeWords = 0;
    Emit(Vop2(0x1au, 1u, Inline(4u), 0u));
    Emit(Vop2(0x1au, 3u, Inline(9u), 0u));
    EmitLoad(Index, 0u);
    EmitLoad(Value, 4u);
    EmitLoad(Active, 8u);
    Emit(0xbf8c3f70u);
    for (std::uint32_t slot = 0; slot < Slots; ++slot) Emit(Vop2(0x25u, ArrayBase + slot, Inline(slot + 1u), Value));
    Emit(Vop1(1u, Gathered, Vector(Value)));
    Emit(Vop2(0x25u, Scattered, Vector(Value), Value));
    for (std::uint32_t extra = 0; extra < Extras; ++extra) Emit(Vop1(1u, Extra + extra, Vector(Value)));
    for (std::uint32_t pass = 0; pass < gathers; ++pass) EmitLoop(false);
    if (several) {
        EmitGathers({{Gathered, ArrayBase}, {Extra, ArrayBase + 1u}, {Extra + 1u, ArrayBase + 2u}, {Extra + 2u, ArrayBase + 3u}});
        EmitGathers({{Extra + 3u, ArrayBase}, {Extra + 4u, Gathered}});
    }
    for (std::uint32_t pass = 0; pass < scatters; ++pass) EmitLoop(true);
    EmitStore(Gathered, 0u);
    for (std::uint32_t slot = 0; slot < Slots; ++slot) EmitStore(ArrayBase + slot, 4u * (slot + 1u));
    for (std::uint32_t extra = 0; extra < Extras; ++extra) EmitStore(Extra + extra, 4u * (Slots + 1u + extra));
    Emit(0xbf810000u);
}

struct Pattern {
    const char* name;
    std::uint32_t (*index)(std::uint32_t tid);
    bool (*active)(std::uint32_t tid);
};

std::uint32_t Mix(std::uint32_t value) {
    value ^= value >> 16u;
    value *= 0x7feb352du;
    value ^= value >> 15u;
    value *= 0x846ca68bu;
    return value ^ (value >> 16u);
}

constexpr std::array<std::uint32_t, 8> Far{3u, 63u, 64u, 65u, 200u, 0xffffffffu, 0x80000000u, 0u};

const std::array<Pattern, 7> Patterns{{
    {"uniform", [](std::uint32_t) { return 5u; }, [](std::uint32_t) { return true; }},
    {"distinct64", [](std::uint32_t tid) { return tid % 64u; }, [](std::uint32_t) { return true; }},
    {"distinct4", [](std::uint32_t tid) { return (tid % 4u) * 7u; }, [](std::uint32_t) { return true; }},
    {"partial16", [](std::uint32_t tid) { return (tid * 5u) % 16u; }, [](std::uint32_t tid) { return tid % 3u != 0u && tid < 64u; }},
    {"none_active", [](std::uint32_t tid) { return tid % 64u; }, [](std::uint32_t) { return false; }},
    {"past_the_end", [](std::uint32_t tid) { return Far[tid % 8u]; }, [](std::uint32_t) { return true; }},
    {"mixed", [](std::uint32_t tid) { return Mix(tid) % 80u; }, [](std::uint32_t tid) { return (Mix(tid + 977u) & 1u) != 0u; }},
}};

std::uint32_t ValueOf(std::uint32_t tid) {
    return 0x1000u * (tid + 1u);
}

void Fill(const Pattern& pattern, std::uint32_t threads) {
    Input.fill(0u);
    for (std::uint32_t tid = 0; tid < threads; ++tid) {
        Input[tid * Inputs] = pattern.index(tid);
        Input[tid * Inputs + 1u] = ValueOf(tid);
        Input[tid * Inputs + 2u] = pattern.active(tid) ? 1u : 0u;
    }
}

ShaderRecompiler::RecompileResult Build(AgcDriver::VulkanDevice& device, std::uint32_t waveSize, std::uint32_t threads, bool indexed, std::vector<std::uint32_t>& userData) {
    Require(setenv("APS5_LANE_INDEXED_MOVES", indexed ? "1" : "0", 1) == 0, "lane indexed moves: setenv failed");
    userData.assign(8, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const std::span<const std::uint32_t> code(Code.data(), CodeWords);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {waveSize, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

std::vector<std::uint32_t> Run(AgcDriver::VulkanDevice& device, const ShaderRecompiler::RecompileResult& result, std::uint32_t threads, std::uint32_t groups) {
    Output.fill(0xdeadbeefu);
    device.Dispatch(result, groups, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Code.data()));
    device.WaitIdle();
    return std::vector<std::uint32_t>(Output.begin(), Output.begin() + threads * Results);
}

bool Modelled(std::uint32_t word, std::uint32_t index, bool active, bool several) {
    if (word <= Slots || !several || !active) return true;
    const std::uint32_t extra = word - Slots - 1u;
    return extra < 3u ? index + extra + 1u < Slots : extra == 3u;
}

std::uint32_t Model(std::uint32_t word, std::uint32_t index, std::uint32_t value, bool active, bool several) {
    if (word == 0u) return active ? value + index + 1u : value;
    if (word <= Slots) return active && index == word - 1u ? value * 2u : value + word;
    if (!several || !active) return value;
    const std::uint32_t extra = word - Slots - 1u;
    return extra < 3u ? value + index + extra + 2u : value + index + 1u;
}

std::uint32_t Compare(AgcDriver::VulkanDevice& device, std::uint32_t waveSize, std::uint32_t threads, bool several) {
    Assemble(1u, 1u, several);
    auto decoded = ShaderRecompiler::RdnaInstructionDecoder{}.Decode(std::span<const std::uint32_t>(Code.data(), CodeWords));
    Require(ShaderRecompiler::RewriteLaneIndexedMoves(decoded, waveSize) == (several ? 4u : 2u), "lane indexed moves: the pass did not take every loop of the test program");
    std::vector<std::uint32_t> loopData, indexedData;
    const auto loop = Build(device, waveSize, threads, false, loopData);
    const auto indexed = Build(device, waveSize, threads, true, indexedData);
    std::printf("wave%u threads %u%s: loop form %zu SPIR-V words, indexed form %zu\n", waveSize, threads, several ? ", several moves in one loop" : "", loop.spirv.size(), indexed.spirv.size());
    Require(loop.spirv != indexed.spirv, "lane indexed moves: the switch did not change the module");
    std::uint32_t differences = 0;
    for (const auto& pattern : Patterns) {
        Fill(pattern, threads);
        const auto expected = Run(device, loop, threads, 1u);
        const auto actual = Run(device, indexed, threads, 1u);
        std::uint32_t wrong = 0, model = 0;
        for (std::uint32_t tid = 0; tid < threads; ++tid) {
            const bool active = pattern.active(tid);
            const std::uint32_t index = pattern.index(tid);
            for (std::uint32_t word = 0; word < Compared; ++word) {
                const auto position = tid * Results + word;
                if (expected[position] != actual[position]) {
                    if (wrong++ < 4u) {
                        std::printf("  %s lane %u word %u: loop %s, indexed %s\n", pattern.name, tid, word, Hex(expected[position]).c_str(), Hex(actual[position]).c_str());
                    }
                }
                if (index >= Slots || !Modelled(word, index, active, several)) continue;
                if (expected[position] != Model(word, index, ValueOf(tid), active, several)) ++model;
            }
        }
        std::printf("  %-13s %s (%u words differ), loop form against the model: %u wrong\n", pattern.name, wrong == 0u ? "SAME" : "DIFFERENT", wrong, model);
        differences += wrong + model;
    }
    return differences;
}

double Median(std::vector<double> samples) {
    std::ranges::sort(samples);
    return samples[samples.size() / 2u];
}

void AssembleChain(std::uint32_t pairs, bool loops) {
    CodeWords = 0;
    Emit(Vop2(0x1au, 1u, Inline(4u), 0u));
    Emit(Vop2(0x1au, 3u, Inline(9u), 0u));
    EmitLoad(Index, 0u);
    EmitLoad(Value, 4u);
    EmitLoad(Active, 8u);
    Emit(0xbf8c3f70u);
    for (std::uint32_t slot = 0; slot < Slots; ++slot) Emit(Vop2(0x25u, ArrayBase + slot, Inline(slot + 1u), Value));
    Emit(Vop1(1u, Gathered, Vector(Value)));
    Emit(Vop2(0x25u, Scattered, Vector(Value), Value));
    for (std::uint32_t pair = 0; pair < pairs; ++pair) {
        if (loops) EmitLoop(false);
        Emit(Vop2(0x25u, Scattered, Vector(Gathered), Scattered));
        if (loops) EmitLoop(true);
        Emit(Vop2(0x25u, Index, Inline(1u), Index));
        Emit(Vop2(0x1bu, Index, Inline(63u), Index));
    }
    for (std::uint32_t slot = 0; slot < Slots; ++slot) Emit(Vop2(0x25u, Gathered, Vector(ArrayBase + slot), Gathered));
    EmitStore(Gathered, 0u);
    Emit(0xbf810000u);
}

double RunMs(AgcDriver::VulkanDevice& device, const ShaderRecompiler::RecompileResult& result, std::uint32_t threads, std::uint32_t groups) {
    const auto start = std::chrono::steady_clock::now();
    (void)Run(device, result, threads, groups);
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

void FillDistinct(std::uint32_t threads, std::uint32_t distinct) {
    Input.fill(0u);
    for (std::uint32_t tid = 0; tid < threads; ++tid) {
        Input[tid * Inputs] = (tid % 64u) % distinct;
        Input[tid * Inputs + 1u] = ValueOf(tid);
        Input[tid * Inputs + 2u] = 1u;
    }
}

std::uint32_t Time(AgcDriver::VulkanDevice& device, std::uint32_t waveSize, std::uint32_t threads, std::uint32_t pairs) {
    std::vector<std::uint32_t> loopData, indexedData, baseData;
    AssembleChain(pairs, false);
    const auto base = Build(device, waveSize, threads, false, baseData);
    AssembleChain(pairs, true);
    const auto loop = Build(device, waveSize, threads, false, loopData);
    const auto indexed = Build(device, waveSize, threads, true, indexedData);
    Require(loop.spirv != indexed.spirv, "lane indexed moves: the switch did not change the chain module");
    FillDistinct(threads, 64u);
    std::uint32_t groups = 512u;
    for (; groups < 262144u; groups *= 2u) {
        (void)RunMs(device, loop, threads, groups);
        if (RunMs(device, loop, threads, groups) >= 60.0) break;
    }
    std::printf("timing wave%u threads %u, %u gather + %u scatter loops in one chain, %u groups: words loop %zu, indexed %zu, no loops %zu\n", waveSize, threads, pairs, pairs, groups, loop.spirv.size(), indexed.spirv.size(), base.spirv.size());
    std::uint32_t differences = 0;
    for (const std::uint32_t distinct : {1u, 4u, 16u, 32u, 64u}) {
        FillDistinct(threads, distinct);
        const auto expected = Run(device, loop, threads, 1u);
        const auto actual = Run(device, indexed, threads, 1u);
        std::uint32_t wrong = 0;
        for (std::uint32_t tid = 0; tid < threads; ++tid) {
            if (expected[tid * Results] != actual[tid * Results]) ++wrong;
        }
        differences += wrong;
        std::vector<double> loopMs, indexedMs, baseMs;
        for (std::uint32_t sample = 0; sample < 24u; ++sample) {
            for (std::uint32_t turn = 0; turn < 3u; ++turn) {
                const std::uint32_t arm = (turn + sample) % 3u;
                const double ms = RunMs(device, arm == 0u ? loop : arm == 1u ? indexed : base, threads, groups);
                if (sample >= 3u) (arm == 0u ? loopMs : arm == 1u ? indexedMs : baseMs).push_back(ms);
            }
        }
        std::printf("  distinct %2u: chain result %s (%u lanes differ); loop %.3f ms (min %.3f), indexed %.3f ms (min %.3f), no loops %.3f ms (min %.3f)\n", distinct, wrong == 0u ? "SAME" : "DIFFERENT", wrong, Median(loopMs), *std::ranges::min_element(loopMs), Median(indexedMs), *std::ranges::min_element(indexedMs), Median(baseMs), *std::ranges::min_element(baseMs));
    }
    return differences;
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        std::uint32_t differences = 0;
        for (const bool several : {false, true}) {
            differences += Compare(*device, 32, 32, several);
            differences += Compare(*device, 64, 64, several);
            differences += Compare(*device, 64, 128, several);
        }
        if (std::getenv("APS5_LANE_INDEXED_MOVES_TIMING") != nullptr) {
            differences += Time(*device, 64, 128, 32u);
            differences += Time(*device, 64, 64, 32u);
            differences += Time(*device, 32, 32, 32u);
        }
        Require(differences == 0u, "lane indexed moves: the indexed form differs from the loop form, or the loop form from the model");
        std::puts("lane indexed moves tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
