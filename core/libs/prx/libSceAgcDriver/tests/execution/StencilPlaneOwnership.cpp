#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MapImportGate.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "DepthFastClearHarness.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using DepthFastClearHarness::Require;
constexpr VkExtent2D Extent{256u, 256u};
constexpr std::size_t Block = 65536u;
constexpr std::size_t DepthBytes = 4u * Block;
constexpr std::size_t Texels = 256u * 256u;
constexpr std::size_t FixtureBytes = 3u * DepthBytes + 4u * Block;
alignas(256) std::array<std::byte, Texels * 4u> Colors{};

struct Fixture {
    AgcDriver::VulkanDevice& device;
    DepthFastClearHarness::Shaders shaders;
    std::uintptr_t base;
    VkFormat format;

    Fixture(AgcDriver::VulkanDevice& device, VkFormat format) : device(device), shaders(DepthFastClearHarness::Compile(device)), format(format) {
        auto* memory = GuestArena::GuestArenaAllocate_nid_postfix(FixtureBytes, Block);
        Require(memory != nullptr, "cannot allocate stencil ownership fixture");
        GuestArena::GuestArenaCommit_nid_postfix(memory, FixtureBytes, 0x04, FixtureBytes);
        GuestAllocations::Mutation().Add(memory, FixtureBytes, true, true, true);
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(memory, FixtureBytes);
        base = reinterpret_cast<std::uintptr_t>(memory);
        std::fill_n(static_cast<float*>(memory), 3u * DepthBytes / sizeof(float), 1.0f);
        std::memset(reinterpret_cast<void*>(Stencil()), 0, 4u * Block);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    std::uintptr_t Depth(unsigned index) const { return base + index * DepthBytes; }
    std::uintptr_t Stencil(unsigned index = 0u) const { return base + 3u * DepthBytes + index * Block; }

    DepthFastClearHarness::Surface Surface(unsigned depth, unsigned stencil = 0u) const {
        return {Depth(depth), Stencil(stencil), 0u, false, format, 0u, 0u, AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX)};
    }

    static DepthFastClearHarness::DrawOptions Options(std::uint8_t value, bool write) {
        DepthFastClearHarness::DrawOptions options;
        options.depthTest = write;
        options.depthWrite = write;
        options.depthCompare = VK_COMPARE_OP_ALWAYS;
        options.minDepth = options.maxDepth = 0.5f;
        options.stencilTest = true;
        options.stencil = {VK_STENCIL_OP_KEEP, write ? VK_STENCIL_OP_REPLACE : VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP,
            write ? VK_COMPARE_OP_ALWAYS : VK_COMPARE_OP_EQUAL, 255u, write ? 255u : 0u, value};
        return options;
    }

    std::uint32_t Draw(const DepthFastClearHarness::Surface& surface, const DepthFastClearHarness::DrawOptions& options) {
        return DepthFastClearHarness::Draw(device, shaders, surface, options, Extent, Colors);
    }

    void Write(unsigned index, std::uint8_t value, unsigned stencil = 0u) {
        Require(Draw(Surface(index, stencil), Options(value, true)) == Texels, "source stencil draw did not cover the plane");
    }

    void CheckStencil(std::uint8_t value, unsigned stencil = 0u, bool published = true) {
        const auto address = Stencil(stencil);
        const auto ranges = AgcDriver::Graphics::FlushDepthPlanes(address, Block);
        device.WaitIdle();
        std::vector<std::byte> bytes(Block);
        AgcDriver::GuestMemory::ReadCommitted(address, bytes);
        Require(ranges.size() == (published ? 1u : 0u), published ? "a superseded stencil replica was also published" : "a stencil plane that memory already holds was published again");
        Require(std::ranges::all_of(bytes, [&](std::byte byte) { return byte == static_cast<std::byte>(value); }), "guest stencil bytes do not hold the current owner's value");
        Require(AgcDriver::Graphics::FlushDepthPlanes(address, Block).empty(), "a clean stencil plane was published twice");
    }

    void WriteDepth(unsigned depth, unsigned stencil, float value) {
        auto options = Options(0u, true);
        options.minDepth = options.maxDepth = value;
        options.stencil.writeMask = 0u;
        Require(Draw(Surface(depth, stencil), options) == Texels, "source depth draw did not cover the plane");
    }

    std::uint32_t DepthTexelsEqual(unsigned depth, unsigned stencil, float value) {
        auto options = Options(0u, true);
        options.depthWrite = false;
        options.depthCompare = VK_COMPARE_OP_EQUAL;
        options.minDepth = options.maxDepth = value;
        options.stencil.writeMask = 0u;
        return Draw(Surface(depth, stencil), options);
    }

    void CheckDepth(unsigned index, float expected = 0.5f) {
        static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(Depth(index), DepthBytes));
        device.WaitIdle();
        std::array<std::uint32_t, Texels> values{};
        AgcDriver::GuestMemory::ReadCommitted(Depth(index), std::as_writable_bytes(std::span(values)));
        Require(std::ranges::all_of(values, [&](std::uint32_t value) { return value == std::bit_cast<std::uint32_t>(expected); }), "guest depth bytes do not hold the newest value of the plane");
    }
};

struct CopyFailureProbe {
    CopyFailureProbe(AgcDriver::Graphics::Context& context, const char* refusedName) : original(context.deviceProc), name(refusedName) {
        Require(active == nullptr, "a stencil copy failure probe is already active");
        fallback = original;
        active = this;
        context.deviceProc = Resolve;
    }

    ~CopyFailureProbe() { active = nullptr; }

    static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL Resolve(VkDevice device, const char* wanted) {
        if (active != nullptr && active->failNext && std::strcmp(wanted, active->name) == 0) {
            active->failNext = false;
            ++active->refused;
            return nullptr;
        }
        return (active != nullptr ? active->original : fallback)(device, wanted);
    }

