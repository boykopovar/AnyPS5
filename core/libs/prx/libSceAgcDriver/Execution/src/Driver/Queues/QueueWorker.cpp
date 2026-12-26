#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/HostStall.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/SubmissionRing.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/DeferredLabels.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/SynchronizationStatistics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/WorkerAffinity.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/WaitMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libSceAgcDriver/Execution/include/WorkerSampler.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <utility>
#include <vector>

namespace AgcDriver::DriverDetail {

namespace {

constexpr auto IdleResultsQuietPeriod = std::chrono::milliseconds(50);

}

FrameTiming* Driver::frameTiming() {
    if (!APS5_ENABLE_TIMING_LOG) return nullptr;
    if (pendingFrameTiming == nullptr) pendingFrameTiming = std::make_shared<FrameTiming>(++frameSerial, true);
    return pendingFrameTiming.get();
}

FrameTiming* Driver::includeTimingSubmission(const Submission& submission, bool firstSegment) {
    if (!APS5_ENABLE_TIMING_LOG) return nullptr;
    auto* frame = submission.queue == 0 ? frameTiming() : FrameTiming::Async();
    require(submission.receivedAt != FrameTiming::Clock::time_point{} && submission.receivedAt <= submission.enqueuedAt && submission.enqueuedAt <= submission.dequeuedAt && submission.dequeuedAt <= submission.orderedAt, "invalid submission timing order");
    if (submission.queue == 0) frame->IncludeSubmission(submission.serial, submission.receivedAt, submission.enqueuedAt, submission.orderedAt, firstSegment);
    else if (firstSegment) {
        frame->Add(frame->Get("Submission", "accept"), submission.enqueuedAt - submission.receivedAt);
        frame->Add(frame->Get("Submission", "queue"), submission.orderedAt - submission.enqueuedAt);
    }
    if (firstSegment) {
        frame->Add(frame->Get("Submission", "dequeue"), submission.dequeuedAt - submission.enqueuedAt);
        frame->Add(frame->Get("Submission", "order_wait"), submission.orderedAt - submission.dequeuedAt);
        if (!submission.suspend) {
            frame->Add(frame->Get("Submission", "copy"), submission.copiedAt - submission.receivedAt, submission.commands.size() * sizeof(std::uint32_t));
            frame->Add(frame->Get("Submission", "validate"), submission.validatedAt - submission.copiedAt);
            frame->Add(frame->Get("Submission", "flip_room_wait"), submission.roomReadyAt - submission.validatedAt);
            frame->Add(frame->Get("Submission", "reserve_enqueue"), submission.enqueuedAt - submission.roomReadyAt);
        }
    }
    return frame;
}

void Driver::markCompleted(std::uint64_t serial) {
    static const bool traceGpu = std::getenv("APS5_TRACE_GPU") != nullptr;
    if (traceGpu) std::fprintf(stderr, "[gpu] %.1f completed serial=%llu (in order up to %llu)\n", TraceMs(), static_cast<unsigned long long>(serial), static_cast<unsigned long long>(completed));
    reopenExemptions.erase(serial);
    completedOutOfOrder.insert(serial);
    while (!completedOutOfOrder.empty() && *completedOutOfOrder.begin() == completed + 1) {
        completed = *completedOutOfOrder.begin();
        completedOutOfOrder.erase(completedOutOfOrder.begin());
    }
}

bool& Driver::completionDeferred() {
    static thread_local bool deferred = false;
    return deferred;
}

void Driver::deferCompletion(const Submission& submission) {
    std::uint64_t received = submission.received;
    {
        std::lock_guard lock(mutex);
        if (queue0Executing != 0) received = std::min(received, queue0Executing);
        queue0Uncommitted.push_back(received);
        queue0Deferred.insert(submission.serial);
        queue0ExecutingSerial = 0;
    }
    completionDeferred() = true;
    static const bool traceGpu = std::getenv("APS5_TRACE_GPU") != nullptr;
    if (traceGpu) std::fprintf(stderr, "[gpu] %.1f deferred completion serial=%llu to the draw pipeline\n", TraceMs(), static_cast<unsigned long long>(submission.serial));
    DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::Completion, [this, serial = submission.serial, received, labelWrites = submission.labelWrites, progress = submission.progress, flipWork = submission.holdsFlip ? submission.flipWork : nullptr] {
        completeSubmission(serial, received, labelWrites, progress, flipWork);
    }, {});
}

