#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_GUESTMIRROR_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_GUESTMIRROR_HPP

#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ResidentMirror.hpp"
#include "BdaAbi.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace AgcDriver {
class GuestPushPages;
class PushSubscription;
}

namespace AgcDriver::Graphics {

class Buffer;
class Recorder;

class GuestMirrorTable {
public:
    static constexpr std::uint64_t BlockBytes = 65536;
    static constexpr std::uint64_t PageBytes = 4096;
    static constexpr std::uint32_t NotResident = 0;

    enum class State : std::uint8_t { Absent, Requested, Binding, Bound, Resident, Retiring, Unbinding, Waiting, Refused };

    struct Retired {
        std::uint64_t block = 0;
        std::uint32_t slot = 0;
    };

    struct Counts {
        std::uint64_t requested = 0;
        std::uint64_t bound = 0;
        std::uint64_t filled = 0;
        std::uint64_t retired = 0;
        std::uint64_t refused = 0;
        std::uint64_t allowed = 0;
        std::uint64_t unbound = 0;
    };

    GuestMirrorTable(std::uint64_t base, std::uint64_t bytes, std::uint32_t slots);

    std::uint64_t Base() const { return base; }
    std::uint64_t Bytes() const { return blocks * BlockBytes; }
    std::uint64_t Blocks() const { return blocks; }
    std::uint32_t Slots() const { return slots; }
    std::uint32_t FreeSlots() const { return static_cast<std::uint32_t>(free.size()); }
    std::optional<std::uint64_t> BlockOf(std::uint64_t address) const;
    bool Contains(std::uint64_t begin, std::uint64_t end) const;
    State StateOf(std::uint64_t block) const;
    bool Refused(std::uint64_t block) const;
    bool AllRefused(std::uint64_t firstBlock, std::uint64_t lastBlock) const;
    std::uint32_t Entry(std::uint64_t block) const { return entries[block]; }
    std::uint32_t DeviceEntry(std::uint64_t block) const;
    bool PutOff(std::uint64_t block);
    bool TakeBack(std::uint64_t block);
    bool Waiting(std::uint64_t block) const { return waiting.contains(block); }
    std::vector<std::uint64_t> WaitingWithin(std::uint64_t firstBlock, std::uint64_t lastBlock) const;
    bool Joinable(std::uint64_t firstBlock, std::uint64_t lastBlock) const;
    std::size_t WaitingBlocks() const { return waiting.size(); }
    std::span<const std::uint32_t> Entries() const { return entries; }
    std::uint64_t Stamp(std::uint64_t block) const;
    bool ResidentRange(std::uint64_t begin, std::uint64_t end) const;
    std::size_t ResidentBlocks() const { return resident.size(); }
    std::size_t Freeing() const { return retiring.size() + unbinding; }

    bool Request(std::uint64_t block);
    std::vector<std::uint64_t> Requests() const;
    std::optional<std::uint32_t> Bind(std::uint64_t block);
    void Bound(std::uint64_t block);
    void BindFailed(std::uint64_t block);
    std::vector<std::uint64_t> BoundBlocks() const;
    void Fill(std::uint64_t block, std::uint64_t stamp);
    void Touch(std::uint64_t block, std::uint64_t stamp);
    bool Retire(std::uint64_t block, std::uint64_t serial);
    std::vector<Retired> TakeRetired(std::uint64_t completedThrough);
    void Unbound(std::uint64_t block);
    void UnbindFailed(std::uint64_t block);
    void BindUnconfirmed(std::uint64_t block);
    void Pin(std::uint64_t block);
    void Unpin(std::uint64_t block, std::uint64_t serial);
    bool Pinned(std::uint64_t block) const { return pins.contains(block); }
    std::vector<std::uint64_t> ResidentOutside(std::span<const std::pair<std::uint64_t, std::uint64_t>> covered) const;
    std::vector<std::uint64_t> ResidentWithin(std::uint64_t firstBlock, std::uint64_t lastBlock) const;
    std::vector<std::uint64_t> Refuse(std::uint64_t firstBlock, std::uint64_t lastBlock);
    std::vector<std::pair<std::uint64_t, std::uint64_t>> RefusedRuns(std::uint64_t firstBlock, std::uint64_t lastBlock) const;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> Allow(std::uint64_t firstBlock, std::uint64_t lastBlock);
    std::optional<std::uint64_t> Oldest(std::uint64_t before) const;
    Counts Totals() const { return counts; }

private:
    struct Info {
        State state = State::Absent;
        std::uint32_t slot = 0;
        std::uint64_t stamp = 0;
        std::uint64_t serial = 0;
    };
    Info* find(std::uint64_t block);
    const Info* find(std::uint64_t block) const;
    void setRefused(std::uint64_t firstBlock, std::uint64_t lastBlock);

