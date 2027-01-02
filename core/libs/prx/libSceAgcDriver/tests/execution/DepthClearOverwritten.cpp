#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "DepthFastClearHarness.hpp"
#include "VulkanDeviceContext.hpp"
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
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static void Fill(VulkanDevice& device, std::uint64_t base, std::size_t bytes, std::uint32_t pattern, bool notedAfter) {
        const std::shared_ptr<VulkanDevice> borrowed(&device, [](VulkanDevice*) {});
        if (!notedAfter) Graphics::NoteDepthMetadataFill(base, bytes, pattern);
        Driver::Get().storeBufferFill(0, base, bytes, {pattern, pattern, pattern, pattern}, borrowed, false, notedAfter);
    }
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
constexpr VkRect2D Across{{90, 20}, {80, 60}};
constexpr VkRect2D Corner{{0, 0}, {40, 40}};
constexpr VkRect2D Whole{{0, 0}, Extent};
constexpr std::uint32_t Slices = 2;
constexpr std::uint32_t LoadedSwizzle = 24;
constexpr std::uint32_t ClearedHtile = 0xfffffff0u;
constexpr std::uint32_t CopyThreads = 64;
constexpr std::uint8_t Reference = 2;
constexpr std::uint8_t FilledStencil = 1;
constexpr std::uint8_t OldStencil = 4;
alignas(256) std::array<std::byte, Texels * 4u> Pixels{};
alignas(256) constexpr std::array<std::uint32_t, 9> CopyCode{0xd7460001u, 0x04010c10u, 0x34020282u, 0xe0301000u, 0x80000201u, 0xbf8c3f70u, 0xe0701000u, 0x80010201u, 0xbf810000u};

struct Kind {
    VkFormat format;
    bool htileStencil;
    const char* name;

    bool Stencil() const { return format == VK_FORMAT_D32_SFLOAT_S8_UINT || format == VK_FORMAT_D16_UNORM_S8_UINT; }
    std::uint32_t TexelBytes() const { return format == VK_FORMAT_D16_UNORM || format == VK_FORMAT_D16_UNORM_S8_UINT ? 2u : 4u; }
    std::uint32_t Expanded() const { return htileStencil ? 0xffffffffu : 0xfffc000fu; }
};

std::byte* Allocate(std::size_t bytes) {
    void* block = AllocateWatched(bytes, Unit);
    Require(block != nullptr, "the guest memory of the test is not write-watched");
    GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    return static_cast<std::byte*>(block);
}

std::uint64_t Address(const void* pointer) { return reinterpret_cast<std::uintptr_t>(pointer); }

struct Planes {
    explicit Planes(const Kind& kind)
        : depthLayout{Extent.width, Extent.height, ColorTileMode::Z64KBX, kind.TexelBytes(), 0u}, stencilLayout{Extent.width, Extent.height, ColorTileMode::Z64KBX, 1u, 0u},
          depth(Allocate(Slices * depthLayout.Bytes())), stencil(Allocate(Slices * stencilLayout.Bytes())), htile(Allocate(Slices * HtileBytes)) {}

    ColorTargetLayout depthLayout;
    ColorTargetLayout stencilLayout;
    std::byte* depth;
    std::byte* stencil;
    std::byte* htile;
};

class Target {
public:
    Target(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Kind& kind, std::uint32_t swizzle = LoadedSwizzle)
        : device(device), shaders(shaders), kind(kind), planes(kind), depths(Texels, Encode(0.0f)), stencils(Texels, 0u) {
        surface = {Address(planes.depth), kind.Stencil() ? Address(planes.stencil) : 0u, Address(planes.htile), kind.htileStencil, kind.format, 0, 0, swizzle};
        StoreHtile(ClearedHtile);
        ExpectFilled();
    }

    void DrawOver(const VkRect2D& rect, float depth, std::uint8_t stencil) {
        const VkStencilOpState replace{VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_REPLACE, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, stencil};
        const auto covered = Draw({.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .stencilTest = kind.Stencil(), .stencil = replace, .minDepth = depth, .maxDepth = depth, .scissor = rect});
        Require(covered == rect.extent.width * rect.extent.height, "a draw into the " + Name() + " did not cover its rectangle");
        for (std::uint32_t y = 0; y < rect.extent.height; ++y) {
            const auto row = static_cast<std::ptrdiff_t>((rect.offset.y + y) * Extent.width + rect.offset.x);
            std::fill_n(depths.begin() + row, rect.extent.width, Encode(depth));
            std::fill_n(stencils.begin() + row, rect.extent.width, stencil);
        }
    }