    inline static CopyFailureProbe* active = nullptr;
    inline static PFN_vkGetDeviceProcAddr fallback = nullptr;
    PFN_vkGetDeviceProcAddr original;
    const char* name;
    bool failNext = false;
    unsigned refused = 0;
};

void CopyFailure(Fixture& fixture) {
    auto context = fixture.device.graphicsContext();
    CopyFailureProbe probe(context, "vkCmdCopyImage");
    const auto destination = fixture.Surface(1u);
    AgcDriver::Graphics::DepthTarget target{destination.depth, destination.stencil, Extent, destination.format, 1.0f, destination.clearStencil, destination.htile, destination.htileStencil};
    target.depthSwizzle = destination.swizzle;
    try {
        Require(AgcDriver::Graphics::DepthSurfaceViewWithStencilWriteIntent(context, target, false, true, false) != VK_NULL_HANDLE, "cannot prime the stencil copy destination");
        fixture.Write(1u, 37u);
        fixture.Write(0u, 203u);
        std::vector<std::byte> before(Block);
        AgcDriver::GuestMemory::ReadCommittedUnsynced(fixture.Stencil(), before);
        Require(!std::ranges::all_of(before, [](std::byte byte) { return byte == std::byte{203}; }), "the source stencil was published before the failed handoff");
        const auto nativeCopy = probe.original(context.device, "vkCmdCopyImage");
        Require(nativeCopy != nullptr, "the native image copy callback is unavailable");
        probe.failNext = true;
        bool rejected = false;
        try {
            static_cast<void>(AgcDriver::Graphics::DepthSurfaceViewWithStencilWriteIntent(context, target, false, true, false));
        } catch (const std::runtime_error& error) {
            rejected = std::string_view(error.what()) == "AGC graphics: missing Vulkan function: vkCmdCopyImage";
        }
        probe.failNext = false;
        Require(rejected && probe.refused == 1u, "the stencil inheritance copy did not reach its injected resolver failure");
        Require(context.deviceProc(context.device, "vkCmdCopyImage") == nativeCopy, "the native image copy callback was not restored after the failure");
        std::printf("stencil copy failure injected=%u source=203 previous destination=37\n", probe.refused);
        fixture.device.WaitIdle();
        fixture.CheckStencil(203u);
        Require(fixture.Draw(destination, Fixture::Options(203u, false)) == Texels, "stencil inheritance did not recover after its copy failed");
        fixture.Write(0u, 91u);
        Require(fixture.Draw(destination, Fixture::Options(91u, false)) == Texels, "stencil drawn after the failed copy was not inherited");
        fixture.CheckStencil(91u);
        fixture.CheckDepth(0u);
        fixture.CheckDepth(1u);
        fixture.device.WaitIdle();
        AgcDriver::Graphics::ClearDepthSurfaces(context.device);
    } catch (...) {
        probe.failNext = false;
        fixture.device.WaitIdle();
        AgcDriver::Graphics::ClearDepthSurfaces(context.device);
        throw;
    }
}

void SharedWrites(Fixture& fixture) {
    fixture.Write(0u, 37u);
    fixture.Write(1u, 203u);
    fixture.Write(2u, 91u);
    fixture.CheckStencil(91u);
    if (fixture.format == VK_FORMAT_D32_SFLOAT_S8_UINT) {
        for (unsigned index = 0; index != 3u; ++index) fixture.CheckDepth(index);
    }
}

void AlternatingWrites(Fixture& fixture) {
    fixture.Write(0u, 37u);
    fixture.Write(1u, 203u);
    fixture.Write(0u, 91u);
    const auto ranges = AgcDriver::Graphics::FlushDepthPlanes(fixture.Stencil(), Block);
    fixture.device.WaitIdle();
    std::vector<std::byte> bytes(Block);
    AgcDriver::GuestMemory::ReadCommitted(fixture.Stencil(), bytes);
    Require(std::ranges::all_of(bytes, [](std::byte byte) { return byte == std::byte{91}; }), "an older stencil replica overwrote the newest bytes");
    Require(ranges.size() == 1u, "a superseded stencil replica was also published");
}

void ReadOnly(Fixture& fixture) {
    fixture.Write(0u, 37u);
    fixture.Write(1u, 203u);
    Require(fixture.Draw(fixture.Surface(0u), Fixture::Options(203u, false)) == Texels, "a read-only rebind lost the newest stencil value");
    auto masked = Fixture::Options(73u, true);
    masked.depthWrite = false;
    masked.stencil.writeMask = 0u;
    Require(fixture.Draw(fixture.Surface(0u), masked) == Texels, "a masked stencil draw failed");
    fixture.CheckStencil(203u);
    fixture.CheckDepth(0u);
    fixture.CheckDepth(1u);
}

