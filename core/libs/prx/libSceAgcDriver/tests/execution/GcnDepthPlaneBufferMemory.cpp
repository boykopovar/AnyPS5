#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MapImportGate.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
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
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::TextureTileMode;
using DepthFastClearHarness::Compile;
using DepthFastClearHarness::Draw;
using DepthFastClearHarness::Require;
using DepthFastClearHarness::Surface;

constexpr std::size_t Block = 1u << 20u;
constexpr std::uint32_t Format32Float = 22;
constexpr std::array<TextureTileMode, 2> Modes{TextureTileMode::kGcnDepth2D64, TextureTileMode::kGcnDepth2D256};

alignas(256) std::array<std::byte, 512u * 512u * 4u> Pixels{};

void* AllocateWatched(std::size_t bytes, bool watched = true) {
#ifdef _WIN32
    static_cast<void>(watched);
    void* block = GuestArena::GuestArenaAllocate_nid_postfix(bytes, 65536);
    GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
    constexpr std::size_t alignment = 65536;
    void* raw = mmap(nullptr, bytes + alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(raw != MAP_FAILED, "cannot map the depth plane block");
    const auto begin = reinterpret_cast<std::uintptr_t>(raw);
    const auto aligned = (begin + alignment - 1) & ~static_cast<std::uintptr_t>(alignment - 1);
    if (aligned != begin) munmap(raw, aligned - begin);
    if (aligned + bytes != begin + bytes + alignment) munmap(reinterpret_cast<void*>(aligned + bytes), begin + alignment - aligned);
    void* block = reinterpret_cast<void*>(aligned);
    if (watched) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
#endif
    GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    return block;
}

struct Layout {
    VkExtent2D extent;
    AgcDriver::Graphics::GcnTileGeometry geometry;
    AgcDriver::Graphics::TileMipLayout mip;
    std::uint32_t bankXor = 0;
};

Layout Describe(TextureTileMode mode, std::optional<VkExtent2D> size = std::nullopt) {
    const auto geometry = AgcDriver::Graphics::GcnTiling(mode, 4u);
    const VkExtent2D extent = size.value_or(VkExtent2D{geometry.blockWidth * 2u, geometry.blockHeight * 2u});
    const auto mip = AgcDriver::Graphics::ComputeGcnMipLayout(mode, Format32Float, extent.width, extent.height, extent.width, false, 1u).front();
    return {extent, geometry, mip};
}

std::uint32_t Parity(std::uint32_t mask, std::uint32_t x, std::uint32_t y) {
    return static_cast<std::uint32_t>(std::popcount((x & mask & 0xfffu) ^ ((y << 12u) & mask & 0xfff000u))) & 1u;
}

std::uint64_t TexelOffset(const Layout& layout, std::uint32_t x, std::uint32_t y) {
    std::uint32_t inBlock = 0, split = 0;
    for (std::uint32_t bit = 0; bit < 16u; ++bit) inBlock |= Parity(layout.geometry.equation[bit], x, y) << bit;
    for (std::uint32_t bit = 0; bit < 4u; ++bit) split |= Parity(layout.geometry.splitMasks[bit], x, y) << bit;
    const auto block = static_cast<std::uint64_t>(y / layout.geometry.blockHeight) * layout.mip.blocksPerRow + x / layout.geometry.blockWidth;
    return block * layout.geometry.blockBytes + (inBlock ^ layout.bankXor) + static_cast<std::uint64_t>(split) * layout.mip.gcnSplitStride;
}

VkRect2D Inner(VkExtent2D extent) {
    return {{static_cast<std::int32_t>(extent.width / 2u + 3u), 5}, {6, 7}};
}

float Expected(VkExtent2D extent, std::uint32_t x, std::uint32_t y) {
    const auto inner = Inner(extent);
    if (x >= static_cast<std::uint32_t>(inner.offset.x) && x < inner.offset.x + inner.extent.width && y >= static_cast<std::uint32_t>(inner.offset.y) && y < inner.offset.y + inner.extent.height) return 0.5f;
    return x < extent.width / 2u ? 0.25f : 0.75f;
}

float TexelAt(const std::byte* plane, const Layout& layout, std::uint32_t x, std::uint32_t y) {
    float value = 0.0f;
    std::memcpy(&value, plane + TexelOffset(layout, x, y), sizeof(value));
    return value;
}

void Case(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, TextureTileMode mode, std::uint32_t slice) {
    auto layout = Describe(mode);
    layout.bankXor = AgcDriver::Graphics::GcnLayerBankXor(layout.geometry, slice);
    Require((layout.bankXor != 0u) == (slice != 0u), "the slice does not rotate the banks, so the case cannot show it");
    const auto extent = layout.extent;
    const std::string what = "PS4 depth tile mode " + std::to_string(static_cast<int>(mode)) + " (" + std::to_string(extent.width) + "x" + std::to_string(extent.height) + ", slice " + std::to_string(slice) + ")";
    Require(layout.mip.tiledSize <= Block && static_cast<std::size_t>(extent.width) * extent.height * 4u <= Pixels.size(), what + ": the surface does not fit the test buffers");
    auto* plane = static_cast<std::byte*>(AllocateWatched(Block));
    const auto address = reinterpret_cast<std::uintptr_t>(plane);
    const auto reader = Compile(device, plane);
    const std::span<std::byte> pixels(Pixels.data(), static_cast<std::size_t>(extent.width) * extent.height * 4u);
    const auto covered = static_cast<std::uint32_t>(extent.width * extent.height);
    Surface depth{address, 0, 0, false, VK_FORMAT_D32_SFLOAT};
    depth.gcnTileMode = mode;
    depth.slice = slice;

    Require(Draw(device, shaders, depth, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.75f, .maxDepth = 0.75f}, extent, pixels) == covered, what + ": the draw writing depth 0.75 did not cover the target");
    Draw(device, shaders, depth, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.25f, .maxDepth = 0.25f, .scissor = VkRect2D{{0, 0}, {extent.width / 2u, extent.height}}}, extent, pixels);
    Draw(device, shaders, depth, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.5f, .maxDepth = 0.5f, .scissor = Inner(extent)}, extent, pixels);
    Draw(device, reader, depth, {.depthTest = false}, extent, pixels);
    for (std::uint32_t y = 0; y < extent.height; ++y) {
        for (std::uint32_t x = 0; x < extent.width; ++x) {
            const auto got = TexelAt(plane, layout, x, y);
            if (got != Expected(extent, x, y)) Require(false, what + ": after a buffer read of the depth plane, texel " + std::to_string(x) + "," + std::to_string(y) + " holds " + std::to_string(got) + " at its tiled offset, expected " + std::to_string(Expected(extent, x, y)));
        }
    }

    if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(address, Block)) return;
    for (std::uint32_t y = 0; y < extent.height; ++y) {
        for (std::uint32_t x = 0; x < extent.width; ++x) {
            const float value = x < extent.width / 2u ? 0.25f : 0.75f;
            std::memcpy(plane + TexelOffset(layout, x, y), &value, sizeof(value));
        }
    }
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Draw(device, shaders, depth, {}, extent, pixels);
    for (std::uint32_t y = 0; y < extent.height; ++y) {
        for (std::uint32_t x = 0; x < extent.width; ++x) {
            const bool passed = std::to_integer<std::uint8_t>(pixels[(static_cast<std::size_t>(y) * extent.width + x) * 4u]) == 255u;
            if (passed != (x >= extent.width / 2u)) Require(false, what + ": after a guest write into the tiled depth plane, a draw at depth 0.5 under LESS " + (passed ? "passed" : "failed") + " at " + std::to_string(x) + "," + std::to_string(y) + " against " + (x < extent.width / 2u ? "0.25" : "0.75"));
        }
    }
}

