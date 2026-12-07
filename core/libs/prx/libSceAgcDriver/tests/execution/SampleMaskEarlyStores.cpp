#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderInputState.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 16;
constexpr std::uint32_t WaveSize = 64;
constexpr std::uint32_t EarlyZThenLateZ = 0x10u;
constexpr std::uint8_t Reference = 0x5au;
constexpr std::uint8_t Written = 0x33u;
constexpr std::byte Kept{0x40};
alignas(256) std::array<std::byte, Width * Height * 4> Pixels{};
alignas(256) std::array<std::byte, 128 * 128 * 4> DepthMemory{};
alignas(256) std::array<std::byte, 256 * 256> StencilMemory{};
alignas(256) std::array<std::uint32_t, Width * Height> Stores{};
alignas(4096) std::array<std::byte, 65536> RecordedPixels{};

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 4> PlainPixelCode{
    0x7e0e02f2, 0xf800180f, 0x07070707, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 12> StoringPixelCode{
    0x7e040f00, 0x7e060f01, 0x34060686, 0x4a040702, 0x34040482, 0x7e080281, 0xe0705000, 0x80000402,
    0x7e0e02f2, 0xf800180f, 0x07070707, 0xbf810000,
};

using Vertex = std::array<float, 4>;
using Triangle = std::array<Vertex, 3>;
alignas(256) constexpr Triangle Middle{{{-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}}};
alignas(256) constexpr Triangle Near{{{-1.0f, -1.0f, 0.25f, 1.0f}, {3.0f, -1.0f, 0.25f, 1.0f}, {-1.0f, 3.0f, 0.25f, 1.0f}}};
alignas(256) constexpr Triangle FarCorner{{{-1.0f, -1.0f, 0.75f, 1.0f}, {1.0f, -1.0f, 0.75f, 1.0f}, {-1.0f, 1.0f, 0.75f, 1.0f}}};

using Region = std::array<bool, Width * Height>;

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t stride, std::uint32_t count) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), count, stride == 0u ? 0x31016facu : 0x01016facu};
}

struct Pass {
    std::array<std::uint16_t, 4> quadSampleMask{1, 1, 1, 1};
    std::span<const Vertex> vertices = Middle;
    std::span<const std::uint32_t> pixelCode = PlainPixelCode;
    std::uint32_t shaderControl = EarlyZThenLateZ;
    bool depthTest = false;
    bool depthWrite = false;
    VkCompareOp depthCompare = VK_COMPARE_OP_ALWAYS;
    VkStencilOpState stencil{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xffu, 0u, 0u};
};

struct Built {
    ShaderRecompiler::RecompileResult vertex;
    ShaderRecompiler::RecompileResult pixel;
    AgcDriver::Graphics::State state;
    AgcDriver::Pm4::DrawParameters draw{};
    std::uint32_t pixelPushOffset = 0;

    std::array<AgcDriver::Graphics::CompiledShader, 2> Shaders() const {
        return {{{ShaderStage::Vertex, &vertex, 0}, {ShaderStage::Fragment, &pixel, pixelPushOffset}}};
    }
};

