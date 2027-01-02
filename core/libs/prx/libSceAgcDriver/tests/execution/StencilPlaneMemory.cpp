#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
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
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <mutex>
#include <semaphore>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace {

using DepthFastClearHarness::Compile;
using DepthFastClearHarness::Draw;
using DepthFastClearHarness::DrawOptions;
using DepthFastClearHarness::Require;
using DepthFastClearHarness::Surface;

constexpr std::uint32_t PlaneWidth = 256;
constexpr std::uint32_t PlaneHeight = 256;
constexpr VkExtent2D PlaneExtent{PlaneWidth, PlaneHeight};
constexpr std::size_t Block = 65536;
constexpr std::size_t DepthBytes = 4u * Block;
constexpr std::size_t StencilBytes = Block;
constexpr std::size_t PlaneTexels = static_cast<std::size_t>(PlaneWidth) * PlaneHeight;
alignas(256) std::array<std::byte, PlaneTexels * 4u> Colors{};

void* AllocateBlocks(std::size_t bytes) {
#ifdef _WIN32
    void* block = GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block);
    if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
    Require(block != nullptr, "cannot allocate the depth and stencil planes");
#else
    void* raw = mmap(nullptr, bytes + Block, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(raw != MAP_FAILED, "cannot map the depth and stencil planes");
    const auto begin = reinterpret_cast<std::uintptr_t>(raw);
    const auto aligned = (begin + Block - 1) & ~static_cast<std::uintptr_t>(Block - 1);
    if (aligned != begin) munmap(raw, aligned - begin);
    if (aligned + bytes != begin + bytes + Block) munmap(reinterpret_cast<void*>(aligned + bytes), begin + Block - aligned);
    void* block = reinterpret_cast<void*>(aligned);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
#endif
    GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    return block;
}

void Fill(std::uint8_t* plane, std::uint8_t value) {
    std::fill(plane, plane + StencilBytes, value);
    AgcDriver::GuestMemory::BumpCollectEpoch();
}

std::size_t Holding(const std::uint8_t* plane, std::uint8_t value) {
    return static_cast<std::size_t>(std::count(plane, plane + StencilBytes, value));
}

VkStencilOpState Stencil(VkCompareOp compare, VkStencilOp pass, std::uint32_t reference) {
    return {VK_STENCIL_OP_KEEP, pass, VK_STENCIL_OP_KEEP, compare, 0xffu, 0xffu, reference};
}

bool SampleStencil(AgcDriver::VulkanDevice& device, std::uint64_t stencilBase, VkExtent2D extent = PlaneExtent, std::uint64_t htile = 0) {
    AgcDriver::Graphics::GuestTextureResource resource{};
    resource.baseAddress = stencilBase;
    resource.width = extent.width;
    resource.height = extent.height;
    resource.format = 5u;
    resource.dimension = AgcDriver::Graphics::TextureDimension::k2D;
    resource.tileMode = AgcDriver::Graphics::TextureTileMode::kZ64KBX;
    resource.mipCount = resource.allocatedMipCount = 1u;
    resource.dccAddress = htile;
    resource.dccPipeAligned = true;
    resource.dstSelX = 4u; resource.dstSelY = 5u; resource.dstSelZ = 6u; resource.dstSelW = 7u;
    const std::array<std::uint32_t, 8> words{};
    return AgcDriver::Graphics::DepthSurfaceTexture(device.graphicsContext(), words, resource, {}) != nullptr;
}

enum class HtileWords { NotedFill, NamedByTexture, ReusedMemory };

void CheckConsumedStencilClear(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint32_t swizzle, bool sampled, HtileWords words) {
    auto* blocks = static_cast<std::byte*>(AllocateBlocks(DepthBytes + StencilBytes + Block));
    auto* depth = reinterpret_cast<float*>(blocks);
    auto* stencil = reinterpret_cast<std::uint8_t*>(blocks + DepthBytes);
    auto* htile = reinterpret_cast<std::uint32_t*>(blocks + DepthBytes + StencilBytes);
    const auto htileBytes = AgcDriver::Graphics::HtileMetadataBytes(PlaneExtent);
    Require(htileBytes <= Block, "the clear metadata does not fit its allocation");
    std::fill(depth, depth + PlaneTexels, 1.0f);
    Fill(stencil, 0u);
    std::fill(htile, htile + htileBytes / sizeof(*htile), 0xffffffffu);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto stencilBase = reinterpret_cast<std::uintptr_t>(stencil);
    Surface surface{reinterpret_cast<std::uintptr_t>(depth), stencilBase, reinterpret_cast<std::uintptr_t>(htile), true, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, swizzle};
    Require(Draw(device, shaders, surface, {.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x18u)}, PlaneExtent, Colors) == PlaneTexels, "the clear control draw did not cover the plane");
    Require(!AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty(), "the clear control did not store its initial stencil");
    device.WaitIdle();
    Require(Holding(stencil, 0x18u) == StencilBytes, "the clear control stencil was not stored");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(Draw(device, shaders, surface, {.depthTest = false, .stencilTest = false}, PlaneExtent, Colors) == PlaneTexels, "the bind after the stencil store did not cover the plane");
    Require(AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty(), "the clear control stencil is not clean");
    std::fill(htile, htile + htileBytes / sizeof(*htile), 0u);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    if (words == HtileWords::NotedFill) AgcDriver::Graphics::NoteDepthMetadataFill(surface.htile, htileBytes, 0u);
    if (sampled) {
        Require(SampleStencil(device, stencilBase, PlaneExtent, words == HtileWords::NamedByTexture ? surface.htile : 0u), "the stencil clear could not be sampled");
    } else {
        Require(!AgcDriver::Graphics::FlushDepthPlanes(surface.depth, DepthBytes).empty(), "the depth-only flush did not consume the pending clear");
    }
    if (words == HtileWords::ReusedMemory) {
        surface.htile = 0u;
        Require(Draw(device, shaders, surface, {.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, 0x18u)}, PlaneExtent, Colors) == PlaneTexels, "sampling a plane through a texture without HTILE cleared it");
        return;
    }
    device.WaitIdle();
    surface.htile = 0u;
    Require(Draw(device, shaders, surface, {.depthTest = false, .stencilTest = false}, PlaneExtent, Colors) == PlaneTexels, "the read-only rebind after a clear did not cover the plane");
    Require(!AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty(), "a consumed stencil clear was lost on a read-only rebind");
    device.WaitIdle();
    Require(Holding(stencil, 0u) == StencilBytes, "the consumed stencil clear did not reach guest memory");
    Require(AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty(), "the consumed stencil clear was stored twice");
}

AgcDriver::Graphics::GuestTextureResource StencilTexture(const Surface& surface, std::uint64_t htile) {
    AgcDriver::Graphics::GuestTextureResource resource{};
    resource.baseAddress = surface.stencil;
    resource.width = PlaneWidth;
    resource.height = PlaneHeight;
    resource.format = 5u;
    resource.dimension = AgcDriver::Graphics::TextureDimension::k2D;
    resource.tileMode = AgcDriver::Graphics::TextureTileMode::kZ64KBX;
    resource.mipCount = resource.allocatedMipCount = 1u;
    resource.dccAddress = htile;
    resource.dccPipeAligned = true;
    resource.dstSelX = 4u; resource.dstSelY = 5u; resource.dstSelZ = 6u; resource.dstSelW = 7u;
    return resource;
}

constexpr std::array<std::uint32_t, 8> NoDescriptorWords{};
constexpr std::uint8_t DrawnStencil = 0x18u;
constexpr std::uint8_t FirstClear = 0x11u;

struct SampledClearPlanes {
    explicit SampledClearPlanes(std::uint32_t swizzle, std::size_t slices = 1u) : htileBytes(AgcDriver::Graphics::HtileMetadataBytes(PlaneExtent)) {
        auto* blocks = static_cast<std::byte*>(AllocateBlocks(slices * (DepthBytes + StencilBytes + Block)));
        auto* depth = reinterpret_cast<float*>(blocks);
        stencil = reinterpret_cast<std::uint8_t*>(blocks + slices * DepthBytes);
        htile = reinterpret_cast<std::uint32_t*>(blocks + slices * (DepthBytes + StencilBytes));
        std::fill(depth, depth + slices * DepthBytes / sizeof(float), 1.0f);
        std::fill(stencil, stencil + slices * StencilBytes, std::uint8_t{0});
        std::fill(htile, htile + slices * Block / sizeof(*htile), 0xffffffffu);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        surface = {reinterpret_cast<std::uintptr_t>(depth), reinterpret_cast<std::uintptr_t>(stencil), reinterpret_cast<std::uintptr_t>(htile), true, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, FirstClear, swizzle};
    }

    void DrawStencil(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& drawn) const {
        Require(Draw(device, shaders, drawn, {.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, DrawnStencil)}, PlaneExtent, Colors) == PlaneTexels, "the draw before a clear stored in the HTILE did not cover the plane");
    }

    void StoreClearWords(std::size_t slice = 0u, std::uint32_t word = 0u) const {
        auto* words = htile + slice * htileBytes / sizeof(*htile);
        std::fill(words, words + htileBytes / sizeof(*htile), word);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    std::uint64_t htileBytes;
    std::uint8_t* stencil = nullptr;
    std::uint32_t* htile = nullptr;
    Surface surface{};
};

void CheckBindAfterSampledClear(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint32_t swizzle) {
    constexpr std::uint8_t LaterClear = 0x33u;
    const SampledClearPlanes planes(swizzle);
    planes.DrawStencil(device, shaders, planes.surface);
    planes.StoreClearWords();
    Require(AgcDriver::Graphics::DepthSurfaceTexture(device.graphicsContext(), NoDescriptorWords, StencilTexture(planes.surface, planes.surface.htile), {}) != nullptr, "the stencil could not be sampled before the next bind");
    device.WaitIdle();
    auto next = planes.surface;
    next.clearStencil = LaterClear;
    Require(Draw(device, shaders, next, {.depthTest = false, .stencilTest = false}, PlaneExtent, Colors) == PlaneTexels, "the bind after a sampled clear did not cover the plane");
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(planes.surface.stencil, StencilBytes));
    device.WaitIdle();
    Require(Holding(planes.stencil, LaterClear) == StencilBytes, "a bind after its HTILE clear was sampled kept the clear value of the bind before");
}

