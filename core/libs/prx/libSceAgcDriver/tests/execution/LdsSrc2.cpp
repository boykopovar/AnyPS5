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
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Inputs = 4;
constexpr std::uint32_t Results = 16;
constexpr std::uint32_t Operations = 16;
constexpr std::uint32_t SliceBytes = 0x800u;
constexpr std::uint32_t SlotBytes = 0x80u;
constexpr std::array<std::uint32_t, Operations> AllOpcodes{
    0x80u, 0x81u, 0x82u, 0x83u, 0x84u, 0x85u, 0x86u, 0x87u, 0x88u, 0x89u, 0x8au, 0x8bu, 0x8du, 0x92u, 0x93u, 0x95u};

alignas(256) std::array<std::uint32_t, Threads * Inputs> Input{};
alignas(256) std::array<std::uint32_t, Threads * Results> Output{};

constexpr std::array<std::uint32_t, 354> BuildAddressOffsetAllOpsCode(std::uint32_t dsOffset) {
    std::array<std::uint32_t, 354> code{};
    std::size_t at = 0;
    for (const std::uint32_t word : {
             0x34020084u, 0xe0381000u, 0x80000201u, 0x340c008bu, 0xbf8c3f70u, 0x4a0e0906u, 0x7e100306u,
             0xd5250009u, 0x00010303u, 0xd525001au, 0x00010503u, 0xd525001bu, 0x00010703u, 0xd525001cu, 0x00010903u,
         }) {
        code[at++] = word;
    }
    for (std::uint32_t op = 0; op < Operations; ++op) {
        if (op == 13u) {
            for (const std::uint32_t word : {
                     0x7e1202ffu, 0xc0200000u, 0x7e3402ffu, 0x40a00000u, 0x7e3602ffu, 0x41200000u, 0x7e3802ffu, 0xc1200000u,
                 }) {
                code[at++] = word;
            }
        }
        const std::uint32_t initSrc = op >= 13u ? 5u : 2u;
        for (const std::uint32_t word : {
                 0xd8340000u, 0x00000008u | (initSrc << 8u), 0xd8340008u, 0x00000908u, 0xd8340028u, 0x00001a08u,
                 0xd8340048u, 0x00001b08u, 0xd8340068u, 0x00001c08u, 0xbf8cc07fu,
                 0xd8000000u | (AllOpcodes[op] << 18u) | (dsOffset & 0xffffu), 0x00000007u, 0xbf8cc07fu, 0xd8d80000u,
                 ((10u + op) << 24u) | 8u, 0x4a0e0effu, 0x00000080u, 0x4a1010ffu, 0x00000080u,
             }) {
            code[at++] = word;
        }
    }
    for (const std::uint32_t word : {
             0x34020086u, 0xbf8cc07fu, 0xe0781000u, 0x80010a01u, 0xe0781010u, 0x80010e01u, 0xe0781020u, 0x80011201u,
             0xe0781030u, 0x80011601u, 0xbf810000u,
         }) {
        code[at++] = word;
    }
    return code;
}

alignas(256) constexpr auto AddressOffsetBaseCode = BuildAddressOffsetAllOpsCode(0x8000u);
alignas(256) constexpr auto AddressOffsetIgnoredBitsCode = BuildAddressOffsetAllOpsCode(0xffffu);

