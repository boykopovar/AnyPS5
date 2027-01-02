#include "prx/libSceAgcDriver/Execution/include/Float16FmaProbe.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"

#include <algorithm>
#include <span>
#include <vector>

namespace AgcDriver {
namespace {

using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = Float16FmaProbeThreads;
constexpr std::uint32_t Inputs = 4;
constexpr std::uint32_t Results = 12;
constexpr std::uint32_t Stride = 16;
constexpr std::uint32_t Batches = 16;
alignas(256) std::array<std::uint32_t, Threads * Inputs> Input{};
alignas(256) std::array<std::uint32_t, Threads * Stride> Output{};

alignas(256) constexpr std::array<std::uint32_t, 36> Code{
    0x34020084u, 0x34060086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u,
    0xcc0e400au, 0x1c1a0b04u,
    0xcc0e330bu, 0x8c1a0b04u,
    0x7e180306u, 0x78180b04u,
    0xcc0ec00du, 0x3c1a0f04u,
    0xd74b000eu, 0x041a0b04u,
    0xd74b980fu, 0x041a0b04u,
    0xd74b3110u, 0xc4160d04u,
    0x7e220306u, 0x6c220b04u,
    0x6e240b04u, 0x00003d55u,
    0x70260b04u, 0x00000001u,
    0xd74ba214u, 0x241a0b04u,
    0x7e2a0307u, 0x782a0d05u,
    0xe0781000u, 0x80010a03u, 0xe0781010u, 0x80010e03u, 0xe0781020u, 0x80011203u,
    0xbf810000u,
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::uint32_t Mixed(std::uint64_t seed) {
    seed *= 0x9e3779b97f4a7c15ull;
    seed = (seed ^ (seed >> 30u)) * 0xbf58476d1ce4e5b9ull;
    seed = (seed ^ (seed >> 27u)) * 0x94d049bb133111ebull;
    return static_cast<std::uint32_t>(seed ^ (seed >> 31u));
}

std::uint32_t RandomHalf(std::uint64_t seed) {
    const std::uint32_t bits = Mixed(seed + 1u);
    const std::uint32_t sign = bits & 0x8000u;
    const std::uint32_t mantissa = bits & 0x3ffu;
    switch ((bits >> 16u) % 8u) {
    case 0u: return sign | mantissa;
    case 1u: return sign | 0x7c00u | (mantissa & ((bits >> 24u) % 2u == 0u ? 0u : 0x3ffu));
    case 2u: return sign | ((0x1du + (bits >> 20u) % 2u) << 10u) | mantissa;
    case 3u: return sign | ((1u + (bits >> 20u) % 4u) << 10u) | mantissa;
    case 4u:
    case 5u: return sign | ((0x0du + (bits >> 20u) % 5u) << 10u) | mantissa;
    default: return bits & 0xffffu;
    }
}

void FillRows(std::uint32_t batch) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const std::uint32_t row = batch * Threads + tid;
        const auto low = Float16FmaTieTriple(row % Float16FmaTieTriples);
        const auto high = Float16FmaTieTriple(Float16FmaTieTriples - 1u - row % Float16FmaTieTriples);
        const bool ties = row < Float16FmaTieTriples;
        for (std::uint32_t operand = 0; operand < Inputs; ++operand) {
            const std::uint64_t seed = (std::uint64_t{row} * Inputs + operand) * 2u;
            const std::uint32_t first = ties && operand < 3u ? low[operand] : RandomHalf(seed);
            const std::uint32_t second = ties && operand < 3u ? high[operand] : RandomHalf(seed + 1u);
            Input[tid * Inputs + operand] = first | (second << 16u);
        }
    }
}

ShaderRecompiler::RecompileResult Compile(ShaderRecompiler::SpirvTarget target, bool native) {
    std::vector<std::uint32_t> userData(8, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const std::span<const std::uint32_t> code(Code);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    target.float16HostNans = false;
    target.float16FusedFma = native;
    target.float32FlushExcludesFloat16Modes = false;
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    request.gcnGuestShaders = false;
    request.context.floatMode = ShaderRecompiler::ShaderFloatMode{0xc0u, true, true, false};
    return ShaderRecompiler::Recompile(request);
}

std::vector<std::uint32_t> Run(VulkanDevice& device, const ShaderRecompiler::RecompileResult& result) {
    Output.fill(0xdeadbeefu);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Code.data()));
    device.WaitIdle();
    return {Output.begin(), Output.end()};
}

}

std::array<std::uint32_t, 3> Float16FmaTieTriple(std::uint32_t index) {
    const std::uint32_t lhs = 1024u + index % 1024u;
    const std::uint32_t rhs = std::min(((1u << 21u) + lhs / 2u) / lhs, 2047u);
    const std::uint32_t variant = index / 1024u;
    const std::uint32_t productSign = (variant & 1u) << 15u;
    const std::uint32_t addendSign = (variant & 2u) << 14u;
    const std::uint32_t addend = 1u + Mixed(index) % 1022u;
    return {productSign | 0x3c00u | (lhs & 0x3ffu), 0x0c00u | (rhs & 0x3ffu), addendSign | 0x3c00u | addend};
}

Float16FmaProbeResult ProbeFloat16FusedFma(VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target) {
    Float16FmaProbeResult result;
    if (target.maxWorkgroupSize[0] < Threads || target.maxWorkgroupInvocations < Threads) return result;
    const auto emulated = Compile(target, false);
    const auto native = Compile(target, true);
    for (std::uint32_t batch = 0; batch < Batches; ++batch) {
        FillRows(batch);
        const auto expected = Run(device, emulated);
        const auto actual = Run(device, native);
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            for (std::uint32_t index = 0; index < Results; ++index) {
                ++result.compared;
                if (expected[tid * Stride + index] != actual[tid * Stride + index]) ++result.mismatches;
            }
        }
        if (result.mismatches != 0u) return result;
    }
    return result;
}

}
