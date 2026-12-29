#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/ResultWarnings.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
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
using AgcDriver::Graphics::DescribeSurface;
using AgcDriver::Graphics::GuestTextureResource;
using AgcDriver::Graphics::TextureDimension;
using AgcDriver::Graphics::TextureTileMode;
constexpr std::uint32_t Width = 128;
constexpr std::uint32_t Height = 120;
constexpr std::size_t SurfaceBytes = 0x20000;
constexpr std::uint8_t GuestPattern = 0x5a;
constexpr std::uint32_t Format32Float = 22;
constexpr std::size_t UnitBytes = 0x10000;
alignas(256) constexpr std::array<std::uint32_t, 11> WriteCode{
    0xd7460004u, 0x0401060eu, 0xd7460005u, 0x0405060fu, 0x7e100d04u, 0x7e120d05u,
    0x7e140c0du, 0x7e1602f2u, 0xf0200f08u, 0x00000804u, 0xbf810000u,
};

std::atomic<std::uint64_t> hookCalls{0};
std::atomic<std::uint64_t> hookBegin{0};
std::atomic<std::uint64_t> hookEnd{0};
std::atomic<std::uint8_t> hookValue{0};
std::atomic<std::uint64_t> refreshesUnchanged{0};
std::atomic<int> storeHookPoint{-1};
std::atomic<std::uint64_t> outerBase{0};
std::atomic<std::uint64_t> innerBase{0};
std::atomic<std::uint64_t> outerStores{0};
std::atomic<std::uint64_t> innerStores{0};
std::atomic<bool> lateReadBlocked{false};
std::atomic<bool> lateReadDone{false};
thread_local bool lateReader = false;
std::uint64_t lateReadAddress = 0;
std::vector<std::byte> lateRead;
std::thread lateReadThread;

void GuestWritesDuringRoundTrip(std::uint64_t, std::size_t) {
    hookCalls.fetch_add(1, std::memory_order_relaxed);
    const auto begin = hookBegin.load(std::memory_order_relaxed);
    const auto end = hookEnd.load(std::memory_order_relaxed);
    if (begin < end) std::memset(reinterpret_cast<void*>(static_cast<std::uintptr_t>(begin)), GuestPattern, static_cast<std::size_t>(end - begin));
}

void GuestWritesAndCollects(std::uint64_t address, std::size_t bytes) {
    GuestWritesDuringRoundTrip(address, bytes);
    AgcDriver::GuestMemory::CollectWritesUncached(address, bytes);
}

void GuestWritesInverse(std::uint64_t, std::size_t) {
    const auto begin = hookBegin.load(std::memory_order_relaxed);
    std::memset(reinterpret_cast<void*>(static_cast<std::uintptr_t>(begin)), GuestPattern ^ 0xff, static_cast<std::size_t>(hookEnd.load(std::memory_order_relaxed) - begin));
}

void GuestWritesBesideImage(std::uint64_t address, std::size_t bytes) {
    hookCalls.fetch_add(1, std::memory_order_relaxed);
    const auto begin = static_cast<std::uintptr_t>(hookBegin.load(std::memory_order_relaxed));
    const auto end = static_cast<std::uintptr_t>(address + bytes);
    if (begin != 0) std::memset(reinterpret_cast<void*>(begin), hookValue.load(std::memory_order_relaxed), 0x1000);
    std::memset(reinterpret_cast<void*>(end), GuestPattern, (~end + 1u) & 0xfffu);
}

void NoteLateReadBlocked() {
    if (lateReader) lateReadBlocked.store(true, std::memory_order_release);
}

void GuestWritesBehindALateRead(std::uint64_t address, std::size_t bytes) {
    if (!lateReadThread.joinable()) {
        lateReadThread = std::thread([] {
            lateReader = true;
            AgcDriver::GuestMemory::Read(lateReadAddress, lateRead);
            lateReadDone.store(true, std::memory_order_release);
        });
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!lateReadBlocked.load(std::memory_order_acquire) && !lateReadDone.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    }
    GuestWritesDuringRoundTrip(address, bytes);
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

void CountStoresByImage(std::uint64_t address, std::size_t) {
    hookCalls.fetch_add(1, std::memory_order_relaxed);
    if (address == outerBase.load(std::memory_order_relaxed)) outerStores.fetch_add(1, std::memory_order_relaxed);
    else if (address == innerBase.load(std::memory_order_relaxed)) innerStores.fetch_add(1, std::memory_order_relaxed);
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

void Produce(GuestSurface& surface, const Shape& shape = Tiled, const std::function<void()>& beforeDispatch = {}) {
    std::memset(surface.Data(), 0, SurfaceBytes);
    if (beforeDispatch) beforeDispatch();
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

struct RefreshOutcome {
    bool reused = false;
    std::uint64_t unchanged = 0;
};

RefreshOutcome RefreshAfterGuestWrite(GuestSurface& surface) {
    std::shared_ptr<StorageTexture> image;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        image = StorageTexture::FindLive(surface.Address(), SurfaceBytes);
    }
    Require(image != nullptr, "idle store guest writes: the surface has no storage image after the idle store");
    RefreshOutcome outcome;
    refreshesUnchanged.store(0, std::memory_order_relaxed);
    StorageTexture::SetRefreshUnchangedHookForTest(&CountUnchangedRefresh);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        outcome.reused = image->Refresh();
    }
    StorageTexture::SetRefreshUnchangedHookForTest(nullptr);
    outcome.unchanged = refreshesUnchanged.load(std::memory_order_relaxed);
    return outcome;
}

void RequireRefreshUploads(GuestSurface& surface, const char* when, const char* failure) {
    const auto outcome = RefreshAfterGuestWrite(surface);
    std::printf("idle store guest writes: a refresh after a guest write %s reused the image: %s (unchanged path %llu times)\n", when, outcome.reused ? "yes" : "no", static_cast<unsigned long long>(outcome.unchanged));
    Require(!outcome.reused && outcome.unchanged == 0, failure);
}

std::size_t CountNot(std::span<const std::byte> bytes, std::uint8_t value) {
    return static_cast<std::size_t>(std::count_if(bytes.begin(), bytes.end(), [value](std::byte byte) { return byte != std::byte{value}; }));
}

void WriteTwiceAroundSnapshot(GuestSurface& surface, std::span<const std::byte> produced) {
    Produce(surface);
    const auto page = static_cast<std::size_t>(hookBegin.load(std::memory_order_relaxed) - surface.Address());
    const auto unit = page & ~(UnitBytes - 1u);
    StorageTexture::SetStorePreparedHookForTest(&GuestWritesDuringRoundTrip);
    StorageTexture::SetStoreRoundTripHookForTest(&GuestWritesInverse);
    IdleStore();
    StorageTexture::SetStorePreparedHookForTest(nullptr);
    StorageTexture::SetStoreRoundTripHookForTest(nullptr);
    std::vector<std::byte> stored(SurfaceBytes);
    AgcDriver::GuestMemory::Read(surface.Address(), stored);
    const auto lost = CountNot(std::span<const std::byte>(stored).subspan(page, 0x1000), GuestPattern ^ 0xff);
    std::size_t missing = 0;
    for (auto at = unit; at < unit + UnitBytes; ++at) missing += (at < page || at >= page + 0x1000) && stored[at] != produced[at] ? 1u : 0u;
    std::printf("idle store guest writes: %zu of 4096 bytes the guest wrote again, inverted, during the round trip were overwritten, %zu image bytes beside them are missing\n", lost, missing);
    Require(lost == 0, "idle store guest writes: the idle store overwrote bytes the guest wrote twice, before and after the snapshot");
    Require(missing == 0, "idle store guest writes: a page written before the snapshot kept the rest of its block out of the store");
}

void WriteIntoUnchangedUnit(GuestSurface& surface, std::span<const std::byte> produced) {
    struct Point {
        const char* name;
        int store;
    };
    const auto page = static_cast<std::size_t>(hookBegin.load(std::memory_order_relaxed) - surface.Address());
    for (const auto& [name, store] : {Point{"before a unit's check", -1}, Point{"after a unit's check", 0}, Point{"after a unit's store", 1}}) {
        Produce(surface);
        IdleStore();
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            const auto image = StorageTexture::FindLive(surface.Address(), SurfaceBytes);
            Require(image != nullptr, "idle store guest writes: the surface has no storage image after the idle store");
            image->MarkDirty();
        }
        hookCalls.store(0, std::memory_order_relaxed);
        storeHookPoint.store(store, std::memory_order_relaxed);
        if (store < 0) StorageTexture::SetStoreRoundTripHookForTest(&GuestWritesAndCollects);
        else AgcDriver::GuestMemory::SetConditionalStoreHookForTest(&GuestWritesDuringStore);
        IdleStore();
        StorageTexture::SetStoreRoundTripHookForTest(nullptr);
        AgcDriver::GuestMemory::SetConditionalStoreHookForTest(nullptr);
        Require(hookCalls.load(std::memory_order_relaxed) == 1, "idle store guest writes: the store of an unchanged image did not reach the guest write");
        std::vector<std::byte> stored(SurfaceBytes);
        AgcDriver::GuestMemory::Read(surface.Address(), stored);
        const auto lost = CountNot(std::span<const std::byte>(stored).subspan(page, 0x1000), GuestPattern);
        std::size_t changed = 0;
        for (std::size_t at = 0; at < SurfaceBytes; ++at) changed += (at < page || at >= page + 0x1000) && stored[at] != produced[at] ? 1u : 0u;
        std::printf("idle store guest writes: a guest write into an unchanged unit %s: %zu of 4096 bytes were overwritten, %zu other bytes changed\n", name, lost, changed);
        Require(lost == 0 && changed == 0, "idle store guest writes: the store of an unchanged image touched guest memory");
        RequireRefreshUploads(surface, name, "idle store guest writes: the image counted a guest write into a unit it did not change as already in it");
    }
}

