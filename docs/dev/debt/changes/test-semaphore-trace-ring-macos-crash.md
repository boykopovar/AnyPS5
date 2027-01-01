# libc

## add Functional

- [Sync trace ring](../../../core/libs/prx/libc/src/SyncTrace.cpp) (libc) - the `APS5_TRACE_SYNC=ring` dump is written by the Linux and Windows crash reports and by libc's `SIGABRT` handler, which is installed only once an end flush is registered. macOS has no crash report, so a run that ends on `SIGSEGV`, `SIGBUS` or `SIGILL` there writes no dump, and `guest_semaphore_trace_ring` checks the crash path only on Linux and Windows.
