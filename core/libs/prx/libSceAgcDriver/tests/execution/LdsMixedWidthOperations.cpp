#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 256;
constexpr std::uint32_t Iterations = 4;
constexpr std::uint32_t Repeats = 32;
constexpr std::uint32_t LdsDwords = 4;
constexpr std::uint32_t Columns = 8;
alignas(256) std::array<std::uint32_t, Threads * 4> Input{};
alignas(256) std::array<std::uint32_t, Threads * Columns> Output{};
alignas(256) std::array<std::uint32_t, 256> Code{};

enum class Kind { Fold, Once, Exchange, Compare, Flat };

struct Operation {
    const char* name;
    std::uint32_t opcode;
    Kind kind;
    std::uint32_t initial;
    std::uint32_t step;
    std::uint32_t (*data)(std::uint32_t lane);
    std::uint32_t (*next)(std::uint32_t memory, std::uint32_t data);
};

constexpr auto One = [](std::uint32_t) { return 1u; };
constexpr auto Limit = [](std::uint32_t) { return 6u; };
constexpr auto Bit = [](std::uint32_t lane) { return lane < 64u ? 1u << (lane / 2u) : 0u; };
constexpr auto Add = [](std::uint32_t memory, std::uint32_t data) { return memory + data; };
constexpr auto Minimum = [](std::uint32_t memory, std::uint32_t data) { return std::min(memory, data); };
constexpr auto Maximum = [](std::uint32_t memory, std::uint32_t data) { return std::max(memory, data); };

constexpr std::array Operations{
    Operation{"ds_sub_u32", 1u, Kind::Fold, 100u, 0u, One, [](std::uint32_t memory, std::uint32_t data) { return memory - data; }},
    Operation{"ds_inc_u32", 3u, Kind::Fold, 0u, 0u, Limit, [](std::uint32_t memory, std::uint32_t data) { return memory >= data ? 0u : memory + 1u; }},
    Operation{"ds_dec_u32", 4u, Kind::Fold, 0u, 0u, Limit, [](std::uint32_t memory, std::uint32_t data) { return memory == 0u || memory > data ? data : memory - 1u; }},
    Operation{"ds_min_i32", 5u, Kind::Once, 0x7fffffffu, 0x7fffffffu, [](std::uint32_t lane) { return 0x400u - lane * 64u; }, [](std::uint32_t memory, std::uint32_t data) { return static_cast<std::int32_t>(data) < static_cast<std::int32_t>(memory) ? data : memory; }},
    Operation{"ds_max_i32", 6u, Kind::Once, 0x80000000u, 0x80000000u, [](std::uint32_t lane) { return lane * 64u - 0x400u; }, [](std::uint32_t memory, std::uint32_t data) { return static_cast<std::int32_t>(data) > static_cast<std::int32_t>(memory) ? data : memory; }},
    Operation{"ds_min_u32", 7u, Kind::Once, 0xffffffffu, 0xffffffffu, [](std::uint32_t lane) { return 0x90000000u - lane * 64u; }, Minimum},
    Operation{"ds_max_u32", 8u, Kind::Once, 0u, 0u, [](std::uint32_t lane) { return 0x7ffff000u + lane * 64u; }, Maximum},
    Operation{"ds_and_b32", 9u, Kind::Once, 0xffffffffu, 0xffffffffu, [](std::uint32_t lane) { return ~Bit(lane); }, [](std::uint32_t memory, std::uint32_t data) { return memory & data; }},
    Operation{"ds_or_b32", 10u, Kind::Once, 0u, 0u, Bit, [](std::uint32_t memory, std::uint32_t data) { return memory | data; }},
    Operation{"ds_xor_b32", 11u, Kind::Fold, 0x12345678u, 0x01000193u, [](std::uint32_t lane) { return lane * 0x9e3779b1u; }, [](std::uint32_t memory, std::uint32_t data) { return memory ^ data; }},
    Operation{"ds_mskor_b32", 12u, Kind::Once, 0xffffffffu, 0u, Bit, [](std::uint32_t memory, std::uint32_t data) { return memory & ~data; }},
    Operation{"ds_min_f32", 18u, Kind::Once, std::bit_cast<std::uint32_t>(1.0e9f), std::bit_cast<std::uint32_t>(1.0e9f), [](std::uint32_t lane) { return std::bit_cast<std::uint32_t>(4096.0f) - lane * 64u; }, Minimum},
    Operation{"ds_max_f32", 19u, Kind::Once, std::bit_cast<std::uint32_t>(1.0f), std::bit_cast<std::uint32_t>(1.0f), [](std::uint32_t lane) { return std::bit_cast<std::uint32_t>(4096.0f) + lane * 64u; }, Maximum},
    Operation{"ds_add_f32", 21u, Kind::Fold, 0u, 0u, [](std::uint32_t) { return std::bit_cast<std::uint32_t>(1.0f); }, [](std::uint32_t memory, std::uint32_t data) { return std::bit_cast<std::uint32_t>(std::bit_cast<float>(memory) + std::bit_cast<float>(data)); }},
    Operation{"ds_wrxchg_rtn_b32", 45u, Kind::Exchange, 0x7777u, 1u, [](std::uint32_t lane) { return 0x10000u + lane * 16u; }, nullptr},
    Operation{"ds_cmpst_rtn_b32", 48u, Kind::Compare, 0u, 0u, nullptr, [](std::uint32_t, std::uint32_t data) { return data; }},
    Operation{"ds_cmpst_rtn_f32", 49u, Kind::Compare, 0u, 0u, nullptr, [](std::uint32_t, std::uint32_t data) { return std::bit_cast<std::uint32_t>(static_cast<float>(data)); }},
    Operation{"flat_atomic_add in the LDS aperture", 0x32u, Kind::Flat, 0u, 0u, One, Add},
};

