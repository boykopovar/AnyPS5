# libc

## add Functional

- [`sincos` and `sincosf`](../../../core/libs/prx/libc/src/Math.cpp) (libc) compute both results into host locals and write them through `GuestCopyOut_nid_no_patch`; a null, unmapped or read-only output pointer calls `GuestFault_nid_no_patch`, as the console faults on those inputs. The sine is written before the cosine pointer is checked, so an unwritable cosine leaves the sine stored. Internal callers use `SincosHost_nid_no_patch` and never write guest memory: `ComplexTangentSinCos` ([`FloatBuiltins.cpp`](../../../core/libs/prx/libc/src/FloatBuiltins.cpp)) passes host stack variables, so it no longer depends on the copy backend. Closes when: compared with the console.
