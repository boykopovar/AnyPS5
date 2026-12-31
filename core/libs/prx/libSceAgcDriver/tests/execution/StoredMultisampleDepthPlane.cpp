#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTextureLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "Recompiler.hpp"
#include "DepthFastClearHarness.hpp"
#include "VulkanTestDevice.hpp"
#include "../WatchedBlock.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <iostream>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using namespace AgcDriver::Graphics;
using DepthFastClearHarness::DrawOptions;

constexpr VkExtent2D Extent{128, 184};
constexpr std::uint32_t Threads = 64;
constexpr std::uint32_t DepthTileMode = 24;
constexpr std::uint32_t Uint32 = 20;
constexpr std::uint32_t Uint32x4 = 75;
constexpr std::size_t Tile = 65536;
constexpr std::size_t Pixels = std::size_t{Extent.width} * Extent.height;
constexpr std::size_t DepthTiles = 12, StencilTiles = 4, ColorTiles = 12, Colors = 10;
constexpr std::size_t DepthAt = 0, StencilAt = DepthTiles * Tile, HtileAt = StencilAt + StencilTiles * Tile, ColorsAt = HtileAt + Tile;
constexpr std::size_t ArenaBytes = ColorsAt + Colors * ColorTiles * Tile;
constexpr std::uint8_t DrawnStencil = 0x21;
constexpr float DrawnDepth = 0.75f;

alignas(256) std::array<std::uint32_t, Threads * 4> input{};

alignas(256) constexpr std::array<std::uint32_t, 10> StoreCode{0x34020084, 0xe0381000, 0x80001401, 0xbf8c3f70, 0x7e300317, 0x7e320317, 0x7e340317, 0xf0201f10, 0x00011714, 0xbf810000};

