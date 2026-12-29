# libkernel

## change [scePthreadMutexSetspinloops and scePthreadMutexSetyieldloops]

- [scePthreadMutexSetspinloops and scePthreadMutexSetyieldloops](../../../core/libs/prx/libkernel/Pthread/src/Mutex.cpp), also reached through `pthread_mutex_setspinloops_np` and `pthread_mutex_setyieldloops_np` (libkernel) - a mutex pointer that cannot be read fails with `SCE_KERNEL_ERROR_EFAULT` (`EFAULT` from the POSIX wrappers), like the getters. A destroyed mutex still returns `EINVAL`. A null mutex pointer to `scePthreadMutexSetspinloops` calls `GuestFault_nid_no_patch`, as a PS5 payload process (firmware 11.60) faulted with `SIGSEGV` and returned no code; a null mutex pointer to `scePthreadMutexSetyieldloops` still throws and was not measured, as is an unreadable non-null pointer, so the `EFAULT` here is a host-safety fallback. A read-only slot that holds a static initializer is still written by the lazy initialisation and is not checked.
