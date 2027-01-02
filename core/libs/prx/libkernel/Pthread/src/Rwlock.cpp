#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Rwlock.hpp"
#include "../include/Pthread.hpp"
#include "../include/Rwlock.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <limits>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#if defined(__linux__) || defined(__APPLE__)
#include <unistd.h>
#endif

static constexpr int SCE_OK = 0;
static constexpr int SCE_KERNEL_ERROR_EPERM = 0x80020001;
static constexpr int SCE_KERNEL_ERROR_ENOMEM = 0x8002000C;
static constexpr int SCE_KERNEL_ERROR_EDEADLK = 0x8002000B;
static constexpr int SCE_KERNEL_ERROR_EFAULT = 0x8002000E;
static constexpr int SCE_KERNEL_ERROR_EBUSY = 0x80020010;
static constexpr int SCE_KERNEL_ERROR_ETIMEDOUT = 0x8002003C;
static constexpr int SCE_KERNEL_ERROR_EINVAL = 0x80020016;
static constexpr int SCE_KERNEL_ERROR_EAGAIN = 0x80020023;
static constexpr int FIRST_STORED_RWLOCK_TYPE = 1;
static constexpr int LAST_STORED_RWLOCK_TYPE = 2;
static constexpr int DEFAULT_RWLOCK_TYPE = 1;
static constexpr int POSIX_EFAULT = 14;
static constexpr int POSIX_EINVAL = 22;
static constexpr int POSIX_EAGAIN = 35;
static constexpr std::size_t MAX_OBJECT_NAME_BYTES = 32;

static constexpr std::uint32_t RwlockWriteBit = 0x80000000u;
static constexpr std::uint32_t RwlockWaiterBit = 0x40000000u;
static constexpr std::uint32_t RwlockReaderMask = 0x3fffffffu;
static constexpr std::uint32_t WaitingWriterMask = 0x0000ffffu;
static constexpr std::uint32_t WaitingReaderMask = 0x0000ffffu;

static PthreadRwlockPrivate* const DestroyedRwlock = reinterpret_cast<PthreadRwlockPrivate*>(std::uintptr_t{1});

static bool ProbeRwlockSlot(const PthreadRwlock* rwlock, PthreadRwlock* value = nullptr) {
    PthreadRwlock probe = nullptr;
#ifdef _WIN32
    if (!GuestArena::GuestArenaCopyGuarded_nid_no_patch(reinterpret_cast<std::uintptr_t>(rwlock), &probe, sizeof(probe)))
        return false;
#elif defined(__linux__) || defined(__APPLE__)
    const auto copyIn = [&] { return GuestCopyInUnsynced_nid_no_patch(&probe, rwlock, sizeof(probe)); };
    if (!copyIn()) {
        const auto first = reinterpret_cast<std::uintptr_t>(rwlock);
        if (first == 0 || sizeof(probe) - 1 > std::numeric_limits<std::uintptr_t>::max() - first)
            return false;
        const auto last = first + sizeof(probe) - 1;
        static const std::uintptr_t pageMask = [] {
            const long pageBytes = sysconf(_SC_PAGESIZE);
            const auto page = pageBytes > 0 ? static_cast<std::uintptr_t>(pageBytes) : std::uintptr_t{4096};
            return ~(page - 1);
        }();
        bool copied = false;
        for (int attempt = 0; attempt < 2 && !copied; ++attempt) {
            bool resolved = GuestWriteWatch::GuestWriteWatchHandleFault_nid_postfix(first, false);
            if ((last & pageMask) != (first & pageMask))
                resolved = GuestWriteWatch::GuestWriteWatchHandleFault_nid_postfix(last, false) || resolved;
            if (!resolved)
                return false;
            copied = copyIn();
        }
        if (!copied)
            return false;
    }
#else
    if (!GuestCopyInUnsynced_nid_no_patch(&probe, rwlock, sizeof(probe)))
        return false;
#endif
    if (value)
        *value = probe;
    return true;
}

