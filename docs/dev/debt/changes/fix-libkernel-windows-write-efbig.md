# libkernel_sys

## change a one-byte write at `INT64_MAX`

- [pwrite](../../../core/libs/prx/libkernel_sys/Export.cpp) (libkernel_sys) a one-byte write at `INT64_MAX` fails with `EINVAL` on Linux. FreeBSD's [`ffs_write`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/sys/ufs/ffs/ffs_vnops.c#L712-L713) returns `EFBIG` for a write that ends past the largest file size, as does the console table for a maximum-offset row whose count, flags and payload are not stated. On Windows the host file system sets that size and a write past it fails with `EFBIG`. It shares the POSIX provider and remaining limitations of [libkernel](libkernel.md).
