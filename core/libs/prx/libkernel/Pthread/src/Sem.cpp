#include "prx/libkernel/include/Api.hpp"
#include "../include/Pthread.hpp"
#include "../include/Cancel.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/PrimedSharedMutex.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

constexpr int sceBusy = static_cast<int>(0x80020010u);
constexpr int sceTimedOut = static_cast<int>(0x8002003cu);
constexpr int sceSemValueMax = 0x7fffffff;
constexpr std::size_t SemShardCount = 64;

struct alignas(64) SemShard {
    PrimedSharedMutex mutex;
    std::vector<std::pair<PthreadSemPrivate*, std::shared_ptr<PthreadSemPrivate>>> entries;
};

std::array<SemShard, SemShardCount> semShards;
alignas(64) std::atomic<std::uint64_t> semDestroyEpoch{0};

SemShard& shardFor(PthreadSemPrivate* handle) {
    const auto bits = reinterpret_cast<std::uintptr_t>(handle) >> 4;
    const auto index = (bits * 11400714819323198485ull) >> 58;
    return semShards[index];
}

PthreadSem destroyedSem() {
    return reinterpret_cast<PthreadSem>(std::uintptr_t{2});
}

struct ResolvedSem {
    std::shared_ptr<PthreadSemPrivate> owner;
    int error = 0;
};

ResolvedSem resolveSem(PthreadSem* sem) {
    if (!sem)
        throw std::invalid_argument("Semaphore pointer is null");
    std::uint64_t epochBefore = semDestroyEpoch.load(std::memory_order_acquire);
    PthreadSem current = nullptr;
    if (!GuestCopyIn_nid_no_patch(&current, sem, sizeof(current)))
        return {nullptr, SCE_KERNEL_ERROR_EFAULT};
    for (;;) {
        if (!current || current == destroyedSem())
            throw std::runtime_error("Semaphore is not initialized or has been destroyed");
        auto& shard = shardFor(current);
        std::shared_lock lock(shard.mutex);
        if (semDestroyEpoch.load(std::memory_order_acquire) != epochBefore) {
            const std::uint64_t nextEpoch = semDestroyEpoch.load(std::memory_order_acquire);
            PthreadSem confirmed = nullptr;
            if (!GuestCopyIn_nid_no_patch(&confirmed, sem, sizeof(confirmed)))
                return {nullptr, SCE_KERNEL_ERROR_EFAULT};
            if (confirmed != current) {
                current = confirmed;
                epochBefore = nextEpoch;
                continue;
            }
        }
        for (const auto& entry : shard.entries) {
            if (entry.first == current)
                return {entry.second, 0};
        }
        throw std::runtime_error("Semaphore is not initialized or has been destroyed");
    }
}

struct SemaphoreWaitCleanupContext {
    std::shared_ptr<PthreadSemPrivate> owner;
    bool waiterRegistered = false;
};

static const auto CleanupSemaphoreWait = [](void* argument) APS5_VABI {
    auto* context = static_cast<SemaphoreWaitCleanupContext*>(argument);
    if (!context || !context->owner)
        return;
    auto* owner = context->owner.get();
    if (context->waiterRegistered) {
        std::lock_guard lock(owner->_mutex);
        if (owner->_waiters > 0)
            --owner->_waiters;
        context->waiterRegistered = false;
    }
    context->owner.reset();
};

void finishSemaphoreWait(PthreadSemPrivate* sem, SemaphoreWaitCleanupContext& context, void* cleanupMark) {
    if (context.waiterRegistered) {
        --sem->_waiters;
        context.waiterRegistered = false;
    }
    ThreadCancel::CleanupRestore(cleanupMark);
}

}