std::unique_ptr<Built> Build(AgcDriver::VulkanDevice& device, const Pass& pass, bool resident) {
    auto built = std::make_unique<Built>();
    const auto target = device.Target();
    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto vertexBuffer = BufferDescriptor(pass.vertices.data(), 16u, static_cast<std::uint32_t>(pass.vertices.size()));
    std::copy(vertexBuffer.begin(), vertexBuffer.end(), vertexUserData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {WaveSize, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertex.useCache = false;
    built->vertex = ShaderRecompiler::Recompile(vertex);
    const auto vertexPush = static_cast<std::uint32_t>(built->vertex.pushConstants.size());

    auto& state = built->state;
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, WaveSize, WaveSize, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {Width, Height}, VK_FORMAT_R8G8B8A8_UNORM, Pixels.size(), 0xe4u};
    if (resident) {
        const AgcDriver::Graphics::ColorTargetLayout layout(Width, Height, AgcDriver::Graphics::ColorTileMode::RenderTarget, 4);
        Require(layout.Bytes() <= RecordedPixels.size(), "the tiled color target does not fit its backing");
        state.color = {reinterpret_cast<std::uintptr_t>(RecordedPixels.data()), {Width, Height}, VK_FORMAT_R8G8B8A8_UNORM, layout.Bytes(), 0xe4u};
        state.color.surfaceAddress = state.color.address;
        state.color.surfaceExtent = state.color.extent;
        state.color.tileMode = AgcDriver::Graphics::ColorTileMode::RenderTarget;
    }
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.depth = AgcDriver::Graphics::DepthTarget{reinterpret_cast<std::uintptr_t>(DepthMemory.data()), reinterpret_cast<std::uintptr_t>(StencilMemory.data()), {Width, Height}, VK_FORMAT_D32_SFLOAT_S8_UINT, 0.0f, 0};
    state.depthTest = pass.depthTest;
    state.depthWrite = pass.depthWrite;
    state.depthCompare = pass.depthCompare;
    state.stencilTest = true;
    state.stencilFront = pass.stencil;
    state.stencilBack = pass.stencil;
    state.renderExtent = {Width, Height};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(Height), static_cast<float>(Width), -static_cast<float>(Height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {Width, Height}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    state.blendConstants = {};
    state.quadSampleMask = pass.quadSampleMask;
    state.pixelEarlyZ = AgcDriver::Graphics::PixelEarlyZ(pass.shaderControl);

    const AgcDriver::Registers context{{0x1b3, 0x300u}, {0x1b4, 0x300u}, {0x1b6, 0u}, {0x1c5, 9u}, {0x203, pass.shaderControl}};
    auto pixel = AgcDriver::Graphics::DecodePixelStageInfo(context, AgcDriver::Graphics::ExportMappings(state));
    Require(pixel.earlyZ == state.pixelEarlyZ, "the pixel stage and the decoded state disagree on early Z");
    pixel.quadPixelMask = AgcDriver::Graphics::QuadPixelMask(state);
    std::vector<std::uint32_t> pixelUserData(4, 0u);
    const auto stores = BufferDescriptor(Stores.data(), 0u, static_cast<std::uint32_t>(sizeof(Stores)));
    std::copy(stores.begin(), stores.end(), pixelUserData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(pass.pixelCode.data()), std::as_bytes(pass.pixelCode)}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(pass.pixelCode.data()), pass.pixelCode, 0, {}},
        {WaveSize, 0, pixelUserData, std::nullopt, pixel, std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    fragment.useCache = false;
    built->pixel = ShaderRecompiler::Recompile(fragment);
    built->pixelPushOffset = PixelPushOffset(vertexPush, target);
    built->draw = {0, static_cast<std::uint32_t>(pass.vertices.size()), 0, 1, 0, false};
    return built;
}

void Draw(AgcDriver::VulkanDevice& device, const Pass& pass) {
    Pixels.fill(Kept);
    Stores.fill(0);
    const auto built = Build(device, pass, false);
    device.Draw(built->state, built->draw, built->Shaders());
    device.WaitIdle();
}

void Recorded(AgcDriver::VulkanDevice& device, const Pass& pass, const std::string& what) {
    Stores.fill(0);
    const auto built = Build(device, pass, true);
    device.WaitIdle();
    const auto context = device.graphicsContext();
    const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    AgcDriver::Graphics::Recorder recorder(context);
    recorder.Activate();
    const auto before = AgcDriver::Graphics::DrawPassTotals()[0];
    AgcDriver::Graphics::Draw(context, built->state, built->draw, built->Shaders());
    const auto after = AgcDriver::Graphics::DrawPassTotals()[0];
    recorder.Submit();
    recorder.Sync();
    Require(after.draws - before.draws == 1u, what + ": the draw was not recorded into a pass");
}

std::string Counted(AgcDriver::VulkanDevice& device, const Pass& pass) {
    Stores.fill(0);
    const auto built = Build(device, pass, true);
    device.WaitIdle();
    const auto context = device.graphicsContext();
    const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    AgcDriver::Graphics::Recorder recorder(context);
    recorder.Activate();
    recorder.CountSamples();
    std::string refusal;
    try {
        AgcDriver::Graphics::Draw(context, built->state, built->draw, built->Shaders());
    } catch (const std::exception& error) {
        refusal = error.what();
    }
    recorder.Submit();
    recorder.Sync();
    return refusal;
}

std::string Refusal(AgcDriver::VulkanDevice& device, const Pass& pass) {
    try {
        Draw(device, pass);
    } catch (const std::exception& error) {
        return error.what();
    }
    return {};
}

bool Covered(std::uint8_t quadPixelMask, std::uint32_t x, std::uint32_t y) {
    return ((quadPixelMask >> ((x & 1u) | ((y & 1u) << 1u))) & 1u) != 0u;
}

void CheckStores(const std::function<bool(std::uint32_t, std::uint32_t)>& stored, const std::string& what) {
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto store = Stores[y * Width + x];
            Require(store == (stored(x, y) ? 1u : 0u), what + ": pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") stored " + std::to_string(store) + ", expected " + (stored(x, y) ? "1" : "0"));
        }
    }
}