    void FillHtile(std::uint32_t word, bool notedAfter = true) { AgcDriver::DriverDetail::DriverTestAccess::Fill(device, Address(planes.htile), HtileBytes, word, notedAfter); }
    void NoteHtile(std::uint32_t word) { AgcDriver::Graphics::NoteDepthMetadataFill(Address(planes.htile), HtileBytes, word); }

    void ClearSecondSlice() {
        const auto metadata = static_cast<std::size_t>(AgcDriver::Graphics::DepthHtileBytes(State()));
        AgcDriver::DriverDetail::DriverTestAccess::Fill(device, Address(planes.htile) + metadata, metadata, ClearedHtile, true);
        if (kind.Stencil()) AgcDriver::DriverDetail::DriverTestAccess::Fill(device, Address(planes.stencil) + planes.stencilLayout.Bytes(), planes.stencilLayout.Bytes(), FilledStencil * 0x01010101u, true);
    }

    void FillStencil(bool notedAfter = true) {
        if (kind.Stencil()) AgcDriver::DriverDetail::DriverTestAccess::Fill(device, Address(planes.stencil), planes.stencilLayout.Bytes(), FilledStencil * 0x01010101u, notedAfter);
    }

    void FillDepth(float depth, bool notedAfter = true) {
        const auto texel = Encode(depth);
        AgcDriver::DriverDetail::DriverTestAccess::Fill(device, Address(planes.depth), planes.depthLayout.Bytes(), kind.TexelBytes() == 2u ? texel * 0x10001u : texel, notedAfter);
    }

    bool Watched() const { return AgcDriver::GuestMemory::Watched(Address(planes.depth), planes.depthLayout.Bytes()); }

    void ExpectFilled() {
        depths.assign(Texels, Encode(1.0f));
        stencils.assign(Texels, FilledStencil);
    }

    void NoteDepthFill(float depth) {
        const auto texel = Encode(depth);
        const auto word = kind.TexelBytes() == 2u ? texel * 0x10001u : texel;
        AgcDriver::Graphics::NoteDepthMetadataFill(Address(planes.depth), planes.depthLayout.Bytes(), word);
    }

