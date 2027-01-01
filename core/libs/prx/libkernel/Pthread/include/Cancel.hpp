#ifndef CORE_LIBS_PRX_LIBKERNEL_PTHREAD_CANCEL_HPP
#define CORE_LIBS_PRX_LIBKERNEL_PTHREAD_CANCEL_HPP

#include "SceTypes.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include <cstdint>
#include <optional>

inline constexpr int GUEST_CANCEL_ENABLE = 0;
inline constexpr int GUEST_CANCEL_DISABLE = 1;
inline constexpr int GUEST_CANCEL_DEFERRED = 0;
inline constexpr int GUEST_CANCEL_ASYNCHRONOUS = 2;
inline void* const GUEST_CANCELED = reinterpret_cast<void*>(std::uintptr_t{1});

struct CleanupHandler {
    CleanupHandler* previous;
    void (APS5_VABI* routine)(void*);
    void* argument;
    int onHeap;
};

extern "C" {
void APS5_VABI __pthread_cleanup_push_imp_nid_postfix(void (APS5_VABI* routine)(void*), void* argument, void* info);
void APS5_VABI __pthread_cleanup_pop_imp_nid_postfix(int execute);
void APS5_VABI pthread_cleanup_push_nid_postfix(void (APS5_VABI* routine)(void*), void* argument);
void APS5_VABI pthread_cleanup_pop_nid_postfix(int execute);
}

namespace ThreadCancel {

bool Requested();
void Check();
void* CleanupMark();
void CleanupRestore(void* mark);
struct Registration {
    TimedWait::Condition* condition = nullptr;
    bool inactive = false;
};

Registration BeginWait(TimedWait::Condition* condition);
void EndWait(const Registration& outer = {});

template <class TLock>
struct WaitLock {
    TLock& inner;
    Registration outer;
    void lock() {
        EndWait(outer);
        inner.lock();
    }
    void unlock() { inner.unlock(); }
};

template <class TLock>
bool Wait(TimedWait::Condition& condition, TLock& lock, std::optional<std::uint64_t> deadlineNanos) {
    WaitLock<TLock> waitLock{lock, BeginWait(&condition)};
    if (Requested()) {
        EndWait(waitLock.outer);
        return true;
    }
    if (deadlineNanos) return condition.WaitUntil(waitLock, *deadlineNanos);
    condition.Wait(waitLock);
    return true;
}

template <class TLock, class TPredicate>
bool WaitUntil(TimedWait::Condition& condition, TLock& lock, std::optional<std::uint64_t> deadlineNanos, TPredicate predicate) {
    while (!predicate()) {
        const bool signaled = Wait(condition, lock, deadlineNanos);
        if (Requested()) {
            condition.NotifyOne();
            lock.unlock();
            Check();
        }
        if (!signaled) return predicate();
    }
    return true;
}

}

#endif
