#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "DepthFastClearHarness.hpp"
#include "VulkanDeviceContext.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <iostream>
#include <memory>
#include <mutex>
#include <semaphore>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::DepthResultsQuery;
using AgcDriver::Graphics::DepthSurfaceAt;
using DepthFastClearHarness::Compile;
using DepthFastClearHarness::Draw;
using DepthFastClearHarness::DrawOptions;
using DepthFastClearHarness::Require;
using DepthFastClearHarness::Shaders;
using DepthFastClearHarness::Surface;

constexpr VkExtent2D PlaneExtent{384, 200};
constexpr VkExtent2D SmallExtent{128, 128};
constexpr VkExtent2D GcnExtent{512, 128};
constexpr VkExtent2D SmallGcnExtent{256, 128};
constexpr std::size_t Block = 65536;
constexpr std::size_t Units = 6;
constexpr std::size_t PlaneBytes = Units * Block;
constexpr std::size_t UnitTexels = Block / sizeof(float);
constexpr std::size_t PlaneTexels = static_cast<std::size_t>(PlaneExtent.width) * PlaneExtent.height;
constexpr std::size_t SmallTexels = static_cast<std::size_t>(SmallExtent.width) * SmallExtent.height;
constexpr std::size_t GcnTexels = static_cast<std::size_t>(GcnExtent.width) * GcnExtent.height;
constexpr std::size_t SmallGcnTexels = static_cast<std::size_t>(SmallGcnExtent.width) * SmallGcnExtent.height;
constexpr std::size_t Blocks = 64;
constexpr float Cleared = 1.0f;
constexpr float Untouched = 0.125f;
constexpr float Older = 0.5f;
constexpr float Newer = 0.25f;
constexpr std::uint32_t ExpandedHtile = 0xfffc000fu;
constexpr std::uint8_t StencilMark = 0x5au;

alignas(256) std::array<std::byte, PlaneTexels * 4u> Colors{};

std::byte* AllocateBlocks(std::size_t bytes) {
#ifdef _WIN32
    void* block = GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block);
    if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
    Require(block != nullptr, "cannot allocate the depth plane blocks");
#else
    void* raw = mmap(nullptr, bytes + Block, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(raw != MAP_FAILED, "cannot map the depth plane blocks");
    const auto begin = reinterpret_cast<std::uintptr_t>(raw);
    const auto aligned = (begin + Block - 1) & ~static_cast<std::uintptr_t>(Block - 1);
    if (aligned != begin) munmap(raw, aligned - begin);
    if (aligned + bytes != begin + bytes + Block) munmap(reinterpret_cast<void*>(aligned + bytes), begin + Block - aligned);
    void* block = reinterpret_cast<void*>(aligned);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
#endif
    GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    return static_cast<std::byte*>(block);
}

std::size_t Texels(std::size_t unit) {
    return unit < 3u ? UnitTexels : 128u * (PlaneExtent.height - 128u);
}

std::size_t GcnBytes(VkExtent2D extent) {
    return static_cast<std::size_t>(AgcDriver::Graphics::ComputeGcnMipLayout(AgcDriver::Graphics::TextureTileMode::kGcnDepth2D64, 22u, extent.width, extent.height, extent.width, false, 1u).front().tiledSize);
}

class QueuedRead {
public:
    explicit QueuedRead(std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges) {
        Queue().Enqueue([this] {
            running.release();
            finish.acquire();
        }, {});
        running.acquire();
        Queue().Enqueue([] {}, {}, 0, {}, std::move(ranges));
    }

    ~QueuedRead() {
        finish.release();
        while (Queue().Outstanding() != 0u) std::this_thread::yield();
    }

    QueuedRead(const QueuedRead&) = delete;
    QueuedRead& operator=(const QueuedRead&) = delete;

private:
    static AgcDriver::DriverDetail::DrawPipeline& Queue() {
        return AgcDriver::DriverDetail::DrawPipeline::Queue0();
    }

    std::binary_semaphore running{0};
    std::binary_semaphore finish{0};
};

class Planes {
public:
    Planes(AgcDriver::VulkanDevice& device, const Shaders& shaders) : device(device), shaders(shaders), memory(AllocateBlocks(Blocks * Block)), metadata(AllocateBlocks(Blocks * Block)) {}

