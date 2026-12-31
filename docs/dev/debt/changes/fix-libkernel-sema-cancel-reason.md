# libkernel

## add Functional

- [sceKernelCancelSema](../../../core/libs/prx/libkernel/Semaphore/src/Semaphore.cpp) (libkernel) - a waiting thread that a cancel counted returns `ECANCELED` also when the semaphore is deleted before that thread runs again, as a waiter of an event flag does here. What the console returns after a cancel followed at once by a delete is unmeasured.
