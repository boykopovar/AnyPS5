# libkernel

## add Functional

- [scePthreadCondWait / scePthreadCondTimedwait](../../../core/libs/prx/libkernel/Pthread/src/Cond.cpp) (libkernel) - untested on Windows and macOS; no deterministic fault injection inside the transition windows yet, part of [#31814](https://github.com/boykopovar/AnyPS5/issues/31814). On Linux and macOS, `waitUntil` holds `TimedWait::DeliveryDeferral` across the pre-wait release and post-wait owner/count restore transitions. While another thread holds the mutex, `WakingLock::lock()` waits in slices of 1 ms and delivers pending raises between them. A raise that arrives once the mutex is taken waits until `_owner` and `_count` are restored. Windows is unchanged (`ParkAcquire` uses APCs).
