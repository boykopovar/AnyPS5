#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureSwizzleEquations.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "DepthFastClearHarness.hpp"
#include "HostImportWatch.hpp"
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
#include <atomic>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <optional>
#include <semaphore>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using DepthFastClearHarness::Compile;
using DepthFastClearHarness::Covered;
using DepthFastClearHarness::Draw;
using DepthFastClearHarness::Height;
using DepthFastClearHarness::HtileBytes;
using DepthFastClearHarness::Require;
using DepthFastClearHarness::Surface;
using DepthFastClearHarness::Width;

constexpr std::size_t Block = 65536;
constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 3> SliceXors{{{1u, 0x800u}, {2u, 0x400u}, {5u, 0xa00u}}};
alignas(256) std::array<std::uint32_t, HtileBytes / 4u> Htile{};
alignas(256) std::array<std::uint32_t, HtileBytes / 4u> ViewedHtile{};
alignas(256) constexpr std::array<std::uint32_t, 11> LoadCode{
    0x7e02020du, 0x7e04020cu, 0xf0001108u, 0x00010300u, 0xbf8c3f70u, 0x34080082u, 0xe0701000u, 0x80000304u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 11> LoadSecondRowCode{
    0x7e020281u, 0x7e04020cu, 0xf0001108u, 0x00010300u, 0xbf8c3f70u, 0x34080082u, 0xe0701000u, 0x80000304u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 11> LoadLayerCode{
    0x7e02020du, 0x7e04020cu, 0xf0001128u, 0x00010300u, 0xbf8c3f70u, 0x34080082u, 0xe0701000u, 0x80000304u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 11> StoreDepthCode{
    0x7e02020du, 0x7e04020cu, 0x7e0602f2u, 0xf0201108u, 0x00010300u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 11> StoreDepthLayerCode{
    0x7e02020du, 0x7e04020cu, 0x7e0602f2u, 0xf0201128u, 0x00010300u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 11> StoreStencilCode{
    0x7e02020du, 0x7e04020cu, 0x7e060284u, 0xf0201108u, 0x00010300u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 11> StoreSecondStencilCode{
    0x7e02020du, 0x7e04020cu, 0x7e060285u, 0xf0201108u, 0x00010300u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 11> StoreSecondDepthCode{
    0x7e02020du, 0x7e04020cu, 0x7e0602f0u, 0xf0201108u, 0x00010300u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 11> StoreHalfInRow64Code{
    0x7e0202c0u, 0x7e04020cu, 0x7e0602f0u, 0xf0201108u, 0x00010300u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 11> StoreHalfInRow300Code{
    0x7e0202ffu, 300u, 0x7e04020cu, 0x7e0602f0u, 0xf0201108u, 0x00010300u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};
constexpr std::uint32_t LoadThreads = 32;
constexpr std::size_t ColorBytes = static_cast<std::size_t>(Width) * Height * 4u;

void* AllocateWatched(std::size_t bytes, std::size_t mappings = 1) {
#ifdef _WIN32
    void* block = GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block);
    GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
    void* raw = mmap(nullptr, bytes + Block, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(raw != MAP_FAILED, "cannot map the depth plane block");
    const auto begin = reinterpret_cast<std::uintptr_t>(raw);
    const auto aligned = (begin + Block - 1) & ~static_cast<std::uintptr_t>(Block - 1);
    if (aligned != begin) munmap(raw, aligned - begin);
    if (aligned + bytes != begin + bytes + Block) munmap(reinterpret_cast<void*>(aligned + bytes), begin + Block - aligned);
    void* block = reinterpret_cast<void*>(aligned);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
#endif
    for (std::size_t mapping = 0; mapping < mappings; ++mapping) GuestAllocations::Mutation().Add(static_cast<std::byte*>(block) + bytes / mappings * mapping, bytes / mappings, true, true, true);
    return block;
}

std::uint32_t AwaitedStores = 0;

std::array<std::uint32_t, LoadThreads> RunRow(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::uint64_t address, std::uint32_t width, std::uint32_t height, std::uint32_t swizzle, std::uint32_t format, std::uint32_t layer, std::uint32_t row = 0, bool awaitsQueuedReads = false, std::uint32_t pitch = 0, std::uint32_t mips = 1) {
    alignas(256) static std::array<std::uint32_t, LoadThreads> output{};
    std::vector<std::uint32_t> userData(16, 0u);
    const auto out = reinterpret_cast<std::uintptr_t>(output.data());
    const std::array<std::uint32_t, 4> buffer{static_cast<std::uint32_t>(out), static_cast<std::uint32_t>((out >> 32u) & 0xffffu), static_cast<std::uint32_t>(sizeof(output)), 0x31016facu};
    const std::array<std::uint32_t, 8> texture{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((width - 1u) & 3u) << 30u), ((width - 1u) >> 2u) | ((height - 1u) << 14u), 0xfacu | ((mips - 1u) << 16u) | (swizzle << 20u) | ((layer != 0u ? 13u : 9u) << 28u), pitch != 0u ? pitch - 1u : layer | (layer << 16u), (mips - 1u) << 4u, 0u, 0u};
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    userData[13] = row;
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{LoadThreads, 1, 1}, 0, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    output.fill(0xdeadbeefu);
    const auto result = ShaderRecompiler::Recompile(request);
    {
        std::unique_lock gpuLock(AgcDriver::GuestMemory::GpuMutex(), std::defer_lock);
        if (awaitsQueuedReads) {
            gpuLock.lock();
            while (AgcDriver::VulkanDevice::AwaitHeldStore(result, gpuLock)) {
                ++AwaitedStores;
                gpuLock.lock();
            }
        }
        device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device.WaitIdle();
    }
    return output;
}

std::array<std::uint32_t, LoadThreads> LoadRow(AgcDriver::VulkanDevice& device, std::uint64_t address, std::uint32_t width, std::uint32_t height, std::uint32_t swizzle) {
    return RunRow(device, LoadCode, address, width, height, swizzle, 22u, 0u);
}

bool RowHolds(const std::array<std::uint32_t, LoadThreads>& row, float depth) {
    return std::all_of(row.begin(), row.end(), [&](std::uint32_t bits) { return bits == std::bit_cast<std::uint32_t>(depth); });
}

enum class OldVertices { InDepth, InStencil, InRecipeDepth };

void CheckVerticesLeftPlane(AgcDriver::VulkanDevice& device, const Surface& elsewhere, OldVertices place) {
    constexpr DepthFastClearHarness::DrawOptions Quarter{.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.25f, .maxDepth = 0.25f};
    constexpr DepthFastClearHarness::DrawOptions Reference{.depthTest = false, .stencilTest = true, .stencil = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, 0x5au}};
    const auto holdVertices = [] {
        const auto vertices = std::as_bytes(std::span(DepthFastClearHarness::Triangles()));
        return static_cast<float*>(std::memcpy(AllocateWatched(Block), vertices.data(), vertices.size()));
    };
    auto* block = holdVertices();
    const auto address = reinterpret_cast<std::uintptr_t>(block);
    const auto color = reinterpret_cast<std::uintptr_t>(AllocateWatched(Block));
    const Surface depth{address, reinterpret_cast<std::uintptr_t>(AllocateWatched(Block)), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, elsewhere.swizzle};
    const Surface stencil{reinterpret_cast<std::uintptr_t>(AllocateWatched(Block)), address, 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, elsewhere.swizzle};
    auto inside = Compile(device, block);
    auto outside = Compile(device, holdVertices());
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto variant = 0x7e570000u + 2u * static_cast<std::uint32_t>(place);
    for (auto* shaders : {&inside, &outside}) {
        shaders->vertex.specializationId = variant;
        shaders->pixel.specializationId = variant + 1u;
    }
    const auto state = [&](const Surface& surface, const DepthFastClearHarness::DrawOptions& options) {
        auto target = DepthFastClearHarness::TargetState(surface, options);
        target.color = {color, {Width, Height}, VK_FORMAT_R8G8B8A8_UNORM, Block, 0xe4u, AgcDriver::Graphics::ColorTileMode::RenderTarget, 4u};
        target.colors = {target.color};
        return target;
    };
    const auto triangles = DepthFastClearHarness::DrawTriangles();
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
        if (AgcDriver::Graphics::HostImportFor(context, address, Block) == nullptr) {
            std::puts("host imports are unavailable here: vertices read in place are not exercised");
            return;
        }
        std::shared_ptr<const AgcDriver::DrawRecipe> recipe;
        AgcDriver::Graphics::Draw(context, state(place == OldVertices::InRecipeDepth ? depth : elsewhere, {.depthWrite = true}), triangles, DepthFastClearHarness::Stages(device, inside), {}, &recipe);
        Require(recipe != nullptr, "the draw that reads its vertices in place did not produce a recipe");
        if (place == OldVertices::InRecipeDepth) static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(depth.stencil, Block));
        if (place == OldVertices::InRecipeDepth) Require(AgcDriver::Graphics::DrawWithRecipe(context, state(depth, Quarter), triangles, DepthFastClearHarness::Stages(device, outside), {}, *recipe).recorded, "a recipe refused a draw whose vertices left the depth plane");
        else AgcDriver::Graphics::Draw(context, place == OldVertices::InStencil ? state(stencil, Reference) : state(depth, Quarter), triangles, DepthFastClearHarness::Stages(device, outside));
    }
    if (place != OldVertices::InDepth) {
        const bool stencilDrawn = place == OldVertices::InStencil;
        Require(AgcDriver::Graphics::FlushDepthPlanes(stencilDrawn ? stencil.depth : depth.stencil, Block).empty(), stencilDrawn ? "a repeated draw that writes only stencil left a depth plane to store" : "a draw from a recipe that writes only depth left a stencil plane to store");
    }
    device.WaitIdle();
    Draw(device, Compile(device, block), elsewhere, {.depthTest = false});
    const auto bytes = std::as_bytes(std::span(block, Block / sizeof(float)));
    const auto held = place == OldVertices::InStencil ? std::count(bytes.begin(), bytes.end(), std::byte{0x5a}) : std::count(block, block + Block / sizeof(float), 0.25f);
    constexpr std::array Names{"a repeated draw into the depth plane that held its vertices before", "a repeated draw into the stencil plane that held its vertices before", "a draw from a recipe into the depth plane that held its vertices before"};
    Require(held == Width * Height, std::to_string(held) + " of " + std::to_string(Width * Height) + " texels in memory hold the results of " + Names[static_cast<std::size_t>(place)]);
}

std::size_t Holding(std::span<const float> plane, float depth) {
    return static_cast<std::size_t>(std::count(plane.begin(), plane.end(), depth));
}

void DrawSharedPlane(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any, std::uint32_t slice, bool sharesStencil, bool sharesHtile) {
    constexpr VkExtent2D extent{256, 256};
    constexpr std::uint32_t whole = extent.width * extent.height;
    alignas(256) static std::array<std::byte, whole * 4u> pixels{};
    const auto depthPlane = [] {
        auto* plane = static_cast<float*>(AllocateWatched(whole * sizeof(float)));
        std::fill_n(plane, whole, 0.625f);
        return plane;
    };
    const auto stencilPlane = [] {
        auto* plane = static_cast<std::uint8_t*>(AllocateWatched(whole));
        std::fill_n(plane, whole, std::uint8_t{1});
        return plane;
    };
    const auto address = [](const void* plane) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(plane)); };
    auto* depth = depthPlane();
    auto* stencil = stencilPlane();
    Htile.fill(0xffffffffu);
    const auto htile = sharesHtile ? address(Htile.data()) : 0u;
    const Surface first{address(depth), address(stencil), htile, sharesHtile, VK_FORMAT_D32_SFLOAT_S8_UINT, slice, 0, any.swizzle};
    const Surface second{sharesStencil ? address(depthPlane()) : first.depth, sharesStencil ? first.stencil : address(stencilPlane()), htile, sharesHtile, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, any.swizzle};
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto what = std::string(sharesStencil ? "stencil" : "depth") + " plane that slice " + std::to_string(slice) + " shares with a plain target" + (sharesHtile ? " and its HTILE" : "");
    const auto draw = [&](const Surface& target, std::uint32_t value, bool writes) {
        DepthFastClearHarness::DrawOptions options{.depthTest = !sharesStencil, .depthWrite = !sharesStencil && writes, .depthCompare = writes ? VK_COMPARE_OP_ALWAYS : VK_COMPARE_OP_EQUAL, .stencilTest = sharesStencil};
        options.stencil = {VK_STENCIL_OP_KEEP, writes ? VK_STENCIL_OP_REPLACE : VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, options.depthCompare, 0xffu, writes ? 0xffu : 0u, value};
        options.minDepth = options.maxDepth = static_cast<float>(value) / 4.0f;
        const auto passed = Draw(device, shaders, target, options, extent, pixels);
        Require(passed == whole, std::to_string(passed) + " of " + std::to_string(whole) + " samples pass a draw that " + (writes ? "writes " : "expects ") + std::to_string(value) + " in the " + what);
    };
    const auto reader = Compile(device, sharesStencil ? static_cast<const void*>(stencil) : depth);
    draw(first, 2u, true);
    Draw(device, reader, any, {.depthTest = false});
    draw(second, 2u, false);
    draw(second, 3u, true);
    draw(first, 3u, false);
    draw(first, 4u, true);
    Draw(device, reader, any, {.depthTest = false});
    const bool stored = sharesStencil ? std::all_of(stencil, stencil + whole, [](std::uint8_t texel) { return texel == 4u; }) : Holding({depth, Block / sizeof(float)}, 1.0f) == Block / sizeof(float);
    Require(stored, "memory does not hold the last draw into the " + what);
    constexpr float filled = 0.125f;
    if (sharesStencil) std::fill_n(stencil, whole, std::uint8_t{1});
    else std::fill_n(depth, whole, filled);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    if (sharesStencil) AgcDriver::Graphics::NoteDepthMetadataFill(first.stencil, whole, 0x01010101u);
    else AgcDriver::Graphics::NoteDepthMetadataFill(first.depth, whole * sizeof(float), std::bit_cast<std::uint32_t>(filled));
    draw(first, 2u, true);
    draw(second, 2u, false);
    if (!sharesHtile) return;
    AgcDriver::Graphics::NoteDepthMetadataFill(htile, HtileBytes, 0u);
    draw(second, 3u, true);
    draw(first, 3u, false);
    ViewedHtile.fill(0xffffffffu);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    auto rebound = first;
    rebound.htile = address(ViewedHtile.data());
    draw(rebound, 2u, true);
    draw(second, 3u, true);
    AgcDriver::Graphics::NoteDepthMetadataFill(rebound.htile, HtileBytes, 0u);
    draw(rebound, sharesStencil ? 0u : 4u, false);
}

void DrawPatternedPlane(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any, std::uint32_t slice, std::uint32_t sliceXor, bool sharesHtile) {
    constexpr VkExtent2D extent{128, 128};
    constexpr std::size_t whole = Block / sizeof(float);
    static const std::array<std::array<float, 4>, 3> half{{{-1.0f, -1.0f, 0.5f, 1.0f}, {1.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 1.0f, 0.5f, 1.0f}}};
    alignas(256) static std::array<std::byte, extent.width * extent.height * 4u> pixels{};
    const auto halfShaders = Compile(device, half.data());
    const auto draw = [&](const Surface& target, float depth, bool writes, const DepthFastClearHarness::Shaders& drawn) {
        return Draw(device, drawn, target, {.depthWrite = writes, .depthCompare = writes ? VK_COMPARE_OP_ALWAYS : VK_COMPARE_OP_EQUAL, .minDepth = depth, .maxDepth = depth}, extent, pixels);
    };
    const auto store = [&](const float* plane) { Draw(device, Compile(device, plane), any, {.depthTest = false}); };
    Htile.fill(0xffffffffu);
    const auto htile = sharesHtile ? static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Htile.data())) : 0u;
    auto* reference = static_cast<float*>(AllocateWatched(Block));
    auto* shared = static_cast<float*>(AllocateWatched(Block));
    const Surface plain{reinterpret_cast<std::uintptr_t>(shared), 0, htile, false, VK_FORMAT_D32_SFLOAT, 0, 0, any.swizzle};
    auto layer = plain;
    layer.slice = slice;
    const auto covered = draw({reinterpret_cast<std::uintptr_t>(reference), 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, any.swizzle}, 0.5f, true, halfShaders);
    store(reference);
    const auto inPlain = [&](std::size_t texel) { return reference[texel] == 0.5f; };
    const auto inLayer = [&](std::size_t texel) { return inPlain(texel ^ (sliceXor / sizeof(float))); };
    std::uint32_t both = 0;
    for (std::size_t texel = 0; texel < whole; ++texel) both += inPlain(texel) && inLayer(texel) ? 1u : 0u;
    Require(both != 0u && both < covered, "the half that a draw covers does not tell the two swizzles apart");
    const auto what = " of a plane that a plain target shares with slice " + std::to_string(slice) + (sharesHtile ? " and its HTILE" : "");
    const auto expect = [&](const Surface& target, float depth, const char* when) {
        const auto passed = draw(target, depth, false, halfShaders);
        Require(passed == both, std::to_string(passed) + " samples" + what + " hold the depth drawn " + when + ", expected " + std::to_string(both));
    };
    draw(plain, 0.75f, true, shaders);
    draw(layer, 0.5f, true, halfShaders);
    expect(plain, 0.5f, "into the slice");
    draw(plain, 0.25f, true, halfShaders);
    expect(layer, 0.25f, "into the plain target");
    store(shared);
    std::size_t misplaced = 0;
    for (std::size_t texel = 0; texel < whole; ++texel) misplaced += shared[texel] != (inPlain(texel) ? 0.25f : inLayer(texel) ? 0.5f : 0.75f) ? 1u : 0u;
    Require(misplaced == 0u, std::to_string(misplaced) + " texels" + what + " are not where the swizzle of their last draw puts them");
    if (!sharesHtile) return;
    AgcDriver::Graphics::NoteDepthMetadataFill(htile, HtileBytes, 0u);
    draw(layer, 0.5f, true, halfShaders);
    expect(plain, 0.5f, "into the slice after an HTILE clear of both");
    AgcDriver::Graphics::NoteDepthMetadataFill(htile, HtileBytes, 0u);
    draw(layer, 0.25f, true, halfShaders);
    store(shared);
    expect(plain, 0.25f, "into the slice and stored after an HTILE clear of both");
    AgcDriver::Graphics::NoteDepthMetadataFill(htile, HtileBytes, 0u);
    draw(layer, 0.5f, false, shaders);
    const auto cleared = draw(plain, 1.0f, false, shaders);
    Require(cleared == whole, std::to_string(cleared) + " samples" + what + " hold the HTILE clear of both after a draw into the slice that wrote no depth, expected " + std::to_string(whole));
}

void TestClearedStencil(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any, std::uint32_t slice) {
    constexpr VkExtent2D extent{192, 96};
    constexpr std::uint32_t whole = extent.width * extent.height;
    alignas(256) static std::array<std::byte, whole * 4u> pixels{};
    auto* depth = AllocateWatched(2u * Block);
    auto* stencil = static_cast<std::uint8_t*>(AllocateWatched(Block));
    std::fill_n(stencil, Block, std::uint8_t{1});
    Htile.fill(0xffffffffu);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto htile = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Htile.data()));
    const Surface plain{reinterpret_cast<std::uintptr_t>(depth), reinterpret_cast<std::uintptr_t>(stencil), htile, true, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, any.swizzle};
    auto layer = plain;
    layer.slice = slice;
    const auto draw = [&](const Surface& target, std::uint32_t value, bool writes, const char* what) {
        DepthFastClearHarness::DrawOptions options{.depthTest = false, .stencilTest = true};
        options.stencil = {VK_STENCIL_OP_KEEP, writes ? VK_STENCIL_OP_REPLACE : VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, writes ? VK_COMPARE_OP_ALWAYS : VK_COMPARE_OP_EQUAL, 0xffu, writes ? 0xffu : 0u, value};
        const auto passed = Draw(device, shaders, target, options, extent, pixels);
        Require(passed == whole, std::to_string(passed) + " of " + std::to_string(whole) + " samples " + what + " of a stencil plane that a plain target shares with slice " + std::to_string(slice));
    };
    draw(plain, 3u, true, "are written into the plain target");
    draw(layer, 2u, true, "are written into the slice");
    AgcDriver::Graphics::NoteDepthMetadataFill(htile, HtileBytes, 0u);
    draw(layer, 0u, false, "hold the HTILE clear in the slice");
    draw(plain, 0u, false, "hold the HTILE clear in the plain target, after a draw into the slice that only tested stencil,");
}

