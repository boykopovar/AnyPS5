#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureSwizzleEquations.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "DepthFastClearHarness.hpp"
#include "VulkanTestDevice.hpp"
#ifdef APS5_AGC_ALLOCATION_COUNT
#include "../AllocationCounter.hpp"
#endif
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
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using DepthFastClearHarness::Covered;
using DepthFastClearHarness::Height;
using DepthFastClearHarness::HtileBytes;
using DepthFastClearHarness::Require;
using DepthFastClearHarness::Width;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Format8Uint = 5;
constexpr std::uint32_t Format16Unorm = 7;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t TileDepth64KB = 0x18;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Type2DArray = 13;
constexpr std::size_t PlaneBytes = 65536;
constexpr std::size_t BlockBytes = 161 * PlaneBytes;
constexpr std::uint32_t RowPasses = 15;

alignas(256) constexpr std::array<std::uint32_t, 9> StoreRowCode{
    0x7e280d00, 0x102828ff, 0x3cf80000, 0x7e3c0300, 0x7e3e0280, 0xf0201108, 0x0001141e, 0xbf810000, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 11> StoreRowInSecondGroupCode{
    0x7e280d00, 0x102828ff, 0x3cf80000, 0x7e3c0300, 0x7e3e0280, 0xbf068110, 0xbf840002, 0xf0201108, 0x0001141e, 0xbf810000, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 7> StoreStencilRowCode{
    0x7e280281, 0x7e3c0300, 0x7e3e0280, 0xf0201108, 0x0001141e, 0xbf810000, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 10> StoreRowLayerCode{
    0x7e280d00, 0x102828ff, 0x3cf80000, 0x7e3c0300, 0x7e3e0280, 0x7e400280, 0xf0201128, 0x0001141e, 0xbf810000, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 10> StoreSteeperRowLayerCode{
    0x7e280d00, 0x102828ff, 0x3d800000, 0x7e3c0300, 0x7e3e0280, 0x7e400280, 0xf0201128, 0x0001141e, 0xbf810000, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 10> StoreRowSecondLayerCode{
    0x7e280d00, 0x102828ff, 0x3cf80000, 0x7e3c0300, 0x7e3e0280, 0x7e400281, 0xf0201128, 0x0001141e, 0xbf810000, 0xbf810000,
};

class GuestBlock {
public:
    explicit GuestBlock(std::size_t bytes = BlockBytes, bool touched = true) : bytes(bytes) {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, 65536));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
        constexpr std::uintptr_t alignment = 65536;
        void* mapped = mmap(nullptr, bytes + alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + alignment - 1) & ~(alignment - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + bytes != begin + bytes + alignment) munmap(reinterpret_cast<void*>(aligned + bytes), begin + alignment - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
        }
#endif
        Require(block != nullptr, "depth surface from storage: cannot allocate the guest block");
        if (touched) std::memset(block, 0, bytes);
        GuestAllocations::Mutation().Add(block, bytes, true, true, true);
        AgcDriver::GuestMemory::CollectWritesUncached(reinterpret_cast<std::uintptr_t>(block), bytes);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, bytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, bytes);
#else
        munmap(block, bytes);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, bytes);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* Plane(std::size_t index) { return block + index * PlaneBytes; }

private:
    std::size_t bytes;
    std::uint8_t* block = nullptr;
};

std::uint64_t Address(const std::uint8_t* plane) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(plane));
}

std::array<std::uint32_t, 8> StorageView(std::uint64_t address, std::uint32_t format, std::uint32_t layers, std::uint32_t baseLevel = 0, std::uint32_t lastLevel = 0) {
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((Width - 1u) & 3u) << 30u),
        ((Width - 1u) >> 2u) | ((Height - 1u) << 14u),
        0xfacu | (baseLevel << 12u) | (lastLevel << 16u) | (TileDepth64KB << 20u) | ((layers > 1u ? Type2DArray : Type2D) << 28u),
        layers - 1u, lastLevel << 4u, 0u, 0u,
    };
}

void Fill(std::uint8_t* plane, VkFormat format) {
    if (format == VK_FORMAT_D16_UNORM) {
        const std::uint16_t quarter = 0x4000u;
        for (std::size_t offset = 0; offset < PlaneBytes; offset += sizeof(quarter)) std::memcpy(plane + offset, &quarter, sizeof(quarter));
        return;
    }
    const float quarter = 0.25f;
    for (std::size_t offset = 0; offset < PlaneBytes; offset += sizeof(quarter)) std::memcpy(plane + offset, &quarter, sizeof(quarter));
}

ShaderRecompiler::RecompileResult CompileStore(AgcDriver::VulkanDevice& device, const std::array<std::uint32_t, 8>& view, std::span<const std::uint32_t> code, bool groupId = false) {
    std::vector<std::uint32_t> userData(16, 0u);
    std::copy(view.begin(), view.end(), userData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {groupId, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void RunStore(AgcDriver::VulkanDevice& device, const ShaderRecompiler::RecompileResult& program, std::span<const std::uint32_t> code, std::uint32_t groups = 1u) {
    device.Dispatch(program, groups, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void Store(AgcDriver::VulkanDevice& device, const std::array<std::uint32_t, 8>& view, std::span<const std::uint32_t> code, std::uint32_t groups = 1u, bool groupId = false) {
    RunStore(device, CompileStore(device, view, code, groupId), code, groups);
}

void StoreRow(AgcDriver::VulkanDevice& device, std::uint8_t* plane, VkFormat format, std::uint32_t layers, std::uint32_t level = 0) {
    const std::span<const std::uint32_t> code = layers > 1u ? std::span<const std::uint32_t>(StoreRowLayerCode) : std::span<const std::uint32_t>(StoreRowCode);
    Store(device, StorageView(Address(plane), format == VK_FORMAT_D16_UNORM ? Format16Unorm : Format32Float, layers, level, level), code);
}

void StoreIndependent(AgcDriver::VulkanDevice& device, std::uint8_t* plane, float depth) {
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    auto* const previous = AgcDriver::Graphics::Recorder::Active();
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::Recorder recorder(context);
        recorder.Activate();
        const auto storage = AgcDriver::Graphics::StorageTexture::Create(context, *context.detiler, AgcDriver::Graphics::DecodeTextureResource(StorageView(Address(plane), Format32Float, 1)), 0);
        const auto bits = std::bit_cast<std::uint32_t>(depth);
        const std::array<std::uint32_t, 4> pattern{bits, bits, bits, bits};
        const char* refusal = nullptr;
        Require(storage->FillClear(pattern, AgcDriver::Graphics::StorageTexture::WholeImage, refusal), refusal != nullptr ? refusal : "the fill of an R32F storage image over a depth plane was refused");
        Require(AgcDriver::Graphics::DepthSurfaceStoreBack(context, *storage, true), "the whole-plane storage fill was not stored back");
        recorder.Submit();
    }
    if (previous != nullptr) previous->Activate();
    device.WaitIdle();
}

void StoreStencilRow(AgcDriver::VulkanDevice& device, std::uint8_t* stencil) {
    Store(device, StorageView(Address(stencil), Format8Uint, 1), StoreStencilRowCode);
}

DepthFastClearHarness::Surface Plane(std::uint8_t* plane, VkFormat format, std::uint64_t htile = 0, std::uint32_t swizzle = 0) {
    return {Address(plane), 0, htile, false, format, 0, 0, swizzle};
}

std::uint32_t ZSwizzle() {
    return AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX);
}

std::vector<std::string> failures;
std::vector<std::string> skipped;

void RequireCount(std::uint32_t covered, std::uint32_t expected, const std::string& what) {
    if (covered != expected) failures.push_back(what + ": " + std::to_string(covered) + " pixels passed, expected " + std::to_string(expected));
}

void NewSurfaceCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane, VkFormat format, bool flushed, const std::string& what, std::uint32_t layers = 1, std::uint32_t swizzle = 0) {
    for (std::uint32_t layer = 0; layer < layers; ++layer) Fill(plane + layer * PlaneBytes, format);
    StoreRow(device, plane, format, layers);
    if (layers > 1u) {
        Require(AgcDriver::Graphics::StorageTexture::FindPending(Address(plane), PlaneBytes) != nullptr && AgcDriver::Graphics::StorageTexture::FindLive(Address(plane), PlaneBytes) == nullptr, what + ": the stored row is not pending in a storage image larger than the plane, or a cached image of the plane's size holds it");
    } else if (flushed) {
        AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
        device.WaitIdle();
        Require(AgcDriver::Graphics::StorageTexture::FindPending(Address(plane), PlaneBytes) == nullptr && AgcDriver::Graphics::StorageTexture::FindLive(Address(plane), PlaneBytes) != nullptr, what + ": the stored row is not held by a flushed, live storage image");
    } else {
        Require(AgcDriver::Graphics::StorageTexture::FindPending(Address(plane), PlaneBytes) != nullptr, what + ": the stored row is not pending in a storage image");
    }
    const auto seeds = AgcDriver::Graphics::DepthSurfaceSeedCount();
    RequireCount(DepthFastClearHarness::Draw(device, shaders, Plane(plane, format, 0, swizzle), {}), RowPasses, what);
    RequireCount(static_cast<std::uint32_t>(AgcDriver::Graphics::DepthSurfaceSeedCount() - seeds), 0, what + ", surfaces seeded from guest memory");
}

constexpr VkExtent2D PatternExtent{192, 136};
constexpr std::uint32_t PatternTexels = PatternExtent.width * PatternExtent.height;
alignas(256) std::array<std::byte, PatternTexels * 4> PatternPixels{};

std::uint64_t EquationOffset(const AgcDriver::Graphics::TextureSwizzleEquation& equation, std::uint32_t x, std::uint32_t y) {
    std::uint64_t offset = 0;
    for (std::uint32_t bit = 0; bit < 16; ++bit) {
        const auto mask = equation.bits[bit];
        const auto selected = (x & (mask & 0xfffu)) ^ ((y << 12) & (mask & 0xfff000u));
        offset |= static_cast<std::uint64_t>(std::popcount(selected) & 1u) << bit;
    }
    return offset;
}

auto DescribePlane(VkExtent2D extent) {
    AgcDriver::Graphics::GuestTextureResource resource{};
    resource.width = extent.width;
    resource.height = extent.height;
    resource.mipCount = 1;
    resource.allocatedMipCount = 1;
    resource.tileMode = AgcDriver::Graphics::TextureTileMode::kZ64KBX;
    resource.dimension = AgcDriver::Graphics::TextureDimension::k2D;
    resource.format = Format32Float;
    return AgcDriver::Graphics::DescribeSurface(resource);
}

std::uint64_t TiledOffset(const decltype(DescribePlane({}))& geometry, std::uint32_t x, std::uint32_t y, std::uint32_t pipeBankXor) {
    static const auto layout = AgcDriver::Graphics::ThinBlockLayout(AgcDriver::Graphics::TextureTileMode::kZ64KBX, 4u);
    static const auto* equation = AgcDriver::Graphics::FindTextureSwizzleEquation(ZSwizzle(), 4u);
    Require(equation != nullptr && geometry.guestBytes <= 4u * PlaneBytes, "the SW_64KB_Z_X equation is missing or the plane does not fit four slots");
    const auto& mip = geometry.mips.front();
    return mip.tiledOffset + (static_cast<std::uint64_t>(y / layout[2]) * mip.blocksPerRow + x / layout[1]) * layout[0] + (EquationOffset(*equation, x, y) ^ pipeBankXor);
}

std::uint64_t TexelOffset(std::uint32_t x, std::uint32_t y, std::uint32_t pipeBankXor = 0) {
    static const auto geometry = DescribePlane(PatternExtent);
    return TiledOffset(geometry, x, y, pipeBankXor);
}

float PatternDepth(std::uint32_t x, std::uint32_t y, bool inverted) {
    const bool distant = (((x >> 3u) ^ (y >> 2u) ^ (x >> 6u) ^ ((y * 5u) >> 5u)) & 1u) != 0u;
    return distant != inverted ? 0.75f : 0.25f;
}

void WritePattern(std::uint8_t* plane, bool inverted, std::uint32_t pipeBankXor = 0) {
    for (std::uint32_t y = 0; y < PatternExtent.height; ++y) {
        for (std::uint32_t x = 0; x < PatternExtent.width; ++x) {
            const float depth = PatternDepth(x, y, inverted);
            std::memcpy(plane + TexelOffset(x, y, pipeBankXor), &depth, sizeof(depth));
        }
    }
}

void FillDepth(std::uint8_t* texel, float depth) {
    std::memcpy(texel, &depth, sizeof(depth));
}

void FillPlane(std::uint8_t* plane, float depth) {
    for (std::size_t offset = 0; offset < PlaneBytes; offset += sizeof(depth)) std::memcpy(plane + offset, &depth, sizeof(depth));
}

void RequirePattern(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane, bool inverted, const std::string& what, std::uint32_t pipeBankXor = 0) {
    auto surface = Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle());
    surface.pipeBankXor = pipeBankXor;
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, surface, {}, PatternExtent, PatternPixels));
    std::uint32_t wrong = 0;
    for (std::uint32_t y = 0; y < PatternExtent.height; ++y) {
        for (std::uint32_t x = 0; x < PatternExtent.width; ++x) {
            const bool passed = std::to_integer<std::uint8_t>(PatternPixels[(static_cast<std::size_t>(y) * PatternExtent.width + x) * 4u]) == 255u;
            if (passed != (PatternDepth(x, y, inverted) > 0.5f)) ++wrong;
        }
    }
    if (wrong != 0) failures.push_back(what + ": " + std::to_string(wrong) + " of " + std::to_string(PatternTexels) + " pixels disagree with the plane's depth pattern");
}

std::uint32_t SeedsSince(std::uint64_t seeds) {
    return static_cast<std::uint32_t>(AgcDriver::Graphics::DepthSurfaceSeedCount() - seeds);
}

void GuestPlanePatternCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane) {
    const auto base = Address(plane);
    const auto bytes = static_cast<std::size_t>(4u * PlaneBytes);
    const bool watched = AgcDriver::GuestMemory::WriteWatched() && AgcDriver::GuestMemory::Watched(base, bytes);
    WritePattern(plane, false);
    const auto seeds = AgcDriver::Graphics::DepthSurfaceSeedCount();
    RequirePattern(device, shaders, plane, false, "a new 192x136 D32 depth surface over a plane only the CPU wrote, tested LESS at 0.5");
    RequireCount(SeedsSince(seeds), 1, "a new 192x136 D32 depth surface over a plane only the CPU wrote, surfaces seeded from guest memory");
    if (!watched) skipped.push_back("CPU writes after a guest plane seed: the plane is not write-watched here");
    if (watched && !AgcDriver::GuestMemory::Watched(base, bytes)) failures.push_back("seeding a depth surface from its guest plane took the plane out of write tracking");
    if (watched) {
        WritePattern(plane, true);
        RequirePattern(device, shaders, plane, true, "the seeded depth surface after the CPU inverted its plane");
        WritePattern(plane, false);
        RequirePattern(device, shaders, plane, false, "the seeded depth surface after the CPU restored its plane");
    }
    RequireCount(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle()), {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}, PatternExtent, PatternPixels), PatternTexels, "the seeded depth surface writing depth 0.5");
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(base, bytes));
    device.WaitIdle();
    std::uint32_t unstored = 0;
    for (std::uint32_t y = 0; y < PatternExtent.height; ++y) {
        for (std::uint32_t x = 0; x < PatternExtent.width; ++x) {
            float depth = 0.0f;
            std::memcpy(&depth, plane + TexelOffset(x, y), sizeof(depth));
            if (depth != 0.5f) ++unstored;
        }
    }
    if (unstored != 0) failures.push_back("the seeded depth surface's write of 0.5, flushed to its plane: " + std::to_string(unstored) + " texels do not hold it");
    if (watched) {
        WritePattern(plane, true);
        RequirePattern(device, shaders, plane, true, "the seeded depth surface after the CPU wrote over the depth the GPU flushed to its plane");
    }
    RequireCount(SeedsSince(seeds), 1, "a seeded depth surface bound again, surfaces seeded from guest memory");
}

std::uint8_t* racedPlane = nullptr;

void WriteWhileSeeding(AgcDriver::Graphics::DepthPublicationStage stage) {
    if (stage == AgcDriver::Graphics::DepthPublicationStage::GuestPlaneSeeded && racedPlane != nullptr) FillPlane(racedPlane, 0.75f);
}

void SeedRaceCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane) {
    if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(Address(plane), PlaneBytes)) {
        skipped.push_back("a CPU write during a guest plane seed: the plane is not write-watched here");
        return;
    }
    FillPlane(plane, 0.25f);
    racedPlane = plane;
    AgcDriver::Graphics::SetDepthPublicationHookForTest(WriteWhileSeeding);
    const auto seeds = AgcDriver::Graphics::DepthSurfaceSeedCount();
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle()), {}));
    AgcDriver::Graphics::SetDepthPublicationHookForTest(nullptr);
    racedPlane = nullptr;
    RequireCount(SeedsSince(seeds), 1, "a depth surface whose plane the CPU wrote while it was seeded, surfaces seeded from guest memory");
    RequireCount(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle()), {}), Covered, "a depth surface seeded from 0.25 while the CPU wrote 0.75 over its plane, bound again and tested LESS at 0.5");
}

std::uint8_t* collectedPlane = nullptr;

void CollectWhileStamping(AgcDriver::Graphics::DepthPublicationStage stage) {
    if (stage != AgcDriver::Graphics::DepthPublicationStage::UnitsCollected || collectedPlane == nullptr) return;
    FillPlane(collectedPlane, 0.75f);
    static_cast<void>(AgcDriver::GuestMemory::CollectWritesUncached(Address(collectedPlane), PlaneBytes));
    collectedPlane = nullptr;
}

void PartialWatchCollectCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane) {
    const auto base = Address(plane);
    if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(base, 4u * PlaneBytes)) {
        skipped.push_back("a write collected during a partial-watch page scan: the plane is not write-watched here");
        return;
    }
    for (std::uint32_t block = 0; block < 4u; ++block) FillPlane(plane + block * PlaneBytes, 0.25f);
    AgcDriver::GuestMemory::Unwatch(base + 3u * PlaneBytes, PlaneBytes);
    Require(!AgcDriver::GuestMemory::Watched(base, 4u * PlaneBytes) && AgcDriver::GuestMemory::Watched(base, PlaneBytes), "partial watch collect: the plane's last block is still watched or its first is not");
    const auto surface = Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle());
    RequireCount(DepthFastClearHarness::Draw(device, shaders, surface, {}, PatternExtent, PatternPixels), 0, "a new 192x136 D32 depth surface over a 0.25 plane whose last block is unwatched, tested LESS at 0.5");
    collectedPlane = plane;
    AgcDriver::Graphics::SetDepthPublicationHookForTest(CollectWhileStamping);
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, surface, {}, PatternExtent, PatternPixels));
    AgcDriver::Graphics::SetDepthPublicationHookForTest(nullptr);
    Require(collectedPlane == nullptr, "partial watch collect: the bind did not scan the plane page by page");
    std::uint32_t firstBlock = 0;
    for (std::uint32_t y = 0; y < PatternExtent.height; ++y) {
        for (std::uint32_t x = 0; x < PatternExtent.width; ++x) firstBlock += TexelOffset(x, y) < PlaneBytes ? 1u : 0u;
    }
    RequireCount(DepthFastClearHarness::Draw(device, shaders, surface, {}, PatternExtent, PatternPixels), firstBlock, "a depth surface over a partially watched plane whose first block another collect took 0.75 from while a bind scanned it page by page, bound again and tested LESS at 0.5");
}

void IncompatibleStorageCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane) {
    StoreStencilRow(device, plane);
    AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
    device.WaitIdle();
    Require(AgcDriver::Graphics::StorageTexture::FindLive(Address(plane), PlaneBytes) != nullptr, "the R8 row over the depth plane is not held by a live storage image of the plane's size");
    FillPlane(plane, 0.25f);
    const auto seeds = AgcDriver::Graphics::DepthSurfaceSeedCount();
    RequireCount(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle()), {}), 0, "a new D32 depth surface under a live R8 storage image of its plane, after the CPU wrote 0.25 there, tested LESS at 0.5");
    RequireCount(SeedsSince(seeds), 1, "a new D32 depth surface under a live R8 storage image of its plane, surfaces seeded from guest memory");
}

std::optional<AgcDriver::Graphics::DepthPublicationStage> faultStage;

void FaultWhileSeeding(AgcDriver::Graphics::DepthPublicationStage stage) {
    if (!faultStage || stage != *faultStage) return;
    faultStage.reset();
    throw std::runtime_error("injected seed fault");
}

void SeedFaultCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane, AgcDriver::Graphics::DepthPublicationStage stage, const std::string& what) {
    WritePattern(plane, false);
    faultStage = stage;
    AgcDriver::Graphics::SetDepthPublicationHookForTest(FaultWhileSeeding);
    bool threw = false;
    try {
        static_cast<void>(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle()), {}, PatternExtent, PatternPixels));
    } catch (const std::runtime_error& error) {
        threw = std::string(error.what()).find("injected seed fault") != std::string::npos;
    }
    AgcDriver::Graphics::SetDepthPublicationHookForTest(nullptr);
    faultStage.reset();
    if (!threw) failures.push_back(what + ": the injected fault did not leave the bind");
    device.WaitIdle();
    const auto seeds = AgcDriver::Graphics::DepthSurfaceSeedCount();
    RequirePattern(device, shaders, plane, false, what + ", bound again and tested LESS at 0.5");
    RequireCount(SeedsSince(seeds), 1, what + ", bound again, surfaces seeded from guest memory");
}

#ifdef APS5_AGC_ALLOCATION_COUNT
void FailAllocationsWhileSeeding(AgcDriver::Graphics::DepthPublicationStage stage) {
    if (stage == AgcDriver::Graphics::DepthPublicationStage::SeedBaselineTaken) FailEveryAllocationAfter_nid_no_patch(0);
}

#endif

void AllocationFailureCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane) {
#ifdef APS5_AGC_ALLOCATION_COUNT
    const std::string what = "a depth surface seed whose allocations failed from its baseline on, through its cleanup";
    WritePattern(plane, false);
    AgcDriver::Graphics::SetDepthPublicationHookForTest(FailAllocationsWhileSeeding);
    bool threw = false;
    try {
        static_cast<void>(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle()), {}, PatternExtent, PatternPixels));
    } catch (const std::bad_alloc&) {
        threw = true;
    }
    StopAllocationFailures_nid_no_patch();
    AgcDriver::Graphics::SetDepthPublicationHookForTest(nullptr);
    if (!threw) failures.push_back(what + ": the failed allocation did not leave the bind");
    device.WaitIdle();
    const auto seeds = AgcDriver::Graphics::DepthSurfaceSeedCount();
    RequirePattern(device, shaders, plane, false, what + ", bound again and tested LESS at 0.5");
    RequireCount(SeedsSince(seeds), 1, what + ", bound again, surfaces seeded from guest memory");
#else
    static_cast<void>(device);
    static_cast<void>(shaders);
    static_cast<void>(plane);
    skipped.push_back("allocation failure during a depth surface seed: the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds");
#endif
}

