#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/SynchronizationStatistics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/DeferredLabels.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/HostThreadSlot.hpp"
#include <chrono>
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include <cstdlib>

namespace AgcDriver::DriverDetail {

void Driver::flushBetweenPackets(std::uint32_t queue, std::uint32_t header, bool labelPacket) {
    static const bool packetFlush = !LabelBatchSubmit() && std::getenv("APS5_NO_LABEL_PACKET_FLUSH") == nullptr;
    static const bool ownLock = std::getenv("APS5_LABEL_OWN_LOCK") != nullptr;
    static std::atomic<std::uint64_t> packetFlushes{0}, deadlineFlushes{0}, capFlushes{0}, idleFlushes{0}, boundaryReaps{0}, overdueLocks{0};
    auto& deferred = deferredLabels();
    const bool queued = !deferred.labels.empty();
    const bool queuedTable = queued && QueuedLabelTable();
    if (queuedTable) noteQueuedLabels(queue);
    const bool selfLocking = !ownLock && PacketLocksItself(header);
    bool submit = false, record = false, needsRecord = false, deferredDue = false, pendingDue = false;
    const auto pending = Graphics::Recorder::PendingLabelSince();

    struct LastReapTryTag {};
    using LastReapTry = HostThreadSlot<std::chrono::steady_clock::time_point, LastReapTryTag>;
    const bool completions = completionsPending();
    const bool reapDue = completions && (reapEachPacket() || queue == 0);

    const auto now = queued || pending.has_value() || reapDue ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};

