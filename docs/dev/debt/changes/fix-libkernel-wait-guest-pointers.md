# libkernel

## add Functional

- [sceKernelWaitSema](../../../core/libs/prx/libkernel/Semaphore/src/Semaphore.cpp) (libkernel) - unreadable non-null wait timeouts and unwritable remaining-time pointers return `SCE_KERNEL_ERROR_EFAULT` while preserving `errno` as host-safety fallbacks; console behavior for these invalid pointers is unmeasured. A fast successful wait still ignores its timeout pointer. If a caller makes the timeout pointer unwritable after a wait queues, the wait can consume a semaphore token before its checked output fails.
