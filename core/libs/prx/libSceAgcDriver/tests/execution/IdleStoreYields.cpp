#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <new>
#include <iostream>
#include <mutex>
#include <thread>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
constexpr std::uint32_t Threads = 8;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t TileR64KBX = 0x1b;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Untouched = 0xdeadbeefu;
constexpr std::uint32_t Stored = 0x12345678u;
constexpr std::uint32_t FarRow = 1000;
constexpr std::uint64_t Piece = 4u << 20u;
alignas(4) std::atomic<std::uint32_t> betweenImagesHold{0};
alignas(4) std::atomic<std::uint32_t> withinAnImageHold{0};
alignas(4) std::atomic<std::uint32_t> mutexWaiterHold{0};
alignas(4) std::atomic<std::uint32_t> hookReadHold{0};
alignas(4) std::atomic<std::uint32_t> flushReadHold{0};
alignas(4) std::atomic<std::uint32_t> finderHold{0};
alignas(4) std::atomic<std::uint32_t> evictionFinderHold{0};
alignas(4) std::atomic<std::uint32_t> unrelatedFlushHold{0};
alignas(4) std::atomic<std::uint32_t> exceptedFlushHold{0};
alignas(4) std::atomic<std::uint32_t> listedReadHold{0};
alignas(4) std::atomic<std::uint32_t> clearReadHold{0};
alignas(4) std::atomic<std::uint32_t> pretestReadHold{0};
alignas(4) std::atomic<std::uint32_t> evictListedReadHold{0};
alignas(4) std::atomic<std::uint32_t> evictClearReadHold{0};
alignas(4) std::atomic<std::uint32_t> failedStoreHold{0};
alignas(4) std::atomic<std::uint32_t> failedEvictionHold{0};
alignas(4) std::atomic<std::uint32_t> failedPairHold{0};

alignas(256) constexpr std::array<std::uint32_t, 8> StoreRowZeroCode{
    0x7e040300, 0x7e060280, 0x7e0202ff, Stored, 0xf0200108, 0x00020102, 0xbf810000, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 8> StoreFarRowCode{
    0x7e040300, 0x7e0602ff, FarRow, 0x7e0202ff, Stored, 0xf0200108, 0x00020102, 0xbf810000,
};

std::uint64_t AddressOf(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

std::array<std::uint32_t, 8> TextureDescriptor(const std::uint32_t* texels, std::uint32_t width, std::uint32_t height) {
    const auto address = AddressOf(texels);
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32UInt << 20u) | (((width - 1u) & 3u) << 30u),
        ((width - 1u) >> 2u) | ((height - 1u) << 14u),
        0xfacu | (TileR64KBX << 20u) | (Type2D << 28u),
        0u,
        0u,
        0u,
        0u,
    };
}

struct Surface {
    std::uint32_t width;
    std::uint32_t height;
    std::vector<std::uint32_t> storage;
    std::uint32_t* texels = nullptr;
    std::size_t bytes = 0;

    Surface(std::uint32_t width, std::uint32_t height) : width(width), height(height) {
        const std::size_t reserve = static_cast<std::size_t>(width) * height * 4u + 0x20000u;
        storage.resize(reserve / 4u);
        texels = reinterpret_cast<std::uint32_t*>((reinterpret_cast<std::uintptr_t>(storage.data()) + 0xffffu) & ~std::uintptr_t{0xffffu});
        bytes = static_cast<std::size_t>(AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(Descriptor())).guestBytes);
        Require(AddressOf(texels) + bytes <= AddressOf(storage.data() + storage.size()), "idle yield fixture: a surface does not fit its storage");
        std::fill(texels, texels + bytes / 4u, Untouched);
    }

    std::array<std::uint32_t, 8> Descriptor() const { return TextureDescriptor(texels, width, height); }
    std::uint64_t Address() const { return AddressOf(texels); }
};

void AppendStore(std::vector<std::uint32_t>& words, const Surface& surface, const std::array<std::uint32_t, 8>& code) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto texture = surface.Descriptor();
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    const auto registers = [&](const std::uint32_t first, const std::span<const std::uint32_t> values) {
        words.push_back(0xc0007600u | (static_cast<std::uint32_t>(values.size()) << 16u));
        words.push_back(first);
        words.insert(words.end(), values.begin(), values.end());
    };
    const std::array<std::uint32_t, 3> shape{Threads, 1, 1};
    registers(0x207, shape);
    const auto address = reinterpret_cast<std::uintptr_t>(code.data());
    const std::array<std::uint32_t, 2> program{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>(address >> 40u)};
    registers(0x20c, program);
    const std::array<std::uint32_t, 1> resource{static_cast<std::uint32_t>(userData.size()) << 1u};
    registers(0x213, resource);
    registers(0x240, userData);
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, 0x41u});
}

bool Pending(std::uint64_t begin, std::uint64_t end) {
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{begin, end}}};
    return AgcDriver::Graphics::StorageTexture::AnyPendingOverlaps(range);
}

bool Contains(std::uint64_t begin, std::uint64_t end) {
    std::vector<std::byte> copy(static_cast<std::size_t>(end - begin));
    AgcDriver::GuestMemory::Read(begin, copy);
    const volatile std::uint32_t* words = reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(begin));
    for (std::size_t index = 0; index < copy.size() / 4u; ++index) {
        if (words[index] == Stored) return true;
    }
    return false;
}