    void Begin() {
        AgcDriver::Graphics::ClearDepthSurfaces(Context().device);
        std::fill_n(reinterpret_cast<float*>(memory), Blocks * UnitTexels, Untouched);
        std::fill_n(reinterpret_cast<std::uint32_t*>(metadata), Blocks * Block / sizeof(std::uint32_t), ExpandedHtile);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    AgcDriver::Graphics::Context Context() const { return AgcDriver::VulkanDeviceTestAccess::ContextOf(device); }
    std::uint64_t At(std::size_t block) const { return reinterpret_cast<std::uintptr_t>(memory) + block * Block; }
    std::uint64_t Htile(std::size_t index) const { return reinterpret_cast<std::uintptr_t>(metadata) + index * Block; }

    void ClearHtile(std::size_t index) const {
        static_cast<void>(AgcDriver::Graphics::NoteHtileDepthClear(Htile(index), static_cast<std::size_t>(AgcDriver::Graphics::HtileMetadataBytes(PlaneExtent))));
    }

    std::uint32_t Map(std::size_t block, std::size_t htile, float depth, bool write = true, VkCompareOp compare = VK_COMPARE_OP_ALWAYS, VkExtent2D extent = PlaneExtent) {
        const Surface surface{At(block), 0, Htile(htile), false, VK_FORMAT_D32_SFLOAT, 0, 0, AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX)};
        const DrawOptions options{.depthWrite = write, .depthCompare = compare, .minDepth = depth, .maxDepth = depth};
        const auto covered = Draw(device, shaders, surface, options, extent, std::span(Colors).first(static_cast<std::size_t>(extent.width) * extent.height * 4u));
        AgcDriver::GuestMemory::BumpCollectEpoch();
        return covered;
    }

    void Bind(std::size_t block, std::size_t htile) const {
        const Surface surface{At(block), 0, Htile(htile), false, VK_FORMAT_D32_SFLOAT, 0, 0, AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX)};
        const auto target = DepthFastClearHarness::TargetState(surface, {.depthWrite = true}, PlaneExtent, std::span(Colors)).depth;
        static_cast<void>(AgcDriver::Graphics::DepthSurfaceView(Context(), *target, true, false));
    }

    void BindLayers(std::size_t block, std::size_t htile) const {
        const Surface surface{At(block), 0, Htile(htile), false, VK_FORMAT_D32_SFLOAT, 0, 0, AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX)};
        auto target = *DepthFastClearHarness::TargetState(surface, {.depthWrite = true}, PlaneExtent, std::span(Colors)).depth;
        target.layers = 2u;
        target.lastSlice = 1u;
        static_cast<void>(AgcDriver::Graphics::DepthSurfaceView(Context(), target, true, false));
    }

    std::uint32_t MapWithStencil(std::size_t block, std::size_t stencilBlock, std::size_t htile, float depth) {
        const Surface surface{At(block), At(stencilBlock), Htile(htile), false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX)};
        const VkStencilOpState stencil{VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_REPLACE, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, StencilMark};
        const DrawOptions options{.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .stencilTest = true, .stencil = stencil, .minDepth = depth, .maxDepth = depth};
        const auto covered = Draw(device, shaders, surface, options, PlaneExtent, std::span(Colors));
        AgcDriver::GuestMemory::BumpCollectEpoch();
        return covered;
    }

    std::uint32_t Gcn(std::uint64_t depth, std::uint64_t stencil, const DrawOptions& options, VkExtent2D extent) {
        Surface surface{depth, stencil, 0, false, stencil != 0u ? VK_FORMAT_D32_SFLOAT_S8_UINT : VK_FORMAT_D32_SFLOAT};
        surface.gcnTileMode = AgcDriver::Graphics::TextureTileMode::kGcnDepth2D64;
        const auto covered = Draw(device, shaders, surface, options, extent, std::span(Colors).first(static_cast<std::size_t>(extent.width) * extent.height * 4u));
        AgcDriver::GuestMemory::BumpCollectEpoch();
        return covered;
    }

    void Finish() {
        AgcDriver::Graphics::StorageTexture::FlushAllPending("test");
        device.WaitIdle();
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::Recorder::DestroyThreadDeferred();
    }

    std::shared_ptr<AgcDriver::Graphics::Texture> Sample(std::size_t block) const {
        const std::array<std::uint32_t, 8> words{0, 0, 0, 0, static_cast<std::uint32_t>(block), PlaneExtent.width, PlaneExtent.height, 0};
        AgcDriver::Graphics::GuestTextureResource resource{};
        resource.baseAddress = At(block);
        resource.width = PlaneExtent.width;
        resource.height = PlaneExtent.height;
        resource.mipCount = 1;
        resource.dimension = AgcDriver::Graphics::TextureDimension::k2D;
        resource.tileMode = AgcDriver::Graphics::TextureTileMode::kZ64KBX;
        resource.format = 22;
        return AgcDriver::Graphics::DepthSurfaceTexture(Context(), words, resource, {});
    }

    bool Pending(std::size_t block, const AgcDriver::Graphics::Texture* sampled) const {
        std::array<DepthResultsQuery, 1> query{{{At(block), At(block) + PlaneBytes, sampled}}};
        AgcDriver::Graphics::DepthSurfacesPendingResultsOverlap(query);
        return query[0].over;
    }

    void Store(std::size_t block, std::size_t blocks) {
        static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(At(block), blocks * Block));
        device.WaitIdle();
    }

    void RequireBlock(std::size_t block, float depth, std::size_t count, const std::string& what) const {
        const auto* first = reinterpret_cast<const float*>(memory) + block * UnitTexels;
        const auto held = static_cast<std::size_t>(std::count(first, first + UnitTexels, depth));
        Require(held == count, what + ": block " + std::to_string(block) + " holds " + std::to_string(held) + " texels of " + std::to_string(depth) + " instead of " + std::to_string(count) + ", the first one is " + std::to_string(*first));
    }

    void RequireStencil(std::size_t block, const std::string& what) const {
        const auto* first = reinterpret_cast<const std::uint8_t*>(memory) + block * Block;
        const auto held = static_cast<std::size_t>(std::count(first, first + 2u * Block, StencilMark));
        Require(held == PlaneTexels, what + ": " + std::to_string(held) + " of " + std::to_string(PlaneTexels) + " texels are in memory");
    }

