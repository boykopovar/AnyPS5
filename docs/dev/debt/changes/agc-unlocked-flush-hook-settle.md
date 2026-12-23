# libSceAgcDriver

## add Functional

- [Unlocked flush-hook settle](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Recorder.cpp) (libSceAgcDriver, Windows) - a CPU access whose range only submitted batches without counted CPU completions (write-backs, completion labels and stores, validations) write waits on the timeline for the newest of them and returns without `GuestMemory::GpuMutex`, before those batches are reaped. It relies on completions storing only into ranges their batch noted; others, or uncounted ones, are not waited for, as with the pending-write snapshot. Open-batch writes, image stores recorded by the hook itself and batches with counted completions or GPU-stored completion labels (a later write-back may re-store them) still take the mutex, as do accesses at or behind a submitted batch that owes a validation, and all after a failed one. Linux and macOS keep the locked path. `APS5_NO_UNLOCKED_HOOK_SETTLE=1` restores it on Windows.