void AccessSharedPlane(AgcDriver::VulkanDevice& device, const Surface& any, std::uint32_t slice, bool stencil, bool array) {
    constexpr VkExtent2D extent{256, 256};
    constexpr std::size_t depthBytes = 4u * Block;
    static const std::array<std::array<float, 4>, 3> corner{{{-1.0f, 1.0f, 0.5f, 1.0f}, {-0.5f, 1.0f, 0.5f, 1.0f}, {-1.0f, 0.5f, 0.5f, 1.0f}}};
    alignas(256) static std::array<std::byte, extent.width * extent.height * 4u> pixels{};
    const auto address = [](const void* plane) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(plane)); };
    const auto shaders = Compile(device, corner.data());
    const auto layers = array ? slice + 1u : 1u;
    const auto layer = array ? slice : 0u;
    const auto layerBytes = stencil ? Block : depthBytes;
    auto* depths = static_cast<float*>(AllocateWatched(depthBytes * layers));
    auto* stencils = static_cast<std::uint8_t*>(AllocateWatched(Block * layers));
    auto* copy = static_cast<std::byte*>(AllocateWatched(layerBytes * layers));
    std::fill_n(depths, depthBytes * layers / sizeof(float), 0.75f);
    std::fill_n(stencils, Block * layers, std::uint8_t{3});
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const Surface first{address(depths), address(stencils), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, any.swizzle};
    auto plain = first;
    plain.depth += layer * depthBytes;
    plain.stencil += layer * Block;
    auto sliced = plain;
    sliced.slice = slice;
    const auto* equation = AgcDriver::Graphics::FindTextureSwizzleEquation(any.swizzle, stencil ? 1u : 4u);
    Require(equation != nullptr, "a depth plane has no swizzle equation");
    const auto sliceXor = AgcDriver::Graphics::SwizzleSliceXor(*equation, slice);
    const auto base = stencil ? first.stencil : first.depth;
    const auto drawnAt = array ? base + layer * layerBytes : base | sliceXor;
    const auto reader = Compile(device, reinterpret_cast<const void*>(base + layer * layerBytes));
    const auto name = std::string(array ? "an array view of" : "a plain texture at") + " slice " + std::to_string(slice) + " of a " + (stencil ? "stencil" : "depth") + " plane";
    const auto run = [&](std::span<const std::uint32_t> code, std::uint64_t texture, std::uint32_t last) { return RunRow(device, code, texture, extent.width, extent.height, any.swizzle, stencil ? 5u : 22u, last); };
    const auto view = [&](std::uint64_t planes) { return array ? run(LoadLayerCode, planes, slice) : run(LoadCode, planes, 0u); };
    const auto draw = [&](const Surface& target, std::uint8_t value) {
        DepthFastClearHarness::DrawOptions options{.depthTest = !stencil, .depthWrite = !stencil, .depthCompare = VK_COMPARE_OP_ALWAYS, .stencilTest = stencil};
        options.stencil = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, value};
        options.minDepth = options.maxDepth = static_cast<float>(value) / 4.0f;
        Require(Draw(device, shaders, target, options, extent, pixels) != 0u, "a draw into the corner of a plane covered nothing");
    };
    const auto holds = [&](const std::array<std::uint32_t, LoadThreads>& row, std::uint32_t value) {
        return std::all_of(row.begin(), row.end(), [&](std::uint32_t texel) { return texel == (stencil ? value : std::bit_cast<std::uint32_t>(static_cast<float>(value) / 4.0f)); });
    };
    const auto stored = [&](std::uint32_t textureXor) {
        Draw(device, reader, any, {.depthTest = false});
        std::memcpy(copy, reinterpret_cast<const void*>(base), layerBytes * layers);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        return view(address(copy) | textureXor);
    };
    if (array) draw(first, 2u);
    draw(array ? plain : sliced, 2u);
    const auto seen = view(base);
    const auto own = run(LoadCode, drawnAt, 0u);
    const auto expected = stored(0u);
    Require(holds(own, 2u), "a texture with the layout of the last draw does not read it at " + name);
    Require(!holds(expected, 2u), "the drawn corner does not tell the layouts apart for " + name);
    Require(seen == expected, name + " reads the picture of the last draw instead of the memory");
    if (!array) {
        draw(plain, 1u);
        const auto seenSlice = view(drawnAt);
        Require(seenSlice == stored(sliceXor), "a texture with the layout of slice " + std::to_string(slice) + " reads the picture of a plain target instead of the memory");
        draw(sliced, 2u);
    } else if (stencil) {
        return;
    }
    static_cast<void>(array ? run(StoreDepthLayerCode, base, slice) : run(stencil ? std::span<const std::uint32_t>(StoreStencilCode) : std::span<const std::uint32_t>(StoreDepthCode), base, 0u));
    Require(holds(view(base), 4u), "texels stored through " + name + " are not where its layout puts them");
    Require(holds(run(LoadCode, drawnAt, 0u), 2u), "texels stored through " + name + " replaced the last draw in its picture");
    Require(holds(stored(0u), 4u), "texels stored through " + name + " are not in the memory");
    if (!array) Require(holds(stored(sliceXor), 2u), "texels stored through " + name + " replaced the last draw in the memory");
}

void DrawAfterPlainStore(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any, std::uint32_t slice, bool stencil, bool bound) {
    constexpr VkExtent2D extent{256, 256};
    constexpr std::uint32_t whole = extent.width * extent.height;
    constexpr std::size_t depthBytes = 4u * Block;
    alignas(256) static std::array<std::byte, whole * 4u> pixels{};
    auto* depths = static_cast<float*>(AllocateWatched(depthBytes));
    auto* stencils = static_cast<std::uint8_t*>(AllocateWatched(Block));
    auto* copy = static_cast<std::byte*>(AllocateWatched(depthBytes));
    std::vector<std::uint8_t> planeValues(whole);
    for (std::uint32_t texel = 0; texel < whole; ++texel) planeValues[texel] = (texel * 0x9e3779b1u) >> 31u != 0u ? 3u : 1u;
    const auto fill = [&] {
        std::transform(planeValues.begin(), planeValues.end(), depths, [](std::uint8_t value) { return static_cast<float>(value) / 4.0f; });
        std::ranges::copy(planeValues, stencils);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    };
    fill();
    const auto address = [](const void* plane) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(plane)); };
    const Surface target{address(depths), address(stencils), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, slice, 0, any.swizzle};
    const auto base = stencil ? target.stencil : target.depth;
    const auto* equation = AgcDriver::Graphics::FindTextureSwizzleEquation(any.swizzle, stencil ? 1u : 4u);
    Require(equation != nullptr, "a depth plane has no swizzle equation");
    const auto name = std::string(stencil ? "stencil" : "depth") + " plane of slice " + std::to_string(slice) + (bound ? " drawn before" : " drawn for the first time") + " after a store through a plain texture";
    const auto draw = [&](std::uint8_t value, VkCompareOp compare) {
        const bool writes = compare != VK_COMPARE_OP_EQUAL;
        DepthFastClearHarness::DrawOptions options{.depthTest = !stencil, .depthWrite = !stencil && writes, .depthCompare = compare, .stencilTest = stencil};
        options.stencil = {VK_STENCIL_OP_KEEP, writes ? VK_STENCIL_OP_REPLACE : VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, compare, 0xffu, writes ? 0xffu : 0u, value};
        options.minDepth = options.maxDepth = static_cast<float>(value) / 4.0f;
        return Draw(device, shaders, target, options, extent, pixels);
    };
    const auto run = [&](std::span<const std::uint32_t> code, std::uint64_t texture) { return RunRow(device, code, texture, extent.width, extent.height, any.swizzle, stencil ? 5u : 22u, 0u); };
    if (bound) {
        Require(draw(3u, VK_COMPARE_OP_ALWAYS) == whole, "the first draw did not cover the " + name);
        fill();
        const auto raised = static_cast<std::uint64_t>(std::ranges::count(planeValues, std::uint8_t{1}));
        const auto passed = draw(2u, VK_COMPARE_OP_GREATER);
        Require(passed == raised, "the draw before the store raised " + std::to_string(passed) + " of " + std::to_string(raised) + " lower texels of the " + name);
        std::ranges::replace(planeValues, std::uint8_t{1}, std::uint8_t{2});
    }
    static_cast<void>(run(stencil ? std::span<const std::uint32_t>(StoreStencilCode) : std::span<const std::uint32_t>(StoreDepthCode), base));
    Require(AgcDriver::Graphics::StorageTexture::FindPending(base, stencil ? Block : depthBytes) != nullptr, "the stored texels are not pending in an image for the " + name);
    const auto passed = draw(4u, VK_COMPARE_OP_EQUAL);
    std::array<bool, LoadThreads> drawn{};
    for (std::size_t texel = 0; texel < drawn.size(); ++texel) drawn[texel] = pixels[texel * 4u] != std::byte{0};
    Draw(device, Compile(device, reinterpret_cast<const void*>(base)), any, {.depthTest = false});
    std::memcpy(copy, reinterpret_cast<const void*>(base), stencil ? Block : depthBytes);
    std::size_t changed = 0;
    for (std::uint32_t texel = 0; texel < whole; ++texel) changed += (stencil ? static_cast<float>(std::to_integer<std::uint32_t>(copy[texel])) : reinterpret_cast<const float*>(copy)[texel] * 4.0f) != static_cast<float>(planeValues[texel]) ? 1u : 0u;
    Require(changed == LoadThreads, std::to_string(changed) + " of " + std::to_string(whole) + " texels in memory changed for " + std::to_string(LoadThreads) + " stored ones in the " + name);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto stored = stencil ? 4u : std::bit_cast<std::uint32_t>(1.0f);
    const auto kept = run(LoadCode, address(copy));
    const auto row = run(LoadCode, address(copy) | AgcDriver::Graphics::SwizzleSliceXor(*equation, slice));
    const auto moved = std::count_if(kept.begin(), kept.end(), [&](std::uint32_t texel) { return texel != stored; });
    std::size_t misplaced = 0;
    for (std::size_t texel = 0; texel < drawn.size(); ++texel) misplaced += drawn[texel] != (row[texel] == stored) ? 1u : 0u;
    Require(moved == 0 && misplaced == 0u && passed == LoadThreads, std::to_string(moved) + " of " + std::to_string(LoadThreads) + " stored texels left their place in memory, " + std::to_string(passed) + " samples hold them and " + std::to_string(misplaced) + " of the first samples differ from memory in the " + name);
    Require(static_cast<std::size_t>(std::ranges::count(row, stored)) == 0u, "the stored row does not tell the layouts apart for the " + name);
}

