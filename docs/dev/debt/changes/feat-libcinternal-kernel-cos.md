# libSceLibcInternal

## remove `__kernel_cos`

## remove `__kernel_cosdf`

## remove `__kernel_sindf`

## add Functional

- [__kernel_cos, __kernel_cosdf and __kernel_sindf](../../../core/libs/prx/libSceLibcInternal/KernelCos.cpp) (libSceLibcInternal, NIDs `-m7FIvSBbMM`, `7ruwcMCJVGI` and `2Lvc7KWtErs`) - the console module was not read, so their signatures and results are unverified. They are FreeBSD 11.4's [`k_cos.c`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/msun/src/k_cos.c), [`k_cosf.c`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/msun/src/k_cosf.c) and [`k_sinf.c`](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/msun/src/k_sinf.c) ([prototypes](https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/msun/src/math_private.h#L801-L816))
