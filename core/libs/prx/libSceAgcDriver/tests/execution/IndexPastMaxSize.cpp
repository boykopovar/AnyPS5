#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <iostream>
#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <span>
#include <string>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 16;
constexpr std::uint32_t WaveSize = 64;
alignas(256) std::array<std::byte, Width * Height * 4> Pixels{};

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 11> PixelCode{
    0x7e0802ff, 0x3e4ccccd, 0x7e0a02ff, 0x3ecccccd, 0x7e0c02ff, 0x3f19999a, 0x7e0e02ff, 0x3f4ccccd,
    0xf800180f, 0x07060504, 0xbf810000,
};

constexpr std::array<std::uint8_t, 4> Source{0x33, 0x66, 0x99, 0xcc};

constexpr float Row = -0.0625f;
constexpr float Column(std::uint32_t x) { return (static_cast<float>(x) + 0.5f) / (Width / 2.0f) - 1.0f; }

using Positions = std::array<std::array<float, 4>, 3>;
alignas(256) constexpr Positions Triangle{{{-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}}};
alignas(256) constexpr Positions Points{{{Column(8), Row, 0.5f, 1.0f}, {Column(20), Row, 0.5f, 1.0f}, {Column(40), Row, 0.5f, 1.0f}}};

alignas(4) constexpr std::array<std::uint16_t, 4> Indices16{1, 2, 1, 1};
alignas(4) constexpr std::array<std::uint32_t, 4> Indices32{1, 2, 1, 1};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t stride, std::uint32_t count) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), count, 0x01016facu};
}

struct Case {
    const char* name;
    const Positions* positions;
    VkPrimitiveTopology topology;
    std::uint32_t maxSize;
    std::uint32_t count;
    std::uint32_t indexType = 0;
    bool restart = false;
    bool quadList = false;
    bool noColorTarget = false;
};

AgcDriver::Pm4::DrawParameters Resolve(const Case& test) {
    AgcDriver::QueueState queue;
    queue.indexType = test.indexType;
    queue.indexBase = test.indexType == 0 ? reinterpret_cast<std::uintptr_t>(Indices16.data()) : reinterpret_cast<std::uintptr_t>(Indices32.data());
    queue.instanceCount = 1;
    queue.userConfig[0x24a] = 0;
    const std::array<std::uint32_t, 5> packet{0xc0033500u, test.maxSize, 0, test.count, 0};
    return AgcDriver::Pm4::ResolveDraw(packet, queue);
}

