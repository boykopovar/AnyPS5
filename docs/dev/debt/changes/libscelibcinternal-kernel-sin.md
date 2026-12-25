# libSceLibcInternal

## change [__kernel_sin]

- [__kernel_sin](../../../core/libs/prx/libSceLibcInternal/KernelSin.cpp) (libSceLibcInternal, NID `zpy7LnTL5p0`) - the console module was not read, so its signature and use of this code are unverified. It is FreeBSD 11.4's [`k_sin.c`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/msun/src/k_sin.c#L50-L70) ([prototype](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/msun/src/math_private.h#L800)), the same msun source as `__kernel_rem_pio2`, built without floating-point contraction so results match that source bit for bit on x86-64. Closes when: compared with the console module.