void CheckSampledClearBesideDepthOwner(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint32_t swizzle) {
    const SampledClearPlanes planes(swizzle);
    planes.DrawStencil(device, shaders, planes.surface);
    const Surface depthOnly{planes.surface.depth, 0u, 0u, false, VK_FORMAT_D32_SFLOAT, 0, 0, swizzle};
    Require(Draw(device, shaders, depthOnly, {.depthTest = false}, PlaneExtent, Colors) == PlaneTexels, "the bind of the depth plane alone did not cover the plane");
    planes.StoreClearWords();
    Require(AgcDriver::Graphics::DepthSurfaceTexture(device.graphicsContext(), NoDescriptorWords, StencilTexture(planes.surface, planes.surface.htile), {}) != nullptr, "the stencil of a surface without its depth plane could not be sampled");
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(planes.surface.stencil, StencilBytes));
    device.WaitIdle();
    Require(Holding(planes.stencil, FirstClear) == StencilBytes, "a sampled HTILE clear was lost because another surface holds the depth plane");
}

void CheckHeldTextureAfterClear(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint32_t swizzle) {
    const SampledClearPlanes planes(swizzle);
    planes.DrawStencil(device, shaders, planes.surface);
    const auto& context = device.graphicsContext();
    const auto resource = StencilTexture(planes.surface, planes.surface.htile);
    const auto texture = AgcDriver::Graphics::DepthSurfaceTexture(context, NoDescriptorWords, resource, {});
    Require(texture != nullptr && AgcDriver::Graphics::DepthSurfaceHolds(context, resource, texture.get()), "the sampled stencil is not held by its surface");
    planes.StoreClearWords();
    Require(!AgcDriver::Graphics::DepthSurfaceHolds(context, resource, texture.get()), "a texture held from before an HTILE clear was reused without the clear");
    const auto again = AgcDriver::Graphics::DepthSurfaceTexture(context, NoDescriptorWords, resource, {});
    Require(again != nullptr && AgcDriver::Graphics::DepthSurfaceHolds(context, resource, again.get()), "a sampled HTILE clear was taken again at each use");
    device.WaitIdle();
}

void CheckColorTextureOverFormerDepth(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint32_t swizzle) {
    const SampledClearPlanes planes(swizzle);
    planes.DrawStencil(device, shaders, planes.surface);
    planes.StoreClearWords();
    auto resource = StencilTexture(planes.surface, planes.surface.htile);
    resource.baseAddress = planes.surface.depth;
    resource.format = 56u;
    resource.tileMode = AgcDriver::Graphics::TextureTileMode::kR64KBX;
    static_cast<void>(AgcDriver::Graphics::DepthSurfaceTexture(device.graphicsContext(), NoDescriptorWords, resource, {}));
    device.WaitIdle();
    Require(std::all_of(planes.htile, planes.htile + planes.htileBytes / sizeof(*planes.htile), [](std::uint32_t word) { return word == 0u; }), "sampling a color texture wrote into its DCC keys where a depth surface had its HTILE");
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(planes.surface.stencil, StencilBytes));
    device.WaitIdle();
    Require(Holding(planes.stencil, DrawnStencil) == StencilBytes, "the DCC keys of a color texture were taken for an HTILE clear");
}

void CheckSampledClearOfArraySlice(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint32_t swizzle) {
    const SampledClearPlanes planes(swizzle, 2u);
    planes.DrawStencil(device, shaders, planes.surface);
    auto second = planes.surface;
    second.depth += DepthBytes;
    second.stencil += StencilBytes;
    second.htile += planes.htileBytes;
    second.slice = 1u;
    planes.DrawStencil(device, shaders, second);
    planes.StoreClearWords(1u);
    auto resource = StencilTexture(planes.surface, planes.surface.htile);
    resource.dimension = AgcDriver::Graphics::TextureDimension::k2DArray;
    resource.depthOrLastArray = 1u;
    Require(AgcDriver::Graphics::DepthSurfaceTexture(device.graphicsContext(), NoDescriptorWords, resource, {}) != nullptr, "the stencil array could not be sampled");
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(planes.surface.stencil, 2u * StencilBytes));
    device.WaitIdle();
    Require(Holding(planes.stencil, DrawnStencil) == StencilBytes, "the HTILE clear of one array slice cleared another");
    Require(Holding(planes.stencil + StencilBytes, FirstClear) == StencilBytes, "the HTILE clear of the second array slice was not taken when the array was sampled");
}

void CheckSampledClearBesideFormerUser(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint32_t swizzle) {
    const SampledClearPlanes planes(swizzle, 2u);
    planes.DrawStencil(device, shaders, planes.surface);
    auto former = planes.surface;
    former.htile = 0u;
    planes.DrawStencil(device, shaders, former);
    auto next = planes.surface;
    next.depth += DepthBytes;
    next.stencil += StencilBytes;
    planes.DrawStencil(device, shaders, next);
    planes.StoreClearWords();
    Require(AgcDriver::Graphics::DepthSurfaceTexture(device.graphicsContext(), NoDescriptorWords, StencilTexture(next, next.htile), {}) != nullptr, "the stencil of the next user of an HTILE could not be sampled");
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(planes.surface.stencil, 2u * StencilBytes));
    device.WaitIdle();
    Require(Holding(planes.stencil + StencilBytes, FirstClear) == StencilBytes, "the HTILE clear of the next user was not taken when it was sampled");
    Require(Holding(planes.stencil, DrawnStencil) == StencilBytes, "a sampled HTILE clear reached a surface that no longer uses the HTILE");
}

void CheckSampledClearBesideOtherStencil(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint32_t swizzle) {
    const SampledClearPlanes planes(swizzle, 3u);
    auto other = planes.surface;
    other.stencil += StencilBytes;
    auto unsampled = other;
    unsampled.stencil += StencilBytes;
    planes.DrawStencil(device, shaders, unsampled);
    planes.DrawStencil(device, shaders, other);
    planes.DrawStencil(device, shaders, planes.surface);
    planes.StoreClearWords();
    for (const auto& sampled : {planes.surface, other}) Require(AgcDriver::Graphics::DepthSurfaceTexture(device.graphicsContext(), NoDescriptorWords, StencilTexture(sampled, sampled.htile), {}) != nullptr, "the stencil of one of three surfaces with the same depth plane could not be sampled");
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(planes.surface.stencil, 3u * StencilBytes));
    device.WaitIdle();
    Require(Holding(planes.stencil, FirstClear) == StencilBytes, "the HTILE clear was not taken when the stencil of one of three surfaces with the same depth plane was sampled");
    Require(Holding(planes.stencil + StencilBytes, FirstClear) == StencilBytes, "a second stencil plane sampled with the same HTILE did not take the clear that the first one took");
    Require(Holding(planes.stencil + 2u * StencilBytes, DrawnStencil) == StencilBytes, "a sampled HTILE clear reached a stencil plane with the same depth plane that was not sampled");
}

void CheckSampledClearBesideDepthOnlyHtile(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint32_t swizzle) {
    const SampledClearPlanes planes(swizzle, 2u);
    auto depthOnly = planes.surface;
    depthOnly.stencil += StencilBytes;
    depthOnly.htileStencil = false;
    planes.DrawStencil(device, shaders, depthOnly);
    planes.DrawStencil(device, shaders, planes.surface);
    planes.StoreClearWords();
    const auto& context = device.graphicsContext();
    const auto resource = StencilTexture(planes.surface, planes.surface.htile);
    const auto texture = AgcDriver::Graphics::DepthSurfaceTexture(context, NoDescriptorWords, resource, {});
    Require(texture != nullptr, "the stencil of a surface with stencil in its HTILE could not be sampled");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(AgcDriver::Graphics::DepthSurfaceTexture(context, NoDescriptorWords, StencilTexture(depthOnly, depthOnly.htile), {}) != nullptr, "the stencil of a surface with a depth-only HTILE could not be sampled");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(AgcDriver::Graphics::DepthSurfaceHolds(context, resource, texture.get()), "a stencil clear was taken again after a surface with a depth-only HTILE had been sampled");
    device.WaitIdle();
}

void CheckSampledStencilClearBesideDepthOnlyBind(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint32_t swizzle) {
    constexpr std::uint32_t StencilClearWord = 0xfffffcffu;
    const SampledClearPlanes planes(swizzle, 2u);
    auto depthOnly = planes.surface;
    depthOnly.depth += DepthBytes;
    depthOnly.stencil += StencilBytes;
    depthOnly.htileStencil = false;
    planes.DrawStencil(device, shaders, planes.surface);
    planes.StoreClearWords(0u, StencilClearWord);
    planes.DrawStencil(device, shaders, depthOnly);
    const auto& context = device.graphicsContext();
    const auto resource = StencilTexture(planes.surface, planes.surface.htile);
    const auto texture = AgcDriver::Graphics::DepthSurfaceTexture(context, NoDescriptorWords, resource, {});
    Require(texture != nullptr, "the stencil beside a bound depth-only HTILE could not be sampled");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(AgcDriver::Graphics::DepthSurfaceTexture(context, NoDescriptorWords, StencilTexture(depthOnly, depthOnly.htile), {}) != nullptr, "the stencil of a bound surface with a depth-only HTILE could not be sampled");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(AgcDriver::Graphics::DepthSurfaceHolds(context, resource, texture.get()), "a stencil clear was taken again after a bound surface with a depth-only HTILE had been sampled");
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(planes.surface.stencil, StencilBytes));
    device.WaitIdle();
    Require(Holding(planes.stencil, FirstClear) == StencilBytes, "a stencil clear was not taken beside a bound surface with a depth-only HTILE");
}

