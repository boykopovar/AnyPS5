#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RenderOverride.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderInputState.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 16;
constexpr std::uint32_t WaveSize = 64;
constexpr std::uint32_t EarlyZThenLateZ = 0x10u;
constexpr std::uint8_t Reference = 0x5au;
constexpr std::byte Kept{0x40};
alignas(256) std::array<std::byte, Width * Height * 4> Pixels{};
alignas(256) std::array<std::byte, 128 * 128 * 4> DepthMemory{};
alignas(256) std::array<std::byte, 256 * 256> StencilMemory{};
alignas(256) std::array<std::uint32_t, Width * Height> Stores{};
alignas(4096) std::array<std::byte, 65536> RecordedPixels{};
alignas(4096) std::array<std::uint32_t, Width * Height> ProbeStores{};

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
alignas(256) constexpr Triangle Between{{{-1.0f, -1.0f, 0.4f, 1.0f}, {3.0f, -1.0f, 0.4f, 1.0f}, {-1.0f, 3.0f, 0.4f, 1.0f}}};
alignas(256) constexpr Triangle Behind{{{-1.0f, -1.0f, 0.55f, 1.0f}, {3.0f, -1.0f, 0.55f, 1.0f}, {-1.0f, 3.0f, 0.55f, 1.0f}}};
alignas(256) constexpr std::array<Vertex, 6> MiddleThenNearer{{{-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}, {-1.0f, -1.0f, 0.6f, 1.0f}, {3.0f, -1.0f, 0.6f, 1.0f}, {-1.0f, 3.0f, 0.6f, 1.0f}}};
constexpr std::uint8_t Written = 0x33u;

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
    bool probeStores = false;
    bool maskInShader = false;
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
    state.perSampleShading = pass.maskInShader;

    const AgcDriver::Registers context{{0x1b3, 0x300u}, {0x1b4, 0x300u}, {0x1b6, 0u}, {0x1c5, 9u}, {0x203, pass.shaderControl}};
    auto pixel = AgcDriver::Graphics::DecodePixelStageInfo(context, AgcDriver::Graphics::ExportMappings(state));
    Require(pixel.earlyZ == state.pixelEarlyZ, "the pixel stage and the decoded state disagree on early Z");
    pixel.quadPixelMask = AgcDriver::Graphics::QuadPixelMask(state);
    if (pass.maskInShader) pixel.quadSampleMask = AgcDriver::Graphics::QuadSampleMasks(state, {}, false);
    std::vector<std::uint32_t> pixelUserData(4, 0u);
    const auto stores = pass.probeStores ? BufferDescriptor(ProbeStores.data(), 0u, static_cast<std::uint32_t>(sizeof(ProbeStores))) : BufferDescriptor(Stores.data(), 0u, static_cast<std::uint32_t>(sizeof(Stores)));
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

void Draw(AgcDriver::VulkanDevice& device, const Pass& pass, bool first = true, bool last = true) {
    if (first) {
        Pixels.fill(Kept);
        Stores.fill(0);
    }
    const auto built = Build(device, pass, false);
    device.Draw(built->state, built->draw, built->Shaders());
    if (last) device.WaitIdle();
}

struct Passes {
    std::uint64_t begun = 0;
    std::uint64_t continued = 0;
};

Passes Recorded(AgcDriver::VulkanDevice& device, std::span<const Pass> passes, const std::string& what) {
    Stores.fill(0);
    ProbeStores.fill(0);
    std::vector<std::unique_ptr<Built>> built;
    for (const auto& pass : passes) built.push_back(Build(device, pass, true));
    device.WaitIdle();
    auto context = device.graphicsContext();
    if (std::ranges::any_of(passes, &Pass::maskInShader)) context.staticSampleMaskStopsShading = false;
    const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    AgcDriver::Graphics::Recorder recorder(context);
    recorder.Activate();
    const auto before = AgcDriver::Graphics::DrawPassTotals()[0];
    for (const auto& one : built) AgcDriver::Graphics::Draw(context, one->state, one->draw, one->Shaders());
    const auto after = AgcDriver::Graphics::DrawPassTotals()[0];
    recorder.Submit();
    recorder.Sync();
    Require(after.draws - before.draws == built.size(), what + ": " + std::to_string(after.draws - before.draws) + " of " + std::to_string(built.size()) + " draws were recorded into passes");
    return {after.passesBegun - before.passesBegun, after.passesContinued - before.passesContinued};
}

