#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Recipe.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "../WatchedBlock.hpp"
#include "DepthFastClearHarness.hpp"
#include "VulkanDeviceContext.hpp"
#include "VulkanTestDevice.hpp"
#ifdef __APPLE__
#include <malloc/malloc.h>
#elif !defined(_WIN32)
#include <malloc.h>
#endif
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::ShaderResources;
using DepthFastClearHarness::Require;

constexpr std::size_t Unit = 65536;
constexpr std::size_t Bytes = 3 * Unit;
constexpr std::size_t Repeats = 256;
constexpr std::uint32_t Threads = 32;
constexpr std::uint64_t StoreVariant = 0x7e580000u;
constexpr std::uint64_t VertexVariant = 0x7e580001u;
constexpr std::uint64_t PixelVariant = 0x7e580002u;
alignas(256) constexpr std::array<std::uint32_t, 8> StoreCode{0x7e0602f2u, 0x34080082u, 0xe0701000u, 0x80000304u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u};

std::size_t AllocatedBytes() {
#ifdef _WIN32
    const HANDLE heap = GetProcessHeap();
    std::size_t bytes = 0;
    Require(HeapLock(heap) != 0, "cannot lock the process heap");
    PROCESS_HEAP_ENTRY entry{};
    while (HeapWalk(heap, &entry) != 0) {
        if ((entry.wFlags & PROCESS_HEAP_ENTRY_BUSY) != 0) bytes += entry.cbData;
    }
    HeapUnlock(heap);
    return bytes;
#elif defined(__APPLE__)
    malloc_statistics_t statistics{};
    malloc_zone_statistics(nullptr, &statistics);
    return statistics.size_in_use;
#else
    return mallinfo2().uordblks;
#endif
}

ShaderRecompiler::RecompileResult CompileStore(AgcDriver::VulkanDevice& device, std::uint64_t address) {
    std::vector<std::uint32_t> userData(16, 0u);
    userData[0] = static_cast<std::uint32_t>(address);
    userData[1] = static_cast<std::uint32_t>((address >> 32u) & 0xffffu);
    userData[2] = Threads * 4u;
    userData[3] = 0x31016facu;
    const std::span<const std::uint32_t> code(StoreCode);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    auto result = ShaderRecompiler::Recompile(request);
    result.specializationId = StoreVariant;
    return result;
}

template <typename Record>
void CheckFreed(AgcDriver::VulkanDevice& device, const std::string& what, const Record& record) {
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    std::vector<std::weak_ptr<ShaderResources>> released;
    released.reserve(Repeats);
    for (std::size_t repeat = 0; repeat < Repeats; ++repeat) {
        released.push_back(record());
        device.WaitIdle();
        AgcDriver::Graphics::SharedResourceCache().Clear();
    }
    context.recorder->FlushDeferredReleases();
    const auto gone = [&] { return std::all_of(released.begin(), released.end(), [](const std::weak_ptr<ShaderResources>& resources) { return resources.expired(); }); };
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!gone() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(gone(), "the resources of " + what + " outlived their last use by 10 s");
    const auto held = AllocatedBytes();
    released.clear();
    const auto left = AllocatedBytes();
    const auto kept = held > left ? held - left : 0;
    Require(kept < Repeats * sizeof(ShaderResources) / 2, std::to_string(Repeats) + " expired references to the resources of " + what + " kept " + std::to_string(kept) + " bytes, " + std::to_string(kept / Repeats) + " each");
    std::printf("%s: %zu expired references kept %zu bytes\n", what.c_str(), Repeats, kept);
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (device == nullptr) return VulkanTestSkipped;
        Require(AgcDriver::GuestMemory::WriteWatched(), "the guest arena is not write-watched");
        auto* const block = static_cast<std::byte*>(AllocateWatched(Bytes, Unit));
        const auto address = reinterpret_cast<std::uintptr_t>(block);
        GuestAllocations::Mutation().Add(block, Bytes, true, true, true);
        {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            if (AgcDriver::Graphics::HostImportFor(AgcDriver::VulkanDeviceTestAccess::ContextOf(*device), address, Bytes) == nullptr) {
                std::puts("skipped, host imports are unavailable");
                return VulkanTestSkipped;
            }
        }
        const auto store = CompileStore(*device, address);
        const auto program = reinterpret_cast<std::uintptr_t>(StoreCode.data());
        const auto dispatch = [&](std::shared_ptr<AgcDriver::PreparedDispatch> prepared) {
            std::shared_ptr<const AgcDriver::Recipe> recipe;
            device->Dispatch(store, 1, 1, 1, {}, program, std::move(prepared), &recipe);
            Require(recipe != nullptr, "a dispatch that stores in place did not produce a recipe");
            return recipe->templateRef;
        };
        CheckFreed(*device, "a dispatch", [&] { return dispatch(nullptr); });
        CheckFreed(*device, "a prepared dispatch", [&] {
            auto prepared = device->PrepareDispatch(store, {}, Threads, program);
            Require(prepared != nullptr, "the dispatch was not prepared");
            return dispatch(std::move(prepared));
        });
        const auto& triangles = DepthFastClearHarness::Triangles();
        std::copy_n(reinterpret_cast<const std::byte*>(triangles.data()), std::as_bytes(std::span(triangles)).size(), block + Unit);
        auto shaders = DepthFastClearHarness::Compile(*device, block + Unit);
        shaders.vertex.specializationId = VertexVariant;
        shaders.pixel.specializationId = PixelVariant;
        auto state = DepthFastClearHarness::TargetState({}, {.depthTest = false});
        state.depth.reset();
        state.color = {address + 2 * Unit, {DepthFastClearHarness::Width, DepthFastClearHarness::Height}, VK_FORMAT_R8G8B8A8_UNORM, Unit, 0xe4u, AgcDriver::Graphics::ColorTileMode::RenderTarget, 4u};
        state.colors = {state.color};
        CheckFreed(*device, "a draw", [&] {
            std::shared_ptr<const AgcDriver::DrawRecipe> recipe;
            device->Draw(state, DepthFastClearHarness::DrawTriangles(), DepthFastClearHarness::Stages(*device, shaders), {}, &recipe);
            Require(recipe != nullptr, "a draw that reads its vertices in place did not produce a recipe");
            return recipe->templateRef;
        });
        std::puts("expired resource memory: 3 of 3 cases passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "expired resource memory: %s\n", error.what());
        return 1;
    }
}
