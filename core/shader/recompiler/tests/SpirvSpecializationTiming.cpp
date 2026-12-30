#include "Recompiler.hpp"
#include "BdaAbi.hpp"
#include <spirv-tools/libspirv.hpp>
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <numeric>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace ShaderRecompiler;

namespace {

using Clock = std::chrono::steady_clock;

constexpr std::uint32_t Vulkan11 = 0x00401000u;
constexpr std::uint32_t Spirv13 = 0x00010300u;

SpirvTarget TestTarget() {
    static constexpr std::array<std::uint32_t, 6> capabilities{
        spv::CapabilityShader,
        spv::CapabilityImageGatherExtended,
        spv::CapabilityInt64,
        spv::CapabilityPhysicalStorageBufferAddresses,
        spv::CapabilityStorageBuffer8BitAccess,
        spv::CapabilityClipDistance,
    };
    static constexpr std::array<std::string_view, 2> extensions{
        "SPV_KHR_physical_storage_buffer",
        "SPV_KHR_8bit_storage",
    };
    SpirvTarget target{};
    target.vulkanVersion = Vulkan11;
    target.spirvVersion = Spirv13;
    target.subgroupSize = 32u;
    target.bdaAbiVersion = BdaAbi::Version;
    target.supportedCapabilities = capabilities;
    target.supportedExtensions = extensions;
    target.maxWorkgroupSize = {1024u, 1024u, 64u};
    target.maxWorkgroupInvocations = 1024u;
    target.maxWorkgroupSharedMemoryBytes = 32768u;
    return target;
}

std::array<std::uint32_t, 2> Vop3Words(std::uint32_t op10, std::uint32_t vdst, std::uint32_t s0, std::uint32_t s1, std::uint32_t s2) {
    return {
        0xd4000000u | (op10 << 16u) | vdst,
        (256u + s0) | ((256u + s1) << 9u) | ((256u + s2) << 18u),
    };
}

std::vector<std::uint32_t> MakeShaderCode(std::size_t instructionCount) {
    std::vector<std::uint32_t> code{
        0x34020084u, 0x34060086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u,
    };
    for (std::size_t i = 0; i < instructionCount; ++i) {
        const auto words = Vop3Words(0x351u, 4u + (i % 3u), 4u + ((i + 0u) % 3u), 4u + ((i + 1u) % 3u), 4u + ((i + 2u) % 3u));
        code.insert(code.end(), words.begin(), words.end());
    }
    code.insert(code.end(), {0xe0781000u, 0x80010a03u, 0xbf810000u});
    return code;
}

RecompileResult CompileSpecialized(const std::vector<std::uint32_t>& code, std::uint32_t pushConstantOffsetBytes) {
    static constexpr std::array<std::uint32_t, 8> userData{
        0x10000000u, 0x00000001u, 0x00001000u, 0x31016facu,
        0x10001000u, 0x00000001u, 0x00001000u, 0x31016facu,
    };
    const std::array<MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(std::span<const std::uint32_t>(code))}}};
    const ShaderComputeStageInfo compute{{32u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0u, {}},
        {32u, 0u, userData, compute, std::nullopt, std::nullopt, memory},
        TestTarget(),
        {0u, 0u, pushConstantOffsetBytes, 32u},
    };
    request.useCache = false;
    return Recompile(request);
}

void ValidateSpirv(const RecompileResult& result) {
    static spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_1);
    tools.SetMessageConsumer([](spv_message_level_t, const char*, const spv_position_t&, const char* message) {
        std::fprintf(stderr, "SPIRV-Tools: %s\n", message);
    });
    const auto& words = result.spirv.Words();
    if (words.size() < 5u || words[0] != spv::MagicNumber) throw std::runtime_error("compiled SPIR-V header mismatch");
    if (!tools.Validate(words.data(), words.size())) throw std::runtime_error("compiled specialized SPIR-V is invalid");
}

bool HasPushConstantVariable(const RecompileResult& result) {
    const auto& words = result.spirv.Words();
    for (std::size_t cursor = 5; cursor + 3 < words.size();) {
        const auto count = words[cursor] >> 16u;
        if (count == 0u) break;
        if ((words[cursor] & 0xffffu) == static_cast<std::uint32_t>(spv::OpVariable) && words[cursor + 3] == static_cast<std::uint32_t>(spv::StorageClassPushConstant)) return true;
        cursor += count;
    }
    return false;
}

bool ReachedSpecializedPushPath(const RecompileResult& result) {
    return result.specializationId != 0u && HasPushConstantVariable(result);
}

}

int main() {
    constexpr std::size_t instructionCount = 1200u;
    constexpr std::size_t warmup = 3u;
    constexpr std::size_t iterations = 20u;
    const auto code = MakeShaderCode(instructionCount);
    std::size_t spirvWords = 0u;
    bool specialized = false;
    for (std::size_t i = 0; i < warmup; ++i) {
        const auto result = CompileSpecialized(code, static_cast<std::uint32_t>(i) * 4u);
        ValidateSpirv(result);
        spirvWords = result.spirv.size();
        specialized = specialized || ReachedSpecializedPushPath(result);
    }
    if (!specialized) {
        const auto probe = CompileSpecialized(code, 0u);
        std::fprintf(stderr, "the benchmark did not reach the specialized push-data path: specializationId %llu pushConstants %zu userDataRegisterReads %llx\n",
            static_cast<unsigned long long>(probe.specializationId), probe.pushConstants.size(), static_cast<unsigned long long>(probe.userDataRegisterReads));
        return 1;
    }
    std::vector<double> times;
    times.reserve(iterations);
    const auto started = Clock::now();
    for (std::size_t i = 0; i < iterations; ++i) {
        const auto offset = static_cast<std::uint32_t>((warmup + i) * 4u);
        const auto begin = Clock::now();
        const auto result = CompileSpecialized(code, offset);
        times.push_back(std::chrono::duration<double, std::milli>(Clock::now() - begin).count());
        ValidateSpirv(result);
        if (!ReachedSpecializedPushPath(result)) {
            std::fprintf(stderr, "timed specialization sample failed: iteration %zu offset %u specializationId %llu pushConstants %zu userDataRegisterReads %llx\n",
                i, offset, static_cast<unsigned long long>(result.specializationId), result.pushConstants.size(), static_cast<unsigned long long>(result.userDataRegisterReads));
            return 1;
        }
        spirvWords = result.spirv.size();
    }
    const double total = std::chrono::duration<double, std::milli>(Clock::now() - started).count();
    std::sort(times.begin(), times.end());
    const double mean = std::accumulate(times.begin(), times.end(), 0.0) / static_cast<double>(times.size());
    std::printf("spirv_specialization_timing: instructions=%zu spirv_words=%zu iterations=%zu mean=%.3f ms median=%.3f ms min=%.3f ms max=%.3f ms total=%.1f ms\n",
        instructionCount, spirvWords, iterations, mean, times[times.size() / 2u], times.front(), times.back(), total);
    return 0;
}
