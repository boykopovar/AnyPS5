# libkernel

## add Functional

- [pthread_attr_get_np](../../../core/libs/prx/libkernel/Pthread/Posix/Attr.cpp) and [scePthreadAttrGet](../../../core/libs/prx/libkernel/Pthread/src/Attr.cpp) (libkernel) report the guard size in the thread's creation attribute, which FreeBSD 11 libthr's [`pthread_attr_get_np`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/libthr/thread/thr_attr.c) copies: the value stored by `pthread_attr_setguardsize` or `scePthreadAttrSetguardsize`, `0` for a caller-supplied stack address, as FreeBSD's [`create_stack`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/libthr/thread/thr_create.c) and firmware 13.42's create path clear it there (read from disassembly), and `0x4000` for a thread created without an attribute and an adopted host thread. The caller's attribute keeps its value. The guard size is only recorded, not applied to the host stack, and the console's reported values have not been measured.
