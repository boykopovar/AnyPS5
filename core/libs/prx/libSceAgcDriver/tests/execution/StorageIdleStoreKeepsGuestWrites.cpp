#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/ResultWarnings.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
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
#include <utility>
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
std::atomic<int> storesBeforeGuest{0};
std::atomic<int> storeRoundTrips{0};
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
    if (begin < address || begin >= address + bytes || (stored && storesBeforeGuest.fetch_sub(1, std::memory_order_relaxed) > 0) || !storeHookPoint.compare_exchange_strong(point, -1, std::memory_order_relaxed)) return;
    hookCalls.fetch_add(1, std::memory_order_relaxed);
    std::memset(reinterpret_cast<void*>(static_cast<std::uintptr_t>(begin)), GuestPattern, static_cast<std::size_t>(end - begin));
}

void GuestWritesPieceOfPage(std::uint64_t address, std::size_t bytes, bool stored) {
    const auto begin = hookBegin.load(std::memory_order_relaxed);
    if (stored || address >= begin + 0x1000 || address + bytes <= begin || hookCalls.fetch_add(1, std::memory_order_relaxed) != 0) return;
    std::memset(reinterpret_cast<void*>(static_cast<std::uintptr_t>(std::max(address, begin))), GuestPattern, static_cast<std::size_t>(std::min(address + bytes, begin + 0x1000) - std::max(address, begin)));
}

constexpr std::size_t PageWords = 0x1000 / sizeof(std::uint64_t);

std::uint64_t HeapWord(std::size_t index) {
    return index % 2 == 0 ? 0x309764a70u + index * 0x100u : 0u;
}

void GuestReusesAsHeap(std::uint64_t, std::size_t) {
    if (hookCalls.fetch_add(1, std::memory_order_relaxed) != 0) return;
    auto* words = reinterpret_cast<volatile std::uint64_t*>(static_cast<std::uintptr_t>(hookBegin.load(std::memory_order_relaxed)));
    for (std::size_t index = 0; index < PageWords; ++index) words[index] = HeapWord(index);
    for (std::size_t index = PageWords; index < 2 * PageWords; ++index) words[index] = 0;
}

void GuestReusesAsHeapBeforeBytes(std::uint64_t address, std::size_t bytes, bool stored) {
    if (!stored) GuestReusesAsHeap(address, bytes);
}

void GuestReusesAsHeapBetweenBytes(std::uint64_t address, std::size_t bytes, bool stored) {
    if (stored && address + bytes <= hookBegin.load(std::memory_order_relaxed)) GuestReusesAsHeap(address, bytes);
}

void GuestReusesAsHeapAfterBytes(std::uint64_t address, std::size_t bytes, bool stored) {
    const auto page = hookBegin.load(std::memory_order_relaxed);
    if (stored && address <= page && page < address + bytes) GuestReusesAsHeap(address, bytes);
}

void GuestClearsPageBetweenBlocks(std::uint64_t address, std::size_t bytes, bool stored) {
    const auto page = hookBegin.load(std::memory_order_relaxed);
    if (!stored || address + bytes > page || hookCalls.fetch_add(1, std::memory_order_relaxed) != 0) return;
    std::memset(reinterpret_cast<void*>(static_cast<std::uintptr_t>(page)), 0, 0x1000);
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

struct HeapReuse {
    const char* name;
    void (*roundTrip)(std::uint64_t, std::size_t);
    void (*store)(std::uint64_t, std::size_t, bool);
};
constexpr HeapReuse DuringRoundTrip{"during its GPU round trip", &GuestReusesAsHeap, nullptr};
constexpr HeapReuse BeforeBytes{"before its bytes were stored", nullptr, &GuestReusesAsHeapBeforeBytes};
constexpr HeapReuse BetweenBytes{"while its bytes were stored", nullptr, &GuestReusesAsHeapBetweenBytes};
constexpr HeapReuse AfterBytes{"right after its bytes were stored", nullptr, &GuestReusesAsHeapAfterBytes};
constexpr HeapReuse BetweenBlocks{"while its 64 KiB block before was stored", nullptr, &GuestReusesAsHeapBetweenBytes};

void ReuseAsHeap(GuestSurface& surface, std::span<const std::byte> produced, bool watched, const HeapReuse& reuse) {
    const std::string when = std::string(watched ? "watched" : "unwatched") + " memory " + reuse.name;
    Produce(surface);
    const auto page = static_cast<std::size_t>(hookBegin.load(std::memory_order_relaxed) - surface.Address());
    Require(CountNot(produced.subspan(page, 0x1000), 0) != 0 && CountNot(produced.subspan(page + 0x1000, 0x1000), 0) != 0, "idle store guest writes: the image has no results in the pages the guest reuses");
    if (!watched) AgcDriver::GuestMemory::Unwatch(surface.Address(), SurfaceBytes);
    Require(AgcDriver::GuestMemory::Watched(surface.Address(), SurfaceBytes) == watched, "idle store guest writes: the surface is not watched as the test needs it for " + when);
    if (&reuse == &BetweenBytes) std::memset(surface.Data() + page - 0x1000, GuestPattern, 0x1000);
    hookCalls.store(0, std::memory_order_relaxed);
    const auto dropped = AgcDriver::ResultWarningCount(AgcDriver::ResultWarning::ImageResultsDropped);
    AgcDriver::GuestMemory::SetWriteChangedHookForTest(reuse.store);
    StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, reuse.roundTrip);
    IdleStore();
    AgcDriver::GuestMemory::SetWriteChangedHookForTest(nullptr);
    StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, nullptr);
    Require(hookCalls.load(std::memory_order_relaxed) != 0, "idle store guest writes: the guest did not reuse " + when);
    Require(AgcDriver::ResultWarningCount(AgcDriver::ResultWarning::ImageResultsDropped) - dropped == (&reuse == &AfterBytes ? 0u : 1u), "idle store guest writes: the idle store did not count the results it left out for the guest in " + when);
    std::vector<std::uint64_t> words(2 * PageWords);
    AgcDriver::GuestMemory::Read(surface.Address() + page, std::as_writable_bytes(std::span(words)));
    std::array<std::size_t, 3> lost{};
    for (std::size_t index = 0; index < words.size(); ++index) {
        const auto expected = index < PageWords ? HeapWord(index) : 0u;
        if (words[index] != expected) ++lost[index >= PageWords ? 2 : index % 2];
    }
    std::printf("idle store guest writes: over %s the store tore %zu of %zu pointers, and replaced %zu of %zu zeroes beside them and %zu of %zu in a page of zeroes\n", when.c_str(), lost[0], PageWords / 2, lost[1], PageWords / 2, lost[2], PageWords);
    Require(lost[0] == 0, "idle store guest writes: the idle store tore pointers the guest wrote into " + when);
    Require(lost[1] == 0, "idle store guest writes: the idle store replaced zeroes the guest wrote beside pointers into " + when);
    Require(!watched || &reuse == &BeforeBytes || &reuse == &BetweenBytes || lost[2] == 0, "idle store guest writes: the idle store replaced a page of zeroes the guest wrote over zeroes into " + when);
    RequireRefreshUploads(surface, "that reused its memory", ("idle store guest writes: the image counted as its own what the guest wrote into " + when).c_str());
}