void CpuStore(Fixture& fixture, bool fresh) {
    fixture.Write(0u, 37u);
    fixture.Write(1u, 203u);
    std::memset(reinterpret_cast<void*>(fixture.Stencil()), 5, Block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto destination = fixture.Surface(fresh ? 2u : 0u);
    Require(fixture.Draw(destination, Fixture::Options(5u, false)) == Texels, "the new stencil owner did not consume the CPU store");
    Require(fixture.Draw(destination, Fixture::Options(203u, false)) == 0u, "the old GPU stencil value survived the CPU store");
    fixture.CheckStencil(5u, 0u, false);
    fixture.Write(fresh ? 2u : 0u, 91u);
    fixture.CheckStencil(91u);
    fixture.CheckDepth(0u);
    fixture.CheckDepth(1u);
}

void CheckHandoffBytes(Fixture& fixture, std::uint8_t value, bool published) {
    const auto ranges = AgcDriver::Graphics::FlushDepthPlanes(fixture.Stencil(), Block);
    fixture.device.WaitIdle();
    std::array<std::byte, Block> bytes{};
    AgcDriver::GuestMemory::ReadCommitted(fixture.Stencil(), bytes);
    Require(std::ranges::all_of(bytes, [&](std::byte byte) { return byte == static_cast<std::byte>(value); }), "read-only stencil handoff did not preserve CPU/GPU write order");
    Require(ranges.size() == (published ? 1u : 0u), "read-only stencil handoff published an unexpected number of replicas");
    Require(AgcDriver::Graphics::FlushDepthPlanes(fixture.Stencil(), Block).empty(), "a discarded or clean stencil plane was published again");
}

struct CopyRefused {};

void CopyIntoPlane(Fixture& fixture, std::uint8_t value) {
    std::memset(reinterpret_cast<void*>(fixture.Stencil(2u)), value, Block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto outcome = fixture.device.CopyBuffer(fixture.Stencil(), fixture.Stencil(2u), Block, 0, std::numeric_limits<std::size_t>::max(), 0, 0, 0, [](std::span<const std::byte>, std::uint64_t) {});
    if (outcome.path == 2) throw CopyRefused{};
}

void TakenFromOtherSwizzle(Fixture& fixture, std::string_view mode) {
    constexpr std::uint8_t Clear = 90u;
    constexpr std::uint8_t Stored = 33u;
    constexpr std::size_t Page = 4096u;
    const auto has = [&](std::string_view part) { return mode.find(part) != std::string_view::npos; };
    const auto store = [&](std::uint8_t value, std::size_t bytes) {
        std::memset(reinterpret_cast<void*>(fixture.Stencil()), value, bytes);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    };
    store(5u, Block);
    auto other = fixture.Surface(1u);
    other.swizzle = 0u;
    other.clearStencil = Clear;
    const auto taker = [&] {
        auto surface = fixture.Surface(0u);
        surface.clearStencil = Clear;
        return surface;
    }();
    std::uint8_t newest = Clear;
    if (has("_clear")) {
        other.htile = fixture.Stencil(3u);
        other.htileStencil = true;
        std::memset(reinterpret_cast<void*>(other.htile), 0xff, Block);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        static_cast<void>(fixture.Draw(other, Fixture::Options(Clear, false)));
        std::memset(reinterpret_cast<void*>(other.htile), 0, Block);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        AgcDriver::Graphics::NoteDepthMetadataFill(other.htile, Block, 0u);
        if (!has("_pending_clear")) Require(fixture.Draw(other, Fixture::Options(Clear, false)) == Texels, "the surface with another swizzle does not hold its HTILE clear");
    } else if (has("_drawn")) {
        newest = 91u;
        static_cast<void>(fixture.Draw(other, Fixture::Options(newest, true)));
    } else {
        Require(fixture.Draw(other, Fixture::Options(Clear, false)) == Texels, "a new surface with another swizzle does not start from its clear value");
    }
    const std::size_t compared = has("_page") ? Page : Block;
    if (has("_cpu") || has("_page")) {
        newest = Stored;
        store(newest, compared);
    }
    if (has("_copy")) {
        newest = Stored;
        CopyIntoPlane(fixture, newest);
    }
    if (has("_redrawn")) {
        newest = 92u;
        static_cast<void>(fixture.Draw(other, Fixture::Options(newest, true)));
    }
    if (has("_leaves_watch") && !has("_through")) AgcDriver::GuestMemory::Unwatch(fixture.Stencil(), Block);
    if (has("_through")) {
        auto between = fixture.Surface(2u);
        between.swizzle = 0u;
        between.clearStencil = Clear;
        static_cast<void>(fixture.Draw(between, Fixture::Options(newest, false)));
        if (has("_leaves_watch")) AgcDriver::GuestMemory::Unwatch(fixture.Stencil(), Block);
    }
    if (has("_late_store")) {
        newest = Stored;
        store(newest, Block);
    }
    const auto tested = fixture.Draw(taker, Fixture::Options(newest, false));
    Require(tested == compared, std::to_string(tested) + " of " + std::to_string(compared) + " samples see the newest stencil in a plane taken from a surface with another swizzle");
    const bool untouched = mode.ends_with("_untouched");
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(fixture.Stencil(), Block));
    fixture.device.WaitIdle();
    std::vector<std::byte> bytes(Block);
    AgcDriver::GuestMemory::ReadCommitted(fixture.Stencil(), bytes);
    if (has("_page")) {
        const auto reloaded = std::ranges::count(std::span(bytes).subspan(Page), std::byte{5});
        const auto seen = fixture.Draw(taker, Fixture::Options(5u, false));
        Require(seen == Block - Page && reloaded == static_cast<std::ptrdiff_t>(Block - Page), std::to_string(seen) + " samples and " + std::to_string(reloaded) + " of " + std::to_string(Block - Page) + " bytes beside a page that the CPU stored hold what memory held, as the plane is loaded as a whole");
    }
    const auto held = std::ranges::count(std::span(bytes).first(compared), static_cast<std::byte>(untouched ? 5u : newest));
    Require(held == static_cast<std::ptrdiff_t>(compared), std::to_string(held) + " of " + std::to_string(compared) + " guest stencil bytes hold " + (untouched ? "what the CPU stored under two surfaces that only tested" : newest == Stored ? "what the CPU stored over the results of a surface with another swizzle" : "what a surface with another swizzle handed over"));
    Require(AgcDriver::Graphics::FlushDepthPlanes(fixture.Stencil(), Block).empty(), "the stencil taken from a surface with another swizzle was stored twice");
}

void UnwatchedHandoff(Fixture& fixture, std::string_view mode) {
    Require(!AgcDriver::GuestMemory::Watched(fixture.Stencil(), Block), "the unwatched handoff fixture must not use write watch");
    const bool reused = mode == "unwatched_cpu_reused";
    const bool after = mode == "unwatched_cpu_after";
    const bool gpuAfter = mode == "unwatched_gpu_after";
    fixture.Write(0u, 37u);
    if (reused) {
        fixture.CheckStencil(37u);
        std::memset(reinterpret_cast<void*>(fixture.Stencil()), 5, Block);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }
    fixture.Write(1u, 203u);
    if (!reused && !after) {
        std::memset(reinterpret_cast<void*>(fixture.Stencil()), 5, Block);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }
    const auto destination = fixture.Surface(reused ? 0u : 2u);
    Require(fixture.Draw(destination, Fixture::Options(reused || after ? 203u : 5u, false)) == Texels, "a read-only handoff lost the latest stencil write");
    if (after) {
        std::memset(reinterpret_cast<void*>(fixture.Stencil()), 5, Block);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }
    if (gpuAfter) fixture.Write(2u, 91u);
    CheckHandoffBytes(fixture, reused ? 203u : gpuAfter ? 91u : 5u, reused || gpuAfter);
    fixture.CheckDepth(0u);
    fixture.CheckDepth(1u);
    if (gpuAfter) fixture.CheckDepth(2u);
}

bool ReloadedPlaneLeavesWatch(Fixture& fixture, std::string_view mode) {
    static bool hooked = false;
    static std::uint64_t plane = 0;
    plane = fixture.Stencil();
    const auto store = [&](std::uint8_t value) {
        std::memset(reinterpret_cast<void*>(fixture.Stencil()), value, Block);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    };
    const bool stored = mode == "leaves_watch_stored_cpu";
    const bool beforeHook = mode == "leaves_watch_before_hook_cpu";
    const bool duringLoad = beforeHook || mode == "leaves_watch_during_load_cpu";
    const bool throughLoad = duringLoad || mode == "leaves_watch_loaded_cpu";
    const auto surface = fixture.Surface(mode == "leaves_watch_reloaded_cpu" ? 0u : 1u);
    if (stored) {
        fixture.Write(1u, 203u);
        fixture.CheckStencil(203u);
    } else {
        static_cast<void>(fixture.Draw(fixture.Surface(0u), Fixture::Options(0u, false)));
        store(33u);
        if (beforeHook) {
            AgcDriver::GuestMemory::SetUnwatchHook([](std::uint64_t address, std::size_t bytes) {
                if (address < plane + Block && plane < address + bytes) {
                    std::memset(reinterpret_cast<void*>(plane), 34, Block);
                    hooked = true;
                }
                AgcDriver::Graphics::StorageTexture::SaveBeforeUnwatch(address, bytes);
            });
        } else if (duringLoad) AgcDriver::Graphics::SetStencilUnwatchHookForTest([](std::uint64_t address, std::size_t bytes, bool checked) { if (!checked) std::memset(reinterpret_cast<void*>(address), 34, bytes); hooked = true; });
        else if (throughLoad) AgcDriver::Graphics::SetStencilUnwatchHookForTest([](std::uint64_t, std::size_t, bool) { hooked = true; });
        auto options = Fixture::Options(duringLoad ? 34u : 33u, false);
        if (duringLoad) {
            options.stencil.passOp = VK_STENCIL_OP_INCREMENT_AND_CLAMP;
            options.stencil.writeMask = 255u;
        }
        const auto loaded = fixture.Draw(surface, options);
        AgcDriver::Graphics::SetStencilUnwatchHookForTest(nullptr);
        if (beforeHook) AgcDriver::GuestMemory::SetUnwatchHook(&AgcDriver::Graphics::StorageTexture::SaveBeforeUnwatch);
        if (throughLoad && AgcDriver::GuestMemory::Watched(fixture.Stencil(), Block)) return false;
        Require(!throughLoad || hooked, "a stencil plane left the write watch while it was loaded and nothing saved its bytes");
        Require(loaded == Texels, std::to_string(loaded) + " of " + std::to_string(Texels) + " samples hold the newest CPU store of a reloaded stencil plane");
    }
    if (duringLoad) {
        const auto kept = fixture.Draw(surface, Fixture::Options(35u, false));
        Require(kept == Texels, std::to_string(kept) + " of " + std::to_string(Texels) + " samples keep the draw whose stencil load met a CPU store");
        return true;
    }
    if (AgcDriver::GuestMemory::Watched(fixture.Stencil(), Block)) AgcDriver::GuestMemory::Unwatch(fixture.Stencil(), Block);
    store(85u);
    const auto tested = fixture.Draw(surface, Fixture::Options(85u, false));
    Require(tested == Texels, std::to_string(tested) + " of " + std::to_string(Texels) + " samples see a CPU store after a stencil plane that was " + (stored ? "stored" : "reloaded") + " left the write watch");
    return true;
}

bool FailedLoadLeavesWatch(Fixture& fixture, bool ownStore) {
    auto context = fixture.device.graphicsContext();
    CopyFailureProbe probe(context, "vkCmdCopyBufferToImage");
    const auto surface = fixture.Surface(1u);
    AgcDriver::Graphics::DepthTarget target{surface.depth, surface.stencil, Extent, surface.format, 1.0f, surface.clearStencil, surface.htile, surface.htileStencil};
    target.depthSwizzle = surface.swizzle;
    Require(AgcDriver::Graphics::DepthSurfaceViewWithStencilWriteIntent(context, target, false, false, false) != VK_NULL_HANDLE, "cannot prime the stencil load");
    fixture.Write(1u, 203u);
    if (ownStore) {
        const std::vector<std::byte> bytes(Block, std::byte{33});
        static_cast<void>(AgcDriver::GuestMemory::StoreOwnBytes(fixture.Stencil(), bytes));
    } else {
        std::memset(reinterpret_cast<void*>(fixture.Stencil()), 33, Block);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }
    AgcDriver::Graphics::SetStencilUnwatchHookForTest([](std::uint64_t, std::size_t, bool checked) { if (checked) CopyFailureProbe::active->failNext = true; });
    bool rejected = false;
    try {
        static_cast<void>(AgcDriver::Graphics::DepthSurfaceViewWithStencilWriteIntent(context, target, false, true, false));
    } catch (const std::runtime_error& error) {
        rejected = std::string_view(error.what()) == "AGC graphics: missing Vulkan function: vkCmdCopyBufferToImage";
    }
    AgcDriver::Graphics::SetStencilUnwatchHookForTest(nullptr);
    probe.failNext = false;
    fixture.device.WaitIdle();
    if (AgcDriver::GuestMemory::Watched(fixture.Stencil(), Block)) return false;
    Require(rejected && probe.refused == 1u, "the stencil load did not reach its injected resolver failure");
    const auto tested = fixture.Draw(surface, Fixture::Options(33u, false));
    Require(tested == Texels, std::to_string(tested) + " of " + std::to_string(Texels) + " samples see the " + (ownStore ? "driver" : "CPU") + " store" + " whose stencil load failed after the plane left the write watch");
    fixture.device.WaitIdle();
    AgcDriver::Graphics::ClearDepthSurfaces(context.device);
    return true;
}

void PublicationWaitsForImport(std::pair<std::uint64_t, std::uint64_t> range, const std::string& what, const std::function<void()>& publish) {
    namespace Gate = AgcDriver::Graphics::MapImportGate;
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> plane{range};
    const auto needed = [&] { return AgcDriver::Graphics::StencilUnwatchLocksGpu(plane); };
    Require(!needed(), what + " was published before the map-time import");
    std::atomic<bool> held{false};
    bool waited = false;
    bool published = false;
    std::jthread import([&] {
        const Gate::ImportHold hold(Gate::StripesOf(range.first, range.second));
        held.store(true, std::memory_order_release);
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!waited && !needed() && std::chrono::steady_clock::now() < limit) {
            waited = Gate::WaitingPublishersForTest() != 0u;
            std::this_thread::yield();
        }
        published = needed();
    });
    while (!held.load(std::memory_order_acquire)) std::this_thread::yield();
    publish();
    import.join();
    Require(!published, what + " was published while a map-time import that had asked for it was running");
    Require(waited, what + " did not wait for a map-time import");
}

