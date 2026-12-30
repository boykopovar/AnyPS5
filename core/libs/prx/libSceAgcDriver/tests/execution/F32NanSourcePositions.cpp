#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 160;
constexpr std::uint32_t Inputs = 4;
constexpr std::uint32_t Results = 16;
constexpr std::uint32_t Operations = 12;
constexpr std::uint32_t Sign = 0x80000000u;
constexpr std::uint32_t Infinity = 0x7f800000u;
constexpr std::uint32_t DefaultNan = 0xffc00000u;
alignas(256) std::array<std::uint32_t, Threads * Inputs> Input{};
alignas(256) std::array<std::uint32_t, Threads * Results> Output{};

alignas(256) constexpr std::array<std::uint32_t, 31> Code{
    0x34020084u, 0x34060086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u, 0x7d8a0e80u,
    0x06140b04u, 0x08160b04u, 0x0a180b04u, 0x101a0b04u, 0xd54b000eu, 0x041a0b04u,
    0x7e1e0306u, 0x561e0b04u, 0x0e200b04u, 0xcc200011u, 0x041a0b04u, 0xd54b0012u,
    0xa41a0b04u, 0xd5030213u, 0x22020b04u, 0xd56f0014u, 0x041a0b04u, 0x102a0904u,
    0xe0781000u, 0x80010a03u, 0xe0781010u, 0x80010e03u, 0xe0781020u, 0x80011203u,
    0xbf810000u,
};

constexpr const char* Names[Operations] = {
    "v_add_f32",
    "v_sub_f32",
    "v_subrev_f32",
    "v_mul_f32",
    "v_fma_f32",
    "v_fmac_f32",
    "v_mul_legacy_f32",
    "v_fma_mix_f32",
    "v_fma_f32 -v4 v5 -v6",
    "v_add_f32 -v4 |v5|",
    "v_div_fmas_f32",
    "v_mul_f32 v4 v4"
};

bool IsNan(std::uint32_t value) {
    return (value & 0x7fffffffu) > Infinity;
}

std::uint32_t NanOf(std::uint32_t position, std::uint32_t kind) {
    const std::uint32_t quiet = kind < 2u ? 0x00400000u : 0u;
    return ((kind & 1u) != 0u ? Sign : 0u) | Infinity | quiet | ((position + 1u) << 12u) | (kind + 1u);
}

std::vector<std::array<std::uint32_t, 3>> Rows() {
    constexpr std::uint32_t Plain[3] = {0x3f800000u, 0xc0000000u, 0x3f000000u};
    std::vector<std::array<std::uint32_t, 3>> rows;
    const auto choose = [&](std::uint32_t position, std::uint32_t index) { return index == 0u ? Plain[position] : NanOf(position, index - 1u); };
    for (std::uint32_t a = 0; a < 5u; ++a) {
        for (std::uint32_t b = 0; b < 5u; ++b) {
            for (std::uint32_t c = 0; c < 5u; ++c) rows.push_back({choose(0u, a), choose(1u, b), choose(2u, c)});
        }
    }
    for (std::uint32_t c = 0; c < 5u; ++c) {
        rows.push_back({Infinity, 0u, choose(2u, c)});
        rows.push_back({Sign, Sign | Infinity, choose(2u, c)});
    }
    rows.push_back({Infinity, 0x3f800000u, Sign | Infinity});
    rows.push_back({Infinity, Infinity, 0x3f800000u});
    rows.push_back({0u, 0u, 0u});
    rows.push_back({Sign, NanOf(1u, 0u), 0x3f800000u});
    rows.push_back({NanOf(0u, 3u), 0u, 0x3f800000u});
    const std::array<std::uint32_t, 12> pool{0u, Sign, 0x3f800000u, 0xbf800000u, Infinity, Sign | Infinity, NanOf(0u, 0u), NanOf(1u, 1u), NanOf(2u, 2u), NanOf(0u, 3u), 0x40000000u, 0x7fffffffu};
    std::uint32_t state = 0x2545f491u;
    const auto next = [&] {
        state = state * 1664525u + 1013904223u;
        return pool[(state >> 24u) % pool.size()];
    };
    while (rows.size() < Threads) {
        const std::uint32_t a = next();
        const std::uint32_t b = next();
        rows.push_back({a, b, next()});
    }
    return rows;
}

float Float(std::uint32_t bits) {
    return std::bit_cast<float>(bits);
}

std::uint32_t Bits(float value) {
    return std::bit_cast<std::uint32_t>(value);
}

std::uint32_t Propagate(std::initializer_list<std::uint32_t> sources, std::uint32_t host, bool ieee) {
    for (const std::uint32_t source : sources) {
        if (IsNan(source)) return ieee ? source | 0x00400000u : source;
    }
    return IsNan(host) ? DefaultNan : host;
}

std::uint32_t Fma(std::uint32_t a, std::uint32_t b, std::uint32_t c, bool ieee) {
    const auto magnitude = [](std::uint32_t value) { return value & 0x7fffffffu; };
    const bool invalid = (magnitude(a) == Infinity && magnitude(b) == 0u) || (magnitude(b) == Infinity && magnitude(a) == 0u);
    const std::uint32_t host = Bits(std::fma(Float(a), Float(b), Float(c)));
    return invalid ? Propagate({a, b}, host, ieee) : Propagate({a, b, c}, host, ieee);
}