constexpr std::uint8_t OldWordByte = 0x11;
constexpr std::uint64_t HalfNewWord = 0x3333333311111111ull;

void GuestWritesHalfWord(std::uint64_t, std::size_t) {
    hookCalls.fetch_add(1, std::memory_order_relaxed);
    std::atomic_ref(*reinterpret_cast<std::uint64_t*>(static_cast<std::uintptr_t>(hookBegin.load(std::memory_order_relaxed)))).store(HalfNewWord, std::memory_order_relaxed);
}

void KeepHalfNewWord(GuestSurface& surface, const Shape& shape, bool watched, bool lastPage) {
    const auto when = std::string(watched ? "watched" : "unwatched") + " memory" + (lastPage ? " in the last page of a linear image" : "");
    const auto fill = [&] { std::memset(surface.Data(), OldWordByte, SurfaceBytes); };
    Produce(surface, shape, fill);
    const auto imageBytes = static_cast<std::size_t>(PendingBytes(surface));
    IdleStore();
    std::vector<std::byte> produced(SurfaceBytes);
    AgcDriver::GuestMemory::Read(surface.Address(), produced);
    const auto begin = lastPage ? imageBytes & ~std::size_t{0xfff} : std::size_t{0x3000};
    const auto end = std::min(begin + 0x1000, imageBytes);
    const auto replaced = [&](std::size_t at) {
        return std::none_of(produced.begin() + static_cast<std::ptrdiff_t>(at), produced.begin() + static_cast<std::ptrdiff_t>(at + sizeof(HalfNewWord)), [](std::byte byte) { return byte == std::byte{OldWordByte} || byte == std::byte{0x33}; });
    };
    auto word = begin;
    while (word + sizeof(HalfNewWord) <= end && !replaced(word)) word += sizeof(HalfNewWord);
    Require(word + sizeof(HalfNewWord) <= end, "idle store guest writes: the image changes no whole word of " + when);
    Produce(surface, shape, fill);
    if (!watched) AgcDriver::GuestMemory::Unwatch(surface.Address(), SurfaceBytes);
    Require(AgcDriver::GuestMemory::Watched(surface.Address(), SurfaceBytes) == watched, "idle store guest writes: the surface is not watched as the test needs it for half a word in " + when);
    const auto previousBegin = hookBegin.exchange(surface.Address() + word, std::memory_order_relaxed);
    hookCalls.store(0, std::memory_order_relaxed);
    StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, &GuestWritesHalfWord);
    IdleStore();
    StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, nullptr);
    hookBegin.store(previousBegin, std::memory_order_relaxed);
    Require(hookCalls.load(std::memory_order_relaxed) != 0, "idle store guest writes: the guest did not write half a word in " + when);
    std::uint64_t stored = 0;
    AgcDriver::GuestMemory::Read(surface.Address() + word, std::as_writable_bytes(std::span(&stored, 1)));
    std::uint64_t results = 0;
    std::memcpy(&results, produced.data() + word, sizeof(results));
    std::printf("idle store guest writes: the guest changed half a word of %s during the round trip: 0x%016llx is stored, the guest wrote 0x%016llx and the image holds 0x%016llx\n", when.c_str(), static_cast<unsigned long long>(stored), static_cast<unsigned long long>(HalfNewWord), static_cast<unsigned long long>(results));
    Require(stored == HalfNewWord, "idle store guest writes: the idle store mixed its results into a word the guest changed in " + when);
    RequireRefreshUploads(surface, "of half a word", "idle store guest writes: the image counted a guest write of half a word as already in it");
}

void ClearZeroesBetweenBlocks(GuestSurface& surface, std::span<const std::byte> produced) {
    Produce(surface);
    const auto page = hookBegin.load(std::memory_order_relaxed);
    Require(CountNot(produced.subspan(static_cast<std::size_t>(page - surface.Address()), 0x1000), 0) != 0, "idle store guest writes: the image has no results in the page the guest clears");
    hookCalls.store(0, std::memory_order_relaxed);
    AgcDriver::GuestMemory::SetWriteChangedHookForTest(&GuestClearsPageBetweenBlocks);
    IdleStore();
    AgcDriver::GuestMemory::SetWriteChangedHookForTest(nullptr);
    Require(hookCalls.load(std::memory_order_relaxed) != 0, "idle store guest writes: the idle store did not store the 64 KiB block before the page the guest clears");
    std::vector<std::byte> stored(0x1000);
    AgcDriver::GuestMemory::Read(page, stored);
    const auto lost = CountNot(stored, 0);
    std::printf("idle store guest writes: %zu of 4096 zeroes the guest wrote over zeroes while the 64 KiB block before was stored were replaced\n", lost);
    Require(lost == 0, "idle store guest writes: the idle store replaced zeroes the guest wrote over zeroes before their block was stored");
    RequireRefreshUploads(surface, "of zeroes over zeroes", "idle store guest writes: the image counted a page the store left to the guest as already in it");
}

void WriteTwiceAroundSnapshot(GuestSurface& surface, std::span<const std::byte> produced) {
    Produce(surface);
    const auto page = static_cast<std::size_t>(hookBegin.load(std::memory_order_relaxed) - surface.Address());
    const auto unit = page & ~(UnitBytes - 1u);
    StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::Prepared, &GuestWritesDuringRoundTrip);
    StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, &GuestWritesInverse);
    IdleStore();
    StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::Prepared, nullptr);
    StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, nullptr);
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
        if (store < 0) StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, &GuestWritesAndCollects);
        else AgcDriver::GuestMemory::SetWriteChangedHookForTest(&GuestWritesDuringStore);
        IdleStore();
        StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, nullptr);
        AgcDriver::GuestMemory::SetWriteChangedHookForTest(nullptr);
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
    mutation.Protect(surface.Data() + offset, bytes, true, writable, true, writable, [&] {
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
    bool beforeDispatch;
};

void StoreBesideReadOnlyMemory(GuestSurface& surface, std::span<const std::byte> produced, const ReadOnlySpan& readOnly) {
    const auto lost = [&](std::span<const std::byte> bytes, bool inside) {
        std::size_t count = 0;
        for (std::size_t at = 0; at < SurfaceBytes; ++at) count += (at >= readOnly.offset && at < readOnly.offset + readOnly.bytes) == inside && bytes[at] != produced[at] ? 1u : 0u;
        return count;
    };
    std::vector<std::byte> stored(SurfaceBytes);
    std::vector<std::byte> held(SurfaceBytes);
    const auto protect = [&] { SetCpuWritable(surface, readOnly.offset, readOnly.bytes, false); };
    if (readOnly.beforeDispatch) {
        Produce(surface, Tiled, protect);
    } else {
        Produce(surface, Tiled);
        protect();
    }
    IdleStore();
    AgcDriver::GuestMemory::Read(surface.Address(), stored);
    const auto reused = RefreshAfterGuestWrite(surface).reused;
    SetCpuWritable(surface, readOnly.offset, readOnly.bytes, true);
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
    std::printf("idle store guest writes: %s read-only for the CPU %s the dispatch: the store left %zu of its bytes and %zu other bytes out of guest memory, the next use reused the image: %s, the image lost %zu bytes there and %zu elsewhere\n", readOnly.name, readOnly.beforeDispatch ? "before" : "after", lost(stored, true), lost(stored, false), reused ? "yes" : "no", lost(held, true), lost(held, false));
    Require(lost(stored, true) != 0 && lost(stored, false) == 0, "idle store guest writes: a store beside read-only memory did not store exactly the writable memory");
    Require(lost(held, false) == 0, "idle store guest writes: the image lost its results beside read-only memory");
    Require(readOnly.beforeDispatch ? !reused && lost(held, true) == lost(stored, true) : reused && lost(held, true) == 0, readOnly.beforeDispatch ? "idle store guest writes: the image kept what a dispatch stored over read-only memory" : "idle store guest writes: the image lost its results over memory made read-only after the dispatch");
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
    StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::Prepared, &GuestWritesBesideImage);
    IdleStore();
    StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::Prepared, nullptr);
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

