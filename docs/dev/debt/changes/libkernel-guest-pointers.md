# libkernel

## add Functional

- [clock_gettime and clock_getres guest output](../../../core/libs/prx/libkernel/Time/Time.cpp) (libkernel) - probing `timespec` outputs via `GuestCopyOut_nid_no_patch` in `clock_gettime` and `clock_getres` and returning `EFAULT` (`0x8002000e` from `sceKernelClockGettime` and `sceKernelClockGetres`) on unwritable memory while preserving host `errno` is a host-safety fallback; console fault behaviour on unmapped memory has not been measured.
