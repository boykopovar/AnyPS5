# libkernel

## add Functional

- [sceKernelCancelSema](../../../core/libs/prx/libkernel/Semaphore/src/Semaphore.cpp) (libkernel) - what a waiting thread returns when the semaphore is deleted right after the cancel that counted it is unmeasured. Here it returns `ECANCELED`, as a waiter of an event flag does.