void CheckSampledClearOfSharedStencil(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint32_t swizzle, bool byDepth) {
    const SampledClearPlanes planes(swizzle, 3u);
    auto sharing = planes.surface;
    sharing.depth += DepthBytes;
    sharing.stencil += StencilBytes;
    auto depthOnly = sharing;
    depthOnly.depth += DepthBytes;
    depthOnly.htileStencil = false;
    planes.DrawStencil(device, shaders, depthOnly);
    planes.DrawStencil(device, shaders, sharing);
    planes.DrawStencil(device, shaders, planes.surface);
    planes.StoreClearWords();
    const auto& context = device.graphicsContext();
    const auto depthTexture = [](const Surface& surface) {
        auto resource = StencilTexture(surface, surface.htile);
        resource.baseAddress = surface.depth;
        resource.format = 22u;
        return resource;
    };
    Require(AgcDriver::Graphics::DepthSurfaceTexture(context, NoDescriptorWords, byDepth ? depthTexture(planes.surface) : StencilTexture(planes.surface, planes.surface.htile), {}) != nullptr, "the first of three surfaces with the same HTILE could not be sampled");
    Require(AgcDriver::Graphics::DepthSurfaceTexture(context, NoDescriptorWords, depthTexture(depthOnly), {}) != nullptr, "the depth of a surface with a depth-only HTILE could not be sampled");
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(planes.surface.stencil, 3u * StencilBytes));
    device.WaitIdle();
    Require(Holding(planes.stencil, FirstClear) == StencilBytes, "the stencil's HTILE clear was not taken when the first of three surfaces with the same HTILE was sampled");
    Require(Holding(planes.stencil + StencilBytes, DrawnStencil) == StencilBytes, "sampling a surface with a depth-only HTILE cleared the stencil plane that another surface shares with it");
}

void CheckReboundHtile(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint32_t swizzle) {
    auto* blocks = static_cast<std::byte*>(AllocateBlocks(DepthBytes + StencilBytes + Block));
    auto* depth = reinterpret_cast<float*>(blocks);
    auto* stencil = reinterpret_cast<std::uint8_t*>(blocks + DepthBytes);
    auto* htile = reinterpret_cast<std::uint32_t*>(blocks + DepthBytes + StencilBytes);
    const auto htileBytes = AgcDriver::Graphics::HtileMetadataBytes(PlaneExtent);
    std::fill(depth, depth + PlaneTexels, 1.0f);
    Fill(stencil, 0u);
    std::fill(htile, htile + htileBytes / sizeof(*htile), 0xffffffffu);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto stencilBase = reinterpret_cast<std::uintptr_t>(stencil);
    Surface surface{reinterpret_cast<std::uintptr_t>(depth), stencilBase, reinterpret_cast<std::uintptr_t>(htile), true, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, swizzle};
    const DrawOptions replace{.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x18u)};
    Require(Draw(device, shaders, surface, replace, PlaneExtent, Colors) == PlaneTexels, "the draw with stencil in the HTILE did not cover the plane");
    surface.htileStencil = false;
    Require(Draw(device, shaders, surface, replace, PlaneExtent, Colors) == PlaneTexels, "the draw with a depth-only HTILE did not cover the plane");
    std::fill(htile, htile + htileBytes / sizeof(*htile), 0u);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    AgcDriver::Graphics::NoteDepthMetadataFill(surface.htile, htileBytes, 0u);
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes));
    device.WaitIdle();
    Require(Holding(stencil, 0x18u) == StencilBytes, "a fill of a depth-only HTILE cleared the stencil of a surface that had stencil in its HTILE before");
}

void CheckClearOfFormerHtile(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint32_t swizzle) {
    constexpr float Drawn = 0.5f;
    auto* blocks = static_cast<std::byte*>(AllocateBlocks(DepthBytes + StencilBytes + 2u * Block));
    auto* depth = reinterpret_cast<float*>(blocks);
    auto* stencil = reinterpret_cast<std::uint8_t*>(blocks + DepthBytes);
    auto* htiles = reinterpret_cast<std::uint32_t*>(blocks + DepthBytes + StencilBytes);
    std::fill(depth, depth + PlaneTexels, 0.0f);
    Fill(stencil, 0u);
    std::fill(htiles, htiles + 2u * Block / sizeof(*htiles), 0xffffffffu);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto formerHtile = reinterpret_cast<std::uintptr_t>(htiles);
    Surface surface{reinterpret_cast<std::uintptr_t>(depth), reinterpret_cast<std::uintptr_t>(stencil), formerHtile, false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, swizzle};
    const DrawOptions write{.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS};
    Require(Draw(device, shaders, surface, write, PlaneExtent, Colors) == PlaneTexels, "the draw with the first HTILE did not cover the plane");
    surface.htile = formerHtile + Block;
    Require(Draw(device, shaders, surface, write, PlaneExtent, Colors) == PlaneTexels, "the draw with the second HTILE did not cover the plane");
    static_cast<void>(AgcDriver::Graphics::NoteHtileDepthClear(formerHtile, AgcDriver::Graphics::HtileMetadataBytes(PlaneExtent)));
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(surface.depth, DepthBytes));
    device.WaitIdle();
    Require(std::count(depth, depth + PlaneTexels, Drawn) == static_cast<std::ptrdiff_t>(PlaneTexels), "a shader clear of an HTILE the surface no longer uses cleared its depth");
}

void CheckStencilClearHandedOver(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint32_t swizzle) {
    constexpr std::uint8_t OwnerClear = 0x22u;
    constexpr std::uint8_t NextClear = 0x33u;
    auto* blocks = static_cast<std::byte*>(AllocateBlocks(2u * DepthBytes + StencilBytes + 2u * Block));
    auto* depth = reinterpret_cast<float*>(blocks);
    auto* stencil = reinterpret_cast<std::uint8_t*>(blocks + 2u * DepthBytes);
    auto* htiles = reinterpret_cast<std::uint32_t*>(blocks + 2u * DepthBytes + StencilBytes);
    const auto htileBytes = AgcDriver::Graphics::HtileMetadataBytes(PlaneExtent);
    std::fill(depth, depth + 2u * DepthBytes / sizeof(float), 1.0f);
    Fill(stencil, 0u);
    std::fill(htiles, htiles + 2u * Block / sizeof(*htiles), 0xffffffffu);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto stencilBase = reinterpret_cast<std::uintptr_t>(stencil);
    const auto sharedHtile = reinterpret_cast<std::uintptr_t>(htiles);
    const auto clearedHtile = sharedHtile + Block;
    const DrawOptions replace{.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x18u)};
    Surface owner{reinterpret_cast<std::uintptr_t>(depth), stencilBase, sharedHtile, true, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, OwnerClear, swizzle};
    Require(Draw(device, shaders, owner, replace, PlaneExtent, Colors) == PlaneTexels, "the owner's draw with the shared HTILE did not cover the plane");
    owner.htile = clearedHtile;
    Require(Draw(device, shaders, owner, replace, PlaneExtent, Colors) == PlaneTexels, "the owner's draw with its own HTILE did not cover the plane");
    std::fill(htiles + Block / sizeof(*htiles), htiles + (Block + htileBytes) / sizeof(*htiles), 0u);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    AgcDriver::Graphics::NoteDepthMetadataFill(clearedHtile, htileBytes, 0u);
    const Surface next{owner.depth + DepthBytes, stencilBase, sharedHtile, true, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, NextClear, swizzle};
    Require(Draw(device, shaders, next, {.depthTest = false, .stencilTest = false}, PlaneExtent, Colors) == PlaneTexels, "the draw of the next surface did not cover the plane");
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes));
    device.WaitIdle();
    Require(Holding(stencil, OwnerClear) == StencilBytes, "a stencil clear handed to another surface did not keep the clear value of the surface it was made for");
}

std::uint8_t* PendingStencil = nullptr;
constexpr std::uint8_t PendingStencilValue = 0x5au;

void LandPendingStencil(std::uint64_t address, std::size_t bytes) {
    const auto plane = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(PendingStencil));
    if (PendingStencil == nullptr || address >= plane + StencilBytes || plane >= address + bytes) return;
    Fill(std::exchange(PendingStencil, nullptr), PendingStencilValue);
}

void CheckPendingWriteBeforeSampling(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint32_t swizzle) {
    auto* blocks = static_cast<std::byte*>(AllocateBlocks(DepthBytes + StencilBytes));
    auto* depth = reinterpret_cast<float*>(blocks);
    auto* stencil = reinterpret_cast<std::uint8_t*>(blocks + DepthBytes);
    std::fill(depth, depth + PlaneTexels, 1.0f);
    Fill(stencil, 0u);
    const auto depthBase = reinterpret_cast<std::uintptr_t>(depth);
    const auto stencilBase = reinterpret_cast<std::uintptr_t>(stencil);
    AgcDriver::GuestMemory::Unwatch(depthBase, DepthBytes + StencilBytes);
    const Surface surface{depthBase, stencilBase, 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, swizzle};
    Require(Draw(device, shaders, surface, {.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x18u)}, PlaneExtent, Colors) == PlaneTexels, "the draw writing stencil before a pending write did not cover the plane");
    Require(!AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty(), "the stencil drawn before a pending write was not stored");
    device.WaitIdle();
    if (AgcDriver::GuestMemory::Watched(stencilBase, StencilBytes)) {
        std::puts("the drawn stencil plane is write-watched here: a GPU write pending over an unwatched plane is not exercised");
        return;
    }
    const auto previousHook = AgcDriver::GuestMemory::CurrentFlushHook();
    PendingStencil = stencil;
    AgcDriver::GuestMemory::SetFlushHook(&LandPendingStencil);
    bool sampled = false;
    try {
        sampled = SampleStencil(device, stencilBase);
    } catch (...) {
        AgcDriver::GuestMemory::SetFlushHook(previousHook);
        throw;
    }
    AgcDriver::GuestMemory::SetFlushHook(previousHook);
    Require(sampled, "the stencil under a pending write could not be sampled");
    Require(std::exchange(PendingStencil, nullptr) == nullptr, "sampling an unwatched stencil plane did not wait for the GPU write pending over it");
    device.WaitIdle();
    Require(Draw(device, shaders, surface, {.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, PendingStencilValue)}, PlaneExtent, Colors) == PlaneTexels, "the sampled stencil plane does not hold the GPU write that was pending over it");
}