void Driver::submitOpenWork(const std::shared_ptr<SubmissionProgress>& progress, SubmitCause cause) {
    const bool work = !deferredLabels().labels.empty() || Graphics::Recorder::PendingLabelSince().has_value() || Graphics::Recorder::WorkSinceSubmit();
    if (!work && !progress) return;
    ++submissionCosts(0).endSubmits;
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::End);
    std::lock_guard gpuLock(GuestMemory::GpuMutex());
    const auto localDevice = device.Load();
    if (work) {
        recordDeferredLabels(localDevice.get(), 0);
        const PerformanceTrace::SubmitCauseScope scope(cause);
        if (localDevice != nullptr) localDevice->SubmitRecorded(true);
    }
    if (progress) progress->Publish(localDevice, localDevice ? localDevice->SubmittedEpoch() : 0);
}

void Driver::wakeQueueZeroForCompletions() {
    if (!completionsPending()) return;
    std::lock_guard lock(mutex);
    changed.notify_all();
}

void Driver::WakeDormantQueue0() {
    std::lock_guard lock(mutex);
    idleEpoch.fetch_add(1, std::memory_order_release);
    if (!queue0Dormant.load(std::memory_order_relaxed)) return;
    changed.notify_all();
}

std::uint64_t Driver::submitFlipWork(std::uint32_t queue, SubmitCause cause) {
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::End);
    std::lock_guard gpuLock(GuestMemory::GpuMutex());
    const auto localDevice = device.Load();
    recordDeferredLabels(localDevice.get(), queue);
    const PerformanceTrace::SubmitCauseScope scope(cause);
    return localDevice != nullptr ? localDevice->SubmitAndEpoch() : 0;
}

void Driver::completeSubmission(std::uint64_t serial, std::uint64_t received, std::span<const std::uint64_t> labelWrites, const std::shared_ptr<SubmissionProgress>& progress, const std::shared_ptr<FlipWork>& flipWork) {
    struct Complete {
        Driver& driver;
        std::uint64_t serial, received;
        std::span<const std::uint64_t> labelWrites;
        ~Complete() {
            bool notify = true;
            {
                std::lock_guard lock(driver.mutex);
                driver.queue0Deferred.erase(serial);
                driver.markCompleted(serial);
                driver.forgetUnfinishedWrites(driver.workers.at(0), labelWrites);
                const auto found = std::find(driver.queue0Uncommitted.begin(), driver.queue0Uncommitted.end(), received);
                if (found != driver.queue0Uncommitted.end()) driver.queue0Uncommitted.erase(found);
                const bool storesPending = driver.queue0Uncommitted.empty() && Graphics::StorageTexture::AnyPending();
                if (storesPending) driver.idleEpoch.fetch_add(1, std::memory_order_release);
                notify = storesPending || driver.idleWaiters != 0 || driver.orderHolders.load(std::memory_order_acquire) != 0 || completionsPending();
            }
            if (notify) driver.changed.notify_all();
        }
    } complete{*this, serial, received, labelWrites};
    try {
        if (flipWork != nullptr) finishFlipWork(flipWork, submitFlipWork(0, SubmitCause::EndOfSubmission));
        else submitOpenWork(progress, SubmitCause::EndOfSubmission);
    } catch (const ProcessShutdown&) {
        throw;
    } catch (...) {
        ReportFailure(std::current_exception());
        throw;
    }
}

const std::atomic<std::uint64_t>*& Driver::workerQueued() {
    static thread_local const std::atomic<std::uint64_t>* queued = nullptr;
    return queued;
}

std::atomic<std::uint64_t>*& Driver::workerPacket() {
    static thread_local std::atomic<std::uint64_t>* packet = nullptr;
    return packet;
}

void Driver::reapCompletionLabels() {
    std::unique_lock gpuLock(GuestMemory::GpuMutex(), std::try_to_lock);
    if (!gpuLock.owns_lock()) {
        ++triesFailed[TryIdle];
        return;
    }

    if (!completionsPending()) return;

    bumpEpoch(&EpochBumps::reaps);
    if (const auto localDevice = device.Load()) localDevice->ReapRecorded();
}

