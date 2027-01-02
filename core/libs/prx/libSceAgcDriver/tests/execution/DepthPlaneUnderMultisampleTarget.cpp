#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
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
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using namespace AgcDriver::Graphics;
using DepthFastClearHarness::Compile;
using DepthFastClearHarness::Draw;
using DepthFastClearHarness::DrawOptions;
using DepthFastClearHarness::Shaders;
using DepthFastClearHarness::Surface;

constexpr VkExtent2D PlaneExtent{384, 200};
constexpr std::size_t Block = 65536;
constexpr std::size_t Units = 6;
constexpr std::size_t PlaneBytes = Units * Block;
constexpr std::size_t PlaneTexels = std::size_t{PlaneExtent.width} * PlaneExtent.height;
constexpr std::size_t UnitTexels = Block / sizeof(float);
constexpr std::size_t EdgeTexels = 128u * (PlaneExtent.height - 128u);
constexpr std::uint32_t Side = 64;
alignas(256) std::array<std::byte, PlaneTexels * 4u> Colors{};

enum class Shared { Color, Dcc, Cmask, Fmask, EqaaFmask };

struct Case {
    const char* name;
    Shared shared;
    std::uint32_t samples;
    bool keys;
    bool read;
    bool reused;
    std::size_t stored;
};

constexpr std::array Cases{
    Case{"the color", Shared::Color, 4u, false, true, true, Units - 1u},
    Case{"the color, unread", Shared::Color, 4u, false, false, true, Units},
    Case{"the color under DCC keys", Shared::Color, 4u, true, true, false, Units - 1u},
    Case{"the color under DCC keys, unread", Shared::Color, 4u, true, false, false, Units},
    Case{"the DCC keys", Shared::Dcc, 4u, true, true, true, Units - 1u},
    Case{"the DCC keys, unread", Shared::Dcc, 4u, true, false, true, Units - 1u},
    Case{"the CMASK", Shared::Cmask, 4u, true, true, true, Units - 1u},
    Case{"the FMASK", Shared::Fmask, 2u, true, true, false, Units - 1u},
    Case{"the FMASK of an EQAA target", Shared::EqaaFmask, 4u, false, true, true, Units - 1u},
};

std::byte* AllocateWatched(std::size_t bytes) {
#ifdef _WIN32
    void* block = GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block);
    Require(block != nullptr, "cannot allocate the watched blocks");
    GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
    void* raw = mmap(nullptr, bytes + Block, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(raw != MAP_FAILED, "cannot map the watched blocks");
    const auto begin = reinterpret_cast<std::uintptr_t>(raw);
    const auto aligned = (begin + Block - 1) & ~static_cast<std::uintptr_t>(Block - 1);
    if (aligned != begin) munmap(raw, aligned - begin);
    if (aligned + bytes != begin + bytes + Block) munmap(reinterpret_cast<void*>(aligned + bytes), begin + Block - aligned);
    void* block = reinterpret_cast<void*>(aligned);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
#endif
    std::memset(block, 0, bytes);
    GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    return static_cast<std::byte*>(block);
}

struct Range {
    std::uint64_t address = 0;
    std::size_t bytes = 0;
    std::uint32_t pattern = 0;

    void Fill() const {
        for (std::size_t offset = 0; offset < bytes; offset += sizeof(pattern)) std::memcpy(reinterpret_cast<std::byte*>(address) + offset, &pattern, sizeof(pattern));
        NoteColorMetadataFill(address, bytes, pattern);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    bool Holds() const {
        for (std::size_t offset = 0; offset < bytes; offset += sizeof(pattern)) {
            if (std::memcmp(reinterpret_cast<const std::byte*>(address) + offset, &pattern, sizeof(pattern)) != 0) return false;
        }
        return true;
    }
};

std::string Refusal(auto&& call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return error.what();
    }
    return {};
}

void RequireUnit(const float* plane, std::size_t unit, float depth, const std::string& what) {
    const auto* first = plane + unit * UnitTexels;
    const auto expected = unit < 3u ? UnitTexels : EdgeTexels;
    const auto held = static_cast<std::size_t>(std::count(first, first + UnitTexels, depth));
    Require(held == expected, what + ", unit " + std::to_string(unit) + " of the plane holds " + std::to_string(held) + " texels of " + std::to_string(depth) + " instead of " + std::to_string(expected));
}

