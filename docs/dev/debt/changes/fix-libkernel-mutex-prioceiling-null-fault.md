# libkernel

## change [pthread_mutex_getprioceiling, pthread_mutex_setprioceiling, scePthreadMutexGetprioceiling, scePthreadMutexSetprioceiling]

- [pthread_mutex_getprioceiling, pthread_mutex_setprioceiling, scePthreadMutexGetprioceiling, scePthreadMutexSetprioceiling](../../../core/libs/prx/libkernel/Pthread/Posix/Mutex.cpp) (libkernel) - a null mutex, or a null output for a priority-protected mutex, now calls `GuestFault` where firmware 13.42's libkernel_sys dereferences it; the handle and protocol checks are still made first, and unwritable non-null outputs still throw as a host-safety fallback.
