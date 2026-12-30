#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Mutex.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "../include/Pthread.hpp"
#include "../include/Mutex.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#endif
#if defined(__linux__) || defined(__APPLE__)
#include <unistd.h>
#endif

namespace {

constexpr int sceNotPermitted = static_cast<int>(0x80020001u);
constexpr int sceDeadlock = static_cast<int>(0x8002000bu);
constexpr int sceBusy = static_cast<int>(0x80020010u);
constexpr int sceTimedOut = static_cast<int>(0x8002003cu);
constexpr int posixAgain = 35;
constexpr int posixInvalid = 22;
constexpr std::size_t MaxObjectNameBytes = 32;
constexpr int posixFault = 14;
std::mutex& InitializationMutex() {
    static std::mutex mutex;
    return mutex;
}

PthreadMutex destroyedMutex() {
    return reinterpret_cast<PthreadMutex>(std::uintptr_t{2});
}

PthreadMutex adaptiveInitializer() {
    return reinterpret_cast<PthreadMutex>(std::uintptr_t{1});
}

bool isInitializedMutex(PthreadMutex mutex) {
    return mutex && mutex != destroyedMutex() && mutex != adaptiveInitializer();
}

PthreadMutex resolveMutex(PthreadMutex* mutex, bool initialize, const char* funcName, int& error) {
    error = 0;
    if (!mutex)
        throw std::invalid_argument("Mutex pointer is null");
    {
        const int savedErrno = errno;
        const bool readable = MutexOperations::ProbeSlot(mutex);
        errno = savedErrno;
        if (!readable)
            GuestFault_nid_no_patch(funcName);
    }
    std::atomic_ref<PthreadMutex> slot(*mutex);
    {
        const auto loaded = slot.load(std::memory_order_acquire);
        if (isInitializedMutex(loaded))
            return loaded;
        if (loaded == destroyedMutex())
            return nullptr;
    }
    if (!initialize)
        throw std::runtime_error("Mutex is not initialized");
    if (!GuestWritable_nid_no_patch(mutex, sizeof(*mutex))) {
        error = SCE_KERNEL_ERROR_EFAULT;
        return nullptr;
    }
    std::lock_guard lock(InitializationMutex());
    auto current = slot.load(std::memory_order_acquire);
    for (;;) {
        if (current == destroyedMutex())
            return nullptr;
        if (current && current != adaptiveInitializer())
            return current;
        if (!initialize)
            throw std::runtime_error("Mutex is not initialized");
        auto* created = new PthreadMutexPrivate();
        if (current == adaptiveInitializer())
            created->SetType(MutexType::Adaptive);
        if (slot.compare_exchange_strong(current, created, std::memory_order_acq_rel, std::memory_order_acquire))
            return created;
        delete created;
    }
}

std::atomic<std::uint64_t> g_mutexYields{0};

template<typename TNative>
bool spinAcquire(PthreadMutex mutex, TNative& native) {
    static const bool multiprocessor = std::thread::hardware_concurrency() > 1;
    const int spins = multiprocessor ? mutex->_spinloops.load(std::memory_order_relaxed) : 0;
    return MutexOperations::SpinAcquire(spins, mutex->_yieldloops.load(std::memory_order_relaxed), [&] {
        return mutex->_owner.load(std::memory_order_relaxed) == std::thread::id{} && native.try_lock();
    }, [] {
#if defined(__x86_64__) || defined(_M_X64)
        _mm_pause();
#endif
    }, [] {
        g_mutexYields.fetch_add(1, std::memory_order_relaxed);
        std::this_thread::yield();
    });
}

template<typename TAcquire>
int acquireMutex(PthreadMutex mutex, TAcquire acquire, int unavailable, bool tryOnly) {
    if (!mutex)
        return SCE_KERNEL_ERROR_EINVAL;
    const auto thread = std::this_thread::get_id();
    const bool owned = mutex->_owner.load(std::memory_order_acquire) == thread;
    if (owned && mutex->_type != MutexType::Recursive) {
        if (tryOnly)
            return mutex->_type == MutexType::Adaptive ? SCE_KERNEL_ERROR_EINVAL : sceBusy;
        if (mutex->_type == MutexType::ErrorCheck || mutex->_type == MutexType::Adaptive)
            return sceDeadlock;
        throw std::runtime_error("Mutex is already owned by the current thread");
    }
    if (owned && mutex->_count == std::numeric_limits<int>::max())
        throw std::overflow_error("Recursive mutex lock count overflow");
    const auto take = [&](auto& native) {
        return (!tryOnly && !owned && spinAcquire(mutex, native)) || acquire(native);
    };
    if (mutex->_type == MutexType::Recursive) {
        if (!take(mutex->_rmtx))
            return unavailable;
        ++mutex->_count;
    } else {
        if (!take(mutex->_mtx))
            return unavailable;
    }
    mutex->_owner.store(thread, std::memory_order_release);
    return 0;
}

}

