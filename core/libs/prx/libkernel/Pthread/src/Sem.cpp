#include "prx/libkernel/include/Api.hpp"
#include "../include/Pthread.hpp"
#include "../include/Cancel.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#include "prx/libc/include/PrimedSharedMutex.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <stdexcept>
#include <unordered_map>

namespace {

constexpr int sceBusy = static_cast<int>(0x80020010u);
constexpr int sceTimedOut = static_cast<int>(0x8002003cu);
constexpr int sceSemInitFailed = static_cast<int>(0x8001ffffu);
constexpr int sceSemValueMax = 0x7fffffff;
PrimedSharedMutex semRegistryMutex;
std::unordered_map<PthreadSemPrivate*, std::shared_ptr<PthreadSemPrivate>> semRegistry;

int failWithErrno(int result, int error) {
    *__error_nid_postfix() = error;
    return result;
}

int invalidSem() {
    return failWithErrno(SCE_KERNEL_ERROR_EINVAL, 22);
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
    std::shared_lock lock(semRegistryMutex);
    PthreadSem current = nullptr;
    if (!GuestCopyIn_nid_no_patch(&current, sem, sizeof(current)))
        return {nullptr, SCE_KERNEL_ERROR_EFAULT};
    if (!current || current == destroyedSem())
        return {nullptr, invalidSem()};
    const auto it = semRegistry.find(current);
    if (it == semRegistry.end())
        return {nullptr, invalidSem()};
    return {it->second, 0};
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
#endif
    }
};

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
        WaitStateLock stateLock{owner->_mutex};
        std::lock_guard lock(stateLock);
        if (owner->_waiters > 0)
            --owner->_waiters;
        if (!owner->_destroyed && owner->_count > 0 && owner->_waiters > 0)
            owner->_cv.NotifyOne();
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

void releaseSemaphoreWait(std::unique_lock<WaitStateLock>& lock, SemaphoreWaitCleanupContext& cleanupContext) {
    lock.unlock();
    cleanupContext.owner.reset();
#ifndef _WIN32
    TimedWait::DeliverDeferred();
#endif
}

}

extern "C" {

int APS5_VABI scePthreadSemInit(PthreadSem* sem, int flag, unsigned int value, const char* name) {
    if (!sem)
        throw std::invalid_argument("Semaphore pointer is null");
    if (value > static_cast<unsigned int>(sceSemValueMax))
        return failWithErrno(sceSemInitFailed, 22);
    (void)flag;
    (void)name;
    auto replacement = std::make_shared<PthreadSemPrivate>(value);
    PthreadSem handle = replacement.get();
    std::unique_lock lock(semRegistryMutex);
    if (!GuestCopyOut_nid_no_patch(sem, &handle, sizeof(handle)))
        return SCE_KERNEL_ERROR_EFAULT;
    semRegistry.emplace(handle, std::move(replacement));
    return 0;
}

int APS5_VABI scePthreadSemDestroy(PthreadSem* sem) {
    if (!sem)
        return SCE_KERNEL_ERROR_EINVAL;
    const int savedErrno = errno;
    std::unique_lock registryLock(semRegistryMutex);
    PthreadSem current = nullptr;
    if (!GuestCopyIn_nid_no_patch(&current, sem, sizeof(current)) || !GuestWritable_nid_no_patch(sem, sizeof(*sem))) {
        errno = savedErrno;
        return SCE_KERNEL_ERROR_EFAULT;
    }
    errno = savedErrno;
    if (!current || current == destroyedSem())
        return invalidSem();
    const auto it = semRegistry.find(current);
    if (it == semRegistry.end())
        return invalidSem();
    const auto owner = it->second;
    const PthreadSem tombstone = destroyedSem();
    if (!GuestCopyOut_nid_no_patch(sem, &tombstone, sizeof(tombstone))) {
        errno = savedErrno;
        return SCE_KERNEL_ERROR_EFAULT;
    }
    errno = savedErrno;
    std::lock_guard semLock(owner->_mutex);
    owner->_destroyed = true;
    owner->_cv.NotifyAll();
    semRegistry.erase(it);
    return 0;
}

int APS5_VABI scePthreadSemPost(PthreadSem* sem) {
    const auto resolved = resolveSem(sem);
    if (resolved.error != 0)
        return resolved.error;
    const auto& owner = resolved.owner;
    std::lock_guard lock(owner->_mutex);
    if (owner->_destroyed)
        return invalidSem();
    if (owner->_count == sceSemValueMax)
        return SCE_KERNEL_ERROR_EOVERFLOW;
    ++owner->_count;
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
    WaitStateLock stateLock{current->_mutex};
    std::unique_lock lock(stateLock);
    if (current->_destroyed) {
        releaseSemaphoreWait(lock, cleanupContext);
        return invalidSem();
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
            releaseSemaphoreWait(lock, cleanupContext);
            return invalidSem();
        }
        --current->_count;
        finishSemaphoreWait(current, cleanupContext, cleanupMark);
        releaseSemaphoreWait(lock, cleanupContext);
        return 0;
    } catch (...) {
        if (cleanupContext.waiterRegistered) {
            if (!lock.owns_lock())
                lock.lock();
            --current->_waiters;
            if (!current->_destroyed && current->_count > 0 && current->_waiters > 0)
                current->_cv.NotifyOne();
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
        return invalidSem();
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
    WaitStateLock stateLock{current->_mutex};
    std::unique_lock lock(stateLock);
    if (current->_destroyed) {
        releaseSemaphoreWait(lock, cleanupContext);
        return invalidSem();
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
            releaseSemaphoreWait(lock, cleanupContext);
            return failWithErrno(sceTimedOut, 60);
        }
        if (!acquired) {
            finishSemaphoreWait(current, cleanupContext, cleanupMark);
            releaseSemaphoreWait(lock, cleanupContext);
            return failWithErrno(sceTimedOut, 60);
        }
        --current->_count;
        finishSemaphoreWait(current, cleanupContext, cleanupMark);
        releaseSemaphoreWait(lock, cleanupContext);
        return 0;
    } catch (...) {
        if (cleanupContext.waiterRegistered) {
            if (!lock.owns_lock())
                lock.lock();
            --current->_waiters;
            if (!current->_destroyed && current->_count > 0 && current->_waiters > 0)
                current->_cv.NotifyOne();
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
        return invalidSem();
    const int count = owner->_count;
    if (!GuestCopyOut_nid_no_patch(value, &count, sizeof(count)))
        return SCE_KERNEL_ERROR_EFAULT;
    return 0;
}

}
