#include "BdaAbi.hpp"
#include "prx/libSceAgcDriver/Execution/include/F32MinMaxProbe.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <spirv/unified1/GLSL.std.450.h>
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 64;

alignas(256) constexpr std::array<std::uint32_t, 17> Code{
    0x34020084u, 0x34060086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u,
    0x1e140b04u,
    0x20160b04u,
    0xd551000cu, 0x04120b06u,
    0xd554000du, 0x04120b06u,
    0x201c0880u,
    0xe0781000u, 0x80010a03u, 0xe0701010u, 0x80010e03u, 0xbf810000u,
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

struct Forms {
    std::uint32_t minimums = 0;
    std::uint32_t maximums = 0;
};

Forms NativeForms(std::span<const std::uint32_t> words) {
    Forms forms;
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> 16u;
        Require(count != 0 && cursor + count <= words.size(), "f32 min/max probe: malformed SPIR-V");
        if ((words[cursor] & 0xffffu) == spv::OpExtInst && count == 7u) {
            if (words[cursor + 4u] == GLSLstd450NMin) ++forms.minimums;
            if (words[cursor + 4u] == GLSLstd450NMax) ++forms.maximums;
        }
        cursor += count;
    }
    return forms;
}

void VerifySpirv() {
    constexpr std::array<std::uint32_t, 12> capabilities{
        spv::CapabilityShader, spv::CapabilityGroupNonUniform, spv::CapabilityGroupNonUniformBallot,
        spv::CapabilityInt64, spv::CapabilityPhysicalStorageBufferAddresses, spv::CapabilityStorageBuffer8BitAccess,
        spv::CapabilityDenormPreserve, spv::CapabilitySignedZeroInfNanPreserve, spv::CapabilityFloat16,
        spv::CapabilityRoundingModeRTE, spv::CapabilityInt16, spv::CapabilityFMAKHR,
    };
    constexpr std::array<std::string_view, 6> extensions{
        "SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage", "SPV_KHR_float_controls",
        "SPV_KHR_storage_buffer_storage_class", "SPV_KHR_16bit_storage", "SPV_KHR_fma",
    };
    std::vector<std::uint32_t> input(Threads * 4u), output(Threads * 8u);
    std::vector<std::uint32_t> userData(8, 0u);
    const auto inputDescriptor = BufferDescriptor(input.data(), static_cast<std::uint32_t>(input.size() * 4u));
    const auto outputDescriptor = BufferDescriptor(output.data(), static_cast<std::uint32_t>(output.size() * 4u));
    std::copy(inputDescriptor.begin(), inputDescriptor.end(), userData.begin());
    std::copy(outputDescriptor.begin(), outputDescriptor.end(), userData.begin() + 4);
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
    const auto compile = [&](bool native) {
        const std::span<const std::uint32_t> code(Code);
        const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
        const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
        target.nativeMinMaxF32 = native;
        ShaderRecompiler::RecompileRequest request{
            {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
            {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
            target,
            {0, 0, 0, 128}
        };
        request.useCache = false;
        request.context.floatMode = ShaderRecompiler::ShaderFloatMode{0xc0u, true, false, false};
        return NativeForms(ShaderRecompiler::Recompile(request).spirv.Copy());
    };
    const auto emulated = compile(false);
    const auto native = compile(true);
    Require(emulated.minimums == 0u && emulated.maximums == 0u, "f32 min/max probe: a target without nativeMinMaxF32 uses NMin or NMax");
    Require(native.minimums == 3u && native.maximums == 3u, "f32 min/max probe: v_min_f32, v_max_f32, v_min3_f32, v_max3_f32 and v_max_f32 with a first source of 0 have " + std::to_string(native.minimums) + " NMin and " + std::to_string(native.maximums) + " NMax with nativeMinMaxF32, expected 3 of each");
}

}

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--verify-spirv") {
            VerifySpirv();
            std::puts("f32 min and max use NMin and NMax only when the target says the device returns the emulated results");
            return 0;
        }
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto target = device->Target();
        const auto probe = AgcDriver::ProbeF32MinMax(*device, target);
        std::printf("f32 min/max probe: %u of %u results differ from the emulated ones; the device uses the %s forms\n", probe.mismatches, probe.compared, target.nativeMinMaxF32 ? "native" : "emulated");
        const bool probed = target.maxWorkgroupSize[0] >= AgcDriver::F32MinMaxProbeThreads && target.maxWorkgroupInvocations >= AgcDriver::F32MinMaxProbeThreads;
        Require((probe.compared != 0u) == probed, "f32 min/max probe: " + std::to_string(probe.compared) + " results were compared on a device with " + std::to_string(target.maxWorkgroupInvocations) + " workgroup invocations");
        Require(!target.nativeMinMaxF32 || (probed && probe.mismatches == 0u), "f32 min/max probe: the device uses NMin and NMax although their results differ or were not compared");
        auto fewInvocations = target;
        fewInvocations.maxWorkgroupInvocations = AgcDriver::F32MinMaxProbeThreads / 2u;
        auto narrow = target;
        narrow.maxWorkgroupSize[0] = AgcDriver::F32MinMaxProbeThreads / 2u;
        for (const auto& small : {fewInvocations, narrow}) Require(AgcDriver::ProbeF32MinMax(*device, small).compared == 0u, "f32 min/max probe: it dispatched a workgroup above the device limits");
        std::puts("f32 min/max probe tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