void DrawPattern(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& depth, VkExtent2D extent, std::span<std::byte> pixels) {
    Draw(device, shaders, depth, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.75f, .maxDepth = 0.75f}, extent, pixels);
    Draw(device, shaders, depth, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.25f, .maxDepth = 0.25f, .scissor = VkRect2D{{0, 0}, {extent.width / 2u, extent.height}}}, extent, pixels);
    Draw(device, shaders, depth, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.5f, .maxDepth = 0.5f, .scissor = Inner(extent)}, extent, pixels);
}

void RequirePattern(const std::byte* plane, const Layout& layout, const std::string& what) {
    for (std::uint32_t y = 0; y < layout.extent.height; ++y) {
        for (std::uint32_t x = 0; x < layout.extent.width; ++x) {
            const auto got = TexelAt(plane, layout, x, y);
            if (got != Expected(layout.extent, x, y)) Require(false, what + ": texel " + std::to_string(x) + "," + std::to_string(y) + " holds " + std::to_string(got) + " at its tiled offset, expected " + std::to_string(Expected(layout.extent, x, y)));
        }
    }
}

void RequireDrawAgainstPattern(std::span<const std::byte> pixels, VkExtent2D extent, const std::string& what) {
    for (std::uint32_t y = 0; y < extent.height; ++y) {
        for (std::uint32_t x = 0; x < extent.width; ++x) {
            const bool passed = std::to_integer<std::uint8_t>(pixels[(static_cast<std::size_t>(y) * extent.width + x) * 4u]) == 255u;
            if (passed != (Expected(extent, x, y) > 0.5f)) Require(false, what + ": a draw at depth 0.5 under LESS " + (passed ? "passed" : "failed") + " at " + std::to_string(x) + "," + std::to_string(y) + " against " + std::to_string(Expected(extent, x, y)) + ", the depth another surface drew");
        }
    }
}

void RequireDrawAgainstPlane(std::span<const std::byte> pixels, const std::byte* plane, const Layout& layout, const std::string& what) {
    bool differs = false;
    for (std::uint32_t y = 0; y < layout.extent.height; ++y) {
        for (std::uint32_t x = 0; x < layout.extent.width; ++x) {
            const auto held = TexelAt(plane, layout, x, y);
            differs = differs || (held > 0.5f) != (Expected(layout.extent, x, y) > 0.5f);
            const bool passed = std::to_integer<std::uint8_t>(pixels[(static_cast<std::size_t>(y) * layout.extent.width + x) * 4u]) == 255u;
            if (passed != (held > 0.5f)) Require(false, what + ": a draw at depth 0.5 under LESS " + (passed ? "passed" : "failed") + " at " + std::to_string(x) + "," + std::to_string(y) + " against " + std::to_string(held) + ", the plane's bytes in that tiling");
        }
    }
    Require(differs, what + ": the plane's bytes do not differ from the pattern, so the draw cannot show a reload");
}

std::array<std::uint32_t, 8> SampledWords(std::uintptr_t address, VkExtent2D extent) {
    const auto base = static_cast<std::uint64_t>(address) >> 8u;
    const auto widthMinus1 = extent.width - 1u;
    const auto heightMinus1 = extent.height - 1u;
    std::array<std::uint32_t, 8> words{};
    words[0] = static_cast<std::uint32_t>(base);
    words[1] = static_cast<std::uint32_t>((base >> 32u) & 0xffu) | (Format32Float << 20u) | ((widthMinus1 & 0x3u) << 30u);
    words[2] = ((widthMinus1 >> 2u) & 0xfffu) | ((heightMinus1 & 0x3fffu) << 14u);
    words[3] = 4u | (5u << 3u) | (6u << 6u) | (7u << 9u) | (0x18u << 20u) | (9u << 28u);
    return words;
}

