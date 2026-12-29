#include "../tools/ComputePipelineFixture.hpp"
#include "BindlessImageAbi.hpp"
#include "RuntimeAbi.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include <spirv/unified1/spirv.hpp>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string_view>

namespace {

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void CheckResult(const AgcDriver::ComputePipelineReplayResult& result) {
    Require(!result.deviceName.empty() && result.vendorId != 0 && result.apiVersion != 0, "replay did not report its device");
    for (const auto duration : {result.moduleMilliseconds, result.layoutMilliseconds, result.pipelineMilliseconds, result.cacheMilliseconds, result.totalMilliseconds}) {
        Require(std::isfinite(duration) && duration >= 0, "replay reported an invalid duration");
    }
    Require(result.totalMilliseconds >= result.pipelineMilliseconds, "pipeline duration exceeds replay duration");
}

bool HasCacheHeader(const AgcDriver::ComputePipelineReplayResult& result) {
    return result.cache.size() >= 32;
}


bool UsesBindlessSet(std::span<const std::uint32_t> spirv) {
    for (std::size_t index = 5; index < spirv.size();) {
        const auto count = spirv[index] >> 16u;
        Require(count != 0u && count <= spirv.size() - index, "invalid captured SPIR-V instruction");
        if ((spirv[index] & 0xffffu) == spv::OpDecorate && count == 4u && spirv[index + 2u] == spv::DecorationDescriptorSet && spirv[index + 3u] == ShaderRecompiler::BindlessImageAbi::HeapDescriptorSet) return true;
        index += count;
    }
    return false;
}

void CheckLiveBindlessCaptures(AgcDriver::VulkanDevice& device, const std::filesystem::path& directory, const std::array<std::uint32_t, 3>& capacities) {
    namespace Abi = ShaderRecompiler::BindlessImageAbi;
    constexpr auto heapFlags = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT;
    const std::array<AgcDriver::ComputeDescriptorBinding, 4> expected{{
        {Abi::SamplerBinding, VK_DESCRIPTOR_TYPE_SAMPLER, capacities[0], VK_SHADER_STAGE_COMPUTE_BIT, heapFlags},
        {Abi::SampledImageBinding, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, capacities[1], VK_SHADER_STAGE_COMPUTE_BIT, heapFlags},
        {Abi::StorageImageBinding, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, capacities[2], VK_SHADER_STAGE_COMPUTE_BIT, heapFlags},
        {Abi::HeaderBinding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, 0},
    }};
    std::size_t replayed = 0;
    std::size_t replayedWithStorageTable = 0;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        const auto record = entry.path() / "capture.aps5cp";
        if (!std::filesystem::is_regular_file(record)) continue;
        const auto capture = AgcDriver::ComputePipelineCapture::Read(record);
        if (!UsesBindlessSet(capture.spirv)) continue;
        Require(capture.sets.size() == Abi::HeapDescriptorSet + 1u, "live heap capture did not preserve descriptor set 4");
        for (std::size_t set = 1; set < Abi::HeapDescriptorSet; ++set) {
            Require(capture.sets[set].flags == 0 && capture.sets[set].bindings.empty(), "expected an intervening empty layout");
        }
        const auto& layout = capture.sets[Abi::HeapDescriptorSet];
        Require(layout.flags == VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT && layout.bindings.size() == expected.size(), "captured heap layout flags or binding count differ");
        for (std::size_t index = 0; index < expected.size(); ++index) {
            const auto& actual = layout.bindings[index];
            const auto& wanted = expected[index];
            Require(actual.binding == wanted.binding && actual.type == wanted.type && actual.count == wanted.count && actual.stages == wanted.stages && actual.flags == wanted.flags, "captured heap binding differs from the live layout");
        }
        for (const auto& binding : capture.sets.front().bindings) {
            if (binding.binding != ShaderRecompiler::RuntimeAbi::ImageStorageTableBinding) continue;
            Require(binding.type == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE && binding.flags == VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT, "captured set-0 storage image table lost its partially-bound flag");
            ++replayedWithStorageTable;
        }
        const auto replay = device.ReplayComputePipeline(capture);
        CheckResult(replay);
        Require(replay.deviceId == capture.deviceId && replay.driverVersion == capture.driverVersion && replay.initialCacheBytes == 0, "replay target or cache policy changed");
        ++replayed;
    }
    Require(replayed != 0, "no live compute capture referenced bindless descriptor set 4");
    Require(replayedWithStorageTable != 0, "no live heap capture included a set-0 storage image table");
    std::printf("compute pipeline replay: %zu live bindless captures preserved set 4 and its binding flags and capacities (%u samplers, %u sampled images, %u storage images)\n", replayed, capacities[0], capacities[1], capacities[2]);
}

}

