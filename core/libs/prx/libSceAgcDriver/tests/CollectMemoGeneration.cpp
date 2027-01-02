#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

constexpr std::uint64_t Block = 65536;
constexpr std::uint64_t Page = 4096;
constexpr std::uint64_t Span = 2176 * Block;
std::uint64_t Base = std::uint64_t{1} << 32;
constexpr std::chrono::seconds Patience{10};

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

#ifndef _WIN32
struct FakeWatch {
    std::mutex mutex;
    std::condition_variable changed;
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> written;
    bool holdNextWalk = false;
    bool holding = false;
    bool released = false;
    bool timedOut = false;
    bool failWalks = false;
    bool failFresh = false;
    std::size_t maxCoverBytes = 0;
    std::size_t walks = 0;
};

FakeWatch& Fake() {
    static FakeWatch fake;
    return fake;
}
#endif

}

#ifndef _WIN32
namespace GuestWriteWatch {

extern "C" {

bool GuestWriteWatchAvailable_nid_postfix() {
    return true;
}

bool GuestWriteWatchUnregister_nid_postfix(const void*, std::size_t, bool) {
    return true;
}

bool GuestWriteWatchCovers_nid_postfix(std::uintptr_t address, std::size_t bytes) {
    const auto limit = Fake().maxCoverBytes;
    return address >= Base && bytes <= Span && address - Base <= Span - bytes && (limit == 0 || bytes <= limit);
}

bool GuestWriteWatchCollectReporting_nid_postfix(std::uintptr_t address, std::size_t bytes, void (*written)(void* context, std::uintptr_t begin, std::uintptr_t end), void (*)(void* context, std::uintptr_t begin, std::uintptr_t end), void* context) {
    auto& fake = Fake();
    const auto end = address + bytes;
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> runs;
    {
        std::unique_lock lock(fake.mutex);
        ++fake.walks;
        if (fake.failWalks) return false;
        if (fake.holdNextWalk) {
            fake.holdNextWalk = false;
            fake.holding = true;
            fake.changed.notify_all();
            fake.timedOut = !fake.changed.wait_for(lock, Patience, [&] { return fake.released; });
        }
        for (auto it = fake.written.begin(); it != fake.written.end();) {
            if (it->first < end && address < it->second) {
                runs.emplace_back(std::max(it->first, address), std::min(it->second, end));
                it = fake.written.erase(it);
            } else ++it;
        }
    }
    for (const auto& [from, to] : runs) written(context, from, to);
    return true;
}

bool GuestWriteWatchCollectFresh_nid_postfix(std::uintptr_t, std::size_t, void (*)(void* context, std::uintptr_t begin, std::uintptr_t end), void*) {
    auto& fake = Fake();
    const std::lock_guard lock(fake.mutex);
    return !fake.failFresh;
}

bool GuestWriteWatchCollect_nid_postfix(std::uintptr_t address, std::size_t bytes, void (*written)(void* context, std::uintptr_t begin, std::uintptr_t end), void* context) {
    return GuestWriteWatchCollectReporting_nid_postfix(address, bytes, written, nullptr, context);
}

}

}
#endif

