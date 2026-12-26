# libkernel

## change [pthread_mutex_init, pthread_mutex_destroy and scePthreadMutexDestroy]

- [pthread_mutex_init, pthread_mutex_destroy and scePthreadMutexDestroy](../../../core/libs/prx/libkernel/Pthread/Posix/Mutex.cpp) (libkernel) - a non-null mutex pointer that cannot be read (or written where the call stores), or an attribute pointer that cannot be read, fails with `EFAULT` (`SCE_KERNEL_ERROR_EFAULT` from `scePthreadMutexDestroy`). Known difference: a PS5 payload process (firmware 11.60, one run) raised `SIGSEGV` for a `PROT_NONE` page as the mutex of all three calls and as the attribute of `pthread_mutex_init`, and for an unmapped page in the two POSIX calls. A title process was not measured. FreeBSD 11.4's [`__pthread_mutex_init`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/libthr/thread/thr_mutex.c#L376-L399) and [`_pthread_mutex_destroy`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/libthr/thread/thr_mutex.c) fault too. The attribute is checked first, as there. A null mutex calls `GuestFault_nid_no_patch`

## change [sceKernelMmap output]

- [sceKernelMmap output](../../../core/libs/prx/libkernel/DirectMemory/Export.cpp) (libkernel) - the new address is stored through `res` with `GuestCopyOut`. When that copy fails (a null or unwritable `res`), the call returns `EFAULT` and removes the new mapping. Known difference: a PS5 payload process (firmware 11.60, one run) raised `SIGSEGV` for a null `res`, a `PROT_NONE` page and an unmapped page. Whether the mapping stays there and what a title process does are not measured. If the mapping replaced an existing range with `MAP_FIXED`, that range stays unmapped and is not restored.
