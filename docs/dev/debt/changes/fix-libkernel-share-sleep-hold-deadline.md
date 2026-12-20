# libkernel

## add Functional

- [Held sleeps](../../../core/libs/prx/libkernel/Time/Time.cpp) (libkernel) of `APS5_SLEEP_HOLD` and the guest clock resume wait defer exception delivery while they hold their lock or wait, and on Linux and macOS deliver between waits of at most 5 ms: a raise reaches a thread there up to 5 ms late, and two raises in one deferred section reach the handler once. A guest handler that ends its thread inside a libkernel wait is tracked in [#31814](https://github.com/boykopovar/AnyPS5/issues/31814): on Windows the waiter stays queued on its condition and is freed with the thread; on Linux and macOS glibc keeps counting it; and the thread's cancellation wait keeps pointing at that condition, which `scePthreadCancel` notifies in a loop that never checks whether the thread has ended
