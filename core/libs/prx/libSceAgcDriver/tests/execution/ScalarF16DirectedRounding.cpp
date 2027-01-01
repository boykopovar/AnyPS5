#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <span>
#include <stdexcept>
#include <vector>

namespace {

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Results = 8;
alignas(256) std::array<std::uint32_t, Threads * 4> Input{};
alignas(256) std::array<std::uint32_t, Threads * Results> Output{};
alignas(256) constexpr std::array<std::uint32_t, 18> Code{
    0x34020084, 0x34060085, 0xe0381000, 0x80000401, 0xbf8c3f70,
    0x64140b04,
    0x66160b04,
    0x68180905,
    0x6a1a0b04,
    0xd74b000e, 0x041a0b04,
    0x7e1e0306, 0x6c1e0b04,
    0xe0781000, 0x80010a03, 0xe0741010, 0x80010e03, 0xbf810000,
};

struct Row {
    std::uint32_t a;
    std::uint32_t b;
    std::uint32_t c;
    std::array<std::array<std::uint32_t, 4>, 6> expected;
};

constexpr std::array<Row, 16> Rows{{
    {0x3c00, 0x1000, 0x0000, {{{0x3c01, 0x3bff, 0x1000, 0x1000}, {0x3c01, 0x3bff, 0x1000, 0x1000}, {0x3c00, 0x3bff, 0x1000, 0x1000}, {0x3c00, 0x3bff, 0x1000, 0x1000}, {0x3c00, 0x3bff, 0x1000, 0x1000}, {0x3c00, 0x3bff, 0x1000, 0x1000}}}},
    {0x3c00, 0x9000, 0x0000, {{{0x3bff, 0x3c01, 0x9000, 0x9000}, {0x3bff, 0x3c01, 0x9000, 0x9000}, {0x3bff, 0x3c00, 0x9000, 0x9000}, {0x3bff, 0x3c00, 0x9000, 0x9000}, {0x3bff, 0x3c00, 0x9000, 0x9000}, {0x3bff, 0x3c00, 0x9000, 0x9000}}}},
    {0x7bff, 0x7bff, 0x0000, {{{0x7c00, 0x0000, 0x7c00, 0x7c00}, {0x7c00, 0x0000, 0x7c00, 0x7c00}, {0x7bff, 0x8000, 0x7bff, 0x7bff}, {0x7bff, 0x8000, 0x7bff, 0x7bff}, {0x7bff, 0x0000, 0x7bff, 0x7bff}, {0x7bff, 0x0000, 0x7bff, 0x7bff}}}},
    {0x0400, 0x83ff, 0x0000, {{{0x0400, 0x0400, 0x8000, 0x0000}, {0x0001, 0x07ff, 0x8000, 0x8000}, {0x0400, 0x0400, 0x8000, 0x8000}, {0x0001, 0x07ff, 0x8001, 0x8001}, {0x0400, 0x0400, 0x8000, 0x0000}, {0x0001, 0x07ff, 0x8000, 0x8000}}}},
    {0x3c00, 0xbc00, 0x0000, {{{0x0000, 0x4000, 0xbc00, 0xbc00}, {0x0000, 0x4000, 0xbc00, 0xbc00}, {0x8000, 0x4000, 0xbc00, 0xbc00}, {0x8000, 0x4000, 0xbc00, 0xbc00}, {0x0000, 0x4000, 0xbc00, 0xbc00}, {0x0000, 0x4000, 0xbc00, 0xbc00}}}},
    {0x0000, 0x8000, 0x8000, {{{0x0000, 0x0000, 0x8000, 0x8000}, {0x0000, 0x0000, 0x8000, 0x8000}, {0x8000, 0x0000, 0x8000, 0x8000}, {0x8000, 0x0000, 0x8000, 0x8000}, {0x0000, 0x0000, 0x8000, 0x8000}, {0x0000, 0x0000, 0x8000, 0x8000}}}},
    {0x3c01, 0x3c01, 0x8000, {{{0x4001, 0x0000, 0x3c03, 0x3c03}, {0x4001, 0x0000, 0x3c03, 0x3c03}, {0x4001, 0x8000, 0x3c02, 0x3c02}, {0x4001, 0x8000, 0x3c02, 0x3c02}, {0x4001, 0x0000, 0x3c02, 0x3c02}, {0x4001, 0x0000, 0x3c02, 0x3c02}}}},
    {0x0200, 0x3800, 0x8000, {{{0x3800, 0xb800, 0x0000, 0x0000}, {0x3801, 0xb7ff, 0x0100, 0x0100}, {0x3800, 0xb800, 0x0000, 0x8000}, {0x3800, 0xb800, 0x0100, 0x0100}, {0x3800, 0xb800, 0x0000, 0x0000}, {0x3800, 0xb7ff, 0x0100, 0x0100}}}},
    {0x0401, 0x3bff, 0x0000, {{{0x3c00, 0xbbfe, 0x0401, 0x0401}, {0x3c00, 0xbbfe, 0x0401, 0x0401}, {0x3bff, 0xbbff, 0x0400, 0x0400}, {0x3bff, 0xbbff, 0x0400, 0x0400}, {0x3bff, 0xbbfe, 0x0400, 0x0400}, {0x3bff, 0xbbfe, 0x0400, 0x0400}}}},
    {0x7bff, 0x3c01, 0xfbff, {{{0x7c00, 0x7bff, 0x7c00, 0x53ff}, {0x7c00, 0x7bff, 0x7c00, 0x53ff}, {0x7bff, 0x7bfe, 0x7bff, 0x53ff}, {0x7bff, 0x7bfe, 0x7bff, 0x53ff}, {0x7bff, 0x7bfe, 0x7bff, 0x53ff}, {0x7bff, 0x7bfe, 0x7bff, 0x53ff}}}},
    {0x00b3, 0x80cc, 0x011c, {{{0x0000, 0x0000, 0x8000, 0x0000}, {0x8019, 0x017f, 0x8000, 0x011c}, {0x8000, 0x0000, 0x8000, 0x8000}, {0x8019, 0x017f, 0x8001, 0x011b}, {0x0000, 0x0000, 0x8000, 0x0000}, {0x8019, 0x017f, 0x8000, 0x011b}}}},
    {0x821d, 0x8221, 0x82cc, {{{0x8000, 0x0000, 0x0000, 0x0000}, {0x843e, 0x0004, 0x0001, 0x82cb}, {0x8000, 0x8000, 0x0000, 0x8000}, {0x843e, 0x0004, 0x0000, 0x82cc}, {0x8000, 0x0000, 0x0000, 0x0000}, {0x843e, 0x0004, 0x0000, 0x82cb}}}},
    {0xcc1e, 0xfbff, 0xbd5a, {{{0xfbff, 0x7bff, 0x7c00, 0x7c00}, {0xfbff, 0x7bff, 0x7c00, 0x7c00}, {0xfc00, 0x7bfe, 0x7bff, 0x7bff}, {0xfc00, 0x7bfe, 0x7bff, 0x7bff}, {0xfbff, 0x7bfe, 0x7bff, 0x7bff}, {0xfbff, 0x7bfe, 0x7bff, 0x7bff}}}},
    {0xfbff, 0xcb69, 0x4da0, {{{0xfbff, 0xfbfe, 0x7c00, 0x7c00}, {0xfbff, 0xfbfe, 0x7c00, 0x7c00}, {0xfc00, 0xfbff, 0x7bff, 0x7bff}, {0xfc00, 0xfbff, 0x7bff, 0x7bff}, {0xfbff, 0xfbfe, 0x7bff, 0x7bff}, {0xfbff, 0xfbfe, 0x7bff, 0x7bff}}}},
    {0x7bff, 0xbc41, 0xba32, {{{0x7bff, 0x7c00, 0xfbff, 0xfbff}, {0x7bff, 0x7c00, 0xfbff, 0xfbff}, {0x7bfe, 0x7bff, 0xfc00, 0xfc00}, {0x7bfe, 0x7bff, 0xfc00, 0xfc00}, {0x7bfe, 0x7bff, 0xfbff, 0xfbff}, {0x7bfe, 0x7bff, 0xfbff, 0xfbff}}}},
    {0xc675, 0xfbff, 0xd05b, {{{0xfbff, 0x7bff, 0x7c00, 0x7c00}, {0xfbff, 0x7bff, 0x7c00, 0x7c00}, {0xfc00, 0x7bfe, 0x7bff, 0x7bff}, {0xfc00, 0x7bfe, 0x7bff, 0x7bff}, {0xfbff, 0x7bfe, 0x7bff, 0x7bff}, {0xfbff, 0x7bfe, 0x7bff, 0x7bff}}}},
}};

constexpr std::array<const char*, 6> Names{"v_add_f16", "v_sub_f16", "v_subrev_f16", "v_mul_f16", "v_fma_f16", "v_fmac_f16"};
constexpr std::array<std::uint32_t, 6> Column{0, 1, 1, 2, 3, 3};

std::array<std::uint32_t, 4> Descriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        std::vector<std::uint32_t> userData(8);
        const auto input = Descriptor(Input.data(), sizeof(Input));
        const auto output = Descriptor(Output.data(), sizeof(Output));
        std::copy(input.begin(), input.end(), userData.begin());
        std::copy(output.begin(), output.end(), userData.begin() + 4);
        const std::span<const std::uint32_t> code(Code);
        const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
        const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            const auto& row = Rows[tid % Rows.size()];
            Input[tid * 4u] = row.a;
            Input[tid * 4u + 1u] = row.b;
            Input[tid * 4u + 2u] = row.c;
        }
        std::uint64_t compared = 0u;
        for (const bool integer : {false, true}) {
            auto target = device->Target();
            std::vector<std::uint32_t> capabilities(target.supportedCapabilities.begin(), target.supportedCapabilities.end());
            if (integer) std::erase(capabilities, 10u);
            target.supportedCapabilities = capabilities;
            target.featureDigestSealed = false;
            for (std::uint32_t rounding = 1u; rounding < 4u; ++rounding) {
                for (const std::uint32_t denorm : {0u, 2u, 3u}) {
                    for (const bool ieee : {false, true}) {
                        for (const bool overflow : {false, true}) {
                            ShaderRecompiler::RecompileRequest request{
                                {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
                                {32, 0, userData, compute, std::nullopt, std::nullopt, memory}, target, {0, 0, 0, 128}
                            };
                            request.useCache = false;
                            request.context.floatMode = ShaderRecompiler::ShaderFloatMode{0x30u | (rounding << 2u) | (denorm << 6u), true, ieee, overflow};
                            const auto result = ShaderRecompiler::Recompile(request);
                            Output.fill(0xdeadbeefu);
                            device->Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
                            device->WaitIdle();
                            const std::uint32_t table = (rounding - 1u) * 2u + (denorm == 3u ? 1u : 0u);
                            for (std::uint32_t tid = 0; tid < Threads; ++tid) {
                                const auto& row = Rows[tid % Rows.size()];
                                for (std::uint32_t op = 0; op < Names.size(); ++op) {
                                    std::uint32_t expected = row.expected[table][Column[op]];
                                    if (overflow && (expected & 0x7fffu) == 0x7c00u) expected = (expected & 0x8000u) | 0x7bffu;
                                    const std::uint32_t actual = Output[tid * Results + op];
                                    if (actual != expected) {
                                        std::printf("integer=%u round=%u denorm=%u ieee=%u overflow=%u row=%u %s(0x%04x, 0x%04x, 0x%04x) is 0x%08x, expected 0x%08x\n", integer, rounding, denorm, ieee, overflow,
                                                    tid % static_cast<std::uint32_t>(Rows.size()), Names[op], row.a, row.b, row.c, actual, expected);
                                        throw std::runtime_error("scalar f16 directed rounding mismatch");
                                    }
                                    ++compared;
                                }
                            }
                        }
                    }
                }
            }
        }
        std::cout << "scalar f16 directed rounding: " << compared << " words passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
