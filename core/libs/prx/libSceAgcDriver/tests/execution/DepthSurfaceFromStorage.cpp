#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureSwizzleEquations.hpp"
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
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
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
constexpr std::size_t BlockBytes = 115 * PlaneBytes;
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

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, 65536));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, PAGE_READWRITE, BlockBytes);
#else
        constexpr std::uintptr_t alignment = 65536;
        void* mapped = mmap(nullptr, BlockBytes + alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + alignment - 1) & ~(alignment - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + BlockBytes != begin + BlockBytes + alignment) munmap(reinterpret_cast<void*>(aligned + BlockBytes), begin + alignment - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, BlockBytes);
        }
#endif
        Require(block != nullptr, "depth surface from storage: cannot allocate the guest block");
        std::memset(block, 0, BlockBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
        AgcDriver::GuestMemory::CollectWritesUncached(reinterpret_cast<std::uintptr_t>(block), BlockBytes);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, BlockBytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, BlockBytes);
#else
        munmap(block, BlockBytes);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, BlockBytes);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* Plane(std::size_t index) { return block + index * PlaneBytes; }

private:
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

void Store(AgcDriver::VulkanDevice& device, const std::array<std::uint32_t, 8>& view, std::span<const std::uint32_t> code, std::uint32_t groups = 1u, bool groupId = false) {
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
    const auto program = ShaderRecompiler::Recompile(request);
    device.Dispatch(program, groups, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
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

DepthFastClearHarness::Surface Plane(std::uint8_t* plane, VkFormat format, std::uint64_t htile = 0) {
    return {Address(plane), 0, htile, false, format};
}

std::vector<std::string> failures;

void RequireCount(std::uint32_t covered, std::uint32_t expected, const std::string& what) {
    if (covered != expected) failures.push_back(what + ": " + std::to_string(covered) + " pixels passed, expected " + std::to_string(expected));
}

void NewSurfaceCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane, VkFormat format, bool flushed, const std::string& what, std::uint32_t layers = 1) {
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
    RequireCount(DepthFastClearHarness::Draw(device, shaders, Plane(plane, format), {}), RowPasses, what);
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

constexpr VkExtent2D PatternExtent{192, 136};
constexpr std::uint32_t PatternTexels = PatternExtent.width * PatternExtent.height;
alignas(256) std::array<std::byte, PatternTexels * 4> PatternPixels{};

std::uint32_t ZSwizzle() {
    return AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX);
}

DepthFastClearHarness::Surface ZPlane(std::uint8_t* plane, std::uint32_t pipeBankXor = 0) {
    return {Address(plane), 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, ZSwizzle(), 0, pipeBankXor};
}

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

void FillPlane(std::uint8_t* plane, float depth) {
    for (std::size_t offset = 0; offset < PlaneBytes; offset += sizeof(depth)) std::memcpy(plane + offset, &depth, sizeof(depth));
}

void RequirePattern(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane, bool inverted, const std::string& what, std::uint32_t pipeBankXor = 0) {
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, ZPlane(plane, pipeBankXor), {}, PatternExtent, PatternPixels));
    std::uint32_t wrong = 0;
    for (std::uint32_t y = 0; y < PatternExtent.height; ++y) {
        for (std::uint32_t x = 0; x < PatternExtent.width; ++x) {
            const bool passed = std::to_integer<std::uint8_t>(PatternPixels[(static_cast<std::size_t>(y) * PatternExtent.width + x) * 4u]) == 255u;
            if (passed != (PatternDepth(x, y, inverted) > 0.5f)) ++wrong;
        }
    }
    if (wrong != 0) failures.push_back(what + ": " + std::to_string(wrong) + " of " + std::to_string(PatternTexels) + " pixels disagree with the plane's depth pattern");
}

void GuestPlanePatternCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane, std::uint32_t pipeBankXor, const std::string& what) {
    WritePattern(plane, false, pipeBankXor);
    RequirePattern(device, shaders, plane, false, "a new " + what + " over a plane only the CPU wrote, tested LESS at 0.5", pipeBankXor);
    WritePattern(plane, true, pipeBankXor);
    RequirePattern(device, shaders, plane, true, "the seeded " + what + " after the CPU inverted its plane", pipeBankXor);
    RequireCount(DepthFastClearHarness::Draw(device, shaders, ZPlane(plane, pipeBankXor), {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}, PatternExtent, PatternPixels), PatternTexels, "the seeded " + what + " writing depth 0.5");
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(Address(plane), 4u * PlaneBytes));
    device.WaitIdle();
    AgcDriver::GuestMemory::FlushGpuWrites(Address(plane), 4u * PlaneBytes);
    std::uint32_t unstored = 0;
    for (std::uint32_t y = 0; y < PatternExtent.height; ++y) {
        for (std::uint32_t x = 0; x < PatternExtent.width; ++x) {
            float depth = 0.0f;
            std::memcpy(&depth, plane + TexelOffset(x, y, pipeBankXor), sizeof(depth));
            unstored += depth != 0.5f;
        }
    }
    RequireCount(unstored, 0, "the seeded " + what + " writing depth 0.5, flushed to its plane, texels that do not hold it");
    WritePattern(plane, true, pipeBankXor);
    RequirePattern(device, shaders, plane, true, "the seeded " + what + " after the CPU wrote over the depth flushed to its plane", pipeBankXor);
}

void IncompatibleStorageCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane) {
    StoreStencilRow(device, plane);
    AgcDriver::Graphics::StorageTexture::FlushPending(Address(plane), PlaneBytes, nullptr, "test");
    device.WaitIdle();
    Require(AgcDriver::Graphics::StorageTexture::FindLive(Address(plane), PlaneBytes) != nullptr, "the R8 row over the depth plane is not held by a live storage image of the plane's size");
    FillPlane(plane, 0.25f);
    RequireCount(DepthFastClearHarness::Draw(device, shaders, ZPlane(plane), {}), 0, "a new D32 depth surface under a live R8 storage image of its plane, after the CPU wrote 0.25 there, tested LESS at 0.5");
}

void MismatchedOwnerCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane) {
    for (std::uint32_t block = 0; block < 4u; ++block) FillPlane(plane + block * PlaneBytes, 0.25f);
    RequireCount(DepthFastClearHarness::Draw(device, shaders, ZPlane(plane), {}), 0, "a 64x32 D32 depth surface over a 0.25 plane, tested LESS at 0.5");
    RequireCount(DepthFastClearHarness::Draw(device, shaders, ZPlane(plane), {}, PatternExtent, PatternPixels), 0, "a new 192x136 D32 depth surface at the address of a live 64x32 one, over a 0.25 plane, tested LESS at 0.5");
}

void OverlappedOwnerCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane) {
    for (std::uint32_t block = 0; block < 4u; ++block) FillPlane(plane + block * PlaneBytes, 0.75f);
    RequireCount(DepthFastClearHarness::Draw(device, shaders, ZPlane(plane), {.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.25f, .maxDepth = 0.25f}, PatternExtent, PatternPixels), PatternTexels, "a 192x136 D32 depth surface writing depth 0.25 on the GPU over a 0.75 plane");
    const std::string what = "a new 64x32 D32 depth surface over the second 64 KiB block of a 192x136 surface that wrote 0.25 there on the GPU after the CPU wrote 0.75";
    RequireCount(DepthFastClearHarness::Draw(device, shaders, ZPlane(plane + PlaneBytes), {}), 0, what + ", tested LESS at 0.5");
}

void BindWithoutUnrestrictedRange(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Surface& surface, VkExtent2D extent) {
    auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    context.depthRangeUnrestricted = false;
    AgcDriver::Graphics::DepthTarget target{surface.depth, 0, extent, surface.format, 1.0f};
    target.depthSwizzle = surface.swizzle;
    target.pipeBankXor = surface.pipeBankXor;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(AgcDriver::Graphics::DepthSurfaceView(context, target) != VK_NULL_HANDLE, "a depth surface bound without VK_EXT_depth_range_unrestricted has no view");
    }
    device.WaitIdle();
}

void OutOfRangePlaneCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane, std::uint32_t outside, const std::string& what) {
    FillPlane(plane, 0.25f);
    std::memcpy(plane + TexelOffset(5, 3), &outside, sizeof(outside));
    BindWithoutUnrestrictedRange(device, ZPlane(plane), {Width, Height});
    RequireCount(DepthFastClearHarness::Draw(device, shaders, ZPlane(plane), {}), Covered, what);
}

void PaddingOutOfRangeCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane, const std::string& what) {
    constexpr std::uint32_t pipeBankXor = 0xcf00u;
    for (std::uint32_t block = 0; block < 4u; ++block) FillPlane(plane + block * PlaneBytes, -1.0f);
    WritePattern(plane, false, pipeBankXor);
    BindWithoutUnrestrictedRange(device, ZPlane(plane, pipeBankXor), PatternExtent);
    RequirePattern(device, shaders, plane, false, what, pipeBankXor);
}

