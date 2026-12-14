#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Rwlock.hpp"
#include "../include/Pthread.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <climits>
#include <cstdint>
#include <limits>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <thread>
#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#endif
#ifdef __linux__
#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace {

constexpr int SCE_OK = 0;
constexpr int SCE_KERNEL_ERROR_EPERM = 0x80020001;
constexpr int SCE_KERNEL_ERROR_ENOMEM = 0x8002000C;
constexpr int SCE_KERNEL_ERROR_EDEADLK = 0x8002000B;
constexpr int SCE_KERNEL_ERROR_EFAULT = 0x8002000E;
constexpr int SCE_KERNEL_ERROR_EBUSY = 0x80020010;
constexpr int SCE_KERNEL_ERROR_EAGAIN = 0x80020023;
constexpr int SCE_KERNEL_ERROR_ETIMEDOUT = 0x8002003C;
constexpr int SCE_KERNEL_ERROR_EINVAL = 0x80020016;
constexpr int FIRST_STORED_RWLOCK_TYPE = 1;
constexpr int LAST_STORED_RWLOCK_TYPE = 2;
constexpr int POSIX_EFAULT = 14;
constexpr int POSIX_EINVAL = 22;
constexpr int POSIX_EAGAIN = 35;
constexpr std::size_t MAX_OBJECT_NAME_BYTES = 32;

constexpr std::uint64_t WRITER_BIT = PthreadRwlockPrivate::WRITER_BIT;
constexpr std::uint64_t RBIAS_BIT = PthreadRwlockPrivate::RBIAS_BIT;
constexpr std::uint64_t REVOKING_BIT = PthreadRwlockPrivate::REVOKING_BIT;
constexpr std::uint64_t READER_ONE = PthreadRwlockPrivate::READER_ONE;
constexpr std::uint64_t READER_MASK = PthreadRwlockPrivate::READER_MASK;
constexpr std::uint64_t WWAIT_ONE = PthreadRwlockPrivate::WWAIT_ONE;
constexpr std::uint64_t WWAIT_MASK = PthreadRwlockPrivate::WWAIT_MASK;
constexpr std::uint64_t RWAIT_ONE = PthreadRwlockPrivate::RWAIT_ONE;
constexpr std::uint64_t RWAIT_MASK = PthreadRwlockPrivate::RWAIT_MASK;
constexpr std::uint64_t WAKER_ONE = PthreadRwlockPrivate::WAKER_ONE;
constexpr std::uint64_t WAKER_MASK = PthreadRwlockPrivate::WAKER_MASK;
constexpr std::uint64_t DRAINING_BIT = PthreadRwlockPrivate::DRAINING_BIT;
constexpr std::uint64_t WRITER_BLOCK_MASK = WRITER_BIT | DRAINING_BIT | READER_MASK;
constexpr std::uint64_t ACTIVE_MASK = WRITER_BIT | DRAINING_BIT | READER_MASK | WWAIT_MASK | RWAIT_MASK;
constexpr std::uint64_t LIVE_MASK = ACTIVE_MASK | WAKER_MASK;
static_assert((WRITER_BIT | RBIAS_BIT | REVOKING_BIT | READER_MASK | WWAIT_MASK | RWAIT_MASK | WAKER_MASK | DRAINING_BIT) == ~0ULL);
static_assert((WRITER_BIT & (RBIAS_BIT | REVOKING_BIT | READER_MASK | WWAIT_MASK | RWAIT_MASK | WAKER_MASK | DRAINING_BIT)) == 0);
static_assert((READER_MASK & (WWAIT_MASK | RWAIT_MASK | WAKER_MASK | DRAINING_BIT)) == 0);
static_assert((WWAIT_MASK & (RWAIT_MASK | WAKER_MASK | DRAINING_BIT)) == 0);
static_assert((RWAIT_MASK & (WAKER_MASK | DRAINING_BIT)) == 0);
static_assert((WAKER_MASK & DRAINING_BIT) == 0);

constexpr std::size_t VRT_SLOTS = 64;
constexpr std::size_t VRT_MASK = VRT_SLOTS - 1;
constexpr std::size_t VRT_STRIDE = 19;
constexpr std::size_t DRAIN_BUCKETS = 32;
constexpr std::size_t DRAIN_BUCKET_MASK = DRAIN_BUCKETS - 1;
constexpr unsigned SPIN_ROUNDS = 5;
constexpr unsigned SPIN_MAX_PAUSES = 8;
constexpr unsigned DRAIN_SPIN_PAUSES = 32;
constexpr std::uint32_t BIAS_COOLDOWN_AFTER_WRITE = 32;

PthreadRwlockPrivate* const DestroyedRwlock = reinterpret_cast<PthreadRwlockPrivate*>(std::uintptr_t{1});

struct alignas(64) VrtSlot {
    std::atomic<std::uintptr_t> owner{0};
};

constexpr std::uintptr_t VRT_PROBING_BIT = 1;
static_assert(alignof(PthreadRwlockPrivate) >= 2);

inline std::uintptr_t VrtCommitted(const PthreadRwlockPrivate* lock) noexcept {
    return reinterpret_cast<std::uintptr_t>(lock);
}

inline std::uintptr_t VrtProbing(const PthreadRwlockPrivate* lock) noexcept {
    return reinterpret_cast<std::uintptr_t>(lock) | VRT_PROBING_BIT;
}

inline bool VrtMatchesLock(std::uintptr_t entry, const PthreadRwlockPrivate* lock) noexcept {
    return (entry & ~VRT_PROBING_BIT) == reinterpret_cast<std::uintptr_t>(lock);
}

struct alignas(64) DrainBucket {
#ifdef __linux__
    std::atomic<std::uint32_t> wake{0};
#else
    std::mutex mutex;
    TimedWait::Condition changed;
#endif
};

std::array<VrtSlot, VRT_SLOTS> g_vrt{};
std::atomic<std::uint64_t> g_usedVrtMask{0};
std::atomic<std::uint64_t> g_nextThreadId{1};
std::atomic<std::uint32_t> g_drainingCount{0};