void TileModeSwitch(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, TextureTileMode first, TextureTileMode second) {
    constexpr VkExtent2D extent{512, 256};
    const auto firstLayout = Describe(first, extent);
    const auto secondLayout = Describe(second, extent);
    const std::string what = "PS4 depth tile mode " + std::to_string(static_cast<int>(first)) + " then " + std::to_string(static_cast<int>(second));
    Require(firstLayout.mip.tiledSize <= Block && secondLayout.mip.tiledSize <= Block, what + ": the surface does not fit the test buffers");
    auto* plane = static_cast<std::byte*>(AllocateWatched(Block));
    const auto address = reinterpret_cast<std::uintptr_t>(plane);
    const auto reader = Compile(device, plane);
    const std::span<std::byte> pixels(Pixels.data(), static_cast<std::size_t>(extent.width) * extent.height * 4u);
    Surface firstDepth{address, 0, 0, false, VK_FORMAT_D32_SFLOAT};
    firstDepth.gcnTileMode = first;
    Surface secondDepth = firstDepth;
    secondDepth.gcnTileMode = second;

    DrawPattern(device, shaders, firstDepth, extent, pixels);
    Draw(device, reader, firstDepth, {.depthTest = false}, extent, pixels);
    RequirePattern(plane, firstLayout, what + ": the first tiling, after a buffer read");
    DrawPattern(device, shaders, secondDepth, extent, pixels);
    Draw(device, reader, secondDepth, {.depthTest = false}, extent, pixels);
    RequirePattern(plane, secondLayout, what + ": the second tiling, after a buffer read");
    DrawPattern(device, shaders, firstDepth, extent, pixels);
    Draw(device, reader, firstDepth, {.depthTest = false}, extent, pixels);
    RequirePattern(plane, firstLayout, what + ": back in the first tiling, after a buffer read");
    DrawPattern(device, shaders, secondDepth, extent, pixels);
    DrawPattern(device, shaders, firstDepth, extent, pixels);
    Draw(device, reader, firstDepth, {.depthTest = false}, extent, pixels);
    RequirePattern(plane, firstLayout, what + ": drawn in both tilings with no read between them, after a buffer read");

    if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(address, Block)) return;
    DrawPattern(device, shaders, firstDepth, extent, pixels);
    Draw(device, shaders, secondDepth, {}, extent, pixels);
    RequirePattern(plane, firstLayout, what + ": the plane drawn in the first tiling, after the second was bound");
    RequireDrawAgainstPlane(pixels, plane, secondLayout, what + ": in the second tiling");

    DrawPattern(device, shaders, firstDepth, extent, pixels);
    DrawPattern(device, shaders, secondDepth, extent, pixels);
    Draw(device, shaders, firstDepth, {}, extent, pixels);
    RequirePattern(plane, secondLayout, what + ": the plane drawn in the second tiling, after the first was bound again");
    RequireDrawAgainstPlane(pixels, plane, firstLayout, what + ": back in the first tiling on a new surface");

    DrawPattern(device, shaders, firstDepth, extent, pixels);
    const auto words = SampledWords(address, extent);
    const auto sampled = AgcDriver::Graphics::DepthSurfaceTexture(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), words, AgcDriver::Graphics::DecodeTextureResource(words), VkComponentMapping{});
    Require(sampled != nullptr, what + ": the depth surface was not sampled");
    DrawPattern(device, shaders, secondDepth, extent, pixels);
    Draw(device, shaders, firstDepth, {}, extent, pixels);
    RequirePattern(plane, secondLayout, what + ": the plane drawn in the second tiling, after the reused surface was bound");
    RequireDrawAgainstPlane(pixels, plane, firstLayout, what + ": back in the first tiling on the reused surface");
    Require(AgcDriver::Graphics::DepthSurfaceTexture(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), words, AgcDriver::Graphics::DecodeTextureResource(words), VkComponentMapping{}) == sampled, what + ": the sampled surface of the first tiling was not reused");
}

void TileModeSwitchWithOtherStencil(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, TextureTileMode first, TextureTileMode second) {
    constexpr VkExtent2D extent{512, 256};
    const std::string what = "PS4 depth tile mode " + std::to_string(static_cast<int>(first)) + " then " + std::to_string(static_cast<int>(second)) + " with another stencil plane";
    auto* plane = static_cast<std::byte*>(AllocateWatched(3u * Block));
    const auto address = reinterpret_cast<std::uintptr_t>(plane);
    const std::span<std::byte> pixels(Pixels.data(), static_cast<std::size_t>(extent.width) * extent.height * 4u);
    Surface firstDepth{address, address + Block, 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT};
    firstDepth.gcnTileMode = first;
    Surface secondDepth{address, address + 2u * Block, 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT};
    secondDepth.gcnTileMode = second;
    DrawPattern(device, shaders, firstDepth, extent, pixels);
    Draw(device, shaders, secondDepth, {}, extent, pixels);
    Draw(device, shaders, firstDepth, {}, extent, pixels);
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(address, Block));
    device.WaitIdle();
    RequirePattern(plane, Describe(first, extent), what + ": the plane drawn in the first tiling, after a draw that only tests depth in the second");
    RequireDrawAgainstPattern(pixels, extent, what + ": back in the first tiling after that draw");
}

void DrawnInBothTilings(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, TextureTileMode first, TextureTileMode second) {
    constexpr VkExtent2D extent{512, 256};
    auto* plane = static_cast<std::byte*>(AllocateWatched(3u * Block));
    const auto address = reinterpret_cast<std::uintptr_t>(plane);
    const std::span<std::byte> pixels(Pixels.data(), static_cast<std::size_t>(extent.width) * extent.height * 4u);
    Surface firstDepth{address, address + Block, 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT};
    firstDepth.gcnTileMode = first;
    Surface secondDepth{address, address + 2u * Block, 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT};
    secondDepth.gcnTileMode = second;
    DrawPattern(device, shaders, firstDepth, extent, pixels);
    DrawPattern(device, shaders, secondDepth, extent, pixels);
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(address, Block));
    device.WaitIdle();
    RequirePattern(plane, Describe(second, extent), "PS4 depth tile mode " + std::to_string(static_cast<int>(second)) + " drawn over a pending draw in tile mode " + std::to_string(static_cast<int>(first)));
}