PthreadRwlock RwlockOperations::LoadSlot(PthreadRwlock* rwlock, const char* funcName) {
    const int savedErrno = errno;
    const bool readable = ProbeRwlockSlot(rwlock);
    errno = savedErrno;
    if (!readable) GuestFault_nid_no_patch(funcName);
    return std::atomic_ref<PthreadRwlock>(*rwlock).load(std::memory_order_acquire);
}

bool RwlockOperations::InitializeSlot(PthreadRwlock* rwlock, const char* funcName) {
    const int savedErrno = errno;
    PthreadRwlock current = LoadSlot(rwlock, funcName);
    std::atomic_ref<PthreadRwlock> slot(*rwlock);
    if (current == nullptr) {
        if (!GuestWritable_nid_no_patch(rwlock, sizeof(*rwlock))) {
            errno = savedErrno;
            return false;
        }
        auto* created = new PthreadRwlockPrivate();
        if (!slot.compare_exchange_strong(current, created, std::memory_order_acq_rel, std::memory_order_acquire))
            delete created;
    }
    errno = savedErrno;
    return true;
}

static PthreadRwlockPrivate* RequireRwlock(PthreadRwlock* rwlock, const char* funcName, int* error = nullptr) {
    if (error) *error = 0;
    if (!rwlock) throw std::runtime_error(std::string(funcName) + ": null rwlock");
    if (!RwlockOperations::InitializeSlot(rwlock, funcName)) {
        if (error) *error = SCE_KERNEL_ERROR_EFAULT;
        return nullptr;
    }
    std::atomic_ref<PthreadRwlock> slot(*rwlock);
    const PthreadRwlock current = slot.load(std::memory_order_acquire);
    return current == DestroyedRwlock ? nullptr : current;
}

static bool OwnsWrite(const PthreadRwlockPrivate* lock) {
    return lock->_writer.load(std::memory_order_acquire) == std::this_thread::get_id();
}

static thread_local int readLocksHeld = 0;

static std::uint32_t WaitingWriters(const PthreadRwlockPrivate* lock) {
    return static_cast<std::uint32_t>(lock->_waitingWriters) & WaitingWriterMask;
}

static std::uint32_t WaitingReaders(const PthreadRwlockPrivate* lock) {
    return static_cast<std::uint32_t>(lock->_waitingWriters) >> 16u;
}

static bool AtReaderLimit(const PthreadRwlockPrivate* lock) {
    const auto state = static_cast<std::uint32_t>(lock->_readers.load(std::memory_order_acquire));
    return (state & RwlockWriteBit) == 0 && (state & RwlockReaderMask) == RwlockReaderMask;
}

static bool AdjustWaitingWriters(PthreadRwlockPrivate* lock, int delta) {
    const auto waiters = static_cast<std::uint32_t>(lock->_waitingWriters);
    const auto writers = waiters & WaitingWriterMask;
    if (delta > 0 && writers == WaitingWriterMask) return false;
    const auto next = (writers + static_cast<std::uint32_t>(delta)) & WaitingWriterMask;
    lock->_waitingWriters = static_cast<int>((waiters & ~WaitingWriterMask) | next);
    return true;
}

static bool AdjustWaitingReaders(PthreadRwlockPrivate* lock, int delta) {
    const auto waiters = static_cast<std::uint32_t>(lock->_waitingWriters);
    const auto readers = (waiters >> 16u) & WaitingReaderMask;
    if (delta > 0 && readers == WaitingReaderMask) return false;
    const auto next = (readers + static_cast<std::uint32_t>(delta)) & WaitingReaderMask;
    lock->_waitingWriters = static_cast<int>((waiters & WaitingWriterMask) | (next << 16u));
    return true;
}

