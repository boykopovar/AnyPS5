# libkernel

## add Functional

- [Heap use in the Windows exception handlers](../../../core/libs/prx/libkernel/System/src/Exception.cpp) (libkernel) - handlers in libc read `thread_local` variables, which libgcc allocates on a thread's first use: the retry state of the [write watch](../../../core/libs/prx/libc/src/GuestWriteWatch.cpp), the trap flag of guarded [arena](../../../core/libs/prx/libc/src/GuestArena.cpp) reads and the crash report's watchpoint state. A thread suspended there can hold the heap lock