alignas(256) constexpr std::array<std::uint32_t, 71> AddressEdgeCode{
    0x34020084u, 0xe0381000u, 0x80000201u, 0xbf8c3f70u, 0x360e04ffu, 0x0000fffcu, 0x3a100e84u, 0xbe88037eu,
    0xbefe0381u, 0xd8340000u, 0x00000308u, 0xd8340000u, 0x00000307u, 0xd8340000u, 0x00000504u, 0xbf8cc07fu,
    0xda008000u, 0x00000002u, 0xbf8cc07fu, 0xd8d80000u, 0x0a000007u, 0xd8340000u, 0x00000307u, 0xd8340000u,
    0x00000504u, 0xbf8cc07fu, 0xda348000u, 0x00000002u, 0xbf8cc07fu, 0xd8d80000u, 0x0b000007u, 0xd8340000u,
    0x00000307u, 0xd8340000u, 0x00000504u, 0xbf8cc07fu, 0xda488000u, 0x00000002u, 0xbf8cc07fu, 0xd8d80000u,
    0x0c000007u, 0xd8340000u, 0x00000307u, 0xd8340000u, 0x00000504u, 0xbf8cc07fu, 0xda4c8000u, 0x00000002u,
    0xbf8cc07fu, 0xd8d80000u, 0x0d000007u, 0xd8340000u, 0x00000307u, 0xd8340000u, 0x00000504u, 0xbf8cc07fu,
    0xda548000u, 0x00000002u, 0xbf8cc07fu, 0xd8d80000u, 0x0e000007u, 0xd8d80000u, 0x0f000008u, 0xbf8cc07fu,
    0xbefe0308u, 0x34020086u, 0xe0781000u, 0x80010a01u, 0xe0781010u, 0x80010e01u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 67> PlainMisalignedCode{
    0x34020084u, 0xe0381000u, 0x80000201u, 0xbf8c3f70u, 0x360e04ffu, 0x0000fffcu, 0x4a100e84u, 0xbe88037eu,
    0xbefe0381u, 0xd8340000u, 0x00000408u, 0xd8340000u, 0x00000307u, 0xbf8cc07fu, 0xda000001u, 0x00000002u,
    0xbf8cc07fu, 0xd8d80000u, 0x0a000007u, 0xd8340000u, 0x00000307u, 0xbf8cc07fu, 0xda340001u, 0x00000002u,
    0xbf8cc07fu, 0xd8d80000u, 0x0b000007u, 0xd8340000u, 0x00000307u, 0xbf8cc07fu, 0xda480001u, 0x00000002u,
    0xbf8cc07fu, 0xd8d80000u, 0x0c000007u, 0xd8340000u, 0x00000307u, 0xbf8cc07fu, 0xda4c0001u, 0x00000002u,
    0xbf8cc07fu, 0xd8d80000u, 0x0d000007u, 0xd8340000u, 0x00000307u, 0xbf8cc07fu, 0xda540001u, 0x00000002u,
    0xbf8cc07fu, 0xd8d80000u, 0x0e000007u, 0xd8340000u, 0x00000307u, 0xbf8cc07fu, 0xda347fffu, 0x00000002u,
    0xbf8cc07fu, 0xd8d80000u, 0x0f000007u, 0xbf8cc07fu, 0xbefe0308u, 0x34020086u, 0xe0781000u, 0x80010a01u,
    0xe0781010u, 0x80010e01u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 102> FloatModesCode{
    0x34020084u, 0xe0381000u, 0x80000201u, 0x340c0086u, 0xbf8c3f70u, 0x4a0e0c98u, 0x380e0effu, 0x00040000u,
    0x4a100ca8u, 0x381010ffu, 0x80000000u, 0xd8340000u, 0x00000206u, 0xd8340004u, 0x00000306u, 0xd8340010u,
    0x00000206u, 0xd8340018u, 0x00000206u, 0xd8340020u, 0x00000306u, 0xd8340028u, 0x00000206u, 0xbf8cc07fu,
    0xda480001u, 0x00000006u, 0xd8480010u, 0x00000306u, 0xda488000u, 0x00000007u, 0xda488000u, 0x00000008u,
    0xbf8cc07fu, 0xd8d80000u, 0x0a000006u, 0xd8d80010u, 0x0d000006u, 0xd8d80018u, 0x10000006u, 0xd8d80028u,
    0x13000006u, 0xd8340000u, 0x00000206u, 0xd8340010u, 0x00000206u, 0xd8340018u, 0x00000206u, 0xd8340028u,
    0x00000206u, 0xbf8cc07fu, 0xda4c0001u, 0x00000006u, 0xd84c0010u, 0x00000306u, 0xda4c8000u, 0x00000007u,
    0xda4c8000u, 0x00000008u, 0xbf8cc07fu, 0xd8d80000u, 0x0b000006u, 0xd8d80010u, 0x0e000006u, 0xd8d80018u,
    0x11000006u, 0xd8d80028u, 0x14000006u, 0xd8340000u, 0x00000206u, 0xd8340010u, 0x00000206u, 0xd8340018u,
    0x00000206u, 0xd8340028u, 0x00000206u, 0xbf8cc07fu, 0xda540001u, 0x00000006u, 0xd8540010u, 0x00000306u,
    0xda548000u, 0x00000007u, 0xda548000u, 0x00000008u, 0xbf8cc07fu, 0xd8d80000u, 0x0c000006u, 0xd8d80010u,
    0x0f000006u, 0xd8d80018u, 0x12000006u, 0xd8d80028u, 0x15000006u, 0xbf8cc07fu, 0x34020086u, 0xe0781000u,
    0x80010a01u, 0xe0781010u, 0x80010e01u, 0xe0781020u, 0x80011201u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 171> Code{
    0x34020084, 0xe0381000, 0x80000201, 0x340c0082, 0xbf8c3f70, 0x4a0e0cff, 0x00001000, 0x4a100c80,
    0xd8340000, 0x00000207, 0xd8340000, 0x00000308, 0xda007c00, 0x00000007, 0xd8d80000, 0x0a000007,
    0x4a0e0cff, 0x00001080, 0x4a100cff, 0x00002080, 0xd8340000, 0x00000207, 0xd8340000, 0x00000308,
    0xda040400, 0x00000007, 0xd8d80000, 0x0b000007, 0x4a0e0cff, 0x00001100, 0x4a100cff, 0x00000100,
    0xd8340000, 0x00000207, 0xd8340000, 0x00000308, 0xda087c00, 0x00000007, 0xd8d80000, 0x0c000007,
    0x4a0e0cff, 0x00001180, 0x4a100cff, 0x00002180, 0xd8340000, 0x00000207, 0xd8340000, 0x00000308,
    0xda0c0400, 0x00000007, 0xd8d80000, 0x0d000007, 0x4a0e0cff, 0x00001200, 0x4a100cff, 0x00000200,
    0xd8340000, 0x00000207, 0xd8340000, 0x00000308, 0xda107c00, 0x00000007, 0xd8d80000, 0x0e000007,
    0x4a0e0cff, 0x00001280, 0x4a100cff, 0x00002280, 0xd8340000, 0x00000207, 0xd8340000, 0x00000308,
    0xda140400, 0x00000007, 0xd8d80000, 0x0f000007, 0x4a0e0cff, 0x00001300, 0x4a100cff, 0x00000300,
    0xd8340000, 0x00000207, 0xd8340000, 0x00000308, 0xda187c00, 0x00000007, 0xd8d80000, 0x10000007,
    0x4a0e0cff, 0x00001380, 0x4a100cff, 0x00002380, 0xd8340000, 0x00000207, 0xd8340000, 0x00000308,
    0xda1c0400, 0x00000007, 0xd8d80000, 0x11000007, 0x4a0e0cff, 0x00001400, 0x4a100cff, 0x00000400,
    0xd8340000, 0x00000207, 0xd8340000, 0x00000308, 0xda207c00, 0x00000007, 0xd8d80000, 0x12000007,
    0x4a0e0cff, 0x00001480, 0x4a100cff, 0x00002480, 0xd8340000, 0x00000207, 0xd8340000, 0x00000308,
    0xda240400, 0x00000007, 0xd8d80000, 0x13000007, 0x4a0e0cff, 0x00001500, 0x4a100cff, 0x00000500,
    0xd8340000, 0x00000207, 0xd8340000, 0x00000308, 0xda287c00, 0x00000007, 0xd8d80000, 0x14000007,
    0x4a0e0cff, 0x00001580, 0x4a100cff, 0x00002580, 0xd8340000, 0x00000207, 0xd8340000, 0x00000308,
    0xda2c0400, 0x00000007, 0xd8d80000, 0x15000007, 0x4a0e0cff, 0x00001600, 0x4a100cff, 0x00000600,
    0xd8340000, 0x00000207, 0xd8340000, 0x00000308, 0xda347c00, 0x00000007, 0xd8d80000, 0x16000007,
    0x34020086, 0xbf8cc07f, 0xe0781000, 0x80010a01, 0xe0781010, 0x80010e01, 0xe0781020, 0x80011201,
    0xe0781030, 0x80011601, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 85> FloatCode{
    0x34020086, 0x340c0082, 0x7e040281, 0x7e060282, 0x4a0e0cff, 0x00000100, 0x4a100cff, 0x00000200,
    0x4a120cff, 0x00000300, 0xd8340000, 0x00000308, 0xd8340000, 0x00000207, 0xbf8cc07f, 0xda480040,
    0x00000007, 0xbf8cc07f, 0xd8d80000, 0x0a000007, 0xbf8cc07f, 0xd8340000, 0x00000209, 0xbf8cc07f,
    0xd8480000, 0x00000309, 0xbf8cc07f, 0xd8d80000, 0x0d000009, 0x4a0e0cff, 0x00000400, 0x4a100cff,
    0x00000500, 0x4a120cff, 0x00000600, 0xd8340000, 0x00000308, 0xd8340000, 0x00000207, 0xbf8cc07f,
    0xda4c0040, 0x00000007, 0xbf8cc07f, 0xd8d80000, 0x0b000007, 0xbf8cc07f, 0xd8340000, 0x00000209,
    0xbf8cc07f, 0xd84c0000, 0x00000309, 0xbf8cc07f, 0xd8d80000, 0x0e000009, 0x4a0e0cff, 0x00000700,
    0x4a100cff, 0x00000800, 0x4a120cff, 0x00000900, 0xd8340000, 0x00000308, 0xd8340000, 0x00000207,
    0xbf8cc07f, 0xda540040, 0x00000007, 0xbf8cc07f, 0xd8d80000, 0x0c000007, 0xbf8cc07f, 0xd8340000,
    0x00000209, 0xbf8cc07f, 0xd8540000, 0x00000309, 0xbf8cc07f, 0xd8d80000, 0x0f000009, 0xbf8cc07f,
    0xe0781000, 0x80010a01, 0xe0781010, 0x80010e01, 0xbf810000,
};

void Fill(std::uint32_t tid, std::uint32_t* words) {
    const std::uint64_t seed = (tid + 1u) * 0x9e3779b97f4a7c15ull;
    const auto mixed = seed * 0xbf58476d1ce4e5b9ull;
    words[0] = tid % 4u == 0u ? tid % 7u : static_cast<std::uint32_t>(seed);
    words[1] = tid % 4u == 0u ? (tid * 3u) % 7u : tid % 4u == 1u ? words[0] : static_cast<std::uint32_t>(mixed >> 32u);
    words[2] = std::bit_cast<std::uint32_t>(static_cast<float>(static_cast<std::int32_t>(tid % 9u) - 4) * 1.75f + 0.5f);
    words[3] = std::bit_cast<std::uint32_t>(static_cast<float>(static_cast<std::int32_t>((tid * 5u) % 11u) - 5) * 0.625f + 0.25f);
}

ShaderRecompiler::RecompileResult Compile(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::optional<ShaderRecompiler::ShaderFloatMode>& floatMode = std::nullopt, std::uint32_t sharedMemoryBytes = 40960u) {
    std::vector<std::uint32_t> userData(8, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, sharedMemoryBytes / 4u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    request.context.floatMode = floatMode;
    return ShaderRecompiler::Recompile(request);
}

void Run(AgcDriver::VulkanDevice& device) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) Fill(tid, &Input[tid * Inputs]);
    Output.fill(0xdeadbeefu);
    const auto result = Compile(device, Code);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Code.data()));
    device.WaitIdle();
}

void CheckLanes() {
    constexpr std::array<const char*, 13> names{
        "ds_add_src2_u32", "ds_sub_src2_u32", "ds_rsub_src2_u32", "ds_inc_src2_u32", "ds_dec_src2_u32", "ds_min_src2_i32", "ds_max_src2_i32", "ds_min_src2_u32",
        "ds_max_src2_u32", "ds_and_src2_b32", "ds_or_src2_b32", "ds_xor_src2_b32", "ds_write_src2_b32",
    };
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const std::uint32_t* in = &Input[tid * Inputs];
        const std::uint32_t a = in[0];
        const std::uint32_t b = in[1];
        const auto sa = static_cast<std::int32_t>(a);
        const auto sb = static_cast<std::int32_t>(b);
        const std::array<std::uint32_t, 13> expected{
            a + b, a - b, b - a, a >= b ? 0u : a + 1u, (a == 0u || a > b) ? b : a - 1u,
            static_cast<std::uint32_t>(std::min(sa, sb)), static_cast<std::uint32_t>(std::max(sa, sb)), std::min(a, b), std::max(a, b),
            a & b, a | b, a ^ b, b,
        };
        for (std::uint32_t op = 0; op < expected.size(); ++op) {
            const std::uint32_t actual = Output[tid * Results + op];
            Require(actual == expected[op], "lds src2: lane " + std::to_string(tid) + " " + names[op] + " is " + Hex(actual) + ", expected " + Hex(expected[op]));
        }
    }
}