namespace {

using namespace AgcDriver::GuestMemory;

#ifndef _WIN32
void CheckMemoHitDuringWalk() {
    auto& fake = Fake();
    BumpCollectEpoch();
    const auto collected = CollectWrites(Base, Block);
    Require(collected != 0 && UnchangedSince(Base, Block, collected), "the block was not collected");
    {
        const std::lock_guard lock(fake.mutex);
        fake.written.emplace_back(Base + Page, Base + 2 * Page);
        fake.holdNextWalk = true;
    }
    std::thread walker([] { CollectWritesUncached(Base, 2 * Block); });
    bool holding = false;
    {
        std::unique_lock lock(fake.mutex);
        holding = fake.changed.wait_for(lock, Patience, [&] { return fake.holding; });
    }
    const auto memoized = holding ? CollectWrites(Base, Block) : 0;
    {
        const std::lock_guard lock(fake.mutex);
        fake.released = true;
    }
    fake.changed.notify_all();
    walker.join();
    Require(holding, "the second walk did not reach the write watch");
    Require(!fake.timedOut, "the memoized collect waited for the walk in progress");
    Require(!UnchangedSince(Base + Page, Page, memoized), "a memoized collect returned the generation a walk in progress then stamped a write with");
    BumpCollectEpoch();
    Require(CollectWrites(Base, Block) > memoized && !UnchangedSince(Base, Block, memoized), "a later epoch trusts the write stamped by the walk in progress");
}

std::size_t Walks() {
    auto& fake = Fake();
    const std::lock_guard lock(fake.mutex);
    return fake.walks;
}

void SetFailing(bool failing) {
    auto& fake = Fake();
    const std::lock_guard lock(fake.mutex);
    fake.failWalks = failing;
}

void SetFreshFailing(bool failing) {
    auto& fake = Fake();
    const std::lock_guard lock(fake.mutex);
    fake.failFresh = failing;
}

void CheckFailedWalkIsRetried() {
    BumpCollectEpoch();
    const auto address = Base + 11 * Page + 16;
    SetFailing(true);
    Require(CollectWrites(address, Page) == 0, "a failed walk returned a generation");
    SetFailing(false);
    const auto before = Walks();
    Require(CollectWrites(address, Page) != 0 && Walks() > before, "a failed walk was memoized");
}

void Store(std::uint64_t address) {
    auto& fake = Fake();
    const std::lock_guard lock(fake.mutex);
    fake.written.emplace_back(address & ~(Page - 1), (address & ~(Page - 1)) + Page);
}
#else
struct Arena {
    static constexpr std::size_t Bytes = Span;
    void* memory = nullptr;
    Arena() {
        memory = GuestArena::GuestArenaAllocate_nid_postfix(Bytes, Block);
        Require(memory != nullptr, "the guest arena allocation failed");
        GuestArena::GuestArenaCommit_nid_postfix(memory, Bytes, PAGE_READWRITE, Bytes);
        std::memset(memory, 0x11, 128 * Block);
        Base = reinterpret_cast<std::uint64_t>(memory);
    }
    ~Arena() {
        GuestArena::GuestArenaReset_nid_postfix(memory, Bytes);
        GuestArena::GuestArenaRelease_nid_postfix(memory, Bytes);
    }
};

bool FailFreshCollect(std::uintptr_t, std::size_t, void (*)(void*, std::uintptr_t, std::uintptr_t), void*) {
    return false;
}

void SetFreshFailing(bool failing) {
    SetFreshCollectHook(failing ? &FailFreshCollect : nullptr);
}

void Store(std::uint64_t address) {
    auto* byte = reinterpret_cast<volatile std::uint8_t*>(address);
    *byte = static_cast<std::uint8_t>(*byte + 1);
}
#endif

bool Walked(std::uint64_t address, std::size_t bytes, std::uint64_t probe, bool cached = true) {
    const auto before = TrackerGeneration();
    Store(probe);
    Require((cached ? CollectWrites(address, bytes) : CollectWritesUncached(address, bytes)) != 0, "a collect failed");
    return !UnchangedSince(probe & ~(Page - 1), Page, before);
}

#ifndef _WIN32
void CheckSubBlockCollectThatCannotWidenIsObservedOnce() {
    auto& fake = Fake();
    fake.maxCoverBytes = 4 * Page;
    BumpCollectEpoch();
    const auto address = Base + 40 * Block + 3 * Page + 100;
    const auto probe = Base + 40 * Block + 4 * Page;
    Require(Walked(address, Page, probe), "the first collect did not reach the write watch");
    const auto before = fake.walks;
    Require(!Walked(address, Page, probe), "a sub-block collect that could not widen reached the write watch again in one epoch");
    Require(!Walked(address + 100, 100, probe), "a request inside the exact observation reached the write watch");
    Require(fake.walks == before, "the write watch was walked for an observed exact range");
    Require(Walked(address, 3 * Page, Base + 40 * Block + 6 * Page), "a request reaching past the exact observation was answered from it");
    Unwatch(Base + 90 * Block, Page);
    Require(Walked(address, Page, probe), "an unwatch did not invalidate the exact observation");
    BumpCollectEpoch();
    Require(Walked(address, Page, probe), "a new epoch inherited the exact observation");
    fake.maxCoverBytes = 0;
}
#endif

void CheckUnalignedRepeatReachesKernelOnce() {
    BumpCollectEpoch();
    const auto address = Base + 3 * Page + 100;
    const auto probe = Base + 5 * Page;
    Require(Walked(address, 2 * Page, probe), "the first collect did not reach the write watch");
    for (std::uint64_t i = 0; i < 70; ++i) Require(CollectWrites(Base + (16 + i) * Block + 5 * Page + 8, Page) != 0, "a filler collect failed");
    Require(!Walked(address, 2 * Page, probe), "an identical unaligned request in the same epoch reached the write watch again");
    Require(!Walked(Base + 9 * Page, Page, probe), "a request inside the widened block reached the write watch again");
}

void CheckUncachedWalksKeepCachedEntries() {
    BumpCollectEpoch();
    Require(CollectWrites(Base, 2 * Block) != 0, "the large collect failed");
    const auto sub = Base + Block + Page;
    Require(!Walked(sub, Page, sub), "a request inside the large walk reached the write watch");
    for (int i = 0; i < 80; ++i) Require(CollectWritesUncached(Base, Page) != 0, "an uncached collect failed");
    Require(!Walked(sub, Page, sub), "uncached walks evicted a cached entry");
}

void CheckNeighbouringBlockStoreIsFound() {
    BumpCollectEpoch();
    Require(CollectWrites(Base + 24 * Block + 5 * Page + 8, Page) != 0, "the block was not collected");
    const auto across = Base + 25 * Block - Page - 100;
    Require(Walked(across, 2 * Page, Base + 25 * Block + 3 * Page), "a request reaching past the retained block trusted it");
}

void CheckInvalidationReachesBlockKeyedEntry() {
    BumpCollectEpoch();
    const auto address = Base + 30 * Block + 3 * Page + 100;
    const auto probe = Base + 30 * Block + 5 * Page;
    Require(Walked(address, Page, probe), "the first collect did not reach the write watch");
    Require(!Walked(address, Page, probe), "the retained entry was not reused");
    Unwatch(Base + 90 * Block, Page);
    Require(Walked(address, Page, probe), "an unwatch did not invalidate the retained entry");
}

void CheckThreadWithoutEpochWalksEveryTime() {
    bool first = false;
    bool second = false;
    const auto address = Base + 35 * Block + 3 * Page + 100;
    std::thread worker([&] {
        first = Walked(address, Page, address);
        second = Walked(address, Page, address);
    });
    worker.join();
    Require(first && second, "a thread that never bumped its epoch reused an entry");
}

void CheckStoreInNewEpochIsFound() {
    BumpCollectEpoch();
    const auto address = Base + 7 * Page + 8;
    Require(Walked(address, Page, address), "the first collect did not reach the write watch");
    BumpCollectEpoch();
    Require(Walked(address, Page, address), "a store in a new epoch was not found");
}

struct Pause {
    std::mutex mutex;
    std::condition_variable changed;
    int point = 0;
    bool reached = false;
    bool released = false;
    bool timedOut = false;
    std::atomic<bool> anyThread{false};
    std::atomic<std::size_t> walks{0};
};

Pause& PauseState() {
    static Pause pause;
    return pause;
}

thread_local bool PauseThisThread = false;

void Hook(int point) {
    auto& pause = PauseState();
    if (point == 1) pause.walks.fetch_add(1);
    if ((!PauseThisThread && !pause.anyThread.load()) || point != pause.point) return;
    std::unique_lock lock(pause.mutex);
    pause.reached = true;
    pause.changed.notify_all();
    if (!pause.changed.wait_for(lock, Patience, [&] { return pause.released; })) pause.timedOut = true;
}

std::size_t OsWalks() {
    return PauseState().walks.load();
}

class PausedWalk {
public:
    PausedWalk(int point, std::function<void()> work, bool anyThread = false) {
        auto& pause = PauseState();
        {
            const std::lock_guard lock(pause.mutex);
            pause.point = point;
            pause.reached = false;
            pause.released = false;
            pause.timedOut = false;
        }
        pause.anyThread.store(anyThread);
        thread = std::thread([work = std::move(work)] {
            PauseThisThread = true;
            work();
            PauseThisThread = false;
        });
        std::unique_lock lock(pause.mutex);
        Require(pause.changed.wait_for(lock, Patience, [&] { return pause.reached; }), "the walk did not reach its pause point");
    }
    void Release() {
        auto& pause = PauseState();
        {
            const std::lock_guard lock(pause.mutex);
            pause.released = true;
        }
        pause.anyThread.store(false);
        pause.changed.notify_all();
        if (thread.joinable()) thread.join();
        Require(!pause.timedOut, "a paused walk timed out");
    }
    ~PausedWalk() {
        if (thread.joinable()) Release();
    }
private:
    std::thread thread;
};

class Waiter {
public:
    Waiter(bool bump, std::uint64_t address, std::size_t bytes) {
        thread = std::thread([this, bump, address, bytes] {
            if (bump) BumpCollectEpoch();
            started.store(true);
            while (!go.load()) std::this_thread::yield();
            result = CollectWrites(address, bytes);
            finished.store(true);
        });
        while (!started.load()) std::this_thread::yield();
    }
    void Go() {
        go.store(true);
    }
    bool Finished(std::chrono::milliseconds wait) {
        const auto until = std::chrono::steady_clock::now() + wait;
        while (!finished.load() && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        return finished.load();
    }
    std::uint64_t Join() {
        if (thread.joinable()) thread.join();
        return result;
    }
    ~Waiter() {
        go.store(true);
        if (thread.joinable()) thread.join();
    }
private:
    std::thread thread;
    std::atomic<bool> started{false};
    std::atomic<bool> go{false};
    std::atomic<bool> finished{false};
    std::uint64_t result = 0;
};

void CheckOwnersShareOneWalk() {
    BumpCollectEpoch();
    const auto before = OsWalks();
    Require(CollectWrites(Base + 41 * Block + 3 * Page + 100, Block + 2 * Page) != 0, "the first owner failed");
    Require(OsWalks() == before + 1, "the first owner did not walk once");
    Require(CollectWrites(Base + 41 * Block, Block) != 0, "the second owner failed");
    Require(CollectWrites(Base + 42 * Block + 9 * Page, Page) != 0, "the third owner failed");
    Require(CollectWrites(Base + 41 * Block + 20 * Page + 1, 3 * Page) != 0, "the fourth owner failed");
    Require(OsWalks() == before + 1, "owners with different ranges over the same blocks walked again in one epoch");
}

void CheckRunsAreWalkedOnce() {
    BumpCollectEpoch();
    Require(CollectWrites(Base + 44 * Block + 5 * Page, Page) != 0, "the first block failed");
    Require(CollectWrites(Base + 46 * Block + 5 * Page, Page) != 0, "the third block failed");
    const auto before = OsWalks();
    Require(CollectWrites(Base + 44 * Block, 3 * Block) != 0, "the spanning request failed");
    Require(OsWalks() == before + 1, "a request over two observed blocks and one new one did not walk exactly the new run");
    Require(CollectWrites(Base + 44 * Block, 3 * Block) != 0 && OsWalks() == before + 1, "the spanning request was walked again in the same epoch");
}

void CheckLaterThreadReusesWalk() {
    std::atomic<int> stage{0};
    const auto address = Base + 48 * Block;
    std::thread follower([&] {
        BumpCollectEpoch();
        stage.store(1);
        while (stage.load() != 2) std::this_thread::yield();
        const auto before = OsWalks();
        Require(CollectWrites(address, Block) != 0, "the follower's collect failed");
        stage.store(OsWalks() == before ? 3 : 4);
    });
    while (stage.load() != 1) std::this_thread::yield();
    BumpCollectEpoch();
    Require(CollectWrites(address, Block) != 0, "the later epoch's collect failed");
    stage.store(2);
    follower.join();
    Require(stage.load() == 3, "a walk made after another thread's ordering point did not answer that thread");
}

void CheckEarlierWalkDoesNotAnswerLaterEpoch() {
    const auto address = Base + 49 * Block + 2 * Page;
    BumpCollectEpoch();
    Require(CollectWrites(address, Page) != 0, "the first collect failed");
    const auto observed = TrackerGeneration();
    std::atomic<bool> found{false};
    std::thread other([&] {
        Store(address);
        BumpCollectEpoch();
        const auto before = OsWalks();
        Require(CollectWrites(address, Page) != 0, "the other thread's collect failed");
        found.store(OsWalks() > before && !UnchangedSince(address & ~(Page - 1), Page, observed));
    });
    other.join();
    Require(found.load(), "a walk made before another thread's ordering point answered it and hid a store");
}

void CheckHitDuringWalkReturnsStable() {
    BumpCollectEpoch();
    Require(CollectWrites(Base + 50 * Block, Block) != 0, "the block was not collected");
    const auto page = Base + 52 * Block + 3 * Page;
    Store(page);
    std::uint64_t hit = 0;
    {
        PausedWalk walker(1, [&] { CollectWritesUncached(Base + 52 * Block, Block); });
        hit = CollectWrites(Base + 50 * Block, Block);
        walker.Release();
    }
    Require(hit != 0, "a hit during a walk in progress failed");
    Require(!UnchangedSince(page & ~(Page - 1), Page, hit), "a hit during a walk in progress returned a generation the walk stamped a write with");
}

void CheckNoHitBeforePublication(int point) {
    const auto address = Base + 53 * Block + 7 * Page;
    const auto before = OsWalks();
    Waiter waiter(true, address, Page);
    {
        PausedWalk walker(point, [&] { CollectWritesUncached(Base + 53 * Block, Block); });
        waiter.Go();
        Require(!waiter.Finished(std::chrono::milliseconds(150)), "an unpublished walk answered a request");
        walker.Release();
    }
    Require(waiter.Join() != 0, "the waiting request failed");
    Require(OsWalks() == before + 1, "the request after the walk walked again or the walk never reached the write watch");
}

void CheckWaiterNeedingLaterTickWalks() {
    const auto page = Base + 57 * Block + 4 * Page;
    BumpCollectEpoch();
    const auto observed = TrackerGeneration();
    const auto before = OsWalks();
    std::unique_ptr<Waiter> late;
    {
        PausedWalk walker(2, [&] { CollectWritesUncached(Base + 57 * Block, Block); });
        Store(page);
        late = std::make_unique<Waiter>(true, page, Page);
        late->Go();
        Require(!late->Finished(std::chrono::milliseconds(150)), "a request waiting on a walk made before its ordering point did not wait");
        walker.Release();
    }
    Require(late->Join() != 0, "the waiting request failed");
    Require(OsWalks() == before + 2, "a request with an epoch newer than the walk accepted it");
    Require(!UnchangedSince(page & ~(Page - 1), Page, observed), "a store after the walk and before the ordering point was not found");
}

void CheckMappingChangeForcesWalk() {
    BumpCollectEpoch();
    const auto address = Base + 60 * Block + 3 * Page;
    Require(CollectWrites(address, Page) != 0, "the first collect failed");
    const auto before = OsWalks();
    Require(CollectWrites(address, Page) != 0 && OsWalks() == before, "the retained walk was not reused");
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(static_cast<std::uintptr_t>(Base + 100 * Block), Page);
    Require(CollectWrites(address, Page) != 0 && OsWalks() == before + 1, "a mapping change did not force a walk");
    Require(CollectWrites(address, Page) != 0 && OsWalks() == before + 1, "the walk after a mapping change was not retained");
}

void CheckFailedRequestPublishesNothing() {
    BumpCollectEpoch();
#ifdef _WIN32
    const auto address = Base + Span - Block;
    Require(Observe(address, 3 * Block).status != Observation::Status::Complete, "a request past the committed range completed");
#else
    const auto address = Base + 94 * Block;
    Require(Observe(Base + Span - Page, 2 * Page).status == Observation::Status::Uncovered, "a request past the covered range was not reported uncovered");
    SetFailing(true);
    Require(Observe(address, 2 * Block).status == Observation::Status::Failed, "a failing walk did not report failure");
    SetFailing(false);
#endif
    const auto before = OsWalks();
    Require(CollectWrites(address + Page, Page) != 0 && OsWalks() == before + 1, "a block of an incomplete request was answered without a walk");
}

#ifdef _WIN32
void CheckRefusedRequestIsWalkedOnce() {
    BumpCollectEpoch();
    const auto address = Base + Span - 2 * Block;
    const auto refused = [&] { return Observe(address, 4 * Block).status == Observation::Status::Refused; };
    const auto walksOf = [&] {
        const auto before = OsWalks();
        Require(refused(), "a request past the committed range was not refused");
        return OsWalks() - before;
    };
    const auto start = TrackerGeneration();
    Store(address + Page);
    Require(walksOf() != 0, "the first refused request was not walked");
    Require(!UnchangedSince(address, Block, start), "a refused walk did not report the store beside the missing range");
    Require(walksOf() == 0, "a refused request was walked again in the same epoch");
    Require(CollectWrites(address, 2 * Block) != 0, "the committed part of a refused request was refused");
    Require(Observe(address, 5 * Block).status == Observation::Status::Refused, "a longer request past the committed range was not refused");

    const auto later = TrackerGeneration();
    Store(address + Page);
    BumpCollectEpoch();
    Require(walksOf() != 0, "a refused request was not walked in a new epoch");
    Require(!UnchangedSince(address, Block, later), "a store before the new epoch was not found beside the missing range");
    Require(walksOf() == 0, "the walk of the new epoch was not remembered");

    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(static_cast<std::uintptr_t>(Base + 100 * Block), Page);
    Require(walksOf() != 0, "a mapping change did not force a refused request to be walked");

    Require(GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix([](std::uintptr_t, std::uintptr_t) {}), "read traps are not available");
    const auto trapped = static_cast<std::uintptr_t>(Base + 90 * Block);
    Require(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(trapped, Block), "the read trap was not set");
    Require(walksOf() == 0, "setting a read trap forgot the refused request");
    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(trapped, Block);
    Require(walksOf() != 0, "a released read trap did not force a refused request to be walked");
}

struct SharedBlock {
    static constexpr std::size_t Bytes = 4 * Block;
    std::uint8_t* memory = nullptr;
    HANDLE section = nullptr;
    SharedBlock() {
        memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Bytes, Block));
        Require(memory != nullptr, "the shared block allocation failed");
        section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, Block, nullptr);
        if (section == nullptr) {
            GuestArena::GuestArenaRelease_nid_postfix(memory, Bytes);
            throw std::runtime_error("the shared block backing failed");
        }
        GuestArena::GuestArenaForgetSection_nid_postfix(section);
        GuestArena::GuestArenaMapDirect_nid_postfix(memory, Block, section, 0, PAGE_READWRITE);
        GuestArena::GuestArenaMapDirect_nid_postfix(memory + 3 * Block, Block, section, 0, PAGE_READWRITE);
        GuestArena::GuestArenaCompareWhenShared_nid_no_patch(reinterpret_cast<std::uintptr_t>(memory), Block);
    }
    ~SharedBlock() {
        GuestArena::GuestArenaReset_nid_postfix(memory, Bytes);
        GuestArena::GuestArenaRelease_nid_postfix(memory, Bytes);
        GuestArena::GuestArenaForgetSection_nid_postfix(section);
        CloseHandle(section);
    }
    SharedBlock(const SharedBlock&) = delete;
    SharedBlock& operator=(const SharedBlock&) = delete;
};

