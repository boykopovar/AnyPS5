#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::StorageTexture;
constexpr std::uint32_t Width = 128;
constexpr std::uint32_t Height = 120;
constexpr std::size_t SurfaceBytes = 0x20000;
constexpr std::uint8_t GuestPattern = 0x5a;
alignas(256) constexpr std::array<std::uint32_t, 11> WriteCode{
    0xd7460004u, 0x0401060eu, 0xd7460005u, 0x0405060fu, 0x7e100d04u, 0x7e120d05u,
    0x7e140c0du, 0x7e1602f2u, 0xf0200f08u, 0x00000804u, 0xbf810000u,
};

std::atomic<std::uint64_t> hookCalls{0};
std::atomic<std::uint64_t> hookBegin{0};
std::atomic<std::uint64_t> hookEnd{0};
std::atomic<std::uint64_t> refreshesUnchanged{0};
std::atomic<int> storeHookPoint{-1};

void GuestWritesDuringRoundTrip(std::uint64_t, std::size_t) {
    hookCalls.fetch_add(1, std::memory_order_relaxed);
    const auto begin = hookBegin.load(std::memory_order_relaxed);
    const auto end = hookEnd.load(std::memory_order_relaxed);
    if (begin < end) std::memset(reinterpret_cast<void*>(static_cast<std::uintptr_t>(begin)), GuestPattern, static_cast<std::size_t>(end - begin));
}

void GuestWritesDuringStore(std::uint64_t address, std::size_t bytes, bool stored) {
    const auto begin = hookBegin.load(std::memory_order_relaxed);
    const auto end = hookEnd.load(std::memory_order_relaxed);
    auto point = stored ? 1 : 0;
    if (begin < address || begin >= address + bytes || !storeHookPoint.compare_exchange_strong(point, -1, std::memory_order_relaxed)) return;
    hookCalls.fetch_add(1, std::memory_order_relaxed);
    std::memset(reinterpret_cast<void*>(static_cast<std::uintptr_t>(begin)), GuestPattern, static_cast<std::size_t>(end - begin));
}

void CountUnchangedRefresh(std::uint64_t, std::size_t) {
    refreshesUnchanged.fetch_add(1, std::memory_order_relaxed);
}

class GuestSurface {
public:
    GuestSurface() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(SurfaceBytes, SurfaceBytes));
        GuestArena::GuestArenaCommit_nid_postfix(block, SurfaceBytes, PAGE_READWRITE, SurfaceBytes);
#else
        void* mapped = mmap(nullptr, SurfaceBytes * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "idle store guest writes: cannot allocate the guest surface");
        const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
        const auto aligned = (begin + SurfaceBytes - 1) & ~(std::uintptr_t{SurfaceBytes - 1});
        if (aligned != begin) munmap(mapped, aligned - begin);
        const auto tail = begin + SurfaceBytes * 2 - aligned - SurfaceBytes;
        if (tail != 0) munmap(reinterpret_cast<void*>(aligned + SurfaceBytes), tail);
        block = reinterpret_cast<std::uint8_t*>(aligned);
        if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, SurfaceBytes);
#endif
        GuestAllocations::Mutation mutation;
        mutation.Add(block, SurfaceBytes, true, true, true);
    }

    ~GuestSurface() {
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(block);
        }
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, SurfaceBytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, SurfaceBytes);
#else
        munmap(block, SurfaceBytes);
        if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, SurfaceBytes);
#endif
    }

    GuestSurface(const GuestSurface&) = delete;
    GuestSurface& operator=(const GuestSurface&) = delete;
    std::uint8_t* Data() { return block; }
    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(block); }

private:
    std::uint8_t* block = nullptr;
};

struct Shape {
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t swizzle;
};

constexpr Shape Tiled{Width, Height, 0x09u};
constexpr Shape Linear{96, 120, 0x01u};

