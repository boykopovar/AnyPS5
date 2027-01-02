#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "Equeue.hpp"
#include "prx/libkernel/Semaphore/include/Ksem.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#include "prx/libkernel/Socket/include/SocketRuntime.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/HostStreams.hpp"
#include "prx/libkernel/File/include/RandomDevice.hpp"
#include "prx/libkernel/File/include/SharedMemory.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

static constexpr std::uint64_t FileRepollNs = 1000000;
static std::atomic<void (*)(int descriptor)> g_measureFileEnteredForTests{nullptr};
static std::atomic<void (*)(int descriptor)> g_measureWaitEnteredForTests{nullptr};

extern "C" void EqueueMeasureFileEnteredForTests_nid_no_patch(void (*hook)(int descriptor)) {
    g_measureFileEnteredForTests.store(hook, std::memory_order_release);
}

extern "C" void EqueueMeasureWaitEnteredForTests_nid_no_patch(void (*hook)(int descriptor)) {
    g_measureWaitEnteredForTests.store(hook, std::memory_order_release);
}

struct UnreadFile {
    bool measured = false;
    std::int64_t bytes = 0;
};

static UnreadFile UnreadFileBytes(int file) {
    FileStat status{};
    if (sceKernelFstat(file, &status) != 0) {
        return {};
    }
    const std::int64_t offset = sceKernelLseek(file, 0, 1);
    if (offset < 0) {
        return {};
    }
    return {true, status.st_size - offset};
}

bool EqueueRegularFile(int descriptor) {
    if (File::IsHostStream(descriptor) || IsKsemDescriptor_nid_no_patch(descriptor)) {
        return false;
    }
    FileStat status{};
    return sceKernelFstat(descriptor, &status) == 0 && (status.st_mode & 0170000) == 0100000;
}

KernelEqueueEvent EqueueFileEvent(int descriptor, int16_t filter, uint16_t flags, void* udata) {
    KernelEqueueEvent event{};
    event.event.ident = static_cast<uintptr_t>(descriptor);
    event.event.filter = filter;
    event.event.flags = flags;
    event.event.udata = udata;
    event.filter.repoll = true;
    if (filter == EVFILT_WRITE) {
        event.filter.pollFunc = [](KernelEqueueEvent* e) {
            e->event.data = 0;
            return true;
        };
    } else {
        event.filter.owner = std::make_shared<UnreadFile>();
        event.filter.pollFunc = [](KernelEqueueEvent* e) {
            const auto* unread = static_cast<const UnreadFile*>(e->filter.owner.get());
            if (!unread->measured || (unread->bytes == 0 && !e->lowWaterAlwaysMet)) {
                return false;
            }
            e->event.data = static_cast<intptr_t>(unread->bytes);
            return true;
        };
    }
    event.filter.resetFunc = [](KernelEqueueEvent* e) {
        e->triggered = false;
    };
    return event;
}

static std::mutex g_equeueMutex;
static std::uint32_t g_nextEqueueId = 1;
static std::atomic<std::size_t> g_watchedKqueues{0};

struct KernelEqueuePrivate::WaitSet {
    std::vector<GuestSockets::Interest> interests;
    std::vector<std::shared_ptr<void>> held;
    std::vector<std::shared_ptr<KernelEqueuePrivate>> queues;
    uint64_t nearestTimerNs = std::numeric_limits<uint64_t>::max();
    bool repoll = false;
};

extern "C" {

KernelEqueuePrivate::KernelEqueuePrivate(KernelEqueue handle, bool reportOncePerWait) : m_handle(handle), m_reportOncePerWait(reportOncePerWait) {}

KernelEqueuePrivate::~KernelEqueuePrivate() {
    Close();
}

uint64_t KernelEqueuePrivate::MonotonicNs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()
        ).count()
    );
}

void KernelEqueuePrivate::Close() {
    std::unique_lock lock(m_mutex);
    if (m_closed) {
        return;
    }
    m_closed = true;
    for (auto& ev : m_events) {
        if (ev.filter.deleteEventFunc != nullptr) {
            auto owner = ev.filter.owner;
            ev.filter.deleteEventFunc(m_handle, &ev);
        }
    }
    m_events.clear();
    if (m_watched.exchange(false)) {
        g_watchedKqueues.fetch_sub(1);
    }
    m_cond.NotifyAll();
    WakePollers();
}

void KernelEqueuePrivate::TriggerExpiredTimers(uint64_t nowNs) {
    for (auto& ev : m_events) {
        const bool periodicTimer = ev.event.filter == EVFILT_TIMER && ev.intervalNs != 0;
        if ((ev.enabled || periodicTimer) && ev.deadlineNs != 0 && ev.deadlineNs <= nowNs) {
            if (ev.event.filter == EVFILT_TIMER) {
                const uint64_t count = ev.intervalNs == 0
                    ? (ev.triggered ? 0 : 1)
                    : 1 + (nowNs - ev.deadlineNs) / ev.intervalNs;
                ev.event.data += static_cast<intptr_t>(count);
                ev.deadlineNs += count * ev.intervalNs;
            }
            if (ev.enabled && !ev.triggered) NoteActivated(ev);
            ev.triggered = true;
        }
    }
}

bool KernelEqueuePrivate::NextTimerWaitMicros(uint64_t nowNs, uint32_t* out) const {
    uint64_t nearest = std::numeric_limits<uint64_t>::max();
    for (const auto& ev : m_events) {
        if (ev.enabled && !ev.triggered && ev.deadlineNs != 0) {
            nearest = std::min(nearest, ev.deadlineNs);
        }
    }
    if (nearest == std::numeric_limits<uint64_t>::max()) {
        return false;
    }
    const uint64_t remainingNs = nearest > nowNs ? nearest - nowNs : 0;
    const uint64_t roundedUs = std::max<uint64_t>(1, (remainingNs + 999u) / 1000u);
    *out = static_cast<uint32_t>(std::min<uint64_t>(roundedUs, std::numeric_limits<uint32_t>::max()));
    return true;
}

bool KernelEqueuePrivate::PollEvents(std::optional<std::uintptr_t> only) {
    bool polled = false;
    for (auto& ev : m_events) {
        if (ev.enabled && ev.filter.pollFunc != nullptr && (!only || ev.event.ident == *only)) {
            const bool was = ev.triggered;
            ev.triggered = ev.filter.pollFunc(&ev);
            if (!was && ev.triggered) NoteActivated(ev);
            polled = true;
        }
    }
    return polled;
}

void KernelEqueuePrivate::NoteActivated(KernelEqueueEvent& event) {
    if (event.event.filter == EVFILT_USER || m_watched.load()) {
        if (event.queued) {
            return;
        }
        event.queued = true;
    }
    ++m_activations;
}

bool KernelEqueuePrivate::ReportsOnceQueued(KernelEqueueEvent& event) {
    if (!std::exchange(event.queued, false)) return false;
    if (!event.enabled) {
        if (event.event.filter == EVFILT_USER) event.userActiveWhileDisabled = true;
        return false;
    }
    if ((event.event.flags & EV_ONESHOT) == 0) return false;
    if (event.event.filter == EVFILT_READ && !event.filter.watched && !event.filter.repoll && !GuestSockets::IsSocket(static_cast<int>(event.event.ident))) {
        event.event.data = 0;
    }
    event.triggered = true;
    return true;
}

