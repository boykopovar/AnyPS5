# libSceAjm.native

## add Functional

- [RegisterBatch, RunRegisteredBatch, WaitCompletedBatch, sceAjmBatchStart, sceAjmBatchWait, sceAjmBatchCancel, sceAjmBatchStartBuffer](../../../core/libs/prx/libSceAjm.native/src/Ajm.cpp) (libSceAjm.native) - console behavior for bad batch buffers, unwritable outputs, finite `timeout`, and failed execution is unmeasured. Descriptors, jobs, chunks, and `batch`/`error` outputs copy via `CopyGuestIn`/`CopyGuestInChunked`/`CopyGuestOut` (`SCE_AJM_ERROR_INVALID_PARAMETER`, preserving `errno`); job sideband writes via `CopyBatchOut` and throws. `RunRegisteredBatch` reserves an ID upfront (`RegisteredBatchGuard` erases failures; `SCE_AJM_ERROR_OUT_OF_RESOURCES` if full) and defers writing `batch`/`error` until after `Execute` if overlapping job outputs/sideband. `sceAjmBatchWait` (ignoring `timeout`) and `sceAjmBatchCancel` wait on `g_batchCv`, reserving `batch` across `Wait`'s out-of-lock `error` copy.