struct ThreadRwlockState {
    std::uint64_t tid = 0;
    std::atomic<std::uintptr_t>* vrtSlot = nullptr;
    std::uint32_t readLocksHeld = 0;
    std::uint32_t unbiasedReads = 0;
};

[[gnu::noinline]] void InitLocalState(ThreadRwlockState& state) noexcept {
    const std::uint64_t id = g_nextThreadId.fetch_add(1, std::memory_order_relaxed);
    const std::size_t slotIndex = static_cast<std::size_t>((id * VRT_STRIDE) & VRT_MASK);
    state.tid = id;
    state.vrtSlot = &g_vrt[slotIndex].owner;
    g_usedVrtMask.fetch_or(1ULL << slotIndex, std::memory_order_seq_cst);
}

inline ThreadRwlockState& LocalState() noexcept {
    static thread_local ThreadRwlockState state{};
    if (state.tid == 0) [[unlikely]] {
        InitLocalState(state);
    }
    return state;
}

inline bool HoldsAnyReadLock(const ThreadRwlockState& tls) noexcept {
    return tls.readLocksHeld != 0;
}

inline bool ReaderMayEnter(std::uint64_t s, const ThreadRwlockState& tls) noexcept {
    return (s & WRITER_BIT) == 0 && ((s & (WWAIT_MASK | DRAINING_BIT)) == 0 || HoldsAnyReadLock(tls));
}

DrainBucket& DrainBucketFor(const void* lock) noexcept {
    static std::array<DrainBucket, DRAIN_BUCKETS> buckets{};
    const auto h = (reinterpret_cast<std::uintptr_t>(lock) * 0x9E3779B97F4A7C15ULL) >> 59;
    return buckets[static_cast<std::size_t>(h & DRAIN_BUCKET_MASK)];
}

inline void SpinPause() noexcept {
#if defined(__x86_64__) || defined(_M_X64)
    _mm_pause();
#endif
}

inline bool MultiCoreHost() noexcept {
    static const bool multiCore = std::thread::hardware_concurrency() > 1;
    return multiCore;
}

[[gnu::noinline]] PthreadRwlockPrivate* RequireRwlockSlow(PthreadRwlock* rwlock, const char* funcName) {
    if (!rwlock) throw std::runtime_error(std::string(funcName) + ": null rwlock");
    std::atomic_ref<PthreadRwlock> slot(*rwlock);
    PthreadRwlock current = slot.load(std::memory_order_acquire);
    if (current == nullptr) {
        auto* created = new PthreadRwlockPrivate();
        if (slot.compare_exchange_strong(current, created, std::memory_order_acq_rel, std::memory_order_acquire))
            current = created;
        else
            delete created;
    }
    return current == DestroyedRwlock ? nullptr : current;
}

inline PthreadRwlockPrivate* RequireRwlock(PthreadRwlock* rwlock, const char* funcName) {
    if (rwlock != nullptr) [[likely]] {
        const PthreadRwlock current = std::atomic_ref<PthreadRwlock>(*rwlock).load(std::memory_order_acquire);
        if (reinterpret_cast<std::uintptr_t>(current) > std::uintptr_t{1}) [[likely]] {
            return current;
        }
    }
    return RequireRwlockSlow(rwlock, funcName);
}

inline bool OwnsWrite(const PthreadRwlockPrivate* lock, std::uint64_t tid) noexcept {
    return lock->_writer.load(std::memory_order_acquire) == tid;
}

inline void BumpBiasCooldown(PthreadRwlockPrivate* lock) noexcept {
    if (lock->_biasCooldown.load(std::memory_order_relaxed) < BIAS_COOLDOWN_AFTER_WRITE) {
        lock->_biasCooldown.store(BIAS_COOLDOWN_AFTER_WRITE, std::memory_order_relaxed);
    }
}

#ifdef __linux__
static_assert(sizeof(std::atomic<std::uint32_t>) == sizeof(std::uint32_t) &&
              alignof(std::atomic<std::uint32_t>) == alignof(std::uint32_t));

bool FutexWait(std::atomic<std::uint32_t>& word, std::uint32_t expected, const std::uint64_t* deadlineNanos) noexcept {
    const int savedErrno = errno;
    for (;;) {
        long rc = 0;
        if (deadlineNanos == nullptr ||
            *deadlineNanos >= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
            rc = syscall(SYS_futex, reinterpret_cast<std::uint32_t*>(&word), FUTEX_WAIT_PRIVATE, expected, nullptr, nullptr, 0);
        } else {
            struct timespec ts{};
            ts.tv_sec = static_cast<time_t>(*deadlineNanos / 1000000000ULL);
            ts.tv_nsec = static_cast<long>(*deadlineNanos % 1000000000ULL);
            rc = syscall(SYS_futex, reinterpret_cast<std::uint32_t*>(&word), FUTEX_WAIT_BITSET_PRIVATE, expected, &ts, nullptr, FUTEX_BITSET_MATCH_ANY);
        }
        if (rc == 0) {
            errno = savedErrno;
            return true;
        }
        const int err = errno;
        if (err == EAGAIN) {
            errno = savedErrno;
            return true;
        }
        if (err == ETIMEDOUT) {
            errno = savedErrno;
            return false;
        }
        if (err == EINTR) {
            if (deadlineNanos != nullptr && TimedWait::NowNanos() >= *deadlineNanos) {
                errno = savedErrno;
                return false;
            }
            continue;
        }
        errno = savedErrno;
        return true;
    }
}

void FutexWake(std::atomic<std::uint32_t>& word, int count) noexcept {
    word.fetch_add(1, std::memory_order_seq_cst);
    const int savedErrno = errno;
    syscall(SYS_futex, reinterpret_cast<std::uint32_t*>(&word), FUTEX_WAKE_PRIVATE, count, nullptr, nullptr, 0);
    errno = savedErrno;
}

inline void WakeWriter(PthreadRwlockPrivate* lock) noexcept {
    FutexWake(lock->_writerWake, 1);
}

inline void WakeReaders(PthreadRwlockPrivate* lock) noexcept {
    FutexWake(lock->_readerWake, INT_MAX);
}
#else
inline void WakeWriter(PthreadRwlockPrivate* lock) noexcept {
    {
        std::lock_guard guard(lock->_waitMutex);
    }
    lock->_writerChanged.NotifyOne();
}

