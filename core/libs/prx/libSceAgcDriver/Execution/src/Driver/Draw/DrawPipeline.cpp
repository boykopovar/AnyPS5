#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/HostStall.hpp"
#include "prx/libc/include/HostThread.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/WorkerAffinity.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/HandoffSpin.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileCounter.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/ThreadScratch.hpp"
#include "prx/libSceAgcDriver/Execution/include/WorkerSampler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/OrderedAssembly.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RecordingPool.hpp"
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
thread_local DrawFinisher* activeFinisher = nullptr;
thread_local std::uint64_t activeFinisherSeq = 0;
thread_local bool activeFinisherTurnHeld = false;
thread_local DrawFinisher::Job activeFinisherCommit;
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

void DrawPipeline::CountPipelinedMetadataPass() {
    pipelinedMetadataPasses.Add(1);
}

bool DrawFinisher::Overlap() {
    return Graphics::DrawPipelineEnabled();
}

void DrawFinisher::notePendingWrites(const Pending& held, bool added) {
    if (held.unknown) {
        writeFilter.NoteUnknown(added);
        return;
    }
    for (const auto& [first, last] : held.writeSpan()) writeFilter.NoteRange(first, last, added);
}

bool DrawFinisher::PendingOverlaps(std::uint64_t begin, std::uint64_t end) {
    if (!Busy() || !DrawThreadFlag(FinisherProducerBit) || !writeFilter.MayOverlap(begin, end)) return false;
    std::lock_guard lock(mutex);
    for (const auto& slot : slots) {
        const auto& held = slot.held;
        if (held.unknown) return true;
        for (const auto& [first, last] : held.writeSpan()) {
            if (begin < last && first < end) return true;
        }
    }
    return false;
}

void DrawFinisher::EnsurePriorVisible(std::uint64_t begin, std::uint64_t end) {
    if (!DrawThreadFlag(FinisherThreadBit) || activeFinisher == nullptr || activeFinisherTurnHeld) return;
    if (!activeFinisher->writeFilter.MayOverlap(begin, end)) return;
    bool needWait = false;
    {
        std::lock_guard lock(activeFinisher->mutex);
        for (const auto& slot : activeFinisher->slots) {
            if (slot.seq >= activeFinisherSeq) break;
            if (slot.held.unknown) {
                needWait = true;
                break;
            }
            for (const auto& [first, last] : slot.held.writeSpan()) {
                if (begin < last && first < end) {
                    needWait = true;
                    break;
                }
            }
            if (needWait) break;
        }
    }
    if (needWait) WaitTurn();
}

DrawFinisher::LabelLookup lookupFastLabelEntries(const std::array<DrawPipeline::FastLabelEntry, 4>& inlineLabels, std::uint8_t inlineCount, const std::vector<DrawPipeline::FastLabelEntry>& overflow, std::uint64_t address, std::size_t bytes, std::uint64_t& value) {
    const auto end = address + bytes;
    const auto check = [&](const DrawPipeline::FastLabelEntry& entry) -> DrawFinisher::LabelLookup {
        const auto entryEnd = entry.address + entry.size;
        if (address >= entryEnd || entry.address >= end) return DrawFinisher::LabelLookup::NotHeld;
        if (address < entry.address || end > entryEnd) return DrawFinisher::LabelLookup::Unknown;
        value = 0;
        std::memcpy(&value, entry.bytes.data() + (address - entry.address), bytes);
        return DrawFinisher::LabelLookup::Value;
    };
    for (auto it = overflow.rbegin(); it != overflow.rend(); ++it) {
        const auto res = check(*it);
        if (res != DrawFinisher::LabelLookup::NotHeld) return res;
    }
    for (std::size_t i = inlineCount; i > 0; --i) {
        const auto res = check(inlineLabels[i - 1]);
        if (res != DrawFinisher::LabelLookup::NotHeld) return res;
    }
    return DrawFinisher::LabelLookup::NotHeld;
}

template <typename Holder>
bool appendFastLabelEntry(Holder& holder, const DrawPipeline::FastLabelEntry& entry) {
    for (auto& existing : holder.overflowFastLabels) {
        if (existing.address == entry.address && existing.size == entry.size) {
            existing.bytes = entry.bytes;
            existing.opcode = entry.opcode;
            return false;
        }
    }
    for (std::uint8_t i = 0; i < holder.inlineFastLabelCount; ++i) {
        auto& existing = holder.inlineFastLabels[i];
        if (existing.address == entry.address && existing.size == entry.size) {
            existing.bytes = entry.bytes;
            existing.opcode = entry.opcode;
            if (holder.inlineFastLabelCount == 1u && holder.overflowFastLabels.empty()) holder.inlineLabel = entry.bytes;
            return false;
        }
    }
    if (holder.inlineFastLabelCount == 0u && holder.overflowFastLabels.empty()) {
        holder.inlineFastLabels[0] = entry;
        holder.inlineFastLabelCount = 1u;
        holder.inlineWrite = {entry.address, entry.address + entry.size};
        holder.hasInlineWrite = true;
        holder.labelAddress = entry.address;
        holder.inlineLabel = entry.bytes;
        holder.inlineLabelSize = entry.size;
        return true;
    }
    if (holder.hasInlineWrite) {
        holder.writes.push_back(holder.inlineWrite);
        holder.hasInlineWrite = false;
    }
    holder.writes.emplace_back(entry.address, entry.address + entry.size);
    if (holder.inlineFastLabelCount < holder.inlineFastLabels.size()) {
        holder.inlineFastLabels[holder.inlineFastLabelCount++] = entry;
    } else {
        holder.overflowFastLabels.push_back(entry);
    }
    return true;
}

DrawFinisher::LabelLookup DrawFinisher::PendingLabel(std::uint64_t address, std::size_t bytes, std::uint64_t& value) {
    if (!Busy() || !DrawThreadFlag(FinisherProducerBit) || !writeFilter.MayOverlap(address, address + bytes)) return LabelLookup::NotHeld;
    const auto end = address + bytes;
    std::lock_guard lock(mutex);
    for (auto it = slots.rbegin(); it != slots.rend(); ++it) {
        const auto& held = it->held;
        if (held.unknown) return LabelLookup::Unknown;
        if (held.fastLabelFn != nullptr) {
            const auto lookup = lookupFastLabelEntries(held.inlineFastLabels, held.inlineFastLabelCount, held.overflowFastLabels, address, bytes, value);
            if (lookup != LabelLookup::NotHeld) return lookup;
            continue;
        }
        const auto writes = held.writeSpan();
        const bool overlaps = std::any_of(writes.begin(), writes.end(), [&](const Range& range) { return address < range.second && range.first < end; });
        if (!overlaps) continue;
        const auto label = held.labelSpan();
        if (label.empty() || address < held.labelAddress || end > held.labelAddress + label.size()) return LabelLookup::Unknown;
        value = 0;
        std::memcpy(&value, label.data() + (address - held.labelAddress), bytes);
        return LabelLookup::Value;
    }
    return LabelLookup::NotHeld;
}

