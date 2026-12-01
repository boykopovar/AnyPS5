# libkernel

## add Functional

- [Size-zero `_umtx_op` timeouts](../../../core/libs/prx/libkernel/SyncOnAddress/src/SyncOnAddress.cpp) have two observed caller layouts for the same wait operations. The default uses a 32-bit microsecond count, so subsecond waits from callers that pass a relative `timespec` expire immediately. `APS5_UMTX_SIZE_ZERO_TIMESPEC=1` selects the FreeBSD `timespec` layout. A caller using microseconds can be misread in this mode because bytes beyond the count can also form a valid `timespec`. Closes when: the timeout layouts and how the kernel distinguishes them are measured on a PS5 across firmware versions

- [Interruption of `_umtx_op` waits](../../../core/libs/prx/libkernel/SyncOnAddress/src/SyncOnAddress.cpp) by `sceKernelRaiseException` is unmeasured on PS5. Linux can return `EINTR` from the three address wait operations using `APS5_UMTX_INTERRUPTIBLE=1`. The flag applies to the exception raise path. Other wait operations and other hosts retain their existing delivery behaviour. Closes when: interruption and restart are measured on a PS5