void Produce(GuestSurface& surface, const Shape& shape = Tiled) {
    std::memset(surface.Data(), 0, SurfaceBytes);
    const auto address = surface.Address();
    const std::array<std::uint32_t, 14> data{
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (71u << 20u) | (((shape.width - 1u) & 3u) << 30u),
        ((shape.width - 1u) >> 2u) | ((shape.height - 1u) << 14u),
        0xfacu | (shape.swizzle << 20u) | (9u << 28u),
        0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 7u,
    };
    std::vector<std::uint32_t> words;
    const auto registers = [&](std::uint32_t first, std::span<const std::uint32_t> values) {
        words.push_back(0xc0007600u | (static_cast<std::uint32_t>(values.size()) << 16u));
        words.push_back(first);
        words.insert(words.end(), values.begin(), values.end());
    };
    const std::array<std::uint32_t, 3> group{8, 8, 1};
    registers(0x207, group);
    const auto code = reinterpret_cast<std::uintptr_t>(WriteCode.data());
    const std::array<std::uint32_t, 2> program{static_cast<std::uint32_t>(code >> 8u), static_cast<std::uint32_t>(code >> 40u)};
    registers(0x20c, program);
    const std::array<std::uint32_t, 1> resource{(static_cast<std::uint32_t>(data.size()) << 1u) | (7u << 7u) | (1u << 11u)};
    registers(0x213, resource);
    registers(0x240, data);
    words.insert(words.end(), {0xc0031500u, shape.width / 8u, shape.height / 8u, 1u, 0x41u});
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    AgcDriverSuspendPoint_nid_postfix();
    AgcDriverWaitIdle_nid_postfix();
    Require(StorageTexture::FindPending(surface.Address(), 1) != nullptr, "idle store guest writes: the GPU producer left no pending image");
}

std::uint64_t PendingBytes(GuestSurface& surface) {
    const auto pending = StorageTexture::FindPending(surface.Address(), 1);
    Require(pending != nullptr, "idle store guest writes: the GPU producer left no pending image");
    return pending->GuestBytes();
}

void IdleStore() {
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    StorageTexture::FlushAllPending("idle");
}

std::size_t CountNot(std::span<const std::byte> bytes, std::uint8_t value) {
    return static_cast<std::size_t>(std::count_if(bytes.begin(), bytes.end(), [value](std::byte byte) { return byte != std::byte{value}; }));
}

}

