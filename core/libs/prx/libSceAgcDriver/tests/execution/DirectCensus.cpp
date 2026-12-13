#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::PerformanceTrace;
using AgcDriver::Graphics::ClassifyDirectDraw;
using AgcDriver::Graphics::CompiledShader;
using AgcDriver::Graphics::DirectCensusReason;
using AgcDriver::Graphics::DirectCensusReasonCount;
using AgcDriver::Graphics::DirectCensusScopeNames;
using ShaderRecompiler::DescriptorBinding;
using ShaderRecompiler::DescriptorImageShape;
using ShaderRecompiler::DescriptorKind;
using ShaderRecompiler::DescriptorRole;
using ShaderRecompiler::RecompileResult;
using ShaderRecompiler::ShaderStage;

constexpr const char* CensusThread = "direct census";

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error("direct census: " + message);
}

const char* Name(DirectCensusReason reason) {
    return DirectCensusScopeNames[static_cast<std::size_t>(reason)];
}

struct Case {
    std::string what;
    AgcDriver::Graphics::State state{};
    AgcDriver::Pm4::DrawParameters draw{};
    std::vector<RecompileResult> programs;
    bool primitiveListRestart = false;
    DirectCensusReason expected = DirectCensusReason::Qualifies;
};

DescriptorBinding Binding(DescriptorRole role, DescriptorKind kind, std::uint32_t count = 1) {
    DescriptorBinding binding{};
    binding.role = role;
    binding.kind = kind;
    binding.count = count;
    return binding;
}

Case Plain(std::string what, DirectCensusReason expected) {
    Case draw;
    draw.what = std::move(what);
    draw.expected = expected;
    draw.state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    draw.draw.indexCount = 3;
    draw.draw.instanceCount = 1;
    draw.draw.indexed = true;
    draw.programs.resize(2);
    return draw;
}

DescriptorBinding Sampled(DescriptorImageShape shape) {
    auto binding = Binding(DescriptorRole::GuestImages, DescriptorKind::SampledImage);
    binding.imageShape = shape;
    return binding;
}

DescriptorBinding ReadBuffers(std::uint32_t count, std::initializer_list<bool> written) {
    auto binding = Binding(DescriptorRole::GuestBuffers, DescriptorKind::StorageBuffer, count);
    binding.bufferWritten = ShaderRecompiler::ElementFlags(written);
    return binding;
}

std::vector<Case> Cases() {
    std::vector<Case> cases;
    cases.push_back(Plain("a direct indexed triangle list with no resources", DirectCensusReason::Qualifies));
    {
        auto draw = Plain("an indirect draw whose program also reads through addresses", DirectCensusReason::Indirect);
        draw.draw.indirect.emplace();
        draw.programs[0].bindings.push_back(Binding(DescriptorRole::BdaPagetable, DescriptorKind::StorageBuffer));
        cases.push_back(std::move(draw));
    }
    {
        auto draw = Plain("a draw whose pixel program reads through addresses and samples a multisampled image", DirectCensusReason::Address);
        draw.programs[1].bindings.push_back(Sampled(DescriptorImageShape::Image2DMultisample));
        draw.programs[1].bindings.push_back(Binding(DescriptorRole::BdaPagetable, DescriptorKind::StorageBuffer));
        cases.push_back(std::move(draw));
    }
    {
        auto draw = Plain("a draw with an image table outside the bindless heap", DirectCensusReason::Image);
        draw.programs[1].bindings.push_back(Binding(DescriptorRole::ImageTable, DescriptorKind::SampledImage));
        cases.push_back(std::move(draw));
    }
    {
        auto draw = Plain("a draw with an image table on the bindless heap", DirectCensusReason::Qualifies);
        draw.programs[1].bindings.push_back(Binding(DescriptorRole::ImageTable, DescriptorKind::SampledImage));
        draw.programs[1].bindlessHeap = true;
        cases.push_back(std::move(draw));
    }
    {
        auto draw = Plain("a draw with a storage image table", DirectCensusReason::Image);
        draw.programs[1].bindings.push_back(Binding(DescriptorRole::ImageStorageTable, DescriptorKind::StorageImage));
        draw.programs[1].bindlessHeap = true;
        cases.push_back(std::move(draw));
    }
    {
        auto draw = Plain("a draw sampling a direct 2D image", DirectCensusReason::Qualifies);
        draw.programs[1].bindings.push_back(Sampled(DescriptorImageShape::Image2D));
        cases.push_back(std::move(draw));
    }
    {
        auto draw = Plain("a draw sampling a direct multisampled array image", DirectCensusReason::Image);
        auto binding = Binding(DescriptorRole::GuestImages, DescriptorKind::SampledImage, 2);
        binding.imageShapes = {DescriptorImageShape::Image2D, DescriptorImageShape::Image2DMultisampleArray};
        draw.programs[1].bindings.push_back(binding);
        cases.push_back(std::move(draw));
    }
    {
        auto draw = Plain("a draw reading a direct storage image", DirectCensusReason::Image);
        draw.programs[1].bindings.push_back(Binding(DescriptorRole::GuestImages, DescriptorKind::StorageImage));
        cases.push_back(std::move(draw));
    }
    {
        auto draw = Plain("a draw reading two buffers through V#s", DirectCensusReason::Qualifies);
        draw.programs[0].bindings.push_back(ReadBuffers(2, {false, false}));
        cases.push_back(std::move(draw));
    }
    {
        auto draw = Plain("a draw storing to the second of two buffers", DirectCensusReason::Writes);
        draw.programs[1].bindings.push_back(ReadBuffers(2, {false, true}));
        cases.push_back(std::move(draw));
    }
    {
        auto draw = Plain("a draw whose buffer has no written flag", DirectCensusReason::Writes);
        draw.programs[1].bindings.push_back(ReadBuffers(2, {false}));
        cases.push_back(std::move(draw));
    }
    {
        auto draw = Plain("a draw using GDS and fetch attributes", DirectCensusReason::Writes);
        draw.programs[0].bindings.push_back(Binding(DescriptorRole::Gds, DescriptorKind::StorageBuffer));
        draw.programs[0].vertexAttributes.push_back({});
        cases.push_back(std::move(draw));
    }
    {
        auto draw = Plain("a quad list with fetch attributes", DirectCensusReason::Fetch);
        draw.state.quadList = true;
        draw.programs[0].vertexAttributes.push_back({});
        cases.push_back(std::move(draw));
    }
    {
        auto draw = Plain("a quad list", DirectCensusReason::QuadList);
        draw.state.quadList = true;
        cases.push_back(std::move(draw));
    }
    {
        auto draw = Plain("an indexed triangle list with restart and no device list restart", DirectCensusReason::Restart);
        draw.state.primitiveRestart = true;
        cases.push_back(std::move(draw));
    }
    {
        auto draw = Plain("an indexed triangle list with restart on a device with list restart", DirectCensusReason::Qualifies);
        draw.state.primitiveRestart = true;
        draw.primitiveListRestart = true;
        cases.push_back(std::move(draw));
    }
    {
        auto draw = Plain("an indexed triangle strip with restart", DirectCensusReason::Qualifies);
        draw.state.primitiveRestart = true;
        draw.state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        cases.push_back(std::move(draw));
    }
    {
        auto draw = Plain("a non-indexed triangle list with restart enabled", DirectCensusReason::Qualifies);
        draw.state.primitiveRestart = true;
        draw.draw.indexed = false;
        cases.push_back(std::move(draw));
    }
    {
        auto draw = Plain("an indexed mesh draw with restart", DirectCensusReason::Mesh);
        draw.state.primitiveRestart = true;
        draw.state.stages.mesh.emplace();
        cases.push_back(std::move(draw));
    }
    return cases;
}