namespace {

std::atomic<std::uint64_t> pendingBlocksAnswered{0};
std::atomic<std::uint64_t> pendingBlocksVerified{0};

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

bool DrawFinisher::PendingOverlapsAny(std::span<const Range> ranges) {
    if (!Busy() || !DrawThreadFlag(FinisherProducerBit) || !writeFilter.MayOverlapAny(ranges)) return false;
    std::lock_guard lock(mutex);
    for (const auto& slot : slots) {
        const auto& held = slot.held;
        if (held.unknown) return true;
        for (const auto& [first, last] : held.writeSpan()) {
            for (const auto& [begin, end] : ranges) {
                if (begin < last && first < end) return true;
            }
        }
    }
    return false;
}

namespace {
std::size_t pendingKeyBucket(std::uint64_t value) {
    return static_cast<std::size_t>(((value ^ (value >> 32u)) * 0x9e3779b97f4a7c15ull) >> 56u);
}
}

bool DrawFinisher::PendingKey(std::uint64_t key, std::uint64_t shape) {
    if (!Busy() || !DrawThreadFlag(FinisherProducerBit)) return false;
    const bool keyHit = key != 0 && pendingKeyBuckets[pendingKeyBucket(key)].load(std::memory_order_acquire) != 0;
    const bool shapeHit = shape != 0 && pendingShapeBuckets[pendingKeyBucket(shape)].load(std::memory_order_acquire) != 0;
    if (!keyHit && !shapeHit) return false;
    std::lock_guard lock(mutex);
    return std::any_of(slots.begin(), slots.end(), [&](const Slot& slot) { return slot.held.key == key || (shape != 0 && slot.held.shape == shape); });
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
    return text;
}

bool DrawFinisher::OnFinisherThread() {
    return DrawThreadFlag(FinisherThreadBit);
}

void DrawFinisher::WaitTurn() {
    if (!DrawThreadFlag(FinisherThreadBit) || activeFinisher == nullptr || activeFinisherTurnHeld) return;
    activeFinisher->waitTurn(activeFinisherSeq);
    activeFinisherTurnHeld = true;
}

void DrawFinisher::DeferCommit(Job commit) {
    if (!DrawThreadFlag(FinisherThreadBit) || activeFinisher == nullptr || activeFinisherTurnHeld) {
        commit();
        return;
    }
    activeFinisherCommit = std::move(commit);
}

void DrawFinisher::waitTurn(std::uint64_t seq) {
    if (nextCommitSeq.load(std::memory_order_acquire) == seq) return;
    for (std::uint32_t spin = 0; spin < 1024u; ++spin) {
        if (nextCommitSeq.load(std::memory_order_acquire) == seq) return;
        SpinPause();
    }
    std::unique_lock lock(mutex);
    ++turnWaiters;
    turn.wait(lock, [&] { return nextCommitSeq.load(std::memory_order_acquire) == seq; });
    --turnWaiters;
}

void DrawFinisher::ensureWorkers() {
    if (running) return;
    running = true;
    static const bool robEnabled = std::getenv("APS5_NO_FINISHER_ROB") == nullptr;
    const std::size_t count = robEnabled ? WorkerCount : 1u;
    for (std::size_t i = 0; i < count; ++i) {
        threads[i] = std::thread([this, i] {
            SetDrawThreadFlag(FinisherThreadBit, true);
            run(i);
        });
    }
}

void DrawFinisher::Enqueue(Job job) {
    enqueueSlot(std::move(job), Pending{}, false);
}

void DrawFinisher::Enqueue(Job job, Pending held) {
    enqueueSlot(std::move(job), std::move(held), false);
}

void DrawFinisher::EnqueueParallel(Job job, Pending held) {
    static const bool robEnabled = std::getenv("APS5_NO_FINISHER_ROB") == nullptr;
    enqueueSlot(std::move(job), std::move(held), robEnabled);
}

void DrawFinisher::enqueueSlot(Job job, Pending held, bool parallel) {
    SetDrawThreadFlag(FinisherProducerBit, true);
    constexpr std::size_t depth = 512;
    std::unique_lock lock(mutex);
    if (failure != nullptr) std::rethrow_exception(std::exchange(failure, nullptr));
    if (slots.size() >= depth && GuestMemory::GpuMutex().HeldByThisThread()) throw std::runtime_error("draw finisher full while the enqueuing thread holds the GPU lock");
    while (slots.size() >= depth) {
        ++waiters;
        idle.wait(lock);
        --waiters;
    }
    if (held.key != 0) pendingKeyBuckets[pendingKeyBucket(held.key)].fetch_add(1, std::memory_order_release);
    if (held.shape != 0) pendingShapeBuckets[pendingKeyBucket(held.shape)].fetch_add(1, std::memory_order_release);
    notePendingWrites(held, true);
    slots.push_back(Slot{nextEnqueueSeq++, std::move(job), Job{}, std::move(held), nullptr, parallel, false, false});
    outstanding.fetch_add(1, std::memory_order_release);
    unpickedAtomic.fetch_add(1, std::memory_order_release);
    ensureWorkers();
    if (sleepingWorkers != 0) wake.notify_one();
}

void DrawFinisher::EnqueueFastLabel(DrawPipeline::FastLabelBatchFn fn, void* context, std::uint32_t queue, std::uint8_t opcode, std::uint64_t address, std::span<const std::byte> bytes) {
    SetDrawThreadFlag(FinisherProducerBit, true);
    constexpr std::size_t depth = 512;
    constexpr std::size_t maxCoalesced = 32;
    DrawPipeline::FastLabelEntry entry;
    entry.address = address;
    entry.size = static_cast<std::uint8_t>(bytes.size());
    entry.opcode = opcode;
    if (entry.size != 0) std::memcpy(entry.bytes.data(), bytes.data(), entry.size);
    struct ReclaimStorage {};
    auto& reclaim = HostThreadLocal<std::vector<Job>, ReclaimStorage>();
    const ClearOnExit<Job> clearReclaim{reclaim};
    std::unique_lock lock(mutex);
    if (!ran.empty()) std::swap(ran, reclaim);
    if (failure != nullptr) std::rethrow_exception(std::exchange(failure, nullptr));
    if (!slots.empty() && !slots.back().picked && slots.back().held.fastLabelFn == fn && slots.back().held.fastLabelContext == context && slots.back().held.fastLabelQueue == queue && slots.back().held.inlineFastLabelCount + slots.back().held.overflowFastLabels.size() < maxCoalesced) {
        if (appendFastLabelEntry(slots.back().held, entry)) writeFilter.NoteRange(entry.address, entry.address + entry.size, true);
        return;
    }
    if (slots.size() >= depth && GuestMemory::GpuMutex().HeldByThisThread()) throw std::runtime_error("draw finisher full while the enqueuing thread holds the GPU lock");
    while (slots.size() >= depth) {
        ++waiters;
        idle.wait(lock);
        --waiters;
    }
    Pending held;
    held.unknown = false;
    held.fastLabelFn = fn;
    held.fastLabelContext = context;
    held.fastLabelQueue = queue;
    static_cast<void>(appendFastLabelEntry(held, entry));
    notePendingWrites(held, true);
    slots.push_back(Slot{nextEnqueueSeq++, Job{}, Job{}, std::move(held), nullptr, false, false, false});
    outstanding.fetch_add(1, std::memory_order_release);
    unpickedAtomic.fetch_add(1, std::memory_order_release);
    ensureWorkers();
    if (sleepingWorkers != 0) wake.notify_one();
}

void DrawFinisher::run(std::size_t workerIndex) {
    if (workerIndex == 0) {
        NameDriverThread("draw-finish");
        PerformanceTrace::BindThread("draw finisher");
        ReserveFinisherCore();
    } else {
        char name[24];
        std::snprintf(name, sizeof(name), "draw-finish-%zu", workerIndex);
        NameDriverThread(name);
    }
    std::vector<DrawPipeline::FastLabelEntry> batchScratch;
    const auto runSlotWork = [&](Slot* s, bool isFailed) -> std::exception_ptr {
        std::exception_ptr err;
        try {
            if (!isFailed) {
                if (s->held.fastLabelFn != nullptr) {
                    if (s->held.overflowFastLabels.empty()) {
                        DrawPipeline::Queue0().EnqueueFastLabelBatch(s->held.fastLabelFn, s->held.fastLabelContext, s->held.fastLabelQueue, std::span<const DrawPipeline::FastLabelEntry>(s->held.inlineFastLabels.data(), s->held.inlineFastLabelCount));
                    } else {
                        batchScratch.clear();
                        batchScratch.insert(batchScratch.end(), s->held.inlineFastLabels.begin(), s->held.inlineFastLabels.begin() + s->held.inlineFastLabelCount);
                        batchScratch.insert(batchScratch.end(), s->held.overflowFastLabels.begin(), s->held.overflowFastLabels.end());
                        DrawPipeline::Queue0().EnqueueFastLabelBatch(s->held.fastLabelFn, s->held.fastLabelContext, s->held.fastLabelQueue, batchScratch);
                    }
                } else if (s->job) {
                    s->job();
                }
            }
        } catch (...) {
            err = std::current_exception();
        }
        return err;
    };
    const auto findPickable = [&]() -> Slot* {
        if (!slots.empty() && !slots.front().picked) return &slots.front();
        const std::size_t limit = std::min<std::size_t>(slots.size(), 128u);
        for (std::size_t i = 1; i < limit; ++i) {
            if (!slots[i].picked && slots[i].parallel) return &slots[i];
        }
        return nullptr;
    };
    for (;;) {
        Slot* slot = nullptr;
        std::uint64_t seq = 0;
        bool parallel = false;
        bool failed = false;
        {
            SpinUntil(HandoffSpinWindow(), [&] { return unpickedAtomic.load(std::memory_order_acquire) != 0; });
            std::unique_lock lock(mutex);
            for (;;) {
                slot = findPickable();
                if (slot != nullptr) break;
                ++sleepingWorkers;
                wake.wait(lock);
                --sleepingWorkers;
            }
            slot->picked = true;
            unpickedAtomic.fetch_sub(1, std::memory_order_relaxed);
            seq = slot->seq;
            parallel = slot->parallel;
            failed = failure != nullptr;
        }
        activeFinisher = this;
        activeFinisherSeq = seq;
        activeFinisherTurnHeld = !parallel;
        activeFinisherCommit = Job{};
        std::exception_ptr error = runSlotWork(slot, failed);
        Job deferredCommit = std::move(activeFinisherCommit);
        activeFinisherCommit = Job{};
        activeFinisher = nullptr;
        activeFinisherTurnHeld = false;
        bool shouldRetire = false;
        {
            std::lock_guard lock(mutex);
            const auto offset = static_cast<std::size_t>(seq - slots.front().seq);
            auto& target = slots[offset];
            target.commitStep = std::move(deferredCommit);
            target.error = error;
            target.ready = true;
            if (!retiring && !slots.empty() && slots.front().ready) {
                retiring = true;
                shouldRetire = true;
            }
        }
        if (!shouldRetire) continue;
        for (;;) {
            Job commitToRun;
            Slot* nextSerial = nullptr;
            bool runFailed = false;
            std::uint64_t serialSeq = 0;
            Job finishedJob;
            Pending finishedHeld;
            {
                std::lock_guard lock(mutex);
                if (!slots.empty() && slots.front().ready) {
                    if (slots.front().error != nullptr && failure == nullptr) failure = slots.front().error;
                    runFailed = failure != nullptr;
                    commitToRun = std::move(slots.front().commitStep);
                } else if (!slots.empty() && !slots.front().picked && !slots.front().parallel) {
                    nextSerial = &slots.front();
                    nextSerial->picked = true;
                    unpickedAtomic.fetch_sub(1, std::memory_order_relaxed);
                    serialSeq = nextSerial->seq;
                    runFailed = failure != nullptr;
                } else {
                    retiring = false;
                    if (turnWaiters != 0) turn.notify_all();
                    if (waiters != 0) idle.notify_all();
                    if (sleepingWorkers != 0 && findPickable() != nullptr) wake.notify_one();
                    break;
                }
            }
            std::exception_ptr stepError;
            if (nextSerial != nullptr) {
                activeFinisher = this;
                activeFinisherSeq = serialSeq;
                activeFinisherTurnHeld = true;
                activeFinisherCommit = Job{};
                stepError = runSlotWork(nextSerial, runFailed);
                activeFinisherCommit = Job{};
                activeFinisher = nullptr;
                activeFinisherTurnHeld = false;
            } else if (commitToRun && !runFailed) {
                activeFinisher = this;
                activeFinisherTurnHeld = true;
                try {
                    commitToRun();
                } catch (...) {
                    stepError = std::current_exception();
                }
                activeFinisher = nullptr;
                activeFinisherTurnHeld = false;
            }
            {
                std::lock_guard lock(mutex);
                if (stepError != nullptr && failure == nullptr) failure = stepError;
                finishedJob = std::move(slots.front().job);
                finishedHeld = std::move(slots.front().held);
                if (finishedHeld.key != 0) pendingKeyBuckets[pendingKeyBucket(finishedHeld.key)].fetch_sub(1, std::memory_order_release);
                if (finishedHeld.shape != 0) pendingShapeBuckets[pendingKeyBucket(finishedHeld.shape)].fetch_sub(1, std::memory_order_release);
                notePendingWrites(finishedHeld, false);
                const auto nextSeq = slots.front().seq + 1;
                slots.pop_front();
                nextCommitSeq.store(nextSeq, std::memory_order_release);
                outstanding.fetch_sub(1, std::memory_order_release);
                if (slots.empty() || (!slots.front().ready && (slots.front().picked || slots.front().parallel))) {
                    retiring = false;
                    if (turnWaiters != 0) turn.notify_all();
                    if (waiters != 0) idle.notify_all();
                    if (sleepingWorkers != 0 && findPickable() != nullptr) wake.notify_one();
                    break;
                }
            }
        }

    }
}

void DrawFinisher::Settle() {
    if (!Busy() || OnFinisherThread()) return;
    if (GuestMemory::GpuMutex().HeldByThisThread()) throw std::runtime_error("draw finisher settle under the GPU lock");
    std::unique_lock lock(mutex);
    while (!slots.empty()) {
        ++waiters;
        idle.wait(lock);
        --waiters;
    }
}

void DrawFinisher::Drain() {
    if (OnFinisherThread()) return;
    if (Busy() && GuestMemory::GpuMutex().HeldByThisThread()) throw std::runtime_error("draw finisher drain under the GPU lock");
    SpinUntil(HandoffSpinWindow() * 2, [&] { return outstanding.load(std::memory_order_acquire) == 0; });
    std::unique_lock lock(mutex);
    while (!slots.empty()) {
        ++waiters;
        idle.wait(lock);
        --waiters;
    }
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
        if (text == nullptr) return std::size_t{1024};
        const auto value = std::strtoull(text, nullptr, 10);
        return value == 0 ? std::size_t{0} : value == 1 ? std::size_t{8} : static_cast<std::size_t>(std::min<unsigned long long>(value, 2048));
    }();
    return depth;
}