private:
    AgcDriver::VulkanDevice& device;
    const Shaders& shaders;
    std::byte* memory;
    std::byte* metadata;
};

void TestCrossedSurfaceStoresWhatIsLeft(Planes& planes) {
    planes.Begin();
    planes.ClearHtile(0);
    Require(planes.Map(0, 0, Older) == PlaneTexels, "the older map's draw did not cover it");
    planes.ClearHtile(1);
    Require(planes.Map(1, 1, Newer) == PlaneTexels, "the newer map's draw did not cover it");
    Require(!DepthSurfaceAt(planes.At(0)), "a map drawn one block further left the crossed depth surface live");
    Require(DepthSurfaceAt(planes.At(1)), "the map that was drawn last is not live");
    planes.RequireBlock(0, Older, UnitTexels, "the block of the crossed map that the newer map leaves alone");
    for (std::size_t block = 1; block < Units; ++block) planes.RequireBlock(block, Untouched, UnitTexels, "a block both maps cover, after the crossed surface was retired");
    planes.Store(1, Units);
    for (std::size_t unit = 0; unit < Units; ++unit) planes.RequireBlock(1 + unit, Newer, Texels(unit), "the newer map in memory");
    planes.RequireBlock(0, Older, UnitTexels, "the block of the crossed map after the newer map was stored");
}

void TestNewSurfaceWhileTheRestIsStored(Planes& planes) {
    planes.Begin();
    planes.ClearHtile(0);
    Require(planes.Map(0, 0, Older) == PlaneTexels, "the older map's draw did not cover it");
    planes.Bind(1, 1);
    planes.Bind(20, 2);
    planes.Finish();
    planes.RequireBlock(0, Older, UnitTexels, "the rest of a crossed map, with a new surface made before the GPU had stored it");
}

void TestStencilUnderTheNewerMap(Planes& planes) {
    planes.Begin();
    planes.ClearHtile(0);
    Require(planes.MapWithStencil(0, 6, 0, Older) == PlaneTexels, "the older map's draw did not cover it");
    planes.ClearHtile(1);
    Require(planes.Map(4, 1, Newer) == PlaneTexels, "the draw of a map over the older map's stencil plane did not cover it");
    Require(planes.Map(4, 1, Newer, false, VK_COMPARE_OP_EQUAL) == PlaneTexels, "the older map's stencil came back over the newer map's depth");
    planes.Store(0, 4);
    for (std::size_t unit = 0; unit < 4u; ++unit) planes.RequireBlock(unit, Older, Texels(unit), "the older map beside the newer one, whose stencil plane is under it");
}

void TestMapOverTheStencilPlaneAlone(Planes& planes) {
    planes.Begin();
    planes.ClearHtile(0);
    Require(planes.MapWithStencil(0, 6, 0, Older) == PlaneTexels, "the draw of the map with stencil did not cover it");
    planes.Store(6, 2);
    planes.ClearHtile(1);
    Require(planes.Map(6, 1, Newer) == PlaneTexels, "the draw of a map over the stored stencil plane did not cover it");
    Require(DepthSurfaceAt(planes.At(0)), "a map over the stencil plane alone retired the surface whose depth plane it leaves alone");
}

