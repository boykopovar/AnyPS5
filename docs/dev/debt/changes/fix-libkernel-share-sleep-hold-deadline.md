# libkernel

## add Functional

- [A guest exception handler that ends its thread inside a libkernel wait](../../../core/libs/prx/libkernel/Time/TimedWait.cpp) (libkernel) on Linux and macOS leaves the host condition variable of that wait counting a waiter that never returns; glibc's `pthread_cond_destroy` waits for it (read from glibc, not run). On Windows the waiter is taken off its condition, park bucket and wake list when the thread's state is freed. The held sleeps of `APS5_SLEEP_HOLD` and the guest clock resume wait defer delivery while they hold their lock or wait, and deliver between waits of at most 5 ms, so a raise reaches a thread there up to 5 ms late on those hosts. A cancellable wait also leaves the thread's cancellation wait pointing at its condition, which `scePthreadCancel` still notifies until the thread is joined, though that condition can be on the ended thread's stack
