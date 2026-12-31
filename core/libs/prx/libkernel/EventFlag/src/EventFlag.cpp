#include "prx/libkernel/include/Api.hpp"
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <atomic>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#include "prx/libc/include/SyncTrace.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/PrimedSharedMutex.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include <chrono>
#include <memory>
#include <mutex>
#include <new>
#include <shared_mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <cstdio>
#include <cstdlib>

static constexpr int SCE_OK = 0;
static constexpr int SCE_KERNEL_ERROR_EPERM = 0x80020001;
static constexpr int SCE_KERNEL_ERROR_ESRCH = 0x80020003;
static constexpr int SCE_KERNEL_ERROR_ENOMEM = 0x8002000C;
static constexpr int SCE_KERNEL_ERROR_EACCES = 0x8002000D;
static constexpr int SCE_KERNEL_ERROR_EBUSY = 0x80020010;
static constexpr int SCE_KERNEL_ERROR_EINVAL = 0x80020016;
static constexpr int SCE_KERNEL_ERROR_ETIMEDOUT = 0x8002003C;
static constexpr int SCE_KERNEL_ERROR_EFAULT = 0x8002000E;
static constexpr int SCE_KERNEL_ERROR_ENAMETOOLONG = 0x8002003F;
static constexpr int SCE_KERNEL_ERROR_ECANCELED = 0x80020055;

static constexpr uint32_t EVF_ATTR_TH_FIFO = 0x01;
static constexpr uint32_t EVF_ATTR_TH_PRIO = 0x02;
static constexpr uint32_t EVF_ATTR_SINGLE = 0x10;
static constexpr uint32_t EVF_ATTR_MULTI = 0x20;
static constexpr uint32_t EVF_ATTR_SHARED = 0x100;
static constexpr size_t EVF_NAME_CAPACITY = 32;
static constexpr uint32_t EVF_WAITMODE_AND = 0x01;
static constexpr uint32_t EVF_WAITMODE_OR = 0x02;
static constexpr uint32_t EVF_WAITMODE_CLEAR_ALL = 0x10;
static constexpr uint32_t EVF_WAITMODE_CLEAR_PAT = 0x20;

struct WaiterNode {
    enum class Outcome {
        Pending,
        Satisfied,
        Canceled,
        Deleted,
    };

    uint64_t bitPattern = 0;
    uint32_t waitMode = 0;
    int priority = 0;
    uint64_t resultPattern = 0;
    uint64_t restorePattern = 0;
    Outcome outcome = Outcome::Pending;
    TimedWait::SingleWaiterCondition wake;
    WaiterNode* prev = nullptr;
    WaiterNode* next = nullptr;
};

struct KernelEventFlagPrivate {
    std::mutex _mutex;
    TimedWait::Condition _changed;
    std::string _name;
    uint64_t _pattern = 0;
    bool _multipleWaiters = false;
    bool _priorityOrder = false;
    bool _shared = false;
    bool _deleted = false;
    WaiterNode* _grantHead = nullptr;
    int _waiters = 0;
    WaiterNode* _waiterHead = nullptr;
    WaiterNode* _waiterTail = nullptr;

    void pushWaiter(WaiterNode* node) {
        WaiterNode* previous = _waiterTail;
        while (_priorityOrder && previous && previous->priority > node->priority) previous = previous->prev;
        node->prev = previous;
        node->next = previous ? previous->next : _waiterHead;
        (node->prev ? node->prev->next : _waiterHead) = node;
        (node->next ? node->next->prev : _waiterTail) = node;
    }

    void removeWaiter(WaiterNode* node) {
        if (node->prev) {
            node->prev->next = node->next;
        } else if (_waiterHead == node) {
            _waiterHead = node->next;
        } else if (_grantHead == node) {
            _grantHead = node->next;
        }
        if (node->next) {
            node->next->prev = node->prev;
        } else if (_waiterTail == node) {
            _waiterTail = node->prev;
        }
        node->prev = nullptr;
        node->next = nullptr;
    }