    void StoreDepthFill(float depth) {
        const auto texel = Encode(depth);
        std::ranges::fill(std::span(reinterpret_cast<std::uint32_t*>(planes.depth), planes.depthLayout.Bytes() / sizeof(texel)), kind.TexelBytes() == 2u ? texel * 0x10001u : texel);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    void ExpectStencilsOf(const Target& source) { stencils = source.stencils; }
    void ExpectDepths(float depth) { depths.assign(Texels, Encode(depth)); }
    void ExpectStencils(std::uint8_t stencil) { stencils.assign(Texels, stencil); }

    void CopyToSecondSlice(const Target& source) const {
        Record(source.planes.depth, planes.depth + planes.depthLayout.Bytes(), planes.depthLayout.Bytes());
        if (kind.Stencil()) Record(source.planes.stencil, planes.stencil + planes.stencilLayout.Bytes(), planes.stencilLayout.Bytes());
        const auto metadata = static_cast<std::size_t>(AgcDriver::Graphics::DepthHtileBytes(State()));
        Record(source.planes.htile, planes.htile + metadata, metadata);
    }

    void StoreUniform(float depth, std::uint8_t stencil) {
        StoreDepthFill(depth);
        std::memset(planes.stencil, stencil, planes.stencilLayout.Bytes());
        StoreHtile(kind.Expanded());
        ExpectDepths(depth);
    }

    std::uint32_t PassingInSecondSlice(bool stencil) const {
        auto second = surface;
        second.depth += planes.depthLayout.Bytes();
        if (kind.Stencil()) second.stencil += planes.stencilLayout.Bytes();
        second.htile += AgcDriver::Graphics::DepthHtileBytes(State());
        second.slice = 1;
        const VkStencilOpState equal{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL, 0xffu, 0u, Reference};
        return DepthFastClearHarness::Draw(device, shaders, second, stencil ? DrawOptions{.depthTest = false, .stencilTest = true, .stencil = equal} : DrawOptions{.depthCompare = VK_COMPARE_OP_GREATER}, Extent, Pixels);
    }

    void CopyPlanes(const Target& source) {
        CopyDepth(source);
        CopyStencil(source);
    }

    void CopyDepth(const Target& source) {
        Record(source.planes.depth, planes.depth, planes.depthLayout.Bytes());
        depths = source.depths;
    }

    void CopyStencil(const Target& source) {
        if (!kind.Stencil()) return;
        Record(source.planes.stencil, planes.stencil, planes.stencilLayout.Bytes());
        stencils = source.stencils;
    }

    void CopyHtile(const Target& source) { Record(source.planes.htile, planes.htile, HtileBytes); }

    void CopyHtileAsNotedCopy(const Target& source) {
        AgcDriver::Graphics::NoteCopyDestination(Address(planes.htile), HtileBytes);
        int path = 0;
        {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            path = device.CopyBuffer(Address(planes.htile), Address(source.planes.htile), HtileBytes, 0, std::numeric_limits<std::size_t>::max(), 0, 0, 0, [](std::span<const std::byte>, std::uint64_t) {}).path;
        }
        if (path == 1 || path == 3) return;
        device.WaitIdle();
        std::memcpy(planes.htile, source.planes.htile, HtileBytes);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    void StoreHtile(std::uint32_t word, std::size_t first = 0) {
        const auto words = std::span(reinterpret_cast<std::uint32_t*>(planes.htile), HtileBytes / sizeof(word));
        std::ranges::fill(words.subspan(first, first == 0 ? words.size() : 1u), word);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    void StorePlanes(const Target& source) {
        std::memcpy(planes.depth, source.planes.depth, planes.depthLayout.Bytes());
        std::memcpy(planes.stencil, source.planes.stencil, planes.stencilLayout.Bytes());
        depths = source.depths;
        stencils = source.stencils;
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    void Store(std::uint32_t slices = 1) {
        static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(Address(planes.depth), slices * planes.depthLayout.Bytes()));
        if (kind.Stencil()) static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(Address(planes.stencil), slices * planes.stencilLayout.Bytes()));
        device.WaitIdle();
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    void UseStencilOf(const Target& other) { surface.stencil = Address(other.planes.stencil); }
    void UseOwnStencil() { surface.stencil = Address(planes.stencil); }

    void Expect(const std::string& when) {
        ExpectDepth(when);
        ExpectStencil(when);
        ExpectMemory(when);
    }

    void ExpectDepth(const std::string& when) {
        static_cast<void>(Draw({}));
        Compare([&](std::size_t texel) { return Decode(depths[texel]) > 0.5f; }, "depth 0.5 as another depth ", when);
    }

    void ExpectStencil(const std::string& when) {
        if (!kind.Stencil()) return;
        static_cast<void>(Draw({.depthTest = false, .stencilTest = true, .stencil = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL, 0xffu, 0u, Reference}}));
        Compare([&](std::size_t texel) { return stencils[texel] == Reference; }, "stencil 2 as another stencil ", when);
    }

    void ExpectMemory(const std::string& when) {
        Store();
        std::vector<std::byte> packed(Texels * kind.TexelBytes());
        planes.depthLayout.Detile({planes.depth, planes.depthLayout.Bytes()}, packed);
        std::size_t wrong = 0;
        for (std::size_t texel = 0; texel < Texels; ++texel) wrong += std::memcmp(packed.data() + texel * kind.TexelBytes(), &depths[texel], kind.TexelBytes()) != 0 ? 1u : 0u;
        Require(wrong == 0u, std::to_string(wrong) + " of " + std::to_string(Texels) + " depths in the memory of the " + Name() + " are wrong " + when);
        if (!kind.Stencil()) return;
        std::vector<std::uint8_t> stored(Texels);
        planes.stencilLayout.Detile({planes.stencil, planes.stencilLayout.Bytes()}, std::as_writable_bytes(std::span(stored)));
        wrong = 0;
        for (std::size_t texel = 0; texel < Texels; ++texel) wrong += stored[texel] != stencils[texel] ? 1u : 0u;
        Require(wrong == 0u, std::to_string(wrong) + " of " + std::to_string(Texels) + " stencils in the memory of the " + Name() + " are wrong " + when);
    }

    void Sample(bool stencil, std::uint32_t slices = 1, bool narrower = false) const {
        if (stencil && !kind.Stencil()) return;
        const auto width = narrower ? Extent.width / 2u : Extent.width;
        const std::array<std::uint32_t, 8> words{0, 0, 0, 0, width, Extent.height, stencil ? 1u : kind.TexelBytes(), 0};
        AgcDriver::Graphics::GuestTextureResource resource{};
        resource.baseAddress = Address(stencil ? planes.stencil : planes.depth);
        resource.width = width;
        resource.height = Extent.height;
        resource.mipCount = 1;
        resource.dimension = slices > 1 ? AgcDriver::Graphics::TextureDimension::k2DArray : AgcDriver::Graphics::TextureDimension::k2D;
        resource.depthOrLastArray = slices - 1u;
        resource.tileMode = AgcDriver::Graphics::TextureTileMode::kZ64KBX;
        resource.format = stencil ? 5u : kind.TexelBytes() == 2u ? 7u : 22u;
        const auto texture = AgcDriver::Graphics::DepthSurfaceTexture(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), words, resource, {});
        Require((texture == nullptr) == narrower, "the " + Name() + (narrower ? " was sampled as a depth surface through a narrower texture" : " was not sampled as a depth surface"));
    }

    void BindLayers() {
        auto layers = State();
        layers.layers = Slices;
        layers.lastSlice = Slices - 1u;
        static_cast<void>(AgcDriver::Graphics::DepthSurfaceView(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), layers, false, kind.Stencil()));
    }

