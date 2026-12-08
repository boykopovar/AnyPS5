#include "prx/libSceAgcDriver/Graphics/include/BindlessTable.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DescriptorHeap.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "ImageTableAbi.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

using AgcDriver::Graphics::Require;
using namespace ShaderRecompiler;

struct alignas(4096) GuestData {
    std::array<std::array<std::uint32_t, 8>, 4> heap{};
    std::array<std::uint32_t, 12> material{};
    std::array<std::uint32_t, 16> srt{};
    std::array<std::uint32_t, 64> output{};
};

alignas(256) std::array<std::array<std::uint32_t, 64>, 2> textures{};
std::array<GuestData, 12> guest;
constexpr std::array<std::uint32_t, 23> code{0xbf068002u, 0xbf850013u, 0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080300u, 0xfa000020u, 0xf4080700u, 0xfa000030u, 0x7e200500u, 0x93109010u, 0xf4200406u, 0x20000004u, 0x8f108510u, 0xf42c0502u, 0x20000000u, 0xf09c0f08u, 0x00450000u, 0xe0700000u, 0x80070000u, 0xbf810000u, 0xbf800000u};

std::array<std::uint32_t, 4> Buffer(const void* pointer, std::uint32_t stride, std::uint32_t records) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u) | (stride << 16u), records, stride == 0u ? 0x31016facu : 0x01016facu};
}

void Run(AgcDriver::VulkanDevice& device, bool heap) {
    textures[0].fill(0x40000000u);
    textures[1].fill(0x40400000u);
    const auto threads = std::min(32u, device.Target().subgroupSize);
    CompiledShaderArtifact artifact;
    for (std::uint32_t iteration = 0u; iteration < guest.size(); ++iteration) {
        auto& data = guest[iteration];
        const auto table = Buffer(data.heap.data(), 32u, 4u);
        const auto material = Buffer(data.material.data(), 16u, 3u);
        std::copy(table.begin(), table.end(), data.srt.begin());
        std::copy(material.begin(), material.end(), data.srt.begin() + 8u);
        const auto srtAddress = reinterpret_cast<std::uintptr_t>(data.srt.data());
        const std::array<std::uint32_t, 3> userData{static_cast<std::uint32_t>(srtAddress), static_cast<std::uint32_t>(srtAddress >> 32u), iteration % 6u == 0u ? 0u : 1u};
        const std::array regions{MemoryRegion{reinterpret_cast<std::uintptr_t>(&data), std::as_bytes(std::span(&data, 1u))}};
        const auto key = iteration % 4u;
        if (key < 2u) {
            for (std::uint32_t texture = 0u; texture < textures.size(); ++texture) {
                const auto address = reinterpret_cast<std::uintptr_t>(textures[texture].data());
                data.heap[texture] = {static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>(address >> 40u) | ((texture == 0u ? 20u : 22u) << 20u) | (3u << 30u), 7u, 0x90000facu, 0u, 0u, 0u, 0u};
            }
        }
        data.material[1] = key == 3u ? 0xffffffffu : key;
        data.material[5] = 0u;
        data.material[9] = 1u;
        data.output.fill(0xdeadbeefu);
        const auto output = Buffer(data.output.data(), 0u, 256u);
        std::copy(output.begin(), output.end(), data.srt.begin() + 12u);
        const ShaderComputeStageInfo compute{{threads, 1u, 1u}, 0u, {false, false, false}, false, 1u};
        RecompileRequest request{{ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0u, {}}, {32u, 0u, userData, compute, std::nullopt, std::nullopt, regions}, device.Target(), {0u, 0u, 0u, 128u}};
        const auto shader = Recompile(request);
        Require(shader.bindlessHeap == heap, "materialization fixture did not select the requested image table ABI");
        if (artifact.variantId == 0u) artifact = shader;
        else Require(shader.cacheHit && shader.variantId == artifact.variantId, "bindless table changed the compiled artifact");
        if (iteration == 1u && !heap) {
            auto invalid = shader;
            auto binding = std::ranges::find_if(invalid.bindings, [](const DescriptorBinding& value) { return value.role == DescriptorRole::ImageTableMap; });
            Require(binding != invalid.bindings.end(), "bindless shader has no image table map");
            binding->guestDescriptor.at(ImageTableAbi::HeaderElementCount) += 1u;
            bool rejected = false;
            try {
                device.Dispatch(invalid, 1u, 1u, 1u);
            } catch (const std::exception& error) {
                rejected = std::string_view(error.what()).find("image table map disagrees with its image binding") != std::string_view::npos;
            }
            Require(rejected, "driver accepted an image table map naming more elements than its bound table");
        }
        device.Dispatch(shader, 1u, 1u, 1u);
        device.SubmitRecorded(false);
    }
    device.WaitIdle();
    for (std::uint32_t iteration = 0u; iteration < guest.size(); ++iteration) {
        const auto expected = iteration % 6u == 0u ? 0xdeadbeefu : iteration % 4u < 2u ? textures[iteration % 2u][0] : 0u;
        Require(guest[iteration].output[0] == expected, "bindless resource selection or lifetime failed at " + std::to_string(iteration) + " value=" + std::to_string(guest[iteration].output[0]) + " expected=" + std::to_string(expected));
    }
}

}

int main(int argc, char** argv) {
    try {
        const bool heap = argc == 2 && std::string_view(argv[1]) == "--heap";
        if (argc != 1 && !heap) throw std::invalid_argument("expected --heap");
        if (heap) {
            const char* setting = std::getenv("APS5_BINDLESS_IMAGES");
            Require(setting != nullptr && std::string_view(setting) == "1", "--heap requires APS5_BINDLESS_IMAGES=1");
        }
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (heap && !device->BindlessImagesEnabled()) {
            const auto reason = device->BindlessUnsupportedReason();
            Require(!reason.empty(), "the device did not start the requested bindless heap");
            Require(std::getenv("ANYPS5_REQUIRE_VULKAN") == nullptr, "bindless images: the required heap is unavailable: " + std::string(reason));
            std::cout << "bindless images: skipped, " << reason << '\n';
            return VulkanTestSkipped;
        }
        if (heap && device->DriverId() == VK_DRIVER_ID_MESA_LLVMPIPE) {
            std::cout << "bindless images: skipped, unproven on CPU Vulkan (llvmpipe): it faults on a raw-address load that no invocation takes (issue #29543)\n";
            return VulkanTestSkipped;
        }
        if (heap) {
            using AgcDriver::Graphics::DescriptorHeap;
            const auto context = device->graphicsContext();
            auto& live = context.bindlessTable->Heap();
            DescriptorHeap layouts(context, DescriptorHeap::DeviceCapacities(context), DescriptorHeap::LayoutsOnly{});
            Require(layouts.Held() == live.Held(), "layout-only mode changed the heap capacities");
            for (const auto stages : {VK_SHADER_STAGE_COMPUTE_BIT, VK_SHADER_STAGE_FRAGMENT_BIT}) {
                const auto layout = layouts.Layout(stages);
                Require(layout != VK_NULL_HANDLE && layouts.Layout(stages) == layout, "layout-only mode did not reuse the descriptor layout");
            }
            Require(layouts.EmptyLayout() != VK_NULL_HANDLE, "layout-only mode could not create an empty descriptor layout");
            bool refused = false;
            try {
                static_cast<void>(layouts.Set(VK_SHADER_STAGE_COMPUTE_BIT));
            } catch (const std::runtime_error&) {
                refused = true;
            }
            Require(refused, "layout-only mode returned a descriptor set");
        }
        Run(*device, heap);
        std::cout << "bindless image materialization tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