void CheckGuestWriteBeforeRepeatedClears(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint32_t swizzle) {
    auto* blocks = static_cast<std::byte*>(AllocateBlocks(DepthBytes + StencilBytes + Block));
    auto* depth = reinterpret_cast<float*>(blocks);
    auto* stencil = reinterpret_cast<std::uint8_t*>(blocks + DepthBytes);
    auto* htile = reinterpret_cast<std::uint32_t*>(blocks + DepthBytes + StencilBytes);
    const auto htileBytes = AgcDriver::Graphics::HtileMetadataBytes(PlaneExtent);
    std::fill(depth, depth + PlaneTexels, 1.0f);
    Fill(stencil, 0u);
    std::fill(htile, htile + htileBytes / sizeof(*htile), 0xffffffffu);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto stencilBase = reinterpret_cast<std::uintptr_t>(stencil);
    const Surface surface{reinterpret_cast<std::uintptr_t>(depth), stencilBase, reinterpret_cast<std::uintptr_t>(htile), true, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, swizzle};
    Require(Draw(device, shaders, surface, {.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x18u)}, PlaneExtent, Colors) == PlaneTexels, "the draw before the guest write did not cover the plane");
    Require(!AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty(), "the stencil drawn before the guest write was not stored");
    device.WaitIdle();
    Require(Holding(stencil, 0x18u) == StencilBytes, "the stencil drawn before the guest write did not reach guest memory");
    Fill(stencil, 0x77u);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    for (int clear = 0; clear < 2; ++clear) {
        std::fill(htile, htile + htileBytes / sizeof(*htile), 0u);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        AgcDriver::Graphics::NoteDepthMetadataFill(surface.htile, htileBytes, 0u);
    }
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes));
    device.WaitIdle();
    Require(Holding(stencil, 0x77u) == StencilBytes, "stale stencil planes re-marked by HTILE clears were stored over the guest's write after their last store");
    Require(AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty(), "a stencil plane the guest wrote after its last store stayed stale");
}

#ifdef __linux__
struct SharedPlanes {
    int file = -1;
    std::uintptr_t begin = 0;
    std::size_t bytes = 0;
    std::uint64_t offset = 0;
};
SharedPlanes sharedPlanes;

bool ResolveSharedPlanes(std::uintptr_t address, std::size_t bytes, int* file, std::uint64_t* offset) {
    if (sharedPlanes.file < 0 || bytes == 0 || address < sharedPlanes.begin || address - sharedPlanes.begin >= sharedPlanes.bytes || bytes > sharedPlanes.bytes - (address - sharedPlanes.begin)) return false;
    *file = fcntl(sharedPlanes.file, F_DUPFD_CLOEXEC, 0);
    *offset = sharedPlanes.offset + (address - sharedPlanes.begin);
    return *file >= 0;
}
#endif

void* AllocateSharedBlocks(std::size_t bytes) {
#ifdef __linux__
    const int file = memfd_create("stencil-plane-memory", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    Require(file >= 0, "cannot create the shared depth and stencil planes");
    Require(ftruncate(file, static_cast<off_t>(bytes + Block)) == 0 && fcntl(file, F_ADD_SEALS, F_SEAL_SHRINK) == 0, "cannot size the shared depth and stencil planes");
    void* raw = mmap(nullptr, bytes + Block, PROT_READ | PROT_WRITE, MAP_SHARED, file, 0);
    Require(raw != MAP_FAILED, "cannot map the shared depth and stencil planes");
    const auto begin = reinterpret_cast<std::uintptr_t>(raw);
    const auto aligned = (begin + Block - 1) & ~static_cast<std::uintptr_t>(Block - 1);
    if (aligned != begin) munmap(raw, aligned - begin);
    if (aligned + bytes != begin + bytes + Block) munmap(reinterpret_cast<void*>(aligned + bytes), begin + Block - aligned);
    sharedPlanes = {file, aligned, bytes, aligned - begin};
    GuestArena::GuestArenaSetSharedBacking_nid_postfix(ResolveSharedPlanes);
    void* block = reinterpret_cast<void*>(aligned);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
    GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    return block;
#else
    return AllocateBlocks(bytes);
#endif
}

void CheckRewatchAfterStencilWrite(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint32_t swizzle, int mode) {
    auto* blocks = static_cast<std::byte*>(AllocateBlocks(DepthBytes + StencilBytes));
    auto* depth = reinterpret_cast<float*>(blocks);
    auto* stencil = reinterpret_cast<std::uint8_t*>(blocks + DepthBytes);
    std::fill(depth, depth + PlaneTexels, 1.0f);
    Fill(stencil, 0u);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto stencilBase = reinterpret_cast<std::uintptr_t>(stencil);
    const Surface surface{reinterpret_cast<std::uintptr_t>(depth), stencilBase, 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, swizzle};
    const auto draw = [&](const DrawOptions& options) { return Draw(device, shaders, surface, options, PlaneExtent, Colors); };
    Require(draw({.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x18u)}) == PlaneTexels, "the rewatch stencil setup draw did not cover the plane");
    Require(!AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty(), "the rewatch stencil setup did not store the plane");
    device.WaitIdle();
    Require(Holding(stencil, 0x18u) == StencilBytes, "the rewatch stencil setup did not reach guest memory");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(draw({.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x2bu)}) == PlaneTexels, "the divergent rewatch stencil draw did not cover the plane");
    device.WaitIdle();

    const bool watched = AgcDriver::GuestMemory::RewatchSupported() && AgcDriver::GuestMemory::WriteWatched() && AgcDriver::GuestMemory::Watched(stencilBase, StencilBytes);
    if (mode != 0 && watched) {
        Fill(stencil, mode == 1 ? 0x18u : 0x77u);
        Require(AgcDriver::GuestMemory::CollectWrites(stencilBase, StencilBytes) != 0, "the rewatch stencil guest write was not collected");
    }
    if (watched) {
        AgcDriver::GuestMemory::Unwatch(stencilBase, StencilBytes);
        const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> span{{{stencilBase, stencilBase + StencilBytes}}};
        AgcDriver::GuestMemory::Rewatch(span);
    }
    Require(draw({.depthTest = false, .stencilTest = false}) == PlaneTexels, "the read-only rebind after a stencil rewatch did not cover the plane");
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes));
    device.WaitIdle();
    const auto expected = !watched || mode == 0 ? 0x2bu : mode == 1 ? 0x18u : 0x77u;
    const char* failure = !watched ? "a stencil plane without write tracking kept the wrong GPU result" : mode == 0 ? "a rewatch alone was treated as a guest stencil write" : mode == 1 ? "a genuine same-value stencil write before a rewatch was lost" : "a changed-value stencil write before a rewatch was lost";
    Require(Holding(stencil, expected) == StencilBytes, failure);
}

void CheckReconciledImportSettles(AgcDriver::VulkanDevice& device) {
    if (!AgcDriver::GuestMemory::RewatchSupported() || !AgcDriver::GuestMemory::WriteWatched()) {
        std::puts("the reconciled import cannot settle without the Windows write watch; skipped");
        return;
    }
    if (std::getenv("APS5_NO_HOST_IMPORT") != nullptr) {
        std::puts("the reconciled import needs host imports, which APS5_NO_HOST_IMPORT disables; skipped");
        return;
    }
    constexpr std::uint64_t Window = 8ull << 20u;
    auto* raw = AllocateBlocks(static_cast<std::size_t>(2 * Window));
    const auto base = (reinterpret_cast<std::uintptr_t>(raw) + Window - 1) & ~static_cast<std::uintptr_t>(Window - 1);
    auto* memory = reinterpret_cast<std::byte*>(base);
    const auto neighbour = base + Window - Block;
    Require(AgcDriver::GuestMemory::Watched(base, Block), "the reconciled import test range is not write-watched");
    const auto context = device.graphicsContext();
    AgcDriver::Graphics::SetHostImportWindow(Window);
    AgcDriver::Graphics::SetImportWatch(context, AgcDriver::Graphics::ImportWatch::Unwatch);
    {
        GuestAllocations::Mutation partitioned;
        partitioned.Remove(raw);
        partitioned.Add(memory, Block, true, true, true);
        partitioned.Add(reinterpret_cast<void*>(neighbour), Block, true, true, true);
    }
    Require(AgcDriver::Graphics::HostImportFor(context, base, Block, AgcDriver::Graphics::ImportRequester::Access) != nullptr, "the reconciled import test range was not imported");
    Require(!AgcDriver::GuestMemory::Watched(base, Block), "the reconciled import stayed write-watched");
    const auto proof = AgcDriver::Graphics::HostImportsIdentity(context);
    {
        GuestAllocations::Mutation changed;
        changed.Protect(reinterpret_cast<void*>(neighbour), Block, true, true, true, [] {});
    }
    Require(AgcDriver::Graphics::HostImportsReconciledUnchanged(context, proof), "the reconciled import test lost its import proof");
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> span{{{base, base + Block}}};
    AgcDriver::GuestMemory::RewatchSettled(span);
    Require(AgcDriver::GuestMemory::Watched(base, Block), "a reconciled import could not settle back onto the write watch");
    AgcDriver::Graphics::ClearHostImports(device.Device());
    GuestAllocations::Mutation().Remove(memory);
    GuestAllocations::Mutation().Remove(reinterpret_cast<void*>(neighbour));
    AgcDriver::Graphics::SetHostImportWindow(0);
    AgcDriver::Graphics::SetImportWatch(context, AgcDriver::Graphics::ImportWatch::Watch);
}

constexpr auto ContentionLimit = std::chrono::seconds(5);

struct StoreContention {
    std::counting_semaphore<> released{0};
    std::counting_semaphore<> held{0};
    std::counting_semaphore<> waiting{0};
    std::atomic<std::thread::id> storing{};
    std::atomic<bool> stored{false};
};
StoreContention Contention;

void YieldGpuLock() {
    if (std::this_thread::get_id() != Contention.storing.load()) return;
    Contention.released.release();
    static_cast<void>(Contention.held.try_acquire_for(ContentionLimit));
}

void NoteGpuLockWait() {
    if (std::this_thread::get_id() == Contention.storing.load()) Contention.waiting.release();
}

