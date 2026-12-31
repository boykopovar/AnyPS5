# libkernel

## add Functional

- [scePthreadOnce](../../../core/libs/prx/libkernel/Pthread/src/Thread.cpp) (libkernel) - waits on `TimedWait::Condition` instead of `std::condition_variable` and defers exception delivery on Linux and macOS across `sceOnceMutex`, cleanup registration of `ResetOnce`, the `WriteSceOnceState` failure notification, `ResetOnce`, and final state publication/notification (part of #31814). On Linux and macOS a raise arriving inside those critical sections is deferred until the lock is released and waiters are notified, and a waiter exiting from a guest exception handler releases its wait without stalling other callers; an initializer exiting from a handler resets the control to `0` so blocked waiters wake and run recovery. Untested on Windows and macOS.
