# libkernel

## add Functional

- [scePthreadSemWait and scePthreadSemTimedwait](../../../core/libs/prx/libkernel/Pthread/src/Sem.cpp) (libkernel) - `resolveSem` still holds `semRegistryMutex` as an un-deferred shared lock (same on `main`, left as follow-up), `scePthreadSemPost`/`scePthreadSemDestroy` notify under `_mutex` without outer deferral, and Windows/macOS behavior is untested. Deferred exception delivery while holding `_mutex` now unlocks, drops `owner`, and calls `TimedWait::DeliverDeferred()` on every return path of both `scePthreadSemWait` and `scePthreadSemTimedwait`, with `CleanupSemaphoreWait` handing off wakes for available tokens (part of [#31814](https://github.com/boykopovar/AnyPS5/issues/31814)).
