# libkernel

## add Functional

- [Range names after a direct memory release](../../../core/libs/prx/libkernel/DirectMemory/Export.cpp) (libkernel) - `sceKernelReleaseDirectMemory` and `sceKernelCheckedReleaseDirectMemory` drop the range names of the views they unmap, as `sceKernelMunmap` does. Only the `sceKernelMunmap` case was measured on a console, not a release