class QueueHold {
public:
    explicit QueueHold(std::atomic<std::uint32_t>& label) : label(label) {}
    ~QueueHold() { Release(); }
    QueueHold(const QueueHold&) = delete;
    QueueHold& operator=(const QueueHold&) = delete;

    void Append(std::vector<std::uint32_t>& words) const {
        const auto address = AddressOf(&label);
        words.insert(words.end(), {0xc0053c00u, 0x13u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), 1u, 0xffffffffu, 0x19u});
    }

    bool Reached() const {
        std::array<AgcDriver::AwaitedWait, 16> waits{};
        const auto count = AgcDriverAwaitedWaits_nid_postfix(waits.data(), waits.size());
        return std::ranges::any_of(std::span(waits.data(), count), [&](const AgcDriver::AwaitedWait& wait) { return wait.address == AddressOf(&label); });
    }

    void Release() { label.store(1, std::memory_order_release); }

private:
    std::atomic<std::uint32_t>& label;
};

void SubmitAndWaitHeld(std::vector<std::uint32_t>& words, const QueueHold& hold) {
    hold.Append(words);
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!hold.Reached() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::microseconds(200));
    Require(hold.Reached(), "idle yield fixture: the queue did not reach the wait after the dispatches");
    Require(AgcDriver::Graphics::StorageTexture::AnyPending(), "idle yield fixture did not observe pending storage results");
}

struct Registered {
    std::vector<const Surface*> surfaces;

    explicit Registered(std::vector<const Surface*> list) : surfaces(std::move(list)) {
        GuestAllocations::Mutation mutation;
        for (const auto* surface : surfaces) mutation.Add(surface->texels, surface->bytes, true, true, true);
    }
    ~Registered() {
        try {
            AgcDriver::Graphics::StorageTexture::FlushAllPending("idle yield fixture");
            GuestAllocations::Mutation mutation;
            for (const auto* surface : surfaces) mutation.Remove(surface->texels);
        } catch (...) {}
    }
};

void StopsBetweenImages() {
    Surface first(256, 256);
    Surface second(256, 256);
    Registered registered({&first, &second});
    std::vector<std::uint32_t> words;
    AppendStore(words, first, StoreRowZeroCode);
    AppendStore(words, second, StoreRowZeroCode);
    QueueHold hold(betweenImagesHold);
    SubmitAndWaitHeld(words, hold);
    const auto pending = [](const Surface& surface) { return Pending(surface.Address(), surface.Address() + surface.bytes); };
    {
        std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
        hold.Release();
        Require(pending(first) && pending(second), "the queue-idle store ran before the fixture could take the GPU mutex");
        std::size_t checks = 0;
        const bool finished = AgcDriver::Graphics::StorageTexture::FlushAllPendingUntil("idle", [&] { return checks++ != 0; });
        Require(!finished, "a store asked to stop after one image reported that every image was stored");
        Require(pending(first) != pending(second), "a store asked to stop after one image did not store exactly one of the two pending images");
        Require(AgcDriver::Graphics::StorageTexture::FlushAllPendingUntil("idle", [] { return false; }), "a store that was never asked to stop reported unstored images");
        Require(!pending(first) && !pending(second), "the store after the stopped one left an image pending");
    }
    Require(Contains(first.Address(), first.Address() + first.bytes) && Contains(second.Address(), second.Address() + second.bytes), "the two stores did not bring both results to guest memory");
}

void StopsWithinAnImage() {
    Surface surface(2048, 1024);
    Require(surface.bytes > Piece, "idle yield fixture: the large surface is not larger than one stored piece");
    Registered registered({&surface});
    std::vector<std::uint32_t> words;
    AppendStore(words, surface, StoreRowZeroCode);
    AppendStore(words, surface, StoreFarRowCode);
    QueueHold hold(withinAnImageHold);
    SubmitAndWaitHeld(words, hold);
    const auto begin = surface.Address();
    const auto split = begin + Piece;
    const auto end = begin + surface.bytes;
    {
        std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
        hold.Release();
        Require(Pending(begin, end), "the large image has no pending results");
        std::size_t checks = 0;
        const bool finished = AgcDriver::Graphics::StorageTexture::FlushAllPendingUntil("idle", [&] { return checks++ != 0; });
        Require(!finished, "a store asked to stop after one piece reported that the large image was stored");
        Require(!AgcDriver::Graphics::StorageTexture::FlushPending(begin, static_cast<std::size_t>(Piece), nullptr, "idle yield fixture"), "a store asked to stop after one piece left results pending in the first piece");
        Require(AgcDriver::Graphics::StorageTexture::FlushPending(split, static_cast<std::size_t>(end - split), nullptr, "idle yield fixture"), "a store asked to stop after one piece stored the rest of the large image as well");
        Require(!Pending(begin, end), "storing the rest of the large image left it pending");
    }
    Require(Contains(begin, split) && Contains(split, end), "the two stores did not bring both rows of the large image to guest memory");
}