void ClearAfterPlainStore(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any, std::uint32_t slice, bool bound) {
    constexpr VkExtent2D extent{256, 256};
    constexpr std::uint32_t whole = extent.width * extent.height;
    alignas(256) static std::array<std::byte, whole * 4u> pixels{};
    auto* depths = AllocateWatched(4u * Block);
    auto* stencils = static_cast<std::uint8_t*>(AllocateWatched(Block));
    std::fill_n(stencils, Block, std::uint8_t{3});
    Htile.fill(0xffffffffu);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto address = [](const void* plane) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(plane)); };
    const Surface target{address(depths), address(stencils), address(Htile.data()), true, VK_FORMAT_D32_SFLOAT_S8_UINT, slice, 0, any.swizzle};
    const auto name = "stencil plane of slice " + std::to_string(slice) + (bound ? " drawn before" : " drawn for the first time") + " after a store through a plain texture and an HTILE clear";
    const auto draw = [&](std::uint8_t value, bool writes) {
        DepthFastClearHarness::DrawOptions options{.depthTest = false, .stencilTest = true};
        options.stencil = {VK_STENCIL_OP_KEEP, writes ? VK_STENCIL_OP_REPLACE : VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, writes ? VK_COMPARE_OP_ALWAYS : VK_COMPARE_OP_EQUAL, 0xffu, writes ? 0xffu : 0u, value};
        return Draw(device, shaders, target, options, extent, pixels);
    };
    if (bound) Require(draw(3u, true) == whole, "the draw before the store did not cover the " + name);
    static_cast<void>(RunRow(device, StoreStencilCode, target.stencil, extent.width, extent.height, any.swizzle, 5u, 0u));
    Require(AgcDriver::Graphics::StorageTexture::FindPending(target.stencil, Block) != nullptr, "the stored texels are not pending in an image for the " + name);
    Htile.fill(0u);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto cleared = draw(0u, false);
    Require(cleared == whole, std::to_string(cleared) + " of " + std::to_string(whole) + " samples hold the clear in the " + name);
    const auto stored = std::count(stencils, stencils + Block, std::uint8_t{4});
    Require(stored == LoadThreads, std::to_string(stored) + " of " + std::to_string(LoadThreads) + " stored texels reached memory for the " + name);
    Draw(device, Compile(device, stencils), any, {.depthTest = false});
    const auto held = static_cast<std::size_t>(std::count(stencils, stencils + Block, std::uint8_t{0}));
    Require(held == Block, std::to_string(held) + " of " + std::to_string(Block) + " texels in memory hold the clear once a shader reads the " + name);
}

class QueuedRead {
public:
    QueuedRead(std::uint64_t address, std::size_t bytes) {
        HoldQueue();
        running.acquire();
        Queue().Enqueue([] {}, {}, 0, {}, {{address, address + bytes}});
    }

    void HoldQueue() {
        Queue().Enqueue([this] {
            running.release();
            while (!finish.load(std::memory_order_acquire) && !Queue().RetirementAwaited()) std::this_thread::yield();
        }, {});
    }

    ~QueuedRead() {
        finish.store(true, std::memory_order_release);
        while (Queue().Outstanding() != 0u) std::this_thread::yield();
    }

    QueuedRead(const QueuedRead&) = delete;
    QueuedRead& operator=(const QueuedRead&) = delete;

private:
    static AgcDriver::DriverDetail::DrawPipeline& Queue() {
        return AgcDriver::DriverDetail::DrawPipeline::Queue0();
    }

    std::counting_semaphore<> running{0};
    std::atomic<bool> finish{false};
};

void DrawBesideQueuedRead(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any, std::uint32_t slice, bool storesAgain, int leavesWatch = -1, int returnsToWatch = -1) {
    constexpr VkExtent2D extent{256, 256};
    constexpr std::uint32_t whole = extent.width * extent.height;
    alignas(256) static std::array<std::byte, whole * 4u> pixels{};
    auto* stencils = static_cast<std::uint8_t*>(AllocateWatched(Block));
    std::fill_n(stencils, Block, std::uint8_t{3});
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto address = [](const void* plane) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(plane)); };
    const Surface target{address(AllocateWatched(4u * Block)), address(stencils), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, slice, 0, any.swizzle};
    const auto draw = [&](bool writes) {
        DepthFastClearHarness::DrawOptions options{.depthTest = false, .stencilTest = true};
        options.stencil = {VK_STENCIL_OP_KEEP, writes ? VK_STENCIL_OP_REPLACE : VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, writes ? VK_COMPARE_OP_ALWAYS : VK_COMPARE_OP_EQUAL, 0xffu, writes ? 0xffu : 0u, 11u};
        return Draw(device, shaders, target, options, extent, pixels);
    };
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> watched{{{target.stencil, target.stencil + Block}}};
    const auto reached = [&](int step) {
        if (step == leavesWatch) AgcDriver::GuestMemory::UnwatchImportBookkeeping(target.stencil, Block);
        if (step == returnsToWatch) AgcDriver::GuestMemory::RewatchSettled(watched);
    };
    reached(0);
    {
        const QueuedRead read(target.stencil, Block);
        const auto store = [&] { static_cast<void>(RunRow(device, StoreStencilCode, target.stencil, extent.width, extent.height, any.swizzle, 5u, 0u)); };
        store();
        reached(1);
        Require(draw(true) == whole, "the draw while a queued draw reads the memory did not cover its stencil plane");
        reached(2);
        if (storesAgain) store();
        else static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(target.stencil, Block));
        reached(3);
    }
    reached(4);
    const auto samples = draw(false);
    Require(samples >= whole - (storesAgain ? LoadThreads : 0u), std::to_string(samples) + " of " + std::to_string(whole) + " samples hold the draw that came " + (storesAgain ? "between two plain stores" : "after a plain store") + " into the stencil plane of slice " + std::to_string(slice) + " while a queued draw read the memory" + (leavesWatch < 0 ? std::string() : ", which left the write watch at step " + std::to_string(leavesWatch) + " and returned at step " + std::to_string(returnsToWatch)));
    if (!storesAgain || leavesWatch >= 0) return;
    Draw(device, Compile(device, stencils), any, {.depthTest = false});
    const auto held = static_cast<std::size_t>(std::count(stencils, stencils + Block, std::uint8_t{11}));
    Require(held >= whole - LoadThreads, std::to_string(held) + " of " + std::to_string(whole) + " bytes in memory hold the draw that came between two plain stores into the stencil plane of slice " + std::to_string(slice) + " while a queued draw read the memory");
}

enum class LeftBefore { Nothing, NextBlock, FirstPage, FirstPageAfterDraw, FirstPageAfterWrite };

void DrawAfterLeavingWatch(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any, bool stencil, bool written, LeftBefore left, bool imported) {
    auto* depths = static_cast<float*>(AllocateWatched(2u * Block));
    auto* stencils = static_cast<std::uint8_t*>(AllocateWatched(2u * Block));
    const auto fill = [&] {
        std::fill_n(depths, Block / sizeof(float), 0.25f);
        std::fill_n(stencils, Block, std::uint8_t{1});
        AgcDriver::GuestMemory::BumpCollectEpoch();
    };
    fill();
    const Surface target{reinterpret_cast<std::uintptr_t>(depths), reinterpret_cast<std::uintptr_t>(stencils), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, any.swizzle};
    const auto draw = [&](std::uint8_t value, VkCompareOp compare) {
        DepthFastClearHarness::DrawOptions options{.depthTest = !stencil, .depthWrite = !stencil, .depthCompare = compare, .stencilTest = stencil};
        options.stencil = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, compare, 0xffu, 0xffu, value};
        options.minDepth = options.maxDepth = static_cast<float>(value) / 4.0f;
        return Draw(device, shaders, target, options);
    };
    const auto base = stencil ? target.stencil : target.depth;
    const auto name = std::string(stencil ? "stencil" : "depth") + " plane" + (imported ? " that left the write watch " : " of which a part left the write watch ") + (written ? "after a CPU write" : "without a CPU write") + ", case " + std::to_string(static_cast<int>(left));
    const auto leave = [](std::uint64_t from, std::size_t bytes) { return AgcDriver::GuestMemory::ImportWatched(from, bytes, [] { return true; }, false) && !AgcDriver::GuestMemory::Watched(from, bytes); };
    if (left == LeftBefore::NextBlock) Require(leave(base + Block, Block), "an import left the write watch on the memory beside the " + name);
    if (left == LeftBefore::FirstPage) Require(leave(base, 4096u), "an import left the write watch on the first page of the " + name);
    Require(draw(3u, VK_COMPARE_OP_ALWAYS) == Covered, "the first draw did not cover the " + name);
    if (left == LeftBefore::FirstPageAfterWrite) {
        for (const std::size_t page : {std::size_t{0}, std::size_t{5}}) {
            *reinterpret_cast<volatile std::uint8_t*>(base + page * 4096u) = *reinterpret_cast<const volatile std::uint8_t*>(base + page * 4096u);
            if (page == 0) Require(leave(base, 4096u), "an import left the write watch on the first page of the " + name);
        }
        AgcDriver::GuestMemory::BumpCollectEpoch();
        Require(draw(3u, VK_COMPARE_OP_ALWAYS) == Covered, "the second draw did not cover the " + name);
    }
    if (left == LeftBefore::FirstPageAfterDraw) Require(leave(base, 4096u), "an import left the write watch on the first page of the " + name);
    if (written) fill();
    if (imported) Require(leave(base, 2u * Block) && !AgcDriver::GuestMemory::Watched(base + Block - 4096u, 4096u), "an import left the write watch on the " + name);
    const auto raised = draw(2u, VK_COMPARE_OP_GREATER);
    Require(raised == (written ? Covered : 0u), "a draw raised " + std::to_string(raised) + " texels of the " + name + ", expected " + std::to_string(written ? Covered : 0u));
}

void ReadBetweenStoreAndDraw(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any, std::uint32_t slice, bool drawnBefore) {
    constexpr VkExtent2D extent{256, 256};
    constexpr std::uint32_t whole = extent.width * extent.height;
    alignas(256) static std::array<std::byte, whole * 4u> pixels{};
    auto* stencils = static_cast<std::uint8_t*>(AllocateWatched(Block));
    std::fill_n(stencils, Block, std::uint8_t{3});
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto address = [](const void* plane) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(plane)); };
    const Surface target{address(AllocateWatched(4u * Block)), address(stencils), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, slice, 0, any.swizzle};
    const auto draw = [&](std::uint8_t value) {
        DepthFastClearHarness::DrawOptions options{.depthTest = false, .stencilTest = true};
        options.stencil = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, value};
        Require(Draw(device, shaders, target, options, extent, pixels) == whole, "a draw around a queued read did not cover the stencil plane of slice " + std::to_string(slice));
    };
    std::ptrdiff_t stored = 0;
    if (drawnBefore) {
        draw(10u);
        static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(target.stencil, Block));
        device.WaitIdle();
        static_cast<void>(AgcDriver::GuestMemory::CollectWritesUncached(target.stencil, Block));
    }
    {
        const QueuedRead held(target.stencil, Block);
        static_cast<void>(RunRow(device, StoreStencilCode, target.stencil, extent.width, extent.height, any.swizzle, 5u, 0u));
        AgcDriver::DriverDetail::DrawPipeline::Queue0().Enqueue([&stored, stencils, &target] {
            AgcDriver::GuestMemory::FlushGpuWrites(target.stencil, Block);
            stored = std::count(stencils, stencils + Block, std::uint8_t{4});
        }, {}, 0, {}, {{target.stencil, target.stencil + Block}});
        draw(11u);
    }
    Require(stored == LoadThreads, "a draw queued between a plain store into the stencil plane of slice " + std::to_string(slice) + " and a newer draw read " + std::to_string(stored) + " of " + std::to_string(LoadThreads) + " stored bytes");
}

struct StoreOverDraw {
    VkExtent2D drawn;
    VkExtent2D stored;
};
constexpr std::array<StoreOverDraw, 5> StoresOverDraw{{{{256, 255}, {256, 256}}, {{256, 256}, {256, 255}}, {{256, 255}, {256, 255}}, {{256, 256}, {128, 128}}, {{128, 100}, {128, 128}}}};

enum class LoadBehindDraw { None, Drawn, StoredAfterQueuedFlush };

