#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_DRAW_DRAWPIPELINE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_DRAW_DRAWPIPELINE_HPP

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include <span>
#include <unordered_map>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {
struct WavefrontDrawSpec;
}

namespace AgcDriver::DriverDetail {

struct AtomicWriteFilter {
    static constexpr std::size_t Buckets = 256;
    static constexpr std::uint64_t SmallShift = 16;
    static constexpr std::uint64_t LargeShift = 24;
    static constexpr std::uint64_t MaxBucketSpan = 16;

    std::array<std::atomic<std::uint32_t>, Buckets> smallBuckets{};
    std::array<std::atomic<std::uint32_t>, Buckets> largeBuckets{};
    std::atomic<std::uint32_t> hugeCount{0};

    static std::size_t bucketOf(std::uint64_t page) {
        return static_cast<std::size_t>(((page ^ (page >> 23u)) * 0x9e3779b97f4a7c15ull) >> 56u);
    }

    void NoteRange(std::uint64_t begin, std::uint64_t end, bool added) {
        if (end <= begin) return;
        const std::uint32_t delta = added ? 1u : static_cast<std::uint32_t>(-1);
        const auto s0 = begin >> SmallShift;
        const auto s1 = (end - 1u) >> SmallShift;
        if (s1 - s0 < MaxBucketSpan) {
            for (auto p = s0; p <= s1; ++p) smallBuckets[bucketOf(p)].fetch_add(delta, std::memory_order_release);
            return;
        }
        const auto l0 = begin >> LargeShift;
        const auto l1 = (end - 1u) >> LargeShift;
        if (l1 - l0 < MaxBucketSpan) {
            for (auto p = l0; p <= l1; ++p) largeBuckets[bucketOf(p)].fetch_add(delta, std::memory_order_release);
            return;
        }
        hugeCount.fetch_add(delta, std::memory_order_release);
    }

    void NoteUnknown(bool added) {
        const std::uint32_t delta = added ? 1u : static_cast<std::uint32_t>(-1);
        hugeCount.fetch_add(delta, std::memory_order_release);
    }

    bool MayOverlap(std::uint64_t begin, std::uint64_t end) const {
        if (end <= begin) return false;
        if (hugeCount.load(std::memory_order_acquire) != 0) return true;
        const auto s0 = begin >> SmallShift;
        const auto s1 = (end - 1u) >> SmallShift;
        if (s1 - s0 >= MaxBucketSpan) return true;
        for (auto p = s0; p <= s1; ++p) {
            if (smallBuckets[bucketOf(p)].load(std::memory_order_acquire) != 0) return true;
        }
        const auto l0 = begin >> LargeShift;
        const auto l1 = (end - 1u) >> LargeShift;
        if (l1 - l0 >= MaxBucketSpan) return true;
        for (auto p = l0; p <= l1; ++p) {
            if (largeBuckets[bucketOf(p)].load(std::memory_order_acquire) != 0) return true;
        }
        return false;
    }

    bool MayOverlapAny(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) const {
        if (ranges.empty()) return false;
        if (hugeCount.load(std::memory_order_acquire) != 0) return true;
        for (const auto& [begin, end] : ranges) {
            if (MayOverlap(begin, end)) return true;
        }
        return false;
    }
};

class DrawPipeline {
    friend struct DrawPipelineReportProbe;
public:
    using Commit = std::function<void()>;
    using Range = std::pair<std::uint64_t, std::uint64_t>;
    struct FastLabelEntry {
        std::uint64_t address = 0;
        std::array<std::byte, 8> bytes{};
        std::uint8_t size = 0;
        std::uint8_t opcode = 0;
    };
    using FastLabelBatchFn = void(*)(void* context, std::uint32_t queue, std::span<const FastLabelEntry> labels);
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
    class ActiveFlag {
    public:
        operator bool() const;
        ActiveFlag& operator=(bool active);
    };
    static ActiveFlag Active() { return {}; }
    static std::atomic<std::uint64_t>& EpochToken();
    static void FollowEpoch(std::uint64_t token);
    static void NoteEpochSince(std::uint64_t token, std::uint64_t since, bool bump = true);
    static unsigned Committers();