std::array<std::uint64_t, DirectCensusReasonCount> Counted() {
    const auto threads = PerformanceTrace::ThreadTotals();
    Require(threads.has_value(), "the trace totals cannot be read");
    std::array<std::uint64_t, DirectCensusReasonCount> counts{};
    for (const auto& thread : *threads) {
        if (thread.name != CensusThread) continue;
        for (const auto& entry : thread.totals) {
            for (std::size_t index = 0; index < DirectCensusReasonCount; ++index) {
                if (std::string_view(entry.scope) == DirectCensusScopeNames[index]) counts[index] += entry.count;
            }
        }
    }
    return counts;
}

}

int main() {
    try {
        Require(!PerformanceTrace::Configured(), "the test runs with APS5_TRACE_* set");
        auto cases = Cases();
        std::array<std::uint64_t, DirectCensusReasonCount> expected{};
        for (const auto& draw : cases) {
            std::vector<CompiledShader> shaders;
            shaders.push_back({ShaderStage::Vertex, &draw.programs[0], 0});
            shaders.push_back({ShaderStage::Fragment, &draw.programs[1], 0});
            const auto reason = ClassifyDirectDraw(draw.state, draw.draw, shaders, draw.primitiveListRestart);
            Require(reason == draw.expected, draw.what + " was classified as " + Name(reason) + ", not " + Name(draw.expected));
            ++expected[static_cast<std::size_t>(reason)];
        }
        for (std::size_t index = 0; index < DirectCensusReasonCount; ++index) {
            Require(expected[index] != 0, std::string("no case is classified as ") + DirectCensusScopeNames[index]);
        }
        PerformanceTrace::SetOverlayTotals(true);
        PerformanceTrace::BindThread(CensusThread);
        const auto before = Counted();
        for (const auto& draw : cases) AgcDriver::Graphics::CountDirectDraw(draw.expected);
        const auto after = Counted();
        PerformanceTrace::SetOverlayTotals(false);
        for (std::size_t index = 0; index < DirectCensusReasonCount; ++index) {
            Require(after[index] - before[index] == expected[index], std::string(DirectCensusScopeNames[index]) + " counted " + std::to_string(after[index] - before[index]) + " draws, not " + std::to_string(expected[index]));
            Require(AgcDriver::TraceFormat::GraphicsTrackScope(DirectCensusScopeNames[index]), std::string(DirectCensusScopeNames[index]) + " is left out of the summary's graphics track");
        }
        std::cout << "Direct census tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
