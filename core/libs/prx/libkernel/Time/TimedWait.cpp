#include "prx/libkernel/Time/include/TimedWait.hpp"
#include "prx/libkernel/Pthread/include/WindowsThreadLocal.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <pthread.h>
#include <system_error>
#include <time.h>
#include <unistd.h>
#endif

namespace TimedWait {

namespace {

constexpr std::uint64_t SHORT_SLEEP_NANOS = 50000ULL;
constexpr std::uint64_t SHORT_SLEEP_SPIN_RUN_NANOS = 1000000ULL;
constexpr unsigned SHORT_SLEEP_PAUSES_PER_CLOCK_READ = 8;
constexpr std::uint64_t LEAD_NANOS = 20000ULL;

std::mutex& ChangeSleepersMutex() {
    static std::mutex mutex;
    return mutex;
}

std::atomic<bool>& ChangeAwaited() {
    static std::atomic<bool> awaited{false};
    return awaited;
}

#ifdef _WIN32
std::vector<HANDLE>& ChangeSleepers() {
    static std::vector<HANDLE> sleepers;
    return sleepers;
}
#else
Condition& ChangeCondition() {
    static Condition condition;
    return condition;
}
#endif

struct ThreadWaitState {
    std::atomic<int> own{0};
    std::atomic<int>* bound = &own;
    int timerDepth = 0;
};

struct DeferredDrain {
    bool (*run)(void*);
    void* argument;
};

std::mutex drainBoxesLock;
std::unordered_map<unsigned long, std::vector<DeferredDrain>> drainBoxes;
ThreadWaitState& WaitState() {
#ifdef _WIN32
    return WindowsThreadLocal<ThreadWaitState>::Get();
#else
    static thread_local ThreadWaitState state;
    return state;
#endif
}

#ifdef _WIN32

using NtTestAlertFunction = LONG(NTAPI*)();

void DrainApcs() {
    static const auto testAlert = reinterpret_cast<NtTestAlertFunction>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtTestAlert")));
    auto* state = WaitState().bound;
    state->fetch_add(1, std::memory_order_seq_cst);
    if (testAlert) testAlert();
    else SleepEx(0, TRUE);
    state->fetch_sub(1, std::memory_order_seq_cst);
    if (testAlert) testAlert();
    else SleepEx(0, TRUE);
    ReapDeliveryDrain();
}

std::uint64_t& LastWakeNanos() {
    thread_local std::uint64_t woke = 0;
    return woke;
}

DWORD AlertableWait(DWORD count, const HANDLE* handles, DWORD milliseconds) {
    WaitState().bound->fetch_add(1, std::memory_order_seq_cst);
    DWORD result;
    do {
        result = WaitForMultipleObjectsEx(count, handles, FALSE, milliseconds, TRUE);
    } while (result == WAIT_IO_COMPLETION);
    LastWakeNanos() = NowNanos();
    WaitState().bound->fetch_sub(1, std::memory_order_seq_cst);
    DrainApcs();
    return result;
}

void AlertableSleep(DWORD milliseconds) {
    WaitState().bound->fetch_add(1, std::memory_order_seq_cst);
    SleepEx(milliseconds, TRUE);
    WaitState().bound->fetch_sub(1, std::memory_order_seq_cst);
    DrainApcs();
}

HANDLE ThreadTimer(unsigned kind);

HANDLE CreateHighResolutionTimer() {
    return CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
}

constexpr std::uint64_t CALIBRATION_WAIT_NANOS = 1000000ULL;
constexpr std::size_t CALIBRATION_WAITS = 9;
constexpr std::uint64_t MAX_TIMER_LATE_NANOS = 1000000ULL;
constexpr std::uint64_t LATE_LEAD_SHARE = 8;
constexpr std::uint64_t LATE_AVERAGE_WEIGHT = 16;

std::uint64_t CalibratedTimerLateNanos() {
    const HANDLE timer = CreateHighResolutionTimer();
    if (!timer) return 0;
    std::array<std::uint64_t, CALIBRATION_WAITS> samples{};
    for (auto& sample : samples) {
        LARGE_INTEGER due{};
        due.QuadPart = -static_cast<LONGLONG>(CALIBRATION_WAIT_NANOS / 100ULL);
        const std::uint64_t start = NowNanos();
        if (!SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) || WaitForSingleObject(timer, 100) != WAIT_OBJECT_0) {
            CloseHandle(timer);
            return 0;
        }
        const std::uint64_t elapsed = NowNanos() - start;
        sample = elapsed > CALIBRATION_WAIT_NANOS ? elapsed - CALIBRATION_WAIT_NANOS : 0;
    }
    CloseHandle(timer);
    std::sort(samples.begin(), samples.end());
    return std::min(samples[CALIBRATION_WAITS / 2], MAX_TIMER_LATE_NANOS);
}

std::atomic<std::uint64_t>& TimerLateAverage() {
    static std::atomic<std::uint64_t> average{CalibratedTimerLateNanos()};
    return average;
}

void RecordTimerLate(std::uint64_t dueNanos) {
    const std::uint64_t woke = LastWakeNanos();
    const std::uint64_t sample = std::min(woke > dueNanos ? woke - dueNanos : 0, MAX_TIMER_LATE_NANOS);
    auto& average = TimerLateAverage();
    const std::uint64_t previous = average.load(std::memory_order_relaxed);
    average.store((previous * (LATE_AVERAGE_WEIGHT - 1) + sample) / LATE_AVERAGE_WEIGHT, std::memory_order_relaxed);
}

std::uint64_t LeadNanos(std::uint64_t remainingNanos) {
    return LEAD_NANOS + std::min(TimerLateAverage().load(std::memory_order_relaxed), remainingNanos / LATE_LEAD_SHARE);
}

class SleepTimer {
public:
    explicit SleepTimer(unsigned kind) : depth(WaitState().timerDepth), nested(depth != 0),
        handle(nested ? CreateHighResolutionTimer() : ThreadTimer(kind)) { ++depth; }
    ~SleepTimer() {
        --depth;
        if (nested && handle) CloseHandle(handle);
    }
    SleepTimer(const SleepTimer&) = delete;
    SleepTimer& operator=(const SleepTimer&) = delete;
    HANDLE Get() const { return handle; }

private:
    int& depth;
    bool nested;
    HANDLE handle;
};

LARGE_INTEGER RelativeTimerDue(std::uint64_t nanos) {
    LARGE_INTEGER due{};
    const std::uint64_t ticks100ns = nanos / 100ULL;
    constexpr std::uint64_t maxRelativeTicks = static_cast<std::uint64_t>(std::numeric_limits<LONGLONG>::max());
    due.QuadPart = -static_cast<LONGLONG>(ticks100ns > maxRelativeTicks ? maxRelativeTicks : ticks100ns);
    if (due.QuadPart == 0) due.QuadPart = -1;
    return due;
}

bool TimerWait(unsigned kind, std::uint64_t nanos) {
    SleepTimer lease(kind);
    const HANDLE timer = lease.Get();
    if (!timer) return false;
    LARGE_INTEGER due = RelativeTimerDue(nanos);
    if (!SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) return false;
    return AlertableWait(1, &timer, INFINITE) == WAIT_OBJECT_0;
}

DWORD WholeMilliseconds(std::uint64_t nanos) {
    const std::uint64_t millis = nanos / 1000000ULL;
    return millis == 0 ? 1u : static_cast<DWORD>(millis > 0xFFFFFFFEULL ? 0xFFFFFFFEULL : millis);
}

void SleepNanosCoarse(std::uint64_t nanos) {
    if (TimerWait(0, nanos)) return;
    const std::uint64_t millis = nanos / 1000000ULL + (nanos % 1000000ULL != 0 ? 1ULL : 0ULL);
    AlertableSleep(static_cast<DWORD>(millis > 0xFFFFFFFEULL ? 0xFFFFFFFEULL : millis));
}

#endif

}  // namespace

