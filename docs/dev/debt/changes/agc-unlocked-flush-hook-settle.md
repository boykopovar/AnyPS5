# libSceAgcDriver

## add Functional

- [Unlocked flush-hook settle](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Recorder.cpp) (libSceAgcDriver, Windows) - a CPU access whose range only submitted batches without counted CPU completions (write-backs, completion labels and stores, validations) write waits on the timeline for the newest of them and returns without `GuestMemory::GpuMutex`, before those batches are reaped. It relies on every guest byte a completion stores lying in a range its batch noted; a completion outside its noted ranges, or an uncounted one, is not waited for, as with the pending-write snapshot. Open-batch writes, image stores recorded by the hook itself and batches with counted completions or GPU-stored completion labels (a later write-back may re-store them) still take the mutex. Linux and macOS keep the locked path. `APS5_NO_UNLOCKED_HOOK_SETTLE=1` restores it on Windows.
