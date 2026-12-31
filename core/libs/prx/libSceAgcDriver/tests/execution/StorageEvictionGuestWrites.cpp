#include "prx/libkernel/include/Api.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "Recompiler.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "../WatchedBlock.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::StorageTexture;
constexpr std::size_t SurfaceBytes = 0x20000;
constexpr std::size_t BlockBytes = 0x10000;
constexpr std::uint8_t GuestByte = 0xa5;
alignas(256) constexpr std::array<std::uint32_t, 11> WriteCode{
    0x7e000280u, 0x7e020280u, 0x7e0402ffu, 0x11111111u, 0xf0200108u, 0x00010200u,
    0x7e0202ffu, 0x00000064u, 0xf0200108u, 0x00010200u, 0xbf810000u,
};

struct Shape {
    std::uint32_t tileMode;
    std::uint32_t width;
    std::uint32_t height;
    std::size_t bytes;
};

constexpr Shape Linear{0, 256, 128, SurfaceBytes};
constexpr Shape RenderTarget64KiB{27, 128, 128, BlockBytes};

struct GuestRange {
    std::size_t begin;
    std::size_t end;
};

class GuestSurface {
public:
    explicit GuestSurface([[maybe_unused]] bool direct) {
#ifdef __linux__
        if (direct) {
            Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, SurfaceBytes, SurfaceBytes, 0, &physical) == 0, "eviction beside guest writes: cannot allocate direct memory");
            void* mapped = nullptr;
            if (sceKernelMapDirectMemory(&mapped, SurfaceBytes, 0x33, 0, physical, SurfaceBytes) != 0) {
                sceKernelReleaseDirectMemory(physical, SurfaceBytes);
                Require(false, "eviction beside guest writes: cannot map direct memory");
            }
            block = static_cast<std::uint8_t*>(mapped);
            return;
        }
#endif
        block = static_cast<std::uint8_t*>(AllocateWatched(SurfaceBytes, SurfaceBytes));
        GuestAllocations::Mutation mutation;
        mutation.Add(block, SurfaceBytes, true, true, true);
    }

    ~GuestSurface() {
#ifdef __linux__
        if (physical >= 0) {
            sceKernelMunmap(Address(), SurfaceBytes);
            sceKernelReleaseDirectMemory(physical, SurfaceBytes);
            return;
        }
#endif
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(block);
        }
        ReleaseWatched(block, SurfaceBytes);
    }

    GuestSurface(const GuestSurface&) = delete;
    GuestSurface& operator=(const GuestSurface&) = delete;
    std::uint8_t* Data() { return block; }
    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(block); }

private:
    std::uint8_t* block = nullptr;
#ifdef __linux__
    std::int64_t physical = -1;
#endif
};

struct CaseSurfaces {
    explicit CaseSurfaces(bool direct) : reference(direct), evicted(direct), created(direct) {}
    GuestSurface reference;
    GuestSurface evicted;
    GuestSurface created;
};

enum class Surfaces : std::uint8_t { Private, Direct, Unavailable };

Surfaces ChooseSurfaces(const AgcDriver::Graphics::Context& context) {
    AgcDriver::Graphics::PrepareImportWatch(context);
#ifndef _WIN32
    if (AgcDriver::Graphics::DmaBufImportSelected(context)) return Surfaces::Direct;
    const auto probe = AgcDriver::Graphics::ProbeImportWriteProtection(context);
    if (probe.failure != nullptr) {
        std::printf("skipped, the write protection probe of host imports failed at %s (%d) and the device selects no dma-buf imports\n", probe.failure, static_cast<int>(probe.result));
        return Surfaces::Unavailable;
    }
    if (probe.writtenAfterSubmit != 0 || probe.writtenAfterFill != 0) {
        std::puts("skipped, the device reports watched host memory written after a GPU read or write and selects no dma-buf imports");
        return Surfaces::Unavailable;
    }
#endif
    AgcDriver::Graphics::SetImportWatch(context, AgcDriver::Graphics::ImportWatch::Watch);
    return Surfaces::Private;
}

