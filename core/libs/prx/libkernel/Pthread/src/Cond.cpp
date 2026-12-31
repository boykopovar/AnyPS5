#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/Mutex.hpp"
#include "prx/libkernel/Pthread/include/Cond.hpp"
#include "prx/libkernel/Pthread/include/Cancel.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/Pthread/Posix/Common.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>

namespace {

constexpr int sceTimedOut = static_cast<int>(0x8002003cu);
constexpr std::size_t MaxObjectNameBytes = 32;
std::mutex& InitializationMutex() {
    static std::mutex mutex;
    return mutex;
}

PthreadCond destroyedCond() {
    return reinterpret_cast<PthreadCond>(std::uintptr_t{1});
}

PthreadMutex destroyedMutex() {
    return reinterpret_cast<PthreadMutex>(std::uintptr_t{2});
}

PthreadMutex adaptiveInitializer() {
    return reinterpret_cast<PthreadMutex>(std::uintptr_t{1});
}

PthreadCond resolveLocked(PthreadCond* cond) {
    if (!cond)
        throw std::invalid_argument("Condition variable pointer is null");
    std::atomic_ref<PthreadCond> slot(*cond);
    auto current = slot.load(std::memory_order_acquire);
    if (current == destroyedCond())
        return nullptr;
    if (!current) {
        current = new PthreadCondPrivate();
        slot.store(current, std::memory_order_release);
    }
    return current;
}

std::shared_ptr<TimedWait::Condition> resolveCond(PthreadCond* cond, int* clockId = nullptr) {
    std::lock_guard lock(InitializationMutex());
    const auto current = resolveLocked(cond);
    if (!current)
        return nullptr;
    if (clockId) *clockId = current->_clockid;
    return current->_cv;
}

std::mutex& WaiterMutex() {
    static std::mutex mutex;
    return mutex;
}

std::multimap<const TimedWait::Condition*, Pthread>& Waiters() {
    static std::multimap<const TimedWait::Condition*, Pthread> waiters;
    return waiters;
}

std::multimap<const TimedWait::Condition*, Pthread>::iterator AddWaiter(const TimedWait::Condition* condition) {
    TimedWait::DeliveryDeferral deferral;
    std::lock_guard lock(WaiterMutex());
    return Waiters().emplace(condition, scePthreadSelf());
}

void RemoveWaiter(std::multimap<const TimedWait::Condition*, Pthread>::iterator waiter) {
    TimedWait::DeliveryDeferral deferral;
    std::lock_guard lock(WaiterMutex());
    Waiters().erase(waiter);
}

bool IsWaiting(const TimedWait::Condition* condition, Pthread thread) {
    TimedWait::DeliveryDeferral deferral;
    std::lock_guard lock(WaiterMutex());
    const auto [first, last] = Waiters().equal_range(condition);
    for (auto waiter = first; waiter != last; ++waiter)
        if (waiter->second == thread) return true;
    return false;
}

std::size_t CountWaiters(const TimedWait::Condition* condition) {
    TimedWait::DeliveryDeferral deferral;
    std::lock_guard lock(WaiterMutex());
    return Waiters().count(condition);
}

struct WaiterGuard {
    std::multimap<const TimedWait::Condition*, Pthread>::iterator waiter{};
    bool active = false;
    TimedWait::ThreadExitCleanup exitCleanup;

    explicit WaiterGuard(const TimedWait::Condition* condition) {
        TimedWait::DeliveryDeferral deferral;
        waiter = AddWaiter(condition);
        active = true;
        exitCleanup.Register(&RemoveOnThreadExit, this);
    }

    ~WaiterGuard() { Release(); }
    WaiterGuard(const WaiterGuard&) = delete;
    WaiterGuard& operator=(const WaiterGuard&) = delete;

    void Release() {
        if (!active) return;
        TimedWait::DeliveryDeferral deferral;
        if (!active) return;
        exitCleanup.Unregister();
        active = false;
        RemoveWaiter(waiter);
    }