void KernelEqueuePrivate::KeepQueuedAfterReport(KernelEqueueEvent& event) {
    const bool level = event.filter.pollFunc != nullptr && (event.event.flags & EV_CLEAR) == 0;
    event.queued = event.queued && event.enabled && (event.triggered || level);
}

bool KernelEqueuePrivate::AnyWatched() {
    return g_watchedKqueues.load() != 0;
}

void KernelEqueuePrivate::MarkWatched() {
    std::lock_guard lock(m_mutex);
    if (m_closed || m_watched.exchange(true)) {
        return;
    }
    g_watchedKqueues.fetch_add(1);
    for (auto& event : m_events) {
        if (event.event.filter != EVFILT_USER) event.queued = event.enabled && event.triggered;
    }
}

void KernelEqueuePrivate::QueueReadyNotes(std::uintptr_t ident) {
    std::unique_lock lock(m_mutex);
    const auto before = m_activations;
    MeasureFiles(lock, ident);
    if (m_closed) {
        return;
    }
    TriggerExpiredTimers(MonotonicNs());
    PollEvents(ident);
    if (m_activations != before) {
        m_cond.NotifyAll();
        WakePollers();
    }
}

void KernelEqueuePrivate::MeasureFiles(std::unique_lock<std::mutex>& lock, std::optional<std::uintptr_t> only) {
    std::vector<std::pair<int, std::shared_ptr<void>>> files;
    for (const auto& e : m_events) {
        if (e.enabled && e.filter.repoll && e.event.filter == EVFILT_READ && (!only || e.event.ident == *only)) {
            files.emplace_back(static_cast<int>(e.event.ident), e.filter.owner);
        }
    }
    if (files.empty()) {
        return;
    }
    std::vector<UnreadFile> measured;
    measured.reserve(files.size());
    m_measuring.reserve(m_measuring.size() + files.size());
    struct Measuring {
        KernelEqueuePrivate& queue;
        std::unique_lock<std::mutex>& lock;
        const std::vector<std::pair<int, std::shared_ptr<void>>>& files;
        bool active = false;
        TimedWait::ThreadExitCleanup exitCleanup;

        Measuring(KernelEqueuePrivate& queue, std::unique_lock<std::mutex>& lock, const std::vector<std::pair<int, std::shared_ptr<void>>>& files)
            : queue(queue), lock(lock), files(files) {}

        ~Measuring() { Release(); }
        Measuring(const Measuring&) = delete;
        Measuring& operator=(const Measuring&) = delete;

        void Activate() {
            active = true;
            exitCleanup.Register(&RemoveOnThreadExit, this);
        }

        void EraseLocked() {
            for (const auto& [file, owner] : files) {
                const auto found = std::find(queue.m_measuring.begin(), queue.m_measuring.end(), file);
                if (found != queue.m_measuring.end()) {
                    queue.m_measuring.erase(found);
                }
            }
            queue.m_measured.NotifyAll();
        }

        void Release() {
            if (!active) return;
            TimedWait::DeliveryDeferral deferral;
            if (!active) return;
            exitCleanup.Unregister();
            active = false;
            if (!lock.owns_lock()) {
                lock.lock();
            }
            EraseLocked();
        }

        static void RemoveOnThreadExit(void* raw) {
            auto* self = static_cast<Measuring*>(raw);
            if (!self->active) return;
            self->active = false;
            std::lock_guard guard(self->queue.m_mutex);
            self->EraseLocked();
        }
    };
    Measuring measuring{*this, lock, files};
    {
        TimedWait::DeliveryDeferral deferral;
        for (const auto& [file, owner] : files) {
            m_measuring.push_back(file);
        }
        measuring.Activate();
        lock.unlock();
    }
    for (const auto& [file, owner] : files) {
        if (const auto hook = g_measureFileEnteredForTests.load(std::memory_order_acquire)) hook(file);
        measured.push_back(UnreadFileBytes(file));
    }
    {
        TimedWait::DeliveryDeferral deferral;
        lock.lock();
        measuring.Release();
    }
    for (std::size_t i = 0; i < files.size(); ++i) {
        *static_cast<UnreadFile*>(files[i].second.get()) = measured[i];
    }
}

static bool SameWaker(const std::weak_ptr<GuestSockets::WakerState>& entry, const GuestSockets::WakerState* waker) {
    const auto state = entry.lock();
    return state && state.get() == waker;
}

static void RemovePoller(std::vector<std::weak_ptr<GuestSockets::WakerState>>& pollers, const GuestSockets::WakerState* waker) {
    const auto found = std::find_if(pollers.begin(), pollers.end(), [waker](const auto& entry) { return SameWaker(entry, waker); });
    if (found != pollers.end()) pollers.erase(found);
}

void KernelEqueuePrivate::WakePollers() {
    for (auto it = m_pollers.begin(); it != m_pollers.end();) {
        if (!GuestSockets::Wake(*it)) {
            it = m_pollers.erase(it);
        } else {
            ++it;
        }
    }
}

void KernelEqueuePrivate::GatherInterests(WaitSet& wait, GuestSockets::WakerState* waker, bool nested) {
    for (const auto& e : m_events) {
        if (!e.enabled) {
            continue;
        }
        if (nested && !e.triggered && e.deadlineNs != 0) {
            wait.nearestTimerNs = std::min(wait.nearestTimerNs, e.deadlineNs);
        }
        if (e.filter.pollFunc == nullptr) {
            continue;
        }
        if (e.filter.watched) {
            GatherWatched(wait, e.filter.watched, waker);
        } else if (e.filter.repoll) {
            wait.repoll = true;
        } else if (e.filter.waitDescriptor >= 0) {
            wait.interests.push_back({e.filter.waitDescriptor, false});
            wait.held.push_back(e.filter.owner);
        } else {
            wait.interests.push_back({static_cast<int>(e.event.ident), e.event.filter == EVFILT_WRITE});
        }
    }
}

void KernelEqueuePrivate::GatherWatched(WaitSet& wait, const std::shared_ptr<KernelEqueuePrivate>& queue, GuestSockets::WakerState* waker) {
    TimedWait::DeliveryDeferral deferral;
    std::lock_guard lock(queue->m_mutex);
    if (queue->m_closed) {
        return;
    }
    queue->m_pollers.push_back(waker->weak_from_this());
    wait.queues.push_back(queue);
    queue->GatherInterests(wait, waker, true);
}

void KernelEqueuePrivate::ReleaseWatched(WaitSet& wait, GuestSockets::WakerState* waker) {
    TimedWait::DeliveryDeferral deferral;
    for (const auto& queue : wait.queues) {
        std::lock_guard lock(queue->m_mutex);
        RemovePoller(queue->m_pollers, waker);
    }
    wait.queues.clear();
}

