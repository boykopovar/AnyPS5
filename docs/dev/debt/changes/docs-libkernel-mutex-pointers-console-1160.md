# libkernel

## change [pthread_mutex_init, pthread_mutex_destroy and scePthreadMutexDestroy]

- [pthread_mutex_init, pthread_mutex_destroy and scePthreadMutexDestroy](../../../core/libs/prx/libkernel/Pthread/Posix/Mutex.cpp) (libkernel) - an unreadable non-null mutex or attribute pointer calls `GuestFault_nid_no_patch` with `errno` preserved: a PS5 payload process (firmware 11.60, one run) raised `SIGSEGV` for a `PROT_NONE` page as the mutex of all three calls and the attribute of `pthread_mutex_init`, and for an unmapped page in the two POSIX calls, and FreeBSD 11.4's [`thr_mutex.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/libthr/thread/thr_mutex.c#L376-L399) faults too. The attribute is checked first, as there. A readable but unwritable mutex, an unreadable attribute object and `scePthreadMutexInit` were not measured and still fail with `EFAULT` (`SCE_KERNEL_ERROR_EFAULT` in the SCE forms); nor was a title process. A null mutex calls `GuestFault_nid_no_patch`

## change [sceKernelMmap output]

- [sceKernelMmap output](../../../core/libs/prx/libkernel/DirectMemory/Export.cpp) (libkernel) - the new address is stored through `res` with `GuestCopyOut`. When that copy fails (a null or unwritable `res`), the call returns `EFAULT` and removes the new mapping. Known difference: a PS5 payload process (firmware 11.60, one run) raised `SIGSEGV` for a null `res`, a `PROT_NONE` page and an unmapped page. Whether the mapping stays there and what a title process does are not measured. If the mapping replaced an existing range with `MAP_FIXED`, that range stays unmapped and is not restored.
