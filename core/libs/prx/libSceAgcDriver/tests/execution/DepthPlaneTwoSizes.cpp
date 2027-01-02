#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "DepthFastClearHarness.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::ColorTargetLayout;
using AgcDriver::Graphics::ColorTileMode;
using DepthFastClearHarness::Require;
using DepthFastClearHarness::Surface;

constexpr std::size_t Unit = 65536;
constexpr std::size_t Units = 4;
constexpr std::uint32_t MaxTexels = 512u * 256u;
constexpr float Start = 0.125f;
constexpr float Near = 0.25f;
constexpr float Between = 0.375f;
constexpr float Far = 0.75f;
alignas(256) std::array<std::byte, MaxTexels * 4u> Pixels{};

struct PlaneFormat {
    VkFormat format;
    VkFormat withStencil;
    std::uint32_t bytes;
    VkExtent2D block;
    std::string name;

    std::array<std::byte, 4> Encode(float depth) const {
        std::array<std::byte, 4> texel{};
        const auto unorm = static_cast<std::uint16_t>(depth * 65535.0f + 0.5f);
        if (bytes == 2u) std::memcpy(texel.data(), &unorm, 2u);
        else std::memcpy(texel.data(), &depth, 4u);
        return texel;
    }

    float Decode(const std::byte* texel) const {
        std::uint16_t unorm = 0;
        float depth = 0.0f;
        if (bytes == 2u) std::memcpy(&unorm, texel, 2u);
        else std::memcpy(&depth, texel, 4u);
        return bytes == 2u ? static_cast<float>(unorm) / 65535.0f : depth;
    }
};