void StoreOverHeldDraw(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any, const StoreOverDraw& extents, LoadBehindDraw load) {
    constexpr std::size_t depthBytes = 4u * Block;
    alignas(256) static std::array<std::byte, 256u * 256u * 4u> pixels{};
    auto* depths = static_cast<float*>(AllocateWatched(depthBytes));
    const std::span<const float> plane(depths, depthBytes / sizeof(float));
    std::fill_n(depths, plane.size(), 0.25f);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const Surface target{static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(depths)), 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, any.swizzle};
    const auto covered = extents.drawn.width * extents.drawn.height;
    const auto name = "a store into " + std::to_string(extents.stored.width) + "x" + std::to_string(extents.stored.height) + " texels over a draw of " + std::to_string(extents.drawn.width) + "x" + std::to_string(extents.drawn.height) + " that a queued read held back";
    {
        const QueuedRead read(target.depth, depthBytes);
        Require(Draw(device, shaders, target, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}, extents.drawn, std::span(pixels).first(std::size_t{covered} * 4u)) == covered, "the draw before " + name + " did not cover the target");
        if (load == LoadBehindDraw::StoredAfterQueuedFlush) AgcDriver::DriverDetail::DrawPipeline::Queue0().Enqueue([&] { static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(target.depth, depthBytes)); }, {}, 0, {}, {{target.depth, target.depth + depthBytes}});
        static_cast<void>(RunRow(device, StoreDepthCode, target.depth, extents.stored.width, extents.stored.height, any.swizzle, 22u, 0u));
    }
    if (load != LoadBehindDraw::None) {
        const auto& loaded = load == LoadBehindDraw::Drawn ? extents.drawn : extents.stored;
        Require(RowHolds(RunRow(device, LoadSecondRowCode, target.depth, loaded.width, loaded.height, any.swizzle, 22u, 0u), 0.5f), "a load of " + std::to_string(loaded.width) + "x" + std::to_string(loaded.height) + " texels does not see the draw behind " + name);
    }
    static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(target.depth, depthBytes));
    device.WaitIdle();
    const auto drawn = static_cast<std::uint32_t>(std::ranges::count(plane, 0.5f));
    const auto stored = static_cast<std::uint32_t>(std::ranges::count(plane, 1.0f));
    Require(drawn == covered - LoadThreads && stored == LoadThreads, std::to_string(drawn) + " of " + std::to_string(covered - LoadThreads) + " drawn and " + std::to_string(stored) + " of " + std::to_string(LoadThreads) + " stored texels are in memory after " + name);
}

void DrawTwiceOverHeldStores(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any) {
    constexpr std::size_t depthBytes = 4u * Block;
    alignas(256) static std::array<std::byte, 256u * 256u * 4u> pixels{};
    auto* depths = static_cast<float*>(AllocateWatched(depthBytes));
    const std::span<const float> plane(depths, depthBytes / sizeof(float));
    std::fill_n(depths, plane.size(), 0.25f);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const Surface target{static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(depths)), 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, any.swizzle};
    {
        const QueuedRead read(target.depth, depthBytes);
        for (const std::uint32_t size : {128u, 256u}) static_cast<void>(RunRow(device, StoreDepthCode, target.depth, size, size, any.swizzle, 22u, 0u));
        for (const auto& [height, depth] : {std::pair{255u, 0.5f}, std::pair{256u, 0.75f}}) Require(Draw(device, shaders, target, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = depth, .maxDepth = depth}, {256u, height}, std::span(pixels).first(256u * 4u * height)) == 256u * height, "a draw over two held stores did not cover the target");
    }
    static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(target.depth, depthBytes));
    device.WaitIdle();
    const auto last = std::ranges::count(plane, 0.75f);
    const auto first = std::ranges::count(plane, 0.5f);
    Require(static_cast<std::size_t>(last) == plane.size(), "after two draws over two stores that a queued read held back, " + std::to_string(last) + " of " + std::to_string(plane.size()) + " texels are in memory from the last draw and " + std::to_string(first) + " from the first");
}

void DrawHalfOverHeldDraw(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any) {
    constexpr std::size_t depthBytes = 4u * Block;
    alignas(256) static std::array<std::byte, 256u * 256u * 4u> pixels{};
    auto* depths = static_cast<float*>(AllocateWatched(depthBytes));
    const std::span<const float> plane(depths, depthBytes / sizeof(float));
    std::fill_n(depths, plane.size(), 0.25f);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const Surface target{static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(depths)), 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, any.swizzle};
    {
        const QueuedRead read(target.depth, depthBytes);
        for (const auto& [height, depth] : {std::pair{256u, 0.5f}, std::pair{128u, 0.75f}}) Require(Draw(device, shaders, target, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = depth, .maxDepth = depth}, {256u, height}, std::span(pixels).first(256u * 4u * height)) == 256u * height, "a draw beside a queued read did not cover its " + std::to_string(height) + " rows");
        static_cast<void>(RunRow(device, StoreDepthCode, target.depth, 256, 256, any.swizzle, 22u, 0u));
        Require(RowHolds(LoadRow(device, target.depth, 256, 256, any.swizzle), 1.0f), "a load beside a queued read did not see the store over two draws");
    }
    static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(target.depth, depthBytes));
    device.WaitIdle();
    const auto first = std::ranges::count(plane, 0.5f);
    const auto last = std::ranges::count(plane, 0.75f);
    const auto stored = std::ranges::count(plane, 1.0f);
    Require(static_cast<std::size_t>(first) == plane.size() / 2u && static_cast<std::size_t>(last) == plane.size() / 2u - LoadThreads && static_cast<std::size_t>(stored) == LoadThreads, "after a draw of 256 rows and one of 128 rows that a queued read held back, " + std::to_string(first) + " and " + std::to_string(last) + " of " + std::to_string(plane.size()) + " texels are in memory from the draws and " + std::to_string(stored) + " of " + std::to_string(LoadThreads) + " from the store after them");
}

void DrawSmallerAroundHeldDraw(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any, std::size_t mappings) {
    constexpr std::size_t depthBytes = 4u * Block;
    constexpr VkExtent2D whole{256, 256};
    constexpr VkExtent2D smaller{128, 100};
    alignas(256) static std::array<std::byte, 256u * 256u * 4u> pixels{};
    auto* depths = static_cast<float*>(AllocateWatched(depthBytes, mappings));
    const std::span<const float> plane(depths, depthBytes / sizeof(float));
    std::fill_n(depths, plane.size(), 0.25f);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const Surface target{static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(depths)), 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, any.swizzle};
    const auto draw = [&](VkExtent2D extent, float depth) {
        const auto covered = extent.width * extent.height;
        Require(Draw(device, shaders, target, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = depth, .maxDepth = depth}, extent, std::span(pixels).first(std::size_t{covered} * 4u)) == covered, "a draw of " + std::to_string(extent.width) + "x" + std::to_string(extent.height) + " did not cover");
    };
    {
        const QueuedRead read(target.depth, depthBytes);
        draw(smaller, 0.5f);
        draw(whole, 0.75f);
    }
    draw(smaller, 1.0f);
    static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(target.depth, depthBytes));
    device.WaitIdle();
    const auto last = static_cast<std::size_t>(std::ranges::count(plane, 1.0f));
    const auto held = static_cast<std::size_t>(std::ranges::count(plane, 0.75f));
    Require(last == smaller.width * smaller.height && last + held == plane.size(), "after a smaller draw on both sides of a held whole draw over " + std::to_string(mappings) + " mappings, " + std::to_string(last) + " texels of the last and " + std::to_string(held) + " of the held draw are in memory");
}

struct DrawnRows {
    std::uint32_t width;
    std::uint32_t rows;
    std::uint32_t block = 0;
    bool writes = true;
};

void DrawAfterHeldDraws(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any, std::span<const DrawnRows> held, std::span<const DrawnRows> after) {
    constexpr std::size_t depthBytes = 4u * Block;
    alignas(256) static std::array<std::byte, 256u * 256u * 4u> pixels{};
    auto* depths = static_cast<float*>(AllocateWatched(depthBytes));
    const std::span<const float> plane(depths, depthBytes / sizeof(float));
    std::fill_n(depths, plane.size(), 0.25f);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(depths));
    float depth = 0.25f;
    std::string order;
    const auto draw = [&](const DrawnRows& drawn) {
        depth += drawn.writes ? 0.0625f : 0.0f;
        order += std::string(drawn.writes ? " " : " test ") + std::to_string(drawn.width) + "x" + std::to_string(drawn.rows) + "+" + std::to_string(drawn.block);
        const Surface target{address + drawn.block * Block, 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, any.swizzle};
        const auto covered = drawn.width * drawn.rows;
        Require(Draw(device, shaders, target, {.depthWrite = drawn.writes, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = depth, .maxDepth = depth}, {drawn.width, drawn.rows}, std::span(pixels).first(std::size_t{covered} * 4u)) == covered, "a draw did not cover:" + order);
    };
    {
        const QueuedRead read(address, depthBytes);
        for (const auto& drawn : held) draw(drawn);
        order += " |";
    }
    for (const auto& drawn : after) draw(drawn);
    static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(address, depthBytes));
    device.WaitIdle();
    const auto& written = *std::find_if(after.rbegin(), after.rend(), [](const DrawnRows& drawn) { return drawn.writes; });
    const auto expected = std::size_t{written.width} * written.rows;
    const auto last = static_cast<std::size_t>(std::ranges::count(plane, depth));
    Require(last == expected, "of the last draw after held draws," + order + ", " + std::to_string(last) + " of " + std::to_string(expected) + " texels are in memory");
}

void StoreAfterHeldDraws(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any) {
    constexpr std::size_t depthBytes = 4u * Block;
    constexpr std::array draws{DrawnRows{128, 100}, DrawnRows{128, 128}, DrawnRows{256, 128}, DrawnRows{128, 128, 1}, DrawnRows{256, 255}};
    alignas(256) static std::array<std::byte, 256u * 256u * 4u> pixels{};
    auto* depths = static_cast<float*>(AllocateWatched(depthBytes));
    const std::span<const float> plane(depths, depthBytes / sizeof(float));
    std::fill_n(depths, plane.size(), 0.25f);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(depths));
    float depth = 0.25f;
    {
        const QueuedRead read(address, depthBytes);
        for (const auto& drawn : draws) {
            depth += 0.0625f;
            const Surface target{address + drawn.block * Block, 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, any.swizzle};
            const auto covered = drawn.width * drawn.rows;
            Require(Draw(device, shaders, target, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = depth, .maxDepth = depth}, {drawn.width, drawn.rows}, std::span(pixels).first(std::size_t{covered} * 4u)) == covered, "a draw before a store that a queued read holds back did not cover");
        }
        static_cast<void>(RunRow(device, StoreDepthCode, address, 256, 256, any.swizzle, 22u, 0u));
    }
    static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(address, depthBytes));
    device.WaitIdle();
    const auto last = static_cast<std::size_t>(std::ranges::count(plane, depth));
    const auto stored = static_cast<std::size_t>(std::ranges::count(plane, 1.0f));
    const auto expected = std::size_t{draws.back().width} * draws.back().rows - LoadThreads;
    Require(last == expected && stored == LoadThreads, "after five draws of different sizes and a store that a queued read held back, " + std::to_string(last) + " of " + std::to_string(expected) + " texels of the last draw and " + std::to_string(stored) + " of " + std::to_string(LoadThreads) + " of the store are in memory");
}

void RepeatTestedSurface(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any) {
    constexpr VkExtent2D whole{256, 256};
    constexpr VkExtent2D part{128, 128};
    alignas(256) static std::array<std::byte, 256u * 256u * 4u> pixels{};
    auto* depths = static_cast<float*>(AllocateWatched(4u * Block));
    std::fill_n(depths, 4u * Block / sizeof(float), 0.25f);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const Surface first{static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(depths)), 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, any.swizzle};
    auto second = first;
    second.depth += Block;
    const auto draw = [&](const Surface& target, VkExtent2D extent, bool writes) {
        static_cast<void>(Draw(device, shaders, target, {.depthWrite = writes, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.5f, .maxDepth = 0.5f}, extent, std::span(pixels).first(std::size_t{extent.width} * extent.height * 4u)));
    };
    const auto repeats = [&] {
        AgcDriver::Graphics::DepthTarget target{second.depth, second.stencil, part, second.format, 1.0f, second.clearStencil, second.htile, second.htileStencil};
        target.depthSwizzle = second.swizzle;
        return AgcDriver::Graphics::RepeatDepthSurfaceView(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), target, true, false) != VK_NULL_HANDLE;
    };
    draw(first, whole, true);
    draw(second, part, false);
    Require(!repeats(), "a writing draw repeats a surface that was only tested over another surface's pending draw");
    draw(second, part, true);
    Require(repeats(), "a writing draw cannot repeat the surface of the last writing draw");
    static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(first.depth, 4u * Block));
    device.WaitIdle();
}