namespace {

thread_local ThreadExitCleanupNode* threadExitCleanupHead = nullptr;

}  // namespace

extern "C" void TimedWait_RegisterThreadExitCleanup_nid_no_patch(ThreadExitCleanupNode* node, void (*run)(void*), void* argument) {
    node->run = run;
    node->argument = argument;
    node->next = threadExitCleanupHead;
    threadExitCleanupHead = node;
}

extern "C" void TimedWait_UnregisterThreadExitCleanup_nid_no_patch(ThreadExitCleanupNode* node) {
    ThreadExitCleanupNode** link = &threadExitCleanupHead;
    while (*link) {
        if (*link == node) {
            *link = node->next;
            node->next = nullptr;
            return;
        }
        link = &(*link)->next;
    }
}

extern "C" void TimedWait_RunThreadExitCleanup_nid_no_patch() {
    ThreadExitCleanupNode* node = threadExitCleanupHead;
    threadExitCleanupHead = nullptr;
    while (node) {
        auto* const next = node->next;
        node->next = nullptr;
        node->run(node->argument);
        node = next;
    }
}

#ifdef _WIN32

struct Waiter {
    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE timer = CreateHighResolutionTimer();
    HANDLE sleepTimers[2]{};
    Waiter* previous = nullptr;
    Waiter* next = nullptr;
    Waiter* nested = nullptr;
    const void* key = nullptr;
    Condition* condition = nullptr;
    HANDLE wake = nullptr;
    std::uint64_t shortSleepRunStartNanos = 0;
    std::uint64_t shortSleepEndNanos = 0;
    bool queued = false;
    bool broadcast = false;
    bool busy = false;
    bool awaitsChange = false;

    bool AwaitChange() {
        const bool registers = !awaitsChange;
        if (registers) {
            std::lock_guard lock(ChangeSleepersMutex());
            ChangeSleepers().push_back(wake);
            awaitsChange = true;
        }
        ChangeAwaited().store(true, std::memory_order_seq_cst);
        return registers;
    }

    void LeaveChange() {
        if (!awaitsChange) return;
        std::lock_guard lock(ChangeSleepersMutex());
        auto& sleepers = ChangeSleepers();
        sleepers.erase(std::find(sleepers.begin(), sleepers.end(), wake));
        awaitsChange = false;
    }

    ~Waiter() {
        delete nested;
        LeaveChange();
        if (event) CloseHandle(event);
        if (wake) CloseHandle(wake);
        if (timer) CloseHandle(timer);
        for (const auto sleepTimer : sleepTimers) if (sleepTimer) CloseHandle(sleepTimer);
    }
};

std::atomic<void (*)()>& DrainPostHook() {
    static std::atomic<void (*)()> hook{nullptr};
    return hook;
}

extern "C" void TimedWait_SetDeliveryDrainPostHook_nid_no_patch(void (*hook)()) {
    DrainPostHook().store(hook, std::memory_order_release);
}

extern "C" void TimedWait_QueueForDeliveryDrain_nid_no_patch(unsigned long thread, const std::atomic<bool>* targetFinished, bool (*run)(void*), void* argument) {
    if (const auto hook = DrainPostHook().load(std::memory_order_acquire)) hook();
    bool queued = false;
    {
        const std::lock_guard lock(drainBoxesLock);
        if (targetFinished == nullptr || !targetFinished->load(std::memory_order_acquire)) {
            drainBoxes[thread].push_back({run, argument});
            queued = true;
        }
    }
    if (!queued) run(argument);
}

extern "C" bool TimedWait_ReapDeliveryDrain_nid_no_patch() {
    std::vector<DeferredDrain> deferred;
    {
        const std::lock_guard lock(drainBoxesLock);
        const auto box = drainBoxes.find(GetCurrentThreadId());
        if (box != drainBoxes.end()) {
            deferred = std::move(box->second);
            drainBoxes.erase(box);
        }
    }
    bool delivered = false;
    for (const auto& entry : deferred)
        if (entry.run(entry.argument)) delivered = true;
    return delivered;
}

extern "C" std::size_t TimedWait_DeliveryDrainPending_nid_no_patch() {
    const std::lock_guard lock(drainBoxesLock);
    std::size_t pending = 0;
    for (const auto& box : drainBoxes) pending += box.second.size();
    return pending;
}