inline void WakeReaders(PthreadRwlockPrivate* lock) noexcept {
    {
        std::lock_guard guard(lock->_waitMutex);
    }
    lock->_readerChanged.NotifyAll();
}
#endif

[[gnu::noinline]] void WakeDrainBucket(const void* lock) noexcept {
    auto& bucket = DrainBucketFor(lock);
#ifdef __linux__
    FutexWake(bucket.wake, INT_MAX);
#else
    {
        std::lock_guard guard(bucket.mutex);
    }
    bucket.changed.NotifyAll();
#endif
}

[[gnu::noinline]] bool DrainBiasedReaders(const PthreadRwlockPrivate* lock, const std::uint64_t* deadlineNanos, bool tryOnly) noexcept {
    std::uint64_t mask = g_usedVrtMask.load(std::memory_order_seq_cst);
    bool registeredDrainer = false;
    struct DrainGuard {
        bool& active;
        ~DrainGuard() {
            if (active) g_drainingCount.fetch_sub(1, std::memory_order_seq_cst);
        }
    } guard{registeredDrainer};

    while (mask != 0) {
        const std::size_t i = static_cast<std::size_t>(std::countr_zero(mask));
        mask &= mask - 1;
        if (!VrtMatchesLock(g_vrt[i].owner.load(std::memory_order_seq_cst), lock)) [[likely]] continue;
        if (tryOnly) return false;
        if (deadlineNanos != nullptr && TimedWait::NowNanos() >= *deadlineNanos) return false;

        if (MultiCoreHost()) {
            for (unsigned spin = 0; spin < DRAIN_SPIN_PAUSES; ++spin) {
                if (!VrtMatchesLock(g_vrt[i].owner.load(std::memory_order_seq_cst), lock)) break;
                SpinPause();
            }
            if (!VrtMatchesLock(g_vrt[i].owner.load(std::memory_order_seq_cst), lock)) continue;
        }

        if (!registeredDrainer) {
            g_drainingCount.fetch_add(1, std::memory_order_seq_cst);
            registeredDrainer = true;
        }

        auto& bucket = DrainBucketFor(lock);
#ifdef __linux__
        while (VrtMatchesLock(g_vrt[i].owner.load(std::memory_order_seq_cst), lock)) {
            if (deadlineNanos != nullptr && TimedWait::NowNanos() >= *deadlineNanos) return false;
            const std::uint32_t gen = bucket.wake.load(std::memory_order_seq_cst);
            if (!VrtMatchesLock(g_vrt[i].owner.load(std::memory_order_seq_cst), lock)) break;
            if (!FutexWait(bucket.wake, gen, deadlineNanos)) {
                if (!VrtMatchesLock(g_vrt[i].owner.load(std::memory_order_seq_cst), lock)) break;
                return false;
            }
        }
#else
        std::unique_lock bucketLock(bucket.mutex);
        auto cleared = [&] {
            return !VrtMatchesLock(g_vrt[i].owner.load(std::memory_order_seq_cst), lock);
        };
        if (deadlineNanos == nullptr) {
            bucket.changed.Wait(bucketLock, cleared);
        } else if (!bucket.changed.WaitUntil(bucketLock, *deadlineNanos, cleared)) {
            return false;
        }
#endif
    }
    return true;
}

[[gnu::noinline]] bool TryReleaseAnyBiasedSlot(const PthreadRwlockPrivate* lock) noexcept {
    const std::uintptr_t committed = VrtCommitted(lock);
    std::uint64_t mask = g_usedVrtMask.load(std::memory_order_seq_cst);
    while (mask != 0) {
        const std::size_t i = static_cast<std::size_t>(std::countr_zero(mask));
        mask &= mask - 1;
        std::uintptr_t expected = committed;
        if (g_vrt[i].owner.load(std::memory_order_acquire) == committed &&
            g_vrt[i].owner.compare_exchange_strong(expected, 0, std::memory_order_seq_cst, std::memory_order_relaxed)) {
            if (g_drainingCount.load(std::memory_order_seq_cst) != 0) [[unlikely]] {
                WakeDrainBucket(lock);
            }
            return true;
        }
    }
    return false;
}

[[gnu::noinline]] void ReleaseWriteSlot(PthreadRwlockPrivate* lock) noexcept {
    std::uint64_t s = lock->_state.load(std::memory_order_acquire);
    for (;;) {
        const bool wakeWriter = (s & WWAIT_MASK) != 0;
        const bool wakeReaders = (s & RWAIT_MASK) != 0;
        const bool needWake = wakeWriter || wakeReaders;
        if (needWake && (s & WAKER_MASK) == WAKER_MASK) {
            SpinPause();
            s = lock->_state.load(std::memory_order_acquire);
            continue;
        }
        const std::uint64_t next = (s & ~WRITER_BIT) + (needWake ? WAKER_ONE : 0ULL);
        if (lock->_state.compare_exchange_weak(s, next,
                                               needWake ? std::memory_order_seq_cst : std::memory_order_release,
                                               std::memory_order_acquire)) {
            if (wakeWriter) WakeWriter(lock);
            if (wakeReaders) WakeReaders(lock);
            if (needWake) lock->_state.fetch_sub(WAKER_ONE, std::memory_order_acq_rel);
            return;
        }
    }
}

[[gnu::noinline]] void ReleaseDrainingSlot(PthreadRwlockPrivate* lock, bool clearRevoking) noexcept {
    const std::uint64_t clearMask = DRAINING_BIT | (clearRevoking ? REVOKING_BIT : 0ULL);
    std::uint64_t s = lock->_state.load(std::memory_order_acquire);
    for (;;) {
        const std::uint64_t released = s & ~clearMask;
        const bool wakeWriter = (released & WRITER_BLOCK_MASK) == 0 && (released & WWAIT_MASK) != 0;
        const bool wakeReaders = (released & WRITER_BIT) == 0 && (released & RWAIT_MASK) != 0;
        const bool needWake = wakeWriter || wakeReaders;
        if (needWake && (released & WAKER_MASK) == WAKER_MASK) {
            SpinPause();
            s = lock->_state.load(std::memory_order_acquire);
            continue;
        }
        const std::uint64_t next = released + (needWake ? WAKER_ONE : 0ULL);
        if (lock->_state.compare_exchange_weak(s, next,
                                               needWake ? std::memory_order_seq_cst : std::memory_order_release,
                                               std::memory_order_acquire)) {
            if (wakeWriter) WakeWriter(lock);
            if (wakeReaders) WakeReaders(lock);
            if (needWake) lock->_state.fetch_sub(WAKER_ONE, std::memory_order_acq_rel);
            return;
        }
    }
}