    void ExpandFrom(const Target& source) {
        AgcDriver::Graphics::RunDepthExpandPass(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), {source.State(), Address(planes.depth), kind.Stencil() ? Address(planes.stencil) : 0u});
        depths = source.depths;
        stencils = source.stencils;
        AgcDriver::Graphics::StorageTexture::FlushAllPending("test");
        device.WaitIdle();
    }

    AgcDriver::Graphics::DepthTarget State() const { return *DepthFastClearHarness::TargetState(surface, {}, Extent, Pixels).depth; }

    std::uint32_t Draw(const DrawOptions& options) { return DepthFastClearHarness::Draw(device, shaders, surface, options, Extent, Pixels); }
    std::uint64_t Htile() const { return surface.htile; }

private:
    std::string Name() const { return kind.name; }
    std::uint32_t Encode(float depth) const { return kind.TexelBytes() == 2u ? static_cast<std::uint32_t>(depth * 65535.0f + 0.5f) : std::bit_cast<std::uint32_t>(depth); }
    float Decode(std::uint32_t texel) const { return kind.TexelBytes() == 2u ? static_cast<float>(texel) / 65535.0f : std::bit_cast<float>(texel); }

    template <typename Passes>
    void Compare(const Passes& passes, const char* as, const std::string& when) const {
        std::size_t wrong = 0;
        for (std::size_t texel = 0; texel < Texels; ++texel) wrong += (Pixels[texel * 4u] == std::byte{255}) != passes(texel) ? 1u : 0u;
        Require(wrong == 0u, std::to_string(wrong) + " of " + std::to_string(Texels) + " texels of the " + Name() + " compare with " + as + when);
    }

    void Record(const std::byte* source, const std::byte* destination, std::size_t bytes) const {
        std::vector<std::uint32_t> userData(16, 0u);
        const auto describe = [&](std::size_t at, std::uint64_t address) {
            const std::array<std::uint32_t, 4> descriptor{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), static_cast<std::uint32_t>(bytes), 0x31016facu};
            std::ranges::copy(descriptor, userData.begin() + static_cast<std::ptrdiff_t>(at));
        };
        describe(0, Address(source));
        describe(4, Address(destination));
        const std::span<const std::uint32_t> code(CopyCode);
        const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{Address(code.data()), std::as_bytes(code)}}};
        const ShaderRecompiler::ShaderComputeStageInfo compute{{CopyThreads, 1, 1}, 0, {true, false, false}, false, 1};
        ShaderRecompiler::RecompileRequest request{
            {ShaderRecompiler::ShaderStage::Compute, Address(code.data()), code, 0, {}},
            {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
            device.Target(),
            {0, 0, 0, 128}
        };
        request.useCache = false;
        const auto result = ShaderRecompiler::Recompile(request);
        device.Dispatch(result, static_cast<std::uint32_t>(bytes / (CopyThreads * 4u)), 1, 1, {}, Address(code.data()));
    }

    AgcDriver::VulkanDevice& device;
    const DepthFastClearHarness::Shaders& shaders;
    Kind kind;
    Planes planes;
    std::vector<std::uint32_t> depths;
    std::vector<std::uint8_t> stencils;
    Surface surface{};
};

enum class Before { Drawn, Stored, Replaced };