    void maskGrants(uint64_t mask) {
        for (auto* node = _grantHead; node; node = node->next) node->restorePattern &= mask;
    }

    void releaseWaiter(WaiterNode* node, WaiterNode::Outcome outcome) {
        removeWaiter(node);
        if (node->restorePattern != 0) {
            node->next = _grantHead;
            if (_grantHead) _grantHead->prev = node;
            _grantHead = node;
        }
        node->outcome = outcome;
        node->wake.NotifyOne();
    }
};

namespace {

struct EventFlagHandle {
    std::shared_ptr<KernelEventFlagPrivate> flag;
    bool opened = false;
};

PrimedSharedMutex eventFlagRegistryMutex;
std::unordered_map<KernelEventFlag, std::shared_ptr<EventFlagHandle>> eventFlagRegistry;

std::shared_ptr<EventFlagHandle> ResolveEventFlag(KernelEventFlag handle) {
    if (!handle) return {};
    std::shared_lock lock(eventFlagRegistryMutex);
    const auto it = eventFlagRegistry.find(handle);
    return it == eventFlagRegistry.end() ? std::shared_ptr<EventFlagHandle>{} : it->second;
}

KernelEventFlag RegisterEventFlag(const std::shared_ptr<EventFlagHandle>& entry, KernelEventFlag* output) {
    static std::uintptr_t lastHandle{};
    if (lastHandle == UINTPTR_MAX) throw std::bad_alloc();
    const auto handle = reinterpret_cast<KernelEventFlag>(++lastHandle);
    eventFlagRegistry.emplace(handle, entry);
    if (!GuestCopyOut_nid_no_patch(output, &handle, sizeof(handle))) {
        eventFlagRegistry.erase(handle);
        return nullptr;
    }
    return handle;
}

bool RetireEventFlag(KernelEventFlag handle, const std::shared_ptr<EventFlagHandle>& owner) {
    std::unique_lock lock(eventFlagRegistryMutex);
    const auto it = eventFlagRegistry.find(handle);
    if (it == eventFlagRegistry.end() || it->second != owner) return false;
    eventFlagRegistry.erase(it);
    return true;
}

}

static int FailWithErrno(int result) {
    *__error_nid_postfix() = result & 0xffff;
    return result;
}

static bool TraceSync() {
    static const bool enabled = std::getenv("APS5_TRACE_SYNC") != nullptr && SyncTraceRingMode_nid_no_patch() == 0;
    return enabled;
}

static bool IsValidWaitMode(uint32_t waitMode) {
    const uint32_t match = waitMode & (EVF_WAITMODE_AND | EVF_WAITMODE_OR);
    const uint32_t clear = waitMode & (EVF_WAITMODE_CLEAR_ALL | EVF_WAITMODE_CLEAR_PAT);
    return (match == EVF_WAITMODE_AND || match == EVF_WAITMODE_OR) && clear != (EVF_WAITMODE_CLEAR_ALL | EVF_WAITMODE_CLEAR_PAT);
}

static bool IsSatisfied(uint64_t pattern, uint64_t bitPattern, uint32_t waitMode) {
    return (waitMode & EVF_WAITMODE_AND) ? (pattern & bitPattern) == bitPattern : (pattern & bitPattern) != 0;
}

static int CopyEventFlagName(const char* name, std::string& copy) {
    const int error = CopyGuestString_nid_no_patch(name, EVF_NAME_CAPACITY, copy);
    if (error == 0) return SCE_OK;
    if (error == 63) return SCE_KERNEL_ERROR_ENAMETOOLONG;
    if (error == 12) return SCE_KERNEL_ERROR_ENOMEM;
    return SCE_KERNEL_ERROR_EFAULT;
}

