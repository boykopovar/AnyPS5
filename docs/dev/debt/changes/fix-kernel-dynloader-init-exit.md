# libkernel

## add Functional

- [Deferred module initialization exit handling](../../../core/libs/prx/libkernel/Module/src/DynamicLoader.cpp) (libkernel) - deferred initialization now waits on `TimedWait::Condition`, guards `initializedLock` with `DeliveryDeferral` on POSIX, and registers pthread cleanup handlers before releasing the lock to run guest sweep or module initialization, so a guest thread exiting via `scePthreadExit` during a wait or initializer releases ownership (`table[6]=3`/`table[7]=0` on Linux, `sweepState=0`/`sweepOwner=0` and failed `table[0]`/`table[1]` with best-effort protection restore on Windows) and wakes waiters (part of #31814). On Linux, `GuestRuntimeLifecycle` intercepts `sem_wait` instead of `pthread_cond_wait` to observe the wait. No exit-during-init regression test is added because it requires a relinked guest module fixture whose initializer exits via `scePthreadExit`. Untested on Windows and macOS.