struct Scene {
    Scene(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const Kind& kind, Before before) : source(device, shaders, kind), target(device, shaders, kind), other(device, shaders, kind) {
        source.FillStencil();
        source.DrawOver(Whole, 0.75f, 1);
        source.DrawOver(Across, 0.25f, Reference);
        source.Store();
        target.FillStencil();
        target.DrawOver(Whole, 0.25f, 3);
        target.DrawOver(Across, 0.75f, OldStencil);
        if (before != Before::Drawn) target.Store();
        if (before != Before::Replaced) return;
        target.UseStencilOf(other);
        static_cast<void>(target.Draw({}));
        target.UseOwnStencil();
    }

    void Clear(bool notedAfter = true) {
        target.FillHtile(ClearedHtile, notedAfter);
        target.FillStencil(notedAfter);
        target.ExpectFilled();
    }

    Target source;
    Target target;
    Target other;
};

using Shaders = DepthFastClearHarness::Shaders;

const char* Describe(Before before) {
    return before == Before::Drawn ? " a drawn surface" : before == Before::Stored ? " a stored surface" : " a surface whose depth plane another stencil plane was bound with";
}

enum class Htile { Dispatch, NotedCopy };

void Copy(Target& target, const Target& source, Htile htile) {
    target.CopyPlanes(source);
    if (htile == Htile::Dispatch) target.CopyHtile(source);
    else target.CopyHtileAsNotedCopy(source);
}

void TestCopied(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind, Before before, bool notedAfter, Htile htile) {
    Scene scene(device, shaders, kind, before);
    scene.Clear(notedAfter);
    Copy(scene.target, scene.source, htile);
    scene.target.DrawOver(Corner, 0.25f, 3);
    scene.target.Expect(std::string(htile == Htile::Dispatch ? "after dispatches copied a drawn surface over the clear of" : "after dispatches and a noted HTILE copy copied a drawn surface over the clear of") + Describe(before));
}

void TestCopiedOn(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind, Before before) {
    Scene scene(device, shaders, kind, before);
    scene.Clear();
    Copy(scene.target, scene.source, Htile::Dispatch);
    Copy(scene.other, scene.target, Htile::Dispatch);
    const auto when = std::string("after dispatches copied a drawn surface over the clear of") + Describe(before) + " and on to another one";
    scene.other.ExpectMemory(when + ", stored there");
    scene.target.ExpectMemory(when);
    scene.target.Expect(when);
}

void TestSampled(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind, Before before, bool copied) {
    for (const bool stencil : {false, true}) {
        if (stencil && copied && before == Before::Replaced && device.DriverId() == VK_DRIVER_ID_MESA_LLVMPIPE) {
            std::printf("%s: stencil sampled before the depth plane returns from another surface not tested: llvmpipe copies whole depth-stencil texels in depth-aspect image copies\n", kind.name);
            continue;
        }
        Scene scene(device, shaders, kind, before);
        scene.Clear();
        if (copied) Copy(scene.target, scene.source, Htile::Dispatch);
        scene.target.Sample(stencil);
        scene.target.Expect(std::string(stencil ? "with its stencil" : "with its depth") + (copied ? " sampled after dispatches copied a drawn surface over the clear of" : " sampled after a clear of") + Describe(before));
    }
}

void TestLayers(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind, bool copied) {
    Target source(device, shaders, kind);
    Target target(device, shaders, kind);
    source.FillStencil();
    source.DrawOver(Whole, 0.75f, 1);
    source.DrawOver(Across, 0.25f, Reference);
    source.Store();
    target.BindLayers();
    target.FillStencil();
    target.DrawOver(Whole, 0.25f, 3);
    target.Store();
    target.FillHtile(ClearedHtile);
    target.FillStencil();
    target.ExpectFilled();
    if (copied) Copy(target, source, Htile::Dispatch);
    target.BindLayers();
    target.Expect(copied ? "bound with a second slice after dispatches copied a drawn surface over its clear" : "bound with a second slice after its clear");
}

void TestSampledLayers(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind) {
    for (const bool stencil : {false, true}) {
        if (stencil && !kind.Stencil()) continue;
        Target source(device, shaders, kind);
        Target target(device, shaders, kind);
        source.StoreUniform(0.25f, Reference);
        static_cast<void>(target.Draw({}));
        static_cast<void>(target.PassingInSecondSlice(stencil));
        target.Store(Slices);
        target.ClearSecondSlice();
        target.CopyToSecondSlice(source);
        target.Sample(stencil, Slices);
        const auto passing = target.PassingInSecondSlice(stencil);
        Require(passing == Texels, std::to_string(Texels - passing) + " texels of the second slice of the " + kind.name + " lost the " + (stencil ? "stencil" : "depth") + " that dispatches copied over its clear when it was sampled as an array");
    }
}