static void SetWaiterBit(PthreadRwlockPrivate* lock) {
    lock->_readers.fetch_or(static_cast<int>(RwlockWaiterBit), std::memory_order_acq_rel);
}

static void ClearWaiterBitIfEmpty(PthreadRwlockPrivate* lock) {
    if (lock->_waitingWriters == 0) lock->_readers.fetch_and(static_cast<int>(~RwlockWaiterBit), std::memory_order_acq_rel);
}

static bool TryAcquireReadFast(PthreadRwlockPrivate* lock, bool allowUnderWaiter) {
    auto state = static_cast<std::uint32_t>(lock->_readers.load(std::memory_order_acquire));
    const std::uint32_t blockMask = allowUnderWaiter ? RwlockWriteBit : (RwlockWriteBit | RwlockWaiterBit);
    while ((state & blockMask) == 0 && (state & RwlockReaderMask) < RwlockReaderMask) {
        int expected = static_cast<int>(state);
        if (lock->_readers.compare_exchange_weak(expected, static_cast<int>(state + 1u), std::memory_order_acquire, std::memory_order_acquire)) {
            ++readLocksHeld;
            return true;
        }
        state = static_cast<std::uint32_t>(expected);
    }
    return false;
}

static bool TryAcquireWriteFast(PthreadRwlockPrivate* lock) {
    int expected = 0;
    if (!lock->_readers.compare_exchange_strong(expected, static_cast<int>(RwlockWriteBit), std::memory_order_acquire, std::memory_order_relaxed)) return false;
    lock->_writer.store(std::this_thread::get_id(), std::memory_order_release);
    return true;
}

static bool TryAcquireReadLocked(PthreadRwlockPrivate* lock) {
    auto state = static_cast<std::uint32_t>(lock->_readers.load(std::memory_order_acquire));
    while ((state & RwlockWriteBit) == 0 && (WaitingWriters(lock) == 0 || readLocksHeld != 0) && (state & RwlockReaderMask) < RwlockReaderMask) {
        int expected = static_cast<int>(state);
        if (lock->_readers.compare_exchange_weak(expected, static_cast<int>(state + 1u), std::memory_order_acquire, std::memory_order_acquire)) {
            ++readLocksHeld;
            return true;
        }
        state = static_cast<std::uint32_t>(expected);
    }
    return false;
}

static bool TryAcquireWriteLocked(PthreadRwlockPrivate* lock) {
    auto state = static_cast<std::uint32_t>(lock->_readers.load(std::memory_order_acquire));
    while ((state & (RwlockWriteBit | RwlockReaderMask)) == 0) {
        int expected = static_cast<int>(state);
        if (lock->_readers.compare_exchange_weak(expected, static_cast<int>(state | RwlockWriteBit), std::memory_order_acquire, std::memory_order_acquire)) {
            lock->_writer.store(std::this_thread::get_id(), std::memory_order_release);
            return true;
        }
        state = static_cast<std::uint32_t>(expected);
    }
    return false;
}

struct WaitStateLock {
    std::mutex& mutex;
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
    }
};

struct RwlockWaiterExit {
    PthreadRwlockPrivate* lock;
    bool (*adjustWaiting)(PthreadRwlockPrivate*, int);
};

static void LeaveWait(PthreadRwlockPrivate* lock, bool (*adjustWaiting)(PthreadRwlockPrivate*, int)) {
    adjustWaiting(lock, -1);
    ClearWaiterBitIfEmpty(lock);
}

static void WakeReadersWithoutWriters(PthreadRwlockPrivate* lock) {
    if (WaitingWriters(lock) == 0 && WaitingReaders(lock) != 0) lock->_changed.NotifyAll();
}

static void ReleaseRwlockWaiterOnThreadExit(void* raw) {
    const auto* context = static_cast<RwlockWaiterExit*>(raw);
    std::lock_guard state(context->lock->_state);
    LeaveWait(context->lock, context->adjustWaiting);
    WakeReadersWithoutWriters(context->lock);
}