    static void RemoveOnThreadExit(void* raw) {
        auto* self = static_cast<WaiterGuard*>(raw);
        if (!self->active) return;
        self->active = false;
        RemoveWaiter(self->waiter);
    }
};

int mutexOwnership(PthreadMutex* mutex, PthreadMutex* owned) {
    if (!mutex)
        throw std::invalid_argument("Mutex pointer is null");
    const auto current = std::atomic_ref<PthreadMutex>(*mutex).load(std::memory_order_acquire);
    if (current == destroyedMutex())
        return SCE_KERNEL_ERROR_EINVAL;
    if (!current || current == adaptiveInitializer() || current->_owner.load(std::memory_order_acquire) != std::this_thread::get_id())
        return SCE_KERNEL_ERROR_EPERM;
    *owned = current;
    return 0;
}

template <class TNative>
struct WakingLock {
    PthreadMutex mutex;
    TNative& native;
#ifndef _WIN32
    std::optional<TimedWait::DeliveryDeferral> deferral{};
#endif
    void adopt() {
#ifndef _WIN32
        if (!deferral) deferral.emplace();
#endif
    }
    void release() {
#ifndef _WIN32
        deferral.reset();
#endif
    }
    void lock() {
#ifndef _WIN32
        if (!deferral) deferral.emplace();
#endif
        if (MutexOperations::SpinAcquire(mutex, native)) return;
#ifdef _WIN32
        TimedWait::ParkAcquire(mutex, [&] { return native.try_lock(); }, nullptr);
#else
        for (;;) {
            if (native.try_lock_for(std::chrono::milliseconds(1))) return;
            deferral.reset();
            TimedWait::DeliverDeferred();
            deferral.emplace();
        }
#endif
    }
    void unlock() {
        native.unlock();
#ifdef _WIN32
        TimedWait::Unpark(mutex);
#else
        deferral.reset();
#endif
    }
};

int finishWait(std::shared_ptr<TimedWait::Condition>& condition, bool timedOut) {
    if (ThreadCancel::Requested()) {
        condition->NotifyOne();
        condition.reset();
        scePthreadExit(GUEST_CANCELED);
    }
    return timedOut ? sceTimedOut : 0;
}

int waitUntil(std::shared_ptr<TimedWait::Condition> condition, PthreadMutex* mutex, std::optional<std::uint64_t> deadlineNanos, const void* caller) {
    if (!condition)
        return SCE_KERNEL_ERROR_EINVAL;
    PthreadMutex m = nullptr;
    if (const int error = mutexOwnership(mutex, &m))
        return error;
    bool timedOut = false;
    const auto waitStart = std::chrono::steady_clock::now();
    struct Trace {
        const void* caller; const bool& timedOut; std::chrono::steady_clock::time_point start;
        ~Trace() { KernelTraceWait_nid_postfix("cond", caller, static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count()), timedOut); }
    } trace{caller, timedOut, waitStart};
    if (m->_type == MutexType::Recursive) {
        WaiterGuard waiter(condition.get());
        WakingLock<RecursiveTimedMutex> waking{m, m->_rmtx};
        std::unique_lock lock(waking, std::adopt_lock);
        waking.adopt();
        const auto previousCount = m->_count;
        m->_count = 0;
        m->_owner.store(std::thread::id{}, std::memory_order_release);
        for (int level = 1; level < previousCount; ++level)
            m->_rmtx.unlock();
        timedOut = !ThreadCancel::Wait(*condition, lock, deadlineNanos);
        waiter.Release();
        for (int level = 1; level < previousCount; ++level)
            m->_rmtx.lock();
        m->_owner.store(std::this_thread::get_id(), std::memory_order_release);
        m->_count = previousCount;
        lock.release();
        waking.release();
        TimedWait::DeliverDeferred();
        return finishWait(condition, timedOut);
    }
    WaiterGuard waiter(condition.get());
    WakingLock<std::timed_mutex> waking{m, m->_mtx};
    std::unique_lock lock(waking, std::adopt_lock);
    waking.adopt();
    m->_owner.store(std::thread::id{}, std::memory_order_release);
    timedOut = !ThreadCancel::Wait(*condition, lock, deadlineNanos);
    waiter.Release();
    m->_owner.store(std::this_thread::get_id(), std::memory_order_release);
    lock.release();
    waking.release();
    TimedWait::DeliverDeferred();
    return finishWait(condition, timedOut);
}

}

