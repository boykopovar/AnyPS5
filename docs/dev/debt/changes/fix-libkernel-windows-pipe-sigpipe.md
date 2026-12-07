# libkernel

## change [write to a pipe without a reader]

- [write to a pipe without a reader](../../../core/libs/prx/libkernel/File/src/Open.cpp) (libkernel) - `write`, `sceKernelWrite`, `writev` and `sceKernelWritev` fail with `EPIPE` once the read end is closed, as FreeBSD 11.4's [`pipe_write`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/sys_pipe.c#L1062-L1069) does, and send `SIGPIPE` to the writing thread, as [`dofilewrite`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/sys_generic.c#L597-L601) does. On Linux the host raises its own `SIGPIPE`, which is guest signal 13; on Windows, where the host reports `ERROR_NO_DATA`, the call raises guest signal 13 with `SI_KERNEL` once it returns, so a handler runs and an ignored one is dropped, but a blocked one pends on the process-wide set `raise` uses, not on the writing thread, and the default action does not end the process there. Not measured on a console