    using WavefrontPrepareFn = std::function<bool(Graphics::WavefrontDrawSpec&)>;
    void Enqueue(Commit commit, std::vector<Range> writes, std::uint64_t labelAddress = 0, std::vector<std::byte> labelBytes = {}, std::vector<Range> reads = {}, bool draw = false);
    void Enqueue(CommitKind kind, Commit commit, std::vector<Range> writes, std::uint64_t labelAddress = 0, std::vector<std::byte> labelBytes = {}, std::vector<Range> reads = {}, bool draw = false, WavefrontPrepareFn wavefrontPrepare = {});
    void EnqueueLabel(CommitKind kind, Commit commit, std::uint64_t address, std::span<const std::byte> bytes);
    void EnqueueFastLabel(FastLabelBatchFn fn, void* context, std::uint32_t queue, std::uint8_t opcode, std::uint64_t address, std::span<const std::byte> bytes);
    void EnqueueFastLabelBatch(FastLabelBatchFn fn, void* context, std::uint32_t queue, std::span<const FastLabelEntry> labels);
    void EnqueueStore(Commit commit, std::uint64_t address, std::vector<std::byte> bytes);
    static void NoteDrawKey(std::uint64_t key, std::uint64_t shape);
    void Drain(DrainReason reason, std::uint32_t opcode = 0x100, const char* site = nullptr);
    void Stop();
    void ReleaseRetired();
    static std::uint64_t DrainRequestsByOpcode(std::uint32_t opcode);
    static std::uint64_t DrainRequestsByReason(DrainReason reason);
    bool Busy() const;
    std::size_t Outstanding() const { return outstanding.load(std::memory_order_acquire); }
    bool Overlaps(std::uint64_t address, std::size_t bytes);
    bool OverlapsAny(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges);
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

    static bool MetadataPassesPipelined();
    static void CountPipelinedMetadataPass();
    static std::uint64_t PipelinedMetadataPasses();
    static std::uint64_t CommitClockReads();
private:
    struct Item {
        Commit commit;
        WavefrontPrepareFn wavefrontPrepare;
        std::vector<Range> writes;
        std::uint64_t labelAddress = 0;
        std::vector<std::byte> labelBytes;
        std::vector<Range> reads;
        bool draw = false;
        bool store = false;
        bool wavefrontClaimed = false;
        CommitKind kind = CommitKind::Other;
        Range inlineWrite{};
        bool hasInlineWrite = false;
        std::array<std::byte, 8> inlineLabel{};
        std::uint8_t inlineLabelSize = 0;
        FastLabelBatchFn fastLabelFn = nullptr;
        void* fastLabelContext = nullptr;
        std::uint32_t fastLabelQueue = 0;
        std::array<FastLabelEntry, 4> inlineFastLabels{};
        std::uint8_t inlineFastLabelCount = 0;
        std::vector<FastLabelEntry> overflowFastLabels;

        std::span<const Range> writeSpan() const {
            return hasInlineWrite ? std::span<const Range>(&inlineWrite, 1) : std::span<const Range>(writes);
        }

        std::span<const std::byte> labelSpan() const {
            return inlineLabelSize != 0 ? std::span<const std::byte>(inlineLabel.data(), inlineLabelSize) : std::span<const std::byte>(labelBytes);
        }
    };
    DrawPipeline() = default;
    void enqueue(Item item);
    void run();
    void rethrowFailure();
    void reportIfDue(std::chrono::steady_clock::time_point now);
    void report(std::chrono::steady_clock::time_point now);
    void countWrites(std::span<const Range> writes, bool added);
    void releaseWatch(Watch& watch);
    void unpinWatch(Watch& watch);

