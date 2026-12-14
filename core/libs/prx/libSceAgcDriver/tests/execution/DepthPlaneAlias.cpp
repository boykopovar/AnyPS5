#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "DepthFastClearHarness.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <iostream>
#include <mutex>
#include <string>

namespace {

using DepthFastClearHarness::Compile;
using DepthFastClearHarness::Draw;
using DepthFastClearHarness::DrawOptions;
using DepthFastClearHarness::Require;
using DepthFastClearHarness::Surface;

constexpr std::uint32_t PlaneWidth = 384;
constexpr std::uint32_t PlaneHeight = 200;
constexpr VkExtent2D PlaneExtent{PlaneWidth, PlaneHeight};
constexpr std::size_t Block = 65536;
constexpr std::size_t Units = 6;
constexpr std::size_t PlaneBytes = Units * Block;
constexpr std::size_t UnitTexels = Block / sizeof(float);
constexpr std::size_t PlaneTexels = static_cast<std::size_t>(PlaneWidth) * PlaneHeight;
constexpr std::size_t Overwritten = 1;
constexpr float Vertex = 0.125f;
alignas(256) std::array<std::byte, PlaneTexels * 4u> Colors{};

float* MapView(std::int64_t physical) {
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, PlaneBytes, 0x33, 0, physical, Block) == 0, "cannot map the direct memory");
    return static_cast<float*>(mapped);
}

std::size_t Held(const float* plane, std::size_t unit, float value) {
    const auto* first = plane + unit * UnitTexels;
    return static_cast<std::size_t>(std::count(first, first + UnitTexels, value));
}

void WriteThrough(AgcDriver::VulkanDevice& device, float* view, std::size_t unit, float value) {
    const auto word = std::bit_cast<std::uint32_t>(value);
    const std::array<std::uint32_t, 4> pattern{word, word, word, word};
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Require(device.FillBuffer(reinterpret_cast<std::uintptr_t>(view + unit * UnitTexels), Block, pattern), "the fill through the second view was not recorded");
}

void Aliases(const float* surface, const float* other) {
    const auto base = reinterpret_cast<std::uintptr_t>(surface);
    const auto alias = reinterpret_cast<std::uintptr_t>(other);
    std::array<DirectMemoryAlias, 4> found{};
    Require(DirectMemoryAliases_nid_postfix(base + Block, 2 * Block, found.data(), found.size()) == 1, "two views of one range are not one alias");
    Require(found[0].address == base + Block && found[0].alias == alias + Block && found[0].bytes == 2 * Block, "the alias names the wrong range");
    Require(DirectMemoryAliases_nid_postfix(base + Block, 2 * Block, nullptr, 0) == 1, "an alias query without room does not count");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        std::int64_t physical = 0;
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, PlaneBytes, Block, 0, &physical) == 0, "cannot allocate the direct memory");
        auto* plane = MapView(physical);
        auto* other = MapView(physical);
        Require(plane != other, "the second view has the first one's address");
        const auto base = reinterpret_cast<std::uintptr_t>(plane);
        Aliases(plane, other);
        if (!AgcDriver::GuestMemory::WriteWatched() || !AgcDriver::GuestMemory::Watched(base, PlaneBytes) || !AgcDriver::GuestMemory::Watched(reinterpret_cast<std::uintptr_t>(other), PlaneBytes)) {
            std::puts("skipped, direct memory is not write watched");
            return VulkanTestSkipped;
        }
        const auto shaders = Compile(*device);
        const auto swizzle = AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX);
        const Surface depth{base, 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, swizzle};
        const DrawOptions write{.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS};
        const auto draw = [&] { Require(Draw(*device, shaders, depth, write, PlaneExtent, Colors) == PlaneTexels, "the depth draw did not cover the plane"); };
        const auto store = [&] {
            static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(base, PlaneBytes));
            device->WaitIdle();
        };

        draw();
        WriteThrough(*device, other, Overwritten, Vertex);
        store();
        Require(Held(plane, Overwritten, Vertex) == UnitTexels, "a depth plane was stored over memory written since through another address: " + std::to_string(Held(plane, Overwritten, Vertex)) + " of " + std::to_string(UnitTexels) + " words are left");
        Require(Held(plane, 0, 0.5f) == UnitTexels && Held(plane, 2, 0.5f) == UnitTexels, "a write through another address kept its neighbours from being stored");

        WriteThrough(*device, other, Overwritten, Vertex);
        draw();
        store();
        Require(Held(plane, Overwritten, 0.5f) == UnitTexels, "a depth draw after a write through another address was not stored");
        const Surface mirrored{reinterpret_cast<std::uintptr_t>(other), 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, swizzle};
        DrawOptions older = write;
        older.minDepth = older.maxDepth = 0.25f;
        Require(Draw(*device, shaders, mirrored, older, PlaneExtent, Colors) == PlaneTexels, "the draw through the second view did not cover the plane");
        draw();
        static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(mirrored.depth, PlaneBytes));
        store();
        Require(Held(plane, Overwritten, 0.5f) == UnitTexels, "an older depth plane saved through another address kept a newer one from being stored");
        std::cout << "depth plane alias tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