void StopsForMutexWaiter() {
    Surface first(256, 256);
    Surface second(256, 256);
    Registered registered({&first, &second});
    std::vector<std::uint32_t> words;
    AppendStore(words, first, StoreRowZeroCode);
    AppendStore(words, second, StoreRowZeroCode);
    QueueHold hold(mutexWaiterHold);
    SubmitAndWaitHeld(words, hold);
    const auto pending = [](const Surface& surface) { return Pending(surface.Address(), surface.Address() + surface.bytes); };
    auto& mutex = AgcDriver::GuestMemory::GpuMutex();
    std::thread waiter;
    {
        std::lock_guard gpuLock(mutex);
        hold.Release();
        Require(pending(first) && pending(second), "the queue-idle store ran before the fixture could take the GPU mutex");
        waiter = std::thread([&] { std::lock_guard lock(mutex); });
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (mutex.Waiters() == 0 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::microseconds(200));
        Require(mutex.Waiters() != 0, "the fixture thread blocked on the GPU mutex was not counted");
        const bool finished = AgcDriver::Graphics::StorageTexture::FlushAllPendingUntil("idle", AgcDriver::GuestMemory::YieldToGpuMutexWaiters([] { return false; }));
        Require(!finished, "an idle store with a thread blocked on the GPU mutex reported that every image was stored");
        Require(pending(first) != pending(second), "an idle store with a thread blocked on the GPU mutex did not stop after exactly one of the two pending images");
    }
    waiter.join();
    Require(AgcDriver::Graphics::StorageTexture::FlushAllPendingUntil("idle", AgcDriver::GuestMemory::YieldToGpuMutexWaiters([] { return false; })), "an idle store with no thread blocked on the GPU mutex stopped");
    Require(!pending(first) && !pending(second), "the idle store after the waiting thread had the mutex left an image pending");
    Require(Contains(first.Address(), first.Address() + first.bytes) && Contains(second.Address(), second.Address() + second.bytes), "the idle stores did not bring both results to guest memory");
}

struct HookGuard {
    HookGuard() = default;
    HookGuard(const HookGuard&) = delete;
    HookGuard& operator=(const HookGuard&) = delete;
    ~HookGuard() {
        AgcDriver::Graphics::StorageTexture::SetFlushingRangeHookForTest(nullptr);
        AgcDriver::Graphics::StorageTexture::SetFlushingCheckHookForTest(nullptr);
        AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(nullptr);
    }
};

thread_local std::atomic<bool>* blockedFlag = nullptr;

void NoteBlocked() {
    if (blockedFlag != nullptr) blockedFlag->store(true, std::memory_order_release);
}

bool WaitFor(const std::function<bool()>& reached, std::chrono::seconds limit) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (!reached() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::microseconds(200));
    return reached();
}

struct PieceReader {
    bool throughHook = false;
    std::uint64_t begin = 0;
    std::uint64_t split = 0;
    std::uint64_t end = 0;
    std::atomic<bool> started{false};
    std::atomic<bool> done{false};
    std::atomic<bool> sawStored{false};
    std::atomic<bool> restPending{true};
    std::atomic<bool> blocked{false};
    std::atomic<bool> rendezvousTimedOut{false};
    std::thread thread;
};

PieceReader* pieceReader = nullptr;

bool RawContains(std::uint64_t begin, std::uint64_t end) {
    const volatile std::uint32_t* words = reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(begin));
    for (std::size_t index = 0; index < (end - begin) / 4u; ++index) {
        if (words[index] == Stored) return true;
    }
    return false;
}

void StartReaderInsidePiece(std::uint64_t, std::size_t) {
    auto& reader = *pieceReader;
    if (reader.started.exchange(true, std::memory_order_acq_rel)) return;
    reader.thread = std::thread([&reader] {
        blockedFlag = &reader.blocked;
        const auto bytes = static_cast<std::size_t>(reader.end - reader.begin);
        if (reader.throughHook) AgcDriver::GuestMemory::FlushGpuWrites(reader.begin, bytes);
        else static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(reader.begin, bytes, nullptr, "idle yield fixture"));
        reader.restPending.store(Pending(reader.split, reader.end), std::memory_order_release);
        reader.sawStored.store(RawContains(reader.split, reader.end), std::memory_order_release);
        reader.done.store(true, std::memory_order_release);
    });
    if (!WaitFor([&] { return reader.blocked.load(std::memory_order_acquire) || reader.done.load(std::memory_order_acquire); }, std::chrono::seconds(10))) reader.rendezvousTimedOut.store(true, std::memory_order_release);
}

