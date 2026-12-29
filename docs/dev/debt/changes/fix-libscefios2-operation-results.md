# libSceFios2

## change [Completion values and parameters]

- [Completion values and parameters](../../../core/libs/prx/libSceFios2/src/Runtime.cpp) (libSceFios2) - `sceFiosOpGetActualCount` returns the result (the size for `sceFiosFileGetSize`) also for a failed operation, and `sceFiosOpGetError` returns 1 while an operation is queued; neither is measured. Handles of operations, files and directories share one number space that starts at 1. Nothing requires `sceFiosInitialize` first, and `SceFiosParams` is stored as `paramsSize` bytes (the 15 bits at bit 1 of the first word) without interpretation, so the storage buffers, `pathMax` (1024 is used), thread and scheduler settings are ignored

## add Functional

- [Operation results](../../../core/libs/prx/libSceFios2/src/Control.cpp) (libSceFios2) - `sceFiosOpSyncWait` returns only the operation's error and `sceFiosOpSyncWaitForIO` its count. An operation that does not exist, such as the null one a cache prefetch returns, is done with counts and offset 0. A read that starts at or past the end of the file completes with `SCE_FIOS_ERROR_EOF`, and its count, 0, is what the Sync forms return. This follows the reverse-engineered Vita library ([results](https://github.com/shoui520/psp2/blob/4c42e80892418c1743c98fd5f71b389f92243824/sys/internal/usermode/src/fios2/api.cpp#L1158-L1350), [end of file](https://github.com/shoui520/psp2/blob/4c42e80892418c1743c98fd5f71b389f92243824/sys/internal/usermode/src/fios2/execution.cpp#L294-L299)), which also reports `SCE_FIOS_ERROR_EOF` for a `sceFiosFileRead` when one of its `maxChunk` pieces starts past the end; here it completes without an error. Closes when: measured on a PS5.
