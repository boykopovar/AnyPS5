# libkernel

## add Unknown function info

- [sceKernelMapDirectMemory out of host memory](../../../core/libs/prx/libkernel/DirectMemory/DirectMemory.cpp) (libkernel) - a fixed map over existing memory that fails halfway unmaps the range. When unmapping fails for lack of host memory as well, a view can stay mapped without an index entry, and `sceKernelReleaseDirectMemory` does not find it
