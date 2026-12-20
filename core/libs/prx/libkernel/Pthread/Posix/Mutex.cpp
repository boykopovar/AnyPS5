#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "../include/Pthread.hpp"
#include "../include/Mutex.hpp"
#include "Common.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include <atomic>
#include <stdexcept>
#include <string>

namespace {

constexpr int POSIX_EINVAL = 22;
constexpr int POSIX_PROCESS_PRIVATE = 0;
constexpr int GUEST_REALTIME_CLOCK = 0;
constexpr int POSIX_PRIO_PROTECT = 2;
constexpr int POSIX_SCHED_RR = 3;
constexpr int POSIX_MUTEX_CEILING_MAX = 800;
constexpr int POSIX_MUTEX_CEILING_REJECTED_FROM = 900;
constexpr std::uintptr_t POSIX_ADAPTIVE_MUTEX_INITIALIZER = 1;
constexpr std::uintptr_t POSIX_MUTEX_DESTROYED = 2;

bool _isStaticInitializer(PthreadMutex mutex) {
    const auto value = reinterpret_cast<std::uintptr_t>(mutex);
    return value == 0 || value == POSIX_ADAPTIVE_MUTEX_INITIALIZER;
}

PthreadMutexPrivate* _priorityProtected(PthreadMutex* mutex, const char* funcName) {
    if (!mutex) throw std::runtime_error(std::string(funcName) + ": null mutex");
    const PthreadMutex current = std::atomic_ref<PthreadMutex>(*mutex).load(std::memory_order_acquire);
    if (reinterpret_cast<std::uintptr_t>(current) <= POSIX_MUTEX_DESTROYED || current->_protocol != POSIX_PRIO_PROTECT) return nullptr;
    return current;
}

int _toSce(int result) {
    return result == 0 ? 0 : SceKernelError(result);
}

bool _slotUsable(PthreadMutex* mutex) {
    PthreadMutex current = nullptr;
    return GuestCopyIn_nid_no_patch(&current, mutex, sizeof(current)) && GuestCopyOut_nid_no_patch(mutex, &current, sizeof(current));
}

struct ErrnoGuard {
    int saved = errno;
    ErrnoGuard() = default;
    ErrnoGuard(const ErrnoGuard&) = delete;
    ErrnoGuard& operator=(const ErrnoGuard&) = delete;
    ~ErrnoGuard() { errno = saved; }
};

void _initializeStatic(PthreadMutex* mutex, const char* funcName) {
    if (!mutex) throw std::runtime_error(std::string(funcName) + ": null mutex");
    std::atomic_ref<PthreadMutex> slot(*mutex);
    PthreadMutex current = slot.load(std::memory_order_acquire);
    if (!_isStaticInitializer(current)) return;
    auto* created = new PthreadMutexPrivate();
    created->SetType(reinterpret_cast<std::uintptr_t>(current) == POSIX_ADAPTIVE_MUTEX_INITIALIZER ? MutexType::Adaptive : MutexType::ErrorCheck);
    if (!slot.compare_exchange_strong(current, created, std::memory_order_acq_rel, std::memory_order_acquire))
        delete created;
}

}

