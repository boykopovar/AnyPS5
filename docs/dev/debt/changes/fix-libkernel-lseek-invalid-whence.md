# libkernel

## add Functional

- [sceKernelLseek and lseek with a whence other than 0, 1 or 2](../../../core/libs/prx/libkernel/File/src/Open.cpp) (libkernel) - unmeasured on a console; FreeBSD 11.4 is followed. [`kern_lseek`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/vfs_syscalls.c#L1713-L1728) checks the descriptor first (`EBADF`, `ESPIPE`); an unknown whence is `EINVAL`. `SEEK_DATA` (3) and `SEEK_HOLE` (4) answer on a regular file as UFS's [`vn_bmap_seekhole`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/vfs_vnops.c#L2162-L2213) does, with the host file system's holes; an app-archive file, or one the host cannot query (on Windows also one opened write-only), is data up to its end. The console's file systems are unknown: one without `FIOSEEKDATA` would fail with `ENOTTY`, as directories and devices do here. [Shared memory](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/uipc_shm.c#L247-L286) is `EINVAL`.
