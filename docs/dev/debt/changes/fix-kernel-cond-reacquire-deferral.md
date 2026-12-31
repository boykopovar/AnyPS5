# libkernel

## add Functional

- [scePthreadCondWait / scePthreadCondTimedwait](../../../core/libs/prx/libkernel/Pthread/src/Cond.cpp) (libkernel) - on Linux and macOS, `waitUntil` holds `TimedWait::DeliveryDeferral` across the pre-wait state transition (`WakingLock::adopt()` before clearing `_owner` and recursive `_count`/extra levels, released when `TimedWait::Condition` unlocks) and the post-wait re-acquire/restore (`WakingLock::lock()` through `retireWaiter`, `waiter.Release()`, restoring recursive levels, `_owner`, and `_count`, and `lock.release()`), then calls `WakingLock::release()` and `TimedWait::DeliverDeferred()` before `finishWait`, part of [#31814](https://github.com/boykopovar/AnyPS5/issues/31814). Raises during `WakingLock::lock()` are deferred until restoration finishes. Windows is unchanged (`ParkAcquire` uses APCs). `GuestCondExitInWaitHandler` checks post-exit/post-wake mutex usability without fault-injecting the transition windows. Untested on Windows and macOS.
