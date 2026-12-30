# libkernel

## add Functional

- [pthread_rwlock_rdlock, pthread_rwlock_tryrdlock, pthread_rwlock_timedrdlock, pthread_rwlock_reltimedrdlock_np, pthread_rwlock_wrlock, pthread_rwlock_trywrlock, pthread_rwlock_timedwrlock, pthread_rwlock_reltimedwrlock_np and pthread_rwlock_unlock](../../../core/libs/prx/libkernel/Pthread/Posix/Rwlock.cpp) (libkernel) - a rwlock pointer that cannot be read calls `GuestFault_nid_no_patch` with `errno` preserved instead of faulting the host, and a readable but unwritable slot holding a static initializer fails with `EFAULT` (`SCE_KERNEL_ERROR_EFAULT` in the SCE forms) instead of crashing the host. Console behaviour for these calls is not measured. A null rwlock calls `GuestFault_nid_no_patch` as `pthread_rwlock_destroy` already does
- [scePthreadRwlockRdlock, scePthreadRwlockTryrdlock, scePthreadRwlockTimedrdlock, scePthreadRwlockWrlock, scePthreadRwlockTrywrlock, scePthreadRwlockTimedwrlock and scePthreadRwlockUnlock](../../../core/libs/prx/libkernel/Pthread/src/Rwlock.cpp) (libkernel) - the same unreadable and unwritable slot checks as the POSIX forms; a null rwlock still throws. Console behaviour for these calls is not measured
