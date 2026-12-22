# libkernel

## add Functional

- [Thread exit from an exception handler inside a wait](../../../core/libs/prx/libkernel/Pthread/src/Thread.cpp) (libkernel) - `scePthreadExit` called by a handler that interrupted a libkernel wait leaves wait state behind for waits inside the libraries that compile their own copy of `TimedWait.cpp` (libSceAvPlayer, libSceFios2, libSceNKWebKit, libSceRudp, libSceUsbd, libSceVideoOut, libSceZlib and libkernel_sys), for the waiter nodes that event flags, semaphores and `SyncOnAddress` keep on the waiting thread's stack, and for the `scePthreadCondSignalto` waiter record. What the console does with a wakeup taken by such a thread is not measured.