void Record(AgcDriver::VulkanDevice& device, GuestSurface& surface, const Shape& shape) {
    const auto address = surface.Address();
    std::vector<std::uint32_t> data(12, 0u);
    data[4] = static_cast<std::uint32_t>(address >> 8u);
    data[5] = static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (20u << 20u) | (((shape.width - 1u) & 3u) << 30u);
    data[6] = ((shape.width - 1u) >> 2u) | ((shape.height - 1u) << 14u);
    data[7] = 0xfacu | (shape.tileMode << 20u) | (9u << 28u);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(WriteCode.data()), std::as_bytes(std::span(WriteCode))}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{64u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(WriteCode.data()), WriteCode, 0, {}},
        {64u, 0, data, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto shader = ShaderRecompiler::Recompile(request);
    device.Dispatch(shader, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(WriteCode.data()));
}

std::vector<std::uint8_t> Bytes(GuestSurface& surface) {
    return {surface.Data(), surface.Data() + SurfaceBytes};
}

void Check(AgcDriver::VulkanDevice& device, CaseSurfaces& surfaces, const Shape& shape, GuestRange guest) {
    AgcDriver::Graphics::OverrideCacheBudgetForTest(std::uint64_t{1} << 30u);
    for (auto* surface : {&surfaces.reference, &surfaces.evicted, &surfaces.created}) std::memset(surface->Data(), 0, SurfaceBytes);
    Record(device, surfaces.reference, shape);
    device.WaitIdle();
    StorageTexture::FlushPending(surfaces.reference.Address(), shape.bytes, nullptr, "test");
    device.WaitIdle();
    auto expected = Bytes(surfaces.reference);
    Require(std::any_of(expected.begin(), expected.end(), [](std::uint8_t byte) { return byte != 0u; }), "eviction beside guest writes: the producer left the surface empty");
    std::fill(expected.begin() + static_cast<std::ptrdiff_t>(guest.begin), expected.begin() + static_cast<std::ptrdiff_t>(guest.end), GuestByte);
    Record(device, surfaces.evicted, shape);
    device.WaitIdle();
    Require(AgcDriver::GuestMemory::Watched(surfaces.evicted.Address(), shape.bytes), "eviction beside guest writes: the image's memory left the write watch");
    {
        const auto image = StorageTexture::FindPending(surfaces.evicted.Address(), shape.bytes);
        Require(image != nullptr, "eviction beside guest writes: the GPU producer left no pending image");
        AgcDriver::Graphics::OverrideCacheBudgetForTest(image->BudgetBytes());
    }
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Record(device, surfaces.created, shape);
        Require(StorageTexture::FindLive(surfaces.evicted.Address(), shape.bytes) == nullptr, "eviction beside guest writes: the second image did not evict the first");
        std::memset(surfaces.evicted.Data() + guest.begin, GuestByte, guest.end - guest.begin);
    }
    device.WaitIdle();
    const auto stored = Bytes(surfaces.evicted);
    std::size_t wrong = 0;
    for (std::size_t at = 0; at < SurfaceBytes; ++at) wrong += stored[at] != expected[at] ? 1u : 0u;
    Require(wrong == 0, "eviction beside guest writes: tile mode " + std::to_string(shape.tileMode) + ", guest writes to [" + std::to_string(guest.begin) + ", " + std::to_string(guest.end) + ") after the eviction: " + std::to_string(wrong) + " bytes differ from the image's results and those writes");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!AgcDriver::GuestMemory::WriteWatched()) {
            std::printf("skipped, guest writes are not watched: %s\n", GuestWriteWatch::GuestWriteWatchUnavailableReason_nid_postfix());
            return VulkanTestSkipped;
        }
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        const auto surfaces = ChooseSurfaces(context);
        if (surfaces == Surfaces::Unavailable) return VulkanTestSkipped;
        std::vector<std::unique_ptr<CaseSurfaces>> cases;
        for (const auto& shape : {Linear, RenderTarget64KiB}) {
            for (const auto& guest : {GuestRange{0, 0}, GuestRange{64, 128}, GuestRange{shape.bytes / 2, shape.bytes}, GuestRange{0, shape.bytes}}) Check(*device, *cases.emplace_back(std::make_unique<CaseSurfaces>(surfaces == Surfaces::Direct)), shape, guest);
        }
        AgcDriver::Graphics::OverrideCacheBudgetForTest(std::uint64_t{1} << 30u);
        StorageTexture::FlushAllPending("test");
        device->WaitIdle();
        std::printf("eviction beside guest writes tests passed over %s memory\n", surfaces == Surfaces::Direct ? "direct" : "private");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