namespace {

Waiter* ThisThreadWaiter() {
    return &WindowsThreadLocal<Waiter>::Get();
}

HANDLE ThreadTimer(unsigned kind) {
    auto& timer = ThisThreadWaiter()->sleepTimers[kind];
    if (!timer) timer = CreateHighResolutionTimer();
    return timer;
}

void SleepShort(std::uint64_t nanos) {
    Waiter* waiter = ThisThreadWaiter();
    std::uint64_t now = NowNanos();
    const std::uint64_t deadlineNanos = now + nanos;
    if (now - waiter->shortSleepEndNanos >= nanos) waiter->shortSleepRunStartNanos = now;
    if (now - waiter->shortSleepRunStartNanos >= SHORT_SLEEP_SPIN_RUN_NANOS) {
        if (!TimerWait(0, nanos)) AlertableSleep(1);
        now = NowNanos();
    }
    {
        DeliveryDeferral deferral;
        while (now < deadlineNanos) {
            for (unsigned pause = 0; pause < SHORT_SLEEP_PAUSES_PER_CLOCK_READ; ++pause) YieldProcessor();
            now = NowNanos();
        }
    }
    DrainApcs();
    waiter->shortSleepEndNanos = NowNanos();
}

Waiter* AcquireWaiter() {
    Waiter* waiter = ThisThreadWaiter();
    while (waiter->busy) {
        if (!waiter->nested) waiter->nested = new Waiter();
        waiter = waiter->nested;
    }
    waiter->busy = true;
    return waiter;
}

bool EventSet(HANDLE event, DWORD milliseconds) {
    return AlertableWait(1, &event, milliseconds) == WAIT_OBJECT_0;
}

bool WaitEventUntil(Waiter* waiter, std::uint64_t deadlineNanos) {
    const std::uint64_t start = NowNanos();
    const std::uint64_t lead = LeadNanos(deadlineNanos > start ? deadlineNanos - start : 0);
    for (;;) {
        const std::uint64_t now = NowNanos();
        if (now >= deadlineNanos) return EventSet(waiter->event, 0);
        const std::uint64_t remaining = deadlineNanos - now;
        if (remaining > lead) {
            const std::uint64_t bulk = remaining - lead;
            LARGE_INTEGER due = RelativeTimerDue(bulk);
            if (waiter->timer && SetWaitableTimer(waiter->timer, &due, 0, nullptr, nullptr, FALSE)) {
                HANDLE handles[2] = {waiter->event, waiter->timer};
                const DWORD result = AlertableWait(2, handles, INFINITE);
                if (result == WAIT_OBJECT_0) return true;
                if (result == WAIT_OBJECT_0 + 1) RecordTimerLate(deadlineNanos - lead);
                continue;
            }
            if (EventSet(waiter->event, WholeMilliseconds(bulk))) return true;
            continue;
        }
        if (EventSet(waiter->event, 0)) return true;
        YieldProcessor();
    }
}

}  // namespace

static_assert(sizeof(SRWLOCK) == sizeof(void*) && alignof(SRWLOCK) <= alignof(void*));

extern "C" void TimedWait_QueueLockLock_nid_no_patch(QueueLock* lock) {
    AcquireSRWLockExclusive(reinterpret_cast<PSRWLOCK>(&lock->state));
}

extern "C" void TimedWait_QueueLockUnlock_nid_no_patch(QueueLock* lock) {
    ReleaseSRWLockExclusive(reinterpret_cast<PSRWLOCK>(&lock->state));
}

extern "C" Waiter* TimedWait_ConditionEnqueue_nid_no_patch(Condition* condition) {
    Waiter* waiter = AcquireWaiter();
    std::lock_guard lock(condition->queueLock);
    waiter->condition = condition;
    waiter->broadcast = false;
    waiter->queued = true;
    waiter->next = nullptr;
    waiter->previous = condition->tail;
    if (condition->tail) condition->tail->next = waiter;
    else condition->head = waiter;
    condition->tail = waiter;
    return waiter;
}

extern "C" void TimedWait_ConditionUnlink_nid_no_patch(Condition* condition, Waiter* waiter) {
    if (waiter->previous) waiter->previous->next = waiter->next;
    else condition->head = waiter->next;
    if (waiter->next) waiter->next->previous = waiter->previous;
    else condition->tail = waiter->previous;
    waiter->previous = nullptr;
    waiter->next = nullptr;
    waiter->queued = false;
}

extern "C" void TimedWait_ConditionWaitSignal_nid_no_patch(Condition*, Waiter* waiter) {
    AlertableWait(1, &waiter->event, INFINITE);
    waiter->busy = false;
}

extern "C" bool TimedWait_ConditionWaitSignalUntil_nid_no_patch(Condition* condition, Waiter* waiter, std::uint64_t deadlineNanos) {
    bool signaled = WaitEventUntil(waiter, deadlineNanos);
    if (!signaled) {
        std::lock_guard lock(condition->queueLock);
        if (waiter->queued) {
            TimedWait_ConditionUnlink_nid_no_patch(condition, waiter);
        } else {
            WaitForSingleObject(waiter->event, 0);
            signaled = true;
        }
    }
    waiter->busy = false;
    return signaled;
}

extern "C" void TimedWait_ConditionNotifyOne_nid_no_patch(Condition* condition) {
    if (Coarse()) {
        if (condition->coarseWaiters.load(std::memory_order_seq_cst) != 0) condition->coarse->notify_one();
        return;
    }
    std::lock_guard lock(condition->queueLock);
    Waiter* waiter = condition->head;
    if (!waiter) return;
    TimedWait_ConditionUnlink_nid_no_patch(condition, waiter);
    SetEvent(waiter->event);
}

extern "C" void TimedWait_ConditionNotifyAll_nid_no_patch(Condition* condition) {
    if (Coarse()) {
        if (condition->coarseWaiters.load(std::memory_order_seq_cst) != 0) condition->coarse->notify_all();
        return;
    }
    std::lock_guard lock(condition->queueLock);
    while (Waiter* waiter = condition->head) {
        waiter->broadcast = true;
        TimedWait_ConditionUnlink_nid_no_patch(condition, waiter);
        SetEvent(waiter->event);
    }
}

extern "C" void TimedWait_ConditionAbandon_nid_no_patch(Condition* condition, Waiter* waiter) {
    bool passOn;
    {
        std::lock_guard lock(condition->queueLock);
        passOn = !waiter->queued && !waiter->broadcast;
        if (waiter->queued) TimedWait_ConditionUnlink_nid_no_patch(condition, waiter);
    }
    if (passOn) TimedWait_ConditionNotifyOne_nid_no_patch(condition);
}