void StoreAroundHeldDraw(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any, std::uint32_t slice, bool stencil, bool sameSurface) {
    constexpr VkExtent2D extent{256, 256};
    constexpr std::uint32_t whole = extent.width * extent.height;
    alignas(256) static std::array<std::byte, whole * 4u> pixels{};
    const auto allocate = [&] {
        auto* plane = static_cast<float*>(AllocateWatched(4u * Block));
        std::fill_n(plane, whole, 0.25f);
        return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(plane));
    };
    const auto plane = allocate();
    const std::size_t planeBytes = stencil ? Block : 4u * Block;
    const auto surface = [&] { return stencil ? Surface{allocate(), plane, 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, slice, 0, any.swizzle} : Surface{plane, 0, 0, false, VK_FORMAT_D32_SFLOAT, slice, 0, any.swizzle}; };
    const auto first = surface();
    const auto second = sameSurface ? first : stencil ? surface() : Surface{plane, allocate(), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, slice, 0, any.swizzle};
    Require(sameSurface || first.depth != second.depth || first.stencil != second.stencil, "the held draw does not use another surface");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto draw = [&](const Surface& target, std::uint32_t value, float depth, bool writes) {
        const auto compare = writes ? VK_COMPARE_OP_ALWAYS : VK_COMPARE_OP_EQUAL;
        DepthFastClearHarness::DrawOptions options{.depthTest = !stencil, .depthWrite = !stencil && writes, .depthCompare = compare, .stencilTest = stencil, .minDepth = depth, .maxDepth = depth};
        if (stencil) options.stencil = {VK_STENCIL_OP_KEEP, writes ? VK_STENCIL_OP_REPLACE : VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, compare, 0xffu, writes ? 0xffu : 0u, value};
        return Draw(device, shaders, target, options, extent, pixels);
    };
    const auto store = [&](std::span<const std::uint32_t> code) { static_cast<void>(RunRow(device, code, plane, extent.width, extent.height, any.swizzle, stencil ? 5u : 22u, 0u)); };
    const auto where = " after a store, a held draw and a store of another value into the " + std::string(stencil ? "stencil" : "depth") + " plane of slice " + std::to_string(slice) + (sameSurface ? ", read through the same surface" : ", read through another surface");
    store(stencil ? StoreStencilCode : StoreDepthCode);
    {
        const QueuedRead read(plane, planeBytes);
        Require(draw(second, 11u, 0.75f, true) == whole, "the held draw did not cover" + where);
        store(stencil ? StoreSecondStencilCode : StoreSecondDepthCode);
    }
    if (!stencil && !sameSurface && slice != 0u) static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(plane, planeBytes));
    const auto stored = draw(first, 5u, 0.5f, false);
    const auto drawn = draw(first, 11u, 0.75f, false);
    Require(stored == LoadThreads && drawn == whole - LoadThreads, std::to_string(stored) + " samples hold the store and " + std::to_string(drawn) + " the draw" + where);
    static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(plane, planeBytes));
    device.WaitIdle();
    const auto held = [&](std::uint8_t value, float depth) { return stencil ? std::ranges::count(std::span(reinterpret_cast<const std::uint8_t*>(plane), whole), value) : std::ranges::count(std::span(reinterpret_cast<const float*>(plane), whole), depth); };
    Require(held(5u, 0.5f) == LoadThreads && held(11u, 0.75f) == whole - LoadThreads, std::to_string(held(5u, 0.5f)) + " texels in memory hold the store and " + std::to_string(held(11u, 0.75f)) + " the draw" + where);
}

struct StoreAtRead {
    std::uint8_t* plane = nullptr;
    std::size_t bytes = 0;
    std::uint32_t reads = 0;
    std::uint32_t nextUnitReads = 0;
    std::size_t offset = 0;
};
StoreAtRead storeAtRead;

void StoreBeforePlaneRead(std::uint64_t address, std::size_t bytes) {
    const auto plane = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(storeAtRead.plane));
    if (storeAtRead.reads == 0u || address >= plane + storeAtRead.bytes || address + bytes <= plane || --storeAtRead.reads != 0u) return;
    std::fill_n(storeAtRead.plane + storeAtRead.offset, sizeof(float), std::uint8_t{1});
    storeAtRead.reads = std::exchange(storeAtRead.nextUnitReads, 0u);
    storeAtRead.offset += Block;
    AgcDriver::GuestMemory::BumpCollectEpoch();
}

bool DrawDuringLoad(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any, std::uint32_t slice, bool stencil, std::uint32_t reads, std::uint32_t nextUnitReads = 0) {
    constexpr VkExtent2D extent{256, 256};
    constexpr std::uint32_t whole = extent.width * extent.height;
    constexpr std::size_t depthBytes = 4u * Block;
    alignas(256) static std::array<std::byte, whole * 4u> pixels{};
    auto* depths = static_cast<std::uint8_t*>(AllocateWatched(depthBytes));
    auto* stencils = static_cast<std::uint8_t*>(AllocateWatched(Block));
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto address = [](const void* plane) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(plane)); };
    const Surface target{address(depths), address(stencils), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, slice, 0, any.swizzle};
    auto other = target;
    other.slice = 0u;
    other.stencil = address(AllocateWatched(Block));
    const auto name = std::string(stencil ? "stencil" : "depth") + " plane of slice " + std::to_string(slice);
    const auto draw = [&](const Surface& surface, bool writes) {
        const auto compare = writes ? VK_COMPARE_OP_ALWAYS : VK_COMPARE_OP_EQUAL;
        DepthFastClearHarness::DrawOptions options{.depthTest = !stencil, .depthWrite = !stencil && writes, .depthCompare = compare, .stencilTest = stencil};
        options.stencil = {VK_STENCIL_OP_KEEP, writes ? VK_STENCIL_OP_REPLACE : VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, compare, 0xffu, writes ? 0xffu : 0u, 11u};
        options.minDepth = options.maxDepth = 0.75f;
        return Draw(device, shaders, surface, options, extent, pixels);
    };
    if (stencil) static_cast<void>(RunRow(device, StoreStencilCode, target.stencil, extent.width, extent.height, any.swizzle, 5u, 0u));
    else static_cast<void>(draw(other, false));
    storeAtRead = {stencil ? stencils : depths, stencil ? Block : depthBytes, reads, nextUnitReads};
    AgcDriver::GuestMemory::SetReadGuards(&StoreBeforePlaneRead, &StoreBeforePlaneRead);
    static_cast<void>(draw(target, true));
    AgcDriver::GuestMemory::SetReadGuards(nullptr, nullptr);
    if (storeAtRead.reads + storeAtRead.nextUnitReads != 0u) return false;
    const auto stores = static_cast<std::uint32_t>(storeAtRead.offset / Block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto samples = draw(target, false);
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(address(storeAtRead.plane), storeAtRead.bytes));
    device.WaitIdle();
    std::size_t held = 0;
    for (std::size_t texel = 0; texel < whole; ++texel) held += (stencil ? static_cast<float>(stencils[texel]) / 11.0f : reinterpret_cast<const float*>(depths)[texel] / 0.75f) == 1.0f ? 1u : 0u;
    Require(samples + stores >= whole && held + stores >= whole, std::to_string(samples) + " samples and " + std::to_string(held) + " texels in memory of " + std::to_string(whole) + " hold a draw into the " + name + " whose load met a CPU store of one texel in " + std::to_string(stores) + " blocks");
    return true;
}

bool StencilStoreBehindQueuedRead(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any, std::uint32_t slice, std::uint32_t reads) {
    constexpr VkExtent2D extent{256, 256};
    constexpr std::uint32_t whole = extent.width * extent.height;
    alignas(256) static std::array<std::byte, whole * 4u> pixels{};
    auto* stencils = static_cast<std::uint8_t*>(AllocateWatched(Block));
    std::fill_n(stencils, Block, std::uint8_t{3});
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto address = [](const void* plane) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(plane)); };
    const Surface target{address(AllocateWatched(4u * Block)), address(stencils), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, slice, 0, any.swizzle};
    auto other = target;
    other.depth = address(AllocateWatched(4u * Block));
    if (reads == 0u) other.slice = 0u;
    const auto draw = [&](const Surface& surface, std::uint8_t value, bool writes) {
        DepthFastClearHarness::DrawOptions options{.depthTest = false, .stencilTest = true};
        options.stencil = {VK_STENCIL_OP_KEEP, writes ? VK_STENCIL_OP_REPLACE : VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, writes ? VK_COMPARE_OP_ALWAYS : VK_COMPARE_OP_EQUAL, 0xffu, writes ? 0xffu : 0u, value};
        return Draw(device, shaders, surface, options, extent, pixels);
    };
    Require(draw(other, 11u, true) == whole, "the draw before a queued read did not cover the stencil plane");
    {
        const QueuedRead read(target.stencil, Block);
        if (reads == 0u) Require(draw(target, 11u, false) == whole, "a test beside a queued read does not see the older draw");
        static_cast<void>(RunRow(device, StoreStencilCode, target.stencil, extent.width, extent.height, any.swizzle, 5u, 0u));
    }
    const auto value = static_cast<std::uint8_t>(reads == 0u ? 11u : 12u);
    if (reads != 0u) {
        storeAtRead = {stencils, Block, reads};
        AgcDriver::GuestMemory::SetReadGuards(&StoreBeforePlaneRead, &StoreBeforePlaneRead);
        static_cast<void>(draw(target, value, true));
        AgcDriver::GuestMemory::SetReadGuards(nullptr, nullptr);
        if (storeAtRead.reads != 0u) return false;
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }
    const auto samples = draw(target, value, false);
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(target.stencil, Block));
    device.WaitIdle();
    const auto drawn = static_cast<std::uint32_t>(std::count(stencils, stencils + Block, value));
    const auto stored = static_cast<std::uint32_t>(std::count(stencils, stencils + Block, std::uint8_t{4}));
    const auto name = " in the stencil plane of slice " + std::to_string(slice) + " after a queued read";
    if (reads == 0u) Require(samples == whole - LoadThreads && drawn == whole - LoadThreads && stored == LoadThreads, std::to_string(samples) + " samples and " + std::to_string(drawn) + " bytes hold the draw and " + std::to_string(stored) + " of " + std::to_string(LoadThreads) + " bytes hold the store made over it" + name);
    else Require(samples + sizeof(float) >= whole && drawn + sizeof(float) >= whole, std::to_string(samples) + " samples and " + std::to_string(drawn) + " bytes hold the last whole draw, a CPU store came before read " + std::to_string(reads) + name);
    return true;
}

struct OverlappingStores {
    std::array<std::uint32_t, 2> heights;
    std::uint32_t row = 0;
    std::size_t cpuOffset = 0;
    bool cpuBetween = false;
};

constexpr std::array OverlappingStoreOrders{
    OverlappingStores{{256, 128}},
    OverlappingStores{{128, 256}},
    OverlappingStores{{256, 128}, 0, Block + 0x9000, true},
    OverlappingStores{{256, 128}, 0, Block + 0x9000},
    OverlappingStores{{128, 256}, 0, Block + 0x9000},
    OverlappingStores{{256, 128}, 0, 0x9000},
    OverlappingStores{{256, 128}, 64},
    OverlappingStores{{128, 256}, 64},
    OverlappingStores{{256, 128}, 300},
    OverlappingStores{{128, 256}, 300},
};

void StoreTwoImagesBehindQueuedRead(AgcDriver::VulkanDevice& device, const OverlappingStores& stores, bool awaitsQueuedReads) {
    constexpr std::uint32_t swizzle = 27;
    constexpr std::uint32_t width = 256;
    constexpr std::size_t bytes = 4u * Block;
    constexpr float cpuValue = 0.25f;
    const auto run = [&](bool together) {
        auto* memory = static_cast<float*>(AllocateWatched(bytes));
        std::fill_n(memory, bytes / sizeof(float), 0.0f);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(memory));
        const auto store = [&](std::span<const std::uint32_t> code, std::uint32_t height) {
            std::unique_lock gpuLock(AgcDriver::GuestMemory::GpuMutex(), std::defer_lock);
            if (!awaitsQueuedReads) gpuLock.lock();
            static_cast<void>(RunRow(device, code, address, width, height, swizzle, 22u, 0u, 0u, awaitsQueuedReads));
        };
        const auto flush = [&] {
            static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(address, bytes));
            device.WaitIdle();
        };
        const auto writeFromCpu = [&] {
            *reinterpret_cast<volatile float*>(address + stores.cpuOffset) = cpuValue;
            AgcDriver::GuestMemory::BumpCollectEpoch();
        };
        {
            std::optional<QueuedRead> read;
            if (together) read.emplace(address, bytes);
            store(StoreDepthCode, stores.heights[0]);
            if (!together) flush();
            if (stores.cpuOffset != 0 && stores.cpuBetween) writeFromCpu();
            const std::span<const std::uint32_t> second = stores.row == 0u ? StoreSecondDepthCode : stores.row == 64u ? StoreHalfInRow64Code : StoreHalfInRow300Code;
            store(second, stores.heights[1]);
            if (!together) flush();
            if (stores.cpuOffset != 0 && !stores.cpuBetween) writeFromCpu();
        }
        flush();
        return std::vector<float>(memory, memory + bytes / sizeof(float));
    };
    const auto apart = run(false);
    const auto together = run(true);
    const auto name = " of images of " + std::to_string(stores.heights[0]) + " and " + std::to_string(stores.heights[1]) + " rows, the second store in row " + std::to_string(stores.row) + (stores.cpuOffset == 0 ? "" : std::string(", a CPU write at ") + std::to_string(stores.cpuOffset) + (stores.cpuBetween ? " between them" : " after them")) + (awaitsQueuedReads ? ", the second dispatch waits" : ", both held");
    const auto count = [](const std::vector<float>& texels, float value) { return static_cast<std::uint32_t>(std::ranges::count(texels, value)); };
    const bool writes = stores.row < stores.heights[1];
    Require(count(apart, 0.5f) == (writes ? LoadThreads : 0u) && count(apart, 1.0f) == (writes && stores.row == 0u ? 0u : LoadThreads), "two stores that each went to memory on their own do not hold the expected texels" + name);
    const bool cpuInSharedBlock = stores.cpuOffset != 0 && stores.cpuOffset < Block;
    if (cpuInSharedBlock) std::puts("two pending images and a CPU write in the block of their texels: the texels are not checked, only the CPU write and the rest");
    std::size_t wrong = 0;
    for (std::size_t texel = 0; texel < apart.size(); ++texel) {
        if (cpuInSharedBlock && apart[texel] == 0.5f) continue;
        wrong += together[texel] != apart[texel] ? 1u : 0u;
    }
    Require(wrong == 0u, std::to_string(wrong) + " texels in memory do not hold the newest write after one flush" + name);
}

struct RowStep {
    enum class Kind { Store, Load, ReadBehind } kind;
    std::uint32_t format = 22;
    std::uint32_t row = 0;
    std::uint32_t height = 256;
    std::uint32_t layer = 0;
    std::uint32_t pipeBankXor = 0;
    std::uint32_t pitch = 0;
};

struct RowOrder {
    const char* name;
    std::vector<RowStep> steps;
};