void CheckStencilStoreLockOrder(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint32_t swizzle) {
    auto* blocks = static_cast<std::byte*>(AllocateBlocks(DepthBytes + StencilBytes));
    auto* depth = reinterpret_cast<float*>(blocks);
    auto* stencil = reinterpret_cast<std::uint8_t*>(blocks + DepthBytes);
    std::fill(depth, depth + DepthBytes / sizeof(float), 1.0f);
    Fill(stencil, 0u);
    const auto stencilBase = reinterpret_cast<std::uintptr_t>(stencil);
    if (AgcDriver::GuestMemory::Watched(stencilBase, StencilBytes)) AgcDriver::GuestMemory::Unwatch(stencilBase, StencilBytes);
    Require(!AgcDriver::GuestMemory::Watched(stencilBase, StencilBytes), "the stencil plane of the lock order check stayed write-watched");
    const Surface surface{reinterpret_cast<std::uintptr_t>(depth), stencilBase, 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, swizzle};
    Require(Draw(device, shaders, surface, {.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x18u)}, PlaneExtent, Colors) == PlaneTexels, "the draw of the lock order check did not cover the plane");

    const auto vulkan = device.graphicsContext().device;
    bool reachable = true;
    unsigned contended = 0;
    std::thread holder([&] {
        for (Contention.released.acquire(); !Contention.stored; Contention.released.acquire()) {
            std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
            Contention.held.release();
            if (Contention.waiting.try_acquire_for(ContentionLimit) && !Contention.stored) ++contended;
            std::binary_semaphore answered{0};
            std::thread lookup([&] {
                static_cast<void>(AgcDriver::Graphics::DepthSurfaceOverlaps(vulkan, surface.depth, DepthBytes));
                answered.release();
            });
            reachable = answered.try_acquire_for(ContentionLimit);
            if (!reachable) Contention.storing = std::thread::id{};
            gpu.unlock();
            lookup.join();
        }
    });
    AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(&NoteGpuLockWait);
    AgcDriver::GuestMemory::SetGpuUnlockHook(&YieldGpuLock);
    Contention.storing = std::this_thread::get_id();
    const auto endContention = [&] {
        Contention.storing = std::thread::id{};
        Contention.stored = true;
        Contention.waiting.release();
        Contention.released.release();
        holder.join();
        AgcDriver::GuestMemory::SetGpuUnlockHook(nullptr);
        AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(nullptr);
    };
    bool stored = false;
    try {
        stored = !AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty();
    } catch (...) {
        endContention();
        throw;
    }
    endContention();
    device.WaitIdle();
    Require(stored && Holding(stencil, 0x18u) == StencilBytes, "a stencil plane store did not reach guest memory while another thread took the GPU lock in between");
    Require(contended != 0, "no other thread held the GPU lock when the stencil plane store asked for it");
    Require(reachable, "a stencil plane store waits for the GPU lock with the depth surfaces locked, so a thread that has the GPU lock and looks one up never ends");
}

void CheckReusedStencilPlane(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint32_t swizzle) {
    auto* blocks = static_cast<std::byte*>(AllocateSharedBlocks(DepthBytes + StencilBytes));
    auto* depth = reinterpret_cast<float*>(blocks);
    auto* stencil = reinterpret_cast<std::uint8_t*>(blocks + DepthBytes);
    std::fill(depth, depth + DepthBytes / sizeof(float), 1.0f);
    Fill(stencil, 0u);
    const auto stencilBase = reinterpret_cast<std::uintptr_t>(stencil);
    const Surface surface{reinterpret_cast<std::uintptr_t>(depth), stencilBase, 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, swizzle};
    const auto draw = [&](std::uint8_t reference) {
        Require(Draw(device, shaders, surface, {.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, reference)}, PlaneExtent, Colors) == PlaneTexels, "a draw writing stencil over the reused plane did not cover it");
    };
    draw(0x18u);
    Require(!AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty(), "a read of the shared stencil plane after a draw stored nothing");
    device.WaitIdle();
    Require(Holding(stencil, 0x18u) == StencilBytes, "the stencil drawn into the shared plane did not reach guest memory");
    if (!AgcDriver::GuestMemory::Watched(stencilBase, StencilBytes)) {
        std::puts("the shared stencil plane is not write-watched here: a guest reusing the plane's memory is not exercised");
        return;
    }
    constexpr std::size_t RecordBytes = 0x30;
    constexpr std::array<std::size_t, 3> RecordOffsets{0x1000, 0x7dd0, StencilBytes - RecordBytes};
    const auto writeRecords = [&](std::uint8_t value) {
        for (const auto offset : RecordOffsets) std::fill(stencil + offset, stencil + offset + RecordBytes, value);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    };
    const auto recordsHold = [&](std::uint8_t value) {
        return std::all_of(RecordOffsets.begin(), RecordOffsets.end(), [&](std::size_t offset) { return std::all_of(stencil + offset, stencil + offset + RecordBytes, [&](std::uint8_t byte) { return byte == value; }); });
    };

    draw(0x66u);
    Fill(stencil, 0x77u);
    const bool storedOverFill = !AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty();
    device.WaitIdle();
    Require(Holding(stencil, 0x77u) == StencilBytes, "a read of a stencil plane the guest wrote over after a draw stored the stencil drawn before the write over the guest's bytes");
    Require(!storedOverFill, "a read of a stencil plane the guest wrote over after a draw stored the stencil drawn before the write");

    draw(0x2bu);
    writeRecords(0x7au);
    AgcDriver::Graphics::RetireDepthSurfaces(device.graphicsContext().device, surface.depth, DepthBytes);
    device.WaitIdle();
    Require(recordsHold(0x7au), "retiring the surface stored the stencil drawn before the guest wrote records into the plane over them");
    Require(AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty(), "a read of the stencil plane whose retired surface's stencil was dropped stored it");

    draw(0x4du);
    writeRecords(0x3cu);
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(surface.depth, DepthBytes + StencilBytes, AgcDriver::Graphics::DepthPlaneScope::Whole));
    device.WaitIdle();
    Require(recordsHold(0x3cu), "a whole read of the planes stored the stencil drawn before the guest wrote records into the plane over them");

    writeRecords(0x5eu);
    draw(0x18u);
    Require(!AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty(), "a read of the stencil plane drawn after the guest's records stored nothing");
    device.WaitIdle();
    Require(Holding(stencil, 0x18u) == StencilBytes, "the stencil drawn after the guest wrote records did not reach guest memory over them");
}

std::uint8_t* guestWrittenStencil = nullptr;

void GuestWritesStencilDuringStore(std::uint64_t address, std::size_t) {
    if (guestWrittenStencil == nullptr || address != reinterpret_cast<std::uintptr_t>(guestWrittenStencil)) return;
    std::fill(guestWrittenStencil, guestWrittenStencil + StencilBytes, std::uint8_t{0x05});
    guestWrittenStencil = nullptr;
}

int CheckGuestWriteDuringStore(AgcDriver::VulkanDevice& device) {
    auto* blocks = static_cast<std::byte*>(AllocateBlocks(DepthBytes + StencilBytes));
    auto* stencil = reinterpret_cast<std::uint8_t*>(blocks + DepthBytes);
    std::fill(reinterpret_cast<float*>(blocks), reinterpret_cast<float*>(blocks + DepthBytes), 1.0f);
    Fill(stencil, 0u);
    const auto stencilBase = reinterpret_cast<std::uintptr_t>(stencil);
    if (!AgcDriver::GuestMemory::Watched(stencilBase, StencilBytes)) return VulkanTestSkipped;
    const auto shaders = Compile(device);
    const Surface surface{reinterpret_cast<std::uintptr_t>(blocks), stencilBase, 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX)};
    const auto draw = [&](const DrawOptions& options) { return Draw(device, shaders, surface, options, PlaneExtent, Colors); };
    Require(draw({.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x18u)}) == PlaneTexels, "the draw writing stencil before a guest write during its store did not cover the plane");
    guestWrittenStencil = stencil;
    AgcDriver::Graphics::StorageTexture::SetStoreHookForTest(AgcDriver::Graphics::StorageTexture::StoreStep::RoundTrip, GuestWritesStencilDuringStore);
    Require(!AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty(), "a read of the drawn stencil plane stored nothing");
    AgcDriver::Graphics::StorageTexture::SetStoreHookForTest(AgcDriver::Graphics::StorageTexture::StoreStep::RoundTrip, nullptr);
    Require(guestWrittenStencil == nullptr, "the stencil store made no round trip through the CPU");
    device.WaitIdle();
    Require(Holding(stencil, 0x05u) == StencilBytes, "a stencil store replaced the guest's write made during it");
    Require(draw({.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, 0x05u)}) == PlaneTexels, "a draw after a stencil store does not see what the guest wrote during it");
    std::puts("stencil plane guest write during store test passed");
    return 0;
}

constexpr VkExtent2D LeftExtent{512, 256};
constexpr std::size_t LeftTexels = static_cast<std::size_t>(LeftExtent.width) * LeftExtent.height;
constexpr std::size_t LeftStencilBytes = 2u * Block;
constexpr std::size_t LeftDepthBytes = 8u * Block;
constexpr std::size_t LateGuestBytes = 256;
constexpr std::size_t LeftPageBytes = 4096;
constexpr std::uint8_t LateGuestStencil = 0x01;
constexpr std::uint8_t ClearedStencil = 0x7f;
constexpr std::uint8_t NewerStencil = 0x2b;
constexpr std::uint32_t ExpandedHtile = 0xffffffffu;
alignas(256) std::array<std::byte, LeftTexels * 4u> LeftColors{};
std::function<void()> duringLeftStore;

void RunDuringLeftStore(std::uint64_t, std::size_t) {
    if (const auto run = std::exchange(duringLeftStore, nullptr)) run();
}

void RunBeforeLeftBytes(std::uint64_t address, std::size_t bytes, bool stored) {
    if (!stored) RunDuringLeftStore(address, bytes);
}

void RunBehindLeftBytes(std::uint64_t address, std::size_t bytes, bool stored) {
    if (stored) RunDuringLeftStore(address, bytes);
}

