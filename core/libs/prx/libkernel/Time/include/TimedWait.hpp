#ifndef CORE_LIBS_PRX_LIBKERNEL_TIME_INCLUDE_TIMEDWAIT_HPP
#define CORE_LIBS_PRX_LIBKERNEL_TIME_INCLUDE_TIMEDWAIT_HPP

#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>

#ifdef __APPLE__
#include <dispatch/dispatch.h>
#elif !defined(_WIN32)
#include <semaphore.h>
#endif

namespace TimedWait {

bool Coarse();
std::uint64_t TimerLateNanos();
void BindThreadWaitState(std::atomic<int>* state);
std::uint64_t NowNanos();
std::uint64_t DeadlineNanos(std::uint64_t microseconds);
std::uint64_t RemainingMicros(std::uint64_t deadlineNanos);
std::uint64_t WaitMicros(std::uint64_t deadlineNanos);
void SleepNanos(std::uint64_t nanos);
void SleepUntil(std::uint64_t deadlineNanos);
bool SleepNanosUnlessChanged(std::uint64_t nanos, const std::atomic<std::uint64_t>& counter, std::uint64_t observed, std::uint64_t requestedNanos);
void WakeChangeSleepers();

struct Waiter;

class DeliveryDeferral {
public:
    DeliveryDeferral();
    ~DeliveryDeferral();
    DeliveryDeferral(const DeliveryDeferral&) = delete;
    DeliveryDeferral& operator=(const DeliveryDeferral&) = delete;
};

void DeliverDeferred();

void ReleaseAbandonedWaits();

struct ThreadExitCleanupNode {
    ThreadExitCleanupNode* next = nullptr;
    void (*run)(void*) = nullptr;
    void* argument = nullptr;
};

void RegisterThreadExitCleanup(ThreadExitCleanupNode* node, void (*run)(void*), void* argument);
void UnregisterThreadExitCleanup(ThreadExitCleanupNode* node);
void RunThreadExitCleanup();

class ThreadExitCleanup {
public:
    ThreadExitCleanup() = default;
    ~ThreadExitCleanup() { UnregisterThreadExitCleanup(&node); }
    ThreadExitCleanup(const ThreadExitCleanup&) = delete;
    ThreadExitCleanup& operator=(const ThreadExitCleanup&) = delete;

    void Register(void (*run)(void*), void* argument) {
        RegisterThreadExitCleanup(&node, run, argument);
    }
    void Unregister() { UnregisterThreadExitCleanup(&node); }

private:
    ThreadExitCleanupNode node{};
};

#ifdef _WIN32
void QueueForDeliveryDrain(unsigned long thread, const std::atomic<bool>* targetFinished, bool (*run)(void*), void* argument);
bool ReapDeliveryDrain();
std::size_t DeliveryDrainPending();
void SetDeliveryDrainPostHook(void (*hook)());

constexpr unsigned PARK_SPINS = 1000;

void SpinPause();
Waiter* BeginPark(const void* key);
bool FinishPark(const void* key, Waiter* waiter, const std::uint64_t* deadlineNanos);
void CancelPark(const void* key, Waiter* waiter);
void Unpark(const void* key);

template <class TTryLock>
bool ParkAcquire(const void* key, TTryLock tryLock, const std::uint64_t* deadlineNanos) {
    for (unsigned spin = 0; spin < PARK_SPINS; ++spin) {
        if (tryLock()) return true;
        SpinPause();
    }
    for (;;) {
        Waiter* waiter = BeginPark(key);
        if (tryLock()) {
            CancelPark(key, waiter);
            return true;
        }
        if (!FinishPark(key, waiter, deadlineNanos)) return tryLock();
        if (tryLock()) return true;
    }
}
#endif

template <class TTryLock, class TTryLockFor>
bool AcquireUntil(const void* key, std::uint64_t deadlineNanos, TTryLock tryLock, TTryLockFor tryLockFor) {
#ifdef _WIN32
    if (!Coarse()) return ParkAcquire(key, tryLock, &deadlineNanos);
#endif
    static_cast<void>(key);
    static_cast<void>(tryLock);
    return tryLockFor(WaitMicros(deadlineNanos));
}

#ifdef _WIN32
class QueueLock {
public:
    void lock() noexcept;
    void unlock() noexcept;

private:
    void* state = nullptr;
};
#endif

class Condition {
public:
    Condition() {
#ifdef _WIN32
        if (Coarse()) coarse.emplace();
#endif
    }
    ~Condition() = default;
    Condition(const Condition&) = delete;
    Condition& operator=(const Condition&) = delete;

    void NotifyOne();
    void NotifyAll();

    template <class TLock>
    void Wait(TLock& lock) {
#ifdef _WIN32
        if (!Coarse()) {
            Waiter* waiter = enqueue();
            lock.unlock();
            waitSignal(waiter);
            lock.lock();
            return;
        }
        CoarseWaiter registered{coarseWaiters};
        const int savedErrno = errno;
        coarse->wait(lock);
        errno = savedErrno;
#else
        Waiter* waiter;
        {
            DeliveryDeferral deferral;
            waiter = enqueue();
            lock.unlock();
        }
        DeliverDeferred();
        waitSignal(waiter);
        lock.lock();
        retireWaiter(waiter);
#endif
    }