void CheckEarlierComparedPagesDoNotBlockMemo() {
    const SharedBlock shared;
    const auto address = reinterpret_cast<std::uint64_t>(shared.memory);
    const auto comparedPages = [&] {
        std::array<void*, Block / Page> pages{};
        auto count = pages.size();
        GuestArena::GuestArenaComparedPages_nid_no_patch(static_cast<std::uintptr_t>(address), Block, pages.data(), &count);
        return count;
    };
    const auto walksOf = [&] {
        const auto before = OsWalks();
        Require(Observe(address, 2 * Block).status == Observation::Status::Refused, "a request past the shared block was not refused");
        return OsWalks() - before;
    };
    Require(comparedPages() == Block / Page, "a block mapped twice is not compared memory");
    BumpCollectEpoch();
    const auto start = TrackerGeneration();
    Require(walksOf() != 0, "the first request over compared pages was not walked");
    Require(!UnchangedSince(address, Block, start), "a refused walk reported compared pages as unchanged");
    const auto repeated = TrackerGeneration();
    Require(walksOf() != 0, "a refusal over compared pages was remembered");
    Require(!UnchangedSince(address, Block, repeated), "a repeated request reported compared pages as unchanged");

    GuestArena::GuestArenaReset_nid_postfix(shared.memory, Block);
    GuestArena::GuestArenaCommit_nid_postfix(shared.memory, Block, PAGE_READWRITE, Block);
    Require(comparedPages() == 0, "a block with memory of its own is still compared memory");
    BumpCollectEpoch();
    Require(walksOf() != 0, "the first request after the pages were replaced was not walked");
    Require(walksOf() == 0, "an earlier refusal over compared pages kept a later refusal from being remembered");
}
#endif