void MultisampleAbortCase(AgcDriver::VulkanDevice& device, std::uint8_t* plane) {
    const std::string what = "a new 4-sample D32 depth surface over uneven samples, imported by a draw over a single-sample D32 owner of its plane, whose bind failed at its n-th allocation and every one after it, counted after a first bind, then bound again";
#ifdef APS5_AGC_ALLOCATION_COUNT
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    if (!context.sampleRateShading || !context.storageImageMultisample || !context.storageImageWriteWithoutFormat) {
        skipped.push_back(what + ": the device cannot import depth samples by a draw");
        return;
    }
    constexpr VkExtent2D extent{64, 32};
    AgcDriver::Graphics::DepthTarget target{Address(plane), 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0, 0, false, 4};
    target.depthSwizzle = ZSwizzle();
    auto previous = target;
    previous.samples = 1;
    const auto bytes = static_cast<std::size_t>(AgcDriver::Graphics::MultisampledDepthBytes_nid_no_patch(extent, 4u, 4u));
    Require(bytes <= PlaneBytes, "the 4-sample D32 depth plane does not fit one plane");
    if (!AgcDriver::GuestMemory::Watched(target.address, bytes)) {
        skipped.push_back(what + ": the plane is not write-watched here, so its samples are not imported");
        return;
    }
    std::vector<std::uint8_t> samples(bytes);
    for (std::size_t offset = 0; offset < bytes; offset += sizeof(float)) {
        const float depth = 0.25f + static_cast<float>(offset / sizeof(float) % 4u) / 8.0f;
        std::memcpy(samples.data() + offset, &depth, sizeof(depth));
    }
    std::memcpy(plane, samples.data(), bytes);
    std::size_t allocations = 0;
    const auto bind = [&](const AgcDriver::Graphics::DepthTarget& bound, std::optional<std::size_t> failAfter, bool count) {
        bool viewed = false;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            auto* recorder = AgcDriver::Graphics::Recorder::Active();
            if (recorder == nullptr || recorder->Device() != context.device) return std::optional<bool>{};
            if (failAfter) FailEveryAllocationAfter_nid_no_patch(*failAfter);
            else if (count) BeginAllocationCount_nid_no_patch();
            try {
                viewed = AgcDriver::Graphics::DepthSurfaceView(context, bound) != VK_NULL_HANDLE;
            } catch (const std::exception&) {
            }
            if (failAfter) StopAllocationFailures_nid_no_patch();
            else if (count) allocations = EndAllocationCount_nid_no_patch();
            recorder->Submit();
        }
        device.WaitIdle();
        return std::optional<bool>{viewed};
    };
    const auto bindPrevious = [&] {
        device.WaitIdle();
        AgcDriver::Graphics::ClearDepthSurfaces(context.device);
        return bind(previous, std::nullopt, false);
    };
    const auto requireSamples = [&](const std::string& at) {
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            AgcDriver::Graphics::NoteDepthSurfaceWrite(context, target);
        }
        AgcDriver::Graphics::RequireNoResidentDepthRead_nid_no_patch(target.address, bytes);
        device.WaitIdle();
        if (std::memcmp(plane, samples.data(), bytes) != 0) failures.push_back(at + ": the 4-sample surface did not hold the guest plane's samples");
    };
    const auto requireBound = [&](const std::string& at) {
        if (AgcDriver::Graphics::DepthSurfaceImageForTest(context.device, target) == VK_NULL_HANDLE) failures.push_back(at + ": the 4-sample surface is not the plane's owner");
        if (AgcDriver::Graphics::DepthSurfaceImageForTest(context.device, previous) != VK_NULL_HANDLE) failures.push_back(at + ": the single-sample owner of the plane survived the 4-sample bind");
        requireSamples(at);
    };
    const auto requireAborted = [&](const std::string& at) {
        if (AgcDriver::Graphics::DepthSurfaceImageForTest(context.device, target) != VK_NULL_HANDLE) failures.push_back(at + ": the failed bind left its candidate as the plane's owner");
        if (AgcDriver::Graphics::ResidentDepthGuardOverlaps_nid_no_patch(target.address, bytes)) failures.push_back(at + ": the failed bind left a guard over the plane");
        if (AgcDriver::Graphics::DepthSurfaceImageForTest(context.device, previous) == VK_NULL_HANDLE) failures.push_back(at + ": the failed bind retired the single-sample owner of the plane");
        const auto owners = AgcDriver::Graphics::ResidentDepthOwnersOver(target.address, bytes, false);
        if (owners != 1u) failures.push_back(at + ": the failed bind left " + std::to_string(owners) + " owners over the plane, not the single-sample one");
    };
    const auto clean = bindPrevious();
    if (!clean) {
        skipped.push_back(what + ": no active recorder holds the import draw");
        return;
    }
    if (!*clean || AgcDriver::Graphics::DepthSurfaceImageForTest(context.device, previous) == VK_NULL_HANDLE) failures.push_back(what + ": the single-sample owner of the plane was not bound");
    if (*bind(target, std::nullopt, true)) requireBound(what + ", with no allocation failing");
    else failures.push_back(what + ": the bind failed with no allocation failure");
    const auto counted = allocations;
    std::size_t aborted = 0;
    std::size_t published = 0;
    for (std::size_t failAfter = 0; failAfter < counted; ++failAfter) {
        const auto at = what + ", failing from allocation " + std::to_string(failAfter);
        if (!*bindPrevious()) {
            failures.push_back(at + ": the single-sample owner of the plane was not bound");
            continue;
        }
        if (*bind(target, failAfter, false)) {
            requireBound(at);
            continue;
        }
        if (AgcDriver::Graphics::DepthSurfaceImageForTest(context.device, target) != VK_NULL_HANDLE) {
            ++published;
            requireSamples(at + ", failed after publishing the 4-sample surface");
            continue;
        }
        ++aborted;
        requireAborted(at);
        if (*bind(target, std::nullopt, false)) requireBound(at + ", bound again");
        else failures.push_back(at + ": the bind again failed");
    }
    device.WaitIdle();
    AgcDriver::Graphics::ClearDepthSurfaces(context.device);
    if (aborted == 0u) failures.push_back(what + ": no failed allocation left the bind");
    std::printf("%s: %zu of %zu allocations aborted the bind when they failed, %zu failed after publishing it\n", what.c_str(), aborted, counted, published);
#else
    static_cast<void>(device);
    static_cast<void>(plane);
    skipped.push_back(what + ": the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds");
#endif
}

void SeedUnderMultisampleColorCase(AgcDriver::VulkanDevice& device, std::uint8_t* plane) {
    const std::string what = "a new mirrored D32 depth surface bound over the memory of a live 4-sample RGBA8 color target";
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    if ((context.limits.framebufferColorSampleCounts & VK_SAMPLE_COUNT_4_BIT) == 0) {
        skipped.push_back(what + ": the device has no 4-sample color targets");
        return;
    }
    AgcDriver::Graphics::ColorTarget color{};
    color.address = Address(plane);
    color.surfaceAddress = color.address;
    color.extent = {64, 64};
    color.surfaceExtent = color.extent;
    color.format = VK_FORMAT_R8G8B8A8_UNORM;
    color.tileMode = AgcDriver::Graphics::ColorTileMode::RenderTarget;
    color.elementBytes = 4;
    color.bytes = PlaneBytes / 4;
    color.samples = 4;
    const auto colorBytes = static_cast<std::size_t>(AgcDriver::Graphics::MultisampledColorBytes(color));
    Require(colorBytes == PlaneBytes, "the 4-sample 64x64 RGBA8 target does not take one plane");
    FillPlane(plane, 0.25f);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        auto* recorder = AgcDriver::Graphics::Recorder::Active();
        if (recorder == nullptr || recorder->Device() != context.device) {
            skipped.push_back(what + ": no active recorder of this device holds the bind");
            return;
        }
        std::shared_ptr<void> owner;
        Require(AgcDriver::Graphics::MultisampleTargetView(context, color, owner) != VK_NULL_HANDLE && owner != nullptr, "the 4-sample color target has no view");
        recorder->Submit();
    }
    device.WaitIdle();
    Require(AgcDriver::Graphics::MultisampledColorFillAbsorbs(color.address, colorBytes, 0u), "a fill over the live 4-sample color target is not taken as its clear before the depth bind");
    AgcDriver::Graphics::DepthTarget target{Address(plane), 0, {Width, Height}, VK_FORMAT_D32_SFLOAT, 1.0f, 0, 0, false};
    target.depthSwizzle = ZSwizzle();
    const auto seeds = AgcDriver::Graphics::DepthSurfaceSeedCount();
    const auto skips = AgcDriver::Graphics::DepthSurfaceSeedsSkippedUnderMultisampleTarget();
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        if (AgcDriver::Graphics::DepthSurfaceView(context, target) == VK_NULL_HANDLE) failures.push_back(what + ": the bind has no view");
        AgcDriver::Graphics::Recorder::Active()->Submit();
    }
    device.WaitIdle();
    RequireCount(SeedsSince(seeds), 0, what + ", surfaces seeded from guest memory");
    RequireCount(static_cast<std::uint32_t>(AgcDriver::Graphics::DepthSurfaceSeedsSkippedUnderMultisampleTarget() - skips), 1, what + ", seeds skipped under a multisampled color target");
    if (!AgcDriver::Graphics::MultisampledColorFillAbsorbs(color.address, colorBytes, 0u)) failures.push_back(what + ": the bind retired the color target, so a fill over it is no longer taken as its clear");
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        device.WaitIdle();
        AgcDriver::Graphics::ClearDepthSurfaces(context.device);
        AgcDriver::Graphics::ClearMultisampleTargets(context.device);
        AgcDriver::Graphics::ClearCachedTextures(context.device);
    }
}

void PipeBankXorCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane) {
    constexpr std::uint32_t pipeBankXor = 0xcf00u;
    const auto base = Address(plane);
    const auto bytes = static_cast<std::size_t>(4u * PlaneBytes);
    const bool watched = AgcDriver::GuestMemory::WriteWatched() && AgcDriver::GuestMemory::Watched(base, bytes);
    WritePattern(plane, false, pipeBankXor);
    const auto seeds = AgcDriver::Graphics::DepthSurfaceSeedCount();
    RequirePattern(device, shaders, plane, false, "a new 192x136 D32 depth surface with pipe/bank XOR 0xcf00 over a plane only the CPU wrote, tested LESS at 0.5", pipeBankXor);
    RequireCount(SeedsSince(seeds), 1, "a new 192x136 D32 depth surface with pipe/bank XOR 0xcf00, surfaces seeded from guest memory");
    if (!watched) {
        skipped.push_back("the seeded depth surface with pipe/bank XOR 0xcf00 after the CPU inverted its plane: the plane is not write-watched here");
        return;
    }
    WritePattern(plane, true, pipeBankXor);
    RequirePattern(device, shaders, plane, true, "the seeded depth surface with pipe/bank XOR 0xcf00 after the CPU inverted its plane", pipeBankXor);
}

AgcDriver::Graphics::DepthTarget Target(const DepthFastClearHarness::Surface& surface, VkExtent2D extent = {Width, Height}) {
    AgcDriver::Graphics::DepthTarget target{surface.depth, surface.stencil, extent, surface.format, 1.0f, surface.clearStencil, surface.htile, surface.htileStencil};
    target.firstSlice = surface.slice;
    target.depthSwizzle = surface.swizzle;
    target.pipeBankXor = surface.pipeBankXor;
    return target;
}

std::vector<std::uint32_t> ReadDepthImage(AgcDriver::VulkanDevice& device, const AgcDriver::Graphics::DepthTarget& target) {
    device.WaitIdle();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const auto image = AgcDriver::Graphics::DepthSurfaceImageForTest(context.device, target);
    Require(image != VK_NULL_HANDLE, "no live depth surface owns the target's depth plane to read back");
    const auto extent = target.extent;
    const auto bytes = static_cast<std::size_t>(extent.width) * extent.height * 4u;
    AgcDriver::Graphics::Buffer readback(context, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    std::fill(readback.Bytes().begin(), readback.Bytes().end(), std::byte{0xa5});
    {
        AgcDriver::Graphics::CommandBatch batch(context);
        const auto commands = batch.Handle();
        const auto barrier = context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier");
        VkMemoryBarrier before{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        before.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
        before.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &before, 0, nullptr, 0, nullptr);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
        region.imageExtent = {extent.width, extent.height, 1};
        context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, image, VK_IMAGE_LAYOUT_GENERAL, readback.Handle(), 1, &region);
        VkMemoryBarrier after{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        after.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        after.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &after, 0, nullptr, 0, nullptr);
        batch.SubmitAndWait();
    }
    std::vector<std::uint32_t> words(bytes / 4u);
    std::memcpy(words.data(), readback.Bytes().data(), bytes);
    return words;
}

void RawDepthBitsCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane, std::uint32_t bits, const std::string& what) {
    for (std::size_t offset = 0; offset < PlaneBytes; offset += sizeof(bits)) std::memcpy(plane + offset, &bits, sizeof(bits));
    const auto seeds = AgcDriver::Graphics::DepthSurfaceSeedCount();
    RequireCount(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle()), {}), 0, what + ", tested LESS at 0.5");
    RequireCount(SeedsSince(seeds), 1, what + ", surfaces seeded from guest memory");
    const auto texels = ReadDepthImage(device, Target(Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle())));
    const auto changed = std::count_if(texels.begin(), texels.end(), [&](std::uint32_t texel) { return texel != bits; });
    if (changed != 0) {
        const auto first = *std::find_if(texels.begin(), texels.end(), [&](std::uint32_t texel) { return texel != bits; });
        char text[64];
        std::snprintf(text, sizeof(text), "0x%08x became 0x%08x", bits, first);
        failures.push_back(what + ", read back from the depth image: " + std::to_string(changed) + " of " + std::to_string(Covered) + " texels changed, " + text);
    }
}

void OutOfRangePlaneCase(AgcDriver::VulkanDevice& device, std::uint8_t* plane, bool unrestricted, const std::string& what) {
    constexpr std::uint32_t minusOne = 0xbf800000u;
    constexpr std::uint32_t clearOne = 0x3f800000u;
    for (std::size_t offset = 0; offset < PlaneBytes; offset += sizeof(minusOne)) std::memcpy(plane + offset, &minusOne, sizeof(minusOne));
    auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    context.depthRangeUnrestricted = unrestricted;
    AgcDriver::Graphics::DepthTarget target{Address(plane), 0, {Width, Height}, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    target.depthSwizzle = ZSwizzle();
    const auto seeds = AgcDriver::Graphics::DepthSurfaceSeedCount();
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::DepthSurfaceView(context, target);
    }
    RequireCount(SeedsSince(seeds), unrestricted ? 1 : 0, what + ", surfaces seeded from guest memory");
    const auto texels = ReadDepthImage(device, target);
    const auto expected = unrestricted ? minusOne : clearOne;
    const auto changed = std::count_if(texels.begin(), texels.end(), [&](std::uint32_t texel) { return texel != expected; });
    if (changed != 0) failures.push_back(what + ", read back from the depth image: " + std::to_string(changed) + " of " + std::to_string(texels.size()) + " texels are not " + (unrestricted ? "-1.0" : "the clear value 1.0"));
}

std::uint8_t* invertedPlane = nullptr;
AgcDriver::Graphics::DepthPublicationStage invertAt{};

void InvertWhileSeeding(AgcDriver::Graphics::DepthPublicationStage stage) {
    if (invertedPlane == nullptr || stage != invertAt) return;
    WritePattern(invertedPlane, true);
    invertedPlane = nullptr;
}

void SeedCopyRaceCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane, AgcDriver::Graphics::DepthPublicationStage stage, const std::string& what) {
    if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(Address(plane), 4u * PlaneBytes)) {
        skipped.push_back("a CPU write during a guest plane seed's copy: the plane is not write-watched here");
        return;
    }
    WritePattern(plane, false);
    invertedPlane = plane;
    invertAt = stage;
    AgcDriver::Graphics::SetDepthPublicationHookForTest(InvertWhileSeeding);
    const auto seeds = AgcDriver::Graphics::DepthSurfaceSeedCount();
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle()), {}, PatternExtent, PatternPixels));
    AgcDriver::Graphics::SetDepthPublicationHookForTest(nullptr);
    if (invertedPlane != nullptr) failures.push_back(what + ": the seed did not reach the stage that writes the plane");
    invertedPlane = nullptr;
    RequireCount(SeedsSince(seeds), 1, what + ", surfaces seeded from guest memory");
    RequirePattern(device, shaders, plane, true, what + ", bound again and tested LESS at 0.5");
}

void MismatchedOwnerCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane) {
    for (std::uint32_t block = 0; block < 4u; ++block) FillPlane(plane + block * PlaneBytes, 0.25f);
    RequireCount(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle()), {}), 0, "a 64x32 D32 depth surface over a 0.25 plane, tested LESS at 0.5");
    const auto seeds = AgcDriver::Graphics::DepthSurfaceSeedCount();
    RequireCount(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle()), {}, PatternExtent, PatternPixels), 0, "a new 192x136 D32 depth surface at the address of a live 64x32 one, over a 0.25 plane, tested LESS at 0.5");
    RequireCount(SeedsSince(seeds), 1, "a new 192x136 D32 depth surface at the address of a live 64x32 one, surfaces seeded from guest memory");
}

void SeedFaultOwnerCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* ownerDepth, std::uint8_t* stencil, std::uint8_t* faultedDepth) {
    constexpr VkStencilOpState writeOne{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, 1u};
    constexpr VkStencilOpState equalOne{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL, 0xffu, 0u, 1u};
    const DepthFastClearHarness::Surface owner{Address(ownerDepth), Address(stencil), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, ZSwizzle()};
    const DepthFastClearHarness::Surface faulted{Address(faultedDepth), Address(stencil), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, ZSwizzle()};
    RequireCount(DepthFastClearHarness::Draw(device, shaders, owner, {.depthTest = false, .stencilTest = true, .stencil = writeOne}), Covered, "a D32S8 depth surface writing stencil 1");
    faultStage = AgcDriver::Graphics::DepthPublicationStage::SeedRecorded;
    AgcDriver::Graphics::SetDepthPublicationHookForTest(FaultWhileSeeding);
    bool threw = false;
    try {
        static_cast<void>(DepthFastClearHarness::Draw(device, shaders, faulted, {.depthTest = false, .stencilTest = true, .stencil = equalOne}));
    } catch (const std::runtime_error& error) {
        threw = std::string(error.what()).find("injected seed fault") != std::string::npos;
    }
    AgcDriver::Graphics::SetDepthPublicationHookForTest(nullptr);
    faultStage.reset();
    if (!threw) failures.push_back("a D32S8 depth surface over another surface's stencil plane whose seed threw: the injected fault did not leave the bind");
    device.WaitIdle();
    RequireCount(DepthFastClearHarness::Draw(device, shaders, faulted, {.depthTest = false, .stencilTest = true, .stencil = equalOne}), Covered, "a D32S8 depth surface over another surface's stencil plane whose seed threw, bound again and tested EQUAL to the owner's stencil 1");
}

std::uint64_t DepthPlaneFills() {
    return AgcDriver::Graphics::DirectDepthCopyCount() + AgcDriver::Graphics::DepthUploadCount() + AgcDriver::Graphics::DepthTransferPassCount();
}

void DemandZeroPlaneCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane) {
    if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(Address(plane), PlaneBytes)) {
        skipped.push_back("a sync after a demand-zero seed: the plane is not write-watched here");
        return;
    }
    const auto seeds = AgcDriver::Graphics::DepthSurfaceSeedCount();
    const auto fills = DepthPlaneFills();
    RequireCount(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle()), {}), 0, "a new D32 depth surface over a plane nothing has touched, tested LESS at 0.5");
    RequireCount(SeedsSince(seeds), 1, "a new D32 depth surface over a plane nothing has touched, surfaces seeded from guest memory");
    if (const auto refilled = DepthPlaneFills() - fills; refilled != 0u) failures.push_back("a new D32 depth surface over a plane nothing has touched: the same bind filled the seeded surface again " + std::to_string(refilled) + " times, expected 0");
}

void PendingChainCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane) {
    Fill(plane, VK_FORMAT_D32_SFLOAT);
    StoreRow(device, plane, VK_FORMAT_D32_SFLOAT, 1, 1);
    AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
    device.WaitIdle();
    Require(AgcDriver::Graphics::StorageTexture::FindLive(Address(plane), PlaneBytes) != nullptr, "the two-level chain's storage image is not held after its first write was flushed");
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D32_SFLOAT), {}));
    Require(AgcDriver::Graphics::DepthSurfaceAt(Address(plane)), "the drawn depth surface is not live");
    StoreRow(device, plane, VK_FORMAT_D32_SFLOAT, 1, 1);
    Require(AgcDriver::Graphics::StorageTexture::FindPending(Address(plane), 1) != nullptr, "level 1 of a two-level chain over the depth plane is not pending in a storage image");
    const auto words = StorageView(Address(plane), Format32Float, 1, 0, 1);
    const auto resource = AgcDriver::Graphics::DecodeTextureResource(words);
    std::shared_ptr<AgcDriver::Graphics::Texture> texture;
    try {
        texture = AgcDriver::Graphics::DepthSurfaceTexture(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), words, resource, {});
    } catch (const std::runtime_error& error) {
        Require(false, std::string("a two-level view of a depth plane that a pending storage write covers was refused: ") + error.what());
    }
    Require(texture == nullptr, "a two-level view of a depth plane that a pending storage write covers was served from the depth plane");
    Require(!AgcDriver::Graphics::DepthSurfaceAt(Address(plane)), "a pending storage write over the depth plane, then a two-level view: the depth surface stayed live");
}

struct ChainAfterRetire {
    std::vector<std::uint8_t> level0;
    std::vector<std::uint8_t> level1;
    bool disjoint = false;
};

ChainAfterRetire RetireOverPendingChain(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane, bool depthWrite) {
    Fill(plane, VK_FORMAT_D32_SFLOAT);
    StoreRow(device, plane, VK_FORMAT_D32_SFLOAT, 1, 1);
    AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
    device.WaitIdle();
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D32_SFLOAT), {.depthTest = true, .depthWrite = depthWrite, .depthCompare = VK_COMPARE_OP_ALWAYS}));
    Require(AgcDriver::Graphics::DepthSurfaceAt(Address(plane)), "the drawn depth surface of the retire case is not live");
    StoreRow(device, plane, VK_FORMAT_D32_SFLOAT, 1, 1);
    const auto words = StorageView(Address(plane), Format32Float, 1, 0, 1);
    const auto resource = AgcDriver::Graphics::DecodeTextureResource(words);
    const auto texture = AgcDriver::Graphics::DepthSurfaceTexture(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), words, resource, {});
    Require(texture == nullptr && !AgcDriver::Graphics::DepthSurfaceAt(Address(plane)), "a two-level view over a drawn depth plane under a pending storage write did not retire the surface");
    AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
    device.WaitIdle();
    AgcDriver::GuestMemory::FlushGpuWrites(Address(plane), PlaneBytes);
    const auto geometry = AgcDriver::Graphics::DescribeSurface(resource);
    const auto& first = geometry.mips.at(0);
    const auto& second = geometry.mips.at(1);
    ChainAfterRetire result;
    result.level0.assign(plane + first.tiledOffset, plane + first.tiledOffset + first.tiledSize);
    result.level1.assign(plane + second.tiledOffset, plane + second.tiledOffset + second.tiledSize);
    result.disjoint = first.tiledOffset + first.tiledSize <= second.tiledOffset || second.tiledOffset + second.tiledSize <= first.tiledOffset;
    return result;
}

void RetireStoresDepthCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* control, std::uint8_t* drawn) {
    const auto kept = RetireOverPendingChain(device, shaders, control, false);
    const auto stored = RetireOverPendingChain(device, shaders, drawn, true);
    Require(stored.level1 == kept.level1, "a retire that stored depth drawn only on the GPU changed level 1 of the chain a pending storage write produced");
    if (!stored.disjoint) return;
    std::size_t half = 0;
    for (std::size_t offset = 0; offset + sizeof(float) <= stored.level0.size(); offset += sizeof(float)) {
        float value = 0.0f;
        std::memcpy(&value, stored.level0.data() + offset, sizeof(value));
        half += value == 0.5f;
    }
    Require(half == stored.level0.size() / sizeof(float), "the retire left " + std::to_string(stored.level0.size() / sizeof(float) - half) + " of the drawn depth plane's texels without the depth drawn on the GPU");
}

void RetiredSurfaceCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane, std::uint8_t* metadata, bool clearFirst, const std::string& what) {
    Fill(plane, VK_FORMAT_D32_SFLOAT);
    std::memset(metadata, 0xff, DepthFastClearHarness::HtileBytes);
    const auto htile = Address(metadata);
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D32_SFLOAT, htile), {}));
    AgcDriver::Graphics::RetireDepthSurfaces(AgcDriver::VulkanDeviceTestAccess::ContextOf(device).device, Address(plane), PlaneBytes);
    Require(!AgcDriver::Graphics::DepthSurfaceAt(Address(plane)), what + ": the depth surface was not retired");
    if (clearFirst) AgcDriver::Graphics::NoteHtileDepthClear(htile, DepthFastClearHarness::HtileBytes);
    StoreRow(device, plane, VK_FORMAT_D32_SFLOAT, 1);
    Require(AgcDriver::Graphics::StorageTexture::FindPending(Address(plane), PlaneBytes) != nullptr, what + ": the stored row is not pending in a storage image");
    if (!clearFirst) AgcDriver::Graphics::NoteHtileDepthClear(htile, DepthFastClearHarness::HtileBytes);
    RequireCount(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D32_SFLOAT, htile), {}), clearFirst ? RowPasses : Covered, what);
}

void DisplacedSurfaceCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane, std::uint8_t* metadata, const std::string& what) {
    Fill(plane, VK_FORMAT_D32_SFLOAT);
    std::memset(metadata, 0xff, DepthFastClearHarness::HtileBytes);
    const auto htile = Address(metadata);
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D32_SFLOAT, htile), {}));
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D16_UNORM), {}));
    Require(AgcDriver::Graphics::DepthSurfaceAt(Address(plane)), what + ": the D16 surface over the plane is not live");
    AgcDriver::Graphics::NoteHtileDepthClear(htile, DepthFastClearHarness::HtileBytes);
    StoreRow(device, plane, VK_FORMAT_D32_SFLOAT, 1);
    Require(AgcDriver::Graphics::StorageTexture::FindPending(Address(plane), PlaneBytes) != nullptr, what + ": the stored row is not pending in a storage image");
    RequireCount(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D32_SFLOAT, htile), {}), RowPasses, what);
}

void ShadowedOwnerCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane, std::uint8_t* stencil, std::uint8_t* other, const std::string& what) {
    Fill(plane, VK_FORMAT_D32_SFLOAT);
    Fill(other, VK_FORMAT_D32_SFLOAT);
    const DepthFastClearHarness::Surface depthOwner{Address(plane), Address(stencil), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT};
    const DepthFastClearHarness::Surface stencilOwner{Address(other), Address(plane), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT};
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, depthOwner, {.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.25f, .maxDepth = 0.25f}));
    RequireCount(DepthFastClearHarness::Draw(device, shaders, depthOwner, {}), 0, what + ", before the write");
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, stencilOwner, {}));
    StoreIndependent(device, plane, 0.75f);
    RequireCount(DepthFastClearHarness::Draw(device, shaders, depthOwner, {}), Covered, what);
}

void CreationOrderCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane, std::uint8_t* stencil, std::uint8_t* metadata, bool retiredCreatedLast, bool independent, const std::string& what) {
    Fill(plane, VK_FORMAT_D32_SFLOAT);
    std::memset(metadata, 0xff, DepthFastClearHarness::HtileBytes);
    const auto htile = Address(metadata);
    const auto retired = Plane(plane, VK_FORMAT_D32_SFLOAT, htile);
    const DepthFastClearHarness::Surface owner{Address(plane), Address(stencil), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT};
    if (retiredCreatedLast) static_cast<void>(DepthFastClearHarness::Draw(device, shaders, owner, {}));
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, retired, {}));
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, owner, {.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.25f, .maxDepth = 0.25f}));
    AgcDriver::Graphics::NoteHtileDepthClear(htile, DepthFastClearHarness::HtileBytes);
    if (independent) StoreIndependent(device, plane, 0.125f);
    else StoreRow(device, plane, VK_FORMAT_D32_SFLOAT, 1);
    RequireCount(DepthFastClearHarness::Draw(device, shaders, retired, {}), independent ? 0u : Covered, what);
}

void ConditionalStoreCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane, std::uint8_t* stencil, std::uint8_t* metadata, std::uint32_t groups, const std::string& what, std::uint8_t* sharedDepth = nullptr) {
    Fill(plane, VK_FORMAT_D32_SFLOAT);
    std::memset(metadata, 0xff, DepthFastClearHarness::HtileBytes);
    const auto htile = Address(metadata);
    const auto retired = Plane(plane, VK_FORMAT_D32_SFLOAT, htile);
    const DepthFastClearHarness::Surface owner{Address(plane), Address(stencil), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT};
    const DepthFastClearHarness::DrawOptions initialize{.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.25f, .maxDepth = 0.25f};
    const auto shared = Plane(sharedDepth, VK_FORMAT_D32_SFLOAT, htile);
    if (sharedDepth != nullptr) {
        Fill(sharedDepth, VK_FORMAT_D32_SFLOAT);
        static_cast<void>(DepthFastClearHarness::Draw(device, shaders, shared, initialize));
    }
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, retired, initialize));
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, owner, initialize));
    RequireCount(DepthFastClearHarness::Draw(device, shaders, owner, {}), 0, what + ", the owner before the dispatch");
    AgcDriver::Graphics::NoteHtileDepthClear(htile, DepthFastClearHarness::HtileBytes);
    if (sharedDepth != nullptr) {
        using namespace AgcDriver::Graphics;
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
        RetireDepthSurfaces(context.device, Address(sharedDepth), PlaneBytes);
        static_cast<void>(RetireReplacedDepth_nid_no_patch(htile, HtileBytes));
        std::fill_n(reinterpret_cast<std::uint32_t*>(metadata), HtileBytes / sizeof(std::uint32_t), 0xfffffff0u);
        RequireCount(DepthFastClearHarness::Draw(device, shaders, shared, {}), Covered, what + ", the first binding after replacement");
    }
    if (groups != 0u) Store(device, StorageView(Address(plane), Format32Float, 1), StoreRowInSecondGroupCode, groups, true);
    RequireCount(DepthFastClearHarness::Draw(device, shaders, owner, {}), groups > 1u ? RowPasses : 0u, what + ", the owner");
    RequireCount(DepthFastClearHarness::Draw(device, shaders, retired, {}), Covered, what + ", the retired surface");
}

void HtileOnlyReplacementCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane, std::uint8_t* metadata, bool queuedClear, const std::string& what) {
    Fill(plane, VK_FORMAT_D32_SFLOAT);
    std::memset(metadata, 0xff, DepthFastClearHarness::HtileBytes);
    const auto htile = Address(metadata);
    const auto target = Plane(plane, VK_FORMAT_D32_SFLOAT, htile);
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, target, {.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}));
    RequireCount(DepthFastClearHarness::Draw(device, shaders, target, {}), 0, what + ", before the replacement");
    AgcDriver::Graphics::RetireDepthSurfaces(AgcDriver::VulkanDeviceTestAccess::ContextOf(device).device, Address(plane), PlaneBytes);
    Require(!AgcDriver::Graphics::DepthSurfaceAt(Address(plane)), what + ": the depth surface was not retired");
    if (queuedClear) AgcDriver::Graphics::NoteHtileDepthClear(htile, DepthFastClearHarness::HtileBytes);
    static_cast<void>(AgcDriver::Graphics::RetireReplacedDepth_nid_no_patch(htile, DepthFastClearHarness::HtileBytes));
    RequireCount(DepthFastClearHarness::Draw(device, shaders, target, {}), 0, what);
}

enum class ReplacementWrite { None, Storage, Cpu, PartialCpu, Fill };

void SharedReplacementClear(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* first, std::uint8_t* second, std::uint8_t* metadata, bool reverse, ReplacementWrite write = ReplacementWrite::None) {
    using namespace AgcDriver::Graphics;
    const auto htile = Address(metadata);
    std::memset(metadata, 0xff, DepthFastClearHarness::HtileBytes);
    Fill(first, VK_FORMAT_D32_SFLOAT);
    Fill(second, VK_FORMAT_D32_SFLOAT);
    auto a = Plane(first, VK_FORMAT_D32_SFLOAT, htile);
    auto b = Plane(second, VK_FORMAT_D32_SFLOAT, htile);
    if (write == ReplacementWrite::Cpu || write == ReplacementWrite::PartialCpu) {
        a.swizzle = b.swizzle = XorSwizzleMode(TextureTileMode::kZ64KBX);
    }
    const DepthFastClearHarness::DrawOptions initialize{.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS};
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, a, initialize));
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, b, initialize));
    RequireCount(DepthFastClearHarness::Draw(device, shaders, a, {}), 0, "the first plane before replacement");
    RequireCount(DepthFastClearHarness::Draw(device, shaders, b, {}), 0, "the second plane before replacement");
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    RetireDepthSurfaces(context.device, Address(first), PlaneBytes);
    RetireDepthSurfaces(context.device, Address(second), PlaneBytes);
    NoteHtileDepthClear(htile, DepthFastClearHarness::HtileBytes);
    if (reverse) NoteCopyDestination(htile, DepthFastClearHarness::HtileBytes);
    static_cast<void>(RetireReplacedDepth_nid_no_patch(htile, DepthFastClearHarness::HtileBytes));
    std::fill_n(reinterpret_cast<std::uint32_t*>(metadata), DepthFastClearHarness::HtileBytes / sizeof(std::uint32_t), 0xfffffff0u);
    RequireCount(DepthFastClearHarness::Draw(device, shaders, reverse ? b : a, {}), Covered, "the first binding after shared HTILE replacement");
    auto* const plane = reverse ? first : second;
    const auto target = reverse ? a : b;
    if (write == ReplacementWrite::Storage) StoreIndependent(device, plane, 0.25f);
    if (write == ReplacementWrite::Cpu || write == ReplacementWrite::PartialCpu) {
        const auto bytes = write == ReplacementWrite::Cpu ? PlaneBytes : 4u;
        AgcDriver::GuestMemory::StoreOwnBytes(Address(plane), bytes, [&] {
            std::fill_n(reinterpret_cast<float*>(plane), bytes / sizeof(float), 0.375f);
        });
    }
    if (write == ReplacementWrite::Fill) NoteDepthMetadataFill(Address(plane), PlaneBytes, std::bit_cast<std::uint32_t>(0.25f));
    const bool wholeWrite = write != ReplacementWrite::None && write != ReplacementWrite::PartialCpu;
    const auto what = write == ReplacementWrite::Cpu ? "a complete CPU store after shared HTILE replacement" :
        write == ReplacementWrite::PartialCpu ? "a partial CPU store after shared HTILE replacement" :
        write == ReplacementWrite::Fill ? "a plane fill after shared HTILE replacement" :
        "the second binding after shared HTILE replacement";
    // A whole CPU store is proven through the write tracker, which does not cover a plane the device imports unwatched.
    if (write == ReplacementWrite::Cpu && !AgcDriver::GuestMemory::Watched(Address(plane), PlaneBytes)) {
        std::puts("host imports are compared, not watched: a complete CPU store after shared HTILE replacement is not tested");
        return;
    }
    RequireCount(DepthFastClearHarness::Draw(device, shaders, target, {}), wholeWrite ? 0u : Covered, what);
}

void SharedReplacementStencilClear(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, GuestBlock& block, std::size_t first, bool wholeStencil) {
    using namespace AgcDriver::Graphics;
    const auto htile = Address(block.Plane(first + 4));
    const auto swizzle = XorSwizzleMode(TextureTileMode::kZ64KBX);
    const DepthFastClearHarness::Surface a{Address(block.Plane(first)), Address(block.Plane(first + 1)), htile, true, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 1, swizzle};
    const DepthFastClearHarness::Surface b{Address(block.Plane(first + 2)), Address(block.Plane(first + 3)), htile, true, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 1, swizzle};
    const DepthFastClearHarness::DrawOptions initialize{.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS};
    std::memset(block.Plane(first + 4), 0xff, HtileBytes);
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, a, initialize));
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, b, initialize));
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    RetireDepthSurfaces(context.device, a.depth, PlaneBytes);
    RetireDepthSurfaces(context.device, b.depth, PlaneBytes);
    static_cast<void>(RetireReplacedDepth_nid_no_patch(htile, HtileBytes));
    std::fill_n(reinterpret_cast<std::uint32_t*>(block.Plane(first + 4)), HtileBytes / sizeof(std::uint32_t), 0xfffc0000u);
    constexpr VkStencilOpState equalClear{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL, 0xffu, 0u, 1u};
    RequireCount(DepthFastClearHarness::Draw(device, shaders, a, {.stencilTest = true, .stencil = equalClear}), Covered, "the first depth and stencil binding after shared HTILE replacement");
    const auto bytes = wholeStencil ? PlaneBytes : 1u;
    AgcDriver::GuestMemory::StoreOwnBytes(b.stencil, bytes, [&] {
        std::memset(block.Plane(first + 3), 3, bytes);
    });
    if (wholeStencil && !AgcDriver::GuestMemory::Watched(b.stencil, PlaneBytes)) {
        std::puts("host imports are compared, not watched: a complete stencil store after shared HTILE replacement is not tested");
        return;
    }
    RequireCount(DepthFastClearHarness::Draw(device, shaders, b, {.stencilTest = true, .stencil = equalClear}), wholeStencil ? 0u : Covered,
        wholeStencil ? "a complete stencil store after shared HTILE replacement" : "a partial stencil store after shared HTILE replacement");
    constexpr VkStencilOpState equalStored{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL, 0xffu, 0u, 3u};
    if (wholeStencil) RequireCount(DepthFastClearHarness::Draw(device, shaders, b, {.stencilTest = true, .stencil = equalStored}), Covered, "the stored stencil with the saved depth clear");
}

std::uint32_t TexelsNot(const std::vector<std::uint32_t>& texels, std::uint32_t bits) {
    return static_cast<std::uint32_t>(std::count_if(texels.begin(), texels.end(), [&](std::uint32_t texel) { return texel != bits; }));
}

bool BindThrowsInjected(const AgcDriver::Graphics::Context& context, const AgcDriver::Graphics::DepthTarget& target, AgcDriver::Graphics::DepthPublicationStage stage) {
    faultStage = stage;
    AgcDriver::Graphics::SetDepthPublicationHookForTest(FaultWhileSeeding);
    bool threw = false;
    try {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::DepthSurfaceView(context, target);
    } catch (const std::runtime_error& error) {
        threw = std::string(error.what()).find("injected seed fault") != std::string::npos;
    }
    AgcDriver::Graphics::SetDepthPublicationHookForTest(nullptr);
    faultStage.reset();
    return threw;
}

void OwedClearCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* depth, std::uint8_t* ownerStencil, std::uint8_t* boundStencil, std::uint8_t* metadata) {
    FillPlane(depth, 0.25f);
    std::memset(metadata, 0xff, DepthFastClearHarness::HtileBytes);
    const DepthFastClearHarness::Surface owner{Address(depth), Address(ownerStencil), Address(metadata), false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, ZSwizzle()};
    const DepthFastClearHarness::Surface bound{Address(depth), Address(boundStencil), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, ZSwizzle()};
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, owner, {}));
    AgcDriver::Graphics::NoteHtileDepthClear(Address(metadata), DepthFastClearHarness::HtileBytes);
    auto target = Target(bound);
    target.clearDepth = 0.75f;
    const auto seeds = AgcDriver::Graphics::DepthSurfaceSeedCount();
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::DepthSurfaceView(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), target);
    }
    const std::string what = "a new D32S8 depth surface with DB_DEPTH_CLEAR 0.75 over a 0.25 plane whose owner with HTILE (DB_DEPTH_CLEAR 1.0) owes a depth clear, bound with another stencil plane and no HTILE";
    RequireCount(SeedsSince(seeds), 0, what + ", surfaces seeded from guest memory");
    const auto texels = ReadDepthImage(device, target);
    if (const auto wrong = TexelsNot(texels, 0x3f400000u); wrong != 0u) failures.push_back(what + ", read back from the depth image: " + std::to_string(wrong) + " of " + std::to_string(texels.size()) + " texels are not its clear value 0.75");
    RequireCount(DepthFastClearHarness::Draw(device, shaders, bound, {}), Covered, what + ", drawn and tested LESS at 0.5");
}

void DisplacedOwnerCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane, std::uint8_t* unrelated) {
    const DepthFastClearHarness::Surface owner{Address(plane), 0, 0, false, VK_FORMAT_D16_UNORM};
    RequireCount(DepthFastClearHarness::Draw(device, shaders, owner, {.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}), Covered, "a D16 depth surface writing depth 0.5 on the GPU");
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    if (!BindThrowsInjected(context, Target(Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle())), AgcDriver::Graphics::DepthPublicationStage::SeedBaselineTaken)) failures.push_back("a new D32 depth surface at a D16 surface's plane whose seed threw: the injected fault did not leave the bind");
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, Plane(unrelated, VK_FORMAT_D32_SFLOAT), {}));
    RequireCount(DepthFastClearHarness::Draw(device, shaders, owner, {}), 0, "a D16 depth surface that wrote 0.5, bound again after a new D32 surface at its plane failed to seed and another surface was created, tested LESS at 0.5");
}

void PaddingOutOfRangeCase(AgcDriver::VulkanDevice& device, std::uint8_t* plane) {
    constexpr std::uint32_t pipeBankXor = 0xcf00u;
    constexpr float quarter = 0.25f;
    for (std::uint32_t block = 0; block < 4u; ++block) FillPlane(plane + block * PlaneBytes, -1.0f);
    for (std::uint32_t y = 0; y < PatternExtent.height; ++y) {
        for (std::uint32_t x = 0; x < PatternExtent.width; ++x) std::memcpy(plane + TexelOffset(x, y, pipeBankXor), &quarter, sizeof(quarter));
    }
    auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    context.depthRangeUnrestricted = false;
    auto target = Target(Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle()), PatternExtent);
    target.pipeBankXor = pipeBankXor;
    const auto seeds = AgcDriver::Graphics::DepthSurfaceSeedCount();
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::DepthSurfaceView(context, target);
    }
    const std::string what = "a new 192x136 D32 depth surface with pipe/bank XOR 0xcf00 whose texels hold 0.25 and whose block padding holds -1.0, on a device without VK_EXT_depth_range_unrestricted";
    RequireCount(SeedsSince(seeds), 1, what + ", surfaces seeded from guest memory");
    const auto texels = ReadDepthImage(device, target);
    if (const auto wrong = TexelsNot(texels, 0x3e800000u); wrong != 0u) failures.push_back(what + ", read back from the depth image: " + std::to_string(wrong) + " of " + std::to_string(texels.size()) + " texels are not 0.25");
}

void OverlappedOwnerCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane) {
    for (std::uint32_t block = 0; block < 4u; ++block) FillPlane(plane + block * PlaneBytes, 0.75f);
    RequireCount(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle()), {.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.25f, .maxDepth = 0.25f}, PatternExtent, PatternPixels), PatternTexels, "a 192x136 D32 depth surface writing depth 0.25 on the GPU over a 0.75 plane");
    const auto seeds = AgcDriver::Graphics::DepthSurfaceSeedCount();
    const std::string what = "a new 64x32 D32 depth surface over the second 64 KiB block of a 192x136 surface that wrote 0.25 there on the GPU after the CPU wrote 0.75";
    RequireCount(DepthFastClearHarness::Draw(device, shaders, Plane(plane + PlaneBytes, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle()), {}), 0, what + ", tested LESS at 0.5");
    RequireCount(SeedsSince(seeds), 1, what + ", surfaces seeded from guest memory");
}

void DisplacedMirrorOwnerCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane) {
    for (std::uint32_t block = 0; block < 4u; ++block) FillPlane(plane + block * PlaneBytes, 0.75f);
    RequireCount(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle()), {.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.25f, .maxDepth = 0.25f}), Covered, "a 64x32 D32 depth surface writing depth 0.25 on the GPU over a 0.75 plane");
    const auto target = Target(Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle()), PatternExtent);
    const auto seeds = AgcDriver::Graphics::DepthSurfaceSeedCount();
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::DepthSurfaceView(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), target);
    }
    const std::string what = "a new 192x136 D32 depth surface at the plane of a 64x32 surface that wrote 0.25 there on the GPU after the CPU wrote 0.75";
    RequireCount(SeedsSince(seeds), 1, what + ", surfaces seeded from guest memory");
    const auto texels = ReadDepthImage(device, target);
    std::uint32_t wrong = 0;
    for (std::uint32_t y = 0; y < PatternExtent.height; ++y) {
        for (std::uint32_t x = 0; x < PatternExtent.width; ++x) wrong += texels[static_cast<std::size_t>(y) * PatternExtent.width + x] != (x < Width && y < Height ? 0x3e800000u : 0x3f400000u);
    }
    if (wrong != 0u) failures.push_back(what + ", read back from the depth image: " + std::to_string(wrong) + " of " + std::to_string(texels.size()) + " texels hold neither the old surface's 0.25 inside its extent nor the CPU's 0.75 outside it");
}

bool flushFaultArmed = false;

void FaultWhenFlushSelected() {
    if (!std::exchange(flushFaultArmed, false)) return;
    throw std::runtime_error("injected flush fault");
}

void StaleOwnerFlushFailureCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane) {
    const std::string what = "a new 192x136 D32 depth surface at the plane of a 64x32 surface that wrote 0.25 there on the GPU after the CPU wrote 0.75, whose bind failed while it stored the old surface's depth, then bound again";
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const auto target = Target(Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle()), PatternExtent);
    const auto drawOwner = [&] {
        device.WaitIdle();
        AgcDriver::Graphics::ClearDepthSurfaces(context.device);
        for (std::uint32_t block = 0; block < 4u; ++block) FillPlane(plane + block * PlaneBytes, 0.75f);
        RequireCount(DepthFastClearHarness::Draw(device, shaders, Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle()), {.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.25f, .maxDepth = 0.25f}), Covered, "a 64x32 D32 depth surface writing depth 0.25 on the GPU over a 0.75 plane");
    };
    const auto bind = [&] {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::DepthSurfaceView(context, target);
    };
    const auto requireContents = [&](const std::string& at) {
        try {
            bind();
        } catch (const std::exception& error) {
            failures.push_back(at + ": the bind again threw: " + error.what());
            return;
        }
        const auto texels = ReadDepthImage(device, target);
        std::uint32_t wrong = 0;
        for (std::uint32_t y = 0; y < PatternExtent.height; ++y) {
            for (std::uint32_t x = 0; x < PatternExtent.width; ++x) wrong += texels[static_cast<std::size_t>(y) * PatternExtent.width + x] != (x < Width && y < Height ? 0x3e800000u : 0x3f400000u);
        }
        if (wrong != 0u) failures.push_back(at + ", read back from the depth image: " + std::to_string(wrong) + " of " + std::to_string(texels.size()) + " texels hold neither the old surface's 0.25 inside its extent nor the CPU's 0.75 outside it");
    };

    drawOwner();
    flushFaultArmed = true;
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(FaultWhenFlushSelected);
    bool threw = false;
    try {
        bind();
    } catch (const std::runtime_error& error) {
        threw = std::string(error.what()).find("injected flush fault") != std::string::npos;
    }
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(nullptr);
    if (flushFaultArmed || !threw) failures.push_back(what + ", failing once the flush selected the old surface's store: the fault was not reached or did not leave the bind");
    flushFaultArmed = false;
    requireContents(what + ", failing once the flush selected the old surface's store");

#ifdef APS5_AGC_ALLOCATION_COUNT
    drawOwner();
    std::size_t counted = 0;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        BeginAllocationCount_nid_no_patch();
        try {
            AgcDriver::Graphics::DepthSurfaceView(context, target);
        } catch (const std::exception&) {
        }
        counted = EndAllocationCount_nid_no_patch();
    }
    std::size_t aborted = 0;
    for (std::size_t failAfter = 0; failAfter < counted; ++failAfter) {
        const auto at = what + ", failing from allocation " + std::to_string(failAfter);
        drawOwner();
        bool failed = false;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            FailEveryAllocationAfter_nid_no_patch(failAfter);
            try {
                AgcDriver::Graphics::DepthSurfaceView(context, target);
            } catch (const std::exception&) {
                failed = true;
            }
            StopAllocationFailures_nid_no_patch();
        }
        aborted += failed;
        requireContents(at);
    }
    device.WaitIdle();
    AgcDriver::Graphics::ClearDepthSurfaces(context.device);
    if (aborted == 0u) failures.push_back(what + ": no failed allocation left the bind");
    std::printf("%s: %zu of %zu allocations aborted the bind when they failed\n", what.c_str(), aborted, counted);
#else
    skipped.push_back(what + ", failing at each allocation: the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds");
#endif
}

void CurrentOwnerImageCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* depth, std::uint8_t* firstStencil, std::uint8_t* secondStencil) {
    const DepthFastClearHarness::Surface first{Address(depth), Address(firstStencil), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT};
    const DepthFastClearHarness::Surface second{Address(depth), Address(secondStencil), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT};
    RequireCount(DepthFastClearHarness::Draw(device, shaders, first, {.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}), Covered, "a D32S8 depth surface writing depth 0.5");
    RequireCount(DepthFastClearHarness::Draw(device, shaders, second, {.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.75f, .maxDepth = 0.75f}), Covered, "a second D32S8 depth surface at the same depth plane with another stencil plane, writing depth 0.75");
    const auto texels = ReadDepthImage(device, Target(second));
    if (const auto wrong = TexelsNot(texels, 0x3f400000u); wrong != 0u) failures.push_back("the depth image read back for the second of two D32S8 surfaces sharing a depth plane: " + std::to_string(wrong) + " of " + std::to_string(texels.size()) + " texels are not its depth 0.75");
}

