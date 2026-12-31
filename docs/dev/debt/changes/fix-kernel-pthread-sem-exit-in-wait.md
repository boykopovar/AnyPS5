# libkernel

## add Functional

- [scePthreadSemWait and scePthreadSemTimedwait](../../../core/libs/prx/libkernel/Pthread/src/Sem.cpp) (libkernel) - defer exception delivery while holding `PthreadSemPrivate::_mutex` outside the blocking condition wait (Linux and macOS; deferred raises are delivered on unlock), use the same guard in `CleanupSemaphoreWait`, and notify one remaining waiter when exiting or unwinding with `_count > 0`, `_waiters > 0`, and `!_destroyed` so a waiter leaving through `scePthreadExit` cannot self-deadlock on `_mutex` or strand an available token (part of [#31814](https://github.com/boykopovar/AnyPS5/issues/31814)). `scePthreadSemPost` and `scePthreadSemDestroy` still notify while holding `_mutex` without an outer deferral, as tracked in the existing deferred-delivery note. Untested on Windows and macOS.