void TestExpanded(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind, Before before, bool copied) {
    if (before == Before::Replaced || kind.TexelBytes() == 2u) return;
    Scene scene(device, shaders, kind, before);
    scene.Clear();
    if (copied) Copy(scene.target, scene.source, Htile::Dispatch);
    Target expanded(device, shaders, kind);
    expanded.ExpandFrom(scene.target);
    expanded.ExpectMemory(std::string(copied ? "expanded from another one after dispatches copied a drawn surface over the clear of" : "expanded from another one after the clear of") + Describe(before));
}

void TestStoredByCpu(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind) {
    Scene scene(device, shaders, kind, Before::Stored);
    scene.Clear();
    device.WaitIdle();
    if (!scene.target.Watched()) return;
    scene.target.StorePlanes(scene.source);
    scene.target.StoreHtile(kind.Expanded());
    scene.target.Expect("after the CPU stored a surface over its clear");
}

void TestStencilOverHtileClear(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind, bool sampled) {
    Scene scene(device, shaders, kind, Before::Stored);
    scene.target.FillHtile(0u);
    device.WaitIdle();
    if (!scene.target.Watched()) return;
    scene.target.StorePlanes(scene.source);
    if (sampled) scene.target.Sample(true, 1, true);
    scene.target.StoreHtile(kind.Expanded());
    scene.target.Expect(sampled ? "after the CPU stored a surface over an HTILE clear of both planes and its stencil was read through a narrower texture" : "after the CPU stored a surface over an HTILE clear of both planes");
}

void TestStoredBeforeClear(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind) {
    Scene scene(device, shaders, kind, Before::Stored);
    scene.target.StorePlanes(scene.source);
    scene.target.StoreHtile(kind.Expanded());
    scene.target.NoteHtile(0u);
    scene.target.ExpectDepths(1.0f);
    if (kind.htileStencil) scene.target.ExpectStencils(0);
    const std::string when = "after the CPU stored a surface before its HTILE clear was noted";
    scene.target.ExpectDepth(when);
    if (!kind.htileStencil || scene.target.Watched()) scene.target.ExpectStencil(when);
}

void TestOtherStencil(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind) {
    if (!kind.Stencil()) return;
    Scene scene(device, shaders, kind, Before::Stored);
    scene.Clear();
    Copy(scene.target, scene.source, Htile::Dispatch);
    scene.target.UseStencilOf(scene.other);
    scene.target.ExpectDepth("through a first binding beside another stencil plane after dispatches copied a drawn surface over the clear");
}

void TestOtherDepth(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind) {
    if (!kind.Stencil()) return;
    Scene scene(device, shaders, kind, Before::Stored);
    scene.other.StoreHtile(kind.Expanded());
    scene.Clear();
    Copy(scene.target, scene.source, Htile::Dispatch);
    scene.other.UseStencilOf(scene.target);
    scene.other.ExpectStencilsOf(scene.source);
    scene.other.ExpectStencil("through a first binding beside another depth plane after dispatches copied a drawn surface over the clear");
}

void TestStillCleared(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind, Before before, bool copied, bool settled) {
    Scene scene(device, shaders, kind, before);
    if (copied) Copy(scene.target, scene.source, Htile::Dispatch);
    scene.Clear();
    if (settled) device.WaitIdle();
    const auto when = std::string(copied ? "after a clear over dispatch results in" : "after a clear of") + Describe(before);
    const auto loads = AgcDriver::Graphics::StorageTexture::OwnRefreshWork();
    scene.target.ExpectDepth(when);
    Require(AgcDriver::Graphics::StorageTexture::OwnRefreshWork() == loads, "the " + std::string(kind.name) + " was loaded from memory " + when);
    scene.target.Expect(when);
}

void TestHtileExpandedAlone(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind) {
    Scene scene(device, shaders, kind, Before::Stored);
    scene.Clear();
    device.WaitIdle();
    scene.target.StoreHtile(kind.Expanded());
    scene.target.Expect("with expanded HTILE over planes nothing wrote after their clear");
}

