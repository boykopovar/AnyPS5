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
#include <new>
#include <span>
#include <string>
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
constexpr std::size_t Units = 4;
constexpr VkExtent2D Extent{448, 200};
constexpr std::size_t Texels = static_cast<std::size_t>(Extent.width) * Extent.height;
constexpr VkRect2D AcrossUnits{{100, 90}, {200, 61}};
constexpr std::uint16_t Untouched = 0x1111;
constexpr std::uint16_t Quarter = 0x4000;
constexpr std::uint32_t StoreThreads = 32;
constexpr std::uint32_t Unorm16 = 7;
constexpr std::uint32_t Uint16 = 11;
alignas(256) std::array<std::uint32_t, HtileBytes / 4u> Htile{};
alignas(256) std::array<std::byte, Texels * 4u> Pixels{};
alignas(256) constexpr std::array<std::uint32_t, 6> StoreOneCode{0x7e02020du, 0x7e04020cu, 0x7e0602f2u, 0xf0201108u, 0x00010300u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 6> StoreFourCode{0x7e02020du, 0x7e04020cu, 0x7e060284u, 0xf0201108u, 0x00010300u, 0xbf810000u};

using Depths = std::vector<std::uint16_t>;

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

Depths Pattern(std::uint32_t seed) {
    Depths depths(Texels);
    for (std::uint32_t texel = 0; texel < Texels; ++texel) {
        const auto value = static_cast<std::uint16_t>((texel + seed) * 40503u);
        depths[texel] = value >= 0x7ff0u && value <= 0x8010u ? std::uint16_t{0} : value;
    }
    return depths;
}

void Fill(Depths& depths, const VkRect2D& rect, std::uint16_t value) {
    for (std::uint32_t y = 0; y < rect.extent.height; ++y) {
        std::fill_n(depths.begin() + static_cast<std::ptrdiff_t>((rect.offset.y + y) * Extent.width + rect.offset.x), rect.extent.width, value);
    }
}

std::uint32_t Behind(const Depths& depths) {
    return static_cast<std::uint32_t>(std::count_if(depths.begin(), depths.end(), [](std::uint16_t depth) { return depth > 0x8000u; }));
}

void StoreRow(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::uint64_t address, std::uint32_t format, VkExtent2D extent = Extent, std::uint32_t swizzle = 24u) {
    std::vector<std::uint32_t> userData(16, 0u);
    const std::array<std::uint32_t, 8> texture{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((extent.width - 1u) & 3u) << 30u), ((extent.width - 1u) >> 2u) | ((extent.height - 1u) << 14u), 0xfacu | (swizzle << 20u) | (9u << 28u), 0u, 0u, 0u, 0u};
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{StoreThreads, 1, 1}, 0, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

class Plane {
public:
    Plane(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, VkFormat format, std::uint32_t slice, bool htile, std::string name)
        : device(device), shaders(shaders), name(std::move(name)),
          layout(Extent.width, Extent.height, ColorTileMode::Z64KBX, 2u, slice == 0u ? 0u : AgcDriver::Graphics::SwizzleSliceXor(*AgcDriver::Graphics::FindTextureSwizzleEquation(24u, 2u), slice)),
          memory(static_cast<std::uint16_t*>(AllocateWatched(Units * Unit))), expected(Units * Unit),
          surface{reinterpret_cast<std::uintptr_t>(memory), 0, 0, false, format, slice, 0, 24u} {
        Require(layout.Bytes() == Units * Unit, "the plane of 16-bit depth is not four 64 KiB tiles");
        if (format == VK_FORMAT_D16_UNORM_S8_UINT) surface.stencil = reinterpret_cast<std::uintptr_t>(AllocateWatched(Units * Unit));
        if (htile) {
            Htile.fill(0xffffffffu);
            surface.htile = reinterpret_cast<std::uintptr_t>(Htile.data());
        }
        std::fill_n(memory, Units * Unit / sizeof(*memory), Untouched);
        std::memcpy(expected.data(), memory, expected.size());
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    std::uint32_t Draw(const DrawOptions& options, VkExtent2D extent = Extent) {
        return DepthFastClearHarness::Draw(device, shaders, surface, options, extent, std::span(Pixels).first(static_cast<std::size_t>(extent.width) * extent.height * 4u));
    }

    void DrawQuarter(const VkRect2D& rect) {
        const auto covered = Draw({.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.25f, .maxDepth = 0.25f, .scissor = rect});
        Require(covered == rect.extent.width * rect.extent.height, "a draw into the " + name + " did not cover its rectangle");
    }

    void Write(const Depths& depths, std::size_t firstUnit, std::size_t units) {
        std::vector<std::byte> tiled(expected);
        layout.Tile(std::as_bytes(std::span(depths)), tiled);
        std::memcpy(expected.data() + firstUnit * Unit, tiled.data() + firstUnit * Unit, units * Unit);
        std::memcpy(reinterpret_cast<std::byte*>(memory) + firstUnit * Unit, tiled.data() + firstUnit * Unit, units * Unit);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    Depths Expected() const {
        Depths depths(Texels);
        layout.Detile(expected, std::as_writable_bytes(std::span(depths)));
        return depths;
    }

    void Expect(const Depths& depths) {
        layout.Tile(std::as_bytes(std::span(depths)), expected);
    }

    void ExpectFloats(float depth, std::size_t firstUnit, std::size_t units) {
        for (std::size_t at = firstUnit * Unit; at < (firstUnit + units) * Unit; at += sizeof(depth)) std::memcpy(expected.data() + at, &depth, sizeof(depth));
    }

    void ExpectDepth(const std::string& when) {
        const auto passed = Draw({});
        const auto behind = Behind(Expected());
        Require(passed == behind, std::to_string(passed) + " texels of the " + name + " lie behind depth 0.5 " + when + ", expected " + std::to_string(behind));
    }

    void ExpectMemory(const std::string& when, std::size_t bytes = Units * Unit) {
        std::size_t wrong = 0;
        for (std::size_t at = 0; at < bytes; at += sizeof(*memory)) wrong += std::memcmp(reinterpret_cast<const std::byte*>(memory) + at, expected.data() + at, sizeof(*memory)) != 0 ? 1u : 0u;
        Require(wrong == 0u, std::to_string(wrong) + " of " + std::to_string(bytes / sizeof(*memory)) + " texels in the memory of the " + name + " are wrong " + when);
    }

    void ExpectStored(const std::string& when) {
        AgcDriver::Graphics::FlushDepthPlanes(surface.depth, Units * Unit);
        device.WaitIdle();
        AgcDriver::GuestMemory::BumpCollectEpoch();
        ExpectMemory(when);
    }

    void ExpectUntouched(const std::string& when, std::size_t firstUnit) const {
        const auto touched = std::count_if(memory + firstUnit * Unit / sizeof(*memory), memory + Units * Unit / sizeof(*memory), [](std::uint16_t texel) { return texel != Untouched; });
        Require(touched == 0, std::to_string(touched) + " texels past the first " + std::to_string(firstUnit * Unit) + " bytes of the " + name + " were stored " + when);
    }

    void Repeat() {
        AgcDriver::Graphics::DepthTarget target{surface.depth, surface.stencil, Extent, surface.format, 1.0f, 0, surface.htile, surface.htileStencil};
        target.firstSlice = surface.slice;
        target.depthSwizzle = surface.swizzle;
        Require(AgcDriver::Graphics::RepeatDepthSurfaceView(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), target, true, false) != VK_NULL_HANDLE, "the " + name + " is not the depth target of the last draw");
    }

    std::uint64_t UseStencil(std::uint64_t address) { return std::exchange(surface.stencil, address); }
    std::uint64_t Address() const { return surface.depth; }
    const std::uint16_t* Memory() const { return memory; }

private:
    AgcDriver::VulkanDevice& device;
    const DepthFastClearHarness::Shaders& shaders;
    std::string name;
    ColorTargetLayout layout;
    std::uint16_t* memory;
    std::vector<std::byte> expected;
    Surface surface;
};

void TestUnits(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, VkFormat format, std::uint32_t slice, const std::string& name) {
    Plane plane(device, shaders, format, slice, false, name);
    plane.DrawQuarter({{0, 0}, Extent});
    plane.Expect(Depths(Texels, Quarter));
    const Surface other{reinterpret_cast<std::uintptr_t>(AllocateWatched(Unit)), 0, 0, false, VK_FORMAT_D32_SFLOAT};
    const auto reader = DepthFastClearHarness::Compile(device, plane.Memory());
    static_cast<void>(DepthFastClearHarness::Draw(device, reader, other, {.depthTest = false}));
    plane.ExpectMemory("after a vertex fetch from its first 64 KiB behind a draw", Unit);
    plane.ExpectUntouched("by a vertex fetch from its first 64 KiB", 1);
    plane.ExpectStored("after a draw into all of it");

    plane.Write(Pattern(0), 0, Units);
    plane.ExpectDepth("after a CPU write into all of it");
    auto depths = plane.Expected();
    plane.DrawQuarter(AcrossUnits);
    Fill(depths, AcrossUnits, Quarter);
    plane.Expect(depths);
    plane.ExpectStored("after a draw across the 64 KiB units a CPU write filled");

    plane.DrawQuarter({{0, 0}, {64, 64}});
    Fill(depths, {{0, 0}, {64, 64}}, Quarter);
    plane.Expect(depths);
    plane.Write(Pattern(77), 3, 1);
    plane.ExpectDepth("after a CPU write into the last 64 KiB behind a draw into the first");
    plane.ExpectStored("after a CPU write into the last 64 KiB behind a draw into the first");
}

void TestFresh(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, VkFormat format, bool htile, const std::string& name) {
    Plane plane(device, shaders, format, 0, htile, name);
    plane.Write(Pattern(5), 0, Units);
    auto depths = plane.Expected();
    plane.DrawQuarter(AcrossUnits);
    Fill(depths, AcrossUnits, Quarter);
    plane.Expect(depths);
    plane.ExpectDepth("after a first draw into a part of it");
    plane.ExpectStored("after a first draw into a part of it");
}

void TestPartlyCleared(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, VkFormat format, const std::string& name) {
    Plane plane(device, shaders, format, 0, true, name + " with one cleared HTILE word");
    Htile.front() = 0u;
    plane.Expect(Depths(Texels, 0xffffu));
    plane.ExpectDepth("before any draw into it");
}

void TestRepeat(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, VkFormat format, const std::string& name) {
    Plane plane(device, shaders, format, 0, false, name);
    plane.DrawQuarter({{0, 0}, Extent});
    plane.Expect(Depths(Texels, Quarter));
    plane.ExpectStored("after a draw into all of it");
    static_cast<void>(plane.Draw({.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.75f, .maxDepth = 0.75f}));
    const auto recorded = AgcDriver::Graphics::NextRecordOrder();
    plane.Repeat();
    static_cast<void>(AgcDriver::Graphics::KeepNewerDepthUnits(plane.Address(), Units * Unit, recorded, [&] { return AgcDriver::GuestMemory::MarkPossiblyWritten(plane.Address(), Units * Unit); }));
    plane.Expect(Depths(Texels, 0xbfffu));
    plane.ExpectDepth("after a GPU write recorded before the last of two draws to one target completed");
}

void TestOverlap(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, VkFormat format, const std::string& name) {
    constexpr VkExtent2D extent{256, 128};
    auto* block = static_cast<std::byte*>(AllocateWatched(2u * Unit));
    const auto draw = [&](std::byte* at, VkFormat drawn, const VkRect2D& rect) {
        Surface surface{reinterpret_cast<std::uintptr_t>(at), 0, 0, false, drawn, 0, 0, 24u};
        if (drawn == VK_FORMAT_D16_UNORM_S8_UINT) surface.stencil = reinterpret_cast<std::uintptr_t>(AllocateWatched(Unit));
        static_cast<void>(DepthFastClearHarness::Draw(device, shaders, surface, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.25f, .maxDepth = 0.25f, .scissor = rect}, extent, std::span(Pixels).first(static_cast<std::size_t>(extent.width) * extent.height * 4u)));
    };
    draw(block, VK_FORMAT_D32_SFLOAT, {{0, 0}, extent});
    draw(block + Unit, format, {{0, 0}, {extent.width / 2u, extent.height}});
    AgcDriver::Graphics::FlushDepthPlanes(reinterpret_cast<std::uintptr_t>(block), 2u * Unit);
    device.WaitIdle();
    const std::span floats(reinterpret_cast<const float*>(block), Unit / sizeof(float));
    const std::span texels(reinterpret_cast<const std::uint16_t*>(block + Unit), Unit / sizeof(std::uint16_t));
    const auto lost = std::ranges::count_if(floats, [](float depth) { return depth != 0.25f; });
    Require(lost == 0, std::to_string(lost) + " texels of a Z_32_FLOAT plane were lost by a draw into a " + name + " over its second 64 KiB");
    const auto drawn = std::ranges::count(texels, Quarter);
    const auto left = std::ranges::count(texels, static_cast<std::uint16_t>(std::bit_cast<std::uint32_t>(0.25f) >> 16u));
    Require(drawn == 16384 && left == 8192, "a " + name + " drawn into its left half over the second 64 KiB of a drawn Z_32_FLOAT plane holds " + std::to_string(drawn) + " drawn texels and " + std::to_string(left) + " upper halves of the other plane's depth, expected 16384 and 8192");
}

void TestClears(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, VkFormat format, const std::string& name) {
    Plane plane(device, shaders, format, 0, true, name + " with HTILE");
    const auto touch = [&] { static_cast<void>(plane.Draw({.depthWrite = true, .depthCompare = VK_COMPARE_OP_NEVER})); };
    plane.DrawQuarter({{0, 0}, Extent});
    plane.Expect(Depths(Texels, Quarter));
    plane.ExpectStored("after a draw into all of it");
    AgcDriver::Graphics::NoteDepthMetadataFill(reinterpret_cast<std::uintptr_t>(Htile.data()), HtileBytes, 0u);
    plane.Expect(Depths(Texels, 0xffffu));
    plane.ExpectDepth("after an HTILE clear to 1.0");
    touch();
    plane.ExpectStored("after an HTILE clear to 1.0");
    AgcDriver::Graphics::NoteDepthMetadataFill(plane.Address(), Units * Unit, 0x60016001u);
    touch();
    plane.Expect(Depths(Texels, 0x6001u));
    plane.ExpectStored("after a fill of the plane with 0x6001");
}

void TestClearedForOtherExtent(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, VkFormat format, bool noted, const std::string& name) {
    constexpr VkExtent2D upper{Extent.width, 128};
    Plane plane(device, shaders, format, 0, true, name + (noted ? " with HTILE" : " with HTILE the CPU clears"));
    plane.DrawQuarter({{0, 0}, Extent});
    plane.Expect(Depths(Texels, Quarter));
    plane.ExpectStored("after a draw into all of it");
    if (noted) AgcDriver::Graphics::NoteDepthMetadataFill(reinterpret_cast<std::uintptr_t>(Htile.data()), HtileBytes, 0u);
    else {
        Htile.fill(0u);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }
    plane.Expect(Depths(Texels, 0xffffu));
    plane.ExpectDepth("after an HTILE clear to 1.0");
    const auto passed = plane.Draw({}, upper);
    Require(passed == upper.width * upper.height, std::to_string(passed) + " texels of the " + name + " hold the HTILE clear in a target of 128 rows, expected " + std::to_string(upper.width * upper.height));
    plane.ExpectStored("after an HTILE clear that was only tested");
}

std::uint64_t failingAddress = 0;

void FailInPlane(std::uint64_t address, std::size_t bytes) {
    if (address < failingAddress + Units * Unit && failingAddress < address + bytes) throw std::bad_alloc();
}

void TestFailedLoad(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, VkFormat format, bool overFloats, const std::string& name) {
    const std::string when = overFloats ? "after a first draw that could not store the Z_32_FLOAT plane over its last two 64 KiB" : "after a first draw that could not read it";
    Plane plane(device, shaders, format, 0, false, name);
    plane.Write(Pattern(5), 0, Units);
    if (overFloats) {
        constexpr VkExtent2D extent{256, 128};
        const Surface floats{plane.Address() + 2u * Unit, 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, 24u};
        static_cast<void>(DepthFastClearHarness::Draw(device, shaders, floats, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = 0.25f, .maxDepth = 0.25f}, extent, std::span(Pixels).first(static_cast<std::size_t>(extent.width) * extent.height * 4u)));
        plane.ExpectFloats(0.25f, 2, 2);
    }
    auto depths = plane.Expected();
    failingAddress = plane.Address();
    if (overFloats) AgcDriver::Graphics::StorageTexture::SetFlushingRangeHookForTest(&FailInPlane);
    else AgcDriver::GuestMemory::SetReadGuards(nullptr, &FailInPlane);
    bool failed = false;
    try {
        plane.DrawQuarter(AcrossUnits);
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    AgcDriver::Graphics::StorageTexture::SetFlushingRangeHookForTest(nullptr);
    AgcDriver::GuestMemory::SetReadGuards(nullptr, nullptr);
    Require(failed, "the injected failure never reached the first load of the " + name);
    plane.DrawQuarter(AcrossUnits);
    Fill(depths, AcrossUnits, Quarter);
    plane.Expect(depths);
    plane.ExpectDepth(when);
    plane.ExpectStored(when);
}

void TestFailedLoadTakenOver(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, VkFormat format, const std::string& name) {
    Plane plane(device, shaders, format, 0, false, name);
    plane.Write(Pattern(7), 0, Units);
    auto depths = plane.Expected();
    failingAddress = plane.Address();
    AgcDriver::GuestMemory::SetReadGuards(nullptr, &FailInPlane);
    bool failed = false;
    try {
        plane.DrawQuarter(AcrossUnits);
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    AgcDriver::GuestMemory::SetReadGuards(nullptr, nullptr);
    Require(failed, "the injected failure never reached the first load of the " + name);
    const auto stencil = plane.UseStencil(reinterpret_cast<std::uintptr_t>(AllocateWatched(Units * Unit)));
    plane.DrawQuarter(AcrossUnits);
    Fill(depths, AcrossUnits, Quarter);
    plane.Expect(depths);
    plane.ExpectDepth("after a surface with another stencil plane took it over from a first draw that could not read it");
    plane.UseStencil(stencil);
    plane.ExpectDepth("after the surface whose first draw could not read it took it back");
    plane.ExpectStored("after the surface whose first draw could not read it took it back");
}

void TestStorage(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, VkFormat format, const std::string& name) {
    Plane plane(device, shaders, format, 0, false, name + " under a storage image");
    plane.DrawQuarter({{0, 0}, Extent});
    auto depths = Depths(Texels, Quarter);
    plane.Expect(depths);
    plane.ExpectStored("after a draw into all of it");
    StoreRow(device, StoreOneCode, plane.Address(), Unorm16);
    Fill(depths, {{0, 0}, {StoreThreads, 1}}, 0xffffu);
    plane.Expect(depths);
    plane.ExpectDepth("after an R16_UNORM store of 1.0");
    plane.DrawQuarter({{0, 100}, {300, 100}});
    plane.ExpectStored("after an R16_UNORM store of 1.0 and a draw below it");
    StoreRow(device, StoreFourCode, plane.Address(), Uint16);
    Fill(depths, {{0, 0}, {StoreThreads, 1}}, 4u);
    plane.Expect(depths);
    plane.ExpectDepth("after an R16_UINT store of 4");
    plane.DrawQuarter({{0, 100}, {300, 100}});
    plane.ExpectStored("after an R16_UINT store of 4 and a draw below it");
}

void TestLinearStorage(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, VkFormat format, const std::string& name) {
    constexpr VkExtent2D extent{256, 256};
    constexpr std::size_t texels = static_cast<std::size_t>(extent.width) * extent.height;
    const ColorTargetLayout layout(extent.width, extent.height, ColorTileMode::Z64KBX, 2u, 0u);
    Require(layout.Bytes() == 2u * Unit, "a 256x256 plane of 16-bit depth is not two 64 KiB tiles");
    auto* memory = static_cast<std::uint16_t*>(AllocateWatched(2u * Unit));
    std::fill_n(memory, texels, Untouched);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    StoreRow(device, StoreOneCode, reinterpret_cast<std::uintptr_t>(memory), Unorm16, extent, 0u);
    std::vector<std::uint16_t> stored(texels, Untouched);
    std::fill_n(stored.begin(), StoreThreads, std::uint16_t{0xffff});
    Depths depths(texels);
    layout.Detile(std::as_bytes(std::span(stored)), std::as_writable_bytes(std::span(depths)));
    Surface surface{reinterpret_cast<std::uintptr_t>(memory), 0, 0, false, format, 0, 0, 24u};
    if (format == VK_FORMAT_D16_UNORM_S8_UINT) surface.stencil = reinterpret_cast<std::uintptr_t>(AllocateWatched(2u * Unit));
    const auto pixels = std::span(Pixels).first(texels * 4u);
    static_cast<void>(DepthFastClearHarness::Draw(device, shaders, surface, {}, extent, pixels));
    std::size_t wrong = 0;
    for (std::size_t texel = 0; texel < texels; ++texel) wrong += (pixels[texel * 4u] == std::byte{255}) != (depths[texel] > 0x8000u) ? 1u : 0u;
    Require(wrong == 0u, std::to_string(wrong) + " texels of a " + name + " do not hold the bytes a linear R16_UNORM image stored under it");
}

void Run(AgcDriver::VulkanDevice& device, VkFormat format, const std::string& name) {
    const auto shaders = DepthFastClearHarness::Compile(device);
    TestUnits(device, shaders, format, 0, name);
    TestUnits(device, shaders, format, 1, "second slice of a " + name);
    TestFresh(device, shaders, format, false, name);
    TestFresh(device, shaders, format, true, name + " with expanded HTILE");
    TestPartlyCleared(device, shaders, format, name);
    TestRepeat(device, shaders, format, name);
    TestOverlap(device, shaders, format, name);
    TestClears(device, shaders, format, name);
    TestClearedForOtherExtent(device, shaders, format, false, name);
    TestClearedForOtherExtent(device, shaders, format, true, name);
    TestStorage(device, shaders, format, name);
    TestLinearStorage(device, shaders, format, name);
    TestFailedLoad(device, shaders, format, false, name);
    TestFailedLoad(device, shaders, format, true, name);
    if (format == VK_FORMAT_D16_UNORM_S8_UINT) TestFailedLoadTakenOver(device, shaders, format, name);
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Run(*device, VK_FORMAT_D16_UNORM, "Z_16 plane");
        Run(*device, VK_FORMAT_D16_UNORM_S8_UINT, "Z_16 plane with stencil");
        std::puts("16-bit depth plane memory tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