std::byte* AllocateWatched(std::size_t bytes) {
#ifdef _WIN32
    void* block = GuestArena::GuestArenaAllocate_nid_postfix(bytes, Unit);
    GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
    void* raw = mmap(nullptr, bytes + Unit, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(raw != MAP_FAILED, "cannot map the depth plane");
    const auto begin = reinterpret_cast<std::uintptr_t>(raw);
    const auto aligned = (begin + Unit - 1) & ~static_cast<std::uintptr_t>(Unit - 1);
    if (aligned != begin) munmap(raw, aligned - begin);
    if (aligned + bytes != begin + bytes + Unit) munmap(reinterpret_cast<void*>(aligned + bytes), begin + Unit - aligned);
    void* block = reinterpret_cast<void*>(aligned);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
#endif
    GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    return static_cast<std::byte*>(block);
}

class SharedPlane {
public:
    SharedPlane(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const PlaneFormat& format)
        : device(device), shaders(shaders), format(format), memory(AllocateWatched(Units * Unit)), stencils{AllocateWatched(Units * Unit), AllocateWatched(Units * Unit)}, htile(AllocateWatched(DepthFastClearHarness::HtileBytes)), expected(Units * Unit) {
        std::memset(htile, 0xff, DepthFastClearHarness::HtileBytes);
        Write(Start);
    }

    void Fill(float depth) {
        Write(depth);
        std::uint32_t pattern = 0;
        std::memcpy(&pattern, expected.data(), sizeof(pattern));
        AgcDriver::Graphics::NoteDepthMetadataFill(reinterpret_cast<std::uintptr_t>(memory), Units * Unit, pattern);
    }

    void ClearHtile() {
        const auto texel = format.Encode(1.0f);
        for (std::size_t at = 0; at < expected.size(); at += format.bytes) std::memcpy(expected.data() + at, texel.data(), format.bytes);
        AgcDriver::Graphics::NoteDepthMetadataFill(reinterpret_cast<std::uintptr_t>(htile), DepthFastClearHarness::HtileBytes, 0u);
    }

    void FillStencil(std::size_t stencil) {
        auto* const plane = stencils.at(stencil - 1);
        std::memset(plane, 0, Units * Unit);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        AgcDriver::Graphics::NoteDepthMetadataFill(reinterpret_cast<std::uintptr_t>(plane), Units * Unit, 0u);
    }

    const std::string& Name() const { return format.name; }
    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(memory); }
    std::uint64_t StencilAddress(std::size_t stencil) const { return reinterpret_cast<std::uintptr_t>(stencils.at(stencil - 1)); }
    VkDevice Device() const { return device.Device(); }

    VkExtent2D Blocks(std::uint32_t across, std::uint32_t down) const { return {format.block.width * across, format.block.height * down}; }

    void Draw(VkExtent2D extent, const VkRect2D& rect, float depth, std::size_t stencil = 0, bool useHtile = false) {
        const auto covered = Submit(extent, stencil, useHtile, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = depth, .maxDepth = depth, .scissor = rect});
        Require(covered == rect.extent.width * rect.extent.height, "a draw into the " + format.name + " plane did not cover its rectangle");
        const auto layout = Layout(extent);
        auto texels = Texels(extent);
        const auto texel = format.Encode(depth);
        for (std::uint32_t y = 0; y < rect.extent.height; ++y) {
            for (std::uint32_t x = 0; x < rect.extent.width; ++x) std::memcpy(texels.data() + (static_cast<std::size_t>(rect.offset.y + y) * extent.width + rect.offset.x + x) * format.bytes, texel.data(), format.bytes);
        }
        layout.Tile(texels, std::span(expected).first(layout.Bytes()));
    }

    void ExpectDepth(VkExtent2D extent, const std::string& when, std::size_t stencil = 0) {
        const auto texels = Texels(extent);
        std::uint32_t behind = 0;
        for (std::size_t at = 0; at < texels.size(); at += format.bytes) behind += format.Decode(texels.data() + at) > 0.5f ? 1u : 0u;
        const auto passed = Submit(extent, stencil, false, {});
        Require(passed == behind, std::to_string(passed) + " texels of the " + std::to_string(extent.width) + "x" + std::to_string(extent.height) + " target of the " + format.name + " plane lie behind depth 0.5 " + when + ", expected " + std::to_string(behind));
    }

    void ExpectStored(const std::string& when) {
        AgcDriver::Graphics::FlushDepthPlanes(reinterpret_cast<std::uintptr_t>(memory), Units * Unit);
        device.WaitIdle();
        AgcDriver::GuestMemory::BumpCollectEpoch();
        std::size_t wrong = 0;
        for (std::size_t at = 0; at < expected.size(); at += format.bytes) wrong += std::memcmp(memory + at, expected.data() + at, format.bytes) != 0 ? 1u : 0u;
        Require(wrong == 0u, std::to_string(wrong) + " of " + std::to_string(expected.size() / format.bytes) + " texels in the memory of the " + format.name + " plane are wrong " + when);
    }

private:
    void Write(float depth) {
        const auto texel = format.Encode(depth);
        for (std::size_t at = 0; at < expected.size(); at += format.bytes) std::memcpy(expected.data() + at, texel.data(), format.bytes);
        std::memcpy(memory, expected.data(), expected.size());
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    ColorTargetLayout Layout(VkExtent2D extent) const { return {extent.width, extent.height, ColorTileMode::Z64KBX, format.bytes, 0u}; }

    std::vector<std::byte> Texels(VkExtent2D extent) const {
        const auto layout = Layout(extent);
        std::vector<std::byte> texels(static_cast<std::size_t>(extent.width) * extent.height * format.bytes);
        layout.Detile(std::span(expected).first(layout.Bytes()), texels);
        return texels;
    }

    std::uint32_t Submit(VkExtent2D extent, std::size_t stencil, bool useHtile, const DepthFastClearHarness::DrawOptions& options) {
        const Surface surface{reinterpret_cast<std::uintptr_t>(memory), stencil == 0 ? 0 : reinterpret_cast<std::uintptr_t>(stencils.at(stencil - 1)), useHtile ? reinterpret_cast<std::uintptr_t>(htile) : 0, false, stencil == 0 ? format.format : format.withStencil, 0, 0, 24u};
        return DepthFastClearHarness::Draw(device, shaders, surface, options, extent, std::span(Pixels).first(static_cast<std::size_t>(extent.width) * extent.height * 4u));
    }

    AgcDriver::VulkanDevice& device;
    const DepthFastClearHarness::Shaders& shaders;
    const PlaneFormat& format;
    std::byte* memory;
    std::array<std::byte*, 2> stencils;
    std::byte* htile;
    std::vector<std::byte> expected;
};

