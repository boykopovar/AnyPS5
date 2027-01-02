#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/ThinDraw.hpp"
#include "prx/libSceAgcDriver/Execution/include/HostStall.hpp"
#include "prx/libc/include/HostThread.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/WorkerAffinity.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/HandoffSpin.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileCounter.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/ThreadScratch.hpp"
#include "prx/libSceAgcDriver/Execution/include/WorkerSampler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/EpochProofCounters.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libc/include/HostThreadSlot.hpp"
#include <algorithm>
#include <array>
#include <limits>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#if defined(__linux__)
#include <sys/syscall.h>
#include <unistd.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace AgcDriver::DriverDetail {

namespace {

constexpr std::array<const char*, static_cast<std::size_t>(DrawPipeline::DrainReason::Count)> DrainNames{"packet", "flush", "labels", "capture", "indirect", "submission"};

constexpr std::array<const char*, static_cast<std::size_t>(DrawPipeline::DrainReason::Count)> DrainScopes{"DrawPipeline.Drain.packet", "DrawPipeline.Drain.flush", "DrawPipeline.Drain.labels", "DrawPipeline.Drain.capture", "DrawPipeline.Drain.indirect", "DrawPipeline.Drain.submission"};

constexpr std::array<const char*, static_cast<std::size_t>(DrawPipeline::CommitKind::Count)> KindNames{"other", "draw", "indirect", "colormeta", "dispatch", "sampledump", "dmafill", "dmawrite", "dmacopy", "store", "endofpipe", "seal", "submitend", "completion", "bufferfill"};

std::atomic<unsigned> runningCommitters{0};
ProfileCounter drawKeys;
ProfileCounter drawKeysSameAsPrevious;
ProfileCounter drawKeysSeenRecently;
ProfileCounter drawShapesSameAsPrevious;
ProfileCounter drawShapesSeenRecently;

std::uint64_t elapsedNs(std::chrono::steady_clock::time_point since) {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - since).count());
}

ProfileCounter commitClockReads;

std::chrono::steady_clock::time_point commitClock(bool timed) {
    if (!timed) return {};
    commitClockReads.Add();
    return std::chrono::steady_clock::now();
}

ProfileCounter heldReadRanges;
ProfileCounter heldReadQueries;
ProfileCounter heldReadHits;

template<typename TItem>
struct ClearOnExit {
    std::vector<TItem>& items;
    ~ClearOnExit() { items.clear(); }
};

}

namespace {
thread_local DrawPipeline* committerPipeline = nullptr;

struct DrawThreadFlagsTag {};
using DrawThreadFlags = HostThreadSlot<std::uint8_t, DrawThreadFlagsTag>;
constexpr std::uint8_t ActiveBit = 1u;
constexpr std::uint8_t FinisherThreadBit = 2u;
constexpr std::uint8_t FinisherProducerBit = 4u;

bool DrawThreadFlag(std::uint8_t bit) {
    return (DrawThreadFlags::Get() & bit) != 0;
}

void SetDrawThreadFlag(std::uint8_t bit, bool on) {
    const auto flags = DrawThreadFlags::Get();
    DrawThreadFlags::Set(static_cast<std::uint8_t>(on ? flags | bit : flags & ~bit));
}

std::uint64_t CurrentThreadId() {
#if defined(__linux__)
    return static_cast<std::uint64_t>(::syscall(SYS_gettid));
#elif defined(_WIN32)
    return static_cast<std::uint64_t>(GetCurrentThreadId());
#else
    return 0;
#endif
}
}

DrawFinisher& DrawFinisher::Get() {
    static DrawFinisher* finisher = new DrawFinisher();
    return *finisher;
}

bool DrawFinisher::Enabled() {
    return Graphics::DrawPipelineEnabled();
}

bool DrawPipeline::MetadataPassesPipelined() {
    return Graphics::DrawPipelineEnabled();
}

namespace {
ProfileCounter pipelinedMetadataPasses;
}

std::uint64_t DrawPipeline::PipelinedMetadataPasses() {
    return pipelinedMetadataPasses.Sum();
}

std::uint64_t DrawPipeline::CommitClockReads() {
    return commitClockReads.Sum();
}

FrameTiming* DrawPipeline::BackgroundTiming() {
    return FrameTiming::Async();
}

FrameTiming* DrawPipeline::ThreadTiming() {
    return PerformanceContext::Current();
}

void DrawPipeline::CountPipelinedMetadataPass() {
    pipelinedMetadataPasses.Add(1);
}

bool DrawFinisher::Overlap() {
    return Graphics::DrawPipelineEnabled();
}

bool DrawFinisher::PendingOverlaps(std::uint64_t begin, std::uint64_t end) {
    if (!Busy() || !DrawThreadFlag(FinisherProducerBit)) return false;
    std::lock_guard lock(mutex);
    for (const auto& held : pending) {
        if (held.unknown) return true;
        for (const auto& [first, last] : held.writes) {
            if (begin < last && first < end) return true;
        }
    }
    return false;
}

DrawFinisher::LabelLookup DrawFinisher::PendingLabel(std::uint64_t address, std::size_t bytes, std::uint64_t& value) {
    if (!Busy() || !DrawThreadFlag(FinisherProducerBit)) return LabelLookup::NotHeld;
    const auto end = address + bytes;
    std::lock_guard lock(mutex);
    for (auto held = pending.rbegin(); held != pending.rend(); ++held) {
        if (held->unknown) return LabelLookup::Unknown;
        const bool overlaps = std::any_of(held->writes.begin(), held->writes.end(), [&](const Range& range) { return address < range.second && range.first < end; });
        if (!overlaps) continue;
        if (held->labelBytes.empty() || address < held->labelAddress || end > held->labelAddress + held->labelBytes.size()) return LabelLookup::Unknown;
        value = 0;
        std::memcpy(&value, held->labelBytes.data() + (address - held->labelAddress), bytes);
        return LabelLookup::Value;
    }
    return LabelLookup::NotHeld;
}

namespace {

constexpr unsigned PendingWriteBlockShift = 20;
constexpr std::uint64_t PendingWriteWideBlocks = 256;
std::atomic<std::uint64_t> pendingBlocksAnswered{0};
std::atomic<std::uint64_t> pendingBlocksVerified{0};

bool pendingWriteWide(const DrawFinisher::Range& range) {
    return ((range.second - 1u) >> PendingWriteBlockShift) - (range.first >> PendingWriteBlockShift) >= PendingWriteWideBlocks;
}

}

bool DrawFinisher::PendingWriteBlocks() {
    return !Graphics::RuntimeSwitches::Set(Graphics::RuntimeSwitch::NoPendingWriteBlocks);
}

bool DrawFinisher::VerifyPendingWriteBlocks() {
    return Graphics::RuntimeSwitches::Set(Graphics::RuntimeSwitch::VerifyPendingWriteBlocks);
}

