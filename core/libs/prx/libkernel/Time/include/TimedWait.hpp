#ifndef CORE_LIBS_PRX_LIBKERNEL_TIME_INCLUDE_TIMEDWAIT_HPP
#define CORE_LIBS_PRX_LIBKERNEL_TIME_INCLUDE_TIMEDWAIT_HPP

#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>

#ifdef __APPLE__
#include <dispatch/dispatch.h>
#elif !defined(_WIN32)
#include <semaphore.h>
#endif

#if defined(__linux__) && defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 35))
#define LIBKERNEL_EXCEPTION_FIND_OBJECT 1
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
bool SleepNanosUnlessChanged(std::uint64_t nanos, const std::atomic<std::uint64_t>& counter, std::uint64_t observed);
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

#ifndef _WIN32
class DeliveryAllowance {
public:
    DeliveryAllowance();
    ~DeliveryAllowance();
    DeliveryAllowance(const DeliveryAllowance&) = delete;
    DeliveryAllowance& operator=(const DeliveryAllowance&) = delete;

private:
    int depth;
};
#endif

#ifdef __linux__
void BindPendingRaise(std::atomic<int>* pending);
std::atomic<int>* BoundPendingRaise();
bool DeliveryDeferred();
bool DeliveryAllowed();
bool PendingRaiseDeliverable();

class DeliveryRun {
public:
    DeliveryRun();
    ~DeliveryRun();
    DeliveryRun(const DeliveryRun&) = delete;
    DeliveryRun& operator=(const DeliveryRun&) = delete;

private:
    int depth;
};
#endif

#ifdef _WIN32
void QueueForDeliveryDrain(unsigned long thread, const std::atomic<bool>* targetFinished, void (*run)(void*), void* argument);
void ReapDeliveryDrain();
std::size_t DeliveryDrainPending();
void SetDeliveryDrainPostHook(void (*hook)());
#endif

#if defined(_WIN32) || defined(__linux__)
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
#if defined(_WIN32) || defined(__linux__)
    if (!Coarse()) return ParkAcquire(key, tryLock, &deadlineNanos);
#endif
    static_cast<void>(key);
    static_cast<void>(tryLock);
    return tryLockFor(WaitMicros(deadlineNanos));
}

class Condition {
public:
    Condition() = default;
    ~Condition() = default;
    Condition(const Condition&) = delete;
    Condition& operator=(const Condition&) = delete;

    void NotifyOne();
    void NotifyAll();

    template <class TLock>
    void Wait(TLock& lock) {
#if defined(_WIN32) || defined(__linux__)
        if (!Coarse()) {
            Waiter* waiter = enqueue();
            lock.unlock();
            waitSignal(waiter);
            lock.lock();
            return;
        }
#endif
        CoarseWaiter registered{coarseWaiters};
        const int savedErrno = errno;
        coarse.wait(lock);
        errno = savedErrno;
    }

    template <class TLock>
    bool WaitUntil(TLock& lock, std::uint64_t deadlineNanos) {
#if defined(_WIN32) || defined(__linux__)
        if (!Coarse()) {
            Waiter* waiter = enqueue();
            lock.unlock();
            const bool signaled = waitSignalUntil(waiter, deadlineNanos);
            lock.lock();
            return signaled;
        }
#endif
        CoarseWaiter registered{coarseWaiters};
        const int savedErrno = errno;
        const bool signaled = coarse.wait_for(lock, std::chrono::microseconds(WaitMicros(deadlineNanos))) == std::cv_status::no_timeout;
        errno = savedErrno;
        return signaled;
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
    struct CoarseWaiter {
        std::atomic<std::uint32_t>& count;
        explicit CoarseWaiter(std::atomic<std::uint32_t>& counter) : count(counter) { count.fetch_add(1, std::memory_order_seq_cst); }
        ~CoarseWaiter() { count.fetch_sub(1, std::memory_order_release); }
    };

#if defined(_WIN32) || defined(__linux__)
    Waiter* enqueue();
    void unlink(Waiter* waiter);
    void waitSignal(Waiter* waiter);
    bool waitSignalUntil(Waiter* waiter, std::uint64_t deadlineNanos);

    std::mutex queueLock;
    Waiter* head = nullptr;
    Waiter* tail = nullptr;
#endif
    std::atomic<std::uint32_t> coarseWaiters{0};
    std::condition_variable_any coarse;
};

#ifdef _WIN32
using SingleWaiterCondition = Condition;
#else
#ifndef __linux__
bool DeferDelivery(int signum);
#endif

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