void DrawnPlaneWaitsForImport(Fixture& fixture) {
    fixture.WriteDepth(0u, 0u, 0.25f);
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(fixture.Depth(0u), DepthBytes));
    fixture.device.WaitIdle();
    PublicationWaitsForImport({fixture.Depth(0u), fixture.Depth(0u) + DepthBytes}, "a drawn depth plane", [&] { fixture.WriteDepth(0u, 0u, 0.75f); });
    const auto kept = fixture.DepthTexelsEqual(0u, 0u, 0.75f);
    Require(kept == Texels, std::to_string(kept) + " of " + std::to_string(Texels) + " samples keep the depth drawn beside a map-time import");
}

void DebtWaitsForImport(Fixture& fixture) {
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> plane{{{fixture.Stencil(), fixture.Stencil() + Block}}};
    const auto owed = [&] { return AgcDriver::Graphics::StencilUnwatchLocksGpu(plane); };
    const auto surface = fixture.Surface(0u);
    static_cast<void>(fixture.Draw(surface, Fixture::Options(0u, false)));
    AgcDriver::GuestMemory::Unwatch(fixture.Stencil(), Block);
    AgcDriver::GuestMemory::Rewatch(plane);
    Require(AgcDriver::GuestMemory::Watched(fixture.Stencil(), Block) && !owed(), "the stencil plane is not write-watched without a debt");
    std::memset(reinterpret_cast<void*>(fixture.Stencil()), 33, Block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    std::uint32_t tested = 0u;
    PublicationWaitsForImport(plane[0], "the debt of a loaded stencil plane", [&] { tested = fixture.Draw(surface, Fixture::Options(33u, false)); });
    Require(owed() || !AgcDriver::GuestMemory::Watched(fixture.Stencil(), Block), "a loaded stencil plane that is still write-watched owes no baseline");
    Require(tested == Texels, std::to_string(tested) + " of " + std::to_string(Texels) + " samples see the CPU store loaded beside a map-time import");
}

void RetiredClearOwesNothing(Fixture& fixture) {
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> plane{{{fixture.Stencil(), fixture.Stencil() + Block}}};
    const auto owed = [&] { return AgcDriver::Graphics::StencilUnwatchLocksGpu(plane); };
    auto replaced = fixture.Surface(0u);
    replaced.swizzle = 0u;
    replaced.htile = fixture.Stencil(3u);
    replaced.htileStencil = true;
    replaced.clearStencil = 90u;
    std::memset(reinterpret_cast<void*>(replaced.htile), 0xff, Block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(fixture.Draw(replaced, Fixture::Options(37u, true)) == Texels, "source stencil draw did not cover the plane");
    static_cast<void>(DepthFastClearHarness::Draw(fixture.device, fixture.shaders, fixture.Surface(0u), Fixture::Options(0u, false), {Extent.width / 2u, Extent.height / 2u}, std::span(Colors).first(Texels)));
    AgcDriver::GuestMemory::Unwatch(fixture.Stencil(), Block);
    AgcDriver::GuestMemory::Rewatch(plane);
    Require(AgcDriver::GuestMemory::Watched(fixture.Stencil(), Block) && !owed(), "the stencil plane is not write-watched without a debt");
    std::memset(reinterpret_cast<void*>(replaced.htile), 0, Block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    AgcDriver::Graphics::NoteDepthMetadataFill(replaced.htile, Block, 0u);
    Require(!owed(), "an HTILE clear of a surface whose planes another surface took owes a stencil baseline");
    const auto tested = fixture.Draw(replaced, Fixture::Options(90u, false));
    Require(tested == Texels, std::to_string(tested) + " of " + std::to_string(Texels) + " samples see an HTILE clear once the surface takes its planes back");
}

void StoredThenCleared(Fixture& fixture, bool otherSwizzle) {
    auto surface = fixture.Surface(0u);
    surface.htile = fixture.Stencil(3u);
    surface.htileStencil = true;
    surface.clearStencil = 90u;
    std::memset(reinterpret_cast<void*>(surface.htile), 0xff, Block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(fixture.Draw(surface, Fixture::Options(203u, true)) == Texels, "source stencil draw did not cover the plane");
    std::memset(reinterpret_cast<void*>(fixture.Stencil()), 5, Block);
    std::memset(reinterpret_cast<void*>(surface.htile), 0, Block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    AgcDriver::Graphics::NoteDepthMetadataFill(surface.htile, Block, 0u);
    if (otherSwizzle) {
        auto other = fixture.Surface(1u);
        other.swizzle = 0u;
        const auto tested = fixture.Draw(other, Fixture::Options(90u, false));
        Require(tested == Texels, std::to_string(tested) + " of " + std::to_string(Texels) + " samples of a surface with another swizzle see an HTILE clear that followed a CPU store");
    }
    for (const auto* bind : {"first", "second"}) {
        const auto tested = fixture.Draw(surface, Fixture::Options(90u, false));
        Require(tested == Texels, std::to_string(tested) + " of " + std::to_string(Texels) + " samples see an HTILE clear that followed a CPU store at the " + bind + " bind after it");
    }
}

void LeavesWatch(Fixture& fixture, std::string_view mode) {
    if (mode == "leaves_watch_copy_clean") {
        static_cast<void>(fixture.Draw(fixture.Surface(0u), Fixture::Options(0u, false)));
        CopyIntoPlane(fixture, 33u);
        AgcDriver::GuestMemory::Unwatch(fixture.Stencil(), Block);
        const auto tested = fixture.Draw(fixture.Surface(0u), Fixture::Options(33u, false));
        Require(tested == Texels, std::to_string(tested) + " of " + std::to_string(Texels) + " samples of a stencil plane that nobody drew see a GPU copy into it that was queued when the plane left the write watch");
        return;
    }
    const auto store = [&] {
        std::memset(reinterpret_cast<void*>(fixture.Stencil()), 5, Block);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    };
    fixture.Write(0u, 203u);
    const bool again = mode.starts_with("leaves_watch_again");
    const bool complement = mode == "leaves_watch_cpu_complement";
    const bool takenBack = mode == "leaves_watch_cpu_taken_back";
    const bool handedOn = mode == "leaves_watch_cpu_handed_on" || takenBack;
    const bool otherSwizzle = mode.find("_other_swizzle") != std::string_view::npos;
    if (mode == "leaves_watch_cpu_before" || complement || handedOn || otherSwizzle) store();
    if (mode == "leaves_watch_cpu_before_check") AgcDriver::Graphics::SetStencilUnwatchHookForTest([](std::uint64_t address, std::size_t bytes, bool checked) { if (!checked) std::memset(reinterpret_cast<void*>(address), 5, bytes); });
    if (mode == "leaves_watch_cpu_after_check") AgcDriver::Graphics::SetStencilUnwatchHookForTest([](std::uint64_t address, std::size_t bytes, bool checked) { if (checked) std::memset(reinterpret_cast<void*>(address), 5, bytes); });
    AgcDriver::GuestMemory::Unwatch(fixture.Stencil(), Block);
    AgcDriver::Graphics::SetStencilUnwatchHookForTest(nullptr);
    Require(!AgcDriver::GuestMemory::Watched(fixture.Stencil(), Block), "the stencil plane stayed write-watched");
    if (again) {
        if (mode == "leaves_watch_again_cpu") store();
        const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> plane{{{fixture.Stencil(), fixture.Stencil() + Block}}};
        AgcDriver::GuestMemory::Rewatch(plane);
        Require(AgcDriver::GuestMemory::Watched(fixture.Stencil(), Block), "the stencil plane is not write-watched again");
        if (!otherSwizzle) AgcDriver::GuestMemory::Unwatch(fixture.Stencil(), Block);
    }
    if (handedOn) {
        if (takenBack) fixture.Write(1u, 91u);
        const std::uint8_t newest = takenBack ? 91u : 5u;
        const auto tested = fixture.Draw(fixture.Surface(takenBack ? 0u : 2u), Fixture::Options(newest, false));
        static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(fixture.Stencil(), Block));
        fixture.device.WaitIdle();
        std::vector<std::byte> held(Block);
        AgcDriver::GuestMemory::ReadCommitted(fixture.Stencil(), held);
        const auto right = std::ranges::count(held, static_cast<std::byte>(newest));
        const std::string what = takenBack ? "a draw of a second surface, taken back by the first one," : "a CPU store over a drawn stencil plane, handed on to another surface,";
        Require(tested == Texels && right == static_cast<std::ptrdiff_t>(Block), what + " is seen by " + std::to_string(tested) + " of " + std::to_string(Texels) + " samples and " + std::to_string(right) + " of " + std::to_string(Block) + " bytes in memory");
        return;
    }
    if (otherSwizzle) {
        const bool drawn = mode.ends_with("_drawn");
        const bool cleared = mode.ends_with("_cleared");
        auto other = fixture.Surface(1u);
        other.swizzle = 0u;
        if (cleared) {
            other.htile = fixture.Stencil(3u);
            std::memset(reinterpret_cast<void*>(other.htile), 0xff, Block);
            AgcDriver::GuestMemory::BumpCollectEpoch();
            other.htileStencil = true;
        }
        const std::uint8_t newest = drawn ? 91u : cleared ? 0u : 5u;
        static_cast<void>(fixture.Draw(other, Fixture::Options(91u, drawn)));
        if (cleared) {
            AgcDriver::Graphics::NoteDepthMetadataFill(other.htile, Block, 0u);
            Require(fixture.Draw(other, Fixture::Options(0u, false)) == Texels, "the surface with another swizzle does not hold its HTILE clear");
        }
        const auto tested = fixture.Draw(fixture.Surface(0u), Fixture::Options(newest, false));
        Require(tested == Texels, std::to_string(tested) + " of " + std::to_string(Texels) + " samples see " + (drawn ? "the draw of a surface with another swizzle" : cleared ? "the HTILE clear of a surface with another swizzle" : "a CPU store") + " once the first surface has a stencil plane back that left the write watch");
        return;
    }
    if (mode == "leaves_watch_cpu_after") store();
    if (complement) {
        *reinterpret_cast<std::uint8_t*>(fixture.Stencil()) = 0xfau;
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }
    static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(fixture.Stencil(), Block));
    fixture.device.WaitIdle();
    std::vector<std::byte> bytes(Block);
    AgcDriver::GuestMemory::ReadCommitted(fixture.Stencil(), bytes);
    const auto expected = mode == "leaves_watch" || mode == "leaves_watch_again" ? std::byte{203} : std::byte{5};
    const std::uint32_t replaced = complement ? 1u : 0u;
    Require(!complement || bytes.front() == std::byte{0xfa}, "the byte the CPU stored after a stencil plane left the write watch is not in memory");
    const auto kept = std::ranges::count(bytes, expected);
    Require(kept == static_cast<std::ptrdiff_t>(Block - replaced), std::to_string(kept) + " of " + std::to_string(Block) + (expected == std::byte{5} ? " bytes the CPU stored over a drawn stencil plane that leaves the write watch are kept" : " bytes of a drawn stencil plane that left the write watch reached memory"));
    const auto drawn = fixture.Draw(fixture.Surface(0u), Fixture::Options(static_cast<std::uint8_t>(expected), false));
    Require(drawn == Texels - replaced, std::to_string(drawn) + " of " + std::to_string(Texels - replaced) + " samples of a stencil plane that left the write watch are tested against the newest value");
    Require(!complement || fixture.Draw(fixture.Surface(0u), Fixture::Options(0xfau, false)) == 1u, "no sample holds the byte the CPU stored after a stencil plane left the write watch");
}

void PendingClear(Fixture& fixture) {
    auto surface = fixture.Surface(0u);
    surface.htile = fixture.Stencil(3u);
    surface.htileStencil = true;
    surface.clearStencil = 90u;
    const auto bytes = AgcDriver::Graphics::HtileMetadataBytes(Extent);
    Require(bytes <= Block, "HTILE does not fit its fixture allocation");
    std::memset(reinterpret_cast<void*>(surface.htile), 255, bytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(fixture.Draw(surface, Fixture::Options(37u, true)) == Texels, "stencil clear source draw failed");
    std::memset(reinterpret_cast<void*>(surface.htile), 0, bytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    AgcDriver::Graphics::NoteDepthMetadataFill(surface.htile, bytes, 0u);
    auto target = fixture.Surface(1u);
    target.clearStencil = 165u;
    Require(fixture.Draw(target, Fixture::Options(90u, false)) == Texels, "a new stencil owner replaced the pending clear with its clear-register value");
    fixture.CheckStencil(90u);
}

bool StencilCopyKeepsDepth(const AgcDriver::Graphics::Context& context, VkFormat format) {
    const VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, nullptr, 0u, VK_IMAGE_TYPE_2D, format, {4u, 4u, 1u}, 1u, 1u, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT};
    constexpr VkImageSubresourceRange both{VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, 0u, 1u, 0u, 1u};
    constexpr std::array<VkClearDepthStencilValue, 2> values{{{0.5f, 11u}, {0.125f, 22u}}};
    std::array<std::optional<AgcDriver::Graphics::OwnedImage>, 2> images;
    AgcDriver::Graphics::Buffer texel(context, sizeof(float), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    AgcDriver::Graphics::CommandBatch batch(context);
    const auto transferBarrier = [&] { AgcDriver::Graphics::RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT); };
    for (std::size_t index = 0; index != images.size(); ++index) {
        auto& image = images[index].emplace(context, VK_NULL_HANDLE, VK_NULL_HANDLE);
        Require(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &info, nullptr, &image.image) == VK_SUCCESS, "cannot create a copy probe image");
        image.Allocate(context, info, "vkAllocateMemory copy probe");
        Require(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, image.image, image.allocation.Memory(), image.allocation.Offset()) == VK_SUCCESS, "cannot bind a copy probe image");
        const VkImageMemoryBarrier general{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, 0u, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, image.image, both};
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(batch.Handle(), VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0u, 0u, nullptr, 0u, nullptr, 1u, &general);
        context.Function<PFN_vkCmdClearDepthStencilImage>("vkCmdClearDepthStencilImage")(batch.Handle(), image.image, VK_IMAGE_LAYOUT_GENERAL, &values[index], 1u, &both);
    }
    transferBarrier();
    const VkImageCopy stencil{{VK_IMAGE_ASPECT_STENCIL_BIT, 0u, 0u, 1u}, {}, {VK_IMAGE_ASPECT_STENCIL_BIT, 0u, 0u, 1u}, {}, info.extent};
    context.Function<PFN_vkCmdCopyImage>("vkCmdCopyImage")(batch.Handle(), images[0]->image, VK_IMAGE_LAYOUT_GENERAL, images[1]->image, VK_IMAGE_LAYOUT_GENERAL, 1u, &stencil);
    transferBarrier();
    const VkBufferImageCopy depth{0u, 0u, 0u, {VK_IMAGE_ASPECT_DEPTH_BIT, 0u, 0u, 1u}, {}, {1u, 1u, 1u}};
    context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(batch.Handle(), images[1]->image, VK_IMAGE_LAYOUT_GENERAL, texel.Handle(), 1u, &depth);
    AgcDriver::Graphics::RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
    batch.SubmitAndWait();
    texel.Invalidate();
    float kept = 0.0f;
    std::memcpy(&kept, texel.Bytes().data(), sizeof(kept));
    Require(kept == values[1].depth || kept == values[0].depth, "the copy probe read a depth that neither image held");
    return kept == values[1].depth;
}

void MixedPlanes(Fixture& fixture) {
    const bool stencilCopyKeepsDepth = StencilCopyKeepsDepth(fixture.device.graphicsContext(), fixture.format);
    if (!stencilCopyKeepsDepth) std::puts("second depth plane not checked: this Vulkan driver overwrites depth when only stencil is copied between images");
    fixture.WriteDepth(0u, 0u, 0.25f);
    fixture.WriteDepth(1u, 1u, 0.125f);
    fixture.WriteDepth(0u, 1u, 0.5f);
    Require(fixture.DepthTexelsEqual(0u, 0u, 0.5f) == Texels, "the depth plane's own surface lost the depth another surface drew");
    fixture.WriteDepth(0u, 0u, 0.75f);
    Require(fixture.DepthTexelsEqual(1u, 1u, 0.125f) == Texels || !stencilCopyKeepsDepth, "the second depth plane lost its value");
    Require(fixture.DepthTexelsEqual(0u, 0u, 0.75f) == Texels, "a surface that lost its stencil plane stored its older depth over newer depth");
    fixture.CheckDepth(0u, 0.75f);
    if (stencilCopyKeepsDepth) fixture.CheckDepth(1u, 0.125f);
}

void RegisteredAgain(Fixture& fixture) {
    fixture.WriteDepth(2u, 2u, 0.5f);
    fixture.CheckDepth(2u);
    fixture.WriteDepth(2u, 2u, 0.25f);
    auto* memory = reinterpret_cast<void*>(fixture.base);
    GuestAllocations::Mutation().Protect(memory, FixtureBytes, true, true, true, [] {});
    static_cast<void>(fixture.DepthTexelsEqual(2u, 3u, 0.25f));
    fixture.CheckDepth(2u);
}

void Independent(Fixture& fixture) {
    constexpr std::array<std::uint8_t, 3> values{37u, 203u, 91u};
    for (unsigned index = 0; index != values.size(); ++index) fixture.Write(index, values[index], index);
    for (unsigned index = 0; index != values.size(); ++index) {
        fixture.CheckStencil(values[index], index);
        fixture.CheckDepth(index);
    }
}

}

int main(int argc, char** argv) {
    try {
        const std::string_view mode = argc == 1 ? "write" : argc == 2 ? argv[1] : "invalid";
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Fixture fixture(*device, mode == "d16" ? VK_FORMAT_D16_UNORM_S8_UINT : VK_FORMAT_D32_SFLOAT_S8_UINT);
        if (mode == "write" || mode == "d16") SharedWrites(fixture);
        else if (mode == "alternate") AlternatingWrites(fixture);
        else if (mode == "readonly") ReadOnly(fixture);
        else if (mode == "cpu" || mode == "cpu_fresh" || mode.starts_with("leaves_watch")) {
            if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(fixture.Stencil(), Block)) {
                std::puts("skipped, guest write watch unavailable");
                return VulkanTestSkipped;
            }
            if ((mode.starts_with("leaves_watch_again") || mode == "leaves_watch_debt_waits_for_import" || mode == "leaves_watch_retired_clear") && !AgcDriver::GuestMemory::RewatchSupported()) {
                std::puts("skipped, the guest write watch cannot take a range back");
                return VulkanTestSkipped;
            }
            if (mode == "leaves_watch_reloaded_cpu" || mode == "leaves_watch_loaded_cpu" || mode == "leaves_watch_stored_cpu" || mode == "leaves_watch_during_load_cpu" || mode == "leaves_watch_before_hook_cpu" || mode.starts_with("leaves_watch_failed_load_")) {
                if (!(mode.starts_with("leaves_watch_failed_load_") ? FailedLoadLeavesWatch(fixture, mode == "leaves_watch_failed_load_own") : ReloadedPlaneLeavesWatch(fixture, mode))) {
                    std::puts("skipped, the device imports no memory that takes a loaded stencil plane out of the write watch");
                    return VulkanTestSkipped;
                }
            } else if (mode == "leaves_watch_debt_waits_for_import") DebtWaitsForImport(fixture);
            else if (mode == "leaves_watch_retired_clear") RetiredClearOwesNothing(fixture);
            else if (mode.starts_with("leaves_watch")) LeavesWatch(fixture, mode);
            else CpuStore(fixture, mode == "cpu_fresh");
        } else if (mode == "unwatched_cpu_fresh" || mode == "unwatched_cpu_reused" || mode == "unwatched_cpu_after" || mode == "unwatched_gpu_after") {
            UnwatchedHandoff(fixture, mode);
        } else if (mode.find("taken_from_other_swizzle") != std::string_view::npos) {
            if (mode.find("_leaves_watch") != std::string_view::npos && !AgcDriver::GuestMemory::Watched(fixture.Stencil(), Block)) {
                std::puts("skipped, guest write watch unavailable");
                return VulkanTestSkipped;
            }
            TakenFromOtherSwizzle(fixture, mode);
        } else if (mode == "drawn_waits_for_import") DrawnPlaneWaitsForImport(fixture);
        else if (mode == "cpu_cleared" || mode == "unwatched_cpu_cleared" || mode == "unwatched_cpu_cleared_other_swizzle") StoredThenCleared(fixture, mode.ends_with("_other_swizzle"));
        else if (mode == "clear") PendingClear(fixture);
        else if (mode == "independent") {
            Independent(fixture);
            RegisteredAgain(fixture);
            MixedPlanes(fixture);
        } else if (mode == "copy_failure") CopyFailure(fixture);
        else throw std::runtime_error("unknown stencil ownership test arguments");
    } catch (const CopyRefused&) {
        std::puts("skipped, the device imports no memory for a copy into a stencil plane");
        return VulkanTestSkipped;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    std::puts("stencil plane ownership tests passed");
}
