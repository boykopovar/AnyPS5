# libSceFios2

## change [Operations]

- [Operations](../../../core/libs/prx/libSceFios2/src/Runtime.cpp) (libSceFios2) - only one I/O worker is modeled and there are no decompressor threads. The `deadline`, `priority`, `opflags`, `userTag`, `userPtr` and scheduler fields are stored and returned but have no effect, and `SCE_FIOS_OPEVENT_START` is never sent.

## remove [Sync wait on a suspended operation]

## change [Operation threading]

- [Operation threading](../../../core/libs/prx/libSceFios2/src/Runtime.cpp) (libSceFios2) - callback and teardown ordering still need comparison with a title or console. Termination from a callback, and initialization, parameter updates or operation submission during termination are unmeasured and throw through `NotImplemented_nid_no_patch`. Multi-worker pool configuration in `SceFiosParams` is ignored. A synchronous wait lets the worker complete the requested asynchronous operation while unrelated operations remain suspended; its console scheduling policy remains unverified. Queued cancellation and the `SCE_FIOS_OPEVENT_DELETE` of an explicit deletion are delivered on the calling thread; their console callback affinity is unverified.

## add Functional

- [Waits on a pending operation](../../../core/libs/prx/libSceFios2/src/Runtime.cpp) (libSceFios2) - unmeasured on a PS5; `sceFiosOpWait`, `sceFiosOpSyncWait*` and `sceFiosOpDelete` throw when only the calling thread could end the wait, as on a queued operation from a callback of the worker, where the reverse-engineered Vita library blocks for good. Otherwise they follow that library ([`fiosOpWait` and `fiosOpWaitUntil`](https://github.com/shoui520/psp2/blob/4c42e80892418c1743c98fd5f71b389f92243824/sys/internal/usermode/src/fios2/op.cpp#L198-L249), [`sceFiosOpDelete`](https://github.com/shoui520/psp2/blob/4c42e80892418c1743c98fd5f71b389f92243824/sys/internal/usermode/src/fios2/api.cpp#L1210-L1223)): in a callback `sceFiosOpWaitUntil` returns `SCE_FIOS_ERROR_TIMEOUT` once its deadline passes, a wait on another thread than the worker ends when the worker finishes the operation, and `sceFiosOpDelete` finishes a pending operation instead of cancelling it. Closes when: measured on a PS5.
