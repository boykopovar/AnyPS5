# libkernel

## add Functional

- [Guest code outside every image](../../../core/libs/prx/libkernel/System/src/Exception.cpp) (libkernel) - on Windows `sceKernelRaiseException` and `pthread_suspend_np` take code outside every image for guest code when it lies in the guest arena or in a range the title mapped, and for host code otherwise. Memory the host allocated in the arena's range before libc loaded still counts as guest code, so a handler can run inside a host stub placed there. Code a title runs from a thread stack it made executable counts as host code, so a raise or a suspend waits until the thread leaves it