    std::uint64_t base;
    std::uint64_t blocks;
    std::uint32_t slots;
    std::vector<std::uint32_t> entries;
    std::vector<std::uint64_t> refused;
    std::vector<std::uint32_t> free;
    std::unordered_map<std::uint64_t, Info> infos;
    std::set<std::pair<std::uint64_t, std::uint64_t>> byAge;
    std::set<std::uint64_t> resident;
    std::set<std::uint64_t> bound;
    std::set<std::uint64_t> retiring;
    std::set<std::uint64_t> waiting;
    std::unordered_map<std::uint64_t, std::uint32_t> pins;
    std::deque<std::uint64_t> requests;
    std::size_t unbinding = 0;
    Counts counts;
};

class GuestMirrorWaits {
public:
    static constexpr std::uint64_t FirstWait = 16;
    static constexpr std::uint64_t LongestWait = 4096;
    static constexpr std::uint64_t SettledAfter = 1024;
    static constexpr std::uint64_t CheckedAfter = 8192;
    static constexpr std::uint64_t LongestCheck = 65536;

    enum class Wake : std::uint8_t { Now, CheckAgain, Missed };

    static std::uint64_t CheckDelay(std::uint64_t block, std::uint64_t interval);
    void PutOff(std::uint64_t block, std::uint64_t now);
    std::vector<std::uint64_t> Due(std::uint64_t now, std::size_t most);
    void AwaitEnd(std::uint64_t block, std::uint64_t now);
    Wake Free(std::uint64_t block, std::uint64_t now);
    void Woken(std::uint64_t block, std::uint64_t now);
    void Ended(std::uint64_t firstBlock, std::uint64_t lastBlock);
    void Forget(std::uint64_t firstBlock, std::uint64_t lastBlock);
    std::size_t Size() const { return entries.size(); }

private:
    struct Entry {
        std::uint64_t wait = 0;
        std::uint64_t from = 0;
        std::uint64_t settled = 0;
        std::uint64_t check = CheckedAfter;
        bool waiting = false;
        bool asleep = false;
        bool suspected = false;
        std::optional<std::uint64_t> due;
    };
    using Entries = std::map<std::uint64_t, Entry>;
    void setDue(std::uint64_t block, Entry& entry, std::optional<std::uint64_t> at);

    Entries entries;
    std::set<std::pair<std::uint64_t, std::uint64_t>> queue;
};

class GuestMirrorOldWork {
public:
    void Add(std::uint64_t firstBlock, std::uint64_t lastBlock, std::uint64_t serial);
    void Complete(std::uint64_t through);
    bool Awaits(std::uint64_t block, std::uint64_t completed) const;
    std::size_t Size() const { return runs.size(); }

private:
    struct Run {
        std::uint64_t lastBlock = 0;
        std::uint64_t serial = 0;
    };
    std::map<std::uint64_t, Run> runs;
    std::uint64_t completed = 0;
};

class GuestMirror : public std::enable_shared_from_this<GuestMirror> {
public:
    struct Statistics {
        GuestMirrorTable::Counts table;
        std::uint64_t fillBytes = 0;
        std::uint64_t pageUploads = 0;
        std::uint64_t pageBytes = 0;
        std::uint64_t served = 0;
        std::uint64_t missedViews = 0;
        std::uint64_t shaderMisses = 0;
        std::uint64_t evicted = 0;
        std::uint64_t shaderHits = 0;
        std::uint64_t orderedBinds = 0;
        std::uint64_t threadBinds = 0;
        std::uint64_t sparseQueueSubmits = 0;
        std::uint64_t graphicsQueueSubmits = 0;
        std::uint64_t firstUses = 0;
        std::uint64_t heldArms = 0;
        std::uint64_t postponedArms = 0;
        std::uint64_t woken = 0;
        std::uint64_t missedEnds = 0;
        std::uint64_t deferredViews = 0;
        std::uint64_t waitingBlocks = 0;
        std::uint64_t reused = 0;
        std::uint64_t reclaimed = 0;
        std::uint64_t residentBlocks = 0;
        std::uint64_t epoch = 0;
    };