unsigned long long DroppedResults() {
    return AgcDriver::ResultWarningCount(AgcDriver::ResultWarning::ImageResultsDropped);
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

std::vector<std::byte> WriteEveryTexel(const AgcDriver::Graphics::Context& context, StorageTexture& image, std::size_t bytes, float value) {
    using AgcDriver::Graphics::RecordMemoryBarrier;
    constexpr VkAccessFlags AnyAccess = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    AgcDriver::Graphics::CommandBatch batch(context);
    const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    const VkClearColorValue color{{value, 0.0f, 0.0f, 1.0f}};
    RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, AnyAccess, VK_ACCESS_TRANSFER_WRITE_BIT);
    context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(batch.Handle(), image.Image(), VK_IMAGE_LAYOUT_GENERAL, &color, 1, &range);
    RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, AnyAccess);
    batch.SubmitAndWait();
    image.MarkDirty();
    std::vector<std::byte> texels(bytes);
    for (std::size_t at = 0; at < bytes; at += sizeof(value)) std::memcpy(texels.data() + at, &value, sizeof(value));
    return texels;
}

struct PendingPair {
    const char* name;
    std::uint64_t innerOffset;
    std::uint32_t innerExtent;
    TextureTileMode innerMode;
    bool innerNewer = false;
    bool outerSaved = false;
    bool evicted = false;
    bool guestWrites = false;
    std::uint32_t unusedRows = 0;
    bool innerSaved = false;
    bool guestWroteBefore = false;
    std::uint64_t guestAt = 0x2000;
    bool guestWritesInCopy = false;
    bool guestInOlderStore = false;
};

void StoreOverlappingPair(GuestSurface& surface, AgcDriver::VulkanDevice& device, const PendingPair& pair, bool together) {
    const auto context = device.graphicsContext();
    const auto outerResource = StorageSurface(surface.Address(), 2u * Width);
    const auto innerHeight = pair.innerExtent - pair.unusedRows;
    auto innerResource = StorageSurface(surface.Address() + pair.innerOffset, innerHeight);
    innerResource.width = pair.innerExtent;
    innerResource.tileMode = pair.innerMode;
    const auto innerBytes = static_cast<std::size_t>(DescribeSurface(innerResource).guestBytes);
    Require(DescribeSurface(outerResource).guestBytes == SurfaceBytes && innerBytes == std::size_t{pair.innerExtent} * pair.innerExtent * 4u && pair.innerOffset >= UnitBytes && pair.innerOffset + innerBytes <= SurfaceBytes, "overlapping pending images: the inner image does not lie in the outer image's second 64 KiB unit");
    std::vector<bool> inside(SurfaceBytes, false);
    const AgcDriver::Graphics::ColorTargetLayout innerLayout(pair.innerExtent, innerHeight, pair.innerMode == TextureTileMode::kStandard64KB ? AgcDriver::Graphics::ColorTileMode::Standard64KB : AgcDriver::Graphics::ColorTileMode::Standard4KB);
    for (std::uint32_t texel = 0; texel < pair.innerExtent * innerHeight; ++texel) std::fill_n(inside.begin() + static_cast<std::ptrdiff_t>(pair.innerOffset + innerLayout.Offset(texel % pair.innerExtent, texel / pair.innerExtent)), 4, true);
    const auto innerTexelBytes = static_cast<std::size_t>(std::ranges::count(inside, true));
    auto outerTexels = Texels(SurfaceBytes, 1);
    auto innerTexels = Texels(innerBytes, 2);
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
        if (pair.outerSaved) outerTexels = WriteEveryTexel(context, *outer, SurfaceBytes, 2.0f);
        else outer->MarkWholeWritten();
    };
    if (pair.innerSaved) {
        inner->MarkWholeWritten();
        inner->WriteBack();
    }
    if (pair.innerNewer) writeOuter();
    const auto guestOffset = pair.innerOffset + pair.guestAt;
    if (pair.guestWroteBefore) FillGuest(surface, guestOffset, std::vector<std::byte>(0x1000, std::byte{GuestPattern}));
    if (pair.innerSaved) innerTexels = WriteEveryTexel(context, *inner, innerBytes, 4.0f);
    else inner->MarkWholeWritten();
    if (!pair.innerNewer) writeOuter();
    Require(StorageTexture::FindPending(outerResource.baseAddress, SurfaceBytes) == outer && StorageTexture::FindPending(innerResource.baseAddress, innerBytes) == inner, "overlapping pending images: the two images are not pending side by side");
    if (pair.guestWrites) {
        hookCalls.store(0, std::memory_order_relaxed);
        hookBegin.store(surface.Address() + guestOffset, std::memory_order_relaxed);
        hookEnd.store(surface.Address() + guestOffset + 0x1000, std::memory_order_relaxed);
        storeHookPoint.store(pair.guestWritesInCopy ? 2 : 1, std::memory_order_relaxed);
        storesBeforeGuest.store(pair.outerSaved && !pair.innerNewer && !pair.guestInOlderStore ? 1 : 0, std::memory_order_relaxed);
        AgcDriver::GuestMemory::SetWriteChangedHookForTest(&GuestWritesDuringStore);
    }
    const auto dropped = DroppedResults();
    storeRoundTrips.store(0, std::memory_order_relaxed);
    StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, [](std::uint64_t address, std::size_t bytes) {
        storeRoundTrips.fetch_add(1, std::memory_order_relaxed);
        auto inCopy = 2;
        if (storeHookPoint.compare_exchange_strong(inCopy, -1, std::memory_order_relaxed)) GuestWritesDuringRoundTrip(address, bytes);
    });
    if (together) StorageTexture::FlushPending(surface.Address(), SurfaceBytes);
    else if (pair.evicted) outer->Evict("cache eviction");
    else outer->WriteBack();
    StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, nullptr);
    AgcDriver::GuestMemory::SetWriteChangedHookForTest(nullptr);
    Require(storeRoundTrips.load(std::memory_order_relaxed) <= 2, "overlapping pending images: the two images took " + std::to_string(storeRoundTrips.load(std::memory_order_relaxed)) + " GPU round trips");
    auto expected = outerTexels;
    for (std::size_t at = 0; pair.innerNewer && at < innerBytes; ++at) {
        if (inside[pair.innerOffset + at]) expected[pair.innerOffset + at] = innerTexels[at];
    }
    if (pair.guestWrites) {
        Require(hookCalls.load(std::memory_order_relaxed) == 1, "overlapping pending images: the guest did not write during the store");
        std::fill_n(expected.begin() + static_cast<std::ptrdiff_t>(guestOffset), 0x1000, std::byte{GuestPattern});
    }
    std::vector<std::byte> stored(SurfaceBytes);
    AgcDriver::GuestMemory::Read(surface.Address(), stored);
    if ((pair.innerNewer && pair.guestWrites) || pair.guestInOlderStore) {
        std::size_t kept = 0;
        std::size_t replaced = 0;
        std::array<std::size_t, 2> image{};
        std::size_t between = 0;
        std::size_t foreign = 0;
        const auto before = Texels(SurfaceBytes, 3);
        for (std::size_t at = 0; at < SurfaceBytes; ++at) {
            const bool fromOuter = stored[at] == outerTexels[at];
            const bool fromInner = inside[at] && stored[at] == innerTexels[at - pair.innerOffset];
            if (at >= guestOffset && at < guestOffset + 0x1000) ++(stored[at] == std::byte{GuestPattern} ? kept : fromOuter ? replaced : foreign);
            else if (fromOuter || fromInner) ++image[fromOuter ? 0 : 1];
            else if (pair.guestWritesInCopy && at >= pair.innerOffset && at < pair.innerOffset + innerBytes && !inside[at] && stored[at] == before[at]) ++between;
            else ++foreign;
        }
        std::printf("overlapping pending images, %s, %s: %zu bytes hold the guest's write, %zu of its page the outer image, %zu other bytes the outer image, %zu the inner one, %zu between the inner one's texels neither, %zu elsewhere neither\n", pair.name, together ? "one flush of both" : "one of the two stored", kept, replaced, image[0], image[1], between, foreign);
        const bool newerMayReplace = pair.guestInOlderStore && !together;
        Require(StorageTexture::FindPending(surface.Address(), SurfaceBytes) == nullptr, "overlapping pending images: a store beside a guest write left an image pending");
        Require(foreign == 0, "overlapping pending images: a guest write during the older image's store brought back bytes from before both images");
        Require(kept == 0x1000 || (newerMayReplace && kept + replaced == 0x1000), "overlapping pending images: the newer image replaced a guest write made during the older one's store");
        Require(DroppedResults() - dropped == (pair.guestWritesInCopy ? 2u : replaced == 0 ? 1u : 0u), "overlapping pending images: " + std::to_string(DroppedResults() - dropped) + " stores counted results dropped for the guest's write");
        if (!pair.guestWritesInCopy) return;
        std::size_t missing = 0;
        for (std::size_t at = 0; at < SurfaceBytes; ++at) missing += inside[at] && stored[at] != expected[at] ? 1u : 0u;
        std::printf("overlapping pending images, %s, %s: %zu bytes of the newer image are missing beside the guest's page\n", pair.name, together ? "one flush of both" : "one of the two stored", missing);
        Require(missing == 0, "overlapping pending images: a guest write during the older image's GPU copy cost the newer one results in other pages");
        return;
    }
    std::array<std::size_t, 2> wrong{};
    for (std::size_t at = 0; at < SurfaceBytes; ++at) wrong[inside[at] ? 1 : 0] += stored[at] != expected[at] ? 1u : 0u;
    std::printf("overlapping pending images, %s, %s: %zu of %zu shared bytes and %zu other bytes do not hold the newest results\n", pair.name, together ? "one flush of both" : "one of the two stored", wrong[1], innerTexelBytes, wrong[0]);
    Require(StorageTexture::FindPending(surface.Address(), SurfaceBytes) == nullptr, "overlapping pending images: a read left an image pending");
    Require(wrong[1] == 0, "overlapping pending images: the store of one image left the older results of the other in guest memory");
    if (pair.guestWroteBefore) return;
    Require(wrong[0] == 0, "overlapping pending images: the store of one image lost its results beside the other");
    Require(DroppedResults() == dropped, "overlapping pending images: " + std::to_string(DroppedResults() - dropped) + " stores counted dropped results");
}

