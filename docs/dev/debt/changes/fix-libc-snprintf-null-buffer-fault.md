# libc

## change [snprintf and vsnprintf]

- [snprintf and vsnprintf](../../../core/libs/prx/libc/src/Formatting.cpp) (libc) accept any size up to `SIZE_MAX`, as a payload process on a PS5 (firmware 13.60) does. A null buffer with a nonzero size now calls `GuestFault` on both the guest-formatting and plain host-formatting paths, where the console writes through it; `sprintf` and `vsprintf` reach the same check, and their console behaviour was not measured. `snprintf` with a null buffer and a size of 0 still returns the would-be length, and a result longer than `INT_MAX` throws, which was not measured