VkRect2D All(VkExtent2D extent) {
    return {{0, 0}, extent};
}

VkRect2D LeftHalf(VkExtent2D extent) {
    return {{0, 0}, {extent.width / 2u, extent.height}};
}

VkRect2D RightHalf(VkExtent2D extent) {
    return {{static_cast<std::int32_t>(extent.width / 2u), 0}, {extent.width / 2u, extent.height}};
}

VkRect2D Middle(VkExtent2D extent) {
    return {{static_cast<std::int32_t>(extent.width / 4u), static_cast<std::int32_t>(extent.height / 4u)}, {extent.width / 2u, extent.height / 2u}};
}

void TestSmallerOverLarger(SharedPlane plane) {
    const auto large = plane.Blocks(2, 2);
    const auto small = plane.Blocks(1, 1);
    plane.Draw(large, All(large), Near);
    const auto before = AgcDriver::Graphics::DepthPlaneStoreCounts();
    plane.Draw(small, LeftHalf(small), Far);
    const auto after = AgcDriver::Graphics::DepthPlaneStoreCounts();
    Require(after.stores - before.stores == 1u && after.units - before.units == 1u && after.bytes - before.bytes == Unit,
            "handing a " + plane.Name() + " plane to a smaller target stored units outside the smaller target");
    plane.ExpectDepth(small, "after a draw into its left half behind a draw into a larger target");
    plane.ExpectStored("after a draw into a larger target and one into a smaller target");
}

void TestWideToNarrowStencilless(SharedPlane plane) {
    const auto wide = plane.Blocks(2, 1);
    const auto small = plane.Blocks(1, 1);
    plane.Draw(wide, All(wide), Near);
    const auto before = AgcDriver::Graphics::DepthPlaneStoreCounts();
    plane.Draw(small, All(small), Far);
    const auto after = AgcDriver::Graphics::DepthPlaneStoreCounts();
    Require(after.stores - before.stores == 1u && after.units - before.units == 1u && after.bytes - before.bytes == Unit,
            "a stencil-less " + plane.Name() + " handover from 2x1 to 1x1 blocks did not defer the non-overlapping unit");
    plane.ExpectStored("after a stencil-less 2x1 to 1x1 handover");
}

void TestLargerOverSmaller(SharedPlane plane) {
    const auto large = plane.Blocks(2, 2);
    const auto small = plane.Blocks(1, 1);
    plane.Draw(small, All(small), Far);
    plane.Draw(large, Middle(large), Near);
    plane.ExpectDepth(large, "after a draw into its middle behind a draw into a smaller target");
    plane.ExpectStored("after a draw into a smaller target and one into a larger target");
}

void TestBackAndForth(SharedPlane plane) {
    const auto large = plane.Blocks(2, 2);
    const auto wide = plane.Blocks(2, 1);
    plane.Draw(large, All(large), Near);
    plane.Draw(wide, LeftHalf(wide), Far);
    plane.Draw(large, Middle(large), Far);
    plane.ExpectDepth(large, "after draws into a larger, a smaller and the larger target");
    plane.ExpectDepth(wide, "after draws into a larger, a smaller and the larger target");
    plane.ExpectStored("after draws into a larger, a smaller and the larger target");
    plane.Draw(wide, Middle(wide), Near);
    plane.Draw(large, LeftHalf(large), Far);
    plane.Draw(wide, {{0, 0}, {64, 64}}, Near);
    plane.ExpectStored("after three more draws that change the target's size");
    plane.ExpectDepth(large, "after three more draws that change the target's size");
}

