# libkernel

## change [sceKernelWaitSema, sceKernelWaitEventFlag, sceKernelSyncOnAddressWait]

- [Thread exit from an exception handler inside a wait](../../../core/libs/prx/libkernel/Pthread/src/Thread.cpp) (libkernel) - `scePthreadExit` called by a handler that interrupted a semaphore, event flag or `SyncOnAddress` wait unlinks the waiter node kept on the waiting thread's stack before the thread leaves, so a later signal, set, wake or delete does not touch the abandoned stack or keep the object's waiter count. Still left behind: waits inside the libraries that compile their own copy of `TimedWait.cpp` (libSceAvPlayer, libSceFios2, libSceNKWebKit, libSceRudp, libSceUsbd, libSceVideoOut, libSceZlib and libkernel_sys), whose waiters libkernel cannot see; the `scePthreadCondSignalto` waiter record; and, on Linux and macOS, the state of the host condition wait. What the console does with a wakeup taken by such a thread is not measured.
