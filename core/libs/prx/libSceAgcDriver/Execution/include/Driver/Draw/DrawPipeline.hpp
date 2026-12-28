#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_DRAW_DRAWPIPELINE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_DRAW_DRAWPIPELINE_HPP

#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <type_traits>
#include <span>
#include <unordered_map>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver {

class FrameTiming;

}

namespace AgcDriver::DriverDetail {

class DrawPipeline {
    friend struct DrawPipelineReportProbe;
public:
    using Commit = std::function<void()>;
    using Range = std::pair<std::uint64_t, std::uint64_t>;
    struct Watch {
        std::uint64_t retired = 0;
        std::size_t items = 0;
        std::vector<Range> writes;
        Watch() = default;
        Watch(std::uint64_t retired, std::size_t items) : retired(retired), items(items) {}
        Watch(Watch&& other) noexcept : retired(other.retired), items(other.items), writes(std::move(other.writes)), pinned(std::exchange(other.pinned, nullptr)) {}
        Watch(const Watch&) = delete;
        Watch& operator=(const Watch&) = delete;
        ~Watch();
    private:
        friend class DrawPipeline;
        DrawPipeline* pinned = nullptr;
    };
    enum class DrainReason : std::uint8_t { Packet, Flush, Labels, Capture, Indirect, Submission, Count };
    enum class QueuedWrite : std::uint8_t { None, Stored, Unknown };
    enum class CommitKind : std::uint8_t { Other, Draw, IndirectDraw, ColorMetadata, Dispatch, SampleDump, DmaFill, DmaWrite, DmaCopy, Store, EndOfPipe, Seal, SubmitEnd, Completion, BufferFill, Count };

    static DrawPipeline& Queue0();
    static std::size_t Depth();
    static std::size_t ResumeDepth();
    static std::size_t QueuedItems();
    static bool DueCheckQueuedBehindCommit();
    class ActiveFlag {
    public:
        operator bool() const;
        ActiveFlag& operator=(bool active);
    };
    static ActiveFlag Active() { return {}; }
    static bool ReadsBehindQueue();
    static std::atomic<std::uint64_t>& EpochToken();
    static void FollowEpoch(std::uint64_t token);
    static void NoteEpochSince(std::uint64_t token, std::uint64_t since);
    static unsigned Committers();

    void Enqueue(Commit commit, std::vector<Range> writes, std::uint64_t labelAddress = 0, std::vector<std::byte> labelBytes = {}, std::vector<Range> reads = {}, bool draw = false);
    void Enqueue(CommitKind kind, Commit commit, std::vector<Range> writes, std::uint64_t labelAddress = 0, std::vector<std::byte> labelBytes = {}, std::vector<Range> reads = {}, bool draw = false);
    void EnqueueStore(Commit commit, std::uint64_t address, std::vector<std::byte> bytes);
    template<typename TCommit>
    void EnqueuePooled(CommitKind kind, TCommit commit, std::vector<Range> writes) {
        auto* slot = CommitPool<TCommit>::Take(std::move(commit));
        Item item{[slot] { (*slot->commit)(); }, std::move(writes)};
        item.kind = kind;
        item.pooled = {slot, &CommitPool<TCommit>::Give};
        enqueue(std::move(item));
    }
    static std::vector<Range> SpareWrites();
    static void NoteDrawKey(std::uint64_t key, std::uint64_t shape);
    void Drain(DrainReason reason, std::uint32_t opcode = 0x100, const char* site = nullptr);
    void DrainWrites(std::span<const Range> ranges, DrainReason reason, std::uint32_t opcode = 0x100, const char* site = nullptr);
    void Stop();
    void ReleaseRetired();
    static std::uint64_t DrainRequestsByOpcode(std::uint32_t opcode);
    struct HandoffCounts {
        std::uint64_t committerWakes = 0;
        std::uint64_t fullWaits = 0;
        std::uint64_t producerWakes = 0;
    };
    static HandoffCounts Handoffs();
    static std::uint64_t DrainRequestsByReason(DrainReason reason);
    bool Busy() const;
    std::size_t Outstanding() const { return outstanding.load(std::memory_order_acquire); }
    bool Overlaps(std::uint64_t address, std::size_t bytes);
    bool OverlapsAny(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges);
    bool OverlapsExcept(CommitKind kind, std::uint64_t address, std::size_t bytes);
    static bool CountedWatch();
    std::uint64_t CountedLookups() const { return countedLookups.load(std::memory_order_relaxed); }
    Watch WatchWrites();
    bool WrittenSince(Watch& watch, const std::vector<Range>& reads);
    std::uint64_t Retired() const { return retiredItems.load(std::memory_order_acquire); }
    std::uint64_t ProducerWaits() const { return producerWaits.load(std::memory_order_acquire); }
    std::uint64_t DrainWaits() const { return drainWaits.load(std::memory_order_acquire); }
    void NoteDecodeDrain() { decodeDrains.fetch_add(1, std::memory_order_relaxed); }
    std::uint64_t DecodeDrains() const { return decodeDrains.load(std::memory_order_relaxed); }
    void NoteDecodeDrainSkip() { decodeDrainSkips.fetch_add(1, std::memory_order_relaxed); }
    std::uint64_t DecodeDrainSkips() const { return decodeDrainSkips.load(std::memory_order_relaxed); }
    std::optional<std::uint64_t> PendingLabel(std::uint64_t address, std::size_t bytes);
    static bool HeldReads(std::uint64_t address, std::size_t bytes);
    std::uint64_t CommitterThread() const { return committerThread.load(std::memory_order_acquire); }
    static std::uint64_t HeldReadQueries();
    void ReleaseRunningReads();
    QueuedWrite StoredBytes(std::uint64_t address, std::size_t bytes, std::span<std::byte> out);
    bool LeavesBytes(std::uint64_t address, std::span<const std::byte> bytes, std::vector<Range>* unwritten = nullptr);
    static bool HoldsKnownStores() { return knownStores.load(std::memory_order_acquire) != 0; }