void TestSmallMapInsideLarger(Planes& planes) {
    planes.Begin();
    planes.ClearHtile(0);
    Require(planes.Map(0, 0, Older) == PlaneTexels, "the larger map's draw did not cover it");
    planes.ClearHtile(1);
    Require(planes.Map(2, 1, Newer, true, VK_COMPARE_OP_ALWAYS, SmallExtent) == SmallTexels, "the smaller map's draw did not cover it");
    Require(!DepthSurfaceAt(planes.At(0)), "a smaller map drawn inside a larger one left the larger depth surface live");
    for (const std::size_t unit : {0u, 1u, 3u, 4u, 5u}) planes.RequireBlock(unit, Older, Texels(unit), "a block of the larger map beside the smaller one");
    planes.RequireBlock(2, Untouched, UnitTexels, "the block under the smaller map, before that map is stored");
    planes.Store(2, 1);
    planes.RequireBlock(2, Newer, UnitTexels, "the smaller map in memory");
}

void TestDriftingMapsStayBounded(Planes& planes) {
    planes.Begin();
    constexpr std::size_t maps = 12;
    const auto released = AgcDriver::Graphics::DepthSurfacesReleased();
    for (std::size_t map = 0; map < maps; ++map) {
        planes.ClearHtile(map % 3u);
        Require(planes.Map(map, map % 3u, Older) == PlaneTexels, "a drifting map's draw did not cover it");
        for (std::size_t other = 0; other < map; ++other) Require(!DepthSurfaceAt(planes.At(other)), "map " + std::to_string(other) + " stayed live below map " + std::to_string(map));
    }
    Require(DepthSurfaceAt(planes.At(maps - 1u)), "the last drifting map is not live");
    Require(AgcDriver::Graphics::DepthSurfacesReleased() - released >= maps - 2u, "drifting maps kept the images of the maps they replaced");
}

void TestBackAndForth(Planes& planes) {
    planes.Begin();
    for (std::size_t round = 0; round < 3; ++round) {
        for (const std::size_t block : {0u, 2u}) {
            planes.ClearHtile(block);
            Require(planes.Map(block, block, Newer) == PlaneTexels, "an alternating map's draw did not cover it");
            Require(DepthSurfaceAt(planes.At(block)) && !DepthSurfaceAt(planes.At(2u - block)), "round " + std::to_string(round) + ": the map at block " + std::to_string(block) + " did not replace the other one");
        }
    }
}

void Present(std::size_t presents) {
    for (std::size_t present = 0; present < presents; ++present) AgcDriver::Graphics::Recorder::CountPresent();
}

void TestUnusedCrossedSurfaceGoesWithoutANewOne(Planes& planes) {
    planes.Begin();
    planes.ClearHtile(0);
    Require(planes.Map(0, 0, Older) == PlaneTexels, "the older map's draw did not cover it");
    planes.Store(0, Units);
    auto sampled = planes.Sample(0);
    Require(sampled != nullptr, "the older map is not served from its depth surface");
    const auto released = AgcDriver::Graphics::DepthSurfacesReleased();
    planes.ClearHtile(1);
    Require(planes.Map(1, 1, Newer) == PlaneTexels, "the newer map's draw did not cover it");
    Present(64);
    Require(planes.Map(1, 1, Newer) == PlaneTexels, "the newer map's second draw did not cover it");
    Require(AgcDriver::Graphics::DepthSurfacesReleased() == released, "a crossed surface was released while a texture of it is in use");
    sampled.reset();
    Present(1);
    Require(planes.Map(1, 1, Newer) == PlaneTexels, "the newer map's third draw did not cover it");
    Require(AgcDriver::Graphics::DepthSurfacesReleased() == released + 1u, "a crossed surface that nothing uses any more waited for a new depth surface to be released");
}

void TestReusedLayersReleaseTheCrossedSurface(Planes& planes) {
    planes.Begin();
    planes.ClearHtile(0);
    Require(planes.Map(0, 0, Older) == PlaneTexels, "the older map's draw did not cover it");
    planes.Store(0, Units);
    const auto released = AgcDriver::Graphics::DepthSurfacesReleased();
    planes.BindLayers(1, 1);
    Require(!DepthSurfaceAt(planes.At(0)), "a layered map over the older one left its depth surface live");
    Present(1);
    planes.BindLayers(1, 1);
    Require(AgcDriver::Graphics::DepthSurfacesReleased() == released, "a surface that a layered map crossed was released after one present");
    Present(64);
    planes.BindLayers(1, 1);
    Require(AgcDriver::Graphics::DepthSurfacesReleased() == released + 1u, "a surface that a layered map crossed waited for a new depth surface to be released");
}