struct HeldBatchResult {
    bool checked = false;
    std::string unchecked;
    bool recorded = false;
    bool discarded = false;
    bool waited = false;
    bool empty = false;
    bool parked = false;
    bool behindHeld = false;
    bool drained = false;
    std::uint64_t released = 0;
};

HeldBatchResult DiscardBehindHeldBatch(AgcDriver::VulkanDevice& device, const std::function<bool(const AgcDriver::Graphics::Context&)>& record, std::uint8_t* unrelated, std::optional<std::size_t> failAllocationsAfter = std::nullopt, std::size_t* countAllocations = nullptr) {
    using namespace std::chrono_literals;
    HeldBatchResult result;
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    PFN_vkSignalSemaphore signal = nullptr;
    try {
        signal = context.Function<PFN_vkSignalSemaphore>("vkSignalSemaphore");
    } catch (const std::runtime_error&) {
        try {
            signal = context.Function<PFN_vkSignalSemaphoreKHR>("vkSignalSemaphoreKHR");
        } catch (const std::runtime_error&) {
        }
    }
    VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
    type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    const VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &type};
    VkSemaphore hold = VK_NULL_HANDLE;
    if (signal == nullptr || context.Function<PFN_vkCreateSemaphore>("vkCreateSemaphore")(context.device, &info, nullptr, &hold) != VK_SUCCESS) {
        result.unchecked = "the device has no timeline semaphores to hold a batch on the GPU";
        return result;
    }
    std::atomic<bool> released{false};
    const auto release = [&] {
        if (released.exchange(true)) return false;
        VkSemaphoreSignalInfo signalInfo{VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO};
        signalInfo.semaphore = hold;
        signalInfo.value = 1;
        static_cast<void>(signal(context.device, &signalInfo));
        return true;
    };
    bool timedOut = false;
    std::weak_ptr<int> watch;
    std::jthread watchdog([&](std::stop_token stop) {
        for (int tick = 0; tick < 200 && !stop.stop_requested(); ++tick) std::this_thread::sleep_for(100ms);
        if (!stop.stop_requested() && release()) timedOut = true;
    });
    device.WaitIdle();
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        auto* recorder = AgcDriver::Graphics::Recorder::Active();
        if (recorder != nullptr && recorder->Device() == context.device) {
            result.recorded = record(context);
            result.empty = !recorder->Recording();
            result.checked = !result.empty;
            if (result.empty) result.unchecked = "the record step left no open batch to hold on the GPU";
        }
        if (result.checked) {
            recorder->HoldNextSubmit(hold, 1);
            recorder->Submit();
            const auto releasedBefore = AgcDriver::Graphics::DepthSurfacesReleased();
            AgcDriver::Graphics::DepthSurfaceView(context, Target(Plane(unrelated, VK_FORMAT_D16_UNORM)));
            result.released = AgcDriver::Graphics::DepthSurfacesReleased() - releasedBefore;
            auto sentinel = std::make_shared<int>(0);
            watch = sentinel;
            recorder->Keep(std::move(sentinel));
            result.behindHeld = recorder->InFlightBatches() != 0u;
            AgcDriver::Graphics::Recorder::FailNextSubmitsForTest(1);
#ifdef APS5_AGC_ALLOCATION_COUNT
            if (countAllocations != nullptr) BeginAllocationCount_nid_no_patch();
            else if (failAllocationsAfter) FailEveryAllocationAfter_nid_no_patch(*failAllocationsAfter);
#endif
            bool threw = false;
            bool injected = false;
            try {
                recorder->Submit();
            } catch (const std::runtime_error& error) {
                threw = true;
                injected = std::strstr(error.what(), "injected failure") != nullptr;
            } catch (const std::exception&) {
                threw = true;
            }
#ifdef APS5_AGC_ALLOCATION_COUNT
            if (countAllocations != nullptr) *countAllocations = EndAllocationCount_nid_no_patch();
            else if (failAllocationsAfter) StopAllocationFailures_nid_no_patch();
#endif
            AgcDriver::Graphics::Recorder::FailNextSubmitsForTest(0);
            result.discarded = failAllocationsAfter ? threw && !recorder->Recording() : injected;
            result.parked = !watch.expired();
        } else if (!result.empty) {
            result.unchecked = "no active recorder";
        }
    }
    static_cast<void>(release());
    watchdog.request_stop();
    watchdog.join();
    result.waited = timedOut;
    device.WaitIdle();
    if (result.checked) {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        if (auto* recorder = AgcDriver::Graphics::Recorder::Active(); recorder != nullptr && recorder->Device() == context.device) {
            recorder->Sync();
            recorder->FlushDeferredReleases();
        }
        result.drained = watch.expired();
    }
    context.Function<PFN_vkDestroySemaphore>("vkDestroySemaphore")(context.device, hold, nullptr);
    return result;
}

void RequireHeldBatch(const HeldBatchResult& result, const std::string& what) {
    if (!result.checked) {
        skipped.push_back(what + ": " + result.unchecked);
        return;
    }
    if (!result.behindHeld) failures.push_back(what + ": no batch was in flight when the next one was discarded");
    if (!result.discarded) failures.push_back(what + ": the batch after the held one was not discarded by the injected submit failure");
    else if (!result.parked) failures.push_back(what + ": the discarded batch destroyed the objects it kept while the held batch was still pending");
    if (!result.drained) failures.push_back(what + ": the objects kept by the discarded batch outlived the held batch's finish and the deferred releases");
    if (result.waited) failures.push_back(what + ": creating another surface waited for the held batch");
}

void DrawnOwnerDiscardCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane, std::uint8_t* unrelated) {
    const auto owner = Plane(plane, VK_FORMAT_D32_SFLOAT);
    RequireCount(DepthFastClearHarness::Draw(device, shaders, owner, {}), Covered, "a D32 depth surface at its clear value 1.0, tested LESS at 0.5");
    const auto result = DiscardBehindHeldBatch(device, [&](const AgcDriver::Graphics::Context& context) {
        DepthFastClearHarness::Record(device, shaders, owner, {.depthOnly = true});
        const bool drawn = AgcDriver::Graphics::Recorder::Active()->Recording();
        AgcDriver::Graphics::DepthSurfaceView(context, Target(Plane(plane, VK_FORMAT_D16_UNORM)));
        return drawn;
    }, unrelated);
    const std::string what = "a D32 depth surface depth-tested by a depth-only draw and retired by a D16 surface at its plane in a batch then held on the GPU, then released into a discarded batch";
    if (result.empty) failures.push_back(what + ": the draw was not recorded into the batch to hold");
    if (result.checked && !result.recorded) failures.push_back(what + ": the depth-only draw left no open batch before the D16 surface was bound");
    if (result.checked && result.released == 0u) failures.push_back(what + ": the retired surface was not released into the next batch");
    RequireHeldBatch(result, what);
}

void DiscardAllocationFailureCase(AgcDriver::VulkanDevice& device, std::uint8_t* unrelated) {
    const std::string what = "a batch discarded by a failed submit behind a batch held on the GPU, with every allocation from the n-th of the submit on failing";
#ifdef APS5_AGC_ALLOCATION_COUNT
    const auto record = [](const AgcDriver::Graphics::Context&) {
        AgcDriver::Graphics::Recorder::Active()->Keep(std::make_shared<int>(0));
        return true;
    };
    std::size_t allocations = 0;
    const auto clean = DiscardBehindHeldBatch(device, record, unrelated, std::nullopt, &allocations);
    if (!clean.checked) {
        skipped.push_back(what + ": " + clean.unchecked);
        return;
    }
    RequireHeldBatch(clean, what + ", with no allocation failing");
    std::size_t discards = 0;
    for (std::size_t failAfter = 0; failAfter <= allocations; ++failAfter) {
        const auto result = DiscardBehindHeldBatch(device, record, unrelated, failAfter);
        const auto at = what + ", failing from allocation " + std::to_string(failAfter);
        if (!result.checked) {
            failures.push_back(at + ": " + result.unchecked);
            break;
        }
        if (result.waited) failures.push_back(at + ": the discard waited for the held batch");
        if (!result.behindHeld) failures.push_back(at + ": no batch was in flight when the next one was discarded");
        if (!result.drained) failures.push_back(at + ": the objects kept by the discarded batch outlived the held batch's finish and the deferred releases");
        if (!result.discarded) continue;
        ++discards;
        if (!result.parked) failures.push_back(at + ": the discarded batch destroyed the objects it kept while the held batch was still pending");
    }
    if (discards == 0u) failures.push_back(what + ": no failed allocation discarded the batch");
    std::printf("%s: %zu of %zu allocation failures discarded the batch\n", what.c_str(), discards, allocations + 1u);
#else
    static_cast<void>(device);
    static_cast<void>(unrelated);
    skipped.push_back(what + ": the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds");
#endif
}

void PendingBatchFaultCase(AgcDriver::VulkanDevice& device, std::uint8_t* plane, std::uint8_t* unrelated, bool uneven) {
    FillPlane(plane, 0.25f);
    if (uneven) {
        for (std::size_t offset = 0; offset < PlaneBytes; offset += 2u * sizeof(float)) FillDepth(plane + offset, 0.75f);
    }
    const auto result = DiscardBehindHeldBatch(device, [&](const AgcDriver::Graphics::Context& context) { return BindThrowsInjected(context, Target(Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle())), AgcDriver::Graphics::DepthPublicationStage::SeedRecorded); }, unrelated);
    const std::string what = std::string(uneven ? "an uneven" : "a uniform") + " depth surface seed that threw after recording into a batch then held on the GPU";
    if (result.checked && !result.recorded) failures.push_back(what + ": the injected fault did not leave the bind");
    RequireHeldBatch(result, what);
}

void PendingCopySourceCase(AgcDriver::VulkanDevice& device, std::uint8_t* depth, std::uint8_t* stencil, std::uint8_t* otherDepth, std::uint8_t* otherStencil, std::uint8_t* unrelated) {
    const auto source = Target({Address(depth), Address(stencil), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT});
    const auto depthTaker = Target({Address(depth), Address(otherStencil), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT});
    const auto stencilTaker = Target({Address(otherDepth), Address(stencil), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT});
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
        AgcDriver::Graphics::DepthSurfaceView(context, source);
        AgcDriver::Graphics::DepthSurfaceView(context, depthTaker);
    }
    const auto result = DiscardBehindHeldBatch(device, [&](const AgcDriver::Graphics::Context& context) {
        AgcDriver::Graphics::DepthSurfaceView(context, stencilTaker);
        return true;
    }, unrelated);
    const std::string what = "a D32S8 depth surface whose last plane was copied into a batch then held on the GPU";
    if (result.checked && result.released == 0u) failures.push_back(what + ": the surface it was copied from was not released into the next batch");
    RequireHeldBatch(result, what);
}

void RequireStoredRow(const std::uint8_t* plane, const std::uint8_t* reference, const std::string& what) {
    if (std::memcmp(plane, reference, PlaneBytes) != 0) failures.push_back(what + ": guest memory does not hold the row the storage image stored");
}

std::size_t AllocationsUpTo(std::size_t limit, const std::function<void()>& call, bool& failed) {
    failed = false;
#ifdef APS5_AGC_ALLOCATION_COUNT
    BeginAllocationCount_nid_no_patch();
    FailEveryAllocationAfter_nid_no_patch(limit);
#endif
    try {
        call();
    } catch (const std::exception&) {
        failed = true;
    }
    std::size_t counted = 0;
#ifdef APS5_AGC_ALLOCATION_COUNT
    StopAllocationFailures_nid_no_patch();
    counted = EndAllocationCount_nid_no_patch();
#else
    static_cast<void>(limit);
#endif
    return counted;
}

void ReferenceRow(AgcDriver::VulkanDevice& device, std::uint8_t* reference) {
    Fill(reference, VK_FORMAT_D32_SFLOAT);
    StoreRow(device, reference, VK_FORMAT_D32_SFLOAT, 1);
    AgcDriver::Graphics::StorageTexture::FlushPending(Address(reference), PlaneBytes, nullptr, "test");
    device.WaitIdle();
    std::uint32_t changed = 0;
    for (std::size_t offset = 0; offset < PlaneBytes; offset += sizeof(float)) {
        float value = 0.0f;
        std::memcpy(&value, reference + offset, sizeof(value));
        changed += value != 0.25f;
    }
    Require(changed != 0u, "the reference row did not reach guest memory through a clean flush");
}

void ColdFlushFailureCase(AgcDriver::VulkanDevice& device, std::uint8_t* first, std::uint8_t* reference) {
    const std::string what = "three pending R32F storage rows stored by the first flush of the process, with every allocation from the n-th of the flush on failing";
    std::vector<std::vector<std::uint8_t>> filled;
    for (std::uint32_t row = 0; row < 3u; ++row) {
        Fill(first + row * PlaneBytes, VK_FORMAT_D32_SFLOAT);
        filled.emplace_back(first + row * PlaneBytes, first + (row + 1u) * PlaneBytes);
        StoreRow(device, first + row * PlaneBytes, VK_FORMAT_D32_SFLOAT, 1);
    }
    std::size_t storedBeforeFailure = 0;
    const auto flush = [&] { AgcDriver::Graphics::StorageTexture::FlushPending(Address(first), 3u * PlaneBytes, nullptr, "test"); };
    std::size_t aborted = 0;
    std::size_t failAfter = 0;
#ifdef APS5_AGC_ALLOCATION_COUNT
    for (;; ++failAfter) {
        Require(failAfter < 4096u, what + ": the allocation sweep did not end");
        bool failed = false;
        const auto counted = AllocationsUpTo(failAfter, flush, failed);
        device.WaitIdle();
        if (counted < failAfter) break;
        aborted += failed;
        for (std::uint32_t row = 0; row < 3u; ++row) {
            const auto* plane = first + row * PlaneBytes;
            if (!failed || AgcDriver::Graphics::StorageTexture::FindPending(Address(plane), PlaneBytes) != nullptr) continue;
            if (std::memcmp(plane, filled[row].data(), PlaneBytes) == 0) failures.push_back(what + ", failing from allocation " + std::to_string(failAfter) + ": row " + std::to_string(row) + " is neither pending nor stored after the failed flush");
            else ++storedBeforeFailure;
        }
        if (!failed) break;
    }
    if (aborted == 0u) failures.push_back(what + ": no failed allocation left the flush");
#else
    skipped.push_back(what + ": the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds");
#endif
    flush();
    device.WaitIdle();
    ReferenceRow(device, reference);
    for (std::uint32_t row = 0; row < 3u; ++row) RequireStoredRow(first + row * PlaneBytes, reference, what + ", row " + std::to_string(row) + " after a clean flush");
    std::printf("%s: %zu of %zu flushes aborted, %zu rows stored before the failure\n", what.c_str(), aborted, failAfter, storedBeforeFailure);
}

struct InjectedRestoreFault {};

std::vector<std::shared_ptr<AgcDriver::Graphics::StorageTexture>> restoreOthers;
std::size_t restoreMarks = 0;
bool restoreArmed = false;

void MarkOthersThenFail() {
    if (!std::exchange(restoreArmed, false)) return;
    for (std::size_t index = 0; index < restoreMarks; ++index) restoreOthers[index]->MarkDirty();
#ifdef APS5_AGC_ALLOCATION_COUNT
    FailEveryAllocationAfter_nid_no_patch(0);
#endif
    throw InjectedRestoreFault{};
}

void RestoreCapacityCase(AgcDriver::VulkanDevice& device, std::uint8_t* stored, std::uint8_t* others, std::size_t count, const std::uint8_t* reference) {
    const std::string what = "a pending R32F storage row whose flush failed with no allocation left, after other storage images became pending while it was selected";
    for (std::size_t index = 0; index < count; ++index) {
        Fill(others + index * PlaneBytes, VK_FORMAT_D32_SFLOAT);
        StoreRow(device, others + index * PlaneBytes, VK_FORMAT_D32_SFLOAT, 1);
    }
    AgcDriver::Graphics::StorageTexture::FlushPending(Address(others), count * PlaneBytes, nullptr, "test");
    device.WaitIdle();
    for (std::size_t index = 0; index < count; ++index) {
        auto texture = AgcDriver::Graphics::StorageTexture::FindLive(Address(others + index * PlaneBytes), PlaneBytes);
        Require(texture != nullptr, what + ": another row's storage image is not live after its flush");
        restoreOthers.push_back(std::move(texture));
    }
    Fill(stored, VK_FORMAT_D32_SFLOAT);
    StoreRow(device, stored, VK_FORMAT_D32_SFLOAT, 1);
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(MarkOthersThenFail);
    for (std::size_t marks = 0; marks <= count; ++marks) {
        const auto at = what + ", " + std::to_string(marks) + " others pending";
        restoreMarks = marks;
        restoreArmed = true;
        bool threw = false;
        try {
            AgcDriver::Graphics::StorageTexture::FlushPending(Address(stored), PlaneBytes, nullptr, "test");
        } catch (const InjectedRestoreFault&) {
            threw = true;
        }
#ifdef APS5_AGC_ALLOCATION_COUNT
        StopAllocationFailures_nid_no_patch();
#endif
        if (restoreArmed || !threw) failures.push_back(at + ": the fault was not reached or did not leave the flush");
        restoreArmed = false;
        if (AgcDriver::Graphics::StorageTexture::FindPending(Address(stored), PlaneBytes) == nullptr) failures.push_back(at + ": the row is no longer pending after the failed flush");
        AgcDriver::Graphics::StorageTexture::FlushPending(Address(others), count * PlaneBytes, nullptr, "test");
        device.WaitIdle();
    }
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(nullptr);
    restoreOthers.clear();
    AgcDriver::Graphics::StorageTexture::FlushPending(Address(stored), PlaneBytes, nullptr, "test");
    device.WaitIdle();
    RequireStoredRow(stored, reference, what + ", after a clean flush");
    std::printf("%s: restored with 0 to %zu others pending\n", what.c_str(), count);
}

const std::uint8_t* unlockObservedPlane = nullptr;
std::thread::id unlockObserver;
bool unlockObserved = false;
bool pendingAtUnlock = false;
bool armedHeldMutex = false;

void ObservePendingAtUnlock() {
    if (std::this_thread::get_id() != unlockObserver || std::exchange(unlockObserved, true)) return;
    pendingAtUnlock = AgcDriver::Graphics::StorageTexture::FindPending(Address(unlockObservedPlane), PlaneBytes) != nullptr;
}

void ArmUnlockObserver() {
    armedHeldMutex = AgcDriver::GuestMemory::GpuMutex().HeldByThisThread();
    unlockObserver = std::this_thread::get_id();
    unlockObserved = false;
}

void FailedFlushUnlockCase(AgcDriver::VulkanDevice& device, std::uint8_t* plane, const std::uint8_t* reference) {
    const std::string what = "a pending R32F storage row whose flush failed while it held the GPU mutex";
    Fill(plane, VK_FORMAT_D32_SFLOAT);
    StoreRow(device, plane, VK_FORMAT_D32_SFLOAT, 1);
    unlockObservedPlane = plane;
    unlockObserved = true;
    pendingAtUnlock = false;
    AgcDriver::GuestMemory::SetGpuUnlockHook(&ObservePendingAtUnlock);
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(&ArmUnlockObserver);
    AgcDriver::Graphics::StorageTexture::SetFlushFailureForTest(true);
    bool threw = false;
    try {
        AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    AgcDriver::Graphics::StorageTexture::SetFlushFailureForTest(false);
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(nullptr);
    unlockObserver = {};
    { AgcDriver::Graphics::Recorder reinstallUnlockHook(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), false); }
    if (!threw || AgcDriver::Graphics::StorageTexture::TakeFlushFailureForTest() == 0) failures.push_back(what + ": the injected failure was not reached");
    else if (!armedHeldMutex) failures.push_back(what + ": the flush selected the row without holding the GPU mutex");
    else if (!unlockObserved) failures.push_back(what + ": the flush did not give up the GPU mutex");
    else if (!pendingAtUnlock) failures.push_back(what + ": the row was not pending again when the flush gave up the GPU mutex");
    if (AgcDriver::Graphics::StorageTexture::FindPending(Address(plane), PlaneBytes) == nullptr) failures.push_back(what + ": the row is not pending after the failed flush");
    AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
    device.WaitIdle();
    RequireStoredRow(plane, reference, what + ", after a clean flush");
    std::printf("%s: pending again before the flush gave up the GPU mutex\n", what.c_str());
}

thread_local int flushRaceRole = 0;
std::mutex flushRaceMutex;
std::condition_variable flushRaceChanged;
bool flushRaceSelected = false;
bool flushRaceReaderWaiting = false;

void SignalFlushRaceReaderWaiting() {
    if (flushRaceRole != 2) return;
    std::lock_guard lock(flushRaceMutex);
    flushRaceReaderWaiting = true;
    flushRaceChanged.notify_all();
}

bool AwaitFlushRace(std::unique_lock<std::mutex>& lock, const std::function<bool()>& done) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!done()) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        flushRaceChanged.wait_for(lock, std::chrono::milliseconds(1));
    }
    return true;
}

bool GpuMutexContended() {
    return AgcDriver::GuestMemory::GpuMutex().HeldByThisThread() && AgcDriver::GuestMemory::GpuMutex().Waiters() != 0;
}

void HoldFlushRaceSelection() {
    if (flushRaceRole != 1) return;
    std::unique_lock lock(flushRaceMutex);
    flushRaceSelected = true;
    flushRaceChanged.notify_all();
    AwaitFlushRace(lock, [] { return flushRaceReaderWaiting || GpuMutexContended(); });
}

bool flushRaceContended = false;

void HoldFlushRaceSelectionUntilContended() {
    if (flushRaceRole != 1) return;
    std::unique_lock lock(flushRaceMutex);
    flushRaceSelected = true;
    flushRaceChanged.notify_all();
    flushRaceContended = AwaitFlushRace(lock, [] { return flushRaceReaderWaiting && GpuMutexContended(); });
}

void FailedFlushWaiterCase(AgcDriver::VulkanDevice& device, std::uint8_t* plane, const std::uint8_t* reference) {
    const std::string what = "a pending R32F storage row whose flush failed while a flush on another thread waited for it";
    Fill(plane, VK_FORMAT_D32_SFLOAT);
    StoreRow(device, plane, VK_FORMAT_D32_SFLOAT, 1);
    flushRaceSelected = false;
    flushRaceReaderWaiting = false;
    AgcDriver::Graphics::StorageTexture::SetFlushWaitHookForTest(&SignalFlushRaceReaderWaiting);
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(&HoldFlushRaceSelection);
    AgcDriver::Graphics::StorageTexture::SetFlushFailureForTest(true);
    bool flushThrew = false;
    bool readerStarted = false;
    bool readerStored = false;
    bool readerThrew = false;
    std::thread flusher([&] {
        flushRaceRole = 1;
        try {
            AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
        } catch (const std::runtime_error&) {
            flushThrew = true;
        }
    });
    std::thread reader([&] {
        flushRaceRole = 2;
        {
            std::unique_lock lock(flushRaceMutex);
            readerStarted = flushRaceChanged.wait_for(lock, std::chrono::seconds(10), [] { return flushRaceSelected; });
        }
        if (!readerStarted) return;
        try {
            readerStored = AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
        } catch (const std::exception&) {
            readerThrew = true;
        }
    });
    flusher.join();
    reader.join();
    AgcDriver::Graphics::StorageTexture::SetFlushFailureForTest(false);
    AgcDriver::Graphics::StorageTexture::SetFlushWaitHookForTest(nullptr);
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(nullptr);
    const bool pending = AgcDriver::Graphics::StorageTexture::FindPending(Address(plane), PlaneBytes) != nullptr;
    if (!flushThrew || AgcDriver::Graphics::StorageTexture::TakeFlushFailureForTest() == 0) failures.push_back(what + ": the injected failure was not reached");
    else if (!readerStarted) failures.push_back(what + ": the failing flush did not select the row");
    else if (!flushRaceReaderWaiting) failures.push_back(what + ": the second flush did not wait for the failing one");
    else if (readerThrew) failures.push_back(what + ": the second flush threw");
    else if (!readerStored || pending) failures.push_back(what + ": the second flush returned with the row still pending");
    if (pending) AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
    device.WaitIdle();
    RequireStoredRow(plane, reference, what);
    std::printf("%s: stored by the waiting flush\n", what.c_str());
}

bool flushRaceFlusherDone = false;

