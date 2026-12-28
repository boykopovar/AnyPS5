# libkernel

## add Functional

- [pthread_mutex_lock, pthread_mutex_trylock, pthread_mutex_timedlock, pthread_mutex_reltimedlock_np, scePthreadMutexLock, scePthreadMutexTrylock, scePthreadMutexTimedlock and the mutex loop accessors](../../../core/libs/prx/libkernel/Pthread/Posix/Mutex.cpp) (libkernel) - a mutex pointer that cannot be read calls `GuestFault_nid_no_patch` with `errno` preserved instead of faulting the host, and a readable but unwritable slot holding a static initializer fails with `EFAULT` (`SCE_KERNEL_ERROR_EFAULT` in the SCE forms) instead of crashing the host. Console behaviour for these calls is not measured. A null mutex still throws in the SCE forms