void DiscardedSeedCase(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane, bool written) {
    const std::string what = std::string("a D32 depth surface over a 0.25 plane, bound ") + (written ? "for depth writes" : "read-only") + " in a batch a failed submit discarded";
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    FillPlane(plane, 0.25f);
    AgcDriver::Graphics::DepthTarget target{Address(plane), 0, {Width, Height}, VK_FORMAT_D32_SFLOAT, 1.0f};
    target.depthSwizzle = ZSwizzle();
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        auto* recorder = AgcDriver::Graphics::Recorder::Active();
        if (recorder == nullptr || recorder->Device() != context.device) {
            std::printf("not checked: %s: no active recorder of this device holds the bind\n", what.c_str());
            return;
        }
        recorder->Submit();
        Require(AgcDriver::Graphics::DepthSurfaceView(context, target, written) != VK_NULL_HANDLE, what + ": the bind has no view");
        Require(recorder->Recording(), what + ": the bind recorded nothing");
        AgcDriver::Graphics::Recorder::FailNextSubmitsForTest(1);
        bool failed = false;
        try {
            recorder->Submit();
        } catch (const std::runtime_error&) {
            failed = true;
        }
        AgcDriver::Graphics::Recorder::FailNextSubmitsForTest(0);
        Require(failed, what + ": the submit did not fail");
    }
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(Address(plane), PlaneBytes));
    device.WaitIdle();
    AgcDriver::GuestMemory::FlushGpuWrites(Address(plane), PlaneBytes);
    std::size_t changed = 0;
    for (std::size_t offset = 0; offset < PlaneBytes; offset += sizeof(float)) {
        float depth;
        std::memcpy(&depth, plane + offset, sizeof(depth));
        changed += depth != 0.25f;
    }
    if (changed != 0) failures.push_back(what + ": " + std::to_string(changed) + " texels of the plane in guest memory no longer hold 0.25");
    RequireCount(DepthFastClearHarness::Draw(device, shaders, ZPlane(plane), {}), 0, what + ", bound again and tested LESS at 0.5");
}

