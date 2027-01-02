# libkernel

## add Functional

- [APS5_DIRECT_MEMORY_OVERFLOW](../../../core/libs/prx/libkernel/DirectMemory/Export.cpp) (libkernel) - `sceKernelGetDirectMemorySize` reports 2048 MiB less, and after the title's first `sceKernelReleaseDirectMemory` a request of up to 256 MiB that fails within the reported size is placed in those 2048 MiB. PPSA05666 claims all direct memory at start, releases a fixed 360 MiB reserve and its VR path overruns that reserve by at least 12 MiB here; why it fits on a PS5 is not known