std::size_t DrawPipeline::ResumeDepth() {
    return (Depth() * 3u) / 4u;
}

std::size_t DrawPipeline::QueuedItems() {
    auto& pipeline = Queue0();
    std::lock_guard lock(pipeline.mutex);
    return pipeline.items.size();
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
    std::atomic<bool> bump{true};
};

std::array<EpochSince, 4096>& epochSinces() {
    static std::array<EpochSince, 4096> sinces;
    return sinces;
}

std::atomic<std::uint64_t>& lastEpochBumpToken() {
    static std::atomic<std::uint64_t> token{0};
    return token;
}

}

void DrawPipeline::NoteEpochSince(std::uint64_t token, std::uint64_t since, bool bump) {
    auto& slot = epochSinces()[token % epochSinces().size()];
    slot.token.store(0, std::memory_order_relaxed);
    slot.since.store(since, std::memory_order_relaxed);
    slot.bump.store(bump, std::memory_order_relaxed);
    slot.token.store(token, std::memory_order_release);
    if (bump) {
        auto current = lastEpochBumpToken().load(std::memory_order_relaxed);
        while (token > current && !lastEpochBumpToken().compare_exchange_weak(current, token, std::memory_order_release, std::memory_order_relaxed)) {}
    }
}

void DrawPipeline::FollowEpoch(std::uint64_t token) {
    static thread_local std::uint64_t followed = 0;
    if (followed == token) return;
    const auto prev = followed;
    followed = token;
    const auto& slot = epochSinces()[token % epochSinces().size()];
    const bool noted = slot.token.load(std::memory_order_acquire) == token;
    const auto since = slot.since.load(std::memory_order_relaxed);
    const bool bump = slot.bump.load(std::memory_order_relaxed);
    const bool valid = noted && slot.token.load(std::memory_order_acquire) == token;
    if (valid && !bump && prev != 0 && prev >= lastEpochBumpToken().load(std::memory_order_acquire)) {
        GuestMemory::RaiseCollectSince(since);
        return;
    }
    GuestMemory::BumpCollectEpochSince(valid ? since : 0);
}