template <typename T>
static bool StoreGuest(T* destination, T value) {
    const int savedErrno = errno;
    const bool stored = GuestCopyOut_nid_no_patch(destination, &value, sizeof(value));
    errno = savedErrno;
    return stored;
}

static bool LoadGuest(KernelUseconds* source, KernelUseconds& value) {
    const int savedErrno = errno;
    const bool loaded = GuestCopyIn_nid_no_patch(&value, source, sizeof(value));
    errno = savedErrno;
    return loaded;
}

static int ReportPattern(uint64_t* destination, uint64_t value, int result) {
    return destination && !StoreGuest(destination, value) ? SCE_KERNEL_ERROR_EFAULT : result;
}

static int FailWithPattern(uint64_t* destination, uint64_t value, int result) {
    const int reported = ReportPattern(destination, value, result);
    return reported == result ? FailWithErrno(result) : reported;
}

static bool WritableForWait(void* destination, std::size_t bytes) {
    if (!destination || GuestWritable_nid_no_patch(destination, bytes)) return true;
    const int savedErrno = errno;
    bool writable = false;
    {
        const GuestArena::HostWrite guard(destination, bytes);
        writable = guard.Open() && GuestWritable_nid_no_patch(destination, bytes);
    }
    errno = savedErrno;
    return writable;
}

static bool Consume(KernelEventFlagPrivate* flag, uint64_t bitPattern, uint32_t waitMode, uint64_t* resultPattern) {
    if (resultPattern && !StoreGuest(resultPattern, flag->_pattern)) return false;
    if (waitMode & EVF_WAITMODE_CLEAR_ALL) {
        flag->_pattern = 0;
        flag->maskGrants(0);
    } else if (waitMode & EVF_WAITMODE_CLEAR_PAT) {
        flag->_pattern &= ~bitPattern;
        flag->maskGrants(~bitPattern);
    }
    return true;
}

void WakeSatisfiedWaiters(KernelEventFlagPrivate* flag) {
    for (auto* waiter = flag->_waiterHead; waiter != nullptr;) {
        auto* const next = waiter->next;
        if (IsSatisfied(flag->_pattern, waiter->bitPattern, waiter->waitMode)) {
            waiter->resultPattern = flag->_pattern;
            if (waiter->waitMode & EVF_WAITMODE_CLEAR_ALL) {
                flag->_pattern = 0;
            } else if (waiter->waitMode & EVF_WAITMODE_CLEAR_PAT) {
                flag->_pattern &= ~waiter->bitPattern;
            }
            waiter->restorePattern = waiter->resultPattern & ~flag->_pattern;
            flag->releaseWaiter(waiter, WaiterNode::Outcome::Satisfied);
        }
        waiter = next;
    }
}

struct EventFlagWaiterExit {
    KernelEventFlagPrivate* flag;
    WaiterNode* node;
    bool* cleaned;
};

void ReleaseEventFlagWaiterOnThreadExit(void* raw) {
    auto* context = static_cast<EventFlagWaiterExit*>(raw);
    KernelEventFlagPrivate* flag = context->flag;
    WaiterNode* node = context->node;
    std::lock_guard lock(flag->_mutex);
    *context->cleaned = true;
    --flag->_waiters;
    flag->removeWaiter(node);
    if (node->restorePattern != 0 && !flag->_deleted) {
        flag->_pattern |= node->restorePattern;
        WakeSatisfiedWaiters(flag);
    }
    if (flag->_deleted) flag->_changed.NotifyAll();
}

