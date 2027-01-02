/* Derived from FreeBSD sys/kern/kern_umtx.c (5ed7eb0d97ba) */
/*
 * Copyright (c) 2015, 2016 The FreeBSD Foundation
 * Copyright (c) 2004, David Xu <davidxu@freebsd.org>
 * Copyright (c) 2002, Jeffrey Roberson <jeff@freebsd.org>
 * All rights reserved.
 *
 * Portions of this software were developed by Konstantin Belousov
 * under sponsorship from the FreeBSD Foundation.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice unmodified, this list of conditions, and the following
 *    disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdint>
#include <limits>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef __linux__
#include <cstdio>
#include <sys/sysmacros.h>
#elif defined(__APPLE__)
#include <libproc.h>
#include <unistd.h>
#endif

#include "SceTypes.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"

namespace {

constexpr int SYNC_ON_ADDRESS_OK = 0;

constexpr int UMTX_OP_RESERVED1 = 1;
constexpr int UMTX_OP_WAIT = 2;
constexpr int UMTX_OP_WAKE = 3;
constexpr int UMTX_OP_MUTEX_TRYLOCK = 4;
constexpr int UMTX_OP_MUTEX_LOCK = 5;
constexpr int UMTX_OP_MUTEX_UNLOCK = 6;
constexpr int UMTX_OP_SET_CEILING = 7;
constexpr int UMTX_OP_CV_WAIT = 8;
constexpr int UMTX_OP_CV_SIGNAL = 9;
constexpr int UMTX_OP_CV_BROADCAST = 10;
constexpr int UMTX_OP_WAIT_UINT = 11;
constexpr int UMTX_OP_RW_RDLOCK = 12;
constexpr int UMTX_OP_RW_WRLOCK = 13;
constexpr int UMTX_OP_RW_UNLOCK = 14;
constexpr int UMTX_OP_WAIT_UINT_PRIVATE = 15;
constexpr int UMTX_OP_WAKE_PRIVATE = 16;
constexpr int UMTX_OP_MUTEX_WAIT = 17;
constexpr int UMTX_OP_MUTEX_WAKE = 18;
constexpr int UMTX_OP_SEM_WAIT = 19;
constexpr int UMTX_OP_SEM_WAKE = 20;
constexpr int UMTX_OP_NWAKE_PRIVATE = 21;
constexpr int UMTX_OP_ROBUST_LISTS = 26;
constexpr int UMTX_OP_MEASURED_NOOP = 27;
constexpr int UMTX_OP_MAX = 27;
constexpr std::uint32_t UMTX_ABSTIME = 1;
constexpr int GUEST_CLOCK_REALTIME = 0;

constexpr std::uint32_t UMUTEX_UNOWNED = 0;
constexpr std::uint32_t UMUTEX_CONTESTED = 0x80000000u;
constexpr std::uint32_t UMUTEX_PRIO_INHERIT = 0x4;
constexpr std::uint32_t UMUTEX_PRIO_PROTECT = 0x8;
constexpr std::uint32_t UMUTEX_ROBUST = 0x10;
constexpr std::uint32_t UMUTEX_NONCONSISTENT = 0x20;
constexpr std::uint32_t UMUTEX_RB_OWNERDEAD = UMUTEX_CONTESTED | 0x10;
constexpr std::uint32_t UMUTEX_RB_NOTRECOV = UMUTEX_CONTESTED | 0x11;
constexpr int UMTX_MAX_ROBUST = 1000;
constexpr std::uint32_t CVWAIT_ABSTIME = 0x2;
constexpr std::uint32_t CVWAIT_CLOCKID = 0x4;
constexpr std::uint32_t URWLOCK_PREFER_READER = 0x2;
constexpr std::uint32_t URWLOCK_WRITE_OWNER = 0x80000000u;
constexpr std::uint32_t URWLOCK_WRITE_WAITERS = 0x40000000u;
constexpr std::uint32_t URWLOCK_READ_WAITERS = 0x20000000u;
constexpr std::uint32_t URWLOCK_MAX_READERS = 0x1fffffffu;
constexpr int UMTX_OP_MUTEX_WAKE2 = 22;
constexpr int UMTX_OP_SEM2_WAIT = 23;
constexpr int UMTX_OP_SEM2_WAKE = 24;
constexpr std::uint32_t USEM_HAS_WAITERS = 0x80000000u;
constexpr std::uint32_t USEM_MAX_COUNT = 0x7fffffffu;

constexpr int GUEST_EPERM = 1;
constexpr int GUEST_EFAULT = 14;
constexpr int GUEST_EBUSY = 16;
constexpr int GUEST_EINVAL = 22;
constexpr int GUEST_EAGAIN = 35;
constexpr int GUEST_EOPNOTSUPP = 45;
constexpr int GUEST_ETIMEDOUT = 60;
constexpr int GUEST_ENOTRECOVERABLE = 95;
constexpr int GUEST_EOWNERDEAD = 96;

constexpr std::int64_t NANOS_PER_SECOND = 1000000000;
constexpr std::uint64_t UNBOUNDED_WAIT_NANOS = 1ULL << 62;

struct UmtxTime {
    KernelTimespec timeout;
    std::uint32_t flags;
    std::uint32_t clockId;
};

struct UserSemaphore2 {
    std::uint32_t count;
    std::uint32_t flags;
};

struct UserSemaphore {
    std::uint32_t hasWaiters;
    std::uint32_t count;
    std::uint32_t flags;
};

struct UserMutex {
    std::uint32_t owner;
    std::uint32_t flags;
    std::uint32_t ceilings[2];
    std::uintptr_t robustLink;
    std::uint32_t spare[2];
};

struct RobustListsParams {
    std::uintptr_t list;
    std::uintptr_t privateList;
    std::uintptr_t inactive;
};

constinit thread_local RobustListsParams robustLists{};

struct UserCondition {
    std::uint32_t hasWaiters;
    std::uint32_t flags;
    std::uint32_t clockId;
    std::uint32_t spare;
};

struct UserRwlock {
    std::uint32_t state;
    std::uint32_t flags;
    std::uint32_t blockedReaders;
    std::uint32_t blockedWriters;
    std::uint32_t spare[4];
};

static_assert(sizeof(UserMutex) == 32 && offsetof(UserMutex, robustLink) == 16 && sizeof(UserCondition) == 16 && sizeof(UserRwlock) == 32);
static_assert(sizeof(RobustListsParams) == 24);

struct AddressWaiter {
    TimedWait::SingleWaiterCondition condition;
    std::uint64_t sequence = 0;
    std::optional<std::uint64_t> wakeLimit;
};

constexpr std::size_t kBucketCount = 64;

struct alignas(64) WaiterBucket {
    std::mutex mutex;
    std::uint64_t lastSequence = 0;
    std::unordered_map<std::uintptr_t, std::list<AddressWaiter*>> waiters;
};

std::array<WaiterBucket, kBucketCount> g_buckets;

WaiterBucket& BucketOf(std::uintptr_t address) {
    const auto hashed = (address >> 2) * UINT64_C(0x9e3779b97f4a7c15);
    return g_buckets[hashed >> 58];
}

struct AddressWaiterExit {
    WaiterBucket* bucket;
    std::uintptr_t key;
    std::list<AddressWaiter*>* queue;
    std::list<AddressWaiter*>::iterator position;
    AddressWaiter* waiter;
    UserCondition* condition;
};

void WakeAddressWaiter(std::list<AddressWaiter*>& queue, std::uint64_t wakeLimit) {
    AddressWaiter* waiter = queue.front();
    queue.pop_front();
    waiter->wakeLimit = wakeLimit;
    waiter->condition.NotifyOne();
}

void RemoveAddressWaiterOnThreadExit(void* raw) {
    auto* context = static_cast<AddressWaiterExit*>(raw);
    std::lock_guard<std::mutex> lock(context->bucket->mutex);
    if (const auto wakeLimit = context->waiter->wakeLimit) {
        const auto entry = context->bucket->waiters.find(context->key);
        if (entry == context->bucket->waiters.end() || entry->second.empty()) return;
        auto& queue = entry->second;
        if (queue.front()->sequence > *wakeLimit) return;
        WakeAddressWaiter(queue, *wakeLimit);
        if (queue.empty()) {
            context->bucket->waiters.erase(entry);
            if (context->condition) std::atomic_ref<std::uint32_t>(context->condition->hasWaiters).store(0);
        }
        return;
    }
    context->queue->erase(context->position);
    if (!context->queue->empty()) return;
    context->bucket->waiters.erase(context->key);
    if (context->condition) std::atomic_ref<std::uint32_t>(context->condition->hasWaiters).store(0);
}

template <class TValue>
bool IsAlignedAddress(std::uintptr_t address) {
    return address != 0 && address % alignof(TValue) == 0;
}

template <class TFunction>
void DeferringDelivery(TFunction function) {
    {
        TimedWait::DeliveryDeferral deferral;
        function();
    }
    TimedWait::DeliverDeferred();
}

template <class TReady>
std::optional<std::chrono::nanoseconds> WaitOnKeyLocked(std::uintptr_t key, TReady ready, std::optional<std::uint64_t> deadlineNanos, bool& woken) {
    auto& bucket = BucketOf(key);
    std::unique_lock<std::mutex> lock(bucket.mutex);
    if (ready()) {
        woken = true;
        return std::nullopt;
    }

    AddressWaiter waiter;
    waiter.sequence = ++bucket.lastSequence;
    auto& queue = bucket.waiters[key];
    const auto position = queue.insert(queue.end(), &waiter);
    AddressWaiterExit exitContext{&bucket, key, &queue, position, &waiter, nullptr};
    TimedWait::ThreadExitCleanup exitCleanup;
    exitCleanup.Register(RemoveAddressWaiterOnThreadExit, &exitContext);
    const auto isWoken = [&] { return waiter.wakeLimit.has_value(); };
    const auto waitStart = std::chrono::steady_clock::now();
    if (!deadlineNanos) {
        waiter.condition.Wait(lock, isWoken);
    } else {
        waiter.condition.WaitUntil(lock, *deadlineNanos, isWoken);
    }
    exitCleanup.Unregister();
    const auto waited = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - waitStart);

    woken = isWoken();
    if (!woken) {
        queue.erase(position);
        if (queue.empty()) {
            bucket.waiters.erase(key);
        }
    }
    return waited;
}

template <class TReady, class TOnWake = void (*)()>
bool WaitOnKeyUntil(std::uintptr_t key, TReady ready, std::optional<std::uint64_t> deadlineNanos, const void* caller,
    TOnWake onWake = [] {}) {
    bool woken = false;
    std::optional<std::chrono::nanoseconds> waited;
    DeferringDelivery([&] {
        waited = WaitOnKeyLocked(key, ready, deadlineNanos, woken);
        if (waited && woken) onWake();
    });
    if (waited) {
        KernelTraceWait_nid_postfix("addr", caller, static_cast<std::uint64_t>(waited->count()), !woken);
    }
    return woken;
}

template <class TValue>
TValue LoadAddressValue(TValue* address) {
    if (reinterpret_cast<std::uintptr_t>(address) % alignof(TValue) == 0) return std::atomic_ref<TValue>(*address).load();
    TValue value;
    asm volatile("mov %1, %0" : "=r"(value) : "m"(*reinterpret_cast<const unsigned char (*)[sizeof(TValue)]>(address)));
    return value;
}

template <class TValue>
std::optional<TValue> TryLoadAddressValue(TValue* address) {
    const auto guestAddress = reinterpret_cast<std::uintptr_t>(address);
    if (guestAddress > std::numeric_limits<std::uintptr_t>::max() - sizeof(TValue)) return std::nullopt;
    const auto end = guestAddress + sizeof(TValue);
    std::array<std::shared_ptr<const GuestAllocations::Range>, sizeof(TValue)> pins;
    std::size_t pinCount = 0;
    bool hasUnregistered = false;
    for (auto cursor = guestAddress; cursor < end;) {
        auto range = GuestAllocations::GuestAllocationsLookup_nid_postfix(cursor, true);
        if (range == nullptr || range->address >= end) {
            hasUnregistered = true;
            break;
        }
        if (range->address > cursor) {
            hasUnregistered = true;
            cursor = range->address;
        }
        if (!range->readable || cursor < range->address || range->address > std::numeric_limits<std::uintptr_t>::max() - range->bytes) return std::nullopt;
        const auto rangeEnd = range->address + range->bytes;
        if (rangeEnd <= cursor) return std::nullopt;
        pins[pinCount++] = std::move(range);
        cursor = std::min<std::uintptr_t>(end, rangeEnd);
    }
    if (hasUnregistered) {
        TValue value;
        if (!GuestCopyIn_nid_no_patch(&value, address, sizeof(value))) return std::nullopt;
        return value;
    }
    return LoadAddressValue(address);
}

template <class TValue>
bool WaitOnAddressUntil(TValue* address, TValue expected, std::optional<std::uint64_t> deadlineNanos, const void* caller, bool& differed) {
    return WaitOnKeyUntil(reinterpret_cast<std::uintptr_t>(address), [&] { return differed = LoadAddressValue(address) != expected; }, deadlineNanos, caller);
}

template <class TValue>
bool WaitOnAddressUntil(TValue* address, TValue expected, std::optional<std::uint64_t> deadlineNanos, const void* caller) {
    bool differed = false;
    return WaitOnAddressUntil(address, expected, deadlineNanos, caller, differed);
}

template <class TValue>
int WaitOnAddress(TValue* address, TValue expected, KernelUseconds* timeout, const void* caller) {
    if (timeout != nullptr && *timeout == 0) {
        return SCE_KERNEL_ERROR_ETIMEDOUT;
    }
    if (address == nullptr) {
        return SCE_KERNEL_ERROR_EFAULT;
    }
    const auto deadline = timeout == nullptr ? std::nullopt : std::optional<std::uint64_t>(TimedWait::DeadlineNanos(*timeout));
    bool differed = false;
    bool faulted = false;
    const bool woken = WaitOnKeyUntil(reinterpret_cast<std::uintptr_t>(address), [&] {
        const auto value = TryLoadAddressValue(address);
        if (!value) return faulted = true;
        return differed = *value != expected;
    }, deadline, caller);
    if (faulted) {
        return SCE_KERNEL_ERROR_EFAULT;
    }
    if (differed) {
        return SCE_KERNEL_ERROR_EAGAIN;
    }
    if (timeout != nullptr) {
        const std::uint64_t now = TimedWait::NowNanos();
        *timeout = woken && *deadline > now ? static_cast<KernelUseconds>((*deadline - now) / 1000) : 0;
    }
    return woken ? SYNC_ON_ADDRESS_OK : SCE_KERNEL_ERROR_ETIMEDOUT;
}

std::int32_t WakeWaiters(WaiterBucket& bucket, std::uintptr_t key, std::int32_t count, bool wakesAtLeastOne) {
    const auto entry = bucket.waiters.find(key);
    if (entry == bucket.waiters.end()) {
        return 0;
    }
    auto& queue = entry->second;
    std::int32_t woken = 0;
    for (; !queue.empty() && (woken < count || (wakesAtLeastOne && woken == 0)); ++woken) {
        WakeAddressWaiter(queue, bucket.lastSequence);
    }
    if (queue.empty()) {
        bucket.waiters.erase(entry);
    }
    return woken;
}

std::int32_t WakeAddress(std::uintptr_t key, std::int32_t count, bool wakesAtLeastOne) {
    std::int32_t woken = 0;
    DeferringDelivery([&] {
        auto& bucket = BucketOf(key);
        std::lock_guard<std::mutex> lock(bucket.mutex);
        woken = WakeWaiters(bucket, key, count, wakesAtLeastOne);
    });
    return woken;
}

std::uint64_t SaturatingNanos(std::int64_t seconds, std::int64_t nanos) {
    if (seconds < 0) {
        return 0;
    }
    if (seconds >= static_cast<std::int64_t>(UNBOUNDED_WAIT_NANOS / NANOS_PER_SECOND)) {
        return UNBOUNDED_WAIT_NANOS;
    }
    const std::int64_t total = seconds * NANOS_PER_SECOND + nanos;
    return total <= 0 ? 0 : static_cast<std::uint64_t>(total);
}

int UmtxDeadline(const void* sizeArgument, const void* timeArgument, std::optional<std::uint64_t>& deadlineNanos) {
    deadlineNanos.reset();
    if (timeArgument == nullptr) {
        return 0;
    }
    UmtxTime time{{0, 0}, 0, GUEST_CLOCK_REALTIME};
    if (reinterpret_cast<std::uintptr_t>(sizeArgument) <= sizeof(KernelTimespec)) {
        time.timeout = *static_cast<const KernelTimespec*>(timeArgument);
    } else {
        time = *static_cast<const UmtxTime*>(timeArgument);
    }
    if (time.timeout.tv_sec < 0 || time.timeout.tv_nsec < 0 || time.timeout.tv_nsec >= NANOS_PER_SECOND) {
        return GUEST_EINVAL;
    }

    std::uint64_t remaining = 0;
    if ((time.flags & UMTX_ABSTIME) == 0) {
        remaining = SaturatingNanos(time.timeout.tv_sec, time.timeout.tv_nsec);
    } else {
        KernelTimespec now{};
        clock_gettime_nid_postfix(static_cast<int>(time.clockId), &now);
        if (time.timeout.tv_sec < now.tv_sec) {
            remaining = 0;
        } else {
            const std::uint64_t secDiff = static_cast<std::uint64_t>(time.timeout.tv_sec) - static_cast<std::uint64_t>(now.tv_sec);
            if (secDiff >= UNBOUNDED_WAIT_NANOS / NANOS_PER_SECOND) {
                remaining = UNBOUNDED_WAIT_NANOS;
            } else {
                remaining = SaturatingNanos(static_cast<std::int64_t>(secDiff), time.timeout.tv_nsec - now.tv_nsec);
            }
        }
    }
    if (remaining < UNBOUNDED_WAIT_NANOS) {
        const std::uint64_t waitNow = TimedWait::NowNanos();
        deadlineNanos = remaining > std::numeric_limits<std::uint64_t>::max() - waitNow
            ? std::numeric_limits<std::uint64_t>::max()
            : waitNow + remaining;
    }
    return 0;
}

template <class TValue>
int UmtxWait(void* object, std::uint64_t expected, const void* sizeArgument, const void* timeArgument, const void* caller) {
    std::optional<std::uint64_t> deadline;
    if (const int error = UmtxDeadline(sizeArgument, timeArgument, deadline); error != 0) {
        return error;
    }
    if (object == nullptr) {
        return GUEST_EFAULT;
    }
    if (!IsAlignedAddress<TValue>(reinterpret_cast<std::uintptr_t>(object))) {
        APS5_INVALID_ARG_EX;
    }
    if (expected > std::numeric_limits<TValue>::max()) {
        return 0;
    }
    return WaitOnAddressUntil(static_cast<TValue*>(object), static_cast<TValue>(expected), deadline, caller) ? 0 : GUEST_ETIMEDOUT;
}

int UmtxWake(void* object, std::uint64_t count, bool isPrivate) {
    if (object == nullptr) {
        return isPrivate ? 0 : GUEST_EFAULT;
    }
    WakeAddress(reinterpret_cast<std::uintptr_t>(object), static_cast<std::int32_t>(count), true);
    return 0;
}

int UmtxNwakePrivate(void* object, std::uint64_t value) {
    const auto count = static_cast<std::int32_t>(value);
    if (count <= 0) {
        return 0;
    }
    if (object == nullptr) {
        return GUEST_EFAULT;
    }
    constexpr std::int32_t batchSize = 128;
    const auto* addresses = static_cast<void* const*>(object);
    void* batch[batchSize];
    for (std::int32_t position = 0; position < count;) {
        const std::int32_t chunk = std::min(count - position, batchSize);
        if (!GuestCopyIn_nid_no_patch(batch, addresses + position, static_cast<std::size_t>(chunk) * sizeof(void*))) {
            return GUEST_EFAULT;
        }
        for (std::int32_t index = 0; index < chunk; ++index) {
            WakeAddress(reinterpret_cast<std::uintptr_t>(batch[index]), std::numeric_limits<std::int32_t>::max(), true);
        }
        position += chunk;
    }
    return 0;
}

void WakeSemaphoreLocked(std::uintptr_t key, UserSemaphore* semaphore) {
    auto& bucket = BucketOf(key);
    std::lock_guard<std::mutex> lock(bucket.mutex);
    const auto entry = bucket.waiters.find(key);
    if (entry == bucket.waiters.end()) {
        return;
    }
    auto& queue = entry->second;
    if (queue.size() == 1) {
        std::atomic_ref<std::uint32_t>(semaphore->hasWaiters).store(0);
    }
    WakeAddressWaiter(queue, bucket.lastSequence);
    if (queue.empty()) {
        bucket.waiters.erase(entry);
    }
}

int SemWait(UserSemaphore* semaphore, const void* sizeArgument, const void* timeArgument, const void* caller) {
    std::optional<std::uint64_t> deadline;
    if (const int error = UmtxDeadline(sizeArgument, timeArgument, deadline); error != 0) {
        return error;
    }
    if (semaphore == nullptr) {
        return GUEST_EFAULT;
    }
    if (!IsAlignedAddress<std::uint32_t>(reinterpret_cast<std::uintptr_t>(semaphore))) {
        APS5_INVALID_ARG_EX;
    }
    if (!TryLoadAddressValue(&semaphore->hasWaiters) || !TryLoadAddressValue(&semaphore->count)) {
        return GUEST_EFAULT;
    }
    const bool woken = WaitOnKeyUntil(reinterpret_cast<std::uintptr_t>(semaphore), [&] {
        std::uint32_t idle = 0;
        std::atomic_ref<std::uint32_t>(semaphore->hasWaiters).compare_exchange_strong(idle, 1);
        return std::atomic_ref<std::uint32_t>(semaphore->count).load() != 0;
    }, deadline, caller);
    return woken ? 0 : GUEST_ETIMEDOUT;
}

int SemWake(UserSemaphore* semaphore) {
    if (semaphore == nullptr) {
        return GUEST_EFAULT;
    }
    if (!IsAlignedAddress<std::uint32_t>(reinterpret_cast<std::uintptr_t>(semaphore))) {
        APS5_INVALID_ARG_EX;
    }
    if (!TryLoadAddressValue(&semaphore->hasWaiters)) {
        return GUEST_EFAULT;
    }
    const auto key = reinterpret_cast<std::uintptr_t>(semaphore);
    DeferringDelivery([&] { WakeSemaphoreLocked(key, semaphore); });
    return 0;
}

int Sem2Wait(UserSemaphore2* semaphore, const void* sizeArgument, const void* timeArgument, const void* caller) {
    std::optional<std::uint64_t> deadline;
    if (const int error = UmtxDeadline(sizeArgument, timeArgument, deadline); error != 0) {
        return error;
    }
    if (semaphore == nullptr) {
        return GUEST_EFAULT;
    }
    if (!IsAlignedAddress<std::uint32_t>(reinterpret_cast<std::uintptr_t>(semaphore))) {
        APS5_INVALID_ARG_EX;
    }
    bool faulted = false;
    const bool woken = WaitOnKeyUntil(reinterpret_cast<std::uintptr_t>(semaphore), [&] {
        const auto value = TryLoadAddressValue(&semaphore->count);
        if (!value) return faulted = true;
        std::uint32_t count = *value;
        std::atomic_ref<std::uint32_t> word(semaphore->count);
        for (;;) {
            if ((count & USEM_MAX_COUNT) != 0) return true;
            if (count == USEM_HAS_WAITERS || word.compare_exchange_strong(count, USEM_HAS_WAITERS)) return false;
        }
    }, deadline, caller);
    if (faulted) {
        return GUEST_EFAULT;
    }
    return woken ? 0 : GUEST_ETIMEDOUT;
}

int Sem2Wake(UserSemaphore2* semaphore) {
    if (semaphore == nullptr) {
        return GUEST_EFAULT;
    }
    if (!IsAlignedAddress<std::uint32_t>(reinterpret_cast<std::uintptr_t>(semaphore))) {
        APS5_INVALID_ARG_EX;
    }
    if (!TryLoadAddressValue(&semaphore->flags)) {
        return GUEST_EFAULT;
    }
    const auto key = reinterpret_cast<std::uintptr_t>(semaphore);
    DeferringDelivery([&] {
        auto& bucket = BucketOf(key);
        std::lock_guard<std::mutex> lock(bucket.mutex);
        const auto entry = bucket.waiters.find(key);
        if (entry == bucket.waiters.end()) {
            return;
        }
        auto& queue = entry->second;
        if (queue.size() == 1) {
            std::atomic_ref<std::uint32_t>(semaphore->count).fetch_and(~USEM_HAS_WAITERS);
        }
        WakeAddressWaiter(queue, bucket.lastSequence);
        if (queue.empty()) {
            bucket.waiters.erase(entry);
        }
    });
    return 0;
}

int MutexWake2(void* object, std::uint64_t value) {
    const auto flags = static_cast<std::uint32_t>(value);
    const std::uint32_t protocol = flags & (UMUTEX_PRIO_INHERIT | UMUTEX_PRIO_PROTECT);
    if (protocol == (UMUTEX_PRIO_INHERIT | UMUTEX_PRIO_PROTECT)) {
        return GUEST_EINVAL;
    }
    if ((flags & UMUTEX_ROBUST) != 0 && protocol != 0) {
        NotImplemented_nid_no_patch("_umtx_op MUTEX_WAKE2 on a robust priority mutex");
    }
    const auto key = reinterpret_cast<std::uintptr_t>(object);
    DeferringDelivery([&] {
        auto& bucket = BucketOf(key);
        std::lock_guard<std::mutex> lock(bucket.mutex);
        const auto entry = bucket.waiters.find(key);
        if (entry == bucket.waiters.end()) {
            return;
        }
        auto& queue = entry->second;
        std::atomic_ref<std::uint32_t> owner(static_cast<UserMutex*>(object)->owner);
        std::uint32_t current = owner.load();
        while ((current & UMUTEX_CONTESTED) == 0 && (queue.size() > 1 || (current & ~UMUTEX_CONTESTED) != 0) &&
               !owner.compare_exchange_weak(current, current | UMUTEX_CONTESTED)) {
        }
        if ((current & ~UMUTEX_CONTESTED) != 0 && current != UMUTEX_RB_OWNERDEAD && current != UMUTEX_RB_NOTRECOV) {
            return;
        }
        WakeAddressWaiter(queue, bucket.lastSequence);
        if (queue.empty()) {
            bucket.waiters.erase(entry);
        }
    });
    return 0;
}

std::uint32_t CurrentOwnerId() {
    return static_cast<std::uint32_t>(scePthreadGetthreadid()) & ~UMUTEX_CONTESTED;
}

std::size_t WaiterCount(const WaiterBucket& bucket, std::uintptr_t key) {
    const auto entry = bucket.waiters.find(key);
    return entry == bucket.waiters.end() ? 0 : entry->second.size();
}

int CheckMutex(UserMutex* mutex) {
    if (mutex == nullptr) {
        return GUEST_EFAULT;
    }
    if (!IsAlignedAddress<std::uint32_t>(reinterpret_cast<std::uintptr_t>(mutex))) {
        APS5_INVALID_ARG_EX;
    }
    return 0;
}

bool TryAcquireMutex(UserMutex* mutex, std::uint32_t id, int& error) {
    std::atomic_ref<std::uint32_t> owner(mutex->owner);
    std::uint32_t current = owner.load();
    for (;;) {
        if (current == UMUTEX_RB_OWNERDEAD) {
            if (owner.compare_exchange_weak(current, id | UMUTEX_CONTESTED)) {
                error = GUEST_EOWNERDEAD;
                return true;
            }
            continue;
        }
        if (current == UMUTEX_RB_NOTRECOV) {
            error = GUEST_ENOTRECOVERABLE;
            return true;
        }
        if (current == UMUTEX_UNOWNED || current == UMUTEX_CONTESTED) {
            if (owner.compare_exchange_weak(current, id | current)) {
                error = 0;
                return true;
            }
            continue;
        }
        if ((current & ~UMUTEX_CONTESTED) == id) {
            error = 0;
            return true;
        }
        error = GUEST_EBUSY;
        return false;
    }
}

bool MarkContested(UserMutex* mutex) {
    std::atomic_ref<std::uint32_t> owner(mutex->owner);
    std::uint32_t current = owner.load();
    while (current != UMUTEX_UNOWNED && (current & UMUTEX_CONTESTED) == 0 && !owner.compare_exchange_weak(current, current | UMUTEX_CONTESTED)) {
    }
    return (current & ~UMUTEX_CONTESTED) != 0 && current != UMUTEX_RB_OWNERDEAD && current != UMUTEX_RB_NOTRECOV;
}

int MutexTrylock(UserMutex* mutex) {
    if (const int error = CheckMutex(mutex); error != 0) {
        return error;
    }
    if ((std::atomic_ref<std::uint32_t>(mutex->flags).load() & UMUTEX_PRIO_PROTECT) != 0) {
        return GUEST_EINVAL;
    }
    int error = 0;
    TryAcquireMutex(mutex, CurrentOwnerId(), error);
    return error;
}

int MutexLock(UserMutex* mutex, bool acquire, const void* sizeArgument, const void* timeArgument, const void* caller) {
    if (const int error = CheckMutex(mutex); error != 0) {
        return error;
    }
    if ((std::atomic_ref<std::uint32_t>(mutex->flags).load() & UMUTEX_PRIO_PROTECT) != 0) {
        return GUEST_EINVAL;
    }
    std::optional<std::uint64_t> deadline;
    if (const int error = UmtxDeadline(sizeArgument, timeArgument, deadline); error != 0) {
        return error;
    }
    const std::uint32_t id = CurrentOwnerId();
    if (!acquire && (std::atomic_ref<std::uint32_t>(mutex->flags).load() & UMUTEX_PRIO_INHERIT) != 0) {
        int error = 0;
        TryAcquireMutex(mutex, id, error);
        return error;
    }
    const auto key = reinterpret_cast<std::uintptr_t>(&mutex->owner);
    for (;;) {
        bool done = false;
        bool retry = false;
        int error = 0;
        const bool woken = WaitOnKeyUntil(key, [&] {
            if (acquire) {
                done = TryAcquireMutex(mutex, id, error);
            } else {
                const std::uint32_t current = std::atomic_ref<std::uint32_t>(mutex->owner).load();
                done = current == UMUTEX_UNOWNED || current == UMUTEX_CONTESTED || current == UMUTEX_RB_OWNERDEAD || current == UMUTEX_RB_NOTRECOV;
            }
            retry = !done && !MarkContested(mutex);
            return done || retry;
        }, deadline, caller);
        if (done) {
            return error;
        }
        if (retry) {
            continue;
        }
        if (!woken) {
            return GUEST_ETIMEDOUT;
        }
        if (!acquire) {
            return 0;
        }
    }
}

std::uint32_t UnlockedOwner(std::uint32_t flags, bool ownerDied) {
    if (ownerDied) {
        return UMUTEX_RB_OWNERDEAD;
    }
    return (flags & UMUTEX_NONCONSISTENT) != 0 ? UMUTEX_RB_NOTRECOV : UMUTEX_UNOWNED;
}

int MutexUnlock(UserMutex* mutex, bool ownerDied = false) {
    if (const int error = CheckMutex(mutex); error != 0) {
        return error;
    }
    const std::uint32_t flags = std::atomic_ref<std::uint32_t>(mutex->flags).load();
    if ((flags & (UMUTEX_PRIO_INHERIT | UMUTEX_PRIO_PROTECT)) == (UMUTEX_PRIO_INHERIT | UMUTEX_PRIO_PROTECT)) {
        return GUEST_EINVAL;
    }
    std::atomic_ref<std::uint32_t> owner(mutex->owner);
    if ((owner.load() & ~UMUTEX_CONTESTED) != CurrentOwnerId()) {
        return GUEST_EPERM;
    }
    if ((flags & UMUTEX_PRIO_PROTECT) != 0) {
        NotImplemented_nid_no_patch("_umtx_op unlock of a priority-protected umutex");
    }
    const auto key = reinterpret_cast<std::uintptr_t>(&mutex->owner);
    DeferringDelivery([&] {
        auto& bucket = BucketOf(key);
        std::lock_guard<std::mutex> lock(bucket.mutex);
        owner.store(UnlockedOwner(flags, ownerDied) | (WaiterCount(bucket, key) > 1 ? UMUTEX_CONTESTED : UMUTEX_UNOWNED));
        WakeWaiters(bucket, key, 1, false);
    });
    return 0;
}

int MutexWake(UserMutex* mutex) {
    if (const int error = CheckMutex(mutex); error != 0) {
        return error;
    }
    std::atomic_ref<std::uint32_t> owner(mutex->owner);
    const std::uint32_t current = owner.load();
    if ((current & ~UMUTEX_CONTESTED) != 0 && current != UMUTEX_RB_OWNERDEAD && current != UMUTEX_RB_NOTRECOV) {
        return 0;
    }
    const auto key = reinterpret_cast<std::uintptr_t>(&mutex->owner);
    DeferringDelivery([&] {
        auto& bucket = BucketOf(key);
        std::lock_guard<std::mutex> lock(bucket.mutex);
        if (WaiterCount(bucket, key) <= 1) {
            std::uint32_t contested = UMUTEX_CONTESTED;
            owner.compare_exchange_strong(contested, UMUTEX_UNOWNED);
        }
        WakeWaiters(bucket, key, 1, false);
    });
    return 0;
}

int ConditionDeadline(UserCondition* condition, std::uint64_t flags, const void* timeArgument, std::optional<std::uint64_t>& deadlineNanos) {
    deadlineNanos.reset();
    if (timeArgument == nullptr) {
        return 0;
    }
    const auto timeout = *static_cast<const KernelTimespec*>(timeArgument);
    if (timeout.tv_sec < 0 || timeout.tv_nsec < 0 || timeout.tv_nsec >= NANOS_PER_SECOND) {
        return GUEST_EINVAL;
    }
    std::uint64_t remaining = 0;
    if ((flags & CVWAIT_ABSTIME) == 0) {
        remaining = SaturatingNanos(timeout.tv_sec, timeout.tv_nsec);
    } else {
        const int clock = (flags & CVWAIT_CLOCKID) != 0 ? static_cast<int>(std::atomic_ref<std::uint32_t>(condition->clockId).load()) : GUEST_CLOCK_REALTIME;
        KernelTimespec now{};
        clock_gettime_nid_postfix(clock, &now);
        remaining = SaturatingNanos(timeout.tv_sec - now.tv_sec, timeout.tv_nsec - now.tv_nsec);
    }
    if (remaining < UNBOUNDED_WAIT_NANOS) {
        deadlineNanos = TimedWait::NowNanos() + remaining;
    }
    return 0;
}

int ConditionWait(UserCondition* condition, UserMutex* mutex, std::uint64_t flags, const void* timeArgument, const void* caller) {
    if (condition == nullptr) {
        return GUEST_EFAULT;
    }
    if (const int error = CheckMutex(mutex); error != 0) {
        return error;
    }
    std::optional<std::uint64_t> deadline;
    if (const int error = ConditionDeadline(condition, flags, timeArgument, deadline); error != 0) {
        return error;
    }
    if ((std::atomic_ref<std::uint32_t>(mutex->flags).load() & (UMUTEX_PRIO_INHERIT | UMUTEX_PRIO_PROTECT)) == UMUTEX_PRIO_PROTECT &&
        (std::atomic_ref<std::uint32_t>(mutex->owner).load() & ~UMUTEX_CONTESTED) == CurrentOwnerId()) {
        NotImplemented_nid_no_patch("_umtx_op condition wait on a priority-protected umutex");
    }
    const auto key = reinterpret_cast<std::uintptr_t>(condition);
    auto& bucket = BucketOf(key);
    AddressWaiter waiter;
    int error = 0;
    bool woken = false;
    std::optional<std::chrono::nanoseconds> waited;
    DeferringDelivery([&] {
        std::unique_lock<std::mutex> lock(bucket.mutex);
        std::atomic_ref<std::uint32_t>(condition->hasWaiters).store(1);
        waiter.sequence = ++bucket.lastSequence;
        auto& queue = bucket.waiters[key];
        const auto position = queue.insert(queue.end(), &waiter);
        AddressWaiterExit exitContext{&bucket, key, &queue, position, &waiter, condition};
        TimedWait::ThreadExitCleanup exitCleanup;
        exitCleanup.Register(RemoveAddressWaiterOnThreadExit, &exitContext);
        lock.unlock();
        error = MutexUnlock(mutex);
        lock.lock();
        if (error == 0) {
            const auto isWoken = [&] { return waiter.wakeLimit.has_value(); };
            const auto waitStart = std::chrono::steady_clock::now();
            if (!deadline) {
                waiter.condition.Wait(lock, isWoken);
            } else {
                waiter.condition.WaitUntil(lock, *deadline, isWoken);
            }
            exitCleanup.Unregister();
            waited = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - waitStart);
        }
        woken = waiter.wakeLimit.has_value();
        if (!woken) {
            auto& current = bucket.waiters[key];
            current.erase(position);
            if (current.empty()) {
                bucket.waiters.erase(key);
                std::atomic_ref<std::uint32_t>(condition->hasWaiters).store(0);
            }
        }
    });
    if (waited) {
        KernelTraceWait_nid_postfix("cv", caller, static_cast<std::uint64_t>(waited->count()), !woken);
    }
    if (error != 0) {
        return error;
    }
    return woken ? 0 : GUEST_ETIMEDOUT;
}

int ConditionWake(UserCondition* condition, bool all) {
    if (condition == nullptr) {
        return GUEST_EFAULT;
    }
    const auto key = reinterpret_cast<std::uintptr_t>(condition);
    DeferringDelivery([&] {
        auto& bucket = BucketOf(key);
        std::lock_guard<std::mutex> lock(bucket.mutex);
        const auto entry = bucket.waiters.find(key);
        if (entry == bucket.waiters.end()) {
            std::atomic_ref<std::uint32_t>(condition->hasWaiters).store(0);
            return;
        }
        auto& queue = entry->second;
        do {
            WakeAddressWaiter(queue, bucket.lastSequence);
        } while (all && !queue.empty());
        if (queue.empty()) {
            bucket.waiters.erase(entry);
            std::atomic_ref<std::uint32_t>(condition->hasWaiters).store(0);
        }
    });
    return 0;
}

int CheckRwlock(UserRwlock* rwlock) {
    if (rwlock == nullptr) {
        return GUEST_EFAULT;
    }
    if (!IsAlignedAddress<std::uint32_t>(reinterpret_cast<std::uintptr_t>(rwlock))) {
        APS5_INVALID_ARG_EX;
    }
    return 0;
}

void ClearRwlockBits(UserRwlock* rwlock, std::uint32_t bits) {
    std::atomic_ref<std::uint32_t>(rwlock->state).fetch_and(~bits);
}

struct RwlockWait {
    UserRwlock* rwlock;
    bool writer;
    std::atomic_ref<std::uint32_t> blocked;
    std::uintptr_t key;
    std::uint32_t waiterBit;

    void WakeEligibleReaders() const {
        constexpr auto waiterState = URWLOCK_WRITE_OWNER | URWLOCK_WRITE_WAITERS | URWLOCK_READ_WAITERS;
        if ((std::atomic_ref<std::uint32_t>(rwlock->state).load() & waiterState) == URWLOCK_READ_WAITERS) {
            WakeAddress(reinterpret_cast<std::uintptr_t>(&rwlock->state), std::numeric_limits<std::int32_t>::max(), false);
        }
    }

    void Finish(bool woken) const {
        std::atomic_ref<std::uint32_t> state(rwlock->state);
        std::uint32_t left;
        {
            std::lock_guard<std::mutex> lock(BucketOf(key).mutex);
            left = blocked.fetch_sub(1) - 1;
            if (left == 0 && (writer || woken)) {
                ClearRwlockBits(rwlock, waiterBit);
                if (blocked.load() != 0) {
                    std::uint32_t current = state.load();
                    while ((current & waiterBit) == 0 && !state.compare_exchange_weak(current, current | waiterBit)) {
                    }
                }
            }
        }
        if (!woken && writer && left == 0) WakeEligibleReaders();
    }
};

void RemoveRwlockWaiterOnThreadExit(void* raw) {
    static_cast<RwlockWait*>(raw)->Finish(false);
}

void PassRwlockWakeOnThreadExit(void* raw) {
    const auto& wait = *static_cast<RwlockWait*>(raw);
    if (WakeAddress(wait.key, 1, false) == 0) wait.WakeEligibleReaders();
}

int RwlockLock(UserRwlock* rwlock, bool writer, std::uint64_t operationFlags, const void* sizeArgument, const void* timeArgument, const void* caller) {
    if (const int error = CheckRwlock(rwlock); error != 0) {
        return error;
    }
    std::optional<std::uint64_t> deadline;
    if (const int error = UmtxDeadline(sizeArgument, timeArgument, deadline); error != 0) {
        return error;
    }
    std::atomic_ref<std::uint32_t> state(rwlock->state);
    std::atomic_ref<std::uint32_t> blocked(writer ? rwlock->blockedWriters : rwlock->blockedReaders);
    const std::uint32_t waiterBit = writer ? URWLOCK_WRITE_WAITERS : URWLOCK_READ_WAITERS;
    const bool preferReader = ((std::atomic_ref<std::uint32_t>(rwlock->flags).load() | operationFlags) & URWLOCK_PREFER_READER) != 0;
    const auto key = reinterpret_cast<std::uintptr_t>(writer ? &rwlock->blockedWriters : &rwlock->state);
    RwlockWait wait{rwlock, writer, blocked, key, waiterBit};
    TimedWait::ThreadExitCleanup retryWake;
    for (;;) {
        int error = 0;
        bool done = false;
        TimedWait::ThreadExitCleanup exitCleanup;
        const bool woken = WaitOnKeyUntil(key, [&] {
            retryWake.Unregister();
            std::uint32_t current = state.load();
            for (;;) {
                const bool free = writer ? (current & (URWLOCK_WRITE_OWNER | URWLOCK_MAX_READERS)) == 0
                                         : (current & URWLOCK_WRITE_OWNER) == 0 && (preferReader || (current & URWLOCK_WRITE_WAITERS) == 0);
                if (!free) {
                    if ((current & waiterBit) == 0 && !state.compare_exchange_weak(current, current | waiterBit)) {
                        continue;
                    }
                    break;
                }
                if (!writer && (current & URWLOCK_MAX_READERS) == URWLOCK_MAX_READERS) {
                    error = GUEST_EAGAIN;
                    done = true;
                    return true;
                }
                if (state.compare_exchange_weak(current, writer ? current | URWLOCK_WRITE_OWNER : current + 1)) {
                    done = true;
                    return true;
                }
            }
            blocked.fetch_add(1);
            exitCleanup.Register(RemoveRwlockWaiterOnThreadExit, &wait);
            return false;
        }, deadline, caller, [&] {
            if (writer) retryWake.Register(PassRwlockWakeOnThreadExit, &wait);
        });
        if (done) {
            return error;
        }
        DeferringDelivery([&] {
            exitCleanup.Unregister();
            wait.Finish(woken);
        });
        if (!woken) {
            return GUEST_ETIMEDOUT;
        }
    }
}

int RwlockUnlock(UserRwlock* rwlock) {
    if (const int error = CheckRwlock(rwlock); error != 0) {
        return error;
    }
    std::atomic_ref<std::uint32_t> state(rwlock->state);
    std::uint32_t current = state.load();
    std::uint32_t next = 0;
    do {
        if ((current & URWLOCK_WRITE_OWNER) != 0) {
            next = current & ~URWLOCK_WRITE_OWNER;
        } else if ((current & URWLOCK_MAX_READERS) != 0) {
            next = current - 1;
        } else {
            return GUEST_EPERM;
        }
    } while (!state.compare_exchange_weak(current, next));
    if ((next & URWLOCK_MAX_READERS) != 0) {
        return 0;
    }
    const bool preferReader = (std::atomic_ref<std::uint32_t>(rwlock->flags).load() & URWLOCK_PREFER_READER) != 0;
    const bool writers = (next & URWLOCK_WRITE_WAITERS) != 0;
    const bool readers = (next & URWLOCK_READ_WAITERS) != 0;
    if (writers && (!preferReader || !readers)) {
        WakeAddress(reinterpret_cast<std::uintptr_t>(&rwlock->blockedWriters), 1, false);
    } else if (readers) {
        if (WakeAddress(reinterpret_cast<std::uintptr_t>(&rwlock->state), std::numeric_limits<std::int32_t>::max(), false) == 0 && writers) {
            WakeAddress(reinterpret_cast<std::uintptr_t>(&rwlock->blockedWriters), 1, false);
        }
    }
    return 0;
}

constexpr int UMTX_OP_SHM = 25;
constexpr std::uint32_t UMTX_SHM_CREAT = 0x0001;
constexpr std::uint32_t UMTX_SHM_LOOKUP = 0x0002;
constexpr std::uint32_t UMTX_SHM_DESTROY = 0x0004;
constexpr std::uint32_t UMTX_SHM_ALIVE = 0x0008;
constexpr int GUEST_ESRCH = 3;
constexpr int GUEST_EBADF = 9;
constexpr int GUEST_ENOTTY = 25;
constexpr int GUEST_O_RDWR = 0x0002;
constexpr int GUEST_O_CLOEXEC = 0x00100000;
constexpr int GUEST_F_DUPFD = 0;
constexpr int GUEST_F_SETFD = 2;
constexpr int GUEST_FD_CLOEXEC = 1;

struct ShmIdentity {
    std::uint32_t device;
    std::uint32_t inode;
    bool operator==(const ShmIdentity&) const = default;
};

struct ShmRegistration {
    int descriptor;
    ShmIdentity identity;
};

std::mutex g_shmMutex;
std::unordered_map<std::uintptr_t, ShmRegistration> g_shmRegistry;
std::vector<ShmIdentity> g_shmDestroyed;

std::optional<ShmIdentity> DescriptorIdentity(int descriptor) {
    FileStat status{};
    if (_fstat_nid_postfix(descriptor, &status) != 0) {
        return std::nullopt;
    }
    return ShmIdentity{status.st_dev, status.st_ino};
}

std::optional<ShmIdentity> MappedIdentity(void* address) {
    const auto start = reinterpret_cast<std::uintptr_t>(address);
#ifdef __linux__
    std::FILE* maps = std::fopen("/proc/self/maps", "re");
    if (maps == nullptr) {
        NotImplemented_nid_no_patch("_umtx_op UMTX_SHM_ALIVE without /proc/self/maps");
    }
    std::optional<ShmIdentity> identity;
    char line[4096];
    while (std::fgets(line, sizeof(line), maps) != nullptr) {
        unsigned long begin = 0;
        unsigned long end = 0;
        unsigned int major = 0;
        unsigned int minor = 0;
        unsigned long inode = 0;
        if (std::sscanf(line, "%lx-%lx %*s %*s %x:%x %lu", &begin, &end, &major, &minor, &inode) == 5 && begin <= start && start < end) {
            if (inode != 0) {
                identity = ShmIdentity{static_cast<std::uint32_t>(makedev(major, minor)), static_cast<std::uint32_t>(inode)};
            }
            break;
        }
    }
    std::fclose(maps);
    return identity;
#elif defined(__APPLE__)
    proc_regionwithpathinfo region{};
    if (proc_pidinfo(getpid(), PROC_PIDREGIONPATHINFO, start, &region, sizeof(region)) != static_cast<int>(sizeof(region))) {
        return std::nullopt;
    }
    const auto& info = region.prp_prinfo;
    if (start < info.pri_address || start - info.pri_address >= info.pri_size || region.prp_vip.vip_vi.vi_stat.vst_ino == 0) {
        return std::nullopt;
    }
    return ShmIdentity{static_cast<std::uint32_t>(region.prp_vip.vip_vi.vi_stat.vst_dev), static_cast<std::uint32_t>(region.prp_vip.vip_vi.vi_stat.vst_ino)};
#else
    (void)start;
    NotImplemented_nid_no_patch("_umtx_op UMTX_SHM_ALIVE on a host without a mapping query");
#endif
}

bool ShmKeyWritable(void* address) {
    if (!TryLoadAddressValue(static_cast<std::uint8_t*>(address))) {
        return false;
    }
    const auto range = GuestAllocations::GuestAllocationsLookup_nid_postfix(reinterpret_cast<std::uintptr_t>(address), false);
    return range == nullptr || range->writable;
}

int CreateShmRegistration(ShmRegistration& created) {
    const int descriptor = shm_open_nid_postfix(reinterpret_cast<const char*>(1), GUEST_O_RDWR | GUEST_O_CLOEXEC, 0);
    if (descriptor < 0) {
        return *__error_nid_postfix();
    }
    std::optional<ShmIdentity> identity;
    if (ftruncate_nid_postfix(descriptor, static_cast<std::int64_t>(PS5_PAGE_SIZE)) != 0 || !(identity = DescriptorIdentity(descriptor))) {
        const int error = *__error_nid_postfix();
        close_nid_postfix(descriptor);
        return error;
    }
    created = ShmRegistration{descriptor, *identity};
    std::erase(g_shmDestroyed, *identity);
    return 0;
}

int OpenShmRegistration(const ShmRegistration& registration, int& descriptor) {
    descriptor = fcntl_nid_postfix(registration.descriptor, GUEST_F_DUPFD, 0);
    if (descriptor >= 0 && DescriptorIdentity(descriptor) == registration.identity) {
        if (fcntl_nid_postfix(descriptor, GUEST_F_SETFD, GUEST_FD_CLOEXEC) == 0) {
            return 0;
        }
        const int error = *__error_nid_postfix();
        close_nid_postfix(descriptor);
        return error;
    }
    if (descriptor >= 0) {
        close_nid_postfix(descriptor);
    } else if (const int error = *__error_nid_postfix(); error != GUEST_EBADF) {
        return error;
    }
    NotImplemented_nid_no_patch("_umtx_op UMTX_OP_SHM after the title closed the registry descriptor");
}

int UmtxShm(void* address, std::uint64_t value, int& descriptor) {
    const auto flags = static_cast<std::uint32_t>(value);
    const auto operation = flags & (UMTX_SHM_CREAT | UMTX_SHM_LOOKUP | UMTX_SHM_DESTROY | UMTX_SHM_ALIVE);
    if (operation == 0 || (operation & (operation - 1)) != 0) {
        return GUEST_EINVAL;
    }
    if (operation == UMTX_SHM_ALIVE) {
        if (!TryLoadAddressValue(static_cast<std::uint8_t*>(address))) {
            return GUEST_EFAULT;
        }
        std::lock_guard<std::mutex> lock(g_shmMutex);
        if (g_shmDestroyed.empty()) {
            return 0;
        }
        const auto backing = MappedIdentity(address);
        return backing && std::find(g_shmDestroyed.begin(), g_shmDestroyed.end(), *backing) != g_shmDestroyed.end() ? GUEST_ENOTTY : 0;
    }
    if (!ShmKeyWritable(address)) {
        return GUEST_EFAULT;
    }
    const auto key = reinterpret_cast<std::uintptr_t>(address);
    std::lock_guard<std::mutex> lock(g_shmMutex);
    auto found = g_shmRegistry.find(key);
    if (operation == UMTX_SHM_CREAT && found == g_shmRegistry.end()) {
        ShmRegistration created{};
        if (const int error = CreateShmRegistration(created); error != 0) {
            return error;
        }
        found = g_shmRegistry.emplace(key, created).first;
    }
    if (found == g_shmRegistry.end()) {
        return GUEST_ESRCH;
    }
    if (operation == UMTX_SHM_DESTROY) {
        const ShmRegistration destroyed = found->second;
        g_shmRegistry.erase(found);
        g_shmDestroyed.push_back(destroyed.identity);
        if (DescriptorIdentity(destroyed.descriptor) == destroyed.identity) {
            close_nid_postfix(destroyed.descriptor);
        }
        return 0;
    }
    return OpenShmRegistration(found->second, descriptor);
}

int SetRobustLists(std::uint64_t size, const void* parameters) {
    RobustListsParams lists{};
    if (size > sizeof(lists)) {
        return GUEST_EINVAL;
    }
    if (size != 0 && !GuestCopyIn_nid_no_patch(&lists, parameters, static_cast<std::size_t>(size))) {
        return GUEST_EFAULT;
    }
    robustLists = lists;
    return 0;
}

bool ReadGuestPointer(std::uintptr_t address, std::uintptr_t& value) {
    return GuestCopyIn_nid_no_patch(&value, reinterpret_cast<const void*>(address), sizeof(value));
}

int ReleaseRobustMutex(std::uintptr_t address, std::uintptr_t* next, bool inactive) {
    UserMutex mutex;
    if (!GuestCopyIn_nid_no_patch(&mutex, reinterpret_cast<const void*>(address), sizeof(mutex))) {
        return GUEST_EFAULT;
    }
    if (next != nullptr) {
        *next = mutex.robustLink;
    }
    if ((mutex.flags & UMUTEX_ROBUST) == 0) {
        return GUEST_EINVAL;
    }
    if ((mutex.owner & ~UMUTEX_CONTESTED) != CurrentOwnerId()) {
        return inactive ? 0 : GUEST_EINVAL;
    }
    if (!IsAlignedAddress<std::uint32_t>(address)) {
        return GUEST_EINVAL;
    }
    return MutexUnlock(reinterpret_cast<UserMutex*>(address), true);
}

void ReleaseRobustList(std::uintptr_t list, std::uintptr_t& inactive, const char* name) {
    if (list == 0) {
        return;
    }
    std::uintptr_t entry = 0;
    int error = ReadGuestPointer(list, entry) ? 0 : GUEST_EFAULT;
    int index = 0;
    for (; error == 0 && entry != 0 && index < UMTX_MAX_ROBUST; ++index) {
        const bool isInactive = entry == inactive;
        if (isInactive) {
            inactive = 0;
        }
        error = ReleaseRobustMutex(entry, &entry, isInactive);
    }
    if (index == UMTX_MAX_ROBUST) {
        std::fprintf(stderr, "[umtx] thread %u reached umtx %smax rb %d\n", CurrentOwnerId(), name, UMTX_MAX_ROBUST);
    }
    if (error != 0) {
        std::fprintf(stderr, "[umtx] thread %u handling %srb error %d\n", CurrentOwnerId(), name, error);
    }
}

}  // namespace

void ThreadLifecycle::ReleaseRobustUmutexes() {
    const RobustListsParams lists = robustLists;
    robustLists = {};
    std::uintptr_t inactive = lists.inactive;
    if (std::uintptr_t current = 0; inactive != 0 && ReadGuestPointer(inactive, current)) {
        inactive = current;
    }
    ReleaseRobustList(lists.list, inactive, "");
    ReleaseRobustList(lists.privateList, inactive, "priv ");
    if (inactive != 0) {
        ReleaseRobustMutex(inactive, nullptr, true);
    }
}

extern "C" {

std::size_t APS5_Test_GetAddressWaiterCount(void* address) {
    const auto key = reinterpret_cast<std::uintptr_t>(address);
    auto& bucket = BucketOf(key);
    std::lock_guard lock(bucket.mutex);
    return WaiterCount(bucket, key);
}

int APS5_VABI sceKernelSyncOnAddressWait(std::uint64_t* address, std::uint64_t expected, KernelUseconds* timeout, const char* name) {
    (void)name;
    return WaitOnAddress(address, expected, timeout, __builtin_return_address(0));
}

int APS5_VABI sceKernelSyncOnAddressWait8(std::uint8_t* address, std::uint8_t expected, KernelUseconds* timeout, const char* name) {
    (void)name;
    return WaitOnAddress(address, expected, timeout, __builtin_return_address(0));
}

int APS5_VABI sceKernelSyncOnAddressWait16(std::uint16_t* address, std::uint16_t expected, KernelUseconds* timeout, const char* name) {
    (void)name;
    return WaitOnAddress(address, expected, timeout, __builtin_return_address(0));
}

int APS5_VABI sceKernelSyncOnAddressWait32(std::uint32_t* address, std::uint32_t expected, KernelUseconds* timeout, const char* name) {
    (void)name;
    return WaitOnAddress(address, expected, timeout, __builtin_return_address(0));
}

int APS5_VABI sceKernelSyncOnAddressWait64(std::uint64_t* address, std::uint64_t expected, KernelUseconds* timeout, const char* name) {
    (void)name;
    return WaitOnAddress(address, expected, timeout, __builtin_return_address(0));
}

int APS5_VABI sceKernelSyncOnAddressWake(void* address, std::int32_t count) {
    return WakeAddress(reinterpret_cast<std::uintptr_t>(address), count, true);
}

int APS5_VABI _umtx_op_nid_postfix(void* object, int operation, std::uint64_t value, void* sizeArgument, void* timeArgument) {
    const void* caller = __builtin_return_address(0);
    int error = 0;
    switch (operation) {
        case UMTX_OP_WAIT:
            error = UmtxWait<std::uint64_t>(object, value, sizeArgument, timeArgument, caller);
            break;
        case UMTX_OP_WAIT_UINT:
        case UMTX_OP_WAIT_UINT_PRIVATE:
            error = UmtxWait<std::uint32_t>(object, value, sizeArgument, timeArgument, caller);
            break;
        case UMTX_OP_WAKE:
        case UMTX_OP_WAKE_PRIVATE:
            error = UmtxWake(object, value, operation == UMTX_OP_WAKE_PRIVATE);
            break;
        case UMTX_OP_NWAKE_PRIVATE:
            error = UmtxNwakePrivate(object, value);
            break;
        case UMTX_OP_ROBUST_LISTS:
            error = SetRobustLists(value, sizeArgument);
            break;
        case UMTX_OP_SEM_WAIT:
            error = SemWait(static_cast<UserSemaphore*>(object), sizeArgument, timeArgument, caller);
            break;
        case UMTX_OP_SEM_WAKE:
            error = SemWake(static_cast<UserSemaphore*>(object));
            break;
        case UMTX_OP_SEM2_WAIT:
            error = Sem2Wait(static_cast<UserSemaphore2*>(object), sizeArgument, timeArgument, caller);
            break;
        case UMTX_OP_SEM2_WAKE:
            error = Sem2Wake(static_cast<UserSemaphore2*>(object));
            break;
        case UMTX_OP_MUTEX_WAKE2:
            error = MutexWake2(object, value);
            break;
        case UMTX_OP_MUTEX_TRYLOCK:
            error = MutexTrylock(static_cast<UserMutex*>(object));
            break;
        case UMTX_OP_MUTEX_LOCK:
        case UMTX_OP_MUTEX_WAIT:
            error = MutexLock(static_cast<UserMutex*>(object), operation == UMTX_OP_MUTEX_LOCK, sizeArgument, timeArgument, caller);
            break;
        case UMTX_OP_MUTEX_UNLOCK:
            error = MutexUnlock(static_cast<UserMutex*>(object));
            break;
        case UMTX_OP_MUTEX_WAKE:
            error = MutexWake(static_cast<UserMutex*>(object));
            break;
        case UMTX_OP_SET_CEILING: {
            std::optional<std::uint32_t> flags;
            if (object != nullptr) {
                flags = TryLoadAddressValue(reinterpret_cast<std::uint32_t*>(static_cast<unsigned char*>(object) + offsetof(UserMutex, flags)));
            }
            if (!flags) {
                error = GUEST_EFAULT;
            } else if ((*flags & UMUTEX_PRIO_PROTECT) == 0) {
                error = GUEST_EINVAL;
            } else {
                NotImplemented_nid_no_patch("_umtx_op ceiling of a priority-protected umutex");
            }
            break;
        }
        case UMTX_OP_CV_WAIT:
            error = ConditionWait(static_cast<UserCondition*>(object), static_cast<UserMutex*>(sizeArgument), value, timeArgument, caller);
            break;
        case UMTX_OP_CV_SIGNAL:
        case UMTX_OP_CV_BROADCAST:
            error = ConditionWake(static_cast<UserCondition*>(object), operation == UMTX_OP_CV_BROADCAST);
            break;
        case UMTX_OP_RW_RDLOCK:
        case UMTX_OP_RW_WRLOCK:
            error = RwlockLock(static_cast<UserRwlock*>(object), operation == UMTX_OP_RW_WRLOCK, value, sizeArgument, timeArgument, caller);
            break;
        case UMTX_OP_RW_UNLOCK:
            error = RwlockUnlock(static_cast<UserRwlock*>(object));
            break;
        case UMTX_OP_SHM: {
            int result = 0;
            error = UmtxShm(sizeArgument, value, result);
            if (error == 0) {
                return result;
            }
            break;
        }
        case UMTX_OP_MEASURED_NOOP:
            break;
        default:
            if (operation < 0 || operation >= UMTX_OP_MAX) {
                error = GUEST_EINVAL;
            } else if (operation <= UMTX_OP_RESERVED1) {
                error = GUEST_EOPNOTSUPP;
            } else {
                NotImplemented_nid_no_patch(("_umtx_op operation " + std::to_string(operation)).c_str());
            }
            break;
    }
    if (error == 0) {
        return 0;
    }
    *__error_nid_postfix() = error;
    return -1;
}

}