void Driver::run(std::uint32_t id) noexcept {
    onWorkerThread() = true;
    HostStall::MarkGuestBlockingThread();
    epochQueue() = id;
    char role[32];
    std::snprintf(role, sizeof role, "queue worker 0x%x", id);
    PinWorkerThread(role);
    char threadName[16];
    std::snprintf(threadName, sizeof threadName, "qworker 0x%x", id);
    NameDriverThread(threadName);

    GuestMemory::TagGpuLockThread(id);
    StartWorkerSampler(id);
    Submission submission;
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    static const bool idleStore = std::getenv("APS5_NO_IDLE_STORE") == nullptr;
    auto& costs = submissionCosts(id);
    try {
        PerformanceTrace::BindThread(role);
        for (;;) {
            submission = Submission{};
            struct Running {
                std::atomic<std::uint32_t>& count;
                std::atomic<std::uint64_t>& idleEpoch;
                std::condition_variable& changed;
                std::mutex& mutex;
                bool active = false;
                Running(std::atomic<std::uint32_t>& count, std::atomic<std::uint64_t>& idleEpoch, std::condition_variable& changed, std::mutex& mutex)
                    : count(count), idleEpoch(idleEpoch), changed(changed), mutex(mutex) {}
                void Start() {
                    count.fetch_add(1, std::memory_order_acq_rel);
                    active = true;
                }
                ~Running() {
                    if (active && count.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                        {
                            std::lock_guard lock(mutex);
                            idleEpoch.fetch_add(1, std::memory_order_release);
                        }
                        changed.notify_all();
                    }
                }
            } running{runningWorkers, idleEpoch, changed, mutex};
            static const bool traceGpu = std::getenv("APS5_TRACE_GPU") != nullptr;
            {
                PerformanceContext timingContext(id == 0 ? frameTiming() : FrameTiming::Async());
                PerformanceTimer timing("Driver.WorkerWait");
                std::unique_lock lock(mutex);
                timing.Mark("mutex_wait");
                auto& worker = workers.at(id);
                auto& pending = worker.pending;
                workerQueued() = &worker.queued;
                workerPacket() = &worker.executingPacket;
                if (traceGpu && pending.empty()) std::fprintf(stderr, "[gpu] %.1f idle queue=0x%x\n", TraceMs(), id);
                const auto ready = [&] { return failure || stopping || !pending.empty(); };
                const auto allQueuesIdle = [&] {
                    return runningWorkers.load(std::memory_order_acquire) == 0 && queue0Uncommitted.empty()
                        && std::all_of(workers.begin(), workers.end(), [](const auto& item) { return item.second.pending.empty(); });
                };
                const auto idleResultsPending = [&] {
                    return idleStore && id == 0 && Graphics::StorageTexture::AnyPending() && allQueuesIdle() && !completionsPending();
                };
                const auto poll = [&](const auto& done) {
#ifdef _WIN32
                    lock.unlock();
                    PollSleep();
                    lock.lock();
                    return done();
#else
                    return changed.wait_for(lock, std::chrono::milliseconds(1), done);
#endif
                };

                bool resumeIdleStore = false;
                while (!ready()) {
                    if (!completionsPending() || (id != 0 && Graphics::Recorder::PendingCompletionLabels() == 0)) {
                        const auto idleEpochAtCheck = idleEpoch.load(std::memory_order_acquire);
                        const bool storeIdleResults = idleResultsPending();
                        const bool resumed = std::exchange(resumeIdleStore, false);
                        if (storeIdleResults && !resumed) {
                            queue0Dormant.store(true, std::memory_order_relaxed);
                            const auto quietUntil = std::chrono::steady_clock::now() + IdleResultsQuietPeriod;
                            const auto idleEpochAtWait = idleEpoch.load(std::memory_order_acquire);
                            changed.wait_until(lock, quietUntil, [&] {
                                return ready() || idleEpoch.load(std::memory_order_acquire) != idleEpochAtWait || completionsPending();
                            });
                            queue0Dormant.store(false, std::memory_order_relaxed);
                            if (ready()) break;
                            if (idleEpoch.load(std::memory_order_acquire) != idleEpochAtWait) {
                                continue;
                            }
                            if (!idleResultsPending()) continue;
                        }
                        lock.unlock();
                        bool storeYielded = false;
                        std::uint64_t guestGenerationAtStoreStart = 0;
                        if (storeIdleResults) {
                            const auto queueBusy = [&] { return worker.queued.load(std::memory_order_acquire) != 0 || runningWorkers.load(std::memory_order_acquire) != 0; };
                            if (const auto localDevice = device.Load()) {
                                guestGenerationAtStoreStart = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
                                storeYielded = !localDevice->StoreIdleResults(true, queueBusy);
                            }
                        }
                        lock.lock();
                        if (storeYielded) {
                            const auto handedOff = [&] {
                                return ready() || completionsPending() || idleEpoch.load(std::memory_order_acquire) != idleEpochAtCheck || GuestMemory::GpuMutex().Waiters() == 0;
                            };
                            while (!handedOff()) poll(handedOff);

                            if (!ready() && !completionsPending()
                                && idleEpoch.load(std::memory_order_acquire) == idleEpochAtCheck
                                && id == 0 && allQueuesIdle()) {
                                auto observedGeneration = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
                                std::vector<std::pair<std::uint64_t, std::uint64_t>> changes;
                                std::uint64_t currentGeneration = observedGeneration;
                                bool registryStable = GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(observedGeneration, changes, currentGeneration);
                                const bool registryChurned = observedGeneration != guestGenerationAtStoreStart || !registryStable || currentGeneration != observedGeneration;
                                if (registryChurned) {
                                    observedGeneration = currentGeneration;
                                    auto stableSince = std::chrono::steady_clock::time_point{};
                                    bool hasStableSince = registryStable;
                                    if (hasStableSince) stableSince = std::chrono::steady_clock::now();
                                    queue0Dormant.store(true, std::memory_order_relaxed);
                                    const auto interrupted = [&] {
                                        return ready() || completionsPending()
                                            || idleEpoch.load(std::memory_order_acquire) != idleEpochAtCheck
                                            || !allQueuesIdle();
                                    };
                                    while (!interrupted()) {
                                        const auto generation = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
                                        if (generation != observedGeneration) {
                                            observedGeneration = generation;
                                            hasStableSince = false;
                                        }
                                        changes.clear();
                                        registryStable = GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(observedGeneration, changes, currentGeneration);
                                        if (!registryStable) {
                                            observedGeneration = currentGeneration;
                                            hasStableSince = false;
                                        } else if (currentGeneration != observedGeneration) {
                                            observedGeneration = currentGeneration;
                                            hasStableSince = false;
                                        } else if (!hasStableSince) {
                                            stableSince = std::chrono::steady_clock::now();
                                            hasStableSince = true;
                                        }

                                        const auto now = std::chrono::steady_clock::now();
                                        if (hasStableSince && now - stableSince >= IdleResultsQuietPeriod) {
                                            const auto finalGeneration = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
                                            changes.clear();
                                            const bool finalStable = GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(finalGeneration, changes, currentGeneration);
                                            if (finalStable && currentGeneration == finalGeneration && finalGeneration == observedGeneration) break;
                                            observedGeneration = currentGeneration;
                                            hasStableSince = false;
                                        }
                                        poll(interrupted);
                                    }
                                    queue0Dormant.store(false, std::memory_order_relaxed);
                                }
                            }
                        }
                        if (ready()) break;
                        const bool epochMoved = idleEpoch.load(std::memory_order_acquire) != idleEpochAtCheck;
                        if (id == 0 && allQueuesIdle() && !completionsPending()
                            && ((idleStore && (!storeIdleResults || storeYielded) && Graphics::StorageTexture::AnyPending()) || epochMoved)) {
                            resumeIdleStore = storeYielded && !epochMoved;
                            continue;
                        }
                        if (id == 0) queue0Dormant.store(true, std::memory_order_relaxed);
                        const auto idleEpochAtWait = idleEpoch.load(std::memory_order_acquire);
                        changed.wait(lock, [&] { return ready() || (id == 0 && (idleEpoch.load(std::memory_order_acquire) != idleEpochAtWait || completionsPending())); });
                        if (id == 0) queue0Dormant.store(false, std::memory_order_relaxed);
                        continue;
                    }
                    if (poll(ready)) break;
                    lock.unlock();
                    reapCompletionLabels();
                    lock.lock();
                }
                timing.Mark("idle_and_completion_poll");
                rethrowFailure();
                if (stopping || shutdownToken.stop_requested() || pending.empty()) {
                    break;
                }
                submission = std::move(pending.front());
                pending.pop_front();
                worker.executingPacket.store(0, std::memory_order_relaxed);
                worker.executing = true;
                if (QueueCensusEnabled()) worker.census = censusSegment(submission);
                if (APS5_ENABLE_TIMING_LOG) submission.dequeuedAt = std::chrono::steady_clock::now();
                if (id == 0) queue0Executing = submission.suspend ? 0 : submission.received;
                if (id == 0) queue0ExecutingSerial = submission.serial;
                struct OrderHold {
                    std::atomic<std::uint32_t>& holders;
                    explicit OrderHold(std::atomic<std::uint32_t>& holders) : holders(holders) { holders.fetch_add(1, std::memory_order_acq_rel); }
                    ~OrderHold() { holders.fetch_sub(1, std::memory_order_acq_rel); }
                    OrderHold(const OrderHold&) = delete;
                    OrderHold& operator=(const OrderHold&) = delete;
                };
                if (id == 0 && !submission.suspend) {
                    {
                        OrderHold hold{orderHolders};
                        const auto released = [&] { return failure || stopping || !waitFreeBefore(submission.received); };
                        StallWatch stall(id);
                        while (!released() && !poll(released)) stall.Check("order behind other queues for event", submission.received, &lock);
                    }
                    rethrowFailure();
                }
                if (id != 0) {
                    worker.executingWaitFree = submission.waitFree ? submission.received : 0;
                    worker.executingWaits = !submission.waitFree && !submission.suspend;
                }
                if (submission.waitFree) {
                    {
                        OrderHold hold{orderHolders};
                        const auto released = [&] { return failure || stopping || orderReleased(id, submission.received); };
                        StallWatch stall(id);
                        const auto wake = [&](const auto& done) { return changed.wait_for(lock, OrderHoldWait(), done); };
                        while (!released() && !wake(released)) stall.Check("order behind queue 0 for event", submission.received, &lock);
                    }
                    rethrowFailure();
                }
                if (APS5_ENABLE_TIMING_LOG) submission.orderedAt = std::chrono::steady_clock::now();
                timing.Mark("dequeue_order");
                worker.queued.fetch_sub(1, std::memory_order_acq_rel);
                running.Start();
                if (profile && submission.enqueuedAt != std::chrono::steady_clock::time_point{}) costs.dequeueNs += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - submission.enqueuedAt).count());
            }
            retireLabelTakes(id, submission.received);
            if (!executeRewrittenRoot(submission)) execute(submission);
            if (submission.progress && submission.rewindTail == nullptr && !completionDeferred()) submitOpenWork(submission.progress, SubmitCause::EndOfSubmission);
            if (traceGpu) std::fprintf(stderr, "[gpu] %.1f done serial=%llu queue=0x%x\n", TraceMs(), static_cast<unsigned long long>(submission.serial), id);
            const auto completeStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            PerformanceContext completionContext(id == 0 ? frameTiming() : FrameTiming::Async());
            PerformanceTimer completionTiming("Driver.Completion");
            bool notify = true;
            {
                std::unique_lock lock(mutex);
                rethrowFailure();
                if (!std::exchange(completionDeferred(), false)) {
                    auto& worker = workers.at(id);
                    if (id == 0 && !deferredLabels().labels.empty() &&
                        (idleWaiters != 0 || worker.pending.empty() || reopenExemptions.contains(worker.pending.front().serial))) {
                        lock.unlock();
                        submitOpenWork(nullptr, SubmitCause::EndOfSubmission);
                        lock.lock();
                        rethrowFailure();
                    }
                    markCompleted(submission.serial);
                    forgetUnfinishedWrites(worker, submission);
                }
                workers.at(id).executing = false;
                if (id == 0) queue0Executing = 0;
                if (QueueCensusEnabled()) workers.at(id).census = {};
                if (id == 0) queue0ExecutingSerial = 0;
                if (id != 0) {
                    workers.at(id).executingWaitFree = 0;
                    workers.at(id).executingWaits = false;
                }

                notify = idleWaiters != 0 || orderHolders.load(std::memory_order_acquire) != 0;
            }
            if (notify) changed.notify_all();
            else ++costs.notifiesSkipped;
            if (profile) costs.completeNs += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - completeStart).count());
        }
    } catch (const ProcessShutdown&) {
        submission = Submission{};
    } catch (...) {
        const auto error = std::current_exception();
        for (const auto& [offset, flip] : submission.flips) flip->Fail(error);
        ReportFailure(error);
    }
}

}