    std::mutex mutex;
    std::condition_variable wake;
    std::condition_variable idle;
    std::deque<Item> items;
    std::vector<std::pair<Range, std::uint32_t>> queuedWrites;
    AtomicWriteFilter writeFilter;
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
    std::atomic<std::uint64_t> decodeDrains{0};
    std::atomic<std::uint64_t> decodeDrainSkips{0};
    std::uint64_t reportedDecodeDrains = 0;
    std::uint64_t reportedDecodeDrainSkips = 0;
    std::uint32_t producersWaiting = 0;
    std::uint32_t drainersWaiting = 0;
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
        Range inlineWrite{};
        bool hasInlineWrite = false;
        std::array<std::byte, 8> inlineLabel{};
        std::uint8_t inlineLabelSize = 0;
        DrawPipeline::FastLabelBatchFn fastLabelFn = nullptr;
        void* fastLabelContext = nullptr;
        std::uint32_t fastLabelQueue = 0;
        std::array<DrawPipeline::FastLabelEntry, 4> inlineFastLabels{};
        std::uint8_t inlineFastLabelCount = 0;
        std::vector<DrawPipeline::FastLabelEntry> overflowFastLabels;

        std::span<const Range> writeSpan() const {
            return hasInlineWrite ? std::span<const Range>(&inlineWrite, 1) : std::span<const Range>(writes);
        }

        std::span<const std::byte> labelSpan() const {
            return inlineLabelSize != 0 ? std::span<const std::byte>(inlineLabel.data(), inlineLabelSize) : std::span<const std::byte>(labelBytes);
        }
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
    static DrawFinisher& Get();
    static bool Enabled();
    static bool OnFinisherThread();
    static void WaitTurn();
    static void DeferCommit(Job commit);
    static void EnsurePriorVisible(std::uint64_t begin, std::uint64_t end);
    static bool Busy() { return outstanding.load(std::memory_order_acquire) != 0; }
    void Enqueue(Job job);
    void Enqueue(Job job, Pending held);
    void EnqueueParallel(Job job, Pending held);
    void EnqueueFastLabel(DrawPipeline::FastLabelBatchFn fn, void* context, std::uint32_t queue, std::uint8_t opcode, std::uint64_t address, std::span<const std::byte> bytes);
    void Drain();
    void Settle();
    void ReleaseRan();

private:
    struct Slot {
        std::uint64_t seq = 0;
        Job job;
        Job commitStep;
        Pending held;
        std::exception_ptr error;
        bool parallel = false;
        bool picked = false;
        bool ready = false;
    };
    DrawFinisher() = default;
    void enqueueSlot(Job job, Pending held, bool parallel);
    void ensureWorkers();
    void waitTurn(std::uint64_t seq);
    void run(std::size_t workerIndex);
    static constexpr std::size_t WorkerCount = 4;
    inline static std::atomic<std::size_t> outstanding{0};
    std::mutex mutex;
    std::condition_variable wake;
    std::condition_variable idle;
    std::condition_variable turn;
    std::deque<Slot> slots;
    std::atomic<std::size_t> unpickedAtomic{0};
    std::uint64_t nextEnqueueSeq = 0;
    std::atomic<std::uint64_t> nextCommitSeq{0};
    std::array<std::atomic<std::uint32_t>, 256> pendingKeyBuckets{};
    std::array<std::atomic<std::uint32_t>, 256> pendingShapeBuckets{};
    AtomicWriteFilter writeFilter;
    void notePendingWrites(const Pending& held, bool added);
    std::vector<Job> ran;
    std::exception_ptr failure;
    std::uint32_t waiters = 0;
    std::uint32_t turnWaiters = 0;
    std::uint32_t sleepingWorkers = 0;
    bool retiring = false;
    bool running = false;
    std::array<std::thread, WorkerCount> threads;
};

}

#endif
