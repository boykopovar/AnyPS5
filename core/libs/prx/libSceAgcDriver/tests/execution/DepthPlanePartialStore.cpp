#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "DepthFastClearHarness.hpp"
#include "StoreGap.hpp"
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
#include <cstdlib>
#include <mutex>
#include <cstring>
#include <exception>
#include <functional>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::DepthPlaneStoreStatistics;
using DepthFastClearHarness::Compile;
using DepthFastClearHarness::Draw;
using DepthFastClearHarness::DrawOptions;
using DepthFastClearHarness::Require;
using DepthFastClearHarness::Surface;

constexpr std::uint32_t PlaneWidth = 384;
constexpr std::uint32_t PlaneHeight = 200;
constexpr VkExtent2D PlaneExtent{PlaneWidth, PlaneHeight};
constexpr std::size_t Block = 65536;
constexpr std::size_t Units = 6;
constexpr std::size_t PlaneBytes = Units * Block;
constexpr std::size_t UnitTexels = Block / sizeof(float);
constexpr std::size_t EdgeTexels = 128u * (PlaneHeight - 128u);
constexpr std::size_t PlaneTexels = static_cast<std::size_t>(PlaneWidth) * PlaneHeight;
constexpr VkExtent2D SmallExtent{64, 32};
constexpr std::size_t SmallColorBytes = static_cast<std::size_t>(SmallExtent.width) * SmallExtent.height * 4u;
constexpr std::uint64_t ReadBefore = 4096;
constexpr std::size_t ReadBytes = 7u * 1024u;
alignas(256) std::array<std::byte, PlaneTexels * 4u> Colors{};

void* AllocateBlocks(std::size_t bytes, bool watched) {
#ifdef _WIN32
    void* block = nullptr;
    if (watched) {
        block = GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block);
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
    } else {
        block = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    }
    Require(block != nullptr, "cannot allocate the depth plane blocks");
#else
    void* raw = mmap(nullptr, bytes + Block, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(raw != MAP_FAILED, "cannot map the depth plane blocks");
    const auto begin = reinterpret_cast<std::uintptr_t>(raw);
    const auto aligned = (begin + Block - 1) & ~static_cast<std::uintptr_t>(Block - 1);
    if (aligned != begin) munmap(raw, aligned - begin);
    if (aligned + bytes != begin + bytes + Block) munmap(reinterpret_cast<void*>(aligned + bytes), begin + Block - aligned);
    void* block = reinterpret_cast<void*>(aligned);
    if (watched) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
#endif
    GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    return block;
}

void Fill(float* plane, float value) {
    std::fill(plane, plane + PlaneBytes / sizeof(float), value);
    AgcDriver::GuestMemory::BumpCollectEpoch();
}

void FillUnit(float* plane, std::size_t unit, float value) {
    std::fill(plane + unit * UnitTexels, plane + (unit + 1u) * UnitTexels, value);
    AgcDriver::GuestMemory::BumpCollectEpoch();
}

std::size_t Texels(std::size_t unit) {
    return unit < 3u ? UnitTexels : EdgeTexels;
}

void RequireUnit(const float* plane, std::size_t unit, float depth, std::size_t count, const std::string& what) {
    const auto* first = plane + unit * UnitTexels;
    const auto held = static_cast<std::size_t>(std::count(first, first + UnitTexels, depth));
    Require(held == count, what + ": unit " + std::to_string(unit) + " holds " + std::to_string(held) + " texels of " + std::to_string(depth) + " instead of " + std::to_string(count));
}

void ReadEveryPage(const void* memory, std::size_t bytes) {
    for (std::size_t offset = 0; offset < bytes; offset += 4096u) static_cast<void>(static_cast<const volatile std::uint8_t*>(memory)[offset]);
    AgcDriver::GuestMemory::BumpCollectEpoch();
}

DepthPlaneStoreStatistics Since(const DepthPlaneStoreStatistics& before) {
    const auto now = AgcDriver::Graphics::DepthPlaneStoreCounts();
    DepthPlaneStoreStatistics difference;
    difference.stores = now.stores - before.stores;
    difference.units = now.units - before.units;
    difference.bytes = now.bytes - before.bytes;
    return difference;
}

float* guestWrittenUnit = nullptr;