const std::vector<RowOrder>& RowOrders() {
    using enum RowStep::Kind;
    static const std::vector<RowOrder> orders{
        {"two rows", {{Store}, {Store, 20, 5}, {Load}, {Load, 22, 5}, {Load, 20}, {Load, 20, 5}}},
        {"a load in between", {{Store}, {Load}, {Store, 20, 5}, {Load, 20}}},
        {"three images", {{Store}, {Store, 20, 5}, {Store, 21, 200}, {Load}, {Load, 20, 5}, {Load, 22, 200}, {Load, 21, 5}}},
        {"an image written again", {{Store}, {Store, 20, 5}, {Store, 22, 100}, {Store, 20, 200}, {Load}, {Load, 22, 5}, {Load, 20, 100}, {Load, 22, 200}}},
        {"512 rows before 255", {{Store, 22, 5, 512}, {Store, 22, 0, 255}, {Load, 22, 5, 255}, {Load, 22, 0, 512}}},
        {"255 rows before 512", {{Store, 22, 0, 255}, {Store, 22, 5, 512}, {Load, 22, 5, 255}, {Load, 22, 0, 512}}},
        {"one slice beside two arrays", {{Store}, {Store, 22, 0, 256, 1}, {Store, 20, 5, 256, 1}, {Load}, {Load, 22, 5, 256, 1}, {Load, 20, 0, 256, 1}}},
        {"another pipe and bank XOR", {{Store}, {Store, 22, 5, 256, 0, 0x100}, {Load}, {Load, 22, 5, 256, 0, 0x100}}},
        {"another linear pitch", {{Store, 22, 5, 256, 0, 0, 256}, {Store, 22, 5, 256, 0, 0, 512}, {Load, 22, 5, 256, 0, 0, 256}, {Load, 22, 5, 256, 0, 0, 512}}},
        {"a queued read in between", {{Store}, {ReadBehind}, {Store, 20, 5}, {Load}, {Load, 20, 5}}},
        {"a cached view of an older image", {{Store}, {ReadBehind}, {Load}, {ReadBehind}, {Store, 20, 5}, {Load, 22, 5}}},
        {"a view cached before its own image exists", {{ReadBehind}, {Store, 20}, {ReadBehind}, {Load}, {ReadBehind}, {Store, 22, 5}, {Load, 22, 5}}},
        {"a view of the second format cached first", {{ReadBehind}, {Store}, {ReadBehind}, {Load, 20}, {ReadBehind}, {Store, 20, 5}, {Load, 20, 5}}},
        {"a view cached first and a queued read at the end", {{ReadBehind}, {Store, 20}, {ReadBehind}, {Load}, {ReadBehind}, {Store, 22, 5}, {Load, 22, 5}, {ReadBehind}}},
        {"a view cached from another format", {{ReadBehind}, {Store, 21}, {ReadBehind}, {Load}, {ReadBehind}, {Store, 22, 5}, {Load, 22, 5}}},
        {"a view of a third format cached first", {{ReadBehind}, {Store, 20}, {ReadBehind}, {Load, 21}, {ReadBehind}, {Store, 21, 5}, {Load, 21, 5}}},
        {"both rows through a view cached first", {{ReadBehind}, {Store, 20}, {ReadBehind}, {Load}, {ReadBehind}, {Store, 22, 5}, {Load}, {Load, 22, 5}}},
        {"a queued read before an image is written again", {{ReadBehind}, {Store, 20}, {Store, 22, 5}, {ReadBehind}, {Store, 20, 200}, {Load, 22, 200}}},
        {"two queued reads", {{ReadBehind}, {Store, 20}, {Store, 22, 5}, {Store, 22, 200}, {ReadBehind}, {Store, 20, 100}, {Load, 22, 100}, {Load, 20, 5}}},
    };
    return orders;
}

void KeepRowsOfEveryImage(AgcDriver::VulkanDevice& device, const RowOrder& order) {
    using enum RowStep::Kind;
    constexpr std::uint32_t swizzle = 27;
    constexpr std::size_t bytes = 16u * Block;
    auto* memory = static_cast<float*>(AllocateWatched(bytes));
    std::fill_n(memory, bytes / sizeof(float), 0.25f);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(memory));
    const auto name = std::string(", ") + order.name + ", behind a queued read";
    const auto flush = [&device, address] {
        static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(address, bytes));
        device.WaitIdle();
    };
    const auto storedTexels = [memory] { return static_cast<std::size_t>(std::count(memory, memory + bytes / sizeof(float), 1.0f)); };
    std::size_t stores = 0;
    std::vector<std::pair<std::size_t, std::size_t>> reads;
    reads.reserve(order.steps.size());
    {
        QueuedRead queued(address, bytes);
        for (std::size_t at = 0; at < order.steps.size(); ++at) {
            const auto& step = order.steps[at];
            if (step.kind == ReadBehind) {
                auto& seen = reads.emplace_back(stores * LoadThreads, 0u);
                AgcDriver::DriverDetail::DrawPipeline::Queue0().Enqueue([&seen, flush, storedTexels] {
                    std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
                    flush();
                    seen.second = storedTexels();
                }, {}, 0, {}, {{address, address + bytes}});
                queued.HoldQueue();
                continue;
            }
            const std::span<const std::uint32_t> code = step.kind == Store ? (step.layer == 0u ? StoreDepthCode : StoreDepthLayerCode) : step.layer == 0u ? LoadCode : LoadLayerCode;
            const auto seen = RunRow(device, code, address | step.pipeBankXor, 256u, step.height, step.pitch != 0u ? 0u : swizzle, step.format, step.layer, step.row, true, step.pitch);
            if (step.kind == Store) ++stores;
            else Require(RowHolds(seen, 1.0f), "load " + std::to_string(at) + " does not see the store into row " + std::to_string(step.row) + name);
        }
    }
    for (const auto& [expected, seen] : reads) Require(seen == expected, "a queued read sees " + std::to_string(seen) + " of " + std::to_string(expected) + " texels stored before it" + name);
    flush();
    Require(storedTexels() == stores * LoadThreads, "memory holds " + std::to_string(storedTexels()) + " of " + std::to_string(stores * LoadThreads) + " stored texels" + name);
}

void UseHeldImageThroughOtherFormats(AgcDriver::VulkanDevice& device) {
    constexpr std::uint32_t swizzle = 27;
    constexpr std::uint32_t unorm = 56;
    constexpr std::uint32_t srgb = 130;
    constexpr std::size_t bytes = 4u * Block;
    auto* memory = static_cast<std::uint32_t*>(AllocateWatched(bytes));
    std::fill_n(memory, bytes / sizeof(std::uint32_t), 0u);
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(memory));
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto sees = [&](std::uint32_t format, std::uint32_t row, std::uint32_t value) {
        const auto seen = RunRow(device, LoadCode, address, 256u, 256u, swizzle, format, 0u, row, true);
        return std::all_of(seen.begin(), seen.end(), [&](std::uint32_t texel) { return texel == value; });
    };
    {
        const QueuedRead queued(address, bytes);
        const auto awaited = AwaitedStores;
        static_cast<void>(RunRow(device, StoreDepthCode, address, 256u, 256u, swizzle, unorm, 0u, 0u, true));
        static_cast<void>(RunRow(device, StoreDepthCode, address, 256u, 256u, swizzle, srgb, 0u, 5u, true));
        Require(AwaitedStores == awaited, "a store through a second format of the same storage image waited for a queued read");
        for (const std::uint32_t format : {unorm, srgb}) {
            for (const std::uint32_t row : {0u, 5u}) Require(sees(format, row, std::bit_cast<std::uint32_t>(1.0f)), "a load of format " + std::to_string(format) + " does not see the store into row " + std::to_string(row) + " of the storage image it shares");
        }
        Require(AwaitedStores == awaited, "a load through a second format of the same storage image waited for a queued read");
        static_cast<void>(RunRow(device, StoreDepthCode, address, 256u, 256u, swizzle, 20u, 0u, 100u, true));
        Require(AwaitedStores == awaited + 1u, "a store through another storage image did not wait once for a queued read");
    }
    static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(address, bytes));
    device.WaitIdle();
    const auto stored = std::count_if(memory, memory + bytes / sizeof(std::uint32_t), [](std::uint32_t texel) { return texel != 0u; });
    Require(stored == 3 * static_cast<std::ptrdiff_t>(LoadThreads), "memory holds " + std::to_string(stored) + " of " + std::to_string(3 * LoadThreads) + " texels stored through other formats");
}

void LoadHeldImageWithFewerMips(AgcDriver::VulkanDevice& device) {
    constexpr std::uint32_t swizzle = 27;
    auto* memory = static_cast<float*>(AllocateWatched(Block));
    std::fill_n(memory, Block / sizeof(float), 0.25f);
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(memory));
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const QueuedRead queued(address, Block);
    const auto awaited = AwaitedStores;
    static_cast<void>(RunRow(device, StoreDepthCode, address, 64u, 64u, swizzle, 22u, 0u, 5u, true, 0u, 3u));
    Require(RowHolds(RunRow(device, LoadCode, address, 64u, 64u, swizzle, 22u, 0u, 5u, true, 0u, 2u), 1.0f), "a load through two of three mips does not see the store behind a queued read");
    Require(AwaitedStores == awaited, "a load through two of the three mips of a storage image waited for a queued read");
}

void HeldImageServesOnlyWhatTheLookupServes(AgcDriver::VulkanDevice& device) {
    constexpr std::uint32_t swizzle = 27;
    constexpr std::size_t bytes = 4u * Block;
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(AllocateWatched(bytes)));
    auto* keys = static_cast<std::byte*>(AllocateWatched(Block));
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const QueuedRead queued(address, bytes);
    std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
    static_cast<void>(RunRow(device, StoreDepthCode, address, 256u, 256u, swizzle, 22u, 0u));
    const auto image = AgcDriver::Graphics::StorageTexture::FindPending(address, bytes, true);
    Require(image != nullptr, "a store behind a queued read leaves no pending image");
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const auto stored = [&](const auto& view) { return AgcDriver::Graphics::StorageViewUsesImage(context, *image, view); };
    const auto sampled = [&](const auto& view, bool compared) { return AgcDriver::Graphics::SampledViewUsesImage(context, *image, view, image->GuestBytes(), compared); };
    auto view = image->Descriptor();
    Require(stored(view) && sampled(view, false), "the view of a pending image does not use it");
    Require(!sampled(view, true), "a depth compare of a surface too small for a depth copy uses the pending image");
    view.dccAddress = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(keys));
    for (const bool cleared : {false, true}) {
        std::fill_n(keys, Block, cleared ? std::byte{0} : std::byte{0xff});
        AgcDriver::GuestMemory::BumpCollectEpoch();
        const auto name = std::string(cleared ? "clear" : "uncompressed") + " DCC keys of its own";
        Require(stored(view) != cleared, "a storage view with " + name + (cleared ? " uses the pending image" : " does not use the pending image"));
        Require(sampled(view, false) != cleared, "a sampled view with " + name + (cleared ? " uses the pending image" : " does not use the pending image"));
    }
}

void ScanNamesNewestPendingImage(AgcDriver::VulkanDevice& device) {
    constexpr std::uint32_t swizzle = 27;
    constexpr std::size_t bytes = 4u * Block;
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(AllocateWatched(bytes)));
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const QueuedRead queued(address, bytes);
    std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
    for (const std::uint32_t format : {22u, 20u, 22u}) {
        static_cast<void>(RunRow(device, StoreDepthCode, address, 256u, 256u, swizzle, format, 0u));
        const auto newest = AgcDriver::Graphics::StorageTexture::FindPending(address, bytes, true);
        Require(newest != nullptr && newest->Descriptor().format == format, "the newest pending image is not the one of format " + std::to_string(format));
        AgcDriver::Graphics::StorageTexture::PendingQuery query{address, address + bytes, nullptr, nullptr, false};
        static_cast<void>(AgcDriver::Graphics::StorageTexture::ScanPending(std::span(&query, 1)));
        Require(query.overlaps && query.found == newest.get(), "a scan does not name the newest pending image, the one of format " + std::to_string(format));
    }
}

void ResizedDrawAfterPlainStore(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any, std::uint32_t slice) {
    constexpr VkExtent2D extent{256, 256};
    constexpr VkExtent2D narrower{255, 256};
    constexpr std::size_t covered = narrower.width * narrower.height;
    alignas(256) static std::array<std::byte, extent.width * extent.height * 4u> pixels{};
    auto* stencils = static_cast<std::uint8_t*>(AllocateWatched(Block));
    std::fill_n(stencils, Block, std::uint8_t{3});
    const auto address = [](const void* plane) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(plane)); };
    const Surface wide{address(AllocateWatched(4u * Block)), address(stencils), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, slice, 0, any.swizzle};
    auto narrow = wide;
    narrow.depth = address(AllocateWatched(4u * Block));
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto draw = [&](const Surface& target, VkExtent2D size, std::uint8_t value, bool writes) {
        DepthFastClearHarness::DrawOptions options{.depthTest = false, .stencilTest = true};
        options.stencil = {VK_STENCIL_OP_KEEP, writes ? VK_STENCIL_OP_REPLACE : VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, writes ? VK_COMPARE_OP_ALWAYS : VK_COMPARE_OP_EQUAL, 0xffu, writes ? 0xffu : 0u, value};
        return Draw(device, shaders, target, options, size, pixels);
    };
    static_cast<void>(RunRow(device, StoreStencilCode, wide.stencil, extent.width, extent.height, any.swizzle, 5u, 0u));
    Require(draw(narrow, narrower, 11u, true) == covered, "the draw of another size did not cover its stencil plane");
    static_cast<void>(draw(wide, extent, 200u, false));
    const auto samples = draw(narrow, narrower, 11u, false);
    Draw(device, Compile(device, stencils), any, {.depthTest = false});
    const auto held = static_cast<std::size_t>(std::count(stencils, stencils + Block, std::uint8_t{11}));
    const bool imported = std::getenv("APS5_NO_HOST_IMPORT") == nullptr;
    Require(samples == covered && (imported || held == covered), std::to_string(samples) + " samples and " + std::to_string(held) + " bytes in memory of " + std::to_string(covered) + " hold a draw of another size into the stencil plane of slice " + std::to_string(slice) + " between a plain store and a bind");
}

