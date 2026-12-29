# libkernel

## change [scePthreadCreate guest name]

- [scePthreadCreate guest pointers](../../../core/libs/prx/libkernel/Pthread/src/Thread.cpp) (libkernel) - an unreadable non-null name, a thread output pointer that cannot be read and written, or a non-null attribute pointer that cannot be read returns `SCE_KERNEL_ERROR_EFAULT` (`EFAULT` from `pthread_create` and `pthread_create_name_np`), and a name allocation failure returns `SCE_KERNEL_ERROR_ENOMEM`. These are host-safety fallbacks, not measured on a console: FreeBSD 11.4's [`_pthread_create`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/libthr/thread/thr_create.c) dereferences both pointers in user space, so a process faults there. The pointers are checked at entry, before the name is copied; an output page unmapped while the thread is being created still faults at the final store. A null output pointer throws. Names keep the 31-byte limit and `ENAMETOOLONG` for 32 or more bytes; a null name is accepted.