    static bool Enabled();
    static std::shared_ptr<GuestMirror> For(const Context& context);
    static std::shared_ptr<GuestMirror> Existing(VkDevice device);
    static void ServiceActive(Recorder& recorder);
    static std::uint64_t ReclaimForHeap(std::uint64_t bytes);
    static void SetSpanForTests(std::uint64_t bytes);
    static void SetEnabledForTests(std::optional<bool> enabled);
    static void SetGraphicsQueueBindsForTests(bool enabled);
    static void SetBeforeRecordForTests(std::function<void()> action);
    static void RunBeforeRecordForTests();
    static void SetAfterArmForTests(std::function<void()> action);
    static void SetClockForTests(std::optional<std::uint64_t> milliseconds);
    static bool Possible(const Context& context);
    static bool Armable(std::uint64_t address);

    ~GuestMirror();
    GuestMirror(const GuestMirror&) = delete;
    GuestMirror& operator=(const GuestMirror&) = delete;

    VkBuffer Handle() const { return buffer; }
    VkDeviceAddress Address() const { return address; }
    std::uint64_t Base() const { return base; }
    std::uint64_t Bytes() const { return bytes; }
    std::uint64_t Blocks() const { return bytes / GuestMirrorTable::BlockBytes; }
    VkDeviceAddress TableAddress() const;
    std::uint64_t Epoch() const;
    bool Contains(std::uint64_t begin, std::uint64_t end) const;
    bool ResidentNow(std::uint64_t begin, std::uint64_t end) const;
    bool AnyRefused(std::uint64_t begin, std::uint64_t end) const;
    enum class Deferral : std::uint8_t { Refused, Waiting, Deferred };
    Deferral Defers(std::uint64_t begin, std::uint64_t end);
    bool Demand(std::uint64_t begin, std::uint64_t end);
    void Request(std::uint64_t begin, std::uint64_t end);
    void NoteMisses(std::span<const std::uint32_t> blocks, std::uint32_t total);
    void NoteGpuWrite(std::uint64_t begin, std::uint64_t end);

    void AllowRemapped(Recorder& recorder);
    std::uint64_t Clears() const { return clears.load(std::memory_order_acquire); }
    void Service(Recorder& recorder);
    bool Settle(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs, Recorder& recorder);
    void Unpin(std::span<const std::uint64_t> blocks);
    void Close();
    bool Serve(std::uint64_t begin, std::uint64_t end, Recorder& recorder);
    bool ServeReused(std::uint64_t begin, std::uint64_t end, Recorder& recorder);
    bool EnsureCurrent(Recorder& recorder, std::uint64_t address, std::uint64_t bytes);
    void NoteHits(std::span<const std::uint32_t> blocks);
    void Refuse(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs, Recorder& recorder);
    bool FirstRefusal(std::uint64_t key);
    void WaitIdleForTests();
    Statistics Counters() const;
    GuestMirrorTable::State StateForTests(std::uint64_t address) const;

private:
    GuestMirror(const Context& context, std::uint64_t base, std::uint64_t bytes, std::uint32_t slots);
    struct Job {
        std::vector<std::pair<std::uint64_t, std::uint32_t>> binds;
        std::vector<std::pair<std::uint64_t, std::uint32_t>> unbinds;
    };
    struct Work;
    struct Unrecorded {
        std::map<std::uint64_t, std::uint32_t> pages;
        std::vector<std::uint64_t> entries;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> runs;
        bool clearTable = false;
    };
    void noteUnrecorded(const Unrecorded& lost);
    void redoUnrecorded(Work& work);
    void recordAll(Work& work, Recorder& recorder, bool service);
    void binder();
    bool submit(const Job& job);
    void retire(std::uint64_t block, Recorder& recorder);
    void refuseNoted(Recorder& recorder);
    void refuseRuns(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs, Recorder& recorder);
    enum class Arming : std::uint8_t { Armed, Held, Postponed, Refused };
    Arming arm(std::uint64_t begin, std::uint64_t end);
    Arming armNow(GuestPushPages& pages, std::uint64_t begin, std::uint64_t end);
    void putOff(std::uint64_t block, Arming arming, Recorder& recorder);
    void takeBack(std::uint64_t block);
    void takeEnds();
    void wakeWaiting();
    void uploadPages(Work& work, Recorder& recorder);
    void dropUnreadable(Recorder& recorder);
    void dropAliased(Recorder& recorder);
    std::vector<std::pair<std::uint64_t, std::uint64_t>> lostRuns(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs) const;
    void copyLost(std::span<const std::pair<std::uint64_t, std::uint64_t>> lost, Recorder& recorder);
    bool pin(std::uint64_t firstBlock, std::uint64_t lastBlock);
    void unbindsFailed(std::span<const std::pair<std::uint64_t, std::uint32_t>> unbinds);
    void schedule(Recorder& recorder);
    void bindOrdered(Recorder& recorder, std::vector<std::pair<std::uint64_t, std::uint32_t>>& binds);
    std::uint64_t reclaim(std::uint64_t bytes, Recorder& recorder);
    void noteQueue(bool sparseQueue);
    void noteBindFailure(const std::exception& error);
    void fillBound(Work& work, Recorder& recorder);
    void record(Work& work, Recorder& recorder);
    void report();
    void release() noexcept;

