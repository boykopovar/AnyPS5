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

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Inputs = 4;
constexpr std::uint32_t Results = 32;
constexpr std::uint32_t Operations = 15;
constexpr std::uint32_t SharedBytes = 65536u;
constexpr std::uint32_t AddressOffsetMode = 0x8000u;
constexpr std::uint32_t FirstSeedRegister = 42u;
constexpr std::uint32_t FirstResultRegister = 10u;
constexpr std::size_t CodeWords = 342;

struct Seed {
    std::uint32_t distance;
    std::uint32_t high;
};

constexpr std::array<Seed, 4> Seeds{{{0x08u, 0xc0040000u}, {0x28u, 0x40140000u}, {0x48u, 0x40240000u}, {0x68u, 0xc0240000u}}};
constexpr std::array<std::uint32_t, Operations> Opcodes{0xc0u, 0xc1u, 0xc2u, 0xc3u, 0xc4u, 0xc5u, 0xc6u, 0xc7u, 0xc8u, 0xc9u, 0xcau, 0xcbu, 0xcdu, 0xd2u, 0xd3u};
constexpr std::array<const char*, Operations> Names{
    "ds_add_src2_u64", "ds_sub_src2_u64", "ds_rsub_src2_u64", "ds_inc_src2_u64", "ds_dec_src2_u64",
    "ds_min_src2_i64", "ds_max_src2_i64", "ds_min_src2_u64", "ds_max_src2_u64", "ds_and_src2_b64",
    "ds_or_src2_b64", "ds_xor_src2_b64", "ds_write_src2_b64", "ds_min_src2_f64", "ds_max_src2_f64",
};

alignas(256) std::array<std::uint32_t, Threads * Inputs> Input{};
alignas(256) std::array<std::uint32_t, Threads * Results> Output{};

constexpr std::array<std::uint32_t, CodeWords> BuildCode(std::uint32_t offset) {
    std::array<std::uint32_t, CodeWords> code{};
    std::size_t at = 0;
    for (const std::uint32_t word : {0x34020084u, 0xe0381000u, 0x80000201u, 0x340c008bu, 0xbf8c3f70u, 0x4a0e0906u, 0x7e100306u}) code[at++] = word;
    for (std::uint32_t index = 0; index < Seeds.size(); ++index) {
        const std::uint32_t low = FirstSeedRegister + index * 2u;
        for (const std::uint32_t word : {0xd5250000u | low, 0x00010305u + (index << 9u), 0x7e0002ffu | ((low + 1u) << 17u), Seeds[index].high}) code[at++] = word;
    }
    for (std::uint32_t op = 0; op < Operations; ++op) {
        for (const std::uint32_t word : {0xd9340000u, 0x00000208u}) code[at++] = word;
        for (std::uint32_t index = 0; index < Seeds.size(); ++index) {
            for (const std::uint32_t word : {0xd9340000u | Seeds[index].distance, ((FirstSeedRegister + index * 2u) << 8u) | 8u}) code[at++] = word;
        }
        for (const std::uint32_t word : {
                 0xbf8cc07fu, 0xd8000000u | (Opcodes[op] << 18u) | offset, 0x00000007u, 0xbf8cc07fu,
                 0xd9d80000u, ((FirstResultRegister + op * 2u) << 24u) | 8u, 0x4a0e0effu, 0x00000080u, 0x4a1010ffu, 0x00000080u,
             }) {
            code[at++] = word;
        }
    }
    for (const std::uint32_t word : {0x34020087u, 0xbf8cc07fu}) code[at++] = word;
    for (std::uint32_t store = 0; store < 7u; ++store) {
        for (const std::uint32_t word : {0xe0781000u | (store * 16u), 0x80010001u | ((FirstResultRegister + store * 4u) << 8u)}) code[at++] = word;
    }
    for (const std::uint32_t word : {0xe0741070u, 0x80012601u, 0xbf810000u}) code[at++] = word;
    return code;
}

alignas(256) constexpr auto NearSourceCode = BuildCode(2u);
alignas(256) constexpr auto FarSourceCode = BuildCode(10u);
alignas(256) constexpr auto SourceInsideTargetCode = BuildCode(1u);
alignas(256) constexpr auto SourceBetweenSeedsCode = BuildCode(3u);
alignas(256) constexpr auto AddressOffsetCode = BuildCode(AddressOffsetMode);
alignas(256) constexpr auto AddressOffsetIgnoredBitsCode = BuildCode(0xffffu);

std::string Hex64(std::uint64_t value) {
    return Hex(static_cast<std::uint32_t>(value >> 32u)) + "'" + Hex(static_cast<std::uint32_t>(value));
}

std::uint64_t Join(const std::uint32_t* words) {
    return words[0] | (static_cast<std::uint64_t>(words[1]) << 32u);
}

std::uint64_t SeedValue(std::uint32_t lane, std::uint32_t index) {
    return (static_cast<std::uint64_t>(Seeds[index].high) << 32u) | (Input[lane * Inputs + 3u] + index + 1u);
}