void SetCpuWritable(GuestSurface& surface, std::size_t offset, std::size_t bytes, bool writable) {
    GuestAllocations::Mutation mutation;
    mutation.Protect(surface.Data() + offset, bytes, true, writable, true, true, [&] {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(surface.Data() + offset, bytes, writable ? PAGE_READWRITE : PAGE_READONLY, &previous) != 0, "idle store guest writes: cannot change the protection of the guest surface");
#else
        Require(GuestWriteWatch::GuestWriteWatchProtect_nid_postfix(surface.Data() + offset, bytes, writable ? PROT_READ | PROT_WRITE : PROT_READ) == 0, "idle store guest writes: cannot change the protection of the guest surface");
#endif
    });
}

struct ReadOnlySpan {
    const char* name;
    std::size_t offset;
    std::size_t bytes;
};

void StoreBesideReadOnlyMemory(GuestSurface& surface, std::span<const std::byte> produced, const ReadOnlySpan& readOnly) {
    const auto lost = [&](std::span<const std::byte> bytes, bool inside) {
        std::size_t count = 0;
        for (std::size_t at = 0; at < SurfaceBytes; ++at) count += (at >= readOnly.offset && at < readOnly.offset + readOnly.bytes) == inside && bytes[at] != produced[at] ? 1u : 0u;
        return count;
    };
    std::vector<std::byte> stored(SurfaceBytes);
    std::vector<std::byte> held(SurfaceBytes);
    Produce(surface, Tiled, [&] { SetCpuWritable(surface, readOnly.offset, readOnly.bytes, false); });
    IdleStore();
    AgcDriver::GuestMemory::Read(surface.Address(), stored);
    const auto reused = RefreshAfterGuestWrite(surface).reused;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto image = StorageTexture::FindLive(surface.Address(), SurfaceBytes);
        Require(image != nullptr, "idle store guest writes: the surface has no storage image after the idle store");
        image->SetWriteBackObserver([&](std::uint64_t address, std::span<const std::byte> bytes) {
            std::memcpy(held.data() + (address - surface.Address()), bytes.data(), bytes.size());
        });
        image->MarkDirty();
        StorageTexture::FlushAllPending("idle");
        const bool observed = image->AwaitWriteBackSnapshot();
        image->SetWriteBackObserver({});
        Require(observed, "idle store guest writes: the second store of the image was not observed");
    }
    SetCpuWritable(surface, readOnly.offset, readOnly.bytes, true);
    std::printf("idle store guest writes: %s read-only for the CPU: the store left %zu of its bytes and %zu other bytes out of guest memory, the next use reused the image: %s, the image lost %zu bytes there and %zu elsewhere\n", readOnly.name, lost(stored, true), lost(stored, false), reused ? "yes" : "no", lost(held, true), lost(held, false));
    Require(lost(stored, true) != 0 && lost(stored, false) == 0, "idle store guest writes: a store beside read-only memory did not store exactly the writable memory");
    Require(reused && lost(held, true) == 0 && lost(held, false) == 0, "idle store guest writes: the image lost its results over read-only memory");
}

struct WrittenPage {
    const char* name;
    std::size_t fromEdge;
    std::uint8_t value;
};

void WriteBesideImageBeforeSnapshot(GuestSurface& surface, const WrittenPage& written) {
    Produce(surface, Linear);
    const auto imageBytes = static_cast<std::size_t>(PendingBytes(surface));
    const auto edge = imageBytes & ~std::size_t{0xfff};
    const auto end = edge + 0x1000;
    const auto page = edge - written.fromEdge;
    Require(edge > UnitBytes + 0x1000 && imageBytes != edge && end <= SurfaceBytes, "idle store guest writes: the linear image does not end inside a page of its second unit");
    IdleStore();
    std::vector<std::byte> expected(SurfaceBytes);
    AgcDriver::GuestMemory::Read(surface.Address(), expected);
    Require(CountNot(std::span<const std::byte>(expected).subspan(edge, imageBytes - edge), 0) != 0 && CountNot(std::span<const std::byte>(expected).subspan(page, 0x1000), 0) != 0, "idle store guest writes: the linear image has no results in the written pages");
    std::fill(expected.begin() + static_cast<std::ptrdiff_t>(imageBytes), expected.begin() + static_cast<std::ptrdiff_t>(end), std::byte{GuestPattern});
    if (written.fromEdge != 0) std::fill_n(expected.begin() + static_cast<std::ptrdiff_t>(page), 0x1000, std::byte{written.value});

    Produce(surface, Linear);
    hookCalls.store(0, std::memory_order_relaxed);
    hookBegin.store(written.fromEdge != 0 ? surface.Address() + page : 0, std::memory_order_relaxed);
    hookValue.store(written.value, std::memory_order_relaxed);
    StorageTexture::SetStorePreparedHookForTest(&GuestWritesBesideImage);
    IdleStore();
    StorageTexture::SetStorePreparedHookForTest(nullptr);
    Require(hookCalls.load(std::memory_order_relaxed) != 0, "idle store guest writes: the idle store of the linear image did not reach its prepared store");
    std::vector<std::byte> stored(SurfaceBytes);
    AgcDriver::GuestMemory::Read(surface.Address(), stored);
    std::size_t lost = 0;
    std::size_t missing = 0;
    for (std::size_t at = 0; at < end; ++at) {
        const bool guest = at >= imageBytes || (written.fromEdge != 0 && at >= page && at < page + 0x1000);
        (guest ? lost : missing) += stored[at] != expected[at] ? 1u : 0u;
    }
    std::printf("idle store guest writes: a guest write beside the image%s before the snapshot: %zu guest bytes were overwritten, %zu image bytes are missing\n", written.name, lost, missing);
    Require(lost == 0, "idle store guest writes: the idle store overwrote bytes the guest wrote before the snapshot");
    Require(missing == 0, "idle store guest writes: a guest write beside the image kept results out of the store");
}

