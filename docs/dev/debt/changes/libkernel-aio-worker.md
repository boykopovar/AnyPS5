# libkernel

## change [sceKernelAioSetParam]

- [sceKernelAioSetParam](../../../core/libs/prx/libkernel/Aio/src/Aio.cpp) (libkernel) - the limits and `sceKernelAioInitializeParam`'s defaults (three 20-byte scheduling structs, the last without split) are measured on a PS5 (firmware 13.60), where a null struct crashes both calls; here both throw. The host queue accepts priorities 1 to 3 and runs in submission order. `sceKernelAioInitializeImpl` ignores the scheduling settings, so priority ordering, splitting and scheduling windows remain unimplemented.
