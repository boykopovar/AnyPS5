# libkernel

## change [sceKernelEnableDmemAliasing]

- [sceKernelEnableDmemAliasing](../../../core/libs/prx/libkernel/DirectMemory/Export.cpp) (libkernel) returns 0 and changes nothing: direct memory can always be mapped more than once here, as `DoMapDirect` in [DirectMemory.cpp](../../../core/libs/prx/libkernel/DirectMemory/DirectMemory.cpp) only checks that the pages are allocated, so there is no aliasing to turn on. `sceKernelEnableDmemAliasing2` also returns 0. On a PS5 payload process (firmware 11.60) a second map of the same direct memory succeeded at another address and showed the data of the first, and the call returned `SCE_KERNEL_ERROR_EPERM` with `errno` untouched; ProsperoEden (PPSA99008), the one known caller, says the call reports zero unconditionally and ignores the result. No title-process measurement is known; the no-argument `int` signature follows shadPS4 and ProsperoEden.