void ReadDuringIdlePieceStoresRest(bool throughHook, std::atomic<std::uint32_t>& label) {
    Surface surface(2048, 1024);
    Require(surface.bytes > Piece, "idle yield fixture: the large surface is not larger than one stored piece");
    Registered registered({&surface});
    std::vector<std::uint32_t> words;
    AppendStore(words, surface, StoreRowZeroCode);
    AppendStore(words, surface, StoreFarRowCode);
    QueueHold hold(label);
    SubmitAndWaitHeld(words, hold);
    PieceReader reader;
    reader.throughHook = throughHook;
    reader.begin = surface.Address();
    reader.split = reader.begin + Piece;
    reader.end = reader.begin + surface.bytes;
    pieceReader = &reader;
    bool finished = true;
    const HookGuard hooks;
    {
        std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
        hold.Release();
        Require(Pending(reader.begin, reader.end), "the large image has no pending results");
        AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(&NoteBlocked);
        AgcDriver::Graphics::StorageTexture::SetFlushingRangeHookForTest(&StartReaderInsidePiece);
        finished = AgcDriver::Graphics::StorageTexture::FlushAllPendingUntil("idle", AgcDriver::GuestMemory::YieldToGpuMutexWaiters([] { return false; }));
        AgcDriver::Graphics::StorageTexture::SetFlushingRangeHookForTest(nullptr);
    }
    Require(reader.started.load(std::memory_order_acquire), "the idle store of the large image never flushed a piece");
    reader.thread.join();
    AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(nullptr);
    pieceReader = nullptr;
    Require(!reader.rendezvousTimedOut.load(std::memory_order_acquire), "the read made inside the idle store's first piece never blocked on the GPU mutex");
    Require(reader.blocked.load(std::memory_order_acquire), "the read made inside the idle store's first piece did not block on the GPU mutex");
    Require(!finished, "the idle store did not yield to the read blocked behind its first piece");
    Require(!reader.restPending.load(std::memory_order_acquire), throughHook ? "a guest memory read that waited for the idle store's first piece left the rest of the image pending" : "a store that waited for the idle store's first piece left the rest of the image pending");
    Require(!throughHook || reader.sawStored.load(std::memory_order_acquire), "a guest memory read that waited for the idle store's first piece read the rest of the image without its results");
    Require(Contains(reader.split, reader.end), "the rest of the large image never reached guest memory");
}

void FinderSeesImageBehindBlockedFlush() {
    Surface surface(256, 256);
    Registered registered({&surface});
    std::vector<std::uint32_t> words;
    AppendStore(words, surface, StoreRowZeroCode);
    QueueHold hold(finderHold);
    SubmitAndWaitHeld(words, hold);
    const auto begin = surface.Address();
    const auto end = begin + surface.bytes;
    auto& mutex = AgcDriver::GuestMemory::GpuMutex();
    std::atomic<bool> stored{false};
    std::atomic<bool> flusherBlocked{false};
    std::thread flusher;
    bool blocked = false;
    bool found = false;
    const HookGuard hooks;
    {
        std::lock_guard gpuLock(mutex);
        hold.Release();
        Require(Pending(begin, end), "the image has no pending results");
        AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(&NoteBlocked);
        flusher = std::thread([&] {
            blockedFlag = &flusherBlocked;
            stored.store(AgcDriver::Graphics::StorageTexture::FlushPending(begin, static_cast<std::size_t>(end - begin), nullptr, "idle yield fixture"), std::memory_order_release);
        });
        blocked = WaitFor([&] { return flusherBlocked.load(std::memory_order_acquire); }, std::chrono::seconds(10));
        if (blocked) found = AgcDriver::Graphics::StorageTexture::FindPending(begin, surface.bytes) != nullptr;
    }
    flusher.join();
    AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(nullptr);
    Require(blocked, "the flushing thread never blocked on the GPU mutex");
    Require(found, "a flush waiting for the GPU mutex took the image out of the pending list before it held the mutex");
    Require(stored.load(std::memory_order_acquire) && !Pending(begin, end), "the flush behind the GPU mutex did not store the image");
}

void FinderSeesImageBehindBlockedEviction() {
    Surface surface(256, 256);
    Registered registered({&surface});
    std::vector<std::uint32_t> words;
    AppendStore(words, surface, StoreRowZeroCode);
    QueueHold hold(evictionFinderHold);
    SubmitAndWaitHeld(words, hold);
    const auto begin = surface.Address();
    const auto end = begin + surface.bytes;
    const auto image = AgcDriver::Graphics::StorageTexture::FindPending(begin, surface.bytes);
    Require(image != nullptr, "the image has no pending results");
    auto& mutex = AgcDriver::GuestMemory::GpuMutex();
    std::atomic<bool> evictorBlocked{false};
    std::jthread evictor;
    bool blocked = false;
    bool found = false;
    bool stored = false;
    const HookGuard hooks;
    {
        std::lock_guard gpuLock(mutex);
        hold.Release();
        Require(Pending(begin, end), "the image has no pending results");
        AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(&NoteBlocked);
        evictor = std::jthread([&] {
            blockedFlag = &evictorBlocked;
            image->Flush("idle yield fixture");
        });
        blocked = WaitFor([&] { return evictorBlocked.load(std::memory_order_acquire); }, std::chrono::seconds(10));
        if (blocked) {
            found = AgcDriver::Graphics::StorageTexture::FindPending(begin, surface.bytes) != nullptr;
            stored = AgcDriver::Graphics::StorageTexture::FlushPending(begin, static_cast<std::size_t>(end - begin), nullptr, "idle yield fixture") && !Pending(begin, end);
        }
    }
    evictor.join();
    AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(nullptr);
    Require(blocked, "the evicting thread never blocked on the GPU mutex");
    Require(found, "an eviction store waiting for the GPU mutex took the image out of the pending list before it held the mutex");
    Require(stored, "a flush under the GPU mutex did not store an image whose eviction store waited for the mutex");
    Require(!Pending(begin, end) && Contains(begin, end), "the image whose eviction store waited for the GPU mutex never reached guest memory");
}

struct UnrelatedFlush {
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    const AgcDriver::Graphics::StorageTexture* except = nullptr;
    std::atomic<bool> started{false};
    std::atomic<bool> rendezvousTimedOut{false};
    std::atomic<bool> blocked{false};
    std::atomic<bool> done{false};
    std::atomic<bool> stored{false};
    std::jthread thread;
};