void StoreMixedUnits(GuestSurface& surface, AgcDriver::VulkanDevice& device, bool together, std::uint32_t unusedRows) {
    const auto context = device.graphicsContext();
    const auto resource = StorageSurface(surface.Address(), 2u * Width - unusedRows);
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
    const std::size_t newerUnit = unusedRows == 0 ? 1 : 0;
    auto guest = Texels(SurfaceBytes, 3);
    std::copy_n(firstTexels.begin() + static_cast<std::ptrdiff_t>(newerUnit * UnitBytes), UnitBytes - 0x1000, guest.begin() + static_cast<std::ptrdiff_t>(newerUnit * UnitBytes));
    FillGuest(surface, 0, guest);
    first->MarkUnitsWritten({newerUnit != 0, newerUnit == 0});
    second->MarkWholeWritten();
    first->MarkUnitsWritten({newerUnit == 0, newerUnit != 0});
    const auto dropped = DroppedResults();
    if (together) StorageTexture::FlushPending(surface.Address(), SurfaceBytes);
    else first->WriteBack();
    std::vector<std::byte> stored(SurfaceBytes);
    AgcDriver::GuestMemory::Read(surface.Address(), stored);
    const AgcDriver::Graphics::ColorTargetLayout layout(Width, resource.height, AgcDriver::Graphics::ColorTileMode::Standard64KB);
    bool older = true;
    bool newer = true;
    for (std::uint32_t texel = 0; texel < Width * resource.height; ++texel) {
        const auto at = layout.Offset(texel % Width, texel / Width);
        const bool held = std::memcmp(stored.data() + at, (at / UnitBytes == newerUnit ? firstTexels : secondTexels).data() + at, 4) == 0;
        (at / UnitBytes == newerUnit ? newer : older) &= held;
    }
    std::printf("overlapping pending images, each newer in one unit, %u rows of the last one unused, %s: the units hold the newest results: %s, %s\n", unusedRows, together ? "one flush of both" : "one of the two stored", older ? "yes" : "no", newer ? "yes" : "no");
    Require(older && newer, "overlapping pending images: two images that are each newer in one unit left older results in guest memory");
    Require(DroppedResults() == dropped, "overlapping pending images: results that a newer image replaced count as dropped for the guest");
}

struct QueuedRead {
    const char* name;
    bool readerStores;
    bool laterUnit;
    bool endsDuringStore;
    bool acrossBlocks = false;
    bool endsBetweenBlocks = false;
    std::uint32_t olderRows = 0;
};

std::atomic<bool> queuedReadOpen{false};