void TakenPlaneOverRetiredTiling(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, TextureTileMode first, TextureTileMode second) {
    constexpr VkExtent2D extent{512, 256};
    const auto layout = Describe(second, extent);
    const std::string what = "PS4 depth tile mode " + std::to_string(static_cast<int>(second)) + " bound with the stencil plane of a surface in tile mode " + std::to_string(static_cast<int>(first));
    auto* plane = static_cast<std::byte*>(AllocateWatched(3u * Block));
    const auto address = reinterpret_cast<std::uintptr_t>(plane);
    const std::span<std::byte> pixels(Pixels.data(), static_cast<std::size_t>(extent.width) * extent.height * 4u);
    Surface other{address, address + Block, 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT};
    other.gcnTileMode = first;
    Surface drawn{address, address + 2u * Block, 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT};
    drawn.gcnTileMode = second;
    Surface taking = other;
    taking.gcnTileMode = second;
    Draw(device, shaders, other, {}, extent, pixels);
    DrawPattern(device, shaders, drawn, extent, pixels);
    Draw(device, shaders, taking, {}, extent, pixels);
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(address, Block));
    device.WaitIdle();
    RequirePattern(plane, layout, what + ": the plane another surface drew, after a draw that only tests depth");
    RequireDrawAgainstPattern(pixels, extent, what);
}

struct PlaneStore {
    std::byte* plane = nullptr;
    std::size_t offset = 0;
    std::size_t loads = 0;
};

PlaneStore planeStore;

void StoreTexel(std::byte* plane, std::size_t offset, float value) {
    std::memcpy(plane + offset, &value, sizeof(value));
    AgcDriver::GuestMemory::BumpCollectEpoch();
}

void StoreDuringPlaneLoad(std::uint64_t address) {
    if (address != reinterpret_cast<std::uintptr_t>(planeStore.plane) || ++planeStore.loads != 1u) return;
    StoreTexel(planeStore.plane, planeStore.offset, 0.875f);
}

void StoreDuringReload(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, TextureTileMode first, TextureTileMode second) {
    constexpr VkExtent2D extent{512, 256};
    const auto layout = Describe(second, extent);
    const std::string what = "PS4 depth tile mode " + std::to_string(static_cast<int>(second)) + " reloaded over a retired surface in tile mode " + std::to_string(static_cast<int>(first)) + " with guest stores before and during the reload";
    auto* plane = static_cast<std::byte*>(AllocateWatched(3u * Block));
    const auto address = reinterpret_cast<std::uintptr_t>(plane);
    if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(address, Block)) return;
    const std::span<std::byte> pixels(Pixels.data(), static_cast<std::size_t>(extent.width) * extent.height * 4u);
    Surface other{address, address + Block, 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT};
    other.gcnTileMode = first;
    Surface drawn{address, address + 2u * Block, 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT};
    drawn.gcnTileMode = second;
    Surface taking = other;
    taking.gcnTileMode = second;
    Draw(device, shaders, other, {}, extent, pixels);
    DrawPattern(device, shaders, drawn, extent, pixels);
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(address, Block));
    device.WaitIdle();
    StoreTexel(plane, TexelOffset(layout, 1u, 1u), 0.875f);
    if (!AgcDriver::GuestMemory::Watched(address, Block)) return;
    planeStore = {plane, TexelOffset(layout, 2u, 1u)};
    AgcDriver::Graphics::SetDepthSnapshotDueHookForTest(&StoreDuringPlaneLoad);
    Draw(device, shaders, taking, {}, extent, pixels);
    AgcDriver::Graphics::SetDepthSnapshotDueHookForTest(nullptr);
    Require(planeStore.loads >= 2u, what + ": the bind loaded the plane " + std::to_string(planeStore.loads) + " times, not once more for the store that came during the load");
    RequireDrawAgainstPlane(pixels, plane, layout, what);
    AgcDriver::GuestMemory::Unwatch(address, Block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto refreshes = AgcDriver::Graphics::StorageTexture::OwnRefreshWork();
    Draw(device, shaders, taking, {}, extent, pixels);
    Require(AgcDriver::Graphics::StorageTexture::OwnRefreshWork() == refreshes, what + ": the snapshot of the reloaded plane differs from guest memory");
}

void DrawDuringReload(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, TextureTileMode first, TextureTileMode second, bool leavesWatch) {
    constexpr VkExtent2D extent{512, 256};
    const auto layout = Describe(second, extent);
    auto* plane = static_cast<std::byte*>(AllocateWatched(3u * Block));
    const auto address = reinterpret_cast<std::uintptr_t>(plane);
    if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(address, Block)) return;
    const std::span<std::byte> pixels(Pixels.data(), static_cast<std::size_t>(extent.width) * extent.height * 4u);
    Surface other{address, address + Block, 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT};
    other.gcnTileMode = first;
    Surface drawn{address, address + 2u * Block, 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT};
    drawn.gcnTileMode = second;
    Surface taking = other;
    taking.gcnTileMode = second;
    Draw(device, shaders, other, {}, extent, pixels);
    DrawPattern(device, shaders, drawn, extent, pixels);
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(address, Block));
    device.WaitIdle();
    StoreTexel(plane, TexelOffset(layout, 1u, 1u), 0.875f);
    if (!AgcDriver::GuestMemory::Watched(address, Block)) return;
    planeStore = {plane, TexelOffset(layout, 2u, 1u)};
    AgcDriver::Graphics::SetDepthSnapshotDueHookForTest(&StoreDuringPlaneLoad);
    Draw(device, shaders, taking, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.75f, .maxDepth = 0.75f}, extent, pixels);
    AgcDriver::Graphics::SetDepthSnapshotDueHookForTest(nullptr);
    Require(planeStore.loads >= 2u, "the bind that draws did not reload the plane after the store that came during the load");
    if (leavesWatch) AgcDriver::GuestMemory::Unwatch(address, Block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Draw(device, shaders, taking, {.depthCompare = VK_COMPARE_OP_EQUAL, .minDepth = 0.75f, .maxDepth = 0.75f}, extent, pixels);
    std::size_t lost = 0;
    for (std::size_t at = 0; at < static_cast<std::size_t>(extent.width) * extent.height; ++at) lost += std::to_integer<std::uint8_t>(pixels[at * 4u]) != 255u;
    Require(lost == 0u, "PS4 depth tile mode " + std::to_string(static_cast<int>(second)) + ": " + std::to_string(lost) + " of " + std::to_string(extent.width * extent.height) + " texels lost the draw of a bind that reloaded the plane while the guest stored into it" + (leavesWatch ? ", once the plane left the write watch" : ""));
}

