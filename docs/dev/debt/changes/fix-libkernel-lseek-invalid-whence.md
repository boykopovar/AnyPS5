# libkernel

## add Functional

- [sceKernelLseek and lseek with a whence other than 0, 1 or 2](../../../core/libs/prx/libkernel/File/src/Open.cpp) (libkernel) check the descriptor first, as FreeBSD 11.4's [`kern_lseek`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/vfs_syscalls.c#L1713-L1728) does: a closed descriptor returns `EBADF` and an unseekable one `ESPIPE` (pipe, socket, kqueue, ksem). The check does not seek; it classifies the open object by its Windows handle type or by `fstat`, and app-archive files, shared memory and directories count as seekable. Otherwise the call returns `EINVAL`, as [`vn_seek`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/vfs_vnops.c#L2264-L2271) does, except for 3 and 4 (`SEEK_DATA`, `SEEK_HOLE`), which FreeBSD 11.4 passes to the file system's ioctl: they are not modelled, so `sceKernelLseek` throws and `lseek` returns `EINVAL`. Console behaviour is unmeasured.