extern "C" void TimedWait_DeliveryDeferralEnter_nid_no_patch() {
    WaitState().bound->fetch_add(1, std::memory_order_seq_cst);
}

extern "C" void TimedWait_DeliveryDeferralLeave_nid_no_patch() {
    WaitState().bound->fetch_sub(1, std::memory_order_seq_cst);
}

extern "C" void TimedWait_DeliverDeferred_nid_no_patch() {
    DrainApcs();
}

namespace {

struct alignas(64) ParkBucket {
    std::mutex lock;
    Waiter* head = nullptr;
    Waiter* tail = nullptr;
    std::atomic<int> parked{0};
};

ParkBucket parkBuckets[256];

ParkBucket& ParkBucketFor(const void* key) {
    return parkBuckets[(reinterpret_cast<std::uintptr_t>(key) * 0x9E3779B97F4A7C15ULL) >> 56];
}

void UnlinkParked(ParkBucket& bucket, Waiter* waiter) {
    if (waiter->previous) waiter->previous->next = waiter->next;
    else bucket.head = waiter->next;
    if (waiter->next) waiter->next->previous = waiter->previous;
    else bucket.tail = waiter->previous;
    waiter->previous = nullptr;
    waiter->next = nullptr;
    waiter->queued = false;
}

bool LeavePark(ParkBucket& bucket, Waiter* waiter) {
    bool signaled;
    {
        DeliveryDeferral deferral;
        std::lock_guard lock(bucket.lock);
        signaled = !waiter->queued;
        if (!signaled) UnlinkParked(bucket, waiter);
    }
    if (signaled) WaitForSingleObject(waiter->event, 0);
    return signaled;
}

void WakeParked(ParkBucket& bucket, const void* key) {
    for (Waiter* waiter = bucket.head; waiter; waiter = waiter->next) {
        if (waiter->key != key) continue;
        UnlinkParked(bucket, waiter);
        SetEvent(waiter->event);
        return;
    }
}

void AbandonPark(Waiter* waiter) {
    auto& bucket = ParkBucketFor(waiter->key);
    {
        std::lock_guard lock(bucket.lock);
        if (waiter->queued) UnlinkParked(bucket, waiter);
        else WakeParked(bucket, waiter->key);
    }
    bucket.parked.fetch_sub(1, std::memory_order_seq_cst);
}

void ReleaseParked(ParkBucket& bucket, Waiter* waiter) {
    bucket.parked.fetch_sub(1, std::memory_order_seq_cst);
    waiter->busy = false;
    DrainApcs();
}

}  // namespace

extern "C" void TimedWait_SpinPause_nid_no_patch() {
    YieldProcessor();
}

extern "C" Waiter* TimedWait_BeginPark_nid_no_patch(const void* key) {
    auto& bucket = ParkBucketFor(key);
    Waiter* waiter;
    {
        DeliveryDeferral deferral;
        waiter = AcquireWaiter();
        waiter->key = key;
        waiter->condition = nullptr;
        bucket.parked.fetch_add(1, std::memory_order_seq_cst);
        std::lock_guard lock(bucket.lock);
        waiter->queued = true;
        waiter->next = nullptr;
        waiter->previous = bucket.tail;
        if (bucket.tail) bucket.tail->next = waiter;
        else bucket.head = waiter;
        bucket.tail = waiter;
    }
    DrainApcs();
    return waiter;
}

extern "C" bool TimedWait_FinishPark_nid_no_patch(const void* key, Waiter* waiter, const std::uint64_t* deadlineNanos) {
    auto& bucket = ParkBucketFor(key);
    bool signaled = deadlineNanos ? WaitEventUntil(waiter, *deadlineNanos) : AlertableWait(1, &waiter->event, INFINITE) == WAIT_OBJECT_0;
    if (!signaled) signaled = LeavePark(bucket, waiter);
    ReleaseParked(bucket, waiter);
    if (!signaled && !deadlineNanos) throw std::runtime_error("TimedWait: an untimed parked wait ended without a wake");
    return signaled;
}

extern "C" void TimedWait_CancelPark_nid_no_patch(const void* key, Waiter* waiter) {
    auto& bucket = ParkBucketFor(key);
    LeavePark(bucket, waiter);
    ReleaseParked(bucket, waiter);
}

extern "C" void TimedWait_Unpark_nid_no_patch(const void* key) {
    auto& bucket = ParkBucketFor(key);
    if (bucket.parked.load(std::memory_order_seq_cst) == 0) return;
    {
        DeliveryDeferral deferral;
        std::lock_guard lock(bucket.lock);
        WakeParked(bucket, key);
    }
    DrainApcs();
}

extern "C" void TimedWait_ReleaseAbandonedWaits_nid_no_patch() {
    DeliveryDeferral deferral;
    for (Waiter* waiter = WindowsThreadLocal<Waiter>::Find(); waiter; waiter = waiter->nested) {
        if (!waiter->busy) continue;
        if (waiter->condition) waiter->condition->abandon(waiter);
        else AbandonPark(waiter);
        WaitForSingleObject(waiter->event, 0);
        waiter->busy = false;
    }
}

#else

struct Waiter {
#ifdef __APPLE__
    dispatch_semaphore_t semaphore = nullptr;
#else
    sem_t semaphore{};
#endif
    Waiter* previous = nullptr;
    Waiter* next = nullptr;
    Waiter* nested = nullptr;
    Condition* condition = nullptr;
    std::atomic<bool> queued{false};
    bool broadcast = false;
    bool signaled = false;
    bool busy = false;

    Waiter() {
#ifdef __APPLE__
        semaphore = dispatch_semaphore_create(0);
        if (semaphore == nullptr) throw std::runtime_error("TimedWait: cannot create a wait semaphore");
#else
        if (sem_init(&semaphore, 0, 0) != 0) throw std::system_error(errno, std::generic_category(), "TimedWait: cannot create a wait semaphore");
#endif
    }

    ~Waiter() {
#ifdef __APPLE__
        if (semaphore) dispatch_release(semaphore);
#else
        sem_destroy(&semaphore);
#endif
    }

