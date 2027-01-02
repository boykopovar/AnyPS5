# libc

## change [sinl, cosl and tanl]

- [sinl, cosl and tanl](../../../core/libs/prx/libc/src/Math.cpp) (libc) follow FreeBSD msun's [`s_sinl.c`](https://github.com/freebsd/freebsd-src/blob/release/11.4.0/lib/msun/src/s_sinl.c), `s_cosl.c` and `s_tanl.c` with the ld80 `k_sinl.c`, `k_cosl.c`, `k_tanl.c` and `e_rem_pio2l.h` (release/11.4.0) and match that source built on the host bit for bit (120 million inputs). A PS5 (firmware 11.60, payload process, the system `libSceLibcInternal.sprx`, x87 control word `0x037f`; a title process may differ) returned the same bits, exception flags and `errno` for 17 inputs to each: ±0, ±1, 0.5, 3, 1000, 1e10, 1e100, 1e4000, pi, pi/2, pi/4, the smallest subnormal, a quiet NaN and ±infinity, which leaves `errno` at 0. Other inputs, a title's own `libc.prx` and other x87 precisions are unmeasured. They run at the caller's x87 precision.
