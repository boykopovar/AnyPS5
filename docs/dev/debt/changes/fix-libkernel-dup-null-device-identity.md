# libkernel

## change [/dev/null]

- [/dev/null](../../../core/libs/prx/libkernel/File/src/RandomDevice.cpp) (libkernel) opened with `sceKernelOpen` returns a descriptor on the host null device, in any access mode. A payload process on a PS5 (firmware 11.60) opened it read-write, and `sceKernelPread` returned 0 and `sceKernelPwrite` the length (run `2026-11-12T185520Z_F_libkernel_pread_nonfile`); other access modes and other calls on the descriptor were not measured. A duplicate (`dup`, `dup2`, `F_DUPFD`) of it is remembered as a null device, so the positioned calls return 0 and the length on it too, on Windows without touching the `NUL` handle. PPSA24423 opens it read-only, which was not measured