[[gnu::noinline]] void UnregisterWaitingWriter(PthreadRwlockPrivate* lock) noexcept {
    std::uint64_t s = lock->_state.load(std::memory_order_acquire);
    for (;;) {
        const std::uint64_t withoutMe = s - WWAIT_ONE;
        const bool hasWaitingWriter = (withoutMe & WWAIT_MASK) != 0;
        const bool wakeWriter = (withoutMe & WRITER_BLOCK_MASK) == 0 && hasWaitingWriter;
        const bool wakeReaders = (withoutMe & (WRITER_BIT | DRAINING_BIT)) == 0 && !hasWaitingWriter && (withoutMe & RWAIT_MASK) != 0;
        const bool needWake = wakeWriter || wakeReaders;
        if (needWake && (withoutMe & WAKER_MASK) == WAKER_MASK) {
            SpinPause();
            s = lock->_state.load(std::memory_order_acquire);
            continue;
        }
        const std::uint64_t next = withoutMe + (needWake ? WAKER_ONE : 0ULL);
        if (lock->_state.compare_exchange_weak(s, next,
                                               needWake ? std::memory_order_seq_cst : std::memory_order_acq_rel,
                                               std::memory_order_acquire)) {
            if (wakeWriter) {
                WakeWriter(lock);
            } else if (wakeReaders) {
                WakeReaders(lock);
            }
            if (needWake) lock->_state.fetch_sub(WAKER_ONE, std::memory_order_acq_rel);
            return;
        }
    }
}

inline void MaybeEnableBias(PthreadRwlockPrivate* lock, std::uint64_t stateAfterAcquire, ThreadRwlockState& tls) noexcept {
    if ((stateAfterAcquire & (RBIAS_BIT | REVOKING_BIT | WWAIT_MASK | DRAINING_BIT)) != 0) [[likely]] return;
    if ((stateAfterAcquire & READER_MASK) > READER_ONE || (++tls.unbiasedReads & 7u) == 0) {
        const std::uint32_t cooldown = lock->_biasCooldown.load(std::memory_order_relaxed);
        if (cooldown == 0) {
            std::uint64_t expected = stateAfterAcquire;
            while ((expected & (WRITER_BIT | RBIAS_BIT | REVOKING_BIT | WWAIT_MASK | DRAINING_BIT)) == 0 &&
                   (expected & READER_MASK) != 0) {
                if (lock->_state.compare_exchange_weak(expected, expected | RBIAS_BIT,
                                                       std::memory_order_release, std::memory_order_relaxed)) {
                    break;
                }
            }
        } else {
            lock->_biasCooldown.store(cooldown - 1, std::memory_order_relaxed);
        }
    }
}

inline bool TryAcquireBiased(PthreadRwlockPrivate* lock, ThreadRwlockState& tls) noexcept {
    auto* const slot = tls.vrtSlot;
    std::uintptr_t expected = 0;
    if (slot->load(std::memory_order_relaxed) != 0 ||
        !slot->compare_exchange_strong(expected, VrtProbing(lock), std::memory_order_seq_cst, std::memory_order_relaxed)) [[unlikely]] {
        return false;
    }
    if ((lock->_state.load(std::memory_order_seq_cst) & RBIAS_BIT) != 0) [[likely]] {
        slot->store(VrtCommitted(lock), std::memory_order_release);
        ++tls.readLocksHeld;
        return true;
    }
    slot->store(0, std::memory_order_seq_cst);
    if (g_drainingCount.load(std::memory_order_seq_cst) != 0) [[unlikely]] {
        WakeDrainBucket(lock);
    }
    return false;
}

enum class ReadAcquireStatus {
    Acquired,
    Busy,
    MaxReaders,
};

inline ReadAcquireStatus TryAcquireReadUnbiased(PthreadRwlockPrivate* lock, ThreadRwlockState& tls) noexcept {
    std::uint64_t s = lock->_state.load(std::memory_order_relaxed);
    while (ReaderMayEnter(s, tls)) {
        if ((s & READER_MASK) == READER_MASK) return ReadAcquireStatus::MaxReaders;
        if (lock->_state.compare_exchange_weak(s, s + READER_ONE, std::memory_order_acquire, std::memory_order_relaxed)) {
            ++tls.readLocksHeld;
            MaybeEnableBias(lock, s + READER_ONE, tls);
            return ReadAcquireStatus::Acquired;
        }
    }
    return ReadAcquireStatus::Busy;
}

enum class WriteAcquireStatus {
    Acquired,
    Busy,
    Aborted,
};