UnrelatedFlush* unrelatedFlush = nullptr;

struct UnrelatedFlushHooks {
    UnrelatedFlushHooks() = default;
    UnrelatedFlushHooks(const UnrelatedFlushHooks&) = delete;
    UnrelatedFlushHooks& operator=(const UnrelatedFlushHooks&) = delete;
    ~UnrelatedFlushHooks() {
        AgcDriver::Graphics::StorageTexture::SetFlushingRangeHookForTest(nullptr);
        AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(nullptr);
        unrelatedFlush = nullptr;
    }
};

void FlushUnrelatedRangeWhileFlushing(std::uint64_t, std::size_t) {
    auto& other = *unrelatedFlush;
    if (other.started.exchange(true, std::memory_order_acq_rel)) return;
    other.thread = std::jthread([&other] {
        blockedFlag = &other.blocked;
        other.stored.store(AgcDriver::Graphics::StorageTexture::FlushPending(other.begin, static_cast<std::size_t>(other.end - other.begin), other.except, "idle yield fixture"), std::memory_order_release);
        other.done.store(true, std::memory_order_release);
    });
    if (!WaitFor([&] { return other.blocked.load(std::memory_order_acquire) || other.done.load(std::memory_order_acquire); }, std::chrono::seconds(10))) other.rendezvousTimedOut.store(true, std::memory_order_release);
}

void UnrelatedFlushSkipsStoreInFlight() {
    Surface surface(256, 256);
    Surface unrelated(256, 256);
    Registered registered({&surface, &unrelated});
    std::vector<std::uint32_t> words;
    AppendStore(words, surface, StoreRowZeroCode);
    QueueHold hold(unrelatedFlushHold);
    SubmitAndWaitHeld(words, hold);
    UnrelatedFlush other;
    other.begin = unrelated.Address();
    other.end = other.begin + unrelated.bytes;
    unrelatedFlush = &other;
    const UnrelatedFlushHooks hooks;
    const auto begin = surface.Address();
    const auto end = begin + surface.bytes;
    {
        std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
        hold.Release();
        Require(Pending(begin, end) && !Pending(other.begin, other.end), "the stored image is not the only one with pending results");
        AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(&NoteBlocked);
        AgcDriver::Graphics::StorageTexture::SetFlushingRangeHookForTest(&FlushUnrelatedRangeWhileFlushing);
        static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(begin, static_cast<std::size_t>(end - begin), nullptr, "idle yield fixture"));
        AgcDriver::Graphics::StorageTexture::SetFlushingRangeHookForTest(nullptr);
    }
    Require(other.started.load(std::memory_order_acquire), "the store of the image never reached its write-back");
    other.thread.join();
    Require(!other.rendezvousTimedOut.load(std::memory_order_acquire), "a flush of a range no image overlaps neither finished nor blocked on the GPU mutex");
    Require(!other.blocked.load(std::memory_order_acquire), "a flush of a range no image overlaps waited on the GPU mutex behind an unrelated store in flight");
    Require(other.done.load(std::memory_order_acquire) && !other.stored.load(std::memory_order_acquire), "a flush of a range no image overlaps stored something");
    Require(!Pending(begin, end) && Contains(begin, end), "the image stored beside the unrelated flush never reached guest memory");
}

void ExceptedFlushWaitsForStoreInFlight() {
    Surface surface(256, 256);
    Registered registered({&surface});
    std::vector<std::uint32_t> words;
    AppendStore(words, surface, StoreRowZeroCode);
    QueueHold hold(exceptedFlushHold);
    SubmitAndWaitHeld(words, hold);
    const auto begin = surface.Address();
    const auto end = begin + surface.bytes;
    const auto image = AgcDriver::Graphics::StorageTexture::FindPending(begin, surface.bytes);
    Require(image != nullptr, "the image has no pending results");
    UnrelatedFlush other;
    other.begin = begin;
    other.end = end;
    other.except = image.get();
    unrelatedFlush = &other;
    const UnrelatedFlushHooks hooks;
    {
        std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
        hold.Release();
        AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(&NoteBlocked);
        AgcDriver::Graphics::StorageTexture::SetFlushingRangeHookForTest(&FlushUnrelatedRangeWhileFlushing);
        static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(begin, static_cast<std::size_t>(end - begin), nullptr, "idle yield fixture"));
        AgcDriver::Graphics::StorageTexture::SetFlushingRangeHookForTest(nullptr);
    }
    Require(other.started.load(std::memory_order_acquire), "the store of the image never reached its write-back");
    other.thread.join();
    Require(!other.rendezvousTimedOut.load(std::memory_order_acquire), "a flush that excepts the image being stored neither finished nor blocked on the GPU mutex");
    Require(other.blocked.load(std::memory_order_acquire), "a flush that excepts an image did not wait for another thread's store of that image");
    Require(!Pending(begin, end) && Contains(begin, end), "the image stored beside the excepting flush never reached guest memory");
}

