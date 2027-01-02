#include "BdaAbi.hpp"
#include "prx/libSceAgcDriver/Execution/include/Float16FmaProbe.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <spirv/unified1/GLSL.std.450.h>
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <iterator>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;
using Wide = unsigned __int128;

constexpr std::uint32_t Threads = 256;
constexpr std::uint32_t Batches = 64;
alignas(256) std::array<std::uint32_t, Threads * 4> Input{};
alignas(256) std::array<std::uint32_t, Threads * 2> Output{};

alignas(256) constexpr std::array<std::uint32_t, 12> Code{
    0x34020084u, 0x34060083u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u,
    0xcc0e400au, 0x1c1a0b04u,
    0xd74b000bu, 0x041a0b04u,
    0xe0741000u, 0x80010a03u, 0xbf810000u,
};

std::uint64_t Seed = 0x243f6a8885a308d3ull;

std::uint32_t Next() {
    Seed += 0x9e3779b97f4a7c15ull;
    std::uint64_t z = Seed;
    z = (z ^ (z >> 30u)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27u)) * 0x94d049bb133111ebull;
    return static_cast<std::uint32_t>(z ^ (z >> 31u));
}

std::uint32_t FiniteHalf() {
    const std::uint32_t bits = Next();
    const std::uint32_t exponent = (bits & 0x10000u) != 0u ? 13u + (bits >> 20u) % 5u : (bits >> 20u) % 31u;
    return (bits & 0x83ffu) | (exponent << 10u);
}

std::uint64_t Units(std::uint32_t half) {
    const std::uint32_t exponent = (half >> 10u) & 31u;
    const std::uint64_t mantissa = half & 0x3ffu;
    return exponent == 0u ? mantissa : (mantissa | 0x400u) << (exponent - 1u);
}

std::uint32_t Rounded(bool negative, Wide magnitude, std::uint32_t fraction) {
    const std::uint32_t sign = negative ? 0x8000u : 0u;
    std::uint32_t length = 0;
    for (Wide rest = magnitude; rest != 0; rest >>= 1u) ++length;
    const std::uint32_t shift = std::max(length, fraction + 11u) - 11u;
    const Wide unit = Wide{1} << shift;
    const Wide remainder = magnitude & (unit - 1u);
    std::uint64_t kept = static_cast<std::uint64_t>(magnitude >> shift);
    if (shift != 0u && (remainder > unit / 2u || (remainder == unit / 2u && (kept & 1u) != 0u))) ++kept;
    const std::uint64_t encoded = (std::uint64_t{shift - fraction} << 10u) + kept;
    return sign | static_cast<std::uint32_t>(std::min<std::uint64_t>(encoded, 0x7c00u));
}

std::uint32_t Sum(bool lhsNegative, Wide lhs, bool rhsNegative, Wide rhs, std::uint32_t fraction) {
    if (lhs == 0 && rhs == 0) return lhsNegative && rhsNegative ? 0x8000u : 0u;
    if (lhsNegative == rhsNegative) return Rounded(lhsNegative, lhs + rhs, fraction);
    if (lhs == rhs) return 0u;
    return lhs > rhs ? Rounded(lhsNegative, lhs - rhs, fraction) : Rounded(rhsNegative, rhs - lhs, fraction);
}

std::uint32_t Fused(std::uint32_t a, std::uint32_t b, std::uint32_t c) {
    return Sum(((a ^ b) & 0x8000u) != 0u, Wide{Units(a)} * Units(b), (c & 0x8000u) != 0u, Wide{Units(c)} << 24u, 24u);
}

std::uint32_t RoundedTwice(std::uint32_t a, std::uint32_t b, std::uint32_t c) {
    const std::uint32_t product = Rounded(((a ^ b) & 0x8000u) != 0u, Wide{Units(a)} * Units(b), 24u);
    if ((product & 0x7fffu) == 0x7c00u) return product;
    return Sum((product & 0x8000u) != 0u, Units(product), (c & 0x8000u) != 0u, Units(c), 0u);
}