inline WriteAcquireStatus FinishDrainWrite(PthreadRwlockPrivate* lock, std::uint64_t tid,
                                           const std::uint64_t* deadlineNanos, bool tryOnly, bool registeredWaiter) noexcept {
    if (!DrainBiasedReaders(lock, deadlineNanos, tryOnly)) {
        ReleaseDrainingSlot(lock, false);
        return WriteAcquireStatus::Aborted;
    }
    std::uint64_t s = lock->_state.load(std::memory_order_acquire);
    while ((s & READER_MASK) == 0) {
        const std::uint64_t base = registeredWaiter ? (s - WWAIT_ONE) : s;
        const std::uint64_t next = (base & ~(DRAINING_BIT | REVOKING_BIT)) | WRITER_BIT;
        if (lock->_state.compare_exchange_weak(s, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
            lock->_writer.store(tid, std::memory_order_release);
            BumpBiasCooldown(lock);
            return WriteAcquireStatus::Acquired;
        }
    }
    ReleaseDrainingSlot(lock, true);
    return WriteAcquireStatus::Busy;
}

inline WriteAcquireStatus TryAcquireWriteNow(PthreadRwlockPrivate* lock, std::uint64_t tid,
                                             const std::uint64_t* deadlineNanos, bool tryOnly) noexcept {
    std::uint64_t s = lock->_state.load(std::memory_order_relaxed);
    while ((s & WRITER_BLOCK_MASK) == 0) {
        const bool needsDrain = (s & (RBIAS_BIT | REVOKING_BIT)) != 0;
        const std::uint64_t next = needsDrain ? ((s & ~RBIAS_BIT) | REVOKING_BIT | DRAINING_BIT) : (s | WRITER_BIT);
        if (lock->_state.compare_exchange_weak(s, next,
                                               needsDrain ? std::memory_order_seq_cst : std::memory_order_acquire,
                                               std::memory_order_relaxed)) {
            if (!needsDrain) {
                lock->_writer.store(tid, std::memory_order_release);
                BumpBiasCooldown(lock);
                return WriteAcquireStatus::Acquired;
            }
            return FinishDrainWrite(lock, tid, deadlineNanos, tryOnly, false);
        }
    }
    return WriteAcquireStatus::Busy;
}

inline ReadAcquireStatus TryAcquireReadFromWait(PthreadRwlockPrivate* lock, ThreadRwlockState& tls) noexcept {
    std::uint64_t cur = lock->_state.load(std::memory_order_seq_cst);
    while (ReaderMayEnter(cur, tls)) {
        if ((cur & READER_MASK) == READER_MASK) return ReadAcquireStatus::MaxReaders;
        const std::uint64_t next = (cur - RWAIT_ONE) + READER_ONE;
        if (lock->_state.compare_exchange_weak(cur, next, std::memory_order_acq_rel, std::memory_order_seq_cst)) {
            ++tls.readLocksHeld;
            MaybeEnableBias(lock, next, tls);
            return ReadAcquireStatus::Acquired;
        }
    }
    return ReadAcquireStatus::Busy;
}

inline WriteAcquireStatus TryAcquireWriteFromWait(PthreadRwlockPrivate* lock, std::uint64_t tid,
                                                  const std::uint64_t* deadlineNanos) noexcept {
    std::uint64_t cur = lock->_state.load(std::memory_order_seq_cst);
    while ((cur & WRITER_BLOCK_MASK) == 0) {
        const bool needsDrain = (cur & (RBIAS_BIT | REVOKING_BIT)) != 0;
        const std::uint64_t next = needsDrain ? ((cur & ~RBIAS_BIT) | REVOKING_BIT | DRAINING_BIT) : ((cur - WWAIT_ONE) | WRITER_BIT);
        if (lock->_state.compare_exchange_weak(cur, next,
                                               needsDrain ? std::memory_order_seq_cst : std::memory_order_acq_rel,
                                               std::memory_order_seq_cst)) {
            if (!needsDrain) {
                lock->_writer.store(tid, std::memory_order_release);
                BumpBiasCooldown(lock);
                return WriteAcquireStatus::Acquired;
            }
            return FinishDrainWrite(lock, tid, deadlineNanos, false, true);
        }
    }
    return WriteAcquireStatus::Busy;
}

[[gnu::noinline]] int RdlockSlow(PthreadRwlockPrivate* lock, ThreadRwlockState& tls, const std::uint64_t* deadlineNanos) noexcept {
    if (OwnsWrite(lock, tls.tid)) {
        if (deadlineNanos == nullptr) return SCE_KERNEL_ERROR_EDEADLK;
        TimedWait::SleepUntil(*deadlineNanos);
        return SCE_KERNEL_ERROR_ETIMEDOUT;
    }
    const ReadAcquireStatus initial = TryAcquireReadUnbiased(lock, tls);
    if (initial == ReadAcquireStatus::Acquired) return SCE_OK;
    if (initial == ReadAcquireStatus::MaxReaders) return SCE_KERNEL_ERROR_EAGAIN;
    if (deadlineNanos != nullptr && TimedWait::NowNanos() >= *deadlineNanos) return SCE_KERNEL_ERROR_ETIMEDOUT;

    if (MultiCoreHost()) {
        unsigned pauses = 1;
        for (unsigned round = 0; round < SPIN_ROUNDS; ++round) {
            for (unsigned p = 0; p < pauses; ++p) SpinPause();
            const std::uint64_t s = lock->_state.load(std::memory_order_relaxed);
            if (ReaderMayEnter(s, tls)) {
                const ReadAcquireStatus status = TryAcquireReadUnbiased(lock, tls);
                if (status == ReadAcquireStatus::Acquired) return SCE_OK;
                if (status == ReadAcquireStatus::MaxReaders) return SCE_KERNEL_ERROR_EAGAIN;
            }
            if (pauses < SPIN_MAX_PAUSES) pauses <<= 1;
        }
    }

    std::uint64_t s = lock->_state.load(std::memory_order_relaxed);
    for (;;) {
        if (ReaderMayEnter(s, tls)) {
            if ((s & READER_MASK) == READER_MASK) return SCE_KERNEL_ERROR_EAGAIN;
            if (lock->_state.compare_exchange_weak(s, s + READER_ONE, std::memory_order_acquire, std::memory_order_relaxed)) {
                ++tls.readLocksHeld;
                MaybeEnableBias(lock, s + READER_ONE, tls);
                return SCE_OK;
            }
            continue;
        }
        if ((s & RWAIT_MASK) == RWAIT_MASK) {
            SpinPause();
            s = lock->_state.load(std::memory_order_relaxed);
            continue;
        }
        if (lock->_state.compare_exchange_weak(s, s + RWAIT_ONE, std::memory_order_seq_cst, std::memory_order_relaxed)) {
            break;
        }
    }

#ifdef __linux__
    for (;;) {
        const ReadAcquireStatus status = TryAcquireReadFromWait(lock, tls);
        if (status == ReadAcquireStatus::Acquired) return SCE_OK;
        if (status == ReadAcquireStatus::MaxReaders) {
            lock->_state.fetch_sub(RWAIT_ONE, std::memory_order_acq_rel);
            return SCE_KERNEL_ERROR_EAGAIN;
        }
        if (deadlineNanos != nullptr && TimedWait::NowNanos() >= *deadlineNanos) {
            lock->_state.fetch_sub(RWAIT_ONE, std::memory_order_acq_rel);
            return SCE_KERNEL_ERROR_ETIMEDOUT;
        }
        const std::uint32_t gen = lock->_readerWake.load(std::memory_order_seq_cst);
        const std::uint64_t cur = lock->_state.load(std::memory_order_seq_cst);
        if (ReaderMayEnter(cur, tls)) {
            continue;
        }
        if (!FutexWait(lock->_readerWake, gen, deadlineNanos)) {
            const ReadAcquireStatus retry = TryAcquireReadFromWait(lock, tls);
            if (retry == ReadAcquireStatus::Acquired) return SCE_OK;
            lock->_state.fetch_sub(RWAIT_ONE, std::memory_order_acq_rel);
            return retry == ReadAcquireStatus::MaxReaders ? SCE_KERNEL_ERROR_EAGAIN : SCE_KERNEL_ERROR_ETIMEDOUT;
        }
    }
#else
    std::unique_lock guard(lock->_waitMutex);
    for (;;) {
        const ReadAcquireStatus status = TryAcquireReadFromWait(lock, tls);
        if (status == ReadAcquireStatus::Acquired) {
            guard.unlock();
            return SCE_OK;
        }
        if (status == ReadAcquireStatus::MaxReaders) {
            guard.unlock();
            lock->_state.fetch_sub(RWAIT_ONE, std::memory_order_acq_rel);
            return SCE_KERNEL_ERROR_EAGAIN;
        }
        auto ready = [&] {
            return ReaderMayEnter(lock->_state.load(std::memory_order_acquire), tls);
        };
        if (deadlineNanos == nullptr) {
            lock->_readerChanged.Wait(guard, ready);
        } else if (!lock->_readerChanged.WaitUntil(guard, *deadlineNanos, ready)) {
            guard.unlock();
            const ReadAcquireStatus retry = TryAcquireReadFromWait(lock, tls);
            if (retry == ReadAcquireStatus::Acquired) return SCE_OK;
            lock->_state.fetch_sub(RWAIT_ONE, std::memory_order_acq_rel);
            return retry == ReadAcquireStatus::MaxReaders ? SCE_KERNEL_ERROR_EAGAIN : SCE_KERNEL_ERROR_ETIMEDOUT;
        }
    }
#endif
}

[[gnu::noinline]] int WrlockSlow(PthreadRwlockPrivate* lock, ThreadRwlockState& tls, const std::uint64_t* deadlineNanos) noexcept {
    if (OwnsWrite(lock, tls.tid)) {
        if (deadlineNanos == nullptr) return SCE_KERNEL_ERROR_EDEADLK;
        TimedWait::SleepUntil(*deadlineNanos);
        return SCE_KERNEL_ERROR_ETIMEDOUT;
    }

    const WriteAcquireStatus initial = TryAcquireWriteNow(lock, tls.tid, deadlineNanos, false);
    if (initial == WriteAcquireStatus::Acquired) return SCE_OK;
    if (initial == WriteAcquireStatus::Aborted) return SCE_KERNEL_ERROR_ETIMEDOUT;
    if (deadlineNanos != nullptr && TimedWait::NowNanos() >= *deadlineNanos) return SCE_KERNEL_ERROR_ETIMEDOUT;

    if (MultiCoreHost()) {
        unsigned pauses = 1;
        for (unsigned round = 0; round < SPIN_ROUNDS; ++round) {
            for (unsigned p = 0; p < pauses; ++p) SpinPause();
            const std::uint64_t s = lock->_state.load(std::memory_order_relaxed);
            if ((s & WRITER_BLOCK_MASK) == 0) {
                const WriteAcquireStatus status = TryAcquireWriteNow(lock, tls.tid, deadlineNanos, false);
                if (status == WriteAcquireStatus::Acquired) return SCE_OK;
                if (status == WriteAcquireStatus::Aborted) return SCE_KERNEL_ERROR_ETIMEDOUT;
            }
            if (pauses < SPIN_MAX_PAUSES) pauses <<= 1;
        }
    }

    std::uint64_t s = lock->_state.load(std::memory_order_relaxed);
    for (;;) {
        if ((s & WRITER_BLOCK_MASK) == 0) {
            const WriteAcquireStatus status = TryAcquireWriteNow(lock, tls.tid, deadlineNanos, false);
            if (status == WriteAcquireStatus::Acquired) return SCE_OK;
            if (status == WriteAcquireStatus::Aborted) return SCE_KERNEL_ERROR_ETIMEDOUT;
            s = lock->_state.load(std::memory_order_relaxed);
            continue;
        }
        if ((s & WWAIT_MASK) == WWAIT_MASK) {
            SpinPause();
            s = lock->_state.load(std::memory_order_relaxed);
            continue;
        }
        std::uint64_t next = s + WWAIT_ONE;
        const bool clearingBias = (s & RBIAS_BIT) != 0;
        if (clearingBias) next = (next & ~RBIAS_BIT) | REVOKING_BIT;
        if (lock->_state.compare_exchange_weak(s, next, std::memory_order_seq_cst, std::memory_order_relaxed)) {
            break;
        }
    }

#ifdef __linux__
    for (;;) {
        const WriteAcquireStatus status = TryAcquireWriteFromWait(lock, tls.tid, deadlineNanos);
        if (status == WriteAcquireStatus::Acquired) return SCE_OK;
        if (status == WriteAcquireStatus::Aborted) {
            UnregisterWaitingWriter(lock);
            return SCE_KERNEL_ERROR_ETIMEDOUT;
        }
        if (deadlineNanos != nullptr && TimedWait::NowNanos() >= *deadlineNanos) {
            UnregisterWaitingWriter(lock);
            return SCE_KERNEL_ERROR_ETIMEDOUT;
        }
        const std::uint32_t gen = lock->_writerWake.load(std::memory_order_seq_cst);
        if ((lock->_state.load(std::memory_order_seq_cst) & WRITER_BLOCK_MASK) == 0) continue;
        if (!FutexWait(lock->_writerWake, gen, deadlineNanos)) {
            const WriteAcquireStatus retry = TryAcquireWriteFromWait(lock, tls.tid, deadlineNanos);
            if (retry == WriteAcquireStatus::Acquired) return SCE_OK;
            UnregisterWaitingWriter(lock);
            return SCE_KERNEL_ERROR_ETIMEDOUT;
        }
    }
#else
    std::unique_lock guard(lock->_waitMutex);
    for (;;) {
        std::uint64_t cur = lock->_state.load(std::memory_order_seq_cst);
        if ((cur & WRITER_BLOCK_MASK) == 0) {
            guard.unlock();
            const WriteAcquireStatus status = TryAcquireWriteFromWait(lock, tls.tid, deadlineNanos);
            if (status == WriteAcquireStatus::Acquired) return SCE_OK;
            if (status == WriteAcquireStatus::Aborted) {
                UnregisterWaitingWriter(lock);
                return SCE_KERNEL_ERROR_ETIMEDOUT;
            }
            guard.lock();
            continue;
        }
        auto ready = [&] {
            return (lock->_state.load(std::memory_order_acquire) & WRITER_BLOCK_MASK) == 0;
        };
        if (deadlineNanos == nullptr) {
            lock->_writerChanged.Wait(guard, ready);
        } else if (!lock->_writerChanged.WaitUntil(guard, *deadlineNanos, ready)) {
            guard.unlock();
            const WriteAcquireStatus retry = TryAcquireWriteFromWait(lock, tls.tid, deadlineNanos);
            if (retry == WriteAcquireStatus::Acquired) return SCE_OK;
            UnregisterWaitingWriter(lock);
            return SCE_KERNEL_ERROR_ETIMEDOUT;
        }
    }
#endif
}

[[gnu::noinline]] int UnlockReaderSlow(PthreadRwlockPrivate* lock, ThreadRwlockState& tls) noexcept {
    std::uint64_t s = lock->_state.load(std::memory_order_acquire);
    for (;;) {
        if ((s & WRITER_BIT) != 0) return SCE_KERNEL_ERROR_EPERM;
        const std::uint64_t readers = s & READER_MASK;
        if ((readers == 0 || tls.readLocksHeld == 0) &&
            (s & (RBIAS_BIT | REVOKING_BIT)) != 0 &&
            TryReleaseAnyBiasedSlot(lock)) {
            if (tls.readLocksHeld != 0) --tls.readLocksHeld;
            return SCE_OK;
        }
        if (readers == 0) return SCE_KERNEL_ERROR_EPERM;
        const bool lastReader = readers == READER_ONE;
        const bool wasMaxReaders = readers == READER_MASK;
        const bool wakeWriter = lastReader && (s & WWAIT_MASK) != 0;
        const bool wakeReaders = (lastReader || wasMaxReaders) && (s & RWAIT_MASK) != 0;
        const bool needWake = wakeWriter || wakeReaders;
        if (needWake && (s & WAKER_MASK) == WAKER_MASK) {
            SpinPause();
            s = lock->_state.load(std::memory_order_acquire);
            continue;
        }
        const std::uint64_t next = (s - READER_ONE) + (needWake ? WAKER_ONE : 0ULL);
        if (lock->_state.compare_exchange_weak(s, next,
                                               needWake ? std::memory_order_seq_cst : std::memory_order_acq_rel,
                                               std::memory_order_acquire)) {
            if (tls.readLocksHeld != 0) --tls.readLocksHeld;
            if (needWake) {
                if (wakeWriter) WakeWriter(lock);
                if (wakeReaders) WakeReaders(lock);
                lock->_state.fetch_sub(WAKER_ONE, std::memory_order_acq_rel);
            }
            return SCE_OK;
        }
    }
}

struct NameLockGuard {
    std::atomic_flag& flag;
    explicit NameLockGuard(std::atomic_flag& target) noexcept : flag(target) {
        while (flag.test_and_set(std::memory_order_acquire)) SpinPause();
    }
    ~NameLockGuard() {
        flag.clear(std::memory_order_release);
    }
    NameLockGuard(const NameLockGuard&) = delete;
    NameLockGuard& operator=(const NameLockGuard&) = delete;
};

}  // namespace