struct LateReader {
    bool indexWithoutImage = false;
    bool waitForBlock = false;
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    std::atomic<bool> started{false};
    std::atomic<bool> entered{false};
    std::atomic<bool> checking{false};
    std::atomic<bool> blocked{false};
    std::atomic<bool> holdTimedOut{false};
    std::atomic<bool> rendezvousTimedOut{false};
    std::atomic<bool> selected{false};
    std::atomic<bool> flushDone{false};
    std::atomic<bool>* release = &flushDone;
    std::atomic<bool> done{false};
    std::atomic<bool> restPending{true};
    std::atomic<bool> sawStored{false};
    std::thread thread;

    ~LateReader() {
        flushDone.store(true, std::memory_order_release);
        selected.store(true, std::memory_order_release);
        if (thread.joinable()) thread.join();
    }
};

LateReader* lateReader = nullptr;
thread_local bool onLateReader = false;

void HoldCheckWhileFlushing(std::uint64_t, std::size_t) {
    if (!onLateReader) return;
    auto& reader = *lateReader;
    if (reader.entered.exchange(true, std::memory_order_acq_rel)) return;
    const bool inFlight = !reader.flushDone.load(std::memory_order_acquire);
    reader.checking.store(true, std::memory_order_release);
    if (inFlight && !WaitFor([&] { return reader.release->load(std::memory_order_acquire); }, std::chrono::seconds(10))) reader.holdTimedOut.store(true, std::memory_order_release);
}

bool ReaderBlockedOrDone(const LateReader& reader) {
    return reader.blocked.load(std::memory_order_acquire) || reader.done.load(std::memory_order_acquire);
}

bool ReaderCheckingOrBlocked(const LateReader& reader) {
    return reader.checking.load(std::memory_order_acquire) || ReaderBlockedOrDone(reader);
}

void StartReaderWhileFlushing(std::uint64_t, std::size_t) {
    auto& reader = *lateReader;
    if (reader.started.exchange(true, std::memory_order_acq_rel)) return;
    if (reader.indexWithoutImage) static_cast<void>(Pending(reader.begin, reader.end));
    reader.thread = std::thread([&reader] {
        onLateReader = true;
        blockedFlag = &reader.blocked;
        AgcDriver::GuestMemory::FlushGpuWrites(reader.begin, static_cast<std::size_t>(reader.end - reader.begin));
        reader.restPending.store(Pending(reader.begin, reader.end), std::memory_order_release);
        reader.sawStored.store(RawContains(reader.begin, reader.end), std::memory_order_release);
        reader.done.store(true, std::memory_order_release);
    });
    if (!WaitFor([&] { return reader.waitForBlock ? ReaderBlockedOrDone(reader) : ReaderCheckingOrBlocked(reader); }, std::chrono::seconds(5))) reader.rendezvousTimedOut.store(true, std::memory_order_release);
}

void SelectBehindPretest(std::uint64_t, std::size_t) {
    auto& reader = *lateReader;
    if (reader.started.exchange(true, std::memory_order_acq_rel)) return;
    static_cast<void>(Pending(reader.begin, reader.end));
    reader.selected.store(true, std::memory_order_release);
    if (!WaitFor([&] { return ReaderBlockedOrDone(reader); }, std::chrono::seconds(5))) reader.rendezvousTimedOut.store(true, std::memory_order_release);
}

void SubmitLargeImage(const Surface& surface, QueueHold& hold) {
    Require(surface.bytes > Piece, "idle yield fixture: the large surface is not larger than one stored piece");
    std::vector<std::uint32_t> words;
    AppendStore(words, surface, StoreRowZeroCode);
    AppendStore(words, surface, StoreFarRowCode);
    SubmitAndWaitHeld(words, hold);
}

void ReadAsPieceStoreEndsStoresRest(bool indexWithoutImage, std::atomic<std::uint32_t>& label) {
    Surface surface(2048, 1024);
    Registered registered({&surface});
    QueueHold hold(label);
    SubmitLargeImage(surface, hold);
    LateReader reader;
    reader.indexWithoutImage = indexWithoutImage;
    reader.begin = surface.Address() + Piece;
    reader.end = surface.Address() + surface.bytes;
    lateReader = &reader;
    const HookGuard hooks;
    {
        std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
        Require(Pending(reader.begin, reader.end), "the large image has no pending results past its first piece");
        AgcDriver::Graphics::StorageTexture::SetFlushingRangeHookForTest(&StartReaderWhileFlushing);
        AgcDriver::Graphics::StorageTexture::SetFlushingCheckHookForTest(&HoldCheckWhileFlushing);
        AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(&NoteBlocked);
        static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(surface.Address(), static_cast<std::size_t>(Piece), nullptr, "idle yield fixture"));
        AgcDriver::Graphics::StorageTexture::SetFlushingRangeHookForTest(nullptr);
        reader.flushDone.store(true, std::memory_order_release);
    }
    Require(reader.started.load(std::memory_order_acquire), "the store of the first piece never selected the large image");
    reader.thread.join();
    AgcDriver::Graphics::StorageTexture::SetFlushingCheckHookForTest(nullptr);
    AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(nullptr);
    lateReader = nullptr;
    hold.Release();
    Require(!reader.rendezvousTimedOut.load(std::memory_order_acquire), "the read made while the first piece was stored never reached its check");
    Require(!reader.holdTimedOut.load(std::memory_order_acquire), "the store of the first piece did not finish while the read was held");
    Require(!reader.restPending.load(std::memory_order_acquire), indexWithoutImage ? "a read that found the registry clear while the first piece was stored left the rest of the image pending" : "a read that listed no image while the first piece was stored left the rest of the image pending");
    Require(reader.sawStored.load(std::memory_order_acquire), "a read made while the first piece was stored read the rest of the image without its results");
    Require(Contains(reader.begin, reader.end), "the rest of the large image never reached guest memory");
}

