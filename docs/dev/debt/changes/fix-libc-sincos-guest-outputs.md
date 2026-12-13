# libc

## add Functional

- [`sincos` and `sincosf`](../../../core/libs/prx/libc/src/Math.cpp) (libc) compute both results into host locals. An output on the calling thread's own committed stack is stored with `memcpy`, and the host write hook, when one is set, sees the write. Any other output goes through `GuestCopyOut_nid_no_patch`, which opens the arena write window for its range and then calls `GuestFault_nid_no_patch` when the pointer is null, unmapped or read-only, as the console faults on those inputs; the sine is written before the cosine pointer is checked. Internal callers use `SincosHost_nid_no_patch`: `ComplexTangentSinCos` ([`FloatBuiltins.cpp`](../../../core/libs/prx/libc/src/FloatBuiltins.cpp)) passes host stack variables. On Windows 11, WinLibs GCC 15.2, Release, 1,000,000 calls, `sincosf` with two stack outputs went from 1682 to 15 ns per call, against 6.5 ns for the computations alone. Closes when: compared with the console.
