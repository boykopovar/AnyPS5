#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureSwizzleEquations.hpp"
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
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <limits>
#include <mutex>
#include <new>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::ColorTargetLayout;
using AgcDriver::Graphics::ColorTileMode;
using DepthFastClearHarness::DrawOptions;
using DepthFastClearHarness::HtileBytes;
using DepthFastClearHarness::Require;
using DepthFastClearHarness::Surface;

constexpr std::size_t Unit = 65536;
constexpr VkExtent2D Extent{192, 120};
constexpr std::size_t Texels = static_cast<std::size_t>(Extent.width) * Extent.height;
constexpr VkExtent2D LargerExtent{256, 256};
constexpr VkRect2D Across{{90, 20}, {80, 60}};
constexpr VkRect2D Whole{{0, 0}, Extent};
constexpr std::uint32_t ClearedHtile = 0xfffffff0u;
constexpr std::uint32_t CompressedHtile = 0xfffc0005u;
constexpr std::uint32_t CopyThreads = 64;
constexpr std::uint32_t RowTexels = 32;
constexpr std::uint8_t Reference = 2;
alignas(256) std::array<std::byte, static_cast<std::size_t>(LargerExtent.width) * LargerExtent.height * 4u> Pixels{};
alignas(256) constexpr std::array<std::uint32_t, 6> StoreRowCode{0x7e02020du, 0x7e04020cu, 0x7e0602f2u, 0xf0201108u, 0x00010300u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 9> CopyCode{0xd7460001u, 0x04010c10u, 0x34020282u, 0xe0301000u, 0x80000201u, 0xbf8c3f70u, 0xe0701000u, 0x80010201u, 0xbf810000u};

struct Kind {
    VkFormat format;
    bool htileStencil;
    std::uint32_t slice;
    const char* name;

    bool Stencil() const { return format == VK_FORMAT_D32_SFLOAT_S8_UINT || format == VK_FORMAT_D16_UNORM_S8_UINT; }
    std::uint32_t TexelBytes() const { return format == VK_FORMAT_D16_UNORM || format == VK_FORMAT_D16_UNORM_S8_UINT ? 2u : 4u; }
    std::uint32_t Expanded() const { return htileStencil ? 0xffffffffu : 0xfffc000fu; }
};

void* AllocateWatched(std::size_t bytes) {
#ifdef _WIN32
    void* block = GuestArena::GuestArenaAllocate_nid_postfix(bytes, Unit);
    GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
    void* raw = mmap(nullptr, bytes + Unit, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(raw != MAP_FAILED, "cannot map the depth plane block");
    const auto begin = reinterpret_cast<std::uintptr_t>(raw);
    const auto aligned = (begin + Unit - 1) & ~static_cast<std::uintptr_t>(Unit - 1);
    if (aligned != begin) munmap(raw, aligned - begin);
    if (aligned + bytes != begin + bytes + Unit) munmap(reinterpret_cast<void*>(aligned + bytes), begin + Unit - aligned);
    void* block = reinterpret_cast<void*>(aligned);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
#endif
    GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    return block;
}

ColorTargetLayout PlaneLayout(std::uint32_t texelBytes, std::uint32_t slice) {
    const auto* equation = AgcDriver::Graphics::FindTextureSwizzleEquation(24u, texelBytes);
    Require(equation != nullptr, "the 64KB_Z_X equation of a depth plane is missing");
    return {Extent.width, Extent.height, ColorTileMode::Z64KBX, texelBytes, slice == 0u ? 0u : AgcDriver::Graphics::SwizzleSliceXor(*equation, slice)};
}

void Dispatch(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData, const ShaderRecompiler::ShaderComputeStageInfo& compute, std::uint32_t groups) {
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, groups, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
}

void RecordCopy(AgcDriver::VulkanDevice& device, std::uint64_t source, std::uint64_t destination, std::size_t bytes) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto describe = [&](std::size_t at, std::uint64_t address) {
        const std::array<std::uint32_t, 4> descriptor{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), static_cast<std::uint32_t>(bytes), 0x31016facu};
        std::copy(descriptor.begin(), descriptor.end(), userData.begin() + static_cast<std::ptrdiff_t>(at));
    };
    describe(0, source);
    describe(4, destination);
    Dispatch(device, CopyCode, userData, {{CopyThreads, 1, 1}, 0, {true, false, false}, false, 1}, static_cast<std::uint32_t>(bytes / (CopyThreads * 4u)));
}