DrawFinisher::PendingBlockCounts DrawFinisher::PendingBlockTotals() {
    return {pendingBlocksAnswered.load(std::memory_order_relaxed), pendingBlocksVerified.load(std::memory_order_relaxed)};
}

void DrawFinisher::countPendingWrites(Pending& held) {
    held.countedUnknown = held.unknown;
    held.countedWrites.clear();
    if (held.unknown) {
        ++pendingUnknownJobs;
        return;
    }
    held.countedWrites = held.writes;
    for (const auto& range : held.countedWrites) {
        if (range.second <= range.first) continue;
        if (pendingWriteWide(range)) {
            ++pendingWideRanges;
            continue;
        }
        for (auto block = range.first >> PendingWriteBlockShift; block <= (range.second - 1u) >> PendingWriteBlockShift; ++block) ++pendingWriteBlocks[block];
    }
}

void DrawFinisher::uncountPendingWrites(Pending& held) {
    if (held.countedUnknown) {
        --pendingUnknownJobs;
        held.countedUnknown = false;
        return;
    }
    for (const auto& range : held.countedWrites) {
        if (range.second <= range.first) continue;
        if (pendingWriteWide(range)) {
            --pendingWideRanges;
            continue;
        }
        for (auto block = range.first >> PendingWriteBlockShift; block <= (range.second - 1u) >> PendingWriteBlockShift; ++block) {
            const auto found = pendingWriteBlocks.find(block);
            if (found != pendingWriteBlocks.end() && --found->second == 0u) pendingWriteBlocks.erase(found);
        }
    }
    held.countedWrites.clear();
}

bool DrawFinisher::pendingBlocksClear(std::span<const Range> ranges) const {
    if (pendingUnknownJobs != 0 || pendingWideRanges != 0) return false;
    for (const auto& range : ranges) {
        if (range.second <= range.first) continue;
        if (pendingWriteWide(range)) return false;
        for (auto block = range.first >> PendingWriteBlockShift; block <= (range.second - 1u) >> PendingWriteBlockShift; ++block) {
            if (pendingWriteBlocks.contains(block)) return false;
        }
    }
    return true;
}

