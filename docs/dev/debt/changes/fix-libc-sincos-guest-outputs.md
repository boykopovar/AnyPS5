# libc

## add Functional

- [`sincos` and `sincosf`](../../../core/libs/prx/libc/src/Math.cpp) (libc) compute both results into host locals and write them through `GuestCopyOut_nid_no_patch`; a null, unmapped or read-only output pointer calls `GuestFault_nid_no_patch`, as the console faults on those inputs. The sine is written before the cosine pointer is checked, so an unwritable cosine leaves the sine stored. Each write opens the arena write window for its range, which orders it after GPU writes to that range even when the destination is then refused; the merge-base direct stores had no such ordering. Internal callers use `SincosHost_nid_no_patch`: `ComplexTangentSinCos` ([`FloatBuiltins.cpp`](../../../core/libs/prx/libc/src/FloatBuiltins.cpp)) passes host stack variables and never writes guest memory. Closes when: compared with the console.
