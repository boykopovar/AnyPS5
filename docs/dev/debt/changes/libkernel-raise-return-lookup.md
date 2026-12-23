# libkernel

## add Functional

- [sceKernelRaiseException](../../../core/libs/prx/libkernel/System/src/Exception.cpp) (libkernel) on Windows can reach a target in library code late: when the return into guest code is looked up wrongly, the raise waits until the host thread samples the target in guest code. The libraries are built without Windows unwind data, so from a library frame the lookup takes the first return address into a guest image in the next 4096 bytes of the stack, and that address can be stale