std::uint32_t RoundedThroughFloat(std::uint32_t a, std::uint32_t b, std::uint32_t c) {
    const auto value = [](std::uint32_t half) { return std::ldexp(static_cast<float>(Units(half)), -24) * ((half & 0x8000u) != 0u ? -1.0f : 1.0f); };
    const volatile float product = value(a) * value(b);
    const volatile float sum = product + value(c);
    const float result = sum;
    return Rounded(std::signbit(result), static_cast<Wide>(std::ldexp(static_cast<double>(std::fabs(result)), 48)), 24u);
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

ShaderRecompiler::RecompileResult Compile(const ShaderRecompiler::SpirvTarget& target) {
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
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    request.context.floatMode = ShaderRecompiler::ShaderFloatMode{0xc0u, true, false, false};
    return ShaderRecompiler::Recompile(request);
}

struct FmaForms {
    std::uint32_t glsl = 0;
    std::uint32_t khr = 0;
};

FmaForms PairForms(std::span<const std::uint32_t> words) {
    std::optional<std::uint32_t> half;
    std::optional<std::uint32_t> pair;
    FmaForms forms;
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> 16u;
        const auto opcode = words[cursor] & 0xffffu;
        Require(count != 0u && cursor + count <= words.size(), "f16 fma probe: malformed SPIR-V");
        if (opcode == spv::OpTypeFloat && words[cursor + 2u] == 16u) half = words[cursor + 1u];
        if (opcode == spv::OpTypeVector && half && words[cursor + 2u] == *half && words[cursor + 3u] == 2u) pair = words[cursor + 1u];
        if (opcode == spv::OpExtInst && pair && words[cursor + 1u] == *pair && words[cursor + 4u] == GLSLstd450Fma) ++forms.glsl;
        if (opcode == spv::OpFmaKHR && pair && words[cursor + 1u] == *pair) ++forms.khr;
        cursor += count;
    }
    return forms;
}

void VerifySpirv() {
    std::vector<std::uint32_t> capabilities{
        spv::CapabilityShader, spv::CapabilityGroupNonUniform, spv::CapabilityGroupNonUniformBallot,
        spv::CapabilityInt64, spv::CapabilityPhysicalStorageBufferAddresses, spv::CapabilityStorageBuffer8BitAccess,
        spv::CapabilityDenormPreserve, spv::CapabilitySignedZeroInfNanPreserve, spv::CapabilityFloat16,
        spv::CapabilityRoundingModeRTE, spv::CapabilityInt16,
    };
    constexpr std::array<std::string_view, 6> extensions{
        "SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage", "SPV_KHR_float_controls",
        "SPV_KHR_storage_buffer_storage_class", "SPV_KHR_16bit_storage", "SPV_KHR_fma",
    };
    ShaderRecompiler::SpirvTarget target{};
    target.vulkanVersion = 0x00403000u;
    target.spirvVersion = 0x00010600u;
    target.subgroupSize = 32;
    target.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
    target.supportedCapabilities = capabilities;
    target.supportedExtensions = extensions;
    target.maxWorkgroupSize = {1024, 1024, 64};
    target.maxWorkgroupInvocations = 1024;
    target.maxWorkgroupSharedMemoryBytes = 49152;
    target.float16DenormPreserve = true;
    const auto emulated = PairForms(Compile(target).spirv.Copy());
    Require(emulated.glsl == 0u && emulated.khr == 0u, "f16 fma probe: a target without a fused f16 fma uses one");
    target.float16FusedFma = true;
    const auto native = PairForms(Compile(target).spirv.Copy());
    Require(native.glsl == 2u && native.khr == 0u, "f16 fma probe: a target with float16FusedFma has " + std::to_string(native.glsl) + " f16vec2 Fma, expected 2");
    capabilities.push_back(spv::CapabilityFMAKHR);
    target.supportedCapabilities = capabilities;
    const auto singleOnly = PairForms(Compile(target).spirv.Copy());
    Require(singleOnly.glsl == 2u && singleOnly.khr == 0u, "f16 fma probe: a target with FMAKHR for f32 only and float16FusedFma does not use the f16vec2 Fma");
    target.fmaFloat16 = true;
    const auto khr = PairForms(Compile(target).spirv.Copy());
    Require(khr.glsl == 0u && khr.khr == 2u, "f16 fma probe: a target with FMAKHR does not keep OpFmaKHR");
}