int main(int argc, char** argv) {
    try {
        std::unique_ptr<AgcDriver::VulkanDevice> device;
        try {
            device = std::make_unique<AgcDriver::VulkanDevice>(AgcDriver::VulkanDevice::CompileOnly{});
        } catch (const std::exception& error) {
            const std::string_view message(error.what());
            const bool absent = (message.starts_with("Vulkan loader: ") && message != "Vulkan loader: vkGetInstanceProcAddr missing") || message == "Vulkan: no Vulkan 1.1 graphics and compute queue" || message == "vkCreateInstance: Vulkan result -9";
            if (std::getenv("ANYPS5_REQUIRE_VULKAN") != nullptr || !absent) throw;
            std::printf("skipped, no usable Vulkan device: %s\n", error.what());
            return 77;
        }
        if (argc != 1) {
            Require(argc == 6 && std::string_view(argv[1]) == "--bindless-captures", "expected the capture directory and three heap capacities");
            std::array<std::uint32_t, 3> capacities{};
            for (std::size_t index = 0; index < capacities.size(); ++index) {
                const std::string_view value(argv[index + 3u]);
                const auto parsed = std::from_chars(value.begin(), value.end(), capacities[index]);
                Require(parsed.ec == std::errc{} && parsed.ptr == value.end() && capacities[index] > 1u, "invalid heap capacity");
            }
            CheckLiveBindlessCaptures(*device, argv[2], capacities);
            return 0;
        }
        auto capture = AgcDriver::ComputePipelineFixture();
        const auto encoded = capture.Encode();
        const auto decoded = AgcDriver::ComputePipelineCapture::Decode(encoded);
        auto sampled1D = decoded;
        sampled1D.spirv.insert(sampled1D.spirv.begin() + 7, {0x00020011u, 43u});
        CheckResult(device->ReplayComputePipeline(sampled1D));
        std::puts("compute pipeline replay: core Vulkan Sampled1D capability compiled");
        for (const auto capability : {6u, 0xffffffffu}) {
            auto unsupported = decoded;
            unsupported.spirv.insert(unsupported.spirv.begin() + 7, {0x00020011u, capability});
            bool refused = false;
            try {
                device->ReplayComputePipeline(unsupported);
            } catch (const std::exception& error) {
                Require(std::string_view(error.what()) == "Vulkan presentation: captured SPIR-V capability is not enabled", "unsupported capability failed outside the replay capability guard");
                refused = true;
            }
            Require(refused, "non-Vulkan or unknown SPIR-V capability accepted");
        }
        std::puts("compute pipeline replay: non-Vulkan Kernel and unknown capabilities rejected");
        const auto fresh = device->ReplayComputePipeline(decoded);
        CheckResult(fresh);
        Require(fresh.initialCacheBytes == 0, "fresh replay imported cache bytes");
        const bool cacheHeader = HasCacheHeader(fresh);
        if (cacheHeader) {
            const auto imported = device->ReplayComputePipeline(decoded, fresh.cache);
            CheckResult(imported);
            Require(imported.initialCacheBytes == fresh.cache.size(), "replay did not import the supplied cache");
            std::printf("compute pipeline replay: imported cache %.6f ms\n", imported.pipelineMilliseconds);
            Require(fresh.deviceId == imported.deviceId && fresh.driverVersion == imported.driverVersion && fresh.pipelineCacheUuid == imported.pipelineCacheUuid, "replay device identity changed");
            auto corrupt = fresh.cache;
            corrupt[8] ^= std::byte{0xff};
            bool rejected = false;
            try {
                device->ReplayComputePipeline(decoded, corrupt);
            } catch (const std::exception&) {
                rejected = true;
            }
            Require(rejected, "cache from another vendor was accepted");
            corrupt = fresh.cache;
            corrupt[16] ^= std::byte{0xff};
            rejected = false;
            try {
                device->ReplayComputePipeline(decoded, corrupt);
            } catch (const std::exception&) {
                rejected = true;
            }
            Require(rejected, "cache with another pipeline UUID was accepted");
        }
        Require(capture.Encode() == encoded, "replay modified the captured pipeline");
        for (const auto flags : {VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT, VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT, static_cast<VkDescriptorBindingFlagBits>(VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT)}) {
            auto indexed = decoded;
            indexed.sets[0].bindings[0].flags = flags;
            try {
                CheckResult(device->ReplayComputePipeline(indexed));
                std::printf("compute pipeline replay: descriptor binding flags 0x%x compiled without update-after-bind\n", static_cast<unsigned>(flags));
            } catch (const std::exception& error) {
                if (std::getenv("ANYPS5_REQUIRE_DESCRIPTOR_BINDING_FLAGS") != nullptr) throw;
                const std::string_view message(error.what());
                Require(message == "Vulkan presentation: captured partially-bound descriptors are unsupported" || message == "Vulkan presentation: captured variable descriptor count is unsupported", "binding flag replay failed without an explicit feature refusal");
                std::printf("compute pipeline replay: descriptor binding flags 0x%x explicitly refused: %s\n", static_cast<unsigned>(flags), error.what());
            }
        }
        auto runtimeArray = decoded;
        runtimeArray.spirv.insert(runtimeArray.spirv.begin() + 7, {0x00020011u, 5302u, 0x0008000au, 0x5f565053u, 0x5f545845u, 0x63736564u, 0x74706972u, 0x695f726fu, 0x7865646eu, 0x00676e69u});
        try {
            CheckResult(device->ReplayComputePipeline(runtimeArray));
            std::puts("compute pipeline replay: runtime descriptor array capability compiled");
        } catch (const std::exception& error) {
            if (std::getenv("ANYPS5_REQUIRE_DESCRIPTOR_BINDING_FLAGS") != nullptr) throw;
            Require(std::string_view(error.what()) == "Vulkan presentation: captured SPIR-V capability is not enabled", "runtime descriptor array replay failed without an explicit feature refusal");
            std::puts("compute pipeline replay: device explicitly refused runtime descriptor array capability");
        }
        capture.requiredSubgroupSize = 32;
        try {
            const auto subgroup = device->ReplayComputePipeline(capture);
            CheckResult(subgroup);
            std::puts("compute pipeline replay: required subgroup size 32 compiled");
        } catch (const std::exception& error) {
            Require(std::string_view(error.what()).find("captured required subgroup size is unsupported") != std::string_view::npos, "required subgroup replay failed without an explicit support refusal");
            std::puts("compute pipeline replay: device explicitly refused required subgroup size 32");
        }
        std::printf("compute pipeline replay: fresh %.6f ms, GPU %s; no dispatch\n", fresh.pipelineMilliseconds, fresh.deviceName.c_str());
        if (!cacheHeader) {
            std::puts("skipped, the device does not export a pipeline cache with a valid Vulkan header, so the cache import and corruption checks were not run");
            return 77;
        }
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "compute pipeline replay test: %s\n", error.what());
        return 1;
    }
}