constexpr std::uint32_t Ds(std::uint32_t opcode, std::uint32_t offset) {
    return 0xd8000000u | (opcode << 18u) | offset;
}

constexpr std::uint32_t DsRegisters(std::uint32_t address, std::uint32_t data0, std::uint32_t data1, std::uint32_t destination) {
    return address | (data0 << 8u) | (data1 << 16u) | (destination << 24u);
}

constexpr std::uint32_t MoveLiteral(std::uint32_t destination) {
    return 0x7e0002ffu | (destination << 17u);
}

std::span<const std::uint32_t> Build(const Operation& operation, bool high) {
    const std::uint32_t offset = high ? 4u : 0u;
    std::vector<std::uint32_t> code{
        0x34100085u,
        0x340a0084u,
        0xe0381000u, 0x80000c05u,
        0xbf8c0000u,
        MoveLiteral(1), 0u,
        MoveLiteral(2), high ? 1u : 0u,
        MoveLiteral(3), high ? 0u : 1u,
        MoveLiteral(6), high ? 0u : operation.initial,
        MoveLiteral(7), high ? operation.initial : 0u,
        MoveLiteral(10), offset,
        0xbe8c04ebu,
        0x7e16020du,
        MoveLiteral(16), 0u,
        MoveLiteral(17), 0u,
        MoveLiteral(18), 0u,
        MoveLiteral(19), 0u,
        Ds(77u, 0u), DsRegisters(1u, 6u, 0u, 0u),
        0xbf8c0000u,
        0xbf8a0000u,
        0xbe89037eu,
    };
    const auto append = [&](std::initializer_list<std::uint32_t> words) { code.insert(code.end(), words); };
    for (std::uint32_t iteration = 0; iteration < Iterations; ++iteration) {
        append({0xbefe03ffu, 0x55555555u, Ds(64u, 0u), DsRegisters(1u, 2u, 0u, 0u), 0xbefe03ffu, 0xaaaaaaaau});
        switch (operation.kind) {
        case Kind::Fold:
        case Kind::Once:
            append({Ds(operation.opcode, offset), DsRegisters(1u, 12u, operation.opcode == 12u ? 13u : 0u, 0u)});
            break;
        case Kind::Exchange:
            append({Ds(operation.opcode, offset), DsRegisters(1u, 12u, 0u, 16u + iteration)});
            break;
        case Kind::Compare:
            append({MoveLiteral(12), operation.next(0u, iteration), MoveLiteral(13), operation.next(0u, iteration + 1u), Ds(operation.opcode, offset), DsRegisters(1u, 12u, 13u, 16u + iteration), 0xbf8c0000u, 0xbf8a0000u});
            break;
        case Kind::Flat:
            append({0xdc000000u | (operation.opcode << 18u), 0x007d0c0au});
            break;
        }
        append({operation.kind == Kind::Once ? 0x7e18030eu : 0x4a181d0cu});
    }
    append({0xbf8c0000u, 0xbefe0309u, 0xbf8a0000u, Ds(118u, 0u), DsRegisters(1u, 0u, 0u, 14u), 0xbf8c0000u, 0xe0781000u, 0x80010e08u, 0xe0781010u, 0x80011208u, 0xbf810000u});
    Require(code.size() <= Code.size(), "lds mixed width operations: the program does not fit");
    std::copy(code.begin(), code.end(), Code.begin());
    return std::span<const std::uint32_t>(Code).first(code.size());
}