void EndQueuedRead(std::uint64_t, std::size_t) {
    queuedReadOpen.store(true, std::memory_order_release);
    while (AgcDriver::DriverDetail::DrawPipeline::QueuedItems() != 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

void EndQueuedReadBetweenBlocks(std::uint64_t address, std::size_t bytes, bool stored) {
    if (stored) EndQueuedRead(address, bytes);
}

struct QueuedReadEnd {
    ~QueuedReadEnd() { EndQueuedRead(0, 0); }
};

void StoreBeforeQueuedRead(GuestSurface& surface, AgcDriver::VulkanDevice& device, const QueuedRead& queued) {
    using AgcDriver::DriverDetail::DrawPipeline;
    const auto context = device.graphicsContext();
    const auto olderTexels = Texels(SurfaceBytes, 13);
    FillGuest(surface, 0, olderTexels);
    auto olderResource = StorageSurface(surface.Address(), 2u * Width);
    if (queued.olderRows != 0) olderResource.tileMode = TextureTileMode::kLinear;
    const auto older = StorageTexture::Create(context, *context.detiler, olderResource, 0);
    device.WaitIdle();
    const auto address = surface.Address() + UnitBytes;
    const auto newerOffset = queued.acrossBlocks ? std::size_t{0} : UnitBytes;
    const auto newerTexels = Texels(SurfaceBytes - newerOffset, 14);
    auto newerResource = StorageSurface(surface.Address() + newerOffset, queued.acrossBlocks ? 2u * Width : Width);
    if (queued.acrossBlocks) newerResource.tileMode = TextureTileMode::kLinear;
    Require(DescribeSurface(newerResource).guestBytes == newerTexels.size(), "overlapping pending images: the image behind a queued read has an unexpected size");
    FillGuest(surface, newerOffset, newerTexels);
    const auto newer = StorageTexture::Create(context, *context.detiler, newerResource, 0);
    device.WaitIdle();
    const auto guest = Texels(SurfaceBytes, 3);
    FillGuest(surface, 0, guest);
    queuedReadOpen.store(false, std::memory_order_release);
    std::vector<std::byte> read(UnitBytes);
    const QueuedReadEnd queuedReadEnd;
    auto& queue = DrawPipeline::Queue0();
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        if (queued.olderRows == 0) older->MarkWholeWritten();
        else Require(older->MarkDrawn(0, 1, {{0, 0}, {Width, queued.olderRows}}), "overlapping pending images: the image in front of a queued read does not track its rectangle");
    }
    queue.Enqueue([&] {
        while (!queuedReadOpen.load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (queued.readerStores) StorageTexture::FlushPending(address, UnitBytes);
        AgcDriver::GuestMemory::ReadCommittedUnsynced(address, read);
    }, {}, 0, {}, {{queued.endsBetweenBlocks ? surface.Address() : address, address + UnitBytes}});
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        newer->MarkWholeWritten();
        if (queued.laterUnit) older->MarkUnitsWritten({true, false});
        if (queued.endsBetweenBlocks) AgcDriver::GuestMemory::SetWriteChangedHookForTest(&EndQueuedReadBetweenBlocks);
        else if (queued.endsDuringStore) StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::Prepared, &EndQueuedRead);
        if (!queued.readerStores) older->WriteBack();
        StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::Prepared, nullptr);
        AgcDriver::GuestMemory::SetWriteChangedHookForTest(nullptr);
        Require(!queued.endsBetweenBlocks || queuedReadOpen.load(std::memory_order_acquire), "overlapping pending images: the store under a queued read did not take the CPU write-back path");
    }
    EndQueuedRead(address, UnitBytes);
    std::size_t wrong = 0;
    const auto olderEnd = queued.olderRows == 0 ? SurfaceBytes : std::size_t{Width} * queued.olderRows * 4u;
    for (std::size_t at = UnitBytes; at < SurfaceBytes; ++at) wrong += read[at - UnitBytes] != (at < olderEnd ? olderTexels : guest)[at] ? 1u : 0u;
    const bool held = newer->PendingOverlapsRange(address, UnitBytes);
    StorageTexture::FlushPending(surface.Address(), SurfaceBytes);
    std::vector<std::byte> stored(newerTexels.size());
    AgcDriver::GuestMemory::Read(surface.Address() + newerOffset, stored);
    std::size_t lost = 0;
    for (std::size_t at = 0; at < stored.size(); ++at) lost += stored[at] != newerTexels[at] ? 1u : 0u;
    std::printf("overlapping pending images, a queued read between two images, %s: %zu of %zu bytes it reads are not the older image's, %zu bytes do not hold the newer image at the end\n", queued.name, wrong, UnitBytes, lost);
    Require(lost == 0, "overlapping pending images: the older image replaced a newer one that a queued read had held back");
    if (queued.endsDuringStore) return;
    Require(held, "overlapping pending images: the newer image was stored before the queued read in front of it");
    Require(wrong == 0, "overlapping pending images: a newer image behind a queued read kept the older results from that read");
}

void StoreUnderTwoNewer(GuestSurface& surface, AgcDriver::VulkanDevice& device, bool queuedRead) {
    using AgcDriver::DriverDetail::DrawPipeline;
    constexpr std::uint32_t partlyHigh = Width - 8;
    const auto context = device.graphicsContext();
    const auto create = [&](std::uint32_t height, std::span<const std::byte> texels) {
        FillGuest(surface, 0, texels);
        auto texture = StorageTexture::Create(context, *context.detiler, StorageSurface(surface.Address(), height), 0);
        device.WaitIdle();
        return texture;
    };
    const auto wholeTexels = Texels(UnitBytes, 16);
    const auto partTexels = Texels(UnitBytes, 17);
    const auto oldest = create(Width, Texels(UnitBytes, 15));
    const auto whole = create(Width, wholeTexels);
    const auto part = create(partlyHigh, partTexels);
    FillGuest(surface, 0, Texels(UnitBytes, 3));
    queuedReadOpen.store(!queuedRead, std::memory_order_release);
    const QueuedReadEnd queuedReadEnd;
    if (queuedRead) {
        DrawPipeline::Queue0().Enqueue([] {
            while (!queuedReadOpen.load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }, {}, 0, {}, {{surface.Address(), surface.Address() + UnitBytes}});
    }
    const auto dropped = DroppedResults();
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        for (const auto& image : {oldest, whole, part}) image->MarkWholeWritten();
        oldest->WriteBack();
    }
    EndQueuedRead(surface.Address(), UnitBytes);
    StorageTexture::FlushPending(surface.Address(), UnitBytes);
    std::vector<std::byte> stored(UnitBytes);
    AgcDriver::GuestMemory::Read(surface.Address(), stored);
    auto expected = wholeTexels;
    const AgcDriver::Graphics::ColorTargetLayout layout(Width, partlyHigh, AgcDriver::Graphics::ColorTileMode::Standard64KB);
    for (std::uint32_t texel = 0; texel < Width * partlyHigh; ++texel) {
        const auto at = layout.Offset(texel % Width, texel / Width);
        std::memcpy(expected.data() + at, partTexels.data() + at, 4);
    }
    std::size_t wrong = 0;
    for (std::size_t at = 0; at < UnitBytes; ++at) wrong += stored[at] != expected[at] ? 1u : 0u;
    std::printf("overlapping pending images, two newer ones over the stored one%s: %zu of %zu bytes do not hold the newest results\n", queuedRead ? ", behind a queued read" : "", wrong, UnitBytes);
    Require(wrong == 0, "overlapping pending images: the store of the oldest of three images lost results of the newer ones");
    Require(DroppedResults() == dropped, "overlapping pending images: results that two newer images replaced count as dropped for the guest");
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

void StoreBesideGuestWrite(GuestSurface& surface, const AgcDriver::Graphics::Context& context, bool overlapped, bool beforeSnapshot) {
    const auto step = beforeSnapshot ? StorageTexture::StoreStep::Prepared : StorageTexture::StoreStep::RoundTrip;
    const auto* when = beforeSnapshot ? "before" : "after";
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
    hookBegin.store(surface.Address() + imageBytes, std::memory_order_relaxed);
    hookEnd.store(surface.Address() + pageEnd, std::memory_order_relaxed);
    hookCalls.store(0, std::memory_order_relaxed);
    StorageTexture::SetStoreHookForTest(step, &GuestWritesDuringRoundTrip);
    image->WriteBack();
    StorageTexture::SetStoreHookForTest(step, nullptr);
    Require(hookCalls.load(std::memory_order_relaxed) != 0, "overlapping pending images: the store beside a guest write did not reach its snapshot");
    std::vector<std::byte> stored(pageEnd);
    AgcDriver::GuestMemory::Read(surface.Address(), stored);
    std::size_t missing = 0;
    for (std::size_t at = 0; at < imageBytes; ++at) missing += stored[at] != texels[at] ? 1u : 0u;
    const auto lost = CountNot(std::span<const std::byte>(stored).subspan(imageBytes), GuestPattern);
    std::printf("overlapping pending images, a guest write to 0x%zx bytes behind a 0x%zx-byte image%s %s its snapshot: %zu image bytes are missing and %zu written bytes were lost\n", pageEnd - imageBytes, imageBytes, overlapped ? " over an older one" : "", when, missing, lost);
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
    StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::Prepared, &RewatchForStore);
    image->WriteBack();
    StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::Prepared, nullptr);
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

