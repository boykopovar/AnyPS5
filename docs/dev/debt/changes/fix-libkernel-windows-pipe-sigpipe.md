# libkernel

## change [write to a pipe without a reader]

- [write to a pipe without a reader](../../../core/libs/prx/libkernel/File/src/Open.cpp) (libkernel) - `write`, `sceKernelWrite`, `writev` and `sceKernelWritev` fail with `EPIPE` once the read end is closed, as FreeBSD 11.4's [`pipe_write`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/sys_pipe.c#L1062-L1069) does, and send `SIGPIPE` to the writing thread, as [`dofilewrite`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/sys_generic.c#L597-L601) does. On Linux the host raises its own `SIGPIPE`, which is guest signal 13; on Windows, where the host reports `ERROR_NO_DATA`, the call raises guest signal 13 with `SI_KERNEL` once it returns, so a handler runs, a blocked signal stays pending and an ignored one is dropped, but the default action does not end the process there. A write on a guest socket on Windows raises nothing. Not measured on a console
