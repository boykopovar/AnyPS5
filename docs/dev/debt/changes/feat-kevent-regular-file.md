# libkernel

## add Functional

- [kevent on a regular file](../../../core/libs/prx/libkernel/Equeue/src/Kqueue.cpp) (libkernel) throws for a read or write event with `EV_CLEAR`, which needs to know when the file changes, for a directory, and for JIT shared memory, whose answer on a console is not known. Otherwise `EVFILT_READ` and `EVFILT_WRITE` follow FreeBSD 11.4's [`filt_vfsread` and `filt_vfswrite`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/vfs_subr.c#L5122-L5168), including `NOTE_FILE_POLL`, through the events of the `sceKernelAddReadEvent and sceKernelAddWriteEvent on regular files` entry, whose 1 ms check and answer to a seek apply here too. Shared memory from `shm_open` fails with `EINVAL`, as `shm_ops` uses [`invfo_kqfilter`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_shm.c#L136). Not measured on a console.
