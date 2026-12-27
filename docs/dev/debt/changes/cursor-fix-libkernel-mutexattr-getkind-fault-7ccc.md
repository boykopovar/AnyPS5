# libkernel

## add Functional

- [pthread_mutexattr_getkind_np](../../../core/libs/prx/libkernel/Pthread/Posix/Mutex.cpp) (libkernel) - a non-null attribute handle that cannot be read fails with `EFAULT` (14) and returns -1, instead of dereferencing the handle on the host. A null handle still returns -1 with `EINVAL`. `scePthreadMutexattrGetkind` forwards to it, so an unreadable handle there returns `0x8001FFFF` with `EFAULT`; a null handle still returns `0x8001FFFF` and now also sets `EINVAL`. Returning `EFAULT` for an unreadable handle is a host-safety fallback; console fault behaviour is unmeasured.