std::string Counted(AgcDriver::VulkanDevice& device, const Pass& pass, bool enabled = true, bool anchored = false) {
    Stores.fill(0);
    const auto built = Build(device, pass, true);
    built->state.countsSamples = enabled;
    if (anchored) built->state.depthAnchorSamples = 2u;
    device.WaitIdle();
    auto context = device.graphicsContext();
    const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    AgcDriver::Graphics::Recorder recorder(context);
    recorder.Activate();
    context.recorder = &recorder;
    recorder.CountSamples();
    if (!enabled) Require(!recorder.CountsDraw(false), "the recorder counts a draw that leaves the counter off");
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

bool Covered(std::uint8_t quadPixelMask, std::uint32_t x, std::uint32_t y) {
    return ((quadPixelMask >> ((x & 1u) | ((y & 1u) << 1u))) & 1u) != 0u;
}

void CheckStores(const std::function<bool(std::uint32_t, std::uint32_t)>& stored, const std::string& what, bool probe = false) {
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto store = probe ? ProbeStores[y * Width + x] : Stores[y * Width + x];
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
            const auto store = Stores[y * Width + x];
            Require(store == (stored(x, y) ? 1u : 0u), what + ": pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") stored " + std::to_string(store) + ", expected " + (stored(x, y) ? "1" : "0"));
        }
    }
}

void LoadRenderOverride(AgcDriver::VulkanDevice& device, const char* settings) {
    static std::uint32_t loads = 0;
    const auto root = std::filesystem::temp_directory_path() / ("anyps5-sample-mask-override-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(root / "hotreload");
    const auto file = root / "hotreload" / "render_state.txt";
    {
        std::ofstream out(file, std::ios::trunc);
        Require(static_cast<bool>(out), "cannot write the render override file " + file.string());
        out << settings;
    }
    std::filesystem::last_write_time(file, std::filesystem::file_time_type::clock::now() + std::chrono::seconds(++loads));
    const auto previous = std::filesystem::current_path();
    std::filesystem::current_path(root);
    const bool loaded = AgcDriver::Graphics::PollRenderOverride();
    std::filesystem::current_path(previous);
    std::filesystem::remove_all(root);
    Require(loaded, std::string("the render override was not loaded: ") + settings);
    const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    device.DropGraphicsPipelines();
}

}

