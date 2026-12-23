# libSceAgcDriver

## add Functional

- [Recording under the GPU mutex](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Recorder.cpp) (libSceAgcDriver) - only questions about submitted batches have their own lock (`GuestMemory::RecorderMutex`): command recording, resource caches, imports and completions still share `GuestMemory::GpuMutex`, so a thread that records or reaps waits behind a draw. On Windows the wait behind a flip skips the mutex only when no batch up to the flip owes CPU work, and it then reaps only if the mutex is free, so while it is contended those batches and the objects they keep stay until the next reap; a title that stops submitting right then keeps them until it submits again. The assert mode checks the ledger locks in the functions that write the ledger; a new write that does not go through them is not detected. Closes when: traces show no `GpuMutex.wait.*` time that a narrower lock would remove.
