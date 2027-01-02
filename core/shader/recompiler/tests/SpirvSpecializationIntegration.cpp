#include "Recompiler.hpp"
#include "BdaAbi.hpp"
#include <spirv-tools/libspirv.hpp>
#include <spirv/unified1/spirv.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace ShaderRecompiler;

namespace {

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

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

alignas(256) constexpr std::array<std::uint32_t, 7> BufferCode{
    0x34020082u, 0xe0301000u, 0x80000201u, 0xbf8c3f70u, 0xe0701000u, 0x80010201u, 0xbf810000u,
};

std::array<std::uint32_t, 8> BufferDescriptors() {
    return {
        0x10000000u, 0x00000000u, 0x00001000u, 0x31016facu,
        0x20000000u, 0x00000000u, 0x00001000u, 0x31016facu,
    };
}

RecompileResult CompileCompute(std::uint32_t pushConstantOffsetBytes) {
    const auto code = BufferCode;
    const auto userData = BufferDescriptors();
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

bool ValidatesCleanly(std::span<const std::uint32_t> words) {
    if (words.size() < 5u || words[0] != spv::MagicNumber) return false;
    const auto environment = words[1] >= 0x00010400u ? SPV_ENV_VULKAN_1_1_SPIRV_1_4 : SPV_ENV_VULKAN_1_1;
    spvtools::SpirvTools tools(environment);
    tools.SetMessageConsumer([](spv_message_level_t, const char*, const spv_position_t&, const char* message) {
        std::fprintf(stderr, "SPIRV-Tools: %s\n", message);
    });
    return tools.Validate(words.data(), words.size());
}

}

int main() {
    {
        const auto result = CompileCompute(16u);
        Require(result.specializationId != 0u, "the specialized path did not run");
        Require(ValidatesCleanly(result.spirv.Words()), "the control specialized module is invalid");
        std::printf("control: specializationId=%llu spirv_words=%zu valid\n",
            static_cast<unsigned long long>(result.specializationId), result.spirv.size());
    }

    InjectSpecializedModuleFault();
    std::string rejection;
    try {
        const auto result = CompileCompute(20u);
        Require(result.specializationId != 0u, "the specialized path did not run");
    } catch (const std::runtime_error& error) {
        rejection = error.what();
    }
    Require(!rejection.empty(), "the pipeline returned a specialized module instead of rejecting the injected fault");
    Require(rejection.find("SPIR-V validation") != std::string::npos, "the injected fault was not rejected by SPIR-V validation: " + rejection);
    std::printf("injected fault: the final validation rejected it: %.200s\n", rejection.c_str());
    return 0;
}