static bool WaitToAcquire(PthreadRwlockPrivate* lock, std::unique_lock<WaitStateLock>& state, bool (*tryAcquire)(PthreadRwlockPrivate*), bool (*adjustWaiting)(PthreadRwlockPrivate*, int), std::optional<std::uint64_t> deadlineNanos) {
    SetWaiterBit(lock);
    RwlockWaiterExit exitContext{lock, adjustWaiting};
    TimedWait::ThreadExitCleanup exitCleanup;
    exitCleanup.Register(ReleaseRwlockWaiterOnThreadExit, &exitContext);
    bool acquired = true;
    if (deadlineNanos) acquired = lock->_changed.WaitUntil(state, *deadlineNanos, [&] { return tryAcquire(lock); });
    else lock->_changed.Wait(state, [&] { return tryAcquire(lock); });
    exitCleanup.Unregister();
    LeaveWait(lock, adjustWaiting);
    return acquired;
}

bool RwlockOperations::LoadAttribute(const PthreadRwlockattr* attr, PthreadRwlockattr& handle) {
    return GuestCopyIn_nid_no_patch(&handle, attr, sizeof(handle));
}

int RwlockOperations::ReadLockUntil(PthreadRwlock* rwlock, std::uint64_t deadlineNanos) {
    int error = 0;
    auto* lock = RequireRwlock(rwlock, "scePthreadRwlockTimedrdlock", &error);
    if (!lock) return error ? error : SCE_KERNEL_ERROR_EINVAL;
    if (TryAcquireReadFast(lock, readLocksHeld != 0)) return SCE_OK;
    if (OwnsWrite(lock)) {
        TimedWait::SleepUntil(deadlineNanos);
        return SCE_KERNEL_ERROR_ETIMEDOUT;
    }
    WaitStateLock stateLock{lock->_state};
    std::unique_lock state(stateLock);
    if (TryAcquireReadLocked(lock)) return SCE_OK;
    if (AtReaderLimit(lock)) return SCE_KERNEL_ERROR_EAGAIN;
    if (!AdjustWaitingReaders(lock, 1)) return SCE_KERNEL_ERROR_EAGAIN;
    const bool acquired = WaitToAcquire(lock, state, TryAcquireReadLocked, AdjustWaitingReaders, deadlineNanos);
    return acquired ? SCE_OK : SCE_KERNEL_ERROR_ETIMEDOUT;
}

int RwlockOperations::WriteLockUntil(PthreadRwlock* rwlock, std::uint64_t deadlineNanos) {
    int error = 0;
    auto* lock = RequireRwlock(rwlock, "scePthreadRwlockTimedwrlock", &error);
    if (!lock) return error ? error : SCE_KERNEL_ERROR_EINVAL;
    if (TryAcquireWriteFast(lock)) return SCE_OK;
    if (OwnsWrite(lock)) {
        TimedWait::SleepUntil(deadlineNanos);
        return SCE_KERNEL_ERROR_ETIMEDOUT;
    }
    WaitStateLock stateLock{lock->_state};
    std::unique_lock state(stateLock);
    if (TryAcquireWriteLocked(lock)) return SCE_OK;
    if (!AdjustWaitingWriters(lock, 1)) return SCE_KERNEL_ERROR_EAGAIN;
    const bool acquired = WaitToAcquire(lock, state, TryAcquireWriteLocked, AdjustWaitingWriters, deadlineNanos);
    if (acquired) return SCE_OK;
    WakeReadersWithoutWriters(lock);
    return SCE_KERNEL_ERROR_ETIMEDOUT;
}