void KernelEqueuePrivate::WaitForDescriptors(std::unique_lock<std::mutex>& lock, std::uint64_t deadlineNanos) {
    GuestSockets::WakerState* const waker = GuestSockets::CurrentWaker();
    WaitSet wait;
    struct PollWaiter {
        KernelEqueuePrivate& queue;
        std::unique_lock<std::mutex>& lock;
        WaitSet& wait;
        GuestSockets::WakerState* waker;
        bool active = false;
        bool pollerAdded = false;
        TimedWait::ThreadExitCleanup exitCleanup;

        PollWaiter(KernelEqueuePrivate& queue, std::unique_lock<std::mutex>& lock, WaitSet& wait, GuestSockets::WakerState* waker)
            : queue(queue), lock(lock), wait(wait), waker(waker) {}

        ~PollWaiter() {
            if (!active && !pollerAdded && wait.queues.empty()) {
                return;
            }
            Release();
        }

        PollWaiter(const PollWaiter&) = delete;
        PollWaiter& operator=(const PollWaiter&) = delete;

        void Activate() {
            active = true;
            exitCleanup.Register(&RemoveOnThreadExit, this);
        }

        void Release() {
            TimedWait::DeliveryDeferral deferral;
            if (active) {
                exitCleanup.Unregister();
                active = false;
            }
            if (lock.owns_lock()) {
                if (pollerAdded) {
                    RemovePoller(queue.m_pollers, waker);
                    pollerAdded = false;
                }
                ReleaseWatched(wait, waker);
            } else {
                ReleaseWatched(wait, waker);
                lock.lock();
                if (pollerAdded) {
                    RemovePoller(queue.m_pollers, waker);
                    pollerAdded = false;
                }
            }
            wait.held.clear();
        }

        static void RemoveOnThreadExit(void* raw) {
            auto* self = static_cast<PollWaiter*>(raw);
            if (!self->active) return;
            self->active = false;
            ReleaseWatched(self->wait, self->waker);
            if (self->pollerAdded) {
                std::lock_guard guard(self->queue.m_mutex);
                RemovePoller(self->queue.m_pollers, self->waker);
                self->pollerAdded = false;
            }
            self->wait.held.clear();
        }
    };
    PollWaiter waiter{*this, lock, wait, waker};
    {
        TimedWait::DeliveryDeferral deferral;
        GatherInterests(wait, waker, false);
        if (wait.repoll) {
            const std::uint64_t soon = TimedWait::NowNanos() + FileRepollNs;
            if (deadlineNanos == 0 || deadlineNanos > soon) {
                deadlineNanos = soon;
            }
        }
        m_pollers.push_back(waker->weak_from_this());
        waiter.pollerAdded = true;
        waiter.Activate();
        if (!wait.queues.empty()) {
            PollEvents();
            if (std::any_of(m_events.begin(), m_events.end(), [](const KernelEqueueEvent& event) { return event.enabled && event.triggered; })) {
                waiter.Release();
                return;
            }
            if (wait.nearestTimerNs != std::numeric_limits<uint64_t>::max()) {
                const uint64_t nowMonotonic = MonotonicNs();
                const uint64_t remainingNs = wait.nearestTimerNs > nowMonotonic ? wait.nearestTimerNs - nowMonotonic : 0;
                const uint64_t timerDeadline = TimedWait::NowNanos() + std::clamp<uint64_t>(remainingNs, 1000, static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()) * 1000ULL);
                deadlineNanos = deadlineNanos == 0 ? timerDeadline : std::min(deadlineNanos, timerDeadline);
            }
        }
        lock.unlock();
    }
    TimedWait::DeliverDeferred();
    bool waited = false;
    try {
        waited = GuestSockets::WaitAny(wait.interests, deadlineNanos);
    } catch (...) {
        waiter.Release();
        throw;
    }
    waiter.Release();
    if (!waited) {
        m_cond.WaitUntil(lock, deadlineNanos);
    }
}

static void DispatchEvent(KernelEqueueEvent& event) {
    event.enabled = false;
    if (event.event.filter == EVFILT_USER && event.filter.resetFunc != nullptr) {
        event.filter.resetFunc(&event);
        return;
    }
    event.triggered = false;
    event.event.fflags = 0;
    event.event.data = 0;
}

int KernelEqueuePrivate::CollectTriggered(KernelEvent* ev, int num) {
    if (m_reportOncePerWait) {
        return CollectOncePerWait(ev, num);
    }
    int ret = 0;
    std::list<KernelEqueueEvent> requeued;
    for (auto it = m_events.begin(); it != m_events.end() && ret < num;) {
        auto& e = *it;
        if ((!e.triggered || !e.enabled) && !ReportsOnceQueued(e)) {
            ++it;
            continue;
        }
        bool erase = false;
        while (e.triggered && ret < num) {
            ev[ret++] = e.event;
            if ((e.event.flags & EV_ONESHOT) != 0) {
                if (e.filter.deleteEventFunc != nullptr) {
                    auto owner = e.filter.owner;
                    e.filter.deleteEventFunc(m_handle, &e);
                }
                erase = true;
                break;
            }
            if ((e.event.flags & EV_DISPATCH) != 0) {
                DispatchEvent(e);
                break;
            }
            if (e.filter.resetFunc != nullptr) {
                e.filter.resetFunc(&e);
            } else if ((e.event.flags & EV_CLEAR) != 0) {
                e.triggered = false;
                e.event.fflags = 0;
                e.event.data = 0;
            }
            if (e.pendingEvents.empty()) {
                break;
            }
            e.event = e.pendingEvents.front();
            e.pendingEvents.pop_front();
            e.triggered = true;
            NoteActivated(e);
        }
        KeepQueuedAfterReport(e);
        const auto next = std::next(it);
        if (erase) {
            m_events.erase(it);
        } else {
            requeued.splice(requeued.end(), m_events, it);
        }
        it = next;
    }
    m_events.splice(m_events.end(), requeued);
    return ret;
}

int KernelEqueuePrivate::CollectOncePerWait(KernelEvent* ev, int num) {
    int ret = 0;
    std::list<KernelEqueueEvent> requeued;
    for (auto it = m_events.begin(); it != m_events.end() && ret < num;) {
        auto& e = *it;
        if ((!e.triggered || !e.enabled) && !ReportsOnceQueued(e)) {
            ++it;
            continue;
        }
        ev[ret++] = e.event;
        if ((e.event.flags & EV_ONESHOT) != 0) {
            if (e.filter.deleteEventFunc != nullptr) {
                auto owner = e.filter.owner;
                e.filter.deleteEventFunc(m_handle, &e);
            }
            it = m_events.erase(it);
            continue;
        }
        if ((e.event.flags & EV_DISPATCH) != 0) {
            DispatchEvent(e);
        } else if (e.filter.resetFunc != nullptr) {
            e.filter.resetFunc(&e);
        } else if ((e.event.flags & EV_CLEAR) != 0) {
            e.triggered = false;
            e.event.fflags = 0;
            e.event.data = 0;
        }
        KeepQueuedAfterReport(e);
        const auto next = std::next(it);
        requeued.splice(requeued.end(), m_events, it);
        it = next;
    }
    m_events.splice(m_events.end(), requeued);
    return ret;
}