bool MutexOperations::SpinAcquire(PthreadMutex mutex, std::timed_mutex& native) {
    return spinAcquire(mutex, native);
}

bool MutexOperations::SpinAcquire(PthreadMutex mutex, RecursiveTimedMutex& native) {
    return spinAcquire(mutex, native);
}

bool MutexOperations::IsOwned(const PthreadMutex* mutex) {
    if (!mutex)
        throw std::invalid_argument("Mutex pointer is null");
    const auto current = std::atomic_ref<PthreadMutex>(*const_cast<PthreadMutex*>(mutex)).load(std::memory_order_acquire);
    if (!isInitializedMutex(current))
        return false;
    return current->_owner.load(std::memory_order_acquire) == std::this_thread::get_id();
}

int MutexOperations::LoadAttribute(const PthreadMutexattr* attr, PthreadMutexattr& handle) {
    if (!attr)
        return SCE_KERNEL_ERROR_EINVAL;
    if (!GuestCopyIn_nid_no_patch(&handle, attr, sizeof(handle)))
        return SCE_KERNEL_ERROR_EFAULT;
    return handle ? 0 : SCE_KERNEL_ERROR_EINVAL;
}

int MutexOperations::Timedlock(PthreadMutex* mutex, const KernelTimespec* abstime) {
    if (!abstime || abstime->tv_sec < 0 || abstime->tv_nsec < 0 || abstime->tv_nsec >= 1000000000)
        throw std::invalid_argument("Invalid absolute mutex timeout");
    const auto maximum = std::chrono::nanoseconds::max().count();
    if (abstime->tv_sec > (maximum - abstime->tv_nsec) / 1000000000)
        throw std::overflow_error("Absolute mutex timeout exceeds the host clock range");
    const auto duration = std::chrono::nanoseconds(abstime->tv_sec * 1000000000 + abstime->tv_nsec);
    if (std::chrono::duration<long double>(duration) >= std::chrono::duration<long double>(std::chrono::system_clock::duration::max()))
        throw std::overflow_error("Absolute mutex timeout exceeds the host clock range");
    const auto deadline = std::chrono::system_clock::time_point(std::chrono::duration_cast<std::chrono::system_clock::duration>(duration));
    int error = 0;
    auto* current = resolveMutex(mutex, true, __func__, error);
    if (error) return error;
    return acquireMutex(current, [&](auto& native) {
#ifdef _WIN32
        for (;;) {
            const auto now = std::chrono::system_clock::now();
            if (now >= deadline) return native.try_lock();
            const auto remaining = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - now).count();
            const std::uint64_t slice = TimedWait::NowNanos() + static_cast<std::uint64_t>(std::min<std::int64_t>(remaining, 100000000));
            if (TimedWait::ParkAcquire(current, [&] { return native.try_lock(); }, &slice)) return true;
        }
#else
        static_cast<void>(current);
        const TimedWait::SuspendSafeWait safe;
        return native.try_lock_until(deadline);
#endif
    }, sceTimedOut, false);
}

int MutexOperations::LockUntil(PthreadMutex* mutex, std::uint64_t deadlineNanos, const char* funcName) {
    int error = 0;
    auto* current = resolveMutex(mutex, true, funcName, error);
    if (error) return error;
    if (current && current->_type != MutexType::Recursive && current->_owner.load(std::memory_order_acquire) == std::this_thread::get_id()) {
        TimedWait::SleepUntil(deadlineNanos);
        return sceTimedOut;
    }
    return acquireMutex(current, [=](auto& native) {
        return TimedWait::AcquireUntil(current, deadlineNanos, [&] { return native.try_lock(); }, [&](std::uint64_t micros) {
#ifndef _WIN32
            const TimedWait::SuspendSafeWait safe;
#endif
            return native.try_lock_for(std::chrono::microseconds(micros));
        });
    }, sceTimedOut, false);
}