int CondOperations::AbsoluteTimedwait(PthreadCond* cond, PthreadMutex* mutex, const KernelTimespec* abstime) {
    std::uint64_t deadlineNanos = 0;
    int clockId = 0;
    auto condition = resolveCond(cond, &clockId);
    if (!condition)
        return SCE_KERNEL_ERROR_EINVAL;
    if (!PosixThread::AbsoluteDeadlineNanos(clockId, abstime, &deadlineNanos))
        throw std::invalid_argument("Invalid absolute condition variable timeout");
    return waitUntil(std::move(condition), mutex, deadlineNanos, __builtin_return_address(0));
}

int CondOperations::LoadAttribute(const PthreadCondattr* attr, PthreadCondattr& handle) {
    if (!attr) return SCE_KERNEL_ERROR_EINVAL;
    if (!GuestCopyIn_nid_no_patch(&handle, attr, sizeof(handle))) return SCE_KERNEL_ERROR_EFAULT;
    return handle ? 0 : SCE_KERNEL_ERROR_EINVAL;
}

std::size_t CondOperations::WaiterCount(PthreadCond* cond) {
    if (!cond) return 0;
    std::shared_ptr<TimedWait::Condition> condition;
    {
        std::lock_guard lock(InitializationMutex());
        const auto current = std::atomic_ref<PthreadCond>(*cond).load(std::memory_order_acquire);
        if (!current || current == destroyedCond()) return 0;
        condition = current->_cv;
    }
    return CountWaiters(condition.get());
}

int CondOperations::SetName(PthreadCond* cond, const char* name) {
    if (!cond)
        throw std::invalid_argument("Condition variable pointer is null");
    PthreadCond probe = nullptr;
    if (!GuestCopyIn_nid_no_patch(&probe, cond, sizeof(probe)))
        return SCE_KERNEL_ERROR_EFAULT;
    std::lock_guard lock(InitializationMutex());
    PthreadCond current = std::atomic_ref<PthreadCond>(*cond).load(std::memory_order_acquire);
    if (current == destroyedCond())
        return SCE_KERNEL_ERROR_EINVAL;
    if (!current) {
        auto created = std::make_unique<PthreadCondPrivate>();
        PthreadCond handle = created.get();
        if (!GuestCopyOut_nid_no_patch(cond, &handle, sizeof(handle)))
            return SCE_KERNEL_ERROR_EFAULT;
        current = created.release();
    }
    if (current->_named)
        return SCE_KERNEL_ERROR_EAGAIN;
    if (!name)
        return SCE_KERNEL_ERROR_EINVAL;
    std::string copy;
    if (const int error = CopyGuestString_nid_no_patch(name, MaxObjectNameBytes, copy))
        return SceKernelError(error);
    current->_name = std::move(copy);
    current->_named = true;
    return 0;
}

