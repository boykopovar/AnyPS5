# libkernel

## add Functional

- [Thread exit from an exception handler inside a wait](../../../core/libs/prx/libkernel/Pthread/src/Thread.cpp) (libkernel) - `scePthreadExit` called by a handler that interrupted a libkernel wait does not unwind that wait. On Windows the thread's `TimedWait` waiters leave their condition or park queue, and a wakeup one of them had already taken goes to the next waiter unless it came from a broadcast. Still left behind: waits inside the libraries that compile their own copy of `TimedWait.cpp` (libSceAvPlayer, libSceFios2, libSceNKWebKit, libSceRudp, libSceUsbd, libSceVideoOut, libSceZlib and libkernel_sys), whose waiters libkernel cannot see; the waiter nodes that event flags and semaphores keep on the waiting thread's stack, the `scePthreadCondSignalto` waiter record, and, on Linux and macOS, the state of the host condition wait. What the console does with a wakeup taken by such a thread is not measured.