int KernelEqueuePrivate::GetTriggeredEvents(KernelEvent* ev, int num) {
#ifndef _WIN32
    struct DeliverAfterUnlock {
        ~DeliverAfterUnlock() { TimedWait::DeliverDeferred(); }
    } deliverAfterUnlock;
#endif
    std::unique_lock lock(m_mutex);
    if (m_closed) {
        return SCE_KERNEL_ERROR_EBADF;
    }
    MeasureFiles(lock);
    if (m_closed) {
        return SCE_KERNEL_ERROR_EBADF;
    }
    TriggerExpiredTimers(MonotonicNs());
    PollEvents();
    return CollectTriggered(ev, num);
}

bool KernelEqueuePrivate::HasTriggeredEvents() {
    return CountTriggeredEvents() != 0;
}

std::size_t KernelEqueuePrivate::CountTriggeredEvents() {
    return SnapshotTriggered().count;
}

KernelEqueuePrivate::TriggeredSnapshot KernelEqueuePrivate::SnapshotTriggered() {
    std::unique_lock lock(m_mutex);
    if (m_closed) {
        return {0, m_activations};
    }
    MeasureFiles(lock);
    if (m_closed) {
        return {0, m_activations};
    }
    TriggerExpiredTimers(MonotonicNs());
    PollEvents();
    const auto count = static_cast<std::size_t>(std::count_if(m_events.begin(), m_events.end(), [watched = m_watched.load()](const KernelEqueueEvent& event) {
        if (watched || event.event.filter == EVFILT_USER) return event.queued;
        return event.enabled && event.triggered;
    }));
    return {count, m_activations};
}

std::vector<std::shared_ptr<KernelEqueuePrivate>> KernelEqueuePrivate::WatchedQueues() {
    std::unique_lock lock(m_mutex);
    std::vector<std::shared_ptr<KernelEqueuePrivate>> queues;
    for (const auto& event : m_events) {
        if (event.filter.watched) {
            queues.push_back(event.filter.watched);
        }
    }
    return queues;
}

int KernelEqueuePrivate::WaitForEvents(KernelEvent* ev, int num, uint32_t micros) {
    return WaitForEventsUntil(ev, num, micros == 0 ? 0 : TimedWait::DeadlineNanos(micros));
}

int KernelEqueuePrivate::WaitForEventsUntil(KernelEvent* ev, int num, std::uint64_t deadline) {
#ifndef _WIN32
    struct DeliverAfterUnlock {
        ~DeliverAfterUnlock() { TimedWait::DeliverDeferred(); }
    } deliverAfterUnlock;
#endif
    std::unique_lock lock(m_mutex);
    if (m_closed) {
        return SCE_KERNEL_ERROR_EBADF;
    }
    for (;;) {
        MeasureFiles(lock);
        if (m_closed) {
            return SCE_KERNEL_ERROR_EBADF;
        }
        TriggerExpiredTimers(MonotonicNs());
        const bool polling = PollEvents();
        const int ret = CollectTriggered(ev, num);
        if (ret != 0) {
            return ret;
        }
        if (m_closed) {
            return SCE_KERNEL_ERROR_EBADF;
        }
        if (deadline == 0) {
            uint32_t timerWait = 0;
            const bool hasTimer = NextTimerWaitMicros(MonotonicNs(), &timerWait);
            const std::uint64_t wake = hasTimer ? TimedWait::NowNanos() + static_cast<std::uint64_t>(timerWait) * 1000ULL : 0;
            if (polling) {
                WaitForDescriptors(lock, wake);
            } else if (hasTimer) {
                m_cond.WaitUntil(lock, wake);
            } else {
                m_cond.Wait(lock);
            }
        } else {
            uint32_t timerWait = 0;
            const bool hasTimer = NextTimerWaitMicros(MonotonicNs(), &timerWait);
            const std::uint64_t now = TimedWait::NowNanos();
            if (now >= deadline) {
                return 0;
            }
            const std::uint64_t timerDeadline = now + static_cast<std::uint64_t>(timerWait) * 1000ULL;
            const std::uint64_t wake = hasTimer ? std::min(deadline, timerDeadline) : deadline;
            if (polling) {
                WaitForDescriptors(lock, wake);
            } else {
                m_cond.WaitUntil(lock, wake);
            }
        }
    }
}

void KernelEqueuePrivate::NoteDroppedPendingEvents(std::size_t dropped, const KernelEqueueEvent& ev) {
    if (dropped == 0) {
        return;
    }
    const auto before = m_droppedPendingEvents;
    m_droppedPendingEvents += dropped;
    static const bool trace = std::getenv("APS5_TRACE_EQUEUE") != nullptr;
    if (!trace) {
        return;
    }
    if (before != 0 && std::bit_width(m_droppedPendingEvents) == std::bit_width(before)) {
        return;
    }
    std::fprintf(stderr,
        "[equeue] %s: dropped %zu oldest pending event(s) for ident=0x%llx filter=%d past cap=%zu (total dropped %llu)\n",
        m_name.c_str(), dropped, static_cast<unsigned long long>(ev.event.ident), static_cast<int>(ev.event.filter),
        kMaxPendingEvents, static_cast<unsigned long long>(m_droppedPendingEvents));
}

int KernelEqueuePrivate::AddEvent(const KernelEqueueEvent& event, bool onlyNew) {
    std::unique_lock lock(m_mutex);
    if (m_closed) {
        return SCE_KERNEL_ERROR_EBADF;
    }
    auto it = std::find_if(m_events.begin(), m_events.end(),
        [ident = event.event.ident, filter = event.event.filter](const auto& e) {
            return e.event.ident == ident && e.event.filter == filter;
        }
    );
    if (it != m_events.end()) {
        if (onlyNew) {
            return SCE_KERNEL_ERROR_EEXIST;
        }
        if (event.event.filter == EVFILT_TIMER) {
            TriggerExpiredTimers(MonotonicNs());
        }
        it->deadlineNs = event.deadlineNs;
        it->intervalNs = event.intervalNs;
        it->lowWater = event.lowWater;
        it->lowWaterAlwaysMet = event.lowWaterAlwaysMet;
        it->event.udata = event.event.udata;
        for (auto& pending : it->pendingEvents) {
            pending.udata = event.event.udata;
        }
        if (it->pendingEvents.size() > kMaxPendingEvents) {
            NoteDroppedPendingEvents(it->pendingEvents.size() - kMaxPendingEvents, *it);
            it->pendingEvents.erase(it->pendingEvents.begin(), it->pendingEvents.begin() + static_cast<std::deque<KernelEvent>::difference_type>(it->pendingEvents.size() - kMaxPendingEvents));
        }
    } else if (event.pendingEvents.size() > kMaxPendingEvents) {
        NoteDroppedPendingEvents(event.pendingEvents.size() - kMaxPendingEvents, event);
        KernelEqueueEvent truncated;
        truncated.triggered = event.triggered;
        truncated.enabled = event.enabled;
        truncated.deadlineNs = event.deadlineNs;
        truncated.intervalNs = event.intervalNs;
        truncated.lowWater = event.lowWater;
        truncated.lowWaterAlwaysMet = event.lowWaterAlwaysMet;
        truncated.event = event.event;
        truncated.filter = event.filter;
        truncated.pendingEvents.assign(event.pendingEvents.end() - static_cast<std::deque<KernelEvent>::difference_type>(kMaxPendingEvents), event.pendingEvents.end());
        m_events.push_back(std::move(truncated));
        if (event.triggered) NoteActivated(m_events.back());
    } else {
        m_events.push_back(event);
        if (event.triggered) NoteActivated(m_events.back());
    }
    m_cond.NotifyAll();
    WakePollers();
    return EQUEUE_OK;
}

