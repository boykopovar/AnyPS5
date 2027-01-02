#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthOverwrite.hpp"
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
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::ClipTriangle;
using DepthFastClearHarness::DrawOptions;
using DepthFastClearHarness::Require;
using DepthFastClearHarness::Shaders;

constexpr std::size_t Unit = 65536;
constexpr std::size_t Units = 4;
constexpr std::size_t UnitTexels = Unit / sizeof(float);
constexpr VkExtent2D Large{256, 256};
constexpr VkExtent2D Small{128, 128};
constexpr float Near = 0.25f;
constexpr float Far = 0.75f;
alignas(256) std::array<std::byte, 256u * 256u * 4u> Pixels{};

constexpr std::array<std::uint32_t, 13> vertexIdCode(std::uint32_t shiftX, std::uint32_t shiftY, std::uint32_t mask) {
    return {0x34000a80u + shiftX, 0x34020a80u + shiftY, 0x36000080u + mask, 0x36020280u + mask, 0x4a0000c1u, 0x4a0202c1u, 0x7e000b00u, 0x7e020b01u, 0x7e0402f0u, 0x7e0602f2u, 0xf80008cfu, 0x03020100u, 0xbf810000u};
}

alignas(256) constexpr auto CoveringCode = vertexIdCode(2u, 1u, 4u);
alignas(256) constexpr auto HalfCode = vertexIdCode(1u, 0u, 2u);
alignas(256) constexpr std::array<std::uint32_t, 16> SubnormalCode{0x34000a82u, 0x34020a81u, 0x36000084u, 0x36020284u, 0x4a0000c1u, 0x4a0202c1u, 0x7e000b00u, 0x7e020b01u, 0x7e0402f0u, 0x7e0602f2u, 0x100400ffu, 0x00400000u, 0x100404f6u, 0xf80008cfu, 0x03020100u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 4> UnmaskedPixelCode{0x7e0002f2, 0xf800080f, 0x00000000, 0xbf810000};

std::byte* allocateWatched(std::size_t bytes) {
#ifdef _WIN32
    void* block = GuestArena::GuestArenaAllocate_nid_postfix(bytes, Unit);
    GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
    void* raw = mmap(nullptr, bytes + Unit, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(raw != MAP_FAILED, "cannot map the depth plane");
    const auto begin = reinterpret_cast<std::uintptr_t>(raw);
    void* block = reinterpret_cast<void*>((begin + Unit - 1) & ~static_cast<std::uintptr_t>(Unit - 1));
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
#endif
    GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    return static_cast<std::byte*>(block);
}

class Plane {
public:
    explicit Plane(AgcDriver::VulkanDevice& device) : device(device), memory(allocateWatched(Units * Unit)) {
        std::memset(memory, 0, Units * Unit);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    std::uint32_t Draw(const Shaders& shaders, VkExtent2D extent, float depth, const VkRect2D& rect) {
        const DrawOptions options{.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = depth, .maxDepth = depth, .scissor = rect};
        return DepthFastClearHarness::Draw(device, shaders, {reinterpret_cast<std::uintptr_t>(memory), 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, 24u}, options, extent, std::span(Pixels).first(std::size_t{extent.width} * extent.height * 4u));
    }

    void Store(std::size_t unit = 0, std::size_t count = Units) {
        AgcDriver::Graphics::FlushDepthPlanes(reinterpret_cast<std::uintptr_t>(memory) + unit * Unit, count * Unit);
        device.WaitIdle();
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    std::size_t Count(std::size_t unit, float depth) const {
        std::vector<float> texels(UnitTexels);
        std::memcpy(texels.data(), memory + unit * Unit, Unit);
        return static_cast<std::size_t>(std::ranges::count(texels, depth));
    }

private:
    AgcDriver::VulkanDevice& device;
    std::byte* memory;
};

std::uint64_t storesDuring(const auto& work) {
    const auto before = AgcDriver::Graphics::DepthPlaneStoreCounts();
    work();
    return AgcDriver::Graphics::DepthPlaneStoreCounts().stores - before.stores;
}

void testCoverage() {
    using AgcDriver::Graphics::CoversViewport;
    const ClipTriangle covering{{{-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}}};
    const ClipTriangle reversed{covering[0], covering[2], covering[1]};
    const ClipTriangle half{{{-1.0f, -1.0f, 0.5f, 1.0f}, {1.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 1.0f, 0.5f, 1.0f}}};
    Require(CoversViewport(covering, false) && CoversViewport(reversed, false), "a triangle around the viewport is not seen as covering it");
    Require(!CoversViewport(half, false), "a triangle over half of the viewport is seen as covering it");
    Require(CoversViewport(half, true), "a rectangle over the viewport is not seen as covering it");
    auto shorter = covering;
    shorter[1][0] = 2.9f;
    Require(!CoversViewport(shorter, false), "a triangle that leaves out a corner is seen as covering the viewport");
    auto narrow = half;
    narrow[1][0] = 0.9f;
    Require(!CoversViewport(narrow, true), "a rectangle narrower than the viewport is seen as covering it");
    auto clipped = covering;
    clipped[2][2] = 1.5f;
    Require(!CoversViewport(clipped, false), "a triangle beyond the far plane is seen as covering the viewport");
    auto perspective = covering;
    perspective[2][3] = 2.0f;
    Require(!CoversViewport(perspective, false), "a triangle with unequal w is seen as covering the viewport");
    auto tilted = half;
    tilted[1][2] = 0.25f;
    tilted[2][2] = 0.25f;
    Require(!CoversViewport(tilted, true), "a rectangle whose fourth corner can be clipped is seen as covering the viewport");
    const ClipTriangle flat{covering[0], covering[0], covering[0]};
    Require(!CoversViewport(flat, false), "a triangle without area is seen as covering the viewport");
}

void testShaders(const Shaders& covering, const Shaders& buffered, const Shaders& masked, const Shaders& subnormal) {
    const auto corners = AgcDriver::Graphics::ConstantClipTriangle(covering.vertex.spirv.Words(), 0u, 0u);
    const ClipTriangle expected{{{-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}}};
    Require(corners == expected, "the positions of a vertex shader that only reads the vertex index are wrong");
    const auto shifted = AgcDriver::Graphics::ConstantClipTriangle(covering.vertex.spirv.Words(), 1u, 0u);
    Require(shifted && *shifted != expected, "the first vertex of the draw does not reach the vertex shader");
    Require(!AgcDriver::Graphics::ConstantClipTriangle(buffered.vertex.spirv.Words(), 0u, 0u), "a vertex shader that reads a buffer has constant positions");
    Require(!AgcDriver::Graphics::ConstantClipTriangle(subnormal.vertex.spirv.Words(), 0u, 0u), "positions computed from subnormal values are taken as the ones of the device");
    Require(AgcDriver::Graphics::KeepsEveryFragment(covering.pixel.spirv.Words()), "a pixel shader without a kill is seen as dropping fragments");
    Require(!AgcDriver::Graphics::KeepsEveryFragment(masked.pixel.spirv.Words()), "a pixel shader with a kill is seen as keeping every fragment");
}

void testHandover(AgcDriver::VulkanDevice& device, const Shaders& shaders, const VkRect2D& rect, std::uint64_t stores, const std::string& what) {
    Plane plane(device);
    Require(plane.Draw(shaders, Large, Near, {{0, 0}, Large}) > Large.width * Large.height / 4u, "the draw into the larger target is missing");
    std::uint32_t covered = 0;
    Require(storesDuring([&] { covered = plane.Draw(shaders, Small, Far, rect); }) == stores, what + " stored the larger target an unexpected number of times");
    plane.Store();
    Require(plane.Count(0, Far) == covered, what + " left " + std::to_string(plane.Count(0, Far)) + " texels at its depth in memory, expected " + std::to_string(covered));
    for (std::size_t unit = 1; unit < Units; ++unit) {
        Require(plane.Count(unit, Far) == 0u, what + " changed memory outside its target");
    }
}

void testPadding(AgcDriver::VulkanDevice& device, const Shaders& shaders) {
    constexpr VkExtent2D Partial{192, 128};
    Plane plane(device);
    plane.Draw(shaders, Large, Near, {{0, 0}, Large});
    plane.Draw(shaders, Partial, Far, {{0, 0}, Partial});
    plane.Store();
    Require(plane.Count(0, Far) == UnitTexels, "a target that ends inside a unit did not replace its first unit");
    Require(plane.Count(1, Far) == UnitTexels / 2u && plane.Count(1, Near) == UnitTexels / 2u, "a target that ends inside a unit left " + std::to_string(plane.Count(1, Far)) + " new and " + std::to_string(plane.Count(1, Near)) + " old texels there");
    for (std::size_t unit = 2; unit < Units; ++unit) Require(plane.Count(unit, Near) == UnitTexels, "the larger target lost a unit outside a target that ends inside a unit");
}

void testStencil(AgcDriver::VulkanDevice& device, const Shaders& shaders, bool replaced, bool metadata) {
    constexpr std::uint8_t Kept = 0x5a;
    constexpr std::uint8_t Written = 0x33;
    auto* const depth = allocateWatched(Units * Unit);
    auto* const stencil = allocateWatched(Units * Unit);
    auto* const htile = allocateWatched(DepthFastClearHarness::HtileBytes);
    std::memset(depth, 0, Units * Unit);
    std::memset(stencil, 0, Units * Unit);
    std::memset(htile, 0xff, DepthFastClearHarness::HtileBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto draw = [&](VkExtent2D extent, bool withStencil, const DrawOptions& options) {
        const DepthFastClearHarness::Surface surface{reinterpret_cast<std::uintptr_t>(depth), withStencil ? reinterpret_cast<std::uintptr_t>(stencil) : 0, withStencil && metadata ? reinterpret_cast<std::uintptr_t>(htile) : 0, false, withStencil ? VK_FORMAT_D32_SFLOAT_S8_UINT : VK_FORMAT_D32_SFLOAT, 0, 0, 24u};
        return DepthFastClearHarness::Draw(device, shaders, surface, options, extent, std::span(Pixels).first(std::size_t{extent.width} * extent.height * 4u));
    };
    const auto what = std::string(replaced ? "replacing" : "leaving") + " the stencil plane " + (metadata ? "with" : "without") + " HTILE";
    const auto texels = Small.width * Small.height;
    const auto replace = [](std::uint32_t value) { return VkStencilOpState{VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_REPLACE, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, value}; };
    draw(Small, true, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .stencilTest = true, .stencil = replace(Kept), .minDepth = Near, .maxDepth = Near});
    draw(Large, false, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = Near, .maxDepth = Near});
    Require(storesDuring([&] { draw(Small, true, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .stencilTest = replaced, .stencil = replace(Written), .minDepth = Far, .maxDepth = Far}); }) == 0u, "a draw " + what + " stored the larger target");
    const VkStencilOpState equal{VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_EQUAL, 0xffu, 0u, replaced ? Written : Kept};
    const auto right = draw(Small, true, {.depthTest = true, .depthCompare = VK_COMPARE_OP_EQUAL, .stencilTest = true, .stencil = equal, .minDepth = Far, .maxDepth = Far});
    Require(right == texels, "a draw " + what + " left " + std::to_string(right) + " right texels, expected " + std::to_string(texels));
}

void testKeptTail(AgcDriver::VulkanDevice& device, const Shaders& shaders) {
    Plane plane(device);
    plane.Draw(shaders, Large, Near, {{0, 0}, Large});
    plane.Draw(shaders, Small, Far, {{0, 0}, Small});
    plane.Store();
    Require(plane.Count(0, Far) == UnitTexels, "the smaller target did not replace its unit");
    for (std::size_t unit = 1; unit < Units; ++unit) Require(plane.Count(unit, Near) == UnitTexels, "the larger target lost a unit outside the smaller one");
    plane.Draw(shaders, Small, Near, {{0, 0}, Small});
    Require(storesDuring([&] { plane.Draw(shaders, Large, Far, {{0, 0}, Large}); }) == 0u, "a larger target that is overwritten stored the smaller one");
    plane.Store();
    for (std::size_t unit = 0; unit < Units; ++unit) Require(plane.Count(unit, Far) == UnitTexels, "the larger target did not replace the whole plane");
}

void testPartialStore(AgcDriver::VulkanDevice& device, const Shaders& covering, const Shaders& shaders) {
    Plane plane(device);
    plane.Draw(covering, Large, Near, {{0, 0}, Large});
    const auto covered = plane.Draw(shaders, Small, Far, {{0, 0}, Small});
    plane.Store(1, 1);
    plane.Store();
    Require(plane.Count(0, Far) == covered, "a store of one unit of the larger target wrote over the smaller one");
    for (std::size_t unit = 1; unit < Units; ++unit) Require(plane.Count(unit, Near) == UnitTexels, "the larger target lost a unit when one of its units was stored");
}

}

int main() {
    try {
        testCoverage();
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto* vertices = DepthFastClearHarness::Triangles().data();
        const auto covering = DepthFastClearHarness::Compile(*device, vertices, CoveringCode, UnmaskedPixelCode);
        const auto half = DepthFastClearHarness::Compile(*device, vertices, HalfCode, UnmaskedPixelCode);
        const auto buffered = DepthFastClearHarness::Compile(*device, vertices, DepthFastClearHarness::VertexCode, UnmaskedPixelCode);
        const auto masked = DepthFastClearHarness::Compile(*device, vertices, CoveringCode);
        const auto subnormal = DepthFastClearHarness::Compile(*device, vertices, SubnormalCode, UnmaskedPixelCode);
        testPartialStore(*device, covering, covering);
        testPartialStore(*device, covering, half);
        if (std::getenv("APS5_NO_BLOCK_TRACKING") != nullptr) {
            std::puts("depth plane overwrites without block tracking passed");
            return 0;
        }
        testShaders(covering, buffered, masked, subnormal);
        testHandover(*device, covering, {{0, 0}, Small}, 0u, "a draw over the whole smaller target");
        testHandover(*device, covering, {{0, 0}, {Small.width / 2u, Small.height}}, 1u, "a draw into half of the smaller target");
        testHandover(*device, half, {{0, 0}, Small}, 1u, "a triangle over half of the smaller target");
        testHandover(*device, buffered, {{0, 0}, Small}, 1u, "a draw with vertices in memory");
        testHandover(*device, masked, {{0, 0}, Small}, 1u, "a draw whose pixel shader can drop fragments");
        testKeptTail(*device, covering);
        testPadding(*device, covering);
        for (const bool replaced : {false, true}) {
            for (const bool metadata : {false, true}) testStencil(*device, covering, replaced, metadata);
        }
        std::puts("depth plane overwrites passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
