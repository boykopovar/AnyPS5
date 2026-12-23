# libkernel

## add Unknown function info

- [sem_destroy](../../../core/libs/prx/libkernel/Pthread/Posix/Sem.cpp) (libkernel) - with a thread waiting on the semaphore it returns 0 and leaves the thread waiting until its deadline, following FreeBSD 11.4 `_sem_destroy`, which only clears the magic word in guest memory; the console was not measured. The host semaphore is then never freed. A call that has read the handle but not yet entered the wait is not counted as waiting.