void CheckPartialGroupIsNotAHit() {
    for (std::uint64_t offset = 0; offset < 64; ++offset) {
        BumpCollectEpoch();
        Require(CollectWrites(Base, 127 * Block) != 0, "the whole range failed");
        BumpCollectEpoch();
        Require(CollectWrites(Base + 63 * Block + Page, Page) != 0, "the single block failed");
        const auto before = OsWalks();
        Require(CollectWrites(Base + offset * Block, 64 * Block) != 0, "the group request failed");
        Require(OsWalks() > before, "a group with one fresh block was answered whole");
    }
}

void CheckInteriorCoverageAfterRingEviction() {
    BumpCollectEpoch();
    Require(CollectWrites(Base, 8 * Block) != 0, "the covering collection failed");
    for (std::uint64_t i = 0; i < 70; ++i) Require(CollectWrites(Base + (16 + i) * Block, Block) != 0, "a ring eviction collection failed");
    const auto address = Base + 3 * Block + 3 * Page + 100;
    Require(!Walked(address, 2 * Page, address + Page), "an interior range lost its completed observation after ring eviction");
}

void CheckAdjacentCoverage() {
    BumpCollectEpoch();
    Require(CollectWrites(Base + 2 * Block, 2 * Block) != 0, "the right collection failed");
    Require(CollectWrites(Base, 2 * Block) != 0, "the left collection failed");
    Require(!Walked(Base + Page, 4 * Block - 2 * Page, Base + Block + Page), "adjacent completed observations were collected again");

    BumpCollectEpoch();
    Require(CollectWrites(Base, Block) != 0, "the first collection failed");
    Require(CollectWrites(Base + 2 * Block, Block) != 0, "the last collection failed");
    Require(CollectWrites(Base + Block, Block) != 0, "the connecting collection failed");
    Require(!Walked(Base, 3 * Block, Base + Block + Page), "a completed connection did not join both observations");
}