void TestPlaneWithoutHtile(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind) {
    Scene scene(device, shaders, kind, Before::Stored);
    scene.Clear();
    scene.target.CopyDepth(scene.source);
    scene.target.ExpectFilled();
    scene.target.ExpectDepth("after dispatches wrote a depth plane whose HTILE still reads as cleared");
}

void TestPartlyExpanded(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind) {
    Scene scene(device, shaders, kind, Before::Stored);
    scene.Clear();
    scene.target.CopyDepth(scene.source);
    scene.target.ExpectFilled();
    device.WaitIdle();
    scene.target.StoreHtile(kind.Expanded());
    scene.target.StoreHtile(ClearedHtile, 3);
    scene.target.ExpectDepth("after dispatches wrote a depth plane with one HTILE word that still reads as cleared");
}

void TestStencilAlone(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind) {
    if (!kind.Stencil() || kind.htileStencil) return;
    for (const auto before : {Before::Drawn, Before::Replaced}) {
        Scene scene(device, shaders, kind, before);
        scene.target.FillStencil();
        scene.target.CopyStencil(scene.source);
        scene.target.Expect(std::string("after a dispatch wrote the stencil plane over its clear beside the depth of") + Describe(before));
    }
}

void TestFilledAgain(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind) {
    if (kind.TexelBytes() == 2u) return;
    Scene scene(device, shaders, kind, Before::Stored);
    scene.target.FillDepth(0.25f);
    scene.target.FillDepth(2.0f);
    scene.target.ExpectDepths(2.0f);
    scene.target.ExpectDepth("after a fill of the depth plane with a value outside the depth range over an earlier fill");
}

void TestDepthFill(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind, bool copied, Before before, bool notedAfter) {
    Scene scene(device, shaders, kind, before);
    scene.target.FillDepth(0.75f, notedAfter);
    scene.target.ExpectDepths(0.75f);
    if (copied) scene.target.CopyDepth(scene.source);
    scene.target.ExpectDepth(std::string(copied ? "after a dispatch wrote the depth plane over its fill in" : "after a fill of the depth plane of") + Describe(before));
}

void TestRestored(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind) {
    Scene scene(device, shaders, kind, Before::Stored);
    scene.source.CopyPlanes(scene.target);
    device.WaitIdle();
    scene.target.DrawOver(Whole, 0.5f, 3);
    scene.target.FillDepth(0.75f);
    scene.target.FillStencil();
    scene.target.CopyPlanes(scene.source);
    scene.target.Expect("after dispatches brought back what its memory held before a draw and a fill");
}

void TestFinishedDepthFill(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind) {
    Scene scene(device, shaders, kind, Before::Stored);
    scene.target.FillDepth(0.75f);
    device.WaitIdle();
    scene.target.ExpectDepths(0.75f);
    const std::string when = "after a finished fill of its depth plane";
    const auto loads = AgcDriver::Graphics::StorageTexture::OwnRefreshWork();
    scene.target.ExpectDepth(when);
    Require(AgcDriver::Graphics::StorageTexture::OwnRefreshWork() == loads, "the " + std::string(kind.name) + " was loaded from memory " + when);
}

void TestNeverLoaded(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind) {
    Target source(device, shaders, kind);
    Target target(device, shaders, kind, 0u);
    source.DrawOver(Whole, 0.25f, 1);
    source.Store();
    target.DrawOver(Whole, 0.25f, 3);
    target.FillHtile(ClearedHtile);
    target.CopyDepth(source);
    target.CopyHtile(source);
    target.ExpectDepths(1.0f);
    target.ExpectDepth("after dispatches wrote a depth plane with a layout that is not loaded from memory over its clear");
}

void TestUnmarkedDepthFill(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind) {
    for (const bool dispatched : {false, true}) {
        Scene scene(device, shaders, kind, Before::Stored);
        scene.source.StoreUniform(0.75f, Reference);
        scene.target.NoteDepthFill(0.75f);
        if (dispatched) scene.target.CopyDepth(scene.source);
        else scene.target.StoreDepthFill(0.75f);
        scene.target.ExpectDepths(0.75f);
        const auto when = std::string(dispatched ? "after a dispatch" : "after the CPU") + " stored a fill of its depth plane that was noted before";
        const auto loads = AgcDriver::Graphics::StorageTexture::OwnRefreshWork();
        scene.target.ExpectDepth(when);
        Require(AgcDriver::Graphics::StorageTexture::OwnRefreshWork() == loads, "the " + std::string(kind.name) + " was loaded from memory " + when);
    }
}

