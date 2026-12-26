# libkernel

## add Unknown function info

- [sem_destroy](../../../core/libs/prx/libkernel/Pthread/Posix/Sem.cpp) (libkernel) - with a thread waiting on the semaphore it returns 0 and leaves the thread waiting until its deadline, following FreeBSD 11.4 `_sem_destroy`, which only clears the magic word in guest memory; the console was not measured. The last `sem_close` of an unlinked named semaphore leaves its waiting threads waiting too; FreeBSD 11.4 unmaps the semaphore there, so a wait whose deadline passes would fault instead of timing out. The last thread to leave its wait frees the host semaphore; a thread that waits without a deadline keeps it, and so does one whose signal handler leaves the wait with `scePthreadExit` or whose wait throws because the host has no memory left. A call that has read the handle but not yet taken the semaphore's lock is not counted as waiting.