std::pair<std::uint32_t, std::uint32_t> StoredPixel(std::uint32_t thread) {
    if (thread < Threads / 2u) return {thread % 8u, thread / 8u};
    return {Extent.width - 8u + thread % 8u, Extent.height - 8u + (thread - Threads / 2u) / 8u};
}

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
    Scene(AgcDriver::VulkanDevice& device, std::uint32_t samples) : device(device), samples(samples), context(AgcDriver::VulkanDeviceTestAccess::ContextOf(device)), shaders(DepthFastClearHarness::Compile(device)) {
        Require(arena.Usable(), "the guest memory of the test is not write-watched");
        std::ranges::fill(arena.Bytes(0, ArenaBytes), std::uint8_t{0});
        const std::uint32_t cleared = 0xfffffff0u;
        const auto htile = arena.Bytes(HtileAt, Tile);
        for (std::size_t offset = 0; offset < htile.size(); offset += sizeof(cleared)) std::memcpy(htile.data() + offset, &cleared, sizeof(cleared));
        Require(DepthBytes() <= DepthTiles * Tile && StencilBytes() <= StencilTiles * Tile, "the planes of the test target do not fit their slots");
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

    std::size_t DepthBytes() const { return static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(Extent, 4u, samples)); }
    std::size_t StencilBytes() const { return static_cast<std::size_t>(MultisampledDepthBytes_nid_no_patch(Extent, 1u, samples)); }

    std::vector<bool> Passed(DrawOptions options, float depth) {
        const DepthFastClearHarness::Surface surface{arena.At(DepthAt), arena.At(StencilAt), arena.At(HtileAt), false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, DepthTileMode};
        options.minDepth = options.maxDepth = depth;
        auto state = DepthFastClearHarness::TargetState(surface, options, Extent, {});
        state.depth->samples = samples;
        state.depth->htileDepthOnly = true;
        state.samples = samples;
        auto& color = state.color;
        color.address = color.surfaceAddress = arena.At(ColorsAt + ColorTiles * Tile * draws++);
        color.surfaceExtent = Extent;
        color.elementBytes = 4;
        color.samples = samples;
        color.tileMode = ColorTileMode::RenderTarget;
        color.bytes = ColorTargetLayout(Extent.width, Extent.height, color.tileMode, color.elementBytes).Bytes();
        Require(draws <= Colors && MultisampledColorBytes(color) <= ColorTiles * Tile, "the test draws need another color target than their slots hold");
        state.colors = {color};
        device.Draw(state, DepthFastClearHarness::DrawTriangles(), DepthFastClearHarness::Stages(device, shaders));
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        const auto held = ReadMultisampleTargetSamples_nid_no_patch(context, color);
        Require(held.size() == Pixels * samples * 4u, "the color samples of the test target have another size");
        std::vector<bool> passed(Pixels * samples);
        for (std::size_t sample = 0; sample < passed.size(); ++sample) passed[sample] = std::to_integer<std::uint8_t>(held[sample * 4u]) == 0xffu;
        return passed;
    }

    void DrawPlanes() {
        const DrawOptions options{.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .stencilTest = true, .stencil = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, DrawnStencil}};
        ExpectAll(Passed(options, DrawnDepth), "the draw that writes both planes did not cover them");
    }

    std::vector<bool> StencilEquals(std::uint8_t value) {
        return Passed({.depthTest = false, .stencilTest = true, .stencil = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL, 0xffu, 0xffu, value}}, 0.0f);
    }

    std::vector<bool> DepthEquals(float value) { return Passed({.depthTest = true, .depthCompare = VK_COMPARE_OP_EQUAL}, value); }

    static void ExpectAll(const std::vector<bool>& passed, const std::string& what) {
        Require(std::ranges::all_of(passed, [](bool sample) { return sample; }), what);
    }

    template <typename Value>
    std::vector<bool> Holding(std::size_t offset, Value value) const {
        const MultisampleTextureLayout layout(TextureTileMode::kZ64KBX, sizeof(Value), samples, Extent.width, Extent.height, 1u);
        std::vector<std::byte> tiled(static_cast<std::size_t>(layout.Bytes())), linear(static_cast<std::size_t>(layout.LinearBytes()));
        {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            AgcDriver::GuestMemory::Read(arena.At(offset), tiled);
        }
        layout.Detile(tiled, linear);
        const auto holds = [&](std::span<const std::byte> bytes, std::size_t index) { return std::memcmp(bytes.data() + index * sizeof(value), &value, sizeof(value)) == 0; };
        std::size_t stored = 0;
        for (std::size_t index = 0; index < tiled.size() / sizeof(value); ++index) stored += holds(tiled, index) ? 1u : 0u;
        Require(stored == std::size_t{Threads} * samples, "guest memory holds the stored value " + std::to_string(stored) + " times");
        std::vector<bool> held(Pixels * samples);
        for (std::size_t sample = 0; sample < held.size(); ++sample) held[sample] = holds(linear, sample);
        return held;
    }

    void Expect(const std::vector<bool>& passed, const std::vector<bool>& held, bool stored, const std::string& what) const {
        for (std::size_t sample = 0; sample < passed.size(); ++sample) {
            if (passed[sample] == (held[sample] == stored)) continue;
            const auto pixel = sample / samples;
            char text[256];
            std::snprintf(text, sizeof(text), "%s: sample %zu of pixel %zu,%zu %s", what.c_str(), sample % samples, pixel % Extent.width, pixel / Extent.width, passed[sample] ? "passed" : "failed");
            Require(false, text);
        }
    }

    void StoreTexels(std::size_t offset, std::uint32_t format, std::uint32_t value) {
        for (std::uint32_t thread = 0; thread < Threads; ++thread) {
            const auto [x, y] = StoredPixel(thread);
            const std::array<std::uint32_t, 4> words{x, y, 0u, value};
            std::ranges::copy(words, input.begin() + thread * 4u);
        }
        const auto buffer = reinterpret_cast<std::uintptr_t>(input.data());
        const auto address = arena.At(offset);
        const std::vector<std::uint32_t> userData{
            static_cast<std::uint32_t>(buffer), static_cast<std::uint32_t>((buffer >> 32u) & 0xffffu), static_cast<std::uint32_t>(sizeof(input)), 0x31016facu,
            static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((Extent.width - 1u) & 3u) << 30u), ((Extent.width - 1u) >> 2u) | ((Extent.height - 1u) << 14u), 0xfacu | (DepthTileMode << 20u) | (9u << 28u),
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
        const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> plane{{{address, address + (format == Uint32 ? StencilBytes() : DepthBytes())}}};
        Require(StorageTexture::AnyPendingOverlaps(plane), "the dispatch left no pending results over the plane it stored into, so nothing is tested");
    }

    void Publish() {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        RequireNoResidentDepthRead_nid_no_patch(arena.At(StencilAt), StencilBytes());
        Require(Owned(), "reading the stencil plane released the surface that drew it");
    }

    void Cover(VkExtent2D view = Extent, std::uint32_t paddedBlocks = 0, std::size_t offset = StencilAt) {
        const auto block = ThinBlockLayout(TextureTileMode::kZ64KBX, samples);
        const std::array<WrittenStorageExtent, 1> extents{{{arena.At(offset), view.width, view.height, samples, block, (Extent.width + block[1] - 1u) / block[1] + paddedBlocks}}};
        RetireCoveredDepthSurfaces(device.Device(), {}, extents);
    }

    bool Owned() const { return ResidentDepthGuardOverlaps_nid_no_patch(arena.At(StencilAt), StencilBytes()); }

