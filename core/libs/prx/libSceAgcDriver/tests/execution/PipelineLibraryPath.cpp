#include "prx/libSceAgcDriver/Execution/include/TessellationPipelineCache.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineLibrary.hpp"
#include "DepthFastClearHarness.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace AgcDriver::Graphics;
using DepthFastClearHarness::Covered;
using DepthFastClearHarness::DrawOptions;
using DepthFastClearHarness::Shaders;
using DepthFastClearHarness::Surface;

alignas(4096) std::array<float, DepthFastClearHarness::Width * DepthFastClearHarness::Height> Depth{};

using Paths = std::array<std::uint64_t, static_cast<std::size_t>(PipelineLibraryPath::Count)>;

void SetEnvironment(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}

Paths PathsOf(VkDevice device) {
    return PipelineLibraryCountersOf(device).paths;
}

void ExpectPath(AgcDriver::VulkanDevice& device, const Shaders& shaders, const DrawOptions& options, PipelineLibraryPath expected, std::optional<std::uint32_t> covered, std::string_view what) {
    const auto before = PathsOf(device.Device());
    Depth.fill(1.0f);
    const Surface surface{reinterpret_cast<std::uintptr_t>(Depth.data()), 0, 0, false, VK_FORMAT_D32_SFLOAT};
    const auto drawn = DepthFastClearHarness::Draw(device, shaders, surface, options);
    Require(!covered || drawn == *covered, std::string(what) + ": covered " + std::to_string(drawn) + " of " + std::to_string(covered.value_or(0u)) + " pixels");
    const auto after = PathsOf(device.Device());
    for (std::size_t path = 0; path < after.size(); ++path) {
        const auto created = after[path] - before[path];
        const bool wanted = path == static_cast<std::size_t>(expected);
        Require(created == (wanted ? 1u : 0u), std::string(what) + ": " + std::to_string(created) + " pipelines were counted as " + std::string(PipelineLibraryPathName(static_cast<PipelineLibraryPath>(path))) + ", expected one pipeline counted as " + std::string(PipelineLibraryPathName(expected)));
    }
}

void ExpectParts(AgcDriver::VulkanDevice& device, const Shaders& shaders, const DrawOptions& options, const std::array<std::uint64_t, 4>& built, std::string_view what) {
    const auto before = PipelineLibraryCountersOf(device.Device());
    ExpectPath(device, shaders, options, PipelineLibraryPath::Library, Covered, what);
    const auto after = PipelineLibraryCountersOf(device.Device());
    constexpr std::array<std::string_view, 4> parts{"vertex input", "pre-rasterization", "fragment shader", "fragment output"};
    for (std::size_t part = 0; part < parts.size(); ++part) {
        const auto made = after.built[part] - before.built[part];
        Require(made == built[part], std::string(what) + ": built " + std::to_string(made) + " " + std::string(parts[part]) + " libraries, expected " + std::to_string(built[part]));
    }
    Require(after.linked - before.linked == 1u, std::string(what) + ": linked " + std::to_string(after.linked - before.linked) + " pipelines from libraries, expected one");
}

Shaders WithHeap(const Shaders& compiled) {
    auto shaders = compiled;
    shaders.pixel.bindlessHeap = true;
    return shaders;
}

}

int main() {
    try {
        std::vector<std::byte> libraryPixels;
        {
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
            ExpectPath(*device, compiled, {.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST}, refused(PipelineLibraryPath::LinePrimitives), std::nullopt, "a line list");
            ExpectPath(*device, compiled, {.topology = VK_PRIMITIVE_TOPOLOGY_LINE_STRIP}, refused(PipelineLibraryPath::LinePrimitives), std::nullopt, "a line strip");
            if (libraries && device->Target().tessellation && AgcDriver::TessellationPipelineCacheUsable(device->DriverId())) ExpectParts(*device, compiled, {.rectList = true}, {1u, 1u, 0u, 0u}, "a rect list with the plain draw's pixel stage");
            if (!device->BindlessImagesEnabled()) {
                std::printf("pipeline library path tests passed (%s, the device has no bindless heap)\n", libraries ? "pipeline libraries" : "no pipeline libraries");
                return 0;
            }
            if (!libraries) {
                ExpectPath(*device, WithHeap(compiled), {}, PipelineLibraryPath::Unsupported, Covered, "a bindless heap draw on a device without pipeline libraries");
                std::puts("pipeline library path tests passed (no pipeline libraries, with a bindless heap draw)");
                return 0;
            }
            ExpectParts(*device, WithHeap(compiled), {}, {0u, 1u, 1u, 0u}, "a draw whose pixel stage reads the bindless heap");
            libraryPixels.assign(DepthFastClearHarness::Pixels.begin(), DepthFastClearHarness::Pixels.end());
            ExpectParts(*device, WithHeap(compiled), {.depthWrite = true}, {0u, 0u, 0u, 0u}, "a second bindless heap pipeline with the same shaders");
        }
        SetEnvironment("APS5_NO_GPL", "1");
        const auto device = OpenVulkanTestDevice();
        Require(device != nullptr && !device->GraphicsPipelineLibraries() && device->BindlessImagesEnabled(), "the device without pipeline libraries could not be opened with the bindless heap");
        const auto compiled = DepthFastClearHarness::Compile(*device);
        ExpectPath(*device, WithHeap(compiled), {}, PipelineLibraryPath::Unsupported, Covered, "a whole bindless heap pipeline");
        Require(std::equal(libraryPixels.begin(), libraryPixels.end(), DepthFastClearHarness::Pixels.begin(), DepthFastClearHarness::Pixels.end()), "a bindless heap draw linked from pipeline libraries wrote other pixels than the whole pipeline");
        std::puts("pipeline library path tests passed (pipeline libraries, bindless heap draws linked from libraries and matching the whole pipeline)");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