extern "C" {

int APS5_VABI scePthreadSemInit(PthreadSem* sem, int flag, unsigned int value, const char* name) {
    if (!sem)
        throw std::invalid_argument("Semaphore pointer is null");
    if (value > static_cast<unsigned int>(sceSemValueMax))
        return SCE_KERNEL_ERROR_EINVAL;
    (void)flag;
    (void)name;
    auto replacement = std::make_shared<PthreadSemPrivate>(value);
    PthreadSem handle = replacement.get();
    auto& shard = shardFor(handle);
    std::unique_lock lock(shard.mutex);
    if (!GuestCopyOut_nid_no_patch(sem, &handle, sizeof(handle)))
        return SCE_KERNEL_ERROR_EFAULT;
    shard.entries.emplace_back(handle, std::move(replacement));
    return 0;
}

int APS5_VABI scePthreadSemDestroy(PthreadSem* sem) {
    if (!sem)
        return SCE_KERNEL_ERROR_EINVAL;
    const int savedErrno = errno;
    std::uint64_t epochBefore = semDestroyEpoch.load(std::memory_order_acquire);
    PthreadSem current = nullptr;
    if (!GuestCopyIn_nid_no_patch(&current, sem, sizeof(current)) || !GuestWritable_nid_no_patch(sem, sizeof(*sem))) {
        errno = savedErrno;
        return SCE_KERNEL_ERROR_EFAULT;
    }
    errno = savedErrno;
    for (;;) {
        if (current == destroyedSem())
            return SCE_KERNEL_ERROR_EINVAL;
        if (!current)
            throw std::runtime_error("Semaphore is not initialized");
        auto& shard = shardFor(current);
        std::unique_lock registryLock(shard.mutex);
        if (semDestroyEpoch.load(std::memory_order_acquire) != epochBefore) {
            const std::uint64_t nextEpoch = semDestroyEpoch.load(std::memory_order_acquire);
            PthreadSem confirmed = nullptr;
            if (!GuestCopyIn_nid_no_patch(&confirmed, sem, sizeof(confirmed))) {
                errno = savedErrno;
                return SCE_KERNEL_ERROR_EFAULT;
            }
            errno = savedErrno;
            if (confirmed != current) {
                current = confirmed;
                epochBefore = nextEpoch;
                continue;
            }
        }
        std::size_t matchIndex = shard.entries.size();
        for (std::size_t i = 0; i < shard.entries.size(); ++i) {
            if (shard.entries[i].first == current) {
                matchIndex = i;
                break;
            }
        }
        if (matchIndex == shard.entries.size())
            return SCE_KERNEL_ERROR_EINVAL;
        const auto owner = shard.entries[matchIndex].second;
        const PthreadSem tombstone = destroyedSem();
        if (!GuestCopyOut_nid_no_patch(sem, &tombstone, sizeof(tombstone))) {
            errno = savedErrno;
            return SCE_KERNEL_ERROR_EFAULT;
        }
        errno = savedErrno;
        std::lock_guard semLock(owner->_mutex);
        owner->_destroyed = true;
        owner->_cv.NotifyAll();
        shard.entries[matchIndex] = std::move(shard.entries.back());
        shard.entries.pop_back();
        semDestroyEpoch.fetch_add(1, std::memory_order_release);
        return 0;
    }
}

int APS5_VABI scePthreadSemPost(PthreadSem* sem) {
    const auto resolved = resolveSem(sem);
    if (resolved.error != 0)
        return resolved.error;
    const auto& owner = resolved.owner;
    std::lock_guard lock(owner->_mutex);
    if (owner->_destroyed)
        return SCE_KERNEL_ERROR_EINVAL;
    if (owner->_count == sceSemValueMax)
        return SCE_KERNEL_ERROR_EOVERFLOW;
    ++owner->_count;
    if (owner->_waiters > 0)
        owner->_cv.NotifyOne();
    return 0;
}

int APS5_VABI scePthreadSemWait(PthreadSem* sem) {
    ThreadCancel::Check();
    auto resolved = resolveSem(sem);
    if (resolved.error != 0)
        return resolved.error;
    SemaphoreWaitCleanupContext cleanupContext{std::move(resolved.owner), false};
    auto* current = cleanupContext.owner.get();
    std::unique_lock lock(current->_mutex);
    if (current->_destroyed)
        return SCE_KERNEL_ERROR_EINVAL;
    if (current->_count > 0) {
        --current->_count;
        return 0;
    }
    ++current->_waiters;
    cleanupContext.waiterRegistered = true;
    CleanupHandler cleanup{};
    void* const cleanupMark = ThreadCancel::CleanupMark();
    __pthread_cleanup_push_imp_nid_postfix(CleanupSemaphoreWait, &cleanupContext, &cleanup);
    try {
        ThreadCancel::WaitUntil(current->_cv, lock, std::nullopt, [&] { return current->_count > 0 || current->_destroyed; });
        if (current->_destroyed) {
            finishSemaphoreWait(current, cleanupContext, cleanupMark);
            return SCE_KERNEL_ERROR_EINVAL;
        }
        --current->_count;
        finishSemaphoreWait(current, cleanupContext, cleanupMark);
        return 0;
    } catch (...) {
        if (cleanupContext.waiterRegistered) {
            if (!lock.owns_lock())
                lock.lock();
            --current->_waiters;
            cleanupContext.waiterRegistered = false;
        }
        ThreadCancel::CleanupRestore(cleanupMark);
        throw;
    }
}

int APS5_VABI scePthreadSemTrywait(PthreadSem* sem) {
    const auto resolved = resolveSem(sem);
    if (resolved.error != 0)
        return resolved.error;
    const auto& owner = resolved.owner;
    std::lock_guard lock(owner->_mutex);
    if (owner->_destroyed)
        return SCE_KERNEL_ERROR_EINVAL;
    if (owner->_count <= 0)
        return sceBusy;
    --owner->_count;
    return 0;
}

int APS5_VABI scePthreadSemTimedwait(PthreadSem* sem, KernelUseconds usec) {
    ThreadCancel::Check();
    auto resolved = resolveSem(sem);
    if (resolved.error != 0)
        return resolved.error;
    SemaphoreWaitCleanupContext cleanupContext{std::move(resolved.owner), false};
    auto* current = cleanupContext.owner.get();
    std::unique_lock lock(current->_mutex);
    if (current->_destroyed)
        return SCE_KERNEL_ERROR_EINVAL;
    if (current->_count > 0) {
        --current->_count;
        return 0;
    }
    ++current->_waiters;
    cleanupContext.waiterRegistered = true;
    CleanupHandler cleanup{};
    void* const cleanupMark = ThreadCancel::CleanupMark();
    __pthread_cleanup_push_imp_nid_postfix(CleanupSemaphoreWait, &cleanupContext, &cleanup);
    try {
        const auto acquired = ThreadCancel::WaitUntil(current->_cv, lock, TimedWait::DeadlineNanos(usec), [&] { return current->_count > 0 || current->_destroyed; });
        if (current->_destroyed) {
            finishSemaphoreWait(current, cleanupContext, cleanupMark);
            return sceTimedOut;
        }
        if (!acquired) {
            finishSemaphoreWait(current, cleanupContext, cleanupMark);
            return sceTimedOut;
        }
        --current->_count;
        finishSemaphoreWait(current, cleanupContext, cleanupMark);
        return 0;
    } catch (...) {
        if (cleanupContext.waiterRegistered) {
            if (!lock.owns_lock())
                lock.lock();
            --current->_waiters;
            cleanupContext.waiterRegistered = false;
        }
        ThreadCancel::CleanupRestore(cleanupMark);
        throw;
    }
}

int APS5_VABI scePthreadSemGetvalue(PthreadSem* sem, int* value) {
    const auto resolved = resolveSem(sem);
    if (resolved.error != 0)
        return resolved.error;
    const auto& owner = resolved.owner;
    std::lock_guard lock(owner->_mutex);
    if (owner->_destroyed)
        return SCE_KERNEL_ERROR_EINVAL;
    const int count = owner->_count;
    if (!GuestCopyOut_nid_no_patch(value, &count, sizeof(count)))
        return SCE_KERNEL_ERROR_EFAULT;
    return 0;
}

}