void CheckFloats(AgcDriver::VulkanDevice& device) {
    constexpr std::array<const char*, 3> names{"min", "max", "add"};
    constexpr std::array<std::uint32_t, 2> modes{0x00u, 0x30u};
    std::array<std::array<std::array<std::uint32_t, Results>, Threads>, 2> results{};
    for (std::uint32_t mode = 0; mode < modes.size(); ++mode) {
        Output.fill(0xdeadbeefu);
        const auto result = Compile(device, FloatCode, ShaderRecompiler::ShaderFloatMode{modes[mode], false, true, false});
        device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(FloatCode.data()));
        device.WaitIdle();
        for (std::uint32_t tid = 0; tid < Threads; ++tid) std::copy_n(&Output[tid * Results], Results, results[mode][tid].begin());
    }
    for (std::uint32_t mode = 0; mode < modes.size(); ++mode) {
        for (std::uint32_t op = 0; op < names.size(); ++op) {
            for (std::uint32_t tid = 0; tid < Threads; ++tid) {
                Require(results[mode][tid][op] == results[mode][tid][op + names.size()],
                    std::string("lds src2: ") + names[op] + " differs from ds_" + names[op] + "_f32 in mode " + Hex(modes[mode]));
            }
        }
    }
    const bool keepsDenormals = device.Target().float32DenormPreserve;
    for (std::uint32_t op = 0; op < names.size(); ++op) {
        if (op == 2u && !keepsDenormals) continue;
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            Require(results[0][tid][op] != results[1][tid][op], std::string("lds src2: ") + names[op] + " ignores the f32 denormal mode");
        }
    }
}

