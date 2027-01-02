# libkernel

## add Functional

- [scePthreadSemInit and scePthreadSemGetvalue](../../../core/libs/prx/libkernel/Pthread/src/Sem.cpp) (libkernel) - keep the count in host memory and store only an 8-byte handle in the guest's semaphore. In a payload process on a PS5 (firmware 11.60, one run) the count was the `int` 8 bytes after the start of the semaphore: `scePthreadSemInit` with 0 reset a counter that the program kept there, and `scePthreadSemGetvalue` returned that counter after the program had changed it. Here that `int` is neither written nor read. The size of the semaphore and its other fields were not measured, and no title is known that depends on them.