void TestFillBetweenSizes(SharedPlane plane) {
    const auto whole = plane.Blocks(2, 2);
    const VkExtent2D shorter{whole.width, whole.height - 1u};
    plane.Draw(whole, All(whole), Near, 1);
    plane.Draw(shorter, All(shorter), Between, 2);
    plane.ExpectStored("after draws into two targets with their own stencil planes");
    plane.Fill(Far);
    plane.Draw(shorter, LeftHalf(shorter), Near, 2);
    plane.ExpectDepth(whole, "after a fill of the plane and a draw into a shorter target", 1);
    plane.Draw(whole, Middle(whole), Between, 1);
    plane.ExpectStored("after a fill of the plane and draws into two targets");
}

void TestHtileClearAfterPartialStore(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const PlaneFormat& format, std::size_t unit) {
    SharedPlane plane{device, shaders, format};
    const auto large = plane.Blocks(2, 2);
    const auto small = plane.Blocks(1, 1);
    plane.Draw(large, All(large), Near, 0, true);
    AgcDriver::Graphics::FlushDepthPlanes(plane.Address() + unit * Unit, Unit);
    plane.ClearHtile();
    plane.Draw(small, All(small), Between, 0, false);
    plane.ExpectStored("after storing unit " + std::to_string(unit) + ", clearing through HTILE, and drawing a smaller target");
}

void TestPartialStoreBeforeSmallerTarget(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const PlaneFormat& format) {
    SharedPlane plane{device, shaders, format};
    const auto large = plane.Blocks(2, 2);
    const auto small = plane.Blocks(1, 1);
    plane.Draw(large, All(large), Near);
    AgcDriver::Graphics::FlushDepthPlanes(plane.Address(), Unit);
    plane.Draw(small, LeftHalf(small), Far);
    plane.ExpectStored("after storing the first unit and drawing half of a smaller target");
}

void TestHtileClearWhileDisplaced(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const PlaneFormat& format, bool smallFirst, bool handoverAfter, std::optional<std::uint64_t> partialFlushOffset = std::nullopt) {
    SharedPlane plane{device, shaders, format};
    const auto large = plane.Blocks(2, 2);
    const auto small = plane.Blocks(1, 1);
    if (smallFirst) plane.Draw(small, All(small), Near, 0, true);
    plane.Draw(large, All(large), Near, 0, true);
    plane.Draw(small, All(small), Far, 0, true);
    plane.ClearHtile();
    plane.Draw(small, All(small), Between, 0, true);
    if (handoverAfter) {
        const auto wide = plane.Blocks(2, 1);
        plane.Draw(wide, RightHalf(wide), Near, 0, true);
    }
    if (partialFlushOffset.has_value()) AgcDriver::Graphics::FlushDepthPlanes(plane.Address() + *partialFlushOffset, Unit);
    const std::string order = smallFirst ? "small-first" : "large-first";
    const std::string partialSuffix = partialFlushOffset.has_value() ? " after a partial flush of unit " + std::to_string(*partialFlushOffset / Unit) : "";
    const std::string suffix = std::string(handoverAfter ? " and a handover to a third target" : "") + partialSuffix;
    plane.ExpectStored("after a clear and a draw into the smaller target while the larger one is displaced (" + order + ")" + suffix);
}

void TestStencilFillWhileDisplaced(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const PlaneFormat& format, bool smallFirst) {
    SharedPlane plane{device, shaders, format};
    const auto large = plane.Blocks(2, 2);
    const auto small = plane.Blocks(1, 1);
    if (smallFirst) plane.Draw(small, All(small), Near, 1, true);
    plane.Draw(large, All(large), Near, 1, true);
    plane.Draw(small, All(small), Far, 1, true);
    plane.ClearHtile();
    plane.Draw(small, All(small), Between, 1, true);
    plane.FillStencil(1);
    plane.ExpectStored(std::string("after a clear, a draw into the smaller target and a fill of only the stencil plane while the larger one is displaced (") + (smallFirst ? "small-first" : "large-first") + ")");
}