void UnwatchedTileModeSwitch(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, TextureTileMode first, TextureTileMode second) {
    constexpr VkExtent2D extent{512, 256};
    const auto firstLayout = Describe(first, extent);
    const auto secondLayout = Describe(second, extent);
    const std::string what = "PS4 depth tile mode switch over memory outside the write watch";
    auto* plane = static_cast<std::byte*>(AllocateWatched(Block, false));
    const auto address = reinterpret_cast<std::uintptr_t>(plane);
    if (AgcDriver::GuestMemory::Watched(address, Block)) {
        std::puts("all guest memory is write-watched here: a tile mode switch outside the watch is not exercised");
        return;
    }
    const std::span<std::byte> pixels(Pixels.data(), static_cast<std::size_t>(extent.width) * extent.height * 4u);
    Surface firstDepth{address, 0, 0, false, VK_FORMAT_D32_SFLOAT};
    firstDepth.gcnTileMode = first;
    Surface secondDepth = firstDepth;
    secondDepth.gcnTileMode = second;
    DrawPattern(device, shaders, firstDepth, extent, pixels);
    Draw(device, shaders, secondDepth, {}, extent, pixels);
    RequirePattern(plane, firstLayout, what + ": the plane drawn in the first tiling, after the second was bound");
    RequireDrawAgainstPlane(pixels, plane, secondLayout, what + ": in the second tiling");
}

void FillPlane(std::byte* plane, const Layout& layout, float left, float right) {
    for (std::uint32_t y = 0; y < layout.extent.height; ++y) {
        for (std::uint32_t x = 0; x < layout.extent.width; ++x) {
            const float value = x < layout.extent.width / 2u ? left : right;
            std::memcpy(plane + TexelOffset(layout, x, y), &value, sizeof(value));
        }
    }
}

std::uintptr_t CountedPlane = 0;
std::size_t PlaneBytesRead = 0;

void CountPlaneRead(std::uint64_t address, std::size_t bytes) {
    const auto begin = std::max<std::uint64_t>(address, CountedPlane);
    const auto end = std::min<std::uint64_t>(address + bytes, CountedPlane + Block);
    if (begin < end) PlaneBytesRead += static_cast<std::size_t>(end - begin);
}

void (*ForwardedFlushHook)(std::uint64_t, std::size_t) = nullptr;

void ObserveAfterPlaneFlush(std::uint64_t address, std::size_t bytes) {
    if (address < CountedPlane + Block && CountedPlane < address + bytes) AgcDriver::GuestMemory::SetObservationFailureForTest(false);
    ForwardedFlushHook(address, bytes);
}