void StoreBetweenRows(GuestSurface& surface, const AgcDriver::Graphics::Context& context) {
    constexpr std::uint64_t page = 0x1000;
    constexpr std::size_t rowBytes = 400;
    constexpr std::size_t pitchBytes = 512;
    const auto create = [&](const GuestTextureResource& resource, std::uint32_t seed) {
        FillGuest(surface, 0, Texels(SurfaceBytes, seed));
        return StorageTexture::Create(context, *context.detiler, resource, 0);
    };
    const auto older = create(StorageSurface(surface.Address(), 2u * Width), 18);
    auto resource = StorageSurface(surface.Address(), Height);
    resource.width = rowBytes / 4u;
    resource.tileMode = TextureTileMode::kLinear;
    Require(DescribeSurface(resource).guestBytes == pitchBytes * Height, "overlapping pending images: the image with gaps between its rows has an unexpected size");
    const auto newer = create(resource, 19);
    const auto guest = Texels(SurfaceBytes, 3);
    FillGuest(surface, 0, guest);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    older->MarkWholeWritten();
    newer->MarkWholeWritten();
    hookCalls.store(0, std::memory_order_relaxed);
    hookBegin.store(surface.Address() + page, std::memory_order_relaxed);
    AgcDriver::GuestMemory::SetWriteChangedHookForTest(&GuestWritesPieceOfPage);
    older->WriteBack();
    AgcDriver::GuestMemory::SetWriteChangedHookForTest(nullptr);
    Require(hookCalls.load(std::memory_order_relaxed) != 0, "overlapping pending images: the guest did not write between two rows");
    StorageTexture::FlushPending(surface.Address(), SurfaceBytes);
    std::vector<std::byte> stored(page);
    AgcDriver::GuestMemory::Read(surface.Address() + page, stored);
    const auto lost = CountNot(std::span<const std::byte>(stored).subspan(rowBytes, pitchBytes - rowBytes), GuestPattern);
    std::size_t replaced = 0;
    for (auto at = pitchBytes; at < page; ++at) replaced += at % pitchBytes >= rowBytes && stored[at] != guest[page + at] ? 1u : 0u;
    std::printf("overlapping pending images, a guest write between two rows of a newer image: %zu of its %zu bytes are lost and %zu bytes between the later rows of its page changed\n", lost, pitchBytes - rowBytes, replaced);
    Require(lost == 0, "overlapping pending images: a store between the rows of a newer image overwrote a guest write");
    Require(replaced == 0, "overlapping pending images: the older image was stored into a page after the guest had changed an earlier part of it");
}

void StoreDrawnRectangleOutsideWatch(GuestSurface& surface, const AgcDriver::Graphics::Context& context) {
    constexpr std::size_t pitch = Width * 4u;
    constexpr std::uint32_t rows = 16;
    constexpr float drawnValue = 2.0f;
    auto resource = StorageSurface(surface.Address(), Height);
    resource.tileMode = TextureTileMode::kLinear;
    auto expected = Texels(SurfaceBytes, 18);
    FillGuest(surface, 0, expected);
    const auto image = StorageTexture::Create(context, *context.detiler, resource, 0);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    AgcDriver::Graphics::CommandBatch batch(context);
    const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    const VkClearColorValue color{{drawnValue, 0.0f, 0.0f, 1.0f}};
    context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(batch.Handle(), image->Image(), VK_IMAGE_LAYOUT_GENERAL, &color, 1, &range);
    batch.SubmitAndWait();
    for (std::size_t texel = 0; texel < std::size_t{Width} * rows; ++texel) {
        if (texel % Width != 0 && texel % Width != Width - 1u) std::memcpy(expected.data() + texel * 4u, &drawnValue, 4);
    }
    Require(image->MarkDrawn(0, 1, {{1, 0}, {Width - 2u, rows}}), "overlapping pending images: the drawn image does not track its rectangle");
    AgcDriver::GuestMemory::Unwatch(surface.Address(), SurfaceBytes);
    Require(!AgcDriver::GuestMemory::Watched(surface.Address(), SurfaceBytes), "overlapping pending images: the surface is still write-watched");
    hookBegin.store(surface.Address() + 3u * pitch, std::memory_order_relaxed);
    hookEnd.store(surface.Address() + 3u * pitch + 4u, std::memory_order_relaxed);
    hookCalls.store(0, std::memory_order_relaxed);
    StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::Prepared, &GuestWritesDuringRoundTrip);
    image->WriteBack();
    StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::Prepared, nullptr);
    Require(hookCalls.load(std::memory_order_relaxed) == 1, "overlapping pending images: the store of a drawn rectangle outside the write watch did not reach its hook");
    std::fill_n(expected.begin() + static_cast<std::ptrdiff_t>(3u * pitch), 4, std::byte{GuestPattern});
    std::vector<std::byte> stored(SurfaceBytes);
    AgcDriver::GuestMemory::Read(surface.Address(), stored);
    std::size_t wrong = 0;
    for (std::size_t at = 0; at < SurfaceBytes; ++at) wrong += stored[at] != expected[at] ? 1u : 0u;
    const bool reused = image->Refresh();
    std::printf("overlapping pending images, a guest write beside a drawn rectangle outside the write watch: %zu bytes are wrong, the next refresh reused the image: %s\n", wrong, reused ? "yes" : "no");
    Require(wrong == 0, "overlapping pending images: a guest write beside a drawn rectangle kept its results out of guest memory");
    Require(!reused, "overlapping pending images: the drawn image counted a guest write beside its rectangle as already in it");
}

