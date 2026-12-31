# libkernel

## add Functional

- [sceKernelLseek and lseek with a whence other than 0, 1 or 2](../../../core/libs/prx/libkernel/File/src/Open.cpp) (libkernel) - in a PS5 payload process (firmware 11.60, one run) `sceKernelLseek` returned `EINVAL` for `SEEK_DATA` (3), `SEEK_HOLE` (4), -1 and 2147483647 on one file in `/data`. Every whence other than 0, 1 or 2 now returns `EINVAL` after the descriptor check (`EBADF`, `ESPIPE`); directories, devices, shared memory and app-archive files were not measured and return `EINVAL` too. `lseek` was not measured either, but it forwards to `sceKernelLseek` and returns -1 with `EINVAL`. Other file systems and a title process were not measured.
