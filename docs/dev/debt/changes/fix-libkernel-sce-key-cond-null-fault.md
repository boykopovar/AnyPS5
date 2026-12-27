# libkernel

## change [scePthreadRwlockDestroy, pthread_rwlock_destroy]

- [scePthreadRwlockDestroy, pthread_rwlock_destroy](../../../core/libs/prx/libkernel/Pthread/src/Rwlock.cpp) (libkernel) - measured on a PS5 (firmware 13.60): destroying a rwlock returns 0 whether it is free or held for reading or writing, and leaves 1 in the handle; every call on that handle then returns `EINVAL` until it is initialized again, and a zero handle is initialized on first use by the `scePthreadRwlock` calls as by the POSIX ones. A rwlock destroyed while held is not freed, so its memory leaks. Destroying a rwlock while another thread is acquiring it is not guarded. For a NULL rwlock pointer `pthread_rwlock_destroy` calls `GuestFault_nid_no_patch`: a payload process on firmware 11.60 took `SIGSEGV` in two runs. `scePthreadRwlockDestroy` was not run with NULL and throws