unsigned DrawPipeline::Committers() {
    return runningCommitters.load(std::memory_order_acquire);
}

void DrawPipeline::rethrowFailure() {
    if (failure == nullptr) return;
    auto error = std::exchange(failure, nullptr);
    std::rethrow_exception(error);
}

void DrawPipeline::Enqueue(Commit commit, std::vector<Range> writes, std::uint64_t labelAddress, std::vector<std::byte> labelBytes, std::vector<Range> reads, bool draw) {
    Item item;
    item.commit = std::move(commit);
    item.writes = std::move(writes);
    item.labelAddress = labelAddress;
    item.labelBytes = std::move(labelBytes);
    item.reads = std::move(reads);
    item.draw = draw;
    enqueue(std::move(item));
}

void DrawPipeline::Enqueue(CommitKind kind, Commit commit, std::vector<Range> writes, std::uint64_t labelAddress, std::vector<std::byte> labelBytes, std::vector<Range> reads, bool draw, WavefrontPrepareFn wavefrontPrepare) {
    Item item;
    item.commit = std::move(commit);
    item.wavefrontPrepare = std::move(wavefrontPrepare);
    item.writes = std::move(writes);
    item.labelAddress = labelAddress;
    item.labelBytes = std::move(labelBytes);
    item.reads = std::move(reads);
    item.draw = draw;
    item.kind = kind;
    enqueue(std::move(item));
}

void DrawPipeline::EnqueueLabel(CommitKind kind, Commit commit, std::uint64_t address, std::span<const std::byte> bytes) {
    Item item;
    item.commit = std::move(commit);
    item.kind = kind;
    if (!bytes.empty()) {
        item.labelAddress = address;
        item.inlineWrite = {address, address + bytes.size()};
        item.hasInlineWrite = true;
        if (bytes.size() <= item.inlineLabel.size()) {
            item.inlineLabelSize = static_cast<std::uint8_t>(bytes.size());
            std::memcpy(item.inlineLabel.data(), bytes.data(), item.inlineLabelSize);
        } else {
            item.labelBytes.assign(bytes.begin(), bytes.end());
        }
    }
    enqueue(std::move(item));
}

