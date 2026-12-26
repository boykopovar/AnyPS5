# libc

## add Functional

- [mbsinit](../../../core/libs/prx/libc/src/Multibyte.cpp) (libc) - a title process, a wide or locale variant and any other state type are not measured. A payload process on firmware 11.60 (two runs, probe `libc_mbsinit_state` of 2026-12-16 06:01 UTC) read two bytes at offset 0xa of the state and raised signal 11 for a state wholly on an unreadable page, for one that ends right after byte 0xa and for one that ends right before it; a null state returned 1 without a fault. Here an unreadable state faults the guest through `GuestFault_nid_no_patch`, the two bytes are read with one copy, and a null state still returns 1; the result is 1 for a pending value of 0 and 0 otherwise.