void CheckOverlappingCoverage() {
    BumpCollectEpoch();
    Require(CollectWrites(Base + 4 * Block, 4 * Block) != 0, "the right collection failed");
    Require(CollectWrites(Base + 2 * Block, 4 * Block) != 0, "the overlapping collection failed");
    Require(!Walked(Base + 3 * Block, 4 * Block, Base + 5 * Block + Page), "overlapping completed observations were collected again");
    Require(CollectWrites(Base + Block, 8 * Block) != 0, "the containing collection failed");
    Require(!Walked(Base + 2 * Block, 6 * Block, Base + 6 * Block + Page), "a containing observation lost its interior coverage");
}

void CheckCoverageGapsAndInvalidations() {
    BumpCollectEpoch();
    Require(CollectWrites(Base, 2 * Block) != 0, "the left collection failed");
    Require(CollectWrites(Base + 3 * Block, 2 * Block) != 0, "the right collection failed");
    Require(Walked(Base + Block, 3 * Block, Base + 2 * Block + Page), "a hole between observations was treated as observed");
    Require(CollectWrites(Base, 0) == 0, "an empty range acquired a coverage proof");
    Require(CollectWrites(std::numeric_limits<std::uint64_t>::max() - 31, 8) == 0, "page rounding wrapped an invalid address into observed memory");
    Require(CollectWrites(std::numeric_limits<std::uint64_t>::max() - 31, 64) == 0, "an overflowing range acquired a coverage proof");

    BumpCollectEpoch();
    const auto probe = Base + 2 * Block + Page;
    Require(Walked(Base + Block, 3 * Block, probe), "a new epoch inherited an old observation");
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(static_cast<std::uintptr_t>(Base + 90 * Block), Page);
    Require(Walked(Base + Block, 3 * Block, probe), "an allocation change retained an old observation");
    Unwatch(Base + 91 * Block, Page);
    Require(Walked(Base + Block, 3 * Block, probe), "an unwatch retained a merged observation");
}

void CheckCoverageThreadAndDriverWrites() {
    BumpCollectEpoch();
    Require(CollectWrites(Base, 4 * Block) != 0, "the covering collection failed");
    bool walked = false;
    std::thread other([&] {
        BumpCollectEpoch();
        walked = Walked(Base + Block, 2 * Block, Base + Block + Page);
    });
    other.join();
    Require(walked, "a second worker inherited the first worker's observation");
    const auto before = TrackerGeneration();
    const auto written = MarkWritten(Base + 2 * Block, Page);
    Require(written > before, "the driver write did not advance the tracker");
    Require(CollectWrites(Base + Block, 2 * Block) >= written, "an observation hid a completed driver write generation");
    Require(!UnchangedSince(Base + 2 * Block, Page, before), "an observation hid a driver write stamp");
    Require(Walked(Base + Block, 2 * Block, Base + Block + Page, false), "an uncached collection reused an observation");
}

template <typename Body>
void OnThread(Body body) {
    std::exception_ptr failure;
    std::thread thread([&] {
        try {
            body();
        } catch (...) {
            failure = std::current_exception();
        }
    });
    thread.join();
    if (failure != nullptr) std::rethrow_exception(failure);
}

void CheckSharedWalks() {
    const auto range = Base + 87 * Block;
    const auto probe = range + Page;
    std::uint64_t pointBeforeWalk = 0;
    OnThread([&] {
        BumpCollectEpoch();
        pointBeforeWalk = CollectSince();
        Require(Walked(range, Block, probe), "the first collect of the block did not reach the write watch");
    });
    OnThread([&] {
        BumpCollectEpochSince(pointBeforeWalk);
        Require(!Walked(range, Block, probe), "a collect whose ordering point precedes another thread's walk walked again");
        RaiseCollectSince(SteadyNanoseconds());
        Require(Walked(range, Block, probe), "a raised ordering point reused another thread's walk made before it");
    });
    OnThread([&] {
        BumpCollectEpoch();
        Require(Walked(range, Block, probe), "a collect whose ordering point follows a store reused a walk made before it");
    });
    OnThread([&] {
        BumpCollectEpoch();
        const auto point = CollectSince();
        BumpCollectEpochSince(pointBeforeWalk);
        Require(CollectSince() >= point, "an ordering point moved earlier than the thread's previous one");
        RaiseCollectSince(point + 1);
        Require(CollectSince() >= point + 1, "raising the ordering point did not move it");
    });
    ShareCollectWalks(false);
    OnThread([&] {
        BumpCollectEpochSince(pointBeforeWalk);
        Require(Walked(range, Block, probe), "a collect reused another thread's walk with sharing off");
    });
    ShareCollectWalks(true);
}

void CheckStoreAfterSubmit() {
    const auto range = Base + 91 * Block;
    const auto probe = range + 3 * Page;
    const auto page = probe & ~(Page - 1);
    const auto submitted = SteadyNanoseconds();
    OnThread([&] {
        BumpCollectEpoch();
        Require(CollectWrites(range, Block) != 0, "another queue's collect of the range failed");
    });
    const auto beforeStore = TrackerGeneration();
    Store(probe);
    OnThread([&] {
        BumpCollectEpochSince(submitted);
        Require(CollectWrites(range, Block) != 0, "the collect of the packet failed");
        Require(UnchangedSince(page, Page, beforeStore), "a collect ordered at the submission walked again although another queue walked the range after the submission");
        BumpCollectEpochSince(0);
        Require(CollectWrites(range, Block) != 0, "the collect after the wait failed");
        Require(!UnchangedSince(page, Page, beforeStore), "a collect ordered by a wait the CPU released after its store took a walk made before the store");
    });
    for (const bool inherited : {false, true}) {
        OnThread([&] {
            BumpCollectEpoch();
            Require(CollectWrites(range, Block) != 0, "another queue's collect of the range failed");
        });
        const auto before = TrackerGeneration();
        Store(probe);
        std::uint64_t point = 0;
        if (inherited) {
            OnThread([&] {
                BumpCollectEpoch();
                point = CollectSince();
            });
        } else {
            point = SteadyNanoseconds();
        }
        OnThread([&] {
            BumpCollectEpochSince(point);
            Require(CollectWrites(range, Block) != 0, "the collect of the packet failed");
            Require(!UnchangedSince(page, Page, before), inherited ? "a collect ordered by a label another queue stored after the CPU's store took a walk made before the store" : "a collect of a submission made after the CPU's store took a walk made before the store");
        });
    }
}

