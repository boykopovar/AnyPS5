# libkernel

## add Functional

- [pthread_once deferral](../../../core/libs/prx/libkernel/Pthread/Posix/Once.cpp) (libkernel) - `pthread_once` holds `onceMutex` under `TimedWait::DeliveryDeferral` on Linux and macOS (via `WaitStateLock`, matching `Barrier.cpp` and `Rwlock.cpp`) and keeps delivery deferred across `FinishControl` until `~RunningControl()` erases the control and notifies waiters, delivering any deferred raise after unlock so a guest exception handler calling `scePthreadExit` cannot self-deadlock on `onceMutex` inside `ResetOnce` or leave the control stuck in `runningControls` (part of #31814). `ResetOnce` is also pushed before releasing `onceMutex` prior to running `initialize()`. Untested on Windows and macOS.
