# libkernel

## add Functional

- [_umtx_op](../../../core/libs/prx/libkernel/SyncOnAddress/src/SyncOnAddress.cpp) (libkernel) - `UMTX_OP_SEM_WAIT` and `UMTX_OP_SEM_WAKE` return `EFAULT` for a semaphore object that cannot be read. FreeBSD 11.4's `kern_umtx.c` does the same: `do_sem_wait` returns `EFAULT` when `fueword32` of `_flags` fails (L3110-3112) or when the `casueword32` on `_has_waiters` or the read of `_count` fails (L3124-3133), and `do_sem_wake` returns `EFAULT` when `fueword32` of `_flags` fails (L3163-3165). This port reads `hasWaiters` first in `SemWake` and `hasWaiters` and `count` in `SemWait`, not `flags`, so a semaphore object that crosses a page boundary between those fields can differ. The result for an unmapped semaphore was not measured on the console.