private:
    Arena arena;
    AgcDriver::VulkanDevice& device;
    std::uint32_t samples;
    Context context;
    DepthFastClearHarness::Shaders shaders;
    std::size_t draws = 0;
};

void StoredStencilPlane(AgcDriver::VulkanDevice& device) {
    for (const bool published : {true, false}) {
        Scene scene(device, 4u);
        const std::string name = published ? " after a read of the plane" : "";
        for (const std::uint8_t stored : {0x80, 0x42}) {
            scene.DrawPlanes();
            if (published) scene.Publish();
            scene.StoreTexels(StencilAt, Uint32, stored * 0x01010101u);
            const auto changed = scene.StencilEquals(stored);
            const auto kept = scene.StencilEquals(DrawnStencil);
            const auto held = scene.Holding(StencilAt, stored);
            scene.Expect(changed, held, true, "the stencil test for the stored value" + name);
            scene.Expect(kept, held, false, "the stencil test for the drawn value" + name);
            Scene::ExpectAll(scene.DepthEquals(DrawnDepth), "storing the stencil plane changed the depth samples" + name);
        }
    }
}

void StoredDepthPlane(AgcDriver::VulkanDevice& device) {
    for (const bool published : {true, false}) {
        Scene scene(device, 4u);
        const std::string name = published ? " after a read of the stencil plane" : "";
        for (const float stored : {0.25f, 0.5f}) {
            scene.DrawPlanes();
            if (published) scene.Publish();
            scene.StoreTexels(DepthAt, Uint32x4, std::bit_cast<std::uint32_t>(stored));
            const auto changed = scene.DepthEquals(stored);
            const auto kept = scene.DepthEquals(DrawnDepth);
            const auto held = scene.Holding(DepthAt, stored);
            scene.Expect(changed, held, true, "the depth test for the stored value" + name);
            scene.Expect(kept, held, false, "the depth test for the drawn value" + name);
            Scene::ExpectAll(scene.StencilEquals(DrawnStencil), "storing the depth plane changed the stencil samples" + name);
        }
    }
}

void MissedParts(AgcDriver::VulkanDevice& device) {
    Scene scene(device, 4u);
    scene.DrawPlanes();
    scene.Publish();
    scene.Cover({Extent.width, Extent.height - 4u});
    Require(scene.Owned(), "a stored view without the last rows of the stencil plane released its depth surface");
    scene.Cover({Extent.width - 4u, Extent.height});
    Require(scene.Owned(), "a stored view without the last columns of the stencil plane released its depth surface");
    scene.Cover(Extent, 1u);
    Require(scene.Owned(), "a stored view with another pitch than the stencil plane released its depth surface");
    scene.Cover(Extent, 0u, StencilAt + Tile);
    Require(scene.Owned(), "a stored view at another address than the stencil plane released its depth surface");
    scene.Cover();
    Require(!scene.Owned(), "a stored view of the whole stencil plane kept its depth surface");
}

