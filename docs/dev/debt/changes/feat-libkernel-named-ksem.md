# libkernel

## add Functional

- [ksem_open, ksem_close and ksem_unlink](../../../core/libs/prx/libkernel/Semaphore/src/Ksem.cpp) (libkernel) - named semaphores live in a table of this process, so another process does not see a name. The owner and permission check `ksem_access` of FreeBSD 11.4 `uipc_sem.c` is not modelled: opening or unlinking an existing name never fails with `EACCES`. A name counts toward the 30 semaphores (`SEM_MAX`) until `ksem_unlink` and the close of its last descriptor