void VerifyTies() {
    std::uint32_t unfused = 0;
    std::uint32_t throughFloat = 0;
    for (std::uint32_t index = 0; index < AgcDriver::Float16FmaTieTriples; ++index) {
        const auto [a, b, c] = AgcDriver::Float16FmaTieTriple(index);
        const auto fused = Fused(a, b, c);
        if (RoundedTwice(a, b, c) != fused) ++unfused;
        if (RoundedThroughFloat(a, b, c) != fused) ++throughFloat;
    }
    std::printf("f16 fma probe: of %u near-tie triples, %u tell a rounded product and %u an f32 sum rounded again from the fused result\n", AgcDriver::Float16FmaTieTriples, unfused, throughFloat);
    Require(unfused >= 256u && throughFloat >= 256u, "f16 fma probe: the near-tie triples do not tell the unfused forms from the fused one");
}

}

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--verify-spirv") {
            VerifySpirv();
            VerifyTies();
            std::puts("f16 fma uses the GLSL Fma only when the target says the device fuses it");
            return 0;
        }
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        auto target = device->Target();
        target.float32FlushExcludesFloat16Modes = false;
        const auto supports = [&](spv::Capability capability) {
            return std::ranges::find(target.supportedCapabilities, static_cast<std::uint32_t>(capability)) != target.supportedCapabilities.end();
        };
        if (!supports(spv::CapabilityFloat16) || !supports(spv::CapabilityRoundingModeRTE) || !supports(spv::CapabilityDenormPreserve)) {
            std::puts("f16 fma probe: skipped, the device has no native f16 with RTE rounding and kept denormals");
            return VulkanTestSkipped;
        }
        if (!supports(spv::CapabilityFMAKHR) || !target.fmaFloat16) {
            const auto probe = AgcDriver::ProbeFloat16FusedFma(*device, target);
            std::printf("f16 fma probe: %u of %u results differ from the fused result; the device uses the %s form\n", probe.mismatches, probe.compared, target.float16FusedFma ? "native" : "emulated");
            const bool probed = target.maxWorkgroupSize[0] >= AgcDriver::Float16FmaProbeThreads && target.maxWorkgroupInvocations >= AgcDriver::Float16FmaProbeThreads;
            Require((probe.compared != 0u) == probed, "f16 fma probe: " + std::to_string(probe.compared) + " results were compared on a device with " + std::to_string(target.maxWorkgroupInvocations) + " workgroup invocations");
            Require(!target.float16FusedFma || (probed && probe.mismatches == 0u), "f16 fma probe: the device uses the f16 Fma although its results differ or were not compared");
            auto fewInvocations = target;
            fewInvocations.maxWorkgroupInvocations = AgcDriver::Float16FmaProbeThreads / 2u;
            auto narrow = target;
            narrow.maxWorkgroupSize[0] = AgcDriver::Float16FmaProbeThreads / 2u;
            for (const auto& small : {fewInvocations, narrow}) Require(AgcDriver::ProbeFloat16FusedFma(*device, small).compared == 0u, "f16 fma probe: it dispatched a workgroup above the device limits");
        }
        if (target.maxWorkgroupInvocations < Threads || target.maxWorkgroupSize[0] < Threads) {
            std::printf("f16 fma probe: skipped the execution comparison, the device runs no workgroup of %u invocations\n", Threads);
            return VulkanTestSkipped;
        }
        auto emulatedTarget = target;
        emulatedTarget.float16FusedFma = false;
        emulatedTarget.fmaFloat16 = false;
        std::vector<std::uint32_t> withoutFma;
        std::ranges::copy_if(target.supportedCapabilities, std::back_inserter(withoutFma), [](std::uint32_t capability) { return capability != spv::CapabilityFMAKHR; });
        emulatedTarget.supportedCapabilities = withoutFma;
        const auto native = Compile(target);
        const auto emulated = Compile(emulatedTarget);
        for (std::uint32_t batch = 0; batch < Batches; ++batch) {
            for (std::uint32_t tid = 0; tid < Threads; ++tid) {
                const std::uint32_t index = batch * Threads + tid;
                const auto tie = AgcDriver::Float16FmaTieTriple(index % AgcDriver::Float16FmaTieTriples);
                for (std::uint32_t operand = 0; operand < 4u; ++operand) {
                    const std::uint32_t low = index < AgcDriver::Float16FmaTieTriples && operand < 3u ? tie[operand] : FiniteHalf();
                    Input[tid * 4u + operand] = low | (FiniteHalf() << 16u);
                }
            }
            for (const auto* shader : {&native, &emulated}) {
                Output.fill(0xdeadbeefu);
                device->Dispatch(*shader, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Code.data()));
                device->WaitIdle();
                for (std::uint32_t tid = 0; tid < Threads; ++tid) {
                    const auto* row = &Input[tid * 4u];
                    const std::uint32_t low = Fused(row[0] & 0xffffu, row[1] & 0xffffu, row[2] & 0xffffu);
                    const std::uint32_t high = Fused(row[0] >> 16u, row[1] >> 16u, row[2] >> 16u);
                    const std::uint32_t packed = Output[tid * 2u];
                    const std::uint32_t scalar = Output[tid * 2u + 1u] & 0xffffu;
                    if (packed == (low | (high << 16u)) && scalar == low) continue;
                    char text[256];
                    std::snprintf(text, sizeof(text), "f16 fma probe: the %s form of 0x%08x * 0x%08x + 0x%08x is 0x%08x packed and 0x%04x scalar, exact arithmetic gives 0x%04x%04x", shader == &native ? "device's" : "emulated", row[0], row[1], row[2], packed, scalar, high, low);
                    throw std::runtime_error(text);
                }
            }
        }
        std::printf("f16 fma probe tests passed (%u triples match exact arithmetic)\n", Threads * Batches * 2u);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