class Target {
public:
    Target(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Kind& kind, std::uint32_t htileWord, void* depthPlane = nullptr, void* stencilPlane = nullptr)
        : device(device), shaders(shaders), kind(kind), name(kind.name), depthLayout(PlaneLayout(kind.TexelBytes(), kind.slice)), stencilLayout(PlaneLayout(1u, kind.slice)),
          depthPlane(static_cast<std::byte*>(depthPlane != nullptr ? depthPlane : AllocateWatched(depthLayout.Bytes()))), stencilPlane(static_cast<std::byte*>(stencilPlane != nullptr ? stencilPlane : AllocateWatched(stencilLayout.Bytes()))),
          htile(static_cast<std::uint32_t*>(AllocateWatched(HtileBytes))), depths(Texels), stencils(Texels) {
        surface = {Address(this->depthPlane), kind.Stencil() ? Address(this->stencilPlane) : 0u, Address(htile), kind.htileStencil, kind.format, kind.slice, 0, 24u};
        std::fill_n(htile, HtileBytes / sizeof(*htile), htileWord);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    static std::uint64_t Address(const void* pointer) { return reinterpret_cast<std::uintptr_t>(pointer); }

    void Write(std::uint32_t seed) {
        constexpr std::array<float, 4> levels{0.125f, 0.375f, 0.625f, 0.875f};
        for (std::uint32_t texel = 0; texel < Texels; ++texel) {
            const auto mixed = (texel + seed) * 0x9e3779b1u;
            depths[texel] = Encode(levels[mixed >> 30u]);
            stencils[texel] = static_cast<std::uint8_t>(1u + (mixed >> 20u) % 3u);
        }
        std::vector<std::byte> packed(Texels * kind.TexelBytes());
        for (std::size_t texel = 0; texel < Texels; ++texel) std::memcpy(packed.data() + texel * kind.TexelBytes(), &depths[texel], kind.TexelBytes());
        depthLayout.Tile(packed, {depthPlane, depthLayout.Bytes()});
        stencilLayout.Tile(std::as_bytes(std::span(stencils)), {stencilPlane, stencilLayout.Bytes()});
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    void SetHtile(std::size_t word, std::uint32_t value) {
        htile[word] = value;
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    void DrawOver(const VkRect2D& rect, float depth, std::uint8_t stencil) {
        const VkStencilOpState replace{VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_REPLACE, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, stencil};
        const auto covered = Draw({.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .stencilTest = kind.Stencil(), .stencil = replace, .minDepth = depth, .maxDepth = depth, .scissor = rect});
        Require(covered == rect.extent.width * rect.extent.height, "a draw into the " + name + " did not cover its rectangle");
        for (std::uint32_t y = 0; y < rect.extent.height; ++y) {
            const auto row = static_cast<std::ptrdiff_t>((rect.offset.y + y) * Extent.width + rect.offset.x);
            std::fill_n(depths.begin() + row, rect.extent.width, Encode(depth));
            std::fill_n(stencils.begin() + row, rect.extent.width, stencil);
        }
    }

    void CopyFrom(const Target& source) {
        RecordCopy(device, Address(source.depthPlane), Address(depthPlane), depthLayout.Bytes());
        if (kind.Stencil()) RecordCopy(device, Address(source.stencilPlane), Address(stencilPlane), stencilLayout.Bytes());
        RecordCopy(device, Address(source.htile), Address(htile), HtileBytes);
        depths = source.depths;
        stencils = source.stencils;
    }

    bool CopyHtileOnGpu(const std::uint32_t* words) {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto outcome = device.CopyBuffer(Address(htile), Address(words), HtileBytes, 0, std::numeric_limits<std::size_t>::max(), 0, 0, 0, [](std::span<const std::byte>, std::uint64_t) {});
        if (outcome.path != 1) return false;
        AgcDriver::Graphics::NoteCopyDestination(Address(htile), HtileBytes);
        return true;
    }

    void ExpectClear() {
        depths.assign(Texels, Encode(1.0f));
        stencils.assign(Texels, 0u);
    }

    void ExpectClearDepth() { depths.assign(Texels, Encode(1.0f)); }
    void ExpectClearStencil() { stencils.assign(Texels, 0u); }

    void TakeStencilOf(const Target& other) {
        surface.stencil = other.surface.stencil;
        stencils = other.stencils;
    }

    void TakeDepthOf(const Target& other) { depths = other.depths; }

    void StoreRowThroughImage() {
        const auto address = Address(depthPlane);
        const std::array<std::uint32_t, 8> texture{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | ((kind.TexelBytes() == 2u ? 7u : 22u) << 20u) | (((Extent.width - 1u) & 3u) << 30u), ((Extent.width - 1u) >> 2u) | ((Extent.height - 1u) << 14u), 0xfacu | (24u << 20u) | (9u << 28u), 0u, 0u, 0u, 0u};
        std::vector<std::uint32_t> userData(16, 0u);
        std::ranges::copy(texture, userData.begin() + 4);
        Dispatch(device, StoreRowCode, userData, {{RowTexels, 1, 1}, 0, {false, false, false}, false, 1}, 1);
        std::fill_n(depths.begin(), RowTexels, Encode(1.0f));
    }

    void DropHtile() {
        surface.htile = 0u;
        surface.stencil = 0u;
        surface.htileStencil = false;
        surface.format = kind.TexelBytes() == 2u ? VK_FORMAT_D16_UNORM : VK_FORMAT_D32_SFLOAT;
    }

    void ExpectPlane(float depth) { depths.assign(Texels, Encode(depth)); }

    void BindWith(const Target& next) {
        auto layers = *DepthFastClearHarness::TargetState(surface, {}, Extent, std::span(Pixels).first(Texels * 4u)).depth;
        layers.layers = 2;
        layers.depthSlicePitch = static_cast<std::uint32_t>(next.surface.depth - surface.depth);
        layers.stencilSlicePitch = static_cast<std::uint32_t>(next.surface.stencil - surface.stencil);
        layers.htileSlicePitch = next.surface.htile - surface.htile;
        static_cast<void>(AgcDriver::Graphics::DepthSurfaceView(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), layers, false));
    }

    void ExpectDepth(const std::string& when) {
        static_cast<void>(Draw({}));
        const auto wrong = Mismatches([&](std::size_t texel) { return Decode(depths[texel]) > 0.5f; });
        Require(wrong == 0u, std::to_string(wrong) + " of " + std::to_string(Texels) + " texels of the " + name + " compare with depth 0.5 as another depth " + when);
    }

    void ExpectStencil(const std::string& when) {
        if (!kind.Stencil()) return;
        static_cast<void>(Draw({.depthTest = false, .stencilTest = true, .stencil = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL, 0xffu, 0u, Reference}}));
        const auto wrong = Mismatches([&](std::size_t texel) { return stencils[texel] == Reference; });
        Require(wrong == 0u, std::to_string(wrong) + " of " + std::to_string(Texels) + " texels of the " + name + " compare with stencil 2 as another stencil " + when);
    }

    void Expect(const std::string& when) {
        ExpectDepth(when);
        ExpectStencil(when);
    }

    void ExpectMemory(const std::string& when) {
        AgcDriver::Graphics::FlushDepthPlanes(Address(depthPlane), depthLayout.Bytes());
        if (kind.Stencil()) AgcDriver::Graphics::FlushDepthPlanes(Address(stencilPlane), stencilLayout.Bytes());
        device.WaitIdle();
        AgcDriver::GuestMemory::BumpCollectEpoch();
        std::vector<std::byte> packed(Texels * kind.TexelBytes());
        depthLayout.Detile({depthPlane, depthLayout.Bytes()}, packed);
        std::size_t wrong = 0;
        for (std::size_t texel = 0; texel < Texels; ++texel) wrong += std::memcmp(packed.data() + texel * kind.TexelBytes(), &depths[texel], kind.TexelBytes()) != 0 ? 1u : 0u;
        Require(wrong == 0u, std::to_string(wrong) + " of " + std::to_string(Texels) + " depths in the memory of the " + name + " are wrong " + when);
        if (!kind.Stencil()) return;
        std::vector<std::uint8_t> stored(Texels);
        stencilLayout.Detile({stencilPlane, stencilLayout.Bytes()}, std::as_writable_bytes(std::span(stored)));
        wrong = 0;
        for (std::size_t texel = 0; texel < Texels; ++texel) wrong += stored[texel] != stencils[texel] ? 1u : 0u;
        Require(wrong == 0u, std::to_string(wrong) + " of " + std::to_string(Texels) + " stencils in the memory of the " + name + " are wrong " + when);
    }

    std::uint32_t Draw(const DrawOptions& options) { return DepthFastClearHarness::Draw(device, shaders, surface, options, Extent, std::span(Pixels).first(Texels * 4u)); }
    std::uint64_t Depth() const { return surface.depth; }
    std::uint64_t StencilAddress() const { return Address(stencilPlane); }
    std::uint64_t Htile() const { return surface.htile; }
    std::size_t StencilBytes() const { return stencilLayout.Bytes(); }

private:
    std::uint32_t Encode(float depth) const { return kind.TexelBytes() == 2u ? static_cast<std::uint32_t>(depth * 65535.0f + 0.5f) : std::bit_cast<std::uint32_t>(depth); }
    float Decode(std::uint32_t texel) const { return kind.TexelBytes() == 2u ? static_cast<float>(texel) / 65535.0f : std::bit_cast<float>(texel); }

    template <typename Passes>
    std::size_t Mismatches(const Passes& passes) const {
        std::size_t wrong = 0;
        for (std::size_t texel = 0; texel < Texels; ++texel) wrong += (Pixels[texel * 4u] == std::byte{255}) != passes(texel) ? 1u : 0u;
        return wrong;
    }

    AgcDriver::VulkanDevice& device;
    const DepthFastClearHarness::Shaders& shaders;
    Kind kind;
    std::string name;
    ColorTargetLayout depthLayout;
    ColorTargetLayout stencilLayout;
    std::byte* depthPlane;
    std::byte* stencilPlane;
    std::uint32_t* htile;
    std::vector<std::uint32_t> depths;
    std::vector<std::uint8_t> stencils;
    Surface surface{};
};

void TestFirstDraw(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Kind& kind) {
    Target target(device, shaders, kind, kind.Expanded());
    target.Write(5);
    target.DrawOver(Across, 0.25f, 3);
    target.Expect("after a first draw into a part of it");
    target.ExpectMemory("after a first draw into a part of it");
}

void TestFirstTest(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Kind& kind) {
    Target target(device, shaders, kind, kind.Expanded());
    target.Write(7);
    target.Expect("when a first draw only tests it");
    target.Write(77);
    target.Expect("after a CPU write behind a first draw that only tested it");
}

void TestCopied(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Kind& kind) {
    Target source(device, shaders, kind, ClearedHtile);
    source.DrawOver(Whole, 0.75f, 1);
    source.DrawOver(Across, 0.25f, Reference);
    Target copy(device, shaders, kind, ClearedHtile);
    copy.Write(9);
    AgcDriver::Graphics::NoteDepthMetadataFill(copy.Htile(), HtileBytes, ClearedHtile);
    if (kind.Stencil()) AgcDriver::Graphics::NoteDepthMetadataFill(copy.StencilAddress(), copy.StencilBytes(), 0x01010101u);
    copy.CopyFrom(source);
    copy.DrawOver({{0, 0}, {40, 40}}, 0.25f, 3);
    copy.Expect("after dispatches copied a drawn surface into it behind an HTILE clear");
    copy.ExpectMemory("after dispatches copied a drawn surface into it behind an HTILE clear");
}

void TestPendingHtile(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Kind& kind) {
    auto* words = static_cast<std::uint32_t*>(AllocateWatched(HtileBytes));
    std::fill_n(words, HtileBytes / sizeof(*words), kind.Expanded());
    Target target(device, shaders, kind, ClearedHtile);
    target.Write(11);
    if (!target.CopyHtileOnGpu(words)) {
        device.WaitIdle();
        std::printf("the GPU copy of the HTILE of the %s is left out, the device imports no host memory\n", kind.name);
        return;
    }
    target.Expect("behind a GPU copy of its expanded HTILE");
}

void TestCleared(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Kind& kind) {
    Target target(device, shaders, kind, ClearedHtile);
    target.Write(13);
    target.ExpectClear();
    target.ExpectDepth("behind an HTILE clear over older depth");
}

void TestPartlyExpanded(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Kind& kind, std::uint32_t word) {
    Target target(device, shaders, kind, kind.Expanded());
    target.Write(17);
    target.SetHtile(3, word);
    target.ExpectClearDepth();
    if (kind.htileStencil && (word & 0x300u) != 0x300u) target.ExpectClearStencil();
    target.Expect("with one HTILE word " + std::to_string(word & 0xfu) + " that is not expanded");
}

void TestCompressedStencil(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Kind& kind) {
    Target target(device, shaders, kind, kind.Expanded());
    target.Write(19);
    target.SetHtile(3, kind.Expanded() & ~0x200u);
    target.ExpectClearStencil();
    target.Expect("with one HTILE word whose stencil is compressed");
}

void TestOtherStencil(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Kind& kind, bool cleared) {
    Target target(device, shaders, kind, cleared ? ClearedHtile : kind.Expanded());
    Target other(device, shaders, kind, kind.Expanded());
    target.Write(29);
    other.Write(31);
    target.DrawOver(Whole, 0.75f, 3);
    target.DrawOver(Across, 0.25f, 1);
    target.TakeStencilOf(other);
    target.Expect(std::string("through a first binding beside another stencil plane behind ") + (cleared ? "cleared" : "expanded") + " HTILE");
}

void TestUnderDrawnSurface(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Kind& kind, bool drawn) {
    auto* block = static_cast<std::byte*>(AllocateWatched(4u * Unit));
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, {Target::Address(block), 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, 24u}, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.25f, .maxDepth = 0.25f}, LargerExtent, Pixels));
    Target target(device, shaders, kind, kind.Expanded(), block + 2u * Unit);
    target.ExpectPlane(0.25f);
    if (drawn) target.DrawOver({{0, 0}, {40, 40}}, 0.75f, 3);
    const std::string when = drawn ? "after a first draw into a part of it over the unstored second half of a larger drawn plane" : "over the unstored second half of a larger drawn plane";
    target.Expect(when);
    target.ExpectMemory(when);
    AgcDriver::Graphics::FlushDepthPlanes(Target::Address(block), 4u * Unit);
    device.WaitIdle();
    const auto lost = std::ranges::count_if(std::span(reinterpret_cast<const float*>(block), 2u * Unit / sizeof(float)), [](float depth) { return depth != 0.25f; });
    Require(lost == 0, std::to_string(lost) + " texels of a drawn plane were lost below a " + kind.name + " over its second half");
}

