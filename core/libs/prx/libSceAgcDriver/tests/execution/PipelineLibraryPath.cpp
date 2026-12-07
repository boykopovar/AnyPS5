#include "prx/libSceAgcDriver/Graphics/include/PipelineLibrary.hpp"
#include "DepthFastClearHarness.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <set>
#include <string>
#include <string_view>

namespace {

using namespace AgcDriver::Graphics;
using DepthFastClearHarness::Covered;
using DepthFastClearHarness::DrawOptions;
using DepthFastClearHarness::Shaders;
using DepthFastClearHarness::Surface;

alignas(4096) std::array<float, DepthFastClearHarness::Width * DepthFastClearHarness::Height> Depth{};

using Paths = std::array<std::uint64_t, static_cast<std::size_t>(PipelineLibraryPath::Count)>;

Paths PathsOf(VkDevice device) {
    return PipelineLibraryCountersOf(device).paths;
}

void ExpectPath(AgcDriver::VulkanDevice& device, const Shaders& shaders, const DrawOptions& options, PipelineLibraryPath expected, std::uint32_t covered, std::string_view what) {
    const auto before = PathsOf(device.Device());
    Depth.fill(1.0f);
    const Surface surface{reinterpret_cast<std::uintptr_t>(Depth.data()), 0, 0, false, VK_FORMAT_D32_SFLOAT};
    const auto drawn = DepthFastClearHarness::Draw(device, shaders, surface, options);
    Require(drawn == covered, std::string(what) + ": covered " + std::to_string(drawn) + " of " + std::to_string(covered) + " pixels");
    const auto after = PathsOf(device.Device());
    for (std::size_t path = 0; path < after.size(); ++path) {
        const auto created = after[path] - before[path];
        const bool wanted = path == static_cast<std::size_t>(expected);
        Require(created == (wanted ? 1u : 0u), std::string(what) + ": " + std::to_string(created) + " pipelines were counted as " + std::string(PipelineLibraryPathName(static_cast<PipelineLibraryPath>(path))) + ", expected one pipeline counted as " + std::string(PipelineLibraryPathName(expected)));
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        std::set<std::string_view> names;
        for (std::uint32_t path = 0; path < static_cast<std::uint32_t>(PipelineLibraryPath::Count); ++path) names.insert(PipelineLibraryPathName(static_cast<PipelineLibraryPath>(path)));
        Require(names.size() == static_cast<std::size_t>(PipelineLibraryPath::Count), "two pipeline library paths share a name");
        const bool libraries = device->GraphicsPipelineLibraries();
        const auto refused = [&](PipelineLibraryPath reason) { return libraries ? reason : PipelineLibraryPath::Unsupported; };
        const auto compiled = DepthFastClearHarness::Compile(*device);
        ExpectPath(*device, compiled, {}, refused(PipelineLibraryPath::Library), Covered, "a plain draw");
        ExpectPath(*device, compiled, {.rasterizerDiscard = true}, refused(PipelineLibraryPath::RasterizerDiscard), 0u, "a draw with the rasterizer discarded");
        const bool heap = device->BindlessImagesEnabled();
        if (heap) {
            auto heapShaders = compiled;
            heapShaders.pixel.bindlessHeap = true;
            ExpectPath(*device, heapShaders, {}, refused(PipelineLibraryPath::BindlessHeap), Covered, "a draw whose pixel stage reads the bindless heap");
        }
        std::printf("pipeline library path tests passed (%s%s)\n", libraries ? "pipeline libraries" : "no pipeline libraries", heap ? ", with a bindless heap draw" : ", the device has no bindless heap");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