void TestStencilWriteWhileDisplaced(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const PlaneFormat& format) {
    SharedPlane plane{device, shaders, format};
    const auto large = plane.Blocks(2, 2);
    const auto small = plane.Blocks(1, 1);
    plane.Draw(large, All(large), Near, 1);
    plane.ExpectDepth(small, "before a write of the stencil plane", 1);
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> written{{{plane.StencilAddress(1), plane.StencilAddress(1) + Units * Unit}}};
    AgcDriver::Graphics::RetireCoveredDepthSurfaces(plane.Device(), written, {});
    plane.ExpectStored("after a write of only the stencil plane while the larger target is displaced");
}

void TestDisplacedExtentAndRelease(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const PlaneFormat& format) {
    SharedPlane plane{device, shaders, format};
    const auto large = plane.Blocks(2, 2);
    const auto wide = plane.Blocks(2, 1);
    const auto small = plane.Blocks(1, 1);
    plane.Draw(large, All(large), Near);
    plane.Draw(wide, All(wide), Between);
    plane.Draw(small, All(small), Far);
    const auto extent = AgcDriver::Graphics::ActiveDepthExtent(plane.Device(), plane.Address());
    Require(extent.has_value() && extent->width == small.width && extent->height == small.height,
            "ActiveDepthExtent for " + format.name + " did not return the current small owner after a 2x2 -> 2x1 -> 1x1 handover");
    plane.ExpectStored("after a stencil-less 2x2 -> 2x1 -> 1x1 handover");
    const auto releasedBefore = AgcDriver::Graphics::DepthSurfacesReleased();
    SharedPlane other{device, shaders, format};
    other.Draw(small, All(small), Near);
    const auto releasedAfter = AgcDriver::Graphics::DepthSurfacesReleased();
    Require(releasedAfter >= releasedBefore + 2u,
            "displaced clean " + format.name + " surfaces were not released after FlushDepthPlanes (" + std::to_string(releasedAfter - releasedBefore) + " released)");
}

void TestHtileInsideLargerDepthTail(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const PlaneFormat& format) {
    auto* memory = AllocateWatched(Units * Unit);
    std::memset(memory, 0, Units * Unit);
    std::memset(memory + 2u * Unit, 0xff, DepthFastClearHarness::HtileBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto base = reinterpret_cast<std::uintptr_t>(memory);
    const auto htileAddr = base + 2u * Unit;
    const VkExtent2D large{format.block.width * 2u, format.block.height * 2u};
    const VkExtent2D small{format.block.width, format.block.height};
    const Surface smallSurface{base, 0, htileAddr, false, format.format, 0, 0, 24u};
    const Surface largeSurface{base, 0, 0, false, format.format, 0, 0, 24u};
    const auto first = DepthFastClearHarness::Draw(device, shaders, smallSurface, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = Near, .maxDepth = Near}, small, std::span(Pixels).first(static_cast<std::size_t>(small.width) * small.height * 4u));
    Require(first == small.width * small.height, "initial draw for " + format.name + " HTILE-in-tail test did not cover small target");
    const auto second = DepthFastClearHarness::Draw(device, shaders, largeSurface, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.0f, .maxDepth = 0.0f}, large, std::span(Pixels).first(static_cast<std::size_t>(large.width) * large.height * 4u));
    Require(second == large.width * large.height, "large draw for " + format.name + " HTILE-in-tail test did not cover large target");
    const auto passed = DepthFastClearHarness::Draw(device, shaders, smallSurface, {.depthTest = true, .depthWrite = false, .depthCompare = VK_COMPARE_OP_LESS, .minDepth = 0.5f, .maxDepth = 0.5f}, small, std::span(Pixels).first(static_cast<std::size_t>(small.width) * small.height * 4u));
    Require(passed == small.width * small.height, "storeBackClearedHtile did not flush overlapping stale " + format.name + " depth tail over HTILE (" + std::to_string(passed) + " passed)");
}