std::uint32_t ExpectedFloatMinMax(std::uint32_t oldBits, std::uint32_t srcBits, bool maxOp, bool flushInputs) {
    const auto mag = [](std::uint32_t v) { return v & 0x7fffffffu; };
    const auto isNan = [&](std::uint32_t v) { return mag(v) > 0x7f800000u; };
    const auto isSnan = [&](std::uint32_t v) { return isNan(v) && (v & 0x00400000u) == 0u; };
    const auto flush = [&](std::uint32_t v) { return (flushInputs && mag(v) < 0x00800000u) ? (v & 0x80000000u) : v; };
    const auto key = [](std::uint32_t v) { return (v & 0x80000000u) != 0u ? ~v : (v | 0x80000000u); };
    const std::uint32_t oldVal = flush(oldBits);
    const std::uint32_t srcVal = flush(srcBits);
    const bool pickSrc = maxOp ? (key(srcVal) > key(oldVal)) : (key(srcVal) < key(oldVal));
    std::uint32_t out = pickSrc ? srcVal : oldVal;
    if (isNan(oldVal)) out = srcVal;
    if (isNan(srcVal)) out = oldVal;
    if (isNan(oldVal) && isNan(srcVal)) out = srcVal;
    if (isSnan(oldVal)) out = oldVal | 0x00400000u;
    if (isSnan(srcVal)) out = srcVal | 0x00400000u;
    return out;
}