std::vector<std::uint32_t> Returned(std::uint32_t first, std::uint32_t last) {
    std::vector<std::uint32_t> values;
    for (std::uint32_t lane = 1; lane < Threads; lane += 2u) {
        for (std::uint32_t iteration = first; iteration < last; ++iteration) values.push_back(Output[lane * Columns + 2u + iteration]);
    }
    return values;
}

void Check(const Operation& operation, bool high, const std::string& where) {
    const std::uint32_t final = Output[high ? 1u : 0u];
    std::uint32_t expected = operation.initial;
    if (operation.kind == Kind::Exchange) {
        auto seen = Returned(0u, Iterations);
        seen.push_back(final);
        std::vector<std::uint32_t> wanted{operation.initial};
        for (std::uint32_t lane = 1; lane < Threads; lane += 2u) {
            for (std::uint32_t iteration = 0; iteration < Iterations; ++iteration) wanted.push_back(operation.data(lane) + iteration * operation.step);
        }
        std::sort(seen.begin(), seen.end());
        std::sort(wanted.begin(), wanted.end());
        Require(seen == wanted, where + ": the returned values and the final one are not the initial and written values, each once");
        expected = final;
    } else if (operation.kind == Kind::Compare) {
        for (std::uint32_t iteration = 0; iteration < Iterations; ++iteration) {
            const auto seen = Returned(iteration, iteration + 1u);
            const auto winners = std::count(seen.begin(), seen.end(), operation.next(0u, iteration));
            const auto losers = std::count(seen.begin(), seen.end(), operation.next(0u, iteration + 1u));
            Require(winners == 1 && losers == Threads / 2u - 1u, where + ": round " + std::to_string(iteration) + " returned the comparand to " + std::to_string(winners) + " lanes and the new value to " + std::to_string(losers) + ", expected 1 and " + std::to_string(Threads / 2u - 1u));
        }
        expected = operation.next(0u, Iterations);
    } else if (operation.kind == Kind::Once) {
        for (std::uint32_t lane = 1; lane < Threads; lane += 2u) expected = operation.next(expected, operation.data(lane));
    } else {
        for (std::uint32_t lane = 1; lane < Threads; lane += 2u) {
            for (std::uint32_t iteration = 0; iteration < Iterations; ++iteration) expected = operation.next(expected, operation.data(lane) + iteration * operation.step);
        }
    }
    const std::uint32_t adds = Threads / 2u * Iterations;
    for (std::uint32_t lane = 0; lane < Threads; ++lane) {
        const std::uint32_t target = Output[lane * Columns + (high ? 1u : 0u)];
        const std::uint32_t other = Output[lane * Columns + (high ? 0u : 1u)];
        Require(target == expected && other == adds, where + ": lane " + std::to_string(lane) + " read " + Hex(target) + " and " + Hex(other) + " in the other dword, expected " + Hex(expected) + " and " + Hex(adds));
    }
}

void Run(AgcDriver::VulkanDevice& device, const Operation& operation, bool high) {
    for (std::uint32_t lane = 0; lane < Threads; ++lane) {
        Input[lane * 4u] = operation.data != nullptr ? operation.data(lane) : 0u;
        Input[lane * 4u + 1u] = 0u;
        Input[lane * 4u + 2u] = operation.step;
        Input[lane * 4u + 3u] = 0u;
    }
    std::vector<std::uint32_t> userData(8, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(sizeof(Input)));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const auto code = Build(operation, high);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, LdsDwords, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    for (std::uint32_t run = 0; run < Repeats; ++run) {
        Output.fill(0xdeadbeefu);
        device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device.WaitIdle();
        Check(operation, high, std::string(operation.name) + " on the " + (high ? "high" : "low") + " dword against ds_add_u64, run " + std::to_string(run));
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        std::uint32_t failures = 0;
        for (const auto& operation : Operations) {
            for (const bool high : {false, true}) {
                try {
                    Run(*device, operation, high);
                } catch (const std::exception& error) {
                    std::cerr << error.what() << '\n';
                    ++failures;
                }
            }
        }
        Require(failures == 0u, std::to_string(failures) + " lds mixed width operation cases failed");
        std::puts("lds mixed width operations tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