bool RwlockOperations::LoadAttribute(const PthreadRwlockattr* attr, PthreadRwlockattr& handle) {
    return GuestCopyIn_nid_no_patch(&handle, attr, sizeof(handle));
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

    std::uint64_t s = lock->_state.load(std::memory_order_acquire);
    while ((s & ACTIVE_MASK) == 0 && (s & WAKER_MASK) != 0) {
        SpinPause();
        s = lock->_state.load(std::memory_order_acquire);
    }
    if ((s & LIVE_MASK) != 0) return SCE_OK;
    if ((s & RBIAS_BIT) != 0) {
        while ((s & LIVE_MASK) == 0 && (s & RBIAS_BIT) != 0) {
            const std::uint64_t next = (s & ~RBIAS_BIT) | REVOKING_BIT;
            if (lock->_state.compare_exchange_weak(s, next, std::memory_order_seq_cst, std::memory_order_acquire)) {
                s = next;
                break;
            }
        }
        if ((s & LIVE_MASK) != 0) return SCE_OK;
    }
    if ((s & REVOKING_BIT) != 0) {
        if (!DrainBiasedReaders(lock, nullptr, true)) return SCE_OK;
        if ((lock->_state.load(std::memory_order_acquire) & LIVE_MASK) != 0) return SCE_OK;
    }
    delete lock;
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
    auto* const lock = RequireRwlock(rwlock, __func__);
    if (!lock) [[unlikely]] return SCE_KERNEL_ERROR_EINVAL;
    auto& tls = LocalState();
    if ((lock->_state.load(std::memory_order_relaxed) & RBIAS_BIT) != 0) [[likely]] {
        if (TryAcquireBiased(lock, tls)) [[likely]] return SCE_OK;
    }
    return RdlockSlow(lock, tls, nullptr);
}