std::uint32_t ExpectedFloatAdd(std::uint32_t oldBits, std::uint32_t srcBits, bool flushInputs, bool flushResults) {
    const auto mag = [](std::uint32_t v) { return v & 0x7fffffffu; };
    const auto isNan = [&](std::uint32_t v) { return mag(v) > 0x7f800000u; };
    const auto flush = [&](std::uint32_t v, bool en) { return (en && mag(v) < 0x00800000u) ? (v & 0x80000000u) : v; };
    const float a = std::bit_cast<float>(flush(oldBits, flushInputs));
    const float b = std::bit_cast<float>(flush(srcBits, flushInputs));
    std::uint32_t out = flush(std::bit_cast<std::uint32_t>(a + b), flushResults);
    if (isNan(out)) out = 0xffc00000u;
    if (isNan(oldBits)) out = oldBits | 0x00400000u;
    if (isNan(srcBits)) out = srcBits | 0x00400000u;
    return out;
}

std::uint32_t ExpectedOpResult(std::uint32_t op, std::uint32_t a, std::uint32_t b, std::uint32_t floatA, std::uint32_t floatB) {
    const auto sa = static_cast<std::int32_t>(a);
    const auto sb = static_cast<std::int32_t>(b);
    switch (op) {
    case 0u: return a + b;
    case 1u: return a - b;
    case 2u: return b - a;
    case 3u: return a >= b ? 0u : a + 1u;
    case 4u: return (a == 0u || a > b) ? b : a - 1u;
    case 5u: return static_cast<std::uint32_t>(std::min(sa, sb));
    case 6u: return static_cast<std::uint32_t>(std::max(sa, sb));
    case 7u: return std::min(a, b);
    case 8u: return std::max(a, b);
    case 9u: return a & b;
    case 10u: return a | b;
    case 11u: return a ^ b;
    case 12u: return b;
    case 13u: return ExpectedFloatMinMax(floatA, floatB, false, true);
    case 14u: return ExpectedFloatMinMax(floatA, floatB, true, true);
    default: return ExpectedFloatAdd(floatA, floatB, true, true);
    }
}

void SpreadInactiveLanes(bool secondAddress) {
    for (std::uint32_t tid = 1; tid < Threads; ++tid) {
        Input[tid * Inputs] = 0x400u + tid * 0x10u;
        if (secondAddress) Input[tid * Inputs + 2] = 0x408u + tid * 0x10u;
    }
}