void RewrittenPlaneSnapshot(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, TextureTileMode mode) {
    constexpr VkExtent2D extent{512, 256};
    const auto layout = Describe(mode, extent);
    const std::string what = "PS4 depth plane rewritten under the write watch";
    const std::span<std::byte> pixels(Pixels.data(), static_cast<std::size_t>(extent.width) * extent.height * 4u);
    const auto prepare = [&](Surface& depth) -> std::byte* {
        auto* plane = static_cast<std::byte*>(AllocateWatched(Block));
        const auto address = reinterpret_cast<std::uintptr_t>(plane);
        if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(address, Block)) return nullptr;
        depth = Surface{address, 0, 0, false, VK_FORMAT_D32_SFLOAT};
        depth.gcnTileMode = mode;
        DrawPattern(device, shaders, depth, extent, pixels);
        FillPlane(plane, layout, 0.25f, 0.75f);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        Draw(device, shaders, depth, {}, extent, pixels);
        RequireDrawAgainstPlane(pixels, plane, layout, what);
        return plane;
    };
    Surface depth{};
    auto* plane = prepare(depth);
    if (plane == nullptr) {
        std::puts("guest memory is not write-watched here: the snapshot of a rewritten PS4 depth plane is not exercised");
        return;
    }
    CountedPlane = depth.depth;
    PlaneBytesRead = 0;
    AgcDriver::GuestMemory::SetReadGuards(nullptr, CountPlaneRead);
    for (const auto [left, right] : {std::pair{0.75f, 0.25f}, std::pair{0.25f, 0.75f}, std::pair{0.75f, 0.25f}}) {
        FillPlane(plane, layout, left, right);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        Draw(device, shaders, depth, {}, extent, pixels);
        RequireDrawAgainstPlane(pixels, plane, layout, what + ", again");
    }
    AgcDriver::GuestMemory::SetReadGuards(nullptr, nullptr);
    Require(PlaneBytesRead == 0u || !AgcDriver::GuestMemory::Watched(depth.depth, Block), what + ": reloading it read " + std::to_string(PlaneBytesRead) + " bytes of it on the CPU");

    AgcDriver::GuestMemory::Unwatch(depth.depth, Block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DrawPattern(device, shaders, depth, extent, pixels);
    Draw(device, Compile(device, plane), depth, {.depthTest = false}, extent, pixels);
    RequirePattern(plane, layout, what + ": drawn after the memory left the watch, after a buffer read");

    plane = prepare(depth);
    Require(plane != nullptr, what + ": the second plane is not watched");
    AgcDriver::GuestMemory::Unwatch(depth.depth, Block);
    FillPlane(plane, layout, 0.75f, 0.25f);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Draw(device, shaders, depth, {}, extent, pixels);
    RequireDrawAgainstPlane(pixels, plane, layout, what + ": written after the memory left the watch");

    plane = prepare(depth);
    Require(plane != nullptr, what + ": the third plane is not watched");
    FillPlane(plane, layout, 0.75f, 0.25f);
    AgcDriver::GuestMemory::Unwatch(depth.depth, Block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Draw(device, shaders, depth, {}, extent, pixels);
    RequireDrawAgainstPlane(pixels, plane, layout, what + ": written just before the memory left the watch");

    struct Reset {
        ~Reset() { AgcDriver::GuestMemory::SetObservationFailureForTest(false); }
    } reset;
    plane = prepare(depth);
    Require(plane != nullptr, what + ": the fourth plane is not watched");
    FillPlane(plane, layout, 0.75f, 0.25f);
    AgcDriver::GuestMemory::SetObservationFailureForTest(true);
    AgcDriver::GuestMemory::Unwatch(depth.depth, Block);
    AgcDriver::GuestMemory::SetObservationFailureForTest(false);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Draw(device, shaders, depth, {}, extent, pixels);
    RequireDrawAgainstPlane(pixels, plane, layout, what + ": written before the memory left the watch without an observation");

    plane = prepare(depth);
    Require(plane != nullptr, what + ": the fifth plane is not watched");
    DrawPattern(device, shaders, depth, extent, pixels);
    FillPlane(plane, layout, 0.75f, 0.25f);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    CountedPlane = depth.depth;
    ForwardedFlushHook = AgcDriver::GuestMemory::CurrentFlushHook();
    AgcDriver::GuestMemory::SetFlushHook(ObserveAfterPlaneFlush);
    AgcDriver::GuestMemory::SetObservationFailureForTest(true);
    Draw(device, shaders, depth, {}, extent, pixels);
    AgcDriver::GuestMemory::SetObservationFailureForTest(false);
    AgcDriver::GuestMemory::SetFlushHook(ForwardedFlushHook);
    RequireDrawAgainstPlane(pixels, plane, layout, what + ": written over a drawn plane without an observation");
}

std::size_t PlaneCompares = 0;

void CountPlaneCompare(std::uint64_t address, std::size_t bytes) {
    if (address < CountedPlane + 4u * Block && CountedPlane < address + bytes && AgcDriver::GuestMemory::CurrentReadSite() == AgcDriver::GuestMemory::ReadSite::TextureCompare) ++PlaneCompares;
    ForwardedFlushHook(address, bytes);
}

void StoredPlaneSnapshot(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, TextureTileMode mode) {
    constexpr VkExtent2D extent{1024, 512};
    constexpr std::size_t planeBlock = 4u * Block;
    const auto layout = Describe(mode, extent);
    const std::string what = "PS4 depth plane stored under the write watch";
    alignas(256) static std::array<std::byte, static_cast<std::size_t>(extent.width) * extent.height * 4u> pixels{};
    Require(layout.mip.tiledSize > Block && layout.mip.tiledSize <= planeBlock, what + ": the surface does not fit the test block");
    auto* plane = static_cast<std::byte*>(AllocateWatched(planeBlock));
    const auto address = reinterpret_cast<std::uintptr_t>(plane);
    const auto reader = Compile(device, plane);
    Surface depth{address, 0, 0, false, VK_FORMAT_D32_SFLOAT};
    depth.gcnTileMode = mode;
    const auto store = [&](const std::string& when) {
        DrawPattern(device, shaders, depth, extent, pixels);
        Draw(device, reader, depth, {.depthTest = false}, extent, pixels);
        RequirePattern(plane, layout, what + ": " + when);
    };
    const auto rewrite = [&](const std::string& when) {
        FillPlane(plane, layout, 0.75f, 0.25f);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        Draw(device, shaders, depth, {}, extent, pixels);
        RequireDrawAgainstPlane(pixels, plane, layout, what + ": " + when);
    };
    store("after a buffer read");
    if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(address, planeBlock)) {
        std::puts("the stored PS4 depth plane is not write-watched here: its snapshot is not exercised");
        return;
    }
    CountedPlane = address;
    PlaneCompares = 0;
    ForwardedFlushHook = AgcDriver::GuestMemory::CurrentFlushHook();
    AgcDriver::GuestMemory::SetFlushHook(CountPlaneCompare);
    for (int round = 0; round < 3; ++round) {
        rewrite("rewritten after a store");
        AgcDriver::GuestMemory::BumpCollectEpoch();
        store("stored again");
    }
    AgcDriver::GuestMemory::SetFlushHook(ForwardedFlushHook);
    const bool imported = AgcDriver::Graphics::ExistingHostImportFor(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), address, planeBlock) != nullptr;
    if (!imported) std::puts("the stored PS4 depth plane is not imported here: its GPU stores are not exercised");
    Require(!imported || PlaneCompares == 0u, what + ": the CPU waited for the GPU " + std::to_string(PlaneCompares) + " times to compare it with its last store");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Draw(device, shaders, depth, {}, extent, pixels);
    DepthFastClearHarness::RecordDraw(device, shaders, depth, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.75f, .maxDepth = 0.75f}, extent, pixels);
    {
        const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::FlushDepthPlanes(address, planeBlock, AgcDriver::Graphics::DepthPlaneScope::Whole);
        const auto* recorder = AgcDriver::VulkanDeviceTestAccess::ContextOf(device).recorder;
        Require(!imported || (recorder != nullptr && recorder->PendingWriteOverlaps(address, planeBlock)), what + ": the store finished before the memory left the watch");
        AgcDriver::GuestMemory::Unwatch(address, planeBlock);
        for (std::uint32_t y = 0; imported && y < extent.height; ++y) {
            for (std::uint32_t x = 0; x < extent.width; ++x) Require(TexelAt(plane, layout, x, y) == 0.75f, what + ": the memory left the watch before the store finished");
        }
    }
    Draw(device, shaders, depth, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.625f, .maxDepth = 0.625f}, extent, pixels);
    Draw(device, reader, depth, {.depthTest = false}, extent, pixels);
    for (std::uint32_t y = 0; y < extent.height; ++y) {
        for (std::uint32_t x = 0; x < extent.width; ++x) Require(TexelAt(plane, layout, x, y) == 0.625f, what + ": a draw was lost after the memory left the watch behind a store");
    }
    store("stored after the memory left the watch");
    rewrite("rewritten after the memory left the watch");
}

