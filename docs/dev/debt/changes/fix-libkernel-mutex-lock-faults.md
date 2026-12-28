# libkernel

## add Functional

- [pthread_mutex_lock, pthread_mutex_trylock, pthread_mutex_timedlock, pthread_mutex_reltimedlock_np, scePthreadMutexLock, scePthreadMutexTrylock and scePthreadMutexTimedlock](../../../core/libs/prx/libkernel/Pthread/Posix/Mutex.cpp) (libkernel) - a mutex pointer that cannot be read calls `GuestFault_nid_no_patch` with `errno` preserved instead of faulting the host, and a readable but unwritable slot holding a static initializer fails with `EFAULT` (`SCE_KERNEL_ERROR_EFAULT` in the SCE forms) instead of crashing the host. Console behaviour for these calls is not measured. A null mutex still throws in the SCE forms
- [scePthreadMutexGetspinloops, scePthreadMutexSetspinloops, scePthreadMutexGetyieldloops and scePthreadMutexSetyieldloops](../../../core/libs/prx/libkernel/Pthread/src/Mutex.cpp) (libkernel) - a readable but unwritable slot holding a static initializer fails with `SCE_KERNEL_ERROR_EFAULT` instead of crashing the host. An unreadable mutex pointer still fails with `EFAULT` from the existing copy checks. Console behaviour is not measured