GuestTextureResource StorageSurface(std::uint64_t address, std::uint32_t height) {
    GuestTextureResource resource{};
    resource.baseAddress = address;
    resource.width = Width;
    resource.height = height;
    resource.mipCount = 1;
    resource.tileMode = TextureTileMode::kStandard64KB;
    resource.dimension = TextureDimension::k2D;
    resource.format = Format32Float;
    resource.dstSelX = 4;
    resource.dstSelY = 5;
    resource.dstSelZ = 6;
    resource.dstSelW = 7;
    return resource;
}

int TwoPendingWriteBack(GuestSurface& surface) {
    const auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    for (std::size_t at = 0; at < SurfaceBytes; ++at) surface.Data()[at] = static_cast<std::uint8_t>(at * 31u + 7u);
    AgcDriver::GuestMemory::CollectWrites(surface.Address(), SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    if (!AgcDriver::GuestMemory::Watched(surface.Address(), SurfaceBytes)) {
        std::puts("two pending write-back test skipped: the guest surface is not write-watched");
        return VulkanTestSkipped;
    }
    const auto outerResource = StorageSurface(surface.Address(), 2u * Width);
    const auto innerResource = StorageSurface(surface.Address() + UnitBytes, Width);
    const auto outerBytes = DescribeSurface(outerResource).guestBytes;
    const auto innerBytes = DescribeSurface(innerResource).guestBytes;
    Require(outerBytes == SurfaceBytes && innerBytes == UnitBytes, "two pending write-back: the outer image does not cover the surface or the inner image its second 64 KiB unit");
    const auto context = device->graphicsContext();
    {
        const auto outer = StorageTexture::Create(context, *context.detiler, outerResource, 0);
        const auto inner = StorageTexture::Create(context, *context.detiler, innerResource, 0);
        outer->MarkWholeWritten();
        inner->MarkWholeWritten();
        Require(StorageTexture::FindPending(outerResource.baseAddress, outerBytes) == outer, "two pending write-back: the outer image is not pending");
        Require(StorageTexture::FindPending(innerResource.baseAddress, innerBytes) == inner, "two pending write-back: the inner image is not pending beside the outer one");
        hookCalls.store(0, std::memory_order_relaxed);
        outerStores.store(0, std::memory_order_relaxed);
        innerStores.store(0, std::memory_order_relaxed);
        outerBase.store(outerResource.baseAddress, std::memory_order_relaxed);
        innerBase.store(innerResource.baseAddress, std::memory_order_relaxed);
        StorageTexture::SetStoreRoundTripHookForTest(&CountStoresByImage);
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            outer->WriteBack();
        }
        StorageTexture::SetStoreRoundTripHookForTest(nullptr);
        device->WaitIdle();
        std::printf("two pending write-back: the outer image was stored %llu times and the inner image %llu times in %llu GPU round trips\n", static_cast<unsigned long long>(outerStores.load(std::memory_order_relaxed)), static_cast<unsigned long long>(innerStores.load(std::memory_order_relaxed)), static_cast<unsigned long long>(hookCalls.load(std::memory_order_relaxed)));
        Require(innerStores.load(std::memory_order_relaxed) == 1, "two pending write-back: the outer image's read of its guest bytes did not store the pending inner image exactly once");
        Require(outerStores.load(std::memory_order_relaxed) == 1, "two pending write-back: a direct write-back stored its image again from inside the store of the overlapping image its own read flushed");
        Require(hookCalls.load(std::memory_order_relaxed) == 2, "two pending write-back: the direct write-back stored an image other than the two over the surface");
        Require(StorageTexture::FindPending(outerResource.baseAddress, outerBytes) == nullptr, "two pending write-back: the outer image stayed pending after its direct write-back");
        Require(StorageTexture::FindPending(innerResource.baseAddress, innerBytes) == nullptr, "two pending write-back: the inner image stayed pending after the outer image's direct write-back");
        inner->MarkWholeWritten();
        outer->MarkWholeWritten();
        outerStores.store(0, std::memory_order_relaxed);
        innerStores.store(0, std::memory_order_relaxed);
        StorageTexture::SetStoreRoundTripHookForTest(&CountStoresByImage);
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            inner->WriteBack();
        }
        StorageTexture::SetStoreRoundTripHookForTest(nullptr);
        std::printf("two pending write-back: under a newer image the inner image was stored %llu times and the newer one %llu times\n", static_cast<unsigned long long>(innerStores.load(std::memory_order_relaxed)), static_cast<unsigned long long>(outerStores.load(std::memory_order_relaxed)));
        Require(innerStores.load(std::memory_order_relaxed) == 0 && outerStores.load(std::memory_order_relaxed) == 1, "two pending write-back: an image wholly under a newer pending one took a GPU round trip of its own, or the newer one was not stored once");
    }
    device->WaitIdle();
    std::puts("two pending write-back test passed");
    return 0;
}

unsigned long long DroppedResults() {
    return AgcDriver::ResultWarningCount(AgcDriver::ResultWarning::ImageResultsDropped);
}

struct GuestWrite {
    std::size_t begin = 0;
    std::size_t end = 0;
};

struct WrittenStore {
    const char* name;
    GuestWrite beforeDecision;
    GuestWrite beforeSnapshot;
    GuestWrite behindSnapshot;
    GuestWrite duringRoundTrip;
    GuestWrite duringStore;
    GuestWrite behindStore;
    bool unmapped;
    unsigned long long expected;
};

const WrittenStore* writtenStore = nullptr;

void ApplyGuestWrite(std::uint64_t address, const GuestWrite& write) {
    if (write.begin == write.end) return;
    if (writtenStore->unmapped) StorageTexture::NoteUnmapped(address, SurfaceBytes);
    std::memset(reinterpret_cast<void*>(static_cast<std::uintptr_t>(address + write.begin)), GuestPattern, write.end - write.begin);
}

