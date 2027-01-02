#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/ShaderMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineLibrary.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <latch>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

constexpr std::array<std::uint32_t, 3> ChannelOrders{0xfacu, 0xf2eu, 0xfa5u};
constexpr std::size_t SourceDraws = 4;
constexpr std::uint32_t FirstVertex = 0x240u;
constexpr std::uint32_t LastVertex = 0x80240u;
constexpr std::uint32_t UnitClip = 0x80000u;
constexpr std::uint32_t DepthClamp = 0x0c000000u;
constexpr std::array<std::array<std::uint32_t, 3>, 5> RectListModes{{{UnitClip, FirstVertex, 0u}, {UnitClip, LastVertex, 0u}, {UnitClip, FirstVertex, 0xf8u}, {UnitClip | DepthClamp, FirstVertex, 0u}, {0u, FirstVertex, 0u}}};
constexpr std::size_t Draws = SourceDraws + ChannelOrders.size() + 1;
constexpr std::size_t Groups = 1 + ChannelOrders.size() + 1;
std::size_t rectLists = 0;

alignas(256) constexpr std::array<std::uint32_t, 8> VertexCode{0x7e000208u, 0x7e020280u, 0x7e040280u, 0x7e0602f2u, 0xf80008cfu, 0x03020100u, 0xbf810000u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 8> LoadingVertexCode{0xe00c0000u, 0x80020000u, 0xbf8c3f70u, 0xf80008cfu, 0x03020100u, 0xbf810000u, 0xbf810000u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 8> PixelCode{0xf4000100u, 0xfa000000u, 0x7e000204u, 0x7e020280u, 0xf800180fu, 0x00010100u, 0xbf810000u, 0xbf810000u};
alignas(256) std::array<std::byte, 1024> ColorMemory{};
alignas(16) std::array<std::array<float, 4>, SourceDraws> Sources{};

struct Header {
    Shader shader{};
    ShaderUserData userData{};
};

alignas(8) Header VertexHeader{};
alignas(8) Header LoadingVertexHeader{};
alignas(8) Header PixelHeader{};

void Registered(Header& header, const std::uint32_t* code, std::size_t bytes, std::uint8_t type) {
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18u;
    header.shader.header_size = sizeof(Header);
    header.shader.shader_size = static_cast<std::uint32_t>(bytes);
    header.shader.code = code;
    header.shader.type = type;
    header.shader.user_data = &header.userData;
    AgcDriverRegisterShader_nid_postfix(&header.shader);
}

void Append(std::vector<std::uint32_t>& commands, std::uint32_t opcode, std::initializer_list<std::uint32_t> payload) {
    commands.push_back(0xc0000000u | (static_cast<std::uint32_t>(payload.size() - 1) << 16u) | (opcode << 8u));
    commands.insert(commands.end(), payload);
}

std::vector<std::uint32_t> EveryDraw() {
    const auto color = reinterpret_cast<std::uintptr_t>(ColorMemory.data());
    const auto vertex = reinterpret_cast<std::uintptr_t>(VertexCode.data());
    const auto pixel = reinterpret_cast<std::uintptr_t>(PixelCode.data());
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> context{
        {0x2d5, 0x2000},
        {0x1b6, 0}, {0x207, 0}, {0x200, 0}, {0x203, 0x800},
        {0x2dc, 0xaa00}, {0x2f8, 0}, {0x292, 2}, {0x293, 0},
        {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa},
        {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
        {0x206, 0x43f}, {0x204, UnitClip}, {0x205, FirstVertex},
        {0x8e, 0xf}, {0x8f, 0xf}, {0x202, 0xcc0010},
        {0x1c4, 0}, {0x1c5, 9}, {0x1c3, 4}, {0x31c, 0x28028},
        {0x31b, 0}, {0x31d, 0}, {0x3b0, (63u << 14u) | 3u},
        {0x3b8, 0x9000000u}, {0x1e0, 0},
        {0xc, 0}, {0xd, 0x40040},
        {0x81, 0x80000000}, {0x82, 0x40040},
        {0x90, 0x80000000}, {0x91, 0x40040},
        {0x94, 0x80000000}, {0x95, 0x40040},
        {0x318, static_cast<std::uint32_t>(color >> 8u)}, {0x390, static_cast<std::uint32_t>(color >> 40u)},
        {0x10f, std::bit_cast<std::uint32_t>(32.0f)}, {0x110, std::bit_cast<std::uint32_t>(32.0f)},
        {0x111, std::bit_cast<std::uint32_t>(-2.0f)}, {0x112, std::bit_cast<std::uint32_t>(2.0f)},
        {0x113, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0},
        {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)},
    };
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> shader{
        {0xc8, static_cast<std::uint32_t>(vertex >> 8u)}, {0xc9, static_cast<std::uint32_t>(vertex >> 40u)}, {0x8b, 1u << 1u}, {0x8c, 0},
        {0x008, static_cast<std::uint32_t>(pixel >> 8u)}, {0x009, static_cast<std::uint32_t>(pixel >> 40u)}, {0x00b, 2u << 1u},
    };
    std::vector<std::uint32_t> commands;
    Append(commands, 0x79, {0x242, 4});
    for (const auto& [offset, value] : context) Append(commands, 0x69, {offset, value});
    for (const auto& [offset, value] : shader) Append(commands, 0x76, {offset, value});
    for (const auto& source : Sources) {
        const auto address = reinterpret_cast<std::uintptr_t>(source.data());
        Append(commands, 0x76, {0x00c, static_cast<std::uint32_t>(address)});
        Append(commands, 0x76, {0x00d, static_cast<std::uint32_t>(address >> 32u)});
        Append(commands, 0x2d, {3, 2});
    }
    const auto loading = reinterpret_cast<std::uintptr_t>(LoadingVertexCode.data());
    const auto positions = reinterpret_cast<std::uintptr_t>(Sources.data());
    Append(commands, 0x76, {0x0c8, static_cast<std::uint32_t>(loading >> 8u), static_cast<std::uint32_t>(loading >> 40u)});
    for (const auto order : ChannelOrders) {
        Append(commands, 0x76, {0x08b, 4u << 1u, static_cast<std::uint32_t>(positions), static_cast<std::uint32_t>(positions >> 32u) & 0xffffu, sizeof(Sources), 0x3104d000u | order});
        Append(commands, 0x2d, {3, 2});
    }
    Append(commands, 0x69, {0x205, LastVertex});
    Append(commands, 0x2d, {3, 2});
    Append(commands, 0x79, {0x242, 17});
    for (std::size_t i = 0; i < rectLists; ++i) {
        Append(commands, 0x69, {0x204, RectListModes[i][0], RectListModes[i][1]});
        Append(commands, 0x69, {0x208, RectListModes[i][2]});
        Append(commands, 0x2d, {3, 2});
    }
    return commands;
}

void Pass(std::vector<std::uint32_t>& commands) {
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "the draw submission failed");
    AgcDriverWaitIdle_nid_postfix();
}

std::jthread HoldDrawCommitsUntilBuiltAhead() {
    static std::latch released(1);
    AgcDriver::DriverDetail::DrawPipeline::Queue0().Enqueue([] { released.wait(); }, {});
    return std::jthread([] {
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < limit && AgcDriver::VulkanDevice::GraphicsLibraryVisitCounts().builtAhead < Groups + rectLists) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        AgcDriver::DriverDetail::AwaitLibraryPrebuilds();
        released.count_down();
    });
}

