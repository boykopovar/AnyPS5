#include "prx/libkernel/include/Api.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libSceAgcDriver/tests/GuestMemoryLifetimeSupport.hpp"
#include "DepthFastClearHarness.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

using AgcDriver::Graphics::DrawPassCounts;
using DepthFastClearHarness::Compile;
using DepthFastClearHarness::Height;
using DepthFastClearHarness::Shaders;
using DepthFastClearHarness::Triangles;
using DepthFastClearHarness::Width;
using ShaderRecompiler::ShaderStage;

using Vertices = std::array<std::array<float, 4>, 3>;

using Target = std::array<std::byte, Width * Height * 4>;
using Words = std::array<std::uint32_t, 64>;

constexpr std::size_t GuestBytes = 0x30000;
constexpr std::size_t BlockOffset = 0x10000;
constexpr std::size_t LaterOffset = 0x20000;

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::byte*>(VirtualAlloc(nullptr, GuestBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::byte*>(std::aligned_alloc(0x10000, GuestBytes));
#endif
        if (block == nullptr) throw std::runtime_error("pass deferred fill: cannot allocate the guest block");
        std::memset(block, 0, GuestBytes);
        GuestAllocations::Mutation().Add(block, GuestBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(block, 0, MEM_RELEASE);
#else
        std::free(block);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    template<typename T>
    T& At(std::size_t offset) { return *reinterpret_cast<T*>(block + offset); }

private:
    std::byte* block = nullptr;
};

GuestBlock* Mapped = nullptr;

GuestBlock& Guest() {
    if (Mapped == nullptr) throw std::runtime_error("pass deferred fill: the guest block is not mapped");
    return *Mapped;
}

Target& Pixels() {
    return Guest().At<Target>(0);
}

Words& Block() {
    return Guest().At<Words>(BlockOffset);
}

Vertices& Later() {
    return Guest().At<Vertices>(LaterOffset);
}

constexpr std::size_t DirectBytes = 0x10000;

class DirectViews {
public:
    DirectViews() {
        if (sceKernelAllocateDirectMemory(0, 0x7fffffffffll, DirectBytes, DirectBytes, 0, &physical) != 0) throw std::runtime_error("pass deferred fill: cannot allocate direct memory");
        if (sceKernelMapDirectMemory(&first, DirectBytes, 0x33, 0, physical, DirectBytes) != 0 || sceKernelMapDirectMemory(&second, DirectBytes, 0x33, 0, physical, DirectBytes) != 0 || first == second) {
            sceKernelReleaseDirectMemory(physical, DirectBytes);
            throw std::runtime_error("pass deferred fill: cannot map the direct memory twice");
        }
    }

    ~DirectViews() {
        sceKernelReleaseDirectMemory(physical, DirectBytes);
    }

    DirectViews(const DirectViews&) = delete;
    DirectViews& operator=(const DirectViews&) = delete;

    Vertices& First() { return *static_cast<Vertices*>(first); }
    Vertices& Second() { return *static_cast<Vertices*>(second); }

private:
    std::int64_t physical = 0;
    void* first = nullptr;
    void* second = nullptr;
};
alignas(256) Vertices Cover{};
alignas(256) Vertices Empty{};

constexpr std::array<std::uint32_t, 4> Filled{7u, 7u, 7u, 7u};
constexpr std::array<std::uint32_t, 4> Zero{};

void Expect(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("pass deferred fill: " + what);
}

void Load(Vertices& vertices) {
    std::copy(Triangles().begin(), Triangles().end(), vertices.begin());
}

void Draw(AgcDriver::VulkanDevice& device, const Shaders& compiled) {
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &compiled.vertex, 0},
        {ShaderStage::Fragment, &compiled.pixel, PixelPushOffset(compiled.vertexPush, device.Target())}
    }};
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 32u, 32u, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels().data()), {Width, Height}, VK_FORMAT_R8G8B8A8_UNORM, Pixels().size(), 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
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
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Triangles().size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
}

void Fill(AgcDriver::VulkanDevice& device, void* data, std::size_t bytes, const std::array<std::uint32_t, 4>& pattern, const std::string& what) {
    Expect(device.FillBuffer(reinterpret_cast<std::uintptr_t>(data), bytes, pattern), what + " was not recorded on the GPU");
}

void Settle(AgcDriver::VulkanDevice& device) {
    AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(Pixels().data()), Pixels().size(), nullptr, "test read-back");
    device.WaitIdle();
}

std::vector<std::byte> Read() {
    std::vector<std::byte> pixels(Pixels().size());
    AgcDriver::GuestMemory::Read(reinterpret_cast<std::uintptr_t>(Pixels().data()), std::span(pixels), 1);
    return pixels;
}

std::size_t Lit(const std::vector<std::byte>& pixels) {
    std::size_t lit = 0;
    for (std::size_t pixel = 0; pixel < pixels.size() / 4u; ++pixel) {
        if (std::to_integer<std::uint8_t>(pixels[pixel * 4u]) == 255u) ++lit;
    }
    return lit;
}

using Breaks = std::array<std::uint64_t, AgcDriver::Graphics::PassBreakCount>;

void ExpectClosedBy(const Breaks& before, bool byDraw, const std::string& what) {
    const auto after = AgcDriver::Graphics::DrawPassBreaks();
    std::uint64_t total = 0;
    std::uint64_t fill = 0;
    std::uint64_t hazard = 0;
    for (std::size_t reason = 0; reason < after.size(); ++reason) {
        const auto count = after[reason] - before[reason];
        total += count;
        if (reason == static_cast<std::size_t>(AgcDriver::Graphics::PassBreak::Fill)) fill += count;
        if (reason >= static_cast<std::size_t>(AgcDriver::Graphics::PassBreak::ReadAfterWrite)) hazard += count;
    }
    Expect(total == 1u && (byDraw ? hazard : fill) == 1u, what + (byDraw ? ": the pass was not still open for the draw to end it" : ": the fill did not end the open pass"));
}