void CheckGpuUseSharesWalks() {
    const auto range = Base + 95 * Block;
    const auto probe = range + 5 * Page;
    const auto page = probe & ~(Page - 1);
    const auto store = [&] {
        const auto generation = TrackerGeneration();
        Store(probe);
        return generation;
    };
    OnThread([&] {
        MarkProofThread();
        UnchangedQuery query{range, Block, TrackerGeneration()};
        GpuUseObservation observation;
        const auto use = [&] { CollectWritesForGpuUse(query, observation); };
        const auto found = [&](std::uint64_t before) { return !UnchangedSince(page, Page, before); };
        const auto walkElsewhere = [&] {
            OnThread([&] {
                BumpCollectEpoch();
                Require(CollectWrites(range, Block) != 0, "another thread's collect of the range failed");
            });
        };
        BumpCollectEpoch();
        use();

        BumpCollectEpoch();
        Require(CollectWrites(range, Block) != 0, "the collect before the store failed");
        auto before = store();
        use();
        Require(found(before), "a use missed a store made after its thread's walk in the same epoch");

        BumpCollectEpoch();
        before = store();
        use();
        Require(found(before), "a use missed a store made at the start of its epoch");

        const auto submitted = SteadyNanoseconds();
        walkElsewhere();
        before = store();
        BumpCollectEpochSince(submitted);
        use();
        Require(found(before), "a use missed a store made after another thread's walk");

        before = store();
        BumpCollectEpochSince(submitted);
        use();
        Require(!found(before), "a use submitted before the previous use's walk walked again");
        BumpCollectEpochSince(0);
        use();
        Require(found(before), "a use ordered after the store took the previous use's walk");

        const auto rebased = SteadyNanoseconds();
        BumpCollectEpochSince(rebased);
        use();
        before = store();
        BumpCollectEpochSince(rebased);
        ++query.generation;
        use();
        Require(found(before), "a use with a new baseline took a walk made for the old one");

        before = store();
        ShareCollectWalks(false);
        BumpCollectEpochSince(rebased);
        use();
        ShareCollectWalks(true);
        Require(found(before), "a use shared a walk with sharing off");
    });
}