enum class GpuWrite { Store, Fill, StoreBehindFailedWalk };

void RewrittenBehindGpuWrite(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, TextureTileMode mode, GpuWrite write) {
    constexpr VkExtent2D extent{1024, 512};
    constexpr std::size_t planeBlock = 4u * Block;
    const auto layout = Describe(mode, extent);
    const std::string what = std::string("PS4 depth plane rewritten behind a ") + (write == GpuWrite::Fill ? "buffer fill" : write == GpuWrite::Store ? "store" : "store when the write watch failed");
    alignas(256) static std::array<std::byte, static_cast<std::size_t>(extent.width) * extent.height * 4u> pixels{};
    const std::span<std::byte> resident(static_cast<std::byte*>(AllocateWatched(pixels.size())), pixels.size());
    Require(layout.mip.tiledSize <= planeBlock, what + ": the surface does not fit the test block");
    auto* plane = static_cast<std::byte*>(AllocateWatched(planeBlock));
    const auto address = reinterpret_cast<std::uintptr_t>(plane);
    const auto reader = Compile(device, plane);
    Surface depth{address, 0, 0, false, VK_FORMAT_D32_SFLOAT};
    depth.gcnTileMode = mode;
    const auto record = [&](float value, std::span<std::byte> color) {
        DepthFastClearHarness::RecordDraw(device, shaders, depth, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = value, .maxDepth = value}, extent, color);
    };
    DrawPattern(device, shaders, depth, extent, pixels);
    Draw(device, reader, depth, {.depthTest = false}, extent, pixels);
    RequirePattern(plane, layout, what + ": after a buffer read");
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    if (context.recorder == nullptr || !AgcDriver::GuestMemory::Watched(address, planeBlock) || AgcDriver::Graphics::ExistingHostImportFor(context, address, planeBlock) == nullptr) {
        std::puts("the PS4 depth plane is not both write-watched and imported here: a CPU write behind a GPU write is not exercised");
        return;
    }
    FillPlane(plane, layout, 0.25f, 0.75f);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Draw(device, shaders, depth, {}, extent, pixels);
    RequireDrawAgainstPlane(pixels, plane, layout, what + ": before the store");
    if (write == GpuWrite::Fill) {
        std::array<std::uint32_t, 4> pattern{};
        pattern.fill(std::bit_cast<std::uint32_t>(0.75f));
        Require(device.FillBuffer(address, planeBlock, pattern), what + ": the fill was not recorded");
        AgcDriver::GuestMemory::BumpCollectEpoch();
        DepthFastClearHarness::RecordDraw(device, shaders, depth, {}, extent, resident);
    } else {
        record(0.75f, pixels);
        const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::FlushDepthPlanes(address, planeBlock, AgcDriver::Graphics::DepthPlaneScope::Whole);
    }
    record(0.625f, resident);
    {
        const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(context.recorder->PendingWriteOverlaps(address, planeBlock), what + ": the GPU write finished before the memory left the watch");
        if (write == GpuWrite::StoreBehindFailedWalk) {
            struct Reset {
                ~Reset() { AgcDriver::GuestMemory::SetImportWalkFailureForTest(0); }
            } reset;
            AgcDriver::GuestMemory::SetImportWalkFailureForTest(1);
            Require(AgcDriver::GuestMemory::ImportWatched(address, planeBlock, [] { return true; }), what + ": the import failed");
        } else {
            AgcDriver::GuestMemory::Unwatch(address, planeBlock);
        }
        Require(!AgcDriver::GuestMemory::Watched(address, planeBlock), what + ": the memory is still watched");
        context.recorder->Submit();
        Require(context.Function<PFN_vkDeviceWaitIdle>("vkDeviceWaitIdle")(context.device) == VK_SUCCESS, what + ": the submitted work did not finish");
    }
    FillPlane(plane, layout, 0.75f, 0.25f);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Draw(device, shaders, depth, {}, extent, pixels);
    RequireDrawAgainstPlane(pixels, plane, layout, what);
    Draw(device, reader, depth, {.depthTest = false}, extent, pixels);
    for (std::uint32_t y = 0; y < extent.height; ++y) {
        for (std::uint32_t x = 0; x < extent.width; ++x) Require(TexelAt(plane, layout, x, y) == (x < extent.width / 2u ? 0.75f : 0.25f), what + ": the CPU's plane was overwritten");
    }
}

std::uint64_t MapImportPlane = 0;
std::atomic<int> MapImportStage{0};

void StartMapImport(std::uint64_t address) {
    int idle = 0;
    if (address != MapImportPlane || !MapImportStage.compare_exchange_strong(idle, 1)) return;
    while (MapImportStage.load() == 1) std::this_thread::yield();
}

