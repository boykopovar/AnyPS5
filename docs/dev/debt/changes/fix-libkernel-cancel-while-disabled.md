# libkernel

## change [Cancellation wait registration]

- [Cancellation wait registration](../../../core/libs/prx/libkernel/Pthread/src/Thread.cpp) (libkernel) - cancellation of a wait registered before thread exit still waits for the target to unregister, unless the target began the wait with cancellation disabled; a handler that enables cancellation during such a wait does not end it. On POSIX a cancellation that arrives while a handler waits is lost to the wait around it if the handler ran after that wait was registered and before it was queued. A blocked handler or self-cancellation inside the interrupted wait can prevent the requester from returning. If Windows waiter allocation throws after registration, `cancelWait` remains set and a join retains its `_joining` claim. Runtime-created thread exit skips C++ stack unwinding, so destructors alone cannot clean up registrations. These host progress limitations are not console measurements.