void DrawBeforeRewatch(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any, bool stencil) {
    constexpr std::size_t texels = static_cast<std::size_t>(Width) * Height;
    auto* depth = static_cast<float*>(AllocateWatched(Block));
    auto* stencils = static_cast<std::uint8_t*>(AllocateWatched(Block));
    const auto address = [](const void* plane) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(plane)); };
    const Surface target{address(depth), address(stencils), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, any.swizzle};
    const auto begin = stencil ? target.stencil : target.depth;
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> watchedAgain{{{begin, begin + Block}}};
    const auto reader = Compile(device, reinterpret_cast<const void*>(begin));
    const auto name = std::string(stencil ? "stencil" : "depth");
    const auto draw = [&](std::uint8_t value) {
        DepthFastClearHarness::DrawOptions options{.depthTest = !stencil, .depthWrite = !stencil, .depthCompare = VK_COMPARE_OP_ALWAYS, .stencilTest = stencil};
        options.stencil = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, value};
        options.minDepth = options.maxDepth = static_cast<float>(value) / 4.0f;
        Require(Draw(device, shaders, target, options) == Covered, "a " + name + " draw before its memory is watched again did not cover the target");
    };
    const auto expect = [&](std::uint8_t value, std::size_t count, const char* what) {
        Draw(device, reader, any, {.depthTest = false});
        const auto held = stencil ? static_cast<std::size_t>(std::count(stencils, stencils + Block, value)) : Holding({depth, Block / sizeof(float)}, static_cast<float>(value) / 4.0f);
        Require(held == count, std::to_string(held) + " texels of a " + name + " plane hold " + what + ", expected " + std::to_string(count));
    };
    draw(2u);
    expect(2u, texels, "the first draw");
    draw(1u);
    AgcDriver::GuestMemory::Rewatch(watchedAgain);
    expect(1u, texels, "the draw before the memory was watched again");
    AgcDriver::GuestMemory::Unwatch(begin, Block);
    draw(2u);
    if (stencil) std::fill_n(stencils, Block, std::uint8_t{3});
    else std::fill_n(depth, Block / sizeof(float), 0.75f);
    AgcDriver::GuestMemory::Rewatch(watchedAgain);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    expect(3u, stencil ? Block : Block / sizeof(float), "what the CPU wrote before the memory was watched again");
    if (!stencil) return;
    draw(1u);
    const std::vector<std::byte> stored(Block, std::byte{2});
    AgcDriver::GuestMemory::Write(begin, stored);
    AgcDriver::GuestMemory::Unwatch(begin + 4096u, 4096u);
    AgcDriver::GuestMemory::Rewatch(std::array<std::pair<std::uint64_t, std::uint64_t>, 1>{{{begin + 4096u, begin + 8192u}}});
    DepthFastClearHarness::DrawOptions options{.depthTest = false, .stencilTest = true};
    options.stencil = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL, 0xffu, 0u, 2u};
    const auto passed = Draw(device, shaders, target, options);
    Require(passed == Covered, std::to_string(passed) + " of " + std::to_string(Covered) + " samples hold what the driver stored into a stencil plane before one of its pages was watched again");
}

void DrawBlendKeepingMemory(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& compiled, std::uint64_t address) {
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderRecompiler::ShaderStage::Vertex, &compiled.vertex, 0},
        {ShaderRecompiler::ShaderStage::Fragment, &compiled.pixel, PixelPushOffset(compiled.vertexPush, device.Target())}
    }};
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 32u, 32u, std::nullopt, std::nullopt};
    state.color = {address, {Width, Height}, VK_FORMAT_R8G8B8A8_UNORM, ColorBytes, 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {Width, Height};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(Height), static_cast<float>(Width), -static_cast<float>(Height), 0.0f, 1.0f};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {Width, Height}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend = {VK_TRUE, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD, 15};
    state.blends = {state.blend};
    state.blendConstants = {};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(DepthFastClearHarness::Triangles().size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
    device.WaitIdle();
}

void CheckClearWithoutDepthWrite(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any, bool drawnBefore, bool noted) {
    constexpr auto texels = static_cast<std::size_t>(Width) * Height;
    auto* block = static_cast<float*>(AllocateWatched(Block));
    const std::span<float> plane(block, Block / sizeof(float));
    std::fill(plane.begin(), plane.end(), 0.25f);
    Htile.fill(0xffffffffu);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const Surface surface{reinterpret_cast<std::uintptr_t>(block), 0, reinterpret_cast<std::uintptr_t>(Htile.data()), false, VK_FORMAT_D32_SFLOAT, 0, 0, any.swizzle};
    const auto reader = Compile(device, block);
    const std::string name = std::string(noted ? "a noted fill" : "the words") + " of the HTILE of " + (drawnBefore ? "a surface drawn and stored before" : "a new surface");
    if (drawnBefore) {
        Require(Draw(device, shaders, surface, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}) == Covered, "the draw before a clear from " + name + " did not cover the target");
        Draw(device, reader, any, {.depthTest = false});
        Require(Holding(plane, 0.5f) == texels, "a vertex fetch did not see the depth drawn before a clear from " + name);
    }
    if (noted) AgcDriver::Graphics::NoteDepthMetadataFill(surface.htile, HtileBytes, 0u);
    else Htile.fill(0u);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(Draw(device, shaders, surface, {}) == Covered, "a draw that only tests depth did not take a clear from " + name);
    Draw(device, reader, any, {.depthTest = false});
    const auto cleared = Holding(plane, 1.0f);
    Require(cleared >= texels, std::to_string(cleared) + " of " + std::to_string(texels) + " texels in memory hold the clear that a draw without depth writes took from " + name);
}

enum class StencilWriter { OtherLayout, OtherFormat, ColorTarget };

void OverwriteStencilUnderDepth(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Surface& any, StencilWriter writer) {
    constexpr VkExtent2D extent{256, 256};
    constexpr std::size_t whole = static_cast<std::size_t>(extent.width) * extent.height;
    constexpr std::size_t unit = Block / sizeof(float);
    constexpr std::array Names{"a store with the layout of slice 0", "a store of another format", "a color target"};
    alignas(256) static std::array<std::byte, whole * 4u> pixels{};
    const auto& [slice, sliceXor] = SliceXors.front();
    const bool sliced = writer == StencilWriter::OtherLayout;
    auto* depth = static_cast<float*>(AllocateWatched(whole * sizeof(float)));
    auto* stencil = static_cast<std::uint8_t*>(AllocateWatched(whole));
    std::fill_n(depth, whole, 0.75f);
    std::fill_n(stencil, whole, std::uint8_t{3});
    Htile.fill(0xffffffffu);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const Surface target{reinterpret_cast<std::uintptr_t>(depth), reinterpret_cast<std::uintptr_t>(stencil), reinterpret_cast<std::uintptr_t>(Htile.data()), false, VK_FORMAT_D32_SFLOAT_S8_UINT, sliced ? slice : 0u, 0, any.swizzle};
    const auto name = std::string(" after ") + Names[static_cast<std::size_t>(writer)] + " replaced only the stencil plane";
    const auto draw = [&](float value, bool writes) {
        const auto passed = Draw(device, shaders, target, {.depthWrite = writes, .depthCompare = writes ? VK_COMPARE_OP_ALWAYS : VK_COMPARE_OP_EQUAL, .minDepth = value, .maxDepth = value}, extent, pixels);
        Require(passed == whole, std::to_string(passed) + " of " + std::to_string(whole) + " samples " + (writes ? "are drawn at depth " : "hold depth ") + std::to_string(value) + (writes ? "" : name));
    };
    const auto fetch = [&](const void* plane) { Draw(device, Compile(device, plane), any, {.depthTest = false}); };
    const auto replaceStencil = [&] {
        if (writer == StencilWriter::ColorTarget) DrawBlendKeepingMemory(device, shaders, target.stencil);
        else if (writer == StencilWriter::OtherFormat) RunRow(device, StoreStencilCode, target.stencil, 64u, 64u, AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kR64KBX), 75u, 0u);
        else RunRow(device, StoreStencilCode, target.stencil, extent.width, extent.height, any.swizzle, 5u, 0u);
    };
    for (const float value : {0.25f, 0.5f}) {
        draw(value, true);
        const auto before = AgcDriver::Graphics::DepthPlaneStoreCounts().units;
        replaceStencil();
        Require(RowHolds(LoadRow(device, target.depth | (sliced ? sliceXor : 0u), extent.width, extent.height, any.swizzle), value), "a texture over the depth plane does not read the last draw" + name);
        fetch(depth);
        const auto held = Holding({depth, whole}, value);
        Require(held == whole, std::to_string(held) + " of " + std::to_string(whole) + " texels in memory hold the last draw into the depth plane" + name);
        const auto stored = AgcDriver::Graphics::DepthPlaneStoreCounts().units - before;
        Require(stored == whole / unit, std::to_string(stored) + " units of a depth plane of " + std::to_string(whole / unit) + " were stored" + name);
        draw(value, false);
    }
    draw(0.25f, true);
    fetch(depth);
    fetch(stencil);
    AgcDriver::Graphics::NoteDepthMetadataFill(target.htile, HtileBytes, 0u);
    replaceStencil();
    draw(1.0f, false);
    fetch(depth);
    const auto cleared = Holding({depth, unit}, 1.0f);
    Require(cleared == unit, std::to_string(cleared) + " of " + std::to_string(unit) + " texels in memory hold the HTILE clear of a depth plane that was stored in part before it," + name);
    draw(0.25f, true);
    const auto before = AgcDriver::Graphics::DepthPlaneStoreCounts().units;
    AgcDriver::Graphics::RetireDepthSurfaces(AgcDriver::VulkanDeviceTestAccess::ContextOf(device).device, target.depth, whole * sizeof(float));
    Require(AgcDriver::Graphics::DepthPlaneStoreCounts().units == before, "a write that replaces the whole depth plane stored the draw before it");
}

}