bool DrawFinisher::PendingOverlapsAny(std::span<const Range> ranges) {
    if (!Busy() || !DrawThreadFlag(FinisherProducerBit)) return false;
    std::lock_guard lock(mutex);
    if (PendingWriteBlocks() && pendingBlocksClear(ranges)) {
        pendingBlocksAnswered.fetch_add(1, std::memory_order_relaxed);
        if (!VerifyPendingWriteBlocks()) return false;
        for (const auto& held : pending) {
            const bool overlaps = held.unknown || std::any_of(held.writes.begin(), held.writes.end(), [&](const Range& written) {
                return std::any_of(ranges.begin(), ranges.end(), [&](const Range& range) { return range.first < written.second && written.first < range.second; });
            });
            if (overlaps) throw std::runtime_error("APS5_VERIFY_PENDING_WRITE_BLOCKS: the pending write blocks answered no overlap, but a pending finisher job writes the ranges or has unknown writes");
        }
        pendingBlocksVerified.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    for (const auto& held : pending) {
        if (held.unknown) return true;
        for (const auto& [first, last] : held.writes) {
            for (const auto& [begin, end] : ranges) {
                if (begin < last && first < end) return true;
            }
        }
    }
    return false;
}

bool DrawFinisher::PendingKey(std::uint64_t key, std::uint64_t shape) {
    if (!Busy() || !DrawThreadFlag(FinisherProducerBit)) return false;
    std::lock_guard lock(mutex);
    return std::any_of(pending.begin(), pending.end(), [&](const Pending& held) { return held.key == key || (shape != 0 && held.shape == shape); });
}

namespace {
std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(DrawFinisher::DrainSite::Count)> finisherDrains{}, finisherSkips{};
}

void DrawFinisher::NoteDrain(DrainSite site, bool drained) {
    (drained ? finisherDrains : finisherSkips)[static_cast<std::size_t>(site)].fetch_add(1, std::memory_order_relaxed);
}

namespace {
std::array<std::atomic<std::uint64_t>, 257> drainedOpcodes{}, drainedBeside{};
}

void DrawFinisher::NoteDrainedOpcode(std::uint32_t opcode, bool besideCommits) {
    drainedOpcodes[std::min<std::uint32_t>(opcode, 256u)].fetch_add(1, std::memory_order_relaxed);
    if (besideCommits) drainedBeside[std::min<std::uint32_t>(opcode, 256u)].fetch_add(1, std::memory_order_relaxed);
}

namespace {
std::atomic<std::uint64_t> besideStores{0}, unorderedStores{0};

void guardStore(std::uint64_t address, std::size_t bytes) {
    if (!DrawFinisher::Busy()) return;
    if (!GuestMemory::GpuMutex().HeldByThisThread()) {
        besideStores.fetch_add(1, std::memory_order_relaxed);
        DrawFinisher::Get().Drain();
        return;
    }
    if (unorderedStores.fetch_add(1, std::memory_order_relaxed) == 0) std::fprintf(stderr, "[finisher] a store to 0x%llx+0x%zx under the GPU lock ran while the draw finisher still had draws; they may read it\n", static_cast<unsigned long long>(address), bytes);
}
}

void DrawFinisher::GuardStores() {
    GuestMemory::SetStoreGuard(guardStore);
}

void DrawFinisher::UnguardStores() {
    GuestMemory::SetStoreGuard(nullptr);
}

void DrawFinisher::HoldJobsUntilDrainForTest(bool hold) {
    drainRequested.store(false, std::memory_order_release);
    holdJobsUntilDrain.store(hold, std::memory_order_release);
}

std::uint64_t DrawFinisher::UnorderedStores() {
    return unorderedStores.load(std::memory_order_relaxed);
}

std::string DrawFinisher::DrainText() {
    constexpr std::array<const char*, static_cast<std::size_t>(DrainSite::Count)> names{"lookup", "reads", "packet", "kept draw", "commit"};
    std::string text = "; worker drains of the finisher (drained/skipped):";
    for (std::size_t i = 0; i < names.size(); ++i) {
        char item[64];
        std::snprintf(item, sizeof(item), " %s %llu/%llu", names[i], static_cast<unsigned long long>(finisherDrains[i].exchange(0)), static_cast<unsigned long long>(finisherSkips[i].exchange(0)));
        text += item;
    }
    text += "; drained by opcode (of them beside commits):";
    for (int shown = 0; shown < 6; ++shown) {
        std::size_t top = 0;
        for (std::size_t i = 1; i < drainedOpcodes.size(); ++i) {
            if (drainedOpcodes[i].load() > drainedOpcodes[top].load()) top = i;
        }
        const auto count = drainedOpcodes[top].exchange(0);
        if (count == 0) break;
        char item[48];
        std::snprintf(item, sizeof(item), " 0x%02zx x%llu (%llu)", top, static_cast<unsigned long long>(count), static_cast<unsigned long long>(drainedBeside[top].exchange(0)));
        text += item;
    }
    char stores[96];
    std::snprintf(stores, sizeof(stores), "; worker stores beside the finisher: %llu drained, %llu unordered", static_cast<unsigned long long>(besideStores.exchange(0)), static_cast<unsigned long long>(unorderedStores.load()));
    text += stores;
    return text;
}

bool DrawFinisher::OnFinisherThread() {
    return DrawThreadFlag(FinisherThreadBit);
}

void DrawFinisher::Enqueue(Job job) {
    Enqueue(std::move(job), Pending{});
}

void DrawFinisher::Enqueue(Job job, Pending held) {
    SetDrawThreadFlag(FinisherProducerBit, true);
    struct ReclaimStorage {};
    auto& reclaim = HostThreadLocal<std::vector<Job>, ReclaimStorage>();
    const ClearOnExit<Job> clearReclaim{reclaim};
    std::unique_lock lock(mutex);
    if (!ran.empty()) std::swap(ran, reclaim);
    if (failure != nullptr) std::rethrow_exception(std::exchange(failure, nullptr));
    if (jobs.size() >= Depth && GuestMemory::GpuMutex().HeldByThisThread()) throw std::runtime_error("draw finisher full while the enqueuing thread holds the GPU lock");
    while (jobs.size() >= Depth) {
        ++producersWaiting;
        producerWaits.fetch_add(1, std::memory_order_release);
        idle.wait(lock);
    }
    jobs.push_back(std::move(job));
    countPendingWrites(held);
    pending.push_back(std::move(held));
    outstanding.fetch_add(1, std::memory_order_release);
    if (!running) {
        running = true;
        thread = std::thread([this] {
            SetDrawThreadFlag(FinisherThreadBit, true);
            run();
        });
    }
    if (sleeping) wake.notify_one();
}

void DrawFinisher::run() {
    NameDriverThread("draw-finish");
    PerformanceTrace::BindThread("draw finisher");
    StartFinisherSampler();
    ReserveFinisherCore();
    Job* job = nullptr;
    bool failed = false;
    for (;;) {
        if (job == nullptr) {
            SpinUntil(HandoffSpinWindow(), [&] { return outstanding.load(std::memory_order_acquire) != 0; });
            std::unique_lock lock(mutex);
            sleeping = true;
            wake.wait(lock, [&] { return !jobs.empty(); });
            sleeping = false;
            job = &jobs.front();
            failed = failure != nullptr;
        }
        std::exception_ptr error;
        if (holdJobsUntilDrain.load(std::memory_order_acquire)) {
            const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (holdJobsUntilDrain.load(std::memory_order_acquire) && !drainRequested.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
        try {
            if (!failed) (*job)();
        } catch (...) {
            error = std::current_exception();
        }
        const bool everyJob = Graphics::RuntimeSwitches::Set(Graphics::RuntimeSwitch::NoFinisherBatchWake);
        std::lock_guard lock(mutex);
        if (error != nullptr && failure == nullptr) failure = error;
        ran.push_back(std::move(jobs.front()));
        jobs.pop_front();
        uncountPendingWrites(pending.front());
        pending.pop_front();
        outstanding.fetch_sub(1, std::memory_order_release);
        if (everyJob || (producersWaiting != 0 && jobs.size() <= ResumeDepth) || (drainersWaiting != 0 && jobs.empty())) {
            producersWaiting = 0;
            drainersWaiting = 0;
            idle.notify_all();
        }
        job = everyJob || jobs.empty() ? nullptr : &jobs.front();
        failed = failure != nullptr;
    }
}

void DrawFinisher::waitUntilEmpty(std::unique_lock<std::mutex>& lock) {
    while (!jobs.empty()) {
        ++drainersWaiting;
        drainWaits.fetch_add(1, std::memory_order_release);
        idle.wait(lock);
    }
}

void DrawFinisher::Settle() {
    if (!Busy() || OnFinisherThread()) return;
    if (GuestMemory::GpuMutex().HeldByThisThread()) throw std::runtime_error("draw finisher settle under the GPU lock");
    std::unique_lock lock(mutex);
    waitUntilEmpty(lock);
}

void DrawFinisher::Drain() {
    if (OnFinisherThread()) return;
    if (Busy() && GuestMemory::GpuMutex().HeldByThisThread()) throw std::runtime_error("draw finisher drain under the GPU lock");
    if (holdJobsUntilDrain.load(std::memory_order_relaxed)) drainRequested.store(true, std::memory_order_release);
    SpinUntil(HandoffSpinWindow() * 2, [&] { return outstanding.load(std::memory_order_acquire) == 0; });
    std::unique_lock lock(mutex);
    waitUntilEmpty(lock);
    if (failure != nullptr) std::rethrow_exception(std::exchange(failure, nullptr));
}

void DrawFinisher::ReleaseRan() {
    std::vector<Job> done;
    std::lock_guard lock(mutex);
    std::swap(done, ran);
}

DrawPipeline& DrawPipeline::Queue0() {
    static DrawPipeline* pipeline = new DrawPipeline();
    return *pipeline;
}

std::size_t DrawPipeline::Depth() {
    static const std::size_t depth = [] {
        const char* text = std::getenv("APS5_PIPELINED_DRAWS");
        if (std::getenv("APS5_LOCKED_DRAW_PREPARE") != nullptr || std::getenv("APS5_DRAW_DRAIN") != nullptr || std::getenv("APS5_DRAIN_ALL") != nullptr || std::getenv("APS5_NO_WORDWISE_CAPTURE") != nullptr) return std::size_t{0};
        if (text == nullptr) return std::size_t{128};
        const auto value = std::strtoull(text, nullptr, 10);
        return value == 0 ? std::size_t{0} : value == 1 ? std::size_t{8} : static_cast<std::size_t>(std::min<unsigned long long>(value, 256));
    }();
    return depth;
}

std::size_t DrawPipeline::ResumeDepth() {
    return Depth() / 2;
}

bool DrawPipeline::DueCheckQueuedBehindCommit() {
    auto& pipeline = Queue0();
    if (committerPipeline != &pipeline) return false;
    std::lock_guard lock(pipeline.mutex);
    if (pipeline.items.size() < 2) return false;
    const auto next = pipeline.items[1].kind;
    return next == CommitKind::Draw || next == CommitKind::IndirectDraw || next == CommitKind::EndOfPipe;
}

std::size_t DrawPipeline::QueuedItems() {
    auto& pipeline = Queue0();
    std::lock_guard lock(pipeline.mutex);
    return pipeline.items.size();
}

bool DrawPipeline::ReadsBehindQueue() {
    return Active() || DrawFinisher::OnFinisherThread();
}

DrawPipeline::ActiveFlag::operator bool() const {
    return DrawThreadFlag(ActiveBit);
}

DrawPipeline::ActiveFlag& DrawPipeline::ActiveFlag::operator=(bool active) {
    SetDrawThreadFlag(ActiveBit, active);
    return *this;
}

std::atomic<std::uint64_t>& DrawPipeline::EpochToken() {
    static std::atomic<std::uint64_t> token{1};
    return token;
}

namespace {

struct EpochSince {
    std::atomic<std::uint64_t> token{0};
    std::atomic<std::uint64_t> since{0};
};

std::array<EpochSince, 4096>& epochSinces() {
    static std::array<EpochSince, 4096> sinces;
    return sinces;
}

}

void DrawPipeline::NoteEpochSince(std::uint64_t token, std::uint64_t since) {
    auto& slot = epochSinces()[token % epochSinces().size()];
    slot.token.store(0, std::memory_order_relaxed);
    slot.since.store(since, std::memory_order_relaxed);
    slot.token.store(token, std::memory_order_release);
}

void DrawPipeline::FollowEpoch(std::uint64_t token) {
    static thread_local std::uint64_t followed = 0;
    if (followed == token) return;
    followed = token;
    const auto& slot = epochSinces()[token % epochSinces().size()];
    const bool noted = slot.token.load(std::memory_order_acquire) == token;
    const auto since = slot.since.load(std::memory_order_relaxed);
    GuestMemory::BumpCollectEpochSince(noted && slot.token.load(std::memory_order_acquire) == token ? since : 0);
}

std::atomic<std::uint64_t> DrawPipeline::knownStores{0};

unsigned DrawPipeline::Committers() {
    return runningCommitters.load(std::memory_order_acquire);
}

void DrawPipeline::rethrowFailure() {
    if (failure == nullptr) return;
    auto error = std::exchange(failure, nullptr);
    std::rethrow_exception(error);
}

void DrawPipeline::Enqueue(Commit commit, std::vector<Range> writes, std::uint64_t labelAddress, std::vector<std::byte> labelBytes, std::vector<Range> reads, bool draw) {
    enqueue({std::move(commit), std::move(writes), labelAddress, std::move(labelBytes), std::move(reads), draw});
}

void DrawPipeline::Enqueue(CommitKind kind, Commit commit, std::vector<Range> writes, std::uint64_t labelAddress, std::vector<std::byte> labelBytes, std::vector<Range> reads, bool draw) {
    enqueue({std::move(commit), std::move(writes), labelAddress, std::move(labelBytes), std::move(reads), draw, false, kind});
}

namespace {

constexpr std::size_t RecentSlots = 4096;

struct DrawKeyHistory {
    std::array<std::uint64_t, RecentSlots> recent{};
    std::uint64_t previous = 0;
    std::array<std::uint64_t, RecentSlots> recentShapes{};
    std::uint64_t previousShape = 0;
};

struct DrawKeyHistoryTag {};

}

void DrawPipeline::NoteDrawKey(std::uint64_t key, std::uint64_t shape) {
    auto& history = ThreadScratch<DrawKeyHistory, DrawKeyHistoryTag>();
    const auto shapeSlot = static_cast<std::size_t>((shape ^ (shape >> 29u)) % RecentSlots);
    const auto slot = static_cast<std::size_t>((key ^ (key >> 29u)) % RecentSlots);
    drawKeys.Add(1);
    if (key == history.previous) drawKeysSameAsPrevious.Add(1);
    if (history.recent[slot] == key) drawKeysSeenRecently.Add(1);
    if (shape == history.previousShape) drawShapesSameAsPrevious.Add(1);
    if (history.recentShapes[shapeSlot] == shape) drawShapesSeenRecently.Add(1);
    history.recent[slot] = key;
    history.previous = key;
    history.recentShapes[shapeSlot] = shape;
    history.previousShape = shape;
}

void DrawPipeline::EnqueueStore(Commit commit, std::uint64_t address, std::vector<std::byte> bytes) {
    const auto end = address + bytes.size();
    enqueue({std::move(commit), {{address, end}}, address, std::move(bytes), {}, false, true, CommitKind::Store});
}

void DrawPipeline::enqueue(Item item) {
    if (DrawFinisher::Busy() && !DrawFinisher::OnFinisherThread()) {
        if (DrawFinisher::Overlap()) DrawFinisher::NoteDrain(DrawFinisher::DrainSite::Commit, true);
        DrawFinisher::Get().Drain();
    }
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    struct ReclaimStorage {};
    auto& reclaim = HostThreadLocal<std::vector<Item>, ReclaimStorage>();
    const ClearOnExit<Item> clearReclaim{reclaim};
    const auto lockStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    std::unique_lock lock(mutex);
    if (!retired.empty() && watchers == 0) {
        reclaimedItems += retired.size();
        std::swap(retired, reclaim);
    }
    if (profile) lockWaitNs += elapsedNs(lockStart);
    rethrowFailure();
    if (closing) {
        lock.unlock();
        item.commit();
        return;
    }
    if (Depth() != 0 && items.size() >= Depth()) {
        if (GuestMemory::GpuMutex().HeldByThisThread()) throw std::runtime_error("draw pipeline full while the enqueuing thread holds the GPU lock");
        const auto start = std::chrono::steady_clock::now();
        while (items.size() >= Depth()) {
            ++producersWaiting;
            producerWaits.fetch_add(1, std::memory_order_release);
            idle.wait(lock);
        }
        fullWaitNs += elapsedNs(start);
        rethrowFailure();
    }
    depthSum += items.size();
    ++enqueued;
    heldReadRanges.Add(item.reads.size());
    countWrites(item.writes, true);
    if (item.store) knownStores.fetch_add(1, std::memory_order_acq_rel);
    items.push_back(std::move(item));
    outstanding.fetch_add(1, std::memory_order_release);
    if (!thread.joinable()) {
        thread = Libc::StartHostThread([this] {
            GuestMemory::MarkProofThread();
            run();
        });
        runningCommitters.fetch_add(1, std::memory_order_acq_rel);
    }
    if (committerWaiting) {
        ++wakes;
        wake.notify_one();
    }
    static const bool stats = std::getenv("APS5_PIPELINE_STATS") != nullptr;
    if (!profile && !stats && !Graphics::EpochProofCountsProfiled()) return;
    const auto now = std::chrono::steady_clock::now();
    const auto previous = lastReport;
    if (profile || stats) {
        reportIfDue(now);
    } else if (now - previous >= std::chrono::seconds(10)) {
        lastReport = now;
    }
    if (lastReport != previous) Graphics::ReportEpochProofCounts();
}

void DrawPipeline::reportIfDue(std::chrono::steady_clock::time_point now) {
    if (now - lastReport >= std::chrono::seconds(10)) report(now);
}

std::atomic<std::uint32_t>& DrawPipeline::WorkerOpcode() {
    static std::atomic<std::uint32_t> opcode{0};
    return opcode;
}

namespace {

bool idleStatsEnabled() {
    static const bool enabled = std::getenv("APS5_IDLE_STATS") != nullptr;
    return enabled;
}

std::array<std::atomic<std::uint64_t>, 257> idleNsByOpcode{};
std::array<std::atomic<std::uint64_t>, 257> idlesByOpcode{};

}

bool DrawPipeline::IdleStatsEnabled() {
    return idleStatsEnabled();
}

void DrawPipeline::report(std::chrono::steady_clock::time_point now) {
    lastReport = now;
    if (idleStatsEnabled()) {
        std::array<std::pair<std::uint64_t, std::uint32_t>, 257> idle{};
        std::uint64_t total = 0;
        for (std::uint32_t op = 0; op < 257; ++op) {
            idle[op] = {idleNsByOpcode[op].exchange(0, std::memory_order_relaxed), op};
            total += idle[op].first;
        }
        std::sort(idle.begin(), idle.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        std::string text;
        for (std::size_t i = 0; i < 8 && idle[i].first != 0; ++i) {
            char item[64];
            std::snprintf(item, sizeof(item), " 0x%03x %.1f ms (%llu)", idle[i].second, static_cast<double>(idle[i].first) / 1e6, static_cast<unsigned long long>(idlesByOpcode[idle[i].second].load(std::memory_order_relaxed)));
            text += item;
        }
        for (auto& count : idlesByOpcode) count.store(0, std::memory_order_relaxed);
        AgcDriver::ProfilePrint_nid_no_patch("[committer-idle] (10 s) %.1f ms idle, by the worker's packet when it began:%s\n", static_cast<double>(total) / 1e6, text.c_str());
    }
    std::string drainText;
    for (std::size_t i = 0; i < drains.size(); ++i) {
        char item[64];
        std::snprintf(item, sizeof(item), " %s %llu (%.1f ms)", DrainNames[i], static_cast<unsigned long long>(drains[i]), static_cast<double>(drainWaitNs[i]) / 1e6);
        drainText += item;
    }
    drainText += "; packet drains by opcode:";
    for (int shown = 0; shown < 5; ++shown) {
        const auto top = std::max_element(drainOpcodes.begin(), drainOpcodes.begin() + 0x100);
        if (*top == 0) break;
        char item[32];
        std::snprintf(item, sizeof(item), " 0x%02x x%llu", static_cast<unsigned>(top - drainOpcodes.begin()), static_cast<unsigned long long>(*top));
        drainText += item;
        *top = 0;
    }
    drainOpcodes = {};
    const auto perCommit = commits == 0 ? 0.0 : static_cast<double>(commitNs) / 1e3 / static_cast<double>(commits);
    const auto perDraw = enqueued == 0 ? 0.0 : static_cast<double>(fullWaitNs) / 1e3 / static_cast<double>(enqueued);
    const auto queued = enqueued == 0 ? 0.0 : static_cast<double>(depthSum) / static_cast<double>(enqueued);
    const auto decodeDrainCount = decodeDrains.load(std::memory_order_relaxed);
    const auto decodeSkipCount = decodeDrainSkips.load(std::memory_order_relaxed);
    char reads[160];
    std::snprintf(reads, sizeof(reads), " %llu read ranges, %llu stores held, %llu decode drains (%llu skipped)", static_cast<unsigned long long>(heldReadRanges.Take()), static_cast<unsigned long long>(heldReadHits.Take()), static_cast<unsigned long long>(decodeDrainCount - reportedDecodeDrains), static_cast<unsigned long long>(decodeSkipCount - reportedDecodeDrainSkips));
    reportedDecodeDrains = decodeDrainCount;
    reportedDecodeDrainSkips = decodeSkipCount;
    AgcDriver::ProfilePrint_nid_no_patch("[draw] pipelined (10 s, depth %zu): %llu commits at %.1f us each on the committer, %llu failed; %llu enqueued behind %.2f on average, waiting %.1f us per draw for room, %.2f us for the lock; %llu committer wakes;%s; drains:%s\n", Depth(), static_cast<unsigned long long>(commits), perCommit, static_cast<unsigned long long>(commitErrors), static_cast<unsigned long long>(enqueued), queued, perDraw, enqueued == 0 ? 0.0 : static_cast<double>(lockWaitNs) / 1e3 / static_cast<double>(enqueued), static_cast<unsigned long long>(wakes), reads, drainText.c_str());
    std::string kindText;
    for (std::size_t i = 0; i < kindCommits.size(); ++i) {
        const auto count = kindCommits[i].exchange(0, std::memory_order_relaxed);
        const auto ns = kindNs[i].exchange(0, std::memory_order_relaxed);
        if (count == 0) continue;
        char item[64];
        std::snprintf(item, sizeof(item), " %s %llu (%.1f us)", KindNames[i], static_cast<unsigned long long>(count), static_cast<double>(ns) / 1e3 / static_cast<double>(count));
        kindText += item;
    }
    AgcDriver::ProfilePrint_nid_no_patch("[commits] by kind (10 s):%s\n", kindText.c_str());
    const auto vk = Graphics::TakeVkDrawCounts();
    AgcDriver::ProfilePrint_nid_no_patch("[vkdraw] (10 s): %llu vkCmdDraw, %llu vkCmdDrawIndexed, %llu vkCmdDrawIndirect calls, %llu mesh; draw keys %llu, same as the previous draw %llu, seen within the last 4096 draws %llu; draw shapes (state without per-draw user words) same as the previous %llu, seen within the last 4096 %llu\n", static_cast<unsigned long long>(vk.direct), static_cast<unsigned long long>(vk.indexed), static_cast<unsigned long long>(vk.indirect), static_cast<unsigned long long>(vk.mesh), static_cast<unsigned long long>(drawKeys.Take()), static_cast<unsigned long long>(drawKeysSameAsPrevious.Take()), static_cast<unsigned long long>(drawKeysSeenRecently.Take()), static_cast<unsigned long long>(drawShapesSameAsPrevious.Take()), static_cast<unsigned long long>(drawShapesSeenRecently.Take()));
    const auto plans = Graphics::TakePreparedDrawCounts();
    if (plans.prepared != 0 || plans.planned != 0 || plans.failed != 0 || plans.used != 0 || plans.otherDevice != 0 || plans.inlinePlans != 0) {
        const auto per = [](std::uint64_t ns, std::uint64_t count) { return count == 0 ? 0.0 : static_cast<double>(ns) / 1e3 / static_cast<double>(count); };
        AgcDriver::ProfilePrint_nid_no_patch("[finisher-prepare] (10 s, %s): the finisher prepared %llu handed-off draws and planned %llu of them at %.2f us each, %llu plans refused; the committer took %llu plans, %llu for another device, and planned %llu draws itself at %.2f us each\n", Graphics::RuntimeSwitches::Set(Graphics::RuntimeSwitch::NoFinisherPrepare) ? "off" : "on", static_cast<unsigned long long>(plans.prepared), static_cast<unsigned long long>(plans.planned), per(plans.planNs, plans.planned), static_cast<unsigned long long>(plans.failed), static_cast<unsigned long long>(plans.used), static_cast<unsigned long long>(plans.otherDevice), static_cast<unsigned long long>(plans.inlinePlans), per(plans.inlinePlanNs, plans.inlinePlans));
    }
    commits = commitNs = commitErrors = enqueued = fullWaitNs = depthSum = wakes = lockWaitNs = 0;
    drains = {};
    drainWaitNs = {};
}


void BeginCommitWrap();
void NoteCommitWrap(std::size_t index);
void EndCommitWrap();

void DrawPipeline::run() {
    committerThread.store(CurrentThreadId(), std::memory_order_release);
    NameDriverThread("draw-commit");
    HostStall::MarkGuestBlockingThread();
    struct CommitterScope {
        explicit CommitterScope(DrawPipeline* self) { committerPipeline = self; }
        ~CommitterScope() { committerPipeline = nullptr; }
    } const committerScope{this};
    PerformanceTrace::BindThread("draw committer");
#if APS5_ENABLE_TIMING_LOG
    PerformanceContext timingContext(BackgroundTiming());
#endif
    ReserveCommitterCore();
    StartCommitterSampler();
    static const bool timed = std::getenv("APS5_PROFILE_DRAW") != nullptr || std::getenv("APS5_PIPELINE_STATS") != nullptr;
    for (;;) {
        Commit* commit = nullptr;
        bool isDraw = false;
        const bool idleTimed = idleStatsEnabled() && outstanding.load(std::memory_order_acquire) == 0;
        const auto idleOpcode = idleTimed ? std::min<std::uint32_t>(WorkerOpcode().load(std::memory_order_relaxed), 256u) : 0u;
        const auto idleStart = idleTimed ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        SpinUntil(HandoffSpinWindow(), [&] { return outstanding.load(std::memory_order_acquire) != 0; });
        {
            std::unique_lock lock(mutex);
            committerWaiting = true;
            wake.wait(lock, [&] { return !items.empty() || closing; });
            committerWaiting = false;
            if (items.empty()) break;
            commit = stopped ? nullptr : &items.front().commit;
            isDraw = items.front().draw;
        }
        const auto start = commitClock(timed);
        std::exception_ptr fatal;
        bool failed = false;
        bool shutdown = false;
        try {
            if (commit != nullptr) (*commit)();
            if (!isDraw) GuestMemory::BreakProofs(GuestMemory::StoreSite::NonDraw);
        } catch (const std::exception&) {
            failed = true;
            fatal = std::current_exception();
        } catch (const ProcessShutdown&) {
            shutdown = true;
            fatal = std::current_exception();
        } catch (...) {
            fatal = std::current_exception();
        }
        const auto spent = timed ? static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(commitClock(timed) - start).count()) : 0u;
        if (fatal != nullptr && !stopped) {
            stopped = true;
            if (!shutdown) Driver::Get().ReportFailure(fatal);
        }
        bool emptied = false;
        {
            std::lock_guard lock(mutex);
            countWrites(items.front().writes, false);
            if (items.front().store) knownStores.fetch_sub(1, std::memory_order_acq_rel);
            const auto kindIndex = static_cast<std::size_t>(items.front().kind);
            kindCommits[kindIndex].fetch_add(1, std::memory_order_relaxed);
            kindNs[kindIndex].fetch_add(spent, std::memory_order_relaxed);
            const auto serial = retiredItems.load(std::memory_order_relaxed) + 1u;
            for (const auto& range : ThinDrawEnabled() ? std::span<const Range>(items.front().writes) : std::span<const Range>()) {
                constexpr std::size_t retiredWriteLog = 4096;
                if (retiredWrites.empty()) retiredWrites.resize(retiredWriteLog);
                auto& slot = retiredWrites[retiredWriteCount % retiredWrites.size()];
                if (retiredWriteCount >= retiredWrites.size()) retiredWriteFloor = slot.serial;
                slot = {serial, range};
                ++retiredWriteCount;
            }
            retired.push_back(std::move(items.front()));
            items.pop_front();
            retiredItems.fetch_add(1, std::memory_order_release);
            ++commits;
            commitNs += spent;
            if (failed) ++commitErrors;
            if (fatal != nullptr && failure == nullptr) failure = fatal;
            emptied = outstanding.fetch_sub(1, std::memory_order_acq_rel) == 1;
            const bool awaited = retiredItems.load(std::memory_order_relaxed) >= retirementAwaited;
            if (awaited || (producersWaiting != 0 && items.size() <= ResumeDepth()) || (drainersWaiting != 0 && items.empty())) {
                producersWaiting = 0;
                drainersWaiting = 0;
                retirementAwaited = std::numeric_limits<std::uint64_t>::max();
                idle.notify_all();
            }
        }
        if (emptied && this == &Queue0()) Driver::Get().WakeDormantQueue0();
    }
    runningCommitters.fetch_sub(1, std::memory_order_acq_rel);
}

void DrawPipeline::Stop() {
    std::thread committer;
    {
        std::lock_guard lock(mutex);
        closing = true;
        committer = std::move(thread);
    }
    wake.notify_all();
    if (!committer.joinable()) return;
    if (committer.get_id() == std::this_thread::get_id()) committer.detach();
    else committer.join();
}

void DrawPipeline::ReleaseRetired() {
    std::vector<Item> done;
    std::lock_guard lock(mutex);
    std::swap(done, retired);
    reclaimedItems += done.size();
}

void DrawPipeline::countDrainRequest(DrainReason reason, std::uint32_t opcode) {
    drainRequests[std::min<std::uint32_t>(opcode, 0x100)].fetch_add(1, std::memory_order_relaxed);
    reasonRequests[static_cast<std::size_t>(reason)].fetch_add(1, std::memory_order_relaxed);
}

void DrawPipeline::countDrain(DrainReason reason, std::uint32_t opcode, std::chrono::steady_clock::time_point start) {
    const auto index = static_cast<std::size_t>(reason);
    ++drains[index];
    ++drainOpcodes[std::min<std::uint32_t>(opcode, 0x100)];
    drainWaitNs[index] += elapsedNs(start);
}

void DrawPipeline::DrainWrites(std::span<const Range> ranges, DrainReason reason, std::uint32_t opcode, const char* site) {
    static const bool whole = std::getenv("APS5_PIPELINE_WHOLE_DRAINS") != nullptr;
    if (whole) return Drain(reason, opcode, site);
    countDrainRequest(reason, opcode);
    const bool finisherBusy = DrawFinisher::Busy() && !DrawFinisher::OnFinisherThread();
    if ((finisherBusy || Busy()) && GuestMemory::GpuMutex().HeldByThisThread()) throw std::runtime_error("draw pipeline drain under the GPU lock (reason " + std::to_string(static_cast<unsigned>(reason)) + ", opcode " + std::to_string(opcode) + ")");
    if (finisherBusy) DrawFinisher::Get().Drain();
    if (!Busy()) return;
    const auto start = std::chrono::steady_clock::now();
    auto* const trace = PerformanceTrace::Recording() ? PerformanceTrace::Thread() : nullptr;
    std::unique_lock lock(mutex);
    const auto writer = std::find_if(items.rbegin(), items.rend(), [&](const Item& item) {
        return std::ranges::any_of(item.writes, [&](const Range& written) { return std::ranges::any_of(ranges, [&](const Range& range) { return range.first < written.second && written.first < range.second; }); });
    });
    const auto retirement = retiredItems.load(std::memory_order_relaxed) + static_cast<std::uint64_t>(items.rend() - writer);
    const auto retiredThrough = [&] { return retiredItems.load(std::memory_order_acquire) >= retirement; };
    lock.unlock();
    SpinUntil(HandoffSpinWindow() * 2, retiredThrough);
    lock.lock();
    while (!retiredThrough()) {
        retirementAwaited = std::min(retirementAwaited, retirement);
        drainWaits.fetch_add(1, std::memory_order_release);
        idle.wait(lock);
    }
    countDrain(reason, opcode, start);
    rethrowFailure();
    lock.unlock();
    if (trace != nullptr) trace->Add(DrainScopes[static_cast<std::size_t>(reason)], site, start, std::chrono::steady_clock::now());
}

void DrawPipeline::Drain(DrainReason reason, std::uint32_t opcode, const char* site) {
    countDrainRequest(reason, opcode);
    const bool finisherBusy = DrawFinisher::Busy() && !DrawFinisher::OnFinisherThread();
    if ((finisherBusy || Busy()) && GuestMemory::GpuMutex().HeldByThisThread()) throw std::runtime_error("draw pipeline drain under the GPU lock (reason " + std::to_string(static_cast<unsigned>(reason)) + ", opcode " + std::to_string(opcode) + ")");
    if (finisherBusy) DrawFinisher::Get().Drain();
    if (!Busy()) return;
    const auto start = std::chrono::steady_clock::now();
    auto* const trace = PerformanceTrace::Recording() ? PerformanceTrace::Thread() : nullptr;
    SpinUntil(HandoffSpinWindow() * 2, [&] { return !Busy(); });
    std::unique_lock lock(mutex);
    while (!items.empty()) {
        ++drainersWaiting;
        drainWaits.fetch_add(1, std::memory_order_release);
        idle.wait(lock);
    }
    countDrain(reason, opcode, start);
    rethrowFailure();
    lock.unlock();
    if (trace != nullptr) trace->Add(DrainScopes[static_cast<std::size_t>(reason)], site, start, std::chrono::steady_clock::now());
}

std::uint64_t DrawPipeline::DrainRequestsByOpcode(std::uint32_t opcode) {
    return Queue0().drainRequests[std::min<std::uint32_t>(opcode, 0x100)].load(std::memory_order_relaxed);
}

std::uint64_t DrawPipeline::StreamPosition() {
    auto& pipeline = Queue0();
    std::lock_guard lock(pipeline.mutex);
    const auto committed = pipeline.retiredItems.load(std::memory_order_relaxed);
    return committerPipeline == &pipeline ? committed + 1 : committed + pipeline.items.size();
}

bool DrawPipeline::HeldReads(std::uint64_t address, std::size_t bytes, std::uint64_t writePosition, std::uint64_t after) {
    static const bool unordered = std::getenv("APS5_NO_QUEUED_DRAW_READ_ORDER") != nullptr;
    if (bytes == 0 || unordered) return false;
    const auto end = address + bytes;
    auto& pipeline = Queue0();
    std::lock_guard lock(pipeline.mutex);
    heldReadQueries.Add(1);
    const bool runningOnCommitter = committerPipeline == &pipeline;
    auto position = pipeline.retiredItems.load(std::memory_order_relaxed);
    for (const auto& item : pipeline.items) {
        if (++position > writePosition) break;
        for (const auto& [begin, limit] : item.reads) {
            if (position <= after || address >= limit || begin >= end) continue;
            heldReadHits.Add(1);
            return true;
        }
        if (runningOnCommitter) break;
    }
    return false;
}

std::uint64_t DrawPipeline::HeldReadQueries() {
    return heldReadQueries.Sum();
}

std::uint64_t DrawPipeline::DrainRequestsByReason(DrainReason reason) {
    return Queue0().reasonRequests[static_cast<std::size_t>(reason)].load(std::memory_order_relaxed);
}

std::optional<std::uint64_t> DrawPipeline::PendingLabel(std::uint64_t address, std::size_t bytes) {
    if (bytes == 0 || bytes > 8) return std::nullopt;
    if (DrawFinisher::Overlap()) {
        std::uint64_t held = 0;
        const auto lookup = DrawFinisher::Get().PendingLabel(address, bytes, held);
        if (lookup == DrawFinisher::LabelLookup::Value) return held;
        if (lookup == DrawFinisher::LabelLookup::Unknown) return std::nullopt;
    }
    const auto end = address + bytes;
    std::lock_guard lock(mutex);
    for (auto item = items.rbegin(); item != items.rend(); ++item) {
        const bool overlaps = std::any_of(item->writes.begin(), item->writes.end(), [&](const Range& range) { return address < range.second && range.first < end; });
        if (!overlaps) continue;
        if (item->labelBytes.empty() || address < item->labelAddress || end > item->labelAddress + item->labelBytes.size()) return std::nullopt;
        std::uint64_t value = 0;
        std::memcpy(&value, item->labelBytes.data() + (address - item->labelAddress), bytes);
        return value;
    }
    return std::nullopt;
}

DrawPipeline::QueuedWrite DrawPipeline::StoredBytes(std::uint64_t address, std::size_t bytes, std::span<std::byte> out) {
    const auto end = address + bytes;
    if (DrawFinisher::Overlap() && DrawFinisher::Get().PendingOverlaps(address, end)) return QueuedWrite::Unknown;
    auto answer = QueuedWrite::None;
    std::lock_guard lock(mutex);
    for (auto item = items.rbegin(); item != items.rend(); ++item) {
        if (std::none_of(item->writes.begin(), item->writes.end(), [&](const Range& range) { return address < range.second && range.first < end; })) continue;
        if (!item->store) return QueuedWrite::Unknown;
        if (out.empty()) {
            answer = QueuedWrite::Stored;
            continue;
        }
        if (out.size() != bytes || address < item->labelAddress || end > item->labelAddress + item->labelBytes.size()) return QueuedWrite::Unknown;
        std::memcpy(out.data(), item->labelBytes.data() + (address - item->labelAddress), bytes);
        return QueuedWrite::Stored;
    }
    return answer;
}

bool DrawPipeline::LeavesBytes(std::uint64_t address, std::span<const std::byte> bytes, std::vector<Range>* unwritten) {
    const auto end = address + bytes.size();
    if (DrawFinisher::Overlap() && DrawFinisher::Get().PendingOverlaps(address, end)) return false;
    std::lock_guard lock(mutex);
    const auto overlaps = [&](const Range& range) { return address < range.second && range.first < end; };
    std::vector<Range> open{{address, end}};
    if (std::none_of(queuedWrites.begin(), queuedWrites.end(), [&](const auto& entry) { return overlaps(entry.first); })) {
        if (unwritten != nullptr) *unwritten = std::move(open);
        return true;
    }
    for (auto item = items.rbegin(); item != items.rend() && !open.empty(); ++item) {
        if (std::none_of(item->writes.begin(), item->writes.end(), [&](const Range& range) { return std::any_of(open.begin(), open.end(), [&](const Range& part) { return part.first < range.second && range.first < part.second; }); })) continue;
        if (!item->store) return false;
        const auto storeEnd = item->labelAddress + item->labelBytes.size();
        std::vector<Range> rest;
        for (const auto& [from, to] : open) {
            const auto first = std::max(from, item->labelAddress);
            const auto last = std::min(to, storeEnd);
            if (first >= last) {
                rest.emplace_back(from, to);
                continue;
            }
            if (std::memcmp(bytes.data() + (first - address), item->labelBytes.data() + (first - item->labelAddress), last - first) != 0) return false;
            if (from < first) rest.emplace_back(from, first);
            if (last < to) rest.emplace_back(last, to);
        }
        open = std::move(rest);
    }
    if (unwritten != nullptr) *unwritten = std::move(open);
    return true;
}

void DrawPipeline::countWrites(const std::vector<Range>& writes, bool added) {
    for (const auto& range : writes) {
        const auto found = std::find_if(queuedWrites.begin(), queuedWrites.end(), [&](const auto& entry) { return entry.first == range; });
        if (added) {
            if (found != queuedWrites.end()) ++found->second;
            else queuedWrites.emplace_back(range, 1u);
        } else if (found != queuedWrites.end() && --found->second == 0) {
            *found = queuedWrites.back();
            queuedWrites.pop_back();
        }
    }
}

bool DrawPipeline::CountedWatch() {
    static const bool counted = std::getenv("APS5_NO_DECODE_WATCH_COUNTS") == nullptr;
    return counted;
}

DrawPipeline::Watch::~Watch() {
    if (pinned != nullptr) pinned->releaseWatch(*this);
}

void DrawPipeline::unpinWatch(Watch& watch) {
    if (watch.pinned == nullptr) return;
    --watchers;
    watch.pinned = nullptr;
}

void DrawPipeline::releaseWatch(Watch& watch) {
    std::lock_guard lock(mutex);
    unpinWatch(watch);
}

DrawPipeline::Watch DrawPipeline::WatchWrites() {
    if (!Busy()) return Watch{Retired(), 0};
    std::lock_guard lock(mutex);
    Watch watch{retiredItems.load(std::memory_order_relaxed), items.size()};
    if (CountedWatch()) {
        if (watch.items != 0) {
            ++watchers;
            watch.pinned = this;
        }
        return watch;
    }
    for (const auto& item : items) watch.writes.insert(watch.writes.end(), item.writes.begin(), item.writes.end());
    return watch;
}

bool DrawPipeline::WrittenSince(Watch& watch, const std::vector<Range>& reads) {
    auto hullBegin = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t hullEnd = 0;
    for (const auto& read : reads) {
        hullBegin = std::min(hullBegin, read.first);
        hullEnd = std::max(hullEnd, read.second);
    }
    const auto overlaps = [&](const std::vector<Range>& writes) {
        for (const auto& write : writes) {
            if (write.second <= hullBegin || hullEnd <= write.first) continue;
            if (std::any_of(reads.begin(), reads.end(), [&write](const Range& read) { return read.first < write.second && write.first < read.second; })) return true;
        }
        return false;
    };
    if (DrawFinisher::Overlap() && DrawFinisher::Get().PendingOverlapsAny(reads)) {
        releaseWatch(watch);
        return true;
    }
    std::lock_guard lock(mutex);
    struct Unpin {
        DrawPipeline& queue;
        Watch& watch;
        ~Unpin() { queue.unpinWatch(watch); }
    } unpin{*this, watch};
    if (std::any_of(items.begin(), items.end(), [&](const Item& item) { return overlaps(item.writes); })) return true;
    const auto retiredNow = retiredItems.load(std::memory_order_relaxed);
    if (retiredNow == watch.retired) return false;
    const auto since = retiredNow - watch.retired;
    if (since > watch.items) return true;
    if (watch.pinned == nullptr) return overlaps(watch.writes);
    if (watch.retired < reclaimedItems || watch.retired - reclaimedItems + since > retired.size()) return true;
    countedLookups.fetch_add(1, std::memory_order_relaxed);
    const auto first = static_cast<std::size_t>(watch.retired - reclaimedItems);
    for (std::size_t index = first; index < first + static_cast<std::size_t>(since); ++index) {
        if (overlaps(retired[index].writes)) return true;
    }
    return false;
}

bool DrawPipeline::WrittenSinceRetired(std::uint64_t since, std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) {
    if (outstanding.load(std::memory_order_acquire) == 0 && retiredItems.load(std::memory_order_acquire) == since) return false;
    const auto overlaps = [&](const Range& write) {
        return std::any_of(ranges.begin(), ranges.end(), [&write](const auto& read) { return read.first < write.second && write.first < read.second; });
    };
    std::lock_guard lock(mutex);
    if (std::any_of(queuedWrites.begin(), queuedWrites.end(), [&](const auto& entry) { return overlaps(entry.first); })) return true;
    if (retiredItems.load(std::memory_order_relaxed) == since) return false;
    if (since < retiredWriteFloor) return true;
    for (auto count = retiredWriteCount; count != 0 && retiredWriteCount - count < retiredWrites.size(); --count) {
        const auto& entry = retiredWrites[(count - 1u) % retiredWrites.size()];
        if (entry.serial <= since) break;
        if (overlaps(entry.range)) return true;
    }
    return false;
}

bool DrawPipeline::Busy() const {
    return outstanding.load(std::memory_order_acquire) != 0 || (DrawThreadFlag(FinisherProducerBit) && DrawFinisher::Busy() && DrawFinisher::Overlap());
}

bool DrawPipeline::OverlapsAny(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) {
    if (DrawFinisher::Overlap() && DrawFinisher::Get().PendingOverlapsAny(ranges)) return true;
    std::lock_guard lock(mutex);
    for (const auto& [range, count] : queuedWrites) {
        for (const auto& [address, end] : ranges) {
            if (address < range.second && range.first < end) return true;
        }
    }
    return false;
}

bool DrawPipeline::Overlaps(std::uint64_t address, std::size_t bytes) {
    const auto end = address + bytes;
    if (DrawFinisher::Overlap() && DrawFinisher::Get().PendingOverlaps(address, end)) return true;
    std::lock_guard lock(mutex);
    for (const auto& [range, count] : queuedWrites) {
        if (address < range.second && range.first < end) return true;
    }
    return false;
}

}
