# libkernel

## change [pthread_rwlockattr_gettype_np, scePthreadRwlockattrGettype]

- [pthread_rwlockattr_gettype_np, scePthreadRwlockattrGettype](../../../core/libs/prx/libkernel/Pthread/Posix/Rwlock.cpp) (libkernel) report the type stored by `scePthreadRwlockattrSettype`, which read-write locks do not apply. A new attribute reports 1, as in a payload process on a PS5 (firmware 11.60), also after an attribute with type 2 was destroyed. There `scePthreadRwlockattrSettype` rejected 0 and 3 with `EINVAL` and left the type at 1. A null or uninitialized attribute throws, as for `pthread_rwlockattr_getpshared`