void DrawPipeline::EnqueueFastLabel(FastLabelBatchFn fn, void* context, std::uint32_t queue, std::uint8_t opcode, std::uint64_t address, std::span<const std::byte> bytes) {
    FastLabelEntry entry;
    entry.address = address;
    entry.size = static_cast<std::uint8_t>(bytes.size());
    entry.opcode = opcode;
    if (entry.size != 0) std::memcpy(entry.bytes.data(), bytes.data(), entry.size);
    EnqueueFastLabelBatch(fn, context, queue, std::span<const FastLabelEntry>(&entry, 1));
}

void DrawPipeline::EnqueueFastLabelBatch(FastLabelBatchFn fn, void* context, std::uint32_t queue, std::span<const FastLabelEntry> labels) {
    if (labels.empty()) return;
    if (DrawFinisher::Busy() && !DrawFinisher::OnFinisherThread()) DrawFinisher::Get().Drain();
    constexpr std::size_t maxCoalesced = 32;
    {
        std::lock_guard lock(mutex);
        if (!closing && items.size() >= 2 && !items.back().wavefrontClaimed && items.back().fastLabelFn == fn && items.back().fastLabelContext == context && items.back().fastLabelQueue == queue && items.back().inlineFastLabelCount + items.back().overflowFastLabels.size() + labels.size() <= maxCoalesced) {
            rethrowFailure();
            for (const auto& entry : labels) {
                if (appendFastLabelEntry(items.back(), entry)) {
                    const Range range{entry.address, entry.address + entry.size};
                    countWrites(std::span<const Range>(&range, 1), true);
                }
            }
            return;
        }
    }
    Item item;
    item.kind = CommitKind::EndOfPipe;
    item.fastLabelFn = fn;
    item.fastLabelContext = context;
    item.fastLabelQueue = queue;
    for (const auto& entry : labels) static_cast<void>(appendFastLabelEntry(item, entry));
    enqueue(std::move(item));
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
    Item item;
    item.commit = std::move(commit);
    item.writes = {{address, end}};
    item.labelAddress = address;
    item.labelBytes = std::move(bytes);
    item.store = true;
    item.kind = CommitKind::Store;
    enqueue(std::move(item));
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
        if (item.fastLabelFn != nullptr) {
            if (item.overflowFastLabels.empty()) {
                item.fastLabelFn(item.fastLabelContext, item.fastLabelQueue, std::span<const FastLabelEntry>(item.inlineFastLabels.data(), item.inlineFastLabelCount));
            } else {
                std::vector<FastLabelEntry> batch;
                batch.insert(batch.end(), item.inlineFastLabels.begin(), item.inlineFastLabels.begin() + item.inlineFastLabelCount);
                batch.insert(batch.end(), item.overflowFastLabels.begin(), item.overflowFastLabels.end());
                item.fastLabelFn(item.fastLabelContext, item.fastLabelQueue, batch);
            }
        } else if (item.commit) {
            item.commit();
        }
        return;
    }
    if (Depth() != 0 && items.size() >= Depth()) {
        if (GuestMemory::GpuMutex().HeldByThisThread()) throw std::runtime_error("draw pipeline full while the enqueuing thread holds the GPU lock");
        const auto start = std::chrono::steady_clock::now();
        while (items.size() >= Depth()) {
            ++producersWaiting;
            producerWaits.fetch_add(1, std::memory_order_release);
            idle.wait(lock);
            --producersWaiting;
        }
        fullWaitNs += elapsedNs(start);
        rethrowFailure();
    }
    depthSum += items.size();
    ++enqueued;
    heldReadRanges.Add(item.reads.size());
    countWrites(item.writeSpan(), true);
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
    if (!profile && !stats) return;
    reportIfDue(std::chrono::steady_clock::now());
}

void DrawPipeline::reportIfDue(std::chrono::steady_clock::time_point now) {
    if (now - lastReport >= std::chrono::seconds(10)) report(now);
}