extern "C" {

int APS5_VABI scePthreadMutexattrInit(PthreadMutexattr* attr) {
    auto created = std::make_unique<PthreadMutexattrPrivate>(PthreadMutexattrPrivate{MutexType::ErrorCheck});
    PthreadMutexattr handle = created.get();
    if (!GuestCopyOut_nid_no_patch(attr, &handle, sizeof(handle)))
        return SCE_KERNEL_ERROR_EFAULT;
    created.release();
    return 0;
}

int APS5_VABI scePthreadMutexattrDestroy(PthreadMutexattr* attr) {
    PthreadMutexattr handle = nullptr;
    if (const int error = MutexOperations::LoadAttribute(attr, handle))
        return error;
    const PthreadMutexattr cleared = nullptr;
    if (!GuestCopyOut_nid_no_patch(attr, &cleared, sizeof(cleared)))
        return SCE_KERNEL_ERROR_EFAULT;
    delete handle;
    return 0;
}

int APS5_VABI scePthreadMutexattrSetkind(PthreadMutexattr* attr, int kind) {
    return sceKernelError(pthread_mutexattr_setkind_np_nid_postfix(attr, kind));
}

int APS5_VABI scePthreadMutexattrGetkind(PthreadMutexattr attr) {
    return sceKernelError(pthread_mutexattr_getkind_np_nid_postfix(attr));
}

int APS5_VABI scePthreadMutexattrSettype(PthreadMutexattr* attr, int type) {
    PthreadMutexattr handle = nullptr;
    if (const int error = MutexOperations::LoadAttribute(attr, handle))
        return error;
    switch (type) {
    case 1: handle->type = MutexType::ErrorCheck; break;
    case 2: handle->type = MutexType::Recursive; break;
    case 3: handle->type = MutexType::Normal; break;
    case 4: handle->type = MutexType::Adaptive; break;
    default: return SCE_KERNEL_ERROR_EINVAL;
    }
    return 0;
}

int APS5_VABI scePthreadMutexInit(PthreadMutex* mutex, const PthreadMutexattr* attr, const char*) {
    if (!mutex)
        GuestFault_nid_no_patch(__func__);
    PthreadMutexattr handle = nullptr;
    if (attr && !GuestCopyIn_nid_no_patch(&handle, attr, sizeof(handle)))
        return SCE_KERNEL_ERROR_EFAULT;
    PthreadMutexattrPrivate attributes{};
    if (handle && !GuestCopyIn_nid_no_patch(&attributes, handle, sizeof(attributes)))
        return SCE_KERNEL_ERROR_EFAULT;
    if (handle && (attributes.type < MutexType::ErrorCheck || attributes.type > MutexType::Adaptive))
        return SCE_KERNEL_ERROR_EINVAL;
    auto replacement = std::make_unique<PthreadMutexPrivate>();
    if (handle) {
        replacement->SetType(attributes.type);
        replacement->_protocol = attributes.protocol;
        replacement->_ceiling = attributes.ceiling;
    }
    std::lock_guard lock(InitializationMutex());
    PthreadMutex current = nullptr;
    if (!GuestCopyIn_nid_no_patch(&current, mutex, sizeof(current)) || !GuestCopyOut_nid_no_patch(mutex, &current, sizeof(current)))
        return SCE_KERNEL_ERROR_EFAULT;
    std::atomic_ref<PthreadMutex>(*mutex).store(replacement.release(), std::memory_order_release);
    return 0;
}

int APS5_VABI scePthreadMutexDestroy(PthreadMutex* mutex) {
    if (!mutex)
        GuestFault_nid_no_patch(__func__);
    PthreadMutex probe = nullptr;
    const int savedErrno = errno;
    const bool readable = GuestCopyIn_nid_no_patch(&probe, mutex, sizeof(probe));
    errno = savedErrno;
    if (!readable)
        GuestFault_nid_no_patch(__func__);
    std::lock_guard lock(InitializationMutex());
    PthreadMutex destroyed = destroyedMutex();
    if (*mutex == destroyed)
        return SCE_KERNEL_ERROR_EINVAL;
    if (*mutex == adaptiveInitializer()) {
        if (!GuestCopyOut_nid_no_patch(mutex, &destroyed, sizeof(destroyed)))
            return SCE_KERNEL_ERROR_EFAULT;
        return 0;
    }
    PthreadMutex released = *mutex;
    if (released) {
        if (released->_owner.load(std::memory_order_acquire) != std::thread::id{})
            return SCE_KERNEL_ERROR_EBUSY;
        const bool locked = released->_type == MutexType::Recursive ? released->_rmtx.try_lock() : released->_mtx.try_lock();
        if (!locked)
            return SCE_KERNEL_ERROR_EBUSY;
        if (!GuestCopyOut_nid_no_patch(mutex, &destroyed, sizeof(destroyed))) {
            if (released->_type == MutexType::Recursive) released->_rmtx.unlock();
            else released->_mtx.unlock();
            return SCE_KERNEL_ERROR_EFAULT;
        }
        if (released->_type == MutexType::Recursive) released->_rmtx.unlock();
        else released->_mtx.unlock();
        delete released;
        return 0;
    }
    if (!GuestCopyOut_nid_no_patch(mutex, &destroyed, sizeof(destroyed)))
        return SCE_KERNEL_ERROR_EFAULT;
    return 0;
}

int APS5_VABI scePthreadMutexLock(PthreadMutex* mutex) {
    int error = 0;
    auto* current = resolveMutex(mutex, true, __func__, error);
    if (error) return error;
    return acquireMutex(current, [current](auto& native) {
#ifdef _WIN32
        return TimedWait::ParkAcquire(current, [&] { return native.try_lock(); }, nullptr);
#else
        static_cast<void>(current);
        const TimedWait::SuspendSafeWait safe;
        native.lock();
        return true;
#endif
    }, 0, false);
}

bool MutexOperations::ProbeSlot(const PthreadMutex* mutex, PthreadMutex* value) {
    PthreadMutex probe = nullptr;
#ifdef _WIN32
    if (!GuestArena::GuestArenaCopyGuarded_nid_no_patch(reinterpret_cast<std::uintptr_t>(mutex), &probe, sizeof(probe)))
        return false;
#elif defined(__linux__) || defined(__APPLE__)
    const auto copyIn = [&] { return GuestCopyInUnsynced_nid_no_patch(&probe, mutex, sizeof(probe)); };
    if (!copyIn()) {
        const auto first = reinterpret_cast<std::uintptr_t>(mutex);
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
    if (!GuestCopyInUnsynced_nid_no_patch(&probe, mutex, sizeof(probe)))
        return false;
#endif
    if (value)
        *value = probe;
    return true;
}

int APS5_VABI scePthreadMutexUnlock(PthreadMutex* mutex) {
    if (!mutex)
        throw std::invalid_argument("Mutex pointer is null");
    if (!MutexOperations::ProbeSlot(mutex))
        return SCE_KERNEL_ERROR_EFAULT;
    return MutexOperations::Unlock(mutex);
}

int MutexOperations::Unlock(PthreadMutex* mutex) {
    auto* current = std::atomic_ref<PthreadMutex>(*mutex).load(std::memory_order_acquire);
    if (current == destroyedMutex())
        return SCE_KERNEL_ERROR_EINVAL;
    if (!isInitializedMutex(current) || current->_owner.load(std::memory_order_acquire) != std::this_thread::get_id())
        return sceNotPermitted;
    bool released = true;
    if (current->_type == MutexType::Recursive) {
        released = --current->_count == 0;
        if (released)
            current->_owner.store(std::thread::id{}, std::memory_order_release);
        current->_rmtx.unlock();
    } else {
        current->_owner.store(std::thread::id{}, std::memory_order_release);
        current->_mtx.unlock();
    }
#ifdef _WIN32
    if (released) TimedWait::Unpark(current);
#else
    static_cast<void>(released);
#endif
    return 0;
}

int APS5_VABI scePthreadMutexTimedlock(PthreadMutex* mutex, KernelUseconds usec) {
    return MutexOperations::LockUntil(mutex, TimedWait::DeadlineNanos(usec), __func__);
}

int APS5_VABI scePthreadMutexTrylock(PthreadMutex* mutex) {
    int error = 0;
    auto* current = resolveMutex(mutex, true, __func__, error);
    if (error) return error;
    return acquireMutex(current, [](auto& native) { return native.try_lock(); }, sceBusy, true);
}

int APS5_VABI scePthreadMutexGetspinloops(PthreadMutex* mutex, int* count) {
    if (mutex) {
        PthreadMutex probe = nullptr;
        if (!GuestCopyIn_nid_no_patch(&probe, mutex, sizeof(probe)))
            return SCE_KERNEL_ERROR_EFAULT;
    }
    int error = 0;
    auto* current = resolveMutex(mutex, true, __func__, error);
    if (error) return error;
    if (!current)
        return SCE_KERNEL_ERROR_EINVAL;
    const int value = current->_spinloops;
    if (!GuestCopyOut_nid_no_patch(count, &value, sizeof(value)))
        return SCE_KERNEL_ERROR_EFAULT;
    return 0;
}

int APS5_VABI scePthreadMutexSetspinloops(PthreadMutex* mutex, int count) {
    if (!mutex) GuestFault_nid_no_patch(__func__);
    PthreadMutex probe = nullptr;
    if (!GuestCopyIn_nid_no_patch(&probe, mutex, sizeof(probe)))
        return SCE_KERNEL_ERROR_EFAULT;
    int error = 0;
    auto* current = resolveMutex(mutex, true, __func__, error);
    if (error) return error;
    if (!current)
        return SCE_KERNEL_ERROR_EINVAL;
    current->_spinloops = count;
    return 0;
}

int APS5_VABI scePthreadMutexGetyieldloops(PthreadMutex* mutex, int* count) {
    if (mutex) {
        PthreadMutex probe = nullptr;
        if (!GuestCopyIn_nid_no_patch(&probe, mutex, sizeof(probe)))
            return SCE_KERNEL_ERROR_EFAULT;
    }
    int error = 0;
    auto* current = resolveMutex(mutex, true, __func__, error);
    if (error) return error;
    if (!current)
        return SCE_KERNEL_ERROR_EINVAL;
    const int value = current->_yieldloops;
    if (!GuestCopyOut_nid_no_patch(count, &value, sizeof(value)))
        return SCE_KERNEL_ERROR_EFAULT;
    return 0;
}

int APS5_VABI scePthreadMutexSetyieldloops(PthreadMutex* mutex, int count) {
    if (mutex) {
        PthreadMutex probe = nullptr;
        if (!GuestCopyIn_nid_no_patch(&probe, mutex, sizeof(probe)))
            return SCE_KERNEL_ERROR_EFAULT;
    }
    int error = 0;
    auto* current = resolveMutex(mutex, true, __func__, error);
    if (error) return error;
    if (!current)
        return SCE_KERNEL_ERROR_EINVAL;
    current->_yieldloops = count;
    return 0;
}

std::uint64_t MutexYieldsForTest_nid_no_patch() {
    return g_mutexYields.load(std::memory_order_relaxed);
}

int APS5_VABI pthread_mutex_setname_np_nid_postfix(PthreadMutex* mutex, const char* name) {
    if (!mutex)
        GuestFault_nid_no_patch(__func__);
    PthreadMutex probe = nullptr;
    if (!GuestCopyIn_nid_no_patch(&probe, mutex, sizeof(probe)))
        return posixFault;
    std::lock_guard lock(InitializationMutex());
    const auto current = std::atomic_ref<PthreadMutex>(*mutex).load(std::memory_order_acquire);
    if (!isInitializedMutex(current))
        throw std::invalid_argument("pthread_mutex_setname_np: mutex is statically initialized or destroyed");
    if (current->_named)
        return posixAgain;
    if (!name)
        return posixInvalid;
    std::string copy;
    if (const int error = CopyGuestString_nid_no_patch(name, MaxObjectNameBytes, copy))
        return error;
    current->_name = std::move(copy);
    current->_named = true;
    return 0;
}

}
