#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "DepthFastClearHarness.hpp"
#include "VulkanDeviceContext.hpp"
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
#include <exception>
#include <iostream>
#include <limits>
#include <mutex>
#include <span>
#include <string>

namespace {

using DepthFastClearHarness::Compile;
using DepthFastClearHarness::Draw;
using DepthFastClearHarness::DrawOptions;
using DepthFastClearHarness::Require;
using DepthFastClearHarness::Shaders;
using DepthFastClearHarness::Surface;

constexpr VkExtent2D Extent{128, 128};
constexpr std::size_t Block = 65536;
constexpr std::size_t Texels = Block / sizeof(float);
constexpr std::size_t Blocks = 8;
constexpr std::size_t Part = Texels / 4u;
constexpr std::size_t CpuCopyBytes = 256u << 10u;
constexpr float Untouched = 0.125f;
constexpr float Drawn = 0.5f;
constexpr float Copied = 0.25f;

alignas(256) std::array<std::byte, Texels * 4u> Colors{};

std::byte* AllocateBlocks(std::size_t bytes) {
#ifdef _WIN32
    void* block = GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block);
    if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
    Require(block != nullptr, "cannot allocate the depth plane blocks");
#else
    void* raw = mmap(nullptr, bytes + Block, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(raw != MAP_FAILED, "cannot map the depth plane blocks");
    const auto begin = reinterpret_cast<std::uintptr_t>(raw);
    const auto aligned = (begin + Block - 1) & ~static_cast<std::uintptr_t>(Block - 1);
    if (aligned != begin) munmap(raw, aligned - begin);
    if (aligned + bytes != begin + bytes + Block) munmap(reinterpret_cast<void*>(aligned + bytes), begin + Block - aligned);
    void* block = reinterpret_cast<void*>(aligned);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
#endif
    GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    return static_cast<std::byte*>(block);
}

class Memory {
public:
    Memory(AgcDriver::VulkanDevice& device, const Shaders& shaders) : device(device), shaders(shaders), memory(AllocateBlocks(Blocks * Block)) {}

    std::uint64_t At(std::size_t block) const { return reinterpret_cast<std::uintptr_t>(memory) + block * Block; }
    float* Values(std::size_t block) const { return reinterpret_cast<float*>(memory) + block * Texels; }

    void Begin() const {
        AgcDriver::Graphics::ClearDepthSurfaces(AgcDriver::VulkanDeviceTestAccess::ContextOf(device).device);
        std::fill_n(Values(0), Blocks * Texels, Untouched);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    void Fill(std::size_t block, float depth) const {
        std::fill_n(Values(block), Texels, depth);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    void DrawPlane(std::size_t block, float depth) const {
        const Surface surface{At(block), 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, AgcDriver::Graphics::XorSwizzleMode(AgcDriver::Graphics::TextureTileMode::kZ64KBX)};
        const DrawOptions options{.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = depth, .maxDepth = depth};
        Require(Draw(device, shaders, surface, options, Extent, std::span(Colors)) == Texels, "the draw did not cover the depth plane");
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    bool Copy(std::size_t to, std::size_t from, std::size_t first = 0, std::size_t texels = Texels) const {
        const auto offset = first * sizeof(float);
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        const auto outcome = device.CopyBuffer(At(to) + offset, At(from) + offset, texels * sizeof(float), CpuCopyBytes, std::numeric_limits<std::size_t>::max(), 0, 0, 0, [](std::span<const std::byte>, std::uint64_t) {});
        return outcome.path == 0 || outcome.path == 1 || outcome.path == 3;
    }

    void Finish(std::size_t block) const {
        static_cast<void>(AgcDriver::Graphics::FlushDepthPlanes(At(block), Block));
        AgcDriver::GuestMemory::FlushGpuWrites(At(block), Block);
        device.WaitIdle();
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::Graphics::Recorder::DestroyThreadDeferred();
    }

    void Holds(std::size_t block, float depth, const char* what, std::size_t first = 0, std::size_t texels = Texels) const {
        const auto* begin = Values(block) + first;
        const auto held = static_cast<std::size_t>(std::count(begin, begin + texels, depth));
        Require(held == texels, std::string(what) + ": " + std::to_string(held) + " of " + std::to_string(texels) + " texels hold " + std::to_string(depth) + ", the first one is " + std::to_string(*begin));
    }

private:
    AgcDriver::VulkanDevice& device;
    const Shaders& shaders;
    std::byte* memory;
};

void WholePlaneRead(const Memory& memory) {
    memory.DrawPlane(0, Drawn);
    if (!memory.Copy(2, 0)) {
        memory.Holds(2, Untouched, "the destination of a refused copy of a drawn depth plane");
        return;
    }
    memory.Finish(2);
    memory.Holds(2, Drawn, "a copy of a drawn depth plane");
}

void PartOfThePlaneRead(const Memory& memory) {
    memory.DrawPlane(0, Drawn);
    if (!memory.Copy(2, 0, Part, Part)) {
        memory.Holds(2, Untouched, "the destination of a refused copy of a part of a drawn depth plane");
        return;
    }
    memory.Finish(2);
    memory.Holds(2, Drawn, "a copy of a part of a drawn depth plane", Part, Part);
    memory.Holds(2, Untouched, "the memory before that copy", 0, Part);
    memory.Holds(2, Untouched, "the memory behind that copy", 2u * Part, Texels - 2u * Part);
}

void WholePlaneWritten(const Memory& memory) {
    memory.Fill(4, Copied);
    memory.DrawPlane(0, Drawn);
    if (!memory.Copy(0, 4)) return;
    memory.Finish(0);
    memory.Holds(0, Copied, "a drawn depth plane after a copy over it");
}

void PartOfThePlaneWritten(const Memory& memory) {
    memory.Fill(4, Copied);
    memory.DrawPlane(0, Drawn);
    if (!memory.Copy(0, 4, Part, Part)) return;
    memory.Finish(0);
    memory.Holds(0, Copied, "a part of a drawn depth plane after a copy over it", Part, Part);
    memory.Holds(0, Drawn, "the drawn depth before that part", 0, Part);
    memory.Holds(0, Drawn, "the drawn depth behind that part", 2u * Part, Texels - 2u * Part);
}

void NeighbourStaysOnTheCpu(const Memory& memory) {
    memory.Fill(4, Copied);
    memory.DrawPlane(0, Drawn);
    const auto flushed = AgcDriver::Graphics::DepthPlaneStoreCounts().stores;
    Require(memory.Copy(2, 4), "a copy beside a drawn depth plane was refused");
    memory.Holds(2, Copied, "a copy beside a drawn depth plane, before the GPU has run");
    Require(AgcDriver::Graphics::DepthPlaneStoreCounts().stores == flushed, "a copy beside a drawn depth plane stored that plane");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto shaders = Compile(*device);
        const Memory memory(*device, shaders);
        int failures = 0;
        for (const auto test : {WholePlaneRead, PartOfThePlaneRead, WholePlaneWritten, PartOfThePlaneWritten, NeighbourStaysOnTheCpu}) {
            memory.Begin();
            try {
                test(memory);
            } catch (const std::exception& error) {
                ++failures;
                std::cerr << error.what() << '\n';
            }
            memory.Finish(0);
        }
        if (failures != 0) return 1;
        std::puts("depth plane copy tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