void NoGraphicsPipelineBuiltUnderTheGpuMutex(bool inlineDraws) {
    Registered(VertexHeader, VertexCode.data(), sizeof(VertexCode), 2);
    Registered(LoadingVertexHeader, LoadingVertexCode.data(), sizeof(LoadingVertexCode), 2);
    Registered(PixelHeader, PixelCode.data(), sizeof(PixelCode), 1);
    for (std::size_t i = 0; i < Sources.size(); ++i) Sources[i] = {static_cast<float>(i + 1) / static_cast<float>(SourceDraws + 1), 0.0f, 0.0f, 1.0f};
    auto commands = EveryDraw();
    Pass(commands);
    const auto recorded = AgcDriver::Graphics::TakeVkDrawCounts();
    Require(recorded.direct + recorded.indexed + recorded.indirect + recorded.mesh >= Draws + rectLists, "the submitted fixture draws did not reach Vulkan");
    const auto locked = AgcDriver::Graphics::GraphicsPipelineLibraryLockedTotals();
    Require(locked[1] == 0 && locked[2] == 0, "a first-visit draw built its pre-rasterization (" + std::to_string(locked[1]) + ") or fragment (" + std::to_string(locked[2]) + ") shader pipeline library while the GPU mutex was held; the draw path must prebuild them before taking GuestMemory::GpuMutex()");
    if (inlineDraws) Require(locked[0] == 0 && locked[3] == 0 && locked[4] == 0, "a first-visit inline draw built its vertex input (" + std::to_string(locked[0]) + ") or fragment output (" + std::to_string(locked[3]) + ") pipeline library or linked its pipeline (" + std::to_string(locked[4]) + ") while the GPU mutex was held");
}

void LibrariesQueuedAhead(bool ahead) {
    AgcDriver::DriverDetail::AwaitLibraryPrebuilds();
    const auto visits = AgcDriver::VulkanDevice::GraphicsLibraryVisitCounts();
    const auto counted = std::to_string(visits.queued) + " first visits queued from the worker, " + std::to_string(visits.builtAhead) + " built ahead and " + std::to_string(visits.takenOver) + " taken over by the draw-commit thread";
    if (ahead) Require(visits.queued == Groups + rectLists && visits.builtAhead == Groups + rectLists, "pipelined first-visit draws of " + std::to_string(Groups + rectLists) + " shader groups, held from the draw-commit thread: " + counted + "; the worker must queue each first visit, and each queued one must be built ahead");
    else Require(visits.queued == 0, "APS5_NO_LIBRARIES_AHEAD=1: " + counted + "; the worker must queue none");
    std::cout << counted << '\n';
}

}

int main(int argc, char** argv) {
    try {
        const bool ahead = argc > 1 && std::string(argv[1]) == "--ahead";
        const bool notAhead = argc > 1 && std::string(argv[1]) == "--not-ahead";
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            if (device->Target().tessellation) rectLists = RectListModes.size() - (device->graphicsContext().depthClipControl ? 0u : 1u);
            if ((ahead || notAhead) && !device->GraphicsPipelineLibraries()) {
                std::cout << "skipped, the device builds no graphics pipeline libraries\n";
                return VulkanTestSkipped;
            }
        }
        const auto held = ahead ? HoldDrawCommitsUntilBuiltAhead() : std::jthread{};
        NoGraphicsPipelineBuiltUnderTheGpuMutex(argc > 1 && std::string_view(argv[1]) == "inline");
        if (ahead || notAhead) LibrariesQueuedAhead(ahead);
        AgcDriverShutdown_nid_postfix();
        std::cout << "graphics pipeline lock checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