std::uint64_t SourceValue(std::uint32_t lane, std::uint32_t distance) {
    if (distance == 0u) return Join(&Input[lane * Inputs]);
    for (std::uint32_t index = 0; index < Seeds.size(); ++index) {
        if (Seeds[index].distance == distance) return SeedValue(lane, index);
    }
    return 0u;
}

void Fill(std::span<const std::uint32_t> addressBits) {
    for (std::uint32_t lane = 0; lane < Threads; ++lane) {
        std::uint32_t* words = &Input[lane * Inputs];
        words[2] = addressBits[lane % addressBits.size()];
        words[3] = 100u + lane * 7u;
        const std::array<std::uint64_t, 4> targets{0u, 0x3ff80000ffffffffull, SeedValue(lane, 0u), 0x4018000000000000ull + lane};
        const std::uint64_t target = targets[(lane + lane / targets.size()) % targets.size()];
        words[0] = static_cast<std::uint32_t>(target);
        words[1] = static_cast<std::uint32_t>(target >> 32u);
    }
}

void Run(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code) {
    std::vector<std::uint32_t> userData(8, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, SharedBytes / 4u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    Output.fill(0xdeadbeefu);
    device.Dispatch(ShaderRecompiler::Recompile(request), 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

std::array<std::uint64_t, Operations> ExpectedResults(std::uint64_t a, std::uint64_t b) {
    const auto signedA = static_cast<std::int64_t>(a);
    const auto signedB = static_cast<std::int64_t>(b);
    const auto floatA = std::bit_cast<double>(a);
    const auto floatB = std::bit_cast<double>(b);
    return {
        a + b, a - b, b - a, a >= b ? 0u : a + 1u, (a == 0u || a > b) ? b : a - 1u,
        static_cast<std::uint64_t>(std::min(signedA, signedB)), static_cast<std::uint64_t>(std::max(signedA, signedB)), std::min(a, b), std::max(a, b), a & b,
        a | b, a ^ b, b, std::bit_cast<std::uint64_t>(std::min(floatA, floatB)), std::bit_cast<std::uint64_t>(std::max(floatA, floatB)),
    };
}

template<typename Skips, typename Distance>
void Check(const std::string& pass, Skips skips, Distance distance) {
    for (std::uint32_t lane = 0; lane < Threads; ++lane) {
        const std::uint32_t bits = Input[lane * Inputs + 2u];
        const std::uint64_t a = Join(&Input[lane * Inputs]);
        const auto expected = ExpectedResults(a, SourceValue(lane, distance(bits)));
        for (std::uint32_t op = 0; op < Operations; ++op) {
            const std::uint64_t want = skips(bits) ? a : expected[op];
            const std::uint64_t actual = Join(&Output[lane * Results + op * 2u]);
            Require(actual == want, "lds src2 64 " + pass + ": lane " + std::to_string(lane) + " address bits " + Hex(bits) + " " + Names[op] + " is " + Hex64(actual) + ", expected " + Hex64(want));
        }
    }
}

void CheckPlainOffset(AgcDriver::VulkanDevice& device) {
    constexpr std::uint32_t ReadsZero = 0xffffffffu;
    struct Pass {
        const char* name;
        std::span<const std::uint32_t> code;
        std::uint32_t distance;
    };
    const std::array<Pass, 4> passes{{
        {"B = A + 8", NearSourceCode, 0x08u},
        {"B = A + 40", FarSourceCode, 0x28u},
        {"B = A + 4", SourceInsideTargetCode, ReadsZero},
        {"B = A + 12", SourceBetweenSeedsCode, ReadsZero},
    }};
    constexpr std::array<std::uint32_t, 5> addressBits{0u, 4u, 0u, 1u, 7u};
    for (const auto& pass : passes) {
        Fill(addressBits);
        Run(device, pass.code);
        Check(pass.name, [](std::uint32_t bits) { return (bits & 7u) != 0u; }, [&](std::uint32_t) { return pass.distance; });
    }
}

void CheckAddressOffset(AgcDriver::VulkanDevice& device) {
    constexpr std::array<std::uint32_t, 21> addressBits{
        0x00000000u, 0x00010000u, 0x00020000u, 0x00030000u, 0x00040000u, 0x00080000u, 0x000c0000u,
        0x00100000u, 0x00180000u, 0x00200000u, 0x00380000u, 0x00050000u, 0x00110000u, 0x00120000u,
        0x80000000u, 0xfff00000u, 0x00100004u, 0x00000004u, 0x00100001u, 0x00300000u, 0x00040006u,
    };
    for (const auto& [name, code] : {std::pair{"offset 0x8000", std::span<const std::uint32_t>(AddressOffsetCode)}, std::pair{"offset 0xffff", std::span<const std::uint32_t>(AddressOffsetIgnoredBitsCode)}}) {
        Fill(addressBits);
        Run(device, code);
        Check(name, [](std::uint32_t bits) { return (bits & 0x30007u) != 0u; }, [](std::uint32_t bits) { return bits > 0xffffu ? (bits >> 20u) * 32u + 8u : 0u; });
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        CheckPlainOffset(*device);
        CheckAddressOffset(*device);
        std::puts("lds src2 64 tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