void GuestWritesUnitDuringStore(std::uint64_t, std::size_t) {
    if (guestWrittenUnit != nullptr) std::fill(guestWrittenUnit, guestWrittenUnit + UnitTexels, 0.75f);
    guestWrittenUnit = nullptr;
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> ReadStart(AgcDriver::VulkanDevice& device, std::uint64_t base) {
    auto stored = AgcDriver::Graphics::FlushDepthPlanes(base - ReadBefore, ReadBytes);
    device.WaitIdle();
    return stored;
}

constexpr std::size_t PageTexels = 4096u / sizeof(float);

void GuestWritesPageDuringStore(std::uint64_t, std::size_t) {
    if (guestWrittenUnit != nullptr) std::fill_n(guestWrittenUnit, PageTexels, 0.75f);
    guestWrittenUnit = nullptr;
}

constexpr VkExtent2D LeftExtent{384, 256};
constexpr std::size_t LeftTexels = Units * UnitTexels;
constexpr std::size_t LeftUnit = 2;
constexpr std::size_t UnwatchedUnit = 4;
constexpr std::size_t LeftStencilBytes = 2u * Block;
constexpr float DrawnDepth = 0.5f;
constexpr float LateGuestDepth = 0.75f;
constexpr float ClearedDepth = 1.0f;
constexpr float NewerDepth = 0.625f;
constexpr float LastGuestDepth = 0.875f;
constexpr std::uint32_t ExpandedHtile = 0xffffffffu;
alignas(256) std::array<std::byte, LeftTexels * 4u> LeftColors{};

struct LeftPlane {
    AgcDriver::VulkanDevice& device;
    const DepthFastClearHarness::Shaders& shaders;
    float* plane = static_cast<float*>(AllocateBlocks(PlaneBytes + 2u * LeftStencilBytes + 2u * Block, true)) + UnitTexels;
    std::uintptr_t base = reinterpret_cast<std::uintptr_t>(plane);
    std::uint32_t* htile = reinterpret_cast<std::uint32_t*>(base + PlaneBytes + 2u * LeftStencilBytes);
    std::size_t htileBytes = AgcDriver::Graphics::HtileMetadataBytes(LeftExtent);
    Surface surface{base, 0, reinterpret_cast<std::uintptr_t>(htile), false, VK_FORMAT_D32_SFLOAT, 0, 0, AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX)};

    LeftPlane(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, bool partlyWatched, bool stencil) : device(device), shaders(shaders) {
        if (stencil) {
            surface.stencil = base + PlaneBytes;
            surface.format = VK_FORMAT_D32_SFLOAT_S8_UINT;
        }
        Require(htileBytes <= Block, "the clear metadata of the plane left to the guest does not fit its allocation");
        std::fill_n(htile, htileBytes / sizeof(*htile), ExpandedHtile);
        Fill(plane, 0.25f);
        if (partlyWatched) AgcDriver::GuestMemory::Unwatch(base + UnwatchedUnit * Block, Block);
        Require(AgcDriver::GuestMemory::Watched(base, UnwatchedUnit * Block) && AgcDriver::GuestMemory::Watched(base, PlaneBytes) != partlyWatched, "the depth plane is not write-watched as the test needs it");
        WritesDepth();
    }

    std::uint32_t Draws(const DrawOptions& options) const { return Draw(device, shaders, surface, options, LeftExtent, LeftColors); }

    void WritesDepth() const { Require(Draws({.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}) == LeftTexels, "a draw writing depth did not cover the plane"); }

    std::size_t Holds(float value) const { return static_cast<std::size_t>(std::count(plane, plane + LeftTexels, value)); }

    std::uint32_t ShowsBeyond(float value) const { return Draws({.minDepth = value, .maxDepth = value}); }

    void Flushes(std::size_t unit = 0, std::size_t units = Units) const {
        static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(base + unit * Block, units * Block));
        device.WaitIdle();
    }

    void FillsHtile(std::uint32_t pattern) const {
        std::fill_n(htile, htileBytes / sizeof(*htile), pattern);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        AgcDriver::Graphics::NoteDepthMetadataFill(surface.htile, htileBytes, pattern);
    }

    void StoresBesideGuestWrite(void (*hook)(std::uint64_t, std::size_t), const std::function<void()>& store) const {
        guestWrittenUnit = plane + LeftUnit * UnitTexels;
        AgcDriver::Graphics::StorageTexture::SetStoreHookForTest(AgcDriver::Graphics::StorageTexture::StoreStep::RoundTrip, hook);
        store();
        AgcDriver::Graphics::StorageTexture::SetStoreHookForTest(AgcDriver::Graphics::StorageTexture::StoreStep::RoundTrip, nullptr);
        Require(guestWrittenUnit == nullptr, "the depth store made no round trip through the CPU");
        Require(Holds(LateGuestDepth) == UnitTexels, "a depth store did not keep the guest's write made during it");
    }

    void StoresBesideGuestWrite(void (*hook)(std::uint64_t, std::size_t) = GuestWritesUnitDuringStore) const {
        StoresBesideGuestWrite(hook, [this] { Flushes(LeftUnit, 1); });
        Require(Holds(0.25f) == LeftTexels - UnitTexels, "a depth store of one unit stored other units");
    }

    void StoresAround(std::uint64_t gap, const std::function<void()>& work, std::size_t units = Units - LeftUnit + LeftStencilBytes / Block) const {
        guestWrittenUnit = plane + LeftUnit * UnitTexels;
        AgcDriver::Graphics::StorageTexture::SetStoreHookForTest(AgcDriver::Graphics::StorageTexture::StoreStep::RoundTrip, GuestWritesUnitDuringStore);
        StoreGap::Around(gap, work, [&] { Flushes(LeftUnit, units); });
        AgcDriver::Graphics::StorageTexture::SetStoreHookForTest(AgcDriver::Graphics::StorageTexture::StoreStep::RoundTrip, nullptr);
        Require(guestWrittenUnit == nullptr, "the depth store made no round trip through the CPU");
    }

    void DrawsNewer() const { Require(Draws({.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = NewerDepth, .maxDepth = NewerDepth}) == LeftTexels, "the newer draw did not cover the plane"); }

    void HoldsNewerDraw() const {
        Flushes();
        Require(Holds(NewerDepth) == LeftTexels, "a depth store took " + std::to_string(LeftTexels - Holds(NewerDepth)) + " texels of a newer draw");
    }

    void KeepsDrawReadingPlane() const {
        const auto vertices = std::as_bytes(std::span(DepthFastClearHarness::Triangles()));
        auto* before = reinterpret_cast<std::byte*>(plane) - vertices.size();
        std::memcpy(before, vertices.data(), vertices.size());
        const auto reader = Compile(device, before, 2u * static_cast<std::uint32_t>(DepthFastClearHarness::Triangles().size()));
        guestWrittenUnit = plane;
        AgcDriver::Graphics::StorageTexture::SetStoreHookForTest(AgcDriver::Graphics::StorageTexture::StoreStep::RoundTrip, GuestWritesPageDuringStore);
        const auto covered = Draw(device, reader, surface, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = NewerDepth, .maxDepth = NewerDepth}, LeftExtent, LeftColors);
        AgcDriver::Graphics::StorageTexture::SetStoreHookForTest(AgcDriver::Graphics::StorageTexture::StoreStep::RoundTrip, nullptr);
        Require(guestWrittenUnit == nullptr, "a draw with a vertex buffer that reaches into the plane stored nothing through the CPU");
        Require(covered == LeftTexels && Holds(LateGuestDepth) == PageTexels, "a store inside a draw did not keep the guest's write made during it");
        HoldsNewerDraw();
    }

    void KeepsNewerDraw(std::uint64_t gap) const {
        StoresAround(gap, [this] { DrawsNewer(); });
        HoldsNewerDraw();
    }

    void KeepsNewerClear(std::uint64_t gap) const {
        StoresAround(gap, [this] {
            FillsHtile(0u);
            Require(ShowsBeyond(0.9f) == LeftTexels, "a draw does not see the newer clear");
        });
        const auto shown = ShowsBeyond(0.9f);
        Require(shown == LeftTexels, "a depth store took " + std::to_string(LeftTexels - shown) + " texels of a newer clear");
    }

    void KeepsGuestWriteBehindNewerDraw(std::size_t stencilOffset = 0) {
        StoreGap::Around(base + UnwatchedUnit * Block, [this, stencilOffset] {
            FillUnit(plane, UnwatchedUnit, LateGuestDepth);
            StoreGap::Address = surface.stencil;
            StoreGap::Work = [this, stencilOffset] {
                surface.stencil += stencilOffset;
                Require(Holds(LateGuestDepth) == UnitTexels, "a depth store did not keep a guest write made before it");
                DrawsNewer();
                FillUnit(plane, UnwatchedUnit, LastGuestDepth);
                AgcDriver::GuestMemory::CollectWritesUncached(base, PlaneBytes);
            };
        }, [this] { Flushes(UnwatchedUnit, Units - UnwatchedUnit + LeftStencilBytes / Block); });
        AgcDriver::GuestMemory::BumpCollectEpoch();
        const auto shown = ShowsBeyond(0.8f);
        Require(shown == UnitTexels, "a draw sees " + std::to_string(shown) + " texels of a guest write behind a newer draw");
        Flushes();
        Require(Holds(LastGuestDepth) == UnitTexels && Holds(NewerDepth) == LeftTexels - UnitTexels, "a depth store took a guest write behind a newer draw or the draw itself");
    }

    void IsRecordedAs(float value, bool leftUnit) const {
        constexpr float NotRecorded = -1.0f;
        std::vector<float> recorded(LeftTexels, NotRecorded);
        static_cast<void>(AgcDriver::Graphics::ReadHostDepthPlanes([&](std::uint64_t address, std::span<const std::byte> bytes) {
            if (address < base || address >= base + PlaneBytes) return;
            Require(bytes.size() <= base + PlaneBytes - address, "a frame capture recorded bytes behind the depth plane");
            std::memcpy(reinterpret_cast<std::byte*>(recorded.data()) + (address - base), bytes.data(), bytes.size());
        }));
        const auto left = recorded.begin() + LeftUnit * UnitTexels;
        Require(std::count(left, left + UnitTexels, leftUnit ? value : NotRecorded) == UnitTexels, leftUnit ? "a frame capture did not record a depth clear over the guest's write" : "a frame capture recorded host depth over the guest's write");
        Require(std::count(recorded.begin(), recorded.end(), value) == LeftTexels - (leftUnit ? 0u : UnitTexels), "a frame capture did not record the depth only the host holds");
    }

    void ShowsGuestWriteThroughBothSlices() {
        for (const std::uint32_t slice : {1u, 0u}) {
            surface.slice = slice;
            Require(ShowsBeyond(0.6f) == UnitTexels, "a draw through slice " + std::to_string(slice) + " does not see the guest's write");
        }
    }

    void SnapshotIsMemory() const {
        const auto refreshesOfDraw = [this] {
            const auto before = AgcDriver::Graphics::StorageTexture::OwnRefreshWork();
            static_cast<void>(ShowsBeyond(0.6f));
            return AgcDriver::Graphics::StorageTexture::OwnRefreshWork() - before;
        };
        const auto watched = refreshesOfDraw();
        AgcDriver::GuestMemory::Unwatch(base, PlaneBytes);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        Require(AgcDriver::GuestMemory::CollectWrites(base, PlaneBytes) == 0u, "the unwatched depth plane is still answered by the write tracker");
        Require(refreshesOfDraw() == watched, "the snapshot of a depth plane differs from guest memory nothing wrote since the last draw");
    }

    void HoldsClear() const {
        Require(Holds(ClearedDepth) == LeftTexels, "a depth clear did not reach guest memory");
        Require(ShowsBeyond(0.9f) == LeftTexels, "a draw does not see the depth clear");
    }
};

const LeftPlane* clearedInStore = nullptr;

void GuestWritesUnitAndClears(std::uint64_t address, std::size_t bytes) {
    if (guestWrittenUnit == nullptr) return;
    GuestWritesUnitDuringStore(address, bytes);
    clearedInStore->FillsHtile(0u);
}

std::span<float> writtenBeforeCopy;
std::span<float> writtenDuringCopy;
std::span<float> writtenBehindStore;

void GuestWritesBeforeCopy(std::uint64_t, std::size_t) {
    std::ranges::fill(std::exchange(writtenBeforeCopy, {}), LateGuestDepth);
}

void ClearsBehindGuestWrites() {
    if (const auto* plane = std::exchange(clearedInStore, nullptr)) plane->FillsHtile(0u);
}

void GuestWritesDuringCopyAndClears(std::uint64_t, std::size_t) {
    std::ranges::fill(std::exchange(writtenDuringCopy, {}), LastGuestDepth);
    if (writtenBehindStore.empty()) ClearsBehindGuestWrites();
}

void GuestWritesBehindStoreAndClears(std::uint64_t, std::size_t) {
    std::ranges::fill(std::exchange(writtenBehindStore, {}), LastGuestDepth);
    ClearsBehindGuestWrites();
}

struct LeftCase {
    const char* name;
    void (*run)(LeftPlane&);
    bool stencil = false;
    bool whollyWatched = false;
};