struct LeftPlane {
    AgcDriver::VulkanDevice& device;
    const DepthFastClearHarness::Shaders& shaders;
    std::byte* blocks = static_cast<std::byte*>(AllocateBlocks(2u * LeftDepthBytes + LeftStencilBytes + 2u * Block));
    std::uint8_t* stencil = reinterpret_cast<std::uint8_t*>(blocks + 2u * LeftDepthBytes);
    std::uint32_t* htile = reinterpret_cast<std::uint32_t*>(blocks + 2u * LeftDepthBytes + LeftStencilBytes);
    std::size_t htileBytes = AgcDriver::Graphics::HtileMetadataBytes(LeftExtent);
    std::uintptr_t stencilBase = reinterpret_cast<std::uintptr_t>(stencil);
    Surface surface{reinterpret_cast<std::uintptr_t>(blocks), stencilBase, reinterpret_cast<std::uintptr_t>(htile), true, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, ClearedStencil, AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX)};

    LeftPlane(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, bool partlyWatched) : device(device), shaders(shaders) {
        Require(htileBytes <= Block, "the clear metadata of the plane left to the guest does not fit its allocation");
        std::fill(reinterpret_cast<float*>(blocks), reinterpret_cast<float*>(blocks + 2u * LeftDepthBytes), 1.0f);
        std::fill(htile, htile + 2u * Block / sizeof(*htile), ExpandedHtile);
        GuestFills(0u, LeftStencilBytes);
        if (partlyWatched) AgcDriver::GuestMemory::Unwatch(stencilBase + Block, Block);
        Require(AgcDriver::GuestMemory::Watched(stencilBase, Block) && AgcDriver::GuestMemory::Watched(stencilBase, LeftStencilBytes) != partlyWatched, "the stencil plane is not write-watched as the test needs it");
        WritesStencil();
    }

    void GuestFills(std::uint8_t value, std::size_t bytes) const {
        std::fill(stencil, stencil + bytes, value);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    std::size_t Holds(std::uint8_t value) const { return static_cast<std::size_t>(std::count(stencil, stencil + LeftStencilBytes, value)); }

    std::uint32_t Draws(const VkStencilOpState& state) const {
        return Draw(device, shaders, surface, {.depthTest = false, .stencilTest = true, .stencil = state}, LeftExtent, LeftColors);
    }

    void WritesStencil(bool depthWrite = false) const {
        const auto covered = Draw(device, shaders, surface, {.depthTest = depthWrite, .depthWrite = depthWrite, .depthCompare = VK_COMPARE_OP_ALWAYS, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, DrawnStencil)}, LeftExtent, LeftColors);
        Require(covered == LeftTexels, "a draw writing stencil did not cover the plane");
    }

    std::uint32_t Shows(std::uint8_t value) const { return Draws(Stencil(VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, value)); }

    void Flushes(std::uint64_t address, std::size_t bytes) const {
        static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(address, bytes));
        device.WaitIdle();
    }

    void FlushesStencil() const { Flushes(stencilBase, LeftStencilBytes); }

    void FillsHtile(std::uint32_t pattern, std::size_t bytes) const {
        std::fill(htile, htile + bytes / sizeof(*htile), pattern);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        AgcDriver::Graphics::NoteDepthMetadataFill(surface.htile, bytes, pattern);
    }

    void Clears() const { FillsHtile(0u, htileBytes); }

    void StoresBesideGuestWrite(const std::function<void()>& store, const std::function<void()>& then = {}) const {
        duringLeftStore = [&] {
            std::fill(stencil, stencil + LateGuestBytes, LateGuestStencil);
            if (then) then();
        };
        AgcDriver::Graphics::StorageTexture::SetStoreHookForTest(AgcDriver::Graphics::StorageTexture::StoreStep::RoundTrip, RunDuringLeftStore);
        store();
        AgcDriver::Graphics::StorageTexture::SetStoreHookForTest(AgcDriver::Graphics::StorageTexture::StoreStep::RoundTrip, nullptr);
        Require(!duringLeftStore, "the stencil store made no round trip through the CPU");
        device.WaitIdle();
        Require(Holds(LateGuestStencil) == LateGuestBytes && Holds(DrawnStencil) >= Block, "a stencil store did not keep the guest's write made during it beside its own results");
    }

    void StoresBesideGuestWrite() const {
        StoresBesideGuestWrite([this] { FlushesStencil(); });
    }

    void ShowsGuestWriteInsideStore(void (*hook)(std::uint64_t, std::size_t, bool), std::size_t left) const {
        duringLeftStore = [this] { std::fill(stencil, stencil + LateGuestBytes, LateGuestStencil); };
        AgcDriver::GuestMemory::SetWriteChangedHookForTest(hook);
        FlushesStencil();
        AgcDriver::GuestMemory::SetWriteChangedHookForTest(nullptr);
        Require(!duringLeftStore, "the stencil store stored no bytes from the CPU");
        Require(Holds(LateGuestStencil) == LateGuestBytes && Holds(DrawnStencil) == LeftStencilBytes - left, "a stencil store did not keep the guest's write made inside it beside its own results");
        const auto shown = Shows(LateGuestStencil);
        Require(shown == LateGuestBytes, "a draw sees " + std::to_string(shown) + " of the " + std::to_string(LateGuestBytes) + " bytes the guest wrote");
    }

    void StoresAround(const LeftPlane& gap, const std::function<void()>& work) const {
        const auto begin = std::min(stencilBase, gap.stencilBase);
        const auto bytes = std::max(stencilBase, gap.stencilBase) + LeftStencilBytes - begin;
        duringLeftStore = [this] { std::fill(stencil, stencil + LateGuestBytes, LateGuestStencil); };
        AgcDriver::Graphics::StorageTexture::SetStoreHookForTest(AgcDriver::Graphics::StorageTexture::StoreStep::RoundTrip, RunDuringLeftStore);
        StoreGap::Around(gap.stencilBase, work, [&] { Flushes(begin, bytes); });
        AgcDriver::Graphics::StorageTexture::SetStoreHookForTest(AgcDriver::Graphics::StorageTexture::StoreStep::RoundTrip, nullptr);
        Require(!duringLeftStore, "the stencil store made no round trip through the CPU");
    }

    void KeepsGuestWriteBehindStore(const LeftPlane& gap, bool newerDraw) const {
        const auto begin = std::min(stencilBase, gap.stencilBase);
        const auto bytes = std::max(stencilBase, gap.stencilBase) + LeftStencilBytes - begin;
        StoreGap::Around(gap.stencilBase, [&] {
            Require(Holds(DrawnStencil) == LeftStencilBytes, "the plane was not stored before the other one");
            if (newerDraw) Require(Draws(Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, NewerStencil)) == LeftTexels, "the newer draw did not cover the plane");
            GuestFills(LateGuestStencil, LeftStencilBytes);
            AgcDriver::GuestMemory::CollectWritesUncached(stencilBase, LeftStencilBytes);
        }, [&] { Flushes(begin, bytes); });
        AgcDriver::GuestMemory::BumpCollectEpoch();
        const auto shown = Shows(LateGuestStencil);
        Require(shown == LeftTexels, "a draw sees " + std::to_string(shown) + " bytes of a guest write behind the store");
        FlushesStencil();
        Require(Holds(LateGuestStencil) == LeftStencilBytes, "a stencil store took a guest write behind the store before");
    }

    void KeepsNewerDraw(const LeftPlane& gap) const {
        StoresAround(gap, [this] { Require(Draws(Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, NewerStencil)) == LeftTexels, "the newer draw did not cover the plane"); });
        FlushesStencil();
        Require(Holds(NewerStencil) == LeftStencilBytes, "a stencil store took " + std::to_string(LeftStencilBytes - Holds(NewerStencil)) + " bytes of a newer draw");
    }

    void KeepsNewerClear(const LeftPlane& gap) const {
        StoresAround(gap, [this] {
            Clears();
            Require(Shows(ClearedStencil) == LeftTexels, "a draw does not see the newer clear");
        });
        HoldsClear();
    }

    void KeepsDrawReadingPlane() const {
        const auto vertices = std::as_bytes(std::span(DepthFastClearHarness::Triangles()));
        auto* before = reinterpret_cast<std::byte*>(stencil) - vertices.size();
        std::memcpy(before, vertices.data(), vertices.size());
        const auto reader = Compile(device, before, 2u * static_cast<std::uint32_t>(DepthFastClearHarness::Triangles().size()));
        StoresBesideGuestWrite([&] {
            Require(Draw(device, reader, surface, {.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, NewerStencil)}, LeftExtent, LeftColors) == LeftTexels, "a draw with a vertex buffer that reaches into the plane did not cover it");
        });
        FlushesStencil();
        Require(Holds(NewerStencil) == LeftStencilBytes, "a store inside a draw took " + std::to_string(LeftStencilBytes - Holds(NewerStencil)) + " bytes of that draw");
    }

    void KeepsGuestWrite(std::uint8_t value) const {
        FlushesStencil();
        Require(Holds(value) == LateGuestBytes, "a flush replaced the guest's write");
        Require(Shows(value) == LateGuestBytes, "a draw does not see the guest's write");
    }

    void IsRecordedAs(std::uint8_t value, std::size_t expected) const {
        std::size_t recorded = 0;
        std::size_t matching = 0;
        static_cast<void>(AgcDriver::Graphics::ReadHostDepthPlanes([&](std::uint64_t address, std::span<const std::byte> bytes) {
            if (address < stencilBase || address >= stencilBase + LeftStencilBytes) return;
            recorded += bytes.size();
            matching += static_cast<std::size_t>(std::count(bytes.begin(), bytes.end(), std::byte{value}));
        }));
        Require(recorded == expected && matching == expected, "a frame capture recorded " + std::to_string(recorded) + " stencil bytes, " + std::to_string(matching) + " of them as expected, instead of " + std::to_string(expected));
    }

    void ShowsGuestWriteThroughBothSlices() {
        for (const std::uint32_t slice : {1u, 0u}) {
            surface.slice = slice;
            Require(Shows(LateGuestStencil) == LateGuestBytes, "a draw through slice " + std::to_string(slice) + " does not see the guest's write");
        }
    }

    void KeepsGuestWriteOverClear(std::uint8_t value) const {
        FlushesStencil();
        Require(std::all_of(stencil, stencil + LateGuestBytes, [&](std::uint8_t byte) { return byte == value; }) && Holds(ClearedStencil) == 0u, "a clear replaced the guest's write");
    }

    void HoldsClear() const {
        FlushesStencil();
        Require(Holds(ClearedStencil) == LeftStencilBytes, "a stencil clear did not reach guest memory");
        Require(Shows(ClearedStencil) == LeftTexels, "a draw does not see the stencil clear");
    }
};

struct LeftCase {
    const char* name;
    void (*run)(LeftPlane&);
    bool whollyWatched = false;
};