void SnapshotDuringMapImport(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, TextureTileMode mode, bool store) {
    namespace Gate = AgcDriver::Graphics::MapImportGate;
    constexpr VkExtent2D extent{512, 256};
    const auto layout = Describe(mode, extent);
    const std::string what = std::string("PS4 depth plane ") + (store ? "stored" : "reloaded") + " during a map-time import";
    const std::span<std::byte> pixels(Pixels.data(), static_cast<std::size_t>(extent.width) * extent.height * 4u);
    auto* plane = static_cast<std::byte*>(AllocateWatched(Block));
    const auto address = reinterpret_cast<std::uintptr_t>(plane);
    const auto reader = Compile(device, plane);
    Surface depth{address, 0, 0, false, VK_FORMAT_D32_SFLOAT};
    depth.gcnTileMode = mode;
    const auto draw = [&] {
        if (store) DrawPattern(device, shaders, depth, extent, pixels);
        else FillPlane(plane, layout, 0.25f, 0.75f);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        if (store) Draw(device, reader, depth, {.depthTest = false}, extent, pixels);
        else Draw(device, shaders, depth, {}, extent, pixels);
    };
    const auto check = [&](const std::string& when) {
        if (store) RequirePattern(plane, layout, what + when);
        else RequireDrawAgainstPlane(pixels, plane, layout, what + when);
    };
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> span{{{address, address + Block}}};
    DrawPattern(device, shaders, depth, extent, pixels);
    Draw(device, reader, depth, {.depthTest = false}, extent, pixels);
    draw();
    FillPlane(plane, layout, 0.25f, 0.75f);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Draw(device, shaders, depth, {}, extent, pixels);
    if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(address, Block) || !AgcDriver::Graphics::DepthSnapshotUnwatchLocksGpu(span)) {
        std::puts((what + " is not exercised: its memory does not stay write-watched here").c_str());
        return;
    }
    {
        const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::StorageTexture::SaveBeforeUnwatch(address, Block);
    }
    Require(!AgcDriver::Graphics::DepthSnapshotUnwatchLocksGpu(span), what + ": its snapshot is still due after it was taken");
    Require(store || !AgcDriver::Graphics::StorageTexture::UnwatchHookLocksGpu(span), what + ": its results are still to be stored before the import");
    if (store && AgcDriver::Graphics::ExistingHostImportFor(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), address, Block) == nullptr) {
        std::puts((what + " is not exercised: its memory is not imported here").c_str());
        return;
    }
    bool waited = false;
    bool unwatched = false;
    MapImportPlane = address;
    MapImportStage.store(0);
    std::thread mapping([&] {
        int stage = 0;
        while ((stage = MapImportStage.load()) == 0) std::this_thread::yield();
        if (stage != 1) return;
        const Gate::ImportHold hold(Gate::StripesOf(address, address + Block));
        MapImportStage.store(2);
        while (Gate::WaitingPublishersForTest() == 0 && MapImportStage.load() == 2) std::this_thread::yield();
        waited = Gate::WaitingPublishersForTest() != 0;
        if (!waited || AgcDriver::Graphics::StorageTexture::UnwatchHookLocksGpu(span)) return;
        AgcDriver::GuestMemory::Unwatch(address, Block);
        unwatched = true;
        if (!store) FillPlane(plane, layout, 0.75f, 0.25f);
    });
    AgcDriver::Graphics::SetDepthSnapshotDueHookForTest(&StartMapImport);
    std::string failure;
    try {
        draw();
    } catch (const std::exception& error) {
        failure = error.what();
    }
    AgcDriver::Graphics::SetDepthSnapshotDueHookForTest(nullptr);
    const bool reached = MapImportStage.exchange(3) == 2;
    mapping.join();
    Require(failure.empty(), what + ": " + failure);
    Require(reached, what + ": its snapshot did not become due");
    Require(waited, what + ": its snapshot became due without waiting for the import");
    Require(unwatched || store, what + ": the import did not take its memory out of the watch");
    if (!unwatched) {
        const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::GuestMemory::Unwatch(address, Block);
    }
    Require(!AgcDriver::GuestMemory::Watched(address, Block), what + ": its memory is still watched");
    if (!store) {
        AgcDriver::GuestMemory::BumpCollectEpoch();
        Draw(device, shaders, depth, {}, extent, pixels);
    }
    check(store ? "" : ", then drawn");
    FillPlane(plane, layout, 0.25f, 0.75f);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Draw(device, shaders, depth, {}, extent, pixels);
    RequireDrawAgainstPlane(pixels, plane, layout, what + ", then rewritten");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto shaders = Compile(*device);
        for (const auto mode : Modes) {
            for (const std::uint32_t slice : {0u, 1u}) Case(*device, shaders, mode, slice);
        }
        TileModeSwitch(*device, shaders, Modes[0], Modes[1]);
        TileModeSwitch(*device, shaders, Modes[1], Modes[0]);
        TileModeSwitchWithOtherStencil(*device, shaders, Modes[0], Modes[1]);
        TileModeSwitchWithOtherStencil(*device, shaders, Modes[1], Modes[0]);
        DrawnInBothTilings(*device, shaders, Modes[0], Modes[1]);
        DrawnInBothTilings(*device, shaders, Modes[1], Modes[0]);
        TakenPlaneOverRetiredTiling(*device, shaders, Modes[0], Modes[1]);
        TakenPlaneOverRetiredTiling(*device, shaders, Modes[1], Modes[0]);
        StoreDuringReload(*device, shaders, Modes[0], Modes[1]);
        StoreDuringReload(*device, shaders, Modes[1], Modes[0]);
        for (const bool leavesWatch : {true, false}) {
            DrawDuringReload(*device, shaders, Modes[0], Modes[1], leavesWatch);
            DrawDuringReload(*device, shaders, Modes[1], Modes[0], leavesWatch);
        }
        UnwatchedTileModeSwitch(*device, shaders, Modes[0], Modes[1]);
        for (const auto mode : Modes) RewrittenPlaneSnapshot(*device, shaders, mode);
        for (const auto mode : Modes) StoredPlaneSnapshot(*device, shaders, mode);
        for (const auto mode : Modes) {
            for (const bool store : {false, true}) SnapshotDuringMapImport(*device, shaders, mode, store);
        }
        for (const auto mode : Modes) {
            for (const auto write : {GpuWrite::Store, GpuWrite::Fill, GpuWrite::StoreBehindFailedWalk}) RewrittenBehindGpuWrite(*device, shaders, mode, write);
        }
        if (!AgcDriver::GuestMemory::WriteWatched()) std::puts("guest memory is not write-watched here: a guest write into a PS4 depth plane is not exercised");
        std::puts("GCN depth plane buffer memory tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