constexpr LeftCase LeftCases[]{
    {"draw", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        Require(plane.ShowsBeyond(0.6f) == UnitTexels, "a draw does not see the guest's write");
    }},
    {"draw behind a guest write of one page", [](LeftPlane& plane) {
        using StoreStep = AgcDriver::Graphics::StorageTexture::StoreStep;
        for (const auto unit : {LeftUnit, UnwatchedUnit}) {
            for (const auto step : {StoreStep::Prepared, StoreStep::RoundTrip}) {
                Fill(plane.plane, ClearedDepth);
                plane.WritesDepth();
                guestWrittenUnit = plane.plane + unit * UnitTexels;
                AgcDriver::Graphics::StorageTexture::SetStoreHookForTest(step, GuestWritesPageDuringStore);
                plane.Flushes(unit, 1);
                AgcDriver::Graphics::StorageTexture::SetStoreHookForTest(step, nullptr);
                Require(guestWrittenUnit == nullptr, "the depth store made no round trip through the CPU");
                Require(plane.Holds(LateGuestDepth) == PageTexels && plane.Holds(DrawnDepth) == UnitTexels - PageTexels, "a depth store did not keep one page of the guest beside its own results");
                Require(plane.ShowsBeyond(0.6f) == PageTexels, "a draw does not see the page the guest wrote");
            }
        }
    }},
    {"draw through another surface", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.surface.stencil += LeftStencilBytes;
        Require(plane.ShowsBeyond(0.6f) == UnitTexels, "a draw does not see the guest's write");
    }, true},
    {"draw through another slice", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.ShowsGuestWriteThroughBothSlices();
    }},
    {"store by a draw through another slice", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite(GuestWritesUnitDuringStore, [&] {
            plane.surface.slice = 1u;
            static_cast<void>(plane.ShowsBeyond(0.6f));
        });
        plane.ShowsGuestWriteThroughBothSlices();
    }},
    {"draw writing depth", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.WritesDepth();
        plane.Flushes();
        Require(plane.Holds(DrawnDepth) == LeftTexels, "a draw writing depth did not reach guest memory");
    }},
    {"repeated draw", [](LeftPlane& plane) {
        const auto context = plane.device.graphicsContext();
        AgcDriver::Graphics::DepthTarget target{plane.surface.depth, plane.surface.stencil, LeftExtent, plane.surface.format, 1.0f, plane.surface.clearStencil, plane.surface.htile, plane.surface.htileStencil};
        target.depthSwizzle = plane.surface.swizzle;
        Require(AgcDriver::Graphics::RepeatDepthSurfaceView(context, target, true, false) != VK_NULL_HANDLE, "a draw cannot repeat a depth surface that has left nothing to the guest");
        plane.StoresBesideGuestWrite();
        Require(AgcDriver::Graphics::RepeatDepthSurfaceView(context, target, true, false) == VK_NULL_HANDLE, "a draw repeats a depth surface that has not loaded the guest's write");
        Require(plane.ShowsBeyond(0.6f) == UnitTexels, "a draw does not see the guest's write");
    }},
    {"store of the other units", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.Flushes();
        Require(plane.Holds(LateGuestDepth) == UnitTexels && plane.Holds(DrawnDepth) == LeftTexels - UnitTexels, "a store of the other units lost the guest's write or a drawn unit");
        Require(plane.ShowsBeyond(0.6f) == UnitTexels, "a draw does not see the guest's write");
    }},
    {"clear", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.FillsHtile(0u);
        plane.Flushes();
        plane.HoldsClear();
    }},
    {"clear read unit by unit", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.FillsHtile(0u);
        for (const std::size_t unit : {0u, 2u, 1u, 3u, 4u, 5u}) plane.Flushes(unit, 1);
        plane.HoldsClear();
    }},
    {"clear and draw", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.FillsHtile(0u);
        Require(plane.ShowsBeyond(0.9f) == LeftTexels, "a draw does not see the depth clear");
        plane.Flushes();
        Require(plane.ShowsBeyond(0.9f) == LeftTexels, "a draw after a store does not see the depth clear");
    }},
    {"clear and draw through another surface", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.FillsHtile(0u);
        plane.surface.stencil += LeftStencilBytes;
        for (int draw = 0; draw < 2; ++draw) Require(plane.ShowsBeyond(0.9f) == LeftTexels, "a draw does not see the depth clear");
    }, true},
    {"clear during the store", [](LeftPlane& plane) {
        using StoreStep = AgcDriver::Graphics::StorageTexture::StoreStep;
        for (const auto step : {StoreStep::Prepared, StoreStep::RoundTrip}) {
            plane.FillsHtile(ExpandedHtile);
            FillUnit(plane.plane, LeftUnit, ClearedDepth);
            plane.WritesDepth();
            clearedInStore = &plane;
            guestWrittenUnit = plane.plane + LeftUnit * UnitTexels;
            AgcDriver::Graphics::StorageTexture::SetStoreHookForTest(step, GuestWritesUnitAndClears);
            plane.Flushes(LeftUnit, 1);
            AgcDriver::Graphics::StorageTexture::SetStoreHookForTest(step, nullptr);
            Require(guestWrittenUnit == nullptr, "the depth store made no round trip through the CPU");
            plane.Flushes();
            plane.HoldsClear();
        }
    }},
    {"clear behind guest writes in every step of the store", [](LeftPlane& plane) {
        using AgcDriver::Graphics::StorageTexture;
        const auto page = [&](std::size_t unit, std::size_t index) { return std::span(plane.plane + unit * UnitTexels + index * PageTexels, PageTexels); };
        struct Writes {
            std::size_t unit;
            std::span<float> beforeStore, beforeCopy, duringCopy, behindStore;
            std::size_t units = 1;
        };
        const Writes writes[]{
            {LeftUnit, {}, page(LeftUnit, 0), {}, {}},
            {LeftUnit, {}, page(LeftUnit, 0), page(LeftUnit, 1), {}},
            {LeftUnit, {}, page(LeftUnit, 0), page(LeftUnit, 0), {}},
            {LeftUnit, {}, page(LeftUnit, 1), {}, page(LeftUnit, 0)},
            {LeftUnit, {}, page(LeftUnit, 0), {}, page(LeftUnit, 0)},
            {LeftUnit, page(LeftUnit, 0), {}, page(LeftUnit, 0), {}},
            {LeftUnit, {}, page(LeftUnit, 1), {}, page(LeftUnit, 0), Units - LeftUnit},
            {UnwatchedUnit, {}, page(UnwatchedUnit, 0), {}, {}},
            {UnwatchedUnit, {}, {}, page(UnwatchedUnit, 0), {}},
            {UnwatchedUnit, {}, page(UnwatchedUnit, 1), {}, page(UnwatchedUnit, 0)},
        };
        for (const auto& write : writes) {
            for (const bool inStore : {true, false}) {
                plane.FillsHtile(ExpandedHtile);
                Fill(plane.plane, ClearedDepth);
                plane.WritesDepth();
                writtenBeforeCopy = write.beforeCopy;
                writtenDuringCopy = write.duringCopy;
                writtenBehindStore = write.behindStore;
                clearedInStore = inStore ? &plane : nullptr;
                StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::Prepared, GuestWritesBeforeCopy);
                StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, GuestWritesDuringCopyAndClears);
                StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::Stored, GuestWritesBehindStoreAndClears);
                StoreGap::Around(plane.base + write.unit * Block, [&] { std::ranges::fill(write.beforeStore, LateGuestDepth); }, [&] { plane.Flushes(write.unit, write.units); });
                for (const auto step : {StorageTexture::StoreStep::Prepared, StorageTexture::StoreStep::RoundTrip, StorageTexture::StoreStep::Stored}) StorageTexture::SetStoreHookForTest(step, nullptr);
                Require(writtenBeforeCopy.empty() && writtenDuringCopy.empty() && writtenBehindStore.empty() && clearedInStore == nullptr, "the depth store made no round trip through the CPU");
                if (!inStore) plane.FillsHtile(0u);
                plane.Flushes();
                plane.HoldsClear();
            }
        }
    }},
    {"store inside a draw writing depth", [](LeftPlane& plane) { plane.KeepsDrawReadingPlane(); }},
    {"newer draw before the store", [](LeftPlane& plane) { plane.KeepsNewerDraw(plane.base + LeftUnit * Block); }, true, true},
    {"newer draw after the store", [](LeftPlane& plane) { plane.KeepsNewerDraw(plane.surface.stencil); }, true},
    {"newer draw before the store of one unit", [](LeftPlane& plane) {
        plane.StoresAround(plane.base + LeftUnit * Block, [&] { plane.DrawsNewer(); }, 1);
        plane.HoldsNewerDraw();
    }, false, true},
    {"draw testing depth after the store", [](LeftPlane& plane) {
        plane.StoresAround(plane.surface.stencil, [&] {
            const auto drawn = plane.Draws({.depthWrite = true, .depthCompare = VK_COMPARE_OP_GREATER, .minDepth = NewerDepth, .maxDepth = NewerDepth});
            Require(drawn == LeftTexels - UnitTexels, "a draw behind the store covered " + std::to_string(drawn) + " texels beside the guest's write");
        });
        plane.Flushes();
        Require(plane.Holds(LateGuestDepth) == UnitTexels, "a depth store took the guest's write behind a newer draw");
    }, true},
    {"guest write behind a newer draw after the store", [](LeftPlane& plane) { plane.KeepsGuestWriteBehindNewerDraw(); }, true},
    {"guest write behind a newer draw through another surface after the store", [](LeftPlane& plane) { plane.KeepsGuestWriteBehindNewerDraw(LeftStencilBytes); }, true},
    {"guest write after the store", [](LeftPlane& plane) {
        StoreGap::Around(plane.surface.stencil, [&] {
            FillUnit(plane.plane, UnwatchedUnit, LateGuestDepth);
            AgcDriver::GuestMemory::CollectWritesUncached(plane.base, PlaneBytes);
        }, [&] { plane.Flushes(0, Units + LeftStencilBytes / Block); });
        AgcDriver::GuestMemory::BumpCollectEpoch();
        const auto shown = plane.ShowsBeyond(0.6f);
        Require(shown == UnitTexels, "a draw sees " + std::to_string(shown) + " texels of a guest write behind the store");
        plane.Flushes();
        Require(plane.Holds(LateGuestDepth) == UnitTexels && plane.Holds(DrawnDepth) == LeftTexels - UnitTexels, "a depth store took a guest write behind the store before");
    }, true},
    {"newer draw after two stores", [](LeftPlane& plane) {
        plane.StoresAround(plane.surface.stencil, [&] {
            FillUnit(plane.plane, LeftUnit, 0.25f);
            plane.WritesDepth();
            guestWrittenUnit = plane.plane + LeftUnit * UnitTexels;
            plane.Flushes(LeftUnit, 1);
            plane.DrawsNewer();
        });
        plane.HoldsNewerDraw();
    }, true},
    {"reading draw before the store", [](LeftPlane& plane) {
        plane.StoresAround(plane.base + LeftUnit * Block, [&] { Require(plane.ShowsBeyond(0.6f) == 0u, "a draw before the store sees a later guest write"); });
        Require(plane.ShowsBeyond(0.6f) == UnitTexels, "a draw does not see the guest's write");
    }, true, true},
    {"newer clear before the store", [](LeftPlane& plane) { plane.KeepsNewerClear(plane.base + LeftUnit * Block); }, true, true},
    {"newer clear after the store", [](LeftPlane& plane) { plane.KeepsNewerClear(plane.surface.stencil); }, true},
    {"clear after a guest write before the store", [](LeftPlane& plane) {
        StoreGap::Around(plane.base + LeftUnit * Block, [&] { FillUnit(plane.plane, LeftUnit, LateGuestDepth); }, [&] { plane.Flushes(LeftUnit, Units - LeftUnit); });
        Require(plane.Holds(LateGuestDepth) == UnitTexels, "a depth store did not keep a guest write made before it");
        plane.FillsHtile(0u);
        plane.Flushes();
        plane.HoldsClear();
    }},
    {"frame capture", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.IsRecordedAs(DrawnDepth, false);
        Require(plane.ShowsBeyond(0.6f) == UnitTexels, "a draw behind a frame capture does not see the guest's write");
    }},
    {"frame capture of a clear", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.FillsHtile(0u);
        plane.IsRecordedAs(ClearedDepth, true);
        plane.Flushes();
        plane.HoldsClear();
    }},
    {"clear and retire", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.FillsHtile(0u);
        plane.surface.htile = 0;
        static_cast<void>(Draw(plane.device, plane.shaders, plane.surface, {}, {LeftExtent.width, LeftExtent.height / 2u}, std::span(LeftColors).first(LeftColors.size() / 2u)));
        plane.device.WaitIdle();
        Require(plane.Holds(ClearedDepth) == LeftTexels, "a retire left " + std::to_string(LeftTexels - plane.Holds(ClearedDepth)) + " texels out of the depth clear");
    }},
    {"clear taken back", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.FillsHtile(0u);
        plane.FillsHtile(ExpandedHtile);
        plane.Flushes();
        Require(plane.Holds(LateGuestDepth) == UnitTexels && plane.Holds(ClearedDepth) == 0u, "a clear taken back replaced the guest's write");
        Require(plane.ShowsBeyond(0.6f) == UnitTexels, "a draw does not see the guest's write");
    }},
    {"guest write after a clear", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.FillsHtile(0u);
        FillUnit(plane.plane, 0, LateGuestDepth);
        plane.Flushes();
        Require(plane.Holds(LateGuestDepth) == 2u * UnitTexels, "a clear replaced the guest's writes");
        plane.FillsHtile(ExpandedHtile);
        Require(plane.ShowsBeyond(0.6f) == 2u * UnitTexels, "a draw does not see the guest's writes");
    }},
    {"guest write behind the left unit after a clear", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.FillsHtile(0u);
        FillUnit(plane.plane, LeftUnit + 1u, LastGuestDepth);
        plane.Flushes();
        Require(plane.Holds(LateGuestDepth) == UnitTexels && plane.Holds(LastGuestDepth) == UnitTexels, "a clear replaced the guest's writes");
        plane.FillsHtile(ExpandedHtile);
        Require(plane.ShowsBeyond(0.6f) == 2u * UnitTexels, "a draw does not see the guest's writes");
        plane.SnapshotIsMemory();
    }},
};