    bool recordAtLock = false;
    if (queued) {
        if (!labelPacket) {
            record = true;

            needsRecord = !queuedTable && NeedsRecordedLabels(header) && !selfLocking;
        }
        if (now - deferred.since >= labelIdleDeadline()) record = deferredDue = true;
        if (record && !deferredDue && selfLocking && !labelTryEachPacket()) {
            record = false;
            recordAtLock = true;
        }
    }
    if (pending.has_value()) {
        if (!labelPacket && packetFlush) submit = true;
        if (pendingLabelDue(now, labelIdleDeadline())) submit = pendingDue = true;
    }
    const auto work = Graphics::Recorder::RecordedWorkSinceSubmit();
    const bool capped = !submit && !record && batchCap() != 0 && work >= batchCap();
    const bool reap = !submit && !record && !capped && reapDue && (reapEachPacket() || now - LastReapTry::Get() >= ReapInterval);
    const bool probe = !submit && !record && !recordAtLock && !capped && batchIdleCap() != 0 && !(DrawPipeline::Active() && DrawPipeline::Queue0().Busy()) && Graphics::Recorder::IdleProbeDue(batchIdleCap());
    if (!submit && !record && !capped && !reap && !probe) {
        if (recordAtLock) ++recordTriesSkipped;
        return;
    }
    if (reap) LastReapTry::Set(now);
    if (DrawPipeline::Active() && (submit || record || capped || recordAtLock)) {
        static const bool committerSubmits = std::getenv("APS5_PIPELINE_DRAIN_LABELS") == nullptr;
        if (committerSubmits && !record && !recordAtLock && DrawPipeline::Queue0().Busy()) return;
        DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Flush, 0x100, record || recordAtLock ? "record" : capped ? "capped" : "submit");
    }
    std::unique_lock gpuLock(GuestMemory::GpuMutex(), std::defer_lock);

    if (record) GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Label);
    else if (submit || capped || probe) GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);

    bool outright = needsRecord;
    if (LabelBatchSubmit()) {
        const auto grace = 4 * labelIdleDeadline();
        const bool overdue = (deferredDue && now - deferred.since >= grace) || (pendingDue && now - *pending >= grace) || (capped && work >= 2 * batchCap());
        if (overdue) ++overdueLocks;
        outright = outright || overdue;
    } else if (deferredDue || (queue == 0 && (capped || (submit && (!selfLocking || pendingDue))))) {
        outright = true;
    }
    if (outright) {
        gpuLock.lock();
    } else if (!gpuLock.try_lock()) {
        ++triesFailed[record ? TryLabel : submit || capped || probe ? TryFlush : TryReap];
        if (selfLocking && record) ++packetLockDeferred;
        else if (selfLocking && submit) ++packetSubmitDeferred;
        return;
    }
    const auto localDevice = device.Load();
    if (record || recordAtLock) {
        deferredDue = !deferred.labels.empty() && std::chrono::steady_clock::now() - deferred.since >= labelIdleDeadline();
        recordDeferredLabels(localDevice.get(), queue);

        if ((!labelPacket && packetFlush) || deferredDue) submit = true;
    }
    if (localDevice == nullptr) return;
    if (reap) {
        localDevice->ReapRecorded();
        ++boundaryReaps;
    }
    if (submit || capped || probe) {
        const auto currentPending = Graphics::Recorder::PendingLabelSince();
        const bool currentCap = batchCap() != 0 && Graphics::Recorder::RecordedWorkSinceSubmit() >= batchCap();
        const bool currentDeadline = currentPending.has_value() && pendingLabelDue(std::chrono::steady_clock::now(), labelIdleDeadline());
        const bool currentPacket = currentPending.has_value() && !labelPacket && packetFlush;
        const bool labelDeadline = currentDeadline || (currentPending.has_value() && deferredDue);
        const bool idle = probe && !currentCap && !currentPacket && !labelDeadline && submitIfGpuIdle(*localDevice, queue == 0);
        if (!currentCap && !currentPacket && !labelDeadline && !idle) return;
        if (!idle) {
            const PerformanceTrace::SubmitCauseScope cause(currentPacket ? SubmitCause::Other : labelDeadline ? SubmitCause::LabelDeadline : SubmitCause::BatchCap);
            localDevice->SubmitRecorded(queue == 0);
        }
        if (currentPacket) ++packetFlushes;
        else if (labelDeadline) ++deadlineFlushes;
        else if (idle) ++idleFlushes;
        else ++capFlushes;
    }
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;

    static std::chrono::steady_clock::time_point lastReport = std::chrono::steady_clock::now();
    if (!profile) return;
    const auto reportNow = std::chrono::steady_clock::now();
    if (reportNow - lastReport < std::chrono::seconds(10)) return;
    lastReport = reportNow;
    const auto stores = Graphics::Recorder::StoreCounts();
    const auto failed = [](TrySite site) { return static_cast<unsigned long long>(triesFailed[site].load()); };
    AgcDriver::ProfilePrint_nid_no_patch("[labels] batch flushes between packets: %llu at the next packet, %llu by deadline, %llu by size cap, %llu on an idle GPU (%llu well overdue, waited for the mutex); %llu boundary reaps; record tries skipped (self-locking next) %llu; failed tries: label %llu, flush %llu, reap %llu, poll %llu, idle %llu, capture %llu, poll-record %llu; at the packet's own lock: %llu label groups (%.0f ms), %llu submits (%.0f ms incl. queue 0's reaps), left to it by a failed try: %llu groups, %llu submits; after a capture: %llu groups recorded by a try, %llu packets redone for a queued label over the capture, %llu for captured memory that changed before recording; capture checks %llu run, %llu skipped (no unlanded wait); %llu suspend points; stores: %llu in %llu runs (%llu joined, %llu replaced, %llu WAW barriers, %llu joins refused; %llu runs recorded at submit, %llu in place before a writer or reader); DCC key stores: %llu queued in %llu runs (%llu before a writer, %llu joined a queued range, %llu guarded, %llu key blocks left to a later CPU store); queued labels: %llu noted (%llu over a recorded entry), %llu same-queue wait hits, %llu groups recorded from a poll loop, %llu from the flush hook (%llu hook accesses, %llu inside a completion skipped)\n", static_cast<unsigned long long>(packetFlushes.load()), static_cast<unsigned long long>(deadlineFlushes.load()), static_cast<unsigned long long>(capFlushes.load()), static_cast<unsigned long long>(idleFlushes.load()), static_cast<unsigned long long>(overdueLocks.load()), static_cast<unsigned long long>(boundaryReaps.load()), static_cast<unsigned long long>(recordTriesSkipped.load()), failed(TryLabel), failed(TryFlush), failed(TryReap), failed(TryPoll), failed(TryIdle), failed(TryCapture), failed(TryPollRecord), static_cast<unsigned long long>(packetLockRecords.load()), packetLockRecordUs.load() / 1000.0, static_cast<unsigned long long>(packetLockSubmits.load()), packetLockSubmitUs.load() / 1000.0, static_cast<unsigned long long>(packetLockDeferred.load()), static_cast<unsigned long long>(packetSubmitDeferred.load()), static_cast<unsigned long long>(captureTryRecords.load()), static_cast<unsigned long long>(captureRetries.load()), static_cast<unsigned long long>(captureChangeRetries.load()), static_cast<unsigned long long>(captureChecks.load()), static_cast<unsigned long long>(captureChecksSkipped.load()), static_cast<unsigned long long>(suspendPoints.load()), static_cast<unsigned long long>(stores.stores), static_cast<unsigned long long>(stores.runs), static_cast<unsigned long long>(stores.joined), static_cast<unsigned long long>(stores.replaced), static_cast<unsigned long long>(stores.wawBarriers), static_cast<unsigned long long>(stores.joinsRefused), static_cast<unsigned long long>(stores.runsAtSubmit), static_cast<unsigned long long>(stores.runsForced), static_cast<unsigned long long>(stores.keyStores), static_cast<unsigned long long>(stores.keyStoreRuns), static_cast<unsigned long long>(stores.keyStoreRunsForWriter), static_cast<unsigned long long>(stores.keyStoresJoined), static_cast<unsigned long long>(stores.keyStoresGuarded), static_cast<unsigned long long>(stores.keyBlocksLeftToCpu), static_cast<unsigned long long>(stores.queuedNoted), static_cast<unsigned long long>(stores.queuedOverRecorded), static_cast<unsigned long long>(stores.queuedHits), static_cast<unsigned long long>(pollLabelRecords.load()), static_cast<unsigned long long>(hookLabelRecords.load()), static_cast<unsigned long long>(stores.queuedHookRecords), static_cast<unsigned long long>(stores.queuedHookInCompletion));
}

}
