# libkernel

## change [/dev/random and /dev/urandom]

- [/dev/random and /dev/urandom](../../../core/libs/prx/libkernel/File/src/RandomDevice.cpp) (libkernel) opened for reading return a descriptor backed by the host null device whose reads are filled with host OS entropy (`getentropy`, `rand_s` on Windows); both paths behave the same, never block, and positioned reads ignore the offset (FreeBSD `random(4)`). Only the exact paths are recognised, `fstat`, `lseek` and `mmap` see the null device, and opening them for writing throws. `stat`, `lstat`, `sceKernelStat` and `sceKernelCheckReachability` of these paths and of /dev/null answer as `fstat` of the opened device does, and `access` follows FreeBSD 11.4 device modes: `X_OK` is `EACCES`, and `W_OK` on the random device throws. A payload process on a PS5 (firmware 11.60) found /dev/null by name with `fstatat` and `stat`; the rest is not measured