void HoldFlushRaceWait() {
    if (flushRaceRole != 2) return;
    std::unique_lock lock(flushRaceMutex);
    flushRaceReaderWaiting = true;
    flushRaceChanged.notify_all();
    flushRaceChanged.wait_for(lock, std::chrono::seconds(10), [] { return flushRaceFlusherDone; });
}

void FinishFlushRaceFlusher() {
    {
        std::lock_guard lock(flushRaceMutex);
        flushRaceFlusherDone = true;
    }
    flushRaceChanged.notify_all();
}

void FlushBeforeWaitCase(AgcDriver::VulkanDevice& device, std::uint8_t* plane, const std::uint8_t* reference, bool access, bool failing) {
    const std::string what = std::string("a pending R32F storage row whose flush ") + (failing ? "failed" : "stored it") + " before " + (access ? "a memory access" : "a flush") + " on another thread that found it flushing waited";
    Fill(plane, VK_FORMAT_D32_SFLOAT);
    StoreRow(device, plane, VK_FORMAT_D32_SFLOAT, 1);
    flushRaceSelected = false;
    flushRaceReaderWaiting = false;
    flushRaceFlusherDone = false;
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(&HoldFlushRaceSelection);
    AgcDriver::Graphics::StorageTexture::SetFlushWaitHookForTest(&HoldFlushRaceWait);
    AgcDriver::Graphics::StorageTexture::SetFlushFailureForTest(failing);
    bool flushThrew = false;
    bool readerStarted = false;
    bool readerStored = false;
    bool readerThrew = false;
    std::thread flusher([&] {
        flushRaceRole = 1;
        try {
            AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
        } catch (const std::runtime_error&) {
            flushThrew = true;
        }
        FinishFlushRaceFlusher();
    });
    std::thread reader([&] {
        flushRaceRole = 2;
        {
            std::unique_lock lock(flushRaceMutex);
            readerStarted = flushRaceChanged.wait_for(lock, std::chrono::seconds(10), [] { return flushRaceSelected; });
        }
        if (!readerStarted) return;
        try {
            if (access) AgcDriver::GuestMemory::FlushGpuWrites(Address(plane), PlaneBytes);
            else readerStored = AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
        } catch (const std::exception&) {
            readerThrew = true;
        }
    });
    flusher.join();
    reader.join();
    AgcDriver::Graphics::StorageTexture::SetFlushFailureForTest(false);
    AgcDriver::Graphics::StorageTexture::SetFlushWaitHookForTest(nullptr);
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(nullptr);
    const bool pending = AgcDriver::Graphics::StorageTexture::FindPending(Address(plane), PlaneBytes) != nullptr;
    if (failing && (!flushThrew || AgcDriver::Graphics::StorageTexture::TakeFlushFailureForTest() == 0)) failures.push_back(what + ": the injected failure was not reached");
    else if (!failing && flushThrew) failures.push_back(what + ": the first flush threw");
    else if (!readerStarted) failures.push_back(what + ": the first flush did not select the row");
    else if (!flushRaceReaderWaiting) failures.push_back(what + ": the second thread did not find the row flushing");
    else if (readerThrew) failures.push_back(what + ": the second thread threw");
    else if (pending) failures.push_back(what + ": the second thread returned with the row still pending");
    else if (!access && !readerStored) failures.push_back(what + ": the second flush returned without reporting the store");
    if (pending) AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
    device.WaitIdle();
    RequireStoredRow(plane, reference, what);
    std::printf("%s: %s\n", what.c_str(), failing ? "stored by the thread that found it flushing" : "reported as stored by the thread that found it flushing");
}

void FailedFlushOutsideRangeCase(AgcDriver::VulkanDevice& device, std::uint8_t* plane, bool blocked) {
    const std::string what = std::string("a two-layer R32F storage image with layer 0 pending whose flush failed ") + (blocked ? "while" : "before") + " a flush of layer 1 on another thread that found it flushing waited" + (blocked ? " on the GPU mutex" : "");
    Fill(plane, VK_FORMAT_D32_SFLOAT);
    Fill(plane + PlaneBytes, VK_FORMAT_D32_SFLOAT);
    StoreRow(device, plane, VK_FORMAT_D32_SFLOAT, 2);
    const auto layer = Address(plane) + PlaneBytes;
    AgcDriver::Graphics::StorageTexture::FlushPending(layer, PlaneBytes, nullptr, "test");
    device.WaitIdle();
    const auto pendingIn = [](std::uint64_t address) {
        AgcDriver::Graphics::StorageTexture::AccessClassification classified{};
        AgcDriver::Graphics::StorageTexture::ClassifyAccess(address, PlaneBytes, classified);
        return classified.images != 0;
    };
    Require(pendingIn(Address(plane)) && !pendingIn(layer), what + ": layer 0 alone is not pending before the flush");
    flushRaceSelected = false;
    flushRaceReaderWaiting = false;
    flushRaceFlusherDone = false;
    flushRaceContended = false;
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(blocked ? &HoldFlushRaceSelectionUntilContended : &HoldFlushRaceSelection);
    AgcDriver::Graphics::StorageTexture::SetFlushWaitHookForTest(blocked ? &SignalFlushRaceReaderWaiting : &HoldFlushRaceWait);
    AgcDriver::Graphics::StorageTexture::SetFlushFailureForTest(true);
    bool flushThrew = false;
    bool readerStarted = false;
    bool readerStored = false;
    bool readerThrew = false;
    std::thread flusher([&] {
        flushRaceRole = 1;
        try {
            AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
        } catch (const std::runtime_error&) {
            flushThrew = true;
        }
        FinishFlushRaceFlusher();
    });
    std::thread reader([&] {
        flushRaceRole = 2;
        {
            std::unique_lock lock(flushRaceMutex);
            readerStarted = flushRaceChanged.wait_for(lock, std::chrono::seconds(10), [] { return flushRaceSelected; });
        }
        if (!readerStarted) return;
        try {
            readerStored = AgcDriver::Graphics::StorageTexture::FlushPending(layer, PlaneBytes, nullptr, "test");
        } catch (const std::exception&) {
            readerThrew = true;
        }
    });
    flusher.join();
    reader.join();
    AgcDriver::Graphics::StorageTexture::SetFlushFailureForTest(false);
    AgcDriver::Graphics::StorageTexture::SetFlushWaitHookForTest(nullptr);
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(nullptr);
    if (!flushThrew || AgcDriver::Graphics::StorageTexture::TakeFlushFailureForTest() == 0) failures.push_back(what + ": the injected failure was not reached");
    else if (!readerStarted) failures.push_back(what + ": the failing flush did not select the image");
    else if (!flushRaceReaderWaiting) failures.push_back(what + ": the flush of layer 1 did not find the image flushing");
    else if (blocked && !flushRaceContended) failures.push_back(what + ": the flush of layer 1 did not wait on the GPU mutex");
    else if (readerThrew) failures.push_back(what + ": the flush of layer 1 threw");
    else if (readerStored) failures.push_back(what + ": the flush of layer 1 reported a store although nothing was stored");
    AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), 2u * PlaneBytes, nullptr, "test");
    device.WaitIdle();
    std::printf("%s: no store reported for layer 1\n", what.c_str());
}

std::size_t partialFailAfter = 0;

void FailAllocationsWhileStoring() {
#ifdef APS5_AGC_ALLOCATION_COUNT
    if (flushRaceRole == 1) FailEveryAllocationAfter_nid_no_patch(partialFailAfter);
#endif
}

void StopAllocationFailuresAfterStores() {
#ifdef APS5_AGC_ALLOCATION_COUNT
    if (flushRaceRole == 1) StopAllocationFailures_nid_no_patch();
#endif
}

void PartialFlushFailureWaiterCase(AgcDriver::VulkanDevice& device, std::uint8_t* first, const std::uint8_t* reference, bool layered) {
    const std::string what = layered ? "a pending two-layer R32F storage image whose write-back failed from its n-th allocation on while a flush of layer 0 on another thread waited for it" : "two pending R32F storage rows whose flush failed from its n-th allocation on while a flush of the first row on another thread waited for it";
#ifdef APS5_AGC_ALLOCATION_COUNT
    auto* second = first + PlaneBytes;
    const std::span<const std::uint32_t> rowCode = layered ? std::span<const std::uint32_t>(StoreRowLayerCode) : std::span<const std::uint32_t>(StoreRowCode);
    const auto firstRow = CompileStore(device, StorageView(Address(first), Format32Float, layered ? 2u : 1u), rowCode);
    std::optional<ShaderRecompiler::RecompileResult> secondRow;
    if (!layered) secondRow = CompileStore(device, StorageView(Address(second), Format32Float, 1), rowCode);
    std::size_t partial = 0;
    const auto retiles = AgcDriver::Graphics::StorageTexture::SlabRetiles();
    std::vector<std::uint8_t> stored(reference, reference + PlaneBytes);
    stored.insert(stored.end(), reference, reference + PlaneBytes);
    if (layered) {
        Fill(first, VK_FORMAT_D32_SFLOAT);
        Fill(second, VK_FORMAT_D32_SFLOAT);
        RunStore(device, firstRow, rowCode);
        AgcDriver::Graphics::StorageTexture::FlushPending(Address(first), 2u * PlaneBytes, nullptr, "test");
        device.WaitIdle();
        stored.assign(first, first + 2u * PlaneBytes);
    }
    for (partialFailAfter = 0;; ++partialFailAfter) {
        Require(partialFailAfter < 4096u, what + ": the allocation sweep did not end");
        const auto at = what + ", failing from allocation " + std::to_string(partialFailAfter);
        Fill(first, VK_FORMAT_D32_SFLOAT);
        Fill(second, VK_FORMAT_D32_SFLOAT);
        RunStore(device, firstRow, rowCode);
        if (secondRow) RunStore(device, *secondRow, rowCode);
        flushRaceSelected = false;
        flushRaceReaderWaiting = false;
        flushRaceFlusherDone = false;
        AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(&HoldFlushRaceSelection);
        AgcDriver::Graphics::StorageTexture::SetFlushWaitHookForTest(&HoldFlushRaceWait);
        AgcDriver::Graphics::StorageTexture::SetFlushingHookForTest(&FailAllocationsWhileStoring);
        AgcDriver::Graphics::StorageTexture::SetFlushStoredHookForTest(layered ? &StopAllocationFailuresAfterStores : nullptr);
        bool flushThrew = false;
        bool readerStarted = false;
        bool readerStored = false;
        bool readerThrew = false;
        bool firstOnly = false;
        std::thread flusher([&] {
            flushRaceRole = 1;
            try {
                AgcDriver::Graphics::StorageTexture::FlushPending(Address(first), 2u * PlaneBytes, nullptr, "test");
            } catch (const std::exception&) {
                flushThrew = true;
            }
            StopAllocationFailures_nid_no_patch();
            firstOnly = flushThrew && AgcDriver::Graphics::StorageTexture::FindPending(Address(first), PlaneBytes) == nullptr && AgcDriver::Graphics::StorageTexture::FindPending(Address(second), PlaneBytes) != nullptr;
            FinishFlushRaceFlusher();
        });
        std::thread reader([&] {
            flushRaceRole = 2;
            {
                std::unique_lock lock(flushRaceMutex);
                readerStarted = flushRaceChanged.wait_for(lock, std::chrono::seconds(10), [] { return flushRaceSelected; });
            }
            if (!readerStarted) return;
            try {
                readerStored = AgcDriver::Graphics::StorageTexture::FlushPending(Address(first), PlaneBytes, nullptr, "test");
            } catch (const std::exception&) {
                readerThrew = true;
            }
        });
        flusher.join();
        reader.join();
        AgcDriver::Graphics::StorageTexture::SetFlushStoredHookForTest(nullptr);
        AgcDriver::Graphics::StorageTexture::SetFlushingHookForTest(nullptr);
        AgcDriver::Graphics::StorageTexture::SetFlushWaitHookForTest(nullptr);
        AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(nullptr);
        AgcDriver::Graphics::StorageTexture::AccessClassification classified{};
        AgcDriver::Graphics::StorageTexture::ClassifyAccess(Address(first), PlaneBytes, classified);
        const bool firstPending = classified.images != 0;
        AgcDriver::GuestMemory::FlushGpuWrites(Address(first), 2u * PlaneBytes);
        device.WaitIdle();
        const bool firstLanded = std::memcmp(first, stored.data(), PlaneBytes) == 0;
        bool failed = true;
        if (!readerStarted) failures.push_back(at + ": the flush did not select the rows");
        else if (readerThrew) failures.push_back(at + ": the flush of the first row threw");
        else if (firstPending) failures.push_back(at + ": the flush of the first row returned with it still pending");
        else if (!firstLanded && !readerStored) failures.push_back(at + ": the first row was lost: no longer pending, and a read of guest memory does not see it");
        else if (!readerStored && firstLanded) failures.push_back(at + ": the flush of the first row reported no store although the row was stored");
        else if (readerStored && !firstLanded) failures.push_back(at + ": the flush of the first row reported a store whose row never reached guest memory");
        else failed = false;
        if (firstOnly) ++partial;
        if (failed || !flushThrew) break;
    }
    const auto retiled = AgcDriver::Graphics::StorageTexture::SlabRetiles() - retiles;
    if (!layered && partial == 0) failures.push_back(what + ": no failed allocation stored the first row and left the second pending");
    if (layered && retiled == 0) skipped.push_back(what + ": no window was retiled into a unit-shadow slab, so no failure fell between the retile and the marking of the shadow");
    if (std::memcmp(first, stored.data(), PlaneBytes) != 0) failures.push_back(what + ": guest memory does not hold the first row the storage image stored");
    if (std::memcmp(second, stored.data() + PlaneBytes, PlaneBytes) != 0) failures.push_back(what + ": guest memory does not hold the second row the storage image stored");
    std::printf("%s: %zu failures stored the first row alone, each reported as stored by the waiting flush; %llu windows retiled into unit-shadow slabs\n", what.c_str(), partial, static_cast<unsigned long long>(retiled));
#else
    static_cast<void>(device);
    static_cast<void>(first);
    static_cast<void>(reference);
    static_cast<void>(layered);
    skipped.push_back(what + ": the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds");
#endif
}

void WriteBackFailureSweepCase(AgcDriver::VulkanDevice& device, std::uint8_t* first, std::uint32_t layers, bool unwatched) {
    const auto bytes = layers * PlaneBytes;
    const std::string what = "a pending " + std::to_string(layers) + "-layer R32F storage image " + (unwatched ? "outside the write watch" : "in watched memory") + " whose write-back failed from its n-th allocation on, then took another row over the failed one";
#ifdef APS5_AGC_ALLOCATION_COUNT
    const auto view = StorageView(Address(first), Format32Float, layers);
    const auto row = CompileStore(device, view, StoreRowLayerCode);
    const auto steeperRow = CompileStore(device, view, StoreSteeperRowLayerCode);
    const auto fill = [&] {
        for (std::uint32_t layer = 0; layer < layers; ++layer) Fill(first + layer * PlaneBytes, VK_FORMAT_D32_SFLOAT);
    };
    struct Rewatch {
        std::uint64_t address;
        std::uint64_t end;
        ~Rewatch() {
            if (end != address) AgcDriver::GuestMemory::Rewatch(std::array{std::pair{address, end}});
        }
    } rewatch{Address(first), Address(first) + (unwatched ? bytes : 0)};
    if (unwatched) {
        AgcDriver::GuestMemory::Unwatch(Address(first), bytes);
        Require(!AgcDriver::GuestMemory::Watched(Address(first), bytes), what + ": the image's memory is still watched");
    }
    fill();
    RunStore(device, row, StoreRowLayerCode);
    RunStore(device, steeperRow, StoreSteeperRowLayerCode);
    AgcDriver::Graphics::StorageTexture::FlushPending(Address(first), bytes, nullptr, "test");
    device.WaitIdle();
    const std::vector<std::uint8_t> expected(first, first + bytes);
    const auto retiles = AgcDriver::Graphics::StorageTexture::SlabRetiles();
    std::size_t failed = 0;
    for (partialFailAfter = 0;; ++partialFailAfter) {
        Require(partialFailAfter < 4096u, what + ": the allocation sweep did not end");
        const auto at = what + ", failing from allocation " + std::to_string(partialFailAfter);
        if (!unwatched) fill();
        RunStore(device, row, StoreRowLayerCode);
        flushRaceRole = 1;
        AgcDriver::Graphics::StorageTexture::SetFlushingHookForTest(&FailAllocationsWhileStoring);
        AgcDriver::Graphics::StorageTexture::SetFlushStoredHookForTest(&StopAllocationFailuresAfterStores);
        bool threw = false;
        try {
            AgcDriver::Graphics::StorageTexture::FlushPending(Address(first), bytes, nullptr, "test");
        } catch (const std::exception&) {
            threw = true;
        }
        StopAllocationFailures_nid_no_patch();
        AgcDriver::Graphics::StorageTexture::SetFlushStoredHookForTest(nullptr);
        AgcDriver::Graphics::StorageTexture::SetFlushingHookForTest(nullptr);
        flushRaceRole = 0;
        failed += threw ? 1u : 0u;
        try {
            RunStore(device, steeperRow, StoreSteeperRowLayerCode);
            AgcDriver::GuestMemory::FlushGpuWrites(Address(first), bytes);
            device.WaitIdle();
        } catch (const std::exception& error) {
            failures.push_back(at + ": the next store or flush threw: " + error.what());
            break;
        }
        if (std::memcmp(first, expected.data(), bytes) != 0) {
            failures.push_back(at + ": a read of guest memory does not see the row stored over the failed one");
            break;
        }
        if (!threw) break;
    }
    if (failed == 0) failures.push_back(what + ": no write-back failed");
    const auto retiled = AgcDriver::Graphics::StorageTexture::SlabRetiles() - retiles;
    std::printf("%s: %zu failed write-backs, each followed by a row that reached guest memory; %llu windows retiled into unit-shadow slabs\n", what.c_str(), failed, static_cast<unsigned long long>(retiled));
#else
    static_cast<void>(device);
    static_cast<void>(first);
    static_cast<void>(layers);
    static_cast<void>(unwatched);
    skipped.push_back(what + ": the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds");
#endif
}

void WriteBackDiscardSweepCase(AgcDriver::VulkanDevice& device, std::uint8_t* first, std::size_t slots) {
    constexpr std::uint32_t layers = 2;
    constexpr auto bytes = layers * PlaneBytes;
    const std::string what = "a pending two-layer R32F storage image outside the write watch whose write-back failed from its n-th allocation on and whose batch a failed submit then discarded, then took another row";
#ifdef APS5_AGC_ALLOCATION_COUNT
    struct Rewatch {
        std::uint64_t address;
        std::uint64_t end;
        ~Rewatch() { AgcDriver::GuestMemory::Rewatch(std::array{std::pair{address, end}}); }
    } rewatch{Address(first), Address(first) + slots * bytes};
    AgcDriver::GuestMemory::Unwatch(Address(first), slots * bytes);
    Require(!AgcDriver::GuestMemory::Watched(Address(first), slots * bytes), what + ": the images' memory is still watched");
    const auto fill = [](std::uint8_t* at) {
        for (std::uint32_t layer = 0; layer < layers; ++layer) Fill(at + layer * PlaneBytes, VK_FORMAT_D32_SFLOAT);
    };
    fill(first);
    StoreRow(device, first, VK_FORMAT_D32_SFLOAT, layers);
    Store(device, StorageView(Address(first), Format32Float, layers), StoreSteeperRowLayerCode);
    AgcDriver::Graphics::StorageTexture::FlushPending(Address(first), bytes, nullptr, "test");
    device.WaitIdle();
    const std::vector<std::uint8_t> expected(first, first + bytes);
    std::size_t failed = 0;
    std::size_t discarded = 0;
    for (partialFailAfter = 0;; ++partialFailAfter) {
        Require(partialFailAfter + 1u < slots, what + ": the allocation sweep did not end within its images");
        const auto at = what + ", failing from allocation " + std::to_string(partialFailAfter);
        auto* image = first + (partialFailAfter + 1u) * bytes;
        const auto view = StorageView(Address(image), Format32Float, layers);
        const auto row = CompileStore(device, view, StoreRowLayerCode);
        const auto steeperRow = CompileStore(device, view, StoreSteeperRowLayerCode);
        fill(image);
        RunStore(device, row, StoreRowLayerCode);
        flushRaceRole = 1;
        AgcDriver::Graphics::StorageTexture::SetFlushingHookForTest(&FailAllocationsWhileStoring);
        AgcDriver::Graphics::StorageTexture::SetFlushStoredHookForTest(&StopAllocationFailuresAfterStores);
        bool threw = false;
        try {
            AgcDriver::Graphics::StorageTexture::FlushPending(Address(image), bytes, nullptr, "test");
        } catch (const std::exception&) {
            threw = true;
        }
        StopAllocationFailures_nid_no_patch();
        AgcDriver::Graphics::StorageTexture::SetFlushStoredHookForTest(nullptr);
        AgcDriver::Graphics::StorageTexture::SetFlushingHookForTest(nullptr);
        flushRaceRole = 0;
        failed += threw ? 1u : 0u;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            auto* recorder = AgcDriver::Graphics::Recorder::Active();
            if (recorder != nullptr && recorder->Recording()) {
                AgcDriver::Graphics::Recorder::FailNextSubmitsForTest(1);
                try {
                    recorder->Submit();
                } catch (const std::exception& error) {
                    discarded += std::strstr(error.what(), "injected failure") != nullptr && !recorder->Recording() ? 1u : 0u;
                }
                AgcDriver::Graphics::Recorder::FailNextSubmitsForTest(0);
            }
        }
        try {
            RunStore(device, steeperRow, StoreSteeperRowLayerCode);
            AgcDriver::GuestMemory::FlushGpuWrites(Address(image), bytes);
            device.WaitIdle();
            if (std::memcmp(image, expected.data(), bytes) != 0) failures.push_back(at + ": a read of guest memory does not see the row stored after the discarded write-back");
        } catch (const std::exception& error) {
            failures.push_back(at + ": the next store or flush threw: " + error.what());
        }
        if (!threw) break;
    }
    if (failed == 0) failures.push_back(what + ": no write-back failed");
    if (discarded == 0) failures.push_back(what + ": no batch was discarded");
    std::printf("%s: %zu failed write-backs, %zu discarded batches, each followed by a row that reached guest memory\n", what.c_str(), failed, discarded);
#else
    static_cast<void>(device);
    static_cast<void>(first);
    static_cast<void>(slots);
    skipped.push_back(what + ": the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds");
#endif
}

void HoldFlushRaceSelectionThenFail() {
    if (flushRaceRole != 1) return;
    {
        std::unique_lock lock(flushRaceMutex);
        flushRaceSelected = true;
        flushRaceChanged.notify_all();
        AwaitFlushRace(lock, [] { return flushRaceReaderWaiting || GpuMutexContended(); });
    }
    AgcDriver::Graphics::StorageTexture::SetFlushFailureForTest(true);
}