extern "C" {

int APS5_VABI sceKernelCreateEventFlag(KernelEventFlag* ef, const char* name, uint32_t attr, uint64_t init_pattern, const void* param) {
    (void)param;
    if (!ef) return SCE_KERNEL_ERROR_EINVAL;
    if (!name) return FailWithErrno(SCE_KERNEL_ERROR_EINVAL);
    if ((attr & EVF_ATTR_SINGLE) && (attr & EVF_ATTR_MULTI)) return FailWithErrno(SCE_KERNEL_ERROR_EINVAL);
    if ((attr & EVF_ATTR_TH_FIFO) && (attr & EVF_ATTR_TH_PRIO)) return FailWithErrno(SCE_KERNEL_ERROR_EINVAL);
    if ((attr & ~(EVF_ATTR_TH_FIFO | EVF_ATTR_TH_PRIO | EVF_ATTR_SINGLE | EVF_ATTR_MULTI | EVF_ATTR_SHARED)) != 0) return FailWithErrno(SCE_KERNEL_ERROR_EINVAL);
    std::string nameCopy;
    if (const int error = CopyEventFlagName(name, nameCopy)) return error == SCE_KERNEL_ERROR_ENAMETOOLONG ? FailWithErrno(error) : error;
    KernelEventFlag handle = nullptr;
    std::shared_ptr<KernelEventFlagPrivate> flag;
    try {
        flag = std::make_shared<KernelEventFlagPrivate>();
        flag->_name = nameCopy;
        flag->_pattern = init_pattern;
        flag->_multipleWaiters = (attr & EVF_ATTR_MULTI) != 0;
        flag->_priorityOrder = (attr & EVF_ATTR_TH_PRIO) != 0;
        flag->_shared = (attr & EVF_ATTR_SHARED) != 0;
        auto entry = std::make_shared<EventFlagHandle>(EventFlagHandle{flag, false});
        std::unique_lock lock(eventFlagRegistryMutex);
        if (flag->_shared) {
            for (const auto& [other, otherEntry] : eventFlagRegistry) {
                if (otherEntry->opened || !otherEntry->flag->_shared) continue;
                std::lock_guard flagLock(otherEntry->flag->_mutex);
                if (!otherEntry->flag->_deleted && otherEntry->flag->_name == flag->_name) return SCE_KERNEL_ERROR_EPERM;
            }
        }
        handle = RegisterEventFlag(entry, ef);
    } catch (const std::bad_alloc&) {
        return SCE_KERNEL_ERROR_ENOMEM;
    }
    if (!handle) return SCE_KERNEL_ERROR_EFAULT;
    if (TraceSync()) std::fprintf(stderr, "[evf] create %p '%s' attr=0x%x init=0x%llx\n", static_cast<void*>(handle), nameCopy.c_str(), attr, static_cast<unsigned long long>(init_pattern));
    return SCE_OK;
}

int APS5_VABI sceKernelOpenEventFlag(KernelEventFlag* ef, const char* name) {
    if (!name) return SCE_KERNEL_ERROR_EFAULT;
    std::string nameCopy;
    if (const int error = CopyEventFlagName(name, nameCopy)) return error;
    try {
        std::unique_lock lock(eventFlagRegistryMutex);
        std::shared_ptr<KernelEventFlagPrivate> target;
        for (const auto& [handle, entry] : eventFlagRegistry) {
            if (entry->opened || !entry->flag->_shared) continue;
            std::lock_guard flagLock(entry->flag->_mutex);
            if (entry->flag->_deleted || entry->flag->_name != nameCopy) continue;
            target = entry->flag;
            break;
        }
        if (!target) return SCE_KERNEL_ERROR_ESRCH;
        if (!ef) return SCE_KERNEL_ERROR_EFAULT;
        if (!RegisterEventFlag(std::make_shared<EventFlagHandle>(EventFlagHandle{std::move(target), true}), ef))
            return SCE_KERNEL_ERROR_EFAULT;
    } catch (const std::bad_alloc&) {
        return SCE_KERNEL_ERROR_ENOMEM;
    }
    return SCE_OK;
}

int APS5_VABI sceKernelCloseEventFlag(KernelEventFlag ef) {
    const auto entry = ResolveEventFlag(ef);
    if (!entry) return SCE_KERNEL_ERROR_ESRCH;
    if (!entry->opened) return SCE_KERNEL_ERROR_EPERM;
    return RetireEventFlag(ef, entry) ? SCE_OK : SCE_KERNEL_ERROR_ESRCH;
}

int APS5_VABI sceKernelDeleteEventFlag(KernelEventFlag ef) {
    const auto entry = ResolveEventFlag(ef);
    if (!entry) return SCE_KERNEL_ERROR_ESRCH;
    if (entry->opened) return SCE_KERNEL_ERROR_EPERM;
    KernelEventFlagPrivate* flag = entry->flag.get();
    std::unique_lock lock(flag->_mutex);
    if (flag->_deleted) return SCE_KERNEL_ERROR_ESRCH;
    flag->_deleted = true;
    while (flag->_waiterHead) flag->releaseWaiter(flag->_waiterHead, WaiterNode::Outcome::Deleted);
    flag->_changed.Wait(lock, [&] { return flag->_waiters == 0; });
    lock.unlock();
    RetireEventFlag(ef, entry);
    return SCE_OK;
}

int APS5_VABI sceKernelSetEventFlag(KernelEventFlag ef, uint64_t bit_pattern) {
    const auto entry = ResolveEventFlag(ef);
    if (!ef) return FailWithErrno(SCE_KERNEL_ERROR_ESRCH);
    if (!entry) return SCE_KERNEL_ERROR_ESRCH;
    KernelEventFlagPrivate* flag = entry->flag.get();
    std::lock_guard lock(flag->_mutex);
    if (flag->_deleted) return entry->opened ? SCE_OK : SCE_KERNEL_ERROR_ESRCH;
    flag->_pattern |= bit_pattern;
    if (TraceSync()) std::fprintf(stderr, "[evf] set %p '%s' |=0x%llx -> 0x%llx\n", static_cast<void*>(ef), flag->_name.c_str(), static_cast<unsigned long long>(bit_pattern), static_cast<unsigned long long>(flag->_pattern));
    WakeSatisfiedWaiters(flag);
    return SCE_OK;
}

int APS5_VABI sceKernelClearEventFlag(KernelEventFlag ef, uint64_t bit_pattern) {
    const auto entry = ResolveEventFlag(ef);
    if (!entry) return SCE_KERNEL_ERROR_ESRCH;
    KernelEventFlagPrivate* flag = entry->flag.get();
    std::lock_guard lock(flag->_mutex);
    if (flag->_deleted) return entry->opened ? SCE_OK : SCE_KERNEL_ERROR_ESRCH;
    flag->_pattern &= bit_pattern;
    flag->maskGrants(bit_pattern);
    return SCE_OK;
}

int APS5_VABI sceKernelCancelEventFlag(KernelEventFlag ef, uint64_t set_pattern, int* num_wait_threads) {
    const auto entry = ResolveEventFlag(ef);
    if (!entry) return SCE_KERNEL_ERROR_ESRCH;
    KernelEventFlagPrivate* flag = entry->flag.get();
    std::lock_guard lock(flag->_mutex);
    if (flag->_deleted) {
        if (!entry->opened) return SCE_KERNEL_ERROR_ESRCH;
        if (num_wait_threads && !StoreGuest(num_wait_threads, 0)) return SCE_KERNEL_ERROR_EFAULT;
        return SCE_OK;
    }
    int waiting = 0;
    for (auto* waiter = flag->_waiterHead; waiter != nullptr; waiter = waiter->next) ++waiting;
    if (num_wait_threads && !StoreGuest(num_wait_threads, waiting)) return SCE_KERNEL_ERROR_EFAULT;
    flag->_pattern = set_pattern;
    flag->maskGrants(0);
    while (flag->_waiterHead) flag->releaseWaiter(flag->_waiterHead, WaiterNode::Outcome::Canceled);
    return SCE_OK;
}

int APS5_VABI sceKernelPollEventFlag(KernelEventFlag ef, uint64_t bit_pattern, uint32_t wait_mode, uint64_t* result_pat) {
    const auto entry = ResolveEventFlag(ef);
    if (!entry) return FailWithErrno(SCE_KERNEL_ERROR_ESRCH);
    if (bit_pattern == 0 || !IsValidWaitMode(wait_mode)) return FailWithErrno(SCE_KERNEL_ERROR_EINVAL);
    KernelEventFlagPrivate* flag = entry->flag.get();
    std::lock_guard lock(flag->_mutex);
    if (flag->_deleted) {
        if (!entry->opened) return FailWithErrno(SCE_KERNEL_ERROR_ESRCH);
        return ReportPattern(result_pat, 0, SCE_KERNEL_ERROR_EACCES);
    }
    if (!flag->_multipleWaiters && flag->_waiterHead) return ReportPattern(result_pat, 0, SCE_KERNEL_ERROR_EPERM);
    if (!IsSatisfied(flag->_pattern, bit_pattern, wait_mode)) return FailWithPattern(result_pat, flag->_pattern, SCE_KERNEL_ERROR_EBUSY);
    if (!Consume(flag, bit_pattern, wait_mode, result_pat)) return SCE_KERNEL_ERROR_EFAULT;
    return SCE_OK;
}

int APS5_VABI sceKernelWaitEventFlag(KernelEventFlag ef, uint64_t bit_pattern, uint32_t wait_mode, uint64_t* result_pat, KernelUseconds* timeout) {
    const auto entry = ResolveEventFlag(ef);
    if (!entry) return FailWithErrno(SCE_KERNEL_ERROR_ESRCH);
    if (bit_pattern == 0 || !IsValidWaitMode(wait_mode)) return FailWithErrno(SCE_KERNEL_ERROR_EINVAL);
    KernelEventFlagPrivate* flag = entry->flag.get();
#ifndef _WIN32
    struct DeliverAfterUnlock {
        ~DeliverAfterUnlock() { TimedWait::DeliverDeferred(); }
    } deliverAfterUnlock;
    TimedWait::DeliveryDeferral deferral;
#endif
    std::unique_lock lock(flag->_mutex);
    if (flag->_deleted) {
        if (!entry->opened) return FailWithErrno(SCE_KERNEL_ERROR_ESRCH);
        return ReportPattern(result_pat, 0, SCE_KERNEL_ERROR_EACCES);
    }
    if (!flag->_multipleWaiters && flag->_waiterHead) return ReportPattern(result_pat, 0, SCE_KERNEL_ERROR_EPERM);
    const bool trace = TraceSync();
    const void* const caller = trace ? __builtin_return_address(0) : nullptr;
    const auto finish = [&](int result, uint64_t observed, bool queued = false) {
        if (trace) {
            const int savedErrno = errno;
            std::fprintf(stderr, "[evf] wait end %p '%s' want=0x%llx mode=0x%x result=0x%x observed=0x%llx have=0x%llx queued=%d caller=%p\n",
                         static_cast<void*>(ef), flag->_name.c_str(), static_cast<unsigned long long>(bit_pattern), wait_mode, static_cast<unsigned>(result),
                         static_cast<unsigned long long>(observed), static_cast<unsigned long long>(flag->_pattern), queued, caller);
            errno = savedErrno;
        }
        return result;
    };
    if (IsSatisfied(flag->_pattern, bit_pattern, wait_mode)) {
        const uint64_t observed = flag->_pattern;
        return finish(Consume(flag, bit_pattern, wait_mode, result_pat) ? SCE_OK : SCE_KERNEL_ERROR_EFAULT, observed);
    }
    KernelUseconds limit = 0;
    if (timeout && !LoadGuest(timeout, limit)) return finish(SCE_KERNEL_ERROR_EFAULT, 0);
    if (trace) {
        const int savedErrno = errno;
        std::fprintf(stderr, "[evf] wait %p '%s' want=0x%llx mode=0x%x have=0x%llx timeout=%d caller=%p\n",
                     static_cast<void*>(ef), flag->_name.c_str(), static_cast<unsigned long long>(bit_pattern), wait_mode,
                     static_cast<unsigned long long>(flag->_pattern), timeout ? static_cast<int>(limit) : -1, caller);
        errno = savedErrno;
    }
    if (timeout && limit == 0) {
        if (KernelTraceWaitEnabled()) KernelTraceWait_nid_postfix("evf", __builtin_return_address(0), 0, true);
        return finish(ReportPattern(result_pat, flag->_pattern, SCE_KERNEL_ERROR_ETIMEDOUT), flag->_pattern);
    }
    if (!WritableForWait(timeout, sizeof(*timeout)) ||
        !WritableForWait(result_pat, sizeof(*result_pat))) return finish(SCE_KERNEL_ERROR_EFAULT, 0);
    WaiterNode waiter;
    waiter.bitPattern = bit_pattern;
    waiter.waitMode = wait_mode;
    if (flag->_priorityOrder) waiter.priority = scePthreadSelf()->priority.load(std::memory_order_relaxed);
    ++flag->_waiters;
    flag->pushWaiter(&waiter);
    bool cleanedUp = false;
    struct WaiterGuard {
        KernelEventFlagPrivate* flag;
        WaiterNode* node;
        bool* cleaned;
        ~WaiterGuard() {
            if (*cleaned) return;
            flag->removeWaiter(node);
            --flag->_waiters;
            if (flag->_deleted) flag->_changed.NotifyAll();
        }
    } waiterGuard{flag, &waiter, &cleanedUp};
    EventFlagWaiterExit exitContext{flag, &waiter, &cleanedUp};
    TimedWait::ThreadExitCleanup exitCleanup;
    exitCleanup.Register(ReleaseEventFlagWaiterOnThreadExit, &exitContext);
    const auto released = [&] { return waiter.outcome != WaiterNode::Outcome::Pending; };
    bool timedOut = false;
    bool remainingStored = true;
    const bool traceWaits = KernelTraceWaitEnabled();
    const auto waitStart = traceWaits ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    if (timeout) {
        const std::uint64_t deadline = TimedWait::DeadlineNanos(limit);
        timedOut = !waiter.wake.WaitUntil(lock, deadline, released);
        exitCleanup.Unregister();
        remainingStored = StoreGuest(timeout, static_cast<KernelUseconds>(TimedWait::RemainingMicros(deadline)));
    } else {
        waiter.wake.Wait(lock, released);
        exitCleanup.Unregister();
    }
    if (traceWaits) KernelTraceWait_nid_postfix("evf", __builtin_return_address(0), static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - waitStart).count()), timedOut);
    int result = SCE_OK;
    uint64_t pattern = waiter.resultPattern;
    if (waiter.outcome == WaiterNode::Outcome::Deleted) {
        result = SCE_KERNEL_ERROR_EACCES;
        pattern = 0;
    } else if (waiter.outcome == WaiterNode::Outcome::Canceled) {
        result = SCE_KERNEL_ERROR_ECANCELED;
        pattern = 0;
    } else if (waiter.outcome != WaiterNode::Outcome::Satisfied && timedOut) {
        result = SCE_KERNEL_ERROR_ETIMEDOUT;
        pattern = flag->_pattern;
    }
    result = ReportPattern(result_pat, pattern, result);
    if (!remainingStored) result = SCE_KERNEL_ERROR_EFAULT;
    return finish(result == SCE_KERNEL_ERROR_ETIMEDOUT ? FailWithErrno(result) : result, pattern, true);
}

}

extern "C" int APS5_Test_GetEventFlagWaiterCount(KernelEventFlag handle) {
    const auto entry = ResolveEventFlag(handle);
    if (!entry) return -1;
    std::lock_guard lock(entry->flag->_mutex);
    return entry->flag->_waiters;
}