void Check(const std::function<bool(std::uint32_t, std::uint32_t)>& drawn, const std::function<bool(std::uint32_t, std::uint32_t)>& stored, const std::string& what) {
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto expected = drawn(x, y) ? std::byte{255} : Kept;
            const auto actual = Pixels[(y * Width + x) * 4u];
            Require(actual == expected, what + ": pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") is " + std::to_string(static_cast<unsigned>(actual)) + ", expected " + (drawn(x, y) ? "drawn" : "kept"));
        }
    }
    CheckStores(stored, what);
}

}

int main() {
    try {
#ifdef _WIN32
        _putenv_s("APS5_PROFILE_DRAW", "1");
#else
        setenv("APS5_PROFILE_DRAW", "1", 1);
#endif
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const VkStencilOpState replace{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, Reference};
        const VkStencilOpState equal{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL, 0xffu, 0u, Reference};
        const VkStencilOpState always{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xffu, 0u, 0u};
        const VkStencilOpState zero{VK_STENCIL_OP_ZERO, VK_STENCIL_OP_ZERO, VK_STENCIL_OP_ZERO, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, 0u};
        const VkStencilOpState written{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, Written};
        const auto nowhere = [](std::uint32_t, std::uint32_t) { return false; };
        const auto prepare = [&] {
            Pass reset;
            reset.vertices = Near;
            reset.depthTest = true;
            reset.depthWrite = true;
            reset.stencil = zero;
            Draw(*device, reset);
            Check([](std::uint32_t, std::uint32_t) { return true; }, nowhere, "the full-screen draw that resets depth to 0.25 and stencil to 0");
            Pass corner;
            corner.vertices = FarCorner;
            corner.depthTest = true;
            corner.depthWrite = true;
            corner.stencil = replace;
            Draw(*device, corner);
        };
        prepare();
        Region region{};
        std::array<std::uint32_t, 4> insidePerQuadPixel{};
        std::array<std::uint32_t, 4> outsidePerQuadPixel{};
        for (std::uint32_t pixel = 0; pixel < Width * Height; ++pixel) {
            region[pixel] = Pixels[pixel * 4u] == std::byte{255};
            const auto quadPixel = ((pixel % Width) & 1u) | (((pixel / Width) & 1u) << 1u);
            ++(region[pixel] ? insidePerQuadPixel : outsidePerQuadPixel)[quadPixel];
        }
        for (std::uint32_t quadPixel = 0; quadPixel < 4; ++quadPixel) Require(insidePerQuadPixel[quadPixel] != 0u && outsidePerQuadPixel[quadPixel] != 0u, "the corner triangle that sets depth 0.75 and the stencil reference does not split the pixels of quad position " + std::to_string(quadPixel));
        const auto inside = [&](std::uint32_t x, std::uint32_t y) { return region[y * Width + x]; };
        const std::string writesRefused = "for this draw that writes depth or stencil";
        Pass storing;
        for (const std::uint8_t quadPixelMask : {std::uint8_t{0x1}, std::uint8_t{0x2}, std::uint8_t{0x6}, std::uint8_t{0x9}, std::uint8_t{0xe}}) {
            const auto mask = "quad pixel mask " + std::to_string(quadPixelMask);
            const auto kept = [&](std::uint32_t x, std::uint32_t y) { return Covered(quadPixelMask, x, y); };
            const auto passing = [&](std::uint32_t x, std::uint32_t y) { return Covered(quadPixelMask, x, y) && region[y * Width + x]; };
            storing = Pass{};
            for (std::uint32_t pixel = 0; pixel < 4; ++pixel) storing.quadSampleMask[pixel] = static_cast<std::uint16_t>((quadPixelMask >> pixel) & 1u);
            storing.pixelCode = StoringPixelCode;
            storing.depthTest = true;
            storing.depthCompare = VK_COMPARE_OP_LESS;
            storing.stencil = always;
            Draw(*device, storing);
            Check(passing, passing, mask + ", the storing early-Z program at depth 0.5 under a LESS depth test");
            storing.shaderControl = 0u;
            Draw(*device, storing);
            Check(passing, kept, mask + ", the storing late-Z program at depth 0.5 under a LESS depth test");
            storing.shaderControl = EarlyZThenLateZ;
            storing.depthTest = false;
            storing.stencil = equal;
            Draw(*device, storing);
            Check(passing, passing, mask + ", the storing early-Z program under a stencil test for the reference");
            storing.depthTest = true;
            storing.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;
            storing.stencil = always;
            Draw(*device, storing);
            Check([&](std::uint32_t x, std::uint32_t y) { return kept(x, y) && !inside(x, y); }, [&](std::uint32_t x, std::uint32_t y) { return kept(x, y) && !inside(x, y); }, mask + ", the storing early-Z program at depth 0.5 under a GEQUAL depth test");
            Pass depthProbe;
            depthProbe.depthTest = true;
            depthProbe.depthCompare = VK_COMPARE_OP_LESS;
            depthProbe.stencil = always;
            Draw(*device, depthProbe);
            Check(inside, nowhere, mask + ", depth after the storing draws that write none");
            Pass stencilProbe;
            stencilProbe.stencil = equal;
            Draw(*device, stencilProbe);
            Check(inside, nowhere, mask + ", stencil after the storing draws that write none");
            storing.depthCompare = VK_COMPARE_OP_LESS;
            Recorded(*device, storing, mask + ", the storing early-Z program recorded into a pass");
            CheckStores(passing, mask + ", the storing early-Z program recorded into a pass");
            auto depthWriting = storing;
            depthWriting.depthWrite = true;
            const auto depthRefusal = Refusal(*device, depthWriting);
            Require(depthRefusal.find(writesRefused) != std::string::npos, mask + ", the storing early-Z program with depth writes was not refused for its depth writes" + (depthRefusal.empty() ? std::string() : ": " + depthRefusal));
            auto stencilWriting = storing;
            stencilWriting.stencil = written;
            const auto stencilRefusal = Refusal(*device, stencilWriting);
            Require(stencilRefusal.find(writesRefused) != std::string::npos, mask + ", the storing early-Z program with a stencil REPLACE was not refused for its stencil writes" + (stencilRefusal.empty() ? std::string() : ": " + stencilRefusal));
            Draw(*device, depthProbe);
            Check(inside, nowhere, mask + ", depth after the refused draws");
            Draw(*device, stencilProbe);
            Check(inside, nowhere, mask + ", stencil after the refused draws");
        }
        const auto counted = Counted(*device, storing);
        Require(counted.find("while occlusion queries count samples") != std::string::npos, "the storing early-Z program under a quad mask drew while occlusion queries count samples" + (counted.empty() ? std::string() : ": " + counted));
        storing.shaderControl = 0u;
        const auto lateCounted = Counted(*device, storing);
        Require(lateCounted.empty(), "the storing late-Z program under a quad mask was refused while occlusion queries count samples: " + lateCounted);
        CheckStores([&](std::uint32_t x, std::uint32_t y) { return Covered(0xe, x, y); }, "the storing late-Z program under quad pixel mask 14 while occlusion queries count samples");
        std::puts("quad sample mask early store tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
