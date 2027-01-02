#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "Recompiler.hpp"
#include "DepthFastClearHarness.hpp"
#include "VulkanTestDevice.hpp"
#include "../WatchedBlock.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

namespace DriverDetail {

struct DriverTestAccess {
    static void StoreBufferFill(VulkanDevice& device, std::uint64_t base, std::size_t bytes, std::uint32_t pattern) {
        const std::shared_ptr<VulkanDevice> borrowed(&device, [](VulkanDevice*) {});
        Driver::Get().storeBufferFill(0, base, bytes, {pattern, pattern, pattern, pattern}, borrowed, false, true);
    }

    static void StoreNotedFill(VulkanDevice& device, std::uint64_t base, std::size_t bytes, std::uint32_t pattern) {
        const std::shared_ptr<VulkanDevice> borrowed(&device, [](VulkanDevice*) {});
        Graphics::NoteDepthMetadataFill(base, bytes, pattern);
        Graphics::NoteColorMetadataFill(base, bytes, pattern);
        Driver::Get().storeBufferFill(0, base, bytes, {pattern, pattern, pattern, pattern}, borrowed, false, false);
    }
};

}

}

namespace {

using namespace AgcDriver::Graphics;
using DepthFastClearHarness::DrawOptions;

constexpr std::uint32_t Side = 128;
constexpr std::uint32_t Samples = 4;
constexpr std::uint32_t Threads = 64;
constexpr std::uint32_t DepthSwizzle = 24;
constexpr std::uint32_t StorageTileMode = 27;
constexpr std::size_t Tile = 65536;
constexpr std::size_t PlaneSamples = std::size_t{Side} * Side * Samples;
constexpr std::size_t ArenaBytes = 40u * Tile;
constexpr std::size_t DepthAt = 0, StencilAt = 4u * Tile, HtileAt = 5u * Tile, BesideAt = 6u * Tile, ColorsAt = 8u * Tile;
constexpr std::uint8_t Stored = 0x80;
constexpr std::uint8_t Drawn = 0x21;
constexpr std::uint8_t Filled = 0x07;

alignas(256) std::array<std::uint32_t, Threads * 4> input{};

alignas(256) constexpr std::array<std::uint32_t, 7> StoreCode{0x34020084, 0xe0381000, 0x80001401, 0xbf8c3f70, 0xf0201110, 0x00011714, 0xbf810000};

class Arena {
public:
    Arena() : data(AllocateWatched(ArenaBytes, Tile)) {
        if (data == nullptr) return;
        GuestAllocations::Mutation mutation;
        mutation.Add(data, ArenaBytes, true, true, true);
    }

    ~Arena() {
        if (data == nullptr) return;
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(data);
        }
        ReleaseWatched(data, ArenaBytes);
    }

    Arena(const Arena&) = delete;
    Arena& operator=(const Arena&) = delete;

    bool Usable() const { return data != nullptr; }
    std::uint64_t At(std::size_t offset) const { return reinterpret_cast<std::uintptr_t>(data) + offset; }
    std::span<std::uint8_t> Bytes(std::size_t offset, std::size_t bytes) const { return {static_cast<std::uint8_t*>(data) + offset, bytes}; }

private:
    void* data;
};

class Scene {
public:
    explicit Scene(AgcDriver::VulkanDevice& device) : device(device), context(AgcDriver::VulkanDeviceTestAccess::ContextOf(device)), shaders(DepthFastClearHarness::Compile(device)) {
        Require(arena.Usable(), "the guest memory of the test is not write-watched");
        std::ranges::fill(arena.Bytes(0, ArenaBytes), std::uint8_t{0});
        std::ranges::fill(arena.Bytes(StencilAt, Tile), std::uint8_t{0x5a});
        const std::uint32_t cleared = 0xfffffff0u;
        const auto htile = arena.Bytes(HtileAt, Tile);
        for (std::size_t offset = 0; offset < htile.size(); offset += sizeof(cleared)) std::memcpy(htile.data() + offset, &cleared, sizeof(cleared));
        Require(MultisampledDepthBytes_nid_no_patch({Side, Side}, 4u, Samples) == 4u * Tile && MultisampledDepthBytes_nid_no_patch({Side, Side}, 1u, Samples) == Tile, "the planes of the test target do not fill their slots");
    }

    ~Scene() {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        device.SubmitRecorded(true);
        device.WaitIdle();
        ClearMultisampleTargets(device.Device());
        ClearCachedTextures(device.Device());
        ClearDepthSurfaces(device.Device());
    }

    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    std::uint64_t At(std::size_t offset) const { return arena.At(offset); }
    std::span<std::uint8_t> Bytes(std::size_t offset, std::size_t bytes) const { return arena.Bytes(offset, bytes); }