void DrawPipeline::report(std::chrono::steady_clock::time_point now) {
    lastReport = now;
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


void DrawPipeline::run() {
    committerThread.store(CurrentThreadId(), std::memory_order_release);
    NameDriverThread("draw-commit");
    HostStall::MarkGuestBlockingThread();
    struct CommitterScope {
        explicit CommitterScope(DrawPipeline* self) { committerPipeline = self; }
        ~CommitterScope() { committerPipeline = nullptr; }
    } const committerScope{this};
    PerformanceTrace::BindThread("draw committer");
    ReserveCommitterCore();
    StartCommitterSampler();
    static const bool timed = std::getenv("APS5_PROFILE_DRAW") != nullptr || std::getenv("APS5_PIPELINE_STATS") != nullptr;
    static const bool wavefrontEnabled = std::getenv("APS5_NO_WAVEFRONT") == nullptr;
    std::vector<FastLabelEntry> fastBatchScratch;
    std::vector<Item*> waveWindow;
    std::vector<Item*> waveDrawItems;
    std::vector<Item*> waveLabels;
    std::vector<Graphics::WavefrontDrawSpec> waveSpecs;
    std::vector<Graphics::RecordingPool::PrimaryBatchItem> batchItems;
    Item* nextItem = nullptr;
    bool nextRun = false;
    bool hasNext = false;
    for (;;) {
        if (wavefrontEnabled && !stopped && outstanding.load(std::memory_order_acquire) >= 2u) {
            waveWindow.clear();
            {
                std::lock_guard lock(mutex);
                if (!stopped && items.size() >= 2u) {
                    std::size_t drawCount = 0;
                    for (std::size_t i = 0; i < items.size() && i < 128u; ++i) {
                        auto& it = items[i];
                        if (it.draw && it.wavefrontPrepare) {
                            waveWindow.push_back(&it);
                            ++drawCount;
                        } else if (it.fastLabelFn != nullptr || it.kind == CommitKind::DmaWrite) {
                            waveWindow.push_back(&it);
                        } else {
                            break;
                        }
                    }
                    if (drawCount < 2u) waveWindow.clear();
                    else {
                        for (auto* it : waveWindow) it->wavefrontClaimed = true;
                    }
                }
            }
            if (!waveWindow.empty()) {
                hasNext = false;
                const auto waveStart = commitClock(timed);
                std::size_t consumed = 0;
                std::exception_ptr waveFatal;
                bool waveFailed = false;
                bool waveShutdown = false;
                try {
                    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Draw);
                    std::lock_guard gpuLock(GuestMemory::GpuMutex());
                    if (waveSpecs.size() < waveWindow.size()) waveSpecs.resize(waveWindow.size());
                    waveDrawItems.clear();
                    waveLabels.clear();
                    std::size_t validCount = 0;
                    std::size_t readyDrawTotal = 0;
                    {
                        Graphics::WavefrontMemoScope waveMemoScope;
                        for (std::size_t i = 0; i < waveWindow.size(); ++i) {
                            auto* it = waveWindow[i];
                            if (!it->draw) {
                                waveLabels.push_back(it);
                                validCount = i + 1;
                                continue;
                            }
                            if (!waveLabels.empty()) {
                                bool hazardAfterLabel = false;
                                const auto drawWrites = it->writeSpan();
                                for (const auto* lbl : waveLabels) {
                                    for (const auto& [wBegin, wEnd] : lbl->writeSpan()) {
                                        for (const auto& [rBegin, rEnd] : it->reads) {
                                            if (rBegin < wEnd && wBegin < rEnd) {
                                                hazardAfterLabel = true;
                                                break;
                                            }
                                        }
                                        if (!hazardAfterLabel) {
                                            for (const auto& [dwBegin, dwEnd] : drawWrites) {
                                                if (dwBegin < wEnd && wBegin < dwEnd) {
                                                    hazardAfterLabel = true;
                                                    break;
                                                }
                                            }
                                        }
                                        if (hazardAfterLabel) break;
                                    }
                                    if (hazardAfterLabel) break;
                                }
                                if (hazardAfterLabel) break;
                            }
                            waveSpecs[readyDrawTotal].Reset();
                            if (!it->wavefrontPrepare(waveSpecs[readyDrawTotal])) break;
                            waveDrawItems.push_back(it);
                            ++readyDrawTotal;
                            validCount = i + 1;
                        }
                    }
                    const std::size_t maxPerGroup = std::clamp<std::size_t>((readyDrawTotal + 3u) / 4u, 2u, 10u);
                    struct WaveGroup {
                        std::size_t begin = 0;
                        std::size_t count = 0;
                        bool dispatched = false;
                        std::uint64_t seq = 0;
                        std::vector<std::shared_ptr<void>> retained;
                        bool ok = false;
                    };
                    std::vector<WaveGroup> groups;
                    for (std::size_t i = 0; i < readyDrawTotal;) {
                        const auto startIdx = i;
                        const auto passKey = waveSpecs[i].passKey;
                        while (i < readyDrawTotal && waveSpecs[i].ready && waveSpecs[i].passKey == passKey && (i - startIdx) < maxPerGroup) ++i;
                        groups.push_back({startIdx, i - startIdx, false, 0, {}, false});
                    }
                    auto* recorder = Graphics::Recorder::Active();
                    if ((groups.size() >= 2u || (groups.size() == 1u && readyDrawTotal >= 2u && recorder != nullptr && (!recorder->RenderPassOpen() || !waveLabels.empty()))) && recorder != nullptr) {
                        const Graphics::Context* ctx = &waveSpecs[0].context;
                        auto& pool = Graphics::DeviceRecordingPool(*ctx);
                        Graphics::OrderedAssembly<Graphics::RecordingPool::Result> assembly;
                        struct DrainAssembly {
                            std::vector<WaveGroup>& groups;
                            Graphics::OrderedAssembly<Graphics::RecordingPool::Result>& assembly;
                            ~DrainAssembly() {
                                for (auto& g : groups) {
                                    if (g.dispatched) static_cast<void>(assembly.Take(g.seq));
                                }
                            }
                        } drainAssembly{groups, assembly};
                        std::size_t inlineGroup = 0;
                        for (std::size_t g = 1; g < groups.size(); ++g) {
                            if (groups[g].count < groups[inlineGroup].count) inlineGroup = g;
                        }
                        std::vector<bool> groupNeedsFullBarrier(groups.size(), true);
                        batchItems.clear();
                        bool prevGroupWroteStorage = true;
                        for (std::size_t g = 0; g < groups.size(); ++g) {
                            const bool needFullBarrier = prevGroupWroteStorage || g == 0 || waveSpecs[groups[g].begin].passKey != waveSpecs[groups[g - 1].begin].passKey;
                            groupNeedsFullBarrier[g] = needFullBarrier;
                            bool thisGroupWritesStorage = false;
                            for (std::size_t k = groups[g].begin; k < groups[g].begin + groups[g].count; ++k) {
                                if (waveSpecs[k].resources != nullptr && !waveSpecs[k].resources->GpuWrites().empty()) {
                                    thisGroupWritesStorage = true;
                                    break;
                                }
                            }
                            prevGroupWroteStorage = thisGroupWritesStorage;
                            if (g == inlineGroup) continue;
                            groups[g].seq = assembly.Reserve();
                            groups[g].dispatched = true;
                            auto* grp = &groups[g];
                            const auto span = std::span<const Graphics::WavefrontDrawSpec>(waveSpecs.data() + grp->begin, grp->count);
                            batchItems.push_back({grp->seq, [grp, span, needFullBarrier](VkCommandBuffer cb) {
                                grp->ok = Graphics::RecordWavefrontGroup(cb, span, grp->retained, needFullBarrier);
                            }});
                        }
                        if (!batchItems.empty()) pool.RecordPrimaryBatch(assembly, batchItems);
                        Graphics::RecordingPool::Result inlineRes;
                        {
                            auto& grp = groups[inlineGroup];
                            const auto span = std::span<const Graphics::WavefrontDrawSpec>(waveSpecs.data() + grp.begin, grp.count);
                            const bool needFullBarrier = groupNeedsFullBarrier[inlineGroup];
                            inlineRes = pool.RecordPrimaryInline([&](VkCommandBuffer cb) {
                                grp.ok = Graphics::RecordWavefrontGroup(cb, span, grp.retained, needFullBarrier);
                            });
                        }
                        std::vector<std::pair<VkCommandBuffer, std::shared_ptr<void>>> pendingBatch;
                        std::vector<std::size_t> pendingGroupIndices;
                        const auto flushPendingBatch = [&] {
                            if (pendingBatch.empty()) return;
                            recorder->AppendPrimaryCommandsBatch(pendingBatch);
                            for (const auto idx : pendingGroupIndices) {
                                auto& grp = groups[idx];
                                Graphics::CommitWavefrontRetainOnly(*recorder, std::span<const Graphics::WavefrontDrawSpec>(waveSpecs.data() + grp.begin, grp.count), grp.retained);
                            }
                            pendingBatch.clear();
                            pendingGroupIndices.clear();
                        };
                        for (std::size_t g = 0; g < groups.size(); ++g) {
                            auto& grp = groups[g];
                            if (grp.dispatched) {
                                grp.dispatched = false;
                                auto res = assembly.Take(grp.seq);
                                if (res.error == nullptr && grp.ok && res.commands != VK_NULL_HANDLE) {
                                    pendingBatch.emplace_back(res.commands, std::move(res.release));
                                    pendingGroupIndices.push_back(g);
                                } else {
                                    flushPendingBatch();
                                    for (std::size_t k = grp.begin; k < grp.begin + grp.count; ++k) waveDrawItems[k]->commit();
                                }
                            } else {
                                if (inlineRes.error == nullptr && grp.ok && inlineRes.commands != VK_NULL_HANDLE) {
                                    pendingBatch.emplace_back(inlineRes.commands, std::move(inlineRes.release));
                                    pendingGroupIndices.push_back(g);
                                } else {
                                    flushPendingBatch();
                                    for (std::size_t k = grp.begin; k < grp.begin + grp.count; ++k) waveDrawItems[k]->commit();
                                }
                            }
                        }
                        flushPendingBatch();
                        for (std::size_t l = 0; l < waveLabels.size();) {
                            auto* firstLbl = waveLabels[l];
                            if (firstLbl->fastLabelFn != nullptr) {
                                const auto fn = firstLbl->fastLabelFn;
                                void* const fnCtx = firstLbl->fastLabelContext;
                                const auto fnQueue = firstLbl->fastLabelQueue;
                                fastBatchScratch.clear();
                                std::size_t endL = l;
                                while (endL < waveLabels.size() && waveLabels[endL]->fastLabelFn == fn && waveLabels[endL]->fastLabelContext == fnCtx && waveLabels[endL]->fastLabelQueue == fnQueue) {
                                    auto* lbl = waveLabels[endL];
                                    fastBatchScratch.insert(fastBatchScratch.end(), lbl->inlineFastLabels.begin(), lbl->inlineFastLabels.begin() + lbl->inlineFastLabelCount);
                                    if (!lbl->overflowFastLabels.empty()) fastBatchScratch.insert(fastBatchScratch.end(), lbl->overflowFastLabels.begin(), lbl->overflowFastLabels.end());
                                    ++endL;
                                }
                                fn(fnCtx, fnQueue, fastBatchScratch);
                                for (std::size_t k = l; k < endL; ++k) {
                                    for (const auto& [begin, end] : waveLabels[k]->writeSpan()) {
                                        if (end > begin) GuestMemory::BreakProofsRange(begin, static_cast<std::size_t>(end - begin));
                                    }
                                }
                                l = endL;
                            } else {
                                if (firstLbl->commit) firstLbl->commit();
                                for (const auto& [begin, end] : firstLbl->writeSpan()) {
                                    if (end > begin) GuestMemory::BreakProofsRange(begin, static_cast<std::size_t>(end - begin));
                                }
                                ++l;
                            }
                        }
                        consumed = validCount;
                    }
                    for (std::size_t i = 0; i < readyDrawTotal; ++i) waveSpecs[i].Reset();
                } catch (const std::exception&) {
                    waveFailed = true;
                    waveFatal = std::current_exception();
                    for (auto& spec : waveSpecs) spec.Reset();
                } catch (const ProcessShutdown&) {
                    waveShutdown = true;
                    waveFatal = std::current_exception();
                    for (auto& spec : waveSpecs) spec.Reset();
                } catch (...) {
                    waveFatal = std::current_exception();
                    for (auto& spec : waveSpecs) spec.Reset();
                }
                if (waveFatal != nullptr && !stopped) {
                    stopped = true;
                    if (!waveShutdown) Driver::Get().ReportFailure(waveFatal);
                }
                if (consumed != 0) {
                    const auto spent = timed ? static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(commitClock(timed) - waveStart).count()) : 0u;
                    const auto perItem = spent / consumed;
                    std::lock_guard lock(mutex);
                    for (std::size_t i = consumed; i < waveWindow.size(); ++i) waveWindow[i]->wavefrontClaimed = false;
                    for (std::size_t i = 0; i < consumed; ++i) {
                        countWrites(items.front().writeSpan(), false);
                        const auto kindIndex = static_cast<std::size_t>(items.front().kind);
                        kindCommits[kindIndex].fetch_add(1, std::memory_order_relaxed);
                        kindNs[kindIndex].fetch_add(perItem, std::memory_order_relaxed);
                        retired.push_back(std::move(items.front()));
                        items.pop_front();
                    }
                    retiredItems.fetch_add(consumed, std::memory_order_release);
                    commits += consumed;
                    commitNs += spent;
                    if (waveFailed) ++commitErrors;
                    if (waveFatal != nullptr && failure == nullptr) failure = waveFatal;
                    outstanding.fetch_sub(consumed, std::memory_order_release);
                    if ((producersWaiting != 0 && items.size() <= ResumeDepth()) || (drainersWaiting != 0 && items.empty())) {
                        idle.notify_all();
                    }
                    continue;
                }
                {
                    std::lock_guard lock(mutex);
                    for (auto* it : waveWindow) it->wavefrontClaimed = false;
                }
            }
        }
        Item* active = nextItem;
        bool runWork = nextRun;
        if (!hasNext) {
            SpinUntil(HandoffSpinWindow(), [&] { return outstanding.load(std::memory_order_acquire) != 0; });
            std::unique_lock lock(mutex);
            committerWaiting = true;
            wake.wait(lock, [&] { return !items.empty() || closing; });
            committerWaiting = false;
            if (items.empty()) break;
            active = &items.front();
            runWork = !stopped;
        }
        hasNext = false;
        const bool isDraw = active->draw;
        const auto start = commitClock(timed);
        std::exception_ptr fatal;
        bool failed = false;
        bool shutdown = false;
        try {
            if (runWork) {
                if (active->fastLabelFn != nullptr) {
                    if (active->overflowFastLabels.empty()) {
                        active->fastLabelFn(active->fastLabelContext, active->fastLabelQueue, std::span<const FastLabelEntry>(active->inlineFastLabels.data(), active->inlineFastLabelCount));
                    } else {
                        fastBatchScratch.clear();
                        fastBatchScratch.insert(fastBatchScratch.end(), active->inlineFastLabels.begin(), active->inlineFastLabels.begin() + active->inlineFastLabelCount);
                        fastBatchScratch.insert(fastBatchScratch.end(), active->overflowFastLabels.begin(), active->overflowFastLabels.end());
                        active->fastLabelFn(active->fastLabelContext, active->fastLabelQueue, fastBatchScratch);
                    }
                } else if (active->commit) {
                    active->commit();
                }
            }
            if (!isDraw) {
                const auto& front = *active;
                if (front.kind == CommitKind::Other) {
                    GuestMemory::BreakProofs();
                } else {
                    const auto writes = front.writeSpan();
                    for (const auto& [begin, end] : writes) {
                        if (end > begin) GuestMemory::BreakProofsRange(begin, static_cast<std::size_t>(end - begin));
                    }
                }
            }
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
            countWrites(items.front().writeSpan(), false);
            const auto kindIndex = static_cast<std::size_t>(items.front().kind);
            kindCommits[kindIndex].fetch_add(1, std::memory_order_relaxed);
            kindNs[kindIndex].fetch_add(spent, std::memory_order_relaxed);
            retired.push_back(std::move(items.front()));
            items.pop_front();
            retiredItems.fetch_add(1, std::memory_order_release);
            ++commits;
            commitNs += spent;
            if (failed) ++commitErrors;
            if (fatal != nullptr && failure == nullptr) failure = fatal;
            emptied = outstanding.fetch_sub(1, std::memory_order_acq_rel) == 1;
            if ((producersWaiting != 0 && items.size() <= ResumeDepth()) || (drainersWaiting != 0 && items.empty())) {
                idle.notify_all();
            }
            if (!items.empty()) {
                nextItem = &items.front();
                nextRun = !stopped;
                hasNext = true;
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

void DrawPipeline::Drain(DrainReason reason, std::uint32_t opcode, const char* site) {
    drainRequests[std::min<std::uint32_t>(opcode, 0x100)].fetch_add(1, std::memory_order_relaxed);
    reasonRequests[static_cast<std::size_t>(reason)].fetch_add(1, std::memory_order_relaxed);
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
        --drainersWaiting;
    }
    const auto index = static_cast<std::size_t>(reason);
    ++drains[index];
    ++drainOpcodes[std::min<std::uint32_t>(opcode, 0x100)];
    drainWaitNs[index] += elapsedNs(start);
    rethrowFailure();
    lock.unlock();
    if (trace != nullptr) trace->Add(DrainScopes[index], site, start, std::chrono::steady_clock::now());
}

std::uint64_t DrawPipeline::DrainRequestsByOpcode(std::uint32_t opcode) {
    return Queue0().drainRequests[std::min<std::uint32_t>(opcode, 0x100)].load(std::memory_order_relaxed);
}

bool DrawPipeline::HeldReads(std::uint64_t address, std::size_t bytes) {
    static const bool unordered = std::getenv("APS5_NO_QUEUED_DRAW_READ_ORDER") != nullptr;
    if (bytes == 0 || unordered) return false;
    const auto end = address + bytes;
    auto& pipeline = Queue0();
    std::lock_guard lock(pipeline.mutex);
    heldReadQueries.Add(1);
    const bool runningOnCommitter = committerPipeline == &pipeline;
    for (const auto& item : pipeline.items) {
        for (const auto& [begin, limit] : item.reads) {
            if (address >= limit || begin >= end) continue;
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

void DrawPipeline::ReleaseRunningReads() {
    std::lock_guard lock(mutex);
    if (!items.empty()) items.front().reads.clear();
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
    if (!writeFilter.MayOverlap(address, end)) return std::nullopt;
    std::lock_guard lock(mutex);
    for (auto item = items.rbegin(); item != items.rend(); ++item) {
        if (item->fastLabelFn != nullptr) {
            std::uint64_t fastValue = 0;
            const auto lookup = lookupFastLabelEntries(item->inlineFastLabels, item->inlineFastLabelCount, item->overflowFastLabels, address, bytes, fastValue);
            if (lookup == DrawFinisher::LabelLookup::Value) return fastValue;
            if (lookup == DrawFinisher::LabelLookup::Unknown) return std::nullopt;
            continue;
        }
        const auto writes = item->writeSpan();
        const bool overlaps = std::any_of(writes.begin(), writes.end(), [&](const Range& range) { return address < range.second && range.first < end; });
        if (!overlaps) continue;
        const auto label = item->labelSpan();
        if (label.empty() || address < item->labelAddress || end > item->labelAddress + label.size()) return std::nullopt;
        std::uint64_t value = 0;
        std::memcpy(&value, label.data() + (address - item->labelAddress), bytes);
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
        const auto writes = item->writeSpan();
        if (std::none_of(writes.begin(), writes.end(), [&](const Range& range) { return address < range.second && range.first < end; })) continue;
        if (!item->store) return QueuedWrite::Unknown;
        if (out.empty()) {
            answer = QueuedWrite::Stored;
            continue;
        }
        const auto label = item->labelSpan();
        if (out.size() != bytes || address < item->labelAddress || end > item->labelAddress + label.size()) return QueuedWrite::Unknown;
        std::memcpy(out.data(), label.data() + (address - item->labelAddress), bytes);
        return QueuedWrite::Stored;
    }
    return answer;
}

void DrawPipeline::countWrites(std::span<const Range> writes, bool added) {
    for (const auto& range : writes) {
        writeFilter.NoteRange(range.first, range.second, added);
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
    for (const auto& item : items) {
        const auto writes = item.writeSpan();
        watch.writes.insert(watch.writes.end(), writes.begin(), writes.end());
    }
    return watch;
}

bool DrawPipeline::WrittenSince(Watch& watch, const std::vector<Range>& reads) {
    auto hullBegin = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t hullEnd = 0;
    for (const auto& read : reads) {
        hullBegin = std::min(hullBegin, read.first);
        hullEnd = std::max(hullEnd, read.second);
    }
    const auto overlaps = [&](std::span<const Range> writes) {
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
    if (std::any_of(items.begin(), items.end(), [&](const Item& item) { return overlaps(item.writeSpan()); })) return true;
    const auto retiredNow = retiredItems.load(std::memory_order_relaxed);
    if (retiredNow == watch.retired) return false;
    const auto since = retiredNow - watch.retired;
    if (since > watch.items) return true;
    if (watch.pinned == nullptr) return overlaps(watch.writes);
    if (watch.retired < reclaimedItems || watch.retired - reclaimedItems + since > retired.size()) return true;
    countedLookups.fetch_add(1, std::memory_order_relaxed);
    const auto first = static_cast<std::size_t>(watch.retired - reclaimedItems);
    for (std::size_t index = first; index < first + static_cast<std::size_t>(since); ++index) {
        if (overlaps(retired[index].writeSpan())) return true;
    }
    return false;
}

bool DrawPipeline::Busy() const {
    return outstanding.load(std::memory_order_acquire) != 0 || (DrawThreadFlag(FinisherProducerBit) && DrawFinisher::Busy() && DrawFinisher::Overlap());
}

bool DrawPipeline::OverlapsAny(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) {
    if (DrawFinisher::Overlap() && DrawFinisher::Get().PendingOverlapsAny(ranges)) return true;
    if (!writeFilter.MayOverlapAny(ranges)) return false;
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
    if (!writeFilter.MayOverlap(address, end)) return false;
    std::lock_guard lock(mutex);
    for (const auto& [range, count] : queuedWrites) {
        if (address < range.second && range.first < end) return true;
    }
    return false;
}

}