void FailedFlushBesideCase(AgcDriver::VulkanDevice& device, std::uint8_t* first, const std::uint8_t* reference, bool kept) {
    auto* second = first + PlaneBytes;
    const std::string what = std::string("a pending R32F storage row whose flush failed while ") + (kept ? "a memory access over it kept the CPU-written row beside it" : "a flush on another thread stored the row beside it");
    Fill(first, VK_FORMAT_D32_SFLOAT);
    StoreRow(device, first, VK_FORMAT_D32_SFLOAT, 1);
    Fill(second, VK_FORMAT_D32_SFLOAT);
    StoreRow(device, second, VK_FORMAT_D32_SFLOAT, 1);
    if (kept) *reinterpret_cast<volatile std::uint32_t*>(first) = 0x3f800000u;
    flushRaceSelected = false;
    flushRaceReaderWaiting = false;
    flushRaceFlusherDone = false;
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(&HoldFlushRaceSelectionThenFail);
    AgcDriver::Graphics::StorageTexture::SetFlushWaitHookForTest(&HoldFlushRaceWait);
    bool flushThrew = false;
    bool readerStarted = false;
    bool readerStored = false;
    bool readerThrew = false;
    std::thread flusher([&] {
        flushRaceRole = 1;
        try {
            AgcDriver::Graphics::StorageTexture::FlushPending(Address(second), PlaneBytes, nullptr, "test");
        } catch (const std::runtime_error&) {
            flushThrew = true;
        }
        FinishFlushRaceFlusher();
    });
    std::thread reader([&] {
        flushRaceRole = 2;
        {
            std::unique_lock lock(flushRaceMutex);
            readerStarted = flushRaceChanged.wait_for(lock, std::chrono::seconds(10), [] { return flushRaceSelected; });
        }
        if (!readerStarted) return;
        try {
            if (kept) AgcDriver::GuestMemory::FlushGpuWrites(Address(first), 2 * PlaneBytes);
            else readerStored = AgcDriver::Graphics::StorageTexture::FlushPending(Address(first), 2 * PlaneBytes, nullptr, "test");
        } catch (const std::exception&) {
            readerThrew = true;
        }
    });
    flusher.join();
    reader.join();
    AgcDriver::Graphics::StorageTexture::SetFlushFailureForTest(false);
    AgcDriver::Graphics::StorageTexture::SetFlushWaitHookForTest(nullptr);
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(nullptr);
    const bool pending = AgcDriver::Graphics::StorageTexture::FindPending(Address(second), PlaneBytes) != nullptr;
    if (!flushThrew || AgcDriver::Graphics::StorageTexture::TakeFlushFailureForTest() == 0) failures.push_back(what + ": the injected failure was not reached");
    else if (!readerStarted) failures.push_back(what + ": the failing flush did not select its row");
    else if (readerThrew) failures.push_back(what + ": the second thread threw");
    else if ((!kept && !readerStored) || pending) failures.push_back(what + ": the second thread returned with the failed row still pending");
    if (pending) AgcDriver::Graphics::StorageTexture::FlushPending(Address(second), PlaneBytes, nullptr, "test");
    AgcDriver::Graphics::StorageTexture::FlushPending(Address(first), PlaneBytes, nullptr, "test");
    device.WaitIdle();
    RequireStoredRow(second, reference, what);
    std::printf("%s: the failed row was stored by the second thread\n", what.c_str());
}

std::uint8_t* reselectedPlane = nullptr;
bool reselectStarted = false;
bool reselectHeld = false;
bool checkerGo = false;
bool checkerWaiting = false;
bool checkerReturned = false;

void ReselectAtFailedUnlock() {
    if (flushRaceRole == 3) {
        {
            std::lock_guard lock(flushRaceMutex);
            checkerWaiting = true;
        }
        flushRaceChanged.notify_all();
        return;
    }
    if (flushRaceRole != 1 || !flushRaceSelected || reselectStarted || AgcDriver::Graphics::StorageTexture::FindPending(Address(reselectedPlane), PlaneBytes) == nullptr) return;
    std::unique_lock lock(flushRaceMutex);
    reselectStarted = true;
    flushRaceChanged.notify_all();
    flushRaceChanged.wait_for(lock, std::chrono::seconds(10), [] { return reselectHeld; });
}

void HoldReselection() {
    if (flushRaceRole == 1) {
        std::lock_guard lock(flushRaceMutex);
        flushRaceSelected = true;
        return;
    }
    if (flushRaceRole != 2) return;
    std::unique_lock lock(flushRaceMutex);
    reselectHeld = true;
    flushRaceChanged.notify_all();
    flushRaceChanged.wait_for(lock, std::chrono::seconds(10), [] { return flushRaceFlusherDone; });
    checkerGo = true;
    flushRaceChanged.notify_all();
    AwaitFlushRace(lock, [] { return checkerWaiting || checkerReturned || GpuMutexContended(); });
}

bool nestedAccessDone = false;

void HoldFlushForNestedAccess() {
    if (flushRaceRole != 1) return;
    std::unique_lock lock(flushRaceMutex);
    flushRaceSelected = true;
    flushRaceChanged.notify_all();
    AwaitFlushRace(lock, [] { return nestedAccessDone || GpuMutexContended(); });
}

void NestedAccessDuringFlushCase(AgcDriver::VulkanDevice& device, std::uint8_t* plane, const std::uint8_t* reference) {
    const std::string what = "a pending R32F storage row read by a memory access holding the GPU mutex while a flush on another thread stored it";
    Fill(plane, VK_FORMAT_D32_SFLOAT);
    StoreRow(device, plane, VK_FORMAT_D32_SFLOAT, 1);
    flushRaceSelected = false;
    nestedAccessDone = false;
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(&HoldFlushForNestedAccess);
    bool flushThrew = false;
    bool readerStarted = false;
    bool readStored = false;
    bool readerThrew = false;
    std::thread flusher([&] {
        flushRaceRole = 1;
        try {
            AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
        } catch (const std::exception&) {
            flushThrew = true;
        }
    });
    std::thread reader([&] {
        flushRaceRole = 2;
        {
            std::unique_lock lock(flushRaceMutex);
            readerStarted = flushRaceChanged.wait_for(lock, std::chrono::seconds(10), [] { return flushRaceSelected; });
        }
        if (readerStarted) {
            try {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                AgcDriver::GuestMemory::FlushGpuWrites(Address(plane), PlaneBytes);
                readStored = std::memcmp(plane, reference, PlaneBytes) == 0;
            } catch (const std::exception&) {
                readerThrew = true;
            }
        }
        {
            std::lock_guard lock(flushRaceMutex);
            nestedAccessDone = true;
        }
        flushRaceChanged.notify_all();
    });
    flusher.join();
    reader.join();
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(nullptr);
    if (!readerStarted) failures.push_back(what + ": the flush did not select the row");
    else if (flushThrew || readerThrew) failures.push_back(what + ": the flush or the access threw");
    else if (!readStored) failures.push_back(what + ": the access read the row before the flush stored it");
    device.WaitIdle();
    RequireStoredRow(plane, reference, what);
    std::printf("%s: the access read the stored row\n", what.c_str());
}

void KeptAccessBesideFlushCase(AgcDriver::VulkanDevice& device, std::uint8_t* kept, std::uint8_t* other, const std::uint8_t* reference) {
    const std::string what = "a memory access whose CPU-written row stays pending while a flush on another thread stores a row elsewhere";
    Fill(kept, VK_FORMAT_D32_SFLOAT);
    StoreRow(device, kept, VK_FORMAT_D32_SFLOAT, 1);
    Fill(other, VK_FORMAT_D32_SFLOAT);
    StoreRow(device, other, VK_FORMAT_D32_SFLOAT, 1);
    *reinterpret_cast<volatile std::uint32_t*>(kept) = 0x3f800000u;
    flushRaceSelected = false;
    flushRaceReaderWaiting = false;
    flushRaceFlusherDone = false;
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(&HoldFlushRaceSelection);
    AgcDriver::Graphics::StorageTexture::SetFlushWaitHookForTest(&HoldFlushRaceWait);
    bool flushThrew = false;
    bool readerStarted = false;
    bool readerThrew = false;
    std::uint64_t retries = 0;
    std::thread flusher([&] {
        flushRaceRole = 1;
        try {
            AgcDriver::Graphics::StorageTexture::FlushPending(Address(other), PlaneBytes, nullptr, "test");
        } catch (const std::exception&) {
            flushThrew = true;
        }
        FinishFlushRaceFlusher();
    });
    std::thread reader([&] {
        flushRaceRole = 2;
        {
            std::unique_lock lock(flushRaceMutex);
            readerStarted = flushRaceChanged.wait_for(lock, std::chrono::seconds(10), [] { return flushRaceSelected; });
        }
        if (!readerStarted) return;
        const auto before = AgcDriver::Graphics::Recorder::ThreadHookRetries();
        try {
            AgcDriver::GuestMemory::FlushGpuWrites(Address(kept), PlaneBytes);
        } catch (const std::exception&) {
            readerThrew = true;
        }
        retries = AgcDriver::Graphics::Recorder::ThreadHookRetries() - before;
    });
    flusher.join();
    reader.join();
    AgcDriver::Graphics::StorageTexture::SetFlushWaitHookForTest(nullptr);
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(nullptr);
    if (!readerStarted) failures.push_back(what + ": the flush did not select its row");
    else if (flushThrew || readerThrew) failures.push_back(what + ": the flush or the access threw");
    else if (retries != 0) failures.push_back(what + ": the access classified its range again " + std::to_string(retries) + " times after a flush that put nothing back");
    AgcDriver::Graphics::StorageTexture::FlushPending(Address(kept), PlaneBytes, nullptr, "test");
    device.WaitIdle();
    RequireStoredRow(other, reference, what);
    std::printf("%s: classified once\n", what.c_str());
}

void PartialFlushWaiterCase(AgcDriver::VulkanDevice& device, std::uint8_t* plane) {
    const std::string what = "a two-layer R32F storage image whose flush of layer 0 left layer 1 pending while a memory access over layer 1 on another thread waited for it";
    Fill(plane, VK_FORMAT_D32_SFLOAT);
    Fill(plane + PlaneBytes, VK_FORMAT_D32_SFLOAT);
    StoreRow(device, plane, VK_FORMAT_D32_SFLOAT, 2);
    Store(device, StorageView(Address(plane), Format32Float, 2), StoreRowSecondLayerCode);
    const auto layer = Address(plane) + PlaneBytes;
    const auto layerPending = [layer] {
        AgcDriver::Graphics::StorageTexture::AccessClassification classified{};
        AgcDriver::Graphics::StorageTexture::ClassifyAccess(layer, PlaneBytes, classified);
        return classified.images != 0;
    };
    Require(layerPending(), what + ": layer 1 is not pending before the flush");
    flushRaceSelected = false;
    flushRaceReaderWaiting = false;
    AgcDriver::Graphics::StorageTexture::SetFlushWaitHookForTest(&SignalFlushRaceReaderWaiting);
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(&HoldFlushRaceSelection);
    bool flushThrew = false;
    bool readerStarted = false;
    bool readerThrew = false;
    bool leftPending = false;
    std::thread flusher([&] {
        flushRaceRole = 1;
        try {
            AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
        } catch (const std::exception&) {
            flushThrew = true;
        }
    });
    std::thread reader([&] {
        flushRaceRole = 2;
        {
            std::unique_lock lock(flushRaceMutex);
            readerStarted = flushRaceChanged.wait_for(lock, std::chrono::seconds(10), [] { return flushRaceSelected; });
        }
        if (!readerStarted) return;
        try {
            AgcDriver::GuestMemory::FlushGpuWrites(layer, PlaneBytes);
            leftPending = layerPending();
        } catch (const std::exception&) {
            readerThrew = true;
        }
    });
    flusher.join();
    reader.join();
    AgcDriver::Graphics::StorageTexture::SetFlushWaitHookForTest(nullptr);
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(nullptr);
    if (!readerStarted) failures.push_back(what + ": the flush did not select the image");
    else if (flushThrew || readerThrew) failures.push_back(what + ": the flush or the access threw");
    else if (!flushRaceReaderWaiting) failures.push_back(what + ": the access did not wait for the flush");
    else if (leftPending) failures.push_back(what + ": the access returned with layer 1 still pending");
    AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), 2u * PlaneBytes, nullptr, "test");
    device.WaitIdle();
    std::printf("%s: layer 1 stored before the access returned\n", what.c_str());
}

void LostFlushRaceCase(AgcDriver::VulkanDevice& device, std::uint8_t* plane, const std::uint8_t* reference) {
    const std::string what = "a pending R32F storage row selected by flushes on two threads while a third held the GPU mutex";
    Fill(plane, VK_FORMAT_D32_SFLOAT);
    StoreRow(device, plane, VK_FORMAT_D32_SFLOAT, 1);
    std::array<bool, 2> stored{};
    std::atomic<bool> threw{false};
    std::vector<std::thread> flushers;
    bool blocked = false;
    const auto reselectsBefore = AgcDriver::Graphics::StorageTexture::FlushReselectWaitsForTest();
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        for (std::size_t index = 0; index < stored.size(); ++index) {
            flushers.emplace_back([&, index] {
                try {
                    stored[index] = AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
                } catch (const std::exception&) {
                    threw = true;
                }
            });
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!(blocked = AgcDriver::Graphics::StorageTexture::FlushReselectWaitsForTest() - reselectsBefore >= stored.size()) && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    for (auto& flusher : flushers) flusher.join();
    if (!blocked) failures.push_back(what + ": the flushes did not both wait for the GPU mutex");
    else if (threw) failures.push_back(what + ": a flush threw");
    else if (!stored[0] || !stored[1]) failures.push_back(what + ": the flush that lost the row to the other returned without a store");
    device.WaitIdle();
    RequireStoredRow(plane, reference, what);
    std::printf("%s: both flushes reported the store\n", what.c_str());
}

bool thirdCheckReached = false;
bool thirdFlushSelected = false;
bool thirdReaderWaiting = false;

void SignalThirdReaderWaiting() {
    if (flushRaceRole != 2) return;
    {
        std::lock_guard lock(flushRaceMutex);
        flushRaceReaderWaiting = true;
        thirdReaderWaiting = thirdCheckReached;
    }
    flushRaceChanged.notify_all();
}

void HoldPendingAgainCheck() {
    if (flushRaceRole != 2 || thirdCheckReached) return;
    std::unique_lock lock(flushRaceMutex);
    thirdCheckReached = true;
    flushRaceChanged.notify_all();
    flushRaceChanged.wait_for(lock, std::chrono::seconds(10), [] { return thirdFlushSelected; });
}

void HoldThirdFlushSelection() {
    if (flushRaceRole == 1) {
        HoldFlushRaceSelection();
        return;
    }
    if (flushRaceRole != 3) return;
    {
        std::unique_lock lock(flushRaceMutex);
        thirdFlushSelected = true;
        flushRaceChanged.notify_all();
        AwaitFlushRace(lock, [] { return thirdReaderWaiting; });
    }
    AgcDriver::Graphics::StorageTexture::SetFlushFailureForTest(true);
}

void ThirdFlusherCase(AgcDriver::VulkanDevice& device, std::uint8_t* plane, const std::uint8_t* reference) {
    const std::string what = "a pending R32F storage row written again and selected by a third flush that failed after a memory access waiting for the first flush rechecked it";
    Fill(plane, VK_FORMAT_D32_SFLOAT);
    StoreRow(device, plane, VK_FORMAT_D32_SFLOAT, 1);
    flushRaceSelected = false;
    flushRaceReaderWaiting = false;
    thirdCheckReached = false;
    thirdFlushSelected = false;
    thirdReaderWaiting = false;
    AgcDriver::Graphics::StorageTexture::SetFlushWaitHookForTest(&SignalThirdReaderWaiting);
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(&HoldThirdFlushSelection);
    AgcDriver::Graphics::StorageTexture::SetPendingAgainCheckHookForTest(&HoldPendingAgainCheck);
    bool flushThrew = false;
    bool readerStarted = false;
    bool readerThrew = false;
    bool checkReached = false;
    bool thirdThrew = false;
    bool leftPending = false;
    std::uint64_t retries = 0;
    std::thread flusher([&] {
        flushRaceRole = 1;
        try {
            AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
        } catch (const std::exception&) {
            flushThrew = true;
        }
    });
    std::thread reader([&] {
        flushRaceRole = 2;
        {
            std::unique_lock lock(flushRaceMutex);
            readerStarted = flushRaceChanged.wait_for(lock, std::chrono::seconds(10), [] { return flushRaceSelected; });
        }
        if (!readerStarted) return;
        try {
            const auto before = AgcDriver::Graphics::Recorder::ThreadHookRetries();
            AgcDriver::GuestMemory::FlushGpuWrites(Address(plane), PlaneBytes);
            retries = AgcDriver::Graphics::Recorder::ThreadHookRetries() - before;
            leftPending = AgcDriver::Graphics::StorageTexture::FindPending(Address(plane), PlaneBytes) != nullptr;
        } catch (const std::exception&) {
            readerThrew = true;
        }
    });
    flusher.join();
    {
        std::unique_lock lock(flushRaceMutex);
        checkReached = flushRaceChanged.wait_for(lock, std::chrono::seconds(10), [] { return thirdCheckReached; });
    }
    std::thread third;
    if (checkReached) {
        StoreRow(device, plane, VK_FORMAT_D32_SFLOAT, 1);
        third = std::thread([&] {
            flushRaceRole = 3;
            try {
                AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
            } catch (const std::runtime_error&) {
                thirdThrew = true;
            }
        });
    }
    reader.join();
    if (third.joinable()) third.join();
    AgcDriver::Graphics::StorageTexture::SetFlushFailureForTest(false);
    AgcDriver::Graphics::StorageTexture::SetPendingAgainCheckHookForTest(nullptr);
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(nullptr);
    AgcDriver::Graphics::StorageTexture::SetFlushWaitHookForTest(nullptr);
    if (!readerStarted) failures.push_back(what + ": the first flush did not select the row");
    else if (flushThrew || readerThrew) failures.push_back(what + ": the first flush or the access threw");
    else if (!flushRaceReaderWaiting) failures.push_back(what + ": the access did not wait for the first flush");
    else if (!checkReached) failures.push_back(what + ": the access did not check for results pending again");
    else if (!thirdFlushSelected) failures.push_back(what + ": the third flush did not select the row");
    else if (!thirdThrew || AgcDriver::Graphics::StorageTexture::TakeFlushFailureForTest() == 0) failures.push_back(what + ": the injected failure of the third flush was not reached");
    else if (leftPending) failures.push_back(what + ": the access returned with the row still pending");
    else if (retries == 0) failures.push_back(what + ": the access did not check again after the third flush");
    if (AgcDriver::Graphics::StorageTexture::FindPending(Address(plane), PlaneBytes) != nullptr) AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
    device.WaitIdle();
    RequireStoredRow(plane, reference, what);
    std::printf("%s: stored before the access returned after %llu rechecks\n", what.c_str(), static_cast<unsigned long long>(retries));
}

void FailedFlushReselectedCase(AgcDriver::VulkanDevice& device, std::uint8_t* plane, const std::uint8_t* reference) {
    const std::string what = "a pending R32F storage row whose failed flush was selected again on another thread before the failed one let go of it";
    Fill(plane, VK_FORMAT_D32_SFLOAT);
    StoreRow(device, plane, VK_FORMAT_D32_SFLOAT, 1);
    reselectedPlane = plane;
    flushRaceSelected = false;
    flushRaceFlusherDone = false;
    reselectStarted = false;
    reselectHeld = false;
    checkerGo = false;
    checkerWaiting = false;
    checkerReturned = false;
    AgcDriver::GuestMemory::SetGpuUnlockHook(&ReselectAtFailedUnlock);
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(&HoldReselection);
    AgcDriver::Graphics::StorageTexture::SetFlushFailureForTest(true);
    bool flushThrew = false;
    bool reselectStored = false;
    bool reselectThrew = false;
    bool checkerStarted = false;
    bool checkerStored = false;
    bool checkerThrew = false;
    bool checkerEarly = false;
    std::thread flusher([&] {
        flushRaceRole = 1;
        try {
            AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
        } catch (const std::runtime_error&) {
            flushThrew = true;
        }
        FinishFlushRaceFlusher();
    });
    std::thread reselector([&] {
        flushRaceRole = 2;
        {
            std::unique_lock lock(flushRaceMutex);
            if (!flushRaceChanged.wait_for(lock, std::chrono::seconds(10), [] { return reselectStarted; })) return;
        }
        try {
            reselectStored = AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
        } catch (const std::exception&) {
            reselectThrew = true;
        }
    });
    std::thread checker([&] {
        flushRaceRole = 3;
        {
            std::unique_lock lock(flushRaceMutex);
            checkerStarted = flushRaceChanged.wait_for(lock, std::chrono::seconds(15), [] { return checkerGo; });
        }
        if (!checkerStarted) return;
        try {
            checkerStored = AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
        } catch (const std::exception&) {
            checkerThrew = true;
        }
        {
            std::lock_guard lock(flushRaceMutex);
            checkerEarly = !checkerWaiting;
            checkerReturned = true;
        }
        flushRaceChanged.notify_all();
    });
    flusher.join();
    reselector.join();
    checker.join();
    AgcDriver::Graphics::StorageTexture::SetFlushFailureForTest(false);
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(nullptr);
    { AgcDriver::Graphics::Recorder reinstallUnlockHook(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), false); }
    const bool pending = AgcDriver::Graphics::StorageTexture::FindPending(Address(plane), PlaneBytes) != nullptr;
    if (!flushThrew || AgcDriver::Graphics::StorageTexture::TakeFlushFailureForTest() == 0) failures.push_back(what + ": the injected failure was not reached");
    else if (!reselectStarted) failures.push_back(what + ": the failed flush did not put the row back before it gave up the GPU mutex");
    else if (!reselectHeld) failures.push_back(what + ": the second flush did not select the row again");
    else if (!checkerStarted) failures.push_back(what + ": the third flush did not start");
    else if (reselectThrew || checkerThrew) failures.push_back(what + ": a later flush threw");
    else if (checkerEarly) failures.push_back(what + ": the third flush returned without waiting for the second one that still stored the row");
    else if (!reselectStored || !checkerStored || pending) failures.push_back(what + ": the row was not stored by the later flushes");
    if (pending) AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
    device.WaitIdle();
    RequireStoredRow(plane, reference, what);
    std::printf("%s: the third flush waited for the second\n", what.c_str());
}

void SyncFailureCase(AgcDriver::VulkanDevice& device, std::uint8_t* plane) {
    const std::string what = "a mirrored 64x32 D32 depth surface whose sync of a CPU write failed, bound again";
    if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(Address(plane), PlaneBytes)) {
        skipped.push_back(what + ": the plane is not write-watched here");
        return;
    }
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const auto target = Target(Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle()));
    const auto bind = [&] {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::DepthSurfaceView(context, target);
    };
    const auto requireDepth = [&](float depth, const std::string& at) {
        try {
            bind();
        } catch (const std::exception& error) {
            failures.push_back(at + ": the bind again threw: " + error.what());
            return;
        }
        const auto texels = ReadDepthImage(device, target);
        const auto bits = std::bit_cast<std::uint32_t>(depth);
        const auto wrong = static_cast<std::size_t>(std::count_if(texels.begin(), texels.end(), [bits](std::uint32_t texel) { return texel != bits; }));
        if (wrong != 0u) failures.push_back(at + ", read back from the depth image: " + std::to_string(wrong) + " of " + std::to_string(texels.size()) + " texels do not hold the CPU's last depth " + std::to_string(depth));
    };
    FillPlane(plane, 0.25f);
    requireDepth(0.25f, what + ", first bind");
#ifdef APS5_AGC_ALLOCATION_COUNT
    std::size_t aborted = 0;
    std::size_t failAfter = 0;
    for (;; ++failAfter) {
        Require(failAfter < 4096u, what + ": the allocation sweep did not end");
        if (!AgcDriver::GuestMemory::Watched(Address(plane), PlaneBytes)) {
            skipped.push_back(what + ", from allocation " + std::to_string(failAfter) + ": the mirror's host import took the plane out of write tracking");
            break;
        }
        const float depth = failAfter % 2u == 0u ? 0.75f : 0.25f;
        FillPlane(plane, depth);
        bool failed = false;
        const auto counted = AllocationsUpTo(failAfter, bind, failed);
        aborted += failed;
        requireDepth(depth, what + ", failing from allocation " + std::to_string(failAfter));
        if (counted < failAfter) break;
    }
    if (aborted == 0u) failures.push_back(what + ": no failed allocation left the bind");
    std::printf("%s: %zu of %zu binds aborted\n", what.c_str(), aborted, failAfter + 1u);
#else
    skipped.push_back(what + ", failing at each allocation: the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds");
#endif
    device.WaitIdle();
    AgcDriver::Graphics::ClearDepthSurfaces(context.device);
}

void PendingMirrorSyncFailureCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane) {
    const std::string what = "a mirrored 192x136 D32 depth surface with GPU depth 0.25 pending in unit 0 of its mirror, whose sync of a CPU write to unit 3 failed, bound again";
    if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(Address(plane), 4u * PlaneBytes)) {
        skipped.push_back(what + ": the plane is not write-watched here");
        return;
    }
    constexpr std::uint32_t writtenUnit = 3;
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const auto surface = Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle());
    const auto target = Target(surface, PatternExtent);
    for (std::uint32_t block = 0; block < 4u; ++block) FillPlane(plane + block * PlaneBytes, 0.75f);
    RequireCount(DepthFastClearHarness::Draw(device, shaders, surface, {.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.25f, .maxDepth = 0.25f}, PatternExtent, PatternPixels), PatternTexels, what + ": the draw writing depth 0.25");
    flushFaultArmed = true;
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(FaultWhenFlushSelected);
    bool threw = false;
    try {
        static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(Address(plane), PlaneBytes));
    } catch (const std::runtime_error& error) {
        threw = std::string(error.what()).find("injected flush fault") != std::string::npos;
    }
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(nullptr);
    Require(!flushFaultArmed && threw, what + ": the store of unit 0 did not fail once its flush selected the mirror");
    Require(AgcDriver::Graphics::StorageTexture::FindPending(Address(plane), PlaneBytes) != nullptr, what + ": unit 0 is not pending in the mirror after its failed store");
    const auto bind = [&] {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::DepthSurfaceView(context, target);
    };
    const auto requireDepth = [&](float depth, const std::string& at) {
        try {
            bind();
        } catch (const std::exception& error) {
            failures.push_back(at + ": the bind again threw: " + error.what());
            return;
        }
        const auto texels = ReadDepthImage(device, target);
        const auto written = std::bit_cast<std::uint32_t>(depth);
        const auto drawn = std::bit_cast<std::uint32_t>(0.25f);
        std::size_t wrongWritten = 0;
        std::size_t wrongDrawn = 0;
        for (std::uint32_t y = 0; y < PatternExtent.height; ++y) {
            for (std::uint32_t x = 0; x < PatternExtent.width; ++x) {
                const auto texel = texels[static_cast<std::size_t>(y) * PatternExtent.width + x];
                if (TexelOffset(x, y) / PlaneBytes == writtenUnit) wrongWritten += texel != written;
                else wrongDrawn += texel != drawn;
            }
        }
        if (wrongWritten != 0u) failures.push_back(at + ", read back from the depth image: " + std::to_string(wrongWritten) + " texels of unit 3 do not hold the CPU's last depth " + std::to_string(depth));
        if (wrongDrawn != 0u) failures.push_back(at + ", read back from the depth image: " + std::to_string(wrongDrawn) + " texels outside unit 3 do not hold the drawn depth 0.25");
    };
#ifdef APS5_AGC_ALLOCATION_COUNT
    std::size_t aborted = 0;
    std::size_t kept = 0;
    std::size_t failAfter = 0;
    for (;; ++failAfter) {
        Require(failAfter < 4096u, what + ": the allocation sweep did not end");
        if (!AgcDriver::GuestMemory::Watched(Address(plane), 4u * PlaneBytes)) {
            skipped.push_back(what + ", from allocation " + std::to_string(failAfter) + ": the mirror's host import took the plane out of write tracking");
            break;
        }
        const float depth = failAfter % 2u == 0u ? 0.5f : 0.125f;
        FillPlane(plane + writtenUnit * PlaneBytes, depth);
        bool failed = false;
        const auto counted = AllocationsUpTo(failAfter, bind, failed);
        aborted += failed;
        kept += failed && AgcDriver::Graphics::StorageTexture::FindPending(Address(plane), PlaneBytes) != nullptr;
        requireDepth(depth, what + ", failing from allocation " + std::to_string(failAfter));
        if (counted < failAfter) break;
    }
    if (aborted == 0u) failures.push_back(what + ": no failed allocation left the bind");
    if (kept == 0u) failures.push_back(what + ": no failed bind kept the mirror with unit 0 pending");
    std::printf("%s: %zu of %zu binds aborted, the mirror kept with unit 0 pending after %zu\n", what.c_str(), aborted, failAfter + 1u, kept);
#else
    static_cast<void>(requireDepth);
    skipped.push_back(what + ", failing at each allocation: the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds");
#endif
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(Address(plane), 4u * PlaneBytes));
    device.WaitIdle();
    std::size_t unstored = 0;
    for (std::uint32_t y = 0; y < PatternExtent.height; ++y) {
        for (std::uint32_t x = 0; x < PatternExtent.width; ++x) {
            if (TexelOffset(x, y) / PlaneBytes == writtenUnit) continue;
            float stored = 0.0f;
            std::memcpy(&stored, plane + TexelOffset(x, y), sizeof(stored));
            unstored += stored != 0.25f;
        }
    }
    if (unstored != 0u) failures.push_back(what + ", flushed: " + std::to_string(unstored) + " texels outside unit 3 in guest memory do not hold the drawn depth 0.25");
    AgcDriver::Graphics::ClearDepthSurfaces(context.device);
}

void StagingKeepCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane) {
    const std::string what = "a 192x136 D32 depth surface copying its changed plane from its mirror through its staging buffer, with direct depth copies and transfer passes off, in a batch then held on the GPU";
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    PFN_vkSignalSemaphore signal = nullptr;
    try {
        signal = context.Function<PFN_vkSignalSemaphore>("vkSignalSemaphore");
    } catch (const std::runtime_error&) {
        try {
            signal = context.Function<PFN_vkSignalSemaphoreKHR>("vkSignalSemaphoreKHR");
        } catch (const std::runtime_error&) {
        }
    }
    VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
    type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    const VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &type};
    VkSemaphore hold = VK_NULL_HANDLE;
    if (signal == nullptr || context.Function<PFN_vkCreateSemaphore>("vkCreateSemaphore")(context.device, &info, nullptr, &hold) != VK_SUCCESS) {
        skipped.push_back(what + ": the device has no timeline semaphores to hold a batch on the GPU");
        return;
    }
    AgcDriver::Graphics::SetDirectDepthCopy(false);
    AgcDriver::Graphics::SetDepthTransferPasses(false);
    for (std::uint32_t block = 0; block < 4u; ++block) FillPlane(plane + block * PlaneBytes, 0.75f);
    const auto surface = Plane(plane, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle());
    RequireCount(DepthFastClearHarness::Draw(device, shaders, surface, {.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.25f, .maxDepth = 0.25f}, PatternExtent, PatternPixels), PatternTexels, "a 192x136 D32 depth surface writing depth 0.25 with direct depth copies and transfer passes off");
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(Address(plane), 4u * PlaneBytes));
    const bool watched = AgcDriver::GuestMemory::WriteWatched() && AgcDriver::GuestMemory::Watched(Address(plane), PlaneBytes);
    FillPlane(plane, 0.5f);
    const auto target = Target(surface, PatternExtent);
    std::weak_ptr<AgcDriver::Graphics::DeviceBuffer> staging;
    bool recording = false;
    bool recorded = false;
    long heldOwners = 0;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        auto* recorder = AgcDriver::Graphics::Recorder::Active();
        if (recorder != nullptr && recorder->Device() == context.device) {
            recording = true;
            recorder->Sync();
            AgcDriver::Graphics::DepthSurfaceView(context, target);
            staging = AgcDriver::Graphics::DepthMirrorStagingForTest(context.device, target);
            recorded = recorder->Recording() && !staging.expired();
            if (recorded) {
                recorder->HoldNextSubmit(hold, 1);
                recorder->Submit();
                heldOwners = staging.use_count();
            }
        }
    }
    VkSemaphoreSignalInfo signalInfo{VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO};
    signalInfo.semaphore = hold;
    signalInfo.value = 1;
    static_cast<void>(signal(context.device, &signalInfo));
    device.WaitIdle();
    bool dropped = false;
    if (recorded) {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::DepthSurfaceView(context, Target(Plane(plane + PlaneBytes, VK_FORMAT_D32_SFLOAT, 0, ZSwizzle())));
        dropped = AgcDriver::Graphics::DepthMirrorStagingForTest(context.device, target).expired();
        if (auto* recorder = AgcDriver::Graphics::Recorder::Active(); recorder != nullptr && recorder->Device() == context.device) {
            recorder->Sync();
            recorder->FlushDeferredReleases();
        }
    }
    device.WaitIdle();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!staging.expired() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    context.Function<PFN_vkDestroySemaphore>("vkDestroySemaphore")(context.device, hold, nullptr);
    AgcDriver::Graphics::SetDirectDepthCopy(true);
    AgcDriver::Graphics::SetDepthTransferPasses(true);
    if (!recording) {
        skipped.push_back(what + ": no recorder is active on the device");
        return;
    }
    if (!recorded) {
        if (watched) failures.push_back(what + ": the plane was write-watched before the CPU write, but the bind recorded no copy through the staging buffer");
        else skipped.push_back(what + ": the plane is not write-watched here, so the bind cannot see the CPU write");
        return;
    }
    if (heldOwners < 2) failures.push_back(what + ": the held batch did not keep the staging buffer its copy names, so only the surface's mirror owned it");
    if (!dropped) failures.push_back(what + ": a 64x32 surface over the second block did not drop the mirror");
    else if (!staging.expired()) failures.push_back(what + ": the staging buffer outlived the held batch and the dropped mirror");
}

void CachedStorageFailureCase(AgcDriver::VulkanDevice& device, std::uint8_t* plane) {
    const std::string what = "a new 64x32 D32 depth surface over a cached R32F storage image whose refresh of a CPU write failed, bound again as a new surface";
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const auto target = Target(Plane(plane, VK_FORMAT_D32_SFLOAT));
    Fill(plane, VK_FORMAT_D32_SFLOAT);
    StoreRow(device, plane, VK_FORMAT_D32_SFLOAT, 1);
    AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
    device.WaitIdle();
    Require(AgcDriver::Graphics::StorageTexture::FindLive(Address(plane), PlaneBytes) != nullptr, what + ": the stored row is not held by a flushed, live storage image");
    const auto bind = [&] {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::DepthSurfaceView(context, target);
    };
#ifdef APS5_AGC_ALLOCATION_COUNT
    std::size_t aborted = 0;
    std::size_t cached = 0;
    std::size_t failAfter = 0;
    for (;; ++failAfter) {
        Require(failAfter < 4096u, what + ": the allocation sweep did not end");
        const float depth = failAfter % 2u == 0u ? 0.75f : 0.25f;
        const auto at = what + ", failing from allocation " + std::to_string(failAfter);
        FillPlane(plane, depth);
        AgcDriver::Graphics::ClearDepthSurfaces(context.device);
        bool failed = false;
        const auto counted = AllocationsUpTo(failAfter, bind, failed);
        aborted += failed;
        device.WaitIdle();
        AgcDriver::Graphics::ClearDepthSurfaces(context.device);
        cached += failed && AgcDriver::Graphics::StorageTexture::FindLive(Address(plane), PlaneBytes) != nullptr;
        try {
            bind();
        } catch (const std::exception& error) {
            failures.push_back(at + ": the bind again threw: " + error.what());
            break;
        }
        const auto texels = ReadDepthImage(device, target);
        const auto bits = std::bit_cast<std::uint32_t>(depth);
        const auto wrong = static_cast<std::size_t>(std::count_if(texels.begin(), texels.end(), [bits](std::uint32_t texel) { return texel != bits; }));
        if (wrong != 0u) failures.push_back(at + ", read back from the new depth image: " + std::to_string(wrong) + " of " + std::to_string(texels.size()) + " texels do not hold the CPU's last depth " + std::to_string(depth));
        if (counted < failAfter) break;
    }
    if (aborted == 0u) failures.push_back(what + ": no failed allocation left the bind");
    if (cached == 0u) failures.push_back(what + ": no failed bind left the cached storage image live");
    std::printf("%s: %zu of %zu binds aborted, the storage image live after %zu\n", what.c_str(), aborted, failAfter + 1u, cached);
#else
    static_cast<void>(bind);
    skipped.push_back(what + ", failing at each allocation: the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds");
#endif
    device.WaitIdle();
    AgcDriver::Graphics::ClearDepthSurfaces(context.device);
}

std::vector<std::uint32_t> ReadStorageImage(AgcDriver::VulkanDevice& device, const AgcDriver::Graphics::StorageTexture& texture, VkExtent2D extent, std::uint32_t layer = 0) {
    device.WaitIdle();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const auto bytes = static_cast<std::size_t>(extent.width) * extent.height * 4u;
    AgcDriver::Graphics::Buffer readback(context, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    std::fill(readback.Bytes().begin(), readback.Bytes().end(), std::byte{0xa5});
    {
        AgcDriver::Graphics::CommandBatch batch(context);
        const auto commands = batch.Handle();
        const auto barrier = context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier");
        VkMemoryBarrier before{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        before.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
        before.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &before, 0, nullptr, 0, nullptr);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, layer, 1};
        region.imageExtent = {extent.width, extent.height, 1};
        context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, texture.Image(), VK_IMAGE_LAYOUT_GENERAL, readback.Handle(), 1, &region);
        VkMemoryBarrier after{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        after.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        after.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &after, 0, nullptr, 0, nullptr);
        batch.SubmitAndWait();
    }
    std::vector<std::uint32_t> words(bytes / 4u);
    std::memcpy(words.data(), readback.Bytes().data(), bytes);
    return words;
}

void WriteStorageRect(AgcDriver::VulkanDevice& device, const AgcDriver::Graphics::StorageTexture& texture, VkExtent2D extent, float value) {
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const auto bytes = static_cast<std::size_t>(extent.width) * extent.height * 4u;
    AgcDriver::Graphics::Buffer source(context, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    for (std::size_t offset = 0; offset < bytes; offset += sizeof(value)) std::memcpy(source.Bytes().data() + offset, &value, sizeof(value));
    AgcDriver::Graphics::CommandBatch batch(context);
    const auto commands = batch.Handle();
    const auto barrier = context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier");
    VkMemoryBarrier before{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    before.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT;
    before.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &before, 0, nullptr, 0, nullptr);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {extent.width, extent.height, 1};
    context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, source.Handle(), texture.Image(), VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    VkMemoryBarrier after{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    after.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    after.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &after, 0, nullptr, 0, nullptr);
    batch.SubmitAndWait();
}

AgcDriver::Graphics::GuestTextureResource FourUnitResource(std::uint8_t* plane) {
    AgcDriver::Graphics::GuestTextureResource resource{};
    resource.baseAddress = Address(plane);
    resource.width = PatternExtent.width;
    resource.height = PatternExtent.height;
    resource.mipCount = 1;
    resource.allocatedMipCount = 1;
    resource.tileMode = AgcDriver::Graphics::TextureTileMode::kZ64KBX;
    resource.dimension = AgcDriver::Graphics::TextureDimension::k2D;
    resource.format = Format32Float;
    resource.dstSelX = 4;
    resource.dstSelY = 5;
    resource.dstSelZ = 6;
    resource.dstSelW = 7;
    return resource;
}

void PendingUnitFailureCase(AgcDriver::VulkanDevice& device, std::uint8_t* plane, bool twoPass = false) {
    const std::string what = std::string("a 192x136 R32F depth mirror image of four 64 KiB units with unit 0 pending") + (twoPass ? ", uploaded on the device through a linear buffer and a recorded copy," : ",") + " whose refresh of a CPU write to unit 3 failed, refreshed again";
    auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    if (twoPass) context.singlePassStorage = false;
    constexpr std::uint32_t pendingUnit = 0;
    constexpr std::uint32_t writtenUnit = 3;
    for (std::uint32_t unit = 0; unit < 4u; ++unit) FillPlane(plane + unit * PlaneBytes, 0.25f);
    const auto resource = FourUnitResource(plane);
    std::shared_ptr<AgcDriver::Graphics::StorageTexture> mirror;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        mirror = AgcDriver::Graphics::StorageTexture::Create(context, *context.detiler, resource, 0);
        Require(mirror->BlockUnits() && mirror->TrackedUnits() == 4u, what + ": the image is not tracked as four 64 KiB units");
        WriteStorageRect(device, *mirror, {128, 128}, 0.125f);
        std::vector<bool> units(4, false);
        units[pendingUnit] = true;
        mirror->MarkUnitsWritten(units);
    }
    const auto unitOf = [](std::uint32_t x, std::uint32_t y) { return static_cast<std::uint32_t>(TexelOffset(x, y) / PlaneBytes); };
    const auto result = std::bit_cast<std::uint32_t>(0.125f);
    device.WaitIdle();
    const auto refresh = [&] {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        static_cast<void>(mirror->Refresh());
    };
    FillPlane(plane + writtenUnit * PlaneBytes, 0.5f);
    if (twoPass) {
        bool imported = false;
        bool recorded = false;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            static_cast<void>(mirror->Refresh());
            imported = AgcDriver::Graphics::ExistingHostImportFor(context, Address(plane) + writtenUnit * PlaneBytes, PlaneBytes) != nullptr;
            const auto* recorder = AgcDriver::Graphics::Recorder::Active();
            const auto read = recorder != nullptr ? recorder->DescribePendingRead(Address(plane) + writtenUnit * PlaneBytes, PlaneBytes) : std::nullopt;
            recorded = read.has_value() && read->open && read->kind == AgcDriver::Graphics::Recorder::ReadKind::StorageUpload;
        }
        if (!imported || !AgcDriver::Graphics::Recorder::ReadTracking()) {
            skipped.push_back(what + ": " + (imported ? "read tracking is off (APS5_COPY_READ_TRACKING=0), so the recorded upload cannot be told apart" : "no host import covers unit 3 (APS5_NO_HOST_IMPORT, APS5_HOST_IMPORT_MIB or an import the device refused), so the refresh uploads through the CPU"));
            AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), 4u * PlaneBytes, nullptr, "test");
            device.WaitIdle();
            mirror.reset();
            return;
        }
        Require(recorded, what + ": the refresh of unit 3 over a host import did not record the import upload into the open batch");
        Require(mirror->AnyLayerPending(), what + ": unit 0 is not pending after the refresh of unit 3");
    } else {
        refresh();
    }
#ifdef APS5_AGC_ALLOCATION_COUNT
    std::size_t aborted = 0;
    std::size_t pending = 0;
    std::size_t failAfter = 0;
    for (;; ++failAfter) {
        Require(failAfter < 4096u, what + ": the allocation sweep did not end");
        const float depth = failAfter % 2u == 0u ? 0.75f : 0.5f;
        const auto at = what + ", failing from allocation " + std::to_string(failAfter);
        FillPlane(plane + writtenUnit * PlaneBytes, depth);
        bool failed = false;
        const auto counted = AllocationsUpTo(failAfter, refresh, failed);
        aborted += failed;
        device.WaitIdle();
        const bool pendingBefore = failed && mirror->AnyLayerPending();
        pending += pendingBefore;
        try {
            refresh();
        } catch (const std::exception& error) {
            failures.push_back(at + ": the refresh again threw: " + error.what());
            break;
        }
        if (pendingBefore && !mirror->AnyLayerPending()) failures.push_back(at + ": unit 0 was pending after the failed refresh and is not after the next one, though only unit 3 changed");
        const auto texels = ReadStorageImage(device, *mirror, PatternExtent);
        const auto bits = std::bit_cast<std::uint32_t>(depth);
        std::size_t wrong = 0;
        std::size_t checked = 0;
        std::size_t replaced = 0;
        for (std::uint32_t y = 0; y < PatternExtent.height; ++y) {
            for (std::uint32_t x = 0; x < PatternExtent.width; ++x) {
                const auto texel = texels[static_cast<std::size_t>(y) * PatternExtent.width + x];
                if (unitOf(x, y) == pendingUnit) replaced += texel != result;
                if (unitOf(x, y) != writtenUnit) continue;
                ++checked;
                wrong += texel != bits;
            }
        }
        Require(checked != 0u, what + ": no texel lies in the written unit");
        if (wrong != 0u) failures.push_back(at + ", read back from the image: " + std::to_string(wrong) + " of " + std::to_string(checked) + " texels of unit 3 do not hold the CPU's last depth " + std::to_string(depth));
        if (replaced != 0u) failures.push_back(at + ", read back from the image: " + std::to_string(replaced) + " texels of unit 0 no longer hold its results 0.125");
        if (counted < failAfter) break;
    }
    if (aborted == 0u) failures.push_back(what + ": no failed allocation left the refresh");
    std::printf("%s: %zu of %zu refreshes aborted, unit 0 still pending after %zu\n", what.c_str(), aborted, failAfter + 1u, pending);
#else
    skipped.push_back(what + ", failing at each allocation: the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds");
#endif
    AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), 4u * PlaneBytes, nullptr, "test");
    device.WaitIdle();
    std::size_t unstored = 0;
    for (std::uint32_t y = 0; y < PatternExtent.height; ++y) {
        for (std::uint32_t x = 0; x < PatternExtent.width; ++x) {
            if (unitOf(x, y) != pendingUnit) continue;
            float stored = 0.0f;
            std::memcpy(&stored, plane + TexelOffset(x, y), sizeof(stored));
            unstored += stored != 0.125f;
        }
    }
    if (unstored != 0u) failures.push_back(what + ", flushed: " + std::to_string(unstored) + " texels of unit 0 in guest memory do not hold its results 0.125");
    mirror.reset();
}

void BorrowedUnitFailureCase(AgcDriver::VulkanDevice& device, std::uint8_t* plane) {
    const std::string what = "two 192x136 R32F images of four 64 KiB units over the same memory, the first with results 0.125 pending in unit 0 that the second borrowed, whose refresh of a CPU write to unit 3 failed, refreshed again";
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    constexpr std::uint32_t lentUnit = 0;
    constexpr std::uint32_t writtenUnit = 3;
    for (std::uint32_t unit = 0; unit < 4u; ++unit) FillPlane(plane + unit * PlaneBytes, 0.25f);
    const auto resource = FourUnitResource(plane);
    std::shared_ptr<AgcDriver::Graphics::StorageTexture> owner;
    std::shared_ptr<AgcDriver::Graphics::StorageTexture> borrower;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        borrower = AgcDriver::Graphics::StorageTexture::Create(context, *context.detiler, resource, 0);
        owner = AgcDriver::Graphics::StorageTexture::Create(context, *context.detiler, resource, 0);
        Require(owner->BlockUnits() && owner->TrackedUnits() == 4u, what + ": the images are not tracked as four 64 KiB units");
        owner->SetCached(true);
        WriteStorageRect(device, *owner, {128, 128}, 0.125f);
        std::vector<bool> units(4, false);
        units[lentUnit] = true;
        owner->MarkUnitsWritten(units);
    }
    device.WaitIdle();
    const auto refresh = [&] {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        static_cast<void>(borrower->Refresh());
    };
    const auto unitOf = [](std::uint32_t x, std::uint32_t y) { return static_cast<std::uint32_t>(TexelOffset(x, y) / PlaneBytes); };
    const auto lent = std::bit_cast<std::uint32_t>(0.125f);
    const auto requireTexels = [&](float depth, const std::string& at) {
        const auto texels = ReadStorageImage(device, *borrower, PatternExtent);
        const auto bits = std::bit_cast<std::uint32_t>(depth);
        std::size_t wrongWritten = 0;
        std::size_t wrongLent = 0;
        for (std::uint32_t y = 0; y < PatternExtent.height; ++y) {
            for (std::uint32_t x = 0; x < PatternExtent.width; ++x) {
                const auto texel = texels[static_cast<std::size_t>(y) * PatternExtent.width + x];
                if (unitOf(x, y) == writtenUnit) wrongWritten += texel != bits;
                if (unitOf(x, y) == lentUnit) wrongLent += texel != lent;
            }
        }
        if (wrongWritten != 0u) failures.push_back(at + ", read back from the second image: " + std::to_string(wrongWritten) + " texels of unit 3 do not hold the CPU's last depth " + std::to_string(depth));
        if (wrongLent != 0u) failures.push_back(at + ", read back from the second image: " + std::to_string(wrongLent) + " texels of unit 0 do not hold the first image's results 0.125");
    };
    FillPlane(plane + writtenUnit * PlaneBytes, 0.5f);
    refresh();
    if (!owner->AnyLayerPending()) {
        if (AgcDriver::GuestMemory::WriteWatched() && AgcDriver::GuestMemory::Watched(Address(plane), 4u * PlaneBytes) && AgcDriver::Graphics::ExistingHostImportFor(context, Address(plane), 4u * PlaneBytes) != nullptr) failures.push_back(what + ": the second image's refresh stored the first image's results instead of borrowing them, on write-watched memory the GPU can import");
        else skipped.push_back(what + ": the plane is not write-watched or not importable here, so the second image stores the first image's results instead of borrowing them");
        return;
    }
    requireTexels(0.5f, what + ", before any failure");
#ifdef APS5_AGC_ALLOCATION_COUNT
    std::size_t aborted = 0;
    std::size_t failAfter = 0;
    for (;; ++failAfter) {
        Require(failAfter < 4096u, what + ": the allocation sweep did not end");
        const float depth = failAfter % 2u == 0u ? 0.75f : 0.5f;
        const auto at = what + ", failing from allocation " + std::to_string(failAfter);
        FillPlane(plane + writtenUnit * PlaneBytes, depth);
        bool failed = false;
        const auto counted = AllocationsUpTo(failAfter, refresh, failed);
        aborted += failed;
        device.WaitIdle();
        try {
            refresh();
        } catch (const std::exception& error) {
            failures.push_back(at + ": the refresh again threw: " + error.what());
            break;
        }
        if (!owner->AnyLayerPending()) failures.push_back(at + ": the first image's unit 0 is no longer pending after the next refresh, though only unit 3 changed");
        requireTexels(depth, at);
        if (counted < failAfter) break;
    }
    if (aborted == 0u) failures.push_back(what + ": no failed allocation left the refresh");
    std::printf("%s: %zu of %zu refreshes aborted\n", what.c_str(), aborted, failAfter + 1u);