    std::size_t Draw(VkCompareOp compare, VkStencilOp pass, std::uint8_t reference) {
        const VkExtent2D extent{Side, Side};
        const DepthFastClearHarness::Surface surface{At(DepthAt), At(StencilAt), At(HtileAt), false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0x5a, DepthSwizzle};
        const DrawOptions options{.depthTest = false, .stencilTest = true, .stencil = {VK_STENCIL_OP_KEEP, pass, VK_STENCIL_OP_KEEP, compare, 0xffu, 0xffu, reference}};
        auto state = DepthFastClearHarness::TargetState(surface, options, extent, {});
        state.depth->samples = Samples;
        state.depth->htileDepthOnly = true;
        state.samples = Samples;
        auto& color = state.color;
        color.address = color.surfaceAddress = At(ColorsAt + 4u * Tile * draws++);
        color.surfaceExtent = extent;
        color.elementBytes = 4;
        color.samples = Samples;
        color.tileMode = ColorTileMode::RenderTarget;
        color.bytes = ColorTargetLayout(Side, Side, color.tileMode, color.elementBytes).Bytes();
        state.colors = {color};
        device.Draw(state, DepthFastClearHarness::DrawTriangles(), DepthFastClearHarness::Stages(device, shaders));
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        const auto samples = ReadMultisampleTargetSamples_nid_no_patch(context, color);
        Require(samples.size() == PlaneSamples * 4u, "the color samples of the test target have another size");
        std::size_t covered = 0;
        for (std::size_t offset = 0; offset < samples.size(); offset += 4u) covered += std::to_integer<std::uint8_t>(samples[offset]) == 0xffu ? 1u : 0u;
        return covered;
    }

    void StoreTexels(std::size_t offset, std::uint32_t value) {
        for (std::uint32_t thread = 0; thread < Threads; ++thread) {
            const std::array<std::uint32_t, 4> words{thread % 8u, thread / 8u, 0u, value};
            std::ranges::copy(words, input.begin() + thread * 4u);
        }
        const auto buffer = reinterpret_cast<std::uintptr_t>(input.data());
        const auto address = At(offset);
        const std::vector<std::uint32_t> userData{
            static_cast<std::uint32_t>(buffer), static_cast<std::uint32_t>((buffer >> 32u) & 0xffffu), static_cast<std::uint32_t>(sizeof(input)), 0x31016facu,
            static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (20u << 20u) | (((Side - 1u) & 3u) << 30u), ((Side - 1u) >> 2u) | ((Side - 1u) << 14u), 0xfacu | (StorageTileMode << 20u) | (9u << 28u),
            0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
        };
        const std::span<const std::uint32_t> code(StoreCode);
        const auto program = reinterpret_cast<std::uintptr_t>(code.data());
        const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{program, std::as_bytes(code)}}};
        const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
        ShaderRecompiler::RecompileRequest request{
            {ShaderRecompiler::ShaderStage::Compute, program, code, 0, {}},
            {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
            device.Target(),
            {0, 0, 0, 128}
        };
        request.useCache = false;
        device.Dispatch(ShaderRecompiler::Recompile(request), 1, 1, 1, {}, program);
    }

    void Fill(std::size_t offset, std::size_t bytes, std::uint8_t value) { AgcDriver::DriverDetail::DriverTestAccess::StoreBufferFill(device, At(offset), bytes, value * 0x01010101u); }

    void FillNoted(std::size_t offset, std::size_t bytes, std::uint8_t value) { AgcDriver::DriverDetail::DriverTestAccess::StoreNotedFill(device, At(offset), bytes, value * 0x01010101u); }

    std::shared_ptr<StorageTexture> ImageAt(std::size_t offset) const { return StorageTexture::ClassifyFill(At(offset), Tile).image; }

    void Wait() { device.WaitIdle(); }

private:
    Arena arena;
    AgcDriver::VulkanDevice& device;
    Context context;
    DepthFastClearHarness::Shaders shaders;
    std::size_t draws = 0;
};

bool ImportsUnevenStencil(const Context& context) {
    if (!context.sampleRateShading || !context.storageImageMultisample || !context.storageImageWriteWithoutFormat || context.detiler == nullptr || context.imageFormatProperties == nullptr) return false;
    VkImageFormatProperties properties{};
    constexpr VkImageUsageFlags usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    return context.imageFormatProperties(context.physical, VK_FORMAT_R8_UINT, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage, 0u, &properties) == VK_SUCCESS && (properties.sampleCounts & VK_SAMPLE_COUNT_4_BIT) != 0u;
}

