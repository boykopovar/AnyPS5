# libkernel

## add Functional

- [kevent on the random device](../../../core/libs/prx/libkernel/Equeue/src/Kqueue.cpp) (libkernel) - `EVFILT_READ` and `EVFILT_WRITE` on `/dev/random`, `/dev/urandom` and `/dev/null` fail with `ENODEV`, and their error event has `fflags` 0, as FreeBSD 11.4's [`random_cdevsw`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/dev/random/randomdev.c#L76-L83) and [`null_cdevsw`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/dev/null/null.c) have no `d_kqfilter`, which [`prep_cdevsw`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/kern_conf.c#L689) sets to `enodev`. Not measured on a console. [sceKernelAddReadEvent and sceKernelAddWriteEvent](../../../core/libs/prx/libkernel/Equeue/Equeue.cpp) fail with `ENODEV` too. `EVFILT_PROCDESC` and `EVFILT_VNODE` fail with `ENODEV` as well, as both attach through `fo_kqfilter`, and so does `sceKernelAddFileEvent`, after `EBADF` for an invalid queue.