#else
    skipped.push_back(what + ", failing at each allocation: the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds");
#endif
    AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), 4u * PlaneBytes, nullptr, "test");
    device.WaitIdle();
    std::size_t unstored = 0;
    for (std::uint32_t y = 0; y < PatternExtent.height; ++y) {
        for (std::uint32_t x = 0; x < PatternExtent.width; ++x) {
            if (unitOf(x, y) != lentUnit) continue;
            float stored = 0.0f;
            std::memcpy(&stored, plane + TexelOffset(x, y), sizeof(stored));
            unstored += stored != 0.125f;
        }
    }
    if (unstored != 0u) failures.push_back(what + ", flushed: " + std::to_string(unstored) + " texels of unit 0 in guest memory do not hold the first image's results 0.125");
    borrower.reset();
    owner.reset();
}

void LayerTransitionFailureCase(AgcDriver::VulkanDevice& device, std::uint8_t* plane) {
    const std::string what = "a linear two-layer 128x128 R32F array image with results 0.125 pending in layer 0, uploaded on the device through a linear buffer and a recorded copy, whose refresh of a CPU write to layer 1 failed, refreshed again";
    constexpr VkExtent2D extent{128, 128};
    auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    context.singlePassStorage = false;
    for (std::uint32_t layer = 0; layer < 2u; ++layer) FillPlane(plane + layer * PlaneBytes, 0.25f);
    AgcDriver::Graphics::GuestTextureResource resource{};
    resource.baseAddress = Address(plane);
    resource.width = extent.width;
    resource.height = extent.height;
    resource.depthOrLastArray = 1;
    resource.mipCount = 1;
    resource.allocatedMipCount = 1;
    resource.tileMode = AgcDriver::Graphics::TextureTileMode::kLinear;
    resource.dimension = AgcDriver::Graphics::TextureDimension::k2DArray;
    resource.format = Format32Float;
    resource.dstSelX = 4;
    resource.dstSelY = 5;
    resource.dstSelZ = 6;
    resource.dstSelW = 7;
    std::shared_ptr<AgcDriver::Graphics::StorageTexture> texture;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        auto* recorder = AgcDriver::Graphics::Recorder::Active();
        Require(recorder != nullptr && recorder->Device() == context.device, what + ": no recorder is active on the device");
        texture = AgcDriver::Graphics::StorageTexture::Create(context, *context.detiler, resource, 0);
        Require(!texture->BlockUnits() && texture->TrackedUnits() == 2u, what + ": the image is not tracked as two layers");
    }
    const auto storeResults = [&] {
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            WriteStorageRect(device, *texture, extent, 0.125f);
            texture->MarkSliceDirty(0, 1);
        }
        device.WaitIdle();
    };
    storeResults();
    const auto refresh = [&] {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        static_cast<void>(texture->Refresh());
    };
    const auto requireLayers = [&](float depth, const std::string& at) {
        const auto pending = ReadStorageImage(device, *texture, extent, 0);
        const auto written = ReadStorageImage(device, *texture, extent, 1);
        const auto result = std::bit_cast<std::uint32_t>(0.125f);
        const auto bits = std::bit_cast<std::uint32_t>(depth);
        const auto wrongPending = static_cast<std::size_t>(std::count_if(pending.begin(), pending.end(), [result](std::uint32_t texel) { return texel != result; }));
        const auto wrongWritten = static_cast<std::size_t>(std::count_if(written.begin(), written.end(), [bits](std::uint32_t texel) { return texel != bits; }));
        if (wrongPending != 0u) failures.push_back(at + ", read back from the image: " + std::to_string(wrongPending) + " texels of layer 0 do not hold its results 0.125");
        if (wrongWritten != 0u) failures.push_back(at + ", read back from the image: " + std::to_string(wrongWritten) + " texels of layer 1 do not hold the CPU's last depth " + std::to_string(depth));
    };
    FillPlane(plane + PlaneBytes, 0.5f);
    bool imported = false;
    bool recorded = false;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        static_cast<void>(texture->Refresh());
        imported = AgcDriver::Graphics::ExistingHostImportFor(context, Address(plane), 2u * PlaneBytes) != nullptr;
        const auto read = AgcDriver::Graphics::Recorder::Active()->DescribePendingRead(Address(plane) + PlaneBytes, PlaneBytes);
        recorded = read.has_value() && read->open && read->kind == AgcDriver::Graphics::Recorder::ReadKind::StorageUpload;
    }
    if (!imported || !AgcDriver::Graphics::Recorder::ReadTracking()) {
        skipped.push_back(what + ": " + (imported ? "read tracking is off (APS5_COPY_READ_TRACKING=0), so the recorded upload cannot be told apart" : "no host import covers the array (APS5_NO_HOST_IMPORT, APS5_HOST_IMPORT_MIB or an import the device refused), so the refresh uploads through the CPU"));
        device.WaitIdle();
        texture.reset();
        return;
    }
    Require(recorded, what + ": the refresh of layer 1 over a host import did not record the import upload into the open batch");
    Require(texture->AnyLayerPending(), what + ": layer 0 is not pending after the refresh of layer 1");
    requireLayers(0.5f, what + ", before any failure");
#ifdef APS5_AGC_ALLOCATION_COUNT
    std::size_t aborted = 0;
    std::size_t partial = 0;
    std::size_t failAfter = 0;
    for (;; ++failAfter) {
        Require(failAfter < 4096u, what + ": the allocation sweep did not end");
        const float depth = failAfter % 2u == 0u ? 0.75f : 0.5f;
        const auto at = what + ", failing from allocation " + std::to_string(failAfter);
        if (!texture->AnyLayerPending()) storeResults();
        FillPlane(plane + PlaneBytes, depth);
        bool failed = false;
        const auto counted = AllocationsUpTo(failAfter, refresh, failed);
        aborted += failed;
        partial += failed && texture->AnyLayerPending();
        try {
            refresh();
        } catch (const std::exception& error) {
            failures.push_back(at + ": the refresh again threw: " + error.what());
            break;
        }
        requireLayers(depth, at);
        if (counted < failAfter) break;
    }
    if (aborted == 0u) failures.push_back(what + ": no failed allocation left the refresh");
    if (partial == 0u) failures.push_back(what + ": no failed refresh left layer 0 pending, so no refresh again replaced layer 1 alone");
    std::printf("%s: %zu of %zu refreshes aborted, layer 0 still pending after %zu\n", what.c_str(), aborted, failAfter + 1u, partial);
#else
    skipped.push_back(what + ", failing at each allocation: the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds");
#endif
    device.WaitIdle();
    texture.reset();
}

int Report() {
    if (!failures.empty()) {
        std::string text;
        for (const auto& failure : failures) text += failure + "\n";
        throw std::runtime_error(text);
    }
    for (const auto& reason : skipped) std::printf("not checked: %s\n", reason.c_str());
    std::printf("depth surface from storage tests passed, %zu cases not checked\n", skipped.size());
    return 0;
}
}

int main(int argc, char** argv) {
    try {
        const std::string part = argc > 1 ? argv[1] : "seed";
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto shaders = DepthFastClearHarness::Compile(*device);
        GuestBlock block;
        if (part != "seed") {
            if (part == "flush") {
                std::exception_ptr coldFailure;
                std::thread([&] {
                    try {
                        ColdFlushFailureCase(*device, block.Plane(0), block.Plane(3));
                    } catch (...) {
                        coldFailure = std::current_exception();
                    }
                }).join();
                if (coldFailure) std::rethrow_exception(coldFailure);
                RestoreCapacityCase(*device, block.Plane(4), block.Plane(5), 16, block.Plane(3));
                FailedFlushUnlockCase(*device, block.Plane(89), block.Plane(3));
                FailedFlushWaiterCase(*device, block.Plane(90), block.Plane(3));
                FlushBeforeWaitCase(*device, block.Plane(91), block.Plane(3), false, true);
                FlushBeforeWaitCase(*device, block.Plane(93), block.Plane(3), true, true);
                FlushBeforeWaitCase(*device, block.Plane(80), block.Plane(3), false, false);
                FailedFlushOutsideRangeCase(*device, block.Plane(48), false);
                FailedFlushOutsideRangeCase(*device, block.Plane(84), true);
                PartialFlushFailureWaiterCase(*device, block.Plane(53), block.Plane(3), false);
                PartialFlushFailureWaiterCase(*device, block.Plane(50), block.Plane(3), true);
                FailedFlushBesideCase(*device, block.Plane(94), block.Plane(3), false);
                FailedFlushBesideCase(*device, block.Plane(96), block.Plane(3), true);
                FailedFlushReselectedCase(*device, block.Plane(92), block.Plane(3));
                NestedAccessDuringFlushCase(*device, block.Plane(70), block.Plane(3));
                KeptAccessBesideFlushCase(*device, block.Plane(72), block.Plane(74), block.Plane(3));
                PartialFlushWaiterCase(*device, block.Plane(76));
                LostFlushRaceCase(*device, block.Plane(78), block.Plane(3));
                ThirdFlusherCase(*device, block.Plane(82), block.Plane(3));
                StaleOwnerFlushFailureCase(*device, shaders, block.Plane(88));
            } else if (part == "writeback") {
                {
                    GuestBlock large(20 * PlaneBytes);
                    WriteBackFailureSweepCase(*device, large.Plane(0), 20, false);
                }
                {
                    GuestBlock outside(2 * PlaneBytes);
                    WriteBackFailureSweepCase(*device, outside.Plane(0), 2, true);
                }
                {
                    GuestBlock discarded(2 * 96 * PlaneBytes);
                    WriteBackDiscardSweepCase(*device, discarded.Plane(0), 96);
                }
            } else if (part == "sync") {
                SyncFailureCase(*device, block.Plane(0));
                PendingMirrorSyncFailureCase(*device, shaders, block.Plane(8));
            } else if (part == "batch") {
                PendingBatchFaultCase(*device, block.Plane(32), block.Plane(33), false);
                PendingBatchFaultCase(*device, block.Plane(84), block.Plane(85), true);
                DrawnOwnerDiscardCase(*device, shaders, block.Plane(86), block.Plane(87));
                DiscardAllocationFailureCase(*device, block.Plane(87));
                PendingCopySourceCase(*device, block.Plane(37), block.Plane(43), block.Plane(44), block.Plane(45), block.Plane(47));
            } else if (part == "staging") {
                StagingKeepCase(*device, shaders, block.Plane(0));
            } else if (part == "msaa") {
                MultisampleAbortCase(*device, block.Plane(83));
                SeedUnderMultisampleColorCase(*device, block.Plane(0));
            } else if (part == "upload") {
                CachedStorageFailureCase(*device, block.Plane(0));
                PendingUnitFailureCase(*device, block.Plane(4));
            } else if (part == "borrow") {
                BorrowedUnitFailureCase(*device, block.Plane(0));
            } else if (part == "layers") {
                LayerTransitionFailureCase(*device, block.Plane(0));
            } else if (part == "windows") {
                PendingUnitFailureCase(*device, block.Plane(0), true);
            } else {
                failures.push_back("no test part is named " + part);
            }
            return Report();
        }
        GuestBlock untouched(PlaneBytes, false);
        NewSurfaceCase(*device, shaders, block.Plane(0), VK_FORMAT_D32_SFLOAT, false, "a new D32 depth surface over a pending R32F storage write");
        NewSurfaceCase(*device, shaders, block.Plane(1), VK_FORMAT_D16_UNORM, false, "a new D16 depth surface over a pending R16 unorm storage write");
        NewSurfaceCase(*device, shaders, block.Plane(2), VK_FORMAT_D32_SFLOAT, true, "a new D32 depth surface over a flushed R32F storage write");
        NewSurfaceCase(*device, shaders, block.Plane(7), VK_FORMAT_D32_SFLOAT, false, "a new D32 depth surface over a pending R32F storage write through a two-layer 2D array view", 2);
        NewSurfaceCase(*device, shaders, block.Plane(27), VK_FORMAT_D32_SFLOAT, true, "a new mirrored D32 depth surface over a flushed R32F storage write", 1, ZSwizzle());
        GuestPlanePatternCase(*device, shaders, block.Plane(23));
        SeedRaceCase(*device, shaders, block.Plane(28));
        IncompatibleStorageCase(*device, shaders, block.Plane(29));
        PartialWatchCollectCase(*device, shaders, block.Plane(30));
        DemandZeroPlaneCase(*device, shaders, untouched.Plane(0));
        SeedFaultCase(*device, shaders, block.Plane(34), AgcDriver::Graphics::DepthPublicationStage::SeedBaselineTaken, "a depth surface seed that threw after taking its baseline");
        SeedFaultCase(*device, shaders, block.Plane(38), AgcDriver::Graphics::DepthPublicationStage::GuestPlaneSeeded, "a depth surface seed that threw after reading its plane");
        SeedFaultCase(*device, shaders, block.Plane(42), AgcDriver::Graphics::DepthPublicationStage::SeedRecorded, "a depth surface seed that threw after recording its copy");
        AllocationFailureCase(*device, shaders, block.Plane(79));
        PipeBankXorCase(*device, shaders, block.Plane(46));
        RawDepthBitsCase(*device, shaders, block.Plane(50), 0x80000000u, "a new D32 depth surface over a plane of -0.0");
        RawDepthBitsCase(*device, shaders, block.Plane(51), 0x00000001u, "a new D32 depth surface over a plane of the smallest denormal");
        OutOfRangePlaneCase(*device, block.Plane(64), false, "a new D32 depth surface over a plane of -1.0 on a device without VK_EXT_depth_range_unrestricted, not seeded and left at its clear value as before the seed");
        if (AgcDriver::VulkanDeviceTestAccess::ContextOf(*device).depthRangeUnrestricted) OutOfRangePlaneCase(*device, block.Plane(65), true, "a new D32 depth surface over a plane of -1.0 on a device with VK_EXT_depth_range_unrestricted");
        else skipped.push_back("a new D32 depth surface over a plane of -1.0 on a device with VK_EXT_depth_range_unrestricted: the device does not have it");
        MismatchedOwnerCase(*device, shaders, block.Plane(52));
        SeedFaultOwnerCase(*device, shaders, block.Plane(56), block.Plane(57), block.Plane(58));
        SeedCopyRaceCase(*device, shaders, block.Plane(59), AgcDriver::Graphics::DepthPublicationStage::GuestPlaneSeeded, "a depth surface whose plane the CPU inverted after the seed read it");
        SeedCopyRaceCase(*device, shaders, block.Plane(63), AgcDriver::Graphics::DepthPublicationStage::SeedRecorded, "a depth surface whose plane the CPU inverted after the seed recorded its copy");
        OwedClearCase(*device, shaders, block.Plane(24), block.Plane(25), block.Plane(26), block.Plane(31));
        DisplacedOwnerCase(*device, shaders, block.Plane(35), block.Plane(36));
        PaddingOutOfRangeCase(*device, block.Plane(71));
        OverlappedOwnerCase(*device, shaders, block.Plane(67));
        DisplacedMirrorOwnerCase(*device, shaders, block.Plane(75));
        CurrentOwnerImageCase(*device, shaders, block.Plane(39), block.Plane(40), block.Plane(41));

        auto* cleared = block.Plane(3);
        const auto htile = Address(block.Plane(4));
        Fill(cleared, VK_FORMAT_D32_SFLOAT);
        StoreRow(*device, cleared, VK_FORMAT_D32_SFLOAT, 1);
        AgcDriver::Graphics::NoteHtileDepthClear(htile, DepthFastClearHarness::HtileBytes);
        RequireCount(DepthFastClearHarness::Draw(*device, shaders, Plane(cleared, VK_FORMAT_D32_SFLOAT, htile), {}), Covered, "a new D32 depth surface whose HTILE was cleared after a storage write");

        auto* stenciled = block.Plane(5);
        const DepthFastClearHarness::Surface depthStencil{Address(stenciled), Address(block.Plane(6)), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT};
        constexpr VkStencilOpState equalZero{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL, 0xffu, 0u, 0u};
        Fill(stenciled, VK_FORMAT_D32_SFLOAT);
        StoreRow(*device, stenciled, VK_FORMAT_D32_SFLOAT, 1);
        RequireCount(DepthFastClearHarness::Draw(*device, shaders, depthStencil, {}), RowPasses, "a new D32S8 depth surface over a pending R32F storage write");
        RequireCount(DepthFastClearHarness::Draw(*device, shaders, depthStencil, {.depthTest = false, .stencilTest = true, .stencil = equalZero}), Covered, "the stencil plane of a new D32S8 depth surface that took a storage write, tested EQUAL to its clear value 0");
        PendingChainCase(*device, shaders, block.Plane(8));
        RetireStoresDepthCase(*device, shaders, block.Plane(9), block.Plane(10));
        RetiredSurfaceCase(*device, shaders, block.Plane(19), block.Plane(20), true, "a retired D32 surface with HTILE, a depth clear noted on it, then a storage write over its whole plane, bound again");
        RetiredSurfaceCase(*device, shaders, block.Plane(21), block.Plane(22), false, "a retired D32 surface with HTILE, a storage write over its whole plane, then a depth clear noted on it, bound again");
        DisplacedSurfaceCase(*device, shaders, block.Plane(98), block.Plane(99), "a D32 surface with HTILE displaced by a live D16 surface over its plane, a depth clear noted on it, then an R32F storage write over its whole plane, bound again");
        ShadowedOwnerCase(*device, shaders, block.Plane(100), block.Plane(101), block.Plane(102), "a live D32S8 surface owning a depth plane that a newer D32S8 surface binds as its stencil plane, an independent R32F storage image over the whole plane, bound again");
        for (const bool independent : {false, true}) {
            for (const bool retiredCreatedLast : {false, true}) {
                const std::size_t first = 103u + (independent ? 6u : 0u) + (retiredCreatedLast ? 3u : 0u);
                CreationOrderCase(*device, shaders, block.Plane(first), block.Plane(first + 1u), block.Plane(first + 2u), retiredCreatedLast, independent, std::string("a retired D32 surface with HTILE created ") + (retiredCreatedLast ? "after" : "before") + " the D32S8 surface that took its plane back, a depth clear noted on it, then " + (independent ? "an independent R32F storage image" : "a storage write through the owner") + " over the whole plane, bound again");
            }
        }
        SharedReplacementClear(*device, shaders, block.Plane(129), block.Plane(130), block.Plane(131), false);
        SharedReplacementClear(*device, shaders, block.Plane(132), block.Plane(133), block.Plane(134), true);
        SharedReplacementClear(*device, shaders, block.Plane(135), block.Plane(136), block.Plane(137), false, ReplacementWrite::Storage);
        SharedReplacementClear(*device, shaders, block.Plane(138), block.Plane(139), block.Plane(140), false, ReplacementWrite::Cpu);
        SharedReplacementClear(*device, shaders, block.Plane(141), block.Plane(142), block.Plane(143), false, ReplacementWrite::Fill);
        SharedReplacementClear(*device, shaders, block.Plane(144), block.Plane(145), block.Plane(146), false, ReplacementWrite::PartialCpu);
        ConditionalStoreCase(*device, shaders, block.Plane(147), block.Plane(148), block.Plane(149), 1u, "a conditional store after shared HTILE replacement", block.Plane(150));
        SharedReplacementStencilClear(*device, shaders, block, 151, true);
        SharedReplacementStencilClear(*device, shaders, block, 156, false);
        HtileOnlyReplacementCase(*device, shaders, block.Plane(115), block.Plane(116), false, "a retired D32 surface with drawn depth whose HTILE memory alone was replaced with the same metadata, bound again");
        HtileOnlyReplacementCase(*device, shaders, block.Plane(117), block.Plane(118), true, "a retired D32 surface with drawn depth and a depth clear queued on it, whose HTILE memory alone was then replaced with metadata that is not a clear, bound again");
        for (const std::uint32_t groups : {0u, 1u, 2u}) {
            const std::size_t first = 119u + 3u * groups;
            ConditionalStoreCase(*device, shaders, block.Plane(first), block.Plane(first + 1u), block.Plane(first + 2u), groups, std::string("a retired D32 surface with HTILE displaced by a D32S8 owner, a depth clear noted on it, then ") + (groups == 0u ? "no dispatch" : groups == 1u ? "a dispatch through the owner's plane storage whose only store is in a second workgroup it does not launch" : "a dispatch through the owner's plane storage that stores a row in its second workgroup") + ", bound again");
        }

        constexpr VkStencilOpState equalOne{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL, 0xffu, 0u, 1u};
        const DepthFastClearHarness::Surface fresh{Address(block.Plane(11)), Address(block.Plane(12)), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT};
        StoreStencilRow(*device, block.Plane(12));
        Require(AgcDriver::Graphics::StorageTexture::FindPending(Address(block.Plane(12)), Width * Height) != nullptr, "the stencil row is not pending in an R8_UINT storage image");
        RequireCount(DepthFastClearHarness::Draw(*device, shaders, fresh, {.depthTest = false, .stencilTest = true, .stencil = equalOne}), Threads, "a new D32S8 depth surface over a pending R8_UINT storage write of its stencil plane, tested EQUAL to the stored 1");
        const DepthFastClearHarness::Surface drawn{Address(block.Plane(13)), Address(block.Plane(14)), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT};
        RequireCount(DepthFastClearHarness::Draw(*device, shaders, drawn, {.depthTest = false, .stencilTest = true, .stencil = equalZero}), Covered, "a D32S8 depth surface drawn before its stencil plane is written, tested EQUAL to its clear value 0");
        StoreStencilRow(*device, block.Plane(14));
        RequireCount(DepthFastClearHarness::Draw(*device, shaders, drawn, {.depthTest = false, .stencilTest = true, .stencil = equalOne}), Threads, "a D32S8 depth surface drawn again after an R8_UINT storage write of its stencil plane, tested EQUAL to the stored 1");
        RequireCount(DepthFastClearHarness::Draw(*device, shaders, drawn, {.depthTest = false, .stencilTest = true, .stencil = equalOne}), Threads, "a D32S8 depth surface drawn a third time with no storage write in between, tested EQUAL to the stored 1");

        const auto swizzle = AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX);
        const DepthFastClearHarness::Surface synced{Address(block.Plane(15)), Address(block.Plane(16)), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, swizzle};
        RequireCount(DepthFastClearHarness::Draw(*device, shaders, synced, {.depthTest = false, .stencilTest = true, .stencil = equalZero}), Covered, "a mirrored D32S8 depth surface before its stencil plane changes, tested EQUAL to 0");
        std::memset(block.Plane(16), 3, PlaneBytes);
        StoreStencilRow(*device, block.Plane(16));
        RequireCount(DepthFastClearHarness::Draw(*device, shaders, synced, {.depthTest = false, .stencilTest = true, .stencil = equalOne}), Threads, "a mirrored D32S8 depth surface whose stencil plane memory changed and then took a pending R8_UINT storage write, tested EQUAL to 1 on the next bind");

        constexpr VkStencilOpState writeOne{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, 1u};
        constexpr VkStencilOpState writeTwo{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, 2u};
        constexpr VkStencilOpState equalTwo{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL, 0xffu, 0u, 2u};
        const DepthFastClearHarness::Surface stored{Address(block.Plane(17)), Address(block.Plane(18)), 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, swizzle};
        RequireCount(DepthFastClearHarness::Draw(*device, shaders, stored, {.depthTest = false, .stencilTest = true, .stencil = writeOne}), Covered, "a mirrored D32S8 depth surface writing stencil 1");
        static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(Address(block.Plane(18)), PlaneBytes));
        RequireCount(DepthFastClearHarness::Draw(*device, shaders, stored, {.depthTest = false, .stencilTest = true, .stencil = writeTwo}), Covered, "a mirrored D32S8 depth surface writing stencil 2 after its stencil plane was stored through a read");
        RequireCount(DepthFastClearHarness::Draw(*device, shaders, stored, {.depthTest = false, .stencilTest = true, .stencil = equalTwo}), Covered, "a mirrored D32S8 depth surface whose stencil plane was stored through a read and drawn again, tested EQUAL to 2 on the next bind");
        return Report();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