void TestAlternatingMapsKeepTheirSurfaces(Planes& planes) {
    planes.Begin();
    for (const std::size_t block : {0u, 2u}) {
        planes.ClearHtile(block);
        Require(planes.Map(block, block, Newer) == PlaneTexels, "an alternating map's first draw did not cover it");
    }
    const auto released = AgcDriver::Graphics::DepthSurfacesReleased();
    for (std::size_t round = 0; round < 12; ++round) {
        Present(1);
        const std::size_t block = round % 2u == 0u ? 0u : 2u;
        planes.ClearHtile(block);
        Require(planes.Map(block, block, Newer) == PlaneTexels, "an alternating map's draw did not cover it");
        Require(DepthSurfaceAt(planes.At(block)) && !DepthSurfaceAt(planes.At(2u - block)), "the alternating map that was drawn last is not the live one");
    }
    Require(AgcDriver::Graphics::DepthSurfacesReleased() == released, "maps that take turns every present had their surfaces released");
}

DrawOptions DepthOnly(float depth, bool write) {
    return {.depthWrite = write, .depthCompare = write ? VK_COMPARE_OP_ALWAYS : VK_COMPARE_OP_EQUAL, .minDepth = depth, .maxDepth = depth};
}

DrawOptions StencilOnly(bool write) {
    const VkStencilOpState stencil{VK_STENCIL_OP_KEEP, write ? VK_STENCIL_OP_REPLACE : VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, write ? VK_COMPARE_OP_ALWAYS : VK_COMPARE_OP_EQUAL, 0xffu, write ? 0xffu : 0u, StencilMark};
    return {.depthTest = false, .stencilTest = true, .stencil = stencil};
}

void TestPartOfAWholeUnitPlane(Planes& planes, std::size_t older, std::size_t newer) {
    planes.Begin();
    const std::string what = std::string("a map over the ") + (older < newer ? "end" : "beginning") + " of a PS4-tiled one, whose plane is stored as one unit";
    Require(planes.Gcn(planes.At(older), 0, DepthOnly(Older, true), GcnExtent) == GcnTexels, "the PS4-tiled map's draw did not cover it");
    planes.ClearHtile(1);
    Require(planes.Map(newer, 1, Newer) == PlaneTexels, "the draw of " + what + " did not cover it");
    Require(DepthSurfaceAt(planes.At(older)), what + ", retired its surface");
    planes.Bind(20, 2);
    const auto held = planes.Gcn(planes.At(older), 0, DepthOnly(Older, false), GcnExtent);
    Require(held == GcnTexels, what + ", left its depth in " + std::to_string(held) + " of " + std::to_string(GcnTexels) + " samples");
}

void TestCoveredWholeUnitPlane(Planes& planes) {
    planes.Begin();
    Require(planes.Gcn(planes.At(2), 0, DepthOnly(Older, true), SmallGcnExtent) == SmallGcnTexels, "the small PS4-tiled map's draw did not cover it");
    planes.ClearHtile(0);
    Require(planes.Map(0, 0, Newer) == PlaneTexels, "the draw of a map over the whole PS4-tiled one did not cover it");
    Require(!DepthSurfaceAt(planes.At(2)), "a map over the whole of a PS4-tiled one left its surface live");
    planes.Store(0, Units);
    for (std::size_t unit = 0; unit < Units; ++unit) planes.RequireBlock(unit, Newer, Texels(unit), "the map over a PS4-tiled one in memory");
}

void TestMapAcrossBlocksOfTheOlderOne(Planes& planes) {
    planes.Begin();
    planes.ClearHtile(0);
    Require(planes.Map(0, 0, Older) == PlaneTexels, "the older map's draw did not cover it");
    Require(planes.Gcn(planes.At(2) + Block / 2u, 0, DepthOnly(Newer, true), SmallGcnExtent) == SmallGcnTexels, "the draw of a PS4-tiled map that starts inside a block did not cover it");
    Require(DepthSurfaceAt(planes.At(0)), "a map that starts and ends inside blocks of an older one retired its surface");
    planes.Bind(20, 2);
    const auto held = planes.Map(0, 0, Older, false, VK_COMPARE_OP_EQUAL);
    Require(held == PlaneTexels, std::to_string(held) + " of " + std::to_string(PlaneTexels) + " samples of a map hold its depth after a newer one was drawn over parts of two of its blocks");
}