void ClearLayerBesideOlderImage(GuestSurface& surface, const AgcDriver::Graphics::Context& context) {
    constexpr float olderValue = 2.0f;
    constexpr float clearedValue = 4.0f;
    FillGuest(surface, 0, Texels(SurfaceBytes, 15));
    auto layers = StorageSurface(surface.Address(), Width);
    layers.dimension = TextureDimension::k2DArray;
    layers.depthOrLastArray = 1;
    const auto layered = StorageTexture::Create(context, *context.detiler, layers, 0);
    const auto older = StorageTexture::Create(context, *context.detiler, StorageSurface(surface.Address() + UnitBytes, Width), 0);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    static_cast<void>(WriteEveryTexel(context, *older, UnitBytes, olderValue));
    layered->MarkDirty();
    {
        AgcDriver::Graphics::Recorder recorder(context);
        recorder.Activate();
        std::array<std::uint32_t, 4> pattern{};
        for (auto& word : pattern) std::memcpy(&word, &clearedValue, sizeof(word));
        const char* refusal = nullptr;
        Require(layered->FillClear(pattern, 0, refusal), refusal != nullptr ? refusal : "a clear of one layer beside an older image was refused");
        recorder.Sync();
    }
    StorageTexture::FlushPending(surface.Address(), SurfaceBytes);
    std::vector<float> stored(SurfaceBytes / sizeof(float));
    AgcDriver::GuestMemory::Read(surface.Address(), std::as_writable_bytes(std::span(stored)));
    const auto cleared = std::ranges::count(std::span<const float>(stored).first(UnitBytes / sizeof(float)), clearedValue);
    const auto kept = std::ranges::count(std::span<const float>(stored).subspan(UnitBytes / sizeof(float)), olderValue);
    std::printf("overlapping pending images, a clear of one layer beside an older image: %td cleared texels and %td of the older image's, of %zu each\n", cleared, kept, UnitBytes / sizeof(float));
    Require(std::cmp_equal(cleared, UnitBytes / sizeof(float)) && std::cmp_equal(kept, UnitBytes / sizeof(float)), "overlapping pending images: a clear of one layer cost an older image its results under another layer");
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
        PendingPair{.name = "an older image over a whole unit", .innerOffset = UnitBytes, .innerExtent = Width, .innerMode = whole},
        PendingPair{.name = "an older image over a whole unit, stored at eviction", .innerOffset = UnitBytes, .innerExtent = Width, .innerMode = whole, .evicted = true},
        PendingPair{.name = "an older image over a page", .innerOffset = UnitBytes + 0x3000, .innerExtent = 32, .innerMode = small},
        PendingPair{.name = "an older image over a unit with saved guest bytes", .innerOffset = UnitBytes, .innerExtent = Width, .innerMode = whole, .outerSaved = true},
        PendingPair{.name = "an older image over a unit with saved guest bytes, stored at eviction", .innerOffset = UnitBytes, .innerExtent = Width, .innerMode = whole, .outerSaved = true, .evicted = true},
        PendingPair{.name = "a newer image over a whole unit", .innerOffset = UnitBytes, .innerExtent = Width, .innerMode = whole, .innerNewer = true},
        PendingPair{.name = "a newer image over a page", .innerOffset = UnitBytes + 0x3000, .innerExtent = 32, .innerMode = small, .innerNewer = true},
        PendingPair{.name = "a newer image over a page, stored at eviction", .innerOffset = UnitBytes + 0x3000, .innerExtent = 32, .innerMode = small, .innerNewer = true, .evicted = true},
        PendingPair{.name = "a newer image over a page of a unit with saved guest bytes", .innerOffset = UnitBytes + 0x3000, .innerExtent = 32, .innerMode = small, .innerNewer = true, .outerSaved = true},
        PendingPair{.name = "a newer image that leaves 4 KiB of its unit unused", .innerOffset = UnitBytes, .innerExtent = Width, .innerMode = whole, .innerNewer = true, .unusedRows = 8},
        PendingPair{.name = "a newer image that leaves 4 KiB of its unit unused, stored at eviction", .innerOffset = UnitBytes, .innerExtent = Width, .innerMode = whole, .innerNewer = true, .evicted = true, .unusedRows = 8},
        PendingPair{.name = "a newer image that leaves 4 KiB of a unit with saved guest bytes unused", .innerOffset = UnitBytes, .innerExtent = Width, .innerMode = whole, .innerNewer = true, .outerSaved = true, .unusedRows = 8},
        PendingPair{.name = "a newer image that leaves 1 KiB of its page unused", .innerOffset = UnitBytes + 0x3000, .innerExtent = 32, .innerMode = small, .innerNewer = true, .unusedRows = 8},
        PendingPair{.name = "a newer image with saved guest bytes that leaves 4 KiB of its unit unused", .innerOffset = UnitBytes, .innerExtent = Width, .innerMode = whole, .innerNewer = true, .unusedRows = 8, .innerSaved = true},
        PendingPair{.name = "a newer image that leaves 4 KiB of its unit unused, over a guest write", .innerOffset = UnitBytes, .innerExtent = Width, .innerMode = whole, .innerNewer = true, .unusedRows = 8, .guestWroteBefore = true},
        PendingPair{.name = "a newer image that leaves a part of two of its tile blocks unused, over a guest write", .innerOffset = UnitBytes, .innerExtent = 64, .innerMode = small, .innerNewer = true, .unusedRows = 8, .guestWroteBefore = true, .guestAt = 0},
        PendingPair{.name = "a newer image that leaves 4 KiB of its unit unused and a guest write behind the older one's bytes", .innerOffset = UnitBytes, .innerExtent = Width, .innerMode = whole, .innerNewer = true, .guestWrites = true, .unusedRows = 8},
        PendingPair{.name = "a newer image that leaves 4 KiB of its unit unused and a guest write during the older one's GPU copy", .innerOffset = UnitBytes, .innerExtent = Width, .innerMode = whole, .innerNewer = true, .guestWrites = true, .unusedRows = 8, .guestWritesInCopy = true},
        PendingPair{.name = "an older image that leaves 4 KiB of its unit unused", .innerOffset = UnitBytes, .innerExtent = Width, .innerMode = whole, .unusedRows = 8},
        PendingPair{.name = "an older image over a whole unit with a guest write behind the stored bytes", .innerOffset = UnitBytes, .innerExtent = Width, .innerMode = whole, .guestWrites = true},
        PendingPair{.name = "an older image over a unit with saved guest bytes and a guest write behind the stored bytes", .innerOffset = UnitBytes, .innerExtent = Width, .innerMode = whole, .outerSaved = true, .guestWrites = true},
        PendingPair{.name = "an older image over a unit with saved guest bytes and a guest write behind the older one's bytes", .innerOffset = UnitBytes, .innerExtent = Width, .innerMode = whole, .outerSaved = true, .guestWrites = true, .guestInOlderStore = true},
    };
    if (!imported) {
        for (const auto& queued : {QueuedRead{"stored by the read", true, false, false}, QueuedRead{"stored ahead of it", false, false, false}, QueuedRead{"stored ahead of it after a later write to another unit", false, true, false}, QueuedRead{"stored while it ends", false, false, true}, QueuedRead{"stored ahead of it over a part of the newer image", false, false, false, true}, QueuedRead{"stored ahead of it by a drawn rectangle", false, false, false, false, false, Width + 8u}, QueuedRead{"stored while it ends between two blocks", false, false, true, true, true}}) {
            StoreBeforeQueuedRead(surface, *device, queued);
            device->WaitIdle();
        }
        for (const bool queuedRead : {false, true}) {
            StoreUnderTwoNewer(surface, *device, queuedRead);
            device->WaitIdle();
        }
        for (const bool together : {false, true}) {
            for (const auto& pair : pairs) {
                if (together && pair.evicted) continue;
                StoreOverlappingPair(surface, *device, pair, together);
                device->WaitIdle();
            }
            for (const auto unusedRows : {0u, 8u}) {
                StoreMixedUnits(surface, *device, together, unusedRows);
                device->WaitIdle();
            }
        }
        for (const bool beforeSnapshot : {false, true}) {
            for (const bool overlapped : {false, true}) {
                StoreBesideGuestWrite(surface, device->graphicsContext(), overlapped, beforeSnapshot);
                device->WaitIdle();
            }
        }
        StoreDrawnRectangle(surface, device->graphicsContext());
        device->WaitIdle();
        StoreBetweenRows(surface, device->graphicsContext());
        device->WaitIdle();
        ClearLayerBesideOlderImage(surface, device->graphicsContext());
        device->WaitIdle();
    }
    StoreBesideNeighbor(surface, *device);
    device->WaitIdle();
    if (!imported && AgcDriver::GuestMemory::RewatchSupported()) {
        StoreAcrossRewatch(surface, device->graphicsContext());
        device->WaitIdle();
    }
    if (!imported) StoreDrawnRectangleOutsideWatch(surface, device->graphicsContext());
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
        StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, &GuestWritesDuringRoundTrip);
        IdleStore();
        StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, nullptr);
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
        const auto dropped = DroppedResults();
        StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::Prepared, &GuestWritesDuringRoundTrip);
        IdleStore();
        StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::Prepared, nullptr);
        Require(DroppedResults() - dropped == 1, "idle store guest writes: the results in a page the guest wrote after the store was prepared were dropped without a count");
        Require(hookCalls.load(std::memory_order_relaxed) != 0, "idle store guest writes: the idle store did not reach its prepared store");
        std::vector<std::byte> decided(0x1000);
        AgcDriver::GuestMemory::Read(unitBegin, decided);
        const auto decidedLost = CountNot(decided, GuestPattern);
        std::printf("idle store guest writes: %zu of %zu bytes the guest wrote after the store was prepared were overwritten\n", decidedLost, decided.size());
        Require(decidedLost == 0, "idle store guest writes: the idle store overwrote bytes the guest wrote after it was prepared");
        RequireRefreshUploads(surface, "after the store was prepared", "idle store guest writes: the image counted a guest write made after the store was prepared as already in it");

        ReuseAsHeap(surface, produced, true, DuringRoundTrip);
        ReuseAsHeap(surface, produced, true, BeforeBytes);
        hookBegin.store(unitBegin + 0x2000, std::memory_order_relaxed);
        ReuseAsHeap(surface, produced, true, BetweenBytes);
        hookBegin.store(surface.Address() + UnitBytes, std::memory_order_relaxed);
        ReuseAsHeap(surface, produced, true, BetweenBlocks);
        ClearZeroesBetweenBlocks(surface, produced);
        hookBegin.store(unitBegin, std::memory_order_relaxed);
        WriteTwiceAroundSnapshot(surface, produced);
        WriteIntoUnchangedUnit(surface, produced);
        for (const bool beforeDispatch : {false, true}) {
            StoreBesideReadOnlyMemory(surface, produced, {"a page", UnitBytes + 0x3000, 0x1000, beforeDispatch});
            StoreBesideReadOnlyMemory(surface, produced, {"a unit", UnitBytes, UnitBytes, beforeDispatch});
        }
        WriteBesideImageBeforeSnapshot(surface, {"", 0, 0});
        WriteBesideImageBeforeSnapshot(surface, {" and to the page before its last", 0x1000, GuestPattern});
        WriteBesideImageBeforeSnapshot(surface, {" and of the old value to a page of its first unit", UnitBytes, 0});

        Produce(surface);
        hookCalls.store(0, std::memory_order_relaxed);
        hookBegin.store(unitBegin, std::memory_order_relaxed);
        hookEnd.store(unitBegin + 0x1000, std::memory_order_relaxed);
        storeHookPoint.store(0, std::memory_order_relaxed);
        AgcDriver::GuestMemory::SetWriteChangedHookForTest(&GuestWritesDuringStore);
        IdleStore();
        AgcDriver::GuestMemory::SetWriteChangedHookForTest(nullptr);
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
        AgcDriver::GuestMemory::SetWriteChangedHookForTest(&GuestWritesDuringStore);
        IdleStore();
        AgcDriver::GuestMemory::SetWriteChangedHookForTest(nullptr);
        Require(hookCalls.load(std::memory_order_relaxed) == 1, "idle store guest writes: the idle store did not finish the unit's checked store");
        std::vector<std::byte> afterStore(0x1000);
        AgcDriver::GuestMemory::Read(unitBegin, afterStore);
        Require(CountNot(afterStore, GuestPattern) == 0, "idle store guest writes: a guest write right after the unit's store did not survive it");
        RequireRefreshUploads(surface, "inside the unit's store", "idle store guest writes: the image counted a guest write made inside the unit's store as already in it");

        Produce(surface);
        hookCalls.store(0, std::memory_order_relaxed);
        hookBegin.store(unitBegin, std::memory_order_relaxed);
        hookEnd.store(unitBegin + 0x1000, std::memory_order_relaxed);
        StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::Stored, &GuestWritesDuringRoundTrip);
        IdleStore();
        StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::Stored, nullptr);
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
        StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, &GuestWritesBehindALateRead);
        IdleStore();
        if (lateReadThread.joinable()) lateReadThread.join();
        StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, nullptr);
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
        StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, &GuestWritesDuringRoundTrip);
        IdleStore();
        StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, nullptr);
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

        KeepHalfNewWord(surface, Tiled, true, false);
        KeepHalfNewWord(surface, Linear, true, true);
        if (std::getenv("APS5_NO_HOST_IMPORT") != nullptr) {
            hookBegin.store(unitBegin, std::memory_order_relaxed);
            ReuseAsHeap(surface, produced, false, DuringRoundTrip);
            ReuseAsHeap(surface, produced, false, BeforeBytes);
            ReuseAsHeap(surface, produced, false, AfterBytes);
            KeepHalfNewWord(surface, Tiled, false, false);
            KeepHalfNewWord(surface, Linear, false, true);
        }

        AgcDriverShutdown_nid_postfix();
        std::puts("idle store guest write tests passed");
        return 0;
    } catch (const std::exception& error) {
        if (lateReadThread.joinable()) lateReadThread.join();
        AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(nullptr);
        StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::Prepared, nullptr);
        StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, nullptr);
        StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::Stored, nullptr);
        StorageTexture::SetRefreshUnchangedHookForTest(nullptr);
        AgcDriver::GuestMemory::SetWriteChangedHookForTest(nullptr);
        std::cerr << error.what() << "\n";
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
