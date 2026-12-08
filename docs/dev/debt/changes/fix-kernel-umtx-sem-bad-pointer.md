# libkernel

## add Functional

- [_umtx_op](../../../core/libs/prx/libkernel/SyncOnAddress/src/SyncOnAddress.cpp) (libkernel) - `UMTX_OP_SEM_WAIT` and `UMTX_OP_SEM_WAKE` return `EFAULT` for a semaphore pointer that is not mapped, as the `SEM2` operations here already do. The result for an unmapped semaphore was not measured on the console.
