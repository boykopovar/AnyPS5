# libkernel

## add Functional

- [Direct memory types](../../../core/libs/prx/libkernel/DirectMemory/Export.cpp) (libkernel) - `sceKernelAllocateDirectMemory` and `sceKernelAllocateMainDirectMemory` accept every memory type. A payload process on a PS5 (firmware 11.60, two runs, 64 KiB each) took the types 0 to 20 in both and refused -1, 31 and 127 with `EINVAL` (`0x80020016`), leaving the output unchanged. The types 21 to 30, other values above 31 and a title process were not measured, and whether a title passes a refused type was not checked, so none is refused here. What each type does to the caching of the memory was not measured.