void TestStencilThatCannotBeStored(Planes& planes) {
    planes.Begin();
    Require(planes.Gcn(planes.At(2), planes.At(30), DepthOnly(Older, true), SmallGcnExtent) == SmallGcnTexels, "the depth draw of the small PS4-tiled map did not cover it");
    Require(planes.Gcn(planes.At(2), planes.At(30), StencilOnly(true), SmallGcnExtent) == SmallGcnTexels, "the stencil draw of the small PS4-tiled map did not cover it");
    planes.ClearHtile(0);
    Require(planes.Map(0, 0, Newer) == PlaneTexels, "the draw of a map over the PS4-tiled depth plane did not cover it");
    Require(DepthSurfaceAt(planes.At(2)), "a map over the depth plane alone retired a surface whose stencil cannot be stored");
    planes.Bind(20, 2);
    const auto held = planes.Gcn(planes.At(2), planes.At(30), StencilOnly(false), SmallGcnExtent);
    Require(held == SmallGcnTexels, std::to_string(held) + " of " + std::to_string(SmallGcnTexels) + " samples hold the stencil of a PS4-tiled map after a newer map was drawn over its depth plane");
}

void TestCrossedSurfaceWaitsForAQueuedRead(Planes& planes, bool stencil) {
    planes.Begin();
    const std::string plane = stencil ? "stencil" : "depth";
    {
        const QueuedRead read({stencil ? std::pair{planes.At(20), planes.At(22)} : std::pair{planes.At(0), planes.At(1)}});
        planes.ClearHtile(0);
        Require((stencil ? planes.MapWithStencil(0, 20, 0, Older) : planes.Map(0, 0, Older)) == PlaneTexels, "the older map's draw did not cover it");
        planes.ClearHtile(1);
        Require(planes.Map(1, 1, Newer) == PlaneTexels, "the newer map's draw did not cover it");
        planes.Bind(40, 2);
        Require(DepthSurfaceAt(planes.At(0)), "a crossed map was retired while a queued draw still reads its " + plane);
    }
    Require(planes.Map(1, 1, Newer) == PlaneTexels, "the newer map's second draw did not cover it");
    Require(!DepthSurfaceAt(planes.At(0)), "a crossed map whose " + plane + " a queued draw read stayed live after that draw had run");
    planes.Finish();
    planes.RequireBlock(0, Older, UnitTexels, "the rest of a crossed map whose " + plane + " a queued draw read");
    if (stencil) planes.RequireStencil(20, "the stencil of a crossed map that a queued draw read");
}

void TestHeldStencilStoreSurvivesTheRelease(Planes& planes) {
    planes.Begin();
    planes.Bind(1, 1);
    {
        const QueuedRead read({{planes.At(20), planes.At(22)}});
        Require(planes.MapWithStencil(0, 20, 0, Older) == PlaneTexels, "the older map's draw did not cover it");
        planes.Store(20, 2);
        Require(planes.Map(1, 1, Newer) == PlaneTexels, "the newer map's draw did not cover it");
        Require(!DepthSurfaceAt(planes.At(0)), "a crossed map stayed live although a store of everything a queued draw reads was recorded");
        planes.Bind(40, 2);
    }
    planes.Finish();
    planes.RequireStencil(20, "the stencil of a crossed map whose store a queued draw held back while its surface was retired");
}

void TestStoredSurfaceDoesNotWaitForAQueuedRead(Planes& planes) {
    planes.Begin();
    planes.ClearHtile(0);
    Require(planes.Map(0, 0, Older) == PlaneTexels, "the older map's draw did not cover it");
    planes.Store(0, Units);
    const QueuedRead read({{planes.At(0), planes.At(Units)}});
    planes.ClearHtile(1);
    Require(planes.Map(1, 1, Newer) == PlaneTexels, "the newer map's draw did not cover it");
    Require(!DepthSurfaceAt(planes.At(0)), "a crossed map that has nothing left to store stayed live because a queued draw reads its memory");
}

void TestQueuedReadBesideALaterMap(Planes& planes, std::size_t older, std::size_t newer, std::size_t third) {
    planes.Begin();
    const std::size_t unit = older < newer ? 0u : Units - 1u;
    {
        const QueuedRead read({{planes.At(older + unit), planes.At(older + unit + 1u)}});
        planes.ClearHtile(0);
        Require(planes.Map(older, 0, Older) == PlaneTexels, "the older map's draw did not cover it");
        planes.ClearHtile(1);
        Require(planes.Map(newer, 1, Newer) == PlaneTexels, "the newer map's draw did not cover it");
        planes.ClearHtile(2);
        Require(planes.Map(third, 2, Newer) == PlaneTexels, "the third map's draw did not cover it");
    }
    planes.Store(older + unit, 1);
    planes.Finish();
    planes.RequireBlock(older + unit, Older, Texels(unit), std::string("the rest of a crossed map that a queued draw read while a third map was drawn over its ") + (older < newer ? "end" : "beginning"));
}