extern "C" {

int APS5_VABI scePthreadCondattrInit(PthreadCondattr* attr) {
    auto created = std::make_unique<PthreadCondattrPrivate>(PthreadCondattrPrivate{0});
    PthreadCondattr handle = created.get();
    if (!GuestCopyOut_nid_no_patch(attr, &handle, sizeof(handle))) return SCE_KERNEL_ERROR_EFAULT;
    created.release();
    return 0;
}

int APS5_VABI scePthreadCondattrDestroy(PthreadCondattr* attr) {
    PthreadCondattr handle = nullptr;
    if (const int error = CondOperations::LoadAttribute(attr, handle)) return error;
    const PthreadCondattr cleared = nullptr;
    if (!GuestCopyOut_nid_no_patch(attr, &cleared, sizeof(cleared))) return SCE_KERNEL_ERROR_EFAULT;
    delete handle;
    return 0;
}

int APS5_VABI scePthreadCondattrSetclock(PthreadCondattr* attr, KernelClockid clockId) {
    constexpr KernelClockid realtime = 0, virtualTime = 1, profiling = 2, monotonic = 4;
    PthreadCondattr handle = nullptr;
    if (const int error = CondOperations::LoadAttribute(attr, handle)) return error;
    if (clockId != realtime && clockId != virtualTime && clockId != profiling && clockId != monotonic) return SCE_KERNEL_ERROR_EINVAL;
    handle->_clockid = static_cast<int>(clockId);
    return 0;
}

int APS5_VABI scePthreadCondInit(PthreadCond* cond, const PthreadCondattr* attr, const char*) {
    if (!cond) GuestFault_nid_no_patch(__func__);
    PthreadCondattr attribute = nullptr;
    if (attr && !GuestCopyIn_nid_no_patch(&attribute, attr, sizeof(attribute)))
        return SCE_KERNEL_ERROR_EFAULT;
    auto replacement = std::make_unique<PthreadCondPrivate>();
    if (attribute)
        replacement->_clockid = attribute->_clockid;
    PthreadCond handle = replacement.get();
    std::lock_guard lock(InitializationMutex());
    if (!GuestCopyOut_nid_no_patch(cond, &handle, sizeof(handle)))
        return SCE_KERNEL_ERROR_EFAULT;
    replacement.release();
    return 0;
}

int APS5_VABI scePthreadCondDestroy(PthreadCond* cond) {
    if (!cond) GuestFault_nid_no_patch(__func__);
    PthreadCond probe = nullptr;
    if (!GuestCopyIn_nid_no_patch(&probe, cond, sizeof(probe)))
        return SCE_KERNEL_ERROR_EFAULT;
    std::lock_guard lock(InitializationMutex());
    if (*cond == destroyedCond())
        return SCE_KERNEL_ERROR_EINVAL;
    if (*cond == nullptr)
        return 0;
    PthreadCond released = *cond;
    PthreadCond destroyed = destroyedCond();
    if (!GuestCopyOut_nid_no_patch(cond, &destroyed, sizeof(destroyed)))
        return SCE_KERNEL_ERROR_EFAULT;
    delete released;
    return 0;
}

int APS5_VABI scePthreadCondSignal(PthreadCond* cond) {
    const auto resolved = resolveCond(cond);
    if (!resolved)
        return SCE_KERNEL_ERROR_EINVAL;
    resolved->NotifyOne();
    return 0;
}

int APS5_VABI scePthreadCondBroadcast(PthreadCond* cond) {
    const auto resolved = resolveCond(cond);
    if (!resolved)
        return SCE_KERNEL_ERROR_EINVAL;
    resolved->NotifyAll();
    return 0;
}

int APS5_VABI scePthreadCondSignalto(PthreadCond* cond, Pthread thread) {
    const auto resolved = resolveCond(cond);
    if (!resolved || !thread)
        return SCE_KERNEL_ERROR_EINVAL;
    if (!GuestThreadIsLive(thread))
        return SCE_KERNEL_ERROR_ESRCH;
    const bool waiting = IsWaiting(resolved.get(), thread);
    TimedWait::DeliverDeferred();
    if (!waiting)
        return SCE_KERNEL_ERROR_EPERM;
    resolved->NotifyAll();
    return 0;
}

int APS5_VABI scePthreadCondWait(PthreadCond* cond, PthreadMutex* mutex) {
    return waitUntil(resolveCond(cond), mutex, std::nullopt, __builtin_return_address(0));
}

int APS5_VABI scePthreadCondTimedwait(PthreadCond* cond, PthreadMutex* mutex, KernelUseconds usec) {
    auto condition = resolveCond(cond);
    if (!condition)
        return SCE_KERNEL_ERROR_EINVAL;
    if (!mutex)
        GuestFault_nid_no_patch(__func__);
    return waitUntil(std::move(condition), mutex, TimedWait::DeadlineNanos(usec), __builtin_return_address(0));
}

}