int CheckGuestWriteLeftByStore(AgcDriver::VulkanDevice& device, bool partlyWatched) {
    if (!AgcDriver::GuestMemory::WriteWatched()) return VulkanTestSkipped;
    const auto shaders = Compile(device);
    int failed = 0;
    for (const auto& [name, run, stencil, whollyWatched] : LeftCases) {
        if (partlyWatched && whollyWatched) continue;
        try {
            LeftPlane plane(device, shaders, partlyWatched, stencil);
            run(plane);
            std::printf("%s: passed\n", name);
        } catch (const std::exception& error) {
            std::printf("%s: %s\n", name, error.what());
            ++failed;
        }
        for (const auto step : {AgcDriver::Graphics::StorageTexture::StoreStep::Prepared, AgcDriver::Graphics::StorageTexture::StoreStep::RoundTrip, AgcDriver::Graphics::StorageTexture::StoreStep::Stored}) AgcDriver::Graphics::StorageTexture::SetStoreHookForTest(step, nullptr);
        StoreGap::Reset();
        guestWrittenUnit = nullptr;
        clearedInStore = nullptr;
        writtenBeforeCopy = {};
        writtenDuringCopy = {};
        writtenBehindStore = {};
    }
    Require(failed == 0, "a depth plane lost a guest write or a clear after a store that left a guest write alone");
    std::puts("depth plane guest write left by a store test passed");
    return 0;
}

}

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Format16Unorm = 7;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t TileDepth64KB = 0x18;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Type2DArray = 13;
constexpr std::uint32_t RowPasses = 15;

alignas(256) constexpr std::array<std::uint32_t, 9> StoreRowCode{
    0x7e280d00, 0x102828ff, 0x3cf80000, 0x7e3c0300, 0x7e3e0280, 0xf0201108, 0x0001141e, 0xbf810000, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 10> StoreRowLayerCode{
    0x7e280d00, 0x102828ff, 0x3cf80000, 0x7e3c0300, 0x7e3e0280, 0x7e400280, 0xf0201128, 0x0001141e, 0xbf810000, 0xbf810000,
};

std::array<std::uint32_t, 8> StorageView(std::uint64_t address, std::uint32_t format, std::uint32_t layers, std::uint32_t baseLevel = 0, std::uint32_t lastLevel = 0) {
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((PlaneWidth - 1u) & 3u) << 30u),
        ((PlaneWidth - 1u) >> 2u) | ((PlaneHeight - 1u) << 14u),
        0xfacu | (baseLevel << 12u) | (lastLevel << 16u) | (TileDepth64KB << 20u) | ((layers > 1u ? Type2DArray : Type2D) << 28u),
        layers - 1u, lastLevel << 4u, 0u, 0u,
    };
}