constexpr LeftCase LeftCases[]{
    {"draw", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        Require(plane.Shows(LateGuestStencil) == LateGuestBytes, "a draw does not see the guest's write");
    }},
    {"draw after a guest write before the stored bytes", [](LeftPlane& plane) { plane.ShowsGuestWriteInsideStore(RunBeforeLeftBytes, LeftPageBytes); }},
    {"draw after a guest write behind the stored bytes", [](LeftPlane& plane) { plane.ShowsGuestWriteInsideStore(RunBehindLeftBytes, LateGuestBytes); }},
    {"draw writing stencil", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.WritesStencil();
        plane.FlushesStencil();
        Require(plane.Holds(DrawnStencil) == LeftStencilBytes, "a draw writing stencil did not reach guest memory");
    }},
    {"draw through another surface", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.surface.depth += LeftDepthBytes;
        Require(plane.Shows(LateGuestStencil) == LateGuestBytes, "a draw does not see the guest's write");
    }},
    {"draw through another slice", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.ShowsGuestWriteThroughBothSlices();
    }},
    {"store by a draw through another slice", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite([&] {
            plane.surface.slice = 1u;
            static_cast<void>(plane.Shows(DrawnStencil));
        });
        plane.ShowsGuestWriteThroughBothSlices();
    }},
    {"guest clear", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.GuestFills(0u, LeftStencilBytes);
        Require(plane.Shows(0u) == LeftTexels, "a draw does not see the guest's clear");
    }},
    {"guest clear after a retire", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite([&] { AgcDriver::Graphics::RetireDepthSurfaces(plane.device.graphicsContext().device, plane.surface.depth, LeftDepthBytes); });
        plane.GuestFills(0u, LeftStencilBytes);
        Require(plane.Shows(0u) == LeftTexels, "a draw does not see the guest's clear");
    }},
    {"clear", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.Clears();
        plane.HoldsClear();
    }},
    {"frame capture", [](LeftPlane& plane) {
        plane.IsRecordedAs(DrawnStencil, LeftStencilBytes);
        plane.StoresBesideGuestWrite();
        plane.IsRecordedAs(DrawnStencil, 0u);
        Require(plane.Shows(LateGuestStencil) == LateGuestBytes, "a draw behind a frame capture does not see the guest's write");
    }},
    {"frame capture of a clear", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.Clears();
        plane.IsRecordedAs(ClearedStencil, LeftStencilBytes);
        plane.HoldsClear();
    }},
    {"clear and draw", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.Clears();
        Require(plane.Shows(ClearedStencil) == LeftTexels, "a draw does not see the stencil clear");
        plane.HoldsClear();
    }},
    {"clear and draw through another surface", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.Clears();
        plane.surface.depth += LeftDepthBytes;
        plane.surface.htile += Block;
        Require(plane.Shows(ClearedStencil) == LeftTexels, "a draw does not see the stencil clear");
        plane.HoldsClear();
    }},
    {"clear and draw through another surface with the same HTILE", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.Clears();
        plane.surface.depth += LeftDepthBytes;
        Require(plane.Shows(ClearedStencil) == LeftTexels, "a draw does not see the stencil clear");
        plane.HoldsClear();
    }},
    {"clear taken by a depth store", [](LeftPlane& plane) {
        plane.WritesStencil(true);
        plane.StoresBesideGuestWrite();
        plane.Clears();
        Require(AgcDriver::Graphics::DepthPlanesStaleOver(plane.surface.depth, LeftDepthBytes), "the depth plane has nothing to store");
        plane.Flushes(plane.surface.depth, LeftDepthBytes);
        Require(!AgcDriver::Graphics::DepthPlanesStaleOver(plane.surface.depth, LeftDepthBytes) && AgcDriver::Graphics::DepthPlanesStaleOver(plane.stencilBase, LeftStencilBytes), "the depth plane was not stored on its own");
        plane.HoldsClear();
    }},
    {"clear and retire", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.Clears();
        AgcDriver::Graphics::RetireDepthSurfaces(plane.device.graphicsContext().device, plane.surface.depth, LeftDepthBytes);
        plane.device.WaitIdle();
        Require(plane.Holds(ClearedStencil) == LeftStencilBytes, "a retire did not store the stencil clear");
        Require(plane.Shows(ClearedStencil) == LeftTexels, "a draw does not see the stencil clear");
    }},
    {"newer draw before the store", [](LeftPlane& plane) { plane.KeepsNewerDraw(plane); }},
    {"newer draw after the store", [](LeftPlane& plane) { plane.KeepsNewerDraw(LeftPlane(plane.device, plane.shaders, false)); }},
    {"guest write after the store", [](LeftPlane& plane) { plane.KeepsGuestWriteBehindStore(LeftPlane(plane.device, plane.shaders, false), false); }},
    {"guest write behind a newer draw after the store", [](LeftPlane& plane) { plane.KeepsGuestWriteBehindStore(LeftPlane(plane.device, plane.shaders, false), true); }},
    {"newer clear before the store", [](LeftPlane& plane) { plane.KeepsNewerClear(plane); }, true},
    {"newer clear after the store", [](LeftPlane& plane) { plane.KeepsNewerClear(LeftPlane(plane.device, plane.shaders, false)); }},
    {"sampled before the store", [](LeftPlane& plane) {
        plane.StoresAround(plane, [&] { Require(SampleStencil(plane.device, plane.stencilBase, LeftExtent), "the plane could not be sampled"); });
        plane.KeepsGuestWrite(LateGuestStencil);
    }},
    {"store inside a draw writing stencil", [](LeftPlane& plane) { plane.KeepsDrawReadingPlane(); }},
    {"clear during the store", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite([&] { plane.FlushesStencil(); }, [&] { plane.Clears(); });
        plane.HoldsClear();
    }},
    {"guest write before a clear", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.GuestFills(0u, LateGuestBytes);
        plane.Clears();
        plane.KeepsGuestWriteOverClear(0u);
    }},
    {"guest write after a clear", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.Clears();
        plane.GuestFills(0u, LateGuestBytes);
        plane.KeepsGuestWriteOverClear(0u);
    }},
    {"clear taken back", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.Clears();
        plane.FillsHtile(ExpandedHtile, plane.htileBytes);
        plane.KeepsGuestWrite(LateGuestStencil);
    }},
    {"clear of half the HTILE", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.FillsHtile(0u, plane.htileBytes / 2u);
        plane.KeepsGuestWrite(LateGuestStencil);
    }},
    {"clear of depth only", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.FillsHtile(0x300u, plane.htileBytes);
        plane.KeepsGuestWrite(LateGuestStencil);
    }},
    {"repeated draw", [](LeftPlane& plane) {
        const auto context = plane.device.graphicsContext();
        AgcDriver::Graphics::DepthTarget target{plane.surface.depth, plane.surface.stencil, LeftExtent, plane.surface.format, 1.0f, plane.surface.clearStencil, plane.surface.htile, plane.surface.htileStencil};
        target.depthSwizzle = plane.surface.swizzle;
        plane.FlushesStencil();
        Require(AgcDriver::Graphics::RepeatDepthSurfaceView(context, target, false, true) != VK_NULL_HANDLE, "a draw cannot repeat a depth surface whose store left nothing to the guest");
        plane.StoresBesideGuestWrite();
        Require(AgcDriver::Graphics::RepeatDepthSurfaceView(context, target, false, true) == VK_NULL_HANDLE, "a draw repeats a depth surface that has not loaded the guest's write");
        plane.KeepsGuestWrite(LateGuestStencil);
    }},
    {"expand", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        AgcDriver::Graphics::DepthExpandPass pass{};
        pass.source = AgcDriver::Graphics::DepthTarget{plane.surface.depth, plane.surface.stencil, LeftExtent, plane.surface.format, 1.0f, plane.surface.clearStencil, plane.surface.htile, plane.surface.htileStencil};
        pass.source.depthSwizzle = plane.surface.swizzle;
        pass.stencilDestination = plane.surface.depth + LeftDepthBytes;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            AgcDriver::Graphics::RunDepthExpandPass(plane.device.graphicsContext(), pass);
        }
        AgcDriver::Graphics::StorageTexture::FlushPending(pass.stencilDestination, LeftStencilBytes, nullptr, "test");
        plane.device.WaitIdle();
        const auto* expanded = reinterpret_cast<const std::uint8_t*>(pass.stencilDestination);
        Require(static_cast<std::size_t>(std::count(expanded, expanded + LeftStencilBytes, LateGuestStencil)) == LateGuestBytes, "an expand does not see the guest's write");
    }},
    {"second store", [](LeftPlane& plane) {
        plane.StoresBesideGuestWrite();
        plane.Clears();
        plane.HoldsClear();
        plane.WritesStencil();
        plane.FlushesStencil();
        Require(plane.Holds(DrawnStencil) == LeftStencilBytes, "a draw after a published clear did not reach guest memory");
    }},
};

int CheckGuestWriteLeftByStore(AgcDriver::VulkanDevice& device, bool partlyWatched) {
    if (!AgcDriver::GuestMemory::WriteWatched()) return VulkanTestSkipped;
    const auto shaders = Compile(device);
    int failed = 0;
    for (const auto& [name, run, whollyWatched] : LeftCases) {
        if (partlyWatched && whollyWatched) continue;
        try {
            LeftPlane plane(device, shaders, partlyWatched);
            run(plane);
            std::printf("%s: passed\n", name);
        } catch (const std::exception& error) {
            std::printf("%s: %s\n", name, error.what());
            ++failed;
        }
        AgcDriver::Graphics::StorageTexture::SetStoreHookForTest(AgcDriver::Graphics::StorageTexture::StoreStep::RoundTrip, nullptr);
        AgcDriver::GuestMemory::SetWriteChangedHookForTest(nullptr);
        StoreGap::Reset();
        duringLeftStore = nullptr;
    }
    Require(failed == 0, "a stencil plane lost a guest write or a clear after a store that left a guest write alone");
    std::puts("stencil plane guest write left by a store test passed");
    return 0;
}

}

