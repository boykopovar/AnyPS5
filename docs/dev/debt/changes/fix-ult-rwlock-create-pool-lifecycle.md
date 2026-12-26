# libSceUlt

## add Functional

- [sceUltReaderWriterLockCreate and _sceUltReaderWriterLockCreate](../../../core/libs/prx/libSceUlt/src/ReaderWriterLock.cpp) (libSceUlt) - console results when racing `sceUltWaitingQueueResourcePoolDestroy` or `sceUltFinalize` are unmeasured. The host holds the finalization lock (shared) and, for a non-null waiting-queue pool, the pool mutex across pool validation and lock registration so neither teardown can complete between them, matching mutex, semaphore and queue creation; null-pool creation skips pool validation. If teardown removes a non-null pool before validation, `sceUltReaderWriterLockCreate` returns `ULT_ERROR_INVALID` without registering the lock; if creation validates and registers first, it returns `ULT_OK`.