int main(int argc, char** argv) {
    try {
        const bool queuedReads = argc == 2 && std::string(argv[1]) == "queued-reads";
        Require(argc == 1 || queuedReads, "usage: agc_driver_depth_plane_buffer_memory_tests [queued-reads]");
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto planeBytes = static_cast<std::size_t>(AgcDriver::Graphics::DepthSliceBytes({Width, Height}, 4u));
        Require(planeBytes <= Block, "the depth plane does not fit one block");
        auto* block = static_cast<float*>(AllocateWatched(Block));
        const std::span<float> plane(block, planeBytes / sizeof(float));
        const auto address = reinterpret_cast<std::uintptr_t>(block);
        const auto shaders = Compile(*device);
        const auto reader = Compile(*device, block);
        const Surface depth{address, 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX)};
        for (const auto& [drawnBefore, noted] : {std::pair{false, false}, std::pair{true, false}, std::pair{true, true}}) CheckClearWithoutDepthWrite(*device, shaders, depth, drawnBefore, noted);

        const auto drawBesideQueuedReads = [&] {
            for (const auto& entry : SliceXors) {
                for (const bool drawnBefore : {false, true}) ReadBetweenStoreAndDraw(*device, shaders, depth, entry.first, drawnBefore);
                for (const bool storesAgain : {false, true}) {
                    DrawBesideQueuedRead(*device, shaders, depth, entry.first, storesAgain);
                    if (!AgcDriver::GuestMemory::RewatchSupported()) continue;
                    for (int leaves = 0; leaves < 4; ++leaves) {
                        for (int returns = leaves + 1; returns < 5; ++returns) DrawBesideQueuedRead(*device, shaders, depth, entry.first, storesAgain, leaves, returns);
                    }
                }
            }
        };
        if (queuedReads) {
            drawBesideQueuedReads();
            std::puts("depth plane buffer memory tests passed");
            return 0;
        }

        Require(Draw(*device, shaders, depth, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}) == Covered, "the draw writing depth 0.5 did not cover the target");
        Draw(*device, reader, depth, {.depthTest = false});
        Require(Holding(plane, 0.5f) == static_cast<std::size_t>(Width) * Height, "a vertex fetch from the depth plane did not see the depth 0.5 a draw wrote into it");
        for (const auto place : {OldVertices::InDepth, OldVertices::InStencil, OldVertices::InRecipeDepth}) CheckVerticesLeftPlane(*device, depth, place);
        for (const auto writer : {StencilWriter::OtherLayout, StencilWriter::OtherFormat, StencilWriter::ColorTarget}) OverwriteStencilUnderDepth(*device, shaders, depth, writer);

        for (const auto& [slice, sliceXor] : SliceXors) {
            auto* layer = static_cast<float*>(AllocateWatched(Block));
            const std::span<float> layerBlock(layer, Block / sizeof(float));
            std::fill(layerBlock.begin(), layerBlock.end(), 0.25f);
            AgcDriver::GuestMemory::BumpCollectEpoch();
            const auto layerReader = Compile(*device, layer);
            const Surface arrayLayer{reinterpret_cast<std::uintptr_t>(layer), 0, 0, false, VK_FORMAT_D32_SFLOAT, slice, 0, depth.swizzle};
            const auto name = "slice " + std::to_string(slice) + " of a depth array";
            const auto misplaced = [&](float drawn, float kept) {
                std::size_t count = 0;
                for (std::size_t texel = 0; texel < layerBlock.size(); ++texel) {
                    const bool covered = block[texel ^ (sliceXor / sizeof(float))] == 0.5f;
                    count += layerBlock[texel] != (covered ? drawn : kept) ? 1u : 0u;
                }
                return count;
            };
            Require(Draw(*device, shaders, arrayLayer, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}) == Covered, "the draw into " + name + " did not cover the target");
            Draw(*device, layerReader, depth, {.depthTest = false});
            Require(misplaced(0.5f, 0.25f) == 0u, std::to_string(misplaced(0.5f, 0.25f)) + " texels of the depth drawn into " + name + " are not where the swizzle puts that slice");
            for (std::size_t texel = 0; texel < layerBlock.size(); ++texel) layerBlock[texel] = block[texel ^ (sliceXor / sizeof(float))] == 0.5f ? 0.75f : 0.0f;
            AgcDriver::GuestMemory::BumpCollectEpoch();
            Require(Draw(*device, shaders, arrayLayer, {}) == Covered, "a draw at depth 0.5 failed LESS against the 0.75 written where the swizzle puts " + name);
            const Surface plain{arrayLayer.depth, 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, depth.swizzle};
            Require(Draw(*device, shaders, arrayLayer, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}) == Covered, "the second draw into " + name + " did not cover the target");
            Require(Draw(*device, shaders, plain, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}) == Covered, "the draw into a plain target at the address of " + name + " did not cover the target");
            Draw(*device, layerReader, depth, {.depthTest = false});
            std::size_t lost = 0;
            for (std::size_t texel = 0; texel < layerBlock.size(); ++texel) lost += block[texel] == 0.5f && layerBlock[texel] != 0.5f ? 1u : 0u;
            Require(lost == 0u, std::to_string(lost) + " texels drawn into a plain target are not where its swizzle puts them after a draw into " + name + " at the same address");
            std::fill(layerBlock.begin(), layerBlock.end(), 0.75f);
            AgcDriver::GuestMemory::BumpCollectEpoch();
            Require(Draw(*device, shaders, arrayLayer, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}) == Covered, "the third draw into " + name + " did not cover the target");
            std::uint64_t untouched = 0;
            for (std::size_t texel = 0; texel < layerBlock.size(); ++texel) untouched += block[texel] == 0.5f && block[texel ^ (sliceXor / sizeof(float))] != 0.5f ? 1u : 0u;
            const auto passed = Draw(*device, shaders, plain, {});
            Require(passed == untouched, std::to_string(passed) + " samples of a plain target passed LESS after a draw into " + name + " at the same address, expected the " + std::to_string(untouched) + " whose memory that draw did not write");
            for (const bool sharesHtile : {false, true}) {
                DrawSharedPlane(*device, shaders, depth, slice, false, sharesHtile);
                DrawSharedPlane(*device, shaders, depth, slice, true, sharesHtile);
                DrawPatternedPlane(*device, shaders, depth, slice, sliceXor, sharesHtile);
            }
            TestClearedStencil(*device, shaders, depth, slice);
            for (const bool bound : {false, true}) {
                ClearAfterPlainStore(*device, shaders, depth, slice, bound);
            }
            for (const bool stencil : {false, true}) {
                for (const bool array : {false, true}) AccessSharedPlane(*device, depth, slice, stencil, array);
                for (const bool bound : {false, true}) DrawAfterPlainStore(*device, shaders, depth, slice, stencil, bound);
            }
        }

        for (const bool stencil : {false, true}) DrawBeforeRewatch(*device, shaders, depth, stencil);
        if (AgcDriver::GuestMemory::WriteWatched()) {
            for (const bool stencil : {false, true}) {
                for (const bool written : {false, true}) {
                    for (const auto left : {LeftBefore::Nothing, LeftBefore::NextBlock, LeftBefore::FirstPage, LeftBefore::FirstPageAfterDraw, LeftBefore::FirstPageAfterWrite}) {
                        if (left == LeftBefore::FirstPageAfterWrite && written) continue;
                        for (const bool imported : {false, true}) DrawAfterLeavingWatch(*device, shaders, depth, stencil, written, left, imported);
                    }
                }
            }
        }
        drawBesideQueuedReads();
        if (std::getenv("APS5_NO_HOST_IMPORT") != nullptr || HostImportStoresKeepWriteWatch(AgcDriver::VulkanDeviceTestAccess::ContextOf(*device))) DrawTwiceOverHeldStores(*device, shaders, depth);
        if (std::getenv("APS5_NO_HOST_IMPORT") != nullptr) DrawHalfOverHeldDraw(*device, shaders, depth);
        if (std::getenv("APS5_NO_HOST_IMPORT") != nullptr) StoreAfterHeldDraws(*device, shaders, depth);
        for (const std::size_t mappings : {1u, 2u}) DrawSmallerAroundHeldDraw(*device, shaders, depth, mappings);
        for (const std::uint32_t first : {256u, 255u}) {
            for (const std::uint32_t last : {256u, 255u}) DrawAfterHeldDraws(*device, shaders, depth, std::array{DrawnRows{256, first}, DrawnRows{256, 128}}, std::array{DrawnRows{256, last}});
        }
        DrawAfterHeldDraws(*device, shaders, depth, std::array{DrawnRows{256, 128}, DrawnRows{128, 128, 1}, DrawnRows{128, 128}}, std::array{DrawnRows{256, 128}});
        DrawAfterHeldDraws(*device, shaders, depth, std::array{DrawnRows{128, 128, 1}, DrawnRows{128, 100}, DrawnRows{256, 128}, DrawnRows{256, 256}}, std::array{DrawnRows{128, 128, 1}, DrawnRows{256, 256}});
        RepeatTestedSurface(*device, shaders, depth);
        for (const std::uint32_t block : {0u, 1u}) {
            const DrawnRows whole{256, 256};
            const DrawnRows tested{128, 128, block, false};
            DrawAfterHeldDraws(*device, shaders, depth, {}, std::array{whole, tested});
            DrawAfterHeldDraws(*device, shaders, depth, {}, std::array{tested, whole, tested, whole, tested});
            DrawAfterHeldDraws(*device, shaders, depth, {}, std::array{whole, tested, DrawnRows{128, 128, block}});
        }
        for (const std::uint32_t slice : {0u, 1u, 3u}) {
            if (slice != 0u && std::getenv("APS5_NO_HOST_IMPORT") == nullptr) continue;
            for (const bool stencil : {true, false}) {
                for (const bool sameSurface : {true, false}) StoreAroundHeldDraw(*device, shaders, depth, slice, stencil, sameSurface);
            }
        }
        for (const auto& order : RowOrders()) KeepRowsOfEveryImage(*device, order);
        UseHeldImageThroughOtherFormats(*device);
        LoadHeldImageWithFewerMips(*device);
        HeldImageServesOnlyWhatTheLookupServes(*device);
        ScanNamesNewestPendingImage(*device);
        if (std::getenv("APS5_NO_HOST_IMPORT") != nullptr) {
            for (const std::uint32_t slice : {0u, 1u}) {
                for (const std::uint32_t reads : {0u, 1u, 2u}) Require(StencilStoreBehindQueuedRead(*device, shaders, depth, slice, reads), "no CPU store came before read " + std::to_string(reads) + " of the stencil plane of slice " + std::to_string(slice));
            }
            for (const auto& stores : OverlappingStoreOrders) {
                for (const bool awaitsQueuedReads : {false, true}) StoreTwoImagesBehindQueuedRead(*device, stores, awaitsQueuedReads);
            }
            for (const auto& extents : StoresOverDraw) {
                for (const auto load : {LoadBehindDraw::None, LoadBehindDraw::Drawn, LoadBehindDraw::StoredAfterQueuedFlush}) StoreOverHeldDraw(*device, shaders, depth, extents, load);
            }
        }
        for (const auto& entry : SliceXors) ResizedDrawAfterPlainStore(*device, shaders, depth, entry.first);
        for (const auto& entry : SliceXors) {
            for (const bool stencil : {false, true}) {
                if (DrawDuringLoad(*device, shaders, depth, entry.first, stencil, stencil ? 1u : 2u)) continue;
                const auto missed = std::string("no CPU read during a draw's load of the ") + (stencil ? "stencil" : "depth") + " plane of slice " + std::to_string(entry.first);
                Require(std::getenv("APS5_NO_HOST_IMPORT") == nullptr, missed);
                std::puts((missed + ": a CPU store in between is not exercised").c_str());
            }
        }
        if (AgcDriver::GuestMemory::WriteWatched() && std::getenv("APS5_NO_HOST_IMPORT") != nullptr) {
            std::uint32_t pairs = 0;
            for (std::uint32_t reads = 1; reads <= 8u; ++reads) {
                for (std::uint32_t nextUnitReads = 1; nextUnitReads <= 8u; ++nextUnitReads) pairs += DrawDuringLoad(*device, shaders, depth, SliceXors.front().first, false, reads, nextUnitReads) ? 1u : 0u;
            }
            Require(pairs != 0u, "no two CPU stores came during the load of one draw");
        }

        if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(address, Block)) {
            std::puts("guest memory is not write-watched here: a buffer write into the depth plane is not exercised");
            std::puts("depth plane buffer memory tests passed");
            return 0;
        }
        std::fill(plane.begin(), plane.end(), 0.75f);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        Require(Draw(*device, shaders, depth, {}) == Covered, "a draw at depth 0.5 failed LESS against the 0.75 written into the depth plane's memory");
        Require(Draw(*device, shaders, depth, {.depthWrite = true}) == Covered, "a draw at depth 0.5 writing depth failed LESS against 0.75");
        Draw(*device, reader, depth, {.depthTest = false});
        Require(Holding(plane, 0.5f) == static_cast<std::size_t>(Width) * Height, "a vertex fetch from the depth plane did not see the depth 0.5 written after the plane was reloaded");

        auto* fresh = static_cast<float*>(AllocateWatched(Block));
        const std::span<float> freshPlane(fresh, planeBytes / sizeof(float));
        const auto freshReader = Compile(*device, fresh);
        const Surface unstored{reinterpret_cast<std::uintptr_t>(fresh), 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, depth.swizzle};
        Require(Draw(*device, shaders, unstored, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}) == Covered, "the draw writing depth 0.5 into a new plane did not cover the target");
        std::fill(freshPlane.begin(), freshPlane.end(), 0.75f);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        Draw(*device, freshReader, depth, {.depthTest = false});
        Require(Holding(freshPlane, 0.75f) == freshPlane.size(), "the depth 0.5 a draw wrote before a guest write into the plane was stored over that write");
        Require(Draw(*device, shaders, unstored, {}) == Covered, "a draw at depth 0.5 failed LESS against the 0.75 written over depth the surface had not stored");
        std::fill(freshPlane.begin(), freshPlane.end(), 0.25f);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        Require(Draw(*device, shaders, unstored, {}) == 0u, "a draw at depth 0.5 passed LESS against the 0.25 written into the plane before it");
        Require(Draw(*device, shaders, unstored, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}) == Covered, "the draw writing depth 0.5 over the reloaded plane did not cover the target");
        Draw(*device, freshReader, depth, {.depthTest = false});
        Require(Holding(freshPlane, 0.5f) == static_cast<std::size_t>(Width) * Height, "the depth 0.5 a draw wrote after a guest write into the plane did not reach memory");

        Htile.fill(0xffffffffu);
        auto* cleared = static_cast<float*>(AllocateWatched(Block));
        const std::span<float> clearedPlane(cleared, planeBytes / sizeof(float));
        const auto clearedReader = Compile(*device, cleared);
        const Surface compressed{reinterpret_cast<std::uintptr_t>(cleared), 0, reinterpret_cast<std::uintptr_t>(Htile.data()), false, VK_FORMAT_D32_SFLOAT, 0, 0, depth.swizzle};
        Require(Draw(*device, shaders, compressed, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}) == Covered, "the draw writing depth 0.5 into a plane with HTILE did not cover the target");
        Draw(*device, clearedReader, depth, {.depthTest = false});
        Require(Holding(clearedPlane, 0.5f) == static_cast<std::size_t>(Width) * Height, "a vertex fetch from a plane with HTILE did not see the depth 0.5 a draw wrote into it");
        std::fill(clearedPlane.begin(), clearedPlane.end(), 0.25f);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        AgcDriver::Graphics::NoteDepthMetadataFill(compressed.htile, HtileBytes, 0u);
        Require(Draw(*device, shaders, compressed, {}) == Covered, "a guest write into the depth plane won over a later HTILE fast clear of it");

        auto* viewed = static_cast<float*>(AllocateWatched(Block));
        const std::span<float> viewedBlock(viewed, Block / sizeof(float));
        std::fill(viewedBlock.begin(), viewedBlock.end(), 0.25f);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        ViewedHtile.fill(0xffffffffu);
        const Surface sampled{reinterpret_cast<std::uintptr_t>(viewed), 0, reinterpret_cast<std::uintptr_t>(ViewedHtile.data()), false, VK_FORMAT_D32_SFLOAT, 0, 0, depth.swizzle};
        const auto viewedReader = Compile(*device, viewed);
        constexpr std::size_t ViewOffset = 0x100;
        const auto view = sampled.depth + ViewOffset;
        const auto matchesMemory = [&](const std::array<std::uint32_t, LoadThreads>& row) {
            Draw(*device, viewedReader, depth, {.depthTest = false});
            return std::memcmp(row.data(), reinterpret_cast<const std::byte*>(viewed) + ViewOffset, sizeof(row)) == 0;
        };
        Require(Draw(*device, shaders, sampled, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}) == Covered, "the draw writing depth 0.5 into a viewed plane did not cover the target");
        Require(matchesMemory(LoadRow(*device, view, Width, Height / 2u, 0u)), "a linear texture at an offset into a depth plane did not read the depth drawn into it");
        AgcDriver::Graphics::NoteDepthMetadataFill(sampled.htile, HtileBytes, 0u);
        Draw(*device, shaders, sampled, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_NEVER});
        Require(matchesMemory(LoadRow(*device, view, Width, Height / 2u, 0u)), "a cached linear texture at an offset into a depth plane did not read the depth cleared after it was cached");
        Require(Draw(*device, shaders, sampled, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}) == Covered, "the draw writing depth 0.5 over the cleared viewed plane did not cover the target");
        Require(matchesMemory(LoadRow(*device, view, Width, Height / 2u, 0u)), "a linear texture at an offset into a depth plane, viewed through its cached storage image, did not read the depth drawn after the image was made");

        auto* blended = static_cast<float*>(AllocateWatched(Block));
        const std::span<float> blendedBlock(blended, Block / sizeof(float));
        std::fill(blendedBlock.begin(), blendedBlock.end(), 0.25f);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        const Surface underBlend{reinterpret_cast<std::uintptr_t>(blended), 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, depth.swizzle};
        Require(Draw(*device, shaders, underBlend, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}) == Covered, "the draw writing depth 0.5 under a later blended color target did not cover the target");
        DrawBlendKeepingMemory(*device, shaders, underBlend.depth);
        Draw(*device, Compile(*device, blended), depth, {.depthTest = false});
        Require(Holding(blendedBlock, 0.5f) == static_cast<std::size_t>(Width) * Height, "a color target blending over a depth plane did not load the depth drawn into the plane");
        Htile.fill(0xffffffffu);
        auto* reused = static_cast<float*>(AllocateWatched(Block));
        const std::span<float> reusedPlane(reused, planeBytes / sizeof(float));
        const auto reusedReader = Compile(*device, reused);
        const Surface recleared{reinterpret_cast<std::uintptr_t>(reused), 0, reinterpret_cast<std::uintptr_t>(Htile.data()), false, VK_FORMAT_D32_SFLOAT, 0, 0, depth.swizzle};
        Require(Draw(*device, shaders, recleared, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}) == Covered, "the draw writing depth 0.5 into a plane that is cleared each frame did not cover the target");
        Draw(*device, reusedReader, depth, {.depthTest = false});
        Require(Holding(reusedPlane, 0.5f) == static_cast<std::size_t>(Width) * Height, "a vertex fetch did not see the depth 0.5 drawn into a plane that is cleared each frame");
        std::fill(reusedPlane.begin(), reusedPlane.end(), 0.25f);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        for (int frame = 0; frame < 2; ++frame) {
            const float value = 0.75f - 0.125f * static_cast<float>(frame);
            AgcDriver::Graphics::NoteDepthMetadataFill(recleared.htile, HtileBytes, 0u);
            Require(Draw(*device, shaders, recleared, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = value, .maxDepth = value}) == Covered, "the draw after the HTILE clear did not cover the target");
            Draw(*device, reusedReader, depth, {.depthTest = false});
            Require(Holding(reusedPlane, value) == static_cast<std::size_t>(Width) * Height, "after a guest write into a stored depth plane, the depth drawn behind an HTILE clear did not reach memory (frame " + std::to_string(frame) + ")");
        }
        std::puts("depth plane buffer memory tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