void Store(AgcDriver::VulkanDevice& device, const std::array<std::uint32_t, 8>& view, std::span<const std::uint32_t> code) {
    std::vector<std::uint32_t> userData(16, 0u);
    std::copy(view.begin(), view.end(), userData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto program = ShaderRecompiler::Recompile(request);
    device.Dispatch(program, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void StoreRow(AgcDriver::VulkanDevice& device, std::uint8_t* plane, VkFormat format, std::uint32_t layers, std::uint32_t level = 0) {
    const std::span<const std::uint32_t> code = layers > 1u ? std::span<const std::uint32_t>(StoreRowLayerCode) : std::span<const std::uint32_t>(StoreRowCode);
    Store(device, StorageView(reinterpret_cast<std::uintptr_t>(plane), format == VK_FORMAT_D16_UNORM ? Format16Unorm : Format32Float, layers, level, level), code);
}

int main(int argc, char** argv) {
    try {
        const bool uploadImage = argc > 1 && std::string(argv[1]) == "--upload-image";
        const bool bufferCopy = uploadImage || (argc > 1 && std::string(argv[1]) == "--buffer-copy");
        const bool imageCopy = argc > 1 && std::string(argv[1]) == "--image-copy";
        if (bufferCopy || imageCopy) AgcDriver::Graphics::SetDepthTransferPasses(false);
        if (bufferCopy) AgcDriver::Graphics::SetDirectDepthCopy(false);
        if (uploadImage) AgcDriver::Graphics::SetDepthUploadImage(true);
        const bool forcedOff = bufferCopy || std::getenv("APS5_NO_DIRECT_DEPTH_COPY") != nullptr;
        const bool passesOff = bufferCopy || imageCopy || std::getenv("APS5_NO_DEPTH_TRANSFER_PASS") != nullptr;
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (argc == 2 && std::string_view(argv[1]) == "--guest-write-left-wholly-watched") return CheckGuestWriteLeftByStore(*device, false);
        if (argc == 2 && std::string_view(argv[1]) == "--guest-write-left-partly-watched") return CheckGuestWriteLeftByStore(*device, true);
        Require(AgcDriver::Graphics::DepthSliceBytes(PlaneExtent, 4u) == PlaneBytes, "the 384x200 depth plane is not six 64 KiB tiles");
        auto* blocks = static_cast<std::byte*>(AllocateBlocks(Block + PlaneBytes, true));
        auto* plane = reinterpret_cast<float*>(blocks + Block);
        const auto base = reinterpret_cast<std::uintptr_t>(plane);
        const auto shaders = Compile(*device);
        const auto swizzle = AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX);
        const Surface depth{base, 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, swizzle};
        const auto draw = [&](const Surface& surface, const DrawOptions& options) { return Draw(*device, shaders, surface, options, PlaneExtent, Colors); };
        const DrawOptions writeHalf{.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS};

        if (argc == 2 && std::string_view(argv[1]).starts_with("--alias-")) {
            const std::string mode(argv[1]);
            if (!AgcDriver::GuestMemory::Watched(base, PlaneBytes)) return VulkanTestSkipped;
            Fill(plane, 0.25f);
            if (mode.ends_with("-prebind")) std::printf("first bind covered %u pixels\n", draw(depth, writeHalf));
            StoreRow(*device, reinterpret_cast<std::uint8_t*>(plane), VK_FORMAT_D32_SFLOAT, 1);
            AgcDriver::Graphics::StorageTexture::FlushPending(base, PlaneBytes, nullptr, "test");
            device->WaitIdle();
            const auto above = [&] { return static_cast<std::size_t>(std::count_if(plane, plane + PlaneBytes / 4, [](float x) { return x > 0.5f; })); };
            std::printf("published row guest > half %zu, registered cached writer %d\n", above(), AgcDriver::Graphics::StorageTexture::FindLive(base, PlaneBytes) != nullptr);
            if (mode.ends_with("-split")) {
                const auto first = draw(depth, {});
                std::printf("before unit replacement draw passed %u texels\n", first);
                Require(first == RowPasses, "guest shader row was not readable through depth");
            }
            AgcDriver::GuestMemory::CollectWritesUncached(base, PlaneBytes);
            const auto before = AgcDriver::GuestMemory::TrackerGeneration();
            auto expected = RowPasses;
            if (mode.find("-cpu") != std::string::npos) {
                FillUnit(plane, 2, 0.75f);
                expected += UnitTexels;
            } else if (mode.find("-dma") != std::string::npos) {
                const auto source = reinterpret_cast<std::uintptr_t>(blocks);
                const auto destination = base + 2 * Block;
                std::fill_n(reinterpret_cast<float*>(blocks), UnitTexels, 0.75f);
                const std::array<std::uint32_t, 7> packet{0xc0055000, 0x60000000, static_cast<std::uint32_t>(source), static_cast<std::uint32_t>(source >> 32), static_cast<std::uint32_t>(destination), static_cast<std::uint32_t>(destination >> 32), Block};
                AgcDriver::QueueState queue;
                AgcDriver::Pm4::Validate(packet, 0);
                AgcDriver::Pm4::Execute(packet, queue);
                expected += UnitTexels;
            }
            const auto inMemory = above();
            AgcDriver::GuestMemory::CollectWritesUncached(base, PlaneBytes);
            std::array<std::uint64_t, Units> generation{};
            generation.fill(before);
            std::array<std::uint8_t, Units> changed{}, cpu{};
            if (AgcDriver::GuestMemory::ChangedBlocks(base, PlaneBytes, generation, changed, cpu)) {
                std::printf("unit 2 guest stamp %u CPU stamp %u\n", changed[2], cpu[2]);
            }
            const auto got = draw(depth, {});
            std::printf("mode %s guest %zu GPU %u expected %u\n", mode.c_str(), inMemory, got, expected);
            Require(inMemory == expected, "guest bytes before draw must contain both ordered writes");
            Require(got == expected, "depth test must observe both ordered writes");
            return 0;
        }
        const bool pageWatch = argc == 2 && std::string_view(argv[1]) == "--cpu-write-after-page-unwatch";
        const bool partialWatch = pageWatch || (argc == 2 && std::string_view(argv[1]) == "--cpu-write-after-partial-unwatch");
        if (partialWatch || (argc == 2 && std::string_view(argv[1]) == "--cpu-write-after-memo")) {
            if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(base, PlaneBytes)) return VulkanTestSkipped;
            if (pageWatch) {
#ifdef _WIN32
                AgcDriver::GuestMemory::Unwatch(base + 4u * Block, Block);
                const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> descriptorPage{{{base + 4u * Block + 4096u, base + 4u * Block + 8192u}}};
                AgcDriver::GuestMemory::Rewatch(descriptorPage);
#else
                AgcDriver::GuestMemory::Unwatch(base + 4u * Block + 8192u, 4096u);
#endif
            } else if (partialWatch) {
                AgcDriver::GuestMemory::Unwatch(base + 5u * Block, Block);
            }
            if (partialWatch) {
                Require(!AgcDriver::GuestMemory::Watched(base, PlaneBytes), "the regression plane remains fully watched");
                Require(AgcDriver::GuestMemory::Watched(base + 4u * Block + 4096u, pageWatch ? 4096u : Block - 4096u), "the descriptor page lost write watching");
                Require(!pageWatch || !AgcDriver::GuestMemory::Watched(base + 4u * Block, Block), "the descriptor unit remains fully watched");
            }
            Fill(plane, 1.0f);
            Require(draw(depth, writeHalf) == PlaneTexels, "the memo regression depth draw did not cover the plane");
            AgcDriver::GuestMemory::BumpCollectEpoch();
            const auto collected = AgcDriver::GuestMemory::CollectWrites(base, PlaneBytes);
            Require(!partialWatch || collected == 0, "a whole-plane collect did not refuse partial watch coverage");
            const auto vertexAddress = base + 2u * Block + 256u;
            const std::array<std::uint32_t, 4> descriptor{static_cast<std::uint32_t>(vertexAddress), static_cast<std::uint32_t>((vertexAddress >> 32u) & 0xffffu) | (32u << 16u), 4u, 0x0004dfacu};
            auto* table = reinterpret_cast<std::byte*>(plane) + 4u * Block + 4096u;
            std::memcpy(table, descriptor.data(), sizeof(descriptor));
            const auto stores = AgcDriver::Graphics::FlushDepthPlanes(base + 4u * Block + 128u, 192u);
            device->WaitIdle();
            Require(std::memcmp(table, descriptor.data(), sizeof(descriptor)) == 0, "a depth flush overwrote CPU descriptors written after a memoized collect");
            Require(stores.empty(), "a depth flush stored the unit repurposed by the CPU");
            Require(!ReadStart(*device, base).empty(), "preserving the CPU descriptors dropped an untouched depth unit");
            RequireUnit(plane, 0, 0.5f, UnitTexels, "the untouched unit retains its GPU depth results");
            Require(std::memcmp(table, descriptor.data(), sizeof(descriptor)) == 0, "storing an untouched depth unit changed the CPU descriptors");
            std::puts(partialWatch ? "depth plane CPU descriptors with partial write watch tests passed" : "depth plane CPU descriptors after memoized collect tests passed");
            return 0;
        }

        if (argc == 2 && std::string_view(argv[1]) == "--cpu-write-after-memo-retire") {
            if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(base, PlaneBytes)) return VulkanTestSkipped;
            Fill(plane, 1.0f);
            Require(draw(depth, writeHalf) == PlaneTexels, "the depth draw before a retire in the collect epoch did not cover the plane");
            FillUnit(plane, 2, 0.75f);
            AgcDriver::GuestMemory::BumpCollectEpoch();
            Require(AgcDriver::GuestMemory::CollectWrites(base, PlaneBytes) != 0, "the plane the guest wrote into was not collected");
            const auto vertexAddress = base + 2u * Block + 256u;
            const std::array<std::uint32_t, 4> descriptor{static_cast<std::uint32_t>(vertexAddress), static_cast<std::uint32_t>((vertexAddress >> 32u) & 0xffffu) | (32u << 16u), 4u, 0x0004dfacu};
            auto* table = reinterpret_cast<std::byte*>(plane) + 4u * Block + 4096u;
            std::memcpy(table, descriptor.data(), sizeof(descriptor));
            const std::array<std::uint32_t, 8> words{0, 0, 0, 0, PlaneWidth, PlaneHeight, 1, 0};
            AgcDriver::Graphics::GuestTextureResource levels{};
            levels.baseAddress = base;
            levels.width = PlaneWidth;
            levels.height = PlaneHeight;
            levels.mipCount = 2;
            levels.lastLevel = 1;
            levels.dimension = AgcDriver::Graphics::TextureDimension::k2D;
            levels.tileMode = AgcDriver::Graphics::TextureTileMode::kZ64KBX;
            levels.format = 22;
            Require(AgcDriver::Graphics::DepthSurfaceTexture(AgcDriver::VulkanDeviceTestAccess::ContextOf(*device), words, levels, {}) == nullptr, "a view with two levels of a plane the guest wrote was served by the depth surface");
            device->WaitIdle();
            Require(!AgcDriver::Graphics::DepthSurfaceAt(base), "a view with two levels of a plane the guest wrote left the depth surface live");
            RequireUnit(plane, 2, 0.75f, UnitTexels, "the retire of a plane the guest wrote into before the collect, the written unit");
            for (const std::size_t unit : {0u, 1u, 3u, 5u}) RequireUnit(plane, unit, 0.5f, Texels(unit), "the retire of a plane the guest wrote into, an untouched unit");
            Require(std::memcmp(table, descriptor.data(), sizeof(descriptor)) == 0, "the retire of a depth surface overwrote CPU descriptors written after a memoized collect");
            std::puts("depth plane CPU descriptors after a memoized collect survive the retire");
            return 0;
        }

        if (argc == 2 && std::string_view(argv[1]) == "--guest-write-during-retire-store") {
            if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(base, PlaneBytes)) return VulkanTestSkipped;
            using AgcDriver::Graphics::StorageTexture;
            Fill(plane, 1.0f);
            Require(draw(depth, writeHalf) == PlaneTexels, "the depth draw before a retire that stores the plane did not cover it");
            FillUnit(plane, 2, 0.75f);
            const std::array<std::uint32_t, 8> words{0, 0, 0, 0, PlaneWidth, PlaneHeight, 1, 0};
            AgcDriver::Graphics::GuestTextureResource levels{};
            levels.baseAddress = base;
            levels.width = PlaneWidth;
            levels.height = PlaneHeight;
            levels.mipCount = 2;
            levels.lastLevel = 1;
            levels.dimension = AgcDriver::Graphics::TextureDimension::k2D;
            levels.tileMode = AgcDriver::Graphics::TextureTileMode::kZ64KBX;
            levels.format = 22;
            guestWrittenUnit = plane + UnitTexels;
            StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, GuestWritesUnitDuringStore);
            Require(AgcDriver::Graphics::DepthSurfaceTexture(AgcDriver::VulkanDeviceTestAccess::ContextOf(*device), words, levels, {}) == nullptr, "a view with two levels of a plane the guest wrote was served by the depth surface");
            StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, nullptr);
            Require(guestWrittenUnit == nullptr, "the retire of a depth surface did not store its plane through the CPU");
            Require(!AgcDriver::Graphics::DepthSurfaceAt(base), "a view with two levels of a plane the guest wrote left the depth surface live");
            device->WaitIdle();
            for (const std::size_t unit : {0u, 3u, 4u, 5u}) RequireUnit(plane, unit, 0.5f, Texels(unit), "after the retire of a depth surface");
            for (const std::size_t unit : {1u, 2u}) RequireUnit(plane, unit, 0.75f, UnitTexels, "after the retire of a depth surface, a unit the guest wrote");
            const auto passed = draw(depth, {.minDepth = 0.6f, .maxDepth = 0.6f});
            Require(passed == 2u * UnitTexels, "after a guest write during the store of a retired depth surface a draw at depth 0.6 passed LESS over " + std::to_string(passed) + " texels instead of the two units the guest wrote 0.75 into");
            std::puts("depth plane guest write during the store of a retired surface test passed");
            return 0;
        }

        if (argc == 2 && std::string_view(argv[1]) == "--first-read-of-untouched-planes") {
            constexpr std::size_t StencilBytes = 2u * Block;
            auto* fresh = static_cast<std::byte*>(AllocateBlocks(PlaneBytes + StencilBytes, true));
            auto* freshPlane = reinterpret_cast<float*>(fresh);
            const auto* freshStencil = reinterpret_cast<const std::uint8_t*>(fresh + PlaneBytes);
            const auto freshBase = reinterpret_cast<std::uintptr_t>(fresh);
            if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(freshBase, PlaneBytes + StencilBytes)) return VulkanTestSkipped;