void TestStencilInsideLargerDepthTail(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const PlaneFormat& format) {
    auto* memory = AllocateWatched(Units * Unit);
    std::memset(memory, 0, Units * Unit);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto base = reinterpret_cast<std::uintptr_t>(memory);
    const auto stencilAddr = base + Unit;
    const VkExtent2D large{format.block.width * 2u, format.block.height * 2u};
    const VkExtent2D small{format.block.width, format.block.height};
    const Surface largeSurface{base, 0, 0, false, format.format, 0, 0, 24u};
    const Surface smallSurface{base, stencilAddr, 0, false, format.withStencil, 0, 0, 24u};
    const auto filled = DepthFastClearHarness::Draw(device, shaders, largeSurface, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 1.0f, .maxDepth = 1.0f}, large, std::span(Pixels).first(static_cast<std::size_t>(large.width) * large.height * 4u));
    Require(filled == large.width * large.height, "large draw for " + format.name + " stencil-in-tail test did not cover large target");
    const VkStencilOpState checkNonZero{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_NOT_EQUAL, 0xffu, 0x00u, 0u};
    const auto readNonZero = DepthFastClearHarness::Draw(device, shaders, smallSurface, {.depthTest = false, .depthWrite = false, .stencilTest = true, .stencil = checkNonZero}, small, std::span(Pixels).first(static_cast<std::size_t>(small.width) * small.height * 4u));
    Require(readNonZero > 0u, "bindSurface did not flush overlapping stale " + format.name + " depth tail before SyncStencilForDraw");
    const VkStencilOpState write5a{VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_REPLACE, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, 0x5au};
    const auto wrote = DepthFastClearHarness::Draw(device, shaders, smallSurface, {.depthTest = false, .depthWrite = false, .stencilTest = true, .stencil = write5a}, small, std::span(Pixels).first(static_cast<std::size_t>(small.width) * small.height * 4u));
    Require(wrote == small.width * small.height, "stencil write for " + format.name + " stencil-in-tail test did not cover small target");
    AgcDriver::Graphics::FlushDepthPlanes(base, Units * Unit);
    device.WaitIdle();
    const VkStencilOpState check5a{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL, 0xffu, 0x00u, 0x5au};
    const auto read5a = DepthFastClearHarness::Draw(device, shaders, smallSurface, {.depthTest = false, .depthWrite = false, .stencilTest = true, .stencil = check5a}, small, std::span(Pixels).first(static_cast<std::size_t>(small.width) * small.height * 4u));
    Require(read5a == small.width * small.height, "stale " + format.name + " depth tail overwrote stencil value 0x5a on FlushDepthPlanes (" + std::to_string(read5a) + " passed)");
}