    Waiter(const Waiter&) = delete;
    Waiter& operator=(const Waiter&) = delete;
};

namespace {

struct ThreadWaiterRoot {
    Waiter* root = nullptr;
    ~ThreadWaiterRoot() {
        for (Waiter* waiter = root; waiter;) {
            Waiter* const next = waiter->nested;
            if (waiter->queued.load(std::memory_order_acquire) && waiter->condition == &ChangeCondition()) ChangeCondition().NotifyAll();
            if (!waiter->queued.load(std::memory_order_acquire)) delete waiter;
            waiter = next;
        }
    }
};

ThreadWaiterRoot& ThisThreadWaiterRoot() {
    static thread_local ThreadWaiterRoot root;
    return root;
}

Waiter* FindThreadWaiter() {
    return ThisThreadWaiterRoot().root;
}

void PostWaiter(Waiter* waiter) {
#ifdef __APPLE__
    dispatch_semaphore_signal(waiter->semaphore);
#else
    while (sem_post(&waiter->semaphore) != 0 && errno == EINTR) {}
#endif
}

bool DrainWaiter(Waiter* waiter) {
#ifdef __APPLE__
    return dispatch_semaphore_wait(waiter->semaphore, DISPATCH_TIME_NOW) == 0;
#else
    for (;;) {
        if (sem_trywait(&waiter->semaphore) == 0) return true;
        if (errno == EINTR) continue;
        return false;
    }
#endif
}

bool WaitWaiter(Waiter* waiter, const std::uint64_t* deadlineNanos) {
#ifdef __APPLE__
    if (deadlineNanos == nullptr) return dispatch_semaphore_wait(waiter->semaphore, DISPATCH_TIME_FOREVER) == 0;
    const std::uint64_t now = NowNanos();
    const std::uint64_t remaining = *deadlineNanos > now ? *deadlineNanos - now : 0;
    const dispatch_time_t deadline = remaining >= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) ? DISPATCH_TIME_FOREVER : dispatch_time(DISPATCH_TIME_NOW, static_cast<std::int64_t>(remaining));
    return dispatch_semaphore_wait(waiter->semaphore, deadline) == 0;
#else
    timespec deadline{};
    if (deadlineNanos != nullptr) deadline = {static_cast<time_t>(*deadlineNanos / 1000000000ULL), static_cast<long>(*deadlineNanos % 1000000000ULL)};
    for (;;) {
        const int result = deadlineNanos == nullptr ? sem_wait(&waiter->semaphore) : sem_clockwait(&waiter->semaphore, CLOCK_MONOTONIC, &deadline);
        if (result == 0) return true;
        if (errno == ETIMEDOUT) return false;
        if (errno != EINTR) throw std::system_error(errno, std::generic_category(), "TimedWait: cannot wait for a wait semaphore");
    }
#endif
}

Waiter* AcquireWaiter() {
    Waiter*& root = ThisThreadWaiterRoot().root;
    if (root == nullptr) root = new Waiter();
    Waiter* waiter = root;
    while (waiter->busy) {
        if (waiter->nested == nullptr) waiter->nested = new Waiter();
        waiter = waiter->nested;
    }
    waiter->busy = true;
    return waiter;
}

}

extern "C" Waiter* TimedWait_ConditionEnqueue_nid_no_patch(Condition* condition) {
    DeliveryDeferral deferral;
    Waiter* waiter = AcquireWaiter();
    std::lock_guard lock(condition->queueLock);
    waiter->condition = condition;
    waiter->broadcast = false;
    waiter->signaled = false;
    waiter->queued.store(true, std::memory_order_relaxed);
    waiter->next = nullptr;
    waiter->previous = condition->tail;
    if (condition->tail) condition->tail->next = waiter;
    else condition->head = waiter;
    condition->tail = waiter;
    return waiter;
}

extern "C" void TimedWait_ConditionUnlink_nid_no_patch(Condition* condition, Waiter* waiter) {
    if (waiter->previous) waiter->previous->next = waiter->next;
    else condition->head = waiter->next;
    if (waiter->next) waiter->next->previous = waiter->previous;
    else condition->tail = waiter->previous;
    waiter->previous = nullptr;
    waiter->next = nullptr;
}

extern "C" void TimedWait_ConditionWaitSignal_nid_no_patch(Condition*, Waiter* waiter) {
    const int savedErrno = errno;
    WaitWaiter(waiter, nullptr);
    errno = savedErrno;
    TimedWait_DeliverDeferred_nid_no_patch();
}

extern "C" bool TimedWait_ConditionWaitSignalUntil_nid_no_patch(Condition* condition, Waiter* waiter, std::uint64_t deadlineNanos) {
    const int savedErrno = errno;
    bool signaled = WaitWaiter(waiter, &deadlineNanos);
    errno = savedErrno;
    {
        DeliveryDeferral deferral;
        std::lock_guard lock(condition->queueLock);
        if (waiter->queued.load(std::memory_order_relaxed)) {
            TimedWait_ConditionUnlink_nid_no_patch(condition, waiter);
            waiter->queued.store(false, std::memory_order_release);
        } else if (!signaled) {
            DrainWaiter(waiter);
            signaled = true;
        }
    }
    TimedWait_DeliverDeferred_nid_no_patch();
    return signaled;
}

extern "C" void TimedWait_ConditionRetireWaiter_nid_no_patch(Condition* condition, Waiter* waiter) {
    {
        DeliveryDeferral deferral;
        std::lock_guard lock(condition->queueLock);
        waiter->signaled = false;
        waiter->broadcast = false;
        waiter->condition = nullptr;
        waiter->busy = false;
    }
    TimedWait_DeliverDeferred_nid_no_patch();
}

extern "C" void TimedWait_ConditionNotifyOne_nid_no_patch(Condition* condition) {
    {
        DeliveryDeferral deferral;
        std::lock_guard lock(condition->queueLock);
        if (Waiter* waiter = condition->head) {
            TimedWait_ConditionUnlink_nid_no_patch(condition, waiter);
            waiter->signaled = true;
            PostWaiter(waiter);
            waiter->queued.store(false, std::memory_order_release);
        }
    }
    TimedWait_DeliverDeferred_nid_no_patch();
}