void TestQueuedReadUnderALaterMap(Planes& planes) {
    planes.Begin();
    {
        const QueuedRead read({{planes.At(5), planes.At(6)}});
        planes.ClearHtile(0);
        Require(planes.Map(0, 0, Older) == PlaneTexels, "the older map's draw did not cover it");
        planes.ClearHtile(1);
        Require(planes.Map(2, 1, Newer, true, VK_COMPARE_OP_ALWAYS, SmallExtent) == SmallTexels, "the smaller map's draw did not cover it");
        planes.ClearHtile(2);
        Require(planes.Map(5, 2, Newer) == PlaneTexels, "the third map's draw did not cover it");
    }
    planes.Store(0, 5u + Units);
    planes.Finish();
    for (std::size_t unit = 0; unit < Units; ++unit) planes.RequireBlock(5u + unit, Newer, Texels(unit), "the third map, drawn over the end of a crossed one while a queued draw read it");
    for (const std::size_t unit : {0u, 1u, 3u, 4u}) planes.RequireBlock(unit, Older, Texels(unit), "the rest of a crossed map that a queued draw read while a third map was drawn over its end");
}

void TestMirrorThatStoresTheWholePlane(Planes& planes) {
    planes.Begin();
    planes.ClearHtile(0);
    Require(planes.Map(0, 0, Older) == PlaneTexels, "the older map's draw did not cover it");
    planes.ClearHtile(1);
    Require(planes.Map(1, 1, Newer) == PlaneTexels, "the newer map's draw did not cover it");
    Require(DepthSurfaceAt(planes.At(0)), "a partly crossed map was retired although its mirror cannot store the rest alone");
    planes.Bind(20, 2);
    const auto held = planes.Map(0, 0, Older, false, VK_COMPARE_OP_EQUAL);
    Require(held == PlaneTexels, std::to_string(held) + " of " + std::to_string(PlaneTexels) + " samples of a partly crossed map hold its depth when its mirror stores whole planes");
    planes.Begin();
    planes.ClearHtile(0);
    Require(planes.Map(2, 0, Older, true, VK_COMPARE_OP_ALWAYS, SmallExtent) == SmallTexels, "the smaller map's draw did not cover it");
    planes.ClearHtile(1);
    Require(planes.Map(0, 1, Newer) == PlaneTexels, "the map over the smaller one did not cover its plane");
    Require(!DepthSurfaceAt(planes.At(2)), "a map that a newer one covers completely stayed live because its mirror stores whole planes");
}

void TestReadingKeepsTheCrossedSurface(Planes& planes) {
    planes.Begin();
    planes.ClearHtile(0);
    Require(planes.Map(0, 0, Older) == PlaneTexels, "the written map's draw did not cover it");
    planes.Map(1, 1, Newer, false);
    Require(DepthSurfaceAt(planes.At(0)), "a draw that only tests against a crossing map retired the written one");
}

void TestNeighboursStay(Planes& planes) {
    planes.Begin();
    for (const std::size_t block : {0u, 12u, 6u}) {
        planes.ClearHtile(block);
        Require(planes.Map(block, block, Older) == PlaneTexels, "an adjacent map's draw did not cover it");
    }
    for (const std::size_t block : {0u, 6u, 12u}) Require(DepthSurfaceAt(planes.At(block)), "the map at block " + std::to_string(block) + " was retired by a neighbour that only touches it");
}

void TestClearNotedOnTheCrossedSurface(Planes& planes, bool whileLive, bool releasedBefore, bool existing, bool stencil) {
    planes.Begin();
    if (existing) {
        planes.ClearHtile(3);
        Require(planes.Map(30, 3, Newer) == PlaneTexels, "the map that takes over the cleared HTILE did not cover its plane");
    }
    planes.ClearHtile(0);
    Require((stencil ? planes.MapWithStencil(0, 50, 0, Older) : planes.Map(0, 0, Older)) == PlaneTexels, "the map whose HTILE is cleared again did not cover its plane");
    if (whileLive) planes.ClearHtile(0);
    planes.ClearHtile(1);
    Require(planes.Map(1, 1, Newer) == PlaneTexels, "the crossing map's draw did not cover it");
    if (!whileLive) planes.ClearHtile(0);
    if (releasedBefore) {
        planes.ClearHtile(2);
        Require(planes.Map(20, 2, Newer) == PlaneTexels, "the unrelated map's draw did not cover it");
    }
    const std::string clear = std::string("a clear of the HTILE noted ") + (whileLive ? "before" : "after") + (stencil ? " another map crossed its surface, which has a stencil to store," : " a crossing map retired its surface");
    const std::string next = std::string(existing ? "one drawn before" : "a new one") + (releasedBefore ? ", once the surface was released" : "");
    Require(planes.Map(30, 0, Older, true, VK_COMPARE_OP_LESS) == PlaneTexels, clear + " did not reach the next map with that HTILE, " + next);
    Require(planes.Map(30, 0, Older, false, VK_COMPARE_OP_EQUAL) == PlaneTexels, clear + " reached the next map with that HTILE again after it was drawn, " + next);
}