int KernelEqueuePrivate::TriggerEvent(uintptr_t ident, int16_t filter, void* triggerData) {
    std::unique_lock lock(m_mutex);
    if (m_closed) {
        return SCE_KERNEL_ERROR_EBADF;
    }
    auto it = std::find_if(m_events.begin(), m_events.end(),
        [ident, filter](const auto& e) {
            return e.event.ident == ident && e.event.filter == filter;
        }
    );
    if (it == m_events.end()) {
        return SCE_KERNEL_ERROR_ENOENT;
    }
    const bool was = it->triggered;
    if (it->filter.triggerFunc != nullptr) {
        it->filter.triggerFunc(&*it, triggerData);
    } else {
        it->triggered = true;
    }
    if (it->pendingEvents.size() > KernelEqueuePrivate::kMaxPendingEvents) {
        NoteDroppedPendingEvents(it->pendingEvents.size() - KernelEqueuePrivate::kMaxPendingEvents, *it);
        it->pendingEvents.erase(it->pendingEvents.begin(), it->pendingEvents.begin() + static_cast<std::deque<KernelEvent>::difference_type>(it->pendingEvents.size() - KernelEqueuePrivate::kMaxPendingEvents));
    }
    if (!was && it->triggered && it->enabled) {
        if (filter == EVFILT_USER && !it->queued) m_events.splice(m_events.end(), m_events, it);
        NoteActivated(*it);
    }
    m_cond.NotifyAll();
    WakePollers();
    return EQUEUE_OK;
}

bool KernelEqueuePrivate::HasEvent(uintptr_t ident, int16_t filter) {
    std::unique_lock lock(m_mutex);
    return std::any_of(m_events.begin(), m_events.end(), [ident, filter](const auto& e) {
        return e.event.ident == ident && e.event.filter == filter;
    });
}

int KernelEqueuePrivate::EditEvent(uintptr_t ident, int16_t filter, const std::function<void(KernelEqueueEvent&)>& edit) {
    std::unique_lock lock(m_mutex);
    if (m_closed) {
        return SCE_KERNEL_ERROR_EBADF;
    }
    if (filter == EVFILT_TIMER) {
        TriggerExpiredTimers(MonotonicNs());
    }
    auto it = std::find_if(m_events.begin(), m_events.end(),
        [ident, filter](const auto& e) {
            return e.event.ident == ident && e.event.filter == filter;
        }
    );
    if (it == m_events.end()) {
        return SCE_KERNEL_ERROR_ENOENT;
    }
    struct Activation {
        KernelEqueuePrivate& queue;
        std::list<KernelEqueueEvent>::iterator event;
        bool wasEnabled;
        bool wasTriggered;
        ~Activation() {
            if (!event->enabled) return;
            const bool reactivate = !wasEnabled && std::exchange(event->userActiveWhileDisabled, false);
            if (reactivate || (event->triggered && !(wasEnabled && wasTriggered))) {
                if (event->event.filter == EVFILT_USER && !event->queued) {
                    queue.m_events.splice(queue.m_events.end(), queue.m_events, event);
                }
                queue.NoteActivated(*event);
            }
        }
    } activation{*this, it, it->enabled, it->triggered};
    edit(*it);
    m_cond.NotifyAll();
    WakePollers();
    return EQUEUE_OK;
}

int KernelEqueuePrivate::DeleteEvent(uintptr_t ident, int16_t filter, const std::function<bool(const KernelEqueueEvent&)>& matches) {
    std::unique_lock lock(m_mutex);
    if (m_closed) {
        return SCE_KERNEL_ERROR_EBADF;
    }
    auto it = std::find_if(m_events.begin(), m_events.end(),
        [ident, filter](const auto& e) {
            return e.event.ident == ident && e.event.filter == filter;
        }
    );
    if (it == m_events.end() || (matches && !matches(*it))) {
        return SCE_KERNEL_ERROR_ENOENT;
    }
    if (it->filter.deleteEventFunc != nullptr) {
        auto owner = it->filter.owner;
        it->filter.deleteEventFunc(m_handle, &*it);
    }
    m_events.erase(it);
    WakePollers();
    return EQUEUE_OK;
}

void KernelEqueuePrivate::RemoveDescriptorEvents(uintptr_t ident) {
    struct WaitStateLock {
        std::mutex& mutex;
        int ident;
        bool waiting = false;
#ifndef _WIN32
        std::optional<TimedWait::DeliveryDeferral> deferral{};
#endif
        void lock() {
#ifndef _WIN32
            deferral.emplace();
#endif
            mutex.lock();
        }
        void unlock() {
            mutex.unlock();
#ifndef _WIN32
            deferral.reset();
            TimedWait::DeliverDeferred();
#endif
            if (waiting) {
                waiting = false;
                if (const auto hook = g_measureWaitEnteredForTests.load(std::memory_order_acquire)) hook(ident);
            }
        }
    };
    WaitStateLock waitState{m_mutex, static_cast<int>(ident)};
    std::unique_lock<WaitStateLock> lock(waitState);
    bool removed = false;
    for (auto it = m_events.begin(); it != m_events.end();) {
        if (it->event.ident != ident || (it->event.filter != EVFILT_READ && it->event.filter != EVFILT_WRITE && it->event.filter != EVFILT_VNODE)) {
            ++it;
            continue;
        }
        if (it->filter.deleteEventFunc != nullptr) {
            auto owner = it->filter.owner;
            it->filter.deleteEventFunc(m_handle, &*it);
        }
        it = m_events.erase(it);
        removed = true;
    }
    if (removed) {
        WakePollers();
    }
    if (std::find(m_measuring.begin(), m_measuring.end(), static_cast<int>(ident)) == m_measuring.end()) {
        return;
    }
    waitState.waiting = true;
    m_measured.Wait(lock, [&] { return std::find(m_measuring.begin(), m_measuring.end(), static_cast<int>(ident)) == m_measuring.end(); });
}

void KernelEqueuePrivate::WakeReadWaiters(uintptr_t ident) {
    std::unique_lock lock(m_mutex);
    if (std::any_of(m_events.begin(), m_events.end(), [ident](const KernelEqueueEvent& event) { return event.event.ident == ident && event.event.filter == EVFILT_READ; })) {
        WakePollers();
    }
}

KernelEqueueRef EqueuePin_nid_postfix(KernelEqueue eq) {
    const auto descriptor = static_cast<std::uint32_t>(eq);
    if (descriptor == 0 || descriptor > static_cast<std::uint32_t>(std::numeric_limits<int>::max())) {
        return {};
    }
    auto owner = FindKqueueDescriptor(static_cast<int>(descriptor));
    if (owner && owner->Handle() != eq) {
        owner = nullptr;
    }
    return owner;
}

int APS5_VABI EqueueAddEvent_nid_postfix(KernelEqueue eq, const KernelEqueueEvent& event) {
    auto owner = EqueuePin_nid_postfix(eq);
    if (!owner) {
        return SCE_KERNEL_ERROR_EBADF;
    }
    return owner->AddEvent(event);
}