DrawPassCounts Passes() {
    return AgcDriver::Graphics::DrawPassTotals()[0];
}

void ExpectPasses(const DrawPassCounts& before, std::uint64_t begun, std::uint64_t continued, const std::string& what) {
    const auto after = Passes();
    Expect(after.passesBegun - before.passesBegun == begun && after.passesContinued - before.passesContinued == continued, what + ": " + std::to_string(after.passesBegun - before.passesBegun) + " passes begun and " + std::to_string(after.passesContinued - before.passesContinued) + " continued, not " + std::to_string(begun) + " and " + std::to_string(continued));
}

}

int main() {
    try {
#ifdef _WIN32
        _putenv_s("APS5_PROFILE_DRAW", "1");
        _putenv_s("APS5_PROFILE_GPU", "");
        _putenv_s("APS5_PROFILE_GPU_EVERY", "");
        _putenv_s("APS5_NO_DRAW_INPUTS_IN_PLACE", "");
        _putenv_s("APS5_DRAW_INPUTS_IN_PLACE_BELOW", "");
#else
        setenv("APS5_PROFILE_DRAW", "1", 1);
        unsetenv("APS5_PROFILE_GPU");
        unsetenv("APS5_PROFILE_GPU_EVERY");
        unsetenv("APS5_NO_DRAW_INPUTS_IN_PLACE");
        unsetenv("APS5_DRAW_INPUTS_IN_PLACE_BELOW");
#endif
        const bool deferring = std::getenv("APS5_PASS_DEFER_FILLS") != nullptr && std::getenv("APS5_BARRIER_VALIDATE") == nullptr;
        GuestBlock guest;
        Mapped = &guest;
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!GuestMemoryLifetimeHasHostImports(device->Device())) return VulkanTestSkipped;
        DirectViews direct;
        Load(Cover);
        Load(Later());
        Load(direct.Second());
        const auto cover = Compile(*device, Cover.data());
        const auto empty = Compile(*device, Empty.data());
        const auto later = Compile(*device, Later().data());
        const auto aliased = Compile(*device, direct.Second().data());
        device->WaitIdle();
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());

        Draw(*device, cover);
        Settle(*device);
        const auto reference = Read();
        Expect(Lit(reference) == static_cast<std::size_t>(Width) * Height, "the reference draw did not cover its target");

        std::fill(Block().begin(), Block().end(), 0u);
        Fill(*device, Block().data(), sizeof(Block()), Zero, "the fill that imports the block");
        Settle(*device);
        Draw(*device, cover);
        auto before = Passes();
        Fill(*device, Block().data(), sizeof(Block()), Filled, "a fill of memory the open pass does not touch");
        Draw(*device, cover);
        ExpectPasses(before, deferring ? 0u : 1u, deferring ? 1u : 0u, "a draw after a fill of memory the open pass does not touch");
        Settle(*device);
        Expect(Read() == reference, "the pixels of two draws around a fill differ from the pixels of one draw");
        Expect(std::all_of(Block().begin(), Block().end(), [](std::uint32_t word) { return word == Filled[0]; }), "the fill did not reach its memory");

        Fill(*device, Later().data(), sizeof(Later()), Zero, "the fill that imports the later vertices");
        Settle(*device);
        Load(Later());
        std::fill(Pixels().begin(), Pixels().end(), std::byte{0});
        Draw(*device, empty);
        before = Passes();
        auto breaks = AgcDriver::Graphics::DrawPassBreaks();
        Fill(*device, Later().data(), sizeof(Later()), Zero, "a fill of the vertices a later draw reads");
        Draw(*device, later);
        ExpectPasses(before, 1u, 0u, "a draw reading the memory a fill wrote after the pass began");
        ExpectClosedBy(breaks, deferring, deferring ? "a deferred fill of the vertices a later draw reads" : "a fill recorded at once of the vertices a later draw reads");
        Settle(*device);
        Expect(Lit(Read()) == 0u, "a draw read its vertices from before the fill recorded ahead of it");

        Fill(*device, direct.First().data(), sizeof(Vertices), Zero, "the fill that imports the first direct view");
        Fill(*device, direct.Second().data(), sizeof(Vertices), Zero, "the fill that imports the second direct view");
        Settle(*device);
        Load(direct.Second());
        std::fill(Pixels().begin(), Pixels().end(), std::byte{0});
        Draw(*device, empty);
        before = Passes();
        breaks = AgcDriver::Graphics::DrawPassBreaks();
        Fill(*device, direct.First().data(), sizeof(Vertices), Zero, "a fill through one direct view of the vertices a later draw reads through another");
        Draw(*device, aliased);
        ExpectPasses(before, 1u, 0u, "a draw reading through another view the direct memory a fill wrote after the pass began");
        ExpectClosedBy(breaks, false, "a fill through one direct view of the vertices a later draw reads through another");
        Settle(*device);

        Draw(*device, cover);
        before = Passes();
        Fill(*device, Pixels().data(), Pixels().size(), Zero, "a fill of the open pass's target");
        Draw(*device, cover);
        ExpectPasses(before, 1u, 0u, "a draw after a fill of the open pass's target");
        Settle(*device);
        Expect(Read() == reference, "a draw after a fill of its target did not cover the target");

        std::printf("pass deferred fill tests passed (%s)\n", deferring ? "deferred" : "not deferred");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