int main(int argc, char** argv) {
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        GuestSurface surface;

        Produce(surface);
        IdleStore();
        if (!AgcDriver::GuestMemory::Watched(surface.Address(), SurfaceBytes)) {
            std::puts("idle store guest write tests skipped: the guest surface is not write-watched");
            AgcDriverShutdown_nid_postfix();
            return VulkanTestSkipped;
        }
        if (argc > 1 && std::string(argv[1]) == "--direct-write-back") {
            Produce(surface);
            hookCalls.store(0, std::memory_order_relaxed);
            hookBegin.store(0, std::memory_order_relaxed);
            hookEnd.store(0, std::memory_order_relaxed);
            StorageTexture::SetStoreRoundTripHookForTest(&GuestWritesDuringRoundTrip);
            {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                const auto pending = StorageTexture::FindPending(surface.Address(), 1);
                Require(pending != nullptr, "idle store guest writes: the GPU producer left no pending image");
                pending->WriteBack();
            }
            StorageTexture::SetStoreRoundTripHookForTest(nullptr);
            std::printf("idle store guest writes: a direct write-back took %llu GPU round trips\n", static_cast<unsigned long long>(hookCalls.load(std::memory_order_relaxed)));
            Require(hookCalls.load(std::memory_order_relaxed) == 1, "idle store guest writes: a direct write-back did not store its image exactly once (its read of the guest bytes flushed the image itself)");
            Require(StorageTexture::FindPending(surface.Address(), 1) == nullptr, "idle store guest writes: the image stayed pending after a direct write-back");
            AgcDriverShutdown_nid_postfix();
            std::puts("direct write-back test passed");
            return 0;
        }
        std::vector<std::byte> produced(SurfaceBytes);
        AgcDriver::GuestMemory::Read(surface.Address(), produced);
        const auto producedBytes = CountNot(produced, 0);
        Require(producedBytes != 0, "idle store guest writes: the idle store without a guest write stored nothing");
        std::size_t firstProduced = 0;
        while (firstProduced < produced.size() && produced[firstProduced] == std::byte{}) ++firstProduced;
        std::size_t lastProduced = produced.size();
        while (lastProduced > firstProduced && produced[lastProduced - 1] == std::byte{}) --lastProduced;
        const auto unitBegin = surface.Address() + (firstProduced & ~std::size_t{0xffff});
        const auto unitEnd = std::min<std::uint64_t>(unitBegin + 0x10000, surface.Address() + lastProduced);

        Produce(surface);
        hookCalls.store(0, std::memory_order_relaxed);
        hookBegin.store(unitBegin, std::memory_order_relaxed);
        hookEnd.store(unitEnd, std::memory_order_relaxed);
        StorageTexture::SetStoreRoundTripHookForTest(&GuestWritesDuringRoundTrip);
        IdleStore();
        StorageTexture::SetStoreRoundTripHookForTest(nullptr);
        Require(hookCalls.load(std::memory_order_relaxed) != 0, "idle store guest writes: the idle store did not take the CPU write-back path");
        std::vector<std::byte> after(static_cast<std::size_t>(unitEnd - unitBegin));
        AgcDriver::GuestMemory::Read(unitBegin, after);
        const auto lost = CountNot(after, GuestPattern);
        std::printf("idle store guest writes: %zu of %zu bytes the guest wrote during the GPU round trip were overwritten (the store without a guest write changed %zu bytes)\n", lost, after.size(), producedBytes);
        Require(lost == 0, "idle store guest writes: the idle store overwrote bytes the guest wrote during its GPU round trip with the image's older results");
        Require(StorageTexture::FindPending(surface.Address(), 1) == nullptr, "idle store guest writes: the image stayed pending after the idle store");

        Produce(surface);
        hookCalls.store(0, std::memory_order_relaxed);
        hookBegin.store(unitBegin, std::memory_order_relaxed);
        hookEnd.store(unitBegin + 0x1000, std::memory_order_relaxed);
        StorageTexture::SetStorePreparedHookForTest(&GuestWritesDuringRoundTrip);
        IdleStore();
        StorageTexture::SetStorePreparedHookForTest(nullptr);
        Require(hookCalls.load(std::memory_order_relaxed) != 0, "idle store guest writes: the idle store did not reach its prepared store");
        std::vector<std::byte> decided(0x1000);
        AgcDriver::GuestMemory::Read(unitBegin, decided);
        const auto decidedLost = CountNot(decided, GuestPattern);
        std::printf("idle store guest writes: %zu of %zu bytes the guest wrote after the store was prepared were overwritten\n", decidedLost, decided.size());
        Require(decidedLost == 0, "idle store guest writes: the idle store overwrote bytes the guest wrote after it was prepared");

        Produce(surface);
        hookCalls.store(0, std::memory_order_relaxed);
        hookBegin.store(unitBegin, std::memory_order_relaxed);
        hookEnd.store(unitBegin + 0x1000, std::memory_order_relaxed);
        storeHookPoint.store(0, std::memory_order_relaxed);
        AgcDriver::GuestMemory::SetConditionalStoreHookForTest(&GuestWritesDuringStore);
        IdleStore();
        AgcDriver::GuestMemory::SetConditionalStoreHookForTest(nullptr);
        Require(hookCalls.load(std::memory_order_relaxed) == 1, "idle store guest writes: the idle store did not reach the unit's checked store");
        std::vector<std::byte> during(0x1000);
        AgcDriver::GuestMemory::Read(unitBegin, during);
        const auto duringLost = CountNot(during, GuestPattern);
        std::printf("idle store guest writes: %zu of %zu bytes the guest wrote between a unit's check and its store were overwritten\n", duringLost, during.size());
        Require(duringLost == 0, "idle store guest writes: the idle store overwrote bytes the guest wrote after the unit's check");

        Produce(surface);
        hookCalls.store(0, std::memory_order_relaxed);
        storeHookPoint.store(1, std::memory_order_relaxed);
        AgcDriver::GuestMemory::SetConditionalStoreHookForTest(&GuestWritesDuringStore);
        IdleStore();
        AgcDriver::GuestMemory::SetConditionalStoreHookForTest(nullptr);
        Require(hookCalls.load(std::memory_order_relaxed) == 1, "idle store guest writes: the idle store did not finish the unit's checked store");
        std::vector<std::byte> afterStore(0x1000);
        AgcDriver::GuestMemory::Read(unitBegin, afterStore);
        Require(CountNot(afterStore, GuestPattern) == 0, "idle store guest writes: a guest write right after the unit's store did not survive it");
        std::uint64_t unchangedAfterStore = 0;
        {
            std::shared_ptr<StorageTexture> stored;
            {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                stored = StorageTexture::FindLive(surface.Address(), SurfaceBytes);
            }
            Require(stored != nullptr, "idle store guest writes: the surface has no storage image after the idle store");
            refreshesUnchanged.store(0, std::memory_order_relaxed);
            StorageTexture::SetRefreshUnchangedHookForTest(&CountUnchangedRefresh);
            {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                stored->Refresh();
            }
            StorageTexture::SetRefreshUnchangedHookForTest(nullptr);
            unchangedAfterStore = refreshesUnchanged.load(std::memory_order_relaxed);
        }
        std::printf("idle store guest writes: a refresh after a guest write inside the unit's store found the image unchanged %llu times\n", static_cast<unsigned long long>(unchangedAfterStore));
        Require(unchangedAfterStore == 0, "idle store guest writes: the image counted a guest write made inside the unit's store as already in it");

        Produce(surface);
        hookCalls.store(0, std::memory_order_relaxed);
        hookBegin.store(unitBegin, std::memory_order_relaxed);
        hookEnd.store(unitBegin + 0x1000, std::memory_order_relaxed);
        StorageTexture::SetStoreSettleHookForTest(&GuestWritesDuringRoundTrip);
        IdleStore();
        StorageTexture::SetStoreSettleHookForTest(nullptr);
        Require(hookCalls.load(std::memory_order_relaxed) != 0, "idle store guest writes: the idle store did not reach its settle step");
        std::vector<std::byte> settled(0x1000);
        AgcDriver::GuestMemory::Read(unitBegin, settled);
        Require(CountNot(settled, GuestPattern) == 0, "idle store guest writes: a guest write after the store did not survive it");
        std::shared_ptr<StorageTexture> image;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            image = StorageTexture::FindLive(surface.Address(), SurfaceBytes);
        }
        Require(image != nullptr, "idle store guest writes: the surface has no storage image after the idle store");
        refreshesUnchanged.store(0, std::memory_order_relaxed);
        StorageTexture::SetRefreshUnchangedHookForTest(&CountUnchangedRefresh);
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            image->Refresh();
        }
        StorageTexture::SetRefreshUnchangedHookForTest(nullptr);
        image.reset();
        std::printf("idle store guest writes: a refresh after a guest write between the store and its settle step found the image unchanged %llu times\n", static_cast<unsigned long long>(refreshesUnchanged.load(std::memory_order_relaxed)));
        Require(refreshesUnchanged.load(std::memory_order_relaxed) == 0, "idle store guest writes: the image counted a guest write made after the store as already in it");

        Produce(surface, Linear);
        const auto linearBytes = PendingBytes(surface);
        IdleStore();
        std::vector<std::byte> linear(SurfaceBytes);
        AgcDriver::GuestMemory::Read(surface.Address(), linear);
        Require(CountNot(std::span<const std::byte>(linear).first(static_cast<std::size_t>(linearBytes)), 0) != 0, "idle store guest writes: the idle store of the linear image stored nothing");
        const auto imageEnd = surface.Address() + linearBytes;
        const auto besideEnd = (imageEnd + 0xfff) & ~std::uint64_t{0xfff};
        Require(besideEnd > imageEnd && besideEnd <= surface.Address() + SurfaceBytes, "idle store guest writes: the linear image does not end inside a page of the surface");
        Produce(surface, Linear);
        hookCalls.store(0, std::memory_order_relaxed);
        hookBegin.store(imageEnd, std::memory_order_relaxed);
        hookEnd.store(besideEnd, std::memory_order_relaxed);
        StorageTexture::SetStoreRoundTripHookForTest(&GuestWritesDuringRoundTrip);
        IdleStore();
        StorageTexture::SetStoreRoundTripHookForTest(nullptr);
        Require(hookCalls.load(std::memory_order_relaxed) != 0, "idle store guest writes: the idle store with a write after the image did not take the CPU write-back path");
        std::vector<std::byte> beside(SurfaceBytes);
        AgcDriver::GuestMemory::Read(surface.Address(), beside);
        const auto imageSize = static_cast<std::size_t>(linearBytes);
        std::size_t missing = 0;
        for (std::size_t index = 0; index < imageSize; ++index) missing += beside[index] != linear[index] ? 1u : 0u;
        const auto besideLost = CountNot(std::span<const std::byte>(beside).subspan(imageSize, static_cast<std::size_t>(besideEnd - imageEnd)), GuestPattern);
        std::printf("idle store guest writes: with a guest write to 0x%llx bytes after the 0x%llx-byte image, %zu image bytes differ from the store without it and %zu written bytes were lost\n", static_cast<unsigned long long>(besideEnd - imageEnd), static_cast<unsigned long long>(linearBytes), missing, besideLost);
        Require(missing == 0, "idle store guest writes: a guest write after the image kept the image's results out of guest memory");
        Require(besideLost == 0, "idle store guest writes: the idle store overwrote a guest write after the image");
        Require(StorageTexture::FindPending(surface.Address(), 1) == nullptr, "idle store guest writes: the image stayed pending after the idle store with a write after it");

        AgcDriverShutdown_nid_postfix();
        std::puts("idle store guest write tests passed");
        return 0;
    } catch (const std::exception& error) {
        StorageTexture::SetStorePreparedHookForTest(nullptr);
        StorageTexture::SetStoreRoundTripHookForTest(nullptr);
        StorageTexture::SetStoreSettleHookForTest(nullptr);
        StorageTexture::SetRefreshUnchangedHookForTest(nullptr);
        AgcDriver::GuestMemory::SetConditionalStoreHookForTest(nullptr);
        std::cerr << error.what() << "\n";
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