int main(int argc, char** argv) {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (argc == 2 && std::string_view(argv[1]) == "--guest-write-during-store") return CheckGuestWriteDuringStore(*device);
        if (argc == 2 && std::string_view(argv[1]) == "--guest-write-left-partly-watched") return CheckGuestWriteLeftByStore(*device, true);
        if (argc == 2 && std::string_view(argv[1]) == "--guest-write-left-wholly-watched") return CheckGuestWriteLeftByStore(*device, false);
        Require(AgcDriver::Graphics::DepthSliceBytes(PlaneExtent, 4u) == DepthBytes && AgcDriver::Graphics::DepthSliceBytes(PlaneExtent, 1u) == StencilBytes, "the 256x256 planes are not four and one 64 KiB tiles");
        auto* blocks = static_cast<std::byte*>(AllocateBlocks(DepthBytes + StencilBytes));
        auto* depthPlane = reinterpret_cast<float*>(blocks);
        auto* stencilPlane = reinterpret_cast<std::uint8_t*>(blocks + DepthBytes);
        std::fill(depthPlane, depthPlane + DepthBytes / sizeof(float), 1.0f);
        Fill(stencilPlane, 0u);
        const auto stencilBase = reinterpret_cast<std::uintptr_t>(stencilPlane);
        const auto shaders = Compile(*device);
        CheckReconciledImportSettles(*device);
        const auto swizzle = AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX);
        const Surface surface{reinterpret_cast<std::uintptr_t>(depthPlane), stencilBase, 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, swizzle};
        const auto draw = [&](const DrawOptions& options) { return Draw(*device, shaders, surface, options, PlaneExtent, Colors); };

        Require(draw({.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x18u)}) == PlaneTexels, "the draw writing stencil 0x18 did not cover the plane");
        Require(Holding(stencilPlane, 0u) == StencilBytes, "the draw writing stencil changed the guest stencil plane before anything read it");
        Require(!AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty(), "a read of the stencil plane after a draw wrote stencil stored nothing");
        device->WaitIdle();
        Require(Holding(stencilPlane, 0x18u) == StencilBytes, "a read of the stencil plane after a draw wrote stencil 0x18 does not see it in guest memory");
        Require(AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty(), "a second read of the stored stencil plane stored it again");

        if (argc == 2 && std::string(argv[1]) == "--rewatch-only") {
            for (int mode = 0; mode != 3; ++mode) CheckRewatchAfterStencilWrite(*device, shaders, swizzle, mode);
            CheckStencilStoreLockOrder(*device, shaders, swizzle);
            CheckSampledClearBesideDepthOnlyHtile(*device, shaders, swizzle);
            CheckSampledStencilClearBesideDepthOnlyBind(*device, shaders, swizzle);
            return 0;
        }

        CheckConsumedStencilClear(*device, shaders, swizzle, true, HtileWords::NotedFill);
        CheckConsumedStencilClear(*device, shaders, swizzle, false, HtileWords::NotedFill);
        CheckConsumedStencilClear(*device, shaders, swizzle, true, HtileWords::NamedByTexture);
        CheckConsumedStencilClear(*device, shaders, swizzle, true, HtileWords::ReusedMemory);
        CheckBindAfterSampledClear(*device, shaders, swizzle);
        CheckSampledClearBesideDepthOwner(*device, shaders, swizzle);
        CheckHeldTextureAfterClear(*device, shaders, swizzle);
        CheckColorTextureOverFormerDepth(*device, shaders, swizzle);
        CheckSampledClearOfArraySlice(*device, shaders, swizzle);
        CheckSampledClearBesideFormerUser(*device, shaders, swizzle);
        CheckSampledClearBesideOtherStencil(*device, shaders, swizzle);
        CheckSampledClearBesideDepthOnlyHtile(*device, shaders, swizzle);
        CheckSampledStencilClearBesideDepthOnlyBind(*device, shaders, swizzle);
        for (const bool byDepth : {false, true}) CheckSampledClearOfSharedStencil(*device, shaders, swizzle, byDepth);
        CheckReboundHtile(*device, shaders, swizzle);
        CheckClearOfFormerHtile(*device, shaders, swizzle);
        CheckStencilClearHandedOver(*device, shaders, swizzle);
        CheckPendingWriteBeforeSampling(*device, shaders, swizzle);
        CheckGuestWriteBeforeRepeatedClears(*device, shaders, swizzle);
        for (int mode = 0; mode != 3; ++mode) CheckRewatchAfterStencilWrite(*device, shaders, swizzle, mode);

        std::size_t readOnlyFailures = 0;
        const auto checkReadOnly = [&](const DrawOptions& options, const char* name) {
            Require(draw(options) == PlaneTexels, "a read-only stencil draw did not cover the plane");
            const bool dirty = !AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty();
            device->WaitIdle();
            Require(Holding(stencilPlane, 0x18u) == StencilBytes, "a read-only draw changed the stored stencil bytes");
            std::cout << name << ": " << (dirty ? "dirtied the stored stencil plane" : "kept the stored stencil plane clean") << '\n';
            if (dirty) ++readOnlyFailures;
        };
        checkReadOnly({.depthTest = false, .stencilTest = false}, "stencil-off");
        checkReadOnly({.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_KEEP, 0x18u)}, "all-KEEP");
        auto maskedStencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x99u);
        maskedStencil.writeMask = 0u;
        checkReadOnly({.depthTest = false, .stencilTest = true, .stencil = maskedStencil}, "zero-mask");

        Require(draw({.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x2au)}) == PlaneTexels, "the draw writing stencil 0x2a did not cover the plane");
        AgcDriver::Graphics::RetireDepthSurfaces(device->graphicsContext().device, reinterpret_cast<std::uintptr_t>(depthPlane), DepthBytes);
        device->WaitIdle();
        Require(Holding(stencilPlane, 0x2au) == StencilBytes, "retiring the surface for a write over its depth plane only dropped the stencil 0x2a a draw wrote");
        Require(AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty(), "a read of the stencil plane stored after its surface retired stored it again");

        Require(draw({.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x3cu)}) == PlaneTexels, "the draw writing stencil 0x3c did not cover the plane");
        device->WaitIdle();
        Fill(stencilPlane, 0x77u);
        AgcDriver::Graphics::RetireDepthSurfaces(device->graphicsContext().device, reinterpret_cast<std::uintptr_t>(depthPlane), DepthBytes);
        device->WaitIdle();
        Require(Holding(stencilPlane, 0x77u) == StencilBytes, "retiring the surface stored its stale stencil 0x3c over the guest's later write of 0x77");
        Require(AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty(), "a read of the stencil plane the guest overwrote stored the stale stencil");

        Require(draw({.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x3cu)}) == PlaneTexels, "the draw writing stencil 0x3c before a guest write and a second draw did not cover the plane");
        device->WaitIdle();
        Fill(stencilPlane, 0x44u);
        Require(draw({.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x55u)}) == PlaneTexels, "the draw writing stencil 0x55 after the guest write did not cover the plane");
        device->WaitIdle();
        AgcDriver::Graphics::RetireDepthSurfaces(device->graphicsContext().device, reinterpret_cast<std::uintptr_t>(depthPlane), DepthBytes);
        device->WaitIdle();
        Require(Holding(stencilPlane, 0x55u) == StencilBytes, "retiring the surface kept the guest's 0x44 over the stencil 0x55 a later draw wrote");

        Require(draw({.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x3cu)}) == PlaneTexels, "the draw writing stencil 0x3c before a guest write and a read did not cover the plane");
        device->WaitIdle();
        Fill(stencilPlane, 0x77u);
        Require(AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty(), "a read of the stencil plane the guest overwrote after the last draw stored the stale stencil");
        device->WaitIdle();
        Require(Holding(stencilPlane, 0x77u) == StencilBytes, "a read of the stencil plane replaced the guest's write after the last draw");

        Require(draw({.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x3cu)}) == PlaneTexels, "the draw writing stencil 0x3c before a guest write, a second draw and a read did not cover the plane");
        device->WaitIdle();
        Fill(stencilPlane, 0x66u);
        Require(draw({.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x55u)}) == PlaneTexels, "the draw writing stencil 0x55 after the guest write and before a read did not cover the plane");
        device->WaitIdle();
        Require(!AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty(), "a read of the stencil plane a draw wrote after the guest's write stored nothing");
        device->WaitIdle();
        Require(Holding(stencilPlane, 0x55u) == StencilBytes, "a read of the stencil plane kept the guest's 0x66 over the stencil 0x55 a later draw wrote");
        AgcDriver::Graphics::RetireDepthSurfaces(device->graphicsContext().device, reinterpret_cast<std::uintptr_t>(depthPlane), DepthBytes);
        device->WaitIdle();

        if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(stencilBase, StencilBytes)) {
            std::puts("guest memory is not write-watched here: a guest write into the stencil plane is not exercised");
        } else {
            Fill(stencilPlane, 0x05u);
            Require(draw({.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, 0x05u)}) == PlaneTexels, "a draw testing stencil EQUAL 0x05 after the guest wrote 0x05 into the stencil plane did not pass everywhere");
            Require(draw({.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_EQUAL, VK_STENCIL_OP_KEEP, 0x18u)}) == 0u, "a draw testing stencil EQUAL 0x18 passed after the guest wrote 0x05 over the stored stencil plane");
        }
        Require(readOnlyFailures == 0, "read-only stencil draws dirtied the stored plane");

        Require(draw({.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x33u)}) == PlaneTexels, "the draw writing stencil 0x33 before the unmap did not cover the plane");
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(blocks);
            mutation.Add(blocks, DepthBytes + StencilBytes, true, true, true);
        }
        Fill(stencilPlane, 0x44u);
        Require(AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty(), "a read of a stencil plane unmapped and mapped again stored the stencil drawn before the unmap");
        device->WaitIdle();
        Require(Holding(stencilPlane, 0x44u) == StencilBytes, "the stencil drawn before the unmap reached the memory mapped again");
        Require(draw({.depthTest = false, .stencilTest = true, .stencil = Stencil(VK_COMPARE_OP_ALWAYS, VK_STENCIL_OP_REPLACE, 0x18u)}) == PlaneTexels, "the draw writing stencil 0x18 after the unmap did not cover the plane");
        Require(!AgcDriver::Graphics::FlushDepthPlanes(stencilBase, StencilBytes).empty(), "a read of the stencil plane drawn after the unmap stored nothing");
        device->WaitIdle();
        Require(Holding(stencilPlane, 0x18u) == StencilBytes, "the stencil drawn after the unmap did not reach guest memory");

        CheckReusedStencilPlane(*device, shaders, swizzle);
        CheckStencilStoreLockOrder(*device, shaders, swizzle);
        std::puts("stencil plane memory tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