void SeedUnderMultisampleColorCase(AgcDriver::VulkanDevice& device, std::uint8_t* plane) {
    const std::string what = "a new mirrored D32 depth surface bound over the memory of a live 4-sample RGBA8 color target";
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    if ((context.limits.framebufferColorSampleCounts & VK_SAMPLE_COUNT_4_BIT) == 0) {
        std::printf("not checked: %s: the device has no 4-sample color targets\n", what.c_str());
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
            std::printf("not checked: %s: no active recorder of this device holds the bind\n", what.c_str());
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
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        if (AgcDriver::Graphics::DepthSurfaceViewWithStencilWriteIntent(context, target, false, false, false) == VK_NULL_HANDLE) failures.push_back(what + ": the bind has no view");
        AgcDriver::Graphics::Recorder::Active()->Submit();
    }
    device.WaitIdle();
    if (!AgcDriver::Graphics::MultisampledColorFillAbsorbs(color.address, colorBytes, 0u)) failures.push_back(what + ": the bind retired the color target, so a fill over it is no longer taken as its clear");
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        device.WaitIdle();
        AgcDriver::Graphics::ClearDepthSurfaces(context.device);
        AgcDriver::Graphics::ClearMultisampleTargets(context.device);
        AgcDriver::Graphics::ClearCachedTextures(context.device);
    }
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

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto shaders = DepthFastClearHarness::Compile(*device);
        GuestBlock block;
        NewSurfaceCase(*device, shaders, block.Plane(0), VK_FORMAT_D32_SFLOAT, false, "a new D32 depth surface over a pending R32F storage write");
        NewSurfaceCase(*device, shaders, block.Plane(1), VK_FORMAT_D16_UNORM, false, "a new D16 depth surface over a pending R16 unorm storage write");
        NewSurfaceCase(*device, shaders, block.Plane(2), VK_FORMAT_D32_SFLOAT, true, "a new D32 depth surface over a flushed R32F storage write");
        NewSurfaceCase(*device, shaders, block.Plane(7), VK_FORMAT_D32_SFLOAT, false, "a new D32 depth surface over a pending R32F storage write through a two-layer 2D array view", 2);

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
        DisplacedSurfaceCase(*device, shaders, block.Plane(23), block.Plane(24), "a D32 surface with HTILE displaced by a live D16 surface over its plane, a depth clear noted on it, then an R32F storage write over its whole plane, bound again");
        ShadowedOwnerCase(*device, shaders, block.Plane(25), block.Plane(26), block.Plane(27), "a live D32S8 surface owning a depth plane that a newer D32S8 surface binds as its stencil plane, an independent R32F storage image over the whole plane, bound again");
        for (const bool independent : {false, true}) {
            for (const bool retiredCreatedLast : {false, true}) {
                const std::size_t first = 28u + (independent ? 6u : 0u) + (retiredCreatedLast ? 3u : 0u);
                CreationOrderCase(*device, shaders, block.Plane(first), block.Plane(first + 1u), block.Plane(first + 2u), retiredCreatedLast, independent, std::string("a retired D32 surface with HTILE created ") + (retiredCreatedLast ? "after" : "before") + " the D32S8 surface that took its plane back, a depth clear noted on it, then " + (independent ? "an independent R32F storage image" : "a storage write through the owner") + " over the whole plane, bound again");
            }
        }
        SharedReplacementClear(*device, shaders, block.Plane(54), block.Plane(55), block.Plane(56), false);
        SharedReplacementClear(*device, shaders, block.Plane(57), block.Plane(58), block.Plane(59), true);
        SharedReplacementClear(*device, shaders, block.Plane(60), block.Plane(61), block.Plane(62), false, ReplacementWrite::Storage);
        SharedReplacementClear(*device, shaders, block.Plane(63), block.Plane(64), block.Plane(65), false, ReplacementWrite::Cpu);
        SharedReplacementClear(*device, shaders, block.Plane(66), block.Plane(67), block.Plane(68), false, ReplacementWrite::Fill);
        SharedReplacementClear(*device, shaders, block.Plane(69), block.Plane(70), block.Plane(71), false, ReplacementWrite::PartialCpu);
        ConditionalStoreCase(*device, shaders, block.Plane(72), block.Plane(73), block.Plane(74), 1u, "a conditional store after shared HTILE replacement", block.Plane(75));
        SharedReplacementStencilClear(*device, shaders, block, 76, true);
        SharedReplacementStencilClear(*device, shaders, block, 81, false);
        HtileOnlyReplacementCase(*device, shaders, block.Plane(40), block.Plane(41), false, "a retired D32 surface with drawn depth whose HTILE memory alone was replaced with the same metadata, bound again");
        HtileOnlyReplacementCase(*device, shaders, block.Plane(42), block.Plane(43), true, "a retired D32 surface with drawn depth and a depth clear queued on it, whose HTILE memory alone was then replaced with metadata that is not a clear, bound again");
        for (const std::uint32_t groups : {0u, 1u, 2u}) {
            const std::size_t first = 44u + 3u * groups;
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

        GuestPlanePatternCase(*device, shaders, block.Plane(89), 0u, "192x136 D32 depth surface");
        GuestPlanePatternCase(*device, shaders, block.Plane(93), 0xcf00u, "192x136 D32 depth surface with pipe/bank XOR 0xcf00");
        IncompatibleStorageCase(*device, shaders, block.Plane(97));
        MismatchedOwnerCase(*device, shaders, block.Plane(98));
        OverlappedOwnerCase(*device, shaders, block.Plane(102));
        OutOfRangePlaneCase(*device, shaders, block.Plane(106), 0x40000000u, "a new D32 depth surface over a 0.25 plane with one texel of 2.0, bound without VK_EXT_depth_range_unrestricted, tested LESS at 0.5");
        OutOfRangePlaneCase(*device, shaders, block.Plane(111), 0x7fc00000u, "a new D32 depth surface over a 0.25 plane with one NaN texel, bound without VK_EXT_depth_range_unrestricted, tested LESS at 0.5");
        PaddingOutOfRangeCase(*device, shaders, block.Plane(107), "a new 192x136 D32 depth surface with pipe/bank XOR 0xcf00 and -1.0 in its block padding, bound without VK_EXT_depth_range_unrestricted, tested LESS at 0.5");
        DiscardedSeedCase(*device, shaders, block.Plane(113), false);
        DiscardedSeedCase(*device, shaders, block.Plane(114), true);
        SeedUnderMultisampleColorCase(*device, block.Plane(112));

        const DepthFastClearHarness::Surface clearedAfterStore{Address(block.Plane(86)), Address(block.Plane(87)), Address(block.Plane(88)), true, VK_FORMAT_D32_SFLOAT_S8_UINT};
        std::memset(block.Plane(88), 0xff, HtileBytes);
        StoreStencilRow(*device, block.Plane(87));
        Require(AgcDriver::Graphics::StorageTexture::FindPending(Address(block.Plane(87)), Width * Height) != nullptr, "the stencil row stored before the HTILE clear is not pending in an R8_UINT storage image");
        std::memset(block.Plane(88), 0, HtileBytes);
        RequireCount(DepthFastClearHarness::Draw(*device, shaders, clearedAfterStore, {.depthTest = false, .stencilTest = true, .stencil = equalOne}), 0, "a new D32S8 depth surface whose HTILE was cleared after a pending R8_UINT storage write of its stencil plane, tested EQUAL to the stored 1");
        RequireCount(DepthFastClearHarness::Draw(*device, shaders, clearedAfterStore, {.depthTest = false, .stencilTest = true, .stencil = equalZero}), Covered, "a new D32S8 depth surface whose HTILE was cleared after a pending R8_UINT storage write of its stencil plane, tested EQUAL to its clear value 0");
        if (!failures.empty()) {
            std::string text;
            for (const auto& failure : failures) text += failure + "\n";
            throw std::runtime_error(text);
        }
        std::puts("depth surface from storage tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