std::array<std::uint32_t, Operations> Expected(const std::array<std::uint32_t, 3>& row, bool ieee) {
    const std::uint32_t a = row[0];
    const std::uint32_t b = row[1];
    const std::uint32_t c = row[2];
    const bool legacyZero = (a & 0x7fffffffu) == 0u || (b & 0x7fffffffu) == 0u;
    return {
        Propagate({a, b}, Bits(Float(a) + Float(b)), ieee),
        Propagate({a, b ^ Sign}, Bits(Float(a) - Float(b)), ieee),
        Propagate({a ^ Sign, b}, Bits(Float(b) - Float(a)), ieee),
        Propagate({a, b}, Bits(Float(a) * Float(b)), ieee),
        Fma(a, b, c, ieee),
        Fma(a, b, c, ieee),
        legacyZero ? 0u : Propagate({a, b}, Bits(Float(a) * Float(b)), ieee),
        Fma(a, b, c, ieee),
        Fma(a ^ Sign, b, c ^ Sign, ieee),
        Propagate({a ^ Sign, b & 0x7fffffffu}, Bits(Float(b & 0x7fffffffu) - Float(a)), ieee),
        Fma(a, b, c, ieee),
        Propagate({a}, Bits(Float(a) * Float(a)), ieee)
    };
}

std::size_t SplitRegions(std::span<const std::uint32_t> words) {
    std::size_t regions = 0;
    for (std::size_t at = 5; at < words.size() && (words[at] >> 16u) != 0u; at += words[at] >> 16u) {
        if ((words[at] & 0xffffu) == spv::OpSelectionMerge && words[at + 2u] == spv::SelectionControlDontFlattenMask) ++regions;
    }
    return regions;
}

void Run(AgcDriver::VulkanDevice& device, const std::vector<std::array<std::uint32_t, 3>>& rows, const std::optional<ShaderRecompiler::ShaderFloatMode>& floatMode, bool fused, bool inlined) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        std::copy(rows[tid].begin(), rows[tid].end(), Input.begin() + tid * Inputs);
        Input[tid * Inputs + 3u] = 0u;
    }
    Output.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(8, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const std::span<const std::uint32_t> code(Code);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    request.context.floatMode = floatMode;
    request.target.fusedExactArithmetic = fused;
    request.target.inlineNanRepairs = inlined;
    const auto result = ShaderRecompiler::Recompile(request);
    if (ShaderRecompiler::ExactF32Arithmetic()) Require((SplitRegions(result.spirv.Words()) == 0u) == inlined, std::string("f32 nan source positions: the module ") + (inlined ? "splits" : "does not split") + " its arithmetic into a copy without NaN repairs and an exact one");
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

std::size_t Check(const std::vector<std::array<std::uint32_t, 3>>& rows, bool ieee, const std::string& mode) {
    std::size_t failures = 0;
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto expected = Expected(rows[tid], ieee);
        for (std::uint32_t index = 0; index < Operations; ++index) {
            const std::uint32_t actual = Output[tid * Results + index];
            if (!ShaderRecompiler::ExactF32Arithmetic() && IsNan(expected[index]) && IsNan(actual)) continue;
            if (actual == expected[index]) continue;
            if (++failures <= 16u) {
                std::cerr << "f32 nan source positions: " << mode << " " << Names[index] << "(" << Hex(rows[tid][0]) << ", " << Hex(rows[tid][1]) << ", " << Hex(rows[tid][2]) << ") is " << Hex(actual) << ", expected " << Hex(expected[index]) << '\n';
            }
        }
    }
    return failures;
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto rows = Rows();
        Require(rows.size() == Threads, "f32 nan source positions: the row table does not fill the workgroup");
        std::size_t failures = 0;
        const bool expected = (device->DriverId() == VK_DRIVER_ID_NVIDIA_PROPRIETARY || device->DriverId() == VK_DRIVER_ID_AMD_PROPRIETARY) && std::getenv("APS5_SPLIT_NAN_REPAIRS") == nullptr;
        Require(device->Target().inlineNanRepairs == expected, "f32 nan source positions: only NVIDIA's and AMD's proprietary drivers without APS5_SPLIT_NAN_REPAIRS keep NaN repairs inline");
        for (const bool inlined : {false, true}) {
            for (const bool fused : {false, true}) {
                if (!fused && device->Target().fusedExactArithmetic) continue;
                const std::string prefix = std::string(inlined ? "inline " : "split ") + (fused ? "fused " : "");
                Run(*device, rows, std::nullopt, fused, inlined);
                failures += Check(rows, false, prefix + "no float mode");
                for (const bool ieee : {false, true}) {
                    Run(*device, rows, ShaderRecompiler::ShaderFloatMode{0xc0u, true, ieee, false}, fused, inlined);
                    failures += Check(rows, ieee, prefix + (ieee ? "IEEE=1" : "IEEE=0"));
                }
            }
        }
        Require(failures == 0u, "f32 nan source positions: " + std::to_string(failures) + " results differ");
        std::printf("f32 nan source positions passed (%u lanes, %u operations)\n", Threads, Operations);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