#ifdef _WIN32
            std::size_t untouched = 0;
            GuestArena::GuestArenaKnownZero_nid_no_patch(freshBase, PlaneBytes + StencilBytes, [](void* context, std::uintptr_t begin, std::uintptr_t end) { *static_cast<std::size_t*>(context) += end - begin; }, &untouched);
            Require(untouched == PlaneBytes + StencilBytes, "the fresh depth and stencil planes were touched before the draw");
#endif
            const Surface both{freshBase, freshBase + PlaneBytes, 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, swizzle};
            const VkStencilOpState replace{VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_REPLACE, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, 0x5au};
            const DrawOptions writeBoth{.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .stencilTest = true, .stencil = replace};
            const auto drawn = [&] { return static_cast<std::size_t>(std::count(freshStencil, freshStencil + StencilBytes, std::uint8_t{0x5a})); };
            Require(draw(both, writeBoth) == PlaneTexels, "the draw over planes nothing had touched did not cover them");
            ReadEveryPage(fresh, PlaneBytes + StencilBytes);
            static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(freshBase, PlaneBytes + StencilBytes));
            device->WaitIdle();
            for (std::size_t unit = 0; unit < Units; ++unit) RequireUnit(freshPlane, unit, 0.5f, Texels(unit), "the first read of a drawn depth plane nothing had touched");
            Require(drawn() == PlaneTexels, "the first read of a drawn stencil plane nothing had touched left " + std::to_string(drawn()) + " drawn texels");

            Require(draw(both, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.25f, .maxDepth = 0.25f}) == PlaneTexels, "the second draw over the planes did not cover them");
            FillUnit(freshPlane, 4, 0.0f);
            static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(freshBase, PlaneBytes));
            device->WaitIdle();
            for (const std::size_t unit : {0u, 1u, 2u, 3u, 5u}) RequireUnit(freshPlane, unit, 0.25f, Texels(unit), "a guest store into unit 4 of a plane first touched by the driver, another unit");
            RequireUnit(freshPlane, 4, 0.0f, UnitTexels, "a guest store of zeros into a plane first touched by the driver, the written unit");
            std::puts("depth and stencil planes drawn over untouched memory survive their first read");
            return 0;
        }

        if (argc == 2 && std::string_view(argv[1]) == "--first-read-of-untouched-cleared-depth") {
            const auto htileBytes = static_cast<std::size_t>(AgcDriver::Graphics::HtileMetadataBytes(PlaneExtent));
            auto* fresh = reinterpret_cast<float*>(AllocateBlocks(PlaneBytes, true));
            const auto freshBase = reinterpret_cast<std::uintptr_t>(fresh);
            const auto htileBase = reinterpret_cast<std::uintptr_t>(AllocateBlocks((htileBytes + Block - 1u) / Block * Block, true));
            if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(freshBase, PlaneBytes)) return VulkanTestSkipped;
#ifdef _WIN32
            std::size_t untouched = 0;
            GuestArena::GuestArenaKnownZero_nid_no_patch(freshBase, PlaneBytes, [](void* context, std::uintptr_t begin, std::uintptr_t end) { *static_cast<std::size_t*>(context) += end - begin; }, &untouched);
            Require(untouched == PlaneBytes, "the fresh depth plane was touched before the draw");