extern "C" void TimedWait_ConditionNotifyAll_nid_no_patch(Condition* condition) {
    {
        DeliveryDeferral deferral;
        std::lock_guard lock(condition->queueLock);
        while (Waiter* waiter = condition->head) {
            waiter->broadcast = true;
            waiter->signaled = true;
            TimedWait_ConditionUnlink_nid_no_patch(condition, waiter);
            PostWaiter(waiter);
            waiter->queued.store(false, std::memory_order_release);
        }
    }
    TimedWait_DeliverDeferred_nid_no_patch();
}

extern "C" void TimedWait_ConditionAbandon_nid_no_patch(Condition* condition, Waiter* waiter) {
    bool passOn = false;
    {
        DeliveryDeferral deferral;
        std::lock_guard lock(condition->queueLock);
        if (waiter->queued.load(std::memory_order_relaxed)) {
            TimedWait_ConditionUnlink_nid_no_patch(condition, waiter);
#ifdef __APPLE__
            dispatch_semaphore_signal(waiter->semaphore);
#endif
            waiter->queued.store(false, std::memory_order_release);
        } else if (waiter->signaled) {
            passOn = !waiter->broadcast;
            DrainWaiter(waiter);
        }
        waiter->signaled = false;
        waiter->broadcast = false;
        waiter->condition = nullptr;
        waiter->busy = false;
    }
    if (passOn) TimedWait_ConditionNotifyOne_nid_no_patch(condition);
    TimedWait_DeliverDeferred_nid_no_patch();
}

extern "C" void TimedWait_ReleaseAbandonedWaits_nid_no_patch() {
    DeliveryDeferral deferral;
    for (Waiter* waiter = FindThreadWaiter(); waiter; waiter = waiter->nested) {
        if (!waiter->busy) continue;
        if (waiter->condition) TimedWait_ConditionAbandon_nid_no_patch(waiter->condition, waiter);
        waiter->busy = false;
        waiter->condition = nullptr;
    }
}

namespace {

constinit thread_local std::atomic<int> deferralDepth{0};
constexpr int DeferredSignalLimit = 256;
constinit thread_local std::array<std::atomic<int>, DeferredSignalLimit> deferredSignals{};
constinit thread_local std::atomic<int> deferredSignalCount{0};
constinit thread_local std::atomic<int> suspendSafeDepth{0};
constexpr std::size_t LeftWaitCapacity = 32;

struct LeftWait {
    std::atomic<std::uint64_t> rip{0};
    std::atomic<std::uint64_t> rsp{0};
    std::atomic<int> depth{0};
};

constinit thread_local std::array<LeftWait, LeftWaitCapacity> leftWaits{};

int TakeLeftWait(std::uint64_t rip, std::uint64_t rsp) {
    for (auto& left : leftWaits) {
        if (left.depth.load() != 0 && left.rip.load() == rip && left.rsp.load() == rsp) return left.depth.exchange(0);
    }
    return 0;
}

void RecordLeftWait(std::uint64_t rip, std::uint64_t rsp, int depth) {
    LeftWait* slot = nullptr;
    for (auto& left : leftWaits) {
        if (left.depth.load() == 0) {
            if (slot == nullptr) slot = &left;
            continue;
        }
        if (left.rip.load() == rip && left.rsp.load() == rsp) {
            left.depth.store(depth);
            return;
        }
    }
    if (slot == nullptr) {
        static constexpr char message[] = "sceKernelRaiseException: exception handlers left more than 32 suspend-safe waits of one thread without resuming them\n";
        const auto written = write(STDERR_FILENO, message, sizeof(message) - 1);
        static_cast<void>(written);
        std::abort();
    }
    slot->rip.store(rip);
    slot->rsp.store(rsp);
    slot->depth.store(depth);
}

class DeliveryAllowance {
public:
    DeliveryAllowance() : depth(deferralDepth.exchange(0)), safeDepth(suspendSafeDepth.fetch_add(1)) {
        DeliverDeferred();
    }
    ~DeliveryAllowance() {
        suspendSafeDepth.store(safeDepth);
        deferralDepth.store(depth);
    }
    DeliveryAllowance(const DeliveryAllowance&) = delete;
    DeliveryAllowance& operator=(const DeliveryAllowance&) = delete;

private:
    int depth;
    int safeDepth;
};

}

extern "C" void TimedWait_DeliveryDeferralEnter_nid_no_patch() {
    deferralDepth.fetch_add(1);
}

extern "C" void TimedWait_DeliveryDeferralLeave_nid_no_patch() {
    deferralDepth.fetch_sub(1);
}

extern "C" void TimedWait_DeliverDeferred_nid_no_patch() {
    if (deferralDepth.load() != 0) return;
    if (deferredSignalCount.load(std::memory_order_seq_cst) == 0) return;
    for (int signum = 1; signum < DeferredSignalLimit; ++signum) {
        for (;;) {
            int count = deferredSignals[signum].load(std::memory_order_seq_cst);
            if (count == 0) break;
            if (!deferredSignals[signum].compare_exchange_strong(count, count - 1, std::memory_order_seq_cst)) continue;
            deferredSignalCount.fetch_sub(1, std::memory_order_seq_cst);
            pthread_kill(pthread_self(), signum);
        }
    }
}

extern "C" bool TimedWait_DeferDelivery_nid_no_patch(int signum) {
    if (deferralDepth.load() == 0) return false;
    if (signum > 0 && signum < DeferredSignalLimit) {
        deferredSignals[signum].fetch_add(1, std::memory_order_seq_cst);
        deferredSignalCount.fetch_add(1, std::memory_order_seq_cst);
    }
    return true;
}

extern "C" bool TimedWait_InSuspendSafeWait_nid_no_patch() {
    return suspendSafeDepth.load() != 0;
}

extern "C" int TimedWait_SuspendSafeWaitEnter_nid_no_patch() {
    return suspendSafeDepth.fetch_add(1);
}

extern "C" void TimedWait_SuspendSafeWaitLeave_nid_no_patch(int depth) {
    suspendSafeDepth.store(depth);
}

extern "C" int TimedWait_SuspendSafeWaitHiddenEnter_nid_no_patch() {
    return suspendSafeDepth.exchange(0);
}