void CountDroppedResults(GuestSurface& surface, const WrittenStore& store) {
    Produce(surface);
    writtenStore = &store;
    const auto before = DroppedResults();
    ApplyGuestWrite(surface.Address(), store.beforeDecision);
    StorageTexture::SetStorePreparedHookForTest([](std::uint64_t address, std::size_t) { ApplyGuestWrite(address, writtenStore->beforeSnapshot); });
    StorageTexture::SetStoreSnapshotHookForTest([](std::uint64_t address, std::size_t) { ApplyGuestWrite(address, writtenStore->behindSnapshot); });
    StorageTexture::SetStoreRoundTripHookForTest([](std::uint64_t address, std::size_t) { ApplyGuestWrite(address, writtenStore->duringRoundTrip); });
    StorageTexture::SetStoreSettleHookForTest([](std::uint64_t address, std::size_t) { ApplyGuestWrite(address, writtenStore->behindStore); });
    AgcDriver::GuestMemory::SetConditionalStoreHookForTest([](std::uint64_t address, std::size_t, bool stored) {
        if (!stored && address % SurfaceBytes == 0) ApplyGuestWrite(address, writtenStore->duringStore);
    });
    IdleStore();
    StorageTexture::SetStorePreparedHookForTest(nullptr);
    StorageTexture::SetStoreSnapshotHookForTest(nullptr);
    StorageTexture::SetStoreRoundTripHookForTest(nullptr);
    StorageTexture::SetStoreSettleHookForTest(nullptr);
    AgcDriver::GuestMemory::SetConditionalStoreHookForTest(nullptr);
    Require(StorageTexture::FindPending(surface.Address(), 1) == nullptr, "dropped results: the image stayed pending after its store");
    const auto noted = DroppedResults() - before;
    for (const auto& write : {store.beforeDecision, store.beforeSnapshot, store.behindSnapshot, store.duringRoundTrip, store.duringStore, store.behindStore}) {
        Require(CountNot(std::as_bytes(std::span(surface.Data() + write.begin, write.end - write.begin)), GuestPattern) == 0, std::string("dropped results, ") + store.name + ": the store overwrote the guest write");
    }
    static_cast<void>(RefreshAfterGuestWrite(surface));
    const auto notedLater = DroppedResults() - before;
    std::printf("dropped results, %s: counted %llu times, %llu times after the next use\n", store.name, noted, notedLater);
    Require(noted == store.expected, std::string("dropped results, ") + store.name + ": counted " + std::to_string(noted) + " times instead of " + std::to_string(store.expected));
    Require(notedLater == noted, std::string("dropped results, ") + store.name + ": the next use of the image counted them again");
}

int DroppedResultsCounted(GuestSurface& surface) {
    constexpr GuestWrite Page{0x2000, 0x3000};
    constexpr GuestWrite Block{0, UnitBytes};
    constexpr GuestWrite SecondPage{UnitBytes + 0x2000, UnitBytes + 0x3000};
    constexpr WrittenStore stores[]{
        {"no guest write", {}, {}, {}, {}, {}, {}, false, 0},
        {"a page written before the decision", Page, {}, {}, {}, {}, {}, false, 1},
        {"a page written before the snapshot", {}, Page, {}, {}, {}, {}, false, 1},
        {"a page written behind the snapshot", {}, {}, Page, {}, {}, {}, false, 1},
        {"a page written during the round trip", {}, {}, {}, Page, {}, {}, false, 1},
        {"a whole block written during the round trip", {}, {}, {}, Block, {}, {}, false, 0},
        {"a page written during the store", {}, {}, {}, {}, Page, {}, false, 0},
        {"a page written behind the store", {}, {}, {}, {}, {}, Page, false, 0},
        {"pages written before the decision and during the round trip", Page, {}, {}, SecondPage, {}, {}, false, 1},
        {"pages written before the snapshot and during the round trip", {}, Page, {}, SecondPage, {}, {}, false, 1},
        {"an unmapped page written before the snapshot", {}, Page, {}, {}, {}, {}, true, 0},
        {"an unmapped page written during the round trip", {}, {}, {}, Page, {}, {}, true, 0},
    };
    for (const auto& store : stores) CountDroppedResults(surface, store);
    std::puts("dropped results test passed");
    return 0;
}

std::vector<std::byte> Texels(std::size_t bytes, std::uint32_t seed) {
    std::vector<std::byte> texels(bytes);
    for (std::size_t at = 0; at + 4 <= bytes; at += 4) {
        const auto word = 0x3f000000u | ((static_cast<std::uint32_t>(at / 4) * 37u + seed * 0x10001u) & 0x7fffffu);
        std::memcpy(texels.data() + at, &word, 4);
    }
    return texels;
}