void TestClearedStencilInsideLargerDepthTail(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const PlaneFormat& format) {
    auto* const memory = AllocateWatched(Units * Unit);
    auto* const ownDepth = AllocateWatched(Units * Unit);
    auto* const htile = AllocateWatched(DepthFastClearHarness::HtileBytes);
    std::memset(memory, 0, Units * Unit);
    std::memset(ownDepth, 0, Units * Unit);
    constexpr std::uint32_t ClearedHtile = 0xf0u;
    for (std::size_t at = 0; at < DepthFastClearHarness::HtileBytes; at += sizeof(ClearedHtile)) std::memcpy(htile + at, &ClearedHtile, sizeof(ClearedHtile));
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto base = reinterpret_cast<std::uintptr_t>(memory);
    const VkExtent2D large{format.block.width * 2u, format.block.height * 2u};
    const VkExtent2D small{128, 128};
    const Surface largeSurface{base, 0, 0, false, format.format, 0, 0, 24u};
    const Surface smallSurface{reinterpret_cast<std::uintptr_t>(ownDepth), base + Unit, reinterpret_cast<std::uintptr_t>(htile), true, format.withStencil, 0, 0, 24u};
    const auto filled = DepthFastClearHarness::Draw(device, shaders, largeSurface, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 1.0f, .maxDepth = 1.0f}, large, std::span(Pixels).first(static_cast<std::size_t>(large.width) * large.height * 4u));
    Require(filled == large.width * large.height, "large draw for " + format.name + " cleared-stencil-in-tail test did not cover large target");
    const VkStencilOpState clearedStencil{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL, 0xffu, 0x00u, 0u};
    const auto passed = DepthFastClearHarness::Draw(device, shaders, smallSurface, {.depthTest = false, .depthWrite = false, .stencilTest = true, .stencil = clearedStencil}, small, std::span(Pixels).first(static_cast<std::size_t>(small.width) * small.height * 4u));
    Require(passed == small.width * small.height, "the cleared stencil inside a larger " + format.name + " depth tail does not hold its clear value");
    AgcDriver::Graphics::FlushDepthPlanes(base, Units * Unit);
    device.WaitIdle();
    const auto texel = format.Encode(1.0f);
    std::size_t kept = 0;
    for (std::size_t at = Unit; at < 2u * Unit; at += format.bytes) kept += std::memcmp(memory + at, texel.data(), format.bytes) == 0 ? 1u : 0u;
    const auto expected = (Unit - std::size_t{small.width} * small.height) / format.bytes;
    Require(kept >= expected, "a cleared stencil plane inside a larger " + format.name + " depth tail kept " + std::to_string(kept) + " depth texels beside it, expected " + std::to_string(expected));
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto shaders = DepthFastClearHarness::Compile(*device);
        const std::array formats{PlaneFormat{VK_FORMAT_D32_SFLOAT, VK_FORMAT_D32_SFLOAT_S8_UINT, 4u, {128, 128}, "Z_32_FLOAT"}, PlaneFormat{VK_FORMAT_D16_UNORM, VK_FORMAT_D16_UNORM_S8_UINT, 2u, {256, 128}, "Z_16"}};
        for (const auto& format : formats) {
            TestSmallerOverLarger({*device, shaders, format});
            TestWideToNarrowStencilless({*device, shaders, format});
            TestLargerOverSmaller({*device, shaders, format});
            TestBackAndForth({*device, shaders, format});
            TestFillBetweenSizes({*device, shaders, format});
            TestHtileClearAfterPartialStore(*device, shaders, format, 3u);
            TestHtileClearAfterPartialStore(*device, shaders, format, 0u);
            TestPartialStoreBeforeSmallerTarget(*device, shaders, format);
            TestHtileClearWhileDisplaced(*device, shaders, format, true, false);
            TestHtileClearWhileDisplaced(*device, shaders, format, false, false);
            TestHtileClearWhileDisplaced(*device, shaders, format, true, true);
            TestHtileClearWhileDisplaced(*device, shaders, format, false, true);
            TestHtileClearWhileDisplaced(*device, shaders, format, true, false, std::uint64_t{0u});
            TestHtileClearWhileDisplaced(*device, shaders, format, false, false, std::uint64_t{0u});
            TestHtileClearWhileDisplaced(*device, shaders, format, true, false, Unit);
            TestHtileClearWhileDisplaced(*device, shaders, format, false, false, Unit);
            TestStencilFillWhileDisplaced(*device, shaders, format, false);
            TestStencilFillWhileDisplaced(*device, shaders, format, true);
            TestStencilWriteWhileDisplaced(*device, shaders, format);
            TestDisplacedExtentAndRelease(*device, shaders, format);
            TestHtileInsideLargerDepthTail(*device, shaders, format);
            TestStencilInsideLargerDepthTail(*device, shaders, format);
            TestClearedStencilInsideLargerDepthTail(*device, shaders, format);
        }
        std::puts("two target sizes on one depth plane passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
