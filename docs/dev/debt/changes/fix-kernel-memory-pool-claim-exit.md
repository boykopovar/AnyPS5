# libkernel

## add Functional

- [MemoryPool release-claim wait exit cleanup](../../../core/libs/prx/libkernel/DirectMemory/MemoryPool.cpp) (libkernel) - Untested on Windows and macOS. `PhysicalMemoryPool::AwaitReleaseClaim` now uses `TimedWait::Condition` with `ThreadExitCleanup` to abandon the wait and decrement `_releaseWaiters` on `scePthreadExit` (part of #31814), deferring POSIX delivery only around the wait with `try_lock` and unlocked `DeliverDeferred`.