void FillGuest(GuestSurface& surface, std::uint64_t offset, std::span<const std::byte> bytes) {
    std::memcpy(surface.Data() + offset, bytes.data(), bytes.size());
    AgcDriver::GuestMemory::CollectWritesUncached(surface.Address(), SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
}

struct PendingPair {
    const char* name;
    std::uint64_t innerOffset;
    std::uint32_t innerExtent;
    TextureTileMode innerMode;
    bool innerNewer;
    bool outerSaved;
    bool evicted;
    bool guestWrites;
};

void StoreOverlappingPair(GuestSurface& surface, AgcDriver::VulkanDevice& device, const PendingPair& pair, bool together) {
    const auto context = device.graphicsContext();
    const auto outerResource = StorageSurface(surface.Address(), 2u * Width);
    auto innerResource = StorageSurface(surface.Address() + pair.innerOffset, pair.innerExtent);
    innerResource.width = pair.innerExtent;
    innerResource.tileMode = pair.innerMode;
    const auto innerBytes = static_cast<std::size_t>(DescribeSurface(innerResource).guestBytes);
    Require(DescribeSurface(outerResource).guestBytes == SurfaceBytes && innerBytes == std::size_t{pair.innerExtent} * pair.innerExtent * 4u && pair.innerOffset >= UnitBytes && pair.innerOffset + innerBytes <= SurfaceBytes, "overlapping pending images: the inner image does not lie in the outer image's second 64 KiB unit");
    const auto outerTexels = Texels(SurfaceBytes, 1);
    const auto innerTexels = Texels(innerBytes, 2);
    FillGuest(surface, 0, outerTexels);
    const auto outer = StorageTexture::Create(context, *context.detiler, outerResource, 0);
    device.WaitIdle();
    FillGuest(surface, pair.innerOffset, innerTexels);
    const auto inner = StorageTexture::Create(context, *context.detiler, innerResource, 0);
    device.WaitIdle();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    if (pair.outerSaved) {
        outer->MarkWholeWritten();
        outer->WriteBack();
    } else {
        FillGuest(surface, 0, Texels(SurfaceBytes, 3));
    }
    const auto writeOuter = [&] {
        if (pair.outerSaved) outer->MarkDirty();
        else outer->MarkWholeWritten();
    };
    if (pair.innerNewer) writeOuter();
    inner->MarkWholeWritten();
    if (!pair.innerNewer) writeOuter();
    Require(StorageTexture::FindPending(outerResource.baseAddress, SurfaceBytes) == outer && StorageTexture::FindPending(innerResource.baseAddress, innerBytes) == inner, "overlapping pending images: the two images are not pending side by side");
    const auto guestOffset = pair.innerOffset + 0x2000;
    if (pair.guestWrites) {
        hookCalls.store(0, std::memory_order_relaxed);
        hookBegin.store(surface.Address() + guestOffset, std::memory_order_relaxed);
        hookEnd.store(surface.Address() + guestOffset + 0x1000, std::memory_order_relaxed);
        storeHookPoint.store(1, std::memory_order_relaxed);
        AgcDriver::GuestMemory::SetConditionalStoreHookForTest(&GuestWritesDuringStore);
    }
    const auto dropped = DroppedResults();
    if (together) StorageTexture::FlushPending(surface.Address(), SurfaceBytes);
    else if (pair.evicted) outer->Evict("cache eviction");
    else outer->WriteBack();
    AgcDriver::GuestMemory::SetConditionalStoreHookForTest(nullptr);
    auto expected = outerTexels;
    if (pair.innerNewer) std::ranges::copy(innerTexels, expected.begin() + static_cast<std::ptrdiff_t>(pair.innerOffset));
    if (pair.guestWrites) {
        Require(hookCalls.load(std::memory_order_relaxed) == 1, "overlapping pending images: the guest did not write during the store of the inner image");
        std::fill_n(expected.begin() + static_cast<std::ptrdiff_t>(guestOffset), 0x1000, std::byte{GuestPattern});
    }
    std::vector<std::byte> stored(SurfaceBytes);
    AgcDriver::GuestMemory::Read(surface.Address(), stored);
    std::array<std::size_t, 2> wrong{};
    for (std::size_t at = 0; at < SurfaceBytes; ++at) wrong[at >= pair.innerOffset && at < pair.innerOffset + innerBytes ? 1 : 0] += stored[at] != expected[at] ? 1u : 0u;
    std::printf("overlapping pending images, %s, %s: %zu of %zu shared bytes and %zu other bytes do not hold the newest results\n", pair.name, together ? "one flush of both" : "one of the two stored", wrong[1], innerBytes, wrong[0]);
    Require(StorageTexture::FindPending(surface.Address(), SurfaceBytes) == nullptr, "overlapping pending images: a read left an image pending");
    Require(wrong[1] == 0, "overlapping pending images: the store of one image left the older results of the other in guest memory");
    Require(wrong[0] == 0, "overlapping pending images: the store of one image lost its results beside the other");
    Require(DroppedResults() - dropped == (pair.guestWrites && !together ? 1u : 0u), "overlapping pending images: " + std::to_string(DroppedResults() - dropped) + " stores counted dropped results");
}

void StoreMixedUnits(GuestSurface& surface, AgcDriver::VulkanDevice& device, bool together) {
    const auto context = device.graphicsContext();
    const auto resource = StorageSurface(surface.Address(), 2u * Width);
    const auto create = [&](std::span<const std::byte> texels) {
        FillGuest(surface, 0, texels);
        auto texture = StorageTexture::Create(context, *context.detiler, resource, 0);
        device.WaitIdle();
        return texture;
    };
    const auto firstTexels = Texels(SurfaceBytes, 10);
    const auto secondTexels = Texels(SurfaceBytes, 11);
    const auto first = create(firstTexels);
    const auto second = create(secondTexels);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    FillGuest(surface, 0, Texels(SurfaceBytes, 3));
    first->MarkUnitsWritten({true, false});
    second->MarkWholeWritten();
    first->MarkUnitsWritten({false, true});
    if (together) StorageTexture::FlushPending(surface.Address(), SurfaceBytes);
    else first->WriteBack();
    std::vector<std::byte> stored(SurfaceBytes);
    AgcDriver::GuestMemory::Read(surface.Address(), stored);
    const bool older = std::ranges::equal(std::span<const std::byte>(stored).first(UnitBytes), std::span<const std::byte>(secondTexels).first(UnitBytes));
    const bool newer = std::ranges::equal(std::span<const std::byte>(stored).subspan(UnitBytes), std::span<const std::byte>(firstTexels).subspan(UnitBytes));
    std::printf("overlapping pending images, each newer in one unit, %s: the units hold the newest results: %s, %s\n", together ? "one flush of both" : "one of the two stored", older ? "yes" : "no", newer ? "yes" : "no");
    Require(older && newer, "overlapping pending images: two images that are each newer in one unit left older results in guest memory");
}

struct QueuedRead {
    const char* name;
    bool readerStores;
    bool laterUnit;
};

void StoreBeforeQueuedRead(GuestSurface& surface, AgcDriver::VulkanDevice& device, const QueuedRead& queued) {
    using AgcDriver::DriverDetail::DrawPipeline;
    const auto context = device.graphicsContext();
    const auto olderTexels = Texels(SurfaceBytes, 13);
    FillGuest(surface, 0, olderTexels);
    const auto older = StorageTexture::Create(context, *context.detiler, StorageSurface(surface.Address(), 2u * Width), 0);
    device.WaitIdle();
    const auto address = surface.Address() + UnitBytes;
    FillGuest(surface, UnitBytes, Texels(UnitBytes, 14));
    const auto newer = StorageTexture::Create(context, *context.detiler, StorageSurface(address, Width), 0);
    device.WaitIdle();
    FillGuest(surface, 0, Texels(SurfaceBytes, 3));
    std::atomic<bool> open{false};
    std::vector<std::byte> read(UnitBytes);
    auto& queue = DrawPipeline::Queue0();
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        older->MarkWholeWritten();
    }
    queue.Enqueue([&] {
        while (!open.load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (queued.readerStores) StorageTexture::FlushPending(address, UnitBytes);
        AgcDriver::GuestMemory::ReadCommittedUnsynced(address, read);
    }, {}, 0, {}, {{address, address + UnitBytes}});
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        newer->MarkWholeWritten();
        if (queued.laterUnit) older->MarkUnitsWritten({true, false});
        if (!queued.readerStores) older->WriteBack();
    }
    open.store(true, std::memory_order_release);
    while (DrawPipeline::QueuedItems() != 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    std::size_t wrong = 0;
    for (std::size_t at = 0; at < UnitBytes; ++at) wrong += read[at] != olderTexels[UnitBytes + at] ? 1u : 0u;
    const bool held = newer->PendingOverlapsRange(address, UnitBytes);
    StorageTexture::FlushPending(surface.Address(), SurfaceBytes);
    std::printf("overlapping pending images, a queued read between two images, %s: %zu of %zu bytes it reads are not the older image's\n", queued.name, wrong, UnitBytes);
    Require(held, "overlapping pending images: the newer image was stored before the queued read in front of it");
    Require(wrong == 0, "overlapping pending images: a newer image behind a queued read kept the older results from that read");
}

void StoreBesideNeighbor(GuestSurface& surface, AgcDriver::VulkanDevice& device) {
    const auto context = device.graphicsContext();
    constexpr std::size_t imageBytes = 0x8000;
    constexpr std::size_t tileBytes = 0x1000;
    const auto create = [&](std::uint64_t offset, std::uint32_t width, std::uint32_t height, std::span<const std::byte> texels) {
        auto resource = StorageSurface(surface.Address() + offset, height);
        resource.width = width;
        resource.tileMode = TextureTileMode::kStandard4KB;
        Require(DescribeSurface(resource).guestBytes == texels.size(), "overlapping pending images: an image beside another has an unexpected size");
        FillGuest(surface, offset, texels);
        auto texture = StorageTexture::Create(context, *context.detiler, resource, 0);
        device.WaitIdle();
        return texture;
    };
    const auto storedTexels = Texels(imageBytes, 4);
    const auto sharedTexels = Texels(2u * tileBytes, 5);
    const auto neighborTexels = Texels(tileBytes, 6);
    const auto image = create(0, 128, 64, storedTexels);
    const auto shared = create(imageBytes - tileBytes, 32, 64, sharedTexels);
    const auto neighbor = create(imageBytes, 32, 32, neighborTexels);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    FillGuest(surface, 0, Texels(SurfaceBytes, 3));
    neighbor->MarkWholeWritten();
    shared->MarkWholeWritten();
    image->MarkWholeWritten();
    image->Evict("cache eviction");
    neighbor->Evict("cache eviction");
    std::vector<std::byte> stored(imageBytes + tileBytes);
    AgcDriver::GuestMemory::Read(surface.Address(), stored);
    const bool imageStored = std::ranges::equal(std::span<const std::byte>(stored).first(imageBytes), storedTexels);
    const bool sharedStored = std::ranges::equal(std::span<const std::byte>(stored).subspan(imageBytes), std::span<const std::byte>(sharedTexels).subspan(tileBytes));
    std::printf("overlapping pending images, an older image that also covers a neighbor: the image is stored: %s, the neighbor's older results stay out: %s\n", imageStored ? "yes" : "no", sharedStored ? "yes" : "no");
    Require(imageStored, "overlapping pending images: the store beside a neighbor lost results");
    Require(sharedStored, "overlapping pending images: the store of an older neighbor replaced newer results");
}

void StoreBesideGuestWrite(GuestSurface& surface, const AgcDriver::Graphics::Context& context, bool overlapped, bool beforeSnapshot, std::size_t tail) {
    const auto setHook = beforeSnapshot ? &StorageTexture::SetStorePreparedHookForTest : &StorageTexture::SetStoreSnapshotHookForTest;
    const auto* when = beforeSnapshot ? "before" : "behind";
    auto resource = StorageSurface(surface.Address(), 60);
    resource.tileMode = TextureTileMode::kLinear;
    const auto imageBytes = static_cast<std::size_t>(DescribeSurface(resource).guestBytes);
    const auto pageEnd = (imageBytes + 0xfff) & ~std::size_t{0xfff};
    Require(imageBytes < pageEnd && pageEnd <= SurfaceBytes, "overlapping pending images: the image beside a guest write does not end inside a page");
    const auto texels = Texels(imageBytes, 9);
    FillGuest(surface, 0, texels);
    const auto image = StorageTexture::Create(context, *context.detiler, resource, 0);
    auto olderResource = StorageSurface(surface.Address(), 32);
    olderResource.width = 32;
    olderResource.tileMode = TextureTileMode::kStandard4KB;
    const auto older = StorageTexture::Create(context, *context.detiler, olderResource, 0);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    FillGuest(surface, 0, Texels(SurfaceBytes, 3));
    if (overlapped) older->MarkWholeWritten();
    image->MarkWholeWritten();
    const auto written = imageBytes - tail;
    const auto kept = tail != 0 ? written & ~std::size_t{0xfff} : imageBytes;
    hookBegin.store(surface.Address() + written, std::memory_order_relaxed);
    hookEnd.store(surface.Address() + pageEnd, std::memory_order_relaxed);
    hookCalls.store(0, std::memory_order_relaxed);
    setHook(&GuestWritesDuringRoundTrip);
    image->WriteBack();
    setHook(nullptr);
    Require(hookCalls.load(std::memory_order_relaxed) != 0, "overlapping pending images: the store beside a guest write did not reach its snapshot");
    std::vector<std::byte> stored(pageEnd);
    AgcDriver::GuestMemory::Read(surface.Address(), stored);
    std::size_t missing = 0;
    for (std::size_t at = 0; at < kept; ++at) missing += stored[at] != texels[at] ? 1u : 0u;
    const auto lost = CountNot(std::span<const std::byte>(stored).subspan(written), GuestPattern);
    std::printf("overlapping pending images, a guest write to 0x%zx bytes from 0x%zx of a 0x%zx-byte image%s %s its snapshot: %zu image bytes are missing and %zu written bytes were lost\n", pageEnd - written, written, imageBytes, overlapped ? " over an older one" : "", when, missing, lost);
    Require(missing == 0, "overlapping pending images: a guest write beside the image during its store kept the image's results out of guest memory");
    Require(lost == 0, "overlapping pending images: the store overwrote a guest write beside the image");
}

void RewatchForStore(std::uint64_t address, std::size_t bytes) {
    if (hookCalls.fetch_add(1, std::memory_order_relaxed) != 0) return;
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> span{{{address, address + bytes}}};
    AgcDriver::GuestMemory::RewatchSettled(span);
}

void StoreAcrossRewatch(GuestSurface& surface, const AgcDriver::Graphics::Context& context) {
    const auto texels = Texels(SurfaceBytes, 12);
    FillGuest(surface, 0, texels);
    const auto image = StorageTexture::Create(context, *context.detiler, StorageSurface(surface.Address(), 2u * Width), 0);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    FillGuest(surface, 0, Texels(SurfaceBytes, 3));
    AgcDriver::GuestMemory::UnwatchImportBookkeeping(surface.Address(), SurfaceBytes);
    image->MarkWholeWritten();
    Require(!AgcDriver::GuestMemory::Watched(surface.Address(), SurfaceBytes), "overlapping pending images: the surface is write-watched before its store");
    hookCalls.store(0, std::memory_order_relaxed);
    StorageTexture::SetStorePreparedHookForTest(&RewatchForStore);
    image->WriteBack();
    StorageTexture::SetStorePreparedHookForTest(nullptr);
    Require(hookCalls.load(std::memory_order_relaxed) != 0, "overlapping pending images: the store across a rewatch did not reach its hook");
    Require(AgcDriver::GuestMemory::Watched(surface.Address(), SurfaceBytes), "overlapping pending images: the write watch did not come back during the store");
    std::vector<std::byte> stored(SurfaceBytes);
    AgcDriver::GuestMemory::Read(surface.Address(), stored);
    std::size_t missing = 0;
    for (std::size_t at = 0; at < SurfaceBytes; ++at) missing += stored[at] != texels[at] ? 1u : 0u;
    std::printf("overlapping pending images, the write watch comes back behind the keep decision: %zu of %zu image bytes are missing\n", missing, SurfaceBytes);
    Require(missing == 0, "overlapping pending images: a write watch that came back during the store counted as a guest write");
}

void StoreDrawnRectangle(GuestSurface& surface, const AgcDriver::Graphics::Context& context) {
    constexpr std::uint64_t olderOffset = 0x1000;
    constexpr std::uint64_t drawnEnd = 0x1800;
    auto drawnResource = StorageSurface(surface.Address(), Height);
    drawnResource.tileMode = TextureTileMode::kLinear;
    auto olderResource = StorageSurface(surface.Address() + olderOffset, 32);
    olderResource.width = 32;
    olderResource.tileMode = TextureTileMode::kStandard4KB;
    const auto olderTexels = Texels(static_cast<std::size_t>(DescribeSurface(olderResource).guestBytes), 7);
    FillGuest(surface, olderOffset, olderTexels);
    const auto older = StorageTexture::Create(context, *context.detiler, olderResource, 0);
    const auto drawnTexels = Texels(SurfaceBytes, 8);
    FillGuest(surface, 0, drawnTexels);
    const auto drawn = StorageTexture::Create(context, *context.detiler, drawnResource, 0);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    older->MarkWholeWritten();
    Require(drawn->MarkDrawn(0, 1, {{0, 0}, {Width, static_cast<std::uint32_t>(drawnEnd / (Width * 4u))}}), "overlapping pending images: the drawn image does not track its rectangle");
    drawn->WriteBack();
    std::vector<std::byte> stored(olderOffset + olderTexels.size());
    AgcDriver::GuestMemory::Read(surface.Address(), stored);
    Require(std::ranges::equal(std::span<const std::byte>(stored).first(drawnEnd), std::span<const std::byte>(drawnTexels).first(drawnEnd)), "overlapping pending images: older results replaced a drawn rectangle");
    Require(std::ranges::equal(std::span<const std::byte>(stored).subspan(drawnEnd), std::span<const std::byte>(olderTexels).subspan(drawnEnd - olderOffset)), "overlapping pending images: the store of a drawn rectangle replaced older results outside it");
    refreshesUnchanged.store(0, std::memory_order_relaxed);
    StorageTexture::SetRefreshUnchangedHookForTest(&CountUnchangedRefresh);
    const bool reused = drawn->Refresh();
    StorageTexture::SetRefreshUnchangedHookForTest(nullptr);
    std::printf("overlapping pending images, a drawn rectangle beside an older image: the next refresh reused the drawn image: %s\n", reused ? "yes" : "no");
    Require(!reused && refreshesUnchanged.load(std::memory_order_relaxed) == 0, "overlapping pending images: the drawn image counted the older results outside its rectangle as already in it");
}

int OverlappingPendingOrder(GuestSurface& surface, bool imported) {
    const auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    std::memset(surface.Data(), 0, SurfaceBytes);
    AgcDriver::GuestMemory::CollectWrites(surface.Address(), SurfaceBytes);
    if (!AgcDriver::GuestMemory::Watched(surface.Address(), SurfaceBytes)) {
        std::puts("overlapping pending images test skipped: the guest surface is not write-watched");
        return VulkanTestSkipped;
    }
    if (imported) {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        if (AgcDriver::Graphics::HostImportFor(device->graphicsContext(), surface.Address(), SurfaceBytes) == nullptr) {
            std::puts("overlapping pending images test skipped: the guest surface has no host import");
            return VulkanTestSkipped;
        }
    }
    constexpr auto whole = TextureTileMode::kStandard64KB;
    constexpr auto small = TextureTileMode::kStandard4KB;
    constexpr std::array pairs{
        PendingPair{"an older image over a whole unit", UnitBytes, Width, whole, false, false, false, false},
        PendingPair{"an older image over a whole unit, stored at eviction", UnitBytes, Width, whole, false, false, true, false},
        PendingPair{"an older image over a page", UnitBytes + 0x3000, 32, small, false, false, false, false},
        PendingPair{"an older image over a unit with saved guest bytes", UnitBytes, Width, whole, false, true, false, false},
        PendingPair{"an older image over a unit with saved guest bytes, stored at eviction", UnitBytes, Width, whole, false, true, true, false},
        PendingPair{"a newer image over a whole unit", UnitBytes, Width, whole, true, false, false, false},
        PendingPair{"a newer image over a page", UnitBytes + 0x3000, 32, small, true, false, false, false},
        PendingPair{"a newer image over a page, stored at eviction", UnitBytes + 0x3000, 32, small, true, false, true, false},
        PendingPair{"a newer image over a page of a unit with saved guest bytes", UnitBytes + 0x3000, 32, small, true, true, false, false},
        PendingPair{"an older image over a whole unit with a guest write during its store", UnitBytes, Width, whole, false, false, false, true},
        PendingPair{"an older image over a unit with saved guest bytes and a guest write during its store", UnitBytes, Width, whole, false, true, false, true},
    };
    if (!imported) {
        for (const auto& queued : {QueuedRead{"stored by the read", true, false}, QueuedRead{"stored ahead of it", false, false}, QueuedRead{"stored ahead of it after a later write to another unit", false, true}}) {
            StoreBeforeQueuedRead(surface, *device, queued);
            device->WaitIdle();
        }
        for (const bool together : {false, true}) {
            for (const auto& pair : pairs) {
                if (together && pair.evicted) continue;
                StoreOverlappingPair(surface, *device, pair, together);
                device->WaitIdle();
            }
            StoreMixedUnits(surface, *device, together);
            device->WaitIdle();
        }
        for (const bool beforeSnapshot : {false, true}) {
            for (const bool overlapped : {false, true}) {
                StoreBesideGuestWrite(surface, device->graphicsContext(), overlapped, beforeSnapshot, 0);
                device->WaitIdle();
            }
        }
        StoreBesideGuestWrite(surface, device->graphicsContext(), false, true, 64);
        device->WaitIdle();
        StoreDrawnRectangle(surface, device->graphicsContext());
        device->WaitIdle();
    }
    StoreBesideNeighbor(surface, *device);
    device->WaitIdle();
    if (!imported && AgcDriver::GuestMemory::RewatchSupported()) {
        StoreAcrossRewatch(surface, device->graphicsContext());
        device->WaitIdle();
    }
    std::puts("overlapping pending images test passed");
    return 0;
}

struct RecordedWrite {
    const char* name;
    bool byImage;
    bool saved;
    bool cleared;
};

std::optional<bool> EvictBehindRecordedWrite(GuestSurface& surface, const AgcDriver::Graphics::Context& context, const RecordedWrite& write) {
    using AgcDriver::Graphics::HostImportFor;
    using AgcDriver::Graphics::RecordMemoryBarrier;
    constexpr VkAccessFlags AnyAccess = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    constexpr std::array values{1.0f, 2.0f, 3.0f};
    const auto address = surface.Address();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    AgcDriver::Graphics::Recorder recorder(context);
    recorder.Activate();
    std::memset(surface.Data() + UnitBytes, 0, UnitBytes);
    FillGuest(surface, 0, Texels(UnitBytes, 14));
    auto resource = StorageSurface(address, Width);
    if (write.cleared) {
        resource.tileMode = TextureTileMode::kR64KBX;
        resource.dccAddress = address + UnitBytes;
    }
    const auto image = StorageTexture::Create(context, *context.detiler, resource, 0);
    Require(image->GuestBytes() == UnitBytes, "eviction behind a recorded write: the image is not one 64 KiB unit");
    recorder.Sync();
    const auto record = [&](const std::function<void(VkCommandBuffer)>& command) {
        const auto commands = recorder.Commands();
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, AnyAccess, VK_ACCESS_TRANSFER_WRITE_BIT);
        command(commands);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, AnyAccess);
    };
    const auto draw = [&](float value) {
        record([&](VkCommandBuffer commands) {
            const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            const VkClearColorValue color{{value, 0.0f, 0.0f, 1.0f}};
            recorder.Keep(image);
            context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(commands, image->Image(), VK_IMAGE_LAYOUT_GENERAL, &color, 1, &range);
        });
        image->MarkDirty();
    };
    if (write.saved) {
        draw(values[0]);
        StorageTexture::FlushAllPending("idle");
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    const auto* import = HostImportFor(context, address, UnitBytes);
    while (import != nullptr && !AgcDriver::GuestMemory::Watched(address, UnitBytes) && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        import = HostImportFor(context, address, UnitBytes);
    }
    if (import == nullptr || !AgcDriver::GuestMemory::Watched(address, UnitBytes)) return std::nullopt;
    const auto word = [&] {
        float value = 0.0f;
        std::memcpy(&value, surface.Data(), sizeof(value));
        return value;
    };
    const auto before = word();
    if (write.byImage) {
        draw(values[1]);
        image->WriteBack();
    } else {
        record([&](VkCommandBuffer commands) {
            std::uint32_t bits = 0;
            std::memcpy(&bits, &values[1], sizeof(bits));
            context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands, import->buffer, AgcDriver::Graphics::HostImportOffset(*import, address), UnitBytes, bits);
        });
        recorder.NotePendingWrite(address, UnitBytes);
        AgcDriver::GuestMemory::MarkWritten(address, UnitBytes);
    }
    draw(values[2]);
    Require(recorder.PendingWriteOverlaps(address, UnitBytes) && word() == before, "eviction behind a recorded write: the older write is not waiting in the recorder");
    Require(StorageTexture::FindPending(address, UnitBytes) == image, "eviction behind a recorded write: the newest results are not pending");
    image->Evict("cache eviction");
    std::vector<float> stored(UnitBytes / sizeof(float));
    AgcDriver::GuestMemory::Read(address, std::as_writable_bytes(std::span(stored)));
    const auto newest = std::ranges::count(stored, values[2]);
    const auto older = std::ranges::count(stored, values[1]);
    std::printf("eviction behind a recorded write, %s: %td of %zu texels hold the newest results, %td the older ones\n", write.name, newest, stored.size(), older);
    recorder.Sync();
    return static_cast<std::size_t>(newest) == stored.size();
}

