# libc

## change [snprintf and vsnprintf]

- [snprintf and vsnprintf](../../../core/libs/prx/libc/src/Formatting.cpp) (libc) accept any size up to `SIZE_MAX`, as a payload process on a PS5 (firmware 13.60) does. A null buffer with a nonzero size now calls `GuestFault` on the guest-formatting path, where the console writes through it, and a result longer than `INT_MAX` throws, which was not measured
