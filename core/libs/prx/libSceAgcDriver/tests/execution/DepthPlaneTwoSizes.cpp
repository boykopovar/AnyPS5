#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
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
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <semaphore>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace {

using AgcDriver::Graphics::ColorTargetLayout;
using AgcDriver::Graphics::ColorTileMode;
using DepthFastClearHarness::Require;
using DepthFastClearHarness::Surface;

constexpr std::size_t Unit = 65536;
constexpr std::size_t Units = 4;
constexpr std::uint32_t MaxTexels = 512u * 256u;
constexpr float Start = 0.125f;
constexpr float Near = 0.25f;
constexpr float Between = 0.375f;
constexpr float Far = 0.75f;
alignas(256) std::array<std::byte, MaxTexels * 4u> Pixels{};

struct PlaneFormat {
    VkFormat format;
    VkFormat withStencil;
    std::uint32_t bytes;
    VkExtent2D block;
    std::string name;

    std::array<std::byte, 4> Encode(float depth) const {
        std::array<std::byte, 4> texel{};
        const auto unorm = static_cast<std::uint16_t>(depth * 65535.0f + 0.5f);
        if (bytes == 2u) std::memcpy(texel.data(), &unorm, 2u);
        else std::memcpy(texel.data(), &depth, 4u);
        return texel;
    }

    float Decode(const std::byte* texel) const {
        std::uint16_t unorm = 0;
        float depth = 0.0f;
        if (bytes == 2u) std::memcpy(&unorm, texel, 2u);
        else std::memcpy(&depth, texel, 4u);
        return bytes == 2u ? static_cast<float>(unorm) / 65535.0f : depth;
    }
};

std::byte* AllocateWatched(std::size_t bytes) {
#ifdef _WIN32
    void* block = GuestArena::GuestArenaAllocate_nid_postfix(bytes, Unit);
    GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
    void* raw = mmap(nullptr, bytes + Unit, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(raw != MAP_FAILED, "cannot map the depth plane");
    const auto begin = reinterpret_cast<std::uintptr_t>(raw);
    const auto aligned = (begin + Unit - 1) & ~static_cast<std::uintptr_t>(Unit - 1);
    if (aligned != begin) munmap(raw, aligned - begin);
    if (aligned + bytes != begin + bytes + Unit) munmap(reinterpret_cast<void*>(aligned + bytes), begin + Unit - aligned);
    void* block = reinterpret_cast<void*>(aligned);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
#endif
    GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    return static_cast<std::byte*>(block);
}

class QueuedRead {
public:
    explicit QueuedRead(std::span<const std::byte> memory) {
        const auto begin = reinterpret_cast<std::uintptr_t>(memory.data());
        Queue().Enqueue([this] {
            running.release();
            finish.acquire();
        }, {});
        running.acquire();
        Queue().Enqueue([this, memory] { seen.assign(memory.begin(), memory.end()); }, {}, 0, {}, {{begin, begin + memory.size()}});
    }

    ~QueuedRead() { Finish(); }

    std::span<const std::byte> Finish() {
        if (!finished) finish.release();
        finished = true;
        while (Queue().Outstanding() != 0u) std::this_thread::yield();
        return seen;
    }

    QueuedRead(const QueuedRead&) = delete;
    QueuedRead& operator=(const QueuedRead&) = delete;

private:
    static AgcDriver::DriverDetail::DrawPipeline& Queue() { return AgcDriver::DriverDetail::DrawPipeline::Queue0(); }

    std::vector<std::byte> seen;
    bool finished = false;
    std::binary_semaphore running{0};
    std::binary_semaphore finish{0};
};

class SharedPlane {
public:
    SharedPlane(AgcDriver::VulkanDevice& device, const DepthFastClearHarness::Shaders& shaders, const PlaneFormat& format)
        : device(device), shaders(shaders), format(format), memory(AllocateWatched(Units * Unit)), stencils{AllocateWatched(Units * Unit), AllocateWatched(Units * Unit)}, expected(Units * Unit) {
        Write(Start);
    }

    std::span<const std::byte> Memory() const { return {memory, Units * Unit}; }

    std::vector<std::byte> Expected() const { return expected; }

    VkExtent2D BoundExtent() const { return AgcDriver::Graphics::ActiveDepthExtent(device.Device(), reinterpret_cast<std::uintptr_t>(memory)).value_or(VkExtent2D{}); }

    void Fill(float depth) {
        Write(depth);
        std::uint32_t pattern = 0;
        std::memcpy(&pattern, expected.data(), sizeof(pattern));
        AgcDriver::Graphics::NoteDepthMetadataFill(reinterpret_cast<std::uintptr_t>(memory), Units * Unit, pattern);
    }

    VkExtent2D Blocks(std::uint32_t across, std::uint32_t down) const { return {format.block.width * across, format.block.height * down}; }

    void Draw(VkExtent2D extent, const VkRect2D& rect, float depth, std::size_t stencil = 0) {
        const auto covered = Submit(extent, stencil, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = depth, .maxDepth = depth, .scissor = rect});
        Require(covered == rect.extent.width * rect.extent.height, "a draw into the " + format.name + " plane did not cover its rectangle");
        const auto layout = Layout(extent);
        auto texels = Texels(extent);
        const auto texel = format.Encode(depth);
        for (std::uint32_t y = 0; y < rect.extent.height; ++y) {
            for (std::uint32_t x = 0; x < rect.extent.width; ++x) std::memcpy(texels.data() + (static_cast<std::size_t>(rect.offset.y + y) * extent.width + rect.offset.x + x) * format.bytes, texel.data(), format.bytes);
        }
        layout.Tile(texels, std::span(expected).first(layout.Bytes()));
    }

    void Bind(VkExtent2D extent, std::size_t stencil) { static_cast<void>(Submit(extent, stencil, {})); }

    void ExpectDepth(VkExtent2D extent, const std::string& when, std::size_t stencil = 0) {
        const auto texels = Texels(extent);
        std::uint32_t behind = 0;
        for (std::size_t at = 0; at < texels.size(); at += format.bytes) behind += format.Decode(texels.data() + at) > 0.5f ? 1u : 0u;
        const auto passed = Submit(extent, stencil, {});
        Require(passed == behind, std::to_string(passed) + " texels of the " + std::to_string(extent.width) + "x" + std::to_string(extent.height) + " target of the " + format.name + " plane lie behind depth 0.5 " + when + ", expected " + std::to_string(behind));
    }

    void ExpectStored(const std::string& when) {
        AgcDriver::Graphics::FlushDepthPlanes(reinterpret_cast<std::uintptr_t>(memory), Units * Unit);
        device.WaitIdle();
        AgcDriver::GuestMemory::BumpCollectEpoch();
        std::size_t wrong = 0;
        for (std::size_t at = 0; at < expected.size(); at += format.bytes) wrong += std::memcmp(memory + at, expected.data() + at, format.bytes) != 0 ? 1u : 0u;
        Require(wrong == 0u, std::to_string(wrong) + " of " + std::to_string(expected.size() / format.bytes) + " texels in the memory of the " + format.name + " plane are wrong " + when);
    }

    void ExpectRead(std::span<const std::byte> seen, std::span<const std::byte> older, const std::string& when) const {
        const auto start = format.Encode(Start);
        std::size_t newer = 0;
        for (std::size_t at = 0; at < seen.size(); at += format.bytes) newer += std::memcmp(seen.data() + at, older.data() + at, format.bytes) != 0 && std::memcmp(seen.data() + at, start.data(), format.bytes) != 0 ? 1u : 0u;
        Require(!seen.empty() && newer == 0u, "a queued draw read " + std::to_string(newer) + " texels of the " + format.name + " plane that were drawn behind it, " + when);
    }

private:
    void Write(float depth) {
        const auto texel = format.Encode(depth);
        for (std::size_t at = 0; at < expected.size(); at += format.bytes) std::memcpy(expected.data() + at, texel.data(), format.bytes);
        std::memcpy(memory, expected.data(), expected.size());
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    ColorTargetLayout Layout(VkExtent2D extent) const { return {extent.width, extent.height, ColorTileMode::Z64KBX, format.bytes, 0u}; }

    std::vector<std::byte> Texels(VkExtent2D extent) const {
        const auto layout = Layout(extent);
        std::vector<std::byte> texels(static_cast<std::size_t>(extent.width) * extent.height * format.bytes);
        layout.Detile(std::span(expected).first(layout.Bytes()), texels);
        return texels;
    }

    std::uint32_t Submit(VkExtent2D extent, std::size_t stencil, const DepthFastClearHarness::DrawOptions& options) {
        const Surface surface{reinterpret_cast<std::uintptr_t>(memory), stencil == 0 ? 0 : reinterpret_cast<std::uintptr_t>(stencils.at(stencil - 1)), 0, false, stencil == 0 ? format.format : format.withStencil, 0, 0, 24u};
        return DepthFastClearHarness::Draw(device, shaders, surface, options, extent, std::span(Pixels).first(static_cast<std::size_t>(extent.width) * extent.height * 4u));
    }

    AgcDriver::VulkanDevice& device;
    const DepthFastClearHarness::Shaders& shaders;
    const PlaneFormat& format;
    std::byte* memory;
    std::array<std::byte*, 2> stencils;
    std::vector<std::byte> expected;
};

VkRect2D All(VkExtent2D extent) {
    return {{0, 0}, extent};
}

VkRect2D LeftHalf(VkExtent2D extent) {
    return {{0, 0}, {extent.width / 2u, extent.height}};
}

VkRect2D Middle(VkExtent2D extent) {
    return {{static_cast<std::int32_t>(extent.width / 4u), static_cast<std::int32_t>(extent.height / 4u)}, {extent.width / 2u, extent.height / 2u}};
}

void TestSmallerOverLarger(SharedPlane plane) {
    const auto large = plane.Blocks(2, 2);
    const auto small = plane.Blocks(1, 1);
    plane.Draw(large, All(large), Near);
    plane.Draw(small, LeftHalf(small), Far);
    plane.ExpectDepth(small, "after a draw into its left half behind a draw into a larger target");
    plane.ExpectStored("after a draw into a larger target and one into a smaller target");
}

void TestLargerOverSmaller(SharedPlane plane) {
    const auto large = plane.Blocks(2, 2);
    const auto small = plane.Blocks(1, 1);
    plane.Draw(small, All(small), Far);
    plane.Draw(large, Middle(large), Near);
    plane.ExpectDepth(large, "after a draw into its middle behind a draw into a smaller target");
    plane.ExpectStored("after a draw into a smaller target and one into a larger target");
}

void TestBackAndForth(SharedPlane plane) {
    const auto large = plane.Blocks(2, 2);
    const auto wide = plane.Blocks(2, 1);
    plane.Draw(large, All(large), Near);
    plane.Draw(wide, LeftHalf(wide), Far);
    plane.Draw(large, Middle(large), Far);
    plane.ExpectDepth(large, "after draws into a larger, a smaller and the larger target");
    plane.ExpectDepth(wide, "after draws into a larger, a smaller and the larger target");
    plane.ExpectStored("after draws into a larger, a smaller and the larger target");
    plane.Draw(wide, Middle(wide), Near);
    plane.Draw(large, LeftHalf(large), Far);
    plane.Draw(wide, {{0, 0}, {64, 64}}, Near);
    plane.ExpectStored("after three more draws that change the target's size");
    plane.ExpectDepth(large, "after three more draws that change the target's size");
}

void TestBesideQueuedRead(SharedPlane plane) {
    const auto whole = plane.Blocks(2, 2);
    const VkExtent2D shorter{whole.width, whole.height - 1u};
    plane.Draw(whole, All(whole), Near);
    {
        QueuedRead read(plane.Memory());
        const auto older = plane.Expected();
        plane.Draw(shorter, All(shorter), Between);
        plane.Draw(whole, All(whole), Far);
        plane.ExpectRead(read.Finish(), older, "in a shorter target and in the whole one");
    }
    plane.ExpectDepth(whole, "after a draw into a shorter target and one into this target while a queued draw reads the memory");
    plane.ExpectStored("after a draw into a shorter target and one into the whole target while a queued draw reads it");
}

void TestThreeTargetsBesideQueuedRead(SharedPlane plane) {
    const auto whole = plane.Blocks(2, 2);
    const VkExtent2D shorter{whole.width, whole.height - 1u};
    const VkExtent2D shortest{whole.width, whole.height - 2u};
    plane.Draw(whole, All(whole), Near);
    {
        QueuedRead read(plane.Memory());
        const auto older = plane.Expected();
        plane.Draw(shortest, All(shortest), Between);
        plane.Draw(shorter, All(shorter), Far);
        plane.ExpectRead(read.Finish(), older, "in two shorter targets");
    }
    plane.ExpectStored("after draws into two shorter targets while a queued draw reads it");
}

void TestLargerBoundBesideQueuedRead(SharedPlane plane) {
    const auto whole = plane.Blocks(2, 2);
    const auto wide = plane.Blocks(2, 1);
    plane.Draw(whole, All(whole), Near, 1);
    {
        QueuedRead read(plane.Memory());
        const auto older = plane.Expected();
        plane.Draw(wide, All(wide), Far, 2);
        plane.Bind(whole, 1);
        plane.ExpectRead(read.Finish(), older, "in a smaller target");
    }
    plane.ExpectStored("after a draw into a smaller target, and a larger one bound without a draw while a queued draw reads the plane");
}

void TestInheritedDrawBesideQueuedRead(SharedPlane plane) {
    const auto whole = plane.Blocks(2, 2);
    const VkExtent2D shorter{whole.width, whole.height - 1u};
    {
        QueuedRead read(plane.Memory());
        const auto older = plane.Expected();
        plane.Draw(shorter, All(shorter), Between, 1);
        plane.Bind(shorter, 2);
        plane.Draw(whole, All(whole), Far);
        plane.ExpectRead(read.Finish(), older, "in a target whose draw the target of another stencil plane took over");
    }
    plane.ExpectStored("after a draw that the target of another stencil plane took over while a queued draw reads it");
}

void TestFillBetweenSizes(SharedPlane plane) {
    const auto whole = plane.Blocks(2, 2);
    const VkExtent2D shorter{whole.width, whole.height - 1u};
    plane.Draw(whole, All(whole), Near, 1);
    plane.Draw(shorter, All(shorter), Between, 2);
    plane.ExpectStored("after draws into two targets with their own stencil planes");
    plane.Fill(Far);
    plane.Draw(shorter, LeftHalf(shorter), Near, 2);
    plane.ExpectDepth(whole, "after a fill of the plane and a draw into a shorter target", 1);
    plane.Draw(whole, Middle(whole), Between, 1);
    plane.ExpectStored("after a fill of the plane and draws into two targets");
}

void TestDisplacedTargetEnds(SharedPlane plane, SharedPlane before, SharedPlane after) {
    const auto whole = plane.Blocks(2, 2);
    const VkExtent2D shorter{whole.width, whole.height - 1u};
    before.Draw(whole, All(whole), Near);
    {
        const QueuedRead read(plane.Memory());
        plane.Draw(shorter, All(shorter), Between);
        plane.Draw(whole, All(whole), Far);
        const auto bound = plane.BoundExtent();
        Require(bound.width == whole.width && bound.height == whole.height, "the extent of the plane is that of a target that only waits for its store");
    }
    plane.ExpectStored("after a draw into the whole target behind one that had to wait");
    const auto released = AgcDriver::Graphics::DepthSurfacesReleased();
    after.Draw(whole, All(whole), Near);
    Require(AgcDriver::Graphics::DepthSurfacesReleased() > released, "a target that lost its plane while a queued draw read it is never released");
}

void TestDisplacedTargetReturns(SharedPlane plane, SharedPlane other) {
    const auto whole = plane.Blocks(2, 2);
    const VkExtent2D shorter{whole.width, whole.height - 1u};
    {
        const QueuedRead read(plane.Memory());
        plane.Draw(shorter, All(shorter), Between);
        plane.Draw(whole, All(whole), Far);
    }
    plane.Draw(shorter, LeftHalf(shorter), Near);
    const auto bound = plane.BoundExtent();
    Require(bound.width == shorter.width && bound.height == shorter.height, "a target that takes its plane back after it had to wait counts as retired");
    other.Draw(whole, All(whole), Near);
    plane.ExpectDepth(shorter, "after a draw into a target that had to wait and took its plane back");
    plane.ExpectStored("after a target that had to wait took its plane back");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto shaders = DepthFastClearHarness::Compile(*device);
        const std::array formats{PlaneFormat{VK_FORMAT_D32_SFLOAT, VK_FORMAT_D32_SFLOAT_S8_UINT, 4u, {128, 128}, "Z_32_FLOAT"}, PlaneFormat{VK_FORMAT_D16_UNORM, VK_FORMAT_D16_UNORM_S8_UINT, 2u, {256, 128}, "Z_16"}};
        for (const auto& format : formats) {
            TestSmallerOverLarger({*device, shaders, format});
            TestLargerOverSmaller({*device, shaders, format});
            TestBackAndForth({*device, shaders, format});
            TestBesideQueuedRead({*device, shaders, format});
            TestThreeTargetsBesideQueuedRead({*device, shaders, format});
            TestLargerBoundBesideQueuedRead({*device, shaders, format});
            TestInheritedDrawBesideQueuedRead({*device, shaders, format});
            TestFillBetweenSizes({*device, shaders, format});
            TestDisplacedTargetEnds({*device, shaders, format}, {*device, shaders, format}, {*device, shaders, format});
            TestDisplacedTargetReturns({*device, shaders, format}, {*device, shaders, format});
        }
        std::puts("two target sizes on one depth plane passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
