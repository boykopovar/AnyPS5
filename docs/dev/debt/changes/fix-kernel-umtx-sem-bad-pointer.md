# libkernel

## add Functional

- [_umtx_op](../../../core/libs/prx/libkernel/SyncOnAddress/src/SyncOnAddress.cpp) (libkernel) - `UMTX_OP_SEM_WAIT`, `UMTX_OP_SEM_WAKE`, `UMTX_OP_SET_CEILING` and `UMTX_OP_NWAKE_PRIVATE` return `EFAULT` for an object or address array that cannot be read, as FreeBSD 11.4's `kern_umtx.c` does: `do_sem_wait` (L3110-3133), `do_sem_wake` (L3163-3165), `do_set_ceiling` (L2338-2340, before its `EINVAL` check) and `__umtx_op_nwake_private` (L3416-3436), which copies the addresses in batches of 128 and wakes each batch before reading the next, so an unreadable later batch leaves the earlier ones woken here too. This port reads `hasWaiters` first in `SemWake` and `hasWaiters` and `count` in `SemWait`, not `flags`, so a semaphore object that crosses a page boundary between those fields can differ. The result for an unreadable object or array was not measured on the console.
