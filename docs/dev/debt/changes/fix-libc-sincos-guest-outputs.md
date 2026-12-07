# libc

## add Functional

- [`sincos` and `sincosf`](../../../core/libs/prx/libc/src/Math.cpp) (libc) compute both results into host locals and write them through `GuestCopyOut_nid_no_patch`, throwing `std::invalid_argument` with the entry `errno` restored on a null, unmapped or read-only output pointer. The sine is written before the cosine pointer is checked, so an unwritable cosine leaves the sine stored. This is a host-safety fallback; the console writes each result straight through the pointer and faults on those inputs, and its behaviour is not measured. Closes when: compared with the console.