void FlushAfterPretestStoresRest() {
    Surface surface(2048, 1024);
    Registered registered({&surface});
    QueueHold hold(pretestReadHold);
    SubmitLargeImage(surface, hold);
    LateReader reader;
    reader.release = &reader.selected;
    reader.begin = surface.Address() + Piece;
    reader.end = surface.Address() + surface.bytes;
    lateReader = &reader;
    const HookGuard hooks;
    {
        std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
        Require(Pending(reader.begin, reader.end), "the large image has no pending results past its first piece");
        AgcDriver::Graphics::StorageTexture::SetFlushingCheckHookForTest(&HoldCheckWhileFlushing);
        AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(&NoteBlocked);
        reader.thread = std::thread([&reader] {
            onLateReader = true;
            blockedFlag = &reader.blocked;
            static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(reader.begin, static_cast<std::size_t>(reader.end - reader.begin), nullptr, "idle yield fixture"));
            reader.restPending.store(Pending(reader.begin, reader.end), std::memory_order_release);
            reader.done.store(true, std::memory_order_release);
        });
        Require(WaitFor([&] { return reader.checking.load(std::memory_order_acquire); }, std::chrono::seconds(5)), "the flush of the rest never reached its pretest");
        AgcDriver::Graphics::StorageTexture::SetFlushingRangeHookForTest(&SelectBehindPretest);
        static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(surface.Address(), static_cast<std::size_t>(Piece), nullptr, "idle yield fixture"));
        AgcDriver::Graphics::StorageTexture::SetFlushingRangeHookForTest(nullptr);
        reader.flushDone.store(true, std::memory_order_release);
    }
    Require(reader.started.load(std::memory_order_acquire), "the store of the first piece never selected the large image");
    reader.thread.join();
    AgcDriver::Graphics::StorageTexture::SetFlushingCheckHookForTest(nullptr);
    AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(nullptr);
    lateReader = nullptr;
    hold.Release();
    Require(!reader.rendezvousTimedOut.load(std::memory_order_acquire), "the store of the first piece never ran behind the held flush of the rest");
    Require(!reader.holdTimedOut.load(std::memory_order_acquire), "the store of the first piece never took the image while the flush of the rest was held");
    Require(!reader.restPending.load(std::memory_order_acquire), "a flush whose pretest ran before another flush took the image left the rest of the image pending");
    Require(Contains(reader.begin, reader.end), "the rest of the large image never reached guest memory");
}

void ReadDuringEvictionStoreSeesResults(bool indexWithoutImage, std::atomic<std::uint32_t>& label) {
    Surface surface(2048, 1024);
    Registered registered({&surface});
    QueueHold hold(label);
    SubmitLargeImage(surface, hold);
    LateReader reader;
    reader.indexWithoutImage = indexWithoutImage;
    reader.waitForBlock = true;
    reader.release = &reader.started;
    reader.begin = surface.Address();
    reader.end = surface.Address() + surface.bytes;
    lateReader = &reader;
    const HookGuard hooks;
    {
        std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
        const auto image = AgcDriver::Graphics::StorageTexture::FindPending(reader.begin, surface.bytes);
        Require(image != nullptr, "the large image has no pending results");
        AgcDriver::Graphics::StorageTexture::SetFlushingRangeHookForTest(&StartReaderWhileFlushing);
        AgcDriver::Graphics::StorageTexture::SetFlushingCheckHookForTest(&HoldCheckWhileFlushing);
        AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(&NoteBlocked);
        image->Flush("idle yield fixture");
        AgcDriver::Graphics::StorageTexture::SetFlushingRangeHookForTest(nullptr);
        reader.flushDone.store(true, std::memory_order_release);
    }
    Require(reader.started.load(std::memory_order_acquire), "the eviction store never reached its write-back");
    reader.thread.join();
    AgcDriver::Graphics::StorageTexture::SetFlushingCheckHookForTest(nullptr);
    AgcDriver::GuestMemory::SetGpuMutexBlockHookForTest(nullptr);
    lateReader = nullptr;
    hold.Release();
    Require(!reader.rendezvousTimedOut.load(std::memory_order_acquire), "the read made while the evicted image was stored never finished or blocked on the GPU mutex");
    Require(reader.blocked.load(std::memory_order_acquire), indexWithoutImage ? "a read found the registry clear while an evicted image was being stored" : "a read listed no image while an evicted image was being stored");
    Require(reader.sawStored.load(std::memory_order_acquire), "a read made while an evicted image was stored read the image without its results");
    Require(Contains(reader.begin, reader.begin + Piece) && Contains(reader.begin + Piece, reader.end), "the evicted image never reached guest memory in both of its pieces");
}

void FailAllocation() {
    throw std::bad_alloc();
}

void FailAllocationAt(std::uint64_t, std::size_t) {
    throw std::bad_alloc();
}

