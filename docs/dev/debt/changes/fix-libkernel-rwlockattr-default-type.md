# libkernel

## change [pthread_rwlockattr_gettype_np, scePthreadRwlockattrGettype]

- [pthread_rwlockattr_gettype_np, scePthreadRwlockattrGettype](../../../core/libs/prx/libkernel/Pthread/Posix/Rwlock.cpp) (libkernel) report the type stored by `scePthreadRwlockattrSettype`, which read-write locks do not apply. A new attribute reports 1: in a payload process on a PS5 (firmware 11.60) `scePthreadRwlockattrGettype` gave 1 after `scePthreadRwlockattrSettype` had rejected 0 or 3 with `EINVAL` on a new attribute, 1 after type 1 and 2 after type 2. The type directly after `scePthreadRwlockattrInit`, before any `Settype`, was not read there. A null or uninitialized attribute throws, as for `pthread_rwlockattr_getpshared`