void CheckAddressOffsetAllOpsPass(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::string& label, bool misalign) {
    constexpr std::array<const char*, Operations> names{
        "ds_add_src2_u32", "ds_sub_src2_u32", "ds_rsub_src2_u32", "ds_inc_src2_u32",
        "ds_dec_src2_u32", "ds_min_src2_i32", "ds_max_src2_i32", "ds_min_src2_u32",
        "ds_max_src2_u32", "ds_and_src2_b32", "ds_or_src2_b32", "ds_xor_src2_b32",
        "ds_write_src2_b32", "ds_min_src2_f32", "ds_max_src2_f32", "ds_add_src2_f32",
    };
    constexpr std::array<std::uint32_t, 16> highs{
        0x0000u, 0x0001u, 0x0004u, 0x0003u, 0x0014u, 0x0005u, 0x0024u, 0x0015u,
        0x0034u, 0x0011u, 0x7ffeu, 0x8000u, 0x8008u, 0x7fffu, 0xffffu, 0x0035u,
    };
    constexpr std::array<std::uint32_t, 3> floatInits{0x3fc00000u, 0xc0200000u, 0x80000000u};
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const std::uint32_t high = misalign ? ((tid % 4u) == 0u ? 0u : (tid % 4u) == 1u ? 4u : 0x14u) : highs[tid % highs.size()];
        const std::uint32_t lowMisalign = misalign ? ((tid % 3u) + 1u) : 0u;
        const std::uint32_t initA = (tid % 4u == 0u) ? (tid % 7u) : (10u + tid * 3u);
        const std::uint32_t seedB = 100u + tid * 7u;
        Input[tid * Inputs] = initA;
        Input[tid * Inputs + 1] = seedB;
        Input[tid * Inputs + 2] = (high << 16u) | lowMisalign;
        Input[tid * Inputs + 3] = floatInits[tid % floatInits.size()];
    }
    Output.fill(0xdeadbeefu);
    const auto result = Compile(device, code, std::nullopt, 65536u);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    constexpr std::array<std::uint32_t, 4> seedFloats{0xc0200000u, 0x40a00000u, 0x41200000u, 0xc1200000u};
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const std::uint32_t initA = Input[tid * Inputs];
        const std::uint32_t seedB = Input[tid * Inputs + 1];
        const std::uint32_t packed = Input[tid * Inputs + 2];
        const std::uint32_t floatA = Input[tid * Inputs + 3];
        for (std::uint32_t op = 0; op < Operations; ++op) {
            const std::uint32_t slot = tid * SliceBytes + op * SlotBytes;
            const std::uint32_t address = slot + packed;
            const std::uint32_t base = address & 0x1ffffu;
            const std::uint32_t target = base & ~3u;
            const std::uint32_t source = (base + static_cast<std::uint32_t>(static_cast<std::int32_t>(address) >> 17) * 4u) & ~3u;
            std::uint32_t want = op >= 13u ? floatA : initA;
            if (target < 65536u) {
                Require(target == slot, "lds src2 address offset " + label + ": lane " + std::to_string(tid) + " leaves its slot");
                std::uint32_t bVal = 0u;
                std::uint32_t floatB = 0u;
                if (source == slot) {
                    bVal = initA;
                    floatB = floatA;
                } else if (source < 65536u) {
                    const std::uint32_t seed = (source - slot - 8u) / 0x20u;
                    Require(source > slot && (source - slot - 8u) % 0x20u == 0u && seed < seedFloats.size(), "lds src2 address offset " + label + ": lane " + std::to_string(tid) + " reads LDS the test never wrote");
                    bVal = seedB + seed + 1u;
                    floatB = seedFloats[seed];
                }
                want = ExpectedOpResult(op, initA, bVal, floatA, floatB);
            }
            const std::uint32_t actual = Output[tid * Results + op];
            Require(actual == want, "lds src2 address offset " + label + ": lane " + std::to_string(tid) + " " + names[op] + " is " + Hex(actual) + ", expected " + Hex(want));
        }
    }
}

void CheckAddressOffsetEdges(AgcDriver::VulkanDevice& device) {
    struct EdgeCase {
        std::uint32_t address;
        std::uint32_t valA;
        std::uint32_t addrB;
        std::uint32_t valB;
        std::uint32_t sharedBytes;
        bool skipped;
        bool oob;
        const char* name;
    };
    constexpr std::array<EdgeCase, 16> cases{{
        {0x00000000u, 0x3fc00000u, 0x0000u, 0x3fc00000u, 65536u, false, false, "zero B = A"},
        {0x00048000u, 0xbfc00000u, 0x8008u, 0x40200000u, 65536u, false, false, "A[31:17] = 2 B = A + 8"},
        {0x00028000u, 0x3fc00000u, 0x8004u, 0x40200000u, 65536u, false, false, "bit17 B = A + 4"},
        {0x20008000u, 0xbfc00000u, 0xc000u, 0x40200000u, 65536u, false, false, "bit29 B = A + 0x4000"},
        {0x40001000u, 0xbfc00000u, 0x9000u, 0x40200000u, 65536u, false, false, "bit30 B = A + 0x8000"},
        {0xfffe8010u, 0x3fc00000u, 0x800cu, 0x40200000u, 65536u, false, false, "A[31:17] = -1 B = A - 4"},
        {0x00820000u, 0x3fc00000u, 0x0104u, 0x40200000u, 65536u, false, false, "bit23+bit17 B = 0x104"},
        {0x00048003u, 0xbfc00000u, 0x8008u, 0x40200000u, 65536u, false, false, "misaligned A rounds down"},
        {0x7ffe0000u, 0xbfc00000u, 0xfffcu, 0x40200000u, 65536u, false, false, "last dword B = 0xfffc"},
        {0x7ffe0004u, 0x3fc00000u, 0xfffcu, 0x40200000u, 65536u, false, true, "B = 0x10000 oob"},
        {0x80008000u, 0x3fc00000u, 0x4000u, 0x40200000u, 65536u, false, true, "A[31:17] = -0x4000 oob"},
        {0x00018000u, 0x3fc00000u, 0x8008u, 0x40200000u, 65536u, true, false, "bit16 A past LDS"},
        {0x00038000u, 0x3fc00000u, 0x8008u, 0x40200000u, 65536u, true, false, "bit16+bit17 A past LDS"},
        {0x00810000u, 0x3fc00000u, 0x0108u, 0x40200000u, 65536u, true, false, "bit23+bit16 A past LDS"},
        {0x07800ff8u, 0x3fc00000u, 0x1ef8u, 0x40200000u, 4096u, false, true, "small LDS 4096 oob"},
        {0x07800ff8u, 0x3fc00000u, 0x1ef8u, 0x40200000u, 8192u, false, false, "LDS 8192 in bounds"},
    }};
    const auto compiled64 = Compile(device, AddressEdgeCode, std::nullopt, 65536u);
    const auto compiled4 = Compile(device, AddressEdgeCode, std::nullopt, 4096u);
    const auto compiled8 = Compile(device, AddressEdgeCode, std::nullopt, 8192u);
    for (const auto& entry : cases) {
        Input.fill(0u);
        SpreadInactiveLanes(true);
        Input[0] = entry.address;
        Input[1] = entry.valA;
        Input[2] = entry.addrB;
        Input[3] = entry.valB;
        Output.fill(0xdeadbeefu);
        const auto& compiled = entry.sharedBytes == 4096u ? compiled4 : entry.sharedBytes == 8192u ? compiled8 : compiled64;
        device.Dispatch(compiled, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(AddressEdgeCode.data()));
        device.WaitIdle();
        const std::uint32_t b = entry.oob ? 0u : entry.valB;
        const std::uint32_t neighbor = ((entry.address & 0xfffcu) ^ 4u) == entry.addrB ? entry.valB : entry.valA;
        const std::array<std::uint32_t, 6> expected{
            entry.skipped ? entry.valA : entry.valA + b,
            entry.skipped ? entry.valA : b,
            entry.skipped ? entry.valA : ExpectedFloatMinMax(entry.valA, b, false, true),
            entry.skipped ? entry.valA : ExpectedFloatMinMax(entry.valA, b, true, true),
            entry.skipped ? entry.valA : ExpectedFloatAdd(entry.valA, b, true, true),
            neighbor,
        };
        for (std::uint32_t idx = 0; idx < expected.size(); ++idx) {
            Require(Output[idx] == expected[idx],
                std::string("lds src2 edge ") + entry.name + " col " + std::to_string(idx) + " is " + Hex(Output[idx]) + ", expected " + Hex(expected[idx]));
        }
    }
}

