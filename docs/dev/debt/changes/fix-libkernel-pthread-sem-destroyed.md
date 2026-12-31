# libkernel

## add Functional

- [scePthreadSem calls on a destroyed or uninitialized semaphore](../../../core/libs/prx/libkernel/Pthread/src/Sem.cpp) (libkernel) - `scePthreadSemPost`, `Getvalue`, `Wait`, `Trywait`, `Timedwait` and `Destroy` return `EINVAL` with `errno` 22. A payload process on a PS5 (firmware 11.60, one run per case) did so for a post and a second destroy after a destroy, and for reading the value of a zeroed slot; the other pairs, any other unknown handle and a title process are not measured. There `scePthreadSemInit` returned `0x8001FFFF` with `errno` 22 for the values 0x80000000 and 0xFFFFFFFF, and a timed wait whose semaphore was destroyed set `errno` to 60; both are done here, the latter also for a plain timeout, which was not measured. `errno` for a failed `Trywait` and for a post at the maximum is not measured and left alone.