int APS5_VABI EqueueTriggerEvent_nid_postfix(KernelEqueue eq, uintptr_t ident, int16_t filter, void* triggerData) {
    auto owner = EqueuePin_nid_postfix(eq);
    if (!owner) {
        return SCE_KERNEL_ERROR_EBADF;
    }
    return owner->TriggerEvent(ident, filter, triggerData);
}

int APS5_VABI EqueueDeleteEvent_nid_postfix(KernelEqueue eq, uintptr_t ident, int16_t filter) {
    auto owner = EqueuePin_nid_postfix(eq);
    if (!owner) {
        return SCE_KERNEL_ERROR_EBADF;
    }
    return owner->DeleteEvent(ident, filter);
}

int APS5_VABI sceKernelCreateEqueue(KernelEqueue* eq, const char* name) {
    if (eq == nullptr || name == nullptr) {
        return SCE_KERNEL_ERROR_EINVAL;
    }
    std::string nameCopy;
    if (const int error = CopyGuestString_nid_no_patch(name, 32, nameCopy)) {
        const int result = SceKernelError(error);
        if (result == SCE_KERNEL_ERROR_ENAMETOOLONG) *__error_nid_postfix() = error;
        return result;
    }
    std::unique_lock lock(g_equeueMutex);
    if (g_nextEqueueId > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max())) {
        throw std::runtime_error("equeue handle space exhausted");
    }
    const int descriptor = ReserveKqueueDescriptor();
    if (descriptor < 0) {
        if (errno == EMFILE) return SCE_KERNEL_ERROR_EMFILE;
        if (errno == ENFILE) return SCE_KERNEL_ERROR_ENFILE;
        throw std::runtime_error("sceKernelCreateEqueue: reserving a descriptor failed, errno=" + std::to_string(errno));
    }
    const auto handle = static_cast<KernelEqueue>((static_cast<std::uint64_t>(g_nextEqueueId++) << 32) | static_cast<std::uint32_t>(descriptor));
    auto owner = std::make_shared<KernelEqueuePrivate>(handle);
    owner->SetName(std::move(nameCopy));
    RegisterKqueueDescriptor(descriptor, std::move(owner));
    lock.unlock();
    if (!GuestCopyOut_nid_no_patch(eq, &handle, sizeof(handle))) {
        sceKernelDeleteEqueue(handle);
        return SCE_KERNEL_ERROR_EFAULT;
    }
    return EQUEUE_OK;
}

int APS5_VABI sceKernelDeleteEqueue(KernelEqueue eq) {
    const auto owner = EqueuePin_nid_postfix(eq);
    if (!owner || owner->Handle() != eq) {
        return SCE_KERNEL_ERROR_EBADF;
    }
    return sceKernelClose(static_cast<int>(static_cast<std::uint32_t>(eq)));
}

int APS5_VABI sceKernelWaitEqueue(KernelEqueue eq, KernelEvent* ev, int num, int* out, const KernelUseconds* timo) {
    const auto fail = [out](int error) {
        if (out != nullptr) {
            const int zero = 0;
            const int savedErrno = errno;
            GuestCopyOut_nid_no_patch(out, &zero, sizeof(zero));
            errno = savedErrno;
        }
        if (error != SCE_KERNEL_ERROR_EINVAL) *__error_nid_postfix() = error & 0xffff;
        return error;
    };
    if (num < 1) {
        return fail(SCE_KERNEL_ERROR_EINVAL);
    }
    auto owner = EqueuePin_nid_postfix(eq);
    if (!owner) {
        return fail(SCE_KERNEL_ERROR_EBADF);
    }
    if (ev == nullptr) {
        return fail(SCE_KERNEL_ERROR_EFAULT);
    }
    const auto writable = [](void* pointer, std::size_t bytes) {
        const int savedErrno = errno;
        bool result = false;
        try {
            result = GuestWritable_nid_no_patch(pointer, bytes);
        } catch (...) {
            result = false;
        }
        errno = savedErrno;
        return result;
    };
    if (!writable(ev, sizeof(*ev))) {
        return fail(SCE_KERNEL_ERROR_EFAULT);
    }
    if (out != nullptr && !writable(out, sizeof(*out))) {
        return SCE_KERNEL_ERROR_EFAULT;
    }
    KernelUseconds localTimo{};
    if (timo != nullptr) {
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(&localTimo, timo, sizeof(localTimo));
        errno = savedErrno;
        if (!copied) {
            return fail(SCE_KERNEL_ERROR_EFAULT);
        }
    }
    const auto waitStart = std::chrono::steady_clock::now();
    int result = 0;
    constexpr int STACK_EVENTS = 64;
    constexpr int MAX_WAIT_EVENTS = 1024;
    KernelEvent stackEvents[STACK_EVENTS];
    std::unique_ptr<KernelEvent[]> heapEvents;
    const int capacity = std::min(num, MAX_WAIT_EVENTS);
    static const bool trace = std::getenv("APS5_TRACE_EQUEUE") != nullptr;
    static std::atomic<std::uint64_t> cappedWaits{0};
    if (const auto cappedWait = trace && capacity != num ? ++cappedWaits : 0; std::has_single_bit(cappedWait))
        std::fprintf(stderr, "[equeue] %s: wait for %d events capped at %d; events past the cap stay pending for the next wait (capped wait %llu)\n", owner->GetName().c_str(), num, MAX_WAIT_EVENTS, static_cast<unsigned long long>(cappedWait));
    KernelEvent* target = stackEvents;
    if (capacity > STACK_EVENTS) {
        heapEvents = std::make_unique<KernelEvent[]>(static_cast<std::size_t>(capacity));
        target = heapEvents.get();
    }
    if (timo == nullptr) {
        result = owner->WaitForEvents(target, capacity, 0);
    } else if (localTimo == 0) {
        result = owner->GetTriggeredEvents(target, capacity);
    } else {
        result = owner->WaitForEvents(target, capacity, localTimo);
    }
    if (timo == nullptr || localTimo != 0) {
        KernelTraceWait_nid_postfix("equeue", __builtin_return_address(0), static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - waitStart).count()), result == 0);
    }
    if (result == SCE_KERNEL_ERROR_EBADF) {
        return fail(SCE_KERNEL_ERROR_EBADF);
    }
    if (result > 0) {
        const int savedErrno = errno;
        const bool copied = GuestCopyOut_nid_no_patch(ev, target, static_cast<std::size_t>(result) * sizeof(KernelEvent));
        errno = savedErrno;
        if (!copied) {
            return fail(SCE_KERNEL_ERROR_EFAULT);
        }
    }
    if (out == nullptr) GuestFault_nid_no_patch(__func__);
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(out, &result, sizeof(result));
    errno = savedErrno;
    if (!copied) {
        return SCE_KERNEL_ERROR_EFAULT;
    }
    if (result == 0) {
        return SCE_KERNEL_ERROR_ETIMEDOUT;
    }
    return EQUEUE_OK;
}