void CheckPlainMisalignedAndBounds(AgcDriver::VulkanDevice& device) {
    struct PlainCase {
        std::uint32_t address;
        std::uint32_t sharedBytes;
        bool misaligned;
        const char* name;
    };
    constexpr std::array<PlainCase, 5> cases{{
        {0x1001u, 10240u, true, "misalign +1"},
        {0x1002u, 10240u, true, "misalign +2"},
        {0x1003u, 10240u, true, "misalign +3"},
        {0x0000u, 10240u, false, "negative B=-4 oob"},
        {0x0ffcu, 4096u, false, "B=0x1000 small lds oob"},
    }};
    const auto compiled10 = Compile(device, PlainMisalignedCode, std::nullopt, 10240u);
    const auto compiled4 = Compile(device, PlainMisalignedCode, std::nullopt, 4096u);
    for (const auto& entry : cases) {
        Input.fill(0u);
        SpreadInactiveLanes(false);
        Input[0] = entry.address;
        Input[1] = 0xbfc00000u;
        Input[2] = 0x40200000u;
        Output.fill(0xdeadbeefu);
        device.Dispatch(entry.sharedBytes == 4096u ? compiled4 : compiled10, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(PlainMisalignedCode.data()));
        device.WaitIdle();
        if (entry.misaligned) {
            const std::uint32_t a = Input[1];
            const std::uint32_t b = Input[2];
            const std::array<std::uint32_t, 5> expected{a + b, b, ExpectedFloatMinMax(a, b, false, true), ExpectedFloatMinMax(a, b, true, true), ExpectedFloatAdd(a, b, true, true)};
            for (std::uint32_t idx = 0; idx < expected.size(); ++idx) {
                Require(Output[idx] == expected[idx], std::string("lds src2 plain ") + entry.name + " col " + std::to_string(idx) + " is " + Hex(Output[idx]) + ", expected " + Hex(expected[idx]));
            }
        } else if (entry.address == 0u) {
            Require(Output[1] == Input[2], std::string("lds src2 plain ") + entry.name + " write offset+4 is " + Hex(Output[1]));
            Require(Output[5] == 0u, std::string("lds src2 plain ") + entry.name + " write offset-4 is " + Hex(Output[5]));
        } else {
            Require(Output[1] == 0u, std::string("lds src2 plain ") + entry.name + " write offset+4 is " + Hex(Output[1]));
        }
    }
}