int main() {
    try {
#ifdef _WIN32
        _putenv_s("APS5_PROFILE_DRAW", "1");
        _putenv_s("APS5_HOT_RELOAD", "1");
#else
        setenv("APS5_PROFILE_DRAW", "1", 1);
        setenv("APS5_HOT_RELOAD", "1", 1);
#endif
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const VkStencilOpState replace{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, Reference};
        const VkStencilOpState equal{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL, 0xffu, 0u, Reference};
        const VkStencilOpState always{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xffu, 0u, 0u};
        const VkStencilOpState zero{VK_STENCIL_OP_ZERO, VK_STENCIL_OP_ZERO, VK_STENCIL_OP_ZERO, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, 0u};
        const auto nowhere = [](std::uint32_t, std::uint32_t) { return false; };
        const VkStencilOpState written{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, Written};
        const VkStencilOpState equalWritten{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL, 0xffu, 0u, Written};
        const VkStencilOpState equalZero{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL, 0xffu, 0u, 0u};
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
        for (const std::uint8_t quadPixelMask : {std::uint8_t{0x1}, std::uint8_t{0x2}, std::uint8_t{0x6}, std::uint8_t{0x9}, std::uint8_t{0xe}}) {
            const auto mask = "quad pixel mask " + std::to_string(quadPixelMask);
            const auto kept = [&](std::uint32_t x, std::uint32_t y) { return Covered(quadPixelMask, x, y); };
            const auto passing = [&](std::uint32_t x, std::uint32_t y) { return Covered(quadPixelMask, x, y) && region[y * Width + x]; };
            Pass storing;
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
            const auto outside = [&](std::uint32_t x, std::uint32_t y) { return kept(x, y) && !inside(x, y); };
            const auto untouched = [&](std::uint32_t x, std::uint32_t y) { return !kept(x, y) && !inside(x, y); };
            const auto insideOrWritten = [&](std::uint32_t x, std::uint32_t y) { return inside(x, y) || outside(x, y); };
            for (const bool overlapping : {false, true}) {
                const auto shape = mask + (overlapping ? ", two overlapping triangles in one draw" : ", one triangle");
                storing.vertices = overlapping ? std::span<const Vertex>(MiddleThenNearer) : std::span<const Vertex>(Middle);
                storing.depthTest = true;
                storing.depthWrite = true;
                storing.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;
                storing.stencil = written;
                Draw(*device, storing);
                Check(outside, outside, shape + ", the storing early-Z program with depth writes and a stencil REPLACE");
                Pass between;
                between.vertices = overlapping ? std::span<const Vertex>(Behind) : std::span<const Vertex>(Between);
                between.depthTest = true;
                between.depthCompare = VK_COMPARE_OP_LESS;
                between.stencil = always;
                Draw(*device, between);
                Check(insideOrWritten, nowhere, shape + ", depth is the draw's where the mask kept the pixel and the test passed, and the old depth elsewhere");
                Pass stencilWritten;
                stencilWritten.stencil = equalWritten;
                Draw(*device, stencilWritten);
                Check(outside, nowhere, shape + ", stencil is the draw's reference where the mask kept the pixel and the test passed");
                Pass stencilKept;
                stencilKept.stencil = equalZero;
                Draw(*device, stencilKept);
                Check(untouched, nowhere, shape + ", stencil is still 0 at the masked pixels the draw covered");
                stencilKept.stencil = equal;
                Draw(*device, stencilKept);
                Check(inside, nowhere, shape + ", stencil is still the corner's reference where the depth test failed");
                prepare();
                Draw(*device, storing, true, false);
                Draw(*device, between, false, true);
                Check(insideOrWritten, outside, shape + ", an unmasked draw right after the storing draw tests the depth the masked pixels had before it");
                prepare();
                Recorded(*device, std::array<Pass, 1>{storing}, shape + ", the storing draw recorded into a pass");
                CheckStores(outside, shape + ", the storing draw recorded into a pass");
                Draw(*device, between);
                Check(insideOrWritten, nowhere, shape + ", depth after the pass of the recorded storing draw");
                Draw(*device, stencilKept);
                Check(inside, nowhere, shape + ", stencil where the depth test failed, after the pass of the recorded storing draw");
                stencilKept.stencil = equalZero;
                Draw(*device, stencilKept);
                Check(untouched, nowhere, shape + ", stencil at the masked pixels after the pass of the recorded storing draw");
                prepare();
                Pass storingProbe = between;
                storingProbe.pixelCode = StoringPixelCode;
                storingProbe.probeStores = true;
                const auto split = Recorded(*device, std::array<Pass, 2>{storing, storingProbe}, shape + ", the storing draw and an unmasked draw recorded one after the other");
                Require(split.continued == 0u, shape + ", an unmasked storing draw recorded right after the storing draw joined its pass");
                CheckStores(outside, shape + ", the storing draw recorded before an unmasked draw");
                CheckStores(insideOrWritten, shape + ", an unmasked draw recorded right after the storing draw tests the depth the masked pixels had before it", true);
                prepare();
                const auto plain = Recorded(*device, std::array<Pass, 2>{storing, between}, shape + ", the storing draw and an unmasked draw that stores nothing recorded one after the other");
                Require(plain.continued == 0u, shape + ", an unmasked draw recorded right after the storing draw joined its pass");
                prepare();
            }
            Pass forced = storing;
            forced.vertices = Middle;
            forced.depthWrite = false;
            forced.stencil = always;
            LoadRenderOverride(*device, "force_depth_write=1\n");
            Draw(*device, forced);
            Check(outside, outside, mask + ", the storing early-Z program whose depth write the render override forces");
            LoadRenderOverride(*device, "force_depth_write=0\n");
            Pass forcedProbe;
            forcedProbe.vertices = Between;
            forcedProbe.depthTest = true;
            forcedProbe.depthCompare = VK_COMPARE_OP_LESS;
            forcedProbe.stencil = always;
            Draw(*device, forcedProbe);
            Check(insideOrWritten, nowhere, mask + ", depth after the draw whose depth write the render override forces is the draw's where the mask kept the pixel and the test passed, and the old depth elsewhere");
            prepare();
            storing.vertices = Middle;
            storing.depthWrite = false;
            storing.depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL;
            storing.stencil = written;
            Draw(*device, storing);
            Check(outside, outside, mask + ", the storing early-Z program with a stencil REPLACE and no depth writes");
            Pass stencilOnly;
            stencilOnly.stencil = equalWritten;
            Draw(*device, stencilOnly);
            Check(outside, nowhere, mask + ", stencil after the stencil-only write");
            stencilOnly.stencil = equalZero;
            Draw(*device, stencilOnly);
            Check(untouched, nowhere, mask + ", stencil at the masked pixels after the stencil-only write");
            prepare();
        }
        const std::string emptied = "a per-sample program that stores and writes depth and stencil under an empty sample mask, on a device whose static sample mask does not stop shading";
        Pass emptyMask;
        emptyMask.quadSampleMask = {0, 0, 0, 0};
        emptyMask.maskInShader = true;
        emptyMask.pixelCode = StoringPixelCode;
        emptyMask.depthTest = true;
        emptyMask.depthWrite = true;
        emptyMask.stencil = written;
        Recorded(*device, std::array<Pass, 1>{emptyMask}, emptied);
        CheckStores(nowhere, emptied);
        Pass depthKept;
        depthKept.vertices = Between;
        depthKept.depthTest = true;
        depthKept.depthCompare = VK_COMPARE_OP_LESS;
        depthKept.stencil = always;
        Draw(*device, depthKept);
        Check(inside, nowhere, emptied + ": depth");
        Pass referenceKept;
        referenceKept.stencil = equal;
        Draw(*device, referenceKept);
        Check(inside, nowhere, emptied + ": stencil");
        Pass counting;
        counting.quadSampleMask = {1, 0, 0, 1};
        counting.pixelCode = StoringPixelCode;
        counting.depthTest = true;
        counting.depthCompare = VK_COMPARE_OP_LESS;
        counting.stencil = always;
        const auto counted = Counted(*device, counting);
        Require(counted.find("while occlusion queries count samples") != std::string::npos, "the storing early-Z program under a quad mask drew while occlusion queries count samples" + (counted.empty() ? std::string() : ": " + counted));
        const auto uncounted = Counted(*device, counting, false);
        Require(uncounted.empty(), "the storing early-Z program under a quad mask was refused although its draw leaves the counter off: " + uncounted);
        CheckStores([&](std::uint32_t x, std::uint32_t y) { return Covered(0x9, x, y) && inside(x, y); }, "the storing early-Z program under quad pixel mask 9 beside occlusion queries that do not count its draw");
        constexpr std::string_view Counting = "while occlusion queries count samples";
        const Pass anchoredPass;
        const auto anchoredCounted = Counted(*device, anchoredPass, true, true);
        Require(anchoredCounted.find("a depth target with fewer samples than the rasterizer is unsupported for color-writing draws " + std::string(Counting)) != std::string::npos, "a color draw over a depth target with fewer samples than the rasterizer drew while occlusion queries count samples" + (anchoredCounted.empty() ? std::string() : ": " + anchoredCounted));
        const auto anchoredUncounted = Counted(*device, anchoredPass, false, true);
        Require(anchoredUncounted.find(Counting) == std::string::npos, "a color draw over a depth target with fewer samples than the rasterizer was refused for counting although its draw leaves the counter off: " + anchoredUncounted);
        counting.shaderControl = 0u;
        const auto lateCounted = Counted(*device, counting);
        Require(lateCounted.empty(), "the storing late-Z program under a quad mask was refused while occlusion queries count samples: " + lateCounted);
        CheckStores([](std::uint32_t x, std::uint32_t y) { return Covered(0x9, x, y); }, "the storing late-Z program under quad pixel mask 9 while occlusion queries count samples");
        std::puts("quad sample mask early store tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
