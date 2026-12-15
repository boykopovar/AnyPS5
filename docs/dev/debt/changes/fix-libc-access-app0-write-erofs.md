# libc

## add Functional

- [access](../../../core/libs/prx/libc/src/Filesystem.cpp) (libc) - `W_OK` on a path that exists only in `app0.zar` answers `EROFS` (30), for files and directories and also with `R_OK` or `X_OK`, as FreeBSD 11.4 does on a read-only mount: [`vn_access`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/kern/vfs_syscalls.c#L1763-L1788) passes `VWRITE` to the file system, and [`ufs_accessx`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/ufs/ufs/ufs_vnops.c#L331-L342) refuses it for a directory, link or regular file before it reads any permission bits. The answer of the console's `/app0` PFS mount is not measured.