void UnpublishedSamples(AgcDriver::VulkanDevice& device) {
    Scene scene(device, 4u);
    scene.DrawPlanes();
    scene.Cover();
    Scene::ExpectAll(scene.StencilEquals(DrawnStencil), "a stored view released a depth surface whose samples guest memory does not hold");
}

bool SamplesDepth(const Context& context, std::uint32_t samples) {
    if (context.imageFormatProperties == nullptr) return false;
    const auto supports = [&](VkImageUsageFlags transfer) {
        VkImageFormatProperties properties{};
        const VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | transfer;
        return context.imageFormatProperties(context.physical, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage, 0u, &properties) == VK_SUCCESS && (properties.sampleCounts & samples) != 0u;
    };
    return supports(VK_IMAGE_USAGE_TRANSFER_DST_BIT) || supports(VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
}

void OtherSampleCounts(AgcDriver::VulkanDevice& device) {
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const auto& limits = context.limits;
    const auto supported = limits.framebufferColorSampleCounts & limits.framebufferDepthSampleCounts & limits.framebufferStencilSampleCounts & limits.sampledImageColorSampleCounts;
    for (const std::uint32_t samples : {2u, 8u}) {
        if ((supported & samples) == 0u || !SamplesDepth(context, samples)) {
            std::printf("%u samples are not tested, the device does not render color, depth and stencil at that count or does not sample them\n", samples);
            continue;
        }
        Scene scene(device, samples);
        scene.DrawPlanes();
        scene.Publish();
        scene.Cover();
        Require(scene.Owned(), "a stored view whose blocks have another shape than those of a stencil plane with " + std::to_string(samples) + " samples released its depth surface");
    }
}

bool ImportsUnevenStencil(const Context& context) {
    if (!context.sampleRateShading || !context.storageImageMultisample || !context.storageImageWriteWithoutFormat || context.detiler == nullptr || context.imageFormatProperties == nullptr) return false;
    VkImageFormatProperties properties{};
    constexpr VkImageUsageFlags usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    return context.imageFormatProperties(context.physical, VK_FORMAT_R8_UINT, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage, 0u, &properties) == VK_SUCCESS && (properties.sampleCounts & VK_SAMPLE_COUNT_4_BIT) != 0u;
}

constexpr std::array<std::pair<const char*, void (*)(AgcDriver::VulkanDevice&)>, 5> Cases{{
    {"stencil plane stored through an image", StoredStencilPlane},
    {"depth plane stored through an image", StoredDepthPlane},
    {"stored views that miss a part of a plane", MissedParts},
    {"stored view over unpublished samples", UnpublishedSamples},
    {"stored view over planes with other sample counts", OtherSampleCounts},
}};

}

int main() {
    unsigned failed = 0;
    unsigned notTested = 0;
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        if ((context.limits.framebufferColorSampleCounts & context.limits.framebufferDepthSampleCounts & context.limits.framebufferStencilSampleCounts & VK_SAMPLE_COUNT_4_BIT) == 0) {
            std::puts("skipped, the device does not render color, depth and stencil at 4 samples");
            return VulkanTestSkipped;
        }
        if (!SamplesDepth(context, 4u)) {
            std::puts("skipped, the device does not sample depth and stencil at 4 samples");
            return VulkanTestSkipped;
        }
        if (!ImportsUnevenStencil(context)) {
            std::puts("skipped, the device does not import an uneven multisampled stencil plane");
            return VulkanTestSkipped;
        }
        Require(AgcDriver::GuestMemory::WriteWatched(), "the guest arena is not write-watched");
        for (const auto& [name, run] : Cases) {
            if (device->DriverId() == VK_DRIVER_ID_MESA_LLVMPIPE && (run == StoredStencilPlane || run == StoredDepthPlane)) {
                std::printf("%s: not tested, unproven on CPU Vulkan (llvmpipe): the next draw reads zeros from the plane the image stored\n", name);
                ++notTested;
                continue;
            }
            try {
                run(*device);
            } catch (const std::exception& error) {
                std::fprintf(stderr, "%s failed: %s\n", name, error.what());
                ++failed;
            }
        }
        std::printf("stored planes of multisampled depth surfaces: %zu of %zu cases passed, %u not tested\n", Cases.size() - failed - notTested, Cases.size(), notTested);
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
