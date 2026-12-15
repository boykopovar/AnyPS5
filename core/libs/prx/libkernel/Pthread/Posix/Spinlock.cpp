#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Spinlock.hpp"
#include "SceTypes.hpp"
#include "Common.hpp"
#include <atomic>
#include <new>
#include <stdexcept>
#include <thread>

namespace {

constexpr int GUEST_EPERM = 1;
constexpr int GUEST_ENOMEM = 12;
constexpr int GUEST_EBUSY = 16;
constexpr int PROCESS_PRIVATE = 0;
constexpr int SPIN_COUNT = 100000;

bool tryAcquire(PthreadSpinlockPrivate* spinlock) {
    std::thread::id unowned{};
    return spinlock->owner.compare_exchange_strong(unowned, std::this_thread::get_id(), std::memory_order_acquire, std::memory_order_relaxed);
}

}

extern "C" {

int APS5_VABI pthread_spin_init_nid_no_patch(PthreadSpinlockPrivate** lock, int pshared) {
    if (!lock) return PosixThread::GUEST_EINVAL;
    if (pshared != PROCESS_PRIVATE) return PosixThread::GUEST_EINVAL;
    auto* spinlock = new (std::nothrow) PthreadSpinlockPrivate;
    if (!spinlock) return GUEST_ENOMEM;
    if (!GuestCopyOut_nid_no_patch(lock, &spinlock, sizeof(spinlock))) {
        delete spinlock;
        return PosixThread::GUEST_EFAULT;
    }
    return 0;
}
int APS5_VABI pthread_spin_init_nid_postfix(PthreadSpinlockPrivate** lock, int pshared) {
    return pthread_spin_init_nid_no_patch(lock, pshared);
}


int APS5_VABI pthread_spin_destroy_nid_no_patch(PthreadSpinlockPrivate** lock) {
    if (!lock) return PosixThread::GUEST_EINVAL;
    PthreadSpinlockPrivate* spinlock = nullptr;
    if (!GuestCopyIn_nid_no_patch(&spinlock, lock, sizeof(spinlock))) return PosixThread::GUEST_EFAULT;
    if (!spinlock) return PosixThread::GUEST_EINVAL;
    if (spinlock->owner.load(std::memory_order_acquire) != std::thread::id{}) return GUEST_EBUSY;
    PthreadSpinlockPrivate* cleared = nullptr;
    if (!GuestCopyOut_nid_no_patch(lock, &cleared, sizeof(cleared))) return PosixThread::GUEST_EFAULT;
    delete spinlock;
    return 0;
}
int APS5_VABI pthread_spin_destroy_nid_postfix(PthreadSpinlockPrivate** lock) {
    return pthread_spin_destroy_nid_no_patch(lock);
}

int APS5_VABI pthread_spin_trylock_nid_no_patch(PthreadSpinlockPrivate** lock) {
    if (!lock) return PosixThread::GUEST_EINVAL;
    PthreadSpinlockPrivate* spinlock = nullptr;
    if (!GuestCopyIn_nid_no_patch(&spinlock, lock, sizeof(spinlock))) return PosixThread::GUEST_EFAULT;
    if (!spinlock) return PosixThread::GUEST_EINVAL;
    return tryAcquire(spinlock) ? 0 : GUEST_EBUSY;
}
int APS5_VABI pthread_spin_trylock_nid_postfix(PthreadSpinlockPrivate** lock) {
    return pthread_spin_trylock_nid_no_patch(lock);
}

int APS5_VABI pthread_spin_lock_nid_no_patch(PthreadSpinlockPrivate** lock) {
    if (!lock) return PosixThread::GUEST_EINVAL;
    PthreadSpinlockPrivate* spinlock = nullptr;
    if (!GuestCopyIn_nid_no_patch(&spinlock, lock, sizeof(spinlock))) return PosixThread::GUEST_EFAULT;
    if (!spinlock) return PosixThread::GUEST_EINVAL;
    if (spinlock->owner.load(std::memory_order_relaxed) == std::this_thread::get_id())
        throw std::runtime_error("pthread_spin_lock: the calling thread already holds the lock and would spin forever");
    int count = SPIN_COUNT;
    while (!tryAcquire(spinlock)) {
        while (spinlock->owner.load(std::memory_order_relaxed) != std::thread::id{}) {
            if (--count <= 0) {
                count = SPIN_COUNT;
                std::this_thread::yield();
            }
        }
    }
    return 0;
}
int APS5_VABI pthread_spin_lock_nid_postfix(PthreadSpinlockPrivate** lock) {
    return pthread_spin_lock_nid_no_patch(lock);
}

int APS5_VABI pthread_spin_unlock_nid_no_patch(PthreadSpinlockPrivate** lock) {
    if (!lock) return PosixThread::GUEST_EINVAL;
    PthreadSpinlockPrivate* spinlock = nullptr;
    if (!GuestCopyIn_nid_no_patch(&spinlock, lock, sizeof(spinlock))) return PosixThread::GUEST_EFAULT;
    if (!spinlock) return PosixThread::GUEST_EINVAL;
    auto owner = std::this_thread::get_id();
    if (!spinlock->owner.compare_exchange_strong(owner, std::thread::id{}, std::memory_order_release, std::memory_order_relaxed))
        return GUEST_EPERM;
    return 0;
}
int APS5_VABI pthread_spin_unlock_nid_postfix(PthreadSpinlockPrivate** lock) {
    return pthread_spin_unlock_nid_no_patch(lock);
}


}