    template <class TLock>
    bool WaitUntil(TLock& lock, std::uint64_t deadlineNanos) {
#ifdef _WIN32
        if (!Coarse()) {
            Waiter* waiter = enqueue();
            lock.unlock();
            const bool signaled = waitSignalUntil(waiter, deadlineNanos);
            lock.lock();
            return signaled;
        }
        CoarseWaiter registered{coarseWaiters};
        const int savedErrno = errno;
        const bool signaled = coarse->wait_for(lock, std::chrono::microseconds(WaitMicros(deadlineNanos))) == std::cv_status::no_timeout;
        errno = savedErrno;
        return signaled;
#else
        Waiter* waiter;
        {
            DeliveryDeferral deferral;
            waiter = enqueue();
            lock.unlock();
        }
        DeliverDeferred();
        const bool signaled = waitSignalUntil(waiter, deadlineNanos);
        lock.lock();
        retireWaiter(waiter);
        return signaled;
#endif
    }

    template <class TLock, class TPredicate>
    void Wait(TLock& lock, TPredicate predicate) {
        while (!predicate()) Wait(lock);
    }

    template <class TLock, class TPredicate>
    bool WaitUntil(TLock& lock, std::uint64_t deadlineNanos, TPredicate predicate) {
        while (!predicate()) {
            if (!WaitUntil(lock, deadlineNanos)) return predicate();
        }
        return true;
    }

private:
#ifdef _WIN32
    struct CoarseWaiter {
        std::atomic<std::uint32_t>& count;
        explicit CoarseWaiter(std::atomic<std::uint32_t>& counter) : count(counter) { count.fetch_add(1, std::memory_order_seq_cst); }
        ~CoarseWaiter() { count.fetch_sub(1, std::memory_order_release); }
    };

    friend void ReleaseAbandonedWaits();

    Waiter* enqueue();
    void unlink(Waiter* waiter);
    void abandon(Waiter* waiter);
    void waitSignal(Waiter* waiter);
    bool waitSignalUntil(Waiter* waiter, std::uint64_t deadlineNanos);

    QueueLock queueLock;
    Waiter* head = nullptr;
    Waiter* tail = nullptr;
    std::atomic<std::uint32_t> coarseWaiters{0};
    std::optional<std::condition_variable_any> coarse;
#else
    friend void ReleaseAbandonedWaits();

    Waiter* enqueue();
    void unlink(Waiter* waiter);
    void abandon(Waiter* waiter);
    void waitSignal(Waiter* waiter);
    bool waitSignalUntil(Waiter* waiter, std::uint64_t deadlineNanos);
    void retireWaiter(Waiter* waiter);

    std::mutex queueLock;
    Waiter* head = nullptr;
    Waiter* tail = nullptr;
#endif
};

#ifdef _WIN32
using SingleWaiterCondition = Condition;
#else
bool DeferDelivery(int signum);
bool InSuspendSafeWait();

class SuspendSafeWait {
public:
    SuspendSafeWait();
    ~SuspendSafeWait();
    SuspendSafeWait(const SuspendSafeWait&) = delete;
    SuspendSafeWait& operator=(const SuspendSafeWait&) = delete;

private:
    int depth;
};

class SuspendSafeWaitHidden {
public:
    SuspendSafeWaitHidden();
    ~SuspendSafeWaitHidden();
    SuspendSafeWaitHidden(const SuspendSafeWaitHidden&) = delete;
    SuspendSafeWaitHidden& operator=(const SuspendSafeWaitHidden&) = delete;
    void ResumeAt(std::uint64_t interruptedRip, std::uint64_t interruptedRsp, std::uint64_t rip, std::uint64_t rsp);

private:
    int depth;
};

class SingleWaiterCondition {
public:
    SingleWaiterCondition();
    ~SingleWaiterCondition();
    SingleWaiterCondition(const SingleWaiterCondition&) = delete;
    SingleWaiterCondition& operator=(const SingleWaiterCondition&) = delete;

    void NotifyOne();

    template <class TLock, class TPredicate>
    void Wait(TLock& lock, TPredicate predicate) {
        while (!predicate()) {
            lock.unlock();
            waitSignal(nullptr);
            lock.lock();
        }
    }

    template <class TLock, class TPredicate>
    bool WaitUntil(TLock& lock, std::uint64_t deadlineNanos, TPredicate predicate) {
        while (!predicate()) {
            lock.unlock();
            const bool signaled = waitSignal(&deadlineNanos);
            lock.lock();
            if (!signaled) return predicate();
        }
        return true;
    }

private:
    bool waitSignal(const std::uint64_t* deadlineNanos);

#ifdef __APPLE__
    dispatch_semaphore_t semaphore;
#else
    sem_t semaphore;
#endif
};
#endif

}  // namespace TimedWait

#endif