void TestDroppedShaderClear(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind) {
    Scene scene(device, shaders, kind, Before::Stored);
    scene.Clear();
    Copy(scene.target, scene.source, Htile::Dispatch);
    AgcDriver::Graphics::HtileFillNote note{};
    static_cast<void>(AgcDriver::Graphics::NoteHtileDepthClear(scene.target.Htile(), HtileBytes, 0u, note));
    AgcDriver::Graphics::DropHtileFill(note);
    scene.target.Expect("after dispatches copied a drawn surface over its clear and an HTILE clear by a shader was noted and dropped");
}

void TestShaderClear(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind, bool copied, Before before) {
    Scene scene(device, shaders, kind, before);
    device.WaitIdle();
    scene.target.StoreHtile(ClearedHtile);
    static_cast<void>(AgcDriver::Graphics::NoteHtileDepthClear(scene.target.Htile(), HtileBytes));
    scene.target.ExpectDepths(1.0f);
    if (copied) {
        scene.target.CopyDepth(scene.source);
        scene.target.CopyHtile(scene.source);
    }
    scene.target.ExpectDepth(std::string(copied ? "after dispatches copied a drawn surface over an HTILE clear by a shader of" : "after an HTILE clear by a shader of") + Describe(before));
}

using Test = void (*)(AgcDriver::VulkanDevice&, const Shaders&, const Kind&);

int failures = 0;
int cases = 0;

template <typename Action>
void Check(const Action& action) {
    ++cases;
    try {
        action();
    } catch (const std::exception& error) {
        ++failures;
        std::cerr << error.what() << '\n';
    }
}

void Run(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Kind& kind) {
    for (const auto before : {Before::Drawn, Before::Stored, Before::Replaced}) {
        if (before == Before::Replaced && !kind.Stencil()) continue;
        Check([&] { TestCopied(device, shaders, kind, before, true, Htile::Dispatch); });
        Check([&] { TestCopied(device, shaders, kind, before, false, Htile::Dispatch); });
        Check([&] { TestCopied(device, shaders, kind, before, true, Htile::NotedCopy); });
        Check([&] { TestCopiedOn(device, shaders, kind, before); });
        for (const bool copied : {false, true}) {
            Check([&] { TestStillCleared(device, shaders, kind, before, copied, false); });
            Check([&] { TestStillCleared(device, shaders, kind, before, copied, true); });
            Check([&] { TestDepthFill(device, shaders, kind, copied, before, true); });
            Check([&] { TestDepthFill(device, shaders, kind, copied, before, false); });
            Check([&] { TestShaderClear(device, shaders, kind, copied, before); });
            Check([&] { TestSampled(device, shaders, kind, before, copied); });
            Check([&] { TestExpanded(device, shaders, kind, before, copied); });
        }
    }
    for (const bool copied : {false, true}) Check([&] { TestLayers(device, shaders, kind, copied); });
    if (kind.htileStencil) for (const bool sampled : {false, true}) Check([&] { TestStencilOverHtileClear(device, shaders, kind, sampled); });
    for (const Test test : std::initializer_list<Test>{TestStoredByCpu, TestStoredBeforeClear, TestSampledLayers, TestOtherStencil, TestOtherDepth, TestHtileExpandedAlone, TestFilledAgain, TestRestored, TestFinishedDepthFill, TestUnmarkedDepthFill, TestNeverLoaded, TestDroppedShaderClear, TestPlaneWithoutHtile, TestPartlyExpanded, TestStencilAlone}) Check([&] { test(device, shaders, kind); });
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto shaders = DepthFastClearHarness::Compile(*device);
        constexpr std::array kinds{
            Kind{VK_FORMAT_D32_SFLOAT, false, "Z_32_FLOAT plane"},
            Kind{VK_FORMAT_D32_SFLOAT_S8_UINT, false, "Z_32_FLOAT plane with stencil beside its HTILE"},
            Kind{VK_FORMAT_D32_SFLOAT_S8_UINT, true, "Z_32_FLOAT plane with stencil in its HTILE"},
            Kind{VK_FORMAT_D16_UNORM, false, "Z_16 plane"},
            Kind{VK_FORMAT_D16_UNORM_S8_UINT, false, "Z_16 plane with stencil beside its HTILE"},
        };
        for (const auto& kind : kinds) Run(*device, shaders, kind);
        std::printf("overwritten depth clear tests: %d of %d cases passed\n", cases - failures, cases);
        return failures == 0 ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