    Context context;
    std::uint64_t base = 0;
    std::uint64_t bytes = 0;
    std::uint64_t reserved = 0;
    std::uint64_t reservedBytes = 0;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceAddress address = 0;
    std::uint32_t memoryType = 0;
    std::shared_ptr<Buffer> table;
    bool tableCleared = false;
    std::unique_ptr<PushSubscription> subscription;
    mutable std::mutex mutex;
    GuestMirrorTable state;
    std::shared_ptr<ResidentMemory> memory;
    std::vector<ResidentBlock> blocks;
    std::vector<std::pair<std::uint64_t, std::uint32_t>> tableChanges;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> tableRuns;
    GuestMirrorOldWork oldWork;
    std::uint64_t allowedGeneration = 0;
    std::atomic<std::uint64_t> clears;
    std::mutex unrecordedMutex;
    Unrecorded unrecorded;
    std::atomic<bool> anyUnrecorded{false};
    std::uint64_t epoch = 1;
    std::unordered_map<std::uint64_t, bool> refusedKeys;
    GuestMirrorWaits waits;
    std::uint64_t endsTaken = 0;
    std::uint64_t endsLost = 0;
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> endsRead;
    std::mutex observedMutex;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> observed;
    std::deque<Job> jobs;
    std::size_t jobsRunning = 0;
    std::condition_variable wake;
    std::condition_variable idle;
    std::atomic<bool> stopping{false};
    bool bindFailed = false;
    bool closed = false;
    std::uint64_t mappingGeneration = 0;
    std::uint64_t aliasSerial = 0;
    std::chrono::steady_clock::time_point unbindPausedUntil{};
    std::chrono::steady_clock::time_point bindPausedUntil{};
    Statistics statistics;
    std::uint64_t reportedAt = 0;
    VkSemaphore timeline = VK_NULL_HANDLE;
    bool timelineTried = false;
    std::uint64_t timelineValue = 0;
    std::uint64_t timelineAwaited = 0;
    std::uint64_t hitStamp = 0;
    bool queueReported = false;
    std::thread worker;
};

class GuestMirrorUse {
public:
    GuestMirrorUse();
    ~GuestMirrorUse();
    GuestMirrorUse(const GuestMirrorUse&) = delete;
    GuestMirrorUse& operator=(const GuestMirrorUse&) = delete;

    static GuestMirrorUse* Current();
    std::vector<std::uint64_t>& Blocks(const std::shared_ptr<GuestMirror>& mirror);

private:
    GuestMirrorUse* outer = nullptr;
    std::vector<std::pair<std::shared_ptr<GuestMirror>, std::vector<std::uint64_t>>> held;
};

void ClearGuestMirror(VkDevice device);
std::uint64_t GuestMirrorSerial(const Context& context, std::uint64_t address, std::size_t bytes);

}

#endif
