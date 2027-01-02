#include "prx/libkernel/include/Api.hpp"
#include <cstdint>
#include <cstddef>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "../include/Pthread.hpp"
#include "../include/Rwlock.hpp"
#include "Common.hpp"
#include <stdexcept>
#include <string>

namespace {

constexpr int GUEST_REALTIME_CLOCK = 0;
constexpr int PROCESS_PRIVATE = 0;

int toPosix(int result) {
    if (result == 0)
        return 0;
    const auto error = static_cast<std::uint32_t>(result);
    if ((error & 0xffff0000u) != 0x80020000u)
        throw std::runtime_error("Unexpected SCE rwlock error");
    return static_cast<int>(error & 0xffffu);
}

bool initializeStatic(PthreadRwlock* rwlock, const char* funcName) {
    if (!rwlock) GuestFault_nid_no_patch(funcName);
    return RwlockOperations::InitializeSlot(rwlock, funcName);
}

}

extern "C" {

int APS5_VABI pthread_rwlock_destroy_nid_postfix(PthreadRwlock* rwlock) {
    if (!rwlock) GuestFault_nid_no_patch(__func__);
    return toPosix(scePthreadRwlockDestroy(rwlock));
}

int APS5_VABI pthread_rwlock_init_nid_postfix(PthreadRwlock* rwlock, const PthreadRwlockattr* attr) {
    return toPosix(scePthreadRwlockInit(rwlock, attr, nullptr));
}

int APS5_VABI pthread_rwlockattr_destroy_nid_postfix(PthreadRwlockattr* attr) {
    if (attr) {
        PthreadRwlockattr handle = nullptr;
        if (!RwlockOperations::LoadAttribute(attr, handle)) return PosixThread::GUEST_EFAULT;
        if (handle == DESTROYED_RWLOCKATTR) throw std::runtime_error("pthread_rwlockattr_destroy: destroyed attr");
    }
    const int result = toPosix(scePthreadRwlockattrDestroy(attr));
    if (result != 0) return result;
    const PthreadRwlockattr destroyed = DESTROYED_RWLOCKATTR;
    if (!GuestCopyOut_nid_no_patch(attr, &destroyed, sizeof(destroyed))) return PosixThread::GUEST_EFAULT;
    return result;
}

int APS5_VABI pthread_rwlockattr_init_nid_postfix(PthreadRwlockattr* attr) {
    return toPosix(scePthreadRwlockattrInit(attr));
}

int APS5_VABI pthread_rwlockattr_settype_np_nid_postfix(PthreadRwlockattr* attr, int type) {
    return toPosix(scePthreadRwlockattrSettype(attr, type));
}

int APS5_VABI pthread_rwlockattr_getpshared_nid_postfix(const PthreadRwlockattr* attr, int* pshared) {
    if (!attr) throw std::runtime_error("pthread_rwlockattr_getpshared: null attr");
    PthreadRwlockattr handle = nullptr;
    if (!RwlockOperations::LoadAttribute(attr, handle)) return PosixThread::GUEST_EFAULT;
    if (!handle) throw std::runtime_error("pthread_rwlockattr_getpshared: null attr");
    const int value = PROCESS_PRIVATE;
    if (!GuestCopyOut_nid_no_patch(pshared, &value, sizeof(value))) return PosixThread::GUEST_EFAULT;
    return 0;
}

int APS5_VABI pthread_rwlockattr_setpshared_nid_postfix(PthreadRwlockattr* attr, int pshared) {
    if (pshared != PROCESS_PRIVATE) return PosixThread::GUEST_EINVAL;
    if (!attr) throw std::runtime_error("pthread_rwlockattr_setpshared: null attr");
    PthreadRwlockattr handle = nullptr;
    if (!RwlockOperations::LoadAttribute(attr, handle)) return PosixThread::GUEST_EFAULT;
    if (!handle) throw std::runtime_error("pthread_rwlockattr_setpshared: null attr");
    return 0;
}

int APS5_VABI pthread_rwlockattr_gettype_np_nid_postfix(const PthreadRwlockattr* attr, int* type) {
    if (!attr) throw std::runtime_error("pthread_rwlockattr_gettype_np: null attr");
    PthreadRwlockattr handle = nullptr;
    if (!RwlockOperations::LoadAttribute(attr, handle)) return PosixThread::GUEST_EFAULT;
    if (!handle || handle == DESTROYED_RWLOCKATTR) throw std::runtime_error("pthread_rwlockattr_gettype_np: null attr");
    const int value = handle->type;
    if (!GuestCopyOut_nid_no_patch(type, &value, sizeof(value))) return PosixThread::GUEST_EFAULT;
    return 0;
}

int APS5_VABI scePthreadRwlockattrGettype(const PthreadRwlockattr* attr, int* type) {
    return PosixThread::ToSce(pthread_rwlockattr_gettype_np_nid_postfix(attr, type));
}

int APS5_VABI scePthreadRwlockattrSetpshared(PthreadRwlockattr* attr, int pshared) {
    return PosixThread::ToSce(pthread_rwlockattr_setpshared_nid_postfix(attr, pshared));
}

int APS5_VABI scePthreadRwlockattrGetpshared(const PthreadRwlockattr* attr, int* pshared) {
    return PosixThread::ToSce(pthread_rwlockattr_getpshared_nid_postfix(attr, pshared));
}

int APS5_VABI pthread_rwlock_rdlock_nid_postfix(PthreadRwlock* rwlock) {
    if (!initializeStatic(rwlock, __func__)) return PosixThread::GUEST_EFAULT;
    return toPosix(scePthreadRwlockRdlock(rwlock));
}

int APS5_VABI pthread_rwlock_timedrdlock_nid_postfix(PthreadRwlock* rwlock, const KernelTimespec* abstime) {
    if (!initializeStatic(rwlock, __func__)) return PosixThread::GUEST_EFAULT;
    if (!abstime) return pthread_rwlock_rdlock_nid_postfix(rwlock);
    if (scePthreadRwlockTryrdlock(rwlock) == 0) return 0;
    std::uint64_t deadlineNanos = 0;
    if (!PosixThread::AbsoluteDeadlineNanos(GUEST_REALTIME_CLOCK, abstime, &deadlineNanos)) return PosixThread::GUEST_EINVAL;
    return toPosix(RwlockOperations::ReadLockUntil(rwlock, deadlineNanos));
}

int APS5_VABI pthread_rwlock_timedwrlock_nid_postfix(PthreadRwlock* rwlock, const KernelTimespec* abstime) {
    if (!initializeStatic(rwlock, __func__)) return PosixThread::GUEST_EFAULT;
    if (!abstime) return pthread_rwlock_wrlock_nid_postfix(rwlock);
    if (scePthreadRwlockTrywrlock(rwlock) == 0) return 0;
    std::uint64_t deadlineNanos = 0;
    if (!PosixThread::AbsoluteDeadlineNanos(GUEST_REALTIME_CLOCK, abstime, &deadlineNanos)) return PosixThread::GUEST_EINVAL;
    return toPosix(RwlockOperations::WriteLockUntil(rwlock, deadlineNanos));
}

int APS5_VABI pthread_rwlock_reltimedrdlock_np_nid_postfix(PthreadRwlock* rwlock, KernelUseconds usec) {
    if (!initializeStatic(rwlock, __func__)) return PosixThread::GUEST_EFAULT;
    return toPosix(scePthreadRwlockTimedrdlock(rwlock, usec));
}

int APS5_VABI pthread_rwlock_reltimedwrlock_np_nid_postfix(PthreadRwlock* rwlock, KernelUseconds usec) {
    if (!initializeStatic(rwlock, __func__)) return PosixThread::GUEST_EFAULT;
    return toPosix(scePthreadRwlockTimedwrlock(rwlock, usec));
}

int APS5_VABI pthread_rwlock_tryrdlock_nid_postfix(PthreadRwlock* rwlock) {
    if (!initializeStatic(rwlock, __func__)) return PosixThread::GUEST_EFAULT;
    return toPosix(scePthreadRwlockTryrdlock(rwlock));
}

int APS5_VABI pthread_rwlock_trywrlock_nid_postfix(PthreadRwlock* rwlock) {
    if (!initializeStatic(rwlock, __func__)) return PosixThread::GUEST_EFAULT;
    return toPosix(scePthreadRwlockTrywrlock(rwlock));
}

int APS5_VABI pthread_rwlock_unlock_nid_postfix(PthreadRwlock* rwlock) {
    if (!rwlock) GuestFault_nid_no_patch(__func__);
    RwlockOperations::LoadSlot(rwlock, __func__);
    return toPosix(scePthreadRwlockUnlock(rwlock));
}

int APS5_VABI pthread_rwlock_wrlock_nid_postfix(PthreadRwlock* rwlock) {
    if (!initializeStatic(rwlock, __func__)) return PosixThread::GUEST_EFAULT;
    return toPosix(scePthreadRwlockWrlock(rwlock));
}

}
