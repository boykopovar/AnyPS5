# libkernel

## add Functional

- [Direct memory errno](../../../core/libs/prx/libkernel/DirectMemory/Export.cpp) (libkernel) - a failure sets `errno` to the code it returns where payload processes on a PS5 (firmware 11.60) did; a title process was not measured. Measured: a bad size or alignment in a direct memory allocation, `EAGAIN` from `sceKernelAllocateMainDirectMemory`, `ENOMEM` from `sceKernelAvailableDirectMemorySize`, a bad output or offset -1 in `sceKernelDirectMemoryQuery`, an unaligned release, a null flexible release, an unmap of length 0, a null or 32-byte name, bad flags, a null output or an unmapped address in `sceKernelVirtualQuery`, and `sceKernelQueryMemoryProtection` and `sceKernelIsStack` on unmapped memory, the latter also for address -1. Set too, unmeasured: `EAGAIN` from the other allocations and `sceKernelGiveDirectMemoryToMapper`, an unwritable `sceKernelVirtualQuery` output, other values refused by the same checks. Other failures keep `errno`.
