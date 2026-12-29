#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestTime.hpp"
#include "prx/libc/include/HostErrno.hpp"
#include "prx/libc/include/PreciseWait.hpp"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <list>
#include <map>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <time.h>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

extern "C" {

extern FileStream* __stderrp_nid_postfix;
}

namespace {

std::atomic<const PthreadSyncForwards_nid_no_patch*> registeredPthreadSyncForwards{nullptr};

constexpr std::int64_t nanosPerSecond = 1000000000;
constexpr std::int64_t longestSleepSeconds = 86400;

Xtime LoadXtime(const Xtime* target, const char* function) {
    Xtime value{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&value, target, sizeof(value));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument(std::string(function) + ": invalid argument");
    return value;
}

void StoreXtime(Xtime* destination, const Xtime& value, const char* function) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, &value, sizeof(value));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument(std::string(function) + ": invalid argument");
}

bool JoinCodeWritable(int* code) {
    if (code == nullptr) return true;
    const int savedErrno = errno;
    bool writable = false;
    {
        const GuestArena::HostWrite writeGuard(code, sizeof(*code));
        writable = writeGuard.Open() && GuestWritable_nid_no_patch(code, sizeof(*code));
    }
    errno = savedErrno;
    return writable;
}

void StoreJoinCode(int* code, void* result) {
    if (code == nullptr) return;
    const int value = static_cast<int>(reinterpret_cast<std::intptr_t>(result));
    const int savedErrno = errno;
    GuestCopyOut_nid_no_patch(code, &value, sizeof(value));
    errno = savedErrno;
}

timespec XtimeDeadline(const Xtime& time, const char* function) {
    constexpr auto largest = std::numeric_limits<std::int64_t>::max();
    constexpr auto smallest = std::numeric_limits<std::int64_t>::min();
    const auto carry = time.nsec / nanosPerSecond;
    auto nanos = time.nsec % nanosPerSecond;
    auto seconds = time.sec;
    if ((carry > 0 && seconds > largest - carry) || (carry < 0 && seconds < smallest - carry))
        throw std::overflow_error(std::string(function) + ": xtime seconds overflow");
    seconds += carry;
    if (nanos < 0) {
        if (seconds == smallest)
            throw std::overflow_error(std::string(function) + ": xtime seconds overflow");
        nanos += nanosPerSecond;
        --seconds;
    }
    return {static_cast<time_t>(seconds), static_cast<long>(nanos)};
}

std::chrono::system_clock::time_point XtimePoint(const Xtime& time, const char* function) {
    const auto deadline = XtimeDeadline(time, function);
    constexpr auto maxDuration = std::chrono::system_clock::duration::max();
    constexpr auto minDuration = std::chrono::system_clock::duration::min();
    constexpr auto maxSeconds = std::chrono::duration_cast<std::chrono::seconds>(maxDuration).count();
    constexpr auto minSeconds = std::chrono::duration_cast<std::chrono::seconds>(minDuration).count();
    constexpr auto maxNanos = std::chrono::duration_cast<std::chrono::nanoseconds>(maxDuration - std::chrono::seconds(maxSeconds)).count();
    if (deadline.tv_sec > maxSeconds || (deadline.tv_sec == maxSeconds && deadline.tv_nsec > maxNanos) ||
        deadline.tv_sec < minSeconds)
        throw std::overflow_error(std::string(function) + ": xtime seconds overflow");
    return std::chrono::system_clock::time_point(
        std::chrono::seconds(deadline.tv_sec) +
        std::chrono::ceil<std::chrono::system_clock::duration>(std::chrono::nanoseconds(deadline.tv_nsec)));
}

constexpr int threadSuccess = 0;
constexpr int threadNomem = 1;
constexpr int threadTimedout = 2;
constexpr int threadBusy = 3;
constexpr int threadError = 4;
constexpr int threadTimedlockError = 5;

constexpr int mutexRecursive = 0x100;

constexpr std::uint64_t mutexTag = 0x5854'4D5F'4D54'5844ull;
constexpr std::uint64_t conditionTag = 0x5854'4E43'5F44'4E43ull;

#ifdef _WIN32
constexpr int kernelBusy = static_cast<int>(0x80020010);
constexpr int kernelTimedout = static_cast<int>(0x8002003c);

const PthreadSyncForwards_nid_no_patch* KernelWaits() {
    const auto* forwards = registeredPthreadSyncForwards.load(std::memory_order_acquire);
    return forwards != nullptr && forwards->mutexTimedlock != nullptr && forwards->condTimedwait != nullptr && forwards->cleanupPush != nullptr && forwards->cleanupPop != nullptr ? forwards : nullptr;
}

int HostErrnoFromKernel(int result) {
    constexpr int largestHostErrno = 255;
    const int guest = result & 0xffff;
    for (int host = 1; host <= largestHostErrno; ++host)
        if (GuestErrnoFromHost_nid_no_patch(host) == guest) return host;
    return EIO;
}

void RequireKernelResult(int result, const char* operation) {
    if (result != 0) throw std::system_error(HostErrnoFromKernel(result), std::generic_category(), operation);
}

template<class Clock, class Duration>
unsigned RemainingKernelMicros(const std::chrono::time_point<Clock, Duration>& deadline) {
    const auto remaining = std::chrono::ceil<std::chrono::microseconds>(deadline - Clock::now()).count();
    return static_cast<unsigned>(std::clamp<std::int64_t>(remaining, 0, std::numeric_limits<unsigned>::max()));
}

struct DinkumwareNativeMutex {
    const PthreadSyncForwards_nid_no_patch* const kernel = KernelWaits();
    void* handle = nullptr;
    CRITICAL_SECTION value;

    DinkumwareNativeMutex() {
        if (kernel != nullptr)
            RequireKernelResult(kernel->mutexInit(&handle, nullptr, nullptr), "_Mtx_init: creating the mutex failed");
        else if (!InitializeCriticalSectionAndSpinCount(&value, 0))
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "_Mtx_init: initializing critical section failed");
    }

    ~DinkumwareNativeMutex() {
        if (kernel != nullptr)
            kernel->mutexDestroy(&handle);
        else
            DeleteCriticalSection(&value);
    }

    void lock() {
        if (kernel != nullptr)
            RequireKernelResult(kernel->mutexLock(&handle), "_Mtx_lock: locking the mutex failed");
        else
            EnterCriticalSection(&value);
    }

    void unlock() {
        if (kernel != nullptr)
            RequireKernelResult(kernel->mutexUnlock(&handle), "_Mtx_unlock: unlocking the mutex failed");
        else
            LeaveCriticalSection(&value);
    }

    bool try_lock() {
        if (kernel == nullptr) return TryEnterCriticalSection(&value) != FALSE;
        const int result = kernel->mutexTrylock(&handle);
        if (result == kernelBusy) return false;
        RequireKernelResult(result, "_Mtx_trylock: locking the mutex failed");
        return true;
    }

    template<class Clock, class Duration>
    bool try_lock_until(const std::chrono::time_point<Clock, Duration>& deadline) {
        if (try_lock())
            return true;
        for (;;) {
            const auto now = Clock::now();
            if (now >= deadline)
                return false;
            bool locked = false;
            if (kernel != nullptr) {
                const int result = kernel->mutexTimedlock(&handle, RemainingKernelMicros(deadline));
                if (result != kernelTimedout) {
                    RequireKernelResult(result, "_Mtx_timedlock: locking the mutex failed");
                    locked = true;
                }
            } else {
                const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - now).count();
                Sleep(static_cast<DWORD>(std::min<std::int64_t>(remaining, 1)));
                locked = try_lock();
            }
            if (locked) {
                if (Clock::now() <= deadline)
                    return true;
                unlock();
                return false;
            }
        }
    }
};

struct DinkumwareNativeCondition {
    const PthreadSyncForwards_nid_no_patch* const kernel = KernelWaits();
    void* handle = nullptr;
    CONDITION_VARIABLE value = CONDITION_VARIABLE_INIT;

    DinkumwareNativeCondition() {
        if (kernel != nullptr)
            RequireKernelResult(kernel->condInit(&handle, nullptr, nullptr), "_Cnd_init: creating the condition failed");
    }

    ~DinkumwareNativeCondition() {
        if (kernel != nullptr) kernel->condDestroy(&handle);
    }

    void notify_one() {
        if (kernel != nullptr)
            RequireKernelResult(kernel->condSignal(&handle), "_Cnd_signal: waking a waiter failed");
        else
            WakeConditionVariable(&value);
    }

    void notify_all() {
        if (kernel != nullptr)
            RequireKernelResult(kernel->condBroadcast(&handle), "_Cnd_broadcast: waking the waiters failed");
        else
            WakeAllConditionVariable(&value);
    }

