# libkernel

## change [pthread_join, pthread_timedjoin_np and scePthreadJoin]

- [pthread_join, pthread_timedjoin_np and scePthreadJoin](../../../core/libs/prx/libkernel/Pthread/src/Thread.cpp) (libkernel) - a result pointer that cannot be written fails the join with `EFAULT` (`SCE_KERNEL_ERROR_EFAULT` from `scePthreadJoin`), a host-safety fallback that is not measured on a console; FreeBSD 11.4's [`_pthread_timedjoin_np` and `join_common`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/libthr/thread/thr_join.c) dereference the result and the deadline unchecked and the process faults. A deadline pointer that cannot be read raises `GuestFault_nid_no_patch` in `pthread_timedjoin_np` before the thread is looked up. The thread is still joined and released when the result cannot be stored, because the result is written after the wait. A null deadline keeps returning `EINVAL` and a null result is skipped.