void FailedStoreKeepsResultsPending(bool eviction, std::atomic<std::uint32_t>& label) {
    Surface surface(256, 256);
    Registered registered({&surface});
    std::vector<std::uint32_t> words;
    AppendStore(words, surface, StoreRowZeroCode);
    QueueHold hold(label);
    SubmitAndWaitHeld(words, hold);
    const auto begin = surface.Address();
    const auto end = begin + surface.bytes;
    const auto image = AgcDriver::Graphics::StorageTexture::FindPending(begin, surface.bytes);
    Require(image != nullptr && Pending(begin, end), "the image has no pending results");
    bool failed = false;
    try {
        if (eviction) {
            AgcDriver::Graphics::StorageTexture::SetFlushingRangeHookForTest(&FailAllocationAt);
            image->Flush("idle yield fixture");
        } else {
            AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(&FailAllocation);
            static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(begin, static_cast<std::size_t>(end - begin), nullptr, "idle yield fixture"));
        }
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(nullptr);
    AgcDriver::Graphics::StorageTexture::SetFlushingRangeHookForTest(nullptr);
    Require(failed, "the injected allocation failure never reached the store");
    Require(Pending(begin, end), eviction ? "an eviction store that failed before its write-back dropped the image's pending results" : "a store that failed after taking the image dropped its pending results");
    Require(AgcDriver::Graphics::StorageTexture::FlushPending(begin, static_cast<std::size_t>(end - begin), nullptr, "idle yield fixture") && !Pending(begin, end), "the image whose store failed was not stored by the next flush");
    Require(Contains(begin, end), "the results of the image whose store failed never reached guest memory");
}

void FailedStoreOfTwoKeepsBothPending() {
    Surface first(256, 256);
    Surface second(256, 256);
    Registered registered({&first, &second});
    std::vector<std::uint32_t> words;
    AppendStore(words, first, StoreRowZeroCode);
    AppendStore(words, second, StoreRowZeroCode);
    QueueHold hold(failedPairHold);
    SubmitAndWaitHeld(words, hold);
    const auto pending = [](const Surface& surface) { return Pending(surface.Address(), surface.Address() + surface.bytes); };
    Require(pending(first) && pending(second), "the two images have no pending results");
    const auto begin = std::min(first.Address(), second.Address());
    const auto end = std::max(first.Address() + first.bytes, second.Address() + second.bytes);
    bool failed = false;
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(&FailAllocation);
    try {
        static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(begin, static_cast<std::size_t>(end - begin), nullptr, "idle yield fixture"));
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(nullptr);
    Require(failed, "the injected allocation failure never reached the store of the two images");
    Require(pending(first) && pending(second), "a store that failed after taking two images dropped the pending results of one of them");
    Require(AgcDriver::Graphics::StorageTexture::FlushPending(begin, static_cast<std::size_t>(end - begin), nullptr, "idle yield fixture") && !pending(first) && !pending(second), "the two images whose store failed were not stored by the next flush");
    Require(Contains(first.Address(), first.Address() + first.bytes) && Contains(second.Address(), second.Address() + second.bytes), "the results of the two images whose store failed never reached guest memory");
}

void CountsMutexWaiters() {
    auto& mutex = AgcDriver::GuestMemory::GpuMutex();
    Require(mutex.Waiters() == 0, "the GPU mutex reported a waiter while nobody was blocked on it");
    std::atomic<bool> acquired{false};
    std::thread waiter;
    {
        std::lock_guard gpuLock(mutex);
        Require(mutex.Waiters() == 0, "the thread holding the GPU mutex was counted as a waiter");
        waiter = std::thread([&] {
            std::lock_guard lock(mutex);
            acquired.store(true, std::memory_order_release);
        });
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (mutex.Waiters() == 0 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::microseconds(200));
        Require(mutex.Waiters() == 1, "a thread blocked on the GPU mutex was not counted as a waiter");
        Require(!acquired.load(std::memory_order_acquire), "the waiting thread took the GPU mutex while it was held");
    }
    waiter.join();
    Require(acquired.load(std::memory_order_acquire), "the waiting thread never took the GPU mutex");
    Require(mutex.Waiters() == 0, "the GPU mutex still reported a waiter after the waiting thread had it");
}

}

int main() {
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        struct ShutdownGuard {
            ~ShutdownGuard() { try { AgcDriverShutdown_nid_postfix(); } catch (...) {} }
        } shutdown;
        CountsMutexWaiters();
        StopsBetweenImages();
        StopsWithinAnImage();
        StopsForMutexWaiter();
        ReadDuringIdlePieceStoresRest(true, hookReadHold);
        ReadDuringIdlePieceStoresRest(false, flushReadHold);
        FinderSeesImageBehindBlockedFlush();
        FinderSeesImageBehindBlockedEviction();
        UnrelatedFlushSkipsStoreInFlight();
        ExceptedFlushWaitsForStoreInFlight();
        ReadAsPieceStoreEndsStoresRest(false, listedReadHold);
        ReadAsPieceStoreEndsStoresRest(true, clearReadHold);
        FlushAfterPretestStoresRest();
        ReadDuringEvictionStoreSeesResults(false, evictListedReadHold);
        ReadDuringEvictionStoreSeesResults(true, evictClearReadHold);
        FailedStoreKeepsResultsPending(false, failedStoreHold);
        FailedStoreKeepsResultsPending(true, failedEvictionHold);
        FailedStoreOfTwoKeepsBothPending();
        AgcDriverShutdown_nid_postfix();
        std::puts("idle store yields tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
