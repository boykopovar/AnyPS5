# libSceFios2

## add Functional

- [sceFiosOpWaitUntil detached cancellation](../../../core/libs/prx/libSceFios2/src/Runtime.cpp) (libSceFios2) - unmeasured on a PS5; when `deadline > now` on an unfinished operation detached by `sceFiosCancelAllOps`, `sceFiosOpWaitUntil` finishes the cancellation and runs its callback synchronously on the calling thread, matching `sceFiosOpWait`, `sceFiosOpSyncWait*` and `sceFiosOpDelete`. A slow callback can therefore overrun `deadline` and still return `SCE_FIOS_ERROR_CANCELLED` (or rethrow its exception), and a caller holding a mutex taken by that callback can deadlock; polls (`deadline <= now`) on an unfinished detached operation return `SCE_FIOS_ERROR_TIMEOUT` without running it. Closes when: measured on a PS5.