extern "C" {

int APS5_VABI pthread_mutex_destroy_nid_no_patch(PthreadMutex* mutex) {
    if (!mutex) throw std::runtime_error("pthread_mutex_destroy: null mutex");
    PthreadMutex current = nullptr;
    if (!GuestCopyIn_nid_no_patch(&current, mutex, sizeof(current))) return PosixThread::GUEST_EFAULT;
    if (_isStaticInitializer(current)) {
        if (current && !GuestCopyOut_nid_no_patch(mutex, &(current = nullptr), sizeof(current))) return PosixThread::GUEST_EFAULT;
        return 0;
    }
    return PosixThread::ToErrno(scePthreadMutexDestroy(mutex));
}
int APS5_VABI pthread_mutex_destroy_nid_postfix(PthreadMutex* mutex) {
    return pthread_mutex_destroy_nid_no_patch(mutex);
}

int APS5_VABI pthread_mutex_init_nid_no_patch(PthreadMutex* mutex, const PthreadMutexattr* attr) {
    PthreadMutexattr handle = nullptr;
    if (attr) {
        if (!GuestCopyIn_nid_no_patch(&handle, attr, sizeof(handle))) return PosixThread::GUEST_EFAULT;
        PthreadMutexattrPrivate attributes{};
        if (handle && !GuestCopyIn_nid_no_patch(&attributes, handle, sizeof(attributes))) return PosixThread::GUEST_EFAULT;
        if (handle && (attributes.type < MutexType::ErrorCheck || attributes.type > MutexType::Adaptive)) return POSIX_EINVAL;
    }
    if (mutex && !_slotUsable(mutex)) return PosixThread::GUEST_EFAULT;
    const int result = scePthreadMutexInit(mutex, attr, nullptr);
    if (result == 0 && !handle) {
        PthreadMutex created = nullptr;
        if (!GuestCopyIn_nid_no_patch(&created, mutex, sizeof(created))) return PosixThread::GUEST_EFAULT;
        created->_type = MutexType::ErrorCheck;
    }
    return PosixThread::ToErrno(result);
}
int APS5_VABI pthread_mutex_init_nid_postfix(PthreadMutex* mutex, const PthreadMutexattr* attr) {
    return pthread_mutex_init_nid_no_patch(mutex, attr);
}


int APS5_VABI pthread_mutex_lock_nid_no_patch(PthreadMutex* mutex) {
    _initializeStatic(mutex, __func__);
    return PosixThread::ToErrno(scePthreadMutexLock(mutex));
}
int APS5_VABI pthread_mutex_lock_nid_postfix(PthreadMutex* mutex) {
    return pthread_mutex_lock_nid_no_patch(mutex);
}


int APS5_VABI pthread_mutex_timedlock_nid_no_patch(PthreadMutex* mutex, const KernelTimespec* abstime) {
    if (!abstime) return pthread_mutex_lock_nid_postfix(mutex);
    _initializeStatic(mutex, __func__);
    if (scePthreadMutexTrylock(mutex) == 0) return 0;
    KernelUseconds usec = 0;
    if (!PosixThread::RelativeMicroseconds(GUEST_REALTIME_CLOCK, abstime, &usec)) return POSIX_EINVAL;
    return PosixThread::ToErrno(scePthreadMutexTimedlock(mutex, usec));
}
int APS5_VABI pthread_mutex_timedlock_nid_postfix(PthreadMutex* mutex, const KernelTimespec* abstime) {
    return pthread_mutex_timedlock_nid_no_patch(mutex, abstime);
}


int APS5_VABI pthread_mutex_trylock_nid_no_patch(PthreadMutex* mutex) {
    _initializeStatic(mutex, __func__);
    return PosixThread::ToErrno(scePthreadMutexTrylock(mutex));
}
int APS5_VABI pthread_mutex_trylock_nid_postfix(PthreadMutex* mutex) {
    return pthread_mutex_trylock_nid_no_patch(mutex);
}

int APS5_VABI pthread_mutex_unlock_nid_no_patch(PthreadMutex* mutex) {
    if (!mutex) throw std::runtime_error("pthread_mutex_unlock: null mutex");
    PthreadMutex probe = nullptr;
    if (!MutexOperations::ProbeSlot(mutex, &probe)) return PosixThread::GUEST_EFAULT;
    if (_isStaticInitializer(probe)) {
        if (!GuestWritable_nid_no_patch(mutex, sizeof(*mutex))) return PosixThread::GUEST_EFAULT;
        _initializeStatic(mutex, __func__);
    }
    return PosixThread::ToErrno(MutexOperations::Unlock(mutex));
}
int APS5_VABI pthread_mutex_unlock_nid_postfix(PthreadMutex* mutex) {
    return pthread_mutex_unlock_nid_no_patch(mutex);
}


int APS5_VABI pthread_mutex_reltimedlock_np_nid_no_patch(PthreadMutex* mutex, KernelUseconds usec) {
    _initializeStatic(mutex, __func__);
    return PosixThread::ToErrno(scePthreadMutexTimedlock(mutex, usec));
}
int APS5_VABI pthread_mutex_reltimedlock_np_nid_postfix(PthreadMutex* mutex, KernelUseconds usec) {
    return pthread_mutex_reltimedlock_np_nid_no_patch(mutex, usec);
}


int APS5_VABI pthread_mutex_getprioceiling_nid_no_patch(const PthreadMutex* mutex, int* prioceiling) {
    auto* current = _priorityProtected(const_cast<PthreadMutex*>(mutex), "pthread_mutex_getprioceiling");
    if (!current) return POSIX_EINVAL;
    if (!prioceiling) throw std::runtime_error("pthread_mutex_getprioceiling: null prioceiling");
    const int savedErrno = errno;
    const int ceiling = current->_ceiling;
    if (!GuestCopyOut_nid_no_patch(prioceiling, &ceiling, sizeof(ceiling))) {
        errno = savedErrno;
        throw std::runtime_error("pthread_mutex_getprioceiling: unwritable prioceiling");
    }
    errno = savedErrno;
    return 0;
}
int APS5_VABI pthread_mutex_getprioceiling_nid_postfix(const PthreadMutex* mutex, int* prioceiling) {
    return pthread_mutex_getprioceiling_nid_no_patch(mutex, prioceiling);
}


int APS5_VABI pthread_mutex_setprioceiling_nid_no_patch(PthreadMutex* mutex, int ceiling, int* oldCeiling) {
    auto* current = _priorityProtected(mutex, "pthread_mutex_setprioceiling");
    if (!current) return POSIX_EINVAL;
    if (ceiling < sched_get_priority_min_nid_postfix(POSIX_SCHED_RR) || ceiling >= POSIX_MUTEX_CEILING_REJECTED_FROM) return POSIX_EINVAL;
    if (ceiling > POSIX_MUTEX_CEILING_MAX)
        throw std::runtime_error("pthread_mutex_setprioceiling: ceiling " + std::to_string(ceiling) + " is not measured on the console");
    if (oldCeiling) {
        const int probeValue = current->_ceiling;
        const int savedErrno = errno;
        if (!GuestCopyOut_nid_no_patch(oldCeiling, &probeValue, sizeof(probeValue))) {
            errno = savedErrno;
            throw std::runtime_error("pthread_mutex_setprioceiling: unwritable oldCeiling");
        }
        errno = savedErrno;
    }
    const bool owned = MutexOperations::IsOwned(mutex);
    if (!owned) {
        if (const int result = scePthreadMutexLock(mutex)) return PosixThread::ToErrno(result);
    }
    const int previous = current->_ceiling;
    current->_ceiling = ceiling;
    if (!owned && scePthreadMutexUnlock(mutex) != 0) throw std::runtime_error("pthread_mutex_setprioceiling: unlock failed");
    if (oldCeiling) {
        const int savedErrno = errno;
        if (!GuestCopyOut_nid_no_patch(oldCeiling, &previous, sizeof(previous))) {
            errno = savedErrno;
            throw std::runtime_error("pthread_mutex_setprioceiling: unwritable oldCeiling");
        }
        errno = savedErrno;
    }
    return 0;
}
int APS5_VABI pthread_mutex_setprioceiling_nid_postfix(PthreadMutex* mutex, int ceiling, int* oldCeiling) {
    return pthread_mutex_setprioceiling_nid_no_patch(mutex, ceiling, oldCeiling);
}


int APS5_VABI scePthreadMutexGetprioceiling(PthreadMutex* mutex, int* prioceiling) {
    return _toSce(pthread_mutex_getprioceiling_nid_postfix(mutex, prioceiling));
}

int APS5_VABI scePthreadMutexSetprioceiling(PthreadMutex* mutex, int ceiling, int* oldCeiling) {
    return _toSce(pthread_mutex_setprioceiling_nid_postfix(mutex, ceiling, oldCeiling));
}

int APS5_VABI pthread_mutex_isowned_np_nid_no_patch(PthreadMutex* mutex) {
    return MutexOperations::IsOwned(mutex) ? 1 : 0;
}
int APS5_VABI pthread_mutex_isowned_np_nid_postfix(PthreadMutex* mutex) {
    return pthread_mutex_isowned_np_nid_no_patch(mutex);
}


int APS5_VABI pthread_mutex_getspinloops_np_nid_no_patch(PthreadMutex* mutex, int* count) {
    return PosixThread::ToErrno(scePthreadMutexGetspinloops(mutex, count));
}
int APS5_VABI pthread_mutex_getspinloops_np_nid_postfix(PthreadMutex* mutex, int* count) {
    return pthread_mutex_getspinloops_np_nid_no_patch(mutex, count);
}


int APS5_VABI pthread_mutex_setspinloops_np_nid_no_patch(PthreadMutex* mutex, int count) {
    return PosixThread::ToErrno(scePthreadMutexSetspinloops(mutex, count));
}
int APS5_VABI pthread_mutex_setspinloops_np_nid_postfix(PthreadMutex* mutex, int count) {
    return pthread_mutex_setspinloops_np_nid_no_patch(mutex, count);
}


int APS5_VABI pthread_mutex_getyieldloops_np_nid_no_patch(PthreadMutex* mutex, int* count) {
    return PosixThread::ToErrno(scePthreadMutexGetyieldloops(mutex, count));
}
int APS5_VABI pthread_mutex_getyieldloops_np_nid_postfix(PthreadMutex* mutex, int* count) {
    return pthread_mutex_getyieldloops_np_nid_no_patch(mutex, count);
}


int APS5_VABI pthread_mutex_setyieldloops_np_nid_no_patch(PthreadMutex* mutex, int count) {
    return PosixThread::ToErrno(scePthreadMutexSetyieldloops(mutex, count));
}
int APS5_VABI pthread_mutex_setyieldloops_np_nid_postfix(PthreadMutex* mutex, int count) {
    return pthread_mutex_setyieldloops_np_nid_no_patch(mutex, count);
}


int APS5_VABI pthread_mutexattr_destroy_nid_no_patch(PthreadMutexattr* attr) {
    return PosixThread::ToErrno(scePthreadMutexattrDestroy(attr));
}
int APS5_VABI pthread_mutexattr_destroy_nid_postfix(PthreadMutexattr* attr) {
    return pthread_mutexattr_destroy_nid_no_patch(attr);
}


int APS5_VABI pthread_mutexattr_init_nid_no_patch(PthreadMutexattr* attr) {
    return PosixThread::ToErrno(scePthreadMutexattrInit(attr));
}
int APS5_VABI pthread_mutexattr_init_nid_postfix(PthreadMutexattr* attr) {
    return pthread_mutexattr_init_nid_no_patch(attr);
}


int APS5_VABI pthread_mutexattr_getpshared_nid_no_patch(const PthreadMutexattr* attr, int* pshared) {
    ErrnoGuard errnoGuard;
    PthreadMutexattr handle = nullptr;
    if (const int error = MutexOperations::LoadAttribute(attr, handle)) return PosixThread::ToErrno(error);
    if (!GuestCopyOut_nid_no_patch(pshared, &handle->pshared, sizeof(handle->pshared))) return PosixThread::GUEST_EFAULT;
    return 0;
}
int APS5_VABI pthread_mutexattr_getpshared_nid_postfix(const PthreadMutexattr* attr, int* pshared) {
    return pthread_mutexattr_getpshared_nid_no_patch(attr, pshared);
}


int APS5_VABI pthread_mutexattr_setpshared_nid_no_patch(PthreadMutexattr* attr, int pshared) {
    PthreadMutexattr handle = nullptr;
    if (const int error = MutexOperations::LoadAttribute(attr, handle)) return PosixThread::ToErrno(error);
    if (pshared != POSIX_PROCESS_PRIVATE) return POSIX_EINVAL;
    handle->pshared = pshared;
    return 0;
}
int APS5_VABI pthread_mutexattr_setpshared_nid_postfix(PthreadMutexattr* attr, int pshared) {
    return pthread_mutexattr_setpshared_nid_no_patch(attr, pshared);
}


int APS5_VABI pthread_mutexattr_setprotocol_nid_no_patch(PthreadMutexattr* attr, int protocol) {
    PthreadMutexattr handle = nullptr;
    if (const int error = MutexOperations::LoadAttribute(attr, handle)) return PosixThread::ToErrno(error);
    if (protocol < 0 || protocol > POSIX_PRIO_PROTECT) return POSIX_EINVAL;
    handle->protocol = protocol;
    handle->ceiling = sched_get_priority_max_nid_postfix(POSIX_SCHED_RR);
    return 0;
}
int APS5_VABI pthread_mutexattr_setprotocol_nid_postfix(PthreadMutexattr* attr, int protocol) {
    return pthread_mutexattr_setprotocol_nid_no_patch(attr, protocol);
}


int APS5_VABI pthread_mutexattr_getprotocol_nid_no_patch(const PthreadMutexattr* attr, int* protocol) {
    ErrnoGuard errnoGuard;
    PthreadMutexattr handle = nullptr;
    if (const int error = MutexOperations::LoadAttribute(attr, handle)) return PosixThread::ToErrno(error);
    if (!GuestCopyOut_nid_no_patch(protocol, &handle->protocol, sizeof(handle->protocol))) return PosixThread::GUEST_EFAULT;
    return 0;
}
int APS5_VABI pthread_mutexattr_getprotocol_nid_postfix(const PthreadMutexattr* attr, int* protocol) {
    return pthread_mutexattr_getprotocol_nid_no_patch(attr, protocol);
}


int APS5_VABI pthread_mutexattr_setprioceiling_nid_no_patch(PthreadMutexattr* attr, int prioceiling) {
    PthreadMutexattr handle = nullptr;
    if (const int error = MutexOperations::LoadAttribute(attr, handle)) return PosixThread::ToErrno(error);
    if (handle->protocol != POSIX_PRIO_PROTECT || prioceiling < 256 || prioceiling > 767) return POSIX_EINVAL;
    handle->ceiling = prioceiling;
    return 0;
}
int APS5_VABI pthread_mutexattr_setprioceiling_nid_postfix(PthreadMutexattr* attr, int prioceiling) {
    return pthread_mutexattr_setprioceiling_nid_no_patch(attr, prioceiling);
}


int APS5_VABI pthread_mutexattr_getprioceiling_nid_no_patch(const PthreadMutexattr* attr, int* prioceiling) {
    ErrnoGuard errnoGuard;
    PthreadMutexattr handle = nullptr;
    if (const int error = MutexOperations::LoadAttribute(attr, handle)) return PosixThread::ToErrno(error);
    if (handle->protocol != POSIX_PRIO_PROTECT) return POSIX_EINVAL;
    if (!GuestCopyOut_nid_no_patch(prioceiling, &handle->ceiling, sizeof(handle->ceiling))) return PosixThread::GUEST_EFAULT;
    return 0;
}
int APS5_VABI pthread_mutexattr_getprioceiling_nid_postfix(const PthreadMutexattr* attr, int* prioceiling) {
    return pthread_mutexattr_getprioceiling_nid_no_patch(attr, prioceiling);
}


int APS5_VABI pthread_mutexattr_settype_nid_no_patch(PthreadMutexattr* attr, int type) {
    return PosixThread::ToErrno(scePthreadMutexattrSettype(attr, type));
}
int APS5_VABI pthread_mutexattr_settype_nid_postfix(PthreadMutexattr* attr, int type) {
    return pthread_mutexattr_settype_nid_no_patch(attr, type);
}


int APS5_VABI pthread_mutexattr_gettype_nid_no_patch(const PthreadMutexattr* attr, int* type) {
    ErrnoGuard errnoGuard;
    PthreadMutexattr handle = nullptr;
    if (const int error = MutexOperations::LoadAttribute(attr, handle)) return PosixThread::ToErrno(error);
    if (static_cast<int>(handle->type) > static_cast<int>(MutexType::Adaptive)) return POSIX_EINVAL;
    const int value = static_cast<int>(handle->type);
    if (!GuestCopyOut_nid_no_patch(type, &value, sizeof(value))) return PosixThread::GUEST_EFAULT;
    return 0;
}
int APS5_VABI pthread_mutexattr_gettype_nid_postfix(const PthreadMutexattr* attr, int* type) {
    return pthread_mutexattr_gettype_nid_no_patch(attr, type);
}


int APS5_VABI pthread_mutexattr_setkind_np_nid_no_patch(PthreadMutexattr* attr, int kind) {
    PthreadMutexattr handle = nullptr;
    if (const int error = MutexOperations::LoadAttribute(attr, handle)) {
        *__error_nid_postfix() = PosixThread::ToErrno(error);
        return -1;
    }
    handle->type = static_cast<MutexType>(static_cast<std::int32_t>(static_cast<std::int16_t>(kind)));
    return 0;
}
int APS5_VABI pthread_mutexattr_setkind_np_nid_postfix(PthreadMutexattr* attr, int kind) {
    return pthread_mutexattr_setkind_np_nid_no_patch(attr, kind);
}


int APS5_VABI pthread_mutexattr_getkind_np_nid_no_patch(PthreadMutexattr attr) {
    if (!attr) {
        *__error_nid_postfix() = POSIX_EINVAL;
        return -1;
    }
    MutexType type{};
    if (!GuestCopyIn_nid_no_patch(&type, &attr->type, sizeof(type))) {
        *__error_nid_postfix() = PosixThread::GUEST_EFAULT;
        return -1;
    }
    return static_cast<int>(type);
}
int APS5_VABI pthread_mutexattr_getkind_np_nid_postfix(PthreadMutexattr attr) {
    return pthread_mutexattr_getkind_np_nid_no_patch(attr);
}


int APS5_VABI scePthreadMutexattrGettype(const PthreadMutexattr* attr, int* type) {
    return PosixThread::ToSce(pthread_mutexattr_gettype_nid_postfix(attr, type));
}

int APS5_VABI scePthreadMutexattrSetprotocol(PthreadMutexattr* attr, int protocol) {
    return PosixThread::ToSce(pthread_mutexattr_setprotocol_nid_postfix(attr, protocol));
}

int APS5_VABI scePthreadMutexattrGetprotocol(const PthreadMutexattr* attr, int* protocol) {
    return PosixThread::ToSce(pthread_mutexattr_getprotocol_nid_postfix(attr, protocol));
}

int APS5_VABI scePthreadMutexattrSetprioceiling(PthreadMutexattr* attr, int prioceiling) {
    return PosixThread::ToSce(pthread_mutexattr_setprioceiling_nid_postfix(attr, prioceiling));
}

int APS5_VABI scePthreadMutexattrGetprioceiling(const PthreadMutexattr* attr, int* prioceiling) {
    return PosixThread::ToSce(pthread_mutexattr_getprioceiling_nid_postfix(attr, prioceiling));
}

int APS5_VABI scePthreadMutexattrSetpshared(PthreadMutexattr* attr, int pshared) {
    return PosixThread::ToSce(pthread_mutexattr_setpshared_nid_postfix(attr, pshared));
}

int APS5_VABI scePthreadMutexattrGetpshared(const PthreadMutexattr* attr, int* pshared) {
    return PosixThread::ToSce(pthread_mutexattr_getpshared_nid_postfix(attr, pshared));
}

}