int EvictBehindRecordedWrites(GuestSurface& surface) {
    const auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    constexpr RecordedWrite writes[]{
        {"a direct store of the image", true, false, false},
        {"a direct store of an image with saved guest bytes", true, true, false},
        {"a buffer write under the image", false, false, false},
        {"a buffer write under an image with saved guest bytes", false, true, false},
        {"a buffer write under a fast-cleared image", false, false, true},
    };
    bool stored = true;
    for (const auto& write : writes) {
        const auto newest = EvictBehindRecordedWrite(surface, device->graphicsContext(), write);
        device->WaitIdle();
        if (!newest) {
            std::puts("eviction behind a recorded write skipped: the guest surface has no write-watched host import");
            return VulkanTestSkipped;
        }
        stored = stored && *newest;
    }
    Require(stored, "eviction behind a recorded write: the eviction of an image lost its newest results");
    std::puts("eviction behind a recorded write test passed");
    return 0;
}

}

int main(int argc, char** argv) {
#ifdef _WIN32
    _putenv_s("APS5_NO_IDLE_STORE", "1");
#else
    setenv("APS5_NO_IDLE_STORE", "1", 1);
#endif
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        GuestSurface surface;
        if (argc > 1 && std::string(argv[1]) == "--two-pending-write-back") return TwoPendingWriteBack(surface);
        if (argc > 1 && std::string(argv[1]) == "--overlapping-pending-order") return OverlappingPendingOrder(surface, false);
        if (argc > 1 && std::string(argv[1]) == "--overlapping-pending-order-imported") return OverlappingPendingOrder(surface, true);
        if (argc > 1 && std::string(argv[1]) == "--evict-behind-recorded-write") return EvictBehindRecordedWrites(surface);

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
        if (argc > 1 && std::string(argv[1]) == "--dropped-results") {
            const auto result = DroppedResultsCounted(surface);
            AgcDriverShutdown_nid_postfix();
            return result;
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
        RequireRefreshUploads(surface, "after the store was prepared", "idle store guest writes: the image counted a guest write made after the store was prepared as already in it");

        WriteTwiceAroundSnapshot(surface, produced);
        WriteIntoUnchangedUnit(surface, produced);
        StoreBesideReadOnlyMemory(surface, produced, {"a page", UnitBytes + 0x3000, 0x1000});
        StoreBesideReadOnlyMemory(surface, produced, {"a unit", UnitBytes, UnitBytes});
        WriteBesideImageBeforeSnapshot(surface, {"", 0, 0});
        WriteBesideImageBeforeSnapshot(surface, {" and to the page before its last", 0x1000, GuestPattern});
        WriteBesideImageBeforeSnapshot(surface, {" and of the old value to a page of its first unit", UnitBytes, 0});

        Produce(surface);
        hookCalls.store(0, std::memory_order_relaxed);
        hookBegin.store(unitBegin, std::memory_order_relaxed);
        hookEnd.store(unitBegin + 0x1000, std::memory_order_relaxed);
        StorageTexture::SetStoreSnapshotHookForTest(&GuestWritesDuringRoundTrip);
        IdleStore();
        StorageTexture::SetStoreSnapshotHookForTest(nullptr);
        Require(hookCalls.load(std::memory_order_relaxed) != 0, "idle store guest writes: the idle store did not reach its snapshot");
        std::vector<std::byte> snapshotted(0x1000);
        AgcDriver::GuestMemory::Read(unitBegin, snapshotted);
        const auto snapshotLost = CountNot(snapshotted, GuestPattern);
        std::printf("idle store guest writes: %zu of %zu bytes the guest wrote after the store's snapshot were overwritten\n", snapshotLost, snapshotted.size());
        Require(snapshotLost == 0, "idle store guest writes: the idle store overwrote bytes the guest wrote after its snapshot");
        RequireRefreshUploads(surface, "after the store's snapshot", "idle store guest writes: the image counted a guest write made after its snapshot as already in it");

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
        RequireRefreshUploads(surface, "between a unit's check and its store", "idle store guest writes: the image counted a guest write made after the unit's check as already in it");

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
        RequireRefreshUploads(surface, "inside the unit's store", "idle store guest writes: the image counted a guest write made inside the unit's store as already in it");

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
        RequireRefreshUploads(surface, "between the store and its settle step", "idle store guest writes: the image counted a guest write made after the store as already in it");

        const auto keptUnit = static_cast<std::size_t>(unitBegin - surface.Address());
        const auto storedUnit = keptUnit == 0 ? UnitBytes : std::size_t{0};
        const auto producedUnit = std::span<const std::byte>(produced).subspan(storedUnit, UnitBytes);
        Require(CountNot(producedUnit, 0) != 0, "idle store guest writes: the image has no results outside the unit the guest writes");
        Produce(surface);
        hookCalls.store(0, std::memory_order_relaxed);
        hookBegin.store(unitBegin, std::memory_order_relaxed);
        hookEnd.store(unitBegin + 0x1000, std::memory_order_relaxed);
        lateReadAddress = surface.Address();
        lateRead.assign(SurfaceBytes, std::byte{});
        AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(&NoteLateReadBlocked);
        StorageTexture::SetStoreRoundTripHookForTest(&GuestWritesBehindALateRead);
        IdleStore();
        if (lateReadThread.joinable()) lateReadThread.join();
        StorageTexture::SetStoreRoundTripHookForTest(nullptr);
        AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(nullptr);
        Require(lateReadDone.load(std::memory_order_acquire), "idle store guest writes: the idle store with a read behind it did not take the CPU write-back path");
        const auto lateKept = CountNot(std::span<const std::byte>(lateRead).subspan(keptUnit, 0x1000), GuestPattern);
        const bool lateStored = std::ranges::equal(std::span<const std::byte>(lateRead).subspan(storedUnit, UnitBytes), producedUnit);
        std::printf("idle store guest writes: a read behind the store waited for it: %s, missed %zu bytes the guest wrote and %s the image's results, %llu GPU round trips\n", lateReadBlocked.load(std::memory_order_acquire) ? "yes" : "no", lateKept, lateStored ? "saw" : "missed", static_cast<unsigned long long>(hookCalls.load(std::memory_order_relaxed)));
        Require(lateReadBlocked.load(std::memory_order_acquire) && lateStored, "idle store guest writes: a read during the idle store did not wait for the image's results");
        Require(lateKept == 0, "idle store guest writes: a read behind the idle store did not see the bytes the guest wrote during it");
        Require(hookCalls.load(std::memory_order_relaxed) == 1, "idle store guest writes: the read behind the idle store stored the image again");
        Require(StorageTexture::FindPending(surface.Address(), 1) == nullptr, "idle store guest writes: the image stayed pending after the idle store and the read behind it");
        RequireRefreshUploads(surface, "during a store with a read behind it", "idle store guest writes: the image counted a guest write made during a store with a read behind it as already in it");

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
        if (lateReadThread.joinable()) lateReadThread.join();
        AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(nullptr);
        StorageTexture::SetStoreSnapshotHookForTest(nullptr);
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