void CheckFloatModesAndNans(AgcDriver::VulkanDevice& device) {
    constexpr std::array<std::uint32_t, 32> lhs{
        0x00000000u, 0x00000000u, 0x80000000u, 0x3f800000u, 0xbf800000u, 0x7f800000u, 0xff800000u, 0x00000001u,
        0x00000000u, 0x80000001u, 0x00000001u, 0x3f800000u, 0x7fc00000u, 0x3f800000u, 0x7fc00000u, 0x7fc00123u,
        0xffc00000u, 0x7fc00000u, 0x7f800001u, 0x3f800000u, 0x7f800001u, 0x7fc00000u, 0x7f800001u, 0x7f800123u,
        0xff800001u, 0x7f800001u, 0x00000001u, 0x7f800001u, 0x7f800000u, 0x7f800001u, 0x00400000u, 0x807fffffu,
    };
    constexpr std::array<std::uint32_t, 32> rhs{
        0x00000000u, 0x80000000u, 0x00000000u, 0xbf800000u, 0x3f800000u, 0xff800000u, 0x7f800000u, 0x00000000u,
        0x00000001u, 0x80000000u, 0x80000001u, 0x00000001u, 0x3f800000u, 0x7fc00000u, 0x7fc00123u, 0x7fc00000u,
        0x7fc00000u, 0x7fc00000u, 0x3f800000u, 0x7f800001u, 0x7fc00000u, 0x7f800001u, 0x7f800123u, 0x7f800001u,
        0x7f800001u, 0xff800001u, 0x7f800001u, 0x00000001u, 0x7f800001u, 0x7f800000u, 0x00800000u, 0x80800000u,
    };
    const bool keepsDenormals = device.Target().float32DenormPreserve;
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        Input[tid * Inputs] = lhs[tid];
        Input[tid * Inputs + 1] = rhs[tid];
        Input[tid * Inputs + 2] = 0u;
        Input[tid * Inputs + 3] = 0u;
    }
    for (const bool ieee : {false, true}) {
        for (const std::uint32_t mode : {0x00u, 0x10u, 0x20u, 0x30u}) {
            Output.fill(0xdeadbeefu);
            const auto compiled = Compile(device, FloatModesCode, ShaderRecompiler::ShaderFloatMode{mode, false, ieee, false});
            device.Dispatch(compiled, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(FloatModesCode.data()));
            device.WaitIdle();
            const bool flushIn = ((mode >> 4u) & 1u) == 0u;
            const bool flushOut = ((mode >> 5u) & 1u) == 0u;
            for (std::uint32_t tid = 0; tid < Threads; ++tid) {
                const std::array<std::uint32_t, 3> expPair{
                    ExpectedFloatMinMax(lhs[tid], rhs[tid], false, flushIn),
                    ExpectedFloatMinMax(lhs[tid], rhs[tid], true, flushIn),
                    ExpectedFloatAdd(lhs[tid], rhs[tid], flushIn, flushOut),
                };
                const std::array<std::uint32_t, 3> expOob{
                    ExpectedFloatMinMax(lhs[tid], 0u, false, flushIn),
                    ExpectedFloatMinMax(lhs[tid], 0u, true, flushIn),
                    ExpectedFloatAdd(lhs[tid], 0u, flushIn, flushOut),
                };
                for (std::uint32_t op = 0; op < 3u; ++op) {
                    const std::uint32_t plain = Output[tid * Results + op];
                    const std::uint32_t ref = Output[tid * Results + 3u + op];
                    const std::uint32_t addrSrc2 = Output[tid * Results + 6u + op];
                    const std::uint32_t oobSrc2 = Output[tid * Results + 9u + op];
                    Require(plain == ref, "lds src2 float: plain differs from non-src2 at lane " + std::to_string(tid));
                    Require(addrSrc2 == ref, "lds src2 float: offset1[7] differs from non-src2 at lane " + std::to_string(tid));
                    if (op == 2u && !flushOut && !keepsDenormals) continue;
                    if (op == 2u && !flushIn && !keepsDenormals) continue;
                    Require(plain == expPair[op], "lds src2 float: mismatch vs gfx1010 ref at lane " + std::to_string(tid) + " got " + Hex(plain) + " exp " + Hex(expPair[op]));
                    Require(oobSrc2 == expOob[op], "lds src2 float oob: mismatch vs gfx1010 ref at lane " + std::to_string(tid) + " got " + Hex(oobSrc2) + " exp " + Hex(expOob[op]));
                }
            }
        }
    }
}

void CheckAddressOffset(AgcDriver::VulkanDevice& device) {
    CheckAddressOffsetAllOpsPass(device, AddressOffsetBaseCode, "offset 0x8000", false);
    CheckAddressOffsetAllOpsPass(device, AddressOffsetBaseCode, "misaligned 0x8000", true);
    CheckAddressOffsetAllOpsPass(device, AddressOffsetIgnoredBitsCode, "offset 0xffff", false);
    CheckAddressOffsetEdges(device);
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Run(*device);
        CheckLanes();
        CheckAddressOffset(*device);
        CheckPlainMisalignedAndBounds(*device);
        CheckFloats(*device);
        CheckFloatModesAndNans(*device);
        std::puts("lds src2 tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