void Check(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Case& test) {
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    if ((context.limits.framebufferColorSampleCounts & test.samples) == 0u) {
        std::printf("%s: no %u-sample color targets on this device\n", test.name, test.samples);
        return;
    }
    struct Cleanup {
        AgcDriver::VulkanDevice& device;
        ~Cleanup() {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            device.SubmitRecorded(true);
            device.WaitIdle();
            ClearMultisampleTargets(device.Device());
            ClearDepthSurfaces(device.Device());
            ClearCachedTextures(device.Device());
        }
    } cleanup{device};
    auto* blocks = AllocateWatched(4u * Block + PlaneBytes);
    auto* plane = reinterpret_cast<float*>(blocks + 4u * Block);
    const auto base = reinterpret_cast<std::uint64_t>(plane);
    const auto place = [&](Shared shared, std::size_t block) { return test.shared == shared ? base : reinterpret_cast<std::uint64_t>(blocks + block * Block); };
    Require(AgcDriver::GuestMemory::Watched(base, PlaneBytes), "the depth plane is not write-watched");

    ColorTarget target{};
    target.address = place(Shared::Color, 0);
    target.surfaceAddress = target.address;
    target.extent = {Side, Side};
    target.surfaceExtent = target.extent;
    target.format = VK_FORMAT_R8G8B8A8_UNORM;
    target.tileMode = ColorTileMode::RenderTarget;
    target.elementBytes = 4;
    target.bytes = Side * Side * 4u;
    target.samples = test.samples;
    Range color{target.address, test.keys || !test.read ? 0u : Block, 0u};
    Range dcc{place(Shared::Dcc, 1)};
    Range cmask{place(Shared::Cmask, 2), 0u, 0xccccccccu};
    Range fmask{place(test.shared == Shared::EqaaFmask ? Shared::EqaaFmask : Shared::Fmask, 3), 0u, 0u};
    if (test.shared == Shared::EqaaFmask) {
        target.eqaaFragments = 2;
        target.fmaskAddress = fmask.address;
        fmask.bytes = Block;
    }
    if (test.keys) {
        target.dccAddress = dcc.address;
        target.dccPipeAligned = true;
        dcc.bytes = MultisampledDccBytes(target);
    }
    if (test.shared == Shared::Cmask || test.shared == Shared::Fmask) {
        target.cmaskAddress = cmask.address;
        target.cmaskBytes = CmaskBytes(Side, Side);
        target.cmaskFastClear = true;
        cmask.bytes = target.cmaskBytes;
    }
    if (test.shared == Shared::Fmask) {
        target.fmaskAddress = fmask.address;
        fmask.bytes = Block;
    }
    const auto& shared = test.shared == Shared::Color ? color : test.shared == Shared::Dcc ? dcc : test.shared == Shared::Cmask ? cmask : fmask;

    const Surface depth{base, 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, XorSwizzleMode(TextureTileMode::kZ64KBX)};
    const auto round = [&](float value, std::uint32_t keys, const std::string& when) {
        const std::string what = std::string(test.name) + " over a drawn depth plane, " + when;
        const DrawOptions write{.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = value, .maxDepth = value};
        Require(Draw(device, shaders, depth, write, PlaneExtent, Colors) == PlaneTexels, what + ": the depth draw did not cover the plane");
        if (test.read) {
            Require(!FlushDepthPlanes(base, 64u).empty(), what + ": a read of the plane's first unit stored nothing");
            device.WaitIdle();
            RequireUnit(plane, 0, value, what + ": after a read of the plane's first unit");
        }
        dcc.pattern = keys;
        for (const auto* range : {&color, &dcc, &cmask, &fmask}) range->Fill();
        if (test.read) Require(FlushDepthPlanes(base, 64u).empty(), what + ": the plane's first unit is still stale after it was stored");
        Require(DepthPlanesStale(), what + ": no unit of the plane is stale before the target takes the memory");
        const auto before = DepthPlaneStoreCounts().units;
        const auto bound = Refusal([&] {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            PrepareMultisampleTargetForDraw_nid_no_patch(context, target);
            Require(MultisampleTargetView(context, target) != VK_NULL_HANDLE, "the multisampled target has no view");
            device.SubmitRecorded(true);
        });
        Require(bound.empty(), what + ": binding the multisampled target threw: " + bound);
        const auto stored = DepthPlaneStoreCounts().units - before;
        const auto read = Refusal([&] { static_cast<void>(FlushDepthPlanes(base + Block, PlaneBytes - Block)); });
        Require(read.empty(), what + ": a read of the plane beside the multisampled target threw: " + read);
        Require(stored == test.stored, what + ": the target stored " + std::to_string(stored) + " units of the plane instead of " + std::to_string(test.stored));
        device.WaitIdle();
        std::vector<std::byte> beside(PlaneBytes - Block);
        AgcDriver::GuestMemory::Read(base + Block, beside);
        for (std::size_t unit = 1; unit < Units; ++unit) RequireUnit(plane, unit, value, what + ": after the target took the memory");
        Require(shared.Holds(), what + ": storing the depth changed the memory the target took");
        const auto refused = Refusal([&] { RequireNoMultisampleColorTarget(shared.address, 64u, "a CPU read"); });
        Require(refused.find("multisampled color target") != std::string::npos || refused.find("EQAA color target") != std::string::npos, what + ": the target no longer guards the memory it took: " + refused);
    };
    round(0.5f, 0xc0c0c0c0u, "a new target");
    if (test.reused) round(0.25f, 0x80808080u, "a target drawn before");
    std::printf("%s over a drawn depth plane: passed\n", test.name);
}

}

int main() {
    std::string failed;
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Require(AgcDriver::GuestMemory::WriteWatched(), "guest memory is not write-watched");
        Require(DepthSliceBytes(PlaneExtent, 4u) == PlaneBytes, "the 384x200 depth plane is not six 64 KiB tiles");
        const auto shaders = Compile(*device);
        for (const auto& test : Cases) {
            try {
                Check(*device, shaders, test);
            } catch (const std::exception& error) {
                std::cerr << error.what() << '\n';
                failed += std::string(failed.empty() ? "failed over a drawn depth plane: " : "; ") + test.name;
            }
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    if (failed.empty()) return 0;
    std::puts(failed.c_str());
    return 1;
}