int APS5_VABI scePthreadRwlockTryrdlock(PthreadRwlock* rwlock) {
    auto* const lock = RequireRwlock(rwlock, __func__);
    if (!lock) [[unlikely]] return SCE_KERNEL_ERROR_EINVAL;
    auto& tls = LocalState();
    if ((lock->_state.load(std::memory_order_relaxed) & RBIAS_BIT) != 0) [[likely]] {
        if (TryAcquireBiased(lock, tls)) [[likely]] return SCE_OK;
    }
    if (OwnsWrite(lock, tls.tid)) return SCE_KERNEL_ERROR_EBUSY;
    const ReadAcquireStatus status = TryAcquireReadUnbiased(lock, tls);
    if (status == ReadAcquireStatus::Acquired) return SCE_OK;
    return status == ReadAcquireStatus::MaxReaders ? SCE_KERNEL_ERROR_EAGAIN : SCE_KERNEL_ERROR_EBUSY;
}

int APS5_VABI scePthreadRwlockTimedrdlock(PthreadRwlock* rwlock, KernelUseconds usec) {
    auto* const lock = RequireRwlock(rwlock, __func__);
    if (!lock) [[unlikely]] return SCE_KERNEL_ERROR_EINVAL;
    auto& tls = LocalState();
    if ((lock->_state.load(std::memory_order_relaxed) & RBIAS_BIT) != 0) [[likely]] {
        if (TryAcquireBiased(lock, tls)) [[likely]] return SCE_OK;
    }
    if (!OwnsWrite(lock, tls.tid)) {
        const ReadAcquireStatus status = TryAcquireReadUnbiased(lock, tls);
        if (status == ReadAcquireStatus::Acquired) return SCE_OK;
        if (status == ReadAcquireStatus::MaxReaders) return SCE_KERNEL_ERROR_EAGAIN;
    }
    const std::uint64_t deadline = TimedWait::DeadlineNanos(usec);
    return RdlockSlow(lock, tls, &deadline);
}