extern "C" {

int APS5_VABI scePthreadRwlockDestroy(PthreadRwlock* rwlock) {
    if (!rwlock) throw std::runtime_error("scePthreadRwlockDestroy: null rwlock");
    PthreadRwlock probed = nullptr;
    const int savedErrno = errno;
    const bool readable = GuestCopyIn_nid_no_patch(&probed, rwlock, sizeof(probed));
    const bool usable = readable && (probed == nullptr || GuestCopyOut_nid_no_patch(rwlock, &probed, sizeof(probed)));
    errno = savedErrno;
    if (!usable) return SCE_KERNEL_ERROR_EFAULT;
    std::atomic_ref<PthreadRwlock> slot(*rwlock);
    PthreadRwlock lock = slot.load(std::memory_order_acquire);
    do {
        if (lock == nullptr) return SCE_OK;
        if (lock == DestroyedRwlock) return SCE_KERNEL_ERROR_EINVAL;
    } while (!slot.compare_exchange_weak(lock, DestroyedRwlock, std::memory_order_acq_rel, std::memory_order_acquire));
    bool idle = false;
    {
        std::lock_guard state(lock->_state);
        idle = lock->_writer.load(std::memory_order_acquire) == std::thread::id{} &&
            lock->_readers.load(std::memory_order_acquire) == 0 &&
            lock->_waitingWriters == 0;
    }
    if (idle) delete lock;
    return SCE_OK;
}

int APS5_VABI scePthreadRwlockInit(PthreadRwlock* rwlock, const PthreadRwlockattr* attr, const char* name) {
    (void)attr;
    (void)name;
    if (!rwlock) throw std::runtime_error("scePthreadRwlockInit: null rwlock");
    auto* p = new (std::nothrow) PthreadRwlockPrivate();
    if (!p) return SCE_KERNEL_ERROR_ENOMEM;
    if (!GuestCopyOut_nid_no_patch(rwlock, &p, sizeof(p))) {
        delete p;
        return SCE_KERNEL_ERROR_EFAULT;
    }
    return SCE_OK;
}

int APS5_VABI scePthreadRwlockRdlock(PthreadRwlock* rwlock) {
    int error = 0;
    auto* lock = RequireRwlock(rwlock, __func__, &error);
    if (!lock) return error ? error : SCE_KERNEL_ERROR_EINVAL;
    if (TryAcquireReadFast(lock, readLocksHeld != 0)) return SCE_OK;
    if (OwnsWrite(lock)) return SCE_KERNEL_ERROR_EDEADLK;
    WaitStateLock stateLock{lock->_state};
    std::unique_lock state(stateLock);
    if (TryAcquireReadLocked(lock)) return SCE_OK;
    if (AtReaderLimit(lock)) return SCE_KERNEL_ERROR_EAGAIN;
    if (!AdjustWaitingReaders(lock, 1)) return SCE_KERNEL_ERROR_EAGAIN;
    WaitToAcquire(lock, state, TryAcquireReadLocked, AdjustWaitingReaders, std::nullopt);
    return SCE_OK;
}

int APS5_VABI scePthreadRwlockTryrdlock(PthreadRwlock* rwlock) {
    int error = 0;
    auto* lock = RequireRwlock(rwlock, __func__, &error);
    if (!lock) return error ? error : SCE_KERNEL_ERROR_EINVAL;
    if (TryAcquireReadFast(lock, readLocksHeld != 0)) return SCE_OK;
    if (OwnsWrite(lock)) return SCE_KERNEL_ERROR_EBUSY;
    std::lock_guard state(lock->_state);
    if (TryAcquireReadLocked(lock)) return SCE_OK;
    return AtReaderLimit(lock) ? SCE_KERNEL_ERROR_EAGAIN : SCE_KERNEL_ERROR_EBUSY;
}

int APS5_VABI scePthreadRwlockTimedrdlock(PthreadRwlock* rwlock, KernelUseconds usec) {
    return RwlockOperations::ReadLockUntil(rwlock, TimedWait::DeadlineNanos(usec));
}

int APS5_VABI scePthreadRwlockWrlock(PthreadRwlock* rwlock) {
    int error = 0;
    auto* lock = RequireRwlock(rwlock, __func__, &error);
    if (!lock) return error ? error : SCE_KERNEL_ERROR_EINVAL;
    if (TryAcquireWriteFast(lock)) return SCE_OK;
    if (OwnsWrite(lock)) return SCE_KERNEL_ERROR_EDEADLK;
    WaitStateLock stateLock{lock->_state};
    std::unique_lock state(stateLock);
    if (TryAcquireWriteLocked(lock)) return SCE_OK;
    if (!AdjustWaitingWriters(lock, 1)) return SCE_KERNEL_ERROR_EAGAIN;
    WaitToAcquire(lock, state, TryAcquireWriteLocked, AdjustWaitingWriters, std::nullopt);
    return SCE_OK;
}

int APS5_VABI scePthreadRwlockTrywrlock(PthreadRwlock* rwlock) {
    int error = 0;
    auto* lock = RequireRwlock(rwlock, __func__, &error);
    if (!lock) return error ? error : SCE_KERNEL_ERROR_EINVAL;
    if (TryAcquireWriteFast(lock)) return SCE_OK;
    if (OwnsWrite(lock)) return SCE_KERNEL_ERROR_EBUSY;
    std::lock_guard state(lock->_state);
    return TryAcquireWriteLocked(lock) ? SCE_OK : SCE_KERNEL_ERROR_EBUSY;
}

int APS5_VABI scePthreadRwlockTimedwrlock(PthreadRwlock* rwlock, KernelUseconds usec) {
    return RwlockOperations::WriteLockUntil(rwlock, TimedWait::DeadlineNanos(usec));
}

int APS5_VABI scePthreadRwlockUnlock(PthreadRwlock* rwlock) {
    if (!rwlock) throw std::runtime_error(std::string(__func__) + ": null rwlock");
    auto* lock = RwlockOperations::LoadSlot(rwlock, __func__);
    if (!lock || lock == DestroyedRwlock) return SCE_KERNEL_ERROR_EINVAL;
    auto state = static_cast<std::uint32_t>(lock->_readers.load(std::memory_order_acquire));
    if ((state & RwlockWriteBit) != 0) {
        if (!OwnsWrite(lock)) return SCE_KERNEL_ERROR_EPERM;
        lock->_writer.store(std::thread::id{}, std::memory_order_release);
        if (state == RwlockWriteBit) {
            int expected = static_cast<int>(RwlockWriteBit);
            if (lock->_readers.compare_exchange_strong(expected, 0, std::memory_order_release, std::memory_order_acquire)) return SCE_OK;
        }
        std::unique_lock lockState(lock->_state);
        lock->_readers.fetch_and(static_cast<int>(~RwlockWriteBit), std::memory_order_release);
        lock->_changed.NotifyAll();
        return SCE_OK;
    }
    while ((state & RwlockWriteBit) == 0 && (state & RwlockReaderMask) != 0) {
        if ((state & RwlockWaiterBit) != 0 && ((state & RwlockReaderMask) == 1u || (state & RwlockReaderMask) == RwlockReaderMask)) break;
        int expected = static_cast<int>(state);
        if (lock->_readers.compare_exchange_weak(expected, static_cast<int>(state - 1u), std::memory_order_acq_rel, std::memory_order_acquire)) {
            if (readLocksHeld != 0) --readLocksHeld;
            return SCE_OK;
        }
        state = static_cast<std::uint32_t>(expected);
    }
    if ((state & RwlockWriteBit) != 0 || (state & RwlockReaderMask) == 0) return SCE_KERNEL_ERROR_EPERM;
    std::unique_lock lockState(lock->_state);
    state = static_cast<std::uint32_t>(lock->_readers.load(std::memory_order_acquire));
    for (;;) {
        if ((state & RwlockWriteBit) != 0 || (state & RwlockReaderMask) == 0) return SCE_KERNEL_ERROR_EPERM;
        int expected = static_cast<int>(state);
        if (lock->_readers.compare_exchange_weak(expected, static_cast<int>(state - 1u), std::memory_order_acq_rel, std::memory_order_acquire)) {
            if (readLocksHeld != 0) --readLocksHeld;
            const auto prevReaders = state & RwlockReaderMask;
            if (prevReaders == 1u || prevReaders == RwlockReaderMask) lock->_changed.NotifyAll();
            return SCE_OK;
        }
        state = static_cast<std::uint32_t>(expected);
    }
}

int APS5_VABI scePthreadRwlockattrDestroy(PthreadRwlockattr* attr) {
    if (!attr) throw std::runtime_error("scePthreadRwlockattrDestroy: null attr");
    PthreadRwlockattr handle = nullptr;
    if (!RwlockOperations::LoadAttribute(attr, handle)) return SCE_KERNEL_ERROR_EFAULT;
    if (!handle) throw std::runtime_error("scePthreadRwlockattrDestroy: null attr");
    if (handle == DESTROYED_RWLOCKATTR) throw std::runtime_error("scePthreadRwlockattrDestroy: destroyed attr");
    const PthreadRwlockattr cleared = nullptr;
    if (!GuestCopyOut_nid_no_patch(attr, &cleared, sizeof(cleared))) return SCE_KERNEL_ERROR_EFAULT;
    delete handle;
    return SCE_OK;
}

int APS5_VABI scePthreadRwlockattrInit(PthreadRwlockattr* attr) {
    if (!attr) throw std::runtime_error("scePthreadRwlockattrInit: null attr");
    auto* p = new (std::nothrow) PthreadRwlockattrPrivate{DEFAULT_RWLOCK_TYPE};
    if (!p) return SCE_KERNEL_ERROR_ENOMEM;
    if (!GuestCopyOut_nid_no_patch(attr, &p, sizeof(p))) {
        delete p;
        return SCE_KERNEL_ERROR_EFAULT;
    }
    return SCE_OK;
}

int APS5_VABI scePthreadRwlockattrSettype(PthreadRwlockattr* attr, int type) {
    if (!attr) return SCE_KERNEL_ERROR_EINVAL;
    PthreadRwlockattr handle = nullptr;
    if (!RwlockOperations::LoadAttribute(attr, handle)) return SCE_KERNEL_ERROR_EFAULT;
    if (!handle || handle == DESTROYED_RWLOCKATTR || type < FIRST_STORED_RWLOCK_TYPE || type > LAST_STORED_RWLOCK_TYPE) return SCE_KERNEL_ERROR_EINVAL;
    handle->type = type;
    return SCE_OK;
}

int APS5_VABI pthread_rwlock_setname_np_nid_postfix(PthreadRwlock* rwlock, const char* name) {
    if (!rwlock) throw std::runtime_error("pthread_rwlock_setname_np: null rwlock");
    PthreadRwlock probe = nullptr;
    if (!GuestCopyIn_nid_no_patch(&probe, rwlock, sizeof(probe))) return POSIX_EFAULT;
    PthreadRwlock current = std::atomic_ref<PthreadRwlock>(*rwlock).load(std::memory_order_acquire);
    if (current == nullptr) throw std::runtime_error("pthread_rwlock_setname_np: statically initialized rwlock");
    if (current == DestroyedRwlock) throw std::runtime_error("pthread_rwlock_setname_np: destroyed rwlock");
    std::lock_guard state(current->_state);
    if (current->_named) return POSIX_EAGAIN;
    if (!name) return POSIX_EINVAL;
    std::string copy;
    if (const int error = CopyGuestString_nid_no_patch(name, MAX_OBJECT_NAME_BYTES, copy)) return error;
    current->_name = std::move(copy);
    current->_named = true;
    return SCE_OK;
}

}
