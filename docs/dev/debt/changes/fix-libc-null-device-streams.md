# libkernel

## change [/dev/random and /dev/urandom]

- [/dev/random and /dev/urandom](../../../core/libs/prx/libkernel/File/src/RandomDevice.cpp) (libkernel) opened for reading return a descriptor backed by the host null device whose reads are filled with host OS entropy (`getentropy`, `rand_s` on Windows); both paths behave the same, never block, and positioned reads ignore the offset (FreeBSD `random(4)`). Only the exact paths are recognised, `fstat`, `lseek` and `mmap` see the null device, and opening them for writing throws. `stat`, `lstat` and `sceKernelStat` of these paths and of /dev/null report the host null device, `sceKernelCheckReachability` succeeds, and `access` follows the device modes of FreeBSD 11.4 for a process that is not root: 0666 for /dev/null, 0644 for the random devices, so `W_OK` and `X_OK` there are `EACCES`. A payload process on a PS5 (firmware 11.60) found /dev/null by name with `fstatat` and `stat`; the rest is not measured
