# libkernel

## add Functional

- [O_SHLOCK and O_EXLOCK in open](../../../core/libs/prx/libkernel/File/src/Open.cpp) (libkernel) - Darwin uses native BSD locking open flags for host files. On Linux and Windows the separate open, lock and truncate steps can expose the descriptor to other guest threads before completion. There a locked `O_RDONLY | O_TRUNC` open truncates through `/proc/self/fd` or a reopened writable handle once the lock is granted, so a file without write permission fails with `EACCES` only then. The null device, the random device, shared by `/dev/random` and `/dev/urandom`, and files and directories read from app0.zar lock in a table of this process, as FreeBSD's `vop_stdadvlock` would. The reference order is FreeBSD 11.4's [`vn_open_vnode`](https://github.com/freebsd/freebsd-src/blob/releng/11.4/sys/kern/vfs_vnops.c) and [`kern_openat`](https://github.com/freebsd/freebsd-src/blob/releng/11.4/sys/kern/vfs_syscalls.c). The console's behavior has not been measured.
