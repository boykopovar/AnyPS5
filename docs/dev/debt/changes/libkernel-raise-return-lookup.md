# libkernel

## add Functional

- [sceKernelRaiseException](../../../core/libs/prx/libkernel/System/src/Exception.cpp) (libkernel) on Windows finds where a target in host code returns into guest code by unwinding its stack. The libraries are built without Windows unwind data, so from a library frame it takes the first return address into a guest image in the next 4096 bytes of the stack. A stale address there leaves the breakpoint unused, and the raise then waits until the host thread samples the target in guest code
