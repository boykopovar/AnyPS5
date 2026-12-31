# libkernel

## add Functional

- [MemoryPool release-claim wait exit cleanup](../../../core/libs/prx/libkernel/DirectMemory/MemoryPool.cpp) (libkernel) - `PhysicalMemoryPool::AwaitReleaseClaim` now waits on `TimedWait::Condition`, protects internal `_mutex` acquisitions with `WaitStateLock` (`TimedWait::DeliveryDeferral` and unlocked `DeliverDeferred` on POSIX), and registers a `TimedWait::ThreadExitCleanup` callback to abandon the wait and decrement `_releaseWaiters` when a guest thread exits via `scePthreadExit` (part of #31814). `DirectMemoryPoolLock()` retains its `std::unique_lock<std::mutex>` signature for existing callers (`RetypeMappedRange` and `MemoryPoolTest`). `MemoryPoolTest` links `TimedWait.cpp`. `guest_memory_pool_claim_exit_in_wait_handler_tests` covers exiting from a competing-claim wait alone and beside a live waiter. Untested on Windows and macOS.