extern "C" void TimedWait_SuspendSafeWaitHiddenLeave_nid_no_patch(int depth) {
    suspendSafeDepth.store(depth);
}

extern "C" int TimedWait_SuspendSafeWaitHiddenResumeAt_nid_no_patch(int depth, std::uint64_t interruptedRip, std::uint64_t interruptedRsp, std::uint64_t rip, std::uint64_t rsp) {
    if (rip == interruptedRip && rsp == interruptedRsp) return depth;
    const int left = depth;
    depth = TakeLeftWait(rip, rsp);
    if (left != 0) RecordLeftWait(interruptedRip, interruptedRsp, left);
    return depth;
}

#ifdef __APPLE__
extern "C" void TimedWait_SingleWaiterConditionInit_nid_no_patch(void* raw) {
    auto* semaphore = static_cast<dispatch_semaphore_t*>(raw);
    *semaphore = dispatch_semaphore_create(0);
    if (*semaphore == nullptr) throw std::runtime_error("TimedWait: cannot create a wait semaphore");
}

extern "C" void TimedWait_SingleWaiterConditionDestroy_nid_no_patch(void* raw) {
    dispatch_release(*static_cast<dispatch_semaphore_t*>(raw));
}

extern "C" void TimedWait_SingleWaiterConditionNotifyOne_nid_no_patch(void* raw) {
    const int savedErrno = errno;
    dispatch_semaphore_signal(*static_cast<dispatch_semaphore_t*>(raw));
    errno = savedErrno;
}

extern "C" bool TimedWait_SingleWaiterConditionWaitSignal_nid_no_patch(void* raw, const std::uint64_t* deadlineNanos) {
    const auto semaphore = *static_cast<dispatch_semaphore_t*>(raw);
    const int savedErrno = errno;
    struct RestoreErrno {
        int saved;
        ~RestoreErrno() { errno = saved; }
    } restore{savedErrno};
    DeliveryAllowance allowance;
    if (deadlineNanos == nullptr) return dispatch_semaphore_wait(semaphore, DISPATCH_TIME_FOREVER) == 0;
    const std::uint64_t now = NowNanos();
    const std::uint64_t remaining = *deadlineNanos > now ? *deadlineNanos - now : 0;
    const dispatch_time_t deadline = remaining >= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) ? DISPATCH_TIME_FOREVER : dispatch_time(DISPATCH_TIME_NOW, static_cast<std::int64_t>(remaining));
    return dispatch_semaphore_wait(semaphore, deadline) == 0;
}
#else
extern "C" void TimedWait_SingleWaiterConditionInit_nid_no_patch(void* raw) {
    if (sem_init(static_cast<sem_t*>(raw), 0, 0) != 0) throw std::system_error(errno, std::generic_category(), "TimedWait: cannot create a wait semaphore");
}

extern "C" void TimedWait_SingleWaiterConditionDestroy_nid_no_patch(void* raw) {
    sem_destroy(static_cast<sem_t*>(raw));
}

extern "C" void TimedWait_SingleWaiterConditionNotifyOne_nid_no_patch(void* raw) {
    const int savedErrno = errno;
    sem_post(static_cast<sem_t*>(raw));
    errno = savedErrno;
}

extern "C" bool TimedWait_SingleWaiterConditionWaitSignal_nid_no_patch(void* raw, const std::uint64_t* deadlineNanos) {
    auto* semaphore = static_cast<sem_t*>(raw);
    const int savedErrno = errno;
    struct RestoreErrno {
        int saved;
        ~RestoreErrno() { errno = saved; }
    } restore{savedErrno};
    DeliveryAllowance allowance;
    timespec deadline{};
    if (deadlineNanos != nullptr) deadline = {static_cast<time_t>(*deadlineNanos / 1000000000ULL), static_cast<long>(*deadlineNanos % 1000000000ULL)};
    for (;;) {
        const int result = deadlineNanos == nullptr ? sem_wait(semaphore) : sem_clockwait(semaphore, CLOCK_MONOTONIC, &deadline);
        if (result == 0) return true;
        if (errno == ETIMEDOUT) return false;
        if (errno != EINTR) throw std::system_error(errno, std::generic_category(), "TimedWait: cannot wait for a wait semaphore");
    }
}
#endif

#endif

extern "C" void TimedWait_BindThreadWaitState_nid_no_patch(std::atomic<int>* state) {
    auto& local = WaitState();
    local.bound = state != nullptr ? state : &local.own;
}

extern "C" bool TimedWait_Coarse_nid_no_patch() {
#ifdef _WIN32
    static const bool coarse = std::getenv("APS5_COARSE_TIMED_WAITS") != nullptr;
    return coarse;
#else
    return true;
#endif
}

extern "C" std::uint64_t TimedWait_TimerLateNanos_nid_no_patch() {
#ifdef _WIN32
    return TimerLateAverage().load(std::memory_order_relaxed);
#else
    return 0;
#endif
}

extern "C" std::uint64_t TimedWait_NowNanos_nid_no_patch() {
#ifdef _WIN32
    static const std::uint64_t frequency = [] {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return static_cast<std::uint64_t>(f.QuadPart);
    }();
    LARGE_INTEGER counter{};
    QueryPerformanceCounter(&counter);
    const std::uint64_t ticks = static_cast<std::uint64_t>(counter.QuadPart);
    return (ticks / frequency) * 1000000000ULL + (ticks % frequency) * 1000000000ULL / frequency;
#else
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<std::uint64_t>(ts.tv_sec) * 1000000000ULL + static_cast<std::uint64_t>(ts.tv_nsec);
#endif
}

extern "C" std::uint64_t TimedWait_DeadlineNanos_nid_no_patch(std::uint64_t microseconds) {
    const std::uint64_t now = NowNanos();
    if (microseconds > (std::numeric_limits<std::uint64_t>::max() - now) / 1000ULL) return std::numeric_limits<std::uint64_t>::max();
    return now + microseconds * 1000ULL;
}

extern "C" std::uint64_t TimedWait_RemainingMicros_nid_no_patch(std::uint64_t deadlineNanos) {
    const std::uint64_t now = NowNanos();
    return deadlineNanos > now ? (deadlineNanos - now) / 1000ULL : 0;
}