void TestCrossedClearDoesNotRefuseTheNewestMap(Planes& planes) {
    planes.Begin();
    planes.ClearHtile(0);
    Require(planes.Map(0, 0, Older) == PlaneTexels, "the older map's draw did not cover it");
    planes.ClearHtile(0);
    planes.ClearHtile(1);
    Require(planes.Map(1, 1, Newer) == PlaneTexels, "the newer map's draw did not cover it");
    for (std::size_t block = 0; block < Units; ++block) planes.RequireBlock(block, Untouched, UnitTexels, "a clear noted in the HTILE of a crossed map was stored to its plane");
    Require(planes.Pending(0, nullptr), "a read of the older map does not see the newer map's results over it");
    const auto newest = planes.Sample(1);
    Require(newest != nullptr, "the newest map is not served from its depth surface");
    Require(!planes.Pending(1, newest.get()), "the cleared older map still counts as pending over the newest one");
}

}

int main(int argc, char** argv) {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Require(AgcDriver::Graphics::DepthSliceBytes(PlaneExtent, 4u) == PlaneBytes, "the 384x200 depth plane is not six 64 KiB tiles");
        Require(GcnBytes(GcnExtent) == 4u * Block && GcnBytes(SmallGcnExtent) == 2u * Block, "the PS4-tiled depth planes take " + std::to_string(GcnBytes(GcnExtent)) + " and " + std::to_string(GcnBytes(SmallGcnExtent)) + " bytes instead of four blocks and two");
        const auto shaders = Compile(*device);
        Planes planes(*device, shaders);
        if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(planes.At(0), Blocks * Block)) {
            std::puts("skipped, guest memory has no write watch");
            return VulkanTestSkipped;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--whole-stores") {
            TestMirrorThatStoresTheWholePlane(planes);
            AgcDriver::Graphics::ClearDepthSurfaces(planes.Context().device);
            std::puts("crossed depth planes stored as a whole passed");
            return 0;
        }
        TestCrossedSurfaceStoresWhatIsLeft(planes);
        TestNewSurfaceWhileTheRestIsStored(planes);
        TestStencilUnderTheNewerMap(planes);
        TestMapOverTheStencilPlaneAlone(planes);
        TestSmallMapInsideLarger(planes);
        TestDriftingMapsStayBounded(planes);
        TestBackAndForth(planes);
        TestUnusedCrossedSurfaceGoesWithoutANewOne(planes);
        TestReusedLayersReleaseTheCrossedSurface(planes);
        TestAlternatingMapsKeepTheirSurfaces(planes);
        TestPartOfAWholeUnitPlane(planes, 0, 1);
        TestPartOfAWholeUnitPlane(planes, 4, 0);
        TestCoveredWholeUnitPlane(planes);
        TestMapAcrossBlocksOfTheOlderOne(planes);
        TestStencilThatCannotBeStored(planes);
        TestCrossedSurfaceWaitsForAQueuedRead(planes, false);
        TestCrossedSurfaceWaitsForAQueuedRead(planes, true);
        TestHeldStencilStoreSurvivesTheRelease(planes);
        TestStoredSurfaceDoesNotWaitForAQueuedRead(planes);
        TestQueuedReadBesideALaterMap(planes, 0, 1, 4);
        TestQueuedReadBesideALaterMap(planes, 4, 3, 0);
        TestQueuedReadUnderALaterMap(planes);
        TestReadingKeepsTheCrossedSurface(planes);
        TestNeighboursStay(planes);
        for (const bool whileLive : {true, false}) {
            for (const bool releasedBefore : {true, false}) {
                for (const bool existing : {true, false}) {
                    for (const bool stencil : {false, true}) TestClearNotedOnTheCrossedSurface(planes, whileLive, releasedBefore, existing, stencil);
                }
            }
        }
        TestCrossedClearDoesNotRefuseTheNewestMap(planes);
        AgcDriver::Graphics::ClearDepthSurfaces(planes.Context().device);
        std::puts("crossed depth plane tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
