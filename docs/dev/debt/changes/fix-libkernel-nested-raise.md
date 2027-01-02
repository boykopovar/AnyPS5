# libkernel

## add Functional

- [sceKernelRaiseException](../../../core/libs/prx/libkernel/System/src/Exception.cpp) (libkernel) is not measured on the console for a raise that arrives while a handler runs. Here it waits until the handler returns or restores the signal mask with `longjmp` or `setcontext`, as in FreeBSD 11.4 unless `SA_NODEFER` is set ([`postsig_done`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/sys/kern/kern_sig.c#L1968-L1982)), and every waiting raise is kept, where FreeBSD queues at most 128 signals per process and merges the ones over it into one ([`sigqueue_add`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/sys/kern/kern_sig.c#L395-L430)). A handler left with `_longjmp`, or on Windows with a C++ exception after the thread raised on itself, leaves the signal blocked on its thread; other C++ exceptions that leave a handler end the process or do the same