extern "C" std::uint64_t TimedWait_WaitMicros_nid_no_patch(std::uint64_t deadlineNanos) {
    const std::uint64_t now = NowNanos();
    if (deadlineNanos <= now) return 0;
    const std::uint64_t nanos = deadlineNanos - now;
    return nanos / 1000ULL + (nanos % 1000ULL != 0 ? 1ULL : 0ULL);
}

extern "C" void TimedWait_SleepUntil_nid_no_patch(std::uint64_t deadlineNanos) {
#ifdef _WIN32
    std::uint64_t now = NowNanos();
    const std::uint64_t lead = LeadNanos(deadlineNanos > now ? deadlineNanos - now : 0);
    if (deadlineNanos > now + lead) {
        if (TimerWait(1, deadlineNanos - now - lead)) RecordTimerLate(deadlineNanos - lead);
        else AlertableSleep(WholeMilliseconds(deadlineNanos - now - lead));
        now = NowNanos();
    }
    {
        DeliveryDeferral deferral;
        while (now < deadlineNanos) {
            YieldProcessor();
            now = NowNanos();
        }
    }
    DrainApcs();
#else
    const std::uint64_t now = NowNanos();
    if (deadlineNanos > now) SleepNanos(deadlineNanos - now);
#endif
}

namespace {

#ifndef _WIN32
class ChangeLock {
public:
    void lock() {
        deferral.emplace();
        ChangeSleepersMutex().lock();
    }
    void unlock() {
        ChangeSleepersMutex().unlock();
        deferral.reset();
        DeliverDeferred();
    }

private:
    std::optional<DeliveryDeferral> deferral;
};
#endif

}

extern "C" bool TimedWait_SleepNanosUnlessChanged_nid_no_patch(std::uint64_t nanos, const std::atomic<std::uint64_t>* counterPtr, std::uint64_t observed, [[maybe_unused]] std::uint64_t requestedNanos) {
    const auto& counter = *counterPtr;
#ifdef __APPLE__
    constexpr std::uint64_t CLOCK_STEP_NANOS = 1000;
#else
    constexpr std::uint64_t CLOCK_STEP_NANOS = 0;
#endif
    const std::uint64_t deadlineNanos = NowNanos() + nanos + CLOCK_STEP_NANOS;
#ifdef _WIN32
    if (Coarse() || requestedNanos < SHORT_SLEEP_NANOS) {
        SleepNanos(nanos);
        return false;
    }
    Waiter* waiter = ThisThreadWaiter();
    if (!waiter->wake) waiter->wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!waiter->wake) throw std::runtime_error("TimedWait: CreateEventW failed for a wakeable sleep");
    struct ChangeSleeper {
        Waiter* waiter;
        bool registered;
        ~ChangeSleeper() {
            if (registered) waiter->LeaveChange();
        }
    } sleeper{waiter, waiter->AwaitChange()};
    ResetEvent(waiter->wake);
    std::uint64_t now = NowNanos();
    if (counter.load(std::memory_order_seq_cst) != observed) return true;
    const std::uint64_t lead = LeadNanos(deadlineNanos > now ? deadlineNanos - now : 0);
    if (deadlineNanos > now + lead) {
        SleepTimer timer(1);
        const HANDLE handles[2] = {timer.Get(), waiter->wake};
        LARGE_INTEGER due = RelativeTimerDue(deadlineNanos - now - lead);
        if (handles[0] && SetWaitableTimer(handles[0], &due, 0, nullptr, nullptr, FALSE)) {
            const DWORD result = AlertableWait(2, handles, INFINITE);
            if (result == WAIT_OBJECT_0) RecordTimerLate(deadlineNanos - lead);
            else if (result == WAIT_OBJECT_0 + 1) CancelWaitableTimer(handles[0]);
        } else {
            AlertableWait(1, &handles[1], WholeMilliseconds(deadlineNanos - now - lead));
        }
        if (counter.load(std::memory_order_seq_cst) != observed) return true;
        now = NowNanos();
    }
    bool changed = false;
    {
        DeliveryDeferral deferral;
        while (now < deadlineNanos) {
            if (counter.load(std::memory_order_seq_cst) != observed) {
                changed = true;
                break;
            }
            YieldProcessor();
            now = NowNanos();
        }
    }
    DrainApcs();
    return changed;
#else
    ChangeLock changes;
    std::unique_lock lock(changes);
    return ChangeCondition().WaitUntil(lock, deadlineNanos, [&] {
        ChangeAwaited().store(true, std::memory_order_seq_cst);
        return counter.load(std::memory_order_seq_cst) != observed;
    });
#endif
}

extern "C" void TimedWait_WakeChangeSleepers_nid_no_patch() {
    if (!ChangeAwaited().load(std::memory_order_seq_cst)) return;
#ifdef _WIN32
    std::lock_guard lock(ChangeSleepersMutex());
    ChangeAwaited().store(false, std::memory_order_seq_cst);
    for (const HANDLE sleeper : ChangeSleepers()) SetEvent(sleeper);
#else
    ChangeLock changes;
    std::lock_guard lock(changes);
    ChangeAwaited().store(false, std::memory_order_seq_cst);
    ChangeCondition().NotifyAll();
#endif
}

extern "C" void TimedWait_SleepNanos_nid_no_patch(std::uint64_t nanos) {
    if (nanos == 0) return;
#ifdef _WIN32
    if (nanos < SHORT_SLEEP_NANOS) {
        SleepShort(nanos);
        return;
    }
    if (Coarse()) {
        SleepNanosCoarse(nanos);
        return;
    }
    SleepUntil(NowNanos() + nanos);
#else
    struct SleepRegistration {
        std::atomic<int>* state = WaitState().bound;
        SleepRegistration() { state->fetch_add(1, std::memory_order_seq_cst); }
        ~SleepRegistration() { state->fetch_sub(1, std::memory_order_seq_cst); }
    } registration;
    struct timespec req{};
    req.tv_sec = static_cast<time_t>(nanos / 1000000000ULL);
    req.tv_nsec = static_cast<long>(nanos % 1000000000ULL);
    const int savedErrno = errno;
    while (nanosleep(&req, &req) == -1 && errno == EINTR) {}
    errno = savedErrno;
#endif
}

}  // namespace TimedWait