void Draw(AgcDriver::VulkanDevice& device, const Case& test, const std::function<bool()>& deviceCurrent = {}, std::size_t* keptBytes = nullptr) {
    Pixels.fill(std::byte{0});
    const auto target = device.Target();

    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto vertexBuffer = BufferDescriptor(test.positions->data(), 16u, static_cast<std::uint32_t>(test.positions->size()));
    std::copy(vertexBuffer.begin(), vertexBuffer.end(), vertexUserData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {WaveSize, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertex.useCache = false;
    const auto vertexResult = ShaderRecompiler::Recompile(vertex);
    const auto vertexPush = static_cast<std::uint32_t>(vertexResult.pushConstants.size());

    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    pixel.posX = true;
    pixel.posY = true;
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    const std::vector<std::uint32_t> pixelUserData(8, 0u);
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(PixelCode.data()), std::as_bytes(std::span(PixelCode))}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(PixelCode.data()), PixelCode, 0, {}},
        {WaveSize, 0, pixelUserData, std::nullopt, pixel, std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    fragment.useCache = false;
    const auto pixelResult = ShaderRecompiler::Recompile(fragment);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertexResult, 0},
        {ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)}
    }};

    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, WaveSize, WaveSize, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {Width, Height}, VK_FORMAT_R8G8B8A8_UNORM, Pixels.size(), 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {Width, Height};
    state.topology = test.topology;
    state.primitiveRestart = test.restart;
    state.quadList = test.quadList;
    state.viewport = {0, static_cast<float>(Height), static_cast<float>(Width), -static_cast<float>(Height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {Width, Height}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    state.blendConstants = {};
    if (test.noColorTarget) {
        state.hasColorTarget = false;
        state.color = {};
        state.colors.clear();
        state.blends.clear();
    }
    device.Draw(state, Resolve(test), shaders, {}, nullptr, nullptr, 0, nullptr, std::nullopt, deviceCurrent);
    if (keptBytes != nullptr) *keptBytes = AgcDriver::Graphics::Recorder::Active()->OpenKeptBytes();
    device.WaitIdle();
}

bool Covered(const std::vector<std::uint32_t>& columns, std::uint32_t x, std::uint32_t y) {
    return columns.empty() || (y == Height / 2 && std::ranges::find(columns, x) != columns.end());
}

void Check(const Case& test, const std::vector<std::uint32_t>& columns) {
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto expected = Covered(columns, x, y) ? Source : std::array<std::uint8_t, 4>{};
            const auto actual = Pixels.data() + (y * Width + x) * 4u;
            Require(std::memcmp(actual, expected.data(), 4) == 0, std::string(test.name) + ": pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") is " + (std::to_integer<int>(actual[0]) != 0 ? "drawn" : "not drawn"));
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        constexpr auto List = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        constexpr auto Strip = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        constexpr auto Point = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
        const std::array<std::pair<Case, std::vector<std::uint32_t>>, 8> cases{{
            {{"triangle straddling MAX_SIZE", &Triangle, List, 2, 3}, {}},
            {{"32-bit triangle straddling MAX_SIZE", &Triangle, List, 2, 3, 1}, {}},
            {{"list with primitive restart", &Triangle, List, 2, 3, 0, true}, {}},
            {{"strip with primitive restart", &Triangle, Strip, 2, 3, 0, true}, {}},
            {{"quad list", &Triangle, List, 2, 4, 0, false, true}, {}},
            {{"point list past MAX_SIZE", &Points, Point, 1, 3}, {8, 20}},
            {{"point list with MAX_SIZE 0", &Points, Point, 0, 3}, {8}},
            {{"in-range point", &Points, Point, 1, 1}, {20}},
        }};
        for (const auto& [test, columns] : cases) {
            Draw(*device, test);
            Check(test, columns);
        }
        const bool listRestart = device->graphicsContext().primitiveListRestart;
        struct Wait {
            Case test;
            std::vector<std::uint32_t> columns;
            unsigned resumed;
        };
        const std::array<Wait, 4> waits{{
            {{"padded point list behind a pending index write", &Points, Point, 1, 3}, {8, 20}, 1},
            {{"padded quad list behind a pending index write", &Triangle, List, 1, 4, 0, false, true, true}, {}, 1},
            {{"in-range quad list behind a pending index write", &Triangle, List, 4, 4, 0, false, true, true}, {}, 0},
            {{"in-range list restart behind a pending index write", &Points, Point, 1, 1, 0, true}, {20}, listRestart ? 1u : 0u},
        }};
        for (const auto& [test, columns, expected] : waits) {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            auto* recorder = AgcDriver::Graphics::Recorder::Active();
            Require(recorder != nullptr, "no recorder");
            if (!recorder->HasTimeline()) break;
            static_cast<void>(recorder->Commands());
            recorder->NotePendingWrite(reinterpret_cast<std::uintptr_t>(Indices16.data()), sizeof(Indices16));
            unsigned resumed = 0;
            Draw(*device, test, [&] { ++resumed; return true; });
            Require(resumed == expected, std::string(test.name) + ": released the GPU mutex " + std::to_string(resumed) + " times, expected " + std::to_string(expected));
            if (!test.noColorTarget) Check(test, columns);
        }
        {
            constexpr std::uint32_t Count = 1u << 20u;
            Case charged{"kept zero-padded indices", &Points, Point, 1, Count};
            charged.noColorTarget = true;
            std::size_t kept = 0;
            Draw(*device, charged, {}, &kept);
            Require(kept >= Count * sizeof(std::uint16_t), "the zero-padded index buffer was not charged to the recorder's kept bytes");
        }
        Case quads{"zero-padded quad list expanding past the limit", &Triangle, List, 1, 1u << 24u, 0, false, true};
        quads.noColorTarget = true;
        for (const auto& unbounded : {Case{"INDEX_COUNT far past MAX_SIZE", &Points, Point, 1, 0xffffffffu}, quads}) {
            try {
                Draw(*device, unbounded);
                Require(false, std::string(unbounded.name) + ": an unbounded zero-padded draw was accepted");
            } catch (const std::exception& error) {
                Require(std::string_view(error.what()).find("more zero indices") != std::string_view::npos, std::string("unexpected rejection: ") + error.what());
            }
        }
        std::puts("index past MAX_SIZE tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