int APS5_VABI sceKernelAddUserEvent(KernelEqueue eq, int id) {
    KernelEqueueEvent event{};
    event.event.ident = static_cast<uintptr_t>(id);
    event.event.filter = EVFILT_USER;
    event.event.flags = EV_ADD;
    event.filter.triggerFunc = [](KernelEqueueEvent* e, void* data) {
        e->triggered = true;
        e->event.data = reinterpret_cast<intptr_t>(data);
        e->event.udata = data;
    };
    event.filter.resetFunc = [](KernelEqueueEvent* e) {
        if ((e->event.flags & EV_CLEAR) != 0) {
            e->triggered = false;
            e->event.fflags = 0;
            e->event.data = 0;
        }
    };
    return EqueueAddEvent_nid_postfix(eq, event);
}

int APS5_VABI sceKernelAddUserEventEdge(KernelEqueue eq, int id) {
    KernelEqueueEvent event{};
    event.event.ident = static_cast<uintptr_t>(id);
    event.event.filter = EVFILT_USER;
    event.event.flags = EV_ADD | EV_CLEAR;
    event.filter.triggerFunc = [](KernelEqueueEvent* e, void* data) {
        e->triggered = true;
        e->event.data = reinterpret_cast<intptr_t>(data);
        e->event.udata = data;
    };
    event.filter.resetFunc = [](KernelEqueueEvent* e) {
        if ((e->event.flags & EV_CLEAR) != 0) {
            e->triggered = false;
            e->event.fflags = 0;
            e->event.data = 0;
        }
    };
    return EqueueAddEvent_nid_postfix(eq, event);
}

int APS5_VABI sceKernelTriggerUserEvent(KernelEqueue eq, int id, void* udata) {
    return EqueueTriggerEvent_nid_postfix(eq, static_cast<uintptr_t>(id), EVFILT_USER, udata);
}

int APS5_VABI sceKernelDeleteUserEvent(KernelEqueue eq, int id) {
    return EqueueDeleteEvent_nid_postfix(eq, static_cast<uintptr_t>(id), EVFILT_USER);
}

int APS5_VABI sceKernelAddHRTimerEvent(KernelEqueue eq, int id, const KernelTimespec* ts, void* udata) {
    KernelTimespec delay{};
    if (!GuestCopyIn_nid_no_patch(&delay, ts, sizeof(delay))) {
        return SCE_KERNEL_ERROR_EFAULT;
    }
    if (delay.tv_sec < 0 || delay.tv_nsec < 0 || delay.tv_nsec >= 1000000000LL) {
        return SCE_KERNEL_ERROR_EINVAL;
    }
    const uint64_t delayNs =
        static_cast<uint64_t>(delay.tv_sec) * 1000000000ULL +
        static_cast<uint64_t>(delay.tv_nsec);
    const uint64_t nowNs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()
        ).count()
    );
    KernelEqueueEvent event{};
    event.deadlineNs = (delayNs <= std::numeric_limits<uint64_t>::max() - nowNs)
        ? nowNs + delayNs : std::numeric_limits<uint64_t>::max();
    event.event.ident = static_cast<uintptr_t>(id);
    event.event.filter = EVFILT_HRTIMER;
    event.event.flags = EV_ADD | EV_ONESHOT;
    event.event.udata = udata;
    return EqueueAddEvent_nid_postfix(eq, event);
}

int APS5_VABI sceKernelDeleteHRTimerEvent(KernelEqueue eq, int id) {
    return EqueueDeleteEvent_nid_postfix(eq, static_cast<uintptr_t>(id), EVFILT_HRTIMER);
}

int APS5_VABI sceKernelAddTimerEvent(KernelEqueue eq, int id, KernelUseconds usec, void* udata) {
    const uint64_t intervalNs = static_cast<uint64_t>(usec) * 1000ULL;
    KernelEqueueEvent event{};
    event.deadlineNs = KernelEqueuePrivate::MonotonicNs() + intervalNs;
    event.intervalNs = intervalNs;
    event.event.ident = static_cast<uintptr_t>(id);
    event.event.filter = EVFILT_TIMER;
    event.event.flags = EV_ADD | EV_CLEAR;
    event.event.udata = udata;
    return EqueueAddEvent_nid_postfix(eq, event);
}

int APS5_VABI sceKernelDeleteTimerEvent(KernelEqueue eq, int id) {
    return EqueueDeleteEvent_nid_postfix(eq, static_cast<uintptr_t>(id), EVFILT_TIMER);
}

int APS5_VABI sceKernelAddAmprEvent(KernelEqueue eq, int id, void* udata) {
    KernelEqueueEvent event{};
    event.event.ident = static_cast<uintptr_t>(id);
    event.event.filter = EVFILT_AMPR;
    event.event.flags = EV_ADD | EV_CLEAR;
    event.event.udata = udata;
    event.filter.triggerFunc = [](KernelEqueueEvent* e, void* data) {
        KernelEvent triggered = e->event;
        triggered.data = static_cast<intptr_t>(reinterpret_cast<uintptr_t>(data));
        if (e->triggered) {
            e->pendingEvents.push_back(triggered);
        } else {
            e->event = triggered;
            e->triggered = true;
        }
    };
    event.filter.resetFunc = [](KernelEqueueEvent* e) {
        if ((e->event.flags & EV_CLEAR) != 0) {
            e->triggered = false;
            e->event.fflags = 0;
            e->event.data = 0;
        }
    };
    return EqueueAddEvent_nid_postfix(eq, event);
}

int APS5_VABI sceKernelAddAmprSystemEvent(KernelEqueue eq, int id, void* udata) {
    return sceKernelAddAmprEvent(eq, id, udata);
}

int APS5_VABI sceKernelDeleteAmprEvent(KernelEqueue eq, int id) {
    return EqueueDeleteEvent_nid_postfix(eq, static_cast<uintptr_t>(id), EVFILT_AMPR);
}

int APS5_VABI sceKernelDeleteAmprSystemEvent(KernelEqueue eq, int id) {
    return sceKernelDeleteAmprEvent(eq, id);
}