std::uint64_t failingAddress = 0;

void FailInPlane(std::uint64_t address, std::size_t bytes) {
    if (address < failingAddress + Unit && failingAddress < address + bytes) throw std::bad_alloc();
}

void TestFailedLoad(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Kind& kind) {
    Target target(device, shaders, kind, kind.Expanded());
    target.Write(23);
    failingAddress = target.Depth();
    AgcDriver::GuestMemory::SetReadGuards(nullptr, &FailInPlane);
    bool failed = false;
    try {
        static_cast<void>(target.Draw({}));
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    AgcDriver::GuestMemory::SetReadGuards(nullptr, nullptr);
    Require(failed, std::string("the injected failure never reached the first load of the ") + kind.name);
    target.Expect("after a first draw that could not read it");
}

std::uint32_t flushesBeforeFailure = 0;
void (*deviceFlush)(std::uint64_t, std::size_t) = nullptr;

void FailInHtile(std::uint64_t address, std::size_t bytes) {
    if (address < failingAddress + HtileBytes && failingAddress < address + bytes && flushesBeforeFailure-- == 0u) throw std::bad_alloc();
    deviceFlush(address, bytes);
}

template <typename Bind>
bool FailsInHtile(const Target& target, std::uint32_t flushes, const Kind& kind, const Bind& bind) {
    failingAddress = target.Htile();
    flushesBeforeFailure = flushes;
    deviceFlush = AgcDriver::GuestMemory::CurrentFlushHook();
    AgcDriver::GuestMemory::SetFlushHook(&FailInHtile);
    bool failed = false;
    try {
        bind();
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    AgcDriver::GuestMemory::SetFlushHook(deviceFlush);
    Require(failed || flushes != 0u, std::string("the injected failure never reached the HTILE of the ") + kind.name);
    return failed;
}

void TestFailedHtile(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Kind& kind) {
    bool failed = true;
    for (std::uint32_t flushes = 0; failed; ++flushes) {
        Target target(device, shaders, kind, kind.Expanded());
        target.Write(37);
        failed = FailsInHtile(target, flushes, kind, [&] { static_cast<void>(target.Draw({})); });
        target.Expect("after a first draw that could not read its HTILE");
    }
}

void TestFailedHtileOtherStencil(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Kind& kind) {
    bool failed = true;
    for (std::uint32_t flushes = 0; failed; ++flushes) {
        Target target(device, shaders, kind, kind.Expanded());
        Target other(device, shaders, kind, kind.Expanded());
        target.Write(41);
        other.Write(43);
        failed = FailsInHtile(target, flushes, kind, [&] { static_cast<void>(target.Draw({})); });
        auto beside = target;
        beside.TakeStencilOf(other);
        beside.Expect("through a binding beside another stencil plane behind a first draw that could not read its HTILE");
        beside.DrawOver(Across, 0.25f, 1);
        target.TakeDepthOf(beside);
        target.Expect("after a draw beside another stencil plane behind a first draw that could not read its HTILE");
    }
}

void TestFailedHtileThenNone(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Kind& kind) {
    bool failed = true;
    for (std::uint32_t flushes = 0; failed; ++flushes) {
        Target target(device, shaders, kind, kind.Expanded());
        target.Write(59);
        target.StoreRowThroughImage();
        failed = FailsInHtile(target, flushes, kind, [&] { static_cast<void>(target.Draw({})); });
        if (!failed) break;
        auto bare = target;
        bare.DropHtile();
        bare.ExpectDepth("bound without HTILE behind a shader's stores and a first draw that could not read its HTILE");
    }
}

void TestFailedLayer(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Kind& kind, std::uint32_t layer) {
    auto behind = kind;
    behind.slice = 1;
    const auto depthBytes = PlaneLayout(kind.TexelBytes(), 0).Bytes();
    const auto stencilBytes = PlaneLayout(1u, 0).Bytes();
    bool failed = true;
    for (std::uint32_t flushes = 0; failed; ++flushes) {
        auto* depth = static_cast<std::byte*>(AllocateWatched(2u * depthBytes));
        auto* stencil = static_cast<std::byte*>(AllocateWatched(2u * stencilBytes));
        Target first(device, shaders, kind, kind.Expanded(), depth, stencil);
        Target second(device, shaders, behind, kind.Expanded(), depth + depthBytes, stencil + stencilBytes);
        first.Write(47);
        second.Write(53);
        failed = FailsInHtile(layer == 0u ? first : second, flushes, kind, [&] { first.BindWith(second); });
        first.BindWith(second);
        const auto loads = AgcDriver::Graphics::StorageTexture::OwnRefreshWork();
        const auto when = "after a first binding of two layers that could not read the HTILE of layer " + std::to_string(layer);
        first.Expect("in layer 0 " + when);
        second.Expect("in layer 1 " + when);
        Require(AgcDriver::Graphics::StorageTexture::OwnRefreshWork() == loads, "a draw into one layer loaded a plane that the binding of both layers had left out " + when);
    }
}

void Run(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Kind& kind) {
    TestFirstDraw(device, shaders, kind);
    TestFirstTest(device, shaders, kind);
    TestCopied(device, shaders, kind);
    TestPendingHtile(device, shaders, kind);
    TestCleared(device, shaders, kind);
    TestPartlyExpanded(device, shaders, kind, ClearedHtile);
    TestPartlyExpanded(device, shaders, kind, CompressedHtile);
    if (kind.htileStencil) TestCompressedStencil(device, shaders, kind);
    if (kind.Stencil()) {
        TestOtherStencil(device, shaders, kind, false);
        TestOtherStencil(device, shaders, kind, true);
    }
    if (kind.TexelBytes() == 4u) {
        TestUnderDrawnSurface(device, shaders, kind, false);
        TestUnderDrawnSurface(device, shaders, kind, true);
    }
    TestFailedLoad(device, shaders, kind);
    TestFailedHtile(device, shaders, kind);
    if (kind.Stencil()) TestFailedHtileOtherStencil(device, shaders, kind);
    if (kind.slice == 0u) {
        if (kind.Stencil() && kind.TexelBytes() == 4u) TestFailedHtileThenNone(device, shaders, kind);
        TestFailedLayer(device, shaders, kind, 0);
        TestFailedLayer(device, shaders, kind, 1);
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!AgcDriver::VulkanDeviceTestAccess::ContextOf(*device).depthRangeUnrestricted) {
            std::puts("skipped, the device has no VK_EXT_depth_range_unrestricted");
            return VulkanTestSkipped;
        }
        const auto shaders = DepthFastClearHarness::Compile(*device);
        constexpr std::array kinds{
            Kind{VK_FORMAT_D32_SFLOAT, false, 0, "Z_32_FLOAT plane"},
            Kind{VK_FORMAT_D32_SFLOAT, false, 1, "second slice of a Z_32_FLOAT plane"},
            Kind{VK_FORMAT_D32_SFLOAT_S8_UINT, false, 0, "Z_32_FLOAT plane with stencil beside its HTILE"},
            Kind{VK_FORMAT_D32_SFLOAT_S8_UINT, true, 0, "Z_32_FLOAT plane with stencil in its HTILE"},
            Kind{VK_FORMAT_D16_UNORM_S8_UINT, false, 0, "Z_16 plane with stencil beside its HTILE"},
            Kind{VK_FORMAT_D16_UNORM_S8_UINT, true, 0, "Z_16 plane with stencil in its HTILE"},
        };
        for (const auto& kind : kinds) Run(*device, shaders, kind);
        std::puts("expanded HTILE depth memory tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
