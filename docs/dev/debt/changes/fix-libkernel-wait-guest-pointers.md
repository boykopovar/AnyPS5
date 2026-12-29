# libkernel

## add Functional

- [sceKernelWaitSema](../../../core/libs/prx/libkernel/Semaphore/src/Semaphore.cpp) (libkernel) - a non-null timeout that cannot be read and written returns `SCE_KERNEL_ERROR_EFAULT` before the `need` and token checks, preserving `errno`, as measured on a PS5 payload (firmware 11.60) for unmapped and read-only pointers; the order against an invalid handle, a bad pointer on an empty semaphore and a title process are unmeasured. If a caller makes the timeout pointer unwritable after a wait queues, the wait can consume a semaphore token before its checked output fails.