void FillStencilPlane(AgcDriver::VulkanDevice& device, void (Scene::*fill)(std::size_t, std::size_t, std::uint8_t)) {
    Scene scene(device);
    for (const auto value : {Filled, std::uint8_t{0}}) {
        scene.StoreTexels(StencilAt, Stored * 0x01010101u);
        Require(scene.Draw(VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, Stored) == Threads * sizeof(std::uint32_t), "the stencil test does not see exactly the bytes the dispatch stored into the plane");
        Require(scene.Draw(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, Drawn) == PlaneSamples, "the draw that writes the stencil plane did not cover it");
        Require(scene.ImageAt(StencilAt) != nullptr, "no storage image covers the stencil plane once a draw uses it, so nothing is tested");
        (scene.*fill)(StencilAt, Tile, value);
        Require(scene.Draw(VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, value) == PlaneSamples, "the stencil test does not see the value the plane was filled with");
        Require(scene.Draw(VK_COMPARE_OP_NOT_EQUAL, VK_STENCIL_OP_KEEP, value) == 0u, "samples of the filled stencil plane hold another value");
        scene.Wait();
        Require(std::ranges::all_of(scene.Bytes(StencilAt, Tile), [&](std::uint8_t byte) { return byte == value; }), "guest memory of the filled stencil plane holds another value");
    }
}

void FilledStencilPlane(AgcDriver::VulkanDevice& device) { FillStencilPlane(device, &Scene::Fill); }

void NotedFillOfStencilPlane(AgcDriver::VulkanDevice& device) { FillStencilPlane(device, &Scene::FillNoted); }

void FillBesideStencilPlane(AgcDriver::VulkanDevice& device) {
    Scene scene(device);
    Require(scene.Draw(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, Drawn) == PlaneSamples, "the draw that writes the stencil plane did not cover it");
    scene.StoreTexels(BesideAt, Stored * 0x01010101u);
    const auto image = scene.ImageAt(BesideAt);
    Require(image != nullptr && image->Dirty(), "the dispatch left no pending storage image beside the stencil plane, so nothing is tested");
    scene.Fill(BesideAt, Tile, Filled);
    scene.Wait();
    Require(image->Dirty() && std::ranges::all_of(scene.Bytes(BesideAt, Tile), [](std::uint8_t byte) { return byte == 0u; }), "a fill beside the stencil plane was stored instead of clearing the storage image it covers");
    StorageTexture::FlushPending(scene.At(BesideAt), Tile, nullptr, "test");
    scene.Wait();
    Require(std::ranges::all_of(scene.Bytes(BesideAt, Tile), [](std::uint8_t byte) { return byte == Filled; }), "the cleared storage image beside the stencil plane does not hold the fill");
    Require(scene.Draw(VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, Drawn) == PlaneSamples, "a fill beside the stencil plane changed its samples");
}

constexpr std::array<std::pair<const char*, void (*)(AgcDriver::VulkanDevice&)>, 3> Cases{{
    {"fill of a stencil plane under a storage image", FilledStencilPlane},
    {"fill of a stencil plane noted before it is stored", NotedFillOfStencilPlane},
    {"fill of a storage image beside a stencil plane", FillBesideStencilPlane},
}};

}

int main() {
    unsigned failed = 0;
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        if ((context.limits.framebufferColorSampleCounts & context.limits.framebufferDepthSampleCounts & context.limits.framebufferStencilSampleCounts & VK_SAMPLE_COUNT_4_BIT) == 0) {
            std::puts("skipped, the device does not render color, depth and stencil at 4 samples");
            return VulkanTestSkipped;
        }
        if (!ImportsUnevenStencil(context)) {
            std::puts("skipped, the device does not import an uneven multisampled stencil plane");
            return VulkanTestSkipped;
        }
        if (!AgcDriver::GuestMemory::WriteWatched()) {
            std::puts("skipped, guest memory is not write-watched");
            return VulkanTestSkipped;
        }
        if (context.driverId == VK_DRIVER_ID_MESA_LLVMPIPE) {
            std::puts("skipped, a fill of a watched stencil plane is unproven on CPU Vulkan (llvmpipe)");
            return VulkanTestSkipped;
        }
        for (const auto& [name, run] : Cases) {
            try {
                run(*device);
            } catch (const std::exception& error) {
                std::fprintf(stderr, "%s failed: %s\n", name, error.what());
                ++failed;
            }
        }
        std::printf("stencil plane fills over storage images: %zu of %zu cases passed\n", Cases.size() - failed, Cases.size());
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        failed = 1;
    }
    try {
        LibcRunShutdown_nid_postfix();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        failed = 1;
    }
    return failed == 0 ? 0 : 1;
}