    static bool MetadataPassesPipelined();
    static void CountPipelinedMetadataPass();
    static std::uint64_t PipelinedMetadataPasses();
    static std::uint64_t CommitClockReads();
    static FrameTiming* BackgroundTiming();
    static FrameTiming* ThreadTiming();
private:
    template<typename TCommit>
    class CommitPool {
    public:
        struct Slot {
            std::optional<TCommit> commit;
            Slot* nextIdle = nullptr;
        };
        static Slot* Take(TCommit&& commit) {
            static_assert(std::is_nothrow_move_constructible_v<TCommit>);
            auto& pool = Get();
            Slot* slot = nullptr;
            {
                std::lock_guard lock(pool.mutex);
                if (pool.idle == nullptr) {
                    slot = &pool.slots.emplace_back();
                } else {
                    slot = pool.idle;
                    pool.idle = slot->nextIdle;
                }
            }
            slot->commit.emplace(std::move(commit));
            return slot;
        }
        static void Give(void* released) noexcept {
            auto* slot = static_cast<Slot*>(released);
            slot->commit.reset();
            auto& pool = Get();
            std::lock_guard lock(pool.mutex);
            slot->nextIdle = pool.idle;
            pool.idle = slot;
        }
    private:
        static CommitPool& Get() {
            static auto* pool = new CommitPool;
            return *pool;
        }
        AgcDriver::Mutex mutex;
        std::deque<Slot> slots;
        Slot* idle = nullptr;
    };
    struct Item {
        Commit commit;
        std::vector<Range> writes;
        std::uint64_t labelAddress = 0;
        std::vector<std::byte> labelBytes;
        std::vector<Range> reads;
        bool draw = false;
        bool store = false;
        CommitKind kind = CommitKind::Other;
        std::unique_ptr<void, void (*)(void*)> pooled{nullptr, nullptr};
    };
    DrawPipeline() = default;
    void enqueue(Item item);
    static void keepSpareWrites(std::vector<Item>& reclaimed, std::vector<std::vector<Range>>& spares) noexcept;
    void run();
    void rethrowFailure();
    void countDrainRequest(DrainReason reason, std::uint32_t opcode);
    void countDrain(DrainReason reason, std::uint32_t opcode, std::chrono::steady_clock::time_point start);
    void reportIfDue(std::chrono::steady_clock::time_point now);
    void report(std::chrono::steady_clock::time_point now);
    void countWrites(const std::vector<Range>& writes, bool added);
    void releaseWatch(Watch& watch);
    void unpinWatch(Watch& watch);