int APS5_VABI scePthreadRwlockWrlock(PthreadRwlock* rwlock) {
    auto* const lock = RequireRwlock(rwlock, __func__);
    if (!lock) [[unlikely]] return SCE_KERNEL_ERROR_EINVAL;
    auto& tls = LocalState();
    std::uint64_t expected = 0;
    if (lock->_state.compare_exchange_strong(expected, WRITER_BIT, std::memory_order_acquire, std::memory_order_relaxed)) [[likely]] {
        lock->_writer.store(tls.tid, std::memory_order_release);
        BumpBiasCooldown(lock);
        return SCE_OK;
    }
    return WrlockSlow(lock, tls, nullptr);
}

int APS5_VABI scePthreadRwlockTrywrlock(PthreadRwlock* rwlock) {
    auto* const lock = RequireRwlock(rwlock, __func__);
    if (!lock) [[unlikely]] return SCE_KERNEL_ERROR_EINVAL;
    auto& tls = LocalState();
    std::uint64_t expected = 0;
    if (lock->_state.compare_exchange_strong(expected, WRITER_BIT, std::memory_order_acquire, std::memory_order_relaxed)) [[likely]] {
        lock->_writer.store(tls.tid, std::memory_order_release);
        BumpBiasCooldown(lock);
        return SCE_OK;
    }
    if (OwnsWrite(lock, tls.tid)) return SCE_KERNEL_ERROR_EBUSY;
    return TryAcquireWriteNow(lock, tls.tid, nullptr, true) == WriteAcquireStatus::Acquired ? SCE_OK : SCE_KERNEL_ERROR_EBUSY;
}

int APS5_VABI scePthreadRwlockTimedwrlock(PthreadRwlock* rwlock, KernelUseconds usec) {
    auto* const lock = RequireRwlock(rwlock, __func__);
    if (!lock) [[unlikely]] return SCE_KERNEL_ERROR_EINVAL;
    auto& tls = LocalState();
    std::uint64_t expected = 0;
    if (lock->_state.compare_exchange_strong(expected, WRITER_BIT, std::memory_order_acquire, std::memory_order_relaxed)) [[likely]] {
        lock->_writer.store(tls.tid, std::memory_order_release);
        BumpBiasCooldown(lock);
        return SCE_OK;
    }
    const std::uint64_t deadline = TimedWait::DeadlineNanos(usec);
    return WrlockSlow(lock, tls, &deadline);
}

int APS5_VABI scePthreadRwlockUnlock(PthreadRwlock* rwlock) {
    auto* const lock = RequireRwlock(rwlock, __func__);
    if (!lock) [[unlikely]] return SCE_KERNEL_ERROR_EINVAL;
    auto& tls = LocalState();
    const std::uintptr_t committed = VrtCommitted(lock);
    std::uintptr_t expected = committed;
    if (tls.vrtSlot->load(std::memory_order_relaxed) == committed &&
        tls.vrtSlot->compare_exchange_strong(expected, 0, std::memory_order_seq_cst, std::memory_order_relaxed)) [[likely]] {
        if (tls.readLocksHeld != 0) --tls.readLocksHeld;
        if (g_drainingCount.load(std::memory_order_seq_cst) != 0) [[unlikely]] {
            WakeDrainBucket(lock);
        }
        return SCE_OK;
    }
    if (OwnsWrite(lock, tls.tid)) {
        lock->_writer.store(0, std::memory_order_release);
        std::uint64_t expectedState = WRITER_BIT;
        if (lock->_state.compare_exchange_strong(expectedState, 0, std::memory_order_release, std::memory_order_relaxed)) [[likely]] {
            return SCE_OK;
        }
        ReleaseWriteSlot(lock);
        return SCE_OK;
    }
    return UnlockReaderSlow(lock, tls);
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
    auto* p = new (std::nothrow) PthreadRwlockattrPrivate{0};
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
    NameLockGuard state(current->_nameLock);
    if (current->_named) return POSIX_EAGAIN;
    if (!name) return POSIX_EINVAL;
    std::string copy;
    if (const int error = CopyGuestString_nid_no_patch(name, MAX_OBJECT_NAME_BYTES, copy)) return error;
    current->_name = std::move(copy);
    current->_named = true;
    return SCE_OK;
}

}