static int AddDescriptorEvent(KernelEqueue eq, int fd, std::size_t size, void* udata, int16_t filter) {
    const bool isSocket = GuestSockets::IsSocket(fd);
    std::int64_t available = 0;
    bool eof = false;
    bool writable = false;
    const bool isPipe = !isSocket && !File::IsHostStream(fd) && (filter == EVFILT_READ ? GuestSockets::PipeReadState(fd, &available, &eof) : GuestSockets::PipeWriteState(fd, &available, &eof, &writable));
    const bool isFile = !isSocket && !isPipe && EqueueRegularFile(fd);
    if (!isSocket && !isPipe && !isFile && DescriptorIsOpen_nid_no_patch(fd)) {
        NotImplemented_nid_no_patch(filter == EVFILT_READ ? "sceKernelAddReadEvent: descriptor that is neither a socket, the read end of a pipe nor a regular file" : "sceKernelAddWriteEvent: descriptor that is neither a socket, the write end of a pipe nor a regular file");
    }
    if (size > 1 && isFile) {
        NotImplemented_nid_no_patch(filter == EVFILT_READ ? "sceKernelAddReadEvent: low watermark on a regular file" : "sceKernelAddWriteEvent: low watermark on a regular file");
    }
    if (!isSocket && !isPipe && !isFile) {
        return SCE_KERNEL_ERROR_EBADF;
    }
    if (isPipe && filter == EVFILT_WRITE && eof) {
        const auto owner = EqueuePin_nid_postfix(eq);
        if (!owner) {
            return SCE_KERNEL_ERROR_EBADF;
        }
        if (!owner->HasEvent(static_cast<uintptr_t>(fd), EVFILT_WRITE)) {
            return SCE_KERNEL_ERROR_EPIPE;
        }
    }
    if (isSocket && size > 1 && GuestSockets::Type(fd) != 1) {
        NotImplemented_nid_no_patch(filter == EVFILT_READ ? "sceKernelAddReadEvent: low watermark above 1 on a socket that is not a stream" : "sceKernelAddWriteEvent: low watermark above 1 on a socket that is not a stream");
    }
    if (isSocket && size > static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max())) {
        NotImplemented_nid_no_patch(filter == EVFILT_READ ? "sceKernelAddReadEvent: low watermark above INT64_MAX on a socket" : "sceKernelAddWriteEvent: low watermark above INT64_MAX on a socket");
    }
    if (isFile) {
        return EqueueAddEvent_nid_postfix(eq, EqueueFileEvent(fd, filter, EV_ADD, udata));
    }
    auto event = EqueueDescriptorEvent(fd, filter, EV_ADD, udata);
    if (isSocket) {
        event.lowWater = size > 1 ? static_cast<std::int64_t>(size) : 0;
    }
    return EqueueAddEvent_nid_postfix(eq, event);
}

int APS5_VABI sceKernelAddReadEvent(KernelEqueue eq, int fd, std::size_t size, void* udata) {
    if (File::IsRandomDevice(fd) || File::IsNullDevice(fd)) return EqueuePin_nid_postfix(eq) ? SCE_KERNEL_ERROR_ENODEV : SCE_KERNEL_ERROR_EBADF;
    if (IsKsemDescriptor_nid_no_patch(fd) || File::IsSharedMemoryDescriptor_nid_no_patch(fd)) return EqueuePin_nid_postfix(eq) ? SCE_KERNEL_ERROR_EINVAL : SCE_KERNEL_ERROR_EBADF;
    return AddDescriptorEvent(eq, fd, size, udata, EVFILT_READ);
}

int APS5_VABI sceKernelDeleteReadEvent(KernelEqueue eq, int fd) {
    return EqueueDeleteEvent_nid_postfix(eq, static_cast<uintptr_t>(fd), EVFILT_READ);
}

int APS5_VABI sceKernelAddWriteEvent(KernelEqueue eq, int fd, std::size_t size, void* udata) {
    if (File::IsRandomDevice(fd) || File::IsNullDevice(fd)) return EqueuePin_nid_postfix(eq) ? SCE_KERNEL_ERROR_ENODEV : SCE_KERNEL_ERROR_EBADF;
    if (IsKsemDescriptor_nid_no_patch(fd) || File::IsSharedMemoryDescriptor_nid_no_patch(fd)) return EqueuePin_nid_postfix(eq) ? SCE_KERNEL_ERROR_EINVAL : SCE_KERNEL_ERROR_EBADF;
    return AddDescriptorEvent(eq, fd, size, udata, EVFILT_WRITE);
}

int APS5_VABI sceKernelDeleteWriteEvent(KernelEqueue eq, int fd) {
    return EqueueDeleteEvent_nid_postfix(eq, static_cast<uintptr_t>(fd), EVFILT_WRITE);
}

}

KernelEqueueEvent EqueueDescriptorEvent(int descriptor, int16_t filter, uint16_t flags, void* udata) {
    KernelEqueueEvent event{};
    event.event.ident = static_cast<uintptr_t>(descriptor);
    event.event.filter = filter;
    event.event.flags = flags;
    event.event.udata = udata;
    event.filter.pollFunc = [](KernelEqueueEvent* e) {
        std::int64_t data = 0;
        bool eof = false;
        if (!GuestSockets::Ready(static_cast<int>(e->event.ident), e->event.filter == EVFILT_WRITE, &data, &eof)) {
            if (!e->lowWaterAlwaysMet || GuestSockets::Listening(static_cast<int>(e->event.ident)) || (e->event.filter == EVFILT_WRITE && !GuestSockets::Sendable(static_cast<int>(e->event.ident)))) {
                return false;
            }
            data = 0;
            eof = false;
        }
        if (!eof && data < e->lowWater && !GuestSockets::Listening(static_cast<int>(e->event.ident))) {
            return false;
        }
        e->event.data = static_cast<intptr_t>(data);
        e->event.flags = static_cast<uint16_t>(eof ? (e->event.flags | EV_EOF) : (e->event.flags & ~EV_EOF));
        return true;
    };
    event.filter.resetFunc = [](KernelEqueueEvent* e) {
        e->triggered = false;
    };
    return event;
}

struct CloseObserverRegistry {
    std::mutex mutex;
    std::vector<void (*)(int)> observers;
};

static CloseObserverRegistry& GetCloseObserverRegistry() {
    static auto* registry = new CloseObserverRegistry;
    return *registry;
}

extern "C" void RegisterDescriptorCloseObserver_nid_no_patch(void (*observer)(int descriptor)) {
    auto& registry = GetCloseObserverRegistry();
    std::lock_guard lock(registry.mutex);
    registry.observers.push_back(observer);
}

static void NotifyDescriptorCloseObservers(int descriptor) {
    auto& registry = GetCloseObserverRegistry();
    std::vector<void (*)(int)> observers;
    {
        std::lock_guard lock(registry.mutex);
        observers = registry.observers;
    }
    for (const auto observer : observers) observer(descriptor);
}

struct MessageQueueDescriptors {
    std::mutex mutex;
    std::set<int> descriptors;
};

static MessageQueueDescriptors& GetMessageQueueDescriptors() {
    static auto* descriptors = new MessageQueueDescriptors;
    return *descriptors;
}

extern "C" void RecordMessageQueueDescriptor_nid_no_patch(int descriptor) {
    auto& recorded = GetMessageQueueDescriptors();
    std::lock_guard lock(recorded.mutex);
    recorded.descriptors.insert(descriptor);
}

extern "C" bool IsMessageQueueDescriptor_nid_no_patch(int descriptor) {
    auto& recorded = GetMessageQueueDescriptors();
    std::lock_guard lock(recorded.mutex);
    return recorded.descriptors.contains(descriptor);
}

void DuplicateMessageQueueDescriptor(int from, int to) {
    if (IsMessageQueueDescriptor_nid_no_patch(from)) RecordMessageQueueDescriptor_nid_no_patch(to);
}

static void ForgetMessageQueueDescriptor(int descriptor) {
    auto& recorded = GetMessageQueueDescriptors();
    std::lock_guard lock(recorded.mutex);
    recorded.descriptors.erase(descriptor);
}

void EqueueDescriptorClosed(int descriptor) {
    KqueueDescriptorClosed(descriptor);
    ForgetMessageQueueDescriptor(descriptor);
    NotifyDescriptorCloseObservers(descriptor);
}

void EqueueDescriptorReadShut(int descriptor) {
    KqueueDescriptorReadShut(descriptor);
}