    std::mutex mutex;
    std::condition_variable wake;
    std::condition_variable idle;
    std::deque<Item> items;
    std::vector<std::pair<Range, std::uint32_t>> queuedWrites;
    std::vector<Item> retired;
    std::uint64_t reclaimedItems = 0;
    std::size_t watchers = 0;
    std::atomic<std::uint64_t> countedLookups{0};
    std::exception_ptr failure;
    std::atomic<std::size_t> outstanding{0};
    std::atomic<std::uint64_t> committerThread{0};
    std::atomic<std::uint64_t> retiredItems{0};
    std::atomic<std::uint64_t> producerWaits{0};
    std::atomic<std::uint64_t> drainWaits{0};
    std::atomic<std::uint64_t> committerWakes{0};
    std::atomic<std::uint64_t> producerWakes{0};
    std::atomic<std::uint64_t> decodeDrains{0};
    std::atomic<std::uint64_t> decodeDrainSkips{0};
    std::uint64_t reportedDecodeDrains = 0;
    std::uint64_t reportedDecodeDrainSkips = 0;
    std::uint32_t producersWaiting = 0;
    std::uint32_t drainersWaiting = 0;
    std::uint64_t retirementAwaited = std::numeric_limits<std::uint64_t>::max();
    bool committerWaiting = false;
    bool stopped = false;
    bool closing = false;
    std::uint64_t wakes = 0;
    std::uint64_t lockWaitNs = 0;
    std::thread thread;
    std::uint64_t commits = 0;
    std::uint64_t commitNs = 0;
    std::uint64_t commitErrors = 0;
    std::uint64_t enqueued = 0;
    std::uint64_t fullWaitNs = 0;
    std::array<std::uint64_t, static_cast<std::size_t>(DrainReason::Count)> drains{};
    std::array<std::uint64_t, static_cast<std::size_t>(DrainReason::Count)> drainWaitNs{};
    std::array<std::uint64_t, 257> drainOpcodes{};
    std::array<std::atomic<std::uint64_t>, 257> drainRequests{};
    std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(DrainReason::Count)> reasonRequests{};
    std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(CommitKind::Count)> kindCommits{};
    std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(CommitKind::Count)> kindNs{};
    static std::atomic<std::uint64_t> knownStores;
    std::uint64_t depthSum = 0;
    std::chrono::steady_clock::time_point lastReport = std::chrono::steady_clock::now();
};

class DrawFinisher {
public:
    using Job = std::function<void()>;
    using Range = std::pair<std::uint64_t, std::uint64_t>;
    struct Pending {
        std::uint64_t key = 0;
        std::uint64_t shape = 0;
        bool unknown = true;
        std::vector<Range> writes;
        std::uint64_t labelAddress = 0;
        std::vector<std::byte> labelBytes;
        bool countedUnknown = false;
        std::vector<Range> countedWrites;
    };
    struct PendingBlockCounts {
        std::uint64_t answered = 0, verified = 0;
    };
    static bool PendingWriteBlocks();
    static bool VerifyPendingWriteBlocks();
    static PendingBlockCounts PendingBlockTotals();
    enum class LabelLookup : std::uint8_t { NotHeld, Value, Unknown };
    static bool Overlap();
    bool PendingOverlaps(std::uint64_t begin, std::uint64_t end);
    LabelLookup PendingLabel(std::uint64_t address, std::size_t bytes, std::uint64_t& value);
    bool PendingOverlapsAny(std::span<const Range> ranges);
    bool PendingKey(std::uint64_t key, std::uint64_t shape);
    enum class DrainSite : std::uint32_t { Lookup, Reads, Packet, Kept, Commit, Count };
    static void NoteDrain(DrainSite site, bool drained);
    static std::string DrainText();
    static void NoteDrainedOpcode(std::uint32_t opcode, bool besideCommits);
    static void GuardStores();
    static void UnguardStores();
    static std::uint64_t UnorderedStores();
    static void HoldJobsUntilDrainForTest(bool hold);
    static DrawFinisher& Get();
    static bool Enabled();
    static bool OnFinisherThread();
    static bool Busy() { return outstanding.load(std::memory_order_acquire) != 0; }
    void Enqueue(Job job);
    void Enqueue(Job job, Pending held);
    void Drain();
    void Settle();
    void ReleaseRan();

private:
    DrawFinisher() = default;
    void run();
    inline static std::atomic<std::size_t> outstanding{0};
    inline static std::atomic<bool> holdJobsUntilDrain{false};
    inline static std::atomic<bool> drainRequested{false};
    std::mutex mutex;
    std::condition_variable wake;
    std::condition_variable idle;
    std::deque<Job> jobs;
    std::deque<Pending> pending;
    void countPendingWrites(Pending& held);
    void uncountPendingWrites(Pending& held);
    bool pendingBlocksClear(std::span<const Range> ranges) const;
    std::unordered_map<std::uint64_t, std::uint32_t> pendingWriteBlocks;
    std::size_t pendingUnknownJobs = 0;
    std::size_t pendingWideRanges = 0;
    std::vector<Job> ran;
    std::exception_ptr failure;
    bool running = false;
    bool sleeping = false;
    std::thread thread;
};

}

#endif