#endif
            AgcDriver::Graphics::NoteDepthMetadataFill(htileBase, htileBytes, 0u);
            AgcDriver::GuestMemory::BumpCollectEpoch();
            Require(AgcDriver::GuestMemory::CollectWrites(freshBase, PlaneBytes) != 0, "the fresh depth plane was not collected before the draw");
            const Surface cleared{freshBase, 0, htileBase, false, VK_FORMAT_D32_SFLOAT, 0, 0, swizzle};
            Require(draw(cleared, {.depthWrite = true}) == PlaneTexels, "the draw at depth 0.5 did not pass LESS against the cleared depth over untouched memory");
            ReadEveryPage(fresh, PlaneBytes);
            static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(freshBase, PlaneBytes));
            device->WaitIdle();
            for (std::size_t unit = 0; unit < Units; ++unit) RequireUnit(fresh, unit, 0.5f, Texels(unit), "the first read of a cleared and drawn depth plane nothing had touched");
            std::puts("a cleared depth plane drawn over untouched memory survives its first read");
            return 0;
        }

        if (argc == 2 && std::string_view(argv[1]) == "--guest-write-during-store") {
            if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(base, PlaneBytes)) return VulkanTestSkipped;
            using AgcDriver::Graphics::StorageTexture;
            for (const bool late : {true, false}) {
                const std::string when = late ? "a guest write after a depth store chose its blocks" : "a guest write before a depth store chose its blocks";
                Fill(plane, 1.0f);
                Require(draw(depth, writeHalf) == PlaneTexels, "the draw writing depth 0.5 before " + when + " did not cover the plane");
                guestWrittenUnit = plane + 2u * UnitTexels;
                const auto step = late ? StorageTexture::StoreStep::RoundTrip : StorageTexture::StoreStep::Prepared;
                StorageTexture::SetStoreHookForTest(step, GuestWritesUnitDuringStore);
                Require(!AgcDriver::Graphics::FlushDepthPlanes(base, PlaneBytes).empty(), "a read of the drawn plane during " + when + " stored nothing");
                StorageTexture::SetStoreHookForTest(step, nullptr);
                Require(guestWrittenUnit == nullptr, "the depth store did not reach " + when);
                device->WaitIdle();
                for (const std::size_t unit : {0u, 1u, 3u, 4u, 5u}) RequireUnit(plane, unit, 0.5f, Texels(unit), "after " + when);
                RequireUnit(plane, 2, 0.75f, UnitTexels, "after " + when + ", the written unit");
                const auto passed = draw(depth, {.minDepth = 0.6f, .maxDepth = 0.6f});
                Require(passed == UnitTexels, "after " + when + " a draw at depth 0.6 passed LESS over " + std::to_string(passed) + " texels instead of the unit the guest wrote 0.75 into");
            }
            std::puts("depth plane guest write during store test passed");
            return 0;
        }

        if (argc == 2 && std::string_view(argv[1]) == "--cpu-store-after-idle-flush") {
            Fill(plane, 1.0f);
            Require(draw(depth, writeHalf) == PlaneTexels, "the draw writing depth 0.5 before the idle flush did not cover the plane");
            const auto before = AgcDriver::Graphics::DepthPlaneStoreCounts();
            {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                AgcDriver::Graphics::StorageTexture::FlushAllPending("idle");
            }
            Require(Since(before).units != 0, "the idle flush stored no depth unit");
            Fill(plane, 0.25f);
            device->WaitIdle();
            for (std::size_t unit = 0; unit < Units; ++unit) RequireUnit(plane, unit, 0.25f, UnitTexels, "a CPU store made after the idle flush returned was overwritten by its depth plane store");
            std::puts("depth plane CPU store after idle flush test passed");
            return 0;
        }

        if (argc == 2 && std::string_view(argv[1]) == "--partially-unmapped-plane") {
            Fill(plane, 1.0f);
            Require(draw(depth, writeHalf) == PlaneTexels, "the draw writing depth 0.5 before a partial unmap did not cover the plane");
            {
                GuestAllocations::Mutation mutation;
                mutation.Unmap(plane, Block, [](const void*, std::size_t, const void*, bool) {});
                mutation.Add(plane, Block, true, true, true);
            }
            FillUnit(plane, 0, 0.75f);
            auto before = AgcDriver::Graphics::DepthPlaneStoreCounts();
            Require(!AgcDriver::Graphics::FlushDepthPlanes(base, PlaneBytes).empty(), "a read of a plane whose first unit was unmapped and mapped again stored none of its other units");
            device->WaitIdle();
            Require(Since(before).units == Units - 1u, "a read of a plane whose first unit was unmapped and mapped again did not store exactly its other units");
            RequireUnit(plane, 0, 0.75f, UnitTexels, "after a read of a plane whose first unit was unmapped and mapped again, that unit");
            for (std::size_t unit = 1; unit < Units; ++unit) RequireUnit(plane, unit, 0.5f, Texels(unit), "after a read of a plane whose first unit was unmapped and mapped again, a unit that was not unmapped");
            std::puts("depth plane partial store tests passed (partially unmapped plane)");
            return 0;
        }

        if (argc == 2 && std::string_view(argv[1]) == "--unmapped-plane-fill") {
            Fill(plane, 1.0f);
            Require(draw(depth, writeHalf) == PlaneTexels, "the draw writing depth 0.5 before a pending depth fill did not cover the plane");
            AgcDriver::Graphics::NoteDepthMetadataFill(base, PlaneBytes, 0x3e800000u);
            {
                GuestAllocations::Mutation mutation;
                mutation.Remove(blocks);
                mutation.Add(blocks, Block + PlaneBytes, true, true, true);
            }
            FillUnit(plane, 0, 0.75f);
            auto before = AgcDriver::Graphics::DepthPlaneStoreCounts();
            Require(AgcDriver::Graphics::FlushDepthPlanes(base, PlaneBytes).empty(), "a read of a plane unmapped and mapped again after a depth fill stored the fill recorded before the unmap");
            device->WaitIdle();
            Require(Since(before).stores == 0, "a read of a plane unmapped and mapped again after a depth fill counted a store");
            RequireUnit(plane, 0, 0.75f, UnitTexels, "after a read of a plane unmapped and mapped again after a depth fill, the unit the CPU wrote");
            for (std::size_t unit = 1; unit < Units; ++unit) RequireUnit(plane, unit, 1.0f, UnitTexels, "after a read of a plane unmapped and mapped again after a depth fill, a unit the CPU did not write");
            std::puts("depth plane partial store tests passed (unmapped plane with a pending fill)");
            return 0;
        }

        if (argc == 2 && std::string_view(argv[1]) == "--unmapped-plane") {
            Fill(plane, 1.0f);
            Require(draw(depth, writeHalf) == PlaneTexels, "the draw writing depth 0.5 before the unmap did not cover the plane");
            Require(AgcDriver::Graphics::DepthPlanesStale(), "the draw writing depth before the unmap left the plane unregistered");
            {
                GuestAllocations::Mutation mutation;
                mutation.Remove(blocks);
                mutation.Add(blocks, Block + PlaneBytes, true, true, true);
            }
            FillUnit(plane, 0, 0.75f);
            auto before = AgcDriver::Graphics::DepthPlaneStoreCounts();
            Require(AgcDriver::Graphics::FlushDepthPlanes(base, PlaneBytes).empty(), "a read of a plane unmapped and mapped again stored the results drawn before the unmap");
            device->WaitIdle();
            Require(Since(before).stores == 0, "a read of a plane unmapped and mapped again counted a store");
            RequireUnit(plane, 0, 0.75f, UnitTexels, "after a read of a plane unmapped and mapped again, the unit the CPU wrote");
            for (std::size_t unit = 1; unit < Units; ++unit) RequireUnit(plane, unit, 1.0f, UnitTexels, "after a read of a plane unmapped and mapped again, a unit the CPU did not write");
            Require(draw(depth, writeHalf) == PlaneTexels, "the draw writing depth 0.5 after the unmap did not cover the plane");
            before = AgcDriver::Graphics::DepthPlaneStoreCounts();
            Require(!AgcDriver::Graphics::FlushDepthPlanes(base, PlaneBytes).empty(), "a read of the plane drawn after the unmap stored nothing");
            device->WaitIdle();
            Require(Since(before).units == Units, "a read of the plane drawn after the unmap did not store every unit");
            for (std::size_t unit = 0; unit < Units; ++unit) RequireUnit(plane, unit, 0.5f, Texels(unit), "after a read of the plane drawn after the unmap");
            std::puts("depth plane partial store tests passed (unmapped plane)");
            return 0;
        }

        Fill(plane, 1.0f);
        Require(draw(depth, writeHalf) == PlaneTexels, "the draw writing depth 0.5 did not cover the plane");
        Require(AgcDriver::Graphics::DepthPlanesStale(), "the draw writing depth left the plane unregistered");
        auto before = AgcDriver::Graphics::DepthPlaneStoreCounts();
        const auto first = ReadStart(*device, base);
        auto stored = Since(before);
        Require(first.size() == 1 && first[0].first == base && first[0].second == Block, "a read ending 3 KiB into the stale plane did not store exactly its first 64 KiB unit");
        Require(stored.stores == 1 && stored.units == 1 && stored.bytes == Block, "a read ending 3 KiB into the stale plane did not count one store of one unit");
        RequireUnit(plane, 0, 0.5f, UnitTexels, "after a read of the first unit");
        for (std::size_t unit = 1; unit < Units; ++unit) RequireUnit(plane, unit, 1.0f, UnitTexels, "after a read of the first unit, a unit it does not overlap");
        Require(AgcDriver::Graphics::DepthPlanesStale(), "a store of one unit left no stale plane");

        before = AgcDriver::Graphics::DepthPlaneStoreCounts();
        Require(ReadStart(*device, base).empty(), "the same read again stored the first unit again");
        stored = Since(before);
        Require(stored.stores == 0 && stored.units == 0 && stored.bytes == 0, "the same read again counted a store");

        before = AgcDriver::Graphics::DepthPlaneStoreCounts();
        const auto rest = AgcDriver::Graphics::FlushDepthPlanes(base, PlaneBytes);
        device->WaitIdle();
        stored = Since(before);
        Require(rest.size() == 1 && rest[0].first == base + Block && rest[0].second == PlaneBytes - Block, "a read of the whole plane did not store the five units still stale");
        Require(stored.stores == 1 && stored.units == Units - 1u && stored.bytes == PlaneBytes - Block, "a read of the whole plane did not count one store of five units");
        for (std::size_t unit = 0; unit < Units; ++unit) RequireUnit(plane, unit, 0.5f, Texels(unit), "after a read of the whole plane");
        for (std::size_t unit = 3; unit < Units; ++unit) RequireUnit(plane, unit, 1.0f, UnitTexels - EdgeTexels, "after a read of the whole plane, the padding below the last row");
        Require(!AgcDriver::Graphics::DepthPlanesStale(), "a read of the whole plane left it stale");

        Fill(plane, 1.0f);
        Require(draw(depth, writeHalf) == PlaneTexels, "the draw writing depth 0.5 before a reset flush did not cover the plane");
        const auto owned = AgcDriver::Graphics::GpuOwnedRanges(base, PlaneBytes);
        Require(std::ranges::any_of(owned, [&](const auto& range) { return range.first <= base && base < range.first + range.second; }), "a stale depth plane is not among the GPU-owned ranges a reset compares");
        std::exception_ptr failure;
        AgcDriverFlushGuestMemory_nid_no_patch(base, PlaneBytes, &failure);
        if (failure) std::rethrow_exception(failure);
        device->WaitIdle();
        Require(AgcDriver::Graphics::ResidentOwnersOver(base, PlaneBytes, true) == 0, "a reset flush left the drawn depth plane newer on the GPU");
        for (std::size_t unit = 0; unit < Units; ++unit) RequireUnit(plane, unit, 0.5f, Texels(unit), "after a reset flush");

        if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(base, PlaneBytes)) {
            std::puts("guest memory is not write-watched here: guest writes into a partly stored plane are not exercised");
        } else {
            Fill(plane, 1.0f);
            Require(draw(depth, writeHalf) == PlaneTexels, "the draw writing depth 0.5 over the reloaded plane did not cover it");
            Require(!ReadStart(*device, base).empty(), "a read of the first unit of the drawn plane stored nothing");
            FillUnit(plane, 4, 0.75f);
            draw(depth, {.depthTest = false});
            before = AgcDriver::Graphics::DepthPlaneStoreCounts();
            Require(!AgcDriver::Graphics::FlushDepthPlanes(base, PlaneBytes).empty(), "a read of the whole plane after a guest write into unit 4 stored nothing");
            device->WaitIdle();
            stored = Since(before);
            Require(stored.units == 4 && stored.bytes == 4u * Block, "a read of the whole plane after a guest write into unit 4 did not store the four units still stale");
            for (const std::size_t unit : {0u, 1u, 2u, 3u, 5u}) RequireUnit(plane, unit, 0.5f, Texels(unit), "a guest write into unit 4 after unit 0 was stored, then a read of the whole plane");
            RequireUnit(plane, 4, 0.75f, UnitTexels, "a guest write into unit 4 after unit 0 was stored, then a read of the whole plane, the written unit");
            Require(draw(depth, {.minDepth = 0.6f, .maxDepth = 0.6f}) == EdgeTexels, "a draw at depth 0.6 did not pass LESS exactly over the unit the guest wrote 0.75 into");

            Fill(plane, 1.0f);
            Require(draw(depth, writeHalf) == PlaneTexels, "the draw writing depth 0.5 before a guest write and an unmatched view did not cover the plane");
            Require(!ReadStart(*device, base).empty(), "a read of the first unit before a guest write and an unmatched view stored nothing");
            FillUnit(plane, 2, 0.75f);
            const std::array<std::uint32_t, 8> words{0, 0, 0, 0, PlaneWidth, PlaneHeight, 1, 0};
            AgcDriver::Graphics::GuestTextureResource levels{};
            levels.baseAddress = base;
            levels.width = PlaneWidth;
            levels.height = PlaneHeight;
            levels.mipCount = 2;
            levels.lastLevel = 1;
            levels.dimension = AgcDriver::Graphics::TextureDimension::k2D;
            levels.tileMode = AgcDriver::Graphics::TextureTileMode::kZ64KBX;
            levels.format = 22;
            Require(AgcDriver::Graphics::DepthSurfaceTexture(AgcDriver::VulkanDeviceTestAccess::ContextOf(*device), words, levels, {}) == nullptr, "a view with two levels of a plane the guest wrote was served by the depth surface");
            device->WaitIdle();
            Require(!AgcDriver::Graphics::DepthSurfaceAt(base), "a view with two levels of a plane the guest wrote left the depth surface live");
            for (const std::size_t unit : {0u, 1u, 3u, 4u, 5u}) RequireUnit(plane, unit, 0.5f, Texels(unit), "the retire of a partly stored plane the guest wrote into");
            RequireUnit(plane, 2, 0.75f, UnitTexels, "the retire of a partly stored plane the guest wrote into, the written unit");
        }

        Fill(plane, 1.0f);
        Require(draw(depth, writeHalf) == PlaneTexels, "the draw writing depth 0.5 under a later color target did not cover the plane");
        Require(!ReadStart(*device, base).empty(), "a read of the first unit before a color target stored nothing");
        auto* smallPlane = AllocateBlocks(Block, true);
        const Surface smallDepth{reinterpret_cast<std::uintptr_t>(smallPlane), 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, swizzle};
        const std::span<std::byte> overLastUnit(reinterpret_cast<std::byte*>(plane + 5u * UnitTexels), SmallColorBytes);
        Draw(*device, shaders, smallDepth, {.depthTest = false}, SmallExtent, overLastUnit);
        Require(!AgcDriver::Graphics::DepthSurfaceAt(base), "a color target over the last unit left the depth surface live");
        for (std::size_t unit = 0; unit < 5u; ++unit) RequireUnit(plane, unit, 0.5f, Texels(unit), "a color target over the last unit of a partly stored plane");

        auto* looseBlocks = static_cast<std::byte*>(AllocateBlocks(Block + PlaneBytes, false));
        auto* loose = reinterpret_cast<float*>(looseBlocks + Block);
        const auto looseBase = reinterpret_cast<std::uintptr_t>(loose);
        if (AgcDriver::GuestMemory::Watched(looseBase, PlaneBytes)) {
            std::puts("memory outside the guest arena is write-watched here: a partial store over unwatched memory is not exercised");
        } else {
            const Surface unwatched{looseBase, 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, swizzle};
            Fill(loose, 1.0f);
            Require(draw(unwatched, writeHalf) == PlaneTexels, "the draw writing depth 0.5 into an unwatched plane did not cover it");
            before = AgcDriver::Graphics::DepthPlaneStoreCounts();
            Require(ReadStart(*device, looseBase).size() == 1, "a read of the first unit of an unwatched plane did not store it");
            stored = Since(before);
            Require(stored.units == 1 && stored.bytes == Block, "a read of the first unit of an unwatched plane did not count one unit");
            RequireUnit(loose, 0, 0.5f, UnitTexels, "unwatched plane after a read of the first unit");
            for (std::size_t unit = 1; unit < Units; ++unit) RequireUnit(loose, unit, 1.0f, UnitTexels, "unwatched plane after a read of the first unit, a unit it does not overlap");
            Require(draw(unwatched, {.minDepth = 0.6f, .maxDepth = 0.6f}) == 0u, "a draw at depth 0.6 passed LESS over unwatched units still holding depth 0.5 on the GPU");
        }

        auto* arrayBlocks = static_cast<std::byte*>(AllocateBlocks(3u * PlaneBytes, true));
        auto* layerPlane = reinterpret_cast<float*>(arrayBlocks + PlaneBytes);
        AgcDriver::Graphics::GuestTextureResource array{};
        array.baseAddress = reinterpret_cast<std::uintptr_t>(arrayBlocks);
        array.width = PlaneWidth;
        array.height = PlaneHeight;
        array.depthOrLastArray = 2;
        array.mipCount = 1;
        array.tileMode = AgcDriver::Graphics::TextureTileMode::kR64KBX;
        array.dimension = AgcDriver::Graphics::TextureDimension::k2DArray;
        array.format = 22;
        array.dstSelX = 4;
        array.dstSelY = 5;
        array.dstSelZ = 6;
        array.dstSelW = 7;
        Require(AgcDriver::Graphics::DescribeSurface(array).layerBytes == PlaneBytes, "a layer of the 384x200 R32 array is not six 64 KiB tiles");
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        const auto lookup = [&](std::uint32_t first, std::uint32_t count) {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            return AgcDriver::Graphics::CachedStorageLayers(context, array, first, count);
        };
        Fill(layerPlane, 1.0f);
        const auto arrayImage = lookup(0, 1);
        device->WaitIdle();
        const auto provedBefore = AgcDriver::Graphics::StorageTexture::RefreshesProved();
        Require(lookup(0, 1) == arrayImage && lookup(0, 1) == arrayImage, "a lookup of the first layer of an unchanged array replaced its cached image");
        if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(array.baseAddress, 3u * PlaneBytes)) {
            std::puts("guest memory is not write-watched here: lookups of array layers through a refresh proof are not exercised");
        } else {
            Require(AgcDriver::Graphics::StorageTexture::RefreshesProved() != provedBefore, "repeated lookups of the first layer of an unchanged array proved no refresh");
        }
        const Surface layerDepth{reinterpret_cast<std::uintptr_t>(layerPlane), 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, swizzle};
        Require(draw(layerDepth, writeHalf) == PlaneTexels, "the draw writing depth 0.5 over the second layer of an array did not cover the plane");
        before = AgcDriver::Graphics::DepthPlaneStoreCounts();
        Require(lookup(0, 1) == arrayImage, "a depth draw over the second layer of an array replaced the array's cached image");
        device->WaitIdle();
        stored = Since(before);
        Require(stored.stores == 0, "a lookup of the first layer of an array stored the depth plane over its second layer");
        for (std::size_t unit = 0; unit < Units; ++unit) RequireUnit(layerPlane, unit, 1.0f, UnitTexels, "a lookup of the first layer of an array, the depth plane over its second layer");
        Require(AgcDriver::Graphics::DepthPlanesStale(), "a lookup of the first layer of an array left no stale plane");

        before = AgcDriver::Graphics::DepthPlaneStoreCounts();
        static_cast<void>(lookup(0, 2));
        device->WaitIdle();
        stored = Since(before);
        Require(stored.stores == 1 && stored.units == Units, "a lookup of the first two layers of a three-layer array did not store the depth plane over its second layer");
        for (std::size_t unit = 0; unit < Units; ++unit) RequireUnit(layerPlane, unit, 0.5f, Texels(unit), "a lookup of the first two layers of a three-layer array, the depth plane over its second layer");

        Require(draw(layerDepth, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.25f, .maxDepth = 0.25f}) == PlaneTexels, "the draw writing depth 0.25 over the second layer of an array did not cover the plane");
        before = AgcDriver::Graphics::DepthPlaneStoreCounts();
        static_cast<void>(lookup(0, 3));
        device->WaitIdle();
        stored = Since(before);
        Require(stored.stores == 1 && stored.units == Units, "a lookup of every layer of an array did not store the depth plane over its second layer");
        for (std::size_t unit = 0; unit < Units; ++unit) RequireUnit(layerPlane, unit, 0.25f, Texels(unit), "a lookup of every layer of an array, the depth plane over its second layer");
        const auto passes = AgcDriver::Graphics::DepthTransferPassCount();
        Require(!passesOff || passes == 0, "depth plane transfers ran in shader passes with the passes forced off");
        Require(passesOff || !device->graphicsContext().pushDescriptors || passes > 0, "the device enables VK_KHR_push_descriptor but no depth plane transfer ran in shader passes");
        if (!passesOff && passes == 0) std::puts("depth transfer passes not exercised: the device lacks VK_KHR_push_descriptor");
        const auto direct = AgcDriver::Graphics::DirectDepthCopyCount();
        Require(!forcedOff || direct == 0, "depth plane copies went directly with the buffer path forced");
        Require(forcedOff || !passesOff || !device->graphicsContext().maintenance8 || direct > 0, "the device enables VK_KHR_maintenance8 but no depth plane copy went directly");
        if (!forcedOff && passesOff && direct == 0) std::puts("direct depth copies not exercised: the device lacks VK_KHR_maintenance8 or no storage format pairs with the depth plane");
        const auto uploads = AgcDriver::Graphics::DepthUploadCount();
        Require(!uploadImage || uploads > 0, "no depth plane load went through the upload image with it forced");
        std::printf("depth plane partial store tests passed (%s, %llu shader passes, %llu direct depth copies, %llu upload image loads)\n", forcedOff ? "buffer path" : passesOff ? "image copies" : "default path", static_cast<unsigned long long>(passes), static_cast<unsigned long long>(direct), static_cast<unsigned long long>(uploads));
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
