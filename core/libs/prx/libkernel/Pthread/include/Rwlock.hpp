#ifndef CORE_LIBS_PRX_LIBKERNEL_PTHREAD_RWLOCK_HPP
#define CORE_LIBS_PRX_LIBKERNEL_PTHREAD_RWLOCK_HPP

#include "SceTypes.hpp"
#include <cstdint>

class RwlockOperations {
public:
    static bool LoadAttribute(const PthreadRwlockattr* attr, PthreadRwlockattr& handle);
    static PthreadRwlock LoadSlot(PthreadRwlock* rwlock, const char* funcName);
    static bool InitializeSlot(PthreadRwlock* rwlock, const char* funcName);
    static int ReadLockUntil(PthreadRwlock* rwlock, std::uint64_t deadlineNanos);
    static int WriteLockUntil(PthreadRwlock* rwlock, std::uint64_t deadlineNanos);
};

extern "C" {

int APS5_VABI scePthreadRwlockattrInit(PthreadRwlockattr* attr);
int APS5_VABI scePthreadRwlockattrDestroy(PthreadRwlockattr* attr);
int APS5_VABI scePthreadRwlockattrSettype(PthreadRwlockattr* attr, int type);
int APS5_VABI scePthreadRwlockInit(PthreadRwlock* rwlock, const PthreadRwlockattr* attr, const char* name);
int APS5_VABI scePthreadRwlockDestroy(PthreadRwlock* rwlock);
int APS5_VABI scePthreadRwlockRdlock(PthreadRwlock* rwlock);
int APS5_VABI scePthreadRwlockTryrdlock(PthreadRwlock* rwlock);
int APS5_VABI scePthreadRwlockTimedrdlock(PthreadRwlock* rwlock, KernelUseconds usec);
int APS5_VABI scePthreadRwlockWrlock(PthreadRwlock* rwlock);
int APS5_VABI scePthreadRwlockTrywrlock(PthreadRwlock* rwlock);
int APS5_VABI scePthreadRwlockTimedwrlock(PthreadRwlock* rwlock, KernelUseconds usec);
int APS5_VABI scePthreadRwlockUnlock(PthreadRwlock* rwlock);

}

#endif