bool WaitForPrefetch(std::uint64_t before) {
    const auto until = std::chrono::steady_clock::now() + Patience;
    while (CollectPrefetchWalks() <= before) {
        if (std::chrono::steady_clock::now() >= until) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

void WalkTwoRangePeriods(std::uint64_t first, std::uint64_t second) {
    for (int round = 0; round < 8; ++round) {
        BumpCollectEpoch();
        Require(CollectWrites(first, Block) != 0, "the first range's collect failed");
        BumpCollectEpoch();
        Require(CollectWrites(second, Block) != 0, "the second range's collect failed");
    }
}

void CheckPrefetchAnswersNextPeriod() {
    const auto first = Base + 100 * Block;
    const auto second = Base + 104 * Block;
    WalkTwoRangePeriods(first, second);
    SetCollectPrefetch(true);
    const auto probe = first + 3 * Page;
    const auto before = TrackerGeneration();
    Store(probe);
    const auto prefetched = CollectPrefetchWalks();
    BumpCollectEpoch();
    Require(WaitForPrefetch(prefetched), "the prefetch did not walk the range of the previous period");
    const auto walks = OsWalks();
    Require(CollectWrites(first, Block) != 0, "the collect after the prefetch failed");
    Require(OsWalks() == walks, "a range prefetched after the ordering point was walked again");
    Require(!UnchangedSince(probe & ~(Page - 1), Page, before), "a store made before the ordering point was hidden by the prefetched walk");
    const auto next = CollectPrefetchWalks();
    const auto unrelated = Base + 108 * Block;
    BumpCollectEpoch();
    Require(WaitForPrefetch(next), "the prefetch did not walk the second range");
    const auto unrelatedWalks = OsWalks();
    Require(CollectWrites(unrelated, Block) != 0 && OsWalks() == unrelatedWalks + 1, "a range no earlier period walked was not walked by its collect");
    SetCollectPrefetch(false);
}

std::atomic<bool> ExitWalkHeld{false};
std::atomic<bool> ExitWalkReleased{false};
std::atomic<std::uint64_t> WalksBeforeExit{0};

bool WaitUntilSet(const std::atomic<bool>& flag) {
    const auto until = std::chrono::steady_clock::now() + Patience;
    while (!flag.load()) {
        if (std::chrono::steady_clock::now() >= until) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

void HoldExitWalk(int point) {
    if (point != 1 || ExitWalkHeld.exchange(true) || WaitUntilSet(ExitWalkReleased)) return;
    std::fputs("collect prefetch exit test failed: the process did not exit while the walk was held\n", stderr);
    std::_Exit(1);
}

void FinishExitWalk() {
    if (!ExitWalkHeld.load()) return;
    ExitWalkReleased.store(true);
    if (!WaitForPrefetch(WalksBeforeExit.load())) {
        std::fputs("collect prefetch exit test failed: the held walk did not finish during exit\n", stderr);
        std::_Exit(1);
    }
    std::puts("collect prefetch exit test passed");
}

[[noreturn]] void ExitDuringPrefetchWalk() {
    WalkTwoRangePeriods(Base + 100 * Block, Base + 104 * Block);
    SetCollectPrefetch(true);
    WalksBeforeExit.store(CollectPrefetchWalks());
    SetObservationHookForTest(&HoldExitWalk);
    BumpCollectEpoch();
    Require(WaitUntilSet(ExitWalkHeld), "the prefetch did not start a walk");
    std::exit(0);
}

template <typename Condition>
bool WaitUntil(Condition condition) {
    const auto until = std::chrono::steady_clock::now() + Patience;
    while (!condition()) {
        if (std::chrono::steady_clock::now() >= until) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

void CollectBlocks(std::uint64_t first, std::size_t count) {
    for (std::size_t index = 0; index < count; ++index) Require(CollectWrites(first + index * Block, Block) != 0, "a block's collect failed");
}

void StartIdlePrefetch() {
    WalkTwoRangePeriods(Base + 100 * Block, Base + 104 * Block);
    BumpCollectEpoch();
    BumpCollectEpoch();
    SetCollectPrefetch(true);
}

bool PrefetchedNextPeriod(std::uint64_t first, std::size_t count) {
    BumpCollectEpoch();
    CollectBlocks(first, count);
    BumpCollectEpoch();
    const auto before = CollectPrefetchWalks();
    BumpCollectEpoch();
    return WaitUntil([&] { return CollectPrefetchWalks() >= before + count; });
}

std::uint64_t PrefetchBlocks() {
    return Base + 128 * Block;
}

void CheckReusedPrefetchDoesNotBackOff(std::size_t count) {
    const auto first = PrefetchBlocks();
    StartIdlePrefetch();
    Require(PrefetchedNextPeriod(first, count), "the prefetch did not walk every block of the previous period");
    const auto walks = OsWalks();
    CollectBlocks(first, count);
    Require(OsWalks() == walks, "a prefetched block was walked again");
    BumpCollectEpoch();
    Require(PrefetchedNextPeriod(Base + 100 * Block, 1) && CollectPrefetchBackoff() == 0, "the prefetch backed off although all " + std::to_string(count) + " prefetched blocks were reused");
    SetCollectPrefetch(false);
}

void CheckUnusedPrefetchBacksOff() {
    StartIdlePrefetch();
    Require(PrefetchedNextPeriod(PrefetchBlocks(), 100), "the prefetch did not walk every block of the previous period");
    BumpCollectEpoch();
    Require(WaitUntil([] { return CollectPrefetchBackoff() != 0; }), "the prefetch did not back off although no prefetched block was reused");
    SetCollectPrefetch(false);
}

void CheckForegroundWalkIsNotPrefetchReuse() {
    constexpr std::size_t count = 40;
    const auto first = PrefetchBlocks();
    StartIdlePrefetch();
    Require(PrefetchedNextPeriod(first, count), "the prefetch did not walk the first blocks");
    BumpCollectEpoch();
    for (std::size_t index = 0; index < count; ++index) Require(CollectWritesUncached(first + index * Block, Block) != 0, "a later walk of a prefetched block failed");
    const auto walks = OsWalks();
    CollectBlocks(first, count);
    Require(OsWalks() == walks, "the later walks were not reused");
    Require(PrefetchedNextPeriod(first + count * Block, count), "the prefetch did not walk the second blocks");
    BumpCollectEpoch();
    Require(WaitUntil([] { return CollectPrefetchBackoff() != 0; }), "the reuse of a foreground walk was credited to the prefetch");
    SetCollectPrefetch(false);
}

void CheckReuseWhileTheForegroundPublishes() {
    const auto address = PrefetchBlocks();
    StartIdlePrefetch();
    Require(PrefetchedNextPeriod(address, 1), "the prefetch did not walk the block");
    BumpCollectEpoch();
    PausedWalk walker(3, [&] { CollectWritesUncached(address, Block); });
    const auto reuses = CollectPrefetchReuses();
    const auto walks = OsWalks();
    Require(CollectWrites(address, Block) != 0 && OsWalks() == walks, "the published foreground walk was not reused");
    const auto credited = CollectPrefetchReuses() - reuses;
    walker.Release();
    Require(credited == 0, "a foreground walk was credited to the prefetch while it was published");
    SetCollectPrefetch(false);
}

void CheckReuseWhileThePrefetchPublishes() {
    const auto address = PrefetchBlocks();
    StartIdlePrefetch();
    BumpCollectEpoch();
    CollectBlocks(address, 1);
    BumpCollectEpoch();
    PausedWalk prefetch(3, [] { BumpCollectEpoch(); }, true);
    const auto reuses = CollectPrefetchReuses();
    const auto walks = OsWalks();
    Require(CollectWrites(address, Block) != 0 && OsWalks() == walks, "the published prefetch walk was not reused");
    const auto credited = CollectPrefetchReuses() - reuses;
    prefetch.Release();
    Require(credited == 1, "the reuse of a prefetched block was not credited while it was published");
    SetCollectPrefetch(false);
}

std::atomic<int> WalksBeforeHold{-1};
std::atomic<bool> PartialWalkHeld{false};
std::atomic<bool> PartialWalkReleased{false};
std::atomic<bool> PartialWalkTimedOut{false};

void HoldPartialWalk(int point) {
    Hook(point);
    if (point != 1 || WalksBeforeHold.fetch_sub(1) != 0) return;
    PartialWalkHeld.store(true);
    if (!WaitUntilSet(PartialWalkReleased)) PartialWalkTimedOut.store(true);
}

void StopPrefetchBetweenParts(std::uint64_t outer) {
    const auto range = outer + Block;
    PartialWalkHeld.store(false);
    PartialWalkReleased.store(false);
    StartIdlePrefetch();
    BumpCollectEpoch();
    CollectBlocks(range + Block, 1);
    Require(CollectWrites(range, 3 * Block) != 0, "the split range's collect failed");
    BumpCollectEpoch();
    WalksBeforeHold.store(1);
    SetObservationHookForTest(&HoldPartialWalk);
    const auto contentions = CollectPrefetchContentions();
    BumpCollectEpoch();
    const bool held = WaitUntilSet(PartialWalkHeld);
    std::uint64_t collected = 0;
    std::thread foreground([&] { collected = CollectWrites(outer, 5 * Block); });
    const bool contended = WaitUntil([&] { return CollectPrefetchContentions() != contentions; });
    PartialWalkReleased.store(true);
    foreground.join();
    SetObservationHookForTest(&Hook);
    Require(held && contended && collected != 0 && !PartialWalkTimedOut.load(), "the prefetch was not stopped between the two parts of its range");
}

void CheckPartialPrefetchIsNotCredited() {
    const auto outer = PrefetchBlocks();
    const auto range = outer + Block;
    StopPrefetchBetweenParts(outer);
    const auto reuses = CollectPrefetchReuses();
    const auto walks = OsWalks();
    Require(CollectWrites(range, 3 * Block) != 0 && OsWalks() == walks, "the wider foreground walk was not reused");
    Require(CollectPrefetchReuses() == reuses, "a range the prefetch walked only in part was credited to it");
    SetCollectPrefetch(false);
}

void CheckOneCollisionBacksOffOnce() {
    StopPrefetchBetweenParts(PrefetchBlocks());
    Require(WaitUntil([] { return CollectPrefetchBackoff() != 0; }), "the prefetch did not back off after a collision");
    const auto backoff = CollectPrefetchBackoff();
    const auto walks = CollectPrefetchWalks();
    for (std::uint64_t bump = 1; bump < backoff; ++bump) {
        BumpCollectEpoch();
        CollectBlocks(Base + 108 * Block, 1);
    }
    Require(CollectPrefetchWalks() == walks, "the prefetch walked during its backoff");
    BumpCollectEpoch();
    Require(WaitUntil([&] { return CollectPrefetchWalks() != walks || CollectPrefetchBackoff() != backoff; }), "the prefetch did not resume after its backoff");
    Require(CollectPrefetchBackoff() == backoff, "one collision made the prefetch back off twice");
    SetCollectPrefetch(false);
}

void CheckPrefetchYieldsUnderContention() {
    const auto busy = Base + 116 * Block;
    WalkTwoRangePeriods(Base + 112 * Block, Base + 114 * Block);
    SetCollectPrefetch(true);
    const auto before = CollectPrefetchWalks();
    {
        PausedWalk walker(1, [&] { CollectWritesUncached(busy, Block); });
        BumpCollectEpoch();
        Require(WaitUntil([] { return CollectPrefetchBackoff() != 0; }), "the prefetch did not yield to the thread holding the tracker lock");
        walker.Release();
    }
    Require(CollectPrefetchWalks() == before, "the prefetch walked although the tracker lock was held");
    SetCollectPrefetch(true);
    BumpCollectEpoch();
    Require(WaitForPrefetch(before), "the prefetch did not resume when uncontended");
    SetCollectPrefetch(false);
}

std::atomic<bool> UnwatchHeld{false};
std::atomic<bool> UnwatchReleased{false};
std::atomic<bool> UnwatchTimedOut{false};

void HoldUnwatch(std::uint64_t, std::size_t) {
    UnwatchHeld.store(true);
    if (!WaitUntilSet(UnwatchReleased)) UnwatchTimedOut.store(true);
}

void CheckPrefetchYieldsToResumedLock() {
    WalkTwoRangePeriods(Base + 112 * Block, Base + 114 * Block);
    SetCollectPrefetch(true);
    SetFreshFailing(true);
    SetUnwatchHook(&HoldUnwatch);
    std::thread writer([] { MarkWritten(Base + 120 * Block, Page); });
    const bool held = WaitUntilSet(UnwatchHeld);
    bool contended = false;
    std::exception_ptr failure;
    try {
        PausedWalk prefetch(1, [] { BumpCollectEpoch(); }, true);
        const auto before = CollectPrefetchContentions();
        UnwatchReleased.store(true);
        contended = WaitUntil([&] { return CollectPrefetchContentions() != before; });
        prefetch.Release();
    } catch (...) {
        failure = std::current_exception();
    }
    UnwatchReleased.store(true);
    writer.join();
    SetUnwatchHook(nullptr);
    SetFreshFailing(false);
    Require(held && !UnwatchTimedOut.load(), "the failed collect did not hold the unwatch hook");
    Require(contended, "a thread taking the suspended tracker lock back was not counted as waiting behind the prefetch");
    if (failure) std::rethrow_exception(failure);
    BumpCollectEpoch();
    Require(WaitUntil([] { return CollectPrefetchBackoff() != 0; }), "the prefetch did not back off for a thread taking the suspended tracker lock back");
    SetCollectPrefetch(false);
}

}

int main(int argc, char** argv) {
    const bool exitDuringPrefetch = argc == 2 && std::string_view(argv[1]) == "--prefetch-at-exit";
#ifndef _WIN32
    static_cast<void>(Fake());
#endif
    if (exitDuringPrefetch && std::atexit(FinishExitWalk) != 0) return 1;
    try {
        SetCollectPrefetch(false);
        SetObservationHookForTest(&Hook);
#ifdef _WIN32
        if (!WriteWatched()) {
            std::cout << "collect memo generation test skipped: the guest arena is not write watched\n";
            return 77;
        }
        const Arena arena;
        if (exitDuringPrefetch) ExitDuringPrefetchWalk();
#else
        if (exitDuringPrefetch) ExitDuringPrefetchWalk();
        CheckMemoHitDuringWalk();
        CheckFailedWalkIsRetried();
        CheckSubBlockCollectThatCannotWidenIsObservedOnce();
#endif
        if (argc == 2) {
            const std::string selected = argv[1];
            if (selected == "--interior") CheckInteriorCoverageAfterRingEviction();
            else if (selected == "--unions") {
                CheckAdjacentCoverage();
                CheckOverlappingCoverage();
            } else if (selected == "--invalidation") {
                CheckCoverageGapsAndInvalidations();
                CheckCoverageThreadAndDriverWrites();
            } else throw std::runtime_error("unknown collect coverage test");
            std::cout << "collect coverage test passed\n";
            return 0;
        }
        CheckPartialGroupIsNotAHit();
        CheckUnalignedRepeatReachesKernelOnce();
        CheckUncachedWalksKeepCachedEntries();
        CheckNeighbouringBlockStoreIsFound();
        CheckInvalidationReachesBlockKeyedEntry();
        CheckThreadWithoutEpochWalksEveryTime();
        CheckStoreInNewEpochIsFound();
        CheckOwnersShareOneWalk();
        CheckRunsAreWalkedOnce();
        CheckLaterThreadReusesWalk();
        CheckEarlierWalkDoesNotAnswerLaterEpoch();
        CheckHitDuringWalkReturnsStable();
        CheckNoHitBeforePublication(1);
        CheckNoHitBeforePublication(2);
        CheckWaiterNeedingLaterTickWalks();
        CheckMappingChangeForcesWalk();
        CheckFailedRequestPublishesNothing();
#ifdef _WIN32
        CheckRefusedRequestIsWalkedOnce();
        CheckEarlierComparedPagesDoNotBlockMemo();
#endif
        CheckSharedWalks();
        CheckStoreAfterSubmit();
        CheckGpuUseSharesWalks();
        CheckPrefetchAnswersNextPeriod();
        CheckReusedPrefetchDoesNotBackOff(100);
        CheckReusedPrefetchDoesNotBackOff(2048);
        CheckUnusedPrefetchBacksOff();
        CheckForegroundWalkIsNotPrefetchReuse();
        CheckReuseWhileTheForegroundPublishes();
        CheckReuseWhileThePrefetchPublishes();
        CheckPartialPrefetchIsNotCredited();
        CheckOneCollisionBacksOffOnce();
        CheckPrefetchYieldsUnderContention();
        CheckPrefetchYieldsToResumedLock();
    } catch (const std::exception& error) {
        std::cerr << "collect memo generation test failed: " << error.what() << "\n";
        return 1;
    }
    std::cout << "collect memo generation test passed\n";
    return 0;
}