    void wait(std::unique_lock<DinkumwareNativeMutex>& lock) {
        requireSameKind(*lock.mutex());
        if (kernel != nullptr)
            RequireKernelResult(kernel->condWait(&handle, &lock.mutex()->handle), "_Cnd_wait: condition wait failed");
        else if (SleepConditionVariableCS(&value, &lock.mutex()->value, INFINITE) == FALSE)
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "_Cnd_wait: condition wait failed");
    }

    template<class Clock, class Duration>
    std::cv_status wait_until(std::unique_lock<DinkumwareNativeMutex>& lock,
                              const std::chrono::time_point<Clock, Duration>& deadline) {
        requireSameKind(*lock.mutex());
        for (;;) {
            const auto now = Clock::now();
            if (now >= deadline)
                return std::cv_status::timeout;
            if (kernel != nullptr) {
                const int result = kernel->condTimedwait(&handle, &lock.mutex()->handle, RemainingKernelMicros(deadline));
                if (result != kernelTimedout) {
                    RequireKernelResult(result, "_Cnd_timedwait: condition wait failed");
                    return std::cv_status::no_timeout;
                }
            } else {
                const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - now).count();
                const auto largest = static_cast<std::int64_t>(std::numeric_limits<DWORD>::max() - 1U);
                const auto milliseconds = static_cast<DWORD>(std::min<std::int64_t>(remaining, largest));
                if (SleepConditionVariableCS(&value, &lock.mutex()->value, milliseconds) != FALSE)
                    return std::cv_status::no_timeout;
                const DWORD error = GetLastError();
                if (error != ERROR_TIMEOUT)
                    throw std::system_error(static_cast<int>(error), std::system_category(), "_Cnd_timedwait: condition wait failed");
            }
            if (Clock::now() >= deadline)
                return std::cv_status::timeout;
        }
    }

private:
    void requireSameKind(const DinkumwareNativeMutex& mutex) const {
        if (mutex.kernel != kernel)
            throw std::logic_error("_Cnd_wait: the mutex and the condition were created before and after libkernel registered");
    }
};
#else
using DinkumwareNativeMutex = std::timed_mutex;
using DinkumwareNativeCondition = std::condition_variable_any;
#endif

struct DinkumwareMutex {
    std::uint64_t tag = mutexTag;
    int type = 0;
    int count = 0;
    std::atomic<std::thread::id> owner{};
    DinkumwareNativeMutex native;
};

class ReleasedOwnership {
public:
    explicit ReleasedOwnership(DinkumwareMutex& released) : mutex(released) {
        mutex.count = 0;
        mutex.owner.store(std::thread::id{}, std::memory_order_release);
#ifdef _WIN32
        if (mutex.native.kernel != nullptr) mutex.native.kernel->cleanupPush(Restore, &mutex, cleanup);
#endif
    }
    ~ReleasedOwnership() {
#ifdef _WIN32
        if (mutex.native.kernel != nullptr) mutex.native.kernel->cleanupPop(0);
#endif
        Restore(&mutex);
    }
    ReleasedOwnership(const ReleasedOwnership&) = delete;
    ReleasedOwnership& operator=(const ReleasedOwnership&) = delete;

private:
    static void APS5_VABI Restore(void* argument) {
        auto* mutex = static_cast<DinkumwareMutex*>(argument);
        mutex->owner.store(std::this_thread::get_id(), std::memory_order_release);
        mutex->count = 1;
    }

    DinkumwareMutex& mutex;
#ifdef _WIN32
    std::uintptr_t cleanup[8]{};
#endif
};

struct DinkumwareCondition {
    std::uint64_t tag = conditionTag;
    DinkumwareNativeCondition native;
};

char destroyedMutexMarker;
constexpr std::uintptr_t destroyedConditionHandle = 1;

DinkumwareMutex* ResolveMutex(void** handle, const char* function) {
    if (!handle)
        throw std::invalid_argument(std::string(function) + ": null mutex handle pointer");
    void* const current = __atomic_load_n(handle, __ATOMIC_ACQUIRE);
    auto* mutex = static_cast<DinkumwareMutex*>(current);
    if (!mutex)
        throw std::invalid_argument(std::string(function) + ": null mutex handle");
    if (current == &destroyedMutexMarker)
        throw std::invalid_argument(std::string(function) + ": destroyed mutex");
    if (mutex->tag != mutexTag)
        throw std::invalid_argument(std::string(function) + ": not a mutex created by _Mtx_init");
    return mutex;
}

DinkumwareCondition* ResolveCondition(void** handle, const char* function) {
    if (!handle)
        throw std::invalid_argument(std::string(function) + ": null condition handle pointer");
    auto* condition = static_cast<DinkumwareCondition*>(*handle);
    if (!condition)
        throw std::invalid_argument(std::string(function) + ": null condition handle");
    if (reinterpret_cast<std::uintptr_t>(condition) == destroyedConditionHandle)
        throw std::invalid_argument(std::string(function) + ": destroyed condition");
    if (condition->tag != conditionTag)
        throw std::invalid_argument(std::string(function) + ": not a condition created by _Cnd_init");
    return condition;
}

bool DestroyedMutex(void** handle) {
    return handle && __atomic_load_n(handle, __ATOMIC_ACQUIRE) == &destroyedMutexMarker;
}

bool DestroyedCondition(void** handle) {
    return handle && reinterpret_cast<std::uintptr_t>(__atomic_load_n(handle, __ATOMIC_ACQUIRE)) == destroyedConditionHandle;
}

template<class TObject>
bool CreateInZeroedHandle(void** handle) {
    if (!handle || __atomic_load_n(handle, __ATOMIC_ACQUIRE)) return true;
    const GuestArena::HostWrite slotWrite(handle, sizeof(*handle));
    if (!slotWrite.Open() || !GuestWritable_nid_no_patch(handle, sizeof(*handle))) return true;
    std::unique_ptr<TObject> created;
    try {
        created = std::make_unique<TObject>();
    } catch (const std::bad_alloc&) {
        return false;
    }
    void* expected = nullptr;
    if (__atomic_compare_exchange_n(handle, &expected, static_cast<void*>(created.get()), false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST))
        created.release();
    return true;
}

bool ReadyToWait(void** conditionHandle, void** mutexHandle, const char* function) {
    const bool condition = !DestroyedCondition(conditionHandle) && CreateInZeroedHandle<DinkumwareCondition>(conditionHandle);
    if (condition) ResolveCondition(conditionHandle, function);
    const bool mutex = !DestroyedMutex(mutexHandle) && CreateInZeroedHandle<DinkumwareMutex>(mutexHandle);
    if (mutex) ResolveMutex(mutexHandle, function);
    return condition && mutex;
}

bool IsOwnedByCaller(const DinkumwareMutex* mutex) {
    return mutex->owner.load(std::memory_order_acquire) == std::this_thread::get_id() && mutex->count > 0;
}

}

extern "C" {

int APS5_VABI _Mtx_init_nid_no_patch(void** handle, int type) {
    void* stored = nullptr;
    if (!GuestCopyOut_nid_no_patch(handle, &stored, sizeof(stored)))
        GuestFault_nid_no_patch("_Mtx_init_nid_postfix");
    auto* mutex = new (std::nothrow) DinkumwareMutex();
    if (!mutex)
        return threadNomem;
    mutex->type = type;
    stored = mutex;
    if (!GuestCopyOut_nid_no_patch(handle, &stored, sizeof(stored))) {
        delete mutex;
        GuestFault_nid_no_patch("_Mtx_init_nid_postfix");
    }
    return threadSuccess;
}


int APS5_VABI _Mtx_init_nid_postfix(void** handle, int type) {
    return _Mtx_init_nid_no_patch(handle, type);
}

int APS5_VABI _Mtx_init_with_name_nid_no_patch(void** handle, int type, const char*) {
    return _Mtx_init_nid_postfix(handle, type);
}


int APS5_VABI _Mtx_init_with_name_nid_postfix(void** handle, int type, const char* a2) {
    return _Mtx_init_with_name_nid_no_patch(handle, type, a2);
}

int APS5_VABI _Mtx_init_with_default_name_override_nid_postfix(void** handle, int type, const char* name) {
    return _Mtx_init_with_name_nid_postfix(handle, type, name);
}

void APS5_VABI _Mtx_destroy_nid_no_patch(void** handle) {
    if (!handle)
        GuestFault_nid_no_patch("_Mtx_destroy_nid_postfix");
    void* slot = nullptr;
    const int savedErrno = errno;
    const bool readable = GuestCopyIn_nid_no_patch(&slot, handle, sizeof(slot));
    errno = savedErrno;
    if (!readable)
        GuestFault_nid_no_patch("_Mtx_destroy_nid_postfix");
    if (!slot || slot == &destroyedMutexMarker)
        return;
    auto* mutex = ResolveMutex(handle, "_Mtx_destroy");
    if (mutex->count != 0)
        return;
    void* const destroyed = &destroyedMutexMarker;
    const bool marked = GuestCopyOut_nid_no_patch(handle, &destroyed, sizeof(destroyed));
    errno = savedErrno;
    if (!marked)
        GuestFault_nid_no_patch("_Mtx_destroy_nid_postfix");
    mutex->tag = 0;
    delete mutex;
}


void APS5_VABI _Mtx_destroy_nid_postfix(void** handle) {
    _Mtx_destroy_nid_no_patch(handle);
}

int APS5_VABI _Mtx_lock_nid_no_patch(void** handle) {
    if (DestroyedMutex(handle) || !CreateInZeroedHandle<DinkumwareMutex>(handle))
        return threadError;
    auto* mutex = ResolveMutex(handle, "_Mtx_lock");
    const auto self = std::this_thread::get_id();
    if (mutex->owner.load(std::memory_order_acquire) == self) {
        if ((mutex->type & mutexRecursive) == 0)
            return threadBusy;
        if (mutex->count == std::numeric_limits<int>::max())
            throw std::overflow_error("_Mtx_lock: recursive lock count overflow");
        ++mutex->count;
        return threadSuccess;
    }
    try {
        mutex->native.lock();
    } catch (const std::system_error& error) {
        return error.code() == std::errc::resource_deadlock_would_occur ? threadBusy : threadError;
    }
    mutex->owner.store(self, std::memory_order_release);
    mutex->count = 1;
    return threadSuccess;
}


int APS5_VABI _Mtx_lock_nid_postfix(void** handle) {
    return _Mtx_lock_nid_no_patch(handle);
}

int APS5_VABI _Mtx_trylock_nid_no_patch(void** handle) {
    if (!handle) GuestFault_nid_no_patch("_Mtx_trylock_nid_postfix");
    void* current = __atomic_load_n(handle, __ATOMIC_ACQUIRE);
    if (current == &destroyedMutexMarker)
        return threadError;
    if (!current) {
        if (!CreateInZeroedHandle<DinkumwareMutex>(handle))
            return threadNomem;
        current = __atomic_load_n(handle, __ATOMIC_ACQUIRE);
        if (current == &destroyedMutexMarker)
            return threadError;
    }
    if (current && static_cast<const DinkumwareMutex*>(current)->tag != mutexTag)
        return threadError;
    auto* mutex = ResolveMutex(handle, "_Mtx_trylock");
    const auto self = std::this_thread::get_id();
    if (mutex->owner.load(std::memory_order_acquire) == self) {
        if ((mutex->type & mutexRecursive) == 0)
            return threadBusy;
        if (mutex->count == std::numeric_limits<int>::max())
            throw std::overflow_error("_Mtx_trylock: recursive lock count overflow");
        ++mutex->count;
        return threadSuccess;
    }
    if (!mutex->native.try_lock())
        return threadBusy;
    mutex->owner.store(self, std::memory_order_release);
    mutex->count = 1;
    return threadSuccess;
}


int APS5_VABI _Mtx_trylock_nid_postfix(void** handle) {
    return _Mtx_trylock_nid_no_patch(handle);
}

int APS5_VABI _Mtx_timedlock_nid_postfix(void** handle, const Xtime* target) {
    if (!handle || !target)
        GuestFault_nid_no_patch(__func__);
    Xtime wanted{};
    const int savedErrno = errno;
    const bool readable = GuestCopyIn_nid_no_patch(&wanted, target, sizeof(wanted));
    errno = savedErrno;
    if (!readable)
        GuestFault_nid_no_patch(__func__);
    const auto deadline = XtimePoint(wanted, "_Mtx_timedlock");
    if (!__atomic_load_n(handle, __ATOMIC_ACQUIRE)) {
        const GuestArena::HostWrite slotWrite(handle, sizeof(*handle));
        if (slotWrite.Open() && GuestWritable_nid_no_patch(handle, sizeof(*handle))) {
            auto* created = new (std::nothrow) DinkumwareMutex();
            if (!created)
                return threadNomem;
            void* expected = nullptr;
            if (!__atomic_compare_exchange_n(handle, &expected, static_cast<void*>(created), false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST))
                delete created;
        }
    }
    auto* mutex = ResolveMutex(handle, "_Mtx_timedlock");
    const auto self = std::this_thread::get_id();
    if (mutex->owner.load(std::memory_order_acquire) == self) {
        if ((mutex->type & mutexRecursive) == 0) {
            PreciseSleepUntil(deadline);
            return threadTimedout;
        }
        if (mutex->count == std::numeric_limits<int>::max())
            throw std::overflow_error("_Mtx_timedlock: recursive lock count overflow");
        ++mutex->count;
        return threadSuccess;
    }
    try {
        if (!mutex->native.try_lock_until(deadline))
            return threadTimedout;
    } catch (const std::system_error&) {
        return threadTimedlockError;
    }
    mutex->owner.store(self, std::memory_order_release);
    mutex->count = 1;
    return threadSuccess;
}

int APS5_VABI _Mtx_unlock_nid_no_patch(void** handle) {
    if (DestroyedMutex(handle) || !CreateInZeroedHandle<DinkumwareMutex>(handle))
        return threadSuccess;
    auto* mutex = ResolveMutex(handle, "_Mtx_unlock");
    if (!IsOwnedByCaller(mutex))
        return threadSuccess;
    if (--mutex->count == 0) {
        mutex->owner.store(std::thread::id{}, std::memory_order_release);
        mutex->native.unlock();
    }
    return threadSuccess;
}


int APS5_VABI _Mtx_unlock_nid_postfix(void** handle) {
    return _Mtx_unlock_nid_no_patch(handle);
}

int APS5_VABI _Cnd_init_nid_no_patch(void** handle) {
    void* stored = nullptr;
    if (!GuestCopyOut_nid_no_patch(handle, &stored, sizeof(stored)))
        GuestFault_nid_no_patch("_Cnd_init_nid_postfix");
    auto* condition = new (std::nothrow) DinkumwareCondition();
    if (!condition)
        return threadNomem;
    stored = condition;
    if (!GuestCopyOut_nid_no_patch(handle, &stored, sizeof(stored))) {
        delete condition;
        GuestFault_nid_no_patch("_Cnd_init_nid_postfix");
    }
    return threadSuccess;
}


int APS5_VABI _Cnd_init_nid_postfix(void** handle) {
    return _Cnd_init_nid_no_patch(handle);
}

int APS5_VABI _Cnd_init_with_default_name_override_nid_postfix(void** handle, const char*) {
    return _Cnd_init_nid_postfix(handle);
}

int APS5_VABI _Cnd_init_with_name_nid_postfix(void** handle, const char* name) {
    constexpr std::size_t objectNameLimit = 32;
    if (name != nullptr) {
        std::string copied;
        if (const int error = CopyGuestString_nid_no_patch(name, objectNameLimit, copied)) {
            errno = error;
            return threadError;
        }
    }
    return _Cnd_init_nid_postfix(handle);
}

void APS5_VABI _Cnd_destroy_nid_no_patch(void** handle) {
    void* current = nullptr;
    if (!GuestCopyIn_nid_no_patch(&current, handle, sizeof(current)))
        GuestFault_nid_no_patch("_Cnd_destroy_nid_postfix");
    if (!current || reinterpret_cast<std::uintptr_t>(current) == destroyedConditionHandle)
        return;
    auto* condition = ResolveCondition(&current, "_Cnd_destroy");
    void* const destroyed = reinterpret_cast<void*>(destroyedConditionHandle);
    if (!GuestCopyOut_nid_no_patch(handle, &destroyed, sizeof(destroyed)))
        throw std::invalid_argument("_Cnd_destroy: unwritable condition handle pointer");
    condition->tag = 0;
    delete condition;
}


void APS5_VABI _Cnd_destroy_nid_postfix(void** handle) {
    _Cnd_destroy_nid_no_patch(handle);
}

int APS5_VABI _Cnd_wait_nid_no_patch(void** conditionHandle, void** mutexHandle) {
    if (!ReadyToWait(conditionHandle, mutexHandle, "_Cnd_wait"))
        return threadSuccess;
    auto* condition = ResolveCondition(conditionHandle, "_Cnd_wait");
    auto* mutex = ResolveMutex(mutexHandle, "_Cnd_wait");
    if (!IsOwnedByCaller(mutex))
        return threadSuccess;
    if (mutex->count != 1)
        return threadSuccess;
    const ReleasedOwnership released(*mutex);
    std::unique_lock lock(mutex->native, std::adopt_lock);
    try {
        condition->native.wait(lock);
    } catch (...) {
        lock.release();
        throw;
    }
    lock.release();
    return threadSuccess;
}


int APS5_VABI _Cnd_wait_nid_postfix(void** conditionHandle, void** mutexHandle) {
    return _Cnd_wait_nid_no_patch(conditionHandle, mutexHandle);
}

int APS5_VABI _Cnd_timedwait_nid_no_patch(void** conditionHandle, void** mutexHandle, const Xtime* target) {
    if (target && !ReadyToWait(conditionHandle, mutexHandle, "_Cnd_timedwait"))
        return threadError;
    if (!target)
        APS5_INVALID_ARG_EX;
    const auto deadlineTime = XtimePoint(LoadXtime(target, "_Cnd_timedwait_nid_postfix"), "_Cnd_timedwait");
    auto* condition = ResolveCondition(conditionHandle, "_Cnd_timedwait");
    auto* mutex = ResolveMutex(mutexHandle, "_Cnd_timedwait");
    if (!IsOwnedByCaller(mutex))
        return threadSuccess;
    if (mutex->count != 1)
        return threadSuccess;
    const ReleasedOwnership released(*mutex);
    std::unique_lock lock(mutex->native, std::adopt_lock);
    bool timeout = false;
    try {
        timeout = (condition->native.wait_until(lock, deadlineTime) == std::cv_status::timeout);
    } catch (...) {
        lock.release();
        throw;
    }
    lock.release();
    return timeout ? threadTimedout : threadSuccess;
}


int APS5_VABI _Cnd_timedwait_nid_postfix(void** conditionHandle, void** mutexHandle, const Xtime* target) {
    return _Cnd_timedwait_nid_no_patch(conditionHandle, mutexHandle, target);
}

int APS5_VABI _Cnd_broadcast_nid_no_patch(void** handle) {
    if (DestroyedCondition(handle) || !CreateInZeroedHandle<DinkumwareCondition>(handle))
        return threadSuccess;
    ResolveCondition(handle, "_Cnd_broadcast")->native.notify_all();
    return threadSuccess;
}


int APS5_VABI _Cnd_broadcast_nid_postfix(void** handle) {
    return _Cnd_broadcast_nid_no_patch(handle);
}

int SignalCondition_nid_no_patch(void** handle) {
    if (DestroyedCondition(handle) || !CreateInZeroedHandle<DinkumwareCondition>(handle))
        return threadSuccess;
    ResolveCondition(handle, "_Cnd_signal")->native.notify_one();
    return threadSuccess;
}

static std::atomic<unsigned> registeredProcessorCount{0};

void RegisterProcessorCount_nid_no_patch(unsigned count) {
    registeredProcessorCount.store(count, std::memory_order_release);
}

unsigned APS5_VABI _ZNSt6thread20hardware_concurrencyEv_nid_no_patch() {
    const unsigned count = registeredProcessorCount.load(std::memory_order_acquire);
    if (count == 0) throw std::runtime_error("std::thread::hardware_concurrency: libkernel has not registered the processor count");
    return count;
}


unsigned APS5_VABI _ZNSt6thread20hardware_concurrencyEv_nid_postfix() {
    return _ZNSt6thread20hardware_concurrencyEv_nid_no_patch();
}

unsigned APS5_VABI _ZNSt3__16thread20hardware_concurrencyEv_nid_postfix() {
    return _ZNSt6thread20hardware_concurrencyEv_nid_postfix();
}

unsigned APS5_VABI _ZNSt8__sce_v226_Thrd_hardware_concurrencyEv_nid_postfix() {
    return _ZNSt6thread20hardware_concurrencyEv_nid_postfix();
}

int APS5_VABI _Thrd_sleep_nid_no_patch(const Xtime* target, Xtime*) {
    if (!target)
        APS5_INVALID_ARG_EX;
    const auto deadline = XtimeDeadline(LoadXtime(target, "_Thrd_sleep_nid_postfix"), "_Thrd_sleep");
    for (;;) {
        timespec now{};
        if (clock_gettime(CLOCK_REALTIME, &now) != 0)
            throw std::runtime_error("_Thrd_sleep: reading the realtime clock failed");
        if (now.tv_sec > deadline.tv_sec || (now.tv_sec == deadline.tv_sec && now.tv_nsec >= deadline.tv_nsec))
            return threadSuccess;
        timespec remaining{static_cast<time_t>(deadline.tv_sec - now.tv_sec), static_cast<long>(deadline.tv_nsec - now.tv_nsec)};
        if (remaining.tv_nsec < 0) {
            remaining.tv_nsec += nanosPerSecond;
            --remaining.tv_sec;
        }
        remaining.tv_sec = std::min<time_t>(remaining.tv_sec, longestSleepSeconds);
#ifdef _WIN32
        PreciseSleepHundredNanos(static_cast<unsigned long long>(remaining.tv_sec) * 10000000ULL +
            (static_cast<unsigned long long>(remaining.tv_nsec) + 99ULL) / 100ULL);
#else
        if (nanosleep(&remaining, nullptr) != 0) {
            if (errno == EINTR)
                continue;
            throw std::runtime_error("_Thrd_sleep: nanosleep failed");
        }
#endif
    }
}


int APS5_VABI _Thrd_sleep_nid_postfix(const Xtime* target, Xtime* a1) {
    return _Thrd_sleep_nid_no_patch(target, a1);
}

int APS5_VABI _Thrd_yield_nid_no_patch() {
    std::this_thread::yield();
    return threadSuccess;
}

int APS5_VABI _Thrd_yield_nid_postfix() {
    return _Thrd_yield_nid_no_patch();
}

static std::atomic<void (APS5_VABI*)(std::uint64_t)> registeredRelativeSleep{nullptr};

void LibcSetRelativeSleep_nid_no_patch(void (APS5_VABI* sleep)(std::uint64_t nanos)) {
    registeredRelativeSleep.store(sleep, std::memory_order_release);
}

void APS5_VABI _ZNSt3__111this_thread9sleep_forERKNS_6chrono8durationIxNS_5ratioILl1ELl1000000000EEEEE_nid_postfix(const std::int64_t* nanoseconds) {
    std::int64_t remaining{};
    if (!GuestCopyIn_nid_no_patch(&remaining, nanoseconds, sizeof(remaining))) throw std::invalid_argument("this_thread::sleep_for: unreadable duration");
    constexpr std::int64_t maxChunk = longestSleepSeconds * nanosPerSecond;
    const auto relativeSleep = registeredRelativeSleep.load(std::memory_order_acquire);
    while (remaining > 0) {
        const auto chunk = std::min(remaining, maxChunk);
        if (relativeSleep != nullptr) {
            relativeSleep(static_cast<std::uint64_t>(chunk));
            remaining -= chunk;
            continue;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::nanoseconds(chunk);
        for (;;) {
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) break;
#ifdef _WIN32
            PreciseSleepHundredNanos(static_cast<unsigned long long>(std::chrono::ceil<PreciseHundredNanos>(deadline - now).count()));
#else
            std::this_thread::sleep_for(deadline - now);
#endif
        }
        remaining -= chunk;
    }
}

int APS5_VABI _Cnd_signal_nid_no_patch(void** handle) {
    return SignalCondition_nid_no_patch(handle);
}


int APS5_VABI _Cnd_signal_nid_postfix(void** handle) {
    return _Cnd_signal_nid_no_patch(handle);
}

struct AtThreadExitEntry {
    std::thread::id thread;
    DinkumwareCondition* condition;
    DinkumwareMutex* mutex;
    int* ready;
};

static std::mutex atThreadExitLock;
static std::list<AtThreadExitEntry> atThreadExitEntries;

void APS5_VABI _Cnd_do_broadcast_at_thread_exit_nid_postfix() noexcept {
    const auto thread = std::this_thread::get_id();
    std::list<AtThreadExitEntry> pending;
    {
        const std::lock_guard<std::mutex> lock(atThreadExitLock);
        for (auto entry = atThreadExitEntries.begin(); entry != atThreadExitEntries.end();) {
            if (entry->thread == thread) {
                auto moved = entry++;
                pending.splice(pending.end(), atThreadExitEntries, moved);
            } else {
                ++entry;
            }
        }
    }
    for (const auto& entry : pending) {
        if (entry.ready) *entry.ready = 1;
        void* condition = entry.condition;
        _Cnd_broadcast_nid_postfix(&condition);
        void* mutex = entry.mutex;
        _Mtx_unlock_nid_postfix(&mutex);
    }
}

void APS5_VABI _Cnd_register_at_thread_exit_nid_postfix(void* conditionHandle, void* mutexHandle, int* ready) {
    auto* condition = ResolveCondition(&conditionHandle, "_Cnd_register_at_thread_exit");
    auto* mutex = ResolveMutex(&mutexHandle, "_Cnd_register_at_thread_exit");
    const std::lock_guard<std::mutex> lock(atThreadExitLock);
    atThreadExitEntries.push_back({std::this_thread::get_id(), condition, mutex, ready});
}

void APS5_VABI _Cnd_unregister_at_thread_exit_nid_postfix(void* mutexHandle) {
    auto* mutex = ResolveMutex(&mutexHandle, "_Cnd_unregister_at_thread_exit");
    const std::lock_guard<std::mutex> lock(atThreadExitLock);
    atThreadExitEntries.erase(std::remove_if(atThreadExitEntries.begin(), atThreadExitEntries.end(),
        [mutex](const AtThreadExitEntry& entry) { return entry.mutex == mutex; }), atThreadExitEntries.end());
}

static_assert(offsetof(GuestPad, condition) == 0x8 && offsetof(GuestPad, mutex) == 0x10 && offsetof(GuestPad, started) == 0x18 && sizeof(GuestPad) == 0x20);

[[noreturn]] void ThrowCppError_nid_no_patch(int code);

static void RequireThrd(int result, const char* what) {
    if (result == threadSuccess) return;
    _ZSt14_Throw_C_errori_nid_postfix(result);
    throw std::runtime_error(std::string(what) + " failed with " + std::to_string(result));
}

static std::atomic<PthreadCreateFn_nid_no_patch> registeredPthreadCreate{nullptr};
static std::atomic<PthreadJoinFn_nid_no_patch> registeredPthreadJoin{nullptr};
static std::atomic<PthreadDetachFn_nid_no_patch> registeredPthreadDetach{nullptr};

void RegisterPthreadCreate_nid_no_patch(PthreadCreateFn_nid_no_patch fn) {
    registeredPthreadCreate.store(fn, std::memory_order_release);
}

void RegisterPthreadJoin_nid_no_patch(PthreadJoinFn_nid_no_patch fn) {
    registeredPthreadJoin.store(fn, std::memory_order_release);
}

void RegisterPthreadDetach_nid_no_patch(PthreadDetachFn_nid_no_patch fn) {
    registeredPthreadDetach.store(fn, std::memory_order_release);
}

static void* APS5_VABI PadEntry_nid_no_patch(void* argument) {
    auto* pad = static_cast<GuestPad*>(argument);
    const auto go = pad->vtable[0];
    const auto result = go(pad);
    _Cnd_do_broadcast_at_thread_exit_nid_postfix();
    return reinterpret_cast<void*>(static_cast<std::uintptr_t>(result));
}

void APS5_VABI _ZNSt4_PadC2Ev_nid_no_patch(GuestPad* pad) {
    if (!pad) APS5_INVALID_ARG_EX;
    RequireThrd(_Cnd_init_nid_postfix(&pad->condition), "_Pad::_Pad: _Cnd_init");
    const int created = _Mtx_init_nid_postfix(&pad->mutex, 1);
    if (created != threadSuccess) {
        _Cnd_destroy_nid_postfix(&pad->condition);

        RequireThrd(created, "_Pad::_Pad: _Mtx_init");
    }
    pad->started = false;
    const int locked = _Mtx_lock_nid_postfix(&pad->mutex);
    if (locked != threadSuccess) {
        _Mtx_destroy_nid_postfix(&pad->mutex);
        pad->mutex = nullptr;
        _Cnd_destroy_nid_postfix(&pad->condition);

        RequireThrd(locked, "_Pad::_Pad: _Mtx_lock");
    }
}


void APS5_VABI _ZNSt4_PadC2Ev_nid_postfix(GuestPad* pad) {
    _ZNSt4_PadC2Ev_nid_no_patch(pad);
}

void APS5_VABI PadConstructWithName_nid_no_patch(GuestPad* pad, const char* name) {
    if (!pad) APS5_INVALID_ARG_EX;
    RequireThrd(_Cnd_init_nid_postfix(&pad->condition), "_Pad::_Pad: _Cnd_init");
    const int created = _Mtx_init_with_name_nid_postfix(&pad->mutex, 1, name);
    if (created != threadSuccess) {
        _Cnd_destroy_nid_postfix(&pad->condition);

        RequireThrd(created, "_Pad::_Pad: _Mtx_init");
    }
    pad->started = false;
    const int locked = _Mtx_lock_nid_postfix(&pad->mutex);
    if (locked != threadSuccess) {
        _Mtx_destroy_nid_postfix(&pad->mutex);
        _Cnd_destroy_nid_postfix(&pad->condition);

        RequireThrd(locked, "_Pad::_Pad: _Mtx_lock");
    }
}

void APS5_VABI _ZNSt4_PadC2EPKc_nid_postfix(GuestPad* pad, const char* name) {
    PadConstructWithName_nid_no_patch(pad, name);
}

void APS5_VABI _ZNSt4_PadD2Ev_nid_postfix(GuestPad* pad) {
    if (!pad || !pad->mutex) APS5_INVALID_ARG_EX;
    RequireThrd(_Mtx_unlock_nid_postfix(&pad->mutex), "_Pad::~_Pad: _Mtx_unlock");
    if (ResolveMutex(&pad->mutex, "_Pad::~_Pad")->count != 0) throw std::logic_error("_Pad::~_Pad: another thread holds the mutex");
    _Mtx_destroy_nid_postfix(&pad->mutex);
    pad->mutex = nullptr;
    _Cnd_destroy_nid_postfix(&pad->condition);

}

void APS5_VABI _ZNSt4_Pad8_ReleaseEv_nid_no_patch(GuestPad* pad) {
    if (!pad) APS5_INVALID_ARG_EX;
    RequireThrd(_Mtx_lock_nid_postfix(&pad->mutex), "_Pad::_Release: _Mtx_lock");
    pad->started = true;
    RequireThrd(_Cnd_signal_nid_postfix(&pad->condition), "_Pad::_Release: _Cnd_signal");
    RequireThrd(_Mtx_unlock_nid_postfix(&pad->mutex), "_Pad::_Release: _Mtx_unlock");
}


void APS5_VABI _ZNSt4_Pad8_ReleaseEv_nid_postfix(GuestPad* pad) {
    _ZNSt4_Pad8_ReleaseEv_nid_no_patch(pad);
}

static void LaunchPad_nid_no_patch(GuestPad* pad, const char* name, void** attrSlot, void** thread) {
    if (!pad || !thread) APS5_INVALID_ARG_EX;
    const auto create = registeredPthreadCreate.load(std::memory_order_acquire);
    if (!create) throw std::runtime_error("_Pad::_Launch: pthread_create is not registered");
    const int created = create(thread, attrSlot, PadEntry_nid_no_patch, pad, name);
    if (created != 0) ThrowCppError_nid_no_patch(6);
    while (!pad->started) RequireThrd(_Cnd_wait_nid_postfix(&pad->condition, &pad->mutex), "_Pad::_Launch: _Cnd_wait");
}

void APS5_VABI _ZNSt4_Pad7_LaunchEPP7pthread_nid_no_patch(GuestPad* pad, void** thread) {
    LaunchPad_nid_no_patch(pad, nullptr, nullptr, thread);
}


void APS5_VABI _ZNSt4_Pad7_LaunchEPP7pthread_nid_postfix(GuestPad* pad, void** thread) {
    _ZNSt4_Pad7_LaunchEPP7pthread_nid_no_patch(pad, thread);
}

void APS5_VABI PadLaunchWithName_nid_no_patch(GuestPad* pad, const char* name, void** thread) {
    LaunchPad_nid_no_patch(pad, name, nullptr, thread);
}

void APS5_VABI _ZNSt4_Pad7_LaunchEPKcPP7pthread_nid_postfix(GuestPad* pad, const char* name, void** thread) {
    PadLaunchWithName_nid_no_patch(pad, name, thread);
}

void APS5_VABI _ZNSt4_Pad7_LaunchEPP12pthread_attrPP7pthread_nid_postfix(GuestPad* pad, void** attrSlot, void** thread) {
    LaunchPad_nid_no_patch(pad, nullptr, attrSlot, thread);
}

void APS5_VABI PadLaunchWithNameAttr_nid_no_patch(GuestPad* pad, const char* name, void** attrSlot, void** thread) {
    LaunchPad_nid_no_patch(pad, name, attrSlot, thread);
}

void APS5_VABI _ZNSt4_Pad7_LaunchEPKcPP12pthread_attrPP7pthread_nid_postfix(GuestPad* pad, const char* name, void** attrSlot, void** thread) {
    PadLaunchWithNameAttr_nid_no_patch(pad, name, attrSlot, thread);
}

int APS5_VABI _Thrd_join_nid_no_patch(void* thread, int* code) {
    const auto join = registeredPthreadJoin.load(std::memory_order_acquire);
    if (!join) throw std::runtime_error("_Thrd_join: pthread_join is not registered");
    if (!JoinCodeWritable(code)) return threadError;
    void* result = nullptr;
    if (join(thread, &result) != 0) return threadError;
    StoreJoinCode(code, result);
    return threadSuccess;
}


int APS5_VABI _Thrd_join_nid_postfix(void* thread, int* code) {
    return _Thrd_join_nid_no_patch(thread, code);
}

int APS5_VABI _Thrd_detach_nid_postfix(void* thread) {
    const auto detach = registeredPthreadDetach.load(std::memory_order_acquire);
    if (!detach) throw std::runtime_error("_Thrd_detach: pthread_detach is not registered");
    return detach(thread) == 0 ? threadSuccess : threadError;
}

static Pthread CheckedLibcxxThread(Pthread* thread, const char* function) {
    Pthread value = nullptr;
    if (reinterpret_cast<std::uintptr_t>(thread) % alignof(Pthread) != 0)
        throw std::invalid_argument(std::string(function) + ": invalid thread address");
    const int savedErrno = errno;
    bool ok = false;
    {
        const GuestArena::HostWrite writeGuard(thread, sizeof(Pthread));
        ok = writeGuard.Open() &&
             GuestWritable_nid_no_patch(thread, sizeof(Pthread)) &&
             GuestCopyIn_nid_no_patch(&value, thread, sizeof(value));
    }
    errno = savedErrno;
    if (!ok)
        throw std::invalid_argument(std::string(function) + ": invalid thread address");
    return value;
}

static void ClearLibcxxThread(Pthread* thread, const char* function) {
    const Pthread cleared = nullptr;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(thread, &cleared, sizeof(cleared));
    errno = savedErrno;
    if (!copied)
        throw std::invalid_argument(std::string(function) + ": invalid thread address");
}

void APS5_VABI _ZNSt3__16thread4joinEv_nid_postfix(Pthread* thread) {
    const auto value = CheckedLibcxxThread(thread, __func__);
    if (!value) throw std::system_error(EINVAL, std::generic_category(), "thread::join failed");
    const auto join = registeredPthreadJoin.load(std::memory_order_acquire);
    if (!join) throw std::runtime_error("thread::join: pthread_join is not registered");
    const int error = join(value, nullptr);
    if (error != 0) throw std::system_error(error, std::generic_category(), "thread::join failed");
    ClearLibcxxThread(thread, __func__);
}

void APS5_VABI _ZNSt3__16thread6detachEv_nid_postfix(Pthread* thread) {
    const auto value = CheckedLibcxxThread(thread, __func__);
    if (!value) throw std::system_error(EINVAL, std::generic_category(), "thread::detach failed");
    const auto detach = registeredPthreadDetach.load(std::memory_order_acquire);
    if (!detach) throw std::runtime_error("thread::detach: pthread_detach is not registered");
    const int error = detach(value);
    if (error != 0) throw std::system_error(error, std::generic_category(), "thread::detach failed");
    ClearLibcxxThread(thread, __func__);
}

void APS5_VABI _ZNSt3__16threadD1Ev_nid_postfix(Pthread* thread) {
    if (CheckedLibcxxThread(thread, __func__)) std::terminate();
}

[[noreturn]] void APS5_VABI _ZSt16_Throw_Cpp_errori_nid_no_patch(int code) {
    ThrowCppError_nid_no_patch(code);
}


[[noreturn]] void APS5_VABI _ZSt16_Throw_Cpp_errori_nid_postfix(int code) {
    _ZSt16_Throw_Cpp_errori_nid_no_patch(code);
}

static std::atomic<const ThreadForwards_nid_no_patch*> registeredThreadForwards{nullptr};

void RegisterThreadForwards_nid_no_patch(const ThreadForwards_nid_no_patch* forwards) {
    registeredThreadForwards.store(forwards, std::memory_order_release);
}

static const ThreadForwards_nid_no_patch& ThreadForwards(const char* function) {
    const auto* forwards = registeredThreadForwards.load(std::memory_order_acquire);
    if (!forwards) throw std::runtime_error(std::string(function) + ": libkernel threads are not registered");
    return *forwards;
}

namespace {

constexpr int detachedState = 1;

int StartThread(void** thread, void* attribute, void* (APS5_VABI* entry)(void*), void* argument, const char* name) {
    const auto create = registeredPthreadCreate.load(std::memory_order_acquire);
    if (!create) throw std::runtime_error("_Thrd_start: pthread_create is not registered");
    bool detached = false;
    if (attribute) {
        int state = 0;
        detached = ThreadForwards("_Thrd_start").attrDetachState(attribute, &state) == 0 && state == detachedState;
    }
    const int created = create(thread, attribute, entry, argument, name);
    if (detached) *thread = nullptr;
    return created == 0 ? threadSuccess : threadError;
}

struct StartGate {
    void* (APS5_VABI* entry)(void*);
    void* argument;
    void** condition;
    void** mutex;
    std::atomic<int>* started;
};

void* APS5_VABI StartGateEntry_nid_no_patch(void* argument) {
    auto* gate = static_cast<StartGate*>(argument);
    void** const condition = gate->condition;
    void** const mutex = gate->mutex;
    std::atomic<int>* const started = gate->started;
    void* (APS5_VABI* const entry)(void*) = gate->entry;
    void* const value = gate->argument;
    RequireThrd(_Mtx_lock_nid_postfix(mutex), "_Thrd_create: _Mtx_lock");
    started->store(1, std::memory_order_release);
    RequireThrd(_Cnd_signal_nid_postfix(condition), "_Thrd_create: _Cnd_signal");
    RequireThrd(_Mtx_unlock_nid_postfix(mutex), "_Thrd_create: _Mtx_unlock");
    void* const result = entry(value);
    _Cnd_do_broadcast_at_thread_exit_nid_postfix();
    return result;
}

}

int APS5_VABI _Thrd_start_with_name_attr_nid_postfix(void** thread, void* (APS5_VABI* entry)(void*), void* argument, const char* name, void* attribute) {
    if (!thread || !entry) APS5_INVALID_ARG_EX;
    char first = '\0';
    if (name && !GuestCopyIn_nid_no_patch(&first, name, sizeof(first))) return threadError;
    return StartThread(thread, attribute, entry, argument, first != '\0' ? name : nullptr);
}

int APS5_VABI _Thrd_start_with_name_nid_postfix(void** thread, void* (APS5_VABI* entry)(void*), void* argument, const char* name) {
    return _Thrd_start_with_name_attr_nid_postfix(thread, entry, argument, name, nullptr);
}

int APS5_VABI _Thrd_start_with_attr_nid_postfix(void** thread, void* (APS5_VABI* entry)(void*), void* argument, void* attribute) {
    return _Thrd_start_with_name_attr_nid_postfix(thread, entry, argument, nullptr, attribute);
}

int APS5_VABI _Thrd_start_nid_postfix(void** thread, void* (APS5_VABI* entry)(void*), void* argument) {
    return _Thrd_start_with_name_attr_nid_postfix(thread, entry, argument, nullptr, nullptr);
}

int APS5_VABI _Thrd_create_nid_postfix(void** thread, void* (APS5_VABI* entry)(void*), void* argument) {
    if (!thread || !entry) APS5_INVALID_ARG_EX;
    std::atomic<int> started{0};
    void* condition = nullptr;
    void* mutex = nullptr;
    if (_Cnd_init_nid_postfix(&condition) != threadSuccess) return threadError;
    if (_Mtx_init_nid_postfix(&mutex, 1) != threadSuccess) {
        _Cnd_destroy_nid_postfix(&condition);
        return threadError;
    }
    StartGate gate{entry, argument, &condition, &mutex, &started};
    int result = threadError;
    try {
        RequireThrd(_Mtx_lock_nid_postfix(&mutex), "_Thrd_create: _Mtx_lock");
        result = StartThread(thread, nullptr, StartGateEntry_nid_no_patch, &gate, nullptr);
        if (result == threadSuccess)
            while (started.load(std::memory_order_acquire) == 0)
                RequireThrd(_Cnd_wait_nid_postfix(&condition, &mutex), "_Thrd_create: _Cnd_wait");
        RequireThrd(_Mtx_unlock_nid_postfix(&mutex), "_Thrd_create: _Mtx_unlock");
    } catch (...) {
        _Cnd_destroy_nid_postfix(&condition);
        _Mtx_destroy_nid_postfix(&mutex);
        throw;
    }
    _Cnd_destroy_nid_postfix(&condition);
    _Mtx_destroy_nid_postfix(&mutex);
    return result;
}

[[noreturn]] void APS5_VABI _Thrd_abort_nid_postfix(const char* message) {
    fputs_nid_postfix(message ? message : "", __stderrp_nid_postfix);
    fputc_nid_postfix('\n', __stderrp_nid_postfix);
    abort_nid_postfix(0, 0, 0, 0, 0, 0);
}

void APS5_VABI _Call_once_nid_postfix(std::int32_t* flag, void (APS5_VABI* function)(void)) {
    ThreadForwards(__func__).once(flag, function);
}

int APS5_VABI _Tss_create_nid_postfix(int* key, void (APS5_VABI* destructor)(void*)) {
    return ThreadForwards(__func__).keyCreate(key, destructor);
}

int APS5_VABI _Tss_delete_nid_postfix(int key) {
    return ThreadForwards(__func__).keyDelete(key);
}

void* APS5_VABI _Tss_get_nid_postfix(int key) {
    return ThreadForwards(__func__).getSpecific(key);
}

int APS5_VABI _Tss_set_nid_postfix(int key, void* value) {
    return ThreadForwards(__func__).setSpecific(key, value);
}

int APS5_VABI _Thrd_equal_nid_postfix(void* first, void* second) {
    return ThreadForwards(__func__).equal(first, second);
}

int APS5_VABI _Thrd_lt_nid_postfix(void* first, void* second) {
    return reinterpret_cast<std::uintptr_t>(first) < reinterpret_cast<std::uintptr_t>(second);
}

void* APS5_VABI _Thrd_current_nid_postfix(void) {
    return ThreadForwards(__func__).self();
}

void* APS5_VABI _Thrd_id_nid_no_patch(void) {
    return ThreadForwards("_Thrd_id_nid_postfix").self();
}


void* APS5_VABI _Thrd_id_nid_postfix() {
    return _Thrd_id_nid_no_patch();
}

[[noreturn]] void APS5_VABI _Thrd_exit_nid_postfix(int code) {
    _Cnd_do_broadcast_at_thread_exit_nid_postfix();
    ThreadForwards(__func__).exit(reinterpret_cast<void*>(static_cast<std::uintptr_t>(static_cast<unsigned int>(code))));
    std::abort();
}

int APS5_VABI _Mtx_current_owns_nid_postfix(void**) {
    return 1;
}

void RegisterPthreadSyncForwards_nid_no_patch(const PthreadSyncForwards_nid_no_patch* forwards) {
    registeredPthreadSyncForwards.store(forwards, std::memory_order_release);
}

void ReapRaisedDeliveries_nid_no_patch() {
    const auto* forwards = registeredPthreadSyncForwards.load(std::memory_order_acquire);
    if (forwards != nullptr && forwards->reapRaised != nullptr) forwards->reapRaised();
}

static const PthreadSyncForwards_nid_no_patch& PthreadSync(const char* function) {
    const auto* forwards = registeredPthreadSyncForwards.load(std::memory_order_acquire);
    if (!forwards) throw std::runtime_error(std::string(function) + ": libkernel synchronization is not registered");
    return *forwards;
}

constexpr int KernelDeadlock = static_cast<int>(0x8002000b);
constexpr int KernelNoMemory = static_cast<int>(0x8002000c);
constexpr int KernelBusy = static_cast<int>(0x80020010);
constexpr int RecursiveMutexType = 0x100;
constexpr int KernelRecursiveMutex = 2;

static int CreateResult(int result) {
    if (result == 0) return threadSuccess;
    return result == KernelNoMemory ? threadNomem : threadError;
}

static const char* SyncObjectName(const char* name) {
    return name != nullptr && name[0] != '\0' ? name : nullptr;
}

int APS5_VABI _ZNSt8__sce_v219_Mtx_init_with_nameEPP13pthread_mutexiPKc_nid_postfix(void** mutex, int type, const char* name) {
    const auto& sync = PthreadSync(__func__);
    void* const cleared = nullptr;
    if (!GuestCopyOut_nid_no_patch(mutex, &cleared, sizeof(cleared)))
        throw std::invalid_argument(std::string(__func__) + ": unwritable mutex pointer");
    void* attr = nullptr;
    const int created = sync.mutexattrInit(&attr);
    if (created != 0) return CreateResult(created);
    if ((type & RecursiveMutexType) != 0 && sync.mutexattrSettype(&attr, KernelRecursiveMutex) != 0) {
        sync.mutexattrDestroy(&attr);
        return threadError;
    }
    const int initialized = sync.mutexInit(mutex, &attr, SyncObjectName(name));
    const int released = sync.mutexattrDestroy(&attr);
    if (initialized != 0) return CreateResult(initialized);
    if (released != 0) {
        sync.mutexDestroy(mutex);
        return threadError;
    }
    return threadSuccess;
}

int APS5_VABI _ZNSt8__sce_v29_Mtx_initEPP13pthread_mutexi_nid_postfix(void** mutex, int type) {
    return _ZNSt8__sce_v219_Mtx_init_with_nameEPP13pthread_mutexiPKc_nid_postfix(mutex, type, "SceLibcI_Mtx");
}

int APS5_VABI _ZNSt8__sce_v212_Mtx_destroyEPP13pthread_mutex_nid_postfix(void** mutex) {
    return PthreadSync(__func__).mutexDestroy(mutex);
}

int APS5_VABI _ZNSt8__sce_v29_Mtx_lockEPP13pthread_mutex_nid_postfix(void** mutex) {
    const int result = PthreadSync(__func__).mutexLock(mutex);
    if (result == 0) return threadSuccess;
    return result == KernelDeadlock ? threadBusy : threadError;
}

int APS5_VABI _ZNSt8__sce_v212_Mtx_trylockEPP13pthread_mutex_nid_postfix(void** mutex) {
    const int result = PthreadSync(__func__).mutexTrylock(mutex);
    if (result == 0) return threadSuccess;
    return result == KernelBusy ? threadBusy : threadError;
}

int APS5_VABI _ZNSt8__sce_v211_Mtx_unlockEPP13pthread_mutex_nid_postfix(void** mutex) {
    PthreadSync(__func__).mutexUnlock(mutex);
    return threadSuccess;
}

int APS5_VABI _ZNSt8__sce_v219_Cnd_init_with_nameEPP12pthread_condPKc_nid_postfix(void** condition, const char* name) {
    return CreateResult(PthreadSync(__func__).condInit(condition, nullptr, SyncObjectName(name)));
}

int APS5_VABI _ZNSt8__sce_v29_Cnd_initEPP12pthread_cond_nid_postfix(void** condition) {
    return CreateResult(PthreadSync(__func__).condInit(condition, nullptr, "SceLibcI_Cnd"));
}

int APS5_VABI _ZNSt8__sce_v212_Cnd_destroyEPP12pthread_cond_nid_postfix(void** condition) {
    return PthreadSync(__func__).condDestroy(condition);
}

int APS5_VABI _ZNSt8__sce_v29_Cnd_waitEPP12pthread_condPP13pthread_mutex_nid_postfix(void** condition, void** mutex) {
    PthreadSync(__func__).condWait(condition, mutex);
    return threadSuccess;
}

int APS5_VABI _ZNSt8__sce_v211_Cnd_signalEPP12pthread_cond_nid_postfix(void** condition) {
    PthreadSync(__func__).condSignal(condition);
    return threadSuccess;
}

int APS5_VABI _ZNSt8__sce_v214_Cnd_broadcastEPP12pthread_cond_nid_postfix(void** condition) {
    PthreadSync(__func__).condBroadcast(condition);
    return threadSuccess;
}

struct SceV2AtThreadExitEntry {
    void* thread;
    void** mutex;
    void** condition;
    int* ready;
};

struct SceV2AtThreadExitBlock {
    SceV2AtThreadExitEntry entries[20];
    std::int32_t count;
    SceV2AtThreadExitBlock* next;
};

static_assert(sizeof(SceV2AtThreadExitEntry) == 0x20);
static_assert(offsetof(SceV2AtThreadExitBlock, count) == 0x280 && offsetof(SceV2AtThreadExitBlock, next) == 0x288 && sizeof(SceV2AtThreadExitBlock) == 0x290);

static SceV2AtThreadExitBlock sceV2AtThreadExitEntries {};
static void* sceV2AtThreadExitMutex = nullptr;
static std::once_flag sceV2AtThreadExitInit;

static void** SceV2AtThreadExitMutex() {
    std::call_once(sceV2AtThreadExitInit, [] {
        static_cast<void>(_ZNSt8__sce_v219_Mtx_init_with_nameEPP13pthread_mutexiPKc_nid_postfix(&sceV2AtThreadExitMutex, 0x102, "SceLibc_V2AtThreadExit"));
    });
    return &sceV2AtThreadExitMutex;
}

void APS5_VABI _ZNSt8__sce_v226_Lock_at_thread_exit_mutexEv_nid_postfix() {
    if (_ZNSt8__sce_v29_Mtx_lockEPP13pthread_mutex_nid_postfix(SceV2AtThreadExitMutex()) != threadSuccess) _ZNSt8__sce_v216_Throw_Cpp_errorEi_nid_postfix(5);
}

void APS5_VABI _ZNSt8__sce_v228_Unlock_at_thread_exit_mutexEv_nid_postfix() {
    _ZNSt8__sce_v211_Mtx_unlockEPP13pthread_mutex_nid_postfix(SceV2AtThreadExitMutex());
}

void APS5_VABI _ZNSt8__sce_v228_Cnd_register_at_thread_exitEPP12pthread_condPP13pthread_mutexPi_nid_postfix(void** condition, void** mutex, int* ready) {
    _ZNSt8__sce_v226_Lock_at_thread_exit_mutexEv_nid_postfix();
    auto* block = &sceV2AtThreadExitEntries;
    while (block != nullptr && block->count == 20) {
        if (block->next == nullptr) block->next = static_cast<SceV2AtThreadExitBlock*>(std::calloc(1, sizeof(SceV2AtThreadExitBlock)));
        block = block->next;
    }
    if (block != nullptr) {
        for (auto& entry : block->entries) {
            if (entry.mutex != nullptr) continue;
            entry = {_ZNSt8__sce_v28_Thrd_idEv_nid_postfix(), mutex, condition, ready};
            ++block->count;
            break;
        }
    }
    _ZNSt8__sce_v228_Unlock_at_thread_exit_mutexEv_nid_postfix();
}

void APS5_VABI _ZNSt8__sce_v230_Cnd_unregister_at_thread_exitEPP13pthread_mutex_nid_postfix(void** mutex) {
    _ZNSt8__sce_v226_Lock_at_thread_exit_mutexEv_nid_postfix();
    for (auto* block = &sceV2AtThreadExitEntries; block != nullptr; block = block->next) {
        if (block->count == 0) continue;
        for (auto& entry : block->entries) {
            if (entry.mutex == mutex) {
                entry.mutex = nullptr;
                --block->count;
            }
            if (block->count == 0) break;
        }
    }
    _ZNSt8__sce_v228_Unlock_at_thread_exit_mutexEv_nid_postfix();
}

void APS5_VABI _ZNSt8__sce_v232_Cnd_do_broadcast_at_thread_exitEv_nid_postfix() {
    void* const thread = _ZNSt8__sce_v28_Thrd_idEv_nid_postfix();
    _ZNSt8__sce_v226_Lock_at_thread_exit_mutexEv_nid_postfix();
    for (auto* block = &sceV2AtThreadExitEntries; block != nullptr; block = block->next) {
        if (block->count == 0) continue;
        for (auto& entry : block->entries) {
            if (entry.mutex != nullptr && entry.thread == thread) {
                if (entry.ready != nullptr) {
                    static_cast<void>(_ZNSt8__sce_v29_Mtx_lockEPP13pthread_mutex_nid_postfix(entry.mutex));
                    *entry.ready = 1;
                }
                _ZNSt8__sce_v214_Cnd_broadcastEPP12pthread_cond_nid_postfix(entry.condition);
                _ZNSt8__sce_v211_Mtx_unlockEPP13pthread_mutex_nid_postfix(entry.mutex);
                entry.mutex = nullptr;
                --block->count;
            }
            if (block->count == 0) break;
        }
    }
    _ZNSt8__sce_v228_Unlock_at_thread_exit_mutexEv_nid_postfix();
}

int APS5_VABI _ZNSt8__sce_v228_Timespec64_diff_to_usecondsEPK8timespec_nid_postfix(const Xtime* target) {
    if (!target)
        APS5_INVALID_ARG_EX;
    const auto wanted = LoadXtime(target, __func__);
    const auto ticks = static_cast<std::uint64_t>(_Xtime_get_ticks_nid_postfix());
    const std::uint64_t nowSeconds = ticks / 1000000;
    const std::int64_t nowNanos = static_cast<std::int64_t>(ticks % 1000000) * 1000;
    std::uint64_t seconds = static_cast<std::uint64_t>(wanted.sec) + static_cast<std::uint64_t>(wanted.nsec / nanosPerSecond);
    std::int64_t nanos = wanted.nsec % nanosPerSecond;
    if (nanos < 0) {
        nanos += nanosPerSecond;
        --seconds;
    }
    if (nanos < nowNanos) {
        nanos += nanosPerSecond;
        --seconds;
    }
    seconds -= nowSeconds;
    nanos -= nowNanos;
    if (static_cast<std::int64_t>(seconds) < 0 || (seconds == 0 && nanos <= 0)) {
        seconds = 0;
        nanos = 0;
    }
    return static_cast<int>(static_cast<std::uint32_t>(seconds) * 1000000u + static_cast<std::uint32_t>((nanos + 999) / 1000));
}

void APS5_VABI _ZNSt8__sce_v219_Timespec64_get_sysEP8timespec_nid_postfix(Xtime* now) {
    if (!now)
        GuestFault_nid_no_patch(__func__);
    const auto ticks = static_cast<std::uint64_t>(_Xtime_get_ticks_nid_postfix());
    Xtime value{};
    value.sec = static_cast<std::int64_t>(ticks / 1000000);
    value.nsec = static_cast<std::int64_t>(ticks % 1000000) * 1000;
    StoreXtime(now, value, __func__);
}

Xtime APS5_VABI _ZNSt8__sce_v222_Timespec64_diff_to_tsEPK8timespec_nid_postfix(const Xtime* target) {
    if (!target)
        GuestFault_nid_no_patch(__func__);
    constexpr std::uint64_t billion = nanosPerSecond;
    const auto ticks = static_cast<std::uint64_t>(_Xtime_get_ticks_nid_postfix());
    const std::uint64_t nowSeconds = ticks / 1000000;
    const auto nowNanos = static_cast<std::int64_t>(ticks % 1000000) * 1000;
    const auto wanted = LoadXtime(target, __func__);
    std::uint64_t seconds = static_cast<std::uint64_t>(wanted.sec);
    std::uint64_t nanos = static_cast<std::uint64_t>(wanted.nsec);
    if (static_cast<std::int64_t>(nanos) < 0) {
        const std::uint64_t lowest = 0 - billion;
        const std::uint64_t whole = nanos < lowest ? (lowest - nanos - 1) / billion + 1 : 0;
        seconds -= whole + 1;
        nanos += (whole + 1) * billion;
    }
    if (static_cast<std::int64_t>(nanos) >= nanosPerSecond) {
        const std::uint64_t whole = ((nanos >= 2 * billion - 1 ? nanos - (2 * billion - 1) : 0) + billion - 1) / billion;
        seconds += whole + 1;
        nanos -= (whole + 1) * billion;
    }
    if (static_cast<std::int64_t>(nanos) < nowNanos) {
        seconds += ~nowSeconds;
        nanos += billion;
    } else {
        seconds -= nowSeconds;
    }
    nanos -= static_cast<std::uint64_t>(nowNanos);
    if (static_cast<std::int64_t>(seconds) < 0 || (seconds == 0 && static_cast<std::int64_t>(nanos) <= 0)) return {0, 0};
    return {static_cast<std::int64_t>(seconds), static_cast<std::int64_t>(nanos)};
}

static int SharedMutexResult(int result) {
    if (result == 0) return threadSuccess;
    if ((static_cast<std::uint32_t>(result) & 0xffff0000u) == 0x80020000u) return result & 0xffff;
    return 1;
}

int APS5_VABI _Smtx_init_with_name_nid_postfix(void** smtx, const char* name) {
    return SharedMutexResult(PthreadSync(__func__).rwlockInit(smtx, nullptr, SyncObjectName(name)));
}

int APS5_VABI _Smtx_init_nid_postfix(void** smtx) {
    return SharedMutexResult(PthreadSync(__func__).rwlockInit(smtx, nullptr, "SceLibc_V2Smtx"));
}

int APS5_VABI _Smtx_destroy_nid_postfix(void** smtx) {
    return SharedMutexResult(PthreadSync(__func__).rwlockDestroy(smtx));
}

int APS5_VABI _Smtx_lock_exclusive_nid_postfix(void** smtx) {
    return SharedMutexResult(PthreadSync(__func__).rwlockWrlock(smtx));
}

int APS5_VABI _Smtx_lock_shared_nid_postfix(void** smtx) {
    return SharedMutexResult(PthreadSync(__func__).rwlockRdlock(smtx));
}

int APS5_VABI _Smtx_try_lock_exclusive_nid_postfix(void** smtx) {
    return SharedMutexResult(PthreadSync(__func__).rwlockTrywrlock(smtx));
}

int APS5_VABI _Smtx_try_lock_shared_nid_postfix(void** smtx) {
    return SharedMutexResult(PthreadSync(__func__).rwlockTryrdlock(smtx));
}

int APS5_VABI _Smtx_timedlock_exclusive_nid_postfix(void** smtx, const Xtime* target) {
    const int timeout = _ZNSt8__sce_v228_Timespec64_diff_to_usecondsEPK8timespec_nid_postfix(target);
    return SharedMutexResult(PthreadSync(__func__).rwlockTimedwrlock(smtx, static_cast<unsigned int>(timeout)));
}

int APS5_VABI _Smtx_timedlock_shared_nid_postfix(void** smtx, const Xtime* target) {
    const int timeout = _ZNSt8__sce_v228_Timespec64_diff_to_usecondsEPK8timespec_nid_postfix(target);
    return SharedMutexResult(PthreadSync(__func__).rwlockTimedrdlock(smtx, static_cast<unsigned int>(timeout)));
}

int APS5_VABI _Smtx_unlock_exclusive_nid_postfix(void** smtx) {
    return SharedMutexResult(PthreadSync(__func__).rwlockUnlock(smtx));
}

int APS5_VABI _Smtx_unlock_shared_nid_postfix(void** smtx) {
    return SharedMutexResult(PthreadSync(__func__).rwlockUnlock(smtx));
}

namespace {

struct SharedMutexInstance {
    void* handle;
    std::uint64_t references;
};

std::mutex g_sharedMutexInstancesLock;
std::map<void*, SharedMutexInstance*> g_sharedMutexInstances;

}

void** APS5_VABI __std_acquire_shared_mutex_for_instance_nid_postfix(void* instance) {
    std::lock_guard<std::mutex> guard(g_sharedMutexInstancesLock);
    const auto found = g_sharedMutexInstances.find(instance);
    if (found != g_sharedMutexInstances.end()) {
        ++found->second->references;
        return &found->second->handle;
    }
    SharedMutexInstance* node = new SharedMutexInstance{nullptr, 1};
    if (_Smtx_init_with_name_nid_postfix(&node->handle, "") != 0) {
        delete node;
        throw std::runtime_error("shared mutex for instance: the instance mutex did not initialise");
    }
    g_sharedMutexInstances.emplace(instance, node);
    return &node->handle;
}

void APS5_VABI __std_release_shared_mutex_for_instance_nid_postfix(void* instance) {
    std::lock_guard<std::mutex> guard(g_sharedMutexInstancesLock);
    const auto found = g_sharedMutexInstances.find(instance);
    if (found == g_sharedMutexInstances.end()) return;
    SharedMutexInstance* node = found->second;
    if (--node->references != 0) return;
    _Smtx_destroy_nid_postfix(&node->handle);
    g_sharedMutexInstances.erase(found);
    delete node;
}

int APS5_VABI _ZNSt8__sce_v212_Thrd_detachEP7pthread_nid_postfix(void* thread) {
    return PthreadSync(__func__).detach(thread) == 0 ? threadSuccess : threadError;
}

int APS5_VABI _ZNSt8__sce_v210_Thrd_joinEP7pthreadPi_nid_postfix(void* thread, int* code) {
    if (!JoinCodeWritable(code)) return threadError;
    void* result = nullptr;
    if (PthreadSync(__func__).join(thread, &result) != 0) return threadError;
    StoreJoinCode(code, result);
    return threadSuccess;
}

void APS5_VABI _ZNSt8__sce_v211_Thrd_yieldEv_nid_postfix() {
    PthreadSync(__func__).yield();
}

void* APS5_VABI _ZNSt8__sce_v28_Thrd_idEv_nid_postfix() {
    return _Thrd_current_nid_postfix();
}

int APS5_VABI _ZNSt8__sce_v221_Thrd_start_with_nameEPP7pthreadPFPvS3_ES3_PKc_nid_postfix(void** thread, void* (APS5_VABI* entry)(void*), void* argument, const char* name) {
    return _Thrd_start_with_name_nid_postfix(thread, entry, argument, name);
}

int APS5_VABI _ZNSt8__sce_v221_Thrd_start_with_attrEPP7pthreadPFPvS3_ES3_PP12pthread_attr_nid_postfix(void** thread, void* (APS5_VABI* entry)(void*), void* argument, void* attribute) {
    return _Thrd_start_with_attr_nid_postfix(thread, entry, argument, attribute);
}

int APS5_VABI _ZNSt8__sce_v226_Thrd_start_with_name_attrEPP7pthreadPFPvS3_ES3_PKcPP12pthread_attr_nid_postfix(void** thread, void* (APS5_VABI* entry)(void*), void* argument, const char* name, void* attribute) {
    return _Thrd_start_with_name_attr_nid_postfix(thread, entry, argument, name, attribute);
}

}
